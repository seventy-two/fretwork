#include "sing.h"

#include <algorithm>
#include <cctype>
#include <cmath>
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

bool isVowel(const std::string& w, size_t i) {
    const char c = char(std::tolower(static_cast<unsigned char>(w[i])));
    if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u') return true;
    // A y after a consonant sounds as a vowel ("my", "story"); first, it doesn't ("yes").
    return c == 'y' && i > 0 && !isVowel(w, i - 1);
}

// A name to compare: lower case letters and digits only.
std::string plainName(const std::string& s) {
    std::string out;
    for (unsigned char c : s)
        if (std::isalnum(c) || c >= 0x80) out += char(std::tolower(c));
    return out;
}

bool isLetter(char c) { return std::isalpha(static_cast<unsigned char>(c)) || (static_cast<unsigned char>(c) >= 0x80); }

}  // namespace

std::string Unbracketed(const std::string& s) {
    std::string out;
    int depth = 0;
    for (char c : s) {
        if (c == '(' || c == '[') depth++;
        else if ((c == ')' || c == ']') && depth) depth--;
        else if (!depth) out += c;
    }
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
    size_t a = 0;
    while (a < out.size() && std::isspace(static_cast<unsigned char>(out[a]))) a++;
    return out.substr(a);
}

int BestLyrics(const std::vector<FoundLyrics>& found, const std::string& artist, const std::string& title, double seconds) {
    const std::string a = plainName(artist), t = plainName(title);
    int best = -1;
    double bestScore = 0;
    for (size_t i = 0; i < found.size(); i++) {
        const FoundLyrics& f = found[i];
        if (f.instrumental || f.Empty()) continue;
        const std::string ft = plainName(Unbracketed(f.title)), fa = plainName(f.artist);
        // The title must be the one looked for (give or take a subtitle).
        double score = 0;
        if (ft == t) score += 4;
        // One inside the other ("Flame of Youth", "The Flame of Youth"), if it's more than a word.
        else if (std::min(t.size(), ft.size()) >= 5 && (ft.find(t) != std::string::npos || t.find(ft) != std::string::npos)) score += 2;
        else continue;
        if (!a.empty() && fa == a) score += 3;
        else if (!a.empty() && !fa.empty() && (fa.find(a) != std::string::npos || a.find(fa) != std::string::npos)) score += 1.5;
        else if (!a.empty()) continue;
        if (!f.synced.empty()) score += 1;
        // Close to the tab's length: the same version.
        if (seconds > 0 && f.duration > 0) score += std::max(0.0, 1 - std::abs(f.duration - seconds) / 60);
        if (score > bestScore) bestScore = score, best = int(i);
    }
    return best;
}

