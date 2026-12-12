// SPDX-License-Identifier: GPL-3.0-only
#include "module_ui.h"
#ifndef EWAIB_HEADLESS_TEST
#include "core/style.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ewaib {
namespace {
constexpr std::size_t max_products = 32, max_diagnostics = 16, max_history = 120;
constexpr double mib = 1024.0 * 1024.0;
#ifndef EWAIB_HEADLESS_TEST
ImVec4 statusColor(UiStatus status) {
    switch (status) {
    case UiStatus::Verified: return style::theme.green;
    case UiStatus::Receiving: return style::theme.orange;
    case UiStatus::Failed: return style::theme.red;
    default: return ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    }
}
const char* displayStatus(UiStatus status) {
    switch (status) {
    case UiStatus::Receiving: return "Receiving";
    case UiStatus::Verified: return "Completed";
    case UiStatus::Failed: return "Error";
    case UiStatus::Stopped: return "Stopped";
    default: return "Unknown";
    }
}
// Use font-relative breakpoints: Android's DPI and the host's UI scale can both
// change the useful width. No module-wide minimum window size is imposed.
bool narrowLayout() {
    return ImGui::GetContentRegionAvail().x < ImGui::GetFontSize() * 28.0f;
}
void sectionTitle(const char* title) {
    ImGui::Spacing();
    ImGui::TextUnformatted(title);
    ImGui::Separator();
}
class Values {
public:
    explicit Values(const char* id) : stacked_(narrowLayout()) {
        if (stacked_) {
            ImGui::PushID(id);
            ImGui::BeginGroup();
            active_ = true;
        } else {
            active_ = ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp);
            if (active_) {
                ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.3f);
            }
        }
    }
    ~Values() {
        if (!active_) return;
        if (stacked_) { ImGui::EndGroup(); ImGui::PopID(); }
        else ImGui::EndTable();
    }
    explicit operator bool() const { return active_; }
    void cell(const char* label) const {
        if (!stacked_) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
        }
        const float available = ImGui::GetContentRegionAvail().x;
        const float label_width = ImGui::CalcTextSize(label).x;
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", label);
        ImGui::PopStyleColor();
        if (!stacked_) ImGui::TableNextColumn();
        else if (available - label_width > ImGui::GetFontSize() * 12.0f)
            ImGui::SameLine(); // Short values fit on one row; tight rows stack.
    }
    void text(const char* label, const char* value) const {
        cell(label);
        ImGui::TextWrapped("%s", value[0] ? value : "Unavailable");
    }
    void count(const char* label, std::uint64_t value) const {
        cell(label);
        ImGui::TextWrapped("%llu", static_cast<unsigned long long>(value));
    }
    void number(const char* label, const char* format, double value) const {
        char text[96];
        std::snprintf(text, sizeof(text), format, value);
        this->text(label, text);
    }
