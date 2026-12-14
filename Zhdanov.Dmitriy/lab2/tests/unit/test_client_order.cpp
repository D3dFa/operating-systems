#include "check.hpp"
#include "conn.h"
#include "protocol.h"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#ifndef CONN_CODE
#error "CONN_CODE is not defined"
#endif

namespace {

int waitForHandshake() {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    struct timespec timeout {};
    timeout.tv_sec = 5;
    int result = sigtimedwait(&set, nullptr, &timeout);
    if (result == SIGUSR1) {
        return 1;
    }
    return result < 0 && errno == EAGAIN ? 0 : -1;
}

bool drainOutput(int fd, std::string& output) {
    char buffer[4096];
    while (true) {
        ssize_t received = read(fd, buffer, sizeof buffer);
        if (received > 0) {
            output.append(buffer, static_cast<std::size_t>(received));
            continue;
        }
        if (received == 0) {
            return true;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return false;
        }
        return true;
    }
}

bool screenReady(const std::string& output, const std::string& first,
                 const std::string& second, const std::string& third) {
    const std::string marker = "\033[2J\033[H";
    std::size_t position = output.rfind(marker);
    if (position == std::string::npos) {
        return false;
    }
    std::string screen = output.substr(position + marker.size());
    if (screen.find("> ") == std::string::npos) {
        return false;
    }
    if (screen.find(first) == std::string::npos || screen.find(second) == std::string::npos) {
        return false;
    }
    return third.empty() || screen.find(third) != std::string::npos;
}

void stopChild(pid_t child) {
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
}

}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Использование: " << argv[0] << " клиент" << std::endl;
        return 1;
    }

    if (prctl(PR_SET_NAME, "host_test", 0, 0, 0) != 0) {
        std::cerr << "prctl: " << std::strerror(errno) << std::endl;
        return 1;
    }

    std::string id = std::string(CONN_CODE) + "_" + std::to_string(getpid());
    Conn host(id, true);
    if (!host.error().empty()) {
        std::cerr << host.error() << std::endl;
        return 1;
    }

    int inputPipe[2];
    int outputPipe[2];
    if (pipe(inputPipe) != 0 || pipe(outputPipe) != 0) {
        std::cerr << "pipe: " << std::strerror(errno) << std::endl;
        return 1;
    }

    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    sigprocmask(SIG_BLOCK, &set, nullptr);

    pid_t child = fork();
    if (child < 0) {
        std::cerr << "fork: " << std::strerror(errno) << std::endl;
        return 1;
    }
    if (child == 0) {
        alarm(15);
        if (dup2(inputPipe[0], STDIN_FILENO) < 0 || dup2(outputPipe[1], STDOUT_FILENO) < 0 ||
            dup2(outputPipe[1], STDERR_FILENO) < 0) {
            _exit(1);
        }
        close(inputPipe[0]);
        close(inputPipe[1]);
        close(outputPipe[0]);
        close(outputPipe[1]);
        std::string hostPid = std::to_string(getppid());
        execl(argv[1], argv[1], hostPid.c_str(), static_cast<char*>(nullptr));
        _exit(1);
    }

    close(inputPipe[0]);
    close(outputPipe[1]);

    int flags = fcntl(outputPipe[0], F_GETFL, 0);
    if (flags < 0 || fcntl(outputPipe[0], F_SETFL, flags | O_NONBLOCK) != 0) {
        std::cerr << "fcntl: " << std::strerror(errno) << std::endl;
        stopChild(child);
        return 1;
    }

    if (waitForHandshake() != 1) {
        stopChild(child);
        return 1;
    }
    if (!host.accept()) {
        std::cerr << "accept: " << host.error() << std::endl;
        stopChild(child);
        return 1;
    }

    Message join {};
    if (!host.read(&join, sizeof join)) {
        std::cerr << "join: " << host.error() << std::endl;
        stopChild(child);
        return 1;
    }
    if (!validMessage(join) || join.type != MessageType::Join) {
        stopChild(child);
        return 1;
    }

    Message newer = makeMessage(MessageType::General, static_cast<int>(getpid()), kHostId,
                                kEveryoneId, 1, "позднее");
    Message older = makeMessage(MessageType::Private, static_cast<int>(getpid()), kHostId,
                                kClientId, 2, "раннее");
    older.timestamp -= 2000000;
    if (!host.write(&newer, sizeof newer)) {
        std::cerr << "write: " << host.error() << std::endl;
        stopChild(child);
        return 1;
    }

    const std::string ownLine = "/g своё\n";
    if (write(inputPipe[1], ownLine.data(), ownLine.size()) !=
        static_cast<ssize_t>(ownLine.size())) {
        std::cerr << "write stdin: " << std::strerror(errno) << std::endl;
        stopChild(child);
        return 1;
    }

    std::string output;
    bool ready = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        drainOutput(outputPipe[0], output);
        if (screenReady(output, "позднее", "своё", "")) {
            ready = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!ready) {
        stopChild(child);
        CHECK(ready);
        return finishTests();
    }

    if (!host.write(&older, sizeof older)) {
        std::cerr << "write: " << host.error() << std::endl;
        stopChild(child);
        return 1;
    }

    ready = false;
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        drainOutput(outputPipe[0], output);
        if (screenReady(output, "раннее", "позднее", "своё")) {
            ready = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(ready);

    Message leave = makeMessage(MessageType::Leave, static_cast<int>(getpid()), kHostId,
                                kClientId, 3, "");
    if (!host.write(&leave, sizeof leave)) {
        std::cerr << "write leave: " << host.error() << std::endl;
        stopChild(child);
        return 1;
    }

    int status = 0;
    pid_t result = 0;
    auto exitDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < exitDeadline) {
        drainOutput(outputPipe[0], output);
        result = waitpid(child, &status, WNOHANG);
        if (result == child) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    close(inputPipe[1]);
    inputPipe[1] = -1;
    if (result != child) {
        stopChild(child);
        CHECK(false);
    } else {
        for (int attempt = 0; attempt < 100; ++attempt) {
            if (drainOutput(outputPipe[0], output)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(WIFEXITED(status));
        CHECK_EQ(WEXITSTATUS(status), 0);
    }

    const std::string marker = "\033[2J\033[H";
    std::size_t position = output.rfind(marker);
    std::string screen =
        position == std::string::npos ? output : output.substr(position + marker.size());
    std::size_t olderPosition = screen.find("раннее");
    std::size_t newerPosition = screen.find("позднее");
    std::size_t ownPosition = screen.find("своё");
    CHECK(position != std::string::npos);
    CHECK(olderPosition != std::string::npos);
    CHECK(newerPosition != std::string::npos);
    CHECK(ownPosition != std::string::npos);
    CHECK(olderPosition < newerPosition);
    CHECK(newerPosition < ownPosition);
    CHECK(screen.find("[лично] хост: раннее") != std::string::npos);
    CHECK(screen.find("[общее] хост: позднее") != std::string::npos);
    CHECK(screen.find("[общее] клиент: своё") != std::string::npos);

    close(outputPipe[0]);
    return finishTests();
}
