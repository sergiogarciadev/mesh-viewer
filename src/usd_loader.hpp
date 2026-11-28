#pragma once

#include "scene.hpp"
#include <string>

bool loadUsdScene(const std::string& path, ViewerScene& outScene, std::string& outError);
