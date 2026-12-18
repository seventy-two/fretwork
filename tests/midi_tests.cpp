// Tests for MIDI files read into a score: the files are built here, event
// by event, and playback (BuildSequence) is checked against the times the
// files themselves give.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "fingering.h"
#include "gp.h"
#include "gpwrite.h"
#include "midi.h"
#include "rocksmith.h"
#include "sequence.h"
#include "tests.h"

using namespace fw;

namespace {

// A MIDI track being written: events at ticks, sorted when built.
struct Trk {
    struct Ev {
        uint32_t tick;
        std::vector<uint8_t> bytes;  // status and data
    };
    std::vector<Ev> events;
    bool running = false;  // leave out a status byte that repeats
    bool end = true;       // write End of Track

    void Add(uint32_t tick, std::vector<uint8_t> bytes) { events.push_back({tick, std::move(bytes)}); }
    void Note(uint32_t tick, uint32_t length, int key, int ch = 0, int velocity = 100) {
        Add(tick, {uint8_t(0x90 | ch), uint8_t(key), uint8_t(velocity)});
        Add(tick + length, {uint8_t(0x80 | ch), uint8_t(key), 0});
    }
    void Meta(uint32_t tick, int type, const std::vector<uint8_t>& data) {
        std::vector<uint8_t> b{0xFF, uint8_t(type), uint8_t(data.size())};
        b.insert(b.end(), data.begin(), data.end());
        Add(tick, b);
    }
    void Text(uint32_t tick, int type, const std::string& s) { Meta(tick, type, std::vector<uint8_t>(s.begin(), s.end())); }
    void Tempo(uint32_t tick, double bpm) {
        const uint32_t us = uint32_t(std::lround(6e7 / bpm));
        Meta(tick, 0x51, {uint8_t(us >> 16), uint8_t(us >> 8), uint8_t(us)});
    }
    void TimeSig(uint32_t tick, int num, int denPower) { Meta(tick, 0x58, {uint8_t(num), uint8_t(denPower), 24, 8}); }
    void Program(uint32_t tick, int ch, int program) { Add(tick, {uint8_t(0xC0 | ch), uint8_t(program)}); }
    void Control(uint32_t tick, int ch, int number, int value) { Add(tick, {uint8_t(0xB0 | ch), uint8_t(number), uint8_t(value)}); }
};

void quantity(std::vector<uint8_t>& out, uint32_t v) {
    uint8_t buf[5];
    int n = 0;
    buf[n++] = v & 0x7F;
    while (v >>= 7) buf[n++] = uint8_t(0x80 | (v & 0x7F));
    while (n > 0) out.push_back(buf[--n]);
}

void big(std::vector<uint8_t>& out, uint32_t v, int bytes) {
    for (int i = bytes - 1; i >= 0; i--) out.push_back(uint8_t(v >> (8 * i)));
}

std::vector<uint8_t> midiFile(int format, int division, const std::vector<Trk>& tracks) {
    std::vector<uint8_t> out{'M', 'T', 'h', 'd'};
    big(out, 6, 4);
    big(out, uint32_t(format), 2);
    big(out, uint32_t(tracks.size()), 2);
    big(out, uint32_t(division), 2);
    for (Trk t : tracks) {
        std::stable_sort(t.events.begin(), t.events.end(), [](const Trk::Ev& a, const Trk::Ev& b) { return a.tick < b.tick; });
        std::vector<uint8_t> body;
        uint32_t at = 0;
        int status = 0;
        for (const auto& e : t.events) {
            quantity(body, e.tick - at);
            at = e.tick;
            const bool channel = e.bytes[0] < 0xF0;
            if (t.running && channel && e.bytes[0] == status) body.insert(body.end(), e.bytes.begin() + 1, e.bytes.end());
            else body.insert(body.end(), e.bytes.begin(), e.bytes.end());
            status = channel ? e.bytes[0] : 0;
        }
        if (t.end) body.insert(body.end(), {0, 0xFF, 0x2F, 0});
        out.insert(out.end(), {'M', 'T', 'r', 'k'});
        big(out, uint32_t(body.size()), 4);
        out.insert(out.end(), body.begin(), body.end());
    }
    return out;
}

// A note as played: when, and which key.
struct Heard {
    double time;
    int key;
    bool operator<(const Heard& o) const { return time < o.time || (time == o.time && key < o.key); }
};

std::vector<Heard> heard(const Score& s, int track) {
    std::vector<Heard> out;
    for (const auto& e : BuildSequence(s).events)
        if (e.type == Event::On && e.channel / kStringChannels == track) out.push_back({e.time, e.key});
    std::sort(out.begin(), out.end());
    return out;
}

// worstOnset is how far playback strays from the file's own onsets, in
// seconds: every note of the file matched to the nearest playing of its
// key in its track (1e9 if a note isn't played at all).
double worstOnset(const std::vector<uint8_t>& data, const Score& s, int onlyTrack = -1) {
    double worst = 0;
    std::vector<std::vector<Heard>> played;
    for (size_t t = 0; t < s.tracks.size(); t++) played.push_back(heard(s, int(t)));
    for (const auto& n : MidiNoteTimes(data)) {
        if (onlyTrack >= 0 && n.track != onlyTrack) continue;
        double best = 1e9;
        for (const auto& h : played[size_t(n.track)])
            if (h.key == n.key) best = std::min(best, std::fabs(h.time - n.on));
        worst = std::max(worst, best);
    }
    return worst;
}

bool barsAddUp(const Score& s) {
    for (const auto& t : s.tracks)
        for (const auto& st : t.staves)
            for (size_t b = 0; b < st.bars.size(); b++)
                for (const auto& v : st.bars[b].voices) {
                    bool empty = true;
                    for (const auto& bt : v.beats) empty &= bt.empty;
                    if (!empty && VoiceTicks(v) != s.masterBars[b].Duration()) return false;
                }
    return true;
}

bool near(double a, double b, double tolerance = 1e-6) { return std::fabs(a - b) <= tolerance; }

bool throws(const std::vector<uint8_t>& data) {
    try {
        ReadMidi(data);
    } catch (const FormatError&) {
        return true;
    }
    return false;
}

// The beats with notes in a bar's voice.
std::vector<const Beat*> notesIn(const Staff& st, size_t bar, size_t voice = 0) {
    std::vector<const Beat*> out;
    if (voice < st.bars[bar].voices.size())
        for (const auto& b : st.bars[bar].voices[voice].beats)
            if (!b.IsRest()) out.push_back(&b);
    return out;
}

void testFormat0() {
    // One track, two channels: a piano line and drums, with running status,
    // a note ended by a note-on at velocity 0, and a tempo of 100.
    Trk t;
    t.running = true;
    t.Text(0, 0x03, "Two Hands");
    t.Tempo(0, 100);
    t.Program(0, 0, 0);
    t.Control(0, 0, 7, 64);
    t.Control(0, 0, 10, 0);
    for (int i = 0; i < 4; i++) t.Note(uint32_t(i) * 480, 456, 60 + i * 2);
    t.Add(1920, {0x90, 72, 90});
    t.Add(2400, {0x90, 72, 0});  // velocity 0: a note-off
    for (int i = 0; i < 8; i++) t.Note(uint32_t(i) * 240, 10, i % 2 ? 42 : 36, 9);
    const auto data = midiFile(0, 480, {t});
    const Score s = ReadMidi(data);
    CHECK_EQ(s.title, std::string("Two Hands"));
    CHECK_EQ(s.tracks.size(), size_t(2));
    CHECK(near(s.tempo, 100));
    const Track& piano = s.tracks[0];
    const Track& drums = s.tracks[1];
    CHECK_EQ(piano.name, std::string("Acoustic Grand Piano"));
    CHECK_EQ(piano.program, 0);
    CHECK_EQ(piano.volume, 8);
    CHECK_EQ(piano.balance, 0);
    CHECK(!piano.Main().showTab);
    CHECK(!piano.Percussion());
    CHECK(drums.Percussion());
    CHECK_EQ(drums.name, std::string("Drums"));
    CHECK_EQ(drums.channel, 9);
    CHECK(piano.color != drums.color);
    // Drum notes hold their MIDI note as the fret, on no string.
    const auto hits = notesIn(drums.Main(), 0);
    CHECK_EQ(hits.size(), size_t(8));
    CHECK_EQ(hits[0]->notes[0].string, -1);
    CHECK_EQ(hits[0]->notes[0].fret, 36);
    CHECK_EQ(hits[1]->notes[0].fret, 42);
    CHECK_EQ(hits[0]->duration, 8);
    // Quarters let go a little early are still quarters, with no rests.
    const auto& first = piano.Main().bars[0].voices[0].beats;
    CHECK_EQ(first.size(), size_t(4));
    for (const auto& b : first) {
        CHECK_EQ(b.duration, 4);
        CHECK(!b.IsRest());
    }
    // The file's times, worked out by hand: 0.6 s a beat at 100.
    const auto times = MidiNoteTimes(data);
    CHECK_EQ(times.size(), size_t(13));
    const auto h = heard(s, 0);
    CHECK_EQ(h.size(), size_t(5));
    for (int i = 0; i < 4; i++) {
        CHECK(near(h[size_t(i)].time, i * 0.6));
        CHECK_EQ(h[size_t(i)].key, 60 + i * 2);
    }
    CHECK(near(h[4].time, 2.4));
    const auto d = heard(s, 1);
    CHECK_EQ(d.size(), size_t(8));
    CHECK(near(d[3].time, 0.9));
    CHECK(worstOnset(data, s) < 1e-6);
    CHECK(barsAddUp(s));
    // LoadScore knows a MIDI file by its first bytes.
    CHECK_EQ(LoadScore(data).tracks.size(), size_t(2));
}

void testFormat1() {
    // A tempo track (the song's name, 3/4, D major, a marker, a tempo
    // change in bar 2) and a guitar part.
    Trk c;
    c.Text(0, 0x03, "Waltz");
    c.TimeSig(0, 3, 2);
    c.Meta(0, 0x59, {2, 0});
    c.Tempo(0, 120);
    c.Tempo(1440, 60);
    c.Text(1440, 0x06, "Verse");
    Trk g;
    g.Text(0, 0x03, "Lead");
    g.Program(0, 0, 27);
    for (int i = 0; i < 6; i++) g.Note(uint32_t(i) * 480, 480, 62 + i);
    const auto data = midiFile(1, 480, {c, g});
    const Score s = ReadMidi(data);
    CHECK_EQ(s.title, std::string("Waltz"));
    CHECK_EQ(s.tracks.size(), size_t(1));
    CHECK_EQ(s.tracks[0].name, std::string("Lead"));
    CHECK_EQ(s.tracks[0].program, 27);
    CHECK_EQ(s.Bars(), 2);
    for (const auto& mb : s.masterBars) {
        CHECK_EQ(mb.numerator, 3);
        CHECK_EQ(mb.denominator, 4);
        CHECK_EQ(mb.keySignature, 2);
    }
    CHECK(!s.masterBars[0].hasSection);
    CHECK(s.masterBars[1].hasSection);
    CHECK_EQ(s.masterBars[1].section, std::string("Verse"));
    // The tempo map is the file's, shown.
    CHECK_EQ(s.masterBars[0].tempos.size(), size_t(1));
    CHECK_EQ(s.masterBars[1].tempos.size(), size_t(1));
    CHECK(near(s.masterBars[1].tempos[0].bpm, 60));
    CHECK(!s.masterBars[1].tempos[0].hidden);
    const auto h = heard(s, 0);
    CHECK_EQ(h.size(), size_t(6));
    const double want[6] = {0, 0.5, 1.0, 1.5, 2.5, 3.5};
    for (int i = 0; i < 6; i++) CHECK(near(h[size_t(i)].time, want[i]));
    CHECK(worstOnset(data, s) < 1e-6);
    CHECK(barsAddUp(s));
}

void testChordTieTriplet() {
    // A chord held for a bar and a half, then (bar 3) a triplet.
    Trk t;
    t.Program(0, 0, 48);  // strings: one staff, no tab
    for (int key : {60, 64, 67}) t.Note(0, 2880, key);
    for (int i = 0; i < 3; i++) t.Note(3840 + uint32_t(i) * 160, 160, 72 + i);
    t.Note(3840 + 480, 480, 76);
    const auto data = midiFile(1, 480, {t});
    const Score s = ReadMidi(data);
    const Staff& st = s.tracks[0].Main();
    CHECK(!st.showTab);
    CHECK_EQ(s.Bars(), 3);
    // Bar 1: one whole-note chord. Bar 2: a half note tied to it, then rest.
    const auto& b1 = st.bars[0].voices[0].beats;
    CHECK_EQ(b1.size(), size_t(1));
    CHECK_EQ(b1[0].duration, 1);
    CHECK_EQ(b1[0].notes.size(), size_t(3));
    for (const auto& n : b1[0].notes) CHECK(n.tieOrigin && !n.tieDestination);
    const auto& b2 = st.bars[1].voices[0].beats;
    CHECK_EQ(b2.size(), size_t(2));
    CHECK_EQ(b2[0].duration, 2);
    CHECK_EQ(b2[0].notes.size(), size_t(3));
    for (const auto& n : b2[0].notes) CHECK(n.tieDestination);
    CHECK(b2[1].IsRest());
    // The notes keep their pitches on the pretend strings.
    std::vector<int> keys;
    for (const auto& n : b2[0].notes) keys.push_back(PitchOf(st, n));
    std::sort(keys.begin(), keys.end());
    CHECK(keys == (std::vector<int>{60, 64, 67}));
    // Bar 3: three triplet eighths and an eighth.
    const auto& b3 = st.bars[2].voices[0].beats;
    CHECK(b3.size() >= 4);
    for (int i = 0; i < 3; i++) {
        CHECK_EQ(b3[size_t(i)].duration, 8);
        CHECK_EQ(b3[size_t(i)].tupletNumerator, 3);
        CHECK_EQ(b3[size_t(i)].tupletDenominator, 2);
    }
    CHECK_EQ(b3[3].tupletNumerator, 1);
    // Tied notes aren't struck again: seven onsets, at the file's times.
    const auto h = heard(s, 0);
    CHECK_EQ(h.size(), size_t(7));
    CHECK(near(h[3].time, 4.0));
    CHECK(near(h[4].time, 4.0 + 1.0 / 6));
    CHECK(worstOnset(data, s) < 1e-6);
    CHECK(barsAddUp(s));
}

void testPianoStaves() {
    // A piano: a tune above middle C over held bass notes.
    Trk t;
    t.Text(0, 0x03, "Piano");
    t.Program(0, 0, 0);
    for (int bar = 0; bar < 2; bar++) {
        t.Note(uint32_t(bar) * 1920, 1920, 36 + bar * 5);
        t.Note(uint32_t(bar) * 1920, 1920, 48 + bar * 5);
        for (int i = 0; i < 4; i++) t.Note(uint32_t(bar) * 1920 + uint32_t(i) * 480, 480, 72 + i + bar);
    }
    const auto data = midiFile(1, 480, {t});
    const Score s = ReadMidi(data);
    CHECK_EQ(s.title, std::string());  // the only track's name is the part's
    const Track& tr = s.tracks[0];
    CHECK_EQ(tr.name, std::string("Piano"));
    CHECK_EQ(tr.staves.size(), size_t(2));
    CHECK(tr.staves[0].bars[0].clef == Clef::Treble);
    CHECK(tr.staves[1].bars[0].clef == Clef::Bass);
    CHECK(!tr.staves[0].showTab && !tr.staves[1].showTab);
    const auto up = notesIn(tr.staves[0], 0), down = notesIn(tr.staves[1], 0);
    CHECK_EQ(up.size(), size_t(4));
    CHECK_EQ(down.size(), size_t(1));
    CHECK_EQ(PitchOf(tr.staves[0], up[0]->notes[0]), 72);
    CHECK_EQ(down[0]->duration, 1);
    CHECK_EQ(down[0]->notes.size(), size_t(2));
    std::vector<int> keys;
    for (const auto& n : down[0]->notes) keys.push_back(PitchOf(tr.staves[1], n));
    std::sort(keys.begin(), keys.end());
    CHECK(keys == (std::vector<int>{36, 48}));
    CHECK(worstOnset(data, s) < 1e-6);
    CHECK(barsAddUp(s));

    // A chord a hand can span stays on one staff though it crosses middle C.
    Trk c;
    c.Program(0, 0, 0);
    for (int key : {57, 60, 64}) c.Note(0, 960, key);
    const Score one = ReadMidi(midiFile(1, 480, {c}));
    CHECK_EQ(one.tracks[0].staves.size(), size_t(1));
    CHECK_EQ(notesIn(one.tracks[0].staves[0], 0)[0]->notes.size(), size_t(3));
}

void testVoices() {
    // One staff (a string section): a whole note under four quarters is a
    // second voice, not cut off at the next quarter.
    Trk t;
    t.Program(0, 0, 48);
    t.Note(0, 1920, 48);
    for (int i = 0; i < 4; i++) t.Note(uint32_t(i) * 480, 480, 72 + i);
    // Bar 2: just a line again, in the first voice.
    for (int i = 0; i < 4; i++) t.Note(1920 + uint32_t(i) * 480, 480, 76 - i);
    const auto data = midiFile(1, 480, {t});
    const Score s = ReadMidi(data);
    const Staff& st = s.tracks[0].Main();
    CHECK_EQ(st.bars[0].voices.size(), size_t(2));
    const auto top = notesIn(st, 0, 0), under = notesIn(st, 0, 1);
    CHECK_EQ(top.size(), size_t(4));
    CHECK_EQ(under.size(), size_t(1));
    CHECK_EQ(top[0]->duration, 4);
    CHECK_EQ(PitchOf(st, top[0]->notes[0]), 72);
    CHECK_EQ(under[0]->duration, 1);
    CHECK_EQ(PitchOf(st, under[0]->notes[0]), 48);
    CHECK_EQ(notesIn(st, 1, 0).size(), size_t(4));
    CHECK_EQ(notesIn(st, 1, 1).size(), size_t(0));
    CHECK(worstOnset(data, s) < 1e-6);
    CHECK(barsAddUp(s));
}

void testShortNotes() {
    // Notes played short at a quarter's pace are staccato quarters, not
    // sixteenths and a pile of rests; an eighth and an eighth rest stay.
    Trk t;
    t.Program(0, 0, 73);
    for (int i = 0; i < 4; i++) t.Note(uint32_t(i) * 480, 100, 72);
    for (int i = 0; i < 4; i++) t.Note(1920 + uint32_t(i) * 480, 240, 74);
    const Score s = ReadMidi(midiFile(1, 480, {t}));
    const Staff& st = s.tracks[0].Main();
    const auto& b1 = st.bars[0].voices[0].beats;
    CHECK_EQ(b1.size(), size_t(4));
    for (const auto& b : b1) {
        CHECK_EQ(b.duration, 4);
        CHECK(!b.IsRest() && b.notes[0].staccato);
    }
    const auto& b2 = st.bars[1].voices[0].beats;
    CHECK_EQ(b2.size(), size_t(8));
    for (size_t i = 0; i < b2.size(); i++) {
        CHECK_EQ(b2[i].duration, 8);
        CHECK_EQ(b2[i].IsRest(), i % 2 == 1);
    }
}

void testGuitarAndBass() {
    // A guitar: an open C chord, then a run that fits one position.
    Trk g;
    g.Program(0, 0, 25);
    for (int key : {48, 52, 55, 60, 64}) g.Note(0, 960, key);
    const int run[] = {57, 59, 60, 62, 64, 65, 67, 69};
    for (int i = 0; i < 8; i++) g.Note(960 + uint32_t(i) * 120, 120, run[i]);
    Trk b;
    b.Program(0, 1, 33);
    for (int i = 0; i < 4; i++) b.Note(uint32_t(i) * 480, 480, 28 + i * 5, 1);
    const auto data = midiFile(1, 480, {g, b});
    const Score s = ReadMidi(data);
    CHECK_EQ(s.tracks.size(), size_t(2));
    const Staff& gs = s.tracks[0].Main();
    CHECK(gs.showTab);
    CHECK(gs.tuning == (std::vector<int>{64, 59, 55, 50, 45, 40}));
    CHECK_EQ(gs.transpose, -12);
    const auto beats = notesIn(gs, 0);
    CHECK_EQ(beats.size(), size_t(9));
    // The chord: five strings, the open C shape (x32010).
    std::vector<int> strings, frets;
    for (const auto& n : beats[0]->notes) {
        strings.push_back(n.string);
        frets.push_back(n.fret);
        CHECK(n.fret >= 0 && n.fret <= 3);
    }
    std::sort(strings.begin(), strings.end());
    CHECK(strings == (std::vector<int>{2, 3, 4, 5, 6}));
    std::sort(frets.begin(), frets.end());
    CHECK(frets == (std::vector<int>{0, 0, 1, 2, 3}));
    // Every note sounds its pitch, and the run needs no shift of the hand.
    int lo = 99, hi = 0;
    for (size_t i = 1; i < beats.size(); i++) {
        const Note& n = beats[i]->notes[0];
        CHECK_EQ(PitchOf(gs, n), run[i - 1]);
        if (n.fret > 0) lo = std::min(lo, n.fret), hi = std::max(hi, n.fret);
    }
    CHECK(hi - lo <= 4);
    CHECK(hi <= 5);
    const Staff& bs = s.tracks[1].Main();
    CHECK(bs.showTab);
    CHECK(bs.tuning == (std::vector<int>{43, 38, 33, 28}));
    CHECK(bs.bars[0].clef == Clef::Bass);
    // Open strings, lowest first.
    const auto bb = notesIn(bs, 0);
    CHECK_EQ(bb.size(), size_t(4));
    for (int i = 0; i < 4; i++) {
        CHECK_EQ(bb[size_t(i)]->notes[0].string, i + 1);
        CHECK_EQ(bb[size_t(i)]->notes[0].fret, 0);
    }
    CHECK(worstOnset(data, s) < 1e-6);
}

void testFingering() {
    CHECK(FrettedTuning(false, 40) == (std::vector<int>{64, 59, 55, 50, 45, 40}));
    CHECK(FrettedTuning(false, 38) == (std::vector<int>{64, 59, 55, 50, 45, 40, 35}));
    CHECK(FrettedTuning(false, 31) == (std::vector<int>{64, 59, 55, 50, 45, 40, 35, 30}));
    CHECK(FrettedTuning(true, 28) == (std::vector<int>{43, 38, 33, 28}));
    CHECK(FrettedTuning(true, 26) == (std::vector<int>{43, 38, 33, 28, 23}));
    CHECK(FrettedTuning(true, 21).back() == 21);
    const std::vector<int> guitar{64, 59, 55, 50, 45, 40};
    auto pitchOf = [&](const FretPlace& p) { return guitar[guitar.size() - size_t(p.string)] + p.fret; };
    // A chord up at the 7th fret, then a tune: the tune is played where the hand is.
    std::vector<FretChord> chords;
    chords.push_back({0, {59, 66, 71}, {}});
    int tick = 0;
    for (int p : {71, 73, 74, 73, 71, 69}) chords.push_back({tick += 240, {p}, {}});
    const auto places = FingerFretted(guitar, chords);
    CHECK_EQ(places.size(), chords.size());
    for (size_t i = 0; i < chords.size(); i++)
        for (size_t k = 0; k < chords[i].pitches.size(); k++) {
            CHECK(places[i][k].string >= 1 && places[i][k].string <= 6);
            CHECK_EQ(pitchOf(places[i][k]), chords[i].pitches[k]);
        }
    // No two notes of the chord on a string, lower notes on lower strings.
    CHECK(places[0][0].string < places[0][1].string && places[0][1].string < places[0][2].string);
    int lo = 99, hi = 0;
    for (const auto& chord : places)
        for (const auto& p : chord)
            if (p.fret > 0) lo = std::min(lo, p.fret), hi = std::max(hi, p.fret);
    CHECK(hi - lo <= 5);
    // A string left ringing isn't stopped by the next note.
    const auto ring = FingerFretted(guitar, {{0, {45}, {960}}, {240, {47}, {960}}, {480, {50}, {960}}});
    CHECK(ring[0][0].string != ring[1][0].string);
    // Too many notes for the strings: what can't be played is left out.
    const auto many = FingerFretted(guitar, {{0, {40, 41, 42, 43, 44, 45, 46, 47}, {}}});
    int placed = 0;
    for (const auto& p : many[0]) placed += p.string != 0;
    CHECK(placed >= 1 && placed <= 6);
    // A note above the last fret still sounds its pitch, on the top string.
    const auto high = FingerFretted(guitar, {{0, {100}, {}}});
    CHECK_EQ(high[0][0].string, 6);
    CHECK_EQ(high[0][0].fret, 36);
    // A track that goes below a guitar's bottom E gets a seventh string.
    Trk g;
    g.Program(0, 0, 30);
    g.Note(0, 480, 36);
    g.Note(480, 480, 43);
    const Score s = ReadMidi(midiFile(1, 480, {g}));
    CHECK_EQ(s.tracks[0].Main().Strings(), 7);
    CHECK_EQ(PitchOf(s.tracks[0].Main(), notesIn(s.tracks[0].Main(), 0)[0]->notes[0]), 36);
}

// jitter is a repeatable number from -1 to 1 for step i.
double jitter(int i) {
    uint32_t x = uint32_t(i) * 2654435761u + 12345u;
    x ^= x >> 13;
    x *= 0x5bd1e995u;
    x ^= x >> 15;
    return (x % 2001) / 1000.0 - 1.0;
}

void testPerformance() {
    // Eighth notes played by hand: each up to 15 ms early or late (a tick
    // is about half a millisecond here). Written, they're plain eighths;
    // played back, each sounds when the file has it.
    Trk t;
    t.Program(0, 0, 0);
    for (int i = 0; i < 32; i++) {
        const int off = i == 0 ? 0 : int(std::lround(jitter(i) * 28));
        t.Note(uint32_t(i * 480 + off), 400, 72 + (i * 5) % 9);
    }
    const auto data = midiFile(1, 960, {t});
    const Score s = ReadMidi(data);
    CHECK_EQ(s.Bars(), 4);
    const Staff& st = s.tracks[0].Main();
    for (size_t b = 0; b < 4; b++) {
        const auto& beats = st.bars[b].voices[0].beats;
        CHECK_EQ(beats.size(), size_t(8));
        for (const auto& beat : beats) CHECK(beat.duration == 8 && beat.dots == 0 && !beat.IsRest());
    }
    int hidden = 0, shown = 0;
    for (const auto& mb : s.masterBars)
        for (const auto& tc : mb.tempos) (tc.hidden ? hidden : shown)++;
    CHECK_EQ(shown, 1);
    CHECK(hidden > 10);
    CHECK(near(s.tempo, 120));
    CHECK(worstOnset(data, s) < 0.001);
    CHECK(barsAddUp(s));

    // Saved as .gp and read back: the same timing, its tempo changes
    // still unwritten.
    const Score back = LoadScore(WriteGp(s));
    int backHidden = 0, backShown = 0;
    for (const auto& mb : back.masterBars)
        for (const auto& tc : mb.tempos) (tc.hidden ? backHidden : backShown)++;
    CHECK_EQ(backHidden, hidden);
    CHECK_EQ(backShown, 1);
    CHECK(worstOnset(data, back) < 0.001);

    // With a part written on the grid alongside, the grid's notes stay
    // exact, and the played ones are within 20 ms.
    Trk w;
    w.Program(0, 1, 48);
    for (int i = 0; i < 16; i++) w.Note(uint32_t(i) * 960, 960, 48 + i % 5, 1);
    const auto both = midiFile(1, 960, {t, w});
    const Score two = ReadMidi(both);
    CHECK_EQ(two.tracks.size(), size_t(2));
    CHECK(worstOnset(both, two, 1) < 1e-6);
    CHECK(worstOnset(both, two, 0) < 0.020);
    CHECK(barsAddUp(two));

    // A rolled chord (its notes 12 ms apart) is one chord.
    Trk r;
    r.Program(0, 0, 0);
    for (int i = 0; i < 4; i++) r.Note(uint32_t(i) * 23, 900, 60 + i * 4);
    const Score rolled = ReadMidi(midiFile(1, 960, {r}));
    const auto chord = notesIn(rolled.tracks[0].Main(), 0);
    CHECK_EQ(chord.size(), size_t(1));
    CHECK_EQ(chord[0]->notes.size(), size_t(4));
}

void testGrid() {
    // Written beats: the grid that holds them.
    CHECK_EQ(MidiGrid({0.0}), 1);
    CHECK_EQ(MidiGrid({0.0, 0.5}), 2);
    CHECK_EQ(MidiGrid({0.0, 1 / 3.0, 2 / 3.0}), 3);
    CHECK_EQ(MidiGrid({0.0, 0.75}), 4);
    CHECK_EQ(MidiGrid({0.125}), 8);
    // Played beats: the coarsest grid that keeps the onsets apart.
    CHECK_EQ(MidiGrid({0.06}, true), 1);
    CHECK_EQ(MidiGrid({0.04, 0.55}, true), 2);
    CHECK_EQ(MidiGrid({0.03, 0.28, 0.47, 0.78}, true), 4);
    CHECK_EQ(MidiGrid({0.02, 0.35, 0.65}, true), 3);
    CHECK_EQ(MidiGrid({0.29}, true), 4);   // a lone onset is never finer than a sixteenth…
    CHECK_EQ(MidiGrid({0.13}, true), 1);   // …and near the beat it's on it
    CHECK_EQ(MidiGrid({0.0, 0.11}, true), 8);
    CHECK_EQ(MidiGrid({-0.04, 0.5}, true), 2);  // from just before the beat
    // Not moved further than allowed: a finer grid instead.
    CHECK_EQ(MidiGrid({0.44}, true, 0.03), 16);
    // Not finer than allowed: onsets too close share a step.
    CHECK_EQ(MidiGrid({0.0, 0.05}, true, 1, 16), 16);
    CHECK_EQ(MidiGrid({0.0, 0.05}, true, 1, 8), 4);

    // Note values always add up to the length, whichever grids it runs between.
    bool allAdd = true;
    for (int grid : {60, 80})
        for (int at = 0; at < 1920; at += grid)
            for (int end = at + grid; end <= 3840; end += grid) {
                int sum = 0;
                for (const auto& v : RsValues(at, end - at)) sum += v.Ticks();
                allAdd &= sum == end - at;
            }
    CHECK(allAdd);
    int sum = 0;
    for (const auto& v : RsValues(480, 400)) sum += v.Ticks();  // an eighth to the last triplet 32nd
    CHECK_EQ(sum, 400);
    // From a triplet step to a straight one in the next beat, and back.
    sum = 0;
    for (const auto& v : RsValues(640, 560)) sum += v.Ticks();
    CHECK_EQ(sum, 560);
    sum = 0;
    for (const auto& v : RsValues(720, 560)) sum += v.Ticks();
    CHECK_EQ(sum, 560);

    CHECK(DynamicOfVelocity(127) == Dynamic::FFF);
    CHECK(DynamicOfVelocity(100) == Dynamic::F);
    CHECK(DynamicOfVelocity(64) == Dynamic::MP);
    CHECK(DynamicOfVelocity(1) == Dynamic::PPP);
    CHECK_EQ(std::string(GmInstrumentName(0)), std::string("Acoustic Grand Piano"));
    CHECK_EQ(std::string(GmInstrumentName(127)), std::string("Gunshot"));
}

void testOddFiles() {
    // Not MIDI, or nothing to show.
    CHECK(throws({}));
    CHECK(throws({'M', 'T', 'h', 'd'}));
    CHECK(throws(std::vector<uint8_t>(64, 0x5A)));
    Trk empty;
    empty.Tempo(0, 90);
    CHECK(throws(midiFile(1, 480, {empty})));
    Trk t;
    t.Program(0, 0, 40);
    for (int i = 0; i < 8; i++) t.Note(uint32_t(i) * 480, 480, 60 + i);
    const auto whole = midiFile(1, 480, {t});
    CHECK(throws(std::vector<uint8_t>(whole.begin(), whole.begin() + 10)));  // cut in the header
    CHECK(throws(std::vector<uint8_t>(whole.begin(), whole.begin() + 22)));  // cut before any note
    {
        auto bad = whole;
        bad[12] = bad[13] = 0;  // no ticks per quarter
        CHECK(throws(bad));
    }
    // Cut short part-way through the track: what's there is read.
    for (size_t cut : {whole.size() - 1, whole.size() - 7, whole.size() / 2, size_t(40)}) {
        bool ok = true;
        try {
            const Score s = ReadMidi(std::vector<uint8_t>(whole.begin(), whole.begin() + long(cut)));
            ok = !s.tracks.empty() && barsAddUp(s);
        } catch (const FormatError&) {
            ok = false;
        }
        CHECK(ok);
    }
    // No End of Track, a system exclusive message and a note never released.
    Trk loose;
    loose.end = false;
    loose.running = true;
    loose.Add(0, {0xF0, 3, 0x7E, 0x7F, 0xF7});
    loose.Note(0, 480, 60);
    loose.Add(480, {0x90, 64, 80});
    loose.Note(960, 480, 67);
    const auto looseData = midiFile(1, 480, {loose});
    const Score l = ReadMidi(looseData);
    CHECK_EQ(heard(l, 0).size(), size_t(3));
    CHECK(worstOnset(looseData, l) < 1e-6);
    // A key struck again while it sounds: the first ends there, both are heard.
    Trk again;
    again.Add(0, {0x90, 60, 100});
    again.Add(480, {0x90, 60, 100});
    again.Add(960, {0x80, 60, 0});
    const auto times = MidiNoteTimes(midiFile(0, 480, {again}));
    CHECK_EQ(times.size(), size_t(2));
    CHECK(near(times[0].off, 0.5) && near(times[1].on, 0.5) && near(times[1].off, 1.0));
    CHECK_EQ(heard(ReadMidi(midiFile(0, 480, {again})), 0).size(), size_t(2));
    // Time-code ticks (25 frames of 40 ticks a second): seconds, whatever
    // tempo the file gives, written at 120.
    Trk film;
    film.Tempo(0, 77);
    film.Note(500, 250, 60);
    film.Note(1000, 250, 62);
    const auto filmData = midiFile(1, 0xE728, {film});
    const auto ft = MidiNoteTimes(filmData);
    CHECK(near(ft[0].on, 0.5) && near(ft[1].on, 1.0));
    const Score f = ReadMidi(filmData);
    CHECK(near(f.tempo, 120));
    CHECK(worstOnset(filmData, f) < 1e-6);
    // Format 2: patterns one after another, as one part.
    Trk p1, p2;
    p1.Note(0, 1920, 60);
    p2.Note(0, 480, 64);
    const auto patterns = midiFile(2, 480, {p1, p2});
    const Score p = ReadMidi(patterns);
    CHECK_EQ(p.tracks.size(), size_t(1));
    const auto ph = heard(p, 0);
    CHECK_EQ(ph.size(), size_t(2));
    CHECK(near(ph[1].time, 2.0));
    // A RIFF wrapper round the same file.
    std::vector<uint8_t> riff{'R', 'I', 'F', 'F', 0, 0, 0, 0, 'R', 'M', 'I', 'D', 'd', 'a', 't', 'a', 0, 0, 0, 0};
    riff.insert(riff.end(), whole.begin(), whole.end());
    CHECK_EQ(ReadMidi(riff).tracks.size(), size_t(1));
    CHECK_EQ(LoadScore(riff).tracks.size(), size_t(1));
    // A time signature part-way through: 4/4, then 6/8 from bar 2.
    Trk sig;
    sig.TimeSig(0, 4, 2);
    sig.TimeSig(1920, 6, 3);
    for (int i = 0; i < 10; i++) sig.Note(uint32_t(i) * 480, 480, 60);
    const Score sg = ReadMidi(midiFile(0, 480, {sig}));
    CHECK_EQ(sg.Bars(), 3);
    CHECK_EQ(sg.masterBars[1].numerator, 6);
    CHECK_EQ(sg.masterBars[1].denominator, 8);
    CHECK(barsAddUp(sg));
}

}  // namespace

void RunMidiTests() {
    testFormat0();
    testFormat1();
    testChordTieTriplet();
    testPianoStaves();
    testVoices();
    testShortNotes();
    testGuitarAndBass();
    testFingering();
    testPerformance();
    testGrid();
    testOddFiles();
}
