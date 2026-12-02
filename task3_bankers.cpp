#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

using Vec = std::vector<int>;

class Banker {
    int n, m;
    Vec available;
    std::vector<Vec> maxNeed, alloc;
    std::mutex mx;
    std::condition_variable cv;

    bool leq(const Vec& a, const Vec& b) const {
        for (int j = 0; j < m; ++j) if (a[j] > b[j]) return false;
        return true;
    }
    Vec need(int i) const { Vec r(m); for (int j = 0; j < m; ++j) r[j] = maxNeed[i][j] - alloc[i][j]; return r; }

    // Проверка безопасности состояния: существует ли последовательность завершения процессов
    bool isSafe(const Vec& avail, const std::vector<Vec>& al) const {
        Vec work = avail;
        std::vector<bool> finish(n, false);
        for (int cnt = 0; cnt < n; ) {
            bool found = false;
            for (int i = 0; i < n; ++i) {
                if (finish[i]) continue;
                Vec nd(m);
                for (int j = 0; j < m; ++j) nd[j] = maxNeed[i][j] - al[i][j];
                if (leq(nd, work)) {
                    for (int j = 0; j < m; ++j) work[j] += al[i][j];
                    finish[i] = true; found = true; ++cnt;
                }
            }
            if (!found) return false;
        }
        return true;
    }

public:
    Banker(Vec avail, std::vector<Vec> mx_) : n((int)mx_.size()), m((int)avail.size()),
        available(std::move(avail)), maxNeed(std::move(mx_)), alloc(n, Vec(m, 0)) {}

    // Запрос ресурсов: блокирует поток, пока выдача не станет безопасной
    void request(int pid, const Vec& req) {
        std::unique_lock<std::mutex> lk(mx);
        cv.wait(lk, [&] {
            if (!leq(req, need(pid))) throw std::runtime_error("процесс превысил заявленный максимум");
            if (!leq(req, available)) return false;
            Vec av = available; auto al = alloc;                  // пробная выдача
            for (int j = 0; j < m; ++j) { av[j] -= req[j]; al[pid][j] += req[j]; }
            return isSafe(av, al);
        });
        for (int j = 0; j < m; ++j) { available[j] -= req[j]; alloc[pid][j] += req[j]; }
        std::cout << "[банкир] P" << pid << " получил " << str(req) << ", свободно " << str(available) << "\n";
    }

    void releaseAll(int pid) {
        { std::lock_guard<std::mutex> lk(mx);
          for (int j = 0; j < m; ++j) { available[j] += alloc[pid][j]; alloc[pid][j] = 0; }
          std::cout << "[банкир] P" << pid << " завершил работу и вернул ресурсы, свободно " << str(available) << "\n"; }
        cv.notify_all();
    }

    Vec maxOf(int pid) const { return maxNeed[pid]; }
    std::string str(const Vec& v) const { std::string s = "("; for (int j = 0; j < m; ++j) s += std::to_string(v[j]) + (j + 1 < m ? "," : ")"); return s; }
};

static int readInt(const std::string& prompt, int lo, int hi) {
    while (true) {
        std::cout << prompt << " [" << lo << ".." << hi << "]: ";
        int v;
        if (std::cin >> v && v >= lo && v <= hi) return v;
        if (!std::cin) { std::cin.clear(); std::cin.ignore(10000, '\n'); }
        std::cout << "Некорректное значение, повторите ввод.\n";
    }
}

int main() {
    Vec total;
    std::vector<Vec> maxNeed;
    std::cout << "Использовать готовый пример (5 процессов, 3 ресурса)? 1 - да, 0 - ввести вручную: ";
    int useExample = 1;
    std::cin >> useExample;
    if (useExample == 1) {
        total = {10, 5, 7};
        maxNeed = {{7,5,3}, {3,2,2}, {9,0,2}, {2,2,2}, {4,3,3}};
    } else {
        int n = readInt("Число процессов", 1, 20);
        int m = readInt("Число типов ресурсов", 1, 10);
        total.assign(m, 0);
        for (int j = 0; j < m; ++j) total[j] = readInt("Всего единиц ресурса #" + std::to_string(j + 1), 0, 1000);
        maxNeed.assign(n, Vec(m, 0));
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < m; ++j)   // максимум процесса не может превышать общее количество ресурса
                maxNeed[i][j] = readInt("Максимум P" + std::to_string(i) + " по ресурсу #" + std::to_string(j + 1), 0, total[j]);
    }
    int n = (int)maxNeed.size();
    std::cout << "\nРесурсов всего: " << Banker(total, maxNeed).str(total) << "\n";
    Banker bank(total, maxNeed);   // изначально всё свободно

    std::vector<std::thread> procs;
    for (int pid = 0; pid < n; ++pid) {
        procs.emplace_back([&, pid] {
            std::mt19937 gen(pid * 17 + 3);
            Vec left = bank.maxOf(pid);
            // запрашиваем ресурсы порциями, пока не наберём максимум
            while (true) {
                Vec req(left.size());
                bool any = false;
                for (size_t j = 0; j < left.size(); ++j) {
                    req[j] = left[j] ? (int)(gen() % left[j]) + 1 : 0;
                    if (req[j]) any = true;
                }
                if (!any) break;
                bank.request(pid, req);
                for (size_t j = 0; j < left.size(); ++j) left[j] -= req[j];
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));   // "полезная работа"
            bank.releaseAll(pid);
        });
    }
    for (auto& t : procs) t.join();
    std::cout << "Все процессы завершились без взаимной блокировки.\n";
}
