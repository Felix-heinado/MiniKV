#include "minikv/log_format.h"

#include "minikv/crc32.h"

#include <algorithm>
#include <array>

namespace minikv::log_format {
namespace {

constexpr std::array<char, 4> kMagic{'M', 'K', 'V', '1'};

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

}  // namespace

std::uint32_t record_checksum(Operation operation, const std::string& key,
                              const std::string& value) {
    std::vector<char> payload;
    payload.reserve(1U + key.size() + value.size());
    payload.push_back(static_cast<char>(operation));
    payload.insert(payload.end(), key.begin(), key.end());
    payload.insert(payload.end(), value.begin(), value.end());
    return crc32(payload.data(), payload.size());
}

std::vector<char> encode_record(Operation operation, const std::string& key,
                                const std::string& value) {
    std::vector<char> record;
    record.reserve(kHeaderSize + key.size() + value.size());
    record.insert(record.end(), kMagic.begin(), kMagic.end());
    record.push_back(static_cast<char>(operation));
    append_u32(record, static_cast<std::uint32_t>(key.size()));
    append_u32(record, static_cast<std::uint32_t>(value.size()));
    append_u32(record, record_checksum(operation, key, value));
    record.insert(record.end(), key.begin(), key.end());
    record.insert(record.end(), value.begin(), value.end());
    return record;
}

bool decode_header(const char* bytes, Header& header) {
    if (!std::equal(kMagic.begin(), kMagic.end(), bytes)) {
        return false;
    }
    const auto operation = static_cast<std::uint8_t>(bytes[4]);
    if (operation != static_cast<std::uint8_t>(Operation::Put) &&
        operation != static_cast<std::uint8_t>(Operation::Delete)) {
        return false;
    }
    header.operation = static_cast<Operation>(operation);
    header.key_size = read_u32(bytes + 5);
    header.value_size = read_u32(bytes + 9);
    header.checksum = read_u32(bytes + 13);
    return true;
}

}  // namespace minikv::log_format
