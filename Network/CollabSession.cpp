#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "CollabSession.hpp"
#include "../Core/Logger.hpp"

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
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
using NativeSock = int;
static constexpr NativeSock kInvalidSock = -1;
static void CloseNativeSock(NativeSock s) { if (s >= 0) close(s); }
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <random>
#include <sstream>

namespace Cogent::Network {

namespace {
struct WsaSessionGuard {
    WsaSessionGuard() {
#ifdef _WIN32
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    }
    ~WsaSessionGuard() {
#ifdef _WIN32
        WSACleanup();
#endif
    }
};

void EnsureWsa() {
    static WsaSessionGuard s_guard;
}

double NowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

uint64_t NowMicros() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

void ConfigureTcpSocket(NativeSock s, bool nonBlocking) {
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
#ifdef _WIN32
    u_long nb = nonBlocking ? 1UL : 0UL;
    ioctlsocket(s, FIONBIO, &nb);
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (nonBlocking) fcntl(s, F_SETFL, flags | O_NONBLOCK);
    else fcntl(s, F_SETFL, flags & ~O_NONBLOCK);
#endif
}

bool SendAllBytes(NativeSock s, const uint8_t* data, size_t len) {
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
            if (err == WSAEWOULDBLOCK && retries < 60) {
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

NativeSock ConnectTcpWithTimeout(const std::string& host, uint16_t port, int timeoutMs, std::string& outErr) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* res = nullptr;
    std::string portStr = std::to_string(port);
    if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
        outErr = "Unable to resolve host '" + host + "'.";
        return kInvalidSock;
    }

    NativeSock s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == kInvalidSock) {
        freeaddrinfo(res);
        outErr = "Failed to create TCP client socket.";
        return kInvalidSock;
    }

    ConfigureTcpSocket(s, true);
    int rc = connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen));
    freeaddrinfo(res);

    if (rc != 0) {
#ifdef _WIN32
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
            CloseNativeSock(s);
            outErr = "TCP connect failed to " + host + ":" + portStr + " (WSA " + std::to_string(err) + ").";
            return kInvalidSock;
        }
#endif
        fd_set writeSet, errSet;
        FD_ZERO(&writeSet);
        FD_ZERO(&errSet);
        FD_SET(s, &writeSet);
        FD_SET(s, &errSet);
        timeval tv{};
        tv.tv_sec = timeoutMs / 1000;
        tv.tv_usec = (timeoutMs % 1000) * 1000;
        int sel = select(0, nullptr, &writeSet, &errSet, &tv);
        if (sel <= 0 || FD_ISSET(s, &errSet)) {
            CloseNativeSock(s);
            outErr = "Connection timed out or refused at " + host + ":" + portStr + ".";
            return kInvalidSock;
        }
        int soErr = 0;
        int soLen = sizeof(soErr);
        getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &soLen);
        if (soErr != 0) {
            CloseNativeSock(s);
            outErr = "Connection refused at " + host + ":" + portStr + ".";
            return kInvalidSock;
        }
    }

    return s;
}
} // namespace

CollabSession::CollabSession() {
    EnsureWsa();
    m_localLanIp = DetectLocalIPv4();
}

CollabSession::~CollabSession() {
    Disconnect();
    StopLanDiscovery();
    StopEmbeddedRelay();
}

std::string CollabSession::GenerateRoomCode() {
    static thread_local std::mt19937 rng(static_cast<uint32_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    std::uniform_int_distribution<int> dist(1000, 9999);
    return "COG-" + std::to_string(dist(rng));
}

std::string CollabSession::DetectLocalIPv4() {
    EnsureWsa();
    char hostName[256] = {};
    if (gethostname(hostName, sizeof(hostName)) != 0) return "127.0.0.1";

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(hostName, nullptr, &hints, &res) != 0 || !res) return "127.0.0.1";

    std::string best = "127.0.0.1";
    for (addrinfo* p = res; p != nullptr; p = p->ai_next) {
        auto* sin = reinterpret_cast<sockaddr_in*>(p->ai_addr);
        char ipBuf[INET_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf))) {
            std::string ip(ipBuf);
            if (ip.rfind("127.", 0) != 0 && ip.rfind("169.254.", 0) != 0) {
                best = ip;
                if (ip.rfind("192.168.", 0) == 0 || ip.rfind("10.", 0) == 0) break;
            }
        }
    }
    freeaddrinfo(res);
    return best;
}

std::string CollabSession::CurrentTimeHM() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    std::ostringstream oss;
    oss << std::setfill('0') << std::setw(2) << tmBuf.tm_hour << ":"
        << std::setfill('0') << std::setw(2) << tmBuf.tm_min << ":"
        << std::setfill('0') << std::setw(2) << tmBuf.tm_sec;
    return oss.str();
}

bool CollabSession::Mat4ApproxEqual(const glm::mat4& a, const glm::mat4& b, float eps) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (std::fabs(a[c][r] - b[c][r]) > eps) return false;
        }
    }
    return true;
}

uint64_t CollabSession::NextLamport() {
    uint64_t v = m_lamport.fetch_add(1) + 1;
    std::lock_guard<std::mutex> lk(m_stateMutex);
    m_stats.lamportClock = v;
    return v;
}

void CollabSession::ObserveLamport(uint64_t remoteClock) {
    uint64_t cur = m_lamport.load();
    while (true) {
        uint64_t next = (remoteClock > cur ? remoteClock : cur) + 1;
        if (m_lamport.compare_exchange_weak(cur, next)) {
            std::lock_guard<std::mutex> lk(m_stateMutex);
            m_stats.lamportClock = next;
            break;
        }
    }
}

void CollabSession::PushSystemChat(const std::string& text) {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    ChatMessage msg;
    msg.senderPeerId = 0;
    msg.senderName = "SYSTEM";
    msg.senderColor = { 0.90f, 0.72f, 0.28f };
    msg.text = text;
    msg.timestamp = CurrentTimeHM();
    msg.isSystem = true;
    m_chatHistory.push_back(std::move(msg));
    if (m_chatHistory.size() > 200) m_chatHistory.erase(m_chatHistory.begin());
}

// =========================================================================
// MODE 1: LAN P2P HOST & CLIENT + UDP AUTO-DISCOVERY
// =========================================================================
bool CollabSession::HostLAN(uint16_t port, const std::string& userName, const std::string& sceneName) {
    Disconnect();
    EnsureWsa();

    NativeSock listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == kInvalidSock) {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_lastError = "Failed to create LAN Host TCP socket.";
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
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_lastError = "Cannot bind LAN Host port " + std::to_string(port) + " (already in use).";
        return false;
    }
    if (listen(listenSock, 16) != 0) {
        CloseNativeSock(listenSock);
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_lastError = "Failed to listen on LAN Host port " + std::to_string(port) + ".";
        return false;
    }

    ConfigureTcpSocket(listenSock, true);

    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_localUserName = userName.empty() ? "Host" : userName;
        m_sceneName = sceneName;
        m_activePort = port;
        m_roomCode.clear();
        m_localPeerId.store(1);
        m_localColor = PickCollaboratorColor(1);
        m_peers.clear();
        m_actorLocks.clear();
        m_stats = CollabStats{};
        m_lastError.clear();
        m_localLanIp = DetectLocalIPv4();
        m_statusText = "LAN Host (" + m_localLanIp + ":" + std::to_string(port) + ")";
    }

    {
        std::lock_guard<std::mutex> lk(m_netMutex);
        m_mainSocket = static_cast<uintptr_t>(listenSock);
        m_hostClients.clear();
        m_nextHostPeerId = 2;
    }

    m_lamport.store(0);
    m_snapshotInitialized = false;
    m_mode.store(CollabMode::LAN_Host);
    m_connected.store(true);
    m_running.store(true);

    PushSystemChat("Hosting LAN P2P session at " + m_localLanIp + ":" + std::to_string(port));
    m_netThread = std::thread(&CollabSession::LanHostThreadMain, this);
    return true;
}

