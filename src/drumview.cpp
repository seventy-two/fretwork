#include "drumview.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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
constexpr float kPi = 3.14159265f;

// A deeper, richer shade of a colour, for the foot of a note or the dark
// side of a shell: darker and a touch more saturated, so it doesn't go
// grey (as the highway's gems have it).
ImVec4 deepOf(ImVec4 c) {
    const float lum = 0.3f * c.x + 0.59f * c.y + 0.11f * c.z;
    ImVec4 rich(std::clamp(c.x * 1.25f - lum * 0.25f, 0.0f, 1.0f), std::clamp(c.y * 1.25f - lum * 0.25f, 0.0f, 1.0f), std::clamp(c.z * 1.25f - lum * 0.25f, 0.0f, 1.0f), 1);
    return mixc(mixc(c, rich, 0.6f), kBlackC, 0.3f);
}

// Where a piece sits in the picture of the kit, and how it's built. The
// kit is measured in units of its own (a snare is about a unit and a half
// across; PieceHalfWidth has each piece's size) and stands kKitHeight of
// them tall.
struct Geo {
    float row;     // its struck face's centre: 0 at the top of the picture, 1 at the floor
    float squash;  // how flat a round face looks from the seat
    float shell;   // a drum's depth below its head
    int layer;     // what's drawn over what: 0 the kick, 1 what hangs over it, 2 what stands nearest, 3 the high cymbals
};

Geo geoOf(Piece p) {
    switch (p) {
    case Piece::Kick: return {0.675f, 0.94f, 0, 0};
    case Piece::Snare: return {0.66f, 0.44f, 0.32f, 2};
    case Piece::HiHat: return {0.50f, 0.30f, 0, 2};
    case Piece::Tom1: return {0.36f, 0.44f, 0.50f, 1};
    case Piece::Tom2: return {0.37f, 0.44f, 0.54f, 1};
    case Piece::Tom3: return {0.38f, 0.44f, 0.58f, 1};
    case Piece::Tom4: return {0.39f, 0.44f, 0.62f, 1};
    case Piece::Floor1: return {0.64f, 0.44f, 0.95f, 2};
    case Piece::Floor2: return {0.67f, 0.44f, 0.95f, 2};
    case Piece::Crash1: return {0.15f, 0.30f, 0, 3};
    case Piece::Crash2: return {0.14f, 0.30f, 0, 3};
    case Piece::Ride: return {0.27f, 0.31f, 0, 3};
    case Piece::China: return {0.25f, 0.30f, 0, 3};
    case Piece::Splash: return {0.11f, 0.30f, 0, 3};
    case Piece::Cowbell: return {0.31f, 0.5f, 0.40f, 1};
    case Piece::Perc1: return {0.44f, 0.34f, 0, 2};
    case Piece::Perc2: return {0.56f, 0.44f, 1.0f, 2};
    default: return {0.5f, 0.44f, 0.3f, 2};
    }
}

