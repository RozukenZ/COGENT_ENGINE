#pragma once

#include <string>
#include <vector>
#include <array>
#include "NodeCanvas.hpp"

namespace Cogent::Editor::UI {

enum class NodeHeaderKind : int {
    EVENT    = 0,
    FLOW     = 1,
    MATH     = 2,
    ACTION   = 3,
    PHYSICS  = 4,
    VARIABLE = 5
};

struct PinTemplateSpec {
    std::string name;
    PinType     type = PinType::INPUT;
    DataType    dataType = DataType::EXEC;
    float       defaultFloat = 0.0f;
    std::array<float, 3> defaultVec3 = { 0.0f, 0.0f, 0.0f };
    bool        defaultBool = false;
    std::string defaultString;
};

struct BlueprintNodeTemplate {
    std::string                  typeId;
    std::string                  title;
    std::string                  category;
    std::string                  description;
    NodeHeaderKind               headerKind = NodeHeaderKind::ACTION;
    std::vector<PinTemplateSpec> pins;
};

class BlueprintRegistry {
public:
    static const std::vector<BlueprintNodeTemplate>& GetAllTemplates() {
        static const std::vector<BlueprintNodeTemplate> sTemplates = BuildCatalog();
        return sTemplates;
    }

    static const BlueprintNodeTemplate* FindByTypeId(const std::string& typeId) {
        for (const auto& t : GetAllTemplates()) {
            if (t.typeId == typeId) return &t;
        }
        return nullptr;
    }

    static const std::vector<std::string>& GetCategories() {
        static const std::vector<std::string> sCats = {
            "Events",
            "Flow Control",
            "Math",
            "Transform & Scene",
            "Physics (Jolt)",
            "Audio / VFX / Debug",
            "Variables"
        };
        return sCats;
    }

private:
    static PinTemplateSpec InExec(const char* name = "Exec") {
        return { name, PinType::INPUT, DataType::EXEC, 0.0f, {0,0,0}, false, "" };
    }
    static PinTemplateSpec OutExec(const char* name = "Exec") {
        return { name, PinType::OUTPUT, DataType::EXEC, 0.0f, {0,0,0}, false, "" };
    }
    static PinTemplateSpec InFloat(const char* name, float def = 0.0f) {
        return { name, PinType::INPUT, DataType::FLOAT, def, {0,0,0}, false, "" };
    }
    static PinTemplateSpec OutFloat(const char* name) {
        return { name, PinType::OUTPUT, DataType::FLOAT, 0.0f, {0,0,0}, false, "" };
    }
    static PinTemplateSpec InVec3(const char* name, float x = 0.0f, float y = 0.0f, float z = 0.0f) {
        return { name, PinType::INPUT, DataType::VECTOR3, 0.0f, {x, y, z}, false, "" };
    }
    static PinTemplateSpec OutVec3(const char* name) {
        return { name, PinType::OUTPUT, DataType::VECTOR3, 0.0f, {0,0,0}, false, "" };
    }
    static PinTemplateSpec InBool(const char* name, bool def = false) {
        return { name, PinType::INPUT, DataType::BOOL, 0.0f, {0,0,0}, def, "" };
    }
    static PinTemplateSpec OutBool(const char* name) {
        return { name, PinType::OUTPUT, DataType::BOOL, 0.0f, {0,0,0}, false, "" };
    }
    static PinTemplateSpec InStr(const char* name, const char* def = "") {
        return { name, PinType::INPUT, DataType::STRING, 0.0f, {0,0,0}, false, def };
    }
    static PinTemplateSpec OutStr(const char* name) {
        return { name, PinType::OUTPUT, DataType::STRING, 0.0f, {0,0,0}, false, "" };
    }
    static PinTemplateSpec InObj(const char* name) {
        return { name, PinType::INPUT, DataType::OBJECT, 0.0f, {0,0,0}, false, "" };
    }
    static PinTemplateSpec OutObj(const char* name) {
        return { name, PinType::OUTPUT, DataType::OBJECT, 0.0f, {0,0,0}, false, "" };
    }

