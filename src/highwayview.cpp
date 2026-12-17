#include "highwayview.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace fw {

namespace {

ImVec4 hex(unsigned v, float a = 1) {
    return ImVec4(float((v >> 16) & 0xFF) / 255, float((v >> 8) & 0xFF) / 255, float(v & 0xFF) / 255, a);
}

ImVec4 mix(ImVec4 a, ImVec4 b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

const char* kNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};

// The frets with dots on a guitar's neck.
bool inlay(int fret) {
    int f = fret % 12;
    return f == 0 || f == 3 || f == 5 || f == 7 || f == 9;
}

// One gem to draw, at t seconds from the hit line; o is what was added to
// its time to bring it round again in a loop.
struct Item {
    double t, end, o;
    const Gem* g;
};

// Writing beside a gem, kept until the gems are drawn so it lies over
// them, the nearest first so that far ones give way where they'd collide.
struct Label {
    double t;
    ImVec2 at, size;
    float font;
    ImU32 col;
    const std::string* text;
};

}  // namespace

ImVec4 LaneColour(int string, int strings, Theme theme) {
    static const unsigned six[6] = {0xF05A5E, 0xF2C94C, 0x4C9BF2, 0xF2994A, 0x5CCB7A, 0xB58CF8};
    static const unsigned low[2] = {0x45C8C8, 0xF27EC0};
    int i = string - 1 - std::max(0, strings - 6);
    unsigned c = i >= 0 ? six[std::min(i, 5)] : low[std::min(-i - 1, 1)];
    ImVec4 v = hex(c);
    if (theme == Theme::Light) v = mix(v, ImVec4(0, 0, 0, 1), 0.22f);
    return v;
}

namespace {

// The scrolling style: a tab staff, highest string at the top, the song
// coming in from the right to a still play line on the left.
void drawScroll(ImDrawList* dl, ImVec2 pos, ImVec2 size, const HighwayDraw& d) {
    const Palette& pal = PaletteOf(d.theme);
    const float k = d.k;
    const Highway& hw = *d.hw;
    const int n = hw.strings;
    const bool light = d.theme == Theme::Light;
    ImFont* lf = d.label ? d.label : ImGui::GetFont();
    ImFont* ff = d.fret ? d.fret : ImGui::GetFont();
    const ImVec4 dark = hex(0x111114);

    // The staff: rows as tall as fit, the play line a fifth of the way in.
    const float topRoom = 64 * k, bottomRoom = 40 * k;
    const float row = std::clamp((size.y - topRoom - bottomRoom) / float(n), 24 * k, 62 * k);
    const float staffH = row * float(n - 1);
    const float y0 = pos.y + topRoom + std::max(0.0f, (size.y - topRoom - bottomRoom - staffH) / 2);
    auto yOf = [&](int s) { return y0 + row * float(n - s); };  // string n (the highest) at the top
    const float left = pos.x + 56 * k, right = pos.x + size.x - 16 * k;
    const float hitX = pos.x + std::clamp(size.x * 0.18f, 120 * k, 300 * k);
    const double past = -(hitX - left) / std::max(1.0f, right - hitX) * d.ahead;
    const float pps = (right - hitX) / float(d.ahead);  // pixels a second
    auto xOf = [&](double t) { return hitX + float(t) * pps; };
    const float top = yOf(n) - row * 0.6f, bottom = yOf(1) + row * 0.6f;

    // Times to draw, as the other styles: a loop comes round again.
    std::vector<double> offsets{0};
    bool loop = d.looping && d.selection && d.selB > d.selA + 0.05;
    if (loop) {
        double len = d.selB - d.selA;
        for (int i = 1; i < 16 && i * len < d.ahead + len; i++) offsets.push_back(i * len);
    }
    auto inLoop = [&](double sec) { return !loop || (sec >= d.selA - 1e-6 && sec < d.selB - 1e-6); };

    // The staff's ground, and the selection on it.
    ImVec4 surf = light ? mix(pal.card, ImVec4(0, 0, 0, 1), 0.04f) : mix(pal.paper, ImVec4(1, 1, 1, 1), d.theme == Theme::Oled ? 0.06f : 0.045f);
    dl->AddRectFilled(ImVec2(left, top), ImVec2(right, bottom), U32(surf));
    if (d.selection)
        for (double o : offsets) {
            double a = std::max(past, d.selA + o - d.now), b = std::min(d.ahead, d.selB + o - d.now);
            if (b > a) dl->AddRectFilled(ImVec2(xOf(a), top), ImVec2(xOf(b), bottom), U32(pal.select, 0.6f));
            if (loop && o > 0) {
                double t = d.selA + o - d.now;
                if (t > past && t < d.ahead) dl->AddLine(ImVec2(xOf(t), top - 6 * k), ImVec2(xOf(t), bottom + 6 * k), U32(pal.accent, 0.8f), 2.5f * k);
            }
        }
    // Past the play line it dims.
    dl->AddRectFilled(ImVec2(left, top), ImVec2(hitX, bottom), U32(pal.paper, 0.45f));

    // Strings, thicker low, with their names at the left.
    for (int s = 1; s <= n; s++) {
        ImVec4 c = LaneColour(s, n, d.theme);
        dl->AddLine(ImVec2(left, yOf(s)), ImVec2(right, yOf(s)), U32(c, 0.45f), (1.0f + 0.3f * float(n - s)) * k);
        int pitch = hw.tuning[size_t(s - 1)];
        const char* name = kNames[((pitch % 12) + 12) % 12];
        ImVec2 ts = lf->CalcTextSizeA(15 * k, 1e9f, 0, name);
        dl->AddText(lf, 15 * k, ImVec2(left - ts.x - 12 * k, yOf(s) - ts.y / 2), U32(c, 0.9f), name);
    }

    // Bar and beat lines, bar numbers and sections over them, chord names
    // and hand positions above the staff.
    float labelY = top - 22 * k, chordY = top - 44 * k;
    float lastRight = -1e9f;
    for (double o : offsets) {
        double lo = d.now - o + past, hi = d.now - o + d.ahead;
        auto it = std::lower_bound(hw.lines.begin(), hw.lines.end(), lo, [](const HighwayLine& l, double v) { return l.sec < v; });
        for (; it != hw.lines.end() && it->sec <= hi; ++it) {
            if (!inLoop(it->sec)) continue;
            float x = xOf(it->sec + o - d.now);
            if (it->barStart) {
                dl->AddLine(ImVec2(x, top), ImVec2(x, bottom), U32(pal.staff, 0.95f), 2 * k);
                char buf[16];
                std::snprintf(buf, sizeof buf, "%d", it->bar + 1);
                dl->AddText(lf, 13 * k, ImVec2(x + 4 * k, top - 17 * k), U32(pal.muted), buf);
                if (!it->section.empty()) {
                    ImVec2 ts = lf->CalcTextSizeA(16 * k, 1e9f, 0, it->section.c_str());
                    float sx = std::max(x + 30 * k, lastRight + 8 * k);
                    dl->AddText(lf, 16 * k, ImVec2(sx, chordY - 4 * k), U32(pal.accent), it->section.c_str());
                    lastRight = sx + ts.x;
                }
            } else {
                dl->AddLine(ImVec2(x, top), ImVec2(x, bottom), U32(pal.staff, 0.3f), 1 * k);
            }
        }
        auto ct = std::lower_bound(hw.chords.begin(), hw.chords.end(), lo, [](const HighwayChord& c, double v) { return c.sec < v; });
        for (; ct != hw.chords.end() && ct->sec <= hi; ++ct)
            if (inLoop(ct->sec)) dl->AddText(lf, 16 * k, ImVec2(xOf(ct->sec + o - d.now) - 4 * k, labelY - 4 * k), U32(pal.text, 0.9f), ct->name.c_str());
        for (size_t i = 0; i < hw.positions.size(); i++) {
            const HandPosition& hp = hw.positions[i];
            if (hp.sec < lo || hp.sec > hi || !inLoop(hp.sec) || (i > 0 && hw.positions[i - 1].fret == hp.fret)) continue;
            char buf[16];
            std::snprintf(buf, sizeof buf, "%dfr", hp.fret);
            float x = xOf(hp.sec + o - d.now);
            ImVec2 ts = lf->CalcTextSizeA(13 * k, 1e9f, 0, buf);
            dl->AddText(lf, 13 * k, ImVec2(x - ts.x / 2, bottom + 6 * k), U32(pal.accent, 0.85f), buf);
        }
    }

    // The notes in view.
    std::vector<Item> items;
    for (double o : offsets) {
        double lo = d.now - o + past - hw.longest, hi = d.now - o + d.ahead + 0.2;
        auto it = std::lower_bound(hw.gems.begin(), hw.gems.end(), lo, [](const Gem& g, double v) { return g.sec < v; });
        for (; it != hw.gems.end() && it->sec <= hi; ++it) {
            if (!inLoop(it->sec)) continue;
            double t = it->sec + o - d.now, e = std::min(it->endSec, loop ? d.selB : it->endSec) + o - d.now;
            if (e < past && t < past) continue;
            items.push_back({t, e, o, &*it});
        }
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.t < b.t; });

