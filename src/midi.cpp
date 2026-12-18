#include "midi.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <set>

#include "fingering.h"
#include "gp.h"
#include "rocksmith.h"

namespace fw {

namespace {

constexpr int kQ = kTicksPerQuarter;

// ---- The file: its events, as it holds them -------------------------------

struct RawNote {
    int track = 0, channel = 0, key = 0, velocity = 0;
    int64_t on = 0, off = 0;  // MIDI ticks
};

// What a channel is set to before it plays: -1 where the file doesn't say.
struct ChannelSetup {
    int program = -1, volume = -1, pan = -1;
};

struct RawTrack {
    std::string name, instrument;
    ChannelSetup setup[16];
};

struct MidiData {
    int format = 1;
    double ppq = 480;  // ticks per quarter note
    struct Tempo {
        int64_t tick;
        double bpm;
    };
    struct Sig {
        int64_t tick;
        int num, den;
    };
    struct KeySig {
        int64_t tick;
        int sharps;
        bool minor;
    };
    struct Mark {
        int64_t tick;
        std::string text;
    };
    std::vector<Tempo> tempos;
    std::vector<Sig> sigs;
    std::vector<KeySig> keys;
    std::vector<Mark> marks;
    std::vector<RawTrack> tracks;
    std::vector<RawNote> notes;
    std::string copyright;
};

uint32_t bigEndian(const uint8_t* p, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v = v << 8 | p[i];
    return v;
}

std::string textOf(const uint8_t* p, size_t n) {
    std::string s = ToUtf8(std::string(reinterpret_cast<const char*>(p), n));
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && space(s.back())) s.pop_back();
    size_t a = 0;
    while (a < s.size() && space(s[a])) a++;
    return s.substr(a);
}

// parseTrack reads an MTrk chunk's events, its time starting at offset,
// and returns the tick of its last. It stops quietly where the data does.
int64_t parseTrack(const uint8_t* d, size_t n, int64_t offset, bool smpte, MidiData& m) {
    const int index = int(m.tracks.size());
    m.tracks.emplace_back();
    size_t i = 0;
    int64_t tick = offset;
    int status = 0;
    std::vector<int> open(16 * 128, -1);  // the note sounding on each channel and key
    auto quantity = [&](uint32_t& v) {  // a variable-length number
        v = 0;
        for (int k = 0; k < 4; k++) {
            if (i >= n) return false;
            const uint8_t b = d[i++];
            v = v << 7 | (b & 0x7F);
            if (!(b & 0x80)) break;
        }
        return true;
    };
    auto close = [&](int ch, int key) {
        int& o = open[size_t(ch * 128 + key)];
        if (o >= 0) m.notes[size_t(o)].off = tick;
        o = -1;
    };
    for (;;) {
        uint32_t delta;
        if (!quantity(delta) || i >= n) break;
        tick += delta;
        if (d[i] & 0x80) status = d[i++];
        else if (status < 0x80) {  // data with no message to belong to
            i++;
            continue;
        }
        if (status == 0xFF) {  // a meta event
            uint32_t len;
            if (i >= n) break;
            const int type = d[i++];
            if (!quantity(len)) break;
            const size_t take = std::min<size_t>(len, n - i);
            const uint8_t* p = d + i;
            i += take;
            status = 0;
            RawTrack& tr = m.tracks[size_t(index)];
            if (type == 0x2F) break;  // end of track
            if (type == 0x51 && take >= 3 && !smpte) {
                const uint32_t us = bigEndian(p, 3);
                if (us > 0) m.tempos.push_back({tick, std::clamp(6e7 / us, 1.0, 2000.0)});
            } else if (type == 0x58 && take >= 2) {
                if (p[0] >= 1 && p[0] <= 64 && p[1] <= 5) m.sigs.push_back({tick, p[0], 1 << p[1]});
            } else if (type == 0x59 && take >= 2) {
                m.keys.push_back({tick, std::clamp(int(int8_t(p[0])), -7, 7), p[1] == 1});
            } else if (type == 0x03) {
                if (tr.name.empty()) tr.name = textOf(p, take);
            } else if (type == 0x04) {
                if (tr.instrument.empty()) tr.instrument = textOf(p, take);
            } else if (type == 0x06 || type == 0x07) {
                std::string t = textOf(p, take);
                if (!t.empty()) m.marks.push_back({tick, t});
            } else if (type == 0x02) {
                if (m.copyright.empty()) m.copyright = textOf(p, take);
            }
        } else if (status == 0xF0 || status == 0xF7) {  // system exclusive, or an escape
            uint32_t len;
            if (!quantity(len)) break;
            i += std::min<size_t>(len, n - i);
            status = 0;
        } else if (status >= 0xF0) {  // other system messages have no place in a file: stepped over
            i = std::min(n, i + (status == 0xF2 ? 2 : status == 0xF1 || status == 0xF3 ? 1 : 0));
            status = 0;
        } else {
            const int kind = status & 0xF0, ch = status & 15;
            const size_t need = kind == 0xC0 || kind == 0xD0 ? 1 : 2;
            if (i + need > n) break;
            const int a = d[i] & 0x7F, b = need == 2 ? d[i + 1] & 0x7F : 0;
            i += need;
            ChannelSetup& cs = m.tracks[size_t(index)].setup[ch];
            if (kind == 0x90 && b > 0) {
                close(ch, a);  // struck again while sounding: the earlier one ends here
                open[size_t(ch * 128 + a)] = int(m.notes.size());
                m.notes.push_back({index, ch, a, b, tick, tick});
            } else if (kind == 0x80 || kind == 0x90) {
                close(ch, a);
            } else if (kind == 0xC0) {
                if (cs.program < 0) cs.program = a;
            } else if (kind == 0xB0) {
                if (a == 7 && cs.volume < 0) cs.volume = b;
                if (a == 10 && cs.pan < 0) cs.pan = b;
            }
        }
    }
    // Notes never released last to the end of the track.
    for (int o : open)
        if (o >= 0) m.notes[size_t(o)].off = tick;
    return tick;
}

MidiData parse(const std::vector<uint8_t>& data) {
    const uint8_t* d = data.data();
    const size_t n = data.size();
    size_t p = 0;
    // A RIFF wrapper (.rmi) holds the same file inside.
    if (n >= 12 && std::memcmp(d, "RIFF", 4) == 0 && std::memcmp(d + 8, "RMID", 4) == 0) {
        auto it = std::search(data.begin(), data.end(), "MThd", "MThd" + 4);
        p = size_t(it - data.begin());
    }
    if (n < p + 14 || std::memcmp(d + p, "MThd", 4) != 0) throw FormatError("not a MIDI file");
    const uint32_t headerLen = bigEndian(d + p + 4, 4);
    if (headerLen < 6) throw FormatError("MIDI file: bad header");
    MidiData m;
    m.format = int(bigEndian(d + p + 8, 2));
    const int division = int(bigEndian(d + p + 12, 2));
    bool smpte = false;
    if (division & 0x8000) {
        // Time code: ticks are fractions of a film frame, so of a second,
        // whatever the tempo. Read as if at 120.
        const int frames = 256 - (division >> 8);
        smpte = true;
        m.ppq = (frames == 29 ? 29.97 : frames) * (division & 0xFF) / 2;
    } else {
        m.ppq = division;
    }
    if (!(m.ppq > 0)) throw FormatError("MIDI file: no time division");
    p += 8 + std::min<size_t>(headerLen, n - p - 8);
    int64_t end = 0;
    while (p + 8 <= n) {
        const size_t len = std::min<size_t>(bigEndian(d + p + 4, 4), n - p - 8);
        // Format 2's tracks are patterns of their own: played one after another.
        if (std::memcmp(d + p, "MTrk", 4) == 0) end = parseTrack(d + p + 8, len, m.format == 2 ? end : 0, smpte, m);
        p += 8 + len;
    }
    if (m.tracks.empty()) throw FormatError("MIDI file: no tracks");
    auto byTick = [](const auto& a, const auto& b) { return a.tick < b.tick; };
    std::stable_sort(m.tempos.begin(), m.tempos.end(), byTick);
    std::stable_sort(m.sigs.begin(), m.sigs.end(), byTick);
    std::stable_sort(m.keys.begin(), m.keys.end(), byTick);
    std::stable_sort(m.marks.begin(), m.marks.end(), byTick);
    return m;
}

// Timeline is the file's own clock: seconds at a MIDI tick.
class Timeline {
public:
    explicit Timeline(const MidiData& m) {
        segs_.push_back({0, 0, 0.5 / m.ppq});
        for (const auto& t : m.tempos) {
            const double sec = SecAt(double(t.tick));
            if (t.tick == segs_.back().tick) segs_.pop_back();
            segs_.push_back({t.tick, sec, 60.0 / (t.bpm * m.ppq)});
        }
    }
    double SecAt(double tick) const {
        auto it = std::upper_bound(segs_.begin(), segs_.end(), tick, [](double t, const Seg& s) { return t < double(s.tick); });
        const Seg& s = it == segs_.begin() ? *it : *(it - 1);
        return s.sec + (tick - double(s.tick)) * s.secPerTick;
    }

private:
    struct Seg {
        int64_t tick;
        double sec, secPerTick;
    };
    std::vector<Seg> segs_;
};

// groupsOf numbers the score's tracks: one per MIDI track and channel with
// notes, in the file's order. Only format 1 keeps its tracks apart: format
// 0 has one, and format 2's are patterns, not parts.
std::map<std::pair<int, int>, int> groupsOf(const MidiData& m) {
    std::map<std::pair<int, int>, int> g;
    for (const auto& n : m.notes) g[{m.format == 1 ? n.track : 0, n.channel}] = 0;
    int k = 0;
    for (auto& [key, index] : g) index = k++;
    return g;
}

// ---- The grid ---------------------------------------------------------------

// A place in the score: the quarter-note beat (counted from its bar's
// start) it falls in, and how far through it.
struct BeatRef {
    int start = 0;
    double frac = 0;
};

BeatRef beatAt(const std::vector<int>& barStart, double u) {
    const int bars = int(barStart.size()) - 1;
    int b = int(std::upper_bound(barStart.begin(), barStart.end(), u, [](double x, int s) { return x < s; }) - barStart.begin()) - 1;
    b = std::clamp(b, 0, bars - 1);
    const int k = std::max(0, int(std::floor((u - barStart[size_t(b)]) / kQ)));
    const int start = barStart[size_t(b)] + k * kQ;
    return {start, (u - start) / kQ};
}

int barAt(const std::vector<int>& barStart, int tick) {
    const int b = int(std::upper_bound(barStart.begin(), barStart.end(), tick) - barStart.begin()) - 1;
    return std::clamp(b, 0, int(barStart.size()) - 2);
}

// How a part's beats are divided (steps per beat, by the beat's first
// tick), and whether it was played rather than written.
struct Grids {
    std::map<int, int> beats;
    bool played = false;
};

// A note of a part, in the score's time: where the file starts and stops
// it (ticks, not yet on any grid) and the step its start is put on.
struct GNote {
    int key = 0, velocity = 0;
    double on = 0, off = 0;
    double sec = 0;
    double at = 0;  // where it's taken to start: with the notes struck with it
    int tick = 0;
};

// strikeTogether finds the notes meant as one chord: each within 25 ms of
// the one before (a hand never lands quite at once, and strums are
// written out as a run of onsets), 60 ms in all. They share a start, the
// mean of their own.
void strikeTogether(std::vector<GNote>& notes) {
    std::stable_sort(notes.begin(), notes.end(), [](const GNote& a, const GNote& b) { return a.on < b.on; });
    for (size_t i = 0; i < notes.size();) {
        size_t j = i + 1;
        double sum = notes[i].on;
        while (j < notes.size() && notes[j].sec - notes[j - 1].sec <= 0.025 && notes[j].sec - notes[i].sec <= 0.060) sum += notes[j++].on;
        for (size_t k = i; k < j; k++) notes[k].at = sum / double(j - i);
        i = j;
    }
}

// An onset this far through a beat is all but on the next.
constexpr double kNextBeat = 0.93;

}  // namespace

