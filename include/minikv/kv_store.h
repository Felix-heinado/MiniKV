#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <atomic>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace minikv {

enum class SyncPolicy {
    Never,
    Always,
};

struct Options {
    std::filesystem::path directory{"data"};
    SyncPolicy sync_policy{SyncPolicy::Never};
    std::uint32_t max_key_bytes{64U * 1024U};
    std::uint32_t max_value_bytes{16U * 1024U * 1024U};
};

struct Stats {
    std::uint64_t puts{0};
    std::uint64_t gets{0};
    std::uint64_t deletes{0};
    std::uint64_t recovered_records{0};
    std::uint64_t truncated_bytes{0};
    std::uint64_t live_keys{0};
    std::uint64_t log_bytes{0};
};

class KVStore {
public:
    explicit KVStore(Options options = {});
    ~KVStore();

    KVStore(const KVStore&) = delete;
    KVStore& operator=(const KVStore&) = delete;

    void open();
    void close();
    void put(const std::string& key, const std::string& value);
    [[nodiscard]] std::optional<std::string> get(const std::string& key) const;
    [[nodiscard]] bool erase(const std::string& key);
    void compact();
    [[nodiscard]] Stats stats() const;

private:
    enum class Operation : std::uint8_t { Put = 1, Delete = 2 };

    struct Entry {
        std::string value;
    };

    void ensure_open() const;
    void recover();
    void append_record(Operation operation, const std::string& key, const std::string& value);
    void sync_log();
    [[nodiscard]] std::filesystem::path log_path() const;

    Options options_;
    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, Entry> index_;
    std::ofstream log_;
    bool opened_{false};
    mutable std::atomic<std::uint64_t> get_count_{0};
    Stats stats_;
};

}  // namespace minikv
