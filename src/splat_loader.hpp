#pragma once

#include "scene.hpp"
#include <string>

bool isGaussianSplatPly(const std::string& path);
bool loadSplatScene(const std::string& path, ViewerScene& outScene, std::string& outError);
