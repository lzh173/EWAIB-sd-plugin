# Android NDK builds

## Verified configuration

Windows host, NDK 27.0.12077973 (Clang 18.0.1), arm64-v8a, Android API 26, Release. Core/source checks use libc++ shared. A complete libfy4_ewaib_support.so now links successfully against real libsatdump_core.so and libsatdump_interface.so extracted from the [official SatDump 1.2.2 APK](https://github.com/SatDump/SatDump/releases/download/1.2.2/SatDump_Android_1.2.2.apk). The plugin build uses `-Stl c++_static`, matching the official APK's lack of a libc++_shared.so dependency. No linker undefined-symbol suppression or fake host library is used.

ELF inspection confirms AArch64 ELF64 shared object, exported global `loader`, SONAME libfy4_ewaib_support.so, dependencies on the two SatDump libraries and Android libc/libm/libdl only, with 0x4000 LOAD alignment. The official host was built with an older NDK, so ABI/runtime compatibility still requires device testing. No device execution or Android performance result is claimed. FFTW is disabled for this artifact; the exact portable FFT fallback is used. Production performance should use FFTW3f built for the same ABI. The plugin's 16KB alignment does not establish 16KB compatibility for the older host APK.

Downloaded core SHA-256: A3664DD3BB27FDA66B955F7420BF223DF77B829F71B2E5A50756DAEFBF684BEC. Interface: 810850505841E6CDB7311E07BF15A328B2D2BA1C76EC84E35EC571EC7DB158F7.

## Build on Windows

Run from the repository root. CMake and Ninja must be installed; use explicit paths if absent from PATH. `-Ndk` is the version directory, not its parent.

```powershell
.\scripts\build-android.ps1 `
  -Ndk D:\AndroidSDK\ndk\27.0.12077973 `
  -Abi arm64-v8a -Mode Core `
  -CMake D:\MSYS2\ucrt64\bin\cmake.exe `
  -Ninja D:\MSYS2\ucrt64\bin\ninja.exe
```

`Core` builds libewaib_core.a and live_iq_queue_test, interface_tests, upstream_business_test. `Sources` additionally checks every plugin source without attempting runtime linking:

```powershell
.\scripts\build-android.ps1 `
  -Ndk D:\AndroidSDK\ndk\27.0.12077973 `
  -Mode Sources -SatDumpInclude D:\SatDump\include\satdump `
  -CMake D:\MSYS2\ucrt64\bin\cmake.exe `
  -Ninja D:\MSYS2\ucrt64\bin\ninja.exe
```

Headers must match the intended Android host. Windows SDK headers worked for the local source check, but its Windows .lib/.dll files must never be linked into Android. Extra dependency header roots can be supplied with `-ExtraIncludes`.

To link the full plugin, use `-Mode Plugin -SatDumpInclude <matching-headers> -SatDumpLibrary <ABI>/libsatdump_core.so -SatDumpInterfaceLibrary <ABI>/libsatdump_interface.so`. For the official 1.2.2 APK, add `-Stl c++_static` (the default remains c++_shared for other hosts). Supply `-FftwInclude <include>` and `-FftwLibrary <ABI>/libfftw3f.a` together for FFTW. ABI, API level, C++ runtime and SatDump version must match the host. The script supports other ABIs as options; only arm64-v8a was verified. Flexible page-size support is enabled for NDK r27; all host/dependency shared libraries must also meet the target device's page-size requirements.

Alternatively integrate in the official Android SatDump build after its existing `add_subdirectory(..)` (when satdump_core exists):

```cmake
set(EWAIB_BUILD_PLUGIN ON CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
# The Android parent already supplies SDK/dependency include paths.
# The parent's real fftw target is reused automatically when EWAIB_USE_FFTW=ON.
set(EWAIB_USE_FFTW ON CACHE BOOL "" FORCE)
add_subdirectory("/path/to/EWAIB-sd-plugin" "${CMAKE_BINARY_DIR}/ewaib")
```

The official Android dependencies include Volk, FFTW3f, PNG, CPU features, zlib, wolfSSL, nng, curl, zstd and TIFF; an NDK installation alone does not supply these or libsatdump_core.so.

## Packaging and device validation

SatDump 1.2.2 Android obtains plugins from ApplicationInfo.nativeLibraryDir, not the desktop install directory. Package libfy4_ewaib_support.so under APK `lib/arm64-v8a/` alongside matching libsatdump_core.so, libsatdump_interface.so, libc++_shared.so and other dependencies. Follow the official Gradle native-library packaging/extraction configuration. Add the pipeline JSON to the APK pipeline assets using the same layout as other pipelines. CMake desktop install paths alone do not install an Android plugin.

For standalone tests, push the three executables and the matching NDK libc++_shared.so to a disposable directory under /data/local/tmp, set LD_LIBRARY_PATH there, and run each on an authorized matching device/emulator. CTest on Windows cannot execute Android ELF binaries. Then test actual plugin loading and the real RF pipeline in the Android host. These runtime steps have not been performed in this workspace.
