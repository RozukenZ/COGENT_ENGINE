#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace Cogent::Renderer {

/* [OLD CODE - Fix-46 used game-specific names (HSR / Genshin / Ghibli / PS1) and lacked Super Realistic PBR]
enum class SceneShaderPreset : int {
    PBR       = 0,
    AnimeCel  = 1,
    MatCap    = 2,
    Painterly = 3,
    Retro     = 4
};
*/
// [FIX-52] 6 Global Universal Scene Shader Lighting Models evaluated 0-stall in Deferred Lighting Pass (lighting.frag)
enum class SceneShaderPreset : int {
    Realistic      = 0, // Standard Cook-Torrance GGX/Smith/Schlick PBR
    SuperRealistic = 1, // Cinematic PBR (Disney Clear Coat + Pre-Integrated SSS Wrap + Horizon Specular Occlusion + Micro-AO)
    AnimationToon  = 2, // Stylized Animation / Cel-Toon (Multi-Band Ramp + Soft Face Shadow + Specular Ring + Rim)
    StudioClay     = 3, // Neutral Sculpt / Ceramic Studio MatCap Inspection
    Painterly      = 4, // Illustration / Painterly Soft Brush & Warm-Cool Chromatic Shift
    Retro          = 5  // Retro / Low-Bit Ordered 4x4 Bayer Dither & Color Quantization
};

struct SceneShaderStyle {
    std::string styleName         = "Realistic (Standard PBR)";
    int         shaderPreset      = 0;     // 0=Realistic, 1=SuperRealistic, 2=AnimationToon, 3=StudioClay, 4=Painterly, 5=Retro
    int         celBands          = 3;     // 2..6 quantized bands
    float       celThreshold      = 0.05f; // -0.45..0.45 terminator offset
    float       celSmoothness     = 0.04f; // 0.005..0.35 ramp feathering
    float       shadowTint[3]     = { 0.45f, 0.43f, 0.60f }; // Stylized colored shadow tint
    float       rimStrength       = 0.00f; // 0.0..2.0 Fresnel rim boost
    float       rimPower          = 3.40f; // 1.0..10.0 Fresnel exponent
    float       rimColor[3]       = { 0.96f, 0.98f, 1.00f };
    float       hairSpecStrength  = 0.00f; // 0.0..2.0 Stylized specular highlight ring
    float       faceShadowSmooth  = 0.00f; // 0.0..1.0 Half-Lambert soft shadow smoothing
    float       clearCoatStrength = 0.00f; // [FIX-52] 0.0..1.5 Disney Clear Coat lobe intensity (Super Realistic)
    float       sssWrapStrength   = 0.00f; // [FIX-52] 0.0..1.0 Dielectric Subsurface Wrap intensity (Super Realistic)
    bool        outlineEnabled    = false; // Depth + Normal Roberts-Cross edge outline
    float       outlineWidth      = 1.15f; // 0.5..3.5 pixels
    float       outlineColor[3]   = { 0.08f, 0.06f, 0.11f };
    float       colorSaturation   = 1.00f; // 0.0..2.0
    float       colorContrast     = 1.00f; // 0.5..1.8

    static constexpr int ShaderModelCount() { return 6; }

    static const char* ShaderModelLabel(int preset) {
        switch (preset) {
            case 1:  return "Super Realistic (Cinematic)";
            case 2:  return "Animation / Toon";
            case 3:  return "Studio Clay / MatCap";
            case 4:  return "Painterly / Illustration";
            case 5:  return "Retro / Low-Bit";
            default: return "Realistic (Standard PBR)";
        }
    }

    static constexpr int GalleryPresetCount() { return 7; }