bool CollabSession::JoinLAN(const std::string& hostIp, uint16_t port, const std::string& userName) {
    Disconnect();
    EnsureWsa();

    std::string err;
    NativeSock s = ConnectTcpWithTimeout(hostIp.empty() ? "127.0.0.1" : hostIp, port, 2500, err);
    if (s == kInvalidSock) {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_lastError = err;
        m_statusText = "Connection Failed";
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_localUserName = userName.empty() ? "Teammate" : userName;
        m_remoteHost = hostIp.empty() ? "127.0.0.1" : hostIp;
        m_activePort = port;
        m_roomCode.clear();
        m_localPeerId.store(0);
        m_peers.clear();
        m_actorLocks.clear();
        m_stats = CollabStats{};
        m_lastError.clear();
        m_statusText = "Connecting to LAN " + m_remoteHost + ":" + std::to_string(port) + "...";
    }

    {
        std::lock_guard<std::mutex> lk(m_netMutex);
        m_mainSocket = static_cast<uintptr_t>(s);
    }

    m_lamport.store(0);
    m_snapshotInitialized = false;
    m_pingTimer = 0.95f;
    m_mode.store(CollabMode::LAN_Client);
    m_connected.store(true);
    m_running.store(true);

    // Send OP_HELLO immediately
    ByteWriter hello;
    hello.WritePOD(COLLAB_PROTOCOL_VER);
    hello.WriteString(m_localUserName);
    SendFrameSocket(static_cast<uintptr_t>(s), CollabOpType::OP_HELLO, 0, 0, hello.buf);

    PushSystemChat("Connected to LAN Host " + m_remoteHost + ":" + std::to_string(port));
    m_netThread = std::thread(&CollabSession::ClientThreadMain, this);
    return true;
}

// =========================================================================
// MODE 2: INTERNET RELAY SERVER HOST & CLIENT
// =========================================================================
bool CollabSession::HostRelay(const std::string& relayHost, uint16_t relayPort,
                              const std::string& roomCode, const std::string& password,
                              const std::string& userName) {
    Disconnect();
    EnsureWsa();

    std::string targetHost = relayHost.empty() ? "127.0.0.1" : relayHost;
    std::string code = roomCode.empty() ? GenerateRoomCode() : roomCode;

    std::string err;
    NativeSock s = ConnectTcpWithTimeout(targetHost, relayPort, 3000, err);
    if (s == kInvalidSock) {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_lastError = "Relay connect failed: " + err;
        m_statusText = "Relay Unreachable";
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_localUserName = userName.empty() ? "Host" : userName;
        m_remoteHost = targetHost;
        m_activePort = relayPort;
        m_roomCode = code;
        m_roomPassword = password;
        m_relayCreateRoom = true;
        m_localPeerId.store(0);
        m_peers.clear();
        m_actorLocks.clear();
        m_stats = CollabStats{};
        m_lastError.clear();
        m_statusText = "Creating Relay Room " + code + "...";
    }

    {
        std::lock_guard<std::mutex> lk(m_netMutex);
        m_mainSocket = static_cast<uintptr_t>(s);
    }

    m_lamport.store(0);
    m_snapshotInitialized = false;
    m_pingTimer = 0.95f;
    m_mode.store(CollabMode::Relay_Host);
    m_connected.store(true);
    m_running.store(true);

    ByteWriter req;
    req.WriteString(code);
    req.WriteString(password);
    req.WriteString(m_localUserName);
    SendFrameSocket(static_cast<uintptr_t>(s), CollabOpType::OP_RELAY_CREATE_ROOM, 0, 0, req.buf);

    m_netThread = std::thread(&CollabSession::ClientThreadMain, this);
    return true;
}

bool CollabSession::JoinRelay(const std::string& relayHost, uint16_t relayPort,
                              const std::string& roomCode, const std::string& password,
                              const std::string& userName) {
    Disconnect();
    EnsureWsa();

    std::string targetHost = relayHost.empty() ? "127.0.0.1" : relayHost;
    std::string err;
    NativeSock s = ConnectTcpWithTimeout(targetHost, relayPort, 3000, err);
    if (s == kInvalidSock) {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_lastError = "Relay connect failed: " + err;
        m_statusText = "Relay Unreachable";
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_localUserName = userName.empty() ? "Teammate" : userName;
        m_remoteHost = targetHost;
        m_activePort = relayPort;
        m_roomCode = roomCode;
        m_roomPassword = password;
        m_relayCreateRoom = false;
        m_localPeerId.store(0);
        m_peers.clear();
        m_actorLocks.clear();
        m_stats = CollabStats{};
        m_lastError.clear();
        m_statusText = "Joining Relay Room " + roomCode + "...";
    }

    {
        std::lock_guard<std::mutex> lk(m_netMutex);
        m_mainSocket = static_cast<uintptr_t>(s);
    }

    m_lamport.store(0);
    m_snapshotInitialized = false;
    m_pingTimer = 0.95f;
    m_mode.store(CollabMode::Relay_Client);
    m_connected.store(true);
    m_running.store(true);

    ByteWriter req;
    req.WriteString(roomCode);
    req.WriteString(password);
    req.WriteString(m_localUserName);
    SendFrameSocket(static_cast<uintptr_t>(s), CollabOpType::OP_RELAY_JOIN_ROOM, 0, 0, req.buf);

    m_netThread = std::thread(&CollabSession::ClientThreadMain, this);
    return true;
}

bool CollabSession::StartEmbeddedRelay(uint16_t port) {
    if (!m_embeddedRelay) {
        m_embeddedRelay = std::make_unique<RelayServer>();
    }
    bool ok = m_embeddedRelay->Start(port);
    if (!ok) {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_lastError = m_embeddedRelay->GetLastError();
    } else {
        PushSystemChat("Embedded Internet Relay Server started on TCP port " + std::to_string(port));
    }
    return ok;
}

void CollabSession::StopEmbeddedRelay() {
    if (m_embeddedRelay) {
        m_embeddedRelay->Stop();
    }
}

std::vector<RelayRoomSummary> CollabSession::GetEmbeddedRelayRooms() const {
    if (!m_embeddedRelay) return {};
    return m_embeddedRelay->GetRoomSummaries();
}

