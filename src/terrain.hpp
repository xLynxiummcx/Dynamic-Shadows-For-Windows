#pragma once
#include <d3d11shader.h>
#include "terrain_clock.hpp"

// Shader creation only. Compare both semantic names and physical packing
// because D3D11 links the replay stages by register and component.
namespace terrain {
// Newb reuses TEXCOORD3 for material data. Its variants can have the
// same linkage but different constant buffers. Inspect only at creation.
inline int newbClock(const void* code,SIZE_T bytes){
    Ref<ID3DBlob> listing;
    if(FAILED(D3DDisassemble(code,bytes,0,nullptr,&listing)))return 0;
    std::string_view text(static_cast<const char*>(listing->GetBufferPointer()),listing->GetBufferSize());
    auto has=[&](std::string_view token){return text.find(token)!=text.npos;};
    if(!has("cb0[0].xyzw") || !has("cb0[3].xyzw") || !has("cb0[7].x") ||
       !has("256.000000, 4096.000000") || !has("16384.000000") || !has("sincos "))return 0;
    // Trace the scalar multiplied by one turn back to its uniform.
    // Removing fog shifts TimeOfDay down one float4, even within a pack.
    for(size_t at=0;(at=text.find(", l(6.28318",at))!=text.npos;++at){
        size_t begin=text.rfind(", ",at-1);
        if(begin==text.npos || at-begin>12)continue;
        std::string reg(text.substr(begin+2,at-begin-2));
        auto load=text.rfind("mov "+reg+", cb0[",at);
        if(load==text.npos)continue;
        auto line=text.substr(load,text.find('\n',load)-load);
        if(line.find("cb0[23].x")!=line.npos && has("CB0[25]"))return 23;
        if(line.find("cb0[24].x")!=line.npos && has("CB0[26]"))return 24;
    }
    return 0;
}
struct Field { const char* name; UINT index, reg, mask; };
constexpr Field vertex[]={
    {"COLOR",0,0,15},{"POSITION",0,1,7},{"TEXCOORD",0,2,3},{"TEXCOORD",1,3,3},
    {"TEXCOORD",7,4,15},{"TEXCOORD",6,5,15},{"TEXCOORD",5,6,15}
};
constexpr Field solid[]={
    {"SV_POSITION",0,0,15},{"COLOR",0,1,15},{"TEXCOORD",2,2,3},{"TEXCOORD",1,2,12},
    {"COLOR",2,3,15},{"TEXCOORD",0,4,3},{"TEXCOORD",3,5,7}
};
constexpr Field cutout[]={
    {"SV_POSITION",0,0,15},{"COLOR",1,1,15},{"COLOR",0,2,15},{"TEXCOORD",2,3,3},
    {"TEXCOORD",1,3,12},{"COLOR",2,4,15},{"TEXCOORD",0,5,3},{"TEXCOORD",3,6,7},{"COLOR",3,7,15}
};
constexpr Field packed[]={
    {"SV_POSITION",0,0,15},{"COLOR",0,1,15},{"DATA",1,2,15},{"DATA",2,3,15},
    {"DATA",3,4,15},{"COLOR",2,5,15},{"POSITION",3,6,7},{"TEXCOORD",0,7,15}
};
constexpr Field extended[]={
    {"SV_POSITION",0,0,15},{"COLOR",0,1,15},{"DATA",2,2,15},{"DATA",3,3,15},
    {"DATA",4,4,15},{"DATA",5,5,15},{"COLOR",2,6,15},{"DATA",6,7,15},
    {"POSITION",3,8,7},{"TEXCOORD",2,9,3},{"TEXCOORD",0,10,15},{"POSITION",2,11,7}
};
constexpr Field horizonFields[]={
    {"SV_POSITION",0,0,15},{"COLOR",0,1,15},{"COLOR",1,2,15},{"TEXCOORD",3,3,15},
    {"COLOR",2,4,15},{"TEXCOORD",1,5,3},{"COLOR",3,6,15},{"TEXCOORD",0,7,3},
    {"WPS",0,8,7},{"WNT",0,9,7}
};
constexpr Field target[]={{"SV_TARGET",0,0,15}};
// Unknown packs may add varyings or rearrange registers. Intern a complete
// signature so only matching stages can share a set of replay shaders.
constexpr int firstAuto=4, maxAuto=32;
struct Mapping {
    std::string world,uv,light,fog;
    bool combined=false;
    bool operator==(const Mapping& m)const{
        return world==m.world && uv==m.uv && light==m.light && fog==m.fog && combined==m.combined;
    }
};
struct Layout {
    Mapping mapping;
    std::string declaration, packing;
    int model=0;
    bool fog=false, separateUV=false, izh=false;
    bool operator==(const Layout& b) const {
        return declaration==b.declaration && packing==b.packing && mapping==b.mapping;
    }
};
inline std::mutex layoutLock;
inline std::vector<Layout> layouts;
inline Layout lookup(int id){
    std::lock_guard guard(layoutLock);
    return layouts.at(id-firstAuto);
}
inline Layout describe(ID3D11ShaderReflection* r,bool input,UINT count,const Mapping& mapping={}){
    if(count<3 || count>32)return {};
    Layout result;
    result.mapping=mapping;
    const bool manual=!mapping.world.empty();
    bool pos=false,uv=false,light=false,world=false,local=false,packedUV=false,transformed=false;
    UINT uvRegister=32,lightRegister=32;
    result.declaration="struct Terrain {\n";
    for(UINT j=0;j<count;j++){
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        if(FAILED(input?r->GetInputParameterDesc(j,&p):r->GetOutputParameterDesc(j,&p)) ||
           p.ComponentType!=D3D_REGISTER_COMPONENT_FLOAT32 || p.Register>=32 || p.SemanticIndex>31)return {};
        std::string name=p.SemanticName;
        if(name.empty() || name.size()>64)return {};
        for(auto& ch:name){
            if(ch>='a' && ch<='z')ch=char(ch-'a'+'A');
            if(!(ch>='A' && ch<='Z') && ch!='_' && !(ch>='0' && ch<='9'))return {};
        }
        int n=0;
        for(int bits=p.Mask;bits;bits>>=1)n+=bits&1;
        if(!n || n>4)return {};
        std::string semantic=name+std::to_string(p.SemanticIndex);
        std::string field="v"+std::to_string(j);
        if(semantic=="SV_POSITION0" && n==4){field="pos";pos=true;semantic="SV_Position";}
        else if(name.rfind("SV_",0)==0)return {};
        else if(manual){
            if(semantic==mapping.world && n>=3){world=true;field="world";}
            else if(semantic==mapping.uv && n>=2){
                uv=true;field="uv";if(p.Mask==3)uvRegister=p.Register;
            }else if(semantic==mapping.light && n>=2){
                light=true;field="lightmap";if(p.Mask==3)lightRegister=p.Register;
            }else if(semantic==mapping.fog && n==4){result.fog=true;field="fog";}
        }
        else if(semantic=="TEXCOORD0" && n>=2){
            field="uv";uv=true;packedUV=n==4;
            if(p.Mask==3)uvRegister=p.Register;
        }
        else if(semantic=="TEXCOORD1" && n>=2){
            field="lightmap";light=true;
            if(p.Mask==3)lightRegister=p.Register;
        }
        else if(semantic=="TEXCOORD3" && n>=3){field="world";world=true;}
        else if(semantic=="POSITION3" && n==3){field="local";local=true;}
        else if(semantic=="POSITION2" && n==3){field="transformed";transformed=true;}
        else if(semantic=="COLOR2" && n==4){field="fog";result.fog=true;}
        result.declaration+="float"+std::to_string(n)+" "+field+":"+semantic+";\n";
        result.packing+=std::to_string(p.Register)+"/"+std::to_string(p.Mask)+";";
    }
    if(!pos || !uv || (manual && !mapping.fog.empty() && !result.fog))return {};
    // IzH RD and Reimagined export raw vertex coordinates in TEXCOORD3.
    // Keep both registers intact and name the projected position instead.
    if(!manual && (count==10 || count==11) && world && light &&
       result.declaration.find("float3 v3:TEXCOORD5;")!=std::string::npos &&
       result.declaration.find("float3 world:TEXCOORD3;")!=std::string::npos &&
       result.declaration.find("float4 v2:TEXCOORD2;")!=std::string::npos){
        auto field="v"+std::to_string(count-1);
        auto at=result.declaration.find("float3 "+field+":TEXCOORD4;");
        if(at!=std::string::npos){
            result.declaration.replace(at+7,field.size(),"world");
            result.declaration.replace(result.declaration.find("world:TEXCOORD3"),5,"rawPosition");
            result.izh=true;
        }
    }
    result.separateUV=uvRegister<32 && lightRegister<32 && uvRegister!=lightRegister;
    if(world && light)result.model=0;
    else if(local && packedUV)result.model=transformed?3:2;
    else return {};
    result.declaration+="};\n";
    return result;
}
inline bool accepts(ID3DBlob* code,const Layout& layout){
    Ref<ID3D11ShaderReflection> r;
    D3D11_SHADER_DESC desc{};
    if(FAILED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&r))) ||
       FAILED(r->GetDesc(&desc)))return false;
    auto compiled=describe(r.Get(),true,desc.InputParameters,layout.mapping);
