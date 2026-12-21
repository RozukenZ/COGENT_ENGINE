#pragma once

// [OLD BUG] Plain "imgui.h" failed in test_editor_ui target when Vendor/imgui wasn't on include path:
// #include "imgui.h"
// #include "imgui_internal.h"
#include "../../Vendor/imgui/imgui.h"
#include "../../Vendor/imgui/imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

namespace Cogent::Editor::Theme {

// ============================================================================
// DESIGN SYSTEM TOKENS — OBSIDIAN BLACK, CHARCOAL GRAY & HAIRLINE METALLIC GOLD
// ============================================================================
namespace Colors {
    // [OLD BUG] Passed raw sRGB hex floats straight into VK_FORMAT_B8G8B8A8_SRGB swapchain,
    // causing hardware sRGB encoding to lift #0B0C0E Obsidian Black into washed-out mid-grey (#3D4045):
    // constexpr ImVec4 Hex(unsigned int rgb, float a = 1.0f) {
    //     return ImVec4(
    //         static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
    //         static_cast<float>((rgb >> 8)  & 0xFF) / 255.0f,
    //         static_cast<float>( rgb        & 0xFF) / 255.0f,
    //         a
    //     );
    // }
    // Exact sRGB -> Linear conversion so Vulkan SRGB swapchain outputs pixel-exact #0B0C0E / #14161A / #D4AF37!
    constexpr float SrgbToLinear(float c) {
        return (c <= 0.04045f) ? (c / 12.92f) : (((c + 0.055f) / 1.055f) * ((c + 0.055f) / 1.055f) * (((c + 0.055f) / 1.055f) * 0.25f + 0.75f));
    }
    constexpr ImVec4 Hex(unsigned int rgb, float a = 1.0f) {
        return ImVec4(
            SrgbToLinear(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f),
            SrgbToLinear(static_cast<float>((rgb >> 8)  & 0xFF) / 255.0f),
            SrgbToLinear(static_cast<float>( rgb        & 0xFF) / 255.0f),
            a
        );
    }
    constexpr ImVec4 RgbLinear(float r, float g, float b, float a = 1.0f) {
        return ImVec4(SrgbToLinear(r), SrgbToLinear(g), SrgbToLinear(b), a);
    }

    inline ImU32 ToU32(const ImVec4& c) {
        return ImGui::ColorConvertFloat4ToU32(c);
    }

    // Core Surfaces
    constexpr ImVec4 BgCanvas       = Hex(0x0B0C0E, 1.00f); // Deep Matte Obsidian Black
    constexpr ImVec4 SurfaceL1      = Hex(0x14161A, 1.00f); // Dark Charcoal (Panels / Sidebar)
    constexpr ImVec4 SurfaceL2      = Hex(0x1C1F24, 1.00f); // Elevated Slate Gray (Cards / Inputs)
    constexpr ImVec4 ModalBg        = Hex(0x16181D, 1.00f); // Pop-up Modals / Nodes
    constexpr ImVec4 HoverNeutral   = Hex(0x252930, 1.00f); // Hover / Active Neutral Surface
    constexpr ImVec4 HeaderBg       = Hex(0x111317, 1.00f); // MenuBar / TitleBar / Tab Strip

    // Hairline Borders & Canvas Grid
    constexpr ImVec4 BorderDefault  = Hex(0x2A2E35, 1.00f); // 1px Hairline Border
    constexpr ImVec4 BorderSubtle   = Hex(0x1E2128, 1.00f); // Subtle inner divider
    constexpr ImVec4 GridDot        = Hex(0x1F2329, 1.00f); // Blueprint Canvas Dot Grid
    constexpr ImVec4 BackdropDim    = ImVec4(0.02f, 0.024f, 0.03f, 0.74f);

