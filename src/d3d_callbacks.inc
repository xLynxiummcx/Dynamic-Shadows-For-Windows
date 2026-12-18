#define DRAW(i, name, args, call, count)                                                                     \
    static void STDMETHODCALLTYPE name args {                                                                \
        dispatch(c, count, [&] { reinterpret_cast<decltype(&name)>(live[i]) call; });                        \
    }
DRAW(12, indexed, (Context * c, U n, U s, INT b), (c, n, s, b),n)
DRAW(13, simple, (Context * c, U n, U s), (c, n, s),n)
DRAW(21, inst, (Context * c, U n, U k, U s, U i), (c, n, k, s, i),k==1?n:0)
DRAW(20, indexInst, (Context * c, U n, U k, U s, INT b, U i), (c, n, k, s, b, i),k==1?n:0)
DRAW(40, indirect, (Context * c, Buffer *b, U o), (c, b, o),0)
DRAW(39, indexIndirect, (Context * c, Buffer *b, U o), (c, b, o),0)
#define CREATE(name, Ty)                                                                                     \
    static HRESULT(STDMETHODCALLTYPE *orig##name)(Device *, const void *, SIZE_T, ID3D11ClassLinkage *,      \
                                                  Ty **);                                                    \
    static HRESULT STDMETHODCALLTYPE name(Device *d, const void *p, SIZE_T n, ID3D11ClassLinkage *l,         \
                                          Ty **out) {                                                        \
        auto h = orig##name(d, p, n, l, out);                                                                \
        if (SUCCEEDED(h) && out)                                                                             \
            (identify)(p, n, *out);                                                                          \
        return h;                                                                                            \
    }
CREATE(makeV, VertexShader)
CREATE(makeP, PixelShader)
static HRESULT(STDMETHODCALLTYPE *origPresent)(IDXGISwapChain *, U, U);
static HRESULT(STDMETHODCALLTYPE *origPresent1)(IDXGISwapChain1 *, U, U, const DXGI_PRESENT_PARAMETERS *);
#undef CREATE
#undef DRAW
static thread_local bool presenting;
static HRESULT STDMETHODCALLTYPE present(IDXGISwapChain *s, U i, U f) {
    if (presenting)
        return origPresent(s, i, f);
    presenting = true;
    boundary(s, f);
    auto hr = origPresent(s, i, f);
    presenting = false;
    return hr;
}
static HRESULT STDMETHODCALLTYPE present1(IDXGISwapChain1 *s, U i, U f, const DXGI_PRESENT_PARAMETERS *p) {
    if (presenting)
        return origPresent1(s, i, f, p);
    presenting = true;
    boundary(s, f);
    auto hr = origPresent1(s, i, f, p);
    presenting = false;
    return hr;
}
template <class A, class F> bool hook(A *obj, int slot, F fn, F &old) {
    void **p = (*reinterpret_cast<void ***>(obj)) + slot;
    DWORD prev;
    if (!VirtualProtect(p, sizeof(void *), PAGE_READWRITE, &prev))
        return false;
    old = reinterpret_cast<F>(*p);
    InterlockedExchangePointer(p, reinterpret_cast<void *>(fn));
    VirtualProtect(p, sizeof(void *), prev, &prev);
    return true;
}
// The runtime rewrites its own dispatch entries on Map and state swaps.
// Retain its live table for forwarding each draw.
static void bindContext(ID3D11DeviceChild *shader) {
    std::lock_guard guard(lock);
    if (live)
        return;
    Ref<Device> d;
    shader->GetDevice(&d);
    Ref<Context> c;
    d->GetImmediateContext(&c);
    Ref<ID3D11DeviceContext4> latest;
    if (FAILED(c.As(&latest)) || static_cast<Context *>(latest.Get()) != c.Get()) {
        static std::once_flag once;
        std::call_once(once, [] { logmsg("Unable to attach: incompatible immediate context"); });
        return;
    }
    attachRenderer(c.Get());
    static void *table[149];
    auto ptr = reinterpret_cast<void ***>(c.Get());
    live = *ptr;
    forwardContext(table, live);
    table[12] = (void *)indexed;
    table[13] = (void *)simple;
    table[20] = (void *)indexInst;
    table[21] = (void *)inst;
    table[39] = (void *)indexIndirect;
    table[40] = (void *)indirect;
    extraCallbacks(table);
    InterlockedExchangePointer(reinterpret_cast<void **>(ptr), table);
    logmsg("Attached to matching immediate context");
}
static bool setup(Device *d, IDXGISwapChain *s) {
    Ref<IDXGISwapChain1> s1;
    s->QueryInterface(IID_PPV_ARGS(&s1));
#define H(o, i, f) hook(o, i, f, orig##f)
    return H(d, 12, makeV) && H(d, 15, makeP) && hook(s, 8, present, origPresent) &&
           (!s1 || hook(s1.Get(), 22, present1, origPresent1));
}
#undef H
static bool installCallbacks(){
    HWND hwnd = CreateWindowExW(0, L"STATIC", L"DynamicShadows", WS_POPUP, 0, 0, 32, 32, nullptr, nullptr,
                                GetModuleHandle(nullptr), nullptr);
    if (!hwnd) {
        logmsg("Could not create D3D11 initialization window");
        return false;
    }
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferDesc.Width = 32;
    sd.BufferDesc.Height = 32;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.OutputWindow = hwnd;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    Ref<Device> d;
    Ref<Context> c;
    Ref<IDXGISwapChain> s;
    auto hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                            D3D11_SDK_VERSION, &sd, &s, &d, nullptr, &c);
    bool ok = SUCCEEDED(hr) && setup(d.Get(), s.Get());
    logmsg(ok ? "D3D11 callbacks installed; waiting for Bedrock terrain"
              : "D3D11 setup failed");
    s.Reset();
    DestroyWindow(hwnd);
    return ok;
}
