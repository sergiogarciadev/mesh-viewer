#pragma once

#include "scene.hpp"
#include <raylib.h>
#include <cstdint>
#include <vector>

class SplatRenderer {
public:
    SplatRenderer() = default;
    ~SplatRenderer();

    bool init();
    void shutdown();

    void upload(const std::vector<GaussianSplat>& splats);
    void clear();
    void render(const Camera3D& camera, int screenW, int screenH, float splatScale = 1.0f, bool flipH = false, bool flipV = false);

    size_t splatCount() const { return splats_.size(); }

private:
    struct SplatInstance {
        float pos[3];
        float scale[3];
        float rot[4];
        float color[4]; // r, g, b, opacity
    };

    bool initialized_ = false;
    Shader shader_{};
    int locView_ = -1;
    int locProj_ = -1;
    int locViewport_ = -1;
    int locSplatScale_ = -1;

    unsigned int vao_ = 0;
    unsigned int quadVbo_ = 0;
    unsigned int instanceVbo_ = 0;

    std::vector<GaussianSplat> splats_;
    std::vector<SplatInstance> sortedInstances_;
    std::vector<std::pair<float, uint32_t>> sortKeys_;
    Vector3 lastSortCamPos_{1e30f, 1e30f, 1e30f};
    Vector3 lastSortCamDir_{0, 0, 0};
    bool needsSort_ = true;
};