    static std::vector<BlueprintNodeTemplate> BuildCatalog() {
        return {
            // ======================== EVENTS (5) ========================
            { "event.begin_play", "Event BeginPlay", "Events",
              "Fires once when Play Mode starts.", NodeHeaderKind::EVENT,
              { OutExec("Exec") } },
            { "event.tick", "Event Tick", "Events",
              "Fires every frame during Play Mode.", NodeHeaderKind::EVENT,
              { OutExec("Exec"), OutFloat("DeltaTime"), OutFloat("Time") } },
            { "event.key_pressed", "On Key Pressed", "Events",
              "Fires when specified keyboard key (e.g. SPACE, W, E) is pressed.", NodeHeaderKind::EVENT,
              { InStr("Key", "SPACE"), OutExec("Pressed"), OutBool("IsDown") } },
            { "event.collision", "On Collision", "Events",
              "Fires when Jolt Physics detects a contact on this actor.", NodeHeaderKind::EVENT,
              { OutExec("Exec"), OutObj("Other"), OutVec3("Point"), OutFloat("Impact") } },
            { "event.trigger_enter", "On Trigger Enter", "Events",
              "Fires when another body enters a Sensor/Trigger collider.", NodeHeaderKind::EVENT,
              { OutExec("Exec"), OutObj("Other") } },

            // ======================== FLOW CONTROL (5) ========================
            { "flow.branch", "Branch", "Flow Control",
              "Executes True or False path based on Condition.", NodeHeaderKind::FLOW,
              { InExec("Exec"), InBool("Condition", true), OutExec("True"), OutExec("False") } },
            { "flow.sequence", "Sequence", "Flow Control",
              "Runs Then 0 followed immediately by Then 1.", NodeHeaderKind::FLOW,
              { InExec("Exec"), OutExec("Then 0"), OutExec("Then 1") } },
            { "flow.for_loop", "For Loop", "Flow Control",
              "Loops from First to Last inclusive.", NodeHeaderKind::FLOW,
              { InExec("Exec"), InFloat("First", 0.0f), InFloat("Last", 3.0f), OutExec("Loop Body"), OutFloat("Index"), OutExec("Completed") } },
            { "flow.delay", "Delay", "Flow Control",
              "Waits Duration seconds before continuing execution.", NodeHeaderKind::FLOW,
              { InExec("Exec"), InFloat("Duration", 1.0f), OutExec("Completed") } },
            { "flow.do_once", "Do Once", "Flow Control",
              "Allows execution to pass through only a single time.", NodeHeaderKind::FLOW,
              { InExec("Exec"), InExec("Reset"), OutExec("Completed") } },

            // ======================== MATH (13) ========================
            { "math.add", "Add (Float)", "Math", "Returns A + B.", NodeHeaderKind::MATH,
              { InFloat("A", 1.0f), InFloat("B", 1.0f), OutFloat("Result") } },
            { "math.sub", "Subtract (Float)", "Math", "Returns A - B.", NodeHeaderKind::MATH,
              { InFloat("A", 1.0f), InFloat("B", 0.5f), OutFloat("Result") } },
            { "math.mul", "Multiply (Float)", "Math", "Returns A * B.", NodeHeaderKind::MATH,
              { InFloat("A", 1.0f), InFloat("B", 2.0f), OutFloat("Result") } },
            { "math.div", "Divide (Float)", "Math", "Returns A / B (safe zero guard).", NodeHeaderKind::MATH,
              { InFloat("A", 1.0f), InFloat("B", 2.0f), OutFloat("Result") } },
            { "math.lerp", "Lerp (Float)", "Math", "Linearly interpolates A to B by Alpha.", NodeHeaderKind::MATH,
              { InFloat("A", 0.0f), InFloat("B", 1.0f), InFloat("Alpha", 0.5f), OutFloat("Result") } },
            { "math.clamp", "Clamp (Float)", "Math", "Clamps Value between Min and Max.", NodeHeaderKind::MATH,
              { InFloat("Value", 0.5f), InFloat("Min", 0.0f), InFloat("Max", 1.0f), OutFloat("Result") } },
            { "math.sin", "Sin", "Math", "Returns sin(AngleRadians).", NodeHeaderKind::MATH,
              { InFloat("Radians", 0.0f), OutFloat("Result") } },
            { "math.cos", "Cos", "Math", "Returns cos(AngleRadians).", NodeHeaderKind::MATH,
              { InFloat("Radians", 0.0f), OutFloat("Result") } },
            { "math.make_vec3", "Make Vec3", "Math", "Constructs a Vector3 from X, Y, Z.", NodeHeaderKind::MATH,
              { InFloat("X", 0.0f), InFloat("Y", 0.0f), InFloat("Z", 0.0f), OutVec3("Vec") } },
            { "math.break_vec3", "Break Vec3", "Math", "Splits a Vector3 into X, Y, Z.", NodeHeaderKind::MATH,
              { InVec3("Vec", 0.0f, 0.0f, 0.0f), OutFloat("X"), OutFloat("Y"), OutFloat("Z") } },
            { "math.vec3_add", "Vec3 Add", "Math", "Returns A + B vector sum.", NodeHeaderKind::MATH,
              { InVec3("A", 0.0f, 0.0f, 0.0f), InVec3("B", 0.0f, 0.0f, 1.0f), OutVec3("Result") } },
            { "math.vec3_dist", "Vector Distance", "Math", "Euclidean distance between A and B.", NodeHeaderKind::MATH,
              { InVec3("A", 0.0f, 0.0f, 0.0f), InVec3("B", 1.0f, 0.0f, 0.0f), OutFloat("Distance") } },
            { "math.compare", "Compare (A > B)", "Math", "Returns true when A > B, plus Equal flag.", NodeHeaderKind::MATH,
              { InFloat("A", 1.0f), InFloat("B", 0.0f), OutBool("Greater"), OutBool("Equal") } },

            // ======================== TRANSFORM & SCENE (8) ========================
            { "transform.get_pos", "Get Position", "Transform & Scene", "Reads current actor world position.", NodeHeaderKind::ACTION,
              { OutVec3("Position") } },
            { "transform.set_pos", "Set Position", "Transform & Scene", "Sets actor world position directly.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InVec3("Position", 0.0f, 0.0f, 1.0f), OutExec("Exec") } },
            { "transform.add_offset", "Add Offset", "Transform & Scene", "Translates actor by Delta (meters).", NodeHeaderKind::ACTION,
              { InExec("Exec"), InVec3("Delta", 0.0f, 0.0f, 0.05f), OutExec("Exec") } },
            { "transform.rotate", "Rotate Actor", "Transform & Scene", "Rotates actor by Euler degrees (X, Y, Z).", NodeHeaderKind::ACTION,
              { InExec("Exec"), InVec3("EulerDeg", 0.0f, 0.0f, 45.0f), InFloat("Scale", 1.0f), OutExec("Exec") } },
            { "transform.set_scale", "Set Scale", "Transform & Scene", "Sets uniform/non-uniform actor scale.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InVec3("Scale", 1.0f, 1.0f, 1.0f), OutExec("Exec") } },
            { "transform.look_at", "Look At", "Transform & Scene", "Orients actor toward Target world position.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InVec3("Target", 0.0f, 0.0f, 0.0f), OutExec("Exec") } },
            { "scene.set_color", "Set Color", "Transform & Scene", "Changes actor PBR Albedo RGB color.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InVec3("RGB", 0.85f, 0.68f, 0.22f), OutExec("Exec") } },
            { "scene.spawn_actor", "Spawn Actor", "Transform & Scene", "Spawns a primitive actor at Location.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InStr("Mesh", "Cube"), InVec3("Location", 0.0f, 0.0f, 2.0f), OutExec("Exec") } },

            // ======================== PHYSICS (JOLT) (4) ========================
            { "physics.add_impulse", "Add Impulse", "Physics (Jolt)", "Applies instantaneous Jolt Physics impulse.", NodeHeaderKind::PHYSICS,
              { InExec("Exec"), InVec3("Impulse", 0.0f, 0.0f, 8.0f), OutExec("Exec") } },
            { "physics.add_force", "Add Force", "Physics (Jolt)", "Applies continuous Jolt Physics force (Newtons).", NodeHeaderKind::PHYSICS,
              { InExec("Exec"), InVec3("Force", 0.0f, 0.0f, 20.0f), OutExec("Exec") } },
            { "physics.set_velocity", "Set Velocity", "Physics (Jolt)", "Sets Jolt linear velocity directly (m/s).", NodeHeaderKind::PHYSICS,
              { InExec("Exec"), InVec3("Velocity", 0.0f, 0.0f, 5.0f), OutExec("Exec") } },
            { "physics.raycast", "Physics Raycast", "Physics (Jolt)", "Casts a Jolt ray and outputs Hit info.", NodeHeaderKind::PHYSICS,
              { InExec("Exec"), InVec3("Origin", 0.0f, 0.0f, 2.0f), InVec3("Direction", 0.0f, 0.0f, -1.0f), InFloat("MaxDist", 25.0f),
                OutExec("Hit"), OutExec("Miss"), OutVec3("HitPoint"), OutFloat("Distance") } },

            // ======================== AUDIO / VFX / DEBUG (4) ========================
            { "debug.print", "Print Console", "Audio / VFX / Debug", "Logs a message to the Engine Console.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InStr("Message", "Hello from Blueprint!"), InFloat("Value", 0.0f), OutExec("Exec") } },
            { "debug.toast", "Show Toast", "Audio / VFX / Debug", "Displays an Obsidian/Gold toast banner.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InStr("Title", "Blueprint Event"), InStr("Detail", "Triggered"), OutExec("Exec") } },
            { "audio.play", "Play Sound", "Audio / VFX / Debug", "Plays an audio clip (Spatial 3D ready in Fase 8).", NodeHeaderKind::ACTION,
              { InExec("Exec"), InStr("Clip", "SFX_Click"), InFloat("Volume", 1.0f), OutExec("Exec") } },
            { "audio.play_event", "Play Audio Event", "Audio / VFX / Debug", "Triggers a named AudioEventCue from Audio Asset & Event Bank.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InStr("Event", "SFX_GoldChime"), InVec3("Position", 0.0f, 0.0f, 0.0f), InFloat("VolumeScale", 1.0f), OutExec("Exec") } },
            { "vfx.spawn", "Spawn VFX", "Audio / VFX / Debug", "Spawns a particle burst (GPU VFX ready in Fase 9).", NodeHeaderKind::ACTION,
              { InExec("Exec"), InStr("Effect", "GoldSparks"), InVec3("Position", 0.0f, 0.0f, 1.0f), OutExec("Exec") } },

            // ======================== VARIABLES (3) ========================
            { "var.get", "Get Variable", "Variables", "Reads a custom Blueprint variable by Name.", NodeHeaderKind::VARIABLE,
              { InStr("Name", "MoveSpeed"), OutFloat("Float"), OutVec3("Vec3"), OutBool("Bool"), OutStr("String") } },
            { "var.set", "Set Variable", "Variables", "Writes a custom Blueprint variable by Name.", NodeHeaderKind::VARIABLE,
              { InExec("Exec"), InStr("Name", "MoveSpeed"), InFloat("Float", 5.0f), OutExec("Exec") } },
            { "var.literal_float", "Float Constant", "Variables", "Outputs a constant float number.", NodeHeaderKind::VARIABLE,
              { InFloat("Value", 1.0f), OutFloat("Out") } },
            // [FIX-33] Shared Animator & Behavior Tree Parameter Bridge Nodes
            { "anim.set_param", "Set Anim/BT Param", "Variables", "Sets a shared Float/Bool/Int parameter on Actor Animator & Behavior Tree.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InStr("Param", "Speed"), InFloat("FloatVal", 3.0f), InBool("BoolVal", false), InStr("Type", "Float"), OutExec("Exec") } },
            { "anim.get_param", "Get Anim/BT Param", "Variables", "Reads a shared Float/Bool parameter from Actor Animator & Behavior Tree.", NodeHeaderKind::VARIABLE,
              { InStr("Param", "Speed"), OutFloat("Float"), OutBool("Bool") } },
            { "anim.fire_trigger", "Fire Anim/BT Trigger", "Variables", "Fires a Trigger parameter on Actor Animator & Behavior Tree.", NodeHeaderKind::ACTION,
              { InExec("Exec"), InStr("Trigger", "Jump"), OutExec("Exec") } }
        };
    }
};

} // namespace Cogent::Editor::UI