void CollabSession::Disconnect() {
    const bool wasActive = (m_mode.load() != CollabMode::Offline);
    m_running.store(false);
    m_connected.store(false);

    if (m_netThread.joinable()) {
        m_netThread.join();
    }

    {
        std::lock_guard<std::mutex> lk(m_netMutex);
        for (auto& [pid, hc] : m_hostClients) {
            CloseNativeSock(static_cast<NativeSock>(hc.sock));
        }
        m_hostClients.clear();
        if (m_mainSocket != ~static_cast<uintptr_t>(0)) {
            CloseNativeSock(static_cast<NativeSock>(m_mainSocket));
            m_mainSocket = ~static_cast<uintptr_t>(0);
        }
    }

    {
        std::lock_guard<std::mutex> lk(m_inboxMutex);
        m_inbox.clear();
    }

    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_peers.clear();
        m_actorLocks.clear();
        m_statusText = "Offline";
    }

    m_mode.store(CollabMode::Offline);
    m_localPeerId.store(0);
    m_localLockedActorUuid = 0;
    m_snapshotInitialized = false;
    m_syncedActors.clear();

    if (wasActive) {
        PushSystemChat("Disconnected from collaboration session.");
    }
}

// =========================================================================
// UDP LAN AUTO-DISCOVERY
// =========================================================================
void CollabSession::StartLanDiscovery(uint16_t basePort) {
    if (m_discoveryRunning.load()) return;
    EnsureWsa();
    m_discoveryPort = static_cast<uint16_t>(basePort + 1);
    m_discoveryRunning.store(true);
    m_discoveryThread = std::thread(&CollabSession::LanDiscoveryThreadMain, this);
}

void CollabSession::StopLanDiscovery() {
    m_discoveryRunning.store(false);
    if (m_discoveryThread.joinable()) {
        m_discoveryThread.join();
    }
}

std::vector<LanDiscoveredSession> CollabSession::GetDiscoveredLanSessions() const {
    std::lock_guard<std::mutex> lk(m_discoveryMutex);
    const double now = NowSec();
    std::vector<LanDiscoveredSession> active;
    for (const auto& s : m_discoveredSessions) {
        if (now - s.lastSeenSec <= 6.0) active.push_back(s);
    }
    return active;
}

void CollabSession::LanDiscoveryThreadMain() {
    NativeSock udpSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udpSock == kInvalidSock) {
        m_discoveryRunning.store(false);
        return;
    }

    int reuse = 1;
    setsockopt(udpSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
    int bcast = 1;
    setsockopt(udpSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));

#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(udpSock, FIONBIO, &nb);
#endif

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);
    bindAddr.sin_port = htons(m_discoveryPort);
    bind(udpSock, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr));

    double lastBeaconSec = 0.0;
    char recvBuf[512];

    while (m_discoveryRunning.load()) {
        const double now = NowSec();

        // If hosting LAN, broadcast UDP beacon every 1.5s
        if (m_mode.load() == CollabMode::LAN_Host && m_connected.load() && (now - lastBeaconSec >= 1.5)) {
            lastBeaconSec = now;
            std::string beacon = "COGENT_LAN_V1|" + std::to_string(m_activePort) + "|"
                               + GetLocalUserName() + "|" + std::to_string(GetOnlinePeerCount())
                               + "|" + m_sceneName;

            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_port = htons(m_discoveryPort);
            dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);
            sendto(udpSock, beacon.c_str(), static_cast<int>(beacon.size()), 0,
                   reinterpret_cast<sockaddr*>(&dst), sizeof(dst));

            // Also send to loopback so same-PC instances discover each other immediately
            inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);
            sendto(udpSock, beacon.c_str(), static_cast<int>(beacon.size()), 0,
                   reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
        }

        // Poll incoming beacons
        fd_set rset;
        FD_ZERO(&rset);
        FD_SET(udpSock, &rset);
        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 80000; // 80ms
        if (select(0, &rset, nullptr, nullptr, &tv) > 0 && FD_ISSET(udpSock, &rset)) {
            sockaddr_in fromAddr{};
            int fromLen = sizeof(fromAddr);
            int n = recvfrom(udpSock, recvBuf, sizeof(recvBuf) - 1, 0,
                             reinterpret_cast<sockaddr*>(&fromAddr), &fromLen);
            if (n > 14) {
                recvBuf[n] = '\0';
                std::string msg(recvBuf);
                if (msg.rfind("COGENT_LAN_V1|", 0) == 0) {
                    char ipStr[INET_ADDRSTRLEN] = {};
                    inet_ntop(AF_INET, &fromAddr.sin_addr, ipStr, sizeof(ipStr));

                    std::vector<std::string> parts;
                    std::stringstream ss(msg);
                    std::string item;
                    while (std::getline(ss, item, '|')) parts.push_back(item);
                    if (parts.size() >= 5) {
                        LanDiscoveredSession ds;
                        ds.hostIp = ipStr;
                        ds.port = static_cast<uint16_t>(std::atoi(parts[1].c_str()));
                        ds.hostName = parts[2];
                        ds.peerCount = std::atoi(parts[3].c_str());
                        ds.sceneName = parts[4];
                        ds.lastSeenSec = now;

                        std::lock_guard<std::mutex> lk(m_discoveryMutex);
                        bool updated = false;
                        for (auto& existing : m_discoveredSessions) {
                            if (existing.hostIp == ds.hostIp && existing.port == ds.port) {
                                existing = ds;
                                updated = true;
                                break;
                            }
                        }
                        if (!updated) m_discoveredSessions.push_back(ds);
                    }
                }
            }
        }
    }

    CloseNativeSock(udpSock);
}

// =========================================================================
// LOW-LEVEL FRAMING & NETWORK THREADS
// =========================================================================
bool CollabSession::SendFrameSocket(uintptr_t sock, CollabOpType op, uint32_t senderPeerId, uint64_t lamport, const std::vector<uint8_t>& payload) {
    if (sock == ~static_cast<uintptr_t>(0)) return false;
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

    bool ok = SendAllBytes(static_cast<NativeSock>(sock), frame.data(), frame.size());
    if (ok) {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_stats.opsSent++;
        m_stats.bytesSent += frame.size();
    }
    return ok;
}

void CollabSession::BroadcastHostClientsLocked(uint32_t excludePeerId, CollabOpType op, uint32_t senderPeerId, uint64_t lamport, const std::vector<uint8_t>& payload) {
    for (auto& [pid, hc] : m_hostClients) {
        if (pid == excludePeerId) continue;
        SendFrameSocket(hc.sock, op, senderPeerId, lamport, payload);
    }
}

void CollabSession::SendToNetwork(CollabOpType op, const std::vector<uint8_t>& payload, uint64_t explicitLamport) {
    if (!IsConnected()) return;
    uint64_t lamport = (explicitLamport > 0) ? explicitLamport : NextLamport();
    uint32_t myId = m_localPeerId.load();

    std::lock_guard<std::mutex> lk(m_netMutex);
    if (m_mode.load() == CollabMode::LAN_Host) {
        BroadcastHostClientsLocked(0, op, myId, lamport, payload);
    } else if (m_mainSocket != ~static_cast<uintptr_t>(0)) {
        SendFrameSocket(m_mainSocket, op, myId, lamport, payload);
    }
}

