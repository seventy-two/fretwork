#include "fingering.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace fw {

void FingerPitched(Staff& st, const std::function<int(const Note&)>& pitchOf) {
    const int n = st.Strings();
    if (n == 0) return;
    for (auto& bar : st.bars)
        for (auto& v : bar.voices)
            for (auto& beat : v.beats) {
                std::vector<bool> used(size_t(n) + 1);
                // Highest notes first, each on the highest free string it fits.
                std::vector<std::pair<int, Note*>> byPitch;
                for (auto& note : beat.notes) byPitch.push_back({pitchOf(note), &note});
                std::stable_sort(byPitch.begin(), byPitch.end(), [](auto& a, auto& b) { return a.first > b.first; });
                for (auto& [pitch, note] : byPitch) {
                    if (pitch < 0) continue;
                    int best = -1;
                    for (int s = n; s >= 1; s--) {
                        int f = pitch - st.StringPitch(s);
                        if (!used[size_t(s)] && f >= 0 && f <= 24) {
                            best = s;
                            break;
                        }
                    }
                    if (best < 0) {  // out of range: the nearest string, any fret
                        best = pitch >= st.StringPitch(n) ? n : 1;
                    }
                    used[size_t(best)] = true;
                    note->string = best;
                    note->fret = pitch - st.StringPitch(best);
                }
            }
}

std::vector<int> FrettedTuning(bool bass, int lowest) {
    std::vector<int> t = bass ? std::vector<int>{43, 38, 33, 28} : std::vector<int>{64, 59, 55, 50, 45, 40};
    // Each string added is a fourth below the last.
    for (int extra = 0; extra < (bass ? 1 : 2) && lowest < t.back(); extra++) t.push_back(t.back() - 5);
    if (lowest < t.back()) t.back() = std::max(0, lowest);
    return t;
}

namespace {

constexpr int kFrets = 24;  // the highest fret used while a note fits lower
constexpr int kReach = 5;   // frets a chord may span before it's a last resort

// A way to play a chord.
struct Shape {
    std::vector<FretPlace> places;  // per pitch, as given
    int lo = 0, hi = 0;             // the lowest and highest fretted frets; 0 if all are open
};

// shapesOf lists the ways to play a chord's pitches (order: indices by
// rising pitch) on rising strings, spanning at most reach frets.
void shapesOf(const std::vector<int>& open, const std::vector<int>& pitches, const std::vector<size_t>& order, int reach,
              size_t k, int minString, Shape& cur, std::vector<Shape>& out) {
    if (out.size() >= 400) return;
    if (k == order.size()) {
        out.push_back(cur);
        return;
    }
    const int n = int(open.size());
    const int pitch = pitches[order[k]];
    // Strings left must be enough for the notes left.
    for (int s = minString; s <= n - int(order.size() - k - 1); s++) {
        const int f = pitch - open[size_t(s) - 1];
        if (f < 0) continue;
        // Past the last fret only on the top string, for a note above everything.
        if (f > kFrets && s != n) continue;
        Shape saved = cur;
        cur.places[order[k]] = {s, f};
        if (f > 0) {
            cur.lo = cur.lo == 0 ? f : std::min(cur.lo, f);
            cur.hi = std::max(cur.hi, f);
        }
        if (cur.hi - cur.lo <= reach) shapesOf(open, pitches, order, reach, k + 1, s + 1, cur, out);
        cur = saved;
    }
}

// lastResort plays what it can of a chord nothing fits: each note, from
// the top, on the highest free string that reaches it; the rest are left
// out (string 0).
Shape lastResort(const std::vector<int>& open, const std::vector<int>& pitches, const std::vector<size_t>& order) {
    Shape sh;
    sh.places.resize(pitches.size());
    const int n = int(open.size());
    std::vector<bool> used(size_t(n) + 1);
    for (size_t k = order.size(); k-- > 0;) {
        const int pitch = pitches[order[k]];
        for (int s = n; s >= 1; s--) {
            const int f = pitch - open[size_t(s) - 1];
            if (used[size_t(s)] || f < 0 || (f > kFrets && s != n)) continue;
            used[size_t(s)] = true;
            sh.places[order[k]] = {s, f};
            if (f > 0) {
                sh.lo = sh.lo == 0 ? f : std::min(sh.lo, f);
                sh.hi = std::max(sh.hi, f);
            }
            break;
        }
    }
    return sh;
}

// shapeCost is what a shape costs with the hand at a position (the fret
// under the first finger): stretches past four frets, open strings mixed
// in high up the neck, and the height itself, a little (tab is easiest
// read, and most often written, near the nut).
double shapeCost(const Shape& sh, int hand) {
    double c = sh.lo == 0 ? 0 : 0.06 * hand;  // all open: the hand is free
    for (const auto& p : sh.places) {
        if (p.string == 0) {
            c += 20;
            continue;
        }
        if (p.fret == 0) {
            if (hand >= 5) c += 0.5;
            continue;
        }
        if (p.fret > hand + 3) c += 1.5 * (p.fret - hand - 3);
        if (p.fret > 15) c += 0.15 * (p.fret - 15);
        if (p.fret > kFrets) c += 2;
    }
    return c;
}

// A shape with the hand somewhere: what the search steps between.
struct State {
    int shape = 0, hand = 1;
    double cost = 0;
    int back = -1;
};

}  // namespace