// How a piece is answering a note: how long ago it was struck (seconds
// by the clock, so it's as quick however slowly the song is played), how
// hard, and how.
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
    bool light, oled;
    ImVec4 chromeHi, chromeLo, shellHi, shellLo, headHi, headLo, brassHi, brassMid, brassLo;

    void shade(int from, ImVec2 a, ImVec2 b, ImVec4 ca, ImVec4 cb) const {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, from, dl->VtxBuffer.Size, a, b, U32(ca), U32(cb));
    }

    // side fills the side of an upright cylinder seen from above its top,
    // from the level `top` down to the front of its bottom rim at
    // `bottom`: lit from the upper left so it reads as round, with a
    // narrow shine there, a fainter one coming round from the right, and
    // (by `fall`) darker towards its foot. With `band`, its top edge is
    // rounded as the bottom is: a hoop's side.
    void side(float cx, float top, float bottom, float rx, float ry, ImVec4 lo, ImVec4 hi, bool band = false, float fall = 0) const {
        constexpr int kN = 32;
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        dl->PrimReserve(kN * 6, (kN + 1) * 2);
        const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
        for (int i = 0; i <= kN; i++) {
            float t = -1 + 2.0f * float(i) / kN;
            float e = ry * std::sqrt(std::max(0.0f, 1 - t * t));
            float b = std::clamp(1 - (t + 0.3f) * (t + 0.3f) / 1.0f, 0.0f, 1.0f);
            float s = std::exp(-(t + 0.52f) * (t + 0.52f) / 0.016f) * 0.3f + std::exp(-(t - 0.72f) * (t - 0.72f) / 0.02f) * 0.09f;
            ImVec4 col = mixc(mixc(lo, hi, b * b * (3 - 2 * b)), kWhiteC, s);
            float x = cx + t * rx;
            dl->PrimWriteVtx(ImVec2(x, band ? top + e : top), uv, U32(col));
            dl->PrimWriteVtx(ImVec2(x, bottom + e), uv, U32(mixc(col, mixc(lo, kBlackC, 0.4f), fall)));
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
        // The strip's upright edges are hard: a line down each softens them.
        const ImU32 edge = U32(mixc(lo, kBlackC, 0.2f), 0.9f);
        dl->AddLine(ImVec2(cx - rx, top), ImVec2(cx - rx, bottom), edge, 1);
        dl->AddLine(ImVec2(cx + rx, top), ImVec2(cx + rx, bottom), edge, 1);
    }

    // arc is a part of an ellipse's edge, as a line, from one angle to
    // another (0 its right, a quarter turn its front).
    void arc(ImVec2 c, float rx, float ry, float from, float to, ImU32 col, float thick, float rot = 0) const {
        dl->PathEllipticalArcTo(c, ImVec2(rx, ry), rot, from, to, 24);
        dl->PathStroke(col, 0, thick);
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

    // tube is a chrome tube from one point to another, lit along its left.
    void tube(ImVec2 a, ImVec2 b, float thick, float alpha = 1) const {
        dl->AddLine(a, b, U32(chromeLo, alpha), thick);
        if (thick >= 2) dl->AddLine(ImVec2(a.x - thick * 0.22f, a.y), ImVec2(b.x - thick * 0.22f, b.y), U32(chromeHi, 0.55f * alpha), std::max(1.0f, thick * 0.3f));
    }

    // ground is the soft shadow something throws where it meets the floor.
    void ground(float x, float floor, float rx) const {
        if (oled) return;
        fx::Glow(dl, ImVec2(x, floor), rx, std::max(3.0f * k, rx * 0.2f), U32(kBlackC, light ? 0.2f : 0.5f));
    }

    // stand is a tube from a point down to the floor: two lengths, the
    // lower one stouter, with a collar where they join, on three legs
    // (the third comes towards the seat, so it's seen end on).
    void stand(float x, float from, float floor) const {
        if (floor <= from) return;
        const float a = light ? 0.85f : 0.75f;
        const float hub = floor - 0.36f * u, join = std::max(from, std::min(hub - 0.2f * u, from + (hub - from) * 0.45f));
        const float thin = std::max(1.5f, 0.026f * u), stout = std::max(2.0f, 0.04f * u);
        for (float s : {-1.0f, 1.0f}) {
            ImVec2 foot(x + s * 0.27f * u, floor);
            dl->AddLine(ImVec2(x, hub), foot, U32(chromeLo, a), std::max(1.3f, 0.024f * u));
            dl->AddLine(ImVec2(x, floor - 0.14f * u), ImVec2(x + s * 0.15f * u, floor - 0.16f * u), U32(chromeLo, a * 0.8f), std::max(1.0f, 0.016f * u));
            dl->AddLine(ImVec2(foot.x - s * 0.05f * u, floor - 0.065f * u), foot, U32(mixc(chromeLo, kBlackC, 0.55f), a), std::max(2.0f, 0.04f * u));
        }
        dl->AddLine(ImVec2(x, hub), ImVec2(x, floor - 0.02f * u), U32(mixc(chromeLo, kBlackC, 0.3f), a), std::max(1.3f, 0.024f * u));
        tube(ImVec2(x, from), ImVec2(x, join), thin, a);
        tube(ImVec2(x, join), ImVec2(x, hub + 0.04f * u), stout, a);
        if (join > from + 0.1f * u) {
            const float cw = stout * 0.5f + std::max(1.0f, 0.02f * u), ch = std::max(3.0f, 0.055f * u);
            int v = dl->VtxBuffer.Size;
            dl->AddRectFilled(ImVec2(x - cw, join - ch / 2), ImVec2(x + cw, join + ch / 2), IM_COL32_WHITE, 1 * k);
            shade(v, ImVec2(x - cw, join), ImVec2(x + cw, join), chromeHi, chromeLo);
        }
    }

    // lug is a small chrome fitting on a shell, w across and h tall, seen
    // more or less side on (`turn`, 1 for face on).
    void lug(float x, float y, float w, float h, float turn) const {
        int v = dl->VtxBuffer.Size;
        dl->AddRectFilled(ImVec2(x - w / 2, y - h / 2), ImVec2(x + w / 2, y + h / 2), IM_COL32_WHITE, std::min(w * 0.4f, 1.5f * k));
        shade(v, ImVec2(x, y - h / 2), ImVec2(x, y + h / 2), mixc(chromeHi, chromeLo, 0.45f - 0.25f * turn), mixc(chromeLo, kBlackC, 0.35f));
        dl->AddRect(ImVec2(x - w / 2, y - h / 2), ImVec2(x + w / 2, y + h / 2), U32(kBlackC, 0.3f), std::min(w * 0.4f, 1.5f * k), 0, 1);
        if (w >= 3) dl->AddLine(ImVec2(x - w * 0.16f, y - h * 0.3f), ImVec2(x - w * 0.16f, y + h * 0.3f), U32(kWhiteC, 0.55f * turn), 1);
    }

    // drum is a tom, snare or floor tom: its shell, lacquered or metal,
    // lugs round it with rods up to the hoops, the hoops, the head. Struck,
    // the head sinks a little and takes the note's colour (the hoop
    // instead, for a side stick), fading.
    void drum(ImVec2 c, float rx, float ry, float shell, ImVec4 lo, ImVec4 hi, ImVec4 col, const React& r, bool metal = false) const {
        const float lit = r.Glow(0.14f), dip = std::min(ry * 0.3f, 2.2f * k * r.Glow(0.07f));
        const float hoopH = std::clamp(0.075f * u, 2.5f * k, std::max(2.5f * k, shell * 0.24f));  // a hoop's height
        side(c.x, c.y, c.y + shell, rx, ry, lo, hi, false, metal ? 0.15f : 0.45f);
        if (metal) {
            // A turned bead round a metal shell's middle.
            arc(ImVec2(c.x, c.y + shell * 0.55f), rx, ry, 0.12f, kPi - 0.12f, U32(kWhiteC, light ? 0.5f : 0.32f), std::max(1.0f, 1.2f * k));
            arc(ImVec2(c.x, c.y + shell * 0.55f + 1.5f * k), rx, ry, 0.1f, kPi - 0.1f, U32(kBlackC, 0.22f), std::max(1.0f, 1.2f * k));
        }
        // Lugs every eighth of the way round: four of them face the seat.
        if (shell > 0.25f * u)
            for (float a : {-1.02f, -0.24f, 0.55f, 1.33f}) {
                const float t = std::sin(a), turn = std::cos(a);
                const float x = c.x + t * rx, e = ry * std::sqrt(1 - t * t);
                const float lw = std::max(2.0f, 0.1f * u * turn), lh = std::min(shell * 0.36f, 0.22f * u), mid = c.y + e + shell * 0.5f + hoopH * 0.15f;
                if (shell > 0.42f * u) dl->AddLine(ImVec2(x, c.y + e + hoopH), ImVec2(x, c.y + e + shell - hoopH), U32(mixc(chromeLo, chromeHi, 0.4f), 0.5f + 0.4f * turn), std::max(1.0f, 1.1f * k));
                lug(x, mid, lw, lh, turn);
            }
        // The bottom hoop, a little proud of the shell, and the top one's side.
        const ImVec4 dark = mixc(chromeLo, kBlackC, 0.3f);
        side(c.x, c.y + shell - hoopH, c.y + shell, rx + 1 * k, ry + 0.5f * k, dark, chromeHi, true);
        arc(ImVec2(c.x, c.y + shell), rx + 1 * k, ry + 0.5f * k, 0, kPi, U32(mixc(chromeLo, kBlackC, 0.45f), 0.9f), 1);
        side(c.x, c.y, c.y + hoopH, rx + 1 * k, ry + 0.5f * k, dark, chromeHi, true);
        arc(ImVec2(c.x, c.y + hoopH), rx + 1 * k, ry + 0.5f * k, 0, kPi, U32(kBlackC, light ? 0.25f : 0.4f), 1);
        // The top hoop's rim, then the head set down inside it.
        const float hoop = std::max(2.0f * k, rx * 0.07f);
        int from = dl->VtxBuffer.Size;
        dl->AddEllipseFilled(c, ImVec2(rx + 1 * k, ry + 0.5f * k), IM_COL32_WHITE);
        shade(from, ImVec2(c.x - rx, c.y - ry), ImVec2(c.x + rx, c.y + ry), mixc(chromeHi, kWhiteC, 0.2f), mixc(chromeHi, chromeLo, 0.8f));
        arc(c, rx + 0.5f * k, ry, kPi * 1.05f, kPi * 1.55f, U32(kWhiteC, light ? 0.7f : 0.45f), std::max(1.0f, 1.1f * k));
        ImVec2 hc(c.x, c.y + hoop * 0.25f + dip * 0.5f), hr(rx - hoop, std::max(1.0f, ry - hoop * 0.7f - dip * 0.5f));
        dl->AddEllipseFilled(ImVec2(hc.x, hc.y - hoop * 0.25f), ImVec2(hr.x + 1, hr.y + 1), U32(mixc(chromeLo, kBlackC, 0.45f)));  // the hoop's inside, in shadow
        from = dl->VtxBuffer.Size;
        dl->AddEllipseFilled(hc, hr, IM_COL32_WHITE);
        shade(from, ImVec2(c.x - rx * 0.7f, c.y - ry), ImVec2(c.x + rx * 0.7f, c.y + ry), headHi, headLo);
        // The hoop's shadow along the head's far edge.
        arc(ImVec2(hc.x, hc.y + 1.2f * k), hr.x - 0.5f * k, hr.y - 0.5f * k, kPi * 1.08f, kPi * 1.92f, U32(kBlackC, light ? 0.1f : 0.16f), std::max(1.5f, 2.0f * k));
        if (lit > 0.01f) {
            if (r.strike == Strike::Rim) {
                dl->AddEllipse(c, ImVec2(rx - hoop * 0.5f, ry - hoop * 0.3f), U32(mixc(col, kWhiteC, 0.25f), std::min(1.0f, lit * 1.2f)), 0, 0, hoop * 1.1f);
                dl->AddEllipseFilled(hc, hr, U32(col, 0.22f * lit));
            } else {
                dl->AddEllipseFilled(hc, hr, U32(col, std::min(0.8f, 0.75f * lit)));
                dl->AddEllipseFilled(hc, ImVec2(hr.x * 0.55f, hr.y * 0.55f), U32(mixc(col, kWhiteC, 0.5f), 0.3f * lit));
            }
        }
    }

    // cymbal is one cymbal from above: its edge's thickness, the bronze
    // lit across, the grooves its lathe left, light caught along one
    // line through its middle (which turns by `shine` as it rocks), the
    // bell with its felt and nut. Struck, it takes the note's colour
    // (only its bell, for a bell note), fading. A china's edge turns up.
    void cymbal(ImVec2 c, float rx, float ry, float rot, ImVec4 col, float lit, bool bellOnly, bool china, float bellSize, float shine = 0) const {
        dl->AddEllipseFilled(ImVec2(c.x, c.y + std::max(1.5f, 1.8f * k)), ImVec2(rx, ry), U32(brassLo), rot);
        int from = dl->VtxBuffer.Size;
        dl->AddEllipseFilled(c, ImVec2(rx, ry), IM_COL32_WHITE, rot);
        shade(from, ImVec2(c.x - rx * 0.85f, c.y - ry), ImVec2(c.x + rx * 0.85f, c.y + ry), brassHi, brassMid);
        // Broad bands, darker towards its edge and bell, then the grooves.
        dl->AddEllipse(c, ImVec2(rx * 0.9f, ry * 0.9f), U32(brassLo, 0.2f), rot, 0, std::max(1.5f, rx * 0.12f));
        dl->AddEllipse(c, ImVec2(rx * 0.62f, ry * 0.62f), U32(kWhiteC, light ? 0.12f : 0.08f), rot, 0, std::max(1.5f, rx * 0.14f));
        const int rings = rx > 46 ? 9 : rx > 26 ? 6 : 4;
        for (int i = 0; i < rings; i++) {
            float f = 0.32f + 0.64f * float(i) / float(rings);
            dl->AddEllipse(c, ImVec2(rx * f, ry * f), U32(brassLo, i % 3 == 1 ? 0.34f : 0.17f), rot, 0, 1);
        }
        if (china) dl->AddEllipse(c, ImVec2(rx * 0.86f, ry * 0.86f), U32(brassLo, 0.75f), rot, 0, std::max(1.5f, rx * 0.05f));
        // The light on it: soft at its sides, brightest along its middle.
        const float wa = light ? 0.13f : 0.085f;
        for (float w : {0.52f, 0.34f, 0.16f}) {
            wedge(c, rx, ry, rot, -2.45f + shine, w, U32(kWhiteC, wa));
            wedge(c, rx, ry, rot, -2.45f + kPi + shine, w * 0.8f, U32(kWhiteC, wa * 0.55f));
        }
        dl->AddEllipse(c, ImVec2(rx, ry), U32(mixc(brassHi, kWhiteC, 0.3f), 0.5f), rot, 0, 1);
        arc(c, rx, ry, kPi * 1.1f, kPi * 1.6f, U32(kWhiteC, light ? 0.6f : 0.4f), std::max(1.0f, 1.1f * k), rot);
        // The bell, standing up from the middle.
        const float bw = rx * bellSize, bh = bw * 0.62f;
        ImVec2 bc(c.x, c.y - bh * 0.35f);
        dl->AddEllipseFilled(ImVec2(bc.x, bc.y + bh * 0.3f), ImVec2(bw * 1.1f, bh * 1.04f), U32(brassLo, 0.75f));
        from = dl->VtxBuffer.Size;
        dl->AddEllipseFilled(bc, ImVec2(bw, bh), IM_COL32_WHITE);
        shade(from, ImVec2(bc.x - bw, bc.y - bh), ImVec2(bc.x + bw, bc.y + bh), mixc(brassHi, kWhiteC, 0.3f), brassMid);
        dl->AddEllipseFilled(ImVec2(bc.x - bw * 0.3f, bc.y - bh * 0.32f), ImVec2(bw * 0.3f, bh * 0.22f), U32(kWhiteC, 0.5f));
        if (lit > 0.01f) {
            if (bellOnly) {
                dl->AddEllipseFilled(bc, ImVec2(bw, bh), U32(mixc(col, kWhiteC, 0.3f), std::min(0.95f, lit)));
                dl->AddEllipse(c, ImVec2(rx * 0.42f, ry * 0.42f), U32(col, 0.5f * lit), rot, 0, std::max(1.5f, 1.5f * k));
            } else {
                dl->AddEllipseFilled(c, ImVec2(rx, ry), U32(col, std::min(0.6f, 0.52f * lit)), rot);
                dl->AddEllipse(c, ImVec2(rx, ry), U32(mixc(col, kWhiteC, 0.45f), std::min(1.0f, lit)), rot, 0, std::max(1.5f, 1.6f * k));
            }
        }
        // Its felt, and the nut that holds it on.
        const float nut = std::max(1.2f, bw * 0.15f);
        dl->AddEllipseFilled(ImVec2(bc.x, bc.y - bh * 0.3f), ImVec2(nut * 1.4f, nut * 0.8f), U32(mixc(brassLo, kBlackC, 0.45f)));
        dl->AddCircleFilled(ImVec2(bc.x, bc.y - bh * 0.3f - nut * 0.4f), nut * 0.55f, U32(mixc(chromeLo, chromeHi, 0.4f)));
    }

    // pedal is a footboard on the floor, seen from above its heel: lit in
    // a colour for a moment (`lit`) when it's trodden.
    void pedal(float x, float top, float floor, float w, ImVec4 col, float lit) const {
        ImVec2 q[4] = {ImVec2(x - w * 0.62f, top), ImVec2(x + w * 0.62f, top), ImVec2(x + w, floor), ImVec2(x - w, floor)};
        int v = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(q, 4, IM_COL32_WHITE);
        shade(v, ImVec2(x, top), ImVec2(x, floor), mixc(chromeLo, kBlackC, 0.5f), mixc(chromeLo, chromeHi, 0.25f));
        if (lit > 0.01f) dl->AddConvexPolyFilled(q, 4, U32(col, std::min(0.85f, lit)));
        // Its heel plate, the grip across its board, and the light along its edge.
        auto across = [&](float f, ImU32 col, float thick) {
            const float y = top + (floor - top) * f, hw = w * (0.62f + 0.38f * f) - 1.5f * k;
            if (hw > 1) dl->AddLine(ImVec2(x - hw, y), ImVec2(x + hw, y), col, thick);
        };
        across(0.78f, U32(kBlackC, 0.45f), std::max(1.0f, 1.2f * k));
        if (floor - top > 14 * k)
            for (float f : {0.2f, 0.36f, 0.52f}) across(f, U32(kWhiteC, light ? 0.22f : 0.12f), 1);
        dl->AddPolyline(q, 4, U32(chromeHi, light ? 0.8f : 0.6f), ImDrawFlags_Closed, 1);
    }
};

// padBody is a drum's note: a rounded pad, lit from above as the
// highway's gems are (pale at its top, its colour through the middle,
// deep at its foot, gloss over its upper half, a bright lip).
void padBody(ImDrawList* dl, ImVec2 a, ImVec2 b, float round, ImVec4 col, float alpha, bool accent, bool light, float k) {
    const float h = b.y - a.y;
    const ImVec4 deep = deepOf(col);
    int from = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, U32(kWhiteC, alpha), round);
    fx::Shade(dl, from, a.y, b.y, U32(mixc(col, kWhiteC, accent ? 0.4f : 0.24f), alpha), U32(mixc(col, deep, 0.8f), alpha));
    if (h >= 6 * k && b.x - a.x > round * 2.4f) {
        const float in = round * 0.7f;
        fx::VGradient(dl, ImVec2(a.x + in, a.y + 1 * k), ImVec2(b.x - in, a.y + h * 0.52f), U32(kWhiteC, 0.3f * alpha), U32(kWhiteC, 0.03f * alpha));
        dl->AddLine(ImVec2(a.x + round, a.y + 0.75f * k), ImVec2(b.x - round, a.y + 0.75f * k), U32(mixc(col, kWhiteC, 0.7f), alpha), std::max(1.0f, k));
        dl->AddLine(ImVec2(a.x + round, b.y - 0.75f * k), ImVec2(b.x - round, b.y - 0.75f * k), U32(mixc(deep, kBlackC, 0.3f), 0.85f * alpha), std::max(1.0f, k));
    }
    dl->AddRect(a, b, U32(accent ? mixc(col, kWhiteC, 0.8f) : light ? mixc(col, kBlackC, 0.25f) : mixc(col, kWhiteC, 0.3f), (accent ? 0.95f : 0.6f) * alpha), round, 0, std::max(1.0f, (accent ? 1.7f : 1.0f) * k));
}

