#pragma once

#include <string>
#include <vector>
#include <functional>
#include "../../Animation/AnimationClip.hpp"
#include "../../Animation/FCurveEditor.hpp"
#include "../../Animation/NLASystem.hpp"
#include "../../Core/Types.hpp"
#include "../../Core/Camera.hpp"

namespace Cogent::Editor::UI {

class AnimationPanel {
public:
    void RenderImGui(
        Cogent::Animation::AnimationController& controller,
        std::vector<GameObject>& gameObjects,
        int selectedIndex,
        ObjectPushConstant& selectedObject,
        Camera& camera,
        bool isGamePlaying,
        bool embedded = false
    );

    // Toast notification hook: (title, detail, kind)
    std::function<void(const std::string&, const std::string&, int)> onNotify;

private:
    bool _curveMode         = false; // false = Dope Sheet, true = Curve Editor
    int  _selectedTrackIdx  = 0;
    int  _selectedKeyIdx    = -1;
    int  _selectedChannel   = 0;     // Used when dragging curve points (0=X, 1=Y, 2=Z)
    bool _draggingPlayhead  = false;
    bool _draggingTrimIn    = false; // [FIX-16] Dragging Unity-style Trim In bracket on ruler
    bool _draggingTrimOut   = false; // [FIX-16] Dragging Unity-style Trim Out bracket on ruler
    bool _draggingKey       = false;
    int  _dragTrackIdx      = -1;
    int  _dragKeyIdx        = -1;
    int  _dragCurveChannel  = -1;
    int  _contextTrackIdx   = -1;
    int  _contextKeyIdx     = -1;
    int  _defaultInterpIdx  = 2;     // 0=Step, 1=Linear, 2=EaseInOut, 3=CubicBezier
    bool _channelVisible[3] = { true, true, true };
    Cogent::Animation::OnionSkinConfig _onionSkin{}; // [FIX-94] 3D Onion Skinning (3-frame ghost trail)
};

} // namespace Cogent::Editor::UI
