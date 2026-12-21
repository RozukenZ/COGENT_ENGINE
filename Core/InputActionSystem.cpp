#include "InputActionSystem.hpp"
#include "Platform/PlatformServices.hpp"
#include "Logger.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <filesystem>

namespace Cogent::Core {

InputActionSystem::InputActionSystem() {
    resetToDefaults();
}

void InputActionSystem::resetToDefaults() {
    m_bindings.clear();
    m_states.clear();
    m_nameToIndex.clear();

    // Industry-standard action & axis defaults (WASD + Mouse + XInput Gamepad)
    registerAction({ "MoveX",    InputActionType::Axis1D, GLFW_KEY_D,          GLFW_KEY_A,     -1,                     -1,                         GLFW_GAMEPAD_AXIS_LEFT_X, false, 0.18f, 0.0f   });
    registerAction({ "MoveY",    InputActionType::Axis1D, GLFW_KEY_W,          GLFW_KEY_S,     -1,                     -1,                         GLFW_GAMEPAD_AXIS_LEFT_Y, true,  0.18f, 0.0f   });
    registerAction({ "Jump",     InputActionType::Button, GLFW_KEY_SPACE,      -1,             -1,                     GLFW_GAMEPAD_BUTTON_A,      -1,                       false, 0.18f, 0.120f });
    registerAction({ "Attack",   InputActionType::Button, GLFW_KEY_J,          -1,             GLFW_MOUSE_BUTTON_LEFT, GLFW_GAMEPAD_BUTTON_X,      -1,                       false, 0.18f, 0.140f });
    registerAction({ "Interact", InputActionType::Button, GLFW_KEY_E,          GLFW_KEY_F,     -1,                     GLFW_GAMEPAD_BUTTON_Y,      -1,                       false, 0.18f, 0.120f });
    registerAction({ "Sprint",   InputActionType::Button, GLFW_KEY_LEFT_SHIFT, -1,             -1,                     GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, -1,                  false, 0.18f, 0.060f });
    registerAction({ "Crouch",   InputActionType::Button, GLFW_KEY_LEFT_CONTROL, GLFW_KEY_C,   -1,                     GLFW_GAMEPAD_BUTTON_B,      -1,                       false, 0.18f, 0.060f });
    registerAction({ "Pause",    InputActionType::Button, GLFW_KEY_ESCAPE,     GLFW_KEY_P,     -1,                     GLFW_GAMEPAD_BUTTON_START,  -1,                       false, 0.18f, 0.0f   });
}

void InputActionSystem::registerAction(const InputActionBinding& binding) {
    auto it = m_nameToIndex.find(binding.name);
    if (it != m_nameToIndex.end()) {
        m_bindings[it->second] = binding;
        return;
    }
    int idx = static_cast<int>(m_bindings.size());
    m_bindings.push_back(binding);
    m_states.push_back(InputActionState{});
    m_nameToIndex[binding.name] = idx;
}

int InputActionSystem::findIndex(const std::string& name) const {
    auto it = m_nameToIndex.find(name);
    return (it != m_nameToIndex.end()) ? it->second : -1;
}

float InputActionSystem::ApplyDeadzone(float rawValue, float deadzone) {
    float dz = std::clamp(deadzone, 0.0f, 0.95f);
    float mag = std::abs(rawValue);
    if (mag <= dz) return 0.0f;
    float scaled = (mag - dz) / (1.0f - dz);
    scaled = std::clamp(scaled, 0.0f, 1.0f);
    return (rawValue >= 0.0f) ? scaled : -scaled;
}

void InputActionSystem::tick(float deltaTime, GLFWwindow* window) {
    float dt = std::clamp(deltaTime, 0.0f, 0.25f);

    // Poll first connected GLFW standard gamepad (XInput / DirectInput / SDL mapping)
    m_gamepadConnected = false;
    m_gamepadName = "None";
    GLFWgamepadstate gpState{};
    if (window) {
        for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
            if (glfwJoystickIsGamepad(jid) && glfwGetGamepadState(jid, &gpState)) {
                m_gamepadConnected = true;
                const char* nm = glfwGetGamepadName(jid);
                m_gamepadName = nm ? std::string(nm) : ("Gamepad #" + std::to_string(jid));
                break;
            }
        }
    }

