// Build both transforms once per frame. Keep the GPU model buffer on
// the GPU and preserve the game's ranged CB bindings.
Ref<ID3D11ComputeShader> trackCS, packedTrackCS, newbTrackCS[2];
Ref<Buffer> frameCB[2], trackOutput;
Ref<ShaderView> blockers[2];
Ref<ShaderView> tileBounds[2];
Ref<ID3D11UnorderedAccessView> tileWrites[2],blockerWrites[2];
Ref<ID3D11ComputeShader> retainCS;
bool retained=false,retainedLastFrame=false;
UINT predicatedCasters=0;
#include "geometry.inc"
// Predication belongs to the game's camera pass. Keep it on the original
// draw and receiver, but never on light-space work or motion tracking.
struct LightPass {
    Context* ctx;
    Ref<ID3D11Predicate> predicate;
    BOOL value=FALSE;
    LightPass(Context* c,UINT& counter):ctx(c){
        ctx->GetPredication(&predicate,&value);
        if(predicate){
            ctx->SetPredication(nullptr,FALSE);
            ++counter;
        }
    }
    void restore(){
        if(predicate){ctx->SetPredication(predicate.Get(),value);predicate.Reset();}
    }
    ~LightPass(){restore();}
};
bool initBlockers(ID3DBlob* shader){
    UINT side=std::min(nativeSide,1024u);
    for(int i=0;i<2;i++){
        D3D11_TEXTURE2D_DESC td{(side+7)/8,(side+7)/8,1,1,DXGI_FORMAT_R32_UINT,{1,0},D3D11_USAGE_DEFAULT,
            D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS};
        Ref<Texture2D> tiles;
        if(FAILED(d->CreateTexture2D(&td,nullptr,&tiles))||
           FAILED(d->CreateShaderResourceView(tiles.Get(),nullptr,&tileBounds[i]))||
           FAILED(d->CreateUnorderedAccessView(tiles.Get(),nullptr,&tileWrites[i])))return false;
        td.Width=td.Height=side;
        Ref<Texture2D> cache;
        if(FAILED(d->CreateTexture2D(&td,nullptr,&cache))||
           FAILED(d->CreateShaderResourceView(cache.Get(),nullptr,&blockers[i]))||
           FAILED(d->CreateUnorderedAccessView(cache.Get(),nullptr,&blockerWrites[i])))return false;
    }
    return SUCCEEDED(d->CreateComputeShader(shader->GetBufferPointer(),shader->GetBufferSize(),nullptr,&retainCS));
}
// Run in the isolated resolve context. Only cache the central portion of
// the light map. The cache is rebuilt from the previous frame, never from
// an earlier resolve of the same frame.
ShaderView* retainBlockers(bool visible=false){
    if(resolveMesh(visible))return nullptr;
    if(!retainCS)return nullptr;
    c->CSSetShader(retainCS.Get(),nullptr,0);
    c->CSSetConstantBuffers(9,1,frameCB[write].GetAddressOf());
    ShaderView* input[]={maps[write].solid.srv.Get(),
        validHistory && retainedLastFrame?blockers[1-write].Get():nullptr};
    c->CSSetShaderResources(9,2,input);
    ID3D11UnorderedAccessView* output[]={tileWrites[write].Get(),blockerWrites[write].Get()};
    c->CSSetUnorderedAccessViews(2,2,output,nullptr);
    UINT groups=(std::min(nativeSide,1024u)+7)/8;
    c->Dispatch(groups,groups,1);
    ID3D11UnorderedAccessView* empty[2]{};
    c->CSSetUnorderedAccessViews(2,2,empty,nullptr);
    retained=true;
    return blockers[write].Get();
}
Ref<ID3D11UnorderedAccessView> trackView;
// Preserve the nine CustomBuffers11 float4s and append three camera rows.
static constexpr UINT trackBytes = 192;
bool initTracking(ID3DBlob *code) {
    if (FAILED(d->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &trackCS)))
        return false;
    D3D11_BUFFER_DESC bd{trackBytes, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
    float empty[trackBytes / sizeof(float)]{};
    D3D11_SUBRESOURCE_DATA init{empty};
    for (auto &cb : frameCB)
        if (FAILED(d->CreateBuffer(&bd, &init, &cb)))
            return false;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 16;
    if (FAILED(d->CreateBuffer(&bd, nullptr, &trackOutput)))
        return false;
    D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};
    desc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    desc.Buffer.NumElements = trackBytes / 16;
    return SUCCEEDED(d->CreateUnorderedAccessView(trackOutput.Get(), &desc, &trackView));
}
// For instanced terrain, b0 contains no model matrix. Capture one
// translation in the same register as the ordinary model, using the
// original draw arguments so indexed and indirect base instances work.
Ref<VertexShader> originVS;
Ref<ID3D11GeometryShader> originGS;
Ref<Buffer> originStream, originCB, emptyOrigin;
bool initOrigin(ID3DBlob *vs, ID3DBlob *gs) {
    if (FAILED(d->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &originVS)))
        return false;
    D3D11_SO_DECLARATION_ENTRY so{0, "TEXCOORD", 0, 0, 4, 0};
    UINT stride = 16;
    if (FAILED(d->CreateGeometryShaderWithStreamOutput(gs->GetBufferPointer(), gs->GetBufferSize(), &so, 1,
                                                       &stride, 1, D3D11_SO_NO_RASTERIZED_STREAM, nullptr,
                                                       &originGS)))
        return false;
    D3D11_BUFFER_DESC bd{192, D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT};
    if (FAILED(d->CreateBuffer(&bd, nullptr, &originStream)))
        return false;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(d->CreateBuffer(&bd, nullptr, &originCB)))
        return false;
    float zero[48]{};
    D3D11_SUBRESOURCE_DATA init{zero};
    return SUCCEEDED(d->CreateBuffer(&bd, &init, &emptyOrigin));
}
template <typename F> bool captureOrigin(F draw) {
    Buffer *streams[4]{};
    c->SOGetTargets(4, streams);
    bool used = false;
    for (auto s : streams)
        if (s) {
            s->Release();
            used = true;
        }
    if (used)
        return false;
    Ref<VertexShader> vs;
    Ref<PixelShader> ps;
    c->VSGetShader(&vs, nullptr, nullptr);
    c->PSGetShader(&ps, nullptr, nullptr);
    c->CopyResource(originStream.Get(), emptyOrigin.Get());
    // Exactly one float4 fits, even if the primitive counter resets per instance.
    UINT off = 11 * 16;
    c->SOSetTargets(1, originStream.GetAddressOf(), &off);
    c->VSSetShader(originVS.Get(), nullptr, 0);
    c->GSSetShader(originGS.Get(), nullptr, 0);
    c->PSSetShader(nullptr, nullptr, 0);
    draw();
    c->SOSetTargets(0, nullptr, nullptr);
    c->VSSetShader(vs.Get(), nullptr, 0);
    c->GSSetShader(nullptr, nullptr, 0);
    c->PSSetShader(ps.Get(), nullptr, 0);
    c->CopyResource(originCB.Get(), originStream.Get());
    return true;
}
template <typename F> void trackMotion(bool instanced, F draw, bool packed, int newb=0) {
    bool fromBatch = instanced && captureOrigin(draw);
    Ref<Buffer> model;
    UINT from = 0, size = 0;
    c->VSGetConstantBuffers1(0, 1, &model, &from, &size);
    Ref<ID3D11ComputeShader> old;
    Ref<ID3D11UnorderedAccessView> uav;
    c->CSGetShader(&old, nullptr, nullptr);
    c->CSGetUnorderedAccessViews(0, 1, &uav);
    Buffer *saved[5]{};
    UINT offset[5]{}, length[5]{};
    c->CSGetConstantBuffers1(9, 5, saved, offset, length);
    c->CSSetShader(newb ? newbTrackCS[newb-23].Get() : packed ? packedTrackCS.Get() : trackCS.Get(), nullptr, 0);
    auto previous=validHistory?frameCB[1-write].Get():nullptr;
    bool delayed=projectedSky && !skySeen && pendingDisc && previous;
    bool hold=projectedSky && !skySeen && !delayed;
    auto light=hold?(previous?previous:fixedLight.Get()):lightCB[write].Get();
    auto clockInput=clockSampleAge<3?clockCB.Get():(delayed?previousCamera.Get():noClock.Get());
    Buffer *inputs[] = {light,previous,fromBatch?originCB.Get():nullptr,clockInput,nullptr};
    pendingDisc=false;
    c->CSSetConstantBuffers(9, 5, inputs);
    // Save the camera even if the first SunMoon draw is still to come.
    if ((bufferState || config.sun.dayCycle) && model && size>=4)
        c->CSSetConstantBuffers1(13,1,model.GetAddressOf(),&from,&size);
    if (!instanced && model && size >= 12)
        c->CSSetConstantBuffers1(11, 1, model.GetAddressOf(), &from, &size);
    c->CSSetUnorderedAccessViews(0, 1, trackView.GetAddressOf(), nullptr);
    c->Dispatch(1, 1, 1);
    c->CSSetUnorderedAccessViews(0, 1, uav.GetAddressOf(), nullptr);
    c->CSSetShader(old.Get(), nullptr, 0);
    for (UINT i = 0; i < 5; i++) {
        if (saved[i]) {
            c->CSSetConstantBuffers1(9 + i, 1, &saved[i], &offset[i], &length[i]);
            saved[i]->Release();
        } else
            c->CSSetConstantBuffers(9 + i, 1, &saved[i]);
    }
    c->CopyResource(frameCB[write].Get(), trackOutput.Get());
}
// Each map owns the light vector used to render it. Do not change a
// projection halfway through a frame if the sky arrives after terrain.
UINT nativeSide = config.resolution;
Ref<ID3D11GeometryShader> castGS[4], sunGS,discGS;
bool projectedSky=false,pendingDisc=false;

