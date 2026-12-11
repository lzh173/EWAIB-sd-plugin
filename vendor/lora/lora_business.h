#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace lora {

struct ProductMetadata {
    std::string product;
    std::string source;
    std::string timestamp_bcd;
};

struct GridPreview {
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    std::uint16_t minimum = 0;
    std::uint16_t maximum = 0;
    std::uint8_t bit_depth = 8;
    std::vector<std::uint8_t> rgb;
};

struct CompletedFile {
    std::string name;
    std::vector<std::uint8_t> data;
    std::uint32_t id = 0;
    double first_time = 0.0;
    double last_time = 0.0;
    std::uint16_t segment_count = 0;
    std::uint64_t receptions = 0;
    bool integrity = false;
    bool crc_valid = false;
    std::string status;
    std::optional<ProductMetadata> product;
    std::optional<GridPreview> preview;
};

// Lightweight UI metadata: no payload or preview buffers are retained here.
struct AssemblySummary {
    std::string name;
    std::uint32_t id = 0;
    std::size_t received_segments = 0;
    std::uint16_t expected_segments = 0;
    std::size_t received_bytes = 0;
    std::uint32_t expected_bytes = 0;
    std::string status;
};

struct CompletedFileSummary {
    std::string name;
    std::uint32_t id = 0;
    std::size_t bytes = 0;
    std::uint16_t segment_count = 0;
    std::uint64_t receptions = 0;
    bool integrity = false;
    bool crc_valid = false;
    std::string status;
    std::optional<ProductMetadata> product;
};

struct AssemblerSummary {
    // At most 32 entries each, newest last_time first (newest insertion on ties).
    std::vector<AssemblySummary> in_progress;
    std::vector<CompletedFileSummary> completed;
    std::size_t total_completed = 0;
    std::size_t total_crc_valid = 0;
    std::size_t diagnostic_count = 0;
    std::size_t total_in_progress = 0;
};

class Assembler {
public:
    Assembler();
    ~Assembler();
    Assembler(const Assembler&) = delete;
    Assembler& operator=(const Assembler&) = delete;

    // Accepts one complete SW packet. Invalid packets are ignored and reported.
    void ingest(const std::vector<std::uint8_t>& payload, double time);
    void clear();
    // Discard only the pending prefixed packet after a transport discontinuity.
    void reset_continuity();

    std::vector<CompletedFile> files() const;
    // Copies only metadata under the mutex. Unknown expected counts/bytes are zero.
    AssemblerSummary snapshot_summary() const;
    std::vector<std::string> diagnostics() const;
    void clear_diagnostics();

    // A non-empty directory receives all already completed and future files.
    void set_output_directory(const std::filesystem::path& directory);
    void set_output_directory(const std::string& directory) { set_output_directory(std::filesystem::path(directory)); }
    std::filesystem::path output_directory() const;

    static std::string sanitize_filename(const std::string& name);

private:
    struct Assembly;
    mutable std::mutex mutex_;
    std::vector<Assembly> assemblies_;
    std::vector<CompletedFile> files_;
    std::vector<std::string> diagnostics_;
    std::filesystem::path output_directory_;
    std::optional<std::vector<std::uint8_t>> pending_prefixed_packet_;
    double pending_prefixed_time_ = 0.0;

    void ingest_locked(const std::vector<std::uint8_t>& payload, double time, bool short_prefixed);
    void add_diagnostic_locked(const std::string& note);
    void complete_locked(std::size_t index, double time);
    std::filesystem::path write_file_locked(const CompletedFile& file);
    void write_preview_locked(const CompletedFile& file, const std::filesystem::path& raw_path);
};

} // namespace lora
