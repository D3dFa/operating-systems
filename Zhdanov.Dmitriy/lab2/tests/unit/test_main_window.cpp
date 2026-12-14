#include "check.hpp"
#include "conn.h"
#include "main_window.h"
#include "protocol.h"

#include <QApplication>
#include <QString>
#include <QTextEdit>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <iostream>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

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

void stopChild(pid_t child) {
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
}

}

int main(int argc, char* argv[]) {
    std::string id = "test_window_" + std::to_string(getpid());
    Conn host(id, true);
    if (!host.error().empty()) {
        std::cerr << host.error() << std::endl;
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
        if (kill(getppid(), SIGUSR1) != 0) {
            _exit(1);
        }
        Conn client(id, false);
        if (!client.connect()) {
            _exit(2);
        }
        Message join = makeMessage(MessageType::Join, static_cast<int>(getpid()), kClientId,
                                   kHostId, 1, "");
        if (!client.write(&join, sizeof join)) {
            _exit(3);
        }
        Message newer = makeMessage(MessageType::General, static_cast<int>(getpid()), kClientId,
                                    kEveryoneId, 2, "позднее");
        if (!client.write(&newer, sizeof newer)) {
            _exit(4);
        }
        Message older = makeMessage(MessageType::Private, static_cast<int>(getpid()), kClientId,
                                    kHostId, 3, "раннее");
        older.timestamp -= 2000000;
        if (!client.write(&older, sizeof older)) {
            _exit(5);
        }
        Message leave {};
        if (!client.read(&leave, sizeof leave)) {
            _exit(6);
        }
        if (leave.type != MessageType::Leave) {
            _exit(7);
        }
        _exit(0);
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

    {
        QApplication application(argc, argv);
        MainWindow window(host, child);
        window.show();
        QTextEdit* chat = window.findChild<QTextEdit*>();
        CHECK(chat != nullptr);

        bool shown = false;
        for (int attempt = 0; attempt < 100 && chat != nullptr; ++attempt) {
            application.processEvents();
            QString text = chat->toPlainText();
            if (text.contains(QString::fromUtf8("раннее")) &&
                text.contains(QString::fromUtf8("позднее"))) {
                shown = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        CHECK(shown);

        if (chat != nullptr) {
            QString text = chat->toPlainText();
            int olderPosition = text.indexOf(QString::fromUtf8("раннее"));
            int newerPosition = text.indexOf(QString::fromUtf8("позднее"));
            CHECK(olderPosition >= 0);
            CHECK(newerPosition >= 0);
            CHECK(olderPosition < newerPosition);
            CHECK(text.contains(QString::fromUtf8("[лично]")));
            CHECK(text.contains(QString::fromUtf8("[общее]")));
        }
        window.close();
    }

    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status));
    CHECK_EQ(WEXITSTATUS(status), 0);

    return finishTests();
}
