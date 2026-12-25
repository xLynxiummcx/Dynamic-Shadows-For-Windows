// D3D12 uses explicit recording state. Keep each list independent and let
// its allocator own GPU references until the application's next safe Reset.
#include <d3d12shader.h>
#include <cmath>
#include <memory>
#include <set>
#include <tuple>
#include "d3d12_light.inc"
#include "d3d12_materials.hpp"
#pragma comment(lib,"d3d12")
namespace ds12 {
using Dev=ID3D12Device;
using List=ID3D12GraphicsCommandList;
using Alloc=ID3D12CommandAllocator;
using Heap=ID3D12DescriptorHeap;
using Resource=ID3D12Resource;
using PSO=ID3D12PipelineState;
using Root=ID3D12RootSignature;
using CPU=D3D12_CPU_DESCRIPTOR_HANDLE;
using GPU=D3D12_GPU_DESCRIPTOR_HANDLE;
constexpr auto resources=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
constexpr auto readState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
constexpr auto destState=D3D12_RESOURCE_STATE_COPY_DEST;
constexpr auto sourceState=D3D12_RESOURCE_STATE_COPY_SOURCE;
constexpr GUID dataId={0x7aa58db2,0x7410,0x4a60,{0x8b,0x66,0xa3,0x37,0x72,0x8f,0x71,0x91}};

struct Attachment : IUnknown {
    std::atomic<ULONG> refs{1};
    virtual ~Attachment()=default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown)return E_NOINTERFACE;
        *out=static_cast<IUnknown*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override {
        auto n=--refs;if(!n)delete this;return n;
    }
};
template<class T> Ref<T> get(ID3D12Object* object){
    Ref<T> result;
    IUnknown* p=nullptr;
    UINT size=sizeof p;
    if(object && SUCCEEDED(object->GetPrivateData(dataId,&size,&p)) && p)
        result.Attach(static_cast<T*>(static_cast<Attachment*>(p)));
    return result;
}
template<class T> Ref<T> attach(ID3D12Object* object){
    Ref<T> p;p.Attach(new T);
    if(FAILED(object->SetPrivateDataInterface(dataId,p.Get())))p.Reset();
    return p;
}

using VA=D3D12_GPU_VIRTUAL_ADDRESS;
struct Slot {int index=-1,offset=-1;};
struct Signature : Attachment {
    Slot camera,atlas;
    UINT parameterCount=64;
    void parse(const void* data,SIZE_T size){
        Ref<ID3D12VersionedRootSignatureDeserializer> r;
        const D3D12_VERSIONED_ROOT_SIGNATURE_DESC* version=nullptr;
        if(FAILED(D3D12CreateVersionedRootSignatureDeserializer(data,size,IID_PPV_ARGS(&r)))||
           FAILED(r->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_0,&version)))return;
        auto& desc=version->Desc_1_0;
        parameterCount=std::min<UINT>(64,desc.NumParameters);
        for(UINT i=0;i<desc.NumParameters&&i<64;i++){
            auto& p=desc.pParameters[i];
            bool vs=p.ShaderVisibility==D3D12_SHADER_VISIBILITY_VERTEX||!p.ShaderVisibility;
            bool ps=p.ShaderVisibility==D3D12_SHADER_VISIBILITY_PIXEL||!p.ShaderVisibility;
            if(vs&&p.ParameterType==D3D12_ROOT_PARAMETER_TYPE_CBV&&!p.Descriptor.RegisterSpace&&!p.Descriptor.ShaderRegister)
                camera={int(i),-1};
            if(p.ParameterType!=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE)continue;
            UINT64 cursor=0;
            for(UINT j=0;j<p.DescriptorTable.NumDescriptorRanges;j++){
                auto& t=p.DescriptorTable.pDescriptorRanges[j];
                if(t.OffsetInDescriptorsFromTableStart!=UINT_MAX)cursor=t.OffsetInDescriptorsFromTableStart;
                if(!t.RegisterSpace&&cursor<1000000&&t.NumDescriptors){
                    if(vs&&t.RangeType==D3D12_DESCRIPTOR_RANGE_TYPE_CBV&&t.BaseShaderRegister==0)
                        camera={int(i),int(cursor)};
                    if(ps&&t.RangeType==D3D12_DESCRIPTOR_RANGE_TYPE_SRV&&t.BaseShaderRegister<=1&&1-t.BaseShaderRegister<t.NumDescriptors)
                        atlas={int(i),int(cursor+1-t.BaseShaderRegister)};
                }
                cursor+=t.NumDescriptors;
            }
        }
    }
};
struct Pipeline : Attachment {
    ShaderInfo vs;
    bool reversed=false,cutout=false;
    UINT pack=0;
    Ref<PSO> caster,terrainDepth;
    Ref<PSO> disc;
};
struct Target {
    Resource* resource=nullptr;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    D3D12_RESOURCE_STATES state=D3D12_RESOURCE_STATE_COMMON;
};
struct HeapInfo : Attachment {
    CPU start{};
    GPU gpu{};
    UINT stride=0,count=0;
    std::map<SIZE_T,Target> targets;
    std::map<SIZE_T,VA> cameras;
    ~HeapInfo() override;
};
static std::recursive_mutex heapLock;
static std::map<SIZE_T,HeapInfo*> heaps;
HeapInfo::~HeapInfo(){
    std::lock_guard guard(heapLock);
    heaps.erase(start.ptr);
}
static HeapInfo* lookup(CPU h){
    auto it=heaps.upper_bound(h.ptr);
    if(it==heaps.begin())return nullptr;
    auto p=(--it)->second;
    return (h.ptr-p->start.ptr)/p->stride<p->count?p:nullptr;
}
static Target target(CPU h){
    std::lock_guard guard(heapLock);
    if(auto p=lookup(h)){
        auto it=p->targets.find(h.ptr);
        if(it!=p->targets.end())return it->second;
    }
    return {};
}
static void remember(CPU h,Target t){
    std::lock_guard guard(heapLock);
    if(auto p=lookup(h))p->targets[h.ptr]=t;
}

