#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "TerrainGenerator.hpp"
#include "ProceduralNoise.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

namespace Cogent::Geometry {

namespace {

inline float Hash2D(int ix, int iy, int seed) {
    uint32_t h = static_cast<uint32_t>(ix) * 374761393u
               + static_cast<uint32_t>(iy) * 668265263u
               + static_cast<uint32_t>(seed) * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

inline float SmoothStep(float t) {
    return t * t * (3.0f - 2.0f * t);
}

inline float ValueNoise2D(float x, float y, int seed) {
    int ix = static_cast<int>(std::floor(x));
    int iy = static_cast<int>(std::floor(y));
    float fx = SmoothStep(x - static_cast<float>(ix));
    float fy = SmoothStep(y - static_cast<float>(iy));

    float v00 = Hash2D(ix,     iy,     seed);
    float v10 = Hash2D(ix + 1, iy,     seed);
    float v01 = Hash2D(ix,     iy + 1, seed);
    float v11 = Hash2D(ix + 1, iy + 1, seed);

    float a = v00 + (v10 - v00) * fx;
    float b = v01 + (v11 - v01) * fx;
    return a + (b - a) * fy; // [0..1]
}

inline float EvalFBM(float x, float y, int seed, int octaves, float freq, float lac, float gain) {
    float sum = 0.0f;
    float amp = 1.0f;
    float norm = 0.0f;
    float f = freq;
    for (int o = 0; o < octaves; ++o) {
        float n = ValueNoise2D(x * f, y * f, seed + o * 97);
        sum  += n * amp;
        norm += amp;
        f    *= lac;
        amp  *= gain;
    }
    return (norm > 1e-5f) ? (sum / norm) : 0.0f;
}

inline float EvalRidged(float x, float y, int seed, int octaves, float freq, float lac, float gain) {
    float sum = 0.0f;
    float amp = 1.0f;
    float norm = 0.0f;
    float f = freq;
    float weight = 1.0f;
    for (int o = 0; o < octaves; ++o) {
        float n = ValueNoise2D(x * f, y * f, seed + o * 131) * 2.0f - 1.0f;
        float r = 1.0f - std::abs(n);
        r = r * r * weight;
        weight = std::clamp(r * 1.8f, 0.2f, 1.0f);
        sum  += r * amp;
        norm += amp;
        f    *= lac;
        amp  *= gain;
    }
    return (norm > 1e-5f) ? (sum / norm) : 0.0f;
}

// Biome vertex coloring by altitude + slope normal.z (Sand -> Grass -> Forest -> Cliff Rock -> Alpine Snow)
inline glm::vec3 ComputeBiomeColor(float h, float maxH, float waterLevel, float slopeZ) {
    float normH = std::clamp((h - waterLevel) / std::max(1.0f, maxH - waterLevel), -0.3f, 1.3f);

    glm::vec3 deepBed(0.14f, 0.24f, 0.28f);
    glm::vec3 sand(0.76f, 0.70f, 0.52f);
    glm::vec3 grass(0.24f, 0.48f, 0.22f);
    glm::vec3 forest(0.16f, 0.34f, 0.18f);
    glm::vec3 rock(0.42f, 0.40f, 0.38f);
    glm::vec3 snow(0.92f, 0.94f, 0.98f);

    glm::vec3 col = grass;
    if (h < waterLevel - 0.35f) {
        col = deepBed;
    } else if (h < waterLevel + 0.65f) {
        float t = std::clamp((h - (waterLevel - 0.35f)) / 1.0f, 0.0f, 1.0f);
        col = glm::mix(deepBed, sand, t);
    } else if (normH < 0.25f) {
        float t = std::clamp(normH / 0.25f, 0.0f, 1.0f);
        col = glm::mix(sand, grass, t);
    } else if (normH < 0.58f) {
        float t = std::clamp((normH - 0.25f) / 0.33f, 0.0f, 1.0f);
        col = glm::mix(grass, forest, t);
    } else if (normH < 0.80f) {
        float t = std::clamp((normH - 0.58f) / 0.22f, 0.0f, 1.0f);
        col = glm::mix(forest, rock, t);
    } else {
        float t = std::clamp((normH - 0.80f) / 0.20f, 0.0f, 1.0f);
        col = glm::mix(rock, snow, t);
    }

    // Steep slopes expose cliff rock regardless of biome
    float steepness = std::clamp((0.80f - slopeZ) * 3.2f, 0.0f, 1.0f);
    col = glm::mix(col, rock * 0.85f, steepness);
    return col;
}

const char* NodeShapeName(TerrainNodeShape s) {
    switch (s) {
        case TerrainNodeShape::SmoothPeak:   return "Mountain Peak";
        case TerrainNodeShape::AlpineCone:   return "Alpine Spire";
        case TerrainNodeShape::LogPlateau:   return "Log Plateau";
        case TerrainNodeShape::ValleyCrater: return "Valley Crater";
        default:                             return "Sculpt Node";
    }
}

glm::vec4 NodeShapeColor(TerrainNodeShape s) {
    switch (s) {
        case TerrainNodeShape::SmoothPeak:   return glm::vec4(0.98f, 0.78f, 0.20f, 1.0f); // Gold
        case TerrainNodeShape::AlpineCone:   return glm::vec4(0.95f, 0.42f, 0.18f, 1.0f); // Orange
        case TerrainNodeShape::LogPlateau:   return glm::vec4(0.28f, 0.88f, 0.52f, 1.0f); // Emerald
        case TerrainNodeShape::ValleyCrater: return glm::vec4(0.22f, 0.78f, 0.98f, 1.0f); // Cyan
        default:                             return glm::vec4(1.0f);
    }
}

} // namespace

void TerrainGenerator::computeBaseHeightfield() {
    const int res = config.GetGridResolution();
    cachedRes = res;
    baseHeightfield.assign(static_cast<size_t>(res) * res, 0.0f);

    const float halfSize = config.worldSize * 0.5f;
    const float step     = config.worldSize / static_cast<float>(res - 1);
    const int   oct      = std::clamp(config.octaves, 1, 8);
    const float kLog     = std::max(0.5f, config.logStrength);
    const float invLogD  = 1.0f / std::log(1.0f + kLog);

    for (int iy = 0; iy < res; ++iy) {
        float wy = -halfSize + static_cast<float>(iy) * step;
        for (int ix = 0; ix < res; ++ix) {
            float wx = -halfSize + static_cast<float>(ix) * step;
            float hNorm = 0.0f;

            switch (config.algorithm) {
                case TerrainAlgorithm::PerlinFBM: {
                    hNorm = EvalFBM(wx, wy, config.seed, oct, config.frequency, config.lacunarity, config.gain);
                    break;
                }
                case TerrainAlgorithm::RidgedMountain: {
                    float r = EvalRidged(wx, wy, config.seed, oct, config.frequency, config.lacunarity, config.gain);
                    float f = EvalFBM(wx + 123.0f, wy - 77.0f, config.seed + 19, std::max(2, oct - 1), config.frequency * 0.6f, config.lacunarity, config.gain);
                    hNorm = r * 0.72f + f * 0.28f;
                    break;
                }
                case TerrainAlgorithm::LogarithmicPlateau: {
                    // Logarithmic shaping + stepped mesa terracing!
                    float raw = EvalFBM(wx, wy, config.seed, oct, config.frequency, config.lacunarity, config.gain);
                    float logged = std::log(1.0f + kLog * std::max(0.0f, raw)) * invLogD;
                    // Smooth terrace steps (5 plateaus)
                    float levels = 5.0f;
                    float stepped = std::floor(logged * levels) / levels
                                  + SmoothStep(std::fmod(logged * levels, 1.0f)) / levels;
                    hNorm = logged * 0.45f + stepped * 0.55f;
                    break;
                }
                case TerrainAlgorithm::HydraulicErosion: {
                    float r = EvalRidged(wx, wy, config.seed, oct, config.frequency, config.lacunarity, config.gain);
                    float raw = EvalFBM(wx, wy, config.seed + 53, oct, config.frequency * 0.8f, config.lacunarity, config.gain);
                    float logged = std::log(1.0f + kLog * std::max(0.0f, r * 0.65f + raw * 0.35f)) * invLogD;
                    hNorm = logged;
                    break;
                }
                case TerrainAlgorithm::IslandArchipelago: {
                    float distN = glm::length(glm::vec2(wx, wy)) / std::max(1.0f, halfSize);
                    float mask  = std::clamp(1.0f - std::pow(distN, 2.2f), 0.0f, 1.0f);
                    float r = EvalRidged(wx, wy, config.seed, oct, config.frequency * 1.1f, config.lacunarity, config.gain);
                    float logged = std::log(1.0f + kLog * r) * invLogD;
                    hNorm = logged * mask;
                    break;
                }
                case TerrainAlgorithm::WarpedCanyonThermal: {
                    // [FIX-76] IQ Domain Warping + Worley Voronoi Canyon Strata
                    hNorm = ProceduralNoise::EvaluateWarpedCanyonHeight(
                        glm::vec2(wx, wy),
                        static_cast<uint32_t>(std::max(1, config.seed)),
                        config.frequency,
                        config.warpStrength,
                        config.worleyBlend,
                        oct
                    );
                    break;
                }
            }

            baseHeightfield[static_cast<size_t>(iy) * res + ix] = hNorm * config.maxHeight;
        }
    }

    if (config.algorithm == TerrainAlgorithm::HydraulicErosion && config.erosionDrops > 0) {
        applyHydraulicErosion(std::clamp(config.erosionDrops, 0, 12000));
    }
    if (config.algorithm == TerrainAlgorithm::WarpedCanyonThermal && config.thermalIterations > 0) {
        const float cellSize = config.worldSize / static_cast<float>(std::max(1, res - 1));
        auto rep = ProceduralNoise::ApplyThermalErosion(
            baseHeightfield, res, res, cellSize,
            config.thermalTalusDeg, config.thermalRate,
            std::clamp(config.thermalIterations, 1, 120)
        );
        stats.thermalInitialSlope = rep.initialMaxSlope;
        stats.thermalFinalSlope   = rep.finalMaxSlope;
    }
}

void TerrainGenerator::applyHydraulicErosion(int droplets) {
    const int res = cachedRes;
    if (res < 8 || baseHeightfield.empty()) return;

    std::mt19937 rng(static_cast<uint32_t>(config.seed * 7919 + 42));
    std::uniform_real_distribution<float> distPos(2.0f, static_cast<float>(res - 3));

    constexpr float inertia   = 0.12f;
    constexpr float capacityK = 4.0f;
    constexpr float minSlope  = 0.01f;
    constexpr float erodeRate = 0.28f;
    constexpr float depRate   = 0.25f;
    constexpr float evapRate  = 0.02f;
    constexpr int   maxSteps  = 36;

    auto sampleHGrad = [&](float px, float py, float& outH, float& gx, float& gy) {
        int ix = std::clamp(static_cast<int>(px), 0, res - 2);
        int iy = std::clamp(static_cast<int>(py), 0, res - 2);
        float u = px - static_cast<float>(ix);
        float v = py - static_cast<float>(iy);
        float h00 = baseHeightfield[static_cast<size_t>(iy) * res + ix];
        float h10 = baseHeightfield[static_cast<size_t>(iy) * res + ix + 1];
        float h01 = baseHeightfield[static_cast<size_t>(iy + 1) * res + ix];
        float h11 = baseHeightfield[static_cast<size_t>(iy + 1) * res + ix + 1];
        gx = (h10 - h00) * (1.0f - v) + (h11 - h01) * v;
        gy = (h01 - h00) * (1.0f - u) + (h11 - h10) * u;
        outH = h00 * (1.0f - u) * (1.0f - v) + h10 * u * (1.0f - v) + h01 * (1.0f - u) * v + h11 * u * v;
    };

    for (int d = 0; d < droplets; ++d) {
        float px = distPos(rng);
        float py = distPos(rng);
        float dx = 0.0f, dy = 0.0f;
        float speed = 1.0f;
        float water = 1.0f;
        float sediment = 0.0f;

        for (int s = 0; s < maxSteps; ++s) {
            float hOld, gx, gy;
            sampleHGrad(px, py, hOld, gx, gy);

            dx = dx * inertia - gx * (1.0f - inertia);
            dy = dy * inertia - gy * (1.0f - inertia);
            float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-5f) break;
            dx /= len; dy /= len;

            float nx = px + dx;
            float ny = py + dy;
            if (nx < 1.0f || nx >= res - 2 || ny < 1.0f || ny >= res - 2) break;

            float hNew, ngx, ngy;
            sampleHGrad(nx, ny, hNew, ngx, ngy);
            float dh = hNew - hOld;

            float cap = std::max(-dh, minSlope) * speed * water * capacityK;
            int ix = static_cast<int>(px);
            int iy = static_cast<int>(py);
            size_t idx = static_cast<size_t>(iy) * res + ix;

            /* [OLD CODE] Uncapped speed & 1.6x non-conservative 5-tap erosion caused exponential feedback spike on steep slopes:
            if (sediment > cap || dh > 0.0f) {
                float dep = (dh > 0.0f) ? std::min(dh, sediment) : ((sediment - cap) * depRate);
                sediment -= dep;
                baseHeightfield[idx] += dep;
            } else {
                float erode = std::min((cap - sediment) * erodeRate, -dh);
                baseHeightfield[idx] -= erode;
                baseHeightfield[idx + 1]   -= erode * 0.15f;
                baseHeightfield[idx - 1]   -= erode * 0.15f;
                baseHeightfield[idx + res] -= erode * 0.15f;
                baseHeightfield[idx - res] -= erode * 0.15f;
                sediment += erode;
            }
            speed = std::sqrt(std::max(0.05f, speed * speed - dh * 4.0f));
            */
            const float minClampH = -config.maxHeight * 0.35f;
            const float maxClampH =  config.maxHeight * 1.50f;
            if (sediment > cap || dh > 0.0f) {
                float dep = (dh > 0.0f) ? std::min(dh * 0.5f, sediment) : ((sediment - cap) * depRate);
                dep = std::clamp(dep, 0.0f, std::min(sediment, 0.20f));
                sediment -= dep;
                baseHeightfield[idx] = std::clamp(baseHeightfield[idx] + dep, minClampH, maxClampH);
            } else {
                float erode = std::min((cap - sediment) * erodeRate, -dh * 0.45f);
                erode = std::clamp(erode, 0.0f, 0.18f);
                // Strictly mass-conserving 5-tap brush (0.52 + 4 * 0.12 = 1.00!)
                baseHeightfield[idx]       = std::clamp(baseHeightfield[idx]       - erode * 0.52f, minClampH, maxClampH);
                baseHeightfield[idx + 1]   = std::clamp(baseHeightfield[idx + 1]   - erode * 0.12f, minClampH, maxClampH);
                baseHeightfield[idx - 1]   = std::clamp(baseHeightfield[idx - 1]   - erode * 0.12f, minClampH, maxClampH);
                baseHeightfield[idx + res] = std::clamp(baseHeightfield[idx + res] - erode * 0.12f, minClampH, maxClampH);
                baseHeightfield[idx - res] = std::clamp(baseHeightfield[idx - res] - erode * 0.12f, minClampH, maxClampH);
                sediment += erode;
            }

            speed = std::clamp(std::sqrt(std::max(0.05f, speed * speed - dh * 2.0f)), 0.1f, 6.0f);
            water *= (1.0f - evapRate);
            px = nx; py = ny;
        }
    }
}

void TerrainGenerator::applyControlNodesAndUpload(
    GraphicsDevice& graphicsDevice,
    std::vector<GameObject>& gameObjects,
    std::vector<Model>& meshes)
{
    const int res = cachedRes;
    if (res < 2 || baseHeightfield.empty()) return;

    const float halfSize = config.worldSize * 0.5f;
    const float step     = config.worldSize / static_cast<float>(res - 1);
    const float kLog     = std::max(1.0f, config.logStrength);
    const float invLogD  = 1.0f / std::log(1.0f + kLog);

    finalHeightfield = baseHeightfield;

    // Apply every custom 3D Draggable Sculpt Control Node!
    for (const auto& node : nodes) {
        const float r    = std::max(0.5f, node.radius);
        const float invR = 1.0f / r;
        const float targetZ = node.position.z;

        // Sample base height right under the node so dragging the node Z directly pulls the peak to Z!
        int cx = std::clamp(static_cast<int>((node.position.x + halfSize) / step), 0, res - 1);
        int cy = std::clamp(static_cast<int>((node.position.y + halfSize) / step), 0, res - 1);
        float baseUnder = baseHeightfield[static_cast<size_t>(cy) * res + cx];
        float deltaZ    = (targetZ - baseUnder) * node.strength;

        int minX = std::max(0, static_cast<int>(std::floor((node.position.x - r + halfSize) / step)));
        int maxX = std::min(res - 1, static_cast<int>(std::ceil((node.position.x + r + halfSize) / step)));
        int minY = std::max(0, static_cast<int>(std::floor((node.position.y - r + halfSize) / step)));
        int maxY = std::min(res - 1, static_cast<int>(std::ceil((node.position.y + r + halfSize) / step)));

        for (int iy = minY; iy <= maxY; ++iy) {
            float wy = -halfSize + static_cast<float>(iy) * step;
            float dy = wy - node.position.y;
            for (int ix = minX; ix <= maxX; ++ix) {
                float wx = -halfSize + static_cast<float>(ix) * step;
                float dx = wx - node.position.x;
                float dNorm = std::sqrt(dx * dx + dy * dy) * invR;
                if (dNorm >= 1.0f) continue;

                float w = 0.0f;
                switch (node.shape) {
                    case TerrainNodeShape::SmoothPeak: {
                        // Smooth Gaussian bell curve
                        float t = 1.0f - dNorm;
                        w = t * t * (3.0f - 2.0f * t);
                        break;
                    }
                    case TerrainNodeShape::AlpineCone: {
                        // Sharp alpine mountain spire
                        w = std::pow(1.0f - dNorm, 1.65f);
                        break;
                    }
                    case TerrainNodeShape::LogPlateau: {
                        // Flat-top logarithmic mesa plateau
                        float t = std::clamp((1.0f - dNorm) * 1.45f, 0.0f, 1.0f);
                        w = std::log(1.0f + kLog * t) * invLogD;
                        break;
                    }
                    case TerrainNodeShape::ValleyCrater: {
                        // Smooth bowl carved down to targetZ (forces negative or bowl depression)
                        float t = 1.0f - dNorm;
                        w = t * t * (3.0f - 2.0f * t);
                        if (deltaZ > 0.0f) deltaZ = -std::max(2.5f, targetZ * 0.5f);
                        break;
                    }
                }
                finalHeightfield[static_cast<size_t>(iy) * res + ix] += deltaZ * w;
            }
        }
    }

    // Build Vulkan Vertex & Index Buffers + Accurate Smooth Normals + Biome Colors
    std::vector<Vertex>   verts(static_cast<size_t>(res) * res);
    std::vector<uint32_t> indices;
    indices.reserve(static_cast<size_t>(res - 1) * (res - 1) * 6);

    float minH =  1e9f;
    float maxH = -1e9f;
    for (float h : finalHeightfield) {
        minH = std::min(minH, h);
        maxH = std::max(maxH, h);
    }
    float colorMaxH = std::max(maxH, config.maxHeight);

    for (int iy = 0; iy < res; ++iy) {
        float wy = -halfSize + static_cast<float>(iy) * step;
        int ym = std::max(0, iy - 1);
        int yp = std::min(res - 1, iy + 1);
        for (int ix = 0; ix < res; ++ix) {
            float wx = -halfSize + static_cast<float>(ix) * step;
            int xm = std::max(0, ix - 1);
            int xp = std::min(res - 1, ix + 1);

            float h  = finalHeightfield[static_cast<size_t>(iy) * res + ix];
            float hL = finalHeightfield[static_cast<size_t>(iy) * res + xm];
            float hR = finalHeightfield[static_cast<size_t>(iy) * res + xp];
            float hD = finalHeightfield[static_cast<size_t>(ym) * res + ix];
            float hU = finalHeightfield[static_cast<size_t>(yp) * res + ix];

            glm::vec3 n = glm::normalize(glm::vec3(
                (hL - hR) / (static_cast<float>(xp - xm) * step),
                (hD - hU) / (static_cast<float>(yp - ym) * step),
                1.0f
            ));

            glm::vec3 col = ComputeBiomeColor(h, colorMaxH, config.waterLevel, n.z);

            Vertex v{};
            v.pos      = glm::vec3(wx, wy, h);
            v.color    = col;
            v.normal   = n;
            v.texCoord = glm::vec2(wx * 0.15f, wy * 0.15f);
            verts[static_cast<size_t>(iy) * res + ix] = v;
        }
    }

    for (int iy = 0; iy < res - 1; ++iy) {
        for (int ix = 0; ix < res - 1; ++ix) {
            uint32_t i00 = static_cast<uint32_t>(iy * res + ix);
            uint32_t i10 = i00 + 1u;
            uint32_t i01 = static_cast<uint32_t>((iy + 1) * res + ix);
            uint32_t i11 = i01 + 1u;
            // CCW Z-up triangles
            indices.push_back(i00); indices.push_back(i10); indices.push_back(i11);
            indices.push_back(i00); indices.push_back(i11); indices.push_back(i01);
        }
    }

    // Recycle single GPU Model slot (ZERO VRAM leaks even after 100 live node drags!)
    VkDevice dev = graphicsDevice.getDevice();
    if (dev != VK_NULL_HANDLE) vkDeviceWaitIdle(dev);

    if (terrainMeshSlot < 0 || static_cast<size_t>(terrainMeshSlot) >= meshes.size()) {
        terrainMeshSlot = static_cast<int>(meshes.size());
        meshes.emplace_back();
    } else if (dev != VK_NULL_HANDLE) {
        meshes[terrainMeshSlot].cleanup(dev);
    }
    meshes[terrainMeshSlot].loadFromMesh(graphicsDevice, verts, indices);

    // Find or spawn Terrain Actor
    GameObject* terrainObj = nullptr;
    for (auto& g : gameObjects) {
        if (g.isTerrainMesh || (terrainActorUuid != 0 && g.uuid == terrainActorUuid)) {
            terrainObj = &g;
            break;
        }
    }
    if (!terrainObj) {
        int nextId = 0;
        for (const auto& g : gameObjects) nextId = std::max(nextId, g.id + 1);
        GameObject t{};
        t.id = nextId;
        t.name = "Procedural Terrain (" + std::to_string(res) + "x" + std::to_string(res) + ")";
        t.isTerrainMesh = true;
        gameObjects.push_back(std::move(t));
        terrainObj = &gameObjects.back();
        terrainActorUuid = terrainObj->uuid;
    }

    terrainObj->name        = "Procedural Terrain (" + std::to_string(res) + "x" + std::to_string(res) + ")";
    terrainObj->meshID      = terrainMeshSlot;
    terrainObj->model       = glm::mat4(1.0f);
    terrainObj->localModel  = glm::mat4(1.0f);
    terrainObj->prevModel   = glm::mat4(1.0f);
    terrainObj->color       = glm::vec4(1.0f); // Uses biome vertex colors!
    terrainObj->metallic    = 0.04f;
    terrainObj->roughness   = 0.84f;
    terrainObj->visible     = true;
    terrainObj->castShadows = true;
    terrainObj->isTerrainMesh = true;
    terrainObj->surface.tag = SurfaceTagType::Ground;
    terrainObj->surface.autoStitch = false; // Terrain itself is already a single optimal mesh!
    terrainObj->physics.enabled    = config.autoCollider;
    terrainObj->physics.motionType = PhysicsMotionType::Static;
    terrainObj->physics.shapeType  = ColliderShapeType::Mesh; // Exact Jolt MeshShape Auto-Collider!
    terrainObj->physics.friction   = 0.78f;
    terrainObj->physics.restitution = 0.20f;
    terrainObj->updateWorldAABB(meshes[terrainMeshSlot].getLocalAabbMin(), meshes[terrainMeshSlot].getLocalAabbMax());

    // Optional Auto Reflective Water Plane (uses Phase C Universal RT Reflection + Jolt Sensor!)
    GameObject* waterObj = nullptr;
    for (auto& g : gameObjects) {
        if (waterActorUuid != 0 && g.uuid == waterActorUuid) {
            waterObj = &g;
            break;
        }
    }
    if (config.spawnWater) {
        if (!waterObj) {
            int nextId = 0;
            for (const auto& g : gameObjects) nextId = std::max(nextId, g.id + 1);
            GameObject w{};
            w.id = nextId;
            w.name = "Terrain Water Plane";
            gameObjects.push_back(std::move(w));
            waterObj = &gameObjects.back();
            waterActorUuid = waterObj->uuid;
        }
        waterObj->meshID = MESH_PLANE;
        float planeScale = config.worldSize / 10.0f; // MESH_PLANE is 10x10
        waterObj->model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, config.waterLevel))
                        * glm::scale(glm::mat4(1.0f), glm::vec3(planeScale, planeScale, 1.0f));
        waterObj->localModel = waterObj->model;
        waterObj->prevModel  = waterObj->model;
        waterObj->color      = glm::vec4(0.09f, 0.44f, 0.68f, 1.0f);
        waterObj->metallic   = 0.90f;
        waterObj->roughness  = 0.05f;
        waterObj->visible    = true;
        waterObj->castShadows = false;
        waterObj->reflection.enabled   = true;
        waterObj->reflection.intensity = 1.25f;
        waterObj->surface.tag          = SurfaceTagType::Water;
        waterObj->surface.autoStitch   = false;
        waterObj->physics.enabled      = true;
        waterObj->physics.motionType   = PhysicsMotionType::Static;
        waterObj->physics.shapeType    = ColliderShapeType::Box;
        waterObj->physics.isSensor     = true;
        if (MESH_PLANE < static_cast<int>(meshes.size())) {
            waterObj->updateWorldAABB(meshes[MESH_PLANE].getLocalAabbMin(), meshes[MESH_PLANE].getLocalAabbMax());
        }
    } else if (waterObj) {
        waterObj->visible = false;
        waterObj->physics.enabled = false;
    }

    stats.gridResolution   = res;
    stats.vertexCount      = static_cast<uint32_t>(verts.size());
    stats.triangleCount    = static_cast<uint32_t>(indices.size() / 3);
    stats.nodeCount        = static_cast<uint32_t>(nodes.size());
    stats.minHeight        = minH;
    stats.maxHeight        = maxH;
    stats.hasActiveTerrain = true;
}

