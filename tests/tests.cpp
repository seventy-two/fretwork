// shredline's tests: everything but the window. Builds on Windows (in
// build.bat) and Linux (make test).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "colours.h"
#include "gp.h"
#include "highway.h"
#include "piano.h"
#include "sing.h"
#include "layout.h"
#include "notation.h"
#include "playorder.h"
#include "scoreview.h"
#include "sequence.h"
#include "tests.h"

int failures = 0, checks = 0;

using namespace fw;

namespace {

MasterBar bar(int num = 4, int den = 4) {
    MasterBar m;
    m.numerator = num;
    m.denominator = den;
    return m;
}

Score scoreOf(std::vector<MasterBar> bars) {
    Score s;
    s.masterBars = std::move(bars);
    Track t;
    t.staves.emplace_back();
    t.staves[0].tuning = {64, 59, 55, 50, 45, 40};
    s.tracks.push_back(t);
    Finish(s);
    return s;
}

std::string order(const Score& s) {
    std::string out;
    for (const auto& p : PlayOrder(s)) out += std::to_string(p.bar + 1) + " ";
    if (!out.empty()) out.pop_back();
    return out;
}

void testSpell() {
    Spelling c = Spell(60, 0);
    CHECK_EQ(c.step, 0);
    CHECK_EQ(c.octave, 4);
    CHECK_EQ(c.alter, 0);
    Spelling fs = Spell(66, 1);  // F# in G
    CHECK_EQ(fs.step, 3);
    CHECK_EQ(fs.alter, 1);
    Spelling bb = Spell(70, -1);  // Bb in F
    CHECK_EQ(bb.step, 6);
    CHECK_EQ(bb.alter, -1);
    Spelling cs = Spell(61, 0);  // C# in C (sharps by default)
    CHECK_EQ(cs.step, 0);
    CHECK_EQ(cs.alter, 1);
    Spelling db = Spell(61, 0, -1);  // the file says flat
    CHECK_EQ(db.step, 1);
    CHECK_EQ(db.alter, -1);
    Spelling eb = Spell(63, -3);  // Eb in Eb
    CHECK_EQ(eb.step, 2);
    CHECK_EQ(eb.alter, -1);
    Spelling fn = Spell(65, 1);  // F natural in G
    CHECK_EQ(fn.step, 3);
    CHECK_EQ(fn.alter, 0);
    Spelling cb = Spell(59, -7);  // Cb in Cb major: written Cb5? no, Cb4 sounds B3
    CHECK_EQ(cb.step, 0);
    CHECK_EQ(cb.alter, -1);
    CHECK_EQ(cb.octave, 4);
    Spelling bs = Spell(60, 7);  // B#3 in C# major
    CHECK_EQ(bs.step, 6);
    CHECK_EQ(bs.alter, 1);
    CHECK_EQ(bs.octave, 3);
}

void testStaffLines() {
    CHECK_EQ(StaffLine(Spell(64, 0), Clef::Treble), 0);  // E4 bottom line
    CHECK_EQ(StaffLine(Spell(77, 0), Clef::Treble), 8);  // F5 top line
    CHECK_EQ(StaffLine(Spell(60, 0), Clef::Treble), -2);  // middle C, a ledger line
    CHECK_EQ(StaffLine(Spell(43, 0), Clef::Bass), 0);  // G2
    CHECK_EQ(StaffLine(Spell(57, 0), Clef::Bass), 8);  // A3
    auto sharps = KeyAccidentalLines(2, Clef::Treble);
    CHECK_EQ(sharps.size(), size_t(2));
    CHECK_EQ(sharps[0], 8);
    CHECK_EQ(sharps[1], 5);
    CHECK_EQ(KeyAccidentalLines(-1, Clef::Bass)[0], 2);
}

void testBarAccidentals() {
    BarAccidentals acc(0);
    CHECK_EQ(acc.Show(Spell(61, 0)), 1);  // C#: a sharp
    CHECK_EQ(acc.Show(Spell(61, 0)), BarAccidentals::kNone);  // again: none
    CHECK_EQ(acc.Show(Spell(60, 0)), 0);  // back to C: a natural
    CHECK_EQ(acc.Show(Spell(73, 0)), 1);  // C#5: another octave, shown
    BarAccidentals g(1);
    CHECK_EQ(g.Show(Spell(66, 1)), BarAccidentals::kNone);  // F# in G
    CHECK_EQ(g.Show(Spell(65, 1)), 0);  // F natural
}

void testWritten() {
    Staff st;
    st.tuning = {64, 59, 55, 50, 45, 40};
    st.transpose = -12;
    CHECK_EQ(WrittenPitch(st, 40), 52);
    CHECK(DefaultClef(st) == Clef::Treble);
    Staff bass;
    bass.tuning = {43, 38, 33, 28};
    bass.transpose = -12;
    CHECK(DefaultClef(bass) == Clef::Bass);
}

void testPlayOrder() {
    // Plain.
    CHECK_EQ(order(scoreOf({bar(), bar(), bar()})), std::string("1 2 3"));
    // A repeat: bars 2–3 twice.
    {
        auto b = std::vector<MasterBar>{bar(), bar(), bar(), bar()};
        b[1].repeatStart = true;
        b[2].repeatCount = 2;
        CHECK_EQ(order(scoreOf(b)), std::string("1 2 3 2 3 4"));
    }
    // Three times.
    {
        auto b = std::vector<MasterBar>{bar(), bar()};
        b[0].repeatStart = true;
        b[0].repeatCount = 3;
        CHECK_EQ(order(scoreOf(b)), std::string("1 1 1 2"));
    }
    // Alternate endings: 1 2 [1. 3] [2. 4] 5.
    {
        auto b = std::vector<MasterBar>{bar(), bar(), bar(), bar(), bar()};
        b[0].repeatStart = true;
        b[2].alternateEndings = 1;
        b[2].repeatCount = 2;
        b[3].alternateEndings = 2;
        CHECK_EQ(order(scoreOf(b)), std::string("1 2 3 1 2 4 5"));
    }
    // D.S. al Coda: 1 [segno]2 3[to coda] 4[D.S. al coda] [coda]5.
    {
        auto b = std::vector<MasterBar>{bar(), bar(), bar(), bar(), bar()};
        b[1].directions = {Direction::Segno};
        b[2].directions = {Direction::DaCoda};
        b[3].directions = {Direction::DalSegnoAlCoda};
        b[4].directions = {Direction::Coda};
        CHECK_EQ(order(scoreOf(b)), std::string("1 2 3 4 2 3 5"));
    }
    // D.C. al Fine.
    {
        auto b = std::vector<MasterBar>{bar(), bar(), bar()};
        b[1].directions = {Direction::Fine};
        b[2].directions = {Direction::DaCapoAlFine};
        CHECK_EQ(order(scoreOf(b)), std::string("1 2 3 1 2"));
    }
}

void testSequenceTiming() {
    auto b = std::vector<MasterBar>{bar(), bar(3, 4), bar()};
    b[0].tempos.push_back({0, 120, {}});
    b[2].tempos.push_back({0, 60, {}});
    Score s = scoreOf(b);
    Sequence q = BuildSequence(s);
    CHECK_EQ(q.plays.size(), size_t(3));
    CHECK(std::fabs(q.plays[1].sec - 2.0) < 1e-9);    // 4 beats at 120
    CHECK(std::fabs(q.plays[2].sec - 3.5) < 1e-9);    // + 3 beats
    CHECK(std::fabs(q.length - 7.5) < 1e-9);          // + 4 beats at 60
    CHECK_EQ(q.PlayAt(2.1), 1);
    CHECK(std::fabs(q.WrittenTick(s, 2.5) - (s.masterBars[1].start + 960)) < 1e-6);
    CHECK_EQ(q.FirstPlayOf(2), 2);
    // Clicks: a beat each.
    int ons = 0;
    for (const auto& e : q.clicks) ons += e.type == Event::On;
    CHECK_EQ(ons, 11);
}

void testTempoRamp() {
    // 120 ramping to 60 over a 4/4 bar: between 2 s (all at 120) and 4 s (all
    // at 60), about 2.8 s (the harmonic mean, 80 bpm, is 3 s; steps of 16 run
    // a little fast).
    auto b = std::vector<MasterBar>{bar(), bar()};
    b[0].tempos.push_back({0, 120, {}, true});
    b[1].tempos.push_back({0, 60, {}});
    Score s = scoreOf(b);
    Sequence q = BuildSequence(s);
    CHECK_EQ(q.plays.size(), size_t(2));
    if (q.plays.size() == 2) CHECK(q.plays[1].sec > 2.7 && q.plays[1].sec < 3.0);
    CHECK(std::fabs(q.length - q.plays[1].sec - 4.0) < 1e-6);  // then steady at 60
}

void testSwing() {
    // Two eighths in a swung bar: the second starts two-thirds into the beat.
    auto b = std::vector<MasterBar>{bar(1, 4)};
    b[0].tempos.push_back({0, 60, {}});
    b[0].tripletFeel = TripletFeel::Eighth;
    Score s = scoreOf(b);
    auto& beats = s.tracks[0].staves[0].bars[0].voices[0].beats;
    beats.clear();
    for (int i = 0; i < 2; i++) {
        Beat bt;
        bt.duration = 8;
        Note n;
        n.string = 1;
        n.fret = i;
        bt.notes.push_back(n);
        beats.push_back(bt);
    }
    Finish(s);
    Sequence q = BuildSequence(s);
    std::vector<double> ons;
    for (const auto& e : q.events)
        if (e.type == Event::On) ons.push_back(e.time);
    CHECK_EQ(ons.size(), size_t(2));
    if (ons.size() == 2) CHECK(std::fabs(ons[1] - 2 / 3.0) < 0.01);
}

void testLyrics() {
    auto v = Syllables("[Verse 1] Hel-lo  there my+friend__\n[Chorus]la");
    const char* want[] = {"", "Hel-", "lo", "", "there", "my friend", "la"};  // as alphaTab
    CHECK_EQ(v.size(), sizeof want / sizeof *want);
    for (size_t i = 0; i < v.size() && i < 7; i++) CHECK(v[i] == want[i]);
}

void testText() {
    // Windows-1251 beside ASCII, and Windows-1252 accents.
    CHECK(ToUtf8("\xD1\xEF\xE5\xF6\xE8\xE0\xEB\xFC\xED\xEE vk.com/angelvivaldi") == "\xD0\xA1\xD0\xBF\xD0\xB5\xD1\x86\xD0\xB8\xD0\xB0\xD0\xBB\xD1\x8C\xD0\xBD\xD0\xBE vk.com/angelvivaldi");
    CHECK(ToUtf8("H\xE9l\xE8ne Gr\xF6\xDF" "e") == "H\xC3\xA9l\xC3\xA8ne Gr\xC3\xB6\xC3\x9F" "e");
}

void testHarmonics() {
    CHECK_EQ(HarmonicInterval(HarmonicValueOfFrets(12)), 12);
    CHECK_EQ(HarmonicInterval(HarmonicValueOfFrets(7)), 19);
    CHECK_EQ(HarmonicInterval(HarmonicValueOfFrets(5)), 24);
    CHECK_EQ(HarmonicInterval(HarmonicValueOfFrets(3)), 31);
    CHECK_EQ(HarmonicInterval(HarmonicValueOfFrets(2)), 36);
}

}  // namespace

