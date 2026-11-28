#include "usd_loader.hpp"

#include <lightusd-c.h>
#include <lightusd-render-c.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace {

Matrix float16ToRaylib(const float m[16]) {
    // lightusd world_transform is row-major 4x4 (row 3 is translation m[12..14])
    Matrix out{};
    out.m0 = m[0];  out.m4 = m[4];  out.m8  = m[8];  out.m12 = m[12];
    out.m1 = m[1];  out.m5 = m[5];  out.m9  = m[9];  out.m13 = m[13];
    out.m2 = m[2];  out.m6 = m[6];  out.m10 = m[10]; out.m14 = m[14];
    out.m3 = m[3];  out.m7 = m[7];  out.m11 = m[11]; out.m15 = m[15];
    return out;
}

Vector3 transformPosUsd(const Matrix& m, Vector3 v) {
    return {
        m.m0 * v.x + m.m4 * v.y + m.m8  * v.z + m.m12,
        m.m1 * v.x + m.m5 * v.y + m.m9  * v.z + m.m13,
        m.m2 * v.x + m.m6 * v.y + m.m10 * v.z + m.m14
    };
}

} // namespace

bool loadUsdScene(const std::string& path, ViewerScene& outScene, std::string& outError) {
    lightusd_stage* stage = nullptr;
    lightusd_status st = lightusd_stage_load(path.c_str(), nullptr, &stage);
    if (st != LIGHTUSD_OK || !stage) {
        outError = "Failed to load USD stage: " + path;
        return false;
    }

    lightusd_render_config cfg{};
    lightusd_render_config_init(&cfg);
    lightusd_render_scene* rscene = nullptr;
    st = lightusd_render_convert(stage, &cfg, &rscene);
    if (st != LIGHTUSD_OK || !rscene) {
        lightusd_stage_destroy(stage);
        outError = "Failed to convert USD stage to render scene.";
        return false;
    }

    outScene.filePath = path;
    std::string ext = fs::path(path).extension().string();
    for (char& c : ext) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    outScene.formatName = ext.empty() ? "USD" : ext.substr(1);

    lightusd_render_scene_info sinfo{};
    if (lightusd_render_scene_get_info(rscene, &sinfo) == LIGHTUSD_OK && sinfo.meters_per_unit > 0.0f) {
        outScene.hasMetricUnits = true;
        outScene.metersPerUnit = sinfo.meters_per_unit;
    }

    MaterialData md{};
    md.raylibMat = LoadMaterialDefault();
    md.baseColor = {210, 215, 225, 255};
    md.raylibMat.maps[MATERIAL_MAP_DIFFUSE].color = md.baseColor;
    outScene.materials.push_back(md);

    size_t meshCount = lightusd_render_count(rscene, LIGHTUSD_RENDER_MESH);
    size_t nodeCount = lightusd_render_count(rscene, LIGHTUSD_RENDER_NODE);

    // Map mesh_id -> world transform from nodes if available
    std::vector<Matrix> meshWorldMats(meshCount, MatrixIdentity());
    for (size_t ni = 0; ni < nodeCount; ++ni) {
        lightusd_render_node_info ninfo{};
        if (lightusd_render_node_get_info(rscene, static_cast<int32_t>(ni), &ninfo) == LIGHTUSD_OK) {
            if (ninfo.data_id >= 0 && static_cast<size_t>(ninfo.data_id) < meshCount) {
                meshWorldMats[ninfo.data_id] = float16ToRaylib(ninfo.world_transform);
            }
        }
    }

    Vector3 bMin{1e30f, 1e30f, 1e30f};
    Vector3 bMax{-1e30f, -1e30f, -1e30f};
    bool anyVert = false;

    for (size_t mi = 0; mi < meshCount; ++mi) {
        int32_t mid = static_cast<int32_t>(mi);
        lightusd_buffer_view posView{}, triView{}, normView{}, uvView{};
        if (lightusd_render_mesh_buffer(rscene, mid, 0, &posView) != LIGHTUSD_OK || posView.count == 0 || !posView.data) {
            continue;
        }
        if (lightusd_render_mesh_buffer(rscene, mid, LIGHTUSD_MESH_BUF_TRI_INDICES, &triView) != LIGHTUSD_OK || triView.count < 3 || !triView.data) {
            continue;
        }
        bool hasNorm = (lightusd_render_mesh_buffer(rscene, mid, LIGHTUSD_MESH_BUF_NORMALS, &normView) == LIGHTUSD_OK && normView.data && normView.count > 0);
        bool hasUv = (lightusd_render_mesh_buffer(rscene, mid, LIGHTUSD_MESH_BUF_TEXCOORDS0, &uvView) == LIGHTUSD_OK && uvView.data && uvView.count > 0);

        const float* posPtr = static_cast<const float*>(posView.data);
        const uint32_t* triPtr = static_cast<const uint32_t*>(triView.data);
        const float* normPtr = hasNorm ? static_cast<const float*>(normView.data) : nullptr;
        const float* uvPtr = hasUv ? static_cast<const float*>(uvView.data) : nullptr;

        int nodeIdx = static_cast<int>(outScene.nodes.size());
        outScene.nodes.emplace_back();
        outScene.nodes[nodeIdx].globalTransform = meshWorldMats[mi];

        // Emit chunked triangles <= 60000 verts so 16-bit raylib indices never overflow
        size_t totalTriIndices = triView.count - (triView.count % 3);
        const size_t maxIndicesPerChunk = 60000;

        for (size_t offset = 0; offset < totalTriIndices; offset += maxIndicesPerChunk) {
            size_t count = std::min(maxIndicesPerChunk, totalTriIndices - offset);
            int vCount = static_cast<int>(count);
            int tCount = vCount / 3;

            Mesh rMesh{};
            rMesh.vertexCount = vCount;
            rMesh.triangleCount = tCount;
            rMesh.vertices = static_cast<float*>(MemAlloc(vCount * 3 * sizeof(float)));
            rMesh.normals = static_cast<float*>(MemAlloc(vCount * 3 * sizeof(float)));
            rMesh.texcoords = static_cast<float*>(MemAlloc(vCount * 2 * sizeof(float)));
            rMesh.indices = static_cast<unsigned short*>(MemAlloc(vCount * sizeof(unsigned short)));

            for (int t = 0; t < tCount; ++t) {
                uint32_t i0 = triPtr[offset + t * 3 + 0];
                uint32_t i1 = triPtr[offset + t * 3 + 1];
                uint32_t i2 = triPtr[offset + t * 3 + 2];
                if (i0 >= posView.count || i1 >= posView.count || i2 >= posView.count) {
                    i0 = i1 = i2 = 0;
                }
                Vector3 p0{posPtr[i0 * 3 + 0], posPtr[i0 * 3 + 1], posPtr[i0 * 3 + 2]};
                Vector3 p1{posPtr[i1 * 3 + 0], posPtr[i1 * 3 + 1], posPtr[i1 * 3 + 2]};
                Vector3 p2{posPtr[i2 * 3 + 0], posPtr[i2 * 3 + 1], posPtr[i2 * 3 + 2]};

                Vector3 fn = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(p1, p0), Vector3Subtract(p2, p0)));
                if (Vector3Length(fn) < 1e-6f) fn = {0, 1, 0};

                uint32_t triIds[3] = {i0, i1, i2};
                Vector3 ps[3] = {p0, p1, p2};
                for (int k = 0; k < 3; ++k) {
                    int v = t * 3 + k;
                    uint32_t pid = triIds[k];
                    rMesh.vertices[v * 3 + 0] = ps[k].x;
                    rMesh.vertices[v * 3 + 1] = ps[k].y;
                    rMesh.vertices[v * 3 + 2] = ps[k].z;

                    if (normPtr && pid < normView.count) {
                        rMesh.normals[v * 3 + 0] = normPtr[pid * 3 + 0];
                        rMesh.normals[v * 3 + 1] = normPtr[pid * 3 + 1];
                        rMesh.normals[v * 3 + 2] = normPtr[pid * 3 + 2];
                    } else {
                        rMesh.normals[v * 3 + 0] = fn.x;
                        rMesh.normals[v * 3 + 1] = fn.y;
                        rMesh.normals[v * 3 + 2] = fn.z;
                    }

                    if (uvPtr && pid < uvView.count) {
                        rMesh.texcoords[v * 2 + 0] = uvPtr[pid * 2 + 0];
                        rMesh.texcoords[v * 2 + 1] = uvPtr[pid * 2 + 1];
                    } else {
                        rMesh.texcoords[v * 2 + 0] = 0.0f;
                        rMesh.texcoords[v * 2 + 1] = 0.0f;
                    }
                    rMesh.indices[v] = static_cast<unsigned short>(v);

                    Vector3 wp = transformPosUsd(meshWorldMats[mi], ps[k]);
                    bMin.x = std::min(bMin.x, wp.x); bMin.y = std::min(bMin.y, wp.y); bMin.z = std::min(bMin.z, wp.z);
                    bMax.x = std::max(bMax.x, wp.x); bMax.y = std::max(bMax.y, wp.y); bMax.z = std::max(bMax.z, wp.z);
                    anyVert = true;
                }
            }

            UploadMesh(&rMesh, false);
            MeshPart part;
            part.raylibMesh = rMesh;
            part.materialIndex = 0;
            part.nodeIndex = nodeIdx;
            part.isSkinned = false;

            outScene.totalVertices += vCount;
            outScene.totalTriangles += tCount;
            outScene.meshes.push_back(std::move(part));
        }
    }

    lightusd_render_scene_destroy(rscene);
    lightusd_stage_destroy(stage);

    if (!anyVert) {
        outError = "No GeomMesh geometry found in USD file.";
        return false;
    }

    outScene.bounds = {bMin, bMax};
    outScene.hasBounds = true;
    return true;
}
