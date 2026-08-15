#include "minikv/kv_store.h"

#include "minikv/crc32.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <vector>

#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

namespace minikv {
namespace {

constexpr std::array<char, 4> kMagic{'M', 'K', 'V', '1'};
// magic(4) + operation(1) + key_size(4) + value_size(4) + crc32(4)
constexpr std::size_t kHeaderSize = 17;

void append_u32(std::vector<char>& output, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        output.push_back(static_cast<char>((value >> shift) & 0xFFU));
    }
}

std::uint32_t read_u32(const char* input) {
    std::uint32_t value = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        value |= static_cast<std::uint32_t>(static_cast<unsigned char>(input[shift / 8])) << shift;
    }
    return value;
}

std::vector<char> record_payload(std::uint8_t operation, const std::string& key,
                                 const std::string& value) {
    std::vector<char> payload;
    payload.reserve(1U + key.size() + value.size());
    payload.push_back(static_cast<char>(operation));
    payload.insert(payload.end(), key.begin(), key.end());
    payload.insert(payload.end(), value.begin(), value.end());
    return payload;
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
    // 必须先回放旧日志重建索引，再以追加模式打开日志。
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
    if (key.empty() || key.size() > options_.max_key_bytes || value.size() > options_.max_value_bytes) {
        throw std::invalid_argument("key or value exceeds configured limits");
    }
    // 先持久化、后更新内存；如果写日志失败，内存不会暴露无法恢复的新值。
    append_record(Operation::Put, key, value);
    index_[key] = Entry{value};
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
    return found->second.value;
}

bool KVStore::erase(const std::string& key) {
    std::unique_lock lock(mutex_);
    ensure_open();
    const auto found = index_.find(key);
    if (found == index_.end()) {
        return false;
    }
    // Tombstone 让“删除”也能在重启回放时重现。
    append_record(Operation::Delete, key, {});
    index_.erase(found);
    ++stats_.deletes;
    stats_.live_keys = index_.size();
    return true;
}

void KVStore::append_record(Operation operation, const std::string& key, const std::string& value) {
    const auto payload = record_payload(static_cast<std::uint8_t>(operation), key, value);
    const auto checksum = crc32(payload.data(), payload.size());

    std::vector<char> record;
    record.reserve(kHeaderSize + key.size() + value.size());
    record.insert(record.end(), kMagic.begin(), kMagic.end());
    record.push_back(static_cast<char>(operation));
    append_u32(record, static_cast<std::uint32_t>(key.size()));
    append_u32(record, static_cast<std::uint32_t>(value.size()));
    append_u32(record, checksum);
    record.insert(record.end(), key.begin(), key.end());
    record.insert(record.end(), value.begin(), value.end());

    log_.write(record.data(), static_cast<std::streamsize>(record.size()));
    if (!log_) {
        throw std::runtime_error("failed to append MiniKV record");
    }
    // flush 只把 C++ 流缓冲交给操作系统；Always 模式再调用 fsync 请求落盘。
    log_.flush();
    if (options_.sync_policy == SyncPolicy::Always) {
        sync_log();
    }
    stats_.log_bytes += record.size();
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

void KVStore::recover() {
    index_.clear();
    stats_ = {};
    get_count_ = 0;
    const auto path = log_path();
    if (!std::filesystem::exists(path)) {
        return;
    }

    const auto file_size = std::filesystem::file_size(path);
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("failed to read MiniKV log");
    }

    // valid_bytes 始终指向最后一条完整且 CRC 正确的记录末尾。
    // 一旦发现非法记录，余下部分按损坏尾部处理并截断。
    std::uint64_t valid_bytes = 0;
    while (valid_bytes + kHeaderSize <= file_size) {
        std::array<char, kHeaderSize> header{};
        input.read(header.data(), static_cast<std::streamsize>(header.size()));
        if (input.gcount() != static_cast<std::streamsize>(header.size()) ||
            !std::equal(kMagic.begin(), kMagic.end(), header.begin())) {
            break;
        }

        const auto operation = static_cast<std::uint8_t>(header[4]);
        const auto key_size = read_u32(header.data() + 5);
        const auto value_size = read_u32(header.data() + 9);
        const auto expected_crc = read_u32(header.data() + 13);
        if (key_size == 0 || key_size > options_.max_key_bytes ||
            value_size > options_.max_value_bytes ||
            (operation != static_cast<std::uint8_t>(Operation::Put) &&
             operation != static_cast<std::uint8_t>(Operation::Delete))) {
            break;
        }

        const auto payload_size = static_cast<std::uint64_t>(key_size) + value_size;
        if (valid_bytes + kHeaderSize + payload_size > file_size) {
            break;
        }

        std::string key(key_size, '\0');
        std::string value(value_size, '\0');
        input.read(key.data(), static_cast<std::streamsize>(key.size()));
        input.read(value.data(), static_cast<std::streamsize>(value.size()));
        if (!input) {
            break;
        }

        const auto payload = record_payload(operation, key, value);
        if (crc32(payload.data(), payload.size()) != expected_crc) {
            break;
        }

        // 顺序回放天然实现“最后一次写入生效”。
        if (operation == static_cast<std::uint8_t>(Operation::Put)) {
            index_[key] = Entry{value};
        } else {
            index_.erase(key);
        }
        ++stats_.recovered_records;
        valid_bytes += kHeaderSize + payload_size;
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
    const auto temporary = options_.directory / "minikv.compact";
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("failed to create compacted log");
    }
    // 内存索引只保留当前存活值，因此重写它即可丢弃旧版本和删除标记。
    for (const auto& [key, entry] : index_) {
        const auto payload = record_payload(static_cast<std::uint8_t>(Operation::Put), key, entry.value);
        std::vector<char> record;
        record.insert(record.end(), kMagic.begin(), kMagic.end());
        record.push_back(static_cast<char>(Operation::Put));
        append_u32(record, static_cast<std::uint32_t>(key.size()));
        append_u32(record, static_cast<std::uint32_t>(entry.value.size()));
        append_u32(record, crc32(payload.data(), payload.size()));
        record.insert(record.end(), key.begin(), key.end());
        record.insert(record.end(), entry.value.begin(), entry.value.end());
        output.write(record.data(), static_cast<std::streamsize>(record.size()));
    }
    output.flush();
    output.close();
    // 临时文件完整写好后才替换主日志，避免直接原地修改有效日志。
    log_.close();
    std::filesystem::rename(temporary, log_path());
    log_.open(log_path(), std::ios::binary | std::ios::app);
    stats_.log_bytes = std::filesystem::file_size(log_path());
}

Stats KVStore::stats() const {
    std::shared_lock lock(mutex_);
    Stats result = stats_;
    result.gets = get_count_.load();
    result.live_keys = index_.size();
    return result;
}

}  // namespace minikv
