#include "pianoview.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "fx.h"
#include "highway.h"

namespace fw {

namespace {

ImVec4 hexc(unsigned v) { return ImVec4(float((v >> 16) & 255) / 255, float((v >> 8) & 255) / 255, float(v & 255) / 255, 1); }
ImVec4 mixc(ImVec4 a, ImVec4 b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}
const ImVec4 kWhiteC(1, 1, 1, 1), kBlackC(0, 0, 0, 1);

// A key's place along the keyboard: from x0, w wide.
struct KeyX {
    float x0 = 0, w = 0;
};

}  // namespace

ImVec4 HandColour(int hand, Theme theme) {
    if (theme == Theme::Light) return hand == 0 ? hexc(0x2FA35A) : hexc(0x2F78D6);
    return hand == 0 ? hexc(0x4FD27D) : hexc(0x4A9BF0);
}

void DrawPiano(ImDrawList* dl, ImVec2 pos, ImVec2 size, const PianoDraw& d) {
    const PianoRoll& r = *d.roll;
    const Palette& pal = PaletteOf(d.theme);
    const float k = d.k;
    const bool light = d.theme == Theme::Light;
    ImFont* lf = d.label ? d.label : ImGui::GetFont();
    ImFont* nf = d.number ? d.number : lf;

    // The keys: white ones side by side across the width, black ones
    // over the joins between them, nudged as a real keyboard's are.
    int whites = 0;
    for (int p = r.lo; p <= r.hi; p++) whites += !IsBlackKey(p);
    const float margin = 36 * k;  // room for the bar numbers at the left
    const float ww = std::max(4.0f, (size.x - 2 * margin) / float(std::max(1, whites)));
    const float x0 = pos.x + (size.x - ww * float(whites)) / 2;
    const float keyH = std::clamp(std::min(size.y * 0.2f, ww * 6.2f), 48 * k, 170 * k);
    const float kbTop = std::round(pos.y + size.y - keyH - 8 * k), kbBottom = kbTop + keyH;
    const float topY = pos.y + 52 * k;
    const float bw = ww * 0.6f, bh = keyH * 0.63f;
    std::vector<KeyX> keys(128);
    {
        int wi = 0;
        for (int p = r.lo; p <= r.hi; p++) {
            if (!IsBlackKey(p)) {
                keys[size_t(p)] = {x0 + float(wi) * ww, ww};
                wi++;
            } else {
                static const float nudge[12] = {0, -0.12f, 0, 0.12f, 0, 0, -0.14f, 0, 0, 0, 0.14f, 0};
                float join = x0 + float(wi) * ww;
                keys[size_t(p)] = {join - bw / 2 + nudge[p % 12] * bw, bw};
            }
        }
    }
    const float pps = (kbTop - topY) / float(std::max(0.1, d.ahead));
    auto yOf = [&](double t) { return kbTop - float(t) * pps; };

    // Times to draw: a loop comes round again, as on the highway.
    std::vector<double> offsets{0};
    const bool loop = d.looping && d.selection && d.selB > d.selA + 0.05;
    if (loop) {
        double len = d.selB - d.selA;
        for (int i = 1; i < 16 && i * len < d.ahead + len; i++) offsets.push_back(i * len);
    }
    auto inLoop = [&](double sec) { return !loop || (sec >= d.selA - 1e-6 && sec < d.selB - 1e-6); };

    // The ground: a column for each key's notes to fall down, the black
    // keys' a shade darker, a line at each C and a fainter one at each F.
    const float fx0 = x0, fx1 = x0 + ww * float(whites);
    {
        ImVec4 ground = light ? mixc(pal.card, kBlackC, 0.03f) : mixc(pal.paper, kWhiteC, d.theme == Theme::Oled ? 0.035f : 0.03f);
        fx::VGradient(dl, ImVec2(fx0, topY), ImVec2(fx1, kbTop), U32(ground, 0), U32(ground));
        if (d.theme != Theme::Oled) fx::Glow(dl, ImVec2((fx0 + fx1) / 2, kbTop), (fx1 - fx0) * 0.45f, (kbTop - topY) * 0.6f, U32(pal.accent, light ? 0.05f : 0.08f));
        for (int p = r.lo; p <= r.hi; p++) {
            if (IsBlackKey(p)) {
                const KeyX& kx = keys[size_t(p)];
                fx::VGradient(dl, ImVec2(kx.x0, topY), ImVec2(kx.x0 + kx.w, kbTop), U32(kBlackC, 0), U32(kBlackC, light ? 0.035f : 0.12f));
            } else if (p % 12 == 0 || p % 12 == 5) {
                float x = std::round(keys[size_t(p)].x0) + 0.5f;
                float a = p % 12 == 0 ? (light ? 0.16f : 0.13f) : (light ? 0.07f : 0.05f);
                fx::VGradient(dl, ImVec2(x - 0.5f, topY), ImVec2(x + 0.5f, kbTop), U32(pal.staff, 0), U32(pal.staff, a / 0.5f * 0.5f));
            }
        }
    }

    // The selection, shaded where it's coming down.
    if (d.selection)
        for (double o : offsets) {
            double a = std::max(0.0, d.selA + o - d.now), b = std::min(d.ahead, d.selB + o - d.now);
            if (b > a) dl->AddRectFilled(ImVec2(fx0, yOf(b)), ImVec2(fx1, yOf(a)), U32(pal.select, 0.45f));
        }

    // Bars and beats across, the bar's number and any section at the left.
    for (double o : offsets)
        for (const auto& l : r.lines) {
            double t = l.sec + o - d.now;
            if (t < 0 || t > d.ahead || !inLoop(l.sec)) continue;
            float y = std::round(yOf(t)) + 0.5f;
            float fade = 1 - float(t / d.ahead) * 0.7f;
            if (l.barStart) {
                dl->AddLine(ImVec2(fx0, y), ImVec2(fx1, y), U32(pal.staff, (light ? 0.55f : 0.45f) * fade), 1);
                char buf[16];
                std::snprintf(buf, sizeof buf, "%d", l.bar + 1);
                float fs = 12 * k;
                ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
                dl->AddText(lf, fs, ImVec2(fx0 - ts.x - 4 * k, y - ts.y / 2), U32(pal.muted, 0.8f * fade), buf);
                if (!l.section.empty()) {
                    float ss = 14 * k;
                    ImVec2 at(fx0 + 8 * k, y - ss - 4 * k);
                    ImVec2 st = lf->CalcTextSizeA(ss, 1e9f, 0, l.section.c_str());
                    fx::HGradient(dl, ImVec2(at.x - 6 * k, at.y - 1 * k), ImVec2(at.x + st.x + 22 * k, at.y + st.y + 1 * k), U32(pal.accent, 0.2f * fade), U32(pal.accent, 0));
                    dl->AddText(lf, ss, at, U32(pal.accent, fade), l.section.c_str());
                }
            } else {
                dl->AddLine(ImVec2(fx0, y), ImVec2(fx1, y), U32(pal.staff, (light ? 0.22f : 0.16f) * fade), 1);
            }
        }

    // What each key is doing now: how lit (1 just struck, fading while it's
    // held) and by which hand.
    std::vector<float> lit(128, 0);
    std::vector<int> litHand(128, 0);

    // The notes: white keys' first, so black keys' lie on top where they
    // meet.
    const double far = d.ahead;
    auto first = [&](double from) {
        return size_t(std::lower_bound(r.notes.begin(), r.notes.end(), from, [](const PianoNote& n, double t) { return n.sec < t; }) - r.notes.begin());
    };
    struct Seen {
        const PianoNote* n;
        double t0, t1;
    };
    std::vector<Seen> seen;
    for (double o : offsets) {
        double from = d.now - o - r.longest - 0.01, to = d.now - o + far;
        for (size_t i = first(from); i < r.notes.size() && r.notes[i].sec <= to; i++) {
            const PianoNote& n = r.notes[i];
            if (!inLoop(n.sec) || n.pitch < r.lo || n.pitch > r.hi) continue;
            double t0 = n.sec + o - d.now, t1 = n.endSec + o - d.now;
            if (loop) t1 = std::min(t1, d.selB + o - d.now);
            if (t1 <= 0 || t0 > far) continue;
            seen.push_back({&n, t0, t1});
            if (t0 <= 0 && t1 > 0) {
                float flash = 0.55f + 0.45f * std::exp(-float(-t0) * 6);
                if (flash > lit[size_t(n.pitch)]) lit[size_t(n.pitch)] = flash, litHand[size_t(n.pitch)] = n.hand;
            }
        }
    }
    dl->PushClipRect(ImVec2(pos.x, topY - 2 * k), ImVec2(pos.x + size.x, kbTop), true);
    for (int pass = 0; pass < 2; pass++)
        for (const Seen& s : seen) {
            const PianoNote& n = *s.n;
            const bool black = IsBlackKey(n.pitch);
            if (black != (pass == 1)) continue;
            const KeyX& kx = keys[size_t(n.pitch)];
            const float inset = black ? 0.5f * k : std::max(1.0f, ww * 0.08f);
            ImVec2 a(kx.x0 + inset, yOf(std::min(s.t1, far + 0.2))), b(kx.x0 + kx.w - inset, yOf(std::max(s.t0, -0.05)));
            if (b.y - a.y < 3 * k) a.y = b.y - 3 * k;
            const bool sounding = s.t0 <= 0;
            // Fade in at the top.
            float alpha = std::clamp(float((far - s.t0) / (far * 0.12)), 0.0f, 1.0f);
            ImVec4 c = HandColour(n.hand, d.theme);
            if (black) c = mixc(c, kBlackC, light ? 0.18f : 0.28f);
            const float rad = std::min(5.0f * k, (b.x - a.x) * 0.35f);
            if (sounding && !light) fx::Halo(dl, a, b, 9 * k, U32(c, 0.35f * alpha));
            int from = dl->VtxBuffer.Size;
            dl->AddRectFilled(a, b, U32(c, alpha), rad);
            // Lit from its leading edge, a touch brighter while it sounds.
            ImVec4 top = mixc(c, kBlackC, light ? 0.12f : 0.3f), bottom = mixc(c, kWhiteC, sounding ? 0.35f : 0.12f);
            fx::Shade(dl, from, a.y, b.y, U32(top, alpha), U32(bottom, alpha));
            dl->AddRect(a, b, U32(mixc(c, kWhiteC, light ? 0.1f : 0.4f), 0.75f * alpha), rad, 0, std::max(1.0f, 1.0f * k));
            // Its name at its leading edge, if asked for and it fits.
            if (d.names && b.x - a.x >= 11 * k) {
                std::string nm = NoteName(n.pitch, false);
                float fs = std::min(15 * k, (b.x - a.x) * (nm.size() > 1 ? 0.55f : 0.75f));
                ImVec2 ts = nf->CalcTextSizeA(fs, 1e9f, 0, nm.c_str());
                if (b.y - a.y >= ts.y + 3 * k)
                    dl->AddText(nf, fs, ImVec2(std::round((a.x + b.x - ts.x) / 2), std::round(b.y - ts.y - 3 * k)), U32(hexc(0x111114), 0.85f * alpha), nm.c_str());
            }
        }
    dl->PopClipRect();

    // The keyboard: a dark bed, the line notes land on, then the keys.
    dl->AddRectFilled(ImVec2(fx0 - 6 * k, kbTop - 3 * k), ImVec2(fx1 + 6 * k, kbBottom + 6 * k), U32(light ? hexc(0x2A2A30) : hexc(0x0C0C0F)), 4 * k);
    {
        ImVec4 a = pal.accent;
        fx::GlowH(dl, kbTop - 1 * k, fx0, fx1, 7 * k, U32(a, light ? 0.25f : 0.4f));
        dl->AddRectFilled(ImVec2(fx0, kbTop - 3 * k), ImVec2(fx1, kbTop), U32(mixc(a, kWhiteC, 0.2f), 0.9f));
    }
    const ImVec4 ivoryTop = hexc(0xF7F4EE), ivoryBottom = hexc(0xDCD7CD);
    for (int p = r.lo; p <= r.hi; p++) {
        if (IsBlackKey(p)) continue;
        const KeyX& kx = keys[size_t(p)];
        const float down = lit[size_t(p)] > 0 ? 2 * k : 0;
        ImVec2 a(kx.x0 + 0.5f, kbTop + down), b(kx.x0 + kx.w - 0.5f, kbBottom);
        ImVec4 t = ivoryTop, bo = ivoryBottom;
        if (lit[size_t(p)] > 0) {
            ImVec4 c = HandColour(litHand[size_t(p)], d.theme);
            float f = 0.55f + 0.35f * lit[size_t(p)];
            t = mixc(ivoryTop, c, f * 0.85f);
            bo = mixc(ivoryBottom, c, f);
        }
        int from = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, U32(kWhiteC), std::min(4 * k, ww * 0.2f), ImDrawFlags_RoundCornersBottom);
        fx::Shade(dl, from, a.y, b.y, U32(t), U32(bo));
        // The join to the next key.
        dl->AddLine(ImVec2(b.x, kbTop), ImVec2(b.x, b.y - 1), U32(hexc(0x8A8680), 0.8f), 1);
        // Each C named, so you can find your place.
        if (p % 12 == 0 && ww >= 13 * k) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "C%d", p / 12 - 1);
            float fs = std::min(12 * k, ww * 0.6f);
            ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
            dl->AddText(lf, fs, ImVec2(std::round(a.x + (ww - ts.x) / 2), std::round(b.y - ts.y - 5 * k)), U32(hexc(0x6A665F), 0.9f), buf);
        }
    }
    // The shade the keyboard's lip casts onto the keys.
    fx::VGradient(dl, ImVec2(fx0, kbTop), ImVec2(fx1, kbTop + 6 * k), U32(kBlackC, 0.35f), U32(kBlackC, 0));
    for (int p = r.lo; p <= r.hi; p++) {
        if (!IsBlackKey(p)) continue;
        const KeyX& kx = keys[size_t(p)];
        const float down = lit[size_t(p)] > 0 ? 1.5f * k : 0;
        ImVec2 a(kx.x0, kbTop), b(kx.x0 + kx.w, kbTop + bh + down);
        // Its shadow on the white keys, then the key, lit at its front.
        dl->AddRectFilled(ImVec2(a.x + 1.5f * k, a.y), ImVec2(b.x + 2.5f * k, b.y + 2.5f * k), U32(kBlackC, 0.3f), 2 * k);
        ImVec4 t = hexc(0x1B1B20), bo = hexc(0x3A3A42);
        if (lit[size_t(p)] > 0) {
            ImVec4 c = mixc(HandColour(litHand[size_t(p)], d.theme), kBlackC, 0.25f);
            t = mixc(t, c, 0.7f);
            bo = mixc(bo, c, 0.9f);
        }
        int from = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, U32(kWhiteC), std::min(3 * k, kx.w * 0.25f), ImDrawFlags_RoundCornersBottom);
        fx::Shade(dl, from, a.y, b.y, U32(t), U32(bo));
        // The sloped front where a finger lands.
        float lip = std::max(2.0f, bh * 0.09f);
        dl->AddRectFilled(ImVec2(a.x + kx.w * 0.12f, b.y - lip - 1.5f * k), ImVec2(b.x - kx.w * 0.12f, b.y - 1.5f * k), U32(kWhiteC, lit[size_t(p)] > 0 ? 0.25f : 0.12f), 1.5f * k);
    }
    // A glow up from each key that's sounding, in its hand's colour.
    if (!light)
        for (int p = r.lo; p <= r.hi; p++)
            if (lit[size_t(p)] > 0) {
                const KeyX& kx = keys[size_t(p)];
                fx::Glow(dl, ImVec2(kx.x0 + kx.w / 2, kbTop - 2 * k), kx.w * 1.1f, 16 * k * lit[size_t(p)],
                         U32(HandColour(litHand[size_t(p)], d.theme), 0.45f * lit[size_t(p)]));
            }
}

}  // namespace fw
