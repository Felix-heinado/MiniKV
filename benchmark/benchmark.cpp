#include "minikv/kv_store.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

double percentile(std::vector<double> values, double quantile) {
    std::sort(values.begin(), values.end());
    const auto index = static_cast<std::size_t>(quantile * static_cast<double>(values.size() - 1));
    return values[index];
}

template <typename Operation>
void run_case(const std::string& name, std::size_t operations, Operation operation) {
    using Clock = std::chrono::steady_clock;
    std::vector<double> latency_us;
    latency_us.reserve(operations);
    const auto total_start = Clock::now();
    for (std::size_t i = 0; i < operations; ++i) {
        const auto start = Clock::now();
        operation(i);
        latency_us.push_back(
            std::chrono::duration<double, std::micro>(Clock::now() - start).count());
    }
    const auto seconds = std::chrono::duration<double>(Clock::now() - total_start).count();
    std::cout << std::fixed << std::setprecision(2) << name
              << " ops=" << operations << " ops_per_sec=" << operations / seconds
              << " p50_us=" << percentile(latency_us, 0.50)
              << " p95_us=" << percentile(latency_us, 0.95)
              << " p99_us=" << percentile(latency_us, 0.99) << '\n';
}

}  // namespace

int main(int argc, char** argv) {
    const std::size_t operations = argc > 1 ? std::stoull(argv[1]) : 10000;
    const auto dir = std::filesystem::temp_directory_path() / "minikv_benchmark";
    std::filesystem::remove_all(dir);
    minikv::KVStore store({dir});
    store.open();
    run_case("sequential_put", operations, [&store](std::size_t i) {
        store.put("key:" + std::to_string(i), std::string(128, 'v'));
    });
    run_case("random_get", operations, [&store, operations](std::size_t i) {
        const auto key = (i * 2654435761ULL) % operations;
        if (!store.get("key:" + std::to_string(key))) {
            throw std::runtime_error("benchmark key not found");
        }
    });
    store.close();
    std::filesystem::remove_all(dir);
}