int MidiGrid(const std::vector<double>& onsets, bool played, double furthest, int finest) {
    // An onset from just before the beat (below 0) is put on the beat.
    auto worstOn = [&](int g) {
        double worst = 0;
        for (double f : onsets) worst = std::max(worst, std::fabs(f * g - std::max(0.0, std::round(f * g))) / g);
        return worst;
    };
    // A part written on a grid: the one that holds every onset closely.
    // (Not for a played part: some fine grid is close to any one onset.)
    if (!played) {
        const int tight = RsGrid(onsets);
        if (worstOn(tight) <= std::min(0.07, 0.2 / tight) + 1e-9) return tight;
    }
    // A played or transcribed part, or a beat no grid holds: the coarsest
    // grid that still gives each onset a step of its own, none moved by
    // more than furthest, reads best. Whole and half beats only for onsets
    // near them; triplets only where they fit clearly better than
    // sixteenths.
    std::vector<double> sorted = onsets;
    std::sort(sorted.begin(), sorted.end());
    static const int levels[4][2] = {{1, 2}, {4, 3}, {8, 6}, {16, 12}};
    int closest = 4;  // of the grids allowed, should none keep the onsets apart
    for (const auto& level : levels) {
        int best = 0;
        double bestCost = 1e9;
        for (int g : level) {
            if (g > std::max(4, finest)) continue;
            if (worstOn(g) < worstOn(closest) - 1e-9) closest = g;
            bool apart = true;
            long before = LONG_MIN;
            for (double f : sorted) {
                const long step = std::max(0L, std::lround(f * g));
                // The next beat's first step is for onsets all but on it:
                // others would land on what that beat starts with.
                apart &= step > before && (step < g || f >= kNextBeat);
                before = step;
            }
            const double worst = worstOn(g);
            if (!apart || (g <= 2 && worst > 0.15) || worst > furthest) continue;
            const double cost = worst * (g % 3 == 0 ? 1.4 : 1.0);
            if (cost < bestCost) bestCost = cost, best = g;
        }
        if (best) return best;
    }
    return closest;
}

