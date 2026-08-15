#include "minikv/kv_store.h"

#include "minikv/log_format.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

namespace minikv {
namespace {

std::filesystem::path compact_path(const Options& options) {
    return options.directory / "minikv.compact";
}

std::filesystem::path backup_path(const Options& options) {
    return options.directory / "minikv.backup";
}

}  // namespace

KVStore::KVStore(Options options) : options_(std::move(options)) {}

KVStore::~KVStore() {
    try {
        close();
    } catch (...) {
    }
}

std::filesystem::path KVStore::log_path() const { return options_.directory / "minikv.log"; }

void KVStore::open() {
    std::unique_lock lock(mutex_);
    if (opened_) {
        return;
    }
    std::filesystem::create_directories(options_.directory);
    handle_compaction_artifact();
    recover();
    log_.open(log_path(), std::ios::binary | std::ios::app);
    if (!log_) {
        throw std::runtime_error("failed to open MiniKV log");
    }
    opened_ = true;
}

void KVStore::close() {
    std::unique_lock lock(mutex_);
    if (!opened_) {
        return;
    }
    log_.flush();
    log_.close();
    opened_ = false;
}

void KVStore::ensure_open() const {
    if (!opened_) {
        throw std::logic_error("MiniKV store is not open");
    }
}

void KVStore::put(const std::string& key, const std::string& value) {
    std::unique_lock lock(mutex_);
    ensure_open();
    if (key.empty() || key.size() > options_.max_key_bytes ||
        value.size() > options_.max_value_bytes) {
        throw std::invalid_argument("key or value exceeds configured limits");
    }

    // The index changes only after the complete record reaches the log stream.
    const auto location = append_record(log_format::Operation::Put, key, value);
    index_[key] = Entry{location.value_offset, location.value_size, location.checksum};
    ++stats_.puts;
    stats_.live_keys = index_.size();
}

std::optional<std::string> KVStore::get(const std::string& key) const {
    std::shared_lock lock(mutex_);
    ensure_open();
    ++get_count_;
    const auto found = index_.find(key);
    if (found == index_.end()) {
        return std::nullopt;
    }
    return read_value_at(key, found->second);
}

bool KVStore::erase(const std::string& key) {
    std::unique_lock lock(mutex_);
    ensure_open();
    const auto found = index_.find(key);
    if (found == index_.end()) {
        return false;
    }

    // The tombstone prevents an older Put record from reappearing after restart.
    static_cast<void>(append_record(log_format::Operation::Delete, key, {}));
    index_.erase(found);
    ++stats_.deletes;
    stats_.live_keys = index_.size();
    return true;
}

log_format::RecordLocation KVStore::append_record(log_format::Operation operation,
                                                   const std::string& key,
                                                   const std::string& value) {
    const auto record = log_format::encode_record(operation, key, value);
    const auto record_offset = stats_.log_bytes;
    log_.write(record.data(), static_cast<std::streamsize>(record.size()));
    if (!log_) {
        throw std::runtime_error("failed to append MiniKV record");
    }
    log_.flush();
    if (options_.sync_policy == SyncPolicy::Always) {
        sync_log();
    }
    stats_.log_bytes += record.size();

    return {record_offset, record_offset + log_format::kHeaderSize + key.size(),
            static_cast<std::uint32_t>(value.size()),
            log_format::record_checksum(operation, key, value)};
}

std::string KVStore::read_value_at(const std::string& key, const Entry& entry) const {
    std::ifstream input(log_path(), std::ios::binary);
    if (!input) {
        throw std::runtime_error("failed to open MiniKV log for reading");
    }
    input.seekg(static_cast<std::streamoff>(entry.value_offset));
    std::string value(entry.value_size, '\0');
    input.read(value.data(), static_cast<std::streamsize>(value.size()));
    if (!input || log_format::record_checksum(log_format::Operation::Put, key, value) !=
                      entry.checksum) {
        throw std::runtime_error("failed to read a valid value from MiniKV log");
    }
    ++disk_read_count_;
    return value;
}

void KVStore::sync_log() {
#ifdef __linux__
    const int descriptor = ::open(log_path().c_str(), O_WRONLY);
    if (descriptor < 0) {
        throw std::runtime_error("failed to open log for fsync");
    }
    const int result = ::fsync(descriptor);
    ::close(descriptor);
    if (result != 0) {
        throw std::runtime_error("fsync failed");
    }
#endif
}

void KVStore::handle_compaction_artifact() {
    const auto active = log_path();
    const auto temporary = compact_path(options_);
    const auto backup = backup_path(options_);

    if (!std::filesystem::exists(active) && std::filesystem::exists(backup)) {
        std::filesystem::rename(backup, active);
    }
    // 主日志和备份都不存在时，完整的 compact 文件是唯一可恢复副本。
    if (!std::filesystem::exists(active) && std::filesystem::exists(temporary)) {
        std::filesystem::rename(temporary, active);
    }
    if (std::filesystem::exists(active)) {
        std::filesystem::remove(temporary);
        std::filesystem::remove(backup);
    }
}

void KVStore::recover() {
    index_.clear();
    stats_ = {};
    get_count_ = 0;
    disk_read_count_ = 0;
    const auto path = log_path();
    if (!std::filesystem::exists(path)) {
        return;
    }

    const auto file_size = std::filesystem::file_size(path);
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("failed to read MiniKV log");
    }

