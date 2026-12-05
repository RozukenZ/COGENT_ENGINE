#pragma once

#include "../../Network/CollabProtocol.hpp"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Cogent::Network {

struct RelayRoomSummary {
    std::string roomCode;
    bool        hasPassword = false;
    int         peerCount   = 0;
    uint32_t    hostPeerId  = 0;
};

// Lightweight multi-room TCP Internet Relay Server for COGENT Engine Collaboration.
// Can run embedded inside COGENT_Engine.exe (1-click local/ngrok host) OR standalone
// via CogentRelayServer.exe on any VPS/Cloud machine!
class RelayServer {
public:
    RelayServer();
    ~RelayServer();

    bool Start(uint16_t port = COLLAB_RELAY_PORT);
    void Stop();

    bool     IsRunning() const { return m_running.load(); }
    uint16_t GetPort() const { return m_port; }
    uint64_t GetTotalRelayedPackets() const { return m_relayedPackets.load(); }
    uint64_t GetTotalRelayedBytes() const { return m_relayedBytes.load(); }
    std::vector<RelayRoomSummary> GetRoomSummaries() const;
    std::string GetLastError() const;

private:
    struct ClientConn {
        uintptr_t            socketHandle = ~static_cast<uintptr_t>(0);
        uint32_t             peerId       = 0;
        std::string          userName;
        glm::vec3            badgeColor   = { 0.95f, 0.76f, 0.25f };
        std::string          roomCode;
        bool                 isHost       = false;
        std::vector<uint8_t> recvBuf;
    };

    struct RoomState {
        std::string           code;
        std::string           password;
        uint32_t              hostPeerId = 0;
        std::vector<uint32_t> memberPeerIds;
    };

    void ServerThreadMain();
    void HandlePacket(ClientConn& client, const CollabPacketHeader& hdr, const std::vector<uint8_t>& payload);
    void RemoveClientLocked(uint32_t peerId);
    bool SendPacketRaw(uintptr_t sock, CollabOpType op, uint32_t senderPeerId, uint64_t lamport, const std::vector<uint8_t>& payload);
    void BroadcastToRoomLocked(const std::string& roomCode, uint32_t excludePeerId, CollabOpType op,
                               uint32_t senderPeerId, uint64_t lamport, const std::vector<uint8_t>& payload);

    std::atomic<bool>     m_running{false};
    uint16_t              m_port = COLLAB_RELAY_PORT;
    uintptr_t             m_listenSocket = ~static_cast<uintptr_t>(0);
    std::thread           m_thread;

    mutable std::mutex                             m_mutex;
    uint32_t                                       m_nextPeerId = 1;
    std::unordered_map<uint32_t, ClientConn>       m_clients;
    std::unordered_map<std::string, RoomState>     m_rooms;
    std::string                                    m_lastError;

    std::atomic<uint64_t> m_relayedPackets{0};
    std::atomic<uint64_t> m_relayedBytes{0};
};

} // namespace Cogent::Network
