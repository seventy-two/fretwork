// The piano view: a keyboard part's notes falling onto a keyboard, as in
// Synthesia. Each note is a bar as wide as its key and as long as it's
// held; keys light up in their hand's colour while they sound.
#pragma once

#include <string>

#include "imgui.h"
#include "piano.h"
#include "theme.h"

namespace fw {

struct PianoDraw {
    const PianoRoll* roll = nullptr;
    double now = 0;      // song seconds at the keyboard
    double ahead = 2.4;  // song seconds from the keyboard up to the top
    bool selection = false, looping = false;  // as HighwayDraw
    double selA = 0, selB = 0;
    bool names = false;    // note names on the notes
    bool inverse = false;  // the keys' colours swapped: dark naturals, light sharps
    ImFont* label = nullptr;
    ImFont* number = nullptr;  // for note names on the notes
    float k = 1;
    Theme theme = Theme::Dark;
};

void DrawPiano(ImDrawList* dl, ImVec2 pos, ImVec2 size, const PianoDraw& d);

// HandColour is the colour a hand's notes are drawn in: green for the
// right (the top staff), blue for the left.
ImVec4 HandColour(int hand, Theme theme);

}  // namespace fw