namespace {

// What a played beat's grid may do: move an onset by up to furthest (a
// fraction of the beat), and divide the beat in up to finest.
struct GridLimit {
    double furthest = 1;
    int finest = 16;
};

// quantise puts each note's start on its beat's grid; limit gives a
// beat's limits, by its first tick.
Grids quantise(std::vector<GNote>& notes, const std::vector<int>& barStart, const std::function<GridLimit(int)>& limit) {
    strikeTogether(notes);
    // Written music sits on a 48th of a beat (what sixteenths and triplets
    // share) all but exactly, give or take the rounding of the file's own
    // ticks; a performance, even one recorded to a click, almost never does.
    Grids grid;
    int onsets = 0, onGrid = 0;
    for (size_t i = 0; i < notes.size(); i++) {
        if (i > 0 && notes[i].at == notes[i - 1].at) continue;
        const double step = kQ / 48.0, from = std::fmod(notes[i].at, step);
        onsets++;
        onGrid += std::min(from, step - from) <= 2.5;
    }
    grid.played = onGrid < onsets * 0.85;
    // Each note's beat. A played note all but on the next beat belongs to
    // that one, so the beat's other onsets are kept apart from it.
    std::vector<BeatRef> refs;
    std::map<int, std::vector<double>> inBeat;
    for (const auto& n : notes) {
        BeatRef r = beatAt(barStart, n.at);
        if (grid.played && r.frac >= std::max(kNextBeat, 1 - limit(r.start).furthest)) r.start += kQ, r.frac -= 1;
        refs.push_back(r);
        auto& fracs = inBeat[r.start];
        if (fracs.empty() || fracs.back() != r.frac) fracs.push_back(r.frac);
    }
    for (const auto& [beat, fracs] : inBeat) {
        const GridLimit l = limit(beat);
        grid.beats[beat] = MidiGrid(fracs, grid.played, l.furthest, grid.played ? l.finest : 16);
    }
    for (size_t i = 0; i < notes.size(); i++) {
        const int g = grid.beats[refs[i].start];
        notes[i].tick = refs[i].start + int(std::max(0L, std::lround(refs[i].frac * g))) * (kQ / g);
    }
    return grid;
}

// snapEnd puts the place a note stops on a grid: sixteenths, or triplets
// in a beat that's divided in three; at least a step after its start. A
// played note's end is no more exact than its length calls for: eighths
// for a note over a beat long, beats for one over two.
int snapEnd(double off, int tick, const Grids& grid, const std::vector<int>& barStart) {
    auto gridOf = [&](int beat) {
        auto it = grid.beats.find(beat);
        return it == grid.beats.end() ? 0 : it->second;
    };
    const BeatRef r = beatAt(barStart, off);
    const int own = gridOf(r.start);
    const double length = off - tick;
    int g = own == 3 ? 3 : own == 6 || own == 12 ? 6 : 4;
    if (grid.played && length >= 2 * kQ) g = 1;
    else if (grid.played && length >= kQ) g = g == 4 ? 2 : 3;
    int end = r.start + int(std::lround(r.frac * g)) * (kQ / g);
    if (end <= tick) {
        const int at = gridOf(beatAt(barStart, tick).start);
        end = tick + (at >= 3 ? kQ / at : kQ / 4);
    }
    return std::min(end, barStart.back());
}

// ---- Chords, hands and voices ----------------------------------------------

// A note on the grid.
struct PNote {
    int key = 0, velocity = 0;
    double off = 0;  // where it stops, as the file has it
    int end = 0;     // and on the grid
    int string = 0, fret = 0;
    bool letRing = false;
};

// Notes starting together, lowest first.
struct PChord {
    int tick = 0;
    std::vector<PNote> notes;
};

std::vector<PChord> chordsOf(std::vector<GNote> notes, const Grids& grid, const std::vector<int>& barStart) {
    std::stable_sort(notes.begin(), notes.end(), [](const GNote& a, const GNote& b) { return a.tick < b.tick || (a.tick == b.tick && a.key < b.key); });
    std::vector<PChord> out;
    for (const auto& n : notes) {
        if (n.tick >= barStart.back()) continue;
        if (out.empty() || out.back().tick != n.tick) {
            out.emplace_back();
            out.back().tick = n.tick;
        }
        auto& into = out.back().notes;
        // The same key twice on a step: one note, the longer.
        if (!into.empty() && into.back().key == n.key) {
            if (n.off > into.back().off) into.back().off = n.off, into.back().end = snapEnd(n.off, n.tick, grid, barStart);
            continue;
        }
        PNote p;
        p.key = n.key;
        p.velocity = n.velocity;
        p.off = n.off;
        p.end = snapEnd(n.off, n.tick, grid, barStart);
        into.push_back(p);
    }
    return out;
}

constexpr int kMiddleC = 60;

// splitHands shares a keyboard's chords between the right hand's staff
// and the left's. Middle C divides them, but not blindly: a chord a hand
// can span stays whole, a wider one is split at a gap near middle C, and
// notes around middle C stay with the hand that was just playing there.
void splitHands(const std::vector<PChord>& chords, std::vector<PChord>& right, std::vector<PChord>& left) {
    double last[2] = {67, 53};  // where each hand last played
    int lastTick[2] = {INT_MIN / 2, INT_MIN / 2};
    auto mean = [](const PChord& c, size_t from, size_t to) {
        double sum = 0;
        for (size_t k = from; k < to; k++) sum += c.notes[k].key;
        return sum / double(to - from);
    };
    auto place = [&](const PChord& c, size_t from, size_t to, int hand) {
        auto& out = hand == 0 ? right : left;
        if (out.empty() || out.back().tick != c.tick) {
            out.emplace_back();
            out.back().tick = c.tick;
        }
        out.back().notes.insert(out.back().notes.end(), c.notes.begin() + long(from), c.notes.begin() + long(to));
        last[hand] = mean(c, from, to);
        lastTick[hand] = c.tick;
    };
    // hand picks one for notes that stay together: the side of middle C
    // they're on, unless they're within a third of it and the other hand
    // was just playing right next to them (a line crossing over).
    auto hand = [&](const PChord& c, size_t from, size_t to) {
        const double m = mean(c, from, to);
        const int own = m >= kMiddleC ? 0 : 1, other = 1 - own;
        if (std::fabs(m - kMiddleC) > 4) return own;
        double d[2];
        for (int h = 0; h < 2; h++) d[h] = c.tick - lastTick[h] <= 2 * kQ ? std::fabs(m - last[h]) : 99;
        return d[other] <= 4 && d[own] > d[other] + 3 ? other : own;
    };
    for (const auto& c : chords) {
        const size_t n = c.notes.size();
        const int lo = c.notes.front().key, hi = c.notes.back().key;
        size_t cut = 0;  // where the chord is split, if it is
        if (lo < kMiddleC && hi >= kMiddleC) {
            size_t mid = 1;
            while (c.notes[mid].key < kMiddleC) mid++;
            const bool oneHand = hi - lo <= 12 && c.notes[mid].key - c.notes[mid - 1].key < 5;
            if (!oneHand) {
                // At the gap (a minor third or more) nearest middle C, or
                // failing one, across middle C itself.
                cut = mid;
                double best = 1e9;
                for (size_t k = 1; k < n; k++) {
                    const int below = c.notes[k - 1].key, above = c.notes[k].key;
                    const double dist = std::fabs((below + above) / 2.0 - kMiddleC);
                    if (above - below >= 3 && dist < best) best = dist, cut = k;
                }
            }
        }
        if (cut == 0) {
            place(c, 0, n, hand(c, 0, n));
        } else {
            place(c, 0, cut, mean(c, 0, cut) >= kMiddleC + 5 ? 0 : 1);
            place(c, cut, n, mean(c, cut, n) < kMiddleC - 5 ? 1 : 0);
        }
    }
    // Two parts of a chord sent to the same hand went in out of order.
    for (auto* hand : {&right, &left})
        for (auto& c : *hand) std::stable_sort(c.notes.begin(), c.notes.end(), [](const PNote& a, const PNote& b) { return a.key < b.key; });
}

// A chord in a voice: it lasts to end unless the voice's next chord comes first.
struct VChord {
    int tick = 0, end = 0;
    double off = 0;  // where its last note stops, as the file has it
    std::vector<PNote> notes;
};

double meanKey(const std::vector<PNote>& notes) {
    double sum = 0;
    for (const auto& n : notes) sum += n.key;
    return notes.empty() ? 0 : sum / double(notes.size());
}

// rings says whether a note is still held well after the staff's next
// onset: by a sixteenth or more, and half as long again as the gap to it.
// A played note has to hold on twice as long to count: hands overlap
// notes, and a transcription's note ends are vague.
bool rings(const PNote& n, int tick, int next, bool played) {
    const int over = next == INT_MAX ? 0 : n.end - next;
    return played ? over >= kQ / 2 && over >= next - tick : over >= kQ / 4 && over * 2 >= next - tick;
}

// voicesOf shares a staff's chords among voices. A chord's notes that are
// let go by the next onset go in one voice; those held on under (or over)
// what follows go in another, so both can be written at their length. With
// every voice taken, the one that would be free soonest is cut short.
// Voices come out highest first.
std::vector<std::vector<VChord>> voicesOf(const std::vector<PChord>& chords, int maxVoices, bool played) {
    std::vector<std::vector<VChord>> voices(1);
    std::vector<int> busy(1, 0);  // the tick each voice is taken until
    for (size_t j = 0; j < chords.size(); j++) {
        const PChord& c = chords[j];
        const int next = j + 1 < chords.size() ? chords[j + 1].tick : INT_MAX;
        VChord parts[2];  // let go, held
        for (const auto& n : c.notes) {
            VChord& part = parts[maxVoices > 1 && rings(n, c.tick, next, played) ? 1 : 0];
            part.tick = c.tick;
            part.end = std::max(part.end, n.end);
            part.off = std::max(part.off, n.off);
            part.notes.push_back(n);
        }
        // The higher part chooses first.
        int order[2] = {0, 1};
        if (!parts[0].notes.empty() && !parts[1].notes.empty() && meanKey(parts[1].notes) > meanKey(parts[0].notes)) std::swap(order[0], order[1]);
        for (int k : order) {
            VChord& part = parts[k];
            if (part.notes.empty()) continue;
            // A free voice: the one that was just playing nearest in pitch,
            // so a line stays in its voice; else the first.
            int pick = -1;
            double nearest = 1e9;
            for (size_t v = 0; v < voices.size(); v++) {
                if (busy[v] > c.tick) continue;
                double d = 12 + double(v);
                if (!voices[v].empty() && c.tick - busy[v] <= 2 * kQ) d = std::fabs(meanKey(part.notes) - meanKey(voices[v].back().notes));
                if (d < nearest) nearest = d, pick = int(v);
            }
            if (pick < 0 && int(voices.size()) < maxVoices) {
                pick = int(voices.size());
                voices.emplace_back();
                busy.push_back(0);
            }
            if (pick < 0) {
                pick = int(std::min_element(busy.begin(), busy.end()) - busy.begin());
                VChord& cutShort = voices[size_t(pick)].back();
                cutShort.end = c.tick;
                cutShort.off = std::min(cutShort.off, double(c.tick));
            }
            busy[size_t(pick)] = k == 1 ? part.end : std::min(part.end, next);
            voices[size_t(pick)].push_back(std::move(part));
        }
    }
    std::vector<std::pair<double, size_t>> height;
    for (size_t v = 0; v < voices.size(); v++) {
        double sum = 0;
        size_t count = 0;
        for (const auto& c : voices[v]) sum += meanKey(c.notes) * double(c.notes.size()), count += c.notes.size();
        height.push_back({count ? -sum / double(count) : 0, v});
    }
    std::stable_sort(height.begin(), height.end());
    std::vector<std::vector<VChord>> sorted;
    for (const auto& [h, v] : height) sorted.push_back(std::move(voices[v]));
    return sorted;
}

enum class Kind { Guitar, Bass, Keys, Drums, Other };

// The most voices a staff is given. The model takes four, but beyond two
// the stems and rests of a transcribed performance crowd each other out.
constexpr int kVoices = 2;

// layVoice writes a voice's chords into a staff's bars as beats: rests
// between them (in bars the voice plays in), note values tied together
// for a length that isn't one, and ties over bar lines.
void layVoice(Staff& st, size_t v, const std::vector<VChord>& chords, const std::vector<int>& barStart, Kind kind, bool played) {
    const int songEnd = barStart.back();
    auto put = [&](int from, int to, const VChord* c, bool staccato) {
        bool first = true;
        while (from < to && from < songEnd) {
            const int bar = barAt(barStart, from);
            const int end = std::min(to, barStart[size_t(bar) + 1]);
            auto& voices = st.bars[size_t(bar)].voices;
            if (voices.size() <= v) voices.resize(v + 1);
            for (const auto& val : RsValues(from - barStart[size_t(bar)], end - from)) {
                Beat beat;
                beat.duration = val.duration;
                beat.dots = val.dots;
                if (val.triplet) beat.tupletNumerator = 3, beat.tupletDenominator = 2;
                if (c)
                    for (const auto& p : c->notes) {
                        Note n;
                        n.string = kind == Kind::Drums ? -1 : p.string;
                        n.fret = p.fret;
                        n.dynamic = DynamicOfVelocity(p.velocity);
                        n.letRing = p.letRing;
                        if (first) n.staccato = staccato;
                        else n.tieDestination = true;
                        beat.notes.push_back(n);
                    }
                voices[v].beats.push_back(beat);
                first = false;
            }
            from = end;
        }
    };
    int open = -1, at = 0;  // the bar being written, and how far
    for (size_t i = 0; i < chords.size(); i++) {
        const VChord& c = chords[i];
        if (c.tick >= songEnd) break;
        const int next = i + 1 < chords.size() ? chords[i + 1].tick : INT_MAX;
        const int bar = barAt(barStart, c.tick);
        int stop = c.end;
        bool staccato = false;
        if (kind == Kind::Drums) {
            // A hit has no length: it's written to the next, or to the end
            // of its beat, as one note value (drums aren't tied), then rests.
            const int inBar = c.tick - barStart[size_t(bar)];
            const int beatEnd = std::min(barStart[size_t(bar)] + (inBar / kQ + 1) * kQ, barStart[size_t(bar) + 1]);
            stop = c.tick + RsValues(inBar, std::min(next, beatEnd) - c.tick).front().Ticks();
        } else if (next != INT_MAX) {
            const int gap = next - c.tick;
            const double sounds = c.off - c.tick;
            if (stop >= next) stop = next;
            else if (next - c.off <= std::max(180.0, 0.15 * gap)) stop = next;  // let go just before the next
            else if ((gap <= kQ / 2 && sounds <= 0.6 * gap) || (gap <= kQ && sounds <= 0.35 * gap)) stop = next, staccato = gap >= kQ / 2;  // played short
        }
        if (kind != Kind::Drums && stop < next) {
            // A short note with nothing straight after it is written as
            // long as the place it starts on: a beat on the beat, a half
            // beat off it, and so on down.
            const int inBar = c.tick - barStart[size_t(bar)];
            int slot = 60;
            for (int unit : {960, 480, 320, 240, 160, 120, 80})
                if (inBar % unit == 0) {
                    slot = unit;
                    break;
                }
            const int fill = std::min({c.tick + slot, next, barStart[size_t(bar) + 1]});
            // (Written music keeps a note of exactly half the place and
            // its rest: an eighth and an eighth rest are what was meant.)
            const int twice = (stop - c.tick) * 2;
            if (twice < fill - c.tick || (played && twice == fill - c.tick)) {
                staccato = fill - c.tick >= kQ / 2 && c.off - c.tick < 0.5 * (fill - c.tick);
                stop = fill;
            }
            // No rests shorter than a sixteenth; an eighth, in a played part.
            if (next - stop < (played ? kQ / 2 : kQ / 4)) stop = next;
        }
        stop = std::min(stop, songEnd);
        if (bar != open) {
            if (open >= 0) put(at, barStart[size_t(open) + 1], nullptr, false);
            at = barStart[size_t(bar)];
        }
        put(at, c.tick, nullptr, false);
        put(c.tick, stop, &c, staccato);
        at = stop;
        open = barAt(barStart, stop - 1);
    }
    if (open >= 0) put(at, barStart[size_t(open) + 1], nullptr, false);
}

bool hasNotes(const Voice& v) {
    for (const auto& b : v.beats)
        if (!b.IsRest()) return true;
    return false;
}

bool tiedInto(const Bar& bar, size_t v) {
    if (v >= bar.voices.size() || bar.voices[v].beats.empty()) return false;
    for (const auto& n : bar.voices[v].beats[0].notes)
        if (n.tieDestination) return true;
    return false;
}

// tidyVoices moves a bar's only playing voice up to the first, where the
// first is silent, so the bar reads as plain single-voice music. A tie
// across either bar line keeps it where it is: ties run within a voice.
void tidyVoices(Staff& st) {
    for (size_t b = 0; b < st.bars.size(); b++) {
        auto& voices = st.bars[b].voices;
        if (voices.size() < 2 || hasNotes(voices[0])) continue;
        size_t only = 0, count = 0;
        for (size_t v = 1; v < voices.size(); v++)
            if (hasNotes(voices[v])) only = v, count++;
        if (count != 1 || tiedInto(st.bars[b], only) || (b + 1 < st.bars.size() && tiedInto(st.bars[b + 1], only))) continue;
        std::swap(voices[0], voices[only]);
        while (voices.size() > 1 && voices.back().beats.empty()) voices.pop_back();
    }
}

// pretendTuning is a tuning for a staff that has none, so its notes can
// have strings and frets: a guitar's where that reaches every note, else
// one from the lowest note up, spread wider if the notes range further.
std::vector<int> pretendTuning(int lowest, int highest) {
    if (lowest >= 40 && highest <= 88) return {64, 59, 55, 50, 45, 40};
    const int span = highest - lowest;
    if (span <= 48) return {lowest + 24, lowest + 19, lowest + 15, lowest + 10, lowest + 5, lowest};
    const int step = (span - 24 + 4) / 5;
    std::vector<int> t;
    for (int k = 5; k >= 0; k--) t.push_back(lowest + k * step);
    return t;
}

// staffOf makes a staff of chords: voices, bars, and strings and frets.
Staff staffOf(std::vector<PChord> chords, Kind kind, Clef clef, const std::vector<int>& barStart, bool played) {
    Staff st;
    st.bars.resize(barStart.size() - 1);
    for (auto& b : st.bars) b.clef = clef;
    int lowest = 127, highest = 0;
    for (const auto& c : chords)
        for (const auto& n : c.notes) lowest = std::min(lowest, n.key), highest = std::max(highest, n.key);
    if (chords.empty()) lowest = highest = 60;
    const bool fretted = kind == Kind::Guitar || kind == Kind::Bass;
    if (kind == Kind::Drums) {
        st.percussion = true;
        st.showTab = false;
        for (auto& c : chords)
            for (auto& n : c.notes) n.fret = n.key;  // a drum note's fret is its MIDI note
    } else if (fretted) {
        st.tuning = FrettedTuning(kind == Kind::Bass, lowest);
        st.transpose = -12;  // written an octave above how it sounds
        std::vector<FretChord> fc;
        for (size_t j = 0; j < chords.size(); j++) {
            const int next = j + 1 < chords.size() ? chords[j + 1].tick : INT_MAX;
            fc.emplace_back();
            fc.back().tick = chords[j].tick;
            for (auto& n : chords[j].notes) {
                // Tab has one voice: a note held over the next is let ring.
                n.letRing = rings(n, chords[j].tick, next, played);
                fc.back().pitches.push_back(n.key);
                fc.back().ends.push_back(n.end);
            }
        }
        const auto places = FingerFretted(st.tuning, fc);
        for (size_t j = 0; j < chords.size(); j++) {
            auto& notes = chords[j].notes;
            for (size_t k = 0; k < notes.size(); k++) notes[k].string = places[j][k].string, notes[k].fret = places[j][k].fret;
            // More notes than a hand has strings for: the rest aren't written.
            notes.erase(std::remove_if(notes.begin(), notes.end(), [](const PNote& n) { return n.string == 0; }), notes.end());
        }
        chords.erase(std::remove_if(chords.begin(), chords.end(), [](const PChord& c) { return c.notes.empty(); }), chords.end());
    } else {
        st.tuning = pretendTuning(lowest, highest);
        st.showTab = false;
        for (auto& c : chords)
            for (auto& n : c.notes) n.fret = n.key;  // the pitch, until FingerPitched places it
    }
    const auto voices = voicesOf(chords, fretted || kind == Kind::Drums ? 1 : kVoices, played);
    for (size_t v = 0; v < voices.size(); v++) layVoice(st, v, voices[v], barStart, kind, played);
    tidyVoices(st);
    if (kind != Kind::Drums && !fretted) FingerPitched(st, [](const Note& n) { return n.fret; });
    return st;
}

// ---- Tempo ------------------------------------------------------------------

// writeTempos puts the tempo map on the bars. fileTempos are the file's
// own (score tick, bpm), the first at tick 0; onsets are every written
// onset's tick with the time the file sounds it (the mean, where several
// notes share a step).
//
// Where the two agree (a file on the grid) the map is the file's. Where an
// onset was moved to its step, the time between the steps around it is
// stretched or squeezed by hidden tempo changes, so the step sounds when
// the note did: the score reads in plain note values and still plays as
// the file does.
void writeTempos(Score& s, const std::vector<int>& barStart, const std::vector<std::pair<int, double>>& fileTempos,
                 const std::map<int, std::pair<double, int>>& onsets) {
    // The file's map over score ticks.
    struct Nominal {
        int tick;
        double sec, bpm;
    };
    std::vector<Nominal> nominal;
    for (const auto& [tick, bpm] : fileTempos) {
        if (nominal.empty()) {
            nominal.push_back({0, 0, bpm});
            continue;
        }
        const Nominal& l = nominal.back();
        const double sec = l.sec + (tick - l.tick) * 60.0 / (l.bpm * kQ);
        if (tick == l.tick) nominal.pop_back();
        nominal.push_back({tick, sec, bpm});
    }
    auto segment = [&](int tick) -> const Nominal& {
        auto it = std::upper_bound(nominal.begin(), nominal.end(), tick, [](int t, const Nominal& x) { return t < x.tick; });
        return it == nominal.begin() ? *it : *(it - 1);
    };
    auto nominalSec = [&](int tick) {
        const Nominal& x = segment(tick);
        return x.sec + (tick - x.tick) * 60.0 / (x.bpm * kQ);
    };

    // How far each onset's time is from the map's (a millisecond or less
    // counts as none), kept in order and from running wildly fast or slow.
    struct Knot {
        int tick;
        double off;  // seconds the step sounds after the file's map has it
    };
    std::vector<Knot> knots{{0, 0}};
    for (const auto& [tick, sum] : onsets) {
        if (tick <= 0 || tick >= barStart.back()) continue;
        const double plain = nominalSec(tick);
        double want = sum.first / sum.second;
        if (std::fabs(want - plain) <= 0.001) want = plain;
        // Between a quarter and four times the written tempo since the last.
        const double before = nominalSec(knots.back().tick), sounded = before + knots.back().off;
        want = std::clamp(want, sounded + (plain - before) / 4, sounded + (plain - before) * 4);
        knots.push_back({tick, want - plain});
    }
    // Only the knots where the bend changes matter.
    std::vector<Knot> bends;
    for (size_t i = 0; i < knots.size(); i++) {
        const double before = i > 0 ? knots[i - 1].off : knots[i].off, after = i + 1 < knots.size() ? knots[i + 1].off : knots[i].off;
        if (i == 0 || before != knots[i].off || after != knots[i].off) bends.push_back(knots[i]);
    }
    auto offAt = [&](int tick) {
        auto it = std::upper_bound(bends.begin(), bends.end(), tick, [](int t, const Knot& k) { return t < k.tick; });
        if (it == bends.end()) return bends.back().off;
        if (it == bends.begin()) return it->off;
        const Knot& a = *(it - 1);
        return a.off + (it->off - a.off) * double(tick - a.tick) / double(it->tick - a.tick);
    };

    std::set<int> points;
    for (const auto& x : nominal)
        if (x.tick < barStart.back()) points.insert(x.tick);
    for (const auto& k : bends) points.insert(k.tick);
    double played = 0, shown = 0;
    for (auto it = points.begin(); it != points.end(); ++it) {
        const int tick = *it;
        auto nextIt = std::next(it);
        const Nominal& x = segment(tick);
        double bpm = x.bpm;
        if (nextIt != points.end()) {
            const double a = offAt(tick), b = offAt(*nextIt);
            if (a != b) bpm = 60.0 * (*nextIt - tick) / kQ / (nominalSec(*nextIt) + b - nominalSec(tick) - a);
        }
        // The file's own changes are written, unless they barely move the
        // tempo (a ritardando comes as dozens of small steps).
        const bool show = x.tick == tick && (tick == 0 || std::fabs(x.bpm - shown) > std::max(1.0, 0.05 * shown));
        if (!show && std::fabs(bpm - played) <= 1e-9 * played) continue;
        const int bar = barAt(barStart, tick);
        TempoChange tc;
        // Half a tick on, so the tick it's read back as isn't rounded down
        // (but a bar's start is exactly that).
        const int into = tick - barStart[size_t(bar)];
        tc.ratio = into == 0 ? 0 : (into + 0.5) / s.masterBars[size_t(bar)].Duration();
        tc.bpm = bpm;
        tc.hidden = !show;
        if (show) {
            shown = x.bpm;
            if (bpm != x.bpm) tc.shown = std::round(x.bpm * 10) / 10;
        }
        s.masterBars[size_t(bar)].tempos.push_back(tc);
        played = bpm;
    }
    // The tempo the song is said to start at is the file's, though its
    // first stretch may be played a shade off it.
    s.tempo = nominal[0].bpm;
}

// ---- Names ------------------------------------------------------------------

const char* const kGmNames[128] = {
    "Acoustic Grand Piano", "Bright Acoustic Piano", "Electric Grand Piano", "Honky-tonk Piano", "Electric Piano 1",
    "Electric Piano 2", "Harpsichord", "Clavinet", "Celesta", "Glockenspiel", "Music Box", "Vibraphone", "Marimba",
    "Xylophone", "Tubular Bells", "Dulcimer", "Drawbar Organ", "Percussive Organ", "Rock Organ", "Church Organ",
    "Reed Organ", "Accordion", "Harmonica", "Tango Accordion", "Nylon Guitar", "Steel Guitar", "Jazz Guitar",
    "Clean Guitar", "Muted Guitar", "Overdriven Guitar", "Distortion Guitar", "Guitar Harmonics", "Acoustic Bass",
    "Fingered Bass", "Picked Bass", "Fretless Bass", "Slap Bass 1", "Slap Bass 2", "Synth Bass 1", "Synth Bass 2",
    "Violin", "Viola", "Cello", "Contrabass", "Tremolo Strings", "Pizzicato Strings", "Harp", "Timpani",
    "String Ensemble 1", "String Ensemble 2", "Synth Strings 1", "Synth Strings 2", "Choir Aahs", "Voice Oohs",
    "Synth Voice", "Orchestra Hit", "Trumpet", "Trombone", "Tuba", "Muted Trumpet", "French Horn", "Brass Section",
    "Synth Brass 1", "Synth Brass 2", "Soprano Sax", "Alto Sax", "Tenor Sax", "Baritone Sax", "Oboe", "English Horn",
    "Bassoon", "Clarinet", "Piccolo", "Flute", "Recorder", "Pan Flute", "Blown Bottle", "Shakuhachi", "Whistle",
    "Ocarina", "Square Lead", "Sawtooth Lead", "Calliope Lead", "Chiff Lead", "Charang Lead", "Voice Lead",
    "Fifths Lead", "Bass and Lead", "New Age Pad", "Warm Pad", "Polysynth Pad", "Choir Pad", "Bowed Pad",
    "Metallic Pad", "Halo Pad", "Sweep Pad", "Rain", "Soundtrack", "Crystal", "Atmosphere", "Brightness", "Goblins",
    "Echoes", "Sci-fi", "Sitar", "Banjo", "Shamisen", "Koto", "Kalimba", "Bagpipe", "Fiddle", "Shanai", "Tinkle Bell",
    "Agogo", "Steel Drums", "Woodblock", "Taiko Drum", "Melodic Tom", "Synth Drum", "Reverse Cymbal",
    "Guitar Fret Noise", "Breath Noise", "Seashore", "Bird Tweet", "Telephone Ring", "Helicopter", "Applause",
    "Gunshot",
};

// placeholderName says whether a track name is one a program made up,
// telling nothing about the song.
bool placeholderName(const std::string& name) {
    std::string l;
    for (char c : name) l += char(std::tolower(static_cast<unsigned char>(c)));
    if (l.rfind("track", 0) == 0) {
        size_t k = 5;
        while (k < l.size() && (l[k] == ' ' || std::isdigit(static_cast<unsigned char>(l[k])))) k++;
        if (k == l.size()) return true;
    }
    for (const char* p : {"", "untitled", "unnamed", "tempo", "tempo track", "tempo map", "conductor", "conductor track", "master track", "midi"})
        if (l == p) return true;
    return false;
}

// shortOf cuts a name to five characters and a full stop, as Guitar Pro's
// short names are.
std::string shortOf(const std::string& name) {
    size_t i = 0, chars = 0;
    while (i < name.size() && chars < 5) {
        i++;
        while (i < name.size() && (static_cast<unsigned char>(name[i]) & 0xC0) == 0x80) i++;
        chars++;
    }
    if (i >= name.size()) return name;
    while (i > 0 && name[i - 1] == ' ') i--;
    return name.substr(0, i) + ".";
}

}  // namespace

