#define NOMINMAX
#include "AssetImporter.hpp"
#include "../Core/Logger.hpp"

#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

// Universal zero-bloat loaders
#include "../Vendor/ufbx/ufbx.h"

#define CGLTF_IMPLEMENTATION
#include "../Vendor/cgltf/cgltf.h"

// tinyobjloader implementation already lives in Resources/Model.cpp
#include "tiny_obj_loader.h"

namespace fs = std::filesystem;

namespace Cogent::Resources {

namespace {
    struct CMeshCacheHeader {
        char     magic[4]    = { 'C', 'M', 'S', 'H' };
        uint32_t version     = 1;
        uint64_t sourceSize  = 0;
        int64_t  sourceMtime = 0;
        uint32_t vertexCount = 0;
        uint32_t indexCount  = 0;
        float    baseColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float    metallic    = 0.1f;
        float    roughness   = 0.5f;
        uint32_t texPathLen  = 0;
    };

    std::string GetCacheFilePath(const std::string& sourcePath, float importScale) {
        std::hash<std::string> hasher;
        size_t h = hasher(sourcePath + "@" + std::to_string(static_cast<int>(importScale * 100.0f)));
        char buf[64];
        snprintf(buf, sizeof(buf), ".cogent_cache/%016llx.cmesh", static_cast<unsigned long long>(h));
        return buf;
    }

