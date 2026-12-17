// fretwork's tests: everything but the window. Builds on Windows (in
// build.bat) and Linux (make test).
#include <cmath>
#include <cstdio>
#include <string>

#include "gp.h"
#include "highway.h"
#include "layout.h"
#include "notation.h"
#include "playorder.h"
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

void RunEditTests();
void RunWriterTests();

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
        CHECK_EQ(h.gems[1].label, std::string("h"));
        CHECK(std::fabs(h.gems[2].sec - 4) < 1e-6);
        CHECK_EQ(h.gems[2].fret, 5);
    }
    CHECK_EQ(h.lines.size(), size_t(8));  // a bar line and three beats, twice
    CHECK(BuildHighway(s, q, 3).gems.empty());
    float lo = 0, hi = 0;
    CHECK(FretWindow(h, 0, 1.5, lo, hi));  // frets 5 and 7: wires 3.5 to 7.5, widened to five frets
    CHECK(std::fabs(lo - 3) < 1e-6 && std::fabs(hi - 8) < 1e-6);
    CHECK(!FretWindow(h, 10, 12, lo, hi));

    Perspective p = MakePerspective(0, 0, 1000, 600, 80, 2);
    CHECK(std::fabs(p.Y(0) - 520) < 1e-3);
    CHECK(p.Y(2) < p.Y(1) && p.Y(1) < p.Y(0) && p.Y(2) >= 0);
    CHECK(std::fabs(p.Scale(2) - 0.25f) < 1e-4);
    CHECK(p.X(-1, 1) > p.X(-1, 0) && p.X(1, 1) < p.X(1, 0));
    CHECK(LaneAcross(1, 6) < LaneAcross(6, 6) && std::fabs(LaneAcross(1, 6) + LaneAcross(6, 6)) < 1e-6);
}

int main() {
    testSpell();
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
    RunEditTests();
    RunWriterTests();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