void CollabSession::LanHostThreadMain() {
    uint8_t tempBuf[8192];

    while (m_running.load()) {
        fd_set readSet;
        FD_ZERO(&readSet);

        NativeSock listenSock = kInvalidSock;
        std::vector<uint32_t> clientIds;
        {
            std::lock_guard<std::mutex> lk(m_netMutex);
            listenSock = static_cast<NativeSock>(m_mainSocket);
            if (listenSock != kInvalidSock) FD_SET(listenSock, &readSet);
            clientIds.reserve(m_hostClients.size());
            for (const auto& [pid, hc] : m_hostClients) {
                FD_SET(static_cast<NativeSock>(hc.sock), &readSet);
                clientIds.push_back(pid);
            }
        }

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 8000; // 8 ms poll
        int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        std::lock_guard<std::mutex> lk(m_netMutex);

        // Accept new LAN clients
        if (listenSock != kInvalidSock && FD_ISSET(listenSock, &readSet)) {
            while (true) {
                sockaddr_in cliAddr{};
                int addrLen = sizeof(cliAddr);
                NativeSock cs = accept(listenSock, reinterpret_cast<sockaddr*>(&cliAddr), &addrLen);
                if (cs == kInvalidSock) break;
                ConfigureTcpSocket(cs, true);

                uint32_t newId = m_nextHostPeerId++;
                HostClient hc;
                hc.sock = static_cast<uintptr_t>(cs);
                hc.peerId = newId;
                hc.userName = "Peer_" + std::to_string(newId);
                hc.badgeColor = PickCollaboratorColor(newId);
                m_hostClients[newId] = std::move(hc);
            }
        }

        // Read from clients
        std::vector<uint32_t> dropped;
        for (uint32_t pid : clientIds) {
            auto it = m_hostClients.find(pid);
            if (it == m_hostClients.end()) continue;
            NativeSock cs = static_cast<NativeSock>(it->second.sock);
            if (!FD_ISSET(cs, &readSet)) continue;

            int n = recv(cs, reinterpret_cast<char*>(tempBuf), sizeof(tempBuf), 0);
            if (n <= 0) {
                dropped.push_back(pid);
                continue;
            }
            {
                std::lock_guard<std::mutex> slk(m_stateMutex);
                m_stats.bytesReceived += static_cast<uint64_t>(n);
            }
            auto& buf = it->second.recvBuf;
            buf.insert(buf.end(), tempBuf, tempBuf + n);

            while (buf.size() >= sizeof(CollabPacketHeader)) {
                CollabPacketHeader hdr{};
                std::memcpy(&hdr, buf.data(), sizeof(hdr));
                if (hdr.magic != COLLAB_MAGIC || hdr.payloadSize > COLLAB_MAX_PACKET_LEN) {
                    dropped.push_back(pid);
                    break;
                }
                const size_t total = sizeof(hdr) + hdr.payloadSize;
                if (buf.size() < total) break;

                std::vector<uint8_t> payload(buf.begin() + sizeof(hdr), buf.begin() + total);
                buf.erase(buf.begin(), buf.begin() + total);

                const auto op = static_cast<CollabOpType>(hdr.opType);

                if (op == CollabOpType::OP_PING) {
                    SendFrameSocket(it->second.sock, CollabOpType::OP_PONG, 1, hdr.lamportClock, payload);
                    continue;
                }

                if (op == CollabOpType::OP_HELLO) {
                    ByteReader br(payload.data(), payload.size());
                    uint16_t ver = 0;
                    std::string uname;
                    br.ReadPOD(ver);
                    br.ReadString(uname);
                    if (!uname.empty()) it->second.userName = uname;

                    // Send OP_WELCOME to client
                    ByteWriter welcome;
                    welcome.WritePOD(pid);
                    welcome.WriteVec3(it->second.badgeColor);
                    welcome.WriteString(GetLocalUserName());
                    welcome.WriteVec3(GetLocalBadgeColor());
                    SendFrameSocket(it->second.sock, CollabOpType::OP_WELCOME, 1, m_lamport.load(), welcome.buf);

                    // Notify newcomer about other existing peers
                    for (const auto& [opid, ohc] : m_hostClients) {
                        if (opid == pid) continue;
                        ByteWriter ex;
                        ex.WritePOD(ohc.peerId);
                        ex.WriteString(ohc.userName);
                        ex.WriteVec3(ohc.badgeColor);
                        ex.WritePOD(static_cast<uint8_t>(0));
                        SendFrameSocket(it->second.sock, CollabOpType::OP_PEER_JOINED, ohc.peerId, 0, ex.buf);
                    }

                    // Announce newcomer to all other clients + local host inbox
                    ByteWriter joinMsg;
                    joinMsg.WritePOD(pid);
                    joinMsg.WriteString(it->second.userName);
                    joinMsg.WriteVec3(it->second.badgeColor);
                    joinMsg.WritePOD(static_cast<uint8_t>(0));
                    BroadcastHostClientsLocked(pid, CollabOpType::OP_PEER_JOINED, pid, 0, joinMsg.buf);

                    CollabPacketHeader synth{};
                    synth.magic = COLLAB_MAGIC;
                    synth.opType = static_cast<uint16_t>(CollabOpType::OP_PEER_JOINED);
                    synth.senderPeerId = pid;
                    synth.payloadSize = static_cast<uint32_t>(joinMsg.buf.size());
                    std::lock_guard<std::mutex> ilk(m_inboxMutex);
                    m_inbox.push_back({ synth, std::move(joinMsg.buf) });
                    continue;
                }

                // Stamp authoritative senderPeerId and fan-out to other clients + host inbox
                hdr.senderPeerId = pid;
                BroadcastHostClientsLocked(pid, op, pid, hdr.lamportClock, payload);

                std::lock_guard<std::mutex> ilk(m_inboxMutex);
                m_inbox.push_back({ hdr, std::move(payload) });
            }
        }

        for (uint32_t pid : dropped) {
            auto it = m_hostClients.find(pid);
            if (it == m_hostClients.end()) continue;
            CloseNativeSock(static_cast<NativeSock>(it->second.sock));
            m_hostClients.erase(it);

            ByteWriter left;
            left.WritePOD(pid);
            BroadcastHostClientsLocked(pid, CollabOpType::OP_PEER_LEFT, pid, 0, left.buf);

            CollabPacketHeader synth{};
            synth.magic = COLLAB_MAGIC;
            synth.opType = static_cast<uint16_t>(CollabOpType::OP_PEER_LEFT);
            synth.senderPeerId = pid;
            synth.payloadSize = static_cast<uint32_t>(left.buf.size());
            std::lock_guard<std::mutex> ilk(m_inboxMutex);
            m_inbox.push_back({ synth, std::move(left.buf) });
        }
    }
}

