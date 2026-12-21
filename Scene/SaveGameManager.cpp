#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "SaveGameManager.hpp"
#include "../Tools/DeltaPatcher.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace Cogent::Scene {

namespace {

inline void AppendU8(std::vector<uint8_t>& buf, uint8_t v) { buf.push_back(v); }
inline void AppendU16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}
inline void AppendU32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}
inline void AppendI32(std::vector<uint8_t>& buf, int32_t v) {
    uint32_t u = 0; std::memcpy(&u, &v, 4); AppendU32(buf, u);
}
inline void AppendU64(std::vector<uint8_t>& buf, uint64_t v) {
    AppendU32(buf, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    AppendU32(buf, static_cast<uint32_t>(v >> 32));
}
inline void AppendI64(std::vector<uint8_t>& buf, int64_t v) {
    uint64_t u = 0; std::memcpy(&u, &v, 8); AppendU64(buf, u);
}
inline void AppendF32(std::vector<uint8_t>& buf, float v) {
    uint32_t u = 0; std::memcpy(&u, &v, 4); AppendU32(buf, u);
}
inline void AppendF64(std::vector<uint8_t>& buf, double v) {
    uint64_t u = 0; std::memcpy(&u, &v, 8); AppendU64(buf, u);
}
inline void AppendString(std::vector<uint8_t>& buf, const std::string& s) {
    AppendU32(buf, static_cast<uint32_t>(s.size()));
    buf.insert(buf.end(), s.begin(), s.end());
}
inline void AppendMat4(std::vector<uint8_t>& buf, const glm::mat4& m) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            AppendF32(buf, m[c][r]);
        }
    }
}

inline bool ReadU8(const std::vector<uint8_t>& b, size_t& cur, uint8_t& out) noexcept {
    if (cur + 1 > b.size()) return false;
    out = b[cur++];
    return true;
}
inline bool ReadU16(const std::vector<uint8_t>& b, size_t& cur, uint16_t& out) noexcept {
    if (cur + 2 > b.size()) return false;
    out = static_cast<uint16_t>(b[cur]) | (static_cast<uint16_t>(b[cur + 1]) << 8);
    cur += 2;
    return true;
}
inline bool ReadU32(const std::vector<uint8_t>& b, size_t& cur, uint32_t& out) noexcept {
    if (cur + 4 > b.size()) return false;
    out = static_cast<uint32_t>(b[cur]) |
         (static_cast<uint32_t>(b[cur + 1]) << 8) |
         (static_cast<uint32_t>(b[cur + 2]) << 16) |
         (static_cast<uint32_t>(b[cur + 3]) << 24);
    cur += 4;
    return true;
}
inline bool ReadI32(const std::vector<uint8_t>& b, size_t& cur, int32_t& out) noexcept {
    uint32_t u = 0; if (!ReadU32(b, cur, u)) return false;
    std::memcpy(&out, &u, 4); return true;
}
inline bool ReadU64(const std::vector<uint8_t>& b, size_t& cur, uint64_t& out) noexcept {
    uint32_t lo = 0, hi = 0;
    if (!ReadU32(b, cur, lo) || !ReadU32(b, cur, hi)) return false;
    out = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    return true;
}
inline bool ReadI64(const std::vector<uint8_t>& b, size_t& cur, int64_t& out) noexcept {
    uint64_t u = 0; if (!ReadU64(b, cur, u)) return false;
    std::memcpy(&out, &u, 8); return true;
}
inline bool ReadF32(const std::vector<uint8_t>& b, size_t& cur, float& out) noexcept {
    uint32_t u = 0; if (!ReadU32(b, cur, u)) return false;
    std::memcpy(&out, &u, 4); return true;
}
inline bool ReadF64(const std::vector<uint8_t>& b, size_t& cur, double& out) noexcept {
    uint64_t u = 0; if (!ReadU64(b, cur, u)) return false;
    std::memcpy(&out, &u, 8); return true;
}
inline bool ReadString(const std::vector<uint8_t>& b, size_t& cur, std::string& out, uint32_t maxLen = 1048576u) {
    uint32_t len = 0;
    if (!ReadU32(b, cur, len) || len > maxLen || cur + len > b.size()) return false;
    out.assign(reinterpret_cast<const char*>(b.data() + cur), len);
    cur += len;
    return true;
}
inline bool ReadMat4(const std::vector<uint8_t>& b, size_t& cur, glm::mat4& m) noexcept {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (!ReadF32(b, cur, m[c][r])) return false;
        }
    }
    return true;
}

