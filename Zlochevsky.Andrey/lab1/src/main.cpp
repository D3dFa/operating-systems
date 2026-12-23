#include "history.hpp"
#include "pid_file.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <iostream>
#include <sys/stat.h>
#include <sys/wait.h>
#include <syslog.h>
#include <utility>
#include <vector>

namespace {
// Only close inherited descriptors. Later forks need both lock files and the startup pipe.
void prepareDescriptors() {
    std::vector<int> inherited;
    for (const auto& entry : fs::directory_iterator("/proc/self/fd")) {
        const auto name = entry.path().filename().string();
        int fd = -1;
        if (std::from_chars(name.data(), name.data() + name.size(), fd).ec == std::errc{} &&
            fd > STDERR_FILENO) {
            inherited.push_back(fd);
        }
    }
    for (int fd : inherited) close(fd);

    // Keep 0..2 reserved even when the caller supplied no standard streams.
    for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd) {
        if (fcntl(fd, F_GETFD) < 0 && errno == EBADF && open("/dev/null", O_RDWR) < 0) {
            fail("open /dev/null");
        }
    }
}

void detach() {
    if (setsid() < 0) fail("setsid");
    const auto child = fork();
    if (child < 0) fail("second fork");
    if (child > 0) _exit(0);

    umask(027);
    if (chdir("/") != 0) fail("chdir");
    Fd null(open("/dev/null", O_RDWR | O_CLOEXEC));
    for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd) {
        if (dup2(null.get(), fd) < 0) fail("dup2");
    }
}

class HistoryDaemon {
public:
    static HistoryDaemon& instance() {
        static HistoryDaemon daemon;
        return daemon;
    }

    int start(const fs::path& configPath, const fs::path& pidPath) {
        configPath_ = configPath;
        pidPath_ = fs::weakly_canonical(pidPath);
        config_ = loadConfig();
        PidFile pidFile(pidPath);

        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, SIGHUP);
        sigaddset(&signals, SIGTERM);
        if (sigprocmask(SIG_BLOCK, &signals, nullptr) != 0) fail("block signals");

        // A shell may have ignored SIGHUP or SIGTERM before exec.
        if (std::signal(SIGHUP, SIG_DFL) == SIG_ERR || std::signal(SIGTERM, SIG_DFL) == SIG_ERR) {
            fail("signal");
        }

        int descriptors[2];
        if (pipe2(descriptors, O_CLOEXEC) != 0) fail("pipe2");
        Fd reader(descriptors[0]);
        Fd ready(descriptors[1]);

        const auto child = fork();
        if (child < 0) fail("fork");
        if (child > 0) {
            ready.close();
            char status = 0;
            ssize_t count;
            do {
                count = read(reader.get(), &status, 1);
            } while (count < 0 && errno == EINTR);
            while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
            if (count != 1 || status != '1') {
                throw std::runtime_error("daemon startup failed; see syslog");
            }
            return 0;
        }

        reader.close();
        try {
            detach();
            appendSnapshot(config_);
            pidFile.publish();
            syslog(LOG_INFO, "started (pid=%ld)", static_cast<long>(getpid()));
            writeAll(ready.get(), "1");
            ready.close();

            run(signals);
            syslog(LOG_INFO, "stopped on SIGTERM");
            pidFile.clear();
        } catch (const std::exception& error) {
            syslog(LOG_ERR, "%s", error.what());
            return 1;
        }
        return 0;
    }

private:
    HistoryDaemon() = default;
    HistoryDaemon(const HistoryDaemon&) = delete;
    HistoryDaemon& operator=(const HistoryDaemon&) = delete;

    fs::path configPath_;
    fs::path pidPath_;
    Config config_;

    Config loadConfig() const {
        auto config = readConfig(configPath_);
        const auto log = config.destination / "hist.log";
        if (log == pidPath_ || (fs::exists(log) && fs::equivalent(log, configPath_))) {
            throw std::runtime_error("hist.log must be separate from PID and configuration files");
        }
        return config;
    }

    void run(const sigset_t& signals) {
        using Clock = std::chrono::steady_clock;
        auto deadline = Clock::now() + std::chrono::seconds(config_.interval);
        for (;;) {
            const auto remaining = std::max(deadline - Clock::now(),
                                            Clock::duration::zero());
            const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(remaining);
            const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(remaining - seconds);
            const timespec timeout {static_cast<time_t>(seconds.count()), static_cast<long>(nanos.count())};
            const int signal = sigtimedwait(&signals, nullptr, &timeout);
            if (signal == SIGTERM) return;
            if (signal < 0 && errno == EINTR) continue;
            if (signal < 0 && errno != EAGAIN) fail("sigtimedwait");

            try {
                if (signal == SIGHUP) {
                    // Switch only after a complete snapshot succeeds with the new paths.
                    auto candidate = loadConfig();
                    appendSnapshot(candidate);
                    config_ = std::move(candidate);
                    syslog(LOG_INFO, "configuration reloaded");
                } else {
                    appendSnapshot(config_);
                }
            } catch (const std::exception& error) {
                syslog(LOG_ERR, "%s: %s", signal == SIGHUP ? "reload" : "snapshot", error.what());
                if (signal == SIGHUP) continue;
            }
            deadline = Clock::now() + std::chrono::seconds(config_.interval);
        }
    }
};
}

int main(int argc, char** argv) {
    if (argc > 3 || (argc == 2 && std::string(argv[1]) == "--help")) {
        std::cerr << "usage: histd [config-file [pid-file]]\n";
        return argc > 3 ? 2 : 0;
    }

    openlog("histd", LOG_PID, LOG_DAEMON);
    int status = 1;
    try {
        prepareDescriptors();
        const auto config = fs::absolute(argc >= 2 ? argv[1] : "histd.conf");
        const auto pid = argc == 3 ? fs::absolute(argv[2]) :
            fs::path("/tmp") / ("histd-" + std::to_string(geteuid()) + ".pid");
        status = HistoryDaemon::instance().start(config, pid);
    } catch (const std::exception& error) {
        syslog(LOG_ERR, "%s", error.what());
        std::cerr << "histd: " << error.what() << '\n';
    }
    closelog();
    return status;
}