// How far out a bar that doesn't add up is, as the page says it.
void testOutBy() {
    CHECK(OutByText(0).empty());
    CHECK(OutByText(480) == "1/8 over");
    CHECK(OutByText(-240) == "1/16 short");
    CHECK(OutByText(1440) == "3/8 over");
    CHECK(OutByText(-320) == "1/12 short");      // a triplet eighth
    CHECK(OutByText(3840) == "1 whole note over");
    CHECK(OutByText(-7680) == "2 whole notes short");
}

void RunEditTests();
void RunWriterTests();
void RunWemTests();
void RunDrumTests();
void RunStateTests();
void RunLoopTests();
void RunSyncTests();

void testCursorPath() {
    // The cursor runs on from a bar's last note to the next bar's first note,
    // over the barline and a time signature change, without a jump.
    Score s = scoreOf({bar(), bar(3, 4), bar()});
    for (auto& b : s.tracks[0].staves[0].bars) {
        b.voices[0].beats.clear();
        Beat bt;
        bt.duration = 4;
        Note n;
        n.string = 1;
        bt.notes.push_back(n);
        for (int i = 0; i < 3; i++) b.voices[0].beats.push_back(bt);
    }
    Finish(s);
    LayoutOptions o;
    o.tracks = {{0, true, true}};
    o.width = 2000;
    Layout L = LayoutScore(s, o);
    CHECK_EQ(L.systems.size(), size_t(1));
    if (L.systems.size() != 1 || L.systems[0].bars.size() != 3) return;
    const auto& bars = L.systems[0].bars;
    for (int i = 0; i < 2; i++) {
        int d = s.masterBars[size_t(i)].Duration();
        float end = bars[size_t(i)].XAt(d - 1, d), next = bars[size_t(i + 1)].XAt(0, s.masterBars[size_t(i + 1)].Duration());
        CHECK(next - end < 1.0f);
        CHECK(end > bars[size_t(i)].XAt(d - 960, d));
    }
}

// A beat of one note, for the highway tests.
Beat hwBeat(int string, int fret, int duration) {
    Beat bt;
    bt.duration = duration;
    Note n;
    n.string = string;
    n.fret = fret;
    bt.notes.push_back(n);
    return bt;
}

// A track's highway from bars of beats, at a tempo.
Highway highwayOf(const std::vector<std::vector<Beat>>& bars, double tempo) {
    std::vector<MasterBar> mb(bars.size(), bar());
    mb[0].tempos.push_back({0, tempo, {}});
    Score s = scoreOf(mb);
    for (size_t i = 0; i < bars.size(); i++) s.tracks[0].staves[0].bars[i].voices[0].beats = bars[i];
    Finish(s);
    Sequence q = BuildSequence(s);
    return BuildHighway(s, q, 0);
}

// The pitch wheel's highest point on a string's channel, and when.
std::pair<double, int> wheelPeak(const Sequence& q) {
    std::pair<double, int> best{0, 8192};
    for (const auto& e : q.events)
        if (e.type == Event::Wheel && e.wheel > best.second) best = {e.time, e.wheel};
    return best;
}

void testTiedBend() {
    // At 60 bpm: an eighth bent a whole tone and back (as Guitar Pro 5
    // writes it, the shape on the first note only) tied on to an eighth
    // and a quarter. The bend is over all three, two seconds: it peaks
    // in the middle, not inside the first eighth.
    auto make = [](bool ownBends) {
        std::vector<MasterBar> mb{bar()};
        mb[0].tempos.push_back({0, 60, {}});
        Score s = scoreOf(mb);
        std::vector<Beat> beats{hwBeat(3, 7, 8), hwBeat(3, 7, 8), hwBeat(3, 7, 4), hwBeat(3, 9, 2)};
        beats[0].notes[0].bend = {{0, 0}, {30, 4}, {60, 0}};
        beats[1].notes[0].tieDestination = beats[2].notes[0].tieDestination = true;
        if (ownBends) {
            // Guitar Pro 6 on: each tied note has its own part of it.
            beats[0].notes[0].bend = {{0, 0}, {60, 4}};
            beats[1].notes[0].bend = {{0, 4}, {60, 0}};
        }
        s.tracks[0].staves[0].bars[0].voices[0].beats = beats;
        Finish(s);
        return BuildSequence(s);
    };
    auto whole = wheelPeak(make(false));
    CHECK(whole.second > 8192 + 8192 / kWheelRange * 2 * 9 / 10);
    CHECK(whole.first > 0.9 && whole.first < 1.05);
    // Each note's own bend is still its own: up by the end of the first
    // eighth, back by the end of the second.
    auto own = wheelPeak(make(true));
    CHECK(own.first > 0.4 && own.first < 0.55);
    const Sequence q = make(true);
    int at = 8192;
    for (const auto& e : q.events)
        if (e.type == Event::Wheel && e.time < 1.2) at = e.wheel;
    CHECK(at < 8192 + 200);
}

