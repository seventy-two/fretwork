#include "rocksmith.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

#include "gp.h"
#include "psarc.h"
#include "pugixml/pugixml.hpp"
#include "sng.h"

namespace fw {

namespace {

// A note as an arrangement gives it.
struct RsNote {
    double time = 0, sustain = 0;
    int string = 0;  // 0 is the lowest
    int fret = 0;
    bool linkNext = false, hammerOn = false, pullOff = false, palmMute = false, mute = false, harmonic = false,
         pinch = false, vibrato = false, tremolo = false, accent = false, tap = false, slap = false, pop = false;
    int slideTo = -1, slideUnpitchTo = -1, leftHand = -1;
    double bend = 0;  // the most it bends, in semitones
    std::vector<std::pair<double, double>> bends;  // (time, semitones)
    // A vocal part's: the syllable sung (its fret is the MIDI pitch), and
    // whether a line of the lyrics starts on it.
    std::string lyric;
    bool lineStart = false;
};

struct Arrangement {
    std::string name;
    bool bass = false;
    bool vocal = false;  // the vocals: sung notes on one "string", fret the pitch
    int offsets[6] = {};
    int capo = 0;
    std::vector<RsNote> notes;
};

// The beat map: every beat's time and the beats bars start on.
struct BeatMap {
    std::vector<double> beats;   // times, with one more after the last
    std::vector<int> barStarts;  // indices into beats, with beats.size() - 1 last
    std::vector<std::pair<double, std::string>> sections;
};

int intAttr(const pugi::xml_node& n, const char* name, int def = 0) {
    auto a = n.attribute(name);
    return a ? a.as_int(def) : def;
}
bool flag(const pugi::xml_node& n, const char* name) { return intAttr(n, name) > 0; }

RsNote readNote(const pugi::xml_node& n) {
    RsNote r;
    r.time = n.attribute("time").as_double();
    r.sustain = n.attribute("sustain").as_double();
    r.string = intAttr(n, "string");
    r.fret = std::clamp(intAttr(n, "fret"), 0, 36);  // a nonsense fret in a hand-made file would stall the highway
    r.linkNext = flag(n, "linkNext");
    r.hammerOn = flag(n, "hammerOn");
    r.pullOff = flag(n, "pullOff");
    r.palmMute = flag(n, "palmMute");
    r.mute = flag(n, "mute");
    r.harmonic = flag(n, "harmonic");
    r.pinch = flag(n, "harmonicPinch");
    r.vibrato = flag(n, "vibrato");
    r.tremolo = flag(n, "tremolo");
    r.accent = flag(n, "accent");
    r.tap = flag(n, "tap");
    r.slap = flag(n, "slap");
    r.pop = flag(n, "pluck");
    r.slideTo = intAttr(n, "slideTo", -1);
    r.slideUnpitchTo = intAttr(n, "slideUnpitchTo", -1);
    r.leftHand = intAttr(n, "leftHand", -1);
    // Bends are in half steps (Rocksmith 2014's "step").
    r.bend = n.attribute("bend").as_double();
    for (auto b : n.child("bendValues").children("bendValue")) {
        r.bends.push_back({b.attribute("time").as_double(), b.attribute("step").as_double()});
        r.bend = std::max(r.bend, b.attribute("step").as_double());
    }
    return r;
}

// notesOf reads the notes and chords (as their notes) in a <notes>/<chords>
// pair's parent, from time t0 up to t1.
void notesOf(const pugi::xml_node& level, const pugi::xml_node& templates, double t0, double t1, std::vector<RsNote>& out) {
    auto in = [&](double t) { return t >= t0 - 1e-4 && t < t1 - 1e-4; };
    for (auto n : level.child("notes").children("note")) {
        if (flag(n, "ignore") || !in(n.attribute("time").as_double())) continue;
        out.push_back(readNote(n));
    }
    std::vector<pugi::xml_node> tmpl;
    for (auto c : templates.children("chordTemplate")) tmpl.push_back(c);
    for (auto c : level.child("chords").children("chord")) {
        double t = c.attribute("time").as_double();
        if (flag(c, "ignore") || !in(t)) continue;
        bool any = false;
        for (auto cn : c.children("chordNote")) {
            if (flag(cn, "ignore")) continue;
            RsNote r = readNote(cn);
            r.time = t;
            out.push_back(r);
            any = true;
        }
        if (any) continue;
        // A chord without its notes written plays its template's frets.
        int id = intAttr(c, "chordId", -1);
        if (id < 0 || id >= int(tmpl.size())) continue;
        for (int s = 0; s < 6; s++) {
            int f = intAttr(tmpl[size_t(id)], ("fret" + std::to_string(s)).c_str(), -1);
            if (f < 0) continue;
            RsNote r;
            r.time = t;
            r.string = s;
            r.fret = f;
            r.palmMute = flag(c, "palmMute");
            r.mute = flag(c, "fretHandMute");
            r.accent = flag(c, "accent");
            r.linkNext = flag(c, "linkNext");
            out.push_back(r);
        }
    }
}

Arrangement readArrangement(const pugi::xml_node& song, const std::string& name) {
    Arrangement a;
    a.name = name.empty() ? song.child_value("arrangement") : name;
    auto props = song.child("arrangementProperties");
    std::string lower = a.name;
    for (auto& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
    a.bass = intAttr(props, "pathBass") > 0 || lower.find("bass") != std::string::npos;
    for (int s = 0; s < 6; s++) a.offsets[s] = intAttr(song.child("tuning"), ("string" + std::to_string(s)).c_str());
    a.capo = std::atoi(song.child_value("capo"));
    auto templates = song.child("chordTemplates");
    // The whole part: the transcription, if the file has one, else each
    // phrase at its hardest level.
    auto tt = song.child("transcriptionTrack");
    if (tt && (tt.child("notes").first_child() || tt.child("chords").first_child())) {
        notesOf(tt, templates, -1e9, 1e9, a.notes);
    } else {
        std::vector<int> maxDiff;
        for (auto p : song.child("phrases").children("phrase")) maxDiff.push_back(intAttr(p, "maxDifficulty"));
        std::map<int, pugi::xml_node> levels;
        for (auto l : song.child("levels").children("level")) levels[intAttr(l, "difficulty")] = l;
        std::vector<std::pair<double, int>> its;
        for (auto pi : song.child("phraseIterations").children("phraseIteration"))
            its.push_back({pi.attribute("time").as_double(), intAttr(pi, "phraseId")});
        for (size_t i = 0; i < its.size(); i++) {
            double t0 = its[i].first, t1 = i + 1 < its.size() ? its[i + 1].first : 1e9;
            int want = its[i].second >= 0 && its[i].second < int(maxDiff.size()) ? maxDiff[size_t(its[i].second)] : 0;
            // The hardest level there is, up to the phrase's own.
            auto it = levels.upper_bound(want);
            if (it == levels.begin()) continue;
            notesOf(std::prev(it)->second, templates, t0, t1, a.notes);
        }
    }
    std::sort(a.notes.begin(), a.notes.end(), [](const RsNote& x, const RsNote& y) { return x.time < y.time || (x.time == y.time && x.string < y.string); });
    return a;
}

// finishBeats ends a beat map read from a file: a beat after the last, and
// bars before the first back to the recording's start.
void finishBeats(BeatMap& m) {
    if (m.beats.size() < 2) throw FormatError("Rocksmith arrangement: no beat map");
    // One beat more, to end the last.
    m.beats.push_back(m.beats.back() + (m.beats.back() - m.beats[m.beats.size() - 2]));
    m.barStarts.push_back(int(m.beats.size()) - 1);
    // Bars before the first, back to the recording's start, so its
    // count-in and intro are there to play (and seek) through.
    const int per = m.barStarts[1] - m.barStarts[0];
    const double beat = m.beats[1] - m.beats[0];
    const int pickup = std::max(0, int(std::ceil(m.beats[0] / (beat * per) - 1e-6)));
    if (pickup > 0) {
        std::vector<double> lead;
        for (int i = pickup * per; i > 0; i--) lead.push_back(m.beats[0] - beat * i);
        m.beats.insert(m.beats.begin(), lead.begin(), lead.end());
        for (auto& s : m.barStarts) s += pickup * per;
        for (int i = pickup - 1; i >= 0; i--) m.barStarts.insert(m.barStarts.begin(), i * per);
    }
}

BeatMap readBeats(const pugi::xml_node& song) {
    BeatMap m;
    for (auto b : song.child("ebeats").children("ebeat")) {
        double t = b.attribute("time").as_double();
        if (!m.beats.empty() && t <= m.beats.back() + 1e-6) continue;
        if (intAttr(b, "measure", -1) >= 0 || m.beats.empty()) m.barStarts.push_back(int(m.beats.size()));
        m.beats.push_back(t);
    }
    for (auto s : song.child("sections").children("section")) m.sections.push_back({s.attribute("startTime").as_double(), s.attribute("name").as_string()});
    finishBeats(m);
    return m;
}

std::string sectionName(std::string s) {
    if (s == "noguitar") return "No guitar";
    if (s == "prechorus") return "Pre-chorus";
    if (s == "postchorus") return "Post-chorus";
    if (s == "hook") return "Hook";
    if (!s.empty()) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

// A note's place: a beat of the map and how far through it.
struct Place {
    int beat = 0;
    double frac = 0;
};

Place placeOf(const BeatMap& m, double t) {
    auto it = std::upper_bound(m.beats.begin(), m.beats.end() - 1, t);
    int b = std::clamp(int(it - m.beats.begin()) - 1, 0, int(m.beats.size()) - 2);
    double f = (t - m.beats[size_t(b)]) / (m.beats[size_t(b) + 1] - m.beats[size_t(b)]);
    return {b, std::clamp(f, 0.0, 1.0)};
}

// Onsets grouped (a chord's notes together) and placed in ticks.
struct Onset {
    int tick = 0, end = 0;  // where it starts and stops ringing
    std::vector<RsNote> rs;
    std::vector<Note> notes;
    bool tremolo = false, tap = false, slap = false, pop = false;
    std::string lyric;
    bool lineStart = false;
};

}  // namespace

int RsValue::Ticks() const {
    int t = kTicksPerQuarter * 4 / duration;
    if (dots == 1) t = t * 3 / 2;
    if (triplet) t = t * 2 / 3;
    return t;
}

int RsGrid(const std::vector<double>& onsets, double tolerance) {
    static const int grids[] = {1, 2, 4, 3, 8, 6, 12, 16};
    int best = 16;
    double bestErr = 1e9;
    for (int g : grids) {
        double worst = 0;
        for (double f : onsets) worst = std::max(worst, std::fabs(f * g - std::round(f * g)) / g);
        // Off by at most a fifth of the grid's step: otherwise any onset
        // would fit a fine enough grid.
        if (worst <= std::min(tolerance, 0.2 / g)) return g;
        if (worst < bestErr - 1e-9) bestErr = worst, best = g;
    }
    return best;
}

std::vector<RsValue> RsValues(int at, int length) {
    // Straight values with the step they may start on (dotted ones on the
    // next longer value's, so an off-beat sixteenth isn't followed by a
    // dotted one), then triplets on their own.
    struct Cand {
        RsValue v;
        int align;
    };
    static const Cand cands[] = {
        {{1, 0, false}, 3840}, {{2, 1, false}, 3840}, {{2, 0, false}, 960}, {{4, 1, false}, 1920}, {{4, 0, false}, 960},
        {{8, 1, false}, 960},  {{8, 0, false}, 480},  {{16, 1, false}, 480}, {{16, 0, false}, 240}, {{32, 1, false}, 240},
        {{32, 0, false}, 120}, {{64, 0, false}, 60}, {{2, 0, true}, 1280},  {{4, 0, true}, 640},  {{8, 0, true}, 320},
        {{16, 0, true}, 160},  {{32, 0, true}, 80},
    };
    // A value must leave the rest writable: straight values run on a grid
    // of 64ths (60 ticks) and triplets on one of triplet 32nds (80), which
    // meet only on sixteenths, so the end must be on the grid the value
    // leaves off on, or past the next sixteenth.
    const int end = at + length;
    auto reaches = [&](int p) {
        return p == end || p % 240 == 0 || p - p % 240 + 240 <= end || (p % 60 == 0 && end % 60 == 0) || (p % 80 == 0 && end % 80 == 0);
    };
    std::vector<RsValue> out;
    while (length > 0) {
        const Cand* pick = nullptr;
        for (const auto& c : cands) {
            int t = c.v.Ticks();
            if (t <= length && at % c.align == 0 && reaches(at + t) && (pick == nullptr || t > pick->v.Ticks())) pick = &c;
        }
        if (pick == nullptr) {
            // Off every step (it can't be, on a beat's grid): the smallest.
            RsValue v{64, 0, false};
            if (length < v.Ticks()) {
                if (!out.empty()) break;
                return {v};
            }
            out.push_back(v);
            at += v.Ticks(), length -= v.Ticks();
            continue;
        }
        out.push_back(pick->v);
        at += pick->v.Ticks();
        length -= pick->v.Ticks();
    }
    return out;
}

namespace {

// buildTrack turns an arrangement's notes into a track's bars.
Track buildTrack(const Arrangement& a, const BeatMap& m, const std::vector<int>& barTick, int index) {
    Track tr;
    tr.name = a.name;
    tr.shortName = a.name.size() > 5 ? a.name.substr(0, 5) + "." : a.name;
    std::string lower = a.name;
    for (auto& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
    tr.program = a.vocal ? 53 : a.bass ? 33 : lower.find("lead") != std::string::npos ? 30 : 29;
    static const uint32_t colours[] = {0xEB5E5E, 0x5E9BEB, 0x5ECB7A, 0xF2994A, 0xB58CF8};
    tr.color = colours[index % 5];
    Staff st;
    const int strings = a.vocal ? 1 : a.bass ? 4 : 6;
    static const int guitar[6] = {40, 45, 50, 55, 59, 64}, bass[4] = {28, 33, 38, 43};
    if (a.vocal) {
        // Sung: notation only, each note's pitch its fret on a string of 0.
        st.tuning = {0};
        st.showTab = false;
        st.showStandard = true;
    } else {
        for (int s = strings - 1; s >= 0; s--) st.tuning.push_back((a.bass ? bass[s] : guitar[s]) + a.offsets[s]);
        st.capo = a.capo;
        st.transpose = -12;
    }

    // Each beat's grid, from the onsets in it.
    std::map<int, std::vector<double>> inBeat;
    for (const auto& n : a.notes) {
        Place p = placeOf(m, n.time);
        inBeat[p.beat].push_back(p.frac);
    }
    std::map<int, int> grid;
    for (auto& [b, fr] : inBeat) grid[b] = RsGrid(fr);
    // tickOf puts a time on its beat's grid (or a fine one for ends).
    std::vector<int> beatTick(m.beats.size(), 0);
    {
        int bar = 0;
        for (size_t i = 0; i < m.beats.size(); i++) {
            while (bar + 1 < int(m.barStarts.size()) && m.barStarts[size_t(bar) + 1] <= int(i)) bar++;
            beatTick[i] = barTick[size_t(bar)] + (int(i) - m.barStarts[size_t(bar)]) * kTicksPerQuarter;
        }
    }
    auto tickOf = [&](double t, int g) {
        Place p = placeOf(m, t);
        auto it = grid.find(p.beat);
        int gg = g > 0 ? g : it != grid.end() ? it->second : 4;
        return beatTick[size_t(p.beat)] + int(std::lround(p.frac * gg)) * (kTicksPerQuarter / gg);
    };

    // Group notes into onsets.
    std::vector<Onset> ons;
    for (const auto& n : a.notes) {
        if (n.string < 0 || n.string >= strings) continue;
        int tick = tickOf(n.time, 0);
        if (ons.empty() || ons.back().tick != tick) {
            ons.emplace_back();
            ons.back().tick = tick;
        }
        Onset& o = ons.back();
        if (o.lyric.empty()) o.lyric = n.lyric;
        o.lineStart |= n.lineStart;
        bool taken = false;
        for (auto& x : o.rs) taken |= x.string == n.string;
        if (taken) continue;
        o.rs.push_back(n);
        o.end = std::max(o.end, n.sustain > 0.05 ? tickOf(n.time + n.sustain, 4) : tick);
    }
    // Notes, with what links them: hammer-ons and pull-offs mark the note
    // before on the string; a link to the same fret is a tie; a slide
    // links two notes or runs off the end of one.
    std::vector<int> lastOn(size_t(strings), -1);
    for (size_t i = 0; i < ons.size(); i++) {
        Onset& o = ons[i];
        for (const auto& r : o.rs) {
            Note n;
            n.string = r.string + 1;
            n.fret = r.fret;
            n.palmMute = r.palmMute;
            n.dead = r.mute;
            n.vibrato = r.vibrato;
            n.accent = r.accent ? Accent::Normal : Accent::None;
            if (r.harmonic) n.harmonic = Harmonic::Natural;
            if (r.pinch) n.harmonic = Harmonic::Pinch;
            if (r.leftHand >= 0 && r.leftHand <= 4) n.leftFinger = r.leftHand;
            if (r.bend > 0.01) {
                double len = std::max(0.05, r.sustain);
                n.bend.push_back({0, 0});
                if (r.bends.empty())
                    n.bend.push_back({30, int(std::lround(r.bend * 2))});
                else
                    for (auto [t, step] : r.bends) n.bend.push_back({std::clamp(int(std::lround((t - r.time) / len * 60)), 0, 60), int(std::lround(step * 2))});
                n.bend.push_back({60, n.bend.back().value});
            }
            int prev = lastOn[size_t(r.string)];
            if ((r.hammerOn || r.pullOff) && prev >= 0)
                for (auto& pn : ons[size_t(prev)].notes)
                    if (pn.string == n.string) pn.hammerPullOrigin = true;
            if (prev >= 0)
                for (size_t k = 0; k < ons[size_t(prev)].notes.size(); k++) {
                    const RsNote& pr = ons[size_t(prev)].rs[k];
                    Note& pn = ons[size_t(prev)].notes[k];
                    if (pn.string != n.string || !pr.linkNext) continue;
                    if (pr.fret == r.fret && pr.slideTo < 0) n.tieDestination = true;
                    else if (pr.slideTo >= 0) pn.slideOut = Slide::Legato;
                }
            if (r.slideTo >= 0 && !r.linkNext) n.slideOut = r.slideTo > r.fret ? Slide::OutUp : Slide::OutDown;
            if (r.slideUnpitchTo >= 0) n.slideOut = r.slideUnpitchTo > r.fret ? Slide::OutUp : Slide::OutDown;
            o.tremolo |= r.tremolo;
            o.tap |= r.tap;
            o.slap |= r.slap;
            o.pop |= r.pop;
            o.notes.push_back(n);
            lastOn[size_t(r.string)] = int(i);
        }
    }

    // Lay the onsets into bars: each lasts to the next (or as long as it
    // rings, if it stops sooner, when what's left is a rest); a note held
    // into the next bar is tied over.
    const int bars = int(barTick.size()) - 1;
    st.bars.resize(size_t(bars));
    // Low singing reads in the bass clef, as a bass part does.
    bool low = a.bass;
    if (a.vocal && !a.notes.empty()) {
        double sum = 0;
        for (const auto& n : a.notes) sum += n.fret;
        low = sum / double(a.notes.size()) < 55;
    }
    for (auto& b : st.bars) {
        b.voices.emplace_back();
        if (low) b.clef = Clef::Bass;
    }
    auto put = [&](int from, int to, const Onset* o, bool tied) {
        while (from < to) {
            int bar = int(std::upper_bound(barTick.begin(), barTick.end(), from) - barTick.begin()) - 1;
            if (bar < 0 || bar >= bars) return;
            int end = std::min(to, barTick[size_t(bar) + 1]);
            int at = from - barTick[size_t(bar)];
            bool first = true;
            for (const auto& v : RsValues(at, end - from)) {
                Beat beat;
                beat.duration = v.duration;
                beat.dots = v.dots;
                if (v.triplet) beat.tupletNumerator = 3, beat.tupletDenominator = 2;
                if (o) {
                    beat.notes = o->notes;
                    bool cont = tied || !first;
                    for (auto& n : beat.notes) {
                        if (cont) {
                            Note t;
                            t.string = n.string;
                            t.fret = n.fret;
                            t.tieDestination = true;
                            t.palmMute = n.palmMute;
                            t.dead = n.dead;
                            n = t;
                        }
                    }
                    if (!cont) {
                        beat.lyric = o->lyric;
                        beat.lyricLine = o->lineStart;
                        beat.tremoloPicking = o->tremolo ? 16 : 0;
                        beat.tap = o->tap;
                        beat.slap = o->slap;
                        beat.pop = o->pop;
                    }
                }
                st.bars[size_t(bar)].voices[0].beats.push_back(beat);
                first = false;
            }
            from = end;
            tied = true;
        }
    };
    int at = 0;
    for (size_t i = 0; i < ons.size(); i++) {
        const Onset& o = ons[i];
        if (o.tick < at) continue;  // squeezed onto the one before
        put(at, o.tick, nullptr, false);
        int next = i + 1 < ons.size() ? ons[i + 1].tick : barTick.back();
        // Unheld notes last to the next, up to a beat; held ones as long as
        // they ring, up to the next.
        int ring = o.end > o.tick ? o.end : o.tick + kTicksPerQuarter;
        int stop = std::clamp(ring, o.tick + 1, next);
        put(o.tick, stop, &o, false);
        at = stop;
    }
    put(at, barTick.back(), nullptr, false);
    tr.staves.push_back(std::move(st));
    return tr;
}

// buildScore lays arrangements out on a beat map: the bars, their tempos
// and sections, a track for each.
Score buildScore(const std::vector<Arrangement>& arrs, const BeatMap& m, std::string title, std::string artist, std::string album,
                 const std::string& year) {
    Score s;
    s.title = std::move(title);
    s.artist = std::move(artist);
    s.album = std::move(album);
    if (!year.empty() && year != "0") s.album += (s.album.empty() ? "" : " (") + year + (s.album.empty() ? "" : ")");

    // Bars from the beat map: a beat per quarter, a tempo per beat (shown
    // where it moves by more than a little, else played but not written).
    std::vector<int> barTick;
    int tick = 0;
    double shown = 0;
    double last = -1;
    for (size_t b = 0; b + 1 < m.barStarts.size(); b++) {
        const int first = m.barStarts[b], n = m.barStarts[b + 1] - first;
        MasterBar mb;
        mb.numerator = std::max(1, n);
        mb.denominator = 4;
        barTick.push_back(tick);
        tick += mb.Duration();
        const double barBpm = 60.0 * n / (m.beats[size_t(first + n)] - m.beats[size_t(first)]);
        for (int k = 0; k < n; k++) {
            double bpm = 60.0 / (m.beats[size_t(first + k + 1)] - m.beats[size_t(first + k)]);
            if (std::fabs(bpm - last) < 1e-6) continue;
            TempoChange tc;
            tc.ratio = double(k) / n;
            tc.bpm = bpm;
            if (k == 0 && (b == 0 || std::fabs(barBpm - shown) >= 3)) {
                shown = std::round(barBpm);
                tc.shown = shown;
            } else
                tc.hidden = true;
            mb.tempos.push_back(tc);
            last = bpm;
        }
        s.masterBars.push_back(mb);
    }
    barTick.push_back(tick);
    s.tempo = s.masterBars[0].tempos.empty() ? 120 : s.masterBars[0].tempos[0].bpm;
    for (const auto& [t, name] : m.sections) {
        Place p = placeOf(m, t);
        int bar = int(std::upper_bound(m.barStarts.begin(), m.barStarts.end(), p.beat) - m.barStarts.begin()) - 1;
        if (bar < 0 || bar >= s.Bars() || s.masterBars[size_t(bar)].hasSection) continue;
        s.masterBars[size_t(bar)].hasSection = true;
        s.masterBars[size_t(bar)].section = sectionName(name);
    }
    for (size_t i = 0; i < arrs.size(); i++) s.tracks.push_back(buildTrack(arrs[i], m, barTick, int(i)));
    Finish(s);
    auto rec = std::make_shared<Recording>();
    rec->offset = m.beats[0];
    s.recording = rec;
    return s;
}

// SNG: the same arrangement and beat map from the game's binary form.

// sngNote is a note of a .sng as the XML would have it, techniques from a
// mask.
RsNote sngNote(uint32_t mask, float time, float sustain, int string, int fret) {
    using namespace sngmask;
    RsNote r;
    r.time = time;
    r.sustain = sustain;
    r.string = string;
    r.fret = std::clamp(fret, 0, 36);
    r.linkNext = mask & kParent;
    r.hammerOn = mask & kHammerOn;
    r.pullOff = mask & kPullOff;
    r.palmMute = mask & kPalmMute;
    r.mute = mask & (kFretHandMute | kMute);
    r.harmonic = mask & kHarmonic;
    r.pinch = mask & kPinchHarmonic;
    r.vibrato = mask & kVibrato;
    r.tremolo = mask & kTremolo;
    r.accent = mask & kAccent;
    r.tap = mask & kTap;
    r.slap = mask & kSlap;
    r.pop = mask & kPluck;
    return r;
}

void sngBends(RsNote& r, const std::vector<SngBend>& bends) {
    for (const auto& b : bends) {
        r.bends.push_back({b.time, b.step});
        r.bend = std::max(r.bend, double(b.step));
    }
}

// sngArrangement reads each phrase at its hardest level, as readArrangement
// does when there's no transcription.
Arrangement sngArrangement(const Sng& sng, const std::string& name, bool bass) {
    Arrangement a;
    a.name = name;
    a.bass = bass;
    for (size_t s = 0; s < 6 && s < sng.tuning.size(); s++) a.offsets[s] = sng.tuning[s];
    a.capo = sng.capo;
    std::map<int, const SngLevel*> levels;
    for (const auto& l : sng.levels) levels[l.difficulty] = &l;
    for (size_t i = 0; i < sng.iterations.size(); i++) {
        const auto& it = sng.iterations[i];
        const double t0 = it.start, t1 = i + 1 < sng.iterations.size() ? sng.iterations[i + 1].start : 1e9;
        const int want = it.phrase >= 0 && it.phrase < int(sng.phrases.size()) ? sng.phrases[size_t(it.phrase)].maxDifficulty : 0;
        auto lv = levels.upper_bound(want);
        if (lv == levels.begin()) continue;
        for (const auto& n : std::prev(lv)->second->notes) {
            if ((n.mask & sngmask::kIgnore) || n.time < t0 - 1e-4 || n.time >= t1 - 1e-4) continue;
            if (n.chord < 0 || n.chord >= int(sng.chords.size())) {
                RsNote r = sngNote(n.mask, n.time, n.sustain, n.string, n.fret);
                r.slideTo = n.slideTo;
                r.slideUnpitchTo = n.slideUnpitchTo;
                r.leftHand = n.leftHand;
                r.bend = n.maxBend;
                sngBends(r, n.bends);
                a.notes.push_back(r);
                continue;
            }
            // A chord: its shape's frets, each with its own techniques if
            // the chord has them, else the chord's.
            const SngChord& shape = sng.chords[size_t(n.chord)];
            const SngChordNotes* cn = n.chordNotes >= 0 && n.chordNotes < int(sng.chordNotes.size()) ? &sng.chordNotes[size_t(n.chordNotes)] : nullptr;
            for (int s = 0; s < 6; s++) {
                if (shape.frets[s] < 0) continue;
                const uint32_t chordOnly = n.mask & (sngmask::kPalmMute | sngmask::kFretHandMute | sngmask::kMute | sngmask::kAccent | sngmask::kParent);
                RsNote r = sngNote((cn ? cn->mask[s] : 0) | chordOnly, n.time, n.sustain, s, shape.frets[s]);
                if (cn) {
                    r.slideTo = cn->slideTo[s];
                    r.slideUnpitchTo = cn->slideUnpitchTo[s];
                    sngBends(r, cn->bends[s]);
                }
                a.notes.push_back(r);
            }
        }
    }
    std::sort(a.notes.begin(), a.notes.end(), [](const RsNote& x, const RsNote& y) { return x.time < y.time || (x.time == y.time && x.string < y.string); });
    return a;
}

BeatMap sngBeats(const Sng& sng) {
    BeatMap m;
    for (const auto& b : sng.beats) {
        if (!m.beats.empty() && b.time <= m.beats.back() + 1e-6) continue;
        if (b.beat == 0 || m.beats.empty()) m.barStarts.push_back(int(m.beats.size()));
        m.beats.push_back(b.time);
    }
    for (const auto& s : sng.sections) m.sections.push_back({s.start, s.name});
    finishBeats(m);
    return m;
}

// jsonString finds "key": in a manifest and reads its value (a string,
// unescaped, or a number as written); empty if it isn't there. Manifests
// are simple enough not to need a real parser.
std::string jsonString(const std::string& j, const std::string& key) {
    auto at = j.find("\"" + key + "\"");
    if (at == std::string::npos) return "";
    at = j.find(':', at + key.size() + 2);
    if (at == std::string::npos) return "";
    at = j.find_first_not_of(" \t\r\n", at + 1);
    if (at == std::string::npos) return "";
    std::string out;
    if (j[at] != '"') {
        while (at < j.size() && j[at] != ',' && j[at] != '}' && j[at] != '\n' && j[at] != '\r') out += j[at++];
        while (!out.empty() && out.back() == ' ') out.pop_back();
        return out;
    }
    for (size_t i = at + 1; i < j.size() && j[i] != '"'; i++) {
        if (j[i] != '\\' || i + 1 >= j.size()) {
            out += j[i];
            continue;
        }
        char c = j[++i];
        if (c == 'n') out += '\n';
        else if (c == 't') out += '\t';
        else if (c == 'u' && i + 4 < j.size()) {
            unsigned u = unsigned(std::strtoul(j.substr(i + 1, 4).c_str(), nullptr, 16));
            i += 4;
            // (Surrogate pairs, for characters past the first plane, are
            // left as two; song names don't use them.)
            if (u < 0x80) out += char(u);
            else if (u < 0x800) out += char(0xC0 | u >> 6), out += char(0x80 | (u & 0x3F));
            else out += char(0xE0 | u >> 12), out += char(0x80 | (u >> 6 & 0x3F)), out += char(0x80 | (u & 0x3F));
        } else
            out += c;
    }
    return out;
}

// vocalArrangement is a vocal part from its sung notes (time, length,
// MIDI pitch, syllable). A syllable ends in "-" where its word goes on
// (kept, as Guitar Pro's lyrics have it) and "+" where its line ends
// (taken off, the next one marked as starting a line).
Arrangement vocalArrangement(const std::vector<SngVocal>& vocals) {
    Arrangement a;
    a.name = "Vocals";
    a.vocal = true;
    bool line = true;
    for (const auto& v : vocals) {
        RsNote n;
        n.time = v.time;
        n.sustain = v.length;
        n.fret = v.note >= 24 && v.note <= 108 ? v.note : 60;  // some leave the pitch out
        std::string l = v.lyric;
        const bool ends = !l.empty() && l.back() == '+';
        while (!l.empty() && l.back() == '+') l.pop_back();
        n.lyric = l;
        n.lineStart = line;
        line = ends;
        a.notes.push_back(n);
    }
    std::stable_sort(a.notes.begin(), a.notes.end(), [](const RsNote& x, const RsNote& y) { return x.time < y.time; });
    return a;
}

// vocalsXml reads a vocal part's XML: <vocals><vocal time note length lyric/>…
std::vector<SngVocal> vocalsXml(const std::string& xml) {
    pugi::xml_document doc;
    std::vector<SngVocal> out;
    if (!doc.load_string(xml.c_str())) return out;
    for (auto v : doc.child("vocals").children("vocal")) {
        SngVocal s;
        s.time = v.attribute("time").as_float();
        s.length = v.attribute("length").as_float();
        s.note = v.attribute("note").as_int(60);
        s.lyric = v.attribute("lyric").as_string();
        out.push_back(s);
    }
    return out;
}

// scoreFromXml is ReadRocksmithXml with a vocal part, if any, added last.
Score scoreFromXml(const std::vector<std::string>& xml, const std::vector<std::string>& names, const std::vector<SngVocal>& vocals) {
    std::vector<pugi::xml_document> docs(xml.size());
    std::vector<Arrangement> arrs;
    for (size_t i = 0; i < xml.size(); i++) {
        if (!docs[i].load_string(xml[i].c_str())) throw FormatError("Rocksmith arrangement: not XML");
        auto song = docs[i].child("song");
        if (!song) throw FormatError("Rocksmith arrangement: no <song>");
        arrs.push_back(readArrangement(song, i < names.size() ? names[i] : std::string()));
    }
    if (arrs.empty()) throw FormatError("no Rocksmith arrangements");
    if (!vocals.empty()) arrs.push_back(vocalArrangement(vocals));
    auto song = docs[0].child("song");
    return buildScore(arrs, readBeats(song), song.child_value("title"), song.child_value("artistName"), song.child_value("albumName"),
                      song.child_value("albumYear"));
}

}  // namespace

Score ReadRocksmithXml(const std::vector<std::string>& xml, const std::vector<std::string>& names) {
    return scoreFromXml(xml, names, {});
}

Score ReadPsarc(const std::vector<uint8_t>& data) {
    Psarc p(data);
    // The arrangements, in the order a band reads: lead, rhythm, others,
    // bass; vocals and the light show aren't parts to play. Each is the
    // XML it was made from if the archive has it, else the game's .sng
    // (some tools ship only that).
    struct Arr {
        int order;
        std::string base, name, xml, sng;
    };
    std::vector<Arr> found;
    std::string vocalXml, vocalSng;  // the lead vocal part (not "jvocals", the Japanese)
    auto add = [&](const std::string& n, const std::string& dir, const std::string& ext) {
        if (n.rfind(dir, 0) != 0 || n.size() < dir.size() + ext.size() || n.substr(n.size() - ext.size()) != ext) return;
        std::string base = n.substr(dir.size(), n.size() - dir.size() - ext.size());
        if (base.find('/') != std::string::npos) return;
        auto us = base.rfind('_');
        std::string part = us == std::string::npos ? base : base.substr(us + 1);
        std::string lower = part;
        for (auto& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "vocals") {
            (ext == ".xml" ? vocalXml : vocalSng) = n;
            return;
        }
        if (lower.find("vocal") != std::string::npos || lower.find("showlight") != std::string::npos) return;
        auto it = std::find_if(found.begin(), found.end(), [&](const Arr& a) { return a.base == base; });
        if (it == found.end()) {
            // "bass2" → "Bass 2".
            std::string word = lower, num;
            while (!word.empty() && std::isdigit(static_cast<unsigned char>(word.back()))) num.insert(num.begin(), word.back()), word.pop_back();
            std::string name = word.empty() ? part : std::string(1, char(std::toupper(static_cast<unsigned char>(word[0])))) + word.substr(1);
            if (!num.empty()) name += " " + num;
            int order = word == "lead" ? 0 : word == "rhythm" ? 1 : word == "combo" ? 2 : word == "bass" ? 4 : 3;
            found.push_back({order, base, name, "", ""});
            it = found.end() - 1;
        }
        (ext == ".xml" ? it->xml : it->sng) = n;
    };
    for (const auto& n : p.Names()) {
        add(n, "songs/arr/", ".xml");
        add(n, "songs/bin/generic/", ".sng");
        add(n, "songs/bin/macos/", ".sng");
    }
    if (found.empty()) throw FormatError("this .psarc has no arrangements");
    std::stable_sort(found.begin(), found.end(), [](const Arr& a, const Arr& b) { return a.order < b.order || (a.order == b.order && a.name < b.name); });
    // The vocals: their XML if there is, else their .sng; none if neither reads.
    std::vector<SngVocal> vocals;
    try {
        if (!vocalXml.empty()) {
            auto bytes = p.Read(vocalXml);
            vocals = vocalsXml(std::string(bytes.begin(), bytes.end()));
        }
        if (vocals.empty() && !vocalSng.empty())
            vocals = ReadSng(p.Read(vocalSng), vocalSng.rfind("songs/bin/macos/", 0) == 0 ? kSngKeyMac : kSngKeyPc).vocals;
    } catch (const FormatError&) {
        vocals.clear();
    }
    Score s;
    if (std::all_of(found.begin(), found.end(), [](const Arr& a) { return !a.xml.empty(); })) {
        std::vector<std::string> xml, names;
        for (const auto& f : found) {
            auto bytes = p.Read(f.xml);
            xml.emplace_back(bytes.begin(), bytes.end());
            names.push_back(f.name);
        }
        s = scoreFromXml(xml, names, vocals);
    } else {
        // All from the .sng files (the XML would time them on its own beat
        // map, which may differ), named and titled by their manifests.
        std::vector<Arrangement> arrs;
        BeatMap m;
        std::string title, artist, album, year;
        for (const auto& f : found) {
            if (f.sng.empty()) continue;
            Sng sng = ReadSng(p.Read(f.sng), f.sng.rfind("songs/bin/macos/", 0) == 0 ? kSngKeyMac : kSngKeyPc);
            std::string manifest;
            for (const auto& n : p.Names())
                if (n.rfind("manifests/", 0) == 0 && n.size() > f.base.size() + 6 && n.substr(n.size() - f.base.size() - 6) == "/" + f.base + ".json") {
                    auto bytes = p.Read(n);
                    manifest.assign(bytes.begin(), bytes.end());
                }
            std::string name = jsonString(manifest, "ArrangementName");
            if (name.empty() || name == "Combo") name = f.name;
            else if (f.name.find(' ') != std::string::npos) name += f.name.substr(f.name.find(' '));  // "Bass 2"
            std::string lower = f.name;
            for (auto& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
            const bool bass = jsonString(manifest, "pathBass") == "1" || lower.find("bass") != std::string::npos;
            if (arrs.empty()) m = sngBeats(sng);
            // The song's details from the first manifest that has them.
            if (title.empty()) {
                title = jsonString(manifest, "SongName");
                artist = jsonString(manifest, "ArtistName");
                album = jsonString(manifest, "AlbumName");
                year = jsonString(manifest, "SongYear");
            }
            arrs.push_back(sngArrangement(sng, name, bass));
        }
        if (arrs.empty()) throw FormatError("this .psarc has no arrangements");
        if (!vocals.empty()) arrs.push_back(vocalArrangement(vocals));
        s = buildScore(arrs, m, title, artist, album, year);
    }
    // The recording: the biggest .wem is the song (the other's its preview).
    std::string audio;
    size_t biggest = 0;
    for (const auto& n : p.Names()) {
        if (n.size() < 4 || n.substr(n.size() - 4) != ".wem") continue;
        size_t size = p.Read(n).size();
        if (size > biggest) biggest = size, audio = n;
    }
    auto rec = std::make_shared<Recording>(*s.recording);
    if (!audio.empty()) rec->wem = p.Read(audio);
    s.recording = rec;
    return s;
}

}  // namespace fw
