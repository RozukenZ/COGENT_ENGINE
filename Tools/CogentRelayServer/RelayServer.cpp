#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "RelayServer.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using NativeSock = SOCKET;
static constexpr NativeSock kInvalidSock = INVALID_SOCKET;
static void CloseNativeSock(NativeSock s) { if (s != INVALID_SOCKET) closesocket(s); }
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
using NativeSock = int;
static constexpr NativeSock kInvalidSock = -1;
static void CloseNativeSock(NativeSock s) { if (s >= 0) close(s); }
#endif

#include <algorithm>
#include <chrono>
#include <cstring>

namespace Cogent::Network {

namespace {
struct WsaGuard {
    WsaGuard() {
#ifdef _WIN32
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    }
    ~WsaGuard() {
#ifdef _WIN32
        WSACleanup();
#endif
    }
};

void EnsureSocketSubsystem() {
    static WsaGuard s_guard;
}

void SetSocketNoDelayAndNonBlock(NativeSock s) {
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
#else
    int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif
}

bool SendAllRaw(NativeSock s, const uint8_t* data, size_t len) {
    size_t sent = 0;
    int retries = 0;
    while (sent < len) {
        int n = send(s, reinterpret_cast<const char*>(data + sent), static_cast<int>(len - sent), 0);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            retries = 0;
        } else {
#ifdef _WIN32
            int err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK && retries < 40) {
                ++retries;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
#endif
            return false;
        }
    }
    return true;
}
} // namespace

RelayServer::RelayServer() {
    EnsureSocketSubsystem();
}

RelayServer::~RelayServer() {
    Stop();
}

bool RelayServer::Start(uint16_t port) {
    Stop();
    EnsureSocketSubsystem();

    NativeSock listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == kInvalidSock) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lastError = "Failed to create TCP relay listen socket.";
        return false;
    }

    int reuse = 1;
    setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        CloseNativeSock(listenSock);
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lastError = "Failed to bind Relay Server on port " + std::to_string(port) + " (already in use?).";
        return false;
    }

    if (listen(listenSock, 32) != 0) {
        CloseNativeSock(listenSock);
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lastError = "Failed to listen on Relay Server port " + std::to_string(port) + ".";
        return false;
    }

    SetSocketNoDelayAndNonBlock(listenSock);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_listenSocket = static_cast<uintptr_t>(listenSock);
        m_port = port;
        m_lastError.clear();
        m_clients.clear();
        m_rooms.clear();
        m_nextPeerId = 1;
    }

    m_relayedPackets.store(0);
    m_relayedBytes.store(0);
    m_running.store(true);
    m_thread = std::thread(&RelayServer::ServerThreadMain, this);
    return true;
}

void RelayServer::Stop() {
    m_running.store(false);
    if (m_thread.joinable()) {
        m_thread.join();
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& [pid, c] : m_clients) {
        CloseNativeSock(static_cast<NativeSock>(c.socketHandle));
    }
    m_clients.clear();
    m_rooms.clear();
    if (m_listenSocket != ~static_cast<uintptr_t>(0)) {
        CloseNativeSock(static_cast<NativeSock>(m_listenSocket));
        m_listenSocket = ~static_cast<uintptr_t>(0);
    }
}

std::vector<RelayRoomSummary> RelayServer::GetRoomSummaries() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<RelayRoomSummary> out;
    out.reserve(m_rooms.size());
    for (const auto& [code, r] : m_rooms) {
        RelayRoomSummary s;
        s.roomCode = r.code;
        s.hasPassword = !r.password.empty();
        s.peerCount = static_cast<int>(r.memberPeerIds.size());
        s.hostPeerId = r.hostPeerId;
        out.push_back(std::move(s));
    }
    return out;
}

std::string RelayServer::GetLastError() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastError;
}

bool RelayServer::SendPacketRaw(uintptr_t sock, CollabOpType op, uint32_t senderPeerId, uint64_t lamport, const std::vector<uint8_t>& payload) {
    CollabPacketHeader hdr{};
    hdr.magic = COLLAB_MAGIC;
    hdr.payloadSize = static_cast<uint32_t>(payload.size());
    hdr.opType = static_cast<uint16_t>(op);
    hdr.flags = 0;
    hdr.senderPeerId = senderPeerId;
    hdr.lamportClock = lamport;

    std::vector<uint8_t> frame(sizeof(hdr) + payload.size());
    std::memcpy(frame.data(), &hdr, sizeof(hdr));
    if (!payload.empty()) {
        std::memcpy(frame.data() + sizeof(hdr), payload.data(), payload.size());
    }
    bool ok = SendAllRaw(static_cast<NativeSock>(sock), frame.data(), frame.size());
    if (ok) {
        m_relayedPackets.fetch_add(1);
        m_relayedBytes.fetch_add(frame.size());
    }
    return ok;
}