void CollabSession::ClientThreadMain() {
    uint8_t tempBuf[8192];
    std::vector<uint8_t> recvBuf;

    while (m_running.load()) {
        NativeSock s = kInvalidSock;
        {
            std::lock_guard<std::mutex> lk(m_netMutex);
            s = static_cast<NativeSock>(m_mainSocket);
        }
        if (s == kInvalidSock) break;

        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(s, &readSet);
        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 8000;

        int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        int n = recv(s, reinterpret_cast<char*>(tempBuf), sizeof(tempBuf), 0);
        if (n <= 0) {
            m_connected.store(false);
            {
                std::lock_guard<std::mutex> lk(m_stateMutex);
                if (m_lastError.empty()) m_lastError = "Remote host/relay disconnected.";
                m_statusText = "Disconnected";
            }
            break;
        }
        {
            std::lock_guard<std::mutex> slk(m_stateMutex);
            m_stats.bytesReceived += static_cast<uint64_t>(n);
        }

        recvBuf.insert(recvBuf.end(), tempBuf, tempBuf + n);

        while (recvBuf.size() >= sizeof(CollabPacketHeader)) {
            CollabPacketHeader hdr{};
            std::memcpy(&hdr, recvBuf.data(), sizeof(hdr));
            if (hdr.magic != COLLAB_MAGIC || hdr.payloadSize > COLLAB_MAX_PACKET_LEN) {
                m_connected.store(false);
                break;
            }
            const size_t total = sizeof(hdr) + hdr.payloadSize;
            if (recvBuf.size() < total) break;

            std::vector<uint8_t> payload(recvBuf.begin() + sizeof(hdr), recvBuf.begin() + total);
            recvBuf.erase(recvBuf.begin(), recvBuf.begin() + total);

            std::lock_guard<std::mutex> ilk(m_inboxMutex);
            m_inbox.push_back({ hdr, std::move(payload) });
        }
    }
}

// =========================================================================
// MAIN-THREAD SCENE SYNC & CRDT LWW PROCESSING
// =========================================================================
void CollabSession::RebuildSnapshotCache(const std::vector<GameObject>& objects) {
    m_syncedActors.clear();
    for (const auto& obj : objects) {
        SyncedActorState st;
        st.model = obj.model;
        st.color = obj.color;
        st.metallic = obj.metallic;
        st.roughness = obj.roughness;
        st.emissive = obj.emissive;
        st.meshID = obj.meshID;
        st.name = obj.name;
        st.lastLamport = m_lamport.load();
        st.lastPeerId = m_localPeerId.load();
        m_syncedActors[obj.uuid] = std::move(st);
    }
    m_snapshotInitialized = true;
}

void CollabSession::BroadcastSceneSnapshotNow(const std::vector<GameObject>& objects) {
    if (!IsConnected()) return;
    ByteWriter bw;
    uint32_t count = static_cast<uint32_t>(objects.size());
    bw.WritePOD(count);
    for (const auto& obj : objects) {
        bw.WritePOD(obj.uuid);
        bw.WritePOD(static_cast<int32_t>(obj.meshID));
        bw.WriteMat4(obj.model);
        bw.WriteVec4(obj.color);
        bw.WritePOD(obj.metallic);
        bw.WritePOD(obj.roughness);
        bw.WritePOD(obj.emissive);
        bw.WriteString(obj.name);
    }
    SendToNetwork(CollabOpType::OP_SCENE_SNAPSHOT, bw.buf);
}

