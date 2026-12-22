#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "CustomShaderLibrary.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Cogent::Renderer {

namespace fs = std::filesystem;

const char* CustomShaderLibrary::GetTemplateName(int templateIdx) {
    switch (std::clamp(templateIdx, 0, kTemplateCount - 1)) {
        case 0:  return "Standard PBR Metallic";
        case 1:  return "Stylized Cel / Toon";
        case 2:  return "Fresnel Hologram / Energy";
        case 3:  return "Animated Water / Caustics";
        case 4:  return "Dissolve / Burn Edge";
        case 5:  return "Cinematic Color Grade";
        default: return "Standard PBR Metallic";
    }
}

const char* CustomShaderLibrary::GetTemplateDescription(int templateIdx) {
    switch (std::clamp(templateIdx, 0, kTemplateCount - 1)) {
        case 0:  return "Physically based metallic/roughness surface with tunable rim and specular boost.";
        case 1:  return "Multi-band cel-shaded anime/stylized ramp with warm/cool shadow tint & Fresnel rim.";
        case 2:  return "Sci-fi holographic scanlines with pulsing cyan/gold Fresnel edge glow.";
        case 3:  return "Procedural dual-wave caustic shimmer with Fresnel sky reflection tint.";
        case 4:  return "Animated procedural 3D noise dissolve with glowing molten ember border.";
        case 5:  return "Custom filmic lift/gamma/gain color grading with subtle vignette & warmth.";
        default: return "";
    }
}

std::string CustomShaderLibrary::GetTemplateSnippet(int templateIdx) {
    switch (std::clamp(templateIdx, 0, kTemplateCount - 1)) {
        case 0:
            return
R"(// Template 0: Standard PBR Metallic + Tunable Rim
// Edit freely & click "Compile & Hot-Reload"!
vec3 EvaluateCustomShader(SurfaceInput s) {
    float ndv = clamp(dot(s.N, s.V), 0.0, 1.0);
    vec3 rim  = s.rimColor * pow(1.0 - ndv, max(s.rimPower, 1.0)) * (s.rimStrength * 0.45 + 0.12);
    vec3 col  = s.litColor + rim * (1.0 - s.roughness * 0.5);
    return col;
}
)";
        case 1:
            return
R"(// Template 1: Stylized Cel / Toon Ramp
vec3 EvaluateCustomShader(SurfaceInput s) {
    float ndl    = dot(s.N, s.sunDir) * 0.5 + 0.5;
    float bands  = max(s.celBands, 2.0);
    float q      = floor(ndl * bands) / bands;
    float smoothQ = mix(q, smoothstep(0.35, 0.65, ndl), 0.25);
    vec3 shaded  = mix(s.albedo * s.shadowTint * 0.72, s.albedo * (0.95 + s.sunColor * 0.35), smoothQ);
    float ndv    = clamp(dot(s.N, s.V), 0.0, 1.0);
    vec3 rim     = s.rimColor * pow(1.0 - ndv, max(s.rimPower, 1.5)) * max(s.rimStrength, 0.45);
    return shaded + rim + s.emissive * s.albedo;
}
)";
        case 2:
            return
R"(// Template 2: Fresnel Hologram / Energy Shield
vec3 EvaluateCustomShader(SurfaceInput s) {
    float ndv      = clamp(dot(s.N, s.V), 0.0, 1.0);
    float fresnel  = pow(1.0 - ndv, 2.6);
    float scanline = 0.72 + 0.28 * sin(s.worldPos.z * 38.0 - s.time * 6.0);
    float pulse    = 0.85 + 0.15 * sin(s.time * 3.0 + s.worldPos.x * 2.0);
    vec3 holoCyan  = vec3(0.08, 0.82, 1.00);
    vec3 holoGold  = vec3(0.95, 0.78, 0.25);
    vec3 edgeGlow  = mix(holoCyan, holoGold, 0.25 * sin(s.time + s.worldPos.y) + 0.25);
    return mix(s.litColor * 0.35, edgeGlow * 1.45, clamp(fresnel * 0.85 + 0.18, 0.0, 1.0)) * scanline * pulse;
}
)";
        case 3:
            return