std::string MakeTimestampISO(int64_t unixSec) {
    std::time_t tt = static_cast<std::time_t>(unixSec);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
        tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
        tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return std::string(buf);
}

std::string MakeDefaultSlotName(int32_t slotId) {
    if (slotId == QUICKSAVE_SLOT) return "QuickSave";
    if (slotId == AUTOSAVE_SLOT)  return "AutoSave";
    return "Slot " + std::to_string(slotId);
}

bool ParseVerifiedFile(const std::string& path,
                       SaveSlotMetadata& outMeta,
                       std::unordered_map<std::string, SaveVar>* outVars,
                       std::string* outRpgJson,
                       std::vector<SavedActorSnapshot>* outActors,
                       std::string& errOut) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        errOut = "Save file not found: " + path;
        return false;
    }
    in.seekg(0, std::ios::end);
    const auto fsz = in.tellg();
    if (fsz < 20) {
        errOut = "Save file truncated (< 20B header)";
        return false;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> raw(static_cast<size_t>(fsz));
    in.read(reinterpret_cast<char*>(raw.data()), fsz);
    if (!in) {
        errOut = "Failed to read save file bytes";
        return false;
    }

    size_t cur = 0;
    uint32_t magic = 0, payloadSize = 0, storedCrc = 0;
    uint16_t version = 0, flags = 0;
    int32_t slotId = 0;
    if (!ReadU32(raw, cur, magic) || magic != CSAV_MAGIC) { errOut = "Invalid CSAV magic"; return false; }
    if (!ReadU16(raw, cur, version) || version != CSAV_VERSION) { errOut = "Unsupported CSAV version"; return false; }
    if (!ReadU16(raw, cur, flags)) { errOut = "Truncated header"; return false; }
    (void)flags;
    if (!ReadU32(raw, cur, payloadSize) || !ReadU32(raw, cur, storedCrc) || !ReadI32(raw, cur, slotId)) {
        errOut = "Truncated header";
        return false;
    }
    if (raw.size() != 20u + static_cast<size_t>(payloadSize)) {
        errOut = "Save file size mismatch";
        return false;
    }

    // Strict IEEE 802.3 CRC32 verification over the entire payload
    const uint32_t actualCrc = Cogent::Tools::ComputeCRC32(raw.data() + 20u, payloadSize);
    if (actualCrc != storedCrc) {
        errOut = "Save file CRC32 corruption detected!";
        return false;
    }

    SaveSlotMetadata meta{};
    meta.slotId       = slotId;
    meta.payloadCRC32 = storedCrc;
    meta.fileBytes    = static_cast<uint64_t>(raw.size());
    if (!ReadString(raw, cur, meta.slotName, 256u) ||
        !ReadString(raw, cur, meta.mapName, 512u) ||
        !ReadI64(raw, cur, meta.timestampUnix) ||
        !ReadString(raw, cur, meta.timestampISO, 64u) ||
        !ReadF64(raw, cur, meta.playtimeSeconds)) {
        errOut = "Corrupted save metadata";
        return false;
    }

    uint32_t varCount = 0;
    if (!ReadU32(raw, cur, varCount) || varCount > 100000u) {
        errOut = "Invalid variable count";
        return false;
    }
    meta.variableCount = varCount;

    std::unordered_map<std::string, SaveVar> parsedVars;
    parsedVars.reserve(varCount);
    for (uint32_t i = 0; i < varCount; ++i) {
        std::string key;
        uint8_t t = 0;
        if (!ReadString(raw, cur, key, 256u) || !ReadU8(raw, cur, t)) {
            errOut = "Corrupted variable entry";
            return false;
        }
        SaveVar sv{};
        sv.type = static_cast<SaveVarType>(t);
        if (sv.type == SaveVarType::Number) {
            if (!ReadF64(raw, cur, sv.numVal)) return false;
        } else if (sv.type == SaveVarType::Bool) {
            uint8_t b = 0;
            if (!ReadU8(raw, cur, b)) return false;
            sv.boolVal = (b != 0u);
        } else if (sv.type == SaveVarType::String) {
            if (!ReadString(raw, cur, sv.strVal, 65536u)) return false;
        } else {
            errOut = "Unknown variable type";
            return false;
        }
        parsedVars[key] = std::move(sv);
    }

    std::string parsedRpgJson;
    if (!ReadString(raw, cur, parsedRpgJson, 2097152u)) {
        errOut = "Corrupted RPG JSON block";
        return false;
    }

    uint32_t actorCount = 0;
    if (!ReadU32(raw, cur, actorCount) || actorCount > 100000u) {
        errOut = "Invalid actor count";
        return false;
    }
    meta.actorCount = actorCount;

    std::vector<SavedActorSnapshot> parsedActors;
    parsedActors.reserve(actorCount);
    for (uint32_t i = 0; i < actorCount; ++i) {
        SavedActorSnapshot snap{};
        uint8_t vis = 1u, gas = 0u;
        if (!ReadU64(raw, cur, snap.uuid) ||
            !ReadString(raw, cur, snap.name, 512u) ||
            !ReadMat4(raw, cur, snap.model) ||
            !ReadMat4(raw, cur, snap.localModel) ||
            !ReadF32(raw, cur, snap.color.x) || !ReadF32(raw, cur, snap.color.y) ||
            !ReadF32(raw, cur, snap.color.z) || !ReadF32(raw, cur, snap.color.w) ||
            !ReadU8(raw, cur, vis) || !ReadU8(raw, cur, gas)) {
            errOut = "Corrupted actor entry";
            return false;
        }
        snap.visible = (vis != 0u);
        snap.hasGAS  = (gas != 0u);
        if (snap.hasGAS) {
            if (!ReadF32(raw, cur, snap.hp) || !ReadF32(raw, cur, snap.maxHp) ||
                !ReadF32(raw, cur, snap.mp) || !ReadF32(raw, cur, snap.maxMp) ||
                !ReadF32(raw, cur, snap.stamina) || !ReadF32(raw, cur, snap.armor)) {
                errOut = "Corrupted GAS actor state";
                return false;
            }
        }
        parsedActors.push_back(std::move(snap));
    }

    if (cur != raw.size()) {
        errOut = "Unexpected trailing bytes in save file";
        return false;
    }

    outMeta = std::move(meta);
    if (outVars)    *outVars    = std::move(parsedVars);
    if (outRpgJson) *outRpgJson = std::move(parsedRpgJson);
    if (outActors)  *outActors  = std::move(parsedActors);
    return true;
}

} // namespace

