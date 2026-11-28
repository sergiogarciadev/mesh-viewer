#include "point_renderer.hpp"

#include <raymath.h>
#include <rlgl.h>
#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#else
#include <GL/gl.h>
#include <GL/glext.h>
#include <dlfcn.h>
#endif
#include <algorithm>

namespace {

#ifdef __EMSCRIPTEN__
#define p_glGenVertexArrays glGenVertexArrays
#define p_glBindVertexArray glBindVertexArray
#define p_glDeleteVertexArrays glDeleteVertexArrays
#define p_glGenBuffers glGenBuffers
#define p_glBindBuffer glBindBuffer
#define p_glDeleteBuffers glDeleteBuffers
#define p_glBufferData glBufferData
#define p_glEnableVertexAttribArray glEnableVertexAttribArray
#define p_glVertexAttribPointer glVertexAttribPointer
bool loadPointGL() { return true; }
#define GLSL_HEADER "#version 300 es\nprecision highp float;\n"
#else
PFNGLGENVERTEXARRAYSPROC p_glGenVertexArrays = nullptr;
PFNGLBINDVERTEXARRAYPROC p_glBindVertexArray = nullptr;
PFNGLDELETEVERTEXARRAYSPROC p_glDeleteVertexArrays = nullptr;
PFNGLGENBUFFERSPROC p_glGenBuffers = nullptr;
PFNGLBINDBUFFERPROC p_glBindBuffer = nullptr;
PFNGLDELETEBUFFERSPROC p_glDeleteBuffers = nullptr;
PFNGLBUFFERDATAPROC p_glBufferData = nullptr;
PFNGLENABLEVERTEXATTRIBARRAYPROC p_glEnableVertexAttribArray = nullptr;
PFNGLVERTEXATTRIBPOINTERPROC p_glVertexAttribPointer = nullptr;

template <typename T>
void loadGL(T& fn, const char* name) {
    if (!fn) fn = reinterpret_cast<T>(dlsym(RTLD_DEFAULT, name));
}

bool loadPointGL() {
    loadGL(p_glGenVertexArrays, "glGenVertexArrays");
    loadGL(p_glBindVertexArray, "glBindVertexArray");
    loadGL(p_glDeleteVertexArrays, "glDeleteVertexArrays");
    loadGL(p_glGenBuffers, "glGenBuffers");
    loadGL(p_glBindBuffer, "glBindBuffer");
    loadGL(p_glDeleteBuffers, "glDeleteBuffers");
    loadGL(p_glBufferData, "glBufferData");
    loadGL(p_glEnableVertexAttribArray, "glEnableVertexAttribArray");
    loadGL(p_glVertexAttribPointer, "glVertexAttribPointer");
    return p_glGenVertexArrays && p_glBindVertexArray && p_glDeleteVertexArrays &&
           p_glGenBuffers && p_glBindBuffer && p_glDeleteBuffers &&
           p_glBufferData && p_glEnableVertexAttribArray && p_glVertexAttribPointer;
}
#define GLSL_HEADER "#version 330 core\n"
#endif

const char* kPointVS = GLSL_HEADER R"(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aColor;

uniform mat4 uMvp;
uniform float uPointSize;

out vec4 vColor;

void main() {
    gl_Position = uMvp * vec4(aPos, 1.0);
    gl_PointSize = uPointSize;
    vColor = aColor;
}
)";

const char* kPointFS = GLSL_HEADER R"(
in vec4 vColor;
out vec4 FragColor;

void main() {
    vec2 d = gl_PointCoord * 2.0 - 1.0;
    if (dot(d, d) > 1.0) discard;
    FragColor = vColor;
}
)";

} // namespace

PointRenderer::~PointRenderer() {
    shutdown();
}

bool PointRenderer::init() {
    if (initialized_) return true;
    if (!loadPointGL()) return false;

    shader_ = LoadShaderFromMemory(kPointVS, kPointFS);
    if (shader_.id == 0) return false;

    locMvp_ = GetShaderLocation(shader_, "uMvp");
    locPointSize_ = GetShaderLocation(shader_, "uPointSize");

    p_glGenVertexArrays(1, &vao_);
    p_glGenBuffers(1, &vbo_);
    p_glBindVertexArray(vao_);
    p_glBindBuffer(GL_ARRAY_BUFFER, vbo_);

    p_glEnableVertexAttribArray(0);
    p_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(PointVertex), reinterpret_cast<void*>(offsetof(PointVertex, pos)));
    p_glEnableVertexAttribArray(1);
    p_glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(PointVertex), reinterpret_cast<void*>(offsetof(PointVertex, color)));

    p_glBindVertexArray(0);
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);

    initialized_ = true;
    return true;
}

void PointRenderer::shutdown() {
    if (!initialized_) return;
    if (vbo_) { p_glDeleteBuffers(1, &vbo_); vbo_ = 0; }
    if (vao_) { p_glDeleteVertexArrays(1, &vao_); vao_ = 0; }
    if (shader_.id != 0) { UnloadShader(shader_); shader_ = Shader{}; }
    initialized_ = false;
}

void PointRenderer::upload(const std::vector<PointVertex>& points) {
    count_ = points.size();
    if (!initialized_ || points.empty()) return;
    p_glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    p_glBufferData(GL_ARRAY_BUFFER, points.size() * sizeof(PointVertex), points.data(), GL_STATIC_DRAW);
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void PointRenderer::clear() {
    count_ = 0;
}

void PointRenderer::render(const Camera3D& camera, int screenW, int screenH, float pointSize, bool flipH, bool flipV) {
    if (!initialized_ || count_ == 0) return;

    rlDrawRenderBatchActive();

    Matrix viewMat = MatrixLookAt(camera.position, camera.target, camera.up);
    float aspect = static_cast<float>(screenW) / static_cast<float>(std::max(1, screenH));
    Matrix projMat = MatrixPerspective(camera.fovy * DEG2RAD, aspect, 0.01f, 5000.0f);
    if (flipH) projMat.m0 = -projMat.m0;
    if (flipV) projMat.m5 = -projMat.m5;
    Matrix mvp = MatrixMultiply(viewMat, projMat);

#ifndef __EMSCRIPTEN__
    glEnable(GL_PROGRAM_POINT_SIZE);
#endif
    rlEnableShader(shader_.id);
    SetShaderValueMatrix(shader_, locMvp_, mvp);
    SetShaderValue(shader_, locPointSize_, &pointSize, SHADER_UNIFORM_FLOAT);

    p_glBindVertexArray(vao_);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(count_));
    p_glBindVertexArray(0);

    rlEnableShader(rlGetShaderIdDefault());
#ifndef __EMSCRIPTEN__
    glDisable(GL_PROGRAM_POINT_SIZE);
#endif
}
