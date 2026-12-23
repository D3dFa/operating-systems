#pragma once

#include <cerrno>
#include <stdexcept>
#include <system_error>
#include <sys/mman.h>
#include <unistd.h>

[[noreturn]] inline void fail(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

class Fd {
public:
    Fd() = default;
    explicit Fd(int value) { reset(value); }
    ~Fd() { close(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return value_; }

    void reset(int value) {
        if (value < 0) fail("open descriptor");
        close();
        value_ = value;
    }

    void close() {
        if (value_ >= 0) ::close(value_);
        value_ = -1;
    }

private:
    int value_ = -1;
};

template <typename T>
T* mapShared(int fd) {
    const int flags = fd < 0 ? MAP_SHARED | MAP_ANONYMOUS : MAP_SHARED;
    void* memory = mmap(nullptr, sizeof(T), PROT_READ | PROT_WRITE, flags, fd, 0);
    if (memory == MAP_FAILED) fail("mmap");
    return static_cast<T*>(memory);
}

struct Slots {
    int toHost;
    int toClient;
};