void SaveGameManager::setSaveDirectory(const std::string& dirPath) {
    m_saveDir = dirPath.empty() ? std::string("./saves") : dirPath;
}

std::string SaveGameManager::getSlotFilePath(int32_t slotId) const {
    const fs::path base(m_saveDir);
    if (slotId == QUICKSAVE_SLOT) return (base / "quicksave.csave").string();
    if (slotId == AUTOSAVE_SLOT)  return (base / "autosave.csave").string();
    return (base / ("save_slot_" + std::to_string(slotId) + ".csave")).string();
}

void SaveGameManager::setNumber(const std::string& key, double val) {
    m_vars[key] = SaveVar::FromNumber(val);
}

void SaveGameManager::setBool(const std::string& key, bool val) {
    m_vars[key] = SaveVar::FromBool(val);
}

void SaveGameManager::setString(const std::string& key, const std::string& val) {
    m_vars[key] = SaveVar::FromString(val);
}

bool SaveGameManager::hasVar(const std::string& key) const noexcept {
    return m_vars.find(key) != m_vars.end();
}

const SaveVar* SaveGameManager::getVar(const std::string& key) const noexcept {
    auto it = m_vars.find(key);
    return (it != m_vars.end()) ? &it->second : nullptr;
}

double SaveGameManager::getNumber(const std::string& key, double fallback) const noexcept {
    auto it = m_vars.find(key);
    if (it == m_vars.end() || it->second.type != SaveVarType::Number) return fallback;
    return it->second.numVal;
}

