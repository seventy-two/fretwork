#include "scoreview.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>

#include "fx.h"
#include "notation.h"

namespace fw {
namespace {

constexpr float kPi = 3.14159265f;
// Bravura's line height is 4.024 em; an em is four staff spaces.
constexpr float kMusicPerGap = 4 * 4.024f;

namespace glyph {
constexpr unsigned GClef = 0xE050, FClef = 0xE062, PercClef = 0xE069;
constexpr unsigned TimeDigit0 = 0xE080;
constexpr unsigned HeadWhole = 0xE0A2, HeadHalf = 0xE0A3, HeadBlack = 0xE0A4, HeadX = 0xE0A9, HeadCircleX = 0xE0B3,
                   HeadDiamond = 0xE0DB;
constexpr unsigned Dot = 0xE1E7;
constexpr unsigned FlagUp8 = 0xE240;
constexpr unsigned Flat = 0xE260, Natural = 0xE261, Sharp = 0xE262, DoubleSharp = 0xE263, DoubleFlat = 0xE264;
constexpr unsigned RestWhole = 0xE4E3;
constexpr unsigned Segno = 0xE047, Coda = 0xE048;
constexpr unsigned Fermata = 0xE4C0;
constexpr unsigned AccentAbove = 0xE4A0, StaccatoAbove = 0xE4A2, MarcatoAbove = 0xE4AC;
constexpr unsigned QuarterNoteUp = 0xE1D5, EighthNoteUp = 0xE1D7;
constexpr unsigned DownBow = 0xE610, UpBow = 0xE612;
constexpr unsigned Trill = 0xE566;
constexpr unsigned Tremolo1 = 0xE220;
}  // namespace glyph

std::string utf8(unsigned cp) {
    std::string s;
    if (cp < 0x80) s += char(cp);
    else if (cp < 0x800) {
        s += char(0xC0 | cp >> 6);
        s += char(0x80 | (cp & 0x3F));
    } else {
        s += char(0xE0 | cp >> 12);
        s += char(0x80 | (cp >> 6 & 0x3F));
        s += char(0x80 | (cp & 0x3F));
    }
    return s;
}

int beamsFor(int duration) {
    int n = 0;
    for (int d = duration; d > 4; d /= 2) n++;
    return n;
}

std::string fretText(const Note& n) {
    std::string f = std::to_string(n.fret);
    if (n.dead) return "x";
    // Natural harmonics in angle brackets as Guitar Pro; the others are
    // named above the staff (A.H., S.H. …), so the fret stays plain.
    if (n.harmonic == Harmonic::Natural) return "<" + f + ">";
    if (n.tieDestination || n.ghost) return "(" + f + ")";
    return f;
}

std::string bendText(int quarterTones) {
    switch (quarterTones) {
    case 1: return "\xC2\xBC";  // ¼
    case 2: return "\xC2\xBD";  // ½
    case 3: return "\xC2\xBE";  // ¾
    case 4: return "full";
    case 6: return "1\xC2\xBD";
    case 8: return "2";
    }
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%g", quarterTones / 4.0);
    return buf;
}

const Note* noteOnString(const Beat& b, int string) {
    for (const auto& n : b.notes)
        if (n.string == string) return &n;
    return nullptr;
}

// Drums on a five-line staff: where each sound goes and its notehead, as
// Guitar Pro writes them.
struct DrumPlace {
    int line;
    unsigned head;
};
DrumPlace drumPlace(int key) {
    switch (key) {
    case 35: case 36: return {1, glyph::HeadBlack};       // kick
    case 37: return {5, glyph::HeadX};                     // side stick
    case 38: case 40: return {5, glyph::HeadBlack};       // snare
    case 39: return {5, glyph::HeadX};                     // clap
    case 41: return {2, glyph::HeadBlack};                 // low floor tom
    case 43: return {3, glyph::HeadBlack};                 // high floor tom
    case 45: return {4, glyph::HeadBlack};                 // low tom
    case 47: return {6, glyph::HeadBlack};                 // low-mid tom
    case 48: return {7, glyph::HeadBlack};                 // hi-mid tom
    case 50: return {8, glyph::HeadBlack};                 // high tom
    case 42: return {9, glyph::HeadX};                     // closed hi-hat
    case 44: return {-1, glyph::HeadX};                    // pedal hi-hat
    case 46: return {9, glyph::HeadCircleX};               // open hi-hat
    case 49: case 57: return {10, glyph::HeadX};          // crash
    case 51: case 59: return {8, glyph::HeadX};           // ride
    case 53: return {8, glyph::HeadDiamond};               // ride bell
    case 55: return {10, glyph::HeadCircleX};              // splash
    case 52: return {11, glyph::HeadX};                    // china
    case 54: return {7, glyph::HeadX};                     // tambourine
    case 56: return {7, glyph::HeadDiamond};               // cowbell
    }
    return {5, glyph::HeadBlack};
}

class Painter {
public:
    Painter(ImDrawList* dl, ImVec2 o, const Score& s, const Layout& L, const System& sys, const ViewStyle& st,
            const ViewState& vs)
        : dl_(dl), o_(o), s_(s), L_(L), sys_(sys), st_(st), vs_(vs), k_(st.scale) {}

    void Draw() {
        header();
        for (size_t r = 0; r < sys_.rows.size(); r++) row(sys_.rows[r], r);
        systemBrackets();
        selection();  // over the notes, so it tints the fret numbers' boxes too
        cursor();
    }

private:
    // --- primitives ---
    ImVec2 at(float x, float y) const { return ImVec2(o_.x + x, o_.y + y); }

    void glyphAt(unsigned cp, float x, float y, float gap, ImU32 col, float scale = 1, bool centre = false) {
        if (!st_.music) return;
        float size = kMusicPerGap * gap * scale;
        std::string g = utf8(cp);
        float w = 0;
        if (centre) w = st_.music->CalcTextSizeA(size, 1e9f, 0, g.c_str()).x;
        dl_->AddText(st_.music, size, at(x - w / 2, y - size / 2), col, g.c_str());
    }
    float glyphW(unsigned cp, float gap, float scale = 1) {
        if (!st_.music) return gap;
        std::string g = utf8(cp);
        return st_.music->CalcTextSizeA(kMusicPerGap * gap * scale, 1e9f, 0, g.c_str()).x;
    }

    ImVec2 text(ImFont* f, float sz, float x, float y, ImU32 col, const std::string& s, int align = 0, bool box = false,
                float boxH = 0) {
        // align: 0 centre, −1 left, 1 right; y is the text's middle.
        ImVec2 ts = f->CalcTextSizeA(sz, 1e9f, 0, s.c_str());
        float px = align == 0 ? x - ts.x / 2 : align < 0 ? x : x - ts.x;
        ImVec2 p(std::round(px), std::round(y - ts.y / 2));
        if (box) dl_->AddRectFilled(at(p.x - 1.5f * k_, y - boxH), at(p.x + ts.x + 1.5f * k_, y + boxH), st_.bg);
        dl_->AddText(f, sz, at(p.x, p.y), col, s.c_str());
        return ts;
    }

    float barStartX(const BarBox& b) const { return b.x; }
    float barEndX(const BarBox& b) const { return b.x + b.w; }
    float beatX(const BarBox& b, const Beat& beat) const {
        int on = b.OnsetAt(beat.start);
        return on >= 0 ? b.onsetX[size_t(on)] : b.notesX;
    }

    // --- the selection, behind everything ---
    void selection() {
        if (!vs_.hasSelection) return;
        for (const auto& b : sys_.bars) {
            const auto& mb = s_.masterBars[size_t(b.bar)];
            int a0 = std::max(vs_.selFrom, mb.start), z0 = std::min(vs_.selTo, mb.start + mb.Duration());
            if (a0 >= z0) continue;
            float x0 = a0 == mb.start ? b.x : b.XAt(a0 - mb.start, mb.Duration()) - 8 * k_;
            float x1 = z0 == mb.start + mb.Duration() ? b.x + b.w : b.XAt(z0 - mb.start, mb.Duration()) - 8 * k_;
            float y0 = sys_.rows.empty() ? 0 : sys_.rows.front().y + sys_.rows.front().top - 10 * k_;
            float y1 = sys_.rows.empty() ? sys_.height : sys_.rows.back().y + sys_.rows.back().Bottom() + 10 * k_;
            // A wash, a touch deeper towards the foot, with a hairline
            // along its top and bottom.
            const float w = std::max(1.0f, std::round(k_));
            ImVec2 a = at(std::round(x0), std::round(y0)), z = at(std::round(x1), std::round(y1));
            fx::VGradient(dl_, a, z, fx::Fade(st_.select, 0.8f), st_.select);
            const ImU32 rule = fx::Fade(st_.accent, 0.3f), edge = fx::Fade(st_.accent, 0.85f);
            dl_->AddRectFilled(a, ImVec2(z.x, a.y + w), rule);
            dl_->AddRectFilled(ImVec2(a.x, z.y - w), z, rule);
            // Where the selection starts and where it ends: a fine line
            // with a small flag at its head pointing in, as a loop's
            // markers are drawn, and a little light inside it.
            const float flag = std::round(7 * k_), reach = 12 * k_;
            const ImU32 lit = fx::Fade(st_.accent, 0.16f), none = st_.accent & ~IM_COL32_A_MASK;
            if (a0 == vs_.selFrom) {
                fx::HGradient(dl_, a, ImVec2(std::min(a.x + reach, z.x), z.y), lit, none);
                dl_->AddRectFilled(a, ImVec2(a.x + w, z.y), edge);
                dl_->AddTriangleFilled(a, ImVec2(a.x + flag, a.y), ImVec2(a.x, a.y + flag), edge);
            }
            if (z0 == vs_.selTo) {
                fx::HGradient(dl_, ImVec2(std::max(z.x - reach, a.x), a.y), z, none, lit);
                dl_->AddRectFilled(ImVec2(z.x - w, a.y), z, edge);
                dl_->AddTriangleFilled(ImVec2(z.x, a.y), ImVec2(z.x, a.y + flag), ImVec2(z.x - flag, a.y), edge);
            }
        }
    }

