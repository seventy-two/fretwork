// The piano view: a keyboard part's notes falling onto a keyboard, as in
// Synthesia. Each note is a bar as wide as its key and as long as it's
// held; keys light up in their hand's colour while they sound.
#pragma once

#include <string>

#include "highwayview.h"
#include "imgui.h"
#include "piano.h"
#include "theme.h"

namespace fw {

// PianoDraw's line is the keyboard: `now` is the song there, `ahead` what
// shows from it up to the top.
struct PianoDraw : ViewDraw {
    const PianoRoll* roll = nullptr;
    bool names = false;    // note names on the notes
    bool inverse = false;  // the keys' colours swapped: dark naturals, light sharps
    ImFont* number = nullptr;  // for note names on the notes
};

void DrawPiano(ImDrawList* dl, ImVec2 pos, ImVec2 size, const PianoDraw& d);

// HandColour is the colour a hand's notes are drawn in: green for the
// right (the top staff), blue for the left.
ImVec4 HandColour(int hand, Theme theme);

}  // namespace fw
