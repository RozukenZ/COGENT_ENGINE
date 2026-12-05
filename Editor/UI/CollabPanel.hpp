#pragma once

#include "../../Network/CollabSession.hpp"
#include "../../Core/EngineSettings.hpp"
#include "../../Core/Types.hpp"
#include "../../Core/Camera.hpp"
#include <functional>
#include <string>
#include <vector>

namespace Cogent::Editor::UI {

class CollabPanel {
public:
    CollabPanel();

    void Render(bool* pOpen,
                Cogent::Network::CollabSession* session,
                Cogent::Core::EngineSettings& settings,
                std::vector<GameObject>& gameObjects,
                Camera& camera,
                const std::function<void()>& onRequestSelfTest,
                const std::function<void(const std::string&, const std::string&, int)>& onToast);

private:
    char m_userNameBuf[64]      = "Architect";
    char m_lanIpBuf[64]         = "127.0.0.1";
    int  m_lanPort              = 7777;

    char m_relayHostBuf[128]    = "127.0.0.1";
    int  m_relayPort            = 7799;
    char m_roomCodeBuf[32]      = "COG-8492";
    char m_roomPasswordBuf[64]  = "";

    char m_chatInputBuf[256]    = "";
    int  m_activeSubModeTab     = 0; // 0 = LAN P2P, 1 = Internet Relay
    bool m_autoScrollChat       = true;
};

} // namespace Cogent::Editor::UI