void testTiedVibrato() {
    // At 60 bpm an eighth with vibrato tied on to a quarter and a half
    // (Guitar Pro 5 marks the first only): it wobbles to the end, 3.5 s.
    std::vector<MasterBar> mb{bar(), bar()};
    mb[0].tempos.push_back({0, 60, {}});
    Score s = scoreOf(mb);
    std::vector<Beat> beats{hwBeat(1, 17, 4), hwBeat(1, 17, 4), hwBeat(1, 17, 8), hwBeat(1, 17, 8), hwBeat(1, 17, 4)};
    beats[2].notes[0].vibrato = true;
    beats[3].notes[0].tieDestination = true;
    beats[4].notes[0].tieDestination = true;
    std::vector<Beat> two{hwBeat(1, 17, 1)};
    two[0].notes[0].tieDestination = true;
    s.tracks[0].staves[0].bars[0].voices[0].beats = beats;
    s.tracks[0].staves[0].bars[1].voices[0].beats = two;
    Finish(s);
    Sequence q = BuildSequence(s);
    int late = 0;
    for (const auto& e : q.events)
        if (e.type == Event::Wheel && e.time > 4.5 && e.time < 7.9 && e.wheel != 8192) late++;
    CHECK(late > 10);
}

void testSlideIntoTie() {
    // At 60 bpm, a quarter 12 slid (legato) into an eighth 17 with
    // vibrato, tied on to a quarter and a half: the 12 isn't let go, nor
    // picked again, until the tie ends at 4 s, and it wobbles to the end.
    std::vector<MasterBar> mb{bar(), bar()};
    mb[0].tempos.push_back({0, 60, {}});
    Score s = scoreOf(mb);
    std::vector<Beat> beats{hwBeat(1, 12, 4), hwBeat(1, 17, 8), hwBeat(1, 17, 4), hwBeat(1, 17, 2)};
    beats[0].notes[0].slideOut = Slide::Legato;
    beats[1].notes[0].vibrato = true;
    beats[2].notes[0].tieDestination = beats[3].notes[0].tieDestination = true;
    s.tracks[0].staves[0].bars[0].voices[0].beats = beats;
    s.tracks[0].staves[0].bars[1].voices[0].beats = {hwBeat(1, 5, 1)};
    Finish(s);
    Sequence q = BuildSequence(s);
    int ons = 0, late = 0;
    double off = 0;
    for (const auto& e : q.events) {
        if (e.time > 3.9) continue;
        if (e.type == Event::On) ons++;
        if (e.type == Event::Off) off = std::max(off, e.time);
        if (e.type == Event::Wheel && e.time > 2.5 && e.time < 3.9) late++;
    }
    CHECK_EQ(ons, 1);
    CHECK(off == 0 || off > 3.9);
    CHECK(late > 10);
}

void testSlideChain() {
    // At 60 bpm: 1 slid (legato) to 2, tied, slid to 9, slid to 7, then
    // a 5 a bar on; and a 7 tied on whose tied note slides off down.
    // Only the 1 and the 5 are picked; the wheel ends up on the 7.
    std::vector<MasterBar> mb{bar(), bar(), bar()};
    mb[0].tempos.push_back({0, 60, {}});
    Score s = scoreOf(mb);
    std::vector<Beat> one{hwBeat(1, 1, 8), hwBeat(1, 2, 8), hwBeat(1, 2, 4), hwBeat(1, 9, 4), hwBeat(1, 7, 4)};
    one[0].notes[0].slideOut = one[2].notes[0].slideOut = one[3].notes[0].slideOut = Slide::Legato;
    one[2].notes[0].tieDestination = true;
    std::vector<Beat> two{hwBeat(1, 5, 2), hwBeat(1, 5, 2)};
    two[1].notes[0].tieDestination = true;
    two[1].notes[0].slideOut = Slide::OutDown;
    s.tracks[0].staves[0].bars[0].voices[0].beats = one;
    s.tracks[0].staves[0].bars[1].voices[0].beats = two;
    s.tracks[0].staves[0].bars[2].voices[0].beats = {hwBeat(1, 3, 1)};
    Finish(s);
    Sequence q = BuildSequence(s);
    int ons = 0;
    double last = 0, lowest = 0;
    for (const auto& e : q.events) {
        if (e.type == Event::On && e.time < 7.9) ons++;
        if (e.type == Event::Wheel && e.time < 3.99) last = (e.wheel - 8192) * double(kWheelRange) / 8192;
        if (e.type == Event::Wheel && e.time > 6 && e.time < 8) lowest = std::min(lowest, (e.wheel - 8192) * double(kWheelRange) / 8192);
    }
    CHECK_EQ(ons, 2);
    CHECK(std::fabs(last - 6) < 0.1);
    CHECK(lowest < -4);
}

void testSlideOffBeforeGrace() {
    // At 60 bpm: a 12 tied on and slid off down, then a grace 10 before
    // an 18 (Almost Easy, bar 8). The slide stops when the grace starts,
    // so the grace and the 18 are played at their own pitch, not bent.
    std::vector<MasterBar> mb{bar()};
    mb[0].tempos.push_back({0, 60, {}});
    Score s = scoreOf(mb);
    std::vector<Beat> beats{hwBeat(1, 12, 4), hwBeat(1, 12, 4), hwBeat(1, 10, 32), hwBeat(1, 18, 2)};
    beats[1].notes[0].tieDestination = true;
    beats[1].notes[0].slideOut = Slide::OutDown;
    beats[2].grace = Grace::BeforeBeat;
    s.tracks[0].staves[0].bars[0].voices[0].beats = beats;
    Finish(s);
    Sequence q = BuildSequence(s);
    double grace = -1, offTwelve = 0, bentAfter = 0;
    int bent = 0;
    for (const auto& e : q.events)
        if (e.type == Event::On && grace < 0 && e.time > 1) grace = e.time;
    for (const auto& e : q.events) {
        if (e.type == Event::Wheel && e.wheel < 8192 - 100) bent++;
        if (e.type == Event::Wheel && e.time >= grace) bentAfter = std::max(bentAfter, std::fabs(e.wheel - 8192.0));
        if (e.type == Event::Off && e.time < grace + 1e-6) offTwelve = std::max(offTwelve, e.time);
    }
    CHECK(grace > 1.9 && grace < 2);
    CHECK(bent > 3);  // it does slide off
    CHECK(bentAfter < 1);
    CHECK(offTwelve <= grace);
}

void testHighway() {
    // A repeated bar at 60 bpm: 5 hammered to 7, the 7 tied over a half.
    auto b = std::vector<MasterBar>{bar()};
    b[0].tempos.push_back({0, 60, {}});
    b[0].repeatStart = true;
    b[0].repeatCount = 2;
    Score s = scoreOf(b);
    auto& beats = s.tracks[0].staves[0].bars[0].voices[0].beats;
    beats.clear();
    int frets[3] = {5, 7, 7};
    for (int i = 0; i < 3; i++) {
        Beat bt;
        bt.duration = i == 2 ? 2 : 4;
        Note n;
        n.string = 1;
        n.fret = frets[i];
        n.hammerPullOrigin = i == 0;
        n.tieDestination = i == 2;
        bt.notes.push_back(n);
        beats.push_back(bt);
    }
    Finish(s);
    Sequence q = BuildSequence(s);
    Highway h = BuildHighway(s, q, 0);
    CHECK_EQ(h.strings, 6);
    CHECK_EQ(h.gems.size(), size_t(4));  // two a time round, the tie joined on
    if (h.gems.size() == 4) {
        CHECK(std::fabs(h.gems[1].sec - 1) < 1e-6 && std::fabs(h.gems[1].endSec - 4) < 1e-6);
        CHECK_EQ(h.gems[1].mark, std::string("h"));
        CHECK(h.gems[1].legato && h.gems[1].from == 0);  // joined to the 5 it's hammered from
        CHECK(!h.gems[0].legato && h.gems[0].from < 0 && h.gems[0].mark.empty());
        CHECK(std::fabs(h.gems[2].sec - 4) < 1e-6);
        CHECK_EQ(h.gems[2].fret, 5);
        CHECK_EQ(h.gems[3].from, 2);
        CHECK(!h.gems[2].repeat && !h.gems[3].repeat);
    }
    CHECK_EQ(h.lines.size(), size_t(8));  // a bar line and three beats, twice
    CHECK(BuildHighway(s, q, 3).gems.empty());
    float lo = 0, hi = 0;
    CHECK(FretWindow(h, 0, 1.5, lo, hi));  // frets 5 and 7, and a little room
    CHECK(std::fabs(lo - 3.5f) < 1e-6 && std::fabs(hi - 7.5f) < 1e-6);
    CHECK(!FretWindow(h, 10, 12, lo, hi));
    CHECK_EQ(h.positions.size(), size_t(1));  // the hand never moves
    if (!h.positions.empty()) CHECK(h.positions[0].fret == 5 && h.positions[0].span == 4);
    CHECK_EQ(PositionAt(h, -1), -1);
    CHECK_EQ(PositionAt(h, 3), 0);
    CHECK(NextGem(h, 1.5) == &h.gems[2] && NextGem(h, 9) == nullptr);
    CHECK_EQ(BarsBetween(h, 0, 5), 1);  // the bar line at 4 s, not the one at 0
    CHECK_EQ(BarsBetween(h, -1, 5), 2);

    Perspective p = MakePerspective(0, 0, 1000, 600, 80, 2);
    CHECK(std::fabs(p.Y(0) - 520) < 1e-3);
    CHECK(p.Y(2) < p.Y(1) && p.Y(1) < p.Y(0) && p.Y(2) >= 0);
    CHECK(std::fabs(p.Scale(2) - 0.25f) < 1e-4);
    CHECK(p.X(-1, 1) > p.X(-1, 0) && p.X(1, 1) < p.X(1, 0));
    CHECK(LaneAcross(1, 6) < LaneAcross(6, 6) && std::fabs(LaneAcross(1, 6) + LaneAcross(6, 6)) < 1e-6);
}

