#pragma once
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

// Only exact shaders from the adjacent RenderChunk material opt in.
// The INI selects reflected fields. It never supplies HLSL or file paths.
namespace profiles {
namespace fs=std::filesystem;
using Key=std::array<unsigned char,16>;
struct Profile {
    terrain::Mapping fields;
    UINT camera=0,clock=0,batchClock=0,jitter=0;
    bool operator==(const Profile& b)const{
        return fields==b.fields && camera==b.camera && clock==b.clock &&
               batchClock==b.batchClock && jitter==b.jitter;
    }
};
inline std::string trim(std::string s){
    auto i=s.find_first_not_of(" \t\r");
    return i==s.npos?"":s.substr(i,s.find_last_not_of(" \t\r")-i+1);
}
inline bool parse(std::string text,Profile& out){
    if(text.size()>4096 || text.find('\0')!=text.npos)return false;
    if(text.compare(0,3,"\xef\xbb\xbf")==0)text.erase(0,3);
    std::istringstream in(text);
    std::map<std::string,std::string> kv;
    bool header=false;
    for(std::string s;std::getline(in,s);){
        s=trim(s);
        if(s.empty() || s[0]==';' || s[0]=='#')continue;
        if(!header){if(s!="[Terrain]")return false;header=true;continue;}
        auto p=s.find('=');
        if(p==s.npos)return false;
        auto key=trim(s.substr(0,p)),value=trim(s.substr(p+1));
        static const std::set<std::string> keys={"version","mode","camera","world","uv","light","fog","clock","batch_clock","jitter"};
        if(!keys.count(key)||value.empty()||!kv.emplace(key,value).second)return false;
    }
    Profile profile;
    if(kv["version"]!="1")return false;
    if(kv["camera"]=="combined")profile.camera=1;
    else if(kv["camera"]=="split")profile.camera=2;
    else return false;
    auto slot=[&](const char* key,UINT& n,UINT limit){
        auto it=kv.find(key);
        if(it==kv.end())return true;
        auto& v=it->second;
        auto r=std::from_chars(v.data(),v.data()+v.size(),n);
        return r.ec==std::errc{} && r.ptr==v.data()+v.size() && n>=4*profile.camera && n<limit;
    };
    if(!slot("clock",profile.clock,4096) || !slot("batch_clock",profile.batchClock,4096) ||
       !slot("jitter",profile.jitter,64))return false;
    if(profile.jitter && (profile.camera!=2 || profile.jitter==profile.clock || profile.jitter==profile.batchClock))return false;
    if(kv["mode"]=="replay"){
        std::set<std::string> fields;
        auto field=[&](const char* key,std::string& name){
            name=kv[key];
            if(name.empty() || name.size()>66 || name.back()<'0'||name.back()>'9' ||
               name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=name.npos ||
               name.rfind("SV_",0)==0)return false;
            return fields.insert(name).second;
        };
        auto& m=profile.fields;
        m.combined=profile.camera==1;
        if(!field("world",m.world)||!field("uv",m.uv)||!field("light",m.light)||
           (kv.count("fog")&&!field("fog",m.fog)))return false;
    }else if(kv["mode"]!="depth"||kv.count("world")||kv.count("uv")||kv.count("light")||kv.count("fog"))return false;
    out=profile;
    return true;
}
inline Key keyOf(const void* data){
    Key key{};
    memcpy(key.data(),static_cast<const BYTE*>(data)+4,key.size());
    return key;
}
}
#include "pack_settings.hpp"
namespace profiles {
struct Index {
    PackIndex packs;
    std::map<Key,Profile> entries;
    std::set<Key> conflicts;
    std::vector<Profile> groups;
    void add(Key key,const Profile& p){
        if(conflicts.count(key))return;
        if(std::find(groups.begin(),groups.end(),p)==groups.end())groups.push_back(p);
        auto [it,inserted]=entries.emplace(key,p);
        if(!inserted && !(it->second==p)){
            entries.erase(it);
            conflicts.insert(key);
        }
    }
    bool load(const fs::path& dir,UINT pack=0,const fs::path& root={},void (*inspect)(std::string_view,bool)=nullptr){
        std::error_code ec;
        auto path=dir/L"shadowRender.ini";
        if(!root.empty() && !fs::exists(path,ec) && !ec)path=root/L"shadowRender.ini";
        if(!fs::exists(path,ec) && !ec)path=dir/L"DynamicShadows.material.ini";
        auto size=fs::file_size(path,ec);
        Profile profile;
        std::string text(size<=4096?size:0,'\0');
        if(!ec && (text.empty() || !std::ifstream(path,std::ios::binary).read(text.data(),text.size()) || !parse(text,profile))){
            logmsg("Invalid terrain profile, using automatic detection");
        }
        if(!inspect && !profile.camera && packs.configs.size()==1)return false;
        auto file=dir/L"RenderChunk.material.bin";
        size=fs::file_size(file,ec);
        if(ec || size<32 || size>64*1024*1024)return false;
        std::string data(size,'\0');
        if(!std::ifstream(file,std::ios::binary).read(data.data(),data.size()))return false;
        if(inspect)inspect(data,false);
        bool found=false;
        for(size_t i=0;(i=data.find("DXBC",i))!=data.npos;i+=4){
            if(data.size()-i<32)break;
            UINT len=0;
            memcpy(&len,data.data()+i+24,4);
            if(len<32 || len>data.size()-i)continue;
            auto key=keyOf(data.data()+i);
            if(profile.camera)add(key,profile);
            if(packs.configs.size()>1)packs.add(key,pack);
            found=true;
            i+=len-4;
        }
        return found && profile.camera;
    }
    ShaderInfo match(const void* code,SIZE_T bytes)const{
        if(entries.empty() || bytes<32 || memcmp(code,"DXBC",4))return {};
        auto it=entries.find(keyOf(code));
        if(it==entries.end())return {};
        auto& p=it->second;
        auto group=std::find(groups.begin(),groups.end(),p);
        if(group==groups.end())return {};
        auto id=UINT(group-groups.begin())+1;
        Ref<ID3D11ShaderReflection> r;
        D3D11_SHADER_DESC desc{};
        if(FAILED(D3DReflect(code,bytes,IID_PPV_ARGS(&r))) || FAILED(r->GetDesc(&desc)) ||
           D3D11_SHVER_GET_MAJOR(desc.Version)!=5)return {};
        auto stage=D3D11_SHVER_GET_TYPE(desc.Version);
        if(stage==D3D11_SHVER_PIXEL_SHADER){
            Ref<ID3DBlob> listing;
            if(FAILED(D3DDisassemble(code,bytes,0,nullptr,&listing)))return {};
            std::string_view asmText(static_cast<const char*>(listing->GetBufferPointer()),listing->GetBufferSize());
            return {0,CutoutPS,-1,true,asmText.find("discard_")!=asmText.npos,0,0,0,0,id};
        }
        if(stage!=D3D11_SHVER_VERTEX_SHADER || desc.OutputParameters<1 ||
           (desc.InputParameters!=4 && desc.InputParameters!=7 && desc.InputParameters!=8))return {};
        bool batch=desc.InputParameters>4;
        UINT clock=batch?p.batchClock:p.clock;
        Ref<ID3DBlob> listing;
        if(FAILED(D3DDisassemble(code,bytes,0,nullptr,&listing)))return {};
        std::string_view instructions(static_cast<const char*>(listing->GetBufferPointer()),listing->GetBufferSize());
        auto at=instructions.find("dcl_constantbuffer CB0[");
        if(at==instructions.npos || instructions.find(", position")==instructions.npos)return {};
        auto begin=instructions.find('[',at)+1;
        UINT slots=0;
        auto read=std::from_chars(instructions.data()+begin,instructions.data()+instructions.size(),slots);
        if(read.ec!=std::errc{} || slots<4*p.camera || slots<=clock || slots<=p.jitter)return {};
        if(!clock)clock=terrain::detectClock(r.Get(),instructions,4*p.camera+(batch?0:4),p.jitter);
        int layout=-1;
        if(!p.fields.world.empty()){
            layout=terrain::intern(terrain::describe(r.Get(),false,desc.OutputParameters,p.fields));
            if(layout<0)return {};
        }
        return {batch,CutoutVS,layout,true,false,0,p.camera,p.jitter,clock,id};
    }
};
inline Index index;
inline void discover(const fs::path& game,void (*inspect)(std::string_view,bool)=nullptr){
    auto each=[](const fs::path& root,auto visit){
        std::error_code ec;
        for(fs::directory_iterator it(root,ec),end;!ec && it!=end;it.increment(ec))
            if(it->is_directory(ec))visit(it->path());
    };
    struct Material {UINT group;fs::path root;};
    std::map<fs::path,Material> materials;
    auto collect=[&](const fs::path& dir,Overrides cfg,const fs::path& root=fs::path{}){
        cfg.read(dir/L"DynamicShadows.ini");
        materials[dir]={index.packs.group(cfg),root};
        return cfg;
    };
    auto pack=[&](const fs::path& dir){
        Overrides cfg;
        cfg.read(dir/L"DynamicShadows.ini");
        cfg=collect(dir/L"renderer/materials",cfg,dir);
        each(dir/L"subpacks",[&](const fs::path& sub){
            auto variant=cfg;
            variant.read(sub/L"DynamicShadows.ini");
            collect(sub/L"renderer/materials",variant,sub);
        });
    };
    auto storage=[&](const fs::path& dir){
        each(dir/L"resource_packs",pack);
        each(dir/L"development_resource_packs",pack);
    };
    collect(game/L"data/renderer/materials",{});
    storage(game/L"data");
    each(game/L"mods/DynamicShadows/profiles",[&](const fs::path& dir){collect(dir,{});});
    wchar_t path[32768]{};
    auto n=GetEnvironmentVariableW(L"APPDATA",path,32768);
    if(n && n<32768){
        auto root=fs::path(path)/L"Minecraft Bedrock";
        storage(root);
        each(root/L"Users",[&](const fs::path& user){storage(user/L"games/com.mojang");});
    }
    for(auto& [dir,material]:materials)index.load(dir,material.group,material.root,inspect);
    char message[128];
    sprintf_s(message,"Pack shadow settings: %zu configurations, %zu shader IDs",index.packs.configs.size()-1,index.packs.stages.size());
    logmsg(message);
    sprintf_s(message,"Manual terrain profiles: %zu shader IDs, %zu conflicts",index.entries.size(),index.conflicts.size());
    logmsg(message);
}
}
