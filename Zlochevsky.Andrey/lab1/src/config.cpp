#include "history.hpp"

#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
std::string trim(const std::string& text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}
}

Config readConfig(const fs::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("cannot open config: " + path.string());

    Config config;
    bool intervalSeen = false;
    for (std::string line; std::getline(input, line);) {
        line = trim(line);
        if (line.empty() || line.front() == '#') continue;
        const auto equal = line.find('=');
        if (equal == std::string::npos) throw std::runtime_error("expected key=value: " + line);

        const auto key = trim(line.substr(0, equal));
        const auto value = trim(line.substr(equal + 1));
        if (value.empty()) throw std::runtime_error("empty setting: " + key);
        if (key == "source" && config.source.empty()) {
            config.source = fs::canonical(path.parent_path() / value);
        } else if (key == "destination" && config.destination.empty()) {
            config.destination = fs::canonical(path.parent_path() / value);
        } else if (key == "interval" && !intervalSeen) {
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, config.interval);
            if (parsed.ec != std::errc{} || parsed.ptr != end || config.interval <= 0) {
                throw std::runtime_error("interval must be a positive number of seconds");
            }
            intervalSeen = true;
        } else {
            throw std::runtime_error("unknown or repeated setting: " + key);
        }
    }

    if (input.bad() || config.source.empty() || config.destination.empty() ||
        !fs::is_directory(config.source) || !fs::is_directory(config.destination)) {
        throw std::runtime_error("source and destination must be existing directories");
    }
    return config;
}
