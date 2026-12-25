#pragma once
#include "settings.hpp"
#include <windowsx.h>

// Only the panel thread edits draft. The render thread consumes complete
// snapshots between frames, never while the game is submitting terrain.
namespace panel {
inline std::mutex gate;
inline std::atomic_bool packActive{};
inline Settings committed, pending;
inline std::atomic<int> state{0}; // 1 queued, 2 applied, -1 save failure, -2 GPU failure
enum class Status { Waiting, Sky, Clock, Fixed, Off, NoSky, SetupFailed, Dx12, NoPass };
inline std::atomic<Status> source{Status::Waiting};
inline Status detect(const Settings& config, const Renderer* renderer){
    if(!config.enabled)return Status::Off;
    if(renderer && renderer->attempted && !renderer->nativeReady)return Status::SetupFailed;
    if(!renderer || renderer->terrainAge>=3)return Status::Waiting;
    if(!config.sun.dayCycle)return Status::Fixed;
    if(renderer->clockAge<3)return Status::Clock;
    return renderer->skyAge<3 ? Status::Sky : Status::NoSky;
}
inline const char* statusText(Status status){
    switch(status){
        case Status::Sky: return "Terrain detected  /  Sky tracking";
        case Status::Clock: return "Terrain detected  /  Sky clock";
        case Status::Fixed: return "Terrain detected  /  Fixed light";
        case Status::Off: return "Shadows off";
        case Status::NoSky: return "Terrain detected  /  No recent sky";
        case Status::SetupFailed: return "Shadow setup failed";
        case Status::Dx12: return "D3D12 device unavailable";
        case Status::NoPass: return "Terrain detected  /  No shadow pass";
        default: return "Waiting for terrain";
    }
}
inline HINSTANCE module;
constexpr int width=280, height=278;
constexpr COLORREF bg=RGB(10,10,10), card=RGB(33,33,33), line=RGB(82,82,82);
constexpr COLORREF ink=RGB(255,255,255), muted=RGB(198,198,198);
struct Row {const char* name; int field;};
constexpr Row rows[5][6]={
    {{"Shadows",-1},{"Quality",-2},{"Resolution",-3},{"Distance",1},{"Softness",2},{"Depth bias",3}},
    {{"Day cycle",-4},{"Moon shadows",-5},{"Heading",8},{"Elevation",9},{"Path tilt",10},{nullptr,0}},
    {{"Darkness",0},{"Red tint",11},{"Green tint",12},{"Blue tint",13},{nullptr,0},{nullptr,0}},
    {{"Fade start",4},{"Near lights",5},{"Underground",6},{"In fog",7},{nullptr,0},{nullptr,0}},
    {{"Size",-6},{"Opacity",-7},{"Position",-8},{"Edge gap",-9}}
};
constexpr const char* tabs[]={"Quality","Lighting","Color","Fading","GUI"};
constexpr const char* levels[]={"Fast","Balanced","High","Ultra"};
constexpr int presetX[]={65,105,177,222,270};
constexpr int count[]={6,5,4,4,4};
constexpr int first=68, step=27, trackX=114, trackW=100;
constexpr const char* corners[]={"Top left","Top right","Bottom left","Bottom right"};
struct Control { int Settings::Interface::*field; int low,high,step; };
constexpr Control controls[]={
    {&Settings::Interface::scale,80,140,5},{&Settings::Interface::opacity,40,100,1},
    {&Settings::Interface::corner,0,3,1},{&Settings::Interface::margin,0,48,1}
};
struct Panel {
    Settings draft;
    int tab=0, cursor=0, dragging=-1, hover=-1;
    bool dirty=false;
    HWND window=nullptr;
    int w=width,h=height;
    void repaint(){if(window) InvalidateRect(window,nullptr,FALSE);}
    void arrange(HWND game,bool show=false){
        if(!window || !game)return;
        RECT r{};
        GetClientRect(game,&r);
        MapWindowPoints(game,nullptr,reinterpret_cast<POINT*>(&r),2);
        MONITORINFO mi{sizeof mi};
        if(!GetMonitorInfoW(MonitorFromWindow(game,MONITOR_DEFAULTTONEAREST),&mi))return;
        RECT a=mi.rcWork;
        const auto& g=draft.gui;
        float dpi=GetDpiForWindow(game)/96.f;
        float scale=std::min({dpi*g.scale/100.f,(a.bottom-a.top)/float(height),(a.right-a.left)/float(width)});
        w=std::max(1,int(width*scale));h=std::max(1,int(height*scale));
        int gap=int(g.margin*dpi);
        int x=g.corner&1?r.right-w-gap:r.left+gap;
        int y=g.corner&2?r.bottom-h-gap:r.top+gap;
        SetLayeredWindowAttributes(window,0,BYTE((g.opacity*255+50)/100),LWA_ALPHA);
        SetWindowPos(window,HWND_TOP,std::clamp(x,int(a.left),int(a.right)-w),
                     std::clamp(y,int(a.top),int(a.bottom)-h),w,h,show?SWP_SHOWWINDOW:SWP_NOACTIVATE);
        repaint();
    }
    void preview(){if(window)arrange(GetWindow(window,GW_OWNER));}
    void changed(){dirty=true;repaint();}
    void stopDrag(){
        bool resize=tab==4 && dragging>=0;
        dragging=-1;
        if(window && GetCapture()==window)ReleaseCapture();
        if(resize)preview();
    }
    void hide(){stopDrag();ShowWindow(window,SW_HIDE);}
    void select(int page){stopDrag();tab=(page+5)%5;cursor=0;hover=-1;repaint();}
    bool available(int id) const {
        if(id==9) return !draft.sun.dayCycle;
        if(id==-5 || id==10) return draft.sun.dayCycle;
        return true;
    }
    void adjust(int row,int delta,int x=-1) {
        int id=rows[tab][row].field;
        if(!available(id) || state==1) return;
        if(delta==0)x=std::max(0,x);
        float t=std::clamp((x-trackX)/float(trackW),0.f,1.f);
        if(id<=-6){
            auto c=controls[-6-id];
            int& value=draft.gui.*c.field;
            if(id==-8){
                int dir=x<0?delta:(x<190?-1:1);
                value=(value+4+dir)%4;
            }else{
                int v=x<0?value+delta*c.step:c.low+int(std::round(t*(c.high-c.low)/c.step))*c.step;
                value=std::clamp(v,c.low,c.high);
            }
            if(dragging<0)preview();
            else if(window && id==-7)SetLayeredWindowAttributes(window,0,BYTE((value*255+50)/100),LWA_ALPHA);
        }
        else if(id==-1) draft.enabled=!draft.enabled;
        else if(id==-4) draft.sun.dayCycle=!draft.sun.dayCycle;
        else if(id==-5) draft.sun.moon=!draft.sun.moon;
        else if(id==-2) draft.setPreset(x<0 ? draft.preset+delta :
            int(std::upper_bound(std::begin(presetX),std::end(presetX),x)-presetX)-1);
        else if(id==-3) {
            int v=x<0 ? int(draft.resolution)+delta*256 : 256+int(std::round(11*t))*256;
            draft.resolution=UINT(std::clamp(v,256,3072));
        } else {
            const auto& f=shadow::kFloatSettings[id];
            auto& value=draft.cfg.*f.value;
            float v=x<0 ? value.load()+delta*f.step :
                f.minimum+std::round(t*(f.maximum-f.minimum)/f.step)*f.step;
            value=std::clamp(v,f.minimum,f.maximum);
            draft.syncSun();
        }
        changed();
    }
    void reset(){if(state!=1){if(tab==4)draft.gui={};else draft=Settings{};preview();changed();}}
    void apply(){
        if(source==Status::Dx12)return;
        std::lock_guard guard(gate);
        if(state==1) return;
        pending=draft;
        state=1;
        dirty=false;
        repaint();
    }
    void key(int vk){
        if(vk==VK_ESCAPE || vk==VK_F8){hide();return;}
        if(vk==VK_TAB) select(tab+((GetKeyState(VK_SHIFT)&0x8000)?-1:1));
        if(vk==VK_UP || vk==VK_DOWN){
            cursor=(cursor+count[tab]+(vk==VK_UP?-1:1))%count[tab];repaint();
        }
        if(vk==VK_LEFT || vk==VK_RIGHT || vk==VK_SPACE) adjust(cursor,vk==VK_LEFT?-1:1);
        if(vk==VK_RETURN) apply();
    }
    void click(int x,int y){
        if(y<41){
            if(x>=248) hide();
            else if(window) SendMessageW(window,WM_NCLBUTTONDOWN,HTCAPTION,0);
            return;
        }
        if(y>=41 && y<65 && x>=10 && x<270){select((x-10)/52);return;}
        if(y>=240 && y<270){
            if(x>=10 && x<62) reset();
            if(x>=181 && x<270) apply();
            return;
        }
        if(y<first || y>=first+step*count[tab] || x<10 || x>=270)return;
        cursor=(y-first)/step;
        int id=rows[tab][cursor].field;
        repaint();
        if(!available(id) || state==1)return;
        if(id==-2 && x<presetX[0])return;
        if(id==-8 && x<trackX)return;
        if(id>=0 || id==-3 || id==-6 || id==-7 || id==-9){
            if(x<trackX-7 || x>trackX+trackW+7)return;
            dragging=cursor;
            if(window)SetCapture(window);
        }
        adjust(cursor,1,x);
    }
    void paint(HDC dc) {
        auto box=[&](int x,int y,int dx,int dy,COLORREF color,int radius=0){
            HBRUSH brush=CreateSolidBrush(color);
            RECT r{x,y,x+dx,y+dy};
            if(radius){
                auto old=SelectObject(dc,brush);
                auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
                RoundRect(dc,x,y,x+dx,y+dy,radius,radius);
                SelectObject(dc,pen);SelectObject(dc,old);
            }else FillRect(dc,&r,brush);
            DeleteObject(brush);
        };
        SetBkMode(dc,TRANSPARENT);
        auto label=[&](int x,int y,int dx,const char* text,COLORREF color=ink,int size=16,int weight=500,UINT align=DT_LEFT){
            HFONT f=CreateFontW(-size,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,
                                ANTIALIASED_QUALITY,0,L"Segoe UI");
            auto old=SelectObject(dc,f);
            SetTextColor(dc,color);
            RECT r{x,y,x+dx,y+size+9};
            DrawTextA(dc,text,-1,&r,align|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
            SelectObject(dc,old);DeleteObject(f);
        };
        box(0,0,width,height,bg);
        // A split disc marks the light and shadow halves of the title.
        box(12,11,18,18,ink,18);
        box(21,11,9,18,bg);
        box(23,13,2,14,muted);
        box(27,16,2,8,muted);
        label(38,1,200,"Dynamic Shadows",ink,15,600);
        label(38,18,208,statusText(source.load()),muted,11,400);
        auto pen=SelectObject(dc,GetStockObject(WHITE_PEN));
        MoveToEx(dc,256,16,nullptr);LineTo(dc,265,25);
        MoveToEx(dc,264,16,nullptr);LineTo(dc,255,25);
        SelectObject(dc,pen);
        box(10,63,260,1,line);
        for(int i=0;i<5;i++){
            int x=10+52*i;
            label(x,40,52,tabs[i],i==tab?ink:muted,12,i==tab?600:400,DT_CENTER);
            if(i==tab)box(x+5,62,42,2,ink);
        }
        for(int i=0;i<count[tab];i++){
            int y=first+step*i;
            auto r=rows[tab][i];
            bool enabled=available(r.field);
            if(i==cursor||i==hover)box(7,y,266,26,card,8);
            label(12,y+2,r.field==-2?52:98,r.name,enabled?ink:muted,12,400);
            if(r.field==-2){
                for(int j=0;j<4;j++){
                    int x=presetX[j], span=presetX[j+1]-x-2;
                    bool active=draft.preset==j;
                    if(active)box(x,y+3,span,20,ink,6);
                    label(x,y+2,span,levels[j],active?bg:muted,12,active?600:400,DT_CENTER);
                }
            }else if(r.field==-8){
                label(114,y+2,20,"<",ink,13,600,DT_CENTER);
                label(134,y+2,114,corners[draft.gui.corner],ink,12,400,DT_CENTER);
                label(248,y+2,20,">",ink,13,600,DT_CENTER);
            }else if(r.field<0 && r.field>=-5 && r.field!=-3){
                bool on=r.field==-1?draft.enabled:r.field==-4?draft.sun.dayCycle:draft.sun.moon;
                box(240,y+6,28,15,on&&enabled?ink:line,16);
                box(on?255:242,y+8,11,11,on&&enabled?bg:muted,12);
            }else{
                float t;
                char buf[32];
                if(r.field<=-6){
                    auto c=controls[-6-r.field];
                    int v=draft.gui.*c.field;
                    t=float(v-c.low)/(c.high-c.low);
                    sprintf_s(buf,r.field==-9?"%d px":"%d%%",v);
                }else if(r.field==-3){
                    t=(draft.resolution-256)/2816.f;
                    sprintf_s(buf,"%u",draft.resolution);
                }else{
                    const auto& f=shadow::kFloatSettings[r.field];
                    float v=(draft.cfg.*f.value).load();
                    t=(v-f.minimum)/(f.maximum-f.minimum);
                    if(r.field==1)sprintf_s(buf,"%.0f blk",v);
                    else if(r.field>=8 && r.field<=10)sprintf_s(buf,"%.0f deg",v);
                    else sprintf_s(buf,r.field>=11?"%.3f":"%.2f",v);
                }
                int fill=int(trackW*t);
                box(trackX,y+12,trackW,2,line);
                box(trackX,y+12,fill,2,enabled?ink:line);
                box(trackX+fill-5,y+8,10,10,enabled?ink:muted,10);
                label(220,y+2,48,buf,enabled?ink:muted,12,400,DT_RIGHT);
            }
        }
        if(tab==1)label(12,205,256,"Turn off Day cycle to adjust elevation.",muted,11,400);
        if(tab==2)label(12,186,256,"Set all channels to zero for neutral shadows.",muted,11,400);
        if(tab==3)label(12,186,256,"Higher values fade shadows more.",muted,11,400);
        if(tab==4){
            label(12,184,256,"Release the slider to preview the size.",muted,11,400);
            label(12,201,256,"Reset here restores only the panel.",muted,11,400);
        }
        box(10,233,260,1,line);
        box(10,240,52,30,card,8);
        label(10,244,52,"Reset",ink,12,400,DT_CENTER);
        const int status=state.load();
        const char* message=dirty?"Unsaved":status==1?"Applying...":status==2?"Saved":
            status==-1?"Save failed":status==-2?"GPU setup failed":packActive?"Pack overrides":"F8 to close";
        label(62,244,119,message,muted,12,400,DT_CENTER);
        box(181,240,89,30,status==1||source==Status::Dx12?muted:ink,8);
        label(181,244,89,"Apply & save",bg,12,600,DT_CENTER);
    }
};

inline Panel ui;
inline LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    int x=GET_X_LPARAM(lp)*width/ui.w, y=GET_Y_LPARAM(lp)*height/ui.h;
    switch(msg){
        case WM_CLOSE: ui.hide();return 0;
        case WM_ERASEBKGND:return 1;
        case WM_CAPTURECHANGED:ui.dragging=-1;return 0;
        case WM_LBUTTONDOWN: ui.click(x,y);return 0;
        case WM_LBUTTONUP: ui.stopDrag();return 0;
        case WM_MOUSEMOVE:{
            if(ui.dragging>=0){ui.adjust(ui.dragging,0,x);return 0;}
            int row=y<first?-1:(y-first)/step;
            if(row!=ui.hover){ui.hover=row;ui.repaint();}
            return 0;
        }
        case WM_KEYDOWN:
            if(wp!=VK_F8)ui.key(int(wp));
            return 0;
        case WM_PAINT:{
            PAINTSTRUCT ps;
            auto dc=BeginPaint(hwnd,&ps);
            auto mem=CreateCompatibleDC(dc);
            auto bitmap=CreateCompatibleBitmap(dc,width,height);
            auto old=SelectObject(mem,bitmap);
            ui.paint(mem);
            SetStretchBltMode(dc,HALFTONE);
            SetBrushOrgEx(dc,0,0,nullptr);
            StretchBlt(dc,0,0,ui.w,ui.h,mem,0,0,width,height,SRCCOPY);
            SelectObject(mem,old);DeleteObject(bitmap);DeleteDC(mem);
            EndPaint(hwnd,&ps);return 0;
        }
        case WM_TIMER:{
            static bool down=false;
            bool key=(GetAsyncKeyState(VK_F8)&0x8000)!=0;
            HWND fg=GetForegroundWindow();
            DWORD pid=0;
            GetWindowThreadProcessId(fg,&pid);
            bool game=pid==GetCurrentProcessId();
            if(key && !down && game){
                if(IsWindowVisible(hwnd)) {
                    ui.hide();
                } else if(fg && fg!=hwnd){
                    SetWindowLongPtrW(hwnd,GWLP_HWNDPARENT,reinterpret_cast<LONG_PTR>(fg));
                    ui.arrange(fg,true);
                    SetForegroundWindow(hwnd);
                    ui.repaint();
                }
            }
            down=key;
            static int status=0;
            static Status light=Status::Waiting;
            static bool pack=false;
            if(status!=state || light!=source || pack!=packActive){
                pack=packActive;
                status=state.load();light=source.load();ui.repaint();
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
inline DWORD WINAPI run(void*){
    WNDCLASSW wc{};
    wc.lpfnWndProc=proc;wc.hInstance=module;wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    wc.lpszClassName=L"DynamicShadows.Settings.14";
    if(!RegisterClassW(&wc))return 1;
    ui.draft=committed;
    ui.window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_LAYERED,wc.lpszClassName,L"Dynamic Shadows",
                             WS_POPUP,0,0,width,height,nullptr,nullptr,module,nullptr);
    if(!ui.window)return 1;
    if(!SetTimer(ui.window,1,30,nullptr))return 1;
    logmsg("Settings panel ready (F8)");
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    return 0;
}
} // namespace panel
