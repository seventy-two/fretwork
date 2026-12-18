#include "sequence.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace fw {

int DrumKey(int n) {
    static const std::map<int, int> m = {{27, 42}, {28, 60}, {29, 59}, {30, 49}, {31, 40}, {32, 31}, {33, 37}, {34, 38},
                                         {91, 38}, {92, 46}, {93, 51}, {94, 51}, {95, 55}, {96, 52}, {97, 49}, {98, 57},
                                         {99, 56}, {100, 56}, {101, 56}, {102, 56}, {103, 56}, {104, 60}, {105, 60},
                                         {106, 61}, {107, 61}, {108, 64}, {109, 64}, {110, 63}, {111, 54}, {112, 54},
                                         {113, 54}, {114, 43}, {115, 49}, {116, 49}, {117, 69}, {118, 70}, {119, 70},
                                         {120, 70}, {122, 82}, {123, 53}, {124, 62}, {125, 62}, {126, 59}, {127, 59}};
    auto it = m.find(n);
    return it == m.end() ? n : it->second;
}

int SwingTick(TripletFeel feel, int t) {
    int unit;      // the pair's length
    double first;  // the first note's share of it
    switch (feel) {
    case TripletFeel::Eighth: unit = kTicksPerQuarter; first = 2 / 3.0; break;
    case TripletFeel::Sixteenth: unit = kTicksPerQuarter / 2; first = 2 / 3.0; break;
    case TripletFeel::Dotted8th: unit = kTicksPerQuarter; first = 0.75; break;
    case TripletFeel::Dotted16th: unit = kTicksPerQuarter / 2; first = 0.75; break;
    case TripletFeel::Scottish8th: unit = kTicksPerQuarter; first = 0.25; break;
    case TripletFeel::Scottish16th: unit = kTicksPerQuarter / 2; first = 0.25; break;
    default: return t;
    }
    int base = t / unit * unit, r = t - base, half = unit / 2;
    double mapped = r < half ? r * first / 0.5 : unit * first + (r - half) * (1 - first) / 0.5;
    return base + int(std::lround(mapped));
}

namespace {

constexpr double kPi = 3.14159265358979323846;

// Where a beat is in the playing: which play, which beat of the voice.
struct Pos {
    int play;
    size_t beat;
};

class Builder {
public:
    Builder(const Score& s, Sequence& q, const std::vector<BarPlay>* order) : s_(s), q_(q), custom_(order) {}

