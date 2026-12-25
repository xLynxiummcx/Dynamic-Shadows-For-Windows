// Read game depth only after switching to the isolated resolve context.
// Keep a copy path for attachments that cannot be read by a shader.
Ref<Buffer> lightMatrices, inverseCamera, replayConstants, cameraConfig;
Ref<ID3D11UnorderedAccessView> matrixOutput;
Ref<ID3D11ComputeShader> makeMatrices;
Ref<PixelShader> composite,compositeMS;
TextureTarget depthSnapshot, exposure;
Ref<Texture2D> depthSource;
Ref<ShaderView> directDepth;
UINT replayPrefix=0;
UINT cameraFlags[4]{};
bool sceneReady=false,scenePending=false,sceneDone=false;
bool mixedLayouts=false, sawMatched=false, sawUnmatched=false;
UINT sceneFrames=0;

static void compileScene(const Settings& cfg,Bytecode& b){
    std::string source=cfg.constants()+"#define MAP_SIZE "+std::to_string(cfg.resolution)+
        "\n#define LAYOUT 0\n"+nativeLightCode+sceneLightCode;
    auto compile=[&](const char* name,const char* profile,Ref<ID3DBlob>& blob){
        Ref<ID3DBlob> err;
        auto hr=D3DCompile(source.data(),source.size(),nullptr,nullptr,nullptr,name,profile,
                           D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&err);
        if(FAILED(hr) && err)logmsg(static_cast<const char*>(err->GetBufferPointer()));
        return SUCCEEDED(hr);
    };
    if(!compile("makeMatrices","cs_5_0",b.matrices) || !compile("shadeScene","ps_5_0",b.scene))return;
    source="#define MULTISAMPLE 1\n"+source;
    compile("shadeScene","ps_5_0",b.ms);
}
bool initScene(Bytecode& b){
    auto& cs=b.matrices;auto& ps=b.scene;auto& ms=b.ms;
    if(!partial || !clean || !tri || !cs || !ps)return false;
    if(FAILED(d->CreateComputeShader(cs->GetBufferPointer(),cs->GetBufferSize(),nullptr,&makeMatrices)) ||
       FAILED(d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&composite)))return false;
    if(ms)d->CreatePixelShader(ms->GetBufferPointer(),ms->GetBufferSize(),nullptr,&compositeMS);
    D3D11_BUFFER_DESC bd{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
    if(FAILED(d->CreateBuffer(&bd,nullptr,&cameraConfig)))return false;
    bd.ByteWidth=64;
    if(FAILED(d->CreateBuffer(&bd,nullptr,&inverseCamera)))return false;
    bd.ByteWidth=65536;
    if(FAILED(d->CreateBuffer(&bd,nullptr,&replayConstants)))return false;
    bd.ByteWidth=12*16;
    bd.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride=16;
    if(FAILED(d->CreateBuffer(&bd,nullptr,&lightMatrices)))return false;
    D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
    u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
    u.Buffer.NumElements=12;
    return SUCCEEDED(d->CreateUnorderedAccessView(lightMatrices.Get(),&u,&matrixOutput));
}

