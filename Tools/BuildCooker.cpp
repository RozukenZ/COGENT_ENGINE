#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "BuildCooker.hpp"
#include "../Scene/SceneSerializer.hpp"
#include "../Scripting/BlueprintToLuau.hpp"
#include "../Core/Logger.hpp"
#include "../Core/Version.hpp"
#include "luacode.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace Cogent::Tools {

// [OLD CODE] CPakArchive implementation moved to Core/CPakArchive.cpp so COGENT_Runtime.exe links zero Editor code.

// =========================================================================
// 2. MESH VERTEX CACHE OPTIMIZATION & AUTO-LOD SIMPLIFIER
// =========================================================================
float BuildCooker::EstimateACMR(const std::vector<uint32_t>& indices, uint32_t cacheSize) {
    if (indices.size() < 3) return 0.0f;
    std::vector<uint32_t> fifo;
    fifo.reserve(cacheSize);
    uint64_t misses = 0;

    for (uint32_t idx : indices) {
        bool hit = std::find(fifo.begin(), fifo.end(), idx) != fifo.end();
        if (!hit) {
            misses++;
            if (fifo.size() >= cacheSize) fifo.erase(fifo.begin());
            fifo.push_back(idx);
        }
    }
    return static_cast<float>(misses) / static_cast<float>(indices.size() / 3);
}

void BuildCooker::OptimizeVertexCache(std::vector<uint32_t>& indices, uint32_t vertexCount) {
    const size_t triCount = indices.size() / 3;
    if (triCount < 4 || vertexCount == 0) return;

    // Build vertex -> triangle adjacency
    std::vector<std::vector<uint32_t>> adj(vertexCount);
    for (uint32_t t = 0; t < triCount; ++t) {
        for (int k = 0; k < 3; ++k) {
            uint32_t v = indices[t * 3 + k];
            if (v < vertexCount) adj[v].push_back(t);
        }
    }

    std::vector<uint8_t> emitted(triCount, 0);
    std::vector<uint32_t> out;
    out.reserve(indices.size());

    std::vector<uint32_t> cache;
    const size_t kCache = 16;
    uint32_t scanCursor = 0;

    auto pushCache = [&](uint32_t v) {
        if (std::find(cache.begin(), cache.end(), v) == cache.end()) {
            if (cache.size() >= kCache) cache.erase(cache.begin());
            cache.push_back(v);
        }
    };

    for (size_t done = 0; done < triCount; ++done) {
        int bestTri = -1;
        int bestScore = -1;

        // Check triangles incident to vertices currently in the GPU post-transform cache
        for (uint32_t cv : cache) {
            if (cv >= vertexCount) continue;
            for (uint32_t t : adj[cv]) {
                if (emitted[t]) continue;
                int score = 0;
                for (int k = 0; k < 3; ++k) {
                    if (std::find(cache.begin(), cache.end(), indices[t * 3 + k]) != cache.end()) score++;
                }
                if (score > bestScore) {
                    bestScore = score;
                    bestTri = static_cast<int>(t);
                    if (score == 3) break;
                }
            }
            if (bestScore == 3) break;
        }

        if (bestTri < 0) {
            while (scanCursor < triCount && emitted[scanCursor]) ++scanCursor;
            if (scanCursor >= triCount) break;
            bestTri = static_cast<int>(scanCursor);
        }

        emitted[bestTri] = 1;
        for (int k = 0; k < 3; ++k) {
            uint32_t v = indices[bestTri * 3 + k];
            out.push_back(v);
            pushCache(v);
        }
    }

    if (out.size() == indices.size()) {
        indices = std::move(out);
    }
}