// discBody is a cymbal's note: a disc seen from above the kit, so an
// oval, shaded as the pads are, with a sheen across its far half and
// (where there's room, `bell`) the bump of its bell.
void discBody(ImDrawList* dl, ImVec2 c, float w, float h, ImVec4 col, float alpha, bool accent, bool light, bool bell, float k) {
    const ImVec2 r(w / 2, h / 2);
    const ImVec4 deep = deepOf(col);
    int from = dl->VtxBuffer.Size;
    dl->AddEllipseFilled(c, r, U32(kWhiteC, alpha));
    fx::Shade(dl, from, c.y - r.y, c.y + r.y, U32(mixc(col, kWhiteC, accent ? 0.4f : 0.24f), alpha), U32(mixc(col, deep, 0.8f), alpha));
    if (h >= 6 * k) {
        dl->AddEllipseFilled(ImVec2(c.x, c.y - r.y * 0.4f), ImVec2(r.x * 0.76f, r.y * 0.44f), U32(kWhiteC, 0.24f * alpha));
        if (bell && w > 30 * k) {
            dl->AddEllipseFilled(ImVec2(c.x, c.y + r.y * 0.12f), ImVec2(r.x * 0.15f, r.y * 0.42f), U32(mixc(deep, kBlackC, 0.2f), 0.55f * alpha));
            dl->AddEllipseFilled(ImVec2(c.x, c.y - r.y * 0.04f), ImVec2(r.x * 0.13f, r.y * 0.36f), U32(mixc(col, kWhiteC, 0.6f), alpha));
        }
    }
    dl->AddEllipse(c, r, U32(accent ? mixc(col, kWhiteC, 0.8f) : light ? mixc(col, kBlackC, 0.25f) : mixc(col, kWhiteC, 0.35f), (accent ? 0.95f : 0.7f) * alpha), 0, 0, std::max(1.0f, (accent ? 1.7f : 1.0f) * k));
}

// gem draws one falling note, centred on c: a pad for a drum, a disc for
// a cymbal. An open hi-hat is a ring and a side stick a hollow pad (not
// the usual stroke); a ride's bell is a small disc with a bright middle;
// a hi-hat closed with the foot is a short bar, as the kick's are bars.
// `named` says its name will be written on it, so its middle is left clear.
void gem(ImDrawList* dl, ImVec2 c, float w, float h, ImVec4 col, float alpha, bool disc, Strike strike, bool accent, bool named, bool light, float k) {
    ImVec2 a(c.x - w / 2, c.y - h / 2), b(c.x + w / 2, c.y + h / 2);
    const float round = std::min(5.0f * k, h * 0.4f);
    if (strike == Strike::Pedal) {
        float bh = std::max(3.0f, h * 0.42f);
        padBody(dl, ImVec2(c.x - w * 0.28f, c.y - bh / 2), ImVec2(c.x + w * 0.28f, c.y + bh / 2), bh / 2, col, alpha, false, light, k);
        return;
    }
    if (strike == Strike::Open || strike == Strike::Rim) {
        // Hollow: its colour round a middle that's nearly clear, lit along the top.
        const float t = std::max(2.2f * k, h * 0.22f);
        const ImU32 line = U32(mixc(col, kWhiteC, light ? 0 : 0.15f), alpha), lip = U32(mixc(col, kWhiteC, 0.65f), 0.8f * alpha);
        if (disc) {
            dl->AddEllipseFilled(c, ImVec2(w / 2, h / 2), U32(col, 0.18f * alpha));
            dl->AddEllipse(c, ImVec2(w / 2 - t / 2, h / 2 - t / 2), line, 0, 0, t);
            dl->PathEllipticalArcTo(c, ImVec2(w / 2 - 0.5f * k, h / 2 - 0.5f * k), 0, kPi * 1.15f, kPi * 1.85f, 24);
            dl->PathStroke(lip, 0, std::max(1.0f, k));
        } else {
            dl->AddRectFilled(a, b, U32(col, 0.18f * alpha), round);
            dl->AddRect(ImVec2(a.x + t / 2, a.y + t / 2), ImVec2(b.x - t / 2, b.y - t / 2), line, std::max(1.0f, round - t / 2), 0, t);
            dl->AddLine(ImVec2(a.x + round, a.y + 0.75f * k), ImVec2(b.x - round, a.y + 0.75f * k), lip, std::max(1.0f, k));
        }
        return;
    }
    if (strike == Strike::Bell) {
        w *= 0.56f;
        discBody(dl, c, w, h, col, alpha, accent, light, false, k);
        if (!named) dl->AddEllipseFilled(c, ImVec2(w * 0.2f, h * 0.24f), U32(kWhiteC, 0.9f * alpha));
        return;
    }
    if (disc) discBody(dl, c, w, h, col, alpha, accent, light, !named, k);
    else padBody(dl, a, b, round, col, alpha, accent, light, k);
}