void TerrainGenerator::ensureNodeHandleActors(std::vector<GameObject>& gameObjects) {
    // Remove stale terrain node handles
    gameObjects.erase(
        std::remove_if(gameObjects.begin(), gameObjects.end(),
            [](const GameObject& g) { return g.isTerrainNode; }),
        gameObjects.end());

    int nextId = 0;
    for (const auto& g : gameObjects) nextId = std::max(nextId, g.id + 1);

    for (size_t i = 0; i < nodes.size(); ++i) {
        auto& n = nodes[i];
        GameObject h{};
        h.id = nextId++;
        h.meshID = MESH_SPHERE;
        h.name = "[Node " + std::to_string(i + 1) + "] " + n.name;
        h.model = glm::translate(glm::mat4(1.0f), n.position) * glm::scale(glm::mat4(1.0f), glm::vec3(0.75f));
        h.localModel = h.model;
        h.prevModel  = h.model;
        h.color      = NodeShapeColor(n.shape);
        h.emissive   = 2.6f;
        h.roughness  = 0.25f;
        h.metallic   = 0.2f;
        h.visible    = config.showNodeHandles;
        h.castShadows = false;
        h.physics.enabled = false;
        h.reflection.visibleInRT = false;
        h.isTerrainNode = true;
        h.terrainNodeIndex = static_cast<int>(i);
        n.actorUuid = h.uuid;
        gameObjects.push_back(std::move(h));
    }
}

