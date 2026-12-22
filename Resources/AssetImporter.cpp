#define NOMINMAX
#include "AssetImporter.hpp"
#include "BinaryAssetFormat.hpp"
#include "../Core/Logger.hpp"
#include "../Core/RuntimePaths.hpp"

#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <glm/gtc/matrix_transform.hpp>

// Universal zero-bloat loaders
#include "../Vendor/ufbx/ufbx.h"

#define CGLTF_IMPLEMENTATION
#include "../Vendor/cgltf/cgltf.h"

// tinyobjloader implementation already lives in Resources/Model.cpp
#include "tiny_obj_loader.h"

namespace fs = std::filesystem;

namespace Cogent::Resources {

namespace {
    // [FIX-25 / FIX-41 / FIX-47] CMesh Cache Version 4: 76-byte skinned Vertex + SubMesh alphaMode/doubleSided + full ImportedBone bind/inverseBind matrices!
    struct CMeshCacheHeader {
        char     magic[4]     = { 'C', 'M', 'S', 'H' };
        // [OLD CODE] uint32_t version = 2;
        // [OLD CODE] uint32_t version = 3;
        // [OLD CODE] uint32_t version = 4; // 256-bone vertex clamp
        uint32_t version      = 5; // [FIX-102] 512-bone GPU skinning palette (invalidates old 256-clamped .cmesh caches!)
        uint64_t sourceSize   = 0;
        int64_t  sourceMtime  = 0;
        uint32_t vertexCount  = 0;
        uint32_t indexCount   = 0;
        uint32_t subMeshCount = 0;
        uint32_t boneCount    = 0; // [FIX-47] Native skeleton bone count cached directly in .cmesh v4
        float    baseColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float    metallic     = 0.08f;
        float    roughness    = 0.50f;
        uint32_t texPathLen   = 0;
    };

    struct CMeshSubMeshDisk {
        uint32_t firstIndex   = 0;
        uint32_t indexCount   = 0;
        float    baseColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float    metallic     = 0.08f;
        float    roughness    = 0.50f;
        uint8_t  alphaMode    = 0;     // [FIX-47] Preserve Fix-36 Opaque/Cutout/Blend across cache reloads
        uint8_t  doubleSided  = 0;     // [FIX-47] Preserve Fix-36 Double-Sided cloth/dress PSO flag
        uint8_t  pad[2]       = { 0, 0 };
        float    alphaCutoff  = 0.50f; // [FIX-47]
        uint32_t nameLen      = 0;
        uint32_t texPathLen   = 0;
    };

    // [FIX-47] Full skeletal bind/inverse-bind matrix record cached in .cmesh v4 (eliminates bat-wing Identity IBM bug on cache reload!)
    struct CMeshBoneDisk {
        int32_t  parentIndex           = -1;
        float    localRestPos[3]       = { 0.0f, 0.0f, 0.0f };
        float    bindWorldMatrix[16]   = {};
        float    inverseBindMatrix[16] = {};
        uint32_t nameLen               = 0;
    };

    std::string ToLowerStr(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    bool IsImageFileExt(const fs::path& p) {
        std::string ext = ToLowerStr(p.extension().string());
        return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp";
    }

    // [FIX-25] Reject non-albedo utility maps (LightMap, Normal, Ramp, Shadow, Mask, Metal, Rough, SDF)
    bool IsUtilityNonAlbedoName(const std::string& rawName) {
        std::string s = ToLowerStr(rawName);
        static const char* kBadTokens[] = {
            "lightmap", "_lm.", "_lm_", "normal", "_nrm", "_nor.", "_nor_", "bump",
            "_ramp", "ramp_", "shadow", "_mask", "mask_", "_metal", "metalmap",
            "_rough", "roughness", "_spec", "_ao.", "_ao_", "occlusion",
            "emissive", "emission", "_ilm", "_sdf", "facemap", "face_map",
            "_warm", "_cool", "_stocking", "detail_n", "_mra", "_orm", "_arm"
        };
        for (const char* tok : kBadTokens) {
            if (s.find(tok) != std::string::npos) return true;
        }
        return false;
    }

    bool IsPreferredAlbedoName(const std::string& rawName) {
        std::string s = ToLowerStr(rawName);
        static const char* kGoodTokens[] = {
            "_color", "color_", "_diffuse", "diffuse", "_diff", "_basecolor", "base_color",
            "basecolor", "_albedo", "albedo", "_alb", "_col.", "_col_", "_d.", "_bc.", "_maintex"
        };
        for (const char* tok : kGoodTokens) {
            if (s.find(tok) != std::string::npos) return true;
        }
        return false;
    }

    struct FolderTextureIndex {
        std::vector<fs::path> allImages;
        std::unordered_map<std::string, std::string> byFilenameLower; // "body_color.png" -> full path
        std::unordered_map<std::string, std::string> byStemLower;     // "body_color" -> full path

        void scan(const fs::path& modelDir) {
            allImages.clear();
            byFilenameLower.clear();
            byStemLower.clear();

            std::vector<fs::path> roots;
            if (!modelDir.empty()) {
                roots.push_back(modelDir);
                // Also inspect common sibling texture directories (e.g. ../Textures, ../tex, ../Materials)
                fs::path parent = modelDir.parent_path();
                if (!parent.empty() && parent != modelDir) {
                    const char* siblings[] = { "Textures", "textures", "Texture", "texture", "tex", "Tex", "Materials" };
                    for (const char* sb : siblings) {
                        std::error_code ec;
                        if (fs::exists(parent / sb, ec) && fs::is_directory(parent / sb, ec)) {
                            roots.push_back(parent / sb);
                        }
                    }
                }
            }

            for (const auto& root : roots) {
                std::error_code ec;
                if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) continue;
                auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
                auto end = fs::recursive_directory_iterator();
                for (; !ec && it != end; it.increment(ec)) {
                    if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
                    std::error_code fEc;
                    if (!it->is_regular_file(fEc)) continue;
                    fs::path p = it->path();
                    if (!IsImageFileExt(p)) continue;
                    allImages.push_back(p);
                    std::string fn = ToLowerStr(p.filename().string());
                    std::string st = ToLowerStr(p.stem().string());
                    if (byFilenameLower.find(fn) == byFilenameLower.end()) byFilenameLower[fn] = p.string();
                    if (byStemLower.find(st) == byStemLower.end()) byStemLower[st] = p.string();
                }
            }
        }

        // Resolve an explicit texture path/URI from FBX/glTF/OBJ (handles Windows/Unix slashes & .tga -> .png swaps!)
        std::string resolveHint(const fs::path& modelDir, const std::string& rawHint) const {
            if (rawHint.empty()) return "";
            std::string normalized = rawHint;
            std::replace(normalized.begin(), normalized.end(), '\\', '/');
            std::error_code ec;
            fs::path p(normalized);
            if (fs::exists(p, ec) && fs::is_regular_file(p, ec)) return p.string();
            if (!modelDir.empty() && fs::exists(modelDir / p, ec) && fs::is_regular_file(modelDir / p, ec)) {
                return (modelDir / p).string();
            }
            std::string fnLower = ToLowerStr(p.filename().string());
            auto fit = byFilenameLower.find(fnLower);
            if (fit != byFilenameLower.end()) return fit->second;

            // Stem match handles e.g. FBX referencing "Hair_Color.tga" when disk has "Hair_Color.png"!
            std::string stLower = ToLowerStr(p.stem().string());
            auto sit = byStemLower.find(stLower);
            if (sit != byStemLower.end()) return sit->second;

            return "";
        }

        // Smart fuzzy match by material name (e.g. "Avatar_Hair_Mat" -> "Avatar_Hair_Color.png"), strictly rejecting LightMaps!
        std::string resolveByMaterialName(const std::string& matName) const {
            if (matName.empty() || allImages.empty()) return "";

            // Tokenize material name into meaningful lowercase words (>= 3 chars, excluding generic words)
            std::vector<std::string> tokens;
            std::string cur;
            for (char ch : matName) {
                if (std::isalnum(static_cast<unsigned char>(ch))) {
                    cur.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                } else {
                    if (cur.size() >= 3) tokens.push_back(cur);
                    cur.clear();
                }
            }
            if (cur.size() >= 3) tokens.push_back(cur);

            auto isGeneric = [](const std::string& w) {
                return w == "mat" || w == "material" || w == "tex" || w == "texture" ||
                       w == "avatar" || w == "char" || w == "character" || w == "model" ||
                       w == "mesh" || w == "mi" || w == "inst" || w == "shader" || w == "default";
            };

            std::vector<std::string> keyTokens;
            for (const auto& t : tokens) {
                if (!isGeneric(t)) keyTokens.push_back(t);
            }
            if (keyTokens.empty()) keyTokens = tokens;
            if (keyTokens.empty()) return "";

            int bestScore = 0;
            std::string bestPath;
            for (const auto& img : allImages) {
                std::string fn = ToLowerStr(img.filename().string());
                if (IsUtilityNonAlbedoName(fn)) continue;
                int score = 0;
                int matchedKeyTokens = 0;
                for (const auto& kt : keyTokens) {
                    if (fn.find(kt) != std::string::npos) {
                        score += 12 + static_cast<int>(kt.size());
                        matchedKeyTokens++;
                    }
                }
                if (matchedKeyTokens == 0) continue;
                if (IsPreferredAlbedoName(fn)) score += 15;
                if (score > bestScore) {
                    bestScore = score;
                    bestPath = img.string();
                }
            }
            return bestPath;
        }
    };

    std::string GetCacheFilePath(const std::string& sourcePath, float importScale) {
        std::hash<std::string> hasher;
        // [OLD CODE] size_t h = hasher(sourcePath + "@v4@" + std::to_string(static_cast<int>(importScale * 100.0f)));
        size_t h = hasher(sourcePath + "@v5bin@" + std::to_string(static_cast<int>(importScale * 100.0f)));
        char buf[64];
        snprintf(buf, sizeof(buf), "%016llx.cmesh", static_cast<unsigned long long>(h));
        return (Cogent::Core::RuntimePaths::Get().GetMeshCacheDir() / buf).string();
    }

