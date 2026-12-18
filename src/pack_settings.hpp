#pragma once

namespace profiles {
struct Overrides {
    std::map<std::string,float> values;
    void read(const fs::path& file){
        std::error_code ec;
        auto size=fs::file_size(file,ec);
        if(ec || !size || size>16384)return;
        std::string text(size,'\0');
        if(!std::ifstream(file,std::ios::binary).read(text.data(),size) || text.find('\0')!=text.npos)return;
        if(text.compare(0,3,"\xef\xbb\xbf")==0)text.erase(0,3);
        std::istringstream in(text);
        bool shadows=false;
        for(std::string line;std::getline(in,line);){
            line=trim(line);
            if(line.empty() || line.front()==';' || line.front()=='#')continue;
            if(line.front()=='['){shadows=line=="[Shadows]";continue;}
            auto split=line.find('=');
            if(!shadows || split==line.npos)continue;
            auto key=trim(line.substr(0,split)),raw=trim(line.substr(split+1));
            float value;
            auto end=raw.data()+raw.size();
            auto result=std::from_chars(raw.data(),end,value);
            if(result.ec!=std::errc{} || result.ptr!=end || !std::isfinite(value))continue;
            if(key=="enabled" || key=="day_cycle" || key=="moon_shadows"){
                if(value==0 || value==1)values[key]=value;
            }else if(key=="preset"){
                if(value>=0 && value<=3 && std::floor(value)==value)values[key]=value;
            }else if(key=="shadow_res")values[key]=std::clamp(value,256.f,3072.f);
            else for(auto& f:shadow::kFloatSettings)
                if(key==f.key)values[key]=std::clamp(value,f.minimum,f.maximum);
        }
    }
    Settings apply(Settings base)const{
        auto get=[&](const char* key,float fallback){
            auto it=values.find(key);
            return it==values.end()?fallback:it->second;
        };
        if(values.count("preset"))base.setPreset(int(values.at("preset")));
        base.enabled=base.enabled && get("enabled",1)!=0;
        base.resolution=UINT(get("shadow_res",float(base.resolution)));
        base.sun.dayCycle=get("day_cycle",base.sun.dayCycle)!=0;
        base.sun.moon=get("moon_shadows",base.sun.moon)!=0;
        for(auto& f:shadow::kFloatSettings){
            auto& v=base.cfg.*f.value;
            v=get(f.key,v.load());
        }
        base.syncSun();
        return base;
    }
};

struct PackIndex {
    std::vector<Overrides> configs{Overrides{}};
    std::map<Key,UINT> stages;
    std::vector<std::set<UINT>> candidates{std::set<UINT>{}};
    UINT group(const Overrides& cfg){
        for(UINT i=0;i<configs.size();++i)
            if(configs[i].values==cfg.values)return i;
        configs.push_back(cfg);
        return UINT(configs.size()-1);
    }
    void add(Key key,UINT id){
        auto [it,inserted]=stages.emplace(key,UINT(candidates.size()));
        if(inserted)candidates.emplace_back();
        candidates[it->second].insert(id);
    }
    UINT stage(Key key)const{
        auto it=stages.find(key);
        return it==stages.end()?0:it->second;
    }
    // A shared vertex shader alone cannot identify the active variant.
    UINT select(UINT vs,UINT ps)const{
        if(!vs || !ps)return 0;
        UINT selected=0;
        for(auto id:candidates[vs])if(candidates[ps].count(id)){
            if(!id || selected)return 0;
            selected=id;
        }
        return selected;
    }
};
}