R"(// Template 3: Animated Water / Caustics Shimmer
vec3 EvaluateCustomShader(SurfaceInput s) {
    float w1 = sin(s.worldPos.x * 4.2 + s.time * 2.4) * cos(s.worldPos.y * 3.7 - s.time * 1.9);
    float w2 = sin((s.worldPos.x + s.worldPos.y) * 6.5 - s.time * 3.1);
    float caustic = pow(clamp(0.5 + 0.5 * (w1 * 0.6 + w2 * 0.4), 0.0, 1.0), 4.0);
    float ndv = clamp(dot(s.N, s.V), 0.0, 1.0);
    float fres = pow(1.0 - ndv, 4.0);
    vec3 deepTint = vec3(0.04, 0.24, 0.36);
    vec3 surface  = mix(s.litColor, deepTint + s.litColor * 0.75, 0.35);
    return surface + vec3(0.35, 0.82, 1.0) * caustic * 0.45 + vec3(0.65, 0.85, 1.0) * fres * 0.42;
}
)";
        case 4:
            return
R"(// Template 4: Procedural Dissolve / Molten Burn Edge
vec3 EvaluateCustomShader(SurfaceInput s) {
    vec3 p = s.worldPos * 2.4;
    float n = fract(sin(dot(floor(p * 4.0) / 4.0, vec3(12.9898, 78.233, 37.719))) * 43758.5453);
    float wave = 0.5 + 0.5 * sin(s.worldPos.z * 3.0 + s.time * 1.4);
    float mask = mix(n, wave, 0.65);
    float edge = smoothstep(0.42, 0.50, mask) - smoothstep(0.50, 0.58, mask);
    vec3 ember = vec3(2.8, 0.65, 0.08) * edge * 2.2;
    return s.litColor + ember;
}
)";
        case 5:
        default:
            return
R"(// Template 5: Cinematic Color Grade (Lift / Gamma / Gain + Vignette)
vec3 EvaluateCustomShader(SurfaceInput s) {
    vec3 col = s.litColor;
    // Warm highlights, cool shadows (teal-orange cinema split tone)
    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    vec3 coolShadow = vec3(0.86, 0.94, 1.08);
    vec3 warmHigh   = vec3(1.10, 1.02, 0.92);
    col *= mix(coolShadow, warmHigh, smoothstep(0.10, 0.75, luma));
    // Subtle lens vignette
    vec2 d = s.uv - vec2(0.5);
    float vig = 1.0 - dot(d, d) * 0.55;
    return col * clamp(vig, 0.55, 1.0);
}
)";
    }
}

std::string CustomShaderLibrary::WrapUserFragmentGLSL(const std::string& userSnippet) {
    std::ostringstream os;
    os << R"GLSL(#version 450

layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform CameraUBO {
    mat4 view;
    mat4 proj;
    mat4 prevView;
    mat4 prevProj;
    vec3 viewPos;
    float time;
    float deltaTime;
    float _pad1;
    float _pad2;
    float viewportShadingMode;
    vec3 lightDirection;
    float debugViewMode;
    vec3 lightColor;
    float lightIntensity;
    uvec4 gridDimensions;
    vec2 screenDimensions;
    float zNear;
    float zFar;
} ubo;

layout(set = 1, binding = 0) uniform sampler2D samplerPosition;
layout(set = 1, binding = 1) uniform sampler2D samplerNormal;
layout(set = 1, binding = 2) uniform sampler2D samplerAlbedo;
layout(set = 1, binding = 3) uniform sampler2D samplerMaterial;
layout(set = 1, binding = 4) uniform sampler2D samplerSSS;
layout(set = 1, binding = 5) uniform sampler2D samplerSSAO;
layout(set = 1, binding = 6) uniform sampler2DArrayShadow samplerShadowMap;
layout(set = 1, binding = 8) uniform sampler2D samplerReflection;

layout(push_constant) uniform AtmospherePC {
    vec4 skyZenithAndFogDensity;
    vec4 skyHorizonAndAmbient;
    vec4 groundAndFogStart;
    vec4 fogColorAndEnabled;
    vec4 styleModeAndCel;
    vec4 styleShadowAndHair;
    vec4 styleRimAndFace;
    vec4 styleOutlineAndGrade;
} atmo;

struct SurfaceInput {
    vec3  worldPos;
    vec3  N;
    vec3  V;
    vec3  albedo;
    float metallic;
    float roughness;
    float ao;
    float emissive;
    vec3  litColor;
    vec3  sunDir;
    vec3  sunColor;
    float sunIntensity;
    float time;
    vec2  uv;
    float celBands;
    vec3  shadowTint;
    float rimStrength;
    float rimPower;
    vec3  rimColor;
};

const float PI = 3.14159265359;

float _D_GGX(float NdotH, float r) {
    float a = r * r; float a2 = a * a;
    float d = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-6);
}
float _G_Schlick(float NdotX, float r) {
    float k = ((r + 1.0) * (r + 1.0)) / 8.0;
    return NdotX / max(NdotX * (1.0 - k) + k, 1e-6);
}
vec3 _Fresnel(float ct, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - ct, 0.0, 1.0), 5.0);
}

