// Rocksmith 2014's .sng: the game's own, binary form of an arrangement.
// Songs made with some tools (DLC Builder, for one) ship only these, not
// the XML they were made from.
//
// A file is a small header (magic, flags, a 16-byte IV), then the rest
// encrypted with AES-256 in CTR mode under a key the game ships (one for
// PC, another for Mac), which community tools have published for years.
// Decrypted, it is a 32-bit length and a zlib stream; inflated, a run of
// little-endian tables, each a 32-bit count and its records. This reads
// the tables a score needs and steps over the rest by their sizes.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace fw {

// A note's (or chord's) techniques, as bits of its mask.
namespace sngmask {
constexpr uint32_t kChord = 0x2, kOpen = 0x4, kFretHandMute = 0x8, kTremolo = 0x10, kHarmonic = 0x20, kPalmMute = 0x40,
                   kSlap = 0x80, kPluck = 0x100, kHammerOn = 0x200, kPullOff = 0x400, kSlide = 0x800, kBend = 0x1000,
                   kSustain = 0x2000, kTap = 0x4000, kPinchHarmonic = 0x8000, kVibrato = 0x10000, kMute = 0x20000,
                   kIgnore = 0x40000, kLeftHand = 0x80000, kSlideUnpitchedTo = 0x400000, kSingle = 0x800000,
                   kChordNotes = 0x1000000, kAccent = 0x4000000, kParent = 0x8000000, kChild = 0x10000000;
}

struct SngBend {
    float time = 0, step = 0;  // step in half steps
};

struct SngBeat {
    float time = 0;
    int measure = 0, beat = 0;  // beat 0 starts a bar
    uint32_t mask = 0;
};

struct SngPhrase {
    int maxDifficulty = 0;
    std::string name;
};

// A chord shape: its frets (-1 unplayed) and fingers.
struct SngChord {
    uint32_t mask = 0;
    int frets[6] = {-1, -1, -1, -1, -1, -1}, fingers[6] = {-1, -1, -1, -1, -1, -1};
    std::string name;
};

// A chord's notes' own techniques, string by string.
struct SngChordNotes {
    uint32_t mask[6] = {};
    std::vector<SngBend> bends[6];
    int slideTo[6] = {-1, -1, -1, -1, -1, -1}, slideUnpitchTo[6] = {-1, -1, -1, -1, -1, -1};
    int vibrato[6] = {};
};

struct SngPhraseIteration {
    int phrase = 0;
    float start = 0, next = 0;
};

struct SngSection {
    std::string name;
    float start = 0, end = 0;
};

// A note, or a chord (chord >= 0, string -1) whose notes are its shape's.
struct SngNote {
    uint32_t mask = 0;
    float time = 0, sustain = 0, maxBend = 0;
    int string = 0, fret = 0;  // string 0 is the lowest
    int chord = -1, chordNotes = -1, phrase = 0, phraseIteration = 0;
    int slideTo = -1, slideUnpitchTo = -1, leftHand = -1;
    std::vector<SngBend> bends;
};

// A level of difficulty: the notes played at it.
struct SngLevel {
    int difficulty = 0;
    std::vector<SngNote> notes;
};

// A sung note of a vocal part: its MIDI pitch and syllable, which ends
// in "-" if the word goes on into the next and "+" if the line ends.
struct SngVocal {
    float time = 0, length = 0;
    int note = 60;
    std::string lyric;
};

struct Sng {
    std::vector<SngBeat> beats;
    std::vector<SngPhrase> phrases;
    std::vector<SngChord> chords;
    std::vector<SngChordNotes> chordNotes;
    std::vector<SngPhraseIteration> iterations;
    std::vector<SngSection> sections;
    std::vector<SngLevel> levels;
    std::vector<SngVocal> vocals;  // a vocal part's only notes
    int capo = 0;
    std::vector<int> tuning;  // each string's offset from standard, in semitones
    float songLength = 0;
};

// The keys .sng files are encrypted with.
extern const std::array<uint8_t, 32> kSngKeyPc, kSngKeyMac;

// CtrCrypt runs AES-256 in CTR mode (the counter the whole 16 bytes, big
// endian): the same both ways.
std::vector<uint8_t> CtrCrypt(const std::array<uint8_t, 32>& key, const uint8_t iv[16], const uint8_t* data, size_t n);

// ReadSng reads a .sng file as the archive holds it; ParseSng the tables
// once decrypted and inflated. Both throw FormatError (gp.h).
Sng ReadSng(const std::vector<uint8_t>& file, const std::array<uint8_t, 32>& key = kSngKeyPc);
Sng ParseSng(const std::vector<uint8_t>& plain);

// MakeSng writes a .sng (for tests): the tables ReadSng reads, the others
// empty, compressed and encrypted.
std::vector<uint8_t> MakeSng(const Sng& s, const std::array<uint8_t, 32>& key = kSngKeyPc);

}  // namespace fw