    void Build() {
        auto order = custom_ ? *custom_ : PlayOrder(s_);
        // The tempo map, carried through the plays.
        double bpm = s_.tempo > 0 ? s_.tempo : 120;
        if (custom_ && !order.empty()) {
            // Bars played on their own start at the tempo written before them.
            for (int b = 0; b < order[0].bar && b < s_.Bars(); b++)
                for (const auto& tc : s_.masterBars[size_t(b)].tempos)
                    if (tc.bpm > 0) bpm = tc.bpm;
            int tick = 0;
            for (auto& bp : order) {
                bp.tick = tick;
                tick += s_.masterBars[size_t(bp.bar)].Duration();
            }
        }
        q_.tempo.push_back({0, 0, 60.0 / (bpm * kTicksPerQuarter)});
        // The changes in playing order; a linear one ramps to the next.
        struct Change {
            int tick;
            double bpm;
            bool linear;
        };
        std::vector<Change> changes;
        for (const auto& bp : order) {
            const auto& mb = s_.masterBars[size_t(bp.bar)];
            for (const auto& tc : mb.tempos)
                if (tc.bpm > 0) changes.push_back({bp.tick + int(tc.ratio * mb.Duration()), tc.bpm, tc.linear});
        }
        auto setTempo = [&](int tick, double at) {
            double sec = q_.TickToSec(tick);
            if (tick == q_.tempo.back().tick) q_.tempo.pop_back();
            q_.tempo.push_back({tick, sec, 60.0 / (at * kTicksPerQuarter)});
        };
        for (size_t i = 0; i < changes.size(); i++) {
            const Change& c = changes[i];
            const Change* n = i + 1 < changes.size() ? &changes[i + 1] : nullptr;
            if (c.linear && n && n->tick > c.tick && n->bpm != c.bpm) {
                const int steps = 16;
                for (int k = 0; k < steps; k++)
                    setTempo(c.tick + (n->tick - c.tick) * k / steps, c.bpm + (n->bpm - c.bpm) * (k + 0.5) / steps);
            } else {
                setTempo(c.tick, c.bpm);
            }
        }
        for (const auto& bp : order) {
            Play p;
            p.bar = bp.bar;
            p.occurrence = bp.occurrence;
            p.tick = bp.tick;
            p.ticks = s_.masterBars[size_t(bp.bar)].Duration();
            p.sec = q_.TickToSec(p.tick);
            p.endSec = q_.TickToSec(p.tick + p.ticks);
            q_.plays.push_back(p);
        }
        endTick_ = q_.plays.empty() ? 0 : q_.plays.back().tick + q_.plays.back().ticks;
        q_.length = q_.TickToSec(endTick_);

        for (const auto& track : s_.tracks) {
            Channel ch;
            ch.channel = std::min(track.index, kClickChannel / kStringChannels - 1) * kStringChannels;
            ch.track = track.index;
            ch.program = track.program;
            ch.bank = track.bank;
            ch.drums = track.Percussion() || track.channel == 9;
            ch.volume = level(track.volume);
            ch.pan = level(track.balance);
            trackChannels_.clear();
            if (ch.drums) {
                trackChannels_.push_back(ch.channel);
            } else {
                int strings = 1;
                for (const auto& st : track.staves) strings = std::max(strings, st.Strings());
                for (int k = 1; k <= std::min(strings, kStringChannels - 1); k++) trackChannels_.push_back(ch.channel + k);
            }
            // Strings muted, and an acoustic or clean guitar's harmonics,
            // each on channels of their own.
            harmonics_ = !ch.drums && ch.program >= 24 && ch.program <= 28;
            const size_t plain = trackChannels_.size();
            if (!ch.drums) {
                for (size_t k = 0; k < plain; k++) trackChannels_.push_back(trackChannels_[k] + kTechStride);
                if (harmonics_)
                    for (size_t k = 0; k < plain; k++) trackChannels_.push_back(trackChannels_[k] + 2 * kTechStride);
            }
            for (int c : trackChannels_) {
                Channel x = ch;
                x.channel = c;
                x.kind = c / kTechStride;
                if (x.kind == kHarmonicNotes) x.program = kHarmonicsProgram, x.bank = 0;
                q_.channels.push_back(x);
            }
            for (const auto& st : track.staves) addStaff(track, st, ch);
        }
        addClicks();
        auto ord = [](const Event& a, const Event& b) {
            if (a.time != b.time) return a.time < b.time;
            auto rank = [](Event::Type t) { return t == Event::Off ? 0 : t == Event::On ? 2 : 1; };
            return rank(a.type) < rank(b.type);
        };
        std::stable_sort(q_.events.begin(), q_.events.end(), ord);
        std::stable_sort(q_.clicks.begin(), q_.clicks.end(), ord);
    }

private:
    // level turns Guitar Pro's volume or balance (0–16, or 0–127 in some
    // files) into 0–1.
    static float level(int v) { return std::clamp(v > 16 ? v / 127.0f : v / 16.0f, 0.0f, 1.0f); }

    const Beat* beatAt(const Staff& st, size_t v, Pos p) const {
        const auto& bar = st.bars[size_t(q_.plays[size_t(p.play)].bar)];
        if (v >= bar.voices.size() || p.beat >= bar.voices[v].beats.size()) return nullptr;
        return &bar.voices[v].beats[p.beat];
    }

    // next is the beat after p in the voice, on into the next play's bar;
    // grace beats are skipped.
    bool next(const Staff& st, size_t v, Pos& p) const {
        for (;;) {
            p.beat++;
            const auto& bar = st.bars[size_t(q_.plays[size_t(p.play)].bar)];
            if (v >= bar.voices.size() || p.beat >= bar.voices[v].beats.size()) {
                if (++p.play >= int(q_.plays.size())) return false;
                p.beat = size_t(-1);
                continue;
            }
            if (bar.voices[v].beats[p.beat].grace == Grace::None) return true;
        }
    }

