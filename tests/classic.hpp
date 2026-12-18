// Run the supplied terrain vertex program on a floor and a raised square.
// A white pixel shader isolates the shadow multiplier from pack textures.
bool testClassic(Renderer& r,const void* bytes,UINT length,int id,int clockSlot){
    auto vi=terrain::classify(bytes,length);
    if(!r.sceneReady || !vi.cameraMode){
        fprintf(stderr,"Scene path unavailable for terrain VS\n");
        return false;
    }
    bool izh=vi.terrainClock!=0;
    auto d=r.d.Get();
    auto c=r.c.Get();
    Ref<VertexShader> vs;
    Ref<PixelShader> ps;
    Ref<ID3DBlob> white;
    const char code[]="float4 main():SV_Target{return 1;}";
    if(FAILED(d->CreateVertexShader(bytes,length,nullptr,&vs)) ||
       FAILED(D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&white,nullptr)) ||
       FAILED(d->CreatePixelShader(white->GetBufferPointer(),white->GetBufferSize(),nullptr,&ps)))return false;
    D3D11_INPUT_ELEMENT_DESC fields[]={
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0},
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,16},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,28},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,36},
        {"TEXCOORD",7,DXGI_FORMAT_R32G32B32A32_FLOAT,1,0,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",6,DXGI_FORMAT_R32G32B32A32_FLOAT,1,16,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",5,DXGI_FORMAT_R32G32B32A32_FLOAT,1,32,D3D11_INPUT_PER_INSTANCE_DATA,1}};
    Ref<ID3D11InputLayout> input;
    if(FAILED(d->CreateInputLayout(fields,vi.mask?7:4,bytes,length,&input)))return false;
    float vertices[12][11]{};
    for(int i=0;i<12;i++){
        auto v=vertices[i];
        // Neutral RGB centers the billboard variant on its supplied anchor.
        v[0]=v[1]=v[2]=.5f;v[3]=1;
        int k=i%6;
        float size=i>=6?.32f:4.f;
        v[4]=(k==1||k>=4)?size:-size;
        v[5]=(i>=6?-1.f:-3.f)+(izh && !vi.mask?16.f:0.f);
        v[6]=(k==2||k==3||k==5)?size:-size;
        if(vi.mask)for(int axis=4;axis<=6;axis++)v[axis]*=.5f;
        v[7]=v[8]=.15f;v[10]=15.f/65535;
    }
    Ref<Buffer> vb,cb;
    D3D11_BUFFER_DESC bd{sizeof(vertices),D3D11_USAGE_DEFAULT,D3D11_BIND_VERTEX_BUFFER};
    D3D11_SUBRESOURCE_DATA init{vertices};
    if(FAILED(d->CreateBuffer(&bd,&init,&vb)))return false;
    Ref<Buffer> instances;
    if(vi.mask){
        float rows[3][4]={{2,0,0,0},{0,2,0,0},{0,0,2,0}};
        init.pSysMem=rows;bd.ByteWidth=sizeof rows;
        if(FAILED(d->CreateBuffer(&bd,&init,&instances)))return false;
        UINT stride=sizeof rows,offset=0;
        c->IASetVertexBuffers(1,1,instances.GetAddressOf(),&stride,&offset);
    }
    float b[32][4]{};
    b[0][0]=b[2][1]=.75f;b[1][2]=b[1][3]=-1;b[3][2]=-.25f;
    if(!vi.mask)for(int j=0;j<4;j++)b[4+j][j]=1;
    // This variant adds a half-block to the anchor before applying offsets.
    Ref<ID3DBlob> listing;
    if(FAILED(D3DDisassemble(bytes,length,0,nullptr,&listing)))return false;
    std::string_view instructions(static_cast<const char*>(listing->GetBufferPointer()),listing->GetBufferSize());
    if(!vi.mask && instructions.find("l(0.500000, 0.500000, 0.500000, 0.000000)")!=instructions.npos)b[7][0]=b[7][1]=b[7][2]=-.5f;
    int fog=izh && (clockSlot==22 || clockSlot==6)?clockSlot-2:clockSlot-3;
    b[fog][0]=.6f;b[fog][1]=1;b[fog][2]=128;
    b[clockSlot-1][0]=.4f;b[clockSlot-1][1]=.6f;b[clockSlot-1][2]=.9f;
    if(izh && !vi.mask)b[7][1]-=16.f;
    bd.ByteWidth=sizeof b;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    if(FAILED(d->CreateBuffer(&bd,nullptr,&cb)))return false;
    TextureTarget color,z;
    if(!color.make(d,128,128,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{},true) ||
       !z.make(d,128,128,DXGI_FORMAT_R32_TYPELESS,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_D32_FLOAT))return false;
    D3D11_TEXTURE2D_DESC desc{};
    color.tex->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=0;
    Ref<Texture2D> read;
    if(FAILED(d->CreateTexture2D(&desc,nullptr,&read)))return false;
    D3D11_VIEWPORT viewport{0,0,128,128,0,1};
    UINT stride=44,offset=0;
    c->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    c->IASetInputLayout(input.Get());
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(vs.Get(),nullptr,0);
    c->VSSetConstantBuffers(0,1,cb.GetAddressOf());
    c->PSSetShader(ps.Get(),nullptr,0);
    c->RSSetState(r.raster.Get());
    c->RSSetViewports(1,&viewport);
    c->OMSetRenderTargets(1,color.rt.GetAddressOf(),z.ds.Get());
    UINT first=16,count=16;
    c->GSSetConstantBuffers1(9,1,cb.GetAddressOf(),&first,&count);
    c->PSSetConstantBuffers1(11,1,cb.GetAddressOf(),&first,&count);
    bool checkMixed=r.frames==0;
    bool ok=true;
    for(bool paired:{true,false}){
        if(izh && !paired)continue;
        vi.layout=paired?id:-1;
        r.validHistory=false;
        for(float time:{.125f,.875f}){
            b[clockSlot][0]=time;
            c->UpdateSubresource(cb.Get(),0,nullptr,b,0,0);
            float clear[]={1,1,1,1};
            for(int frame=0;frame<2;frame++){
                c->ClearRenderTargetView(color.rt.Get(),clear);
                c->ClearDepthStencilView(z.ds.Get(),1,1,0);
                auto oldCount=resolves.load();
                auto oldReplays=replays.load();
                r.nativeDraw(SolidPS,[&]{if(vi.mask)c->DrawInstanced(12,1,0,0);else c->Draw(12,0);},vi.mask,vi.layout,true,vi.newbClock,&vi,nullptr,12);
                if(r.scenePending==paired || replays.load()!=oldReplays+1)return false;
                Ref<Buffer> restored;
                c->VSGetConstantBuffers(0,1,&restored);
                if(restored!=cb)return false;
                UINT start=0,range=0;
                c->GSGetConstantBuffers1(9,1,&restored,&start,&range);
                if(restored!=cb || start!=first || range!=count)return false;
                c->PSGetConstantBuffers1(11,1,&restored,&start,&range);
                if(restored!=cb || start!=first || range!=count)return false;
                r.present();
                if(resolves.load()!=oldCount+1)return false;
            }
            c->CopyResource(read.Get(),color.tex.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            if(FAILED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&pixels)))return false;
            int left=0,right=0;
            for(int y=0;y<128;y++){
                auto row=static_cast<BYTE*>(pixels.pData)+y*pixels.RowPitch;
                for(int x=0;x<128;x++)if(row[x*4]<215){
                    if((time<.5f)==(x<64))printf("unexpected %d,%d=%d\n",x,y,row[x*4]);
                    ++(x<64?left:right);
                }
            }
            c->Unmap(read.Get(),0);
            printf("%s time %.3f %s shadow pixels left=%d right=%d\n",vi.linkage?"Inferred":izh?"IzH":"Newb",time,paired?"custom":"depth",left,right);
            ok &= time<.5f ? right>20 && left<5 : left>20 && right<5;
        }
    }
    // A mixed pack needs one shared depth pass after the first mixed frame.
    if(checkMixed && !izh){
        auto submit=[&](int layout){
            vi.layout=layout;
            r.nativeDraw(SolidPS,[&]{c->Draw(12,0);},false,layout,true,vi.newbClock,&vi);
        };
        submit(id);
        submit(-1);
        if(r.scenePending)return false;
        r.present();
        submit(id);
        if(!r.scenePending)return false;
        r.present();
        if(r.mixedLayouts)return false;
    }
    c->ClearState();
    return ok;
}
