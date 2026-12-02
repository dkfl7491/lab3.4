#include <atomic>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <iomanip>
#include <numeric>
#include <mutex>
#include <random>
#include <semaphore>
#include <string>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;

// SpinLock: активное ожидание на atomic_flag 
class SpinLock {
    std::atomic_flag flag = ATOMIC_FLAG_INIT;
public:
    void lock() { while (flag.test_and_set(std::memory_order_acquire)) { } }
    void unlock() { flag.clear(std::memory_order_release); }
};

// SpinWait: спин с постепенной уступкой процессора  
class SpinWaitLock {
    std::atomic<bool> locked{false};
public:
    void lock() {
        int spins = 0;
        while (locked.exchange(true, std::memory_order_acquire)) {
            if (++spins < 50) { /* чистый спин */ }
            else if (spins < 200) std::this_thread::yield();                 
            else std::this_thread::sleep_for(std::chrono::microseconds(50)); 
        }
    }
    void unlock() { locked.store(false, std::memory_order_release); }
};

// Monitor: mutex + condition_variable 
class Monitor {
    std::mutex m;
    std::condition_variable cv;
    bool busy = false;
public:
    void enter() { std::unique_lock<std::mutex> lk(m); cv.wait(lk, [&]{ return !busy; }); busy = true; }
    void exit()  { { std::lock_guard<std::mutex> lk(m); busy = false; } cv.notify_one(); }
};

//  общие данные гонки 
struct Race {
    std::string shared;               
    std::vector<int> finishOrder;     
    std::mutex finishMx;
};

static char randomAscii(std::mt19937& g) {
    std::uniform_int_distribution<int> d(33, 126);   // печатные ASCII-символы
    return static_cast<char>(d(g));
}

// Универсальный запуск гонки: lock/unlock 
struct Result { std::string name; double ms; std::vector<int> order; size_t len; };

Result runRace(const std::string& name, int threads, int chars,
               std::function<void()> lock, std::function<void()> unlock) {
    Race race;
    race.shared.reserve(static_cast<size_t>(threads) * chars);
    std::vector<std::thread> pool;
    auto t0 = Clock::now();
    for (int id = 0; id < threads; ++id) {
        pool.emplace_back([&, id] {
            std::mt19937 gen(std::random_device{}() + id);
            for (int i = 0; i < chars; ++i) {
                char c = randomAscii(gen);
                lock();
                race.shared.push_back(c);            // критическая секция
                unlock();
            }
            std::lock_guard<std::mutex> g(race.finishMx);
            race.finishOrder.push_back(id);          // финиш
        });
    }
    for (auto& t : pool) t.join();
    double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return {name, ms, race.finishOrder, race.shared.size()};
}

// Гонка на Barrier 
Result runBarrierRace(int threads, int chars) {
    std::string shared;
    shared.reserve(static_cast<size_t>(threads) * chars);
    std::vector<char> slot(threads);
    std::vector<int> order;
    std::mutex finishMx;
    auto onPhase = [&]() noexcept { for (int i = 0; i < threads; ++i) shared.push_back(slot[i]); };
    std::barrier bar(threads, onPhase);
    std::vector<std::thread> pool;
    auto t0 = Clock::now();
    for (int id = 0; id < threads; ++id) {
        pool.emplace_back([&, id] {
            std::mt19937 gen(std::random_device{}() + id);
            for (int i = 0; i < chars; ++i) {
                slot[id] = randomAscii(gen);
                bar.arrive_and_wait();               // ждём самого медленного потока
            }
            std::lock_guard<std::mutex> g(finishMx);
            order.push_back(id);
        });
    }
    for (auto& t : pool) t.join();
    double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return {"Barrier", ms, order, shared.size()};
}

// Stopwatch
class Stopwatch {
    Clock::time_point t0;
public:
    void start() { t0 = Clock::now(); }
    double elapsedMs() const { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }
};

struct Stats { double mean, median, stddev, minv, maxv; };

static Stats calc(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    double mean = std::accumulate(v.begin(), v.end(), 0.0) / v.size();
    double var = 0;
    for (double x : v) var += (x - mean) * (x - mean);
    var = v.size() > 1 ? var / (v.size() - 1) : 0;
    double median = v.size() % 2 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2;
    return {mean, median, std::sqrt(var), v.front(), v.back()};
}

using Case = std::pair<std::string, std::function<Result()>>;

