#pragma once

#include "scene.hpp"
#include <raylib.h>
#include <vector>

class PointRenderer {
public:
    PointRenderer() = default;
    ~PointRenderer();

    bool init();
    void shutdown();

    void upload(const std::vector<PointVertex>& points);
    void clear();
    void render(const Camera3D& camera, int screenW, int screenH, float pointSize = 3.0f, bool flipH = false, bool flipV = false);

private:
    bool initialized_ = false;
    Shader shader_{};
    int locMvp_ = -1;
    int locPointSize_ = -1;

    unsigned int vao_ = 0;
    unsigned int vbo_ = 0;
    size_t count_ = 0;
};