    // graceOn is when a grace note on `string` just before the beat at p
    // sounds, in played ticks (the note before on that string must have
    // let go by then), or -1 if there's none.
    int graceOn(const Staff& st, size_t v, Pos p, int string) const {
        const auto& bar = st.bars[size_t(q_.plays[size_t(p.play)].bar)];
        if (v >= bar.voices.size()) return -1;
        const auto& beats = bar.voices[v].beats;
        int graces = 0;
        for (size_t k = p.beat; k-- > 0 && beats[k].grace != Grace::None;) graces++;
        const Beat& b = beats[p.beat];
        const int on = tickOf(p.play, b.start, b.tupletNumerator != b.tupletDenominator);
        for (int g = 0; g < graces; g++) {
            const Beat& gb = beats[p.beat - size_t(graces - g)];
            if (gb.grace != Grace::BeforeBeat) continue;
            for (const auto& n : gb.notes)
                if (n.string == string) return std::max(0, on - (graces - g) * kGraceTicks);
        }
        return -1;
    }

    // tickOf is a written tick within a play's bar in played ticks,
    // swung if the bar asks.
    int tickOf(int play, int rel, bool straight) const {
        const auto& p = q_.plays[size_t(play)];
        const auto& mb = s_.masterBars[size_t(p.bar)];
        return p.tick + (straight ? rel : SwingTick(mb.tripletFeel, rel));
    }

    void wheel(int channel, double t, double semitones) {
        Event e;
        e.time = t;
        e.type = Event::Wheel;
        e.channel = channel;
        e.wheel = std::clamp(int(std::lround(8192 + semitones / kWheelRange * 8192)), 0, 16383);
        q_.events.push_back(e);
        moved_.insert(channel);
    }

    // centre puts a channel's wheel back before a note, if something moved it.
    void centre(int channel, double t) {
        if (!moved_.count(channel)) return;
        wheel(channel, t, 0);
        moved_.erase(channel);
    }

    // chan is the channel for a note on a string.
    int chan(const Channel& ch, const Note& n) const {
        if (ch.drums) return ch.channel;
        const int c = ch.channel + std::clamp(n.string, 1, kStringChannels - 1);
        if (n.palmMute || n.dead) return c + kTechStride;
        if (harmonics_ && n.harmonic != Harmonic::None && n.harmonic != Harmonic::Pinch) return c + 2 * kTechStride;
        return c;
    }

    void expression(int channel, double t, float value) {
        Event e;
        e.time = t;
        e.type = Event::Expression;
        e.channel = channel;
        e.velocity = value;
        q_.events.push_back(e);
    }

    void note(int channel, int key, float vel, double on, double off) {
        Event e;
        e.time = on;
        e.channel = channel;
        e.key = key;
        e.velocity = std::clamp(vel, 0.05f, 1.0f);
        q_.events.push_back(e);
        e.type = Event::Off;
        e.time = std::max(off, on + 0.01);
        q_.events.push_back(e);
    }

