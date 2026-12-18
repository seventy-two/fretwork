// The drum view: a drum track's notes falling in a lane for each piece of
// the kit, onto a line across the top of the kit itself, drawn as the
// drummer sees it from the seat. Every lane ends at the one line so that
// notes struck together come down side by side; the piece under a lane
// answers when its note lands. The kick has no lane: its notes are bars
// right across, as rhythm games have them, with a block at each end in
// a narrow column of its own (at one end only, the foot's, on a kit with
// two pedals).
#pragma once

#include "drums.h"
#include "imgui.h"
#include "theme.h"

namespace fw {

struct DrumDraw {
    const DrumChart* chart = nullptr;
    double now = 0;      // song seconds at the line
    double ahead = 2.4;  // song seconds from the line up to the top
    double speed = 1;    // song seconds to a second of the clock: what a struck piece does runs by the clock, however slowly the song is played
    bool selection = false, looping = false;  // as HighwayDraw
    double selA = 0, selB = 0;
    bool names = false;  // each piece's name on its notes
    bool splitKick = false;  // a double kick's notes in two halves, one a foot
    float spread = 1;        // the kit wider (above 1) or narrower than it fits: see LayOutDrums
    ImFont* label = nullptr;
    ImFont* number = nullptr;  // for the pieces' names
    float k = 1;
    Theme theme = Theme::Dark;
};

void DrawDrums(ImDrawList* dl, ImVec2 pos, ImVec2 size, const DrumDraw& d);

// PieceColour is the colour a piece's notes are drawn in: the snare red,
// cymbals from yellow to orange, toms from green down to blue, the kick
// the theme's accent.
ImVec4 PieceColour(Piece p, Theme theme);

}  // namespace fw
