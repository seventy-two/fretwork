// Drawing the highway (highway.h) in a panel with ImGui.
#pragma once

#include <string>

#include "highway.h"
#include "imgui.h"
#include "theme.h"

namespace fw {

// ViewDraw is what each of the highway's views (strings here, keys in
// pianoview.h, drums in drumview.h) is drawn from, whatever it shows.
struct ViewDraw {
    double now = 0;      // song seconds at the hit line
    double ahead = 2.4;  // song seconds up to the far end
    // A selection: shaded, and when looping, what comes after its end is
    // its start again.
    bool selection = false, looping = false;
    double selA = 0, selB = 0;
    ImFont* label = nullptr;
    float k = 1;  // UI scale
    Theme theme = Theme::Dark;

    // Looped says whether a loop is playing: looping, with a selection
    // long enough to be one.
    bool Looped() const { return looping && selection && selB > selA + 0.05; }
};

// RoundsOf is the times a view draws its notes at: once, or in a loop
// once for each time round that's in view (highway.h).
inline Rounds RoundsOf(const ViewDraw& d) { return LoopRounds(d.Looped(), d.selA, d.selB, d.ahead); }

struct HighwayDraw : ViewDraw {
    const Highway* hw = nullptr;
    std::string title;  // the track's name, top left
    // Fretboard style, as in Rocksmith, in place of a lane per string:
    // the strings across the front, the lowest at the top, and notes
    // coming down their fret's lane at their string's height. The frets
    // shown, between these fret wires (0 the nut).
    bool fretboard = false;
    // Scroll style, as in a classic rhythm game: a flat tab staff, the
    // notes coming in from the right to a still play line on the left.
    bool scroll = false;
    float fretLo = 0, fretHi = 6;
    ImFont* fret = nullptr;
    ImFont* fretLarge = nullptr;  // the same, made at a large size, for numbers near the hit line
    float depth = 4;     // perspective: how much smaller the far end is, 1.5 (gentle) to 10 (steep)
    bool flip = false;
    bool notes = false;  // note names on the notes in place of their frets   // strings the other way: lowest at the bottom of the fretboard, on the right of the lanes, at the top of the scroll
};

void DrawHighway(ImDrawList* dl, ImVec2 pos, ImVec2 size, const HighwayDraw& d);

// LaneColour is a string's colour: from the lowest of six, red, yellow,
// blue, orange, green, purple; a seventh and eighth below them teal and
// pink.
ImVec4 LaneColour(int string, int strings, Theme theme);

}  // namespace fw