    bool TryLoadCMeshCacheFromPath(const std::string& cachePath, uint64_t expectedSize, int64_t expectedMtime, bool checkSourceMeta,
                                   std::vector<Vertex>& outVerts, std::vector<uint32_t>& outIndices,
                                   std::vector<Model::SubMesh>& outSubMeshes,
                                   std::vector<Model::ImportedBone>& outBones,
                                   glm::vec4& outColor, float& outMetal, float& outRough, std::string& outTexPath) {
        try {
            if (!fs::exists(cachePath)) return false;

            // [FIX-65] Fast Zero-Copy Memory-Mapped Binary Container (.cmesh v5: TLV + Octahedral Normals + Quantized Pos + CRC32!)
            {
                CMeshBinaryData bin{};
                BinaryAssetStats st{};
                if (LoadCMeshBinaryMapped(cachePath, bin, expectedSize, expectedMtime, checkSourceMeta, &st)) {
                    outVerts     = std::move(bin.vertices);
                    outIndices   = std::move(bin.indices);
                    outSubMeshes = std::move(bin.subMeshes);
                    outBones     = std::move(bin.bones);
                    outColor     = bin.baseColor;
                    outMetal     = bin.metallic;
                    outRough     = bin.roughness;
                    outTexPath   = std::move(bin.defaultTexPath);
                    return true;
                }
            }

            // Legacy v4 fallback for older cached files on disk
            std::ifstream in(cachePath, std::ios::binary);
            if (!in.is_open()) return false;

            CMeshCacheHeader hdr{};
            in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
            // [OLD CODE] if (!in || std::memcmp(hdr.magic, "CMSH", 4) != 0 || hdr.version != 2) return false;
            // [OLD CODE] if (!in || std::memcmp(hdr.magic, "CMSH", 4) != 0 || hdr.version != 4) return false;
            if (!in || std::memcmp(hdr.magic, "CMSH", 4) != 0 || hdr.version != 5) return false;

            if (checkSourceMeta) {
                if (hdr.sourceSize != expectedSize || hdr.sourceMtime != expectedMtime) return false;
            }
            if (hdr.vertexCount == 0 || hdr.indexCount == 0 || hdr.subMeshCount > 512 || hdr.boneCount > 4096) return false;

            outVerts.resize(hdr.vertexCount);
            outIndices.resize(hdr.indexCount);
            in.read(reinterpret_cast<char*>(outVerts.data()), sizeof(Vertex) * hdr.vertexCount);
            in.read(reinterpret_cast<char*>(outIndices.data()), sizeof(uint32_t) * hdr.indexCount);
            outTexPath.clear();
            if (hdr.texPathLen > 0 && hdr.texPathLen < 1024) {
                outTexPath.resize(hdr.texPathLen);
                in.read(outTexPath.data(), hdr.texPathLen);
            }
            outSubMeshes.clear();
            outSubMeshes.reserve(hdr.subMeshCount);
            for (uint32_t s = 0; s < hdr.subMeshCount; ++s) {
                CMeshSubMeshDisk sd{};
                in.read(reinterpret_cast<char*>(&sd), sizeof(sd));
                if (!in || sd.nameLen > 512 || sd.texPathLen > 1024) return false;
                Model::SubMesh sm{};
                sm.firstIndex  = sd.firstIndex;
                sm.indexCount  = sd.indexCount;
                sm.baseColor   = glm::vec4(sd.baseColor[0], sd.baseColor[1], sd.baseColor[2], sd.baseColor[3]);
                sm.metallic    = sd.metallic;
                sm.roughness   = sd.roughness;
                sm.alphaMode   = sd.alphaMode;
                sm.alphaCutoff = sd.alphaCutoff;
                sm.doubleSided = (sd.doubleSided != 0);
                if (sd.nameLen > 0) {
                    sm.name.resize(sd.nameLen);
                    in.read(sm.name.data(), sd.nameLen);
                }
                if (sd.texPathLen > 0) {
                    sm.albedoTexPath.resize(sd.texPathLen);
                    in.read(sm.albedoTexPath.data(), sd.texPathLen);
                }
                outSubMeshes.push_back(std::move(sm));
            }

            // [FIX-47] Restore full native skeleton hierarchy + exact bindWorldMatrix & inverseBindMatrix!
            outBones.clear();
            outBones.reserve(hdr.boneCount);
            for (uint32_t bi = 0; bi < hdr.boneCount; ++bi) {
                CMeshBoneDisk bd{};
                in.read(reinterpret_cast<char*>(&bd), sizeof(bd));
                if (!in || bd.nameLen > 512) return false;
                Model::ImportedBone b{};
                b.parentIndex  = bd.parentIndex;
                b.localRestPos = glm::vec3(bd.localRestPos[0], bd.localRestPos[1], bd.localRestPos[2]);
                std::memcpy(&b.bindWorldMatrix[0][0],   bd.bindWorldMatrix,   sizeof(float) * 16);
                std::memcpy(&b.inverseBindMatrix[0][0], bd.inverseBindMatrix, sizeof(float) * 16);
                if (bd.nameLen > 0) {
                    b.name.resize(bd.nameLen);
                    in.read(b.name.data(), bd.nameLen);
                }
                outBones.push_back(std::move(b));
            }
            if (!in) return false;

            outColor = glm::vec4(hdr.baseColor[0], hdr.baseColor[1], hdr.baseColor[2], hdr.baseColor[3]);
            outMetal = hdr.metallic;
            outRough = hdr.roughness;
            return true;
        } catch (...) {
            return false;
        }
    }

    bool TryLoadCMeshCache(const std::string& sourcePath, float importScale,
                           std::vector<Vertex>& outVerts, std::vector<uint32_t>& outIndices,
                           std::vector<Model::SubMesh>& outSubMeshes,
                           std::vector<Model::ImportedBone>& outBones,
                           glm::vec4& outColor, float& outMetal, float& outRough, std::string& outTexPath) {
        if (!BinaryAssetCacheEnabled()) return false;
        try {
            if (!fs::exists(sourcePath)) return false;
            std::string cachePath = GetCacheFilePath(sourcePath, importScale);
            uint64_t curSize  = static_cast<uint64_t>(fs::file_size(sourcePath));
            int64_t  curMtime = static_cast<int64_t>(fs::last_write_time(sourcePath).time_since_epoch().count());
            return TryLoadCMeshCacheFromPath(cachePath, curSize, curMtime, true,
                                             outVerts, outIndices, outSubMeshes, outBones,
                                             outColor, outMetal, outRough, outTexPath);
        } catch (...) {
            return false;
        }
    }

    bool SaveCMeshCacheToPath(const std::string& cachePath, uint64_t sourceSize, int64_t sourceMtime,
                              const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices,
                              const std::vector<Model::SubMesh>& subMeshes,
                              const std::vector<Model::ImportedBone>& bones,
                              const glm::vec4& color, float metal, float rough, const std::string& texPath) {
        if (verts.empty() || indices.empty()) return false;
        // [FIX-65] Write compressed TLV + Octahedral + Quantized + CRC32 binary container (.cmesh)!
        CMeshBinaryData bin{};
        bin.vertices       = verts;
        bin.indices        = indices;
        bin.subMeshes      = subMeshes;
        bin.bones          = bones;
        bin.baseColor      = color;
        bin.metallic       = metal;
        bin.roughness      = rough;
        bin.defaultTexPath = texPath;
        bin.sourceSize     = sourceSize;
        bin.sourceMtime    = sourceMtime;
        return SaveCMeshBinary(cachePath, bin, nullptr);
    }

    void SaveCMeshCache(const std::string& sourcePath, float importScale,
                        const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices,
                        const std::vector<Model::SubMesh>& subMeshes,
                        const std::vector<Model::ImportedBone>& bones,
                        const glm::vec4& color, float metal, float rough, const std::string& texPath) {
        if (!BinaryAssetCacheEnabled()) return;
        try {
            if (verts.empty() || indices.empty() || !fs::exists(sourcePath)) return;
            std::string cachePath = GetCacheFilePath(sourcePath, importScale);
            uint64_t srcSize  = static_cast<uint64_t>(fs::file_size(sourcePath));
            int64_t  srcMtime = static_cast<int64_t>(fs::last_write_time(sourcePath).time_since_epoch().count());
            SaveCMeshCacheToPath(cachePath, srcSize, srcMtime, verts, indices, subMeshes, bones, color, metal, rough, texPath);
        } catch (...) {}
    }

    uint32_t UploadEmbeddedOrDiskTexture(
        GraphicsDevice& device,
        AssetRegistry& registry,
        std::vector<std::unique_ptr<Texture>>& loadedTextures,
        const unsigned char* embeddedData,
        size_t embeddedSize,
        const std::string& diskPath,
        const std::string& label,
        bool isSRGB = true)
    {
        if (embeddedData && embeddedSize > 0) {
            uint32_t existing = registry.findTextureByPath(label);
            if (existing != 0) return existing;
            auto tex = std::make_unique<Texture>();
            if (tex->loadFromMemory(device.getDevice(), device.getPhysicalDevice(), device.getCommandPool(), device.getGraphicsQueue(),
                                    embeddedData, embeddedSize, label, isSRGB)) {
                uint32_t slot = registry.registerTexture(label, label, tex->getImageView(), tex->getSampler());
                loadedTextures.push_back(std::move(tex));
                return slot;
            }
        }
        if (!diskPath.empty() && fs::exists(diskPath)) {
            uint32_t existing = registry.findTextureByPath(diskPath);
            if (existing != 0) return existing;
            auto tex = std::make_unique<Texture>();
            tex->load(device.getDevice(), device.getPhysicalDevice(), device.getCommandPool(), device.getGraphicsQueue(), diskPath, isSRGB);
            if (!tex->isLoadedFromFallback() && tex->getImageView() != VK_NULL_HANDLE) {
                uint32_t slot = registry.registerTexture(fs::path(diskPath).filename().string(), diskPath, tex->getImageView(), tex->getSampler());
                loadedTextures.push_back(std::move(tex));
                return slot;
            }
        }
        return 0;
    }

    struct ImportedMaterialSlot {
        std::string name;
        glm::vec4   baseColor = glm::vec4(1.0f);
        float       metallic  = 0.08f;
        float       roughness = 0.50f;
        uint32_t    texSlot   = 0;
        uint32_t    materialID = 0;
        uint8_t     alphaMode   = 0;     // [FIX-36] 0=Opaque, 1=AlphaCutout, 2=AlphaBlend
        float       alphaCutoff = 0.5f;  // [FIX-36]
        bool        doubleSided = false; // [FIX-36]
        std::string diskTexPath;
        bool        usedEmbeddedTexture = false;
    };

    // [FIX-36] Smart Per-Material AlphaMode & DoubleSided Classification (HoYoverse/HSR/Genshin & Standard PBR Safe!)
    // CRITICAL: In HSR/Genshin FBX models, Face_Color / Body_Color / Hair_Color pack blush/shadow/emission masks into Alpha (often 0.0!).
    // Therefore Face/Body/Skin/Eye/Hair-solid MUST stay Opaque (alphaMode=0) unless explicitly an eyelash/lace/foliage cutout card!
    // Meanwhile anime dresses/skirts/capes/ribbons/cloth (often packed inside Mat_Body / Mat_Cloth / Mat_Hair) need doubleSided=true!
    void ClassifyMaterialRenderMode(
        const std::string& matName,
        const std::string& texPath,
        bool isSkinnedOrMultiMatCharacter,
        bool hasExplicitSeparateOpacityMap,
        uint8_t& outAlphaMode,
        bool& outDoubleSided)
    {
        std::string s = matName + " " + fs::path(texPath).filename().string();
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        auto hasAny = [&](std::initializer_list<const char*> keys) {
            for (const char* k : keys) {
                if (s.find(k) != std::string::npos) return true;
            }
            return false;
        };

        // 1. Face / Skin / Eye / Mouth / Brow are ALWAYS Opaque (never alpha-discard HSR Face_D!)
        bool isFaceOrSkin = hasAny({ "face", "skin", "head", "eye_", "_eye", "eyeball", "iris", "pupil", "mouth", "teeth", "tongue", "brow" });
        bool isCutoutCard = hasAny({ "eyelash", "lash", "lace", "foliage", "leaf", "leaves", "grass", "bush", "tree_branch", "alpha_cut", "cutout", "feather", "veil" });

        if (!isFaceOrSkin && (hasExplicitSeparateOpacityMap || isCutoutCard)) {
            outAlphaMode = 1; // Explicit AlphaCutout
        } else {
            outAlphaMode = 0; // Opaque (protects HSR Face_Color & Body_Color alpha mask channels!)
        }

        // 2. Thin cloth, skirts, dresses, capes, hair strands, foliage, and skinned anime character parts -> Double-Sided!
        bool isThinSurface = hasAny({
            "skirt", "dress", "cloth", "cape", "cloak", "ribbon", "sleeve", "coat", "collar",
            "scarf", "shawl", "apron", "sash", "hair", "ponytail", "bang", "braid", "lash",
            "lace", "veil", "wing", "feather", "leaf", "leaves", "foliage", "fabric", "tassel",
            "petal", "body", "avatar", "outfit", "garment", "frill", "mantle", "tunic"
        });
        outDoubleSided = isThinSurface || isSkinnedOrMultiMatCharacter;
    }

