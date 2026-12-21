#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Cogent::Platform {

// ============================================================================
// [FIX-98] Platform Services: Multi-Monitor Enumeration, XInput Gamepad
//          Dual-Motor Haptics, RFC 2083 PNG Screenshot Encoder & Photo Mode
// ============================================================================

struct MonitorInfo {
    std::string name;
    int         width         = 0;
    int         height        = 0;
    int         refreshRateHz = 60;
    int         posX          = 0;
    int         posY          = 0;
    float       dpiScale      = 1.0f;
    bool        isPrimary     = false;
};

struct GamepadRumbleState {
    float    lowFreq          = 0.0f;
    float    highFreq         = 0.0f;
    float    elapsedSec       = 0.0f;
    float    durationSec      = 0.0f;
    uint16_t lastLeftMotor    = 0;
    uint16_t lastRightMotor   = 0;
    bool     active           = false;
    bool     hardwareApplied  = false;
};

struct PhotoModeState {
    bool        active                = false;
    bool        hideEditorUI          = false;
    float       fovDegrees            = 45.0f;
    float       exposure              = 1.0f;
    float       savedFovDegrees       = 45.0f;
    float       savedExposure         = 1.0f;
    bool        wasPlayingBeforePhoto = false;
    std::string lastCapturedPath;
};

class PlatformServices {
public:
    // 1. Multi-Monitor & Refresh Rate Enumeration (Win32 native + fallback)
    static std::vector<MonitorInfo> EnumerateMonitors();

    // 2. XInput Dual-Motor Gamepad Rumble Haptics (safe no-crash if no gamepad attached!)
    static void ComputeMotorWords(float low01, float high01, float elapsedSec, float durationSec,
                                  uint16_t& outLeft, uint16_t& outRight) noexcept;
    static bool SetGamepadRumble(uint32_t userIndex, float lowFreq01, float highFreq01, float durationSec = 0.35f);
    static void StopGamepadRumble(uint32_t userIndex = 0);
    static void UpdateGamepadRumble(float deltaTime);
    static GamepadRumbleState GetGamepadRumbleState(uint32_t userIndex = 0);

    // 3. RFC 2083 PNG Screenshot Encoder & BGRA->RGBA Swizzle
    static void SwizzleBGRAtoRGBA(uint8_t* pixels, size_t pixelCount, bool forceOpaqueAlpha = true) noexcept;
    static bool WritePNG(const std::string& filePath, uint32_t width, uint32_t height, const uint8_t* rgbaPixels);
    static bool VerifyPNGFile(const std::string& filePath, uint32_t* outWidth = nullptr, uint32_t* outHeight = nullptr, uint64_t* outBytes = nullptr);
    static std::string MakeTimestampedScreenshotPath(const std::string& directory = "screenshots");
};

} // namespace Cogent::Platform