void RelayServer::BroadcastToRoomLocked(const std::string& roomCode, uint32_t excludePeerId, CollabOpType op,
                                        uint32_t senderPeerId, uint64_t lamport, const std::vector<uint8_t>& payload) {
    auto it = m_rooms.find(roomCode);
    if (it == m_rooms.end()) return;
    for (uint32_t memberId : it->second.memberPeerIds) {
        if (memberId == excludePeerId) continue;
        auto cit = m_clients.find(memberId);
        if (cit != m_clients.end()) {
            SendPacketRaw(cit->second.socketHandle, op, senderPeerId, lamport, payload);
        }
    }
}

void RelayServer::RemoveClientLocked(uint32_t peerId) {
    auto cit = m_clients.find(peerId);
    if (cit == m_clients.end()) return;

    std::string roomCode = cit->second.roomCode;
    CloseNativeSock(static_cast<NativeSock>(cit->second.socketHandle));
    m_clients.erase(cit);

    if (!roomCode.empty()) {
        auto rit = m_rooms.find(roomCode);
        if (rit != m_rooms.end()) {
            auto& members = rit->second.memberPeerIds;
            members.erase(std::remove(members.begin(), members.end(), peerId), members.end());

            ByteWriter bw;
            bw.WritePOD(peerId);
            BroadcastToRoomLocked(roomCode, peerId, CollabOpType::OP_PEER_LEFT, peerId, 0, bw.buf);

            if (members.empty()) {
                m_rooms.erase(rit);
            } else if (rit->second.hostPeerId == peerId) {
                rit->second.hostPeerId = members.front();
                auto nextHost = m_clients.find(rit->second.hostPeerId);
                if (nextHost != m_clients.end()) nextHost->second.isHost = true;
            }
        }
    }
}

void RelayServer::HandlePacket(ClientConn& client, const CollabPacketHeader& hdr, const std::vector<uint8_t>& payload) {
    const auto op = static_cast<CollabOpType>(hdr.opType);

    if (op == CollabOpType::OP_PING) {
        SendPacketRaw(client.socketHandle, CollabOpType::OP_PONG, 0, hdr.lamportClock, payload);
        return;
    }

    if (op == CollabOpType::OP_RELAY_CREATE_ROOM) {
        ByteReader br(payload.data(), payload.size());
        std::string roomCode, password, userName;
        if (!br.ReadString(roomCode) || !br.ReadString(password) || !br.ReadString(userName)) {
            ByteWriter err; err.WriteString("Malformed create-room request.");
            SendPacketRaw(client.socketHandle, CollabOpType::OP_RELAY_ERROR, 0, 0, err.buf);
            return;
        }
        if (roomCode.empty()) roomCode = "COG-1000";
        if (m_rooms.count(roomCode) > 0) {
            ByteWriter err; err.WriteString("Room '" + roomCode + "' already exists.");
            SendPacketRaw(client.socketHandle, CollabOpType::OP_RELAY_ERROR, 0, 0, err.buf);
            return;
        }

        client.userName = userName.empty() ? ("Host_" + std::to_string(client.peerId)) : userName;
        client.roomCode = roomCode;
        client.isHost = true;
        client.badgeColor = PickCollaboratorColor(client.peerId);

        RoomState room;
        room.code = roomCode;
        room.password = password;
        room.hostPeerId = client.peerId;
        room.memberPeerIds.push_back(client.peerId);
        m_rooms[roomCode] = std::move(room);

        ByteWriter ok;
        ok.WritePOD(client.peerId);
        ok.WritePOD(static_cast<uint8_t>(1)); // isHost = true
        ok.WriteString(roomCode);
        ok.WriteVec3(client.badgeColor);
        SendPacketRaw(client.socketHandle, CollabOpType::OP_RELAY_ROOM_OK, 0, 0, ok.buf);
        return;
    }

    if (op == CollabOpType::OP_RELAY_JOIN_ROOM) {
        ByteReader br(payload.data(), payload.size());
        std::string roomCode, password, userName;
        if (!br.ReadString(roomCode) || !br.ReadString(password) || !br.ReadString(userName)) {
            ByteWriter err; err.WriteString("Malformed join-room request.");
            SendPacketRaw(client.socketHandle, CollabOpType::OP_RELAY_ERROR, 0, 0, err.buf);
            return;
        }
        auto rit = m_rooms.find(roomCode);
        if (rit == m_rooms.end()) {
            ByteWriter err; err.WriteString("Room '" + roomCode + "' not found.");
            SendPacketRaw(client.socketHandle, CollabOpType::OP_RELAY_ERROR, 0, 0, err.buf);
            return;
        }
        if (!rit->second.password.empty() && rit->second.password != password) {
            ByteWriter err; err.WriteString("Invalid password for room '" + roomCode + "'.");
            SendPacketRaw(client.socketHandle, CollabOpType::OP_RELAY_ERROR, 0, 0, err.buf);
            return;
        }

        client.userName = userName.empty() ? ("Peer_" + std::to_string(client.peerId)) : userName;
        client.roomCode = roomCode;
        client.isHost = false;
        client.badgeColor = PickCollaboratorColor(client.peerId);
        rit->second.memberPeerIds.push_back(client.peerId);

        // 1. Reply OK to newcomer
        ByteWriter ok;
        ok.WritePOD(client.peerId);
        ok.WritePOD(static_cast<uint8_t>(0)); // isHost = false
        ok.WriteString(roomCode);
        ok.WriteVec3(client.badgeColor);
        SendPacketRaw(client.socketHandle, CollabOpType::OP_RELAY_ROOM_OK, 0, 0, ok.buf);

        // 2. Tell newcomer about existing members
        for (uint32_t existingId : rit->second.memberPeerIds) {
            if (existingId == client.peerId) continue;
            auto eit = m_clients.find(existingId);
            if (eit != m_clients.end()) {
                ByteWriter existingInfo;
                existingInfo.WritePOD(eit->second.peerId);
                existingInfo.WriteString(eit->second.userName);
                existingInfo.WriteVec3(eit->second.badgeColor);
                existingInfo.WritePOD(static_cast<uint8_t>(eit->second.isHost ? 1 : 0));
                SendPacketRaw(client.socketHandle, CollabOpType::OP_PEER_JOINED, eit->second.peerId, 0, existingInfo.buf);
            }
        }

        // 3. Broadcast newcomer join to everyone else in the room (Host will respond with OP_SCENE_SNAPSHOT!)
        ByteWriter joinMsg;
        joinMsg.WritePOD(client.peerId);
        joinMsg.WriteString(client.userName);
        joinMsg.WriteVec3(client.badgeColor);
        joinMsg.WritePOD(static_cast<uint8_t>(0));
        BroadcastToRoomLocked(roomCode, client.peerId, CollabOpType::OP_PEER_JOINED, client.peerId, 0, joinMsg.buf);
        return;
    }

    // All other operations are relayed verbatim to every other peer in the room
    if (!client.roomCode.empty()) {
        BroadcastToRoomLocked(client.roomCode, client.peerId, op, client.peerId, hdr.lamportClock, payload);
    }
}