    void addStaff(const Track& track, const Staff& st, const Channel& ch) {
        auto sec = [&](int tick) { return q_.TickToSec(tick); };
        const bool drums = ch.drums;
        moved_.clear();
        const bool first = &st == &track.staves[0];
        for (int pi = 0; pi < int(q_.plays.size()); pi++) {
            const Bar& bar = st.bars[size_t(q_.plays[size_t(pi)].bar)];
            for (size_t v = 0; v < bar.voices.size(); v++) {
                const auto& beats = bar.voices[v].beats;
                for (size_t i = 0; i < beats.size(); i++) {
                    const Beat& beat = beats[i];
                    const bool straight = beat.tupletNumerator != beat.tupletDenominator;
                    const int onTick = tickOf(pi, beat.start, straight);
                    if (first && v == 0) {
                        // Changes of instrument, volume and pan.
                        for (int c : trackChannels_) {
                            if (beat.program >= 0 && c / kTechStride != kHarmonicNotes) {
                                Event e;
                                e.time = sec(onTick);
                                e.type = Event::Program;
                                e.channel = c;
                                e.key = beat.program;
                                q_.events.push_back(e);
                            }
                            if (beat.volume >= 0 || beat.balance >= 0) {
                                Event e;
                                e.time = sec(onTick);
                                e.channel = c;
                                if (beat.volume >= 0) {
                                    e.type = Event::Volume;
                                    e.velocity = level(beat.volume);
                                    q_.events.push_back(e);
                                }
                                if (beat.balance >= 0) {
                                    e.type = Event::Pan;
                                    e.velocity = level(beat.balance);
                                    q_.events.push_back(e);
                                }
                            }
                        }
                    }
                    if (beat.grace != Grace::None || beat.IsRest()) continue;
                    // Grace notes just before this beat, a 64th each; on the
                    // beat, they push it along.
                    int graces = 0;
                    for (size_t k = i; k-- > 0 && beats[k].grace != Grace::None;) graces++;
                    int delay = 0;
                    for (int g = 0; g < graces; g++) {
                        const Beat& gb = beats[i - size_t(graces - g)];
                        int at = gb.grace == Grace::OnBeat ? onTick + g * kGraceTicks : onTick - (graces - g) * kGraceTicks;
                        if (gb.grace == Grace::OnBeat) delay = (g + 1) * kGraceTicks;
                        if (at < 0) continue;
                        for (const auto& n : gb.notes) {
                            if (!drums && (n.string < 1 || n.dead)) continue;
                            centre(chan(ch, n), sec(at));
                            int key = st.percussion ? DrumKey(n.fret) : PitchOf(st, n);
                            note(chan(ch, n), key, Velocity(n) * 0.8f, sec(at), sec(at + kGraceTicks - 2));
                        }
                    }
                    // A strum spreads the notes over up to a 32nd: down
                    // from the lowest string, up from the highest.
                    int count = 0;
                    for (const auto& n : beat.notes) count += n.string >= 1;
                    int spread = beat.brush == Stroke::None || count < 2 ? 0 : std::min(kTicksPerQuarter / 8, beat.ticks / 3);
                    for (const auto& n : beat.notes) {
                        int order = 0;
                        for (const auto& o : beat.notes)
                            if (o.string >= 1 && (beat.brush == Stroke::Up ? o.string > n.string : o.string < n.string)) order++;
                        int offset = spread ? spread * order / (count - 1) : 0;
                        addNote(st, ch, v, pi, i, beat, n, onTick + delay + offset, straight);
                    }
                }
            }
        }
        std::set<int> left = moved_;
        for (int c : left) centre(c, q_.length);
    }

