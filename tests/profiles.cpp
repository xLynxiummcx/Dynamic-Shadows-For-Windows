#define DS_TEST
#include "../src/renderer.hpp"
#include "../src/profiles.hpp"
#define CHECK(expr) do{if(!(expr)){fprintf(stderr,"Line %d failed: %s\n",__LINE__,#expr);return 1;}}while(false)
static int selfTest(){
    using namespace profiles;
    const std::string buffer="dcl_constantbuffer CB0[41], immediateIndexed\n";
    auto detect=[&](std::string ops){return terrain::detectClock(nullptr,buffer+ops,8);};
    const std::string turn="mul r0.y, r1.x, l(6.283185)\nsincos r1.z, null, r0.y\n";
    CHECK(detect("frc r1.x, cb0[37].x\n"+turn)==37);
    CHECK(detect("mov r1.x, cb0[17].x\n"+turn+"sincos null, r0.y, r0.y\n")==17);
    CHECK(detect("mov r1.x, cb0[17].x\n"+turn)==0);
    CHECK(detect("frc r1.x, cb0[37].x\nmov r1.xy, v0.xyxx\n"+turn)==0);
    CHECK(detect("frc r1.x, cb0[37].x\n"+turn+"frc r1.x, cb0[12].x\n"+turn)==0);
    CHECK(!detect("frc r1.x, cb0[41].x\n"+turn) && !detect("frc r1.x, cb0[2].x\n"+turn));
    CHECK(!detect("frc r1.x, cb0[19].y\n"+turn));
    CHECK(terrain::detectClock(nullptr,buffer+"frc r1.x, cb0[6].x\n"+turn,4)==6);
    CHECK(!terrain::detectClock(nullptr,buffer+"frc r1.x, cb0[14].x\n"+turn,8,14));
    const std::string header="[Terrain]\nversion=1\nmode=replay\ncamera=combined\n";
    const std::string rules=header+"world=PACKPOS2\nuv=TEXCOORD6\nlight=LIGHT3\nclock=9\n";
    Profile p;
    CHECK(parse(rules,p));
    CHECK(!parse(rules+"clock=8\n",p));
    CHECK(!parse(rules+"jitter=2\n",p));
    CHECK(!parse(rules+"unknown=1\n",p));
    CHECK(!parse(header+"world=POS0\nuv=POS0\nlight=LIGHT3",p));
    CHECK(!parse(header+"world=POS0\nuv=UV0",p));
    CHECK(!parse(rules+"fog=COLOR2;bad",p));
    const char code[]=R"(
        cbuffer Params:register(b0){float4 m[10];float4 BUILTIN_MinecraftTimeOfDay;}
        struct Terrain {float4 pos:SV_Position;float3 w:PACKPOS2;float2 l:LIGHT3;centroid float2 uv:TEXCOORD6;};
        Terrain vs(float4 color:COLOR0,float3 p:POSITION0,float2 uv:TEXCOORD0,float2 light:TEXCOORD1){
            Terrain t;
            t.w=p.x*m[4].xyz+p.y*m[5].xyz+p.z*m[6].xyz+m[7].xyz;
            t.pos=t.w.x*m[0]+t.w.y*m[1]+t.w.z*m[2]+m[3];
            t.uv=uv;t.l=light+m[9].xx+BUILTIN_MinecraftTimeOfDay.xx;return t;
        }
        float4 ps(Terrain t):SV_Target{clip(t.uv.x-.5);return float4(t.w,t.l.y);}
    )";
    Ref<ID3DBlob> vs,ps;
    CHECK(SUCCEEDED(D3DCompile(code,sizeof code-1,nullptr,nullptr,nullptr,"vs","vs_5_0",0,0,&vs,nullptr)));
    CHECK(SUCCEEDED(D3DCompile(code,sizeof code-1,nullptr,nullptr,nullptr,"ps","ps_5_0",0,0,&ps,nullptr)));
    auto dir=fs::current_path()/"profile-test"/"renderer"/"materials";
    fs::create_directories(dir);
    std::ofstream(dir/"shadowRender.ini")<<rules;
    {
        std::ofstream file(dir/"RenderChunk.material.bin",std::ios::binary);
        for(auto blob:{vs.Get(),ps.Get()})
            file.write(static_cast<const char*>(blob->GetBufferPointer()),blob->GetBufferSize());
    }
    std::ofstream(dir/"DynamicShadows.material.ini")<<"[Terrain]\nversion=1\nmode=depth\ncamera=combined\n";
    Index db;
    CHECK(db.load(dir) && db.entries.size()==2);
    auto match=[&]{return db.match(vs->GetBufferPointer(),vs->GetBufferSize());};
    auto v=match();
    CHECK(v.role==CutoutVS && v.layout>=terrain::firstAuto && v.terrainClock==9);
    auto vsKey=keyOf(vs->GetBufferPointer());
    Index inferred;
    auto noClock=db.entries.at(vsKey);
    noClock.clock=0;
    inferred.add(vsKey,noClock);
    CHECK(inferred.match(vs->GetBufferPointer(),vs->GetBufferSize()).terrainClock==10);
    CHECK(db.match(ps->GetBufferPointer(),ps->GetBufferSize()).alphaTest);
    auto automatic=terrain::classify(vs->GetBufferPointer(),vs->GetBufferSize());
    CHECK(automatic.cameraMode==1 && automatic.layout==v.layout && automatic.linkage);
    auto pixelInfo=terrain::classify(ps->GetBufferPointer(),ps->GetBufferSize());
    CHECK(pixelInfo.linkage==automatic.linkage && pixelInfo.alphaTest);
    CHECK(terrain::lookup(automatic.layout).mapping==p.fields);
    Bytecode b;
    CHECK(Renderer::compileReplay(settings,b,v.layout,true,0));
    auto id=keyOf(vs->GetBufferPointer());
    db.entries[id].fields.world="MISSING0";
    db.groups.push_back(db.entries[id]);
    CHECK(!match().role);
    db.entries[id]=p;
    db.entries[id].clock=13;
    db.groups.push_back(db.entries[id]);
    CHECK(!match().role);
    Profile depth;
    CHECK(parse("[Terrain]\nversion=1\nmode=depth\ncamera=combined",depth));
    db.groups.push_back(depth);
    db.entries[id]=depth;
    CHECK(match().cameraMode==1 && match().layout==-1);
    db.add(id,p);
    CHECK(!match().role && db.conflicts.count(id)==1);
    auto root=dir.parent_path().parent_path();
    std::ofstream(root/"DynamicShadows.ini")<<"[Shadows]\npreset=2\nstrength=0.44\nelevation=47\ngui_scale=120\n";
    std::ofstream(dir/"DynamicShadows.ini")<<"[Shadows]\nstrength=0.5\nelevation=nan\nshadow_distance=900\n"
        "moon_shadows=0\nenabled=1\n[Other]\nstrength=0.9\n";
    Overrides cfg;
    cfg.read(root/"DynamicShadows.ini");
    cfg.read(dir/"DynamicShadows.ini");
    Settings base;
    base.enabled=false;
    auto applied=cfg.apply(base);
    CHECK(!applied.enabled && applied.resolution==2048 && applied.cfg.shadowDist==192);
    CHECK(applied.gui.scale==100 && applied.cfg.strength==0.5f && applied.sun.elevation==47);
    CHECK(!applied.sun.moon && base.cfg.strength==0.62f);
    Index other;
    auto& packs=other.packs;
    auto group=packs.group(cfg);
    Index combined;
    CHECK(combined.load(dir,combined.packs.group(cfg)));
    CHECK(combined.entries.at(id).fields.world=="PACKPOS2" && combined.packs.stage(id));
    fs::remove(dir/"shadowRender.ini");
    Index legacy;
    CHECK(legacy.load(dir) && legacy.entries.at(id).fields.world.empty());
    std::ofstream(root/"shadowRender.ini")<<rules;
    Index atRoot;
    CHECK(atRoot.load(dir,atRoot.packs.group(cfg),root));
    CHECK(atRoot.entries.at(id).fields.world=="PACKPOS2" && atRoot.packs.stage(id));
    Index standalone;
    CHECK(standalone.load(dir,0,root) && standalone.entries.at(id).fields.world=="PACKPOS2");
    std::ofstream(dir/"shadowRender.ini")<<"[Terrain]\nversion=1\nmode=depth\ncamera=combined\n";
    Index local;
    CHECK(local.load(dir,0,root) && local.entries.at(id).fields.world.empty());
    std::ofstream(dir/"shadowRender.ini")<<rules;
    auto plain=root/"plain";
    fs::create_directories(plain);
    fs::copy_file(dir/"RenderChunk.material.bin",plain/"RenderChunk.material.bin",fs::copy_options::overwrite_existing);
    other.load(plain,group);
    auto vid=packs.stage(id),pid=packs.stage(keyOf(ps->GetBufferPointer()));
    CHECK(other.entries.empty() && group && packs.select(vid,pid)==group);
    packs.add(id,0);
    CHECK(packs.select(vid,pid)==group && !packs.select(vid,0));
    other.load(plain,0);
    CHECK(!packs.select(vid,pid));
    printf("Manual mapping, packed linkage, cutout, depth, invalid settings and conflicts passed\n");
    return 0;
}
int wmain(int argc,wchar_t** argv){
    if(argc==1)return selfTest();
    if(argc==3 && !wcscmp(argv[1],L"--examples")){
        const std::filesystem::path dir(argv[2]);
        for(auto name:{"replay.ini","depth.ini","Yildirim-26.60.ini"}){
            std::ifstream file(dir/name,std::ios::binary);
            profiles::Profile p;
            CHECK(file && profiles::parse(std::string(std::istreambuf_iterator<char>(file),{}),p));
            CHECK(p.fields.world.empty()==(std::string_view(name)=="depth.ini"));
        }
        profiles::Overrides pack;
        pack.read(dir/"DynamicShadows.ini");
        auto cfg=pack.apply(Settings{});
        CHECK(cfg.cfg.strength==0.50f && cfg.cfg.shadowDist==72.f);
        return 0;
    }
    bool automatic=argc==3 && !wcscmp(argv[1],L"--auto");
    if(argc!=2 && !automatic){fprintf(stderr,"Usage: profile_check.exe [--auto] <pack root or materials directory>\n");return 2;}
    profiles::Index db;
    namespace fs=std::filesystem;
    std::error_code ec;
    auto dir=fs::weakly_canonical(fs::absolute(argv[argc-1],ec),ec);
    if(ec || dir.empty())return 2;
    if(!dir.has_filename())dir=dir.parent_path();
    fs::path root;
    if(fs::exists(dir/L"renderer/materials/RenderChunk.material.bin",ec)){
        root=dir;
        dir/=L"renderer/materials";
    }else if(!_wcsicmp(dir.filename().c_str(),L"materials") &&
             !_wcsicmp(dir.parent_path().filename().c_str(),L"renderer")){
        root=dir.parent_path().parent_path();
    }
    if(!automatic && !db.load(dir,0,root)){fprintf(stderr,"Missing or invalid profile or RenderChunk material\n");return 2;}
    if(fs::file_size(dir/L"RenderChunk.material.bin",ec)>64*1024*1024 || ec)return 2;
    std::ifstream file(dir/L"RenderChunk.material.bin",std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(file)),{});
    int vertex=0,pixel=0,skipped=0;
    std::set<int> layouts;
    std::set<UINT> pixelLinks;
    std::map<int,UINT> inferred;
    int depth=0;
    std::set<profiles::Key> seen;
    for(size_t i=0;(i=data.find("DXBC",i))!=data.npos;i+=4){
        if(data.size()-i<32)break;
        UINT len;memcpy(&len,data.data()+i+24,4);
        if(len<32 || len>data.size()-i)continue;
        auto code=data.data()+i;
        i+=len-4;
        auto id=profiles::keyOf(code);
        if(!seen.insert(id).second)continue;
        auto s=automatic?terrain::classify(code,len):db.match(code,len);
        if(automatic){
            if(s.role==SolidVS || s.role==CutoutVS){
                if(s.layout<0 && s.cameraMode){++depth;continue;}
                if(s.layout<0)continue;
                ++vertex;
                if(s.linkage)inferred[s.layout]=s.linkage;
                else if(s.layout>=terrain::firstAuto && !s.newbClock)layouts.insert(s.layout);
            }else if(s.linkage || s.role==SolidPS || s.role==CutoutPS){
                ++pixel;
                if(s.linkage)pixelLinks.insert(s.linkage);
            }
            continue;
        }
        if(s.role==CutoutVS){
            ++vertex;
            auto& profile=db.entries.at(id);
            // Match dispatch when a pack-specific automatic detector knows
            // the slot but generic inference leaves the profile undecided.
            if(!s.terrainClock)s.terrainClock=terrain::classify(code,len).terrainClock;
            if(s.terrainClock)printf("%s %s clock b0[%u].x\n",
                (s.mask?profile.batchClock:profile.clock)?"Explicit":"Detected",
                s.mask?"instanced":"regular",s.terrainClock);
            if(s.layout>=terrain::firstAuto)layouts.insert(s.layout);
        }else if(s.role==CutoutPS)++pixel;
        else{
            ++skipped;
            printf("Automatic fallback for ");
            for(auto x:id)printf("%02x",x);
            puts("");
        }
    }
    if(automatic){
        for(auto [layout,link]:inferred){
            auto m=terrain::lookup(layout).mapping;
            if(!pixelLinks.count(link)){++depth;continue;}
            printf("camera=%s world=%s uv=%s light=%s fog=%s\n",m.combined?"combined":"split",
                   m.world.c_str(),m.uv.c_str(),m.light.c_str(),m.fog.empty()?"none":m.fog.c_str());
            layouts.insert(layout);
        }
        printf("Automatic terrain VS %d, candidate PS %d, depth fallbacks %d\n",vertex,pixel,depth);
        if(!vertex && !depth)return 1;
    }else{
        printf("Manual vertex programs %d, pixel programs %d, unmatched %d\n",vertex,pixel,skipped);
        if(!vertex || !pixel)return 1;
    }
    for(int layout:layouts)for(bool cutout:{false,true}){
        Bytecode b;
        CHECK(Renderer::compileReplay(settings,b,layout,cutout,0));
    }
    puts(automatic?"Automatic inspection complete":"Profile validation passed");
    return 0;
}
