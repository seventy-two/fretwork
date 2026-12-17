#include "theme.h"

#include <cstring>

namespace fw {

namespace {

constexpr ImVec4 hex(unsigned v, float a = 1) {
    return ImVec4(float(v >> 16 & 255) / 255.0f, float(v >> 8 & 255) / 255.0f, float(v & 255) / 255.0f, a);
}

const Palette kDark = {
    hex(0x15171C), hex(0x1E2128), hex(0x2B2F38), hex(0xE6E8EC), hex(0x8C929D), hex(0xA78BFA), hex(0x15171C),
    hex(0x30353F), hex(0x262A33), hex(0x181A20), hex(0x4A505C), hex(0xF4F5F7), hex(0xA78BFA, 0.16f), hex(0xF59E0B),
    hex(0x1D2028),
};
const Palette kLight = {
    hex(0xF2F3F5), hex(0xFFFFFF), hex(0xD5D9DF), hex(0x1F2328), hex(0x656D76), hex(0x8250DF), hex(0xFFFFFF),
    hex(0xE4E7EB), hex(0xEEF0F3), hex(0xFFFFFF), hex(0xA9B0BA), hex(0x1F2328), hex(0x8250DF, 0.12f), hex(0xD97706),
    hex(0xFBFBFC),
};
// OLED: true black, dimmer lines and text so nothing glares in the dark.
const Palette kOled = {
    hex(0x000000), hex(0x0A0A0C), hex(0x1C1D22), hex(0xCFD2D8), hex(0x767C86), hex(0xA78BFA), hex(0x000000),
    hex(0x24262C), hex(0x18191E), hex(0x000000), hex(0x30333A), hex(0xE2E4E8), hex(0xA78BFA, 0.14f), hex(0xD48A0A),
    hex(0x0B0B0E),
};

}  // namespace

const Palette& PaletteOf(Theme t) { return t == Theme::Light ? kLight : t == Theme::Oled ? kOled : kDark; }

const char* ThemeName(Theme t) { return t == Theme::Light ? "light" : t == Theme::Oled ? "oled" : "dark"; }

Theme ThemeFromName(const char* name) {
    if (std::strcmp(name, "light") == 0) return Theme::Light;
    if (std::strcmp(name, "oled") == 0) return Theme::Oled;
    return Theme::Dark;
}

float ShadowOf(Theme t) { return t == Theme::Light ? 0.16f : t == Theme::Oled ? 0.7f : 0.5f; }

Theme NextTheme(Theme t) { return t == Theme::Dark ? Theme::Oled : t == Theme::Oled ? Theme::Light : Theme::Dark; }

void ApplyStyle(Theme t, float scale) {
    const Palette& p = PaletteOf(t);
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    // Square corners throughout, as kitchensink.
    style.WindowRounding = 0;
    style.ChildRounding = 0;
    style.FrameRounding = 0;
    style.PopupRounding = 0;
    style.GrabRounding = 0;
    style.ScrollbarRounding = 0;
    style.TabRounding = 0;
    style.WindowBorderSize = 0;
    style.ChildBorderSize = 0;
    style.PopupBorderSize = 1;
    style.FrameBorderSize = 0;
    style.WindowPadding = ImVec2(12, 12);
    style.FramePadding = ImVec2(9, 6);
    style.ItemSpacing = ImVec2(8, 7);
    style.ItemInnerSpacing = ImVec2(6, 5);
    style.ScrollbarSize = 12;
    style.GrabMinSize = 10;
    style.SelectableTextAlign = ImVec2(0, 0.5f);
    auto* c = style.Colors;
    ImVec4 none(0, 0, 0, 0);
    c[ImGuiCol_Text] = p.text;
    c[ImGuiCol_TextDisabled] = p.muted;
    c[ImGuiCol_WindowBg] = p.bg;
    c[ImGuiCol_ChildBg] = none;
    c[ImGuiCol_PopupBg] = p.card;
    c[ImGuiCol_Border] = p.border;
    c[ImGuiCol_BorderShadow] = none;
    c[ImGuiCol_FrameBg] = p.frame;
    c[ImGuiCol_FrameBgHovered] = p.hover;
    c[ImGuiCol_FrameBgActive] = p.hover;
    c[ImGuiCol_TitleBg] = p.bg;
    c[ImGuiCol_TitleBgActive] = p.bg;
    c[ImGuiCol_MenuBarBg] = p.bg;
    c[ImGuiCol_ScrollbarBg] = none;
    c[ImGuiCol_ScrollbarGrab] = p.border;
    c[ImGuiCol_ScrollbarGrabHovered] = p.muted;
    c[ImGuiCol_ScrollbarGrabActive] = p.accent;
    c[ImGuiCol_CheckMark] = p.accent;
    c[ImGuiCol_SliderGrab] = p.muted;  // quiet until dragged
    c[ImGuiCol_SliderGrabActive] = p.accent;
    c[ImGuiCol_Button] = p.frame;
    c[ImGuiCol_ButtonHovered] = p.hover;
    c[ImGuiCol_ButtonActive] = p.border;
    c[ImGuiCol_Header] = ImVec4(p.accent.x, p.accent.y, p.accent.z, 0.18f);
    c[ImGuiCol_HeaderHovered] = p.hover;
    c[ImGuiCol_HeaderActive] = ImVec4(p.accent.x, p.accent.y, p.accent.z, 0.28f);
    c[ImGuiCol_Separator] = p.border;
    c[ImGuiCol_ResizeGrip] = none;
    c[ImGuiCol_ResizeGripHovered] = none;
    c[ImGuiCol_ResizeGripActive] = none;
    c[ImGuiCol_TextSelectedBg] = ImVec4(p.accent.x, p.accent.y, p.accent.z, 0.35f);
    c[ImGuiCol_NavHighlight] = p.accent;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, t == Theme::Light ? 0.25f : 0.55f);
    style.ScaleAllSizes(scale);
    ImGui::GetStyle() = style;
}

}  // namespace fw
