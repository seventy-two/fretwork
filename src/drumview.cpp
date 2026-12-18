#include "drumview.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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
constexpr float kPi = 3.14159265f;

// Where a piece sits in the picture of the kit, and how big. The kit is
// measured in units of its own (a snare is about a unit and a half
// across); it stands 4.2 of them tall.
struct Geo {
    float row;     // its struck face's centre: 0 at the top of the picture, 1 at the floor
    float rx;      // half its width
    float squash;  // how flat a round face looks from the seat
    float shell;   // a drum's depth below its head
    int layer;     // what's drawn over what: 0 the kick, 1 what hangs over it, 2 what stands nearest, 3 the high cymbals
};
constexpr float kKitHeight = 4.2f;

Geo geoOf(Piece p) {
    switch (p) {
    case Piece::Kick: return {0.675f, 1.42f, 0.94f, 0, 0};
    case Piece::Snare: return {0.66f, 0.78f, 0.44f, 0.30f, 2};
    case Piece::HiHat: return {0.50f, 0.74f, 0.30f, 0, 2};
    case Piece::Tom1: return {0.36f, 0.58f, 0.44f, 0.50f, 1};
    case Piece::Tom2: return {0.37f, 0.62f, 0.44f, 0.54f, 1};
    case Piece::Tom3: return {0.38f, 0.66f, 0.44f, 0.58f, 1};
    case Piece::Tom4: return {0.39f, 0.70f, 0.44f, 0.62f, 1};
    case Piece::Floor1: return {0.64f, 0.82f, 0.44f, 0.95f, 2};
    case Piece::Floor2: return {0.67f, 0.88f, 0.44f, 0.95f, 2};
    case Piece::Crash1: return {0.15f, 0.95f, 0.30f, 0, 3};
    case Piece::Crash2: return {0.14f, 1.00f, 0.30f, 0, 3};
    case Piece::Ride: return {0.27f, 1.06f, 0.31f, 0, 3};
    case Piece::China: return {0.25f, 0.92f, 0.30f, 0, 3};
    case Piece::Splash: return {0.11f, 0.56f, 0.30f, 0, 3};
    case Piece::Cowbell: return {0.31f, 0.26f, 0.5f, 0.40f, 1};
    case Piece::Perc1: return {0.44f, 0.52f, 0.34f, 0, 2};
    case Piece::Perc2: return {0.56f, 0.50f, 0.44f, 1.0f, 2};
    default: return {0.5f, 0.5f, 0.44f, 0.3f, 2};
    }
}

// How a piece is answering a note: how long ago it was struck (song
// seconds), how hard, and how.
struct React {
    float age = 1e9f;
    float strength = 0;
    Strike strike = Strike::Normal;
    // Glow is how lit it still is, fading over about `tau` seconds.
    float Glow(float tau) const { return age > tau * 8 ? 0 : strength * std::exp(-age / tau); }
};

// The kit's painter: the drawing list, sizes and the colours of its
// wood, metal and heads for the theme.
struct KitPaint {
    ImDrawList* dl;
    float k, u;
    bool light;
    ImVec4 chromeHi, chromeLo, shellHi, shellLo, headHi, headLo, brassHi, brassMid, brassLo;