bool SaveGameManager::getBool(const std::string& key, bool fallback) const noexcept {
    auto it = m_vars.find(key);
    if (it == m_vars.end() || it->second.type != SaveVarType::Bool) return fallback;
    return it->second.boolVal;
}

std::string SaveGameManager::getString(const std::string& key, const std::string& fallback) const {
    auto it = m_vars.find(key);
    if (it == m_vars.end() || it->second.type != SaveVarType::String) return fallback;
    return it->second.strVal;
}

void SaveGameManager::clearVars() {
    m_vars.clear();
}

bool SaveGameManager::tickAutoSave(float dt, bool isPlaying, const std::vector<GameObject>& actors, const std::string& mapName) {
    if (!isPlaying || dt <= 0.0f) return false;
    m_playtimeSeconds += static_cast<double>(dt);
    if (m_autoSaveIntervalSec <= 0.0f) return false;
    m_autoSaveAccumSec += dt;
    if (m_autoSaveAccumSec >= m_autoSaveIntervalSec) {
        m_autoSaveAccumSec = 0.0f;
        return writeSlot(AUTOSAVE_SLOT, actors, mapName);
    }
    return false;
}

bool SaveGameManager::writeSlot(int32_t slotId,
                                const std::vector<GameObject>& actors,
                                const std::string& mapName,
                                const std::string& rpgStateJson,
                                SaveSlotMetadata* outMeta) {
    m_lastError.clear();
    std::error_code ec;
    fs::create_directories(fs::path(m_saveDir), ec);

    const int64_t nowUnix = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    const std::string nowISO   = MakeTimestampISO(nowUnix);
    const std::string slotName = MakeDefaultSlotName(slotId);

    // 1. Serialize deterministic payload
    std::vector<uint8_t> payload;
    payload.reserve(256u + actors.size() * 192u + m_vars.size() * 48u + rpgStateJson.size());
    AppendString(payload, slotName);
    AppendString(payload, mapName);
    AppendI64(payload, nowUnix);
    AppendString(payload, nowISO);
    AppendF64(payload, m_playtimeSeconds);

    // Sort variable keys for deterministic binary output
    std::vector<std::string> sortedKeys;
    sortedKeys.reserve(m_vars.size());
    for (const auto& kv : m_vars) sortedKeys.push_back(kv.first);
    std::sort(sortedKeys.begin(), sortedKeys.end());

    AppendU32(payload, static_cast<uint32_t>(sortedKeys.size()));
    for (const auto& k : sortedKeys) {
        const auto& sv = m_vars.at(k);
        AppendString(payload, k);
        AppendU8(payload, static_cast<uint8_t>(sv.type));
        if (sv.type == SaveVarType::Number)      AppendF64(payload, sv.numVal);
        else if (sv.type == SaveVarType::Bool)   AppendU8(payload, sv.boolVal ? 1u : 0u);
        else                                     AppendString(payload, sv.strVal);
    }

    AppendString(payload, rpgStateJson);

    AppendU32(payload, static_cast<uint32_t>(actors.size()));
    for (const auto& obj : actors) {
        AppendU64(payload, obj.uuid);
        AppendString(payload, obj.name);
        AppendMat4(payload, obj.model);
        AppendMat4(payload, obj.localModel);
        AppendF32(payload, obj.color.x);
        AppendF32(payload, obj.color.y);
        AppendF32(payload, obj.color.z);
        AppendF32(payload, obj.color.w);
        AppendU8(payload, obj.visible ? 1u : 0u);
        AppendU8(payload, obj.gas.enabled ? 1u : 0u);
        if (obj.gas.enabled) {
            AppendF32(payload, obj.gas.hp);
            AppendF32(payload, obj.gas.maxHp);
            AppendF32(payload, obj.gas.mp);
            AppendF32(payload, obj.gas.maxMp);
            AppendF32(payload, obj.gas.stamina);
            AppendF32(payload, obj.gas.armor);
        }
    }

    // 2. Build 20-byte header + IEEE CRC32
    const uint32_t payloadCrc = Cogent::Tools::ComputeCRC32(payload.data(), payload.size());
    std::vector<uint8_t> fileBytes;
    fileBytes.reserve(20u + payload.size());
    AppendU32(fileBytes, CSAV_MAGIC);
    AppendU16(fileBytes, CSAV_VERSION);
    AppendU16(fileBytes, 0u);
    AppendU32(fileBytes, static_cast<uint32_t>(payload.size()));
    AppendU32(fileBytes, payloadCrc);
    AppendI32(fileBytes, slotId);
    fileBytes.insert(fileBytes.end(), payload.begin(), payload.end());

    // 3. Atomic Write-Then-Rename: write to .csave.tmp -> flush -> verify exact size -> atomic rename!
    const fs::path finalPath(getSlotFilePath(slotId));
    const fs::path tmpPath = finalPath.string() + ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            m_lastError = "Cannot open temp save file: " + tmpPath.string();
            return false;
        }
        out.write(reinterpret_cast<const char*>(fileBytes.data()), static_cast<std::streamsize>(fileBytes.size()));
        out.flush();
        if (!out.good()) {
            m_lastError = "Write error on temp save file";
            return false;
        }
    }

    // Verify exact byte count written before atomic rename
    const uint64_t writtenSz = fs::file_size(tmpPath, ec);
    if (ec || writtenSz != static_cast<uint64_t>(fileBytes.size())) {
        fs::remove(tmpPath, ec);
        m_lastError = "Temp save file size verification failed";
        return false;
    }

    // Atomic replace (Windows MoveFileExW MOVEFILE_REPLACE_EXISTING / POSIX rename)
    fs::rename(tmpPath, finalPath, ec);
    if (ec) {
        // Fallback only if platform refused overwrite on rename
        std::error_code rmEc;
        fs::remove(finalPath, rmEc);
        ec.clear();
        fs::rename(tmpPath, finalPath, ec);
        if (ec) {
            fs::remove(tmpPath, rmEc);
            m_lastError = "Atomic rename failed: " + ec.message();
            return false;
        }
    }

    if (outMeta) {
        outMeta->slotId          = slotId;
        outMeta->slotName        = slotName;
        outMeta->mapName         = mapName;
        outMeta->timestampUnix   = nowUnix;
        outMeta->timestampISO    = nowISO;
        outMeta->playtimeSeconds = m_playtimeSeconds;
        outMeta->actorCount      = static_cast<uint32_t>(actors.size());
        outMeta->variableCount   = static_cast<uint32_t>(sortedKeys.size());
        outMeta->payloadCRC32    = payloadCrc;
        outMeta->fileBytes       = writtenSz;
    }
    return true;
}

