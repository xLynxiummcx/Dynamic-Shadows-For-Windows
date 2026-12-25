#define DS_TEST
#include "../src/renderer.hpp"
#include "../src/panel.hpp"
#include "../src/profiles.hpp"
#include "../src/d3d12.inc"
#include <dxgi1_4.h>
#ifdef DS_TEST_AGILITY
#include <d3d12sdklayers.h>
extern "C" {
__declspec(dllexport) extern const UINT D3D12SDKVersion=621;
__declspec(dllexport) extern const char* D3D12SDKPath=".\\D3D12\\";
}
#endif
#pragma comment(lib,"dxgi")
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d failed: %s\n",__LINE__,#x);return 1;}}while(false)
#define OK(x) do{auto hr_=(x);if(FAILED(hr_)){fprintf(stderr,"line %d failed %08x: %s\n",__LINE__,unsigned(hr_),#x);return 1;}}while(false)
// Optional local compatibility test. Use the installed game's actual DXIL
// for PSO creation, without embedding any game shaders in the repository.
static int checkStock(ID3D12Device* d,const std::filesystem::path& folder,UINT supported){
    using namespace ds12;
    D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,16,0,0,0},
        {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,16,0,0,0}};
    D3D12_ROOT_PARAMETER params[4]{};
    for(UINT i=0;i<2;i++){
        params[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[i].Descriptor={i,0};
        params[2+i].DescriptorTable={1,&ranges[i]};
    }
    D3D12_ROOT_SIGNATURE_DESC rd{4,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    Ref<ID3DBlob> serialized;Ref<Root> sig;
    OK(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,nullptr));
    OK(d->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&sig)));
    for(bool sky:{false,true}){
        std::ifstream file(folder/(sky?"SunMoon.material.bin":"RenderChunk.material.bin"),std::ios::binary);
        std::string data((std::istreambuf_iterator<char>(file)),{});
        std::vector<D3D12_SHADER_BYTECODE> vs,ps;
        std::set<profiles::Key> ids;
        unsigned skipped=0;
        for(size_t pos=0;(pos=data.find("DXBC",pos))!=data.npos;pos+=4){
            if(data.size()-pos<32)break;
            UINT len;memcpy(&len,data.data()+pos+24,4);
            if(len<32||len>data.size()-pos)continue;
            auto blob=std::string_view(data).substr(pos,len);
            // DXIL containers can also carry an embedded STAT bitcode
            // header. Read the program chunk from the DXBC offset table.
            UINT count;memcpy(&count,blob.data()+28,4);
            size_t chunk=blob.npos;
            for(UINT j=0;j<count&&j<(len-32)/4;j++){
                UINT off;memcpy(&off,blob.data()+32+4*j,4);
                if(off<=len-12&&(blob.substr(off,4)=="DXIL"||blob.substr(off,4)=="SHEX")){chunk=off;break;}
            }
            if(chunk==blob.npos||chunk+12>len||!ids.insert(profiles::keyOf(blob.data())).second)continue;
            if(BYTE(blob[chunk+8])>supported){++skipped;continue;}
            D3D12_SHADER_BYTECODE code{blob.data(),len};
            auto m=lookupShader(code);
            if(m&&m->camera)vs.push_back(code);
            else if(blob[chunk+10]==0)ps.push_back(code);
        }
        UINT successful=0;HRESULT last=S_OK;
        for(auto v:vs){
            auto m=lookupShader(v);
            std::vector<D3D12_INPUT_ELEMENT_DESC> inputs={
                {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0},
                {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,16},
                {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,28}};
            if(!sky)inputs.push_back({"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,36});
            if(m->instanced)for(UINT i=0;i<3;i++)
                inputs.push_back({"TEXCOORD",7-i,DXGI_FORMAT_R32G32B32A32_FLOAT,1,i*16,D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,1});
            auto pd=basePSO();
            pd.InputLayout={inputs.data(),UINT(inputs.size())};pd.pRootSignature=sig.Get();
            pd.DepthStencilState.DepthEnable=TRUE;pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
            pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            pd.VS=v;pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
            pd.DSVFormat=DXGI_FORMAT_D32_FLOAT;
            pd.BlendState.RenderTarget[0].RenderTargetWriteMask=15;
            for(auto f:ps){
                pd.PS=f;Ref<PSO> native;
                last=d->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&native));
                if(FAILED(last))continue;
                auto meta=get<Pipeline>(native.Get());CHECK(meta&&(sky?meta->disc:meta->caster));
                ++successful;break;
            }
        }
        printf("%s compatible PSOs with shadow stages: %u of %zu (%u unsupported shaders skipped)\n",sky?"SunMoon":"RenderChunk",successful,vs.size(),skipped);
        if(successful!=vs.size())printf("PS count %zu, last HRESULT %08x\n",ps.size(),unsigned(last));
        CHECK(successful==vs.size()&&successful>0);
    }
    return 0;
}
int wmain(int argc,wchar_t** argv){
    using namespace ds12;
    const bool bench=argc>3&&!wcscmp(argv[3],L"bench");
    SetErrorMode(SEM_NOGPFAULTERRORBOX|SEM_FAILCRITICALERRORS);
    setvbuf(stdout,nullptr,_IONBF,0);
#ifdef DS_TEST_AGILITY
    wchar_t exe[32768]{};
    CHECK(GetModuleFileNameW(nullptr,exe,32768));
    auto warp=std::filesystem::path(exe).parent_path()/L"D3D12/d3d10warp.dll";
    CHECK(LoadLibraryW(warp.c_str()));
    Ref<ID3D12Debug> debug;
    if(bench)puts("GPU benchmark without validation");
    else if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();
    else puts("D3D12 debug layer unavailable");
#endif
    if(argc>1){
        for(auto name:{L"RenderChunk.material.bin",L"SunMoon.material.bin"}){
            bool sky=name[0]=='S';
            std::ifstream input(std::filesystem::path(argv[1])/name,std::ios::binary);
            CHECK(input);
            std::string bytes((std::istreambuf_iterator<char>(input)),{});
            scanMaterial(bytes,sky);
            std::set<profiles::Key> regular,batch;
            for(size_t pos=0;(pos=bytes.find("DXBC",pos))!=bytes.npos;pos+=4){
                if(bytes.size()-pos<32)break;
                UINT size;memcpy(&size,bytes.data()+pos+24,4);
                if(size>bytes.size()-pos||size<32)continue;
                auto code=std::string_view(bytes).substr(pos,size);
                if(code.find("DXIL")==code.npos)continue;
                auto material=lookupShader({code.data(),size});
                if(!material||!material->camera)continue;
                CHECK(material->sky==sky);
                CHECK(material->camera==(sky?1:2));
                if(!sky)CHECK(material->jitter==(material->instanced?12u:28u));
                (material->instanced?batch:regular).insert(profiles::keyOf(code.data()));
            }
            printf("%s DXIL vertex programs: %zu regular, %zu instanced\n",sky?"Sky":"Terrain",regular.size(),batch.size());
            CHECK(!regular.empty()&&!batch.empty());
        }
    }
    Ref<IDXGIFactory4> factory;
    Ref<IDXGIAdapter> adapter;
    Ref<Dev> d;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    OK(D3D12CreateDevice(argc>2?nullptr:adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    if(bench){
        Ref<IDXGIAdapter> gpu;
        DXGI_ADAPTER_DESC desc{};
        OK(factory->EnumAdapterByLuid(d->GetAdapterLuid(),IID_PPV_ARGS(&gpu)));
        OK(gpu->GetDesc(&desc));
        printf("Adapter: %ls\n",desc.Description);
    }
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_5};
    OK(d->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&model,sizeof model));
    printf("Shader model %x\n",model.HighestShaderModel);
    CHECK(initialize(d.Get())&&install(d.Get()));
    if(argc>1)CHECK(checkStock(d.Get(),argv[1],model.HighestShaderModel)==0);
    D3D12_COMMAND_QUEUE_DESC qd{};
    Ref<ID3D12CommandQueue> q;
    OK(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&q)));
    Ref<Alloc> a;
    Ref<List> l;
    OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a)));
    OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),nullptr,IID_PPV_ARGS(&l)));
    CHECK(get<State>(l.Get()));
    Ref<Heap> rh,zh,heap,stage;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1};
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rh)));
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;hd.NumDescriptors=2;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&zh)));
    hd.Type=resources;hd.NumDescriptors=2;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&stage)));
    hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));
    CPU rt=rh->GetCPUDescriptorHandleForHeapStart(),ds=zh->GetCPUDescriptorHandleForHeapStart();
    D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
    hp.CreationNodeMask=hp.VisibleNodeMask=1;
    Ref<Resource> color,depth,read,upload;
    D3D12_RESOURCE_DESC td{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,128,128,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,
        {1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
    constexpr auto rtState=D3D12_RESOURCE_STATE_RENDER_TARGET;
    if(bench){td.Width=1920;td.Height=1080;}
    OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&td,rtState,nullptr,IID_PPV_ARGS(&color)));
    td.Format=DXGI_FORMAT_D32_FLOAT;td.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_DEPTH_WRITE,nullptr,IID_PPV_ARGS(&depth)));
    d->CreateRenderTargetView(color.Get(),nullptr,rt);
    d->CreateDepthStencilView(depth.Get(),nullptr,ds);
    CPU readDS{ds.ptr+d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV)};
    D3D12_DEPTH_STENCIL_VIEW_DESC readDesc{};
    readDesc.Format=DXGI_FORMAT_D32_FLOAT;
    readDesc.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    readDesc.Flags=D3D12_DSV_FLAG_READ_ONLY_DEPTH;
    d->CreateDepthStencilView(depth.Get(),&readDesc,readDS);
    CHECK(target(rt).resource==color.Get() && target(ds).resource==depth.Get());
    hp.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bd{D3D12_RESOURCE_DIMENSION_BUFFER,0,512*128,1,1,1,DXGI_FORMAT_UNKNOWN,
        {1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
    if(bench)bd.Width=1920*1080*4+512;
    OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&bd,destState,nullptr,IID_PPV_ARGS(&read)));
    bd.Width=512*128;
    hp.Type=D3D12_HEAP_TYPE_UPLOAD;
    OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)));
    BYTE* ptr=nullptr;
    OK(upload->Map(0,nullptr,reinterpret_cast<void**>(&ptr)));
    memset(ptr,0,4096);
    auto m=reinterpret_cast<float(*)[4]>(ptr);
    m[0][0]=m[1][1]=m[2][2]=.25f;m[3][3]=1;
    m[4][0]=1;m[5][2]=-1;m[6][1]=1;m[7][3]=1;
    for(int j=0;j<4;j++)m[8+j][j]=1;
    m[12][0]=.125f;
    auto disc=reinterpret_cast<float(*)[11]>(ptr+3072);
    for(int i=0;i<3;i++){
        float x=i==1?1.f:-1.f,z=i==2?1.f:-1.f;
        // The view used below maps (x,y,z) to (x,z,-y). The quad normal
        // points towards -X,+Y, opposite the fixed fallback direction.
        disc[i][4]=-10.f+x;disc[i][5]=z;disc[i][6]=10.f+x;
        disc[i][7]=i==1?1.f:0.f;disc[i][8]=i==2?1.f:0.f;
    }
    auto vertices=reinterpret_cast<float(*)[11]>(ptr+1024);
    for(int i=0;i<12;i++){
        int k=i%6;float size=i>=6?.8f:4.f;
        vertices[i][4]=(k==1||k>=4)?size:-size;
        vertices[i][5]=i>=6?-1.f:-3.f;
        vertices[i][6]=(k==2||k==3||k==5)?size:-size;
        reinterpret_cast<UINT16*>(ptr+2048)[i]=UINT16(i);
    }
    upload->Unmap(0,nullptr);
    auto address=upload->GetGPUVirtualAddress();
    D3D12_CONSTANT_BUFFER_VIEW_DESC cb{address,1024};
    d->CreateConstantBufferView(&cb,stage->GetCPUDescriptorHandleForHeapStart());
    d->CopyDescriptorsSimple(1,heap->GetCPUDescriptorHandleForHeapStart(),stage->GetCPUDescriptorHandleForHeapStart(),resources);
    const char source[]=R"(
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
    float4 paint(V i):SV_Target{return float4(1,.8,.6,.4);}
    )";
    Ref<ID3DBlob> vert,frag;
    OK(D3DCompile(source,sizeof source-1,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&vert,nullptr));
    OK(D3DCompile(source,sizeof source-1,nullptr,nullptr,nullptr,"paint","ps_5_0",0,0,&frag,nullptr));
    CHECK(terrain::classify(vert->GetBufferPointer(),vert->GetBufferSize()).cameraMode==2);
    D3D12_INPUT_ELEMENT_DESC input[]={
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0},
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,16},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,28},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,36}};
    Ref<ID3D12Fence> fence;
    OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    std::array<BYTE,128> edge{};
    for(UINT frame=0;frame<17;frame++){
        // Frame 5 has no sky draw. Frame 6 simulates a long gap without sky.
        presentNumber+=frame==6?9:1;
        bool scaled=frame==5,prepass=frame==6||frame==7,ms=frame==8||frame==11||frame==13;
        bool flat=frame==10||frame==11,hidden=frame==12||frame==13;
        if(frame==15||frame==16){
            // Move the camera-relative origin but keep screen coverage fixed.
            OK(upload->Map(0,nullptr,reinterpret_cast<void**>(&ptr)));
            m=reinterpret_cast<float(*)[4]>(ptr);
            m[11][0]=.027f;m[7][0]=-.027f;
            if(frame==16){
                // Turn the floor into a vertical wall facing away from the light.
                m[11][0]=m[7][0]=0;
                m[8][0]=m[9][1]=0;m[8][1]=-1;m[9][0]=1;
                m[4][0]=m[5][2]=0;m[4][2]=-1;m[5][0]=-1;
            }
            upload->Unmap(0,nullptr);
        }
        bool table=frame==1;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_CBV,1,0,0,0};
        D3D12_ROOT_PARAMETER rp{};
        if(table)rp.DescriptorTable={1,&range};
        else rp.ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        rp.ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC rd{1,&rp,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        Ref<ID3DBlob> blob;
        Ref<Root> sig;
        OK(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr));
        OK(d->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&sig)));
        auto pd=basePSO();pd.pRootSignature=sig.Get();
        pd.InputLayout={input,4};
        pd.VS=bytecode(vert.Get());pd.PS=bytecode(frag.Get());
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask=15;
        pd.DepthStencilState.DepthEnable=TRUE;
        pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS;
        pd.DSVFormat=DXGI_FORMAT_D32_FLOAT;
        pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
        Ref<Resource> msColor,msDepth;
        if(ms){
            pd.SampleDesc={4,0};
            pd.RasterizerState.MultisampleEnable=TRUE;
            D3D12_HEAP_PROPERTIES local{};local.Type=D3D12_HEAP_TYPE_DEFAULT;
            local.CreationNodeMask=local.VisibleNodeMask=1;
            auto c=color->GetDesc(),z=depth->GetDesc();
            c.Alignment=z.Alignment=0;
            c.SampleDesc=z.SampleDesc=pd.SampleDesc;
            OK(d->CreateCommittedResource(&local,D3D12_HEAP_FLAG_NONE,&c,rtState,nullptr,IID_PPV_ARGS(&msColor)));
            OK(d->CreateCommittedResource(&local,D3D12_HEAP_FLAG_NONE,&z,D3D12_RESOURCE_STATE_DEPTH_WRITE,nullptr,IID_PPV_ARGS(&msDepth)));
            D3D12_RENDER_TARGET_VIEW_DESC rtv{c.Format,D3D12_RTV_DIMENSION_TEXTURE2DMS};
            D3D12_DEPTH_STENCIL_VIEW_DESC dsv{z.Format,D3D12_DSV_DIMENSION_TEXTURE2DMS};
            d->CreateRenderTargetView(msColor.Get(),&rtv,rt);
            d->CreateDepthStencilView(msDepth.Get(),&dsv,ds);
        }else if(frame==9||frame==12||frame==14){
            d->CreateRenderTargetView(color.Get(),nullptr,rt);
            d->CreateDepthStencilView(depth.Get(),nullptr,ds);
        }
        Ref<PSO> pso,depthOnly;
        if(prepass){
            auto z=pd;
            z.BlendState.RenderTarget[0].RenderTargetWriteMask=0;
            OK(d->CreateGraphicsPipelineState(&z,IID_PPV_ARGS(&depthOnly)));
            pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
            pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_EQUAL;
        }
        OK(d->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pso)));
        auto meta=get<Pipeline>(pso.Get());CHECK(meta&&meta->caster);
        if(frame){
            printf("Resetting allocator and direct list for frame %u\n",frame);
            OK(a->Reset());
            printf("Allocator reset, tracked list reset %d\n",int((*reinterpret_cast<void***>(l.Get()))[10]==reinterpret_cast<void*>(ds12::reset)));
            OK(l->Reset(a.Get(),pso.Get()));
            CHECK(get<State>(l.Get()));
            printf("List reset, tracked draw %d\n",int((*reinterpret_cast<void***>(l.Get()))[12]==reinterpret_cast<void*>(ds12::draw)));
            transition(l.Get(),color.Get(),sourceState,ms?D3D12_RESOURCE_STATE_RESOLVE_DEST:rtState);
            if(frame==9)transition(l.Get(),depth.Get(),D3D12_RESOURCE_STATE_DEPTH_READ|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                  D3D12_RESOURCE_STATE_DEPTH_WRITE);
        }else l->SetPipelineState(pso.Get());
        config.enabled=frame!=2;
        config.sun.dayCycle=(frame>=3&&frame<=6)||frame==8||frame==9;config.sun.azimuth=table?270.f:90.f;config.sun.elevation=45;
        if(frame==3||frame==8)meta->vs.terrainClock=12;
        if(flat){
            config.sun.elevation=15;
            config.sun.azimuth=ms?124.f:90.f;
            config.cfg.softness=ms?2.f:.85f;
        }
        config.cfg.strength=.8f;config.cfg.shadowDist=16;config.resolution=512;
        if(frame>=12)config.cfg.softness=.85f;
        if(frame==16)config.sun.azimuth=270.f;
        FLOAT clearColor[]={0,0,0,0};
        l->ClearRenderTargetView(rt,clearColor,0,nullptr);
        l->ClearDepthStencilView(ds,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        if(hidden){
            D3D12_RECT front{24,60,40,68};
            FLOAT foreground[]={1,1,1,.4f};
            l->ClearRenderTargetView(rt,foreground,1,&front);
            l->ClearDepthStencilView(ds,D3D12_CLEAR_FLAG_DEPTH,.1f,0,1,&front);
        }
        l->OMSetRenderTargets(1,&rt,FALSE,&ds);
        l->SetGraphicsRootSignature(sig.Get());
        if(table){
            l->SetDescriptorHeaps(1,heap.GetAddressOf());
            l->SetGraphicsRootDescriptorTable(0,heap->GetGPUDescriptorHandleForHeapStart());
        }else l->SetGraphicsRootConstantBufferView(0,address);
        auto state=get<State>(l.Get());
        CHECK(state);
        if(state->camera()!=address)fprintf(stderr,"frame %u, signature %d, slot %d, arg %d, pipeline %d, RT %d, cbv callback %d\n",
            frame,int(bool(state->signature)),state->signature?state->signature->camera.index:-1,state->args[0].kind,
            int(bool(state->pipeline)),int(bool(state->rt.resource)),int((*reinterpret_cast<void***>(l.Get()))[38]==reinterpret_cast<void*>(cbv)));
        CHECK(state->camera()==address);
        l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D12_VERTEX_BUFFER_VIEW vb{address+1024,12*44,44};
        D3D12_INDEX_BUFFER_VIEW ib{address+2048,24,DXGI_FORMAT_R16_UINT};
        l->IASetVertexBuffers(0,1,&vb);l->IASetIndexBuffer(&ib);
        D3D12_VIEWPORT viewport{0,0,128,128,0,1};
        if(scaled)viewport={16,24,64,64,0,1};
        D3D12_RECT scissor{0,0,128,128};
        if(bench){
            viewport.Width=1920;viewport.Height=1080;scissor={0,0,1920,1080};
            config.resolution=1536;config.cfg.softness=argc>4?float(_wtof(argv[4])):.85f;
        }
        l->RSSetViewports(1,&viewport);
        l->RSSetScissorRects(1,&scissor);
        Ref<PSO> sky;
        Ref<ID3DBlob> skyVS;
        if(frame==4||frame==9){
            const char code[]=R"(
                struct V{float4 pos:SV_Position;float2 local:PACKDATA0;};
                V main(float3 p:POSITION0,float2 uv:TEXCOORD0){
                    V v;v.pos=float4(p,1);v.local=uv;return v;
                })";
            OK(D3DCompile(code,sizeof code-1,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&skyVS,nullptr));
            pd.VS=bytecode(skyVS.Get());
            programs[profiles::keyOf(pd.VS.pShaderBytecode)]={1,false,false,true};
            OK(d->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&sky)));
            auto discMeta=get<Pipeline>(sky.Get());CHECK(discMeta&&discMeta->disc);
            D3D12_VERTEX_BUFFER_VIEW discVB{address+3072,3*44,44};
            l->SetPipelineState(sky.Get());
            l->IASetVertexBuffers(0,1,&discVB);
            l->DrawInstanced(3,1,0,0);
            CHECK(get<State>(l.Get())->celestial);
            l->SetPipelineState(pso.Get());
            l->IASetVertexBuffers(0,1,&vb);
        }
        if(prepass){
            l->SetPipelineState(depthOnly.Get());
            l->DrawInstanced(6,1,0,0);
            l->DrawIndexedInstanced(6,1,6,0,0);
            if(frame==7){
                D3D12_RESOURCE_BARRIER toRead{};
                toRead.Transition={depth.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_DEPTH_WRITE,
                    D3D12_RESOURCE_STATE_DEPTH_READ|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
                l->ResourceBarrier(1,&toRead);
                l->OMSetRenderTargets(1,&rt,FALSE,&readDS);
            }
            l->SetPipelineState(pso.Get());
        }
        Ref<ID3D12QueryHeap> timestamps;
        if(bench){
            D3D12_QUERY_HEAP_DESC desc{D3D12_QUERY_HEAP_TYPE_TIMESTAMP,3};
            OK(d->CreateQueryHeap(&desc,IID_PPV_ARGS(&timestamps)));
            l->EndQuery(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);
        }
        l->DrawInstanced(6,1,0,0);
        if(!flat)l->DrawIndexedInstanced(6,1,6,0,0);
        if(bench){
            UINT64 frequency=0;
            OK(q->GetTimestampFrequency(&frequency));
            CHECK(get<State>(l.Get())->pass);
            l->EndQuery(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,1);
            finish(l.Get(),*get<State>(l.Get()).Get());
            l->EndQuery(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,2);
            l->ResolveQueryData(timestamps.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,3,read.Get(),0);
            if(argc>5){
                transition(l.Get(),color.Get(),rtState,sourceState);
                D3D12_TEXTURE_COPY_LOCATION dst{},src{};
                dst.pResource=read.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dst.PlacedFootprint={512,{pd.RTVFormats[0],1920,1080,1,1920*4}};
                src.pResource=color.Get();
                l->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
                transition(l.Get(),color.Get(),sourceState,rtState);
            }
            OK(l->Close());
            std::vector<double> timings,terrain;
            for(UINT k=1;k<=121;k++){
                ID3D12CommandList* lists[]={l.Get()};
                q->ExecuteCommandLists(1,lists);
                OK(q->Signal(fence.Get(),k));
                OK(fence->SetEventOnCompletion(k,nullptr));
                OK(d->GetDeviceRemovedReason());
                UINT64* ticks=nullptr;
                OK(read->Map(0,nullptr,reinterpret_cast<void**>(&ticks)));
                if(k>20){
                    timings.push_back(1e6*double(ticks[2]-ticks[1])/frequency);
                    terrain.push_back(1e6*double(ticks[2]-ticks[0])/frequency);
                }
                if(k==121&&argc>5){
                    std::ofstream file(std::filesystem::path(argv[5]),std::ios::binary);
                    CHECK(file.write(reinterpret_cast<char*>(ticks)+512,1920*1080*4));
                }
                read->Unmap(0,nullptr);
            }
            std::sort(timings.begin(),timings.end());
            std::sort(terrain.begin(),terrain.end());
            printf("DX12 terrain including resolve median %.2f us\n",terrain[50]);
            printf("1080p resolve softness %.2f median %.2f us p90 %.2f us\n",config.cfg.softness.load(),timings[50],timings[90]);
            return 0;
        }
        D3D12_RESOURCE_BARRIER barrier{};
        if(ms){
            barrier.Transition={msColor.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,rtState,D3D12_RESOURCE_STATE_RESOLVE_SOURCE};
            l->ResourceBarrier(1,&barrier);
            l->ResolveSubresource(color.Get(),0,msColor.Get(),0,pd.RTVFormats[0]);
        }
        barrier.Transition={color.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,ms?D3D12_RESOURCE_STATE_RESOLVE_DEST:rtState,sourceState};
        l->ResourceBarrier(1,&barrier);
        D3D12_TEXTURE_COPY_LOCATION to{},from{};
        to.pResource=read.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint.Footprint={pd.RTVFormats[0],128,128,1,512};
        from.pResource=color.Get();
        l->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        OK(l->Close());
        ID3D12CommandList* lists[]={l.Get()};q->ExecuteCommandLists(1,lists);
        OK(q->Signal(fence.Get(),frame+1));
        HANDLE done=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        CHECK(done);
        OK(fence->SetEventOnCompletion(frame+1,done));
        auto wait=WaitForSingleObject(done,10000);
        CloseHandle(done);
        CHECK(wait==WAIT_OBJECT_0);
        OK(d->GetDeviceRemovedReason());
        OK(read->Map(0,nullptr,reinterpret_cast<void**>(&ptr)));
        if(flat){
            int dark=0;
            for(int y=16;y<112;++y)for(int x=16;x<112;++x)
                if(ptr[512*y+4*x]<254)++dark;
            printf("Flat ground: %d of 9216 pixels self-shadowed\n",dark);
            CHECK(dark==0);
        }
        if(scaled)CHECK(ptr[512*64+96*4]==0);
        ptr+=512*(scaled?56:64);
        int left=ptr[32*4],right=ptr[(scaled?64:96)*4],opacity=ptr[32*4+3];
        if(frame==14)for(int x=0;x<128;++x)edge[x]=ptr[x*4];
        if(frame==15)for(int x=0;x<128;++x)CHECK(std::abs(int(edge[x])-ptr[x*4])<=1);
        if(hidden)CHECK(left==255&&ptr[22*4]<110);
        if(frame==16)CHECK(left==255&&right==255);
        printf("D3D12 frame %u: left %d right %d alpha %d resolves %u\n",frame,left,right,opacity,resolves.load());
        read->Unmap(0,nullptr);
        CHECK(opacity==102);
        const UINT events=activity.exchange(0);
        CHECK(events&TerrainDraw);
        CHECK(bool(events&Resolved)==(frame!=2));
        CHECK(bool(events&ClockLight)==(frame==3||frame==8));
        CHECK(bool(events&SkyLight)==(frame==4||frame==5||frame==9));
        if(!flat&&!hidden&&frame!=16)CHECK(frame==0||(frame>=6&&frame!=9&&!ms) ? left<110&&right==255 : frame==2 ? left==255&&right==255 : left==255&&right<110);
    }
    CHECK(resolves==16&&replays==30);
    TerrainStatus status;
    using Status=panel::Status;
    CHECK(status.update(true,0,0)==Status::Waiting);
    CHECK(status.update(true,Resolved|SkyLight,10)==Status::Sky);
    for(UINT i=1;i<2000;++i)CHECK(status.update(true,0,10+i)==Status::Sky);
    CHECK(status.update(true,TerrainDraw,2010)==Status::NoPass);
    CHECK(status.update(true,0,4010)==Status::Waiting);
    CHECK(status.update(true,Resolved|ClockLight,4020)==Status::Clock);
    CHECK(status.update(false,Resolved,4030)==Status::Off);
    CHECK(status.update(true,0,4040)==Status::Waiting);
    CHECK(status.update(true,Resolved,4050)==Status::Fixed);
#ifdef DS_TEST_AGILITY
    Ref<ID3D12InfoQueue> messages;
    if(!debug)return 0;
    OK(d.As(&messages));
    UINT errors=0;
    for(UINT64 index=0;index<messages->GetNumStoredMessages();index++){
        SIZE_T size=0;messages->GetMessage(index,nullptr,&size);
        std::vector<BYTE> storage(size);
        auto msg=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        if(SUCCEEDED(messages->GetMessage(index,msg,&size))&&msg->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){
            fprintf(stderr,"%s\n",msg->pDescription);++errors;
        }
    }
    CHECK(!errors);
#endif
    return 0;
}
