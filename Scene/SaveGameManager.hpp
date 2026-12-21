#pragma once

#include "../Core/Types.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Cogent::Scene {

// ============================================================================
// [FIX-97] Local Save-Slot & Autosave Serialization Manager
//   - Slots: QuickSave (0), AutoSave (-1), Manual Slots (1..N)
//   - Metadata: mapName, timestamp (Unix + ISO-8601), playtimeSeconds, CRC32
//   - Atomic Write-Then-Rename (.csave.tmp -> verify size/CRC32 -> rename)
//   - Strict IEEE CRC32 + bounds validation (1-byte corruption rejected cleanly)
//   - Full actor transforms/visibility/GAS vitals + typed gameplay variables
// ============================================================================

static constexpr uint32_t CSAV_MAGIC       = 0x56415343u; // "CSAV"
static constexpr uint16_t CSAV_VERSION     = 1u;
static constexpr int32_t  QUICKSAVE_SLOT   = 0;
static constexpr int32_t  AUTOSAVE_SLOT    = -1;

enum class SaveVarType : uint8_t {
    Number = 0,
    Bool   = 1,
    String = 2
};

struct SaveVar {
    SaveVarType type    = SaveVarType::Number;
    double      numVal  = 0.0;
    bool        boolVal = false;
    std::string strVal;

    static SaveVar FromNumber(double v) noexcept {
        SaveVar sv; sv.type = SaveVarType::Number; sv.numVal = v; return sv;
    }
    static SaveVar FromBool(bool v) noexcept {
        SaveVar sv; sv.type = SaveVarType::Bool; sv.boolVal = v; return sv;
    }
    static SaveVar FromString(std::string v) {
        SaveVar sv; sv.type = SaveVarType::String; sv.strVal = std::move(v); return sv;
    }
};

struct SaveSlotMetadata {
    int32_t     slotId          = 1;
    std::string slotName;
    std::string mapName;
    int64_t     timestampUnix   = 0;
    std::string timestampISO;
    double      playtimeSeconds = 0.0;
    uint32_t    actorCount      = 0;
    uint32_t    variableCount   = 0;
    uint32_t    payloadCRC32    = 0;
    uint64_t    fileBytes       = 0;
};

struct SavedActorSnapshot {
    uint64_t    uuid       = 0;
    std::string name;
    glm::mat4   model      = glm::mat4(1.0f);
    glm::mat4   localModel = glm::mat4(1.0f);
    glm::vec4   color      = glm::vec4(1.0f);
    bool        visible    = true;
    bool        hasGAS     = false;
    float       hp         = 100.0f;
    float       maxHp      = 100.0f;
    float       mp         = 100.0f;
    float       maxMp      = 100.0f;
    float       stamina    = 100.0f;
    float       armor      = 0.0f;
};

class SaveGameManager {
public:
    SaveGameManager() = default;

    void setSaveDirectory(const std::string& dirPath);
    const std::string& getSaveDirectory() const noexcept { return m_saveDir; }
    std::string getSlotFilePath(int32_t slotId) const;

    // Gameplay variable store (persisted inside every save slot & exposed to Luau Save.*)
    void setNumber(const std::string& key, double val);
    void setBool(const std::string& key, bool val);
    void setString(const std::string& key, const std::string& val);
    bool hasVar(const std::string& key) const noexcept;
    const SaveVar* getVar(const std::string& key) const noexcept;
    double getNumber(const std::string& key, double fallback = 0.0) const noexcept;
    bool   getBool(const std::string& key, bool fallback = false) const noexcept;
    std::string getString(const std::string& key, const std::string& fallback = "") const;
    void clearVars();
    const std::unordered_map<std::string, SaveVar>& vars() const noexcept { return m_vars; }

    // Playtime & periodic AutoSave scheduler
    void   setPlaytimeSeconds(double s) noexcept { m_playtimeSeconds = s; }
    double getPlaytimeSeconds() const noexcept { return m_playtimeSeconds; }
    void   setAutoSaveInterval(float seconds) noexcept { m_autoSaveIntervalSec = seconds; }
    float  getAutoSaveInterval() const noexcept { return m_autoSaveIntervalSec; }
    bool   tickAutoSave(float dt, bool isPlaying, const std::vector<GameObject>& actors, const std::string& mapName);

    // Core Atomic Save / Verified Load
    bool writeSlot(int32_t slotId,
                   const std::vector<GameObject>& actors,
                   const std::string& mapName = "DefaultScene",
                   const std::string& rpgStateJson = "",
                   SaveSlotMetadata* outMeta = nullptr);

    bool loadSlot(int32_t slotId,
                  std::vector<GameObject>& actors,
                  SaveSlotMetadata* outMeta = nullptr,
                  std::string* outRpgStateJson = nullptr);

    bool quickSave(const std::vector<GameObject>& actors, const std::string& mapName = "DefaultScene", SaveSlotMetadata* outMeta = nullptr);
    bool quickLoad(std::vector<GameObject>& actors, SaveSlotMetadata* outMeta = nullptr);

    // Slot inspection & management
    bool hasSlot(int32_t slotId) const;
    bool deleteSlot(int32_t slotId) const;
    bool readSlotMetadata(int32_t slotId, SaveSlotMetadata& outMeta) const;
    std::vector<SaveSlotMetadata> listSlots() const;

    const std::string& lastError() const noexcept { return m_lastError; }

private:
    std::string m_saveDir             = "./saves";
    double      m_playtimeSeconds     = 0.0;
    float       m_autoSaveIntervalSec = 300.0f; // 0 = disabled
    float       m_autoSaveAccumSec    = 0.0f;
    std::unordered_map<std::string, SaveVar> m_vars;
    mutable std::string m_lastError;
};

} // namespace Cogent::Scene
