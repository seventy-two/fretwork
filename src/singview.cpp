#include "singview.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "fx.h"
#include "highway.h"

namespace fw {

ImVec4 VoiceColour(Theme theme) { return PaletteOf(theme).accent; }

void DrawSing(ImDrawList* dl, ImVec2 pos, ImVec2 size, const SingDraw& d) {
    const SingChart& c = *d.chart;
    const Palette& pal = PaletteOf(d.theme);
    const float k = d.k;
    const bool light = d.theme == Theme::Light, oled = d.theme == Theme::Oled;
    ImFont* lf = d.label ? d.label : ImGui::GetFont();
    ImFont* big = d.lyric ? d.lyric : lf;
    ImFont* nf = d.number ? d.number : lf;
    const ImVec4 voice = VoiceColour(d.theme);
    const ImVec4 lit = Mixed(voice, light ? kBlack : kWhite, light ? 0.15f : 0.35f);

    if (c.notes.empty()) {
        const char* msg = "No sung notes in this track";
        ImVec2 ts = lf->CalcTextSizeA(15 * k, 1e9f, 0, msg);
        dl->AddText(lf, 15 * k, ImVec2(std::round(pos.x + (size.x - ts.x) / 2), std::round(pos.y + size.y * 0.45f)), U32(pal.muted), msg);
        return;
    }

    // The lyrics along the bottom; the notes above them, between a margin
    // on the left for the pitches' names and one on the right.
    const bool words = !c.lines.empty();
    const float lyricH = words ? std::round(std::clamp(size.y * 0.24f, 96 * k, 150 * k)) : 0;
    const float top = std::round(pos.y + 56 * k), bottom = std::round(pos.y + size.y - lyricH - 14 * k);
    const float left = std::round(pos.x + 44 * k), right = std::round(pos.x + size.x - 16 * k);
    const float lineX = std::round(left + (right - left) * 0.22f);  // where the song is now
    const float pps = (right - lineX) / float(std::max(0.1, d.ahead));
    const double past = (lineX - left) / pps;  // seconds shown behind the line
    auto xOf = [&](double t) { return lineX + float(t) * pps; };
    // Pitches: the part's range with a little room, at least an octave and
    // a half, so a short range isn't stretched tall.
    int lo = c.lo - 2, hi = c.hi + 2;
    if (hi - lo < 18) {
        const int grow = 18 - (hi - lo);
        lo -= grow / 2;
        hi += grow - grow / 2;
    }
    const float row = (bottom - top) / float(hi - lo + 1);
    auto yOf = [&](int pitch) { return bottom - (float(pitch - lo) + 0.5f) * row; };
    const float barH = std::round(std::clamp(row * 0.78f, 6 * k, 28 * k));

    const Rounds rounds = RoundsOf(d);
    const std::vector<double>& offsets = rounds.offsets;
    auto inLoop = [&](double sec) { return rounds.Has(sec); };

    // The ground: a band for each C's octave, every other one a shade
    // apart, with a line and the name at each C.
    {
        const ImVec4 band = light ? Mixed(pal.card, kBlack, 0.03f) : Mixed(pal.paper, kWhite, oled ? 0.03f : 0.025f);
        for (int p = lo; p <= hi; p++) {
            const float y0 = std::round(yOf(p) - row / 2), y1 = std::round(yOf(p) + row / 2);
            if ((p / 12) % 2 == 0) dl->AddRectFilled(ImVec2(left, y0), ImVec2(right, y1), U32(band));
            if (p % 12 == 0) {
                dl->AddRectFilled(ImVec2(left, y1), ImVec2(right, y1 + 1), U32(pal.staff, light ? 0.3f : 0.25f));
                char buf[16];
                std::snprintf(buf, sizeof buf, "C%d", p / 12 - 1);
                const float fs = std::round(12 * k);
                ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
                dl->AddText(lf, fs, ImVec2(std::round(left - 8 * k - ts.x), std::round(y1 - ts.y / 2)), U32(pal.muted), buf);
            }
        }
    }

    // The selection, shaded, with a line where a loop comes round.
    if (d.selection)
        for (double o : offsets) {
            double a = std::max(-past, d.selA + o - d.now), b = std::min(d.ahead, d.selB + o - d.now);
            if (b <= a) continue;
            dl->AddRectFilled(ImVec2(xOf(a), top), ImVec2(xOf(b), bottom), U32(pal.select, 0.4f));
            double t = d.selA + o - d.now;
            if (rounds.loop && t > -past && t < d.ahead) {
                const float x = std::round(xOf(t));
                dl->AddRectFilled(ImVec2(x - std::round(1 * k), top), ImVec2(x + std::round(1 * k), bottom), U32(pal.accent, 0.8f));
            }
        }

    // Bars and beats, up and down, each bar's number at the top.
    for (double t : RestBeats(d)) {
        const float x = std::round(xOf(t));
        dl->AddRectFilled(ImVec2(x, top), ImVec2(x + 1, bottom), U32(pal.staff, light ? 0.16f : 0.12f));
    }
    for (double o : offsets)
        for (const auto& l : c.bars) {
            double t = l.sec + o - d.now;
            if (t < -past || t > d.ahead || !inLoop(l.sec)) continue;
            const float x = std::round(xOf(t));
            dl->AddRectFilled(ImVec2(x, top), ImVec2(x + 1, bottom), U32(pal.staff, l.barStart ? (light ? 0.45f : 0.4f) : (light ? 0.16f : 0.12f)));
            if (!l.barStart) continue;
            char buf[16];
            std::snprintf(buf, sizeof buf, "%d", l.bar + 1);
            const float fs = std::round(12 * k);
            dl->AddText(lf, fs, ImVec2(x + 4 * k, top - fs - 4 * k), U32(pal.muted), buf);
            if (!l.section.empty()) {
                ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
                dl->AddText(lf, fs, ImVec2(x + 10 * k + ts.x, top - fs - 4 * k), U32(pal.accent), l.section.c_str());
            }
        }

    // The notes: a bar at each pitch for as long as it's held. Ahead of
    // the line they're the voice's colour; what's been sung is paler; the
    // one being sung glows. A short wire joins notes sung on one syllable.
    dl->PushClipRect(ImVec2(left, top - 2 * k), ImVec2(right, bottom + 2 * k), true);
    const float round = 0;
    for (double o : offsets) {
        const double from = d.now - o - past - c.longest, to = d.now - o + d.ahead;
        auto it = std::lower_bound(c.notes.begin(), c.notes.end(), from, [](const SingNote& n, double s) { return n.sec < s; });
        for (; it != c.notes.end() && it->sec <= to; ++it) {
            const SingNote& n = *it;
            if (!inLoop(n.sec)) continue;
            const double t0 = n.sec + o - d.now, t1 = n.endSec + o - d.now;
            if (t1 < -past) continue;
            const float x0 = xOf(t0), x1 = std::max(xOf(t1) - 2 * k, x0 + 4 * k), y = yOf(n.pitch);
            ImVec2 a(std::round(x0), std::round(y - barH / 2)), b(std::round(x1), std::round(y + barH / 2));
            const bool now = t0 <= 0 && t1 > 0, done = t1 <= 0;
            // Joined on from the note before it, sung on the same syllable.
            if (it != c.notes.begin() && n.syllable >= 0 && std::prev(it)->syllable == n.syllable && c.syllables[size_t(n.syllable)].sec < n.sec - 1e-6) {
                const SingNote& p = *std::prev(it);
                if (n.sec - p.endSec < 0.3) {
                    const float px = std::round(xOf(p.endSec + o - d.now) - 2 * k), py = yOf(p.pitch);
                    dl->AddLine(ImVec2(px, py), ImVec2(a.x, y), U32(done ? Mixed(voice, pal.paper, 0.5f) : voice, 0.7f), std::max(1.5f, 2.5f * k));
                }
            }
            if (now) fx::Halo(dl, a, b, 10 * k, U32(lit, light ? 0.35f : 0.5f));
            ImVec4 body = done ? Mixed(voice, pal.paper, light ? 0.55f : 0.6f) : now ? lit : voice;
            fx::VGradient(dl, a, b, U32(Mixed(body, kWhite, light ? 0.18f : 0.28f)), U32(Mixed(body, kBlack, 0.08f)));
            // The part sung so far of the note being sung, brighter.
            if (now) dl->AddRectFilled(a, ImVec2(std::round(lineX), b.y), U32(kWhite, light ? 0.25f : 0.18f), round, ImDrawFlags_RoundCornersLeft);
            dl->AddRect(a, b, U32(Mixed(body, light ? kBlack : kWhite, 0.3f), done ? 0.4f : 0.8f), round, 0, 1);
            // The note's name on it, if wanted and there's room.
            if (d.names && barH >= 12 * k) {
                std::string name = NoteName(n.pitch, false);
                const float fs = std::round(std::min(barH * 0.75f, 14 * k));
                ImVec2 ts = nf->CalcTextSizeA(fs, 1e9f, 0, name.c_str());
                if (ts.x + 6 * k < b.x - a.x)
                    dl->AddText(nf, fs, ImVec2(std::round(a.x + 4 * k), std::round(y - ts.y / 2)), IM_COL32(17, 17, 20, done ? 150 : 255), name.c_str());
            }
            // Its syllable under it, where one starts.
            if (n.syllable >= 0) {
                const SingSyllable& s = c.syllables[size_t(n.syllable)];
                if (std::fabs(s.sec - n.sec) < 1e-6 && !s.text.empty()) {
                    const float fs = std::round(13 * k);
                    dl->AddText(lf, fs, ImVec2(a.x, b.y + 3 * k), U32(done ? pal.muted : pal.text, done ? 0.6f : 0.85f), s.text.c_str());
                }
            }
        }
    }
    dl->PopClipRect();

    // The line where the song is now.
    fx::GlowV(dl, lineX, top, bottom, 10 * k, U32(pal.accent, light ? 0.15f : 0.25f));
    dl->AddRectFilled(ImVec2(lineX - std::round(1 * k), top), ImVec2(lineX + std::round(1 * k), bottom), U32(pal.accent, 0.9f));

    if (!words) return;
    // The lyrics: the line being sung (or next to come) large, each
    // syllable filling with the voice's colour as it's sung; the line
    // after it smaller underneath.
    const float panelTop = std::round(pos.y + size.y - lyricH - 4 * k);
    {
        const ImVec4 shade = light ? Mixed(pal.card, kBlack, 0.04f) : Mixed(pal.paper, kBlack, 0.25f);
        fx::VGradient(dl, ImVec2(pos.x, panelTop), ImVec2(pos.x + size.x, pos.y + size.y), U32(shade, 0), U32(shade, 0.9f));
    }
    const int li = LineAt(c, d.now);
    // A line comes up two bars before it's sung, not before.
    if (li < 0 || d.now < LineLead(c, li)) return;
    const float bigSize = std::round(std::clamp(size.x / 34, 20 * k, 34 * k)), smallSize = std::round(bigSize * 0.66f);
    const float y0 = std::round(panelTop + lyricH * 0.22f), y1 = std::round(y0 + bigSize + 12 * k);
    auto drawLine = [&](int i, float y, float fs, bool active) {
        const SingLine& l = c.lines[size_t(i)];
        // The pieces of the line, each with how far through it's sung.
        struct Piece {
            std::string text;
            float sung = 0;
        };
        std::vector<Piece> pieces;
        if (!l.text.empty()) {
            pieces.push_back({l.text, active ? float(std::clamp((d.now - l.sec) / std::max(0.05, l.endSec - l.sec), 0.0, 1.0)) : 0.0f});
        } else {
            for (int s = l.first; s < l.first + l.count; s++) {
                const SingSyllable& sy = c.syllables[size_t(s)];
                float f = 0;
                if (active) f = float(std::clamp((d.now - sy.sec) / std::max(0.05, sy.endSec - sy.sec), 0.0, 1.0));
                pieces.push_back({sy.text + (sy.joined || s == l.first + l.count - 1 ? "" : " "), f});
            }
        }
        float w = 0;
        for (const auto& p : pieces) w += big->CalcTextSizeA(fs, 1e9f, 0, p.text.c_str()).x;
        float x = std::round(pos.x + (size.x - std::min(w, size.x - 20 * k)) / 2);
        const ImVec4 base = active ? pal.text : pal.muted;
        for (const auto& p : pieces) {
            const float pw = big->CalcTextSizeA(fs, 1e9f, 0, p.text.c_str()).x;
            dl->AddText(big, fs, ImVec2(x, y), U32(base, active ? 0.95f : 0.7f), p.text.c_str());
            if (p.sung > 0) {
                // The sung part over it, in the voice's colour, wiping across.
                dl->PushClipRect(ImVec2(x, y - 4 * k), ImVec2(x + pw * p.sung, y + fs + 6 * k), true);
                dl->AddText(big, fs, ImVec2(x, y), U32(lit), p.text.c_str());
                dl->PopClipRect();
            }
            x += pw;
        }
    };
    drawLine(li, y0, bigSize, true);
    // The line after it underneath, if it comes up by the time this one ends.
    if (li + 1 < int(c.lines.size()) && LineLead(c, li + 1) <= c.lines[size_t(li)].endSec) drawLine(li + 1, y1, smallSize, false);
    // Before a line starts: how long until it does, as a bar running down.
    const SingLine& l = c.lines[size_t(li)];
    const double wait = l.sec - d.now, lead = l.sec - LineLead(c, li);
    if (wait > 0 && lead > 0.05) {
        const float bw = 120 * k, f = float(std::min(1.0, wait / lead));
        const float bx = std::round(pos.x + (size.x - bw) / 2), by = std::round(y0 - 12 * k);
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + std::round(3 * k)), U32(pal.staff, 0.3f), 2 * k);
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw * f, by + std::round(3 * k)), U32(lit, 0.9f), 2 * k);
    }
}

}  // namespace fw