void CollabSession::ProcessIncomingPacket(const IncomingPacket& pkt, std::vector<GameObject>& objects) {
    const auto op = static_cast<CollabOpType>(pkt.hdr.opType);
    if (pkt.hdr.lamportClock > 0) {
        ObserveLamport(pkt.hdr.lamportClock);
    }
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_stats.opsReceived++;
    }

    ByteReader br(pkt.payload.data(), pkt.payload.size());
    const double now = NowSec();

    switch (op) {
        case CollabOpType::OP_WELCOME: {
            uint32_t myId = 0;
            glm::vec3 myCol{ 0.95f, 0.76f, 0.25f };
            std::string hostName;
            glm::vec3 hostCol{ 0.95f, 0.76f, 0.25f };
            if (br.ReadPOD(myId) && br.ReadVec3(myCol) && br.ReadString(hostName) && br.ReadVec3(hostCol)) {
                m_localPeerId.store(myId);
                std::lock_guard<std::mutex> lk(m_stateMutex);
                m_localColor = myCol;
                m_statusText = "LAN Client (" + m_remoteHost + ":" + std::to_string(m_activePort) + ")";
                PeerPresence hostPeer;
                hostPeer.peerId = 1;
                hostPeer.userName = hostName;
                hostPeer.badgeColor = hostCol;
                hostPeer.isHost = true;
                hostPeer.lastSeenSec = now;
                m_peers[1] = hostPeer;
            }
            break;
        }
        case CollabOpType::OP_RELAY_ROOM_OK: {
            uint32_t myId = 0;
            uint8_t isHostByte = 0;
            std::string code;
            glm::vec3 myCol{ 0.95f, 0.76f, 0.25f };
            if (br.ReadPOD(myId) && br.ReadPOD(isHostByte) && br.ReadString(code) && br.ReadVec3(myCol)) {
                m_localPeerId.store(myId);
                {
                    std::lock_guard<std::mutex> lk(m_stateMutex);
                    m_localColor = myCol;
                    m_roomCode = code;
                    m_lastError.clear();
                    m_statusText = std::string(isHostByte ? "Relay Host [" : "Relay Client [") + code + "]";
                }
                PushSystemChat((isHostByte ? "Created Relay Room " : "Joined Relay Room ") + code);
            }
            break;
        }
        case CollabOpType::OP_RELAY_ERROR: {
            std::string errMsg;
            if (br.ReadString(errMsg)) {
                {
                    std::lock_guard<std::mutex> lk(m_stateMutex);
                    m_lastError = errMsg;
                    m_statusText = "Relay Error";
                }
                PushSystemChat("Relay Error: " + errMsg);
                m_connected.store(false);
            }
            break;
        }
        case CollabOpType::OP_PEER_JOINED: {
            uint32_t pid = 0;
            std::string uname;
            glm::vec3 col{ 0.28f, 0.85f, 0.95f };
            uint8_t isHostByte = 0;
            if (br.ReadPOD(pid) && br.ReadString(uname) && br.ReadVec3(col) && br.ReadPOD(isHostByte)) {
                {
                    std::lock_guard<std::mutex> lk(m_stateMutex);
                    PeerPresence pp;
                    pp.peerId = pid;
                    pp.userName = uname;
                    pp.badgeColor = col;
                    pp.isHost = (isHostByte != 0);
                    pp.lastSeenSec = now;
                    m_peers[pid] = pp;
                }
                PushSystemChat(uname + " joined the session.");
                // Host immediately sends full scene snapshot to the newly joined peer
                if (IsHost()) {
                    m_pendingSnapshotSend = true;
                }
            }
            break;
        }
        case CollabOpType::OP_PEER_LEFT: {
            uint32_t pid = 0;
            if (br.ReadPOD(pid)) {
                std::string leftName = "Peer " + std::to_string(pid);
                {
                    std::lock_guard<std::mutex> lk(m_stateMutex);
                    auto pit = m_peers.find(pid);
                    if (pit != m_peers.end()) {
                        leftName = pit->second.userName;
                        m_peers.erase(pit);
                    }
                    // Release all soft-locks held by disconnected peer
                    for (auto lit = m_actorLocks.begin(); lit != m_actorLocks.end(); ) {
                        if (lit->second.ownerPeerId == pid) lit = m_actorLocks.erase(lit);
                        else ++lit;
                    }
                }
                PushSystemChat(leftName + " left the session.");
            }
            break;
        }
        case CollabOpType::OP_PONG: {
            uint64_t sentUs = 0;
            if (br.ReadPOD(sentUs) && sentUs > 0) {
                uint64_t nowUs = NowMicros();
                float rttMs = (nowUs > sentUs) ? static_cast<float>(nowUs - sentUs) / 1000.0f : 0.1f;
                std::lock_guard<std::mutex> lk(m_stateMutex);
                m_stats.rttMs = rttMs;
            }
            break;
        }
        case CollabOpType::OP_PRESENCE: {
            uint32_t pid = pkt.hdr.senderPeerId;
            glm::vec3 pos, fwd, up;
            uint64_t selUuid = 0;
            int32_t tab = 0;
            float ping = 0.0f;
            std::string uname;
            if (br.ReadVec3(pos) && br.ReadVec3(fwd) && br.ReadVec3(up) &&
                br.ReadPOD(selUuid) && br.ReadPOD(tab) && br.ReadPOD(ping) && br.ReadString(uname)) {
                std::lock_guard<std::mutex> lk(m_stateMutex);
                auto& pp = m_peers[pid];
                pp.peerId = pid;
                if (!uname.empty()) pp.userName = uname;
                if (pp.badgeColor == glm::vec3(0.0f)) pp.badgeColor = PickCollaboratorColor(pid);
                pp.cameraPos = pos;
                pp.cameraForward = fwd;
                pp.cameraUp = up;
                pp.selectedActorUuid = selUuid;
                pp.activeTab = tab;
                pp.pingMs = ping;
                pp.lastSeenSec = now;
            }
            break;
        }
        case CollabOpType::OP_LOCK_ACTOR: {
            uint64_t uuid = 0;
            if (br.ReadPOD(uuid) && uuid != 0) {
                std::lock_guard<std::mutex> lk(m_stateMutex);
                ActorLockInfo info;
                info.actorUuid = uuid;
                info.ownerPeerId = pkt.hdr.senderPeerId;
                auto pit = m_peers.find(pkt.hdr.senderPeerId);
                info.ownerName = (pit != m_peers.end()) ? pit->second.userName : ("Peer " + std::to_string(pkt.hdr.senderPeerId));
                info.ownerColor = (pit != m_peers.end()) ? pit->second.badgeColor : PickCollaboratorColor(pkt.hdr.senderPeerId);
                info.acquiredSec = now;
                m_actorLocks[uuid] = std::move(info);
            }
            break;
        }
        case CollabOpType::OP_UNLOCK_ACTOR: {
            uint64_t uuid = 0;
            if (br.ReadPOD(uuid)) {
                std::lock_guard<std::mutex> lk(m_stateMutex);
                auto lit = m_actorLocks.find(uuid);
                if (lit != m_actorLocks.end() && lit->second.ownerPeerId == pkt.hdr.senderPeerId) {
                    m_actorLocks.erase(lit);
                }
            }
            break;
        }
        case CollabOpType::OP_TRANSFORM: {
            uint64_t uuid = 0;
            glm::mat4 model(1.0f);
            if (br.ReadPOD(uuid) && br.ReadMat4(model)) {
                auto& state = m_syncedActors[uuid];
                if (IsRemoteOpNewer(pkt.hdr.lamportClock, pkt.hdr.senderPeerId, state.lastLamport, state.lastPeerId)) {
                    for (auto& obj : objects) {
                        if (obj.uuid == uuid) {
                            obj.model = model;
                            obj.localModel = model;
                            break;
                        }
                    }
                    state.model = model;
                    state.lastLamport = pkt.hdr.lamportClock;
                    state.lastPeerId = pkt.hdr.senderPeerId;
                } else {
                    std::lock_guard<std::mutex> lk(m_stateMutex);
                    m_stats.conflictsWon++;
                }
            }
            break;
        }
        case CollabOpType::OP_MATERIAL: {
            uint64_t uuid = 0;
            glm::vec4 col(1.0f);
            float met = 0.0f, rough = 0.5f, emis = 0.0f;
            std::string name;
            if (br.ReadPOD(uuid) && br.ReadVec4(col) && br.ReadPOD(met) &&
                br.ReadPOD(rough) && br.ReadPOD(emis) && br.ReadString(name)) {
                auto& state = m_syncedActors[uuid];
                if (IsRemoteOpNewer(pkt.hdr.lamportClock, pkt.hdr.senderPeerId, state.lastLamport, state.lastPeerId)) {
                    for (auto& obj : objects) {
                        if (obj.uuid == uuid) {
                            obj.color = col;
                            obj.metallic = met;
                            obj.roughness = rough;
                            obj.emissive = emis;
                            if (!name.empty()) obj.name = name;
                            break;
                        }
                    }
                    state.color = col;
                    state.metallic = met;
                    state.roughness = rough;
                    state.emissive = emis;
                    state.name = name;
                    state.lastLamport = pkt.hdr.lamportClock;
                    state.lastPeerId = pkt.hdr.senderPeerId;
                } else {
                    std::lock_guard<std::mutex> lk(m_stateMutex);
                    m_stats.conflictsWon++;
                }
            }
            break;
        }
        case CollabOpType::OP_SPAWN: {
            uint64_t uuid = 0;
            int32_t meshId = MESH_CUBE;
            glm::mat4 model(1.0f);
            glm::vec4 col(1.0f);
            float met = 0.0f, rough = 0.5f, emis = 0.0f;
            std::string name;
            if (br.ReadPOD(uuid) && br.ReadPOD(meshId) && br.ReadMat4(model) && br.ReadVec4(col) &&
                br.ReadPOD(met) && br.ReadPOD(rough) && br.ReadPOD(emis) && br.ReadString(name)) {
                bool exists = false;
                for (const auto& obj : objects) {
                    if (obj.uuid == uuid) { exists = true; break; }
                }
                if (!exists) {
                    GameObject obj;
                    obj.uuid = uuid;
                    obj.id = static_cast<int>(objects.size());
                    obj.meshID = meshId;
                    obj.model = model;
                    obj.localModel = model;
                    obj.prevModel = model;
                    obj.color = col;
                    obj.metallic = met;
                    obj.roughness = rough;
                    obj.emissive = emis;
                    obj.name = name.empty() ? ("RemoteActor_" + std::to_string(obj.id)) : name;
                    objects.push_back(obj);
                }
                SyncedActorState st;
                st.model = model;
                st.color = col;
                st.metallic = met;
                st.roughness = rough;
                st.emissive = emis;
                st.meshID = meshId;
                st.name = name;
                st.lastLamport = pkt.hdr.lamportClock;
                st.lastPeerId = pkt.hdr.senderPeerId;
                m_syncedActors[uuid] = std::move(st);
            }
            break;
        }
        case CollabOpType::OP_DELETE: {
            uint64_t uuid = 0;
            if (br.ReadPOD(uuid)) {
                objects.erase(std::remove_if(objects.begin(), objects.end(),
                    [uuid](const GameObject& g) { return g.uuid == uuid; }), objects.end());
                m_syncedActors.erase(uuid);
                std::lock_guard<std::mutex> lk(m_stateMutex);
                m_actorLocks.erase(uuid);
            }
            break;
        }
        case CollabOpType::OP_SCENE_SNAPSHOT: {
            uint32_t count = 0;
            if (!br.ReadPOD(count) || count > 100000) break;
            std::vector<GameObject> synced;
            synced.reserve(count);
            bool ok = true;
            for (uint32_t i = 0; i < count; ++i) {
                GameObject obj;
                int32_t meshId = MESH_CUBE;
                if (!br.ReadPOD(obj.uuid) || !br.ReadPOD(meshId) || !br.ReadMat4(obj.model) ||
                    !br.ReadVec4(obj.color) || !br.ReadPOD(obj.metallic) || !br.ReadPOD(obj.roughness) ||
                    !br.ReadPOD(obj.emissive) || !br.ReadString(obj.name)) {
                    ok = false;
                    break;
                }
                obj.id = static_cast<int>(i);
                obj.meshID = meshId;
                obj.localModel = obj.model;
                obj.prevModel = obj.model;
                synced.push_back(std::move(obj));
            }
            if (ok && !synced.empty()) {
                objects = std::move(synced);
                RebuildSnapshotCache(objects);
                PushSystemChat("Synced full scene snapshot (" + std::to_string(objects.size()) + " actors).");
            }
            break;
        }
        case CollabOpType::OP_BP_SYNC: {
            std::string bpJson;
            if (br.ReadString(bpJson) && onRemoteBlueprintSync) {
                std::string senderName = "Peer";
                {
                    std::lock_guard<std::mutex> lk(m_stateMutex);
                    auto pit = m_peers.find(pkt.hdr.senderPeerId);
                    if (pit != m_peers.end()) senderName = pit->second.userName;
                }
                onRemoteBlueprintSync(bpJson, senderName);
            }
            break;
        }
        case CollabOpType::OP_SCRIPT_PATCH: {
            std::string path, code;
            if (br.ReadString(path) && br.ReadString(code) && onRemoteScriptPatch) {
                std::string senderName = "Peer";
                {
                    std::lock_guard<std::mutex> lk(m_stateMutex);
                    auto pit = m_peers.find(pkt.hdr.senderPeerId);
                    if (pit != m_peers.end()) senderName = pit->second.userName;
                }
                onRemoteScriptPatch(path, code, senderName);
            }
            break;
        }
        case CollabOpType::OP_CHAT: {
            std::string senderName, text;
            glm::vec3 col{ 0.90f, 0.72f, 0.28f };
            if (br.ReadString(senderName) && br.ReadVec3(col) && br.ReadString(text)) {
                std::lock_guard<std::mutex> lk(m_stateMutex);
                ChatMessage msg;
                msg.senderPeerId = pkt.hdr.senderPeerId;
                msg.senderName = senderName;
                msg.senderColor = col;
                msg.text = text;
                msg.timestamp = CurrentTimeHM();
                msg.isSystem = false;
                m_chatHistory.push_back(std::move(msg));
                if (m_chatHistory.size() > 200) m_chatHistory.erase(m_chatHistory.begin());
            }
            break;
        }
        default:
            break;
    }
}