void testHighwayCamera() {
    auto near = [](float a, float b) { return std::fabs(a - b) < 0.05f; };
    // Looking straight down the highway it's the lanes' perspective: the
    // origin where it's put, the floor shrinking towards the horizon.
    Camera c = MakeCamera(800, 0, 0, 500, 600, 100);
    Camera::Point o = c.Project(0, 0, 0);
    CHECK(near(o.x, 500) && near(o.y, 600) && near(o.scale, 1));
    Camera::Point p = c.Project(100, 50, 0);
    CHECK(near(p.x, 600) && near(p.y, 550) && near(p.scale, 1));
    p = c.Project(0, 0, c.Away(3));
    CHECK(near(p.x, 500) && near(p.y, 100 + 500 * 0.25f) && near(p.scale, 0.25f));
    p = c.Project(100, 40, c.Away(1));
    CHECK(near(p.x, 550) && near(p.y, 350 - 20));
    CHECK(c.Project(0, 0, -2000).scale == 0);  // behind it
    // Turned and tilted: the origin and the horizon stay put…
    Camera t = MakeCamera(800, 0.12f, 0.14f, 500, 600, 100);
    o = t.Project(0, 0, 0);
    CHECK(near(o.x, 500) && near(o.y, 600) && near(o.scale, 1));
    CHECK(std::fabs(t.Project(0, 0, t.Away(5)).scale - 1 / 6.0f) < 1e-4);
    CHECK(std::fabs(t.Project(0, 0, 1e7f).y - 100) < 0.5f && std::fabs(t.Project(-3000, 0, 1e7f).y - 100) < 0.5f);
    CHECK(std::fabs(t.Project(0, 0, t.Away(1)).y - 350) < 0.05f);
    // …the right of the neck is nearer, so bigger and lower; the highway
    // runs off to the right…
    CHECK(t.Project(300, 0, 0).scale > 1 && t.Project(-300, 0, 0).scale < 1);
    CHECK(t.Project(300, 0, 0).y > 600 && t.Project(-300, 0, 0).y < 600);
    CHECK(t.Project(0, 0, 1e7f).x > 550);
    // …and looking down, things standing up lean away from the middle.
    CHECK(t.Project(300, 200, 0).x > t.Project(300, 0, 0).x && t.Project(-300, 200, 0).x < t.Project(-300, 0, 0).x);
    CHECK(t.Project(0, 200, 0).y < 600 - 185 && t.Project(0, 200, 0).y > 600 - 200 && t.Project(0, 200, 0).scale > 1);
}