    // Metallic Gold Accent (Gold Line Rule — High-Priority Elements Only)
    constexpr ImVec4 GoldPrimary    = Hex(0xD4AF37, 1.00f); // Brushed Metallic Gold
    constexpr ImVec4 GoldHover      = Hex(0xE5C76B, 1.00f); // Warm Bright Gold Hover
    constexpr ImVec4 GoldPressed    = Hex(0xB39026, 1.00f); // Deep Burnished Gold
    constexpr ImVec4 GoldSubtle     = Hex(0xD4AF37, 0.12f); // Subtle Gold Tint
    constexpr ImVec4 GoldTintStrong = Hex(0xD4AF37, 0.22f); // Active Row / Card Tint
    constexpr ImVec4 GoldBorderSoft = Hex(0xD4AF37, 0.55f); // Soft Hairline Gold Border
    constexpr ImVec4 GoldGlow       = Hex(0xD4AF37, 0.30f); // Glow Halo

    // Typography
    constexpr ImVec4 TextPrimary    = Hex(0xF0F2F5, 1.00f);
    constexpr ImVec4 TextSecondary  = Hex(0x8B929E, 1.00f);
    constexpr ImVec4 TextMuted      = Hex(0x5C626E, 1.00f);
    constexpr ImVec4 TextOnGold     = Hex(0x0B0C0E, 1.00f);

    // Semantic Status (100% SrgbToLinear — Exact Obsidian + Gold Reference Spec!)
    constexpr ImVec4 Success        = Hex(0x2ECC71, 1.00f); // Emerald Active / Running / Success
    constexpr ImVec4 Warning        = Hex(0xF1C40F, 1.00f); // Amber / Breakpoint / Paused
    constexpr ImVec4 Danger         = Hex(0xE74C3C, 1.00f); // Crimson / Error / Failed
    constexpr ImVec4 InfoCyan       = Hex(0x38BDF8, 1.00f); // Desaturated Telemetry Cyan
    constexpr ImVec4 SuccessSubtle  = Hex(0x2ECC71, 0.16f);
    constexpr ImVec4 WarningSubtle  = Hex(0xF1C40F, 0.16f);
    constexpr ImVec4 DangerSubtle   = Hex(0xE74C3C, 0.16f);

    // Blueprint Graph Wire & Pin Palette
    constexpr ImVec4 WireExec       = Hex(0xD4AF37, 1.00f); // Execution Flow (Warm Gold)
    constexpr ImVec4 WireData       = Hex(0x9AA3B2, 1.00f); // Default Data Wire (Brushed Silver)
    constexpr ImVec4 WireFloat      = Hex(0x7DA8C9, 1.00f); // Desaturated Steel Blue
    constexpr ImVec4 WireVec3       = Hex(0xA693C9, 1.00f); // Desaturated Violet
    constexpr ImVec4 WireBool       = Hex(0xC97A7A, 1.00f); // Desaturated Crimson
    constexpr ImVec4 WireString     = Hex(0x82BFA3, 1.00f); // Desaturated Sage
    constexpr ImVec4 NodeEventHdr   = Hex(0x5C2A2A, 0.55f); // Subtle Event Strip Tint
    constexpr ImVec4 NodeFlowHdr    = Hex(0x282C34, 0.90f); // Subtle Logic Strip Tint
    constexpr ImVec4 NodeActionHdr  = Hex(0x3D341E, 0.75f); // Subtle Action Gold Tint
} // namespace Colors

namespace Metrics {
    constexpr float HairlineBorder   = 1.0f;
    constexpr float GoldAccentWidth  = 1.5f;
    constexpr float SidebarGoldBar   = 2.5f;
    constexpr float RadiusSmall      = 4.0f;
    constexpr float RadiusCard       = 6.0f;
    constexpr float RadiusModal      = 8.0f;
    constexpr float PaddingCompact   = 6.0f;
    constexpr float PaddingPanel     = 10.0f;
    constexpr float PaddingModal     = 18.0f;
} // namespace Metrics

struct TypographyPaths {
    std::string regularPath;
    std::string semiboldPath;
    std::string boldPath;
    std::string monoPath;
    std::string iconPath;
};

inline TypographyPaths ResolveTypographyPaths() {
    namespace fs = std::filesystem;
    TypographyPaths tp{};
    const char* regularCandidates[] = {
        "Assets/Fonts/Inter-Regular.ttf",
        "C:/Windows/Fonts/SegUIVar.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf"
    };
    const char* semiboldCandidates[] = {
        "Assets/Fonts/Inter-SemiBold.ttf",
        "C:/Windows/Fonts/seguisb.ttf",
        "C:/Windows/Fonts/SegUIVar.ttf",
        "C:/Windows/Fonts/segoeuib.ttf"
    };
    const char* boldCandidates[] = {
        "Assets/Fonts/Inter-Bold.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/seguisb.ttf",
        "C:/Windows/Fonts/arialbd.ttf"
    };
    const char* monoCandidates[] = {
        "Assets/Fonts/JetBrainsMono-Regular.ttf",
        "C:/Windows/Fonts/CascadiaMono.ttf",
        "C:/Windows/Fonts/CascadiaCode.ttf",
        "C:/Windows/Fonts/consola.ttf",
        "C:/Windows/Fonts/lucon.ttf"
    };
    const char* iconCandidates[] = {
        "C:/Windows/Fonts/SegoeIcons.ttf",
        "C:/Windows/Fonts/segmdl2.ttf"
    };
    for (const char* p : regularCandidates)  { if (fs::exists(p)) { tp.regularPath  = p; break; } }
    for (const char* p : semiboldCandidates) { if (fs::exists(p)) { tp.semiboldPath = p; break; } }
    for (const char* p : boldCandidates)     { if (fs::exists(p)) { tp.boldPath     = p; break; } }
    for (const char* p : monoCandidates)     { if (fs::exists(p)) { tp.monoPath     = p; break; } }
    for (const char* p : iconCandidates)     { if (fs::exists(p)) { tp.iconPath     = p; break; } }
    return tp;
}

struct EditorFonts {
    ImFont* regular  = nullptr; // 15.5px Segoe UI Variable / Inter Regular (default UI)
    // [OLD BUG] Named "small" which collided with Windows SDK rpcndr.h macro (#define small char):
    // ImFont* small = nullptr;
    ImFont* caption  = nullptr; // 13.0px Segoe UI Variable (compact inspector/captions)
    ImFont* semibold = nullptr; // 15.5px True Segoe UI Semibold / Inter SemiBold (labels/tabs/buttons)
    ImFont* heading  = nullptr; // 19.5px Segoe UI Bold / Inter Bold (modal/section headers)
    ImFont* display  = nullptr; // 26.0px Segoe UI Bold / Inter Bold (hero banner / loading)
    ImFont* mono     = nullptr; // 14.0px Cascadia Mono / JetBrains Mono (console/telemetry/code)

