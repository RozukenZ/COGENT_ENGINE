#define NOMINMAX
#include "GltfCpuLoader.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "../Vendor/cgltf/cgltf.h"

namespace fs = std::filesystem;

namespace Cogent::Resources {

namespace {

std::string ToLowerLocal(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool IsImageExtLocal(const fs::path& p) {
    const std::string ext = ToLowerLocal(p.extension().string());
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp";
}

bool IsUtilityNonAlbedoLocal(const std::string& rawName) {
    const std::string s = ToLowerLocal(rawName);
    static const char* kBadTokens[] = {
        "lightmap", "_lm.", "_lm_", "normal", "_nrm", "_nor.", "_nor_", "bump",
        "_ramp", "ramp_", "shadow", "_mask", "mask_", "_metal", "metalmap",
        "_rough", "roughness", "_spec", "_ao.", "_ao_", "occlusion",
        "emissive", "emission", "_ilm", "_sdf", "facemap", "face_map",
        "_warm", "_cool", "_stocking", "detail_n", "_mra", "_orm", "_arm", "_n."
    };
    for (const char* tok : kBadTokens) {
        if (s.find(tok) != std::string::npos) return true;
    }
    return false;
}

bool IsPreferredAlbedoLocal(const std::string& rawName) {
    const std::string s = ToLowerLocal(rawName);
    static const char* kGoodTokens[] = {
        "_color", "color_", "_diffuse", "diffuse", "_diff", "_basecolor", "base_color",
        "basecolor", "_albedo", "albedo", "_alb", "_col.", "_col_", "_d.", "_bc.", "_maintex"
    };
    for (const char* tok : kGoodTokens) {
        if (s.find(tok) != std::string::npos) return true;
    }
    return false;
}

struct GltfTexIndex {
    std::vector<fs::path> allImages;
    std::unordered_map<std::string, std::string> byFilenameLower;
    std::unordered_map<std::string, std::string> byStemLower;

    void scan(const fs::path& modelDir) {
        allImages.clear();
        byFilenameLower.clear();
        byStemLower.clear();
        if (modelDir.empty()) return;

        std::vector<fs::path> roots = { modelDir };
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
                if (!IsImageExtLocal(p)) continue;
                allImages.push_back(p);
                const std::string fn = ToLowerLocal(p.filename().string());
                const std::string st = ToLowerLocal(p.stem().string());
                if (byFilenameLower.find(fn) == byFilenameLower.end()) byFilenameLower[fn] = p.string();
                if (byStemLower.find(st) == byStemLower.end()) byStemLower[st] = p.string();
            }
        }
    }

    std::string resolveHint(const fs::path& modelDir, const std::string& rawHint) const {
        if (rawHint.empty()) return "";
        std::string normalized = GltfCpuLoader::DecodePercentURI(rawHint);
        std::replace(normalized.begin(), normalized.end(), '\\', '/');
        std::error_code ec;
        fs::path p(normalized);
        if (fs::exists(p, ec) && fs::is_regular_file(p, ec)) return p.string();
        if (!modelDir.empty() && fs::exists(modelDir / p, ec) && fs::is_regular_file(modelDir / p, ec)) {
            return (modelDir / p).string();
        }
        const std::string fnLower = ToLowerLocal(p.filename().string());
        auto fit = byFilenameLower.find(fnLower);
        if (fit != byFilenameLower.end()) return fit->second;
        const std::string stLower = ToLowerLocal(p.stem().string());
        auto sit = byStemLower.find(stLower);
        if (sit != byStemLower.end()) return sit->second;
        return "";
    }

