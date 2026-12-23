#include "ipc/session.hpp"
#include "ui/window.hpp"

#include <QApplication>
#include <csignal>
#include <exception>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    const bool selfTest = argc == 2 && std::string_view(argv[1]) == "--self-test";
    if (argc != 1 && !selfTest) {
        std::cerr << "usage: host_TYPE [--self-test]\n";
        return 2;
    }

    // Create the child before Qt creates threads or opens a display connection.
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);
    try {
        Session session(selfTest);
        QApplication application(argc, argv);
        QApplication::setStyle(QStringLiteral("Fusion"));
        return runGame(application, session, selfTest);
    } catch (const std::exception& error) {
        std::cerr << "host: " << error.what() << '\n';
        return 1;
    }
}
