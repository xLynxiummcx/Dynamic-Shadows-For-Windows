#pragma once
#include <charconv>
#include <array>

namespace terrain {
// Inspect the disassembly already produced at shader creation. Only b0.X
// can be consumed by captureClock. Never sample or read back the GPU here.
inline UINT detectClock(ID3D11ShaderReflection* reflection,std::string_view text,
                        UINT first,UINT jitter=0){
    using View=std::string_view;
    auto number=[](View s,UINT& n){
        if(s.empty())return false;
        auto r=std::from_chars(s.data(),s.data()+s.size(),n);
        return r.ec==std::errc{} && r.ptr==s.data()+s.size();
    };
    auto start=text.find("dcl_constantbuffer CB0[");
    if(start==View::npos)return 0;
    start=text.find('[',start)+1;
    UINT slots=0;
    if(!number(text.substr(start,text.find(']',start)-start),slots) || slots<=first || slots>4096)return 0;
    auto valid=[&](UINT slot){return slot>=first && slot<slots && slot!=jitter;};
    // When names survive compilation, prefer exact built-ins over inference.
    D3D11_SHADER_DESC desc{};
    if(reflection && SUCCEEDED(reflection->GetDesc(&desc))){
        for(UINT i=0;i<desc.BoundResources;++i){
            D3D11_SHADER_INPUT_BIND_DESC binding{};
            if(FAILED(reflection->GetResourceBindingDesc(i,&binding)) ||
               binding.Type!=D3D_SIT_CBUFFER || binding.BindPoint || !binding.Name)continue;
            auto cb=reflection->GetConstantBufferByName(binding.Name);
            D3D11_SHADER_BUFFER_DESC buffer{};
            if(!cb || FAILED(cb->GetDesc(&buffer)))continue;
            UINT named=0;
            for(UINT j=0;j<buffer.Variables;++j){
                auto v=cb->GetVariableByIndex(j);
                D3D11_SHADER_VARIABLE_DESC d{};
                if(!v || FAILED(v->GetDesc(&d)) || !d.Name || !(d.uFlags&D3D_SVF_USED))continue;
                if(_stricmp(d.Name,"BUILTIN_MinecraftTimeOfDay") && _stricmp(d.Name,"GameTimeOfDay")
                    && _stricmp(d.Name,"MinecraftTimeOfDay") && _stricmp(d.Name,"TimeOfDay"))continue;
                D3D11_SHADER_TYPE_DESC type{};
                if(d.StartOffset%16 || !valid(d.StartOffset/16) || named ||
                   FAILED(v->GetType()->GetDesc(&type)) || type.Type!=D3D_SVT_FLOAT)return 0;
                named=d.StartOffset/16;
            }
            if(named)return named;
        }
    }
    if(text.find("6.28318")==View::npos || text.find("sincos ")==View::npos)return 0;
    // Follow scalar moves (including long gaps), fractional part and
    // conversion from turns to radians. Invalidate overwritten lanes.
    struct Value { UINT slot=0; bool wrapped=false,angle=false; };
    std::array<Value,4*128> regs{};
    auto lane=[&](View operand)->int{
        auto dot=operand.find('.');
        UINT reg=0;
        if(operand.empty() || operand[0]!='r' || dot==View::npos ||
           !number(operand.substr(1,dot-1),reg) || reg>=regs.size()/4)return -1;
        return int(reg*4);
    };
    auto source=[&](View arg)->Value{
        if(arg.substr(0,4)=="cb0["){
            auto end=arg.find(']');
            UINT slot=0;
            if(end!=View::npos && arg.substr(end)=="].x" &&
               number(arg.substr(4,end-4),slot) && valid(slot))return {slot};
        }
        int base=lane(arg);
        if(base<0 || arg.find('.')+2!=arg.size())return {};
        auto component=View("xyzw").find(arg.back());
        return component==View::npos?Value{}:regs[base+component];
    };
    auto write=[&](View dst,Value value){
        int base=lane(dst);
        if(base<0)return;
        auto mask=dst.substr(dst.find('.')+1);
        for(char c:mask){
            auto component=View("xyzw").find(c);
            if(component!=View::npos)regs[base+component]=mask.size()==1?value:Value{};
        }
    };
    UINT candidate=0,uses=0;
    while(!text.empty()){
        auto newline=text.find('\n');
        auto line=text.substr(0,newline);
        text.remove_prefix(newline==View::npos?text.size():newline+1);
        auto next=[&](){
            auto pos=line.find_first_not_of(" ,\t\r");
            if(pos==View::npos)return View{};
            line.remove_prefix(pos);
            auto token=line.substr(0,line.find_first_of(" ,\t\r"));
            line.remove_prefix(token.size());
            return token;
        };
        auto op=next();
        if(op=="if_z" || op=="if_nz" || op=="else" || op=="endif" ||
           op=="loop" || op=="endloop" || op=="case" || op=="endswitch"){
            regs.fill(Value{});
            continue;
        }
        auto dst=next(),a=next(),b=next();
        Value out;
        if(op=="sincos"){
            auto input=source(b);
            if(input.slot && input.angle){
                if(candidate && candidate!=input.slot)return 0;
                candidate=input.slot;
                if(dst!="null")uses|=1;
                if(a!="null")uses|=2;
                if(input.wrapped)uses|=4;
            }
            write(a,{});
        }else if(op=="mov")out=source(a);
        else if(op=="frc"){
            out=source(a);
            if(out.angle)out={};
            out.wrapped=true;
        }else if(op=="mul" || op=="mad"){
            auto turn=[](View v){return v=="l(6.283184)" || v=="l(6.283185)" || v=="l(6.283186)";};
            if(turn(a))out=source(b);
            if(turn(b))out=source(a);
            if(out.angle)out={};
            out.angle=true;
        }
        write(dst,out);
    }
    // A single unwrapped sine is also common in vegetation animation.
    return uses>=3?candidate:0;
}
}
