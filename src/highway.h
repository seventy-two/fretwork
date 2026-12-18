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
    bool harmonic = false, vibrato = false, tremolo = false;
    bool tap = false;     // tapped with the picking hand
    bool legato = false;  // not picked: hammered on, pulled off, tapped or slid to
    // The same notes as were struck just before, in the same bar: drawn
    // plain, so a tremolo-picked run or a strummed chord reads as one
    // number and its changes stand out.
    bool repeat = false;
    int slideTo = 0;  // it slides on to the next note on its string: 1 picked again there, 2 not
    // Palm muted: when the mute lets go of its string. That's the next
    // note on the string if it's muted too and soon enough (muteJoins),
    // so a muted run is one stretch; otherwise this note's own end.
    double muteEnd = 0;
    bool muteJoins = false;
    int from = -1;    // the gem on its string it's hammered, pulled or slid from (an index into gems)
    std::string text;    // what's written on it: 5, x, <12>, (5)
    std::string note;    // the same with the note's name for the fret: A, x, <E>, (F#)
    std::string mark;    // how it's reached, beside it: h, p, /, \, T
    std::string detail;  // what's done with it, above it: ↑½, ~, P.M., P.H., tr 7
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

// Where the fretting hand sits from a time on: its first finger's fret
// and how many frets it covers. Open strings and tapped notes don't move
// it.
struct HandPosition {
    double sec = 0;
    int fret = 1;
    int span = 4;
};

struct Highway {
    int track = -1;
    int pair = -1;  // the track joined on below it, if two make one instrument
    int strings = 0;
    std::vector<int> tuning;  // open pitches, lowest string first
    std::vector<Gem> gems;    // by time
    std::vector<HighwayLine> lines;  // by time
    std::vector<HighwayChord> chords;
    std::vector<HandPosition> positions;  // by time
    double longest = 0;  // the longest gem, for finding what's on screen
};

// NoteName is a pitch's name, sharp or flat as asked: C, F#, Bb.
std::string NoteName(int pitch, bool flat);

// FlatTuning says how a tuning's strings are named wherever they're named
// (the toolbar, the highway, its View list), with one kind of accidental
// for the lot: sharps (false) when the lowest string is a C#, F# or G#,
// as in drop tunings, else flats (Eb standard and the like).
bool FlatTuning(const std::vector<int>& tuning);

// BuildHighway makes the gems of a track's first staff over a sequence's
// plays. An empty highway for drum tracks. With a pair (from PairTrack),
// the two tracks are one instrument with a string more.
Highway BuildHighway(const Score& score, const Sequence& seq, int track, int pair = -1);

// PairTrack finds the track that, joined under this one, makes one
// instrument with a string more: tuned as this one moved down a string,
// as an eight-string guitar is split over two seven-string tracks in a
// Guitar Pro 5 file. -1 if there's none. `named` says whether both tracks
// are named as halves of an eight-string ("8 string (high 7)"), when
// joining them is surely wanted.
int PairTrack(const Score& score, int track, bool* named = nullptr);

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
// depth sets how much smaller the far end is (3: a quarter the size).
Perspective MakePerspective(float left, float top, float width, float height, float bottom, double ahead, float depth = 3);

// Camera is the fretboard highway's view, as Rocksmith's: from above the
// neck and a little to one side, looking along the highway and down at
// it. The world it sees is measured in pixels as drawn at its origin:
// x along the neck, y up from the highway's floor, z away into the
// distance.
struct Camera {
    float eye[3] = {0, 0, -1};  // where it is
    float right[3] = {1, 0, 0}, up[3] = {0, 1, 0}, fwd[3] = {0, 0, 1};  // which way it faces
    float focal = 1;       // the lens, in pixels
    float cx = 0, cy = 0;  // the point on screen it looks straight at

    struct Point {
        float x = 0, y = 0;
        float scale = 0;  // pixels to a unit there; 0 for a point beside or behind the camera
    };
    Point Project(float x, float y, float z) const;
    // Away is how far along the highway things over the origin are drawn
    // 1 / (1 + shrink) as big.
    float Away(float shrink) const { return shrink * focal / fwd[2]; }
};

// MakeCamera sets a camera turned `yaw` radians to the left of the
// highway (which brings the right of the neck nearer) and tilted `pitch`
// down, so that the origin is drawn at (ax, ay) at a scale of one and the
// floor runs away to a horizon at horizonY.
Camera MakeCamera(float focal, float yaw, float pitch, float ax, float ay, float horizonY);

// FretWindow is the frets a fretboard highway needs for the notes between
// two times, as fret wires (fret 5 lies between wires 4 and 5): as far
// ahead as fits in a dozen frets, with a little room either side. False
// if no fretted notes come then. With a loop (loopB > loopA), what comes
// after its end is its start again.
bool FretWindow(const Highway& h, double from, double to, float& lo, float& hi, double loopA = 0, double loopB = 0);

// FollowFrets moves the frets shown (lo…hi, at least seven) to take in
// those needed, but leaves them alone while the needed ones are inside
// them and they aren't much too wide, so the neck doesn't sway with every
// note of a run. When it does move it goes a little further than it must,
// the way the notes are going. True if it moved.
bool FollowFrets(float needLo, float needHi, float& lo, float& hi);

// LookAhead is how many song seconds to show ahead of `now`: `base`,
// less (down to 0.6 of it) where notes come so thick that they'd pile up,
// which spreads them out. It looks a little way either side of the view,
// so it holds steady through a run and its short gaps; in a loop
// (loopB > loopA), no further than the loop.
double LookAhead(const Highway& h, double now, double base, double loopA = 0, double loopB = 0);

// Rounds is the times a highway view draws its notes at. In a loop, what
// comes after the loop's end is its start again, so the notes in it are
// drawn once for each time round that's in view: at their own time, and a
// loop's length later for each round after (offsets; the first is 0).
// With a rest between rounds (`gap` song seconds), each round is that
// much later again, and through the rest the view's time is short of the
// loop's start by what's left of it. With no loop there's the one round,
// of everything.
struct Rounds {
    std::vector<double> offsets{0};
    bool loop = false;
    double a = 0, b = 0;  // the loop, in song seconds
    // Has says whether a time is in what's played: any is, with no loop.
    bool Has(double sec) const { return !loop || (sec >= a - 1e-6 && sec < b - 1e-6); }
};

// kMaxRounds is the most times a loop is drawn in one view, however
// short it is.
constexpr int kMaxRounds = 16;

// LoopRounds is the rounds for a view that shows `ahead` song seconds,
// with the loop from a to b if `loop`, and `gap` seconds' rest between
// its rounds.
Rounds LoopRounds(bool loop, double a, double b, double ahead, double gap = 0);

// PositionAt is the hand position at a time (an index into positions),
// -1 before the first.
int PositionAt(const Highway& h, double sec);

// NextGem is the first gem struck at or after a time, or null.
const Gem* NextGem(const Highway& h, double sec);

// BarsBetween counts the bar lines after `from` up to `to`.
int BarsBetween(const Highway& h, double from, double to);

// LaneAcross is the centre of a string's lane, -1…1 across the highway,
// the lowest string on the left.
float LaneAcross(int string, int strings);

}  // namespace fw
