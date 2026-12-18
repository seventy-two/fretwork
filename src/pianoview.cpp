#include "pianoview.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "colours.h"
#include "fx.h"
#include "highway.h"

namespace fw {

namespace {

ImVec4 hexc(unsigned v) { return ImVec4(float((v >> 16) & 255) / 255, float((v >> 8) & 255) / 255, float(v & 255) / 255, 1); }
ImVec4 mixc(ImVec4 a, ImVec4 b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}
const ImVec4 kWhiteC(1, 1, 1, 1), kBlackC(0, 0, 0, 1);

// fadeRect fills a rectangle (rounded as asked) with one colour whose
// strength runs from a0 at its top to a1 at its bottom.
void fadeRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec4 col, float a0, float a1, float rad = 0, ImDrawFlags flags = 0) {
    if (b.y <= a.y || b.x <= a.x) return;
    const int from = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, U32(col), rad, flags);
    for (int i = from; i < dl->VtxBuffer.Size; i++) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float t = std::clamp((v.pos.y - a.y) / (b.y - a.y), 0.0f, 1.0f);
        v.col = fx::Fade(v.col, a0 + (a1 - a0) * t);
    }
}

// shadeRect fills a rectangle (rounded as asked) from one colour at its
// top to another at its bottom.
void shadeRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec4 top, ImVec4 bottom, float rad = 0, ImDrawFlags flags = 0) {
    if (b.y <= a.y || b.x <= a.x) return;
    const int from = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE, rad, flags);
    fx::Shade(dl, from, a.y, b.y, U32(top), U32(bottom));
}

// How a note's bar is drawn.
struct BarLook {
    ImVec4 fill;         // its hand's colour, shaded for a sharp and for how hard it's played
    float glow = 0;      // the light it gives off while it sounds, 0 to 1: most as it's struck
    bool light = false;  // on the light theme's pale ground
};

// noteBar draws a note: a rounded bar throwing a soft shadow on the
// ground, lit down its left side, brightest at its leading (lower) end.
void noteBar(ImDrawList* dl, ImVec2 a, ImVec2 b, const BarLook& l, float k) {
    const float w = b.x - a.x, h = b.y - a.y;
    const float rad = std::min({std::clamp(w * 0.12f, 4 * k, 7 * k), w * 0.3f, h * 0.5f});
    const ImVec4 fill = mixc(l.fill, kWhiteC, 0.2f * l.glow);
    // A deeper, richer shade of its colour for the side away from the
    // light (as the highway's gems have at their feet).
    const float lum = 0.3f * fill.x + 0.59f * fill.y + 0.11f * fill.z;
    ImVec4 deep = mixc(fill, ImVec4(fill.x * 1.25f - lum * 0.25f, fill.y * 1.25f - lum * 0.25f, fill.z * 1.25f - lum * 0.25f, 1), 0.6f);
    deep = mixc(deep, kBlackC, 0.3f);
    if (h >= 5 * k) fx::Shadow(dl, ImVec2(a.x + 1, a.y + rad), ImVec2(b.x - 1, b.y - 1), 7 * k, l.light ? 0.12f : 0.36f);
    // Its light starts inside its rounded corners, so none are left dark.
    if (l.glow > 0 && !l.light) fx::Halo(dl, ImVec2(a.x + rad, a.y + rad), ImVec2(b.x - rad, b.y - rad), 10 * k + rad, U32(l.fill, 0.5f * l.glow));
    {
        const int from = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, IM_COL32_WHITE, rad);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, from, dl->VtxBuffer.Size, ImVec2(a.x, 0), ImVec2(b.x, 0), U32(mixc(fill, kWhiteC, 0.08f)),
                                                      U32(mixc(fill, deep, l.light ? 0.3f : 0.4f)));
    }
    if (h < 6 * k) return;
    // Brighter towards the end that lands first.
    const float lead = std::min(h, 44 * k);
    fadeRect(dl, ImVec2(a.x, b.y - lead), b, kWhiteC, 0, l.light ? 0.2f : 0.26f, rad, lead < h ? ImDrawFlags_RoundCornersBottom : 0);
    // Its rim: a line of light on dark grounds, a firmer edge on a pale one.
    const ImVec4 rim = l.light ? mixc(fill, kBlackC, 0.22f) : mixc(fill, kWhiteC, 0.45f);
    dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), U32(rim, l.light ? 0.7f : 0.6f), rad, 0, 1);
    // A bright lip along the leading edge, on all but the shortest.
    if (h >= 16 * k && w >= 7 * k)
        dl->AddRectFilled(ImVec2(a.x + rad, b.y - 3.5f * k), ImVec2(b.x - rad, b.y - 2 * k), U32(mixc(fill, kWhiteC, 0.75f), 0.85f), 0.75f * k);
}

