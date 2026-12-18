#include "highway.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <map>

namespace fw {

namespace {

constexpr int kGraceTicks = 60;  // as the sequence plays them: a 64th each

std::string amount(int quarterTones) {
    switch (quarterTones) {
    case 1: return "\xC2\xBC";  // ¼
    case 2: return "\xC2\xBD";  // ½
    case 3: return "\xC2\xBE";  // ¾
    case 4: return "full";
    case 6: return "1\xC2\xBD";
    case 8: return "2";
    }
    char buf[16];
    std::snprintf(buf, sizeof buf, "%g", quarterTones / 4.0);
    return buf;
}

std::string textOf(const Note& n) {
    std::string f = std::to_string(n.fret);
    if (n.dead) return "x";
    if (n.harmonic == Harmonic::Natural) return "<" + f + ">";
    if (n.ghost) return "(" + f + ")";
    return f;
}

void add(std::string& s, const std::string& part) {
    if (part.empty()) return;
    if (!s.empty()) s += " ";
    s += part;
}

// markReached links each note that's hammered, pulled or slid to with the
// one it comes from on its string, and says so on it; palm mutes and
// tremolo picking are named where they start, not on every note. A palm
// mute also runs on from each muted note to the next on its string, and
// is named once where it starts: on a note whose string wasn't muted just
// before, unless the notes struck just before it were muted too (then
// the hand is already down, and it's the same P.M.).
void markReached(Highway& h) {
    std::vector<int> last(size_t(h.strings + 1), -1);
    // The notes struck together now, and those before them: when, and
    // whether muted.
    double nowOn = -1e9, prevOn = -1e9;
    bool nowMuted = false, prevMuted = false, named = false;
    for (size_t i = 0; i < h.gems.size(); i++) {
        Gem& g = h.gems[i];
        if (!g.grace && g.sec > nowOn + 1e-6) {
            prevOn = nowOn;
            prevMuted = nowMuted;
            nowOn = g.sec;
            nowMuted = g.palmMute;
            named = false;
        }
        int pi = last[size_t(g.string)];
        const Gem* prev = pi >= 0 ? &h.gems[size_t(pi)] : nullptr;
        if (prev && g.sec - prev->endSec > 2) prev = nullptr;  // too long ago to be joined
        if (prev && prev->slideTo) {
            g.from = pi;
            g.mark = g.fret < prev->fret ? "\\" : "/";
            if (prev->slideTo == 2) g.legato = true;
        } else if (g.mark == "h") {
            if (prev) g.from = pi;
            if (prev && g.fret < prev->fret) g.mark = "p";
        }
        if (g.tap) g.mark = "T";
        bool carriesOn = prev && g.sec - prev->sec < 0.6;
        if (g.tremolo && !(carriesOn && prev->tremolo)) add(g.detail, "trem");
        if (g.palmMute) {
            g.muteEnd = g.endSec;
            if (carriesOn && prev->palmMute) {
                h.gems[size_t(pi)].muteEnd = g.sec;
                h.gems[size_t(pi)].muteJoins = true;
            } else if (!g.grace && !named && !(prevMuted && nowOn - prevOn < 0.6)) {
                add(g.detail, "P.M.");
                named = true;
            }
        }
        last[size_t(g.string)] = int(i);
    }
}

// markRepeats finds the notes struck again just as they were: the same
// strings and frets as the notes before, soon after, in the same bar,
// with nothing new to say.
void markRepeats(Highway& h) {
    size_t line = 0;
    int barNo = 0, prevBar = -1;  // bars counted as played, so a repeated bar starts afresh
    size_t pa = 0, pb = 0;        // the notes struck before
    for (size_t i = 0; i < h.gems.size();) {
        size_t j = i;
        while (j < h.gems.size() && h.gems[j].sec - h.gems[i].sec < 1e-6) j++;
        while (line < h.lines.size() && h.lines[line].sec <= h.gems[i].sec + 1e-6) {
            if (h.lines[line].barStart) barNo++;
            line++;
        }
        bool same = pb > pa && j - i == pb - pa && barNo == prevBar && h.gems[i].sec - h.gems[pa].sec < 0.6;
        for (size_t a = i; same && a < j; a++) {
            const Gem& g = h.gems[a];
            bool found = false;
            for (size_t b = pa; b < pb && !found; b++) {
                const Gem& o = h.gems[b];
                found = o.string == g.string && o.fret == g.fret && o.text == g.text && o.palmMute == g.palmMute;
            }
            same = found && !g.grace && g.mark.empty() && g.detail.empty() && g.from < 0;
        }
        for (size_t a = i; same && a < j; a++) h.gems[a].repeat = true;
        // Grace notes pass too quickly to be what's repeated.
        if (!h.gems[i].grace) {
            pa = i;
            pb = j;
            prevBar = barNo;
        }
        i = j;
    }
}

// findPositions follows the fretting hand through the notes: the fret
// its first finger is at for each, chosen over the whole track so that
// it moves as seldom and as little as it can, stretches little, and sits
// on the lowest notes it plays. A position reaches five frets, six up
// the neck where they're close together; a fret fewer is comfortable.
void findPositions(Highway& h) {
    struct Onset {
        double sec;
        int lo, hi;
        bool shape;  // a chord shape with no open strings: the first finger is at its lowest fret
    };
    std::vector<Onset> on;
    int top = 0;
    for (size_t i = 0; i < h.gems.size();) {
        size_t j = i;
        int a = 1 << 20, b = -1, fretted = 0;
        bool open = false;
        for (; j < h.gems.size() && h.gems[j].sec - h.gems[i].sec < 1e-6; j++) {
            const Gem& g = h.gems[j];
            if (g.fret == 0 && !g.dead) open = true;
            if (g.fret <= 0 || g.dead || g.tap) continue;
            a = std::min(a, g.fret);
            b = std::max(b, g.fret);
            fretted++;
        }
        if (b >= 0) {
            // Past any real neck is planned as fret 48: keeps the plan
            // small, and its frets in a byte.
            a = std::min(a, 48);
            b = std::min(b, 48);
            on.push_back({h.gems[i].sec, a, b, fretted > 1 && !open});
            top = std::max(top, a);
        }
        i = j;
    }
    if (on.empty()) return;
    const float kNo = 1e9f;
    auto reach = [](int p) { return p >= 12 ? 6 : 5; };
    // What it costs to play an onset with the first finger at fret p.
    auto cost = [&](const Onset& o, int p) {
        if (p > o.lo) return kNo;
        if (o.hi > p + reach(p) - 1) return p == o.lo ? 0.0f : kNo;  // a chord wider than any hand: from its lowest note
        int over = o.hi - (p + reach(p) - 2);
        return float(std::max(0, over)) + (o.shape ? 2.0f : 0.02f) * float(o.lo - p);
    };
    const size_t states = size_t(top) + 1;  // frets 1…top
    std::vector<float> best(states, kNo), next(states);
    std::vector<uint8_t> back(on.size() * states, 0);
    for (int p = 1; p <= top; p++) best[size_t(p)] = cost(on[0], p);
    for (size_t i = 1; i < on.size(); i++) {
        // After a pause the hand can be anywhere for next to nothing.
        bool rested = on[i].sec - on[i - 1].sec > 1.5;
        for (int p = 1; p <= top; p++) {
            float c = cost(on[i], p), b = kNo;
            int from = p;
            if (c < kNo)
                for (int q = 1; q <= top; q++) {
                    if (best[size_t(q)] >= kNo) continue;
                    float move = p == q ? 0 : rested ? 1 : 4 + 0.5f * float(std::abs(p - q));
                    if (best[size_t(q)] + move < b) {
                        b = best[size_t(q)] + move;
                        from = q;
                    }
                }
            next[size_t(p)] = b < kNo ? b + c : kNo;
            back[i * states + size_t(p)] = uint8_t(from);
        }
        best.swap(next);
    }
    int p = 1;
    for (int q = 1; q <= top; q++)
        if (best[size_t(q)] < best[size_t(p)]) p = q;
    std::vector<int> at(on.size());
    for (size_t i = on.size(); i-- > 0;) {
        at[i] = p;
        p = back[i * states + size_t(p)];
    }
    for (size_t i = 0; i < on.size(); i++) {
        if (i == 0 || at[i] != at[i - 1]) h.positions.push_back({on[i].sec, at[i], 4});
        HandPosition& hp = h.positions.back();
        hp.span = std::max(hp.span, on[i].hi - hp.fret + 1);
    }
}

}  // namespace

float Perspective::Scale(double t) const {
    // Just past the hit line things carry on growing a little, then stop.
    double z = std::max(t, -0.25 * ahead) / ahead;
    return float(1.0 / (1.0 + z * depth));
}

Perspective MakePerspective(float left, float top, float width, float height, float bottom, double ahead, float depth) {
    Perspective p;
    p.ahead = ahead;
    p.depth = std::max(0.5f, depth);
    p.cx = left + width / 2;
    p.hitY = top + height - bottom;
    float farY = top + std::max(8.0f, height * 0.04f);
    // The far end, `ahead` away, is 1 / (1 + depth) of the way from the
    // vanishing point to the hit line.
    p.vanishY = (farY * (1 + p.depth) - p.hitY) / p.depth;
    // Wide enough to read, never wider than the panel lets the hit line
    // be, and no wider than a lane per string needs.
    p.halfW = std::min(width * 0.36f, (p.hitY - top) * 0.62f);
    return p;
}

Camera::Point Camera::Project(float x, float y, float z) const {
    float dx = x - eye[0], dy = y - eye[1], dz = z - eye[2];
    float depth = dx * fwd[0] + dy * fwd[1] + dz * fwd[2];
    Point p;
    if (depth < focal * 0.02f) return p;
    p.scale = focal / depth;
    p.x = cx + (dx * right[0] + dy * right[1] + dz * right[2]) * p.scale;
    p.y = cy - (dx * up[0] + dy * up[1] + dz * up[2]) * p.scale;
    return p;
}

Camera MakeCamera(float focal, float yaw, float pitch, float ax, float ay, float horizonY) {
    Camera c;
    c.focal = focal;
    float sy = std::sin(-yaw), cw = std::cos(-yaw), sp = std::sin(pitch), cp = std::cos(pitch);
    float right[3] = {cw, 0, -sy}, up[3] = {sy * sp, cp, cw * sp}, fwd[3] = {sy * cp, -sp, cw * cp};
    // It looks straight at the point above the origin that the tilt puts
    // the horizon where it's wanted.
    c.cx = ax;
    c.cy = horizonY + focal * std::tan(pitch);
    // The origin is `focal` in front of it, for a scale of one, and as far
    // below what it looks at as it's drawn.
    float below = c.cy - ay;
    for (int i = 0; i < 3; i++) {
        c.right[i] = right[i];
        c.up[i] = up[i];
        c.fwd[i] = fwd[i];
        c.eye[i] = -(up[i] * below + fwd[i] * focal);
    }
    return c;
}

bool FretWindow(const Highway& h, double from, double to, float& lo, float& hi, double loopA, double loopB) {
    const int most = 12;  // frets shown at once, at most
    int a = 1 << 20, b = -1;
    double first = -1;
    bool full = false;
    auto scan = [&](double x, double y) {
        auto it = std::lower_bound(h.gems.begin(), h.gems.end(), x, [](const Gem& g, double v) { return g.sec < v; });
        for (; !full && it != h.gems.end() && it->sec <= y; ++it) {
            if (it->fret <= 0) continue;
            int na = std::min(a, it->fret), nb = std::max(b, it->fret);
            // What's struck first is always in; after that, only what fits.
            if (b >= 0 && nb - na + 1 > most && it->sec > first + 1e-6) {
                full = true;
                break;
            }
            if (b < 0) first = it->sec;
            a = na;
            b = nb;
        }
    };
    if (loopB > loopA && to >= loopB) {
        from = std::max(from, loopA);
        scan(from, loopB - 1e-5);
        first = -1;  // nothing more is struck with the first note
        scan(loopA, std::min(loopA + (to - loopB), from));
    } else {
        scan(from, to);
    }
    if (b < 0) return false;
    lo = std::max(0.0f, float(a) - 1.5f);
    hi = float(b) + 0.5f;
    return true;
}

bool FollowFrets(float needLo, float needHi, float& lo, float& hi) {
    const float least = 7;  // frets shown, at least
    const float slack = 3;  // how much too wide it may stay
    float width = std::max(least, needHi - needLo);
    bool inside = needLo >= lo - 1e-3f && needHi <= hi + 1e-3f;
    if (inside && (hi - lo) - width <= slack) return false;
    // The room to spare goes mostly on the side the notes are heading
    // for, so the next one that way is already in; evenly if they're
    // somewhere else altogether, or the frets are only closing in.
    float spare = width - (needHi - needLo), before = 0.5f;
    if (hi > lo && !inside && needLo < hi && needHi > lo) before = needLo < lo ? 2 / 3.0f : 1 / 3.0f;
    lo = std::max(0.0f, needLo - spare * before);
    hi = lo + width;
    return true;
}

double LookAhead(const Highway& h, double now, double base, double loopA, double loopB) {
    if (base <= 0 || h.gems.empty()) return base;
    // The near quarter of the view is over half its height, where the
    // numbers are read: this many notes there are comfortable.
    const double comfortable = 6;
    const double window = base / 4;
    double from = now - window, to = now + 1.5 * base;
    if (loopB > loopA) {
        from = std::max(from, loopA);
        to = std::min(to, loopB - 1e-5);
    }
    std::vector<double> onsets;  // chords count once
    auto it = std::lower_bound(h.gems.begin(), h.gems.end(), from, [](const Gem& g, double v) { return g.sec < v; });
    for (; it != h.gems.end() && it->sec <= to; ++it)
        if (!it->grace && (onsets.empty() || it->sec > onsets.back() + 1e-6)) onsets.push_back(it->sec);
    size_t most = 0;
    for (size_t i = 0, j = 0; i < onsets.size(); i++) {
        while (onsets[i] - onsets[j] >= window) j++;
        most = std::max(most, i - j + 1);
    }
    if (double(most) <= comfortable) return base;
    return base * std::max(0.6, comfortable / double(most));
}

int PositionAt(const Highway& h, double sec) {
    auto it = std::upper_bound(h.positions.begin(), h.positions.end(), sec, [](double v, const HandPosition& p) { return v < p.sec; });
    return int(it - h.positions.begin()) - 1;
}

const Gem* NextGem(const Highway& h, double sec) {
    auto it = std::lower_bound(h.gems.begin(), h.gems.end(), sec, [](const Gem& g, double v) { return g.sec < v; });
    return it == h.gems.end() ? nullptr : &*it;
}

int BarsBetween(const Highway& h, double from, double to) {
    int n = 0;
    auto it = std::upper_bound(h.lines.begin(), h.lines.end(), from, [](double v, const HighwayLine& l) { return v < l.sec; });
    for (; it != h.lines.end() && it->sec <= to; ++it)
        if (it->barStart) n++;
    return n;
}

float LaneAcross(int string, int strings) {
    if (strings <= 0) return 0;
    return -1 + (2.0f * float(string) - 1) / float(strings);
}

namespace {

bool stringed(const Score& score, int track) {
    if (track < 0 || track >= int(score.tracks.size())) return false;
    const Track& t = score.tracks[size_t(track)];
    return !t.Percussion() && !t.staves.empty() && !t.Main().tuning.empty();
}

// collect gathers a track's gems, lines and chords, unsorted.
Highway collect(const Score& score, const Sequence& seq, int track) {
    Highway h;
    h.track = track;
    if (!stringed(score, track)) return h;
    const Track& tr = score.tracks[size_t(track)];
    const Staff& st = tr.Main();
    h.strings = st.Strings();
    for (int s = 1; s <= h.strings; s++) h.tuning.push_back(st.StringPitch(s) + st.capo);

    std::map<int, size_t> last;  // the latest gem on each string, for ties
    auto sec = [&](int tick) { return seq.TickToSec(tick); };

    for (size_t pi = 0; pi < seq.plays.size(); pi++) {
        const Play& play = seq.plays[pi];
        if (play.bar < 0 || play.bar >= int(score.masterBars.size())) continue;
        const MasterBar& mb = score.masterBars[size_t(play.bar)];

        // Lines across: the bar, then its beats.
        HighwayLine bl;
        bl.sec = play.sec;
        bl.bar = play.bar;
        bl.barStart = true;
        if (mb.hasSection) bl.section = mb.section.empty() ? mb.sectionLetter : mb.section;
        h.lines.push_back(bl);
        int step = kTicksPerQuarter * 4 / std::max(1, mb.denominator);
        // Compound time is felt in dotted beats.
        if (mb.denominator >= 8 && mb.numerator % 3 == 0 && mb.numerator > 3) step *= 3;
        for (int t = step; t < play.ticks; t += step) {
            HighwayLine l;
            l.sec = sec(play.tick + t);
            l.bar = play.bar;
            h.lines.push_back(l);
        }

        if (play.bar >= int(st.bars.size())) continue;
        const Bar& bar = st.bars[size_t(play.bar)];
        for (const Voice& voice : bar.voices) {
            const auto& beats = voice.beats;
            for (size_t i = 0; i < beats.size(); i++) {
                const Beat& beat = beats[i];
                if (beat.grace != Grace::None || beat.IsRest()) continue;
                int onTick = play.tick + beat.start;
                // Grace notes, as the sequence plays them: a 64th each
                // before the beat, or on it pushing it along.
                int graces = 0;
                for (size_t k = i; k-- > 0 && beats[k].grace != Grace::None;) graces++;
                int delay = 0;
                for (int g = 0; g < graces; g++) {
                    const Beat& gb = beats[i - size_t(graces - g)];
                    int at = gb.grace == Grace::OnBeat ? onTick + g * kGraceTicks : onTick - (graces - g) * kGraceTicks;
                    if (gb.grace == Grace::OnBeat) delay = (g + 1) * kGraceTicks;
                    bool graceMuted = false;
                    for (const auto& n : gb.notes) graceMuted |= n.palmMute;
                    for (const auto& n : gb.notes) {
                        if (n.string < 1 || n.string > h.strings) continue;
                        Gem gem;
                        gem.sec = sec(at);
                        gem.endSec = sec(at + kGraceTicks);
                        gem.string = n.string;
                        gem.fret = n.fret;
                        gem.bar = play.bar;
                        gem.grace = true;
                        gem.dead = n.dead;
                        gem.palmMute = graceMuted;
                        gem.text = textOf(n);
                        last[n.string] = h.gems.size();
                        h.gems.push_back(gem);
                    }
                }
                double on = sec(onTick + delay), off = sec(play.tick + beat.start + beat.ticks);
                if (!beat.chord.empty()) h.chords.push_back({on, beat.chord});
                int struck = 0;
                // A palm mute is the whole hand's: tab writes P.M. over a
                // beat if any of its notes is muted, and files often mark
                // only one note of a chord. So here it mutes them all.
                bool muted = false;
                for (const auto& n : beat.notes) {
                    if (!n.tieDestination) struck++;
                    muted |= n.palmMute;
                }
                for (const auto& n : beat.notes) {
                    if (n.string < 1 || n.string > h.strings) continue;
                    auto prev = last.find(n.string);
                    if (n.tieDestination && prev != last.end()) {
                        Gem& g = h.gems[prev->second];
                        g.endSec = std::max(g.endSec, off);
                        // A bend or vibrato that starts on a tied beat
                        // still wants saying.
                        if (n.HasBend() && g.detail.find("\xE2\x86\x91") == std::string::npos) {
                            int top = 0;
                            for (const auto& p : n.bend) top = std::max(top, p.value);
                            add(g.detail, "\xE2\x86\x91" + amount(top));
                        }
                        if (n.vibrato && !g.vibrato) {
                            g.vibrato = true;
                            add(g.detail, "~");
                        }
                        continue;
                    }
                    Gem gem;
                    gem.sec = on;
                    gem.endSec = std::max(on, off);
                    gem.string = n.string;
                    gem.fret = n.fret;
                    gem.bar = play.bar;
                    gem.chord = struck > 1;
                    gem.ghost = n.ghost;
                    gem.dead = n.dead;
                    gem.palmMute = muted;
                    gem.harmonic = n.harmonic != Harmonic::None;
                    gem.vibrato = n.vibrato || beat.whammyVibrato;
                    gem.tremolo = beat.tremoloPicking != 0;
                    gem.tap = beat.tap;
                    gem.legato = n.hammerPullDestination || beat.tap;
                    gem.text = textOf(n);
                    // Hammer-ons, pull-offs and slides between notes are
                    // marked once the gems are in order, below.
                    if (n.slideIn == Slide::IntoFromBelow) gem.mark = "/";
                    if (n.slideIn == Slide::IntoFromAbove) gem.mark = "\\";
                    if (n.hammerPullDestination) gem.mark = "h";  // or p, once it's known where from
                    if (n.slideOut == Slide::Shift) gem.slideTo = 1;
                    if (n.slideOut == Slide::Legato) gem.slideTo = 2;
                    std::string& lb = gem.detail;
                    if (n.HasBend()) {
                        int top = 0;
                        for (const auto& p : n.bend) top = std::max(top, p.value);
                        bool pre = !n.bend.empty() && n.bend.front().value > 0;
                        add(lb, std::string(pre ? "pb " : "\xE2\x86\x91") + amount(top));
                    }
                    if (gem.vibrato) add(lb, "~");
                    if (!beat.whammy.empty()) add(lb, "w/bar");
                    if (n.harmonic != Harmonic::None && n.harmonic != Harmonic::Natural)
                        add(lb, n.harmonic == Harmonic::Artificial ? "A.H." : n.harmonic == Harmonic::Pinch ? "P.H." : n.harmonic == Harmonic::Tap ? "T.H." : "H");
                    if (n.trillFret >= 0) add(lb, "tr " + std::to_string(n.trillFret));
                    // A slide off the neck says which way it goes.
                    if (n.slideOut == Slide::OutDown) add(lb, "\\");
                    if (n.slideOut == Slide::OutUp) add(lb, "/");
                    last[n.string] = h.gems.size();
                    h.gems.push_back(gem);
                }
            }
        }
    }

    return h;
}

// lowerByAString says whether `low`'s strings are `high`'s moved down one:
// the same instrument split over two tracks, as an eight-string guitar
// has to be in a Guitar Pro 5 file.
bool lowerByAString(const Score& score, int high, int low) {
    if (high == low || !stringed(score, high) || !stringed(score, low)) return false;
    const Staff& a = score.tracks[size_t(high)].Main();
    const Staff& b = score.tracks[size_t(low)].Main();
    int n = a.Strings();
    if (n < 6 || b.Strings() != n || a.capo != b.capo) return false;
    for (int s = 1; s < n; s++)
        if (b.StringPitch(s + 1) != a.StringPitch(s)) return false;
    return b.StringPitch(1) < a.StringPitch(1);
}

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

int PairTrack(const Score& score, int track, bool* named) {
    if (named) *named = false;
    if (!stringed(score, track)) return -1;
    // Tracks tuned as this one, and those a string lower, in order: the
    // first of one goes with the first of the other, and so on.
    auto tunedAs = [&](int t) {
        const Staff& a = score.tracks[size_t(track)].Main();
        const Staff& b = score.tracks[size_t(t)].Main();
        return stringed(score, t) && b.tuning == a.tuning && b.capo == a.capo;
    };
    std::vector<int> same, lowers;
    for (int t = 0; t < int(score.tracks.size()); t++) {
        if (tunedAs(t)) same.push_back(t);
        if (lowerByAString(score, track, t)) lowers.push_back(t);
    }
    if (lowers.empty()) return -1;
    size_t rank = size_t(std::find(same.begin(), same.end(), track) - same.begin());
    int pair = lowers[std::min(rank, lowers.size() - 1)];
    if (named) {
        // Named as halves of an eight-string: "8 string (high 7)", "(bottom 7)".
        auto half = [&](int t) {
            std::string nm = lower(score.tracks[size_t(t)].name);
            bool side = nm.find("high") != std::string::npos || nm.find("low") != std::string::npos || nm.find("top") != std::string::npos ||
                        nm.find("bottom") != std::string::npos;
            return side && nm.find('8') != std::string::npos;
        };
        *named = half(track) && half(pair);
    }
    return pair;
}

Rounds LoopRounds(bool loop, double a, double b, double ahead, double gap) {
    Rounds r;
    r.loop = loop;
    r.a = a;
    r.b = b;
    if (r.loop) {
        // A round and its rest; the view's time is never further back
        // than the loop's end.
        const double len = b - a, every = len + std::max(0.0, gap);
        for (int i = 1; i < kMaxRounds && i * every < ahead + len; i++) r.offsets.push_back(i * every);
    }
    return r;
}

// NoteName is a pitch's name, sharp or flat as asked: C, F#, Bb.
std::string NoteName(int pitch, bool flat) {
    static const char* sharps[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static const char* flats[] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
    return (flat ? flats : sharps)[((pitch % 12) + 12) % 12];
}

bool FlatTuning(const std::vector<int>& tuning) {
    if (tuning.empty()) return true;
    int low = ((*std::min_element(tuning.begin(), tuning.end()) % 12) + 12) % 12;
    return !(low == 1 || low == 6 || low == 8);
}

namespace {

// nameNotes gives each gem its note's name, wrapped as its fret is
// (x, <12>, (5)), sharp or flat as its bar's key signature has it. With
// no key signature they're spelt as the tuning is (FlatTuning): flats
// for Eb standard and the like, sharps for a C#, F# or G# drop tuning,
// and sharps when every string is a natural (E standard, drop D).
void nameNotes(const Score& score, Highway& h) {
    bool accidental = false;
    for (int p : h.tuning) {
        int pc = ((p % 12) + 12) % 12;
        accidental |= pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    }
    const bool tuningFlat = accidental && FlatTuning(h.tuning);
    for (auto& g : h.gems) {
        if (g.text == "x" || g.string < 1 || g.string > int(h.tuning.size())) {
            g.note = g.text;
            continue;
        }
        int key = g.bar >= 0 && g.bar < score.Bars() ? score.masterBars[size_t(g.bar)].keySignature : 0;
        bool flat = key < 0 || (key == 0 && tuningFlat);
        std::string n = NoteName(h.tuning[size_t(g.string - 1)] + g.fret, flat);
        char open = g.text.empty() ? 0 : g.text.front();
        g.note = open == '<' ? "<" + n + ">" : open == '(' ? "(" + n + ")" : n;
    }
}

}  // namespace

Highway BuildHighway(const Score& score, const Sequence& seq, int track, int pair) {
    Highway h = collect(score, seq, track);
    if (h.strings > 0 && lowerByAString(score, track, pair)) {
        // One instrument again: the low track's lowest string goes under
        // the rest, and a note written in both halves is drawn once.
        Highway lo = collect(score, seq, pair);
        h.pair = pair;
        h.strings++;
        h.tuning.insert(h.tuning.begin(), lo.tuning.front());
        for (auto& g : h.gems) g.string++;
        size_t mine = h.gems.size();
        for (const auto& g : lo.gems) {
            bool twice = false;
            for (size_t i = 0; i < mine && !twice; i++)
                twice = h.gems[i].string == g.string && h.gems[i].fret == g.fret && std::fabs(h.gems[i].sec - g.sec) < 0.002;
            if (!twice) h.gems.push_back(g);
        }
        for (const auto& c : lo.chords) h.chords.push_back(c);
    }
    std::stable_sort(h.gems.begin(), h.gems.end(), [](const Gem& a, const Gem& b) { return a.sec < b.sec; });
    markReached(h);
    markRepeats(h);
    findPositions(h);
    nameNotes(score, h);
    for (const auto& g : h.gems) h.longest = std::max(h.longest, g.endSec - g.sec);
    std::stable_sort(h.lines.begin(), h.lines.end(), [](const HighwayLine& a, const HighwayLine& b) { return a.sec < b.sec; });
    std::stable_sort(h.chords.begin(), h.chords.end(), [](const HighwayChord& a, const HighwayChord& b) { return a.sec < b.sec; });
    return h;
}

}  // namespace fw
