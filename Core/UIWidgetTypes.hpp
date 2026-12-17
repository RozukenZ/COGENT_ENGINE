#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cstdint>
#include <string>
#include <glm/glm.hpp>

namespace Cogent {

// ============================================================================
// [FIX-53] In-Game UI Designer & Runtime UI Tester Types (Unity uGUI RectTransform)
// Supports: Canvas, Text, Button, Shape/Panel, Image, Progress Bar
// ============================================================================
enum class UIWidgetType : int {
    Canvas      = 0,
    Text        = 1,
    Button      = 2,
    Shape       = 3,
    Image       = 4,
    ProgressBar = 5,
    // [FIX-83] Extended Retained UI Controls
    Slider      = 6,
    Checkbox    = 7,
    InputField  = 8,
    Dropdown    = 9
};

enum class UIShapeKind : int {
    Rectangle    = 0,
    RoundedBox   = 1,
    Circle       = 2,
    OutlineFrame = 3
};

enum class UIOnClickAction : int {
    None               = 0,
    LogMessage         = 1,
    ToggleObjectActive = 2,
    PlayAnimationState = 3,
    IncrementProgress  = 4,
    CallLuauFunction   = 5
};

struct RectTransformData {
    glm::vec2 anchorMin{ 0.5f, 0.5f };     // Normalized [0..1] in parent rect
    glm::vec2 anchorMax{ 0.5f, 0.5f };     // Normalized [0..1] in parent rect
    glm::vec2 pivot{ 0.5f, 0.5f };         // Normalized [0..1] pivot inside widget rect
    glm::vec2 anchoredPos{ 0.0f, 0.0f };   // Reference-resolution pixel offset from anchor
    glm::vec2 sizeDelta{ 240.0f, 64.0f };  // Reference-resolution width/height (or stretch margin)

    // 9-Point Anchor Presets (0..8 = TL..BR) + 9 = Full Stretch
    void SetAnchorPreset(int presetIdx) {
        if (presetIdx == 9) {
            anchorMin   = { 0.0f, 0.0f };
            anchorMax   = { 1.0f, 1.0f };
            pivot       = { 0.5f, 0.5f };
            anchoredPos = { 0.0f, 0.0f };
            sizeDelta   = { 0.0f, 0.0f };
            return;
        }
        int p = std::clamp(presetIdx, 0, 8);
        int col = p % 3; // 0=Left, 1=Center, 2=Right
        int row = p / 3; // 0=Top,  1=Middle, 2=Bottom
        float ax = static_cast<float>(col) * 0.5f;
        float ay = static_cast<float>(row) * 0.5f;
        anchorMin = { ax, ay };
        anchorMax = { ax, ay };
        pivot     = { ax, ay };
    }

    int GetAnchorPreset() const {
        if (std::abs(anchorMin.x) < 0.01f && std::abs(anchorMin.y) < 0.01f &&
            std::abs(anchorMax.x - 1.0f) < 0.01f && std::abs(anchorMax.y - 1.0f) < 0.01f) {
            return 9;
        }
        if (glm::length(anchorMax - anchorMin) > 0.02f) return -1;
        int col = (anchorMin.x < 0.25f) ? 0 : ((anchorMin.x > 0.75f) ? 2 : 1);
        int row = (anchorMin.y < 0.25f) ? 0 : ((anchorMin.y > 0.75f) ? 2 : 1);
        return row * 3 + col;
    }
};

struct UIWidgetComponent {
    UIWidgetType    type            = UIWidgetType::Shape;
    UIShapeKind     shapeKind       = UIShapeKind::RoundedBox;
    RectTransformData rect{};

    std::string     text            = "UI Element";
    float           fontSize        = 22.0f;
    int             textAlign       = 1; // 0=Left, 1=Center, 2=Right
    bool            useMSDF         = true; // [FIX-82] MSDF resolution-independent sharp text/icon rendering
    float           msdfOutlineWidth = 0.0f; // [FIX-82] Optional crisp MSDF outline thickness (px)
    glm::vec4       msdfOutlineColor = glm::vec4(0.0f, 0.0f, 0.0f, 0.90f);

    glm::vec4       color           = glm::vec4(0.12f, 0.14f, 0.20f, 0.90f);
    glm::vec4       hoverColor      = glm::vec4(0.20f, 0.24f, 0.34f, 0.96f);
    glm::vec4       pressedColor    = glm::vec4(0.84f, 0.67f, 0.22f, 0.98f);
    glm::vec4       textColor       = glm::vec4(0.96f, 0.97f, 0.99f, 1.00f);
    glm::vec4       borderColor     = glm::vec4(0.84f, 0.67f, 0.22f, 0.85f);
    glm::vec4       fillColor       = glm::vec4(0.84f, 0.67f, 0.22f, 1.00f);