    // [FIX-100] Live Typography Telemetry
    TypographyPaths loadedPaths{};
    int             oversampleH         = 3;
    int             oversampleV         = 2;
    int             loadedTrueTypeSlots = 0;
};

inline EditorFonts& GetFonts() {
    static EditorFonts fonts;
    return fonts;
}

inline void LoadEditorFonts(ImGuiIO& io) {
    auto& f = GetFonts();
    /* [OLD CODE - Loaded legacy segoeui.ttf + segoeuib.ttf for semibold + consola.ttf at OversampleH=2]
    const char* regularCandidates[] = { "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf" };
    const char* boldCandidates[]    = { "C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/seguisb.ttf", "C:/Windows/Fonts/arialbd.ttf" };
    const char* monoCandidates[]    = { "C:/Windows/Fonts/consola.ttf", "C:/Windows/Fonts/lucon.ttf" };
    */
    // [FIX-100] Modern Windows 11 Typography Stack: SegUIVar (Regular/Caption) + True SemiBold (seguisb) + Bold (segoeuib) + Cascadia Mono, Oversample 3x2!
    const TypographyPaths tp = ResolveTypographyPaths();
    f.loadedPaths         = tp;
    f.oversampleH         = 3;
    f.oversampleV         = 2;
    f.loadedTrueTypeSlots = 0;

    static const ImWchar kIconRanges[] = { 0xE700, 0xF8FF, 0 };
    auto mergeIcons = [&](float iconPx) {
        if (tp.iconPath.empty()) return;
        ImFontConfig icfg;
        icfg.MergeMode          = true;
        icfg.PixelSnapH         = true;
        icfg.OversampleH        = 3;
        icfg.OversampleV        = 2;
        icfg.RasterizerMultiply = 1.05f;
        icfg.GlyphMinAdvanceX   = iconPx;
        icfg.GlyphOffset        = ImVec2(0.0f, 1.0f);
        io.Fonts->AddFontFromFileTTF(tp.iconPath.c_str(), iconPx, &icfg, kIconRanges);
    };

    ImFontConfig cfgBody;
    cfgBody.OversampleH        = 3;
    cfgBody.OversampleV        = 2;
    cfgBody.PixelSnapH         = true;
    cfgBody.RasterizerMultiply = 1.06f;
    cfgBody.GlyphExtraAdvanceX = 0.15f;

    ImFontConfig cfgHeading = cfgBody;
    cfgHeading.RasterizerMultiply = 1.04f;
    cfgHeading.GlyphExtraAdvanceX = 0.10f;

    ImFontConfig cfgMono = cfgBody;
    cfgMono.RasterizerMultiply = 1.05f;
    cfgMono.GlyphExtraAdvanceX = 0.0f;

    if (!tp.regularPath.empty()) {
        f.regular = io.Fonts->AddFontFromFileTTF(tp.regularPath.c_str(), 15.5f, &cfgBody);
        mergeIcons(14.5f);
        f.caption = io.Fonts->AddFontFromFileTTF(tp.regularPath.c_str(), 13.0f, &cfgBody);
        mergeIcons(12.0f);
        if (f.regular) ++f.loadedTrueTypeSlots;
        if (f.caption) ++f.loadedTrueTypeSlots;
    } else {
        f.regular = io.Fonts->AddFontDefault();
        f.caption = f.regular;
    }

    const std::string& semiSrc = !tp.semiboldPath.empty() ? tp.semiboldPath : tp.regularPath;
    if (!semiSrc.empty()) {
        f.semibold = io.Fonts->AddFontFromFileTTF(semiSrc.c_str(), 15.5f, &cfgHeading);
        mergeIcons(14.5f);
        if (f.semibold) ++f.loadedTrueTypeSlots;
    } else {
        f.semibold = f.regular;
    }

    const std::string& boldSrc = !tp.boldPath.empty() ? tp.boldPath : semiSrc;
    if (!boldSrc.empty()) {
        f.heading = io.Fonts->AddFontFromFileTTF(boldSrc.c_str(), 19.5f, &cfgHeading);
        mergeIcons(17.5f);
        f.display = io.Fonts->AddFontFromFileTTF(boldSrc.c_str(), 26.0f, &cfgHeading);
        if (f.heading) ++f.loadedTrueTypeSlots;
        if (f.display) ++f.loadedTrueTypeSlots;
    } else {
        f.heading = f.semibold;
        f.display = f.semibold;
    }

    if (!tp.monoPath.empty()) {
        f.mono = io.Fonts->AddFontFromFileTTF(tp.monoPath.c_str(), 14.0f, &cfgMono);
        if (f.mono) ++f.loadedTrueTypeSlots;
    } else {
        f.mono = f.regular;
    }

    io.FontDefault = f.regular;
}

inline void ApplyObsidianGoldTheme(ImGuiStyle& style) {
    // [FIX-100] Refined Modern Spacing & Vertical Text Centering
    style.WindowPadding       = ImVec2(11.0f, 10.0f);
    style.FramePadding        = ImVec2(9.0f, 5.5f);
    style.CellPadding         = ImVec2(7.0f, 4.5f);
    style.ItemSpacing         = ImVec2(8.0f, 6.5f);
    style.ItemInnerSpacing    = ImVec2(6.0f, 5.0f);
    style.IndentSpacing       = 16.0f;
    style.ScrollbarSize       = 11.0f;
    style.GrabMinSize         = 10.0f;
    style.SelectableTextAlign = ImVec2(0.0f, 0.5f);
    style.ButtonTextAlign     = ImVec2(0.5f, 0.5f);

    // Hairline 1px borders everywhere
    style.WindowBorderSize    = Metrics::HairlineBorder;
    style.ChildBorderSize     = Metrics::HairlineBorder;
    style.PopupBorderSize     = Metrics::HairlineBorder;
    style.FrameBorderSize     = Metrics::HairlineBorder;
    style.TabBorderSize       = 0.0f;
    style.DockingSeparatorSize = 1.0f;

    // Clean modern radius
    style.WindowRounding      = Metrics::RadiusCard;
    style.ChildRounding       = Metrics::RadiusCard;
    style.FrameRounding       = Metrics::RadiusSmall;
    style.PopupRounding       = Metrics::RadiusCard;
    style.ScrollbarRounding   = 6.0f;
    style.GrabRounding        = 4.0f;
    style.TabRounding         = Metrics::RadiusSmall;
    style.WindowTitleAlign    = ImVec2(0.0f, 0.5f);

    ImVec4* c = style.Colors;

    // Text
    c[ImGuiCol_Text]                    = Colors::TextPrimary;
    c[ImGuiCol_TextDisabled]            = Colors::TextMuted;

    // Surfaces
    c[ImGuiCol_WindowBg]                = Colors::SurfaceL1;
    c[ImGuiCol_ChildBg]                 = Colors::SurfaceL1;
    c[ImGuiCol_PopupBg]                 = Colors::ModalBg;

    // Borders
    c[ImGuiCol_Border]                  = Colors::BorderDefault;
    c[ImGuiCol_BorderShadow]            = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

    // Frames (Inputs / Combos / Sliders)
    c[ImGuiCol_FrameBg]                 = Colors::SurfaceL2;
    c[ImGuiCol_FrameBgHovered]          = Colors::HoverNeutral;
    c[ImGuiCol_FrameBgActive]           = Colors::Hex(0x2B303A, 1.00f);

    // Title & Menu Bars
    c[ImGuiCol_TitleBg]                 = Colors::HeaderBg;
    c[ImGuiCol_TitleBgActive]           = Colors::HeaderBg;
    c[ImGuiCol_TitleBgCollapsed]        = Colors::BgCanvas;
    c[ImGuiCol_MenuBarBg]               = Colors::BgCanvas;

    // Scrollbars
    c[ImGuiCol_ScrollbarBg]             = Colors::BgCanvas;
    c[ImGuiCol_ScrollbarGrab]           = Colors::BorderDefault;
    c[ImGuiCol_ScrollbarGrabHovered]    = Colors::TextMuted;
    c[ImGuiCol_ScrollbarGrabActive]     = Colors::GoldPrimary;

    // Accents (Gold Line Rule)
    c[ImGuiCol_CheckMark]               = Colors::GoldPrimary;
    c[ImGuiCol_SliderGrab]              = Colors::GoldPrimary;
    c[ImGuiCol_SliderGrabActive]        = Colors::GoldHover;

    // Buttons (Default Neutral Slate, Gold Reserved for CTA/Active)
    c[ImGuiCol_Button]                  = Colors::SurfaceL2;
    c[ImGuiCol_ButtonHovered]           = Colors::HoverNeutral;
    c[ImGuiCol_ButtonActive]            = Colors::GoldTintStrong;

    // Headers / Selectables / Tree Nodes (Gold Line Rule: sleek Charcoal/Slate headers, Gold reserved for active focus)
    // [OLD UI] c[ImGuiCol_Header] = Colors::GoldSubtle;
    c[ImGuiCol_Header]                  = Colors::SurfaceL2;
    c[ImGuiCol_HeaderHovered]           = Colors::HoverNeutral;
    c[ImGuiCol_HeaderActive]            = Colors::GoldSubtle;

    // Separators & Resize Grips
    c[ImGuiCol_Separator]               = Colors::BorderDefault;
    c[ImGuiCol_SeparatorHovered]        = Colors::GoldBorderSoft;
    c[ImGuiCol_SeparatorActive]         = Colors::GoldPrimary;
    c[ImGuiCol_ResizeGrip]              = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ResizeGripHovered]       = Colors::GoldBorderSoft;
    c[ImGuiCol_ResizeGripActive]        = Colors::GoldPrimary;

