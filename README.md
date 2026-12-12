# FY-4 EWAIB / SW SatDump plugin (experimental)

SatDump **1.2.2** integration of the existing lora-gui LoRa decoder and SW file assembler. Starts from complex baseband IQ and registers exactly three module IDs:

| Module | Input | Output / responsibility |
| --- | --- | --- |
| `lora_demod` | raw IQ file (`DATA_FILE`) or SatDump `DATA_DSP_STREAM<complex_t>` | LoRa explicit-header packets with validated LoRa payload CRC, `.lora.ewr` or recorded FIFO |
| `fy4_ewaib_demod` | LoRa `.ewr` records or recorded `DATA_STREAM` FIFO | structurally decoded SW service packets, `.sw.ewr` or recorded FIFO |
| `fy4_ewaib_assembler` | SW `.ewr` records or recorded `DATA_STREAM` FIFO | SW metadata/segment/end assembly, verified file CRC-32, files under `<output_hint>_files/`, supported grid PNG sidecars |

`fy4_ewaib_demod` is a business packet decoder despite its required name. Existing sources expose **LoRa → SW**, not an independently specified EWAIB modulation/protocol. Existing fengyun4_support-lzh handles a separate LRIT/CCSDS/product route and is used as an integration reference, not inserted into this chain. See SOURCES.md for exact provenance and GPL-3.0 licensing.

The second stage verifies the SW marker, type, fixed packet size or variable chunk length, and metadata name bounds. It preserves the original service bytes. `Prefixed` explicitly describes the one-byte capture-prefix profile. The third stage alone removes that prefix and recovers a missing type-2 tail byte from the following prefix using the copied assembler. This avoids applying recovery twice. The supported prefixed profile is the original fixed capture length: type1 has 63 SW bytes + prefix, type3 has 9 SW bytes + prefix, type2 has one missing SW tail byte + prefix. Full-length prefixed type2 is rejected. A final pending short type2 cannot be recovered without a subsequent prefixed packet; it cannot produce a CRC-valid completed file.

Android NDK cross-compilation is supported through [scripts/build-android.ps1](scripts/build-android.ps1). The current Android nightly configuration builds FFTW 3.3.10 single-precision ARM64 NEON static PIC with [scripts/build-android-fftw.sh](scripts/build-android-fftw.sh), then passes its header and archive paths to the plugin build. See [ANDROID.md](ANDROID.md) for commands, full-plugin SDK requirements and APK packaging. A core build alone is not an installable Android SatDump plugin. No Android device loading, decoding, throughput, thermal or long-run memory evidence is available.

## GitHub Actions

通用三平台构建模板、SDK/ABI 要求、nightly 发布和故障排查见 [SatDump 插件 GitHub Actions 构建指南](SATDUMP-PLUGIN-CI-GUIDE-ZH.md)。

