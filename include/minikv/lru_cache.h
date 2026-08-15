#pragma once

#include <cstddef>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace minikv {

class LRUCache {
public:
    explicit LRUCache(std::size_t capacity) : capacity_(capacity) {}

    void put(std::string key, std::string value) {
        std::lock_guard lock(mutex_);
        const auto found = index_.find(key);
        if (found != index_.end()) {
            found->second->second = std::move(value);
            entries_.splice(entries_.begin(), entries_, found->second);
            return;
        }
        entries_.emplace_front(std::move(key), std::move(value));
        index_[entries_.front().first] = entries_.begin();
        if (index_.size() > capacity_) {
            index_.erase(entries_.back().first);
            entries_.pop_back();
        }
    }

    [[nodiscard]] std::optional<std::string> get(const std::string& key) {
        std::lock_guard lock(mutex_);
        const auto found = index_.find(key);
        if (found == index_.end()) {
            return std::nullopt;
        }
        entries_.splice(entries_.begin(), entries_, found->second);
        return found->second->second;
    }

    void erase(const std::string& key) {
        std::lock_guard lock(mutex_);
        const auto found = index_.find(key);
        if (found == index_.end()) {
            return;
        }
        entries_.erase(found->second);
        index_.erase(found);
    }

    [[nodiscard]] std::size_t size() const {
        std::lock_guard lock(mutex_);
        return index_.size();
    }

private:
    using EntryList = std::list<std::pair<std::string, std::string>>;
    std::size_t capacity_;
    mutable std::mutex mutex_;
    EntryList entries_;
    std::unordered_map<std::string, EntryList::iterator> index_;
};

}  // namespace minikv

