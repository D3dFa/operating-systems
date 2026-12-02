#include "sets.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <exception>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class StartGate {
public:
    StartGate() { checkPthread(pthread_cond_init(&condition_, nullptr), "pthread_cond_init"); }
    ~StartGate() { pthread_cond_destroy(&condition_); }

    bool wait() {
        Lock lock(&mutex_);
        while (!open_) {
            checkPthread(pthread_cond_wait(&condition_, mutex_.native()), "pthread_cond_wait");
        }
        return !cancelled_;
    }

    void open(bool cancelled) {
        Lock lock(&mutex_);
        open_ = true;
        cancelled_ = cancelled;
        checkPthread(pthread_cond_broadcast(&condition_), "pthread_cond_broadcast");
    }

private:
    Mutex mutex_;
    pthread_cond_t condition_;
    bool open_ = false;
    bool cancelled_ = false;
};

struct Configuration {
    int writers;
    int readers;
};

const char* scenario(Configuration config) {
    if (config.readers == 0) return "writers";
    if (config.writers == 0) return "readers";
    return "mixed";
}

template <typename Set>
void testMethods() {
    Set set;
    const int first = std::numeric_limits<int>::min();
    const int last = std::numeric_limits<int>::max();
    require(set.empty(), "new set is not empty");
    require(set.add(last) && set.add(first) && set.add(0), "add failed");
    require(!set.add(first) && !set.add(0) && !set.add(last), "duplicate inserted");
    require(set.contains(first) && set.contains(0) && set.contains(last), "missing value");
    require(!set.contains(1) && !set.remove(1), "unexpected value in set");
    require(set.remove(0) && set.remove(first) && set.remove(last), "remove failed");
    require(!set.remove(0) && !set.contains(last) && set.empty(), "removed values remain");
}

template <typename Set>
class Trial {
public:
    Trial(Configuration config, const std::vector<int>& keys)
        : config_(config), keys_(keys), seen_(keys.size(), 0) {}

    std::vector<double> run() {
        if (config_.writers == 0) {
            for (auto it = keys_.rbegin(); it != keys_.rend(); ++it) {
                require(set_.add(*it), "cannot prefill set");
            }
        }

        const int threads = config_.writers + config_.readers;
        std::vector<Worker> workers;
        workers.reserve(threads);
        for (int id = 0; id < threads; ++id) {
            workers.push_back({*this, id, 0.0, {}});
        }
        std::vector<pthread_t> handles(threads);
        int started = 0;
        try {
            for (; started < threads; ++started) {
                checkPthread(pthread_create(&handles[started], nullptr, &execute, &workers[started]),
                             "pthread_create");
            }
        } catch (...) {
            gate_.open(true);
            join(handles, started);
            throw;
        }

        gate_.open(false);
        join(handles, started);

        std::vector<double> times;
        times.reserve(threads);
        for (const auto& worker : workers) {
            if (worker.error) std::rethrow_exception(worker.error);
            times.push_back(worker.milliseconds);
        }
        verify();
        return times;
    }

private:
    struct Worker {
        Trial& trial;
        int id;
        double milliseconds;
        std::exception_ptr error;
    };

    Set set_;
    StartGate gate_;
    Configuration config_;
    const std::vector<int>& keys_;
    std::vector<unsigned> seen_;
    int writersFinished_ = 0;

    static void join(const std::vector<pthread_t>& handles, int count) {
        for (int i = 0; i < count; ++i) {
            checkPthread(pthread_join(handles[i], nullptr), "pthread_join");
        }
    }

    static void* execute(void* argument) noexcept {
        auto& worker = *static_cast<Worker*>(argument);
        auto& trial = worker.trial;
        const bool writer = worker.id < trial.config_.writers;
        try {
            if (!trial.gate_.wait()) return nullptr;
            const auto start = Clock::now();
            if (writer) {
                trial.writeValues(worker.id);
            } else {
                trial.readValues(worker.id - trial.config_.writers);
            }
            worker.milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        } catch (...) {
            worker.error = std::current_exception();
        }
        if (writer) __atomic_add_fetch(&trial.writersFinished_, 1, __ATOMIC_RELEASE);
        return nullptr;
    }

    void writeValues(int id) {
        for (std::size_t index = id; index < keys_.size(); index += config_.writers) {
            require(set_.add(keys_[index]), "writer could not insert a unique key");
        }
    }

    void readValues(int id) {
        for (std::size_t index = id; index < keys_.size(); index += config_.readers) {
            const int key = keys_[index];
            removeWhenAvailable(key);
            __atomic_add_fetch(&seen_[key], 1, __ATOMIC_RELAXED);
        }
    }

