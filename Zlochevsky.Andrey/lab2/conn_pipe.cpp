#include "connection.hpp"
#include "posix.hpp"

#include <fcntl.h>

namespace {
struct Pipe {
    Fd reader;
    Fd writer;

    Pipe() {
        int fds[2];
        if (pipe2(fds, O_CLOEXEC | O_NONBLOCK) != 0) fail("pipe2");
        reader.reset(fds[0]);
        writer.reset(fds[1]);
    }
};

class Pipes final : public Connection {
public:
    void open(bool host) override {
        Pipe& inbound = host ? toHost_ : toClient_;
        Pipe& outbound = host ? toClient_ : toHost_;
        inbound.writer.close();
        outbound.reader.close();
        input_ = inbound.reader.get();
        output_ = outbound.writer.get();
    }

    void read(int& value) override {
        ssize_t size;
        do {
            size = ::read(input_, &value, sizeof(value));
        } while (size < 0 && errno == EINTR);
        if (size < 0) fail("read pipe");
        if (size != static_cast<ssize_t>(sizeof(value))) {
            throw std::runtime_error("pipe closed or incomplete message");
        }
    }

    void write(int value) override {
        ssize_t size;
        do {
            size = ::write(output_, &value, sizeof(value));
        } while (size < 0 && errno == EINTR);
        if (size < 0) fail("write pipe");
        if (size != static_cast<ssize_t>(sizeof(value))) {
            throw std::runtime_error("incomplete pipe write");
        }
    }

private:
    Pipe toHost_;
    Pipe toClient_;
    int input_ = -1;
    int output_ = -1;
};
}

std::unique_ptr<Connection> makeConnection() {
    return std::make_unique<Pipes>();
}
