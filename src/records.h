// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace ewaib {
constexpr std::size_t header_size = 32;
constexpr std::size_t max_payload = 1024;
enum class Kind : std::uint8_t { End = 0, LoRa = 1, SW = 2, Gap = 3 };
// Timestamp is nanoseconds from configured start_timestamp (Unix seconds),
// or capture-relative when AbsoluteTime is absent. No wall-clock guessing.
enum Flags : std::uint16_t { CrcKnown = 1, CrcValid = 2, AbsoluteTime = 4, Prefixed = 8 };
struct Record {
    Kind kind = Kind::LoRa;
    std::uint16_t flags = 0;
    std::uint64_t timestamp_ns = 0;
    std::uint64_t sample_offset = 0;
    std::vector<std::uint8_t> payload;
};
std::vector<std::uint8_t> encode(const Record& record);
// Exact reader returns number read; zero means EOF. Partial headers/bodies throw.
using Read = std::function<std::size_t(std::uint8_t*, std::size_t)>;
bool read_record(const Read& read, Record& record);
// Structural decoding only; preserves capture-prefix semantics for Assembler.
// CRC bytes remain exactly as delivered by the upstream LoRa core.
bool decode_sw(const Record& input, Record& output);
}