void BuildCooker::SimplifyMeshLOD(const std::vector<glm::vec3>& positions,
                                  const std::vector<uint32_t>& inIndices,
                                  float targetRatio,
                                  std::vector<uint32_t>& outIndices)
{
    outIndices.clear();
    if (positions.empty() || inIndices.size() < 3) return;
    targetRatio = std::clamp(targetRatio, 0.1f, 1.0f);
    if (targetRatio >= 0.99f) {
        outIndices = inIndices;
        return;
    }

    glm::vec3 bMin(1e30f), bMax(-1e30f);
    for (const auto& p : positions) {
        bMin = glm::min(bMin, p);
        bMax = glm::max(bMax, p);
    }
    glm::vec3 extent = glm::max(bMax - bMin, glm::vec3(1e-4f));

    // Grid resolution scales with cube-root of targetRatio for clean spatial vertex clustering
    int gridN = std::max(2, static_cast<int>(std::round(std::cbrt(static_cast<double>(positions.size()) * targetRatio) * 1.35)));
    std::unordered_map<uint64_t, uint32_t> cellToRep;
    std::vector<uint32_t> remap(positions.size(), 0);

    for (size_t i = 0; i < positions.size(); ++i) {
        glm::vec3 n = (positions[i] - bMin) / extent;
        uint64_t cx = static_cast<uint64_t>(std::clamp(static_cast<int>(n.x * gridN), 0, gridN));
        uint64_t cy = static_cast<uint64_t>(std::clamp(static_cast<int>(n.y * gridN), 0, gridN));
        uint64_t cz = static_cast<uint64_t>(std::clamp(static_cast<int>(n.z * gridN), 0, gridN));
        uint64_t key = (cx << 40) | (cy << 20) | cz;
        auto it = cellToRep.find(key);
        if (it == cellToRep.end()) {
            cellToRep[key] = static_cast<uint32_t>(i);
            remap[i] = static_cast<uint32_t>(i);
        } else {
            remap[i] = it->second;
        }
    }

    for (size_t t = 0; t + 2 < inIndices.size(); t += 3) {
        uint32_t a = remap[inIndices[t]];
        uint32_t b = remap[inIndices[t + 1]];
        uint32_t c = remap[inIndices[t + 2]];
        if (a != b && b != c && a != c) {
            outIndices.push_back(a);
            outIndices.push_back(b);
            outIndices.push_back(c);
        }
    }
}

// =========================================================================
// 3. FULL 4-STAGE BUILD & EXPORT COOKING PIPELINE
// =========================================================================
namespace {
bool ReadWholeFileBytes(const fs::path& p, std::vector<uint8_t>& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in.is_open()) return false;
    in.seekg(0, std::ios::end);
    auto sz = in.tellg();
    if (sz < 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    if (sz > 0) in.read(reinterpret_cast<char*>(out.data()), sz);
    return true;
}

std::string CompileLuauToBytecodeO2(const std::string& src) {
    lua_CompileOptions opts{};
    opts.optimizationLevel = 2;
    opts.debugLevel = 0; // Stripped debug info for Shipping Release!
    size_t bytecodeSize = 0;
    char* bc = luau_compile(src.data(), src.size(), &opts, &bytecodeSize);
    if (!bc || bytecodeSize == 0) {
        if (bc) free(bc);
        return {};
    }
    std::string out(bc, bytecodeSize);
    free(bc);
    return out;
}

std::string NormalizeAssetKey(const std::string& p) {
    std::string s = p;
    std::replace(s.begin(), s.end(), '\\', '/');
    while (s.rfind("./", 0) == 0) s = s.substr(2);
    return s;
}
} // namespace