    void shade(int from, ImVec2 a, ImVec2 b, ImVec4 ca, ImVec4 cb) const {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, from, dl->VtxBuffer.Size, a, b, U32(ca), U32(cb));
    }

    // side fills the side of an upright cylinder seen from above its top,
    // from the level `top` down to the front of its bottom rim at
    // `bottom`, lit from the upper left so it reads as round. With
    // `band`, its top edge is rounded as the bottom is: a hoop's side.
    void side(float cx, float top, float bottom, float rx, float ry, ImVec4 lo, ImVec4 hi, bool band = false) const {
        constexpr int kN = 28;
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        dl->PrimReserve(kN * 6, (kN + 1) * 2);
        const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
        for (int i = 0; i <= kN; i++) {
            float t = -1 + 2.0f * float(i) / kN;
            float e = ry * std::sqrt(std::max(0.0f, 1 - t * t));
            float b = std::clamp(1 - (t + 0.25f) * (t + 0.25f) / 1.1f, 0.0f, 1.0f);
            float s = std::exp(-(t + 0.5f) * (t + 0.5f) / 0.02f) * 0.22f;
            ImU32 col = U32(mixc(mixc(lo, hi, b), kWhiteC, s));
            float x = cx + t * rx;
            dl->PrimWriteVtx(ImVec2(x, band ? top + e : top), uv, col);
            dl->PrimWriteVtx(ImVec2(x, bottom + e), uv, col);
        }
        for (int i = 0; i < kN; i++) {
            ImDrawIdx a = ImDrawIdx(base + i * 2);
            dl->PrimWriteIdx(a);
            dl->PrimWriteIdx(ImDrawIdx(a + 1));
            dl->PrimWriteIdx(ImDrawIdx(a + 3));
            dl->PrimWriteIdx(a);
            dl->PrimWriteIdx(ImDrawIdx(a + 3));
            dl->PrimWriteIdx(ImDrawIdx(a + 2));
        }
    }

    // frontArc is the near half of an ellipse, as a line.
    void frontArc(ImVec2 c, float rx, float ry, ImU32 col, float thick) const {
        ImVec2 pts[25];
        for (int i = 0; i <= 24; i++) {
            float a = kPi * float(i) / 24;
            pts[i] = ImVec2(c.x + std::cos(a) * rx, c.y + std::sin(a) * ry);
        }
        dl->AddPolyline(pts, 25, col, 0, thick);
    }

    // wedge is a slice of a turned ellipse from its centre out: the shine
    // on a cymbal.
    void wedge(ImVec2 c, float rx, float ry, float rot, float at, float width, ImU32 col) const {
        ImVec2 pts[8];
        pts[0] = c;
        const float cr = std::cos(rot), sr = std::sin(rot);
        for (int i = 0; i < 7; i++) {
            float a = at - width / 2 + width * float(i) / 6;
            float x = std::cos(a) * rx, y = std::sin(a) * ry;
            pts[i + 1] = ImVec2(c.x + x * cr - y * sr, c.y + x * sr + y * cr);
        }
        dl->AddConvexPolyFilled(pts, 8, col);
    }

    // stand is a thin tube from a point down to the floor, with a foot.
    void stand(float x, float from, float floor) const {
        if (floor <= from) return;
        const ImU32 col = U32(chromeLo, light ? 0.75f : 0.6f);
        dl->AddLine(ImVec2(x, from), ImVec2(x, floor - 0.1f * u), col, std::max(1.5f, 1.8f * k));
        dl->AddLine(ImVec2(x, floor - 0.3f * u), ImVec2(x - 0.22f * u, floor), col, std::max(1.2f, 1.4f * k));
        dl->AddLine(ImVec2(x, floor - 0.3f * u), ImVec2(x + 0.22f * u, floor), col, std::max(1.2f, 1.4f * k));
    }

    // drum is a tom, snare or floor tom: its shell and lugs, the hoops,
    // the head. Struck, the head sinks a little and takes the note's
    // colour (the hoop instead, for a side stick), fading.
    void drum(ImVec2 c, float rx, float ry, float shell, ImVec4 lo, ImVec4 hi, ImVec4 col, const React& r) const {
        const float lit = r.Glow(0.14f), dip = std::min(ry * 0.3f, 2.2f * k * r.Glow(0.07f));
        side(c.x, c.y, c.y + shell, rx, ry, lo, hi);
        // Soften the shell's upright edges, which the strip leaves hard.
        dl->AddLine(ImVec2(c.x - rx, c.y), ImVec2(c.x - rx, c.y + shell), U32(lo, 0.9f), 1);
        dl->AddLine(ImVec2(c.x + rx, c.y), ImVec2(c.x + rx, c.y + shell), U32(lo, 0.9f), 1);
        if (shell > 0.42f * u)
            for (float t : {-0.66f, -0.05f, 0.6f}) {
                float x = c.x + t * rx, e = ry * std::sqrt(1 - t * t);
                dl->AddRectFilled(ImVec2(x - 1.3f * k, c.y + e + shell * 0.34f), ImVec2(x + 1.3f * k, c.y + e + shell * 0.68f), U32(chromeHi, 0.62f), 1 * k);
            }
        // The bottom hoop, a little proud of the shell.
        const float hb = std::max(2.5f, 3.2f * k);
        side(c.x, c.y + shell - hb, c.y + shell, rx + 1 * k, ry + 0.5f * k, mixc(chromeLo, kBlackC, 0.25f), chromeHi, true);
        frontArc(ImVec2(c.x, c.y + shell), rx + 1 * k, ry + 0.5f * k, U32(mixc(chromeLo, kBlackC, 0.3f), 0.9f), 1);
        // The top hoop: its side, then its top edge.
        const float hoop = std::max(2.0f * k, rx * 0.075f);
        dl->AddEllipseFilled(ImVec2(c.x, c.y + hoop * 0.9f), ImVec2(rx, ry), U32(chromeLo));
        int from = dl->VtxBuffer.Size;
        dl->AddEllipseFilled(c, ImVec2(rx, ry), IM_COL32_WHITE);
        shade(from, ImVec2(c.x - rx, c.y - ry), ImVec2(c.x + rx, c.y + ry), chromeHi, mixc(chromeHi, chromeLo, 0.7f));
        from = dl->VtxBuffer.Size;
        ImVec2 hc(c.x, c.y + dip * 0.5f), hr(rx - hoop, std::max(1.0f, ry - hoop * 0.62f - dip * 0.5f));
        dl->AddEllipseFilled(hc, hr, IM_COL32_WHITE);
        shade(from, ImVec2(c.x - rx * 0.7f, c.y - ry), ImVec2(c.x + rx * 0.7f, c.y + ry), headHi, headLo);
        dl->AddEllipse(hc, hr, U32(kBlackC, light ? 0.18f : 0.3f), 0, 0, 1);
        if (lit > 0.01f) {
            if (r.strike == Strike::Rim) {
                dl->AddEllipse(c, ImVec2(rx - hoop * 0.5f, ry - hoop * 0.3f), U32(mixc(col, kWhiteC, 0.25f), std::min(1.0f, lit * 1.2f)), 0, 0, hoop * 1.1f);
                dl->AddEllipseFilled(hc, hr, U32(col, 0.22f * lit));
            } else {
                dl->AddEllipseFilled(hc, hr, U32(col, std::min(0.85f, 0.8f * lit)));
                dl->AddEllipseFilled(hc, ImVec2(hr.x * 0.55f, hr.y * 0.55f), U32(mixc(col, kWhiteC, 0.5f), 0.35f * lit));
            }
        }
    }

    // cymbal is one cymbal from above: its edge's thickness, the bronze
    // lit across, lathe rings, two wedges of shine, the bell. Struck, it
    // takes the note's colour (only its bell, for a bell note), fading.
    // A china's edge turns up.
    void cymbal(ImVec2 c, float rx, float ry, float rot, ImVec4 col, float lit, bool bellOnly, bool china, float bellSize) const {
        dl->AddEllipseFilled(ImVec2(c.x, c.y + std::max(1.5f, 1.8f * k)), ImVec2(rx, ry), U32(brassLo), rot);
        int from = dl->VtxBuffer.Size;
        dl->AddEllipseFilled(c, ImVec2(rx, ry), IM_COL32_WHITE, rot);
        shade(from, ImVec2(c.x - rx * 0.85f, c.y - ry), ImVec2(c.x + rx * 0.85f, c.y + ry), brassHi, brassMid);
        for (float f : {0.8f, 0.6f, 0.42f}) dl->AddEllipse(c, ImVec2(rx * f, ry * f), U32(brassLo, 0.3f), rot, 0, 1);
        if (china) dl->AddEllipse(c, ImVec2(rx * 0.86f, ry * 0.86f), U32(brassLo, 0.75f), rot, 0, std::max(1.5f, rx * 0.05f));
        wedge(c, rx, ry, rot, -2.45f, 0.34f, U32(kWhiteC, light ? 0.3f : 0.2f));
        wedge(c, rx, ry, rot, 0.7f, 0.26f, U32(kWhiteC, light ? 0.18f : 0.11f));
        dl->AddEllipse(c, ImVec2(rx, ry), U32(mixc(brassHi, kWhiteC, 0.3f), 0.5f), rot, 0, 1);
        // The bell, standing up from the middle.
        const float bw = rx * bellSize, bh = bw * 0.62f;
        ImVec2 bc(c.x, c.y - bh * 0.35f);
        dl->AddEllipseFilled(ImVec2(bc.x, bc.y + bh * 0.3f), ImVec2(bw * 1.08f, bh * 1.02f), U32(brassLo, 0.75f));
        from = dl->VtxBuffer.Size;
        dl->AddEllipseFilled(bc, ImVec2(bw, bh), IM_COL32_WHITE);
        shade(from, ImVec2(bc.x - bw, bc.y - bh), ImVec2(bc.x + bw, bc.y + bh), mixc(brassHi, kWhiteC, 0.3f), brassMid);
        dl->AddEllipseFilled(ImVec2(bc.x - bw * 0.28f, bc.y - bh * 0.3f), ImVec2(bw * 0.3f, bh * 0.22f), U32(kWhiteC, 0.45f));
        dl->AddCircleFilled(ImVec2(bc.x, bc.y - bh * 0.25f), std::max(1.2f, 1.5f * k), U32(mixc(chromeLo, kBlackC, 0.4f)));
        if (lit > 0.01f) {
            if (bellOnly) {
                dl->AddEllipseFilled(bc, ImVec2(bw, bh), U32(mixc(col, kWhiteC, 0.3f), std::min(0.95f, lit)));
                dl->AddEllipse(c, ImVec2(rx * 0.42f, ry * 0.42f), U32(col, 0.5f * lit), rot, 0, std::max(1.5f, 1.5f * k));
            } else {
                dl->AddEllipseFilled(c, ImVec2(rx, ry), U32(col, std::min(0.7f, 0.62f * lit)), rot);
                dl->AddEllipse(c, ImVec2(rx, ry), U32(mixc(col, kWhiteC, 0.45f), std::min(1.0f, lit)), rot, 0, std::max(1.5f, 1.6f * k));
            }
        }
    }
};