The private repository tests the portable core on Ubuntu and Windows and builds Windows x64 DLL / Linux x86_64 SO (Ubuntu 24.04) / Android arm64 SO plugins against the official SatDump 1.2.2 runtimes and matching source headers. Download the packages from [nightly prerelease](https://github.com/lzh173/EWAIB-sd-plugin/releases/tag/nightly) or a successful run's Artifacts section (artifacts expire after 7 days). Each contains the plugin, pipeline JSON, Chinese installation instructions, license and SHA256SUMS. Android device/RF validation remains unperformed. Windows and Linux use FFTW; Android nightly is configured for fixed FFTW 3.3.10 single-precision arm64 NEON static PIC, with an explicitly selected portable FFT build retained as an alternative. Disabling FFTW does not establish host ABI compatibility.

Code pushes to main and pull requests trigger CI; documentation-only changes are ignored. Successful main pushes update the rolling nightly prerelease and its tag; PRs never publish. Manual runs can opt into publishing. There is no scheduled build. New pushes cancel older runs on the same ref. Installation: [Windows 中文说明](WINDOWS-INSTALL-ZH.md), [Linux 中文说明](LINUX-INSTALL-ZH.md), [Android 中文说明](ANDROID-INSTALL-ZH.md).

## Build

C++17, CMake >=3.16 and a compiler matching the target SatDump ABI are required. `EWAIB_USE_FFTW` defaults ON and requires a matching FFTW3f development library; missing FFTW is a configuration error. Select OFF explicitly for the portable internal FFT. The core decoder uses no network services; dependency preparation scripts can download build inputs, including the pinned FFTW release. Core tests do not require SatDump:

```powershell
$env:PATH = "D:\MSYS2\ucrt64\bin;" + $env:PATH
New-Item -ItemType Directory -Force build/tmp | Out-Null
$env:TEMP = "$PWD\build\tmp"
$env:TMP = $env:TEMP
cmake -S . -B build/core -G Ninja -DEWAIB_BUILD_PLUGIN=OFF -DEWAIB_USE_FFTW=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build/core
ctest --test-dir build/core --output-on-failure
```

Build against an installed SatDump 1.2.2 SDK, with its transitive development headers (including volk, imgui, nlohmann and logger dependencies) reachable by the compiler:

```text
cmake -S . -B build/plugin -DSATDUMP_INCLUDE_DIR=<prefix>/include/satdump -DSATDUMP_CORE_LIBRARY=<path-to-satdump_core-import-or-shared-library>
cmake --build build/plugin --config Release
```

Alternatively add this directory with `add_subdirectory` in a SatDump source build that already defines `satdump_core`; that target must export the usual include paths. Install the resulting plugin in SatDump's plugin search directory and copy `pipelines/FY4-EWAIB.json` into its pipeline resource directory. CMake install uses `lib/satdump/plugins` and `share/satdump/pipelines`; Windows portable distributions may instead require the existing `bin/satdump/pipelines` layout. Match the actual installation, compiler, runtime and architecture. A GNU-built DLL is not claimed compatible with an MSVC-built host.

## Use and parameters

The provided pipeline has steps `baseband`, `lora_records`, `sw_records`, `files` and normal live indices `[[1,0],[2,0],[3,0]]`, following SatDump 1.2.2 `LivePipeline::start`. It deliberately has no network server/client configuration or guessed RF frequency/NORAD entry.

Two independent pipeline checkboxes, `save_lora_records` and `save_sw_records` (both default false), save the live LoRa/SW output as `<output_hint>.lora.ewr` and `<output_hint>.sw.ewr`. These are EWR1 record containers preserving payloads, packet boundaries, timestamps, flags and sample offsets, including Gap and clean End control records; they are not IQ captures or bare concatenated payloads. Normal end closes the files; cancellation may leave a partial capture without End. Disk write failures fail the module instead of silently discarding the capture. Saving adds synchronous disk I/O and can contribute to live overload on slow storage. Offline file-to-file processing still writes these required intermediate files regardless of the switches. Saved captures can be replayed starting at `lora_records` or `sw_records` respectively.

Offline CLI example once the plugin and pipeline are installed:

```text
satdump fy4_ewaib_sw baseband capture.cf32 output --samplerate 2000000 --baseband_format cf32 --sf 9 --bandwidth 812500 --start_timestamp 0
```

Supported offline baseband formats are **raw little-endian cf32, cs16, cs8, cu8**, using SatDump's `baseband_format` names and scaling conventions. IQ files must contain whole IQ pairs; nonfinite cf32 is rejected. ZIQ, ZIQ2, WAV and containers must first be converted to supported raw IQ. They are explicitly rejected rather than passed to a partial container parser. The existing lora-gui IQ reader is not bundled because it adds a separate Zstd/container dependency.

`decoder_threads` selects 1..16 persistent candidate workers (pipeline default 4). Candidate batches are bounded by this count; every task finishes before its borrowed IQ window advances. Output is stably sorted by capture offset before duplicate suppression and SW prefix recovery. Set 1 for a serial comparison. Detection itself remains serial to preserve candidate behavior. Fine-position FFT results, FFT tables and candidate resampling are reused without shortening the search. The FFTW path caches plans and `fftwf_malloc`-aligned workspaces per thread and transform length so SIMD execution does not depend on `std::vector` alignment. `EWAIB_USE_FFTW=OFF` explicitly selects the internal FFT; ON requires a development library matching the toolchain. The installed Windows build uses the host's `fftw3f.dll` through a locally generated MSVC C import library, not a MinGW C++ library.

Live DSP input is drained by a dedicated receiver, independently of candidate decoding and downstream record output. `live_buffer_seconds` (default 4, valid 1..30; hard cap 32M complex samples) bounds the queue. A slow consumer never makes queue insertion wait: oldest queued blocks are dropped with explicit sample-loss/overrun counters. The next gap resets partial IQ/dedup state and propagates a payload-free EWR kind 3 Gap through SW to reset assembler prefix continuity. Stored file segments are retained. This policy prevents decoder backpressure from blocking RF reception, but cannot promise lossless reception under sustained overload. Dropped partial windows are included in the displayed loss count; drops never count toward processed throughput. Offline decoding remains lossless. Live acquisition reuses a bounded pool of up to eight blocks, each retaining at most 1,048,576 complex samples of capacity, to reduce repeated allocations for ordinary source blocks; this is not a whole-process memory bound.

The UI follows SatDump's native module style: theme status colors, DPI-scaled section headers, compact label/value rows and a bottom offline progress bar. Window titles are FY-4 EWAIB LoRa Demodulator, FY-4 EWAIB SW Decoder and FY-4 EWAIB File Assembler; registration IDs remain unchanged. Each window displays only its own layer. LoRa shows packet counts, last valid SNR/CFO, real-time factor, live input backlog and sample loss; FFT backend, processing speed, detailed timing and worker statistics are collapsed. Statistics switch between two columns and stacked values using font-relative available width for narrow windows. SW shows validation and metadata/data/end counts. Assembly shows files, segment progress and file CRC, with up to 32 metadata summaries in details. A complete input does not imply a complete or CRC-valid file. LoRa lock and failed-payload CRC counts are unavailable from this core and are displayed as unavailable. File summaries copy metadata only and refresh at most twice per second. `status_snapshot()` provides the same synchronized evidence for integrations. SatDump 1.2.2 reads its public `module_stats` JSON without a lock, so processing threads deliberately leave that JSON unchanged rather than introducing a reader/writer race.

Required `samplerate` is IQ complex samples/second, finite, >=bandwidth and <=20 Msps. `sf`: 7..12 (default 9); `bandwidth`: Hz (812500); `cfo_hz`: known correction (0); `iq_inverted`: `normal`, `inverted`, `both` (default); `ldro`: `auto`, `enabled`, `disabled`, `both` (default). Invalid enums fail explicitly. `start_timestamp` is the Unix capture epoch in seconds; zero means capture-relative timestamps (not system wall-clock). Negative/NaN epochs are rejected. Live timestamps refer to sequential samples received from SatDump, not hardware timestamp or gap metadata.

Offline automatically supports the core's optimization that runs the first two modules concurrently over FIFO; `--disable_multi_modules` forces intermediate files. Restarting at `lora_records` or `sw_records` uses the same record contract. Only LoRa explicit-header profiles with payload CRC are supported; CRC-failing packets are rejected by the reused decoder and never falsely marked unknown/valid. Payload bytes remain identical to its Packet, including the two final bytes the source CRC computation consumes.

Candidate windows have worst-case SF/CR4/8/255-byte packet overlap plus a one-second advance and 24-symbol detection lookahead. Windows are capped at 16M IQ samples, and recent duplicate history is capped at 4096 packets. Packets are sorted by sample offset before emission (including both IQ directions). There is no resampling/filtering/Doppler correction beyond the decoder's existing resampling and configured CFO. Real-time processing means the actual SatDump DSP/FIFO interface, not a claim of guaranteed real-time CPU throughput for every SF/sample rate.

## Record contract v1

All integers are **little endian**, serialized byte by byte; no native C struct layout is written. Every packet and End marker has the same 32-byte header. The format is a plugin transport/storage container, not an invented over-air EWAIB protocol.

| Offset | Size | Meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `EWR1` |
| 4 | 1 | version = 1 |
| 5 | 1 | kind: 0 End, 1 LoRa, 2 SW, 3 Gap |
| 6 | 2 | flags: bit0 CRC known, bit1 CRC valid, bit2 absolute timestamp, bit3 capture prefix |
| 8 | 2 | header length = 32 |
| 10 | 2 | reserved = 0 |
| 12 | 4 | payload byte length, maximum 1024 |
| 16 | 8 | nanoseconds from capture epoch or relative start |
| 24 | 8 | absolute complex-sample offset in the capture |
| 32 | length | one complete payload, never an unframed concatenation |

CRC valid requires CRC known. It describes **LoRa payload CRC**, not record checksum or completed-file CRC. SW copies this status. File CRC-32 is independently verified by the assembler before saving. No record checksum is claimed. Unknown flags/kinds/versions, oversized lengths, nonzero reserved, truncated header/body and invalid End fields are errors. End has zero flags and zero payload. A clean normal stream/file must end with End; bare EOF is unclean. User stop cancels blocked streams and can discard an incomplete last record/window; it does not promise a drained capture. FIFO stop is treated as cancellation. Streaming exceptions are logged and wake both adjacent FIFOs without rethrowing into SatDump's sequential `future.get` stop loop; pure offline errors propagate. SatDump 1.2.2's ring-buffer shutdown itself is not a lossless drain protocol.

## Verification and current limits

`record_sw_iq_contract` covers wire roundtrip (timestamp/sample offset/CRC flags), version/kind/flag rejection, length bound, truncated records, standard SW assembly, capture prefix and cross-packet tail recovery through stage-two parsing, full-prefix type2 rejection, raw signed IQ and truncated IQ pairs. `copied_business_regression` preserves upstream standard/prefixed/Index-date regressions. Both passed locally under MSYS2 UCRT64 GCC 16.1.0 / Release with FFTW3f. Optional `EWAIB_BUILD_HOST_TEST=ON` builds `tests/satdump_host_test.cpp` against actual 1.2.2 headers and Volk, with minimal test-only host stubs. Set `SATDUMP_INCLUDE_DIR` to the SDK or `src-core`; use `SATDUMP_TEST_EXTRA_INCLUDES` if external headers need additional paths. That test creates its own SW fixture and covers actual module file/FIFO/End handling, equal restored content, neighbor cancellation and cascaded cancellation. See VALIDATION.md for independent IQ and boundary evidence.

The MSVC x64 Release plugin has now been linked against the installed SatDump 1.2.2 SDK at `D:/SatDump` and loaded by its real CLI. The host recovered two LoRa packet records identical in payload and sample offset to the reference test, and restored the synthetic SW fixture file exactly. This establishes host loading and offline execution. It does not establish live SDR throughput or a complete SW file recovered from a known real RF capture. See [VALIDATION.md](VALIDATION.md) and [PERFORMANCE.md](PERFORMANCE.md) for measured evidence and limitations. A separate desktop FFTW observation on a one-second 2.88 Msps fixture with Both IQ / Both LDRO and 2 workers gave total times of 527.8198 / 384.8521 ms. These are two runs of the current implementation, not a baseline comparison or Android device performance. Relabeling that fixture as 1.5 Msps without resampling is invalid evidence for 1.5 Msps.

The copied assembler retains completed file bytes and in-progress assemblies for the session. It limits per-file declared length to 512 MiB, chunks to 247 bytes and segment indices, but has no global memory quota or stale-session expiry. Long unattended live runs require periodic restart; bounded record and duplicate buffers do not make the whole assembler memory-bounded. Saved filenames are sanitized by the copied core, and colliding content receives suffixes. The module lists actual regular files in the output directory (including existing outputs and PNGs), because the core does not expose final collision-resolved paths. No SatDump image product/CBOR conversion is claimed. This first integration intentionally outputs original SW files and the existing supported preview images.

Git was initialized for this new directory; no commit or push is performed. Original lora-gui sources are unchanged.
