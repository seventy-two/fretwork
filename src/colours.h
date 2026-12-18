// The colours picked in the highway views' View lists, in place of the
// defaults: for each string (by its place on the instrument), each hand
// on the piano, and each piece of a drum kit.
#pragma once

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include "drums.h"
#include "imgui.h"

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

inline ImVec4 ColourOf(int rgb) { return ImVec4(float((rgb >> 16) & 255) / 255, float((rgb >> 8) & 255) / 255, float(rgb & 255) / 255, 1); }

// SetChosenColours fills Chosen from the settings; a key it doesn't know
// or a colour it can't read is passed over.
inline void SetChosenColours(const std::map<std::string, std::string>& m) {
    ChosenColours c;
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