void testHighwayRuns() {
    // Tremolo picking, palm muted at first: only the changes of fret are
    // numbered, and each bar starts afresh.
    std::vector<Beat> one, two;
    int run[8] = {14, 14, 14, 14, 12, 12, 15, 15};
    for (int i = 0; i < 8; i++) {
        one.push_back(hwBeat(6, run[i], 8));
        one.back().notes[0].palmMute = i < 4;
    }
    // Then: 15 again, slid up to 19, a tapped 22, and a bend held.
    for (int f : {15, 15, 19, 22}) two.push_back(hwBeat(6, f, 8));
    two[1].notes[0].slideOut = Slide::Shift;
    two[3].tap = true;
    two.push_back(hwBeat(6, 19, 2));
    two.back().notes[0].bend = {{0, 0}, {60, 4}};
    two.back().notes[0].vibrato = true;
    Highway h = highwayOf({one, two}, 240);
    CHECK_EQ(h.gems.size(), size_t(13));
    if (h.gems.size() == 13) {
        bool rep[13] = {false, true, true, true, false, true, false, true, false, true, false, false, false};
        for (int i = 0; i < 13; i++) CHECK_EQ(h.gems[size_t(i)].repeat, rep[i]);
        CHECK_EQ(h.gems[0].detail, std::string("P.M."));  // said once, where it starts
        CHECK(h.gems[1].detail.empty() && h.gems[1].palmMute);
        CHECK(h.gems[4].detail.empty() && !h.gems[4].palmMute);
        // The mute is one stretch: each muted note runs on to the next, and
        // the last lets go at its own end, where the open notes start.
        for (size_t i = 0; i < 3; i++) CHECK(h.gems[i].muteJoins && h.gems[i].muteEnd == h.gems[i + 1].sec);
        CHECK(!h.gems[3].muteJoins && h.gems[3].muteEnd == h.gems[3].endSec && h.gems[3].muteEnd <= h.gems[4].sec + 1e-9);
        CHECK(!h.gems[4].muteJoins && h.gems[4].muteEnd == 0);
        // The slide is marked on the note it arrives at, which is picked again.
        CHECK(h.gems[9].mark.empty() && h.gems[9].slideTo == 1);
        CHECK_EQ(h.gems[10].mark, std::string("/"));
        CHECK(h.gems[10].from == 9 && !h.gems[10].legato);
        CHECK_EQ(h.gems[11].mark, std::string("T"));
        CHECK(h.gems[11].tap && h.gems[11].legato);
        CHECK_EQ(h.gems[12].detail, std::string("\xE2\x86\x91" "full ~"));
        CHECK(h.gems[12].vibrato && !h.gems[12].repeat);
    }
    // The hand: at 12, then up for the 19. The tap isn't its business.
    CHECK_EQ(h.positions.size(), size_t(2));
    if (h.positions.size() == 2) {
        CHECK(h.positions[0].fret == 12 && h.positions[0].span == 4);
        CHECK(h.positions[1].fret >= 14 && h.positions[1].fret <= 19);
        // It goes as soon as the last 12 is played: the 15s are under it either way.
        CHECK(std::fabs(h.positions[1].sec - h.gems[6].sec) < 1e-6);
        CHECK_EQ(PositionAt(h, h.gems[10].sec), 1);
    }
    // The frets shown: everything in two seconds fits in a dozen frets.
    float lo = 0, hi = 0;
    CHECK(FretWindow(h, 0, 2, lo, hi));
    CHECK(std::fabs(lo - 10.5f) < 1e-6 && std::fabs(hi - 22.5f) < 1e-6);

    // A legato slide isn't picked; a pull-off says p.
    std::vector<Beat> three;
    for (int f : {5, 8, 7, 5}) three.push_back(hwBeat(3, f, 4));
    three[0].notes[0].slideOut = Slide::Legato;
    three[1].notes[0].slideOut = Slide::Legato;
    three[2].notes[0].hammerPullOrigin = true;
    Highway g = highwayOf({three}, 120);
    CHECK_EQ(g.gems.size(), size_t(4));
    if (g.gems.size() == 4) {
        CHECK_EQ(g.gems[1].mark, std::string("/"));
        CHECK(g.gems[1].legato && g.gems[1].from == 0);
        CHECK_EQ(g.gems[2].mark, std::string("\\"));
        CHECK_EQ(g.gems[3].mark, std::string("p"));
        CHECK(g.gems[3].legato && g.gems[3].from == 2);
    }

    // A chugged riff at 120: the low string muted, an open chord between
    // the chugs, then a rest. The mute holds its own string through the
    // chord (which isn't muted), lets go at the rest, and is named again
    // when it comes back.
    std::vector<Beat> chug;
    for (int i = 0; i < 4; i++) {
        chug.push_back(hwBeat(1, 0, 8));
        chug.back().notes[0].palmMute = i != 2;
    }
    Note fifth;  // the chord: the low string open and a fifth over it, ringing
    fifth.string = 2;
    fifth.fret = 2;
    chug[2].notes.push_back(fifth);
    Beat rest;
    rest.duration = 2;
    chug.push_back(rest);
    std::vector<Beat> back{hwBeat(1, 0, 8), hwBeat(2, 2, 8), hwBeat(1, 3, 8), hwBeat(1, 3, 8)};
    back[0].notes[0].palmMute = back[1].notes[0].palmMute = back[2].notes[0].palmMute = true;
    Highway m = highwayOf({chug, back}, 120);
    CHECK_EQ(m.gems.size(), size_t(9));
    if (m.gems.size() == 9) {
        // 0 1 | 2 3 (the chord) | 4 | rest | 5 6 7 8
        CHECK(m.gems[0].palmMute && m.gems[0].muteJoins && m.gems[0].muteEnd == m.gems[1].sec);
        CHECK(m.gems[1].palmMute && !m.gems[1].muteJoins && m.gems[1].muteEnd == m.gems[1].endSec);
        CHECK(!m.gems[2].palmMute && !m.gems[3].palmMute && m.gems[2].muteEnd == 0 && m.gems[3].muteEnd == 0);
        CHECK_EQ(m.gems[0].detail, std::string("P.M."));
        CHECK_EQ(m.gems[4].detail, std::string("P.M."));  // muted again after the chord
        CHECK(m.gems[4].palmMute && !m.gems[4].muteJoins);  // nothing for a second: it lets go
        CHECK_EQ(m.gems[5].detail, std::string("P.M."));
        // Each string has its own stretch: the fifth's string is muted for
        // one note, while the low string's mute runs under it to the next
        // low note. It's all one P.M., so it isn't named again.
        CHECK(m.gems[6].palmMute && !m.gems[6].muteJoins && m.gems[6].detail.empty());
        CHECK(m.gems[5].muteJoins && m.gems[5].muteEnd == m.gems[7].sec);
        CHECK(!m.gems[7].muteJoins && !m.gems[8].palmMute);
        // A muted note is never taken for the open one before it again.
        CHECK(!m.gems[8].repeat);
    }

    // Muted chugs on the low string with open notes on another between
    // them: the low string's mute is one stretch under the open notes, so
    // it's named once, not at every chug.
    std::vector<Beat> gallop;
    for (int i = 0; i < 8; i++) {
        gallop.push_back(i % 2 ? hwBeat(3, 5 + i, 8) : hwBeat(1, 0, 8));
        gallop.back().notes[0].palmMute = i % 2 == 0;
    }
    Highway ga = highwayOf({gallop}, 120);
    CHECK_EQ(ga.gems.size(), size_t(8));
    if (ga.gems.size() == 8) {
        CHECK_EQ(ga.gems[0].detail, std::string("P.M."));
        for (size_t i = 2; i < 8; i += 2) CHECK(ga.gems[i].palmMute && ga.gems[i].detail.empty() && ga.gems[i - 2].muteJoins);
        for (size_t i = 1; i < 8; i += 2) CHECK(!ga.gems[i].palmMute && ga.gems[i].muteEnd == 0);
    }

    // A chord with only one of its notes marked as muted is muted all
    // through, as tab writes P.M. over the whole beat.
    std::vector<Beat> part{hwBeat(1, 0, 4), hwBeat(1, 0, 4)};
    for (auto& bt : part) {
        Note up;
        up.string = 2;
        up.fret = 2;
        bt.notes.push_back(up);
    }
    part[0].notes[0].palmMute = true;
    Highway pc = highwayOf({part}, 120);
    CHECK_EQ(pc.gems.size(), size_t(4));
    if (pc.gems.size() == 4) {
        CHECK(pc.gems[0].palmMute && pc.gems[1].palmMute && pc.gems[0].chord);
        CHECK(pc.gems[0].detail == "P.M." && pc.gems[1].detail.empty());  // named once for the chord
        CHECK(!pc.gems[2].palmMute && !pc.gems[3].palmMute);
    }
    CHECK_EQ(g.positions.size(), size_t(1));
    if (!g.positions.empty()) CHECK(g.positions[0].fret == 5 && g.positions[0].span == 4);
}

void testHighwayHand() {
    // Barre chords up the neck: the hand goes with each shape, and a
    // strum of the same chord again is a repeat.
    auto chord = [](int root, int duration) {
        Beat bt = hwBeat(1, root, duration);
        for (int st = 2; st <= 3; st++) {
            Note n;
            n.string = st;
            n.fret = root + 2;
            bt.notes.push_back(n);
        }
        return bt;
    };
    std::vector<Beat> one{chord(7, 4), chord(7, 4), chord(9, 4), chord(9, 4)};
    Highway h = highwayOf({one}, 120);
    CHECK_EQ(h.gems.size(), size_t(12));
    if (h.gems.size() == 12) {
        CHECK(!h.gems[0].repeat && h.gems[3].repeat && h.gems[5].repeat && !h.gems[6].repeat && h.gems[11].repeat);
        CHECK(h.gems[0].chord);
    }
    CHECK_EQ(h.positions.size(), size_t(2));
    if (h.positions.size() == 2) CHECK(h.positions[0].fret == 7 && h.positions[1].fret == 9 && std::fabs(h.positions[1].sec - 1) < 1e-6);

    // A run that wanders within reach stays one position; one stray note
    // a fret out is a stretch, not a move.
    std::vector<Beat> two;
    for (int f : {12, 14, 15, 12, 14, 16, 14, 12}) two.push_back(hwBeat(5, f, 8));
    Highway r = highwayOf({two}, 120);
    CHECK_EQ(r.positions.size(), size_t(1));
    if (!r.positions.empty()) CHECK(r.positions[0].fret == 12 && r.positions[0].span == 5);

    // The frets shown: seven at least, round what's needed; they stay put
    // while that fits inside them.
    float lo = 0, hi = 0;
    CHECK(FollowFrets(11.5f, 15.5f, lo, hi) && lo == 10 && hi == 17);
    CHECK(!FollowFrets(10.5f, 16.5f, lo, hi) && lo == 10 && hi == 17);  // inside
    CHECK(FollowFrets(9.5f, 14.5f, lo, hi));  // a fret out below: they go down, and a bit further
    CHECK(std::fabs(lo - (9.5f - 2 * 2 / 3.0f)) < 1e-4 && std::fabs(hi - lo - 7) < 1e-4);
    CHECK(FollowFrets(12.5f, 16.5f, lo, hi) && std::fabs(lo - 11.5f) < 1e-4);  // and up likewise
    CHECK(FollowFrets(2.5f, 5.5f, lo, hi) && lo == 0.5f && hi == 7.5f);  // somewhere else: round the middle
    CHECK(FollowFrets(0, 2.5f, lo, hi) && lo == 0 && hi == 7);  // never past the nut
    CHECK(FollowFrets(0, 11, lo, hi) && lo == 0 && hi == 11);
    CHECK(!FollowFrets(0, 8.5f, lo, hi));  // up to three frets too wide is let be
    CHECK(FollowFrets(0, 6.5f, lo, hi) && hi == 7);  // more isn't
    // Only what's struck first when the notes ahead are too far apart.
    std::vector<Beat> far{hwBeat(1, 3, 4), hwBeat(1, 20, 4), hwBeat(1, 3, 4), hwBeat(1, 0, 4)};
    Highway w = highwayOf({far}, 120);
    CHECK(FretWindow(w, 0, 2, lo, hi));
    CHECK(std::fabs(lo - 1.5f) < 1e-6 && std::fabs(hi - 3.5f) < 1e-6);
    CHECK(!FretWindow(w, 1.4, 2, lo, hi));  // an open string alone asks for nothing
    // In a loop of the 20 and the 3 after it, the 3 before isn't coming
    // but the loop's start is, again; what doesn't fit is still left out.
    CHECK(FretWindow(w, 0.4, 2.4, lo, hi, 0.5, 1.5));
    CHECK(std::fabs(lo - 18.5f) < 1e-6 && std::fabs(hi - 20.5f) < 1e-6);
    std::vector<Beat> near{hwBeat(1, 5, 4), hwBeat(1, 9, 4), hwBeat(1, 12, 4), hwBeat(1, 22, 4)};
    Highway v = highwayOf({near}, 120);
    CHECK(FretWindow(v, 0.6, 2.1, lo, hi, 0, 1.5));  // from the 12: the loop's 5 and 9 come round, the 22 never does
    CHECK(std::fabs(lo - 3.5f) < 1e-6 && std::fabs(hi - 12.5f) < 1e-6);
}

