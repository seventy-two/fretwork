// Laying a score out: bars measured across every track shown (so bars
// and beats line up between tracks), broken into systems that fit the
// width, each with a row per staff (standard notation, tab or both).
// Pure sums, no drawing, so it's testable and the views and hit tests
// share it.
#pragma once

#include <vector>

#include "model.h"

namespace fw {

// What's shown of a track.
struct ViewTrack {
    int track = 0;
    bool standard = true, tab = true;
};

struct LayoutOptions {
    std::vector<ViewTrack> tracks;
    float width = 1000;  // room for a system
    float scale = 1;     // the zoom times the screen's scale
    bool horizontal = false;  // all bars on one line
};

enum class RowKind { Standard, Tab };

struct Row {
    int track = 0, staff = 0;
    RowKind kind = RowKind::Tab;
    float y = 0;       // the row's top, from the system's top
    float height = 0;  // all of it: lanes, lines and room around them
    float top = 0;     // the first line's y within the row
    float gap = 0;     // between lines
    int lines = 5;
    float Bottom() const { return top + gap * float(lines - 1); }
};

struct BarBox {
    int bar = 0;
    float x = 0, w = 0;  // from the system's left
    float notesX = 0;    // after the clef, key and time signature
    bool clef = false, key = false, time = false;
    int keyCount = 0;     // accidentals in the key signature drawn
    int cancelCount = 0;  // naturals cancelling the old key
    std::vector<int> onsets;  // ticks within the bar beats start on
    std::vector<float> onsetX, onsetW;
    float endX = 0;  // where the bar's last onset leads to

    // XAt is the x of a tick within the bar: onsets' x, in between
    // linearly, and on from the last towards the bar's end.
    float XAt(int rel, int duration) const;
    // OnsetAt is the onset sounding at a tick (−1 before the first).
    int OnsetAt(int rel) const;
    // NearestOnset is the onset nearest an x.
    int NearestOnset(float x) const;
};

struct System {
    int first = 0, last = 0;  // bars [first, last)
    float y = 0, height = 0;
    float header = 0;  // the lane above the first row: sections, tempo, chords
    std::vector<Row> rows;
    std::vector<BarBox> bars;
    float width = 0;
};

struct Layout {
    std::vector<System> systems;
    float width = 0, height = 0;
    float scale = 1;
    std::vector<ViewTrack> tracks;

    // SystemOf is the system holding a bar, or −1.
    int SystemOf(int bar) const;
    const BarBox* Box(int bar) const;
};

Layout LayoutScore(const Score& s, const LayoutOptions& o);

// Sizes shared by the layout and the drawing, before scaling.
namespace size {
constexpr float kStaffGap = 8;   // standard notation, between lines
constexpr float kTabGap = 15;    // tab, between strings
constexpr float kHeaderLane = 17;
constexpr float kEffectLane = 15;
constexpr float kRhythmLane = 28;
constexpr float kSystemGap = 26;
constexpr float kTrackGap = 16;
constexpr float kLeft = 12;      // margin before the first bar
}  // namespace size

}  // namespace fw
