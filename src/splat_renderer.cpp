#include "splat_renderer.hpp"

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
#include <cmath>
#include <cstring>

namespace {

#ifdef __EMSCRIPTEN__
#define p_glGenVertexArrays glGenVertexArrays
#define p_glBindVertexArray glBindVertexArray
#define p_glDeleteVertexArrays glDeleteVertexArrays
#define p_glGenBuffers glGenBuffers
#define p_glBindBuffer glBindBuffer
#define p_glDeleteBuffers glDeleteBuffers
#define p_glBufferData glBufferData
#define p_glBufferSubData glBufferSubData
#define p_glEnableVertexAttribArray glEnableVertexAttribArray
#define p_glVertexAttribPointer glVertexAttribPointer
#define p_glVertexAttribDivisor glVertexAttribDivisor
#define p_glDrawArraysInstanced glDrawArraysInstanced
bool loadGLFunctions() { return true; }
#else
// Minimal GL 3.3 function pointers loaded dynamically to avoid header/glad conflicts
PFNGLGENVERTEXARRAYSPROC p_glGenVertexArrays = nullptr;
PFNGLBINDVERTEXARRAYPROC p_glBindVertexArray = nullptr;
PFNGLDELETEVERTEXARRAYSPROC p_glDeleteVertexArrays = nullptr;
PFNGLGENBUFFERSPROC p_glGenBuffers = nullptr;
PFNGLBINDBUFFERPROC p_glBindBuffer = nullptr;
PFNGLDELETEBUFFERSPROC p_glDeleteBuffers = nullptr;
PFNGLBUFFERDATAPROC p_glBufferData = nullptr;
PFNGLBUFFERSUBDATAPROC p_glBufferSubData = nullptr;
PFNGLENABLEVERTEXATTRIBARRAYPROC p_glEnableVertexAttribArray = nullptr;
PFNGLVERTEXATTRIBPOINTERPROC p_glVertexAttribPointer = nullptr;
PFNGLVERTEXATTRIBDIVISORPROC p_glVertexAttribDivisor = nullptr;
PFNGLDRAWARRAYSINSTANCEDPROC p_glDrawArraysInstanced = nullptr;

template <typename T>
void loadGLFunc(T& fn, const char* name) {
    if (!fn) {
        fn = reinterpret_cast<T>(dlsym(RTLD_DEFAULT, name));
    }
}

bool loadGLFunctions() {
    loadGLFunc(p_glGenVertexArrays, "glGenVertexArrays");
    loadGLFunc(p_glBindVertexArray, "glBindVertexArray");
    loadGLFunc(p_glDeleteVertexArrays, "glDeleteVertexArrays");
    loadGLFunc(p_glGenBuffers, "glGenBuffers");
    loadGLFunc(p_glBindBuffer, "glBindBuffer");
    loadGLFunc(p_glDeleteBuffers, "glDeleteBuffers");
    loadGLFunc(p_glBufferData, "glBufferData");
    loadGLFunc(p_glBufferSubData, "glBufferSubData");
    loadGLFunc(p_glEnableVertexAttribArray, "glEnableVertexAttribArray");
    loadGLFunc(p_glVertexAttribPointer, "glVertexAttribPointer");
    loadGLFunc(p_glVertexAttribDivisor, "glVertexAttribDivisor");
    loadGLFunc(p_glDrawArraysInstanced, "glDrawArraysInstanced");

    return p_glGenVertexArrays && p_glBindVertexArray && p_glDeleteVertexArrays &&
           p_glGenBuffers && p_glBindBuffer && p_glDeleteBuffers &&
           p_glBufferData && p_glBufferSubData &&
           p_glEnableVertexAttribArray && p_glVertexAttribPointer &&
           p_glVertexAttribDivisor && p_glDrawArraysInstanced;
}
#endif

#ifdef __EMSCRIPTEN__
#define GLSL_HEADER "#version 300 es\nprecision highp float;\n"
#else
#define GLSL_HEADER "#version 330 core\n"
#endif

const char* kSplatVS = GLSL_HEADER R"(
layout(location = 0) in vec2 aQuad;
layout(location = 1) in vec3 aPos;
layout(location = 2) in vec3 aScale;
layout(location = 3) in vec4 aRot;
layout(location = 4) in vec4 aColor;

uniform mat4 uView;
uniform mat4 uProj;
uniform vec2 uViewport;
uniform float uSplatScale;

out vec2 vQuad;
out vec4 vColor;

mat3 quatToMat3(vec4 q) {
    float w = q.x, x = q.y, y = q.z, z = q.w;
    return mat3(
        1.0 - 2.0*(y*y + z*z), 2.0*(x*y + w*z),       2.0*(x*z - w*y),
        2.0*(x*y - w*z),       1.0 - 2.0*(x*x + z*z), 2.0*(y*z + w*x),
        2.0*(x*z + w*y),       2.0*(y*z - w*x),       1.0 - 2.0*(x*x + y*y)
    );
}

void main() {
    vec4 viewPos = uView * vec4(aPos, 1.0);
    if (viewPos.z > -0.05) {
        gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
        vQuad = vec2(10.0);
        vColor = vec4(0.0);
        return;
    }

    mat3 R = quatToMat3(aRot);
    vec3 s = aScale * uSplatScale;
    mat3 M = mat3(R[0] * s.x, R[1] * s.y, R[2] * s.z);
    mat3 Sigma3D = M * transpose(M);

    mat3 W = mat3(uView);
    mat3 SigmaView = W * Sigma3D * transpose(W);

    vec2 focal = 0.5 * uViewport * vec2(uProj[0][0], uProj[1][1]);
    float z = viewPos.z;
    float invZ = 1.0 / z;
    float invZ2 = invZ * invZ;

    // Jacobian in column-major order
    mat3 J = mat3(
        focal.x * invZ, 0.0, 0.0,
        0.0, focal.y * invZ, 0.0,
        -focal.x * viewPos.x * invZ2, -focal.y * viewPos.y * invZ2, 0.0
    );

    mat3 cov2D = J * SigmaView * transpose(J);
    float a = cov2D[0][0] + 0.3;
    float b = cov2D[0][1];
    float c = cov2D[1][1] + 0.3;

    float mid = 0.5 * (a + c);
    float det = a * c - b * b;
    float disc = sqrt(max(0.01, mid * mid - det));
    float lambda1 = mid + disc;
    float lambda2 = max(0.1, mid - disc);

    vec2 eigVec = vec2(b, lambda1 - a);
    float eigLen = length(eigVec);
    vec2 v1 = (eigLen > 1e-6) ? (eigVec / eigLen) : vec2(1.0, 0.0);
    vec2 v2 = vec2(-v1.y, v1.x);

    float r1 = min(ceil(3.0 * sqrt(lambda1)), 1024.0);
    float r2 = min(ceil(3.0 * sqrt(lambda2)), 1024.0);

    vec2 ndcOffset = (aQuad.x * r1 * v1 + aQuad.y * r2 * v2) / (0.5 * uViewport);
    vec4 clipPos = uProj * viewPos;
    gl_Position = vec4(clipPos.xy + ndcOffset * clipPos.w, clipPos.z, clipPos.w);

    vQuad = aQuad * 3.0;
    vColor = aColor;
}
)";