    // Tabs (Charcoal inactive, Subtle Gold Accent active)
    c[ImGuiCol_Tab]                     = Colors::HeaderBg;
    c[ImGuiCol_TabHovered]              = Colors::HoverNeutral;
    c[ImGuiCol_TabActive]               = Colors::SurfaceL2;
    c[ImGuiCol_TabUnfocused]            = Colors::HeaderBg;
    c[ImGuiCol_TabUnfocusedActive]      = Colors::SurfaceL1;
    c[ImGuiCol_TabSelectedOverline]     = Colors::GoldPrimary;
    c[ImGuiCol_TabDimmedSelectedOverline] = Colors::GoldBorderSoft;

    // Docking
    c[ImGuiCol_DockingPreview]          = Colors::GoldGlow;
    c[ImGuiCol_DockingEmptyBg]          = Colors::BgCanvas;

    // Plots / Progress
    c[ImGuiCol_PlotLines]               = Colors::GoldPrimary;
    c[ImGuiCol_PlotLinesHovered]        = Colors::GoldHover;
    c[ImGuiCol_PlotHistogram]           = Colors::GoldPrimary;
    c[ImGuiCol_PlotHistogramHovered]    = Colors::GoldHover;

    // Tables
    c[ImGuiCol_TableHeaderBg]           = Colors::HeaderBg;
    c[ImGuiCol_TableBorderStrong]       = Colors::BorderDefault;
    c[ImGuiCol_TableBorderLight]        = Colors::BorderSubtle;
    c[ImGuiCol_TableRowBg]              = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TableRowBgAlt]           = ImVec4(1.0f, 1.0f, 1.0f, 0.015f);

    // Selection & Modal Dim
    c[ImGuiCol_TextSelectedBg]          = Colors::GoldTintStrong;
    c[ImGuiCol_DragDropTarget]          = Colors::GoldPrimary;
    c[ImGuiCol_NavHighlight]            = Colors::GoldPrimary;
    c[ImGuiCol_ModalWindowDimBg]        = Colors::BackdropDim;
}