TerrainStats TerrainGenerator::GenerateTerrain(
    GraphicsDevice& graphicsDevice,
    std::vector<GameObject>& gameObjects,
    std::vector<Model>& meshes,
    bool preserveExistingNodes)
{
    auto t0 = std::chrono::steady_clock::now();

    if (!preserveExistingNodes && nodes.empty()) {
        // Seed 3 starter draggable 3D sculpt nodes so user immediately sees how mountain node pulling works!
        nodes = {
            { "Central Peak",   glm::vec3(-4.0f,  4.0f, config.maxHeight * 1.15f), 13.0f, 1.0f, TerrainNodeShape::SmoothPeak,   0 },
            { "Alpine Ridge",   glm::vec3(11.0f,  7.0f, config.maxHeight * 1.25f), 11.0f, 1.0f, TerrainNodeShape::AlpineCone,   0 },
            { "Valley Basin",   glm::vec3( 2.0f, -8.0f, 0.2f),                     10.0f, 1.0f, TerrainNodeShape::ValleyCrater, 0 }
        };
    }

    computeBaseHeightfield();
    applyControlNodesAndUpload(graphicsDevice, gameObjects, meshes);
    ensureNodeHandleActors(gameObjects);

    stats.genTimeMs = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t0).count();

    LOG_INFO("[TERRAIN] Generated " + std::to_string(stats.gridResolution) + "x" + std::to_string(stats.gridResolution)
        + " Terrain (" + std::to_string(stats.triangleCount) + " tris, " + std::to_string(stats.nodeCount)
        + " 3D Sculpt Nodes, H=[" + std::to_string(stats.minHeight) + ".." + std::to_string(stats.maxHeight)
        + "m]) in " + std::to_string(stats.genTimeMs) + " ms.");
    return stats;
}

