#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace minikv::log_format {

enum class Operation : std::uint8_t { Put = 1, Delete = 2 };

constexpr std::size_t kHeaderSize = 17;

struct Header {
    Operation operation{Operation::Put};
    std::uint32_t key_size{0};
    std::uint32_t value_size{0};
    std::uint32_t checksum{0};
};

struct RecordLocation {
    std::uint64_t record_offset{0};
    std::uint64_t value_offset{0};
    std::uint32_t value_size{0};
    std::uint32_t checksum{0};
};

// Fields are encoded explicitly instead of writing Header directly, because a
// C++ struct may contain compiler-dependent padding.
[[nodiscard]] std::vector<char> encode_record(Operation operation, const std::string& key,
                                              const std::string& value);
[[nodiscard]] bool decode_header(const char* bytes, Header& header);
[[nodiscard]] std::uint32_t record_checksum(Operation operation, const std::string& key,
                                            const std::string& value);

}  // namespace minikv::log_format
