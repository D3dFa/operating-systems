#include "pid_file.hpp"

#include <charconv>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {
int retryFlock(int fd, int operation) {
    int result;
    do {
        result = flock(fd, operation);
    } while (result == -1 && errno == EINTR);
    return result;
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

int lockStartup(const fs::path& path) {
    const int fd = openLock(path.string() + ".start");
    if (retryFlock(fd, LOCK_EX) != 0) {
        const int error = errno;
        close(fd);
        throw std::system_error(error, std::generic_category(), "flock startup");
    }
    return fd;
}

pid_t readPid(int fd) {
    char buffer[32] {};
    const auto length = pread(fd, buffer, sizeof(buffer), 0);
    if (length < 0) fail("read pid file");
    if (length == 0) return 0;
    std::string_view pidText(buffer, static_cast<std::size_t>(length));
    if (!pidText.empty() && pidText.back() == '\n') pidText.remove_suffix(1);
    pid_t pid = 0;
    const auto end = pidText.data() + pidText.size();
    const auto parsed = std::from_chars(pidText.data(), end, pid);
    if (parsed.ec != std::errc{} || parsed.ptr != end || pid <= 0 ||
        pidText.size() >= sizeof(buffer) - 1) {
        throw std::runtime_error("invalid PID file, refusing to overwrite it");
    }
    return pid;
}

bool matchesDaemonExecutable(const fs::path& image) {
    const fs::path current = "/proc/self/exe";
    std::error_code error;
    if (fs::equivalent(image, current, error)) return true;

    // Rebuilding histd replaces the file while the old process keeps its inode.
    // Linux marks the old /proc/<pid>/exe target with " (deleted)".
    struct stat status {};
    if (stat(image.c_str(), &status) != 0 || status.st_nlink != 0) return false;

    const auto previousPath = fs::read_symlink(image, error);
    if (error) return false;
    const auto currentPath = fs::read_symlink(current, error);
    return !error && previousPath.native() == currentPath.native() + " (deleted)";
}

void acquireDaemonLock(int fd) {
    const bool acquired = retryFlock(fd, LOCK_EX | LOCK_NB) == 0;
    if (!acquired && errno != EWOULDBLOCK) fail("flock pid file");
    const pid_t pid = readPid(fd);
    // A valid but unlocked file may contain a stale PID belonging to someone else.
    if (acquired) return;
    if (pid > 1) {
        const int handle = static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
        if (handle >= 0) {
            Fd process(handle);
            const auto image = fs::path("/proc") / std::to_string(pid) / "exe";
            if (!matchesDaemonExecutable(image)) {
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
}

PidFile::PidFile(const fs::path& path)
    : startup_(lockStartup(path)), file_(openLock(path)) {
    acquireDaemonLock(file_.get());
}

void PidFile::publish() {
    clear();
    writeAll(file_.get(), std::to_string(getpid()) + "\n");
    startup_.close();
}

void PidFile::clear() {
    if (ftruncate(file_.get(), 0) != 0) fail("clear pid file");
}
