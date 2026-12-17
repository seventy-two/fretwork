#include "highway.h"

#include <algorithm>
#include <cmath>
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

}  // namespace

float Perspective::Scale(double t) const {
    // Just past the hit line things carry on growing a little, then stop.
    double z = std::max(t, -0.25 * ahead) / ahead;
    return float(1.0 / (1.0 + z * depth));
}

Perspective MakePerspective(float left, float top, float width, float height, float bottom, double ahead) {
    Perspective p;
    p.ahead = ahead;
    p.depth = 3;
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

bool FretWindow(const Highway& h, double from, double to, float& lo, float& hi) {
    int a = 1 << 20, b = -1;
    auto it = std::lower_bound(h.gems.begin(), h.gems.end(), from, [](const Gem& g, double v) { return g.sec < v; });
    for (; it != h.gems.end() && it->sec <= to; ++it)
        if (it->fret > 0 && !it->dead) {
            a = std::min(a, it->fret);
            b = std::max(b, it->fret);
        }
    if (b < 0) return false;
    lo = float(a) - 1.5f;
    hi = float(b) + 0.5f;
    if (hi - lo < 5) {
        float c = (lo + hi) / 2;
        lo = c - 2.5f;
        hi = c + 2.5f;
    }
    if (lo < 0) {
        hi -= lo;
        lo = 0;
    }
    return true;
}

float LaneAcross(int string, int strings) {
    if (strings <= 0) return 0;
    return -1 + (2.0f * float(string) - 1) / float(strings);
}

Highway BuildHighway(const Score& score, const Sequence& seq, int track) {
    Highway h;
    h.track = track;
    if (track < 0 || track >= int(score.tracks.size())) return h;
    const Track& tr = score.tracks[size_t(track)];
    if (tr.Percussion() || tr.staves.empty() || tr.Main().tuning.empty()) return h;
    const Staff& st = tr.Main();
    h.strings = st.Strings();
    for (int s = 1; s <= h.strings; s++) h.tuning.push_back(st.StringPitch(s) + st.capo);

    std::map<int, size_t> last;  // the latest gem on each string, for ties, h/p and slides
    std::map<int, int> lastFret;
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
                        gem.text = textOf(n);
                        last[n.string] = h.gems.size();
                        lastFret[n.string] = n.fret;
                        h.gems.push_back(gem);
                    }
                }
                double on = sec(onTick + delay), off = sec(play.tick + beat.start + beat.ticks);
                if (!beat.chord.empty()) h.chords.push_back({on, beat.chord});
                int struck = 0;
                for (const auto& n : beat.notes)
                    if (!n.tieDestination) struck++;
                for (const auto& n : beat.notes) {
                    if (n.string < 1 || n.string > h.strings) continue;
                    auto prev = last.find(n.string);
                    if (n.tieDestination && prev != last.end()) {
                        Gem& g = h.gems[prev->second];
                        g.endSec = std::max(g.endSec, off);
                        // A bend or vibrato that starts on a tied beat
                        // still wants saying.
                        if (n.HasBend() && g.label.find("\xE2\x86\x91") == std::string::npos) {
                            int top = 0;
                            for (const auto& p : n.bend) top = std::max(top, p.value);
                            add(g.label, "\xE2\x86\x91" + amount(top));
                        }
                        if (n.vibrato && g.label.find('~') == std::string::npos) add(g.label, "~");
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
                    gem.palmMute = n.palmMute;
                    gem.harmonic = n.harmonic != Harmonic::None;
                    gem.text = textOf(n);
                    std::string& lb = gem.label;
                    if (n.hammerPullDestination) {
                        auto f = lastFret.find(n.string);
                        add(lb, f != lastFret.end() && n.fret < f->second ? "p" : "h");
                    }
                    if (n.slideIn == Slide::IntoFromBelow) add(lb, "/");
                    if (n.slideIn == Slide::IntoFromAbove) add(lb, "\\");
                    if (n.HasBend()) {
                        int top = 0;
                        for (const auto& p : n.bend) top = std::max(top, p.value);
                        bool pre = !n.bend.empty() && n.bend.front().value > 0;
                        add(lb, std::string(pre ? "pb " : "\xE2\x86\x91") + amount(top));
                    }
                    if (n.vibrato || beat.whammyVibrato) add(lb, "~");
                    if (!beat.whammy.empty()) add(lb, "w/bar");
                    if (n.harmonic != Harmonic::None && n.harmonic != Harmonic::Natural)
                        add(lb, n.harmonic == Harmonic::Artificial ? "A.H." : n.harmonic == Harmonic::Pinch ? "P.H." : n.harmonic == Harmonic::Tap ? "T.H." : "H");
                    if (n.trillFret >= 0) add(lb, "tr " + std::to_string(n.trillFret));
                    if (beat.tap) add(lb, "T");
                    if (beat.tremoloPicking) add(lb, "trem");
                    if (n.palmMute) add(lb, "PM");
                    // A slide out says which way it goes: towards the
                    // next note on the string, or off the neck.
                    if (n.slideOut == Slide::OutDown) add(lb, "\\");
                    if (n.slideOut == Slide::OutUp) add(lb, "/");
                    last[n.string] = h.gems.size();
                    lastFret[n.string] = n.fret;
                    h.gems.push_back(gem);
                    if (n.slideOut == Slide::Shift || n.slideOut == Slide::Legato) h.gems.back().label += "\x01";  // resolved below
                }
            }
        }
    }

    std::stable_sort(h.gems.begin(), h.gems.end(), [](const Gem& a, const Gem& b) { return a.sec < b.sec; });
    // Slides to the next note: / up, \ down.
    for (size_t i = 0; i < h.gems.size(); i++) {
        Gem& g = h.gems[i];
        size_t mark = g.label.find('\x01');
        if (mark == std::string::npos) continue;
        g.label.erase(mark, 1);
        const char* dir = "/";
        for (size_t j = i + 1; j < h.gems.size(); j++)
            if (h.gems[j].string == g.string) {
                if (h.gems[j].fret < g.fret) dir = "\\";
                break;
            }
        add(g.label, dir);
    }
    for (const auto& g : h.gems) h.longest = std::max(h.longest, g.endSec - g.sec);
    std::stable_sort(h.lines.begin(), h.lines.end(), [](const HighwayLine& a, const HighwayLine& b) { return a.sec < b.sec; });
    std::stable_sort(h.chords.begin(), h.chords.end(), [](const HighwayChord& a, const HighwayChord& b) { return a.sec < b.sec; });
    return h;
}

}  // namespace fw