    void addNote(const Staff& st, const Channel& ch, size_t v, int pi, size_t i, const Beat& beat, const Note& n, int onTick,
                 bool straight) {
        auto sec = [&](int tick) { return q_.TickToSec(tick); };
        if (n.tieDestination) return;
        if (legatoTargets_.erase(&n)) return;  // slid into: the note before sounds on
        if (!st.percussion && n.string < 1) return;
        const int barEnd = q_.plays[size_t(pi)].tick + q_.plays[size_t(pi)].ticks;
        int endTick = tickOf(pi, beat.start + beat.ticks, straight);
        const int c = chan(ch, n);
        // Follow ties forward, through the plays; each tied note's span is
        // kept for its own bend.
        struct Span {
            const Note* note;
            const Beat* beat;
            int from, to;  // played ticks
        };
        std::vector<Span> spans{{&n, &beat, onTick, endTick}};
        Pos p{pi, i};
        while (!st.percussion) {
            Pos q = p;
            if (!next(st, v, q)) break;
            const Beat* nb = beatAt(st, v, q);
            const Note* tied = nullptr;
            for (const auto& nn : nb->notes)
                if (nn.tieDestination && nn.string == n.string) tied = &nn;
            if (!tied) break;
            p = q;
            bool st2 = nb->tupletNumerator != nb->tupletDenominator;
            int from = tickOf(q.play, nb->start, st2);
            endTick = tickOf(q.play, nb->start + nb->ticks, st2);
            spans.push_back({tied, nb, from, endTick});
        }
        int dur = endTick - onTick;
        float vel = Velocity(n);
        if (beat.fadeIn && !st.percussion) {
            // A volume swell over the note's first beat.
            double a = sec(onTick), b = sec(std::max(onTick + 1, tickOf(pi, beat.start + beat.ticks, straight)));
            for (int k = 0; k <= 8; k++) expression(c, a + (b - a) * k / 8.0, float(k) / 8);
        }
        if (n.dead) {
            dur = std::min(dur, 60);
            vel *= 0.6f;
        }
        if (n.palmMute) dur = std::max(60, dur * 2 / 3);
        if (n.staccato) dur = std::max(60, dur / 2);
        if (n.letRing) dur = std::max(dur, std::min(dur * 3, barEnd + kTicksPerQuarter * 2 - onTick));
        int offTick = std::min(onTick + dur, endTick_);
        const double tOn = sec(onTick), tOff = sec(offTick);
        const int key = st.percussion ? DrumKey(n.fret) : PitchOf(st, n);
        if (!st.percussion) centre(c, tOn);
        double extendTo = tOff;  // a legato slide carries the note on
        Pos held = p;            // the last beat it sounds through
        double cap = 1e18;       // when the next note on the string starts, if before the beat
        // Bends, whammy, slides and vibrato move this channel's pitch wheel:
        // each is a curve over time, summed and sent as one stream, so a
        // whammy dive with vibrato wobbles around the dive, not around zero.
        if (!st.percussion && !n.dead) {
            const double len = tOff - tOn;
            struct Key {
                double t, v;  // seconds, semitones
            };
            std::vector<std::vector<Key>> curves;
            struct Wobble {
                double from, to, depth;
            };
            std::vector<Wobble> wobbles;
            // A bend or whammy shape (offsets 0–60, quarter tones) over t0–t1.
            auto shape = [&](const std::vector<BendPoint>& pts, double t0, double t1, std::vector<Key>& out) {
                for (const auto& bp : pts) out.push_back({t0 + (t1 - t0) * std::clamp(bp.offset, 0, 60) / 60.0 * 0.98, bp.value / 2.0});
            };
            // Each note of a tie chain bends, and each beat dips the bar,
            // over its own span; one without holds where the last left off.
            // But a bend on the first note only (as Guitar Pro 3 to 5 write
            // it) is over the whole chain: tied on, the string stays bent.
            auto bends_ = [](const Note* m) {
                bool has = false;
                for (const auto& bp : m->bend) has |= bp.value != 0;
                return has && m->bend.size() >= 2;
            };
            bool firstOnly = spans.size() > 1 && bends_(spans.front().note);
            for (size_t k = 1; k < spans.size() && firstOnly; k++) firstOnly = spans[k].note->bend.empty();
            std::vector<Key> bends, whammies;
            if (firstOnly) {
                double a = sec(spans.front().from), b = sec(std::min(spans.back().to, offTick));
                if (b > a) shape(n.bend, a, b, bends);
            }
            for (const auto& sp : spans) {
                double a = sec(sp.from), b = sec(std::min(sp.to, offTick));
                if (b <= a) continue;
                if (!firstOnly && bends_(sp.note)) shape(sp.note->bend, a, b, bends);
                if (sp.beat->whammy.size() >= 2) shape(sp.beat->whammy, a, b, whammies);
                // Vibrato on the first note goes on through the notes tied
                // to it (Guitar Pro 5 marks only the first).
                if (sp.note->vibrato || n.vibrato || sp.beat->whammyVibrato) {
                    const bool first = &sp == &spans.front();
                    const double depth = sp.beat->whammyVibrato ? 0.45 : 0.3;
                    if (!first && !wobbles.empty() && wobbles.back().depth == depth && wobbles.back().to >= a - 0.03)
                        wobbles.back().to = b - 0.02;  // one wobble on, not restarted at each tie
                    else
                        wobbles.push_back({first ? a + (b - a) * 0.2 : a, b - 0.02, depth});
                }
            }
            if (!bends.empty()) curves.push_back(bends);
            if (!whammies.empty()) curves.push_back(whammies);
            // Slides off the end. Of a tie chain it's the last note that
            // carries the slide, over its own span (Guitar Pro puts it
            // there); one on the first note only is over the whole.
            const Note* slider = &n;
            double s0 = tOn, s1 = tOff;
            if (spans.size() > 1 && spans.back().note->slideOut != Slide::None) {
                slider = spans.back().note;
                s0 = sec(spans.back().from), s1 = sec(std::min(spans.back().to, offTick));
            }
            auto glides = [](Slide sl) { return sl == Slide::Shift || sl == Slide::Legato; };
            auto slidesOff = [](Slide sl) {
                return sl == Slide::OutDown || sl == Slide::OutUp || sl == Slide::PickDown || sl == Slide::PickUp;
            };
            auto slideOff = [&](Slide sl, double a, double b) {
                double d = sl == Slide::OutUp || sl == Slide::PickUp ? 5 : -5;
                curves.push_back({{a + (b - a) * 0.6, 0}, {a + (b - a) * 0.98, d}});
            };
            // nextOn is the next note played on this string after `from`.
            auto nextOn = [&](Pos from, Pos& at) -> const Note* {
                for (Pos r = from; next(st, v, r);) {
                    const Beat* nb = beatAt(st, v, r);
                    for (const auto& nn : nb->notes)
                        if (nn.string == n.string) {
                            at = r;
                            return &nn;
                        }
                    if (!nb->notes.empty()) break;
                }
                return nullptr;
            };
            if (bends.empty() && whammies.empty() && glides(slider->slideOut)) {
                // Glide to the next note on this string. A legato slide
                // isn't picked again: this note sounds on through the one
                // it slides to, what's tied to that, and on through the
                // slides from there (1 slid to 2, tied, slid to 9, to 7).
                Pos at = p;
                Slide how = slider->slideOut;
                double g0 = s0, g1 = s1, from = 0;  // from: semitones glided so far
                for (int hop = 0; hop < 32; hop++) {
                    Pos q;
                    const Note* target = nextOn(at, q);
                    if (!target) break;
                    const double d = PitchOf(st, *target) - key;
                    curves.push_back({{g0 + (g1 - g0) * 0.6, 0}, {g0 + (g1 - g0) * 0.98, d - from}});
                    if (how != Slide::Legato || std::fabs(d) > kWheelRange || target->tieDestination) break;
                    from = d;
                    const Beat* nb = beatAt(st, v, q);
                    bool st2 = nb->tupletNumerator != nb->tupletDenominator;
                    const double arrive = sec(tickOf(q.play, nb->start, st2));
                    const double own = sec(std::min(tickOf(q.play, nb->start + nb->ticks, st2), endTick_));
                    // ...and through whatever's tied to it, with the vibrato
                    // it has (it's never picked, so this is where it's played).
                    double lastFrom = arrive, to = own;
                    const Note* last = target;
                    Pos lp = q;
                    bool vib = target->vibrato;
                    for (Pos r = q; next(st, v, r);) {
                        const Beat* tb = beatAt(st, v, r);
                        const Note* tied = nullptr;
                        for (const auto& nn : tb->notes)
                            if (nn.tieDestination && nn.string == target->string) tied = &nn;
                        if (!tied) break;
                        bool st3 = tb->tupletNumerator != tb->tupletDenominator;
                        lastFrom = sec(tickOf(r.play, tb->start, st3));
                        to = sec(std::min(tickOf(r.play, tb->start + tb->ticks, st3), endTick_));
                        last = tied, lp = r;
                        vib |= tied->vibrato;
                    }
                    extendTo = std::max(extendTo, to);
                    if (vib && to - arrive > 0.15) wobbles.push_back({arrive + (own - arrive) * 0.2, to - 0.02, 0.3});
                    legatoTargets_.insert(target);
                    held = lp;
                    // Does it slide on?
                    const Note* next = last->slideOut != Slide::None ? last : target;
                    g0 = next == last ? lastFrom : arrive, g1 = to;
                    if (glides(next->slideOut)) {
                        how = next->slideOut;
                        at = lp;
                        continue;
                    }
                    if (slidesOff(next->slideOut)) slideOff(next->slideOut, g0, g1);
                    break;
                }
            } else if (slidesOff(slider->slideOut)) {
                slideOff(slider->slideOut, s0, s1);
            }
            if (n.slideIn == Slide::IntoFromBelow || n.slideIn == Slide::IntoFromAbove)
                curves.push_back({{tOn, n.slideIn == Slide::IntoFromBelow ? -3.0 : 3.0}, {tOn + std::min(0.08, len * 0.2), 0}});
            // A grace note on this string before the next beat starts
            // early: what's bent or slid here stops for it, or it (and the
            // note after) would be played bent.
            {
                Pos r = held;
                if (next(st, v, r)) {
                    int g = graceOn(st, v, r, n.string);
                    if (g >= 0) cap = std::max(tOn + 0.01, sec(g));
                }
                extendTo = std::min(extendTo, cap);
            }
            // Too short a note for vibrato (but not one it slides on to).
            if (len <= 0.15)
                wobbles.erase(std::remove_if(wobbles.begin(), wobbles.end(), [&](const Wobble& w) { return w.from < tOff; }),
                              wobbles.end());
            if (!curves.empty() || !wobbles.empty()) {
                // A curve is 0 before its first point (unless that's at the
                // start), straight between points, and holds after its last.
                auto at = [&](const std::vector<Key>& ks, double t) {
                    if (t < ks.front().t) return ks.front().t <= tOn + 1e-3 ? ks.front().v : 0.0;
                    for (size_t j = 0; j + 1 < ks.size(); j++)
                        if (t <= ks[j + 1].t) {
                            double span = ks[j + 1].t - ks[j].t;
                            return span <= 0 ? ks[j + 1].v : ks[j].v + (ks[j + 1].v - ks[j].v) * (t - ks[j].t) / span;
                        }
                    return ks.back().v;
                };
                const double end = std::max(tOn, std::min(extendTo, cap) - 0.005);
                double last = 1e9;
                for (double t = tOn;; t = std::min(end, t + 0.012)) {
                    double val = 0;
                    for (const auto& cv : curves) val += at(cv, t);
                    for (const auto& w : wobbles)
                        if (t >= w.from && t <= w.to) val += w.depth * std::sin((t - w.from) * 2 * kPi * 5.5);
                    if (std::fabs(val - last) > 0.01) {
                        wheel(c, t, val);
                        last = val;
                    }
                    if (t >= end) break;
                }
            }
        }
        // Trills alternate with the trilled fret; tremolo picking repeats.
        if (n.trillFret >= 0 && !st.percussion && n.trillSpeed > 0) {
            Note other = n;
            other.fret = n.trillFret;
            int otherKey = PitchOf(st, other);
            int step = kTicksPerQuarter * 4 / n.trillSpeed;
            bool alt = false;
            for (int t = onTick; t < offTick; t += step, alt = !alt)
                note(c, alt ? otherKey : key, vel, sec(t), std::min(sec(std::min(t + step, offTick)), cap) - 0.002);
            return;
        }
        if (extendTo > tOff && !beat.tremoloPicking) {
            note(c, key, vel, tOn, extendTo - 0.002);
            return;
        }
        int step = beat.tremoloPicking ? kTicksPerQuarter * 4 / beat.tremoloPicking : dur;
        if (step <= 0) step = std::max(1, dur);
        for (int t = onTick; t < onTick + dur && t < endTick_; t += step)
            note(c, key, vel, sec(t), std::min({sec(std::min(t + step, offTick)), tOff, cap}) - 0.002);
    }