static VA cameraAt(CPU h){
    if(auto heap=lookup(h)){
        auto it=heap->cameras.find(h.ptr);
        if(it!=heap->cameras.end())return it->second;
    }
    return 0;
}
static void assignCamera(CPU h,VA address){
    if(auto heap=lookup(h)){
        if(address)heap->cameras[h.ptr]=address;
        else heap->cameras.erase(h.ptr);
    }
}
struct Params {
    float direction[4],tuning[4],tint[4],sun[4];
    UINT split,jitter,modelBase,useClock,anchorIndex,mapSize;
};
static_assert(sizeof(Params)==88);
struct Pass {
    Params params{};
    VA camera=0;
    VA celestial=0;
    Ref<Resource> depth,map;
    Ref<Heap> views,dsv,outputs;
    CPU output{},originalDepth{},terrainDepth{},shadowDepth{};
    Ref<PSO> resolve;
    UINT size=0;
    DXGI_SAMPLE_DESC samples{};
    Target rt,ds;
};
// Sky and terrain can be recorded in either order, on different lists.
// Publish only completed samples, never another allocator's live GPU address.
struct SkySample {
    Ref<Resource> pixel,buffer,readback;
    Ref<Heap> views;
    UINT64 serial,frame;
};
static std::atomic<UINT64> skySerial{},presentNumber{};
struct SkyHistory {
    std::mutex lock;
    UINT64 serial=0,frame=0;
    float angle=0;
    void publish(const SkySample& sample){
        D3D12_RANGE range{0,sizeof(float)*4};
        void* data=nullptr;
        if(FAILED(sample.readback->Map(0,&range,&data)))return;
        float value[4];
        memcpy(value,data,sizeof value);
        // A recorded list can be discarded without execution. Invalidate
        // the old sample before this slot is handed out again.
        memset(data,0,sizeof value);
        sample.readback->Unmap(0,&range);
        if(value[3]!=1||!std::isfinite(value[0])||std::abs(value[0])>3.142f)return;
        std::lock_guard guard(lock);
        if(sample.serial<=serial)return;
        if(!serial)logmsg("D3D12 SunMoon direction captured");
        serial=sample.serial;frame=sample.frame;angle=value[0];
    }
    bool recent(float& result){
        std::lock_guard guard(lock);
        if(!serial||presentNumber.load()-frame>8)return false;
        result=angle;
        return true;
    }
};
static SkyHistory skyHistory;
struct Lifetime : Attachment {
    std::vector<SkySample> samples;
    std::vector<std::unique_ptr<Pass>> passes;
    size_t used=0;
    std::vector<Ref<PSO>> casters,depthPipelines;
    size_t skyUsed=0;
};
struct Argument {
    int kind=0;
    UINT64 value=0;
    std::vector<UINT> values;
};
struct State : Attachment {
    Alloc* allocator=nullptr;
    Ref<Lifetime> storage;
    Lifetime* lifetime(){
        if(!storage)storage=get<Lifetime>(allocator);
        if(!storage)storage=attach<Lifetime>(allocator);
        return storage.Get();
    }
    Ref<Pipeline> pipeline;
    Ref<Signature> signature;
    Root* graphics=nullptr;
    PSO* current=nullptr;
    Heap *heap=nullptr,*samplers=nullptr;
    std::array<Argument,64> args;
    std::array<GPU,64> ct{};
    Root* compute=nullptr;
    D3D12_VIEWPORT viewport{};
    D3D12_RECT scissor{};
    D3D12_PRIMITIVE_TOPOLOGY topology=D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
    Target rt,ds;
    CPU rtv{},dsv{};
    Pass* pass=nullptr;
    VA celestial=0;
    bool unsupported=false;
    VA camera()const{
        if(!signature||signature->camera.index<0)return 0;
        auto slot=signature->camera;
        auto& arg=args[slot.index];
        if(slot.offset<0)return arg.kind==38?arg.value:0;
        if(!heap||arg.kind!=32)return 0;
        auto h=get<HeapInfo>(heap);
        if(!h||arg.value<h->gpu.ptr)return 0;
        auto offset=arg.value-h->gpu.ptr+UINT64(slot.offset)*h->stride;
        if(offset/h->stride>=h->count)return 0;
        std::lock_guard guard(heapLock);
        return cameraAt({h->start.ptr+offset});
    }
};
static Settings config;
static std::mutex configLock;
// Command lists can finish concurrently with Present. Publish the light
// source and resolve together so they cannot land in different frames.
enum Activity : UINT { TerrainDraw=1, Resolved=2, ClockLight=4, SkyLight=8 };
static std::atomic_uint activity{},packId{};
struct TerrainStatus {
    ULONGLONG lastPass=0,lastDraw=0;
    panel::Status light=panel::Status::Waiting;
    bool drew=false;
    panel::Status update(bool enabled,UINT events,ULONGLONG now){
        using Status=panel::Status;
        if(!enabled){
            light=Status::Waiting;
            drew=false;
            return Status::Off;
        }
        if(events&TerrainDraw){lastDraw=now;drew=true;}
        if(events&Resolved){
            lastPass=now;
            light=(events&ClockLight)?Status::Clock:(events&SkyLight)?Status::Sky:Status::Fixed;
        }
        // Extra presents and paused worlds do not imply a renderer failure.
        constexpr ULONGLONG graceMs=2000;
        if(light!=Status::Waiting && now-lastPass<graceMs)return light;
        return drew && now-lastDraw<graceMs ? Status::NoPass : Status::Waiting;
    }
};
static Ref<Dev> device;
static Ref<Root> shadowRoot;
static Ref<ID3DBlob> vertex[2],alpha,screen,shade[2];
static Ref<ID3DBlob> discVS[2],discGS,discPS;
static std::map<std::tuple<DXGI_FORMAT,DXGI_FORMAT,UINT,UINT,bool,bool>,Ref<PSO>> receivers;
static std::mutex receiverLock;
static bool compile(const char* name,const char* profile,Ref<ID3DBlob>& out,bool batch=false){
    D3D_SHADER_MACRO defs[]={{"INSTANCED","1"},{nullptr,nullptr}};
    Ref<ID3DBlob> err;
    if(SUCCEEDED(D3DCompile(light12,sizeof light12-1,nullptr,batch?defs:nullptr,nullptr,name,profile,
        D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&out,&err)))return true;
    logmsg(err?static_cast<const char*>(err->GetBufferPointer()):"D3D12 shader compilation failed");
    return false;
}
static bool initialize(Dev* d){
    if(!compile("castShadow","vs_5_0",vertex[0])||!compile("castShadow","vs_5_0",vertex[1],true)||
       !compile("cutout","ps_5_0",alpha)||!compile("fullscreen","vs_5_0",screen)||
       !compile("shade","ps_5_0",shade[0])||!compile("shadeWide","ps_5_0",shade[1]))return false;
    D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,2,0,0}};
    if(!compile("discVS","vs_5_0",discVS[0])||!compile("discVS","vs_5_0",discVS[1],true)||
       !compile("discGS","gs_5_0",discGS)||!compile("discPS","ps_5_0",discPS))return false;
    D3D12_ROOT_PARAMETER params[6]{};
    params[0].ParameterType=params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor={0,0};params[1].Descriptor={2,0};
    params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[2].Constants={1,0,22};
    params[3].DescriptorTable={1,&ranges[0]};
    params[4].DescriptorTable={1,&ranges[1]};
    params[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;params[5].Descriptor={3,0};
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD=FLT_MAX;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC desc{6,params,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    Ref<ID3DBlob> blob;
    if(FAILED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr))||
       FAILED(d->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&shadowRoot))))return false;
    device=d;
    return true;
}
static D3D12_SHADER_BYTECODE bytecode(ID3DBlob* b){return {b->GetBufferPointer(),b->GetBufferSize()};}
static D3D12_GRAPHICS_PIPELINE_STATE_DESC basePSO(){
    D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
    p.pRootSignature=shadowRoot.Get();p.SampleMask=UINT_MAX;p.SampleDesc.Count=1;
    p.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    p.RasterizerState.DepthClipEnable=TRUE;
    p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    return p;
}
static void finish(List*,State&);
static void fullscreenDraw(List*);
#define DS12(name,ret,...) static ret STDMETHODCALLTYPE name(__VA_ARGS__); \
    static decltype(&name) orig##name; static ret STDMETHODCALLTYPE name(__VA_ARGS__)