    for (size_t i = 0; i < m_bindings.size(); ++i) {
        const auto& b = m_bindings[i];
        auto& st      = m_states[i];

        // Advance active input buffer countdown
        if (st.bufferRemainingSec > 0.0f) {
            st.bufferRemainingSec = (std::max)(0.0f, st.bufferRemainingSec - dt);
        }

        st.wasDown = st.isDown;
        bool nowDown = false;
        float axisVal = 0.0f;

        if (b.type == InputActionType::Button) {
            if (window) {
                if (b.primaryKey >= 0 && glfwGetKey(window, b.primaryKey) == GLFW_PRESS)     nowDown = true;
                if (b.secondaryKey >= 0 && glfwGetKey(window, b.secondaryKey) == GLFW_PRESS) nowDown = true;
                if (b.mouseButton >= 0 && glfwGetMouseButton(window, b.mouseButton) == GLFW_PRESS) nowDown = true;
            }
            if (m_gamepadConnected && b.gamepadButton >= 0 && b.gamepadButton <= GLFW_GAMEPAD_BUTTON_LAST) {
                if (gpState.buttons[b.gamepadButton] == GLFW_PRESS) nowDown = true;
            }
            axisVal = nowDown ? 1.0f : 0.0f;
        } else {
            // Axis1D: primaryKey = +1, secondaryKey = -1, plus analog gamepad axis with smooth deadzone
            if (window) {
                if (b.primaryKey >= 0 && glfwGetKey(window, b.primaryKey) == GLFW_PRESS)     axisVal += 1.0f;
                if (b.secondaryKey >= 0 && glfwGetKey(window, b.secondaryKey) == GLFW_PRESS) axisVal -= 1.0f;
            }
            if (m_gamepadConnected && b.gamepadAxis >= 0 && b.gamepadAxis <= GLFW_GAMEPAD_AXIS_LAST) {
                float raw = gpState.axes[b.gamepadAxis];
                if (b.invertGamepadAxis) raw = -raw;
                float gpVal = ApplyDeadzone(raw, b.deadzone);
                if (std::abs(gpVal) > std::abs(axisVal)) {
                    axisVal = gpVal;
                }
            }
            axisVal = std::clamp(axisVal, -1.0f, 1.0f);
            nowDown = (std::abs(axisVal) > 0.01f);
        }

        st.isDown               = nowDown;
        st.wasPressedThisFrame  = (nowDown && !st.wasDown);
        st.wasReleasedThisFrame = (!nowDown && st.wasDown);
        st.axisValue            = axisVal;

        if (st.wasPressedThisFrame && b.bufferWindowSec > 0.0f) {
            st.bufferRemainingSec = b.bufferWindowSec;
        }
    }
    // [FIX-98] Advance smooth XInput dual-motor rumble decay
    Cogent::Platform::PlatformServices::UpdateGamepadRumble(deltaTime);
}

bool InputActionSystem::setGamepadRumble(float lowFreq01, float highFreq01, float durationSec, uint32_t userIndex) {
    return Cogent::Platform::PlatformServices::SetGamepadRumble(userIndex, lowFreq01, highFreq01, durationSec);
}

void InputActionSystem::stopGamepadRumble(uint32_t userIndex) {
    Cogent::Platform::PlatformServices::StopGamepadRumble(userIndex);
}

void InputActionSystem::injectSyntheticPress(const std::string& actionName) {
    int idx = findIndex(actionName);
    if (idx < 0) return;
    auto& st = m_states[idx];
    const auto& b = m_bindings[idx];
    st.wasDown              = false;
    st.isDown               = true;
    st.wasPressedThisFrame  = true;
    st.wasReleasedThisFrame = false;
    st.axisValue            = 1.0f;
    if (b.bufferWindowSec > 0.0f) {
        st.bufferRemainingSec = b.bufferWindowSec;
    }
}

void InputActionSystem::injectSyntheticAxis(const std::string& actionName, float value) {
    int idx = findIndex(actionName);
    if (idx < 0) return;
    const auto& b = m_bindings[idx];
    float v = ApplyDeadzone(value, b.deadzone);
    m_states[idx].axisValue = std::clamp(v, -1.0f, 1.0f);
    m_states[idx].isDown    = (std::abs(v) > 0.01f);
}

