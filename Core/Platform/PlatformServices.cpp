#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "PlatformServices.hpp"
#include "../../Tools/DeltaPatcher.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace Cogent::Platform {

namespace {

inline void AppendBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

inline uint32_t ReadBE32(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
            static_cast<uint32_t>(p[3]);
}

void AppendPNGChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* data, size_t len) {
    AppendBE32(out, static_cast<uint32_t>(len));
    const size_t typeStart = out.size();
    out.insert(out.end(), type, type + 4);
    if (len > 0 && data != nullptr) {
        out.insert(out.end(), data, data + len);
    }
    const uint32_t crc = Cogent::Tools::ComputeCRC32(out.data() + typeStart, 4u + len);
    AppendBE32(out, crc);
}

uint32_t ComputeAdler32(const uint8_t* data, size_t len) noexcept {
    constexpr uint32_t MOD_ADLER = 65521u;
    uint32_t a = 1u, b = 0u;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % MOD_ADLER;
        b = (b + a) % MOD_ADLER;
    }
    return (b << 16) | a;
}

#ifdef _WIN32
struct XInputVibrationCompat {
    WORD wLeftMotorSpeed;
    WORD wRightMotorSpeed;
};
using PFN_XInputSetState = DWORD(WINAPI*)(DWORD, XInputVibrationCompat*);

PFN_XInputSetState GetXInputSetStateFn() noexcept {
    static bool initialized = false;
    static PFN_XInputSetState fn = nullptr;
    if (!initialized) {
        initialized = true;
        const char* dlls[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
        for (const char* dll : dlls) {
            HMODULE hMod = LoadLibraryA(dll);
            if (hMod) {
                fn = reinterpret_cast<PFN_XInputSetState>(GetProcAddress(hMod, "XInputSetState"));
                if (fn) break;
            }
        }
    }
    return fn;
}

BOOL CALLBACK Win32MonitorEnumProc(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<MonitorInfo>*>(lParam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) return TRUE;

    MonitorInfo info{};
    info.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    info.posX      = static_cast<int>(mi.rcMonitor.left);
    info.posY      = static_cast<int>(mi.rcMonitor.top);
    info.width     = static_cast<int>(mi.rcMonitor.right - mi.rcMonitor.left);
    info.height    = static_cast<int>(mi.rcMonitor.bottom - mi.rcMonitor.top);
    info.refreshRateHz = 60;
    info.dpiScale  = 1.0f;

    // Convert UTF-16 device name (e.g. \\.\DISPLAY1) to ASCII string
    char nameBuf[64]{};
    int written = WideCharToMultiByte(CP_UTF8, 0, mi.szDevice, -1, nameBuf, static_cast<int>(sizeof(nameBuf)), nullptr, nullptr);
    info.name = (written > 0) ? std::string(nameBuf) : ("DISPLAY_" + std::to_string(list->size() + 1));

    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) {
        if (dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0) {
            info.width  = static_cast<int>(dm.dmPelsWidth);
            info.height = static_cast<int>(dm.dmPelsHeight);
        }
        if (dm.dmDisplayFrequency >= 30u && dm.dmDisplayFrequency <= 1000u) {
            info.refreshRateHz = static_cast<int>(dm.dmDisplayFrequency);
        }
    }
    list->push_back(std::move(info));
    return TRUE;
}
#endif

constexpr uint32_t kMaxGamepads = 4u;
std::array<GamepadRumbleState, kMaxGamepads> g_rumbleStates{};

bool ApplyHardwareRumble(uint32_t userIndex, uint16_t leftMotor, uint16_t rightMotor) noexcept {
#ifdef _WIN32
    if (userIndex >= kMaxGamepads) return false;
    auto fn = GetXInputSetStateFn();
    if (!fn) return false;
    XInputVibrationCompat vib{};
    vib.wLeftMotorSpeed  = leftMotor;
    vib.wRightMotorSpeed = rightMotor;
    return (fn(static_cast<DWORD>(userIndex), &vib) == ERROR_SUCCESS);
#else
    (void)userIndex; (void)leftMotor; (void)rightMotor;
    return false;
#endif
}

} // namespace

// ============================================================================
// 1. MULTI-MONITOR & REFRESH RATE ENUMERATION
// ============================================================================
std::vector<MonitorInfo> PlatformServices::EnumerateMonitors() {
    std::vector<MonitorInfo> result;
#ifdef _WIN32
    EnumDisplayMonitors(nullptr, nullptr, Win32MonitorEnumProc, reinterpret_cast<LPARAM>(&result));
#endif
    if (result.empty()) {
        MonitorInfo fallback{};
        fallback.name          = "PrimaryDisplay";
        fallback.width         = 1920;
        fallback.height        = 1080;
        fallback.refreshRateHz = 60;
        fallback.isPrimary     = true;
        result.push_back(std::move(fallback));
    }
    // Sort primary display first
    std::stable_sort(result.begin(), result.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        return a.isPrimary && !b.isPrimary;
    });
    return result;
}

