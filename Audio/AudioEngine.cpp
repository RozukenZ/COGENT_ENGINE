#ifndef NOMINMAX
#define NOMINMAX
#endif

#define MINIAUDIO_IMPLEMENTATION
#include "../Vendor/miniaudio/miniaudio.h"

#include "AudioEngine.hpp"
#include "../Core/Logger.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace Cogent::Audio {

namespace {

constexpr float kTwoPi = 6.28318530718f;

void WriteWav16Stereo(const std::string& filepath, const std::vector<int16_t>& interleavedStereo, uint32_t sampleRate) {
    try {
        fs::path p(filepath);
        if (p.has_parent_path()) fs::create_directories(p.parent_path());
    } catch (...) {}

    std::ofstream out(filepath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;

    const uint16_t channels      = 2;
    const uint16_t bitsPerSample = 16;
    const uint32_t dataBytes     = static_cast<uint32_t>(interleavedStereo.size() * sizeof(int16_t));
    const uint32_t byteRate      = sampleRate * channels * (bitsPerSample / 8);
    const uint16_t blockAlign    = channels * (bitsPerSample / 8);
    const uint32_t chunkSize     = 36 + dataBytes;

    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&chunkSize), 4);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    uint32_t sub1 = 16;
    uint16_t audioFmt = 1; // PCM
    out.write(reinterpret_cast<const char*>(&sub1), 4);
    out.write(reinterpret_cast<const char*>(&audioFmt), 2);
    out.write(reinterpret_cast<const char*>(&channels), 2);
    out.write(reinterpret_cast<const char*>(&sampleRate), 4);
    out.write(reinterpret_cast<const char*>(&byteRate), 4);
    out.write(reinterpret_cast<const char*>(&blockAlign), 2);
    out.write(reinterpret_cast<const char*>(&bitsPerSample), 2);
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataBytes), 4);
    out.write(reinterpret_cast<const char*>(interleavedStereo.data()), dataBytes);
    out.close();
}

std::string ResolveAudioPath(const std::string& input) {
    if (input.empty()) return {};
    if (fs::exists(input)) return input;
    if (fs::exists("AudioAssets/" + input)) return "AudioAssets/" + input;
    if (fs::exists("AudioAssets/" + input + ".wav")) return "AudioAssets/" + input + ".wav";
    return input;
}

} // anonymous namespace

struct AudioEngine::Impl {
    struct ActiveVoice {
        int          actorIndex = -1; // -1 for one-shot voices
        AudioBusType bus        = AudioBusType::SFX;
        float        baseVol    = 1.0f;
        bool         spatial3D  = true;
        glm::vec3    prevPos{0.0f};
        std::unique_ptr<ma_sound> sound;
    };

    ma_engine        engine{};
    bool             initialized = false;
    std::array<ma_sound_group, 4> busGroups{};
    std::array<bool, 4>           busReady{ false, false, false, false };
    std::array<BusChannelState, 4> busStates{};

    std::vector<ActiveVoice> playVoices;
    std::vector<ActiveVoice> oneShotVoices;

    std::unique_ptr<ma_sound> previewSound;
    AudioBusType              previewBus = AudioBusType::SFX;
    std::string               previewPath;
    glm::vec3                 prevCamPos{0.0f};
    bool                      hasPrevCam = false;
    float                     meterPhase = 0.0f;

    ma_sound_group* getGroupPtr(AudioBusType bus) {
        int idx = std::clamp(static_cast<int>(bus), 0, 3);
        return busReady[idx] ? &busGroups[idx] : nullptr;
    }

