#define DS_TEST
#include "../src/renderer.hpp"
#include <fstream>
#include <map>
#include <set>
#include <iterator>
#include "classic.hpp"
#include "disc.hpp"
int wmain(int argc,wchar_t** argv){
    Ref<Device> device;
    Ref<Context> context;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
                                D3D11_SDK_VERSION,&device,nullptr,&context)))return 2;
    Renderer renderer;
    if(!renderer.init(context.Get()) || !renderer.initNative())return 2;
    bool success=true;
    for(int f=1;f<argc;f++){
        std::ifstream stream(argv[f],std::ios::binary);
        std::string data((std::istreambuf_iterator<char>(stream)),{});
        if(std::wstring_view(argv[f]).find(L"SunMoon.material.bin")!=std::wstring_view::npos){
            if(!testDisc(renderer,data))return 1;
            continue;
        }
        unsigned count[terrain::firstAuto+terrain::maxAuto][4]{},cameras=0;
        std::vector<std::string> izhChecked,checked;
        std::map<int,UINT> inferred;
        std::map<UINT,std::array<unsigned,2>> pixels;
        unsigned izhClocks=0;
        std::set<std::string> horizon;
        unsigned classic[terrain::firstAuto+terrain::maxAuto]{};
        for(size_t pos=0;(pos=data.find("DXBC",pos))!=std::string::npos;pos+=4){
            if(data.size()-pos<32)break;
            UINT len;
            memcpy(&len,data.data()+pos+24,4);
            if(len<32 || len>data.size()-pos)continue;
            auto s=terrain::classify(data.data()+pos,len);
            auto program=std::string_view(data.data()+pos,len);
            if(s.cameraMode && program.find("WPS")!=program.npos && program.find("WNT")!=program.npos &&
               len>4096 && horizon.emplace(data.substr(pos+4,16)).second){
                auto m=s.layout>=terrain::firstAuto?terrain::lookup(s.layout).mapping:terrain::Mapping{};
                printf("Horizon VS %zu world=%s fog=%s clock=%u classic=%d\n",horizon.size(),
                    m.world.c_str(),m.fog.c_str(),s.terrainClock,s.newbClock);
                if(!s.linkage || s.cameraMode!=1 || !m.combined || m.world!="WPS0" ||
                   m.light!="TEXCOORD1" || m.uv!="TEXCOORD0" || m.fog!="COLOR2" ||
                   s.newbClock || !s.terrainClock)
                    success=false;
                else if(!testClassic(renderer,data.data()+pos,len,s.layout,s.terrainClock))success=false;
            }
            if(s.linkage && s.role==CutoutVS){
                if(!inferred.count(s.layout)){
                    auto m=terrain::lookup(s.layout).mapping;
                    printf("Inferred %s world=%s uv=%s light=%s fog=%s\n",m.combined?"combined":"split",
                        m.world.c_str(),m.uv.c_str(),m.light.c_str(),m.fog.c_str());
                }
                inferred[s.layout]=s.linkage;
            }else if(s.linkage)++pixels[s.linkage][s.alphaTest];
            if(s.cameraMode)++cameras;
            if(s.terrainClock && s.layout>=terrain::firstAuto && terrain::lookup(s.layout).izh){
                ++izhClocks;
                auto checksum=data.substr(pos+4,16);
                if(std::find(izhChecked.begin(),izhChecked.end(),checksum)==izhChecked.end()){
                    izhChecked.push_back(checksum);
                    if(!testClassic(renderer,data.data()+pos,len,s.layout,s.terrainClock))success=false;
                }
            }else if(s.terrainClock){
                auto checksum=data.substr(pos+4,16);
                if(std::find(izhChecked.begin(),izhChecked.end(),checksum)==izhChecked.end()){
                    izhChecked.push_back(checksum);
                    printf("Detected terrain clock b0[%u].x (instanced %d)\n",s.terrainClock,s.mask);
                    if(s.linkage && terrain::lookup(s.layout).mapping.world=="COLOR2" && s.terrainClock==24)
                        if(!testClassic(renderer,data.data()+pos,len,s.layout,s.terrainClock))success=false;
                }
            }
            if(s.layout<0)continue;
            if(s.newbClock){
                auto checksum=data.substr(pos+4,16);
                if(std::find(checked.begin(),checked.end(),checksum)==checked.end()){
                    checked.push_back(checksum);
                    ++classic[s.layout];
                    if(!testClassic(renderer,data.data()+pos,len,s.layout,s.newbClock))success=false;
                    auto& replay=renderer.classic[s.layout-terrain::firstAuto][s.newbClock-23];
                    if(!renderer.buildReplay(replay[1],s.layout,true,s.newbClock))success=false;
                }
            }
            if(s.alphaTest)++count[s.layout][3];
            if(s.role)count[s.layout][s.role%2+s.mask]++;
        }
        for(auto [layout,link]:inferred){
            auto pair=pixels[link];
            if(!pair[0] && !pair[1])success=false;
            count[layout][0]+=pair[0]+pair[1];
            count[layout][3]+=pair[1];
        }
        printf("Camera-compatible terrain programs: %u\n",cameras);
        if(izhClocks)printf("IzH clocks %u tested programs %zu\n",izhClocks,izhChecked.size());
        bool pair=cameras>0;
        for(int i=0;i<int(std::size(count));i++){
            auto& c=count[i];
            if(!c[0] && !c[1] && !c[2])continue;
            printf("layout %d: PS %u VS %u instanced VS %u alpha PS %u\n",i,c[0],c[1],c[2],c[3]);
            if(c[0] && (c[1] || c[2])){
                pair=true;
                if(i<terrain::firstAuto)continue;
                if(classic[i]){
                    printf("Newb Classic vertex programs: %u\n",classic[i]);

                    if(classic[i]!=checked.size())success=false;
                }
                auto& replay=renderer.automatic[i-terrain::firstAuto];
                if(c[0]>c[3] && !renderer.buildReplay(replay[0],i,false))success=false;
                if(c[3] && !renderer.buildReplay(replay[1],i,true))success=false;
            }
        }
        if(!pair){fwprintf(stderr,L"No terrain pairs in %ls\n",argv[f]);success=false;}
    }
    return argc<2 || !success;
}
