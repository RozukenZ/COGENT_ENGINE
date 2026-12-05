#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <glm/glm.hpp>

namespace Cogent::Network {

static constexpr uint32_t COLLAB_MAGIC          = 0x544E4743u; // "CGNT"
static constexpr uint16_t COLLAB_PROTOCOL_VER   = 1;
static constexpr uint32_t COLLAB_MAX_PACKET_LEN = 4 * 1024 * 1024; // 4 MB safety cap
static constexpr uint16_t COLLAB_DEFAULT_PORT   = 7777;
static constexpr uint16_t COLLAB_RELAY_PORT     = 7799;

enum class CollabMode : int {
    Offline     = 0,
    LAN_Host    = 1,
    LAN_Client  = 2,
    Relay_Host  = 3,
    Relay_Client = 4
};

enum class CollabOpType : uint16_t {
    OP_HELLO            = 1,
    OP_WELCOME          = 2,
    OP_PEER_JOINED      = 3,
    OP_PEER_LEFT        = 4,
    OP_PING             = 5,
    OP_PONG             = 6,

    // Relay Room Control (Mode 2: Internet Relay Server)
    OP_RELAY_CREATE_ROOM = 10,
    OP_RELAY_JOIN_ROOM   = 11,
    OP_RELAY_ROOM_OK     = 12,
    OP_RELAY_ERROR       = 13,

    // Live Presence & Soft-Locking
    OP_PRESENCE         = 20,
    OP_LOCK_ACTOR       = 21,
    OP_UNLOCK_ACTOR     = 22,

    // Scene Delta Operations (Lamport Clock + LWW CRDT)
    OP_TRANSFORM        = 30,
    OP_MATERIAL         = 31,
    OP_SPAWN            = 32,
    OP_DELETE           = 33,
    OP_SCENE_SNAPSHOT   = 34,

    // Blueprint, Script & Team Chat
    OP_BP_SYNC          = 40,
    OP_SCRIPT_PATCH     = 41,
    OP_CHAT             = 42
};

#pragma pack(push, 1)
struct CollabPacketHeader {
    uint32_t magic        = COLLAB_MAGIC;
    uint32_t payloadSize  = 0;
    uint16_t opType       = 0;
    uint16_t flags        = 0;
    uint32_t senderPeerId = 0;
    uint64_t lamportClock = 0;
};
#pragma pack(pop)
static_assert(sizeof(CollabPacketHeader) == 24, "CollabPacketHeader must stay 24 bytes");

struct PeerPresence {
    uint32_t    peerId            = 0;
    std::string userName          = "User";
    glm::vec3   badgeColor        = { 0.90f, 0.72f, 0.28f };
    glm::vec3   cameraPos         = { 0.0f, -4.0f, 2.5f };
    glm::vec3   cameraForward     = { 0.0f, 1.0f, -0.25f };
    glm::vec3   cameraUp          = { 0.0f, 0.0f, 1.0f };
    uint64_t    selectedActorUuid = 0;
    int32_t     activeTab         = 0; // 0=Viewport, 1=Blueprint, 2=Script, 3=Anim, 4=Audio, 5=VFX
    bool        isHost            = false;
    float       pingMs            = 0.0f;
    double      lastSeenSec       = 0.0;
};

struct ActorLockInfo {
    uint64_t    actorUuid   = 0;
    uint32_t    ownerPeerId = 0;
    std::string ownerName;
    glm::vec3   ownerColor  = { 0.90f, 0.72f, 0.28f };
    double      acquiredSec = 0.0;
};

struct ChatMessage {
    uint32_t    senderPeerId = 0;
    std::string senderName;
    glm::vec3   senderColor  = { 0.90f, 0.72f, 0.28f };
    std::string text;
    std::string timestamp;
    bool        isSystem     = false;
};

struct LanDiscoveredSession {
    std::string hostIp;
    uint16_t    port        = COLLAB_DEFAULT_PORT;
    std::string hostName;
    std::string sceneName;
    int         peerCount   = 1;
    double      lastSeenSec = 0.0;
};

struct CollabStats {
    uint64_t lamportClock   = 0;
    uint64_t opsSent        = 0;
    uint64_t opsReceived    = 0;
    uint64_t bytesSent      = 0;
    uint64_t bytesReceived  = 0;
    uint64_t conflictsWon   = 0;
    uint64_t conflictsLost  = 0;
    float    rttMs          = 0.0f;
};

// Lightweight bounds-checked binary serializer for Collab payloads
class ByteWriter {
public:
    std::vector<uint8_t> buf;

