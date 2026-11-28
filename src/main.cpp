#ifdef HAVE_CAD
#include "cad_loader.hpp"
#endif
#include "camera.hpp"
#include "extra_loaders.hpp"
#include "mesh_loader.hpp"
#include "point_loader.hpp"
#include "point_renderer.hpp"
#include "scene.hpp"
#include "splat_loader.hpp"
#include "splat_renderer.hpp"
#include "ui.hpp"
#include "usd_loader.hpp"

#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <GLES3/gl3.h>
#else
#include <GL/gl.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

volatile std::sig_atomic_t g_quitRequested = 0;

void handleSignal(int) {
    g_quitRequested = 1;
}

#ifdef __EMSCRIPTEN__
#define MESH_GLSL_HEADER "#version 300 es\nprecision highp float;\n"
#else
#define MESH_GLSL_HEADER "#version 330 core\n"
#endif

const char* kMeshVS = MESH_GLSL_HEADER R"(
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;

uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;

out vec3 fragPosition;
out vec2 fragTexCoord;
out vec4 fragColor;
out vec3 fragNormal;

void main() {
    vec4 worldPos = matModel * vec4(vertexPosition, 1.0);
    fragPosition = worldPos.xyz;
    fragTexCoord = vertexTexCoord;
    fragColor = vertexColor;
    fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

const char* kMeshFS = MESH_GLSL_HEADER R"(
in vec3 fragPosition;
in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragNormal;

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec3 viewPos;

out vec4 finalColor;

void main() {
    vec4 texelColor = texture(texture0, fragTexCoord);
    vec4 base = texelColor * colDiffuse * fragColor;
    if (base.a < 0.01) discard;

    vec3 N = normalize(fragNormal);
    if (!gl_FrontFacing) N = -N;

    vec3 V = normalize(viewPos - fragPosition);
    vec3 L1 = normalize(vec3(0.55, 0.80, 0.45));
    vec3 L2 = normalize(vec3(-0.60, 0.30, -0.70));

    float diff1 = max(dot(N, L1), 0.0);
    float diff2 = max(dot(N, L2), 0.0) * 0.35;
    float hemi = 0.5 + 0.5 * N.y;
    vec3 ambient = mix(vec3(0.16, 0.18, 0.22), vec3(0.32, 0.35, 0.40), hemi);

    vec3 H1 = normalize(L1 + V);
    float spec = pow(max(dot(N, H1), 0.0), 32.0) * 0.22;

    vec3 lit = base.rgb * (ambient + diff1 * 0.85 + diff2) + vec3(spec);
    finalColor = vec4(lit, base.a);
}
)";

