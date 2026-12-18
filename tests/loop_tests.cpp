// Tests for loops: the names they're given, the sections the overview
// strip loops, the rest between a loop's rounds (how long it is, what
// the highway draws, and what the player does), and what's kept of them
// in the settings.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "highway.h"
#include "loops.h"
#include "player.h"
#include "sequence.h"
#include "state.h"
#include "tests.h"

using namespace fw;
namespace fs = std::filesystem;

namespace {

// A song of `bars` bars in 4/4 at 120 (two seconds each), with sections
// starting at the bars given by name.
Score song(int bars, std::vector<std::pair<int, std::string>> sections = {}, int num = 4, int den = 4) {
    Score s;
    for (int b = 0; b < bars; b++) {
        MasterBar m;
        m.numerator = num;
        m.denominator = den;
        s.masterBars.push_back(m);
    }
    s.masterBars[0].tempos.push_back({0, 120, {}});
    for (const auto& [b, name] : sections) {
        s.masterBars[size_t(b)].hasSection = true;
        s.masterBars[size_t(b)].section = name;
    }
    Track t;
    t.staves.emplace_back();
    t.staves[0].tuning = {64, 59, 55, 50, 45, 40};
    s.tracks.push_back(t);
    Finish(s);
    return s;
}

// The written ticks of bars first to last (from one, as they're shown).
std::pair<int, int> ticks(const Score& s, int first, int last) {
    const auto& a = s.masterBars[size_t(first - 1)];
    const auto& z = s.masterBars[size_t(last - 1)];
    return {a.start, z.start + z.Duration()};
}

std::string named(const Score& s, int first, int last) {
    auto [a, z] = ticks(s, first, last);
    return LoopName(s, a, z);
}

void testLoopNames() {
    // Bars 1–2 have no section; Riff is 3–6, Lead 7–8, Break 9–12.
    const Score s = song(12, {{2, "Riff"}, {6, "Lead"}, {8, "Break"}});
    int a = 0, z = 0;
    std::string name;
    CHECK(SectionBars(s, 4, a, z, &name));
    CHECK(a == 2 && z == 5 && name == "Riff");
    CHECK(SectionBars(s, 11, a, z, &name));
    CHECK(a == 8 && z == 11 && name == "Break");
    CHECK(SectionBars(s, 0, a, z, &name));
    CHECK(a == 0 && z == 1 && name.empty());
    CHECK(!SectionBars(song(4), 2, a, z, &name));
    CHECK(a == 0 && z == 3);

    CHECK_EQ(named(s, 3, 6), "Riff");
    CHECK_EQ(named(s, 4, 5), "Riff, bars 4\xE2\x80\x93" "5");
    CHECK_EQ(named(s, 7, 7), "Lead, bar 7");
    CHECK_EQ(named(s, 3, 8), "Riff \xE2\x80\x93 Lead");
    CHECK_EQ(named(s, 3, 12), "Riff \xE2\x80\x93 Break");
    CHECK_EQ(named(s, 5, 7), "Riff \xE2\x80\x93 Lead, bars 5\xE2\x80\x93" "7");
    // Before the first section, and starting there: the bars say so.
    CHECK_EQ(named(s, 1, 2), "Bars 1\xE2\x80\x93" "2");
    CHECK_EQ(named(s, 1, 6), "Riff, bars 1\xE2\x80\x93" "6");
    CHECK_EQ(named(song(4), 2, 2), "Bar 2");
    // Part of a bar is part of its section.
    auto [from, to] = ticks(s, 3, 6);
    CHECK_EQ(LoopName(s, from + 480, to), "Riff, bars 3\xE2\x80\x93" "6");
    LoopBars(s, from + 480, to - 480, a, z);
    CHECK(a == 2 && z == 5);
    CHECK_EQ(BarAtTick(s, to), 6);
    CHECK_EQ(BarAtTick(s, 1 << 30), 11);

    std::vector<SavedLoop> loops = {{"Solo", 0, 3840}, {"", from, to}, {"gone", 3840, 100 * 3840}, {"empty", 960, 960}};
    CHECK_EQ(FindLoop(loops, from, to), 1);
    CHECK_EQ(FindLoop(loops, from, to - 1), -1);
    FitLoops(s, loops);
    CHECK_EQ(loops.size(), size_t(2));
    CHECK(loops[0].name == "Solo" && loops[1].from == from);

    CHECK_EQ(ClipLoopName("  Bridge riff \t"), "Bridge riff");
    CHECK_EQ(ClipLoopName("   "), "");
    // Cut between characters: 30 two-byte letters don't fit in 48 bytes.
    std::string wide;
    for (int i = 0; i < 30; i++) wide += "\xC3\xA9";
    CHECK_EQ(ClipLoopName(wide).size(), size_t(48));
    CHECK_EQ(ClipLoopName("x" + wide).size(), size_t(47));
}

void testRestLength() {
    // 4/4 at 120: a beat is half a second, a bar two.
    const Sequence q = BuildSequence(song(4));
    int beats = 0;
    double beatSec = 0;
    q.BarBeats(2.5, beats, beatSec);
    CHECK_EQ(beats, 4);
    CHECK(std::fabs(beatSec - 0.5) < 1e-9);
    CHECK(std::fabs(q.RestSec(2, 2, false) - 1.0) < 1e-9);
    CHECK(std::fabs(q.RestSec(2, 2, true) - 4.0) < 1e-9);
    CHECK_EQ(q.RestSec(2, 0, true), 0.0);
    // 6/8: the metronome's two beats to the bar, three quavers each.
    const Sequence six = BuildSequence(song(4, {}, 6, 8));
    six.BarBeats(0, beats, beatSec);
    CHECK_EQ(beats, 2);
    CHECK(std::fabs(six.RestSec(0, 3, false) - 2.25) < 1e-9);
    CHECK(std::fabs(six.RestSec(0, 1, true) - 1.5) < 1e-9);
    // Nothing to go by: a count-in's four half-seconds.
    Sequence().BarBeats(0, beats, beatSec);
    CHECK(beats == 4 && beatSec == 0.5);
}

void testRestRounds() {
    // A 2 s loop with a second's rest and 7 s in view: it comes round
    // every 3 s, the last time only partly in view.
    Rounds r = LoopRounds(true, 10, 12, 7, 1);
    CHECK_EQ(r.offsets.size(), size_t(3));
    CHECK_EQ(r.offsets[1], 3.0);
    CHECK_EQ(r.offsets[2], 6.0);
    CHECK(r.Has(10) && !r.Has(12) && !r.Has(9.5));
    // In the rest, half a second short of the loop's start, the first
    // note of this round is half a second off and of the next 3.5 s.
    const double now = 10 - 0.5;
    CHECK_EQ(10 + r.offsets[0] - now, 0.5);
    CHECK_EQ(10 + r.offsets[1] - now, 3.5);
    // No rest, no loop: as before.
    CHECK_EQ(LoopRounds(true, 10, 12, 5, 0).offsets.size(), size_t(4));
    CHECK_EQ(LoopRounds(false, 10, 12, 5, 1).offsets.size(), size_t(1));
}

// What a player did over a stretch of rendering: how long it spent
// playing and resting (in seconds of sound), and how it went.
struct Run {
    double played = 0, rested = 0;
    float restPeak = 0;  // the loudest sample heard in a rest
    int rounds = 0;
    bool restedAtStart = true;  // through every rest it waited at the loop's start
    std::vector<double> restLengths;
};

Run render(Player& p, double seconds, double loopStart) {
    Run run;
    std::vector<float> buf(64 * 2);
    const double block = 64.0 / Player::kRate;
    double rest = 0;
    for (double t = 0; t < seconds; t += block) {
        p.Render(buf.data(), 64);
        if (p.Resting() > 0) {
            for (float v : buf) run.restPeak = std::max(run.restPeak, std::fabs(v));
            run.rested += block;
            rest += block;
            if (std::fabs(p.Position() - loopStart) > 1e-9) run.restedAtStart = false;
        } else {
            run.played += block;
            if (rest > 0) run.restLengths.push_back(rest);
            rest = 0;
        }
    }
    run.rounds = p.Loops();
    return run;
}

void testPlayerRest() {
    std::ifstream in("res/sonivox.sf2", std::ios::binary);
    if (!in) {
        std::printf("res/sonivox.sf2 not found: the player's rest isn't tested\n");
        return;
    }
    const std::vector<char> sf2((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Player p;
    CHECK(p.OpenOffline(sf2.data(), sf2.size()));
    const Sequence q = BuildSequence(song(4));
    // A step of rendering, and the most a rest may be out by: its last
    // block is cut short, and one either side is counted with it.
    const double tol = 3 * 64.0 / Player::kRate;

    // Bar 2 looped (2 s to 4 s) with two beats' rest: 2 s of playing,
    // then a second waiting at 2 s, and round again.
    p.Load(q);
    p.SetRange(2, 4, true);
    p.SetRest(2, false);
    p.Seek(2);
    p.Play();
    Run run = render(p, 7.5, 2);  // two rounds and their rests, and half a round more
    CHECK_EQ(run.rounds, 2);
    CHECK_EQ(run.restLengths.size(), size_t(2));
    for (double len : run.restLengths) CHECK(std::fabs(len - 1.0) < tol);
    CHECK(run.restedAtStart);
    CHECK(std::fabs(run.played - 5.5) < 2 * tol);
    CHECK(std::fabs(p.Position() - 3.5) < 2 * tol);
    CHECK(p.Playing() && p.Resting() == 0);

    // In bars: one bar's rest is two seconds.
    p.Load(q);
    p.SetRange(2, 4, true);
    p.SetRest(1, true);
    p.Seek(2);
    p.Play();
    run = render(p, 2.5, 2);
    CHECK_EQ(run.rounds, 1);
    CHECK(p.Resting() > 0);
    CHECK(std::fabs(p.Resting() - 1.5) < tol);  // half a second into it
    CHECK(std::fabs(p.Position() - 2) < 1e-9);
    // Pausing ends the rest; playing starts the round with no rest first.
    p.Pause();
    CHECK(p.Resting() == 0);
    p.Play();
    run = render(p, 1, 2);
    CHECK(run.rested == 0 && std::fabs(p.Position() - 3) < tol);

    // At half speed everything takes twice as long, the rest too.
    p.Load(q);
    p.SetRange(2, 4, true);
    p.SetRest(2, false);
    p.SetSpeed(0.5);
    p.Seek(2);
    p.Play();
    run = render(p, 6.5, 2);
    CHECK_EQ(run.restLengths.size(), size_t(1));
    CHECK(run.restLengths.size() == 1 && std::fabs(run.restLengths[0] - 2.0) < tol);
    CHECK(std::fabs(p.Position() - 2.25) < 2 * tol);
    p.SetSpeed(1);

    // The rest is silent (the song here has no notes to ring on), unless
    // the count-in is on, which counts it: after the bar counted in (2 s)
    // and the round, clicks where there were none.
    CHECK_EQ(run.restPeak, 0.0f);
    p.Load(q);
    p.SetRange(2, 4, true);
    p.SetRest(2, false);
    p.SetCountIn(true);
    p.Seek(2);
    p.Play();
    run = render(p, 5.5, 2);
    CHECK(run.restPeak > 0.01f);
    CHECK(run.restLengths.size() == 1 && std::fabs(run.restLengths[0] - 1.0) < tol);
    p.SetCountIn(false);

    // No rest asked for, or not looping: none taken.
    p.Load(q);
    p.SetRange(2, 4, true);
    p.SetRest(0, false);
    p.Seek(2);
    p.Play();
    run = render(p, 5, 2);
    CHECK(run.rested == 0 && run.rounds == 2);
    p.Load(q);
    p.SetRange(2, 4, false);
    p.SetRest(2, false);
    p.Seek(2);
    p.Play();
    run = render(p, 3, 2);
    CHECK(run.rested == 0 && !p.Playing());
}

void testLoopsKept() {
    const std::string path = (fs::temp_directory_path() / "shredline-test-loops.json").string();
    // Kept and read back, with the rest between rounds.
    State a;
    FileState& f = a.files["one.gp"];
    f.loops = {{"Solo", 3840, 7680}, {"", 0, 3840}};
    f.rest = 2;
    f.restBars = true;
    SaveState(a, path);
    State b = LoadState(path);
    CHECK_EQ(b.version, 2);
    const FileState& g = b.files.at("one.gp");
    CHECK_EQ(g.loops.size(), size_t(2));
    CHECK(g.loops[0].name == "Solo" && g.loops[0].from == 3840 && g.loops[0].to == 7680 && g.loops[1].name.empty());
    CHECK(g.rest == 2 && g.restBars);
    fs::remove(path);

    // From before loops were kept by name: a file's one loop is the first
    // of them, with no name of its own; a file with none has none.
    std::ofstream(path) << R"({"version":1,"files":{)"
                           R"("a.gp":{"hasLoop":true,"loopFrom":960,"loopTo":4800,"looping":true},)"
                           R"("b.gp":{"hasLoop":false,"loopFrom":0,"loopTo":0},)"
                           R"("c.gp":{"hasLoop":true,"loopFrom":500,"loopTo":500}}})";
    b = LoadState(path);
    CHECK_EQ(b.version, 1);
    CHECK_EQ(b.files.at("a.gp").loops.size(), size_t(1));
    CHECK(b.files.at("a.gp").loops[0].name.empty() && b.files.at("a.gp").loops[0].from == 960 && b.files.at("a.gp").loops[0].to == 4800);
    // The loop it was is still the loop now.
    CHECK(b.files.at("a.gp").hasLoop && b.files.at("a.gp").looping && b.files.at("a.gp").loopTo == 4800);
    CHECK(b.files.at("b.gp").loops.empty() && b.files.at("c.gp").loops.empty());
    CHECK(b.files.at("a.gp").rest == 0 && !b.files.at("a.gp").restBars);
    fs::remove(path);
    // Written since: a loop dropped from the list stays dropped.
    std::ofstream(path) << R"({"version":2,"files":{"a.gp":{"hasLoop":true,"loopFrom":960,"loopTo":4800}}})";
    CHECK(LoadState(path).files.at("a.gp").loops.empty());
    fs::remove(path);

    // Wrong kinds, loops that can't be, a rest out of range, too many.
    std::string many = R"({"version":2,"files":{"a.gp":{"rest":99,"restBars":"yes","loops":[)"
                       R"({"name":7,"from":0,"to":960},{"name":"back","from":960,"to":0},"x",{"name":"  ok ","from":"0","to":960})";
    for (int i = 0; i < 40; i++) many += R"(,{"name":"n","from":0,"to":)" + std::to_string(960 + i) + "}";
    many += "]}}}";
    std::ofstream(path) << many;
    b = LoadState(path);
    const FileState& h = b.files.at("a.gp");
    CHECK_EQ(h.rest, kRestMax);
    CHECK(!h.restBars);
    CHECK_EQ(h.loops.size(), size_t(kMaxLoops));
    CHECK(h.loops[0].name.empty() && h.loops[0].to == 960);
    // "from" of the wrong kind is 0, so that one is kept, its name trimmed.
    CHECK_EQ(h.loops[1].name, "ok");
    fs::remove(path);
}

}  // namespace

void RunLoopTests() {
    testLoopNames();
    testRestLength();
    testRestRounds();
    testPlayerRest();
    testLoopsKept();
}