DS12(makeHeap,HRESULT,Dev* d,const D3D12_DESCRIPTOR_HEAP_DESC* desc,REFIID iid,void** out){
    HRESULT hr=origmakeHeap(d,desc,iid,out);
    if(FAILED(hr)||!out||!*out||!desc || desc->Type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER||d!=device.Get())return hr;
    bool visible=desc->Type==resources && (desc->Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE);

    Ref<Heap> h;
    if(FAILED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&h))))return hr;
    auto info=attach<HeapInfo>(h.Get());
    if(!info)return hr;
    info->start=h->GetCPUDescriptorHandleForHeapStart();
    info->stride=d->GetDescriptorHandleIncrementSize(desc->Type);
    info->count=desc->NumDescriptors;
    if(visible)info->gpu=h->GetGPUDescriptorHandleForHeapStart();
    std::lock_guard guard(heapLock);
    heaps[info->start.ptr]=info.Get();
    return hr;
}
DS12(makeRT,void,Dev* d,Resource* r,const D3D12_RENDER_TARGET_VIEW_DESC* v,CPU h){
    origmakeRT(d,r,v,h);
    Target t;
    if(r&&(!v||v->ViewDimension==D3D12_RTV_DIMENSION_TEXTURE2D||v->ViewDimension==D3D12_RTV_DIMENSION_TEXTURE2DMS))
        t={r,v&&v->Format!=DXGI_FORMAT_UNKNOWN?v->Format:r->GetDesc().Format,D3D12_RESOURCE_STATE_RENDER_TARGET};
    remember(h,t);
}
DS12(makeDS,void,Dev* d,Resource* r,const D3D12_DEPTH_STENCIL_VIEW_DESC* v,CPU h){
    origmakeDS(d,r,v,h);
    Target t;
    if(r&&(!v||v->ViewDimension==D3D12_DSV_DIMENSION_TEXTURE2D||v->ViewDimension==D3D12_DSV_DIMENSION_TEXTURE2DMS))
        t={r,v&&v->Format!=DXGI_FORMAT_UNKNOWN?v->Format:r->GetDesc().Format,
           v&&(v->Flags&D3D12_DSV_FLAG_READ_ONLY_DEPTH)?D3D12_RESOURCE_STATE_DEPTH_READ:D3D12_RESOURCE_STATE_DEPTH_WRITE};
    remember(h,t);
}

DS12(makeCBV,void,Dev* d,const D3D12_CONSTANT_BUFFER_VIEW_DESC* v,CPU h){
    origmakeCBV(d,v,h);
    std::lock_guard guard(heapLock);
    assignCamera(h,v?v->BufferLocation:0);
}
DS12(makeSRV,void,Dev* d,Resource* r,const D3D12_SHADER_RESOURCE_VIEW_DESC* v,CPU h){
    origmakeSRV(d,r,v,h);
    std::lock_guard guard(heapLock);assignCamera(h,0);
}
DS12(makeUAV,void,Dev* d,Resource* r,Resource* counter,const D3D12_UNORDERED_ACCESS_VIEW_DESC* v,CPU h){
    origmakeUAV(d,r,counter,v,h);
    std::lock_guard guard(heapLock);assignCamera(h,0);
}
using Kind=D3D12_DESCRIPTOR_HEAP_TYPE;
static void trackCopy(CPU to,CPU from,Kind kind){
    if(kind==resources)assignCamera(to,cameraAt(from));
    else remember(to,target(from));
}
DS12(copySimple,void,Dev* d,UINT n,CPU dst,CPU src,Kind type){
    origcopySimple(d,n,dst,src,type);
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)return;
    UINT step=d->GetDescriptorHandleIncrementSize(type);
    std::lock_guard guard(heapLock);
    for(UINT i=0;i<n;i++)trackCopy({dst.ptr+SIZE_T(i)*step},{src.ptr+SIZE_T(i)*step},type);
}
DS12(copyMany,void,Dev* d,UINT nd,const CPU* dst,const UINT* dn,UINT ns,const CPU* src,const UINT* sn,Kind type){
    origcopyMany(d,nd,dst,dn,ns,src,sn,type);
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)return;
    UINT step=d->GetDescriptorHandleIncrementSize(type);
    std::lock_guard guard(heapLock);
    UINT j=0,k=0;
    for(UINT i=0;i<nd;i++)for(UINT a=0;a<(dn?dn[i]:1);a++){
        while(j<ns && k>=(sn?sn[j]:1)){++j;k=0;}
        if(j>=ns)return;
        CPU to{dst[i].ptr+SIZE_T(a)*step},from{src[j].ptr+SIZE_T(k++)*step};
        trackCopy(to,from,type);
    }
}
DS12(makeRoot,HRESULT,Dev* d,UINT node,const void* data,SIZE_T size,REFIID iid,void** out){
    auto hr=origmakeRoot(d,node,data,size,iid,out);
    if(SUCCEEDED(hr)&&out&&*out){
        Ref<Root> r;
        if(SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&r)))){
            auto sig=attach<Signature>(r.Get());
            if(sig)sig->parse(data,size);
        }
    }
    return hr;
}

