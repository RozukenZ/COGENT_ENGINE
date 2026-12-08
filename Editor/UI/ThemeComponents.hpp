#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "ThemeTokens.hpp"
#include "../../Core/Version.hpp"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>

// ============================================================================
// COGENT Engine v0.9.5-beta — Unified Design System & Component Kit
// Palette: Obsidian Black (#0B0C0E), Charcoal Gray (#14161A / #1C1F24),
//          Hairline Border (#2A2E35), Brushed Metallic Gold (#D4AF37 / #E5C76B)
// 100% Colors via SrgbToLinear() | Zero Raw ImGui Controls | Responsive Layout
// ============================================================================
namespace Cogent::UI {

namespace Colors  = Cogent::Editor::Theme::Colors;
namespace Metrics = Cogent::Editor::Theme::Metrics;
namespace Theme   = Cogent::Editor::Theme;

// Crisp Vector Icons merged from Windows Segoe Fluent Icons / Segoe MDL2 Assets (UTF-8 encoded PUA U+E700..U+F8FF)
namespace Icons {
    constexpr const char* Folder      = "\xEE\xA2\xB7"; // E8B7 Folder
    constexpr const char* FolderOpen  = "\xEE\xA0\xB8"; // E838 FolderOpen
    constexpr const char* Search      = "\xEE\x9C\xA1"; // E721 Search
    constexpr const char* Settings    = "\xEE\x9C\x93"; // E713 Settings
    constexpr const char* Plus        = "\xEE\x9C\x90"; // E710 Add
    constexpr const char* Close       = "\xEE\x9C\x91"; // E711 Cancel/Close
    constexpr const char* Check       = "\xEE\x9C\xBE"; // E73E CheckMark
    constexpr const char* Warning     = "\xEE\x9E\xBA"; // E7BA Warning
    constexpr const char* Error       = "\xEE\x9E\x83"; // E783 ErrorBadge
    constexpr const char* Play        = "\xEE\x9D\xA8"; // E768 Play
    constexpr const char* Pause       = "\xEE\x9D\xA9"; // E769 Pause
    constexpr const char* Stop        = "\xEE\x9C\x9A"; // E71A Stop
    constexpr const char* StepNext    = "\xEE\xA2\x93"; // E893 Next/Step
    constexpr const char* StepPrev    = "\xEE\xA2\x92"; // E892 Previous
    constexpr const char* Move        = "\xEE\x9D\x99"; // E759 Move/ResizeAll
    constexpr const char* Rotate      = "\xEE\x9E\xAD"; // E7AD Rotate
    constexpr const char* Scale       = "\xEE\x9D\x80"; // E740 FullScreen/Scale
    constexpr const char* Eye         = "\xEE\x9E\xB3"; // E7B3 RedEye/Visible
    constexpr const char* Lock        = "\xEE\x9C\xAE"; // E72E Lock
    constexpr const char* Unlock      = "\xEE\x9E\x85"; // E785 Unlock
    constexpr const char* Cube        = "\xEE\xBC\x98"; // EF18 3D/Cube
    constexpr const char* Globe       = "\xEE\x9D\xB4"; // E774 Globe/World
    constexpr const char* Person      = "\xEE\x9D\xBB"; // E77B Contact/Humanoid
    constexpr const char* Code        = "\xEE\xA5\x83"; // E943 Code
    constexpr const char* Graph       = "\xEE\xA7\x99"; // E9D9 Graph/AI
    constexpr const char* Audio       = "\xEE\x9D\xA7"; // E767 Volume/Audio
    constexpr const char* Sparkle     = "\xEE\xA5\x85"; // E945 Lightning/VFX
    constexpr const char* Layers      = "\xEE\xA0\x9E"; // E81E MapLayers
    constexpr const char* Book        = "\xEE\x9C\xB6"; // E736 Library/Learn
    constexpr const char* Store       = "\xEE\x9C\x99"; // E719 Shop/Marketplace
    constexpr const char* Template    = "\xEE\xA3\xB1"; // E8F1 Template/Grid
    constexpr const char* Save        = "\xEE\x9D\x8E"; // E74E Save
    constexpr const char* Refresh     = "\xEE\x9C\xAC"; // E72C Refresh
    constexpr const char* Filter      = "\xEE\x9C\x9C"; // E71C Filter
    constexpr const char* MenuDots    = "\xEE\x9C\x92"; // E712 More (...)
    constexpr const char* Camera      = "\xEE\x9C\xA2"; // E722 Camera
    constexpr const char* Light       = "\xEE\x9C\x86"; // E706 Brightness/Light
    constexpr const char* Command     = "\xEE\x9D\x96"; // E756 CommandPrompt
    constexpr const char* Build       = "\xEE\xA4\x8F"; // E90F Repair/Build
    constexpr const char* Trash       = "\xEE\x9D\x8D"; // E74D Delete
    constexpr const char* Pin         = "\xEE\x9C\x98"; // E718 Pin
    constexpr const char* Magnet      = "\xEE\xA0\x8A"; // E80A Snap/Grid
    constexpr const char* Wind        = "\xEE\xA7\xA9"; // E9E9 Wind/Flow
    constexpr const char* Water       = "\xEE\xAD\x82"; // EB42 Drop/Water
    constexpr const char* Terminal    = "\xEE\x9D\x96"; // E756 Terminal
} // namespace Icons

// ============================================================================
// STANDARDIZED BUTTONS
// ============================================================================
inline bool PrimaryButton(const char* label, const ImVec2& size = ImVec2(0.0f, 32.0f)) {
    return Theme::GoldCTAButton(label, size);
}

inline bool OutlineButton(const char* label, const ImVec2& size = ImVec2(0.0f, 32.0f), bool active = false) {
    return Theme::GoldOutlineButton(label, size, active);
}

inline bool SecondaryButton(const char* label, const ImVec2& size = ImVec2(0.0f, 32.0f)) {
    return Theme::SecondaryButton(label, size);
}

inline bool DangerButton(const char* label, const ImVec2& size = ImVec2(0.0f, 32.0f)) {
    ImGui::PushStyleColor(ImGuiCol_Button, Colors::DangerSubtle);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::Hex(0xE74C3C, 0.34f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::Danger);
    ImGui::PushStyleColor(ImGuiCol_Border, Colors::Danger);
    ImGui::PushStyleColor(ImGuiCol_Text, Colors::TextPrimary);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Metrics::RadiusSmall);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
    return pressed;
}