Ref<PixelShader> receivePS[6], cutPS;
Ref<PixelShader> recordPS[6], shadePS;
TextureTarget surfaces, receiverDepth;
Ref<RenderTarget> surfaceTarget;
Ref<DepthView> surfaceDepth;
bool currentSolids = true;
Ref<ID3D11Query> shaded;
bool measuring = false, pending = false;
UINT nextProbe = 10;
void endProbe() {
    if (measuring) {
        c->End(shaded.Get());
        measuring = false;
        pending = true;
    } else if (pending) {
        UINT64 pixels = 0;
        if (c->GetData(shaded.Get(), &pixels, sizeof pixels, D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK) {
            char msg[128];
            sprintf_s(msg,"GPU shadow samples passing depth and occlusion: %llu",pixels);
            logmsg(msg);
            pending = false;
            nextProbe = frames + (pixels ? 600 : 120);
        }
    }
}
UINT resolvedGroups = 0, interleavedDraws = 0, mergedBreaks = 0, firstResolveCount = 0;
bool intervening = false;
Ref<ID3D11DepthStencilState> equalDepth;
Ref<ID3D11BlendState> dim;
Ref<Buffer> sunStream, fixedLight, lightCB[2], clockCB, noClock, previousCamera;
// A direct model clock does not initialize the separate clock buffer.
UINT clockAge = 3,clockSampleAge=3;
void captureClock(UINT slot=6,bool terrain=false) {
    // ProjectSta Sky SM5 VS b0, GameTimeOfDay at byte offset 96.
    if (!config.sun.dayCycle || !partial) return;
    Ref<Buffer> source;
    UINT start=0, count=0;
    c->VSGetConstantBuffers1(0,1,&source,&start,&count);
    if (!source || count<=slot) return;
    D3D11_BUFFER_DESC desc{};
    source->GetDesc(&desc);
    UINT offset = (start+slot)*16;
    if (offset+16>desc.ByteWidth) return;
    D3D11_BOX box{offset,0,0,offset+16,1,1};
    c->CopySubresourceRegion1(clockCB.Get(),0,0,0,0,source.Get(),0,&box,0);
    if (clockAge==3) logmsg(terrain?"Using terrain time-of-day register":"Using BUILTIN_MinecraftTimeOfDay from Sky VS");
    clockSampleAge=clockAge=0;
}
bool nativeReady = false, attempted = false, skySeen = false;
void prepareLight(){
    // A projected disc belongs to its camera. Do not keep rotating a stale
    // screen position into the world after the pack stops drawing the sky.
    if(projectedSky && !skySeen && skyAge>=3){
        c->CopyResource(sunStream.Get(),fixedLight.Get());
        pendingDisc=projectedSky=false;
    }
    c->CopyResource(lightCB[write].Get(),sunStream.Get());
}
UINT nativeReceivers = 0, sunCount = 0, alphaCount = 0;
#ifdef CB_VERBOSE
Ref<Buffer> lightReadback;
bool lightPending = false, lightSummary = false;
UINT lightFrame = 0;
// Sample a few section translations to distinguish real model drift
// from missing casters in reports. Never wait for a GPU readback.
Ref<Buffer> sectionProbe;
UINT probeCount = 0, probeFrame = 0;
void sampleSection(Buffer *model, UINT start) {
    if (!partial || diag.frame % 6 != 0 || probeCount >= 32 || (probeCount && probeFrame != diag.frame))
        return;
    if (!sectionProbe) {
        D3D11_BUFFER_DESC bd{32 * 16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ};
        if (FAILED(d->CreateBuffer(&bd, nullptr, &sectionProbe)))
            return;
    }
    UINT from = 16 * (start + 11);
    D3D11_BOX part{from, 0, 0, from + 16, 1, 1};
    c->CopySubresourceRegion1(sectionProbe.Get(), 0, 16 * probeCount, 0, 0, model, 0, &part, 0);
    ++probeCount;
    probeFrame = diag.frame;
}
void reportSections() {
    if (!probeCount || probeFrame == diag.frame)
        return;
    D3D11_MAPPED_SUBRESOURCE data{};
    HRESULT result = c->Map(sectionProbe.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &data);
    if (result == DXGI_ERROR_WAS_STILL_DRAWING)
        return;
    if (SUCCEEDED(result)) {
        const float *origin = static_cast<const float *>(data.pData);
        float peak[3]{};
        UINT count = 0;
        for (UINT i = 0; i < probeCount; i++) {
            auto row = origin + 4 * i;
            if (!(fabsf(origin[3] - 1) < .001f && fabsf(row[3] - 1) < .001f))
                continue;
            ++count;
            for (int axis = 0; axis < 3; axis++) {
                float delta = row[axis] - origin[axis];
                peak[axis] = std::max(peak[axis], fabsf(delta - 16 * roundf(delta / 16)));
            }
        }
        c->Unmap(sectionProbe.Get(), 0);
        diag.line("sections frame=%u samples=%u maxOffset=(%.5f %.5f %.5f)", probeFrame, count, peak[0],
                  peak[1], peak[2]);
    }
    probeCount = 0;
}
void reportSun() {
    reportSections();
    if (lightPending) {
        D3D11_MAPPED_SUBRESOURCE value{};
        if (SUCCEEDED(c->Map(lightReadback.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &value))) {
            const float *a = static_cast<const float *>(value.pData);
            char msg[160];
            sprintf_s(msg, "Shadow light source=%s vector=(%.4f, %.4f, %.4f)",
                      a[3] > .5f ? "SunMoon" : "fallback", a[0], a[1], a[2]);
            if (lightSummary)
                logmsg(msg);
            sprintf_s(msg, "Shadow camera paired=%d origin=(%.3f %.3f %.3f) delta=(%.3f %.3f %.3f)",
                      int(a[11]), a[4], a[5], a[6], a[8], a[9], a[10]);
            if (lightSummary)
                logmsg(msg);
            if (lightSummary) {
                sprintf_s(msg, "Clock phase=%.6f gain=%.4f", a[20], a[24]);
                logmsg(msg);
            }
            diag.line("motion frame=%u paired=%d delta=(%.5f %.5f %.5f) phase=(%.4f %.4f)", lightFrame,
                      int(a[11]), a[8], a[9], a[10], a[12] * nativeSide * .5, a[13] * nativeSide * .5);
            c->Unmap(lightReadback.Get(), 0);
            lightPending = false;
        }
    }
    if (!lightPending && active && (frames < 3 || frames == 59 || frames % 30 == 29)) {
        if (!lightReadback) {
            D3D11_BUFFER_DESC bd{trackBytes, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ};
            if (FAILED(d->CreateBuffer(&bd, nullptr, &lightReadback)))
                return;
        }
        lightFrame = diag.frame;
        lightSummary = frames < 3 || frames == 59 || frames % 300 == 299;
        c->CopyResource(lightReadback.Get(), frameCB[write].Get());
        lightPending = true;
    }
}
#endif
struct Replay {
    CompileJob job;
    bool attempted=false, ready=false, packed=false;
    Ref<ID3D11GeometryShader> cast, surface;
    Ref<PixelShader> receive, record;
};
Replay automatic[terrain::maxAuto][2];
Replay classic[terrain::maxAuto][2][2];
Replay& replayFor(int layout,bool alpha,int newb){
    return newb?classic[layout-terrain::firstAuto][newb-23][alpha]:automatic[layout-terrain::firstAuto][alpha];
}
bool requestReplay(Replay& replay,int layout,bool alpha,int newb){
    if(replay.job.phase!=Progress::cold)return replay.job.done();
    return compileOnce(replay.job,[cfg=config,layout,alpha,newb](Bytecode& b){
        return compileReplay(cfg,b,layout,alpha,newb);
    },[this,&replay,layout,alpha,newb](Bytecode& b){
        return (!async || startup.done()) && installReplay(b,replay,layout,alpha,newb);
    });
}
void warmLayout(ShaderInfo vi){
    if(startup.phase==Progress::failed)return;
    if(vi.layout<terrain::firstAuto || vi.layout>=terrain::firstAuto+terrain::maxAuto)return;
    for(bool alpha:{false,true})
        requestReplay(replayFor(vi.layout,alpha,vi.newbClock),vi.layout,alpha,vi.newbClock);
}
bool buildReplay(Replay& replay,int layout,bool alpha,int newb=0){
    return requestReplay(replay,layout,alpha,newb);
}
static bool compileReplay(const Settings& cfg,Bytecode& b,int layout,bool alpha,int newb){
    auto sig=terrain::lookup(layout);
    b.packed=newb || sig.model>=2 || sig.izh || sig.mapping.combined;
    std::string src=cfg.constants()+sig.declaration+
        "#define AUTO_TERRAIN 1\n#define LAYOUT "+std::to_string(sig.model)+
        "\n#define MAP_SIZE "+std::to_string(cfg.resolution)+"\n";
    if(alpha)src+="#define CUTOUT 1\n";
    if(sig.izh || sig.mapping.combined)src+="#define COMBINED_MODEL 1\n";
    if(newb){
        src+="#define NEWB 1\n";
        if(cfg.sun.dayCycle)src+="#define NEWB_CLOCK "+std::to_string(newb)+"\n";
    }
    if(!sig.fog)src+="#define NO_FOG 1\n";
    // Distinct interpolation modes keep the compiler from coalescing
    // two float2 inputs when the pack assigned each its own register.
    if(sig.separateUV)src.insert(src.find("float2 uv:"),"centroid ");
    src+=nativeLightCode;
    auto compile=[&](const char* entry,const char* profile,Ref<ID3DBlob>& code){
        Ref<ID3DBlob> error;
        HRESULT hr=D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,entry,profile,
                              D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error);
        if(FAILED(hr) && error)logmsg(static_cast<const char*>(error->GetBufferPointer()));
        // HLSL may repack adjacent fields. Reject a changed signature
        // instead of reading a different vertex register in the replay.
        return SUCCEEDED(hr) && (profile[0]=='c' || terrain::accepts(code.Get(),sig));
    };
    return compile("caster","gs_5_0",b.cast[0]) && compile("receive","ps_5_0",b.receive[0]) &&
        compile("recordSurface","ps_5_0",b.record[0]) &&
        (!newb || (compile("newbSurface","gs_5_0",b.surface) && compile("track","cs_5_0",b.tracker)));
}
bool installReplay(Bytecode& b,Replay& replay,int layout,bool alpha,int newb){
    replay.packed=b.packed;
    auto& gs=b.cast[0];auto& ps=b.receive[0];auto& record=b.record[0];
    replay.ready=(mesh.ready && !alpha ? MeshCache::streamShader(d.Get(),gs.Get(),replay.cast) :
        SUCCEEDED(d->CreateGeometryShader(gs->GetBufferPointer(),gs->GetBufferSize(),nullptr,&replay.cast))) &&
        SUCCEEDED(d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&replay.receive)) &&
        SUCCEEDED(d->CreatePixelShader(record->GetBufferPointer(),record->GetBufferSize(),nullptr,&replay.record));
    if(newb && replay.ready){
        auto& trackShader=newbTrackCS[newb-23];
        auto& surface=b.surface;auto& tracker=b.tracker;
        replay.ready=
            SUCCEEDED(d->CreateGeometryShader(surface->GetBufferPointer(),surface->GetBufferSize(),nullptr,&replay.surface)) &&
            (trackShader || (
             SUCCEEDED(d->CreateComputeShader(tracker->GetBufferPointer(),tracker->GetBufferSize(),nullptr,&trackShader))));
        logmsg(!replay.ready?"Newb setup failed":newb==23?"Newb terrain ready (clock 23)":"Newb terrain ready (clock 24)");
    }
    char msg[100];
    sprintf_s(msg,"Automatic terrain layout %d (%s): %s",layout,alpha?"cutout":"opaque",
              replay.ready?"ready":"incompatible, original draw retained");
    logmsg(msg);
    return replay.ready;
}
#include "scene_pass.inc"
static bool compileNative(const Settings& cfg,Bytecode& b){
    const auto source = cfg.constants() + nativeLightCode;
    auto compile = [&](const char *entry, const char *profile, int layout, Ref<ID3DBlob> &out) {
        char side[16];
        sprintf_s(side, "%u", cfg.resolution);
        // Slots 4 and 5 use the packed vertex layouts without alpha testing.
        const char* layouts[]={"0","1","2","3","2","3"};
        D3D_SHADER_MACRO defs[] = {{"CUTOUT", "1"}, {"LAYOUT", layouts[layout]}, {"MAP_SIZE", side}, {nullptr, nullptr}};
        Ref<ID3DBlob> err;
        HRESULT hr = D3DCompile(source.data(), source.size(), nullptr, layout>0 && layout<4 ? defs : defs + 1,
                                nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &err);
        if (FAILED(hr) && err)
            logmsg((char *)err->GetBufferPointer());
        return SUCCEEDED(hr);
    };
    for(int i=0;i<6;++i){
        if(!compile("recordSurface","ps_5_0",i,b.record[i]) ||
           !compile("receive","ps_5_0",i,b.receive[i]) ||
           (i<4 && !compile("caster","gs_5_0",i,b.cast[i])))return false;
    }
    return compile("markSection","vs_5_0",0,b.markVS) &&
           compile("markPixel","ps_5_0",0,b.markPS) &&
           compile("meshVertex","vs_5_0",0,b.meshVS) &&
           compile("replayMesh","gs_5_0",0,b.meshGS) &&
           compile("instanceOrigin","vs_5_0",0,b.originV) &&
           compile("firstOrigin","gs_5_0",0,b.originG) &&
           compile("track","cs_5_0",0,b.tracker) &&
           compile("track","cs_5_0",2,b.packedTracker) &&
           compile("retainBlocker","cs_5_0",0,b.retain) &&
           compile("shadeSurface","ps_5_0",0,b.shade) &&
           compile("cut","ps_5_0",0,b.cut) &&
           compile("celestial","gs_5_0",0,b.sky) &&
           compile("projectedCelestial","gs_5_0",0,b.disc);
}
bool initNative(){
    Bytecode b;
    if(!compileNative(config,b))return false;
    compileScene(config,b);
    return installNative(b);
}
bool installNative(Bytecode& b){
    attempted=true;
    mesh.ready=partial && clean && mesh.init(d.Get(),b);
    logmsg(mesh.ready?"Terrain mesh cache ready":"Terrain mesh cache unavailable");
    D3D11_QUERY_DESC probe{D3D11_QUERY_OCCLUSION,0};
    d->CreateQuery(&probe,&shaded);
    auto& packedTracker=b.packedTracker;
    if(!initOrigin(b.originV.Get(),b.originG.Get()) || !initTracking(b.tracker.Get()) ||
       FAILED(d->CreateComputeShader(packedTracker->GetBufferPointer(),packedTracker->GetBufferSize(),nullptr,&packedTrackCS)))return false;
    for(int i=0;i<6;++i){
        auto& record=b.record[i];auto& ps=b.receive[i];
        if(FAILED(d->CreatePixelShader(record->GetBufferPointer(),record->GetBufferSize(),nullptr,&recordPS[i])) ||
           FAILED(d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&receivePS[i])))return false;
        if(i<4){
            if(mesh.ready && i!=1){
                if(!MeshCache::streamShader(d.Get(),b.cast[i].Get(),castGS[i]))return false;
            }else if(FAILED(d->CreateGeometryShader(b.cast[i]->GetBufferPointer(),b.cast[i]->GetBufferSize(),nullptr,&castGS[i])))return false;
        }
        if (i>=2) continue;
        if (!maps[i].init(d.Get(), nativeSide)) return false;
        // Each map is cleared on its first terrain submission.
        D3D11_BUFFER_DESC bd{16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
        if (FAILED(d->CreateBuffer(&bd, nullptr, &lightCB[i])))
            return false;
    }

    auto& shade=b.shade;auto& ps=b.cut;auto& gs=b.sky;
    if(!initBlockers(b.retain.Get()))
        logmsg("Nearby blocker cache unavailable");
    if(FAILED(d->CreatePixelShader(shade->GetBufferPointer(),shade->GetBufferSize(),nullptr,&shadePS)) ||
       FAILED(d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&cutPS)))return false;
    D3D11_SO_DECLARATION_ENTRY so{0, "TEXCOORD", 0, 0, 4, 0};
    UINT stride = 16;
    if (FAILED(d->CreateGeometryShaderWithStreamOutput(gs->GetBufferPointer(), gs->GetBufferSize(), &so, 1,
                                                       &stride, 1, D3D11_SO_NO_RASTERIZED_STREAM, nullptr,
                                                       &sunGS)))
        return false;
    if(FAILED(d->CreateGeometryShaderWithStreamOutput(b.disc->GetBufferPointer(),b.disc->GetBufferSize(),
               &so,1,&stride,1,D3D11_SO_NO_RASTERIZED_STREAM,nullptr,&discGS)))return false;
    D3D11_BUFFER_DESC bd{16, D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT};
    D3D11_BUFFER_DESC clockDesc{16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
    float absent[4]={-1,0,0,0};
    D3D11_SUBRESOURCE_DATA initialClock{absent};
    if (FAILED(d->CreateBuffer(&clockDesc,&initialClock,&noClock)) ||
        FAILED(d->CreateBuffer(&clockDesc,&initialClock,&clockCB))) return false;
    absent[0]=-2; // Project the pending disc with the preceding frame's camera.
    if(FAILED(d->CreateBuffer(&clockDesc,&initialClock,&previousCamera)))return false;
    auto fixed = shadow::computeSun(config.sun);
    float fallback[] = {fixed.dir[0], fixed.dir[1], fixed.dir[2], 1};
    D3D11_SUBRESOURCE_DATA init{fallback};
    if (FAILED(d->CreateBuffer(&bd, &init, &sunStream)) ||
        FAILED(d->CreateBuffer(&clockDesc, &init, &fixedLight)))
        return false;
    D3D11_DEPTH_STENCIL_DESC z{};
    z.DepthEnable = TRUE;
    z.DepthFunc = D3D11_COMPARISON_EQUAL;
    if (FAILED(d->CreateDepthStencilState(&z, &equalDepth)))
        return false;
    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0] = {TRUE,
                             D3D11_BLEND_ZERO,
                             D3D11_BLEND_SRC_COLOR,
                             D3D11_BLEND_OP_ADD,
                             D3D11_BLEND_ZERO,
                             D3D11_BLEND_ONE,
                             D3D11_BLEND_OP_ADD,
                             7};
    if (FAILED(d->CreateBlendState(&blend, &dim)))
        return false;
    sceneReady=initScene(b);
    logmsg(sceneReady?"Scene depth pipeline ready":"Scene depth unavailable, using terrain fallback");
    shadowOK = nativeReady = true;
    logmsg("Terrain shadow mapping ready");
    return true;
}
// Sky, visibility queries and entities can separate opaque terrain from
// cutouts. Hold both until the scene is needed. The depth test at resolve
// rejects foreground draws that replaced the terrain in the meantime.
void beforeOtherDraw(ShaderInfo shader) {
    if (!surfaceTarget)
        return;
    if (shader.role != SunPS) {
        Ref<RenderTarget> target;
        Ref<DepthView> ds;
        c->OMGetRenderTargets(1, &target, &ds);
        if(target==surfaceTarget && ds==surfaceDepth){
            Ref<ID3D11DepthStencilState> state;
            c->OMGetDepthStencilState(&state,nullptr);
            D3D11_DEPTH_STENCIL_DESC z{};
            if(state)state->GetDesc(&z);
            if(state && !z.DepthEnable){finishTerrain();return;}
        }
        // Queries and independent offscreen passes don't consume the scene.
        // Finish before an overlay on this target or a post-process reading it.
        if (target == surfaceTarget && ds != surfaceDepth) {
            finishTerrain();
            return;
        }
        if (target && target != surfaceTarget) {
            Ref<ID3D11Resource> sceneColor;
            surfaceTarget->GetResource(&sceneColor);
            ShaderView *inputs[16]{};
            c->PSGetShaderResources(0, 16, inputs);
            bool readsScene = false;
            for (auto input : inputs)
                if (input) {
                    Ref<ID3D11Resource> resource;
                    input->GetResource(&resource);
                    if (resource == sceneColor)
                        readsScene = true;
                    input->Release();
                }
            if (readsScene) {
                finishTerrain();
                return;
            }
        }
    }
    ++interleavedDraws;
    intervening = true;
}
void finishTerrain() {
    if(scenePending){resolveScene();return;}
    if (!surfaceTarget)
        return;
    Ref<RenderTarget> target = std::move(surfaceTarget);
    Ref<DepthView> ds = std::move(surfaceDepth);
    intervening = false;
    if (!resolvedGroups)
        firstResolveCount = diag.f.solid;
    Ref<ID3DDeviceContextState> prior;
    c->SwapDeviceContextState(clean.Get(), &prior);
    auto history=retainBlockers(true);
    D3D11_VIEWPORT vp{0, 0, float(surfaces.w), float(surfaces.h), 0, 1};
    c->RSSetViewports(1, &vp);
    c->RSSetState(raster.Get());
    c->OMSetRenderTargets(1, target.GetAddressOf(), ds.Get());
    c->OMSetDepthStencilState(equalDepth.Get(), 0);
    c->OMSetBlendState(dim.Get(), nullptr, ~0u);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(tri.Get(), nullptr, 0);
    c->PSSetShader(shadePS.Get(), nullptr, 0);
    c->PSSetConstantBuffers(9, 1, frameCB[write].GetAddressOf());
    ShaderView *views[] = {maps[write].solid.srv.Get(),history,history?tileBounds[write].Get():nullptr,
                           surfaces.srv.Get(), receiverDepth.srv.Get()};
    c->PSSetShaderResources(9, 5, views);
    c->Draw(3, 0);
    c->ClearState();
    c->SwapDeviceContextState(prior.Get(), nullptr);
    ++resolvedGroups;
    ++resolves;
}
bool beginTerrain(RenderTarget *target, DepthView *ds) {
    if (!currentSolids || !tri || !clean)
        return false;
    if (surfaceTarget) {
        if (intervening) {
            ++mergedBreaks;
            intervening = false;
        }
        return true;
    }
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    target->GetDesc(&view);
    if (view.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D || view.Texture2D.MipSlice)
        return false;
    Ref<ID3D11Resource> res;
    target->GetResource(&res);
    Ref<Texture2D> tex;
    if (FAILED(res.As(&tex)))
        return false;
    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);
    if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1)
        return false;
    if (!surfaces.make(d.Get(), desc.Width, desc.Height, DXGI_FORMAT_R32G32B32A32_UINT,
                       DXGI_FORMAT_R32G32B32A32_UINT, {}, true))
        return false;
    if (!receiverDepth.make(d.Get(), desc.Width, desc.Height, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT,
                            {}, true))
        return false;
    float clear[4]{};
    c->ClearRenderTargetView(surfaces.rt.Get(), clear);
    surfaceTarget = target;
    surfaceDepth = ds;
    return true;
}
template <typename F> void nativeDraw(int role, F draw, bool batched = false, int layout = -1, bool custom = false, int newb=0,const ShaderInfo* vi=nullptr,PixelShader* boundPS=nullptr,UINT vertexCount=0) {
    Ref<ID3D11BlendState> blend;
    D3D11_BLEND_DESC blendDesc{};
    float factors[4];
    UINT mask=~0u;
    if(role==SolidPS || role==CutoutPS){
        c->OMGetBlendState(&blend,factors,&mask);
        if(blend)blend->GetDesc(&blendDesc);
    }
    if(surfaceTarget && blendDesc.RenderTarget[0].BlendEnable){
            Ref<RenderTarget> target;
            c->OMGetRenderTargets(1,&target,nullptr);
            if(target==surfaceTarget)finishTerrain();
            draw();
            return;
    }
    draw();
    if (!attempted && !async && !initNative())
        logmsg("Shadow setup failed; original terrain retained");
    if (!nativeReady)
        return;
    if (role==ClockPS) { captureClock(); return; }
    Ref<ID3D11GeometryShader> gs;
    c->GSGetShader(&gs, nullptr, nullptr);
    D3D11_PRIMITIVE_TOPOLOGY top;
    c->IAGetPrimitiveTopology(&top);
    if (gs || (top != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST && top != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP))
        return;
    Ref<PixelShader> fetchedPS;
    if(!boundPS){
        c->PSGetShader(&fetchedPS,nullptr,0);
        boundPS=fetchedPS.Get();
    }
    if (role == SunPS) {
        if (skySeen || !config.sun.dayCycle)
            return;
        Buffer *streams[4]{};
        c->SOGetTargets(4, streams);
        bool used = false;
        for (auto s : streams)
            if (s) {
                s->Release();
                used = true;
            }
        if (used)
            return;
        UINT off = 0;
        projectedSky=layout==projectedDisc;
        pendingDisc=projectedSky && active;
        c->GSSetShader(projectedSky?discGS.Get():sunGS.Get(), nullptr, 0);
        c->PSSetShader(nullptr, nullptr, 0);
        c->SOSetTargets(1, sunStream.GetAddressOf(), &off);
        draw();
        c->SOSetTargets(0, nullptr, nullptr);
        c->GSSetShader(nullptr, nullptr, 0);
        c->PSSetShader(boundPS, nullptr, 0);
        skySeen = true;
        if (++sunCount == 1)
            logmsg(projectedSky?(pendingDisc?"NXS projected SunMoon captured after terrain":
                                            "NXS projected SunMoon captured before terrain"):
                                "SunMoon geometry captured for shadow direction");
        return;
    }
    Ref<ID3D11DepthStencilState> zs;
    UINT stencil;
    c->OMGetDepthStencilState(&zs, &stencil);

    if(custom || vi){
        D3D11_DEPTH_STENCIL_DESC z{};

        if(zs)zs->GetDesc(&z);

        // Opaque sections can be colored against a completed depth prepass.
        // A read-only EQUAL pass still owns those pixels.
        if((zs && (!z.DepthEnable || (!z.DepthWriteMask && z.DepthFunc!=D3D11_COMPARISON_EQUAL))) ||
           blendDesc.RenderTarget[0].BlendEnable){
            if(scenePending && blendDesc.RenderTarget[0].BlendEnable)finishTerrain();
            return;
        }
    }
    if(sceneDone)return;
    LightPass lightPass(c.Get(),predicatedCasters);
    if(!active && vi && vi->terrainClock)captureClock(vi->terrainClock,true);
    auto depthReplay=[&]{
        return vi && sceneDraw(*vi,role==CutoutPS,draw,boundPS,zs.Get(),stencil,blend.Get(),factors,mask,lightPass);
    };
    // Both paths own the same map. Never switch projection or shade twice
    // after a depth pass has started. Unpaired cameras have no replay ABI.
    if(vi && vi->layout<0){
        sawUnmatched=true;
        depthReplay();
        return;
    }
    if(vi)sawMatched=true;
    if(scenePending || (mixedLayouts && !active)){
        if(depthReplay() || scenePending)return;
    }
    int cutout = role == CutoutPS;
    if(layout<0)layout=cutout;
    Replay* adapted=nullptr;
    if(layout>=terrain::firstAuto){
        if(layout>=terrain::firstAuto+terrain::maxAuto)return;
        adapted=&replayFor(layout,cutout!=0,newb);
        if(!requestReplay(*adapted,layout,cutout!=0,newb)){
            if(adapted->job.phase!=Progress::failed)return;
            if(vi)sawUnmatched=true;
            depthReplay();
            return;
        }
    }
    Ref<DepthView> ds;
    RenderTarget *targets[8]{};
    c->OMGetRenderTargets(8, targets, &ds);
    if (surfaceTarget && (surfaceTarget.Get() != targets[0] || surfaceDepth != ds))
        finishTerrain();
    UINT nr = 8;
    while (nr && !targets[nr - 1])
        --nr;
    if (!targets[0] || !ds) {
        for (auto s : targets)
            if (s)
                s->Release();
        ++diag.f.noTarget;
        return;
    }
    const int receiver = layout>=2 && !cutout ? layout+2 : layout;
    if (batched)
        ++diag.f.inst;
    if (!active) {
        maps[write].clear(c.Get());
        prepareLight();
        diag.f.firstBatch = batched;
        // Stream-out puts the instance origin in register 11 even for combined cameras.
        bool combined=vi && vi->cameraMode?vi->cameraMode==1:(adapted?adapted->packed:layout>=2);
        trackMotion(batched,draw,!batched && combined,newb);
        if(newb && config.sun.dayCycle)clockAge=0;
        active = hasSolid = captured = true;
    }
    {
        ++solidDraws;
        ++diag.f.solid;
        ++diag.f.visible;
        ++draws;
        alphaCount += cutout;
    }
    Ref<ID3D11RasterizerState> rs;
    c->RSGetState(&rs);
    D3D11_VIEWPORT views[16];
    UINT count = 16;
    c->RSGetViewports(&count, views);
    Ref<Buffer> prevGS;
    UINT start = 0, len = 0;
    c->GSGetConstantBuffers1(9, 1, &prevGS, &start, &len);
    // The native section model may occupy a slice of a larger constant
    // buffer. Preserve its exact range, and never read fog as a batch model.
    Ref<Buffer> model, savedGSModel;
    UINT modelStart = 0, modelLen = 0, gsStart = 0, gsLen = 0;
    {
        if (!batched)
            c->VSGetConstantBuffers1(0, 1, &model, &modelStart, &modelLen);
#ifdef CB_VERBOSE
        if (model && modelLen >= 12)
            sampleSection(model.Get(), modelStart);
#endif
        c->GSGetConstantBuffers1(11, 1, &savedGSModel, &gsStart, &gsLen);
        if (model && modelLen >= 12)
            c->GSSetConstantBuffers1(11, 1, model.GetAddressOf(), &modelStart, &modelLen);
        else
            c->GSSetConstantBuffers(11, 1, emptyOrigin.GetAddressOf());
    }
        c->OMSetRenderTargets(0, nullptr, maps[write].solid.ds.Get());
    c->OMSetBlendState(nullptr, nullptr, ~0u);
    c->OMSetDepthStencilState(depth.Get(), 0);
    D3D11_VIEWPORT vp{0, 0, float(nativeSide), float(nativeSide), 0, 1};
    c->RSSetViewports(1, &vp);
    c->RSSetState(raster.Get());
    c->GSSetConstantBuffers(9, 1, frameCB[write].GetAddressOf());
    c->GSSetShader(adapted?adapted->cast.Get():castGS[layout].Get(), nullptr, 0);
    c->PSSetShader((cutout ? cutPS.Get() : nullptr), nullptr, 0);
    bool streaming=captureMesh(model.Get(),modelStart,modelLen,adapted?adapted->packed:layout>=2,
        cutout || top!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST ? 0 : vertexCount);
    draw();
    if(streaming)c->SOSetTargets(0,nullptr,nullptr);
    ++replays;
    c->GSSetShader(nullptr, nullptr, 0);
    if (prevGS)
        c->GSSetConstantBuffers1(9, 1, prevGS.GetAddressOf(), &start, &len);
    else
        c->GSSetConstantBuffers(9, 1, prevGS.GetAddressOf());
    c->OMSetRenderTargets(nr, targets, ds.Get());
    c->RSSetViewports(count, views);
    c->RSSetState(rs.Get());
    bool record = beginTerrain(targets[0], ds.Get());
    lightPass.restore();
    if (record || validHistory) {
        if(newb)c->GSSetShader(adapted->surface.Get(),nullptr,0);
        Ref<Buffer> oldCB;
        UINT first = 0, length = 0;
        c->PSGetConstantBuffers1(9, 1, &oldCB, &first, &length);
        c->PSSetConstantBuffers(9, 1, frameCB[write].GetAddressOf());
        Ref<Buffer> savedPSModel;
        UINT psStart = 0, psLen = 0;
        c->PSGetConstantBuffers1(11, 1, &savedPSModel, &psStart, &psLen);
        if (model && modelLen >= 12)
            c->PSSetConstantBuffers1(11, 1, model.GetAddressOf(), &modelStart, &modelLen);
        else
            c->PSSetConstantBuffers(11, 1, emptyOrigin.GetAddressOf());
        c->OMSetDepthStencilState(equalDepth.Get(), 0);
        if (record) {
            RenderTarget *fields[] = {surfaces.rt.Get(), receiverDepth.rt.Get()};
            c->OMSetRenderTargets(2, fields, ds.Get());
            c->OMSetBlendState(nullptr, nullptr, mask);
            c->PSSetShader(adapted?adapted->record.Get():recordPS[receiver].Get(), nullptr, 0);
            draw();
            ++nativeReceivers;
            c->OMSetRenderTargets(nr, targets, ds.Get());
        } else {
            ShaderView *oldViews[3]{};
            c->PSGetShaderResources(9, 3, oldViews);
            c->OMSetBlendState(dim.Get(), nullptr, mask);
            auto &prev = maps[1 - write];
            ShaderView *previousViews[] = {prev.solid.srv.Get(),
                retainedLastFrame?blockers[1-write].Get():nullptr,retainedLastFrame?tileBounds[1-write].Get():nullptr};
            c->PSSetShaderResources(9, 3, previousViews);
            c->PSSetShader(adapted?adapted->receive.Get():receivePS[receiver].Get(), nullptr, 0);
            // Count only this replay, never include the original game draws.
            if (shaded && !pending && !measuring && frames >= nextProbe) {
                c->Begin(shaded.Get());
                measuring = true;
            }
            draw();
            if (measuring) endProbe();
            ++nativeReceivers;
            c->PSSetShaderResources(9, 3, oldViews);
            for (auto v : oldViews)
                if (v)
                    v->Release();
        }
        if(newb)c->GSSetShader(nullptr,nullptr,0);
        if (oldCB)
            c->PSSetConstantBuffers1(9, 1, oldCB.GetAddressOf(), &first, &length);
        else
            c->PSSetConstantBuffers(9, 1, oldCB.GetAddressOf());
        if (savedPSModel)
            c->PSSetConstantBuffers1(11, 1, savedPSModel.GetAddressOf(), &psStart, &psLen);
        else
            c->PSSetConstantBuffers(11, 1, savedPSModel.GetAddressOf());
    }
    if (savedGSModel)
        c->GSSetConstantBuffers1(11, 1, savedGSModel.GetAddressOf(), &gsStart, &gsLen);
    else
        c->GSSetConstantBuffers(11, 1, savedGSModel.GetAddressOf());
    for (auto s : targets)
        if (s)
            s->Release();
    c->PSSetShader(boundPS, nullptr, 0);
    c->OMSetDepthStencilState(zs.Get(), stencil);
    c->OMSetBlendState(blend.Get(), factors, mask);
}
