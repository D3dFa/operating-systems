#include "history.hpp"
#include "io.hpp"

#include <algorithm>
#include <ctime>
#include <fcntl.h>
#include <iomanip>
#include <sstream>
#include <sys/stat.h>
#include <utility>
#include <vector>

namespace {
std::string escapedPath(const fs::path& path) {
    std::string result;
    for (const char character : path.string()) {
        switch (character) {
            case '\\': result += "\\\\"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default: result += character; break;
        }
    }
    return result;
}
}

void appendSnapshot(const Config& config) {
    std::vector<std::string> entries;
    for (const auto& entry : fs::recursive_directory_iterator(config.source)) {
        auto name = escapedPath(entry.path().lexically_relative(config.source));
        if (fs::is_directory(entry.symlink_status())) name += '/';
        entries.push_back(std::move(name));
    }
    std::sort(entries.begin(), entries.end());

    const std::time_t now = std::time(nullptr);
    std::tm local {};
    if (!localtime_r(&now, &local)) fail("localtime_r");
    std::ostringstream snapshot;
    snapshot << '[' << std::put_time(&local, "%Y-%m-%d %H:%M:%S %z") << "]\n";
    for (const auto& name : entries) snapshot << name << '\n';
    snapshot << '\n';

    const auto path = config.destination / "hist.log";
    Fd log(open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0640));
    struct stat status {};
    if (fstat(log.get(), &status) != 0) fail("fstat hist.log");
    if (!S_ISREG(status.st_mode)) throw std::runtime_error("hist.log must be a regular file");
    writeAll(log.get(), snapshot.str());
}