void RelayServer::ServerThreadMain() {
    uint8_t tempBuf[8192];

    while (m_running.load()) {
        fd_set readSet;
        FD_ZERO(&readSet);

        NativeSock listenSock = kInvalidSock;
        std::vector<uint32_t> peerIds;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            listenSock = static_cast<NativeSock>(m_listenSocket);
            if (listenSock != kInvalidSock) {
                FD_SET(listenSock, &readSet);
            }
            peerIds.reserve(m_clients.size());
            for (const auto& [pid, c] : m_clients) {
                FD_SET(static_cast<NativeSock>(c.socketHandle), &readSet);
                peerIds.push_back(pid);
            }
        }

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 10000; // 10 ms tick

        int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        std::lock_guard<std::mutex> lock(m_mutex);

        // Accept new connections
        if (listenSock != kInvalidSock && FD_ISSET(listenSock, &readSet)) {
            while (true) {
                sockaddr_in cliAddr{};
                int addrLen = sizeof(cliAddr);
                NativeSock cs = accept(listenSock, reinterpret_cast<sockaddr*>(&cliAddr), &addrLen);
                if (cs == kInvalidSock) break;
                SetSocketNoDelayAndNonBlock(cs);

                uint32_t pid = m_nextPeerId++;
                ClientConn cc;
                cc.socketHandle = static_cast<uintptr_t>(cs);
                cc.peerId = pid;
                cc.badgeColor = PickCollaboratorColor(pid);
                m_clients[pid] = std::move(cc);
            }
        }

        // Read from active clients
        std::vector<uint32_t> toRemove;
        for (uint32_t pid : peerIds) {
            auto cit = m_clients.find(pid);
            if (cit == m_clients.end()) continue;
            NativeSock cs = static_cast<NativeSock>(cit->second.socketHandle);
            if (!FD_ISSET(cs, &readSet)) continue;

            int n = recv(cs, reinterpret_cast<char*>(tempBuf), sizeof(tempBuf), 0);
            if (n <= 0) {
                toRemove.push_back(pid);
                continue;
            }
            auto& buf = cit->second.recvBuf;
            buf.insert(buf.end(), tempBuf, tempBuf + n);

            // Parse complete frames
            while (buf.size() >= sizeof(CollabPacketHeader)) {
                CollabPacketHeader hdr{};
                std::memcpy(&hdr, buf.data(), sizeof(hdr));
                if (hdr.magic != COLLAB_MAGIC || hdr.payloadSize > COLLAB_MAX_PACKET_LEN) {
                    toRemove.push_back(pid);
                    break;
                }
                const size_t totalLen = sizeof(hdr) + hdr.payloadSize;
                if (buf.size() < totalLen) break;

                std::vector<uint8_t> payload(buf.begin() + sizeof(hdr), buf.begin() + totalLen);
                buf.erase(buf.begin(), buf.begin() + totalLen);

                HandlePacket(cit->second, hdr, payload);
            }
        }

        for (uint32_t pid : toRemove) {
            RemoveClientLocked(pid);
        }
    }
}

} // namespace Cogent::Network