bool sceneAttachments(RenderTarget* target,DepthView* ds,const D3D11_VIEWPORT& vp){
    D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
    ds->GetDesc(&dv);
    bool ms=dv.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DMS;
    if(ms?!compositeMS:(dv.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2D || dv.Texture2D.MipSlice))return false;
    DXGI_FORMAT format,read;
    switch(dv.Format){
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
        format=DXGI_FORMAT_R24G8_TYPELESS;read=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;break;
    case DXGI_FORMAT_D32_FLOAT:
        format=DXGI_FORMAT_R32_TYPELESS;read=DXGI_FORMAT_R32_FLOAT;break;
    case DXGI_FORMAT_D16_UNORM:
        format=DXGI_FORMAT_R16_TYPELESS;read=DXGI_FORMAT_R16_UNORM;break;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
        format=DXGI_FORMAT_R32G8X24_TYPELESS;read=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;break;
    default:return false;
    }
    Ref<ID3D11Resource> res;
    Ref<Texture2D> tex;
    ds->GetResource(&res);
    if(FAILED(res.As(&tex)))return false;
    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);
    if(desc.ArraySize!=1 || desc.MipLevels!=1 ||
       vp.TopLeftX!=0 || vp.TopLeftY!=0 || vp.Width!=desc.Width || vp.Height!=desc.Height ||
       vp.MinDepth!=0 || vp.MaxDepth!=1)return false;
    D3D11_RENDER_TARGET_VIEW_DESC rt{};
    target->GetDesc(&rt);
    if(ms?rt.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2DMS:
       (rt.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || rt.Texture2D.MipSlice))return false;
    auto samples=desc.SampleDesc;
    Ref<ShaderView> view;
    if(desc.Format==format && (desc.BindFlags&D3D11_BIND_SHADER_RESOURCE)){
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{read,ms?D3D11_SRV_DIMENSION_TEXTURE2DMS:D3D11_SRV_DIMENSION_TEXTURE2D};
        if(!ms)sd.Texture2D.MipLevels=1;
        d->CreateShaderResourceView(tex.Get(),&sd,&view);
    }
    if((!view&&!depthSnapshot.make(d.Get(),desc.Width,desc.Height,format,read,{},false,samples.Count,samples.Quality)) ||
       !exposure.make(d.Get(),desc.Width,desc.Height,DXGI_FORMAT_R8G8_UNORM,DXGI_FORMAT_R8G8_UNORM,{},true,samples.Count,samples.Quality)){
        depthSnapshot={};exposure={};return false;
    }
    directDepth=std::move(view);
    if(!directDepth)depthSource=tex;
    surfaceTarget=target;
    surfaceDepth=ds;
    return true;
}

void copyRegisters(Buffer* dest,UINT to,Buffer* src,UINT from,UINT count){
    D3D11_BOX range{16*from,0,0,16*(from+count),1,1};
    c->CopySubresourceRegion1(dest,0,to*16,0,0,src,0,&range,0);
}

void prepareScene(Buffer* source,UINT start,UINT count,const ShaderInfo& vi,bool reverse){
    cameraFlags[0]=vi.cameraMode==2;cameraFlags[1]=vi.jitter;
    cameraFlags[2]=reverse;cameraFlags[3]=0;
    c->UpdateSubresource(cameraConfig.Get(),0,nullptr,cameraFlags,0,0);
    Ref<ID3DDeviceContextState> prior;
    c->SwapDeviceContextState(clean.Get(),&prior);
    c->CSSetShader(makeMatrices.Get(),nullptr,0);
    c->CSSetConstantBuffers1(5,1,&source,&start,&count);
    c->CSSetConstantBuffers(6,1,cameraConfig.GetAddressOf());
    c->CSSetConstantBuffers(9,1,frameCB[write].GetAddressOf());
    c->CSSetUnorderedAccessViews(1,1,matrixOutput.GetAddressOf(),nullptr);
    c->Dispatch(1,1,1);
    c->ClearState();
    c->SwapDeviceContextState(prior.Get(),nullptr);
    copyRegisters(inverseCamera.Get(),0,lightMatrices.Get(),8,4);
    replayPrefix=0;
    scenePending=true;
    if(++sceneFrames==1)logmsg("Original material replay and scene depth active");
}

void resolveScene(){
    scenePending=false;
    sceneDone=true;
    Ref<ID3DDeviceContextState> prior;
    c->SwapDeviceContextState(clean.Get(),&prior);
    if(!directDepth)c->CopyResource(depthSnapshot.tex.Get(),depthSource.Get());
    auto history=retainBlockers();
    D3D11_VIEWPORT vp{0,0,float(exposure.w),float(exposure.h),0,1};
    c->RSSetViewports(1,&vp);
    c->RSSetState(raster.Get());
    c->OMSetRenderTargets(1,surfaceTarget.GetAddressOf(),nullptr);
    c->OMSetBlendState(dim.Get(),nullptr,~0u);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(tri.Get(),nullptr,0);
    c->PSSetShader(exposure.samples>1?compositeMS.Get():composite.Get(),nullptr,0);
    if(cameraFlags[3])c->UpdateSubresource(cameraConfig.Get(),0,nullptr,cameraFlags,0,0);
    c->PSSetConstantBuffers(6,1,cameraConfig.GetAddressOf());
    c->PSSetConstantBuffers(7,1,inverseCamera.GetAddressOf());
    c->PSSetConstantBuffers(9,1,frameCB[write].GetAddressOf());
    ShaderView* shadows[]={maps[write].solid.srv.Get(),history,history?tileBounds[write].Get():nullptr};
    c->PSSetShaderResources(9,3,shadows);
    ShaderView* views[]={directDepth?directDepth.Get():depthSnapshot.srv.Get(),cameraFlags[3]?exposure.srv.Get():nullptr};
    c->PSSetShaderResources(12,2,views);
    c->Draw(3,0);
    c->ClearState();
    c->SwapDeviceContextState(prior.Get(),nullptr);
    surfaceTarget.Reset();surfaceDepth.Reset();depthSource.Reset();directDepth.Reset();
    ++resolvedGroups;++resolves;
}