// ============================================================================
// USER CUSTOM SHADER FUNCTION
// ============================================================================
)GLSL";
    os << userSnippet << "\n";
    os << R"GLSL(
// ============================================================================
// ENGINE DEFERRED ENTRYPOINT
// ============================================================================
void main() {
    vec3 WorldPos = texture(samplerPosition, inUV).rgb;
    vec3 Normal   = texture(samplerNormal, inUV).rgb;
    vec3 Albedo   = texture(samplerAlbedo, inUV).rgb;
    vec4 Material = texture(samplerMaterial, inUV);
    float ssao    = texture(samplerSSAO, inUV).r;

    if (length(Normal) < 0.01) {
        vec2 ndc = inUV * 2.0 - 1.0;
        mat4 invVP = inverse(ubo.proj * ubo.view);
        vec4 worldFar = invVP * vec4(ndc, 1.0, 1.0);
        vec3 rayDir = normalize(worldFar.xyz / worldFar.w - ubo.viewPos);
        float up = clamp(rayDir.z, -1.0, 1.0);
        vec3 skyCol = (up >= 0.0)
            ? mix(atmo.skyHorizonAndAmbient.rgb, atmo.skyZenithAndFogDensity.rgb, pow(up, 0.55))
            : mix(atmo.skyHorizonAndAmbient.rgb * 0.45, atmo.groundAndFogStart.rgb, clamp(-up * 4.0, 0.0, 1.0));
        vec3 sunTo = normalize(-ubo.lightDirection);
        float sd = max(dot(rayDir, sunTo), 0.0);
        skyCol += ubo.lightColor * (pow(sd, 32.0) * 0.25 + pow(sd, 512.0) * 1.8) * max(ubo.lightIntensity, 0.0);
        outColor = vec4(skyCol, 1.0);
        return;
    }

    vec3 N = normalize(Normal);
    vec3 V = normalize(ubo.viewPos - WorldPos);
    vec3 L = normalize(-ubo.lightDirection);
    vec3 H = normalize(V + L);

    float metallic  = clamp(Material.r, 0.0, 1.0);
    float roughness = clamp(Material.g, 0.05, 1.0);
    float ao        = clamp(Material.b, 0.0, 1.0);
    float emissive  = Material.a * 32.0;

    int vpShade = int(ubo.viewportShadingMode + 0.5);
    if (vpShade == 0) {
        float clay = mix(0.22, 0.64, (N.z * 0.5 + 0.5) * 0.55 + clamp(dot(N, V), 0.0, 1.0) * 0.45);
        outColor = vec4(vec3(clay), 1.0);
        return;
    }
    if (vpShade == 1) { Albedo = vec3(0.56); metallic = 0.04; roughness = 0.52; }

    vec3 F0 = mix(vec3(0.04), Albedo, metallic);
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 0.001);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    vec3 F = _Fresnel(HdotV, F0);
    vec3 spec = (_D_GGX(NdotH, roughness) * _G_Schlick(NdotV, roughness) * _G_Schlick(NdotL, roughness) * F) / max(4.0 * NdotV * NdotL, 0.001);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 direct = (kD * Albedo / PI + spec) * (ubo.lightColor * max(ubo.lightIntensity, 0.0)) * NdotL;

    float hemi = clamp(N.z * 0.5 + 0.5, 0.0, 1.0);
    float ambScale = max(atmo.skyHorizonAndAmbient.w, 0.0);
    vec3 skyFill = mix(atmo.groundAndFogStart.rgb, atmo.skyHorizonAndAmbient.rgb * 0.85, hemi) * ambScale;
    vec4 rtSample = texture(samplerReflection, inUV);
    vec3 kS_amb = _Fresnel(NdotV, F0);
    vec3 ambient = (1.0 - kS_amb) * (1.0 - metallic) * skyFill * Albedo * ao * ssao
                 + kS_amb * mix(skyFill * 1.1, rtSample.rgb, clamp(rtSample.a, 0.0, 1.0)) * (1.0 - roughness * 0.7);

    SurfaceInput s;
    s.worldPos     = WorldPos;
    s.N            = N;
    s.V            = V;
    s.albedo       = Albedo;
    s.metallic     = metallic;
    s.roughness    = roughness;
    s.ao           = ao * ssao;
    s.emissive     = emissive;
    s.litColor     = ambient + direct + Albedo * emissive;
    s.sunDir       = L;
    s.sunColor     = ubo.lightColor;
    s.sunIntensity = ubo.lightIntensity;
    s.time         = ubo.time;
    s.uv           = inUV;
    s.celBands     = clamp(atmo.styleModeAndCel.y, 2.0, 6.0);
    s.shadowTint   = atmo.styleShadowAndHair.rgb;
    s.rimStrength  = max(atmo.styleRimAndFace.x, 0.0);
    s.rimPower     = clamp(atmo.styleRimAndFace.y, 0.8, 12.0);
    s.rimColor     = unpackUnorm4x8(floatBitsToUint(atmo.styleRimAndFace.w)).rgb;

    vec3 finalCol = EvaluateCustomShader(s);
    float sat   = clamp(atmo.styleOutlineAndGrade.y, 0.0, 2.5);
    float contr = clamp(atmo.styleOutlineAndGrade.z, 0.4, 2.0);
    float luma  = dot(finalCol, vec3(0.2126, 0.7152, 0.0722));
    finalCol = mix(vec3(luma), finalCol, sat);
    finalCol = max((finalCol - 0.5) * contr + 0.5, vec3(0.0));
    outColor = vec4(finalCol, 1.0);
}
)GLSL";
    return os.str();
}