    // --- above the system: sections, tempo, jumps, text, endings ---
    void header() {
        float k = k_;
        bool section = false, tempo = sys_.first == 0, direction = false, textLane = false, volta = false;
        const Track* first = L_.tracks.empty() ? nullptr : &s_.tracks[size_t(L_.tracks[0].track)];
        for (int b = sys_.first; b < sys_.last; b++) {
            const auto& mb = s_.masterBars[size_t(b)];
            section |= mb.hasSection;
            direction |= !mb.directions.empty();
            volta |= mb.alternateEndings != 0;
            for (const auto& tc : mb.tempos) tempo |= b > 0 || tc.ratio > 0;
            if (mb.tripletFeel != TripletFeel::None) tempo = true;
            if (first)
                for (const auto& v : first->Main().bars[size_t(b)].voices)
                    for (const auto& beat : v.beats) textLane |= !beat.text.empty() || !beat.chord.empty();
        }
        float lane = size::kHeaderLane * k;
        float y = 4 * k + lane / 2;
        if (section) {
            for (const auto& b : sys_.bars) {
                const auto& mb = s_.masterBars[size_t(b.bar)];
                if (!mb.hasSection || b.x > vs_.visX1 || b.x + b.w < vs_.visX0 - 200 * k_) continue;
                float x = b.x + 2 * k;
                // A wash of the accent behind the label, fading out to
                // the right: it marks the section without boxing it in.
                {
                    float lw = mb.sectionLetter.empty() ? 0 : std::max(st_.bold->CalcTextSizeA(st_.boldSize, 1e9f, 0, mb.sectionLetter.c_str()).x + 8 * k, lane - 2 * k) + 5 * k;
                    float nw = mb.section.empty() ? 0 : st_.bold->CalcTextSizeA(st_.boldSize, 1e9f, 0, mb.section.c_str()).x;
                    float end = std::max(x + lw + nw + 12 * k, std::min(x + lw + nw + 70 * k, b.x + b.w - 4 * k));
                    ImU32 wash = fx::Fade(st_.accent, 0.10f + 0.10f * st_.glow);
                    fx::HGradient(dl_, at(x, y - lane / 2 + 1 * k), at(end, y + lane / 2 - 1 * k), wash, wash & ~IM_COL32_A_MASK);
                }
                if (!mb.sectionLetter.empty()) {
                    ImVec2 ts = st_.bold->CalcTextSizeA(st_.boldSize, 1e9f, 0, mb.sectionLetter.c_str());
                    float w = std::max(ts.x + 8 * k, lane - 2 * k);
                    // Lit from above.
                    fx::VGradient(dl_, at(x, y - lane / 2 + 1 * k), at(x + w, y + lane / 2 - 1 * k), fx::Blend(st_.accent, IM_COL32_WHITE, 0.16f),
                                  fx::Blend(st_.accent, IM_COL32_BLACK, 0.08f));
                    text(st_.bold, st_.boldSize, x + w / 2, y, st_.bg, mb.sectionLetter);
                    x += w + 5 * k;
                }
                if (!mb.section.empty()) text(st_.bold, st_.boldSize, x, y, st_.accent, mb.section, -1);
            }
            y += lane;
        }
        if (tempo) {
            double last = -1;
            if (sys_.first > 0) last = tempoBefore(sys_.first);
            for (const auto& b : sys_.bars) {
                const auto& mb = s_.masterBars[size_t(b.bar)];
                float x = b.x + 2 * k;
                for (const auto& tc : mb.tempos) {
                    if (std::fabs(tc.bpm - last) < 1e-6 && !(b.bar == 0)) continue;
                    float tx = b.XAt(int(tc.ratio * mb.Duration()), mb.Duration()) - 6 * k;
                    if (tc.ratio == 0) tx = x;
                    tx = tempoMark(tx, y, tc);
                    last = tc.bpm;
                    x = tx + 8 * k;
                }
                bool feelChange = b.bar == 0 ? mb.tripletFeel != TripletFeel::None
                                             : mb.tripletFeel != s_.masterBars[size_t(b.bar - 1)].tripletFeel;
                if (feelChange || (b.bar == sys_.first && mb.tripletFeel != TripletFeel::None && b.bar > 0 && false)) {
                    const char* name = mb.tripletFeel == TripletFeel::Eighth      ? "swing 8ths"
                                       : mb.tripletFeel == TripletFeel::Sixteenth ? "swing 16ths"
                                       : mb.tripletFeel == TripletFeel::None      ? "straight"
                                                                                  : "dotted feel";
                    text(st_.label, st_.labelSize, x, y, st_.muted, name, -1);
                }
            }
            y += lane;
        }
        if (direction) {
            for (const auto& b : sys_.bars) {
                const auto& mb = s_.masterBars[size_t(b.bar)];
                float xl = b.x + 3 * k, xr = b.x + b.w - 3 * k;
                for (Direction d : mb.directions) {
                    bool jump = IsJump(d);
                    if (d == Direction::Segno || d == Direction::SegnoSegno || d == Direction::Coda || d == Direction::DoubleCoda) {
                        unsigned g = d == Direction::Segno || d == Direction::SegnoSegno ? glyph::Segno : glyph::Coda;
                        int n = d == Direction::SegnoSegno || d == Direction::DoubleCoda ? 2 : 1;
                        for (int i = 0; i < n; i++) {
                            glyphAt(g, xl + 7 * k, y, 6 * k, st_.text, 1, true);
                            xl += 15 * k;
                        }
                    } else {
                        ImVec2 ts = text(st_.bold, st_.boldSize * 0.95f, jump ? xr : xl, y, st_.text, DirectionText(d), jump ? 1 : -1);
                        if (jump) xr -= ts.x + 6 * k;
                        else xl += ts.x + 6 * k;
                    }
                }
            }
            y += lane;
        }
        if (textLane && first) {
            for (const auto& b : sys_.bars) {
                const Bar& bar = first->Main().bars[size_t(b.bar)];
                if (bar.voices.empty() || b.x > vs_.visX1 || b.x + b.w < vs_.visX0 - 200 * k_) continue;
                float lastEnd = -1e9f;
                for (const auto& beat : bar.voices[0].beats) {
                    std::string t = !beat.chord.empty() ? beat.chord : beat.text;
                    if (!beat.chord.empty() && !beat.text.empty()) t += "  " + beat.text;
                    if (t.empty()) continue;
                    float x = std::max(beatX(b, beat) - 4 * k, lastEnd + 4 * k);
                    ImFont* f = !beat.chord.empty() ? st_.bold : st_.fret;
                    float sz = !beat.chord.empty() ? st_.boldSize : st_.fretSize * 0.92f;
                    ImVec2 ts = text(f, sz, x, y, beat.chord.empty() ? st_.muted : st_.text, t, -1);
                    lastEnd = x + ts.x;
                }
            }
            y += lane;
        }
        if (volta) {
            for (size_t i = 0; i < sys_.bars.size(); i++) {
                const auto& b = sys_.bars[i];
                const auto& mb = s_.masterBars[size_t(b.bar)];
                if (!mb.alternateEndings) continue;
                bool startsHere = b.bar == 0 || s_.masterBars[size_t(b.bar - 1)].alternateEndings != mb.alternateEndings ||
                                  i == 0;
                bool endsHere = b.bar + 1 >= s_.Bars() || s_.masterBars[size_t(b.bar + 1)].alternateEndings != mb.alternateEndings;
                // On whole pixels, so the bracket is a crisp line.
                const float w = std::max(1.0f, std::round(1.2f * k));
                ImVec2 a = at(b.x + 2 * k, y - lane / 2 + 3 * k), z = at(b.x + b.w - 3 * k, y + lane / 2);
                a.x = std::round(a.x), a.y = std::round(a.y), z.x = std::round(z.x), z.y = std::round(z.y);
                const float x0 = b.x + 2 * k;
                dl_->AddRectFilled(a, ImVec2(z.x, a.y + w), st_.text);
                if (startsHere) {
                    dl_->AddRectFilled(a, ImVec2(a.x + w, z.y), st_.text);
                    // "1.", "1. 2.", or a run as "1.–7.".
                    std::string label;
                    for (int e = 0; e < 31; e++) {
                        if (!(mb.alternateEndings & (1 << e))) continue;
                        int f = e;
                        while (f + 1 < 31 && (mb.alternateEndings & (1 << (f + 1)))) f++;
                        if (!label.empty()) label += " ";
                        label += std::to_string(e + 1) + ".";
                        if (f >= e + 2) label += "\xE2\x80\x93" + std::to_string(f + 1) + ".";
                        else if (f == e + 1) label += " " + std::to_string(f + 1) + ".";
                        e = f;
                    }
                    text(st_.bold, st_.labelSize, x0 + 5 * k, y + 1.5f * k, st_.text, label, -1);
                }
                if (endsHere && mb.repeatCount > 0) dl_->AddRectFilled(ImVec2(z.x - w, a.y), z, st_.text);
            }
            y += lane;
        }
    }

    double tempoBefore(int bar) const {
        double t = s_.tempo;
        for (int b = 0; b < bar; b++)
            for (const auto& tc : s_.masterBars[size_t(b)].tempos) t = tc.bpm;
        return t;
    }

    float tempoMark(float x, float y, const TempoChange& tc) {
        float k = k_;
        glyphAt(glyph::QuarterNoteUp, x + 4 * k, y + 4 * k, 3.6f * k, st_.text, 1, true);
        char buf[32];
        std::snprintf(buf, sizeof buf, " = %g", std::round(tc.bpm * 10) / 10);
        ImVec2 ts = text(st_.bold, st_.boldSize, x + 9 * k, y, st_.text, buf, -1);
        float end = x + 9 * k + ts.x;
        if (!tc.text.empty()) {
            ImVec2 t2 = text(st_.fret, st_.fretSize * 0.9f, end + 8 * k, y, st_.muted, tc.text, -1);
            end += 8 * k + t2.x;
        }
        return end;
    }

    // --- a row: its lines, bar lines and each bar's contents ---
    void row(const Row& r, size_t ri) {
        const Track& t = s_.tracks[size_t(r.track)];
        const Staff& st = t.staves[size_t(r.staff)];
        float top = r.y + r.top, bottom = r.y + r.Bottom();
        float left = sys_.bars.empty() ? 0 : sys_.bars.front().x, right = sys_.width;
        for (int i = 0; i < r.lines; i++) {
            float y = top + r.gap * float(i);
            dl_->AddLine(at(left, y), at(right, y), st_.line, 1);
        }
        // Track names at the start of a system, when there's more than one
        // track: a dot in the track's colour (the mixer's), then the name.
        labelW_ = 0;
        if (L_.tracks.size() > 1 && (ri == 0 || sys_.rows[ri - 1].track != r.track)) {
            std::string name = t.shortName.empty() ? t.name : t.shortName;
            if (name.size() > 24) name = name.substr(0, 24);
            const float y = r.y + 3 * k_;
            const ImU32 dot = IM_COL32(t.color >> 16 & 255, t.color >> 8 & 255, t.color & 255, 255);
            if (st_.glow >= 1) fx::Glow(dl_, at(left + 4 * k_, y), 9 * k_, 9 * k_, fx::Fade(dot, 0.3f));
            dl_->AddCircleFilled(at(left + 4 * k_, y), 2.8f * k_, dot, 12);
            ImVec2 ts = text(st_.label, st_.labelSize, left + 11 * k_, y, fx::Blend(st_.muted, st_.text, 0.45f), name, -1);
            labelW_ = 11 * k_ + ts.x + 8 * k_;
        }
        for (size_t i = 0; i < sys_.bars.size(); i++) {
            const BarBox& b = sys_.bars[i];
            if (b.x > vs_.visX1 || b.x + b.w < vs_.visX0) continue;
            barLines(r, b, top, bottom, i);
            if (r.kind == RowKind::Standard) standardBar(r, t, st, b);
            else tabBar(r, t, st, b, ri);
            // A bar that doesn't add up: a mark under the system, clear of
            // the lowest string's frets.
            if (vs_.badBars.size() > size_t(b.bar) && vs_.badBars[size_t(b.bar)] && ri + 1 == sys_.rows.size()) {
                badBar(b, std::max(r.y + r.height - 4 * k_, bottom + 12 * k_));
            }
        }
        if (vs_.showCaret && vs_.caret.track == r.track && vs_.caret.staff == r.staff) caret(r, t, st);
    }

    // badBar marks a bar whose notes don't add up to its time signature:
    // a warning line under it with a little of its colour rising from
    // it, and how much is over or missing.
    void badBar(const BarBox& b, float y) {
        const float k = k_, x0 = std::round(b.x + 3 * k), x1 = std::round(b.x + b.w - 3 * k);
        const float w = std::max(2.0f, std::round(2 * k));
        const ImU32 none = st_.warn & ~IM_COL32_A_MASK;
        fx::VGradient(dl_, at(x0, std::round(y) - 14 * k), at(x1, std::round(y)), none, fx::Fade(st_.warn, 0.16f + 0.08f * st_.glow));
        dl_->AddRectFilled(at(x0, std::round(y)), at(x1, std::round(y) + w), st_.warn);
        // The first voice shown that's out, in fractions of a whole note.
        const auto& mb = s_.masterBars[size_t(b.bar)];
        int diff = 0;
        for (const auto& vt : L_.tracks) {
            if (diff != 0 || vt.track < 0 || vt.track >= int(s_.tracks.size())) continue;
            for (const auto& st : s_.tracks[size_t(vt.track)].staves) {
                if (diff != 0 || size_t(b.bar) >= st.bars.size()) continue;
                for (const auto& v : st.bars[size_t(b.bar)].voices) {
                    bool real = false;
                    for (const auto& beat : v.beats) real |= !beat.empty;
                    if (real && diff == 0) diff = VoiceTicks(v) - mb.Duration();
                }
            }
        }
        std::string label = OutByText(diff);
        if (label.empty()) return;
        ImVec2 ts = st_.label->CalcTextSizeA(st_.labelSize, 1e9f, 0, label.c_str());
        if (ts.x + 10 * k > x1 - x0) return;
        text(st_.label, st_.labelSize, x1 - 1 * k, std::round(y) + w + 8 * k, st_.warn, label, 1);
    }

