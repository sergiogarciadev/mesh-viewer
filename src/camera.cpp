#include "camera.hpp"
#include <raymath.h>
#include <algorithm>
#include <cmath>

ViewerCamera::ViewerCamera() = default;

void ViewerCamera::frameBounds(BoundingBox bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;

    target_ = Vector3Scale(Vector3Add(bounds.min, bounds.max), 0.5f);
    Vector3 ext = Vector3Subtract(bounds.max, bounds.min);
    float radius = Vector3Length(ext) * 0.5f;
    if (radius < 1e-4f || !std::isfinite(radius)) {
        radius = 1.0f;
    }
    baseRadius_ = radius;
    distance_ = std::max(radius * 2.2f, 0.25f);
    yaw_ = 0.65f;
    pitch_ = 0.35f;
}

Vector3 ViewerCamera::getPosition() const {
    float cp = std::cos(pitch_);
    float sp = std::sin(pitch_);
    float sy = std::sin(yaw_);
    float cy = std::cos(yaw_);

    Vector3 offset = {
        distance_ * cp * sy,
        distance_ * sp,
        distance_ * cp * cy
    };
    return Vector3Add(target_, offset);
}

Vector3 ViewerCamera::getForward() const {
    Vector3 pos = getPosition();
    return Vector3Normalize(Vector3Subtract(target_, pos));
}

Camera3D ViewerCamera::getRaylibCamera() const {
    Camera3D cam{};
    cam.position = getPosition();
    cam.target = target_;
    cam.up = {0.0f, 1.0f, 0.0f};
    cam.fovy = fovy_;
    cam.projection = CAMERA_PERSPECTIVE;
    return cam;
}

void ViewerCamera::update(float dt, bool uiCapturedMouse) {
    // Reset camera
    if ((IsKeyPressed(KEY_R) || IsKeyPressed(KEY_HOME)) && hasLastBounds_) {
        frameBounds(lastBounds_);
    }

    // 1. Rotation: mouse left-drag OR arrow keys
    const float mouseRotSpeed = 0.006f;
    const float keyRotSpeed = 1.8f;

    if (!uiCapturedMouse && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        Vector2 delta = GetMouseDelta();
        yaw_ -= delta.x * mouseRotSpeed;
        pitch_ += delta.y * mouseRotSpeed;
    }

    if (IsKeyDown(KEY_LEFT))  yaw_ += keyRotSpeed * dt;
    if (IsKeyDown(KEY_RIGHT)) yaw_ -= keyRotSpeed * dt;
    if (IsKeyDown(KEY_UP))    pitch_ += keyRotSpeed * dt;
    if (IsKeyDown(KEY_DOWN))  pitch_ -= keyRotSpeed * dt;

    const float maxPitch = 1.55f; // ~88.8 degrees
    pitch_ = std::clamp(pitch_, -maxPitch, maxPitch);

    // 2. Zoom: mouse wheel OR - / + keys
    float zoomInput = 0.0f;
    if (!uiCapturedMouse) {
        zoomInput += GetMouseWheelMove() * 0.12f;
    }
    if (IsKeyDown(KEY_EQUAL) || IsKeyDown(KEY_KP_ADD)) {
        zoomInput += 1.6f * dt;
    }
    if (IsKeyDown(KEY_MINUS) || IsKeyDown(KEY_KP_SUBTRACT)) {
        zoomInput -= 1.6f * dt;
    }
    if (zoomInput != 0.0f) {
        float factor = std::exp(-zoomInput);
        distance_ = std::clamp(distance_ * factor, 0.01f, std::max(baseRadius_ * 50.0f, 500.0f));
    }

    // 3. Pan with middle/right mouse drag
    if (!uiCapturedMouse && (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT))) {
        Vector2 delta = GetMouseDelta();
        Vector3 forward = getForward();
        Vector3 right = Vector3Normalize(Vector3CrossProduct(forward, {0.0f, 1.0f, 0.0f}));
        Vector3 up = Vector3CrossProduct(right, forward);
        float panScale = distance_ * 0.0015f;
        target_ = Vector3Add(target_, Vector3Scale(right, -delta.x * panScale));
        target_ = Vector3Add(target_, Vector3Scale(up, delta.y * panScale));
    }

    // 4. Navigation: WASD (horizontal) + Q (climb) / E (descend)
    float moveSpeed = std::max(distance_ * 0.8f, baseRadius_ * 0.6f);
    if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) {
        moveSpeed *= 2.5f;
    }

    Vector3 horizForward = {-std::sin(yaw_), 0.0f, -std::cos(yaw_)};
    Vector3 horizRight = {std::cos(yaw_), 0.0f, -std::sin(yaw_)};

    Vector3 move{0.0f, 0.0f, 0.0f};
    if (IsKeyDown(KEY_W)) move = Vector3Add(move, horizForward);
    if (IsKeyDown(KEY_S)) move = Vector3Subtract(move, horizForward);
    if (IsKeyDown(KEY_D)) move = Vector3Add(move, horizRight);
    if (IsKeyDown(KEY_A)) move = Vector3Subtract(move, horizRight);
    if (IsKeyDown(KEY_Q)) move.y += 1.0f;
    if (IsKeyDown(KEY_E)) move.y -= 1.0f;

    float len = Vector3Length(move);
    if (len > 1e-5f) {
        move = Vector3Scale(move, (moveSpeed * dt) / len);
        target_ = Vector3Add(target_, move);
    }
}
