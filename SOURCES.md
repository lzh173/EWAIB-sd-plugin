# Sources and licensing

This repository is distributed under GNU GPL version 3 (LICENSE). New integration files use SPDX-License-Identifier: GPL-3.0-only. No proprietary decoder or generated binary is copied.

Initial snapshots copied verbatim from the local `../lora-gui` working tree on 2026-12-11:

| Destination | SHA-256 |
| --- | --- |
| vendor/lora/lora_decoder.cpp | E55BD02A3CF2FB00F8FB949E5C93B32E5C76FCDD56C419E6CE5D6FEDE29D7F7C |
| vendor/lora/lora_decoder.h | 7D2A4FD30E470A888EF3C3EC0FFACE870A5B048B26C996240FB7E0557537D9BC |
| vendor/lora/lora_business.cpp | 407A0FC018949861B36695A50799A04052738A70AB4F70181E52919F14406F01 |
| vendor/lora/lora_business.h | A81A45A12E3C1F559292DF44FD3302244495D7E7D5BAF47C349CCB0A49A3E3C5 |
| tests/upstream_business_test.cpp (source: business_assembler_test.cpp) | 4D5199B688D9171D93832612A63207D708090A0E0B705A6E6A3CFBF3E80C07CC |

Upstream local HEAD: `6108b5b2ac190845fc09fa403f9928cd1740aad8`. The business source/header and test have **uncommitted** upstream changes, including Index date/grid preview handling. This is a snapshot of that working tree, not a claim that HEAD alone reproduces it. LICENSE is copied from that repository. Upstream's dirty business_assembler_test.cpp, lora_business.cpp, lora_business.h and main.cpp were preserved unchanged.

The hashes above describe the initial snapshots. Plugin-local `lora_decoder.cpp` now adds exact FFT/peak/resampling reuse and a planner exception fix; plugin-local business header/source add metadata-only assembly summaries. Upstream `lora-gui` remains unchanged. The UI design also follows the user-supplied `D:/0jfglzs-pt-project/fengyun4_support-lzh/docs/satdump_ui_and_gk2a_fy2_chain_reference.md`.

Interface references inspected, without copying implementation:

- `D:/下载/SatDump-1.2.2-0/SatDump-1.2.2/src-core/core/module.h`, `core/plugin.h`, `core/pipeline.cpp`, `core/live_pipeline.cpp`, `common/dsp/buffer.h`, `common/dsp/complex.h`, `common/dsp/io/baseband_interface.h` and `pipelines/Lucky7.json`: module registration, file/DSP/FIFO types, live_cfg indices and stop semantics.
- `D:/0jfglzs-pt-project/fengyun4_support-lzh/main.cpp`, `CMakeLists.txt`, `fy4/module_fy4_lrit_data_decoder*.cpp`: plugin structure and existing FY4 LRIT/product boundary. This plugin's LRIT/CCSDS path is different from the LoRa/SW path; no LRIT decoder, audit client, network/key service or DAT decryptor is imported.

Observed protocol scope: LoRa explicit-header + validated payload CRC in lora_decoder; SW type 1 metadata, type 2 data, type 3 end, optional capture-prefix carry, final file IEEE CRC-32 in lora_business. The source evidence does not define an additional independent EWAIB PHY or wire protocol. The requested EWAIB module names label the FY4 service integration.
