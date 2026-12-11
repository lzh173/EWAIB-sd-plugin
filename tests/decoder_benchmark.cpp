// Standalone benchmark; no host/module/CMake dependency.
// g++ -std=c++17 -O3 -DNDEBUG -Ivendor/lora tests/decoder_benchmark.cpp vendor/lora/lora_decoder.cpp -o build/perf/new.exe
// Run: new.exe input.cs8 snapshot.txt [repeats=3] [matrix] [conjugate]
// Compare baseline/new snapshots byte-for-byte. matrix tests every IQ/LDRO mode.
#include "lora_decoder.h"
#include <chrono>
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
    if (argc < 3) throw std::runtime_error("usage: benchmark input.cs8 snapshot.txt [repeats=3] [matrix]");
    std::ifstream input(argv[1], std::ios::binary);
    if (!input) throw std::runtime_error("cannot open input");
    const std::vector<char> bytes((std::istreambuf_iterator<char>(input)), {});
    if (bytes.size() % 2) throw std::runtime_error("odd CS8 length");
    std::vector<std::complex<float>> iq(bytes.size() / 2);
    for (std::size_t i = 0; i < iq.size(); ++i)
        iq[i] = {static_cast<std::int8_t>(bytes[2*i]) / 128.f,
                 static_cast<std::int8_t>(bytes[2*i+1]) / 128.f};
    const bool conjugate = argc > 5 && std::string(argv[5]) == "conjugate";
    if (conjugate) for (auto& sample : iq) sample = std::conj(sample);
    const int repeats = argc > 3 ? std::stoi(argv[3]) : 3;
    if (repeats < 1) throw std::runtime_error("repeats must be positive");
    std::ofstream output(argv[2], std::ios::binary);
    if (!output) throw std::runtime_error("cannot open snapshot");
    const bool matrix = argc > 4 && std::string(argv[4]) == "matrix";
    std::cout << "input=" << argv[1] << " samples=" << iq.size()
              << " fs=2880000 sf=9 bw=812500 repeats=" << repeats << " conjugate=" << conjugate << '\n';
    for (auto im : {lora::IqMode::Both, lora::IqMode::Normal, lora::IqMode::Inverted}) {
        for (auto lm : {lora::LdroMode::Both, lora::LdroMode::Enabled, lora::LdroMode::Disabled, lora::LdroMode::Auto}) {
            if (!matrix && (im != lora::IqMode::Both || lm != lora::LdroMode::Both)) continue;
            lora::Config cfg;
            cfg.iq_mode = im; cfg.ldro_mode = lm;
            std::string expected;
            for (int r = 0; r < repeats; ++r) {
                const auto start = Clock::now();
                const auto candidates = lora::detect_candidates(iq, 2880000, cfg);
                const auto detected = Clock::now();
                std::vector<lora::Packet> packets;
                for (const auto& c : candidates) {
                    auto found = lora::decode_window(iq, 2880000, cfg, &c);
                    packets.insert(packets.end(), found.begin(), found.end());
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
                          << " total_ms=" << std::chrono::duration<double,std::milli>(done-start).count() << '\n';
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
