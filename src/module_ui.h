// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace ewaib {

// These are evidence states, not RF/LoRa lock indications.
enum class UiStatus { Unknown, Receiving, Verified, Failed, Stopped };

struct UiCounters {
    std::uint64_t input_bytes = 0, input_samples = 0, input_records = 0;
    std::uint64_t candidates = 0, crc_valid_packets = 0, duplicates = 0;
    // Capture queue losses; these do not count RF packet CRC failures.
    std::uint64_t dropped_samples = 0, overruns = 0;
    std::uint64_t accepted = 0, rejected = 0, crc_completed_files = 0;
    std::array<std::uint64_t, 256> sw_types{};
};

struct UiStage {
    UiStatus status = UiStatus::Unknown;
    std::string detail;
    std::uint64_t done = 0, total = 0;
};

// Metadata only: never copy Assembler file payloads into UI state.
struct ProductSummary {
    std::uint32_t id = 0;
    std::string name, product, source, timestamp, detail;
    UiStatus status = UiStatus::Unknown;
    std::uint64_t bytes = 0, receptions = 0;
    std::uint32_t segments = 0, expected_segments = 0;
    bool crc_valid = false, integrity = false;
};

struct UiDiagnostic {
    UiStatus status = UiStatus::Unknown;
    std::string text;
};

struct UiSnapshot {
    int stage = 0;
    bool streaming = false;
    UiStatus status = UiStatus::Unknown;
    std::string detail, configuration;
    UiCounters counters;
    std::array<UiStage, 3> stages{};
    std::vector<ProductSummary> products;
    std::vector<UiDiagnostic> diagnostics;
    double sample_rate = 0, elapsed_seconds = 0;
    double input_bytes_per_second = 0, input_samples_per_second = 0;
    double realtime_factor = 0, decode_seconds = 0, search_seconds = 0;
    double last_snr = 0, last_cfo = 0;
    bool has_snr = false, has_cfo = false;
    std::uint64_t total_input_bytes = 0, processed_samples = 0;
    unsigned workers = 0, queued = 0;
    std::uint64_t live_queue_samples = 0, live_queue_capacity = 0;
    double live_backlog_seconds = 0, last_decode_seconds = 0, last_input_seconds = 0;
    std::string fft_backend;
    // Actual sampled interval input throughput in MiB/s; bounded to 120 points.
    std::vector<float> throughput_history;
};

// Processing threads mutate under one mutex. UI and module_stats consume the
// same returned value. Keep update callbacks short; do not call UiState methods
// recursively or perform decode/file I/O while holding this mutex.
class UiState {
public:
    UiState();
    void reset(int stage, bool streaming, std::uint64_t total_input_bytes = 0,
               double sample_rate = 0, std::string configuration = {});
    template<class F> void update(F&& callback) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::forward<F>(callback)(state_);
    }
    void setCounters(const UiCounters& counters);
    void setStage(int stage, UiStatus status, std::string detail = {},
                  std::uint64_t done = 0, std::uint64_t total = 0);
    // Event based upsert by id + name; retains the latest 32 product summaries.
    void upsertProduct(ProductSummary product);
    // Retains the latest 16 diagnostics.
    void addDiagnostic(std::string text, UiStatus status = UiStatus::Unknown);
    void finish(UiStatus status, std::string detail = {});
    UiSnapshot snapshot() const;

private:
    using Clock = std::chrono::steady_clock;
    mutable std::mutex mutex_;
    mutable UiSnapshot state_;
    Clock::time_point started_;
    mutable Clock::time_point sampled_;
    mutable std::uint64_t sampled_bytes_ = 0;
    bool finished_ = false;
    Clock::time_point finished_at_;
};

const char* uiStatusName(UiStatus status);
// UI thread only. Renders content inside the Module's Begin/End window. Call
// snapshot once and use that same value for module_stats and this renderer.
void drawModuleUI(const UiSnapshot& state);

} // namespace ewaib
