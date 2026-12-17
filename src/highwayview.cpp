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

// One gem to draw, at t seconds from the hit line.
struct Item {
    double t, end;
    const Gem* g;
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
    const Highway& hw = *d.hw;
    const int n = hw.strings;
    const bool fb = d.fretboard;
    dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);

    // Lanes: the highway is the strings side by side. Fretboard: the
    // highway is the neck's frets side by side, and each string is a
    // height above it, lowest string lowest.
    float stackH = fb ? std::clamp(size.y * 0.28f, 90 * k, 260 * k) : 0;
    float bottom = fb ? std::clamp(size.y * 0.07f, 30 * k, 44 * k) : std::clamp(size.y * 0.16f, 56 * k, 96 * k);
    float lift = stackH * 0.3f;  // room at the top for far notes' heights
    Perspective P = MakePerspective(pos.x, pos.y + lift, size.x, size.y - lift, bottom, d.ahead);
    if (fb) P.halfW = size.x * 0.40f;
    const double past = -0.2 * d.ahead;  // how far past the hit line is drawn
    const float laneW = 2 * P.halfW / float(n);
    const float fretLo = d.fretLo, fretHi = std::max(d.fretHi, d.fretLo + 1);
    const float fretW = 2 * P.halfW / (fretHi - fretLo);
    auto wireAcross = [&](float w) { return -1 + 2 * (w - fretLo) / (fretHi - fretLo); };
    auto heightOf = [&](int s) { return stackH * (0.14f + 0.86f * float(s - 1) / float(std::max(1, n - 1))); };
    const float stringGap = n > 1 ? stackH * 0.86f / float(n - 1) : stackH * 0.5f;
    // Where a note is drawn, t seconds ahead.
    auto place = [&](int s, int fret, double t) -> ImVec2 {
        if (!fb) return ImVec2(P.X(LaneAcross(s, n), t), P.Y(t));
        float across = fret == 0 ? 0 : wireAcross(float(fret) - 0.5f);
        return ImVec2(P.X(across, t), P.Y(t) - heightOf(s) * P.Scale(t));
    };
    // A note's size at the hit line.
    const float baseH = fb ? std::min(stringGap * 0.8f, fretW * 0.5f) : laneW * 0.4f;
    auto baseW = [&](const Gem& g) {
        if (!fb) return laneW * (g.grace ? 0.5f : 0.74f);
        if (g.fret == 0 && !g.dead) return std::min(fretW * 3.6f, P.halfW * 1.6f);  // an open string spans the hand
        return std::min(fretW * 0.8f, baseH * 2.4f) * (g.grace ? 0.65f : 1.0f);
    };
    bool light = d.theme == Theme::Light;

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
            dl->AddQuadFilled(ImVec2(P.X(-1, a), P.Y(a)), ImVec2(P.X(1, a), P.Y(a)), ImVec2(P.X(1, b), P.Y(b)), ImVec2(P.X(-1, b), P.Y(b)),
                              U32(c));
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
            dl->AddQuadFilled(ImVec2(P.X(-1, a), P.Y(a)), ImVec2(P.X(1, a), P.Y(a)), ImVec2(P.X(1, b), P.Y(b)), ImVec2(P.X(-1, b), P.Y(b)),
                              U32(pal.select, 0.6f));
            if (loop && o > 0) {
                double t = d.selA + o - d.now;
                if (t > past && t < d.ahead)
                    dl->AddLine(ImVec2(P.X(-1, t), P.Y(t)), ImVec2(P.X(1, t), P.Y(t)), U32(pal.accent, 0.8f), 2.5f * k * P.Scale(t));
            }
        }
    }

    ImFont* lf = d.label ? d.label : ImGui::GetFont();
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
                float fs = 15 * k * std::max(0.55f, sc);
                char buf[16];
                std::snprintf(buf, sizeof buf, "%d", it->bar + 1);
                ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
                dl->AddText(lf, fs, ImVec2(P.X(-1, t) - ts.x - 10 * k * sc, y - ts.y / 2), U32(pal.muted, fade), buf);
                if (!it->section.empty()) {
                    float ss = 16 * k * std::max(0.6f, sc);
                    ImVec2 ss2 = lf->CalcTextSizeA(ss, 1e9f, 0, it->section.c_str());
                    dl->AddText(lf, ss, ImVec2(P.X(1, t) + 12 * k * sc, y - ss2.y / 2), U32(pal.accent, fade), it->section.c_str());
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
            float sc = P.Scale(t), fs = 17 * k * std::max(0.55f, sc);
            float fade = 1 - float(t / d.ahead);
            ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, ct->name.c_str());
            float y = fb ? P.Y(t) - stackH * 1.05f * sc : P.Y(t);
            dl->AddText(lf, fs, ImVec2(P.X(-1, t) - ts.x - 44 * k * sc, y - ts.y / 2), U32(pal.text, fade), ct->name.c_str());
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
            items.push_back({t, e, &*it});
        }
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.t > b.t; });

    const ImVec4 dark = hex(0x111114);
    // What's sounding on each string now, for the hit line.
    std::vector<const Gem*> sounding(size_t(n + 1), nullptr);
    for (const auto& it : items)
        if (it.t <= 0.0 && (it.end > 0.0 || it.t > -0.08) && !sounding[size_t(it.g->string)]) sounding[size_t(it.g->string)] = it.g;

    if (fb) {
        // Fret numbers along the front, the ones about to be played lit.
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
            dl->AddText(nf, fs, ImVec2(x - ts.x / 2, P.hitY + 8 * k), soon[size_t(f)] ? U32(pal.accent) : U32(pal.muted, 0.8f), buf);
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
        // Stems from each coming note down to its fret on the floor.
        for (const auto& it : items) {
            const Gem& g = *it.g;
            if (it.t <= 0 || it.t > d.ahead || g.fret == 0) continue;
            ImVec2 at = place(g.string, g.fret, it.t);
            float sc = P.Scale(it.t), fy = P.Y(it.t), fade = 1 - float(it.t / d.ahead);
            ImVec4 c = LaneColour(g.string, n, d.theme);
            dl->AddLine(ImVec2(at.x, at.y), ImVec2(at.x, fy), U32(c, 0.35f * fade), std::max(1.0f, 1.5f * k * sc));
            float hw2 = fretW * 0.3f * sc;
            dl->AddLine(ImVec2(at.x - hw2, fy), ImVec2(at.x + hw2, fy), U32(c, 0.6f * fade), std::max(1.0f, 2.0f * k * sc));
        }
    }

    // Sustains first, under every gem.
    for (const auto& it : items) {
        const Gem& g = *it.g;
        if (it.end - it.t < 0.22 || g.dead || g.grace) continue;
        double a = std::max(0.0, it.t), b = std::min(d.ahead, it.end);
        if (b <= a) continue;
        ImVec4 c = LaneColour(g.string, n, d.theme);
        bool wavy = g.label.find('~') != std::string::npos;
        float tail = (fb ? baseH * 0.3f : laneW * 0.13f);
        float halfA = tail * P.Scale(a), halfB = tail * P.Scale(b);
        float alpha = g.ghost ? 0.25f : 0.5f;
        ImVec2 pa = place(g.string, g.fret, a), pb = place(g.string, g.fret, b);
        if (!wavy) {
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
                ImVec2 q = place(g.string, g.fret, t);
                pts.push_back(fb ? ImVec2(q.x, q.y + wob) : ImVec2(q.x + wob, q.y));
            }
            dl->AddPolyline(pts.data(), int(pts.size()), U32(c, alpha + 0.2f), 0, std::max(1.5f, tail * 0.9f * P.Scale(a)));
        }
    }

    // Chords: a frame round the notes struck together.
    for (size_t i = 0; i < items.size();) {
        size_t j = i;
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        int count = 0;
        double t = items[i].t;
        float sc = P.Scale(t);
        while (j < items.size() && std::fabs(items[j].t - t) < 1e-4) {
            const Gem& g = *items[j].g;
            if (!g.grace) {
                ImVec2 q = place(g.string, g.fret, t);
                float hw2 = baseW(g) * sc / 2, hh = baseH * sc / 2;
                x0 = std::min(x0, q.x - hw2);
                x1 = std::max(x1, q.x + hw2);
                y0 = std::min(y0, q.y - hh);
                y1 = std::max(y1, q.y + hh);
                count++;
            }
            j++;
        }
        if (count > 1 && t > past && t <= d.ahead) {
            float pad = (fb ? 6 : 2) * k * sc;
            float fade = t < 0 ? float(1 - t / past) : 1 - float(t / d.ahead) * 0.6f;
            ImVec2 a(x0 - pad, y0 - pad), b(x1 + pad, y1 + pad);
            // On the fretboard chords come one behind another, so only
            // the nearest few get much of a fill.
            float fill = fb ? 0.07f * (t < d.ahead * 0.3 ? 1.0f : 0.3f) : 0.10f;
            dl->AddRectFilled(a, b, U32(pal.ink, fill * fade));
            dl->AddRect(a, b, U32(pal.ink, (fb ? 0.45f : 0.35f) * fade), 0, 0, std::max(1.0f, 1.2f * k * sc));
        }
        i = j;
    }

    ImFont* ff = d.fret ? d.fret : ImGui::GetFont();
    // room is the space up to the next gem on the string: crowded gems
    // get flatter rather than piling up.
    auto gem = [&](const Gem& g, float x, float y, float sc, float alpha, bool lit, float room) {
        ImVec4 c = LaneColour(g.string, n, d.theme);
        float gw = baseW(g) * sc, gh = baseH * (g.grace ? 0.75f : 1.0f) * sc;
        gh = std::max(std::min(gh, room * 0.9f), baseH * 0.4f * sc);
        ImVec2 a(x - gw / 2, y - gh / 2), b(x + gw / 2, y + gh / 2);
        bool open = g.fret == 0 && !g.dead;
        ImVec4 fill = g.dead ? mix(pal.muted, ImVec4(0.5f, 0.5f, 0.5f, 1), 0.3f) : c;
        if (g.ghost) alpha *= 0.55f;
        if (lit) dl->AddRectFilled(ImVec2(a.x - 6 * k * sc, a.y - 6 * k * sc), ImVec2(b.x + 6 * k * sc, b.y + 6 * k * sc), U32(c, 0.25f * alpha));
        if (open) {
            // Open strings: hollow, the string's colour round a dark middle.
            dl->AddRectFilled(a, b, U32(light ? pal.card : dark, 0.9f * alpha));
            dl->AddRect(a, b, U32(fill, alpha), 0, 0, std::max(1.5f, 3 * k * sc));
        } else {
            dl->AddRectFilled(a, b, U32(fill, alpha));
            // A lighter top edge, for a little depth.
            dl->AddRectFilled(a, ImVec2(b.x, a.y + std::max(1.0f, gh * 0.14f)), U32(mix(fill, ImVec4(1, 1, 1, 1), 0.45f), alpha));
            if (g.palmMute) dl->AddRect(a, b, U32(dark, 0.7f * alpha), 0, 0, std::max(1.0f, 2 * k * sc));
        }
        float fs = gh * (g.text.size() > 2 ? 0.78f : 0.92f);
        float textW = open ? std::min(gw, gh * 2.4f) : gw;
        if (fs >= 7) {
            ImVec2 ts = ff->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            if (ts.x > textW * 0.92f) {
                fs *= textW * 0.92f / ts.x;
                ts = ff->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            }
            ImU32 tc = open ? U32(c, alpha) : U32(dark, alpha);
            dl->AddText(ff, fs, ImVec2(x - ts.x / 2, y - ts.y / 2), tc, g.text.c_str());
        }
        if (!g.label.empty()) {
            float ls = std::max(9 * k, 15 * k * sc);
            if (ls >= 8 && sc > 0.3f) {
                ImVec2 ts = lf->CalcTextSizeA(ls, 1e9f, 0, g.label.c_str());
                // Above in lanes; beside on the fretboard, clear of the
                // string above.
                ImVec2 at = fb ? ImVec2(b.x + 4 * k * sc, y - ts.y / 2) : ImVec2(x - ts.x / 2, a.y - ts.y - 2 * k * sc);
                dl->AddText(lf, ls, at, U32(mix(c, pal.text, 0.35f), alpha), g.label.c_str());
            }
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

    std::vector<float> above(size_t(n + 1), 1e9f);  // the y of the gem drawn last on each string
    for (const auto& it : items) {
        const Gem& g = *it.g;
        if (it.t > d.ahead || it.t < past) continue;
        double t = it.t;
        float alpha = 1;
        if (t > 0) alpha = std::min(1.0f, float((d.ahead - t) / (d.ahead * 0.15)));  // fade in at the far end
        // Struck: it sits on the hit line while it rings, then goes.
        bool lit = false;
        if (t <= 0) {
            if (sounding[size_t(g.string)] == &g) {
                t = 0;
                lit = true;
            } else {
                alpha = float(1 - t / past) * 0.5f;
            }
        }
        ImVec2 q = place(g.string, g.fret, t);
        float& prev = above[size_t(g.string)];
        float room = prev > 1e8f || g.grace ? 1e9f : q.y - prev;
        if (lit && room < baseH * 0.75f) {
            // The next note on the string is nearly here: this one makes way.
            lit = false;
            t = it.t;
            alpha = float(1 - t / past) * 0.5f;
            q = place(g.string, g.fret, t);
            room = 1e9f;
        }
        if (!g.grace) prev = q.y;
        gem(g, q.x, q.y, P.Scale(t), std::clamp(alpha, 0.0f, 1.0f), lit, room);
    }

    if (!d.title.empty()) dl->AddText(lf, 15 * k, ImVec2(pos.x + 14 * k, pos.y + 10 * k), U32(pal.muted), d.title.c_str());
    dl->PopClipRect();
}

}  // namespace fw