    // The metronome: a click a beat, the first of each bar higher.
    void addClicks() {
        Channel click;
        click.channel = kClickChannel;
        click.drums = true;
        q_.channels.push_back(click);
        for (const auto& p : q_.plays) {
            const auto& mb = s_.masterBars[size_t(p.bar)];
            int step = kTicksPerQuarter * 4 / mb.denominator;
            // Compound time (6/8, 9/8, 12/8) clicks the dotted quarters.
            if (mb.denominator == 8 && mb.numerator % 3 == 0 && mb.numerator > 3) step *= 3;
            for (int k = 0; k * step < p.ticks; k++) {
                Event on;
                on.time = q_.TickToSec(p.tick + k * step);
                on.channel = kClickChannel;
                on.key = k == 0 ? 76 : 77;  // high and low wood blocks
                on.velocity = k == 0 ? 1.0f : 0.75f;
                q_.clicks.push_back(on);
                on.type = Event::Off;
                on.time += 0.05;
                q_.clicks.push_back(on);
            }
        }
    }

    const Score& s_;
    Sequence& q_;
    const std::vector<BarPlay>* custom_ = nullptr;
    int endTick_ = 0;
    std::set<int> moved_;            // channels whose wheel is off centre
    std::set<const Note*> legatoTargets_;  // notes slid into, not picked
    std::vector<int> trackChannels_;  // the current track's channels
    bool harmonics_ = false;          // its harmonics have channels of their own
};

}  // namespace