private:
    bool stacked_, active_;
};
// Increase the entire disclosure hit area, including file names, without
// changing SatDump's global style. Details are submitted only while expanded.
bool wrappedDisclosure(const char* id, const char* label);
bool disclosure(const char* label) {
    return wrappedDisclosure(label, label);
}
void coloredText(UiStatus status, const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, statusColor(status));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}
void progress(std::uint64_t done, std::uint64_t total) {
    if (!total) return;
    const double ratio = std::min(1.0, static_cast<double>(done) / static_cast<double>(total));
    char label[64];
    std::snprintf(label, sizeof(label), "%.1f%%", ratio * 100.0);
    ImGui::ProgressBar(static_cast<float>(ratio), ImVec2(-1, ImGui::GetFrameHeight()), label);
}
void productValues(const ProductSummary& p, bool detailed) {
    {
        Values values("File values");
        if (values) {
            // A full-width wrapped name remains readable even without spaces.
            // Detailed entries already show their name in the disclosure row.
            if (!detailed) values.text("File", p.name.c_str());
            values.cell("Status");
            coloredText(p.status, displayStatus(p.status));
            values.cell("File CRC");
            coloredText(p.crc_valid ? UiStatus::Verified :
                p.status == UiStatus::Failed ? UiStatus::Failed : UiStatus::Unknown,
                p.crc_valid ? "Verified" : p.status == UiStatus::Failed ? "Error" : "Pending");
            char segments[64];
            if (p.expected_segments) std::snprintf(segments, sizeof(segments), "%u / %u", p.segments, p.expected_segments);
            else std::snprintf(segments, sizeof(segments), "%u", p.segments);
            values.text("Segments", segments);
            values.count("Bytes", p.bytes);
            if (detailed) {
                values.count("ID", p.id);
                values.text("Product", p.product.c_str());
                values.text("Source", p.source.c_str());
                values.text("Time", p.timestamp.c_str());
                values.count("Receptions", p.receptions);
                values.text("Integrity", p.integrity ? "Complete" : "Pending");
                if (!p.detail.empty()) values.text("Detail", p.detail.c_str());
            }
        }
    }
    progress(p.segments, p.expected_segments);
}
// CollapsingHeader/TreeNode labels are single-line. Keep a wrapped, full-width
// file name and a persistent toggle keyed by product identity instead of index.
bool wrappedDisclosure(const char* id_label, const char* name) {
    auto* storage = ImGui::GetStateStorage();
    const auto id = ImGui::GetID(id_label);
    bool open = storage->GetBool(id, false);
    ImGui::PushID(id_label);
    const float indent = ImGui::GetFontSize() * 1.5f;
    const float height = std::max(ImGui::GetFrameHeight(),
        ImGui::CalcTextSize(name, nullptr, false,
            std::max(1.0f, ImGui::GetContentRegionAvail().x - indent)).y +
            ImGui::GetFontSize() * 0.9f);
    const auto start = ImGui::GetCursorPos();
    if (ImGui::Selectable("##wrapped-disclosure", open, 0, ImVec2(0, height))) {
        open = !open;
        storage->SetBool(id, open);
    }
    const auto end = ImGui::GetCursorPos();
    if (ImGui::IsItemVisible()) {
        ImGui::SetCursorPos(ImVec2(start.x + ImGui::GetFontSize() * 0.35f,
            start.y + ImGui::GetFontSize() * 0.45f));
        ImGui::TextUnformatted(open ? "-" : "+");
        ImGui::SameLine(start.x + indent);
        ImGui::TextWrapped("%s", name);
        ImGui::SetCursorPos(end);
    }
    ImGui::PopID();
    return open;
}
bool productDisclosure(const ProductSummary& p) {
    return wrappedDisclosure("expanded", p.name.empty() ? "Unnamed file" : p.name.c_str());
}
#endif
}

const char* uiStatusName(UiStatus status) {
    switch (status) {
    case UiStatus::Receiving: return "Receiving / processing";
    case UiStatus::Verified: return "Verified / complete";
    case UiStatus::Failed: return "Failed";
    case UiStatus::Stopped: return "Stopped";
    default: return "Unknown / unavailable";
    }
}