bool SaveGameManager::loadSlot(int32_t slotId,
                               std::vector<GameObject>& actors,
                               SaveSlotMetadata* outMeta,
                               std::string* outRpgStateJson) {
    m_lastError.clear();
    SaveSlotMetadata meta{};
    std::unordered_map<std::string, SaveVar> parsedVars;
    std::string parsedRpgJson;
    std::vector<SavedActorSnapshot> parsedActors;

    if (!ParseVerifiedFile(getSlotFilePath(slotId), meta, &parsedVars, &parsedRpgJson, &parsedActors, m_lastError)) {
        return false;
    }

    // All integrity checks passed -> commit state transactionally!
    m_vars            = std::move(parsedVars);
    m_playtimeSeconds = meta.playtimeSeconds;

    // Restore live scene actors matched by persistent UUID (with fallback to exact name)
    std::unordered_map<uint64_t, size_t> uuidToIdx;
    std::unordered_map<std::string, size_t> nameToIdx;
    uuidToIdx.reserve(actors.size());
    nameToIdx.reserve(actors.size());
    for (size_t i = 0; i < actors.size(); ++i) {
        uuidToIdx[actors[i].uuid] = i;
        nameToIdx[actors[i].name] = i;
    }

    for (const auto& snap : parsedActors) {
        size_t idx = actors.size();
        auto uit = uuidToIdx.find(snap.uuid);
        if (uit != uuidToIdx.end()) {
            idx = uit->second;
        } else {
            auto nit = nameToIdx.find(snap.name);
            if (nit != nameToIdx.end()) idx = nit->second;
        }
        if (idx < actors.size()) {
            auto& obj      = actors[idx];
            obj.model      = snap.model;
            obj.localModel = snap.localModel;
            obj.prevModel  = snap.model;
            obj.color      = snap.color;
            obj.visible    = snap.visible;
            if (snap.hasGAS && obj.gas.enabled) {
                obj.gas.hp      = snap.hp;
                obj.gas.maxHp   = snap.maxHp;
                obj.gas.mp      = snap.mp;
                obj.gas.maxMp   = snap.maxMp;
                obj.gas.stamina = snap.stamina;
                obj.gas.armor   = snap.armor;
            }
        }
    }

    if (outMeta)         *outMeta         = std::move(meta);
    if (outRpgStateJson) *outRpgStateJson = std::move(parsedRpgJson);
    return true;
}

