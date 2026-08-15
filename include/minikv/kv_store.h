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

namespace log_format {
enum class Operation : std::uint8_t;
struct RecordLocation;
}  // namespace log_format

enum class SyncPolicy {
    // 只执行流刷新，适合学习和吞吐量基准；不承诺每次写入都已落盘。
    Never,
    // 每次写入后在 Linux 上执行 fsync，以更低吞吐换取更强持久性。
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
    std::uint64_t disk_reads{0};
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
    struct Entry {
        std::uint64_t value_offset{0};
        std::uint32_t value_size{0};
        std::uint32_t checksum{0};
    };

    void ensure_open() const;
    void recover();
    [[nodiscard]] log_format::RecordLocation append_record(log_format::Operation operation,
                                                           const std::string& key,
                                                           const std::string& value);
    [[nodiscard]] std::string read_value_at(const std::string& key, const Entry& entry) const;
    void handle_compaction_artifact();
    void sync_log();
    [[nodiscard]] std::filesystem::path log_path() const;

    Options options_;
    // 一个全局读写锁保持实现清晰：Get 共享，Put/Delete/Compact 独占。
    // 它不是最终高并发方案，高写并发下可进一步改为分片锁。
    mutable std::shared_mutex mutex_;
    // 索引只保存磁盘位置，热点 value 由上层 LRU 缓存持有。
    std::unordered_map<std::string, Entry> index_;
    std::ofstream log_;
    bool opened_{false};
    mutable std::atomic<std::uint64_t> get_count_{0};
    mutable std::atomic<std::uint64_t> disk_read_count_{0};
    Stats stats_;
};

}  // namespace minikv
