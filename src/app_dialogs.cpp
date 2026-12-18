// Dialogs and popups: the speed and track lists off the toolbar, go to
// bar, the open dialog, the save prompt, the keyboard sheet, messages.
#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app_internal.h"
#include "fx.h"
#include "imgui_internal.h"
#include "version.h"

namespace fw {

void App::speedPopup() {
    popupFade("speed");
    if (!ImGui::BeginPopup("speed")) {
        popupClosed("speed");
        return;
    }
    popupBegun("speed");
    const float k = scale_;
    const Palette& p = PaletteOf(state_.theme);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * k, 7 * k));
    // A slider with what it's set to beside it.
    const float sw = 190 * k;
    auto row = [&](const char* id, int& v, int lo, int hi, const char* fmt) {
        float f = float(v);
        bool changed = slider(id, &f, float(lo), float(hi), sw, U32(p.accent));
        if (changed) v = int(std::lround(f));
        ImGui::SameLine(0, 10 * k);
        ImGui::AlignTextToFramePadding();
        char buf[48];
        std::snprintf(buf, sizeof buf, fmt, v);
        ImGui::TextUnformatted(buf);
        return changed;
    };
    // The speeds' ranges (state.h), in per cent.
    const int speedLo = int(std::lround(kSpeedMin * 100)), speedHi = int(std::lround(kSpeedMax * 100));
    const int stepLo = int(std::lround(kRampStepMin * 100)), stepHi = int(std::lround(kRampStepMax * 100));
    ImGui::TextDisabled("Speed");
    int pct = int(std::lround(speed_ * 100));
    if (row("##sp", pct, speedLo, speedHi, "%d%%")) {
        speed_ = pct / 100.0;
        player_.SetSpeed(speed_);
    }
    for (int v : {50, 75, 90, 100}) {
        char b[16];
        std::snprintf(b, sizeof b, "%d%%", v);
        if (pill(b, pct == v)) {
            speed_ = v / 100.0;
            player_.SetSpeed(speed_);
        }
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::Separator();
    check("Speed up each time round the loop", &rampOn_);
    ImGui::BeginDisabled(!rampOn_);
    int a = int(std::lround(rampStart_ * 100)), st = int(std::lround(rampStep_ * 100)), t = int(std::lround(rampTarget_ * 100));
    if (row("##rs", a, speedLo, speedHi, "from %d%%")) rampStart_ = a / 100.0;
    if (row("##rst", st, stepLo, stepHi, "by %d%% a loop")) rampStep_ = st / 100.0;
    if (row("##rt", t, speedLo, speedHi, "up to %d%%")) rampTarget_ = t / 100.0;
    ImGui::EndDisabled();
    // Room for the widest line, so the popup doesn't change width.
    ImGui::Dummy(ImVec2(sw + 10 * k + ImGui::CalcTextSize("by 20% a loop").x, 0));
    if (rampOn_ && !loop_) ImGui::TextDisabled("Turn the loop on to use this.");
    ImGui::PopStyleVar();
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::tracksPopup() {
    popupFade("tracks");
    if (!ImGui::BeginPopup("tracks")) {
        popupClosed("tracks");
        return;
    }
    popupBegun("tracks");
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * k, 6 * k));
    ImGui::TextDisabled("Tracks shown, top to bottom. Pick several for a multitrack view.");
    bool changed = false;
    if (ImGui::BeginTable("tr", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX)) {
        for (size_t t = 0; t < score_.tracks.size(); t++) {
            const Track& tr = score_.tracks[t];
            ImGui::PushID(int(t));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            auto it = std::find_if(view_.tracks.begin(), view_.tracks.end(), [&](const ViewTrack& v) { return v.track == int(t); });
            bool shown = it != view_.tracks.end();
            if (check("##show", &shown)) {
                if (shown) {
                    ViewTrack v;
                    v.track = int(t);
                    v.standard = tr.Percussion() || tr.Main().tuning.empty() || tr.Main().showStandard;
                    v.tab = !tr.Percussion() && !tr.Main().tuning.empty() && tr.Main().showTab;
                    if (!v.standard && !v.tab) v.tab = true;
                    // Keep the file's order.
                    auto at = std::find_if(view_.tracks.begin(), view_.tracks.end(), [&](const ViewTrack& x) { return x.track > int(t); });
                    view_.tracks.insert(at, v);
                } else if (view_.tracks.size() > 1) {
                    view_.tracks.erase(it);
                }
                changed = true;
            }
            ImGui::TableNextColumn();
            ImVec2 c = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(c.x + 5 * k, c.y + ImGui::GetFrameHeight() / 2), 4.5f * k, U32(trackColour(tr)));
            ImGui::Dummy(ImVec2(12 * k, ImGui::GetFrameHeight()));
            ImGui::SameLine();
            std::string name = tr.name.empty() ? "Track " + std::to_string(t + 1) : tr.name;
            if (ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_None, ImVec2(220 * k, ImGui::GetFrameHeight()))) {
                // Just this one.
                ViewTrack v;
                v.track = int(t);
                auto old = std::find_if(view_.tracks.begin(), view_.tracks.end(), [&](const ViewTrack& x) { return x.track == int(t); });
                if (old != view_.tracks.end()) v = *old;
                else {
                    v.standard = tr.Percussion() || tr.Main().tuning.empty() || tr.Main().showStandard;
                    v.tab = !tr.Percussion() && !tr.Main().tuning.empty() && tr.Main().showTab;
                    if (!v.standard && !v.tab) v.tab = true;
                }
                view_.tracks = {v};
                caret_.track = int(t);
                caret_.staff = 0;
                changed = true;
            }
            tooltip("Show only this track");
            ImGui::TableNextColumn();
            ImGui::TextColored(p.muted, "%s", tr.Percussion() ? "Drums" : instrumentName(tr.program));
            ImGui::TableNextColumn();
            if (shown && it != view_.tracks.end()) {
                bool stringed = !tr.Percussion() && !tr.Main().tuning.empty();
                ViewTrack& v = *it;
                ImGui::BeginDisabled(!stringed);
                if (pill("Notation", v.standard && stringed) && stringed) {
                    v.standard = !v.standard;
                    if (!v.standard && !v.tab) v.tab = true;
                    changed = true;
                }
                ImGui::SameLine();
                if (pill("Tab", v.tab && stringed) && stringed) {
                    v.tab = !v.tab;
                    if (!v.standard && !v.tab) v.standard = true;
                    changed = true;
                }
                ImGui::EndDisabled();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (ImGui::Button("Show all")) {
        std::vector<ViewTrack> all;
        for (size_t t = 0; t < score_.tracks.size(); t++) {
            auto it = std::find_if(view_.tracks.begin(), view_.tracks.end(), [&](const ViewTrack& v) { return v.track == int(t); });
            if (it != view_.tracks.end()) all.push_back(*it);
            else {
                const Track& tr = score_.tracks[t];
                ViewTrack v;
                v.track = int(t);
                v.standard = tr.Percussion() || tr.Main().tuning.empty();
                v.tab = !v.standard;
                all.push_back(v);
            }
        }
        view_.tracks = all;
        changed = true;
    }
    ImGui::PopStyleVar();
    if (changed) {
        layoutDirty_ = true;
        bool caretShown = false;
        for (const auto& v : view_.tracks) caretShown |= v.track == caret_.track;
        if (!caretShown) {
            caret_.track = view_.tracks[0].track;
            caret_.staff = 0;
        }
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::goToBar() {
    if (goToRequested_) {
        ImGui::OpenPopup("Go to bar");
        goToRequested_ = false;
        int now = std::clamp(loaded_ && !seq_.plays.empty() ? seq_.plays[size_t(std::max(0, seq_.PlayAt(player_.Position())))].bar + 1 : 1, 1,
                                std::max(1, score_.Bars()));
        std::snprintf(goToText_, sizeof goToText_, "%d", now);
        goToFocus_ = true;
    }
    const float k = scale_;
    popupFade("Go to bar");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * k, 14 * k));
    const bool open = ImGui::BeginPopupModal("Go to bar", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
    if (open) {
        popupBegun("Go to bar");
        ImGui::TextDisabled("Go to bar (1\xE2\x80\x93%d)", score_.Bars());
        ImGui::SetNextItemWidth(160 * k);
        if (goToFocus_) {
            ImGui::SetKeyboardFocusHere();
            goToFocus_ = false;
        }
        bool enter = ImGui::InputText("##bar", goToText_, sizeof goToText_,
                                      ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (enter && loaded_ && goToText_[0]) {
            int bar = std::clamp(std::atoi(goToText_), 1, score_.Bars()) - 1;
            seekTick(score_.masterBars[size_t(bar)].start);
            ensureVisible(bar, true);
            lastUserScroll_ = -10;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    if (open) ImGui::PopStyleVar();
    else popupClosed("Go to bar");
}

void App::openDialog() {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 size(std::min(660 * k, vp->Size.x - 40 * k), std::min(580 * k, vp->Size.y - 80 * k));
    popupFade("Open a tab");
    // It settles into place as it fades in.
    const float in = eased_[ImHashStr("Open a tab")];
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + (70 - 10 * (1 - in)) * k), ImGuiCond_Always, ImVec2(0.5f, 0));
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * k, 14 * k));
    if (!ImGui::BeginPopupModal("Open a tab", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::PopStyleVar();
        popupClosed("Open a tab");
        return;
    }
    ImGui::PopStyleVar();
    popupBegun("Open a tab");
    const float fade = ImGui::GetStyle().Alpha;
    ImDrawList* wdl = ImGui::GetWindowDrawList();
    // The search box: a magnifying glass, then what's typed, in one frame
    // with the accent round it.
    {
        ImVec2 at = ImGui::GetCursorScreenPos();
        const float bw = ImGui::GetContentRegionAvail().x, bh = ImGui::GetFontSize() + 20 * k;
        ImVec2 a(std::round(at.x), std::round(at.y)), b(std::round(at.x + bw), std::round(at.y + bh));
        if (state_.theme != Theme::Light) fx::Halo(wdl, a, b, 7 * k, U32(p.accent, 0.16f * fade));
        wdl->AddRectFilled(a, b, U32(p.frame, fade));
        wdl->AddRect(a, b, U32(p.accent, 0.7f * fade), 0, 0, 1);
        drawIcon(wdl, Icon::Search, ImVec2(std::round(a.x + 20 * k), std::round(a.y + bh / 2)), 7.5f * k, U32(p.muted, fade));
        ImGui::SetCursorScreenPos(ImVec2(a.x + 30 * k, a.y));
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        char buf[256];
        std::snprintf(buf, sizeof buf, "%s", query_.c_str());
        ImGui::SetNextItemWidth(bw - 34 * k);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8 * k, 10 * k));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
        if (ImGui::InputTextWithHint("##q", "Search your tabs: artist, song\xE2\x80\xA6", buf, sizeof buf)) {
            query_ = buf;
            openSel_ = 0;
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImGui::SetCursorScreenPos(ImVec2(at.x, b.y));
        ImGui::Dummy(ImVec2(0, 0));
    }
    // What to list: matches, best first; or recent files then everything.
    std::vector<const TabFile*> list;
    std::vector<TabFile> recent;
    if (query_.empty()) {
        for (const auto& r : state_.recent) {
            if (!fs::exists(fs::u8path(r))) continue;
            TabFile f;
            f.path = r;
            f.name = u8(fs::u8path(r).stem());
            f.folder = "Recent";
            recent.push_back(f);
        }
        for (const auto& f : recent) list.push_back(&f);
        for (const auto& f : files_) list.push_back(&f);
    } else {
        for (const auto& f : files_)
            if (Matches(f, query_)) list.push_back(&f);
        std::stable_sort(list.begin(), list.end(), [&](const TabFile* a, const TabFile* b) { return MatchScore(*a, query_) < MatchScore(*b, query_); });
    }
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) openSel_ = std::min(openSel_ + 1, int(list.size()) - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) openSel_ = std::max(openSel_ - 1, 0);
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) openSel_ = std::min(openSel_ + 10, int(list.size()) - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) openSel_ = std::max(openSel_ - 10, 0);
    std::string chosen;
    if ((ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) && openSel_ >= 0 && openSel_ < int(list.size()))
        chosen = list[size_t(openSel_)]->path;
    ImGui::Dummy(ImVec2(0, 4 * k));
    const float footH = ImGui::GetFrameHeightWithSpacing() + 8 * k;
    float listH = ImGui::GetContentRegionAvail().y - footH;
    ImGui::BeginChild("files", ImVec2(0, listH));
    if (!scanned_) ImGui::TextDisabled("Looking for tabs\xE2\x80\xA6");
    else if (list.empty())
        ImGui::TextDisabled("%s", !query_.empty() ? "Nothing matches." : plat_->Folders() ? "No tabs found in your library's folders: Folders\xE2\x80\xA6 below sets them." : "No tabs yet: Browse\xE2\x80\xA6 opens one.");
    const float rowH = 32 * k;
    ImGuiListClipper clip;
    clip.Begin(int(list.size()), rowH + ImGui::GetStyle().ItemSpacing.y);
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
            const TabFile& f = *list[size_t(i)];
            ImGui::PushID(i);
            ImVec2 at = ImGui::GetCursorScreenPos();
            const float rw = ImGui::GetContentRegionAvail().x;
            bool sel = i == openSel_;
            if (ImGui::InvisibleButton("##f", ImVec2(rw, rowH))) openSel_ = i;
            bool hov = ImGui::IsItemHovered();
            if (hov && ImGui::IsMouseDoubleClicked(0)) chosen = f.path;
            if (sel && (ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow) ||
                        ImGui::IsKeyPressed(ImGuiKey_PageDown) || ImGui::IsKeyPressed(ImGuiKey_PageUp)))
                ImGui::SetScrollHereY();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 b(at.x + rw, at.y + rowH);
            // The one chosen has a wash of the accent, strongest at the
            // left; the one under the pointer a plain lift.
            const float lit = ease(ImGui::GetItemID(), hov ? 1.0f : 0.0f, 24);
            if (sel) fx::HGradient(dl, at, b, U32(p.accent, 0.30f * fade), U32(p.accent, 0.07f * fade));
            else if (lit > 0) dl->AddRectFilled(at, b, U32(p.hover, 0.7f * lit * fade));
            const float ty = std::round(at.y + (rowH - ImGui::GetFontSize()) / 2);
            // The kind of file, as a small tag at the right; its folder before it.
            std::string ext = lowerExt(f.path).substr(1);
            for (char& ch : ext) ch = char(std::toupper(static_cast<unsigned char>(ch)));
            const float tagW = ImGui::CalcTextSize("GPX").x + 12 * k, tagX = std::round(b.x - tagW - 10 * k);
            ImVec2 ta(tagX, std::round(at.y + (rowH - ImGui::GetFontSize() - 4 * k) / 2)), tb(tagX + tagW, ta.y + ImGui::GetFontSize() + 4 * k);
            dl->AddRect(ta, tb, sel ? U32(p.accent, 0.7f * fade) : fx::Blend(U32(p.border, fade), U32(p.muted, fade), 0.35f * lit), 0, 0, 1);
            ImVec2 es = ImGui::CalcTextSize(ext.c_str());
            dl->AddText(ui_, 12 * k, ImVec2(std::round(tagX + (tagW - es.x * 12 / 15) / 2), std::round(ta.y + (tb.y - ta.y - 12 * k) / 2 - 1)), U32(sel ? p.text : p.muted, fade), ext.c_str());
            ImVec2 fsz = ImGui::CalcTextSize(f.folder.c_str());
            dl->AddText(ImVec2(tagX - fsz.x - 12 * k, ty), U32(f.folder == "Recent" ? p.accent : p.muted, (f.folder == "Recent" ? 0.85f : 0.9f) * fade), f.folder.c_str());
            ImVec4 clipName(at.x, at.y, tagX - fsz.x - 24 * k, b.y);
            dl->AddText(nullptr, 0, ImVec2(at.x + 12 * k, ty), U32(p.text, (sel || hov ? 1.0f : 0.9f) * fade), f.name.c_str(), nullptr, 0, &clipName);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    // The foot: a hairline, then browse, the count, the keys and cancel.
    {
        ImVec2 at = ImGui::GetCursorScreenPos();
        wdl->AddLine(ImVec2(at.x - 14 * k, at.y + 3 * k), ImVec2(at.x + ImGui::GetContentRegionAvail().x + 14 * k, at.y + 3 * k), U32(p.border, fade), 1);
        ImGui::Dummy(ImVec2(0, 8 * k - ImGui::GetStyle().ItemSpacing.y));
    }
    if (ImGui::Button("Browse\xE2\x80\xA6")) {
        std::string path;
        if (plat_->PickFile(path)) chosen = path;
    }
    bool folders = false;
    if (plat_->Folders()) {
        ImGui::SameLine();
        folders = ImGui::Button("Folders\xE2\x80\xA6");
        tooltip("The folders searched here: in Settings");
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%d tabs", int(files_.size()));
    {
        // What the keys do, if there's room for it.
        const float right = ImGui::GetWindowContentRegionMax().x - 80 * k - 16 * k;
        struct Hint {
            const char* keys;
            const char* what;
        };
        static const Hint hints[] = {{"\xE2\x86\x91 \xE2\x86\x93", "move"}, {"Enter", "open"}};
        float need = 0;
        for (const Hint& h : hints) need += keycaps(wdl, ImVec2(0, 0), h.keys, true) + 6 * k + ImGui::CalcTextSize(h.what).x + 14 * k;
        ImGui::SameLine();
        if (ImGui::GetCursorPosX() + 20 * k + need < right) {
            ImVec2 base = ImGui::GetWindowPos();
            float x = base.x + right - need + 14 * k, y = ImGui::GetCursorScreenPos().y + (ImGui::GetFrameHeight() - ImGui::GetFontSize() - 6 * k) / 2;
            for (const Hint& h : hints) {
                x += keycaps(wdl, ImVec2(x, y), h.keys) + 6 * k;
                wdl->AddText(ImVec2(x, y + 3 * k), U32(p.muted, fade), h.what);
                x += ImGui::CalcTextSize(h.what).x + 14 * k;
            }
        }
    }
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 80 * k);
    bool close = ImGui::Button("Cancel", ImVec2(80 * k, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (!chosen.empty()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        ImGui::PopStyleVar();
        Open(chosen);
        return;
    }
    if (folders) settingsRequested_ = true;
    if (close || folders) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::savePrompt() {
    const float k = scale_;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    popupFade("Save changes?");
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * k, 18 * k));
    if (!ImGui::BeginPopupModal("Save changes?", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PopStyleVar();
        popupClosed("Save changes?");
        return;
    }
    ImGui::PopStyleVar();
    popupBegun("Save changes?");
    const Palette& pal = PaletteOf(state_.theme);
    ImGui::PushFont(bold_);
    ImGui::TextColored(pal.accent, "Save changes?");
    ImGui::PopFont();
    ImGui::TextUnformatted("This tab has changes that aren't saved.");
    ImGui::TextDisabled("They'd be saved to %s", u8(fs::u8path(savePath()).filename()).c_str());
    ImGui::Dummy(ImVec2(0, 4 * k));
    auto proceed = [&] {
        After a = after_;
        after_ = After::Nothing;
        if (a == After::Quit) {
            SaveSettings();
            plat_->Quit();
        } else if (a == After::Open) {
            savedVersion_ = hist_.Version();  // let Open go ahead
            Open(afterPath_);
        }
    };
    ImGui::PushStyleColor(ImGuiCol_Button, U32(pal.accent, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, U32(pal.accent));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, U32(pal.accent));
    ImGui::PushStyleColor(ImGuiCol_Text, pal.accentText);
    bool saveClicked = ImGui::Button("Save", ImVec2(110 * k, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter);
    ImGui::PopStyleColor(4);
    if (saveClicked) {
        ImGui::CloseCurrentPopup();
        if (save()) proceed();
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't save", ImVec2(110 * k, 0))) {
        ImGui::CloseCurrentPopup();
        savedVersion_ = hist_.Version();
        proceed();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110 * k, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        after_ = After::Nothing;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::helpSheet() {
    const float k = scale_;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    popupFade("Keyboard");
    const float in = eased_[ImHashStr("Keyboard")];
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2 - 10 * (1 - in) * k), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    // In a small window it scrolls rather than run off the edges.
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(vp->Size.x - 16 * k, vp->Size.y - 16 * k));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24 * k, 20 * k));
    if (!ImGui::BeginPopupModal("Keyboard", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PopStyleVar();
        popupClosed("Keyboard");
        return;
    }
    ImGui::PopStyleVar();
    popupBegun("Keyboard");
    const Palette& p = PaletteOf(state_.theme);
    const float fade = ImGui::GetStyle().Alpha;
    ImGui::PushFont(title_);
    ImGui::TextUnformatted("Keyboard");
    ImGui::PopFont();
    // Which Shredline this is, quietly at the top right.
    {
        const char* ver = "Shredline " SHREDLINE_VERSION;
        const float vw = ImGui::CalcTextSize(ver).x;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - vw));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImVec4(p.muted.x, p.muted.y, p.muted.z, 0.9f), "%s", ver);
    }
    ImGui::Dummy(ImVec2(0, 4 * k));
    using Rows = std::initializer_list<std::pair<const char*, const char*>>;
    // Two columns of sections, each a key and what it does: one table, so
    // nothing stretches the window or clips a column. The keys are drawn
    // as caps.
    const float capH = ImGui::GetFontSize() + 6 * k, rowH = capH + 5 * k;
    auto column = [&](std::initializer_list<std::pair<const char*, Rows>> sections) {
        for (const auto& [title, rows] : sections) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushFont(bold_);
            ImGui::TextColored(p.accent, "%s", title);
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(1, 5 * k));
            for (const auto& [key, what] : rows) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImVec2 at = ImGui::GetCursorScreenPos();
                float w = keycaps(ImGui::GetWindowDrawList(), at, key);
                ImGui::Dummy(ImVec2(w + 10 * k, rowH));
                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3 * k);
                ImGui::TextColored(ImVec4(p.text.x, p.text.y, p.text.z, 0.8f), "%s", what);
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Dummy(ImVec2(1, 8 * k));
        }
    };
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * k, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4 * k, 0));
    const ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    ImVec2 colTop = ImGui::GetCursorScreenPos();
    if (ImGui::BeginTable("keysL", 2, flags)) {
        column({{"Playing", {{"Space", "play / pause"},
                             {"Home", "back to the start (of the selection)"},
                             {"Click", "play from there"},
                             {"Drag, Shift+click", "select bars and beats to loop"},
                             {"Double-click", "select the bar"},
                             {"Ctrl+L, F9", "loop on / off"},
                             {"Esc", "drop the selection"},
                             {"M, C", "metronome, count in"},
                             {"\xE2\x86\x90 \xE2\x86\x92", "a bar back / on"},
                             {"Alt+\xE2\x86\x90 \xE2\x86\x92", "move the loop back / on by its length"},
                             {"[ ]", "slower / faster (5%)"},
                             {"Ctrl+G", "go to a bar"}}},
                {"View", {{"Tab, Shift+Tab", "next / previous track"},
                          {"F3", "all tracks / one track"},
                          {"V", "pages / one long line"},
                          {"H", "highway: notes coming down the strings"},
                          {"Shift+H", "highway: lanes / fretboard / scroll"}, {"N", "highway: note names / frets"},
                          {"PgUp, PgDn, End", "scroll a screen, to the end"},
                          {"Ctrl+wheel, Ctrl+= / -", "zoom (Ctrl+0: 100%)"},
                          {"Ctrl+T", "theme: dark, OLED, light"},
                          {"Ctrl+O", "open a tab"}}}});
        ImGui::EndTable();
    }
    ImVec2 leftEnd = ImGui::GetItemRectMax();
    ImGui::SameLine(0, 44 * k);
    // A hairline between the columns.
    ImGui::GetWindowDrawList()->AddLine(ImVec2(std::round(leftEnd.x + 22 * k) + 0.5f, colTop.y), ImVec2(std::round(leftEnd.x + 22 * k) + 0.5f, leftEnd.y - 8 * k), U32(p.border, fade), 1);
    if (ImGui::BeginTable("keysR", 2, flags)) {
        column({{"Editing (E to start and stop)",
                 {{"\xE2\x86\x90 \xE2\x86\x92, Ctrl+\xE2\x86\x90 \xE2\x86\x92", "beat, bar"},
                  {"\xE2\x86\x91 \xE2\x86\x93, PgUp PgDn", "string, staff"},
                  {"0\xE2\x80\x93" "9", "fret (two digits quickly for 10+)"},
                  {"Alt+\xE2\x86\x91 \xE2\x86\x93", "move the note a string, same pitch"},
                  {"Del, R", "delete the note, make the beat a rest"},
                  {"+ / -", "shorter / longer"},
                  {". / /", "dotted / triplet"},
                  {"Ins, Shift+Del", "insert a rest / delete the beat"},
                  {"H S B V", "hammer-on, slide, bend, vibrato"},
                  {"P X O I", "palm mute, dead, ghost, let ring"},
                  {"L ;", "tie, accent"},
                  {"Ctrl+Z, Ctrl+Y", "undo, redo"},
                  {"Ctrl+S", "save as .gp"}}},
                {"Window", {{"F11", "full screen (Esc leaves it)"},
                            {"Ctrl+,", "settings: sound delay, library folders"}}}});
        ImGui::EndTable();
    }
    ImGui::PopStyleVar(2);
    if ((ImGui::Button("Close", ImVec2(100 * k, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_F1)) &&
        ImGui::GetFrameCount() != helpOpenedFrame_)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::toast() {
    double age = now_ - toastAt_;
    if (toast_.empty() || age > 4.5) return;
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    // It rises into place and fades in, and fades out at the end.
    const float in = fx::EaseOut(float(age / 0.22));
    float alpha = float(std::min(1.0, (4.5 - age) / 0.4)) * in;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 ts = ImGui::CalcTextSize(toast_.c_str());
    const float iconW = 26 * k;
    ImVec2 size(ts.x + iconW + 34 * k, ts.y + 20 * k);
    ImVec2 at(std::round(vp->Pos.x + (vp->Size.x - size.x) / 2), std::round(vp->Pos.y + vp->Size.y - size.y - (kStatusH + 22) * k + (1 - in) * 14 * k));
    ImVec2 b(at.x + size.x, at.y + size.y);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec4 tone = toastError_ ? p.warn : p.accent;
    fx::Shadow(dl, at, b, 24 * k, ShadowOf(state_.theme) * alpha);
    dl->AddRectFilled(at, b, U32(p.card, alpha));
    // A wash of its colour from the left, where its sign is.
    fx::HGradient(dl, at, ImVec2(at.x + size.x * 0.6f, b.y), U32(tone, 0.16f * alpha), U32(tone, 0));
    dl->AddRect(at, b, fx::Blend(U32(p.border, alpha), U32(tone, alpha), toastError_ ? 0.7f : 0.35f), 0, 0, 1);
    ImVec2 ic(std::round(at.x + 22 * k), std::round(at.y + size.y / 2));
    dl->AddCircleFilled(ic, 9 * k, U32(tone, 0.22f * alpha), 20);
    drawIcon(dl, toastError_ ? Icon::Warn : Icon::Tick, ic, 6 * k, U32(tone, alpha));
    dl->AddText(ImVec2(at.x + 18 * k + iconW, at.y + 10 * k), U32(p.text, alpha), toast_.c_str());
}

}  // namespace fw
