#pragma once

#include <cerrno>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unistd.h>

[[noreturn]] inline void fail(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

class Fd {
public:
    explicit Fd(int value) : value_(value) {
        if (value_ < 0) fail("open");
    }
    ~Fd() { close(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return value_; }
    void close() {
        if (value_ >= 0) ::close(value_);
        value_ = -1;
    }

private:
    int value_;
};

inline void writeAll(int fd, const std::string& data) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto written = write(fd, data.data() + offset, data.size() - offset);
        if (written == -1 && errno == EINTR) continue;
        if (written == -1) fail("write");
        if (written == 0) throw std::runtime_error("short write");
        offset += static_cast<std::size_t>(written);
    }
}
