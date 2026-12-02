#pragma once

#include <memory>
#include <semaphore.h>
#include <sys/types.h>

class Connection {
public:
    virtual ~Connection() = default;
    virtual void open(bool host) = 0;
    virtual void read(int& value) = 0;
    virtual void write(int value) = 0;
};

// Each conn_*.cpp provides this factory for its own host binary.
std::unique_ptr<Connection> makeConnection();

void await(sem_t& semaphore);
void post(sem_t& semaphore);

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

private:
    struct Control;
    std::unique_ptr<Connection> connection_;
    Control* control_;
    int child_ = -1;

    void send(int value, bool host);
    int receive(bool host);
    void play(bool deterministic, pid_t parent);
    void cleanup() noexcept;
};
