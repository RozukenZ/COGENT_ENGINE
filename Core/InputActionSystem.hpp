#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <string>
#include <vector>
#include <cstdint>
#include <unordered_map>

struct GLFWwindow;

namespace Cogent::Core {

// ============================================================================
// [FIX-62] ENHANCED INPUT ACTION SYSTEM
// Multi-binding Keyboard + Mouse + GLFW Gamepad (XInput)
// Radial/Axial Deadzone + Input Buffering (120ms default) + Runtime JSON Rebind
// ============================================================================

enum class InputActionType : uint8_t {
    Button = 0,
    Axis1D = 1
};

struct InputActionBinding {
    std::string     name;
    InputActionType type              = InputActionType::Button;
    int             primaryKey        = -1;    // GLFW_KEY_* (Positive key for Axis1D)
    int             secondaryKey      = -1;    // Alternate key for Button, Negative key for Axis1D
    int             mouseButton       = -1;    // GLFW_MOUSE_BUTTON_* (-1 = unbound)
    int             gamepadButton     = -1;    // GLFW_GAMEPAD_BUTTON_* (-1 = unbound)
    int             gamepadAxis       = -1;    // GLFW_GAMEPAD_AXIS_* (-1 = unbound)
    bool            invertGamepadAxis = false;
    float           deadzone          = 0.18f; // Smooth rescaled deadzone for analog sticks
    float           bufferWindowSec   = 0.120f;// 120 ms input buffer window (Jump/Attack/Interact)
};

struct InputActionState {
    bool  isDown                = false;
    bool  wasDown               = false;
    bool  wasPressedThisFrame   = false;
    bool  wasReleasedThisFrame  = false;
    float axisValue             = 0.0f;
    float bufferRemainingSec    = 0.0f;
};

class InputActionSystem {
public:
    InputActionSystem();

    // Reset to industry-standard default bindings (MoveX, MoveY, Jump, Attack, Interact, Sprint, Crouch, Pause)
    void resetToDefaults();

    // Register or overwrite an action binding
    void registerAction(const InputActionBinding& binding);

    // Poll Keyboard + Mouse + Connected Gamepad (GLFW_JOYSTICK_1..15) and advance input buffer timers
    void tick(float deltaTime, GLFWwindow* window);

    // Deterministic synthetic input injection (for automated testing, AI control, or replay)
    void injectSyntheticPress(const std::string& actionName);
    void injectSyntheticAxis(const std::string& actionName, float value);

    // Query API (used by Gameplay, C++, Blueprints & Luau)
    bool  isDown(const std::string& actionName) const;
    bool  wasPressed(const std::string& actionName) const;
    bool  wasReleased(const std::string& actionName) const;
    bool  consumeBuffered(const std::string& actionName);
    float getAxis(const std::string& actionName) const;
    float getBufferRemaining(const std::string& actionName) const;

    // Runtime Rebinding API
    bool rebindPrimaryKey(const std::string& actionName, int glfwKey);
    bool rebindSecondaryKey(const std::string& actionName, int glfwKey);
    bool rebindMouseButton(const std::string& actionName, int mouseBtn);
    bool rebindGamepadButton(const std::string& actionName, int gpBtn);
    bool setDeadzone(const std::string& actionName, float deadzone);
    bool setBufferWindow(const std::string& actionName, float seconds);

    // JSON Persistence (zero external dependencies)
    bool saveToJson(const std::string& filepath) const;
    bool loadFromJson(const std::string& filepath);

    // Smooth rescaled deadzone helper: |v| <= dz -> 0, otherwise rescaled to [0..1]
    static float ApplyDeadzone(float rawValue, float deadzone);

    // Human-readable key/button names for Settings UI
    static std::string KeyCodeName(int glfwKey);
    static std::string MouseButtonName(int mouseBtn);
    static std::string GamepadButtonName(int gpBtn);
    static std::string GamepadAxisName(int gpAxis);

    // Accessors for Editor Settings UI
    std::vector<InputActionBinding>&       getBindings()       { return m_bindings; }
    const std::vector<InputActionBinding>& getBindings() const { return m_bindings; }
    const InputActionState*                getState(const std::string& actionName) const;
    bool                                   isGamepadConnected() const { return m_gamepadConnected; }
    const std::string&                     getConnectedGamepadName() const { return m_gamepadName; }

    // [FIX-98] XInput Dual-Motor Gamepad Haptics (safe no-crash even when no gamepad connected)
    bool setGamepadRumble(float lowFreq01, float highFreq01, float durationSec = 0.35f, uint32_t userIndex = 0);
    void stopGamepadRumble(uint32_t userIndex = 0);

private:
    int findIndex(const std::string& name) const;

    std::vector<InputActionBinding>        m_bindings;
    std::vector<InputActionState>          m_states;
    std::unordered_map<std::string, int>   m_nameToIndex;
    bool                                   m_gamepadConnected = false;
    std::string                            m_gamepadName      = "None";
};

} // namespace Cogent::Core