// ============================================================================
// REUSABLE DRAWLIST PRIMITIVES & WIDGETS
// ============================================================================

inline void DrawHairlineGoldTop(ImDrawList* dl, const ImVec2& min, const ImVec2& max, float thickness = Metrics::GoldAccentWidth) {
    if (!dl) return;
    dl->AddLine(ImVec2(min.x + 1.0f, min.y + 0.5f), ImVec2(max.x - 1.0f, min.y + 0.5f), Colors::ToU32(Colors::GoldPrimary), thickness);
}

inline void DrawGoldLeftBar(ImDrawList* dl, const ImVec2& min, const ImVec2& max, float width = Metrics::SidebarGoldBar) {
    if (!dl) return;
    dl->AddRectFilled(ImVec2(min.x, min.y + 2.0f), ImVec2(min.x + width, max.y - 2.0f), Colors::ToU32(Colors::GoldPrimary), 1.0f);
}

inline void DrawWireframePolyhedronLogo(ImDrawList* dl, const ImVec2& center, float radius) {
    if (!dl) return;
    ImU32 goldBright = Colors::ToU32(Colors::GoldPrimary);
    ImU32 goldSoft   = Colors::ToU32(Colors::GoldBorderSoft);
    ImVec2 outer[6];
    ImVec2 inner[6];
    for (int i = 0; i < 6; ++i) {
        float aOuter = (static_cast<float>(i) * 60.0f - 90.0f) * 3.14159265f / 180.0f;
        float aInner = (static_cast<float>(i) * 60.0f - 60.0f) * 3.14159265f / 180.0f;
        outer[i] = ImVec2(center.x + std::cos(aOuter) * radius, center.y + std::sin(aOuter) * radius);
        inner[i] = ImVec2(center.x + std::cos(aInner) * (radius * 0.52f), center.y + std::sin(aInner) * (radius * 0.52f));
    }
    for (int i = 0; i < 6; ++i) {
        int next = (i + 1) % 6;
        dl->AddLine(outer[i], outer[next], goldBright, 1.4f);
        dl->AddLine(inner[i], inner[next], goldSoft, 1.0f);
        dl->AddLine(outer[i], inner[i], goldSoft, 1.0f);
        dl->AddLine(outer[i], inner[(i + 5) % 6], goldSoft, 0.9f);
        dl->AddLine(center, inner[i], goldSoft, 0.8f);
    }
}