    // struck is how freshly a playing beat was struck: 1 as it starts,
    // falling to nothing over about a beat as it rings on. Nothing while
    // the song is stopped, so a still page doesn't glare.
    float struck(int bar, const Beat& beat) const {
        if (!vs_.playing || vs_.cursorTick < 0) return 0;
        const double rel = vs_.cursorTick - s_.masterBars[size_t(bar)].start - beat.start;
        const double ring = std::clamp(double(beat.ticks), 240.0, 960.0);
        return float(std::clamp(1.0 - rel / ring, 0.0, 1.0));
    }
    // hot is the colour of a playing note: the accent, nearer white the
    // more freshly it was struck (on dark grounds, where that's brighter).
    ImU32 hot(float strike) const { return st_.glow >= 1 ? fx::Blend(st_.accent, IM_COL32_WHITE, 0.6f * strike) : st_.accent; }

    // litFret draws the fret number being played: its box, a soft light
    // behind it that flares as it's struck, and the number.
    ImVec2 litFret(float x, float y, const std::string& s, float strike, float boxH) {
        ImVec2 ts = st_.fret->CalcTextSizeA(st_.fretSize, 1e9f, 0, s.c_str());
        ImVec2 p(std::round(x - ts.x / 2), std::round(y - ts.y / 2));
        dl_->AddRectFilled(at(p.x - 1.5f * k_, y - boxH), at(p.x + ts.x + 1.5f * k_, y + boxH), st_.bg);
        if (st_.glow > 0)
            fx::Glow(dl_, at(x, y), ts.x / 2 + (10 + 6 * strike) * k_, boxH * (2.3f + 0.9f * strike), fx::Fade(st_.accent, (0.3f + 0.4f * strike) * st_.glow));
        dl_->AddText(st_.fret, st_.fretSize, at(p.x, p.y), hot(strike), s.c_str());
        return ts;
    }

    void barLines(const Row& r, const BarBox& b, float top, float bottom, size_t i) {
        const auto& mb = s_.masterBars[size_t(b.bar)];
        float k = k_;
        float x0 = b.x, x1 = b.x + b.w;
        if (i == 0) dl_->AddLine(at(x0, top), at(x0, bottom), st_.line, 1);
        bool last = b.bar + 1 == s_.Bars();
        if (mb.repeatCount > 0) {
            dl_->AddRectFilled(at(x1 - 3 * k, top), at(x1, bottom), st_.text);
            dl_->AddLine(at(x1 - 6 * k, top), at(x1 - 6 * k, bottom), st_.text, 1.2f * k);
            float mid = (top + bottom) / 2, d = std::min(r.gap * 0.5f, (bottom - top) / 4);
            dl_->AddCircleFilled(at(x1 - 10 * k, mid - d), 1.8f * k, st_.text);
            dl_->AddCircleFilled(at(x1 - 10 * k, mid + d), 1.8f * k, st_.text);
            if (mb.repeatCount > 2 && &r == &sys_.rows.front())
                text(st_.label, st_.labelSize, x1 - 4 * k, top - 8 * k, st_.text, "x" + std::to_string(mb.repeatCount), 1);
        } else if (last) {
            dl_->AddRectFilled(at(x1 - 3 * k, top), at(x1, bottom), st_.text);
            dl_->AddLine(at(x1 - 6 * k, top), at(x1 - 6 * k, bottom), st_.text, 1.2f * k);
        } else if (mb.doubleBar) {
            dl_->AddLine(at(x1 - 3 * k, top), at(x1 - 3 * k, bottom), st_.line, 1.2f * k);
            dl_->AddLine(at(x1, top), at(x1, bottom), st_.line, 1.2f * k);
        } else {
            dl_->AddLine(at(x1, top), at(x1, bottom), st_.line, 1);
        }
        if (mb.repeatStart) {
            float xs = x0 + (b.clef ? 0 : 0);
            dl_->AddRectFilled(at(xs, top), at(xs + 3 * k, bottom), st_.text);
            dl_->AddLine(at(xs + 6 * k, top), at(xs + 6 * k, bottom), st_.text, 1.2f * k);
            float mid = (top + bottom) / 2, d = std::min(r.gap * 0.5f, (bottom - top) / 4);
            dl_->AddCircleFilled(at(xs + 10 * k, mid - d), 1.8f * k, st_.text);
            dl_->AddCircleFilled(at(xs + 10 * k, mid + d), 1.8f * k, st_.text);
        }
        // Bar numbers on the first row, at its top, above notes high over
        // the staff.
        // The playing bar's is lit.
        if (&r == &sys_.rows.front()) {
            const bool here = vs_.cursorTick >= mb.start && vs_.cursorTick < mb.start + mb.Duration();
            text(here ? st_.bold : st_.label, st_.labelSize * 0.95f, x0 + 2 * k + (i == 0 ? labelW_ : 0), std::min(top - 7 * k, r.y + 5 * k),
                 here ? st_.accent : st_.muted, std::to_string(b.bar + 1), -1);
        }
        if (mb.fermata && &r == &sys_.rows.front()) glyphAt(glyph::Fermata, x1 - 10 * k, top - 10 * k, 6 * k, st_.text, 1, true);
    }

    // The clef, key and time signature at a bar's start; returns the x after them.
    float barStart(const Row& r, const Staff& st, const BarBox& b, Clef clef) {
        float k = k_, g = r.gap;
        const auto& mb = s_.masterBars[size_t(b.bar)];
        float x = b.x + 8 * k + (mb.repeatStart ? 8 * k : 0);
        float top = r.y + r.top;
        auto lineY = [&](int line) { return top + g * 4 - line * g / 2; };
        if (b.clef) {
            if (clef == Clef::Bass) glyphAt(glyph::FClef, x, lineY(6), g, st_.text);
            else if (clef == Clef::Neutral) glyphAt(glyph::PercClef, x + 2 * k, lineY(4), g, st_.text);
            else glyphAt(glyph::GClef, x, lineY(2), g, st_.text);
            x += 26 * k;
        }
        if (b.key && !st.percussion) {
            int old = b.bar > 0 ? s_.masterBars[size_t(b.bar - 1)].keySignature : 0;
            if (b.cancelCount > 0)
                for (int line : KeyAccidentalLines(old, clef)) {
                    glyphAt(glyph::Natural, x, lineY(line), g, st_.text);
                    x += 7 * k;
                }
            unsigned acc = mb.keySignature > 0 ? glyph::Sharp : glyph::Flat;
            for (int line : KeyAccidentalLines(mb.keySignature, clef)) {
                glyphAt(acc, x, lineY(line), g, st_.text);
                x += 7 * k;
            }
            x += 6 * k;
        } else if (b.key) {
            x += (b.keyCount + b.cancelCount) * 7 * k + 6 * k;
        }
        if (b.time) {
            timeSignature(x, lineY(6), lineY(2), g, mb);
        }
        return x;
    }

    void timeSignature(float x, float yTop, float yBottom, float g, const MasterBar& mb) {
        auto widthOf = [&](int v) {
            float w = 0;
            for (char c : std::to_string(v)) w += glyphW(glyph::TimeDigit0 + unsigned(c - '0'), g);
            return w;
        };
        // Both numbers centred on one line, moved right as far as the wider
        // one needs.
        float centre = x + 7 * k_ + std::max(0.0f, std::max(widthOf(mb.numerator), widthOf(mb.denominator)) - glyphW(glyph::TimeDigit0, g)) / 2;
        auto digits = [&](int v, float y) {
            std::string s = std::to_string(v);
            float cx = centre - widthOf(v) / 2;
            for (char c : s) {
                unsigned cp = glyph::TimeDigit0 + unsigned(c - '0');
                glyphAt(cp, cx, y, g, st_.text);
                cx += glyphW(cp, g);
            }
        };
        digits(mb.numerator, yTop);
        digits(mb.denominator, yBottom);
    }

    // --- standard notation ---
    struct Head {
        float y;
        int line;
        unsigned glyph;
        int accidental;  // BarAccidentals::kNone or −2 … 2
        const Note* note;
        bool shifted = false;
    };
    struct Placed {
        const Beat* beat;
        float x;
        std::vector<Head> heads;
        int up;  // stem up?
    };

