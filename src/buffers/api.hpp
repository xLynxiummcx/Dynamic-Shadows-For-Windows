#pragma once
// Dynamic Shadows owns the immediate context. The companion accepts borrowed
// shaders and a synchronous draw callback. Neither side retains the callback.
struct BufferShaders {
    Microsoft::WRL::ComPtr<ID3DBlob> vs,depth,flip,sky;
};
struct BufferAPI {
    using Draw=void(*)(void*);
    void (*setup)();
    void (*scan)();
    void (*identify)(const void*,SIZE_T,ID3D11DeviceChild*);
    void (*finishScan)();
    bool (*compile)(BufferShaders&);
    void* (*prepare)(ID3D11Device*,ID3D11DeviceContext1*,const BufferShaders&);
    void (*destroy)(void*);
    int (*route)(ID3D11PixelShader*);
    void (*submit)(void*,ID3D11PixelShader*,ID3D11VertexShader*,ID3D11Buffer*,Draw,void*);
    void (*present)(void*);
};
using GetBuffers=const BufferAPI* (*)();