DS12(makePipeline,HRESULT,Dev* d,const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,REFIID iid,void** out){
    auto hr=origmakePipeline(d,desc,iid,out);
    if(FAILED(hr)||d!=device.Get()||!out||!*out||!desc)return hr;
    if(auto disc=lookupShader(desc->VS);disc&&disc->sky&&disc->camera==1){
        Ref<PSO> original;
        if(FAILED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&original))))return hr;
        auto sky=attach<Pipeline>(original.Get());
        if(!sky)return hr;
        auto p=basePSO();
        p.InputLayout=desc->InputLayout;p.VS=bytecode(discVS[disc->instanced].Get());
        p.GS=bytecode(discGS.Get());p.PS=bytecode(discPS.Get());
        p.NumRenderTargets=1;p.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
        p.BlendState.RenderTarget[0].RenderTargetWriteMask=15;
        if(FAILED(origmakePipeline(d,&p,IID_PPV_ARGS(&sky->disc))))logmsg("D3D12 SunMoon pipeline unavailable");
        return hr;
    }
    if(!desc->DepthStencilState.DepthEnable||
       (desc->DepthStencilState.DepthWriteMask!=D3D12_DEPTH_WRITE_MASK_ALL&&
        desc->DepthStencilState.DepthFunc!=D3D12_COMPARISON_FUNC_EQUAL)||
       desc->PrimitiveTopologyType!=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE||desc->NumRenderTargets!=1||
       desc->BlendState.RenderTarget[0].BlendEnable||
       !desc->BlendState.RenderTarget[0].RenderTargetWriteMask||desc->VS.BytecodeLength<32||
       desc->PS.BytecodeLength<32||!desc->InputLayout.NumElements)return hr;
    auto& v=desc->VS;auto& f=desc->PS;
    auto vi=terrain::classify(v.pShaderBytecode,v.BytecodeLength);
    if(auto material=lookupShader(v);material&&!vi.cameraMode&&!material->sky&&material->camera){
        vi.role=SolidVS;vi.mask=material->instanced;vi.cameraMode=material->camera;
        vi.jitter=material->jitter;vi.terrainClock=material->clock;
    }
    auto manual=profiles::index.match(v.pShaderBytecode,v.BytecodeLength);
    if(manual.profileId&&manual.profileId==profiles::index.match(f.pShaderBytecode,f.BytecodeLength).profileId){
        if(!manual.terrainClock)manual.terrainClock=vi.terrainClock;
        vi=manual;
    }
    if(!vi.cameraMode||(vi.role!=SolidVS&&vi.role!=CutoutVS))return hr;
    Ref<PSO> p;
    if(FAILED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&p))))return hr;
    auto meta=attach<Pipeline>(p.Get());
    if(!meta)return hr;
    meta->vs=vi;
    auto& packs=profiles::index.packs;
    meta->pack=packs.select(packs.stage(profiles::keyOf(v.pShaderBytecode)),packs.stage(profiles::keyOf(f.pShaderBytecode)));
    auto compare=desc->DepthStencilState.DepthFunc;
    meta->reversed=compare==D3D12_COMPARISON_FUNC_GREATER||compare==D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    Ref<ID3DBlob> dis;
    if(SUCCEEDED(D3DDisassemble(f.pShaderBytecode,f.BytecodeLength,0,nullptr,&dis)))
        meta->cutout=strstr(static_cast<const char*>(dis->GetBufferPointer()),"discard_")!=nullptr;
    else if(auto material=lookupShader(f);material&&material->atlas){
        auto bytes=std::string_view(static_cast<const char*>(v.pShaderBytecode),v.BytecodeLength);
        // Cutout variants also export COLOR1. The packed semantic name occurs
        // only once in some signatures, so check the numeric index as well.
        auto pos=bytes.find("OSG1");
        if(pos!=bytes.npos&&bytes.size()-pos>=16){
            auto fields=bytes.substr(pos+8);
            UINT count=0;memcpy(&count,fields.data(),4);
            for(UINT j=0;j<count&&j<32&&fields.size()>=8+32*(j+1);j++){
                UINT off,index;
                memcpy(&off,fields.data()+8+32*j+4,4);
                memcpy(&index,fields.data()+8+32*j+8,4);
                if(index==1&&off<fields.size()&&fields.substr(off,5)=="COLOR")meta->cutout=true;
            }
        }
    }
    // Only replayed terrain may receive a shadow. Keep its original
    // vertex transform into a private single-sample camera depth buffer.
    {
        auto depth=*desc;
        depth.SampleDesc={1,0};
        depth.SampleMask=UINT_MAX;
        depth.RasterizerState.MultisampleEnable=FALSE;
        depth.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        depth.DepthStencilState.DepthFunc=meta->reversed?D3D12_COMPARISON_FUNC_GREATER_EQUAL:D3D12_COMPARISON_FUNC_LESS_EQUAL;
        depth.DepthStencilState.StencilEnable=FALSE;
        depth.DSVFormat=DXGI_FORMAT_D32_FLOAT;
        depth.NumRenderTargets=0;
        depth.RTVFormats[0]=DXGI_FORMAT_UNKNOWN;
        depth.CachedPSO={};
        if(!meta->cutout)depth.PS={};
        if(FAILED(origmakePipeline(d,&depth,IID_PPV_ARGS(&meta->terrainDepth)))){
            logmsg("D3D12 terrain depth pipeline unavailable");
            return hr;
        }
    }
    auto shadow=basePSO();
    shadow.VS=bytecode(vertex[vi.mask?1:0].Get());
    if(meta->cutout)shadow.PS=bytecode(alpha.Get());
    shadow.InputLayout=desc->InputLayout;
    shadow.DSVFormat=DXGI_FORMAT_D32_FLOAT;
    shadow.DepthStencilState.DepthEnable=TRUE;
    shadow.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
    shadow.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
    if(SUCCEEDED(origmakePipeline(d,&shadow,IID_PPV_ARGS(&meta->caster)))){
        if(!hits++)logmsg("D3D12 terrain pipeline matched");
    }else logmsg("D3D12 caster pipeline unavailable");
    return hr;
}
static bool watchList(List*,Alloc*);
static bool watchClosed(List*);
DS12(makeClosed,HRESULT,ID3D12Device4* d,UINT node,D3D12_COMMAND_LIST_TYPE type,D3D12_COMMAND_LIST_FLAGS flags,REFIID iid,void** out){
    auto hr=origmakeClosed(d,node,type,flags,iid,out);
    if(SUCCEEDED(hr)&&out&&*out&&type==D3D12_COMMAND_LIST_TYPE_DIRECT){
        Ref<List> l;
        if(SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&l))))watchClosed(l.Get());
    }
    return hr;
}
DS12(makeList,HRESULT,Dev* d,UINT node,D3D12_COMMAND_LIST_TYPE type,Alloc* a,PSO* p,REFIID iid,void** out){
    auto hr=origmakeList(d,node,type,a,p,iid,out);
    if(SUCCEEDED(hr)&&out&&*out&&d==device.Get()&&type==D3D12_COMMAND_LIST_TYPE_DIRECT){
        Ref<List> l;
        if(SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&l)))&&watchList(l.Get(),a)){
            auto s=attach<State>(l.Get());
            if(s){s->allocator=a;s->current=p;s->pipeline=get<Pipeline>(p);}
        }
    }
    return hr;
}
DS12(recycle,HRESULT,Alloc* a){
    auto hr=origrecycle(a);
    // A successful Reset is the application's guarantee of GPU completion.
    // Keep the textures allocated for this frame slot and drop old PSOs.
    if(SUCCEEDED(hr))if(auto life=get<Lifetime>(a)){
        for(size_t i=0;i<life->skyUsed;i++)
            if(life->samples[i].readback)skyHistory.publish(life->samples[i]);
        life->skyUsed=0;
        life->used=0;
        life->casters.clear();life->depthPipelines.clear();
    }
    return hr;
}
DS12(reset,HRESULT,List* l,Alloc* a,PSO* p){
    auto hr=origreset(l,a,p);
    Ref<Dev> d;
    if(SUCCEEDED(hr)&&l->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT && SUCCEEDED(l->GetDevice(IID_PPV_ARGS(&d)))&&d==device&&watchList(l,a)){
        auto s=attach<State>(l);
        if(s){s->allocator=a;s->current=p;s->pipeline=get<Pipeline>(p);}
    }
    return hr;
}
DS12(clear,void,List* l,PSO* p){
    if(auto s=get<State>(l))finish(l,*s.Get());
    origclear(l,p);
    if(auto old=get<State>(l)){
        auto s=attach<State>(l);
        if(s){s->allocator=old->allocator;s->current=p;s->pipeline=get<Pipeline>(p);}
    }
}
DS12(pipeline,void,List* l,PSO* p){
    auto s=get<State>(l);
    auto meta=s?get<Pipeline>(p):Ref<Pipeline>{};
    if(s&&s->pass&&(!meta||!meta->caster))finish(l,*s.Get());
    origpipeline(l,p);
    if(s){s->current=p;s->pipeline=std::move(meta);}
}