// What a key is made of: ivory or ebony, as a natural (a wide key with
// a front face) or a sharp (a narrow raised one).
struct KeyStuff {
    ImVec4 top, bottom;  // its face, from the back to the front
    ImVec4 side;         // a natural's front face and the join between two; a sharp's sides
    ImVec4 text;         // a C's name
    float edge = 0;      // how bright the light along the face's front edge is
    float bevel = 0;     // and down its left edge
};
const KeyStuff kIvory{hexc(0xF8F5EF), hexc(0xDFDAD0), hexc(0xB4AEA3), hexc(0x6A665F), 0.75f, 0.55f};
const KeyStuff kEbony{hexc(0x393941), hexc(0x24242A), hexc(0x101013), hexc(0x9A9AA6), 0.13f, 0.07f};
const KeyStuff kEbonySharp{hexc(0x24242A), hexc(0x3E3E47), hexc(0x0B0B0E), hexc(0x9A9AA6), 0.2f, 0.0f};
const KeyStuff kIvorySharp{hexc(0xFBF8F2), hexc(0xE6E1D7), hexc(0xA39D92), hexc(0x6A665F), 0.9f, 0.0f};

// What a key is doing now.
struct KeyLit {
    bool held = false;
    float flash = 0;  // 1 as it's struck, fading while it's held
    int hand = 0;
};

}  // namespace

ImVec4 HandColour(int hand, Theme theme) {
    if (int c = Chosen().hands[hand & 1]; c >= 0) return ColourOf(c);
    if (theme == Theme::Light) return hand == 0 ? hexc(0x2FA35A) : hexc(0x2F78D6);
    return hand == 0 ? hexc(0x4FD27D) : hexc(0x4A9BF0);
}

namespace {

// keyColour is the colour a hand lights its keys: the keys are the same
// ivory and ebony in every theme, so on the light theme they're lit
// brighter than its notes, which are darkened to show on white.
ImVec4 keyColour(int hand, Theme theme) {
    return theme == Theme::Light ? mixc(HandColour(hand, Theme::Light), HandColour(hand, Theme::Dark), 0.7f) : HandColour(hand, theme);
}

}  // namespace

