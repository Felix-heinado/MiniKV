#include "minikv/cached_kv_store.h"
#include "minikv/kv_store.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

struct Config {
    std::size_t operations{10000};
    std::size_t keys{1000};
    std::size_t threads{1};
    std::size_t value_size{100};
    std::size_t cache_capacity{256};
    int read_ratio{80};
    bool cache{false};
    minikv::SyncPolicy sync_policy{minikv::SyncPolicy::Never};
    std::string scenario{"workload"};
};

std::string option_value(const std::string& argument, const std::string& name) {
    const auto prefix = "--" + name + "=";
    return argument.rfind(prefix, 0) == 0 ? argument.substr(prefix.size()) : std::string{};
}

Config parse_config(int argc, char** argv) {
    Config config;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (const auto value = option_value(argument, "operations"); !value.empty()) {
            config.operations = std::stoull(value);
        } else if (const auto value = option_value(argument, "keys"); !value.empty()) {
            config.keys = std::stoull(value);
        } else if (const auto value = option_value(argument, "threads"); !value.empty()) {
            config.threads = std::stoull(value);
        } else if (const auto value = option_value(argument, "value-size"); !value.empty()) {
            config.value_size = std::stoull(value);
        } else if (const auto value = option_value(argument, "read-ratio"); !value.empty()) {
            config.read_ratio = std::stoi(value);
        } else if (const auto value = option_value(argument, "cache-capacity"); !value.empty()) {
            config.cache_capacity = std::stoull(value);
        } else if (const auto value = option_value(argument, "cache"); !value.empty()) {
            if (value != "on" && value != "off") {
                throw std::invalid_argument("cache must be on or off");
            }
            config.cache = value == "on";
        } else if (const auto value = option_value(argument, "sync"); !value.empty()) {
            if (value != "never" && value != "always") {
                throw std::invalid_argument("sync must be never or always");
            }
            config.sync_policy =
                value == "always" ? minikv::SyncPolicy::Always : minikv::SyncPolicy::Never;
        } else if (const auto value = option_value(argument, "scenario"); !value.empty()) {
            config.scenario = value;
        } else {
            throw std::invalid_argument("unknown argument: " + argument);
        }
    }
    if (config.operations == 0 || config.keys == 0 || config.threads == 0 ||
        config.read_ratio < 0 || config.read_ratio > 100) {
        throw std::invalid_argument("operations, keys and threads must be positive; read ratio is 0..100");
    }
    return config;
}

double percentile(std::vector<double> values, double quantile) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const auto index = static_cast<std::size_t>(quantile * static_cast<double>(values.size() - 1));
    return values[index];
}

std::filesystem::path benchmark_dir() {
    return std::filesystem::temp_directory_path() / "minikv_benchmark";
}

minikv::Options store_options(const Config& config) {
    minikv::Options options{benchmark_dir()};
    options.sync_policy = config.sync_policy;
    return options;
}

void prepare_data(const Config& config) {
    std::filesystem::remove_all(benchmark_dir());
    minikv::KVStore store(store_options(config));
    store.open();
    const std::string value(config.value_size, 'v');
    for (std::size_t i = 0; i < config.keys; ++i) {
        store.put("key:" + std::to_string(i), value);
    }
}

template <typename Store>
void print_workload_stats(const Config& config, const Store& store,
                          const std::vector<double>& latencies, std::uint64_t errors,
                          double seconds) {
    const auto stats = store.stats();
    const auto completed = config.operations - errors;
    std::cout << std::fixed << std::setprecision(2) << "scenario=workload"
              << " operations=" << config.operations << " completed=" << completed
              << " errors=" << errors << " threads=" << config.threads
              << " read_ratio=" << config.read_ratio << " value_bytes=" << config.value_size
              << " sync="
              << (config.sync_policy == minikv::SyncPolicy::Always ? "always" : "never")
              << " cache=" << (config.cache ? "on" : "off")
              << " ops_per_sec=" << completed / seconds
              << " p50_us=" << percentile(latencies, 0.50)
              << " p95_us=" << percentile(latencies, 0.95)
              << " p99_us=" << percentile(latencies, 0.99)
              << " disk_reads=" << stats.disk_reads << " log_bytes=" << stats.log_bytes;
}