const char* GmInstrumentName(int program) { return kGmNames[std::clamp(program, 0, 127)]; }

Dynamic DynamicOfVelocity(int velocity) {
    // Dynamics play at 15, 31 … 127 (sequence.cpp's Velocity).
    return Dynamic(std::clamp(int(std::lround((velocity - 15) / 16.0)), 0, 7));
}

std::vector<MidiNoteTime> MidiNoteTimes(const std::vector<uint8_t>& data) {
    const MidiData m = parse(data);
    const Timeline time(m);
    const auto groups = groupsOf(m);
    std::vector<MidiNoteTime> out;
    for (const auto& n : m.notes)
        out.push_back({groups.at({m.format == 1 ? n.track : 0, n.channel}), n.key, time.SecAt(double(n.on)), time.SecAt(double(n.off))});
    return out;
}

Score ReadMidi(const std::vector<uint8_t>& data) {
    const MidiData m = parse(data);
    if (m.notes.empty()) throw FormatError("this MIDI file has no notes");
    const Timeline time(m);
    const double scale = kQ / m.ppq;  // score ticks per MIDI tick
    double last = 0;
    for (const auto& n : m.notes) last = std::max(last, std::max(double(n.off), double(n.on) + 1) * scale);
    if (last > 2e7) throw FormatError("this MIDI file is too long to show as a score");

    Score s;
    s.copyright = m.copyright;
    // The song's name is the first track's, where that track is the song's
    // (format 0) or holds no part of its own (format 1's tempo track).
    bool firstPlays = false;
    for (const auto& n : m.notes) firstPlays |= n.track == 0;
    if ((m.format != 1 || !firstPlays) && !placeholderName(m.tracks[0].name)) s.title = m.tracks[0].name;

    // Bars from the time signatures: each takes effect at the next bar line.
    std::vector<int> barStart;
    {
        size_t next = 0;
        int num = 4, den = 4, tick = 0;
        do {
            while (next < m.sigs.size() && double(m.sigs[next].tick) * scale <= tick + 30) num = m.sigs[next].num, den = m.sigs[next].den, next++;
            MasterBar mb;
            mb.numerator = num;
            mb.denominator = den;
            barStart.push_back(tick);
            tick += mb.Duration();
            s.masterBars.push_back(mb);
            if (s.masterBars.size() > 20000) throw FormatError("this MIDI file is too long to show as a score");
        } while (tick < last);
        barStart.push_back(tick);
    }

    // The parts, their notes in score ticks and on their grids.
    const auto groups = groupsOf(m);
    std::vector<std::vector<GNote>> parts(groups.size());
    for (const auto& n : m.notes) {
        GNote g;
        g.key = n.key;
        g.velocity = n.velocity;
        g.on = double(n.on) * scale;
        g.off = double(n.off) * scale;
        g.sec = time.SecAt(double(n.on));
        parts[size_t(groups.at({m.format == 1 ? n.track : 0, n.channel}))].push_back(g);
    }
    // A part on its own can be written as coarsely as reads well: the
    // score's time is bent to its onsets. Parts together share that time,
    // so none is written more than 20 ms from where it sounds, if a grid
    // allows.
    // And a played part's steps are no shorter than 45 ms: onsets closer
    // than that aren't a rhythm anyone played, and are written as one.
    auto limit = [&](int beat) {
        const double beatSec = time.SecAt((beat + kQ) / scale) - time.SecAt(beat / scale);
        GridLimit l;
        if (parts.size() == 1) l.finest = int(beatSec / 0.045);
        else l.furthest = 0.020 / beatSec;
        return l;
    };
    std::vector<Grids> grids;
    // Tick → the times of the notes put there, summed and counted: for
    // parts written on the grid, and for played ones. Where both have
    // notes on a step, the written ones say when it sounds.
    std::map<int, std::pair<double, int>> written, playedIn;
    int lastOnset = 0;
    for (auto& part : parts) {
        grids.push_back(quantise(part, barStart, limit));
        for (const auto& n : part) {
            auto& o = (grids.back().played ? playedIn : written)[n.tick];
            o.first += n.sec;
            o.second++;
            lastOnset = std::max(lastOnset, n.tick);
        }
    }
    std::map<int, std::pair<double, int>> onsets = std::move(playedIn);
    for (const auto& [tick, sum] : written) onsets[tick] = sum;
    // A last note rounded up onto the final bar line needs a bar to be in.
    if (lastOnset >= barStart.back()) {
        MasterBar mb = s.masterBars.back();
        s.masterBars.push_back(mb);
        barStart.push_back(barStart.back() + mb.Duration());
    }

    // Keys hold from the bar they're set at; markers name the bar they're in.
    {
        size_t next = 0;
        int sharps = 0;
        bool minor = false;
        for (size_t b = 0; b < s.masterBars.size(); b++) {
            while (next < m.keys.size() && double(m.keys[next].tick) * scale <= barStart[b] + 30) sharps = m.keys[next].sharps, minor = m.keys[next].minor, next++;
            s.masterBars[b].keySignature = sharps;
            s.masterBars[b].minor = minor;
        }
        for (const auto& mark : m.marks) {
            const double u = double(mark.tick) * scale;
            if (u >= barStart.back()) continue;
            MasterBar& mb = s.masterBars[size_t(barAt(barStart, int(u) + 30))];
            if (mb.hasSection) continue;
            mb.hasSection = true;
            mb.section = mark.text;
        }
    }

    static const uint32_t colours[] = {0xEB5E5E, 0x5E9BEB, 0x5ECB7A, 0xF2994A, 0xB58CF8, 0x4EC9C0, 0xE86FB0, 0xD4C04A, 0x8D9AE8, 0xA3D05E};
    for (const auto& [key, index] : groups) {
        const int channel = key.second;
        const RawTrack& raw = m.tracks[size_t(key.first)];
        Track tr;
        tr.channel = channel;
        // The channel's first program change: in its own track, or failing
        // that in any (some files keep them all in the first).
        int program = raw.setup[channel].program, volume = raw.setup[channel].volume, pan = raw.setup[channel].pan;
        for (const auto& other : m.tracks) {
            if (program < 0) program = other.setup[channel].program;
            if (volume < 0) volume = other.setup[channel].volume;
            if (pan < 0) pan = other.setup[channel].pan;
        }
        tr.program = std::max(0, program);
        if (volume >= 0) tr.volume = int(std::lround(volume * 16 / 127.0));
        if (pan >= 0) tr.balance = int(std::lround(pan * 16 / 127.0));
        const Kind kind = channel == 9 ? Kind::Drums
                          : tr.program <= 23 ? Kind::Keys
                          : tr.program <= 31 ? Kind::Guitar
                          : tr.program <= 39 ? Kind::Bass
                          : Kind::Other;
        // Named as its track is, where that's the part's name and not the song's.
        if (m.format == 1 && !placeholderName(raw.name)) tr.name = raw.name;
        else if (m.format == 1 && !raw.instrument.empty()) tr.name = raw.instrument;
        else tr.name = kind == Kind::Drums ? "Drums" : GmInstrumentName(tr.program);
        tr.shortName = shortOf(tr.name);
        tr.color = colours[size_t(index) % (sizeof colours / sizeof colours[0])];

        const auto chords = chordsOf(parts[size_t(index)], grids[size_t(index)], barStart);
        const bool played = grids[size_t(index)].played;
        if (kind == Kind::Keys) {
            // A grand staff, unless one hand has nothing to play.
            std::vector<PChord> right, left;
            splitHands(chords, right, left);
            if (!right.empty() || left.empty()) tr.staves.push_back(staffOf(right, kind, Clef::Treble, barStart, played));
            if (!left.empty()) tr.staves.push_back(staffOf(left, kind, Clef::Bass, barStart, played));
        } else {
            double sum = 0;
            int count = 0;
            for (const auto& c : chords) sum += meanKey(c.notes) * double(c.notes.size()), count += int(c.notes.size());
            // A bass clef for a part that mostly lies below the A under
            // middle C (the top line of the bass staff).
            const Clef clef = kind == Kind::Drums ? Clef::Neutral
                              : kind == Kind::Bass || (kind == Kind::Other && count > 0 && sum / count < 57) ? Clef::Bass
                              : Clef::Treble;
            tr.staves.push_back(staffOf(chords, kind, clef, barStart, played));
        }
        s.tracks.push_back(std::move(tr));
    }

    std::vector<std::pair<int, double>> fileTempos{{0, 120.0}};
    for (const auto& t : m.tempos) fileTempos.push_back({int(std::lround(double(t.tick) * scale)), t.bpm});
    writeTempos(s, barStart, fileTempos, onsets);
    Finish(s);
    return s;
}

}  // namespace fw
