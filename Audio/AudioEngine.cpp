#ifndef NOMINMAX
#define NOMINMAX
#endif

#define MINIAUDIO_IMPLEMENTATION
#include "../Vendor/miniaudio/miniaudio.h"

#include "AudioEngine.hpp"
#include "../Core/Logger.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>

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

// [FIX-29] Minimal self-contained JSON helpers for AudioAssets/audio_bank.json
std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

const char* AudioBusToString(AudioBusType b) {
    switch (b) {
        case AudioBusType::Master:  return "Master";
        case AudioBusType::SFX:     return "SFX";
        case AudioBusType::Music:   return "Music";
        case AudioBusType::UI:      return "UI";
        case AudioBusType::Ambient: return "Ambient";
        default:                    return "SFX";
    }
}

AudioBusType StringToAudioBus(const std::string& s) {
    if (s == "Master")  return AudioBusType::Master;
    if (s == "Music")   return AudioBusType::Music;
    if (s == "UI")      return AudioBusType::UI;
    if (s == "Ambient") return AudioBusType::Ambient;
    return AudioBusType::SFX;
}

// Lightweight parser for our known audio_bank.json schema
struct MiniJsonCursor {
    const std::string& src;
    size_t pos = 0;

    void skipWs() {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n' || src[pos] == '\r')) ++pos;
    }
    bool consume(char c) {
        skipWs();
        if (pos < src.size() && src[pos] == c) { ++pos; return true; }
        return false;
    }
    bool peek(char c) {
        skipWs();
        return pos < src.size() && src[pos] == c;
    }
    bool parseString(std::string& out) {
        skipWs();
        if (pos >= src.size() || src[pos] != '\"') return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '\\' && pos < src.size()) {
                char e = src[pos++];
                if (e == 'n') out.push_back('\n');
                else if (e == 'r') out.push_back('\r');
                else if (e == 't') out.push_back('\t');
                else out.push_back(e);
            } else if (c == '\"') {
                return true;
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool parseNumber(float& out) {
        skipWs();
        size_t start = pos;
        if (pos < src.size() && (src[pos] == '-' || src[pos] == '+')) ++pos;
        while (pos < src.size() && ((src[pos] >= '0' && src[pos] <= '9') || src[pos] == '.' || src[pos] == 'e' || src[pos] == 'E' || src[pos] == '-' || src[pos] == '+')) {
            if ((src[pos] == '-' || src[pos] == '+') && pos > start && src[pos - 1] != 'e' && src[pos - 1] != 'E') break;
            ++pos;
        }
        if (pos == start) return false;
        try { out = std::stof(src.substr(start, pos - start)); return true; } catch (...) { return false; }
    }
    bool parseBool(bool& out) {
        skipWs();
        if (src.compare(pos, 4, "true") == 0)  { pos += 4; out = true;  return true; }
        if (src.compare(pos, 5, "false") == 0) { pos += 5; out = false; return true; }
        return false;
    }
    void skipValue() {
        skipWs();
        if (pos >= src.size()) return;
        if (src[pos] == '\"') { std::string tmp; parseString(tmp); return; }
        if (src[pos] == '{') {
            int depth = 0;
            bool inStr = false;
            while (pos < src.size()) {
                char c = src[pos++];
                if (c == '\\' && inStr && pos < src.size()) { ++pos; continue; }
                if (c == '\"') inStr = !inStr;
                else if (!inStr && c == '{') ++depth;
                else if (!inStr && c == '}' && --depth == 0) break;
            }
            return;
        }
        if (src[pos] == '[') {
            int depth = 0;
            bool inStr = false;
            while (pos < src.size()) {
                char c = src[pos++];
                if (c == '\\' && inStr && pos < src.size()) { ++pos; continue; }
                if (c == '\"') inStr = !inStr;
                else if (!inStr && c == '[') ++depth;
                else if (!inStr && c == ']' && --depth == 0) break;
            }
            return;
        }
        while (pos < src.size() && src[pos] != ',' && src[pos] != '}' && src[pos] != ']') ++pos;
    }
};

double NowSeconds() {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return std::chrono::duration<double>(clock::now() - t0).count();
}

// ============================================================================
// [FIX-63] SCHROEDER / MOORER REVERB DSP (4 Parallel Damped Combs + 2 Series AllPass)
// ============================================================================
struct DampedCombFilter {
    std::vector<float> buf;
    size_t             idx   = 0;
    float              lpOut = 0.0f;

    void init(size_t delaySamples) {
        buf.assign(std::max<size_t>(16u, delaySamples), 0.0f);
        idx   = 0;
        lpOut = 0.0f;
    }

    float process(float in, float feedback, float damping) {
        float delayed = buf[idx];
        lpOut = delayed * (1.0f - damping) + lpOut * damping;
        float nextVal = in + lpOut * feedback;
        if (!std::isfinite(nextVal)) nextVal = 0.0f;
        buf[idx] = nextVal;
        if (++idx >= buf.size()) idx = 0;
        return delayed;
    }
};

struct AllPassFilter {
    std::vector<float> buf;
    size_t             idx = 0;

    void init(size_t delaySamples) {
        buf.assign(std::max<size_t>(8u, delaySamples), 0.0f);
        idx = 0;
    }

    float process(float in, float gain = 0.5f) {
        float delayed = buf[idx];
        float out     = -in + delayed;
        float nextVal = in + delayed * gain;
        if (!std::isfinite(nextVal)) nextVal = 0.0f;
        buf[idx] = nextVal;
        if (++idx >= buf.size()) idx = 0;
        return out;
    }
};

struct SchroederReverbProcessor {
    // Classic Schroeder/Moorer mutually-prime delay times (ms) for 2 stereo channels
    static constexpr float kCombMs[4]    = { 29.7f, 37.1f, 41.1f, 43.7f };
    static constexpr float kAllPassMs[2] = {  5.0f,  1.7f };

