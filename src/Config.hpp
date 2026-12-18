#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <string>

namespace shadow {

constexpr float kDefaultStrength = 0.42f, kMinStrength = 0.0f, kMaxStrength = 1.0f;
constexpr float kDefaultAzimuth = 90.0f, kMinAzimuth = 0.0f, kMaxAzimuth = 360.0f;
constexpr float kDefaultElevation = 55.0f, kMinElevation = 10.0f, kMaxElevation = 85.0f;
constexpr float kDefaultTilt = 0.0f, kMinTilt = -60.0f, kMaxTilt = 60.0f;
constexpr float kDefaultSkyFade = 0.85f;
constexpr float kDefaultShadowDist = 80.0f, kMinShadowDist = 16.0f, kMaxShadowDist = 192.0f;

struct RuntimeConfig {
    std::atomic<float> strength{kDefaultStrength}, azimuth{kDefaultAzimuth}, elevation{kDefaultElevation}, tilt{kDefaultTilt};
    std::atomic<float> shadowDist{kDefaultShadowDist}, softness{0.85f}, depthBias{0.85f};
    std::atomic<float> skyFade{kDefaultSkyFade};
    std::atomic<float> lightFade{0.8f}, fogFade{1.0f}, fadeStart{0.85f}, tintRed{0.025f}, tintGreen{0.035f}, tintBlue{0.055f};
};

struct FloatSetting {
    const char *key, *title, *description, *category, *section;
    std::atomic<float> RuntimeConfig::*value;
    float initial, minimum, maximum, step;
};
inline constexpr std::array kFloatSettings{
    FloatSetting{"strength", "Shadow darkness", "Higher values make shadows darker. This does not change rendering cost.", "appearance", "shadow_style", &RuntimeConfig::strength, 0.42f, 0.0f, 1.0f, 0.02f},
    FloatSetting{"shadow_distance", "Shadow distance", "How far shadows reach in blocks. Shorter coverage improves detail and can improve FPS.", "quality", "map_detail", &RuntimeConfig::shadowDist, 80.0f, 16.0f, 192.0f, 8.0f},
    FloatSetting{"shadow_softness", "Soft edge width", "Width of soft edges with Smooth filtering. Crisp and Fast soft use their fixed kernels.", "appearance", "shadow_edges", &RuntimeConfig::softness, 0.85f, 0.25f, 3.0f, 0.05f},
    FloatSetting{"depth_bias", "Reduce surface speckles", "Raise if surfaces show shadow speckles. Lower if shadows start too far from objects.", "advanced", "surface_stability", &RuntimeConfig::depthBias, 0.85f, 0.10f, 3.0f, 0.05f},
    FloatSetting{"fade_start", "Start distance fading", "Keep shadows at full strength until this portion of their maximum distance.", "appearance", "shadow_edges", &RuntimeConfig::fadeStart, 0.85f, 0.30f, 0.95f, 0.05f},
    FloatSetting{"light_fade", "Fade near light sources", "Shadows get weaker close to torches, glowstone and other light sources. 0 turns it off.", "appearance", "shadow_style", &RuntimeConfig::lightFade, 0.8f, 0.0f, 1.0f, 0.05f},
    FloatSetting{"cave_fade", "Fade shadows underground", "Shadows get weaker where the terrain has little sky light, such as caves and deep overhangs, so hidden terrain above cannot leave uneven patches. 0 turns it off.", "appearance", "shadow_style", &RuntimeConfig::skyFade, kDefaultSkyFade, 0.0f, 1.0f, 0.05f},
    FloatSetting{"fog_fade", "Fade in fog", "Shadows fade out where the game's fog covers the world, so distant fogged terrain stays flat. 0 turns it off.", "appearance", "shadow_style", &RuntimeConfig::fogFade, 1.0f, 0.0f, 1.0f, 0.05f},
    FloatSetting{"azimuth", "Sun compass direction", "Fixed sun direction, or sunrise direction when following the day cycle.", "lighting", "light_position", &RuntimeConfig::azimuth, 90.0f, 0.0f, 360.0f, 5.0f},
    FloatSetting{"elevation", "Fixed sun height", "Light angle above the horizon when the day cycle is turned off.", "lighting", "light_position", &RuntimeConfig::elevation, 55.0f, 10.0f, 85.0f, 1.0f},
    FloatSetting{"sun_tilt", "Sun path tilt", "Tilt the daily light path toward the north or south.", "lighting", "light_position", &RuntimeConfig::tilt, 0.0f, -60.0f, 60.0f, 1.0f},
    FloatSetting{"tint_red", "Red tint", "Amount of red in the shadow color. Low values keep shadows neutral and dark.", "appearance", "shadow_color", &RuntimeConfig::tintRed, 0.025f, 0.0f, 1.0f, 0.005f},
    FloatSetting{"tint_green", "Green tint", "Amount of green in the shadow color.", "appearance", "shadow_color", &RuntimeConfig::tintGreen, 0.035f, 0.0f, 1.0f, 0.005f},
    FloatSetting{"tint_blue", "Blue tint", "Amount of blue in the shadow color. Increase for a cooler look.", "appearance", "shadow_color", &RuntimeConfig::tintBlue, 0.055f, 0.0f, 1.0f, 0.005f}
};

}
