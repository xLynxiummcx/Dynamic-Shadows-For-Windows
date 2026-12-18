#pragma once

namespace terrain {
// A pixel program may be created first. Intern its complete linkage, not
// the inferred meaning of the fields, to allow either creation order.
inline UINT linkage(ID3D11ShaderReflection* r,bool input,UINT count){
    if(count<4 || count>32)return 0;
    std::string key;
    bool position=false;
    unsigned vectors=0;
    for(UINT i=0;i<count;++i){
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        if(FAILED(input?r->GetInputParameterDesc(i,&p):r->GetOutputParameterDesc(i,&p)) ||
           p.Register>=32 || p.SemanticIndex>31 || !p.SemanticName ||
           p.ComponentType!=D3D_REGISTER_COMPONENT_FLOAT32)return 0;
        if(p.SystemValueType==D3D_NAME_POSITION)position=true;
        else if(p.Mask&(p.Mask-1))++vectors;
        key+=p.SemanticName;
        key.push_back(0);
        key.push_back(char(p.SemanticIndex));
        key.push_back(char(p.Register));
        key.push_back(char(p.Mask));
    }
    if(!position || vectors<3)return 0;
    static std::vector<std::string> signatures;
    std::lock_guard guard(layoutLock);
    auto it=std::find(signatures.begin(),signatures.end(),key);
    if(it!=signatures.end())return UINT(it-signatures.begin())+1;
    if(signatures.size()>=512)return 0;
    signatures.push_back(std::move(key));
    return UINT(signatures.size());
}

// Follow DXBC component writes at shader creation. A copy preserves value
// identity, arithmetic only preserves dependencies. This distinguishes
// the projected world position from untransformed chunk coordinates.
inline Mapping inferFields(ID3D11ShaderReflection* r,UINT count,std::string_view text,bool combined){
    using View=std::string_view;
    enum : UINT { UV=1, Light=2, Position=4, Distance=8, Bounded=16, Uniform=32, Color=64 };
    struct Value {UINT id=0,flags=0;};
    using Vec=std::array<Value,4>;
    std::array<Vec,128> temp{};
    std::array<Vec,32> output{};
    std::array<UINT,3> world{};
    UINT serial=32;
    auto index=[](View s){
        UINT n=0;
        if(s.empty())return ~0u;
        auto end=s.data()+s.size();
        auto read=std::from_chars(s.data(),end,n);
        return read.ec==std::errc{} && read.ptr==end?n:~0u;
    };
    struct Operand {
        char kind=0;
        UINT reg=0;
        View mask;
        bool neg=false;
    };
    auto parse=[&](View token){
        Operand a;
        a.neg=token.substr(0,1)=="-";
        if(a.neg)token.remove_prefix(1);
        auto dot=token.find('.');
        if(dot==View::npos || dot<2)return a;
        a.kind=token[0];
        a.mask=token.substr(dot+1);
        if(token.substr(0,4)=="cb0[" && dot>=6 && token[dot-1]==']')
            a.reg=index(token.substr(4,dot-5));
        else a.reg=index(token.substr(1,dot-1));
        return a;
    };
    auto get=[&](Operand a,UINT component)->Value{
        if(a.mask.size()==1)component=0;
        if(component>=a.mask.size())return {};
        auto lane=View("xyzw").find(a.mask[component]);
        if(lane>=4)return {};
        if(a.kind=='r' && a.reg<temp.size())return temp[a.reg][lane];
        if(a.kind=='c' && a.reg<4096)return {0,Uniform};
        if(a.kind=='v' && a.reg<4){
            constexpr UINT flags[]={Color,Position,UV,Light};
            return {1+a.reg*4+UINT(lane),flags[a.reg]};
        }
        return {};
    };
    while(!text.empty()){
        auto nl=text.find('\n');
        auto line=text.substr(0,nl);
        text.remove_prefix(nl==View::npos?text.size():nl+1);
        auto next=[&](){
            auto begin=line.find_first_not_of(" ,\t\r");
            if(begin==View::npos)return View{};
            line.remove_prefix(begin);
            auto end=line.substr(0,2)=="l("?line.find(')'):line.find_first_of(" ,\t\r");
            if(end!=View::npos && line[end]==')')++end;
            auto word=line.substr(0,end);
            line.remove_prefix(word.size());
            return word;
        };
        auto op=next();
        if(op.empty() || op[0]=='/' || op.substr(0,4)=="dcl_" || op.substr(0,3)=="if_" ||
           op=="switch" || op.substr(0,5)=="break" || op.substr(0,8)=="continue")continue;
        auto dest=parse(next());
        Vec* dst=nullptr;
        if(dest.kind=='r' && dest.reg<temp.size())dst=&temp[dest.reg];
        if(dest.kind=='o' && dest.reg<output.size())dst=&output[dest.reg];
        if(op=="sincos" || op=="imul" || op=="umul" || op=="udiv"){
            auto second=parse(next());
            if(second.kind=='r' && second.reg<temp.size())
                for(UINT k=0;k<4;++k)if(second.mask.find("xyzw"[k])!=View::npos)temp[second.reg][k]={};
        }
        if(!dst)continue;
        Operand args[]={parse(next()),parse(next()),parse(next())};
        Vec result=*dst;
        for(UINT k=0;k<4;++k){
            if(dest.mask.find("xyzw"[k])==View::npos)continue;
            auto a=get(args[0],k);
            if(op=="mov" && !args[0].neg){result[k]=a;continue;}
            UINT flags=0;
            UINT width=op=="dp3"?3:op=="dp4"?4:0;
            for(auto arg:args){
                if(width)for(UINT n=0;n<width;++n)flags|=get(arg,n).flags;
                else flags|=get(arg,k).flags;
            }
            if((op=="dp3" || op=="sqrt" || op=="rsq") && (flags&Position))flags|=Distance;
            if(op=="min" || op.find("_sat")!=View::npos)flags|=Bounded;
            if(op=="mul" || op=="mad"){
                for(int i=0;i<2;++i){
                    auto cb=args[i];
                    UINT row=cb.reg-(combined?0:4);
                    if(cb.kind!='c' || row>=3 || cb.mask!="xyzw")continue;
                    auto scalar=get(args[1-i],k);
                    if(scalar.id>32 && (scalar.flags&Position) && !(args[1-i].neg)){
                        world[row]=scalar.id;
                        flags|=128u<<row;
                    }
                }
            }
            result[k]={++serial,flags};
        }
        *dst=result;
    }
    if(!world[0] || !world[1] || !world[2])return {};
    Mapping m;
    m.combined=combined;
    bool ambiguousFog=false;
    for(UINT i=0;i<count;++i){
        D3D11_SIGNATURE_PARAMETER_DESC p{};
        if(FAILED(r->GetOutputParameterDesc(i,&p)) || p.Register>=32)return {};
        if(p.SystemValueType==D3D_NAME_POSITION){
            if((output[p.Register][0].flags&(7u<<7))!=(7u<<7))return {};
            continue;
        }
        if(p.SystemValueType!=D3D_NAME_UNDEFINED)continue;
        auto name=std::string(p.SemanticName)+std::to_string(p.SemanticIndex);
        for(auto& c:name)if(c>='a' && c<='z')c=char(c-'a'+'A');
        Vec fields{};
        UINT n=0;
        for(UINT k=0;k<4;++k)if(p.Mask&(1u<<k))fields[n++]=output[p.Register][k];
        auto xy=fields[0].flags&fields[1].flags;
        auto either=fields[0].flags|fields[1].flags;
        if(n>=3 && fields[0].id==world[0] && fields[1].id==world[1] && fields[2].id==world[2]){
            if(!m.world.empty())return {};
            m.world=name;
        }else if(n>=2 && (xy&UV) && !(either&(Light|Color|Position))){
            if(!m.uv.empty())return {};
            m.uv=name;
        }else if(n>=2 && (xy&Light) && !(either&(UV|Color|Position))){
            if(!m.light.empty())return {};
            m.light=name;
        }else if(n==4 && !(fields[3].flags&Color) &&
                 (fields[3].flags&(Distance|Bounded|Uniform))==(Distance|Bounded|Uniform)){
            if(!m.fog.empty())ambiguousFog=true;
            m.fog=name;
        }
    }
    if(ambiguousFog)m.fog.clear();
    if(m.world.empty() || m.uv.empty() || m.light.empty())return {};
    return m;
}
}
