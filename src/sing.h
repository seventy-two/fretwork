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

// Lyrics found for a song (on LRCLIB), to use in place of a track's own:
// its words, a line at a time, timed to the record or not.
struct FoundLyrics {
    long long id = 0;     // LRCLIB's
    std::string artist, title, album;
    double duration = 0;  // the record's, in seconds
    bool instrumental = false;
    std::string plain;    // lines of words
    std::string synced;   // the same with "[mm:ss.xx]" before each line, if known
    int track = -1;       // the track they're for
    bool Empty() const { return plain.empty() && synced.empty(); }
};

// Unbracketed is a name without anything in brackets ("(ver 2 by
// someone)", "[Live]") or the spaces round it.
std::string Unbracketed(const std::string& s);

// BestLyrics is which of the lyrics found are the song looked for, best
// first by title, artist, timing and length (the tab's, in seconds, or 0
// if unknown); -1 if none are.
int BestLyrics(const std::vector<FoundLyrics>& found, const std::string& artist, const std::string& title, double seconds);

// LyricLines is found lyrics' lines to sing: from the timed lines if
// there are any (they leave out section names), with blank lines,
// timings and anything in brackets (backing vocals, notes) taken out.
std::vector<std::string> LyricLines(const FoundLyrics& f);

// SplitWord splits a word into its syllables as sung, by the vowel sounds
// in it: "lifetime" as "life" "time", "yesterday," as "yes" "ter" "day,".
// It's a rule of thumb for English, not a dictionary.
std::vector<std::string> SplitWord(const std::string& word);

// SpreadLyrics puts lines of lyrics on notes: one syllable a note, in
// GP's style ("hel-" "lo"), each line on a run of notes that starts and
// ends at a breath where it can, extra notes holding the last syllable
// and lines the notes haven't room for left out. notes is each note's
// start and end in seconds, in order. Gives each note its lyric (empty
// for none) and whether a line starts on it.
void SpreadLyrics(const std::vector<std::string>& lines, const std::vector<std::pair<double, double>>& notes,
                  std::vector<std::string>& lyric, std::vector<bool>& lineStart);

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
    bool lineStart = false;  // of found lyrics: a line starts with it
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
    bool found = false;                   // its lyrics are the ones found, not the tab's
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

// BuildSingChart collects a vocal track's notes and lyrics, in play order:
// the lyrics found, if given for this track, in place of its own.
SingChart BuildSingChart(const Score& score, const Sequence& seq, int track, const FoundLyrics* found = nullptr);

// HasLyrics is whether a track has words of its own: lyrics, or a vocal
// track's text over its notes.
bool HasLyrics(const Track& t);

// LineAt is the line to show at a time: the one being sung, or else the
// next to come (the last after the song's end); -1 if there are none.
int LineAt(const SingChart& c, double sec);

// LineLead is when a line comes up to read: the start of the bar two
// before the one it starts in.
double LineLead(const SingChart& c, int line);

}  // namespace fw
