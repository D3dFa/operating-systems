#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <syslog.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {
[[noreturn]] void fail(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

class Fd {
public:
    explicit Fd(int value) : value_(value) {
        if (value_ < 0) fail("open");
    }
    ~Fd() { close(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return value_; }
    void close() {
        if (value_ >= 0) ::close(value_);
        value_ = -1;
    }

private:
    int value_;
};

int retryFlock(int fd, int operation) {
    int result;
    do {
        result = flock(fd, operation);
    } while (result == -1 && errno == EINTR);
    return result;
}

void writeAll(int fd, const std::string& data) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto written = write(fd, data.data() + offset, data.size() - offset);
        if (written == -1 && errno == EINTR) continue;
        if (written == -1) fail("write");
        if (written == 0) throw std::runtime_error("short write");
        offset += static_cast<std::size_t>(written);
    }
}

int openLock(const fs::path& path) {
    const int fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd < 0) fail("open lock file");

    struct stat status {};
    if (fstat(fd, &status) != 0 || !S_ISREG(status.st_mode) ||
        status.st_uid != geteuid() || status.st_nlink != 1) {
        close(fd);
        throw std::runtime_error("invalid lock file: " + path.string());
    }
    return fd;
}

std::string trim(const std::string& text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}

struct Config {
    fs::path source;
    fs::path destination;
    int interval = 30;
};

Config readConfig(const fs::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("cannot open config: " + path.string());

    Config config;
    bool intervalSeen = false;
    for (std::string line; std::getline(input, line);) {
        line = trim(line);
        if (line.empty() || line.front() == '#') continue;
        const auto equal = line.find('=');
        if (equal == std::string::npos) throw std::runtime_error("expected key=value: " + line);

        const auto key = trim(line.substr(0, equal));
        const auto value = trim(line.substr(equal + 1));
        if (value.empty()) throw std::runtime_error("empty setting: " + key);
        if (key == "source" && config.source.empty()) {
            config.source = fs::canonical(path.parent_path() / value);
        } else if (key == "destination" && config.destination.empty()) {
            config.destination = fs::canonical(path.parent_path() / value);
        } else if (key == "interval" && !intervalSeen) {
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, config.interval);
            if (parsed.ec != std::errc{} || parsed.ptr != end || config.interval <= 0) {
                throw std::runtime_error("interval must be a positive number of seconds");
            }
            intervalSeen = true;
        } else {
            throw std::runtime_error("unknown or repeated setting: " + key);
        }
    }

    if (input.bad() || config.source.empty() || config.destination.empty() ||
        !fs::is_directory(config.source) || !fs::is_directory(config.destination)) {
        throw std::runtime_error("source and destination must be existing directories");
    }
    return config;
}

std::string escapedPath(const fs::path& path) {
    std::string result;
    for (const char character : path.string()) {
        switch (character) {
            case '\\': result += "\\\\"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default: result += character; break;
        }
    }
    return result;
}

void appendSnapshot(const Config& config) {
    std::vector<std::string> entries;
    for (const auto& entry : fs::recursive_directory_iterator(config.source)) {
        auto name = escapedPath(entry.path().lexically_relative(config.source));
        if (fs::is_directory(entry.symlink_status())) name += '/';
        entries.push_back(std::move(name));
    }
    std::sort(entries.begin(), entries.end());

    const std::time_t now = std::time(nullptr);
    std::tm local {};
    if (!localtime_r(&now, &local)) fail("localtime_r");
    std::ostringstream snapshot;
    snapshot << '[' << std::put_time(&local, "%Y-%m-%d %H:%M:%S %z") << "]\n";
    for (const auto& name : entries) snapshot << name << '\n';
    snapshot << '\n';

    const auto path = config.destination / "hist.log";
    Fd log(open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0640));
    struct stat status {};
    if (fstat(log.get(), &status) != 0) fail("fstat hist.log");
    if (!S_ISREG(status.st_mode)) throw std::runtime_error("hist.log must be a regular file");
    writeAll(log.get(), snapshot.str());
}

