// The tab model: what the Guitar Pro readers produce, the views draw, the
// player plays, the editor changes and the writer saves. It follows
// alphaTab's model where the two overlap (strings numbered from the
// lowest, 1-based; tuning listed from the top string), so results can be
// checked against alphaTab's.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fw {

constexpr int kTicksPerQuarter = 960;

enum class Slide : uint8_t { None, Shift, Legato, OutDown, OutUp, IntoFromBelow, IntoFromAbove, PickDown, PickUp };
enum class Harmonic : uint8_t { None, Natural, Artificial, Tap, Pinch, Semi, Feedback };
enum class Grace : uint8_t { None, BeforeBeat, OnBeat };
enum class Accent : uint8_t { None, Normal, Heavy };
enum class Stroke : uint8_t { None, Up, Down };
enum class TripletFeel : uint8_t { None, Eighth, Sixteenth, Dotted8th, Dotted16th, Scottish8th, Scottish16th };
// Dynamics, ppp to fff; Guitar Pro's default is f.
enum class Dynamic : uint8_t { PPP, PP, P, MP, MF, F, FF, FFF };
enum class Clef : uint8_t { Treble, Bass, Neutral };

// Directions, as alphaTab numbers them: targets, then jumps.
enum class Direction : uint8_t {
    Fine,
    Segno,
    SegnoSegno,
    Coda,
    DoubleCoda,
    DaCapo,
    DaCapoAlCoda,
    DaCapoAlDoubleCoda,
    DaCapoAlFine,
    DalSegno,
    DalSegnoAlCoda,
    DalSegnoAlDoubleCoda,
    DalSegnoAlFine,
    DalSegnoSegno,
    DalSegnoSegnoAlCoda,
    DalSegnoSegnoAlDoubleCoda,
    DalSegnoSegnoAlFine,
    DaCoda,
    DaDoubleCoda,
    Count
};
// DirectionText is how a direction is written over the bar.
const char* DirectionText(Direction d);
// DirectionName is its name in score.gpif.
const char* DirectionName(Direction d);
inline bool IsJump(Direction d) { return d >= Direction::DaCapo; }

// A bend's or whammy bar's shape: offsets 0–60 along the note, values in
// quarter tones.
struct BendPoint {
    int offset = 0;
    int value = 0;
    bool operator==(const BendPoint& o) const { return offset == o.offset && value == o.value; }
};

struct Note {
    int string = 0;  // 1 is the lowest string; -1 on drums
    int fret = 0;    // on drums, the MIDI note
    bool tieDestination = false;
    bool tieOrigin = false;  // filled in by Finish
    bool dead = false;
    bool ghost = false;
    bool palmMute = false;
    bool letRing = false;
    bool hammerPullOrigin = false;
    bool hammerPullDestination = false;  // filled in by Finish
    bool vibrato = false;
    bool staccato = false;
    Accent accent = Accent::None;
    Dynamic dynamic = Dynamic::F;
    Slide slideOut = Slide::None;
    Slide slideIn = Slide::None;
    Harmonic harmonic = Harmonic::None;
    // Where a harmonic is touched, as Guitar Pro's HarmonicFret and alphaTab's
    // harmonicValue: a fret position (12, 7, 5, 3.2 …), for artificial and
    // tapped harmonics counted from the fretted note. 0 if not given.
    double harmonicFret = 0;
    int trillFret = -1;       // the fret trilled to, or -1
    int trillSpeed = 0;       // 16, 32, 64
    int leftFinger = -1, rightFinger = -1;  // 0 thumb … 4 little, -1 none
    int8_t spell = 0;  // how the file spells it in notation: 1 sharp, -1 flat, 0 as the key suggests
    std::vector<BendPoint> bend;
    std::string srcId;  // the note's id in score.gpif, if it came from one

    bool HasBend() const {
        for (const auto& p : bend)
            if (p.value != 0) return true;
        return false;
    }
};

struct Beat {
    int duration = 4;  // 1 whole, 2 half, 4 quarter, 8 eighth …
    int dots = 0;
    int tupletNumerator = 1, tupletDenominator = 1;
    bool empty = false;  // a placeholder, not even a rest
    Grace grace = Grace::None;
    bool tap = false, slap = false, pop = false;
    bool whammyVibrato = false;
    bool fadeIn = false;
    Stroke brush = Stroke::None;
    Stroke pick = Stroke::None;  // pick stroke marking
    int tremoloPicking = 0;  // 0, or the note value it's picked in (8, 16, 32)
    std::vector<BendPoint> whammy;
    std::vector<Note> notes;
    double tempo = 0;    // a tempo change at this beat, if > 0
    int volume = -1;     // a volume change (0–16), if ≥ 0
    int balance = -1;    // a pan change (0–16), if ≥ 0
    int program = -1;    // an instrument change, if ≥ 0
    std::string text;    // text over the beat
    std::string chord;   // the chord's name, if one is marked
    std::string lyric;   // the lyric sung on this beat
    bool lyricLine = false;  // a line of the lyrics starts on it (Rocksmith's vocals mark their lines)
    std::string srcId;   // the beat's id in score.gpif
    // Filled in by Finish: where the beat starts in its bar and how long
    // it lasts, in ticks. Grace notes take no time here.
    int start = 0;
    int ticks = 0;