    void standardBar(const Row& r, const Track& t, const Staff& st, const BarBox& b) {
        const float k = k_, g = r.gap;
        const auto& mb = s_.masterBars[size_t(b.bar)];
        const Bar& bar = st.bars[size_t(b.bar)];
        Clef clef = st.percussion ? Clef::Neutral : bar.clef;
        barStart(r, st, b, clef);
        const float top = r.y + r.top;
        auto lineY = [&](int line) { return top + g * 4 - line * g / 2; };
        BarAccidentals accs(mb.keySignature);
        int voicesWithNotes = 0;
        for (const auto& v : bar.voices) {
            bool any = false;
            for (const auto& beat : v.beats) any |= !beat.IsRest();
            voicesWithNotes += any;
        }
        // Accidentals are per bar across voices; work them out in time order.
        std::vector<std::vector<Placed>> voices(bar.voices.size());
        std::vector<std::pair<int, std::pair<size_t, size_t>>> order;
        for (size_t v = 0; v < bar.voices.size(); v++)
            for (size_t i = 0; i < bar.voices[v].beats.size(); i++)
                order.push_back({bar.voices[v].beats[i].start * 4 + (bar.voices[v].beats[i].grace != Grace::None ? 0 : 1),
                                 {v, i}});
        std::stable_sort(order.begin(), order.end(), [](auto& a, auto& b2) { return a.first < b2.first; });
        std::vector<std::vector<std::vector<Head>>> heads(bar.voices.size());
        for (size_t v = 0; v < bar.voices.size(); v++) heads[v].resize(bar.voices[v].beats.size());
        for (auto& [_, vi] : order) {
            const Beat& beat = bar.voices[vi.first].beats[vi.second];
            auto& hs = heads[vi.first][vi.second];
            for (const auto& n : beat.notes) {
                Head h;
                h.note = &n;
                if (st.percussion) {
                    DrumPlace dp = drumPlace(n.fret);
                    h.line = dp.line;
                    h.glyph = dp.head;
                    h.accidental = BarAccidentals::kNone;
                } else {
                    if (n.string < 1) continue;
                    int pitch = WrittenPitch(st, st.StringPitch(n.string) + st.capo + n.fret);
                    Spelling sp = Spell(pitch, mb.keySignature, n.spell);
                    h.line = StaffLine(sp, clef);
                    h.accidental = n.tieDestination ? BarAccidentals::kNone : accs.Show(sp);
                    h.glyph = n.dead ? glyph::HeadX
                              : beat.duration <= 1 ? glyph::HeadWhole
                              : beat.duration == 2 ? glyph::HeadHalf
                                                   : glyph::HeadBlack;
                    if (n.harmonic != Harmonic::None && !n.dead) h.glyph = glyph::HeadDiamond;
                }
                h.y = lineY(h.line);
                hs.push_back(h);
            }
            std::sort(hs.begin(), hs.end(), [](const Head& a, const Head& c) { return a.line < c.line; });
        }

        for (size_t v = 0; v < bar.voices.size(); v++) {
            const auto& beats = bar.voices[v].beats;
            std::vector<Placed> placed;
            // A bar with nothing in it gets a whole-bar rest.
            if (v == 0 && beats.size() == 1 && beats[0].empty) {
                float cx = (b.notesX + b.x + b.w) / 2;
                glyphAt(glyph::RestWhole, cx, lineY(6), g, st_.muted, 1, true);
            }
            for (size_t i = 0; i < beats.size(); i++) {
                const Beat& beat = beats[i];
                if (beat.empty) continue;
                if (beat.grace != Grace::None) {
                    graceNotes(beats, i, b, heads[v][i], lineY, g);
                    continue;
                }
                Placed p;
                p.beat = &beat;
                p.x = beatX(b, beat);
                p.heads = heads[v][i];
                if (voicesWithNotes > 1) p.up = v == 0 ? 1 : 0;
                else {
                    float avg = 0;
                    for (auto& h : p.heads) avg += float(h.line);
                    avg = p.heads.empty() ? 4 : avg / float(p.heads.size());
                    p.up = st.percussion ? 1 : avg < 4 ? 1 : 0;
                }
                placed.push_back(std::move(p));
            }
            // Beam groups share a stem direction.
            groups(placed, mb, [&](size_t a, size_t z) {
                if (voicesWithNotes > 1 || st.percussion || z - a < 2) return;
                float sum = 0;
                int n = 0;
                for (size_t q = a; q < z; q++)
                    for (auto& h : placed[q].heads) {
                        sum += float(h.line);
                        n++;
                    }
                int up = n == 0 || sum / float(n) < 4 ? 1 : 0;
                for (size_t q = a; q < z; q++) placed[q].up = up;
            });

            const float headW = glyphW(glyph::HeadBlack, g);
            std::vector<float> stemEnd(placed.size(), 0);
            for (size_t i = 0; i < placed.size(); i++) {
                auto& p = placed[i];
                const Beat& beat = *p.beat;
                bool playing = playingBeat(b.bar, beat);
                const float strike = playing ? struck(b.bar, beat) : 0;
                ImU32 col = playing ? hot(strike) : st_.text;
                float x = p.x - headW / 2;
                if (beat.IsRest()) {
                    // A later voice with only rests, under another voice's
                    // notes, is clutter: left out.
                    if (v > 0 && voicesWithNotes > 0) {
                        bool anyNotes = false;
                        for (const auto& bt : bar.voices[v].beats) anyNotes |= !bt.IsRest();
                        if (!anyNotes) continue;
                    }
                    // A rest filling the bar sits in its middle.
                    float rx = placed.size() == 1 ? (b.notesX + b.x + b.w) / 2 - 4 * k : p.x;
                    rest(beat, rx, lineY, g, voicesWithNotes > 1 ? (v == 0 ? 2 : -2) : 0, col);
                    continue;
                }
                // Seconds: the upper of two adjacent notes moves to the stem's other side.
                for (size_t h = 1; h < p.heads.size(); h++)
                    if (p.heads[h].line - p.heads[h - 1].line == 1 && !p.heads[h - 1].shifted) p.heads[p.up ? h : h - 1].shifted = true;
                // Accidentals that would touch go in columns further left,
                // top note first, as engravers stagger them.
                std::vector<int> accCol(p.heads.size(), 0);
                {
                    std::vector<std::pair<int, int>> placedAcc;  // line, column
                    for (size_t hi = p.heads.size(); hi-- > 0;) {
                        if (p.heads[hi].accidental == BarAccidentals::kNone) continue;
                        int col = 0;
                        for (bool clash = true; clash && col < 4;) {
                            clash = false;
                            for (auto& [line, c] : placedAcc)
                                if (c == col && std::abs(line - p.heads[hi].line) < 6) clash = true;
                            if (clash) col++;
                        }
                        accCol[hi] = col;
                        placedAcc.push_back({p.heads[hi].line, col});
                    }
                }
                for (size_t hi = 0; hi < p.heads.size(); hi++) {
                    auto& h = p.heads[hi];
                    float hx = x + (h.shifted ? (p.up ? headW - 1 : -headW + 1) : 0);
                    ledger(hx, h.line, headW, lineY, g);
                    // A playing head has a little light behind it.
                    if (playing && st_.glow > 0 && !(h.note && h.note->ghost))
                        fx::Glow(dl_, at(hx + headW / 2, h.y), g * (1.9f + 0.7f * strike), g * (1.6f + 0.5f * strike),
                                 fx::Fade(st_.accent, (0.26f + 0.36f * strike) * st_.glow));
                    glyphAt(h.glyph, hx, h.y, g, h.note && h.note->ghost ? st_.muted : col);
                    if (h.note && h.note->ghost) {
                        text(st_.label, st_.labelSize, hx - 3 * k, h.y, st_.muted, "(", 0);
                        text(st_.label, st_.labelSize, hx + headW + 3 * k, h.y, st_.muted, ")", 0);
                    }
                    if (h.accidental != BarAccidentals::kNone) {
                        unsigned ag = h.accidental == 1 ? glyph::Sharp : h.accidental == -1 ? glyph::Flat : h.accidental == 2 ? glyph::DoubleSharp : h.accidental == -2 ? glyph::DoubleFlat : glyph::Natural;
                        // Left of the head, and of a ghost note's bracket.
                        float ax = x - glyphW(ag, g) - 2 * k - (h.note && h.note->ghost ? 5 * k : 0) - float(accCol[hi]) * 8 * k;
                        if (h.shifted && !p.up) ax -= headW - 1;
                        glyphAt(ag, ax, h.y, g, col);
                    }
                    for (int d = 0; d < beat.dots; d++) {
                        float dy = h.line % 2 == 0 ? h.y - g / 2 : h.y;
                        glyphAt(glyph::Dot, x + headW + 3 * k + d * 4 * k, dy, g, col);
                    }
                }
                // Stems.
                if (beat.duration >= 2 && !p.heads.empty()) {
                    float sx = p.up ? x + headW - 0.6f * k : x + 0.6f * k;
                    float y0 = p.up ? p.heads.front().y : p.heads.back().y;
                    float y1 = p.up ? p.heads.back().y - 3.5f * g : p.heads.front().y + 3.5f * g;
                    // Reach the middle line from far ledger lines.
                    if (p.up && y1 > lineY(4)) y1 = lineY(4);
                    if (!p.up && y1 < lineY(4)) y1 = lineY(4);
                    stemEnd[i] = y1;
                    p.x = sx;
                    (void)y0;
                }
                articulations(p, x, headW, lineY, g, col);
            }
            // Beams (which set the stem ends) and flags, then the stems.
            groups(placed, mb, [&](size_t a, size_t z) {
                bool beamable = z - a >= 2;
                if (beamable) {
                    bool up = placed[a].up;
                    float y = stemEnd[a];
                    for (size_t q = a; q < z; q++) y = up ? std::min(y, stemEnd[q]) : std::max(y, stemEnd[q]);
                    int maxLevel = 0;
                    for (size_t q = a; q < z; q++) maxLevel = std::max(maxLevel, beamsFor(placed[q].beat->duration));
                    // Beams take room from the stems: keep them long enough.
                    float extra = std::max(0, maxLevel - 2) * 0.75f * g;
                    y += up ? -extra : extra;
                    for (size_t q = a; q < z; q++) stemEnd[q] = y;
                    float th = 0.5f * g, step = 0.75f * g;
                    for (int lvl = 1; lvl <= maxLevel; lvl++) {
                        float by = up ? y + (lvl - 1) * step : y - (lvl - 1) * step - th;
                        for (size_t q = a; q < z; q++) {
                            if (beamsFor(placed[q].beat->duration) < lvl) continue;
                            bool nextToo = q + 1 < z && beamsFor(placed[q + 1].beat->duration) >= lvl;
                            bool prevToo = q > a && beamsFor(placed[q - 1].beat->duration) >= lvl;
                            if (nextToo) dl_->AddRectFilled(at(placed[q].x, by), at(placed[q + 1].x + 1, by + th), st_.text);
                            else if (!prevToo) {
                                float dir = q + 1 < z ? 1.0f : -1.0f;
                                float x0 = placed[q].x, x1 = x0 + dir * 1.2f * g;
                                dl_->AddRectFilled(at(std::min(x0, x1), by), at(std::max(x0, x1) + 1, by + th), st_.text);
                            }
                        }
                    }
                }
                // Tuplets: the number over the group.
                const Beat& fb = *placed[a].beat;
                if (fb.tupletNumerator > 1 && fb.tupletNumerator != fb.tupletDenominator) {
                    bool up = placed[a].up;
                    float y = stemEnd[a] != 0 ? stemEnd[a] : placed[a].heads.empty() ? lineY(4) : placed[a].heads.front().y;
                    float cx = (placed[a].x + placed[z - 1].x) / 2;
                    text(st_.label, st_.labelSize, cx, up ? y - 6 * k : y + 6 * k, st_.text, std::to_string(fb.tupletNumerator));
                }
            });
            for (size_t i = 0; i < placed.size(); i++) {
                const auto& p = placed[i];
                const Beat& beat = *p.beat;
                if (beat.IsRest() || beat.duration < 2 || p.heads.empty()) continue;
                ImU32 col = playingBeat(b.bar, beat) ? hot(struck(b.bar, beat)) : st_.text;
                float y0 = p.up ? p.heads.front().y - 0.15f * g : p.heads.back().y + 0.15f * g;
                dl_->AddLine(at(p.x, y0), at(p.x, stemEnd[i]), col, 1.1f * k);
                // A lone note's flag.
                bool beamed = false;
                groups(placed, mb, [&](size_t a, size_t z) { beamed |= i >= a && i < z && z - a >= 2; });
                if (!beamed && beat.duration >= 8) {
                    int lv = std::min(beamsFor(beat.duration), 4);
                    unsigned fg = glyph::FlagUp8 + unsigned((lv - 1) * 2 + (p.up ? 0 : 1));
                    glyphAt(fg, p.x - 0.5f * k, stemEnd[i], g, col);
                }
                if (beat.tremoloPicking) {
                    int marks = beamsFor(beat.tremoloPicking);
                    float my = (p.up ? p.heads.front().y + stemEnd[i] : p.heads.back().y + stemEnd[i]) / 2;
                    glyphAt(glyph::Tremolo1 + unsigned(std::clamp(marks, 1, 5) - 1), p.x, my, g, col, 1, true);
                }
            }
            // Ties back to the note before.
            ties(placed, b, st, v, g, headW);
            if (!st.percussion) lyrics(r, t, b, placed, v);
            if (!st.percussion && !tabRowFor(r)) techniques(r, b, placed, g, headW, v);
        }
    }

    // tabRowFor says whether this staff's tab is shown under its notation.
    bool tabRowFor(const Row& r) const {
        for (const auto& o : sys_.rows)
            if (o.track == r.track && o.staff == r.staff && o.kind == RowKind::Tab) return true;
        return false;
    }

