#pragma once

#include <string>
#include <vector>
#include <memory>
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "../Core/EngineSettings.hpp"

namespace Cogent::Audio {

struct WaveformData {
    std::string        filepath;
    std::vector<float> peaks;         // Normalized 0..1 peak amplitudes per bar (Mono / Left)
    std::vector<float> peaksR;        // [FIX-29] True Right channel peaks when stereo (empty if mono)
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

// [FIX-29] Event-Driven Game Audio Cue (FMOD / Wwise / Unity Audio Bank style)
struct AudioEventCue {
    std::string              name          = "SFX_NewEvent";
    std::vector<std::string> clips;                         // 1+ clip paths (random variation when > 1)
    AudioBusType             bus           = AudioBusType::SFX;
    float                    volume        = 0.90f;         // 0..2
    float                    pitch         = 1.00f;         // 0.25..4.0
    float                    pitchVariance = 0.05f;         // Random +/- pitch jitter on each trigger
    bool                     loop          = false;
    bool                     spatial3D     = true;
    float                    minDistance   = 1.5f;
    float                    maxDistance   = 18.0f;
    float                    cooldownSec   = 0.0f;          // Minimum seconds between retriggers
    std::string              triggerTag    = "Manual / Luau"; // Metadata tag (Manual / OnAwake / OnCollision / AnimNotify)
    double                   lastPlayedSec = -1000.0;       // Runtime cooldown tracker (not serialized)
    int                      lastClipIndex = -1;            // Avoid immediate repeat on variation
};

// pImpl-isolated miniaudio 3D Spatial Audio Engine & 5-Bus Event Bank (Phase 8 + Fix-29)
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

    // [FIX-63] Real-Time Audio Occlusion (Jolt Raycast -> Biquad LPF 20kHz->800Hz) & Schroeder/Moorer Reverb Zones
    using AudioOcclusionRaycastFn = std::function<bool(const glm::vec3& fromPos, const glm::vec3& toPos)>;
    void  updateAudioOcclusion(
        float deltaTime,
        const std::vector<GameObject>& objects,
        const glm::vec3& listenerPos,
        const AudioOcclusionRaycastFn& isOccludedFn
    );
    void  setManualDSPParams(float lpfCutoffHz, float hpfCutoffHz, float reverbWet, float roomSize, float damping);
    float getActiveLpfCutoffHz() const;
    float getActiveHpfCutoffHz() const;
    float getActiveReverbWet() const;
    int   getLastOccludedSourceCount() const;
    bool  isDspChainReady() const;

    // [FIX-63] Offline Schroeder/Moorer 4-Comb + 2-AllPass Impulse Response Self-Test Helper
    static float RunSchroederImpulseTailEnergy(uint32_t sampleRate, float roomSize, float damping, uint32_t& outNanCount);

    // Immediate one-shot playback (callable from Luau Audio.play, Blueprint Play Sound & Settings Test Tone)
    bool playOneShot(
        const std::string& filepath,
        AudioBusType bus = AudioBusType::SFX,
        float volume = 1.0f,
        bool spatial3D = false,
        const glm::vec3& worldPos = glm::vec3(0.0f),
        float pitch = 1.0f,
        float minDistance = 1.5f,
        float maxDistance = 18.0f
    );

    // [FIX-29] Event-Driven Audio Bank API (Audio.playEvent / Blueprint / Scene Actors)
    bool playEvent(
        const std::string& eventName,
        float volumeScale = 1.0f,
        bool hasWorldPos = false,
        const glm::vec3& worldPos = glm::vec3(0.0f)
    );
    std::vector<AudioEventCue>&       getEventBank();
    const std::vector<AudioEventCue>& getEventBank() const;
    AudioEventCue*                    findEvent(const std::string& eventName);
    const AudioEventCue*              findEvent(const std::string& eventName) const;
    AudioEventCue&                    createEvent(const std::string& baseName);
    bool                              removeEvent(const std::string& eventName);
    bool                              saveEventBank(const std::string& filepath = "AudioAssets/audio_bank.json") const;
    bool                              loadEventBank(const std::string& filepath = "AudioAssets/audio_bank.json");
    std::string                       importAudioFile(const std::string& srcFilePath, const std::string& destDir = "AudioAssets");

    // Asset Browser Preview Voice (Audition clips in Audio Asset & Event Bank Studio)
    bool  previewPlay(const std::string& filepath, AudioBusType bus = AudioBusType::SFX, float volume = 0.9f, bool loop = false, float pitch = 1.0f);
    void  previewStop();
    bool  isPreviewPlaying() const;
    float getPreviewProgress() const; // 0..1 playhead fraction
    const std::string& getPreviewClipPath() const;

    // Decodes any .wav/.mp3/.flac/.ogg file into normalized peak bars (true L/R when stereo)
    WaveformData extractWaveformPeaks(const std::string& filepath, int numBars = 128) const;

    // 5-Bus Mixing State (0=Master, 1=SFX, 2=Music, 3=UI, 4=Ambient)
    static constexpr int kNumBuses = 5;
    BusChannelState&       getBusState(int busIdx);
    const BusChannelState& getBusState(int busIdx) const;
    size_t                 getActiveVoiceCount() const;
    std::string            getBackendName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace Cogent::Audio
