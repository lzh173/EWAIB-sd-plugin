# Decoder benchmark results

## Current desktop evidence and mobile limits

The current Android build configuration uses FFTW 3.3.10 single-precision ARM64 NEON static PIC, built by [scripts/build-android-fftw.sh](scripts/build-android-fftw.sh). The decoder reuses aligned FFTW workspaces, live acquisition has a bounded recycled-block pool, and the UI adapts statistics to narrow windows. These implementation facts do not establish Android device performance. There is no Android device loading, decoding, throughput, thermal or long-run memory evidence.

An earlier desktop FFTW observation used a 2,880,000-sample fixture (one second at 2.88 Msps), SF9, BW812500, Both IQ / Both LDRO and 2 workers. Its total times were **527.8198 / 384.8521 ms**. Those are two runs of the same current implementation, not old/new baseline measurements or device performance; no speedup can be inferred from their ratio.

A separate baseline/current desktop comparison used GCC 16.1 on an Intel Core i5-12450H, the same FFTW backend, `fs=2880000`, SF9, BW812500, Both IQ / Both LDRO, 2 workers and three runs per fixture/version. Timings cover candidate detection plus decoding, excluding input loading and snapshot serialization:

| Fixture | Baseline median total ms | Current median total ms | Median time reduction |
| --- | ---: | ---: | ---: |
| positive | 352.5190 | 311.2275 | 11.7% |
| boundary | 496.8202 | 457.8633 | 7.8% |

The comparison records four packets per fixture, identical payload bytes and packet offsets, but not bit-identical complete snapshots: SIMD FFT execution changed candidate sharpness and packet SNR slightly. No other snapshot lines changed. The raw local comparison is `build/perf/mobile-final-20261212/comparison.txt`; these short desktop observations do not establish mobile speedups or sustained live reception.

The benchmark's `fs` option describes the input recording; it does not resample IQ. Passing `fs=1500000` for a 2.88 Msps fixture changes the interpreted signal and duration, so it is invalid evidence of either decoding correctness or throughput at 1.5 Msps. That rate needs an independently generated/recorded or properly resampled fixture with verified signal parameters and expected packets. Device measurements must additionally record the actual device, backend, worker count, drops/overruns and sustained thermal behavior. Build instructions are in [ANDROID.md](ANDROID.md).

## Historical desktop optimization measurements

The following tables describe earlier optimization stages, not a baseline for the current mobile implementation. UCRT64 GCC -O3 -DNDEBUG; fs=2880000, SF9, BW812500. Timings exclude loading/serialization. positive fallback uses 3 repeats per combination; other sets use 1. Shared machine load varied, so these are observed timings rather than isolated performance guarantees. No realtime claim is implied.

IQ: 0=Normal, 1=Inverted, 2=Both. LDRO: 0=Auto, 1=Enabled, 2=Disabled, 3=Both. The table below records the initial memo/FFT/append-only stage; the final exact-kernel stage follows.

Every exact snapshot comparison includes all candidate/packet fields (exact hex floating values), packet ordering, and every payload byte. Repeats additionally assert deterministic snapshots. Old/new comparisons are per backend, not fallback versus FFTW.