// gem draws one falling note, centred on c: a pad for a drum, a disc for
// a cymbal. An open hi-hat is a ring and a side stick a hollow pad (not
// the usual stroke); a ride's bell is a small disc with a bright middle;
// a hi-hat closed with the foot is a short bar, as the kick's are bars.
void gem(ImDrawList* dl, ImVec2 c, float w, float h, ImVec4 col, float alpha, bool disc, Strike strike, bool accent, bool light, float k) {
    const ImVec4 top = mixc(col, kBlackC, light ? 0.12f : 0.3f), bottom = mixc(col, kWhiteC, accent ? 0.3f : 0.12f);
    const ImVec4 edge = mixc(col, kWhiteC, accent ? 0.75f : light ? 0.1f : 0.4f);
    const float line = std::max(1.0f, (accent ? 1.8f : 1.0f) * k);
    ImVec2 a(c.x - w / 2, c.y - h / 2), b(c.x + w / 2, c.y + h / 2);
    if (strike == Strike::Pedal) {
        float bh = std::max(3.0f, 5 * k);
        ImVec2 pa(c.x - w * 0.28f, c.y - bh / 2), pb(c.x + w * 0.28f, c.y + bh / 2);
        int from = dl->VtxBuffer.Size;
        dl->AddRectFilled(pa, pb, U32(kWhiteC, alpha), bh / 2);
        fx::Shade(dl, from, pa.y, pb.y, U32(top, alpha), U32(bottom, alpha));
        return;
    }
    if (strike == Strike::Open || strike == Strike::Rim) {
        const float t = std::max(2.2f * k, h * 0.2f);
        if (disc) {
            dl->AddEllipseFilled(c, ImVec2(w / 2, h / 2), U32(col, 0.16f * alpha));
            dl->AddEllipse(c, ImVec2(w / 2 - t / 2, h / 2 - t / 2), U32(mixc(col, kWhiteC, light ? 0 : 0.15f), alpha), 0, 0, t);
        } else {
            dl->AddRectFilled(a, b, U32(col, 0.16f * alpha), 5 * k);
            dl->AddRect(ImVec2(a.x + t / 2, a.y + t / 2), ImVec2(b.x - t / 2, b.y - t / 2), U32(mixc(col, kWhiteC, light ? 0 : 0.15f), alpha), 4 * k, 0, t);
        }
        return;
    }
    if (strike == Strike::Bell) {
        w *= 0.56f;
        a.x = c.x - w / 2;
        b.x = c.x + w / 2;
    }
    int from = dl->VtxBuffer.Size;
    if (disc) dl->AddEllipseFilled(c, ImVec2(w / 2, h / 2), U32(kWhiteC, alpha));
    else dl->AddRectFilled(a, b, U32(kWhiteC, alpha), std::min(5.0f * k, h * 0.4f));
    fx::Shade(dl, from, a.y, b.y, U32(top, alpha), U32(bottom, alpha));
    if (disc) dl->AddEllipse(c, ImVec2(w / 2, h / 2), U32(edge, 0.8f * alpha), 0, 0, line);
    else dl->AddRect(a, b, U32(edge, 0.8f * alpha), std::min(5.0f * k, h * 0.4f), 0, line);
    if (strike == Strike::Bell) dl->AddEllipseFilled(c, ImVec2(w * 0.2f, h * 0.24f), U32(kWhiteC, 0.9f * alpha));
}

}  // namespace

ImVec4 PieceColour(Piece p, Theme theme) {
    ImVec4 c;
    switch (p) {
    case Piece::Kick: return PaletteOf(theme).accent;
    case Piece::Snare: c = hexc(0xF2586B); break;
    case Piece::HiHat: c = hexc(0xF4CF4E); break;
    case Piece::Tom1: c = hexc(0x5DD68B); break;
    case Piece::Tom2: c = hexc(0x41CDA6); break;
    case Piece::Tom3: c = hexc(0x38C3C2); break;
    case Piece::Tom4: c = hexc(0x3DB3DC); break;
    case Piece::Floor1: c = hexc(0x4C9BF2); break;
    case Piece::Floor2: c = hexc(0x6384F0); break;
    case Piece::Crash1: c = hexc(0xFFA245); break;
    case Piece::Crash2: c = hexc(0xFF8650); break;
    case Piece::Ride: c = hexc(0xE9B94A); break;
    case Piece::China: c = hexc(0xF2705F); break;
    case Piece::Splash: c = hexc(0xF7E07C); break;
    case Piece::Cowbell: c = hexc(0xC8A37C); break;
    case Piece::Perc1: c = hexc(0xD78BE3); break;
    default: c = hexc(0xAEB6C4); break;
    }
    // On white the pale ones want more weight.
    return theme == Theme::Light ? mixc(c, kBlackC, 0.16f) : c;
}

