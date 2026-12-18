// The sing view's notes: a vocal part as pitches held over time, each with
// the syllable sung on it, and the lyrics gathered into lines to read
// along, as SingStar shows them.
#pragma once

#include <string>
#include <vector>

#include "highway.h"
#include "model.h"
#include "sequence.h"

namespace fw {

struct SingNote {
    double sec = 0, endSec = 0;  // song seconds at full speed, ties joined on
    int pitch = 60;
    int bar = 0;
    int line = -1;     // the lyric line it's in (an index into SingChart::lines)
    int syllable = -1; // the syllable sung on it or carried on through it, if any
};

// A syllable of the lyrics, from the note it's sung on to where the next
// one starts or its line ends: a syllable held over several notes (a run
// sung on one vowel) lasts over them all.
struct SingSyllable {
    std::string text;  // as written, without a hyphen
    bool joined = false;  // the next syllable is the same word's: no space between
    double sec = 0, endSec = 0;
};

// A line of lyrics to read at once: its syllables in order, or for a
// track with its words written as text over the notes, that text alone.
struct SingLine {
    double sec = 0, endSec = 0;  // from its first note to its last note's end
    int first = 0, count = 0;    // its syllables
    std::string text;            // the words of a text line; empty for syllables
};

struct SingChart {
    int track = -1;
    std::vector<SingNote> notes;          // by time
    std::vector<SingSyllable> syllables;  // by time
    std::vector<SingLine> lines;          // by time
    std::vector<HighwayLine> bars;        // bars and beats, by time
    int lo = 57, hi = 69;                 // the lowest and highest pitch sung
    double longest = 0;                   // the longest note, for finding what's on screen
};

// IsVocal is whether a track is sung: a voice by its name or instrument,
// or a single line of notes carrying the lyrics that isn't named for a
// guitar or bass.
bool IsVocal(const Track& t);

// BuildSingChart collects a vocal track's notes and lyrics, in play order.
SingChart BuildSingChart(const Score& score, const Sequence& seq, int track);

// LineAt is the line to show at a time: the one being sung, or else the
// next to come (the last after the song's end); -1 if there are none.
int LineAt(const SingChart& c, double sec);

}  // namespace fw