    float           cornerRadius    = 8.0f;
    float           borderThickness = 1.5f;
    std::string     imagePath;
    float           fillAmount      = 0.72f; // [0..1] ProgressBar fill
    int             zOrder          = 0;
    bool            raycastTarget   = true;
    bool            interactable    = true;

    UIOnClickAction onClickAction   = UIOnClickAction::LogMessage;
    std::string     onClickParam    = "UI Button Clicked!";
    glm::vec2       refResolution   = glm::vec2(1920.0f, 1080.0f);

    // Runtime Play-Mode telemetry (transient)
    int             clickCount      = 0;

    // [FIX-83] Retained UI Layout Group (HBox / VBox / Grid), 9-Slice, ScrollView, Extended Controls & World-Space UI
    int             layoutMode      = 0; // 0=None, 1=Horizontal (HBox), 2=Vertical (VBox), 3=Grid
    glm::vec4       layoutPadding   = glm::vec4(8.0f, 8.0f, 8.0f, 8.0f); // L, T, R, B (px)
    glm::vec2       layoutSpacing   = glm::vec2(8.0f, 8.0f);
    int             gridColumns     = 3;

    bool            nineSliceEnabled = false;
    glm::vec4       nineSliceBorders = glm::vec4(12.0f, 12.0f, 12.0f, 12.0f); // L, T, R, B (px)

    bool            clipChildren     = false; // ScrollView scissor rect clipping
    float           scrollOffsetY    = 0.0f;

    bool            worldSpace       = false; // World-Space floating Health Bar / Damage Number!
    glm::vec3       worldOffset      = glm::vec3(0.0f, 0.0f, 2.2f);
    int             worldFollowActorId = -1;

    // Extended interactive widget values (Slider / Checkbox / InputField / Dropdown)
    float           sliderValue      = 0.5f;
    float           sliderMin        = 0.0f;
    float           sliderMax        = 1.0f;
    bool            checkboxChecked  = true;
    int             dropdownIndex    = 0;
    std::string     dropdownOptions  = "Low,Medium,High,Ultra";

    // UI Tweening animation state
    bool            tweenOnShow      = false;
    float           tweenDuration    = 0.35f;
    int             tweenEase        = 2; // EaseOutCubic
    float           tweenElapsed     = 1.0f;

    static const char* TypeLabel(UIWidgetType t) {
        switch (t) {
            case UIWidgetType::Canvas:      return "UI Canvas";
            case UIWidgetType::Text:        return "UI Text";
            case UIWidgetType::Button:      return "UI Button";
            case UIWidgetType::Shape:       return "UI Shape / Panel";
            case UIWidgetType::Image:       return "UI Image";
            case UIWidgetType::ProgressBar: return "UI Progress Bar";
            case UIWidgetType::Slider:      return "UI Slider";
            case UIWidgetType::Checkbox:    return "UI Checkbox";
            case UIWidgetType::InputField:  return "UI Input Field";
            case UIWidgetType::Dropdown:    return "UI Dropdown";
            default:                        return "UI Widget";
        }
    }