inline bool ToggleSwitch(const char* id, bool* v) {
    return Theme::GoldToggleSwitch(id, v);
}

inline bool GoldSliderFloat(const char* id, float* v, float vmin, float vmax, const char* fmt = "%.2f") {
    ImGui::SetNextItemWidth(-FLT_MIN);
    return Theme::GoldSliderFloat(id, v, vmin, vmax, fmt);
}

inline bool GoldSliderInt(const char* id, int* v, int vmin, int vmax, const char* fmt = "%d") {
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, Colors::SurfaceL2);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Colors::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, Colors::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, Colors::GoldPrimary);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, Colors::GoldHover);
    ImGui::PushStyleColor(ImGuiCol_Border, Colors::BorderDefault);
    bool changed = ImGui::SliderInt("##islider", v, vmin, vmax, fmt);
    ImVec2 rMin = ImGui::GetItemRectMin();
    ImVec2 rMax = ImGui::GetItemRectMax();
    float t = (vmax > vmin) ? std::clamp(static_cast<float>(*v - vmin) / static_cast<float>(vmax - vmin), 0.0f, 1.0f) : 0.0f;
    float fillX = rMin.x + 2.0f + (rMax.x - rMin.x - 4.0f) * t;
    if (fillX > rMin.x + 3.0f) {
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(rMin.x + 2.0f, rMax.y - 3.0f), ImVec2(fillX, rMax.y - 1.0f),
            Colors::ToU32(Colors::GoldPrimary), 1.0f);
    }
    ImGui::PopStyleColor(6);
    ImGui::PopID();
    return changed;
}

// ============================================================================
// RESPONSIVE 2-COLUMN PROPERTY TABLE (38% Label / 62% Control, ZERO H-SCROLL!)
// ============================================================================
inline bool BeginPropertyTable(const char* id) {
    ImGuiTableFlags flags = ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_NoBordersInBody;
    if (!ImGui::BeginTable(id, 2, flags)) return false;
    ImGui::TableSetupColumn("Label",   ImGuiTableColumnFlags_WidthStretch, 0.38f);
    ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthStretch, 0.62f);
    return true;
}