std::string toLowerExt(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

bool loadAnyFile(
    const std::string& path,
    ViewerScene& scene,
    SplatRenderer& splatRenderer,
    PointRenderer& pointRenderer,
    Shader meshShader,
    ViewerCamera& camera,
    ViewerUIState& ui,
    std::string& outError
) {
    outError.clear();
    if (!fs::exists(path)) {
        outError = "File not found: " + path;
        return false;
    }

    ViewerScene nextScene;
    std::string ext = toLowerExt(path);
    bool ok = false;

    if (ext == ".spz" || ext == ".splat" || ext == ".ksplat" || ext == ".sog") {
        ok = loadSplatScene(path, nextScene, outError);
    } else if (ext == ".ply") {
        if (isGaussianSplatPly(path)) {
            ok = loadSplatScene(path, nextScene, outError);
        } else {
            ok = loadAssimpScene(path, nextScene, outError);
            if (!ok) {
                nextScene.unload();
                nextScene = ViewerScene{};
                ok = loadPointCloudScene(path, nextScene, outError);
            }
        }
    } else if (ext == ".pcd" || ext == ".xyz" || ext == ".pts" || ext == ".asc" || ext == ".las" || ext == ".laz") {
        ok = loadPointCloudScene(path, nextScene, outError);
    } else if (ext == ".wrl" || ext == ".vrml") {
        ok = loadVrmlScene(path, nextScene, outError);
    } else if (ext == ".vox") {
        ok = loadVoxScene(path, nextScene, outError);
    } else if (ext == ".step" || ext == ".stp" || ext == ".iges" || ext == ".igs") {
#ifdef HAVE_CAD
        ok = loadCadScene(path, nextScene, outError);
#else
        outError = "STEP/IGES CAD files require OpenCASCADE (available in desktop build).";
        ok = false;
#endif
    } else if (ext == ".usd" || ext == ".usda" || ext == ".usdc" || ext == ".usdz") {
        ok = loadUsdScene(path, nextScene, outError);
    } else {
        ok = loadAssimpScene(path, nextScene, outError);
    }

    if (!ok) {
        nextScene.unload();
        return false;
    }

    // Apply mesh lighting shader
    for (auto& mat : nextScene.materials) {
        mat.raylibMat.shader = meshShader;
    }

    scene.unload();
    splatRenderer.clear();
    pointRenderer.clear();
    scene = std::move(nextScene);

    if (scene.isSplatScene()) {
        splatRenderer.upload(scene.splats);
    } else if (scene.isPointCloudScene()) {
        pointRenderer.upload(scene.points);
    }

    if (scene.hasBounds) {
        camera.frameBounds(scene.bounds);
    }

    ui.currentAnim = 0;
    ui.currentTime = 0.0;
    ui.playing = scene.hasAnimations();
    ui.animDropdownOpen = false;

    if (scene.hasAnimations()) {
        evaluateSceneAnimation(scene, 0, 0.0);
    }

    return true;
}

void printUsage(const char* prog) {
    std::cout << "Usage: " << prog << " <filename>\n"
              << "Supported 3D meshes: OBJ, FBX, GLB, GLTF, STL, PLY, DAE, 3DS, USD/USDA/USDC/USDZ, 3MF, WRL/VRML, VOX, STEP/STP, IGES/IGS, and more.\n"
              << "Supported point clouds: PCD, XYZ, PTS, ASC, LAS, Point-Cloud PLY.\n"
              << "Supported Gaussian splats: SPZ, SPLAT, KSPLAT, SOG, 3DGS PLY, Compressed PLY.\n";
}

struct AppContext {
    Shader meshShader{};
    int viewPosLoc = -1;
    SplatRenderer splatRenderer;
    PointRenderer pointRenderer;
    ViewerScene scene;
    ViewerCamera camera;
    ViewerUIState ui;
    std::string errorMsg;
};

AppContext* g_app = nullptr;

void runAppFrame() {
    if (!g_app) return;
    auto& app = *g_app;

#ifdef __EMSCRIPTEN__
    {
        double cssW = 0.0, cssH = 0.0;
        if (emscripten_get_element_css_size("#canvas", &cssW, &cssH) == EMSCRIPTEN_RESULT_SUCCESS) {
            int iw = static_cast<int>(cssW);
            int ih = static_cast<int>(cssH);
            if (iw > 0 && ih > 0 && (iw != GetScreenWidth() || ih != GetScreenHeight())) {
                SetWindowSize(iw, ih);
            }
        }
    }
#endif

    float dt = GetFrameTime();
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();

    // Drag & drop support
    if (IsFileDropped()) {
        FilePathList dropped = LoadDroppedFiles();
        if (dropped.count > 0) {
            loadAnyFile(dropped.paths[0], app.scene, app.splatRenderer, app.pointRenderer,
                        app.meshShader, app.camera, app.ui, app.errorMsg);
        }
        UnloadDroppedFiles(dropped);
    }

    // Keyboard shortcuts for UI & playback
    if (IsKeyPressed(KEY_H)) app.ui.showHud = !app.ui.showHud;
    if (IsKeyPressed(KEY_F1)) app.ui.showHelp = !app.ui.showHelp;
    if (IsKeyPressed(KEY_SPACE) && app.scene.hasAnimations()) {
        app.ui.playing = !app.ui.playing;
    }

    if (app.ui.requestResetCamera) {
        if (app.scene.hasBounds) app.camera.frameBounds(app.scene.bounds);
        app.ui.requestResetCamera = false;
    }

    // Advance animation
    if (app.scene.hasAnimations()) {
        const AnimationClip& clip = app.scene.animations[app.ui.currentAnim];
        double dur = std::max(clip.durationSeconds(), 1e-6);
        if (app.ui.playing && !app.ui.scrubbingTimeline) {
            app.ui.currentTime += dt * app.ui.speed;
            if (app.ui.currentTime >= dur) {
                if (app.ui.loop) {
                    app.ui.currentTime = std::fmod(app.ui.currentTime, dur);
                } else {
                    app.ui.currentTime = dur;
                    app.ui.playing = false;
                }
            }
        }
        evaluateSceneAnimation(app.scene, app.ui.currentAnim, app.ui.currentTime);
    }

    BeginDrawing();
    ClearBackground(Color{26, 29, 36, 255});

    // Draw 3D scene
    Camera3D cam3d = app.camera.getRaylibCamera();
    float camPosArr[3] = {cam3d.position.x, cam3d.position.y, cam3d.position.z};
    SetShaderValue(app.meshShader, app.viewPosLoc, camPosArr, SHADER_UNIFORM_VEC3);

    BeginMode3D(cam3d);

    if (app.ui.flipH || app.ui.flipV) {
        rlMatrixMode(RL_PROJECTION);
        rlScalef(app.ui.flipH ? -1.0f : 1.0f, app.ui.flipV ? -1.0f : 1.0f, 1.0f);
        rlMatrixMode(RL_MODELVIEW);
        if (app.ui.flipH != app.ui.flipV) {
            glFrontFace(GL_CW);
        }
    }

    if (app.ui.showGrid) {
        float ext = 10.0f;
        if (app.scene.hasBounds) {
            ext = Vector3Length(Vector3Subtract(app.scene.bounds.max, app.scene.bounds.min));
        }
        float spacing = std::max(0.1f, std::pow(10.0f, std::floor(std::log10(std::max(ext, 0.1f) * 0.15f))));
        DrawGrid(20, spacing);
    }

    if (!app.scene.isSplatScene() && !app.scene.meshes.empty()) {
        if (app.ui.wireframe) rlEnableWireMode();
        for (const auto& part : app.scene.meshes) {
            Matrix xform = MatrixIdentity();
            if (!part.isSkinned && part.nodeIndex >= 0 && part.nodeIndex < static_cast<int>(app.scene.nodes.size())) {
                xform = app.scene.nodes[part.nodeIndex].globalTransform;
            }
            const Material& mat = app.scene.materials[part.materialIndex].raylibMat;
            DrawMesh(part.raylibMesh, mat, xform);
        }
        if (app.ui.wireframe) rlDisableWireMode();
    }

    if (app.scene.isSplatScene()) {
        app.splatRenderer.render(cam3d, sw, sh, app.ui.splatScale, app.ui.flipH, app.ui.flipV);
    } else if (app.scene.isPointCloudScene()) {
        app.pointRenderer.render(cam3d, sw, sh, app.ui.pointSize, app.ui.flipH, app.ui.flipV);
    }

    if (app.ui.showBounds && app.scene.hasBounds) {
        DrawBoundingBox(app.scene.bounds, Color{80, 200, 255, 255});
    }

    EndMode3D();
    if (app.ui.flipH != app.ui.flipV) {
        glFrontFace(GL_CCW);
    }

    // Draw 2D UI overlay & update camera after knowing whether UI captured mouse
    bool uiCaptured = drawViewerUI(app.scene, app.ui, sw, sh, cam3d, app.camera.getDistance(), app.errorMsg);
    app.camera.update(dt, uiCaptured);

    EndDrawing();
}

} // namespace

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE void load_file_from_js(const char* path) {
    if (!g_app || !path) return;
    try {
        loadAnyFile(path, g_app->scene, g_app->splatRenderer, g_app->pointRenderer,
                    g_app->meshShader, g_app->camera, g_app->ui, g_app->errorMsg);
    } catch (const std::exception& e) {
        g_app->errorMsg = std::string("Error: ") + e.what();
    } catch (...) {
        g_app->errorMsg = "Unexpected error loading file.";
    }
}
#endif

