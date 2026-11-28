#pragma once

#include <raylib.h>

class ViewerCamera {
public:
    ViewerCamera();

    void frameBounds(BoundingBox bounds);
    void update(float dt, bool uiCapturedMouse);

    Camera3D getRaylibCamera() const;
    Vector3 getForward() const;
    Vector3 getPosition() const;
    Vector3 getTarget() const { return target_; }
    float getDistance() const { return distance_; }

private:
    Vector3 target_{0.0f, 0.0f, 0.0f};
    float yaw_ = 0.6f;     // radians around Y
    float pitch_ = 0.35f;  // radians above XZ plane
    float distance_ = 5.0f;
    float baseRadius_ = 2.0f;
    float fovy_ = 45.0f;

    BoundingBox lastBounds_{{-1, -1, -1}, {1, 1, 1}};
    bool hasLastBounds_ = false;
};
