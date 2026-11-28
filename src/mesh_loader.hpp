#pragma once

#include "scene.hpp"
#include <string>

bool loadAssimpScene(const std::string& path, ViewerScene& outScene, std::string& outError);
void evaluateSceneAnimation(ViewerScene& scene, int animIndex, double timeSeconds);