// Optional lightmap and fog data. Missing varyings leave the depth pass
// fully functional with neutral exposure.
struct MaskProgram {CompileJob job;Ref<PixelShader> ps;};
MaskProgram masks[terrain::firstAuto+terrain::maxAuto][2];
PixelShader* sceneMask(int layout,bool alpha){
    if(layout<0 || layout>=int(std::size(masks)))return nullptr;
    auto& cache=masks[layout][alpha];
    if(cache.job.phase!=Progress::cold)return cache.job.done()?cache.ps.Get():nullptr;
    if(!compileOnce(cache.job,[cfg=config,layout,alpha](Bytecode& b){
        return compileMask(cfg,layout,alpha,b.aux);
    },[this,&cache](Bytecode& b){
        return SUCCEEDED(d->CreatePixelShader(b.aux->GetBufferPointer(),b.aux->GetBufferSize(),nullptr,&cache.ps));
    }))return nullptr;
    return cache.ps.Get();
}
static bool compileMask(const Settings& cfg,int layout,bool alpha,Ref<ID3DBlob>& ps){
    std::string src=cfg.constants()+"#define MAP_SIZE "+std::to_string(cfg.resolution)+"\n";
    terrain::Layout sig;
    int model=layout;
    if(layout>=terrain::firstAuto){
        sig=terrain::lookup(layout);
        model=sig.model;
        if(sig.separateUV)sig.declaration.insert(sig.declaration.find("float2 uv:"),"centroid ");
        src+=sig.declaration+"#define AUTO_TERRAIN 1\n";
        if(!sig.fog)src+="#define NO_FOG 1\n";
    }
    src+="#define LAYOUT "+std::to_string(model)+"\n";
    if(alpha)src+="#define CUTOUT 1\n";
    src+=nativeLightCode;
    if(FAILED(D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,"exposureMask","ps_5_0",
                        D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&ps,nullptr)))return false;
    return layout<terrain::firstAuto || terrain::accepts(ps.Get(),terrain::lookup(layout));
}

CompileJob sceneClocks[2];
bool sceneClock(int slot){
    if(!slot)return true;
    if(slot!=23 && slot!=24)return false;
    if(newbTrackCS[slot-23])return true;
    auto& job=sceneClocks[slot-23];
    if(job.phase!=Progress::cold)return job.done();
    return compileOnce(job,[cfg=config,slot](Bytecode& b){
        return compileClock(cfg,slot,b.aux);
    },[this,slot](Bytecode& b){
        auto& shader=newbTrackCS[slot-23];
        return shader || SUCCEEDED(d->CreateComputeShader(b.aux->GetBufferPointer(),b.aux->GetBufferSize(),nullptr,&shader));
    });
}
static bool compileClock(const Settings& cfg,int slot,Ref<ID3DBlob>& cs){
    std::string src=cfg.constants()+"#define NEWB 1\n#define AUTO_TERRAIN 1\n#define LAYOUT 0\n"
        "struct Terrain {float4 pos:SV_Position;float4 fog:COLOR2;float2 lightmap:TEXCOORD1;"
        "float2 uv:TEXCOORD0;float4 world:TEXCOORD3;};\n#define MAP_SIZE "+std::to_string(cfg.resolution)+"\n";
    if(cfg.sun.dayCycle)src+="#define NEWB_CLOCK "+std::to_string(slot)+"\n";
    src+=nativeLightCode;
    return SUCCEEDED(D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,"track","cs_5_0",
                                D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&cs,nullptr));
}