bool TerrainGenerator::SyncDraggedNodesAndResculpt(
    GraphicsDevice& graphicsDevice,
    std::vector<GameObject>& gameObjects,
    std::vector<Model>& meshes)
{
    if (!stats.hasActiveTerrain || nodes.empty()) return false;

    bool anyChanged = false;
    for (auto& g : gameObjects) {
        if (!g.isTerrainNode) continue;
        int idx = g.terrainNodeIndex;
        if (idx < 0 || static_cast<size_t>(idx) >= nodes.size()) continue;
        g.visible = config.showNodeHandles;
        glm::vec3 curPos = glm::vec3(g.model[3]);
        if (glm::length(curPos - nodes[idx].position) > 0.01f) {
            nodes[idx].position = curPos;
            anyChanged = true;
        }
    }

    if (!anyChanged) return false;

    auto t0 = std::chrono::steady_clock::now();
    applyControlNodesAndUpload(graphicsDevice, gameObjects, meshes);
    stats.lastSculptMs = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    return true;
}

void TerrainGenerator::AddControlNode(
    TerrainNodeShape shape,
    const glm::vec3& pos,
    float radius,
    GraphicsDevice& graphicsDevice,
    std::vector<GameObject>& gameObjects,
    std::vector<Model>& meshes)
{
    TerrainControlNode n{};
    n.name     = std::string(NodeShapeName(shape)) + " " + std::to_string(nodes.size() + 1);
    n.position = pos;
    n.radius   = radius;
    n.strength = 1.0f;
    n.shape    = shape;
    nodes.push_back(n);

    if (!stats.hasActiveTerrain) {
        GenerateTerrain(graphicsDevice, gameObjects, meshes, true);
    } else {
        auto t0 = std::chrono::steady_clock::now();
        applyControlNodesAndUpload(graphicsDevice, gameObjects, meshes);
        ensureNodeHandleActors(gameObjects);
        stats.lastSculptMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
    }
}