// target is the outline of a note's shape on the line, where its lane's
// notes land: it wakes as one comes in (`wake`) and fills with light for
// a moment when one lands (`flash`).
void target(ImDrawList* dl, ImVec2 c, float w, float h, ImVec4 col, ImVec4 ground, bool disc, float wake, float flash, bool light, float k) {
    const ImVec2 a(c.x - w / 2, c.y - h / 2), b(c.x + w / 2, c.y + h / 2);
    const float round = std::min(5.0f * k, h * 0.4f), line = (1.3f + 0.7f * std::max(wake, flash)) * k;
    const ImU32 pad = U32(ground, light ? 0.6f : 0.5f), fill = U32(col, std::max(0.12f * wake, 0.34f * flash)), edge = U32(mixc(col, kWhiteC, light ? 0 : 0.45f * flash), 0.5f + 0.5f * std::max(wake, flash));
    if (flash > 0.02f) {
        if (disc) fx::Glow(dl, c, w * 0.5f + (10 + 12 * (1 - flash)) * k, h * 0.5f + (9 + 10 * (1 - flash)) * k, U32(col, (light ? 0.3f : 0.5f) * flash));
        else fx::Halo(dl, a, b, (8 + 12 * (1 - flash)) * k, U32(col, (light ? 0.32f : 0.5f) * flash));
    }
    if (disc) {
        dl->AddEllipseFilled(c, ImVec2(w / 2, h / 2), pad);
        dl->AddEllipseFilled(c, ImVec2(w / 2, h / 2), fill);
        dl->AddEllipse(c, ImVec2(w / 2, h / 2), edge, 0, 0, line);
    } else {
        dl->AddRectFilled(a, b, pad, round);
        dl->AddRectFilled(a, b, fill, round);
        dl->AddRect(a, b, edge, round, 0, line);
    }
}

}  // namespace