void testHighwayLookAhead() {
    // Sixteenths at 240: sixteen a second, eight in the near quarter of
    // a two-second view, where six are comfortable.
    std::vector<Beat> fast, slow, faster;
    for (int i = 0; i < 16; i++) fast.push_back(hwBeat(6, 12 + i % 4, 16));
    for (int i = 0; i < 4; i++) slow.push_back(hwBeat(6, 12, 4));
    for (int i = 0; i < 32; i++) faster.push_back(hwBeat(6, 12 + i % 4, 32));
    Highway h = highwayOf({slow, slow, slow, slow, slow, slow, fast, fast, slow, slow, slow, slow, slow, slow, faster}, 240);
    CHECK(std::fabs(LookAhead(h, 0, 2) - 2) < 1e-6);
    CHECK(std::fabs(LookAhead(h, 6.5, 2) - 1.5) < 1e-6);  // in the run
    CHECK(std::fabs(LookAhead(h, 4, 2) - 1.5) < 1e-6);    // and before it arrives
    CHECK(std::fabs(LookAhead(h, 6.5, 1) - 1) < 1e-6);    // at half speed there's room already
    CHECK(std::fabs(LookAhead(h, 14.2, 2) - 1.2) < 1e-6);  // never less than 0.6 of it
    CHECK(std::fabs(LookAhead(Highway(), 0, 2) - 2) < 1e-6);
    CHECK(std::fabs(LookAhead(h, 4, 2, 2, 5.9) - 2) < 1e-6);  // looping the slow bars before the run
}

void testLoopRounds() {
    // Not looping: one round, of everything.
    Rounds r = LoopRounds(false, 10, 12, 5);
    CHECK_EQ(r.offsets.size(), size_t(1));
    CHECK(!r.loop && r.Has(3) && r.Has(30));
    // A 2 s loop with 5 s in view: it comes round again at 2, 4 and 6 s on
    // (the last only partly in view), and only what's in it is drawn.
    r = LoopRounds(true, 10, 12, 5);
    CHECK_EQ(r.offsets.size(), size_t(4));
    CHECK_EQ(r.offsets[0], 0.0);
    CHECK_EQ(r.offsets[1], 2.0);
    CHECK_EQ(r.offsets[3], 6.0);
    CHECK(r.loop && r.Has(10) && r.Has(11.9) && !r.Has(12) && !r.Has(9.9));
    // A very short loop is drawn no more than kMaxRounds times.
    r = LoopRounds(true, 1, 1.1, 9);
    CHECK_EQ(r.offsets.size(), size_t(kMaxRounds));
}

void testNoteNames() {
    CHECK(NoteName(40, false) == "E");
    CHECK(NoteName(42, false) == "F#");
    CHECK(NoteName(46, true) == "Bb");
    CHECK(NoteName(-1, false) == "B");
    // A tuning's strings are named with one kind of accidental: flats,
    // unless the lowest string is a C#, F# or G#.
    CHECK(FlatTuning({40, 45, 50, 55, 59, 64}));  // E standard: nothing to spell
    CHECK(FlatTuning({39, 44, 49, 54, 58, 63}));  // Eb standard
    CHECK(!FlatTuning({37, 44, 49, 54, 58, 63}));  // drop C#
    CHECK(!FlatTuning({30, 35, 40, 45, 50, 54, 59}));  // a seven-string from F#
    CHECK(FlatTuning({64, 59, 55, 50, 45, 39}));  // in any order
    CHECK(FlatTuning({}));
}

void testEightString() {
    // An eight-string split over two seven-string tracks, as Guitar Pro 5
    // needs: joined again, with a note written in both halves drawn once.
    auto b = std::vector<MasterBar>{bar(1, 4)};
    b[0].tempos.push_back({0, 60, {}});
    Score s;
    s.masterBars = b;
    for (int i = 0; i < 2; i++) {
        Track t;
        t.name = i == 0 ? "8 string (high 7)" : "8 string (low 7)";
        t.staves.emplace_back();
        t.staves[0].tuning = i == 0 ? std::vector<int>{64, 59, 55, 50, 45, 40, 35} : std::vector<int>{59, 55, 50, 45, 40, 35, 28};
        t.staves[0].bars.emplace_back();
        t.staves[0].bars[0].voices.emplace_back();
        Beat bt;
        bt.duration = 4;
        Note a;
        a.string = 1;
        a.fret = 3;  // the high half's low B, or the low half's low E
        bt.notes.push_back(a);
        if (i == 1) {
            Note same;
            same.string = 2;
            same.fret = 3;  // the low B again, as the high half has it
            bt.notes.push_back(same);
        }
        t.staves[0].bars[0].voices[0].beats.push_back(bt);
        s.tracks.push_back(t);
    }
    Finish(s);
    bool named = false;
    CHECK_EQ(PairTrack(s, 0, &named), 1);
    CHECK(named);
    CHECK_EQ(PairTrack(s, 1), -1);
    Sequence q = BuildSequence(s);
    Highway h = BuildHighway(s, q, 0, 1);
    CHECK_EQ(h.strings, 8);
    CHECK_EQ(h.pair, 1);
    if (h.tuning.size() == 8) CHECK(h.tuning[0] == 28 && h.tuning[1] == 35 && h.tuning[7] == 64);
    CHECK_EQ(h.gems.size(), size_t(2));
    if (h.gems.size() == 2) CHECK((h.gems[0].string == 1) != (h.gems[1].string == 1) && h.gems[0].fret == 3 && h.gems[1].fret == 3);
    CHECK_EQ(BuildHighway(s, q, 0).strings, 7);  // not joined unless asked
}

void RunRocksmithTests();
void RunMidiTests();

