#pragma once
#define NOMINMAX
#include <windows.h>
#include <d3d11_3.h>
#include <d3d12.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>
#include <string>
#include <string_view>
using Microsoft::WRL::ComPtr;
using Context = ID3D11DeviceContext;
using Device = ID3D11Device;
using Texture2D = ID3D11Texture2D;
using ShaderView = ID3D11ShaderResourceView;
using RenderTarget = ID3D11RenderTargetView;
using DepthView = ID3D11DepthStencilView;
using Buffer = ID3D11Buffer;
using VertexShader = ID3D11VertexShader;
using PixelShader = ID3D11PixelShader;
template <class A> using Ref = ComPtr<A>;
static void logmsg(const char *message) {
#ifndef DS_TEST
    static std::mutex logLock;
    std::lock_guard guard(logLock);
    wchar_t folder[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA",folder,MAX_PATH);
    if (n && n < MAX_PATH) {
        static bool first = true;
        FILE *file = nullptr;
        std::wstring path = std::wstring(folder) + L"\\DynamicShadows.log";
        if (!_wfopen_s(&file,path.c_str(),first ? L"w" : L"a")) {
            first = false;
            fprintf(file,"[%lu] %s\n",GetCurrentProcessId(),message);
            fclose(file);
        }
    }
#endif
    OutputDebugStringA("[DynamicShadows] ");
    OutputDebugStringA(message);
#ifdef DS_TEST
    fprintf(stderr,"%s\n",message);
#endif
    OutputDebugStringA("\n");
}
// Pair each pixel shader with its corresponding vertex layout.
enum ShaderRole { SolidPS = 4, SolidVS, CutoutPS, CutoutVS, SunPS, SunVS, ClockPS, ClockVS };
constexpr int projectedDisc=-2;
struct ShaderInfo {
    int mask = 0, role = 0;
    int layout = (role==CutoutPS || role==CutoutVS) ? 1 : 0;
    bool custom = false;
    bool alphaTest = role==CutoutPS;
    int newbClock = 0;
    // 1 = combined view-projection, 2 = separate projection and view.
    UINT cameraMode = 0, jitter = 0;
    UINT terrainClock = 0, profileId = 0, packStage = 0;
    UINT linkage = 0;
};
#include "terrain.hpp"
struct ShaderRecord {
    unsigned char id[16];
    ShaderInfo info;
};
#include "settings.hpp"
static const ShaderRecord shaders[] = {
#include "bedrock_1_26_71_1.inc"
};
static const GUID tag = {0x76d2d811, 0xa505, 0x471b, {0xaf, 0x72, 0x61, 0x37, 0x02, 0x76, 0x63, 0xc8}};
static std::atomic_uint hits, draws, replays, resolves;
static ShaderInfo info(ID3D11DeviceChild *x) {
    ShaderInfo a;
    UINT n = sizeof a;
    if (x)
        x->GetPrivateData(tag, &n, &a);
    return a;
}
struct TextureTarget {
    Ref<Texture2D> tex;
    Ref<ShaderView> srv;
    Ref<RenderTarget> rt;
    Ref<DepthView> ds;
    UINT w = 0, h = 0, samples = 0, quality = 0;
    DXGI_FORMAT format{};
    bool make(Device *d, UINT W, UINT H, DXGI_FORMAT fmt, DXGI_FORMAT read,
              DXGI_FORMAT depth = DXGI_FORMAT_UNKNOWN, bool target = false, UINT count = 1, UINT q = 0) {
        if (w == W && h == H && format == fmt && samples == count && quality == q)
            return true;
        *this = {};
        D3D11_TEXTURE2D_DESC desc{W, H, 1, 1, fmt, {count, q}, D3D11_USAGE_DEFAULT};
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (depth ? D3D11_BIND_DEPTH_STENCIL : 0) |
                         (target ? D3D11_BIND_RENDER_TARGET : 0);
        if (FAILED(d->CreateTexture2D(&desc, nullptr, &tex)))
            return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{read, count > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS
                                                           : D3D11_SRV_DIMENSION_TEXTURE2D};
        if(count==1)sd.Texture2D.MipLevels = 1;
        if (FAILED(d->CreateShaderResourceView(tex.Get(), &sd, &srv)))
            return false;
        if (depth) {
            D3D11_DEPTH_STENCIL_VIEW_DESC dd{depth, count>1?D3D11_DSV_DIMENSION_TEXTURE2DMS:D3D11_DSV_DIMENSION_TEXTURE2D};
            if (FAILED(d->CreateDepthStencilView(tex.Get(), &dd, &ds)))
                return false;
        }
        if (target && FAILED(d->CreateRenderTargetView(tex.Get(), nullptr, &rt)))
            return false;
        format = fmt;
        w = W;
        h = H;
        samples = count;
        quality = q;
        return true;
    }
};
struct Atlas {
    TextureTarget solid;
    bool init(Device *d, UINT side) {
        return solid.make(d, side, side, DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_R24_UNORM_X8_TYPELESS,
                          DXGI_FORMAT_D24_UNORM_S8_UINT);
    }
    void clear(Context *c) {
        c->ClearDepthStencilView(solid.ds.Get(), 1, 1, 0);
    }
};
#include <cmath>
#include <cstdarg>
struct Diagnostics {
    struct Counts {
        UINT solid = 0, noTarget = 0, inst = 0, visible = 0,
             firstBatch = 0;
    } f;
    UINT frame = 1;
    void line(const char *format, ...) {
#ifdef CB_VERBOSE
        char message[512];
        va_list args;
        va_start(args, format);
        vsnprintf(message, sizeof message, format, args);
        va_end(args);
        logmsg(message);
#else
        (void)format;
#endif
    }
};
#include "native_light.inc"
#include "scene_light.inc"
#include "compiler.hpp"
struct Renderer {
    const Settings config=::settings;
    bool async=false;
    CompileJob startup;
    const BufferAPI* buffers=nullptr;
    void* bufferState=nullptr;
    ~Renderer(){if(bufferState)buffers->destroy(bufferState);}
    std::deque<Upload> uploads;
    DWORD lastCompiler=0,lastInstaller=0;
    template<class Compile,class Install>
    bool compileOnce(CompileJob& job,Compile compile,Install install){
        auto phase=job.phase.load();
        if(phase!=Progress::cold)return phase==Progress::ready;
        job.phase=Progress::pending;
        if(!async){
            Bytecode code;
            bool ok=compile(code) && install(code);
            job.phase=ok?Progress::ready:Progress::failed;
            return ok;
        }
        auto code=std::make_shared<Bytecode>();
        uploads.push_back({&job,code,install});
        if(!compiler().submit([code,compile]{
            code->compilerThread=GetCurrentThreadId();
            bool ok=false;
            try{ok=compile(*code);}catch(...){logmsg("Shader compilation failed");}
            code->result.store(ok?Progress::ready:Progress::failed,std::memory_order_release);
        })){
            uploads.pop_back();
            job.phase=Progress::failed;
        }
        return false;
    }
    // Called only at the owning swap chain's frame boundary. Never wait for
    // compilation, and install at most one batch per frame.
    void installNext(){
        if(uploads.empty())return;
        auto& next=uploads.front();
        auto result=next.code->result.load(std::memory_order_acquire);
        if(result==Progress::pending)return;
        lastCompiler=next.code->compilerThread;
        lastInstaller=GetCurrentThreadId();
        bool ok=false;
        try{ok=result==Progress::ready && next.install(*next.code);}
        catch(...){logmsg("GPU resource creation failed");}
        next.job->phase=ok?Progress::ready:Progress::failed;
        if(next.job==&startup){
            char line[140];
            sprintf_s(line,"Renderer %s: HLSL worker=%lu render thread=%lu buffers=%d",
                      ok?"ready":"failed",lastCompiler,lastInstaller,bufferState!=nullptr);
            logmsg(line);
        }
        uploads.pop_front();
    }
    static Compiler& compiler(){
        static auto queue=new Compiler;
        return *queue;
    }
    void startAsync(Context* ctx,const BufferAPI* api){
        async=true;
        buffers=api;
        ctx->GetDevice(&d);
        if(FAILED(ctx->QueryInterface(IID_PPV_ARGS(&c)))){
            logmsg("ID3D11DeviceContext1 unavailable");
            startup.phase=Progress::failed;
            return;
        }
        compileOnce(startup,[cfg=config,api](Bytecode& b){
            if(api && !api->compile(b.companion))return false;
            if(!compileTriangle(b.triangle) || !compileNative(cfg,b))return false;
            compileScene(cfg,b);
            return true;
        },[this](Bytecode& b){
            if(buffers){
                bufferState=buffers->prepare(d.Get(),c.Get(),b.companion);
                if(!bufferState)return false;
            }
            return initDevice(b.triangle.Get()) && installNative(b);
        });
    }
    Diagnostics diag;
    Ref<Device> d;
    Ref<ID3D11DeviceContext1> c;
    Ref<ID3DDeviceContextState> clean;
    Ref<VertexShader> tri;


    Ref<ID3D11DepthStencilState> depth;
    Ref<ID3D11RasterizerState> raster;
    bool captured = false, validHistory = false, hasSolid = false;
    UINT idle = 0;
    Atlas maps[2];
    int write = 0;
    bool active = false, shadowOK = false, partial = false;
    bool init(Context *ctx) {
        ctx->GetDevice(&d);
        if (FAILED(ctx->QueryInterface(IID_PPV_ARGS(&c))))
            return false;
        Ref<ID3DBlob> vs;
        return compileTriangle(vs) && initDevice(vs.Get());
    }
    static bool compileTriangle(Ref<ID3DBlob>& out){
        const char *src = R"(
   float4 vs(uint id:SV_VertexID):SV_Position{return float4(id==2?3:-1,id==1?3:-1,0,1);}
  )";

        return SUCCEEDED(D3DCompile(src, strlen(src), nullptr, nullptr, nullptr, "vs",
                                     "vs_5_0", 0, 0, &out, nullptr));

    }
    bool initDevice(ID3DBlob* b){
        Ref<ID3D11Device1> dev;
        if (FAILED(d.As(&dev)))
            return false;
        D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
        d->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof options);
        partial = options.ConstantBufferPartialUpdate;
        D3D11_DEPTH_STENCIL_DESC z{};
        z.DepthEnable = TRUE;
        z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        z.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        D3D11_RASTERIZER_DESC r{};
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;
        r.DepthClipEnable = TRUE;
        r.SlopeScaledDepthBias = 0.f;
        if (FAILED(d->CreateDepthStencilState(&z, &depth)) || FAILED(d->CreateRasterizerState(&r, &raster)))
            return false;
        auto level = d->GetFeatureLevel();
        UINT flags = (d->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
                         ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED
                         : 0;
        if (FAILED(dev->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION, __uuidof(Device),
                                                 nullptr, &clean)))
            logmsg("Using previous-frame shadow map fallback");
        return b && SUCCEEDED(d->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &tri));
    }
    UINT frames = 0, solidDraws = 0;
    UINT terrainAge = 3, skyAge = 3;