    struct GeometryBucket {
        std::vector<Vertex>   verts;
        std::vector<uint32_t> indices;
    };

    // [FIX-41] Sort bone weight pairs descending, keep top 4 influences, and normalize sum to 1.0
    void AssignTop4BoneWeights(Vertex& v, std::vector<std::pair<int, float>>& pairs) {
        if (pairs.empty()) return;
        std::sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        int   idx[4] = { -1, -1, -1, -1 };
        float w[4]   = { 0.0f, 0.0f, 0.0f, 0.0f };
        float sum    = 0.0f;
        size_t cnt   = std::min<size_t>(4, pairs.size());
        for (size_t k = 0; k < cnt; ++k) {
            if (pairs[k].first < 0 || pairs[k].second <= 1e-6f) continue;
            idx[k] = std::min(pairs[k].first, static_cast<int>(MAX_SKIN_BONES_PER_ACTOR - 1));
            w[k]   = pairs[k].second;
            sum   += w[k];
        }
        if (sum > 1e-6f) {
            float inv = 1.0f / sum;
            v.boneIndices = glm::ivec4(idx[0], idx[1], idx[2], idx[3]);
            v.boneWeights = glm::vec4(w[0] * inv, w[1] * inv, w[2] * inv, w[3] * inv);
        }
    }

    glm::mat4 UfbxMatrixToGlmScaled(const ufbx_matrix& m, float scalePos) {
        glm::mat4 out(1.0f);
        out[0] = glm::vec4(static_cast<float>(m.m00), static_cast<float>(m.m10), static_cast<float>(m.m20), 0.0f);
        out[1] = glm::vec4(static_cast<float>(m.m01), static_cast<float>(m.m11), static_cast<float>(m.m21), 0.0f);
        out[2] = glm::vec4(static_cast<float>(m.m02), static_cast<float>(m.m12), static_cast<float>(m.m22), 0.0f);
        out[3] = glm::vec4(static_cast<float>(m.m03) * scalePos, static_cast<float>(m.m13) * scalePos, static_cast<float>(m.m23) * scalePos, 1.0f);
        return out;
    }

    // Flatten per-material geometry buckets into a single GPU vertex/index buffer with exact SubMesh ranges
    void FlattenBucketsToModel(
        const std::vector<ImportedMaterialSlot>& matSlots,
        const std::vector<GeometryBucket>& buckets,
        std::vector<Vertex>& outVerts,
        std::vector<uint32_t>& outIndices,
        std::vector<Model::SubMesh>& outSubMeshes,
        std::vector<uint32_t>* outBucketBaseVert = nullptr)
    {
        outVerts.clear();
        outIndices.clear();
        outSubMeshes.clear();
        if (outBucketBaseVert) outBucketBaseVert->assign(buckets.size(), 0u);

        size_t totalV = 0, totalI = 0;
        for (const auto& b : buckets) { totalV += b.verts.size(); totalI += b.indices.size(); }
        outVerts.reserve(totalV);
        outIndices.reserve(totalI);

        for (size_t bi = 0; bi < buckets.size(); ++bi) {
            const auto& b = buckets[bi];
            if (b.indices.empty()) continue;

            uint32_t baseV = static_cast<uint32_t>(outVerts.size());
            if (outBucketBaseVert) (*outBucketBaseVert)[bi] = baseV;
            uint32_t firstI = static_cast<uint32_t>(outIndices.size());

            outVerts.insert(outVerts.end(), b.verts.begin(), b.verts.end());
            for (uint32_t idx : b.indices) {
                outIndices.push_back(baseV + idx);
            }

            Model::SubMesh sm{};
            sm.firstIndex = firstI;
            sm.indexCount = static_cast<uint32_t>(b.indices.size());
            if (bi < matSlots.size()) {
                sm.materialID    = matSlots[bi].materialID;
                sm.baseColor     = matSlots[bi].baseColor;
                sm.metallic      = matSlots[bi].metallic;
                sm.roughness     = matSlots[bi].roughness;
                sm.alphaMode     = matSlots[bi].alphaMode;
                sm.alphaCutoff   = matSlots[bi].alphaCutoff;
                sm.doubleSided   = matSlots[bi].doubleSided;
                sm.name          = matSlots[bi].name;
                sm.albedoTexPath = matSlots[bi].diskTexPath;
            }
            outSubMeshes.push_back(std::move(sm));
        }
    }
} // anonymous namespace

std::string AssetImporter::ToLowerExt(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

bool AssetImporter::IsMeshExtension(const std::string& path) {
    std::string ext = ToLowerExt(path);
    return (ext == ".fbx" || ext == ".gltf" || ext == ".glb" || ext == ".obj");
}

bool AssetImporter::IsTextureExtension(const std::string& path) {
    std::string ext = ToLowerExt(path);
    return (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp" || ext == ".hdr");
}

void AssetImporter::GenerateMissingNormals(std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices) {
    for (auto& v : vertices) v.normal = glm::vec3(0.0f);
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        uint32_t i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) continue;
        glm::vec3 e1 = vertices[i1].pos - vertices[i0].pos;
        glm::vec3 e2 = vertices[i2].pos - vertices[i0].pos;
        glm::vec3 fn = glm::cross(e1, e2);
        vertices[i0].normal += fn;
        vertices[i1].normal += fn;
        vertices[i2].normal += fn;
    }
    for (auto& v : vertices) {
        float len = glm::length(v.normal);
        v.normal = (len > 1e-6f) ? (v.normal / len) : glm::vec3(0.0f, 0.0f, 1.0f);
    }
}

ImportResult AssetImporter::ImportAsset(
    GraphicsDevice& device,
    AssetRegistry& registry,
    std::vector<Model>& meshes,
    std::vector<std::unique_ptr<Texture>>& loadedTextures,
    const std::string& filepath,
    float importScale)
{
    if (IsTextureExtension(filepath)) {
        return ImportTexture(device, registry, loadedTextures, filepath);
    }
    if (IsMeshExtension(filepath)) {
        return ImportMesh(device, registry, meshes, loadedTextures, filepath, importScale);
    }
    ImportResult r{};
    r.sourcePath = filepath;
    r.errorMessage = "Unsupported file format: " + ToLowerExt(filepath) + " (Supported: .fbx, .gltf, .glb, .obj, .png, .jpg, .tga)";
    LOG_WARN("AssetImporter: " + r.errorMessage);
    return r;
}

ImportResult AssetImporter::ImportTexture(
    GraphicsDevice& device,
    AssetRegistry& registry,
    std::vector<std::unique_ptr<Texture>>& loadedTextures,
    const std::string& filepath)
{
    ImportResult res{};
    res.isTexture = true;
    res.sourcePath = filepath;
    res.assetName = fs::path(filepath).filename().string();

    if (!fs::exists(filepath)) {
        res.errorMessage = "Texture file not found: " + filepath;
        LOG_ERROR("AssetImporter: " + res.errorMessage);
        return res;
    }

    uint32_t slot = registry.findTextureByPath(filepath);
    if (slot == 0) {
        auto tex = std::make_unique<Texture>();
        tex->load(device.getDevice(), device.getPhysicalDevice(), device.getCommandPool(), device.getGraphicsQueue(), filepath);
        if (tex->isLoadedFromFallback() || tex->getImageView() == VK_NULL_HANDLE) {
            res.errorMessage = "Failed to decode texture image: " + filepath;
            LOG_ERROR("AssetImporter: " + res.errorMessage);
            return res;
        }
        slot = registry.registerTexture(res.assetName, filepath, tex->getImageView(), tex->getSampler());
        loadedTextures.push_back(std::move(tex));
    }

    MaterialAsset mat{};
    mat.name = "M_" + fs::path(filepath).stem().string();
    mat.albedoTexIndex = slot;
    mat.baseColorTint = glm::vec4(1.0f);
    uint32_t matId = registry.registerMaterial(mat);

    res.success = true;
    res.texSlot = slot;
    res.materialID = matId;
    res.albedoTexPath = filepath;
    LOG_INFO("AssetImporter: Imported Texture '" + res.assetName + "' -> Bindless Slot #" + std::to_string(slot) + ", Material #" + std::to_string(matId));
    return res;
}

ImportResult AssetImporter::ImportMesh(
    GraphicsDevice& device,
    AssetRegistry& registry,
    std::vector<Model>& meshes,
    std::vector<std::unique_ptr<Texture>>& loadedTextures,
    const std::string& filepath,
    float importScale)
{
    ImportResult res{};
    res.isTexture  = false;
    res.sourcePath = filepath;
    res.assetName  = fs::path(filepath).stem().string();

    if (!fs::exists(filepath)) {
        res.errorMessage = "Mesh file not found: " + filepath;
        LOG_ERROR("AssetImporter: " + res.errorMessage);
        return res;
    }

    // Reuse already-loaded mesh in current session (zero duplicate VRAM!)
    int existingId = registry.findMeshByPath(filepath);
    if (existingId >= 0 && existingId < static_cast<int>(meshes.size())) {
        res.success = true;
        res.meshID = existingId;
        const auto& subs = meshes[existingId].getSubMeshes();
        res.subMeshCount = std::max<uint32_t>(1u, static_cast<uint32_t>(subs.size()));
        res.materialID = subs.empty() ? 0u : subs[0].materialID;
        res.vertexCount = static_cast<uint32_t>(meshes[existingId].getVertices().size());
        res.indexCount  = static_cast<uint32_t>(meshes[existingId].getIndices().size());
        res.loadedFromCache = true;
        return res;
    }

    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<Model::SubMesh> subMeshes;
    std::vector<Model::ImportedBone> importedBones; // [FIX-32] Native FBX/glTF skeleton joints
    std::vector<Model::MorphTarget>  importedMorphs; // [FIX-57] Native FBX/glTF Morph Targets (Blendshapes)
    glm::vec4 baseColor(1.0f);
    float metallic = 0.08f;
    float roughness = 0.50f;
    std::string albedoTexDiskPath;
    uint32_t albedoTexSlot = 0;
    uint32_t loadedTexCount = 0;
    bool hasAnyNormal = false;
    bool usedEmbeddedTextures = false;

    std::string ext = ToLowerExt(filepath);
    fs::path baseDir = fs::path(filepath).parent_path();

    // 0. [FIX-47] Try Fast Binary Cache (.cmesh v4 — includes full bind/inverseBind matrices + SubMesh alphaMode/doubleSided!)
    // [OLD CODE] if (TryLoadCMeshCache(filepath, importScale, vertices, indices, subMeshes, baseColor, metallic, roughness, albedoTexDiskPath)) {
    if (TryLoadCMeshCache(filepath, importScale, vertices, indices, subMeshes, importedBones, baseColor, metallic, roughness, albedoTexDiskPath)) {
        res.loadedFromCache = true;
        for (auto& sm : subMeshes) {
            uint32_t slot = 0;
            if (!sm.albedoTexPath.empty()) {
                slot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, nullptr, 0, sm.albedoTexPath, sm.albedoTexPath, true);
                if (slot != 0) {
                    if (albedoTexSlot == 0) albedoTexSlot = slot;
                    loadedTexCount++;
                }
            }
            MaterialAsset ma{};
            ma.name           = "M_" + (sm.name.empty() ? res.assetName : sm.name);
            ma.albedoTexIndex = slot;
            ma.baseColorTint  = sm.baseColor;
            ma.alphaMode      = sm.alphaMode;   // [FIX-47] Restore Fix-36 Face/Cloth alphaMode on cache hit!
            ma.alphaCutoff    = sm.alphaCutoff; // [FIX-47]
            ma.doubleSided    = sm.doubleSided; // [FIX-47] Restore Fix-36 doubleSided PSO on cache hit!
            sm.materialID     = registry.registerMaterial(ma);
        }
        if (albedoTexSlot == 0 && !albedoTexDiskPath.empty()) {
            albedoTexSlot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, nullptr, 0, albedoTexDiskPath, albedoTexDiskPath, true);
            if (albedoTexSlot != 0) loadedTexCount++;
        }
        hasAnyNormal = true;

