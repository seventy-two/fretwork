#include "layout.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "notation.h"

namespace fw {

float BarBox::XAt(int rel, int duration) const {
    if (onsets.empty()) return notesX;
    for (size_t i = 0; i < onsets.size(); i++) {
        bool lastOne = i + 1 == onsets.size();
        int next = lastOne ? duration : onsets[i + 1];
        if (lastOne || rel < next) {
            float x0 = onsetX[i], x1 = lastOne ? endX : onsetX[i + 1];
            // Before a bar's first onset (a bar starting late) the cursor
            // runs in from where the notes begin.
            if (rel < onsets[i] && i == 0 && onsets[0] > 0) {
                float t = float(rel) / float(onsets[0]);
                return notesX + std::clamp(t, 0.0f, 1.0f) * (x0 - notesX);
            }
            if (rel <= onsets[i]) return x0;
            if (next <= onsets[i]) return x0;
            float t = float(rel - onsets[i]) / float(next - onsets[i]);
            return x0 + std::clamp(t, 0.0f, 1.0f) * (x1 - x0);
        }
    }
    return onsetX.back();
}

int BarBox::OnsetAt(int rel) const {
    int found = -1;
    for (size_t i = 0; i < onsets.size(); i++)
        if (onsets[i] <= rel) found = int(i);
    return found;
}

int BarBox::NearestOnset(float x) const {
    int best = -1;
    float bd = 1e9f;
    for (size_t i = 0; i < onsetX.size(); i++) {
        float d = std::fabs(onsetX[i] - x);
        if (d < bd) {
            bd = d;
            best = int(i);
        }
    }
    return best;
}

int Layout::SystemOf(int bar) const {
    for (size_t i = 0; i < systems.size(); i++)
        if (bar >= systems[i].first && bar < systems[i].last) return int(i);
    return -1;
}

const BarBox* Layout::Box(int bar) const {
    int s = SystemOf(bar);
    if (s < 0) return nullptr;
    const auto& sys = systems[size_t(s)];
    return &sys.bars[size_t(bar - sys.first)];
}

namespace {

struct Measured {
    std::vector<int> onsets;
    std::vector<float> widths;  // per onset
    std::vector<float> graceW;  // room for grace notes before each onset
    std::vector<float> floorW;  // the least an onset can be squeezed to: its text's room
    float base = 0;  // the bar's fixed room: padding, repeats
    bool timeChange = false;
    bool keyChange = false;
};

bool showsStandard(const ViewTrack& v, const Track& t) { return v.standard || t.Main().tuning.empty() || t.Percussion(); }
bool showsTab(const ViewTrack& v, const Track& t) { return v.tab && !t.Percussion() && !t.Main().tuning.empty(); }

Measured measure(const Score& s, const LayoutOptions& o, int b) {
    const float k = o.scale;
    const auto& mb = s.masterBars[size_t(b)];
    Measured m;
    std::set<int> on;
    std::map<int, int> graces;  // onset → most grace notes before it
    bool anyStandard = false, anyTab = false;
    int maxDigits = 1;
    std::map<int, float> textW;  // onset → room its widest fret text needs
    for (const auto& vt : o.tracks) {
        if (vt.track < 0 || vt.track >= int(s.tracks.size())) continue;
        const Track& t = s.tracks[size_t(vt.track)];
        anyStandard |= showsStandard(vt, t);
        anyTab |= showsTab(vt, t);
        for (const auto& st : t.staves) {
            const Bar& bar = st.bars[size_t(b)];
            for (const auto& v : bar.voices) {
                int run = 0;
                for (const auto& beat : v.beats) {
                    if (beat.grace != Grace::None) {
                        run++;
                        continue;
                    }
                    if (!beat.empty) {
                        on.insert(beat.start);
                        if (run) graces[beat.start] = std::max(graces[beat.start], run);
                    }
                    run = 0;
                    for (const auto& n : beat.notes) {
                        maxDigits = std::max(maxDigits, n.fret >= 10 ? 2 : 1);
                        // Room for the fret as drawn: digits, and brackets
                        // round natural harmonics, ties and ghost notes.
                        if (showsTab(vt, t) && !beat.empty) {
                            bool brackets = n.harmonic == Harmonic::Natural || n.tieDestination || n.ghost;
                            float w = (n.dead ? 1 : n.fret >= 10 ? 2 : 1) * 9.5f * k + (brackets ? 11 * k : 0) + 8 * k;
                            // A trill's other fret goes small after it: twice
                            // that, as the fret stays centred.
                            if (n.trillFret >= 0) w += 2 * ((n.trillFret >= 10 ? 2 : 1) * 6.5f + 7) * k;
                            textW[beat.start] = std::max(textW[beat.start], w);
                        }
                    }
                }
            }
        }
    }
    if (on.empty()) on.insert(0);
    m.onsets.assign(on.begin(), on.end());
    // Room before an onset for its accidentals: a column each, up to three
    // (they're staggered when they'd touch).
    std::map<int, int> accidentals;
    for (const auto& vt : o.tracks) {
        if (vt.track < 0 || vt.track >= int(s.tracks.size())) continue;
        const Track& t = s.tracks[size_t(vt.track)];
        if (!showsStandard(vt, t) || t.Percussion()) continue;
        for (const auto& st : t.staves) {
            if (st.percussion || st.tuning.empty()) continue;
            const Bar& bar = st.bars[size_t(b)];
            std::vector<const Beat*> order;
            for (const auto& v : bar.voices)
                for (const auto& beat : v.beats)
                    if (beat.grace == Grace::None && !beat.notes.empty()) order.push_back(&beat);
            std::stable_sort(order.begin(), order.end(), [](const Beat* a, const Beat* z) { return a->start < z->start; });
            BarAccidentals accs(mb.keySignature);
            for (const Beat* beat : order) {
                int count = 0;
                for (const auto& n : beat->notes) {
                    if (n.string < 1) continue;
                    Spelling sp = Spell(WrittenPitch(st, st.StringPitch(n.string) + st.capo + n.fret), mb.keySignature, n.spell);
                    if (accs.Show(sp) != BarAccidentals::kNone && !n.tieDestination) count++;
                }
                accidentals[beat->start] = std::max(accidentals[beat->start], std::min(count, 3));
            }
        }
    }
    const float minW = (anyStandard ? 18 : 17) * k + (maxDigits > 1 && anyTab ? 5 * k : 0);
    for (size_t i = 0; i < m.onsets.size(); i++) {
        int next = i + 1 < m.onsets.size() ? m.onsets[i + 1] : mb.Duration();
        float q = float(std::max(1, next - m.onsets[i])) / kTicksPerQuarter;
        float w = 10 * k + 30 * k * std::pow(q, 0.62f);
        w = std::max(w, minW);
        float floor = 15 * k;
        if (auto tw = textW.find(m.onsets[i]); tw != textW.end()) floor = std::max(floor, tw->second), w = std::max(w, tw->second);
        float g = graces.count(m.onsets[i]) ? graces[m.onsets[i]] * 11 * k : 0;
        if (auto a = accidentals.find(m.onsets[i]); a != accidentals.end() && a->second > 0) g += 3 * k + 8 * k * float(a->second);
        m.widths.push_back(w + g);
        m.graceW.push_back(g);
        m.floorW.push_back(floor + g);
    }
    const MasterBar* prev = b > 0 ? &s.masterBars[size_t(b - 1)] : nullptr;
    m.timeChange = !prev || prev->numerator != mb.numerator || prev->denominator != mb.denominator;
    m.keyChange = prev && prev->keySignature != mb.keySignature;
    m.base = 10 * k + 6 * k;
    if (mb.repeatStart) m.base += 8 * k;
    if (mb.repeatCount > 0) m.base += 8 * k;
    return m;
}

// The room a clef, key and time signature take.
float clefW(float k) { return 26 * k; }
float keyW(int count, float k) { return count > 0 ? count * 7 * k + 6 * k : 0; }
float timeW(const MasterBar& mb, float k) {
    int digits = std::max(mb.numerator >= 10 ? 2 : 1, mb.denominator >= 10 ? 2 : 1);
    return (14 + 9 * (digits - 1)) * k + 10 * k;
}

struct Extents {
    int minLine = 0, maxLine = 8;
    bool bends = false, effects = false, lyrics = false;
};

// extents finds how far a row's notes reach, so rows get room for them.
Extents extents(const Score& s, const Track& t, const Staff& st, int first, int last, RowKind kind) {
    Extents e;
    for (int b = first; b < last; b++) {
        Clef clef = st.percussion ? Clef::Neutral : st.bars[size_t(b)].clef;
        int key = s.masterBars[size_t(b)].keySignature;
        for (const auto& v : st.bars[size_t(b)].voices)
            for (const auto& beat : v.beats) {
                if (!beat.lyric.empty()) e.lyrics = true;
                if (beat.tap || beat.slap || beat.pop || beat.whammyVibrato || !beat.whammy.empty() || beat.tremoloPicking ||
                    beat.brush != Stroke::None || beat.pick != Stroke::None)
                    e.effects = true;
                for (const auto& n : beat.notes) {
                    if (n.HasBend()) e.bends = true;
                    if (n.vibrato || n.palmMute || n.letRing || n.harmonic != Harmonic::None || n.trillFret >= 0 ||
                        n.accent != Accent::None || n.staccato)
                        e.effects = true;
                    if (kind == RowKind::Standard && !st.percussion && n.string >= 1) {
                        int line = StaffLine(Spell(WrittenPitch(st, st.StringPitch(n.string) + st.capo + n.fret), key, n.spell), clef);
                        e.minLine = std::min(e.minLine, line);
                        e.maxLine = std::max(e.maxLine, line);
                    }
                }
            }
    }
    (void)t;
    return e;
}

void buildRows(const Score& s, const LayoutOptions& o, System& sys) {
    const float k = o.scale;
    float y = sys.header;
    bool firstRow = true;
    for (const auto& vt : o.tracks) {
        if (vt.track < 0 || vt.track >= int(s.tracks.size())) continue;
        const Track& t = s.tracks[size_t(vt.track)];
        if (!firstRow) y += size::kTrackGap * k;
        firstRow = false;
        bool std_ = showsStandard(vt, t), tab = showsTab(vt, t);
        for (size_t si = 0; si < t.staves.size(); si++) {
            const Staff& st = t.staves[si];
            bool stdHere = std_ || st.tuning.empty();
            bool tabHere = tab && !st.tuning.empty();
            if (si > 0) y += 6 * k;
            if (stdHere) {
                Extents e = extents(s, t, st, sys.first, sys.last, RowKind::Standard);
                Row r;
                r.track = vt.track;
                r.staff = int(si);
                r.kind = RowKind::Standard;
                r.gap = size::kStaffGap * k;
                r.lines = st.percussion ? 5 : 5;
                float above = std::max(2.5f, (e.maxLine - 8) / 2.0f + 3.2f) * r.gap;
                float below = std::max(2.5f, (0 - e.minLine) / 2.0f + 3.2f) * r.gap;
                if (!tabHere && e.lyrics) below += 16 * k;
                // Above the staff: effects when there's no tab to put them on.
                if (!tabHere && (e.effects || e.bends)) above += size::kEffectLane * k;
                // The first row's bar numbers go above its effects.
                if (!tabHere && (e.effects || e.bends) && sys.rows.empty()) above += 11 * k;
                r.top = above;
                r.height = above + r.gap * 4 + below;
                r.y = y;
                y += r.height;
                sys.rows.push_back(r);
            }
            if (tabHere) {
                Extents e = extents(s, t, st, sys.first, sys.last, RowKind::Tab);
                Row r;
                r.track = vt.track;
                r.staff = int(si);
                r.kind = RowKind::Tab;
                r.gap = size::kTabGap * k;
                r.lines = st.Strings();
                float above = 6 * k;
                if (e.effects) above += size::kEffectLane * k;
                if (e.bends) above += size::kEffectLane * k * 1.6f;
                if ((e.effects || e.bends) && sys.rows.empty()) above += 11 * k;
                float below = stdHere ? 8 * k : size::kRhythmLane * k;
                if (e.lyrics) below += 16 * k;
                r.top = above;
                r.height = above + r.gap * float(r.lines - 1) + below;
                r.y = y;
                y += r.height;
                sys.rows.push_back(r);
            }
        }
    }
    sys.height = y;
}

float headerFor(const Score& s, const LayoutOptions& o, int first, int last) {
    bool section = false, tempo = first == 0, direction = false, text = false, volta = false;
    for (int b = first; b < last; b++) {
        const auto& mb = s.masterBars[size_t(b)];
        section |= mb.hasSection;
        direction |= !mb.directions.empty();
        volta |= mb.alternateEndings != 0;
        for (const auto& tc : mb.tempos) tempo |= !tc.hidden && (b > 0 || tc.ratio > 0);
        if (mb.tripletFeel != TripletFeel::None) tempo = true;
        if (!o.tracks.empty()) {
            const Track& t = s.tracks[size_t(std::clamp(o.tracks[0].track, 0, int(s.tracks.size()) - 1))];
            for (const auto& v : t.Main().bars[size_t(b)].voices)
                for (const auto& beat : v.beats) text |= !beat.text.empty() || !beat.chord.empty();
        }
    }
    int lanes = int(section) + int(tempo) + int(direction) + int(text) + int(volta);
    return (lanes * size::kHeaderLane + 14) * o.scale;  // the bar numbers' room too
}

}  // namespace

Layout LayoutScore(const Score& s, const LayoutOptions& o) {
    Layout L;
    L.scale = o.scale;
    L.tracks = o.tracks;
    const float k = o.scale;
    const int n = s.Bars();
    if (n == 0 || o.tracks.empty()) return L;
    std::vector<Measured> m;
    m.reserve(size_t(n));
    for (int b = 0; b < n; b++) m.push_back(measure(s, o, b));
    bool anyStandard = false;
    for (const auto& vt : o.tracks)
        if (vt.track >= 0 && vt.track < int(s.tracks.size())) anyStandard |= showsStandard(vt, s.tracks[size_t(vt.track)]);

    auto barWidth = [&](int b, bool startOfSystem, BarBox* box) {
        const auto& mb = s.masterBars[size_t(b)];
        float w = m[size_t(b)].base;
        float extra = 0;
        bool clef = startOfSystem;  // a clef, or TAB on a tab-only system
        int keyCount = std::abs(mb.keySignature);
        bool key = anyStandard && ((startOfSystem && keyCount > 0) || m[size_t(b)].keyChange);
        int cancel = 0;
        if (m[size_t(b)].keyChange && b > 0) {
            int old = s.masterBars[size_t(b - 1)].keySignature;
            if (mb.keySignature == 0 || (old > 0) != (mb.keySignature > 0)) cancel = std::abs(old);
        }
        if (clef) extra += clefW(k);
        if (key) extra += keyW(keyCount + cancel, k);
        bool time = m[size_t(b)].timeChange;
        if (time) extra += timeW(mb, k);
        float notes = 0;
        for (float x : m[size_t(b)].widths) notes += x;
        if (box) {
            box->bar = b;
            box->clef = clef;
            box->key = key && (keyCount + cancel) > 0;
            box->keyCount = key ? keyCount : 0;
            box->cancelCount = key ? cancel : 0;
            box->time = time;
            box->onsets = m[size_t(b)].onsets;
        }
        return std::make_pair(w + extra, notes);
    };

    const float avail = std::max(200 * k, o.width - size::kLeft * k * 2);
    std::vector<std::pair<int, int>> lines;
    if (o.horizontal) {
        lines.push_back({0, n});
    } else {
        int b = 0;
        while (b < n) {
            int start = b;
            float used = 0;
            while (b < n) {
                auto [fixed, notes] = barWidth(b, b == start, nullptr);
                if (b > start && used + fixed + notes > avail) break;
                used += fixed + notes;
                b++;
            }
            lines.push_back({start, b});
        }
    }

    float y = 0;
    for (size_t li = 0; li < lines.size(); li++) {
        System sys;
        sys.first = lines[li].first;
        sys.last = lines[li].second;
        // Stretch the notes to fill the line, but not a short last line.
        float fixedSum = 0, notesSum = 0;
        for (int b = sys.first; b < sys.last; b++) {
            auto [f, nw] = barWidth(b, b == sys.first, nullptr);
            fixedSum += f;
            notesSum += nw;
        }
        float stretch = 1;
        if (!o.horizontal && notesSum > 0) {
            float want = (avail - fixedSum) / notesSum;
            bool lastLine = li + 1 == lines.size();
            if (!lastLine || fixedSum + notesSum > avail * 0.72f) stretch = std::max(want, 0.5f);
            else stretch = std::min(std::max(want, 1.0f), 1.4f);
        }
        float x = size::kLeft * k;
        for (int b = sys.first; b < sys.last; b++) {
            BarBox box;
            auto [fixed, nw] = barWidth(b, b == sys.first, &box);
            const auto& mb = s.masterBars[size_t(b)];
            const auto& me = m[size_t(b)];
            box.x = x;
            float lead = 10 * k + (mb.repeatStart ? 8 * k : 0);
            if (box.clef) lead += clefW(k);
            if (box.key || box.keyCount) lead += keyW(box.keyCount + box.cancelCount, k);
            if (box.time) lead += timeW(mb, k);
            box.notesX = x + lead;
            float ox = box.notesX;
            for (size_t i = 0; i < me.widths.size(); i++) {
                // A bar too wide for the line is squeezed, but never so its
                // fret numbers run into each other.
                float w = std::max(me.widths[i] * stretch, me.floorW[i]);
                float g = me.graceW[i] * std::min(stretch, 1.5f);
                box.onsetW.push_back(w);
                // The note sits a little in from its room's left, after any graces.
                box.onsetX.push_back(ox + g + std::min(w - g, 16 * k) * 0.5f);
                ox += w;
            }
            box.w = fixed + (ox - box.notesX);
            box.endX = x + box.w - (6 * k + (mb.repeatCount > 0 ? 8 * k : 0)) * 0.5f;
            x += box.w;
            sys.bars.push_back(std::move(box));
        }
        sys.width = x;
        sys.header = headerFor(s, o, sys.first, sys.last);
        buildRows(s, o, sys);
        sys.y = y;
        y += sys.height + size::kSystemGap * k;
        L.width = std::max(L.width, x + size::kLeft * k);
        L.systems.push_back(std::move(sys));
    }
    // Each bar's end leads to where the cursor starts in the next bar on the
    // same line, so it glides over the barline (and any clef, key or time
    // signature) instead of stopping there and jumping.
    for (auto& sys : L.systems)
        for (size_t i = 0; i + 1 < sys.bars.size(); i++) {
            const auto& nb = sys.bars[i + 1];
            if (nb.onsetX.empty()) continue;
            sys.bars[i].endX = nb.onsets.empty() || nb.onsets[0] == 0 ? nb.onsetX[0] : nb.notesX;
        }
    L.height = y;
    return L;
}

}  // namespace fw
