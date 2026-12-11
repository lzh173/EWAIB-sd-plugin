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
void sectionTitle(const char* title) {
    ImGui::Button(title, ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), 20 * ui_scale));
}
bool beginValues(const char* id) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp)) return false;
    ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.2f);
    return true;
}
void valueCell(const char* label) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn(); ImGui::TextWrapped("%s", label);
    ImGui::TableNextColumn();
}
void textRow(const char* label, const char* value) {
    valueCell(label); ImGui::TextWrapped("%s", value);
}
void countRow(const char* label, std::uint64_t value) {
    valueCell(label); ImGui::TextWrapped("%llu", static_cast<unsigned long long>(value));
}
void numberRow(const char* label, const char* format, double value) {
    char text[96];
    std::snprintf(text, sizeof(text), format, value);
    textRow(label, text);
}
void progress(std::uint64_t done, std::uint64_t total) {
    if (!total) return;
    const double ratio = std::min(1.0, static_cast<double>(done) / static_cast<double>(total));
    char label[64];
    std::snprintf(label, sizeof(label), "%.1f%%", ratio * 100.0);
    ImGui::ProgressBar(static_cast<float>(ratio), ImVec2(-1, 20 * ui_scale), label);
}
void productValues(const ProductSummary& p, bool detailed) {
    if (beginValues("File values")) {
        textRow("File", p.name.c_str());
        valueCell("Status");
        ImGui::TextColored(statusColor(p.status), "%s", displayStatus(p.status));
        valueCell("CRC");
        ImGui::TextColored(statusColor(p.crc_valid ? UiStatus::Verified :
            p.status == UiStatus::Failed ? UiStatus::Failed : UiStatus::Unknown),
            "%s", p.crc_valid ? "Verified" : p.status == UiStatus::Failed ? "Error" : "Pending");
        char segments[64];
        if (p.expected_segments) std::snprintf(segments, sizeof(segments), "%u / %u", p.segments, p.expected_segments);
        else std::snprintf(segments, sizeof(segments), "%u", p.segments);
        textRow("Segments", segments);
        countRow("Bytes", p.bytes);
        if (detailed) {
            countRow("ID", p.id);
            textRow("Product", p.product.c_str());
            textRow("Source", p.source.c_str());
            textRow("Time", p.timestamp.c_str());
            countRow("Receptions", p.receptions);
            textRow("Integrity", p.integrity ? "Complete" : "Pending");
            if (!p.detail.empty()) textRow("Detail", p.detail.c_str());
        }
        ImGui::EndTable();
    }
    progress(p.segments, p.expected_segments);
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
    const UiStatus status = s.status == UiStatus::Unknown && s.detail.rfind("Input complete", 0) == 0
        ? UiStatus::Verified : s.status;
    sectionTitle("Status");
    if (beginValues("Status values")) {
        valueCell("State");
        ImGui::TextColored(statusColor(status), "%s", displayStatus(status));
        textRow("Input", s.streaming ? "Live" : "File");
        numberRow("Elapsed", "%.1f s", s.elapsed_seconds);
        if (s.stage == 0 && !s.configuration.empty()) textRow("Configuration", s.configuration.c_str());
        ImGui::EndTable();
    }
    ImGui::Spacing();
    sectionTitle("Statistics");
    if (s.stage == 0) {
        if (beginValues("LoRa values")) {
            countRow("Output packets", c.accepted);
            countRow("CRC valid", c.crc_valid_packets);
            if (s.has_snr && std::isfinite(s.last_snr)) numberRow("SNR", "%.2f dB", s.last_snr);
            else textRow("SNR", "Unavailable");
            if (s.has_cfo && std::isfinite(s.last_cfo)) numberRow("CFO", "%.1f Hz", s.last_cfo);
            else textRow("CFO", "Unavailable");
            if (s.elapsed_seconds > 0) numberRow("Processing speed", "%.3f Msps", s.processed_samples / s.elapsed_seconds / 1e6);
            else textRow("Processing speed", "Unavailable");
            if (s.sample_rate > 0) numberRow("Real-time factor", "%.2fx", s.realtime_factor);
            valueCell("Dropped samples");
            ImGui::TextColored(statusColor(c.dropped_samples ? UiStatus::Receiving : UiStatus::Unknown),
                               "%llu", static_cast<unsigned long long>(c.dropped_samples));
            ImGui::EndTable();
        }
        if (ImGui::CollapsingHeader("Packet / performance details")) {
            if (beginValues("LoRa details")) {
                countRow("Candidates", c.candidates);
                countRow("Duplicates", c.duplicates);
                countRow("Overruns", c.overruns);
                countRow("Workers", s.workers);
                countRow("Queued", s.queued);
                numberRow("Search time", "%.2f s", s.search_seconds);
                numberRow("Decode time", "%.2f s", s.decode_seconds);
                numberRow("Processed", "%.3f Msamples", s.processed_samples / 1e6);
                numberRow("Input rate", "%.2f MiB/s", s.input_bytes_per_second / mib);
                if (!s.detail.empty()) textRow("Detail", s.detail.c_str());
                ImGui::EndTable();
            }
        }
    } else if (s.stage == 1) {
        if (beginValues("SW values")) {
            countRow("Input records", c.input_records);
            countRow("Valid", c.accepted);
            countRow("Rejected", c.rejected);
            countRow("Type 1 metadata", c.sw_types[1]);
            countRow("Type 2 data", c.sw_types[2]);
            countRow("Type 3 end", c.sw_types[3]);
            ImGui::EndTable();
        }
        if (ImGui::CollapsingHeader("SW details")) {
            if (beginValues("SW detail values")) {
                for (std::size_t i = 0; i < c.sw_types.size(); ++i) {
                    if (!c.sw_types[i] || (i >= 1 && i <= 3)) continue;
                    char label[32];
                    std::snprintf(label, sizeof(label), "Type 0x%02X", static_cast<unsigned>(i));
                    countRow(label, c.sw_types[i]);
                }
                if (!s.detail.empty()) textRow("Detail", s.detail.c_str());
                ImGui::EndTable();
            }
        }
    } else if (s.stage == 2) {
        if (beginValues("Assembly values")) {
            countRow("Records", c.accepted);
            countRow("CRC verified files", c.crc_completed_files);
            ImGui::EndTable();
        }
        ImGui::Spacing();
        sectionTitle("Files");
        if (s.products.empty()) ImGui::TextDisabled("Waiting for metadata");
        else {
            ImGui::PushID("Current file");
            productValues(s.products.back(), false);
            ImGui::PopID();
        }
        if (ImGui::CollapsingHeader("File details (latest 32)")) {
            const auto first = s.products.size() > max_products ? s.products.size() - max_products : 0;
            for (std::size_t i = first; i < s.products.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::TreeNode("File", "%s", s.products[i].name.c_str())) {
                    productValues(s.products[i], true);
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
            if (!s.detail.empty()) ImGui::TextWrapped("%s", s.detail.c_str());
        }
    }
    if (!s.diagnostics.empty() && ImGui::CollapsingHeader("Diagnostics (latest 16)")) {
        for (const auto& d : s.diagnostics) {
            ImGui::PushStyleColor(ImGuiCol_Text, statusColor(d.status));
            ImGui::TextWrapped("%s", d.text.c_str());
            ImGui::PopStyleColor();
        }
    }
    if (!s.streaming && s.total_input_bytes) {
        ImGui::Spacing();
        progress(c.input_bytes, s.total_input_bytes);
    }
    ImGui::EndGroup();
    ImGui::PopID();
}
#endif
} // namespace ewaib