        /* [OLD CODE - Fix-32 lightweight skeleton re-read left bindWorldMatrix & inverseBindMatrix at Identity, causing bat-wing skin deformation on cached FBX/glTF models! Now full importedBones are stored directly in .cmesh v4!]
        if (ext == ".fbx") {
            ufbx_load_opts skOpts{};
            skOpts.target_axes = ufbx_axes_right_handed_z_up;
            skOpts.target_unit_meters = 1.0f;
            ...
        } else if (ext == ".gltf" || ext == ".glb") { ... }
        */
    }
    // ========================================================================
    // 1. FBX LOADER (ufbx — Multi-Material SubMeshes, PBR + True Skinning!)
    // ========================================================================
    else if (ext == ".fbx") {
        ufbx_load_opts opts{};
        opts.target_axes        = ufbx_axes_right_handed_z_up;
        opts.target_unit_meters = 1.0f;
        // [FIX-47] Bake Z-up axis conversion & cm->m unit scale directly into geometry, node transforms, and skin clusters!
        // Prevents root_node-only 0.01 scale mismatch between mesh vertices and animation tracks!
        opts.space_conversion   = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
        opts.generate_missing_normals = true;
        opts.use_blender_pbr_material = true; // [FIX-25] Unpack Blender/Unity PBR materials cleanly

        ufbx_error err{};
        ufbx_scene* scene = ufbx_load_file(filepath.c_str(), &opts, &err);
        if (!scene) {
            res.errorMessage = std::string("ufbx error: ") + err.description.data;
            LOG_ERROR("AssetImporter: " + res.errorMessage);
            return res;
        }

        FolderTextureIndex texIndex;
        texIndex.scan(baseDir);

        // Extract ALL materials in scene with smart Albedo resolution + anti-LightMap protection
        std::unordered_map<const ufbx_material*, size_t> matPtrToSlot;
        std::vector<ImportedMaterialSlot> matSlots;
        std::vector<GeometryBucket> buckets;

        auto ensureDefaultSlot = [&]() -> size_t {
            if (!matSlots.empty()) return 0;
            ImportedMaterialSlot def{};
            def.name = res.assetName + "_Default";
            matSlots.push_back(def);
            buckets.emplace_back();
            return 0;
        };

        auto findBestUfbxAlbedoTexture = [](const ufbx_material* m) -> const ufbx_texture* {
            if (!m) return nullptr;
            auto isAcceptable = [](const ufbx_texture* t) -> bool {
                if (!t) return false;
                if (t->filename.length > 0 && IsUtilityNonAlbedoName(t->filename.data)) return false;
                return true;
            };
            if (isAcceptable(m->pbr.base_color.texture)) return m->pbr.base_color.texture;
            if (isAcceptable(m->fbx.diffuse_color.texture)) return m->fbx.diffuse_color.texture;
            // Fallback: scan custom material texture properties (Unity _MainTex, _BaseMap, etc.)
            for (size_t ti = 0; ti < m->textures.count; ++ti) {
                const auto& mt = m->textures.data[ti];
                if (!mt.texture) continue;
                std::string prop = ToLowerStr(mt.material_prop.length > 0 ? mt.material_prop.data : "");
                if (prop.find("maintex") != std::string::npos || prop.find("basemap") != std::string::npos ||
                    prop.find("basecolor") != std::string::npos || prop.find("diffuse") != std::string::npos ||
                    prop.find("albedo") != std::string::npos || prop.find("color") != std::string::npos) {
                    if (isAcceptable(mt.texture)) return mt.texture;
                }
            }
            if (m->pbr.base_color.texture) return m->pbr.base_color.texture;
            if (m->fbx.diffuse_color.texture) return m->fbx.diffuse_color.texture;
            return nullptr;
        };

        for (size_t mi = 0; mi < scene->materials.count; ++mi) {
            const ufbx_material* m = scene->materials.data[mi];
            if (!m) continue;
            ImportedMaterialSlot slot{};
            slot.name = (m->name.length > 0) ? std::string(m->name.data, m->name.length) : (res.assetName + "_Mat" + std::to_string(mi));

            if (m->pbr.base_color.has_value) {
                slot.baseColor = glm::vec4(
                    static_cast<float>(m->pbr.base_color.value_vec4.x),
                    static_cast<float>(m->pbr.base_color.value_vec4.y),
                    static_cast<float>(m->pbr.base_color.value_vec4.z),
                    1.0f
                );
            } else if (m->fbx.diffuse_color.has_value) {
                slot.baseColor = glm::vec4(
                    static_cast<float>(m->fbx.diffuse_color.value_vec4.x),
                    static_cast<float>(m->fbx.diffuse_color.value_vec4.y),
                    static_cast<float>(m->fbx.diffuse_color.value_vec4.z),
                    1.0f
                );
            }
            if (m->pbr.metalness.has_value) slot.metallic = std::clamp(static_cast<float>(m->pbr.metalness.value_real), 0.0f, 1.0f);
            if (m->pbr.roughness.has_value) slot.roughness = std::clamp(static_cast<float>(m->pbr.roughness.value_real), 0.08f, 1.0f);

            const ufbx_texture* tex = findBestUfbxAlbedoTexture(m);
            const unsigned char* embData = nullptr;
            size_t embSize = 0;
            std::string diskPath;
            std::string label = res.assetName + "_" + slot.name;

            if (tex) {
                if (tex->content.data && tex->content.size > 0) {
                    bool skipEmb = (tex->filename.length > 0 && IsUtilityNonAlbedoName(tex->filename.data));
                    if (!skipEmb) {
                        embData = reinterpret_cast<const unsigned char*>(tex->content.data);
                        embSize = tex->content.size;
                    }
                }
                if (tex->filename.length > 0) {
                    diskPath = texIndex.resolveHint(baseDir, std::string(tex->filename.data, tex->filename.length));
                }
                if (diskPath.empty() && tex->relative_filename.length > 0) {
                    diskPath = texIndex.resolveHint(baseDir, std::string(tex->relative_filename.data, tex->relative_filename.length));
                }
            }
            // If FBX had no valid texture link or pointed at a LightMap, search folder recursively by material name!
            if (embData == nullptr && (diskPath.empty() || IsUtilityNonAlbedoName(diskPath))) {
                std::string fuzzy = texIndex.resolveByMaterialName(slot.name);
                if (!fuzzy.empty()) diskPath = fuzzy;
            }

            slot.diskTexPath = diskPath;
            slot.texSlot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, embData, embSize, diskPath, label, true);

            // [FIX-36] Classify AlphaMode & DoubleSided safely for HSR/Genshin & standard FBX assets
            const bool isCharacterModel = (scene->skin_deformers.count > 0 || scene->materials.count > 1);
            const ufbx_texture* opTex = m->pbr.opacity.texture ? m->pbr.opacity.texture : m->fbx.transparency_color.texture;
            const bool hasSeparateOpacity = (opTex != nullptr && opTex != tex);
            ClassifyMaterialRenderMode(slot.name, diskPath, isCharacterModel, hasSeparateOpacity, slot.alphaMode, slot.doubleSided);

            if (slot.texSlot != 0) {
                slot.usedEmbeddedTexture = (embData != nullptr && embSize > 0);
                if (slot.usedEmbeddedTexture) usedEmbeddedTextures = true;
                // Avoid dark Maya/FBX scalar diffuse color crushing a real Albedo texture!
                float maxCh = std::max({ slot.baseColor.r, slot.baseColor.g, slot.baseColor.b });
                if (maxCh < 0.15f || !m->pbr.base_color.has_value) {
                    slot.baseColor = glm::vec4(1.0f);
                }
                MaterialAsset ma{};
                ma.name           = "M_" + slot.name;
                ma.albedoTexIndex = slot.texSlot;
                ma.baseColorTint  = slot.baseColor;
                ma.alphaMode      = slot.alphaMode;
                ma.alphaCutoff    = slot.alphaCutoff;
                ma.doubleSided    = slot.doubleSided;
                slot.materialID   = registry.registerMaterial(ma);
                loadedTexCount++;
                if (albedoTexSlot == 0) {
                    albedoTexSlot = slot.texSlot;
                    albedoTexDiskPath = diskPath;
                }
            } else {
                MaterialAsset ma{};
                ma.name           = "M_" + slot.name;
                ma.albedoTexIndex = 0;
                ma.baseColorTint  = slot.baseColor;
                ma.alphaMode      = slot.alphaMode;
                ma.alphaCutoff    = slot.alphaCutoff;
                ma.doubleSided    = slot.doubleSided;
                slot.materialID   = registry.registerMaterial(ma);
            }

            size_t slotIdx = matSlots.size();
            matPtrToSlot[m] = slotIdx;
            matSlots.push_back(std::move(slot));
            buckets.emplace_back();
        }
        if (!matSlots.empty()) {
            baseColor = matSlots[0].baseColor;
            metallic  = matSlots[0].metallic;
            roughness = matSlots[0].roughness;
        }

        // [FIX-32 / FIX-41 / FIX-47] Extract Native FBX Skeleton Hierarchy + True Skin-Cluster geometry_to_bone Inverse Bind Matrices!
        std::vector<const ufbx_node*> fbxBoneNodes;
        std::unordered_map<const ufbx_node*, int> fbxBoneNodeToIdx;
        struct BoneClusterBindRef {
            const ufbx_skin_cluster* cluster  = nullptr;
            const ufbx_node*         meshNode = nullptr;
        };
        std::unordered_map<const ufbx_node*, BoneClusterBindRef> boneClusterBind;
        {
            auto addBoneNode = [&](const ufbx_node* n) {
                if (!n || fbxBoneNodeToIdx.count(n)) return;
                fbxBoneNodeToIdx[n] = static_cast<int>(fbxBoneNodes.size());
                fbxBoneNodes.push_back(n);
            };
            // First scan mesh nodes so each skin cluster knows the exact mesh node->geometry_to_world that baked its vertices!
            for (size_t ni = 0; ni < scene->nodes.count; ++ni) {
                const ufbx_node* mNode = scene->nodes.data[ni];
                if (!mNode || !mNode->mesh) continue;
                const ufbx_mesh* m = mNode->mesh;
                for (size_t di = 0; di < m->skin_deformers.count; ++di) {
                    const ufbx_skin_deformer* sd = m->skin_deformers.data[di];
                    if (!sd) continue;
                    for (size_t ci = 0; ci < sd->clusters.count; ++ci) {
                        const ufbx_skin_cluster* cl = sd->clusters.data[ci];
                        if (cl && cl->bone_node) {
                            addBoneNode(cl->bone_node);
                            if (boneClusterBind.find(cl->bone_node) == boneClusterBind.end()) {
                                boneClusterBind[cl->bone_node] = { cl, mNode };
                            }
                        }
                    }
                }
            }
            for (size_t di = 0; di < scene->skin_deformers.count; ++di) {
                const ufbx_skin_deformer* sd = scene->skin_deformers.data[di];
                if (!sd) continue;
                for (size_t ci = 0; ci < sd->clusters.count; ++ci) {
                    if (sd->clusters.data[ci] && sd->clusters.data[ci]->bone_node) addBoneNode(sd->clusters.data[ci]->bone_node);
                }
            }
            for (size_t ni = 0; ni < scene->nodes.count; ++ni) {
                const ufbx_node* n = scene->nodes.data[ni];
                if (n && n->bone) addBoneNode(n);
            }
            importedBones.reserve(fbxBoneNodes.size());
            auto mat4AllFinite = [](const glm::mat4& m) -> bool {
                for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) {
                    if (!std::isfinite(m[c][r])) return false;
                }
                return true;
            };
            for (const ufbx_node* n : fbxBoneNodes) {
                Model::ImportedBone b{};
                b.name = (n->name.length > 0) ? std::string(n->name.data, n->name.length) : "Bone";

                // [FIX-47] Prefer ufbx_skin_cluster::geometry_to_bone matched to mesh geometry_to_world
                // so Vertex::pos (baked in world space) and inverseBindMatrix share the exact same bind frame!
                bool usedClusterIBM = false;
                auto bit = boneClusterBind.find(n);
                if (bit != boneClusterBind.end() && bit->second.cluster && bit->second.meshNode) {
                    const ufbx_skin_cluster* cl = bit->second.cluster;
                    const ufbx_node* mNode      = bit->second.meshNode;
                    ufbx_matrix invGeo          = ufbx_matrix_invert(&mNode->geometry_to_world);
                    ufbx_matrix worldToBone     = ufbx_matrix_mul(&cl->geometry_to_bone, &invGeo);
                    glm::mat4 ibm               = UfbxMatrixToGlmScaled(worldToBone, importScale);
                    float detIbm                = glm::determinant(glm::mat3(ibm));
                    if (mat4AllFinite(ibm) && std::abs(detIbm) > 1e-7f) {
                        glm::mat4 bw = glm::inverse(ibm);
                        if (mat4AllFinite(bw)) {
                            b.inverseBindMatrix = ibm;
                            b.bindWorldMatrix   = bw;
                            usedClusterIBM      = true;
                        }
                    }
                }
                if (!usedClusterIBM) {
                    // [OLD CODE - Fix-41 fallback for unskinned/helper bones without a ufbx_skin_cluster]
                    b.bindWorldMatrix = UfbxMatrixToGlmScaled(n->node_to_world, importScale);
                    float det = glm::determinant(glm::mat3(b.bindWorldMatrix));
                    b.inverseBindMatrix = (std::abs(det) > 1e-7f) ? glm::inverse(b.bindWorldMatrix) : glm::mat4(1.0f);
                }
                b.localRestPos = glm::vec3(b.bindWorldMatrix[3]);
                const ufbx_node* p = n->parent;
                while (p) {
                    auto it = fbxBoneNodeToIdx.find(p);
                    if (it != fbxBoneNodeToIdx.end()) { b.parentIndex = it->second; break; }
                    p = p->parent;
                }
                importedBones.push_back(std::move(b));
            }
        }

        std::vector<uint32_t> triIndices(64);
        // [FIX-57] Track FBX per-vertex morph deltas (bucketIdx, localVertIdx, posDelta, nrmDelta) keyed by blendshape name
        struct PendingMorphEntry { size_t bucketIdx; uint32_t localVert; glm::vec3 dPos; glm::vec3 dNrm; };
        std::unordered_map<std::string, std::vector<PendingMorphEntry>> pendingFbxMorphs;
        std::vector<std::string> pendingFbxMorphOrder;

        std::vector<std::pair<int, float>> vtxWeightScratch;
        vtxWeightScratch.reserve(8);
        auto appendFbxFace = [&](const ufbx_mesh* mesh, const ufbx_matrix& geoToWorld, const ufbx_matrix& normalMat,
                                 const ufbx_skin_deformer* skinDef, const std::vector<int>& clusterToBoneIdx,
                                 const std::vector<std::pair<std::string, const ufbx_blend_shape*>>& meshShapes,
                                 const std::vector<std::unordered_map<uint32_t, uint32_t>>& shapeVertLookup,
                                 ufbx_face face, size_t bucketIdx) {
            if (face.num_indices < 3) return;
            size_t maxTris = face.num_indices - 2;
            if (triIndices.size() < maxTris * 3) triIndices.resize(maxTris * 3);

            uint32_t numTris = ufbx_triangulate_face(triIndices.data(), triIndices.size(), mesh, face);
            auto& b = buckets[bucketIdx];
            for (uint32_t ti = 0; ti < numTris * 3; ++ti) {
                uint32_t idx = triIndices[ti];
                Vertex v{};
                ufbx_vec3 wp = ufbx_transform_position(&geoToWorld, ufbx_get_vertex_vec3(&mesh->vertex_position, idx));
                v.pos = glm::vec3(static_cast<float>(wp.x), static_cast<float>(wp.y), static_cast<float>(wp.z)) * importScale;

                if (mesh->vertex_normal.exists) {
                    ufbx_vec3 wn = ufbx_transform_direction(&normalMat, ufbx_get_vertex_vec3(&mesh->vertex_normal, idx));
                    glm::vec3 n(static_cast<float>(wn.x), static_cast<float>(wn.y), static_cast<float>(wn.z));
                    float nl = glm::length(n);
                    v.normal = (nl > 1e-6f) ? (n / nl) : glm::vec3(0.0f, 0.0f, 1.0f);
                    hasAnyNormal = true;
                } else {
                    v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
                }

                if (mesh->vertex_uv.exists) {
                    ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, idx);
                    v.texCoord = glm::vec2(static_cast<float>(uv.x), 1.0f - static_cast<float>(uv.y));
                }
                // [OLD CODE - Fix-25: Anime/HSR/Unity Toon meshes store red/green outline & ramp masks in vertex_color!]
                v.color = glm::vec3(1.0f);

                const uint32_t outLocalVert = static_cast<uint32_t>(b.verts.size());

                // [FIX-41] Extract top-4 normalized GPU Linear Blend Skinning weights from ufbx_skin_deformer!
                if (skinDef && idx < mesh->vertex_indices.count) {
                    uint32_t origVertIdx = mesh->vertex_indices.data[idx];
                    if (origVertIdx < skinDef->vertices.count) {
                        const ufbx_skin_vertex& sv = skinDef->vertices.data[origVertIdx];
                        if (sv.num_weights > 0) {
                            vtxWeightScratch.clear();
                            for (uint32_t wi = 0; wi < sv.num_weights; ++wi) {
                                uint32_t wOff = sv.weight_begin + wi;
                                if (wOff >= skinDef->weights.count) break;
                                const ufbx_skin_weight& sw = skinDef->weights.data[wOff];
                                if (sw.cluster_index < clusterToBoneIdx.size()) {
                                    int bi = clusterToBoneIdx[sw.cluster_index];
                                    if (bi >= 0 && sw.weight > 1e-6) {
                                        vtxWeightScratch.emplace_back(bi, static_cast<float>(sw.weight));
                                    }
                                }
                            }
                            AssignTop4BoneWeights(v, vtxWeightScratch);
                        }
                    }
                }

                // [FIX-57] Extract sparse FBX Blendshape / Morph Target deltas for this vertex!
                if (!meshShapes.empty() && idx < mesh->vertex_indices.count) {
                    uint32_t origVertIdx = mesh->vertex_indices.data[idx];
                    for (size_t si = 0; si < meshShapes.size(); ++si) {
                        auto itOff = shapeVertLookup[si].find(origVertIdx);
                        if (itOff == shapeVertLookup[si].end()) continue;
                        const ufbx_blend_shape* sh = meshShapes[si].second;
                        uint32_t offIdx = itOff->second;
                        if (offIdx >= sh->position_offsets.count) continue;
                        ufbx_vec3 dpRaw = ufbx_transform_direction(&geoToWorld, sh->position_offsets.data[offIdx]);
                        glm::vec3 dPos(static_cast<float>(dpRaw.x), static_cast<float>(dpRaw.y), static_cast<float>(dpRaw.z));
                        dPos *= importScale;
                        if (glm::dot(dPos, dPos) < 1e-10f) continue;
                        glm::vec3 dNrm(0.0f);
                        if (offIdx < sh->normal_offsets.count) {
                            ufbx_vec3 dnRaw = ufbx_transform_direction(&normalMat, sh->normal_offsets.data[offIdx]);
                            dNrm = glm::vec3(static_cast<float>(dnRaw.x), static_cast<float>(dnRaw.y), static_cast<float>(dnRaw.z));
                        }
                        auto& vec = pendingFbxMorphs[meshShapes[si].first];
                        if (vec.empty()) pendingFbxMorphOrder.push_back(meshShapes[si].first);
                        vec.push_back({ bucketIdx, outLocalVert, dPos, dNrm });
                    }
                }

                b.indices.push_back(outLocalVert);
                b.verts.push_back(v);
            }
        };

        auto resolveNodeMatBucket = [&](const ufbx_node* node, const ufbx_mesh* mesh, uint32_t localMatIdx) -> size_t {
            const ufbx_material* m = nullptr;
            if (localMatIdx < node->materials.count) m = node->materials.data[localMatIdx];
            else if (localMatIdx < mesh->materials.count) m = mesh->materials.data[localMatIdx];
            else if (node->materials.count > 0) m = node->materials.data[0];
            else if (mesh->materials.count > 0) m = mesh->materials.data[0];
            if (m) {
                auto it = matPtrToSlot.find(m);
                if (it != matPtrToSlot.end()) return it->second;
            }
            return ensureDefaultSlot();
        };

        for (size_t ni = 0; ni < scene->nodes.count; ++ni) {
            const ufbx_node* node = scene->nodes.data[ni];
            if (!node || !node->mesh) continue;
            const ufbx_mesh* mesh = node->mesh;

            ufbx_matrix geoToWorld = node->geometry_to_world;
            ufbx_matrix normalMat = ufbx_matrix_for_normals(&geoToWorld);

            const ufbx_skin_deformer* skinDef = (mesh->skin_deformers.count > 0) ? mesh->skin_deformers.data[0] : nullptr;
            std::vector<int> clusterToBoneIdx;
            if (skinDef) {
                clusterToBoneIdx.resize(skinDef->clusters.count, -1);
                for (size_t ci = 0; ci < skinDef->clusters.count; ++ci) {
                    const ufbx_skin_cluster* cl = skinDef->clusters.data[ci];
                    if (cl && cl->bone_node) {
                        auto it = fbxBoneNodeToIdx.find(cl->bone_node);
                        if (it != fbxBoneNodeToIdx.end()) clusterToBoneIdx[ci] = it->second;
                    }
                }
            }

            // [FIX-57] Gather FBX blendshape channels for this mesh node
            std::vector<std::pair<std::string, const ufbx_blend_shape*>> meshShapes;
            std::vector<std::unordered_map<uint32_t, uint32_t>> shapeVertLookup;
            for (size_t bdi = 0; bdi < mesh->blend_deformers.count; ++bdi) {
                const ufbx_blend_deformer* bd = mesh->blend_deformers.data[bdi];
                if (!bd) continue;
                for (size_t bci = 0; bci < bd->channels.count; ++bci) {
                    const ufbx_blend_channel* ch = bd->channels.data[bci];
                    if (!ch || !ch->target_shape) continue;
                    const ufbx_blend_shape* sh = ch->target_shape;
                    if (sh->num_offsets == 0) continue;
                    std::string shName = (ch->name.length > 0) ? std::string(ch->name.data, ch->name.length)
                        : ((sh->name.length > 0) ? std::string(sh->name.data, sh->name.length)
                                                 : ("Morph_" + std::to_string(meshShapes.size())));
                    std::unordered_map<uint32_t, uint32_t> lut;
                    lut.reserve(sh->num_offsets);
                    for (uint32_t oi = 0; oi < sh->num_offsets && oi < sh->offset_vertices.count; ++oi) {
                        lut[sh->offset_vertices.data[oi]] = oi;
                    }
                    meshShapes.emplace_back(std::move(shName), sh);
                    shapeVertLookup.push_back(std::move(lut));
                }
            }

            if (mesh->material_parts.count > 0) {
                for (size_t pi = 0; pi < mesh->material_parts.count; ++pi) {
                    const ufbx_mesh_part& part = mesh->material_parts.data[pi];
                    size_t bucketIdx = resolveNodeMatBucket(node, mesh, part.index);
                    for (size_t k = 0; k < part.face_indices.count; ++k) {
                        uint32_t fi = part.face_indices.data[k];
                        if (fi < mesh->faces.count) {
                            appendFbxFace(mesh, geoToWorld, normalMat, skinDef, clusterToBoneIdx, meshShapes, shapeVertLookup, mesh->faces.data[fi], bucketIdx);
                        }
                    }
                }
            } else {
                for (size_t fi = 0; fi < mesh->faces.count; ++fi) {
                    uint32_t localMatIdx = (fi < mesh->face_material.count) ? mesh->face_material.data[fi] : 0u;
                    size_t bucketIdx = resolveNodeMatBucket(node, mesh, localMatIdx);
                    appendFbxFace(mesh, geoToWorld, normalMat, skinDef, clusterToBoneIdx, meshShapes, shapeVertLookup, mesh->faces.data[fi], bucketIdx);
                }
            }
        }

        std::vector<uint32_t> bucketBaseVert;
        FlattenBucketsToModel(matSlots, buckets, vertices, indices, subMeshes, &bucketBaseVert);
        for (const auto& mName : pendingFbxMorphOrder) {
            const auto& entries = pendingFbxMorphs[mName];
            if (entries.empty()) continue;
            Model::MorphTarget mt{};
            mt.name = mName;
            mt.vertexIndices.reserve(entries.size());
            mt.posDeltas.reserve(entries.size());
            mt.normalDeltas.reserve(entries.size());
            for (const auto& e : entries) {
                if (e.bucketIdx < bucketBaseVert.size()) {
                    mt.vertexIndices.push_back(bucketBaseVert[e.bucketIdx] + e.localVert);
                    mt.posDeltas.push_back(e.dPos);
                    mt.normalDeltas.push_back(e.dNrm);
                }
            }
            if (!mt.vertexIndices.empty()) importedMorphs.push_back(std::move(mt));
        }
        ufbx_free_scene(scene);
    }
    // ========================================================================
    // 2. glTF 2.0 / GLB LOADER (cgltf — Multi-Material SubMeshes + Embedded Textures!)
    // ========================================================================
    else if (ext == ".gltf" || ext == ".glb") {
        cgltf_options options{};
        cgltf_data* data = nullptr;
        if (cgltf_parse_file(&options, filepath.c_str(), &data) != cgltf_result_success || !data) {
            res.errorMessage = "cgltf failed to parse: " + filepath;
            LOG_ERROR("AssetImporter: " + res.errorMessage);
            return res;
        }
        if (cgltf_load_buffers(&options, data, filepath.c_str()) != cgltf_result_success) {
            cgltf_free(data);
            res.errorMessage = "cgltf failed to load buffers for: " + filepath;
            LOG_ERROR("AssetImporter: " + res.errorMessage);
            return res;
        }

        FolderTextureIndex texIndex;
        texIndex.scan(baseDir);

        auto toZUp = [](const glm::vec3& p) { return glm::vec3(p.x, -p.z, p.y); };

        std::unordered_map<const cgltf_material*, size_t> matPtrToSlot;
        std::vector<ImportedMaterialSlot> matSlots;
        std::vector<GeometryBucket> buckets;

        auto ensureDefaultSlot = [&]() -> size_t {
            if (!matSlots.empty()) return 0;
            ImportedMaterialSlot def{};
            def.name = res.assetName + "_Default";
            matSlots.push_back(def);
            buckets.emplace_back();
            return 0;
        };

        for (cgltf_size mi = 0; mi < data->materials_count; ++mi) {
            const cgltf_material& mat = data->materials[mi];
            ImportedMaterialSlot slot{};
            slot.name = (mat.name && mat.name[0]) ? std::string(mat.name) : (res.assetName + "_Mat" + std::to_string(mi));

            const unsigned char* embPtr = nullptr;
            size_t embSize = 0;
            std::string diskTex;

            if (mat.has_pbr_metallic_roughness) {
                const auto& pbr = mat.pbr_metallic_roughness;
                slot.baseColor = glm::vec4(pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2], pbr.base_color_factor[3]);
                slot.metallic  = std::clamp(pbr.metallic_factor, 0.0f, 1.0f);
                slot.roughness = std::clamp(pbr.roughness_factor, 0.08f, 1.0f);

                if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image) {
                    const cgltf_image* img = pbr.base_color_texture.texture->image;
                    if (img->buffer_view && img->buffer_view->buffer && img->buffer_view->buffer->data) {
                        embPtr = reinterpret_cast<const unsigned char*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
                        embSize = img->buffer_view->size;
                    }
                    if (img->uri && std::strncmp(img->uri, "data:", 5) != 0) {
                        diskTex = texIndex.resolveHint(baseDir, img->uri);
                    }
                }
            }
            if (embPtr == nullptr && diskTex.empty()) {
                diskTex = texIndex.resolveByMaterialName(slot.name);
            }

            std::string label = res.assetName + "_" + slot.name;
            slot.diskTexPath = diskTex;
            slot.texSlot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, embPtr, embSize, diskTex, label, true);

            // [FIX-36] Respect glTF 2.0 alpha_mode, alpha_cutoff, and double_sided directly (with HSR/cloth protection!)
            const bool isGltfChar = (data->skins_count > 0 || data->materials_count > 1);
            ClassifyMaterialRenderMode(slot.name, diskTex, isGltfChar, false, slot.alphaMode, slot.doubleSided);
            if (mat.alpha_mode == cgltf_alpha_mode_mask) {
                slot.alphaMode   = 1;
                slot.alphaCutoff = std::clamp(mat.alpha_cutoff, 0.01f, 0.99f);
            } else if (mat.alpha_mode == cgltf_alpha_mode_opaque) {
                slot.alphaMode   = 0;
            }
            if (mat.double_sided) {
                slot.doubleSided = true;
            }

            if (slot.texSlot != 0) {
                slot.usedEmbeddedTexture = (embPtr != nullptr && embSize > 0);
                if (slot.usedEmbeddedTexture) usedEmbeddedTextures = true;
                MaterialAsset ma{};
                ma.name           = "M_" + slot.name;
                ma.albedoTexIndex = slot.texSlot;
                ma.baseColorTint  = slot.baseColor;
                ma.alphaMode      = slot.alphaMode;
                ma.alphaCutoff    = slot.alphaCutoff;
                ma.doubleSided    = slot.doubleSided;
                slot.materialID   = registry.registerMaterial(ma);
                loadedTexCount++;
                if (albedoTexSlot == 0) {
                    albedoTexSlot = slot.texSlot;
                    albedoTexDiskPath = diskTex;
                }
            } else {
                MaterialAsset ma{};
                ma.name           = "M_" + slot.name;
                ma.albedoTexIndex = 0;
                ma.baseColorTint  = slot.baseColor;
                ma.alphaMode      = slot.alphaMode;
                ma.alphaCutoff    = slot.alphaCutoff;
                ma.doubleSided    = slot.doubleSided;
                slot.materialID   = registry.registerMaterial(ma);
            }

            size_t slotIdx = matSlots.size();
            matPtrToSlot[&mat] = slotIdx;
            matSlots.push_back(std::move(slot));
            buckets.emplace_back();
        }
        if (!matSlots.empty()) {
            baseColor = matSlots[0].baseColor;
            metallic  = matSlots[0].metallic;
            roughness = matSlots[0].roughness;
        }

        // [FIX-32 / FIX-41] Extract Native glTF/GLB Skin Joints + Z-up Inverse Bind Matrices BEFORE primitive loop!
        const glm::mat4 yUpToZUpMat(
            1.0f,  0.0f, 0.0f, 0.0f,
            0.0f,  0.0f, 1.0f, 0.0f,
            0.0f, -1.0f, 0.0f, 0.0f,
            0.0f,  0.0f, 0.0f, 1.0f
        ); // Maps (x, y, z) -> (x, -z, y)
        const glm::mat4 zUpToYUpMat = glm::transpose(yUpToZUpMat);
        if (data->skins_count > 0) {
            const cgltf_skin& skin = data->skins[0];
            std::unordered_map<const cgltf_node*, int> nodeToIdx;
            for (cgltf_size ji = 0; ji < skin.joints_count; ++ji) {
                if (skin.joints[ji]) nodeToIdx[skin.joints[ji]] = static_cast<int>(ji);
            }
            importedBones.reserve(skin.joints_count);
            for (cgltf_size ji = 0; ji < skin.joints_count; ++ji) {
                const cgltf_node* jn = skin.joints[ji];
                Model::ImportedBone b{};
                b.name = (jn && jn->name && jn->name[0]) ? std::string(jn->name) : ("Joint_" + std::to_string(ji));
                if (jn) {
                    cgltf_float wm[16] = {};
                    cgltf_node_transform_world(jn, wm);
                    glm::mat4 yMat = glm::make_mat4(wm);
                    glm::mat4 zMat = yUpToZUpMat * yMat * zUpToYUpMat;
                    zMat[3] = glm::vec4(glm::vec3(zMat[3]) * importScale, 1.0f);
                    b.bindWorldMatrix   = zMat;
                    float det = glm::determinant(glm::mat3(zMat));
                    b.inverseBindMatrix = (std::abs(det) > 1e-7f) ? glm::inverse(zMat) : glm::mat4(1.0f);
                    b.localRestPos      = glm::vec3(zMat[3]);
                    const cgltf_node* p = jn->parent;
                    while (p) {
                        auto it = nodeToIdx.find(p);
                        if (it != nodeToIdx.end()) { b.parentIndex = it->second; break; }
                        p = p->parent;
                    }
                }
                importedBones.push_back(std::move(b));
            }
        }

        std::vector<std::pair<int, float>> gltfWeightScratch;
        gltfWeightScratch.reserve(4);
        // [FIX-57] Extract glTF 2.0 Morph Targets (primitive.targets -> POSITION / NORMAL deltas)
        struct PendingGltfMorph { size_t bucketIdx; uint32_t localVert; glm::vec3 dPos; glm::vec3 dNrm; };
        std::unordered_map<std::string, std::vector<PendingGltfMorph>> pendingGltfMorphs;
        std::vector<std::string> pendingGltfMorphOrder;

        auto appendPrimitive = [&](const cgltf_mesh* ownerMesh, const cgltf_primitive& prim, const glm::mat4& worldMat) {
            if (prim.type != cgltf_primitive_type_triangles) return;
            const cgltf_accessor* posAcc = nullptr;
            const cgltf_accessor* nrmAcc = nullptr;
            const cgltf_accessor* uvAcc  = nullptr;
            const cgltf_accessor* jntAcc = nullptr;
            const cgltf_accessor* wgtAcc = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                const auto& attr = prim.attributes[a];
                if (attr.type == cgltf_attribute_type_position) posAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_normal) nrmAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_texcoord && attr.index == 0) uvAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_joints && attr.index == 0) jntAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_weights && attr.index == 0) wgtAcc = attr.data;
            }
            if (!posAcc || posAcc->count == 0) return;

            size_t bucketIdx = ensureDefaultSlot();
            if (prim.material) {
                auto it = matPtrToSlot.find(prim.material);
                if (it != matPtrToSlot.end()) bucketIdx = it->second;
            }
            auto& b = buckets[bucketIdx];

            uint32_t baseVertex = static_cast<uint32_t>(b.verts.size());
            glm::mat3 nrmMat = glm::transpose(glm::inverse(glm::mat3(worldMat)));

            for (cgltf_size vi = 0; vi < posAcc->count; ++vi) {
                Vertex v{};
                float pf[3] = {0, 0, 0};
                cgltf_accessor_read_float(posAcc, vi, pf, 3);
                glm::vec4 wp = worldMat * glm::vec4(pf[0], pf[1], pf[2], 1.0f);
                v.pos = toZUp(glm::vec3(wp)) * importScale;

                if (nrmAcc) {
                    float nf[3] = {0, 1, 0};
                    cgltf_accessor_read_float(nrmAcc, vi, nf, 3);
                    glm::vec3 wn = toZUp(nrmMat * glm::vec3(nf[0], nf[1], nf[2]));
                    float nl = glm::length(wn);
                    v.normal = (nl > 1e-6f) ? (wn / nl) : glm::vec3(0.0f, 0.0f, 1.0f);
                    hasAnyNormal = true;
                } else {
                    v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
                }

                if (uvAcc) {
                    float uvf[2] = {0, 0};
                    cgltf_accessor_read_float(uvAcc, vi, uvf, 2);
                    v.texCoord = glm::vec2(uvf[0], uvf[1]);
                }
                // [FIX-41] Extract glTF JOINTS_0 + WEIGHTS_0 for GPU Linear Blend Skinning!
                if (jntAcc && wgtAcc) {
                    cgltf_uint jv[4] = { 0, 0, 0, 0 };
                    cgltf_float wv[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                    cgltf_accessor_read_uint(jntAcc, vi, jv, 4);
                    cgltf_accessor_read_float(wgtAcc, vi, wv, 4);
                    gltfWeightScratch.clear();
                    for (int k = 0; k < 4; ++k) {
                        if (wv[k] > 1e-6f) gltfWeightScratch.emplace_back(static_cast<int>(jv[k]), static_cast<float>(wv[k]));
                    }
                    AssignTop4BoneWeights(v, gltfWeightScratch);
                }
                // [OLD CODE - Fix-25: Anime/HSR glTF/GLB meshes pack outline/ramp masks in COLOR_0]
                v.color = glm::vec3(1.0f);
                b.verts.push_back(v);
            }

            // [FIX-57] Extract glTF Morph Targets for this primitive
            for (cgltf_size ti = 0; ti < prim.targets_count; ++ti) {
                const cgltf_morph_target& mt = prim.targets[ti];
                const cgltf_accessor* dPosAcc = nullptr;
                const cgltf_accessor* dNrmAcc = nullptr;
                for (cgltf_size a = 0; a < mt.attributes_count; ++a) {
                    if (mt.attributes[a].type == cgltf_attribute_type_position) dPosAcc = mt.attributes[a].data;
                    else if (mt.attributes[a].type == cgltf_attribute_type_normal) dNrmAcc = mt.attributes[a].data;
                }
                if (!dPosAcc) continue;
                std::string tName = (ownerMesh && ti < ownerMesh->target_names_count && ownerMesh->target_names[ti])
                    ? std::string(ownerMesh->target_names[ti])
                    : ("Morph_" + std::to_string(ti));
                for (cgltf_size vi = 0; vi < dPosAcc->count && vi < posAcc->count; ++vi) {
                    float dp[3] = {0, 0, 0};
                    cgltf_accessor_read_float(dPosAcc, vi, dp, 3);
                    glm::vec3 dPos = toZUp(glm::mat3(worldMat) * glm::vec3(dp[0], dp[1], dp[2])) * importScale;
                    if (glm::dot(dPos, dPos) < 1e-10f) continue;
                    glm::vec3 dNrm(0.0f);
                    if (dNrmAcc && vi < dNrmAcc->count) {
                        float dn[3] = {0, 0, 0};
                        cgltf_accessor_read_float(dNrmAcc, vi, dn, 3);
                        dNrm = toZUp(nrmMat * glm::vec3(dn[0], dn[1], dn[2]));
                    }
                    auto& vec = pendingGltfMorphs[tName];
                    if (vec.empty()) pendingGltfMorphOrder.push_back(tName);
                    vec.push_back({ bucketIdx, baseVertex + static_cast<uint32_t>(vi), dPos, dNrm });
                }
            }

            if (prim.indices) {
                for (cgltf_size ii = 0; ii < prim.indices->count; ++ii) {
                    b.indices.push_back(baseVertex + static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, ii)));
                }
            } else {
                for (cgltf_size ii = 0; ii < posAcc->count; ++ii) {
                    b.indices.push_back(baseVertex + static_cast<uint32_t>(ii));
                }
            }
        };

        bool loadedAnyNode = false;
        for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
            const cgltf_node* node = &data->nodes[ni];
            if (!node->mesh) continue;
            cgltf_float matRaw[16];
            cgltf_node_transform_world(node, matRaw);
            glm::mat4 worldMat = glm::make_mat4(matRaw);
            for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
                appendPrimitive(node->mesh, node->mesh->primitives[pi], worldMat);
            }
            loadedAnyNode = true;
        }
        if (!loadedAnyNode) {
            for (cgltf_size mi = 0; mi < data->meshes_count; ++mi) {
                for (cgltf_size pi = 0; pi < data->meshes[mi].primitives_count; ++pi) {
                    appendPrimitive(&data->meshes[mi], data->meshes[mi].primitives[pi], glm::mat4(1.0f));
                }
            }
        }

        std::vector<uint32_t> bucketBaseVert;
        FlattenBucketsToModel(matSlots, buckets, vertices, indices, subMeshes, &bucketBaseVert);
        for (const auto& mName : pendingGltfMorphOrder) {
            const auto& entries = pendingGltfMorphs[mName];
            if (entries.empty()) continue;
            Model::MorphTarget mt{};
            mt.name = mName;
            mt.vertexIndices.reserve(entries.size());
            mt.posDeltas.reserve(entries.size());
            mt.normalDeltas.reserve(entries.size());
            for (const auto& e : entries) {
                if (e.bucketIdx < bucketBaseVert.size()) {
                    mt.vertexIndices.push_back(bucketBaseVert[e.bucketIdx] + e.localVert);
                    mt.posDeltas.push_back(e.dPos);
                    mt.normalDeltas.push_back(e.dNrm);
                }
            }
            if (!mt.vertexIndices.empty()) importedMorphs.push_back(std::move(mt));
        }
        cgltf_free(data);
    }
    // ========================================================================
    // 3. WAVEFRONT OBJ LOADER (tinyobjloader — Multi-Material SubMeshes + Recursive Textures!)
    // ========================================================================
    else if (ext == ".obj") {
        tinyobj::attrib_t attrib;
        std::vector<tinyobj::shape_t> shapes;
        std::vector<tinyobj::material_t> objMats;
        std::string warn, err;
        std::string mtlDir = baseDir.empty() ? "" : (baseDir.string() + "/");

        if (!tinyobj::LoadObj(&attrib, &shapes, &objMats, &warn, &err, filepath.c_str(), mtlDir.empty() ? nullptr : mtlDir.c_str())) {
            res.errorMessage = "tinyobjloader error: " + warn + err;
            LOG_ERROR("AssetImporter: " + res.errorMessage);
            return res;
        }

        FolderTextureIndex texIndex;
        texIndex.scan(baseDir);

        std::vector<ImportedMaterialSlot> matSlots;
        std::vector<GeometryBucket> buckets;

        for (size_t mi = 0; mi < objMats.size(); ++mi) {
            const auto& m = objMats[mi];
            ImportedMaterialSlot slot{};
            slot.name = !m.name.empty() ? m.name : (res.assetName + "_Mat" + std::to_string(mi));
            slot.baseColor = glm::vec4(m.diffuse[0], m.diffuse[1], m.diffuse[2], 1.0f);
            std::string diskTex;
            if (!m.diffuse_texname.empty()) {
                diskTex = texIndex.resolveHint(baseDir, m.diffuse_texname);
            }
            if (diskTex.empty()) {
                diskTex = texIndex.resolveByMaterialName(slot.name);
            }
            slot.diskTexPath = diskTex;
            slot.texSlot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, nullptr, 0, diskTex, slot.name, true);
            if (slot.texSlot != 0) {
                float maxCh = std::max({ slot.baseColor.r, slot.baseColor.g, slot.baseColor.b });
                if (maxCh < 0.15f) slot.baseColor = glm::vec4(1.0f);
                MaterialAsset ma{};
                ma.name = "M_" + slot.name;
                ma.albedoTexIndex = slot.texSlot;
                ma.baseColorTint = slot.baseColor;
                slot.materialID = registry.registerMaterial(ma);
                loadedTexCount++;
                if (albedoTexSlot == 0) {
                    albedoTexSlot = slot.texSlot;
                    albedoTexDiskPath = diskTex;
                }
            } else {
                MaterialAsset ma{};
                ma.name = "M_" + slot.name;
                ma.albedoTexIndex = 0;
                ma.baseColorTint = slot.baseColor;
                slot.materialID = registry.registerMaterial(ma);
            }
            matSlots.push_back(std::move(slot));
            buckets.emplace_back();
        }
        if (matSlots.empty()) {
            ImportedMaterialSlot def{};
            def.name = res.assetName + "_Default";
            matSlots.push_back(def);
            buckets.emplace_back();
        } else {
            baseColor = matSlots[0].baseColor;
        }

        for (const auto& shape : shapes) {
            size_t indexOffset = 0;
            for (size_t f = 0; f < shape.mesh.num_face_vertices.size(); ++f) {
                size_t fv = shape.mesh.num_face_vertices[f];
                int matIdRaw = (f < shape.mesh.material_ids.size()) ? shape.mesh.material_ids[f] : 0;
                size_t bucketIdx = (matIdRaw >= 0 && static_cast<size_t>(matIdRaw) < buckets.size()) ? static_cast<size_t>(matIdRaw) : 0;
                auto& b = buckets[bucketIdx];

                if (fv >= 3) {
                    for (size_t t = 1; t + 1 < fv; ++t) {
                        const size_t triCorner[3] = { 0, t, t + 1 };
                        for (int c = 0; c < 3; ++c) {
                            const auto& index = shape.mesh.indices[indexOffset + triCorner[c]];
                            Vertex v{};
                            float x = attrib.vertices[3 * index.vertex_index + 0];
                            float y = attrib.vertices[3 * index.vertex_index + 1];
                            float z = attrib.vertices[3 * index.vertex_index + 2];
                            v.pos = glm::vec3(x, -z, y) * importScale;

                            if (index.normal_index >= 0) {
                                float nx = attrib.normals[3 * index.normal_index + 0];
                                float ny = attrib.normals[3 * index.normal_index + 1];
                                float nz = attrib.normals[3 * index.normal_index + 2];
                                v.normal = glm::normalize(glm::vec3(nx, -nz, ny));
                                hasAnyNormal = true;
                            } else {
                                v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
                            }

                            if (index.texcoord_index >= 0) {
                                v.texCoord = {
                                    attrib.texcoords[2 * index.texcoord_index + 0],
                                    1.0f - attrib.texcoords[2 * index.texcoord_index + 1]
                                };
                            }
                            v.color = glm::vec3(1.0f);
                            b.indices.push_back(static_cast<uint32_t>(b.verts.size()));
                            b.verts.push_back(v);
                        }
                    }
                }
                indexOffset += fv;
            }
        }
        FlattenBucketsToModel(matSlots, buckets, vertices, indices, subMeshes);
    }

    if (vertices.empty() || indices.empty()) {
        res.errorMessage = "Imported mesh contains 0 triangles: " + filepath;
        LOG_ERROR("AssetImporter: " + res.errorMessage);
        return res;
    }

    if (!hasAnyNormal) {
        GenerateMissingNormals(vertices, indices);
    }

    // [FIX-117] Stray Unskinned-Vertex Auto-Binding Guard for Rigged Meshes:
    // If an imported rigged FBX/glTF has a mix of skinned vertices and stray zero-weight vertices
    // (e.g. head accessories/horns in HoyoToon FBX), bind stray vertices to their nearest bind-pose bone
    // so they move cohesively with the character instead of floating frozen above the floor grid!
    if (!importedBones.empty() && !vertices.empty()) {
        size_t skinnedCnt = 0, unskinnedCnt = 0;
        for (const auto& v : vertices) {
            const float ws = v.boneWeights.x + v.boneWeights.y + v.boneWeights.z + v.boneWeights.w;
            if (ws > 1e-4f && v.boneIndices.x >= 0) ++skinnedCnt;
            else ++unskinnedCnt;
        }
        if (skinnedCnt > 0 && unskinnedCnt > 0) {
            const size_t maxBindBone = std::min<size_t>(importedBones.size(), MAX_SKIN_BONES_PER_ACTOR);
            for (auto& v : vertices) {
                const float ws = v.boneWeights.x + v.boneWeights.y + v.boneWeights.z + v.boneWeights.w;
                if (ws > 1e-4f && v.boneIndices.x >= 0) continue;
                int bestBi = 0;
                float bestD2 = 1e30f;
                for (size_t bi = 0; bi < maxBindBone; ++bi) {
                    const glm::vec3 d = v.pos - importedBones[bi].localRestPos;
                    const float d2 = glm::dot(d, d);
                    if (d2 < bestD2) {
                        bestD2 = d2;
                        bestBi = static_cast<int>(bi);
                    }
                }
                v.boneIndices = glm::ivec4(bestBi, -1, -1, -1);
                v.boneWeights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
            }
            LOG_INFO("AssetImporter [FIX-117]: Auto-bound " + std::to_string(unskinnedCnt) +
                     " stray unskinned vertices on '" + res.assetName + "' to nearest bind-pose bones.");
        }
    }

    // [FIX-47] Write fast .cmesh v4 binary cache (includes full importedBones + SubMesh alphaMode/doubleSided)
    if (!res.loadedFromCache && !usedEmbeddedTextures) {
        // [OLD CODE] SaveCMeshCache(filepath, importScale, vertices, indices, subMeshes, baseColor, metallic, roughness, albedoTexDiskPath);
        SaveCMeshCache(filepath, importScale, vertices, indices, subMeshes, importedBones, baseColor, metallic, roughness, albedoTexDiskPath);
    }

    // Upload mesh into DEVICE_LOCAL Vulkan VRAM + attach Multi-Material SubMeshes & Native Skeleton Bones
    Model gpuModel;
    gpuModel.loadFromMesh(device, vertices, indices);
    gpuModel.setSubMeshes(subMeshes);
    const uint32_t nativeBoneCnt = static_cast<uint32_t>(importedBones.size());
    if (!importedBones.empty()) {
        gpuModel.setImportedBones(std::move(importedBones));
    }
    if (!importedMorphs.empty()) {
        LOG_INFO("AssetImporter: Extracted " + std::to_string(importedMorphs.size()) + " Morph Targets (Blendshapes) from '" + res.assetName + "'.");
        gpuModel.setMorphTargets(std::move(importedMorphs));
    }
    int newMeshID = static_cast<int>(meshes.size());
    meshes.push_back(std::move(gpuModel));
    registry.registerMeshMeta(newMeshID, res.assetName, filepath, false);

    // Primary material ID (first SubMesh's material or newly created single material)
    uint32_t matId = 0;
    if (!subMeshes.empty() && subMeshes[0].materialID != 0) {
        matId = subMeshes[0].materialID;
    } else if (albedoTexSlot != 0) {
        MaterialAsset mat{};
        mat.name = "M_" + res.assetName;
        mat.albedoTexIndex = albedoTexSlot;
        mat.baseColorTint = glm::vec4(1.0f);
        matId = registry.registerMaterial(mat);
    }

    res.success            = true;
    res.meshID             = newMeshID;
    res.materialID         = matId;
    res.texSlot            = albedoTexSlot;
    res.baseColor          = (loadedTexCount > 0) ? glm::vec4(1.0f) : baseColor;
    res.metallic           = metallic;
    res.roughness          = roughness;
    res.vertexCount        = static_cast<uint32_t>(vertices.size());
    res.indexCount         = static_cast<uint32_t>(indices.size());
    res.subMeshCount       = std::max<uint32_t>(1u, static_cast<uint32_t>(subMeshes.size()));
    res.loadedTextureCount = loadedTexCount;
    res.importedBoneCount  = nativeBoneCnt;
    res.albedoTexPath      = albedoTexDiskPath;

    LOG_INFO("AssetImporter: Loaded '" + res.assetName + "' (MeshID=" + std::to_string(newMeshID)
        + ", Verts=" + std::to_string(res.vertexCount)
        + ", Tris=" + std::to_string(res.indexCount / 3)
        + ", SubMeshes=" + std::to_string(res.subMeshCount)
        + ", Textures=" + std::to_string(res.loadedTextureCount)
        + (nativeBoneCnt > 0 ? (", NativeBones=" + std::to_string(nativeBoneCnt)) : "")
        + (res.loadedFromCache ? ", CACHED .cmesh v4" : ", FRESH") + ")");
    return res;
}