| Fixture/backend | IQ | LDRO | old median ms | new median ms | old/new | exact snapshot |
|---|---|---|---:|---:|---:|---|
| positive | 0 | 0 | 38.118 | 31.818 | 1.20x | True |
| positive | 0 | 1 | 40.144 | 30.172 | 1.33x | True |
| positive | 0 | 2 | 37.723 | 27.389 | 1.38x | True |
| positive | 0 | 3 | 38.985 | 34.288 | 1.14x | True |
| positive | 1 | 0 | 17284.700 | 4054.360 | 4.26x | True |
| positive | 1 | 1 | 4781.830 | 2482.480 | 1.93x | True |
| positive | 1 | 2 | 18647.200 | 4058.040 | 4.60x | True |
| positive | 1 | 3 | 4271.940 | 2493.210 | 1.71x | True |
| positive | 2 | 0 | 22785.100 | 3652.890 | 6.24x | True |
| positive | 2 | 1 | 4238.680 | 2770.580 | 1.53x | True |
| positive | 2 | 2 | 16383.000 | 3855.120 | 4.25x | True |
| positive | 2 | 3 | 3532.060 | 2591.020 | 1.36x | True |
| boundary | 0 | 0 | 78.534 | 49.633 | 1.58x | True |
| boundary | 0 | 1 | 80.314 | 45.327 | 1.77x | True |
| boundary | 0 | 2 | 79.562 | 48.294 | 1.65x | True |
| boundary | 0 | 3 | 77.832 | 48.917 | 1.59x | True |
| boundary | 1 | 0 | 19915.200 | 5791.840 | 3.44x | True |
| boundary | 1 | 1 | 5756.620 | 3088.220 | 1.86x | True |
| boundary | 1 | 2 | 19703.200 | 3896.040 | 5.06x | True |
| boundary | 1 | 3 | 6653.070 | 3755.910 | 1.77x | True |
| boundary | 2 | 0 | 20846.900 | 3847.780 | 5.42x | True |
| boundary | 2 | 1 | 4292.570 | 2547.930 | 1.68x | True |
| boundary | 2 | 2 | 19277.800 | 3026.440 | 6.37x | True |
| boundary | 2 | 3 | 5461.760 | 2932.840 | 1.86x | True |
| positive-fftw | 0 | 0 | 28.201 | 20.029 | 1.41x | True |
| positive-fftw | 0 | 1 | 30.578 | 17.074 | 1.79x | True |
| positive-fftw | 0 | 2 | 33.783 | 17.149 | 1.97x | True |
| positive-fftw | 0 | 3 | 32.251 | 18.167 | 1.78x | True |
| positive-fftw | 1 | 0 | 12075.200 | 2164.700 | 5.58x | True |
| positive-fftw | 1 | 1 | 2724.710 | 2532.290 | 1.08x | True |
| positive-fftw | 1 | 2 | 12328.400 | 2298.700 | 5.36x | True |
| positive-fftw | 1 | 3 | 2650.880 | 1701.990 | 1.56x | True |
| positive-fftw | 2 | 0 | 11352.400 | 1880.040 | 6.04x | True |
| positive-fftw | 2 | 1 | 2678.580 | 1669.600 | 1.60x | True |
| positive-fftw | 2 | 2 | 11790.500 | 1704.110 | 6.92x | True |
| positive-fftw | 2 | 3 | 2663.210 | 1970.820 | 1.35x | True |
| boundary-fftw | 0 | 0 | 41.215 | 30.061 | 1.37x | True |
| boundary-fftw | 0 | 1 | 43.814 | 29.638 | 1.48x | True |
| boundary-fftw | 0 | 2 | 49.201 | 30.290 | 1.62x | True |
| boundary-fftw | 0 | 3 | 46.355 | 35.335 | 1.31x | True |
| boundary-fftw | 1 | 0 | 16867.200 | 3677.000 | 4.59x | True |
| boundary-fftw | 1 | 1 | 3958.420 | 2108.380 | 1.88x | True |
| boundary-fftw | 1 | 2 | 16804.000 | 2857.150 | 5.88x | True |
| boundary-fftw | 1 | 3 | 4096.370 | 2296.530 | 1.78x | True |
| boundary-fftw | 2 | 0 | 13764.000 | 4291.800 | 3.21x | True |
| boundary-fftw | 2 | 1 | 3472.160 | 3528.050 | 0.98x | True |
| boundary-fftw | 2 | 2 | 14416.900 | 2998.980 | 4.81x | True |
| boundary-fftw | 2 | 3 | 3798.840 | 3600.850 | 1.05x | True |

## Final exact-kernel stage

The final decoder caches exact double fractional phases and the original 33-tap double/float coefficients. It performs no phase quantization and retains the original accumulation order. Cache is per thread and cutoff, bounded to 65536 phases; small/huge sample coordinates use original direct coefficient calculation.

