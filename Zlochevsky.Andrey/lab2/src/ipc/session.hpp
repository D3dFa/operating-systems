#pragma once

#include <memory>
#include <sys/types.h>

class Connection;

class Session {
public:
    explicit Session(bool deterministic);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void receiveHello();
    int roll();
    void setAlive(bool alive);
    void finish();
    void disconnect() noexcept;

private:
    struct Control;
    std::unique_ptr<Connection> connection_;
    Control* control_;
    pid_t child_ = -1;

    void send(int value, bool host);
    int receive(bool host);
    void play(bool deterministic, pid_t parent);
    void cleanup() noexcept;
};