    void removeWhenAvailable(int key) {
        auto deadline = Clock::now() + 1s;
        while (!set_.remove(key)) {
            if (__atomic_load_n(&writersFinished_, __ATOMIC_ACQUIRE) == config_.writers) {
                // A writer may have inserted the key after the first unsuccessful remove.
                require(set_.remove(key), "reader did not receive an expected key");
                return;
            }

            // Briefly pause between attempts to let writers acquire the list locks.
            const timespec pause {0, 50'000};
            nanosleep(&pause, nullptr);
            if (Clock::now() >= deadline) {
                yieldReader();
                deadline = Clock::now() + 1s;
            }
        }
    }

    void verify() {
        if (config_.readers == 0) {
            for (const int key : keys_) require(set_.contains(key), "missing key after writers test");
            for (const int key : keys_) require(set_.remove(key), "missing key during verification");
        } else {
            for (const auto count : seen_) require(count == 1, "key read zero or multiple times");
        }
        require(set_.empty(), "unexpected elements remain");
    }
};

struct Options {
    int elements = 240;
    int threads = 4;
    int writers = 0;
    int readers = 0;
    int repeats = 3;
};

int positive(std::string_view text) {
    int result = 0;
    const char* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end || result <= 0) {
        throw std::invalid_argument("expected a positive integer");
    }
    return result;
}

Options parseOptions(int argc, char** argv) {
    Options options;
    for (int index = 1; index < argc; ++index) {
        const std::string_view key(argv[index]);
        if (++index == argc) throw std::invalid_argument("option requires a value");
        const std::string_view value(argv[index]);
        if (key == "--elements") options.elements = positive(value);
        else if (key == "--writers") options.writers = positive(value);
        else if (key == "--readers") options.readers = positive(value);
        else if (key == "--repeats") options.repeats = positive(value);
        else if (key == "--threads") {
            if (value == "all") {
                const auto processors = sysconf(_SC_NPROCESSORS_ONLN);
                if (processors < 1 || processors > std::numeric_limits<int>::max()) {
                    throw std::runtime_error("cannot determine available processor count");
                }
                options.threads = static_cast<int>(processors);
            } else {
                options.threads = positive(value);
            }
        } else {
            throw std::invalid_argument("unknown option: " + std::string(key));
        }
    }
    if (options.writers == 0 || options.writers > options.threads) options.writers = options.threads;
    if (options.readers == 0 || options.readers > options.threads) options.readers = options.threads;
    return options;
}

void benchmark(const Options& options, Configuration config, bool shuffle) {
    const int threads = config.writers + config.readers;
    std::vector<double> coarse(threads);
    std::vector<double> fine(threads);
    std::vector<int> keys(options.elements);
    std::mt19937 generator(31073);
    for (int repeat = 0; repeat < options.repeats; ++repeat) {
        std::iota(keys.begin(), keys.end(), 0);
        if (shuffle) std::shuffle(keys.begin(), keys.end(), generator);

        const auto runCoarse = [&] { return Trial<CoarseSet>(config, keys).run(); };
        const auto runFine = [&] { return Trial<FineSet>(config, keys).run(); };
        std::vector<double> coarseRun;
        std::vector<double> fineRun;
        if (repeat % 2 == 0) {
            coarseRun = runCoarse();
            fineRun = runFine();
        } else {
            fineRun = runFine();
            coarseRun = runCoarse();
        }
        for (int i = 0; i < threads; ++i) {
            coarse[i] += coarseRun[i];
            fine[i] += fineRun[i];
        }
    }

    std::cout << std::left << std::setw(9) << (shuffle ? "random" : "fixed")
              << std::setw(10) << scenario(config) << std::setw(5) << "OK"
              << std::setw(5) << config.writers << config.readers << '\n';
    for (int i = 0; i < threads; ++i) {
        const auto name = i < config.writers ? "W" + std::to_string(i + 1) :
            "R" + std::to_string(i - config.writers + 1);
        std::cout << "    " << std::left << std::setw(15) << name
                  << std::right << std::setw(13) << coarse[i] / options.repeats
                  << std::setw(13) << fine[i] / options.repeats << '\n';
    }
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << "usage: parallel_sets [--elements N] [--threads N|all]"
                     " [--writers N] [--readers N] [--repeats N]\n";
        return 0;
    }
    try {
        const auto options = parseOptions(argc, argv);
        testMethods<CoarseSet>();
        testMethods<FineSet>();
        std::cout << "Data     Scenario  Test W    R\n"
                     "    Thread           Coarse ms      Fine ms\n";
        std::cout << std::fixed << std::setprecision(4);
        for (const bool shuffle : {false, true}) {
            for (int writers = 1; writers <= options.writers; ++writers) {
                benchmark(options, {writers, 0}, shuffle);
            }
            for (int readers = 1; readers <= options.readers; ++readers) {
                benchmark(options, {0, readers}, shuffle);
            }
            for (int writers = 1; writers <= options.writers; ++writers) {
                const int readersMax = std::min(options.readers, options.threads - writers);
                for (int readers = 1; readers <= readersMax; ++readers) {
                    benchmark(options, {writers, readers}, shuffle);
                }
            }
        }
        std::cout << "lab3 OK\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "lab3 FAILED: " << error.what() << '\n';
        return 1;
    }
}
