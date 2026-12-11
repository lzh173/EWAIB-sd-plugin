# Validation record

## Final refactor / installed MSVC host

MSVC 19.40 x64 Release against installed SatDump 1.2.2, FFTW C imports from its own fftw3f.dll. Final DLL installed under D:/SatDump/lib/satdump/plugins; pipeline installed under share/satdump/pipelines. The real CLI completed a 2,880,000-sample (1 second at 2.88Msps) positive capture with four candidate workers in 0.750 seconds including process startup and all three stages (build/final-host.log). Its two LoRa packet records plus End exactly match the pre-refactor reference including payload and sample offsets. The RF sample does not contain structurally accepted SW files; synthetic SW fixture separately verifies file recovery. This short offline measurement is not a sustained live-RF guarantee.

Final single-worker MSVC core totals for that capture: 1.230, 1.294, 1.024 seconds; shifted 4,866,000-sample capture: 1.133 seconds. Worker parallelism is necessary for margin on this machine. UCRT64 exact old/new matrix, cache checks and full timing evidence are in PERFORMANCE.md.

Final core/header tests: 4/4 passed (real_header_module_contract, live_iq_queue_contract, record_sw_iq_contract, copied_business_regression). MSVC tests: 3/3 passed. Queue tests pause consumption and verify 10,000 pushes complete, capacity accounting, oldest eviction, oversize tail offsets, closure/drain/wakeup. The real-header harness additionally passed both DSP startup cancellation and cancellation after accepting 8192 samples. A continuous 5,000,000-sample zero-IQ producer completed in 0.0175 seconds, with all samples processed, zero drops and zero overruns. This verifies acquisition/termination mechanics on an easy input; it is not a dense-signal decode stress result. Live input is independently drained and overload is reported as gaps, not counted as processed samples. Gap control records reset cross-packet prefix continuity.

The UI now renders only the local layer: LoRa throughput/CRC/dedup/loss, SW structure/type counts, or assembly segments/file CRC. The subsequent UI-only revision follows official GK-2A/FY-2 conventions: host theme colors, full-width DPI-scaled section headers, plain two-column statistics and a bottom offline progress bar. Display titles use FY-4 EWAIB LoRa Demodulator / SW Decoder / File Assembler rather than internal IDs. Detailed statistics and diagnostics are collapsed; history plots were removed. The revised UI compiled and linked with the installed MSVC SDK, installed DLL SHA-256 matched the build, and all four core/header tests passed. No updated screenshot has been visually validated on the user's live SDR run.

Performed on 2026-12-11, Windows / MSYS2 UCRT64 GCC 16.1.0, SatDump source reference 1.2.2.

## Standalone core

Commands (TEMP and TMP were set to this repository's build/tmp):

```text
cmake -S . -B build/core -G Ninja -DEWAIB_BUILD_PLUGIN=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build/core --parallel 4
ctest --test-dir build/core --output-on-failure
```

Result: **2/2 passed**, record_sw_iq_contract and copied_business_regression. FFTW3f was found and used. Initial build exposed missing `<cstdint>` in the new IQ source; this was fixed and the build rerun successfully.

## Independent module checks by the reviewing lead

The lead compiled main.cpp and src/modules.cpp against **actual SatDump 1.2.2 headers**, then linked modules.cpp with a minimal test implementation of ProcessingModule, logger and ImGui plus real Volk. This is not a SatDump host binary and does not validate DLL loading/ABI.

The harness exercised the actual new module process() implementations:

- LoRa-record file → fy4_ewaib_demod → SW-record file → fy4_ewaib_assembler: one complete 26-byte file restored.
- The same fixture over SatDump RingBuffer FIFO with explicit End records: one complete file restored, byte-for-byte equal to the file path result.
- Neighbor `stopReader()` wakes a blocked reader; cancellation completes without a thrown future exception or hang.
- Existing local lora-gui/build/positive-test.ziq was converted externally to raw CS8, 5,760,000 bytes / 2,880,000 complex samples. At 2.88 Msps, SF9, BW812500, the LoRa module returned **two CRC-valid packet records and End**.
- Boundary test prepended 1,986,000 zero IQ samples to the same capture. Original packet offsets [878490, 1796023] became [2864286, 3782098]. The first starts 15,714 samples (about 8.7 LoRa symbols) before the one-second advance boundary, exercising the 24-symbol detection lookahead. Both recovered payloads were byte-for-byte identical to the unpadded input. Slight offset changes reflect timing search, not data changes.

The independent temporary harness remains under ignored build/host-check. A portable C++ fixture version is included as tests/satdump_host_test.cpp; optional EWAIB_BUILD_HOST_TEST builds it against real headers with test-only host stubs. It can also accept an external `.ewr` input, output prefix and optional raw CS8 IQ argument (at the above fixed test profile).

## Repeatable real-header target

Final CMake validation enabled `-DEWAIB_BUILD_HOST_TEST=ON -DSATDUMP_INCLUDE_DIR=D:/下载/SatDump-1.2.2-0/SatDump-1.2.2/src-core` in build/core (plugin build remained disabled), linked Volk 3.1 through pkg-config, built successfully, then ran CTest: **3/3 passed**, including `real_header_module_contract`, `record_sw_iq_contract`, `copied_business_regression`, total 0.18 seconds. The host contract has a 20-second CTest timeout and includes cancellation propagation from a stopped input through the middle module into the assembler. The input FIFO negative read now calls stop(), closing the output FIFO too; both middle and sink futures completed.

## Preservation

The four originally modified lora-gui files remained modified and their SHA-256 hashes were unchanged during implementation:

```text
4D5199B688D9171D93832612A63207D708090A0E0B705A6E6A3CFBF3E80C07CC business_assembler_test.cpp
407A0FC018949861B36695A50799A04052738A70AB4F70181E52919F14406F01 lora_business.cpp
A81A45A12E3C1F559292DF44FD3302244495D7E7D5BAF47C349CCB0A49A3E3C5 lora_business.h
CF18931BBA325500AA525AC51F7D3F3EA995E21C630A069C5E2A69570EE80A33 main.cpp
```

No commits or pushes were made. New repository modifications are isolated to EWAIB-sd-plugin.

## Not established

No built satdump_core SDK library was supplied; a complete plugin DLL link and real host load were not performed. No SDR hardware/live RF session was run. The positive IQ fixture demonstrates LoRa packet recovery, not a known complete SW file from real RF. Synthetic SW fixtures establish assembly and transport contracts. Runtime/CPU throughput, sustained unattended assembler memory use, and long-term RF behavior remain outside the validation evidence. See README.md for the exact supported offline formats, prefix profile, cancellation behavior and assembler memory limits.