void acquireDaemonLock(int fd) {
    if (retryFlock(fd, LOCK_EX | LOCK_NB) == 0) return;
    if (errno != EWOULDBLOCK) fail("flock pid file");

    char buffer[32] {};
    const auto length = pread(fd, buffer, sizeof(buffer) - 1, 0);
    if (length < 0) fail("read pid file");
    const auto pidText = trim(std::string(buffer, static_cast<std::size_t>(length)));
    pid_t pid = 0;
    const auto end = pidText.data() + pidText.size();
    const auto parsed = std::from_chars(pidText.data(), end, pid);
    if (parsed.ec == std::errc{} && parsed.ptr == end && pid > 1) {
        const int handle = static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
        if (handle >= 0) {
            Fd process(handle);
            std::error_code error;
            const auto image = fs::path("/proc") / std::to_string(pid) / "exe";
            if (!fs::equivalent(image, "/proc/self/exe", error)) {
                if (retryFlock(fd, LOCK_EX | LOCK_NB) == 0) return;
                throw std::runtime_error("PID file points to another process");
            }
            if (syscall(SYS_pidfd_send_signal, process.get(), SIGTERM, nullptr, 0) < 0 &&
                errno != ESRCH) {
                fail("send SIGTERM to old daemon");
            }
        } else if (errno != ESRCH) {
            fail("pidfd_open");
        }
    }

    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (std::chrono::steady_clock::now() < deadline) {
        if (retryFlock(fd, LOCK_EX | LOCK_NB) == 0) return;
        if (errno != EWOULDBLOCK) fail("flock pid file");
        const timespec delay {0, 20'000'000};
        nanosleep(&delay, nullptr);
    }
    throw std::runtime_error("timed out waiting for old daemon to release PID file");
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
        Config config = readConfig(configPath);
        Fd starter(openLock(pidPath.string() + ".start"));
        if (retryFlock(starter.get(), LOCK_EX) != 0) fail("flock startup");
        Fd pidFile(openLock(pidPath));
        acquireDaemonLock(pidFile.get());

        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, SIGHUP);
        sigaddset(&signals, SIGTERM);
        if (sigprocmask(SIG_BLOCK, &signals, nullptr) != 0) fail("block signals");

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
            if (ftruncate(pidFile.get(), 0) != 0) fail("truncate pid file");
            writeAll(pidFile.get(), std::to_string(getpid()) + "\n");
            syslog(LOG_INFO, "started (pid=%ld)", static_cast<long>(getpid()));
            writeAll(ready.get(), "1");
            ready.close();
            starter.close();

            run(configPath, config, signals);
            syslog(LOG_INFO, "stopped on SIGTERM");
            if (ftruncate(pidFile.get(), 0) != 0) fail("clear pid file");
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

    static void run(const fs::path& configPath, Config& config, const sigset_t& signals) {
        bool snapshot = true;
        auto deadline = std::chrono::steady_clock::now();
        for (;;) {
            if (snapshot) {
                try {
                    appendSnapshot(config);
                } catch (const std::exception& error) {
                    syslog(LOG_ERR, "%s", error.what());
                }
                deadline = std::chrono::steady_clock::now() + std::chrono::seconds(config.interval);
                snapshot = false;
            }

            const auto remaining = std::max(deadline - std::chrono::steady_clock::now(),
                                            std::chrono::steady_clock::duration::zero());
            const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(remaining);
            const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(remaining - seconds);
            const timespec timeout {static_cast<time_t>(seconds.count()), static_cast<long>(nanos.count())};
            const int signal = sigtimedwait(&signals, nullptr, &timeout);
            if (signal == SIGTERM) return;
            if (signal == SIGHUP) {
                try {
                    config = readConfig(configPath);
                    syslog(LOG_INFO, "configuration reloaded");
                    snapshot = true;
                } catch (const std::exception& error) {
                    syslog(LOG_ERR, "configuration reload failed: %s", error.what());
                }
            } else if (signal < 0 && errno == EAGAIN) {
                snapshot = true;
            } else if (signal < 0 && errno != EINTR) {
                fail("sigtimedwait");
            }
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