inline void PropertyRow(const char* label) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Colors::TextSecondary, "%s", label);
    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

inline void EndPropertyTable() {
    ImGui::EndTable();
}

// ============================================================================
// UNIFIED COMPONENT CARD (Inspector Template #4)
// ============================================================================
inline bool ComponentCardBegin(const char* id, const char* icon, const char* title,
                               bool* enabledToggle = nullptr, bool* outMenuClicked = nullptr,
                               bool defaultOpen = true) {
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Colors::SurfaceL1);
    ImGui::PushStyleColor(ImGuiCol_Border, Colors::BorderDefault);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, Metrics::RadiusCard);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));

    ImGui::BeginChild("##Card", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImGuiStorage* st = ImGui::GetStateStorage();
    ImGuiID openKey = ImGui::GetID("##CardOpen");
    bool isOpen = st->GetBool(openKey, defaultOpen);

    // Header row
    ImVec2 hdrStart = ImGui::GetCursorScreenPos();
    float hdrW = ImGui::GetContentRegionAvail().x;
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::GoldSubtle);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));

    float rightControlsW = (enabledToggle ? 42.0f : 0.0f) + (outMenuClicked ? 26.0f : 0.0f);
    char hdrLbl[128];
    snprintf(hdrLbl, sizeof(hdrLbl), "%s  %s  %s", isOpen ? "v" : ">", icon ? icon : "", title);
    if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
    if (ImGui::Button(hdrLbl, ImVec2(std::max(40.0f, hdrW - rightControlsW - 4.0f), 22.0f))) {
        isOpen = !isOpen;
        st->SetBool(openKey, isOpen);
    }
    if (Theme::GetFonts().semibold) ImGui::PopFont();
    ImGui::PopStyleColor(4);

    if (enabledToggle) {
        ImGui::SameLine(hdrW - rightControlsW + 4.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
        ToggleSwitch("##CompEn", enabledToggle);
    }
    if (outMenuClicked) {
        ImGui::SameLine(hdrW - 22.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::HoverNeutral);
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
        *outMenuClicked = ImGui::Button(Icons::MenuDots, ImVec2(22.0f, 22.0f));
        ImGui::PopStyleColor(3);
    }

    // Subtle hairline divider below card header when open
    if (isOpen) {
        ImVec2 divPos = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(
            ImVec2(hdrStart.x, divPos.y + 2.0f),
            ImVec2(hdrStart.x + hdrW, divPos.y + 2.0f),
            Colors::ToU32(Colors::BorderSubtle), 1.0f);
        ImGui::Dummy(ImVec2(0.0f, 5.0f));
    }
    return isOpen;
}

inline void ComponentCardEnd() {
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    ImGui::PopID();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
}

// ============================================================================
// PRESET CHIP, TELEMETRY CARD & SPARKLINE (Studio Template #7)
// ============================================================================
inline bool PresetChip(const char* label, bool active) {
    ImGui::PushStyleColor(ImGuiCol_Button, active ? Colors::GoldSubtle : Colors::SurfaceL2);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::GoldTintStrong);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::GoldGlow);
    ImGui::PushStyleColor(ImGuiCol_Border, active ? Colors::GoldPrimary : Colors::BorderDefault);
    ImGui::PushStyleColor(ImGuiCol_Text, active ? Colors::GoldHover : Colors::TextSecondary);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Metrics::RadiusSmall);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, active ? 1.2f : 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 4.0f));
    bool clicked = ImGui::Button(label);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(5);
    return clicked;
}

