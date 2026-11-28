#pragma once

#include "scene.hpp"
#include <string>

bool loadVrmlScene(const std::string& path, ViewerScene& outScene, std::string& outError);
bool loadVoxScene(const std::string& path, ViewerScene& outScene, std::string& outError);