    static UIWidgetComponent MakeDefault(UIWidgetType t) {
        UIWidgetComponent w{};
        w.type = t;
        switch (t) {
            case UIWidgetType::Canvas:
                w.rect.SetAnchorPreset(9); // Full stretch
                w.text            = "Canvas";
                w.color           = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);
                w.borderColor     = glm::vec4(0.22f, 0.74f, 0.97f, 0.55f);
                w.raycastTarget   = false;
                w.interactable    = false;
                w.zOrder          = -10;
                break;
            case UIWidgetType::Text:
                w.rect.SetAnchorPreset(1); // Top-Center
                w.rect.anchoredPos = { 0.0f, 44.0f };
                w.rect.sizeDelta   = { 420.0f, 54.0f };
                w.text             = "COGENT HUD Title";
                w.fontSize         = 30.0f;
                w.color            = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);
                w.borderThickness  = 0.0f;
                w.raycastTarget    = false;
                w.zOrder           = 10;
                break;
            case UIWidgetType::Button:
                w.rect.SetAnchorPreset(4); // Center
                w.rect.anchoredPos = { 0.0f, 0.0f };
                w.rect.sizeDelta   = { 240.0f, 58.0f };
                w.text             = "Start Game";
                w.fontSize         = 22.0f;
                w.color            = glm::vec4(0.13f, 0.15f, 0.21f, 0.92f);
                w.hoverColor       = glm::vec4(0.22f, 0.26f, 0.36f, 0.96f);
                w.pressedColor     = glm::vec4(0.84f, 0.67f, 0.22f, 0.98f);
                w.borderColor      = glm::vec4(0.84f, 0.67f, 0.22f, 0.90f);
                w.cornerRadius     = 8.0f;
                w.borderThickness  = 1.8f;
                w.raycastTarget    = true;
                w.interactable     = true;
                w.onClickAction    = UIOnClickAction::LogMessage;
                w.onClickParam     = "Start Game Button Pressed!";
                w.zOrder           = 20;
                break;
            case UIWidgetType::Shape:
                w.rect.SetAnchorPreset(0); // Top-Left
                w.rect.anchoredPos = { 36.0f, 36.0f };
                w.rect.sizeDelta   = { 300.0f, 140.0f };
                w.shapeKind        = UIShapeKind::RoundedBox;
                w.text             = "";
                w.color            = glm::vec4(0.08f, 0.10f, 0.14f, 0.78f);
                w.borderColor      = glm::vec4(0.84f, 0.67f, 0.22f, 0.65f);
                w.cornerRadius     = 10.0f;
                w.borderThickness  = 1.5f;
                w.raycastTarget    = true;
                w.zOrder           = 5;
                break;
            case UIWidgetType::Image:
                w.rect.SetAnchorPreset(2); // Top-Right
                w.rect.anchoredPos = { -36.0f, 36.0f };
                w.rect.sizeDelta   = { 160.0f, 160.0f };
                w.text             = "UI Image";
                w.color            = glm::vec4(0.16f, 0.20f, 0.28f, 0.90f);
                w.borderColor      = glm::vec4(0.38f, 0.74f, 0.97f, 0.85f);
                w.cornerRadius     = 8.0f;
                w.borderThickness  = 1.5f;
                w.raycastTarget    = true;
                w.zOrder           = 12;
                break;
            case UIWidgetType::ProgressBar:
                w.rect.SetAnchorPreset(6); // Bottom-Left
                w.rect.anchoredPos = { 36.0f, -44.0f };
                w.rect.sizeDelta   = { 320.0f, 34.0f };
                w.text             = "HP";
                w.fontSize         = 18.0f;
                w.color            = glm::vec4(0.08f, 0.10f, 0.14f, 0.88f);
                w.fillColor        = glm::vec4(0.20f, 0.78f, 0.45f, 0.95f);
                w.borderColor      = glm::vec4(0.84f, 0.67f, 0.22f, 0.85f);
                w.fillAmount       = 0.75f;
                w.cornerRadius     = 6.0f;
                w.borderThickness  = 1.5f;
                w.raycastTarget    = false;
                w.zOrder           = 15;
                break;
            case UIWidgetType::Slider:
                w.rect.SetAnchorPreset(4);
                w.rect.sizeDelta   = { 260.0f, 36.0f };
                w.text             = "Volume";
                w.fontSize         = 18.0f;
                w.color            = glm::vec4(0.10f, 0.12f, 0.17f, 0.90f);
                w.fillColor        = glm::vec4(0.84f, 0.67f, 0.22f, 0.98f);
                w.sliderValue      = 0.65f;
                w.raycastTarget    = true;
                w.zOrder           = 18;
                break;
            case UIWidgetType::Checkbox:
                w.rect.SetAnchorPreset(4);
                w.rect.sizeDelta   = { 200.0f, 36.0f };
                w.text             = "Enable Option";
                w.fontSize         = 18.0f;
                w.color            = glm::vec4(0.10f, 0.12f, 0.17f, 0.88f);
                w.fillColor        = glm::vec4(0.20f, 0.78f, 0.45f, 0.98f);
                w.checkboxChecked  = true;
                w.raycastTarget    = true;
                w.zOrder           = 18;
                break;
            case UIWidgetType::InputField:
                w.rect.SetAnchorPreset(4);
                w.rect.sizeDelta   = { 260.0f, 40.0f };
                w.text             = "Enter text...";
                w.fontSize         = 18.0f;
                w.textAlign        = 0;
                w.color            = glm::vec4(0.07f, 0.08f, 0.11f, 0.94f);
                w.borderColor      = glm::vec4(0.38f, 0.74f, 0.97f, 0.85f);
                w.raycastTarget    = true;
                w.zOrder           = 18;
                break;
            case UIWidgetType::Dropdown:
                w.rect.SetAnchorPreset(4);
                w.rect.sizeDelta   = { 240.0f, 40.0f };
                w.text             = "Quality";
                w.fontSize         = 18.0f;
                w.color            = glm::vec4(0.11f, 0.13f, 0.19f, 0.94f);
                w.borderColor      = glm::vec4(0.84f, 0.67f, 0.22f, 0.85f);
                w.dropdownOptions  = "Low,Medium,High,Ultra";
                w.dropdownIndex    = 2;
                w.raycastTarget    = true;
                w.zOrder           = 18;
                break;
        }
        return w;
    }
};

} // namespace Cogent
