// Light and depth for the drawing code: gradients, soft shadows and glows
// made of plain coloured triangles, so they cost a few vertices each and
// need no textures. Everything here draws once and keeps no state.
#pragma once

#include <algorithm>
#include <cmath>

#include "imgui.h"
#include "imgui_internal.h"

namespace fw::fx {

// Fade is a colour with its alpha multiplied by a.
inline ImU32 Fade(ImU32 col, float a) {
    float alpha = float(col >> IM_COL32_A_SHIFT & 0xFF) * std::clamp(a, 0.0f, 1.0f);
    return (col & ~IM_COL32_A_MASK) | (ImU32(alpha + 0.5f) << IM_COL32_A_SHIFT);
}

// Blend is a colour a part of the way (t, 0 to 1) from a to b.
inline ImU32 Blend(ImU32 a, ImU32 b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    ImU32 out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        float x = float(a >> shift & 0xFF), y = float(b >> shift & 0xFF);
        out |= ImU32(x + (y - x) * t + 0.5f) << shift;
    }
    return out;
}

// EaseOut runs 0 to 1 quickly at first and settles gently.
inline float EaseOut(float t) {
    t = 1 - std::clamp(t, 0.0f, 1.0f);
    return 1 - t * t * t;
}

// VGradient fills a rectangle from one colour at its top to another at
// its bottom; HGradient from its left to its right.
inline void VGradient(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 top, ImU32 bottom) {
    dl->AddRectFilledMultiColor(a, b, top, top, bottom, bottom);
}
inline void HGradient(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 left, ImU32 right) {
    dl->AddRectFilledMultiColor(a, b, left, right, right, left);
}

// Shade recolours what's been added to the list since vertex `from`, top
// colour at y0 to bottom colour at y1, keeping each vertex's alpha (so
// anti-aliased edges stay soft). Take `from` as dl->VtxBuffer.Size before
// drawing the shape.
inline void Shade(ImDrawList* dl, int from, float y0, float y1, ImU32 top, ImU32 bottom) {
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, from, dl->VtxBuffer.Size, ImVec2(0, y0), ImVec2(0, y1), top, bottom);
}

// Halo is a soft band round a rectangle, the colour at the rectangle's
// edge fading to nothing `spread` pixels out (more or less of that on
// each side: left, top, right, bottom). Nothing is drawn inside the
// rectangle. It's a shadow in black, a glow in a colour.
inline void Halo(ImDrawList* dl, ImVec2 a, ImVec2 b, float spread, ImU32 col, ImVec4 sides = ImVec4(1, 1, 1, 1)) {
    if (spread <= 0 || (col & IM_COL32_A_MASK) == 0) return;
    // Rings of points round the rectangle, the light falling off along
    // one smooth curve, (1 - d)^2.5, through enough rings that the eye
    // finds no corner in it (a few rings read as bands).
    constexpr int kCorner = 10, kRing = 4 * (kCorner + 1), kRings = 9;
    static float dist[kRings], alpha[kRings];
    if (alpha[0] == 0)
        for (int r = 0; r < kRings; r++) {
            dist[r] = float(r) / (kRings - 1);
            alpha[r] = std::pow(1 - dist[r], 2.5f);
        }
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve((kRings - 1) * kRing * 6, kRings * kRing);
    const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
    const ImVec2 corner[4] = {ImVec2(b.x, a.y), ImVec2(b.x, b.y), ImVec2(a.x, b.y), ImVec2(a.x, a.y)};  // clockwise from top right
    for (int r = 0; r < kRings; r++) {
        ImU32 c = Fade(col, alpha[r]);
        for (int q = 0; q < 4; q++)
            for (int i = 0; i <= kCorner; i++) {
                float ang = (float(q) - 1 + float(i) / kCorner) * 1.5707963f;
                float cx = std::cos(ang), cy = std::sin(ang);
                float sx = cx > 0 ? sides.z : sides.x, sy = cy > 0 ? sides.w : sides.y;
                dl->PrimWriteVtx(ImVec2(corner[q].x + cx * spread * dist[r] * sx, corner[q].y + cy * spread * dist[r] * sy), uv, c);
            }
    }
    for (int r = 0; r + 1 < kRings; r++)
        for (int i = 0; i < kRing; i++) {
            ImDrawIdx i0 = ImDrawIdx(base + r * kRing + i), i1 = ImDrawIdx(base + r * kRing + (i + 1) % kRing);
            ImDrawIdx o0 = ImDrawIdx(i0 + kRing), o1 = ImDrawIdx(i1 + kRing);
            dl->PrimWriteIdx(i0);
            dl->PrimWriteIdx(o0);
            dl->PrimWriteIdx(o1);
            dl->PrimWriteIdx(i0);
            dl->PrimWriteIdx(o1);
            dl->PrimWriteIdx(i1);
        }
}

// Shadow is the soft shadow a panel throws, lit from above: wider under
// it than over it. `strength` is its darkness at the panel's edge.
inline void Shadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float spread, float strength) {
    Halo(dl, a, b, spread, IM_COL32(0, 0, 0, int(255 * std::clamp(strength, 0.0f, 1.0f))), ImVec4(0.8f, 0.45f, 0.8f, 1.35f));
}