void TerrainGenerator::ClearTerrain(
    GraphicsDevice& graphicsDevice,
    std::vector<GameObject>& gameObjects,
    std::vector<Model>& meshes)
{
    VkDevice dev = graphicsDevice.getDevice();
    if (dev != VK_NULL_HANDLE) vkDeviceWaitIdle(dev);

    gameObjects.erase(
        std::remove_if(gameObjects.begin(), gameObjects.end(),
            [&](const GameObject& g) {
                return g.isTerrainMesh || g.isTerrainNode || (waterActorUuid != 0 && g.uuid == waterActorUuid);
            }),
        gameObjects.end());

    if (terrainMeshSlot >= 0 && static_cast<size_t>(terrainMeshSlot) < meshes.size() && dev != VK_NULL_HANDLE) {
        meshes[terrainMeshSlot].cleanup(dev);
    }
    nodes.clear();
    baseHeightfield.clear();
    finalHeightfield.clear();
    terrainActorUuid = 0;
    waterActorUuid   = 0;
    stats = {};
}

float TerrainGenerator::SampleHeightAt(float worldX, float worldY) const {
    if (cachedRes < 2 || finalHeightfield.empty()) return 0.0f;
    const float halfSize = config.worldSize * 0.5f;
    const float step     = config.worldSize / static_cast<float>(cachedRes - 1);
    float gx = std::clamp((worldX + halfSize) / step, 0.0f, static_cast<float>(cachedRes - 1.001f));
    float gy = std::clamp((worldY + halfSize) / step, 0.0f, static_cast<float>(cachedRes - 1.001f));
    int ix = static_cast<int>(gx);
    int iy = static_cast<int>(gy);
    float u = gx - static_cast<float>(ix);
    float v = gy - static_cast<float>(iy);
    float h00 = finalHeightfield[static_cast<size_t>(iy) * cachedRes + ix];
    float h10 = finalHeightfield[static_cast<size_t>(iy) * cachedRes + ix + 1];
    float h01 = finalHeightfield[static_cast<size_t>(iy + 1) * cachedRes + ix];
    float h11 = finalHeightfield[static_cast<size_t>(iy + 1) * cachedRes + ix + 1];
    return h00 * (1.0f - u) * (1.0f - v) + h10 * u * (1.0f - v) + h01 * (1.0f - u) * v + h11 * u * v;
}

} // namespace Cogent::Geometry
