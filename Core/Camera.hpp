#pragma once

#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <GLFW/glfw3.h>
#include <algorithm>

class Camera {
public:
    glm::vec3 position;
    glm::vec3 front;
    glm::vec3 up;
    glm::vec3 right;
    glm::vec3 worldUp;

    // Euler Angles
    float yaw;
    float pitch;

    // Camera options
    float movementSpeed;
    float mouseSensitivity;
    float fovDegrees = 45.0f;
    bool invertMouseY = false;
    
    // 2D Options
    bool isOrthographic;
    float orthographicSize;
    // [FIX-81] 2D Pixel-Perfect Sub-Pixel Snapping (p_snap = round(p * PPU) / PPU)
    bool pixelPerfectSnap = false;
    float pixelsPerUnit   = 16.0f;

    // [OLD BUG] Started at (0,5,5) looking -Y (so +X pointed LEFT!) with sluggish movementSpeed=2.5f:
    // Camera(glm::vec3 startPosition = glm::vec3(0.0f, 5.0f, 5.0f)) {
    //     position = startPosition;
    //     worldUp = glm::vec3(0.0f, 0.0f, 1.0f); // Z is Up in Vulkan (custom coordinate)
    //     yaw = -90.0f;
    //     pitch = -45.0f;
    //     movementSpeed = 2.5f;
    //     mouseSensitivity = 0.1f;
    //     isOrthographic = false;
    //     orthographicSize = 10.0f;
    //     updateCameraVectors();
    // }
    Camera(glm::vec3 startPosition = glm::vec3(0.0f, -6.5f, 3.8f)) {
        position = startPosition;
        worldUp = glm::vec3(0.0f, 0.0f, 1.0f); // Z is Up in Vulkan (custom coordinate)
        yaw = 90.0f;   // Look along +Y so +X is Right, +Y is Forward, +Z is Up
        pitch = -26.0f;
        movementSpeed = 6.0f;
        mouseSensitivity = 0.18f;
        isOrthographic = false;
        orthographicSize = 10.0f;
        updateCameraVectors();
    }

    glm::mat4 getViewMatrix() {
        /* [OLD CODE - Raw unsnapped camera position caused sub-pixel shimmer on 2D pixel-art sprites]
        return glm::lookAt(position, position + front, up);
        */
        glm::vec3 eye = position;
        if (pixelPerfectSnap && pixelsPerUnit > 0.5f) {
            eye.x = std::round(eye.x * pixelsPerUnit) / pixelsPerUnit;
            eye.z = std::round(eye.z * pixelsPerUnit) / pixelsPerUnit;
        }
        return glm::lookAt(eye, eye + front, up);
    }

    glm::mat4 getProjectionMatrix(float aspectRatio = 1.777f) {
        glm::mat4 proj;
        if (isOrthographic) {
            float halfWidth = orthographicSize * aspectRatio;
            float halfHeight = orthographicSize;
            proj = glm::ortho(-halfWidth, halfWidth, -halfHeight, halfHeight, -100.0f, 100.0f);
        } else {
            // [OLD BUG] Hardcoded 45 deg FOV; now driven live by EngineSettings::cameraFov:
            // proj = glm::perspective(glm::radians(45.0f), aspectRatio, 0.1f, 100.0f);
            proj = glm::perspective(glm::radians(fovDegrees), aspectRatio, 0.1f, 100.0f);
        }
        proj[1][1] *= -1;
        return proj;
    }
    
    void set2DMode() {
        isOrthographic = true;
        // [OLD BUG] yaw = -90 gave sin(-90) = -1 -> camera at (0,-20,0) looked along -Y AWAY from origin!
        // yaw = -90.0f;
        yaw = 90.0f;
        pitch = 0.0f; // Look straight along +Y toward origin
        position = glm::vec3(0.0f, -20.0f, 0.0f);
        updateCameraVectors();
    }

    void processKeyboard(GLFWwindow* window, float deltaTime) {
        // [OLD BUG] Did not support Arrow keys, Q/E vertical fly, or Shift sprint:
        // float velocity = movementSpeed * deltaTime;
        // if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS)
        //     position += front * velocity;
        // if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS)
        //     position -= front * velocity;
        // if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS)
        //     position -= right * velocity;
        // if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS)
        //     position += right * velocity;
        // if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS)
        //     position += worldUp * velocity;
        // if (glfwGetKey(window, GLFW_KEY_Z) == GLFW_PRESS)
        //     position -= worldUp * velocity;

        // Ignore movement when Ctrl is held (so Ctrl+S/Ctrl+D/Ctrl+Z editor shortcuts don't nudge the camera)
        if (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
            glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS) {
            return;
        }

        float speedMult = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                           glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS) ? 2.5f : 1.0f;
        float velocity = movementSpeed * speedMult * deltaTime;

        // Forward / Backward (W/S or Up/Down arrows)
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS)
            position += front * velocity;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_DOWN) == GLFW_PRESS)
            position -= front * velocity;

        // Strafe Left / Right (A/D or Left/Right arrows)
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS)
            position -= right * velocity;
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS)
            position += right * velocity;

        // Fly Up / Down (E/Space = Up, Q/C/Z = Down)
        if (glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS)
            position += worldUp * velocity;
        if (glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_C) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_Z) == GLFW_PRESS)
            position -= worldUp * velocity;
    }

    void processPan(float xoffset, float yoffset) {
        float panSpeed = 0.01f;
        position -= right * (xoffset * panSpeed);
        position += up * (yoffset * panSpeed);
    }

    void processScroll(float yoffset) {
        if (isOrthographic) {
            orthographicSize = std::max(0.5f, orthographicSize - yoffset * 0.8f);
        } else {
            position += front * (yoffset * 0.8f);
        }
    }

    void processMouseMovement(float xoffset, float yoffset) {
        xoffset *= mouseSensitivity;
        yoffset *= mouseSensitivity;

        // [OLD BUG] In right-handed Z-up (x=cos(yaw), y=sin(yaw)), yaw += xoffset turned LEFT when moving mouse RIGHT:
        // yaw   += xoffset;
        yaw   -= xoffset;
        pitch += invertMouseY ? -yoffset : yoffset;

        // Constraint agar tidak leher patah
        if (pitch > 89.0f) pitch = 89.0f;
        if (pitch < -89.0f) pitch = -89.0f;

        updateCameraVectors();
    }

    // [New] Focus on a specific point
    void Focus(const glm::vec3& targetPosition, float distance = 5.0f) {
        position = targetPosition - (front * distance);
    }

private:
    void updateCameraVectors() {
        // Hitung vektor depan baru
        glm::vec3 newFront;
        newFront.x = cos(glm::radians(yaw)) * cos(glm::radians(pitch));
        newFront.y = sin(glm::radians(yaw)) * cos(glm::radians(pitch));
        newFront.z = sin(glm::radians(pitch));
        front = glm::normalize(newFront);

        // Hitung Right dan Up vector
        right = glm::normalize(glm::cross(front, worldUp));  
        up    = glm::normalize(glm::cross(right, front));
    }
};