bool AssetImporter::VerifyCMeshV4RoundTripSelfTest(float& outMaxMatrixErr) {
    outMaxMatrixErr = 999.0f;
    // [OLD CODE] const std::string tmpPath = ".cogent_cache/_fix47_roundtrip_test.cmesh";
    const std::string tmpPath = (Cogent::Core::RuntimePaths::Get().GetMeshCacheDir() / "_fix47_roundtrip_test.cmesh").string();

    std::vector<Vertex> verts(3);
    verts[0].pos = glm::vec3(0.0f, 0.0f, 0.0f); verts[0].boneIndices = glm::ivec4(0, 1, -1, -1); verts[0].boneWeights = glm::vec4(0.7f, 0.3f, 0.0f, 0.0f);
    verts[1].pos = glm::vec3(1.0f, 0.0f, 0.0f); verts[1].boneIndices = glm::ivec4(1, -1, -1, -1); verts[1].boneWeights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
    verts[2].pos = glm::vec3(0.0f, 1.0f, 1.5f); verts[2].boneIndices = glm::ivec4(0, -1, -1, -1); verts[2].boneWeights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
    std::vector<uint32_t> indices = { 0, 1, 2 };

    Model::SubMesh sm{};
    sm.firstIndex = 0; sm.indexCount = 3; sm.name = "Skirt_Mat"; sm.alphaMode = 1; sm.alphaCutoff = 0.45f; sm.doubleSided = true;
    std::vector<Model::SubMesh> subMeshes = { sm };

    std::vector<Model::ImportedBone> bones(2);
    bones[0].name = "Hips"; bones[0].parentIndex = -1; bones[0].localRestPos = glm::vec3(0.0f, 0.0f, 0.95f);
    bones[0].bindWorldMatrix   = glm::translate(glm::mat4(1.0f), bones[0].localRestPos);
    bones[0].inverseBindMatrix = glm::inverse(bones[0].bindWorldMatrix);

    bones[1].name = "Shoulder_L"; bones[1].parentIndex = 0; bones[1].localRestPos = glm::vec3(-0.22f, 0.0f, 1.42f);
    bones[1].bindWorldMatrix   = glm::translate(glm::mat4(1.0f), bones[1].localRestPos)
                               * glm::rotate(glm::mat4(1.0f), glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    bones[1].inverseBindMatrix = glm::inverse(bones[1].bindWorldMatrix);

    if (!SaveCMeshCacheToPath(tmpPath, 1234, 5678, verts, indices, subMeshes, bones, glm::vec4(1.0f), 0.1f, 0.5f, "test.png")) {
        return false;
    }

    std::vector<Vertex> rVerts;
    std::vector<uint32_t> rIndices;
    std::vector<Model::SubMesh> rSubs;
    std::vector<Model::ImportedBone> rBones;
    glm::vec4 rCol(0.0f); float rMet = 0.0f, rRgh = 0.0f; std::string rTex;
    bool loaded = TryLoadCMeshCacheFromPath(tmpPath, 1234, 5678, true, rVerts, rIndices, rSubs, rBones, rCol, rMet, rRgh, rTex);
    std::error_code ec;
    fs::remove(tmpPath, ec);
    if (!loaded || rBones.size() != 2 || rSubs.size() != 1) return false;
    if (rSubs[0].alphaMode != 1 || !rSubs[0].doubleSided || std::abs(rSubs[0].alphaCutoff - 0.45f) > 1e-4f) return false;

    float maxErr = 0.0f;
    for (size_t i = 0; i < 2; ++i) {
        if (rBones[i].name != bones[i].name || rBones[i].parentIndex != bones[i].parentIndex) return false;
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) {
            maxErr = std::max(maxErr, std::abs(rBones[i].bindWorldMatrix[c][r]   - bones[i].bindWorldMatrix[c][r]));
            maxErr = std::max(maxErr, std::abs(rBones[i].inverseBindMatrix[c][r] - bones[i].inverseBindMatrix[c][r]));
        }
    }
    outMaxMatrixErr = maxErr;
    return (maxErr < 1e-6f);
}

} // namespace Cogent::Resources