inline void DrawGoldProgressBar(float fraction, const ImVec2& size = ImVec2(-1.0f, 6.0f)) {
    fraction = std::clamp(fraction, 0.0f, 1.0f);
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float w = (size.x <= 0.0f) ? avail.x : size.x;
    float h = (size.y <= 0.0f) ? 6.0f : size.y;

    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 p1 = ImVec2(p0.x + w, p0.y + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Dark obsidian track with 1px hairline border
    dl->AddRectFilled(p0, p1, Colors::ToU32(Colors::SurfaceL2), h * 0.5f);
    dl->AddRect(p0, p1, Colors::ToU32(Colors::BorderDefault), h * 0.5f, 0, 1.0f);

    if (fraction > 0.001f) {
        float fillW = std::max(h, w * fraction);
        ImVec2 fp1 = ImVec2(p0.x + fillW, p1.y);
        // Subtle glow under bar
        dl->AddRectFilled(ImVec2(p0.x, p0.y - 1.5f), ImVec2(fp1.x, fp1.y + 1.5f), Colors::ToU32(Colors::GoldGlow), h * 0.6f);
        // Metallic gold gradient fill
        dl->AddRectFilledMultiColor(
            p0, fp1,
            Colors::ToU32(Colors::GoldPressed),
            Colors::ToU32(Colors::GoldHover),
            Colors::ToU32(Colors::GoldHover),
            Colors::ToU32(Colors::GoldPressed)
        );
    }
    ImGui::Dummy(ImVec2(w, h));
}

inline bool GoldCTAButton(const char* label, const ImVec2& size = ImVec2(0, 32)) {
    ImGui::PushStyleColor(ImGuiCol_Button, Colors::GoldPrimary);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::GoldHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::GoldPressed);
    ImGui::PushStyleColor(ImGuiCol_Text, Colors::TextOnGold);
    ImGui::PushStyleColor(ImGuiCol_Border, Colors::GoldHover);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Metrics::RadiusSmall);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    if (GetFonts().semibold) ImGui::PushFont(GetFonts().semibold);
    bool pressed = ImGui::Button(label, size);
    if (GetFonts().semibold) ImGui::PopFont();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
    return pressed;
}