// ============================================================================
// 2. XINPUT DUAL-MOTOR GAMEPAD HAPTICS
// ============================================================================
void PlatformServices::ComputeMotorWords(float low01, float high01, float elapsedSec, float durationSec,
                                         uint16_t& outLeft, uint16_t& outRight) noexcept {
    const float low  = std::clamp(low01, 0.0f, 1.0f);
    const float high = std::clamp(high01, 0.0f, 1.0f);
    float env = 1.0f;
    if (durationSec > 1e-5f) {
        env = std::clamp(1.0f - (elapsedSec / durationSec), 0.0f, 1.0f);
    } else if (elapsedSec > 0.0f) {
        env = 0.0f;
    }
    outLeft  = static_cast<uint16_t>(std::lround(low * env * 65535.0f));
    outRight = static_cast<uint16_t>(std::lround(high * env * 65535.0f));
}

bool PlatformServices::SetGamepadRumble(uint32_t userIndex, float lowFreq01, float highFreq01, float durationSec) {
    if (userIndex >= kMaxGamepads) return false;
    auto& st = g_rumbleStates[userIndex];
    st.lowFreq     = std::clamp(lowFreq01, 0.0f, 1.0f);
    st.highFreq    = std::clamp(highFreq01, 0.0f, 1.0f);
    st.elapsedSec  = 0.0f;
    st.durationSec = std::max(0.0f, durationSec);
    st.active      = (st.lowFreq > 0.001f || st.highFreq > 0.001f) && (st.durationSec > 0.0f);

    ComputeMotorWords(st.lowFreq, st.highFreq, 0.0f, st.durationSec, st.lastLeftMotor, st.lastRightMotor);
    st.hardwareApplied = ApplyHardwareRumble(userIndex, st.lastLeftMotor, st.lastRightMotor);
    return st.hardwareApplied;
}

void PlatformServices::StopGamepadRumble(uint32_t userIndex) {
    if (userIndex >= kMaxGamepads) return;
    auto& st = g_rumbleStates[userIndex];
    st = GamepadRumbleState{};
    ApplyHardwareRumble(userIndex, 0u, 0u);
}

void PlatformServices::UpdateGamepadRumble(float deltaTime) {
    if (deltaTime <= 0.0f) return;
    for (uint32_t i = 0; i < kMaxGamepads; ++i) {
        auto& st = g_rumbleStates[i];
        if (!st.active) continue;
        st.elapsedSec += deltaTime;
        if (st.elapsedSec >= st.durationSec) {
            st.active         = false;
            st.lastLeftMotor  = 0u;
            st.lastRightMotor = 0u;
            ApplyHardwareRumble(i, 0u, 0u);
        } else {
            ComputeMotorWords(st.lowFreq, st.highFreq, st.elapsedSec, st.durationSec, st.lastLeftMotor, st.lastRightMotor);
            st.hardwareApplied = ApplyHardwareRumble(i, st.lastLeftMotor, st.lastRightMotor);
        }
    }
}

GamepadRumbleState PlatformServices::GetGamepadRumbleState(uint32_t userIndex) {
    if (userIndex >= kMaxGamepads) return GamepadRumbleState{};
    return g_rumbleStates[userIndex];
}

// ============================================================================
// 3. RFC 2083 PNG SCREENSHOT ENCODER (ZERO-DEPENDENCY ZLIB STORED DEFLATE)
// ============================================================================
void PlatformServices::SwizzleBGRAtoRGBA(uint8_t* pixels, size_t pixelCount, bool forceOpaqueAlpha) noexcept {
    if (!pixels) return;
    for (size_t i = 0; i < pixelCount; ++i) {
        uint8_t* p = pixels + i * 4u;
        std::swap(p[0], p[2]); // B <-> R
        if (forceOpaqueAlpha) p[3] = 255u;
    }
}