    std::string resolveByMaterialName(const std::string& matName) const {
        if (matName.empty() || allImages.empty()) return "";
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
        for (const auto& t : tokens) if (!isGeneric(t)) keyTokens.push_back(t);
        if (keyTokens.empty()) keyTokens = tokens;
        if (keyTokens.empty()) return "";

        int bestScore = 0;
        std::string bestPath;
        for (const auto& img : allImages) {
            const std::string fn = ToLowerLocal(img.filename().string());
            if (IsUtilityNonAlbedoLocal(fn)) continue;
            int score = 0, matched = 0;
            for (const auto& kt : keyTokens) {
                if (fn.find(kt) != std::string::npos) {
                    score += 12 + static_cast<int>(kt.size());
                    ++matched;
                }
            }
            if (matched == 0) continue;
            if (IsPreferredAlbedoLocal(fn)) score += 15;
            if (score > bestScore) { bestScore = score; bestPath = img.string(); }
        }
        return bestPath;
    }
};

void ClassifyRenderModeLocal(
    const std::string& matName,
    const std::string& texPath,
    bool isChar,
    uint8_t& outAlphaMode,
    bool& outDoubleSided)
{
    std::string s = ToLowerLocal(matName + " " + fs::path(texPath).filename().string());
    auto hasAny = [&](std::initializer_list<const char*> keys) {
        for (const char* k : keys) if (s.find(k) != std::string::npos) return true;
        return false;
    };
    const bool isFaceOrSkin = hasAny({ "face", "skin", "head", "eye_", "_eye", "eyeball", "iris", "pupil", "mouth", "teeth", "tongue", "brow" });
    const bool isCutoutCard = hasAny({ "eyelash", "lash", "lace", "foliage", "leaf", "leaves", "grass", "bush", "tree_branch", "alpha_cut", "cutout", "feather", "veil" });
    outAlphaMode = (!isFaceOrSkin && isCutoutCard) ? 1 : 0;
    const bool isThin = hasAny({
        "skirt", "dress", "cloth", "cape", "cloak", "ribbon", "sleeve", "coat", "collar",
        "scarf", "shawl", "apron", "sash", "hair", "ponytail", "bang", "braid", "lash",
        "lace", "veil", "wing", "feather", "leaf", "leaves", "foliage", "fabric", "tassel",
        "petal", "body", "avatar", "outfit", "garment", "frill", "mantle", "tunic"
    });
    outDoubleSided = isThin || isChar;
}

void AssignTop4WeightsLocal(Vertex& v, std::vector<std::pair<int, float>>& pairs) {
    if (pairs.empty()) return;
    std::sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    int idx[4] = { -1, -1, -1, -1 };
    float w[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float sum = 0.0f;
    const size_t cnt = std::min<size_t>(4, pairs.size());
    for (size_t k = 0; k < cnt; ++k) {
        if (pairs[k].first < 0 || pairs[k].second <= 1e-6f) continue;
        idx[k] = std::min(pairs[k].first, static_cast<int>(MAX_SKIN_BONES_PER_ACTOR - 1));
        w[k]   = pairs[k].second;
        sum   += w[k];
    }
    if (sum > 1e-6f) {
        const float inv = 1.0f / sum;
        v.boneIndices = glm::ivec4(idx[0], idx[1], idx[2], idx[3]);
        v.boneWeights = glm::vec4(w[0] * inv, w[1] * inv, w[2] * inv, w[3] * inv);
    }
}

void GenerateNormalsLocal(std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices) {
    for (auto& v : vertices) v.normal = glm::vec3(0.0f);
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) continue;
        const glm::vec3 fn = glm::cross(vertices[i1].pos - vertices[i0].pos, vertices[i2].pos - vertices[i0].pos);
        vertices[i0].normal += fn;
        vertices[i1].normal += fn;
        vertices[i2].normal += fn;
    }
    for (auto& v : vertices) {
        const float len = glm::length(v.normal);
        v.normal = (len > 1e-6f && std::isfinite(len)) ? (v.normal / len) : glm::vec3(0.0f, 0.0f, 1.0f);
    }
}

} // anonymous namespace

std::string GltfCpuLoader::DecodePercentURI(const std::string& uri) {
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    std::string out;
    out.reserve(uri.size());
    for (size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] == '%' && i + 2 < uri.size()) {
            const int hi = hexVal(uri[i + 1]);
            const int lo = hexVal(uri[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(uri[i]);
    }
    return out;
}

bool GltfCpuLoader::DecodeDataUriBase64(const std::string& uri, std::vector<unsigned char>& outBytes) {
    outBytes.clear();
    if (uri.rfind("data:", 0) != 0) return false;
    const size_t comma = uri.find(',');
    if (comma == std::string::npos || comma < 7) return false;
    const std::string header = uri.substr(0, comma);
    if (header.find(";base64") == std::string::npos) return false;

    static const int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };

    const size_t payloadLen = uri.size() - (comma + 1);
    outBytes.reserve((payloadLen * 3) / 4 + 4);
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = comma + 1; i < uri.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(uri[i]);
        if (ch == '=') break;
        const int8_t val = kDec[ch];
        if (val < 0) continue;
        acc = (acc << 6) | static_cast<uint32_t>(val);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            outBytes.push_back(static_cast<unsigned char>((acc >> bits) & 0xFFu));
        }
    }
    return !outBytes.empty();
}