bool SaveGameManager::quickSave(const std::vector<GameObject>& actors, const std::string& mapName, SaveSlotMetadata* outMeta) {
    return writeSlot(QUICKSAVE_SLOT, actors, mapName, "", outMeta);
}

bool SaveGameManager::quickLoad(std::vector<GameObject>& actors, SaveSlotMetadata* outMeta) {
    return loadSlot(QUICKSAVE_SLOT, actors, outMeta, nullptr);
}

bool SaveGameManager::hasSlot(int32_t slotId) const {
    std::error_code ec;
    return fs::exists(fs::path(getSlotFilePath(slotId)), ec);
}

bool SaveGameManager::deleteSlot(int32_t slotId) const {
    std::error_code ec;
    return fs::remove(fs::path(getSlotFilePath(slotId)), ec);
}

bool SaveGameManager::readSlotMetadata(int32_t slotId, SaveSlotMetadata& outMeta) const {
    std::string err;
    return ParseVerifiedFile(getSlotFilePath(slotId), outMeta, nullptr, nullptr, nullptr, err);
}

std::vector<SaveSlotMetadata> SaveGameManager::listSlots() const {
    std::vector<SaveSlotMetadata> out;
    std::error_code ec;
    const fs::path dir(m_saveDir);
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return out;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() != ".csave") continue;
        SaveSlotMetadata meta{};
        std::string err;
        if (ParseVerifiedFile(entry.path().string(), meta, nullptr, nullptr, nullptr, err)) {
            out.push_back(std::move(meta));
        }
    }
    std::sort(out.begin(), out.end(), [](const SaveSlotMetadata& a, const SaveSlotMetadata& b) {
        return a.slotId < b.slotId;
    });
    return out;
}

} // namespace Cogent::Scene
