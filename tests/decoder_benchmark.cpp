// Standalone benchmark; no host/module/CMake dependency.
// g++ -std=c++17 -O3 -DNDEBUG -Ivendor/lora tests/decoder_benchmark.cpp vendor/lora/lora_decoder.cpp -o build/perf/new.exe
// Run: new.exe input.cs8 snapshot.txt [repeats=3] [matrix] [conjugate] [fs=2880000] [workers=1]
// Options after repeats may appear in any order. No input resampling is performed:
// fs must describe the recording, not a desired processing rate.
// Compare baseline/new snapshots byte-for-byte. matrix tests every IQ/LDRO mode.
// For an old decoder lacking fft_backend_name(), compile this benchmark with
// -DEWAIB_BENCH_LEGACY_BACKEND; backend then explicitly reports legacy-unreported.
#include "lora_decoder.h"
#include "../src/decode_executor.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>

using Clock = std::chrono::steady_clock;
static std::uint64_t hash(const std::vector<std::uint8_t>& data) {
    std::uint64_t h = 14695981039346656037ull;
    for (auto b : data) { h ^= b; h *= 1099511628211ull; }
    return h;
}
static std::string snapshot(const std::vector<lora::Candidate>& candidates,
                            const std::vector<lora::Packet>& packets) {
    std::ostringstream s;
    s << std::hexfloat;
    for (const auto& c : candidates)
        s << "candidate " << c.sample_offset << ' ' << c.run_symbols << ' '
          << c.inverted << ' ' << c.peak_bin << ' ' << c.sharpness << '\n';
    for (const auto& p : packets) {
        s << "packet " << p.sample_offset << ' ' << p.timing_offset_symbols << ' '
          << p.header_offset_symbols << ' ' << p.cfo_hz << ' ' << p.preamble_bin << ' '
          << p.coding_rate << ' ' << p.payload_crc << ' ' << p.snr_db << ' '
          << p.inverted << ' ' << p.ldro << ' ' << p.payload.size() << ' ' << hash(p.payload) << '\n';
        for (auto b : p.payload) s << std::hex << std::setw(2) << std::setfill('0') << unsigned(b);
        s << std::dec << '\n';
    }
    return s.str();
}
int main(int argc, char** argv) { try {
    if (argc < 3) throw std::runtime_error("usage: benchmark input.cs8 snapshot.txt [repeats=3] [matrix] [conjugate] [fs=2880000] [workers=1]");
    int repeats = 3, workers = 1;
    double fs = 2880000;
    bool matrix = false, conjugate = false, have_repeats = false;
    for (int i = 3; i < argc; ++i) {
        const std::string arg(argv[i]);
        std::size_t consumed = 0;
        if (arg == "matrix") matrix = true;
        else if (arg == "conjugate") conjugate = true;
        else if (arg.compare(0, 3, "fs=") == 0) {
            fs = std::stod(arg.substr(3), &consumed);
            if (consumed != arg.size() - 3) throw std::runtime_error("invalid fs option");
        } else if (arg.compare(0, 8, "workers=") == 0) {
            workers = std::stoi(arg.substr(8), &consumed);
            if (consumed != arg.size() - 8) throw std::runtime_error("invalid workers option");
        } else if (!have_repeats && i == 3 && !arg.empty() && arg.find_first_not_of("0123456789") == std::string::npos) {
            repeats = std::stoi(arg);
            have_repeats = true;
        } else throw std::runtime_error("unknown benchmark option: " + arg);
    }
    if (repeats < 1) throw std::runtime_error("repeats must be positive");
    if (workers < 1 || workers > 16) throw std::runtime_error("workers must be 1..16");
    if (!std::isfinite(fs) || fs < 812500 || fs > 20000000)
        throw std::runtime_error("fs must be finite and between BW812500 and 20Msps");
    std::ifstream input(argv[1], std::ios::binary);
    if (!input) throw std::runtime_error("cannot open input");
    const std::vector<char> bytes((std::istreambuf_iterator<char>(input)), {});
    if (bytes.size() % 2) throw std::runtime_error("odd CS8 length");
    std::vector<std::complex<float>> iq(bytes.size() / 2);
    for (std::size_t i = 0; i < iq.size(); ++i)
        iq[i] = {static_cast<std::int8_t>(bytes[2*i]) / 128.f,
                 static_cast<std::int8_t>(bytes[2*i+1]) / 128.f};
    if (conjugate) for (auto& sample : iq) sample = std::conj(sample);
    std::ofstream output(argv[2], std::ios::binary);
    if (!output) throw std::runtime_error("cannot open snapshot");
    // Persistent workers preserve warmed per-thread decoder caches across repeats.
    ewaib::DecodeExecutor executor(workers > 1 ? workers : 0);
#ifdef EWAIB_BENCH_LEGACY_BACKEND
    const char* backend = "legacy-unreported";
#else
    const char* backend = lora::fft_backend_name();
#endif
    std::cout << "input=" << argv[1] << " samples=" << iq.size()
              << " fs=" << std::setprecision(17) << fs << " sf=9 bw=812500 repeats=" << repeats
              << " conjugate=" << conjugate << " workers=" << workers << " fft_backend=" << backend << '\n';
    for (auto im : {lora::IqMode::Both, lora::IqMode::Normal, lora::IqMode::Inverted}) {
        for (auto lm : {lora::LdroMode::Both, lora::LdroMode::Enabled, lora::LdroMode::Disabled, lora::LdroMode::Auto}) {
            if (!matrix && (im != lora::IqMode::Both || lm != lora::LdroMode::Both)) continue;
            lora::Config cfg;
            cfg.iq_mode = im; cfg.ldro_mode = lm;
            std::string expected;
            for (int r = 0; r < repeats; ++r) {
                const auto start = Clock::now();
                const auto candidates = lora::detect_candidates(iq, fs, cfg);
                const auto detected = Clock::now();
                std::vector<lora::Packet> packets;
                if (workers == 1) {
                    for (const auto& c : candidates) {
                        auto found = lora::decode_window(iq, fs, cfg, &c);
                        packets.insert(packets.end(), std::make_move_iterator(found.begin()),
                                       std::make_move_iterator(found.end()));
                    }
                } else {
                    // A bounded number of persistent tasks dynamically claim candidates;
                    // results remain in candidate order, independent of completion order.
                    std::vector<std::vector<lora::Packet>> decoded(candidates.size());
                    std::atomic<std::size_t> next{0};
                    std::vector<std::future<void>> pending;
                    pending.reserve(workers);
                    std::exception_ptr error;
                    try {
                        for (int worker = 0; worker < workers && worker < static_cast<int>(candidates.size()); ++worker) {
                            pending.push_back(executor.submit([&] {
                                for (;;) {
                                    const auto index = next.fetch_add(1);
                                    if (index >= candidates.size()) return;
                                    decoded[index] = lora::decode_window(iq, fs, cfg, &candidates[index]);
                                }
                            }));
                        }
                    } catch (...) { error = std::current_exception(); }
                    // Also drain on submission or worker exceptions before borrowed IQ,
                    // candidates, and result storage can leave scope.
                    for (auto& job : pending) {
                        try { job.get(); }
                        catch (...) { if (!error) error = std::current_exception(); }
                    }
                    if (error) std::rethrow_exception(error);
                    for (auto& found : decoded)
                        packets.insert(packets.end(), std::make_move_iterator(found.begin()),
                                       std::make_move_iterator(found.end()));
                }
                const auto done = Clock::now();
                const auto result = snapshot(candidates, packets);
                if (r && result != expected) throw std::runtime_error("repeat changed exact results");
                if (!r) {
                    expected = result;
                    output << "IQ=" << int(im) << " LDRO=" << int(lm) << '\n' << result;
                }
                std::cout << "IQ=" << int(im) << " LDRO=" << int(lm) << " run=" << r
                          << " candidates=" << candidates.size() << " packets=" << packets.size()
                          << " detect_ms=" << std::chrono::duration<double,std::milli>(detected-start).count()
                          << " decode_ms=" << std::chrono::duration<double,std::milli>(done-detected).count()
                          << " total_ms=" << std::chrono::duration<double,std::milli>(done-start).count()
                          << " realtime_factor=" << (std::chrono::duration<double>(done-start).count() > 0
                              ? (iq.size() / fs) / std::chrono::duration<double>(done-start).count() : 0)
                          << '\n';
                if (!r) for (const auto& p : packets)
                    std::cout << "offset=" << p.sample_offset << " hash=" << hash(p.payload)
                              << " bytes=" << p.payload.size() << " inverted=" << p.inverted
                              << " ldro=" << p.ldro << '\n';
            }
        }
    }
    if (!output) throw std::runtime_error("snapshot write failed");
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; } }
