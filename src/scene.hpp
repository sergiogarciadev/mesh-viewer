#pragma once

#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct MaterialData {
    Material raylibMat{};
    bool hasTexture = false;
    Texture2D diffuseTex{};
    Color baseColor = WHITE;
};

struct SkinBone {
    std::string name;
    Matrix offsetMatrix = MatrixIdentity();
    int nodeIndex = -1;
};

struct VertexSkin {
    int boneIds[4] = {0, 0, 0, 0};
    float weights[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

struct MeshPart {
    Mesh raylibMesh{};
    int materialIndex = 0;
    int nodeIndex = -1;
    bool isSkinned = false;

    // CPU skinning buffers (populated when isSkinned == true)
    std::vector<Vector3> restPositions;
    std::vector<Vector3> restNormals;
    std::vector<VertexSkin> skinData;
    std::vector<SkinBone> bones;
    std::vector<Vector3> deformedPositions;
    std::vector<Vector3> deformedNormals;
};

struct SceneNode {
    std::string name;
    int parentIndex = -1;
    std::vector<int> children;
    Matrix localTransform = MatrixIdentity();
    Matrix globalTransform = MatrixIdentity();
};

struct AnimationChannel {
    int nodeIndex = -1;
    std::vector<std::pair<double, Vector3>> posKeys;
    std::vector<std::pair<double, Quaternion>> rotKeys;
    std::vector<std::pair<double, Vector3>> scaleKeys;
};

struct AnimationClip {
    std::string name;
    double durationTicks = 0.0;
    double ticksPerSecond = 25.0;
    std::vector<AnimationChannel> channels;

    double durationSeconds() const {
        double tps = (ticksPerSecond > 0.0) ? ticksPerSecond : 25.0;
        return durationTicks / tps;
    }
};

struct GaussianSplat {
    float pos[3];
    float scale[3];
    float rot[4];   // w, x, y, z (normalized)
    float color[3]; // r, g, b in [0, 1]
    float opacity;  // alpha in [0, 1]
};

struct PointVertex {
    float pos[3];
    unsigned char color[4];
};

struct ViewerScene {
    std::string filePath;
    std::string formatName;

    BoundingBox bounds{{0, 0, 0}, {0, 0, 0}};
    bool hasBounds = false;
    bool hasMetricUnits = false;
    float metersPerUnit = 1.0f;

    // Mesh data
    std::vector<MaterialData> materials;
    std::vector<MeshPart> meshes;
    std::vector<SceneNode> nodes;
    Matrix globalInverseTransform = MatrixIdentity();
    std::vector<AnimationClip> animations;

    // Gaussian splat data
    std::vector<GaussianSplat> splats;

    // Point cloud data
    std::vector<PointVertex> points;

    // Stats
    size_t totalVertices = 0;
    size_t totalTriangles = 0;

    bool isSplatScene() const { return !splats.empty() && meshes.empty(); }
    bool isPointCloudScene() const { return !points.empty() && meshes.empty() && splats.empty(); }
    bool hasAnimations() const { return !animations.empty(); }

    void unload() {
        for (auto& m : meshes) {
            UnloadMesh(m.raylibMesh);
        }
        meshes.clear();
        for (auto& mat : materials) {
            if (mat.hasTexture) {
                UnloadTexture(mat.diffuseTex);
            }
            // Prevent UnloadMaterial from unloading shared meshShader or default texture
            mat.raylibMat.shader.id = rlGetShaderIdDefault();
            mat.raylibMat.shader.locs = nullptr;
            if (mat.raylibMat.maps) {
                mat.raylibMat.maps[MATERIAL_MAP_DIFFUSE].texture.id = rlGetTextureIdDefault();
            }
            UnloadMaterial(mat.raylibMat);
        }
        materials.clear();
        nodes.clear();
        animations.clear();
        splats.clear();
        points.clear();
        totalVertices = 0;
        totalTriangles = 0;
        hasBounds = false;
    }
};
