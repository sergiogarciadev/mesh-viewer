#include "ui.hpp"

#include <raymath.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace {

#ifdef __EMSCRIPTEN__
Vector2 s_webMousePos{0.0f, 0.0f};
bool s_webMouseSeen = false;

void updateWebMousePos(const EmscriptenMouseEvent* e) {
    double cw = EM_ASM_DOUBLE({
        var c = (typeof Module !== 'undefined' && Module.canvas) ? Module.canvas : document.getElementById('canvas');
        return c ? c.clientWidth : window.innerWidth;
    });
    double ch = EM_ASM_DOUBLE({
        var c = (typeof Module !== 'undefined' && Module.canvas) ? Module.canvas : document.getElementById('canvas');
        return c ? c.clientHeight : window.innerHeight;
    });
    float sx = (cw > 0.0) ? static_cast<float>(GetScreenWidth()) / static_cast<float>(cw) : 1.0f;
    float sy = (ch > 0.0) ? static_cast<float>(GetScreenHeight()) / static_cast<float>(ch) : 1.0f;
    s_webMousePos.x = static_cast<float>(e->targetX) * sx;
    s_webMousePos.y = static_cast<float>(e->targetY) * sy;
    s_webMouseSeen = true;
}

EM_BOOL onWebMouse(int /*eventType*/, const EmscriptenMouseEvent* e, void* /*userData*/) {
    updateWebMousePos(e);
    return EM_FALSE;
}
#endif

bool uiButton(Rectangle rect, const char* label, bool active = false, bool accent = false) {
    Vector2 mp = getViewerMousePosition();
    bool hovered = CheckCollisionPointRec(mp, rect);
    Color bg = active ? Color{60, 130, 220, 230}
             : accent ? Color{45, 110, 195, 220}
                      : Color{38, 42, 52, 220};
    if (hovered) {
        bg.r = static_cast<unsigned char>(std::min(255, bg.r + 24));
        bg.g = static_cast<unsigned char>(std::min(255, bg.g + 24));
        bg.b = static_cast<unsigned char>(std::min(255, bg.b + 24));
    }
    DrawRectangleRounded(rect, 0.2f, 6, bg);
    DrawRectangleRoundedLines(rect, 0.2f, 6, hovered ? Color{130, 170, 230, 220} : Color{80, 90, 110, 180});

    int fontSize = 14;
    int tw = MeasureText(label, fontSize);
    DrawText(
        label,
        static_cast<int>(rect.x + (rect.width - tw) * 0.5f),
        static_cast<int>(rect.y + (rect.height - fontSize) * 0.5f),
        fontSize,
        RAYWHITE
    );
    return hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

std::string formatCount(size_t n) {
    char buf[64];
    if (n >= 1000000) std::snprintf(buf, sizeof(buf), "%.2fM", n / 1e6);
    else if (n >= 1000) std::snprintf(buf, sizeof(buf), "%.1fk", n / 1e3);
    else std::snprintf(buf, sizeof(buf), "%zu", n);
    return buf;
}

std::string formatSceneLength(float sceneUnits, const ViewerScene& scene) {
    char buf[32];
    if (!scene.hasMetricUnits) {
        if (sceneUnits >= 100.0f) std::snprintf(buf, sizeof(buf), "%.1f units", sceneUnits);
        else if (sceneUnits >= 0.01f || sceneUnits == 0.0f) std::snprintf(buf, sizeof(buf), "%.2f units", sceneUnits);
        else std::snprintf(buf, sizeof(buf), "%.3g units", sceneUnits);
        return buf;
    }
    float meters = sceneUnits * scene.metersPerUnit;
    if (meters < 1.0f) {
        float cm = meters * 100.0f;
        if (cm >= 10.0f) std::snprintf(buf, sizeof(buf), "%.1f cm", cm);
        else std::snprintf(buf, sizeof(buf), "%.2f cm", cm);
    } else if (meters < 1000.0f) {
        std::snprintf(buf, sizeof(buf), "%.2f m", meters);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f km", meters / 1000.0f);
    }
    return buf;
}

} // namespace

void initViewerInput() {
#ifdef __EMSCRIPTEN__
    emscripten_set_mousemove_callback("#canvas", nullptr, 1, onWebMouse);
    emscripten_set_mousedown_callback("#canvas", nullptr, 1, onWebMouse);
    emscripten_set_mouseup_callback("#canvas", nullptr, 1, onWebMouse);
#endif
}

