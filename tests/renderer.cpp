#include <fstream>
#define DS_TEST
#include "../src/renderer.hpp"
#include "../src/panel.hpp"

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            fprintf(stderr, "Line %d failed: %s\n", __LINE__, #condition);                                   \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

#include "scene.hpp"
int main(int argc,char** argv) {
    if(argc>1&&std::string_view(argv[1])=="bench"){
        Ref<Device> gpu;
        Ref<Context> immediate;
        CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
                                          D3D11_SDK_VERSION,&gpu,nullptr,&immediate)));
        settings.cfg.azimuth=90;settings.cfg.elevation=45;settings.cfg.tilt=0;
        settings.cfg.strength=.8f;settings.cfg.shadowDist=16;settings.resolution=1536;
        settings.cfg.softness=argc>2?float(atof(argv[2])):.85f;
        settings.sun.dayCycle=false;
        settings.syncSun();
        Renderer renderer;
        CHECK(renderer.init(immediate.Get())&&renderer.initNative());
        return testDepthPort(renderer,true,argc>3?argv[3]:nullptr);
    }
    for (size_t i = 1; i < std::size(shaders); ++i)
        CHECK(memcmp(shaders[i - 1].id, shaders[i].id, 16) < 0);
    wchar_t path[MAX_PATH]{};
    CHECK(GetFullPathNameW(L"settings-test.ini", MAX_PATH, path, nullptr));
    { std::ofstream file("settings-test.ini");
      file << "[Shadows]\npreset=3\nstrength=8\nazimuth=bad\nday_cycle=0\nelevation=45\n"; }
    Settings custom;
    custom.readWide(path);
    CHECK(custom.resolution==3072 && custom.cfg.shadowDist==128);
    CHECK(custom.cfg.strength==1 && custom.sun.azimuth==90 && !custom.sun.dayCycle);
    CHECK(std::abs(shadow::computeSun(custom.sun).dir[1]-.7071f)<.001f);
    panel::Panel gui;
    Renderer sample;
    sample.nativeReady=true;
    sample.skySeen=true;
    sample.present();
    CHECK(panel::detect(settings,&sample)==panel::Status::Waiting);
    sample.active=true;
    sample.present();
    CHECK(panel::detect(settings,&sample)==panel::Status::Sky);
    sample.clockAge=0;
    CHECK(panel::detect(settings,&sample)==panel::Status::Clock);
    for(int i=0;i<3;i++){sample.active=true;sample.present();}
    CHECK(panel::detect(settings,&sample)==panel::Status::NoSky);
    CHECK(panel::detect(custom,&sample)==panel::Status::Fixed);
    for(int i=0;i<3;i++)sample.present();
    CHECK(panel::detect(custom,&sample)==panel::Status::Waiting);
    gui.click(254,136);
    CHECK(gui.draft.resolution==1536 && gui.dragging==-1);
    gui.adjust(2,0,-10);
    CHECK(gui.draft.resolution==256);
    gui.click(246,108);
    CHECK(gui.draft.resolution==3072 && gui.draft.cfg.shadowDist==128);
    gui.key(VK_TAB);
    gui.key(VK_SPACE);
    CHECK(!gui.draft.sun.dayCycle);
    gui.click(164,162);
    CHECK(gui.draft.sun.elevation==48);
    gui.select(2);
    gui.click(139,81);
    CHECK(std::abs(gui.draft.cfg.strength-.26f)<.001f);
    gui.click(246,51);
    CHECK(gui.tab==4);
    gui.click(114,80);
    gui.stopDrag();
    gui.click(164,108);
    gui.stopDrag();
    gui.click(257,135);
    gui.click(214,162);
    gui.stopDrag();
    CHECK(gui.draft.gui.scale==80 && gui.draft.gui.opacity==70);
    CHECK(gui.draft.gui.corner==1 && gui.draft.gui.margin==48);
    gui.click(226,254);
    CHECK(panel::state==1 && !gui.dirty);
    CHECK(panel::pending.save(path));
    Settings saved;
    saved.readWide(path);
    CHECK(saved.resolution==3072 && saved.sun.elevation==48 && !saved.sun.dayCycle);
    CHECK(std::abs(saved.cfg.strength-.26f)<.001f);
    panel::state=2;
    CHECK(saved.gui.scale==80 && saved.gui.opacity==70 && saved.gui.corner==1 && saved.gui.margin==48);
    gui.click(36,254);
    CHECK(gui.draft.gui.scale==100 && gui.draft.sameRenderer(saved));
    gui.key(VK_TAB);
    CHECK(gui.tab==0);
    gui.click(36,254);
    CHECK(gui.draft.resolution==1536 && gui.draft.sun.dayCycle);
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO bitmap{};
    bitmap.bmiHeader={sizeof(BITMAPINFOHEADER),panel::width,-panel::height,1,32,BI_RGB};
    void* bits=nullptr;
    auto image=CreateDIBSection(dc,&bitmap,DIB_RGB_COLORS,&bits,nullptr,0);
    CHECK(dc && image && bits);
    auto prior=SelectObject(dc,image);
    for(int tab=0;tab<5;tab++){
        gui.select(tab);
        gui.paint(dc);
        GdiFlush();
        CHECK(GetPixel(dc,22+tab*52,63)==panel::ink);
        if(!tab || tab==4){
            std::ofstream preview(tab?"gui.bgra":"panel.bgra",std::ios::binary);
            preview.write(static_cast<char*>(bits),panel::width*panel::height*4);
        }
    }
    SelectObject(dc,prior);DeleteObject(image);DeleteDC(dc);
    Ref<Device> device;
    Ref<Context> context;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                      D3D11_SDK_VERSION, &device, nullptr, &context)));
    settings.cfg.azimuth=90;
    settings.cfg.tilt=0;
    Renderer renderer;
    CHECK(renderer.init(context.Get()));
    CHECK(renderer.initNative());
    CHECK(renderer.maps[0].solid.ds && renderer.maps[1].solid.ds);
    // A floating square two blocks above a flat floor. Move the sky quad
    // between hemispheres and read both possible shadow positions back.
    const std::string signature=std::string(nativeLightCode).substr(0,std::string_view(nativeLightCode).find("struct Sky"));
    const std::string scene=signature+R"(
    cbuffer Frame : register(b1) {uint frame;uint casterOnly;};
    Terrain terrain(uint id:SV_VertexID) {
        float2 corner[6]={float2(-1,-1),float2(1,-1),float2(-1,1),
                          float2(-1,1),float2(1,-1),float2(1,1)};
        bool top=id>=6 || casterOnly!=0;
        float2 xz=corner[id%6]*(top?.6:4);
        Terrain t=(Terrain)0;
        t.pos=float4(xz/4,top?.25:.75,1);
        float3 world=float3(xz.x,top?-1:-3,xz.y);
        #if LAYOUT >= 2
        t.local=world;
        t.atlasUV.zw=float2(0,1);
        #if LAYOUT == 3
        t.transformed=world;
        #endif
        #else
        t.world=world;
        t.lightmap=float2(0,1);
        #endif

        return t;
    }
    struct Sky {float4 pos:SV_Position;float4 color:COLOR0;float2 uv:TEXCOORD0;float3 world:TEXCOORD3;};

    Sky sky(uint id:SV_VertexID) {
        Sky s=(Sky)0;
        float signX=frame==0?1:-1;
        float2 uv=float2(id%3==1,id%3==2);
        s.uv=uv*(frame==2?.25:1);
        s.world=float3(signX*10+uv.x,10-signX*uv.x,uv.y);
        s.pos=float4(0,0,0,1);
        return s;
    }
    float4 white():SV_Target{return 1;}
    )";
    Ref<VertexShader> terrain, sky;
    Ref<PixelShader> white;
    for (auto name : {"terrain","sky","white"}) {
        Ref<ID3DBlob> code, error;
        bool pixel = name[0]=='w';
        auto hr=D3DCompile(scene.data(),scene.size(),nullptr,nullptr,nullptr,name,
                           pixel?"ps_5_0":"vs_5_0",0,0,&code,&error);
        if (error) fprintf(stderr,"%s",(char*)error->GetBufferPointer());
        CHECK(SUCCEEDED(hr));
        CHECK(!terrain::classify(code->GetBufferPointer(),code->GetBufferSize()).role);
        if (pixel)
            CHECK(SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&white)));
        else
            CHECK(SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,
                                                       name[0]=='s'?&sky:&terrain)));
    }
    TextureTarget color,z;
    CHECK(color.make(device.Get(),128,128,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{},true));
    CHECK(z.make(device.Get(),128,128,DXGI_FORMAT_R32_TYPELESS,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_D32_FLOAT));
    D3D11_TEXTURE2D_DESC desc{};
    color.tex->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Ref<Texture2D> read;
    CHECK(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&read)));
    D3D11_VIEWPORT vp{0,0,128,128,0,1};
    context->RSSetViewports(1,&vp);
    context->RSSetState(renderer.raster.Get());
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->PSSetShader(white.Get(),nullptr,0);
    context->OMSetRenderTargets(1,color.rt.GetAddressOf(),z.ds.Get());
    Ref<Buffer> frame;
    D3D11_BUFFER_DESC bd{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
    CHECK(SUCCEEDED(device->CreateBuffer(&bd,nullptr,&frame)));
    context->VSSetConstantBuffers(1,1,frame.GetAddressOf());
    TextureTarget atlas;
    CHECK(atlas.make(device.Get(),1,1,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{},true));
    float opaque[]={1,1,1,1};
    context->ClearRenderTargetView(atlas.rt.Get(),opaque);
    context->PSSetShaderResources(1,1,atlas.srv.GetAddressOf());
    D3D11_SAMPLER_DESC sd{};
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
    Ref<ID3D11SamplerState> sampler;
    CHECK(SUCCEEDED(device->CreateSamplerState(&sd,&sampler)));
    context->PSSetSamplers(1,1,sampler.GetAddressOf());
    float identity[64]{};
    for(int offset:{16,32})for(int j=0;j<4;j++)identity[offset+5*j]=1;
    D3D11_SUBRESOURCE_DATA initial{identity};
    Ref<Buffer> model;
    bd.ByteWidth=sizeof identity;
    CHECK(SUCCEEDED(device->CreateBuffer(&bd,&initial,&model)));
    context->VSSetConstantBuffers(0,1,model.GetAddressOf());
    // The VS exports camera-relative world coordinates. Vary the first
    // section and the caster mesh origin without moving the scene. A
    // one-block mesh offset must not be subtracted from its world position.
    TextureTarget z24;
    CHECK(z24.make(device.Get(),128,128,DXGI_FORMAT_R24G8_TYPELESS,
                   DXGI_FORMAT_R24_UNORM_X8_TYPELESS,DXGI_FORMAT_D24_UNORM_S8_UINT));
    for(auto view:{z24.ds.Get(),z.ds.Get()}){
        context->OMSetRenderTargets(1,color.rt.GetAddressOf(),view);
        CHECK(renderer.currentSolids);
        UINT data[4]{};
        context->UpdateSubresource(frame.Get(),0,nullptr,data,0,0);
        context->VSSetShader(sky.Get(),nullptr,0);
        renderer.nativeDraw(SunPS,[&]{context->Draw(3,0);});
        context->VSSetShader(terrain.Get(),nullptr,0);
        auto section=[&](bool caster,float origin){
            identity[44]=origin;
            context->UpdateSubresource(model.Get(),0,nullptr,identity,0,0);
            data[1]=caster;
            context->UpdateSubresource(frame.Get(),0,nullptr,data,0,0);
            renderer.nativeDraw(SolidPS,[&]{context->Draw(6,0);},false,0,false,0,nullptr,nullptr,6);
        };
        BYTE baseline[128]{};
        int peak=0;
        for(int step=0;step<12;step++){
            context->ClearDepthStencilView(view,1,1,0);
            auto priorResolves=resolves.load();
            if(step%3==1){section(true,16);section(false,0);}
            else {section(false,0);section(true,step%3==2?17.f:16.f);}
            renderer.present();
            CHECK(resolves.load()==priorResolves+1);
            context->CopyResource(read.Get(),color.tex.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            CHECK(SUCCEEDED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
            auto row=static_cast<BYTE*>(pixels.pData)+64*pixels.RowPitch;
            for(int x=0;x<128;x++){
                if(!step)baseline[x]=row[4*x];
                peak=std::max(peak,std::abs(int(row[4*x])-baseline[x]));
            }
            context->Unmap(read.Get(),0);
        }
        printf("Section order peak shadow variation: %d/255, left %d right %d center %d\n",peak,baseline[32],baseline[96],baseline[64]);
        CHECK(baseline[32]<110 && baseline[96]==255 && peak<=1);
        // Reproduce terrain that uses a depth prepass followed by an
        // opaque color pass with EQUAL and depth writes disabled.
        context->ClearDepthStencilView(view,1,1,0);
        UINT prepass[4]{};
        identity[44]=16;
        context->UpdateSubresource(model.Get(),0,nullptr,identity,0,0);
        context->UpdateSubresource(frame.Get(),0,nullptr,prepass,0,0);
        context->Draw(12,0);
        context->OMSetDepthStencilState(renderer.equalDepth.Get(),0);
        auto replayBefore=replays.load();
        renderer.nativeDraw(SolidPS,[&]{context->Draw(12,0);},false,0,true);
        CHECK(replays.load()==replayBefore+1);
        context->OMSetDepthStencilState(nullptr,0);
        renderer.present();
        CHECK(renderer.mesh.ready);
        auto cacheFrame=[&](float offset,bool add,bool replace){
            context->ClearDepthStencilView(view,1,1,0);
            section(false,offset);
            if(add)section(true,16+offset);
            if(replace)section(false,16+offset);
            renderer.present();
            context->CopyResource(read.Get(),color.tex.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            if(FAILED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)))return -1;
            auto row=static_cast<BYTE*>(pixels.pData)+64*pixels.RowPitch;
            int result=row[(32+int(offset*16))*4];
            context->Unmap(read.Get(),0);
            return result;
        };
        renderer.validHistory=false;
        int live=cacheFrame(0,true,false);
        CHECK(live>95 && live<110);
        for(int step=1;step<=32;++step){
            float offset=(step<=16?-step:step-32)/16.f;
            CHECK(std::abs(cacheFrame(offset,false,false)-live)<=2);
        }
        CHECK(cacheFrame(0,false,true)==255);
        CHECK(cacheFrame(0,false,false)==255);
        CHECK(cacheFrame(0,true,false)==live);
        for(int step=1;step<=48;++step)CHECK(cacheFrame(0,false,false)==live);
        CHECK(cacheFrame(0,false,false)==255);
        CHECK(cacheFrame(0,true,false)==live);
        renderer.validHistory=false;
        CHECK(cacheFrame(0,false,false)==255);
        // The entire caster section goes empty, so it cannot submit a
        // replacement. Look down at the exposed floor through the old mesh.
        identity[0]=identity[9]=.25f;
        identity[15]=1;
        CHECK(cacheFrame(0,true,false)==live);
        CHECK(cacheFrame(0,false,false)==255);
        identity[0]=identity[9]=identity[15]=0;
        printf("Mesh replay, section replacement, expiry and invalidation passed\n");
        // Keep the depth-only fallback covered independently.
        renderer.mesh.ready=false;
        renderer.mesh.advance(false);
        // A nearby caster can disappear from the submitted list for many
        // frames. Move the receiver while the blocker is absent.
        int priorShadow=0;
        BYTE footprint[128][64]{};
        int footprintPeak=0;
        for(int step=0;step<23;++step){
            context->ClearDepthStencilView(view,1,1,0);
            section(false,step>1?-.0625f*(step-1):0);
            if(step<=1)section(true,16);
            renderer.present();
            context->CopyResource(read.Get(),color.tex.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            CHECK(SUCCEEDED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
            auto row=static_cast<BYTE*>(pixels.pData)+64*pixels.RowPitch;
            int shadow=row[(32-(step>1?step-1:0))*4],outside=row[96*4];
            int vacated=row[39*4];
            // Follow the entire patch, including partial coverage at its edges.
            if(step>=1 && step<=13)for(int y=0;y<128;y++){
                auto line=static_cast<BYTE*>(pixels.pData)+y*pixels.RowPitch;
                for(int x=12;x<64;x++){
                    BYTE pixel=line[(x-step+1)*4];
                    if(step==1)footprint[y][x]=pixel;
                    footprintPeak=std::max(footprintPeak,std::abs(int(pixel)-footprint[y][x]));
                }
            }
            context->Unmap(read.Get(),0);
            printf("Near caster interruption %d shadow=%d outside=%d\n",step,shadow,outside);
            CHECK((step<=13?shadow<110:shadow>=priorShadow) && outside==255);
            if(step==13)CHECK(vacated==255);
            if(step==22)CHECK(shadow==255);
            priorShadow=shadow;
        }
        printf("Moving interrupted patch peak variation: %d/255\n",footprintPeak);
        CHECK(footprintPeak<=3);
        renderer.mesh.ready=true;
        // A camera occlusion predicate can suppress the entire draw even
        // when the geometry casts onto a visible receiver. Start cold.
        renderer.validHistory=false;
        context->ClearDepthStencilView(view,1,1,0);
        section(false,0);
        D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION_PREDICATE,0};
        Ref<ID3D11Predicate> hidden,restored;
        CHECK(SUCCEEDED(device->CreatePredicate(&query,&hidden)));
        context->Begin(hidden.Get());
        context->End(hidden.Get());
        // D3D11 can predicate resource updates too. Set draw arguments
        // before enabling the camera query, just as the game does.
        prepass[1]=1;
        context->UpdateSubresource(frame.Get(),0,nullptr,prepass,0,0);
        identity[44]=16;
        context->UpdateSubresource(model.Get(),0,nullptr,identity,0,0);
        context->SetPredication(hidden.Get(),FALSE);
        auto before=renderer.predicatedCasters;
        renderer.nativeDraw(SolidPS,[&]{context->Draw(6,0);});
        BOOL value=TRUE;
        context->GetPredication(&restored,&value);
        CHECK(restored==hidden && value==FALSE && renderer.predicatedCasters==before+1);
        context->SetPredication(nullptr,FALSE);
        renderer.present();
        context->CopyResource(read.Get(),color.tex.Get());
        D3D11_MAPPED_SUBRESOURCE snapshot{};
        CHECK(SUCCEEDED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&snapshot)));
        auto line=static_cast<BYTE*>(snapshot.pData)+64*snapshot.RowPitch;
        int result=line[32*4];
        context->Unmap(read.Get(),0);
        printf("Camera-predicated caster shadow %d\n",result);
        CHECK(result<110);
        identity[44]=0;
        context->UpdateSubresource(model.Get(),0,nullptr,identity,0,0);
    }
    for(int variantIndex=0;variantIndex<9;variantIndex++){
    bool dynamic=variantIndex>=6;
    int layout=dynamic?0:variantIndex>=4?variantIndex-2:variantIndex;
    bool cutout=(variantIndex>0 && variantIndex<4) || variantIndex==7;
    // Packed opaque surfaces must cast and receive even with zero atlas alpha.
    opaque[3]=cutout?1.f:0.f;
    context->ClearRenderTargetView(atlas.rt.Get(),opaque);
    std::string src="#define LAYOUT "+std::to_string(layout)+"\n";
    if(layout)src+="#define CUTOUT 1\n";
    src+=scene;
    if(dynamic){
        std::string fields=variantIndex==8?
            "float4 pos:SV_Position;float3 local:POSITION3;float4 uv:TEXCOORD0;float4 extra:DATA4;":
            "float4 pos:SV_Position;float4 color:COLOR0;float4 fog:COLOR2;float2 lightmap:TEXCOORD1;"
            "float3 extra:TEXCOORD5;float4 data:TEXCOORD4;float3 world:TEXCOORD3;centroid float2 uv:TEXCOORD0;float3 more:TEXCOORD2;";
        src="struct Terrain {"+fields+"};\n"+scene.substr(signature.size());
        if(variantIndex==8){
            src.replace(src.find("t.world=world;"),14,"t.local=world;");
            src.replace(src.find("t.lightmap="),11,"t.uv.zw=");
        }
        src+="Terrain customVS(float4 c:COLOR0,float3 p:POSITION0,float2 uv:TEXCOORD0,float2 l:TEXCOORD1)"
             "{return terrain((uint)p.x);} float4 customPS(Terrain t):SV_Target{";
        if(cutout)src+="clip(t.uv.x-.5);";
        src+="return t.pos;}";
        Ref<ID3DBlob> vs,ps;
        CHECK(SUCCEEDED(D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,"customVS","vs_5_0",0,0,&vs,nullptr)));
        CHECK(SUCCEEDED(D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,"customPS","ps_5_0",0,0,&ps,nullptr)));
        auto vi=terrain::classify(vs->GetBufferPointer(),vs->GetBufferSize());
        auto pi=terrain::classify(ps->GetBufferPointer(),ps->GetBufferSize());
        CHECK(vi.layout>=terrain::firstAuto && vi.layout==pi.layout && pi.alphaTest==cutout);
        layout=vi.layout;
    }
    Ref<ID3DBlob> blob;
    CHECK(SUCCEEDED(D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,"terrain","vs_5_0",0,0,&blob,nullptr)));
    Ref<VertexShader> variant;
    CHECK(SUCCEEDED(device->CreateVertexShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&variant)));
    auto submit=[&]{renderer.nativeDraw(cutout?CutoutPS:SolidPS,[&]{context->Draw(12,0);},false,layout,true);};
    for (int pass=0;pass<2;pass++) {
    renderer.currentSolids = pass==0;
    renderer.validHistory = false;
    for (UINT i=0;i<3;i++) {
        UINT data[4]={i};
        context->UpdateSubresource(frame.Get(),0,nullptr,data,0,0);
        context->ClearDepthStencilView(z.ds.Get(),1,1,0);
        context->VSSetShader(sky.Get(),nullptr,0);
        renderer.nativeDraw(SunPS,[&]{context->Draw(3,0);});
        context->VSSetShader(variant.Get(),nullptr,0);
        submit();
        renderer.present();
        if (pass==1) {
            renderer.present(); // Extra presentation without terrain must preserve history.
            CHECK(renderer.validHistory);
            context->ClearDepthStencilView(z.ds.Get(),1,1,0);
            submit();
            renderer.present();
        }
        context->CopyResource(read.Get(),color.tex.Get());
        D3D11_MAPPED_SUBRESOURCE pixels{};
        CHECK(SUCCEEDED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
        auto row=static_cast<BYTE*>(pixels.pData)+64*pixels.RowPitch;
        int left=row[32*4],right=row[96*4];
        context->Unmap(read.Get(),0);
        printf("layout %d frame %u left %d right %d\n",layout,i,left,right);
        if(i==0) CHECK(left>95 && left<110 && right==255);
        if(i==1) CHECK(right>95 && right<110 && left==255);
        if(i==2) CHECK(right>155 && right<175 && left==255);
        if(variantIndex==4 && i==0){
            // Translate the packed model in sub-texel steps while keeping
            // the test camera aimed at it. The shadow edge should stay put.
            BYTE baseline[48]{};
            int peak=0;
            for(int step=0;step<=12;step++){
                identity[28]=-.03125f*step;
                context->UpdateSubresource(model.Get(),0,nullptr,identity,0,0);
                context->ClearDepthStencilView(z.ds.Get(),1,1,0);
                submit();
                renderer.present();
                context->CopyResource(read.Get(),color.tex.Get());
                CHECK(SUCCEEDED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
                row=static_cast<BYTE*>(pixels.pData)+64*pixels.RowPitch;
                for(int x=0;x<48;x++){
                    if(!step)baseline[x]=row[x*4];
                    peak=std::max(peak,std::abs(int(row[x*4])-baseline[x]));
                }
                context->Unmap(read.Get(),0);
            }
            printf("Moving camera peak shadow variation: %d/255\n",peak);
            CHECK(peak<=3);
            identity[28]=0;
            context->UpdateSubresource(model.Get(),0,nullptr,identity,0,0);
        }
    }
    }
    }
    // Unwrap a cliff into screen strips so all face orientations can be
    // sampled without the upper step hiding the lower one from the camera.
    std::string cliffSource=signature+R"(
    Terrain cliff(uint id:SV_VertexID){
        float2 corners[6]={float2(-1,-1),float2(1,-1),float2(-1,1),
                           float2(-1,1),float2(1,-1),float2(1,1)};
        float2 p=corners[id%6];
        uint strip=id/6;
        Terrain t=(Terrain)0;
        t.pos=float4((strip+.5+.5*p.x)/3-1,p.y,.5,1);
        t.lightmap=float2(0,1);
        // Light comes from +X,+Y. A shelf covers the lower step and
        // its vertical face. The other three strips are in open space.
        if(strip==0)t.world=float3(p.x*.5,-2,-3+p.y*.5);
        if(strip==1)t.world=float3(p.x*.5,-1.5+p.y*.5,-3.5);
        if(strip==2)t.world=float3(1+p.x*1.5,-1,-3+p.y);
        if(strip==3)t.world=float3(p.x*.5,-1.5+p.y*.5,-7);
        if(strip==4)t.world=float3(-3,-1.5+p.y*.5,-10+p.x);
        if(strip==5)t.world=float3(3,-1.5+p.y*.5,-13+p.x);
        return t;
    })";
    Ref<ID3DBlob> cliffCode;
    Ref<VertexShader> cliff;
    CHECK(SUCCEEDED(D3DCompile(cliffSource.data(),cliffSource.size(),nullptr,nullptr,nullptr,
                              "cliff","vs_5_0",0,0,&cliffCode,nullptr)));
    CHECK(SUCCEEDED(device->CreateVertexShader(cliffCode->GetBufferPointer(),cliffCode->GetBufferSize(),nullptr,&cliff)));
    UINT noonSide[4]{};
    context->UpdateSubresource(frame.Get(),0,nullptr,noonSide,0,0);
    for(bool current:{false,true}){
        renderer.currentSolids=current;
        renderer.validHistory=false;
        for(int j=0;j<2;j++){
            context->ClearDepthStencilView(z.ds.Get(),1,1,0);
            context->VSSetShader(sky.Get(),nullptr,0);
            renderer.nativeDraw(SunPS,[&]{context->Draw(3,0);});
            context->VSSetShader(cliff.Get(),nullptr,0);
            renderer.nativeDraw(SolidPS,[&]{context->Draw(36,0);});
            renderer.present();
        }
        context->CopyResource(read.Get(),color.tex.Get());
        D3D11_MAPPED_SUBRESOURCE pixels{};
        CHECK(SUCCEEDED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)));
        auto row=static_cast<BYTE*>(pixels.pData)+64*pixels.RowPitch;
        int face[6]{};
        for(int j=0;j<6;j++)face[j]=row[4*((2*j+1)*128/12)];
        context->Unmap(read.Get(),0);
        printf("Cliff floor %d wall %d shelf %d parallel %d facing %d away %d\n",
               face[0],face[1],face[2],face[3],face[4],face[5]);
        CHECK(face[0]<115 && abs(face[1]-face[0])<=5);
        CHECK(face[2]==255 && face[4]==255);
        CHECK(face[1]<face[3] && face[3]<245 && face[5]<face[3]);
    }
    renderer.currentSolids=false;
    // Exercise the actual constant-buffer extraction, including the horizon
    // fade and the transition from the sun to the opposite moon.
    CHECK(renderer.partial);
    Ref<Buffer> skyConstants, readLight;
    D3D11_BUFFER_DESC skyDesc{256,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
    CHECK(SUCCEEDED(device->CreateBuffer(&skyDesc,nullptr,&skyConstants)));
    D3D11_BUFFER_DESC readDesc{Renderer::trackBytes,D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ};
    CHECK(SUCCEEDED(device->CreateBuffer(&readDesc,nullptr,&readLight)));
    context->VSSetConstantBuffers(0,1,skyConstants.GetAddressOf());
    for (int k=0;k<=8;k++) {
        float constants[64]{};
        constants[24]=k/8.f;
        context->UpdateSubresource(skyConstants.Get(),0,nullptr,constants,0,0);
        renderer.nativeDraw(ClockPS,[]{});
        CHECK(renderer.clockAge==0);
        renderer.trackMotion(false,[]{},false);
        context->CopyResource(readLight.Get(),renderer.frameCB[renderer.write].Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        CHECK(SUCCEEDED(context->Map(readLight.Get(),0,D3D11_MAP_READ,0,&data)));
        auto v=static_cast<const float*>(data.pData);
        printf("time %.3f direction %.3f %.3f %.3f gain %.3f\n",v[20],v[0],v[1],v[2],v[3]);
        CHECK(std::abs(v[20]-constants[24])<.00001f);
        CHECK(std::abs(v[2])<.001f);
        if(k==0 || k==4 || k==8) CHECK(v[1]>.999f);
        if(k==1 || k==5) CHECK(v[0]<-.70f);
        if(k==3 || k==7) CHECK(v[0]>.70f);
        if(k==2) CHECK(v[0]<-.98f);
        if(k==6) CHECK(v[0]>.98f);
        if(k==2 || k==6) CHECK(v[3]<.001f);
        else CHECK(std::abs(v[3]-(k>2 && k<6?.6f:1.f))<.001f);
        context->Unmap(readLight.Get(),0);
    }
    // Stop submitting the clock after noon. Keep moving the sky quad and
    // verify the active terrain path switches to its latest orientation.
    for (UINT step=0; step<6; ++step) {
        UINT data[4]={step%2};
        context->UpdateSubresource(frame.Get(),0,nullptr,data,0,0);
        context->VSSetShader(sky.Get(),nullptr,0);
        renderer.nativeDraw(SunPS,[&]{context->Draw(3,0);});
        context->ClearDepthStencilView(z.ds.Get(),1,1,0);
        context->VSSetShader(terrain.Get(),nullptr,0);
        renderer.nativeDraw(SolidPS,[&]{context->Draw(12,0);});
        context->CopyResource(readLight.Get(),renderer.frameCB[renderer.write].Get());
        D3D11_MAPPED_SUBRESOURCE dataOut{};
        CHECK(SUCCEEDED(context->Map(readLight.Get(),0,D3D11_MAP_READ,0,&dataOut)));
        auto v=static_cast<const float*>(dataOut.pData);
        printf("clock missing frame %u, source %.1f, X %.3f Y %.3f\n",step,v[20],v[0],v[1]);
        if (step<3) CHECK(v[20]==1 && v[1]>.999f);
        else {
            CHECK(v[20]==-1 && v[1]>.70f);
            CHECK(step%2 ? v[0]<-.70f : v[0]>.70f);
        }
        context->Unmap(readLight.Get(),0);
        renderer.present();
    }
    CHECK(testDepthPort(renderer)==0);
    CHECK(device->GetDeviceRemovedReason() == S_OK);
    return 0;
}
