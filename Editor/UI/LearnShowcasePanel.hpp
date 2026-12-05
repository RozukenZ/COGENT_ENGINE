#pragma once

#include <functional>
#include <string>

namespace Cogent::Editor::UI {

enum class LearnDemoId : int {
    None                = -1,
    GPUInstancing5K     = 0,
    JoltPhysicsTower200 = 1,
    BlueprintStudioV2   = 2,
    LuauVM1000Actors    = 3,
    AnimationStudio     = 4,
    SpatialAudio3D      = 5,
    GPUComputeVFX50K    = 6,
    RealTimeCollab      = 7,
    BuildCookerRuntime  = 8,
    Count               = 9
};

struct LearnDemoSpec {
    LearnDemoId id;
    const char* title;
    const char* category;
    const char* badgeMetric;
    const char* summary;
    const char* tryInstructions;
    const char* subsystemTags;
};

class LearnShowcasePanel {
public:
    static const LearnDemoSpec& GetDemoSpec(LearnDemoId id);
    static int GetDemoCount() { return static_cast<int>(LearnDemoId::Count); }

    // Renders the Learn & Live Showcase body (used BOTH inside Project Hub Tab 4 AND Editor modal/panel!)
    void RenderContent(
        bool embeddedInHub,
        LearnDemoId activeDemo,
        const std::function<void(LearnDemoId)>& onLaunchDemo,
        const std::function<void(int)>& onQuickGuideAction,
        const std::function<void()>& onResetToDemoScene
    );

    // Renders as a standalone closeable Editor Window when opened from Editor menu/toolbar
    void RenderEditorWindow(
        bool* pOpen,
        LearnDemoId activeDemo,
        const std::function<void(LearnDemoId)>& onLaunchDemo,
        const std::function<void(int)>& onQuickGuideAction,
        const std::function<void()>& onResetToDemoScene
    );

private:
    int m_subTab           = 0; // 0 = Live Showcase Demos, 1 = Quickstart Guides
    int m_selectedDemoIdx  = 0;
    int m_selectedGuideIdx = 0;
    int m_categoryFilter   = 0; // 0=All, 1=Rendering/VFX, 2=Physics, 3=Scripting, 4=Audio/Anim, 5=Collab/Build
};

} // namespace Cogent::Editor::UI