    // techniques draws what the tab would show, for notation on its own:
    // slurs for hammer-ons, slide lines, bends, and a lane above the staff
    // for vibrato, palm muting, let ring, harmonics and the like.
    void techniques(const Row& r, const BarBox& b, const std::vector<Placed>& placed, float g, float headW, size_t v) {
        const float k = k_;
        const float effectsY = r.y + size::kEffectLane * k * 0.5f;
        for (size_t i = 0; i < placed.size(); i++) {
            const Placed& p = placed[i];
            const Beat& beat = *p.beat;
            if (beat.IsRest()) continue;
            const bool playing = playingBeat(b.bar, beat);
            const ImU32 col = playing ? st_.accent : st_.text;
            for (const auto& h : p.heads) {
                if (!h.note) continue;
                const Note& n = *h.note;
                // The next note on this string in the bar, for slurs and slides.
                const Head* to = nullptr;
                float tx = 0;
                if (i + 1 < placed.size())
                    for (const auto& h2 : placed[i + 1].heads)
                        if (h2.note && h2.note->string == n.string) {
                            to = &h2;
                            tx = placed[i + 1].x;
                        }
                if (to && n.hammerPullOrigin) {
                    float y = std::min(h.y, to->y) - g * 0.9f, x0 = p.x + 1 * k, x1 = tx - 1 * k;
                    dl_->AddBezierCubic(at(x0, h.y - g * 0.6f), at(x0 + (x1 - x0) * 0.25f, y - g * 0.6f),
                                        at(x1 - (x1 - x0) * 0.25f, y - g * 0.6f), at(x1, to->y - g * 0.6f), col, 1.1f * k, 16);
                }
                if (to && (n.slideOut == Slide::Shift || n.slideOut == Slide::Legato))
                    dl_->AddLine(at(p.x + headW * 0.7f, h.y), at(tx - headW * 0.7f, to->y), col, 1.2f * k);
                if (n.HasBend() && !n.tieDestination) {
                    int peak = 0;
                    for (const auto& bp : n.bend) peak = std::max(peak, bp.value);
                    if (peak > 0) {
                        std::string label = peak == 4 ? "full" : peak == 2 ? "\xC2\xBD" : peak == 1 ? "\xC2\xBC" : peak % 4 == 0 ? std::to_string(peak / 4) :
                                            peak % 4 == 2 ? std::to_string(peak / 4) + "\xC2\xBD" : std::to_string(peak) + "/4";
                        float ax = p.x + headW, ay = h.y - g * 0.4f;
                        dl_->AddLine(at(ax, ay), at(ax + 5 * k, ay - g * 1.6f), col, 1.1f * k);
                        text(st_.label, st_.labelSize * 0.9f, ax + 6 * k, ay - g * 2.3f, col, label);
                    }
                }
            }
            if (v != 0) continue;
            // The lane above.
            bool vib = beat.whammyVibrato, pm = false, lr = false, trill = false;
            Harmonic harm = Harmonic::None;
            for (const auto& n : beat.notes) {
                vib |= n.vibrato;
                pm |= n.palmMute;
                lr |= n.letRing;
                trill |= n.trillFret >= 0;
                if (n.harmonic != Harmonic::None && !n.tieDestination) harm = n.harmonic;  // named where struck, not on its ties
            }
            float bx = p.x, ex = bx;
            float waveW = 0;
            if (vib) {
                int on = b.OnsetAt(beat.start);
                waveW = std::max(14 * k, (on >= 0 ? b.onsetW[size_t(on)] : 20 * k) * 0.8f);
            }
            const float laneBefore = laneEnd(effectsY);
            auto mark = [&](const char* s) { ex = laneMark(ex, effectsY, col, s); };
            if (beat.tap) mark("T");
            if (trill) glyphAt(glyph::Trill, bx, effectsY + 2 * k, 5 * k, col, 1, true);
            if (harm == Harmonic::Natural) mark("N.H.");
            else if (harm == Harmonic::Artificial) mark("A.H.");
            else if (harm == Harmonic::Pinch) mark("P.H.");
            else if (harm == Harmonic::Tap) mark("T.H.");
            else if (harm == Harmonic::Semi) mark("S.H.");
            if (pm) mark("P.M.");
            else if (lr) mark("l.r.");
            if (!beat.whammy.empty()) {
                int on = b.OnsetAt(beat.start);
                whammyGraph(beat, bx, (on >= 0 ? b.onsetW[size_t(on)] : 20 * k) * 0.85f, effectsY, col);
            }
            if (waveW > 0) wave(bx, waveW, effectsY, col, laneBefore);
        }
    }

    template <class F>
    void groups(const std::vector<Placed>& placed, const MasterBar& mb, F f) {
        const int unit = mb.denominator == 8 && mb.numerator % 3 == 0 ? kTicksPerQuarter * 3 / 2
                         : mb.denominator >= 8 && mb.denominator <= 16 ? kTicksPerQuarter
                                                                       : kTicksPerQuarter;
        size_t i = 0;
        while (i < placed.size()) {
            const Beat& b = *placed[i].beat;
            if (b.IsRest() || b.duration < 8) {
                if (b.tupletNumerator > 1 && b.tupletNumerator != b.tupletDenominator) {
                    // A tuplet of longer notes still gets its number.
                    size_t j = i + 1;
                    while (j < placed.size() && placed[j].beat->tupletNumerator == b.tupletNumerator && placed[j].beat->duration < 8 &&
                           j - i < size_t(b.tupletNumerator))
                        j++;
                    f(i, j);
                    i = j;
                    continue;
                }
                i++;
                continue;
            }
            bool tuplet = b.tupletNumerator > 1 && b.tupletNumerator != b.tupletDenominator;
            int g = b.start / unit;
            size_t j = i + 1;
            while (j < placed.size()) {
                const Beat& c = *placed[j].beat;
                if (c.IsRest() || c.duration < 8) break;
                if (tuplet) {
                    if (c.tupletNumerator != b.tupletNumerator || j - i >= size_t(b.tupletNumerator)) break;
                } else if (c.start / unit != g || (c.tupletNumerator > 1 && c.tupletNumerator != c.tupletDenominator)) {
                    break;
                }
                j++;
            }
            f(i, j);
            i = j;
        }
    }

    void rest(const Beat& beat, float x, const std::function<float(int)>& lineY, float g, int shift, ImU32 col) {
        int lvl = beat.duration <= 1 ? 0 : beat.duration == 2 ? 1 : beat.duration == 4 ? 2 : 2 + beamsFor(beat.duration);
        lvl = std::min(lvl, 6);
        int line = beat.duration <= 1 ? 6 : 4;
        line += shift;
        unsigned cp = glyph::RestWhole + unsigned(lvl);
        float w = glyphW(cp, g);
        glyphAt(cp, x - w / 2, lineY(line), g, beat.empty ? st_.muted : (col == st_.text ? st_.muted : col));
        for (int d = 0; d < beat.dots; d++) glyphAt(glyph::Dot, x + w / 2 + 3 * k_ + d * 4 * k_, lineY(line + 1), g, st_.muted);
    }

    void ledger(float hx, int line, float headW, const std::function<float(int)>& lineY, float g) {
        (void)g;
        for (int l = -2; l >= line; l -= 2) dl_->AddLine(at(hx - 3 * k_, lineY(l)), at(hx + headW + 3 * k_, lineY(l)), st_.text, 1);
        for (int l = 10; l <= line; l += 2) dl_->AddLine(at(hx - 3 * k_, lineY(l)), at(hx + headW + 3 * k_, lineY(l)), st_.text, 1);
    }

    void graceNotes(const std::vector<Beat>& beats, size_t i, const BarBox& b, const std::vector<Head>& hs,
                    const std::function<float(int)>& lineY, float g) {
        size_t j = i;
        while (j < beats.size() && beats[j].grace != Grace::None) j++;
        if (j >= beats.size()) return;
        float bx = beatX(b, beats[j]) - glyphW(glyph::HeadBlack, g) / 2;
        float gx = bx - 11 * k_ * float(j - i) - 2 * k_;
        float hw = glyphW(glyph::HeadBlack, g, 0.65f);
        for (const auto& h : hs) {
            ledger(gx, h.line, hw, lineY, g);
            glyphAt(glyph::HeadBlack, gx, h.y, g, st_.muted, 0.65f);
        }
        if (!hs.empty()) {
            float sx = gx + hw - 0.5f * k_;
            float y0 = hs.front().y, y1 = hs.back().y - 2.6f * g;
            dl_->AddLine(at(sx, y0), at(sx, y1), st_.muted, 1);
            glyphAt(glyph::FlagUp8, sx - 0.5f * k_, y1, g, st_.muted, 0.65f);
            dl_->AddLine(at(sx - 3 * k_, y1 + 1.6f * g), at(sx + 4 * k_, y1 + 0.6f * g), st_.muted, 1);
        }
    }

    void articulations(const Placed& p, float x, float headW, const std::function<float(int)>& lineY, float g, ImU32 col) {
        bool staccato = false;
        Accent accent = Accent::None;
        for (const auto& h : p.heads)
            if (h.note) {
                staccato |= h.note->staccato;
                if (h.note->accent > accent) accent = h.note->accent;
            }
        if (!staccato && accent == Accent::None) return;
        // On the side away from the stem.
        float y = p.up ? p.heads.front().y + g * 1.3f : p.heads.back().y - g * 1.3f;
        if (p.up) y = std::max(y, lineY(-1));
        else y = std::min(y, lineY(9));
        unsigned off = p.up ? 1 : 0;
        float cx = x + headW / 2;
        if (staccato) {
            glyphAt(glyph::StaccatoAbove + off, cx, y, g, col, 1, true);
            y += p.up ? g : -g;
        }
        if (accent == Accent::Normal) glyphAt(glyph::AccentAbove + off, cx, y, g, col, 1, true);
        if (accent == Accent::Heavy) glyphAt(glyph::MarcatoAbove + off, cx, y, g, col, 1, true);
    }

    void ties(const std::vector<Placed>& placed, const BarBox& b, const Staff& st, size_t v, float g, float headW) {
        for (size_t i = 0; i < placed.size(); i++) {
            for (const auto& h : placed[i].heads) {
                if (!h.note || !h.note->tieDestination) continue;
                // The note it continues: before it in this bar, or the bar before.
                float x0 = -1;
                for (size_t q = i; q-- > 0;)
                    if (noteOnString(*placed[q].beat, h.note->string)) {
                        x0 = placed[q].x + (placed[q].up ? 0 : headW);
                        break;
                    }
                if (x0 < 0 && b.bar > sys_.first) {
                    // The bar before, on this line: its last note on the string.
                    const BarBox* pb = nullptr;
                    for (const auto& bb : sys_.bars)
                        if (bb.bar == b.bar - 1) pb = &bb;
                    const Bar& prev = st.bars[size_t(b.bar - 1)];
                    if (pb && v < prev.voices.size())
                        for (auto it = prev.voices[v].beats.rbegin(); it != prev.voices[v].beats.rend(); ++it)
                            if (it->grace == Grace::None && noteOnString(*it, h.note->string)) {
                                x0 = beatX(*pb, *it) + headW;
                                break;
                            }
                }
                if (x0 < 0) x0 = b.x - 4 * k_;  // from the line before: half a tie
                float x1 = placed[i].x - (placed[i].up ? headW : 0);
                bool below = placed[i].up;
                float y = h.y + (below ? g * 0.7f : -g * 0.7f);
                float bend = below ? g * 0.8f : -g * 0.8f;
                dl_->AddBezierCubic(at(x0 + 2 * k_, y), at(x0 + (x1 - x0) * 0.3f, y + bend), at(x1 - (x1 - x0) * 0.3f, y + bend),
                                    at(x1 - 2 * k_, y), st_.text, 1.2f * k_, 16);
            }
        }
    }

    void lyrics(const Row& r, const Track& t, const BarBox& b, const std::vector<Placed>& placed, size_t v) {
        if (v != 0) return;
        // Lyrics go under the track's last row.
        bool lastRowOfTrack = true;
        for (const auto& other : sys_.rows)
            if (other.track == r.track && other.y > r.y) lastRowOfTrack = false;
        if (!lastRowOfTrack) return;
        for (const auto& p : placed)
            if (!p.beat->lyric.empty())
                text(st_.fret, st_.fretSize * 0.9f, p.x, r.y + r.height - 9 * k_, st_.text, p.beat->lyric);
        (void)t;
    }

