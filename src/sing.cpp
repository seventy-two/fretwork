#include "sing.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace fw {

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool hasWord(const std::string& name, std::initializer_list<const char*> words) {
    for (const char* w : words)
        if (name.find(w) != std::string::npos) return true;
    return false;
}

// A gap this long between notes (in seconds) ends a syllable's run and a
// line of lyrics.
constexpr double kBreath = 0.6;

}  // namespace

bool IsVocal(const Track& t) {
    if (t.Percussion() || t.staves.empty()) return false;
    const std::string name = lower(t.name);
    if (hasWord(name, {"vocal", "voice", "vox", "sing", "lyric", "choir"})) return true;
    // Choir aahs, voice oohs, synth voice; the "voice" lead.
    if (t.program == 52 || t.program == 53 || t.program == 54 || t.program == 85) return true;
    // Lyrics on a single line of notes, on a track not named for an
    // instrument: a singer's name, most likely.
    if (hasWord(name, {"guitar", "gtr", "bass", "drum", "piano", "key", "organ", "synth", "lead", "rhythm", "string"})) return false;
    int sung = 0, beats = 0, chords = 0;
    for (const Staff& st : t.staves)
        for (const Bar& b : st.bars)
            for (const Voice& v : b.voices)
                for (const Beat& bt : v.beats) {
                    if (bt.notes.empty()) continue;
                    beats++;
                    chords += bt.notes.size() > 1;
                    sung += !bt.lyric.empty();
                }
    return sung >= 16 && chords * 10 <= beats;
}