UiState::UiState() { reset(0, false); }
void UiState::reset(int stage, bool streaming, std::uint64_t total_input_bytes,
                    double sample_rate, std::string configuration) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = UiSnapshot{};
    state_.stage = stage;
    state_.streaming = streaming;
    state_.total_input_bytes = total_input_bytes;
    state_.sample_rate = sample_rate;
    state_.configuration = std::move(configuration);
    state_.status = UiStatus::Receiving;
    if (stage >= 0 && stage < 3) state_.stages[stage].status = UiStatus::Receiving;
    started_ = sampled_ = Clock::now();
    sampled_bytes_ = 0;
    finished_ = false;
}
void UiState::setCounters(const UiCounters& counters) {
    update([&](UiSnapshot& s) { s.counters = counters; });
}
void UiState::setStage(int stage, UiStatus status, std::string detail,
                       std::uint64_t done, std::uint64_t total) {
    if (stage < 0 || stage >= 3) return;
    update([&](UiSnapshot& s) { s.stages[stage] = {status, std::move(detail), done, total}; });
}
void UiState::upsertProduct(ProductSummary product) {
    update([&](UiSnapshot& s) {
        const auto found = std::find_if(s.products.begin(), s.products.end(), [&](const ProductSummary& p) {
            return p.id == product.id && p.name == product.name;
        });
        if (found != s.products.end()) *found = std::move(product);
        else {
            if (s.products.size() >= max_products) s.products.erase(s.products.begin());
            s.products.push_back(std::move(product));
        }
    });
}
void UiState::addDiagnostic(std::string text, UiStatus status) {
    if (text.empty()) return;
    update([&](UiSnapshot& s) {
        if (s.diagnostics.size() >= max_diagnostics) s.diagnostics.erase(s.diagnostics.begin());
        s.diagnostics.push_back({status, std::move(text)});
    });
}
void UiState::finish(UiStatus status, std::string detail) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!finished_) finished_at_ = Clock::now();
    finished_ = true;
    state_.status = status;
    state_.detail = std::move(detail);
    if (state_.stage >= 0 && state_.stage < 3 && (status == UiStatus::Failed || status == UiStatus::Stopped)) {
        state_.stages[state_.stage].status = status;
        state_.stages[state_.stage].detail = state_.detail;
    }
}
UiSnapshot UiState::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = finished_ ? finished_at_ : Clock::now();
    state_.elapsed_seconds = std::chrono::duration<double>(now - started_).count();
    if (state_.elapsed_seconds > 0) {
        state_.input_bytes_per_second = state_.counters.input_bytes / state_.elapsed_seconds;
        state_.input_samples_per_second = state_.counters.input_samples / state_.elapsed_seconds;
        state_.realtime_factor = state_.sample_rate > 0
            ? static_cast<double>(state_.processed_samples) / state_.sample_rate / state_.elapsed_seconds : 0;
    }
    const double interval = std::chrono::duration<double>(now - sampled_).count();
    if (interval >= 0.5) {
        const auto bytes = state_.counters.input_bytes;
        const auto delta = bytes >= sampled_bytes_ ? bytes - sampled_bytes_ : 0;
        if (state_.throughput_history.size() >= max_history) state_.throughput_history.erase(state_.throughput_history.begin());
        state_.throughput_history.push_back(static_cast<float>(delta / interval / mib));
        sampled_bytes_ = bytes;
        sampled_ = now;
    }
    return state_;
}