    bool IsRest() const { return empty || notes.empty(); }
    // NominalTicks is how long the beat's note value lasts.
    int NominalTicks() const;
};

struct Voice {
    std::vector<Beat> beats;
};

struct Bar {
    std::vector<Voice> voices;
    Clef clef = Clef::Treble;
    std::string srcId;
};

// A chord diagram: frets per string (top string first, -1 not played).
struct Chord {
    std::string name;
    int firstFret = 1;
    std::vector<int> frets;
};

struct Staff {
    std::vector<int> tuning;  // MIDI notes, top string first
    int capo = 0;
    bool percussion = false;
    bool showTab = true, showStandard = true;
    // Display transposition, as alphaTab's: notation is written this many
    // semitones from how it sounds, negated (guitars: -12, written an
    // octave above how they sound).
    int transpose = 0;
    std::vector<Bar> bars;
    std::vector<Chord> chords;

    int Strings() const { return int(tuning.size()); }
    // StringPitch is the open pitch of string s (1 = lowest).
    int StringPitch(int s) const {
        int i = int(tuning.size()) - s;
        return i >= 0 && i < int(tuning.size()) ? tuning[size_t(i)] : 0;
    }
};

struct Track {
    int index = 0;
    std::string name, shortName;
    int program = 25;
    int bank = 0;
    int port = 0, channel = 0;  // where Guitar Pro 3–5 plays it
    int volume = 13;   // 0–16, Guitar Pro's scale
    int balance = 8;   // 0–16
    bool mute = false, solo = false;
    uint32_t color = 0xFF6060;  // 0xRRGGBB
    std::vector<Staff> staves;  // at least one, after Finish
    std::string srcId;

    Staff& Main() { return staves[0]; }
    const Staff& Main() const { return staves[0]; }
    bool Percussion() const { return !staves.empty() && staves[0].percussion; }
};

struct TempoChange {
    double ratio = 0;  // where in the bar, 0–1
    double bpm = 120;
    std::string text;  // a label such as "Moderato", if any
    bool linear = false;  // ramps from here to the next change's tempo
    // A recording's beat map gives a tempo per beat, wobbling a little:
    // those are played but not written (hidden), and those written show a
    // round tempo (shown, if > 0) while playing the exact one.
    bool hidden = false;
    double shown = 0;
};

struct MasterBar {
    int index = 0;
    int numerator = 4, denominator = 4;
    bool repeatStart = false;
    int repeatCount = 0;  // > 0 on a bar that closes a repeat: how many times it's played
    int alternateEndings = 0;  // bit mask: bit 0 is the first ending
    bool hasSection = false;
    std::string section, sectionLetter;
    int keySignature = 0;  // sharps (+) or flats (−)
    bool minor = false;
    TripletFeel tripletFeel = TripletFeel::None;
    bool doubleBar = false;
    bool freeTime = false;
    bool fermata = false;
    std::vector<Direction> directions;
    std::vector<TempoChange> tempos;
    int start = 0;  // ticks from the start of the score, as written

    int Duration() const { return numerator * kTicksPerQuarter * 4 / denominator; }
    double Quarters() const { return numerator * 4.0 / denominator; }
    bool Has(Direction d) const {
        for (auto x : directions)
            if (x == d) return true;
        return false;
    }
};

// A recording to play along with the score (a Rocksmith song's): its audio
// as the file holds it, and where it sits against the score.
struct Recording {
    std::vector<uint8_t> wem;  // Wwise Vorbis
    double offset = 0;         // the recording's time at the score's 0 s
};

struct LyricLine {
    int startBar = 0;
    std::string text;
};

// What a score came from, for saving it back with what the model leaves
// out: the score.gpif text when it was read from a .gp or .gpx file.
struct Score;

// Source is what a score was read from, kept so saving can carry over
// what the model doesn't hold.
struct Source {
    std::string gpif;  // score.gpif, for .gp and .gpx files
    std::shared_ptr<const Score> original;  // the score as read, to tell what's been edited
};

struct Score {
    std::string title, subtitle, artist, album, words, music, copyright, tab, instructions, notices;
    double tempo = 120;
    std::string tempoLabel;
    std::vector<MasterBar> masterBars;
    std::vector<Track> tracks;
    int lyricsTrack = -1;
    std::vector<LyricLine> lyrics;  // Guitar Pro 3–5's lyrics, spread on beats by Finish
    std::shared_ptr<const Source> source;
    std::shared_ptr<const Recording> recording;

    int Bars() const { return int(masterBars.size()); }
};

// Finish fills in what readers leave: bar starts, beat timing, tied notes'
// frets and origins, hammer-on destinations. Editing calls it again after
// a change.
void Finish(Score& score);

// VoiceTicks is how long a voice lasts as written, to check against the
// time signature.
// Syllables splits Guitar Pro lyrics as it sings them: at spaces and after
// hyphens, "+" joining two on one beat, [comments] left out.
std::vector<std::string> Syllables(const std::string& text);

// HarmonicValueOfFrets turns a distance in frets into the touch position
// Guitar Pro stores (2.4 for 2, 3.2 for 3, 8.2 for 8 …), as alphaTab.
double HarmonicValueOfFrets(int frets);
// HarmonicInterval is how many semitones a harmonic touched there sounds
// above the note (above the open string for natural harmonics).
int HarmonicInterval(double value);

int VoiceTicks(const Voice& v);

}  // namespace fw