SingChart BuildSingChart(const Score& score, const Sequence& seq, int track) {
    SingChart c;
    c.track = track;
    if (track < 0 || track >= int(score.tracks.size())) return c;
    const Track& tr = score.tracks[size_t(track)];
    auto sec = [&](int tick) { return seq.TickToSec(tick); };

    // Each note with what's written on it: a syllable, or a line of words.
    struct Raw {
        std::string lyric, text;
    };
    std::vector<Raw> raw;
    int held = -1;  // the note sounding, for ties
    for (const Play& play : seq.plays) {
        if (play.bar < 0 || play.bar >= int(score.masterBars.size())) continue;
        const MasterBar& mb = score.masterBars[size_t(play.bar)];
        HighwayLine bl;
        bl.sec = play.sec;
        bl.bar = play.bar;
        bl.barStart = true;
        if (mb.hasSection) bl.section = mb.section.empty() ? mb.sectionLetter : mb.section;
        c.bars.push_back(bl);
        int step = kTicksPerQuarter * 4 / std::max(1, mb.denominator);
        if (mb.denominator >= 8 && mb.numerator % 3 == 0 && mb.numerator > 3) step *= 3;
        for (int t = step; t < play.ticks; t += step) {
            HighwayLine l;
            l.sec = sec(play.tick + t);
            l.bar = play.bar;
            c.bars.push_back(l);
        }
        // The top staff's notes: a voice sings one at a time, so the
        // first voice, and of a beat with more than one note the top.
        const Staff& st = tr.Main();
        if (st.percussion || play.bar >= int(st.bars.size()) || st.bars[size_t(play.bar)].voices.empty()) continue;
        for (const Beat& beat : st.bars[size_t(play.bar)].voices[0].beats) {
            if (beat.IsRest()) continue;
            int on = play.tick + beat.start, off = on + beat.ticks;
            if (beat.grace != Grace::None) {
                const int g = kTicksPerQuarter / 8;
                on = beat.grace == Grace::OnBeat ? on : on - g;
                off = on + g;
            }
            const Note* top = nullptr;
            int pitch = -1;
            bool tied = true;
            for (const Note& n : beat.notes) {
                if (n.dead) continue;
                tied &= n.tieDestination;
                const int p = PitchOf(st, n);
                if (p > pitch) pitch = p, top = &n;
            }
            if (!top) continue;
            if (tied && held >= 0 && c.notes[size_t(held)].endSec >= sec(on) - 0.02) {
                c.notes[size_t(held)].endSec = std::max(c.notes[size_t(held)].endSec, sec(off));
                continue;
            }
            SingNote n;
            n.sec = sec(on);
            n.endSec = std::max(n.sec + 0.03, sec(off));
            n.pitch = std::clamp(pitch, 0, 127);
            n.bar = play.bar;
            held = int(c.notes.size());
            c.notes.push_back(n);
            raw.push_back({beat.lyric, beat.text});
        }
    }
    // By time, keeping what's written on each note with it.
    std::vector<size_t> order(c.notes.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return c.notes[a].sec < c.notes[b].sec; });
    {
        std::vector<SingNote> notes;
        std::vector<Raw> r;
        for (size_t i : order) notes.push_back(c.notes[i]), r.push_back(raw[i]);
        c.notes.swap(notes);
        raw.swap(r);
    }
    std::stable_sort(c.bars.begin(), c.bars.end(), [](const HighwayLine& a, const HighwayLine& b) { return a.sec < b.sec; });
    if (!c.notes.empty()) {
        c.lo = 127, c.hi = 0;
        for (const auto& n : c.notes) {
            c.lo = std::min(c.lo, n.pitch);
            c.hi = std::max(c.hi, n.pitch);
            c.longest = std::max(c.longest, n.endSec - n.sec);
        }
    }

    bool syllables = false;
    for (const Raw& r : raw) syllables |= !r.lyric.empty();
    if (syllables) {
        // A syllable on each note it's written on, lasting through the
        // notes after it that have none, up to a breath.
        for (size_t i = 0; i < c.notes.size(); i++) {
            // Trimmed: a lyric of only spaces holds a note in a word.
            std::string t = raw[i].lyric;
            while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
            size_t lead = 0;
            while (lead < t.size() && std::isspace(static_cast<unsigned char>(t[lead]))) lead++;
            t.erase(0, lead);
            if (t.empty()) {
                if (!c.syllables.empty()) {
                    SingSyllable& s = c.syllables.back();
                    if (c.notes[i].sec - s.endSec < kBreath) {
                        s.endSec = std::max(s.endSec, c.notes[i].endSec);
                        c.notes[i].syllable = int(c.syllables.size()) - 1;
                    }
                }
                continue;
            }
            SingSyllable s;
            if (!t.empty() && t.back() == '-') {
                s.joined = true;
                while (!t.empty() && t.back() == '-') t.pop_back();
            }
            s.text = t;
            s.sec = c.notes[i].sec;
            s.endSec = c.notes[i].endSec;
            c.notes[i].syllable = int(c.syllables.size());
            c.syllables.push_back(s);
        }
        // Lines: a new one after a breath, or at a word with a capital (as
        // lyrics start their lines), or when a line gets too long.
        auto capital = [](const std::string& w) {
            if (w.empty() || !std::isupper(static_cast<unsigned char>(w[0]))) return false;
            // "I" and "I'm" are capitals anywhere.
            return !(w == "I" || (w.size() > 1 && w[0] == 'I' && w[1] == '\''));
        };
        size_t chars = 0;
        for (size_t i = 0; i < c.syllables.size(); i++) {
            const SingSyllable& s = c.syllables[i];
            bool fresh = c.lines.empty();
            if (!fresh) {
                const SingSyllable& prev = c.syllables[i - 1];
                const double gap = s.sec - prev.endSec;
                fresh = gap >= kBreath || (!prev.joined && ((capital(s.text) && chars >= 10) || chars >= 60));
            }
            if (fresh) {
                SingLine l;
                l.first = int(i);
                l.sec = s.sec;
                c.lines.push_back(l);
                chars = 0;
            }
            SingLine& l = c.lines.back();
            l.count++;
            l.endSec = std::max(l.endSec, s.endSec);
            chars += s.text.size() + (s.joined ? 0 : 1);
        }
    } else {
        // Words written over the notes a line at a time: each lasts until
        // the next, or its notes' end at a breath.
        for (size_t i = 0; i < c.notes.size(); i++) {
            if (raw[i].text.empty()) {
                if (!c.lines.empty() && c.notes[i].sec - c.lines.back().endSec < kBreath)
                    c.lines.back().endSec = std::max(c.lines.back().endSec, c.notes[i].endSec);
                continue;
            }
            SingLine l;
            l.text = raw[i].text;
            while (!l.text.empty() && std::isspace(static_cast<unsigned char>(l.text.back()))) l.text.pop_back();
            l.sec = c.notes[i].sec;
            l.endSec = c.notes[i].endSec;
            c.lines.push_back(l);
        }
        // A word or two run straight on into the next line is the start of it.
        for (size_t i = 0; i + 1 < c.lines.size();) {
            SingLine& l = c.lines[i];
            SingLine& next = c.lines[i + 1];
            if (l.text.size() < 8 && next.sec - l.endSec < 0.3) {
                next.text = l.text + " " + next.text;
                next.sec = l.sec;
                c.lines.erase(c.lines.begin() + long(i));
            } else {
                i++;
            }
        }
    }
    // Each note's line.
    size_t li = 0;
    for (auto& n : c.notes) {
        while (li + 1 < c.lines.size() && n.sec >= c.lines[li + 1].sec - 1e-6) li++;
        if (li < c.lines.size() && n.sec >= c.lines[li].sec - 1e-6 && n.sec <= c.lines[li].endSec + 1e-6) n.line = int(li);
    }
    return c;
}

int LineAt(const SingChart& c, double sec) {
    if (c.lines.empty()) return -1;
    for (size_t i = 0; i < c.lines.size(); i++)
        if (c.lines[i].endSec > sec) return int(i);
    return int(c.lines.size()) - 1;
}

}  // namespace fw