inline bool GoldOutlineButton(const char* label, const ImVec2& size = ImVec2(0, 32), bool active = false) {
    ImGui::PushStyleColor(ImGuiCol_Button, active ? Colors::GoldSubtle : Colors::SurfaceL2);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::GoldTintStrong);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::GoldGlow);
    ImGui::PushStyleColor(ImGuiCol_Border, active ? Colors::GoldPrimary : Colors::GoldBorderSoft);
    ImGui::PushStyleColor(ImGuiCol_Text, active ? Colors::GoldHover : Colors::TextPrimary);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Metrics::RadiusSmall);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, active ? Metrics::GoldAccentWidth : Metrics::HairlineBorder);
    bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
    return pressed;
}

inline bool SecondaryButton(const char* label, const ImVec2& size = ImVec2(0, 32)) {
    ImGui::PushStyleColor(ImGuiCol_Button, Colors::SurfaceL2);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::BorderDefault);
    ImGui::PushStyleColor(ImGuiCol_Border, Colors::BorderDefault);
    ImGui::PushStyleColor(ImGuiCol_Text, Colors::TextPrimary);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Metrics::RadiusSmall);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, Metrics::HairlineBorder);
    bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
    return pressed;
}

inline bool GoldSliderFloat(const char* label, float* v, float v_min, float v_max, const char* format = "%.3f") {
    ImGui::PushID(label);
    bool changed = false;

    ImGui::PushStyleColor(ImGuiCol_FrameBg, Colors::SurfaceL2);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Colors::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, Colors::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, Colors::GoldPrimary);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, Colors::GoldHover);
    ImGui::PushStyleColor(ImGuiCol_Border, Colors::BorderDefault);

    changed = ImGui::SliderFloat("##slider", v, v_min, v_max, format);

    // Draw sleek metallic gold fill track along the left portion of the slider
    ImVec2 rMin = ImGui::GetItemRectMin();
    ImVec2 rMax = ImGui::GetItemRectMax();
    float t = (v_max > v_min) ? std::clamp((*v - v_min) / (v_max - v_min), 0.0f, 1.0f) : 0.0f;
    float trackY0 = rMax.y - 3.0f;
    float trackY1 = rMax.y - 1.0f;
    float fillX = rMin.x + 2.0f + (rMax.x - rMin.x - 4.0f) * t;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (fillX > rMin.x + 3.0f) {
        dl->AddRectFilled(ImVec2(rMin.x + 2.0f, trackY0), ImVec2(fillX, trackY1), Colors::ToU32(Colors::GoldPrimary), 1.0f);
    }

    ImGui::PopStyleColor(6);
    ImGui::PopID();
    return changed;
}

