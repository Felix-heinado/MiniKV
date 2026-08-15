#pragma once

#include "minikv/kv_store.h"
#include "minikv/lru_cache.h"

#include <optional>
#include <string>

namespace minikv {

class CachedKVStore {
public:
    CachedKVStore(Options options, std::size_t cache_capacity)
        : store_(std::move(options)), cache_(cache_capacity) {}

    void open() { store_.open(); }
    void close() { store_.close(); }

    void put(const std::string& key, const std::string& value) {
        // 先写真实存储，成功后再更新缓存，避免缓存出现未持久化的新值。
        store_.put(key, value);
        cache_.put(key, value);
    }

    [[nodiscard]] std::optional<std::string> get(const std::string& key) {
        // Cache-aside：命中直接返回，未命中读取存储并回填缓存。
        if (const auto cached = cache_.get(key)) {
            return cached;
        }
        const auto value = store_.get(key);
        if (value) {
            cache_.put(key, *value);
        }
        return value;
    }

    bool erase(const std::string& key) {
        const bool erased = store_.erase(key);
        if (erased) {
            // 删除成功后必须失效缓存，否则会读到已经删除的旧值。
            cache_.erase(key);
        }
        return erased;
    }

    void compact() { store_.compact(); }
    [[nodiscard]] Stats stats() const { return store_.stats(); }
    [[nodiscard]] std::size_t cache_size() const { return cache_.size(); }

private:
    KVStore store_;
    LRUCache cache_;
};

}  // namespace minikv