std::string CustomShaderLibrary::FindGlslangValidator() {
    std::error_code ec;
    if (const char* vkSdk = std::getenv("VULKAN_SDK")) {
        fs::path p = fs::path(vkSdk) / "Bin" / "glslangValidator.exe";
        if (fs::exists(p, ec)) return p.string();
        fs::path pUnix = fs::path(vkSdk) / "bin" / "glslangValidator";
        if (fs::exists(pUnix, ec)) return pUnix.string();
    }
    const char* fallbacks[] = {
        "D:/SDK/Vulkan/Bin/glslangValidator.exe",
        "C:/VulkanSDK/ci/Bin/glslangValidator.exe"
    };
    for (const char* fb : fallbacks) {
        if (fs::exists(fb, ec)) return std::string(fb);
    }
    return "glslangValidator";
}

bool CustomShaderLibrary::ValidateSPIRV(const std::vector<char>& bytes) {
    if (bytes.size() < 20 || (bytes.size() % 4) != 0) return false;
    uint32_t magic = 0;
    std::memcpy(&magic, bytes.data(), sizeof(magic));
    return magic == 0x07230203u;
}

std::string CustomShaderLibrary::SanitizeFileStem(const std::string& raw) {
    std::string out;
    for (char ch : raw) {
        unsigned char uc = static_cast<unsigned char>(ch);
        if (std::isalnum(uc) || ch == '_' || ch == '-') out.push_back(ch);
        else if (ch == ' ') out.push_back('_');
    }
    if (out.empty()) out = "CustomShader";
    return out;
}

CustomShaderCompileResult CustomShaderLibrary::CompileUserSnippetToSPIRV(
    const std::string& userSnippet,
    const std::string& shaderName)
{
    CustomShaderCompileResult res{};
    res.compilerPath = FindGlslangValidator();

    std::error_code ec;
    fs::path tmpDir = fs::temp_directory_path(ec) / "cogent_custom_shaders";
    fs::create_directories(tmpDir, ec);

    const std::string stem = SanitizeFileStem(shaderName);
    const fs::path fragPath = tmpDir / (stem + ".frag");
    const fs::path spvPath  = tmpDir / (stem + ".frag.spv");
    const fs::path logPath  = tmpDir / (stem + ".compile.log");

    {
        std::ofstream fOut(fragPath, std::ios::out | std::ios::trunc);
        if (!fOut.is_open()) {
            res.compilerLog = "Failed to write temporary GLSL source: " + fragPath.string();
            return res;
        }
        fOut << WrapUserFragmentGLSL(userSnippet);
    }
    fs::remove(spvPath, ec);
    fs::remove(logPath, ec);

    // Invoke glslangValidator safely with output redirection (no shell injection: sanitized stem & quoted paths)
    std::string cmd = "\"\"" + res.compilerPath + "\" -V \"" + fragPath.string() +
                      "\" -o \"" + spvPath.string() + "\" > \"" + logPath.string() + "\" 2>&1\"";
    int exitCode = std::system(cmd.c_str());

    if (fs::exists(logPath, ec)) {
        std::ifstream lIn(logPath);
        std::ostringstream ss;
        ss << lIn.rdbuf();
        res.compilerLog = ss.str();
    }

    if (exitCode == 0 && fs::exists(spvPath, ec)) {
        std::ifstream sIn(spvPath, std::ios::binary | std::ios::ate);
        if (sIn.is_open()) {
            const std::streamsize sz = sIn.tellg();
            if (sz > 0) {
                res.spirvBytes.resize(static_cast<size_t>(sz));
                sIn.seekg(0);
                sIn.read(res.spirvBytes.data(), sz);
            }
        }
        if (ValidateSPIRV(res.spirvBytes)) {
            res.ok = true;
            if (res.compilerLog.empty()) {
                res.compilerLog = "Compiled cleanly -> SPIR-V (" + std::to_string(res.spirvBytes.size()) + " bytes).";
            }
        } else {
            res.ok = false;
            res.compilerLog += "\nSPIR-V magic validation failed.";
        }
    } else {
        res.ok = false;
        if (res.compilerLog.empty()) {
            res.compilerLog = "Shader compiler exited with code " + std::to_string(exitCode) +
                              " (compiler: " + res.compilerPath + ").";
        }
    }
    return res;
}