    template <typename T>
    void WritePOD(const T& val) {
        const auto* p = reinterpret_cast<const uint8_t*>(&val);
        buf.insert(buf.end(), p, p + sizeof(T));
    }

    void WriteString(const std::string& s) {
        uint32_t len = static_cast<uint32_t>(s.size());
        WritePOD(len);
        if (len > 0) {
            const auto* p = reinterpret_cast<const uint8_t*>(s.data());
            buf.insert(buf.end(), p, p + len);
        }
    }

    void WriteVec3(const glm::vec3& v) {
        WritePOD(v.x); WritePOD(v.y); WritePOD(v.z);
    }

    void WriteVec4(const glm::vec4& v) {
        WritePOD(v.x); WritePOD(v.y); WritePOD(v.z); WritePOD(v.w);
    }

    void WriteMat4(const glm::mat4& m) {
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                WritePOD(m[c][r]);
            }
        }
    }
};

class ByteReader {
public:
    ByteReader(const uint8_t* data, size_t size) : m_data(data), m_size(size) {}

    template <typename T>
    bool ReadPOD(T& out) {
        if (m_offset + sizeof(T) > m_size) return false;
        std::memcpy(&out, m_data + m_offset, sizeof(T));
        m_offset += sizeof(T);
        return true;
    }

    bool ReadString(std::string& out) {
        uint32_t len = 0;
        if (!ReadPOD(len)) return false;
        if (len > m_size - m_offset) return false;
        out.assign(reinterpret_cast<const char*>(m_data + m_offset), len);
        m_offset += len;
        return true;
    }

    bool ReadVec3(glm::vec3& v) {
        return ReadPOD(v.x) && ReadPOD(v.y) && ReadPOD(v.z);
    }

    bool ReadVec4(glm::vec4& v) {
        return ReadPOD(v.x) && ReadPOD(v.y) && ReadPOD(v.z) && ReadPOD(v.w);
    }

    bool ReadMat4(glm::mat4& m) {
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                if (!ReadPOD(m[c][r])) return false;
            }
        }
        return true;
    }

    size_t Remaining() const { return (m_offset <= m_size) ? (m_size - m_offset) : 0; }

private:
    const uint8_t* m_data   = nullptr;
    size_t         m_size   = 0;
    size_t         m_offset = 0;
};

// Deterministic palette of distinct high-contrast Obsidian/Gold collaborator colors
inline glm::vec3 PickCollaboratorColor(uint32_t peerId) {
    static const glm::vec3 kPalette[8] = {
        { 0.95f, 0.76f, 0.25f }, // Cogent Gold
        { 0.28f, 0.85f, 0.95f }, // Electric Cyan
        { 0.96f, 0.42f, 0.56f }, // Coral Rose
        { 0.44f, 0.90f, 0.54f }, // Emerald Mint
        { 0.72f, 0.54f, 0.98f }, // Arcane Violet
        { 0.98f, 0.58f, 0.24f }, // Solar Amber
        { 0.36f, 0.68f, 0.98f }, // Sky Cobalt
        { 0.92f, 0.88f, 0.38f }  // Warm Lemon
    };
    return kPalette[peerId % 8];
}

// Lamport + PeerID Last-Write-Wins (LWW) CRDT ordering helper
inline bool IsRemoteOpNewer(uint64_t remoteLamport, uint32_t remotePeerId,
                            uint64_t localLamport,  uint32_t localPeerId) {
    if (remoteLamport != localLamport) return remoteLamport > localLamport;
    return remotePeerId > localPeerId;
}

} // namespace Cogent::Network
