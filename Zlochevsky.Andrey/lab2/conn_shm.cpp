#include "connection.hpp"
#include "posix.hpp"

#include <fcntl.h>
#include <new>
#include <string>

namespace {
class SharedObject final : public Connection {
public:
    SharedObject() : name_("/os-lab2-" + std::to_string(geteuid()) + "-" + std::to_string(getpid())) {}

    ~SharedObject() override {
        if (slots_) munmap(slots_, sizeof(Slots));
        if (owner_) shm_unlink(name_.c_str());
    }

    void open(bool host) override {
        host_ = host;
        int flags = O_RDWR;
        if (host_) flags |= O_CREAT | O_EXCL;
        Fd file(shm_open(name_.c_str(), flags, 0600));
        owner_ = host_;
        if (host_ && ftruncate(file.get(), sizeof(Slots)) != 0) fail("ftruncate shared object");
        slots_ = mapShared<Slots>(file.get());
        if (host_) {
            new (slots_) Slots{};
        } else if (shm_unlink(name_.c_str()) != 0) {
            fail("shm_unlink");
        }
    }

    void read(int& value) override { value = host_ ? slots_->toHost : slots_->toClient; }
    void write(int value) override { (host_ ? slots_->toClient : slots_->toHost) = value; }

private:
    std::string name_;
    Slots* slots_ = nullptr;
    bool host_ = false;
    bool owner_ = false;
};
}

std::unique_ptr<Connection> makeConnection() {
    return std::make_unique<SharedObject>();
}
