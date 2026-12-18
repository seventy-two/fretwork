// What the app's files (app.cpp and app_*.cpp) share that isn't part of
// the App class: the sizes of the window's bars and a few small helpers.
// Only those files include it.
#pragma once

#include <cctype>
#include <filesystem>
#include <string>

#include "imgui.h"
#include "model.h"

namespace fw {

namespace fs = std::filesystem;

constexpr float kTitleH = 36, kToolbarH = 46, kStatusH = 26, kMixerW = 330;
// How long a typed digit waits for a second one (1 then 2 is fret 12), in seconds.
constexpr double kDigitWait = 0.9;

inline std::string u8(const fs::path& p) {
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

inline std::string lowerExt(const std::string& path) {
    std::string e = u8(fs::u8path(path).extension());
    for (auto& c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

// instrumentName is a General MIDI program's name; "" outside 0–127 (app.cpp).
const char* instrumentName(int program);

// mix4 is a colour a part of the way from a to b.
inline ImVec4 mix4(ImVec4 a, ImVec4 b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

inline ImVec4 trackColour(const Track& t) {
    return ImVec4(float(t.color >> 16 & 255) / 255.0f, float(t.color >> 8 & 255) / 255.0f, float(t.color & 255) / 255.0f, 1);
}

}  // namespace fw