template<class F> bool sceneDraw(const ShaderInfo& vi,bool alpha,F draw,PixelShader* ps,
        ID3D11DepthStencilState* zs,UINT stencil,ID3D11BlendState* blend,float* factors,UINT mask,LightPass& lightPass){
    if(sceneDone)return true;
    if(!sceneReady || !vi.cameraMode || !ps || (active && !scenePending))return false;
    Ref<Buffer> cb;
    UINT start=0,count=0;
    c->VSGetConstantBuffers1(0,1,&cb,&start,&count);
    if(!cb || !count)return false;
    D3D11_BUFFER_DESC desc{};
    cb->GetDesc(&desc);
    if(start>=desc.ByteWidth/16)return false;
    UINT slots=std::min({count,desc.ByteWidth/16-start,4096u});
    const UINT prefix=vi.cameraMode==2?8:4;
    if(slots<prefix || slots<=vi.jitter || (vi.newbClock && slots<=UINT(vi.newbClock)))return false;
    Ref<RenderTarget> rt,extra;
    Ref<DepthView> ds;
    RenderTarget* targets[2]{};
    c->OMGetRenderTargets(2,targets,&ds);
    rt.Attach(targets[0]);extra.Attach(targets[1]);
    if(!rt || extra || !ds)return true;
    if(scenePending && (surfaceTarget!=rt || surfaceDepth!=ds)){
        finishTerrain();return true;
    }
    D3D11_VIEWPORT vp{};
    UINT n=1;
    c->RSGetViewports(&n,&vp);
    if(n!=1)return false;
    D3D11_DEPTH_STENCIL_DESC state{};
    if(zs)zs->GetDesc(&state);
    bool reverse=state.DepthFunc==D3D11_COMPARISON_GREATER || state.DepthFunc==D3D11_COMPARISON_GREATER_EQUAL;
    if(!scenePending){
        if(!sceneClock(vi.newbClock) || !sceneAttachments(rt.Get(),ds.Get(),vp))return false;
        maps[write].clear(c.Get());
        prepareLight();
        trackMotion(vi.mask==1,draw,!vi.mask && vi.cameraMode==1,vi.newbClock);
        if(vi.newbClock && config.sun.dayCycle)clockAge=0;
        prepareScene(cb.Get(),start,count,vi,reverse);
        active=hasSolid=captured=true;
    }
    // Preserve the original material, including its texture sampling,
    // vertex animation and discard logic. Replace only the camera prefix.
    // All draws in this pass share the light projection. Only the model
    // and material registers after the camera change between sections.
    if(replayPrefix!=prefix)copyRegisters(replayConstants.Get(),0,lightMatrices.Get(),0,prefix);
    replayPrefix=vi.jitter&&vi.jitter<prefix?0:prefix;
    if(slots>prefix)copyRegisters(replayConstants.Get(),prefix,cb.Get(),start+prefix,slots-prefix);
    if(vi.jitter)copyRegisters(replayConstants.Get(),vi.jitter,emptyOrigin.Get(),0,1);
    Ref<ID3D11RasterizerState> rs;
    c->RSGetState(&rs);
    D3D11_VIEWPORT lightVP{0,0,float(nativeSide),float(nativeSide),0,1};
    c->RSSetViewports(1,&lightVP);
    c->RSSetState(raster.Get());
    c->OMSetRenderTargets(0,nullptr,maps[write].solid.ds.Get());
    c->OMSetBlendState(nullptr,nullptr,~0u);
    c->OMSetDepthStencilState(depth.Get(),0);
    c->VSSetConstantBuffers(0,1,replayConstants.GetAddressOf());
    draw();
    lightPass.restore();
    c->VSSetConstantBuffers1(0,1,cb.GetAddressOf(),&start,&count);
    c->RSSetViewports(1,&vp);
    c->RSSetState(rs.Get());
    if(auto exposureShader=sceneMask(vi.layout,alpha)){
        // Some packs supply no exposure varyings. Clear on the first
        // contributing draw so earlier unmasked sections stay neutral.
        if(!cameraFlags[3]){
            float full[]={1,0,0,0};
            c->ClearRenderTargetView(exposure.rt.Get(),full);
            cameraFlags[3]=1;
        }
        c->OMSetRenderTargets(1,exposure.rt.GetAddressOf(),ds.Get());
        c->OMSetDepthStencilState(equalDepth.Get(),0);
        c->PSSetShader(exposureShader,nullptr,0);
        draw();
        c->PSSetShader(ps,nullptr,0);
    }
    c->OMSetRenderTargets(1,rt.GetAddressOf(),ds.Get());
    c->OMSetDepthStencilState(zs,stencil);
    c->OMSetBlendState(blend,factors,mask);
    ++draws;++replays;++solidDraws;++diag.f.solid;
    alphaCount+=alpha;
    return true;
}
