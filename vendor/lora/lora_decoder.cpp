#include "lora_decoder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#ifdef LORA_HAS_FFTW
#include <fftw3.h>
#endif

namespace lora {
namespace {
constexpr double pi = 3.14159265358979323846;
using cf = std::complex<float>;

void validate(double fs, const Config& cfg) {
    if (cfg.sf < 7 || cfg.sf > 12 || !std::isfinite(fs) || !std::isfinite(cfg.bandwidth_hz) ||
        !std::isfinite(cfg.cfo_hz) || !std::isfinite(cfg.timing_search_symbols) ||
        fs < cfg.bandwidth_hz || cfg.bandwidth_hz <= 0 || cfg.timing_search_symbols < 0 ||
        cfg.timing_search_symbols > 8)
        throw std::invalid_argument("LoRa requires SF7..12, fs >= BW, and finite configuration");
}

int wrap(int x, int mod) { x %= mod; return x < 0 ? x + mod : x; }

#ifdef LORA_HAS_FFTW
// FFTW's planner state is global. Plan creation and destruction must not overlap.
std::mutex& fftw_planner_mutex() {
    static auto* mutex = new std::mutex;
    return *mutex;
}
#endif
// Reuse FFTW plans per worker thread; fallback keeps offline/minimal builds working.
void fft(std::vector<cf>& a) {
#ifdef LORA_HAS_FFTW
    struct Plan {
        int size;
        fftwf_plan handle;
        fftwf_complex* buffer;
        explicit Plan(int n) : size(n), handle(nullptr),
            buffer(static_cast<fftwf_complex*>(fftwf_malloc(sizeof(fftwf_complex)*n))) {
            if(buffer)
                handle=fftwf_plan_dft_1d(n,buffer,buffer,FFTW_FORWARD,FFTW_ESTIMATE);
        }
        ~Plan() {
            if (handle) {
                std::lock_guard<std::mutex> guard(fftw_planner_mutex());
                fftwf_destroy_plan(handle);
            }
            fftwf_free(buffer);
        }
    };
    thread_local std::vector<std::unique_ptr<Plan>> plans;
    const auto size=static_cast<int>(a.size());
    auto plan=std::find_if(plans.begin(),plans.end(),[&](const auto& entry){return entry->size==size;});
    if(plan==plans.end()) {
        // Execution is thread-safe for independent plans; planning is serialized.
        std::unique_ptr<Plan> created;
        {
            std::lock_guard<std::mutex> guard(fftw_planner_mutex());
            created = std::make_unique<Plan>(size);
        }
        // Allocation failure here may destroy the plan, which also takes the
        // planner mutex. Keep vector growth outside the planner lock.
        plans.push_back(std::move(created));
        plan=std::prev(plans.end());
    }
    if((*plan)->handle) {
        // std::vector only guarantees natural alignment; FFTW_UNALIGNED
        // disables SIMD. Execute on a persistent fftwf_malloc workspace instead.
        auto* aligned = (*plan)->buffer;
        for (std::size_t i = 0; i < a.size(); ++i) {
            aligned[i][0] = a[i].real();
            aligned[i][1] = a[i].imag();
        }
        fftwf_execute_dft((*plan)->handle, aligned, aligned);
        for (std::size_t i = 0; i < a.size(); ++i)
            a[i] = {aligned[i][0], aligned[i][1]};
        return;
    }
#endif
    static const std::array<cf, 17> steps = [] {
        std::array<cf, 17> result{};
        for (std::size_t len = 2, stage = 0; stage < result.size(); len <<= 1, ++stage)
            result[stage] = std::polar(1.f, static_cast<float>(-2 * pi / len));
        return result;
    }();
    struct Tables {
        std::size_t size;
        std::vector<std::pair<std::size_t, std::size_t>> swaps;
        std::vector<std::vector<cf>> twiddles;
        explicit Tables(std::size_t n) : size(n) {
            for (std::size_t i = 1, j = 0; i < n; ++i) {
                std::size_t b = n >> 1;
                for (; j & b; b >>= 1) j ^= b;
                j ^= b;
                if (i < j) swaps.emplace_back(i, j);
            }
            for (std::size_t len = 2, stage = 0; len <= n; len <<= 1, ++stage) {
                std::vector<cf> values(len / 2);
                cf w(1, 0);
                for (auto& value : values) {
                    value = w;
                    // Preserve the original float recurrence, including its rounding.
                    w *= steps[stage];
                }
                twiddles.push_back(std::move(values));
            }
        }
    };
    thread_local std::vector<Tables> tables;
    const std::size_t n = a.size();
    auto table = std::find_if(tables.begin(), tables.end(),
                              [n](const Tables& entry) { return entry.size == n; });
    if (table == tables.end()) {
        tables.emplace_back(n);
        table = std::prev(tables.end());
    }
    for (const auto& swap : table->swaps) std::swap(a[swap.first], a[swap.second]);
    for (std::size_t len = 2, stage = 0; len <= n; len <<= 1, ++stage) {
        const auto& values = table->twiddles[stage];
        for (std::size_t i = 0; i < n; i += len) {
            for (std::size_t j = 0; j < len / 2; ++j) {
                cf u = a[i + j], v = values[j] * a[i + j + len / 2];
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
            }
        }
    }
}

std::vector<cf> reference(int samples, double fs, double bw, int mod) {
    std::vector<cf> ref(samples);
    const double slope = bw * bw / mod;
    for (int i = 0; i < samples; ++i) {
        const double t = i / fs;
        const double phase = -2 * pi * (-bw / 2 + .5 * slope * t) * t;
        ref[i] = std::polar(1.f, static_cast<float>(phase));
    }
    return ref;
}

const std::vector<cf>& cached_reference(int samples, double fs, double bw, int mod) {
    struct Cache {
        int samples;
        int mod;
        double fs;
        double bw;
        std::vector<cf> value;
    };
    thread_local std::vector<Cache> caches;
    const auto match = [&](const Cache& c) {
        return c.samples == samples && c.mod == mod && c.fs == fs && c.bw == bw;
    };
    auto found = std::find_if(caches.begin(), caches.end(), match);
    if (found == caches.end()) {
        if (caches.size() >= 4) caches.clear();
        caches.push_back({samples, mod, fs, bw, reference(samples, fs, bw, mod)});
        found = std::prev(caches.end());
    }
    return found->value;
}

std::vector<Candidate> detect_one(const std::vector<cf>& iq, double fs,
                                  const Config& cfg, bool inverted, std::size_t scan_samples,
                                  std::size_t w_begin, std::size_t w_end) {
    const int mod = 1 << cfg.sf;
    const int n = static_cast<int>(std::llround(mod * fs / cfg.bandwidth_hz));
    scan_samples = scan_samples ? std::min(scan_samples, iq.size()) : iq.size();
    if (n <= 0 || scan_samples < static_cast<std::size_t>(n) * 20) return {};
    const int hop = std::max(1, static_cast<int>(std::llround(n / 2.0)));
    const std::size_t windows = 1 + (scan_samples - n) / hop;
    w_end = std::min(w_end, windows);
    if (w_begin >= w_end) return {};
    const auto& ref = cached_reference(n, fs, cfg.bandwidth_hz, mod);
    std::vector<cf> work(mod);
    std::array<int, 2> last_bin{{-1, -1}}, streak{{0, 0}};
    std::array<float, 2> strongest{{0, 0}};
    std::vector<Candidate> found;
    // Warm up the 12-window history so chunk boundaries reproduce the serial result.
    const std::size_t warm = w_begin > 12 ? w_begin - 12 : 0;
    for (std::size_t w = warm; w < w_end; ++w) {
        const std::size_t start = w * static_cast<std::size_t>(hop);
        for (int k = 0; k < mod; ++k) {
            const std::size_t index = start + static_cast<std::size_t>(k) * n / mod;
            cf value = iq[index];
            if (inverted) value = std::conj(value);
            cf dechirped = value * ref[static_cast<std::size_t>(k) * n / mod];
            if (cfg.cfo_hz != 0) {
                const double phase = -2 * pi * cfg.cfo_hz * index / fs;
                dechirped *= std::polar(1.f, static_cast<float>(phase));
            }
            work[k] = dechirped;
        }
        fft(work);
        float peak = 0, sum = 0;
        int bin = 0;
        for (int k = 0; k < mod; ++k) {
            float power = std::norm(work[k]);
            sum += power;
            if (power > peak) { peak = power; bin = k; }
        }
        float sharpness = peak * mod / (sum + 1e-20f);
        const int r = static_cast<int>(w & 1);
        const int dist = last_bin[r] < 0 ? mod : std::abs(bin - last_bin[r]);
        bool same = sharpness > 40 && last_bin[r] >= 0 &&
                    std::min(dist, mod - dist) <= 2;
        streak[r] = same ? streak[r] + 1 : 0;
        strongest[r] = same ? std::max(strongest[r], sharpness) : sharpness;
        if (streak[r] == 5) {
            const std::size_t first = w >= 12 ? w - 12 : 0;
            if (first >= w_begin)
                found.push_back({first * static_cast<std::size_t>(hop), 6, inverted,
                                 bin, strongest[r]});
        } else if (same && streak[r] > 5 && !found.empty() && found.back().inverted == inverted &&
                   found.back().sample_offset + static_cast<std::size_t>(2 * hop * (streak[r] + 1)) >= start) {
            found.back().run_symbols = streak[r] + 1;
        }
        last_bin[r] = bin;
    }
    return found;
}

// Band-limited fractional interpolation. Output grid is exactly 2*BW samples/s;
// scale by the normalized tap sum for unit gain also near the block edges.
void resample_append(const std::vector<cf>& x, double fs, double bw,
                     std::size_t first, std::size_t last, bool inverted, double cfo,
                     std::vector<cf>& y) {
    const double out_fs = 2 * bw;
    const std::size_t count = static_cast<std::size_t>(std::ceil((last - first) * out_fs / fs)) + 2;
    const std::size_t reused = y.size();
    if (count <= reused) return;
    y.resize(count);
    const double cutoff = std::min(1., bw / fs) * .98;
    struct Kernel {
        std::array<double, 33> weights;
        std::array<float, 33> coefficients;
        double full_weight = 0;
    };
    struct KernelCache {
        double cutoff = -1;
        std::unordered_map<double, Kernel> phases;
    };
    thread_local KernelCache kernels;
    if (kernels.cutoff != cutoff) {
        kernels.phases.clear();
        kernels.cutoff = cutoff;
    }
    for (std::size_t i = reused; i < count; ++i) {
        const double t = first + i * fs / out_fs;
        const std::int64_t center = static_cast<std::int64_t>(std::floor(t));
        // Exact double phase, never quantized. For ordinary recording offsets,
        // t - (center + tap) is exactly phase - tap for all 33 integer taps.
        // Tiny offsets can round across the subtraction, so compute those
        // kernels from t directly and do not share them by phase.
        const double phase = t - center;
        const bool cacheable = center >= 32 && center < (std::int64_t(1) << 52);
        Kernel local;
        const Kernel* kernel = nullptr;
        if (cacheable) {
            const auto found = kernels.phases.find(phase);
            if (found != kernels.phases.end()) kernel = &found->second;
        }
        if (!kernel) {
            for (int tap = -16; tap <= 16; ++tap) {
                const double d = t - (center + tap);
                const double z = pi * cutoff * d;
                const double sinc = std::abs(z) < 1e-9 ? 1. : std::sin(z) / z;
                const double window = .5 + .5 * std::cos(pi * d / 17.);
                const double h = cutoff * sinc * window;
                local.weights[tap + 16] = h;
                local.coefficients[tap + 16] = static_cast<float>(h);
                local.full_weight += h;
            }
            kernel = &local;
            if (cacheable && kernels.phases.size() < 65536)
                kernel = &kernels.phases.emplace(phase, local).first->second;
        }
        cf acc(0, 0);
        double weight = 0;
        if (center >= 16 && static_cast<std::uint64_t>(center) + 16 < x.size()) {
            // Almost every output is interior: remove 33 bounds tests and
            // repeated double weight additions. Preserve tap order and float
            // operations; conjugation commutes with these real coefficients.
            const auto* input = x.data() + center - 16;
            for (int tap = 0; tap < 33; ++tap)
                acc += input[tap] * kernel->coefficients[tap];
            if (inverted) acc = std::conj(acc);
            weight = kernel->full_weight;
        } else {
            for (int tap = -16; tap <= 16; ++tap) {
                const std::int64_t index = center + tap;
                if (index < 0 || static_cast<std::uint64_t>(index) >= x.size()) continue;
                cf v = x[static_cast<std::size_t>(index)];
                if (inverted) v = std::conj(v);
                acc += v * kernel->coefficients[tap + 16];
                weight += kernel->weights[tap + 16];
            }
        }
        if (std::abs(weight) > 1e-8) acc /= static_cast<float>(weight);
        if (cfo != 0) {
            const double phase = -2 * pi * cfo * t / fs;
            acc *= std::polar(1.f, static_cast<float>(phase));
        }
        y[i] = acc;
    }
}

std::vector<int> gray(const std::vector<int>& raw, bool reduced, bool ldro, int mod) {
    std::vector<int> out(raw.size());
    int offset = 0, last = 1;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        int value = raw[i];
        if (ldro) {
            int delta = wrap(value - last, 4);
            offset -= delta < 2 ? delta : delta - 4;
            last = value;
            value = wrap(value + offset, mod);
        }
        int binary = wrap(value - 1, mod);
        if (reduced) binary /= 4;
        out[i] = binary ^ (binary >> 1);
    }
    return out;
}

std::vector<int> deinterleave(const std::vector<int>& symbols, int start, int count, int ppm) {
    std::vector<int> codewords(ppm, 0);
    const int mask = (1 << ppm) - 1;
    for (int i = 0; i < count; ++i) {
        int shift = i % ppm;
        int v = symbols[start + i] & mask;
        int rotated = shift ? ((v << shift) | (v >> (ppm - shift))) & mask : v;
        for (int k = 0; k < ppm; ++k)
            if (rotated & (1 << k)) codewords[k] |= 1 << i;
    }
    return codewords;
}

std::vector<int> hamming(const std::vector<int>& words, int rdd) {
    std::vector<int> out;
    out.reserve(words.size());
    for (int cw : words) {
        const auto parity = [](unsigned x) {
            x ^= x >> 4; x ^= x >> 2; x ^= x >> 1; return static_cast<int>(x & 1);
        };
        int syndrome = (parity(cw & 0x4b) << 2) | (parity(cw & 0x17) << 1) |
                       parity(cw & 0x2e);
        if (rdd == 7 || rdd == 8) {
            switch (syndrome) {
            case 3: cw ^= 4; break;
            case 5: cw ^= 8; break;
            case 6: cw ^= 1; break;
            case 7: cw ^= 2; break;
            default: break;
            }
        }
        out.push_back(cw & 15);
    }
    return out;
}

bool header_valid(const std::vector<int>& h) {
    if (h.size() < 5) return false;
    auto bit = [](int v, int k) { return (v >> k) & 1; };
    int n0 = h[0], n1 = h[1], n2 = h[2];
    int c4 = bit(n0,3)^bit(n0,2)^bit(n0,1)^bit(n0,0);
    int c3 = bit(n0,3)^bit(n1,3)^bit(n1,2)^bit(n1,1)^bit(n2,0);
    int c2 = bit(n0,2)^bit(n1,3)^bit(n1,0)^bit(n2,3)^bit(n2,1);
    int c1 = bit(n0,1)^bit(n1,2)^bit(n1,0)^bit(n2,2)^bit(n2,1)^bit(n2,0);
    int c0 = bit(n0,0)^bit(n1,1)^bit(n2,3)^bit(n2,2)^bit(n2,1)^bit(n2,0);
    return (h[3] & 14) == 0 && ((c4<<4)|(c3<<3)|(c2<<2)|(c1<<1)|c0) ==
           (((h[3]&1)<<4)|h[4]);
}

std::uint16_t crc16(const std::vector<std::uint8_t>& bytes, std::size_t length) {
    std::uint16_t crc = 0;
    for (std::size_t i = 0; i < length; ++i) {
        crc ^= static_cast<std::uint16_t>(bytes[i]) << 8;
        for (int j = 0; j < 8; ++j)
            crc = static_cast<std::uint16_t>((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}

struct Fine {
    const std::vector<cf>& y;
    const std::vector<cf>& ref;
    std::vector<cf> work;
    // Candidate-local, keyed in the fixed resampling grid. Only successful peaks
    // are retained: y may grow after a header reaches the current buffer edge.
    std::unordered_map<std::int64_t, std::pair<int, double>> peaks;
    int n, bin_count;
    Fine(const std::vector<cf>& samples, const std::vector<cf>& chirp, int fft_size)
        : y(samples), ref(chirp), work(fft_size), n(static_cast<int>(chirp.size())),
          bin_count(fft_size / 2 - 2) {}
    int peak(double pos, std::size_t limit = std::numeric_limits<std::size_t>::max()) {
        return peak_with_snr(pos, limit).first;
    }
    std::pair<int, double> peak_with_snr(double pos,
                                      std::size_t limit = std::numeric_limits<std::size_t>::max()) {
        auto rounded = static_cast<std::int64_t>(std::llround(pos));
        if (rounded < 0 || static_cast<std::uint64_t>(rounded) + n > std::min(y.size(), limit))
            return {-1, 0.0};
        const auto found = peaks.find(rounded);
        if (found != peaks.end()) return found->second;
        std::fill(work.begin(), work.end(), cf(0, 0));
        for (int i = 0; i < n; ++i) work[i] = y[rounded + i] * ref[i];
        fft(work);
        float best = -1;
        double best_power = 0.0, noise_sum = 0.0;
        int bin = 0;
        const int size = static_cast<int>(work.size());
        for (int k = 0; k < bin_count; ++k) {
            const float value = std::abs(work[k]) + std::abs(work[size - bin_count + k]);
            const double power = std::norm(work[k]) + std::norm(work[size - bin_count + k]);
            noise_sum += power;
            if (value > best) { best = value; best_power = power; bin = k; }
        }
        const double noise = (noise_sum - best_power) / std::max(1, bin_count - 1);
        const double snr_db = 10.0 * std::log10((best_power + 1e-20) / (noise + 1e-20));
        const std::pair<int, double> result{bin, snr_db};
        peaks.emplace(rounded, result);
        return result;
    }
};

bool ldro_allowed(LdroMode mode, bool ldro, int sf, double bw) {
    if (mode == LdroMode::Both) return true;
    if (mode == LdroMode::Enabled) return ldro;
    if (mode == LdroMode::Disabled) return !ldro;
    return ldro == (static_cast<double>(1 << sf) / bw >= .016);
}
} // namespace

const char* fft_backend_name() {
#ifdef LORA_HAS_FFTW
#if defined(__aarch64__) || defined(_M_ARM64)
    return "FFTW3f / ARM64 SIMD";
#else
    return "FFTW3f";
#endif
#else
    return "Portable FFT";
#endif
}

std::vector<Candidate> detect_candidates(const std::vector<cf>& iq, double fs,
                                         const Config& cfg, std::size_t scan_samples) {
    validate(fs, cfg);
    scan_samples = scan_samples ? std::min(scan_samples, iq.size()) : iq.size();
    const int mod = 1 << cfg.sf;
    const int n = static_cast<int>(std::llround(mod * fs / cfg.bandwidth_hz));
    // Detection stays single-threaded: a chunked FFTW variant was not deterministic
    // under concurrent load, and a silent change in packet recovery is worse than
    // lower CPU use. The verified speedups are FFTW plans and header-first resampling.
    std::vector<Candidate> found;
    if (n <= 0 || scan_samples < static_cast<std::size_t>(n) * 20) return found;
    const int hop = std::max(1, static_cast<int>(std::llround(n / 2.0)));
    const std::size_t windows = 1 + (scan_samples - n) / hop;
    if (cfg.iq_mode != IqMode::Inverted)
        found = detect_one(iq, fs, cfg, false, scan_samples, 0, windows);
    if (cfg.iq_mode != IqMode::Normal) {
        auto v = detect_one(iq, fs, cfg, true, scan_samples, 0, windows);
        found.insert(found.end(), v.begin(), v.end());
    }
    return found;
}

std::vector<Packet> decode_window(const std::vector<cf>& iq, double fs,
                                  const Config& cfg, const Candidate* candidate) {
    validate(fs, cfg);
    const int mod = 1 << cfg.sf;
    std::vector<Candidate> candidates = candidate ? std::vector<Candidate>{*candidate} :
                                              detect_candidates(iq, fs, cfg);
    std::vector<Packet> packets;
    const int n = 2 * mod, fft_size = 1 << static_cast<int>(std::ceil(std::log2(n * 10)));
    const double scale = static_cast<double>(fft_size) / n;
    const double sf_samples = static_cast<double>(mod) * fs / cfg.bandwidth_hz;
    const auto& ref = cached_reference(n, 2 * cfg.bandwidth_hz, cfg.bandwidth_hz, mod);
    for (const Candidate& c : candidates) {
        if ((c.inverted && cfg.iq_mode == IqMode::Normal) ||
            (!c.inverted && cfg.iq_mode == IqMode::Inverted) || c.sample_offset >= iq.size()) continue;
        // Resample only the section needed by the candidate; never copy a full recording.
        const std::size_t margin = static_cast<std::size_t>(std::ceil((cfg.timing_search_symbols + 3) * sf_samples));
        const std::size_t first = c.sample_offset > margin ? c.sample_offset - margin : 0;
        // Most candidates fail the header check: resample only the preamble and header first.
        const std::size_t header_end = std::min(iq.size(), c.sample_offset +
            static_cast<std::size_t>(std::ceil((cfg.timing_search_symbols + 26) * sf_samples)));
        std::vector<cf> samples;
        resample_append(iq, fs, cfg.bandwidth_hz, first, header_end, c.inverted, cfg.cfo_hz, samples);
        // Keep the original header visibility even after payload samples append:
        // later timing/header attempts must not gain new search positions.
        const auto header_size = samples.size();
        Fine fine(samples, ref, fft_size);
        const double around = (static_cast<double>(c.sample_offset) - first) * 2 * cfg.bandwidth_hz / fs;
        bool accepted = false;
        const int step_count = static_cast<int>(std::llround(cfg.timing_search_symbols * 4));
        for (int step = -step_count; step <= step_count && !accepted; ++step) {
            const double offset = step * .25;
            double p0 = around + offset * n;
            std::array<int, 8> pre{};
            double preamble_snr_sum = 0.0;
            int preamble_snr_count = 0;
            bool complete = true;
            for (int i = 0; i < 8; ++i) {
                const auto peak = fine.peak_with_snr(p0 + i * n, header_size);
                pre[i] = peak.first;
                if (pre[i] < 0) { complete = false; break; }
                preamble_snr_sum += peak.second;
                ++preamble_snr_count;
            }
            if (!complete) continue;
            std::array<int, 6> sorted{};
            std::copy(pre.begin() + 1, pre.begin() + 7, sorted.begin());
            std::sort(sorted.begin(), sorted.end());
            int cfo = sorted[3], agrees = 0;
            for (int bin : pre) {
                int d = wrap(bin - cfo, fine.bin_count);
                if (std::min(d, fine.bin_count - d) <= 20) ++agrees;
            }
            if (agrees < 6) continue;
            for (double header_pos : {12.25, 11.25, 13.25}) {
                std::vector<int> symbols;
                symbols.reserve(1024);
                for (int i = 0; i < 8; ++i) {
                    int bin = fine.peak(p0 + (header_pos + i) * n, header_size);
                    if (bin < 0) break;
                    symbols.push_back(wrap(static_cast<int>(std::llround(wrap(bin - cfo, fine.bin_count) / scale)), mod));
                }
                if (symbols.size() != 8) continue;
                auto head_gray = gray(symbols, true, true, mod);
                auto head = hamming(deinterleave(head_gray, 0, 8, cfg.sf - 2), 8);
                if (!header_valid(head)) continue;
                const int length = head[0] * 16 + head[1];
                const int cr = head[2] >> 1;
                const int has_crc = head[2] & 1;
                // This profile's CRC calculation consumes the final two payload bytes.
                // Reject shorter headers before any size_t arithmetic or indexing.
                if (length < 2 || cr < 1 || cr > 4 || !has_crc) continue;
                for (bool ldro : {true, false}) {
                    if (!ldro_allowed(cfg.ldro_mode, ldro, cfg.sf, cfg.bandwidth_hz)) continue;
                    const int ppm = cfg.sf - (ldro ? 2 : 0);
                    const int ndata = 2 * length + 4;
                    const int block_count = (ndata - (cfg.sf - 2 - 5) + ppm - 1) / ppm;
                    const int total = 8 + block_count * (cr + 4);
                    if (total > 1024) continue;
                    const double last_symbol = p0 + (header_pos + total - 1) * n;
                    if (last_symbol < 0) continue;
                    const double required = first + (last_symbol + n + 2) * fs / (2 * cfg.bandwidth_hz);
                    if (required > iq.size()) continue;
                    const std::size_t payload_end = std::min(iq.size(),
                        static_cast<std::size_t>(std::ceil(required)) + 16);
                    resample_append(iq, fs, cfg.bandwidth_hz, first,
                                    payload_end, c.inverted, cfg.cfo_hz, samples);
                    const auto payload_size = static_cast<std::size_t>(std::ceil(
                        (payload_end - first) * (2 * cfg.bandwidth_hz) / fs)) + 2;
                    for (int i = 8; i < total; ++i) {
                        int bin = fine.peak(p0 + (header_pos + i) * n, payload_size);
                        if (bin < 0) break;
                        symbols.push_back(wrap(static_cast<int>(std::llround(wrap(bin - cfo, fine.bin_count) / scale)), mod));
                    }
                    if (static_cast<int>(symbols.size()) != total) {
                        symbols.resize(8);
                        continue;
                    }
                    auto bits = gray(symbols, ldro, ldro, mod);
                    std::copy(head_gray.begin(), head_gray.end(), bits.begin());
                    std::vector<int> nibs(head.begin() + 5, head.end());
                    for (int i = 8; i < total; i += cr + 4) {
                        auto block = hamming(deinterleave(bits, i, cr + 4, ppm), cr + 4);
                        nibs.insert(nibs.end(), block.begin(), block.end());
                    }
                    if (static_cast<int>(nibs.size()) < ndata) {
                        symbols.resize(8);
                        continue;
                    }
                    std::vector<std::uint8_t> raw(ndata / 2);
                    for (int i = 0; i < ndata / 2; ++i)
                        raw[i] = static_cast<std::uint8_t>(nibs[2*i] | (nibs[2*i+1] << 4));
                    std::vector<std::uint8_t> payload(raw.begin(), raw.begin() + length);
                    unsigned state = 255;
                    for (auto& value : payload) {
                        value ^= static_cast<std::uint8_t>(state);
                        state = ((state << 1) & 255u) ^ ((state >> 7) & 1u) ^
                                ((state >> 5) & 1u) ^ ((state >> 4) & 1u) ^ ((state >> 3) & 1u);
                    }
                    std::uint16_t calculated = crc16(payload, payload.size() - 2) ^
                        payload[length-1] ^ (static_cast<std::uint16_t>(payload[length-2]) << 8);
                    std::uint16_t received = raw[length] | (static_cast<std::uint16_t>(raw[length+1]) << 8);
                    if (calculated == received) {
                        const int signed_bin = cfo > fine.bin_count / 2 ? cfo - fine.bin_count : cfo;
                        const double cfo_hz = cfg.cfo_hz + signed_bin * (2 * cfg.bandwidth_hz / fft_size);
                        const auto precise = static_cast<std::size_t>(std::max<std::int64_t>(0,
                            static_cast<std::int64_t>(first) +
                            std::llround(p0 * fs / (2 * cfg.bandwidth_hz))));
                        packets.push_back({std::move(payload), precise, offset, header_pos,
                                           cfo_hz, cfo, cr, received,
                                           preamble_snr_count ? preamble_snr_sum / preamble_snr_count : 0.0,
                                           c.inverted, ldro});
                        accepted = true;
                        break;
                    }
                    symbols.resize(8);
                }
                if (accepted) break;
            }
        }
    }
    return packets;
}
} // namespace lora
