#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "CollabPanel.hpp"
#include "ThemeTokens.hpp"
#include "../../Vendor/imgui/imgui.h"
#include <cstdio>
#include <cstring>

namespace Cogent::Editor::UI {

CollabPanel::CollabPanel() {
    std::string code = Cogent::Network::CollabSession::GenerateRoomCode();
    std::strncpy(m_roomCodeBuf, code.c_str(), sizeof(m_roomCodeBuf) - 1);
    m_roomCodeBuf[sizeof(m_roomCodeBuf) - 1] = '\0';
}

void CollabPanel::Render(bool* pOpen,
                         Cogent::Network::CollabSession* session,
                         Cogent::Core::EngineSettings& settings,
                         std::vector<GameObject>& gameObjects,
                         Camera& camera,
                         const std::function<void()>& onRequestSelfTest,
                         const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    if (!pOpen || !*pOpen) return;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    if (!ImGui::Begin("Collab Studio", pOpen)) {
        ImGui::End();
        ImGui::PopStyleVar();
        return;
    }

    if (!session) {
        ImGui::TextDisabled("Collaboration subsystem not initialized.");
        ImGui::End();
        ImGui::PopStyleVar();
        return;
    }

    const bool connected = session->IsConnected();
    const auto stats = session->GetStats();
    const auto peers = session->GetPeers();
    const auto locks = session->GetActiveLocks();
    const std::string modeLabel = session->GetModeLabel();

    // Sync default LAN port from EngineSettings when offline
    if (!connected && settings.listenPort >= 1024 && settings.listenPort <= 65535) {
        m_lanPort = settings.listenPort;
    }

    // =========================================================================
    // TOP TELEMETRY & ACTION BAR
    // =========================================================================
    {
        ImVec4 badgeCol = connected ? ImVec4(0.18f, 0.44f, 0.28f, 1.0f) : ImVec4(0.24f, 0.22f, 0.20f, 1.0f);
        ImVec4 badgeTxt = connected ? ImVec4(0.55f, 0.98f, 0.68f, 1.0f) : ImVec4(0.75f, 0.72f, 0.66f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, badgeCol);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, badgeCol);
        ImGui::PushStyleColor(ImGuiCol_Text, badgeTxt);
        char pillBuf[96];
        std::snprintf(pillBuf, sizeof(pillBuf), " %s (%d online) ", modeLabel.c_str(), session->GetOnlinePeerCount());
        ImGui::SmallButton(pillBuf);
        ImGui::PopStyleColor(3);

        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.88f, 0.72f, 0.30f, 1.0f), "| %s", session->GetStatusText().c_str());

        ImGui::SameLine();
        ImGui::TextDisabled("| Lamport: %llu | RTT: %.1f ms | Ops: %llu/%llu",
            static_cast<unsigned long long>(stats.lamportClock),
            stats.rttMs,
            static_cast<unsigned long long>(stats.opsSent),
            static_cast<unsigned long long>(stats.opsReceived));

        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 210.0f);
        if (connected) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.52f, 0.16f, 0.16f, 1.0f));
            if (ImGui::SmallButton("Disconnect")) {
                session->Disconnect();
                if (onToast) onToast("Collab Disconnected", "Returned to offline mode", 2);
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
        }
        if (ImGui::SmallButton("Self-Test LAN+Relay")) {
            if (onRequestSelfTest) onRequestSelfTest();
        }
    }

    std::string lastErr = session->GetLastError();
    if (!lastErr.empty()) {
        ImGui::TextColored(ImVec4(0.98f, 0.42f, 0.38f, 1.0f), "Error: %s", lastErr.c_str());
    }

    ImGui::Separator();

    // =========================================================================
    // 3-COLUMN COLLAB STUDIO BODY
    // =========================================================================
    if (ImGui::BeginTable("##CollabLayout", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Session Mode", ImGuiTableColumnFlags_WidthStretch, 1.20f);
        ImGui::TableSetupColumn("Team & Soft-Locks", ImGuiTableColumnFlags_WidthStretch, 1.05f);
        ImGui::TableSetupColumn("Team Chat & Activity", ImGuiTableColumnFlags_WidthStretch, 1.25f);
        ImGui::TableNextRow();

        // ---------------------------------------------------------------------
        // COL 1: DUAL-MODE CONNECTION (LAN P2P + INTERNET RELAY SERVER)
        // ---------------------------------------------------------------------
        ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##CollabConnChild", ImVec2(0, 0), false);

        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##CollabName", "Display Name", m_userNameBuf, sizeof(m_userNameBuf));
        ImGui::Spacing();

        if (ImGui::BeginTabBar("##CollabModeTabs")) {
            // TAB A: DIRECT LAN P2P
            if (ImGui::BeginTabItem("LAN P2P")) {
                m_activeSubModeTab = 0;
                ImGui::TextColored(ImVec4(0.88f, 0.72f, 0.30f, 1.0f), "Local IP: %s", session->GetLocalLanIP().c_str());
                ImGui::SameLine();
                ImGui::SetNextItemWidth(76.0f);
                if (ImGui::InputInt("Port##LanPort", &m_lanPort, 0, 0)) {
                    m_lanPort = std::clamp(m_lanPort, 1024, 65535);
                    settings.listenPort = m_lanPort;
                }

                if (ImGui::Button("Host LAN Session", ImVec2(-1.0f, 0.0f))) {
                    if (session->HostLAN(static_cast<uint16_t>(m_lanPort), m_userNameBuf, settings.defaultSceneFile)) {
                        if (settings.autoDiscoverLan) session->StartLanDiscovery(static_cast<uint16_t>(m_lanPort));
                        if (onToast) onToast("LAN P2P Host Active", session->GetLocalLanIP() + ":" + std::to_string(m_lanPort), 0);
                    } else if (onToast) {
                        onToast("LAN Host Failed", session->GetLastError(), 2);
                    }
                }

                ImGui::Spacing();
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 84.0f);
                ImGui::InputTextWithHint("##LanHostIp", "Host IP (e.g. 192.168.1.5)", m_lanIpBuf, sizeof(m_lanIpBuf));
                ImGui::SameLine();
                if (ImGui::Button("Join LAN", ImVec2(76.0f, 0.0f))) {
                    if (session->JoinLAN(m_lanIpBuf, static_cast<uint16_t>(m_lanPort), m_userNameBuf)) {
                        if (onToast) onToast("Joined LAN Session", std::string(m_lanIpBuf) + ":" + std::to_string(m_lanPort), 0);
                    } else if (onToast) {
                        onToast("LAN Join Failed", session->GetLastError(), 2);
                    }
                }

                ImGui::Spacing();
                ImGui::Separator();
                bool autoDisc = settings.autoDiscoverLan;
                if (ImGui::Checkbox("Auto-Discover LAN", &autoDisc)) {
                    settings.autoDiscoverLan = autoDisc;
                    if (autoDisc) session->StartLanDiscovery(static_cast<uint16_t>(m_lanPort));
                    else session->StopLanDiscovery();
                }

                auto discovered = session->GetDiscoveredLanSessions();
                if (discovered.empty()) {
                    ImGui::TextDisabled("Scanning LAN UDP port %d...", m_lanPort + 1);
                } else {
                    for (size_t i = 0; i < discovered.size(); ++i) {
                        const auto& d = discovered[i];
                        ImGui::PushID(static_cast<int>(i));
                        char btnLbl[160];
                        std::snprintf(btnLbl, sizeof(btnLbl), "Join %s (%s:%u) [%d]",
                            d.hostName.c_str(), d.hostIp.c_str(), d.port, d.peerCount);
                        if (ImGui::Selectable(btnLbl)) {
                            std::strncpy(m_lanIpBuf, d.hostIp.c_str(), sizeof(m_lanIpBuf) - 1);
                            m_lanPort = d.port;
                            session->JoinLAN(d.hostIp, d.port, m_userNameBuf);
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndTabItem();
            }

            // TAB B: INTERNET RELAY SERVER (ROOM CODE)
            if (ImGui::BeginTabItem("Internet Relay")) {
                m_activeSubModeTab = 1;

                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 86.0f);
                ImGui::InputTextWithHint("##RelayHost", "Relay Host / VPS / ngrok", m_relayHostBuf, sizeof(m_relayHostBuf));
                ImGui::SameLine();
                ImGui::SetNextItemWidth(78.0f);
                ImGui::InputInt("##RelayPort", &m_relayPort, 0, 0);
                m_relayPort = std::clamp(m_relayPort, 1024, 65535);

                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 58.0f);
                ImGui::InputTextWithHint("##RoomCode", "Room Code (COG-XXXX)", m_roomCodeBuf, sizeof(m_roomCodeBuf));
                ImGui::SameLine();
                if (ImGui::Button("Gen", ImVec2(50.0f, 0.0f))) {
                    std::string nc = Cogent::Network::CollabSession::GenerateRoomCode();
                    std::strncpy(m_roomCodeBuf, nc.c_str(), sizeof(m_roomCodeBuf) - 1);
                }

                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputTextWithHint("##RoomPass", "Optional Room Password", m_roomPasswordBuf, sizeof(m_roomPasswordBuf), ImGuiInputTextFlags_Password);

                float halfW = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
                if (ImGui::Button("Create Room", ImVec2(halfW, 0.0f))) {
                    if (session->HostRelay(m_relayHostBuf, static_cast<uint16_t>(m_relayPort),
                                           m_roomCodeBuf, m_roomPasswordBuf, m_userNameBuf)) {
                        if (onToast) onToast("Relay Room Requested", std::string(m_roomCodeBuf), 0);
                    } else if (onToast) {
                        onToast("Relay Connect Failed", session->GetLastError(), 2);
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Join Room", ImVec2(halfW, 0.0f))) {
                    if (session->JoinRelay(m_relayHostBuf, static_cast<uint16_t>(m_relayPort),
                                           m_roomCodeBuf, m_roomPasswordBuf, m_userNameBuf)) {
                        if (onToast) onToast("Joining Relay Room", std::string(m_roomCodeBuf), 0);
                    } else if (onToast) {
                        onToast("Relay Join Failed", session->GetLastError(), 2);
                    }
                }

                ImGui::Spacing();
                ImGui::Separator();
                if (session->IsEmbeddedRelayRunning()) {
                    ImGui::TextColored(ImVec4(0.44f, 0.92f, 0.56f, 1.0f), "Local Relay Running :%u", session->GetEmbeddedRelayPort());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Stop Relay")) {
                        session->StopEmbeddedRelay();
                    }
                    auto rooms = session->GetEmbeddedRelayRooms();
                    ImGui::TextDisabled("Active Rooms: %zu (Standalone: CogentRelayServer.exe)", rooms.size());
                } else {
                    if (ImGui::SmallButton("Start Embedded Local Relay")) {
                        if (session->StartEmbeddedRelay(static_cast<uint16_t>(m_relayPort))) {
                            if (onToast) onToast("Embedded Relay Online", "TCP :" + std::to_string(m_relayPort), 0);
                        }
                    }
                    ImGui::TextDisabled("Tip: Deploy CogentRelayServer.exe on VPS/ngrok.");
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::EndChild();

        // ---------------------------------------------------------------------
        // COL 2: ONLINE TEAMMATES & ACTIVE SOFT-LOCKS
        // ---------------------------------------------------------------------
        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##CollabPeersChild", ImVec2(0, 0), false);
        ImGui::TextColored(ImVec4(0.88f, 0.72f, 0.30f, 1.0f), "ONLINE TEAM (%d)", session->GetOnlinePeerCount());
        ImGui::Separator();

        if (!connected) {
            ImGui::TextDisabled("Start a LAN P2P or Relay session to collaborate.");
        } else {
            // Local user row
            glm::vec3 lc = session->GetLocalBadgeColor();
            ImGui::TextColored(ImVec4(lc.r, lc.g, lc.b, 1.0f), "[*] %s (You) %s",
                session->GetLocalUserName().c_str(), session->IsHost() ? "[HOST]" : "");

            // Remote peers
            for (const auto& p : peers) {
                ImGui::PushID(static_cast<int>(p.peerId));
                ImGui::TextColored(ImVec4(p.badgeColor.r, p.badgeColor.g, p.badgeColor.b, 1.0f),
                    "[*] %s %s", p.userName.c_str(), p.isHost ? "[HOST]" : "");
                ImGui::SameLine();
                ImGui::TextDisabled("(%.1fms)", p.pingMs);
                ImGui::SameLine(ImGui::GetContentRegionAvail().x - 68.0f);
                if (ImGui::SmallButton("Teleport")) {
                    if (session->TeleportCameraToPeer(p.peerId, camera) && onToast) {
                        onToast("Teleported View", "Jumped to " + p.userName + "'s camera", 0);
                    }
                }
                ImGui::PopID();
            }

            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.88f, 0.72f, 0.30f, 1.0f), "ACTIVE SOFT-LOCKS (%zu)", locks.size());
            ImGui::Separator();
            if (locks.empty()) {
                ImGui::TextDisabled("No actors currently locked.");
            } else {
                for (const auto& lk : locks) {
                    std::string actorName = "Actor#" + std::to_string(lk.actorUuid & 0xFFFFu);
                    for (const auto& obj : gameObjects) {
                        if (obj.uuid == lk.actorUuid) { actorName = obj.name; break; }
                    }
                    ImGui::TextColored(ImVec4(lk.ownerColor.r, lk.ownerColor.g, lk.ownerColor.b, 1.0f),
                        "[LOCK] %s -> %s", actorName.c_str(), lk.ownerName.c_str());
                }
            }
        }
        ImGui::EndChild();

        // ---------------------------------------------------------------------
        // COL 3: TEAM CHAT & SYNC ACTIVITY
        // ---------------------------------------------------------------------
        ImGui::TableSetColumnIndex(2);
        ImGui::BeginChild("##CollabChatOuter", ImVec2(0, 0), false);
        ImGui::TextColored(ImVec4(0.88f, 0.72f, 0.30f, 1.0f), "TEAM CHAT & ACTIVITY");
        ImGui::Separator();

        float chatHeight = ImGui::GetContentRegionAvail().y - 30.0f;
        if (chatHeight < 40.0f) chatHeight = 40.0f;
        ImGui::BeginChild("##CollabChatScroll", ImVec2(0, chatHeight), true);
        auto history = session->GetChatHistory();
        for (const auto& msg : history) {
            if (msg.isSystem) {
                ImGui::TextColored(ImVec4(0.68f, 0.65f, 0.56f, 1.0f), "[%s] %s",
                    msg.timestamp.c_str(), msg.text.c_str());
            } else {
                ImGui::TextColored(ImVec4(msg.senderColor.r, msg.senderColor.g, msg.senderColor.b, 1.0f),
                    "[%s] %s:", msg.timestamp.c_str(), msg.senderName.c_str());
                ImGui::SameLine();
                ImGui::TextWrapped("%s", msg.text.c_str());
            }
        }
        if (m_autoScrollChat && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 62.0f);
        bool enterPressed = ImGui::InputTextWithHint("##CollabChatInput", "Message team...",
            m_chatInputBuf, sizeof(m_chatInputBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        bool sendClicked = ImGui::Button("Send", ImVec2(54.0f, 0.0f));
        if ((enterPressed || sendClicked) && m_chatInputBuf[0] != '\0') {
            session->SendChatMessage(m_chatInputBuf);
            m_chatInputBuf[0] = '\0';
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
