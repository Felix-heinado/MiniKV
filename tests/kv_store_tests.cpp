#include "minikv/cached_kv_store.h"
#include "minikv/kv_store.h"
#include "minikv/lru_cache.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::filesystem::path fresh_dir(const std::string& name) {
    const auto path = std::filesystem::temp_directory_path() /
                      ("minikv_" + name + "_" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(path);
    return path;
}

void test_crud_and_overwrite() {
    const auto dir = fresh_dir("crud");
    minikv::KVStore store({dir});
    store.open();
    store.put("user:1", "alice");
    require(store.get("user:1") == "alice", "put/get failed");
    store.put("user:1", "bob");
    require(store.get("user:1") == "bob", "overwrite failed");
    require(store.erase("user:1"), "delete failed");
    require(!store.get("user:1"), "deleted key still exists");
    store.close();
    std::filesystem::remove_all(dir);
}

void test_restart_recovery() {
    const auto dir = fresh_dir("recovery");
    {
        minikv::KVStore store({dir});
        store.open();
        store.put("a", "1");
        store.put("b", "2");
        store.put("a", "3");
        require(store.erase("b"), "delete before recovery failed");
    }
    {
        minikv::KVStore store({dir});
        store.open();
        require(store.get("a") == "3", "latest value was not recovered");
        require(!store.get("b"), "deleted key was recovered");
        require(store.stats().recovered_records == 4, "unexpected recovery count");
    }
    std::filesystem::remove_all(dir);
}

void test_offset_index_reads_value_from_log() {
    const auto dir = fresh_dir("offset");
    minikv::KVStore store({dir});
    store.open();
    store.put("large", std::string(4096, 'x'));
    require(store.stats().disk_reads == 0, "put unexpectedly read value from disk");
    require(store.get("large") == std::string(4096, 'x'), "offset read returned wrong value");
    require(store.stats().disk_reads == 1, "get did not read value from log");
    store.close();
    std::filesystem::remove_all(dir);
}

void test_partial_tail_recovery() {
    const auto dir = fresh_dir("partial");
    {
        minikv::KVStore store({dir});
        store.open();
        store.put("safe", "record");
    }
    const auto log = dir / "minikv.log";
    const auto valid_size = std::filesystem::file_size(log);
    {
        std::ofstream output(log, std::ios::binary | std::ios::app);
        output.write("MKV1garbage", 11);
    }
    {
        minikv::KVStore store({dir});
        store.open();
        require(store.get("safe") == "record", "valid record was lost");
        require(store.stats().truncated_bytes == 11, "partial tail was not reported");
    }
    require(std::filesystem::file_size(log) == valid_size, "partial tail was not truncated");
    std::filesystem::remove_all(dir);
}