    bool TryLoadCMeshCache(const std::string& sourcePath, float importScale,
                           std::vector<Vertex>& outVerts, std::vector<uint32_t>& outIndices,
                           glm::vec4& outColor, float& outMetal, float& outRough, std::string& outTexPath) {
        try {
            if (!fs::exists(sourcePath)) return false;
            std::string cachePath = GetCacheFilePath(sourcePath, importScale);
            if (!fs::exists(cachePath)) return false;

            std::ifstream in(cachePath, std::ios::binary);
            if (!in.is_open()) return false;

            CMeshCacheHeader hdr{};
            in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
            if (!in || std::memcmp(hdr.magic, "CMSH", 4) != 0 || hdr.version != 1) return false;

            uint64_t curSize = static_cast<uint64_t>(fs::file_size(sourcePath));
            int64_t  curMtime = static_cast<int64_t>(fs::last_write_time(sourcePath).time_since_epoch().count());
            if (hdr.sourceSize != curSize || hdr.sourceMtime != curMtime) return false;
            if (hdr.vertexCount == 0 || hdr.indexCount == 0) return false;

            outVerts.resize(hdr.vertexCount);
            outIndices.resize(hdr.indexCount);
            in.read(reinterpret_cast<char*>(outVerts.data()), sizeof(Vertex) * hdr.vertexCount);
            in.read(reinterpret_cast<char*>(outIndices.data()), sizeof(uint32_t) * hdr.indexCount);
            if (hdr.texPathLen > 0 && hdr.texPathLen < 1024) {
                outTexPath.resize(hdr.texPathLen);
                in.read(outTexPath.data(), hdr.texPathLen);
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

    void SaveCMeshCache(const std::string& sourcePath, float importScale,
                        const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices,
                        const glm::vec4& color, float metal, float rough, const std::string& texPath) {
        try {
            if (verts.empty() || indices.empty() || !fs::exists(sourcePath)) return;
            fs::create_directories(".cogent_cache");
            std::string cachePath = GetCacheFilePath(sourcePath, importScale);
            std::ofstream out(cachePath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) return;

            CMeshCacheHeader hdr{};
            hdr.sourceSize  = static_cast<uint64_t>(fs::file_size(sourcePath));
            hdr.sourceMtime = static_cast<int64_t>(fs::last_write_time(sourcePath).time_since_epoch().count());
            hdr.vertexCount = static_cast<uint32_t>(verts.size());
            hdr.indexCount  = static_cast<uint32_t>(indices.size());
            hdr.baseColor[0] = color.r; hdr.baseColor[1] = color.g; hdr.baseColor[2] = color.b; hdr.baseColor[3] = color.a;
            hdr.metallic    = metal;
            hdr.roughness   = rough;
            hdr.texPathLen  = static_cast<uint32_t>(texPath.size());

            out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
            out.write(reinterpret_cast<const char*>(verts.data()), sizeof(Vertex) * verts.size());
            out.write(reinterpret_cast<const char*>(indices.data()), sizeof(uint32_t) * indices.size());
            if (!texPath.empty()) {
                out.write(texPath.data(), texPath.size());
            }
        } catch (...) {}
    }

    uint32_t UploadEmbeddedOrDiskTexture(
        GraphicsDevice& device,
        AssetRegistry& registry,
        std::vector<std::unique_ptr<Texture>>& loadedTextures,
        const unsigned char* embeddedData,
        size_t embeddedSize,
        const std::string& diskPath,
        const std::string& label)
    {
        if (embeddedData && embeddedSize > 0) {
            auto tex = std::make_unique<Texture>();
            if (tex->loadFromMemory(device.getDevice(), device.getPhysicalDevice(), device.getCommandPool(), device.getGraphicsQueue(),
                                    embeddedData, embeddedSize, label)) {
                uint32_t slot = registry.registerTexture(label, label, tex->getImageView(), tex->getSampler());
                loadedTextures.push_back(std::move(tex));
                return slot;
            }
        }
        if (!diskPath.empty() && fs::exists(diskPath)) {
            uint32_t existing = registry.findTextureByPath(diskPath);
            if (existing != 0) return existing;
            auto tex = std::make_unique<Texture>();
            tex->load(device.getDevice(), device.getPhysicalDevice(), device.getCommandPool(), device.getGraphicsQueue(), diskPath);
            if (!tex->isLoadedFromFallback() && tex->getImageView() != VK_NULL_HANDLE) {
                uint32_t slot = registry.registerTexture(fs::path(diskPath).filename().string(), diskPath, tex->getImageView(), tex->getSampler());
                loadedTextures.push_back(std::move(tex));
                return slot;
            }
        }
        return 0;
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
        res.materialID = 0;
        res.loadedFromCache = true;
        return res;
    }

    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    glm::vec4 baseColor(1.0f);
    float metallic = 0.12f;
    float roughness = 0.45f;
    std::string albedoTexDiskPath;
    uint32_t albedoTexSlot = 0;
    bool hasAnyNormal = false;

    std::string ext = ToLowerExt(filepath);
    fs::path baseDir = fs::path(filepath).parent_path();

    // 0. Try Fast Binary Cache (.cmesh) first!
    if (TryLoadCMeshCache(filepath, importScale, vertices, indices, baseColor, metallic, roughness, albedoTexDiskPath)) {
        res.loadedFromCache = true;
        if (!albedoTexDiskPath.empty()) {
            albedoTexSlot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, nullptr, 0, albedoTexDiskPath, albedoTexDiskPath);
        }
        hasAnyNormal = true;
    }
    // ========================================================================
    // 1. FBX LOADER (ufbx — Binary & ASCII, auto-converted to Z-up meters!)
    // ========================================================================
    else if (ext == ".fbx") {
        ufbx_load_opts opts{};
        opts.target_axes = ufbx_axes_right_handed_z_up;
        opts.target_unit_meters = 1.0f;
        opts.generate_missing_normals = true;

        ufbx_error err{};
        ufbx_scene* scene = ufbx_load_file(filepath.c_str(), &opts, &err);
        if (!scene) {
            res.errorMessage = std::string("ufbx error: ") + err.description.data;
            LOG_ERROR("AssetImporter: " + res.errorMessage);
            return res;
        }

        // Extract first PBR material + embedded/external diffuse texture if available
        if (scene->materials.count > 0 && scene->materials.data[0]) {
            const ufbx_material* m = scene->materials.data[0];
            if (m->pbr.base_color.has_value) {
                baseColor = glm::vec4(
                    static_cast<float>(m->pbr.base_color.value_vec4.x),
                    static_cast<float>(m->pbr.base_color.value_vec4.y),
                    static_cast<float>(m->pbr.base_color.value_vec4.z),
                    1.0f
                );
            } else if (m->fbx.diffuse_color.has_value) {
                baseColor = glm::vec4(
                    static_cast<float>(m->fbx.diffuse_color.value_vec4.x),
                    static_cast<float>(m->fbx.diffuse_color.value_vec4.y),
                    static_cast<float>(m->fbx.diffuse_color.value_vec4.z),
                    1.0f
                );
            }
            if (m->pbr.metalness.has_value) metallic = std::clamp(static_cast<float>(m->pbr.metalness.value_real), 0.0f, 1.0f);
            if (m->pbr.roughness.has_value) roughness = std::clamp(static_cast<float>(m->pbr.roughness.value_real), 0.05f, 1.0f);

            const ufbx_texture* tex = m->pbr.base_color.texture ? m->pbr.base_color.texture : m->fbx.diffuse_color.texture;
            if (tex) {
                const unsigned char* embData = reinterpret_cast<const unsigned char*>(tex->content.data);
                size_t embSize = tex->content.size;
                std::string candidatePath;
                if (tex->filename.length > 0) {
                    fs::path p(tex->filename.data);
                    if (fs::exists(p)) candidatePath = p.string();
                    else if (fs::exists(baseDir / p.filename())) candidatePath = (baseDir / p.filename()).string();
                }
                albedoTexDiskPath = candidatePath;
                albedoTexSlot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, embData, embSize, candidatePath, res.assetName + "_albedo");
            }
        }

        std::vector<uint32_t> triIndices(64);
        for (size_t ni = 0; ni < scene->nodes.count; ++ni) {
            const ufbx_node* node = scene->nodes.data[ni];
            if (!node || !node->mesh) continue;
            const ufbx_mesh* mesh = node->mesh;

            ufbx_matrix geoToWorld = node->geometry_to_world;
            ufbx_matrix normalMat = ufbx_matrix_for_normals(&geoToWorld);

            for (size_t fi = 0; fi < mesh->faces.count; ++fi) {
                ufbx_face face = mesh->faces.data[fi];
                if (face.num_indices < 3) continue;
                size_t maxTris = face.num_indices - 2;
                if (triIndices.size() < maxTris * 3) triIndices.resize(maxTris * 3);

                uint32_t numTris = ufbx_triangulate_face(triIndices.data(), triIndices.size(), mesh, face);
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
                    if (mesh->vertex_color.exists) {
                        ufbx_vec4 vc = ufbx_get_vertex_vec4(&mesh->vertex_color, idx);
                        v.color = glm::vec3(static_cast<float>(vc.x), static_cast<float>(vc.y), static_cast<float>(vc.z));
                    } else {
                        v.color = glm::vec3(1.0f);
                    }

                    indices.push_back(static_cast<uint32_t>(vertices.size()));
                    vertices.push_back(v);
                }
            }
        }
        ufbx_free_scene(scene);
    }
    // ========================================================================
    // 2. glTF 2.0 / GLB LOADER (cgltf — Embedded Textures + Y-up -> Z-up!)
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