std::vector<std::string> SplitWord(const std::string& word) {
    // The letters, and any punctuation either side kept with the ends.
    size_t a = 0, b = word.size();
    while (a < b && !isLetter(word[a])) a++;
    while (b > a && !isLetter(word[b - 1]) && word[b - 1] != '\'') b--;
    const std::string w = word.substr(a, b - a);
    if (w.size() < 3) return {word};
    // The vowel groups: where each starts and ends.
    std::vector<std::pair<size_t, size_t>> groups;
    for (size_t i = 0; i < w.size();) {
        if (!isVowel(w, i)) {
            i++;
            continue;
        }
        size_t j = i;
        while (j < w.size() && isVowel(w, j)) j++;
        groups.push_back({i, j});
        i = j;
    }
    const std::string lw = lower(w);
    auto ends = [&](const char* s) {
        const size_t n = std::char_traits<char>::length(s);
        return lw.size() >= n && lw.compare(lw.size() - n, n, s) == 0;
    };
    // A silent e at the end ("time", "fire") is no syllable of its own; a
    // consonant and "le" ("table") is. So is "-es"/"-ed" after most
    // letters ("lives", "raged"), but not after t/d or s/z/sh/ch.
    if (groups.size() > 1) {
        const auto& last = groups.back();
        const bool lone = last.second - last.first == 1;
        if (lone && ends("e") && last.first == w.size() - 1 && !(ends("le") && w.size() > 3 && !isVowel(w, w.size() - 3)))
            groups.pop_back();
        else if (lone && (ends("es") || ends("ed")) && last.first == w.size() - 2) {
            const char before = char(std::tolower(static_cast<unsigned char>(w[w.size() - 3])));
            const bool sounded = ends("ed") ? (before == 't' || before == 'd')
                                            : (before == 's' || before == 'z' || before == 'x' || ends("ches") || ends("shes") || ends("ges") || ends("ces"));
            if (!sounded) groups.pop_back();
        }
    }
    // An e before an ending or a second word ("lifetime", "lonely",
    // "hopeless", "something") is silent too.
    for (size_t g = 0; g + 1 < groups.size(); g++) {
        const auto& e = groups[g];
        if (e.second - e.first != 1 || std::tolower(static_cast<unsigned char>(w[e.first])) != 'e' || e.first < 2) continue;
        if (isVowel(w, e.first - 1) || !isVowel(w, e.first - 2)) continue;  // a vowel, a consonant, then the e
        const std::string rest = lw.substr(e.first + 1);
        bool silent = false;
        for (const char* end : {"ly", "less", "ment", "ful", "ness", "time", "thing", "one", "body", "where", "way", "day", "wise", "line", "light", "side", "work"})
            silent |= rest.compare(0, std::char_traits<char>::length(end), end) == 0;
        if (silent && g > 0) {
            // It ends the syllable before: "life", "lone".
            groups[g - 1].second = e.first + 1;
            groups.erase(groups.begin() + long(g));
            g--;
        }
    }
    if (groups.size() < 2) return {word};
    // Cut between each two groups: before a lone consonant (V-CV), after
    // the first of two or more (VC-CV), keeping pairs that sound as one
    // ("th", "ch", "sh", "ph", "wh", "ck", "ng") together.
    std::vector<size_t> cuts;
    for (size_t g = 0; g + 1 < groups.size(); g++) {
        const size_t c0 = groups[g].second, c1 = groups[g + 1].first;  // the consonants between
        size_t cut = c0;
        if (c1 - c0 == 1) cut = c0;
        else if (c1 - c0 >= 2) {
            cut = c0 + 1;
            const std::string pair = lower(w.substr(c0, 2));
            if (pair == "th" || pair == "ch" || pair == "sh" || pair == "ph" || pair == "wh") cut = c0;
            if (pair == "ck" || pair == "ng") cut = c0 + 2 <= c1 ? c0 + 2 : c1;
        }
        // A consonant and "le" at the end go together: "ta-ble".
        if (g + 2 == groups.size() && ends("le") && groups.back().first == w.size() - 1 && c1 - c0 >= 2) cut = c1 - 2;
        cut = std::clamp(cut, c0, c1);
        if (cut > 0 && cut < w.size()) cuts.push_back(cut);
    }
    std::vector<std::string> out;
    size_t from = 0;
    for (size_t c : cuts) {
        if (c <= from) continue;
        out.push_back(w.substr(from, c - from));
        from = c;
    }
    out.push_back(w.substr(from));
    out.front() = word.substr(0, a) + out.front();
    out.back() += word.substr(b);
    return out;
}

std::vector<std::string> LyricLines(const FoundLyrics& f) {
    const std::string& text = f.synced.empty() ? f.plain : f.synced;
    std::vector<std::string> out;
    size_t p = 0;
    while (p <= text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(p, e - p);
        p = e + 1;
        // Out: timings and anything else in square brackets, and backing
        // vocals in round ones.
        std::string clean;
        int square = 0, round = 0;
        for (char c : line) {
            if (c == '[') square++;
            else if (c == ']' && square) square--;
            else if (c == '(') round++;
            else if (c == ')' && round) round--;
            else if (!square && !round) clean += c == '\r' || c == '\t' ? ' ' : c;
        }
        // Tidy the spaces.
        std::string tidy;
        for (char c : clean)
            if (c != ' ' || (!tidy.empty() && tidy.back() != ' ')) tidy += c;
        while (!tidy.empty() && tidy.back() == ' ') tidy.pop_back();
        bool letters = false;
        for (char c : tidy) letters |= isLetter(c);
        if (letters) out.push_back(tidy);
        if (e == text.size()) break;
    }
    return out;
}

