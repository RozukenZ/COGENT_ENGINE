#pragma once

#include "CollabProtocol.hpp"
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "../Tools/CogentRelayServer/RelayServer.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Cogent::Network {

class CollabSession {
public:
    CollabSession();
    ~CollabSession();

    // --- Mode 1: Direct LAN P2P ---
    bool HostLAN(uint16_t port, const std::string& userName, const std::string& sceneName = "scene.cogent");
    bool JoinLAN(const std::string& hostIp, uint16_t port, const std::string& userName);

    // UDP Auto-Discovery for LAN Sessions (port + 1)
    void StartLanDiscovery(uint16_t basePort = COLLAB_DEFAULT_PORT);
    void StopLanDiscovery();
    std::vector<LanDiscoveredSession> GetDiscoveredLanSessions() const;

    // --- Mode 2: Internet Relay Server ---
    bool HostRelay(const std::string& relayHost, uint16_t relayPort,
                   const std::string& roomCode, const std::string& password,
                   const std::string& userName);
    bool JoinRelay(const std::string& relayHost, uint16_t relayPort,
                   const std::string& roomCode, const std::string& password,
                   const std::string& userName);

    // Embedded local Relay Server helper (1-click local / ngrok / Cloudflare tunnel)
    bool StartEmbeddedRelay(uint16_t port = COLLAB_RELAY_PORT);
    void StopEmbeddedRelay();
    bool IsEmbeddedRelayRunning() const { return m_embeddedRelay && m_embeddedRelay->IsRunning(); }
    uint16_t GetEmbeddedRelayPort() const { return m_embeddedRelay ? m_embeddedRelay->GetPort() : COLLAB_RELAY_PORT; }
    std::vector<RelayRoomSummary> GetEmbeddedRelayRooms() const;

    // Disconnect cleanly from LAN or Relay
    void Disconnect();

    // --- Per-Frame Engine Sync (Main Thread, Zero Blocking) ---
    // Processes incoming deltas, resolves CRDT LWW conflicts, diffs local GameObjects,
    // emits Presence/Ping/Lock/Transform/Material/Spawn/Delete packets.
    void SyncLocalScene(std::vector<GameObject>& objects,
                        const Camera& camera,
                        int selectedIndex,
                        bool isDraggingGizmo,
                        int activeTab,
                        float deltaTime);

    // Explicit Broadcast Helpers
    void BroadcastBlueprintSync(const std::string& blueprintJson);
    void BroadcastScriptPatch(const std::string& scriptPath, const std::string& sourceCode);
    void SendChatMessage(const std::string& text);
    void BroadcastSceneSnapshotNow(const std::vector<GameObject>& objects);
    void RequestSoftLock(uint64_t actorUuid);
    void ReleaseSoftLock(uint64_t actorUuid);

    // Camera Teleport to Teammate's 3D View
    bool TeleportCameraToPeer(uint32_t peerId, Camera& outCamera) const;

    // Queries for UI & Viewport Presence
    bool        IsConnected() const { return m_mode.load() != CollabMode::Offline && m_connected.load(); }
    bool        IsHost() const;
    CollabMode  GetMode() const { return m_mode.load(); }
    std::string GetModeLabel() const;
    uint32_t    GetLocalPeerId() const { return m_localPeerId.load(); }
    std::string GetLocalUserName() const;
    glm::vec3   GetLocalBadgeColor() const;
    std::string GetLocalLanIP() const { return m_localLanIp; }
    uint16_t    GetActivePort() const { return m_activePort; }
    std::string GetActiveRoomCode() const;
    std::string GetStatusText() const;
    std::string GetLastError() const;

    std::vector<PeerPresence>  GetPeers() const;
    std::vector<ActorLockInfo> GetActiveLocks() const;
    std::vector<ChatMessage>   GetChatHistory() const;
    CollabStats                GetStats() const;

    bool IsActorLockedByRemote(uint64_t actorUuid, ActorLockInfo* outInfo = nullptr) const;
    int  GetOnlinePeerCount() const;

    // Utility: generate readable room code like "COG-4821"
    static std::string GenerateRoomCode();
    static std::string DetectLocalIPv4();

    // Optional live sync callbacks for Blueprint & Luau editors
    std::function<void(const std::string& bpJson, const std::string& senderName)> onRemoteBlueprintSync;
    std::function<void(const std::string& scriptPath, const std::string& code, const std::string& senderName)> onRemoteScriptPatch;

private:
    struct IncomingPacket {
        CollabPacketHeader   hdr;
        std::vector<uint8_t> payload;
    };

