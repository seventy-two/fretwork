// Fingering: giving notes that come as pitches only (a MIDI file's, a
// keyboard staff's) a string and a fret. Fretted instruments get one a
// player could use, the hand kept in one position where it can be; staves
// with no strings of their own get a pretend tuning, only so that every
// note has a place like any other.
#pragma once

#include <functional>
#include <vector>

#include "model.h"

namespace fw {

// FingerPitched puts the notes of a staff whose tab isn't shown on its
// (pretend) tuning: in each beat the highest note on the highest free
// string it fits, and so on down. pitchOf gives a note's MIDI pitch, or
// -1 to leave it alone. A note out of the tuning's range goes on the
// nearest string at whatever fret makes its pitch.
void FingerPitched(Staff& st, const std::function<int(const Note&)>& pitchOf);

// A chord to finger: the pitches struck together at a tick, and the tick
// each rings to (so the next chord can leave a ringing string alone).
struct FretChord {
    int tick = 0;
    std::vector<int> pitches;
    std::vector<int> ends;  // per pitch; may be empty
};

// Where a note is played: string 1 is the lowest. String 0 means it
// couldn't be played with the rest of its chord, and is left out.
struct FretPlace {
    int string = 0, fret = 0;
};

// FingerFretted fingers chords in order on a tuning (top string first, as
// Staff::tuning): each chord's notes on different strings, the lower note
// on the lower string, within a hand's reach, and the hand moved as little
// as possible from chord to chord, low positions preferred. The result has
// a place per pitch of each chord.
std::vector<std::vector<FretPlace>> FingerFretted(const std::vector<int>& tuning, const std::vector<FretChord>& chords);

// FrettedTuning is the standard tuning that reaches down to a pitch: a
// guitar's six strings (a seventh and eighth added below if needed) or a
// bass's four (a fifth added). Lower still, the bottom string is tuned
// down to the pitch.
std::vector<int> FrettedTuning(bool bass, int lowest);

}  // namespace fw