Standalone Both/Both final FFTW positive totals: 700.865, 721.841, 616.114 ms (median 700.865); corresponding decode-only totals: 660.341, 686.841, 582.558 ms. Boundary total: 893.887 ms (decode 830.363). During the later complete matrix, positive Both/Both was 1148.410 ms and boundary 1382.880 ms. These historical, load-sensitive UCRT64 measurements do not establish actual MSVC/live-host realtime performance. Current desktop observations and Android evidence limits are stated separately above.

| Final set | IQ | LDRO | old baseline ms | final ms | old/final | exact snapshot |
|---|---|---|---:|---:|---:|---|
| positive FFTW kernel | 0 | 0 | 28.201 | 16.354 | 1.72x | True |
| positive FFTW kernel | 0 | 1 | 30.578 | 20.211 | 1.51x | True |
| positive FFTW kernel | 0 | 2 | 33.783 | 16.357 | 2.07x | True |
| positive FFTW kernel | 0 | 3 | 32.251 | 18.283 | 1.76x | True |
| positive FFTW kernel | 1 | 0 | 12075.200 | 1085.490 | 11.12x | True |
| positive FFTW kernel | 1 | 1 | 2724.710 | 603.507 | 4.51x | True |
| positive FFTW kernel | 1 | 2 | 12328.400 | 985.902 | 12.50x | True |
| positive FFTW kernel | 1 | 3 | 2650.880 | 518.938 | 5.11x | True |
| positive FFTW kernel | 2 | 0 | 11352.400 | 1199.720 | 9.46x | True |
| positive FFTW kernel | 2 | 1 | 2678.580 | 861.343 | 3.11x | True |
| positive FFTW kernel | 2 | 2 | 11790.500 | 1697.920 | 6.94x | True |
| positive FFTW kernel | 2 | 3 | 2663.210 | 1148.410 | 2.32x | True |
| boundary FFTW kernel | 0 | 0 | 41.215 | 30.585 | 1.35x | True |
| boundary FFTW kernel | 0 | 1 | 43.814 | 27.738 | 1.58x | True |
| boundary FFTW kernel | 0 | 2 | 49.201 | 26.571 | 1.85x | True |
| boundary FFTW kernel | 0 | 3 | 46.355 | 29.398 | 1.58x | True |
| boundary FFTW kernel | 1 | 0 | 16867.200 | 1265.750 | 13.33x | True |
| boundary FFTW kernel | 1 | 1 | 3958.420 | 695.968 | 5.69x | True |
| boundary FFTW kernel | 1 | 2 | 16804.000 | 1169.080 | 14.37x | True |
| boundary FFTW kernel | 1 | 3 | 4096.370 | 676.644 | 6.05x | True |
| boundary FFTW kernel | 2 | 0 | 13764.000 | 1269.340 | 10.84x | True |
| boundary FFTW kernel | 2 | 1 | 3472.160 | 815.009 | 4.26x | True |
| boundary FFTW kernel | 2 | 2 | 14416.900 | 1413.930 | 10.20x | True |
| boundary FFTW kernel | 2 | 3 | 3798.840 | 1382.880 | 2.75x | True |

Normal-IQ coverage: positive-kernel-normal.log explicitly reports conjugate=1; Normal/Both modes recover four unchanged payloads with inverted=0. Its entire 12-combination snapshot equals conjugate-check.txt (the pre-kernel optimized implementation). The earlier positive-*-normal files mistakenly ran conjugate=0 due to argument forwarding, and are not evidence of Normal-IQ success.

Bitwise component checks: fft_exact-kernel.log verifies FFT sizes 128..131072 (3 inputs each), successful-only memo and logical bounds, exact resample growth/smaller request/growth for both IQ and CFO 0/12345, and four sample rates (2880000/3000000/1625000/2880001) by six first offsets (0/1/31/32/1023/8190). All passed.