        // Convert glTF right-handed Y-up -> COGENT right-handed Z-up: (x, y, z) -> (x, -z, y)
        auto toZUp = [](const glm::vec3& p) { return glm::vec3(p.x, -p.z, p.y); };

        // Extract first PBR material & texture (embedded .glb buffer_view OR external uri)
        if (data->materials_count > 0) {
            const cgltf_material& mat = data->materials[0];
            if (mat.has_pbr_metallic_roughness) {
                const auto& pbr = mat.pbr_metallic_roughness;
                baseColor = glm::vec4(pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2], pbr.base_color_factor[3]);
                metallic  = std::clamp(pbr.metallic_factor, 0.0f, 1.0f);
                roughness = std::clamp(pbr.roughness_factor, 0.05f, 1.0f);

                if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image) {
                    const cgltf_image* img = pbr.base_color_texture.texture->image;
                    const unsigned char* embPtr = nullptr;
                    size_t embSize = 0;
                    if (img->buffer_view && img->buffer_view->buffer && img->buffer_view->buffer->data) {
                        embPtr = reinterpret_cast<const unsigned char*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
                        embSize = img->buffer_view->size;
                    }
                    std::string diskTex;
                    if (img->uri && std::strncmp(img->uri, "data:", 5) != 0) {
                        fs::path p = baseDir / img->uri;
                        if (fs::exists(p)) diskTex = p.string();
                    }
                    albedoTexDiskPath = diskTex;
                    albedoTexSlot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, embPtr, embSize, diskTex, res.assetName + "_albedo");
                }
            }
        }

        auto appendPrimitive = [&](const cgltf_primitive& prim, const glm::mat4& worldMat) {
            if (prim.type != cgltf_primitive_type_triangles) return;
            const cgltf_accessor* posAcc = nullptr;
            const cgltf_accessor* nrmAcc = nullptr;
            const cgltf_accessor* uvAcc  = nullptr;
            const cgltf_accessor* colAcc = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                const auto& attr = prim.attributes[a];
                if (attr.type == cgltf_attribute_type_position) posAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_normal) nrmAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_texcoord && attr.index == 0) uvAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_color && attr.index == 0) colAcc = attr.data;
            }
            if (!posAcc || posAcc->count == 0) return;

            uint32_t baseVertex = static_cast<uint32_t>(vertices.size());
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
                if (colAcc) {
                    float cf[4] = {1, 1, 1, 1};
                    cgltf_accessor_read_float(colAcc, vi, cf, 4);
                    v.color = glm::vec3(cf[0], cf[1], cf[2]);
                } else {
                    v.color = glm::vec3(1.0f);
                }
                vertices.push_back(v);
            }

            if (prim.indices) {
                for (cgltf_size ii = 0; ii < prim.indices->count; ++ii) {
                    indices.push_back(baseVertex + static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, ii)));
                }
            } else {
                for (cgltf_size ii = 0; ii < posAcc->count; ++ii) {
                    indices.push_back(baseVertex + static_cast<uint32_t>(ii));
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
                appendPrimitive(node->mesh->primitives[pi], worldMat);
            }
            loadedAnyNode = true;
        }
        if (!loadedAnyNode) {
            for (cgltf_size mi = 0; mi < data->meshes_count; ++mi) {
                for (cgltf_size pi = 0; pi < data->meshes[mi].primitives_count; ++pi) {
                    appendPrimitive(data->meshes[mi].primitives[pi], glm::mat4(1.0f));
                }
            }
        }
        cgltf_free(data);
    }
    // ========================================================================
    // 3. WAVEFRONT OBJ LOADER (tinyobjloader + .mtl diffuse texture!)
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

        if (!objMats.empty()) {
            const auto& m = objMats[0];
            baseColor = glm::vec4(m.diffuse[0], m.diffuse[1], m.diffuse[2], 1.0f);
            if (!m.diffuse_texname.empty()) {
                fs::path tp = baseDir / m.diffuse_texname;
                if (fs::exists(tp)) {
                    albedoTexDiskPath = tp.string();
                    albedoTexSlot = UploadEmbeddedOrDiskTexture(device, registry, loadedTextures, nullptr, 0, albedoTexDiskPath, m.diffuse_texname);
                }
            }
        }

        std::unordered_map<Vertex, uint32_t> uniqueVerts;
        for (const auto& shape : shapes) {
            for (const auto& index : shape.mesh.indices) {
                Vertex v{};
                // Convert common OBJ Y-up to Z-up if standard, or keep clean scale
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

                auto it = uniqueVerts.find(v);
                if (it == uniqueVerts.end()) {
                    uint32_t newIdx = static_cast<uint32_t>(vertices.size());
                    uniqueVerts[v] = newIdx;
                    vertices.push_back(v);
                    indices.push_back(newIdx);
                } else {
                    indices.push_back(it->second);
                }
            }
        }
    }

    if (vertices.empty() || indices.empty()) {
        res.errorMessage = "Imported mesh contains 0 triangles: " + filepath;
        LOG_ERROR("AssetImporter: " + res.errorMessage);
        return res;
    }

    if (!hasAnyNormal) {
        GenerateMissingNormals(vertices, indices);
    }

    // Write fast .cmesh binary cache if parsed fresh from source
    if (!res.loadedFromCache) {
        SaveCMeshCache(filepath, importScale, vertices, indices, baseColor, metallic, roughness, albedoTexDiskPath);
    }

    // Upload mesh into DEVICE_LOCAL Vulkan VRAM
    Model gpuModel;
    gpuModel.loadFromMesh(device, vertices, indices);
    int newMeshID = static_cast<int>(meshes.size());
    meshes.push_back(std::move(gpuModel));
    registry.registerMeshMeta(newMeshID, res.assetName, filepath, false);

    // Create MaterialAsset if imported mesh carries a custom texture or PBR tint
    uint32_t matId = 0;
    if (albedoTexSlot != 0) {
        MaterialAsset mat{};
        mat.name = "M_" + res.assetName;
        mat.albedoTexIndex = albedoTexSlot;
        mat.baseColorTint = glm::vec4(1.0f);
        matId = registry.registerMaterial(mat);
    }

    res.success      = true;
    res.meshID       = newMeshID;
    res.materialID   = matId;
    res.texSlot      = albedoTexSlot;
    res.baseColor    = baseColor;
    res.metallic     = metallic;
    res.roughness    = roughness;
    res.vertexCount  = static_cast<uint32_t>(vertices.size());
    res.indexCount   = static_cast<uint32_t>(indices.size());
    res.albedoTexPath = albedoTexDiskPath;

    LOG_INFO("AssetImporter: Loaded '" + res.assetName + "' (MeshID=" + std::to_string(newMeshID)
        + ", Verts=" + std::to_string(res.vertexCount)
        + ", Tris=" + std::to_string(res.indexCount / 3)
        + ", TexSlot=" + std::to_string(albedoTexSlot)
        + (res.loadedFromCache ? ", CACHED .cmesh" : ", FRESH") + ")");
    return res;
}

} // namespace Cogent::Resources
