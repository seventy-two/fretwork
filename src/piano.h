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

// A key's place along a keyboard: from x0 up to x1, in pixels.
struct KeySpan {
    float x0 = 0, x1 = 0;
};

// KeyLayout is where each key sits on a keyboard: the white keys side by
// side, the black keys over the joins between them, nudged apart in
// their twos and threes as a real keyboard's are. Every edge is on a
// whole pixel, so keys and the notes above them draw crisp.
struct KeyLayout {
    int lo = 0, hi = -1;         // the keys it holds
    float x0 = 0, x1 = 0;        // the whole keyboard
    float white = 0, black = 0;  // a white key's width (before rounding) and a black key's
    std::vector<KeySpan> keys;   // from lo

    // At is a key's place; a pitch off either end gets the end key's.
    const KeySpan& At(int pitch) const { return keys[size_t((pitch < lo ? lo : pitch > hi ? hi : pitch) - lo)]; }
};

// LayoutKeys lays the keys from lo to hi out from x across width pixels.
KeyLayout LayoutKeys(int lo, int hi, float x, float width);

}  // namespace fw