void CustomShaderLibrary::loadFromDirectory(const std::string& dirPath) {
    m_entries.clear();
    std::error_code ec;
    fs::path dir(dirPath);
    if (!fs::exists(dir, ec)) return;

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string fn = entry.path().filename().string();
        if (fn.size() > 13 && fn.rfind(".cshader.glsl") == fn.size() - 13) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    for (const auto& fp : files) {
        std::ifstream in(fp);
        if (!in.is_open()) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        std::string fn = fp.filename().string();
        std::string nm = fn.substr(0, fn.size() - 13);
        CustomShaderEntry e{};
        e.name     = nm;
        e.filePath = fp.generic_string();
        e.userCode = ss.str();
        m_entries.push_back(std::move(e));
    }
}

int CustomShaderLibrary::createFromTemplate(const std::string& desiredName, int templateIdx, const std::string& dirPath) {
    std::error_code ec;
    fs::create_directories(dirPath, ec);

    std::string baseStem = SanitizeFileStem(desiredName.empty() ? GetTemplateName(templateIdx) : desiredName);
    std::string uniqueName = baseStem;
    int suffix = 2;
    auto existsName = [&](const std::string& nm) {
        for (const auto& e : m_entries) if (e.name == nm) return true;
        return false;
    };
    while (existsName(uniqueName)) {
        uniqueName = baseStem + "_" + std::to_string(suffix++);
    }

    CustomShaderEntry e{};
    e.name       = uniqueName;
    e.templateId = std::clamp(templateIdx, 0, kTemplateCount - 1);
    e.userCode   = GetTemplateSnippet(e.templateId);
    e.filePath   = (fs::path(dirPath) / (uniqueName + ".cshader.glsl")).generic_string();
    m_entries.push_back(std::move(e));
    const int idx = static_cast<int>(m_entries.size()) - 1;
    saveShader(idx);
    m_activeIndex = idx;
    return idx;
}

int CustomShaderLibrary::duplicateShader(int index, const std::string& dirPath) {
    if (index < 0 || index >= static_cast<int>(m_entries.size())) return -1;
    const auto src = m_entries[static_cast<size_t>(index)];
    int newIdx = createFromTemplate(src.name + "_Copy", src.templateId, dirPath);
    if (newIdx >= 0) {
        m_entries[static_cast<size_t>(newIdx)].userCode = src.userCode;
        saveShader(newIdx);
    }
    return newIdx;
}

bool CustomShaderLibrary::saveShader(int index) {
    if (index < 0 || index >= static_cast<int>(m_entries.size())) return false;
    auto& e = m_entries[static_cast<size_t>(index)];
    if (e.filePath.empty()) return false;
    std::error_code ec;
    fs::create_directories(fs::path(e.filePath).parent_path(), ec);
    std::ofstream out(e.filePath, std::ios::out | std::ios::trunc);
    if (!out.is_open()) return false;
    out << e.userCode;
    return true;
}

bool CustomShaderLibrary::deleteShader(int index) {
    if (index < 0 || index >= static_cast<int>(m_entries.size())) return false;
    std::error_code ec;
    if (!m_entries[static_cast<size_t>(index)].filePath.empty()) {
        fs::remove(m_entries[static_cast<size_t>(index)].filePath, ec);
    }
    m_entries.erase(m_entries.begin() + index);
    if (m_activeIndex == index) m_activeIndex = -1;
    else if (m_activeIndex > index) --m_activeIndex;
    return true;
}

} // namespace Cogent::Renderer