DS12(closeList,HRESULT,List* l){
    auto state=get<State>(l);
    if(state)finish(l,*state.Get());
    auto hr=origcloseList(l);
    // Recent runtimes switch dispatch tables at Close. Register Reset on
    // the closed list and never reuse the last recording's borrowed state.
    if(state&&SUCCEEDED(hr)){
        l->SetPrivateDataInterface(dataId,nullptr);
        watchClosed(l);
    }
    return hr;
}
DS12(barriers,void,List* l,UINT n,const D3D12_RESOURCE_BARRIER* b){
    if(auto s=get<State>(l)){
        for(UINT i=0;i<n;i++)if(b[i].Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION){
            const auto& t=b[i].Transition;
            auto r=t.pResource;
            if(s->pass && (s->rt.resource==r||s->ds.resource==r)){
                finish(l,*s.Get());
            }
            if(s->rt.resource==r && t.StateAfter!=D3D12_RESOURCE_STATE_RENDER_TARGET)s->rt={};
            if(s->ds.resource==r && t.StateAfter!=s->ds.state)s->ds={};
        }
    }
    origbarriers(l,n,b);
}
DS12(outputs,void,List* l,UINT n,const CPU* rt,BOOL single,const CPU* depth){
    if(auto s=get<State>(l)){
        auto color=n==1&&rt?target(*rt):Target{};
        auto z=depth?target(*depth):Target{};
        if(s->pass&&(!rt||!depth||s->rt.resource!=color.resource||s->ds.resource!=z.resource||
                     s->rtv.ptr!=rt->ptr||s->dsv.ptr!=depth->ptr))finish(l,*s.Get());
        s->rt=color;s->ds=z;
        s->rtv=n==1&&rt?*rt:CPU{};s->dsv=depth?*depth:CPU{};
    }
    origoutputs(l,n,rt,single,depth);
}
DS12(topology,void,List* l,D3D12_PRIMITIVE_TOPOLOGY primitive){
    origtopology(l,primitive);
    if(auto s=get<State>(l))s->topology=primitive;
}
DS12(viewports,void,List* l,UINT n,const D3D12_VIEWPORT* vp){
    if(auto s=get<State>(l);s&&s->pass&&(n!=1||memcmp(&s->viewport,vp,sizeof *vp)))finish(l,*s.Get());
    origviewports(l,n,vp);
    if(auto s=get<State>(l))s->viewport=n==1?*vp:D3D12_VIEWPORT{};
}
DS12(scissors,void,List* l,UINT n,const D3D12_RECT* rect){
    origscissors(l,n,rect);
    if(auto s=get<State>(l))s->scissor=n==1?*rect:D3D12_RECT{};
}
DS12(bindHeaps,void,List* l,UINT n,Heap* const* h){
    origbindHeaps(l,n,h);
    if(auto s=get<State>(l)){
        Heap *r=nullptr,*sampler=nullptr;
        for(UINT i=0;i<n;i++){
            if(h[i]->GetDesc().Type==resources)r=h[i];else sampler=h[i];
        }
        if(r!=s->heap||sampler!=s->samplers){for(auto& arg:s->args)if(arg.kind==32)arg={};s->ct={};}
        s->heap=r;s->samplers=sampler;
    }
}
DS12(graphicsRoot,void,List* l,Root* root){
    origgraphicsRoot(l,root);
    if(auto s=get<State>(l);s&&s->graphics!=root){
        s->graphics=root;s->signature=get<Signature>(root);s->args={};
    }
}
DS12(computeRoot,void,List* l,Root* root){
    origcomputeRoot(l,root);
    if(auto s=get<State>(l);s&&s->compute!=root){s->compute=root;s->ct={};}
}
DS12(graphicsTable,void,List* l,UINT index,GPU h){
    origgraphicsTable(l,index,h);
    if(auto s=get<State>(l);s&&index<64)s->args[index]={32,h.ptr,{}};
}
DS12(computeTable,void,List* l,UINT index,GPU h){
    origcomputeTable(l,index,h);
    if(auto s=get<State>(l);s&&index<64)s->ct[index]=h;
}

DS12(cbv,void,List* l,UINT i,VA v){
    origcbv(l,i,v);if(auto s=get<State>(l);s&&i<64)s->args[i]={38,v,{}};
}
DS12(srv,void,List* l,UINT i,VA v){
    origsrv(l,i,v);if(auto s=get<State>(l);s&&i<64)s->args[i]={40,v,{}};
}
DS12(uav,void,List* l,UINT i,VA v){
    origuav(l,i,v);if(auto s=get<State>(l);s&&i<64)s->args[i]={42,v,{}};
}
static void trackConstants(List* l,UINT i,UINT n,const void* v,UINT offset){
    if(auto s=get<State>(l);s&&i<64&&offset<64&&n<=64-offset){
        auto& arg=s->args[i];arg.kind=36;
        if(arg.values.size()<offset+n)arg.values.resize(offset+n);
        memcpy(arg.values.data()+offset,v,n*4);
    }
}
DS12(constant,void,List* l,UINT i,UINT v,UINT offset){
    origconstant(l,i,v,offset);trackConstants(l,i,1,&v,offset);
}
DS12(constants,void,List* l,UINT i,UINT n,const void* v,UINT offset){
    origconstants(l,i,n,v,offset);trackConstants(l,i,n,v,offset);
}
DS12(clearDepth,void,List* l,CPU h,D3D12_CLEAR_FLAGS flags,FLOAT z,UINT8 stencil,UINT n,const D3D12_RECT* r){
    if(auto s=get<State>(l);s&&s->pass&&target(h).resource==s->ds.resource)finish(l,*s.Get());
    origclearDepth(l,h,flags,z,stencil,n,r);
}
DS12(bundle,void,List* l,List* other){
    if(auto s=get<State>(l)){finish(l,*s.Get());s->unsupported=true;}
    origbundle(l,other);
}
static void restore(List* l,State& s,bool changedHeaps){
    if(changedHeaps){
        Heap* active[2]{};UINT n=0;
        if(s.heap)active[n++]=s.heap;
        if(s.samplers)active[n++]=s.samplers;
        origbindHeaps(l,n,active);
        for(UINT i=0;i<64;i++)if(s.ct[i].ptr)origcomputeTable(l,i,s.ct[i]);
    }
    origgraphicsRoot(l,s.graphics);
    const UINT count=s.signature?s.signature->parameterCount:64;
    for(UINT i=0;i<count;i++){
        auto& a=s.args[i];
        switch(a.kind){
        case 32:origgraphicsTable(l,i,{a.value});break;
        case 36:origconstants(l,i,UINT(a.values.size()),a.values.data(),0);break;
        case 38:origcbv(l,i,a.value);break;
        case 40:origsrv(l,i,a.value);break;
        case 42:origuav(l,i,a.value);break;
        }
    }
    origpipeline(l,s.current);
    auto rt=s.pass?s.pass->output:s.rtv;
    auto ds=s.pass?s.pass->originalDepth:s.dsv;
    origoutputs(l,1,&rt,FALSE,ds.ptr?&ds:nullptr);
    origviewports(l,1,&s.viewport);
    origscissors(l,1,&s.scissor);
    if(changedHeaps)origtopology(l,s.topology);
}
static void transition(List* l,Resource* r,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
    if(before==after)return;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    origbarriers(l,1,&barrier);
}

