#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>

namespace Cogent::Core {

// ============================================================================
// [FIX-82] MSDF Resolution-Independent Text/Icon Generator & Localization (i18n)
//   Part A: Viktor Chlumsky (2015) Multi-Channel Signed Distance Field (MSDF)
//           sd    = median(r, g, b) = max(min(r, g), min(max(r, g), b))
//           alpha = clamp((sd - 0.5) / screenPxWidth + 0.5, 0, 1)
//           Preserves exact 90-degree sharp corners under arbitrary magnification!
//   Part B: LocalizationManager (EN / ID / JA String Tables, CSV & JSON loaders,
//           CLDR Pluralization, Fallback Chain, and @loc:key instant hot-swap!)
// ============================================================================

struct MSDFBitmap {
    int width   = 0;
    int height  = 0;
    float pxRange = 4.0f; // Distance field range in texels
    // RGB float channels in [0..1] where 0.5 = exact contour boundary
    std::vector<glm::vec3> pixels;

    bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
    glm::vec3 getTexel(int x, int y) const {
        if (empty()) return glm::vec3(0.0f);
        x = std::clamp(x, 0, width - 1);
        y = std::clamp(y, 0, height - 1);
        return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
    }
};

struct SDFBitmap {
    int width   = 0;
    int height  = 0;
    float pxRange = 4.0f;
    // Single-channel signed distance in [0..1] where 0.5 = contour boundary
    std::vector<float> pixels;

    bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
    float getTexel(int x, int y) const {
        if (empty()) return 0.0f;
        x = std::clamp(x, 0, width - 1);
        y = std::clamp(y, 0, height - 1);
        return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
    }
};

class MSDFGenerator {
public:
    // Exact Viktor Chlumsky (2015) 3-channel median reconstruction
    static float Median(float r, float g, float b) {
        return std::max(std::min(r, g), std::min(std::max(r, g), b));
    }

    static float Median(const glm::vec3& rgb) {
        return Median(rgb.r, rgb.g, rgb.b);
    }

    // Screen-space anti-aliased alpha coverage from reconstructed MSDF distance
    static float EvaluateAlpha(float sd, float screenPxWidth) {
        const float w = std::max(screenPxWidth, 1e-5f);
        return std::clamp((sd - 0.5f) / w + 0.5f, 0.0f, 1.0f);
    }

    // Evaluate crisp resolution-independent outline alpha (0 = outside, 1 = inside outline band)
    static float EvaluateOutlineAlpha(float sd, float outlineHalfWidthNorm, float screenPxWidth) {
        const float outerEdge = std::clamp(0.5f - outlineHalfWidthNorm, 0.0f, 0.5f);
        const float w = std::max(screenPxWidth, 1e-5f);
        return std::clamp((sd - outerEdge) / w + 0.5f, 0.0f, 1.0f);
    }

    // Generate 3-channel MSDF for any CCW closed polygon in normalized [0,1]^2 domain
    // Uses Chlumsky cyclic edge coloring (Yellow/Cyan/Magenta) + signed pseudo-distance!
    static MSDFBitmap GeneratePolygonMSDF(
        const std::vector<glm::vec2>& ccwPolygon,
        int width,
        int height,
        float pxRange = 4.0f
    );

    // Generate standard 1-channel SDF for the same CCW closed polygon (for corner-sharpness comparison)
    static SDFBitmap GeneratePolygonSDF(
        const std::vector<glm::vec2>& ccwPolygon,
        int width,
        int height,
        float pxRange = 4.0f
    );

    // Bilinear texture lookup in [0,1]^2 (exact GPU sampler2D bilinear filtering behavior!)
    static glm::vec3 SampleBilinearMSDF(const MSDFBitmap& bmp, float u, float v);
    static float     SampleBilinearSDF(const SDFBitmap& bmp, float u, float v);

    // Reconstruct signed distance in texel units (0.0 = exact boundary) via bilinear + median
    static float SampleSignedDistanceTexelsMSDF(const MSDFBitmap& bmp, float u, float v) {
        const glm::vec3 rgb = SampleBilinearMSDF(bmp, u, v);
        return (Median(rgb) - 0.5f) * bmp.pxRange;
    }

    static float SampleSignedDistanceTexelsSDF(const SDFBitmap& bmp, float u, float v) {
        return (SampleBilinearSDF(bmp, u, v) - 0.5f) * bmp.pxRange;
    }
};

// ============================================================================
// Localization (i18n) Manager — EN / ID / JA String Tables, CSV/JSON & Pluralization
// ============================================================================
class LocalizationManager {
public:
    LocalizationManager();

    // Global engine singleton used by Editor UI, ViewportUIRenderer, and CVar ui.locale
    static LocalizationManager& Global();

    // Register built-in universal UI string table (EN / ID / JA — zero game-specific hardcoding)
    void loadBuiltinDefaults();

    // Switch active locale immediately ("en", "id", "ja", or any custom ISO code)
    bool setLocale(const std::string& localeCode);
    const std::string& getLocale() const { return m_activeLocale; }
    void setFallbackLocale(const std::string& fallbackCode);
    const std::string& getFallbackLocale() const { return m_fallbackLocale; }

    // Monotonic version counter incremented on every locale switch or table update
    uint64_t getVersion() const { return m_version; }

    // Available locales currently registered
    std::vector<std::string> getAvailableLocales() const;

    // Direct entry mutation
    void setEntry(const std::string& localeCode, const std::string& key, const std::string& value);
    bool hasKey(const std::string& key, const std::string& localeCode = "") const;

    // String lookup with active -> fallback ("en") -> raw key guarantee
    std::string get(const std::string& key) const;
    std::string getForLocale(const std::string& localeCode, const std::string& key) const;

    // CLDR-style plural formatting: resolves "<keyBase>.zero" / ".one" / ".other" and substitutes {n}/{count}
    std::string formatPlural(const std::string& keyBase, int count) const;

    // Resolve UIWidget text tags:
    //   "@loc:ui.start_game"      -> localized string
    //   "@loc:ui.items|5"         -> plural-formatted string ("5 items" / "5 barang" / "5個のアイテム")
    //   "Score: @{ui.score}"      -> inline token substitution
    //   Plain text without tags   -> returned unchanged
    std::string resolveWidgetText(const std::string& rawText) const;

    // Load CSV string table: header "key,en,id,ja" + rows with RFC-4180 quote handling
    bool loadCSV(const std::string& csvContent);
    // Load JSON string table: { "en": { "key": "val" }, "id": { "key": "val" } }
    bool loadJSON(const std::string& jsonContent);
    // Auto-detect CSV/JSON from file path
    bool loadFromFile(const std::string& filePath);

    size_t getEntryCount(const std::string& localeCode) const;

private:
    static std::string normalizeLocale(const std::string& code);
    static std::string replaceCountPlaceholders(const std::string& tmpl, int count);

    std::string m_activeLocale   = "en";
    std::string m_fallbackLocale = "en";
    uint64_t    m_version        = 1;
    // localeCode -> (key -> localized string)
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> m_tables;
};

} // namespace Cogent::Core
