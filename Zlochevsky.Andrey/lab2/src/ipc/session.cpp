#include "session.hpp"
#include "connection.hpp"
#include "posix.hpp"

#include <array>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <new>
#include <random>
#include <semaphore.h>
#include <sys/wait.h>
#include <thread>

namespace {
constexpr int hello = 7;
constexpr int nextRoll = 1;
constexpr int endGame = -1;
constexpr int timeoutSeconds = 5;

void await(sem_t& semaphore) {
    timespec deadline {};
    if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) fail("clock_gettime");
    deadline.tv_sec += timeoutSeconds;
    while (sem_timedwait(&semaphore, &deadline) != 0) {
        if (errno != EINTR) fail("sem_timedwait");
    }
}

void post(sem_t& semaphore) {
    if (sem_post(&semaphore) != 0) fail("sem_post");
}
}

struct Session::Control {
    enum { transportReady, toHostReady, toHostFree, toClientReady, toClientFree };
    std::array<sem_t, 5> semaphores;
    std::size_t initialized = 0;

    Control() {
        constexpr std::array<unsigned, 5> initial {0, 0, 1, 0, 1};
        try {
            for (const auto count : initial) {
                if (sem_init(&semaphores[initialized], 1, count) != 0) fail("sem_init");
                ++initialized;
            }
        } catch (...) {
            destroy();
            throw;
        }
    }

    ~Control() { destroy(); }

    void destroy() {
        while (initialized > 0) sem_destroy(&semaphores[--initialized]);
    }
};

Session::Session(bool deterministic)
    : connection_(makeConnection()), control_(mapShared<Control>(-1)) {
    try {
        new (control_) Control;
    } catch (...) {
        munmap(control_, sizeof(Control));
        throw;
    }

    try {
        const pid_t parent = getpid();
        child_ = fork();
        if (child_ < 0) fail("fork");
        if (child_ == 0) {
            int status = 0;
            try {
                await(control_->semaphores[Control::transportReady]);
                connection_->open(false);
                play(deterministic, parent);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "client: %s\n", error.what());
                status = 1;
            }
            connection_.reset();
            _exit(status);
        }

        connection_->open(true);
        post(control_->semaphores[Control::transportReady]);
    } catch (...) {
        cleanup();
        throw;
    }
}

Session::~Session() {
    cleanup();
}

void Session::disconnect() noexcept {
    if (child_ <= 0) return;
    // The normal path uses finish(). A stopped child cannot handle SIGTERM.
    // As a direct, unreaped child its PID is still reserved.
    kill(child_, SIGKILL);
    while (waitpid(child_, nullptr, 0) == -1 && errno == EINTR) {}
    child_ = -1;
}

void Session::cleanup() noexcept {
    disconnect();
    control_->~Control();
    munmap(control_, sizeof(Control));
}

void Session::send(int value, bool host) {
    auto& semaphores = control_->semaphores;
    await(semaphores[host ? Control::toClientFree : Control::toHostFree]);
    connection_->write(value);
    post(semaphores[host ? Control::toClientReady : Control::toHostReady]);
}

int Session::receive(bool host) {
    auto& semaphores = control_->semaphores;
    await(semaphores[host ? Control::toHostReady : Control::toClientReady]);
    int value = 0;
    connection_->read(value);
    post(semaphores[host ? Control::toHostFree : Control::toClientFree]);
    return value;
}

void Session::receiveHello() {
    if (receive(true) != hello) throw std::runtime_error("invalid client greeting");
}

int Session::roll() {
    send(nextRoll, true);
    return receive(true);
}

void Session::setAlive(bool alive) {
    send(alive ? 1 : 0, true);
}

void Session::finish() {
    send(endGame, true);
    if (receive(true) != endGame) throw std::runtime_error("invalid shutdown acknowledgement");

    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(timeoutSeconds);
    int status = 0;
    for (;;) {
        const auto result = waitpid(child_, &status, WNOHANG);
        if (result > 0) break;
        if (result < 0 && errno != EINTR) fail("waitpid");
        if (steady_clock::now() >= deadline) throw std::runtime_error("client exit timed out");
        std::this_thread::sleep_for(milliseconds(10));
    }
    child_ = -1;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        throw std::runtime_error("client did not exit cleanly");
    }
}

void Session::play(bool deterministic, pid_t parent) {
    send(hello, false);
    std::mt19937 random(static_cast<unsigned>(getpid()));
    if (!deterministic) random.seed(std::random_device{}());
    bool alive = true;
    bool waitingForStart = true;
    for (;;) {
        int request;
        try {
            request = receive(false);
        } catch (const std::system_error& error) {
            // The first move is user-initiated. Continue waiting while the host is alive.
            if (!waitingForStart || error.code() != std::errc::timed_out ||
                getppid() != parent) {
                throw;
            }
            continue;
        }
        waitingForStart = false;
        if (request == endGame) {
            send(endGame, false);
            return;
        }
        if (request != nextRoll) throw std::runtime_error("invalid roll request");

        const int limit = alive ? 100 : 50;
        const int value = deterministic ? (alive ? 1 : 25) :
            std::uniform_int_distribution<int>(1, limit)(random);
        send(value, false);

        const int state = receive(false);
        if (state != 0 && state != 1) throw std::runtime_error("invalid kid state");
        alive = state == 1;
    }
}