    static const char* GalleryPresetName(int idx) {
        /* [OLD CODE - Fix-46 game-specific gallery labels]
        static const char* kNames[7] = {
            "Realistic AAA PBR", "HSR Anime Cel", "Genshin Vibrant",
            "Ghibli Painterly", "Dark Fantasy", "Clay Sculpt MatCap", "Retro PS1"
        };
        */
        // [FIX-52] 7 Global Universal Scene Shader Styles (100% engine-neutral!)
        static const char* kNames[7] = {
            "Realistic (Standard PBR)",
            "Super Realistic (Cinematic)",
            "Animation / Toon (Crisp)",
            "Animation / Soft Stylized",
            "Painterly / Illustration",
            "Studio Clay / MatCap",
            "Retro / Low-Bit"
        };
        return kNames[std::clamp(idx, 0, 6)];
    }

    // Packs linear/sRGB RGB [0..1] into a 32-bit UNORM RGBA8 word reinterpreted as float for GLSL unpackUnorm4x8
    static float PackRGB8AsFloat(const float rgb[3]) {
        uint32_t r = static_cast<uint32_t>(std::clamp(rgb[0], 0.0f, 1.0f) * 255.0f + 0.5f) & 0xFFu;
        uint32_t g = static_cast<uint32_t>(std::clamp(rgb[1], 0.0f, 1.0f) * 255.0f + 0.5f) & 0xFFu;
        uint32_t b = static_cast<uint32_t>(std::clamp(rgb[2], 0.0f, 1.0f) * 255.0f + 0.5f) & 0xFFu;
        uint32_t packed = r | (g << 8u) | (b << 16u) | (0xFFu << 24u);
        float f = 0.0f;
        std::memcpy(&f, &packed, sizeof(float));
        return f;
    }

    bool isCustomStylizedActive() const {
        return shaderPreset != 0 || outlineEnabled || rimStrength > 0.01f ||
               clearCoatStrength > 0.01f || sssWrapStrength > 0.01f ||
               std::abs(colorSaturation - 1.0f) > 0.01f || std::abs(colorContrast - 1.0f) > 0.01f;
    }

