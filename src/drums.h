// The drum view's notes: a drum track's hits in play order, each on a
// piece of a kit that has only the pieces the track uses, for notes
// falling onto a drum kit. drumview.cpp draws them.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "highway.h"
#include "model.h"
#include "sequence.h"

namespace fw {

// The pieces a kit can have. Each stands for the General MIDI drums that
// are played on it: the hi-hat for closed, open and pedal, the ride for
// its bow and bell, the snare for its head and a side stick. Perc1 is
// whatever's shaken or rung (tambourine, shaker, triangle), Perc2 what's
// struck by hand or is wood (claps, congas, blocks).
enum class Piece : uint8_t { Kick, Snare, HiHat, Tom1, Tom2, Tom3, Tom4, Floor1, Floor2, Crash1, Crash2, Ride, China, Splash, Cowbell, Perc1, Perc2, Count };

inline bool IsCymbal(Piece p) {
    return p == Piece::HiHat || p == Piece::Crash1 || p == Piece::Crash2 || p == Piece::Ride || p == Piece::China || p == Piece::Splash;
}
inline bool IsTom(Piece p) { return p >= Piece::Tom1 && p <= Piece::Floor2; }

// How a piece is struck, where there's more than one way.
enum class Strike : uint8_t {
    Normal,
    Open,   // an open hi-hat
    Pedal,  // the hi-hat closed with the foot
    Bell,   // the ride's bell
    Rim,    // a side stick on the snare
};

struct KitPiece {
    Piece piece = Piece::Snare;
    int column = -1;    // its lane, 0 the leftmost; -1 for the kick, which has none (its notes go right across)
    float x = 0;        // its centre across the kit, in lanes: column + 0.5; the kick's is a whole or half lane, under the middle lanes
    std::string label;  // short, for the lane: HH, SN, T1
};

// A kit: the pieces a track plays, as the drummer sees them, the hi-hat
// on the left unless it's left-handed.
struct DrumKit {
    std::vector<KitPiece> pieces;  // the lanes from left to right, then the kick if there is one
    int columns = 0;
    bool doubleKick = false;  // two pedals: fast runs go foot to foot
    bool leftHanded = false;
    std::array<int8_t, 128> pieceOf{};  // by General MIDI drum: an index into pieces

    // Find is the index of a piece, or -1 if the kit hasn't one.
    int Find(Piece p) const;
};

// MakeKit is the kit for the General MIDI drums a track plays (in any
// order, repeats allowed): only the pieces used, near-duplicates as one
// (a ride and its bell, either crash alone), the toms shared out between
// rack and floor by how many there are, and anything General MIDI has
// that a kit hasn't on one or two extra pieces. Each piece but the kick
// has a lane of its own, in the order they stand across a kit.
DrumKit MakeKit(const std::vector<int>& keys, bool doubleKick = false, bool leftHanded = false);

// NeedsDoubleKick is whether kicks at these times (sorted, in seconds)
// want two pedals: enough of them in runs faster than one foot plays.
bool NeedsDoubleKick(const std::vector<double>& kicks);

struct DrumHit {
    double sec = 0;  // song seconds at full speed
    int key = 38;    // the General MIDI drum it sounds, as the player has it
    int piece = -1;  // an index into the kit's pieces
    Strike strike = Strike::Normal;
    int bar = 0;
    float velocity = 0.8f;  // as it's played, 0–1
    bool ghost = false, accent = false;
    bool grace = false;  // a flam's or drag's small note, just before the one it leads to
    bool flam = false;   // it has such a note before it
    bool roll = false;   // one stroke of a roll (a note written with tremolo strokes)
    double rollEnd = 0;  // on a roll's first stroke: when its last one comes
    int foot = 0;        // a kick's foot on a double-kick kit: 0 the leading one, 1 the other
};

// When the hi-hat opens and closes: it stays as its last note left it.
struct HatChange {
    double sec = 0;
    bool open = false;
};

// PedalHatIsStruck is whether a track's pedal hi-hats (General MIDI 44)
// are really its ordinary closed hat, played with a stick: tabs often
// write it so. That's taken to be the case where the closed hat proper
// (42) is never used and the pedal ones nearly all come when a hand is
// free for them (not with both hands busy, or with the ride). Hits by time.
bool PedalHatIsStruck(const std::vector<DrumHit>& hits);

struct DrumChart {
    int track = -1;
    DrumKit kit;
    std::vector<DrumHit> hits;       // by time
    std::vector<HighwayLine> lines;  // bars and beats, by time
    std::vector<HatChange> hat;      // by time
    double longestRoll = 0;          // the longest roll, for finding what's on screen
};

// IsDrums is whether a track is a drum kit's.
inline bool IsDrums(const Track& t) { return t.Percussion(); }

// BuildDrumChart collects a drum track's hits over a sequence's plays, at
// the times the player sounds them, and makes the kit they need. Notes
// that aren't General MIDI drums (outside 27–87) are left out.
DrumChart BuildDrumChart(const Score& score, const Sequence& seq, int track, bool leftHanded = false);

// HatOpenAt is whether the hi-hat stands open at a time.
bool HatOpenAt(const DrumChart& c, double sec);

// PieceHalfWidth is half a piece's width in the picture of the kit, in
// the kit's own units (a snare is about a unit and a half across).
float PieceHalfWidth(Piece p);

// The kit's height in the picture, in its units, from the top of the
// highest cymbal to the floor.
constexpr float kKitHeight = 4.2f;

// Where the drum view puts things in a panel, in pixels from the panel's
// top left: the lanes side by side above the kit, a narrow column each
// side of them for the ends of the kick's notes, the line the notes land
// on, a strip under it for the pieces' names, then the kit on its floor.
struct DrumLayout {
    float lane = 0;  // a lane's width
    float unit = 0;  // the kit's unit
    float cap = 0;   // the width of the column each side for the ends of the kick's notes: 0 without a kick
    float x0 = 0, x1 = 0;  // the lanes' left and right edges
    float top = 0;         // where notes come into view
    float hitY = 0;        // the line they land on
    float stripTop = 0, stripBottom = 0;  // the strip of names
    float kitTop = 0, floorY = 0;         // the kit's picture
    float left = 0, right = 0;            // all of it across: lanes, columns and kit
    int lanes = 0;                        // the kit's

    // XOf is the middle of a piece across the panel: under its lane.
    float XOf(const KitPiece& p) const { return x0 + (x1 - x0) * (lanes > 0 ? p.x / float(lanes) : 0.5f); }
};

// LayOutDrums fits a kit's lanes and picture into a panel w by h at UI
// scale k: lanes as wide as there's room for but no wider than keeps the
// kit under them looking like one (a few pieces get more room each, to
// stand clear of the kick), the kit up to three eighths of the height,
// and the whole centred. Spread makes the lanes, and the kit under them,
// wider (above 1) or narrower than that, as far as the panel allows.
DrumLayout LayOutDrums(const DrumKit& kit, float w, float h, float k, float spread = 1);

}  // namespace fw