    // --- tab ---
    void tabBar(const Row& r, const Track& t, const Staff& st, const BarBox& b, size_t ri) {
        const float k = k_, g = r.gap;
        const auto& mb = s_.masterBars[size_t(b.bar)];
        const Bar& bar = st.bars[size_t(b.bar)];
        const int strings = st.Strings();
        const float top = r.y + r.top, bottom = r.y + r.Bottom();
        auto yOf = [&](int string) { return top + g * float(strings - string); };
        bool standardAbove = ri > 0 && sys_.rows[ri - 1].track == r.track && sys_.rows[ri - 1].staff == r.staff &&
                             sys_.rows[ri - 1].kind == RowKind::Standard;
        // TAB and the time signature at the start.
        float x = b.x + 8 * k + (mb.repeatStart ? 8 * k : 0);
        if (b.clef || (b.bar == sys_.first && !standardAbove)) {
            float mid = (top + bottom) / 2;
            float sz = std::min(st_.boldSize, g * 1.1f);
            text(st_.bold, sz, x + 6 * k, mid - g * 1.05f, st_.muted, "T");
            text(st_.bold, sz, x + 6 * k, mid, st_.muted, "A");
            text(st_.bold, sz, x + 6 * k, mid + g * 1.05f, st_.muted, "B");
            x += 26 * k;
        }
        if (b.key) x += (b.keyCount + b.cancelCount) * 7 * k + 6 * k;
        if (b.time && !standardAbove) {
            float mid = (top + bottom) / 2, h = (bottom - top) / 2;
            float size = std::min(h * 1.1f, 26 * k);
            text(st_.bold, size, x + 7 * k, mid - h * 0.48f, st_.text, std::to_string(mb.numerator));
            text(st_.bold, size, x + 7 * k, mid + h * 0.48f, st_.text, std::to_string(mb.denominator));
        }
        float effectsY = top - 6 * k - size::kEffectLane * k * 0.5f;
        float bendTop = r.y + 4 * k;

        for (size_t v = 0; v < bar.voices.size(); v++) {
            const auto& beats = bar.voices[v].beats;
            struct P {
                const Beat* beat;
                float x;
                int onset;
            };
            std::vector<P> placed;
            for (const auto& beat : beats)
                if (beat.grace == Grace::None && !beat.empty) placed.push_back({&beat, beatX(b, beat), b.OnsetAt(beat.start)});
            auto nextBeat = [&](size_t i, float& nx) -> const Beat* {
                if (i + 1 < placed.size()) {
                    nx = placed[i + 1].x;
                    return placed[i + 1].beat;
                }
                if (b.bar + 1 < sys_.last) {
                    const BarBox& nbx = sys_.bars[size_t(b.bar + 1 - sys_.first)];
                    const Bar& nb = st.bars[size_t(b.bar + 1)];
                    if (v < nb.voices.size())
                        for (const auto& b2 : nb.voices[v].beats)
                            if (b2.grace == Grace::None && !b2.empty) {
                                nx = beatX(nbx, b2);
                                return &b2;
                            }
                } else {
                    nx = b.x + b.w + 10 * k;
                    if (b.bar + 1 < s_.Bars()) {
                        const Bar& nb = st.bars[size_t(b.bar + 1)];
                        if (v < nb.voices.size())
                            for (const auto& b2 : nb.voices[v].beats)
                                if (b2.grace == Grace::None && !b2.empty) return &b2;
                    }
                }
                return nullptr;
            };
            // Grace notes, small, before their beat.
            for (size_t i = 0; i < beats.size(); i++) {
                if (beats[i].grace == Grace::None) continue;
                size_t j = i;
                while (j < beats.size() && beats[j].grace != Grace::None) j++;
                if (j >= beats.size()) continue;
                // Each grace's widest fret and a gap, back from the beat's own.
                auto widest = [&](const Beat& bt) {
                    float w = 0;
                    for (const auto& n : bt.notes) w = std::max(w, st_.label->CalcTextSizeA(st_.labelSize, 1e9f, 0, fretText(n).c_str()).x);
                    return w;
                };
                float main = 0;
                for (const auto& n : beats[j].notes) main = std::max(main, st_.fret->CalcTextSizeA(st_.fretSize, 1e9f, 0, fretText(n).c_str()).x);
                float gx = beatX(b, beats[j]) - main / 2 - 3 * k;
                for (size_t q = j; q-- > i;) {
                    float w = widest(beats[q]);
                    gx -= w / 2 + (q + 1 < j ? widest(beats[q + 1]) / 2 + 3 * k : 0);
                }
                for (const auto& n : beats[i].notes)
                    if (n.string >= 1 && n.string <= strings)
                        text(st_.label, st_.labelSize, gx, yOf(n.string), st_.muted, fretText(n), 0, true, g * 0.4f);
            }
            float pmStart = -1, lrStart = -1;
            for (size_t i = 0; i < placed.size(); i++) {
                const Beat& beat = *placed[i].beat;
                const float bx = placed[i].x;
                const bool playing = playingBeat(b.bar, beat);
                const float strike = playing ? struck(b.bar, beat) : 0;
                const ImU32 col = playing ? hot(strike) : st_.text;
                const bool atCaret = vs_.showCaret && vs_.caret.track == r.track && vs_.caret.staff == r.staff && vs_.caret.bar == b.bar &&
                                     vs_.caret.voice == int(v) && vs_.caret.beat >= 0 && vs_.caret.beat < int(beats.size()) &&
                                     &beats[size_t(vs_.caret.beat)] == &beat;
                float nx = 0;
                const Beat* nb = nextBeat(i, nx);
                for (const auto& n : beat.notes) {
                    if (n.string < 1 || n.string > strings) continue;
                    const float y = yOf(n.string);
                    // Under notation the tie's shown there, so a tied fret is
                    // left out of the tab, as Guitar Pro does, except to start
                    // a line or carry a bend.
                    const bool hide = n.tieDestination && standardAbove && !(b.bar == sys_.first && i == 0) && !n.HasBend();
                    const bool quiet = n.ghost || n.tieDestination;
                    // The fret in the edit caret's box stays plain and
                    // bright, whatever's playing: it's the one being typed.
                    const bool typed = atCaret && n.string == vs_.caret.string;
                    ImVec2 ts = hide ? st_.fret->CalcTextSizeA(st_.fretSize, 1e9f, 0, fretText(n).c_str())
                                : playing && !quiet && !typed ? litFret(bx, y, fretText(n), strike, g * 0.42f)
                                                              : text(st_.fret, st_.fretSize, bx, y, typed ? st_.text : quiet ? st_.muted : col, fretText(n), 0, true, g * 0.42f);
                    // A trill's other fret, small, after the note.
                    if (n.trillFret >= 0 && !n.tieDestination)
                        text(st_.label, st_.labelSize, bx + ts.x / 2 + 1.5f * k, y, st_.muted, "(" + std::to_string(n.trillFret) + ")", -1,
                             true, g * 0.38f);
                    const float half = ts.x / 2 + 2 * k;
                    const Note* target = nb ? noteOnString(*nb, n.string) : nullptr;
                    if (n.hammerPullOrigin && target) {
                        ImVec2 a(bx + half - 1 * k, y - g * 0.45f), c(nx - half + 1 * k, y - g * 0.45f);
                        ImVec2 m((a.x + c.x) / 2, y - g * 1.0f);
                        dl_->AddBezierQuadratic(at(a.x, a.y), at(m.x, m.y), at(c.x, c.y), st_.muted, 1.2f * k, 12);
                        text(st_.label, st_.labelSize * 0.85f, m.x, m.y - 3 * k, st_.muted, target->fret >= n.fret ? "h" : "p");
                    }
                    float sl = g * 0.28f;
                    if ((n.slideOut == Slide::Shift || n.slideOut == Slide::Legato) && target) {
                        float dir = target->fret >= n.fret ? 1.0f : -1.0f;
                        dl_->AddLine(at(bx + half, y + sl * dir), at(nx - half, y - sl * dir), col, 1.3f * k);
                    } else if (n.slideOut == Slide::OutDown || n.slideOut == Slide::PickDown) {
                        dl_->AddLine(at(bx + half, y - sl), at(bx + half + 12 * k, y + sl), col, 1.3f * k);
                    } else if (n.slideOut == Slide::OutUp || n.slideOut == Slide::PickUp) {
                        dl_->AddLine(at(bx + half, y + sl), at(bx + half + 12 * k, y - sl), col, 1.3f * k);
                    }
                    if (n.slideIn == Slide::IntoFromBelow) dl_->AddLine(at(bx - half - 12 * k, y + sl), at(bx - half, y - sl), col, 1.3f * k);
                    else if (n.slideIn == Slide::IntoFromAbove) dl_->AddLine(at(bx - half - 12 * k, y - sl), at(bx - half, y + sl), col, 1.3f * k);
                    if (n.HasBend()) bend(n, bx, half, y, bendTop, g, col);
                }
                // Above the strings: vibrato, taps, harmonics, palm muting, let ring.
                bool vib = beat.whammyVibrato, pm = false, lr = false, trill = false;
                Harmonic harm = Harmonic::None;
                for (const auto& n : beat.notes) {
                    vib |= n.vibrato;
                    pm |= n.palmMute;
                    lr |= n.letRing;
                    trill |= n.trillFret >= 0;
                    if (n.harmonic != Harmonic::None && !n.tieDestination) harm = n.harmonic;  // named where struck, not on its ties
                }
                float ex = bx;
                float waveW = 0;
                if (vib && !beat.IsRest())
                    waveW = std::max(14 * k, (placed[i].onset >= 0 ? b.onsetW[size_t(placed[i].onset)] : 20 * k) * 0.8f);
                const float laneBefore = laneEnd(effectsY);
                auto mark = [&](const char* s) { ex = laneMark(ex, effectsY, col, s); };
                if (beat.tap) mark("T");
                if (beat.slap) mark("S");
                if (beat.pop) mark("P");
                if (trill) glyphAt(glyph::Trill, bx, effectsY + 2 * k, 5 * k, col, 1, true);
                if (harm == Harmonic::Artificial) mark("A.H.");
                else if (harm == Harmonic::Pinch) mark("P.H.");
                else if (harm == Harmonic::Tap) mark("T.H.");
                else if (harm == Harmonic::Semi) mark("S.H.");
                if (beat.pick == Stroke::Down) glyphAt(glyph::DownBow, bx, effectsY + 3 * k, 5 * k, col, 1, true);
                if (beat.pick == Stroke::Up) glyphAt(glyph::UpBow, bx, effectsY + 3 * k, 5 * k, col, 1, true);
                if (beat.brush != Stroke::None && !beat.notes.empty()) {
                    float y0 = yOf(1) + 2 * k, y1 = yOf(strings) - 2 * k, ax = bx - 9 * k;
                    dl_->AddLine(at(ax, y0), at(ax, y1), st_.muted, 1.2f * k);
                    float tip = beat.brush == Stroke::Up ? y1 : y0, d = beat.brush == Stroke::Up ? 5 * k : -5 * k;
                    dl_->AddTriangleFilled(at(ax, tip), at(ax - 3 * k, tip + d), at(ax + 3 * k, tip + d), st_.muted);
                }
                if (!beat.whammy.empty())
                    whammyGraph(beat, bx, (placed[i].onset >= 0 ? b.onsetW[size_t(placed[i].onset)] : 20 * k) * 0.85f, effectsY, col);
                // With no notation above, its articulations go here.
                if (!standardAbove && !beat.IsRest()) {
                    Accent acc = Accent::None;
                    bool stacc = false;
                    for (const auto& n : beat.notes) {
                        if (n.accent > acc) acc = n.accent;
                        stacc |= n.staccato;
                    }
                    if (acc == Accent::Normal) glyphAt(glyph::AccentAbove, ex + 3 * k, effectsY + 2 * k, 6 * k, col, 1, true), ex += 12 * k;
                    if (acc == Accent::Heavy) glyphAt(glyph::MarcatoAbove, ex + 3 * k, effectsY + 2 * k, 6 * k, col, 1, true), ex += 12 * k;
                    if (stacc) glyphAt(glyph::StaccatoAbove, ex + 2 * k, effectsY + 2 * k, 6 * k, col, 1, true), ex += 10 * k;
                    if (beat.tremoloPicking) mark("tr.p.");
                }
                if (waveW > 0) wave(bx, waveW, effectsY, col, laneBefore);
                // Palm muting and let ring run on as dashes.
                auto span = [&](bool on, float& start, bool nextOn, const char* label) {
                    if (on && start < 0) start = bx;
                    if (start >= 0 && (!nextOn || i + 1 == placed.size())) {
                        ImVec2 ts = text(st_.label, st_.labelSize, start, effectsY, st_.muted, label, -1);
                        float x0 = start + ts.x + 3 * k, x1 = bx + 8 * k;
                        for (float dx = x0; dx < x1; dx += 6 * k)
                            dl_->AddLine(at(dx, effectsY), at(std::min(dx + 3 * k, x1), effectsY), st_.muted, 1);
                        start = -1;
                    }
                };
                bool pmNext = false, lrNext = false;
                if (i + 1 < placed.size())
                    for (const auto& n2 : placed[i + 1].beat->notes) {
                        pmNext |= n2.palmMute;
                        lrNext |= n2.letRing;
                    }
                span(pm, pmStart, pmNext, "P.M.");
                span(lr && !pm, lrStart, lrNext, "let ring");
                // Rests, when there's no notation above to show them.
                if (beat.IsRest() && !standardAbove) {
                    float my = (top + bottom) / 2;
                    float rx = placed.size() == 1 ? (b.notesX + b.x + b.w) / 2 - 4 * k : bx;
                    int lvl = beat.duration <= 1 ? 0 : beat.duration == 2 ? 1 : beat.duration == 4 ? 2 : 2 + beamsFor(beat.duration);
                    unsigned cp = glyph::RestWhole + unsigned(std::min(lvl, 6));
                    glyphAt(cp, rx, my, size::kStaffGap * k, st_.muted, 1, true);
                }
            }
            if (!standardAbove && v == 0) tabRhythm(placed, mb, bottom);
            (void)t;
        }
    }