#ifdef EWAIB_HEADLESS_TEST
void drawModuleUI(const UiSnapshot&) {}
#else
void drawModuleUI(const UiSnapshot& s) {
    ImGui::PushID(s.stage);
    ImGui::BeginGroup();
    const auto& c = s.counters;
    const bool input_complete = s.status == UiStatus::Unknown && s.detail.rfind("Input complete", 0) == 0;
    // End of input is not CRC evidence. Keep this state neutral and display
    // independent packet/file validation below.
    coloredText(s.status, input_complete ? "Input complete" : displayStatus(s.status));
    char context[96];
    std::snprintf(context, sizeof(context), "%s input  /  %.1f s", s.streaming ? "Live" : "File", s.elapsed_seconds);
    ImGui::TextWrapped("%s", context);
    if (!s.streaming && s.total_input_bytes) progress(c.input_bytes, s.total_input_bytes);
    if (s.status == UiStatus::Failed || s.status == UiStatus::Stopped)
        coloredText(s.status, s.detail.c_str());

    if (s.stage == 0) {
        sectionTitle("LoRa reception");
        {
            Values values("LoRa values");
            if (values) {
                if (s.sample_rate > 0 && s.elapsed_seconds > 0)
                    values.number("Real-time factor", "%.2fx", s.realtime_factor);
                else values.text("Real-time factor", "Unavailable");
                if (s.streaming) {
                    if (s.live_queue_capacity) values.number("Input backlog", "%.2f s", s.live_backlog_seconds);
                    else values.text("Input backlog", "Unavailable");
                }
                values.cell("Dropped samples");
                char dropped[32];
                std::snprintf(dropped, sizeof(dropped), "%llu", static_cast<unsigned long long>(c.dropped_samples));
                coloredText(c.dropped_samples ? UiStatus::Receiving : UiStatus::Unknown, dropped);
                values.count("Output packets", c.accepted);
                values.count("CRC valid", c.crc_valid_packets);
                if (s.has_snr && std::isfinite(s.last_snr)) values.number("SNR", "%.2f dB", s.last_snr);
                else values.text("SNR", "Unavailable");
                if (s.has_cfo && std::isfinite(s.last_cfo)) values.number("CFO", "%.1f Hz", s.last_cfo);
                else values.text("CFO", "Unavailable");
            }
        }
        if (disclosure("Performance details")) {
            Values values("LoRa details");
            if (values) {
                values.text("Configuration", s.configuration.c_str());
                values.text("FFT backend", s.fft_backend.c_str());
                if (s.elapsed_seconds > 0) values.number("Processing speed", "%.3f Msps", s.processed_samples / s.elapsed_seconds / 1e6);
                else values.text("Processing speed", "Unavailable");
                values.count("Candidates", c.candidates);
                values.count("Duplicates", c.duplicates);
                values.count("Overruns", c.overruns);
                values.count("Workers", s.workers);
                values.count("Queued candidates", s.queued);
                if (s.streaming && s.live_queue_capacity) {
                    char queue[96];
                    std::snprintf(queue, sizeof(queue), "%llu / %llu samples",
                        static_cast<unsigned long long>(s.live_queue_samples),
                        static_cast<unsigned long long>(s.live_queue_capacity));
                    values.text("Input queue", queue);
                }
                if (s.last_input_seconds > 0) {
                    values.number("Last decode", "%.3f s", s.last_decode_seconds);
                    values.number("Input time budget", "%.3f s", s.last_input_seconds);
                }
                values.number("Search time", "%.2f s", s.search_seconds);
                values.number("Decode time", "%.2f s", s.decode_seconds);
                values.number("Processed", "%.3f Msamples", s.processed_samples / 1e6);
                values.number("Input rate", "%.2f MiB/s", s.input_bytes_per_second / mib);
                if (!s.detail.empty()) values.text("Detail", s.detail.c_str());
            }
        }
    } else if (s.stage == 1) {
        sectionTitle("SW validation");
        {
            Values values("SW values");
            if (values) {
                values.count("Input records", c.input_records);
                values.count("Valid", c.accepted);
                values.count("Rejected", c.rejected);
            }
        }
        if (disclosure("SW packet details")) {
            Values values("SW detail values");
            if (values) {
                values.count("Type 1 metadata", c.sw_types[1]);
                values.count("Type 2 data", c.sw_types[2]);
                values.count("Type 3 end", c.sw_types[3]);
                for (std::size_t i = 0; i < c.sw_types.size(); ++i) {
                    if (!c.sw_types[i] || (i >= 1 && i <= 3)) continue;
                    char label[32];
                    std::snprintf(label, sizeof(label), "Type 0x%02X", static_cast<unsigned>(i));
                    values.count(label, c.sw_types[i]);
                }
                if (!s.detail.empty()) values.text("Detail", s.detail.c_str());
            }
        }
    } else if (s.stage == 2) {
        sectionTitle("File assembly");
        {
            Values values("Assembly values");
            if (values) {
                values.count("Records", c.accepted);
                values.count("Rejected", c.rejected);
                values.count("CRC verified files", c.crc_completed_files);
            }
        }
        if (s.products.empty()) ImGui::TextWrapped("Waiting for metadata");
        else {
            ImGui::PushID("Current file");
            productValues(s.products.back(), false);
            ImGui::PopID();
        }
        if (disclosure("Recent files (up to 32)")) {
            const auto first = s.products.size() > max_products ? s.products.size() - max_products : 0;
            for (std::size_t i = s.products.size(); i > first; --i) {
                const auto& product = s.products[i - 1];
                ImGui::PushID(static_cast<int>(product.id));
                ImGui::PushID(product.name.c_str());
                if (productDisclosure(product)) productValues(product, true);
                ImGui::PopID();
                ImGui::PopID();
            }
            if (!s.detail.empty()) ImGui::TextWrapped("%s", s.detail.c_str());
        }
    }
    if (!s.diagnostics.empty() && disclosure("Diagnostics (up to 16)")) {
        for (auto i = s.diagnostics.rbegin(); i != s.diagnostics.rend(); ++i)
            coloredText(i->status, i->text.c_str());
    }
    ImGui::EndGroup();
    ImGui::PopID();
}
#endif
} // namespace ewaib
