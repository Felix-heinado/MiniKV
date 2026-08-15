#pragma once

#include "minikv/kv_store.h"
#include "minikv/lru_cache.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>

namespace minikv {

struct CacheStats {
    std::uint64_t hits{0};
    std::uint64_t misses{0};
    std::uint64_t evictions{0};
};

class CachedKVStore {
public:
    CachedKVStore(Options options, std::size_t cache_capacity)
        : store_(std::move(options)), cache_(cache_capacity) {}

    void open() {
        std::unique_lock lock(operation_mutex_);
        store_.open();
    }
    void close() {
        std::unique_lock lock(operation_mutex_);
        store_.close();
    }

    void put(const std::string& key, const std::string& value) {
        std::unique_lock lock(operation_mutex_);
        // 先写真实存储，成功后再更新缓存，避免缓存出现未持久化的新值。
        store_.put(key, value);
        cache_.put(key, value);
    }

    [[nodiscard]] std::optional<std::string> get(const std::string& key) {
        std::shared_lock lock(operation_mutex_);
        // Cache-aside：命中直接返回，未命中读取存储并回填缓存。
        if (const auto cached = cache_.get(key)) {
            ++cache_hits_;
            return cached;
        }
        ++cache_misses_;
        const auto value = store_.get(key);
        if (value) {
            cache_.put(key, *value);
        }
        return value;
    }

    bool erase(const std::string& key) {
        std::unique_lock lock(operation_mutex_);
        const bool erased = store_.erase(key);
        if (erased) {
            // 删除成功后必须失效缓存，否则会读到已经删除的旧值。
            cache_.erase(key);
        }
        return erased;
    }

    void compact() {
        std::unique_lock lock(operation_mutex_);
        store_.compact();
    }
    [[nodiscard]] Stats stats() const {
        std::shared_lock lock(operation_mutex_);
        return store_.stats();
    }
    [[nodiscard]] CacheStats cache_stats() const {
        return {cache_hits_.load(), cache_misses_.load(), cache_.evictions()};
    }
    [[nodiscard]] std::size_t cache_size() const { return cache_.size(); }

private:
    // 保护“底层存储 + 缓存”复合操作，避免并发 Delete 后仍返回旧缓存。
    mutable std::shared_mutex operation_mutex_;
    KVStore store_;
    LRUCache cache_;
    std::atomic<std::uint64_t> cache_hits_{0};
    std::atomic<std::uint64_t> cache_misses_{0};
};

}  // namespace minikv