// Colours picked in the View lists: strings by their place, so the
// same colour lands on the same place whatever the instrument, and only
// readable settings count.
void testColours() {
    CHECK(StringSlot(1, 6) == 2 && StringSlot(6, 6) == 7);
    CHECK(StringSlot(1, 7) == 1 && StringSlot(2, 7) == 2);
    CHECK(StringSlot(1, 8) == 0 && StringSlot(8, 8) == 7);
    CHECK(StringSlot(1, 4) == 2 && StringSlot(4, 4) == 5);
    CHECK(StringSlot(1, 9) == 0);  // a ninth string shares the eighth's
    CHECK(HexOf(ImVec4(1, 0.5f, 0, 1)) == "#FF8000");
    SetChosenColours({{"string2", "#FF8000"}, {"hand1", "#00ff00"}, {"drum.snare", "#123456"}, {"drum.nope", "#FFFFFF"}, {"hand0", "red"}, {"string3", "#12345G"}});
    CHECK(Chosen().strings[2] == 0xFF8000 && Chosen().strings[3] == -1);
    CHECK(Chosen().hands[1] == 0x00FF00 && Chosen().hands[0] == -1);
    CHECK(Chosen().drums[size_t(Piece::Snare)] == 0x123456 && Chosen().drums[size_t(Piece::Kick)] == -1);
    SetChosenColours({});
    CHECK(Chosen().strings[2] == -1);
    // A preset fills its set only; a colour picked over it wins; on the
    // light theme it's darker; an unknown preset is passed over.
    SetChosenColours({{"preset.strings", "neon"}, {"string7", "#010203"}});
    CHECK(Chosen().strings[2] == 0xFF2E63 && Chosen().strings[7] == 0x010203);
    CHECK(Chosen().hands[0] == -1 && Chosen().drums[size_t(Piece::Snare)] == -1);
    SetChosenColours({{"preset.drums", "neon"}, {"preset.hands", "neon"}});
    CHECK(Chosen().drums[size_t(Piece::Snare)] == 0xFF2E63 && Chosen().drums[size_t(Piece::Kick)] == -1);
    CHECK(Chosen().hands[0] == 0x39FF14 && Chosen().hands[1] == 0x08F7FE && Chosen().strings[2] == -1);
    SetChosenColours({{"preset.strings", "pastel"}}, true);
    CHECK(Chosen().strings[2] != -1 && Chosen().strings[2] != 0xFFADAD && (Chosen().strings[2] >> 16) < 0xFF);
    SetChosenColours({{"preset.strings", "nope"}});
    CHECK(Chosen().strings[2] == -1);
    for (const auto& g : ColourPresets()) CHECK(!g.presets.empty() && FindPreset(g.presets[0].key) == &g.presets[0]);
    SetChosenColours({});
    // Mono's two hands are told apart: one light, one dark.
    {
        const ChosenColours m = PresetColours(*FindPreset("mono"), false);
        auto lum = [](unsigned rgb) { return 0.2126f * ((rgb >> 16) & 255) + 0.7152f * ((rgb >> 8) & 255) + 0.0722f * (rgb & 255); };
        CHECK(std::abs(lum(unsigned(m.hands[0])) - lum(unsigned(m.hands[1]))) > 60);
        // The default-like presets keep the B and D strings'.
        const ChosenColours n = PresetColours(*FindPreset("neon"), false);
        CHECK(n.hands[0] == n.strings[6] && n.hands[1] == n.strings[4]);
    }
}

void testSing() {
    // Which tracks are sung.
    Track t;
    t.staves.emplace_back();
    t.program = 81;  // a synth lead, as vocal tracks often are
    t.name = "Vocal";
    CHECK(IsVocal(t));
    t.name = "Lead Guitar";
    CHECK(!IsVocal(t));
    t.name = "Bruce";
    CHECK(!IsVocal(t));  // no lyrics, no voice
    t.program = 53;
    CHECK(IsVocal(t));

    // At 60 bpm, a beat a second: "Hel-lo world" over four beats, the last
    // a space (the word held on), a beat's rest, then "I Sing on".
    auto bars = std::vector<MasterBar>{bar(), bar()};
    bars[0].tempos.push_back({0, 60, {}});
    Score s = scoreOf(bars);
    Track& tr = s.tracks[0];
    tr.name = "Bruce";
    const char* words[2][4] = {{"Hel-", "lo", "world", " "}, {nullptr, "I", "Sing", "on"}};
    for (int bi = 0; bi < 2; bi++) {
        auto& beats = tr.staves[0].bars[size_t(bi)].voices[0].beats;
        beats.clear();
        for (int i = 0; i < 4; i++) {
            Beat bt;
            bt.duration = 4;
            if (words[bi][i]) {
                Note n;
                n.string = 3;
                n.fret = i;
                bt.notes.push_back(n);
                bt.lyric = words[bi][i];
            }
            beats.push_back(bt);
        }
    }
    Finish(s);
    CHECK(!IsVocal(tr));  // too few lyrics to tell by them alone
    Sequence q = BuildSequence(s);
    SingChart c = BuildSingChart(s, q, 0);
    CHECK_EQ(c.notes.size(), size_t(7));
    CHECK_EQ(c.syllables.size(), size_t(6));
    if (c.syllables.size() == 6) {
        CHECK(c.syllables[0].text == "Hel" && c.syllables[0].joined && !c.syllables[1].joined);
        // "world" lasts through the note held on a space.
        CHECK(std::fabs(c.syllables[2].sec - 2) < 1e-6 && std::fabs(c.syllables[2].endSec - 4) < 1e-6);
        CHECK(c.notes[3].syllable == 2);
    }
    // The rest is a breath: two lines; "Sing" so soon after "I" starts none.
    CHECK_EQ(c.lines.size(), size_t(2));
    if (c.lines.size() == 2) {
        CHECK(c.lines[0].first == 0 && c.lines[0].count == 3 && c.lines[1].count == 3);
        CHECK(std::fabs(c.lines[1].sec - 5) < 1e-6);
    }
    CHECK(c.lo < c.hi);
    // The line shown: the one sung, or the next in a gap, or the last.
    CHECK_EQ(LineAt(c, 1.0), 0);
    CHECK_EQ(LineAt(c, 4.5), 1);
    CHECK_EQ(LineAt(c, 99), 1);
    // Words into syllables, punctuation kept on the ends.
    auto split = [](const char* w) {
        std::string out;
        for (const auto& p : SplitWord(w)) out += (out.empty() ? "" : "|") + p;
        return out;
    };
    CHECK_EQ(split("lifetime"), std::string("life|time"));
    CHECK_EQ(split("yesterday,"), std::string("yes|ter|day,"));
    CHECK_EQ(split("forgotten"), std::string("for|got|ten"));
    CHECK_EQ(split("raging"), std::string("ra|ging"));
    CHECK_EQ(split("time"), std::string("time"));
    CHECK_EQ(split("lives"), std::string("lives"));
    CHECK_EQ(split("the"), std::string("the"));
    CHECK_EQ(split("table"), std::string("ta|ble"));
    CHECK_EQ(split("lonely"), std::string("lone|ly"));
    CHECK_EQ(split("forever"), std::string("fo|re|ver"));
    CHECK_EQ(split("something"), std::string("some|thing"));
    CHECK_EQ(split("(destiny)"), std::string("(des|ti|ny)"));
    // Lines to sing: timings, sections and backing vocals out.
    {
        FoundLyrics f;
        f.plain = "ignored";
        f.synced = "[00:48.10] In a lifetime (ooh) of decay\r\n\n[00:50.56]  [Chorus]\n[00:51.00] Sudden  cry\n";
        auto ls = LyricLines(f);
        CHECK_EQ(ls.size(), size_t(2));
        if (ls.size() == 2) CHECK(ls[0] == "In a lifetime of decay" && ls[1] == "Sudden cry");
        f.synced.clear();
        CHECK(LyricLines(f).size() == 1 && LyricLines(f)[0] == "ignored");
    }
    // Spread over notes: two phrases of four notes each, a breath between,
    // and a line the notes haven't room for left out.
    {
        std::vector<std::pair<double, double>> notes;
        for (int i = 0; i < 4; i++) notes.push_back({i * 0.5, i * 0.5 + 0.4});
        for (int i = 0; i < 4; i++) notes.push_back({4 + i * 0.5, 4 + i * 0.5 + 0.4});
        std::vector<std::string> lyric;
        std::vector<bool> starts;
        SpreadLyrics({"Hello my friend", "Sing it to me", "and this is a line too long to fit anywhere at all"}, notes, lyric, starts);
        CHECK(lyric[0] == "Hel-" && lyric[1] == "lo" && lyric[2] == "my" && lyric[3] == "friend");
        CHECK(lyric[4] == "Sing" && lyric[7] == "me");
        CHECK(starts[0] && starts[4] && !starts[1]);
        // Fewer notes than syllables: they share.
        SpreadLyrics({"wilderness"}, {{0, 0.4}, {0.5, 0.9}}, lyric, starts);
        CHECK(lyric.size() == 2 && lyric[0] == "wilder-" && lyric[1] == "ness");
        // One extra note holds the last syllable.
        SpreadLyrics({"go on"}, {{0, 0.4}, {0.5, 0.9}, {1.0, 1.4}}, lyric, starts);
        CHECK(lyric[0] == "go" && lyric[1] == "on" && lyric[2].empty());
    }
    // A chart with found lyrics uses them in place of its own, a line each.
    {
        FoundLyrics f;
        f.track = 0;
        f.plain = "Hello world\nI sing on";
        SingChart fc = BuildSingChart(s, q, 0, &f);
        CHECK(fc.found && fc.lines.size() == 2);
        if (fc.syllables.size() >= 2) CHECK(fc.syllables[0].text == "Hel" && fc.syllables[0].joined);
        f.track = 1;  // for another track: not used
        CHECK(!BuildSingChart(s, q, 0, &f).found);
    }
    CHECK(HasLyrics(tr));
    // Picking the song from what's found.
    {
        CHECK_EQ(Unbracketed(" E.P.M. (ver 2 by someone) "), std::string("E.P.M."));
        auto found = [](const char* artist, const char* title, double secs, bool synced) {
            FoundLyrics f;
            f.artist = artist;
            f.title = title;
            f.duration = secs;
            f.plain = "words";
            if (synced) f.synced = "[00:01.00] words";
            return f;
        };
        std::vector<FoundLyrics> fs = {found("DragonForce", "E.P.M. (Live)", 460, false), found("Someone Else", "E.P.M.", 444, true),
                                       found("DragonForce", "E.P.M.", 444, true), found("DragonForce", "Fury of the Storm", 444, true)};
        CHECK_EQ(BestLyrics(fs, "Dragonforce", "E.P.M", 440), 2);
        CHECK_EQ(BestLyrics(fs, "DragonForce", "Valley of the Damned", 440), -1);
        CHECK_EQ(BestLyrics({found("DragonForce", "The Flame of Youth", 400, true)}, "Dragonforce", "Flame of Youth", 0), 0);
        CHECK_EQ(BestLyrics({found("DragonForce", "Fury", 400, true)}, "Dragonforce", "Fur", 0), -1);
        fs[2].instrumental = true;
        CHECK_EQ(BestLyrics(fs, "DragonForce", "E.P.M.", 440), 0);
    }
    // A line comes up two bars ahead, or at the song's start if sooner.
    CHECK(std::fabs(LineLead(c, 0)) < 1e-9 && std::fabs(LineLead(c, 1)) < 1e-9);
}

