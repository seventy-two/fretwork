// Tests for the drum view's data: which pieces a kit gets from the drums
// a track plays, how they're laid out in lanes, and the hits' times
// against the player's.
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "drums.h"
#include "sequence.h"
#include "tests.h"

using namespace fw;

namespace {

// The label of a kit's piece, or "" if it hasn't one.
std::string labelOf(const DrumKit& kit, Piece p) {
    int i = kit.Find(p);
    return i < 0 ? "" : kit.pieces[size_t(i)].label;
}

int columnOf(const DrumKit& kit, Piece p) {
    int i = kit.Find(p);
    return i < 0 ? -1 : kit.pieces[size_t(i)].column;
}

// Every lane is used once, in order from the left, and each piece sits
// in the middle of its own.
void checkLanes(const DrumKit& kit) {
    int lanes = 0;
    for (const auto& p : kit.pieces) {
        if (p.piece == Piece::Kick) {
            CHECK_EQ(p.column, -1);
            CHECK(p.x >= 0 && p.x <= float(kit.columns));
            CHECK(std::fabs(p.x - std::round(p.x)) < 1e-6);  // on a join, clear of the lanes' names
            continue;
        }
        CHECK_EQ(p.column, lanes);
        CHECK(std::fabs(p.x - (float(lanes) + 0.5f)) < 1e-6);
        CHECK(!p.label.empty());
        lanes++;
    }
    CHECK_EQ(lanes, kit.columns);
}

void testKit() {
    // Guitar Pro's own numbers for other ways of striking are General MIDI's drums.
    CHECK_EQ(DrumKey(38), 38);
    CHECK_EQ(DrumKey(92), 46);
    CHECK_EQ(DrumKey(33), 37);

    // A small kit: kick, snare and hi-hat. Two lanes, the kick beyond the
    // snare as it is at a kit.
    DrumKit small = MakeKit({36, 38, 42, 42, 38});
    checkLanes(small);
    CHECK_EQ(small.columns, 2);
    CHECK_EQ(small.pieces.size(), size_t(3));
    CHECK_EQ(columnOf(small, Piece::HiHat), 0);
    CHECK_EQ(columnOf(small, Piece::Snare), 1);
    CHECK_EQ(labelOf(small, Piece::HiHat), std::string("HH"));
    CHECK(small.Find(Piece::Kick) >= 0 && std::fabs(small.pieces[size_t(small.Find(Piece::Kick))].x - 2) < 1e-6);
    CHECK(small.Find(Piece::Ride) < 0 && small.Find(Piece::Tom1) < 0 && small.Find(Piece::Crash1) < 0);
    CHECK_EQ(int(small.pieceOf[36]), small.Find(Piece::Kick));
    CHECK_EQ(int(small.pieceOf[35]), -1);  // not played, so not on the kit
    CHECK(!small.doubleKick);

    // Near-duplicates are one piece: the hi-hat however it's played, the
    // ride and its bell, the snare and a side stick.
    DrumKit merged = MakeKit({42, 44, 46, 51, 53, 59, 37, 38, 40});
    checkLanes(merged);
    CHECK_EQ(merged.columns, 3);
    CHECK(merged.pieceOf[42] == merged.pieceOf[44] && merged.pieceOf[44] == merged.pieceOf[46]);
    CHECK(merged.pieceOf[51] == merged.pieceOf[53] && merged.pieceOf[53] == merged.pieceOf[59]);
    CHECK(merged.pieceOf[37] == merged.pieceOf[38]);
    CHECK(merged.Find(Piece::Kick) < 0);

    // One crash is the crash, whichever General MIDI one the tab uses;
    // two stand either side.
    DrumKit oneCrash = MakeKit({57, 38});
    CHECK_EQ(labelOf(oneCrash, Piece::Crash1), std::string("CR"));
    CHECK(oneCrash.Find(Piece::Crash2) < 0);
    DrumKit twoCrash = MakeKit({57, 49, 38, 45});
    CHECK_EQ(labelOf(twoCrash, Piece::Crash1), std::string("C1"));
    CHECK_EQ(labelOf(twoCrash, Piece::Crash2), std::string("C2"));
    CHECK(columnOf(twoCrash, Piece::Crash1) < columnOf(twoCrash, Piece::Snare));
    CHECK(columnOf(twoCrash, Piece::Crash2) > columnOf(twoCrash, Piece::Tom1));

    // Toms: two up and one down; three with none low enough for the floor
    // still put the lowest there; two floor toms alone hang the higher.
    DrumKit toms = MakeKit({50, 47, 43});
    CHECK_EQ(int(toms.pieceOf[50]), toms.Find(Piece::Tom1));
    CHECK_EQ(int(toms.pieceOf[47]), toms.Find(Piece::Tom2));
    CHECK_EQ(int(toms.pieceOf[43]), toms.Find(Piece::Floor1));
    CHECK_EQ(labelOf(toms, Piece::Floor1), std::string("FT"));
    DrumKit high = MakeKit({48, 47, 45});
    CHECK_EQ(int(high.pieceOf[45]), high.Find(Piece::Floor1));
    CHECK(high.Find(Piece::Tom3) < 0);
    DrumKit low = MakeKit({43, 41});
    CHECK_EQ(int(low.pieceOf[43]), low.Find(Piece::Tom1));
    CHECK_EQ(int(low.pieceOf[41]), low.Find(Piece::Floor1));
    CHECK_EQ(labelOf(low, Piece::Tom1), std::string("TOM"));
    DrumKit one = MakeKit({45});
    CHECK_EQ(labelOf(one, Piece::Tom1), std::string("TOM"));

    // A big kit: everything General MIDI's kit has. Six toms are four up
    // and two down; the lanes run as the kit stands from the drummer's seat.
    std::vector<int> all;
    for (int k = 35; k <= 59; k++) all.push_back(k);
    DrumKit big = MakeKit(all, true);
    checkLanes(big);
    CHECK(big.doubleKick);
    for (Piece p : {Piece::Kick, Piece::Snare, Piece::HiHat, Piece::Tom1, Piece::Tom2, Piece::Tom3, Piece::Tom4, Piece::Floor1, Piece::Floor2,
                    Piece::Crash1, Piece::Crash2, Piece::Ride, Piece::China, Piece::Splash, Piece::Cowbell, Piece::Perc1, Piece::Perc2})
        CHECK(big.Find(p) >= 0);
    CHECK_EQ(big.columns, 16);
    CHECK(columnOf(big, Piece::HiHat) < columnOf(big, Piece::Snare));
    CHECK(columnOf(big, Piece::Snare) < columnOf(big, Piece::Tom1));
    CHECK(columnOf(big, Piece::Tom1) < columnOf(big, Piece::Tom2));
    CHECK(columnOf(big, Piece::Tom4) < columnOf(big, Piece::Floor1));
    CHECK(columnOf(big, Piece::Floor1) < columnOf(big, Piece::Floor2));
    CHECK(columnOf(big, Piece::Ride) > columnOf(big, Piece::Tom2));
    CHECK(columnOf(big, Piece::China) > columnOf(big, Piece::Ride));
    // The kick is under the rack toms, between the snare and the floor tom.
    float kx = big.pieces[size_t(big.Find(Piece::Kick))].x;
    CHECK(kx > float(columnOf(big, Piece::Snare)) && kx <= float(columnOf(big, Piece::Floor1)));
    for (int k = 35; k <= 59; k++) CHECK(big.pieceOf[size_t(k)] >= 0);
    CHECK_EQ(labelOf(big, Piece::Perc1), std::string("PERC"));  // a tambourine and a vibraslap
    CHECK_EQ(labelOf(big, Piece::Perc2), std::string("CLAP"));

    // What a kit hasn't is found a place rather than dropped, and named
    // if it's only one thing.
    DrumKit extra = MakeKit({36, 38, 54, 39, 82});
    CHECK(labelOf(extra, Piece::Perc1) == "PERC" && labelOf(extra, Piece::Perc2) == "CLAP");
    DrumKit tamb = MakeKit({54});
    CHECK_EQ(labelOf(tamb, Piece::Perc1), std::string("TAMB"));

    // Left-handed: the same kit the other way round.
    DrumKit left = MakeKit(all, true, true);
    checkLanes(left);
    CHECK(left.leftHanded);
    CHECK_EQ(left.columns, big.columns);
    for (const auto& p : big.pieces) {
        const auto& m = left.pieces[size_t(left.Find(p.piece))];
        CHECK(std::fabs(m.x - (float(big.columns) - p.x)) < 1e-6);
        if (p.column >= 0) CHECK_EQ(m.column, big.columns - 1 - p.column);
        CHECK(m.label == p.label);
    }
    for (int k = 35; k <= 59; k++) CHECK(left.pieces[size_t(left.pieceOf[size_t(k)])].piece == big.pieces[size_t(big.pieceOf[size_t(k)])].piece);
    CHECK(columnOf(left, Piece::HiHat) > columnOf(left, Piece::Snare));

    // Nothing but a kick, and nothing at all.
    DrumKit kick = MakeKit({35});
    CHECK(kick.columns == 0 && kick.pieces.size() == 1);
    CHECK(MakeKit({}).pieces.empty());
}

void testDoubleKick() {
    std::vector<double> slow, fast, pairs;
    for (int i = 0; i < 64; i++) slow.push_back(i * 0.25);
    for (int i = 0; i < 16; i++) fast.push_back(4 + i * 0.1);
    // Quick pairs with a gap between them are one foot's doubles.
    for (int i = 0; i < 32; i++) {
        pairs.push_back(i * 0.5);
        pairs.push_back(i * 0.5 + 0.11);
    }
    CHECK(!NeedsDoubleKick({}));
    CHECK(!NeedsDoubleKick(slow));
    CHECK(NeedsDoubleKick(fast));
    CHECK(!NeedsDoubleKick(pairs));
    // A single short burst isn't worth a second pedal.
    CHECK(!NeedsDoubleKick({0, 0.1, 0.2, 0.3, 0.4, 2, 3}));
}

Beat drumBeat(int duration, std::initializer_list<int> drums) {
    Beat b;
    b.duration = duration;
    for (int d : drums) {
        Note n;
        n.string = -1;
        n.fret = d;
        b.notes.push_back(n);
    }
    return b;
}

// The chart's hits as (time, drum) against the player's note-ons.
void checkAgainstSequence(const DrumChart& c, const Sequence& q) {
    std::vector<std::pair<double, int>> played, shown;
    for (const auto& e : q.events)
        if (e.type == Event::On && e.channel == 0) played.push_back({e.time, e.key});
    for (const auto& h : c.hits) shown.push_back({h.sec, h.key});
    std::sort(played.begin(), played.end());
    std::sort(shown.begin(), shown.end());
    CHECK_EQ(shown.size(), played.size());
    bool same = shown.size() == played.size();
    for (size_t i = 0; same && i < shown.size(); i++) same = shown[i].second == played[i].second && std::fabs(shown[i].first - played[i].first) < 1e-9;
    CHECK(same);
}

void testChart() {
    // 120 beats a minute. Bar 1, repeated: kick and closed hat; a flammed
    // snare with an open hat; a ghost kick, the hat shut with the foot; a
    // snare roll in sixteenths. Bar 2: a crash tied on from nothing (not
    // struck), swung eighths on the ride and its bell, a triplet of toms.
    MasterBar b1, b2;
    b1.repeatStart = true;
    b1.repeatCount = 2;
    b1.tempos.push_back({0, 120, {}});
    b2.tripletFeel = TripletFeel::Eighth;
    Score s;
    s.masterBars = {b1, b2};
    Track t;
    t.staves.emplace_back();
    t.staves[0].percussion = true;
    s.tracks.push_back(t);
    Finish(s);
    {
        auto& beats = s.tracks[0].staves[0].bars[0].voices[0].beats;
        beats.clear();
        beats.push_back(drumBeat(4, {36, 42}));
        Beat grace = drumBeat(32, {38});
        grace.grace = Grace::BeforeBeat;
        beats.push_back(grace);
        Beat snare = drumBeat(4, {38, 92});  // 92 is Guitar Pro's open hi-hat
        snare.notes[0].accent = Accent::Normal;
        beats.push_back(snare);
        Beat ghost = drumBeat(4, {36, 44});
        ghost.notes[0].ghost = true;
        beats.push_back(ghost);
        Beat roll = drumBeat(4, {38});
        roll.tremoloPicking = 16;
        beats.push_back(roll);
    }
    {
        auto& beats = s.tracks[0].staves[0].bars[1].voices[0].beats;
        beats.clear();
        Beat tied = drumBeat(8, {49, 51});
        tied.notes[0].tieDestination = true;
        beats.push_back(tied);
        beats.push_back(drumBeat(8, {53}));
        for (int d : {48, 45, 43}) {
            Beat tr = drumBeat(8, {d});
            tr.tupletNumerator = 3;
            tr.tupletDenominator = 2;
            beats.push_back(tr);
        }
        beats.push_back(drumBeat(2, {}));
    }
    Finish(s);
    Sequence q = BuildSequence(s);
    DrumChart c = BuildDrumChart(s, q, 0);
    checkAgainstSequence(c, q);
    // Bar 1 twice (9 hits each: 2, flam 1 + 2, 2, roll 4… the roll's four
    // make 11), bar 2 once: ride, bell, three toms.
    CHECK_EQ(c.hits.size(), size_t(2 * 11 + 5));
    CHECK_EQ(q.plays.size(), size_t(3));

    const DrumKit& kit = c.kit;
    CHECK(kit.Find(Piece::Kick) >= 0 && kit.Find(Piece::Snare) >= 0 && kit.Find(Piece::HiHat) >= 0 && kit.Find(Piece::Ride) >= 0);
    CHECK(kit.Find(Piece::Tom1) >= 0 && kit.Find(Piece::Tom2) >= 0 && kit.Find(Piece::Floor1) >= 0);
    CHECK(kit.Find(Piece::Crash1) < 0);  // the tied crash is never struck
    CHECK(!kit.doubleKick);
    CHECK_EQ(kit.columns, 6);

    int graces = 0, flams = 0, rolls = 0, ghosts = 0, accents = 0, opens = 0, pedals = 0, bells = 0;
    for (const auto& h : c.hits) {
        CHECK(h.piece >= 0 && h.piece < int(kit.pieces.size()));
        graces += h.grace;
        flams += h.flam;
        rolls += h.roll;
        ghosts += h.ghost;
        accents += h.accent;
        opens += h.strike == Strike::Open;
        pedals += h.strike == Strike::Pedal;
        bells += h.strike == Strike::Bell;
        if (h.grace) {
            // A 64th before the beat, quieter than the note it leads to.
            CHECK(std::fabs(std::fmod(h.sec, 2.0) - (0.5 - 0.5 / 16)) < 1e-6);
            CHECK(kit.pieces[size_t(h.piece)].piece == Piece::Snare);
        }
        if (h.flam) CHECK(h.accent && std::fabs(std::fmod(h.sec, 2.0) - 0.5) < 1e-6 && h.key == 38);
        if (h.rollEnd > 0) CHECK(h.roll && std::fabs(h.rollEnd - h.sec - 0.375) < 1e-6);
    }
    CHECK(graces == 2 && flams == 2 && rolls == 8 && ghosts == 2 && accents == 2 && opens == 2 && pedals == 2 && bells == 1);
    // The swung bell comes two-thirds into its beat; the triplet isn't swung.
    for (const auto& h : c.hits) {
        if (h.strike == Strike::Bell) CHECK(std::fabs(h.sec - (4 + 0.5 * 2 / 3)) < 0.002);
        if (h.key == 45) CHECK(std::fabs(h.sec - (4.5 + 0.5 / 3)) < 0.002);
    }
    // The hat opens on beat 2 and is shut by the foot on beat 3, each time round.
    CHECK_EQ(c.hat.size(), size_t(4));
    CHECK(!HatOpenAt(c, 0.2) && HatOpenAt(c, 0.7) && !HatOpenAt(c, 1.2) && HatOpenAt(c, 2.9) && !HatOpenAt(c, 5));
    // Bar lines and beats: three bars played, four beats each.
    int barLines = 0;
    for (const auto& l : c.lines) barLines += l.barStart;
    CHECK_EQ(barLines, 3);
    CHECK_EQ(c.lines.size(), size_t(12));

    // Fast kicks: a bar of sixteenths at 140 goes foot to foot.
    Score d;
    MasterBar m;
    m.tempos.push_back({0, 140, {}});
    d.masterBars = {m};
    d.tracks.push_back(t);
    Finish(d);
    auto& beats = d.tracks[0].staves[0].bars[0].voices[0].beats;
    beats.clear();
    for (int i = 0; i < 16; i++) beats.push_back(drumBeat(16, {i % 4 == 0 ? 35 : 36}));
    Finish(d);
    Sequence dq = BuildSequence(d);
    DrumChart dc = BuildDrumChart(d, dq, 0, true);
    checkAgainstSequence(dc, dq);
    CHECK(dc.kit.doubleKick && dc.kit.leftHanded && dc.kit.columns == 0);
    bool alternates = dc.hits.size() == 16;
    for (size_t i = 0; alternates && i < dc.hits.size(); i++) alternates = dc.hits[i].foot == int(i % 2);
    CHECK(alternates);

    // A tab that writes its ordinary hat as the pedal one: struck, since
    // nothing else is ever on the hat and a hand is free each time. With
    // a ride going over it, it's the foot's after all; and so it is in a
    // track that uses the closed hat too. A note General MIDI has no drum
    // for is left out.
    {
        Score h;
        h.masterBars = {MasterBar()};
        h.tracks.push_back(t);
        Finish(h);
        auto fill = [&](std::initializer_list<int> a, std::initializer_list<int> b) {
            auto& hb = h.tracks[0].staves[0].bars[0].voices[0].beats;
            hb.clear();
            for (int i = 0; i < 4; i++) hb.push_back(drumBeat(4, i % 2 ? b : a));
            Finish(h);
            return BuildDrumChart(h, BuildSequence(h), 0);
        };
        auto byFoot = [](const DrumChart& chart) {
            int n = 0;
            for (const auto& x : chart.hits) n += x.strike == Strike::Pedal;
            return n;
        };
        DrumChart struck = fill({36, 44}, {38, 44, 0});
        CHECK(PedalHatIsStruck(struck.hits));
        CHECK_EQ(byFoot(struck), 0);
        CHECK_EQ(struck.hits.size(), size_t(8));  // the 0s aren't drums
        CHECK(struck.kit.Find(Piece::Perc2) < 0 && struck.kit.columns == 2);
        DrumChart foot = fill({36, 44, 51}, {38, 44, 51});
        CHECK(!PedalHatIsStruck(foot.hits));
        CHECK_EQ(byFoot(foot), 4);
        DrumChart both = fill({36, 44}, {38, 42});
        CHECK(!PedalHatIsStruck(both.hits));
        CHECK_EQ(byFoot(both), 2);
    }

    // A track that isn't there, or isn't drums, is an empty chart.
    CHECK(BuildDrumChart(s, q, 7).hits.empty());
    Score g;
    g.masterBars = {MasterBar()};
    Track gt;
    gt.staves.emplace_back();
    gt.staves[0].tuning = {64, 59, 55, 50, 45, 40};
    g.tracks.push_back(gt);
    Finish(g);
    CHECK(!IsDrums(g.tracks[0]) && IsDrums(s.tracks[0]));
    CHECK(BuildDrumChart(g, BuildSequence(g), 0).hits.empty());
}

}  // namespace

void RunDrumTests() {
    testKit();
    testDoubleKick();
    testChart();
}
