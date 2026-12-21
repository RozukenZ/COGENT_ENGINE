#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "LuauRuntime.hpp"
#include "../BlueprintToLuau.hpp"
#include "../../Animation/AnimatorController.hpp"
#include "../../Core/Logger.hpp"

#include "lua.h"
#include "lualib.h"
#include "Luau/Compiler.h"
#include "Luau/Parser.h"

#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace Cogent::Scripting {

namespace {

static const char* kCtxRegistryKey = "__COGENT_LUAU_CTX";
static const char* kActorMetaName  = "CogentActorMT";

LuauExecContext* GetActiveCtx(lua_State* L) {
    lua_pushstring(L, kCtxRegistryKey);
    lua_rawget(L, LUA_REGISTRYINDEX);
    auto* ctx = static_cast<LuauExecContext*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return ctx;
}

void SetActiveCtx(lua_State* L, LuauExecContext* ctx) {
    lua_pushstring(L, kCtxRegistryKey);
    lua_pushlightuserdata(L, ctx);
    lua_rawset(L, LUA_REGISTRYINDEX);
}

int GetSelfActorIndex(lua_State* L) {
    if (!lua_istable(L, 1)) return -1;
    lua_pushstring(L, "_idx");
    lua_rawget(L, 1);
    int idx = lua_isnumber(L, -1) ? static_cast<int>(lua_tointeger(L, -1)) : -1;
    lua_pop(L, 1);
    return idx;
}

GameObject* GetSelfActor(lua_State* L, int* outIdx = nullptr) {
    LuauExecContext* ctx = GetActiveCtx(L);
    int idx = GetSelfActorIndex(L);
    if (outIdx) *outIdx = idx;
    if (!ctx || !ctx->gameObjects || idx < 0 || static_cast<size_t>(idx) >= ctx->gameObjects->size()) {
        return nullptr;
    }
    return &(*ctx->gameObjects)[idx];
}

int KeyNameToGlfw(const char* name) {
    if (!name || !name[0]) return GLFW_KEY_SPACE;
    std::string k(name);
    for (char& c : k) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (k == "SPACE") return GLFW_KEY_SPACE;
    if (k == "ENTER" || k == "RETURN") return GLFW_KEY_ENTER;
    if (k == "SHIFT" || k == "LSHIFT") return GLFW_KEY_LEFT_SHIFT;
    if (k == "CTRL" || k == "LCTRL") return GLFW_KEY_LEFT_CONTROL;
    if (k == "UP") return GLFW_KEY_UP;
    if (k == "DOWN") return GLFW_KEY_DOWN;
    if (k == "LEFT") return GLFW_KEY_LEFT;
    if (k == "RIGHT") return GLFW_KEY_RIGHT;
    if (k.size() == 1) {
        if (k[0] >= 'A' && k[0] <= 'Z') return GLFW_KEY_A + (k[0] - 'A');
        if (k[0] >= '0' && k[0] <= '9') return GLFW_KEY_0 + (k[0] - '0');
    }
    return GLFW_KEY_SPACE;
}

// ======================= ACTOR (self:*) METHODS =======================
int l_actor_getPosition(lua_State* L) {
    if (GameObject* o = GetSelfActor(L)) {
        lua_pushnumber(L, o->model[3].x);
        lua_pushnumber(L, o->model[3].y);
        lua_pushnumber(L, o->model[3].z);
        return 3;
    }
    lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0);
    return 3;
}

int l_actor_setPosition(lua_State* L) {
    if (GameObject* o = GetSelfActor(L)) {
        float x = static_cast<float>(luaL_checknumber(L, 2));
        float y = static_cast<float>(luaL_checknumber(L, 3));
        float z = static_cast<float>(luaL_checknumber(L, 4));
        o->model[3].x = x;
        o->model[3].y = y;
        o->model[3].z = z;
        o->localModel = o->model;
    }
    return 0;
}

int l_actor_addOffset(lua_State* L) {
    if (GameObject* o = GetSelfActor(L)) {
        float dx = static_cast<float>(luaL_checknumber(L, 2));
        float dy = static_cast<float>(luaL_checknumber(L, 3));
        float dz = static_cast<float>(luaL_checknumber(L, 4));
        o->model[3].x += dx;
        o->model[3].y += dy;
        o->model[3].z += dz;
        o->localModel = o->model;
    }
    return 0;
}

int l_actor_rotate(lua_State* L) {
    if (GameObject* o = GetSelfActor(L)) {
        float rx = glm::radians(static_cast<float>(luaL_optnumber(L, 2, 0.0)));
        float ry = glm::radians(static_cast<float>(luaL_optnumber(L, 3, 0.0)));
        float rz = glm::radians(static_cast<float>(luaL_optnumber(L, 4, 0.0)));
        if (std::abs(rz) > 1e-6f) o->model = glm::rotate(o->model, rz, glm::vec3(0.0f, 0.0f, 1.0f));
        if (std::abs(ry) > 1e-6f) o->model = glm::rotate(o->model, ry, glm::vec3(0.0f, 1.0f, 0.0f));
        if (std::abs(rx) > 1e-6f) o->model = glm::rotate(o->model, rx, glm::vec3(1.0f, 0.0f, 0.0f));
        o->localModel = o->model;
    }
    return 0;
}

int l_actor_setScale(lua_State* L) {
    if (GameObject* o = GetSelfActor(L)) {
        float sx = std::max(0.01f, static_cast<float>(luaL_checknumber(L, 2)));
        float sy = std::max(0.01f, static_cast<float>(luaL_optnumber(L, 3, sx)));
        float sz = std::max(0.01f, static_cast<float>(luaL_optnumber(L, 4, sx)));
        glm::vec3 pos(o->model[3]);
        o->model = glm::scale(glm::translate(glm::mat4(1.0f), pos), glm::vec3(sx, sy, sz));
        o->localModel = o->model;
    }
    return 0;
}

int l_actor_setColor(lua_State* L) {
    if (GameObject* o = GetSelfActor(L)) {
        float r = std::clamp(static_cast<float>(luaL_checknumber(L, 2)), 0.0f, 1.0f);
        float g = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f);
        float b = std::clamp(static_cast<float>(luaL_checknumber(L, 4)), 0.0f, 1.0f);
        o->color = glm::vec4(r, g, b, 1.0f);
    }
    return 0;
}

int l_actor_getName(lua_State* L) {
    if (GameObject* o = GetSelfActor(L)) {
        lua_pushstring(L, o->name.c_str());
        return 1;
    }
    lua_pushstring(L, "");
    return 1;
}

int l_actor_getIndex(lua_State* L) {
    lua_pushinteger(L, GetSelfActorIndex(L));
    return 1;
}

int l_actor_addImpulse(lua_State* L) {
    int idx = -1;
    LuauExecContext* ctx = GetActiveCtx(L);
    if (GetSelfActor(L, &idx) && ctx && ctx->physicsWorld) {
        glm::vec3 imp(
            static_cast<float>(luaL_checknumber(L, 2)),
            static_cast<float>(luaL_checknumber(L, 3)),
            static_cast<float>(luaL_checknumber(L, 4))
        );
        ctx->physicsWorld->addImpulse(idx, imp);
    }
    return 0;
}

int l_actor_addForce(lua_State* L) {
    int idx = -1;
    LuauExecContext* ctx = GetActiveCtx(L);
    if (GetSelfActor(L, &idx) && ctx && ctx->physicsWorld) {
        glm::vec3 frc(
            static_cast<float>(luaL_checknumber(L, 2)),
            static_cast<float>(luaL_checknumber(L, 3)),
            static_cast<float>(luaL_checknumber(L, 4))
        );
        ctx->physicsWorld->addForce(idx, frc);
    }
    return 0;
}

int l_actor_setVelocity(lua_State* L) {
    int idx = -1;
    LuauExecContext* ctx = GetActiveCtx(L);
    if (GetSelfActor(L, &idx) && ctx && ctx->physicsWorld) {
        glm::vec3 vel(
            static_cast<float>(luaL_checknumber(L, 2)),
            static_cast<float>(luaL_checknumber(L, 3)),
            static_cast<float>(luaL_checknumber(L, 4))
        );
        ctx->physicsWorld->setLinearVelocity(idx, vel);
    }
    return 0;
}

// [FIX-33] Shared Typed Parameter Bridge (Luau <-> Behavior Tree <-> AnimatorController)
Cogent::Animation::AnimatorControllerAsset* EnsureActorController(GameObject* o) {
    if (!o) return nullptr;
    o->animator.enabled = true;
    if (!o->animator.controller) {
        o->animator.controller = std::make_shared<Cogent::Animation::AnimatorControllerAsset>();
        o->animator.controller->name = o->name + "_Animator";
    }
    return o->animator.controller.get();
}

int l_actor_setFloat(lua_State* L) {
    if (auto* ctrl = EnsureActorController(GetSelfActor(L))) {
        const char* pName = luaL_checkstring(L, 2);
        float val = static_cast<float>(luaL_checknumber(L, 3));
        ctrl->setFloat(pName, val);
    }
    return 0;
}

int l_actor_getFloat(lua_State* L) {
    const char* pName = luaL_checkstring(L, 2);
    float def = static_cast<float>(luaL_optnumber(L, 3, 0.0));
    if (GameObject* o = GetSelfActor(L)) {
        if (o->animator.controller) {
            lua_pushnumber(L, o->animator.controller->getFloat(pName, def));
            return 1;
        }
    }
    lua_pushnumber(L, def);
    return 1;
}

