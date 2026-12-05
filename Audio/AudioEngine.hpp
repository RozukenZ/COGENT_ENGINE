#pragma once

#include <string>
#include <vector>
#include <memory>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "../Core/EngineSettings.hpp"

namespace Cogent::Audio {

struct WaveformData {
    std::string        filepath;
    std::vector<float> peaks;         // Normalized 0..1 peak amplitudes per bar
    float              durationSec = 0.0f;
    uint32_t           sampleRate  = 48000;
    uint32_t           channels    = 2;
    bool               valid       = false;
};

struct BusChannelState {
    bool  muted     = false;
    bool  solo      = false;
    float peakLevel = 0.0f; // 0..1 live smoothed VU level
};

// pImpl-isolated miniaudio 3D Spatial Audio Engine & 4-Bus Mixing Console (Phase 8)
class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool init(uint32_t sampleRate = 48000);
    void shutdown();
    bool isInitialized() const;

    // Creates built-in procedural studio .wav starter assets in AudioAssets/ if missing
    void ensureStarterAudioAssets();

    // Play-mode 3D spatial voices bound to GameObject::audio components
    void beginPlay(const std::vector<GameObject>& objects, const Cogent::Core::EngineSettings& settings);
    void update(float deltaTime, const std::vector<GameObject>& objects, const Camera& camera, const Cogent::Core::EngineSettings& settings);
    void endPlay();

    // Immediate one-shot playback (callable from Luau Audio.play, Blueprint Play Sound & Settings Test Tone)
    bool playOneShot(
        const std::string& filepath,
        AudioBusType bus = AudioBusType::SFX,
        float volume = 1.0f,
        bool spatial3D = false,
        const glm::vec3& worldPos = glm::vec3(0.0f)
    );

    // Asset Browser Preview Voice (Audition clips in Audio Mixer panel)
    bool  previewPlay(const std::string& filepath, AudioBusType bus = AudioBusType::SFX, float volume = 0.9f, bool loop = false);
    void  previewStop();
    bool  isPreviewPlaying() const;
    float getPreviewProgress() const; // 0..1 playhead fraction
    const std::string& getPreviewClipPath() const;

    // Decodes any .wav/.mp3/.flac file into normalized peak bars for the Gold Waveform Inspector
    WaveformData extractWaveformPeaks(const std::string& filepath, int numBars = 128) const;

    // 4-Bus Mixing Console State (0=Master, 1=SFX, 2=Music, 3=UI)
    BusChannelState&       getBusState(int busIdx);
    const BusChannelState& getBusState(int busIdx) const;
    size_t                 getActiveVoiceCount() const;
    std::string            getBackendName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace Cogent::Audio