inline void DrawSparkline(const float* values, int count, float minVal, float maxVal,
                          const ImVec2& size = ImVec2(-1.0f, 36.0f),
                          ImVec4 lineColor = Colors::GoldPrimary) {
    if (!values || count < 2) return;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float w = (size.x <= 0.0f) ? avail.x : size.x;
    float h = (size.y <= 0.0f) ? 36.0f : size.y;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 p1(p0.x + w, p0.y + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(p0, p1, Colors::ToU32(Colors::BgCanvas), 4.0f);
    dl->AddRect(p0, p1, Colors::ToU32(Colors::BorderSubtle), 4.0f);

    float span = std::max(1e-4f, maxVal - minVal);
    ImU32 colLine = Colors::ToU32(lineColor);
    ImU32 colFill = Colors::ToU32(ImVec4(lineColor.x, lineColor.y, lineColor.z, 0.18f));

    for (int i = 0; i + 1 < count; ++i) {
        float t0 = static_cast<float>(i) / static_cast<float>(count - 1);
        float t1 = static_cast<float>(i + 1) / static_cast<float>(count - 1);
        float n0 = std::clamp((values[i] - minVal) / span, 0.0f, 1.0f);
        float n1 = std::clamp((values[i + 1] - minVal) / span, 0.0f, 1.0f);
        ImVec2 a(p0.x + 3.0f + t0 * (w - 6.0f), p1.y - 3.0f - n0 * (h - 6.0f));
        ImVec2 b(p0.x + 3.0f + t1 * (w - 6.0f), p1.y - 3.0f - n1 * (h - 6.0f));
        dl->AddQuadFilled(a, b, ImVec2(b.x, p1.y - 2.0f), ImVec2(a.x, p1.y - 2.0f), colFill);
        dl->AddLine(a, b, colLine, 1.5f);
    }
    ImGui::Dummy(ImVec2(w, h));
}

inline void DrawBadge(const char* text, const ImVec4& accentCol) {
    ImVec2 ts = ImGui::CalcTextSize(text);
    ImVec2 pad(7.0f, 2.5f);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 p1(p0.x + ts.x + pad.x * 2.0f, p0.y + ts.y + pad.y * 2.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, Colors::ToU32(ImVec4(accentCol.x, accentCol.y, accentCol.z, 0.16f)), 4.0f);
    dl->AddRect(p0, p1, Colors::ToU32(accentCol), 4.0f, 0, 1.0f);
    dl->AddText(ImVec2(p0.x + pad.x, p0.y + pad.y), Colors::ToU32(accentCol), text);
    ImGui::Dummy(ImVec2(p1.x - p0.x, p1.y - p0.y));
}

// ============================================================================
// STICKY FOOTER SCROLL BODY (Guaranteed ZERO overlap with bottom CTA!)
// ============================================================================
inline void BeginStickyScrollBody(const char* id, float footerHeight = 46.0f) {
    float availY = std::max(40.0f, ImGui::GetContentRegionAvail().y - footerHeight);
    ImGui::BeginChild(id, ImVec2(0.0f, availY), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
}

inline void EndStickyScrollBodyAndBeginFooter() {
    ImGui::EndChild();
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
}

// ============================================================================
// WORKSPACE MODE TAB BUTTON (Top Bar — Hairline Gold Bottom Underline)
// ============================================================================
inline bool WorkspaceModeTab(const char* icon, const char* label, bool active) {
    char buf[96];
    if (icon && icon[0]) snprintf(buf, sizeof(buf), "%s  %s", icon, label);
    else snprintf(buf, sizeof(buf), "%s", label);

    ImGui::PushStyleColor(ImGuiCol_Button, active ? Colors::GoldSubtle : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::GoldTintStrong);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, active ? Colors::GoldHover : Colors::TextSecondary);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 4.0f));

    if (active && Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
    bool clicked = ImGui::Button(buf);
    if (active && Theme::GetFonts().semibold) ImGui::PopFont();

    if (active) {
        ImVec2 rMin = ImGui::GetItemRectMin();
        ImVec2 rMax = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddLine(
            ImVec2(rMin.x + 2.0f, rMax.y + 1.0f),
            ImVec2(rMax.x - 2.0f, rMax.y + 1.0f),
            Colors::ToU32(Colors::GoldPrimary), 2.0f);
    }

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
    return clicked;
}