#include "native_map.inc"
    void present() {

        if (nativeReady) {
            endProbe();
            finishTerrain();
            if(active && hasSolid && !retained && retainCS && clean){
                Ref<ID3DDeviceContextState> prior;
                c->SwapDeviceContextState(clean.Get(),&prior);
                retainBlockers();
                c->ClearState();
                c->SwapDeviceContextState(prior.Get(),nullptr);
            }
            if(active)mixedLayouts=sawMatched && sawUnmatched;
            sawMatched=sawUnmatched=false;
            sceneDone=false;
            if (active && (frames < 3 || frames % 30 == 29 || resolvedGroups > 1))
                diag.line(
                    "lighting frame=%u currentGroups=%u solid=%u firstResolve=%u intervening=%u merged=%u",
                    diag.frame, resolvedGroups, diag.f.solid, firstResolveCount, interleavedDraws,
                    mergedBreaks);
            resolvedGroups = interleavedDraws = mergedBreaks = firstResolveCount = 0;
#ifdef CB_VERBOSE
            reportSun();
#endif
            if (active && (frames == 0 || frames == 59 || frames == 299 || frames == 1199)) {
                char msg[160];
                sprintf_s(msg, "Native shadow counts caster=%u cutout=%u receiver=%u SunMoon=%u predicated=%u", solidDraws,
                          alphaCount, nativeReceivers, sunCount,predicatedCasters);
                logmsg(msg);
                sprintf_s(msg,"Terrain mesh cache draws=%u sections=%u reservedVertices=%u replayPasses=%u fallback=%u",
                    mesh.submissions,mesh.sections,mesh.reserved,mesh.passes,UINT(!mesh.finished));
                logmsg(msg);
            }
            terrainAge = active ? 0 : std::min(3u, terrainAge + 1);
            skyAge = skySeen ? 0 : std::min(3u, skyAge + 1);
            skySeen = false;
            if (clockAge < 3) ++clockAge;
            if (clockSampleAge < 3) ++clockSampleAge;
            // A secondary Present can occur between terrain frames. Keep
            // the last complete map until the idle timeout below.
        }
        if (active)
            ++frames;
        ++diag.frame;
        diag.f = {};
        if (shadowOK) {
            if (active && hasSolid) {
                retainedLastFrame=retained;
                write ^= 1;
                validHistory = captured;
                idle = 0;
            } else if (++idle == 3) {
                mixedLayouts=false;
                maps[1 - write].clear(c.Get());
                validHistory = false;
            }
        }
        if(active)mesh.advance(hasSolid && validHistory);
        else if(!validHistory)mesh.advance(false);
        retained=false;
        captured = false;
        hasSolid = false;
        active = false;
    }

};