inline bool GoldToggleSwitch(const char* id, bool* v) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float height = 18.0f;
    float width  = 34.0f;
    float radius = height * 0.5f;

    ImGui::InvisibleButton(id, ImVec2(width, height));
    bool clicked = ImGui::IsItemClicked();
    if (clicked) *v = !(*v);

    bool hovered = ImGui::IsItemHovered();
    ImU32 bgCol = *v
        ? Colors::ToU32(hovered ? Colors::GoldHover : Colors::GoldPrimary)
        : Colors::ToU32(hovered ? Colors::HoverNeutral : Colors::SurfaceL2);
    ImU32 borderCol = *v ? Colors::ToU32(Colors::GoldHover) : Colors::ToU32(Colors::BorderDefault);

    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), bgCol, radius);
    dl->AddRect(p, ImVec2(p.x + width, p.y + height), borderCol, radius, 0, 1.0f);

    float knobX = *v ? (p.x + width - radius) : (p.x + radius);
    ImU32 knobCol = *v ? Colors::ToU32(Colors::BgCanvas) : Colors::ToU32(Colors::TextSecondary);
    dl->AddCircleFilled(ImVec2(knobX, p.y + radius), radius - 2.5f, knobCol, 16);
    return clicked;
}

inline void DrawMaterialPreviewSphere(ImDrawList* dl, const ImVec2& center, float radius,
                                      const ImVec4& albedo, float metallic, float roughness) {
    if (!dl || radius <= 2.0f) return;

    // Dark studio backdrop box
    ImVec2 boxMin(center.x - radius - 14.0f, center.y - radius - 10.0f);
    ImVec2 boxMax(center.x + radius + 14.0f, center.y + radius + 10.0f);
    dl->AddRectFilled(boxMin, boxMax, Colors::ToU32(Colors::BgCanvas), Metrics::RadiusCard);
    dl->AddRect(boxMin, boxMax, Colors::ToU32(Colors::BorderDefault), Metrics::RadiusCard, 0, 1.0f);

    // Subtle ground shadow ellipse
    dl->AddEllipseFilled(ImVec2(center.x, center.y + radius * 0.92f), ImVec2(radius * 0.78f, radius * 0.16f), IM_COL32(0, 0, 0, 140), 0.0f, 24);

    // Layered concentric radial shading approximating PBR lit sphere
    const int rings = 14;
    for (int i = 0; i < rings; ++i) {
        float f = static_cast<float>(i) / static_cast<float>(rings - 1); // 0 = outer edge, 1 = lit highlight
        float r = radius * (1.0f - f * 0.82f);
        ImVec2 c(center.x - radius * 0.28f * f, center.y - radius * 0.28f * f);

        float shade = 0.16f + 0.84f * std::pow(f, 0.75f);
        float specBoost = std::pow(f, 2.2f + (1.0f - roughness) * 6.0f) * (0.35f + metallic * 0.65f);
        float cr = std::clamp(albedo.x * shade + specBoost * (0.5f + 0.5f * albedo.x), 0.0f, 1.0f);
        float cg = std::clamp(albedo.y * shade + specBoost * (0.5f + 0.5f * albedo.y), 0.0f, 1.0f);
        float cb = std::clamp(albedo.z * shade + specBoost * (0.5f + 0.5f * albedo.z), 0.0f, 1.0f);
        dl->AddCircleFilled(c, std::max(1.0f, r), Colors::ToU32(ImVec4(cr, cg, cb, 1.0f)), 32);
    }

    // Subtle rim light + hairline metallic ring
    dl->AddCircle(center, radius, Colors::ToU32(ImVec4(0.83f, 0.69f, 0.22f, 0.28f + metallic * 0.35f)), 40, 1.2f);
}

} // namespace Cogent::Editor::Theme