template <typename Store>
void run_workload_with_store(const Config& config, Store& store) {
    std::vector<std::vector<double>> thread_latencies(config.threads);
    std::atomic<std::uint64_t> errors{0};
    const std::string value(config.value_size, 'w');
    const auto total_start = Clock::now();
    std::vector<std::thread> workers;
    for (std::size_t worker = 0; worker < config.threads; ++worker) {
        workers.emplace_back([&, worker] {
            auto& latencies = thread_latencies[worker];
            const auto begin = config.operations * worker / config.threads;
            const auto end = config.operations * (worker + 1) / config.threads;
            latencies.reserve(end - begin);
            for (std::size_t operation = begin; operation < end; ++operation) {
                const auto start = Clock::now();
                try {
                    const auto key_number = (operation * 2654435761ULL) % config.keys;
                    const auto key = "key:" + std::to_string(key_number);
                    if (static_cast<int>((operation * 37U) % 100U) < config.read_ratio) {
                        if (!store.get(key)) {
                            ++errors;
                        }
                    } else {
                        store.put(key, value);
                    }
                } catch (...) {
                    ++errors;
                }
                latencies.push_back(
                    std::chrono::duration<double, std::micro>(Clock::now() - start).count());
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    const auto seconds = std::chrono::duration<double>(Clock::now() - total_start).count();
    std::vector<double> latencies;
    latencies.reserve(config.operations);
    for (auto& values : thread_latencies) {
        latencies.insert(latencies.end(), values.begin(), values.end());
    }
    print_workload_stats(config, store, latencies, errors.load(), seconds);
}

void run_workload(const Config& config) {
    prepare_data(config);
    if (config.cache) {
        minikv::CachedKVStore store(store_options(config), config.cache_capacity);
        store.open();
        run_workload_with_store(config, store);
        const auto cache = store.cache_stats();
        const auto requests = cache.hits + cache.misses;
        const auto hit_rate = requests == 0 ? 0.0 : 100.0 * cache.hits / requests;
        std::cout << " cache_hits=" << cache.hits << " cache_misses=" << cache.misses
                  << " cache_evictions=" << cache.evictions << " cache_hit_rate=" << hit_rate
                  << '\n';
        store.close();
    } else {
        minikv::KVStore store(store_options(config));
        store.open();
        run_workload_with_store(config, store);
        std::cout << '\n';
        store.close();
    }
    std::filesystem::remove_all(benchmark_dir());
}

void run_recovery(const Config& config) {
    prepare_data(config);
    const auto start = Clock::now();
    minikv::KVStore store(store_options(config));
    store.open();
    const auto recovery_ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    const auto stats = store.stats();
    std::cout << std::fixed << std::setprecision(2) << "scenario=recovery keys=" << config.keys
              << " value_bytes=" << config.value_size << " recovered_records="
              << stats.recovered_records << " recovery_ms=" << recovery_ms
              << " log_bytes=" << stats.log_bytes << '\n';
    store.close();
    std::filesystem::remove_all(benchmark_dir());
}

void run_compaction(const Config& config) {
    std::filesystem::remove_all(benchmark_dir());
    minikv::KVStore store(store_options(config));
    store.open();
    const std::string value(config.value_size, 'v');
    for (std::size_t i = 0; i < config.operations; ++i) {
        store.put("key:" + std::to_string(i % config.keys), value);
    }
    const auto before = store.stats().log_bytes;
    const auto start = Clock::now();
    store.compact();
    const auto compact_ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    const auto after = store.stats().log_bytes;
    const auto live_keys = store.stats().live_keys;
    std::cout << std::fixed << std::setprecision(2) << "scenario=compaction operations="
              << config.operations << " live_keys=" << live_keys << " value_bytes="
              << config.value_size << " before_bytes=" << before << " after_bytes=" << after
              << " reclaimed_percent=" << (before == 0 ? 0.0 : 100.0 * (before - after) / before)
              << " compaction_ms=" << compact_ms << '\n';
    store.close();
    std::filesystem::remove_all(benchmark_dir());
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const auto config = parse_config(argc, argv);
        if (config.scenario == "workload") {
            run_workload(config);
        } else if (config.scenario == "recovery") {
            run_recovery(config);
        } else if (config.scenario == "compaction") {
            run_compaction(config);
        } else {
            throw std::invalid_argument("scenario must be workload, recovery or compaction");
        }
    } catch (const std::exception& error) {
        std::cerr << "benchmark error: " << error.what() << '\n';
        return 1;
    }
}