int main(int argc, char** argv) {
    std::string initialFile;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        }
        if (initialFile.empty()) {
            initialFile = arg;
        }
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
    InitWindow(1280, 800, "Raylib Mesh & Splat Viewer");
    SetTargetFPS(60);
    initViewerInput();

#ifndef __EMSCRIPTEN__
    struct sigaction sa{};
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
#endif

    g_app = new AppContext();
    AppContext& app = *g_app;

    app.meshShader = LoadShaderFromMemory(kMeshVS, kMeshFS);
    app.viewPosLoc = GetShaderLocation(app.meshShader, "viewPos");
    app.splatRenderer.init();
    app.pointRenderer.init();

    if (!initialFile.empty()) {
        if (!loadAnyFile(initialFile, app.scene, app.splatRenderer, app.pointRenderer,
                         app.meshShader, app.camera, app.ui, app.errorMsg)) {
            std::cerr << "Error loading '" << initialFile << "': " << app.errorMsg << "\n";
        }
    } else {
#ifdef __EMSCRIPTEN__
        app.errorMsg = "Click 'Open File' (top-right) or drag & drop a 3D mesh, point cloud, or splat file.";
#else
        app.errorMsg = "No file specified on command line. Drag & drop a 3D mesh, point cloud, or splat file onto this window.";
#endif
    }

#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop(runAppFrame, 0, 0);
    return 0;
#else
    while (!WindowShouldClose() && !g_quitRequested) {
        runAppFrame();
    }

    app.scene.unload();
    app.splatRenderer.shutdown();
    app.pointRenderer.shutdown();
    UnloadShader(app.meshShader);
    delete g_app;
    g_app = nullptr;
    CloseWindow();
    return 0;
#endif
}
