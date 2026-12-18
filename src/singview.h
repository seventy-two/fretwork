// The sing view: a vocal part's notes scrolling past a line as bars at
// their pitch, as long as they're held, with the lyrics underneath a line
// at a time, each syllable lighting up as it's sung, as SingStar shows
// them.
#pragma once

#include "highwayview.h"
#include "imgui.h"
#include "sing.h"
#include "theme.h"

namespace fw {

// SingDraw's line is where the song is now: `ahead` is what shows from it
// to the right; a little of what's been sung stays to its left.
struct SingDraw : ViewDraw {
    const SingChart* chart = nullptr;
    bool names = false;          // note names on the notes
    ImFont* lyric = nullptr;     // the lyrics, large
    ImFont* number = nullptr;    // note names
};

void DrawSing(ImDrawList* dl, ImVec2 pos, ImVec2 size, const SingDraw& d);

// VoiceColour is the colour the notes are drawn in.
ImVec4 VoiceColour(Theme theme);

}  // namespace fw