bool InputActionSystem::isDown(const std::string& actionName) const {
    int idx = findIndex(actionName);
    return (idx >= 0) ? m_states[idx].isDown : false;
}

bool InputActionSystem::wasPressed(const std::string& actionName) const {
    int idx = findIndex(actionName);
    return (idx >= 0) ? m_states[idx].wasPressedThisFrame : false;
}

bool InputActionSystem::wasReleased(const std::string& actionName) const {
    int idx = findIndex(actionName);
    return (idx >= 0) ? m_states[idx].wasReleasedThisFrame : false;
}

bool InputActionSystem::consumeBuffered(const std::string& actionName) {
    int idx = findIndex(actionName);
    if (idx < 0) return false;
    auto& st = m_states[idx];
    if (st.bufferRemainingSec > 0.0f || st.wasPressedThisFrame) {
        // [OLD CODE] st.bufferRemainingSec = 0.0f; (left wasPressedThisFrame=true, allowing same-frame double-consume!)
        st.bufferRemainingSec  = 0.0f;
        st.wasPressedThisFrame = false;
        return true;
    }
    return false;
}

float InputActionSystem::getAxis(const std::string& actionName) const {
    int idx = findIndex(actionName);
    return (idx >= 0) ? m_states[idx].axisValue : 0.0f;
}

float InputActionSystem::getBufferRemaining(const std::string& actionName) const {
    int idx = findIndex(actionName);
    return (idx >= 0) ? m_states[idx].bufferRemainingSec : 0.0f;
}

const InputActionState* InputActionSystem::getState(const std::string& actionName) const {
    int idx = findIndex(actionName);
    return (idx >= 0) ? &m_states[idx] : nullptr;
}

bool InputActionSystem::rebindPrimaryKey(const std::string& actionName, int glfwKey) {
    int idx = findIndex(actionName);
    if (idx < 0) return false;
    m_bindings[idx].primaryKey = glfwKey;
    return true;
}

bool InputActionSystem::rebindSecondaryKey(const std::string& actionName, int glfwKey) {
    int idx = findIndex(actionName);
    if (idx < 0) return false;
    m_bindings[idx].secondaryKey = glfwKey;
    return true;
}

bool InputActionSystem::rebindMouseButton(const std::string& actionName, int mouseBtn) {
    int idx = findIndex(actionName);
    if (idx < 0) return false;
    m_bindings[idx].mouseButton = mouseBtn;
    return true;
}

bool InputActionSystem::rebindGamepadButton(const std::string& actionName, int gpBtn) {
    int idx = findIndex(actionName);
    if (idx < 0) return false;
    m_bindings[idx].gamepadButton = gpBtn;
    return true;
}

bool InputActionSystem::setDeadzone(const std::string& actionName, float deadzone) {
    int idx = findIndex(actionName);
    if (idx < 0) return false;
    m_bindings[idx].deadzone = std::clamp(deadzone, 0.0f, 0.9f);
    return true;
}

bool InputActionSystem::setBufferWindow(const std::string& actionName, float seconds) {
    int idx = findIndex(actionName);
    if (idx < 0) return false;
    m_bindings[idx].bufferWindowSec = std::clamp(seconds, 0.0f, 0.5f);
    return true;
}

