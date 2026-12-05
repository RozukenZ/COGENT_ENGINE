#pragma once

#include <string>
#include <vector>
#include <functional>
#include "../../Audio/AudioEngine.hpp"
#include "../../Core/Types.hpp"
#include "../../Core/EngineSettings.hpp"

namespace Cogent::Editor::UI {

class AudioPanel {
public:
    void RenderImGui(
        Cogent::Audio::AudioEngine& audioEngine,
        Cogent::Core::EngineSettings& settings,
        std::vector<GameObject>& gameObjects,
        int selectedIndex
    );

    std::function<void(const std::string&, const std::string&, int)> onNotify;

private:
    std::vector<std::string>    _audioFiles;
    std::string                 _selectedClip;
    Cogent::Audio::WaveformData _cachedWave;
    bool                        _scannedOnce = false;
    bool                        _previewLoop = false;
    int                         _previewBusIdx = 1; // 1=SFX

    void RefreshAudioFiles();
    void SelectClip(const std::string& path, Cogent::Audio::AudioEngine& engine);
};

} // namespace Cogent::Editor::UI