ImVec4 PieceColour(Piece p, Theme theme) {
    if (int chosen = Chosen().drums[size_t(p)]; chosen >= 0) return ColourOf(chosen);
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

    // Where everything goes: LayOutDrums has the reasons.
    const DrumLayout lay = LayOutDrums(kit, size.x, size.y, k, d.spread);
    const int lanes = kit.columns;
    const float p = lay.lane, u = lay.unit, cap = lay.cap;
    const float x0 = pos.x + lay.x0, x1 = pos.x + lay.x1, gx0 = x0 - cap, gx1 = x1 + cap;  // the lanes, and the ground with its two columns
    const float topY = pos.y + lay.top, hitY = pos.y + lay.hitY, stripTop = pos.y + lay.stripTop, stripBottom = pos.y + lay.stripBottom;
    const float kitTop = pos.y + lay.kitTop, floorY = pos.y + lay.floorY, kitH = floorY - kitTop;
    const float pps = (hitY - topY) / float(std::max(0.1, d.ahead));
    auto yOf = [&](double t) { return hitY - float(t) * pps; };
    auto centreOf = [&](const KitPiece& kp) { return pos.x + lay.XOf(kp); };

    std::vector<ImVec4> colour;
    for (const auto& kp : kit.pieces) colour.push_back(PieceColour(kp.piece, d.theme));
    const int kickAt = kit.Find(Piece::Kick);
    const ImVec4 kickC = kickAt >= 0 ? colour[size_t(kickAt)] : pal.accent;

    // Times to draw: a loop comes round again, as on the highway.
    std::vector<double> offsets{0};
    const bool loop = d.looping && d.selection && d.selB > d.selA + 0.05;
    if (loop) {
        double len = d.selB - d.selA;
        for (int i = 1; i < 16 && i * len < d.ahead + len; i++) offsets.push_back(i * len);
    }
    auto inLoop = [&](double sec) { return !loop || (sec >= d.selA - 1e-6 && sec < d.selB - 1e-6); };

    // What each piece is doing now: the last note that landed on it, and
    // how long ago by the clock. The kick's feet and the hi-hat's pedal
    // answer for themselves.
    std::vector<React> react(kit.pieces.size());
    React foot[2], pedal;
    {
        const double speed = std::max(0.05, d.speed);
        auto it = std::lower_bound(c.hits.begin(), c.hits.end(), d.now - 3.2 * speed, [](const DrumHit& h, double t) { return h.sec < t; });
        for (; it != c.hits.end() && it->sec <= d.now; ++it) {
            if (it->piece < 0 || !inLoop(it->sec)) continue;
            React r;
            r.age = float((d.now - it->sec) / speed);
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
    // Which side a foot's kick notes are on: both for one pedal, or when
    // a double kick isn't split; split, each foot has its own half, the
    // leading foot's the right, unless left-handed.
    auto pedalSide = [&](int f) { return !kit.doubleKick ? 0 : ((f == 0) != kit.leftHanded) ? 1 : -1; };
    auto footSide = [&](int f) { return d.splitKick ? pedalSide(f) : 0; };

    // The notes in sight.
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
    // is shown that fast notes would run together. It lands with its
    // middle on the line, in its target, and is gone by the time it
    // would have left it.
    // In a small kit's wide lanes it's no wider than still looks a note.
    const float gemH = std::clamp(std::min(p * 0.2f, pps * 0.07f), 8 * k, 18 * k), gemW = std::min(p * 0.76f, gemH * 11);
    const double past = double(gemH) / std::max(1.0f, pps);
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
    // How near the next note for each piece is: 1 as it lands, 0 when
    // it's a third of the way up or more. Its target wakes as it comes.
    std::vector<float> due(kit.pieces.size(), 0);
    float dueFoot[2] = {0, 0};
    for (const Seen& s : seen) {
        if (s.t <= 0 || s.t >= 0.3 * far || s.h->grace) continue;
        float v = 1 - float(s.t / (0.3 * far));
        v *= v;
        due[size_t(s.h->piece)] = std::max(due[size_t(s.h->piece)], v);
        if (s.h->piece == kickAt) dueFoot[s.h->foot & 1] = std::max(dueFoot[s.h->foot & 1], v);
    }

    // The ground: a lane for each piece's notes to fall down, every other
    // one a shade darker, each tinted its own colour towards the line and
    // with a thread of it down its middle; a column each side for the
    // ends of the kick's notes; a rail down each edge.
    const ImVec4 ground = light ? mixc(pal.card, kBlackC, 0.035f) : mixc(pal.paper, kWhiteC, oled ? 0.04f : 0.035f);
    {
        const float fadeTo = topY + (hitY - topY) * 0.5f;  // the ground comes in over the top half
        if (!oled) fx::Glow(dl, ImVec2((gx0 + gx1) / 2, topY + (hitY - topY) * 0.3f), (gx1 - gx0) * 0.55f, (hitY - topY) * 0.75f, U32(pal.accent, light ? 0.05f : 0.09f));
        fx::VGradient(dl, ImVec2(gx0, topY), ImVec2(gx1, fadeTo), U32(ground, 0), U32(ground));
        dl->AddRectFilled(ImVec2(gx0, fadeTo), ImVec2(gx1, stripTop), U32(ground));
        if (cap > 0)
            for (float x : {gx0, x1}) {
                fx::VGradient(dl, ImVec2(x, topY), ImVec2(x + cap, stripTop), U32(kBlackC, 0), U32(kBlackC, light ? 0.05f : 0.16f));
                fx::VGradient(dl, ImVec2(x, hitY - (hitY - topY) * 0.4f), ImVec2(x + cap, stripTop), U32(kickC, 0), U32(kickC, light ? 0.08f : 0.07f));
            }
        for (size_t i = 0; i < kit.pieces.size(); i++) {
            const KitPiece& kp = kit.pieces[i];
            if (kp.column < 0) continue;
            float lx = x0 + float(kp.column) * p;
            if (kp.column % 2) fx::VGradient(dl, ImVec2(lx, topY), ImVec2(lx + p, stripTop), U32(kBlackC, 0), U32(kBlackC, light ? 0.03f : 0.1f));
            fx::VGradient(dl, ImVec2(lx, hitY - (hitY - topY) * 0.5f), ImVec2(lx + p, stripTop), U32(colour[i], 0), U32(colour[i], light ? 0.09f : 0.075f));
            float cx = std::round(lx + p / 2);
            fx::VGradient(dl, ImVec2(cx - 0.5f * k, topY), ImVec2(cx + 0.5f * k, hitY), U32(colour[i], 0), U32(colour[i], light ? 0.4f : 0.3f));
        }
        for (int i = 0; i <= lanes; i++) {
            if (cap <= 0 && (i == 0 || i == lanes)) continue;
            float x = std::round(x0 + float(i) * p);
            fx::VGradient(dl, ImVec2(x - 0.5f, topY), ImVec2(x + 0.5f, stripTop), U32(pal.staff, 0), U32(pal.staff, light ? 0.4f : 0.3f));
        }
        for (float x : {std::round(gx0), std::round(gx1)}) {
            if (d.theme == Theme::Dark) {
                // A little of the accent's light on it, coming in with the ground.
                const ImU32 none = U32(pal.accent, 0), on = U32(pal.accent, 0.12f);
                dl->AddRectFilledMultiColor(ImVec2(x - 4 * k, topY), ImVec2(x, stripTop), none, none, on, none);
                dl->AddRectFilledMultiColor(ImVec2(x, topY), ImVec2(x + 4 * k, stripTop), none, none, none, on);
            }
            fx::VGradient(dl, ImVec2(x - 0.75f * k, topY), ImVec2(x + 0.75f * k, stripTop), U32(pal.staff, 0), U32(pal.staff, 0.9f));
        }
    }

    // The selection, shaded where it's coming down.
    if (d.selection)
        for (double o : offsets) {
            double a = std::max(0.0, d.selA + o - d.now), b = std::min(d.ahead, d.selB + o - d.now);
            if (b > a) dl->AddRectFilled(ImVec2(gx0, yOf(b)), ImVec2(gx1, yOf(a)), U32(pal.select, 0.45f));
        }

    // Bars and beats across the lanes (not the kick's columns, so a bar
    // line is never taken for a kick), the bar's number at the left. A
    // section's name goes over the number where the panel has room
    // beside the lanes; where it hasn't, it's written on the lanes after
    // the notes, so a kick's bar can't cover it.
    struct Section {
        ImVec2 at;
        const std::string* name;
        float fade;
    };
    std::vector<Section> sections;
    const float sectionSize = 14 * k;
    auto sectionLabel = [&](ImVec2 at, const std::string& name, float fade, bool plate) {
        // On a soft wash of the accent, fading out to the right, as on the highway.
        ImVec2 st = lf->CalcTextSizeA(sectionSize, 1e9f, 0, name.c_str());
        ImVec2 a(at.x - sectionSize * 0.45f, at.y - sectionSize * 0.1f), b(at.x + st.x + sectionSize * 1.6f, at.y + st.y + sectionSize * 0.1f);
        if (plate) fx::HGradient(dl, a, b, U32(ground, 0.85f * fade), U32(ground, 0));
        fx::HGradient(dl, a, b, U32(pal.accent, 0.2f * fade), U32(pal.accent, 0));
        dl->AddText(lf, sectionSize, at, U32(pal.accent, fade), name.c_str());
    };
    for (double o : offsets)
        for (const auto& l : c.lines) {
            double t = l.sec + o - d.now;
            if (t < 0 || t > d.ahead || !inLoop(l.sec)) continue;
            float y = std::round(yOf(t)) + 0.5f;
            float fade = 1 - float(t / d.ahead) * 0.7f;
            if (l.barStart) {
                dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), U32(pal.staff, (light ? 0.95f : 0.85f) * fade), std::max(1.0f, std::round(1.2f * k)));
                char buf[16];
                std::snprintf(buf, sizeof buf, "%d", l.bar + 1);
                float fs = 12 * k;
                ImVec2 ts = lf->CalcTextSizeA(fs, 1e9f, 0, buf);
                dl->AddText(lf, fs, ImVec2(std::round(gx0 - ts.x - 7 * k), std::round(y - ts.y / 2)), U32(pal.muted, 0.85f * fade), buf);
                if (!l.section.empty()) {
                    ImVec2 st = lf->CalcTextSizeA(sectionSize, 1e9f, 0, l.section.c_str());
                    const float outside = gx0 - 7 * k - st.x;
                    if (outside >= pos.x + 12 * k) sectionLabel(ImVec2(std::round(outside), std::round(y - ts.y / 2 - st.y - 3 * k)), l.section, fade, false);
                    else sections.push_back({ImVec2(x0 + 9 * k, y - sectionSize - 5 * k), &l.section, fade});
                }
            } else {
                dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), U32(pal.staff, (light ? 0.4f : 0.32f) * fade), 1);
            }
        }

    // The line the notes land on, lit a little, and on it a target for
    // each lane in the shape of its notes; one at each end for the kick.
    const float capW = std::max(8.0f, cap - 7 * k);  // the block at the end of a kick's note
    const float capL = gx0 + cap / 2, capR = gx1 - cap / 2;
    auto flashOf = [](const React& r) { return r.age > 0.4f ? 0.0f : r.strength * std::exp(-r.age / 0.1f); };
    {
        const float kl = kickAt >= 0 ? std::max(flashOf(foot[0]), flashOf(foot[1])) : 0;
        // A kick lights the whole line, a little: it lands right across it.
        if (!light) fx::GlowH(dl, hitY, gx0, gx1, 12 * k, U32(mixc(pal.accent, kickC, kl), 0.2f + 0.1f * kl));
        dl->AddLine(ImVec2(gx0, hitY), ImVec2(gx1, hitY), U32(mixc(pal.text, kickC, light ? 0.5f * kl : 0), light ? 0.6f : 0.75f + 0.15f * kl), 2 * k);
        for (size_t i = 0; i < kit.pieces.size(); i++) {
            const KitPiece& piece = kit.pieces[i];
            if (piece.column < 0) continue;
            const bool disc = IsCymbal(piece.piece) || piece.piece == Piece::Perc1;
            target(dl, ImVec2(centreOf(piece), hitY), gemW, gemH, colour[i], ground, disc, due[i], 0, light, k);
        }
        if (kickAt >= 0)
            for (int side : {-1, 1}) {
                float wake = 0;
                for (int f = 0; f < 2; f++)
                    if (footSide(f) == 0 || footSide(f) == side) wake = std::max(wake, dueFoot[f]);
                target(dl, ImVec2(side < 0 ? capL : capR, hitY), capW, gemH, kickC, ground, false, wake, 0, light, k);
            }
    }

    // The notes. Kicks first, right across under the rest; then rolls'
    // tails, then each lane's notes.
    auto fadeIn = [&](double t) { return std::clamp(float((far - t) / (far * 0.12)), 0.0f, 1.0f) * std::clamp(float(1 + t / past), 0.0f, 1.0f); };
    dl->PushClipRect(ImVec2(pos.x, topY - 2 * k), ImVec2(pos.x + size.x, stripTop), true);
    if (kickAt >= 0) {
        const ImVec4 deep = deepOf(kickC);
        for (const Seen& s : seen) {
            const DrumHit& h = *s.h;
            if (h.piece != kickAt || s.t < -past) continue;
            const bool soft = h.ghost || h.grace, accent = h.accent && !soft;
            const float alpha = fadeIn(s.t) * (soft ? 0.55f : 1), y = yOf(s.t);
            const float bt = std::clamp(gemH * 0.46f, 4 * k, 8 * k) * (soft ? 0.65f : accent ? 1.2f : 1);  // the bar's thickness
            const float bh = gemH * (soft ? 0.7f : accent ? 1.15f : 1);                                      // its ends' height
            // A bar across every lane, so it lines up with whatever's
            // struck with it, with a block at each end; split, a foot's
            // note runs across its own half, from the block at its side.
            const int side = footSide(h.foot);
            const float mid = (capL + capR) / 2, gap = 3 * k;
            const float a = side <= 0 ? capL : mid + gap, b = side >= 0 ? capR : mid - gap;
            int v = dl->VtxBuffer.Size;
            dl->AddRectFilled(ImVec2(a, y - bt / 2), ImVec2(b, y + bt / 2), U32(kWhiteC, alpha), bt / 2);
            fx::Shade(dl, v, y - bt / 2, y + bt / 2, U32(mixc(kickC, kWhiteC, accent ? 0.5f : 0.34f), alpha), U32(mixc(kickC, deep, 0.75f), alpha));
            if (bt >= 4) {
                dl->AddLine(ImVec2(a + bt, y - bt / 2 + 0.75f * k), ImVec2(b - bt, y - bt / 2 + 0.75f * k), U32(mixc(kickC, kWhiteC, 0.75f), 0.9f * alpha), std::max(1.0f, k));
                dl->AddLine(ImVec2(a + bt, y + bt / 2 - 0.75f * k), ImVec2(b - bt, y + bt / 2 - 0.75f * k), U32(mixc(deep, kBlackC, 0.35f), 0.8f * alpha), std::max(1.0f, k));
            }
            for (int e : {-1, 1}) {
                if (side != 0 && side != e) continue;
                const float cx = e < 0 ? capL : capR;
                padBody(dl, ImVec2(cx - capW / 2, y - bh / 2), ImVec2(cx + capW / 2, y + bh / 2), std::min(4.0f * k, bh * 0.4f), kickC, alpha, accent, light, k);
            }
        }
    }
    for (const Seen& s : seen) {
        const DrumHit& h = *s.h;
        if (h.piece == kickAt || s.rollTo <= s.t) continue;
        const KitPiece& kp = kit.pieces[size_t(h.piece)];
        const ImVec4 col = colour[size_t(h.piece)];
        float cx = centreOf(kp), w = gemW * 0.42f, alpha = fadeIn(std::max(s.t, 0.0));
        ImVec2 a(cx - w / 2, yOf(std::min(s.rollTo, far + 0.2))), b(cx + w / 2, yOf(std::max(s.t, 0.0)));
        dl->AddRectFilled(a, b, U32(col, 0.3f * alpha), 3 * k);
        dl->AddRect(a, b, U32(col, 0.5f * alpha), 3 * k, 0, 1);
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
        const bool hollow = h.strike == Strike::Open || h.strike == Strike::Rim;
        const char* nm = kp.label.c_str();
        const float fs = std::min(12.5f * k, hh * 0.9f);
        const ImVec2 ts = nf->CalcTextSizeA(fs, 1e9f, 0, nm);
        const bool named = d.names && !h.grace && !h.ghost && !h.roll && h.strike != Strike::Pedal && ts.x + 6 * k <= w * (h.strike == Strike::Bell ? 0.56f : 1);
        gem(dl, at, w, hh, col, alpha, disc, h.strike, h.accent && !h.ghost && !h.grace, named, light, k);
        if (named) dl->AddText(nf, fs, ImVec2(std::round(at.x - ts.x / 2), std::round(at.y - ts.y / 2)), hollow ? U32(mixc(col, light ? kBlackC : kWhiteC, 0.25f), alpha) : U32(hexc(0x111114), 0.85f * alpha), nm);
    }
    for (const Section& sc : sections) sectionLabel(sc.at, *sc.name, sc.fade, true);
    dl->PopClipRect();

    // A target just struck fills with its colour and glows, fading.
    for (size_t i = 0; i < kit.pieces.size(); i++) {
        const KitPiece& piece = kit.pieces[i];
        if (piece.column < 0) continue;
        float f = std::max(flashOf(react[i]), piece.piece == Piece::HiHat ? flashOf(pedal) : 0.0f);
        if (f <= 0.02f) continue;
        const bool disc = IsCymbal(piece.piece) || piece.piece == Piece::Perc1;
        dl->PushClipRect(ImVec2(pos.x, topY), ImVec2(pos.x + size.x, stripTop), true);
        target(dl, ImVec2(centreOf(piece), hitY), gemW, gemH, colour[i], ground, disc, 0, f, light, k);
        dl->PopClipRect();
    }
    if (kickAt >= 0)
        for (int side : {-1, 1}) {
            float f = 0;
            for (int ft = 0; ft < 2; ft++)
                if (footSide(ft) == 0 || footSide(ft) == side) f = std::max(f, flashOf(foot[ft]));
            if (f <= 0.02f) continue;
            dl->PushClipRect(ImVec2(pos.x, topY), ImVec2(pos.x + size.x, stripTop), true);
            target(dl, ImVec2(side < 0 ? capL : capR, hitY), capW, gemH, kickC, ground, false, 0, f, light, k);
            dl->PopClipRect();
        }

    // The kit, on its floor: its shadow, the light each note sends down
    // from the strip to its piece, the stands, then the pieces from the
    // back to the front.
    KitPaint kp;
    kp.dl = dl;
    kp.k = k;
    kp.u = u;
    kp.light = light;
    kp.oled = oled;
    const float dim = light ? 1.0f : oled ? 0.76f : 0.86f;  // nothing in the kit should glare on a dark ground
    auto dimmed = [&](unsigned v) { return mixc(kBlackC, hexc(v), dim); };
    kp.chromeHi = light ? hexc(0xC6CBD3) : dimmed(0xD8DCE2);
    kp.chromeLo = light ? hexc(0x767C86) : dimmed(0x676C76);
    kp.shellHi = light ? mixc(pal.accent, kBlackC, 0.2f) : mixc(pal.accent, kBlackC, oled ? 0.42f : 0.34f);
    kp.shellLo = mixc(deepOf(pal.accent), kBlackC, light ? 0.55f : 0.72f);
    kp.headHi = dimmed(0xF4F1EB);
    kp.headLo = dimmed(0xCFCABF);
    kp.brassHi = dimmed(0xF0D080);
    kp.brassMid = dimmed(0xB58D3C);
    kp.brassLo = dimmed(0x6A4E1E);

    struct Placed {
        int index;
        Geo g;
        ImVec2 c;  // its struck face's centre
        float rx, ry;
    };
    std::vector<Placed> placed;
    for (size_t i = 0; i < kit.pieces.size(); i++) {
        const Piece pc = kit.pieces[i].piece;
        Geo g = geoOf(pc);
        float rx = PieceHalfWidth(pc) * u, ry = rx * g.squash;
        // The kick stands on the floor, its pedals in front of it.
        float cy = pc == Piece::Kick ? floorY - ry - 0.1f * u : kitTop + g.row * kitH;
        placed.push_back({int(i), g, ImVec2(centreOf(kit.pieces[i]), cy), rx, ry});
    }
    std::stable_sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.g.layer != b.g.layer ? a.g.layer < b.g.layer : a.g.row < b.g.row; });
    const float kitMid = pos.x + (lay.left + lay.right) / 2, kitW = lay.right - lay.left;

    if (!oled) {
        fx::Glow(dl, ImVec2(kitMid, floorY - 0.05f * u), kitW * 0.56f + u, 0.9f * u, U32(kBlackC, light ? 0.1f : 0.34f));
        if (!light) fx::Glow(dl, ImVec2(kitMid, floorY - 1.2f * u), kitW * 0.5f, 1.9f * u, U32(pal.accent, 0.05f));  // a little light behind the kit
    }
    // From the strip to each piece: a faint thread always, and light down
    // it for a moment when a note lands.
    for (const Placed& pl : placed) {
        const KitPiece& piece = kit.pieces[size_t(pl.index)];
        if (piece.column < 0) continue;
        const ImVec4 col = colour[size_t(pl.index)];
        float x = std::round(pl.c.x);
        fx::VGradient(dl, ImVec2(x - 0.5f * k, stripBottom), ImVec2(x + 0.5f * k, pl.c.y), U32(col, light ? 0.4f : 0.3f), U32(col, light ? 0.14f : 0.08f));
        float lit = react[size_t(pl.index)].Glow(0.09f);
        if (lit > 0.01f) {
            // Soft at its sides: two halves, each fading outwards.
            float w = gemW * 0.3f;
            ImU32 none = U32(col, 0), ct = U32(col, (light ? 0.22f : 0.15f) * lit), cb = U32(col, (light ? 0.32f : 0.25f) * lit);
            dl->AddRectFilledMultiColor(ImVec2(x - w, stripBottom), ImVec2(x, pl.c.y), none, ct, cb, none);
            dl->AddRectFilledMultiColor(ImVec2(x, stripBottom), ImVec2(x + w, pl.c.y), ct, none, none, cb);
        }
    }
    // Shadows where things meet the floor, then the stands.
    // What's over the kick is held by an arm from its shell, not a stand
    // of its own: so there are no feet round the pedals.
    const Placed* kickPl = nullptr;
    for (const Placed& pl : placed)
        if (kit.pieces[size_t(pl.index)].piece == Piece::Kick) kickPl = &pl;
    auto mounted = [&](const Placed& pl) { return kickPl && pl.g.row < 0.45f && std::fabs(pl.c.x - kickPl->c.x) < kickPl->rx * 0.86f; };
    for (const Placed& pl : placed) {
        Piece pc = kit.pieces[size_t(pl.index)].piece;
        if (pc == Piece::Kick) kp.ground(pl.c.x, floorY - 0.02f * u, pl.rx * 1.25f);
        else if (pc == Piece::Floor1 || pc == Piece::Floor2) kp.ground(pl.c.x, floorY, pl.rx * 1.25f);
        else if (!mounted(pl)) kp.ground(pl.c.x, floorY, 0.42f * u);
    }
    for (const Placed& pl : placed) {
        Piece pc = kit.pieces[size_t(pl.index)].piece;
        if (pc == Piece::Kick || pc == Piece::Floor1 || pc == Piece::Floor2) continue;
        if (mounted(pl)) kp.tube(ImVec2(pl.c.x, pl.c.y + pl.g.shell * u), ImVec2(pl.c.x, kickPl->c.y - 0.2f * u), std::max(1.5f, 0.03f * u), light ? 0.85f : 0.75f);
        else kp.stand(pl.c.x, pl.c.y + pl.g.shell * u, floorY);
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
            auto rim = [&](float a, float size, float up) { return ImVec2(pl.c.x + std::cos(a) * R * size, pl.c.y + std::sin(a) * Ry * size - up); };
            // Its spurs, out to each side.
            for (float s : {-1.0f, 1.0f}) {
                ImVec2 a(pl.c.x + s * R * 0.84f, pl.c.y + Ry * 0.3f - back * 0.5f), b(pl.c.x + s * R * 1.1f, floorY);
                kp.tube(a, b, std::max(1.5f, 2.0f * k));
                dl->AddLine(ImVec2(b.x - s * 0.03f * u, b.y - 0.07f * u), b, U32(mixc(kp.chromeLo, kBlackC, 0.55f)), std::max(2.0f, 2.8f * k));
            }
            // The shell, lacquered: from its far end to the near one, lit along its top left.
            constexpr int kSteps = 14;
            for (int i = 0; i <= kSteps; i++) {
                float f = float(i) / kSteps, s = farSize + (1 - farSize) * f;
                dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y - (1 - f) * back), ImVec2(R * s, Ry * s), U32(mixc(kp.shellLo, kp.shellHi, 0.08f + 0.7f * f * f)));
            }
            {
                // The shine: a strip along the shell, brightest down its middle.
                constexpr int kN = 12;
                const ImVec2 uv = dl->_Data->TexUvWhitePixel;
                dl->PrimReserve(kN * 6, (kN + 1) * 2);
                const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
                for (int i = 0; i <= kN; i++) {
                    const float t = -1 + 2.0f * float(i) / kN, a = -2.1f + t * 0.42f;
                    const ImU32 cv = U32(kWhiteC, (light ? 0.34f : 0.26f) * std::exp(-t * t / 0.16f) * (1 - t * t));
                    dl->PrimWriteVtx(rim(a, 0.995f, back * 0.05f), uv, cv);
                    dl->PrimWriteVtx(rim(a, farSize, back * 0.95f), uv, cv);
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
            // Its far hoop, and lugs along the top of the shell with their rods.
            kp.arc(ImVec2(pl.c.x, pl.c.y - back), R * farSize, Ry * farSize, kPi * 1.02f, kPi * 1.98f, U32(kp.chromeLo, 0.8f), std::max(1.5f, 1.8f * k));
            for (float a : {-2.5f, -1.88f, -1.26f, -0.64f}) {
                ImVec2 n = rim(a, 0.99f, back * 0.1f), f = rim(a, farSize + 0.02f, back * 0.92f);
                dl->AddLine(n, f, U32(mixc(kp.chromeLo, kp.chromeHi, 0.35f), 0.85f), std::max(1.0f, 1.0f * k));
                ImVec2 m((n.x + f.x) / 2, (n.y + f.y) / 2), dv((f.x - n.x) * 0.17f, (f.y - n.y) * 0.17f);
                dl->AddLine(ImVec2(m.x - dv.x, m.y - dv.y), ImVec2(m.x + dv.x, m.y + dv.y), U32(mixc(kp.chromeLo, kBlackC, 0.2f)), std::max(2.5f, 4.2f * k));
                dl->AddLine(ImVec2(m.x - dv.x * 0.8f, m.y - dv.y * 0.8f), ImVec2(m.x + dv.x * 0.8f, m.y + dv.y * 0.8f), U32(kp.chromeHi), std::max(1.2f, 2.0f * k));
            }
            // The near hoop: wood, lacquered like the shell, held on by claws.
            const float hoop = std::max(2.5f * k, R * 0.085f);
            int from = dl->VtxBuffer.Size;
            dl->AddEllipseFilled(pl.c, ImVec2(R, Ry), IM_COL32_WHITE);
            kp.shade(from, ImVec2(pl.c.x - R * 0.8f, pl.c.y - Ry), ImVec2(pl.c.x + R * 0.8f, pl.c.y + Ry), mixc(kp.shellHi, kWhiteC, 0.22f), kp.shellLo);
            kp.arc(pl.c, R - 0.5f * k, Ry - 0.5f * k, kPi * 1.08f, kPi * 1.5f, U32(kWhiteC, light ? 0.5f : 0.32f), std::max(1.0f, 1.2f * k));
            ImVec2 hr(R - hoop, Ry - hoop);
            dl->AddEllipseFilled(pl.c, ImVec2(hr.x + 1, hr.y + 1), U32(mixc(kp.shellLo, kBlackC, 0.5f)));
            from = dl->VtxBuffer.Size;
            dl->AddEllipseFilled(pl.c, hr, IM_COL32_WHITE);
            // A big pale disc would pull the eye from the notes: its head
            // is greyer than the others, darker towards its foot.
            const ImVec4 kh = mixc(kp.headHi, kp.shellLo, light ? 0.18f : 0.4f), kl = mixc(kp.headLo, kp.shellLo, light ? 0.4f : 0.66f);
            kp.shade(from, ImVec2(pl.c.x - R * 0.5f, pl.c.y - Ry), ImVec2(pl.c.x + R * 0.5f, pl.c.y + Ry), kh, kl);
            kp.arc(ImVec2(pl.c.x, pl.c.y + 1.5f * k), hr.x - 1 * k, hr.y - 1 * k, kPi * 1.05f, kPi * 1.95f, U32(kBlackC, light ? 0.1f : 0.18f), std::max(1.5f, 2.5f * k));
            for (int i = 0; i < 8; i++) {
                const float a = (float(i) + 0.5f) * kPi / 4;
                ImVec2 o = rim(a, 1.02f, 0), in = rim(a, 1 - hoop * 1.5f / R, 0);
                dl->AddLine(o, in, U32(mixc(kp.chromeLo, kBlackC, 0.25f)), std::max(2.5f, 4.0f * k));
                dl->AddLine(o, in, U32(kp.chromeHi), std::max(1.2f, 2.0f * k));
            }
            // A ring near its edge, as a damped head has.
            dl->AddEllipse(pl.c, ImVec2(hr.x * 0.84f, hr.y * 0.84f), U32(kBlackC, light ? 0.06f : 0.1f), 0, 0, std::max(1.5f, R * 0.035f));
            const int feet = kit.doubleKick ? 2 : 1;
            const float spread = feet == 2 ? R * 0.125f : 0, hitAt = pl.c.y + Ry * 0.04f;  // where the beaters land
            // Struck, the head takes a little of the note's colour, and
            // more where the beater landed: so big a piece lit whole
            // would flash through a fast run.
            float lit = r.Glow(0.13f);
            if (lit > 0.01f) dl->AddEllipseFilled(pl.c, hr, U32(col, 0.22f * lit));
            for (int f = 0; f < feet; f++) {
                // Which side each foot's beater is on: the leading foot's to
                // the right, unless left-handed (split or not on the lanes).
                float off = float(pedalSide(f)) * spread;
                float struck = foot[f].Glow(0.13f);
                if (struck > 0.01f) fx::Glow(dl, ImVec2(pl.c.x + off, hitAt), R * 0.56f, Ry * 0.56f, U32(mixc(col, kWhiteC, 0.25f), std::min(0.75f, 0.85f * struck)));
            }
            for (int f = 0; f < feet; f++) {
                float off = float(pedalSide(f)) * spread;
                float swing = std::clamp(1 - foot[f].age / 0.11f, 0.0f, 1.0f);  // in at the stroke, back out after
                float bx = pl.c.x + off, by = pl.c.y + Ry * (0.4f - 0.36f * swing), board = pl.c.y + Ry * 0.8f;
                kp.pedal(bx, board + (floorY - board) * 0.22f * swing, floorY + 0.03f * u, R * 0.095f, col, 0);
                kp.tube(ImVec2(bx, board + 0.02f * u), ImVec2(bx, by), std::max(1.5f, 2.0f * k));
                dl->AddCircleFilled(ImVec2(bx, by + 1 * k), R * 0.09f, U32(kBlackC, 0.25f));
                int v = dl->VtxBuffer.Size;
                dl->AddCircleFilled(ImVec2(bx, by), R * 0.085f, IM_COL32_WHITE);
                kp.shade(v, ImVec2(bx - R * 0.08f, by - R * 0.08f), ImVec2(bx + R * 0.08f, by + R * 0.08f), kp.headHi, mixc(kp.headLo, kBlackC, 0.35f));
            }
            break;
        }
        case Piece::Snare:
            // A metal shell, shallower than the toms.
            kp.drum(pl.c, pl.rx, pl.ry, pl.g.shell * u, mixc(kp.chromeLo, kBlackC, 0.1f), kp.chromeHi, col, r, true);
            break;
        case Piece::Floor1:
        case Piece::Floor2: {
            // It stands on legs of its own, bracketed to its shell.
            float sh = std::min(pl.g.shell * u, floorY - pl.c.y - pl.ry - 0.1f * u);
            for (float s : {-1.0f, 1.0f}) {
                float x = pl.c.x + s * pl.rx * 1.04f;
                ImVec2 foot(x + s * 0.07f * u, floorY);
                kp.tube(ImVec2(x, pl.c.y + sh * 0.3f), foot, std::max(1.5f, 2.0f * k));
                dl->AddLine(ImVec2(foot.x - s * 0.01f * u, foot.y - 0.08f * u), foot, U32(mixc(kp.chromeLo, kBlackC, 0.55f)), std::max(2.0f, 3.0f * k));
            }
            kp.drum(pl.c, pl.rx, pl.ry, sh, kp.shellLo, kp.shellHi, col, r);
            for (float s : {-1.0f, 1.0f}) kp.lug(pl.c.x + s * pl.rx * 1.01f, pl.c.y + sh * 0.5f, std::max(2.5f, 0.07f * u), 0.16f * u, 0.4f);
            break;
        }
        case Piece::Tom1:
        case Piece::Tom2:
        case Piece::Tom3:
        case Piece::Tom4: kp.drum(pl.c, pl.rx, pl.ry, pl.g.shell * u, kp.shellLo, kp.shellHi, col, r); break;
        case Piece::Perc2: {
            // A hand drum: a tall wooden shell.
            float sh = std::min(pl.g.shell * u, floorY - pl.c.y - pl.ry - 0.3f * u);
            kp.drum(pl.c, pl.rx, pl.ry, sh, dimmed(0x4A2E16), dimmed(0xB07A45), col, r);
            break;
        }
        case Piece::Cowbell: {
            // A dark metal bell, its mouth to the seat.
            float w = pl.rx, h = pl.g.shell * u;
            ImVec2 q[4] = {ImVec2(pl.c.x - w * 0.62f, pl.c.y - h * 0.5f), ImVec2(pl.c.x + w * 0.62f, pl.c.y - h * 0.5f), ImVec2(pl.c.x + w, pl.c.y + h * 0.5f), ImVec2(pl.c.x - w, pl.c.y + h * 0.5f)};
            int from = dl->VtxBuffer.Size;
            dl->AddConvexPolyFilled(q, 4, IM_COL32_WHITE);
            kp.shade(from, ImVec2(pl.c.x - w, pl.c.y), ImVec2(pl.c.x + w, pl.c.y), mixc(kp.chromeHi, kBlackC, 0.3f), mixc(kp.chromeLo, kBlackC, 0.55f));
            dl->AddLine(ImVec2(pl.c.x - w * 0.3f, pl.c.y - h * 0.42f), ImVec2(pl.c.x - w * 0.48f, pl.c.y + h * 0.4f), U32(kWhiteC, 0.25f), std::max(1.0f, 1.2f * k));
            dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y + h * 0.5f), ImVec2(w, w * 0.22f), U32(mixc(kp.chromeLo, kBlackC, 0.7f)));
            float lit = r.Glow(0.14f);
            if (lit > 0.01f) dl->AddConvexPolyFilled(q, 4, U32(col, std::min(0.8f, 0.75f * lit)));
            break;
        }
        case Piece::Perc1: {
            // A tambourine: a wooden hoop with jingles round it.
            float lit = r.Glow(0.2f);
            dl->AddEllipse(ImVec2(pl.c.x, pl.c.y + 2 * k), ImVec2(pl.rx, pl.ry), U32(dimmed(0x4A2E16)), 0, 0, std::max(2.5f, 3.5f * k));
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
            // Two cymbals on a rod, held by a clutch: apart while it's
            // open. The pedal at its foot is lit when the foot shuts them.
            const bool open = HatOpenAt(c, d.now);
            const float lift = open ? 0.23f * u : 0.03f * u;
            float lit = r.Glow(open ? 0.3f : 0.12f), ped = pedal.Glow(0.14f);
            kp.pedal(pl.c.x, floorY - 0.4f * u + 0.06f * u * std::clamp(1 - pedal.age / 0.12f, 0.0f, 1.0f), floorY + 0.03f * u, 0.19f * u, col, ped);
            const float top = pl.c.y - lift;
            // The rod, up through both.
            dl->AddLine(ImVec2(pl.c.x, top - 0.52f * u), ImVec2(pl.c.x, pl.c.y), U32(kp.chromeHi, 0.9f), std::max(1.0f, 1.3f * k));
            // The bottom cymbal, upside down: only its edge and underside show.
            dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y + 3.0f * k), ImVec2(pl.rx * 0.99f, pl.ry * 0.99f), U32(mixc(kp.brassLo, kBlackC, 0.3f)));
            dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y + 1.0f * k), ImVec2(pl.rx * 0.99f, pl.ry * 0.99f), U32(mixc(kp.brassMid, kp.brassLo, open ? 0.2f : 0.5f)));
            if (open) dl->AddEllipseFilled(ImVec2(pl.c.x, pl.c.y - lift * 0.3f), ImVec2(pl.rx * 0.92f, pl.ry * 0.9f), U32(kBlackC, 0.4f));  // the top one's shadow on it
            kp.cymbal(ImVec2(pl.c.x, top), pl.rx, pl.ry, 0, col, std::max(lit, ped * 0.35f), false, false, 0.17f);
            // The clutch, on the rod above the top cymbal.
            const float cw = std::max(2.0f, 0.055f * u), cy = top - pl.rx * 0.17f * 0.62f - 0.1f * u;
            kp.lug(pl.c.x, cy, cw * 2, 0.11f * u, 1);
            break;
        }
        default: {
            // A crash, ride, china or splash: it rocks on its stand when
            // struck and settles, the harder the further, and the light
            // on it turns as it goes.
            const bool ride = piece.piece == Piece::Ride, china = piece.piece == Piece::China;
            float lean = inward * (china ? 0.15f : ride ? 0.05f : piece.piece == Piece::Splash ? 0.07f : 0.1f);
            float rock = r.age < 3 ? r.strength * std::exp(-r.age * (ride ? 4.5f : 2.6f)) * std::sin(r.age * 2 * kPi * (ride ? 3.2f : 2.3f)) : 0;
            if (r.strike == Strike::Bell) rock *= 0.3f;
            float amount = ride ? 0.035f : 0.085f;
            kp.cymbal(pl.c, pl.rx, pl.ry * (1 + rock * amount * 2.2f), lean + rock * amount * inward, col, r.Glow(ride ? 0.22f : 0.4f), r.strike == Strike::Bell, china, ride ? 0.24f : 0.18f,
                      rock * 0.5f);
            break;
        }
        }
    }

    // The strip of names, at the foot of the lanes. Each piece's name is
    // under its lane, the kick's under each end of its notes.
    {
        const ImVec2 a(gx0 - 5 * k, stripTop), b(gx1 + 5 * k, stripBottom);
        if (!oled) fx::Shadow(dl, a, b, 14 * k, light ? 0.1f : 0.3f);
        const ImVec4 plate = light ? mixc(pal.card, kBlackC, 0.02f) : mixc(pal.paper, kWhiteC, oled ? 0.055f : 0.075f);
        int v = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, IM_COL32_WHITE, 4 * k);
        fx::Shade(dl, v, a.y, b.y, U32(plate), U32(mixc(plate, kBlackC, light ? 0.07f : 0.28f)));
        dl->AddRect(a, b, U32(pal.border, light ? 0.9f : 0.7f), 4 * k, 0, 1);
        dl->AddLine(ImVec2(a.x + 4 * k, a.y + 1), ImVec2(b.x - 4 * k, a.y + 1), U32(kWhiteC, light ? 0.8f : 0.07f), 1);
        const float fs = std::clamp(p * 0.17f, 13 * k, 18 * k);  // bigger where the lanes are wide
        auto name = [&](float cx, const std::string& s, ImVec4 col, float lit, float room) {
            ImVec2 ts = nf->CalcTextSizeA(fs, 1e9f, 0, s.c_str());
            if (ts.x > room) return;
            ImVec4 tc = light ? mixc(col, kBlackC, 0.42f - 0.2f * lit) : mixc(col, kWhiteC, 0.08f + 0.55f * lit);
            dl->AddText(nf, fs, ImVec2(std::round(cx - ts.x / 2), std::round((a.y + b.y - ts.y) / 2)), U32(tc), s.c_str());
        };
        for (size_t i = 0; i < kit.pieces.size(); i++) {
            const KitPiece& piece = kit.pieces[i];
            if (piece.column < 0) continue;
            float cx = centreOf(piece);
            float lit = std::min(1.0f, std::max(flashOf(react[i]), piece.piece == Piece::HiHat ? flashOf(pedal) : 0.0f));
            // A tick of its colour where its thread leaves the strip.
            dl->AddRectFilled(ImVec2(cx - 5 * k, b.y - 2 * k), ImVec2(cx + 5 * k, b.y), U32(colour[i], light ? 0.8f : 0.6f + 0.4f * lit), 1 * k);
            name(cx, piece.label, colour[i], lit, p - 4 * k);
        }
        if (kickAt >= 0)
            for (int side : {-1, 1}) {
                float lit = 0;
                for (int f = 0; f < 2; f++)
                    if (footSide(f) == 0 || footSide(f) == side) lit = std::max(lit, flashOf(foot[f]));
                name(side < 0 ? capL : capR, kit.pieces[size_t(kickAt)].label, kickC, std::min(1.0f, lit), cap + 6 * k);
            }
    }
}

}  // namespace fw