// ============================================================================
// CLAMPED & CENTERED MODAL HELPER (Max 88% of WorkSize + Dark Backdrop!)
// ============================================================================
inline bool ModalBegin(const char* id, const char* title, bool* pOpen, float prefW, float prefH) {
    if (!pOpen || !*pOpen) return false;
    ImGuiViewport* vp = ImGui::GetMainViewport();

    // Backdrop Dimmer
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Colors::BackdropDim);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    char dimId[96];
    snprintf(dimId, sizeof(dimId), "##Dim_%s", id);
    ImGui::Begin(dimId, nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    float maxW = std::max(440.0f, vp->WorkSize.x * 0.88f);
    float maxH = std::max(280.0f, vp->WorkSize.y * 0.88f);
    float w = std::clamp(prefW, 420.0f, maxW);
    float h = std::clamp(prefH, 260.0f, maxH);

    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(420.0f, 260.0f), ImVec2(maxW, maxH));

    ImGui::PushStyleColor(ImGuiCol_WindowBg, Colors::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, Colors::GoldBorderSoft);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Metrics::RadiusModal);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.2f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 14.0f));

    bool open = ImGui::Begin(id, pOpen,
                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking |
                             ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (open) {
        // Hairline Gold top accent + Title + Close button
        ImVec2 wPos = ImGui::GetWindowPos();
        ImVec2 wSz  = ImGui::GetWindowSize();
        Theme::DrawHairlineGoldTop(ImGui::GetWindowDrawList(), wPos, ImVec2(wPos.x + wSz.x, wPos.y + wSz.y), 1.5f);

        if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
        ImGui::TextColored(Colors::TextPrimary, "%s", title);
        if (Theme::GetFonts().heading) ImGui::PopFont();

        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 26.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::HoverNeutral);
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
        if (ImGui::Button(Icons::Close, ImVec2(26.0f, 24.0f))) {
            *pOpen = false;
        }
        ImGui::PopStyleColor(3);
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
    }
    return open;
}

inline void ModalEnd() {
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

// ============================================================================
// UNIFIED 5-LAYER STUDIO ANATOMY KIT (Template #7 — Ref #7)
// Layer 1: StudioHeader
// Layer 2: StudioPresetStrip (Auto-wrapping responsive chips — 0 H-scroll!)
// Layer 3: StudioTelemetryCard (3 metrics left + live gold sparkline right)
// Layer 4: StudioGroupBegin/End (Collapsible parameter cards inside StickyScrollBody)
// Layer 5: StudioStickyFooterCTA (Pinned full-width Metallic Gold CTA)
// ============================================================================
inline void PushSparklineSample(float* ring, int count, float value) {
    if (!ring || count < 2) return;
    for (int i = 0; i + 1 < count; ++i) ring[i] = ring[i + 1];
    ring[count - 1] = value;
}

// [OLD CODE] inline void StudioHeader(const char* icon, const char* title, const char* versionTag = "v0.9.5-beta") {
inline void StudioHeader(const char* icon, const char* title, const char* versionTag = COGENT_VERSION_TAG) {
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float startX = ImGui::GetCursorPosX();
    float w = ImGui::GetContentRegionAvail().x;
    float iconW = 0.0f;

    ImGui::PushStyleColor(ImGuiCol_Text, Colors::GoldPrimary);
    if (icon && icon[0]) {
        iconW = ImGui::CalcTextSize(icon).x + 8.0f;
        ImGui::TextUnformatted(icon);
        ImGui::SameLine(0.0f, 8.0f);
    }
    ImGui::PopStyleColor();

    float titleW = 0.0f;
    if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
    titleW = ImGui::CalcTextSize(title).x;
    ImGui::TextColored(Colors::TextPrimary, "%s", title);
    if (Theme::GetFonts().heading) ImGui::PopFont();

    /* [OLD CODE - Used GetCursorPosX() after line wrap, causing versionTag to overlap narrow Studio headers]
    if (versionTag && versionTag[0]) {
        ImVec2 vtSz = ImGui::CalcTextSize(versionTag);
        if (w > 180.0f) {
            ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 6.0f, ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - vtSz.x - 2.0f));
            ImGui::TextColored(Colors::TextMuted, "%s", versionTag);
        }
    }
    */
    // [FIX-37] Only draw right-aligned version badge when guaranteed non-overlapping space exists
    if (versionTag && versionTag[0]) {
        ImVec2 vtSz = ImGui::CalcTextSize(versionTag);
        float minRequiredW = iconW + titleW + vtSz.x + 14.0f;
        if (w >= minRequiredW) {
            ImGui::SameLine(startX + w - vtSz.x - 2.0f);
            ImGui::TextColored(Colors::TextMuted, "%s", versionTag);
        }
    }
    ImVec2 pEnd = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(
        ImVec2(p0.x, pEnd.y + 2.0f), ImVec2(p0.x + w, pEnd.y + 2.0f),
        Colors::ToU32(Colors::BorderDefault), 1.0f);
    ImGui::Dummy(ImVec2(0.0f, 5.0f));
}

inline int StudioPresetStrip(const char* headerLabel, const char* const* presets, int count, int activeIdx) {
    int clickedIdx = -1;
    if (headerLabel && headerLabel[0]) {
        if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
        ImGui::TextColored(Colors::TextMuted, "%s", headerLabel);
        if (Theme::GetFonts().caption) ImGui::PopFont();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
    }
    float maxRight = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(5.0f, 5.0f));
    for (int i = 0; i < count; ++i) {
        ImGui::PushID(i);
        if (i > 0) {
            float nextW = ImGui::CalcTextSize(presets[i]).x + 22.0f;
            float curRight = ImGui::GetItemRectMax().x;
            if (curRight + 5.0f + nextW <= maxRight) {
                ImGui::SameLine();
            }
        }
        if (PresetChip(presets[i], i == activeIdx)) {
            clickedIdx = i;
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0.0f, 5.0f));
    return clickedIdx;
}

