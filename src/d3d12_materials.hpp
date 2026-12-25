#pragma once
// DXIL reflection is optional on the target machine. The bgfx v5 record
// contains byte offsets and the exact Windows shader ID, including SM 6.x.
namespace ds12 {
struct Material {
    int camera=0;
    bool instanced=false,atlas=false,sky=false;
    UINT jitter=0,clock=0;
};
static std::map<profiles::Key,Material> programs;
static bool indexRecord(std::string_view data,bool sky){
    if(data.size()<14)return false;
    bool vertex=data[0]=='V';
    auto u16=[&](size_t pos){return UINT(BYTE(data[pos]))+256u*BYTE(data[pos+1]);};
    UINT count=u16(8);
    if(!count||count>512)return false;
    size_t at=10;
    Material m{};
    bool projection=false,view=false,model=false;
    for(UINT i=0;i<count;i++){
        if(at>=data.size())return false;
        UINT len=BYTE(data[at++]);
        if(!len||len+6>data.size()-at)return false;
        auto name=data.substr(at,len);at+=len;
        UINT slot=u16(at+2),type=BYTE(data[at])&15;
        if(type==4){
            if(name=="u_proj"&&!slot)projection=true;
            if(name=="u_view"&&slot==64)view=true;
            if(name=="u_viewProj"&&!slot)m.camera=1;
            if(name=="u_model"&&(slot==64||slot==128))model=true;
        }
        if(type==2&&slot%16==0&&slot<1024){
            if(name=="SubPixelOffset")m.jitter=slot/16;
            if(name=="GameTimeOfDay"||name=="BUILTIN_MinecraftTimeOfDay")m.clock=slot/16;
        }
        if(!vertex&&name=="s_MatTexture"&&slot==1)m.atlas=true;
        at+=6;
    }
    if(at+36>data.size()||data.substr(at+4,4)!="DXBC")return false;
    UINT len=0,actual=0;
    memcpy(&len,data.data()+at,4);at+=4;
    memcpy(&actual,data.data()+at+24,4);
    if(len!=actual||len<32||len>data.size()-at)return false;
    if(projection&&view)m.camera=2;
    if(vertex&&!m.camera)return false;
    if(!vertex&&!m.atlas)return false;
    m.instanced=!model;
    m.sky=sky;
    programs[profiles::keyOf(data.data()+at)]=m;
    return true;
}
static void scanMaterial(std::string_view bytes,bool sky=false){
    for(auto marker:{"VSH\x05","FSH\x05"})
        for(size_t pos=bytes.find(marker);pos!=bytes.npos;pos=bytes.find(marker,pos+4))
            indexRecord(bytes.substr(pos),sky);
}
static void scanSky(const std::filesystem::path& game){
    auto file=game/L"data/renderer/materials/SunMoon.material.bin";
    std::error_code ec;
    auto size=std::filesystem::file_size(file,ec);
    if(ec||size>64*1024*1024)return;
    std::string data(size,'\0');
    if(std::ifstream(file,std::ios::binary).read(data.data(),size))scanMaterial(data,true);
}
static const Material* lookupShader(D3D12_SHADER_BYTECODE shader){
    if(shader.BytecodeLength<32||!shader.pShaderBytecode)return nullptr;
    auto found=programs.find(profiles::keyOf(shader.pShaderBytecode));
    return found==programs.end()?nullptr:&found->second;
}
}