    template <class P>
    void tabRhythm(const std::vector<P>& placed, const MasterBar& mb, float bottom) {
        const float k = k_;
        const float stemTop = bottom + 6 * k, stemLen = 15 * k, beamGap = 3.5f * k, beamH = 2.2f * k;
        const int group = mb.denominator == 8 && mb.numerator % 3 == 0 ? kTicksPerQuarter * 3 / 2 : kTicksPerQuarter;
        const float stemEnd = stemTop + stemLen;
        for (const auto& p : placed) {
            const Beat& b = *p.beat;
            if (b.IsRest() || b.duration <= 1) continue;
            float len = b.duration == 2 ? stemLen * 0.5f : stemLen;
            dl_->AddLine(at(p.x, stemTop), at(p.x, stemTop + len), st_.muted, 1.2f * k);
            if (b.dots) dl_->AddCircleFilled(at(p.x + 4 * k, stemTop + len - 2 * k), 1.6f * k, st_.muted);
        }
        size_t i = 0;
        while (i < placed.size()) {
            const Beat& b = *placed[i].beat;
            if (b.IsRest() || b.duration < 8) {
                i++;
                continue;
            }
            int g = b.start / std::max(1, group);
            size_t j = i + 1;
            while (j < placed.size() && !placed[j].beat->IsRest() && placed[j].beat->duration >= 8 &&
                   placed[j].beat->start / std::max(1, group) == g)
                j++;
            if (j - i == 1) {
                for (int f = 0; f < beamsFor(b.duration); f++) {
                    float fy = stemEnd - f * beamGap;
                    dl_->AddLine(at(placed[i].x, fy), at(placed[i].x + 6 * k, fy - 4 * k), st_.muted, 1.4f * k);
                }
            } else {
                int maxLevel = 0;
                for (size_t q = i; q < j; q++) maxLevel = std::max(maxLevel, beamsFor(placed[q].beat->duration));
                for (int lvl = 1; lvl <= maxLevel; lvl++) {
                    float by = stemEnd - (lvl - 1) * beamGap;
                    for (size_t q = i; q < j; q++) {
                        if (beamsFor(placed[q].beat->duration) < lvl) continue;
                        bool nextToo = q + 1 < j && beamsFor(placed[q + 1].beat->duration) >= lvl;
                        bool prevToo = q > i && beamsFor(placed[q - 1].beat->duration) >= lvl;
                        if (nextToo) dl_->AddRectFilled(at(placed[q].x - 0.6f * k, by - beamH), at(placed[q + 1].x + 0.6f * k, by), st_.muted);
                        else if (!prevToo) {
                            float dir = q + 1 < j ? 1.0f : -1.0f;
                            float x0 = placed[q].x, x1 = x0 + dir * 7 * k;
                            dl_->AddRectFilled(at(std::min(x0, x1), by - beamH), at(std::max(x0, x1), by), st_.muted);
                        }
                    }
                }
            }
            const Beat& f = *placed[i].beat;
            if (f.tupletNumerator > 1 && f.tupletNumerator != f.tupletDenominator) {
                float cx = (placed[i].x + placed[j - 1].x) / 2;
                text(st_.label, st_.labelSize * 0.9f, cx, stemEnd + st_.labelSize * 0.7f, st_.muted, std::to_string(f.tupletNumerator));
            }
            i = j;
        }
    }

    void bend(const Note& n, float bx, float half, float y, float bendTop, float g, ImU32 col) {
        const float k = k_;
        int peak = 0;
        for (const auto& p : n.bend) peak = std::max(peak, p.value);
        int startV = n.bend.front().value, endV = n.bend.back().value;
        float ax = bx + half;
        float tipX = ax + 10 * k, tipY = bendTop + st_.labelSize + 2 * k;
        if (peak <= 0) return;
        if (n.tieDestination && startV == peak && endV == peak) return;  // a held bend: nothing new to draw
        if (startV > 0 && !n.tieDestination) {  // a pre-bend: straight up
            dl_->AddLine(at(bx, y - g * 0.5f), at(bx, tipY + 3 * k), col, 1.3f * k);
            tipX = bx;
        } else if (startV > 0) {
            tipX = bx;
        } else {
            dl_->AddBezierQuadratic(at(ax, y), at(tipX, y), at(tipX, tipY + 3 * k), col, 1.3f * k, 12);
        }
        dl_->AddTriangleFilled(at(tipX, tipY), at(tipX - 3 * k, tipY + 5 * k), at(tipX + 3 * k, tipY + 5 * k), col);
        text(st_.label, st_.labelSize, tipX, tipY - st_.labelSize * 0.55f, col, bendText(peak));
        if (endV < peak) {  // release
            float rx = tipX + 12 * k;
            dl_->AddBezierQuadratic(at(tipX + 1 * k, tipY + 3 * k), at(rx, tipY + 3 * k), at(rx, y - g * 0.6f), col, 1.3f * k, 12);
            dl_->AddTriangleFilled(at(rx, y - g * 0.4f), at(rx - 3 * k, y - g * 0.4f - 5 * k), at(rx + 3 * k, y - g * 0.4f - 5 * k), col);
        }
    }

    // --- the caret and the cursor ---
    void caret(const Row& r, const Track& t, const Staff& st) {
        const Caret& c = vs_.caret;
        if (c.bar < sys_.first || c.bar >= sys_.last) return;
        const BarBox& b = sys_.bars[size_t(c.bar - sys_.first)];
        const Bar& bar = st.bars[size_t(c.bar)];
        if (c.voice >= int(bar.voices.size())) return;
        const auto& beats = bar.voices[size_t(c.voice)].beats;
        if (c.beat < 0 || c.beat >= int(beats.size())) return;
        float x = beatX(b, beats[size_t(c.beat)]) + vs_.caretDX;
        float k = k_;
        float top = r.y + r.top, bottom = r.y + r.Bottom();
        // The beat's column: a wash over the staff that fades out above
        // and below it.
        const float x0 = std::round(x - 11 * k), x1 = std::round(x + 11 * k), fade = 12 * k;
        const ImU32 none = st_.accentSoft & ~IM_COL32_A_MASK;
        fx::VGradient(dl_, at(x0, top - fade), at(x1, top), none, st_.accentSoft);
        dl_->AddRectFilled(at(x0, top), at(x1, bottom), st_.accentSoft);
        fx::VGradient(dl_, at(x0, bottom), at(x1, bottom + fade), st_.accentSoft, none);
        if (r.kind == RowKind::Tab) {
            // The string: a lit box round where the fret goes.
            const float y = top + r.gap * float(st.Strings() - c.string) + vs_.caretDY, w = std::max(1.0f, std::round(1.5f * k));
            ImVec2 a = at(x0 + 1, std::round(y - r.gap * 0.5f)), z = at(x1 - 1, std::round(y + r.gap * 0.5f));
            if (st_.glow > 0) fx::Halo(dl_, a, z, 7 * k, fx::Fade(st_.accent, 0.34f * st_.glow));
            dl_->AddRectFilled(a, z, fx::Fade(st_.accent, 0.12f));
            dl_->AddRect(ImVec2(a.x + w / 2, a.y + w / 2), ImVec2(z.x - w / 2, z.y - w / 2), st_.accent, 0, 0, w);
            // Waiting for a second digit (1 then 2 is fret 12): a line
            // under the box runs down as the wait runs out.
            if (vs_.caretWait > 0)
                dl_->AddRectFilled(ImVec2(a.x, z.y + 2 * k), ImVec2(a.x + (z.x - a.x) * std::min(1.0f, vs_.caretWait), z.y + 2 * k + std::max(2.0f, std::round(2 * k))),
                                   fx::Blend(st_.accent, IM_COL32_WHITE, st_.glow >= 1 ? 0.35f : 0.0f));
        }
        (void)t;
    }

    bool playingBeat(int bar, const Beat& beat) const {
        if (vs_.cursorTick < 0) return false;
        const auto& mb = s_.masterBars[size_t(bar)];
        double rel = vs_.cursorTick - mb.start;
        return rel >= beat.start && rel < beat.start + std::max(1, beat.ticks);
    }

