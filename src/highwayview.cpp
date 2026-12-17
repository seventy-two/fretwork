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
    dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);

    float bottom = std::clamp(size.y * 0.16f, 56 * k, 96 * k);
    Perspective P = MakePerspective(pos.x, pos.y, size.x, size.y, bottom, d.ahead);
    const double past = -0.2 * d.ahead;  // how far past the hit line is drawn
    const float laneW = 2 * P.halfW / float(n);
    auto lx = [&](int s, double t) { return P.X(LaneAcross(s, n), t); };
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
        // Its edges.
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
                // Where the loop comes round again.
                double t = d.selA + o - d.now;
                if (t > past && t < d.ahead)
                    dl->AddLine(ImVec2(P.X(-1, t), P.Y(t)), ImVec2(P.X(1, t), P.Y(t)), U32(pal.accent, 0.8f), 2.5f * k * P.Scale(t));
            }
        }
    }

    // Strings, down the middle of each lane, thicker low.
    for (int s = 1; s <= n; s++) {
        ImVec4 c = LaneColour(s, n, d.theme);
        float th = (1.0f + 0.35f * float(n - s)) * k;
        const int seg = 8;
        for (int i = 0; i < seg; i++) {
            double a = past + (d.ahead - past) * i / seg, b = past + (d.ahead - past) * (i + 1) / seg;
            float fade = 1 - float(std::max(0.0, a) / d.ahead);
            dl->AddLine(ImVec2(lx(s, a), P.Y(a)), ImVec2(lx(s, b), P.Y(b)), U32(c, 0.30f * fade + 0.05f), th * std::sqrt(P.Scale(a)));
        }
    }

    // Bar and beat lines across, bar numbers and sections beside them.
    ImFont* lf = d.label ? d.label : ImGui::GetFont();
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
        // Chord names, left of the highway.
        auto ct = std::lower_bound(hw.chords.begin(), hw.chords.end(), lo, [](const HighwayChord& c, double v) { return c.sec < v; });
        for (; ct != hw.chords.end() && ct->sec <= hi; ++ct) {
            if (!inLoop(ct->sec)) continue;
            double t = ct->sec + o - d.now;
            if (t < 0) continue;
            float sc = P.Scale(t), fs = 17 * k * std::max(0.55f, sc);
            float fade = 1 - float(t / d.ahead);
            ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, ct->name.c_str());
            dl->AddText(lf, fs, ImVec2(P.X(-1, t) - ts.x - 44 * k * sc, P.Y(t) - ts.y / 2), U32(pal.text, fade), ct->name.c_str());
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

    // Sustains first, under every gem.
    for (const auto& it : items) {
        const Gem& g = *it.g;
        if (it.end - it.t < 0.22 || g.dead || g.grace) continue;
        double a = std::max(0.0, it.t), b = std::min(d.ahead, it.end);
        if (b <= a) continue;
        ImVec4 c = LaneColour(g.string, n, d.theme);
        bool wavy = g.label.find('~') != std::string::npos;
        float halfA = laneW * 0.13f * P.Scale(a), halfB = laneW * 0.13f * P.Scale(b);
        float alpha = g.ghost ? 0.25f : 0.5f;
        if (!wavy) {
            dl->AddQuadFilled(ImVec2(lx(g.string, a) - halfA, P.Y(a)), ImVec2(lx(g.string, a) + halfA, P.Y(a)),
                              ImVec2(lx(g.string, b) + halfB, P.Y(b)), ImVec2(lx(g.string, b) - halfB, P.Y(b)), U32(c, alpha));
        } else {
            // Vibrato: the tail wobbles.
            std::vector<ImVec2> pts;
            int steps = std::max(4, int((b - a) / 0.03));
            for (int i = 0; i <= steps; i++) {
                double t = a + (b - a) * i / steps;
                float sc = P.Scale(t);
                float wob = std::sin(float((t + d.now) * 6.2831853 * 6)) * laneW * 0.14f * sc;
                pts.push_back(ImVec2(lx(g.string, t) + wob, P.Y(t)));
            }
            dl->AddPolyline(pts.data(), int(pts.size()), U32(c, alpha + 0.2f), 0, std::max(1.5f, laneW * 0.12f * P.Scale(a)));
        }
    }

    // Chords: a bar behind the gems struck together.
    for (size_t i = 0; i < items.size();) {
        size_t j = i;
        int lo = 99, hi = 0;
        while (j < items.size() && std::fabs(items[j].t - items[i].t) < 1e-4) {
            if (!items[j].g->grace) {
                lo = std::min(lo, items[j].g->string);
                hi = std::max(hi, items[j].g->string);
            }
            j++;
        }
        double t = items[i].t;
        if (hi > lo && t > past && t <= d.ahead) {
            float sc = P.Scale(t), hh = laneW * 0.3f * sc;
            float fade = t < 0 ? float(1 - t / past) : 1 - float(t / d.ahead) * 0.6f;
            dl->AddRectFilled(ImVec2(lx(lo, t) - laneW * 0.48f * sc, P.Y(t) - hh), ImVec2(lx(hi, t) + laneW * 0.48f * sc, P.Y(t) + hh),
                              U32(pal.ink, 0.10f * fade));
            dl->AddRect(ImVec2(lx(lo, t) - laneW * 0.48f * sc, P.Y(t) - hh), ImVec2(lx(hi, t) + laneW * 0.48f * sc, P.Y(t) + hh),
                        U32(pal.ink, 0.35f * fade), 0, 0, std::max(1.0f, 1.2f * k * sc));
        }
        i = j;
    }

    ImFont* ff = d.fret ? d.fret : ImGui::GetFont();
    // room is the space up to the next gem on the string: crowded gems
    // get flatter rather than piling up.
    auto gem = [&](const Gem& g, float x, float y, float sc, float alpha, bool lit, float room) {
        ImVec4 c = LaneColour(g.string, n, d.theme);
        float gw = laneW * (g.grace ? 0.5f : 0.74f) * sc, gh = laneW * (g.grace ? 0.3f : 0.4f) * sc;
        gh = std::max(std::min(gh, room * 0.9f), laneW * 0.16f * sc);
        ImVec2 a(x - gw / 2, y - gh / 2), b(x + gw / 2, y + gh / 2);
        bool open = g.fret == 0 && !g.dead;
        ImVec4 fill = g.dead ? mix(pal.muted, ImVec4(0.5f, 0.5f, 0.5f, 1), 0.3f) : c;
        if (g.ghost) alpha *= 0.55f;
        if (lit) dl->AddRectFilled(ImVec2(a.x - 6 * k * sc, a.y - 6 * k * sc), ImVec2(b.x + 6 * k * sc, b.y + 6 * k * sc), U32(c, 0.25f * alpha));
        if (open) {
            // Open strings: hollow, the lane's colour round a dark middle.
            dl->AddRectFilled(a, b, U32(light ? pal.card : dark, 0.9f * alpha));
            dl->AddRect(a, b, U32(fill, alpha), 0, 0, std::max(1.5f, 3 * k * sc));
        } else {
            dl->AddRectFilled(a, b, U32(fill, alpha));
            // A lighter top edge, for a little depth.
            dl->AddRectFilled(a, ImVec2(b.x, a.y + std::max(1.0f, gh * 0.14f)), U32(mix(fill, ImVec4(1, 1, 1, 1), 0.45f), alpha));
            if (g.palmMute) dl->AddRect(a, b, U32(dark, 0.7f * alpha), 0, 0, std::max(1.0f, 2 * k * sc));
        }
        float fs = gh * (g.text.size() > 2 ? 0.78f : 0.92f);
        if (fs >= 7) {
            ImVec2 ts = ff->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            if (ts.x > gw * 0.92f) {
                fs *= gw * 0.92f / ts.x;
                ts = ff->CalcTextSizeA(fs, 1e9f, 0, g.text.c_str());
            }
            ImU32 tc = open ? U32(c, alpha) : U32(dark, alpha);
            dl->AddText(ff, fs, ImVec2(x - ts.x / 2, y - ts.y / 2), tc, g.text.c_str());
        }
        if (!g.label.empty()) {
            float ls = std::max(9 * k, 15 * k * sc);
            if (ls >= 8 && sc > 0.3f) {
                ImVec2 ts = lf->CalcTextSizeA(ls, 1e9f, 0, g.label.c_str());
                dl->AddText(lf, ls, ImVec2(x - ts.x / 2, a.y - ts.y - 2 * k * sc), U32(mix(c, pal.text, 0.35f), alpha), g.label.c_str());
            }
        }
    };

    // The hit line, with a target per string.
    float hitW = laneW * 0.74f, hitH = laneW * 0.42f;
    dl->AddLine(ImVec2(P.X(-1, 0) - 4 * k, P.hitY), ImVec2(P.X(1, 0) + 4 * k, P.hitY), U32(pal.text, 0.55f), 2 * k);
    for (int s = 1; s <= n; s++) {
        ImVec4 c = LaneColour(s, n, d.theme);
        float x = lx(s, 0);
        dl->AddRect(ImVec2(x - hitW / 2, P.hitY - hitH / 2), ImVec2(x + hitW / 2, P.hitY + hitH / 2), U32(c, sounding[size_t(s)] ? 1 : 0.55f), 0, 0,
                    2 * k);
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
        float y = P.Y(t);
        float& prev = above[size_t(g.string)];
        float room = prev > 1e8f || g.grace ? 1e9f : y - prev;
        if (lit && room < laneW * 0.3f) {
            // The next note on the string is nearly here: this one makes way.
            lit = false;
            t = it.t;
            alpha = float(1 - t / past) * 0.5f;
            y = P.Y(t);
            room = 1e9f;
        }
        if (!g.grace) prev = y;
        gem(g, lx(g.string, t), y, P.Scale(t), std::clamp(alpha, 0.0f, 1.0f), lit, room);
    }

    // String names under the hit line.
    float ny = P.hitY + hitH / 2 + 8 * k;
    for (int s = 1; s <= n; s++) {
        int pitch = hw.tuning[size_t(s - 1)];
        const char* name = kNames[((pitch % 12) + 12) % 12];
        float fs = 15 * k;
        ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, name);
        dl->AddText(lf, fs, ImVec2(lx(s, 0) - ts.x / 2, ny), U32(LaneColour(s, n, d.theme), 0.85f), name);
    }

    if (!d.title.empty()) dl->AddText(lf, 15 * k, ImVec2(pos.x + 14 * k, pos.y + 10 * k), U32(pal.muted), d.title.c_str());
    dl->PopClipRect();
}

}  // namespace fw