int l_actor_setInt(lua_State* L) {
    if (auto* ctrl = EnsureActorController(GetSelfActor(L))) {
        const char* pName = luaL_checkstring(L, 2);
        int val = static_cast<int>(luaL_checkinteger(L, 3));
        ctrl->setInt(pName, val);
    }
    return 0;
}

int l_actor_getInt(lua_State* L) {
    const char* pName = luaL_checkstring(L, 2);
    int def = static_cast<int>(luaL_optinteger(L, 3, 0));
    if (GameObject* o = GetSelfActor(L)) {
        if (o->animator.controller) {
            lua_pushinteger(L, o->animator.controller->getInt(pName, def));
            return 1;
        }
    }
    lua_pushinteger(L, def);
    return 1;
}

int l_actor_setBool(lua_State* L) {
    if (auto* ctrl = EnsureActorController(GetSelfActor(L))) {
        const char* pName = luaL_checkstring(L, 2);
        bool val = (lua_toboolean(L, 3) != 0);
        ctrl->setBool(pName, val);
    }
    return 0;
}

int l_actor_getBool(lua_State* L) {
    const char* pName = luaL_checkstring(L, 2);
    bool def = (lua_gettop(L) >= 3) ? (lua_toboolean(L, 3) != 0) : false;
    if (GameObject* o = GetSelfActor(L)) {
        if (o->animator.controller) {
            lua_pushboolean(L, o->animator.controller->getBool(pName, def) ? 1 : 0);
            return 1;
        }
    }
    lua_pushboolean(L, def ? 1 : 0);
    return 1;
}

int l_actor_fireTrigger(lua_State* L) {
    if (auto* ctrl = EnsureActorController(GetSelfActor(L))) {
        const char* pName = luaL_checkstring(L, 2);
        ctrl->fireTrigger(pName);
    }
    return 0;
}

// ======================= GLOBAL ENGINE LIBRARIES =======================
int l_input_isKeyDown(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* key = luaL_checkstring(L, 1);
    bool down = (ctx && ctx->window) && (glfwGetKey(ctx->window, KeyNameToGlfw(key)) == GLFW_PRESS);
    lua_pushboolean(L, down ? 1 : 0);
    return 1;
}

int l_input_getAxis(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* axis = luaL_checkstring(L, 1);
    float val = 0.0f;
    if (ctx && ctx->window) {
        if (std::strcmp(axis, "Horizontal") == 0) {
            if (glfwGetKey(ctx->window, GLFW_KEY_D) == GLFW_PRESS || glfwGetKey(ctx->window, GLFW_KEY_RIGHT) == GLFW_PRESS) val += 1.0f;
            if (glfwGetKey(ctx->window, GLFW_KEY_A) == GLFW_PRESS || glfwGetKey(ctx->window, GLFW_KEY_LEFT) == GLFW_PRESS)  val -= 1.0f;
        } else {
            if (glfwGetKey(ctx->window, GLFW_KEY_W) == GLFW_PRESS || glfwGetKey(ctx->window, GLFW_KEY_UP) == GLFW_PRESS)   val += 1.0f;
            if (glfwGetKey(ctx->window, GLFW_KEY_S) == GLFW_PRESS || glfwGetKey(ctx->window, GLFW_KEY_DOWN) == GLFW_PRESS) val -= 1.0f;
        }
    }
    lua_pushnumber(L, val);
    return 1;
}

// [FIX-62] Enhanced Input Action bindings for Luau
int l_input_isActionDown(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    bool down = (ctx && ctx->inputActions) ? ctx->inputActions->isDown(name) : false;
    lua_pushboolean(L, down ? 1 : 0);
    return 1;
}

int l_input_wasActionPressed(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    bool pressed = (ctx && ctx->inputActions) ? ctx->inputActions->wasPressed(name) : false;
    lua_pushboolean(L, pressed ? 1 : 0);
    return 1;
}

int l_input_consumeBuffered(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    bool consumed = (ctx && ctx->inputActions) ? ctx->inputActions->consumeBuffered(name) : false;
    lua_pushboolean(L, consumed ? 1 : 0);
    return 1;
}

int l_input_getActionAxis(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    float val = (ctx && ctx->inputActions) ? ctx->inputActions->getAxis(name) : 0.0f;
    lua_pushnumber(L, val);
    return 1;
}

// [FIX-62] Generic ObjectPool bindings for Luau (Pool.create / acquire / release / activeCount)
int l_pool_create(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    int cap = static_cast<int>(luaL_optinteger(L, 2, 64));
    if (ctx && ctx->objectPools) ctx->objectPools->createPool(name, static_cast<size_t>(cap > 0 ? cap : 1));
    return 0;
}

int l_pool_acquire(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    int actorIdx = static_cast<int>(luaL_optinteger(L, 2, -1));
    int slot = (ctx && ctx->objectPools) ? ctx->objectPools->acquireSlot(name, actorIdx) : -1;
    lua_pushinteger(L, slot);
    return 1;
}