void test_crc_corruption_recovery() {
    const auto dir = fresh_dir("crc");
    {
        minikv::KVStore store({dir});
        store.open();
        store.put("safe", "first");
        store.put("damaged", "second");
    }
    const auto log = dir / "minikv.log";
    const auto original_size = std::filesystem::file_size(log);
    {
        std::fstream file(log, std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(-1, std::ios::end);
        const char corrupt = 'X';
        file.write(&corrupt, 1);
    }
    {
        minikv::KVStore store({dir});
        store.open();
        require(store.get("safe") == "first", "valid record before corruption was lost");
        require(!store.get("damaged"), "CRC-corrupted record was accepted");
        require(store.stats().truncated_bytes > 0, "CRC corruption was not reported");
    }
    require(std::filesystem::file_size(log) < original_size, "corrupted suffix was not truncated");
    std::filesystem::remove_all(dir);
}

void test_online_corruption_is_not_returned() {
    const auto dir = fresh_dir("online_crc");
    minikv::KVStore store({dir});
    store.open();
    store.put("key", "value");
    {
        std::fstream file(dir / "minikv.log", std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(-1, std::ios::end);
        file.put('X');
    }
    bool detected = false;
    try {
        static_cast<void>(store.get("key"));
    } catch (const std::runtime_error&) {
        detected = true;
    }
    require(detected, "online CRC corruption returned an invalid value");
    store.close();
    std::filesystem::remove_all(dir);
}

void test_validation_and_closed_state() {
    const auto dir = fresh_dir("validation");
    minikv::Options options{dir};
    options.max_key_bytes = 4;
    options.max_value_bytes = 5;
    minikv::KVStore store(options);

    bool closed_error = false;
    try {
        static_cast<void>(store.get("a"));
    } catch (const std::logic_error&) {
        closed_error = true;
    }
    require(closed_error, "operation on a closed store did not fail");

    store.open();
    const std::vector<std::pair<std::string, std::string>> invalid_inputs{
        {"", "v"}, {"12345", "v"}, {"k", "123456"}};
    for (const auto& [key, value] : invalid_inputs) {
        bool invalid = false;
        try {
            store.put(key, value);
        } catch (const std::invalid_argument&) {
            invalid = true;
        }
        require(invalid, "invalid key/value length was accepted");
    }
    store.close();
    std::filesystem::remove_all(dir);
}

void test_compaction() {
    const auto dir = fresh_dir("compact");
    minikv::KVStore store({dir});
    store.open();
    for (int i = 0; i < 100; ++i) {
        store.put("key", std::to_string(i));
    }
    const auto before = store.stats().log_bytes;
    store.compact();
    require(store.get("key") == "99", "compaction changed latest value");
    require(store.stats().log_bytes < before, "compaction did not shrink log");
    store.close();
    {
        minikv::KVStore recovered({dir});
        recovered.open();
        require(recovered.get("key") == "99", "compacted log did not recover latest value");
        require(recovered.stats().live_keys == 1, "compacted log recovered unexpected keys");
    }
    std::filesystem::remove_all(dir);
}

void test_orphan_compaction_file_recovery() {
    const auto dir = fresh_dir("compact_artifact");
    {
        minikv::KVStore store({dir});
        store.open();
        store.put("survivor", "value");
    }
    std::filesystem::rename(dir / "minikv.log", dir / "minikv.compact");
    {
        minikv::KVStore recovered({dir});
        recovered.open();
        require(recovered.get("survivor") == "value",
                "orphan compaction file was not recovered");
    }
    require(std::filesystem::exists(dir / "minikv.log"), "active log was not restored");
    require(!std::filesystem::exists(dir / "minikv.compact"),
            "compaction artifact was not consumed");
    std::filesystem::remove_all(dir);
}

void test_concurrent_access() {
    const auto dir = fresh_dir("concurrent");
    minikv::KVStore store({dir});
    store.open();
    std::vector<std::thread> writers;
    for (int worker = 0; worker < 4; ++worker) {
        writers.emplace_back([&store, worker] {
            for (int i = 0; i < 100; ++i) {
                store.put("k" + std::to_string(worker) + ":" + std::to_string(i),
                          std::to_string(i));
            }
        });
    }
    for (auto& writer : writers) {
        writer.join();
    }
    require(store.stats().live_keys == 400, "concurrent writes lost keys");
    std::atomic<int> hits{0};
    std::vector<std::thread> readers;
    for (int worker = 0; worker < 4; ++worker) {
        readers.emplace_back([&store, &hits, worker] {
            for (int i = 0; i < 100; ++i) {
                if (store.get("k" + std::to_string(worker) + ":" + std::to_string(i))) {
                    ++hits;
                }
            }
        });
    }
    for (auto& reader : readers) {
        reader.join();
    }
    require(hits == 400, "concurrent reads missed keys");
    store.close();
    std::filesystem::remove_all(dir);
}

void test_lru_cache() {
    minikv::LRUCache cache(2);
    cache.put("a", "1");
    cache.put("b", "2");
    require(cache.get("a") == "1", "LRU get failed");
    cache.put("c", "3");
    require(!cache.get("b"), "least recently used entry was not evicted");
    require(cache.get("a") == "1" && cache.get("c") == "3", "LRU retained wrong entries");
}

void test_cached_store_invalidation() {
    const auto dir = fresh_dir("cached");
    minikv::CachedKVStore store({dir}, 2);
    store.open();
    store.put("a", "1");
    require(store.get("a") == "1", "cached store read failed");
    require(store.cache_stats().hits == 1, "put value was not served from cache");
    require(store.stats().disk_reads == 0, "cache hit unexpectedly accessed disk");
    require(store.erase("a"), "cached store delete failed");
    require(!store.get("a"), "deleted value remained in cache");
    store.close();
    std::filesystem::remove_all(dir);
}

void test_cache_miss_reads_disk_once() {
    const auto dir = fresh_dir("cache_miss");
    {
        minikv::KVStore writer({dir});
        writer.open();
        writer.put("a", "value");
    }
    minikv::CachedKVStore store({dir}, 2);
    store.open();
    require(store.get("a") == "value", "cache miss failed to load value");
    require(store.get("a") == "value", "cache refill failed");
    require(store.cache_stats().misses == 1 && store.cache_stats().hits == 1,
            "unexpected cache hit/miss counts");
    require(store.stats().disk_reads == 1, "cache did not avoid the second disk read");
    store.close();
    std::filesystem::remove_all(dir);
}

void test_cached_store_concurrent_delete_does_not_leave_stale_value() {
    const auto dir = fresh_dir("cache_concurrent_delete");
    minikv::CachedKVStore store({dir}, 2);
    store.open();
    store.put("key", "value");
    std::atomic<bool> start{false};
    std::thread reader([&] {
        while (!start.load()) {
        }
        for (int i = 0; i < 100; ++i) {
            static_cast<void>(store.get("key"));
        }
    });
    std::thread deleter([&] {
        start = true;
        static_cast<void>(store.erase("key"));
    });
    reader.join();
    deleter.join();
    require(!store.get("key"), "concurrent delete left a stale cached value");
    store.close();
    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, void (*)()>> tests{
        {"crud_and_overwrite", test_crud_and_overwrite},
        {"restart_recovery", test_restart_recovery},
        {"offset_index_reads_value_from_log", test_offset_index_reads_value_from_log},
        {"partial_tail_recovery", test_partial_tail_recovery},
        {"crc_corruption_recovery", test_crc_corruption_recovery},
        {"online_corruption_is_not_returned", test_online_corruption_is_not_returned},
        {"validation_and_closed_state", test_validation_and_closed_state},
        {"compaction", test_compaction},
        {"orphan_compaction_file_recovery", test_orphan_compaction_file_recovery},
        {"concurrent_access", test_concurrent_access},
        {"lru_cache", test_lru_cache},
        {"cached_store_invalidation", test_cached_store_invalidation},
        {"cache_miss_reads_disk_once", test_cache_miss_reads_disk_once},
        {"cached_store_concurrent_delete_does_not_leave_stale_value",
         test_cached_store_concurrent_delete_does_not_leave_stale_value},
    };
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[PASS] " << name << '\n';
        } catch (const std::exception& error) {
            std::cerr << "[FAIL] " << name << ": " << error.what() << '\n';
            return 1;
        }
    }
    std::cout << tests.size() << " tests passed\n";
}