    struct HostClient {
        uintptr_t            sock = ~static_cast<uintptr_t>(0);
        uint32_t             peerId = 0;
        std::string          userName;
        glm::vec3            badgeColor = { 0.95f, 0.76f, 0.25f };
        std::vector<uint8_t> recvBuf;
    };

    struct SyncedActorState {
        glm::mat4   model      = glm::mat4(1.0f);
        glm::vec4   color      = glm::vec4(1.0f);
        float       metallic   = 0.0f;
        float       roughness  = 0.5f;
        float       emissive   = 0.0f;
        int         meshID     = MESH_CUBE;
        std::string name;
        uint64_t    lastLamport = 0;
        uint32_t    lastPeerId  = 0;
    };

    void LanHostThreadMain();
    void ClientThreadMain();
    void LanDiscoveryThreadMain();

    uint64_t NextLamport();
    void     ObserveLamport(uint64_t remoteClock);

    void SendToNetwork(CollabOpType op, const std::vector<uint8_t>& payload, uint64_t explicitLamport = 0);
    bool SendFrameSocket(uintptr_t sock, CollabOpType op, uint32_t senderPeerId, uint64_t lamport, const std::vector<uint8_t>& payload);
    void BroadcastHostClientsLocked(uint32_t excludePeerId, CollabOpType op, uint32_t senderPeerId, uint64_t lamport, const std::vector<uint8_t>& payload);

    void ProcessIncomingPacket(const IncomingPacket& pkt, std::vector<GameObject>& objects);
    void PushSystemChat(const std::string& text);
    void RebuildSnapshotCache(const std::vector<GameObject>& objects);
    static std::string CurrentTimeHM();
    static bool Mat4ApproxEqual(const glm::mat4& a, const glm::mat4& b, float eps = 1e-4f);

    std::atomic<CollabMode> m_mode{CollabMode::Offline};
    std::atomic<bool>       m_running{false};
    std::atomic<bool>       m_connected{false};
    std::atomic<uint32_t>   m_localPeerId{0};
    std::atomic<uint64_t>   m_lamport{0};

    std::string m_localUserName = "Architect";
    glm::vec3   m_localColor    = { 0.95f, 0.76f, 0.25f };
    std::string m_localLanIp    = "127.0.0.1";
    std::string m_sceneName     = "scene.cogent";
    std::string m_remoteHost    = "127.0.0.1";
    uint16_t    m_activePort    = COLLAB_DEFAULT_PORT;
    std::string m_roomCode;
    std::string m_roomPassword;
    bool        m_relayCreateRoom = false;

    uintptr_t   m_mainSocket    = ~static_cast<uintptr_t>(0);
    std::thread m_netThread;

    // LAN Discovery UDP thread
    std::atomic<bool> m_discoveryRunning{false};
    uint16_t          m_discoveryPort = COLLAB_DEFAULT_PORT + 1;
    std::thread       m_discoveryThread;
    mutable std::mutex m_discoveryMutex;
    std::vector<LanDiscoveredSession> m_discoveredSessions;

    // Embedded Relay Server (optional)
    std::unique_ptr<RelayServer> m_embeddedRelay;

    // Host client table (only used in LAN_Host mode)
    mutable std::mutex                       m_netMutex;
    uint32_t                                 m_nextHostPeerId = 2;
    std::unordered_map<uint32_t, HostClient> m_hostClients;

    // Incoming packet queue (Network Thread -> Main Thread)
    mutable std::mutex          m_inboxMutex;
    std::vector<IncomingPacket> m_inbox;

    // Thread-safe shared state (read by UI & main thread)
    mutable std::mutex                               m_stateMutex;
    std::string                                      m_statusText = "Offline";
    std::string                                      m_lastError;
    std::unordered_map<uint32_t, PeerPresence>       m_peers;
    std::unordered_map<uint64_t, ActorLockInfo>      m_actorLocks;
    std::vector<ChatMessage>                         m_chatHistory;
    CollabStats                                      m_stats;

    // Main-thread scene delta tracking
    std::unordered_map<uint64_t, SyncedActorState> m_syncedActors;
    bool     m_snapshotInitialized  = false;
    bool     m_pendingSnapshotSend  = false;
    uint64_t m_localLockedActorUuid = 0;
    float    m_presenceTimer        = 0.0f;
    float    m_pingTimer            = 0.0f;
    float    m_syncTimer            = 0.0f;
};

} // namespace Cogent::Network
