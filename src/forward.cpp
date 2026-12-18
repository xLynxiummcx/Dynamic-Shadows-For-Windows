#define D3D11_NO_HELPERS
#define CINTERFACE
#include <d3d11_3.h>
// Use SDK prototypes to pass every unmodified call through the driver's current dispatch entry.
static void **source;
template <int I, class T> struct Proxy;
template <int I, class R, class... A> struct Proxy<I, R(STDMETHODCALLTYPE *)(A...)> {
    static R STDMETHODCALLTYPE call(A... args) {
        return reinterpret_cast<R(STDMETHODCALLTYPE *)(A...)>(source[I])(args...);
    }
};
void forwardContext(void **dest, void **original) {
    source = original;
    static_assert(sizeof(ID3D11DeviceContext4Vtbl) == 149 * sizeof(void *));
#define ENTRY(i, n)                                                                                          \
    static_assert(offsetof(ID3D11DeviceContext4Vtbl, n) == i * sizeof(void *));                              \
    dest[i] = (void *)&Proxy<i, decltype(ID3D11DeviceContext4Vtbl::n)>::call;
#include "entries.inc"
}
