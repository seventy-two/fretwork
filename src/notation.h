// Standard notation's sums: how a pitch is spelt in a key, where it sits
// on a staff, and which accidentals a bar needs shown.
#pragma once

#include <array>
#include <map>

#include "model.h"

namespace fw {

// A written note: a letter (0 C … 6 B), an octave (4 holds middle C) and
// its accidental in semitones (−2 … 2).
struct Spelling {
    int step = 0, octave = 4, alter = 0;
    // Diatonic is the note's number counting letters: octave * 7 + step.
    int Diatonic() const { return octave * 7 + step; }
};

// Spell names a MIDI pitch in a key (−7 flats … 7 sharps). prefer is the
// file's own hint (1 sharp, −1 flat, 0 none) for notes outside the key.
Spelling Spell(int pitch, int key, int prefer = 0);

// StaffLine is where a note sits on a five-line staff, in half spaces up
// from the bottom line (0 the bottom line, 8 the top line).
int StaffLine(const Spelling& s, Clef clef);

// KeyAccidentalLines lists where a key signature's sharps or flats go on a
// staff, in StaffLine units, in the order they're written.
std::vector<int> KeyAccidentalLines(int key, Clef clef);

// KeyAlter is how a key alters a letter: 1 sharp, −1 flat, 0 natural.
int KeyAlter(int key, int step);

// BarAccidentals tracks the accidentals shown so far in a bar, so a note
// shows one only when its alteration differs from what the key and the
// bar have set.
class BarAccidentals {
public:
    explicit BarAccidentals(int key) : key_(key) {}
    // Show says which accidental to draw for s, if any: kNone, or −2 … 2
    // (0 a natural), and remembers it.
    static constexpr int kNone = 99;
    int Show(const Spelling& s);

private:
    int key_;
    std::map<int, int> set_;  // diatonic → alteration in force
};

// WrittenPitch is the pitch a note is written at on a staff (guitars an
// octave above how they sound).
int WrittenPitch(const Staff& st, int sounding);

// DefaultClef is the clef a staff reads best in, from its lowest written
// pitch: bass for basses, treble otherwise.
Clef DefaultClef(const Staff& st);

}  // namespace fw