static Ref<PSO> receiver(DXGI_FORMAT fmt,DXGI_FORMAT depth,DXGI_SAMPLE_DESC samples,bool reversed,bool wide){
    std::lock_guard guard(receiverLock);
    auto& cached=receivers[{fmt,depth,samples.Count,samples.Quality,reversed,wide}];if(cached)return cached;
    bool ms=samples.Count>1;
    auto p=basePSO();p.NumRenderTargets=1;p.RTVFormats[0]=fmt;
    p.SampleDesc=samples;
    p.DSVFormat=depth;
    p.DepthStencilState.DepthEnable=TRUE;
    p.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
    p.DepthStencilState.DepthFunc=reversed?D3D12_COMPARISON_FUNC_GREATER_EQUAL:D3D12_COMPARISON_FUNC_LESS_EQUAL;
    p.RasterizerState.MultisampleEnable=ms;
    p.VS=bytecode(screen.Get());p.PS=bytecode(shade[wide].Get());
    auto& b=p.BlendState.RenderTarget[0];
    b.BlendEnable=TRUE;b.SrcBlend=D3D12_BLEND_SRC_ALPHA;b.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;
    b.BlendOp=b.BlendOpAlpha=D3D12_BLEND_OP_ADD;
    b.SrcBlendAlpha=D3D12_BLEND_ZERO;b.DestBlendAlpha=D3D12_BLEND_ONE;
    b.LogicOp=D3D12_LOGIC_OP_NOOP;b.RenderTargetWriteMask=7;
    if(FAILED(origmakePipeline(device.Get(),&p,IID_PPV_ARGS(&cached))))return {};
    return cached;
}
static bool createPass(Pass& pass,State& s,UINT size,bool wide){
    auto d=device.Get();
    auto desc=s.ds.resource->GetDesc(),rt=s.rt.resource->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc.DepthOrArraySize!=1||
       desc.SampleDesc.Count!=rt.SampleDesc.Count||desc.SampleDesc.Quality!=rt.SampleDesc.Quality||
       desc.MipLevels!=1||rt.DepthOrArraySize!=1||
       rt.Width!=desc.Width||rt.Height!=desc.Height||rt.MipLevels!=1||
       s.viewport.TopLeftX<0||s.viewport.TopLeftY<0||
       s.viewport.TopLeftX+s.viewport.Width>float(desc.Width)||
       s.viewport.TopLeftY+s.viewport.Height>float(desc.Height)||
       s.viewport.MinDepth!=0||s.viewport.MaxDepth!=1)return false;
    if(pass.depth&&pass.map&&pass.size==size&&pass.rt.format==s.rt.format&&pass.ds.format==s.ds.format&&
       bool(pass.params.sun[3])==s.pipeline->reversed){
        auto allocated=pass.depth->GetDesc();
        if(allocated.Width==desc.Width&&allocated.Height==desc.Height&&
           pass.samples.Count==desc.SampleDesc.Count&&pass.samples.Quality==desc.SampleDesc.Quality){
            if((.65f+pass.params.tuning[1]>1.5f)!=wide)
                pass.resolve=receiver(s.rt.format,s.ds.format,rt.SampleDesc,s.pipeline->reversed,wide);
            return pass.resolve!=nullptr;
        }
    }
    pass=Pass{};
    pass.resolve=receiver(s.rt.format,s.ds.format,rt.SampleDesc,s.pipeline->reversed,wide);
    if(!pass.resolve)return false;
    pass.size=size;
    D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;hp.CreationNodeMask=hp.VisibleNodeMask=1;
    pass.samples=desc.SampleDesc;
    desc.SampleDesc={1,0};
    desc.Alignment=0;desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;desc.Format=DXGI_FORMAT_R32_TYPELESS;
    D3D12_CLEAR_VALUE clearValue{DXGI_FORMAT_D32_FLOAT};
    clearValue.DepthStencil.Depth=s.pipeline->reversed?0.f:1.f;
    if(FAILED(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clearValue,IID_PPV_ARGS(&pass.depth))))return false;
    desc.Width=desc.Height=size;desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    clearValue.DepthStencil.Depth=1;
    if(FAILED(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clearValue,IID_PPV_ARGS(&pass.map))))return false;
    D3D12_DESCRIPTOR_HEAP_DESC hd{resources,2,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
    if(FAILED(origmakeHeap(d,&hd,IID_PPV_ARGS(&pass.views))))return false;
    hd={D3D12_DESCRIPTOR_HEAP_TYPE_DSV,3};
    if(FAILED(origmakeHeap(d,&hd,IID_PPV_ARGS(&pass.dsv))))return false;
    auto stride=d->GetDescriptorHandleIncrementSize(hd.Type);
    pass.originalDepth=pass.dsv->GetCPUDescriptorHandleForHeapStart();
    pass.terrainDepth={pass.originalDepth.ptr+stride};
    pass.shadowDepth={pass.terrainDepth.ptr+stride};
    hd={D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1};
    if(FAILED(origmakeHeap(d,&hd,IID_PPV_ARGS(&pass.outputs))))return false;
    pass.output=pass.outputs->GetCPUDescriptorHandleForHeapStart();
    D3D12_DEPTH_STENCIL_VIEW_DESC ds{};
    ds.Format=DXGI_FORMAT_D32_FLOAT;ds.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    origmakeDS(d,pass.depth.Get(),&ds,pass.terrainDepth);
    origmakeDS(d,pass.map.Get(),&ds,pass.shadowDepth);
    auto cpu=pass.views->GetCPUDescriptorHandleForHeapStart();
    D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;sv.Format=DXGI_FORMAT_R32_FLOAT;
    sv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels=1;
    origmakeSRV(d,pass.depth.Get(),&sv,cpu);
    cpu.ptr+=d->GetDescriptorHandleIncrementSize(resources);sv.Format=DXGI_FORMAT_R32_FLOAT;
    origmakeSRV(d,pass.map.Get(),&sv,cpu);
    return true;
}
static void common(List* l,Pass& pass,VA camera){
    origgraphicsRoot(l,shadowRoot.Get());
    origcbv(l,0,camera);
    origcbv(l,1,pass.camera);
    origcbv(l,5,pass.celestial?pass.celestial:pass.camera);
    origconstants(l,2,22,&pass.params,0);
}
static void finish(List* l,State& s){
    if(!s.pass)return;
    auto& pass=*s.pass;
    constexpr auto dst=D3D12_RESOURCE_STATE_DEPTH_WRITE;
    D3D12_RESOURCE_BARRIER pair[2]{};
    pair[0].Transition={pass.depth.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,dst,readState};
    pair[1].Transition={pass.map.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,dst,readState};
    origbarriers(l,2,pair);
    origoutputs(l,1,&pass.output,FALSE,&pass.originalDepth);
    origpipeline(l,pass.resolve.Get());
    origbindHeaps(l,1,pass.views.GetAddressOf());
    common(l,pass,pass.camera);
    origgraphicsTable(l,3,pass.views->GetGPUDescriptorHandleForHeapStart());
    origtopology(l,D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D12_RECT rect{LONG(s.viewport.TopLeftX),LONG(s.viewport.TopLeftY),
        LONG(std::ceil(s.viewport.TopLeftX+s.viewport.Width)),
        LONG(std::ceil(s.viewport.TopLeftY+s.viewport.Height))};
    origscissors(l,1,&rect);
    fullscreenDraw(l);
    restore(l,s,true);
    for(auto& b:pair)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
    origbarriers(l,2,pair);
    s.pass=nullptr;
    activity.fetch_or(Resolved | (pass.params.useClock==1 ? ClockLight :
                      pass.params.useClock>=2 ? SkyLight : 0u));
    if(!resolves++)logmsg("D3D12 terrain shadow map resolved");
}
static bool begin(List* l,State& s,Lifetime& life,VA camera){
    Settings cfg;
    {std::lock_guard guard(configLock);cfg=config;}
    if(!cfg.enabled||cfg.cfg.strength<=0||life.used>=4)return false;
    if(life.used==life.passes.size())life.passes.push_back(std::make_unique<Pass>());
    auto p=life.passes[life.used].get();
    if(!createPass(*p,s,cfg.resolution,.65f+cfg.cfg.softness>1.5f)){
        static std::once_flag failed;
        std::call_once(failed,[&]{
            char msg[180];
            auto rt=s.rt.resource->GetDesc(),ds=s.ds.resource->GetDesc();
            sprintf_s(msg,"D3D12 shadow pass skipped: color %llux%u %ux, depth %llux%u %ux, viewport %.0fx%.0f",
                rt.Width,rt.Height,rt.SampleDesc.Count,ds.Width,ds.Height,ds.SampleDesc.Count,s.viewport.Width,s.viewport.Height);
            logmsg(msg);
        });
        *p=Pass{};return false;
    }
    static std::atomic_uint lastSamples{};
    UINT samples=p->samples.Count;
    if(lastSamples.load()!=samples && lastSamples.exchange(samples)!=samples){
        char msg[100];
        sprintf_s(msg,"D3D12 terrain pass: %ux samples, viewport %.0fx%.0f",samples,s.viewport.Width,s.viewport.Height);
        logmsg(msg);
    }
    p->celestial=0;
    auto& v=s.pipeline->vs;
    auto& f=cfg.cfg;
    auto sun=shadow::computeSun(cfg.sun);
    constexpr float rad=.01745329252f;
    UINT slot=v.terrainClock?v.terrainClock:UINT(v.newbClock);
    p->camera=camera;
    p->rt=s.rt;p->ds=s.ds;
    p->params={{sun.dir[0],sun.dir[1],sun.dir[2],f.strength},
        {f.shadowDist,f.softness,f.depthBias,f.fadeStart},
        {f.tintRed,f.tintGreen,f.tintBlue,cfg.sun.moon?.6f:0.f},
        {(cfg.sun.azimuth-90)*rad,cfg.sun.tilt*rad,float(slot),float(s.pipeline->reversed)},
        UINT(v.cameraMode==2),v.jitter<64?v.jitter:0,v.cameraMode*4,UINT(cfg.sun.dayCycle&&slot&&slot<64),
        v.mask?0u:v.cameraMode*4+3,cfg.resolution};
    if(cfg.sun.dayCycle&&!p->params.useClock){
        bool cached=skyHistory.recent(p->params.sun[2]);
        if(s.celestial){
            p->celestial=s.celestial;p->params.useClock=cached?4:2;
        }else if(cached)p->params.useClock=3;
    }
    origcopySimple(device.Get(),1,p->output,s.rtv,D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    origcopySimple(device.Get(),1,p->originalDepth,s.dsv,D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    l->ClearDepthStencilView(p->terrainDepth,
        D3D12_CLEAR_FLAG_DEPTH,s.pipeline->reversed?0.f:1.f,0,0,nullptr);
    s.pass=p;
    ++life.used;
    l->ClearDepthStencilView(p->shadowDepth,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    return true;
}
// The current list can use the GPU result immediately. A second copy
// becomes available to other lists when the allocator is safely recycled.
template<class F> static void sampleDisc(List* l,State& s,F draw){
    VA camera=s.camera();
    if(!camera||s.celestial||!s.rt.resource||s.viewport.Width<=0||
       s.scissor.right<=s.scissor.left||s.scissor.bottom<=s.scissor.top||
       (s.topology!=D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST&&
        s.topology!=D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP)||
       target(s.rtv).resource!=s.rt.resource||
       (s.dsv.ptr&&(!s.ds.resource||target(s.dsv).resource!=s.ds.resource)))return;
    {std::lock_guard guard(configLock);if(!config.enabled||!config.sun.dayCycle)return;}
    auto life=s.lifetime();
    if(!life||life->skyUsed>=4)return;
    constexpr auto rtState=D3D12_RESOURCE_STATE_RENDER_TARGET;
    if(life->skyUsed==life->samples.size()){
        SkySample slot{};
        D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
        hp.CreationNodeMask=hp.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC td{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,1,1,1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,
            {1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
        D3D12_RESOURCE_DESC bd{D3D12_RESOURCE_DIMENSION_BUFFER,0,256,1,1,1,DXGI_FORMAT_UNKNOWN,
            {1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1};
        auto d=device.Get();
        if(FAILED(origmakeHeap(d,&hd,IID_PPV_ARGS(&slot.views)))||
           FAILED(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&td,rtState,nullptr,IID_PPV_ARGS(&slot.pixel)))||
           FAILED(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&slot.buffer))))return;
        origmakeRT(d,slot.pixel.Get(),nullptr,slot.views->GetCPUDescriptorHandleForHeapStart());
        hp.Type=D3D12_HEAP_TYPE_READBACK;
        d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&bd,destState,nullptr,IID_PPV_ARGS(&slot.readback));
        life->samples.push_back(std::move(slot));
    }
    auto& slot=life->samples[life->skyUsed++];
    auto& pixel=slot.pixel;
    auto& buffer=slot.buffer;
    life->casters.push_back(s.pipeline->disc);
    auto h=slot.views->GetCPUDescriptorHandleForHeapStart();
    const FLOAT zero[4]{};
    l->ClearRenderTargetView(h,zero,0,nullptr);
    origoutputs(l,1,&h,FALSE,nullptr);
    D3D12_VIEWPORT vp{0,0,1,1,0,1};D3D12_RECT rect{0,0,1,1};
    origviewports(l,1,&vp);origscissors(l,1,&rect);
    origgraphicsRoot(l,shadowRoot.Get());origcbv(l,0,camera);
    origpipeline(l,s.pipeline->disc.Get());
    draw();
    restore(l,s,false);
    transition(l,pixel.Get(),rtState,sourceState);
    D3D12_TEXTURE_COPY_LOCATION dest{},src{};
    dest.pResource=buffer.Get();dest.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dest.PlacedFootprint.Footprint={DXGI_FORMAT_R32G32B32A32_FLOAT,1,1,1,256};
    src.pResource=pixel.Get();
    l->CopyTextureRegion(&dest,0,0,0,&src,nullptr);
    if(slot.readback){
        dest.pResource=slot.readback.Get();
        l->CopyTextureRegion(&dest,0,0,0,&src,nullptr);
        slot.serial=++skySerial;slot.frame=presentNumber.load();
    }
    transition(l,pixel.Get(),sourceState,rtState);
    // Buffers promote to COPY_DEST on copy and decay to COMMON after execution.
    transition(l,buffer.Get(),destState,D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    s.celestial=buffer->GetGPUVirtualAddress();
}
template<class F> static void submitDraw(List* l,F draw){
    auto ptr=get<State>(l);
    if(!ptr)return draw();
    auto& s=*ptr.Get();
    if(s.pipeline && s.pipeline->caster && !s.pass && !(activity.load(std::memory_order_relaxed)&TerrainDraw))
        activity.fetch_or(TerrainDraw);
    if(s.unsupported)return draw();
    if(s.pipeline&&s.pipeline->disc){
        finish(l,s);draw();sampleDisc(l,s,draw);return;
    }
    if(!s.pipeline||!s.pipeline->caster||!s.rt.resource||!s.ds.resource||!s.signature||
       s.topology!=D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST||
       s.viewport.Width<8||s.viewport.Height<8||s.scissor.right<=s.scissor.left||s.scissor.bottom<=s.scissor.top){
        finish(l,s);return draw();
    }
    auto camera=s.camera();
    if(!camera||camera%256)return draw();
    GPU atlas{};
    if(s.pipeline->cutout){
        auto slot=s.signature->atlas;
        if(slot.index<0||!s.heap||s.args[slot.index].kind!=32)return draw();
        atlas.ptr=s.args[slot.index].value+UINT64(slot.offset)*device->GetDescriptorHandleIncrementSize(resources);
    }
    draw();
    ++draws;
    if(s.pipeline->pack)packId=s.pipeline->pack;
    auto life=s.lifetime();
    if(!life||(!s.pass&&!begin(l,s,*life,camera)))return;
    auto& pass=*s.pass;
    if(life->casters.empty()||life->casters.back()!=s.pipeline->caster)life->casters.push_back(s.pipeline->caster);
    if(s.pipeline->terrainDepth){
        origoutputs(l,0,nullptr,FALSE,&pass.terrainDepth);
        origpipeline(l,s.pipeline->terrainDepth.Get());
        draw();
        if(life->depthPipelines.empty()||life->depthPipelines.back()!=s.pipeline->terrainDepth)
            life->depthPipelines.push_back(s.pipeline->terrainDepth);
    }
    pass.params.modelBase=s.pipeline->vs.cameraMode*4;
    common(l,pass,camera);
    if(atlas.ptr)origgraphicsTable(l,4,atlas);
    origpipeline(l,s.pipeline->caster.Get());
    origoutputs(l,0,nullptr,FALSE,&pass.shadowDepth);
    D3D12_VIEWPORT vp{0,0,float(pass.size),float(pass.size),0,1};
    D3D12_RECT rect{0,0,LONG(pass.size),LONG(pass.size)};
    origviewports(l,1,&vp);
    origscissors(l,1,&rect);
    draw();++replays;
    restore(l,s,false);
}
DS12(draw,void,List* l,UINT n,UINT instances,UINT start,UINT first){
    submitDraw(l,[&]{origdraw(l,n,instances,start,first);});
}
DS12(indexed,void,List* l,UINT n,UINT instances,UINT start,INT base,UINT first){
    submitDraw(l,[&]{origindexed(l,n,instances,start,base,first);});
}
static void fullscreenDraw(List* l){origdraw(l,3,1,0,0);}
#undef DS12

template<class T,class F> static bool callback(T* object,UINT slot,F fn,F& original){
    auto entry=*reinterpret_cast<void***>(object)+slot;
    if(*entry==reinterpret_cast<void*>(fn))return true;
    if(original&&*entry!=reinterpret_cast<void*>(original))return false;
    DWORD previous;
    if(!VirtualProtect(entry,sizeof(void*),PAGE_READWRITE,&previous))return false;
    if(!original)original=reinterpret_cast<F>(*entry);
    InterlockedExchangePointer(entry,reinterpret_cast<void*>(fn));
    VirtualProtect(entry,sizeof(void*),previous,&previous);
    return true;
}
#define HOOK12(o,i,n) if(!callback(o,i,n,orig##n))return false
static bool watchClosed(List* l){
    static std::mutex closedLock;
    std::lock_guard guard(closedLock);
    HOOK12(l,10,reset);
    return true;
}
static bool watchList(List* l,Alloc* a){
    static std::mutex registerLock;
    std::lock_guard guard(registerLock);
    HOOK12(a,8,recycle);
    HOOK12(l,9,closeList);
    HOOK12(l,20,topology);
    HOOK12(l,34,constant);
    HOOK12(l,36,constants);
    HOOK12(l,38,cbv);
    HOOK12(l,40,srv);
    HOOK12(l,42,uav);
    HOOK12(l,47,clearDepth);
    HOOK12(l,11,clear);
    HOOK12(l,21,viewports);
    HOOK12(l,22,scissors);
    HOOK12(l,25,pipeline);
    HOOK12(l,26,barriers);
    HOOK12(l,27,bundle);
    HOOK12(l,28,bindHeaps);
    HOOK12(l,29,computeRoot);
    HOOK12(l,30,graphicsRoot);
    HOOK12(l,31,computeTable);
    HOOK12(l,32,graphicsTable);
    HOOK12(l,46,outputs);
    HOOK12(l,12,draw);
    HOOK12(l,13,indexed);
    return true;
}
static bool install(Dev* d){
    HOOK12(d,10,makePipeline);
    HOOK12(d,16,makeRoot);
    HOOK12(d,14,makeHeap);
    HOOK12(d,17,makeCBV);
    HOOK12(d,18,makeSRV);
    HOOK12(d,19,makeUAV);
    HOOK12(d,20,makeRT);
    HOOK12(d,21,makeDS);
    HOOK12(d,24,copySimple);
    HOOK12(d,23,copyMany);
    HOOK12(d,12,makeList);
    Ref<ID3D12Device4> newer;
    if(SUCCEEDED(d->QueryInterface(IID_PPV_ARGS(&newer))))HOOK12(newer.Get(),51,makeClosed);
    return true;
}
#undef HOOK12
static bool start(){
    Ref<Dev> d;
    if(FAILED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d))))return false;
    config=settings;
    return initialize(d.Get())&&install(d.Get());
}
}