    void cursor() {
        if (vs_.cursorTick < 0) return;
        for (const auto& b : sys_.bars) {
            const auto& mb = s_.masterBars[size_t(b.bar)];
            if (vs_.cursorTick < mb.start || vs_.cursorTick >= mb.start + mb.Duration()) continue;
            // Shifted back by about half a fret number, so the line reaches
            // a note's left edge as it starts and crosses it while it plays,
            // instead of arriving on the next note before that's heard.
            float x = b.XAt(int(vs_.cursorTick - mb.start), mb.Duration()) - 9 * k_;
            float y0 = sys_.rows.empty() ? 0 : sys_.rows.front().y + sys_.rows.front().top - 8 * k_;
            float y1 = sys_.rows.empty() ? sys_.height : sys_.rows.back().y + sys_.rows.back().Bottom() + 8 * k_;
            // Whole pixels, so it stays crisp as it moves rather than
            // smearing across two.
            float w = std::max(1.0f, std::round(1.5f * k_));
            ImVec2 a = at(x, y0), z = at(x, y1);
            a.x = std::round(a.x - w / 2);
            // A soft light round it: the line stays slim but is easy to
            // find. Playing, it's alive: the light behind stretches back to
            // where the line was a dotted eighth ago (long through fast runs,
            // short in slow ones), it swells on each beat and dies away
            // before the next, and specks are left where it has just been,
            // rising as they fade. All from the position, so nothing is kept.
            const int dur = mb.Duration(), beatTicks = std::max(1, kTicksPerQuarter * 4 / std::max(1, mb.denominator));
            const double rel = vs_.cursorTick - mb.start;
            const float pulse = vs_.playing ? std::exp(-5.0f * float(std::fmod(rel, double(beatTicks)) / beatTicks)) : 0.0f;
            const float cx = a.x + w / 2, mid = (a.y + z.y) / 2;
            if (st_.glow > 0) {
                float behind = 11 * k_, ahead = (vs_.playing ? 7 : 11) * k_;
                if (vs_.playing) {
                    float tail = b.XAt(int(std::max(0.0, rel - kTicksPerQuarter * 0.75)), dur) - 9 * k_;
                    behind = std::clamp(at(tail, 0).x < cx ? cx - at(tail, 0).x : 0.0f, 10 * k_, 90 * k_);
                }
                const float strength = st_.glow * (vs_.playing ? 0.2f + 0.16f * pulse : 0.26f);
                const ImU32 lit = fx::Fade(st_.accent, strength), none = st_.accent & ~IM_COL32_A_MASK;
                dl_->AddRectFilledMultiColor(ImVec2(cx - behind, a.y), ImVec2(cx, mid), none, fx::Fade(lit, 0.35f), lit, none);
                dl_->AddRectFilledMultiColor(ImVec2(cx - behind, mid), ImVec2(cx, z.y), none, lit, fx::Fade(lit, 0.35f), none);
                dl_->AddRectFilledMultiColor(ImVec2(cx, a.y), ImVec2(cx + ahead, mid), fx::Fade(lit, 0.35f), none, none, lit);
                dl_->AddRectFilledMultiColor(ImVec2(cx, mid), ImVec2(cx + ahead, z.y), lit, none, none, fx::Fade(lit, 0.35f));
                if (vs_.playing) {
                    // Specks: one every 32nd note, each living a quarter note.
                    const int every = kTicksPerQuarter / 8, life = kTicksPerQuarter;
                    long long first = (long long)(rel / every) * every;
                    for (long long born = first; born > rel - life && born >= 0; born -= every) {
                        float age = float((rel - double(born)) / life);
                        unsigned hsh = unsigned((mb.start + born) * 2654435761LL >> 7);
                        float ry = float(hsh % 1000) / 1000.0f, rx = float(hsh / 1000 % 100) / 100.0f;
                        float sx = at(b.XAt(int(born), dur) - 9 * k_, 0).x + (rx - 0.5f) * 4 * k_;
                        if (sx > cx - 1) continue;
                        float sy = a.y + 6 * k_ + ry * (z.y - a.y - 12 * k_) - age * 14 * k_;
                        float fade = (1 - age) * (1 - age) * st_.glow;
                        float r = (1.1f + 0.9f * (1 - age)) * k_;
                        dl_->AddCircleFilled(ImVec2(sx, sy), r * 2.2f, fx::Fade(st_.accent, 0.12f * fade), 10);
                        dl_->AddCircleFilled(ImVec2(sx, sy), r, fx::Fade(fx::Blend(st_.accent, IM_COL32_WHITE, 0.35f), 0.75f * fade), 8);
                    }
                }
            }
            // The line itself brightens a little on the beat.
            dl_->AddRectFilled(a, ImVec2(a.x + w, z.y), fx::Blend((st_.accent & 0x00FFFFFF) | 0xE0000000, IM_COL32_WHITE, 0.3f * pulse * st_.glow));
        }
    }

    void systemBrackets() {
        if (sys_.rows.size() < 2 || sys_.bars.empty()) return;
        float x = sys_.bars.front().x;
        float y0 = sys_.rows.front().y + sys_.rows.front().top, y1 = sys_.rows.back().y + sys_.rows.back().Bottom();
        dl_->AddLine(at(x, y0), at(x, y1), st_.line, 1);
        dl_->AddRectFilled(at(x - 5 * k_, y0), at(x - 3 * k_, y1), st_.muted);
    }

    ImDrawList* dl_;
    ImVec2 o_;
    const Score& s_;
    const Layout& L_;
    const System& sys_;
    const ViewStyle& st_;
    const ViewState& vs_;
    float k_;
    float labelW_ = 0;  // the room the track's name takes at the start of the row being drawn
    // The labels drawn along each lane above a staff (by its y): where the
    // last ends and what it said, so labels don't run into each other.
    std::map<int, std::pair<float, std::string>> lanes_;

    // laneMark draws a label centred at cx in the lane at y, moved right
    // past the previous label if they'd touch, or left out if it's the same
    // word again (S.H. on each tied note, say). Returns where the next label
    // on this beat goes.
    // whammyGraph draws a beat's whammy bar as its shape along the lane,
    // dips down and pulls up, with the deepest point's amount (in tones, as
    // bends) at the end; labels after it move past.
    void whammyGraph(const Beat& beat, float bx, float w, float y, ImU32 col) {
        auto& lane = lanes_.try_emplace(int(y), -1e9f, std::string()).first->second;
        // At its beat, after any label the beat put there first.
        float x0 = bx - 2 * k_;
        if (lane.second.rfind("w/bar", 0) != 0 && lane.first > x0) x0 = lane.first + 3 * k_;
        w = std::max(w, 16 * k_);
        int deepest = 0;
        for (const auto& p : beat.whammy)
            if (std::abs(p.value) > std::abs(deepest)) deepest = p.value;
        // Up to two semitones fills the lane's height; more is clipped.
        const float h = 5 * k_, scale = h / 4.0f;
        std::vector<ImVec2> pts;
        for (const auto& p : beat.whammy)
            pts.push_back(at(x0 + w * std::clamp(p.offset, 0, 60) / 60.0f, y - std::clamp(p.value * scale, -h, h)));
        if (pts.size() == 1) pts.push_back(ImVec2(pts[0].x + w, pts[0].y));
        dl_->AddLine(at(x0, y), at(x0 + w, y), (st_.muted & 0x00FFFFFF) | 0x50000000, 1);
        dl_->AddPolyline(pts.data(), int(pts.size()), col, 0, 1.3f * k_);
        float end = x0 + w;
        // The amount, when it's new: a run of the same dip says it once.
        std::string amount = deepest == 0 ? "" : (deepest < 0 ? "\xE2\x88\x92" : "+") + bendText(std::abs(deepest));
        std::string tag = "w/bar " + amount;
        if (!amount.empty() && lane.second != tag) {
            float tx = std::max(end + 2 * k_, lane.first + 3 * k_);
            ImVec2 ts = text(st_.label, st_.labelSize * 0.9f, tx, y - h - 2 * k_, st_.muted, amount, -1);
            end = std::max(end, tx + ts.x);
        }
        lane.first = std::max(lane.first, end);
        lane.second = tag;
    }

    float laneEnd(float y) { return lanes_.try_emplace(int(y), -1e9f, std::string()).first->second.first; }

    // wave draws a beat's vibrato along its lane: from just before the note,
    // or after the labels the beat put there, then keeps the lane clear of it.
    void wave(float bx, float w, float y, ImU32 col, float laneBefore) {
        auto& lane = lanes_.try_emplace(int(y), -1e9f, std::string()).first->second;
        float x0 = bx - 4 * k_, x1 = x0 + w;
        if (lane.first > laneBefore) x0 = std::max(x0, lane.first + 3 * k_);
        x1 = std::max(x1, x0 + 10 * k_);
        std::vector<ImVec2> pts;
        for (float tt = 0; x0 + tt <= x1; tt += 1.5f * k_)
            pts.push_back(at(x0 + tt, y + 2.2f * k_ * std::sin(tt / (5 * k_) * 2 * kPi)));
        dl_->AddPolyline(pts.data(), int(pts.size()), col, 0, 1.3f * k_);
        lane.first = std::max(lane.first, x1);
    }

    float laneMark(float cx, float y, ImU32 col, const char* s) {
        auto& [end, last] = lanes_.try_emplace(int(y), -1e9f, std::string()).first->second;
        float w = st_.label->CalcTextSizeA(st_.labelSize, 1e9f, 0, s).x;
        float left = cx - w / 2;
        if (left < end + 3 * k_) {
            if (last == s) return cx;
            left = end + 3 * k_;
        }
        text(st_.label, st_.labelSize, left, y, col, s, -1);
        end = left + w;
        last = s;
        return end + 3 * k_ + 8 * k_;
    }
};

}  // namespace

void DrawSystem(ImDrawList* dl, ImVec2 origin, const Score& s, const Layout& L, int system, const ViewStyle& st,
                const ViewState& vs) {
    if (system < 0 || system >= int(L.systems.size())) return;
    const System& sys = L.systems[size_t(system)];
    Painter(dl, ImVec2(origin.x, origin.y + sys.y), s, L, sys, st, vs).Draw();
}

std::string OutByText(int ticks) {
    if (ticks == 0) return {};
    // As a fraction of a whole note, in its lowest terms.
    int num = std::abs(ticks), den = kTicksPerQuarter * 4;
    for (int a = num, b = den;;) {
        if (b == 0) {
            num /= a;
            den /= a;
            break;
        }
        int r = a % b;
        a = b;
        b = r;
    }
    std::string by = den == 1 ? std::to_string(num) + (num == 1 ? " whole note" : " whole notes") : std::to_string(num) + "/" + std::to_string(den);
    return by + (ticks > 0 ? " over" : " short");
}

int BeatAt(const Voice& v, int rel) {
    int found = -1;
    for (size_t i = 0; i < v.beats.size(); i++) {
        const Beat& b = v.beats[i];
        if (b.grace != Grace::None) continue;
        if (b.start <= rel) found = int(i);
    }
    return found;
}

Hit HitTest(const Score& s, const Layout& L, ImVec2 p) {
    Hit h;
    for (size_t si = 0; si < L.systems.size(); si++) {
        const System& sys = L.systems[si];
        if (p.y < sys.y || p.y >= sys.y + sys.height + size::kSystemGap * L.scale) continue;
        h.system = int(si);
        float ly = p.y - sys.y;
        // The nearest row.
        float best = 1e9f;
        for (size_t r = 0; r < sys.rows.size(); r++) {
            const Row& row = sys.rows[r];
            float top = row.y + row.top, bottom = row.y + row.Bottom();
            float d = ly < top ? top - ly : ly > bottom ? ly - bottom : 0;
            if (d < best) {
                best = d;
                h.row = int(r);
            }
        }
        for (const auto& b : sys.bars) {
            if (p.x < b.x || p.x >= b.x + b.w) continue;
            h.bar = b.bar;
            h.onset = b.NearestOnset(p.x);
            if (p.x < b.notesX - 6 * L.scale) h.onset = 0;
            h.tick = s.masterBars[size_t(b.bar)].start + (h.onset >= 0 ? b.onsets[size_t(h.onset)] : 0);
        }
        if (h.bar < 0) {
            // Left of the first bar or right of the last: the nearest bar.
            if (!sys.bars.empty()) {
                const BarBox& b = p.x < sys.bars.front().x ? sys.bars.front() : sys.bars.back();
                h.bar = b.bar;
                h.onset = p.x < sys.bars.front().x ? 0 : int(b.onsets.size()) - 1;
                h.tick = s.masterBars[size_t(b.bar)].start + b.onsets[size_t(std::max(0, h.onset))];
            }
        }
        if (h.row >= 0) {
            const Row& row = sys.rows[size_t(h.row)];
            h.track = row.track;
            h.staff = row.staff;
            const Staff& st = s.tracks[size_t(row.track)].staves[size_t(row.staff)];
            if (row.kind == RowKind::Tab) {
                int idx = int(std::lround((ly - row.y - row.top) / row.gap));
                h.string = std::clamp(st.Strings() - idx, 1, std::max(1, st.Strings()));
            } else {
                h.string = 0;
            }
        }
        h.ok = h.bar >= 0;
        return h;
    }
    return h;
}

}  // namespace fw
