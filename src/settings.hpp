#pragma once
#include "Config.hpp"
#include "Sun.hpp"
#include <charconv>
#include <cmath>
#include <sstream>
#include <locale>

struct Settings {
    shadow::RuntimeConfig cfg;
    shadow::SunParams sun;
    bool enabled = true;
    UINT resolution = 1536;
    int preset = 1;
    struct Interface {
        int scale=100, opacity=87, corner=0, margin=10;
    } gui;
    bool sameRenderer(const Settings& other) const {
        if(enabled!=other.enabled || resolution!=other.resolution ||
           sun.dayCycle!=other.sun.dayCycle || sun.moon!=other.sun.moon)return false;
        for(const auto& f:shadow::kFloatSettings)
            if((cfg.*f.value).load()!=(other.cfg.*f.value).load())return false;
        return true;
    }
    static constexpr UINT sizes[] = {1024,1536,2048,3072};
    static constexpr float ranges[] = {56,80,96,128};
    Settings(const Settings& other) { *this=other; }
    Settings& operator=(const Settings& other) {
        enabled=other.enabled; sun=other.sun; resolution=other.resolution; preset=other.preset;
        gui=other.gui;
        for(const auto& f:shadow::kFloatSettings)
            (cfg.*f.value).store((other.cfg.*f.value).load());
        return *this;
    }
    void setPreset(int index) {
        preset=std::clamp(index,0,3);
        resolution=sizes[preset];
        cfg.shadowDist=ranges[preset];
    }
    void syncSun() {
        sun.azimuth=cfg.azimuth;
        sun.elevation=cfg.elevation;
        sun.tilt=cfg.tilt;
    }

    Settings() {
        cfg.strength = .62f;
        cfg.azimuth = sun.azimuth = 90;
        cfg.elevation = sun.elevation = 38;
        cfg.tilt = sun.tilt = 0;
    }
    void readWide(const wchar_t *file) {
        auto number = [&](const char *key, float fallback, float low, float high) {
            char buf[64]{};
            std::wstring wide(key, key + strlen(key));
            wchar_t text[64]{};
            auto n = GetPrivateProfileStringW(L"Shadows", wide.c_str(), L"", text, 64, file);
            for (DWORD i=0; i<n; ++i) buf[i] = char(text[i]);
            float value = 0;
            auto result = std::from_chars(buf, buf+n, value);
            if (result.ec != std::errc{} || result.ptr != buf+n || !std::isfinite(value))
                return fallback;
            return std::clamp(value, low, high);
        };
        enabled = number("enabled",1,0,1) != 0;
        preset = int(number("preset",1,0,3));
        gui.scale=int(number("gui_scale",100,80,140));
        gui.opacity=int(number("gui_opacity",87,40,100));
        gui.corner=int(number("gui_corner",0,0,3));
        gui.margin=int(number("gui_margin",10,0,48));

        resolution = UINT(number("shadow_res",float(sizes[preset]),256,3072));
        for (const auto &s : shadow::kFloatSettings) {
            float initial = s.value == &shadow::RuntimeConfig::shadowDist ? ranges[preset] : (cfg.*s.value).load();
            (cfg.*s.value).store(number(s.key,initial,s.minimum,s.maximum));
        }
        sun.dayCycle = number("day_cycle",1,0,1) != 0;
        sun.moon = number("moon_shadows",1,0,1) != 0;
        syncSun();
    }
    static std::wstring path() {
        wchar_t dir[MAX_PATH]{};
        auto len=GetEnvironmentVariableW(L"LOCALAPPDATA",dir,MAX_PATH);
        if(!len || len>=MAX_PATH) return {};
        return std::wstring(dir)+L"\\DynamicShadows.ini";
    }
    void load() {
        auto file=path();
        if(!file.empty()) readWide(file.c_str());
    }
    bool save(const std::wstring& file) const {
        if(file.empty()) return false;
        auto tmp=file+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out<<"[Shadows]\r\nenabled="<<enabled<<"\r\npreset="<<preset<<"\r\nshadow_res="<<resolution
           <<"\r\nday_cycle="<<sun.dayCycle<<"\r\nmoon_shadows="<<sun.moon<<"\r\n";
        for(const auto& f:shadow::kFloatSettings)
            out<<f.key<<"="<<(cfg.*f.value).load()<<"\r\n";
        out<<"gui_scale="<<gui.scale<<"\r\ngui_opacity="<<gui.opacity
           <<"\r\ngui_corner="<<gui.corner<<"\r\ngui_margin="<<gui.margin<<"\r\n";
        auto data=out.str();
        HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE) return false;
        DWORD written=0;
        bool ok=WriteFile(h,data.data(),DWORD(data.size()),&written,nullptr) && written==data.size();
        CloseHandle(h);
        if(ok && MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(tmp.c_str());
        return false;
    }
    std::string constants() const {
        std::ostringstream o;
        o.imbue(std::locale::classic());
        o << std::fixed;
        for (const auto &s : shadow::kFloatSettings)
            o << "static const float ds_" << s.key << "=" << (cfg.*s.value).load() << ";\n";
        o << "static const float moonGain=" << (sun.moon ? .6 : 0.) << ";\n";
        return o.str();
    }
};
inline Settings settings;