double Sequence::TickToSec(int tick) const {
    if (tempo.empty()) return 0;
    auto it = std::upper_bound(tempo.begin(), tempo.end(), tick, [](int t, const Segment& s) { return t < s.tick; });
    const Segment& s = it == tempo.begin() ? *it : *(it - 1);
    return s.sec + (tick - s.tick) * s.secPerTick;
}

double Sequence::SecToTick(double sec) const {
    if (tempo.empty()) return 0;
    auto it = std::upper_bound(tempo.begin(), tempo.end(), sec, [](double t, const Segment& s) { return t < s.sec; });
    const Segment& s = it == tempo.begin() ? *it : *(it - 1);
    return s.tick + (sec - s.sec) / s.secPerTick;
}

int Sequence::PlayAt(double sec) const {
    if (plays.empty()) return -1;
    auto it = std::upper_bound(plays.begin(), plays.end(), sec, [](double t, const Play& p) { return t < p.sec; });
    return it == plays.begin() ? 0 : int(it - plays.begin()) - 1;
}

double Sequence::WrittenTick(const Score& s, double sec) const {
    int p = PlayAt(sec);
    if (p < 0) return 0;
    const Play& pl = plays[size_t(p)];
    double rel = std::clamp(SecToTick(sec) - pl.tick, 0.0, double(pl.ticks));
    return s.masterBars[size_t(pl.bar)].start + rel;
}

