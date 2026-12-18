// Exercise the actual NXS DXBC with a synthetic camera and sun/moon quad.
static bool testDisc(Renderer& r,const std::string& data){
    auto device=r.d.Get();
    auto c=r.c.Get();
    Ref<VertexShader> vs;
    Ref<PixelShader> ps;
    Ref<ID3D11InputLayout> layout;
    for(const auto& rec:shaders){
        if(rec.info.layout!=projectedDisc)continue;
        auto p=data.find(std::string("DXBC")+std::string((const char*)rec.id,16));
        if(p==data.npos || data.size()-p<32)return false;
        UINT len;
        memcpy(&len,data.data()+p+24,4);
        if(len>data.size()-p)return false;
        if(rec.info.role==SunPS){
            if(FAILED(device->CreatePixelShader(data.data()+p,len,nullptr,&ps)))return false;
        }else{
            D3D11_INPUT_ELEMENT_DESC elements[]={
                {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0},
                {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12}};
            if(FAILED(device->CreateVertexShader(data.data()+p,len,nullptr,&vs)) ||
               FAILED(device->CreateInputLayout(elements,2,data.data()+p,len,&layout)))return false;
        }
    }
    if(!vs || !ps)return false;
    Ref<Buffer> vertices,cb,read;
    D3D11_BUFFER_DESC bd{60,D3D11_USAGE_DEFAULT,D3D11_BIND_VERTEX_BUFFER};
    if(FAILED(device->CreateBuffer(&bd,nullptr,&vertices)))return false;
    bd.ByteWidth=256;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    if(FAILED(device->CreateBuffer(&bd,nullptr,&cb)))return false;
    bd.ByteWidth=Renderer::trackBytes;bd.BindFlags=0;bd.Usage=D3D11_USAGE_STAGING;bd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if(FAILED(device->CreateBuffer(&bd,nullptr,&read)))return false;
    c->ClearState();
    c->IASetInputLayout(layout.Get());
    UINT stride=20,off=0;
    c->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&off);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(vs.Get(),nullptr,0);
    c->VSSetConstantBuffers(0,1,cb.GetAddressOf());
    c->PSSetShader(ps.Get(),nullptr,0);
    for(bool late:{false,true})for(bool moon:{false,true})for(float x:{-.6f,.6f})for(float yaw:{0.f,1.3f,3.f}){
        float u=moon?.25f:1.f,v=moon?.5f:1.f;
        float mesh[3][5]={{-.1f,0,-.1f,0,0},{.1f,0,-.1f,u,0},{.1f,0,.1f,u,v}};
        c->UpdateSubresource(vertices.Get(),0,nullptr,mesh,0,0);
        float camera[16][4]{};
        camera[0][0]=1.3f*cosf(yaw);camera[0][3]=sinf(yaw);
        camera[1][1]=1.8f;camera[2][0]=-1.3f*sinf(yaw);camera[2][3]=cosf(yaw);
        for(int i=0;i<4;++i)camera[i+4][i]=1;
        float model[16][4]{};
        memcpy(model,camera,sizeof model);
        for(int j=0;j<4;++j)model[3][j]=camera[0][j]*x+camera[1][j]*.8f;
        if(late){
            // Terrain went first. The sky for this camera will only be
            // available to the next terrain submission.
            c->UpdateSubresource(cb.Get(),0,nullptr,camera,0,0);
            r.prepareLight();
            r.trackMotion(false,[]{},true);
            r.active=r.hasSolid=r.captured=true;
        }
        c->UpdateSubresource(cb.Get(),0,nullptr,model,0,0);
        r.skySeen=false;
        r.nativeDraw(SunPS,[&]{c->Draw(3,0);},false,projectedDisc);
        if(!r.skySeen || !r.projectedSky)return false;
        if(late){
            r.present();
            // Pitch sharply down and change FOV between sky and terrain.
            for(int j=0;j<3;++j){
                float y=camera[j][1]/1.8f,z=camera[j][3];
                camera[j][1]=2.2f*(.6f*y-.8f*z);
                camera[j][3]=.8f*y+.6f*z;
                camera[j][0]*=1.2f;
            }
        }
        c->UpdateSubresource(cb.Get(),0,nullptr,camera,0,0);
        r.prepareLight();
        r.trackMotion(false,[]{},true);
        c->CopyResource(read.Get(),r.frameCB[r.write].Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(c->Map(read.Get(),0,D3D11_MAP_READ,0,&map)))return false;
        float light[4];memcpy(light,map.pData,sizeof light);c->Unmap(read.Get(),0);
        if(!(fabsf(light[0]-x)<.001f && fabsf(light[1]-.8f)<.001f &&
             fabsf(light[2])<.001f && fabsf(light[3]-(moon?.6f:1.f))<.001f)){
            printf("Disc failed yaw=%g x=%g moon=%d output=%g,%g,%g,%g\n",yaw,x,int(moon),light[0],light[1],light[2],light[3]);
            return false;
        }
    }
    r.skySeen=false;r.skyAge=3;r.prepareLight();
    c->ClearState();
    puts("NXS projected sun and moon passed 24 direction, pitch, FOV and draw order checks");
    return !r.projectedSky;
}