bool PlatformServices::WritePNG(const std::string& filePath, uint32_t width, uint32_t height, const uint8_t* rgbaPixels) {
    if (width == 0 || height == 0 || !rgbaPixels || filePath.empty()) return false;

    std::error_code ec;
    const fs::path p(filePath);
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }

    // Build filtered scanlines: [filter=0 (None), R, G, B, A, ...] per row
    const size_t rowBytes = static_cast<size_t>(width) * 4u;
    const size_t rawLen   = static_cast<size_t>(height) * (1u + rowBytes);
    std::vector<uint8_t> raw(rawLen);
    for (uint32_t y = 0; y < height; ++y) {
        uint8_t* dstRow = raw.data() + static_cast<size_t>(y) * (1u + rowBytes);
        dstRow[0] = 0u; // PNG Filter Type 0 (None)
        std::memcpy(dstRow + 1u, rgbaPixels + static_cast<size_t>(y) * rowBytes, rowBytes);
    }

    // Wrap raw scanlines in RFC 1950 zlib stream using uncompressed DEFLATE blocks (<= 65535B each)
    constexpr size_t kMaxDeflateBlock = 65535u;
    const size_t blockCount = (rawLen + kMaxDeflateBlock - 1u) / kMaxDeflateBlock;
    std::vector<uint8_t> zlibStream;
    zlibStream.reserve(2u + rawLen + blockCount * 5u + 4u);
    zlibStream.push_back(0x78u); // CMF: Deflate, 32K window
    zlibStream.push_back(0x01u); // FLG: Check bits valid ((0x78*256+0x01) % 31 == 0)

    size_t offset = 0;
    while (offset < rawLen) {
        const size_t chunk   = std::min<size_t>(kMaxDeflateBlock, rawLen - offset);
        const bool   isFinal = (offset + chunk >= rawLen);
        const uint16_t len16  = static_cast<uint16_t>(chunk);
        const uint16_t nlen16 = static_cast<uint16_t>(~len16);

        zlibStream.push_back(isFinal ? 0x01u : 0x00u); // BFINAL | BTYPE=00 (stored)
        zlibStream.push_back(static_cast<uint8_t>(len16 & 0xFFu));
        zlibStream.push_back(static_cast<uint8_t>((len16 >> 8) & 0xFFu));
        zlibStream.push_back(static_cast<uint8_t>(nlen16 & 0xFFu));
        zlibStream.push_back(static_cast<uint8_t>((nlen16 >> 8) & 0xFFu));
        zlibStream.insert(zlibStream.end(),
                          raw.begin() + static_cast<std::ptrdiff_t>(offset),
                          raw.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
        offset += chunk;
    }
    AppendBE32(zlibStream, ComputeAdler32(raw.data(), raw.size()));

    // Assemble full PNG byte stream: Signature + IHDR + IDAT + IEND
    std::vector<uint8_t> png;
    png.reserve(8u + 25u + 12u + zlibStream.size() + 12u);
    static constexpr uint8_t kSig[8] = { 0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    png.insert(png.end(), kSig, kSig + 8);

    std::vector<uint8_t> ihdr;
    ihdr.reserve(13u);
    AppendBE32(ihdr, width);
    AppendBE32(ihdr, height);
    ihdr.push_back(8u); // Bit depth: 8
    ihdr.push_back(6u); // Color type: RGBA
    ihdr.push_back(0u); // Compression: Deflate
    ihdr.push_back(0u); // Filter: Adaptive
    ihdr.push_back(0u); // Interlace: None
    AppendPNGChunk(png, "IHDR", ihdr.data(), ihdr.size());
    AppendPNGChunk(png, "IDAT", zlibStream.data(), zlibStream.size());
    AppendPNGChunk(png, "IEND", nullptr, 0u);

    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    out.flush();
    return static_cast<bool>(out);
}

bool PlatformServices::VerifyPNGFile(const std::string& filePath, uint32_t* outWidth, uint32_t* outHeight, uint64_t* outBytes) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) return false;
    in.seekg(0, std::ios::end);
    const auto sz = in.tellg();
    if (sz < 33) return false;
    in.seekg(0, std::ios::beg);

    uint8_t hdr[24]{};
    in.read(reinterpret_cast<char*>(hdr), 24);
    if (!in) return false;

    static constexpr uint8_t kSig[8] = { 0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    if (std::memcmp(hdr, kSig, 8) != 0) return false;
    if (std::memcmp(hdr + 12, "IHDR", 4) != 0) return false;

    const uint32_t w = ReadBE32(hdr + 16);
    const uint32_t h = ReadBE32(hdr + 20);
    if (w == 0 || h == 0) return false;

    if (outWidth)  *outWidth  = w;
    if (outHeight) *outHeight = h;
    if (outBytes)  *outBytes  = static_cast<uint64_t>(sz);
    return true;
}

std::string PlatformServices::MakeTimestampedScreenshotPath(const std::string& directory) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    char name[64];
    std::snprintf(name, sizeof(name), "cogent_%04d%02d%02d_%02d%02d%02d.png",
        tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
        tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    const fs::path dir = directory.empty() ? fs::path("screenshots") : fs::path(directory);
    return (dir / name).string();
}

} // namespace Cogent::Platform