void CollabSession::SyncLocalScene(std::vector<GameObject>& objects,
                                   const Camera& camera,
                                   int selectedIndex,
                                   bool isDraggingGizmo,
                                   int activeTab,
                                   float deltaTime) {
    if (!IsConnected()) return;

    if (!m_snapshotInitialized) {
        RebuildSnapshotCache(objects);
    }

    // 1. Drain all incoming packets on Main Thread
    std::vector<IncomingPacket> batch;
    {
        std::lock_guard<std::mutex> ilk(m_inboxMutex);
        batch.swap(m_inbox);
    }
    for (const auto& pkt : batch) {
        ProcessIncomingPacket(pkt, objects);
    }

    // If Host has a newcomer waiting for snapshot, broadcast it now
    if (m_pendingSnapshotSend && IsHost()) {
        m_pendingSnapshotSend = false;
        BroadcastSceneSnapshotNow(objects);
    }

    // 2. Soft-Lock Management (auto-lock selected actor when dragging Gizmo)
    uint64_t selectedUuid = (selectedIndex >= 0 && selectedIndex < static_cast<int>(objects.size()))
                            ? objects[selectedIndex].uuid : 0;

    if (isDraggingGizmo && selectedUuid != 0 && !IsActorLockedByRemote(selectedUuid)) {
        if (m_localLockedActorUuid != selectedUuid) {
            if (m_localLockedActorUuid != 0) ReleaseSoftLock(m_localLockedActorUuid);
            RequestSoftLock(selectedUuid);
        }
    } else if (!isDraggingGizmo && m_localLockedActorUuid != 0) {
        ReleaseSoftLock(m_localLockedActorUuid);
    }

    // 3. Diff Local Scene -> Emit Delta Ops (~60 Hz max)
    m_syncTimer += deltaTime;
    if (m_syncTimer >= 0.016f) {
        m_syncTimer = 0.0f;

        std::unordered_map<uint64_t, bool> seenUuids;
        seenUuids.reserve(objects.size());

        for (auto& obj : objects) {
            seenUuids[obj.uuid] = true;
            auto it = m_syncedActors.find(obj.uuid);

            if (it == m_syncedActors.end()) {
                // Newly spawned actor locally
                uint64_t lc = NextLamport();
                ByteWriter bw;
                bw.WritePOD(obj.uuid);
                bw.WritePOD(static_cast<int32_t>(obj.meshID));
                bw.WriteMat4(obj.model);
                bw.WriteVec4(obj.color);
                bw.WritePOD(obj.metallic);
                bw.WritePOD(obj.roughness);
                bw.WritePOD(obj.emissive);
                bw.WriteString(obj.name);
                SendToNetwork(CollabOpType::OP_SPAWN, bw.buf, lc);

                SyncedActorState st;
                st.model = obj.model;
                st.color = obj.color;
                st.metallic = obj.metallic;
                st.roughness = obj.roughness;
                st.emissive = obj.emissive;
                st.meshID = obj.meshID;
                st.name = obj.name;
                st.lastLamport = lc;
                st.lastPeerId = m_localPeerId.load();
                m_syncedActors[obj.uuid] = std::move(st);
                continue;
            }

            // Respect remote soft-lock: if another peer holds lock, revert accidental local drift
            if (IsActorLockedByRemote(obj.uuid)) {
                obj.model = it->second.model;
                obj.localModel = it->second.model;
                continue;
            }

            if (!Mat4ApproxEqual(obj.model, it->second.model)) {
                uint64_t lc = NextLamport();
                ByteWriter bw;
                bw.WritePOD(obj.uuid);
                bw.WriteMat4(obj.model);
                SendToNetwork(CollabOpType::OP_TRANSFORM, bw.buf, lc);

                it->second.model = obj.model;
                it->second.lastLamport = lc;
                it->second.lastPeerId = m_localPeerId.load();
            }

            const bool matChanged =
                glm::length(obj.color - it->second.color) > 1e-4f ||
                std::fabs(obj.metallic - it->second.metallic) > 1e-4f ||
                std::fabs(obj.roughness - it->second.roughness) > 1e-4f ||
                std::fabs(obj.emissive - it->second.emissive) > 1e-4f ||
                obj.name != it->second.name;

            if (matChanged) {
                uint64_t lc = NextLamport();
                ByteWriter bw;
                bw.WritePOD(obj.uuid);
                bw.WriteVec4(obj.color);
                bw.WritePOD(obj.metallic);
                bw.WritePOD(obj.roughness);
                bw.WritePOD(obj.emissive);
                bw.WriteString(obj.name);
                SendToNetwork(CollabOpType::OP_MATERIAL, bw.buf, lc);

                it->second.color = obj.color;
                it->second.metallic = obj.metallic;
                it->second.roughness = obj.roughness;
                it->second.emissive = obj.emissive;
                it->second.name = obj.name;
                it->second.lastLamport = lc;
                it->second.lastPeerId = m_localPeerId.load();
            }
        }

        // Detect deleted actors
        for (auto it = m_syncedActors.begin(); it != m_syncedActors.end(); ) {
            if (seenUuids.find(it->first) == seenUuids.end()) {
                uint64_t delUuid = it->first;
                uint64_t lc = NextLamport();
                ByteWriter bw;
                bw.WritePOD(delUuid);
                SendToNetwork(CollabOpType::OP_DELETE, bw.buf, lc);
                it = m_syncedActors.erase(it);
            } else {
                ++it;
            }
        }
    }

    // 4. Broadcast Camera & Tab Presence at 20 Hz
    m_presenceTimer += deltaTime;
    if (m_presenceTimer >= 0.05f) {
        m_presenceTimer = 0.0f;
        ByteWriter bw;
        bw.WriteVec3(camera.position);
        bw.WriteVec3(camera.front);
        bw.WriteVec3(camera.up);
        bw.WritePOD(selectedUuid);
        bw.WritePOD(static_cast<int32_t>(activeTab));
        bw.WritePOD(GetStats().rttMs);
        bw.WriteString(GetLocalUserName());
        SendToNetwork(CollabOpType::OP_PRESENCE, bw.buf);
    }

    // 5. RTT Ping Probe every 1.0s (Client/Relay modes)
    m_pingTimer += deltaTime;
    if (m_pingTimer >= 1.0f && m_mode.load() != CollabMode::LAN_Host) {
        m_pingTimer = 0.0f;
        ByteWriter bw;
        bw.WritePOD(NowMicros());
        SendToNetwork(CollabOpType::OP_PING, bw.buf);
    }
}

