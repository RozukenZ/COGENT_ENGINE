#include "RelayServer.hpp"
#include "../../Core/Version.hpp"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <thread>

namespace {
std::atomic<bool> g_keepRunning{true};
void OnSignal(int) { g_keepRunning.store(false); }
}

int main(int argc, char** argv) {
    uint16_t port = Cogent::Network::COLLAB_RELAY_PORT;
    if (argc >= 2) {
        int parsed = std::atoi(argv[1]);
        if (parsed >= 1024 && parsed <= 65535) {
            port = static_cast<uint16_t>(parsed);
        }
    }

    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);

    Cogent::Network::RelayServer server;
    if (!server.Start(port)) {
        std::cerr << "[COGENT Relay] ERROR: " << server.GetLastError() << std::endl;
        return 1;
    }

    std::cout << "=========================================================\n";
    // [OLD CODE] std::cout << "  COGENT Engine v3.0 - Internet Collaboration Relay\n";
    std::cout << "  " << COGENT_VERSION_NAME << " - Internet Collaboration Relay\n";
    std::cout << "  Listening on TCP 0.0.0.0:" << port << "\n";
    std::cout << "  Expose via VPS port " << port << ", ngrok tcp " << port << ", or Cloudflare\n";
    std::cout << "  Press Ctrl+C to stop cleanly.\n";
    std::cout << "=========================================================\n";

    auto lastPrint = std::chrono::steady_clock::now();
    while (g_keepRunning.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration<double>(now - lastPrint).count() >= 5.0) {
            lastPrint = now;
            auto rooms = server.GetRoomSummaries();
            std::cout << "[Relay] Active Rooms: " << rooms.size()
                      << " | Relayed Packets: " << server.GetTotalRelayedPackets()
                      << " | Relayed KB: " << (server.GetTotalRelayedBytes() / 1024) << std::endl;
        }
    }

    server.Stop();
    std::cout << "[COGENT Relay] Shutdown complete." << std::endl;
    return 0;
}
