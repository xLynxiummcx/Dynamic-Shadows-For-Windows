// Called inside the renderer. Geometry stays on the immediate context. The
// two buffers alternate between SO writes and IA reads, never mapping on CPU.
struct MeshCache {
    static constexpr UINT maxSections=1024;
    static constexpr UINT capacity=3*262144;
    Ref<Buffer> vertices[2],origins,camera[2];
    bool combinedCamera=false;
    Ref<ID3D11InputLayout> input;
    Ref<VertexShader> mark,load;
    Ref<PixelShader> pixel;
    Ref<ID3D11GeometryShader> replay;
    TextureTarget live;
    UINT sections=0, submissions=0, passes=0, reserved=0;
    bool ready=false,previous=false,failed=false,finished=false;
    static bool streamShader(Device* device,ID3DBlob* code,Ref<ID3D11GeometryShader>& result){
        D3D11_SO_DECLARATION_ENTRY entry{0,"TEXCOORD",1,0,4,0};
        UINT stride=16;
        return SUCCEEDED(device->CreateGeometryShaderWithStreamOutput(code->GetBufferPointer(),
            code->GetBufferSize(),&entry,1,&stride,1,0,nullptr,&result));
    }
    bool init(Device* device,Bytecode& b){
        float identity[32]{};
        for(UINT j=0;j<4;j++)identity[16+5*j]=1;
        D3D11_SUBRESOURCE_DATA initial{identity};
        D3D11_BUFFER_DESC cb{128,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
        for(auto& buffer:camera)
            if(FAILED(device->CreateBuffer(&cb,&initial,&buffer)))return false;
        D3D11_BUFFER_DESC desc{16*capacity,D3D11_USAGE_DEFAULT,
                                D3D11_BIND_STREAM_OUTPUT|D3D11_BIND_VERTEX_BUFFER};
        for(auto& buffer:vertices)
            if(FAILED(device->CreateBuffer(&desc,nullptr,&buffer)))return false;
        desc.ByteWidth=16*maxSections;
        desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        D3D11_INPUT_ELEMENT_DESC field{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0};
        return SUCCEEDED(device->CreateBuffer(&desc,nullptr,&origins)) &&
            live.make(device,32,16,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,{},true) &&
            SUCCEEDED(device->CreateInputLayout(&field,1,b.meshVS->GetBufferPointer(),b.meshVS->GetBufferSize(),&input)) &&
            SUCCEEDED(device->CreateVertexShader(b.meshVS->GetBufferPointer(),b.meshVS->GetBufferSize(),nullptr,&load)) &&
            SUCCEEDED(device->CreateVertexShader(b.markVS->GetBufferPointer(),b.markVS->GetBufferSize(),nullptr,&mark)) &&
            SUCCEEDED(device->CreatePixelShader(b.markPS->GetBufferPointer(),b.markPS->GetBufferSize(),nullptr,&pixel)) &&
            streamShader(device,b.meshGS.Get(),replay);
    }
    void advance(bool valid){
        previous=valid && finished && !failed && submissions;
        reserved=sections=submissions=0;
        failed=finished=false;
    }
} mesh;

// Copy one model translation per draw, even for cutouts. A newly submitted
// section supersedes all of its old opaque triangles regardless of draw order,
// vertex buffer reuse or a change in the number of triangles.
bool captureMesh(Buffer* model,UINT start,UINT len,bool combined,UINT vertices){
    if(!mesh.ready || mesh.failed || mesh.finished)return false;
    UINT slot=combined?7:11;
    if(!model || len<=slot || mesh.sections>=MeshCache::maxSections){
        mesh.failed=true;
        return false;
    }
    UINT base=16*(start+slot);
    D3D11_BUFFER_DESC desc{};
    model->GetDesc(&desc);
    if(base+16>desc.ByteWidth){mesh.failed=true;return false;}
    if(!mesh.sections){
        mesh.combinedCamera=combined;
        D3D11_BOX prefix{start*16,0,0,start*16+(combined?64u:128u),1,1};
        c->CopySubresourceRegion1(mesh.camera[combined].Get(),0,0,0,0,model,0,&prefix,0);
    }
    D3D11_BOX region{base,0,0,base+16,1,1};
    c->CopySubresourceRegion1(mesh.origins.Get(),0,16*mesh.sections++,0,0,model,0,&region,0);
    // Live draws always take priority. Reserve an upper bound before
    // attaching SO, even when the game issues very large indexed draws.
    if(!vertices || vertices>MeshCache::capacity-mesh.reserved)return false;
    Buffer* bound[4]{};
    c->SOGetTargets(4,bound);
    for(auto* target:bound)if(target){target->Release();mesh.failed=true;}
    if(mesh.failed)return false;
    mesh.reserved+=vertices;
    UINT offset=mesh.submissions++?UINT(-1):0;
    c->SOSetTargets(1,mesh.vertices[write].GetAddressOf(),&offset);
    return true;
}

// Run only in the isolated resolve context. Never feed reprojected geometry
// back into the depth cache as a new observation.
bool resolveMesh(bool visible){
    if(!mesh.ready || !mesh.sections || mesh.failed || !mesh.reserved)return false;
    if(mesh.finished)return true;
    mesh.finished=true;
    if(!mesh.previous || !validHistory)return true;
    UINT stride=16,offset=0;
    float clear[4]{};
    D3D11_VIEWPORT vp{0,0,32,16,0,1};
    c->ClearRenderTargetView(mesh.live.rt.Get(),clear);
    c->OMSetRenderTargets(1,mesh.live.rt.GetAddressOf(),nullptr);
    c->RSSetViewports(1,&vp);
    c->RSSetState(raster.Get());
    c->IASetInputLayout(mesh.input.Get());
    c->IASetVertexBuffers(0,1,mesh.origins.GetAddressOf(),&stride,&offset);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    c->VSSetConstantBuffers(9,1,frameCB[write].GetAddressOf());
    c->VSSetShader(mesh.mark.Get(),nullptr,0);
    c->PSSetShader(mesh.pixel.Get(),nullptr,0);
    c->Draw(mesh.sections,0);
    c->OMSetRenderTargets(0,nullptr,maps[write].solid.ds.Get());
    c->OMSetDepthStencilState(depth.Get(),0);
    vp.Width=vp.Height=float(nativeSide);
    c->RSSetViewports(1,&vp);
    c->IASetVertexBuffers(0,1,mesh.vertices[1-write].GetAddressOf(),&stride,&offset);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(mesh.load.Get(),nullptr,0);
    c->GSSetShader(mesh.replay.Get(),nullptr,0);
    c->GSSetShaderResources(0,1,mesh.live.srv.GetAddressOf());
    if(visible)c->GSSetShaderResources(2,1,surfaces.srv.GetAddressOf());
    c->GSSetConstantBuffers(8,1,mesh.camera[mesh.combinedCamera].GetAddressOf());
    Buffer* packet[]={frameCB[write].Get(),frameCB[1-write].Get()};
    c->GSSetConstantBuffers(9,2,packet);
    c->PSSetShader(nullptr,nullptr,0);
    UINT append=mesh.submissions++?UINT(-1):0;
    c->SOSetTargets(1,mesh.vertices[write].GetAddressOf(),&append);
    c->DrawAuto();
    ++mesh.passes;
    c->ClearState();
    return true;
}