#ifdef DS_TEST
    if(!(compiled==layout))fprintf(stderr,"Expected %s %s\nGot %s %s\n",layout.declaration.c_str(),
        layout.packing.c_str(),compiled.declaration.c_str(),compiled.packing.c_str());
#endif
    return compiled==layout;
}
inline int intern(Layout signature){
    if(signature.declaration.empty())return -1;
    std::lock_guard guard(layoutLock);
    auto it=std::find(layouts.begin(),layouts.end(),signature);
    int id=firstAuto+int(it-layouts.begin());
    if(it==layouts.end()){
        if(layouts.size()>=maxAuto)return -1;
        layouts.push_back(std::move(signature));
    }
    return id;
}
}
#include "terrain_fields.hpp"
namespace terrain {
inline bool matchesField(const D3D11_SIGNATURE_PARAMETER_DESC& p,const Field& f){
    return p.Register==f.reg && p.Mask==f.mask && p.SemanticIndex==f.index &&
        p.ComponentType==D3D_REGISTER_COMPONENT_FLOAT32 && !_stricmp(p.SemanticName,f.name);
}
inline ShaderInfo classifyLayout(const void* code,SIZE_T bytes){
    Ref<ID3D11ShaderReflection> r;
    if(FAILED(D3DReflect(code,bytes,IID_PPV_ARGS(&r))))return {};
    D3D11_SHADER_DESC desc{};
    if(FAILED(r->GetDesc(&desc)) || D3D11_SHVER_GET_MAJOR(desc.Version)!=5)return {};
    auto stage=D3D11_SHVER_GET_TYPE(desc.Version);
    bool vs=stage==D3D11_SHVER_VERTEX_SHADER;
    if(!vs && stage!=D3D11_SHVER_PIXEL_SHADER)return {};
    auto matches=[&](bool input,const Field* fields,UINT n){
        if((input?desc.InputParameters:desc.OutputParameters)!=n)return false;
        for(UINT i=0;i<n;i++){
            D3D11_SIGNATURE_PARAMETER_DESC p{};
            if(FAILED(input?r->GetInputParameterDesc(i,&p):r->GetOutputParameterDesc(i,&p)))return false;
            if(!matchesField(p,fields[i]))return false;
        }
        return true;
    };
    bool batch=vs && desc.InputParameters==7;
    if(vs ? !matches(true,vertex,batch?7:4) : !matches(false,target,1))return {};
    if(matches(!vs,solid,7))return {batch,SolidPS+int(vs),0,true};
    if(matches(!vs,cutout,9))return {batch,CutoutPS+int(vs),1,true};
    {
        int clockSlot=0;
        int layout=!batch && matches(!vs,packed,8)?2:!batch && matches(!vs,extended,12)?3:0;
        if(!layout){
            auto signature=describe(r.Get(),!vs,vs?desc.OutputParameters:desc.InputParameters);
            if(signature.declaration.empty() && !vs){
                ShaderInfo candidate;
                candidate.linkage=linkage(r.Get(),true,desc.InputParameters);
                Ref<ID3DBlob> listing;
                if(!candidate.linkage || FAILED(D3DDisassemble(code,bytes,0,nullptr,&listing)))return {};
                std::string_view text(static_cast<const char*>(listing->GetBufferPointer()),listing->GetBufferSize());
                candidate.alphaTest=text.find("discard_")!=text.npos;
                return candidate;
            }
            if(signature.declaration.empty() || (batch && signature.model!=0))return {};
            if(vs && !batch && signature.model==0 &&
               signature.declaration.find("float4 world:TEXCOORD3;")!=std::string::npos)
                clockSlot=newbClock(code,bytes);
            layout=intern(std::move(signature));
            if(layout<0)return {};
        }
        // Packed packs share the same linkage for leaves and full blocks.
        // Inspect once at shader creation, never on a terrain draw.
        bool alpha=false;
        if(!vs){
            Ref<ID3DBlob> listing;
            if(FAILED(D3DDisassemble(code,bytes,0,nullptr,&listing)))return {};
            std::string_view text(static_cast<const char*>(listing->GetBufferPointer()),listing->GetBufferSize());
            alpha=text.find("discard_")!=std::string_view::npos;
        }
        ShaderInfo info{batch,CutoutPS+int(vs),layout,true,alpha,clockSlot};
        if(!vs)info.linkage=linkage(r.Get(),true,desc.InputParameters);
        return info;
    }
}

// The depth path only needs the terrain input stream and camera matrices.
// Never infer geometry from a pack's choice of interpolator names.
inline ShaderInfo classify(const void* code,SIZE_T bytes){
    auto result=classifyLayout(code,bytes);
    if(result.role==SolidPS || result.role==CutoutPS || result.linkage)return result;
    Ref<ID3D11ShaderReflection> r;
    D3D11_SHADER_DESC desc{};
    if(FAILED(D3DReflect(code,bytes,IID_PPV_ARGS(&r))) || FAILED(r->GetDesc(&desc)) ||
       D3D11_SHVER_GET_TYPE(desc.Version)!=D3D11_SHVER_VERTEX_SHADER ||
       D3D11_SHVER_GET_MAJOR(desc.Version)!=5 || desc.OutputParameters<2 ||
       (desc.InputParameters!=4 && desc.InputParameters!=7 && desc.InputParameters!=8))return result;
    for(UINT i=0;i<desc.InputParameters;i++){
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        auto f=vertex[std::min(i,4u)];
        if(i>=4)f.index=desc.InputParameters+4-i;
        if(FAILED(r->GetInputParameterDesc(i,&p)) || p.Register!=i ||
           p.ComponentType!=D3D_REGISTER_COMPONENT_FLOAT32 || p.SemanticIndex!=f.index ||
           p.Mask!=f.mask || _stricmp(p.SemanticName,f.name))return result;
    }
    Ref<ID3DBlob> listing;
    if(FAILED(D3DDisassemble(code,bytes,0,nullptr,&listing)))return result;
    std::string_view text(static_cast<const char*>(listing->GetBufferPointer()),listing->GetBufferSize());
    auto has=[&](std::string_view s){return text.find(s)!=text.npos;};
    if(!has("CB0[") || !has("cb0[0].") || !has("cb0[1].") || !has("cb0[2].") ||
       !has("cb0[3].") || !has("position"))return result;
    bool batch=desc.InputParameters>4;
    bool model=has("cb0[4].") && has("cb0[5].") && has("cb0[6].") && has("cb0[7].");
    if(!batch && !model)return result;
    // A compiler can fold the view W component to 1 or swizzle the
    // remaining XYZ. Follow the sequence of matrix rows in that case.
    bool viewFirst=text.find("cb0[7].")<text.find("cb0[0].xyzw") &&
        text.find("cb0[11].")<text.find("cb0[7].") && has("cb0[7].xyz");
    bool split=model && ((has("cb0[4].xyzw") && has("cb0[7].xyzw")) || viewFirst) &&
        (batch || (has("cb0[8].") && has("cb0[11].")));
    if(!split && !has("cb0[0].xyzw"))return result;
    if(!result.role)result={batch,SolidVS,-1,true};
    result.cameraMode=split?2:1;
    if(result.layout>=firstAuto && lookup(result.layout).izh){
        // Verify the projected register before trusting this signature.
        auto x=text.rfind(".xxxx, cb0[0].xyzw");
        auto begin=x==text.npos?text.npos:text.rfind(", ",x);
        bool confirmed=false;
        if(begin!=text.npos && x>begin+2 && x-begin<10){
            std::string reg(text.substr(begin+2,x-begin-2));
            auto tail=text.substr(x);
            confirmed=!split && tail.find(reg+".yyyy, cb0[1].xyzw")!=tail.npos &&
                tail.find(reg+".zzzz, cb0[2].xyzw")!=tail.npos &&
                tail.find("mov o"+std::to_string(desc.OutputParameters-1)+".xyz, "+reg+".xyzx")!=tail.npos;
        }
        if(!confirmed){result.layout=-1;return result;}
        // Instancing removes 16 model registers. Follow the time load
        // into the turn-to-radian conversion instead of assuming one slot.
        for(UINT j=batch?6:22;j<=(batch?9u:25u);++j){
            auto load=text.find(", cb0["+std::to_string(j)+"].x\n");
            if(load==text.npos)continue;
            auto line=text.rfind("mov ",load);
            if(line==text.npos || load-line>12)continue;
            std::string reg(text.substr(line+4,load-line-4));
            if(text.substr(load,90).find("\nmul "+reg+", "+reg+", l(6.28318")!=text.npos){
                result.terrainClock=j;
                break;
            }
        }
    }
    if(split){
        for(UINT j=8;j<64;j++){
            auto reg="cb0["+std::to_string(j)+"]";
            if(has("cb0[2].x, "+reg+".x") && has("cb0[2].y, -"+reg+".y")){
                result.jitter=j;break;
            }
        }
    }
    // Horizon's longer program also matches the Classic clock heuristic.
    // Keep the light basis independent of which section draws first. Depth-only
    // passes can declare the same signature without writing the varyings.
    bool horizon=!batch && !split && desc.OutputParameters==std::size(horizonFields) &&
        has("dcl_output o8.xyz") && has("dcl_output o9.xyz");
    for(UINT i=0;horizon && i<desc.OutputParameters;i++){
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        horizon=SUCCEEDED(r->GetOutputParameterDesc(i,&p)) && matchesField(p,horizonFields[i]);
    }
    if(horizon)result.newbClock=0;
    if(!result.newbClock && !result.terrainClock)
        result.terrainClock=detectClock(r.Get(),text,4*result.cameraMode+(batch?0:4),result.jitter);
    bool trace=result.layout<0;
    if(result.layout>=firstAuto && !result.newbClock){
        auto existing=lookup(result.layout);
        trace=!existing.izh && existing.model==0;
    }
    if(trace){
        auto mapping=horizon?Mapping{"WPS0","TEXCOORD0","TEXCOORD1","COLOR2",true}:
            inferFields(r.Get(),desc.OutputParameters,text,!split);
        bool standard=mapping.world=="TEXCOORD3" && mapping.uv=="TEXCOORD0" &&
                      mapping.light=="TEXCOORD1" && (mapping.fog.empty() || mapping.fog=="COLOR2");
        if(!mapping.world.empty() && (result.layout<0 || !standard)){
            auto link=linkage(r.Get(),false,desc.OutputParameters);
            int layout=link?intern(describe(r.Get(),false,desc.OutputParameters,mapping)):-1;
            if(layout>=firstAuto){
                result.layout=layout;
                result.linkage=link;
                result.role=CutoutVS;
            }
        }
    }
    return result;
}
}
