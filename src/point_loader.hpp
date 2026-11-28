#pragma once

#include "scene.hpp"
#include <string>

bool loadPointCloudScene(const std::string& path, ViewerScene& outScene, std::string& outError);