    // What's sounding on each string now.
    std::vector<int> sounding(size_t(n + 1), -1);
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].t <= 0.0 && (items[i].end > 0.0 || items[i].t > -0.08)) sounding[size_t(items[i].g->string)] = int(i);

    const float gh = row * 0.74f, baseW = std::max(gh * 1.25f, 30 * k);
    // Each note's width: no wider than the gap to the next on its string.
    std::vector<float> width(items.size(), baseW);
    std::vector<double> nextT(items.size(), 1e9);  // when the next note on the same string comes
    {
        std::vector<int> lastOn(size_t(n + 1), -1);
        for (size_t i = 0; i < items.size(); i++) {
            int s = items[i].g->string;
            if (items[i].g->grace) {
                width[i] = baseW * 0.55f;
                continue;
            }
            if (lastOn[size_t(s)] >= 0) {
                size_t j = size_t(lastOn[size_t(s)]);
                float gap = float(items[i].t - items[j].t) * pps;
                width[j] = std::min(width[j], std::max(6 * k, gap - 3 * k));
                nextT[j] = items[i].t;
            }
            lastOn[size_t(s)] = int(i);
        }
    }

    // Sustains, along their string.
    for (size_t i = 0; i < items.size(); i++) {
        const Item& it = items[i];
        const Gem& g = *it.g;
        if (it.end - it.t < 0.2 || g.dead || g.grace) continue;
        double a = std::max(0.0, it.t), b = std::min(d.ahead, it.end);
        if (b <= a) continue;
        ImVec4 c = LaneColour(g.string, n, d.theme);
        float y = yOf(g.string), th = gh * 0.32f;
        if (!g.vibrato) {
            dl->AddRectFilled(ImVec2(xOf(a), y - th / 2), ImVec2(xOf(b), y + th / 2), U32(c, g.ghost ? 0.25f : 0.45f));
        } else {
            std::vector<ImVec2> pts;
            int steps = std::max(4, int((xOf(b) - xOf(a)) / (3 * k)));
            for (int j = 0; j <= steps; j++) {
                float x = xOf(a) + (xOf(b) - xOf(a)) * float(j) / float(steps);
                float wob = std::sin((x - hitX + float(d.now) * pps) * 0.12f / k) * th * 0.6f;
                pts.push_back(ImVec2(x, y + wob));
            }
            dl->AddPolyline(pts.data(), int(pts.size()), U32(c, 0.7f), 0, std::max(1.5f, th * 0.55f));
        }
    }

    // Legato: a wire from the note it comes from.
    for (const auto& it : items) {
        const Gem& g = *it.g;
        if (!g.legato || g.from < 0 || g.from >= int(hw.gems.size())) continue;
        const Gem& f = hw.gems[size_t(g.from)];
        float xa = xOf(f.sec + it.o - d.now), xb = xOf(it.t);
        if (xb < left || xa > right) continue;
        float ya = yOf(f.string), yb = yOf(g.string);
        ImVec4 c = LaneColour(g.string, n, d.theme);
        ImVec2 mid((xa + xb) / 2, std::min(ya, yb) - row * 0.45f);
        dl->AddBezierQuadratic(ImVec2(xa, ya - gh * 0.3f), mid, ImVec2(xb, yb - gh * 0.3f), U32(c, it.t < 0 ? 0.3f : 0.7f), 1.6f * k);
    }

    // Chords: a frame round the notes struck together.
    for (size_t i = 0; i < items.size();) {
        size_t j = i;
        int lo = 99, hi = 0;
        float w = baseW;
        while (j < items.size() && std::fabs(items[j].t - items[i].t) < 1e-4) {
            if (!items[j].g->grace) {
                lo = std::min(lo, items[j].g->string);
                hi = std::max(hi, items[j].g->string);
                w = std::min(w, width[j]);
            }
            j++;
        }
        double t = items[i].t;
        if (hi > lo && t > past && t <= d.ahead) {
            float x = xOf(t), pad = 4 * k;
            float fade = t < 0 ? 0.4f : 1;
            ImVec2 a(x - w / 2 - pad, yOf(hi) - gh / 2 - pad), b(x + w / 2 + pad, yOf(lo) + gh / 2 + pad);
            dl->AddRectFilled(a, b, U32(pal.ink, 0.07f * fade));
            dl->AddRect(a, b, U32(pal.ink, 0.4f * fade), 0, 0, 1.2f * k);
        }
        i = j;
    }

    // The play line.
    dl->AddRectFilled(ImVec2(hitX - 1.5f * k, top - 10 * k), ImVec2(hitX + 1.5f * k, bottom + 10 * k), U32(pal.accent));
    for (int s = 1; s <= n; s++) {
        ImVec4 c = LaneColour(s, n, d.theme);
        float y = yOf(s), hw2 = baseW / 2 + 3 * k, hh = gh / 2 + 3 * k;
        dl->AddRect(ImVec2(hitX - hw2, y - hh), ImVec2(hitX + hw2, y + hh), U32(c, sounding[size_t(s)] >= 0 ? 0.95f : 0.35f), 0, 0, 1.5f * k);
    }

    // The notes, furthest first so nearer ones lie on top.
    std::vector<float> detailEnd(size_t(n + 1), -1e9f);
    std::vector<std::pair<ImVec2, size_t>> details;  // drawn after, over the notes
    for (size_t idx = items.size(); idx-- > 0;) {
        const Item& it = items[idx];
        const Gem& g = *it.g;
        if (it.t > d.ahead + 0.1 || it.t < past) continue;
        float w = width[idx], h = g.grace ? gh * 0.7f : gh;
        double t = it.t;
        float alpha = 1;
        bool lit = false;
        if (t <= 0) {
            // Struck: it waits on the play line while it rings, unless the
            // next note on the string is already arriving; then it goes.
            if (sounding[size_t(g.string)] == int(idx) && it.end > 0 && xOf(nextT[idx]) - hitX > w + 2 * k) {
                t = 0;
                lit = true;
            } else {
                alpha = std::clamp(float(1 - t / past), 0.0f, 1.0f) * 0.45f;
            }
        }
        float x = xOf(t), y = yOf(g.string);
        if (g.grace) x -= w * 0.6f;
        ImVec4 c = LaneColour(g.string, n, d.theme);
        ImVec4 fill = g.dead ? mix(pal.muted, ImVec4(0.5f, 0.5f, 0.5f, 1), 0.3f) : c;
        if (g.ghost) alpha *= 0.55f;
        ImVec2 a(x - w / 2, y - h / 2), b(x + w / 2, y + h / 2);
        if (g.legato) {
            // Not picked: slimmer, no bright top.
            a.y += h * 0.12f;
            b.y -= h * 0.12f;
        }
        if (lit) dl->AddRectFilled(ImVec2(a.x - 5 * k, a.y - 5 * k), ImVec2(b.x + 5 * k, b.y + 5 * k), U32(c, 0.3f));
        bool open = g.fret == 0 && !g.dead;
        if (open) {
            dl->AddRectFilled(a, b, U32(light ? pal.card : dark, 0.9f * alpha));
            dl->AddRect(a, b, U32(fill, alpha), 0, 0, 2.5f * k);
        } else {
            dl->AddRectFilled(a, b, U32(fill, alpha));
            if (!g.legato) dl->AddRectFilled(a, ImVec2(b.x, a.y + std::max(1.0f, h * 0.13f)), U32(mix(fill, ImVec4(1, 1, 1, 1), 0.45f), alpha));
            if (g.palmMute) dl->AddRect(a, b, U32(dark, 0.7f * alpha), 0, 0, 2 * k);
            if (g.tap) dl->AddRect(ImVec2(a.x - 2 * k, a.y - 2 * k), ImVec2(b.x + 2 * k, b.y + 2 * k), U32(pal.ink, alpha), 0, 0, 2 * k);
        }
        if (!g.repeat || lit) {
            float fs = (b.y - a.y) * (g.text.size() > 2 ? 0.78f : 0.9f);
            ImVec2 ts = ff->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            if (ts.x > w * 0.94f) {
                fs *= w * 0.94f / ts.x;
                ts = ff->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            }
            if (fs >= 8 * k) {
                ImFont* tf = d.fretLarge && fs > ff->FontSize * 1.15f ? d.fretLarge : ff;
                if (tf != ff) ts = tf->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
                dl->AddText(tf, fs, ImVec2(x - ts.x / 2, y - ts.y / 2), open ? U32(c, alpha) : U32(dark, alpha), g.text.c_str());
            }
        }
        // How it's reached, small at its top left.
        if (!g.mark.empty() && alpha > 0.5f) {
            ImVec2 ts = lf->CalcTextSizeA(12 * k, 1e9f, 0, g.mark.c_str());
            dl->AddText(lf, 12 * k, ImVec2(a.x - ts.x - 2 * k, a.y - ts.y * 0.55f), U32(mix(c, pal.text, 0.5f), alpha), g.mark.c_str());
        }
        if (!g.detail.empty() && alpha > 0.5f) details.push_back({ImVec2(x, a.y), idx});
    }
    // What's done with each note, above it, nearest first; ones that would
    // run into the one before on the string are left out.
    std::sort(details.begin(), details.end(), [](const auto& a, const auto& b) { return a.first.x < b.first.x; });
    for (const auto& [at, idx] : details) {
        const Gem& g = *items[idx].g;
        ImVec2 ts = lf->CalcTextSizeA(12 * k, 1e9f, 0, g.detail.c_str());
        float x = at.x - ts.x / 2;
        float& end = detailEnd[size_t(g.string)];
        if (x < end + 4 * k) continue;
        end = x + ts.x;
        ImVec4 c = LaneColour(g.string, n, d.theme);
        dl->AddText(lf, 12 * k, ImVec2(x, at.y - ts.y - 1 * k), U32(mix(c, pal.text, 0.45f)), g.detail.c_str());
    }

    // Nothing coming: say when the next note is.
    bool coming = false;
    for (const auto& it : items)
        if (it.t > 0) coming = true;
    if (!coming && !loop)
        if (const Gem* next = NextGem(hw, d.now)) {
            int bars = BarsBetween(hw, d.now, next->sec);
            char buf[64];
            if (bars > 1) std::snprintf(buf, sizeof buf, "Next note in %d bars, at bar %d", bars, next->bar + 1);
            else std::snprintf(buf, sizeof buf, "Next note at bar %d", next->bar + 1);
            ImVec2 ts = lf->CalcTextSizeA(17 * k, 1e9f, 0, buf);
            dl->AddText(lf, 17 * k, ImVec2((hitX + right) / 2 - ts.x / 2, (top + bottom) / 2 - ts.y / 2), U32(pal.muted), buf);
        }
}

}  // namespace

