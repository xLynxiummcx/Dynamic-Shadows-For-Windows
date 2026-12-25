// Exercise the production depth path without TEXCOORD3, fog or lightmap
// outputs. A pack-specific pixel discard must also cut a hole in the map.
int testDepthPort(Renderer& r,bool bench=false,const char* output=nullptr){
    auto c=r.c.Get();
    auto d=r.d.Get();
    CHECK(r.sceneReady);
    const char* hlsl=R"(
    cbuffer Params:register(b0){float4 m[16];}
    struct V{float4 pos:SV_Position;float2 local:PACKDATA0;};
    V main(float4 color:COLOR0,float3 p:POSITION0,float2 uv:TEXCOORD0,float2 light:TEXCOORD1){
        V o;
        float4 model=p.x*m[8]+p.y*m[9]+p.z*m[10]+m[11];
        float4 view=model.x*m[4]+model.y*m[5]+model.z*m[6]+m[7];
        o.pos=view.x*m[0]+view.y*m[1]+view.z*m[2]+m[3];
        o.local=float2(p.y,p.z);
        return o;
    }
    float4 paint(V i):SV_Target{
        #ifndef BENCHMARK
        if(i.local.x>-2 && i.local.y>0)discard;
        #endif
        return float4(1,.8,.6,.4);
    })";
    Ref<ID3DBlob> vert,frag;
    CHECK(SUCCEEDED(D3DCompile(hlsl,strlen(hlsl),nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&vert,nullptr)));
    D3D_SHADER_MACRO defs[]={{"BENCHMARK","1"},{nullptr,nullptr}};
    CHECK(SUCCEEDED(D3DCompile(hlsl,strlen(hlsl),nullptr,bench?defs:nullptr,nullptr,"paint","ps_5_0",0,0,&frag,nullptr)));
    auto vi=terrain::classify(vert->GetBufferPointer(),vert->GetBufferSize());
    CHECK(vi.cameraMode==2 && vi.layout==-1);
    Ref<VertexShader> vs;
    Ref<PixelShader> ps;
    CHECK(SUCCEEDED(d->CreateVertexShader(vert->GetBufferPointer(),vert->GetBufferSize(),nullptr,&vs)));
    CHECK(SUCCEEDED(d->CreatePixelShader(frag->GetBufferPointer(),frag->GetBufferSize(),nullptr,&ps)));
    D3D11_INPUT_ELEMENT_DESC fields[]={
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0},
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,16},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,28},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,36}};
    Ref<ID3D11InputLayout> input;
    CHECK(SUCCEEDED(d->CreateInputLayout(fields,4,vert->GetBufferPointer(),vert->GetBufferSize(),&input)));
    float vertices[12][11]{};
    for(int i=0;i<12;i++){
        auto v=vertices[i];
        int k=i%6;
        float size=i>=6?.8f:4.f;
        v[4]=(k==1||k>=4)?size:-size;
        v[5]=i>=6?-1.f:-3.f;
        v[6]=(k==2||k==3||k==5)?size:-size;
    }
    Ref<Buffer> vb,cb,clock;
    D3D11_BUFFER_DESC bd{sizeof(vertices),D3D11_USAGE_DEFAULT,D3D11_BIND_VERTEX_BUFFER};
    D3D11_SUBRESOURCE_DATA init{vertices};
    CHECK(SUCCEEDED(d->CreateBuffer(&bd,&init,&vb)));
    float data[32][4]{};
    auto m=data+16;
    // Orthographic projection with a separate rotated view.
    m[0][0]=m[1][1]=.25f;m[2][2]=.25f;m[3][3]=1;
    m[4][0]=1;m[5][2]=-1;m[6][1]=1;m[7][3]=1;
    for(int j=0;j<4;j++)m[8+j][j]=1;
    bd.ByteWidth=sizeof data;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    init.pSysMem=data;
    CHECK(SUCCEEDED(d->CreateBuffer(&bd,&init,&cb)));
    data[6][0]=.125f;
    CHECK(SUCCEEDED(d->CreateBuffer(&bd,&init,&clock)));
    for(UINT samples:{1u,4u}){
    TextureTarget color,z;
    UINT width=bench?1920:128,height=bench?1080:128;
    CHECK(color.make(d,width,height,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{},true,samples));
    CHECK(z.make(d,width,height,DXGI_FORMAT_R24G8_TYPELESS,DXGI_FORMAT_R24_UNORM_X8_TYPELESS,DXGI_FORMAT_D24_UNORM_S8_UINT,false,samples));
    D3D11_TEXTURE2D_DESC desc{};
    color.tex->GetDesc(&desc);
    Ref<Texture2D> resolved;
    desc.SampleDesc.Count=1;
    CHECK(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&resolved)));
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=0;
    Ref<Texture2D> read;
    CHECK(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&read)));
    c->ClearState();
    D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1};
    UINT stride=44,offset=0,first=16,count=16;
    c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    c->IASetInputLayout(input.Get());
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(vs.Get(),nullptr,0);
    c->VSSetConstantBuffers(0,1,clock.GetAddressOf());
    r.captureClock();
    c->VSSetConstantBuffers1(0,1,cb.GetAddressOf(),&first,&count);
    c->PSSetShader(ps.Get(),nullptr,0);
    c->RSSetState(r.raster.Get());
    c->RSSetViewports(1,&viewport);
    c->OMSetRenderTargets(1,color.rt.GetAddressOf(),z.ds.Get());
    if(bench){
        Ref<ID3D11Query> timer,start,resolve,end;
        D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT};
        CHECK(SUCCEEDED(d->CreateQuery(&query,&timer)));
        query.Query=D3D11_QUERY_TIMESTAMP;
        CHECK(SUCCEEDED(d->CreateQuery(&query,&start))&&SUCCEEDED(d->CreateQuery(&query,&end)));
        CHECK(SUCCEEDED(d->CreateQuery(&query,&resolve)));
        std::vector<double> times,terrain;
        for(int frame=0;frame<121;frame++){
            c->ClearDepthStencilView(z.ds.Get(),1,1,0);
            c->Begin(timer.Get());c->End(start.Get());
            r.nativeDraw(SolidPS,[&]{c->Draw(6,0);},false,-1,true,0,&vi);
            r.nativeDraw(SolidPS,[&]{c->Draw(6,6);},false,-1,true,0,&vi);
            CHECK(r.scenePending);
            c->End(resolve.Get());
            r.finishTerrain();
            c->End(end.Get());c->End(timer.Get());
            r.present();
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT info{};
            UINT64 a=0,b=0,middle=0;
            auto waitFor=[&](ID3D11Query* q,auto& data){
                for(int attempt=0;attempt<5000;attempt++){
                    HRESULT hr=c->GetData(q,&data,sizeof data,0);
                    if(hr!=S_FALSE)return hr==S_OK;
                    Sleep(1);
                }
                return false;
            };
            CHECK(waitFor(timer.Get(),info)&&waitFor(start.Get(),a)&&waitFor(resolve.Get(),middle)&&waitFor(end.Get(),b));
            if(!info.Disjoint&&frame>=20){
                times.push_back(1e6*double(b-middle)/info.Frequency);
                terrain.push_back(1e6*double(b-a)/info.Frequency);
            }
        }
        CHECK(times.size()>90);
        std::sort(times.begin(),times.end());
        std::sort(terrain.begin(),terrain.end());
        printf("DX11 terrain including resolve median %.2f us\n",terrain[terrain.size()/2]);
        printf("DX11 1080p resolve median %.2f us p90 %.2f us\n",times[times.size()/2],times[times.size()*9/10]);
        c->CopyResource(read.Get(),color.tex.Get());
        D3D11_MAPPED_SUBRESOURCE image{};
        CHECK(SUCCEEDED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&image)));
        auto row=static_cast<const BYTE*>(image.pData)+540*image.RowPitch;
        int left=row[480*4],right=row[1440*4];
        if(output){
            std::ofstream file(output,std::ios::binary);
            for(UINT y=0;y<height;y++)
                CHECK(file.write(static_cast<const char*>(image.pData)+y*image.RowPitch,width*4));
        }
        c->Unmap(read.Get(),0);
        printf("DX11 shadow check %d %d\n",left,right);
        CHECK(std::min(left,right)<150&&std::max(left,right)==255);
        return 0;
    }
    c->ClearDepthStencilView(z.ds.Get(),1,1,0);
    auto previous=resolves.load();
    r.nativeDraw(SolidPS,[&]{c->Draw(12,0);},false,-1,true,0,&vi);
    CHECK(r.scenePending&&r.directDepth&&!r.depthSource);
    r.finishTerrain();
    CHECK(!r.directDepth);
    r.present();
    CHECK(resolves.load()==previous+1);
    Ref<Buffer> restored;
    UINT from=0,length=0;
    c->VSGetConstantBuffers1(0,1,&restored,&from,&length);
    CHECK(restored==cb && from==first && length==count);
    Ref<PixelShader> restoredPS;
    c->PSGetShader(&restoredPS,nullptr,nullptr);
    CHECK(restoredPS==ps);
    if(samples>1)c->ResolveSubresource(resolved.Get(),0,color.tex.Get(),0,desc.Format);
    c->CopyResource(read.Get(),samples>1?resolved.Get():color.tex.Get());
    D3D11_MAPPED_SUBRESOURCE pixels{};
    CHECK(SUCCEEDED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
    auto pixel=[&](int x,int y){return static_cast<BYTE*>(pixels.pData)+y*pixels.RowPitch+x*4;};
    int shadow=pixel(96,70)[0],hole=pixel(96,58)[0],alpha=pixel(96,70)[3];
    c->Unmap(read.Get(),0);
    printf("Depth replay shadow %d discarded %d alpha %d\n",shadow,hole,alpha);
    CHECK(shadow<120 && hole==255 && alpha==102);
    // Compare the optimized filter with the full history path. A tile
    // marked as retained forces every tap to be evaluated.
    auto bounds=r.tileBounds[r.write];
    CHECK(bounds&&r.tileWrites[r.write]);
    Ref<ID3D11Resource> tileResource;
    bounds->GetResource(&tileResource);
    Ref<Texture2D> tileTexture;
    CHECK(SUCCEEDED(tileResource.As(&tileTexture)));
    D3D11_TEXTURE2D_DESC tileDesc{};
    tileTexture->GetDesc(&tileDesc);
    Ref<Texture2D> forced;
    Ref<ShaderView> forcedView;
    Ref<ID3D11UnorderedAccessView> forcedWrite;
    CHECK(SUCCEEDED(d->CreateTexture2D(&tileDesc,nullptr,&forced)));
    CHECK(SUCCEEDED(d->CreateShaderResourceView(forced.Get(),nullptr,&forcedView)));
    CHECK(SUCCEEDED(d->CreateUnorderedAccessView(forced.Get(),nullptr,&forcedWrite)));
    const UINT retained[4]={UINT_MAX,UINT_MAX,UINT_MAX,UINT_MAX};
    c->ClearUnorderedAccessViewUint(forcedWrite.Get(),retained);
    std::vector<BYTE> reference(width*height*4);
    CHECK(SUCCEEDED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
    for(UINT y=0;y<height;y++)memcpy(reference.data()+y*width*4,pixel(0,y),width*4);
    c->Unmap(read.Get(),0);
    const int slot=r.write;
    r.tileBounds[slot]=forcedView;
    c->VSSetConstantBuffers(0,1,clock.GetAddressOf());
    r.captureClock();
    c->VSSetConstantBuffers1(0,1,cb.GetAddressOf(),&first,&count);
    c->ClearDepthStencilView(z.ds.Get(),1,1,0);
    r.nativeDraw(SolidPS,[&]{c->Draw(12,0);},false,-1,true,0,&vi);
    r.present();
    r.tileBounds[slot]=bounds;
    if(samples>1)c->ResolveSubresource(resolved.Get(),0,color.tex.Get(),0,desc.Format);
    c->CopyResource(read.Get(),samples>1?resolved.Get():color.tex.Get());
    CHECK(SUCCEEDED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
    for(UINT y=0;y<height;y++)CHECK(!memcmp(reference.data()+y*width*4,pixel(0,y),width*4));
    c->Unmap(read.Get(),0);
    // Only the receiving ground is submitted for the next eight frames.
    // Keep the blocker without filling the pixel shader's hole.
    D3D11_TEXTURE2D_DESC depthDesc{};
    z.tex->GetDesc(&depthDesc);
    depthDesc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    D3D11_DEPTH_STENCIL_VIEW_DESC depthView{};
    z.ds->GetDesc(&depthView);
    Ref<Texture2D> copyOnly;
    Ref<DepthView> copyDS;
    CHECK(SUCCEEDED(d->CreateTexture2D(&depthDesc,nullptr,&copyOnly)));
    CHECK(SUCCEEDED(d->CreateDepthStencilView(copyOnly.Get(),&depthView,&copyDS)));
    c->OMSetRenderTargets(1,color.rt.GetAddressOf(),copyDS.Get());
    for(int missing=0;missing<8;++missing){
    c->VSSetConstantBuffers(0,1,clock.GetAddressOf());
    r.captureClock();
    c->VSSetConstantBuffers1(0,1,cb.GetAddressOf(),&first,&count);
    c->ClearDepthStencilView(copyDS.Get(),1,1,0);
    r.nativeDraw(SolidPS,[&]{c->Draw(6,0);},false,-1,true,0,&vi);
    CHECK(!r.directDepth&&r.depthSource==copyOnly);
    r.present();
    if(samples>1)c->ResolveSubresource(resolved.Get(),0,color.tex.Get(),0,desc.Format);
    c->CopyResource(read.Get(),samples>1?resolved.Get():color.tex.Get());
    CHECK(SUCCEEDED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
    shadow=pixel(96,70)[0];hole=pixel(96,58)[0];alpha=pixel(96,70)[3];
    c->Unmap(read.Get(),0);
    printf("Depth interruption %ux shadow %d hole %d alpha %d\n",samples,shadow,hole,alpha);
    CHECK(shadow<120 && hole==255 && alpha==102);
    }
    c->ClearState();
    }
    return 0;
}
