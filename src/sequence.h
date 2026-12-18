// Turning a score into timed synth events in playback order (repeats and
// jumps followed): notes, bends, slides and vibrato as pitch-wheel moves,
// instrument and mixer changes, and metronome clicks.
#pragma once

#include <vector>

#include "model.h"
#include "playorder.h"

namespace fw {

struct Event {
    enum Type : uint8_t { Off, On, Wheel, Program, Volume, Pan, Expression };
    double time = 0;  // seconds from the start of the song, at full speed
    Type type = On;
    int channel = 0;
    int key = 0;         // On/Off: the note; Program: the program
    float velocity = 0;  // On: 0–1; Volume, Pan and Expression (a fade-in): 0–1
    int wheel = 8192;    // 0–16383, 8192 is no bend
};

// A synth channel per string of each track (a bend moves only its own
// string's notes), one per drum track; the metronome has its own.
struct Channel {
    int channel = 0;
    int track = -1;  // -1 for the metronome
    int program = 0;
    int bank = 0;
    bool drums = false;
    int kind = 0;  // a ChannelKind: plain, muted or harmonic notes
    float volume = 1;  // 0–1, as the file sets it
    float pan = 0.5f;  // 0 left, 1 right
};

constexpr int kStringChannels = 10;  // channel = track × 10 + string (0 for drums)
// A string's notes played another way are on channels of their own, this
// far on: muted (palm mutes and dead notes, muffled), then harmonics.
constexpr int kTechStride = 4000;
enum ChannelKind { kPlainNotes = 0, kMutedNotes = 1, kHarmonicNotes = 2 };
constexpr int kClickChannel = 3 * kTechStride;
// The muted channels' filter cap, in cents (about 900 Hz), and the
// sound harmonics are played with (General MIDI's Guitar Harmonics).
constexpr int kMutedFilter = 8150;
constexpr int kHarmonicsProgram = 31;
// TrackOfChannel is the track a note channel belongs to.
inline int TrackOfChannel(int channel) { return (channel % kTechStride) / kStringChannels; }
// Pitch-wheel range on guitar channels, in semitones: room for two-tone
// bends and slides.
constexpr int kWheelRange = 12;

// A bar as it's played: where it starts in the song, in played ticks and
// seconds.
struct Play {
    int bar = 0, occurrence = 0;
    int tick = 0;      // played ticks
    int ticks = 0;     // its length
    double sec = 0, endSec = 0;
};

struct Sequence {
    std::vector<Event> events;  // sorted by time
    std::vector<Event> clicks;  // the metronome, one per beat
    std::vector<Channel> channels;
    std::vector<Play> plays;
    double length = 0;  // seconds

    // Tempo map over played ticks: where each tempo starts.
    struct Segment {
        int tick;
        double sec, secPerTick;
    };
    std::vector<Segment> tempo;

    double TickToSec(int tick) const;
    double SecToTick(double sec) const;
    // PlayAt is the play sounding at sec (the last one past the end).
    int PlayAt(double sec) const;
    // WrittenTick is the score's written tick (MasterBar::start based) at
    // sec, for the cursor.
    double WrittenTick(const Score& s, double sec) const;
    // SecOf is the time of a written tick in a given play.
    double SecOf(int play, int tickInBar) const;
    // FirstPlayOf is the first play of a bar at or after play `from`
    // (wrapping round), or -1 if it's never played.
    int FirstPlayOf(int bar, int from = 0) const;
    // BeatSecAt is how long a beat (the time signature's) lasts at sec.
    double BeatSecAt(const Score& s, double sec) const;
    // BarBeats is the beats of the bar playing at sec, by the metronome's
    // clicks, and how long each lasts: what a count-in counts. Four of
    // half a second where there's nothing to go by.
    void BarBeats(double sec, int& beats, double& beatSec) const;
    // RestSec is how long a rest of `count` beats, or bars if `bars`,
    // lasts before playing from sec: the beats and bars of the bar there.
    double RestSec(double sec, int count, bool bars) const;
};

// BuildSequence makes the events for the whole score, in play order, or
// for the bars in order if given (a loop of bars that aren't played in a
// row, such as two endings).
Sequence BuildSequence(const Score& score, const std::vector<BarPlay>* order = nullptr);

// PitchOf is the sounding MIDI note of a note on a staff, harmonics
// included.
int PitchOf(const Staff& staff, const Note& note);

// DrumKey is the General MIDI drum a percussion note plays: Guitar Pro 5's
// numbers for other ways of striking a drum, as alphaTab maps them, and
// General MIDI's own left as they are.
int DrumKey(int n);

// A grace note's length, in ticks (a 64th): it's played that long before
// the beat it leads to, or on it, pushing the beat along.
constexpr int kGraceTicks = 60;

// SwingTick moves a tick within a bar for its triplet feel: pairs of
// eighths (or sixteenths) played long-short.
int SwingTick(TripletFeel feel, int tick);

// Velocity is how hard a note's played, 0–1, from its dynamic and accents.
float Velocity(const Note& n);

}  // namespace fw
