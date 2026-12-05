#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "AudioPanel.hpp"
#include "ThemeTokens.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace Cogent::Editor::UI {

void AudioPanel::RefreshAudioFiles() {
    _audioFiles.clear();
    auto scan = [&](const std::string& dir) {
        try {
            if (fs::exists(dir) && fs::is_directory(dir)) {
                for (const auto& e : fs::directory_iterator(dir)) {
                    if (!e.is_regular_file()) continue;
                    std::string ext = e.path().extension().string();
                    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg") {
                        _audioFiles.push_back(dir + "/" + e.path().filename().string());
                    }
                }
            }
        } catch (...) {}
    };
    scan("AudioAssets");
    std::sort(_audioFiles.begin(), _audioFiles.end());
    _scannedOnce = true;
}

void AudioPanel::SelectClip(const std::string& path, Cogent::Audio::AudioEngine& engine) {
    _selectedClip = path;
    _cachedWave = engine.extractWaveformPeaks(path, 96);
    if (path.find("Music") != std::string::npos) _previewBusIdx = 2;
    else if (path.find("UI") != std::string::npos) _previewBusIdx = 3;
    else _previewBusIdx = 1;
}

void AudioPanel::RenderImGui(
    Cogent::Audio::AudioEngine& audioEngine,
    Cogent::Core::EngineSettings& settings,
    std::vector<GameObject>& gameObjects,
    int selectedIndex
) {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    if (!_scannedOnce) {
        RefreshAudioFiles();
        if (!_audioFiles.empty()) SelectClip(_audioFiles[0], audioEngine);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Audio Mixer", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    const float topBarH = 34.0f;
    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    // --- 1. TOP AUDIO HEADER BAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##AudioTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(12.0f, 8.0f));
        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
        ImGui::TextColored(C::GoldPrimary, "SPATIAL AUDIO CONSOLE");
        if (Theme::GetFonts().semibold) ImGui::PopFont();
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(C::TextMuted, "Backend: %s  |  Active Voices: %zu  |  3D HRTF: %s",
            audioEngine.getBackendName().c_str(),
            audioEngine.getActiveVoiceCount(),
            settings.spatialAudio3D ? "ON" : "OFF");

        float rX = std::max(ImGui::GetCursorPosX() + 12.0f, totalW - 220.0f);
        ImGui::SetCursorPos(ImVec2(rX, 5.0f));
        if (settings.audioMute) {
            if (Theme::GoldOutlineButton("Muted", ImVec2(64.0f, 23.0f), true)) settings.audioMute = false;
        } else {
            if (Theme::SecondaryButton("Mute All", ImVec2(68.0f, 23.0f))) settings.audioMute = true;
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::GoldOutlineButton("Refresh Clips", ImVec2(104.0f, 23.0f), false)) {
            audioEngine.ensureStarterAudioAssets();
            RefreshAudioFiles();
            if (_selectedClip.empty() && !_audioFiles.empty()) SelectClip(_audioFiles[0], audioEngine);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float bodyH  = std::max(80.0f, totalH - topBarH);
    const float mixerW = std::min(340.0f, totalW * 0.42f);
    const float rightW = std::max(140.0f, totalW - mixerW);

    // --- 2. LEFT: 4-BUS MIXING CONSOLE (Master / SFX / Music / UI) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##AudioMixerStrips", ImVec2(mixerW, bodyH), true, ImGuiWindowFlags_NoScrollbar);
    {
        const char* busNames[4] = { "MASTER", "SFX", "MUSIC", "UI" };
        float* busVolPtrs[4] = { &settings.masterVolume, &settings.sfxVolume, &settings.musicVolume, &settings.uiVolume };
        float stripW = std::max(60.0f, (mixerW - 36.0f) * 0.25f);
        float faderH = std::max(54.0f, bodyH - 96.0f);

        for (int i = 0; i < 4; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, 6.0f);
            ImGui::PushID(i);
            ImGui::BeginGroup();

            auto& st = audioEngine.getBusState(i);
            ImGui::TextColored(i == 0 ? C::GoldPrimary : C::TextPrimary, "%s", busNames[i]);

            // Vertical Gold Fader + Live Peak VU Meter Side-by-Side
            ImGui::PushStyleColor(ImGuiCol_FrameBg, C::BgCanvas);
            ImGui::PushStyleColor(ImGuiCol_SliderGrab, C::GoldPrimary);
            ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, C::GoldHover);
            ImGui::VSliderFloat("##Fader", ImVec2(24.0f, faderH), busVolPtrs[i], 0.0f, 1.0f, "");
            ImGui::PopStyleColor(3);

            // Live Animated VU Meter Bar right next to fader
            ImGui::SameLine(0.0f, 6.0f);
            ImVec2 vuMin = ImGui::GetCursorScreenPos();
            ImVec2 vuMax(vuMin.x + 14.0f, vuMin.y + faderH);
            ImDrawList* vdl = ImGui::GetWindowDrawList();
            vdl->AddRectFilled(vuMin, vuMax, IM_COL32(11, 12, 14, 255), 3.0f);
            vdl->AddRect(vuMin, vuMax, C::ToU32(C::BorderDefault), 3.0f);

            float lvl = std::clamp(st.peakLevel, 0.0f, 1.0f);
            constexpr int SEGS = 14;
            float segH = (faderH - 4.0f) / static_cast<float>(SEGS);
            int litSegs = static_cast<int>(std::round(lvl * SEGS));
            for (int s = 0; s < SEGS; ++s) {
                float sy1 = vuMax.y - 2.0f - static_cast<float>(s) * segH;
                float sy0 = sy1 - (segH - 1.5f);
                ImU32 segCol = IM_COL32(28, 32, 38, 180);
                if (s < litSegs) {
                    if (s >= SEGS - 2) segCol = IM_COL32(235, 76, 76, 255);      // Peak Red
                    else if (s >= SEGS - 6) segCol = C::ToU32(C::GoldPrimary);   // Metallic Gold
                    else segCol = IM_COL32(78, 210, 128, 255);                   // Emerald
                }
                vdl->AddRectFilled(ImVec2(vuMin.x + 2.0f, sy0), ImVec2(vuMax.x - 2.0f, sy1), segCol, 1.0f);
            }
            ImGui::Dummy(ImVec2(16.0f, faderH));

            // Volume % readout
            ImGui::TextColored(C::TextSecondary, "%3.0f%%", (*busVolPtrs[i]) * 100.0f);

            // Mute (M) & Solo (S) buttons
            if (st.muted) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.18f, 0.18f, 1.0f));
            if (ImGui::SmallButton("M")) st.muted = !st.muted;
            if (st.muted) ImGui::PopStyleColor();

            if (i > 0) {
                ImGui::SameLine(0.0f, 3.0f);
                if (st.solo) ImGui::PushStyleColor(ImGuiCol_Button, C::GoldPrimary);
                if (ImGui::SmallButton("S")) st.solo = !st.solo;
                if (st.solo) ImGui::PopStyleColor();
            }

            ImGui::EndGroup();
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // --- 3. RIGHT: AUDIO ASSET BROWSER & GOLD WAVEFORM INSPECTOR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##AudioRight", ImVec2(rightW, bodyH), false, ImGuiWindowFlags_NoScrollbar);
    {
        float listW = std::min(196.0f, rightW * 0.36f);
        float waveW = std::max(100.0f, rightW - listW - 26.0f);

        // Asset Clip List
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL2);
        ImGui::BeginChild("##AudioClipList", ImVec2(listW, bodyH - 16.0f), true);
        {
            ImGui::TextColored(C::GoldHover, "AudioAssets/");
            ImGui::Separator();
            for (const auto& f : _audioFiles) {
                bool sel = (_selectedClip == f);
                if (sel) ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
                std::string shortName = fs::path(f).filename().string();
                if (ImGui::Selectable(shortName.c_str(), sel)) {
                    SelectClip(f, audioEngine);
                }
                if (sel) ImGui::PopStyleColor();
            }
            if (_audioFiles.empty()) {
                ImGui::TextColored(C::TextMuted, "(No clips found)");
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 8.0f);

        // Waveform Inspector & Audition Transport
        ImGui::BeginChild("##AudioWaveArea", ImVec2(waveW, bodyH - 16.0f), false, ImGuiWindowFlags_NoScrollbar);
        {
            std::string clipTitle = _selectedClip.empty() ? "(No Clip Selected)" : fs::path(_selectedClip).filename().string();
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "%s", clipTitle.c_str());
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            if (_cachedWave.valid) {
                ImGui::SameLine(0.0f, 12.0f);
                ImGui::TextColored(C::TextMuted, "%.2fs  |  %u Hz  |  %u ch",
                    _cachedWave.durationSec, _cachedWave.sampleRate, _cachedWave.channels);
            }

            // Mirrored Metallic Gold Waveform Canvas
            float wfH = std::max(46.0f, bodyH - 96.0f);
            ImVec2 wMin = ImGui::GetCursorScreenPos();
            ImVec2 wMax(wMin.x + waveW - 4.0f, wMin.y + wfH);
            ImDrawList* wdl = ImGui::GetWindowDrawList();
            wdl->AddRectFilled(wMin, wMax, IM_COL32(14, 16, 20, 255), 5.0f);
            wdl->AddRect(wMin, wMax, C::ToU32(C::BorderDefault), 5.0f);

            float midY = (wMin.y + wMax.y) * 0.5f;
            wdl->AddLine(ImVec2(wMin.x + 6.0f, midY), ImVec2(wMax.x - 6.0f, midY), IM_COL32(42, 46, 53, 200), 1.0f);

            if (_cachedWave.valid && !_cachedWave.peaks.empty()) {
                int nBars = static_cast<int>(_cachedWave.peaks.size());
                float innerW = std::max(10.0f, (wMax.x - wMin.x) - 16.0f);
                float barStep = innerW / static_cast<float>(nBars);
                float barW = std::max(1.5f, barStep * 0.65f);
                float maxHalfH = (wfH * 0.5f) - 8.0f;
                float prog = (audioEngine.isPreviewPlaying() && audioEngine.getPreviewClipPath() == _selectedClip)
                    ? audioEngine.getPreviewProgress() : -1.0f;

                for (int b = 0; b < nBars; ++b) {
                    float frac = static_cast<float>(b) / static_cast<float>(nBars);
                    float x0 = wMin.x + 8.0f + static_cast<float>(b) * barStep;
                    float h  = std::max(2.0f, _cachedWave.peaks[b] * maxHalfH);
                    ImU32 col = (prog >= 0.0f && frac <= prog) ? C::ToU32(C::GoldHover) : C::ToU32(C::GoldPrimary);
                    wdl->AddRectFilled(ImVec2(x0, midY - h), ImVec2(x0 + barW, midY + h), col, 1.0f);
                }
                if (prog >= 0.0f) {
                    float px = wMin.x + 8.0f + prog * innerW;
                    wdl->AddLine(ImVec2(px, wMin.y + 3.0f), ImVec2(px, wMax.y - 3.0f), IM_COL32(255, 250, 225, 240), 1.6f);
                }
            } else {
                wdl->AddText(ImVec2(wMin.x + 14.0f, midY - 7.0f), C::ToU32(C::TextMuted), "Select an audio clip on the left to inspect waveform.");
            }
            ImGui::Dummy(ImVec2(waveW - 4.0f, wfH + 4.0f));

            // Audition Controls + Assign to Selected Actor
            bool playingCur = audioEngine.isPreviewPlaying();
            if (playingCur) {
                if (Theme::GoldCTAButton("[] Stop", ImVec2(66.0f, 24.0f))) audioEngine.previewStop();
            } else {
                if (Theme::GoldOutlineButton("> Play", ImVec2(66.0f, 24.0f), false)) {
                    if (!_selectedClip.empty()) {
                        audioEngine.previewPlay(_selectedClip, static_cast<AudioBusType>(_previewBusIdx), 0.9f, _previewLoop);
                    }
                }
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (_previewLoop) {
                if (Theme::GoldOutlineButton("Loop", ImVec2(46.0f, 24.0f), true)) _previewLoop = false;
            } else {
                if (Theme::SecondaryButton("Loop", ImVec2(46.0f, 24.0f))) _previewLoop = true;
            }
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::PushItemWidth(72.0f);
            const char* bOpts[] = { "Master", "SFX", "Music", "UI" };
            ImGui::Combo("##AudBus", &_previewBusIdx, bOpts, 4);
            ImGui::PopItemWidth();

            ImGui::SameLine(0.0f, 10.0f);
            if (Theme::GoldCTAButton("Assign to Actor", ImVec2(124.0f, 24.0f))) {
                if (!_selectedClip.empty() && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                    auto& o = gameObjects[selectedIndex];
                    o.audio.enabled     = true;
                    o.audio.clipPath    = _selectedClip;
                    o.audio.bus         = static_cast<AudioBusType>(_previewBusIdx);
                    o.audio.spatial3D   = (_previewBusIdx == 1); // SFX defaults to 3D Spatial, Music/UI to 2D
                    o.audio.loop        = (_previewBusIdx == 2);
                    o.audio.playOnAwake = true;
                    if (onNotify) onNotify("AudioSource Assigned", o.name + " <- " + clipTitle, 0);
                } else if (onNotify) {
                    onNotify("Select an Actor", "Click an actor in Scene Hierarchy or Viewport first", 2);
                }
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
