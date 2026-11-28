#pragma once

#include "scene.hpp"
#include <raylib.h>
#include <string>

struct ViewerUIState {
    bool showHud = true;
    bool showHelp = false;
    bool showGrid = true;
    bool wireframe = false;
    bool showBounds = false;
    bool showBoundSizes = true;
    bool flipH = false;
    bool flipV = false;
    float splatScale = 1.0f;
    float pointSize = 3.0f;

    // Animation state
    int currentAnim = 0;
    bool playing = true;
    bool loop = true;
    float speed = 1.0f;
    double currentTime = 0.0;
    bool animDropdownOpen = false;
    bool scrubbingTimeline = false;

    bool requestResetCamera = false;
};

void initViewerInput();
Vector2 getViewerMousePosition();

// Draws UI and returns true if mouse is over/captured by any UI element.
bool drawViewerUI(
    const ViewerScene& scene,
    ViewerUIState& state,
    int screenW,
    int screenH,
    const Camera3D& camera,
    float cameraDistance,
    const std::string& errorMsg
);