    void applyGalleryPreset(int idx) {
        *this = SceneShaderStyle{};
        switch (idx) {
            case 0: // Realistic (Standard PBR)
                styleName         = "Realistic (Standard PBR)";
                shaderPreset      = static_cast<int>(SceneShaderPreset::Realistic);
                break;
            case 1: // Super Realistic (Cinematic) — Disney Clear Coat + SSS Wrap + Horizon Specular Occlusion + Micro-AO
                styleName         = "Super Realistic (Cinematic)";
                shaderPreset      = static_cast<int>(SceneShaderPreset::SuperRealistic);
                clearCoatStrength = 0.65f;
                sssWrapStrength   = 0.30f;
                rimStrength       = 0.14f;
                rimPower          = 4.6f;
                rimColor[0]       = 0.94f; rimColor[1] = 0.96f; rimColor[2] = 1.00f;
                outlineEnabled    = false;
                colorSaturation   = 1.06f;
                colorContrast     = 1.08f;
                break;
            case 2: // Animation / Toon (Crisp)
                styleName         = "Animation / Toon (Crisp)";
                shaderPreset      = static_cast<int>(SceneShaderPreset::AnimationToon);
                celBands          = 3;
                celThreshold      = 0.04f;
                celSmoothness     = 0.032f;
                shadowTint[0]     = 0.48f; shadowTint[1] = 0.44f; shadowTint[2] = 0.66f;
                rimStrength       = 0.65f;
                rimPower          = 3.4f;
                rimColor[0]       = 0.94f; rimColor[1] = 0.96f; rimColor[2] = 1.00f;
                hairSpecStrength  = 0.78f;
                faceShadowSmooth  = 0.72f;
                outlineEnabled    = true;
                outlineWidth      = 1.10f;
                outlineColor[0]   = 0.09f; outlineColor[1] = 0.07f; outlineColor[2] = 0.14f;
                colorSaturation   = 1.14f;
                colorContrast     = 1.04f;
                break;
            case 3: // Animation / Soft Stylized
                styleName         = "Animation / Soft Stylized";
                shaderPreset      = static_cast<int>(SceneShaderPreset::AnimationToon);
                celBands          = 4;
                celThreshold      = -0.02f;
                celSmoothness     = 0.075f;
                shadowTint[0]     = 0.56f; shadowTint[1] = 0.50f; shadowTint[2] = 0.68f;
                rimStrength       = 0.55f;
                rimPower          = 2.8f;
                rimColor[0]       = 1.00f; rimColor[1] = 0.95f; rimColor[2] = 0.82f;
                hairSpecStrength  = 0.60f;
                faceShadowSmooth  = 0.82f;
                outlineEnabled    = true;
                outlineWidth      = 0.92f;
                outlineColor[0]   = 0.14f; outlineColor[1] = 0.10f; outlineColor[2] = 0.16f;
                colorSaturation   = 1.24f;
                colorContrast     = 1.06f;
                break;
            case 4: // Painterly / Illustration
                styleName         = "Painterly / Illustration";
                shaderPreset      = static_cast<int>(SceneShaderPreset::Painterly);
                celBands          = 4;
                celThreshold      = 0.00f;
                celSmoothness     = 0.14f;
                shadowTint[0]     = 0.42f; shadowTint[1] = 0.54f; shadowTint[2] = 0.60f;
                rimStrength       = 0.38f;
                rimPower          = 2.6f;
                rimColor[0]       = 1.00f; rimColor[1] = 0.96f; rimColor[2] = 0.84f;
                hairSpecStrength  = 0.25f;
                faceShadowSmooth  = 0.60f;
                outlineEnabled    = true;
                outlineWidth      = 0.85f;
                outlineColor[0]   = 0.16f; outlineColor[1] = 0.14f; outlineColor[2] = 0.12f;
                colorSaturation   = 1.16f;
                colorContrast     = 1.02f;
                break;
            case 5: // Studio Clay / MatCap
                styleName         = "Studio Clay / MatCap";
                shaderPreset      = static_cast<int>(SceneShaderPreset::StudioClay);
                celSmoothness     = 0.10f;
                shadowTint[0]     = 0.36f; shadowTint[1] = 0.38f; shadowTint[2] = 0.44f;
                rimStrength       = 0.35f;
                rimPower          = 3.0f;
                rimColor[0]       = 0.95f; rimColor[1] = 0.92f; rimColor[2] = 0.88f;
                outlineEnabled    = false;
                colorSaturation   = 0.30f;
                colorContrast     = 1.05f;
                break;
            case 6: // Retro / Low-Bit
                styleName         = "Retro / Low-Bit";
                shaderPreset      = static_cast<int>(SceneShaderPreset::Retro);
                celBands          = 4;
                celThreshold      = 0.02f;
                celSmoothness     = 0.02f;
                shadowTint[0]     = 0.32f; shadowTint[1] = 0.30f; shadowTint[2] = 0.42f;
                rimStrength       = 0.15f;
                outlineEnabled    = true;
                outlineWidth      = 1.00f;
                outlineColor[0]   = 0.04f; outlineColor[1] = 0.04f; outlineColor[2] = 0.06f;
                colorSaturation   = 1.08f;
                colorContrast     = 1.12f;
                break;
            default:
                break;
        }
    }