inline void StudioTelemetryCard(
    const char* id,
    const char* k1, const char* v1,
    const char* k2, const char* v2,
    const char* k3, const char* v3,
    const float* sparkData, int sparkCount, float sparkMin, float sparkMax,
    ImVec4 sparkColor = Colors::GoldPrimary)
{
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Colors::SurfaceL1);
    ImGui::PushStyleColor(ImGuiCol_Border, Colors::BorderDefault);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, Metrics::RadiusCard);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));

    ImGui::BeginChild("##TelCard", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    float availW = ImGui::GetContentRegionAvail().x;
    bool sideBySide = (availW >= 225.0f);

    if (sideBySide) {
        if (ImGui::BeginTable("##TelTbl", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX)) {
            ImGui::TableSetupColumn("Metrics", ImGuiTableColumnFlags_WidthStretch, 0.52f);
            ImGui::TableSetupColumn("Spark",   ImGuiTableColumnFlags_WidthStretch, 0.48f);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            auto metricRow = [](const char* k, const char* v, const ImVec4& vCol) {
                ImGui::TextColored(Colors::TextMuted, "%s", k);
                ImGui::SameLine(56.0f);
                if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
                ImGui::TextColored(vCol, "%s", v);
                if (Theme::GetFonts().mono) ImGui::PopFont();
            };
            metricRow(k1, v1, Colors::TextPrimary);
            metricRow(k2, v2, Colors::GoldHover);
            metricRow(k3, v3, Colors::TextSecondary);

            ImGui::TableSetColumnIndex(1);
            if (sparkData && sparkCount >= 2) {
                DrawSparkline(sparkData, sparkCount, sparkMin, sparkMax, ImVec2(-1.0f, 52.0f), sparkColor);
            }
            ImGui::EndTable();
        }
    } else {
        ImGui::TextColored(Colors::TextMuted, "%s %s", k1, v1);
        ImGui::TextColored(Colors::GoldHover, "%s %s", k2, v2);
        ImGui::TextColored(Colors::TextSecondary, "%s %s", k3, v3);
        if (sparkData && sparkCount >= 2) {
            DrawSparkline(sparkData, sparkCount, sparkMin, sparkMax, ImVec2(-1.0f, 36.0f), sparkColor);
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    ImGui::PopID();
    ImGui::Dummy(ImVec2(0.0f, 6.0f));
}

inline bool StudioGroupBegin(const char* id, const char* title, bool defaultOpen = true) {
    return ComponentCardBegin(id, nullptr, title, nullptr, nullptr, defaultOpen);
}

inline void StudioGroupEnd() {
    ComponentCardEnd();
}

inline bool StudioStickyFooterCTA(const char* label) {
    return PrimaryButton(label, ImVec2(-FLT_MIN, 34.0f));
}

} // namespace Cogent::UI