std::vector<std::vector<FretPlace>> FingerFretted(const std::vector<int>& tuning, const std::vector<FretChord>& chords) {
    std::vector<std::vector<FretPlace>> result(chords.size());
    if (tuning.empty()) {
        for (size_t i = 0; i < chords.size(); i++) result[i].resize(chords[i].pitches.size());
        return result;
    }
    // Open pitches by string, 1 the lowest.
    std::vector<int> open(tuning.rbegin(), tuning.rend());

    // The shortest path through the chords' shapes: a step costs the
    // shape itself, the hand's move, and stopping a string still ringing.
    std::vector<std::vector<Shape>> shapes(chords.size());
    std::vector<std::vector<State>> states(chords.size());
    for (size_t i = 0; i < chords.size(); i++) {
        const auto& pitches = chords[i].pitches;
        std::vector<size_t> order(pitches.size());
        for (size_t k = 0; k < order.size(); k++) order[k] = k;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return pitches[a] < pitches[b]; });
        auto& sh = shapes[i];
        Shape cur;
        cur.places.resize(pitches.size());
        shapesOf(open, pitches, order, kReach, 0, 1, cur, sh);
        if (sh.empty()) shapesOf(open, pitches, order, 99, 0, 1, cur, sh);
        if (sh.empty()) sh.push_back(lastResort(open, pitches, order));
        // The hands each shape can be played with: the first finger on its
        // lowest fret or up to a stretch below it. Open strings alone
        // leave the hand wherever it's wanted.
        auto hands = [](const Shape& s) {
            if (s.lo == 0) return std::pair<int, int>{1, 15};
            return std::pair<int, int>{s.hi - s.lo > 4 ? s.lo : std::max(1, std::min(s.lo, s.hi - 4)), s.lo};
        };
        auto best = [&](const Shape& s) {
            double c = 1e9;
            for (int h = hands(s).first; h <= hands(s).second; h++) c = std::min(c, shapeCost(s, h));
            return c;
        };
        if (sh.size() > 12) {
            std::stable_sort(sh.begin(), sh.end(), [&](const Shape& a, const Shape& b) { return best(a) < best(b); });
            sh.resize(12);
        }
        for (size_t k = 0; k < sh.size(); k++)
            for (int h = hands(sh[k]).first; h <= hands(sh[k]).second; h++) states[i].push_back({int(k), h, shapeCost(sh[k], h), -1});
        if (i == 0) continue;
        const auto& prev = states[i - 1];
        const FretChord& pc = chords[i - 1];
        const int gap = chords[i].tick - pc.tick;
        // After a long gap the hand has had time to move.
        const double moveWeight = gap >= kTicksPerQuarter * 4 ? 0.3 : 1.0;
        for (auto& st : states[i]) {
            const Shape& s = sh[size_t(st.shape)];
            double bestCost = 1e18;
            for (size_t p = 0; p < prev.size(); p++) {
                const Shape& ps = shapes[i - 1][size_t(prev[p].shape)];
                const int move = std::abs(prev[p].hand - st.hand);
                double c = prev[p].cost + moveWeight * move + (move > 0 ? 0.5 * moveWeight : 0);
                for (size_t a = 0; a < ps.places.size(); a++) {
                    if (ps.places[a].string == 0 || a >= pc.ends.size() || pc.ends[a] <= chords[i].tick + 30) continue;
                    for (size_t b = 0; b < s.places.size(); b++)
                        if (s.places[b].string == ps.places[a].string && pitches[b] != pc.pitches[a]) c += 3;
                }
                if (c < bestCost) bestCost = c, st.back = int(p);
            }
            st.cost += bestCost;
        }
    }
    if (chords.empty()) return result;
    int at = 0;
    for (size_t k = 1; k < states.back().size(); k++)
        if (states.back()[k].cost < states.back()[size_t(at)].cost) at = int(k);
    for (size_t i = chords.size(); i-- > 0;) {
        const State& st = states[i][size_t(at)];
        result[i] = shapes[i][size_t(st.shape)].places;
        at = st.back;
    }
    return result;
}

}  // namespace fw
