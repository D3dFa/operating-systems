#pragma once

#include <filesystem>

namespace fs = std::filesystem;

struct Config {
    fs::path source;
    fs::path destination;
    int interval = 30;
};

Config readConfig(const fs::path& path);
void appendSnapshot(const Config& config);