double Sequence::SecOf(int play, int tickInBar) const {
    if (play < 0 || play >= int(plays.size())) return 0;
    return TickToSec(plays[size_t(play)].tick + tickInBar);
}

int Sequence::FirstPlayOf(int bar, int from) const {
    int n = int(plays.size());
    for (int k = 0; k < n; k++) {
        int i = (std::max(0, from) + k) % n;
        if (plays[size_t(i)].bar == bar) return i;
    }
    return -1;
}

double Sequence::BeatSecAt(const Score& s, double sec) const {
    int p = PlayAt(sec);
    if (p < 0) return 0.5;
    const auto& mb = s.masterBars[size_t(plays[size_t(p)].bar)];
    double tick = SecToTick(sec);
    return TickToSec(int(tick) + kTicksPerQuarter * 4 / mb.denominator) - TickToSec(int(tick));
}

void Sequence::BarBeats(double sec, int& beats, double& beatSec) const {
    beats = 4;
    beatSec = 0.5;
    int p = PlayAt(sec);
    if (p < 0) return;
    const Play& pl = plays[size_t(p)];
    int n = 0;
    for (const auto& e : clicks)
        if (e.type == Event::On && e.time >= pl.sec - 1e-9 && e.time < pl.endSec - 1e-9) n++;
    if (n > 0) {
        beats = n;
        beatSec = (pl.endSec - pl.sec) / n;
    }
}

double Sequence::RestSec(double sec, int count, bool bars) const {
    if (count <= 0) return 0;
    int beats = 4;
    double beatSec = 0.5;
    BarBeats(sec, beats, beatSec);
    return count * (bars ? beats : 1) * beatSec;
}

int PitchOf(const Staff& staff, const Note& n) {
    int p = staff.StringPitch(n.string) + staff.capo + n.fret;
    if (n.harmonic == Harmonic::Natural) {
        // Above the open string, by where it's touched.
        double v = n.harmonicFret > 0 ? n.harmonicFret : HarmonicValueOfFrets(n.fret);
        p = staff.StringPitch(n.string) + staff.capo + HarmonicInterval(v);
    } else if (n.harmonic != Harmonic::None) {
        // Above the fretted note, by where it's touched.
        p += HarmonicInterval(n.harmonicFret > 0 ? n.harmonicFret : 12);
    }
    return std::clamp(p, 0, 127);
}

float Velocity(const Note& n) {
    // ppp … fff, as alphaTab plays them.
    static const float dyn[] = {15, 31, 47, 63, 79, 95, 111, 127};
    float v = dyn[int(n.dynamic)] / 127.0f;
    if (n.accent == Accent::Normal) v += 0.12f;
    if (n.accent == Accent::Heavy) v += 0.2f;
    if (n.ghost) v *= 0.6f;
    if (n.hammerPullDestination) v *= 0.8f;
    return std::clamp(v, 0.05f, 1.0f);
}

Sequence BuildSequence(const Score& score, const std::vector<BarPlay>* order) {
    Sequence seq;
    Builder(score, seq, order).Build();
    return seq;
}

}  // namespace fw