    DampedCombFilter combsL[4];
    DampedCombFilter combsR[4];
    AllPassFilter    apL[2];
    AllPassFilter    apR[2];

    std::atomic<float> wetMix{ 0.0f };
    std::atomic<float> roomSize{ 0.72f };
    std::atomic<float> damping{ 0.35f };
    bool               ready = false;

    void init(uint32_t sampleRate) {
        float sr = static_cast<float>(std::max<uint32_t>(8000u, sampleRate));
        for (int i = 0; i < 4; ++i) {
            size_t n = static_cast<size_t>(kCombMs[i] * 0.001f * sr);
            combsL[i].init(n);
            combsR[i].init(n + 23u); // Stereo width offset
        }
        for (int i = 0; i < 2; ++i) {
            size_t n = static_cast<size_t>(kAllPassMs[i] * 0.001f * sr);
            apL[i].init(n);
            apR[i].init(n + 11u);
        }
        ready = true;
    }

    void processStereoInterleaved(const float* inBuf, float* outBuf, uint32_t frameCount) {
        const float wet = std::clamp(wetMix.load(std::memory_order_relaxed), 0.0f, 1.0f);
        if (!ready || wet <= 1e-4f) {
            if (inBuf != outBuf) {
                std::memcpy(outBuf, inBuf, static_cast<size_t>(frameCount) * 2u * sizeof(float));
            }
            return;
        }
        const float fb   = std::clamp(0.40f + roomSize.load(std::memory_order_relaxed) * 0.52f, 0.20f, 0.94f);
        const float damp = std::clamp(damping.load(std::memory_order_relaxed), 0.0f, 0.92f);
        const float dry  = 1.0f - wet * 0.45f;

        for (uint32_t f = 0; f < frameCount; ++f) {
            const float inL = inBuf[f * 2 + 0];
            const float inR = inBuf[f * 2 + 1];
            const float monoIn = (inL + inR) * 0.35f;

            float sumL = 0.0f, sumR = 0.0f;
            for (int c = 0; c < 4; ++c) {
                sumL += combsL[c].process(monoIn, fb, damp);
                sumR += combsR[c].process(monoIn, fb, damp);
            }
            sumL *= 0.25f;
            sumR *= 0.25f;

            for (int a = 0; a < 2; ++a) {
                sumL = apL[a].process(sumL, 0.5f);
                sumR = apR[a].process(sumR, 0.5f);
            }

            outBuf[f * 2 + 0] = std::clamp(inL * dry + sumL * wet, -2.0f, 2.0f);
            outBuf[f * 2 + 1] = std::clamp(inR * dry + sumR * wet, -2.0f, 2.0f);
        }
    }
};

struct SchroederReverbNode {
    ma_node_base              base{};
    SchroederReverbProcessor* dsp = nullptr;
};

void SchroederReverbNodeProcess(
    ma_node*        pNode,
    const float**   ppFramesIn,
    ma_uint32*      pFrameCountIn,
    float**         ppFramesOut,
    ma_uint32*      pFrameCountOut
) {
    auto* rv = reinterpret_cast<SchroederReverbNode*>(pNode);
    const ma_uint32 frames = *pFrameCountOut;
    if (!ppFramesIn || !ppFramesIn[0] || !ppFramesOut || !ppFramesOut[0]) return;
    if (rv && rv->dsp) {
        rv->dsp->processStereoInterleaved(ppFramesIn[0], ppFramesOut[0], frames);
    } else if (ppFramesIn[0] != ppFramesOut[0]) {
        std::memcpy(ppFramesOut[0], ppFramesIn[0], static_cast<size_t>(frames) * 2u * sizeof(float));
    }
    if (pFrameCountIn) *pFrameCountIn = frames;
}

static ma_node_vtable gSchroederReverbVtable = {
    SchroederReverbNodeProcess,
    nullptr,
    1, // 1 input bus
    1, // 1 output bus
    0
};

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
    // [OLD CODE] std::array<ma_sound_group, 4> busGroups{};
    // [OLD CODE] std::array<bool, 4>           busReady{ false, false, false, false };
    // [OLD CODE] std::array<BusChannelState, 4> busStates{};
    std::array<ma_sound_group, AudioEngine::kNumBuses> busGroups{};
    std::array<bool, AudioEngine::kNumBuses>           busReady{ false, false, false, false, false };
    std::array<BusChannelState, AudioEngine::kNumBuses> busStates{};

    std::vector<AudioEventCue> eventBank;
    std::mt19937               rng{ 0xC06E47u };

    std::vector<ActiveVoice> playVoices;
    std::vector<ActiveVoice> oneShotVoices;

    std::unique_ptr<ma_sound> previewSound;
    AudioBusType              previewBus = AudioBusType::SFX;
    std::string               previewPath;
    glm::vec3                 prevCamPos{0.0f};
    bool                      hasPrevCam = false;
    float                     meterPhase = 0.0f;

    // [FIX-63] Real-Time DSP Graph Chain: MasterBus -> Biquad LPF -> Biquad HPF -> Schroeder Reverb -> Endpoint
    ma_lpf_node              lpfNode{};
    ma_hpf_node              hpfNode{};
    SchroederReverbNode      reverbNode{};
    SchroederReverbProcessor reverbDsp{};
    bool                     lpfReady     = false;
    bool                     hpfReady     = false;
    bool                     reverbReady  = false;
    uint32_t                 sampleRateHz = 48000;
    float                    activeLpfHz  = 20000.0f;
    float                    activeHpfHz  = 20.0f;
    float                    appliedLpfHz = 20000.0f;
    float                    appliedHpfHz = 20.0f;
    int                      lastOccludedSources = 0;