void testPiano() {
    // Key ranges: whole octaves, at least three, on the keyboard.
    int a = 0, b = 0;
    KeyRange(60, 64, a, b);
    CHECK(a % 12 == 0 && b % 12 == 11 && b - a + 1 >= 36 && a <= 60 && b >= 64);
    KeyRange(30, 100, a, b);
    CHECK(a == 24 && b == 107);
    KeyRange(21, 108, a, b);
    CHECK(a == 21 && b == 108);
    CHECK(IsBlackKey(61) && !IsBlackKey(60) && IsBlackKey(70) && !IsBlackKey(71));

    // Key layouts, at a width that divides evenly and at ones that don't.
    for (float width : {520.0f, 1001.0f, 333.5f, 2488.0f}) {
        const float x = 36;
        KeyLayout l = LayoutKeys(21, 108, x, width);  // the full 88
        CHECK_EQ(l.keys.size(), size_t(88));
        CHECK(l.x0 == x && l.x1 == std::round(x + width));
        CHECK(l.black < l.white && std::fmod(l.black, 2.0f) == 0);
        bool whole = true, tiled = true, even = true, centred = true, leaning = true;
        float edge = l.x0;
        for (int p = 21; p <= 108; p++) {
            const KeySpan& k = l.At(p);
            whole = whole && k.x0 == std::round(k.x0) && k.x1 == std::round(k.x1);
            if (!IsBlackKey(p)) {
                // White keys meet edge to edge and are all but the same width.
                tiled = tiled && k.x0 == edge;
                even = even && std::fabs((k.x1 - k.x0) - l.white) < 1;
                edge = k.x1;
                continue;
            }
            // A black key sits over the join between its neighbours, never
            // far off it, and overlaps both.
            const float join = l.At(p - 1).x1, mid = (k.x0 + k.x1) / 2;
            centred = centred && join == l.At(p + 1).x0 && std::fabs(mid - join) <= l.black * 0.14f + 0.5f && k.x0 < join && k.x1 > join && k.x1 - k.x0 == l.black;
            const int c = p % 12;
            if (c == 8) leaning = leaning && mid == join;      // G#
            if (c == 1 || c == 6) leaning = leaning && mid <= join;  // C#, F#
            if (c == 3 || c == 10) leaning = leaning && mid >= join; // D#, A#
        }
        CHECK(whole);
        CHECK(tiled && edge == l.x1);
        CHECK(even);
        CHECK(centred);
        CHECK(leaning);
    }
    {
        // A keyboard is its own mirror image about any D: C2 to E6 laid out
        // is the same read from either end.
        const int lo = 36, hi = 88;
        for (float width : {31 * 24.0f, 31 * 17.0f, 777.0f}) {
            KeyLayout l = LayoutKeys(lo, hi, 10, width);
            float worst = 0;
            for (int p = lo; p <= hi; p++) {
                const KeySpan &a = l.At(p), &b = l.At(lo + hi - p);
                worst = std::max({worst, std::fabs((a.x0 - l.x0) - (l.x1 - b.x1)), std::fabs((a.x1 - l.x0) - (l.x1 - b.x0))});
            }
            // Exactly, where the white keys are a whole number of pixels; to
            // the pixel otherwise.
            CHECK(worst <= (width == 777.0f ? 1.0f : 0.0f));
        }
        // Pitches off the ends get the end keys.
        KeyLayout l = LayoutKeys(48, 83, 0, 420);
        CHECK(l.At(0).x0 == l.At(48).x0 && l.At(127).x1 == l.At(83).x1 && l.At(83).x1 == 420);
        CHECK_EQ(l.white, 20.0f);
    }
    Track t;
    t.staves.emplace_back();
    t.program = 0;
    CHECK(IsKeyboard(t));
    t.program = 29;
    CHECK(!IsKeyboard(t));
    t.name = "Keyboard II";
    CHECK(IsKeyboard(t));

    // A piano at 60 bpm on two staves: the right hand a C tied over the
    // bar, the left a low G each bar.
    auto bars = std::vector<MasterBar>{bar(), bar()};
    bars[0].tempos.push_back({0, 60, {}});
    Score s = scoreOf(bars);
    Track& tr = s.tracks[0];
    tr.name = "Piano";
    tr.staves.push_back(tr.staves[0]);
    for (int st = 0; st < 2; st++)
        for (int bi = 0; bi < 2; bi++) {
            auto& beats = tr.staves[size_t(st)].bars[size_t(bi)].voices[0].beats;
            beats.clear();
            Beat bt;
            bt.duration = 1;
            Note n;
            n.string = st == 0 ? 6 : 1;
            n.fret = st == 0 ? 8 : 3;  // C5 on the top string; G2 on the bottom
            n.tieDestination = st == 0 && bi == 1;
            bt.notes.push_back(n);
            beats.push_back(bt);
        }
    Finish(s);
    Sequence q = BuildSequence(s);
    PianoRoll r = BuildPianoRoll(s, q, 0);
    CHECK_EQ(r.hands, 2);
    CHECK_EQ(r.notes.size(), size_t(3));  // the tied C is one note
    int right = 0, left = 0;
    for (const auto& n : r.notes) {
        if (n.hand == 0) {
            right++;
            CHECK_EQ(n.pitch, PitchOf(tr.staves[0], tr.staves[0].bars[0].voices[0].beats[0].notes[0]));
            CHECK(std::fabs(n.sec) < 1e-9 && std::fabs(n.endSec - 8.0) < 1e-6);
        } else {
            left++;
        }
    }
    CHECK(right == 1 && left == 2);
    CHECK(r.lo <= r.notes[0].pitch && r.hi >= r.notes[0].pitch);
    int barLines = 0;
    for (const auto& l : r.lines) barLines += l.barStart;
    CHECK_EQ(barLines, 2);
}

int main() {
    testSpell();
    testOutBy();
    testStaffLines();
    testBarAccidentals();
    testWritten();
    testPlayOrder();
    testSequenceTiming();
    testSwing();
    testTempoRamp();
    testLyrics();
    testHarmonics();
    testText();
    testCursorPath();
    testHighway();
    testEightString();
    testNoteNames();
    testLoopRounds();
    testHighwayCamera();
    testHighwayRuns();
    testTiedBend();
    testTiedVibrato();
    testSlideIntoTie();
    testSlideChain();
    testSlideOffBeforeGrace();
    testHighwayHand();
    testHighwayLookAhead();
    testPiano();
    testSing();
    testColours();
    RunEditTests();
    RunWriterTests();
    RunRocksmithTests();
    RunWemTests();
    RunMidiTests();
    RunDrumTests();
    RunStateTests();
    RunLoopTests();
    RunSyncTests();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
