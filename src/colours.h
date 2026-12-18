// The colours picked in the highway views' View lists, in place of the
// defaults: for each string (by its place on the instrument), each hand
// on the piano, and each piece of a drum kit.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "drums.h"
#include "imgui.h"
#include "theme.h"

namespace fw {

// ChosenColours holds a colour per slot as 0xRRGGBB, or -1 for the
// default. Strings are by place: [0] an eighth string, [1] a seventh,
// [2] the lowest of six up to [7] the highest, so a colour stays with
// the same place on every instrument, as the defaults do.
struct ChosenColours {
    int strings[8];
    int hands[2];  // right, left
    int drums[int(Piece::Count)];
    ChosenColours() { Clear(); }
    void Clear() {
        std::fill(std::begin(strings), std::end(strings), -1);
        std::fill(std::begin(hands), std::end(hands), -1);
        std::fill(std::begin(drums), std::end(drums), -1);
    }
};

// Chosen is the colours in use, set from the settings each frame.
inline ChosenColours& Chosen() {
    static ChosenColours c;
    return c;
}

// StringSlot is the slot of a string (1 the lowest) of so many.
inline int StringSlot(int string, int strings) { return std::clamp(string - 1 - std::max(0, strings - 6), -2, 5) + 2; }

// PieceKey is a piece's name in the settings.
inline const char* PieceKey(Piece p) {
    static const char* const names[] = {"kick", "snare", "hihat", "tom1", "tom2", "tom3", "tom4", "floor1", "floor2",
                                        "crash1", "crash2", "ride", "china", "splash", "cowbell", "perc1", "perc2"};
    static_assert(sizeof(names) / sizeof(names[0]) == size_t(Piece::Count), "a name for every piece");
    return names[size_t(p)];
}

// The settings' keys: "string0".."string7", "hand0", "hand1", "drum.snare".
inline std::string StringKey(int slot) { return "string" + std::to_string(slot); }
inline std::string HandKey(int hand) { return "hand" + std::to_string(hand); }
inline std::string DrumColourKey(Piece p) { return std::string("drum.") + PieceKey(p); }

inline std::string HexOf(ImVec4 c) {
    char buf[8];
    auto b = [](float v) { return int(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X", b(c.x), b(c.y), b(c.z));
    return buf;
}

// A preset is a set of string colours, by slot as ChosenColours has them
// (an eighth string, a seventh, then the lowest of six up to the highest);
// the hands and the kit take theirs from it, so each view matches. On
// the light theme they're darkened by `light`, as the defaults are.
struct ColourPreset {
    const char* key;
    const char* name;
    unsigned strings[8];
    float light;
};

// The kinds of preset, as the View lists group them.
struct PresetGroup {
    const char* name;
    std::vector<ColourPreset> presets;
};

inline const std::vector<PresetGroup>& ColourPresets() {
    static const std::vector<PresetGroup> groups = {
        {"Distinct",
         {{"contrast", "High contrast", {0xFF4DD2, 0x00E5FF, 0xFF4D4D, 0xFFE14D, 0x4DA6FF, 0xFF8C1A, 0x33E07A, 0xF2F2F2}, 0.3f},
          // Okabe and Ito's colours, told apart with any colour sight.
          {"colourblind", "Colour-blind safe", {0xBBBBBB, 0x56B4E9, 0xE8702A, 0xF0E442, 0x2C8FD8, 0xE69F00, 0x1DB58A, 0xCC79A7}, 0.25f}}},
        {"Fancy",
         {{"neon", "Neon", {0xFF00E6, 0x00FFC8, 0xFF2E63, 0xFFF338, 0x08F7FE, 0xFF9E00, 0x39FF14, 0xBC13FE}, 0.3f},
          {"sunset", "Sunset", {0x2A3EB1, 0x3D5AFE, 0x6A4CFF, 0xB145E8, 0xFF4F8B, 0xFF7A59, 0xFFB547, 0xFFE680}, 0.25f},
          // Aurora's greens, blues, violets and pinks, neighbours apart.
          {"aurora", "Aurora", {0xFF9AF0, 0x14B8A6, 0x7C5CFF, 0xB8F55A, 0x22D3EE, 0xFF6FD8, 0x3DF2A0, 0x4D8BFF}, 0.3f}}},
        {"Subtle",
         {{"muted", "Muted", {0xC08EAA, 0x7BB0B0, 0xC77A7C, 0xCDB678, 0x7A9CC7, 0xC99A74, 0x85B592, 0xA898C8}, 0.3f},
          {"pastel", "Pastel", {0xF8C8E8, 0xA8E6E6, 0xFFADAD, 0xFFE5A0, 0xA0C4FF, 0xFFC9A0, 0xB5EAB5, 0xD7C0FF}, 0.38f},
          // One soft hue, light and dark by turns so neighbours stand apart.
          {"mono", "Mono", {0x8F86C6, 0xE0DBF3, 0xA99FD8, 0xECE8F8, 0x847AC0, 0xDCD7F1, 0x9E95CE, 0xF6F4FD}, 0.5f}}},
    };
    return groups;
}

inline const ColourPreset* FindPreset(const std::string& key) {
    for (const auto& g : ColourPresets())
        for (const auto& p : g.presets)
            if (key == p.key) return &p;
    return nullptr;
}

// The settings' keys for the preset each view uses: "preset.strings",
// "preset.hands", "preset.drums", holding a preset's key.
enum class ColourSet { Strings, Hands, Drums };
inline std::string PresetKey(ColourSet s) {
    return s == ColourSet::Strings ? "preset.strings" : s == ColourSet::Hands ? "preset.hands" : "preset.drums";
}

// PresetColours is a preset's colours for each slot, as 0xRRGGBB, for the
// theme: strings as they are, the hands the B and D strings' (green and
// blue in the defaults), and the kit made from them all as the default
// kit is from its colours (the kick keeps the theme's accent: -1).
inline ChosenColours PresetColours(const ColourPreset& p, bool lightTheme) {
    auto col = [&](unsigned rgb) {
        ImVec4 v = ColourOf(rgb);
        return lightTheme ? Mixed(v, ImVec4(0, 0, 0, 1), p.light) : v;
    };
    auto pack = [](ImVec4 v) {
        auto b = [](float x) { return int(std::clamp(x, 0.0f, 1.0f) * 255 + 0.5f); };
        return (b(v.x) << 16) | (b(v.y) << 8) | b(v.z);
    };
    ChosenColours c;
    ImVec4 s[8];
    for (int i = 0; i < 8; i++) {
        s[i] = col(p.strings[i]);
        c.strings[i] = pack(s[i]);
    }
    const ImVec4 lowE = s[2], A = s[3], D = s[4], G = s[5], B = s[6], e = s[7], grey(0.68f, 0.71f, 0.77f, 1);
    c.hands[0] = pack(B);
    c.hands[1] = pack(D);
    // Where those two are too alike to tell apart (Mono's shades of one
    // colour), the lightest and darkest strings' instead; the lightest
    // short of white, which would vanish against the white keys.
    auto lum = [](ImVec4 v) { return 0.2126f * v.x + 0.7152f * v.y + 0.0722f * v.z; };
    auto apart = [](ImVec4 a, ImVec4 b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z); };
    if (apart(B, D) < 0.3f) {
        int light = 2, dark = 2;
        for (int i = 2; i < 8; i++) {
            if (lum(s[i]) < 0.88f && (lum(s[light]) >= 0.88f || lum(s[i]) > lum(s[light]))) light = i;
            if (lum(s[i]) < lum(s[dark])) dark = i;
        }
        c.hands[0] = pack(s[light]);
        c.hands[1] = pack(s[dark]);
    }
    auto set = [&](Piece pc, ImVec4 v) { c.drums[int(pc)] = pack(v); };
    set(Piece::Snare, lowE);
    set(Piece::HiHat, A);
    const Piece toms[] = {Piece::Tom1, Piece::Tom2, Piece::Tom3, Piece::Tom4, Piece::Floor1, Piece::Floor2};
    for (int i = 0; i < 6; i++) set(toms[i], Mixed(B, D, float(i) / 5));
    set(Piece::Crash1, G);
    set(Piece::Crash2, Mixed(G, lowE, 0.3f));
    set(Piece::Ride, Mixed(A, G, 0.5f));
    set(Piece::China, Mixed(lowE, G, 0.4f));
    set(Piece::Splash, Mixed(A, ImVec4(1, 1, 1, 1), 0.3f));
    set(Piece::Cowbell, Mixed(G, grey, 0.5f));
    set(Piece::Perc1, e);
    set(Piece::Perc2, Mixed(e, grey, 0.6f));
    return c;
}

// SetChosenColours fills Chosen from the settings: each view's preset,
// then the colours picked one by one over it. A key it doesn't know or a
// colour it can't read is passed over.
inline void SetChosenColours(const std::map<std::string, std::string>& m, bool lightTheme = false) {
    ChosenColours c;
    auto preset = [&](ColourSet set) -> const ColourPreset* {
        auto it = m.find(PresetKey(set));
        return it == m.end() ? nullptr : FindPreset(it->second);
    };
    if (const ColourPreset* p = preset(ColourSet::Strings)) {
        const ChosenColours pc = PresetColours(*p, lightTheme);
        std::copy(std::begin(pc.strings), std::end(pc.strings), c.strings);
    }
    if (const ColourPreset* p = preset(ColourSet::Hands)) {
        const ChosenColours pc = PresetColours(*p, lightTheme);
        std::copy(std::begin(pc.hands), std::end(pc.hands), c.hands);
    }
    if (const ColourPreset* p = preset(ColourSet::Drums)) {
        const ChosenColours pc = PresetColours(*p, lightTheme);
        std::copy(std::begin(pc.drums), std::end(pc.drums), c.drums);
    }
    for (const auto& [key, value] : m) {
        if (value.size() != 7 || value[0] != '#') continue;
        char* end = nullptr;
        long rgb = std::strtol(value.c_str() + 1, &end, 16);
        if (*end) continue;
        for (int i = 0; i < 8; i++)
            if (key == StringKey(i)) c.strings[i] = int(rgb);
        for (int i = 0; i < 2; i++)
            if (key == HandKey(i)) c.hands[i] = int(rgb);
        for (int i = 0; i < int(Piece::Count); i++)
            if (key == DrumColourKey(Piece(i))) c.drums[i] = int(rgb);
    }
    Chosen() = c;
}

}  // namespace fw
