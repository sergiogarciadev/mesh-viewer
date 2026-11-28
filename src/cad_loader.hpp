#pragma once

#include "scene.hpp"
#include <string>

bool loadCadScene(const std::string& path, ViewerScene& outScene, std::string& outError);