int main(int argc, char** argv) {
    int threads = argc > 1 ? std::stoi(argv[1]) : 8;
    int chars   = argc > 2 ? std::stoi(argv[2]) : 100000;
    int warmup  = argc > 3 ? std::stoi(argv[3]) : 3;
    int iters   = argc > 4 ? std::stoi(argv[4]) : 15;
    std::cout << "Потоков: " << threads << ", символов на поток: " << chars << "\n";

    // Каждый случай создаёт свой примитив заново при каждом запуске
    std::vector<Case> cases = {
        {"Mutex", [&] { std::mutex m;
            return runRace("Mutex", threads, chars, [&]{ m.lock(); }, [&]{ m.unlock(); }); }},
        {"Semaphore", [&] { std::counting_semaphore<1> sem(1);   // бинарный семафор
            return runRace("Semaphore", threads, chars, [&]{ sem.acquire(); }, [&]{ sem.release(); }); }},
        {"Barrier", [&] { return runBarrierRace(threads, chars); }},
        {"SpinLock", [&] { SpinLock sl;
            return runRace("SpinLock", threads, chars, [&]{ sl.lock(); }, [&]{ sl.unlock(); }); }},
        {"SpinWait", [&] { SpinWaitLock sw;
            return runRace("SpinWait", threads, chars, [&]{ sw.lock(); }, [&]{ sw.unlock(); }); }},
        {"Monitor", [&] { Monitor mon;
            return runRace("Monitor", threads, chars, [&]{ mon.enter(); }, [&]{ mon.exit(); }); }},
    };

    //  Однократный замер Stopwatch и результаты гонки 
    std::cout << "\n=== 1. Гонка (однократный замер Stopwatch) ===\n";
    std::cout << std::left << std::setw(12) << "Primitive" << std::setw(12) << "Time, ms"
              << std::setw(14) << "Length" << "Finish order (thread ids)\n";
    size_t expected = static_cast<size_t>(threads) * chars;
    for (auto& [name, run] : cases) {
        Stopwatch sw;
        sw.start();
        Result r = run();
        double ms = sw.elapsedMs();
        std::cout << std::setw(12) << name << std::setw(12) << std::fixed << std::setprecision(2) << ms
                  << std::setw(14) << r.len;
        for (int id : r.order) std::cout << id << ' ';
        std::cout << (r.len != expected ? "  !!! потеряны символы (гонка данных)" : "") << "\n";
    }

    // Бенчмарк: прогрев + повторные запуски + статистика 
    std::cout << "\n=== 2. Бенчмарк (прогрев: " << warmup << ", замеров: " << iters << ") ===\n";
    std::vector<std::pair<std::string, Stats>> table;
    for (auto& [name, run] : cases) {
        for (int i = 0; i < warmup; ++i) run();            // прогрев не учитывается
        std::vector<double> samples;
        for (int i = 0; i < iters; ++i) {
            Stopwatch sw; sw.start();
            run();
            samples.push_back(sw.elapsedMs());
        }
        table.push_back({name, calc(samples)});
        std::cout << "  " << name << " - готово\n";
    }
    double best = table[0].second.mean;
    for (auto& [n, st] : table) best = std::min(best, st.mean);
    std::vector<size_t> rank(table.size());
    std::iota(rank.begin(), rank.end(), 0);
    std::sort(rank.begin(), rank.end(), [&](size_t a, size_t b){ return table[a].second.mean < table[b].second.mean; });

    std::cout << "\n" << std::left << std::setw(12) << "Method" << std::right
              << std::setw(11) << "Mean, ms" << std::setw(11) << "StdDev" << std::setw(11) << "Median"
              << std::setw(11) << "Min" << std::setw(11) << "Max" << std::setw(8) << "Ratio" << std::setw(6) << "Rank\n";
    for (size_t i = 0; i < table.size(); ++i) {
        auto& [name, st] = table[i];
        size_t rk = std::find(rank.begin(), rank.end(), i) - rank.begin() + 1;
        std::cout << std::left << std::setw(12) << name << std::right << std::fixed << std::setprecision(3)
                  << std::setw(11) << st.mean << std::setw(11) << st.stddev << std::setw(11) << st.median
                  << std::setw(11) << st.minv << std::setw(11) << st.maxv
                  << std::setw(8) << std::setprecision(2) << st.mean / best << std::setw(6) << rk << "\n";
    }
    std::cout << "\nRatio — во сколько раз медленнее самого быстрого (1.00). Самый быстрый: "
              << table[rank[0]].first << "\n";
}
