#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <string>
#include <vector>

namespace Cogent::Renderer {

// ============================================================================
// [FIX-110] Custom User GLSL Shader Creator, 6 Starter Templates & Runtime
//           GLSL -> Vulkan SPIR-V Compiler / Hot-Reload Library
// ============================================================================
struct CustomShaderEntry {
    std::string name;
    std::string filePath;
    int         templateId = 0;
    std::string userCode;         // Editable EvaluateCustomShader(SurfaceInput s) GLSL snippet
    std::string lastCompileLog;
    bool        compiledOk = false;
    size_t      lastSpirvBytes = 0;
};

struct CustomShaderCompileResult {
    bool              ok = false;
    std::vector<char> spirvBytes;
    std::string       compilerLog;
    std::string       compilerPath;
};

class CustomShaderLibrary {
public:
    static constexpr int kTemplateCount = 6;

    static const char* GetTemplateName(int templateIdx);
    static const char* GetTemplateDescription(int templateIdx);
    static std::string GetTemplateSnippet(int templateIdx);

    // Wraps a user's `vec3 EvaluateCustomShader(SurfaceInput s)` GLSL snippet into a complete
    // Vulkan 450 fragment shader matching DeferredLightingPass Set 0/1/2 + AtmospherePC (128B)!
    static std::string WrapUserFragmentGLSL(const std::string& userSnippet);

    // Auto-locates glslangValidator (VULKAN_SDK/Bin, D:/SDK/Vulkan/Bin, or PATH)
    static std::string FindGlslangValidator();

    // Validates SPIR-V header magic (0x07230203) and 4-byte word alignment
    static bool ValidateSPIRV(const std::vector<char>& bytes);

    // Compiles user GLSL snippet -> Vulkan SPIR-V bytecode at runtime (never throws or crashes!)
    static CustomShaderCompileResult CompileUserSnippetToSPIRV(
        const std::string& userSnippet,
        const std::string& shaderName = "CustomShader");

    // Library persistence in `Assets/Shaders/Custom/*.cshader.glsl`
    void loadFromDirectory(const std::string& dirPath = "Assets/Shaders/Custom");
    int  createFromTemplate(const std::string& desiredName, int templateIdx, const std::string& dirPath = "Assets/Shaders/Custom");
    int  duplicateShader(int index, const std::string& dirPath = "Assets/Shaders/Custom");
    bool saveShader(int index);
    bool deleteShader(int index);

    std::vector<CustomShaderEntry>&       getEntries()       { return m_entries; }
    const std::vector<CustomShaderEntry>& getEntries() const { return m_entries; }
    int  getActiveShaderIndex() const { return m_activeIndex; }
    void setActiveShaderIndex(int idx) { m_activeIndex = idx; }

private:
    static std::string SanitizeFileStem(const std::string& raw);
    std::vector<CustomShaderEntry> m_entries;
    int m_activeIndex = -1;
};

} // namespace Cogent::Renderer