int l_pool_release(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    int slot = static_cast<int>(luaL_checkinteger(L, 2));
    bool ok = (ctx && ctx->objectPools) ? ctx->objectPools->releaseSlot(name, slot) : false;
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_pool_activeCount(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    int cnt = (ctx && ctx->objectPools) ? static_cast<int>(ctx->objectPools->activeCount(name)) : 0;
    lua_pushinteger(L, cnt);
    return 1;
}

int l_physics_raycast(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    if (!ctx || !ctx->physicsWorld) {
        lua_pushboolean(L, 0);
        return 1;
    }
    glm::vec3 o(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
    glm::vec3 d(static_cast<float>(luaL_checknumber(L, 4)), static_cast<float>(luaL_checknumber(L, 5)), static_cast<float>(luaL_checknumber(L, 6)));
    float maxDist = static_cast<float>(luaL_optnumber(L, 7, 100.0));
    Cogent::Physics::RaycastHit hit{};
    if (ctx->physicsWorld->raycast(o, d, maxDist, hit)) {
        lua_pushboolean(L, 1);
        lua_pushnumber(L, hit.point.x);
        lua_pushnumber(L, hit.point.y);
        lua_pushnumber(L, hit.point.z);
        lua_pushnumber(L, hit.distance);
        if (ctx->gameObjects && hit.objIndex >= 0 && static_cast<size_t>(hit.objIndex) < ctx->gameObjects->size()) {
            lua_pushstring(L, (*ctx->gameObjects)[hit.objIndex].name.c_str());
        } else {
            lua_pushstring(L, "");
        }
        return 6;
    }
    lua_pushboolean(L, 0);
    return 1;
}

// [FIX-58] Luau Physics.sphereCast(ox, oy, oz, dx, dy, dz, radius, maxDist)
int l_physics_sphereCast(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    if (!ctx || !ctx->physicsWorld) { lua_pushboolean(L, 0); return 1; }
    glm::vec3 o(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
    glm::vec3 d(static_cast<float>(luaL_checknumber(L, 4)), static_cast<float>(luaL_checknumber(L, 5)), static_cast<float>(luaL_checknumber(L, 6)));
    float rad     = static_cast<float>(luaL_optnumber(L, 7, 0.5));
    float maxDist = static_cast<float>(luaL_optnumber(L, 8, 50.0));
    Cogent::Physics::RaycastHit hit{};
    if (ctx->physicsWorld->sphereCast(o, d, rad, maxDist, hit)) {
        lua_pushboolean(L, 1);
        lua_pushnumber(L, hit.point.x);
        lua_pushnumber(L, hit.point.y);
        lua_pushnumber(L, hit.point.z);
        lua_pushnumber(L, hit.distance);
        lua_pushinteger(L, hit.objIndex);
        return 6;
    }
    lua_pushboolean(L, 0);
    return 1;
}

// [FIX-58] Luau Physics.boxCast(ox, oy, oz, dx, dy, dz, hx, hy, hz, maxDist)
int l_physics_boxCast(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    if (!ctx || !ctx->physicsWorld) { lua_pushboolean(L, 0); return 1; }
    glm::vec3 o(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
    glm::vec3 d(static_cast<float>(luaL_checknumber(L, 4)), static_cast<float>(luaL_checknumber(L, 5)), static_cast<float>(luaL_checknumber(L, 6)));
    glm::vec3 he(static_cast<float>(luaL_optnumber(L, 7, 0.5)), static_cast<float>(luaL_optnumber(L, 8, 0.5)), static_cast<float>(luaL_optnumber(L, 9, 0.5)));
    float maxDist = static_cast<float>(luaL_optnumber(L, 10, 50.0));
    Cogent::Physics::RaycastHit hit{};
    if (ctx->physicsWorld->boxCast(o, d, he, maxDist, hit)) {
        lua_pushboolean(L, 1);
        lua_pushnumber(L, hit.point.x);
        lua_pushnumber(L, hit.point.y);
        lua_pushnumber(L, hit.point.z);
        lua_pushnumber(L, hit.distance);
        lua_pushinteger(L, hit.objIndex);
        return 6;
    }
    lua_pushboolean(L, 0);
    return 1;
}

// [FIX-58] Luau Physics.overlapSphere(cx, cy, cz, radius) -> table of hit actor indices
int l_physics_overlapSphere(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    lua_newtable(L);
    if (!ctx || !ctx->physicsWorld) return 1;
    glm::vec3 c(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
    float rad = static_cast<float>(luaL_optnumber(L, 4, 2.0));
    auto hits = ctx->physicsWorld->overlapSphere(c, rad);
    for (size_t i = 0; i < hits.size(); ++i) {
        lua_pushinteger(L, hits[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

// [FIX-58] Luau Physics.overlapBox(cx, cy, cz, hx, hy, hz) -> table of hit actor indices
int l_physics_overlapBox(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    lua_newtable(L);
    if (!ctx || !ctx->physicsWorld) return 1;
    glm::vec3 c(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
    glm::vec3 he(static_cast<float>(luaL_optnumber(L, 4, 1.0)), static_cast<float>(luaL_optnumber(L, 5, 1.0)), static_cast<float>(luaL_optnumber(L, 6, 1.0)));
    auto hits = ctx->physicsWorld->overlapBox(c, he);
    for (size_t i = 0; i < hits.size(); ++i) {
        lua_pushinteger(L, hits[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

// [FIX-58] Luau Physics.applyRadialImpulse(cx, cy, cz, radius, strength, upwardLift) -> affectedCount
int l_physics_applyRadialImpulse(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    if (!ctx || !ctx->physicsWorld) { lua_pushinteger(L, 0); return 1; }
    glm::vec3 c(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
    float rad  = static_cast<float>(luaL_optnumber(L, 4, 6.0));
    float str  = static_cast<float>(luaL_optnumber(L, 5, 25.0));
    float lift = static_cast<float>(luaL_optnumber(L, 6, 0.2));
    int n = ctx->physicsWorld->applyRadialImpulse(c, rad, str, lift, true);
    lua_pushinteger(L, n);
    return 1;
}

int l_scene_count(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    lua_pushinteger(L, (ctx && ctx->gameObjects) ? static_cast<int>(ctx->gameObjects->size()) : 0);
    return 1;
}

int l_scene_find(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* name = luaL_checkstring(L, 1);
    if (ctx && ctx->gameObjects) {
        for (size_t i = 0; i < ctx->gameObjects->size(); ++i) {
            if ((*ctx->gameObjects)[i].name == name) {
                lua_pushinteger(L, static_cast<int>(i));
                return 1;
            }
        }
    }
    lua_pushinteger(L, -1);
    return 1;
}

int l_scene_spawn(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    if (ctx && ctx->onSpawnPrimitive) {
        std::string m(luaL_optstring(L, 1, "Cube"));
        for (char& c : m) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        int mid = MESH_CUBE;
        if (m == "SPHERE") mid = MESH_SPHERE;
        else if (m == "CAPSULE") mid = MESH_CAPSULE;
        else if (m == "CYLINDER") mid = MESH_CYLINDER;
        else if (m == "CONE") mid = MESH_CONE;
        else if (m == "TORUS") mid = MESH_TORUS;
        glm::vec3 pos(
            static_cast<float>(luaL_optnumber(L, 2, 0.0)),
            static_cast<float>(luaL_optnumber(L, 3, 0.0)),
            static_cast<float>(luaL_optnumber(L, 4, 2.0))
        );
        ctx->onSpawnPrimitive(mid, pos);
    }
    return 0;
}

int l_debug_log(lua_State* L) {
    const char* msg = luaL_tolstring(L, 1, nullptr);
    LOG_INFO(std::string("[Luau] ") + (msg ? msg : ""));
    lua_pop(L, 1);
    return 0;
}

int l_debug_toast(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* title  = luaL_optstring(L, 1, "Luau");
    const char* detail = luaL_optstring(L, 2, "");
    if (ctx && ctx->onToast) ctx->onToast(title, detail, 0);
    return 0;
}

// [FIX-13] Lightweight Play-Mode Blueprint execution trace hooks (zero heap allocations)
int l_debug_traceNode(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    uint32_t nodeId = static_cast<uint32_t>(luaL_optinteger(L, 1, 0));
    if (ctx && nodeId != 0) {
        ctx->lastTracedNodeId = nodeId;
        if (ctx->onTraceNode) ctx->onTraceNode(nodeId);
    }
    return 0;
}

int l_debug_traceWire(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    uint32_t outPin = static_cast<uint32_t>(luaL_optinteger(L, 1, 0));
    uint32_t inPin  = static_cast<uint32_t>(luaL_optinteger(L, 2, 0));
    if (ctx && outPin != 0 && inPin != 0 && ctx->onTraceWire) {
        ctx->onTraceWire(outPin, inPin);
    }
    return 0;
}

int l_audio_play(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* clip = luaL_optstring(L, 1, "AudioAssets/GoldChime_SFX.wav");
    float vol = static_cast<float>(luaL_optnumber(L, 2, 1.0));
    bool spatial = (lua_gettop(L) >= 5);
    glm::vec3 pos(0.0f);
    if (spatial) {
        pos.x = static_cast<float>(luaL_checknumber(L, 3));
        pos.y = static_cast<float>(luaL_checknumber(L, 4));
        pos.z = static_cast<float>(luaL_checknumber(L, 5));
    }
    if (ctx && ctx->onPlayAudio) {
        ctx->onPlayAudio(clip, vol, spatial, pos);
    } else {
        LOG_INFO("[Luau Audio] Play('" + std::string(clip) + "', vol=" + std::to_string(vol) + ")");
    }
    return 0;
}

// [FIX-29] Audio.playEvent(eventName) | Audio.playEvent(eventName, volScale) | Audio.playEvent(eventName, x, y, z [, volScale])
int l_audio_playEvent(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* evName = luaL_optstring(L, 1, "SFX_GoldChime");
    int top = lua_gettop(L);
    bool hasPos = false;
    glm::vec3 pos(0.0f);
    float volScale = 1.0f;

    if (top >= 4) {
        hasPos = true;
        pos.x = static_cast<float>(luaL_checknumber(L, 2));
        pos.y = static_cast<float>(luaL_checknumber(L, 3));
        pos.z = static_cast<float>(luaL_checknumber(L, 4));
        if (top >= 5) volScale = static_cast<float>(luaL_optnumber(L, 5, 1.0));
    } else if (top == 2) {
        volScale = static_cast<float>(luaL_optnumber(L, 2, 1.0));
    }

    bool ok = false;
    if (ctx && ctx->onPlayAudioEvent) {
        ok = ctx->onPlayAudioEvent(evName, volScale, hasPos, pos);
    } else if (ctx && ctx->onPlayAudio) {
        ok = ctx->onPlayAudio(evName, volScale, hasPos, pos);
    } else {
        LOG_INFO("[Luau Audio] PlayEvent('" + std::string(evName) + "', volScale=" + std::to_string(volScale) + ")");
    }
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_vfx_spawn(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* fx = luaL_optstring(L, 1, "GoldSparks");
    glm::vec3 pos(
        static_cast<float>(luaL_optnumber(L, 2, 0.0)),
        static_cast<float>(luaL_optnumber(L, 3, 0.0)),
        static_cast<float>(luaL_optnumber(L, 4, 1.2))
    );
    uint32_t count = static_cast<uint32_t>(luaL_optinteger(L, 5, 12000));
    if (ctx && ctx->onSpawnVFX) {
        ctx->onSpawnVFX(fx, pos, count);
    } else {
        LOG_INFO("[Luau VFX] Spawn('" + std::string(fx) + "')");
    }
    return 0;
}

int l_anim_play(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* clip = luaL_checkstring(L, 1);
    float blend = static_cast<float>(luaL_optnumber(L, 2, 0.25));
    bool ok = (ctx && ctx->onPlayAnim) ? ctx->onPlayAnim(clip, blend) : false;
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_anim_stop(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    if (ctx && ctx->onStopAnim) ctx->onStopAnim();
    return 0;
}

int l_anim_setTime(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    float t = static_cast<float>(luaL_checknumber(L, 1));
    if (ctx && ctx->onSetAnimTime) ctx->onSetAnimTime(t);
    return 0;
}

// ======================= [FIX-89] GAS.* & Combat.* LIBRARIES =======================
uint64_t ResolveActorUuidFromLua(LuauExecContext* ctx, int actorIdx) {
    if (!ctx || !ctx->gameObjects || actorIdx < 0 || static_cast<size_t>(actorIdx) >= ctx->gameObjects->size()) {
        return 0;
    }
    return (*ctx->gameObjects)[static_cast<size_t>(actorIdx)].uuid;
}

int FindActorIdxByUuid(LuauExecContext* ctx, uint64_t uuid) {
    if (!ctx || !ctx->gameObjects || uuid == 0) return -1;
    for (size_t i = 0; i < ctx->gameObjects->size(); ++i) {
        if ((*ctx->gameObjects)[i].uuid == uuid) return static_cast<int>(i);
    }
    return -1;
}

int l_gas_activate(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* name = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    if (!ctx || !ctx->gasManager || uuid == 0) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, "InvalidActor");
        lua_pushnumber(L, 0.0);
        return 3;
    }
    auto& asc = ctx->gasManager->getOrCreateASC(uuid);
    const auto res = asc.tryActivateAbility(name);
    lua_pushboolean(L, res.succeeded ? 1 : 0);
    lua_pushstring(L, Cogent::Gameplay::AbilitySystemComponent::FailReasonName(res.failReason));
    lua_pushnumber(L, res.remainingCooldown);
    return 3;
}

int l_gas_getAttr(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* attrName = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    Cogent::Gameplay::AttributeId aid{};
    if (ctx && ctx->gasManager && uuid != 0 && Cogent::Gameplay::AttributeSet::ParseAttributeName(attrName, aid)) {
        lua_pushnumber(L, ctx->gasManager->getOrCreateASC(uuid).attributes().getCurrent(aid));
        return 1;
    }
    lua_pushnumber(L, 0.0);
    return 1;
}

int l_gas_setAttr(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* attrName = luaL_checkstring(L, 2);
    const float val = static_cast<float>(luaL_checknumber(L, 3));
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    Cogent::Gameplay::AttributeId aid{};
    if (ctx && ctx->gasManager && uuid != 0 && Cogent::Gameplay::AttributeSet::ParseAttributeName(attrName, aid)) {
        ctx->gasManager->getOrCreateASC(uuid).attributes().setBase(aid, val);
    }
    return 0;
}

int l_gas_addTag(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* tag = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    if (ctx && ctx->gasManager && uuid != 0) {
        ctx->gasManager->getOrCreateASC(uuid).tags().addTag(tag);
    }
    return 0;
}

int l_gas_removeTag(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* tag = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    if (ctx && ctx->gasManager && uuid != 0) {
        ctx->gasManager->getOrCreateASC(uuid).tags().removeTag(tag);
    }
    return 0;
}

int l_gas_hasTag(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* tag = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    bool has = false;
    if (ctx && ctx->gasManager && uuid != 0) {
        has = ctx->gasManager->getOrCreateASC(uuid).tags().hasTag(tag);
    }
    lua_pushboolean(L, has ? 1 : 0);
    return 1;
}

int l_gas_getCooldown(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* name = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    float cd = 0.0f;
    if (ctx && ctx->gasManager && uuid != 0) {
        cd = ctx->gasManager->getOrCreateASC(uuid).getCooldownRemaining(name);
    }
    lua_pushnumber(L, cd);
    return 1;
}

int l_gas_applyBuff(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* id = luaL_checkstring(L, 2);
    const char* attrName = luaL_checkstring(L, 3);
    const float mag = static_cast<float>(luaL_checknumber(L, 4));
    const float dur = static_cast<float>(luaL_checknumber(L, 5));
    const char* grantedTag = luaL_optstring(L, 6, "");
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    Cogent::Gameplay::AttributeId aid{};
    if (ctx && ctx->gasManager && uuid != 0 && Cogent::Gameplay::AttributeSet::ParseAttributeName(attrName, aid)) {
        Cogent::Gameplay::GameplayEffectSpec eff{};
        eff.id = id;
        eff.attribute = aid;
        eff.op = Cogent::Gameplay::EffectModifierOp::Add;
        eff.magnitude = mag;
        eff.durationSec = dur;
        if (grantedTag && grantedTag[0]) eff.grantedTags.push_back(grantedTag);
        ctx->gasManager->getOrCreateASC(uuid).applyEffect(eff);
    }
    return 0;
}

int l_combat_calcDamage(lua_State* L) {
    const float base = static_cast<float>(luaL_checknumber(L, 1));
    const float wp   = static_cast<float>(luaL_optnumber(L, 2, 1.0));
    const float arm  = static_cast<float>(luaL_optnumber(L, 3, 0.0));
    lua_pushnumber(L, Cogent::Gameplay::CombatSystem::ComputeMitigatedDamage(base, wp, arm));
    return 1;
}

int l_combat_hitscan(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int ownerIdx = static_cast<int>(luaL_checkinteger(L, 1));
    const glm::vec3 origin(
        static_cast<float>(luaL_checknumber(L, 2)),
        static_cast<float>(luaL_checknumber(L, 3)),
        static_cast<float>(luaL_checknumber(L, 4)));
    const glm::vec3 dir(
        static_cast<float>(luaL_checknumber(L, 5)),
        static_cast<float>(luaL_checknumber(L, 6)),
        static_cast<float>(luaL_checknumber(L, 7)));
    const float maxDist = static_cast<float>(luaL_optnumber(L, 8, 50.0));
    const float baseDmg = static_cast<float>(luaL_optnumber(L, 9, 25.0));

    if (!ctx || !ctx->gasManager) {
        lua_pushboolean(L, 0); lua_pushinteger(L, -1); lua_pushstring(L, "None"); lua_pushnumber(L, 0.0);
        return 4;
    }
    const uint64_t ownerUuid = ResolveActorUuidFromLua(ctx, ownerIdx);
    auto hit = Cogent::Gameplay::CombatSystem::CastHitscan(
        origin, dir, maxDist, ctx->gasManager->getHurtboxes(), ownerUuid, baseDmg, 0.0f);
    if (hit.hit) {
        float armor = 0.0f;
        if (auto* victim = ctx->gasManager->findASC(hit.targetId)) {
            armor = victim->attributes().getCurrent(Cogent::Gameplay::AttributeId::Armor);
            hit.finalDamage = Cogent::Gameplay::CombatSystem::ComputeMitigatedDamage(baseDmg, hit.weakpointMult, armor);
            victim->attributes().modifyBase(Cogent::Gameplay::AttributeId::HP, -hit.finalDamage);
        }
    }
    lua_pushboolean(L, hit.hit ? 1 : 0);
    lua_pushinteger(L, FindActorIdxByUuid(ctx, hit.targetId));
    lua_pushstring(L, Cogent::Gameplay::CombatSystem::ZoneName(hit.zone));
    lua_pushnumber(L, hit.finalDamage);
    return 4;
}

int l_combat_weaponSweep(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int ownerIdx = static_cast<int>(luaL_checkinteger(L, 1));
    const glm::vec3 segA(
        static_cast<float>(luaL_checknumber(L, 2)),
        static_cast<float>(luaL_checknumber(L, 3)),
        static_cast<float>(luaL_checknumber(L, 4)));
    const glm::vec3 segB(
        static_cast<float>(luaL_checknumber(L, 5)),
        static_cast<float>(luaL_checknumber(L, 6)),
        static_cast<float>(luaL_checknumber(L, 7)));
    const float radius  = static_cast<float>(luaL_optnumber(L, 8, 0.25));
    const float baseDmg = static_cast<float>(luaL_optnumber(L, 9, 30.0));

    if (!ctx || !ctx->gasManager) {
        lua_pushboolean(L, 0); lua_pushinteger(L, -1); lua_pushstring(L, "None"); lua_pushnumber(L, 0.0);
        return 4;
    }
    const uint64_t ownerUuid = ResolveActorUuidFromLua(ctx, ownerIdx);
    auto hit = Cogent::Gameplay::CombatSystem::SweepWeaponHitbox(
        segA, segB, radius, ctx->gasManager->getHurtboxes(), ownerUuid, baseDmg, 0.0f);
    if (hit.hit) {
        if (auto* victim = ctx->gasManager->findASC(hit.targetId)) {
            const float armor = victim->attributes().getCurrent(Cogent::Gameplay::AttributeId::Armor);
            hit.finalDamage = Cogent::Gameplay::CombatSystem::ComputeMitigatedDamage(baseDmg, hit.weakpointMult, armor);
            victim->attributes().modifyBase(Cogent::Gameplay::AttributeId::HP, -hit.finalDamage);
        }
    }
    lua_pushboolean(L, hit.hit ? 1 : 0);
    lua_pushinteger(L, FindActorIdxByUuid(ctx, hit.targetId));
    lua_pushstring(L, Cogent::Gameplay::CombatSystem::ZoneName(hit.zone));
    lua_pushnumber(L, hit.finalDamage);
    return 4;
}

int l_combat_spawnProjectile(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int ownerIdx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* kindStr = luaL_optstring(L, 2, "ballistic");
    Cogent::Gameplay::ProjectileSpec spec{};
    spec.ownerId = ResolveActorUuidFromLua(ctx, ownerIdx);
    std::string k(kindStr);
    for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (k == "homing")       spec.kind = Cogent::Gameplay::ProjectileKind::Homing;
    else if (k == "hitscan") spec.kind = Cogent::Gameplay::ProjectileKind::Hitscan;
    else                     spec.kind = Cogent::Gameplay::ProjectileKind::Ballistic;
    spec.origin = glm::vec3(
        static_cast<float>(luaL_checknumber(L, 3)),
        static_cast<float>(luaL_checknumber(L, 4)),
        static_cast<float>(luaL_checknumber(L, 5)));
    spec.direction = glm::vec3(
        static_cast<float>(luaL_checknumber(L, 6)),
        static_cast<float>(luaL_checknumber(L, 7)),
        static_cast<float>(luaL_checknumber(L, 8)));
    spec.speed      = static_cast<float>(luaL_optnumber(L, 9, 25.0));
    spec.baseDamage = static_cast<float>(luaL_optnumber(L, 10, 40.0));
    const int targetIdx = static_cast<int>(luaL_optinteger(L, 11, -1));
    if (targetIdx >= 0) spec.targetId = ResolveActorUuidFromLua(ctx, targetIdx);

    uint64_t pid = 0;
    if (ctx && ctx->gasManager) {
        pid = ctx->gasManager->projectiles().spawn(spec);
    }
    lua_pushinteger(L, static_cast<int>(pid));
    return 1;
}

// ======================= [FIX-90] Inventory.*, Quest.*, Dialogue.* LIBRARIES =======================
int l_inv_addItem(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* itemId = luaL_checkstring(L, 2);
    const int qty = static_cast<int>(luaL_optinteger(L, 3, 1));
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    int added = 0;
    if (ctx && ctx->rpgManager && uuid != 0) {
        added = ctx->rpgManager->getOrCreateInventory(uuid).addItem(itemId, qty);
    }
    lua_pushinteger(L, added);
    return 1;
}

int l_inv_removeItem(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* itemId = luaL_checkstring(L, 2);
    const int qty = static_cast<int>(luaL_optinteger(L, 3, 1));
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    int removed = 0;
    if (ctx && ctx->rpgManager && uuid != 0) {
        removed = ctx->rpgManager->getOrCreateInventory(uuid).removeItem(itemId, qty);
    }
    lua_pushinteger(L, removed);
    return 1;
}

int l_inv_getCount(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* itemId = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    int cnt = 0;
    if (ctx && ctx->rpgManager && uuid != 0) {
        cnt = ctx->rpgManager->getOrCreateInventory(uuid).getItemCount(itemId);
    }
    lua_pushinteger(L, cnt);
    return 1;
}

int l_inv_getSlotCount(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    int slots = 0;
    if (ctx && ctx->rpgManager && uuid != 0) {
        slots = static_cast<int>(ctx->rpgManager->getOrCreateInventory(uuid).getUsedSlotCount());
    }
    lua_pushinteger(L, slots);
    return 1;
}

int l_inv_equip(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* itemId = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    bool ok = false;
    if (ctx && ctx->rpgManager && uuid != 0) {
        ok = ctx->rpgManager->getOrCreateInventory(uuid).equipItem(itemId);
    }
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_inv_craft(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const char* recipeId = luaL_checkstring(L, 2);
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    bool ok = false;
    if (ctx && ctx->rpgManager && uuid != 0) {
        ok = ctx->rpgManager->getOrCreateInventory(uuid).craft(recipeId);
    }
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_inv_rollLoot(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int idx = static_cast<int>(luaL_checkinteger(L, 1));
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, idx);
    if (ctx && ctx->rpgManager) {
        const auto roll = ctx->rpgManager->lootTable().roll(ctx->rpgManager->rngState());
        if (roll.valid) {
            if (uuid != 0) ctx->rpgManager->getOrCreateInventory(uuid).addItem(roll.itemId, roll.quantity);
            lua_pushstring(L, roll.itemId.c_str());
            lua_pushinteger(L, roll.quantity);
            return 2;
        }
    }
    lua_pushstring(L, "");
    lua_pushinteger(L, 0);
    return 2;
}

int l_quest_start(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* qid = luaL_checkstring(L, 1);
    const bool ok = (ctx && ctx->rpgManager) ? ctx->rpgManager->quests().startQuest(qid) : false;
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_quest_advance(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* qid = luaL_checkstring(L, 1);
    const char* oid = luaL_checkstring(L, 2);
    const int delta = static_cast<int>(luaL_optinteger(L, 3, 1));
    const bool ok = (ctx && ctx->rpgManager) ? ctx->rpgManager->quests().advanceObjective(qid, oid, delta) : false;
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_quest_getState(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* qid = luaL_checkstring(L, 1);
    const auto st = (ctx && ctx->rpgManager) ? ctx->rpgManager->quests().getQuestState(qid) : Cogent::Gameplay::QuestState::Locked;
    lua_pushstring(L, Cogent::Gameplay::QuestTracker::StateName(st));
    return 1;
}

int l_quest_getHudSummary(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const std::string sum = (ctx && ctx->rpgManager) ? ctx->rpgManager->quests().buildHudObjectiveSummary() : std::string("No active quests");
    lua_pushstring(L, sum.c_str());
    return 1;
}

int l_dlg_start(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* nodeId = luaL_optstring(L, 1, "npc_greet");
    const bool ok = (ctx && ctx->rpgManager) ? ctx->rpgManager->dialogue().start(nodeId) : false;
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_dlg_isActive(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const bool act = (ctx && ctx->rpgManager) ? ctx->rpgManager->dialogue().isActive() : false;
    lua_pushboolean(L, act ? 1 : 0);
    return 1;
}

int l_dlg_getText(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    if (ctx && ctx->rpgManager) {
        if (const auto* n = ctx->rpgManager->dialogue().getCurrentNode()) {
            lua_pushstring(L, n->speaker.c_str());
            lua_pushstring(L, n->text.c_str());
            lua_pushinteger(L, static_cast<int>(n->choices.size()));
            return 3;
        }
    }
    lua_pushstring(L, "");
    lua_pushstring(L, "");
    lua_pushinteger(L, 0);
    return 3;
}

int l_dlg_selectChoice(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int actorIdx = static_cast<int>(luaL_checkinteger(L, 1));
    const int choice1Based = static_cast<int>(luaL_checkinteger(L, 2));
    if (!ctx || !ctx->rpgManager || choice1Based < 1) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const uint64_t uuid = ResolveActorUuidFromLua(ctx, actorIdx);
    Cogent::Gameplay::DialogueContext dctx{};
    dctx.quests = &ctx->rpgManager->quests();
    if (uuid != 0) dctx.inventory = &ctx->rpgManager->getOrCreateInventory(uuid);
    if (ctx->gasManager && uuid != 0) {
        dctx.hasTagFn = [ctx, uuid](const std::string& tag) {
            return ctx->gasManager->getOrCreateASC(uuid).tags().hasTag(tag);
        };
        dctx.addTagFn = [ctx, uuid](const std::string& tag) {
            ctx->gasManager->getOrCreateASC(uuid).tags().addTag(tag);
        };
    }
    const bool ok = ctx->rpgManager->dialogue().selectChoice(static_cast<size_t>(choice1Based - 1), dctx);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

// ============================================================================
// [FIX-97] Save.* Global Library (Atomic CRC32 Save-Slots, QuickSave & Vars)
// ============================================================================
int l_save_writeSlot(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int32_t slotId = static_cast<int32_t>(luaL_checkinteger(L, 1));
    const char* mapName  = luaL_optstring(L, 2, "DefaultScene");
    if (!ctx || !ctx->saveManager || !ctx->gameObjects) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const bool ok = ctx->saveManager->writeSlot(slotId, *ctx->gameObjects, mapName);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_save_loadSlot(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int32_t slotId = static_cast<int32_t>(luaL_checkinteger(L, 1));
    if (!ctx || !ctx->saveManager || !ctx->gameObjects) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const bool ok = ctx->saveManager->loadSlot(slotId, *ctx->gameObjects);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_save_quickSave(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* mapName = luaL_optstring(L, 1, "DefaultScene");
    if (!ctx || !ctx->saveManager || !ctx->gameObjects) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushboolean(L, ctx->saveManager->quickSave(*ctx->gameObjects, mapName) ? 1 : 0);
    return 1;
}

int l_save_quickLoad(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    if (!ctx || !ctx->saveManager || !ctx->gameObjects) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushboolean(L, ctx->saveManager->quickLoad(*ctx->gameObjects) ? 1 : 0);
    return 1;
}

int l_save_hasSlot(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int32_t slotId = static_cast<int32_t>(luaL_checkinteger(L, 1));
    lua_pushboolean(L, (ctx && ctx->saveManager && ctx->saveManager->hasSlot(slotId)) ? 1 : 0);
    return 1;
}

int l_save_deleteSlot(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const int32_t slotId = static_cast<int32_t>(luaL_checkinteger(L, 1));
    lua_pushboolean(L, (ctx && ctx->saveManager && ctx->saveManager->deleteSlot(slotId)) ? 1 : 0);
    return 1;
}

int l_save_setVar(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* key = luaL_checkstring(L, 1);
    if (!ctx || !ctx->saveManager || !key) return 0;
    const int t = lua_type(L, 2);
    if (t == LUA_TBOOLEAN)      ctx->saveManager->setBool(key, lua_toboolean(L, 2) != 0);
    else if (t == LUA_TNUMBER)  ctx->saveManager->setNumber(key, lua_tonumber(L, 2));
    else if (t == LUA_TSTRING)  ctx->saveManager->setString(key, lua_tostring(L, 2));
    return 0;
}

int l_save_getVar(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    const char* key = luaL_checkstring(L, 1);
    if (!ctx || !ctx->saveManager || !key) {
        lua_pushnil(L);
        return 1;
    }
    const auto* sv = ctx->saveManager->getVar(key);
    if (!sv) {
        lua_pushnil(L);
        return 1;
    }
    if (sv->type == Cogent::Scene::SaveVarType::Number)      lua_pushnumber(L, sv->numVal);
    else if (sv->type == Cogent::Scene::SaveVarType::Bool)   lua_pushboolean(L, sv->boolVal ? 1 : 0);
    else                                                     lua_pushstring(L, sv->strVal.c_str());
    return 1;
}

int l_save_listSlots(lua_State* L) {
    LuauExecContext* ctx = GetActiveCtx(L);
    lua_newtable(L);
    if (!ctx || !ctx->saveManager) return 1;
    const auto slots = ctx->saveManager->listSlots();
    int idx = 1;
    for (const auto& s : slots) {
        lua_newtable(L);
        lua_pushinteger(L, s.slotId);                lua_setfield(L, -2, "slotId");
        lua_pushstring(L, s.slotName.c_str());       lua_setfield(L, -2, "slotName");
        lua_pushstring(L, s.mapName.c_str());        lua_setfield(L, -2, "mapName");
        lua_pushstring(L, s.timestampISO.c_str());   lua_setfield(L, -2, "timestamp");
        lua_pushnumber(L, s.playtimeSeconds);        lua_setfield(L, -2, "playtime");
        lua_pushinteger(L, static_cast<int>(s.actorCount)); lua_setfield(L, -2, "actorCount");
        lua_rawseti(L, -2, idx++);
    }
    return 1;
}

std::string ReadFileText(const std::string& path) {
    std::ifstream in(path);
    if (!in.is_open()) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // anonymous namespace

struct LuauRuntime::Impl {
    struct ActorScriptInst {
        int         actorIndex     = -1;
        std::string sourceKey;     // .luau path or .bp path
        bool        fromBlueprint  = false;
        int         envRef         = LUA_NOREF;
        int         selfRef        = LUA_NOREF;
        int         onBeginRef     = LUA_NOREF;
        int         onTickRef      = LUA_NOREF;
        int         onCollisionRef = LUA_NOREF;
    };

    lua_State* L = nullptr;
    std::vector<ActorScriptInst> instances;
    std::unordered_map<std::string, std::string> bytecodeCache;

    float       lastTickMs         = 0.0f;
    float       lastCompileMs      = 0.0f;
    uint64_t    totalTicksExecuted = 0;
    uint64_t    totalErrors        = 0;
    std::string lastError;

    void releaseInstance(ActorScriptInst& inst) {
        if (!L) return;
        if (inst.envRef > 0)         { lua_unref(L, inst.envRef); inst.envRef = LUA_NOREF; }
        if (inst.selfRef > 0)        { lua_unref(L, inst.selfRef); inst.selfRef = LUA_NOREF; }
        if (inst.onBeginRef > 0)     { lua_unref(L, inst.onBeginRef); inst.onBeginRef = LUA_NOREF; }
        if (inst.onTickRef > 0)      { lua_unref(L, inst.onTickRef); inst.onTickRef = LUA_NOREF; }
        if (inst.onCollisionRef > 0) { lua_unref(L, inst.onCollisionRef); inst.onCollisionRef = LUA_NOREF; }
    }

    std::string compileCached(const std::string& cacheKey, const std::string& source, bool forceRecompile) {
        if (!forceRecompile) {
            auto it = bytecodeCache.find(cacheKey);
            if (it != bytecodeCache.end()) return it->second;
        }
        auto t0 = std::chrono::high_resolution_clock::now();
        Luau::CompileOptions opts{};
        opts.optimizationLevel = 2; // Maximum bytecode performance!
        opts.debugLevel = 1;        // Line numbers for stack tracebacks
        std::string bc = Luau::compile(source, opts);
        auto t1 = std::chrono::high_resolution_clock::now();
        lastCompileMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
        bytecodeCache[cacheKey] = bc;
        return bc;
    }

    bool instantiateBytecode(ActorScriptInst& inst, const std::string& chunkName, const std::string& bytecode, std::string* outErr) {
        if (!L || bytecode.empty()) return false;

        // 1. Create isolated per-actor environment table { __index = _G }
        lua_newtable(L);                 // [env]
        lua_newtable(L);                 // [env, mt]
        lua_pushvalue(L, LUA_GLOBALSINDEX);
        lua_setfield(L, -2, "__index");  // mt.__index = _G
        lua_setmetatable(L, -2);         // setmetatable(env, mt) -> stack: [env]
        int envIdx = lua_gettop(L);

        // 2. Load compiled bytecode directly into isolated env
        if (luau_load(L, chunkName.c_str(), bytecode.data(), bytecode.size(), envIdx) != 0) {
            std::string err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "Luau load error";
            lua_pop(L, 2); // pop err + env
            lastError = err;
            ++totalErrors;
            if (outErr) *outErr = err;
            LOG_ERROR("[Luau Compile Error] " + chunkName + ": " + err);
            return false;
        }

        // 3. Execute chunk once to define onBeginPlay / onTick / onCollision inside env
        if (lua_pcall(L, 0, 0, 0) != 0) {
            std::string err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "Luau chunk runtime error";
            lua_pop(L, 2); // pop err + env
            lastError = err;
            ++totalErrors;
            if (outErr) *outErr = err;
            LOG_ERROR("[Luau Init Error] " + chunkName + ": " + err);
            return false;
        }

        // 4. Cache lifecycle function references from env
        auto grabFn = [&](const char* fnName) -> int {
            lua_getfield(L, envIdx, fnName);
            int ref = LUA_NOREF;
            if (lua_isfunction(L, -1)) {
                ref = lua_ref(L, -1);
            }
            lua_pop(L, 1);
            return ref;
        };
        inst.onBeginRef     = grabFn("onBeginPlay");
        inst.onTickRef      = grabFn("onTick");
        inst.onCollisionRef = grabFn("onCollision");
        inst.envRef         = lua_ref(L, envIdx);
        lua_pop(L, 1); // pop env

        // 5. Create self table { _idx = actorIndex } with shared ActorMT metatable
        lua_newtable(L);
        lua_pushinteger(L, inst.actorIndex);
        lua_setfield(L, -2, "_idx");
        luaL_getmetatable(L, kActorMetaName);
        lua_setmetatable(L, -2);
        inst.selfRef = lua_ref(L, -1);
        lua_pop(L, 1);

        return true;
    }
};

LuauRuntime::LuauRuntime() : impl(std::make_unique<Impl>()) {}
LuauRuntime::~LuauRuntime() { shutdown(); }

void LuauRuntime::init() {
    if (impl->L) return;

    lua_State* L = luaL_newstate();
    luaL_openlibs(L);

    // Override print(...) to route straight into COGENT Engine Console
    lua_pushcfunction(L, l_debug_log, "print");
    lua_setglobal(L, "print");

    // Register Global Libraries: Input, Pool, Physics, Scene, Debug, Audio, VFX
    static const luaL_Reg inputLib[] = {
        { "isKeyDown",        l_input_isKeyDown },
        { "getAxis",          l_input_getAxis },
        { "isActionDown",     l_input_isActionDown },
        { "wasActionPressed", l_input_wasActionPressed },
        { "consumeBuffered",  l_input_consumeBuffered },
        { "getActionAxis",    l_input_getActionAxis },
        { nullptr,            nullptr }
    };
    luaL_register(L, "Input", inputLib);
    lua_pop(L, 1);

    static const luaL_Reg poolLib[] = {
        { "create",      l_pool_create },
        { "acquire",     l_pool_acquire },
        { "release",     l_pool_release },
        { "activeCount", l_pool_activeCount },
        { nullptr,       nullptr }
    };
    luaL_register(L, "Pool", poolLib);
    lua_pop(L, 1);

    static const luaL_Reg physicsLib[] = {
        { "raycast",            l_physics_raycast },
        { "sphereCast",         l_physics_sphereCast },
        { "boxCast",            l_physics_boxCast },
        { "overlapSphere",      l_physics_overlapSphere },
        { "overlapBox",         l_physics_overlapBox },
        { "applyRadialImpulse", l_physics_applyRadialImpulse },
        { nullptr,              nullptr }
    };
    luaL_register(L, "Physics", physicsLib);
    lua_pop(L, 1);

    static const luaL_Reg sceneLib[] = {
        { "count", l_scene_count },
        { "find",  l_scene_find },
        { "spawn", l_scene_spawn },
        { nullptr, nullptr }
    };
    luaL_register(L, "Scene", sceneLib);
    lua_pop(L, 1);

    static const luaL_Reg debugLib[] = {
        { "log",       l_debug_log },
        { "toast",     l_debug_toast },
        { "traceNode", l_debug_traceNode },
        { "traceWire", l_debug_traceWire },
        { nullptr,     nullptr }
    };
    luaL_register(L, "Debug", debugLib);
    lua_pop(L, 1);

    static const luaL_Reg audioLib[] = {
        { "play",      l_audio_play },
        { "playEvent", l_audio_playEvent },
        { nullptr,     nullptr }
    };
    luaL_register(L, "Audio", audioLib);
    lua_pop(L, 1);

    static const luaL_Reg vfxLib[] = {
        { "spawn", l_vfx_spawn },
        { nullptr, nullptr }
    };
    luaL_register(L, "VFX", vfxLib);
    lua_pop(L, 1);

    static const luaL_Reg animLib[] = {
        { "play",    l_anim_play },
        { "stop",    l_anim_stop },
        { "setTime", l_anim_setTime },
        { nullptr,   nullptr }
    };
    luaL_register(L, "Anim", animLib);
    lua_pop(L, 1);

    // [FIX-89] Gameplay Ability System (GAS.*) & Combat (Combat.*) Global Libraries
    static const luaL_Reg gasLib[] = {
        { "activate",    l_gas_activate },
        { "getAttr",     l_gas_getAttr },
        { "setAttr",     l_gas_setAttr },
        { "addTag",      l_gas_addTag },
        { "removeTag",   l_gas_removeTag },
        { "hasTag",      l_gas_hasTag },
        { "getCooldown", l_gas_getCooldown },
        { "applyBuff",   l_gas_applyBuff },
        { nullptr,       nullptr }
    };
    luaL_register(L, "GAS", gasLib);
    lua_pop(L, 1);

    static const luaL_Reg combatLib[] = {
        { "calcDamage",      l_combat_calcDamage },
        { "hitscan",         l_combat_hitscan },
        { "weaponSweep",     l_combat_weaponSweep },
        { "spawnProjectile", l_combat_spawnProjectile },
        { nullptr,           nullptr }
    };
    luaL_register(L, "Combat", combatLib);
    lua_pop(L, 1);

    // [FIX-90] Inventory.*, Quest.*, Dialogue.* Global Libraries
    static const luaL_Reg invLib[] = {
        { "addItem",      l_inv_addItem },
        { "removeItem",   l_inv_removeItem },
        { "getCount",     l_inv_getCount },
        { "getSlotCount", l_inv_getSlotCount },
        { "equip",        l_inv_equip },
        { "craft",        l_inv_craft },
        { "rollLoot",     l_inv_rollLoot },
        { nullptr,        nullptr }
    };
    luaL_register(L, "Inventory", invLib);
    lua_pop(L, 1);

    static const luaL_Reg questLib[] = {
        { "start",         l_quest_start },
        { "advance",       l_quest_advance },
        { "getState",      l_quest_getState },
        { "getHudSummary", l_quest_getHudSummary },
        { nullptr,         nullptr }
    };
    luaL_register(L, "Quest", questLib);
    lua_pop(L, 1);

    static const luaL_Reg dlgLib[] = {
        { "start",        l_dlg_start },
        { "isActive",     l_dlg_isActive },
        { "getText",      l_dlg_getText },
        { "selectChoice", l_dlg_selectChoice },
        { nullptr,        nullptr }
    };
    luaL_register(L, "Dialogue", dlgLib);
    lua_pop(L, 1);

    // [FIX-97] Save.* Global Library (Local Save-Slots, QuickSave/Load & Gameplay Variables)
    static const luaL_Reg saveLib[] = {
        { "writeSlot",  l_save_writeSlot },
        { "loadSlot",   l_save_loadSlot },
        { "quickSave",  l_save_quickSave },
        { "quickLoad",  l_save_quickLoad },
        { "hasSlot",    l_save_hasSlot },
        { "deleteSlot", l_save_deleteSlot },
        { "setVar",     l_save_setVar },
        { "getVar",     l_save_getVar },
        { "listSlots",  l_save_listSlots },
        { nullptr,      nullptr }
    };
    luaL_register(L, "Save", saveLib);
    lua_pop(L, 1);

    // Shared Actor Metatable (self:getPosition(), self:rotate(), self:addImpulse(), ...)
    luaL_newmetatable(L, kActorMetaName);
    lua_newtable(L);
    static const luaL_Reg actorMethods[] = {
        { "getPosition", l_actor_getPosition },
        { "setPosition", l_actor_setPosition },
        { "addOffset",   l_actor_addOffset },
        { "rotate",      l_actor_rotate },
        { "setScale",    l_actor_setScale },
        { "setColor",    l_actor_setColor },
        { "getName",     l_actor_getName },
        { "getIndex",    l_actor_getIndex },
        { "addImpulse",  l_actor_addImpulse },
        { "addForce",    l_actor_addForce },
        { "setVelocity", l_actor_setVelocity },
        // [FIX-33] Shared Animator & Behavior Tree Typed Parameter Bridge
        { "setFloat",    l_actor_setFloat },
        { "getFloat",    l_actor_getFloat },
        { "setInt",      l_actor_setInt },
        { "getInt",      l_actor_getInt },
        { "setBool",     l_actor_setBool },
        { "getBool",     l_actor_getBool },
        { "fireTrigger", l_actor_fireTrigger },
        { "setTrigger",  l_actor_fireTrigger },
        { nullptr,       nullptr }
    };
    luaL_register(L, nullptr, actorMethods);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);

    // Lock standard globals & libraries read-only (Sandboxed Luau VM!)
    luaL_sandbox(L);

    impl->L = L;
    LOG_INFO("Luau Sandboxed Bytecode VM initialized (O2 compiler + Engine API bindings).");
}

void LuauRuntime::shutdown() {
    if (!impl || !impl->L) return;
    endPlay();
    lua_close(impl->L);
    impl->L = nullptr;
    impl->bytecodeCache.clear();
    LOG_INFO("Luau VM shutdown cleanly.");
}

bool LuauRuntime::validateSource(const std::string& source, const std::string& chunkName, std::string& outError, float* outCompileMs) {
    if (!impl->L) init();
    auto t0 = std::chrono::high_resolution_clock::now();
    Luau::CompileOptions opts{};
    opts.optimizationLevel = 2;
    opts.debugLevel = 1;
    std::string bc = Luau::compile(source, opts);
    auto t1 = std::chrono::high_resolution_clock::now();
    float ms = std::chrono::duration<float, std::milli>(t1 - t0).count();
    impl->lastCompileMs = ms;
    if (outCompileMs) *outCompileMs = ms;

    if (luau_load(impl->L, chunkName.c_str(), bc.data(), bc.size(), 0) != 0) {
        outError = lua_tostring(impl->L, -1) ? lua_tostring(impl->L, -1) : "Syntax error";
        lua_pop(impl->L, 1);
        impl->lastError = outError;
        return false;
    }
    lua_pop(impl->L, 1); // Pop validated closure cleanly
    outError.clear();
    return true;
}

// [FIX-28] Read-only Luau AST Parser + Compiler Diagnostics (0 VM state mutation, exact line/column spans!)
bool LuauRuntime::diagnoseSource(const std::string& source, const std::string& chunkName, std::vector<LuauDiagnostic>& outDiagnostics, float* outCompileMs) {
    outDiagnostics.clear();
    auto t0 = std::chrono::high_resolution_clock::now();

    // 1. Run pure read-only Luau AST parser to collect ALL syntax errors with exact locations
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::ParseOptions parseOpts{};
    Luau::ParseResult parseRes = Luau::Parser::parse(source.data(), source.size(), names, allocator, parseOpts);

    for (const auto& e : parseRes.errors) {
        LuauDiagnostic d{};
        const auto& loc = e.getLocation();
        d.line     = static_cast<int>(loc.begin.line) + 1;
        d.colStart = static_cast<int>(loc.begin.column) + 1;
        d.colEnd   = (loc.end.line == loc.begin.line && loc.end.column > loc.begin.column)
            ? (static_cast<int>(loc.end.column) + 1)
            : (d.colStart + 1);
        d.message  = e.getMessage();
        d.isWarning = false;
        outDiagnostics.push_back(std::move(d));
    }

    if (!outDiagnostics.empty()) {
        auto t1 = std::chrono::high_resolution_clock::now();
        if (outCompileMs) *outCompileMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
        return false;
    }

    // 2. AST valid -> verify full bytecode compilation (catches semantic compile errors like break outside loop)
    std::string compErr;
    float compMs = 0.0f;
    bool ok = validateSource(source, chunkName, compErr, &compMs);
    auto t1 = std::chrono::high_resolution_clock::now();
    if (outCompileMs) *outCompileMs = std::chrono::duration<float, std::milli>(t1 - t0).count();

    if (!ok && !compErr.empty()) {
        LuauDiagnostic d{};
        d.line = 1;
        d.colStart = 1;
        d.colEnd = 2;
        d.message = compErr;
        // Parse ":<line>: <msg>" from Luau bytecode error format
        size_t firstColon = compErr.find(':');
        if (firstColon != std::string::npos) {
            size_t secondColon = compErr.find(':', firstColon + 1);
            if (secondColon != std::string::npos) {
                try {
                    int parsedLine = std::stoi(compErr.substr(firstColon + 1, secondColon - firstColon - 1));
                    if (parsedLine >= 1) d.line = parsedLine;
                    std::string tail = compErr.substr(secondColon + 1);
                    while (!tail.empty() && tail.front() == ' ') tail.erase(tail.begin());
                    if (!tail.empty()) d.message = tail;
                } catch (...) {}
            }
        }
        outDiagnostics.push_back(std::move(d));
    }

    return outDiagnostics.empty();
}

void LuauRuntime::beginPlay(
    const std::vector<GameObject>& objects,
    const Cogent::Editor::UI::NodeCanvas& activeEditorCanvas,
    LuauExecContext& ctx
) {
    if (!impl->L) init();
    endPlay();

    SetActiveCtx(impl->L, &ctx);
    impl->bytecodeCache.clear();

    const std::string activeBpName = activeEditorCanvas.GetGraphName();
    const std::string activeBpPath = activeEditorCanvas.GetDefaultFilePath();

    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];

        // 1. Direct .luau script attachment
        if (!obj.scriptPath.empty()) {
            std::string path = obj.scriptPath;
            if (!fs::exists(path) && fs::exists("Scripts/" + path)) path = "Scripts/" + path;
            std::string bc;
            auto cit = impl->bytecodeCache.find(path);
            if (cit != impl->bytecodeCache.end()) {
                bc = cit->second;
            } else {
                std::string src = ReadFileText(path);
                if (src.empty()) {
                    LOG_WARN("LuauRuntime: Could not read script '" + path + "' for actor '" + obj.name + "'");
                    continue;
                }
                bc = impl->compileCached(path, src, true);
            }

            Impl::ActorScriptInst inst{};
            inst.actorIndex    = static_cast<int>(i);
            inst.sourceKey     = obj.scriptPath;
            inst.fromBlueprint = false;
            if (impl->instantiateBytecode(inst, "@" + path, bc, nullptr)) {
                impl->instances.push_back(inst);
            }
        }

        // 2. Visual Blueprint -> Luau Transpiled Bytecode Execution!
        if (!obj.blueprintPath.empty()) {
            std::string bpKey = "BP:" + obj.blueprintPath;
            std::string bc;
            auto cit = impl->bytecodeCache.find(bpKey);
            if (cit != impl->bytecodeCache.end()) {
                bc = cit->second;
            } else {
                std::string luauSrc;
                std::string bpFileName = fs::path(obj.blueprintPath).filename().string();
                bool matchesActive = (obj.blueprintPath == "<ACTIVE>"
                    || obj.blueprintPath == activeBpName
                    || obj.blueprintPath == activeBpPath
                    || (!activeBpName.empty() && bpFileName == activeBpName));
                if (matchesActive) {
                    // [OLD CODE] luauSrc = BlueprintToLuau::Transpile(activeEditorCanvas);
                    // [FIX-13] Emit live execution trace hooks for the active Blueprint canvas during Play Mode
                    luauSrc = BlueprintToLuau::Transpile(activeEditorCanvas, true);
                } else {
                    Cogent::Editor::UI::NodeCanvas tmp;
                    std::string bpFile = fs::exists(obj.blueprintPath) ? obj.blueprintPath : ("Blueprints/" + obj.blueprintPath);
                    if (tmp.LoadFromFile(bpFile)) {
                        luauSrc = BlueprintToLuau::Transpile(tmp, false);
                    }
                }
                if (luauSrc.empty()) continue;
                bc = impl->compileCached(bpKey, luauSrc, true);
            }

            Impl::ActorScriptInst inst{};
            inst.actorIndex    = static_cast<int>(i);
            inst.sourceKey     = obj.blueprintPath;
            inst.fromBlueprint = true;
            if (impl->instantiateBytecode(inst, "@BP:" + obj.blueprintPath, bc, nullptr)) {
                impl->instances.push_back(inst);
            }
        }
    }

    // Fire onBeginPlay(self) on all bound actors
    for (auto& inst : impl->instances) {
        if (inst.onBeginRef > 0) {
            ctx.lastTracedNodeId = 0;
            lua_rawgeti(impl->L, LUA_REGISTRYINDEX, inst.onBeginRef);
            lua_rawgeti(impl->L, LUA_REGISTRYINDEX, inst.selfRef);
            if (lua_pcall(impl->L, 1, 0, 0) != 0) {
                std::string err = lua_tostring(impl->L, -1) ? lua_tostring(impl->L, -1) : "Runtime error";
                lua_pop(impl->L, 1);
                impl->lastError = err;
                ++impl->totalErrors;
                if (inst.fromBlueprint && ctx.lastTracedNodeId != 0 && ctx.onTraceError) {
                    ctx.onTraceError(ctx.lastTracedNodeId);
                }
                LOG_ERROR("[Luau onBeginPlay Error] " + inst.sourceKey + ": " + err);
            }
        }
    }

    if (!impl->instances.empty()) {
        LOG_INFO("LuauRuntime: Started " + std::to_string(impl->instances.size()) + " sandboxed script/blueprint instance(s).");
    }
}

bool LuauRuntime::hotReloadScript(
    const std::string& scriptPath,
    const std::string& newSource,
    LuauExecContext& ctx,
    std::string* outError
) {
    if (!impl->L) init();
    std::string err;
    if (!validateSource(newSource, "@" + scriptPath, err)) {
        if (outError) *outError = err;
        return false;
    }

    std::string bc = impl->compileCached(scriptPath, newSource, true);
    SetActiveCtx(impl->L, &ctx);

    int reloadedCount = 0;
    std::string targetName = fs::path(scriptPath).filename().string();
    for (auto& inst : impl->instances) {
        if (inst.fromBlueprint) continue;
        std::string instName = fs::path(inst.sourceKey).filename().string();
        if (inst.sourceKey == scriptPath || instName == targetName) {
            int savedActorIdx = inst.actorIndex;
            std::string savedKey = inst.sourceKey;
            impl->releaseInstance(inst);
            inst.actorIndex = savedActorIdx;
            inst.sourceKey  = savedKey;
            if (impl->instantiateBytecode(inst, "@" + scriptPath, bc, outError)) {
                ++reloadedCount;
                if (inst.onBeginRef > 0) {
                    lua_rawgeti(impl->L, LUA_REGISTRYINDEX, inst.onBeginRef);
                    lua_rawgeti(impl->L, LUA_REGISTRYINDEX, inst.selfRef);
                    if (lua_pcall(impl->L, 1, 0, 0) != 0) {
                        lua_pop(impl->L, 1);
                    }
                }
            }
        }
    }

    LOG_INFO("Luau Hot-Reloaded '" + scriptPath + "' in " + std::to_string(impl->lastCompileMs)
        + " ms (" + std::to_string(reloadedCount) + " live actor(s) updated).");
    return true;
}

void LuauRuntime::tick(
    LuauExecContext& ctx,
    const std::vector<Cogent::Physics::CollisionEvent>& collisions
) {
    if (!impl->L || impl->instances.empty()) {
        impl->lastTickMs = 0.0f;
        return;
    }

    SetActiveCtx(impl->L, &ctx);
    auto t0 = std::chrono::high_resolution_clock::now();

    // 1. Hot loop: execute onTick(self, dt, elapsedTime) across all active scripts
    for (auto& inst : impl->instances) {
        if (inst.onTickRef <= 0) continue;
        ctx.lastTracedNodeId = 0;
        lua_rawgeti(impl->L, LUA_REGISTRYINDEX, inst.onTickRef);
        lua_rawgeti(impl->L, LUA_REGISTRYINDEX, inst.selfRef);
        lua_pushnumber(impl->L, ctx.deltaTime);
        lua_pushnumber(impl->L, ctx.elapsedTime);
        if (lua_pcall(impl->L, 3, 0, 0) != 0) {
            std::string err = lua_tostring(impl->L, -1) ? lua_tostring(impl->L, -1) : "Runtime error";
            lua_pop(impl->L, 1);
            impl->lastError = err;
            ++impl->totalErrors;
            if (inst.fromBlueprint && ctx.lastTracedNodeId != 0 && ctx.onTraceError) {
                ctx.onTraceError(ctx.lastTracedNodeId);
            }
            LOG_ERROR("[Luau onTick Error] " + inst.sourceKey + ": " + err);
            // Prevent log spam on broken script by disabling its tick ref until hot-reload
            lua_unref(impl->L, inst.onTickRef);
            inst.onTickRef = LUA_NOREF;
        } else {
            ++impl->totalTicksExecuted;
        }
    }

    // 2. Dispatch Jolt Physics collision events to scripts defining onCollision(...)
    if (!collisions.empty() && ctx.gameObjects) {
        for (const auto& col : collisions) {
            for (auto& inst : impl->instances) {
                if (inst.onCollisionRef <= 0) continue;
                int otherIdx = -1;
                if (col.objIndexA == inst.actorIndex) otherIdx = col.objIndexB;
                else if (col.objIndexB == inst.actorIndex) otherIdx = col.objIndexA;
                if (otherIdx < 0) continue;

                const char* otherName = (static_cast<size_t>(otherIdx) < ctx.gameObjects->size())
                    ? (*ctx.gameObjects)[otherIdx].name.c_str() : "";

                ctx.lastTracedNodeId = 0;
                lua_rawgeti(impl->L, LUA_REGISTRYINDEX, inst.onCollisionRef);
                lua_rawgeti(impl->L, LUA_REGISTRYINDEX, inst.selfRef);
                lua_pushstring(impl->L, otherName);
                lua_pushnumber(impl->L, col.impactSpeed);
                lua_pushnumber(impl->L, col.contactPoint.x);
                lua_pushnumber(impl->L, col.contactPoint.y);
                lua_pushnumber(impl->L, col.contactPoint.z);
                if (lua_pcall(impl->L, 6, 0, 0) != 0) {
                    std::string err = lua_tostring(impl->L, -1) ? lua_tostring(impl->L, -1) : "onCollision error";
                    lua_pop(impl->L, 1);
                    impl->lastError = err;
                    ++impl->totalErrors;
                    if (inst.fromBlueprint && ctx.lastTracedNodeId != 0 && ctx.onTraceError) {
                        ctx.onTraceError(ctx.lastTracedNodeId);
                    }
                    LOG_ERROR("[Luau onCollision Error] " + inst.sourceKey + ": " + err);
                }
            }
        }
    }

    auto t1 = std::chrono::high_resolution_clock::now();
    impl->lastTickMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
}

void LuauRuntime::endPlay() {
    if (!impl || !impl->L) return;
    for (auto& inst : impl->instances) {
        impl->releaseInstance(inst);
    }
    impl->instances.clear();
    impl->lastTickMs = 0.0f;
    impl->totalTicksExecuted = 0;
    lua_gc(impl->L, LUA_GCCOLLECT, 0);
}

size_t   LuauRuntime::getActiveActorCount() const   { return impl ? impl->instances.size() : 0; }
float    LuauRuntime::getLastTickMs() const         { return impl ? impl->lastTickMs : 0.0f; }
float    LuauRuntime::getLastCompileMs() const      { return impl ? impl->lastCompileMs : 0.0f; }
uint64_t LuauRuntime::getTotalTicksExecuted() const { return impl ? impl->totalTicksExecuted : 0ULL; }
uint64_t LuauRuntime::getTotalErrors() const        { return impl ? impl->totalErrors : 0ULL; }
const std::string& LuauRuntime::getLastError() const {
    static const std::string kEmpty;
    return impl ? impl->lastError : kEmpty;
}

} // namespace Cogent::Scripting