void DrawPiano(ImDrawList* dl, ImVec2 pos, ImVec2 size, const PianoDraw& d) {
    const PianoRoll& r = *d.roll;
    const Palette& pal = PaletteOf(d.theme);
    const float k = d.k;
    const bool light = d.theme == Theme::Light, oled = d.theme == Theme::Oled;
    ImFont* lf = d.label ? d.label : ImGui::GetFont();
    ImFont* nf = d.number ? d.number : lf;

    // The keyboard, across the width between two margins (the left one
    // holds the bar numbers), and the highway above it. Notes land on the
    // felt strip along the keyboard's top.
    int whites = 0;
    for (int p = r.lo; p <= r.hi; p++) whites += !IsBlackKey(p);
    whites = std::max(1, whites);
    const float margin = 36 * k;
    const float kbW = std::max(4.0f * float(whites), std::floor(size.x - 2 * margin));
    const KeyLayout keys = LayoutKeys(r.lo, r.hi, pos.x + (size.x - kbW) / 2, kbW);
    const float ww = keys.white, fx0 = keys.x0, fx1 = keys.x1;
    const float keyH = std::round(std::clamp(std::min(size.y * 0.2f, ww * 6.2f), 48 * k, 170 * k));
    const float kbBottom = std::round(pos.y + size.y - 9 * k), kbTop = kbBottom - keyH;
    const float hitY = kbTop - std::round(4 * k);
    const float topY = std::round(pos.y + 52 * k);
    const float pps = (hitY - topY) / float(std::max(0.1, d.ahead));
    auto yOf = [&](double t) { return hitY - float(t) * pps; };

    // Times to draw: a loop comes round again, as on the highway.
    std::vector<double> offsets{0};
    const bool loop = d.looping && d.selection && d.selB > d.selA + 0.05;
    if (loop) {
        double len = d.selB - d.selA;
        for (int i = 1; i < 16 && i * len < d.ahead + len; i++) offsets.push_back(i * len);
    }
    auto inLoop = [&](double sec) { return !loop || (sec >= d.selA - 1e-6 && sec < d.selB - 1e-6); };

    // The ground: a column for each key's notes to fall down, the sharps'
    // a shade apart (darker under black keys, paler under pale ones), a
    // line at each C and a fainter one at each F.
    const ImVec4 ground = light ? mixc(pal.card, kBlackC, 0.03f) : mixc(pal.paper, kWhiteC, oled ? 0.035f : 0.03f);
    {
        fx::VGradient(dl, ImVec2(fx0, topY), ImVec2(fx1, hitY), U32(ground, 0), U32(ground));
        if (!oled) fx::Glow(dl, ImVec2((fx0 + fx1) / 2, hitY), (fx1 - fx0) * 0.45f, (hitY - topY) * 0.6f, U32(pal.accent, light ? 0.05f : 0.08f));
        const bool pale = d.inverse && !light;
        const ImU32 lane = pale ? U32(kWhiteC, oled ? 0.04f : 0.03f) : U32(kBlackC, light ? 0.04f : 0.16f);
        for (int p = r.lo; p <= r.hi; p++) {
            const KeySpan& ks = keys.At(p);
            if (IsBlackKey(p)) {
                fx::VGradient(dl, ImVec2(ks.x0, topY), ImVec2(ks.x1, hitY), lane & ~IM_COL32_A_MASK, lane);
            } else if (p % 12 == 0 || p % 12 == 5) {
                if (p == r.lo) continue;
                const float a = p % 12 == 0 ? (light ? 0.3f : 0.26f) : (light ? 0.12f : 0.1f);
                fx::VGradient(dl, ImVec2(ks.x0, topY), ImVec2(ks.x0 + 1, hitY), U32(pal.staff, 0), U32(pal.staff, a));
            }
        }
    }

    // The selection, shaded where it's coming down, with a line where a
    // loop comes round.
    if (d.selection)
        for (double o : offsets) {
            double a = std::max(0.0, d.selA + o - d.now), b = std::min(d.ahead, d.selB + o - d.now);
            if (b <= a) continue;
            dl->AddRectFilled(ImVec2(fx0, yOf(b)), ImVec2(fx1, yOf(a)), U32(pal.select, 0.45f));
            double t = d.selA + o - d.now;
            if (loop && o > 0 && t > 0 && t < d.ahead) {
                const float y = std::round(yOf(t));
                dl->AddRectFilled(ImVec2(fx0, y - std::round(1 * k)), ImVec2(fx1, y + std::round(1 * k)), U32(pal.accent, 0.8f));
            }
        }

    // Bars and beats across, each bar's number in the margin.
    for (double o : offsets)
        for (const auto& l : r.lines) {
            double t = l.sec + o - d.now;
            if (t < 0 || t > d.ahead || !inLoop(l.sec)) continue;
            const float y = std::round(yOf(t));
            const float fade = 1 - float(t / d.ahead) * 0.6f;
            dl->AddRectFilled(ImVec2(fx0, y), ImVec2(fx1, y + 1), U32(pal.staff, (l.barStart ? (light ? 0.6f : 0.55f) : (light ? 0.22f : 0.17f)) * fade));
            if (!l.barStart) continue;
            char buf[16];
            std::snprintf(buf, sizeof buf, "%d", l.bar + 1);
            const float fs = std::round(13 * k);
            ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
            dl->AddText(lf, fs, ImVec2(std::round(fx0 - ts.x - 8 * k), std::round(y - ts.y / 2)), U32(pal.muted, fade), buf);
        }

    // The keyboard's shade on the ground just above it.
    if (!oled) fx::VGradient(dl, ImVec2(fx0, hitY - 16 * k), ImVec2(fx1, hitY), U32(kBlackC, 0), U32(kBlackC, light ? 0.05f : 0.22f));

    // The notes on screen, and from them what each key is doing.
    std::vector<KeyLit> lit(128);
    const double far = d.ahead;
    auto first = [&](double from) {
        return size_t(std::lower_bound(r.notes.begin(), r.notes.end(), from, [](const PianoNote& n, double t) { return n.sec < t; }) - r.notes.begin());
    };
    struct Seen {
        const PianoNote* n;
        double t0, t1;  // seconds from now to its start and its end
        int round;      // which time round the loop
    };
    std::vector<Seen> seen;
    for (size_t oi = 0; oi < offsets.size(); oi++) {
        const double o = offsets[oi];
        double from = d.now - o - r.longest - 0.01, to = d.now - o + far;
        for (size_t i = first(from); i < r.notes.size() && r.notes[i].sec <= to; i++) {
            const PianoNote& n = r.notes[i];
            if (!inLoop(n.sec) || n.pitch < r.lo || n.pitch > r.hi) continue;
            double t0 = n.sec + o - d.now, t1 = n.endSec + o - d.now;
            if (loop) t1 = std::min(t1, d.selB + o - d.now);
            if (t1 <= 0 || t0 > far) continue;
            seen.push_back({&n, t0, t1, int(oi)});
            if (t0 <= 0) {
                const float flash = std::exp(float(t0) * 6);
                KeyLit& kl = lit[size_t(n.pitch)];
                if (!kl.held || flash > kl.flash) kl = {true, flash, n.hand};
            }
        }
    }

    dl->PushClipRect(ImVec2(pos.x, topY), ImVec2(pos.x + size.x, hitY), true);
    // Notes one hand strikes together are joined by a bar along their
    // leading edges, so a chord reads as one thing.
    for (size_t i = 0; i < seen.size();) {
        size_t j = i + 1;
        while (j < seen.size() && seen[j].round == seen[i].round && seen[j].n->sec - seen[i].n->sec < 1e-4) j++;
        for (int hand = 0; hand < 2 && seen[i].t0 > 0; hand++) {
            int lo = 128, hi = -1;
            for (size_t m = i; m < j; m++)
                if (seen[m].n->hand == hand) lo = std::min(lo, seen[m].n->pitch), hi = std::max(hi, seen[m].n->pitch);
            if (hi <= lo) continue;
            const KeySpan &a = keys.At(lo), &b = keys.At(hi);
            const float y = yOf(seen[i].t0);
            dl->AddRectFilled(ImVec2((a.x0 + a.x1) / 2, y - 3.5f * k), ImVec2((b.x0 + b.x1) / 2, y - 1.5f * k), U32(HandColour(hand, d.theme), light ? 0.5f : 0.45f));
        }
        i = j;
    }
    // The naturals' notes first, so the sharps' lie on top where they meet.
    for (int pass = 0; pass < 2; pass++)
        for (const Seen& s : seen) {
            const PianoNote& n = *s.n;
            const bool sharp = IsBlackKey(n.pitch);
            if (sharp != (pass == 1)) continue;
            const KeySpan& ks = keys.At(n.pitch);
            const float inset = sharp ? 0 : std::max(1.0f, std::round(ww * 0.07f));
            // A sounding note's leading end stays just under the felt, so the
            // light at that end shows where it meets the keyboard.
            ImVec2 a(ks.x0 + inset, yOf(std::min(s.t1, far + 0.2))), b(ks.x1 - inset, std::min(yOf(s.t0), hitY + 8 * k));
            // A sliver of ground between it and a note that follows on the
            // same key; the shortest notes still tall enough to see.
            const float least = std::max(5 * k, std::min(9 * k, (b.x - a.x) * 0.45f));
            a.y = std::min(a.y + std::max(2.0f, 2 * k), b.y - least);
            const bool sounding = s.t0 <= 0;
            BarLook look;
            look.light = light;
            look.fill = HandColour(n.hand, d.theme);
            // Sharps a shade towards their keys' colour.
            if (sharp) look.fill = d.inverse ? mixc(look.fill, kWhiteC, light ? 0.3f : 0.26f) : mixc(look.fill, kBlackC, light ? 0.18f : 0.28f);
            // Soft notes a little dimmer, loud ones a little brighter (mezzo-forte as it is).
            const float loud = std::clamp((n.velocity - 0.62f) / 0.38f, -1.0f, 1.0f);
            look.fill = loud < 0 ? mixc(look.fill, ground, -loud * 0.3f) : mixc(look.fill, kWhiteC, loud * 0.1f);
            if (sounding) look.glow = 0.3f + 0.7f * std::exp(float(s.t0) * 6);
            noteBar(dl, a, b, look, k);
            // Its name at its leading edge, if asked for and it fits; it
            // waits at the keyboard while the note's held.
            if (d.names && b.x - a.x >= 11 * k) {
                std::string nm = NoteName(n.pitch, false);
                const float fs = std::round(std::min(15 * k, (b.x - a.x) * (nm.size() > 1 ? 0.58f : 0.78f)));
                ImVec2 ts = nf->CalcTextSizeA(fs, 1e9f, 0, nm.c_str());
                const float foot = std::min(b.y, hitY);
                if (fs >= 10 * k && foot - a.y >= ts.y + 6 * k)
                    dl->AddText(nf, fs, ImVec2(std::round((a.x + b.x - ts.x) / 2), std::round(foot - ts.y - 4 * k)), U32(hexc(0x0E1013), 0.88f), nm.c_str());
            }
        }
    // Sections named on their bar lines, over the notes so they can be read.
    for (double o : offsets)
        for (const auto& l : r.lines) {
            double t = l.sec + o - d.now;
            if (!l.barStart || l.section.empty() || t < 0 || t > d.ahead || !inLoop(l.sec)) continue;
            const float y = std::round(yOf(t)), fs = std::round(14 * k);
            ImVec2 at(std::round(fx0 + 10 * k), std::round(y - fs - 6 * k));
            ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, l.section.c_str());
            fx::HGradient(dl, ImVec2(fx0, at.y - 2 * k), ImVec2(at.x + ts.x + 26 * k, y), U32(mixc(ground, pal.accent, 0.22f), 0.92f), U32(mixc(ground, pal.accent, 0.22f), 0));
            dl->AddText(lf, fs, at, U32(pal.accent), l.section.c_str());
        }
    dl->PopClipRect();

    // Everything fades into the distance at the top.
    {
        const float h = std::min(110 * k, (hitY - topY) * 0.2f);
        dl->AddRectFilled(ImVec2(pos.x, topY - 12 * k), ImVec2(pos.x + size.x, topY), U32(pal.paper));
        fx::VGradient(dl, ImVec2(pos.x, topY), ImVec2(pos.x + size.x, topY + h), U32(pal.paper), U32(pal.paper, 0));
    }

    // The keyboard: its case, the felt strip notes land on, then the keys.
    const KeyStuff& nat = d.inverse ? kEbony : kIvory;
    const KeyStuff& shp = d.inverse ? kIvorySharp : kEbonySharp;
    {
        const ImVec2 a(fx0 - std::round(5 * k), hitY), b(fx1 + std::round(5 * k), kbBottom + std::round(5 * k));
        if (light) fx::Shadow(dl, a, b, 12 * k, ShadowOf(d.theme));
        shadeRect(dl, a, b, light ? hexc(0x34343B) : hexc(0x17171B), light ? hexc(0x202025) : hexc(0x08080A), 3 * k, ImDrawFlags_RoundCornersBottom);
        // The felt, each sounding key's stretch of it lit in its hand's colour.
        fx::VGradient(dl, ImVec2(fx0, hitY), ImVec2(fx1, kbTop), U32(mixc(pal.accent, kWhiteC, 0.25f)), U32(mixc(pal.accent, kBlackC, 0.3f)));
        for (int p = r.lo; p <= r.hi; p++) {
            const KeyLit& kl = lit[size_t(p)];
            if (!kl.held) continue;
            const KeySpan& ks = keys.At(p);
            dl->AddRectFilled(ImVec2(ks.x0, hitY), ImVec2(ks.x1, kbTop), U32(mixc(keyColour(kl.hand, d.theme), kWhiteC, 0.3f + 0.5f * kl.flash)));
        }
    }
    // The naturals: a face, and below it the front, which a pressed key
    // shows less of.
    const float frontH = std::round(std::clamp(keyH * 0.07f, 3 * k, 9 * k));
    const float gap = ww >= 7 ? 1.0f : 0.0f;
    for (int p = r.lo; p <= r.hi; p++) {
        if (IsBlackKey(p)) continue;
        const KeySpan& ks = keys.At(p);
        const KeyLit& kl = lit[size_t(p)];
        const float x0 = ks.x0, x1 = ks.x1 - gap;
        const float faceB = kbBottom - frontH + (kl.held ? std::min(frontH - 1, std::round(2 * k)) : 0);
        const float rad = std::min(2.5f * k, ww * 0.18f);
        ImVec4 top = nat.top, bottom = nat.bottom, front = nat.side;
        if (kl.held) {
            const ImVec4 c = keyColour(kl.hand, d.theme);
            const float f = 0.74f + 0.2f * kl.flash;
            // Its colour strongest at the back, where the note comes in.
            top = mixc(top, c, f);
            bottom = mixc(bottom, c, f * 0.62f);
            front = mixc(front, mixc(c, kBlackC, 0.35f), 0.8f);
        }
        if (gap > 0) dl->AddRectFilled(ImVec2(x1, kbTop), ImVec2(x1 + gap, kbBottom - rad), U32(nat.side, d.inverse ? 1.0f : 0.75f));
        dl->AddRectFilled(ImVec2(x0, faceB - 1), ImVec2(x1, kbBottom), U32(front), rad, ImDrawFlags_RoundCornersBottom);
        fx::VGradient(dl, ImVec2(x0, kbTop), ImVec2(x1, faceB), U32(top), U32(bottom));
        if (ww >= 9) {
            // Light along its left edge and the edge at its front.
            dl->AddRectFilled(ImVec2(x0, kbTop), ImVec2(x0 + 1, faceB), U32(kWhiteC, nat.bevel * (kl.held ? 0.4f : 1.0f)));
            dl->AddRectFilled(ImVec2(x0, faceB - 1), ImVec2(x1, faceB), U32(kWhiteC, nat.edge * (kl.held ? 0.5f : 1.0f)));
        }
        if (kl.held) {
            // Sunk between its neighbours, which shade its sides.
            const float sw = std::min(4 * k, ww * 0.25f), sa = d.inverse ? 0.4f : 0.22f;
            fx::HGradient(dl, ImVec2(x0, kbTop), ImVec2(x0 + sw, faceB), U32(kBlackC, sa), U32(kBlackC, 0));
            fx::HGradient(dl, ImVec2(x1 - sw, kbTop), ImVec2(x1, faceB), U32(kBlackC, 0), U32(kBlackC, sa));
        }
        // Each C named, so you can find your place.
        if (p % 12 == 0 && ww >= 13 * k) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "C%d", p / 12 - 1);
            const float fs = std::round(std::min(12 * k, ww * 0.6f));
            ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
            ImVec4 tc = kl.held ? mixc(nat.text, d.inverse ? kWhiteC : kBlackC, 0.5f) : nat.text;
            dl->AddText(lf, fs, ImVec2(std::round(x0 + (x1 - x0 - ts.x) / 2), std::round(faceB - ts.y - 4 * k)), U32(tc, 0.9f), buf);
        }
    }
    // The sharps: raised, so each shows its sides and throws a shadow on
    // the naturals; a pressed one sits lower and throws less.
    const float sharpH = std::round(keyH * 0.63f);
    for (int p = r.lo; p <= r.hi; p++) {
        if (!IsBlackKey(p)) continue;
        const KeySpan& ks = keys.At(p);
        const KeyLit& kl = lit[size_t(p)];
        const float w = ks.x1 - ks.x0;
        const ImVec2 a(ks.x0, kbTop), b(ks.x1, kbTop + sharpH);
        fx::Halo(dl, ImVec2(a.x + 1, a.y), ImVec2(b.x - 1, b.y - 1), (kl.held ? 3 : 6) * k, U32(kBlackC, d.inverse ? 0.6f : 0.42f), ImVec4(0.45f, 0, 1, 1));
        ImVec4 top = shp.top, bottom = shp.bottom, side = shp.side;
        if (kl.held) {
            const ImVec4 c = d.inverse ? keyColour(kl.hand, d.theme) : mixc(keyColour(kl.hand, d.theme), kBlackC, 0.22f);
            const float f = 0.74f + 0.2f * kl.flash;
            top = mixc(top, c, f * 0.9f);
            bottom = mixc(bottom, c, f);
            side = mixc(side, mixc(c, kBlackC, 0.5f), 0.75f);
        }
        const float rad = std::min(2.5f * k, w * 0.2f);
        dl->AddRectFilled(a, b, U32(side), rad, ImDrawFlags_RoundCornersBottom);
        // Its face, set in from the sides, stopping short of the sloped front.
        const float in = std::clamp(std::round(w * 0.11f), 1.0f, std::max(1.0f, std::round(3 * k)));
        const float slope = std::max(2.0f, std::round(sharpH * 0.075f) - (kl.held ? std::round(1.5f * k) : 0));
        const ImVec2 fa(a.x + in, a.y), fb(b.x - in, b.y - slope);
        shadeRect(dl, fa, fb, top, bottom, rad * 0.6f, ImDrawFlags_RoundCornersBottom);
        if (w >= 8) dl->AddRectFilled(ImVec2(fa.x + 1, fb.y - 2), ImVec2(fb.x - 1, fb.y - 1), U32(kWhiteC, shp.edge * (kl.held ? 0.5f : 1.0f)));
    }
    // The shade the case casts down onto the keys.
    fx::VGradient(dl, ImVec2(fx0, kbTop), ImVec2(fx1, kbTop + 8 * k), U32(kBlackC, 0.4f), U32(kBlackC, 0));
    // A little light where a key has just been struck, in its hand's colour.
    if (!light)
        for (int p = r.lo; p <= r.hi; p++) {
            const KeyLit& kl = lit[size_t(p)];
            if (!kl.held || kl.flash < 0.03f) continue;
            const KeySpan& ks = keys.At(p);
            fx::Glow(dl, ImVec2((ks.x0 + ks.x1) / 2, hitY), (ks.x1 - ks.x0) * 1.2f, 18 * k, U32(HandColour(kl.hand, d.theme), 0.5f * kl.flash));
        }
}

}  // namespace fw