// Glow is a soft oval of light: the colour at its centre, nothing at
// its edge, falling off along one smooth curve, (1 - d^2)^3, through
// enough rings, and round enough for its size, that it shows no rings
// or facets.
inline void Glow(ImDrawList* dl, ImVec2 centre, float rx, float ry, ImU32 col) {
    if (rx <= 0 || ry <= 0 || (col & IM_COL32_A_MASK) == 0) return;
    constexpr int kRings = 10;
    static float dist[kRings], alpha[kRings];
    if (dist[0] == 0)
        for (int r = 0; r < kRings; r++) {
            dist[r] = float(r + 1) / kRings;
            alpha[r] = std::pow(1 - dist[r] * dist[r], 3.0f);
        }
    const int kSeg = std::clamp(int(std::max(rx, ry) / 5), 32, 160);
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(kSeg * 3 + (kRings - 1) * kSeg * 6, 1 + kRings * kSeg);
    const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(centre, uv, col);
    for (int r = 0; r < kRings; r++)
        for (int i = 0; i < kSeg; i++) {
            float ang = float(i) / kSeg * 6.2831853f;
            dl->PrimWriteVtx(ImVec2(centre.x + std::cos(ang) * rx * dist[r], centre.y + std::sin(ang) * ry * dist[r]), uv, Fade(col, alpha[r]));
        }
    for (int i = 0; i < kSeg; i++) {
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx(ImDrawIdx(base + 1 + i));
        dl->PrimWriteIdx(ImDrawIdx(base + 1 + (i + 1) % kSeg));
    }
    for (int r = 0; r + 1 < kRings; r++)
        for (int i = 0; i < kSeg; i++) {
            ImDrawIdx i0 = ImDrawIdx(base + 1 + r * kSeg + i), i1 = ImDrawIdx(base + 1 + r * kSeg + (i + 1) % kSeg);
            ImDrawIdx o0 = ImDrawIdx(i0 + kSeg), o1 = ImDrawIdx(i1 + kSeg);
            dl->PrimWriteIdx(i0);
            dl->PrimWriteIdx(o0);
            dl->PrimWriteIdx(o1);
            dl->PrimWriteIdx(i0);
            dl->PrimWriteIdx(o1);
            dl->PrimWriteIdx(i1);
        }
}

// GlowV is the light either side of an upright line at x from y0 to y1,
// `reach` pixels each way; GlowH the same for a level line at y. The
// line itself is the caller's to draw.
inline void GlowV(ImDrawList* dl, float x, float y0, float y1, float reach, ImU32 col) {
    ImU32 none = col & ~IM_COL32_A_MASK;
    HGradient(dl, ImVec2(x - reach, y0), ImVec2(x, y1), none, col);
    HGradient(dl, ImVec2(x, y0), ImVec2(x + reach, y1), col, none);
}
inline void GlowH(ImDrawList* dl, float y, float x0, float x1, float reach, ImU32 col) {
    ImU32 none = col & ~IM_COL32_A_MASK;
    VGradient(dl, ImVec2(x0, y - reach), ImVec2(x1, y), none, col);
    VGradient(dl, ImVec2(x0, y), ImVec2(x1, y + reach), col, none);
}

// QuadGradient fills a four-cornered shape (top left, top right, bottom
// right, bottom left) from one colour along its top edge to another
// along its bottom, with soft edges.
inline void QuadGradient(ImDrawList* dl, ImVec2 tl, ImVec2 tr, ImVec2 br, ImVec2 bl, ImU32 top, ImU32 bottom) {
    if (top == bottom) {
        dl->AddQuadFilled(tl, tr, br, bl, top);
        return;
    }
    int from = dl->VtxBuffer.Size;
    dl->AddQuadFilled(tl, tr, br, bl, IM_COL32_WHITE);
    // Along the line from the middle of the top edge to the middle of the bottom.
    ImVec2 p0((tl.x + tr.x) / 2, (tl.y + tr.y) / 2), p1((bl.x + br.x) / 2, (bl.y + br.y) / 2);
    // The white's alpha is whole; the gradient's own alpha is put back after.
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, from, dl->VtxBuffer.Size, p0, p1, top, bottom);
    float at = float(top >> IM_COL32_A_SHIFT & 0xFF) / 255, ab = float(bottom >> IM_COL32_A_SHIFT & 0xFF) / 255;
    if (at < 1 || ab < 1) {
        ImVec2 dir(p1.x - p0.x, p1.y - p0.y);
        float len2 = std::max(1e-6f, dir.x * dir.x + dir.y * dir.y);
        for (int i = from; i < dl->VtxBuffer.Size; i++) {
            ImDrawVert& v = dl->VtxBuffer[i];
            float t = std::clamp(((v.pos.x - p0.x) * dir.x + (v.pos.y - p0.y) * dir.y) / len2, 0.0f, 1.0f);
            v.col = Fade(v.col, at + (ab - at) * t);
        }
    }
}

}  // namespace fw::fx
