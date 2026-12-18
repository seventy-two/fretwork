#include "drums.h"

#include <algorithm>
#include <cmath>

namespace fw {

namespace {

// Where each piece stands across a kit from the drummer's seat, -1 the
// hi-hat's side to 1 the floor tom's: the order of the lanes.
float across(Piece p) {
    switch (p) {
    case Piece::Perc1: return -1.35f;
    case Piece::HiHat: return -1.0f;
    case Piece::Crash1: return -0.72f;
    case Piece::Snare: return -0.45f;
    case Piece::Tom1: return -0.2f;
    case Piece::Splash: return -0.04f;
    case Piece::Kick: return 0;
    case Piece::Cowbell: return 0.06f;
    case Piece::Tom2: return 0.2f;
    case Piece::Tom3: return 0.38f;
    case Piece::Tom4: return 0.5f;
    case Piece::Ride: return 0.62f;
    case Piece::Floor1: return 0.76f;
    case Piece::Crash2: return 0.88f;
    case Piece::Floor2: return 0.98f;
    case Piece::China: return 1.15f;
    case Piece::Perc2: return 1.35f;
    default: return 0;
    }
}

// Whether a General MIDI drum is shaken or rung (Perc1) rather than
// struck by hand or made of wood (Perc2).
bool shaken(int key) {
    switch (key) {
    case 54: case 58: case 67: case 68: case 69: case 70: case 71: case 72: case 73: case 74: case 80: case 81: case 82: case 83: case 84:
        return true;
    }
    return false;
}

// A short name for an extra piece that only one kind of thing is played on.
const char* extraName(int key) {
    switch (key) {
    case 31: return "STIX";
    case 39: return "CLAP";
    case 54: return "TAMB";
    case 60: case 61: return "BNGO";
    case 62: case 63: case 64: return "CNGA";
    case 65: case 66: return "TIMB";
    case 69: case 70: case 82: return "SHKR";
    case 75: return "CLAV";
    case 76: case 77: return "BLOK";
    case 80: case 81: return "TRI";
    }
    return "PERC";
}

}  // namespace

int DrumKit::Find(Piece p) const {
    for (size_t i = 0; i < pieces.size(); i++)
        if (pieces[i].piece == p) return int(i);
    return -1;
}

DrumKit MakeKit(const std::vector<int>& keys, bool doubleKick, bool leftHanded) {
    DrumKit kit;
    kit.leftHanded = leftHanded;
    kit.pieceOf.fill(-1);
    bool used[128] = {};
    for (int k : keys)
        if (k >= 0 && k < 128) used[k] = true;

    // The piece each drum is played on, -1 for none.
    int on[128];
    std::fill(on, on + 128, -1);
    auto put = [&](int key, Piece p) {
        if (used[key]) on[key] = int(p);
    };
    put(35, Piece::Kick);
    put(36, Piece::Kick);
    put(37, Piece::Snare);
    put(38, Piece::Snare);
    put(40, Piece::Snare);
    put(42, Piece::HiHat);
    put(44, Piece::HiHat);
    put(46, Piece::HiHat);
    put(51, Piece::Ride);
    put(53, Piece::Ride);
    put(59, Piece::Ride);
    put(52, Piece::China);
    put(55, Piece::Splash);
    put(56, Piece::Cowbell);
    // One crash is the crash, whichever it's written as; two are a pair.
    put(49, Piece::Crash1);
    put(57, used[49] ? Piece::Crash2 : Piece::Crash1);
    // Toms, highest first: those from the low tom up hang over the kick,
    // the two below stand on the floor. Three or more with none on the
    // floor: the lowest goes there, as on nearly every kit; two floor
    // toms and nothing else: the higher is hung.
    std::vector<int> rack, floor;
    for (int k : {50, 48, 47, 45})
        if (used[k]) rack.push_back(k);
    for (int k : {43, 41})
        if (used[k]) floor.push_back(k);
    if (floor.empty() && rack.size() >= 3) {
        floor.push_back(rack.back());
        rack.pop_back();
    } else if (rack.empty() && floor.size() == 2) {
        rack.push_back(floor.front());
        floor.erase(floor.begin());
    }
    for (size_t i = 0; i < rack.size(); i++) on[rack[i]] = int(Piece::Tom1) + int(i);
    for (size_t i = 0; i < floor.size(); i++) on[floor[i]] = int(Piece::Floor1) + int(i);
    // Everything else is an extra.
    int extraKey[2] = {-1, -1};
    bool extraMixed[2] = {false, false};
    for (int k = 0; k < 128; k++) {
        if (!used[k] || on[k] >= 0) continue;
        int e = shaken(k) ? 0 : 1;
        on[k] = int(e == 0 ? Piece::Perc1 : Piece::Perc2);
        if (extraKey[e] >= 0 && std::string(extraName(extraKey[e])) != extraName(k)) extraMixed[e] = true;
        if (extraKey[e] < 0) extraKey[e] = k;
    }

    // The pieces there are, across the kit.
    bool has[int(Piece::Count)] = {};
    for (int k = 0; k < 128; k++)
        if (on[k] >= 0) has[on[k]] = true;
    std::vector<Piece> lanes;
    for (int p = 0; p < int(Piece::Count); p++)
        if (has[p] && Piece(p) != Piece::Kick) lanes.push_back(Piece(p));
    std::sort(lanes.begin(), lanes.end(), [](Piece a, Piece b) { return across(a) < across(b); });
    const int n = int(lanes.size());
    kit.columns = n;
    const int racks = int(rack.size()), floors = int(floor.size());
    const bool crashes = has[int(Piece::Crash2)];
    for (int i = 0; i < n; i++) {
        KitPiece kp;
        kp.piece = lanes[size_t(i)];
        kp.column = i;
        kp.x = float(i) + 0.5f;
        switch (kp.piece) {
        case Piece::Snare: kp.label = "SN"; break;
        case Piece::HiHat: kp.label = "HH"; break;
        case Piece::Tom1: kp.label = racks > 1 ? "T1" : "TOM"; break;
        case Piece::Tom2: kp.label = "T2"; break;
        case Piece::Tom3: kp.label = "T3"; break;
        case Piece::Tom4: kp.label = "T4"; break;
        case Piece::Floor1: kp.label = floors > 1 ? "F1" : "FT"; break;
        case Piece::Floor2: kp.label = "F2"; break;
        case Piece::Crash1: kp.label = crashes ? "C1" : "CR"; break;
        case Piece::Crash2: kp.label = "C2"; break;
        case Piece::Ride: kp.label = "RD"; break;
        case Piece::China: kp.label = "CH"; break;
        case Piece::Splash: kp.label = "SP"; break;
        case Piece::Cowbell: kp.label = "CB"; break;
        case Piece::Perc1: kp.label = extraMixed[0] ? "PERC" : extraName(extraKey[0]); break;
        case Piece::Perc2: kp.label = extraMixed[1] ? "PERC" : extraName(extraKey[1]); break;
        default: break;
        }
        kit.pieces.push_back(kp);
    }
    if (has[int(Piece::Kick)]) {
        // The kick is drawn big, behind the rest. As a kit stands it's
        // between the pieces either side of the kit's middle...
        float natural = float(n) / 2;
        int after = 0;  // the first lane past the middle
        while (after < n && across(lanes[size_t(after)]) < 0) after++;
        if (n > 0) {
            if (after == 0) natural = 0.5f - across(lanes[0]) / 0.3f;
            else if (after == n) natural = float(n) - 0.5f - across(lanes[size_t(n - 1)]) / 0.3f;
            else {
                float a = across(lanes[size_t(after - 1)]), b = across(lanes[size_t(after)]);
                natural = float(after) - 0.5f + (0 - a) / (b - a);
            }
            natural = std::clamp(std::round(natural), 0.0f, float(n));
        }
        // ...but a small kit has all its pieces on one side, which would
        // leave the kick out beyond the lanes with the snare across its
        // face. So it's kept under the lanes (a lane in from each edge),
        // on a join or under a lane, wherever the pieces that stand at
        // its own height (not those hung over it) are least in its way,
        // then nearest where it belongs and the kit's middle.
        auto low = [](Piece p) { return p == Piece::Snare || p == Piece::HiHat || p == Piece::Floor1 || p == Piece::Floor2 || p == Piece::Perc1 || p == Piece::Perc2; };
        const float from = n >= 2 ? 1 : 0, to = n >= 2 ? float(n - 1) : float(n);
        float x = float(n) / 2, best = 1e9f;
        for (float at = from; at <= to + 1e-3f; at += 0.5f) {
            float cost = std::fabs(at - natural) + 0.5f * std::fabs(at - float(n) / 2);
            for (int i = 0; i < n; i++)
                if (low(lanes[size_t(i)])) cost += 4 * std::max(0.0f, 1 - std::fabs(at - (float(i) + 0.5f)));
            if (cost < best - 1e-4f) {
                best = cost;
                x = at;
            }
        }
        KitPiece kp;
        kp.piece = Piece::Kick;
        kp.x = x;
        kp.label = "K";
        kit.pieces.push_back(kp);
        kit.doubleKick = doubleKick;
    }
    if (leftHanded) {
        // The same kit the other way round.
        for (auto& kp : kit.pieces) {
            kp.x = float(n) - kp.x;
            if (kp.column >= 0) kp.column = n - 1 - kp.column;
        }
        std::reverse(kit.pieces.begin(), kit.pieces.begin() + n);
    }
    for (int k = 0; k < 128; k++)
        if (on[k] >= 0) kit.pieceOf[size_t(k)] = int8_t(kit.Find(Piece(on[k])));
    return kit;
}

bool NeedsDoubleKick(const std::vector<double>& kicks) {
    // One foot keeps up sixteenths to about 105 beats a minute; runs of
    // four or more strokes closer than that are two feet's work. A bar or
    // so of them in a song is enough to want the second pedal.
    constexpr double kFast = 0.14;
    int inRuns = 0, run = 1;
    for (size_t i = 1; i <= kicks.size(); i++) {
        if (i < kicks.size() && kicks[i] - kicks[i - 1] < kFast && kicks[i] > kicks[i - 1]) {
            run++;
            continue;
        }
        if (run >= 4) inRuns += run;
        run = 1;
    }
    return inRuns >= 12;
}

bool PedalHatIsStruck(const std::vector<DrumHit>& hits) {
    int pedals = 0, busy = 0;
    for (size_t i = 0; i < hits.size(); i++) {
        if (hits[i].key == 42) return false;
        if (hits[i].key != 44) continue;
        pedals++;
        // What the hands play at the same moment: both of them, or the
        // ride, leaves only a foot for the hat.
        int hands = 0;
        bool ride = false;
        auto other = [&](const DrumHit& o) {
            if (o.key == 35 || o.key == 36 || o.key == 44) return;
            hands++;
            ride |= o.key == 51 || o.key == 53 || o.key == 59;
        };
        for (size_t j = i; j-- > 0 && hits[j].sec > hits[i].sec - 1e-4;) other(hits[j]);
        for (size_t j = i + 1; j < hits.size() && hits[j].sec < hits[i].sec + 1e-4; j++) other(hits[j]);
        busy += hands >= 2 || ride;
    }
    return pedals > 0 && busy * 10 < pedals;
}

float PieceHalfWidth(Piece p) {
    switch (p) {
    case Piece::Kick: return 1.3f;
    case Piece::Snare: return 0.78f;
    case Piece::HiHat: return 0.74f;
    case Piece::Tom1: return 0.58f;
    case Piece::Tom2: return 0.62f;
    case Piece::Tom3: return 0.66f;
    case Piece::Tom4: return 0.70f;
    case Piece::Floor1: return 0.82f;
    case Piece::Floor2: return 0.88f;
    case Piece::Crash1: return 0.95f;
    case Piece::Crash2: return 1.00f;
    case Piece::Ride: return 1.06f;
    case Piece::China: return 0.92f;
    case Piece::Splash: return 0.56f;
    case Piece::Cowbell: return 0.26f;
    case Piece::Perc1: return 0.52f;
    case Piece::Perc2: return 0.50f;
    default: return 0.5f;
    }
}

DrumLayout LayOutDrums(const DrumKit& kit, float w, float h, float k, float spread) {
    DrumLayout l;
    l.lanes = kit.columns;
    const bool kick = kit.Find(Piece::Kick) >= 0;
    const float span = float(kit.columns > 0 ? kit.columns : 3);  // a kick on its own still gets a width
    const float margin = 34 * k;                                   // room for the bar numbers at the left
    const float strip = 25 * k, under = 11 * k;  // under: the half of a note's target that's below the line
    l.top = 52 * k;
    l.floorY = std::round(h - 9 * k);
    // The kit: three eighths of the height, but never more than the
    // lanes have, which is what a short panel would leave them.
    const float kitMax = std::min({h * 0.38f, 440 * k, (l.floorY - l.top - strip - under) * 0.5f});
    const float uMax = std::max(1.0f, kitMax / kKitHeight);
    // Many pieces stand a lane and a half or more from the kick and clear
    // it as they are; two or three would crowd it, so their lanes are wider.
    const float widest = uMax * std::clamp(7.2f / span, 1.45f, kick ? 3.2f : 2.2f) * std::clamp(spread, 0.5f, 2.0f);
    l.cap = kick ? std::clamp(uMax * 0.38f, 20 * k, 30 * k) : 0;
    l.lane = std::max(8.0f, std::min((w - 2 * margin - 2 * l.cap) / span, widest));
    l.unit = std::min(uMax, l.lane / 1.3f);
    l.kitTop = l.floorY - kKitHeight * l.unit;
    l.hitY = std::max(l.top + 40 * k, std::floor(l.kitTop - strip - under));
    l.stripTop = l.hitY + under;
    l.stripBottom = l.stripTop + strip;
    // Lanes, columns and kit together sit in the middle.
    float left = -l.cap, right = span * l.lane + l.cap;
    for (const auto& kp : kit.pieces) {
        float x = kit.columns > 0 ? kp.x * l.lane : span * l.lane / 2, r = PieceHalfWidth(kp.piece) * l.unit;
        left = std::min(left, x - r);
        right = std::max(right, x + r);
    }
    l.x0 = std::round((w - (right - left)) / 2 - left);
    l.x1 = l.x0 + span * l.lane;
    l.left = l.x0 + left;
    l.right = l.x0 + right;
    return l;
}

bool HatOpenAt(const DrumChart& c, double sec) {
    auto it = std::upper_bound(c.hat.begin(), c.hat.end(), sec, [](double t, const HatChange& h) { return t < h.sec; });
    return it != c.hat.begin() && (it - 1)->open;
}

DrumChart BuildDrumChart(const Score& score, const Sequence& seq, int track, bool leftHanded) {
    DrumChart c;
    c.track = track;
    if (track < 0 || track >= int(score.tracks.size()) || seq.plays.empty()) {
        c.kit = MakeKit({}, false, leftHanded);
        return c;
    }
    const Track& tr = score.tracks[size_t(track)];
    auto sec = [&](int tick) { return seq.TickToSec(tick); };
    const int songEnd = seq.plays.back().tick + seq.plays.back().ticks;

    // hit adds a note's stroke; false for a number General MIDI has no
    // drum for (27–87 are its kit's), which tabs hold now and then and
    // nothing plays.
    auto hit = [&](const Note& n, int tick, int bar, float velocity) {
        DrumHit h;
        h.sec = sec(tick);
        h.key = DrumKey(n.fret);
        if (h.key < 27 || h.key > 87) return false;
        h.strike = h.key == 46 ? Strike::Open : h.key == 44 ? Strike::Pedal : h.key == 53 ? Strike::Bell : h.key == 37 ? Strike::Rim : Strike::Normal;
        h.bar = bar;
        h.velocity = std::clamp(velocity, 0.05f, 1.0f);
        h.ghost = n.ghost;
        h.accent = n.accent != Accent::None;
        c.hits.push_back(h);
        return true;
    };

    for (const Play& play : seq.plays) {
        if (play.bar < 0 || play.bar >= int(score.masterBars.size())) continue;
        const MasterBar& mb = score.masterBars[size_t(play.bar)];
        HighwayLine bl;
        bl.sec = play.sec;
        bl.bar = play.bar;
        bl.barStart = true;
        if (mb.hasSection) bl.section = mb.section.empty() ? mb.sectionLetter : mb.section;
        c.lines.push_back(bl);
        int step = kTicksPerQuarter * 4 / std::max(1, mb.denominator);
        if (mb.denominator >= 8 && mb.numerator % 3 == 0 && mb.numerator > 3) step *= 3;
        for (int t = step; t < play.ticks; t += step) {
            HighwayLine l;
            l.sec = sec(play.tick + t);
            l.bar = play.bar;
            c.lines.push_back(l);
        }
        // The notes, timed as BuildSequence times them: swung unless in a
        // tuplet, grace notes a 64th each before the beat or pushing it
        // along, tremolo strokes as a roll's repeats.
        auto tickOf = [&](int rel, bool straight) { return play.tick + (straight ? rel : SwingTick(mb.tripletFeel, rel)); };
        for (const Staff& st : tr.staves) {
            if (!st.percussion || play.bar >= int(st.bars.size())) continue;
            for (const Voice& voice : st.bars[size_t(play.bar)].voices) {
                const auto& beats = voice.beats;
                for (size_t i = 0; i < beats.size(); i++) {
                    const Beat& beat = beats[i];
                    if (beat.grace != Grace::None || beat.IsRest()) continue;
                    const bool straight = beat.tupletNumerator != beat.tupletDenominator;
                    const int beatTick = tickOf(beat.start, straight);
                    int graces = 0;
                    for (size_t k = i; k-- > 0 && beats[k].grace != Grace::None;) graces++;
                    int delay = 0;
                    std::vector<int> graced;  // the drums the grace notes are on
                    for (int g = 0; g < graces; g++) {
                        const Beat& gb = beats[i - size_t(graces - g)];
                        int at = gb.grace == Grace::OnBeat ? beatTick + g * kGraceTicks : beatTick - (graces - g) * kGraceTicks;
                        if (gb.grace == Grace::OnBeat) delay = (g + 1) * kGraceTicks;
                        if (at < 0) continue;
                        for (const Note& n : gb.notes) {
                            if (!hit(n, at, play.bar, Velocity(n) * 0.8f)) continue;
                            c.hits.back().grace = true;
                            graced.push_back(c.hits.back().key);
                        }
                    }
                    const int on = beatTick + delay;
                    for (const Note& n : beat.notes) {
                        if (n.tieDestination) continue;
                        int dur = tickOf(beat.start + beat.ticks, straight) - on;
                        float vel = Velocity(n);
                        if (n.dead) {
                            dur = std::min(dur, 60);
                            vel *= 0.6f;
                        }
                        if (n.palmMute) dur = std::max(60, dur * 2 / 3);
                        if (n.staccato) dur = std::max(60, dur / 2);
                        if (n.letRing) dur = std::max(dur, std::min(dur * 3, play.tick + play.ticks + kTicksPerQuarter * 2 - on));
                        int stroke = beat.tremoloPicking ? kTicksPerQuarter * 4 / beat.tremoloPicking : dur;
                        if (stroke <= 0) stroke = std::max(1, dur);
                        size_t first = c.hits.size();
                        for (int t = on; t < on + dur && t < songEnd; t += stroke)
                            if (!hit(n, t, play.bar, vel)) break;
                        const size_t strokes = c.hits.size() - first;
                        // A flam is the note on the drum its grace note is on.
                        if (strokes > 0 && std::find(graced.begin(), graced.end(), c.hits[first].key) != graced.end()) c.hits[first].flam = true;
                        if (strokes > 1) {
                            for (size_t k = first; k < c.hits.size(); k++) c.hits[k].roll = true;
                            c.hits[first].rollEnd = c.hits.back().sec;
                            c.longestRoll = std::max(c.longestRoll, c.hits.back().sec - c.hits[first].sec);
                        }
                    }
                }
            }
        }
    }
    std::stable_sort(c.hits.begin(), c.hits.end(), [](const DrumHit& a, const DrumHit& b) { return a.sec < b.sec; });
    std::stable_sort(c.lines.begin(), c.lines.end(), [](const HighwayLine& a, const HighwayLine& b) { return a.sec < b.sec; });

    // The kit: what's played, and whether the kicks want two pedals.
    std::vector<int> keys;
    std::vector<double> kicks;
    bool seen[128] = {};
    for (const DrumHit& h : c.hits) {
        if (!seen[h.key]) keys.push_back(h.key);
        seen[h.key] = true;
        if ((h.key == 35 || h.key == 36) && !h.grace && (kicks.empty() || h.sec > kicks.back())) kicks.push_back(h.sec);
    }
    c.kit = MakeKit(keys, NeedsDoubleKick(kicks), leftHanded);
    if (PedalHatIsStruck(c.hits))
        for (DrumHit& h : c.hits)
            if (h.strike == Strike::Pedal) h.strike = Strike::Normal;
    const int kick = c.kit.Find(Piece::Kick), hat = c.kit.Find(Piece::HiHat);
    double lastKick = -10;
    int foot = 0;
    for (DrumHit& h : c.hits) {
        h.piece = c.kit.pieceOf[size_t(h.key)];
        if (h.piece == kick && kick >= 0 && c.kit.doubleKick) {
            // A run goes foot to foot from the leading one; a kick on its
            // own is the leading foot's.
            if (h.sec - lastKick < 0.14 && h.sec > lastKick) foot = 1 - foot;
            else if (h.sec > lastKick) foot = 0;
            h.foot = foot;
            lastKick = h.sec;
        }
        if (h.piece == hat && hat >= 0) {
            bool open = h.strike == Strike::Open;
            if (c.hat.empty() ? open : c.hat.back().open != open) c.hat.push_back({h.sec, open});
        }
    }
    return c;
}

}  // namespace fw
