#include <benchmark/benchmark.h>

#include <atomic>
#include <barrier>
#include <condition_variable>
#include <mutex>
#include <random>
#include <semaphore>
#include <string>
#include <thread>
#include <vector>

class SpinLock {
    std::atomic_flag f = ATOMIC_FLAG_INIT;
public:
    void lock() { while (f.test_and_set(std::memory_order_acquire)) {} }
    void unlock() { f.clear(std::memory_order_release); }
};

class SpinWaitLock {
    std::atomic<bool> l{false};
public:
    void lock() {
        int spins = 0;
        while (l.exchange(true, std::memory_order_acquire)) {
            ++spins;
            if (spins >= 200) std::this_thread::sleep_for(std::chrono::microseconds(50));
            else if (spins >= 50) std::this_thread::yield();
        }
    }
    void unlock() { l.store(false, std::memory_order_release); }
};

class Monitor {
    std::mutex m; std::condition_variable cv; bool busy = false;
public:
    void lock()   { std::unique_lock<std::mutex> k(m); cv.wait(k, [&]{ return !busy; }); busy = true; }
    void unlock() { { std::lock_guard<std::mutex> k(m); busy = false; } cv.notify_one(); }
};

class Semaphore {
    std::counting_semaphore<1> s{1};
public:
    void lock() { s.acquire(); }
    void unlock() { s.release(); }
};

constexpr int kThreads = 4;
constexpr int kChars = 20000;

// Гонка: kThreads потоков добавляют kChars случайных ASCII-символов в общую строку под защитой примитива L
template <class L>
static void BM_Race(benchmark::State& state) {
    for (auto _ : state) {
        L lock;
        std::string shared;
        shared.reserve(kThreads * kChars);
        std::vector<std::thread> pool;
        for (int id = 0; id < kThreads; ++id)
            pool.emplace_back([&, id] {
                std::mt19937 g(id + 1);
                std::uniform_int_distribution<int> d(33, 126);
                for (int i = 0; i < kChars; ++i) {
                    char c = (char)d(g);
                    lock.lock(); shared.push_back(c); lock.unlock();
                }
            });
        for (auto& t : pool) t.join();
        benchmark::DoNotOptimize(shared);
    }
}
BENCHMARK_TEMPLATE(BM_Race, std::mutex)->Name("Mutex")->Unit(benchmark::kMillisecond)->UseRealTime();
BENCHMARK_TEMPLATE(BM_Race, Semaphore)->Name("Semaphore")->Unit(benchmark::kMillisecond)->UseRealTime();
BENCHMARK_TEMPLATE(BM_Race, SpinLock)->Name("SpinLock")->Unit(benchmark::kMillisecond)->UseRealTime();
BENCHMARK_TEMPLATE(BM_Race, SpinWaitLock)->Name("SpinWait")->Unit(benchmark::kMillisecond)->UseRealTime();
BENCHMARK_TEMPLATE(BM_Race, Monitor)->Name("Monitor")->Unit(benchmark::kMillisecond)->UseRealTime();

// Barrier: раундовая гонка, общая строка пополняется функцией завершения фазы
static void BM_Barrier(benchmark::State& state) {
    for (auto _ : state) {
        std::string shared;
        shared.reserve(kThreads * kChars);
        std::vector<char> slot(kThreads);
        std::barrier bar(kThreads, [&]() noexcept { shared.append(slot.begin(), slot.end()); });
        std::vector<std::thread> pool;
        for (int id = 0; id < kThreads; ++id)
            pool.emplace_back([&, id] {
                std::mt19937 g(id + 1);
                std::uniform_int_distribution<int> d(33, 126);
                for (int i = 0; i < kChars; ++i) { slot[id] = (char)d(g); bar.arrive_and_wait(); }
            });
        for (auto& t : pool) t.join();
        benchmark::DoNotOptimize(shared);
    }
}
BENCHMARK(BM_Barrier)->Name("Barrier")->Unit(benchmark::kMillisecond)->UseRealTime();

BENCHMARK_MAIN();
