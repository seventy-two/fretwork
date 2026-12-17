// The piano view's notes: each note of a keyboard part as a key held from
// one time to another, for notes falling onto a keyboard, as Synthesia
// shows them.
#pragma once

#include <vector>

#include "highway.h"
#include "model.h"
#include "sequence.h"

namespace fw {

struct PianoNote {
    double sec = 0, endSec = 0;  // song seconds at full speed, ties joined on
    int pitch = 60;
    int hand = 0;  // the staff it's written on: 0 the top (right hand), 1 the one below (left)
    int bar = 0;
    float velocity = 0.8f;
};

struct PianoRoll {
    int track = -1;
    int hands = 1;  // staves with notes on, up to 2
    std::vector<PianoNote> notes;    // by time
    std::vector<HighwayLine> lines;  // bars and beats, by time
    int lo = 48, hi = 83;            // the keys to show: whole octaves, C to B
    double longest = 0;              // the longest note, for finding what's on screen
};

// IsKeyboard is whether a track is played on keys: a piano, organ or synth
// by its instrument or its name.
bool IsKeyboard(const Track& t);

// BuildPianoRoll collects a track's notes from every staff, in play order.
PianoRoll BuildPianoRoll(const Score& score, const Sequence& seq, int track);

// KeyRange is the keys to show for notes from lo to hi: rounded out to
// whole octaves (C up to B), at least three, kept on the 88 keys.
void KeyRange(int lo, int hi, int& from, int& to);

inline bool IsBlackKey(int pitch) {
    int c = ((pitch % 12) + 12) % 12;
    return c == 1 || c == 3 || c == 6 || c == 8 || c == 10;
}

}  // namespace fw