    ma_sound_group* getGroupPtr(AudioBusType bus) {
        int idx = std::clamp(static_cast<int>(bus), 0, AudioEngine::kNumBuses - 1);
        return busReady[idx] ? &busGroups[idx] : nullptr;
    }

    void syncBusGains(const Cogent::Core::EngineSettings& settings) {
        if (!initialized) return;

        bool anySolo = false;
        for (int i = 1; i < AudioEngine::kNumBuses; ++i) {
            if (busStates[i].solo) { anySolo = true; break; }
        }

        float masterGain = (settings.audioMute || busStates[0].muted) ? 0.0f : std::clamp(settings.masterVolume, 0.0f, 1.5f);
        ma_engine_set_volume(&engine, masterGain);
        if (busReady[0]) ma_sound_group_set_volume(&busGroups[0], 1.0f);

        const float cfgVols[AudioEngine::kNumBuses] = {
            masterGain,
            std::clamp(settings.sfxVolume, 0.0f, 1.5f),
            std::clamp(settings.musicVolume, 0.0f, 1.5f),
            std::clamp(settings.uiVolume, 0.0f, 1.5f),
            std::clamp(settings.ambientVolume, 0.0f, 1.5f)
        };

        for (int i = 1; i < AudioEngine::kNumBuses; ++i) {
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

    // Create 5 hierarchical mixing buses: Master (0), SFX (1), Music (2), UI (3), Ambient (4)
    if (ma_sound_group_init(&impl->engine, 0, nullptr, &impl->busGroups[0]) == MA_SUCCESS) {
        impl->busReady[0] = true;
    }
    for (int i = 1; i < AudioEngine::kNumBuses; ++i) {
        ma_sound_group* parent = impl->busReady[0] ? &impl->busGroups[0] : nullptr;
        if (ma_sound_group_init(&impl->engine, 0, parent, &impl->busGroups[i]) == MA_SUCCESS) {
            impl->busReady[i] = true;
        }
    }

    // [FIX-63] Attach Real-Time DSP Chain: MasterBus -> ma_lpf_node -> ma_hpf_node -> SchroederReverbNode -> Endpoint
    impl->sampleRateHz = ma_engine_get_sample_rate(&impl->engine);
    ma_node_graph* graph = ma_engine_get_node_graph(&impl->engine);
    ma_node* endpoint    = ma_engine_get_endpoint(&impl->engine);
    if (impl->busReady[0] && graph && endpoint) {
        const ma_uint32 ch = ma_engine_get_channels(&impl->engine);
        ma_lpf_node_config lpfCfg = ma_lpf_node_config_init(ch, impl->sampleRateHz, 20000.0, 2);
        if (ma_lpf_node_init(graph, &lpfCfg, nullptr, &impl->lpfNode) == MA_SUCCESS) {
            impl->lpfReady = true;
        }
        ma_hpf_node_config hpfCfg = ma_hpf_node_config_init(ch, impl->sampleRateHz, 20.0, 2);
        if (ma_hpf_node_init(graph, &hpfCfg, nullptr, &impl->hpfNode) == MA_SUCCESS) {
            impl->hpfReady = true;
        }
        impl->reverbDsp.init(impl->sampleRateHz);
        impl->reverbNode.dsp = &impl->reverbDsp;
        ma_uint32 inCh[1]  = { ch };
        ma_uint32 outCh[1] = { ch };
        ma_node_config rvCfg = ma_node_config_init();
        rvCfg.vtable          = &gSchroederReverbVtable;
        rvCfg.pInputChannels  = inCh;
        rvCfg.pOutputChannels = outCh;
        if (ma_node_init(graph, &rvCfg, nullptr, &impl->reverbNode) == MA_SUCCESS) {
            impl->reverbReady = true;
        }

        if (impl->lpfReady && impl->hpfReady && impl->reverbReady) {
            ma_node_attach_output_bus(&impl->busGroups[0], 0, &impl->lpfNode, 0);
            ma_node_attach_output_bus(&impl->lpfNode,      0, &impl->hpfNode, 0);
            ma_node_attach_output_bus(&impl->hpfNode,      0, &impl->reverbNode, 0);
            ma_node_attach_output_bus(&impl->reverbNode,   0, endpoint, 0);
        }
    }

    // Configure Z-up world orientation for 3D listener (matching COGENT's right-handed Z-up world!)
    ma_engine_listener_set_world_up(&impl->engine, 0, 0.0f, 0.0f, 1.0f);
    ma_engine_listener_set_position(&impl->engine, 0, 0.0f, 0.0f, 0.0f);
    ma_engine_listener_set_direction(&impl->engine, 0, 0.0f, 1.0f, 0.0f);

    impl->initialized = true;
    ensureStarterAudioAssets();
    loadEventBank("AudioAssets/audio_bank.json");

    LOG_INFO("miniaudio 3D Spatial Audio Engine initialized (" + getBackendName() + ", "
        + std::to_string(ma_engine_get_sample_rate(&impl->engine)) + " Hz, 5 Mixing Buses, "
        + std::to_string(impl->eventBank.size()) + " Event Cues).");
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

    for (int i = AudioEngine::kNumBuses - 1; i >= 0; --i) {
        if (impl->busReady[i]) {
            ma_sound_group_uninit(&impl->busGroups[i]);
            impl->busReady[i] = false;
        }
    }

    if (impl->reverbReady) { ma_node_uninit(&impl->reverbNode, nullptr); impl->reverbReady = false; }
    if (impl->hpfReady)    { ma_hpf_node_uninit(&impl->hpfNode, nullptr); impl->hpfReady = false; }
    if (impl->lpfReady)    { ma_lpf_node_uninit(&impl->lpfNode, nullptr); impl->lpfReady = false; }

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
        if (!obj.audio.enabled || !obj.audio.playOnAwake) continue;

        std::string chosenClip = obj.audio.clipPath;
        float pitchVal = obj.audio.pitch;
        if (!obj.audio.eventName.empty()) {
            if (const auto* ev = findEvent(obj.audio.eventName)) {
                if (!ev->clips.empty()) {
                    size_t idx = (ev->clips.size() > 1)
                        ? (impl->rng() % ev->clips.size())
                        : 0;
                    chosenClip = ev->clips[idx];
                }
                if (ev->pitchVariance > 1e-4f) {
                    std::uniform_real_distribution<float> dist(-ev->pitchVariance, ev->pitchVariance);
                    pitchVal = std::clamp(pitchVal + dist(impl->rng), 0.25f, 4.0f);
                }
            }
        }
        if (chosenClip.empty()) continue;

        std::string resolved = ResolveAudioPath(chosenClip);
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
        // [OLD CODE] ma_sound_set_pitch(snd.get(), std::clamp(obj.audio.pitch, 0.25f, 4.0f));
        ma_sound_set_pitch(snd.get(), std::clamp(pitchVal, 0.25f, 4.0f));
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
    float busActivity[AudioEngine::kNumBuses] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };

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
                int bIdx = std::clamp(static_cast<int>(obj.audio.bus), 0, AudioEngine::kNumBuses - 1);
                busActivity[bIdx] = std::max(busActivity[bIdx], obj.audio.volume * atten);
            }
        }
    }

    // 4. Reclaim finished one-shots & sample activity
    impl->cleanupFinishedOneShots();
    for (const auto& v : impl->oneShotVoices) {
        if (v.sound && ma_sound_is_playing(v.sound.get())) {
            int bIdx = std::clamp(static_cast<int>(v.bus), 0, AudioEngine::kNumBuses - 1);
            busActivity[bIdx] = std::max(busActivity[bIdx], v.baseVol);
        }
    }
    if (impl->previewSound && ma_sound_is_playing(impl->previewSound.get())) {
        int bIdx = std::clamp(static_cast<int>(impl->previewBus), 0, AudioEngine::kNumBuses - 1);
        busActivity[bIdx] = std::max(busActivity[bIdx], 0.85f);
    }

    // 5. Smooth VU Peak Meters per bus (respecting Mute/Solo & Master Volume)
    impl->meterPhase += deltaTime * 11.0f;
    float pulse = 0.82f + 0.18f * std::sin(impl->meterPhase);
    const float cfgVols[AudioEngine::kNumBuses] = {
        settings.masterVolume, settings.sfxVolume, settings.musicVolume, settings.uiVolume, settings.ambientVolume
    };
    bool anySolo = false;
    for (int i = 1; i < AudioEngine::kNumBuses; ++i) {
        if (impl->busStates[i].solo) { anySolo = true; break; }
    }

    float masterTarget = 0.0f;
    for (int i = 1; i < AudioEngine::kNumBuses; ++i) {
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

void AudioEngine::updateAudioOcclusion(
    float deltaTime,
    const std::vector<GameObject>& objects,
    const glm::vec3& listenerPos,
    const AudioOcclusionRaycastFn& isOccludedFn
) {
    if (!impl || !impl->initialized) return;

    // 1. Evaluate active Audio Reverb Zones containing listenerPos (pick highest priority)
    bool  inZone      = false;
    int   bestPrio    = -100000;
    float targetWet   = 0.0f;
    float targetRoom  = 0.72f;
    float targetDamp  = 0.35f;
    float zoneLpfHz   = 20000.0f;
    float targetHpfHz = 20.0f;

    for (const auto& obj : objects) {
        if (!obj.visible || !obj.reverbZone.enabled) continue;
        glm::vec3 localP = glm::vec3(glm::inverse(obj.model) * glm::vec4(listenerPos, 1.0f));
        const glm::vec3 he = obj.reverbZone.boxHalfExtents;
        if (std::abs(localP.x) <= he.x && std::abs(localP.y) <= he.y && std::abs(localP.z) <= he.z) {
            if (!inZone || obj.reverbZone.priority >= bestPrio) {
                inZone      = true;
                bestPrio    = obj.reverbZone.priority;
                targetWet   = std::clamp(obj.reverbZone.wetMix, 0.0f, 1.0f);
                targetRoom  = std::clamp(obj.reverbZone.roomSize, 0.1f, 0.95f);
                targetDamp  = std::clamp(obj.reverbZone.damping, 0.0f, 0.95f);
                zoneLpfHz   = std::clamp(obj.reverbZone.lpfCutoffHz, 200.0f, 20000.0f);
                targetHpfHz = std::clamp(obj.reverbZone.hpfCutoffHz, 20.0f, 2000.0f);
            }
        }
    }

    // 2. Real-Time Audio Occlusion via Jolt Physics raycast from Listener -> Spatial 3D Audio Sources
    int occludedCount = 0;
    int totalSpatial  = 0;
    if (isOccludedFn) {
        for (auto& v : impl->playVoices) {
            if (!v.sound || !v.spatial3D) continue;
            if (v.actorIndex < 0 || static_cast<size_t>(v.actorIndex) >= objects.size()) continue;
            const auto& obj = objects[v.actorIndex];
            const glm::vec3 srcPos(obj.model[3]);
            ++totalSpatial;
            bool blocked = isOccludedFn(listenerPos, srcPos);
            if (blocked) {
                ++occludedCount;
                ma_sound_set_volume(v.sound.get(), std::clamp(obj.audio.volume * 0.38f, 0.0f, 2.0f));
            }
        }
        // Also inspect scene spatial sources when not in Play Mode so Inspector & tests see live occlusion!
        if (totalSpatial == 0) {
            for (const auto& obj : objects) {
                if (!obj.visible || !obj.audio.enabled || !obj.audio.spatial3D) continue;
                ++totalSpatial;
                if (isOccludedFn(listenerPos, glm::vec3(obj.model[3]))) {
                    ++occludedCount;
                }
            }
        }
    }
    impl->lastOccludedSources = occludedCount;

    // When all/nearest spatial sources are occluded, smoothly sweep LPF down to 800 Hz!
    float occFrac = (totalSpatial > 0) ? (static_cast<float>(occludedCount) / static_cast<float>(totalSpatial)) : 0.0f;
    float occLpfHz = 20000.0f * (1.0f - occFrac) + 800.0f * occFrac;
    float targetLpfHz = (std::min)(zoneLpfHz, occLpfHz);

    float alpha = std::clamp(deltaTime * 10.0f, 0.05f, 1.0f);
    impl->activeLpfHz += (targetLpfHz - impl->activeLpfHz) * alpha;
    impl->activeHpfHz += (targetHpfHz - impl->activeHpfHz) * alpha;

    float curWet = impl->reverbDsp.wetMix.load(std::memory_order_relaxed);
    impl->reverbDsp.wetMix.store(curWet + (targetWet - curWet) * alpha, std::memory_order_relaxed);
    impl->reverbDsp.roomSize.store(targetRoom, std::memory_order_relaxed);
    impl->reverbDsp.damping.store(targetDamp, std::memory_order_relaxed);

    // Re-init miniaudio biquad filters only when cutoff shifts meaningfully (click-free!)
    if (impl->lpfReady && std::abs(impl->activeLpfHz - impl->appliedLpfHz) > 15.0f) {
        ma_lpf_config cfg = ma_lpf_config_init(ma_format_f32, ma_engine_get_channels(&impl->engine), impl->sampleRateHz, static_cast<double>(impl->activeLpfHz), 2);
        ma_lpf_node_reinit(&cfg, &impl->lpfNode);
        impl->appliedLpfHz = impl->activeLpfHz;
    }
    if (impl->hpfReady && std::abs(impl->activeHpfHz - impl->appliedHpfHz) > 5.0f) {
        ma_hpf_config cfg = ma_hpf_config_init(ma_format_f32, ma_engine_get_channels(&impl->engine), impl->sampleRateHz, static_cast<double>(impl->activeHpfHz), 2);
        ma_hpf_node_reinit(&cfg, &impl->hpfNode);
        impl->appliedHpfHz = impl->activeHpfHz;
    }
}

void AudioEngine::setManualDSPParams(float lpfCutoffHz, float hpfCutoffHz, float reverbWet, float roomSize, float damping) {
    if (!impl || !impl->initialized) return;
    impl->activeLpfHz = std::clamp(lpfCutoffHz, 200.0f, 20000.0f);
    impl->activeHpfHz = std::clamp(hpfCutoffHz, 20.0f, 4000.0f);
    impl->reverbDsp.wetMix.store(std::clamp(reverbWet, 0.0f, 1.0f), std::memory_order_relaxed);
    impl->reverbDsp.roomSize.store(std::clamp(roomSize, 0.1f, 0.95f), std::memory_order_relaxed);
    impl->reverbDsp.damping.store(std::clamp(damping, 0.0f, 0.95f), std::memory_order_relaxed);
    if (impl->lpfReady) {
        ma_lpf_config cfg = ma_lpf_config_init(ma_format_f32, ma_engine_get_channels(&impl->engine), impl->sampleRateHz, static_cast<double>(impl->activeLpfHz), 2);
        ma_lpf_node_reinit(&cfg, &impl->lpfNode);
        impl->appliedLpfHz = impl->activeLpfHz;
    }
    if (impl->hpfReady) {
        ma_hpf_config cfg = ma_hpf_config_init(ma_format_f32, ma_engine_get_channels(&impl->engine), impl->sampleRateHz, static_cast<double>(impl->activeHpfHz), 2);
        ma_hpf_node_reinit(&cfg, &impl->hpfNode);
        impl->appliedHpfHz = impl->activeHpfHz;
    }
}

float AudioEngine::getActiveLpfCutoffHz() const   { return impl ? impl->activeLpfHz : 20000.0f; }
float AudioEngine::getActiveHpfCutoffHz() const   { return impl ? impl->activeHpfHz : 20.0f; }
float AudioEngine::getActiveReverbWet() const     { return impl ? impl->reverbDsp.wetMix.load(std::memory_order_relaxed) : 0.0f; }
int   AudioEngine::getLastOccludedSourceCount() const { return impl ? impl->lastOccludedSources : 0; }
bool  AudioEngine::isDspChainReady() const        { return impl && impl->lpfReady && impl->hpfReady && impl->reverbReady; }

float AudioEngine::RunSchroederImpulseTailEnergy(uint32_t sampleRate, float roomSize, float damping, uint32_t& outNanCount) {
    outNanCount = 0;
    SchroederReverbProcessor dsp;
    dsp.init(sampleRate);
    dsp.wetMix.store(1.0f);
    dsp.roomSize.store(roomSize);
    dsp.damping.store(damping);

    const uint32_t frames = 4096;
    std::vector<float> inBuf(frames * 2, 0.0f);
    std::vector<float> outBuf(frames * 2, 0.0f);
    inBuf[0] = 1.0f;
    inBuf[1] = 1.0f;
    dsp.processStereoInterleaved(inBuf.data(), outBuf.data(), frames);

    float tailEnergy = 0.0f;
    for (uint32_t i = 0; i < frames * 2; ++i) {
        if (!std::isfinite(outBuf[i])) {
            ++outNanCount;
        } else if (i >= 2048) { // Measure wet reverb tail after initial comb delay (~29.7ms)
            tailEnergy += outBuf[i] * outBuf[i];
        }
    }
    return tailEnergy;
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
    const glm::vec3& worldPos,
    float pitch,
    float minDistance,
    float maxDistance
) {
    if (!impl->initialized) return false;

    // [FIX-29] If caller passed an Event Cue name from the bank, route through playEvent!
    if (findEvent(filepath) != nullptr) {
        return playEvent(filepath, volume, spatial3D, worldPos);
    }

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
    ma_sound_set_pitch(snd.get(), std::clamp(pitch, 0.25f, 4.0f));
    ma_sound_set_spatialization_enabled(snd.get(), spatial3D ? MA_TRUE : MA_FALSE);
    if (spatial3D) {
        ma_sound_set_position(snd.get(), worldPos.x, worldPos.y, worldPos.z);
        ma_sound_set_min_distance(snd.get(), std::max(0.1f, minDistance));
        ma_sound_set_max_distance(snd.get(), std::max(minDistance + 0.5f, maxDistance));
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

// ============================================================================
// [FIX-29] EVENT-DRIVEN AUDIO BANK API (FMOD / Wwise / Unity Cue Architecture)
// ============================================================================
bool AudioEngine::playEvent(
    const std::string& eventName,
    float volumeScale,
    bool hasWorldPos,
    const glm::vec3& worldPos
) {
    if (!impl->initialized) return false;
    AudioEventCue* cue = findEvent(eventName);
    if (!cue || cue->clips.empty()) {
        // Fallback: if eventName is actually a direct file path, still play it cleanly
        std::string resolved = ResolveAudioPath(eventName);
        if (fs::exists(resolved)) {
            return playOneShot(resolved, AudioBusType::SFX, volumeScale, hasWorldPos, worldPos);
        }
        return false;
    }

    const double now = NowSeconds();
    if (cue->cooldownSec > 0.0f && (now - cue->lastPlayedSec) < static_cast<double>(cue->cooldownSec)) {
        return false; // Cooldown active
    }

    // Pick random variation clip (avoid immediate repeat when > 1 clip)
    int clipIdx = 0;
    if (cue->clips.size() > 1) {
        std::uniform_int_distribution<int> d(0, static_cast<int>(cue->clips.size()) - 1);
        clipIdx = d(impl->rng);
        if (clipIdx == cue->lastClipIndex) {
            clipIdx = (clipIdx + 1) % static_cast<int>(cue->clips.size());
        }
    }
    cue->lastClipIndex = clipIdx;
    cue->lastPlayedSec = now;

    std::string resolved = ResolveAudioPath(cue->clips[static_cast<size_t>(clipIdx)]);
    if (!fs::exists(resolved)) return false;

    float finalPitch = cue->pitch;
    if (cue->pitchVariance > 1e-4f) {
        std::uniform_real_distribution<float> pd(-cue->pitchVariance, cue->pitchVariance);
        finalPitch += pd(impl->rng);
    }
    finalPitch = std::clamp(finalPitch, 0.25f, 4.0f);
    float finalVol = std::clamp(cue->volume * std::max(0.0f, volumeScale), 0.0f, 2.0f);
    bool useSpatial = cue->spatial3D && hasWorldPos;

    auto snd = std::make_unique<ma_sound>();
    ma_uint32 flags = MA_SOUND_FLAG_DECODE;
    if (!useSpatial) flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;

    if (ma_sound_init_from_file(&impl->engine, resolved.c_str(), flags, impl->getGroupPtr(cue->bus), nullptr, snd.get()) != MA_SUCCESS) {
        return false;
    }

    ma_sound_set_volume(snd.get(), finalVol);
    ma_sound_set_pitch(snd.get(), finalPitch);
    ma_sound_set_looping(snd.get(), MA_FALSE); // One-shot event trigger (looping actors use AudioSourceComponent)
    ma_sound_set_spatialization_enabled(snd.get(), useSpatial ? MA_TRUE : MA_FALSE);
    if (useSpatial) {
        ma_sound_set_position(snd.get(), worldPos.x, worldPos.y, worldPos.z);
        ma_sound_set_min_distance(snd.get(), std::max(0.1f, cue->minDistance));
        ma_sound_set_max_distance(snd.get(), std::max(cue->minDistance + 0.5f, cue->maxDistance));
    }
    ma_sound_start(snd.get());

    Impl::ActiveVoice v{};
    v.actorIndex = -1;
    v.bus        = cue->bus;
    v.baseVol    = finalVol;
    v.spatial3D  = useSpatial;
    v.sound      = std::move(snd);
    impl->oneShotVoices.push_back(std::move(v));
    return true;
}

std::vector<AudioEventCue>& AudioEngine::getEventBank() {
    return impl->eventBank;
}

const std::vector<AudioEventCue>& AudioEngine::getEventBank() const {
    return impl->eventBank;
}

AudioEventCue* AudioEngine::findEvent(const std::string& eventName) {
    for (auto& e : impl->eventBank) {
        if (e.name == eventName) return &e;
    }
    return nullptr;
}

const AudioEventCue* AudioEngine::findEvent(const std::string& eventName) const {
    for (const auto& e : impl->eventBank) {
        if (e.name == eventName) return &e;
    }
    return nullptr;
}

AudioEventCue& AudioEngine::createEvent(const std::string& baseName) {
    std::string candidate = baseName.empty() ? "SFX_Event" : baseName;
    if (findEvent(candidate) != nullptr) {
        int n = 1;
        while (findEvent(candidate + "_" + std::to_string(n)) != nullptr) ++n;
        candidate += "_" + std::to_string(n);
    }
    AudioEventCue cue{};
    cue.name = candidate;
    impl->eventBank.push_back(std::move(cue));
    return impl->eventBank.back();
}

bool AudioEngine::removeEvent(const std::string& eventName) {
    auto it = std::remove_if(impl->eventBank.begin(), impl->eventBank.end(),
        [&](const AudioEventCue& c) { return c.name == eventName; });
    if (it == impl->eventBank.end()) return false;
    impl->eventBank.erase(it, impl->eventBank.end());
    return true;
}

bool AudioEngine::saveEventBank(const std::string& filepath) const {
    try {
        fs::path p(filepath);
        if (p.has_parent_path()) fs::create_directories(p.parent_path());
    } catch (...) {}

    std::ofstream out(filepath, std::ios::trunc);
    if (!out.is_open()) return false;

    out << std::fixed << std::setprecision(3);
    out << "{\n  \"version\": 1,\n  \"events\": [\n";
    for (size_t i = 0; i < impl->eventBank.size(); ++i) {
        const auto& e = impl->eventBank[i];
        out << "    {\n";
        out << "      \"name\": \"" << JsonEscape(e.name) << "\",\n";
        out << "      \"bus\": \"" << AudioBusToString(e.bus) << "\",\n";
        out << "      \"volume\": " << e.volume << ",\n";
        out << "      \"pitch\": " << e.pitch << ",\n";
        out << "      \"pitchVariance\": " << e.pitchVariance << ",\n";
        out << "      \"loop\": " << (e.loop ? "true" : "false") << ",\n";
        out << "      \"spatial3D\": " << (e.spatial3D ? "true" : "false") << ",\n";
        out << "      \"minDistance\": " << e.minDistance << ",\n";
        out << "      \"maxDistance\": " << e.maxDistance << ",\n";
        out << "      \"cooldownSec\": " << e.cooldownSec << ",\n";
        out << "      \"triggerTag\": \"" << JsonEscape(e.triggerTag) << "\",\n";
        out << "      \"clips\": [";
        for (size_t c = 0; c < e.clips.size(); ++c) {
            if (c > 0) out << ", ";
            out << "\"" << JsonEscape(e.clips[c]) << "\"";
        }
        out << "]\n";
        out << "    }" << (i + 1 < impl->eventBank.size() ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
    return out.good();
}

bool AudioEngine::loadEventBank(const std::string& filepath) {
    impl->eventBank.clear();

    auto seedDefaults = [&]() {
        AudioEventCue e1{};
        e1.name = "SFX_GoldChime";
        e1.clips = { "AudioAssets/GoldChime_SFX.wav" };
        e1.bus = AudioBusType::SFX;
        e1.volume = 0.90f;
        e1.pitch = 1.0f;
        e1.pitchVariance = 0.06f;
        e1.spatial3D = true;
        e1.triggerTag = "Manual / Luau";
        impl->eventBank.push_back(std::move(e1));

        AudioEventCue e2{};
        e2.name = "BGM_AmbientPad";
        e2.clips = { "AudioAssets/AmbientPad_Music.wav" };
        e2.bus = AudioBusType::Music;
        e2.volume = 0.70f;
        e2.pitch = 1.0f;
        e2.pitchVariance = 0.0f;
        e2.loop = true;
        e2.spatial3D = false;
        e2.triggerTag = "OnAwake";
        impl->eventBank.push_back(std::move(e2));

        AudioEventCue e3{};
        e3.name = "AMB_PulseBeacon";
        e3.clips = { "AudioAssets/PulseBeacon_3D.wav" };
        e3.bus = AudioBusType::Ambient;
        e3.volume = 0.80f;
        e3.pitch = 1.0f;
        e3.pitchVariance = 0.02f;
        e3.loop = true;
        e3.spatial3D = true;
        e3.minDistance = 1.5f;
        e3.maxDistance = 16.0f;
        e3.triggerTag = "Looping Ambient";
        impl->eventBank.push_back(std::move(e3));

        AudioEventCue e4{};
        e4.name = "UI_Click";
        e4.clips = { "AudioAssets/UI_Click.wav" };
        e4.bus = AudioBusType::UI;
        e4.volume = 0.75f;
        e4.pitch = 1.0f;
        e4.pitchVariance = 0.03f;
        e4.spatial3D = false;
        e4.triggerTag = "Manual / Luau";
        impl->eventBank.push_back(std::move(e4));
    };

    if (!fs::exists(filepath)) {
        seedDefaults();
        saveEventBank(filepath);
        return true;
    }

    std::ifstream in(filepath);
    if (!in.is_open()) {
        seedDefaults();
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string content = ss.str();

    MiniJsonCursor cur{ content, 0 };
    if (!cur.consume('{')) { seedDefaults(); return false; }

    while (cur.pos < content.size()) {
        if (cur.consume('}')) break;
        std::string key;
        if (!cur.parseString(key)) break;
        if (!cur.consume(':')) break;

        if (key == "events" && cur.consume('[')) {
            while (cur.pos < content.size()) {
                if (cur.consume(']')) break;
                if (cur.consume('{')) {
                    AudioEventCue ev{};
                    while (cur.pos < content.size()) {
                        if (cur.consume('}')) break;
                        std::string ek;
                        if (!cur.parseString(ek)) break;
                        if (!cur.consume(':')) break;
                        if (ek == "name") cur.parseString(ev.name);
                        else if (ek == "bus") { std::string b; cur.parseString(b); ev.bus = StringToAudioBus(b); }
                        else if (ek == "volume") cur.parseNumber(ev.volume);
                        else if (ek == "pitch") cur.parseNumber(ev.pitch);
                        else if (ek == "pitchVariance") cur.parseNumber(ev.pitchVariance);
                        else if (ek == "loop") cur.parseBool(ev.loop);
                        else if (ek == "spatial3D") cur.parseBool(ev.spatial3D);
                        else if (ek == "minDistance") cur.parseNumber(ev.minDistance);
                        else if (ek == "maxDistance") cur.parseNumber(ev.maxDistance);
                        else if (ek == "cooldownSec") cur.parseNumber(ev.cooldownSec);
                        else if (ek == "triggerTag") cur.parseString(ev.triggerTag);
                        else if (ek == "clips" && cur.consume('[')) {
                            while (cur.pos < content.size()) {
                                if (cur.consume(']')) break;
                                std::string cp;
                                if (cur.parseString(cp)) ev.clips.push_back(cp);
                                cur.consume(',');
                            }
                        } else {
                            cur.skipValue();
                        }
                        cur.consume(',');
                    }
                    if (!ev.name.empty()) impl->eventBank.push_back(std::move(ev));
                } else {
                    cur.skipValue();
                }
                cur.consume(',');
            }
        } else {
            cur.skipValue();
        }
        cur.consume(',');
    }

    if (impl->eventBank.empty()) {
        seedDefaults();
        saveEventBank(filepath);
    }
    return true;
}

std::string AudioEngine::importAudioFile(const std::string& srcFilePath, const std::string& destDir) {
    try {
        fs::path src(srcFilePath);
        if (!fs::exists(src) || !fs::is_regular_file(src)) return {};
        fs::create_directories(destDir);
        std::string stem = src.stem().string();
        std::string ext  = src.extension().string();
        fs::path dst = fs::path(destDir) / (stem + ext);
        if (fs::exists(dst)) {
            if (fs::equivalent(src, dst)) return dst.generic_string();
            int n = 1;
            while (fs::exists(fs::path(destDir) / (stem + "_" + std::to_string(n) + ext))) ++n;
            dst = fs::path(destDir) / (stem + "_" + std::to_string(n) + ext);
        }
        fs::copy_file(src, dst, fs::copy_options::overwrite_existing);
        LOG_INFO("AudioEngine: Imported audio clip -> " + dst.generic_string());
        return dst.generic_string();
    } catch (const std::exception& e) {
        LOG_ERROR(std::string("AudioEngine: Failed to import audio clip: ") + e.what());
        return {};
    }
}

bool AudioEngine::previewPlay(const std::string& filepath, AudioBusType bus, float volume, bool loop, float pitch) {
    if (!impl->initialized) return false;
    previewStop();

    std::string resolved = ResolveAudioPath(filepath);
    if (!fs::exists(resolved)) return false;

    auto snd = std::make_unique<ma_sound>();
    if (ma_sound_init_from_file(&impl->engine, resolved.c_str(), MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION, impl->getGroupPtr(bus), nullptr, snd.get()) != MA_SUCCESS) {
        return false;
    }
    ma_sound_set_volume(snd.get(), std::clamp(volume, 0.0f, 2.0f));
    ma_sound_set_pitch(snd.get(), std::clamp(pitch, 0.25f, 4.0f));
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

    // [FIX-29] Decode native channel count so stereo files produce true L & R peak arrays (zero fake sin/cos!)
    // [OLD CODE] ma_decoder_config decCfg = ma_decoder_config_init(ma_format_f32, 1, 0);
    ma_decoder_config decCfg = ma_decoder_config_init(ma_format_f32, 0, 0);
    ma_decoder decoder{};
    if (ma_decoder_init_file(resolved.c_str(), &decCfg, &decoder) != MA_SUCCESS) {
        return out;
    }

    ma_uint64 totalFrames = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
    out.sampleRate = decoder.outputSampleRate;
    out.channels   = std::max<uint32_t>(1, decoder.outputChannels);
    out.durationSec = (out.sampleRate > 0) ? (static_cast<float>(totalFrames) / static_cast<float>(out.sampleRate)) : 0.0f;

    const uint32_t ch = out.channels;
    const size_t maxFrames = 48000ULL * 30ULL;
    std::vector<float> samplesL;
    std::vector<float> samplesR;
    samplesL.reserve(static_cast<size_t>(std::min<ma_uint64>(totalFrames, maxFrames)));
    if (ch >= 2) samplesR.reserve(samplesL.capacity());

    std::vector<float> chunk(2048 * ch);
    ma_uint64 framesRead = 0;
    while (ma_decoder_read_pcm_frames(&decoder, chunk.data(), 2048, &framesRead) == MA_SUCCESS && framesRead > 0) {
        for (ma_uint64 f = 0; f < framesRead; ++f) {
            samplesL.push_back(chunk[static_cast<size_t>(f * ch)]);
            if (ch >= 2) samplesR.push_back(chunk[static_cast<size_t>(f * ch + 1)]);
        }
        if (samplesL.size() >= maxFrames) break;
    }
    ma_decoder_uninit(&decoder);

    out.peaks.assign(static_cast<size_t>(numBars), 0.0f);
    if (ch >= 2) out.peaksR.assign(static_cast<size_t>(numBars), 0.0f);
    if (!samplesL.empty()) {
        float maxPeak = 0.001f;
        for (int b = 0; b < numBars; ++b) {
            size_t i0 = (static_cast<size_t>(b) * samplesL.size()) / static_cast<size_t>(numBars);
            size_t i1 = (static_cast<size_t>(b + 1) * samplesL.size()) / static_cast<size_t>(numBars);
            float pL = 0.0f, pR = 0.0f;
            for (size_t i = i0; i < i1; ++i) {
                pL = std::max(pL, std::abs(samplesL[i]));
                if (ch >= 2) pR = std::max(pR, std::abs(samplesR[i]));
            }
            out.peaks[b] = pL;
            if (ch >= 2) out.peaksR[b] = pR;
            maxPeak = std::max(maxPeak, std::max(pL, pR));
        }
        for (float& p : out.peaks)  p = std::clamp(p / maxPeak, 0.0f, 1.0f);
        for (float& p : out.peaksR) p = std::clamp(p / maxPeak, 0.0f, 1.0f);
        out.valid = true;
    }
    return out;
}

BusChannelState& AudioEngine::getBusState(int busIdx) {
    return impl->busStates[std::clamp(busIdx, 0, AudioEngine::kNumBuses - 1)];
}

const BusChannelState& AudioEngine::getBusState(int busIdx) const {
    return impl->busStates[std::clamp(busIdx, 0, AudioEngine::kNumBuses - 1)];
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
