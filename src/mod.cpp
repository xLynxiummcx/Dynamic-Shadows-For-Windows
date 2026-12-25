#include "renderer.hpp"
#include "panel.hpp"
#include "profiles.hpp"
#include "d3d12.inc"
static const BufferAPI* partner;
static std::atomic_bool scanReady;
static bool scanned=false;
static std::shared_ptr<Renderer> engine, replacement;
static std::recursive_mutex lock;
static std::vector<ShaderInfo> knownLayouts;
static void bindContext(ID3D11DeviceChild *);
static const GUID manualTag={0x6df3e7cb,0xfa11,0x4fac,{0x8e,0x27,0xc1,0xac,0x12,0x73,0x48,0xdc}};
static void rememberLayout(const ShaderInfo& match){
    if(match.layout>=terrain::firstAuto && (match.role==SolidVS || match.role==CutoutVS)){
        std::lock_guard guard(lock);
        auto same=[&](const ShaderInfo& known){
            return known.layout==match.layout && known.newbClock==match.newbClock;
        };
        if(std::none_of(knownLayouts.begin(),knownLayouts.end(),same)){
            knownLayouts.push_back(match);
            if(engine)engine->warmLayout(match);
            if(replacement)replacement->warmLayout(match);
        }
    }
}
static void identify(const void *code, SIZE_T bytes, ID3D11DeviceChild *shader) {
    if (busy || !shader || bytes < 32 || memcmp(code, "DXBC", 4))
        return;
    if(partner){
        partner->identify(code,bytes,shader);
        // Buffer-only packs can draw before the first terrain shader.
        Ref<PixelShader> pixel;
        if(SUCCEEDED(shader->QueryInterface(IID_PPV_ARGS(&pixel))) && partner->route(pixel.Get()))
            bindContext(shader);
    }
    // Keep the automatic result available if the compiler rejects a
    // profile, or if only one of the two bound stages opted in.
    auto manual=profiles::index.match(code,bytes);
    if(manual.role && SUCCEEDED(shader->SetPrivateData(manualTag,sizeof manual,&manual))){
        bindContext(shader);
        rememberLayout(manual);
    }
    auto id = (const BYTE *)code + 4;
    auto p = std::lower_bound(std::begin(shaders), std::end(shaders), id,
                              [](const ShaderRecord &r, const BYTE *k) { return memcmp(r.id, k, 16) < 0; });
    auto match = p != std::end(shaders) && !memcmp(p->id,id,16) ? p->info : terrain::classify(code,bytes);
    if(!match.custom && (match.role==SolidVS || match.role==CutoutVS)){
        auto camera=terrain::classify(code,bytes);
        match.cameraMode=camera.cameraMode;
        match.jitter=camera.jitter;
        match.terrainClock=camera.terrainClock;
    }
    match.packStage=profiles::index.packs.stage(profiles::keyOf(code));
    if((match.packStage || match.linkage) && !match.role)shader->SetPrivateData(tag,sizeof match,&match);
    if (match.role >= SolidPS && match.role <= ClockVS) {
        bindContext(shader);
        shader->SetPrivateData(tag, sizeof(ShaderInfo), &match);
        rememberLayout(match);
        if(match.linkage && match.role==CutoutVS){
            static std::atomic_uint logged{};
            if(!(logged.fetch_or(1u<<(match.layout-terrain::firstAuto)) & (1u<<(match.layout-terrain::firstAuto)))){
                auto m=terrain::lookup(match.layout).mapping;
                char msg[384];
                sprintf_s(msg,"Inferred terrain camera=%s world=%s uv=%s light=%s fog=%s",
                          m.combined?"combined":"split",m.world.c_str(),m.uv.c_str(),m.light.c_str(),
                          m.fog.empty()?"none":m.fog.c_str());
                logmsg(msg);
            }
        }
        static std::atomic_uint roles{};
        auto bit=1u << (match.custom ? 12+2*std::clamp(match.layout,0,4)+(match.role%2) : match.role);
        if (!(roles.fetch_or(bit) & bit)) {
            const char *names[]={"Solid PS","Solid VS","Cutout PS","Cutout VS","Sky PS","Sky VS","Clock PS","Clock VS"};
            char message[80];
            sprintf_s(message,"%s%s layout=%d",match.custom?"Custom ":"",names[match.role-SolidPS],match.layout);
            logmsg(message);
        }
        if (!hits++)
            logmsg("Matched Bedrock shader");
    }
}
static void **live;
void forwardContext(void **, void **);
// Retain one reference per stage to prevent pointer reuse. Context state
// swaps are safe because each draw still asks D3D for the bound objects.
struct StageCache {
    Ref<PixelShader> pixel;
    Ref<VertexShader> vertex;
    ShaderInfo ps,vs,manualPS,manualVS;
    static ShaderInfo profile(ID3D11DeviceChild* shader){
        ShaderInfo result;
        UINT size=sizeof result;
        if(shader && !profiles::index.entries.empty())shader->GetPrivateData(manualTag,&size,&result);
        return result;
    }
    UINT pack=0;
    int route=0;
    bool finalRoute=false;
    void read(Context* c){
        Ref<PixelShader> p;
        c->PSGetShader(&p,nullptr,nullptr);
        bool changed=pixel!=p;
        if(changed){
            pixel=std::move(p);
            ps=info(pixel.Get());
            manualPS=profile(pixel.Get());
            finalRoute=false;
        }
        if(partner && !finalRoute){
            finalRoute=scanned;
            route=partner->route(pixel.Get());
        }
        Ref<VertexShader> v;
        c->VSGetShader(&v,nullptr,nullptr);
        if(vertex!=v){
            changed=true;
            vertex=std::move(v);
            vs=info(vertex.Get());
            manualVS=profile(vertex.Get());
        }
        if(changed)pack=profiles::index.packs.select(vs.packStage,ps.packStage);
    }
};
static StageCache stages;
static Settings preferences;
static struct PackSelection {
    UINT active=0,requested=0,seen=0,misses=0,failed=UINT_MAX;
    bool terrain=false,mixed=false;
    void observe(UINT id){
        terrain=true;
        if(!id)return;
        if(seen && seen!=id)mixed=true;
        seen=id;
    }
    void finish(){
        // Ignore menus and brief gaps between configured terrain passes.
        if(mixed){requested=0;misses=0;}
        else if(seen){requested=seen;misses=0;}
        else if(terrain && requested && ++misses>=4){requested=0;misses=0;}
        if(requested!=failed)failed=UINT_MAX;
        terrain=mixed=false;
        seen=0;
    }
} selection;
template <typename F> void dispatch(Context *c,UINT vertexCount,F fn){
    if(busy){fn();return;}
    std::lock_guard guard(lock);
    if(!engine || engine->c.Get()!=c || !engine->startup.done()){fn();return;}
    busy=true;
    struct Reset {~Reset(){busy=false;}} reset;
    stages.read(c);
    auto a=stages.ps,vi=stages.vs;
    if(stages.manualVS.profileId && stages.manualVS.profileId==stages.manualPS.profileId){
        auto m=stages.manualVS;
        bool usable=m.layout<0?engine->sceneReady:
            engine->replayFor(m.layout,stages.manualPS.alphaTest,0).job.phase!=Progress::failed;
        if(usable){
            if(!m.terrainClock)m.terrainClock=vi.terrainClock;
            vi=m;
            a=stages.manualPS;
            a.layout=m.layout;
            static bool reported[2]{};
            auto replay=m.layout>=0;
            if(!reported[replay]){
                logmsg(replay?"Manual terrain profile selected (replay)":"Manual terrain profile selected (depth)");
                reported[replay]=true;
            }
        }
    }
    auto pixel=stages.pixel.Get();
    bool scene=vi.cameraMode && pixel && (vi.role==SolidVS || vi.role==CutoutVS);
    bool paired=vi.linkage ? vi.linkage==a.linkage :
        a.role && vi.role==a.role+1 && vi.layout==a.layout;
    bool companion=engine->bufferState && stages.route;
    if(companion && stages.route==1 && engine->surfaceTarget)
        engine->finishTerrain(); // water must see the shaded scene
    else if(!scene && !paired && engine->surfaceTarget)
        engine->beforeOtherDraw(a);
    auto original=[&]{
        if(!companion){fn();return;}
        partner->submit(engine->bufferState,pixel,stages.vertex.Get(),
            engine->active?engine->frameCB[engine->write].Get():nullptr,
            [](void* ptr){(*static_cast<F*>(ptr))();},&fn);
    };
    if((scene || paired) && (vi.role==SolidVS || vi.role==CutoutVS) && !(companion && stages.route==1))
        selection.observe(stages.pack);
    if(!settings.enabled || (!scene && !paired) || (companion && stages.route==1)){
        original();
        return;
    }
    if(!paired)vi.layout=-1;
    int role=scene?(a.alphaTest?CutoutPS:SolidPS):(a.layout>=2 && !a.alphaTest ? SolidPS : a.role);
    bool first=true;
    engine->nativeDraw(role,[&]{
        if(first){first=false;original();}
        else fn(); // shadow-only replays never request another screen snapshot
    },vi.mask!=0,vi.layout,vi.custom || a.custom,vi.newbClock,scene?&vi:nullptr,pixel,vertexCount);
}
using U = UINT;
static void finishBeforeRead(Context* c,ID3D11Resource* source){
    if(busy)return;
    std::lock_guard guard(lock);
    if(!engine || !engine->startup.done() || !engine->surfaceTarget || engine->c.Get()!=c)return;
    Ref<ID3D11Resource> scene;
    engine->surfaceTarget->GetResource(&scene);
    if(scene.Get()==source){
        busy=true;
        engine->finishTerrain();
        busy=false;
    }
}
static void STDMETHODCALLTYPE resolveColor(Context* c,ID3D11Resource* dst,U to,ID3D11Resource* src,U from,DXGI_FORMAT fmt){
    finishBeforeRead(c,src);
    reinterpret_cast<decltype(&resolveColor)>(live[57])(c,dst,to,src,from,fmt);
}
static void STDMETHODCALLTYPE copyColor(Context* c,ID3D11Resource* dst,ID3D11Resource* src){
    finishBeforeRead(c,src);
    reinterpret_cast<decltype(&copyColor)>(live[47])(c,dst,src);
}
static void STDMETHODCALLTYPE clearDepth(Context* c,DepthView* view,U flags,FLOAT value,UINT8 stencil){
    if(!busy && (flags&D3D11_CLEAR_DEPTH)){
        std::lock_guard guard(lock);
        if(engine && engine->startup.done() && engine->surfaceTarget && engine->surfaceDepth.Get()==view){
            busy=true;
            engine->finishTerrain();
            busy=false;
        }
    }
    reinterpret_cast<decltype(&clearDepth)>(live[53])(c,view,flags,value,stencil);
}
static void updatePanel(Device* device) {
    if (engine && engine->d.Get()!=device) return;
    selection.finish();
    bool saving=panel::state==1;
    if(saving || (selection.requested!=selection.active && selection.requested!=selection.failed) || replacement){
        std::lock_guard guard(panel::gate);
        auto& base=saving?panel::pending:preferences;
        auto pending=profiles::index.packs.configs[selection.requested].apply(base);
        if(replacement && !replacement->config.sameRenderer(pending))replacement.reset();
        bool rebuild=engine && pending.enabled && !pending.sameRenderer(settings);
        if(rebuild && !replacement){
            Settings old=settings;
            settings=pending;
            replacement=std::make_shared<Renderer>();
            settings=old;
            replacement->startAsync(engine->c.Get(),partner);
            for(auto& vi:knownLayouts)replacement->warmLayout(vi);
        }
        if(replacement && !replacement->startup.done()){
            if(replacement->startup.phase==Progress::failed){
                replacement.reset();
                if(saving)panel::state=-2;
                else {
                    logmsg("Pack renderer setup failed, retaining previous settings");
                    selection.failed=selection.requested;
                }
            }
            return;
        }
        if(replacement){
            for(auto& vi:knownLayouts)
                for(bool cutout:{false,true})
                    if(replacement->replayFor(vi.layout,cutout,vi.newbClock).job.phase==Progress::pending)return;
        }
        if(saving && !base.save(Settings::path())){
            replacement.reset();
            panel::state=-1;
            return;
        }
        settings=pending;
        if(replacement)engine=std::move(replacement);
        if(selection.active!=selection.requested){
            if(engine){engine->validHistory=false;engine->mesh.advance(false);}
            selection.active=selection.requested;
            panel::packActive=selection.active!=0;
            logmsg(selection.active?"Resource pack shadow settings applied":"Restored global shadow settings");
        }
        if(saving){
            preferences=base;
            panel::state=2;
            logmsg("Panel settings applied");
        }
    }
    if(!device)return; // D3D12 publishes its own status after applying settings.
    if(engine && engine->startup.phase==Progress::failed)panel::source=panel::Status::SetupFailed;
    else panel::source=panel::detect(settings,engine && engine->startup.done()?engine.get():nullptr);
}
static void boundary(IDXGISwapChain *s, U flags) {
    if (flags & DXGI_PRESENT_TEST)
        return;
    std::lock_guard guard(lock);
    Ref<Device> d;
    static bool seen11 = false, seen12 = false;
    if (SUCCEEDED(s->GetDevice(IID_PPV_ARGS(&d)))) {
        if (!seen11) {
            logmsg("Observed D3D11 swap chain");
            seen11 = true;
        }
        static unsigned frame = 0;
        ++frame;
        if (frame==60 || frame%600==0) {
            char msg[200];
            sprintf_s(msg,"frame=%u shader hits=%u draws=%u replays=%u resolves=%u",frame,
                      hits.load(),draws.load(),replays.load(),resolves.load());
            logmsg(msg);
        }
        if(engine && d==engine->d){
            busy=true;
            if(partner && !scanned && scanReady.load(std::memory_order_acquire)){
                partner->finishScan();
                scanned=true;
            }
            engine->installNext();
            if(replacement)replacement->installNext();
            busy=false;
        }
        if (engine && d == engine->d && engine->startup.done()){
            busy=true;
            engine->present();
            if(engine->bufferState)partner->present(engine->bufferState);
            busy=false;
        }
        updatePanel(d.Get());
    } else {
        Ref<ID3D12Device> dx12;
        if (SUCCEEDED(s->GetDevice(IID_PPV_ARGS(&dx12)))) {
            if(!seen12)logmsg("Observed D3D12 swap chain");
            seen12 = true;
            if(dx12!=ds12::device){if(!seen11)panel::source=panel::Status::Dx12;return;}
            static ds12::TerrainStatus status;
            ++ds12::presentNumber;
            const UINT events=ds12::activity.exchange(0);
            if(events&ds12::Resolved){
                selection.terrain=true;
                selection.seen=ds12::packId.exchange(0);
            }
            updatePanel(nullptr);
            {
                std::lock_guard configGuard(ds12::configLock);
                ds12::config=settings;
            }
            panel::source=status.update(settings.enabled,events,GetTickCount64());
        }
    }
}
static void attachRenderer(Context* c){
    engine=std::make_shared<Renderer>();
    engine->startAsync(c,partner);
}
static void extraCallbacks(void** table){
    table[53] = (void *)clearDepth;
    table[47] = (void *)copyColor;
    table[57] = (void *)resolveColor;
}
#include "d3d_callbacks.inc"
static DWORD WINAPI start(void *) {
    logmsg("DynamicShadows " DS_VERSION " loaded");
    wchar_t modulePath[32768]{};
    GetModuleFileNameW(panel::module,modulePath,32768);
    std::wstring folder(modulePath);
    auto sibling=folder.substr(0,folder.find_last_of(L"\\/")+1)+L"CustomBuffers11.dll";
    auto cb=GetModuleHandleW(L"CustomBuffers11.dll");
    if(!cb && GetFileAttributesW(sibling.c_str())!=INVALID_FILE_ATTRIBUTES){
        // Some loaders enumerate DynamicShadows first.
        for(int n=0;n<100 && !cb;n++){Sleep(10);cb=GetModuleHandleW(L"CustomBuffers11.dll");}
        if(!cb)logmsg("CustomBuffers11 not loaded, continuing with shadows only");
    }
    if(cb){
        auto get=reinterpret_cast<GetBuffers>(GetProcAddress(cb,"CB11_SharedRenderer_v2"));
        if(!get || !(partner=get())){
            logmsg("Standalone CustomBuffers11 detected. Use the matched shared renderer pair.");
            return 1;
        }
        partner->setup();
        logmsg("Shared CustomBuffers11 renderer active");
    }
    try{
        wchar_t exe[32768]{};
        auto length=GetModuleFileNameW(nullptr,exe,32768);
        if(length && length<32768){
            auto game=std::filesystem::path(exe).parent_path();
            profiles::discover(game,ds12::scanMaterial);
            ds12::scanSky(game);
        }
    }catch(...){
        profiles::index={};
        logmsg("Profile discovery failed, using automatic detection");
    }
    settings.load();
    preferences=settings;
    panel::committed=settings;
    logmsg(ds12::start()?"D3D12 shadow callbacks installed":"D3D12 shadow callbacks unavailable");
    bool ok=installCallbacks();
    if(ok){
        if(auto thread=CreateThread(nullptr,0,panel::run,nullptr,0,nullptr))
            CloseHandle(thread);
    }
    if(ok && partner){partner->scan();scanReady.store(true,std::memory_order_release);}
    return !ok;
}
extern "C" __declspec(dllexport) void DynamicShadows_Stats(UINT *out) {
    if (out) {
        out[0] = hits;
        out[1] = draws;
        out[2] = replays;
        out[3] = resolves;
    }
}
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved) {
    if (reason == DLL_PROCESS_DETACH && reserved) {
        // At process termination the graphics runtime can already be detached.
        // Never call the driver from static ComPtr destructors under loader lock.
        for (auto& entry : ds12::receivers) entry.second.Detach();
        ds12::shadowRoot.Detach();
        ds12::device.Detach();
    }
    if (reason == DLL_PROCESS_ATTACH) {

        panel::module=instance;
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        auto name = wcsrchr(path, L'\\');
        if (name && !_wcsicmp(name + 1, L"Minecraft.Windows.exe")) {
            HMODULE pin;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&start), &pin);
            if (auto thread = CreateThread(nullptr, 0, start, nullptr, 0, nullptr))
                CloseHandle(thread);
        }
    }
    return TRUE;
}