void DrawHighway(ImDrawList* dl, ImVec2 pos, ImVec2 size, const HighwayDraw& d) {
    const Palette& pal = PaletteOf(d.theme);
    const float k = d.k;
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), U32(pal.paper));
    if (!d.hw || d.hw->strings == 0) {
        const char* msg = "No highway for drums: pick a stringed track (Tab)";
        ImVec2 ts = ImGui::CalcTextSize(msg);
        dl->AddText(ImVec2(pos.x + (size.x - ts.x) / 2, pos.y + (size.y - ts.y) / 2), U32(pal.muted), msg);
        return;
    }
    if (d.scroll) {
        dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);
        drawScroll(dl, pos, size, d);
        if (!d.title.empty()) dl->AddText(d.label ? d.label : ImGui::GetFont(), 15 * d.k, ImVec2(pos.x + 14 * d.k, pos.y + 10 * d.k), U32(pal.muted), d.title.c_str());
        dl->PopClipRect();
        return;
    }
    const Highway& hw = *d.hw;
    const int n = hw.strings;
    const bool fb = d.fretboard;
    dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);

    // Lanes: the highway is the strings side by side. Fretboard: the
    // highway is the neck's frets side by side, and each string is a
    // height above it, lowest string lowest.
    float stackH = fb ? std::clamp(size.y * 0.3f, 100 * k, 240 * k) : 0;
    float bottom = fb ? std::clamp(size.y * 0.07f, 34 * k, 44 * k) : std::clamp(size.y * 0.16f, 56 * k, 96 * k);
    float lift = stackH * 0.3f;  // room at the top for far notes' heights
    Perspective P = MakePerspective(pos.x, pos.y + lift, size.x, size.y - lift, bottom, d.ahead);
    if (fb) P.halfW = size.x * 0.40f;
    const double past = -0.2 * d.ahead;  // how far past the hit line the highway is drawn
    const float laneW = 2 * P.halfW / float(n);
    const float fretLo = d.fretLo, fretHi = std::max(d.fretHi, d.fretLo + 1);
    const float fretW = 2 * P.halfW / (fretHi - fretLo);
    auto wireAcross = [&](float w) { return -1 + 2 * (w - fretLo) / (fretHi - fretLo); };
    auto heightOf = [&](int s) { return stackH * (0.14f + 0.86f * float(s - 1) / float(std::max(1, n - 1))); };
    const float stringGap = n > 1 ? stackH * 0.86f / float(n - 1) : stackH * 0.5f;
    // Where the hand is at a time, for open strings: they're drawn across
    // it, or as near to it as the frets shown go. Its middle, and how
    // wide it is on the highway.
    auto handAt = [&](double sec, float& width) -> float {
        float span = 3.6f, mid = (fretLo + fretHi) / 2;
        int i = PositionAt(hw, sec + 1e-6);
        if (i < 0 && !hw.positions.empty()) i = 0;
        if (i >= 0) {
            const HandPosition& p = hw.positions[size_t(i)];
            span = float(p.span) * 0.92f;
            mid = float(p.fret - 1) + float(p.span) / 2;
        }
        span = std::min(span, (fretHi - fretLo) * 0.8f);
        width = fretW * span;
        float half = span / (fretHi - fretLo);
        return std::clamp(wireAcross(mid), -1 + half, 1 - half);
    };
    // Where a note is drawn, t seconds ahead.
    auto place = [&](const Gem& g, double t) -> ImVec2 {
        // In a lane, a grace note keeps to the left, clear of the number
        // of the note it leads to.
        if (!fb) return ImVec2(P.X(LaneAcross(g.string, n) - (g.grace ? 0.62f / float(n) : 0), t), P.Y(t));
        float w = 0;
        float across = g.fret == 0 ? handAt(g.sec, w) : wireAcross(float(g.fret) - 0.5f);
        return ImVec2(P.X(across, t), P.Y(t) - heightOf(g.string) * P.Scale(t));
    };
    // A note's size at the hit line. Notes that aren't picked are
    // narrower, so the ones to pick stand out.
    const float baseH = fb ? std::min(stringGap * 0.8f, fretW * 0.5f) : laneW * 0.4f;
    auto baseW = [&](const Gem& g) {
        if (!fb) return laneW * (g.grace ? 0.3f : g.legato ? 0.58f : 0.74f);
        if (g.fret == 0) {  // an open string spans the hand
            float w = 0;
            handAt(g.sec, w);
            return w;
        }
        return std::min(fretW * 0.8f, baseH * 2.4f) * (g.grace ? 0.65f : g.legato ? 0.8f : 1.0f);
    };
    bool light = d.theme == Theme::Light;
    ImFont* lf = d.label ? d.label : ImGui::GetFont();
    ImFont* ff = d.fret ? d.fret : ImGui::GetFont();
    auto quad = [&](float l, float r, double a, double b, ImU32 col) {
        dl->AddQuadFilled(ImVec2(P.X(l, a), P.Y(a)), ImVec2(P.X(r, a), P.Y(a)), ImVec2(P.X(r, b), P.Y(b)), ImVec2(P.X(l, b), P.Y(b)), col);
    };

    // The highway's surface, fading into the distance, in strips.
    {
        ImVec4 surf = light ? mix(pal.card, ImVec4(0, 0, 0, 1), 0.05f) : mix(pal.paper, ImVec4(1, 1, 1, 1), d.theme == Theme::Oled ? 0.06f : 0.05f);
        const int strips = 32;
        double t0 = past, t1 = d.ahead;
        for (int i = 0; i < strips; i++) {
            double a = t0 + (t1 - t0) * i / strips, b = t0 + (t1 - t0) * (i + 1) / strips;
            float alpha = 1 - std::pow(float(std::max(0.0, b) / d.ahead), 3.0f);
            ImVec4 c = surf;
            c.w = std::clamp(alpha, 0.0f, 1.0f);
            quad(-1, 1, a, b, U32(c));
        }
        ImU32 edge = U32(pal.staff, 0.9f);
        dl->AddLine(ImVec2(P.X(-1, past), P.Y(past)), ImVec2(P.X(-1, d.ahead), P.Y(d.ahead)), edge, 1.5f * k);
        dl->AddLine(ImVec2(P.X(1, past), P.Y(past)), ImVec2(P.X(1, d.ahead), P.Y(d.ahead)), edge, 1.5f * k);
    }

    // Times to draw: in a loop, the loop's start comes round again after
    // its end, as many times as fit.
    std::vector<double> offsets{0};
    bool loop = d.looping && d.selection && d.selB > d.selA + 0.05;
    if (loop) {
        double len = d.selB - d.selA;
        for (int i = 1; i < 8 && i * len < d.ahead + len; i++) offsets.push_back(i * len);
    }
    auto inLoop = [&](double sec) { return !loop || (sec >= d.selA - 1e-6 && sec < d.selB - 1e-6); };

    // The selection, shaded on the surface.
    if (d.selection) {
        for (double o : offsets) {
            double a = std::max(past, d.selA + o - d.now), b = std::min(d.ahead, d.selB + o - d.now);
            if (b <= a) continue;
            quad(-1, 1, a, b, U32(pal.select, 0.6f));
            if (loop && o > 0) {
                double t = d.selA + o - d.now;
                if (t > past && t < d.ahead)
                    dl->AddLine(ImVec2(P.X(-1, t), P.Y(t)), ImVec2(P.X(1, t), P.Y(t)), U32(pal.accent, 0.8f), 2.5f * k * P.Scale(t));
            }
        }
    }

    // The hand positions in view: each from a time to a time ahead.
    struct Span {
        double a, b;
        const HandPosition* p;
        bool moved;  // the hand got here from somewhere else, at a
    };
    std::vector<Span> spans;
    for (double o : offsets) {
        double lo = d.now - o + past, hi = d.now - o + d.ahead;
        for (int i = std::max(0, PositionAt(hw, lo)); i < int(hw.positions.size()) && hw.positions[size_t(i)].sec < hi; i++) {
            const HandPosition& p = hw.positions[size_t(i)];
            double a = p.sec, b = i + 1 < int(hw.positions.size()) ? hw.positions[size_t(i + 1)].sec : 1e18;
            bool moved = i > 0 && hw.positions[size_t(i - 1)].fret != p.fret && a >= lo && inLoop(a);
            if (loop) {
                a = std::max(a, d.selA);
                b = std::min(b, d.selB);
            }
            a = std::max(a, lo);
            b = std::min(b, hi);
            if (b > a) spans.push_back({a + o - d.now, b + o - d.now, &p, moved});
        }
    }

    if (!fb) {
        // Strings, down the middle of each lane, thicker low.
        for (int s = 1; s <= n; s++) {
            ImVec4 c = LaneColour(s, n, d.theme);
            float th = (1.0f + 0.35f * float(n - s)) * k;
            const int seg = 8;
            for (int i = 0; i < seg; i++) {
                double a = past + (d.ahead - past) * i / seg, b = past + (d.ahead - past) * (i + 1) / seg;
                float fade = 1 - float(std::max(0.0, a) / d.ahead);
                dl->AddLine(ImVec2(P.X(LaneAcross(s, n), a), P.Y(a)), ImVec2(P.X(LaneAcross(s, n), b), P.Y(b)), U32(c, 0.30f * fade + 0.05f),
                            th * std::sqrt(P.Scale(a)));
            }
        }
    } else {
        // Where the hand sits, lit along the floor: it steps sideways
        // where the hand has to move.
        for (const Span& sp : spans) {
            float l = std::max(-1.0f, wireAcross(float(sp.p->fret - 1))), r = std::min(1.0f, wireAcross(float(sp.p->fret - 1 + sp.p->span)));
            if (r <= l) continue;  // off the frets shown
            const int seg = 6;
            for (int i = 0; i < seg; i++) {
                double a = sp.a + (sp.b - sp.a) * i / seg, b = sp.a + (sp.b - sp.a) * (i + 1) / seg;
                float fade = 1 - float(std::max(0.0, a) / d.ahead) * 0.8f;
                quad(l, r, a, b, U32(pal.accent, (light ? 0.13f : 0.11f) * fade));
                ImU32 side = U32(pal.accent, 0.45f * fade);
                float th = std::max(1.0f, 1.6f * k * P.Scale(a));
                dl->AddLine(ImVec2(P.X(l, a), P.Y(a)), ImVec2(P.X(l, b), P.Y(b)), side, th);
                dl->AddLine(ImVec2(P.X(r, a), P.Y(a)), ImVec2(P.X(r, b), P.Y(b)), side, th);
            }
            if (sp.moved && sp.a > 0)
                dl->AddLine(ImVec2(P.X(l, sp.a), P.Y(sp.a)), ImVec2(P.X(r, sp.a), P.Y(sp.a)), U32(pal.accent, 0.8f),
                            std::max(1.5f, 3 * k * P.Scale(sp.a)));
        }
        // Fret wires along the floor, the nut double.
        for (int w = int(std::ceil(fretLo)); w <= int(std::floor(fretHi)); w++) {
            float ac = wireAcross(float(w));
            const int seg = 8;
            for (int i = 0; i < seg; i++) {
                double a = past + (d.ahead - past) * i / seg, b = past + (d.ahead - past) * (i + 1) / seg;
                float fade = 1 - float(std::max(0.0, a) / d.ahead);
                dl->AddLine(ImVec2(P.X(ac, a), P.Y(a)), ImVec2(P.X(ac, b), P.Y(b)), U32(pal.staff, (w == 0 ? 0.9f : 0.45f) * fade + 0.05f),
                            (w == 0 ? 3.0f : 1.2f) * k * std::sqrt(P.Scale(a)));
            }
        }
    }

    // Bar and beat lines across, bar numbers and sections beside them.
    for (double o : offsets) {
        double lo = d.now - o + past, hi = d.now - o + d.ahead;
        auto it = std::lower_bound(hw.lines.begin(), hw.lines.end(), lo, [](const HighwayLine& l, double v) { return l.sec < v; });
        for (; it != hw.lines.end() && it->sec <= hi; ++it) {
            if (!inLoop(it->sec)) continue;
            double t = it->sec + o - d.now;
            float sc = P.Scale(t), y = P.Y(t);
            float fade = 1 - float(std::max(0.0, t) / d.ahead);
            if (it->barStart) {
                dl->AddLine(ImVec2(P.X(-1, t), y), ImVec2(P.X(1, t), y), U32(pal.staff, 0.9f * fade + 0.1f), std::max(1.0f, 2.2f * k * sc));
                float fs = std::max(12 * k, 15 * k * sc);
                char buf[16];
                std::snprintf(buf, sizeof buf, "%d", it->bar + 1);
                ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
                dl->AddText(lf, fs, ImVec2(P.X(-1, t) - ts.x - 10 * k * std::max(0.5f, sc), y - ts.y / 2), U32(pal.muted, 0.35f + 0.65f * fade), buf);
                if (!it->section.empty()) {
                    float ss = std::max(12 * k, 16 * k * sc);
                    ImVec2 ss2 = lf->CalcTextSizeA(ss, 1e9f, 0, it->section.c_str());
                    // Above the line, clear of a hand position named on it.
                    dl->AddText(lf, ss, ImVec2(P.X(1, t) + 12 * k * sc, y - ss2.y - 1 * k), U32(pal.accent, 0.35f + 0.65f * fade), it->section.c_str());
                }
            } else {
                dl->AddLine(ImVec2(P.X(-1, t), y), ImVec2(P.X(1, t), y), U32(pal.staff, 0.35f * fade), std::max(1.0f, 1.0f * k * sc));
            }
        }
        auto ct = std::lower_bound(hw.chords.begin(), hw.chords.end(), lo, [](const HighwayChord& c, double v) { return c.sec < v; });
        for (; ct != hw.chords.end() && ct->sec <= hi; ++ct) {
            if (!inLoop(ct->sec)) continue;
            double t = ct->sec + o - d.now;
            if (t < 0) continue;
            float sc = P.Scale(t), fs = 17 * k * std::max(0.6f, sc);
            float fade = 1 - float(t / d.ahead);
            ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, ct->name.c_str());
            float y = fb ? P.Y(t) - stackH * 1.05f * sc : P.Y(t);
            dl->AddText(lf, fs, ImVec2(P.X(-1, t) - ts.x - 44 * k * std::max(0.6f, sc), y - ts.y / 2), U32(pal.text, fade), ct->name.c_str());
        }
    }
    if (!fb) {
        // Lanes don't show where on the neck a note is, so each move of
        // the hand is named at the side: the fret its first finger goes to.
        for (const Span& sp : spans) {
            if (!sp.moved || sp.a < 0) continue;
            float sc = P.Scale(sp.a), y = P.Y(sp.a), fade = 1 - float(sp.a / d.ahead);
            float fs = std::max(12 * k, 15 * k * sc);
            char buf[16];
            std::snprintf(buf, sizeof buf, "%dfr", sp.p->fret);
            float x = P.X(1, sp.a);
            dl->AddLine(ImVec2(x, y), ImVec2(x + 8 * k * sc, y), U32(pal.accent, 0.4f + 0.6f * fade), std::max(1.5f, 3 * k * sc));
            dl->AddText(lf, fs, ImVec2(x + 12 * k * std::max(0.5f, sc), y + 1 * k), U32(pal.text, 0.3f + 0.6f * fade), buf);
        }
    }

    // The gems in view, far ones first so near ones draw over them.
    std::vector<Item> items;
    for (double o : offsets) {
        double lo = d.now - o + past - hw.longest, hi = d.now - o + d.ahead;
        auto it = std::lower_bound(hw.gems.begin(), hw.gems.end(), lo, [](const Gem& g, double v) { return g.sec < v; });
        for (; it != hw.gems.end() && it->sec <= hi; ++it) {
            if (!inLoop(it->sec)) continue;
            double t = it->sec + o - d.now, e = std::min(it->endSec, loop ? d.selB : it->endSec) + o - d.now;
            if (e < past && t < past) continue;
            items.push_back({t, e, o, &*it});
        }
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.t > b.t; });

    const ImVec4 dark = hex(0x111114);
    // What's sounding on each string now, for the hit line: a note stays
    // there while it rings (a moment at least), then goes.
    std::vector<const Gem*> sounding(size_t(n + 1), nullptr);
    bool coming = false;
    for (const auto& it : items) {
        if (it.t > 0) coming = true;
        if (it.t <= 0.0 && (it.end > 0.0 || it.t > -0.08) && !sounding[size_t(it.g->string)]) {
            sounding[size_t(it.g->string)] = it.g;
            coming = true;
        }
    }

    if (fb) {
        // Fret numbers along the front: the ones about to be played lit,
        // the ones with dots on the neck plainer than the rest.
        std::vector<bool> soon(64, false);
        for (const auto& it : items)
            if (it.t >= -0.05 && it.t < d.ahead * 0.35 && it.g->fret > 0 && it.g->fret < 64) soon[size_t(it.g->fret)] = true;
        for (int f = std::max(1, int(std::ceil(fretLo + 0.5f))); f <= int(std::floor(fretHi + 0.5f)) && f < 64; f++) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "%d", f);
            float fs = (soon[size_t(f)] ? 17 : 14) * k;
            ImFont* nf = soon[size_t(f)] && d.fret ? d.fret : lf;
            ImVec2 ts = nf->CalcTextSizeA(fs, 1e9f, 0, buf);
            float x = P.X(wireAcross(float(f) - 0.5f), 0);
            ImU32 col = soon[size_t(f)] ? U32(pal.accent) : inlay(f) ? U32(pal.text, 0.85f) : U32(pal.muted, 0.6f);
            dl->AddText(nf, fs, ImVec2(x - ts.x / 2, P.hitY + 10 * k), col, buf);
        }
        // The hand's frets now, marked under the front edge.
        for (const Span& sp : spans)
            if (sp.a <= 0 && sp.b > 0) {
                float l = P.X(std::max(-1.0f, wireAcross(float(sp.p->fret - 1))), 0);
                float r = P.X(std::min(1.0f, wireAcross(float(sp.p->fret - 1 + sp.p->span))), 0);
                if (r > l) dl->AddRectFilled(ImVec2(l, P.hitY + 2 * k), ImVec2(r, P.hitY + 6 * k), U32(pal.accent, 0.85f));
            }
        // The strings at the front, where notes are played.
        for (int s = 1; s <= n; s++) {
            ImVec4 c = LaneColour(s, n, d.theme);
            float y = P.hitY - heightOf(s);
            dl->AddLine(ImVec2(P.X(-1, 0), y), ImVec2(P.X(1, 0), y), U32(c, sounding[size_t(s)] ? 0.95f : 0.6f), (1.2f + 0.4f * float(n - s)) * k);
            int pitch = hw.tuning[size_t(s - 1)];
            const char* name = kNames[((pitch % 12) + 12) % 12];
            ImVec2 ts = lf->CalcTextSizeA(15 * k, 1e9f, 0, name);
            dl->AddText(lf, 15 * k, ImVec2(P.X(-1, 0) - ts.x - 10 * k, y - ts.y / 2), U32(c, 0.9f), name);
        }
        // A stem from each coming note down to its fret on the floor,
        // and a pad there: the floor is where to read when it's played.
        // A chord has one pad under its frame instead, drawn with it.
        for (const auto& it : items) {
            const Gem& g = *it.g;
            if (it.t <= 0 || it.t > d.ahead || g.fret == 0 || g.chord) continue;
            ImVec2 at = place(g, it.t);
            float sc = P.Scale(it.t), fy = P.Y(it.t), fade = 1 - float(it.t / d.ahead);
            ImVec4 c = LaneColour(g.string, n, d.theme);
            if (!g.repeat) dl->AddLine(ImVec2(at.x, at.y), ImVec2(at.x, fy), U32(c, 0.3f * fade), std::max(1.0f, 1.5f * k * sc));
            float mid = wireAcross(float(g.fret) - 0.5f), half = (g.repeat ? 0.2f : 0.36f) * 2 / (fretHi - fretLo);
            double deep = 0.006 * d.ahead;
            quad(mid - half, mid + half, it.t - deep, it.t + deep, U32(c, (light ? 0.6f : 0.5f) * fade));
        }
    }

    // Sustains first, under every gem.
    for (const auto& it : items) {
        const Gem& g = *it.g;
        if (it.end - it.t < 0.22 || g.dead || g.grace) continue;
        // On the fretboard a chord strummed again soon needn't be tied
        // to its last strum by six more lines.
        if (fb && g.repeat && g.chord && it.end - it.t < 0.6) continue;
        double a = std::max(0.0, it.t), b = std::min(d.ahead, it.end);
        if (b <= a) continue;
        ImVec4 c = LaneColour(g.string, n, d.theme);
        float tail = (fb ? baseH * 0.3f : laneW * 0.13f);
        float halfA = tail * P.Scale(a), halfB = tail * P.Scale(b);
        float alpha = g.ghost ? 0.25f : 0.5f;
        ImVec2 pa = place(g, a), pb = place(g, b);
        if (!g.vibrato) {
            if (fb)  // a ribbon at the string's height
                dl->AddQuadFilled(ImVec2(pa.x, pa.y - halfA), ImVec2(pa.x, pa.y + halfA), ImVec2(pb.x, pb.y + halfB), ImVec2(pb.x, pb.y - halfB),
                                  U32(c, alpha));
            else
                dl->AddQuadFilled(ImVec2(pa.x - halfA, pa.y), ImVec2(pa.x + halfA, pa.y), ImVec2(pb.x + halfB, pb.y), ImVec2(pb.x - halfB, pb.y),
                                  U32(c, alpha));
        } else {
            // Vibrato: the tail wobbles.
            std::vector<ImVec2> pts;
            int steps = std::max(4, int((b - a) / 0.03));
            for (int i = 0; i <= steps; i++) {
                double t = a + (b - a) * i / steps;
                float sc = P.Scale(t);
                float wob = std::sin(float((t + d.now) * 6.2831853 * 6)) * tail * 1.1f * sc;
                ImVec2 q = place(g, t);
                pts.push_back(fb ? ImVec2(q.x, q.y + wob) : ImVec2(q.x + wob, q.y));
            }
            dl->AddPolyline(pts.data(), int(pts.size()), U32(c, alpha + 0.2f), 0, std::max(1.5f, tail * 0.9f * P.Scale(a)));
        }
    }

    // Notes joined without picking: a wire from the one before on the
    // string, so a legato run reads as a chain.
    for (const auto& it : items) {
        const Gem& g = *it.g;
        if (g.from < 0 || it.t <= 0 || it.t > d.ahead) continue;
        const Gem& f = hw.gems[size_t(g.from)];
        if (!inLoop(f.sec)) continue;
        double tf = std::max(0.0, f.sec + it.o - d.now);
        if (tf >= it.t) continue;
        ImVec2 pa = place(f, tf), pb = place(g, it.t);
        float fade = 1 - float(it.t / d.ahead) * 0.6f;
        ImU32 col = U32(mix(LaneColour(g.string, n, d.theme), pal.text, 0.3f), 0.85f * fade);
        if (fb) {
            dl->AddLine(pa, pb, col, std::max(1.5f, 3.5f * k * P.Scale(it.t)));
        } else {
            float ha = laneW * 0.05f * P.Scale(tf), hb = laneW * 0.05f * P.Scale(it.t);
            dl->AddQuadFilled(ImVec2(pa.x - ha, pa.y), ImVec2(pa.x + ha, pa.y), ImVec2(pb.x + hb, pb.y), ImVec2(pb.x - hb, pb.y), col);
        }
    }

    // Chords: a frame round the notes struck together. The same chord
    // again is only its frame.
    for (size_t i = 0; i < items.size();) {
        size_t j = i;
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        int count = 0;
        bool again = true;
        double t = items[i].t;
        float sc = P.Scale(t);
        while (j < items.size() && std::fabs(items[j].t - t) < 1e-4) {
            const Gem& g = *items[j].g;
            if (!g.grace) {
                ImVec2 q = place(g, t);
                float hw2 = baseW(g) * sc / 2, hh = baseH * sc / 2;
                x0 = std::min(x0, q.x - hw2);
                x1 = std::max(x1, q.x + hw2);
                y0 = std::min(y0, q.y - hh);
                y1 = std::max(y1, q.y + hh);
                again = again && g.repeat;
                count++;
            }
            j++;
        }
        if (count > 1 && t > 0 && t <= d.ahead) {
            float pad = (fb ? 5 : 2) * k * sc;
            float fade = 1 - float(t / d.ahead) * (fb ? 0.85f : 0.6f);
            ImVec2 a(x0 - pad, y0 - pad), b(x1 + pad, y1 + pad);
            // On the fretboard chords come one behind another, so only
            // the nearest few get much of a fill.
            float fill = fb ? 0.06f * (t < d.ahead * 0.3 ? 1.0f : 0.3f) : 0.10f;
            if (!again || !fb) dl->AddRectFilled(a, b, U32(pal.ink, fill * fade));
            if (fb) {
                double deep = (again ? 0.003 : 0.006) * d.ahead;
                float ya = P.Y(t - deep), yb = P.Y(t + deep);
                dl->AddQuadFilled(ImVec2(a.x, ya), ImVec2(b.x, ya), ImVec2(b.x, yb), ImVec2(a.x, yb), U32(pal.ink, (again ? 0.2f : 0.32f) * fade));
                if (!again) {  // and its corners stand on it
                    ImU32 leg = U32(pal.ink, 0.25f * fade);
                    dl->AddLine(ImVec2(a.x, b.y), ImVec2(a.x, P.Y(t)), leg, std::max(1.0f, 1.2f * k * sc));
                    dl->AddLine(ImVec2(b.x, b.y), ImVec2(b.x, P.Y(t)), leg, std::max(1.0f, 1.2f * k * sc));
                }
            }
            dl->AddRect(a, b, U32(pal.ink, (fb ? (again ? 0.25f : 0.4f) : 0.35f) * fade), 0, 0, std::max(1.0f, 1.2f * k * sc));
        }
        i = j;
    }

    std::vector<Label> labels;
    // room is the space up to the next gem on the string: crowded gems
    // get flatter rather than piling up, down to slivers far off.
    auto gem = [&](const Gem& g, double t, float x, float y, float sc, float alpha, bool lit, float room) {
        ImVec4 c = LaneColour(g.string, n, d.theme);
        bool plain = g.repeat && !lit;  // no number: it's the one before again
        float gw = baseW(g) * sc, gh = baseH * (g.grace ? 0.75f : plain ? 0.5f : 1.0f) * sc;
        gh = std::max(std::min(gh, room * 0.84f), std::min(gh, 2.5f * k));
        if (plain) gw *= 0.8f;
        ImVec2 a(x - gw / 2, y - gh / 2), b(x + gw / 2, y + gh / 2);
        bool open = g.fret == 0 && !g.dead;
        ImVec4 fill = g.dead ? mix(pal.muted, ImVec4(0.5f, 0.5f, 0.5f, 1), 0.3f) : c;
        if (g.ghost) alpha *= 0.55f;
        if (lit) dl->AddRectFilled(ImVec2(a.x - 6 * k * sc, a.y - 6 * k * sc), ImVec2(b.x + 6 * k * sc, b.y + 6 * k * sc), U32(c, 0.25f * alpha));
        if (open) {
            // Open strings: hollow, the string's colour round a dark middle.
            dl->AddRectFilled(a, b, U32(light ? pal.card : dark, 0.9f * alpha));
            dl->AddRect(a, b, U32(fill, alpha), 0, 0, std::clamp(3 * k * sc, 1.0f, std::max(1.0f, gh * 0.3f)));
        } else {
            dl->AddRectFilled(a, b, U32(fill, (plain ? 0.8f : 1.0f) * alpha));
            // Picked notes have a lighter top edge, for a little depth.
            if (!g.legato && !plain) dl->AddRectFilled(a, ImVec2(b.x, a.y + std::max(1.0f, gh * 0.14f)), U32(mix(fill, ImVec4(1, 1, 1, 1), 0.45f), alpha));
            if (g.palmMute && gh > 6 * k) dl->AddRect(a, b, U32(dark, 0.7f * alpha), 0, 0, std::max(1.0f, 2 * k * sc));
            // Tapped notes are ringed: they're the other hand's.
            if (g.tap && gh > 6 * k) dl->AddRect(a, b, U32(pal.ink, alpha), 0, 0, std::max(1.5f, 2.5f * k * sc));
        }
        float fs = gh * (g.text.size() > 2 ? 0.78f : 0.92f);
        float textW = open ? std::min(gw, gh * 2.4f) : gw;
        if (fs >= 9 * k && !plain) {
            ImVec2 ts = ff->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            if (ts.x > textW * 0.92f) {
                fs *= textW * 0.92f / ts.x;
                ts = ff->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            }
            ImU32 tc = open ? U32(c, alpha) : U32(dark, alpha);
            // Big numbers from the font made big, so they stay sharp.
            ImFont* tf = d.fretLarge && fs > (d.fret ? d.fret->FontSize : 26) * 1.15f ? d.fretLarge : ff;
            if (tf != ff) ts = tf->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            dl->AddText(tf, fs, ImVec2(x - ts.x / 2, y - ts.y / 2), tc, g.text.c_str());
        }
        ImU32 lc = U32(mix(c, pal.text, 0.45f), alpha);
        // How it's reached, to its left; on the fretboard, on the side
        // its wire doesn't come in from.
        float right = b.x;
        if (!g.mark.empty() && gh >= 12 * k) {
            float ms = std::clamp(gh * 0.62f, 12 * k, 22 * k);
            ImVec2 ts = lf->CalcTextSizeA(ms, 1e9f, 0, g.mark.c_str());
            bool after = fb && g.from >= 0 && hw.gems[size_t(g.from)].fret > 0 && hw.gems[size_t(g.from)].fret < g.fret;
            float mx = after ? b.x + 3 * k * sc : a.x - ts.x - 3 * k * sc;
            if (after) right = mx + ts.x;
            labels.push_back({t, ImVec2(mx, y - ts.y / 2), ts, ms, lc, &g.mark});
        }
        // What's done with it: above it in lanes, or to its right when
        // the next note is in the way; to its right on the fretboard,
        // clear of the string above.
        if (!g.detail.empty() && sc > 0.4f) {
            float ls = std::max(12 * k, 15 * k * sc);
            ImVec2 ts = lf->CalcTextSizeA(ls, 1e9f, 0, g.detail.c_str());
            bool beside = fb || room < gh + ts.y + 4 * k;
            ImVec2 at = beside ? ImVec2(right + 4 * k * sc, y - ts.y / 2) : ImVec2(x - ts.x / 2, a.y - ts.y - 2 * k * sc);
            labels.push_back({t, at, ts, ls, lc, &g.detail});
        }
    };

    if (!fb) {
        // The hit line, with a target per string.
        float hitW = laneW * 0.74f, hitH = laneW * 0.42f;
        dl->AddLine(ImVec2(P.X(-1, 0) - 4 * k, P.hitY), ImVec2(P.X(1, 0) + 4 * k, P.hitY), U32(pal.text, 0.55f), 2 * k);
        for (int s = 1; s <= n; s++) {
            ImVec4 c = LaneColour(s, n, d.theme);
            float x = P.X(LaneAcross(s, n), 0);
            dl->AddRect(ImVec2(x - hitW / 2, P.hitY - hitH / 2), ImVec2(x + hitW / 2, P.hitY + hitH / 2), U32(c, sounding[size_t(s)] ? 1 : 0.55f), 0, 0,
                        2 * k);
        }
        // String names under it.
        float ny = P.hitY + hitH / 2 + 8 * k;
        for (int s = 1; s <= n; s++) {
            int pitch = hw.tuning[size_t(s - 1)];
            const char* name = kNames[((pitch % 12) + 12) % 12];
            ImVec2 ts = lf->CalcTextSizeA(15 * k, 1e9f, 0, name);
            dl->AddText(lf, 15 * k, ImVec2(P.X(LaneAcross(s, n), 0) - ts.x / 2, ny), U32(LaneColour(s, n, d.theme), 0.85f), name);
        }
    } else {
        dl->AddLine(ImVec2(P.X(-1, 0), P.hitY), ImVec2(P.X(1, 0), P.hitY), U32(pal.text, 0.45f), 2 * k);
    }

    // What's sounding sits on the hit line, under the notes arriving,
    // unless the next to arrive is the same note again with no number
    // of its own: then it stays on top, so the fret is always in sight.
    std::vector<bool> sameNext(size_t(n + 1), false);
    for (const auto& it : items)
        if (it.t > 0) sameNext[size_t(it.g->string)] = it.g->repeat;  // the nearest is the last seen
    auto struck = [&](bool onTop) {
        for (const auto& it : items) {
            const Gem& g = *it.g;
            if (it.t > 0 || sounding[size_t(g.string)] != &g || sameNext[size_t(g.string)] != onTop) continue;
            ImVec2 q = place(g, 0);
            gem(g, 0, q.x, q.y, 1, 1, true, 1e9f);
        }
    };
    struck(false);
    // The gem drawn last on each string, which is the next one struck
    // after the one being drawn.
    struct Drawn {
        float x = 0, y = 1e9f, w = 0;
    };
    std::vector<Drawn> above(size_t(n + 1));
    for (const auto& it : items) {
        const Gem& g = *it.g;
        if (it.t > d.ahead || it.t <= 0) continue;
        float alpha = std::min(1.0f, float((d.ahead - it.t) / (d.ahead * 0.15)));  // fade in at the far end
        ImVec2 q = place(g, it.t);
        float sc = P.Scale(it.t), gw = baseW(g) * sc;
        Drawn& prev = above[size_t(g.string)];
        bool overlaps = prev.y < 1e8f && std::fabs(q.x - prev.x) < (gw + prev.w) / 2;
        float room = overlaps && !g.grace ? q.y - prev.y : 1e9f;
        if (!g.grace) prev = {q.x, q.y, gw};
        // Frets the neck isn't showing yet wait dimly at the side.
        if (fb && (q.x < P.X(-1, it.t) - gw / 2 || q.x > P.X(1, it.t) + gw / 2)) alpha *= 0.35f;
        gem(g, it.t, q.x, q.y, sc, std::clamp(alpha, 0.0f, 1.0f), false, room);
    }
    struck(true);

    // The writing, nearest first; far ones that would lie over it are left out.
    std::stable_sort(labels.begin(), labels.end(), [](const Label& a, const Label& b) { return a.t < b.t; });
    std::vector<ImVec4> taken;
    for (const Label& l : labels) {
        ImVec4 r(l.at.x - 2 * k, l.at.y, l.at.x + l.size.x + 2 * k, l.at.y + l.size.y);
        bool clash = false;
        for (const ImVec4& o : taken)
            if (r.x < o.z && r.z > o.x && r.y < o.w && r.w > o.y) {
                clash = true;
                break;
            }
        if (clash) continue;
        taken.push_back(r);
        dl->AddText(lf, l.font, l.at, l.col, l.text->c_str());
    }

    // Nothing in sight: say when the next note is.
    if (!coming && !loop) {
        if (const Gem* next = NextGem(hw, d.now)) {
            int bars = BarsBetween(hw, d.now, next->sec);
            char buf[64];
            if (bars > 1) std::snprintf(buf, sizeof buf, "Next note in %d bars, at bar %d", bars, next->bar + 1);
            else std::snprintf(buf, sizeof buf, "Next note at bar %d", next->bar + 1);
            float fs = 17 * k;
            ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
            float y = P.Y(d.ahead * 0.22);
            dl->AddText(lf, fs, ImVec2(P.cx - ts.x / 2, y - ts.y / 2), U32(pal.muted), buf);
        }
    }

    if (!d.title.empty()) dl->AddText(lf, 15 * k, ImVec2(pos.x + 14 * k, pos.y + 10 * k), U32(pal.muted), d.title.c_str());
    dl->PopClipRect();
}

}  // namespace fw