bool InputActionSystem::saveToJson(const std::string& filepath) const {
    try {
        std::filesystem::path p(filepath);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
    } catch (...) {}

    std::ofstream out(filepath, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        LOG_ERROR("InputActionSystem: Failed to save JSON bindings to " + filepath);
        return false;
    }

    out << std::fixed << std::setprecision(4);
    out << "{\n";
    out << "  \"version\": 1,\n";
    out << "  \"actions\": [\n";
    for (size_t i = 0; i < m_bindings.size(); ++i) {
        const auto& b = m_bindings[i];
        out << "    {\n";
        out << "      \"name\": \"" << b.name << "\",\n";
        out << "      \"type\": " << static_cast<int>(b.type) << ",\n";
        out << "      \"primaryKey\": " << b.primaryKey << ",\n";
        out << "      \"secondaryKey\": " << b.secondaryKey << ",\n";
        out << "      \"mouseButton\": " << b.mouseButton << ",\n";
        out << "      \"gamepadButton\": " << b.gamepadButton << ",\n";
        out << "      \"gamepadAxis\": " << b.gamepadAxis << ",\n";
        out << "      \"invertGamepadAxis\": " << (b.invertGamepadAxis ? "true" : "false") << ",\n";
        out << "      \"deadzone\": " << b.deadzone << ",\n";
        out << "      \"bufferWindowSec\": " << b.bufferWindowSec << "\n";
        out << "    }" << ((i + 1 < m_bindings.size()) ? "," : "") << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    out.close();
    return true;
}

namespace {

bool ExtractJsonString(const std::string& obj, const std::string& key, std::string& outVal) {
    std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return false;
    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    size_t q0 = obj.find('"', pos + 1);
    if (q0 == std::string::npos) return false;
    size_t q1 = obj.find('"', q0 + 1);
    if (q1 == std::string::npos) return false;
    outVal = obj.substr(q0 + 1, q1 - q0 - 1);
    return true;
}

bool ExtractJsonNumber(const std::string& obj, const std::string& key, double& outVal) {
    std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return false;
    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t')) ++pos;
    try {
        size_t consumed = 0;
        outVal = std::stod(obj.substr(pos), &consumed);
        return consumed > 0;
    } catch (...) {
        return false;
    }
}

bool ExtractJsonBool(const std::string& obj, const std::string& key, bool& outVal) {
    std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return false;
    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t')) ++pos;
    if (obj.compare(pos, 4, "true") == 0)  { outVal = true;  return true; }
    if (obj.compare(pos, 5, "false") == 0) { outVal = false; return true; }
    return false;
}

} // namespace

bool InputActionSystem::loadFromJson(const std::string& filepath) {
    std::ifstream in(filepath);
    if (!in.is_open()) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    std::string content = ss.str();

    size_t arrPos = content.find("\"actions\"");
    if (arrPos == std::string::npos) return false;
    size_t openBrk = content.find('[', arrPos);
    size_t closeBrk = content.rfind(']');
    if (openBrk == std::string::npos || closeBrk == std::string::npos || closeBrk <= openBrk) return false;

    std::vector<InputActionBinding> parsed;
    size_t cursor = openBrk + 1;
    while (cursor < closeBrk) {
        size_t oStart = content.find('{', cursor);
        if (oStart == std::string::npos || oStart >= closeBrk) break;
        size_t oEnd = content.find('}', oStart);
        if (oEnd == std::string::npos || oEnd > closeBrk) break;

        std::string block = content.substr(oStart, oEnd - oStart + 1);
        InputActionBinding b{};
        double num = 0.0;
        bool bv = false;
        if (ExtractJsonString(block, "name", b.name) && !b.name.empty()) {
            if (ExtractJsonNumber(block, "type", num))              b.type = (static_cast<int>(num) == 1) ? InputActionType::Axis1D : InputActionType::Button;
            if (ExtractJsonNumber(block, "primaryKey", num))        b.primaryKey = static_cast<int>(num);
            if (ExtractJsonNumber(block, "secondaryKey", num))      b.secondaryKey = static_cast<int>(num);
            if (ExtractJsonNumber(block, "mouseButton", num))       b.mouseButton = static_cast<int>(num);
            if (ExtractJsonNumber(block, "gamepadButton", num))     b.gamepadButton = static_cast<int>(num);
            if (ExtractJsonNumber(block, "gamepadAxis", num))       b.gamepadAxis = static_cast<int>(num);
            if (ExtractJsonBool(block, "invertGamepadAxis", bv))    b.invertGamepadAxis = bv;
            if (ExtractJsonNumber(block, "deadzone", num))          b.deadzone = std::clamp(static_cast<float>(num), 0.0f, 0.9f);
            if (ExtractJsonNumber(block, "bufferWindowSec", num))   b.bufferWindowSec = std::clamp(static_cast<float>(num), 0.0f, 0.5f);
            parsed.push_back(b);
        }
        cursor = oEnd + 1;
    }

    if (parsed.empty()) return false;
    m_bindings.clear();
    m_states.clear();
    m_nameToIndex.clear();
    for (const auto& b : parsed) {
        registerAction(b);
    }
    return true;
}

std::string InputActionSystem::KeyCodeName(int glfwKey) {
    if (glfwKey < 0) return "None";
    if (glfwKey >= GLFW_KEY_A && glfwKey <= GLFW_KEY_Z) return std::string(1, static_cast<char>('A' + (glfwKey - GLFW_KEY_A)));
    if (glfwKey >= GLFW_KEY_0 && glfwKey <= GLFW_KEY_9) return std::string(1, static_cast<char>('0' + (glfwKey - GLFW_KEY_0)));
    if (glfwKey >= GLFW_KEY_F1 && glfwKey <= GLFW_KEY_F12) return "F" + std::to_string(1 + (glfwKey - GLFW_KEY_F1));
    switch (glfwKey) {
        case GLFW_KEY_SPACE:         return "Space";
        case GLFW_KEY_ESCAPE:        return "Esc";
        case GLFW_KEY_ENTER:         return "Enter";
        case GLFW_KEY_TAB:           return "Tab";
        case GLFW_KEY_BACKSPACE:     return "Backspace";
        case GLFW_KEY_LEFT_SHIFT:    return "L-Shift";
        case GLFW_KEY_RIGHT_SHIFT:   return "R-Shift";
        case GLFW_KEY_LEFT_CONTROL:  return "L-Ctrl";
        case GLFW_KEY_RIGHT_CONTROL: return "R-Ctrl";
        case GLFW_KEY_LEFT_ALT:      return "L-Alt";
        case GLFW_KEY_RIGHT_ALT:     return "R-Alt";
        case GLFW_KEY_UP:            return "Up";
        case GLFW_KEY_DOWN:          return "Down";
        case GLFW_KEY_LEFT:          return "Left";
        case GLFW_KEY_RIGHT:         return "Right";
        default:                     return "Key#" + std::to_string(glfwKey);
    }
}

std::string InputActionSystem::MouseButtonName(int mouseBtn) {
    switch (mouseBtn) {
        case GLFW_MOUSE_BUTTON_LEFT:   return "LMB";
        case GLFW_MOUSE_BUTTON_RIGHT:  return "RMB";
        case GLFW_MOUSE_BUTTON_MIDDLE: return "MMB";
        case 3:                        return "Mouse4";
        case 4:                        return "Mouse5";
        default:                       return "None";
    }
}

std::string InputActionSystem::GamepadButtonName(int gpBtn) {
    switch (gpBtn) {
        case GLFW_GAMEPAD_BUTTON_A:            return "GP: A / Cross";
        case GLFW_GAMEPAD_BUTTON_B:            return "GP: B / Circle";
        case GLFW_GAMEPAD_BUTTON_X:            return "GP: X / Square";
        case GLFW_GAMEPAD_BUTTON_Y:            return "GP: Y / Triangle";
        case GLFW_GAMEPAD_BUTTON_LEFT_BUMPER:  return "GP: LB / L1";
        case GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER: return "GP: RB / R1";
        case GLFW_GAMEPAD_BUTTON_BACK:         return "GP: Back";
        case GLFW_GAMEPAD_BUTTON_START:        return "GP: Start";
        case GLFW_GAMEPAD_BUTTON_LEFT_THUMB:   return "GP: L3";
        case GLFW_GAMEPAD_BUTTON_RIGHT_THUMB:  return "GP: R3";
        default:                               return "None";
    }
}

std::string InputActionSystem::GamepadAxisName(int gpAxis) {
    switch (gpAxis) {
        case GLFW_GAMEPAD_AXIS_LEFT_X:        return "Left Stick X";
        case GLFW_GAMEPAD_AXIS_LEFT_Y:        return "Left Stick Y";
        case GLFW_GAMEPAD_AXIS_RIGHT_X:       return "Right Stick X";
        case GLFW_GAMEPAD_AXIS_RIGHT_Y:       return "Right Stick Y";
        case GLFW_GAMEPAD_AXIS_LEFT_TRIGGER:  return "Left Trigger";
        case GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER: return "Right Trigger";
        default:                              return "None";
    }
}

} // namespace Cogent::Core
