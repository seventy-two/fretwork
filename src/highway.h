// The highway: one track's notes as gems coming down a lane per string
// towards the player, as in Guitar Hero. This builds the gems in play
// order (repeats and jumps followed) with their times, and the
// perspective they're drawn in; highwayview.cpp draws them.
#pragma once

#include <string>
#include <vector>

#include "model.h"
#include "sequence.h"

namespace fw {

struct Gem {
    double sec = 0;     // when it's struck, in song seconds at full speed
    double endSec = 0;  // when it stops, tied notes joined on
    int string = 1;     // 1 is the lowest
    int fret = 0;
    int bar = 0;        // the written bar it's in
    bool chord = false;  // struck together with other notes
    bool grace = false, ghost = false, dead = false, palmMute = false;
    bool harmonic = false;
    std::string text;   // what's written on it: 5, x, <12>, (5)
    std::string label;  // its technique, above it: h, p, /, ↑½, ~, PM, T, tr
};

// A line across the highway: a bar's start (with its number and any
// section) or a beat.
struct HighwayLine {
    double sec = 0;
    int bar = 0;
    bool barStart = false;
    std::string section;
};

struct HighwayChord {
    double sec = 0;
    std::string name;
};

struct Highway {
    int track = -1;
    int strings = 0;
    std::vector<int> tuning;  // open pitches, lowest string first
    std::vector<Gem> gems;    // by time
    std::vector<HighwayLine> lines;  // by time
    std::vector<HighwayChord> chords;
    double longest = 0;  // the longest gem, for finding what's on screen
};

// BuildHighway makes the gems of a track's first staff over a sequence's
// plays. An empty highway for drum tracks.
Highway BuildHighway(const Score& score, const Sequence& seq, int track);

// Perspective is where a point on the highway is drawn: lanes run from
// the hit line at the bottom up into the distance, `ahead` song seconds
// away at the top, where the highway is 1 / (1 + depth) as wide.
struct Perspective {
    float cx = 0;      // the highway's centre line
    float hitY = 0;    // the hit line
    float vanishY = 0; // where the lanes would meet
    float halfW = 0;   // half the highway's width at the hit line
    double ahead = 2;  // song seconds from the hit line to the far end
    float depth = 3;

    // Scale is how big things are t seconds ahead: 1 at the hit line,
    // bigger just past it.
    float Scale(double t) const;
    float Y(double t) const { return vanishY + (hitY - vanishY) * Scale(t); }
    // X is the screen x of a point across the highway: -1 its left edge,
    // 1 its right.
    float X(float across, double t) const { return cx + across * halfW * Scale(t); }
};

// MakePerspective fits a highway into a panel: the hit line `bottom`
// above its foot, the far end at its top.
Perspective MakePerspective(float left, float top, float width, float height, float bottom, double ahead);

// FretWindow is the frets a fretboard highway should show for the notes
// between two times, as fret wires (fret 5 lies between wires 4 and 5):
// at least five frets, a little room either side. False if no fretted
// notes come then.
bool FretWindow(const Highway& h, double from, double to, float& lo, float& hi);

// LaneAcross is the centre of a string's lane, -1…1 across the highway,
// the lowest string on the left.
float LaneAcross(int string, int strings);

}  // namespace fw