Vector2 getViewerMousePosition() {
#ifdef __EMSCRIPTEN__
    return s_webMouseSeen ? s_webMousePos : GetMousePosition();
#else
    return GetMousePosition();
#endif
}

bool drawViewerUI(
    const ViewerScene& scene,
    ViewerUIState& state,
    int screenW,
    int screenH,
    const Camera3D& camera,
    float cameraDistance,
    const std::string& errorMsg
) {
    float cameraFovy = camera.fovy;
    bool captured = false;
    Vector2 mp = getViewerMousePosition();

    if (!errorMsg.empty()) {
        Rectangle errRect{20.0f, 20.0f, static_cast<float>(screenW - 40), 48.0f};
        DrawRectangleRounded(errRect, 0.15f, 6, Color{150, 35, 35, 235});
        DrawRectangleRoundedLines(errRect, 0.15f, 6, Color{230, 90, 90, 255});
        DrawText(errorMsg.c_str(), 36, 36, 16, WHITE);
    }

    // Bounding box vertex coordinates & edge sizes in 3D space
    if (state.showBounds && state.showBoundSizes && scene.hasBounds) {
        Vector3 bmin = scene.bounds.min;
        Vector3 bmax = scene.bounds.max;
        Vector3 ext = Vector3Subtract(bmax, bmin);
        Vector3 camFwd = Vector3Normalize(Vector3Subtract(camera.target, camera.position));

        auto drawWorldLabel = [&](Vector3 wp, const char* text, Color textCol, bool drawDot, Vector2 offset) {
            if (Vector3DotProduct(Vector3Subtract(wp, camera.position), camFwd) <= 0.05f) return;
            Vector2 sp = GetWorldToScreen(wp, camera);
            if (state.flipH) sp.x = static_cast<float>(screenW) - sp.x;
            if (state.flipV) sp.y = static_cast<float>(screenH) - sp.y;
            if (sp.x < -40 || sp.x > screenW + 40 || sp.y < -40 || sp.y > screenH + 40) return;

            if (drawDot) {
                DrawCircleV(sp, 3.5f, Color{80, 200, 255, 255});
            }
            if (text && text[0] != '\0') {
                int tw = MeasureText(text, 12);
                Rectangle pill{sp.x + offset.x - 5.0f, sp.y + offset.y - 8.0f, static_cast<float>(tw + 10), 17.0f};
                DrawRectangleRounded(pill, 0.3f, 4, Color{15, 18, 25, 205});
                DrawRectangleRoundedLines(pill, 0.3f, 4, Color{75, 140, 200, 160});
                DrawText(text, static_cast<int>(sp.x + offset.x), static_cast<int>(sp.y + offset.y - 6.0f), 12, textCol);
            }
        };

        // 8 bounding box corners
        for (int i = 0; i < 8; ++i) {
            Vector3 corner{
                (i & 1) ? bmax.x : bmin.x,
                (i & 2) ? bmax.y : bmin.y,
                (i & 4) ? bmax.z : bmin.z
            };
            if (i == 0) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "min (%.2f, %.2f, %.2f)", bmin.x, bmin.y, bmin.z);
                drawWorldLabel(corner, buf, Color{160, 225, 255, 255}, true, {8.0f, 6.0f});
            } else if (i == 7) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "max (%.2f, %.2f, %.2f)", bmax.x, bmax.y, bmax.z);
                drawWorldLabel(corner, buf, Color{160, 225, 255, 255}, true, {8.0f, -14.0f});
            } else {
                drawWorldLabel(corner, nullptr, WHITE, true, {0, 0});
            }
        }

        // Edge dimension labels (W, H, D)
        std::string wStr = "X: " + formatSceneLength(ext.x, scene);
        std::string hStr = "Y: " + formatSceneLength(ext.y, scene);
        std::string dStr = "Z: " + formatSceneLength(ext.z, scene);
        drawWorldLabel({(bmin.x + bmax.x) * 0.5f, bmin.y, bmin.z}, wStr.c_str(), Color{255, 140, 140, 255}, false, {0.0f, 10.0f});
        drawWorldLabel({bmin.x, (bmin.y + bmax.y) * 0.5f, bmin.z}, hStr.c_str(), Color{140, 245, 160, 255}, false, {-45.0f, 0.0f});
        drawWorldLabel({bmin.x, bmin.y, (bmin.z + bmax.z) * 0.5f}, dStr.c_str(), Color{140, 195, 255, 255}, false, {0.0f, 10.0f});
    }

    // Top-left HUD
    if (state.showHud && errorMsg.empty()) {
        float hudW = state.showBounds ? 388.0f : 330.0f;
        float hudH = (scene.isSplatScene() || scene.isPointCloudScene()) ? 132.0f : 102.0f;
        Rectangle hudRect{14.0f, 14.0f, hudW, hudH};
        if (CheckCollisionPointRec(mp, hudRect)) captured = true;

        DrawRectangleRounded(hudRect, 0.08f, 8, Color{20, 23, 30, 210});
        DrawRectangleRoundedLines(hudRect, 0.08f, 8, Color{70, 80, 100, 180});

        std::string fname = scene.filePath.empty()
            ? "(no file)"
            : fs::path(scene.filePath).filename().string();
        if (fname.size() > 26) fname = fname.substr(0, 23) + "...";

        DrawText(fname.c_str(), 26, 24, 16, RAYWHITE);

        // Format badge
        if (!scene.formatName.empty()) {
            int bw = MeasureText(scene.formatName.c_str(), 12) + 12;
            Rectangle badge{hudRect.x + hudW - bw - 12.0f, 22.0f, static_cast<float>(bw), 20.0f};
            DrawRectangleRounded(badge, 0.3f, 4, Color{55, 115, 200, 220});
            DrawText(scene.formatName.c_str(), static_cast<int>(badge.x + 6), 26, 12, WHITE);
        }

        // Stats
        char stats[128];
        if (scene.isSplatScene()) {
            std::snprintf(stats, sizeof(stats), "Splats: %s  |  FPS: %d",
                formatCount(scene.splats.size()).c_str(), GetFPS());
        } else if (scene.isPointCloudScene()) {
            std::snprintf(stats, sizeof(stats), "Points: %s  |  FPS: %d",
                formatCount(scene.points.size()).c_str(), GetFPS());
        } else {
            std::snprintf(stats, sizeof(stats), "Verts: %s  |  Tris: %s  |  FPS: %d",
                formatCount(scene.totalVertices).c_str(),
                formatCount(scene.totalTriangles).c_str(),
                GetFPS());
        }
        DrawText(stats, 26, 48, 13, Color{180, 190, 210, 255});

        // Quick toggle buttons
        float bx = 26.0f;
        float by = 74.0f;
        if (uiButton({bx, by, 54, 26}, "Grid", state.showGrid)) state.showGrid = !state.showGrid;
        bx += 60.0f;
        if (!scene.isSplatScene() && !scene.isPointCloudScene()) {
            if (uiButton({bx, by, 58, 26}, "Wire", state.wireframe)) state.wireframe = !state.wireframe;
            bx += 64.0f;
        }
        if (uiButton({bx, by, 62, 26}, "Bounds", state.showBounds)) state.showBounds = !state.showBounds;
        bx += 68.0f;
        if (state.showBounds) {
            if (uiButton({bx, by, 52, 26}, "Sizes", state.showBoundSizes)) state.showBoundSizes = !state.showBoundSizes;
            bx += 58.0f;
        }
        if (uiButton({bx, by, 58, 26}, "Reset")) state.requestResetCamera = true;
        bx += 64.0f;
        if (uiButton({bx, by, 30, 26}, "?", state.showHelp)) state.showHelp = !state.showHelp;

        // Splat scale / Point size slider
        if (scene.isSplatScene() || scene.isPointCloudScene()) {
            bool isSplat = scene.isSplatScene();
            DrawText(isSplat ? "Splat Size" : "Point Size", 26, 112, 13, Color{190, 200, 215, 255});
            Rectangle track{105.0f, 116.0f, 180.0f, 8.0f};
            DrawRectangleRounded(track, 0.5f, 4, Color{55, 62, 78, 255});
            float minV = isSplat ? 0.1f : 1.0f;
            float maxV = isSplat ? 2.0f : 12.0f;
            float curV = isSplat ? state.splatScale : state.pointSize;
            float t = std::clamp((curV - minV) / (maxV - minV), 0.0f, 1.0f);
            Rectangle fill{track.x, track.y, track.width * t, track.height};
            DrawRectangleRounded(fill, 0.5f, 4, Color{70, 145, 235, 255});
            DrawCircle(static_cast<int>(track.x + track.width * t), static_cast<int>(track.y + 4), 7.0f, RAYWHITE);

            Rectangle hit{track.x - 6, track.y - 8, track.width + 12, 24};
            if (CheckCollisionPointRec(mp, hit) && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                captured = true;
                float nt = std::clamp((mp.x - track.x) / track.width, 0.0f, 1.0f);
                float nv = minV + nt * (maxV - minV);
                if (isSplat) state.splatScale = nv;
                else state.pointSize = nv;
            }
            char sbuf[16];
            if (isSplat) std::snprintf(sbuf, sizeof(sbuf), "%.1fx", state.splatScale);
            else std::snprintf(sbuf, sizeof(sbuf), "%.0fpx", state.pointSize);
            DrawText(sbuf, 294, 112, 13, Color{200, 210, 225, 255});
        }
    }

    // Help panel (top-right)
    if (state.showHelp) {
        struct HelpRow { const char* key; const char* action; };
        const HelpRow rows[] = {
            {"Left Drag / Arrows", "Rotate"},
            {"Wheel / - +",        "Zoom"},
            {"WASD",               "Move"},
            {"Q / E",              "Climb / Descend"},
            {"Right / Mid Drag",   "Pan"},
            {"Shift",              "Fast Move"},
            {"R / Home",           "Reset Camera"},
            {"Space",              "Play / Pause"},
            {"H / F1",             "Toggle HUD / Help"}
        };
        const int fontSize = 13;
        int maxKeyW = 0;
        int maxActW = 0;
        for (const auto& r : rows) {
            maxKeyW = std::max(maxKeyW, MeasureText(r.key, fontSize));
            maxActW = std::max(maxActW, MeasureText(r.action, fontSize));
        }
        const int colonGap = 12;
        const int colonW = MeasureText(":", fontSize);
        float hw = static_cast<float>(28 + maxKeyW + colonGap + colonW + 10 + maxActW);
        float hh = 48.0f + static_cast<float>(sizeof(rows) / sizeof(rows[0])) * 20.0f;
        Rectangle helpRect{screenW - hw - 14.0f, 14.0f, hw, hh};
        if (CheckCollisionPointRec(mp, helpRect)) captured = true;

        DrawRectangleRounded(helpRect, 0.06f, 8, Color{20, 23, 30, 225});
        DrawRectangleRoundedLines(helpRect, 0.06f, 8, Color{80, 95, 120, 200});

        int x = static_cast<int>(helpRect.x + 14);
        int y = static_cast<int>(helpRect.y + 12);
        DrawText("Controls", x, y, 16, RAYWHITE);
        y += 28;

        int colonX = x + maxKeyW + colonGap;
        int actX = colonX + colonW + 10;
        for (const auto& r : rows) {
            DrawText(r.key, x, y, fontSize, Color{225, 232, 245, 255});
            DrawText(":", colonX, y, fontSize, Color{130, 145, 170, 255});
            DrawText(r.action, actX, y, fontSize, Color{190, 202, 220, 255});
            y += 20;
        }
    }

    // Animation Selector & Timeline (bottom bar)
    if (scene.hasAnimations()) {
        float barH = 56.0f;
        float margin = 16.0f;
        Rectangle bar{margin, screenH - barH - margin, screenW - margin * 2.0f, barH};
        if (CheckCollisionPointRec(mp, bar)) captured = true;

        DrawRectangleRounded(bar, 0.14f, 8, Color{20, 23, 30, 225});
        DrawRectangleRoundedLines(bar, 0.14f, 8, Color{75, 85, 105, 200});

        float x = bar.x + 12.0f;
        float y = bar.y + 14.0f;
        float btnH = 28.0f;

        // Play / Pause
        if (uiButton({x, y, 52.0f, btnH}, state.playing ? "Pause" : "Play", state.playing, true)) {
            state.playing = !state.playing;
        }
        x += 58.0f;

        // Prev / Next animation + Selector dropdown
        int animCount = static_cast<int>(scene.animations.size());
        if (uiButton({x, y, 24.0f, btnH}, "<")) {
            state.currentAnim = (state.currentAnim - 1 + animCount) % animCount;
            state.currentTime = 0.0;
        }
        x += 28.0f;

        const AnimationClip& clip = scene.animations[state.currentAnim];
        char animLabel[96];
        std::string shortName = clip.name;
        if (shortName.size() > 16) shortName = shortName.substr(0, 13) + "...";
        std::snprintf(animLabel, sizeof(animLabel), "[%d/%d] %s", state.currentAnim + 1, animCount, shortName.c_str());

        float selW = 190.0f;
        if (uiButton({x, y, selW, btnH}, animLabel, state.animDropdownOpen)) {
            state.animDropdownOpen = !state.animDropdownOpen;
        }

        // Dropdown popup list above selector
        if (state.animDropdownOpen) {
            float itemH = 26.0f;
            int visible = std::min(animCount, 8);
            float listH = visible * itemH + 8.0f;
            Rectangle listRect{x, bar.y - listH - 6.0f, selW + 30.0f, listH};
            if (CheckCollisionPointRec(mp, listRect)) captured = true;

            DrawRectangleRounded(listRect, 0.06f, 6, Color{24, 28, 36, 240});
            DrawRectangleRoundedLines(listRect, 0.06f, 6, Color{85, 100, 125, 220});

            for (int i = 0; i < visible; ++i) {
                Rectangle itemR{listRect.x + 4, listRect.y + 4 + i * itemH, listRect.width - 8, itemH - 2};
                std::string nm = scene.animations[i].name;
                if (nm.size() > 22) nm = nm.substr(0, 19) + "...";
                if (uiButton(itemR, nm.c_str(), i == state.currentAnim)) {
                    state.currentAnim = i;
                    state.currentTime = 0.0;
                    state.animDropdownOpen = false;
                }
            }
        }
        x += selW + 4.0f;

        if (uiButton({x, y, 24.0f, btnH}, ">")) {
            state.currentAnim = (state.currentAnim + 1) % animCount;
            state.currentTime = 0.0;
        }
        x += 34.0f;

        // Right-side controls: Time, Loop, Speed
        double dur = std::max(clip.durationSeconds(), 0.001);
        char timeBuf[48];
        std::snprintf(timeBuf, sizeof(timeBuf), "%.2fs / %.2fs", state.currentTime, dur);
        float timeW = 108.0f;
        float loopW = 48.0f;
        float speedW = 46.0f;
        float rightControlsW = timeW + loopW + speedW + 24.0f;

        // Timeline scrubber
        float trackX = x;
        float trackW = std::max(80.0f, (bar.x + bar.width - rightControlsW) - trackX - 12.0f);
        Rectangle track{trackX, bar.y + barH * 0.5f - 4.0f, trackW, 8.0f};
        DrawRectangleRounded(track, 0.5f, 4, Color{55, 62, 78, 255});

        float normT = static_cast<float>(std::clamp(state.currentTime / dur, 0.0, 1.0));
        Rectangle fill{track.x, track.y, track.width * normT, track.height};
        DrawRectangleRounded(fill, 0.5f, 4, Color{70, 150, 240, 255});
        DrawCircle(static_cast<int>(track.x + track.width * normT), static_cast<int>(track.y + 4.0f), 8.0f, RAYWHITE);

        Rectangle hitTrack{track.x - 6.0f, bar.y + 4.0f, track.width + 12.0f, barH - 8.0f};
        if (CheckCollisionPointRec(mp, hitTrack) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            state.scrubbingTimeline = true;
        }
        if (state.scrubbingTimeline) {
            captured = true;
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                float nt = std::clamp((mp.x - track.x) / track.width, 0.0f, 1.0f);
                state.currentTime = nt * dur;
            } else {
                state.scrubbingTimeline = false;
            }
        }

        float rx = trackX + trackW + 14.0f;
        DrawText(timeBuf, static_cast<int>(rx), static_cast<int>(y + 7), 13, Color{205, 215, 230, 255});
        rx += timeW;

        if (uiButton({rx, y, loopW, btnH}, "Loop", state.loop)) {
            state.loop = !state.loop;
        }
        rx += loopW + 6.0f;

        char spdBuf[16];
        std::snprintf(spdBuf, sizeof(spdBuf), "%.2gx", state.speed);
        if (uiButton({rx, y, speedW, btnH}, spdBuf)) {
            if (state.speed < 0.4f) state.speed = 0.5f;
            else if (state.speed < 0.8f) state.speed = 1.0f;
            else if (state.speed < 1.5f) state.speed = 2.0f;
            else state.speed = 0.25f;
        }
    }

    // Bottom-left Flip View buttons (above animation bar if present)
    if (state.showHud) {
        float bottomOffset = scene.hasAnimations() ? 82.0f : 14.0f;
        float panelH = 34.0f;
        float panelW = 132.0f;
        Rectangle flipPanel{14.0f, screenH - panelH - bottomOffset, panelW, panelH};
        if (CheckCollisionPointRec(mp, flipPanel)) captured = true;

        DrawRectangleRounded(flipPanel, 0.2f, 6, Color{20, 23, 30, 200});
        DrawRectangleRoundedLines(flipPanel, 0.2f, 6, Color{70, 80, 100, 170});

        if (uiButton({flipPanel.x + 5.0f, flipPanel.y + 4.0f, 58.0f, 26.0f}, "Flip H", state.flipH)) {
            state.flipH = !state.flipH;
        }
        if (uiButton({flipPanel.x + 69.0f, flipPanel.y + 4.0f, 58.0f, 26.0f}, "Flip V", state.flipV)) {
            state.flipV = !state.flipV;
        }
    }

    // Size scale (bottom-right, above animation bar if present)
    if (state.showHud && cameraDistance > 1e-5f && screenH > 0) {
        float halfTan = std::tan(cameraFovy * 0.5f * DEG2RAD);
        float scaleFactor = scene.hasMetricUnits ? scene.metersPerUnit : 1.0f;
        float distInDisplayUnits = cameraDistance * scaleFactor;
        float pxPerUnit = static_cast<float>(screenH) / (2.0f * distInDisplayUnits * halfTan);
        if (std::isfinite(pxPerUnit) && pxPerUnit > 1e-6f) {
            const float targetPx = 100.0f;
            float rawUnits = targetPx / pxPerUnit;
            float exp10 = std::pow(10.0f, std::floor(std::log10(rawUnits)));
            float norm = rawUnits / exp10;
            float step = (norm < 1.5f) ? 1.0f : (norm < 3.5f) ? 2.0f : (norm < 7.5f) ? 5.0f : 10.0f;
            float niceVal = step * exp10;
            float barPx = std::clamp(niceVal * pxPerUnit, 36.0f, 180.0f);

            char scaleLabel[32];
            if (!scene.hasMetricUnits) {
                if (niceVal >= 1.0f - 1e-4f) {
                    std::snprintf(scaleLabel, sizeof(scaleLabel), "%.0f units", niceVal);
                } else {
                    std::snprintf(scaleLabel, sizeof(scaleLabel), "%.2g units", niceVal);
                }
            } else if (niceVal < 1.0f) {
                float cm = niceVal * 100.0f;
                if (cm >= 1.0f - 1e-4f) {
                    std::snprintf(scaleLabel, sizeof(scaleLabel), "%.0f cm", cm);
                } else {
                    std::snprintf(scaleLabel, sizeof(scaleLabel), "%.2g cm", cm);
                }
            } else if (niceVal < 1000.0f) {
                std::snprintf(scaleLabel, sizeof(scaleLabel), "%.0f m", niceVal);
            } else {
                float km = niceVal / 1000.0f;
                std::snprintf(scaleLabel, sizeof(scaleLabel), "%.0f km", km);
            }

            float bottomOffset = scene.hasAnimations() ? 82.0f : 14.0f;
            float pillW = std::max(barPx + 24.0f, static_cast<float>(MeasureText(scaleLabel, 13) + 24));
            float pillH = 34.0f;
            Rectangle pill{screenW - pillW - 14.0f, screenH - pillH - bottomOffset, pillW, pillH};

            DrawRectangleRounded(pill, 0.2f, 6, Color{20, 23, 30, 200});
            DrawRectangleRoundedLines(pill, 0.2f, 6, Color{70, 80, 100, 170});

            int lw = MeasureText(scaleLabel, 13);
            DrawText(
                scaleLabel,
                static_cast<int>(pill.x + (pill.width - lw) * 0.5f),
                static_cast<int>(pill.y + 4.0f),
                13,
                Color{220, 228, 240, 255}
            );

            float barX = pill.x + (pill.width - barPx) * 0.5f;
            float barY = pill.y + 24.0f;
            Color barCol{225, 232, 245, 240};
            DrawLineEx({barX, barY}, {barX + barPx, barY}, 2.0f, barCol);
            DrawLineEx({barX, barY - 4.0f}, {barX, barY + 2.0f}, 2.0f, barCol);
            DrawLineEx({barX + barPx, barY - 4.0f}, {barX + barPx, barY + 2.0f}, 2.0f, barCol);
        }
    }

    return captured;
}
