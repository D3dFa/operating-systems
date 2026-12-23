#include "connection.hpp"
#include "posix.hpp"
#include <new>

namespace {
class AnonymousMemory final : public Connection {
public:
    AnonymousMemory() : slots_(new (mapShared<Slots>(-1)) Slots{}) {}
    ~AnonymousMemory() override { munmap(slots_, sizeof(Slots)); }

    void open(bool host) override { host_ = host; }
    void read(int& value) override { value = host_ ? slots_->toHost : slots_->toClient; }
    void write(int value) override { (host_ ? slots_->toClient : slots_->toHost) = value; }

private:
    Slots* slots_;
    bool host_ = false;
};
}

std::unique_ptr<Connection> makeConnection() {
    return std::make_unique<AnonymousMemory>();
}