ImportNormalizationReport GltfCpuLoader::NormalizeImportedGeometry(
    std::vector<Vertex>& vertices,
    std::vector<Model::ImportedBone>& bones,
    std::vector<Model::MorphTarget>& morphs,
    bool enableAutoNormalize,
    float targetHeightMeters)
{
    ImportNormalizationReport rep{};
    if (vertices.empty()) return rep;

    glm::vec3 aMin( 1e30f);
    glm::vec3 aMax(-1e30f);
    for (auto& v : vertices) {
        if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z)) v.pos = glm::vec3(0.0f);
        if (!std::isfinite(v.normal.x) || !std::isfinite(v.normal.y) || !std::isfinite(v.normal.z)) v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
        aMin = glm::min(aMin, v.pos);
        aMax = glm::max(aMax, v.pos);
    }

    const glm::vec3 ext = aMax - aMin;
    rep.rawHeightMeters = std::max(0.0f, ext.z);
    rep.rawMaxExtent    = std::max({ ext.x, ext.y, ext.z, 0.0f });
    if (!enableAutoNormalize || rep.rawMaxExtent < 1e-7f) return rep;

    // 1) Pathological Scale Normalization (> 50m giant CAD/OpenCASCADE x100 export, or < 0.05m micro export!)
    if (rep.rawMaxExtent > 50.0f || rep.rawMaxExtent < 0.05f) {
        const float refAxis = (rep.rawHeightMeters > 0.25f * rep.rawMaxExtent) ? rep.rawHeightMeters : rep.rawMaxExtent;
        const float s = std::clamp(targetHeightMeters, 0.25f, 10.0f) / std::max(refAxis, 1e-6f);
        for (auto& v : vertices) v.pos *= s;
        for (auto& b : bones) {
            b.localRestPos *= s;
            b.bindWorldMatrix[3] = glm::vec4(glm::vec3(b.bindWorldMatrix[3]) * s, 1.0f);
            const float det = glm::determinant(glm::mat3(b.bindWorldMatrix));
            b.inverseBindMatrix = (std::abs(det) > 1e-7f) ? glm::inverse(b.bindWorldMatrix) : glm::mat4(1.0f);
        }
        for (auto& mt : morphs) {
            for (auto& dp : mt.posDeltas) dp *= s;
        }
        aMin *= s;
        aMax *= s;
        rep.normalized   = true;
        rep.appliedScale = s;
    }

    // 2) Pathological Floating-Pivot Grounding (feet at +195.74m or huge XY offset)
    const glm::vec3 nExt = aMax - aMin;
    const float nH    = std::max(nExt.z, 0.01f);
    const float nMaxE = std::max({ nExt.x, nExt.y, nH });
    const glm::vec2 cXY(0.5f * (aMin.x + aMax.x), 0.5f * (aMin.y + aMax.y));
    const bool farZ  = (std::abs(aMin.z) > std::max(2.0f * nH, 2.0f));
    const bool farXY = (glm::length(cXY) > std::max(3.0f * nMaxE, 5.0f));

    if (rep.normalized || farZ || farXY) {
        const glm::vec3 off(-cXY.x, -cXY.y, -aMin.z);
        for (auto& v : vertices) v.pos += off;
        for (auto& b : bones) {
            b.localRestPos += off;
            b.bindWorldMatrix[3] = glm::vec4(glm::vec3(b.bindWorldMatrix[3]) + off, 1.0f);
            const float det = glm::determinant(glm::mat3(b.bindWorldMatrix));
            b.inverseBindMatrix = (std::abs(det) > 1e-7f) ? glm::inverse(b.bindWorldMatrix) : glm::mat4(1.0f);
        }
        rep.recentered    = true;
        rep.appliedOffset = off;
    }

    return rep;
}