const char* kSplatFS = GLSL_HEADER R"(
in vec2 vQuad;
in vec4 vColor;

out vec4 FragColor;

void main() {
    float r2 = dot(vQuad, vQuad);
    if (r2 > 9.0) discard;
    float gauss = exp(-0.5 * r2);
    float alpha = min(0.99, vColor.a * gauss);
    if (alpha < (1.0 / 255.0)) discard;
    FragColor = vec4(vColor.rgb, alpha);
}
)";

} // namespace

SplatRenderer::~SplatRenderer() {
    shutdown();
}

bool SplatRenderer::init() {
    if (initialized_) return true;
    if (!loadGLFunctions()) {
        TraceLog(LOG_WARNING, "SplatRenderer: Failed to load OpenGL 3.3 instancing functions");
        return false;
    }

    shader_ = LoadShaderFromMemory(kSplatVS, kSplatFS);
    if (shader_.id == 0) {
        TraceLog(LOG_WARNING, "SplatRenderer: Failed to compile splat shader");
        return false;
    }

    locView_ = GetShaderLocation(shader_, "uView");
    locProj_ = GetShaderLocation(shader_, "uProj");
    locViewport_ = GetShaderLocation(shader_, "uViewport");
    locSplatScale_ = GetShaderLocation(shader_, "uSplatScale");

    static const float quadVerts[12] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
         1.0f,  1.0f,
        -1.0f, -1.0f,
         1.0f,  1.0f,
        -1.0f,  1.0f
    };

    p_glGenVertexArrays(1, &vao_);
    p_glBindVertexArray(vao_);

    p_glGenBuffers(1, &quadVbo_);
    p_glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    p_glBufferData(GL_ARRAY_BUFFER, sizeof(quadVerts), quadVerts, GL_STATIC_DRAW);
    p_glEnableVertexAttribArray(0);
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);

    p_glGenBuffers(1, &instanceVbo_);
    p_glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
    p_glBufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_DYNAMIC_DRAW);

    const GLsizei stride = sizeof(SplatInstance);
    // aPos
    p_glEnableVertexAttribArray(1);
    p_glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SplatInstance, pos)));
    p_glVertexAttribDivisor(1, 1);
    // aScale
    p_glEnableVertexAttribArray(2);
    p_glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SplatInstance, scale)));
    p_glVertexAttribDivisor(2, 1);
    // aRot
    p_glEnableVertexAttribArray(3);
    p_glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SplatInstance, rot)));
    p_glVertexAttribDivisor(3, 1);
    // aColor
    p_glEnableVertexAttribArray(4);
    p_glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(SplatInstance, color)));
    p_glVertexAttribDivisor(4, 1);

    p_glBindVertexArray(0);
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);

    initialized_ = true;
    return true;
}