    std::uint64_t valid_bytes = 0;
    while (valid_bytes + log_format::kHeaderSize <= file_size) {
        std::array<char, log_format::kHeaderSize> bytes{};
        input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));

        log_format::Header header;
        if (input.gcount() != static_cast<std::streamsize>(bytes.size()) ||
            !log_format::decode_header(bytes.data(), header) || header.key_size == 0 ||
            header.key_size > options_.max_key_bytes ||
            header.value_size > options_.max_value_bytes) {
            break;
        }

        const auto payload_size =
            static_cast<std::uint64_t>(header.key_size) + header.value_size;
        if (valid_bytes + log_format::kHeaderSize + payload_size > file_size) {
            break;
        }

        std::string key(header.key_size, '\0');
        std::string value(header.value_size, '\0');
        input.read(key.data(), static_cast<std::streamsize>(key.size()));
        input.read(value.data(), static_cast<std::streamsize>(value.size()));
        if (!input || log_format::record_checksum(header.operation, key, value) !=
                          header.checksum) {
            break;
        }

        if (header.operation == log_format::Operation::Put) {
            const auto value_offset = valid_bytes + log_format::kHeaderSize + header.key_size;
            index_[key] = Entry{value_offset, header.value_size, header.checksum};
        } else {
            index_.erase(key);
        }
        ++stats_.recovered_records;
        valid_bytes += log_format::kHeaderSize + payload_size;
    }

    input.close();
    if (valid_bytes != file_size) {
        stats_.truncated_bytes = file_size - valid_bytes;
        std::filesystem::resize_file(path, valid_bytes);
    }
    stats_.live_keys = index_.size();
    stats_.log_bytes = valid_bytes;
}

void KVStore::compact() {
    std::unique_lock lock(mutex_);
    ensure_open();

    const auto temporary = compact_path(options_);
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("failed to create compacted log");
    }

    std::unordered_map<std::string, Entry> compacted_index;
    std::uint64_t compacted_bytes = 0;
    for (const auto& [key, entry] : index_) {
        const auto value = read_value_at(key, entry);
        const auto record = log_format::encode_record(log_format::Operation::Put, key, value);
        output.write(record.data(), static_cast<std::streamsize>(record.size()));
        if (!output) {
            throw std::runtime_error("failed to write compacted log");
        }
        compacted_index[key] =
            Entry{compacted_bytes + log_format::kHeaderSize + key.size(), entry.value_size,
                  log_format::record_checksum(log_format::Operation::Put, key, value)};
        compacted_bytes += record.size();
    }
    output.flush();
    output.close();

    const auto active = log_path();
    const auto backup = backup_path(options_);
    log_.close();
    try {
        std::filesystem::remove(backup);
        std::filesystem::rename(active, backup);
        std::filesystem::rename(temporary, active);
        std::filesystem::remove(backup);
    } catch (...) {
        if (!std::filesystem::exists(active) && std::filesystem::exists(backup)) {
            std::filesystem::rename(backup, active);
        }
        log_.open(active, std::ios::binary | std::ios::app);
        throw;
    }

    log_.open(active, std::ios::binary | std::ios::app);
    if (!log_) {
        throw std::runtime_error("failed to reopen compacted log");
    }
    index_ = std::move(compacted_index);
    stats_.log_bytes = compacted_bytes;
}

Stats KVStore::stats() const {
    std::shared_lock lock(mutex_);
    Stats result = stats_;
    result.gets = get_count_.load();
    result.disk_reads = disk_read_count_.load();
    result.live_keys = index_.size();
    return result;
}

}  // namespace minikv