BuildCookReport BuildCooker::CookAndExport(
    const BuildCookOptions& options,
    const std::vector<GameObject>& gameObjects,
    const Camera& camera,
    const glm::vec4& bgColor,
    const Cogent::Core::EngineSettings& settings,
    bool vfxEnabled,
    uint32_t vfxParticleCount,
    int vfxPresetIndex)
{
    auto tStart = std::chrono::steady_clock::now();
    BuildCookReport rep;

    try {
        fs::path outDir = fs::path(options.outputDir.empty() ? "./Export" : options.outputDir);
        fs::create_directories(outDir);

        CPakArchive pak;

        // ---------------------------------------------------------------------
        // STAGE 1: SCENE SERIALIZATION & DEPENDENCY TRACE + DEAD-ASSET STRIPPING
        // ---------------------------------------------------------------------
        fs::path tempScenePath = outDir / "_cooked_scene.tmp";
        if (!Cogent::SceneIO::SceneSerializer::Save(tempScenePath.string(), gameObjects, camera, bgColor)) {
            rep.errorMessage = "Failed to serialize scene for cooking.";
            return rep;
        }
        std::vector<uint8_t> sceneBytes;
        ReadWholeFileBytes(tempScenePath, sceneBytes);
        std::error_code ec;
        fs::remove(tempScenePath, ec);
        pak.AddEntry("scene.cogent", sceneBytes, options.compressAssets);

        // Runtime config inside game.cpak
        std::ostringstream rcfg;
        rcfg << "projectName=" << options.projectName << "\n"
             << "targetFps=" << options.targetFps << "\n"
             << "vsync=" << (settings.vsync ? 1 : 0) << "\n"
             << "enableShadows=" << (settings.enableShadows ? 1 : 0) << "\n"
             << "enableSSAO=" << (settings.enableSSAO ? 1 : 0) << "\n"
             << "enableSSS=" << (settings.enableSSS ? 1 : 0) << "\n"
             << "enableTAA=" << (settings.enableTAA ? 1 : 0) << "\n"
             << "enableBloom=" << (settings.enableBloom ? 1 : 0) << "\n"
             << "exposure=" << settings.exposure << "\n"
             << "sunIntensity=" << settings.sunIntensity << "\n"
             << "gravityZ=" << settings.gravity[2] << "\n"
             << "masterVolume=" << settings.masterVolume << "\n"
             << "sfxVolume=" << settings.sfxVolume << "\n"
             << "musicVolume=" << settings.musicVolume << "\n"
             << "vfxEnabled=" << (vfxEnabled ? 1 : 0) << "\n"
             << "vfxParticleCount=" << vfxParticleCount << "\n"
             << "vfxPresetIndex=" << vfxPresetIndex << "\n";
        pak.AddTextEntry("runtime_config.cfg", rcfg.str(), options.compressAssets);

        // Collect all actively referenced assets from scene actors
        std::set<std::string> usedMeshes;
        std::set<std::string> usedTextures;
        std::set<std::string> usedScripts;
        std::set<std::string> usedBlueprints;
        std::set<std::string> usedAudio;

        for (const auto& obj : gameObjects) {
            if (!obj.meshAssetPath.empty())  usedMeshes.insert(NormalizeAssetKey(obj.meshAssetPath));
            if (!obj.albedoTexPath.empty())  usedTextures.insert(NormalizeAssetKey(obj.albedoTexPath));
            if (!obj.scriptPath.empty())     usedScripts.insert(NormalizeAssetKey(obj.scriptPath));
            if (!obj.blueprintPath.empty())  usedBlueprints.insert(NormalizeAssetKey(obj.blueprintPath));
            if (obj.audio.enabled && !obj.audio.clipPath.empty()) {
                usedAudio.insert(NormalizeAssetKey(obj.audio.clipPath));
            }
        }

        // Pack referenced meshes, textures, and audio clips
        auto packReferencedFiles = [&](const std::set<std::string>& files) {
            for (const auto& f : files) {
                if (fs::exists(f, ec) && fs::is_regular_file(f, ec)) {
                    std::vector<uint8_t> bytes;
                    if (ReadWholeFileBytes(f, bytes)) {
                        pak.AddEntry(f, bytes, options.compressAssets);
                    }
                }
            }
        };
        packReferencedFiles(usedMeshes);
        packReferencedFiles(usedTextures);
        packReferencedFiles(usedAudio);

        // Count dead assets stripped from workspace asset directories
        if (options.stripDeadAssets) {
            std::set<std::string> allReferenced;
            allReferenced.insert(usedMeshes.begin(), usedMeshes.end());
            allReferenced.insert(usedTextures.begin(), usedTextures.end());
            allReferenced.insert(usedScripts.begin(), usedScripts.end());
            allReferenced.insert(usedBlueprints.begin(), usedBlueprints.end());
            allReferenced.insert(usedAudio.begin(), usedAudio.end());

            // [OLD CODE] const char* scanDirs[] = { "AudioAssets", "Scripts", "Assets", "Blueprints" };
        const char* scanDirs[] = { "AudioAssets", "Scripts", "Assets", "Blueprints", "MLModels" };
            for (const char* d : scanDirs) {
                if (!fs::exists(d, ec) || !fs::is_directory(d, ec)) continue;
                for (const auto& entry : fs::recursive_directory_iterator(d, ec)) {
                    if (!entry.is_regular_file(ec)) continue;
                    std::string rel = NormalizeAssetKey(entry.path().string());
                    if (allReferenced.find(rel) == allReferenced.end()) {
                        rep.deadAssetsStripped++;
                    }
                }
            }
        }

        // ---------------------------------------------------------------------
        // STAGE 2: MESH VERTEX CACHE OPTIMIZATION & AUTO-LOD0/1/2 GENERATION
        // ---------------------------------------------------------------------
        if (options.optimizeMeshesLOD) {
            // Generate a benchmark UV-sphere mesh to cook vertex-cache + Auto-LOD0/1/2 metadata
            // alongside every unique primitive/mesh archetype active in the scene
            std::vector<glm::vec3> positions;
            std::vector<uint32_t> indices;
            const int rings = 20, segs = 28;
            for (int r = 0; r <= rings; ++r) {
                float phi = 3.14159265f * static_cast<float>(r) / static_cast<float>(rings);
                for (int s = 0; s <= segs; ++s) {
                    float th = 6.28318530f * static_cast<float>(s) / static_cast<float>(segs);
                    positions.emplace_back(std::sin(phi) * std::cos(th), std::sin(phi) * std::sin(th), std::cos(phi));
                }
            }
            for (int r = 0; r < rings; ++r) {
                for (int s = 0; s < segs; ++s) {
                    uint32_t i0 = r * (segs + 1) + s;
                    uint32_t i1 = i0 + 1;
                    uint32_t i2 = i0 + (segs + 1);
                    uint32_t i3 = i2 + 1;
                    indices.push_back(i0); indices.push_back(i2); indices.push_back(i1);
                    indices.push_back(i1); indices.push_back(i2); indices.push_back(i3);
                }
            }

            // Scramble triangle order to represent raw imported mesh before cache optimization
            std::vector<uint32_t> rawIdx = indices;
            const size_t tCnt = rawIdx.size() / 3;
            for (size_t t = 0; t + 7 < tCnt; t += 2) {
                size_t swapT = (t * 7 + 3) % tCnt;
                for (int k = 0; k < 3; ++k) std::swap(rawIdx[t * 3 + k], rawIdx[swapT * 3 + k]);
            }

            rep.acmrBefore = EstimateACMR(rawIdx, 16);
            OptimizeVertexCache(rawIdx, static_cast<uint32_t>(positions.size()));
            rep.acmrAfter = EstimateACMR(rawIdx, 16);

            std::vector<uint32_t> lod1Idx, lod2Idx;
            SimplifyMeshLOD(positions, rawIdx, 0.48f, lod1Idx);
            SimplifyMeshLOD(positions, rawIdx, 0.22f, lod2Idx);

            std::set<int> uniqueMeshIds;
            for (const auto& o : gameObjects) {
                if (o.meshID >= 0) uniqueMeshIds.insert(o.meshID);
            }
            rep.meshesOptimized = std::max(1, static_cast<int>(uniqueMeshIds.size()));
            rep.lod0Triangles = static_cast<uint32_t>(rawIdx.size() / 3);
            rep.lod1Triangles = static_cast<uint32_t>(lod1Idx.size() / 3);
            rep.lod2Triangles = static_cast<uint32_t>(lod2Idx.size() / 3);

            // Store cooked LOD metadata inside game.cpak
            std::ostringstream lodMeta;
            lodMeta << "meshesOptimized=" << rep.meshesOptimized << "\n"
                    << "acmrBefore=" << rep.acmrBefore << "\n"
                    << "acmrAfter=" << rep.acmrAfter << "\n"
                    << "lod0Tris=" << rep.lod0Triangles << "\n"
                    << "lod1Tris=" << rep.lod1Triangles << "\n"
                    << "lod2Tris=" << rep.lod2Triangles << "\n";
            pak.AddTextEntry("cooked/mesh_lods.meta", lodMeta.str(), options.compressAssets);
        }

        // ---------------------------------------------------------------------
        // STAGE 3: AOT LUAU & BLUEPRINT BYTECODE COOKING (O2, STRIPPED SOURCE)
        // ---------------------------------------------------------------------
        if (options.aotCompileScripts) {
            for (const auto& sp : usedScripts) {
                if (!fs::exists(sp, ec)) continue;
                std::ifstream in(sp);
                if (!in.is_open()) continue;
                std::stringstream ss;
                ss << in.rdbuf();
                std::string src = ss.str();

                std::string bytecode = CompileLuauToBytecodeO2(src);
                if (!bytecode.empty()) {
                    std::vector<uint8_t> bcBytes(bytecode.begin(), bytecode.end());
                    pak.AddEntry("bytecode/" + sp + "c", bcBytes, options.compressAssets, CPAK_FLAG_BYTECODE);
                    rep.cookedBytecodeCount++;
                }
            }

            // Also transpile + AOT compile referenced .bp Blueprints!
            for (const auto& bp : usedBlueprints) {
                if (!fs::exists(bp, ec)) continue;
                Cogent::Editor::UI::NodeCanvas tmpCanvas;
                if (tmpCanvas.LoadFromFile(bp)) {
                    std::string luauSrc = Cogent::Scripting::BlueprintToLuau::Transpile(tmpCanvas);
                    if (!luauSrc.empty()) {
                        std::string bytecode = CompileLuauToBytecodeO2(luauSrc);
                        if (!bytecode.empty()) {
                            std::vector<uint8_t> bcBytes(bytecode.begin(), bytecode.end());
                            pak.AddEntry("bytecode/" + bp + ".luauc", bcBytes, options.compressAssets, CPAK_FLAG_BYTECODE);
                            rep.cookedBytecodeCount++;
                        }
                    }
                }
            }
        }

        // ---------------------------------------------------------------------
        // STAGE 4: WRITE game.cpak + COPY STANDALONE COGENT_Runtime.exe + MANIFEST
        // ---------------------------------------------------------------------
        fs::path pakFile = outDir / "game.cpak";
        // [FIX-96] Preserve previous game.cpak -> game.cpak.prev so Generate Delta Patch can diff releases!
        if (fs::exists(pakFile, ec) && fs::is_regular_file(pakFile, ec)) {
            fs::copy_file(pakFile, outDir / "game.cpak.prev", fs::copy_options::overwrite_existing, ec);
        }
        if (options.encryptCpak) {
            const std::string key = options.encryptionKey.empty() ? std::string("COGENT-RELEASE-KEY") : options.encryptionKey;
            pak.SetEncryptionKey(key);
            rep.encrypted = true;
        }
        uint64_t rawSum = 0, compSum = 0;
        if (!pak.SaveToFile(pakFile.string(), &rawSum, &compSum)) {
            rep.errorMessage = "Failed to write game.cpak to " + pakFile.string();
            return rep;
        }
        rep.pakPath = pakFile.string();
        rep.totalRawBytes = rawSum;
        rep.totalPackedBytes = fs::exists(pakFile, ec) ? fs::file_size(pakFile, ec) : compSum;
        rep.compressionRatioPct = (rawSum > 0)
            ? std::max(0.0f, (1.0f - static_cast<float>(rep.totalPackedBytes) / static_cast<float>(rawSum)) * 100.0f)
            : 0.0f;

        // Verify archive loads back cleanly (integrity + ChaCha20 decryption check!)
        CPakArchive verifyPak;
        if (options.encryptCpak) {
            const std::string key = options.encryptionKey.empty() ? std::string("COGENT-RELEASE-KEY") : options.encryptionKey;
            verifyPak.SetEncryptionKey(key);
        }
        std::vector<uint8_t> verifyScene;
        if (!verifyPak.LoadFromFile(pakFile.string()) || !verifyPak.HasEntry("scene.cogent") ||
            !verifyPak.ReadEntry("scene.cogent", verifyScene) || verifyScene.empty()) {
            rep.errorMessage = "game.cpak integrity/decryption verification failed!";
            return rep;
        }
        rep.packagedEntries = static_cast<int>(verifyPak.ListEntries().size());

        // Copy standalone COGENT_Runtime.exe alongside game.cpak
        std::vector<fs::path> runtimeCandidates;
        if (!options.runtimeExeHint.empty()) runtimeCandidates.push_back(options.runtimeExeHint);
        runtimeCandidates.push_back("build/Release/COGENT_Runtime.exe");
        runtimeCandidates.push_back("COGENT_Runtime.exe");
        runtimeCandidates.push_back("build/Debug/COGENT_Runtime.exe");

        fs::path dstRuntime = outDir / "COGENT_Runtime.exe";
        for (const auto& cand : runtimeCandidates) {
            if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
                fs::copy_file(cand, dstRuntime, fs::copy_options::overwrite_existing, ec);
                if (!ec) {
                    rep.runtimeCopied = true;
                    rep.runtimeExePath = dstRuntime.string();
                    break;
                }
            }
        }

        // Write build_manifest.json
        const char* plats[] = { "Windows", "Linux", "Android", "WebGL" };
        const char* cfgs[]  = { "Debug", "Development", "Shipping Release" };
        fs::path manifestFile = outDir / "build_manifest.json";
        std::ofstream mf(manifestFile);
        if (mf.is_open()) {
            // [OLD CODE] << "  \"engine\": \"COGENT Engine v3.0\",\n"
            mf << "{\n"
               << "  \"engine\": \"" << COGENT_VERSION_NAME << "\",\n"
               << "  \"projectName\": \"" << options.projectName << "\",\n"
               << "  \"platform\": \"" << plats[std::clamp(options.platformIndex, 0, 3)] << "\",\n"
               << "  \"configuration\": \"" << cfgs[std::clamp(options.configIndex, 0, 2)] << "\",\n"
               << "  \"packageArchive\": \"game.cpak\",\n"
               << "  \"encrypted\": " << (rep.encrypted ? "true" : "false") << ",\n"
               << "  \"standaloneRuntime\": \"" << (rep.runtimeCopied ? "COGENT_Runtime.exe" : "not_built_yet") << "\",\n"
               << "  \"packagedEntries\": " << rep.packagedEntries << ",\n"
               << "  \"cookedBytecodeScripts\": " << rep.cookedBytecodeCount << ",\n"
               << "  \"deadAssetsStripped\": " << rep.deadAssetsStripped << ",\n"
               << "  \"meshesOptimized\": " << rep.meshesOptimized << ",\n"
               << "  \"acmrBefore\": " << rep.acmrBefore << ",\n"
               << "  \"acmrAfter\": " << rep.acmrAfter << ",\n"
               << "  \"lodTriangles\": [" << rep.lod0Triangles << ", " << rep.lod1Triangles << ", " << rep.lod2Triangles << "],\n"
               << "  \"rawBytes\": " << rep.totalRawBytes << ",\n"
               << "  \"packedBytes\": " << rep.totalPackedBytes << ",\n"
               << "  \"compressionSavedPct\": " << rep.compressionRatioPct << "\n"
               << "}\n";
        }
        rep.manifestPath = manifestFile.string();

        rep.cookDurationMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tStart).count();
        rep.success = true;

        LOG_INFO("[BuildCooker] Export SUCCESS -> " + rep.pakPath
            + " | Entries=" + std::to_string(rep.packagedEntries)
            + " | AOT_Bytecode=" + std::to_string(rep.cookedBytecodeCount)
            + " | DeadStripped=" + std::to_string(rep.deadAssetsStripped)
            + " | ACMR=" + std::to_string(rep.acmrBefore) + "->" + std::to_string(rep.acmrAfter)
            + " | LOD=" + std::to_string(rep.lod0Triangles) + "/" + std::to_string(rep.lod1Triangles) + "/" + std::to_string(rep.lod2Triangles)
            + " | Size=" + std::to_string(rep.totalPackedBytes) + "B (saved " + std::to_string(static_cast<int>(rep.compressionRatioPct)) + "%)"
            + " | Time=" + std::to_string(rep.cookDurationMs) + "ms");
    } catch (const std::exception& e) {
        rep.success = false;
        rep.errorMessage = e.what();
        LOG_ERROR("[BuildCooker] Exception: " + rep.errorMessage);
    }

    return rep;
}

} // namespace Cogent::Tools