void SpreadLyrics(const std::vector<std::string>& lines, const std::vector<std::pair<double, double>>& notes,
                  std::vector<std::string>& lyric, std::vector<bool>& lineStart) {
    const size_t N = notes.size(), L = lines.size();
    lyric.assign(N, "");
    lineStart.assign(N, false);
    if (!N || !L) return;
    // Each line's syllables, as GP writes them: "hel-" "lo".
    std::vector<std::vector<std::string>> syl(L);
    for (size_t i = 0; i < L; i++) {
        size_t p = 0;
        const std::string& s = lines[i];
        while (p < s.size()) {
            size_t e = s.find(' ', p);
            if (e == std::string::npos) e = s.size();
            if (e > p) {
                std::vector<std::string> parts = SplitWord(s.substr(p, e - p));
                for (size_t k = 0; k + 1 < parts.size(); k++) parts[k] += "-";
                syl[i].insert(syl[i].end(), parts.begin(), parts.end());
            }
            p = e + 1;
        }
    }
    // Where a breath comes before a note: lines want to start there.
    std::vector<bool> breath(N + 1, true);
    for (size_t j = 1; j < N; j++) breath[j] = notes[j].first - notes[j - 1].second >= kBreath * 0.6;
    // cost[i][j]: least cost with lines before i placed and notes before j
    // used; how each was reached, to read the placing back.
    const double inf = 1e18;
    std::vector<std::vector<double>> cost(L + 1, std::vector<double>(N + 1, inf));
    struct Step {
        int kind = -1;  // 0 a note left out, 1 a line left out, 2 a line on notes
        size_t from = 0;
    };
    std::vector<std::vector<Step>> how(L + 1, std::vector<Step>(N + 1));
    cost[0][0] = 0;
    for (size_t i = 0; i <= L; i++)
        for (size_t j = 0; j <= N; j++) {
            const double c = cost[i][j];
            if (c >= inf) continue;
            if (j < N && c + 0.6 < cost[i][j + 1]) cost[i][j + 1] = c + 0.6, how[i][j + 1] = {0, j};
            if (i == L) continue;
            const double s = double(syl[i].size());
            if (c + 2 + 0.5 * s < cost[i + 1][j]) cost[i + 1][j] = c + 2 + 0.5 * s, how[i + 1][j] = {1, j};
            if (j == N || syl[i].empty()) continue;
            const size_t most = std::min(N, j + syl[i].size() * 2 + 8);
            for (size_t k = j + 1; k <= most; k++) {
                const double n = double(k - j);
                double add = n >= s ? 0.35 * (n - s) : 1.5 * (s - n);
                add += breath[j] ? 0 : 3;
                add += (k == N || breath[k]) ? 0 : 1.5;
                if (c + add < cost[i + 1][k]) cost[i + 1][k] = c + add, how[i + 1][k] = {2, j};
            }
        }
    // Back from the end, placing each line's syllables on its notes: one
    // a note, any left over holding the last; or shared out if too many.
    size_t i = L, j = N;
    while (i > 0 || j > 0) {
        const Step st = how[i][j];
        if (st.kind == 0) {
            j = st.from;
        } else if (st.kind == 1) {
            i--;
        } else if (st.kind == 2) {
            const auto& ss = syl[i - 1];
            const size_t from = st.from, n = j - from;
            lineStart[from] = true;
            for (size_t t = 0; t < ss.size(); t++) {
                const size_t at = from + (ss.size() <= n ? t : t * n / ss.size());
                std::string& l = lyric[at];
                if (!l.empty() && l.back() == '-') l.pop_back();
                else if (!l.empty()) l += ' ';
                l += ss[t];
            }
            i--;
            j = from;
        } else {
            break;  // can't happen: every cell reached has a way in
        }
    }
}

bool HasLyrics(const Track& t) {
    const bool vocal = IsVocal(t);
    for (const Staff& st : t.staves)
        for (const Bar& b : st.bars)
            for (const Voice& v : b.voices)
                for (const Beat& bt : v.beats)
                    if (!bt.notes.empty() && (!bt.lyric.empty() || (vocal && !bt.text.empty()))) return true;
    return false;
}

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

SingChart BuildSingChart(const Score& score, const Sequence& seq, int track, const FoundLyrics* found) {
    SingChart c;
    c.track = track;
    if (track < 0 || track >= int(score.tracks.size())) return c;
    const Track& tr = score.tracks[size_t(track)];
    auto sec = [&](int tick) { return seq.TickToSec(tick); };

    // Each note with what's written on it: a syllable, or a line of words.
    struct Raw {
        std::string lyric, text;
        bool lineStart = false;  // found lyrics: a line of them starts here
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
            raw.push_back({beat.lyric, beat.text, beat.lyricLine});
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

    // Lyrics found for this track, in place of its own: spread over its
    // notes a line at a time.
    const bool useFound = found && found->track == track && !found->Empty();
    if (useFound) {
        std::vector<std::pair<double, double>> times;
        for (const auto& n : c.notes) times.push_back({n.sec, n.endSec});
        std::vector<std::string> lyric;
        std::vector<bool> starts;
        SpreadLyrics(LyricLines(*found), times, lyric, starts);
        for (size_t i = 0; i < raw.size(); i++) raw[i] = {lyric[i], "", starts[i]};
        c.found = true;
    }

    bool syllables = false, marked = false;  // marked: the lyrics say where their lines start
    for (const Raw& r : raw) syllables |= !r.lyric.empty(), marked |= r.lineStart;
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
            s.lineStart = raw[i].lineStart;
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
                // Found lyrics, and Rocksmith's, come in their lines already.
                fresh = useFound || marked ? s.lineStart || (!prev.joined && chars >= 60)
                                 : gap >= kBreath || (!prev.joined && ((capital(s.text) && chars >= 10) || chars >= 60));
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

double LineLead(const SingChart& c, int line) {
    if (line < 0 || line >= int(c.lines.size())) return 0;
    const double at = c.lines[size_t(line)].sec;
    // The bar starts up to the line's, the last two before its own.
    std::vector<double> starts;
    for (const auto& b : c.bars)
        if (b.barStart && b.sec <= at + 1e-6) starts.push_back(b.sec);
    if (starts.empty()) return at;
    return starts[starts.size() >= 3 ? starts.size() - 3 : 0];
}

}  // namespace fw
