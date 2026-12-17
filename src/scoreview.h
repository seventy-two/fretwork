// Drawing a laid-out score with ImGui: standard notation (Bravura glyphs),
// tab, the furniture over the systems (sections, tempo, repeats, endings,
// jumps), the playing cursor, the selection and the edit caret; and
// finding what's under the mouse.
#pragma once

#include <string>
#include <vector>

#include "imgui.h"
#include "layout.h"

namespace fw {

struct ViewStyle {
    ImU32 bg, text, muted, line, accent, accentSoft, select, warn;
    ImFont* fret = nullptr;   // fret numbers and text
    float fretSize = 12;
    ImFont* label = nullptr;  // small labels: P.M., bar numbers
    float labelSize = 10;
    ImFont* bold = nullptr;   // section names, time signatures on tab
    float boldSize = 12;
    ImFont* music = nullptr;  // Bravura
    float scale = 1;
    float glow = 0;  // how much light the playing line and section names give off: 0 none, 1 full (dark themes)
};

// Where editing is: a beat of a voice, on a string.
struct Caret {
    int track = 0, staff = 0, bar = 0, voice = 0, beat = 0, string = 1;
};

struct ViewState {
    double cursorTick = -1;  // the score's written tick being played, or −1
    bool playing = false;    // the song is running: notes light as they're struck
    // A selection, in written ticks: [selFrom, selTo).
    bool hasSelection = false;
    int selFrom = 0, selTo = 0;
    bool showCaret = false;
    Caret caret;
    float caretDX = 0, caretDY = 0;  // the caret drawn this far from its place, while it glides there
    float caretWait = 0;  // while a typed digit waits for a second one: how much of the wait is left, 1 to 0
    std::vector<bool> badBars;  // bars whose voices don't fill the time signature
    // The x range shown (in layout coordinates): bars outside it aren't drawn.
    float visX0 = -1e9f, visX1 = 1e9f;
};

// DrawSystem draws one system with its top-left at origin.
void DrawSystem(ImDrawList* dl, ImVec2 origin, const Score& s, const Layout& L, int system, const ViewStyle& st,
                const ViewState& vs);

// What's at a point of the layout (relative to the layout's top-left).
struct Hit {
    bool ok = false;
    int system = -1, row = -1;
    int bar = -1, onset = -1;
    int tick = 0;  // the onset's written tick (score-wide)
    int track = 0, staff = 0;
    int string = 0;  // on tab rows, the nearest string
};

Hit HitTest(const Score& s, const Layout& L, ImVec2 p);

// OutByText says how far a bar's notes are from filling it, from the
// difference in ticks (960 to a quarter note): "1/8 over", "1/16 short",
// or nothing when they fit.
std::string OutByText(int ticks);

// BeatAt finds the beat of a voice starting at or covering a tick within
// a bar, or −1.
int BeatAt(const Voice& v, int rel);

}  // namespace fw