void SplatRenderer::shutdown() {
    if (!initialized_) return;
    if (instanceVbo_) { p_glDeleteBuffers(1, &instanceVbo_); instanceVbo_ = 0; }
    if (quadVbo_) { p_glDeleteBuffers(1, &quadVbo_); quadVbo_ = 0; }
    if (vao_) { p_glDeleteVertexArrays(1, &vao_); vao_ = 0; }
    if (shader_.id != 0) { UnloadShader(shader_); shader_ = Shader{}; }
    initialized_ = false;
}

void SplatRenderer::clear() {
    splats_.clear();
    sortedInstances_.clear();
    sortKeys_.clear();
    needsSort_ = true;
}

void SplatRenderer::upload(const std::vector<GaussianSplat>& splats) {
    splats_ = splats;
    sortedInstances_.resize(splats_.size());
    sortKeys_.resize(splats_.size());
    needsSort_ = true;

    if (initialized_ && !splats_.empty()) {
        p_glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
        p_glBufferData(GL_ARRAY_BUFFER, splats_.size() * sizeof(SplatInstance), nullptr, GL_DYNAMIC_DRAW);
        p_glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
}

void SplatRenderer::render(const Camera3D& camera, int screenW, int screenH, float splatScale, bool flipH, bool flipV) {
    if (!initialized_ || splats_.empty()) return;

    Vector3 camDir = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
    float posDelta = Vector3Distance(camera.position, lastSortCamPos_);
    float dirDot = Vector3DotProduct(camDir, lastSortCamDir_);

    if (needsSort_ || posDelta > 0.01f || dirDot < 0.999f) {
        size_t n = splats_.size();
        for (size_t i = 0; i < n; ++i) {
            const GaussianSplat& s = splats_[i];
            float dx = s.pos[0] - camera.position.x;
            float dy = s.pos[1] - camera.position.y;
            float dz = s.pos[2] - camera.position.z;
            float depth = dx * camDir.x + dy * camDir.y + dz * camDir.z;
            if (!std::isfinite(depth)) depth = -1e30f;
            sortKeys_[i] = {depth, static_cast<uint32_t>(i)};
        }
        // Back-to-front: largest depth first
        std::sort(sortKeys_.begin(), sortKeys_.end(),
            [](const std::pair<float, uint32_t>& a, const std::pair<float, uint32_t>& b) {
                return a.first > b.first;
            });

        for (size_t i = 0; i < n; ++i) {
            const GaussianSplat& s = splats_[sortKeys_[i].second];
            SplatInstance& inst = sortedInstances_[i];
            inst.pos[0] = s.pos[0]; inst.pos[1] = s.pos[1]; inst.pos[2] = s.pos[2];
            inst.scale[0] = s.scale[0]; inst.scale[1] = s.scale[1]; inst.scale[2] = s.scale[2];
            inst.rot[0] = s.rot[0]; inst.rot[1] = s.rot[1]; inst.rot[2] = s.rot[2]; inst.rot[3] = s.rot[3];
            inst.color[0] = s.color[0]; inst.color[1] = s.color[1]; inst.color[2] = s.color[2];
            inst.color[3] = s.opacity;
        }

        p_glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
        p_glBufferSubData(GL_ARRAY_BUFFER, 0, n * sizeof(SplatInstance), sortedInstances_.data());
        p_glBindBuffer(GL_ARRAY_BUFFER, 0);

        lastSortCamPos_ = camera.position;
        lastSortCamDir_ = camDir;
        needsSort_ = false;
    }

    // Flush rlgl before raw GL draw
    rlDrawRenderBatchActive();

    Matrix viewMat = MatrixLookAt(camera.position, camera.target, camera.up);
    float aspect = static_cast<float>(screenW) / static_cast<float>(std::max(1, screenH));
    Matrix projMat = MatrixPerspective(camera.fovy * DEG2RAD, aspect, 0.01f, 2000.0f);
    if (flipH) projMat.m0 = -projMat.m0;
    if (flipV) projMat.m5 = -projMat.m5;
    float viewport[2] = {static_cast<float>(screenW), static_cast<float>(screenH)};

    BeginBlendMode(BLEND_ALPHA);
    rlDrawRenderBatchActive();

    rlEnableShader(shader_.id);
    SetShaderValueMatrix(shader_, locView_, viewMat);
    SetShaderValueMatrix(shader_, locProj_, projMat);
    SetShaderValue(shader_, locViewport_, viewport, SHADER_UNIFORM_VEC2);
    SetShaderValue(shader_, locSplatScale_, &splatScale, SHADER_UNIFORM_FLOAT);

    rlDisableDepthMask();
    rlDisableBackfaceCulling();

    p_glBindVertexArray(vao_);
    p_glDrawArraysInstanced(GL_TRIANGLES, 0, 6, static_cast<GLsizei>(sortedInstances_.size()));
    p_glBindVertexArray(0);

    rlEnableBackfaceCulling();
    rlEnableDepthMask();
    rlEnableShader(rlGetShaderIdDefault());
    EndBlendMode();
}
