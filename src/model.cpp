#include "model.h"

#include <algorithm>
#include <cmath>

namespace fw {

int Beat::NominalTicks() const {
    int base = kTicksPerQuarter * 4 / std::max(1, duration);
    if (dots == 1) base = base * 3 / 2;
    else if (dots >= 2) base = base * 7 / 4;
    if (tupletNumerator > 0 && tupletDenominator > 0 && tupletNumerator != tupletDenominator)
        base = base * tupletDenominator / tupletNumerator;
    return base;
}

double HarmonicValueOfFrets(int frets) {
    switch (frets) {
    case 2: return 2.4;
    case 3: return 3.2;
    case 4: case 5: case 7: case 9: case 12: case 16: case 17: case 19: case 24: return frets;
    case 8: return 8.2;
    case 10: return 9.6;
    case 14: case 15: return 14.7;
    case 21: case 22: return 21.7;
    default: return 12;
    }
}

int HarmonicInterval(double v) {
    auto near = [&](double x) { return std::abs(v - x) < 0.001; };
    if (near(2.4)) return 36;
    if (near(2.7)) return 34;
    if (v < 3) return 0;
    if (v <= 3.5) return 31;
    if (v <= 4) return 28;
    if (v <= 5) return 24;
    if (v <= 6) return 34;
    if (v <= 7) return 19;
    if (v <= 8.5) return 36;
    if (v <= 9) return 28;
    if (v <= 10) return 34;
    if (v <= 11) return 0;
    if (v <= 12) return 12;
    if (v < 14) return 0;
    if (v <= 15) return 34;
    if (v <= 16) return 28;
    if (v <= 17) return 36;
    if (v <= 18) return 0;
    if (v <= 19) return 19;
    if (v <= 21) return 0;
    if (v <= 22) return 36;
    if (v <= 24) return 24;
    return 0;
}

int VoiceTicks(const Voice& v) {
    int t = 0;
    for (const auto& b : v.beats)
        if (b.grace == Grace::None && !b.empty) t += b.NominalTicks();
    return t;
}

namespace {

struct DirectionInfo {
    const char* text;
    const char* name;
};
const DirectionInfo kDirections[] = {
    {"Fine", "Fine"},
    {"\xF0\x9D\x84\x8B", "Segno"},  // 𝄋
    {"\xF0\x9D\x84\x8B\xF0\x9D\x84\x8B", "SegnoSegno"},
    {"\xF0\x9D\x84\x8C", "Coda"},  // 𝄌
    {"\xF0\x9D\x84\x8C\xF0\x9D\x84\x8C", "DoubleCoda"},
    {"D.C.", "DaCapo"},
    {"D.C. al Coda", "DaCapoAlCoda"},
    {"D.C. al Double Coda", "DaCapoAlDoubleCoda"},
    {"D.C. al Fine", "DaCapoAlFine"},
    {"D.S.", "DaSegno"},
    {"D.S. al Coda", "DaSegnoAlCoda"},
    {"D.S. al Double Coda", "DaSegnoAlDoubleCoda"},
    {"D.S. al Fine", "DaSegnoAlFine"},
    {"D.S.S.", "DaSegnoSegno"},
    {"D.S.S. al Coda", "DaSegnoSegnoAlCoda"},
    {"D.S.S. al Double Coda", "DaSegnoSegnoAlDoubleCoda"},
    {"D.S.S. al Fine", "DaSegnoSegnoAlFine"},
    {"To Coda", "DaCoda"},
    {"To Double Coda", "DaDoubleCoda"},
};

// tieOrigin finds the note a tied note continues: the last one on the
// same string in the beats before it, looking back up to three bars, as
// alphaTab does.
Note* tieOrigin(Staff& st, size_t b, size_t v, size_t i, int string) {
    for (size_t bb = b + 1; bb-- > 0 && bb + 3 >= b;) {
        if (st.bars[bb].voices.size() <= v) continue;
        auto& beats = st.bars[bb].voices[v].beats;
        size_t k = bb == b ? i : beats.size();
        while (k-- > 0)
            for (auto& n : beats[k].notes)
                if (n.string == string) return &n;
    }
    return nullptr;
}

// nextOnString finds the next note on a string after beat i, looking on
// up to three bars, as alphaTab does: where a hammer-on or pull-off goes.
Note* nextOnString(Staff& st, size_t b, size_t v, size_t i, int string) {
    for (size_t bb = b; bb < st.bars.size() && bb <= b + 3; bb++) {
        if (st.bars[bb].voices.size() <= v) continue;
        auto& beats = st.bars[bb].voices[v].beats;
        for (size_t k = bb == b ? i + 1 : 0; k < beats.size(); k++)
            for (auto& n : beats[k].notes)
                if (n.string == string) return &n;
    }
    return nullptr;
}

}  // namespace

std::vector<std::string> Syllables(const std::string& text) {
    // As alphaTab's Lyrics._parse: a state machine over the characters.
    enum { Skip, Start, Word, Comment, Dash } state = Start;
    std::vector<std::string> out;
    bool skipSpace = false;
    size_t start = 0, p = 0;
    auto add = [&](std::string t) {
        for (auto& c : t)
            if (c == '+') c = ' ';
        while (!t.empty() && t.back() == '_') t.pop_back();
        out.push_back(t);
    };
    while (p < text.size()) {
        char c = text[p];
        switch (state) {
        case Skip:
            if (c == '\n' || c == '\r' || c == '\t') break;
            if (c == ' ' && skipSpace) break;
            skipSpace = false;
            state = Start;
            continue;
        case Start:
            if (c == '[') {
                state = Comment;  // [Verse] and the like aren't sung
                break;
            }
            start = p;
            state = Word;
            continue;
        case Comment:
            if (c == ']') state = Start;
            break;
        case Word:
            if (c == '-') state = Dash;
            else if (c == '\r' || c == '\n' || c == ' ') {
                add(text.substr(start, p - start));
                state = Skip;
            }
            break;
        case Dash:
            if (c == '-') break;
            add(text.substr(start, p - start));
            skipSpace = true;
            state = Skip;
            continue;
        }
        p++;
    }
    if (state == Word && p != start) add(text.substr(start, p - start));
    return out;
}

namespace {

// spreadLyrics puts Guitar Pro 3–5's lyrics on the beats they're sung on:
// a syllable per beat with notes, from each line's bar. Words split at
// spaces and hyphens; "+" joins two syllables on one beat.
void spreadLyrics(Score& s) {
    if (s.lyricsTrack < 0 || s.lyricsTrack >= int(s.tracks.size())) return;
    Staff& st = s.tracks[size_t(s.lyricsTrack)].Main();
    for (const auto& line : s.lyrics) {
        std::vector<std::string> syl = Syllables(line.text);
        if (syl.empty()) continue;
        size_t k = 0;
        for (size_t b = size_t(std::max(0, line.startBar)); b < st.bars.size() && k < syl.size(); b++) {
            if (st.bars[b].voices.empty()) continue;
            for (auto& beat : st.bars[b].voices[0].beats) {
                if (k >= syl.size()) break;
                if (beat.IsRest() || beat.grace != Grace::None) continue;
                bool tied = !beat.notes.empty();
                for (auto& n : beat.notes) tied &= n.tieDestination;
                if (tied) continue;
                if (beat.lyric.empty()) beat.lyric = syl[k];
                k++;
            }
        }
    }
}

}  // namespace

const char* DirectionText(Direction d) { return d < Direction::Count ? kDirections[int(d)].text : ""; }
const char* DirectionName(Direction d) { return d < Direction::Count ? kDirections[int(d)].name : ""; }

void Finish(Score& score) {
    int tick = 0;
    for (size_t i = 0; i < score.masterBars.size(); i++) {
        auto& mb = score.masterBars[i];
        mb.index = int(i);
        mb.start = tick;
        tick += mb.Duration();
    }
    for (size_t t = 0; t < score.tracks.size(); t++) {
        Track& track = score.tracks[t];
        track.index = int(t);
        if (track.staves.empty()) track.staves.emplace_back();
        for (size_t si = 0; si < track.staves.size(); si++) {
            Staff& st = track.staves[si];
            st.bars.resize(score.masterBars.size());
            for (size_t b = 0; b < st.bars.size(); b++) {
                // A bar with nothing in it gets a placeholder beat, as in alphaTab.
                if (st.bars[b].voices.empty()) st.bars[b].voices.emplace_back();
                for (auto& voice : st.bars[b].voices) {
                    if (voice.beats.empty()) {
                        voice.beats.emplace_back();
                        voice.beats.back().empty = true;
                    }
                    int at = 0;
                    for (auto& beat : voice.beats) {
                        beat.start = at;
                        beat.ticks = beat.grace == Grace::None ? beat.NominalTicks() : 0;
                        at += beat.ticks;
                        if (beat.tempo > 0) {  // from any track, as alphaTab
                            auto& mb = score.masterBars[b];
                            double ratio = double(beat.start) / mb.Duration();
                            bool dup = false;
                            for (auto& tc : mb.tempos) dup |= tc.ratio == ratio && tc.bpm == beat.tempo;
                            if (!dup) mb.tempos.push_back({ratio, beat.tempo, {}});
                        }
                        for (auto& n : beat.notes) n.tieOrigin = n.hammerPullDestination = false;
                    }
                }
            }
            // Ties take their fret from the note they continue; hammer-ons
            // and pull-offs mark the note they go to.
            for (size_t b = 0; b < st.bars.size(); b++) {
                for (size_t v = 0; v < st.bars[b].voices.size(); v++) {
                    auto& beats = st.bars[b].voices[v].beats;
                    for (size_t i = 0; i < beats.size(); i++) {
                        for (auto& n : beats[i].notes) {
                            if (n.tieDestination) {
                                if (Note* o = tieOrigin(st, b, v, i, n.string)) {
                                    if (!st.percussion) n.fret = o->fret;
                                    o->tieOrigin = true;
                                } else {
                                    n.tieDestination = false;
                                }
                            }
                            if (n.hammerPullOrigin && !st.percussion) {
                                // A hammer-on or pull-off with nothing to go to is none.
                                if (Note* d = nextOnString(st, b, v, i, n.string)) d->hammerPullDestination = true;
                                else n.hammerPullOrigin = false;
                            }
                        }
                    }
                }
            }
        }
    }
    for (auto& mb : score.masterBars)
        std::stable_sort(mb.tempos.begin(), mb.tempos.end(),
                         [](const TempoChange& a, const TempoChange& b) { return a.ratio < b.ratio; });
    if (!score.lyrics.empty()) {
        spreadLyrics(score);
        score.lyrics.clear();  // they're on the beats now
    }
}

}  // namespace fw