void DrawDrums(ImDrawList* dl, ImVec2 pos, ImVec2 size, const DrumDraw& d) {
    const DrumChart& c = *d.chart;
    const DrumKit& kit = c.kit;
    const Palette& pal = PaletteOf(d.theme);
    const float k = d.k;
    const bool light = d.theme == Theme::Light, oled = d.theme == Theme::Oled;
    ImFont* lf = d.label ? d.label : ImGui::GetFont();
    ImFont* nf = d.number ? d.number : lf;

    if (kit.pieces.empty()) {
        const char* msg = "No drum notes in this track";
        ImVec2 ts = lf->CalcTextSizeA(15 * k, 1e9f, 0, msg);
        dl->AddText(lf, 15 * k, ImVec2(std::round(pos.x + (size.x - ts.x) / 2), std::round(pos.y + size.y * 0.45f)), U32(pal.muted), msg);
        return;
    }

    // The lanes side by side, as wide as there's room for but no wider
    // than keeps the kit under them looking like one; the kit as big as
    // its lanes let it be, up to three eighths of the height.
    const int lanes = kit.columns;
    const float span = float(lanes > 0 ? lanes : 3);  // a kick on its own still gets a width
    const float margin = 36 * k;                      // room for the bar numbers at the left
    const float uMax = std::min(size.y * 0.38f, 340 * k) / kKitHeight;
    // A few pieces want more room each than many do, or they'd crowd
    // the kick.
    const float widest = uMax * (1.45f + 0.5f * std::clamp(float(6 - lanes) / 4, 0.0f, 1.0f));
    const float p = std::max(8.0f, std::min((size.x - 2 * margin) / span, widest));
    const float u = std::min(uMax, p / 1.3f);
    const float kitH = kKitHeight * u, strip = 21 * k;
    const float floorY = std::round(pos.y + size.y - 9 * k), kitTop = floorY - kitH;
    const float topY = pos.y + 52 * k;
    const float hitY = std::max(topY + 40 * k, std::round(kitTop - strip));
    // The lanes and the kit together sit in the middle: a small kit's
    // kick stands out beyond its lanes.
    auto across = [&](const KitPiece& kp) { return lanes > 0 ? kp.x * p : span * p / 2; };
    float left = 0, right = span * p;
    for (const auto& kp : kit.pieces) {
        float r = geoOf(kp.piece).rx * u;
        left = std::min(left, across(kp) - r);
        right = std::max(right, across(kp) + r);
    }
    const float x0 = std::round(pos.x + (size.x - (right - left)) / 2 - left), x1 = x0 + span * p;
    const float pps = (hitY - topY) / float(std::max(0.1, d.ahead));
    auto yOf = [&](double t) { return hitY - float(t) * pps; };
    auto centreOf = [&](const KitPiece& kp) { return x0 + across(kp); };

    std::vector<ImVec4> colour;
    for (const auto& kp : kit.pieces) colour.push_back(PieceColour(kp.piece, d.theme));
    const int kickAt = kit.Find(Piece::Kick);

    // Times to draw: a loop comes round again, as on the highway.
    std::vector<double> offsets{0};
    const bool loop = d.looping && d.selection && d.selB > d.selA + 0.05;
    if (loop) {
        double len = d.selB - d.selA;
        for (int i = 1; i < 16 && i * len < d.ahead + len; i++) offsets.push_back(i * len);
    }
    auto inLoop = [&](double sec) { return !loop || (sec >= d.selA - 1e-6 && sec < d.selB - 1e-6); };

    // What each piece is doing now: the last note that landed on it. The
    // kick's feet and the hi-hat's pedal answer for themselves.
    std::vector<React> react(kit.pieces.size());
    React foot[2], pedal;
    {
        auto it = std::lower_bound(c.hits.begin(), c.hits.end(), d.now - 2.5, [](const DrumHit& h, double t) { return h.sec < t; });
        for (; it != c.hits.end() && it->sec <= d.now; ++it) {
            if (it->piece < 0 || !inLoop(it->sec)) continue;
            React r;
            r.age = float(d.now - it->sec);
            r.strength = (0.4f + 0.6f * it->velocity) * (it->ghost ? 0.5f : 1) * (it->grace ? 0.6f : 1);
            r.strike = it->strike;
            if (it->strike == Strike::Pedal) {
                pedal = r;
                continue;  // the foot shuts the hats; nothing strikes them
            }
            react[size_t(it->piece)] = r;
            if (it->piece == kickAt) foot[it->foot & 1] = r;
        }
    }

    // The ground: a lane for each piece's notes to fall down, every other
    // one a shade darker, each tinted its own colour towards the line.
    {
        ImVec4 ground = light ? mixc(pal.card, kBlackC, 0.03f) : mixc(pal.paper, kWhiteC, oled ? 0.035f : 0.03f);
        fx::VGradient(dl, ImVec2(x0, topY), ImVec2(x1, hitY), U32(ground, 0), U32(ground));
        if (!oled) fx::Glow(dl, ImVec2((x0 + x1) / 2, hitY), (x1 - x0) * 0.45f, (hitY - topY) * 0.6f, U32(pal.accent, light ? 0.04f : 0.06f));
        for (size_t i = 0; i < kit.pieces.size(); i++) {
            const KitPiece& kp = kit.pieces[i];
            if (kp.column < 0) continue;
            float lx = x0 + float(kp.column) * p;
            if (kp.column % 2) fx::VGradient(dl, ImVec2(lx, topY), ImVec2(lx + p, hitY), U32(kBlackC, 0), U32(kBlackC, light ? 0.03f : 0.1f));
            fx::VGradient(dl, ImVec2(lx, hitY - (hitY - topY) * 0.45f), ImVec2(lx + p, hitY), U32(colour[i], 0), U32(colour[i], light ? 0.07f : 0.055f));
            if (kp.column > 0) {
                float x = std::round(lx) + 0.5f;
                fx::VGradient(dl, ImVec2(x - 0.5f, topY), ImVec2(x + 0.5f, hitY), U32(pal.staff, 0), U32(pal.staff, light ? 0.3f : 0.22f));
            }
        }
    }

    // The selection, shaded where it's coming down.
    if (d.selection)
        for (double o : offsets) {
            double a = std::max(0.0, d.selA + o - d.now), b = std::min(d.ahead, d.selB + o - d.now);
            if (b > a) dl->AddRectFilled(ImVec2(x0, yOf(b)), ImVec2(x1, yOf(a)), U32(pal.select, 0.45f));
        }

    // Bars and beats across, the bar's number and any section at the left.
    for (double o : offsets)
        for (const auto& l : c.lines) {
            double t = l.sec + o - d.now;
            if (t < 0 || t > d.ahead || !inLoop(l.sec)) continue;
            float y = std::round(yOf(t)) + 0.5f;
            float fade = 1 - float(t / d.ahead) * 0.7f;
            if (l.barStart) {
                dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), U32(pal.staff, (light ? 0.55f : 0.45f) * fade), 1);
                char buf[16];
                std::snprintf(buf, sizeof buf, "%d", l.bar + 1);
                float fs = 12 * k;
                ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
                dl->AddText(lf, fs, ImVec2(x0 - ts.x - 4 * k, y - ts.y / 2), U32(pal.muted, 0.8f * fade), buf);
                if (!l.section.empty()) {
                    float ss = 14 * k;
                    ImVec2 at(x0 + 8 * k, y - ss - 4 * k);
                    ImVec2 st = lf->CalcTextSizeA(ss, 1e9f, 0, l.section.c_str());
                    fx::HGradient(dl, ImVec2(at.x - 6 * k, at.y - 1 * k), ImVec2(at.x + st.x + 22 * k, at.y + st.y + 1 * k), U32(pal.accent, 0.2f * fade), U32(pal.accent, 0));
                    dl->AddText(lf, ss, at, U32(pal.accent, fade), l.section.c_str());
                }
            } else {
                dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), U32(pal.staff, (light ? 0.22f : 0.16f) * fade), 1);
            }
        }

    // The notes. Kicks first, right across under the rest (a half each
    // way for the two feet of a double pedal); then rolls' tails, then
    // each lane's notes.
    const double far = d.ahead;
    auto first = [&](double from) {
        return size_t(std::lower_bound(c.hits.begin(), c.hits.end(), from, [](const DrumHit& h, double t) { return h.sec < t; }) - c.hits.begin());
    };
    struct Seen {
        const DrumHit* h;
        double t;
        double rollTo;  // where its roll ends, or t
    };
    std::vector<Seen> seen;
    // A note is a fifth as tall as its lane is wide, less where so much
    // is shown that fast notes would run together.
    const float gemW = p * 0.76f, gemH = std::clamp(std::min(p * 0.2f, pps * 0.07f), 8 * k, 18 * k);
    const double past = double(gemH) / std::max(1.0f, pps);  // a note slides under the line rather than blinking out
    for (double o : offsets) {
        double from = d.now - o - c.longestRoll - past - 0.01, to = d.now - o + far + past;
        for (size_t i = first(from); i < c.hits.size() && c.hits[i].sec <= to; i++) {
            const DrumHit& h = c.hits[i];
            if (h.piece < 0 || !inLoop(h.sec)) continue;
            double t = h.sec + o - d.now, rollTo = h.rollEnd > h.sec ? h.rollEnd + o - d.now : t;
            if (loop) rollTo = std::min(rollTo, d.selB + o - d.now);
            if (rollTo < -past || t > far + past) continue;
            seen.push_back({&h, t, rollTo});
        }
    }
    auto fadeIn = [&](double t) { return std::clamp(float((far - t) / (far * 0.12)), 0.0f, 1.0f); };
    dl->PushClipRect(ImVec2(pos.x, topY - 2 * k), ImVec2(pos.x + size.x, hitY), true);
    if (kickAt >= 0) {
        const ImVec4 kc = colour[size_t(kickAt)];
        // The feet part at the kick, if it's among the lanes.
        const float kx = kit.pieces[size_t(kickAt)].x, inset = 3 * k;
        const float mid = kx > 0 && kx < float(lanes) ? x0 + kx * p : (x0 + x1) / 2;
        for (const Seen& s : seen) {
            const DrumHit& h = *s.h;
            if (h.piece != kickAt || s.t < -past) continue;
            const bool soft = h.ghost || h.grace;
            float bh = std::max(3.0f, (h.accent ? 6.0f : 4.5f) * k) * (soft ? 0.7f : 1);
            float alpha = fadeIn(s.t) * (soft ? 0.5f : 1);
            float a = x0 + inset, b = x1 - inset, y = yOf(s.t);
            const ImVec4 topC = mixc(kc, kBlackC, light ? 0.05f : 0.2f), bottomC = mixc(kc, kWhiteC, h.accent ? 0.4f : 0.2f);
            auto bar = [&](float from, float to, float thick, float al) {
                int v = dl->VtxBuffer.Size;
                dl->AddRectFilled(ImVec2(from, y - thick / 2), ImVec2(to, y + thick / 2), U32(kWhiteC, al), thick / 2);
                fx::Shade(dl, v, y - thick / 2, y + thick / 2, U32(topC, al), U32(bottomC, al));
            };
            if (kit.doubleKick) {
                // A thin rule right across, so it lines up with every
                // lane, and the foot's own half of it thick: the leading
                // foot is the right one, unless the kit's left-handed.
                bar(a, b, std::max(2.0f, bh * 0.4f), alpha * 0.55f);
                if ((h.foot == 0) != kit.leftHanded) a = mid + 3 * k;
                else b = mid - 3 * k;
            }
            bar(a, b, bh, alpha);
        }
    }
    for (const Seen& s : seen) {
        const DrumHit& h = *s.h;
        if (h.piece == kickAt || s.rollTo <= s.t) continue;
        const KitPiece& kp = kit.pieces[size_t(h.piece)];
        float cx = centreOf(kp), w = gemW * 0.42f;
        dl->AddRectFilled(ImVec2(cx - w / 2, yOf(std::min(s.rollTo, far + 0.2))), ImVec2(cx + w / 2, yOf(std::max(s.t, -past))), U32(colour[size_t(h.piece)], 0.3f * fadeIn(s.t)), 3 * k);
    }
    for (const Seen& s : seen) {
        const DrumHit& h = *s.h;
        if (h.piece == kickAt || s.t < -past || s.t > far + past) continue;
        const KitPiece& kp = kit.pieces[size_t(h.piece)];
        const ImVec4 col = colour[size_t(h.piece)];
        const bool disc = IsCymbal(kp.piece) || kp.piece == Piece::Perc1;
        float w = gemW, hh = gemH, alpha = fadeIn(s.t);
        ImVec2 at(centreOf(kp), yOf(s.t));
        if (h.grace) {
            // A flam's small note, up and to one side of the note it leads to.
            w *= 0.46f;
            hh *= 0.62f;
            at.x -= gemW * 0.3f;
            at.y -= gemH * 0.82f;
            alpha *= 0.9f;
        } else if (h.ghost) {
            w *= 0.58f;
            hh *= 0.7f;
            alpha *= 0.6f;
        } else if (h.accent) {
            w = std::min(p * 0.92f, w * 1.1f);
            hh *= 1.2f;
        }
        if (h.roll) hh = std::max(3 * k, hh * 0.45f);  // a roll's strokes are rungs on its tail
        if (!light && !h.ghost && !h.grace && h.accent) fx::Halo(dl, ImVec2(at.x - w / 2, at.y - hh / 2), ImVec2(at.x + w / 2, at.y + hh / 2), 6 * k, U32(col, 0.22f * alpha));
        gem(dl, at, w, hh, col, alpha, disc, h.strike, h.accent && !h.ghost && !h.grace, light, k);
        if (d.names && !h.grace && !h.ghost && !h.roll && h.strike != Strike::Pedal) {
            const bool hollow = h.strike == Strike::Open || h.strike == Strike::Rim;
            const char* nm = kp.label.c_str();
            float fs = std::min(11.5f * k, hh * 0.82f);
            ImVec2 ts = nf->CalcTextSizeA(fs, 1e9f, 0, nm);
            if (ts.x + 6 * k <= w * (h.strike == Strike::Bell ? 0.56f : 1))
                dl->AddText(nf, fs, ImVec2(std::round(at.x - ts.x / 2), std::round(at.y - ts.y / 2)), hollow ? U32(mixc(col, light ? kBlackC : kWhiteC, 0.25f), alpha) : U32(hexc(0x111114), 0.85f * alpha), nm);
        }
    }
    dl->PopClipRect();

    // The kit, on its floor: a soft shadow, the light each note sends
    // down from the line to its piece, the stands, then the pieces from
    // the back to the front.
    KitPaint kp;
    kp.dl = dl;
    kp.k = k;
    kp.u = u;
    kp.light = light;
    const float dim = light ? 1.0f : oled ? 0.74f : 0.84f;  // nothing in the kit should glare on a dark ground
    auto dimmed = [&](unsigned v) { return mixc(kBlackC, hexc(v), dim); };
    kp.chromeHi = light ? hexc(0xB9BEC6) : dimmed(0xD2D6DC);
    kp.chromeLo = light ? hexc(0x767C86) : dimmed(0x6F747E);
    kp.shellHi = light ? mixc(pal.accent, kBlackC, 0.28f) : mixc(pal.accent, kBlackC, oled ? 0.5f : 0.42f);
    kp.shellLo = mixc(pal.accent, kBlackC, light ? 0.72f : 0.82f);
    kp.headHi = dimmed(0xF3F0EA);
    kp.headLo = dimmed(0xD4CFC5);
    kp.brassHi = dimmed(0xEBCB78);
    kp.brassMid = dimmed(0xB58D3C);
    kp.brassLo = dimmed(0x6E5220);

    struct Placed {
        int index;
        Geo g;
        ImVec2 c;      // its struck face's centre
        float rx, ry;
    };
    std::vector<Placed> placed;
    for (size_t i = 0; i < kit.pieces.size(); i++) {
        Geo g = geoOf(kit.pieces[i].piece);
        placed.push_back({int(i), g, ImVec2(centreOf(kit.pieces[i]), kitTop + g.row * kitH), g.rx * u, g.rx * u * g.squash});
    }
    std::stable_sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.g.layer != b.g.layer ? a.g.layer < b.g.layer : a.g.row < b.g.row; });
    const float kitMid = x0 + (left + right) / 2;

    fx::Glow(dl, ImVec2(kitMid, floorY - 0.25f * u), (right - left) * 0.62f + u, 1.1f * u, U32(kBlackC, light ? 0.16f : oled ? 0.0f : 0.4f));
    // From the line to each piece: a faint thread always, and light down
    // it for a moment when a note lands.
    for (const Placed& pl : placed) {
        const KitPiece& piece = kit.pieces[size_t(pl.index)];
        if (piece.column < 0) continue;
        const ImVec4 col = colour[size_t(pl.index)];
        float x = std::round(pl.c.x);
        fx::VGradient(dl, ImVec2(x - 0.5f, hitY + strip), ImVec2(x + 0.5f, pl.c.y), U32(col, light ? 0.3f : 0.2f), U32(col, light ? 0.12f : 0.07f));
        float lit = react[size_t(pl.index)].Glow(0.09f);
        if (lit > 0.01f) {
            // Soft at its sides: two halves, each fading outwards.
            float w = gemW * 0.42f;
            ImU32 none = U32(col, 0), ct = U32(col, (light ? 0.3f : 0.2f) * lit), cb = U32(col, (light ? 0.5f : 0.4f) * lit);
            dl->AddRectFilledMultiColor(ImVec2(x - w, hitY + 1 * k), ImVec2(x, pl.c.y), none, ct, cb, none);
            dl->AddRectFilledMultiColor(ImVec2(x, hitY + 1 * k), ImVec2(x + w, pl.c.y), ct, none, none, cb);
        }
    }
    for (const Placed& pl : placed) {
        Piece pc = kit.pieces[size_t(pl.index)].piece;
        if (pc == Piece::Kick || pc == Piece::Floor1 || pc == Piece::Floor2) continue;
        kp.stand(pl.c.x, pl.c.y + pl.g.shell * u, floorY);
    }

    for (const Placed& pl : placed) {
        const KitPiece& piece = kit.pieces[size_t(pl.index)];
        const ImVec4 col = colour[size_t(pl.index)];
        const React& r = react[size_t(pl.index)];
        const float inward = pl.c.x < kitMid ? 1.0f : -1.0f;  // cymbals lean in towards the seat
        switch (piece.piece) {
        case Piece::Kick: {
            // Its batter head faces the seat, the shell running away
            // behind it; a beater for each pedal swings in to strike.
            const float R = pl.rx, Ry = pl.ry;
            const float back = 0.5f * u, farSize = 0.88f;  // how far up the picture its far end is, and how much smaller
            for (int i = 0; i <= 10; i++) {
                float f = float(i) / 10, s = farSize + (1 - farSize) * f;
                dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y - (1 - f) * back), ImVec2(R * s, Ry * s), U32(mixc(kp.shellLo, kp.shellHi, 0.1f + 0.8f * f * f)));
            }
            // Its far rim, and lugs along the top of the shell.
            dl->AddEllipse(ImVec2(pl.c.x, pl.c.y - back), ImVec2(R * farSize, Ry * farSize), U32(kp.chromeLo, 0.7f), 0, 0, std::max(1.5f, 1.6f * k));
            for (float a : {-2.25f, -1.85f, -1.3f, -0.9f}) {
                ImVec2 n(pl.c.x + std::cos(a) * R * 0.99f, pl.c.y + std::sin(a) * Ry * 0.99f - back * 0.25f);
                ImVec2 f(pl.c.x + std::cos(a) * R * (farSize + 0.035f), pl.c.y + std::sin(a) * Ry * (farSize + 0.035f) - back * 0.72f);
                dl->AddLine(n, f, U32(kp.chromeHi, 0.75f), std::max(1.5f, 2.2f * k));
            }
            int from = dl->VtxBuffer.Size;
            dl->AddEllipseFilled(pl.c, ImVec2(R, Ry), IM_COL32_WHITE);
            kp.shade(from, ImVec2(pl.c.x - R, pl.c.y - Ry), ImVec2(pl.c.x + R, pl.c.y + Ry), mixc(kp.shellHi, kWhiteC, 0.18f), kp.shellLo);
            const float hoop = std::max(2.5f * k, R * 0.075f);
            ImVec2 hr(R - hoop, Ry - hoop);
            from = dl->VtxBuffer.Size;
            dl->AddEllipseFilled(pl.c, hr, IM_COL32_WHITE);
            // A big pale disc would pull the eye from the notes: its head
            // is greyer than the others, with a ring near its edge.
            const ImVec4 kh = mixc(kp.headHi, kp.shellLo, light ? 0.2f : 0.42f), kl = mixc(kp.headLo, kp.shellLo, light ? 0.35f : 0.6f);
            kp.shade(from, ImVec2(pl.c.x - R * 0.6f, pl.c.y - Ry), ImVec2(pl.c.x + R * 0.6f, pl.c.y + Ry), kh, kl);
            dl->AddEllipse(pl.c, hr, U32(kBlackC, light ? 0.2f : 0.35f), 0, 0, 1);
            dl->AddEllipse(pl.c, ImVec2(hr.x * 0.86f, hr.y * 0.86f), U32(kBlackC, light ? 0.07f : 0.14f), 0, 0, std::max(1.5f, R * 0.035f));
            // Struck, the head takes a little of the note's colour, and
            // more where the beater landed: so big a piece lit whole
            // would flash through a fast run.
            float lit = r.Glow(0.13f);
            if (lit > 0.01f) dl->AddEllipseFilled(pl.c, hr, U32(col, 0.26f * lit));
            const int feet = kit.doubleKick ? 2 : 1;
            for (int f = 0; f < feet; f++) {
                // Which side each foot's beater is on: the leading foot's to the right, unless left-handed.
                float off = feet == 1 ? 0 : ((f == 0) != kit.leftHanded ? 1.0f : -1.0f) * R * 0.2f;
                float struck = foot[f].Glow(0.13f);
                if (struck > 0.01f) fx::Glow(dl, ImVec2(pl.c.x + off, pl.c.y + Ry * 0.05f), R * 0.62f, Ry * 0.62f, U32(mixc(col, kWhiteC, 0.25f), std::min(1.0f, 1.1f * struck)));
                float swing = std::clamp(1 - foot[f].age / 0.11f, 0.0f, 1.0f);  // in at the stroke, back out after
                float bx = pl.c.x + off, by = pl.c.y + Ry * (0.36f - 0.3f * swing), base = pl.c.y + Ry * 0.93f;
                dl->AddEllipseFilled(ImVec2(bx, pl.c.y + Ry * 0.05f), ImVec2(R * 0.15f, Ry * 0.15f), U32(kBlackC, 0.14f));  // where it lands
                dl->AddRectFilled(ImVec2(bx - R * 0.14f, base - Ry * 0.1f), ImVec2(bx + R * 0.14f, base + Ry * 0.04f), U32(mixc(kp.chromeLo, kBlackC, 0.35f)), 2 * k);
                dl->AddRectFilled(ImVec2(bx - R * 0.1f, base - Ry * 0.085f), ImVec2(bx + R * 0.1f, base - Ry * 0.02f), U32(kp.chromeLo), 1.5f * k);
                dl->AddLine(ImVec2(bx, base - Ry * 0.08f), ImVec2(bx, by), U32(kp.chromeHi), std::max(1.5f, 2 * k));
                dl->AddCircleFilled(ImVec2(bx, by), R * 0.085f, U32(mixc(kp.headLo, kBlackC, 0.25f)));
                dl->AddCircleFilled(ImVec2(bx - R * 0.015f, by - R * 0.015f), R * 0.06f, U32(kp.headHi));
            }
            break;
        }
        case Piece::Snare:
            // A metal shell, shallower than the toms.
            kp.drum(pl.c, pl.rx, pl.ry, pl.g.shell * u, kp.chromeLo, kp.chromeHi, col, r);
            break;
        case Piece::Floor1:
        case Piece::Floor2: {
            float sh = std::min(pl.g.shell * u, floorY - pl.c.y - pl.ry - 0.08f * u);
            for (float s : {-1.0f, 1.0f}) {
                float x = pl.c.x + s * pl.rx * 1.03f;
                dl->AddLine(ImVec2(x, pl.c.y + sh * 0.45f), ImVec2(x + s * 0.06f * u, floorY), U32(kp.chromeLo), std::max(1.5f, 2 * k));
            }
            kp.drum(pl.c, pl.rx, pl.ry, sh, kp.shellLo, kp.shellHi, col, r);
            break;
        }
        case Piece::Tom1:
        case Piece::Tom2:
        case Piece::Tom3:
        case Piece::Tom4: kp.drum(pl.c, pl.rx, pl.ry, pl.g.shell * u, kp.shellLo, kp.shellHi, col, r); break;
        case Piece::Perc2: {
            // A hand drum: a tall wooden shell.
            float sh = std::min(pl.g.shell * u, floorY - pl.c.y - pl.ry - 0.3f * u);
            kp.drum(pl.c, pl.rx, pl.ry, sh, dimmed(0x5A3A1E), dimmed(0xB07A45), col, r);
            break;
        }
        case Piece::Cowbell: {
            // A dark metal bell, its mouth to the seat.
            float w = pl.rx, h = pl.g.shell * u;
            ImVec2 q[4] = {ImVec2(pl.c.x - w * 0.62f, pl.c.y - h * 0.5f), ImVec2(pl.c.x + w * 0.62f, pl.c.y - h * 0.5f), ImVec2(pl.c.x + w, pl.c.y + h * 0.5f), ImVec2(pl.c.x - w, pl.c.y + h * 0.5f)};
            int from = dl->VtxBuffer.Size;
            dl->AddConvexPolyFilled(q, 4, IM_COL32_WHITE);
            kp.shade(from, ImVec2(pl.c.x - w, pl.c.y), ImVec2(pl.c.x + w, pl.c.y), mixc(kp.chromeHi, kBlackC, 0.35f), mixc(kp.chromeLo, kBlackC, 0.55f));
            dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y + h * 0.5f), ImVec2(w, w * 0.22f), U32(mixc(kp.chromeLo, kBlackC, 0.7f)));
            float lit = r.Glow(0.14f);
            if (lit > 0.01f) dl->AddConvexPolyFilled(q, 4, U32(col, std::min(0.8f, 0.75f * lit)));
            break;
        }
        case Piece::Perc1: {
            // A tambourine: a wooden hoop with jingles round it.
            float lit = r.Glow(0.2f);
            dl->AddEllipse(ImVec2(pl.c.x, pl.c.y + 2 * k), ImVec2(pl.rx, pl.ry), U32(dimmed(0x5A3A1E)), 0, 0, std::max(2.5f, 3.5f * k));
            dl->AddEllipse(pl.c, ImVec2(pl.rx, pl.ry), U32(dimmed(0xB07A45)), 0, 0, std::max(2.5f, 3.5f * k));
            for (int i = 0; i < 6; i++) {
                float a = (float(i) + 0.5f) / 6 * 2 * kPi;
                ImVec2 j(pl.c.x + std::cos(a) * pl.rx, pl.c.y + std::sin(a) * pl.ry + 1 * k);
                dl->AddEllipseFilled(j, ImVec2(0.1f * u, 0.05f * u), U32(kp.brassHi));
                dl->AddEllipse(j, ImVec2(0.1f * u, 0.05f * u), U32(kp.brassLo, 0.8f), 0, 0, 1);
            }
            if (lit > 0.01f) dl->AddEllipse(pl.c, ImVec2(pl.rx, pl.ry), U32(mixc(col, kWhiteC, 0.2f), std::min(1.0f, lit)), 0, 0, std::max(2.5f, 3.5f * k));
            break;
        }
        case Piece::HiHat: {
            // Two cymbals on a rod: apart while it's open, the pedal at
            // its foot lit when the foot shuts them.
            const bool open = HatOpenAt(c, d.now);
            const float lift = open ? 0.23f * u : 0.025f * u;
            float lit = r.Glow(open ? 0.3f : 0.12f), ped = pedal.Glow(0.14f);
            ImVec2 board[4] = {ImVec2(pl.c.x - 0.16f * u, floorY - 0.42f * u), ImVec2(pl.c.x + 0.16f * u, floorY - 0.42f * u), ImVec2(pl.c.x + 0.22f * u, floorY - 0.02f * u),
                               ImVec2(pl.c.x - 0.22f * u, floorY - 0.02f * u)};
            dl->AddConvexPolyFilled(board, 4, U32(mixc(kp.chromeLo, kBlackC, 0.3f)));
            dl->AddPolyline(board, 4, U32(kp.chromeHi, 0.6f), ImDrawFlags_Closed, 1);
            if (ped > 0.01f) {
                dl->AddConvexPolyFilled(board, 4, U32(col, std::min(0.9f, ped)));
                fx::VGradient(dl, ImVec2(pl.c.x - 1 * k, pl.c.y), ImVec2(pl.c.x + 1 * k, floorY - 0.42f * u), U32(col, 0), U32(col, 0.8f * ped));
            }
            dl->AddLine(ImVec2(pl.c.x, pl.c.y - lift - 0.5f * u), ImVec2(pl.c.x, pl.c.y), U32(kp.chromeHi, 0.9f), std::max(1.0f, 1.4f * k));
            // The bottom cymbal, upside down: only its edge shows.
            dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y + 2.5f * k), ImVec2(pl.rx * 0.99f, pl.ry * 0.99f), U32(kp.brassLo));
            dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y + 0.5f * k), ImVec2(pl.rx * 0.99f, pl.ry * 0.99f), U32(mixc(kp.brassMid, kp.brassLo, open ? 0.2f : 0.45f)));
            if (open) dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y - lift * 0.3f), ImVec2(pl.rx * 0.92f, pl.ry * 0.9f), U32(kBlackC, 0.38f));  // the top one's shadow on it
            kp.cymbal(ImVec2(pl.c.x, pl.c.y - lift), pl.rx, pl.ry, 0, col, std::max(lit, ped * 0.35f), false, false, 0.17f);
            break;
        }
        default: {
            // A crash, ride, china or splash: it rocks on its stand when
            // struck and settles, the harder the further.
            const bool ride = piece.piece == Piece::Ride, china = piece.piece == Piece::China;
            float lean = inward * (china ? 0.15f : ride ? 0.05f : piece.piece == Piece::Splash ? 0.07f : 0.1f);
            float rock = r.age < 3 ? r.strength * std::exp(-r.age * (ride ? 4.5f : 2.6f)) * std::sin(r.age * 2 * kPi * (ride ? 3.2f : 2.3f)) : 0;
            if (r.strike == Strike::Bell) rock *= 0.3f;
            float amount = ride ? 0.035f : 0.085f;
            kp.cymbal(pl.c, pl.rx, pl.ry * (1 + rock * amount * 2.2f), lean + rock * amount * inward, col, r.Glow(ride ? 0.22f : 0.4f), r.strike == Strike::Bell, china,
                      ride ? 0.24f : 0.18f);
            break;
        }
        }
    }

    // The line the notes land on: a segment for each lane in its piece's
    // colour, brighter for a moment when its note lands; the kick lights
    // the whole of it. Each piece's name is under its lane.
    {
        dl->AddRectFilled(ImVec2(x0 - 6 * k, hitY - 3 * k), ImVec2(x1 + 6 * k, hitY + strip), U32(light ? mixc(pal.card, kBlackC, 0.08f) : mixc(pal.paper, kWhiteC, oled ? 0.02f : 0.05f), 0.92f), 3 * k);
        const ImVec4 lineC = kickAt >= 0 ? colour[size_t(kickAt)] : pal.accent;
        float kl = kickAt >= 0 ? std::max(foot[0].Glow(0.12f), foot[1].Glow(0.12f)) : 0;
        if (kl > 0.01f) fx::GlowH(dl, hitY - 1 * k, x0, x1, 7 * k, U32(lineC, (light ? 0.25f : 0.32f) * kl));
        dl->AddRectFilled(ImVec2(x0, hitY - 3 * k), ImVec2(x1, hitY), U32(mixc(mixc(lineC, light ? kWhiteC : kBlackC, 0.45f), mixc(lineC, kWhiteC, 0.3f), std::min(1.0f, kl))));
        for (size_t i = 0; i < kit.pieces.size(); i++) {
            const KitPiece& piece = kit.pieces[i];
            const ImVec4 col = colour[i];
            float cx = centreOf(piece);
            float lit = piece.column >= 0 ? std::max(react[i].Glow(0.12f), piece.piece == Piece::HiHat ? pedal.Glow(0.12f) : 0.0f) : kl;
            if (piece.column >= 0) {
                if (lit > 0.01f && !light) fx::Glow(dl, ImVec2(cx, hitY - 2 * k), gemW * 0.7f, 14 * k * lit, U32(col, 0.4f * lit));
                dl->AddRectFilled(ImVec2(cx - gemW / 2, hitY - 3 * k), ImVec2(cx + gemW / 2, hitY), U32(mixc(mixc(col, light ? kWhiteC : kBlackC, 0.3f), mixc(col, kWhiteC, 0.45f), std::min(1.0f, lit))), 1.5f * k);
            }
            float fs = 12.5f * k;
            ImVec2 ts = nf->CalcTextSizeA(fs, 1e9f, 0, piece.label.c_str());
            if (piece.column >= 0 && ts.x > p - 4 * k) continue;
            ImVec4 tc = light ? mixc(col, kBlackC, 0.42f) : mixc(col, kWhiteC, 0.1f + 0.5f * std::min(1.0f, lit));
            dl->AddText(nf, fs, ImVec2(std::round(cx - ts.x / 2), std::round(hitY + (strip - ts.y) / 2)), U32(tc, piece.column >= 0 ? 0.95f : 0.8f), piece.label.c_str());
        }
    }
}

}  // namespace fw