bool GltfCpuLoader::LoadGltfMeshCPU(
    const std::string& filepath,
    GltfCpuMeshData& outData,
    float importScale,
    bool autoNormalize)
{
    outData = GltfCpuMeshData{};
    if (!fs::exists(filepath)) {
        outData.errorMessage = "glTF file not found: " + filepath;
        return false;
    }

    cgltf_options options{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&options, filepath.c_str(), &data) != cgltf_result_success || !data) {
        outData.errorMessage = "cgltf failed to parse: " + filepath;
        return false;
    }
    if (cgltf_load_buffers(&options, data, filepath.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        outData.errorMessage = "cgltf failed to load buffers for: " + filepath;
        return false;
    }

    const fs::path baseDir = fs::path(filepath).parent_path();
    const std::string assetName = fs::path(filepath).stem().string();
    GltfTexIndex texIndex;
    texIndex.scan(baseDir);

    auto toZUp = [](const glm::vec3& p) { return glm::vec3(p.x, -p.z, p.y); };

    auto extractImageSource = [&](const cgltf_image* img, std::vector<unsigned char>& outBytes, std::string& outDiskPath) {
        if (!img) return;
        if (img->buffer_view && img->buffer_view->buffer && img->buffer_view->buffer->data && img->buffer_view->size > 0) {
            const auto* ptr = reinterpret_cast<const unsigned char*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
            outBytes.assign(ptr, ptr + img->buffer_view->size);
            return;
        }
        if (img->uri && img->uri[0]) {
            const std::string uriStr(img->uri);
            if (uriStr.rfind("data:", 0) == 0) {
                DecodeDataUriBase64(uriStr, outBytes);
            } else {
                outDiskPath = texIndex.resolveHint(baseDir, uriStr);
            }
        }
    };

    struct Bucket { std::vector<Vertex> verts; std::vector<uint32_t> indices; };
    std::unordered_map<const cgltf_material*, size_t> matPtrToSlot;
    std::vector<Bucket> buckets;

    auto ensureDefaultSlot = [&]() -> size_t {
        if (!outData.materials.empty()) return 0;
        GltfCpuMaterial cm{};
        cm.name = assetName + "_Default";
        outData.materials.push_back(cm);
        buckets.emplace_back();
        return 0;
    };

    const bool isGltfChar = (data->skins_count > 0 || data->materials_count > 1);

    for (cgltf_size mi = 0; mi < data->materials_count; ++mi) {
        const cgltf_material& mat = data->materials[mi];
        GltfCpuMaterial cm{};
        cm.name = (mat.name && mat.name[0]) ? std::string(mat.name) : (assetName + "_Mat" + std::to_string(mi));

        bool hasBaseColorTex = false;
        bool hasMRTex        = false;

        if (mat.has_pbr_metallic_roughness) {
            const auto& pbr = mat.pbr_metallic_roughness;
            cm.baseColor = glm::vec4(pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2], pbr.base_color_factor[3]);
            cm.metallic  = std::clamp(pbr.metallic_factor, 0.0f, 1.0f);
            cm.roughness = std::clamp(pbr.roughness_factor, 0.0f, 1.0f);
            hasMRTex     = (pbr.metallic_roughness_texture.texture != nullptr);
            if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image) {
                extractImageSource(pbr.base_color_texture.texture->image, cm.albedoEmbeddedBytes, cm.albedoDiskPath);
                hasBaseColorTex = (!cm.albedoEmbeddedBytes.empty() || !cm.albedoDiskPath.empty());
            }
        } else if (mat.has_pbr_specular_glossiness) {
            const auto& sg = mat.pbr_specular_glossiness;
            cm.baseColor = glm::vec4(sg.diffuse_factor[0], sg.diffuse_factor[1], sg.diffuse_factor[2], sg.diffuse_factor[3]);
            cm.metallic  = 0.08f;
            cm.roughness = std::clamp(1.0f - sg.glossiness_factor, 0.12f, 1.0f);
            cm.usedSpecularGlossiness = true;
            if (sg.diffuse_texture.texture && sg.diffuse_texture.texture->image) {
                extractImageSource(sg.diffuse_texture.texture->image, cm.albedoEmbeddedBytes, cm.albedoDiskPath);
                hasBaseColorTex = (!cm.albedoEmbeddedBytes.empty() || !cm.albedoDiskPath.empty());
            }
        }
        if (mat.unlit) {
            cm.unlit     = true;
            cm.metallic  = 0.0f;
            cm.roughness = 0.85f;
        }
        if (mat.normal_texture.texture && mat.normal_texture.texture->image) {
            extractImageSource(mat.normal_texture.texture->image, cm.normalEmbeddedBytes, cm.normalDiskPath);
        }
        if (!hasBaseColorTex) {
            cm.albedoDiskPath = texIndex.resolveByMaterialName(cm.name);
            hasBaseColorTex   = !cm.albedoDiskPath.empty();
        }

        // [FIX-121] Glitched CAD/Anime PBR Guard (e.g. OpenCASCADE metallic=1.0, roughness=0.0 on textured iris!)
        if (hasBaseColorTex && !hasMRTex && !cm.unlit) {
            if (cm.metallic >= 0.95f && cm.roughness <= 0.05f) {
                cm.metallic          = 0.05f;
                cm.roughness         = 0.35f;
                cm.pbrGuardTriggered = true;
            } else if (cm.roughness < 0.12f) {
                cm.roughness         = 0.18f;
            }
        } else {
            cm.roughness = std::clamp(cm.roughness, 0.08f, 1.0f);
        }

        ClassifyRenderModeLocal(cm.name, cm.albedoDiskPath, isGltfChar, cm.alphaMode, cm.doubleSided);
        if (mat.alpha_mode == cgltf_alpha_mode_mask) {
            cm.alphaMode   = 1;
            cm.alphaCutoff = std::clamp(mat.alpha_cutoff, 0.01f, 0.99f);
        } else if (mat.alpha_mode == cgltf_alpha_mode_opaque) {
            cm.alphaMode   = 0;
        }
        if (mat.double_sided) cm.doubleSided = true;

        matPtrToSlot[&mat] = outData.materials.size();
        outData.materials.push_back(std::move(cm));
        buckets.emplace_back();
    }

    // [FIX-121] Multi-Skin Merging & True inverse_bind_matrices Extraction
    const glm::mat4 yUpToZUpMat(
        1.0f,  0.0f, 0.0f, 0.0f,
        0.0f,  0.0f, 1.0f, 0.0f,
        0.0f, -1.0f, 0.0f, 0.0f,
        0.0f,  0.0f, 0.0f, 1.0f
    );
    const glm::mat4 zUpToYUpMat = glm::transpose(yUpToZUpMat);
    const float safeInvScale = (std::abs(importScale) > 1e-6f) ? (1.0f / importScale) : 1.0f;

    std::unordered_map<const cgltf_node*, int> globalNodeToBoneIdx;
    std::unordered_map<const cgltf_skin*, std::vector<int>> skinJointRemap;
    std::vector<const cgltf_node*> mergedJointNodes;

    for (cgltf_size si = 0; si < data->skins_count; ++si) {
        const cgltf_skin& skin = data->skins[si];
        auto& remap = skinJointRemap[&skin];
        remap.resize(skin.joints_count, -1);

        for (cgltf_size ji = 0; ji < skin.joints_count; ++ji) {
            const cgltf_node* jn = skin.joints[ji];
            if (!jn) continue;
            auto it = globalNodeToBoneIdx.find(jn);
            if (it != globalNodeToBoneIdx.end()) {
                remap[ji] = it->second;
                continue;
            }
            const int gIdx = static_cast<int>(outData.bones.size());
            globalNodeToBoneIdx[jn] = gIdx;
            remap[ji] = gIdx;
            mergedJointNodes.push_back(jn);

            Model::ImportedBone b{};
            b.name = (jn->name && jn->name[0]) ? std::string(jn->name) : ("Joint_" + std::to_string(gIdx));
            cgltf_float wm[16] = {};
            cgltf_node_transform_world(jn, wm);
            glm::mat4 yMat = glm::make_mat4(wm);
            glm::mat4 zMat = yUpToZUpMat * yMat * zUpToYUpMat;
            zMat[3] = glm::vec4(glm::vec3(zMat[3]) * importScale, 1.0f);
            b.bindWorldMatrix = zMat;
            b.localRestPos    = glm::vec3(zMat[3]);

            bool usedExplicitIbm = false;
            if (skin.inverse_bind_matrices && ji < skin.inverse_bind_matrices->count) {
                cgltf_float ibmRaw[16] = {};
                if (cgltf_accessor_read_float(skin.inverse_bind_matrices, ji, ibmRaw, 16)) {
                    glm::mat4 ibmY = glm::make_mat4(ibmRaw);
                    glm::mat4 ibmZ = yUpToZUpMat * ibmY * zUpToYUpMat;
                    ibmZ[3] = glm::vec4(glm::vec3(ibmZ[3]) * safeInvScale, 1.0f);
                    bool finite = true;
                    for (int c = 0; c < 4 && finite; ++c)
                        for (int r = 0; r < 4; ++r)
                            if (!std::isfinite(ibmZ[c][r])) finite = false;
                    if (finite && std::abs(glm::determinant(glm::mat3(ibmZ))) > 1e-7f) {
                        b.inverseBindMatrix = ibmZ;
                        usedExplicitIbm = true;
                    }
                }
            }
            if (!usedExplicitIbm) {
                const float det = glm::determinant(glm::mat3(zMat));
                b.inverseBindMatrix = (std::abs(det) > 1e-7f) ? glm::inverse(zMat) : glm::mat4(1.0f);
            }
            outData.bones.push_back(std::move(b));
        }
    }
    for (size_t gi = 0; gi < mergedJointNodes.size(); ++gi) {
        const cgltf_node* p = mergedJointNodes[gi]->parent;
        while (p) {
            auto it = globalNodeToBoneIdx.find(p);
            if (it != globalNodeToBoneIdx.end()) {
                outData.bones[gi].parentIndex = it->second;
                break;
            }
            p = p->parent;
        }
    }

    std::vector<std::pair<int, float>> gltfWeightScratch;
    gltfWeightScratch.reserve(4);
    struct PendingMorph { size_t bucketIdx; uint32_t localVert; glm::vec3 dPos; glm::vec3 dNrm; };
    std::unordered_map<std::string, std::vector<PendingMorph>> pendingMorphs;
    std::vector<std::string> pendingMorphOrder;

    auto appendPrimitive = [&](const cgltf_mesh* ownerMesh, const cgltf_primitive& prim, const glm::mat4& worldMat, const std::vector<int>* jointRemap) {
        if (prim.type != cgltf_primitive_type_triangles &&
            prim.type != cgltf_primitive_type_triangle_strip &&
            prim.type != cgltf_primitive_type_triangle_fan) {
            return;
        }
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

        const uint32_t baseVertex = static_cast<uint32_t>(b.verts.size());
        const glm::mat3 linMat = glm::mat3(worldMat);
        const float det3 = glm::determinant(linMat);
        const glm::mat3 nrmMat = (std::abs(det3) > 1e-8f) ? glm::transpose(glm::inverse(linMat)) : glm::mat3(1.0f);

        for (cgltf_size vi = 0; vi < posAcc->count; ++vi) {
            Vertex v{};
            float pf[3] = { 0, 0, 0 };
            cgltf_accessor_read_float(posAcc, vi, pf, 3);
            const glm::vec4 wp = worldMat * glm::vec4(pf[0], pf[1], pf[2], 1.0f);
            v.pos = toZUp(glm::vec3(wp)) * importScale;

            if (nrmAcc) {
                float nf[3] = { 0, 1, 0 };
                cgltf_accessor_read_float(nrmAcc, vi, nf, 3);
                const glm::vec3 wn = toZUp(nrmMat * glm::vec3(nf[0], nf[1], nf[2]));
                const float nl = glm::length(wn);
                v.normal = (nl > 1e-6f && std::isfinite(nl)) ? (wn / nl) : glm::vec3(0.0f, 0.0f, 1.0f);
                outData.hasAnyNormal = true;
            } else {
                v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
            }

            if (uvAcc) {
                float uvf[2] = { 0, 0 };
                cgltf_accessor_read_float(uvAcc, vi, uvf, 2);
                v.texCoord = glm::vec2(uvf[0], uvf[1]);
            }
            if (jntAcc && wgtAcc) {
                cgltf_uint jv[4] = { 0, 0, 0, 0 };
                cgltf_float wv[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                cgltf_accessor_read_uint(jntAcc, vi, jv, 4);
                cgltf_accessor_read_float(wgtAcc, vi, wv, 4);
                gltfWeightScratch.clear();
                for (int k = 0; k < 4; ++k) {
                    if (wv[k] <= 1e-6f) continue;
                    int mappedBone = static_cast<int>(jv[k]);
                    if (jointRemap && mappedBone >= 0 && static_cast<size_t>(mappedBone) < jointRemap->size()) {
                        mappedBone = (*jointRemap)[static_cast<size_t>(mappedBone)];
                    }
                    if (mappedBone >= 0) gltfWeightScratch.emplace_back(mappedBone, static_cast<float>(wv[k]));
                }
                AssignTop4WeightsLocal(v, gltfWeightScratch);
            }
            v.color = glm::vec3(1.0f);
            b.verts.push_back(v);
        }

        for (cgltf_size ti = 0; ti < prim.targets_count; ++ti) {
            const cgltf_morph_target& mt = prim.targets[ti];
            const cgltf_accessor* dPosAcc = nullptr;
            const cgltf_accessor* dNrmAcc = nullptr;
            for (cgltf_size a = 0; a < mt.attributes_count; ++a) {
                if (mt.attributes[a].type == cgltf_attribute_type_position) dPosAcc = mt.attributes[a].data;
                else if (mt.attributes[a].type == cgltf_attribute_type_normal) dNrmAcc = mt.attributes[a].data;
            }
            if (!dPosAcc) continue;
            const std::string tName = (ownerMesh && ti < ownerMesh->target_names_count && ownerMesh->target_names[ti])
                ? std::string(ownerMesh->target_names[ti])
                : ("Morph_" + std::to_string(ti));
            for (cgltf_size vi = 0; vi < dPosAcc->count && vi < posAcc->count; ++vi) {
                float dp[3] = { 0, 0, 0 };
                cgltf_accessor_read_float(dPosAcc, vi, dp, 3);
                const glm::vec3 dPos = toZUp(linMat * glm::vec3(dp[0], dp[1], dp[2])) * importScale;
                if (glm::dot(dPos, dPos) < 1e-10f) continue;
                glm::vec3 dNrm(0.0f);
                if (dNrmAcc && vi < dNrmAcc->count) {
                    float dn[3] = { 0, 0, 0 };
                    cgltf_accessor_read_float(dNrmAcc, vi, dn, 3);
                    dNrm = toZUp(nrmMat * glm::vec3(dn[0], dn[1], dn[2]));
                }
                auto& vec = pendingMorphs[tName];
                if (vec.empty()) pendingMorphOrder.push_back(tName);
                vec.push_back({ bucketIdx, baseVertex + static_cast<uint32_t>(vi), dPos, dNrm });
            }
        }

        const cgltf_size rawCount = prim.indices ? prim.indices->count : posAcc->count;
        auto readRawIdx = [&](cgltf_size k) -> uint32_t {
            return baseVertex + (prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, k)) : static_cast<uint32_t>(k));
        };
        if (prim.type == cgltf_primitive_type_triangles) {
            for (cgltf_size ii = 0; ii + 2 < rawCount; ii += 3) {
                b.indices.push_back(readRawIdx(ii));
                b.indices.push_back(readRawIdx(ii + 1));
                b.indices.push_back(readRawIdx(ii + 2));
            }
        } else if (prim.type == cgltf_primitive_type_triangle_strip) {
            for (cgltf_size ii = 2; ii < rawCount; ++ii) {
                const uint32_t i0 = readRawIdx(ii - 2);
                const uint32_t i1 = readRawIdx(ii - 1);
                const uint32_t i2 = readRawIdx(ii);
                if (i0 == i1 || i1 == i2 || i0 == i2) continue;
                if ((ii & 1u) == 0u) {
                    b.indices.push_back(i0); b.indices.push_back(i1); b.indices.push_back(i2);
                } else {
                    b.indices.push_back(i1); b.indices.push_back(i0); b.indices.push_back(i2);
                }
            }
        } else if (prim.type == cgltf_primitive_type_triangle_fan) {
            if (rawCount >= 3) {
                const uint32_t hub = readRawIdx(0);
                for (cgltf_size ii = 2; ii < rawCount; ++ii) {
                    b.indices.push_back(hub);
                    b.indices.push_back(readRawIdx(ii - 1));
                    b.indices.push_back(readRawIdx(ii));
                }
            }
        }
    };

    bool loadedAnyNode = false;
    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
        const cgltf_node* node = &data->nodes[ni];
        if (!node->mesh) continue;
        cgltf_float matRaw[16];
        cgltf_node_transform_world(node, matRaw);
        const glm::mat4 worldMat = glm::make_mat4(matRaw);
        const std::vector<int>* remap = nullptr;
        if (node->skin) {
            auto rit = skinJointRemap.find(node->skin);
            if (rit != skinJointRemap.end()) remap = &rit->second;
        }
        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
            appendPrimitive(node->mesh, node->mesh->primitives[pi], worldMat, remap);
        }
        loadedAnyNode = true;
    }
    if (!loadedAnyNode) {
        for (cgltf_size mi = 0; mi < data->meshes_count; ++mi) {
            for (cgltf_size pi = 0; pi < data->meshes[mi].primitives_count; ++pi) {
                appendPrimitive(&data->meshes[mi], data->meshes[mi].primitives[pi], glm::mat4(1.0f), nullptr);
            }
        }
    }

    // Flatten buckets -> unified vertex/index buffers + SubMeshes (materialID = index into outData.materials)
    std::vector<uint32_t> bucketBaseVert(buckets.size(), 0u);
    size_t totalV = 0, totalI = 0;
    for (const auto& b : buckets) { totalV += b.verts.size(); totalI += b.indices.size(); }
    outData.vertices.reserve(totalV);
    outData.indices.reserve(totalI);
    for (size_t bi = 0; bi < buckets.size(); ++bi) {
        const auto& b = buckets[bi];
        if (b.indices.empty()) continue;
        const uint32_t baseV  = static_cast<uint32_t>(outData.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(outData.indices.size());
        bucketBaseVert[bi]    = baseV;
        outData.vertices.insert(outData.vertices.end(), b.verts.begin(), b.verts.end());
        for (uint32_t idx : b.indices) outData.indices.push_back(baseV + idx);

        Model::SubMesh sm{};
        sm.firstIndex = firstI;
        sm.indexCount = static_cast<uint32_t>(b.indices.size());
        sm.materialID = static_cast<uint32_t>(bi);
        if (bi < outData.materials.size()) {
            const auto& m = outData.materials[bi];
            sm.name          = m.name;
            sm.baseColor     = m.baseColor;
            sm.metallic      = m.metallic;
            sm.roughness     = m.roughness;
            sm.alphaMode     = m.alphaMode;
            sm.alphaCutoff   = m.alphaCutoff;
            sm.doubleSided   = m.doubleSided;
            sm.albedoTexPath = m.albedoDiskPath;
        }
        outData.subMeshes.push_back(std::move(sm));
    }

    for (const auto& mName : pendingMorphOrder) {
        const auto& entries = pendingMorphs[mName];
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
        if (!mt.vertexIndices.empty()) outData.morphs.push_back(std::move(mt));
    }
    cgltf_free(data);

    if (outData.vertices.empty() || outData.indices.empty()) {
        outData.errorMessage = "glTF contains 0 triangles: " + filepath;
        return false;
    }

    if (!outData.hasAnyNormal) {
        GenerateNormalsLocal(outData.vertices, outData.indices);
    }

    outData.normReport = NormalizeImportedGeometry(outData.vertices, outData.bones, outData.morphs, autoNormalize, 1.75f);
    return true;
}

} // namespace Cogent::Resources
