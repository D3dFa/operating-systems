#pragma once

#include "io.hpp"

#include <filesystem>

// The startup lock serializes replacements. The daemon keeps the PID lock until exit.
class PidFile {
public:
    explicit PidFile(const std::filesystem::path& path);
    void publish();
    void clear();

private:
    Fd startup_;
    Fd file_;
};