    bool saveToFile(const std::string& filepath) const {
        if (filepath.empty()) return false;
        try {
            std::filesystem::path p(filepath);
            if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path());
        } catch (...) {}
        std::ofstream out(filepath, std::ios::out | std::ios::trunc);
        if (!out.is_open()) return false;
        out << "# COGENT Engine Scene Shader Style (.cshader v2)\n";
        out << "styleName=" << styleName << "\n";
        out << "shaderPreset=" << shaderPreset << "\n";
        out << "celBands=" << celBands << "\n";
        out << "celThreshold=" << celThreshold << "\n";
        out << "celSmoothness=" << celSmoothness << "\n";
        out << "shadowTint=" << shadowTint[0] << "," << shadowTint[1] << "," << shadowTint[2] << "\n";
        out << "rimStrength=" << rimStrength << "\n";
        out << "rimPower=" << rimPower << "\n";
        out << "rimColor=" << rimColor[0] << "," << rimColor[1] << "," << rimColor[2] << "\n";
        out << "hairSpecStrength=" << hairSpecStrength << "\n";
        out << "faceShadowSmooth=" << faceShadowSmooth << "\n";
        out << "clearCoatStrength=" << clearCoatStrength << "\n";
        out << "sssWrapStrength=" << sssWrapStrength << "\n";
        out << "outlineEnabled=" << (outlineEnabled ? 1 : 0) << "\n";
        out << "outlineWidth=" << outlineWidth << "\n";
        out << "outlineColor=" << outlineColor[0] << "," << outlineColor[1] << "," << outlineColor[2] << "\n";
        out << "colorSaturation=" << colorSaturation << "\n";
        out << "colorContrast=" << colorContrast << "\n";
        out.close();
        return true;
    }

    bool loadFromFile(const std::string& filepath) {
        std::ifstream in(filepath);
        if (!in.is_open()) return false;
        SceneShaderStyle tmp{};
        std::string line;
        auto parseVec3 = [](const std::string& val, float outV[3]) {
            std::stringstream ss(val);
            std::string tok;
            for (int i = 0; i < 3 && std::getline(ss, tok, ','); ++i) {
                try { outV[i] = std::clamp(std::stof(tok), 0.0f, 1.0f); } catch (...) {}
            }
        };
        int parsedKeys = 0;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            if (!v.empty() && v.back() == '\r') v.pop_back();
            try {
                if (k == "styleName")              { tmp.styleName = v; ++parsedKeys; }
                else if (k == "shaderPreset")      { tmp.shaderPreset = std::clamp(std::stoi(v), 0, ShaderModelCount() - 1); ++parsedKeys; }
                else if (k == "celBands")          { tmp.celBands = std::clamp(std::stoi(v), 2, 6); ++parsedKeys; }
                else if (k == "celThreshold")      { tmp.celThreshold = std::clamp(std::stof(v), -0.5f, 0.5f); ++parsedKeys; }
                else if (k == "celSmoothness")     { tmp.celSmoothness = std::clamp(std::stof(v), 0.005f, 0.45f); ++parsedKeys; }
                else if (k == "shadowTint")        { parseVec3(v, tmp.shadowTint); ++parsedKeys; }
                else if (k == "rimStrength")       { tmp.rimStrength = std::clamp(std::stof(v), 0.0f, 2.5f); ++parsedKeys; }
                else if (k == "rimPower")          { tmp.rimPower = std::clamp(std::stof(v), 0.8f, 12.0f); ++parsedKeys; }
                else if (k == "rimColor")          { parseVec3(v, tmp.rimColor); ++parsedKeys; }
                else if (k == "hairSpecStrength")  { tmp.hairSpecStrength = std::clamp(std::stof(v), 0.0f, 2.5f); ++parsedKeys; }
                else if (k == "faceShadowSmooth")  { tmp.faceShadowSmooth = std::clamp(std::stof(v), 0.0f, 1.0f); ++parsedKeys; }
                else if (k == "clearCoatStrength") { tmp.clearCoatStrength = std::clamp(std::stof(v), 0.0f, 1.5f); ++parsedKeys; }
                else if (k == "sssWrapStrength")   { tmp.sssWrapStrength = std::clamp(std::stof(v), 0.0f, 1.0f); ++parsedKeys; }
                else if (k == "outlineEnabled")    { tmp.outlineEnabled = (std::stoi(v) != 0); ++parsedKeys; }
                else if (k == "outlineWidth")      { tmp.outlineWidth = std::clamp(std::stof(v), 0.2f, 4.0f); ++parsedKeys; }
                else if (k == "outlineColor")      { parseVec3(v, tmp.outlineColor); ++parsedKeys; }
                else if (k == "colorSaturation")   { tmp.colorSaturation = std::clamp(std::stof(v), 0.0f, 2.5f); ++parsedKeys; }
                else if (k == "colorContrast")     { tmp.colorContrast = std::clamp(std::stof(v), 0.4f, 2.0f); ++parsedKeys; }
            } catch (...) {}
        }
        if (parsedKeys == 0) return false;
        *this = std::move(tmp);
        return true;
    }
};

} // namespace Cogent::Renderer
