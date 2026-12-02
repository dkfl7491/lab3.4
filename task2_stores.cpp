#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct Store {
    std::string city;
    std::string street;
    int house;
    int id;
};

using Clock = std::chrono::steady_clock;
// улица -> (город -> позиции магазинов в массиве)
using Index = std::unordered_map<std::string, std::unordered_map<std::string, std::vector<size_t>>>;
using Result = std::map<std::string, std::vector<size_t>>;   // улица -> отсортированные позиции магазинов

//  алгоритм 
static void indexRange(const std::vector<Store>& d, size_t from, size_t to, Index& out) {
    for (size_t i = from; i < to; ++i) out[d[i].street][d[i].city].push_back(i);
}

static void mergeInto(Index& dst, Index&& src) {
    for (auto& [street, cities] : src)
        for (auto& [city, pos] : cities) {
            auto& v = dst[street][city];
            v.insert(v.end(), pos.begin(), pos.end());
        }
}

static Result collect(const Index& idx) {
    Result res;
    for (auto& [street, cities] : idx) {
        if (cities.size() < 2) continue;
        auto& v = res[street];
        for (auto& [city, pos] : cities) v.insert(v.end(), pos.begin(), pos.end());
        std::sort(v.begin(), v.end());
    }
    return res;
}

static Result solveSequential(const std::vector<Store>& d) {
    Index idx;
    indexRange(d, 0, d.size(), idx);
    return collect(idx);
}

static Result solveParallel(const std::vector<Store>& d, int threads) {
    std::vector<Index> parts(threads);
    std::vector<std::thread> pool;
    size_t chunk = (d.size() + threads - 1) / threads;
    for (int t = 0; t < threads; ++t) {
        size_t from = std::min(d.size(), t * chunk), to = std::min(d.size(), from + chunk);
        pool.emplace_back(indexRange, std::cref(d), from, to, std::ref(parts[t]));  // у каждого потока свой индекс -> без блокировок
    }
    for (auto& th : pool) th.join();
    Index total = std::move(parts[0]);
    for (int t = 1; t < threads; ++t) mergeInto(total, std::move(parts[t]));
    return collect(total);
}

//  ввод данных 
static std::string ask(const std::string& prompt, const std::string& def) {
    std::cout << prompt << " [" << def << "]: ";
    std::string line;
    std::getline(std::cin, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    return line.empty() ? def : line;
}

static int askInt(const std::string& prompt, int def) {
    while (true) {
        try {
            int v = std::stoi(ask(prompt, std::to_string(def)));
            if (v > 0) return v;
        } catch (...) {}
        std::cout << "Нужно положительное целое число.\n";
    }
}

static bool parseStore(const std::string& line, Store& s) {
    std::vector<std::string> p;
    std::stringstream ss(line);
    std::string item;
    while (std::getline(ss, item, ';')) p.push_back(item);
    if (p.size() != 4) return false;
    try { s = {p[0], p[1], std::stoi(p[2]), std::stoi(p[3])}; } catch (...) { return false; }
    return !s.city.empty() && !s.street.empty();
}

static std::vector<Store> generate(size_t n, int cityCount, int streetCount) {
    std::vector<std::string> cities, streets;
    for (int i = 1; i <= cityCount; ++i) cities.push_back("City-" + std::to_string(i));
    for (int i = 1; i <= streetCount; ++i) streets.push_back("Street-" + std::to_string(i));
    std::mt19937 gen(42);
    std::vector<Store> d(n);
    for (size_t i = 0; i < n; ++i)
        d[i] = {cities[gen() % cities.size()], streets[gen() % streets.size()], int(gen() % 200 + 1), int(i + 1)};
    return d;
}

static std::vector<Store> readFile(const std::string& path) {
    std::ifstream f(path);
    std::vector<Store> d;
    std::string line;
    size_t lineNo = 0;
    while (std::getline(f, line)) {
        ++lineNo;
        if (line.empty() || line == "\r") continue;
        Store s;
        if (parseStore(line, s)) d.push_back(s);
        else std::cout << "Строка " << lineNo << " пропущена (ожидается город;улица;дом;id)\n";
    }
    return d;
}

static std::vector<Store> readManual() {
    int n = askInt("Сколько магазинов ввести", 3);
    std::cout << "Вводите строки в формате: населённый пункт;улица;дом;идентификатор\n";
    std::vector<Store> d;
    while ((int)d.size() < n) {
        std::cout << (d.size() + 1) << "> ";
        std::string line;
        if (!std::getline(std::cin, line)) break;
        Store s;
        if (parseStore(line, s)) d.push_back(s);
        else std::cout << "Неверный формат, повторите.\n";
    }
    return d;
}

// вывод
static void printResult(std::ostream& os, const Result& r, const std::vector<Store>& d, size_t maxStreets) {
    size_t shown = 0;
    for (auto& [street, pos] : r) {
        if (shown++ == maxStreets) { os << "... (остальное см. в файле result_task2.txt)\n"; break; }
        os << "Улица " << street << ":\n";
        for (size_t p : pos)
            os << "    id=" << d[p].id << ", " << d[p].city << ", " << street << ", д. " << d[p].house << "\n";
    }
}

int main() {
    std::cout << "Источник данных: 1 - случайная генерация, 2 - из файла, 3 - ввод вручную\n";
    int mode = askInt("Выбор", 1);
    std::vector<Store> data;
    if (mode == 2) data = readFile(ask("Путь к файлу", "stores.txt"));
    else if (mode == 3) data = readManual();
    else {
        size_t n = askInt("Размер массива данных", 1000000);
        int cityCount = askInt("Количество населённых пунктов", 6);
        int streetCount = askInt("Количество разных названий улиц", (int)std::max<size_t>(10, n / 4));
        data = generate(n, cityCount, streetCount);
    }
    if (data.empty()) { std::cout << "Нет данных для обработки.\n"; return 0; }
    int threads = askInt("Количество параллельных потоков", (int)std::max(2u, std::thread::hardware_concurrency()));

    auto t0 = Clock::now();
    Result r1 = solveSequential(data);
    double seq = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

    t0 = Clock::now();
    Result r2 = solveParallel(data, threads);
    double par = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

    std::cout << "\nМагазинов: " << data.size() << ", потоков: " << threads << "\n";
    std::cout << "Время без многопоточности: " << seq << " мс\n";
    std::cout << "Время с многопоточностью:  " << par << " мс\n";
    std::cout << "Результаты совпадают: " << (r1 == r2 ? "да" : "НЕТ") << "\n";
    size_t total = 0;
    for (auto& [s, v] : r2) total += v.size();
    std::cout << "Улиц, встречающихся в разных населённых пунктах: " << r2.size()
              << ", магазинов на них: " << total << "\n\n";

    std::ofstream out("result_task2.txt");
    printResult(out, r2, data, r2.size());          // полный результат — в файл
    printResult(std::cout, r2, data, 20);           // на экран — первые 20 улиц
}