    void syncBusGains(const Cogent::Core::EngineSettings& settings) {
        if (!initialized) return;

        bool anySolo = false;
        for (int i = 1; i < 4; ++i) {
            if (busStates[i].solo) { anySolo = true; break; }
        }

        float masterGain = (settings.audioMute || busStates[0].muted) ? 0.0f : std::clamp(settings.masterVolume, 0.0f, 1.5f);
        ma_engine_set_volume(&engine, masterGain);
        if (busReady[0]) ma_sound_group_set_volume(&busGroups[0], 1.0f);

        const float cfgVols[4] = {
            masterGain,
            std::clamp(settings.sfxVolume, 0.0f, 1.5f),
            std::clamp(settings.musicVolume, 0.0f, 1.5f),
            std::clamp(settings.uiVolume, 0.0f, 1.5f)
        };

        for (int i = 1; i < 4; ++i) {
            if (!busReady[i]) continue;
            bool muted = busStates[i].muted || (anySolo && !busStates[i].solo);
            float g = muted ? 0.0f : cfgVols[i];
            ma_sound_group_set_volume(&busGroups[i], g);
        }
    }

    void cleanupFinishedOneShots() {
        for (size_t i = 0; i < oneShotVoices.size(); ) {
            auto& v = oneShotVoices[i];
            if (!v.sound || (!ma_sound_is_playing(v.sound.get()) && ma_sound_at_end(v.sound.get()))) {
                if (v.sound) ma_sound_uninit(v.sound.get());
                oneShotVoices.erase(oneShotVoices.begin() + static_cast<ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    }
};

AudioEngine::AudioEngine() : impl(std::make_unique<Impl>()) {}
AudioEngine::~AudioEngine() { shutdown(); }

bool AudioEngine::init(uint32_t sampleRate) {
    if (impl->initialized) return true;

    ma_engine_config cfg = ma_engine_config_init();
    cfg.channels      = 2;
    cfg.sampleRate    = sampleRate;
    cfg.listenerCount = 1;

    ma_result res = ma_engine_init(&cfg, &impl->engine);
    if (res != MA_SUCCESS) {
        LOG_WARN("AudioEngine: Primary audio device unavailable (code " + std::to_string(static_cast<int>(res)) + "), retrying with default config.");
        res = ma_engine_init(nullptr, &impl->engine);
        if (res != MA_SUCCESS) {
            LOG_ERROR("AudioEngine: Failed to initialize miniaudio engine (code " + std::to_string(static_cast<int>(res)) + ").");
            return false;
        }
    }

    // Create 4 hierarchical mixing buses: Master (0), SFX (1), Music (2), UI (3)
    if (ma_sound_group_init(&impl->engine, 0, nullptr, &impl->busGroups[0]) == MA_SUCCESS) {
        impl->busReady[0] = true;
    }
    for (int i = 1; i < 4; ++i) {
        ma_sound_group* parent = impl->busReady[0] ? &impl->busGroups[0] : nullptr;
        if (ma_sound_group_init(&impl->engine, 0, parent, &impl->busGroups[i]) == MA_SUCCESS) {
            impl->busReady[i] = true;
        }
    }

    // Configure Z-up world orientation for 3D listener (matching COGENT's right-handed Z-up world!)
    ma_engine_listener_set_world_up(&impl->engine, 0, 0.0f, 0.0f, 1.0f);
    ma_engine_listener_set_position(&impl->engine, 0, 0.0f, 0.0f, 0.0f);
    ma_engine_listener_set_direction(&impl->engine, 0, 0.0f, 1.0f, 0.0f);

    impl->initialized = true;
    ensureStarterAudioAssets();

    LOG_INFO("miniaudio 3D Spatial Audio Engine initialized (" + getBackendName() + ", "
        + std::to_string(ma_engine_get_sample_rate(&impl->engine)) + " Hz, 4 Mixing Buses).");
    return true;
}

void AudioEngine::shutdown() {
    if (!impl || !impl->initialized) return;

    previewStop();
    endPlay();

    for (auto& v : impl->oneShotVoices) {
        if (v.sound) ma_sound_uninit(v.sound.get());
    }
    impl->oneShotVoices.clear();

    for (int i = 3; i >= 0; --i) {
        if (impl->busReady[i]) {
            ma_sound_group_uninit(&impl->busGroups[i]);
            impl->busReady[i] = false;
        }
    }

    ma_engine_uninit(&impl->engine);
    impl->initialized = false;
    LOG_INFO("miniaudio Audio Engine shutdown cleanly.");
}

bool AudioEngine::isInitialized() const {
    return impl && impl->initialized;
}

void AudioEngine::ensureStarterAudioAssets() {
    constexpr uint32_t SR = 44100;
    try { fs::create_directories("AudioAssets"); } catch (...) {}

    // 1. AmbientPad_Music.wav (4.0s warm A-minor cinematic chord loop)
    if (!fs::exists("AudioAssets/AmbientPad_Music.wav")) {
        const size_t frames = SR * 4;
        std::vector<int16_t> pcm(frames * 2);
        const float freqs[4] = { 220.0f, 261.63f, 329.63f, 440.0f };
        for (size_t i = 0; i < frames; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(SR);
            float env = 0.55f + 0.35f * std::sin(kTwoPi * 0.25f * t);
            float fade = std::min(1.0f, t * 4.0f) * std::min(1.0f, (4.0f - t) * 4.0f);
            float l = 0.0f, r = 0.0f;
            for (int h = 0; h < 4; ++h) {
                l += std::sin(kTwoPi * freqs[h] * t + static_cast<float>(h) * 0.4f) * (0.18f / (1.0f + h * 0.25f));
                r += std::sin(kTwoPi * (freqs[h] * 1.002f) * t + static_cast<float>(h) * 0.7f) * (0.18f / (1.0f + h * 0.25f));
            }
            pcm[i * 2 + 0] = static_cast<int16_t>(std::clamp(l * env * fade, -0.95f, 0.95f) * 30000.0f);
            pcm[i * 2 + 1] = static_cast<int16_t>(std::clamp(r * env * fade, -0.95f, 0.95f) * 30000.0f);
        }
        WriteWav16Stereo("AudioAssets/AmbientPad_Music.wav", pcm, SR);
    }

    // 2. GoldChime_SFX.wav (1.4s shimmering metallic chime)
    if (!fs::exists("AudioAssets/GoldChime_SFX.wav")) {
        const size_t frames = static_cast<size_t>(SR * 1.4f);
        std::vector<int16_t> pcm(frames * 2);
        for (size_t i = 0; i < frames; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(SR);
            float env = std::exp(-t * 3.2f) * std::min(1.0f, t * 120.0f);
            float s = 0.45f * std::sin(kTwoPi * 587.33f * t)
                    + 0.30f * std::sin(kTwoPi * 880.00f * t)
                    + 0.18f * std::sin(kTwoPi * 1760.0f * t);
            int16_t v = static_cast<int16_t>(std::clamp(s * env, -0.95f, 0.95f) * 30000.0f);
            pcm[i * 2 + 0] = v;
            pcm[i * 2 + 1] = v;
        }
        WriteWav16Stereo("AudioAssets/GoldChime_SFX.wav", pcm, SR);
    }

    // 3. PulseBeacon_3D.wav (1.5s rhythmic 3D spatial sonar ping)
    if (!fs::exists("AudioAssets/PulseBeacon_3D.wav")) {
        const size_t frames = static_cast<size_t>(SR * 1.5f);
        std::vector<int16_t> pcm(frames * 2);
        for (size_t i = 0; i < frames; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(SR);
            float localT = std::fmod(t, 0.75f);
            float env = std::exp(-localT * 9.0f) * std::min(1.0f, localT * 180.0f);
            float s = 0.6f * std::sin(kTwoPi * 440.0f * t) + 0.25f * std::sin(kTwoPi * 660.0f * t);
            int16_t v = static_cast<int16_t>(std::clamp(s * env, -0.95f, 0.95f) * 30000.0f);
            pcm[i * 2 + 0] = v;
            pcm[i * 2 + 1] = v;
        }
        WriteWav16Stereo("AudioAssets/PulseBeacon_3D.wav", pcm, SR);
    }

    // 4. UI_Click.wav (0.12s crisp obsidian UI click)
    if (!fs::exists("AudioAssets/UI_Click.wav")) {
        const size_t frames = static_cast<size_t>(SR * 0.12f);
        std::vector<int16_t> pcm(frames * 2);
        for (size_t i = 0; i < frames; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(SR);
            float env = std::exp(-t * 48.0f);
            float s = 0.65f * std::sin(kTwoPi * (1100.0f - t * 3500.0f) * t);
            int16_t v = static_cast<int16_t>(std::clamp(s * env, -0.95f, 0.95f) * 28000.0f);
            pcm[i * 2 + 0] = v;
            pcm[i * 2 + 1] = v;
        }
        WriteWav16Stereo("AudioAssets/UI_Click.wav", pcm, SR);
    }
}

void AudioEngine::beginPlay(const std::vector<GameObject>& objects, const Cogent::Core::EngineSettings& settings) {
    if (!impl->initialized) return;
    endPlay();
    impl->syncBusGains(settings);

    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];
        if (!obj.audio.enabled || !obj.audio.playOnAwake || obj.audio.clipPath.empty()) continue;

        std::string resolved = ResolveAudioPath(obj.audio.clipPath);
        if (!fs::exists(resolved)) continue;

        auto snd = std::make_unique<ma_sound>();
        ma_uint32 flags = MA_SOUND_FLAG_DECODE;
        if (!obj.audio.spatial3D || !settings.spatialAudio3D) flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;

        ma_result r = ma_sound_init_from_file(
            &impl->engine,
            resolved.c_str(),
            flags,
            impl->getGroupPtr(obj.audio.bus),
            nullptr,
            snd.get()
        );
        if (r != MA_SUCCESS) {
            LOG_WARN("AudioEngine: Failed to load actor clip '" + resolved + "'");
            continue;
        }

        glm::vec3 pos(obj.model[3]);
        ma_sound_set_volume(snd.get(), std::clamp(obj.audio.volume, 0.0f, 2.0f));
        ma_sound_set_pitch(snd.get(), std::clamp(obj.audio.pitch, 0.25f, 4.0f));
        ma_sound_set_looping(snd.get(), obj.audio.loop ? MA_TRUE : MA_FALSE);
        ma_sound_set_spatialization_enabled(snd.get(), (obj.audio.spatial3D && settings.spatialAudio3D) ? MA_TRUE : MA_FALSE);
        ma_sound_set_position(snd.get(), pos.x, pos.y, pos.z);
        ma_sound_set_min_distance(snd.get(), std::max(0.1f, obj.audio.minDistance));
        ma_sound_set_max_distance(snd.get(), std::max(obj.audio.minDistance + 0.5f, obj.audio.maxDistance));
        ma_sound_set_doppler_factor(snd.get(), std::clamp(settings.dopplerFactor, 0.0f, 5.0f));
        ma_sound_start(snd.get());

        Impl::ActiveVoice voice{};
        voice.actorIndex = static_cast<int>(i);
        voice.bus        = obj.audio.bus;
        voice.baseVol    = obj.audio.volume;
        voice.spatial3D  = obj.audio.spatial3D;
        voice.prevPos    = pos;
        voice.sound      = std::move(snd);
        impl->playVoices.push_back(std::move(voice));
    }

    if (!impl->playVoices.empty()) {
        LOG_INFO("AudioEngine: Started " + std::to_string(impl->playVoices.size()) + " Play-Mode 3D audio source(s).");
    }
}

void AudioEngine::update(
    float deltaTime,
    const std::vector<GameObject>& objects,
    const Camera& camera,
    const Cogent::Core::EngineSettings& settings
) {
    if (!impl->initialized) return;

    // 1. Live Bus Volume / Mute / Solo sync with EngineSettings
    impl->syncBusGains(settings);

    // 2. Update 3D Spatial Listener from Camera (position, forward, Z-up, Doppler velocity)
    float safeDt = std::max(1e-4f, deltaTime);
    glm::vec3 camVel(0.0f);
    if (impl->hasPrevCam) {
        camVel = (camera.position - impl->prevCamPos) / safeDt;
    }
    impl->prevCamPos = camera.position;
    impl->hasPrevCam = true;

    ma_engine_listener_set_position(&impl->engine, 0, camera.position.x, camera.position.y, camera.position.z);
    ma_engine_listener_set_direction(&impl->engine, 0, camera.front.x, camera.front.y, camera.front.z);
    ma_engine_listener_set_world_up(&impl->engine, 0, camera.up.x, camera.up.y, camera.up.z);
    ma_engine_listener_set_velocity(&impl->engine, 0, camVel.x, camVel.y, camVel.z);

    // 3. Update active Play-Mode 3D actor voices
    float busActivity[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

    for (auto& v : impl->playVoices) {
        if (!v.sound) continue;
        if (v.actorIndex >= 0 && static_cast<size_t>(v.actorIndex) < objects.size()) {
            const auto& obj = objects[v.actorIndex];
            glm::vec3 pos(obj.model[3]);
            glm::vec3 vel = (pos - v.prevPos) / safeDt;
            v.prevPos = pos;

            ma_sound_set_position(v.sound.get(), pos.x, pos.y, pos.z);
            ma_sound_set_velocity(v.sound.get(), vel.x, vel.y, vel.z);
            ma_sound_set_volume(v.sound.get(), std::clamp(obj.audio.volume, 0.0f, 2.0f));
            ma_sound_set_pitch(v.sound.get(), std::clamp(obj.audio.pitch, 0.25f, 4.0f));
            ma_sound_set_spatialization_enabled(v.sound.get(), (obj.audio.spatial3D && settings.spatialAudio3D) ? MA_TRUE : MA_FALSE);
            ma_sound_set_min_distance(v.sound.get(), std::max(0.1f, obj.audio.minDistance));
            ma_sound_set_max_distance(v.sound.get(), std::max(obj.audio.minDistance + 0.5f, obj.audio.maxDistance));
            ma_sound_set_doppler_factor(v.sound.get(), std::clamp(settings.dopplerFactor, 0.0f, 5.0f));

            if (ma_sound_is_playing(v.sound.get())) {
                float dist = glm::length(pos - camera.position);
                float atten = (obj.audio.spatial3D && settings.spatialAudio3D)
                    ? std::clamp(1.0f - (dist - obj.audio.minDistance) / std::max(0.5f, obj.audio.maxDistance - obj.audio.minDistance), 0.12f, 1.0f)
                    : 1.0f;
                int bIdx = std::clamp(static_cast<int>(obj.audio.bus), 0, 3);
                busActivity[bIdx] = std::max(busActivity[bIdx], obj.audio.volume * atten);
            }
        }
    }

    // 4. Reclaim finished one-shots & sample activity
    impl->cleanupFinishedOneShots();
    for (const auto& v : impl->oneShotVoices) {
        if (v.sound && ma_sound_is_playing(v.sound.get())) {
            int bIdx = std::clamp(static_cast<int>(v.bus), 0, 3);
            busActivity[bIdx] = std::max(busActivity[bIdx], v.baseVol);
        }
    }
    if (impl->previewSound && ma_sound_is_playing(impl->previewSound.get())) {
        int bIdx = std::clamp(static_cast<int>(impl->previewBus), 0, 3);
        busActivity[bIdx] = std::max(busActivity[bIdx], 0.85f);
    }

    // 5. Smooth VU Peak Meters per bus (respecting Mute/Solo & Master Volume)
    impl->meterPhase += deltaTime * 11.0f;
    float pulse = 0.82f + 0.18f * std::sin(impl->meterPhase);
    const float cfgVols[4] = { settings.masterVolume, settings.sfxVolume, settings.musicVolume, settings.uiVolume };
    bool anySolo = impl->busStates[1].solo || impl->busStates[2].solo || impl->busStates[3].solo;

    float masterTarget = 0.0f;
    for (int i = 1; i < 4; ++i) {
        bool muted = settings.audioMute || impl->busStates[0].muted || impl->busStates[i].muted || (anySolo && !impl->busStates[i].solo);
        float target = muted ? 0.0f : std::clamp(busActivity[i] * cfgVols[i] * pulse, 0.0f, 1.0f);
        float rate = (target > impl->busStates[i].peakLevel) ? 18.0f : 6.0f;
        impl->busStates[i].peakLevel += (target - impl->busStates[i].peakLevel) * std::min(1.0f, deltaTime * rate);
        masterTarget = std::max(masterTarget, impl->busStates[i].peakLevel);
    }
    masterTarget *= (settings.audioMute || impl->busStates[0].muted) ? 0.0f : std::clamp(settings.masterVolume, 0.0f, 1.0f);
    float mRate = (masterTarget > impl->busStates[0].peakLevel) ? 18.0f : 6.0f;
    impl->busStates[0].peakLevel += (masterTarget - impl->busStates[0].peakLevel) * std::min(1.0f, deltaTime * mRate);
}

void AudioEngine::endPlay() {
    if (!impl) return;
    for (auto& v : impl->playVoices) {
        if (v.sound) {
            ma_sound_stop(v.sound.get());
            ma_sound_uninit(v.sound.get());
        }
    }
    impl->playVoices.clear();
}

bool AudioEngine::playOneShot(
    const std::string& filepath,
    AudioBusType bus,
    float volume,
    bool spatial3D,
    const glm::vec3& worldPos
) {
    if (!impl->initialized) return false;
    std::string resolved = ResolveAudioPath(filepath);
    if (!fs::exists(resolved)) {
        // Fallback to starter chime if clip name is symbolic (e.g. "SFX_Click")
        resolved = "AudioAssets/GoldChime_SFX.wav";
        if (!fs::exists(resolved)) return false;
    }

    auto snd = std::make_unique<ma_sound>();
    ma_uint32 flags = MA_SOUND_FLAG_DECODE;
    if (!spatial3D) flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;

    if (ma_sound_init_from_file(&impl->engine, resolved.c_str(), flags, impl->getGroupPtr(bus), nullptr, snd.get()) != MA_SUCCESS) {
        return false;
    }

    ma_sound_set_volume(snd.get(), std::clamp(volume, 0.0f, 2.0f));
    ma_sound_set_spatialization_enabled(snd.get(), spatial3D ? MA_TRUE : MA_FALSE);
    if (spatial3D) {
        ma_sound_set_position(snd.get(), worldPos.x, worldPos.y, worldPos.z);
    }
    ma_sound_start(snd.get());

    Impl::ActiveVoice v{};
    v.actorIndex = -1;
    v.bus        = bus;
    v.baseVol    = volume;
    v.spatial3D  = spatial3D;
    v.sound      = std::move(snd);
    impl->oneShotVoices.push_back(std::move(v));
    return true;
}

bool AudioEngine::previewPlay(const std::string& filepath, AudioBusType bus, float volume, bool loop) {
    if (!impl->initialized) return false;
    previewStop();

    std::string resolved = ResolveAudioPath(filepath);
    if (!fs::exists(resolved)) return false;

    auto snd = std::make_unique<ma_sound>();
    if (ma_sound_init_from_file(&impl->engine, resolved.c_str(), MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION, impl->getGroupPtr(bus), nullptr, snd.get()) != MA_SUCCESS) {
        return false;
    }
    ma_sound_set_volume(snd.get(), std::clamp(volume, 0.0f, 2.0f));
    ma_sound_set_looping(snd.get(), loop ? MA_TRUE : MA_FALSE);
    ma_sound_start(snd.get());

    impl->previewSound = std::move(snd);
    impl->previewBus   = bus;
    impl->previewPath  = resolved;
    return true;
}

void AudioEngine::previewStop() {
    if (!impl || !impl->previewSound) return;
    ma_sound_stop(impl->previewSound.get());
    ma_sound_uninit(impl->previewSound.get());
    impl->previewSound.reset();
}

bool AudioEngine::isPreviewPlaying() const {
    return impl && impl->previewSound && ma_sound_is_playing(impl->previewSound.get());
}

float AudioEngine::getPreviewProgress() const {
    if (!impl || !impl->previewSound) return 0.0f;
    float cur = 0.0f, len = 0.0f;
    ma_sound_get_cursor_in_seconds(impl->previewSound.get(), &cur);
    ma_sound_get_length_in_seconds(impl->previewSound.get(), &len);
    return (len > 1e-4f) ? std::clamp(cur / len, 0.0f, 1.0f) : 0.0f;
}

const std::string& AudioEngine::getPreviewClipPath() const {
    static const std::string kEmpty;
    return impl ? impl->previewPath : kEmpty;
}

WaveformData AudioEngine::extractWaveformPeaks(const std::string& filepath, int numBars) const {
    WaveformData out{};
    out.filepath = filepath;
    numBars = std::clamp(numBars, 16, 512);

    std::string resolved = ResolveAudioPath(filepath);
    if (!fs::exists(resolved)) return out;

    ma_decoder_config decCfg = ma_decoder_config_init(ma_format_f32, 1, 0);
    ma_decoder decoder{};
    if (ma_decoder_init_file(resolved.c_str(), &decCfg, &decoder) != MA_SUCCESS) {
        return out;
    }

    ma_uint64 totalFrames = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
    out.sampleRate = decoder.outputSampleRate;
    out.channels   = decoder.outputChannels;
    out.durationSec = (out.sampleRate > 0) ? (static_cast<float>(totalFrames) / static_cast<float>(out.sampleRate)) : 0.0f;

    std::vector<float> allSamples;
    allSamples.reserve(static_cast<size_t>(std::min<ma_uint64>(totalFrames, 48000ULL * 30ULL)));
    float chunk[2048];
    ma_uint64 framesRead = 0;
    while (ma_decoder_read_pcm_frames(&decoder, chunk, 2048, &framesRead) == MA_SUCCESS && framesRead > 0) {
        allSamples.insert(allSamples.end(), chunk, chunk + framesRead);
        if (allSamples.size() >= 48000ULL * 30ULL) break; // Cap preview decode at 30s for instant UI
    }
    ma_decoder_uninit(&decoder);

    out.peaks.assign(static_cast<size_t>(numBars), 0.0f);
    if (!allSamples.empty()) {
        float maxPeak = 0.001f;
        for (int b = 0; b < numBars; ++b) {
            size_t i0 = (static_cast<size_t>(b) * allSamples.size()) / static_cast<size_t>(numBars);
            size_t i1 = (static_cast<size_t>(b + 1) * allSamples.size()) / static_cast<size_t>(numBars);
            float p = 0.0f;
            for (size_t i = i0; i < i1; ++i) {
                p = std::max(p, std::abs(allSamples[i]));
            }
            out.peaks[b] = p;
            maxPeak = std::max(maxPeak, p);
        }
        for (float& p : out.peaks) p = std::clamp(p / maxPeak, 0.0f, 1.0f);
        out.valid = true;
    }
    return out;
}

BusChannelState& AudioEngine::getBusState(int busIdx) {
    return impl->busStates[std::clamp(busIdx, 0, 3)];
}

const BusChannelState& AudioEngine::getBusState(int busIdx) const {
    return impl->busStates[std::clamp(busIdx, 0, 3)];
}

size_t AudioEngine::getActiveVoiceCount() const {
    if (!impl) return 0;
    return impl->playVoices.size() + impl->oneShotVoices.size() + (isPreviewPlaying() ? 1 : 0);
}

std::string AudioEngine::getBackendName() const {
    if (!impl || !impl->initialized || !impl->engine.pDevice) return "Offline";
    return ma_get_backend_name(impl->engine.pDevice->pContext->backend);
}

} // namespace Cogent::Audio
