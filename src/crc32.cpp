#include "minikv/crc32.h"

#include <array>

namespace minikv {
namespace {

constexpr std::array<std::uint32_t, 256> make_table() {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        std::uint32_t value = i;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value & 1U) != 0U ? (value >> 1U) ^ 0xEDB88320U : value >> 1U;
        }
        table[i] = value;
    }
    return table;
}

constexpr auto kTable = make_table();

}  // namespace

std::uint32_t crc32(const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    std::uint32_t checksum = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < size; ++i) {
        checksum = kTable[(checksum ^ bytes[i]) & 0xFFU] ^ (checksum >> 8U);
    }
    return checksum ^ 0xFFFFFFFFU;
}

}  // namespace minikv

