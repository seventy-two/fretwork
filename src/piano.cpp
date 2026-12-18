#include "piano.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>

namespace fw {

bool IsKeyboard(const Track& t) {
    if (t.Percussion() || t.staves.empty()) return false;
    // Pianos, chromatic percussion and organs; synth leads and pads.
    if (t.program <= 23 || (t.program >= 80 && t.program <= 103)) return true;
    std::string name = t.name;
    for (auto& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (const char* w : {"piano", "keyboard", "keys", "organ", "synth", "rhodes", "clav"})
        if (name.find(w) != std::string::npos) return true;
    return false;
}

void KeyRange(int lo, int hi, int& from, int& to) {
    if (hi < lo) lo = 60, hi = 60;
    from = lo - ((lo % 12) + 12) % 12;  // down to a C
    to = hi + (11 - ((hi % 12) + 12) % 12);  // up to a B
    // At least three octaves, grown evenly about the notes.
    while (to - from + 1 < 36) {
        if ((to - from + 1) / 12 % 2 == 0 || from - 12 < 21) to += 12;
        else from -= 12;
    }
    from = std::max(from, 21);  // A0
    to = std::min(to, 108);     // C8
}

KeyLayout LayoutKeys(int lo, int hi, float x, float width) {
    KeyLayout l;
    if (hi < lo) hi = lo;
    l.lo = lo;
    l.hi = hi;
    l.keys.resize(size_t(hi - lo + 1));
    int whites = 0;
    for (int p = lo; p <= hi; p++) whites += !IsBlackKey(p);
    whites = std::max(1, whites);
    l.x0 = std::round(x);
    l.x1 = std::round(x + width);
    l.white = (l.x1 - l.x0) / float(whites);
    // An even number of pixels, so a black key can sit dead centre on a join.
    l.black = std::max(2.0f, 2 * std::round(l.white * 0.29f));
    // The join before white key i.
    auto join = [&](int i) { return std::round(l.x0 + float(i) * l.white); };
    // How far each black key sits off its join, in black-key widths: C#
    // and D# lean apart, as do F# and A#; G# is centred.
    static const float nudge[12] = {0, -0.12f, 0, 0.12f, 0, 0, -0.14f, 0, 0, 0, 0.14f, 0};
    int wi = 0;
    for (int p = lo; p <= hi; p++) {
        KeySpan& k = l.keys[size_t(p - lo)];
        if (!IsBlackKey(p)) {
            k.x0 = join(wi);
            k.x1 = join(wi + 1);
            wi++;
        } else {
            k.x0 = join(wi) - l.black / 2 + std::round(nudge[((p % 12) + 12) % 12] * l.black);
            // Kept on the keyboard, should a range ever start or end on one.
            k.x0 = std::clamp(k.x0, l.x0, std::max(l.x0, l.x1 - l.black));
            k.x1 = k.x0 + l.black;
        }
    }
    return l;
}

PianoRoll BuildPianoRoll(const Score& score, const Sequence& seq, int track) {
    PianoRoll r;
    r.track = track;
    if (track < 0 || track >= int(score.tracks.size())) return r;
    const Track& tr = score.tracks[size_t(track)];
    auto sec = [&](int tick) { return seq.TickToSec(tick); };
    const int staves = int(tr.staves.size());
    std::vector<bool> used(size_t(staves), false);
    // The note sounding on each staff and pitch, for ties.
    std::map<std::pair<int, int>, size_t> held;

    for (const Play& play : seq.plays) {
        if (play.bar < 0 || play.bar >= int(score.masterBars.size())) continue;
        const MasterBar& mb = score.masterBars[size_t(play.bar)];
        HighwayLine bl;
        bl.sec = play.sec;
        bl.bar = play.bar;
        bl.barStart = true;
        if (mb.hasSection) bl.section = mb.section.empty() ? mb.sectionLetter : mb.section;
        r.lines.push_back(bl);
        int step = kTicksPerQuarter * 4 / std::max(1, mb.denominator);
        if (mb.denominator >= 8 && mb.numerator % 3 == 0 && mb.numerator > 3) step *= 3;
        for (int t = step; t < play.ticks; t += step) {
            HighwayLine l;
            l.sec = sec(play.tick + t);
            l.bar = play.bar;
            r.lines.push_back(l);
        }
        for (int s = 0; s < staves; s++) {
            const Staff& st = tr.staves[size_t(s)];
            if (st.percussion || play.bar >= int(st.bars.size())) continue;
            for (const Voice& voice : st.bars[size_t(play.bar)].voices) {
                const auto& beats = voice.beats;
                for (size_t i = 0; i < beats.size(); i++) {
                    const Beat& beat = beats[i];
                    if (beat.IsRest()) continue;
                    int on = play.tick + beat.start, off = on + beat.ticks;
                    if (beat.grace != Grace::None) {
                        // A short note before (or on) the beat it leads to.
                        const int g = kTicksPerQuarter / 8;
                        on = beat.grace == Grace::OnBeat ? on : on - g;
                        off = on + g;
                    }
                    for (const Note& n : beat.notes) {
                        if (n.dead) continue;
                        const int pitch = PitchOf(st, n);  // as it sounds, as the player has it
                        auto key = std::make_pair(s, pitch);
                        auto h = held.find(key);
                        if (n.tieDestination && h != held.end() && r.notes[h->second].endSec >= sec(on) - 0.02) {
                            r.notes[h->second].endSec = std::max(r.notes[h->second].endSec, sec(off));
                            continue;
                        }
                        PianoNote pn;
                        pn.sec = sec(on);
                        pn.endSec = std::max(pn.sec + 0.03, sec(off));
                        pn.pitch = std::clamp(pitch, 0, 127);
                        pn.hand = std::min(s, 1);
                        pn.bar = play.bar;
                        pn.velocity = Velocity(n);
                        held[key] = r.notes.size();
                        r.notes.push_back(pn);
                        used[size_t(s)] = true;
                    }
                }
            }
        }
    }
    std::stable_sort(r.notes.begin(), r.notes.end(), [](const PianoNote& a, const PianoNote& b) { return a.sec < b.sec; });
    std::stable_sort(r.lines.begin(), r.lines.end(), [](const HighwayLine& a, const HighwayLine& b) { return a.sec < b.sec; });
    int handsUsed = 0;
    for (bool u : used) handsUsed += u;
    r.hands = std::clamp(handsUsed, 1, 2);
    int lo = 128, hi = -1;
    for (const auto& n : r.notes) {
        lo = std::min(lo, n.pitch);
        hi = std::max(hi, n.pitch);
        r.longest = std::max(r.longest, n.endSec - n.sec);
    }
    KeyRange(lo, hi, r.lo, r.hi);
    return r;
}

}  // namespace fw