void CollabSession::RequestSoftLock(uint64_t actorUuid) {
    if (!IsConnected() || actorUuid == 0) return;
    m_localLockedActorUuid = actorUuid;
    ByteWriter bw;
    bw.WritePOD(actorUuid);
    SendToNetwork(CollabOpType::OP_LOCK_ACTOR, bw.buf);
}

void CollabSession::ReleaseSoftLock(uint64_t actorUuid) {
    if (!IsConnected() || actorUuid == 0) return;
    if (m_localLockedActorUuid == actorUuid) m_localLockedActorUuid = 0;
    ByteWriter bw;
    bw.WritePOD(actorUuid);
    SendToNetwork(CollabOpType::OP_UNLOCK_ACTOR, bw.buf);
}

void CollabSession::BroadcastBlueprintSync(const std::string& blueprintJson) {
    if (!IsConnected()) return;
    ByteWriter bw;
    bw.WriteString(blueprintJson);
    SendToNetwork(CollabOpType::OP_BP_SYNC, bw.buf);
}

void CollabSession::BroadcastScriptPatch(const std::string& scriptPath, const std::string& sourceCode) {
    if (!IsConnected()) return;
    ByteWriter bw;
    bw.WriteString(scriptPath);
    bw.WriteString(sourceCode);
    SendToNetwork(CollabOpType::OP_SCRIPT_PATCH, bw.buf);
}

void CollabSession::SendChatMessage(const std::string& text) {
    if (text.empty()) return;
    const std::string uname = GetLocalUserName();
    const glm::vec3 col = GetLocalBadgeColor();

    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        ChatMessage msg;
        msg.senderPeerId = m_localPeerId.load();
        msg.senderName = uname;
        msg.senderColor = col;
        msg.text = text;
        msg.timestamp = CurrentTimeHM();
        msg.isSystem = false;
        m_chatHistory.push_back(std::move(msg));
        if (m_chatHistory.size() > 200) m_chatHistory.erase(m_chatHistory.begin());
    }

    if (IsConnected()) {
        ByteWriter bw;
        bw.WriteString(uname);
        bw.WriteVec3(col);
        bw.WriteString(text);
        SendToNetwork(CollabOpType::OP_CHAT, bw.buf);
    }
}

bool CollabSession::TeleportCameraToPeer(uint32_t peerId, Camera& outCamera) const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    auto it = m_peers.find(peerId);
    if (it == m_peers.end()) return false;
    outCamera.position = it->second.cameraPos;
    glm::vec3 f = glm::normalize(it->second.cameraForward);
    if (glm::length(f) > 0.001f) {
        outCamera.pitch = glm::degrees(std::asin(std::clamp(f.z, -0.99f, 0.99f)));
        outCamera.yaw = glm::degrees(std::atan2(f.y, f.x));
        // [OLD CODE] outCamera.updateCameraVectors();
        outCamera.processMouseMovement(0.0f, 0.0f);
    }
    return true;
}

bool CollabSession::IsHost() const {
    auto m = m_mode.load();
    return m == CollabMode::LAN_Host || m == CollabMode::Relay_Host;
}

std::string CollabSession::GetModeLabel() const {
    switch (m_mode.load()) {
        case CollabMode::LAN_Host:     return "LAN HOST";
        case CollabMode::LAN_Client:   return "LAN CLIENT";
        case CollabMode::Relay_Host:   return "RELAY HOST";
        case CollabMode::Relay_Client: return "RELAY CLIENT";
        default:                       return "OFFLINE";
    }
}

std::string CollabSession::GetLocalUserName() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return m_localUserName;
}

glm::vec3 CollabSession::GetLocalBadgeColor() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return m_localColor;
}

std::string CollabSession::GetActiveRoomCode() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return m_roomCode;
}

std::string CollabSession::GetStatusText() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return m_statusText;
}

std::string CollabSession::GetLastError() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return m_lastError;
}

std::vector<PeerPresence> CollabSession::GetPeers() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    std::vector<PeerPresence> out;
    out.reserve(m_peers.size());
    for (const auto& [pid, pp] : m_peers) out.push_back(pp);
    return out;
}

std::vector<ActorLockInfo> CollabSession::GetActiveLocks() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    std::vector<ActorLockInfo> out;
    out.reserve(m_actorLocks.size());
    for (const auto& [uuid, info] : m_actorLocks) out.push_back(info);
    return out;
}

std::vector<ChatMessage> CollabSession::GetChatHistory() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return m_chatHistory;
}

CollabStats CollabSession::GetStats() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return m_stats;
}

bool CollabSession::IsActorLockedByRemote(uint64_t actorUuid, ActorLockInfo* outInfo) const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    auto it = m_actorLocks.find(actorUuid);
    if (it == m_actorLocks.end()) return false;
    if (it->second.ownerPeerId == m_localPeerId.load()) return false;
    if (outInfo) *outInfo = it->second;
    return true;
}

int CollabSession::GetOnlinePeerCount() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return IsConnected() ? (1 + static_cast<int>(m_peers.size())) : 0;
}

} // namespace Cogent::Network
