# EWAIB SatDump 插件：Android 编译与分发指南

本文记录 Android arm64 插件的构建与检查流程，涵盖宿主库准备、NDK 编译、ELF 检查、分发目录和 APK 集成。早期 Windows 交叉编译记录使用便携 FFT；当前 nightly 构建配置使用 FFTW 3.3.10 单精度 ARM64 NEON 静态 PIC 库。构建和 ELF 检查不等于设备验收。

## 1. 已验证范围

| 项目 | 本次配置或结果 |
| --- | --- |
| SatDump | 官方 Android 1.2.2 |
| NDK | 27.0.12077973，Clang 18.0.1 |
| ABI | arm64-v8a / AArch64 |
| 最低 API | 26 |
| 构建类型 | Release |
| C++ 运行库 | 完整插件使用 c++_static；Core/Sources 默认 c++_shared |
| FFT | 当前 nightly 使用 FFTW 3.3.10 单精度 ARM64 NEON 静态 PIC；可显式关闭回退到便携内部 FFT |
| 插件产物 | libfy4_ewaib_support.so |
| 导出入口 | 全局 loader |
| ELF LOAD 对齐 | 0x4000，即 16 KiB |
| SO 大小 | 随工具链、链接和 strip 结果变化；不记录旧构建的固定大小 |
| Android 设备加载、解码和性能 | 尚未验证；没有设备吞吐、温度或长时间运行证据 |

完整插件已使用官方 APK 中的真实核心库和界面库链接成功，没有使用假宿主库，也没有忽略未解析符号来绕过链接。官方宿主使用较旧 NDK 构建，本次使用 NDK 27，最终 C++ ABI、异常和运行时行为仍须在目标设备验证。插件自身的 16 KiB 对齐不能证明旧宿主 APK 及其全部依赖支持 16 KiB 页设备。

## 2. 环境与文件布局

从插件仓库根目录运行后续命令。实际工作目录示例：

```powershell
Set-Location 'D:\0jfglzs-pt-project\lzh173-sat-research\fy2-lrit\EWAIB-sd-plugin'
```

准备以下工具和输入：

- Android NDK 的具体版本目录：`D:\AndroidSDK\ndk\27.0.12077973`。
- CMake 与 Ninja。本次使用 `D:\MSYS2\ucrt64\bin` 中的程序。
- SatDump 1.2.2 头文件。本次使用 `D:\SatDump\include\satdump`，上层 include 目录提供 Volk 等头文件。
- 同版本、同 ABI 的 Android `libsatdump_core.so` 与 `libsatdump_interface.so`。
- 复现当前 nightly 后端：使用 [scripts/build-android-fftw.sh](scripts/build-android-fftw.sh) 构建匹配 ABI 的 FFTW3f 静态 PIC 库及头文件。便携 FFT 版本可省略此项。

Windows SDK 头文件在本次 Android 编译中可用，但它的 Windows `.lib`、`.dll` 不能用于 Android 链接。优先使用与目标宿主完全对应的源码头文件和依赖。

构建脚本为 [scripts/build-android.ps1](scripts/build-android.ps1)。脚本将临时目录切到仓库的 `build/tmp`，避免系统盘空间不足导致编译失败，并在退出时恢复环境变量。

## 3. 准备真实 Android 宿主库

官方来源：

- [SatDump 1.2.2 发布页](https://github.com/SatDump/SatDump/releases/tag/1.2.2)
- [SatDump_Android_1.2.2.apk](https://github.com/SatDump/SatDump/releases/download/1.2.2/SatDump_Android_1.2.2.apk)

APK 本质为 ZIP。下载后仅提取所需 ABI 的库即可，不要混用其他版本或架构。本次实际下载时使用 HTTP Range 选择性读取 APK 条目以减少流量；正常复现可直接下载整包并提取：

```powershell
New-Item -ItemType Directory -Force build/android-sdk | Out-Null
curl.exe --fail --location --retry 2 `
  --output build/android-sdk/SatDump_Android_1.2.2.apk `
  https://github.com/SatDump/SatDump/releases/download/1.2.2/SatDump_Android_1.2.2.apk
if ($LASTEXITCODE -ne 0) { throw 'APK 下载失败' }
```

用 Python 提取两项文件，示例中的 `python` 可替换为本机 Python 路径：

```powershell
@'
from pathlib import Path
from zipfile import ZipFile
root = Path('build/android-sdk')
out = root / 'arm64-v8a'
out.mkdir(parents=True, exist_ok=True)
with ZipFile(root / 'SatDump_Android_1.2.2.apk') as apk:
    for name in ('libsatdump_core.so', 'libsatdump_interface.so'):
        (out / name).write_bytes(apk.read('lib/arm64-v8a/' + name))
'@ | python -
```

本次提取结果 SHA-256：

| 文件 | SHA-256 |
| --- | --- |
| libsatdump_core.so | A3664DD3BB27FDA66B955F7420BF223DF77B829F71B2E5A50756DAEFBF684BEC |
| libsatdump_interface.so | 810850505841E6CDB7311E07BF15A328B2D2BA1C76EC84E35EC571EC7DB158F7 |

这些哈希用于复核本次提取结果，不替代 APK 来源和签名验证。

## 4. 编译完整插件 SO

先构建与当前 nightly 配置一致的 FFTW 后端。在仓库根目录的 Bash 环境运行（Linux、macOS，或 Windows 的 MSYS/Git Bash；需要 `curl`、`sha256sum`、`tar`、`make`、`awk`、`grep`，路径不能包含空白）：

```bash
bash scripts/build-android-fftw.sh \
  --ndk 'D:/AndroidSDK/ndk/27.0.12077973' --jobs 2
```

Linux/macOS 请将 `--ndk` 替换为本机 NDK 27.0.12077973 路径，也可通过 `ANDROID_NDK_HOME` 或 `ANDROID_NDK_ROOT` 指定。脚本下载并校验固定 SHA-256 的 FFTW 3.3.10 发布包，使用其 `configure` 启用单精度、NEON、静态 PIC，关闭 FFTW 线程/OpenMP；候选并行仍由插件自己的 worker pool 提供。默认输出为 `build/android-fftw/install/include/fftw3.h` 和 `build/android-fftw/install/lib/libfftw3f.a`，可用 `--work-dir`、`--prefix` 修改目录。脚本检查生成配置、所有归档对象的 ELF64/AArch64 架构、NEON codelet 选择，并以严格符号解析链接一个共享库来检查 PIC 和意外动态依赖；它不在设备上运行 FFTW。

然后回到 PowerShell，使用真实 Android 宿主库构建完整插件：

```powershell
.\scripts\build-android.ps1 `
  -Ndk 'D:\AndroidSDK\ndk\27.0.12077973' `
  -Abi arm64-v8a -Api 26 -Mode Plugin -Stl c++_static `
  -SatDumpInclude 'D:\SatDump\include\satdump' `
  -SatDumpLibrary "$PWD\build\android-sdk\arm64-v8a\libsatdump_core.so" `
  -SatDumpInterfaceLibrary "$PWD\build\android-sdk\arm64-v8a\libsatdump_interface.so" `
  -FftwInclude "$PWD\build\android-fftw\install\include" `
  -FftwLibrary "$PWD\build\android-fftw\install\lib\libfftw3f.a" `
  -CMake 'D:\MSYS2\ucrt64\bin\cmake.exe' `
  -Ninja 'D:\MSYS2\ucrt64\bin\ninja.exe' `
  -Jobs 3
```

产物：

```text
build/android-arm64-v8a-plugin/libfy4_ewaib_support.so
```

官方 1.2.2 APK 没有 `libc++_shared.so` 依赖，因此本次完整插件选择 `c++_static`。脚本默认值仍为 `c++_shared`，适用于采用共享 C++ 运行库的其他宿主。不要只因静态链接成功就认定跨库 C++ ABI 已完全兼容。

上述命令显式启用 FFTW，与当前 nightly 的后端选择一致。FFTW 必须匹配目标 ABI，并可用于共享库链接；不能使用 Windows FFTW import library。静态链接 FFTW 不需要在 APK 另放 `libfftw3f.so`。`EWAIB_USE_FFTW=ON` 缺少有效库时会配置失败，不会静默回退。

如需便携内部 FFT 版本，删除 `-FftwInclude` 和 `-FftwLibrary` 两项；PowerShell 脚本会显式传入 `EWAIB_USE_FFTW=OFF`。直接使用 CMake 则必须自行指定 `-DEWAIB_USE_FFTW=OFF`。这是独立的构建选择，不保证能解决宿主 C++ ABI 或加载问题。Windows 版本的性能结果不能直接外推至 Android。

脚本还支持 `-ExtraIncludes` 补充依赖头目录，以及其他 ABI；本次仅验证 arm64-v8a。更换 NDK、ABI 或 C++ 运行库时，建议使用新的构建目录，避免旧缓存混入。

### 仅编译核心或检查源码

`-Mode Core`：生成解码核心静态库和三个 Android 测试程序，不生成插件。

`-Mode Sources -SatDumpInclude '<头文件目录>'`：在核心构建基础上，编译注册、处理模块和 UI 对象，检查 Android 源码兼容性，不链接插件。

这两个模式默认使用共享 C++ 运行库；Windows CTest 无法直接执行其中的 Android ELF 测试程序。

## 5. 检查 SO

使用同一 NDK 的工具：

```powershell
$llvm = 'D:\AndroidSDK\ndk\27.0.12077973\toolchains\llvm\prebuilt\windows-x86_64\bin'
$so = 'build/android-arm64-v8a-plugin/libfy4_ewaib_support.so'
& "$llvm\llvm-readelf.exe" -h $so
& "$llvm\llvm-readelf.exe" -d $so
& "$llvm\llvm-readelf.exe" --dyn-syms --wide $so | Select-String ' loader$'
& "$llvm\llvm-readelf.exe" -l $so
```

本次检查确认：

- ELF64、AArch64、DYN shared object。
- SONAME 为 `libfy4_ewaib_support.so`。
- 动态符号表存在 GLOBAL `loader` 函数。
- NEEDED 为 `libsatdump_core.so`、`libsatdump_interface.so`、`libm.so`、`libdl.so`、`libc.so`。
- 不需要额外随插件分发 `libc++_shared.so`。
- LOAD 段对齐为 `0x4000`。

动态库中存在 UND 导入符号本身正常，应由声明的宿主和系统依赖解析。最终解析和加载结果以 Android linker 日志及真实运行结果为准。

## 6. 整理分发包

推荐目录：

```text
EWAIB-Android-arm64-v8a-SatDump-1.2.2.zip
├── lib/
│   └── arm64-v8a/
│       └── libfy4_ewaib_support.so
├── pipelines/
│   └── FY4-EWAIB.json
└── ANDROID.md
```

`pipelines/` 是交付包中的来源目录，集成 APK 时须放到宿主实际使用的 pipeline assets 布局。ZIP 不能当作 APK 直接安装，也不是自动插件安装器。

打包命令：

```powershell
New-Item -ItemType Directory -Force `
  build/android-deliverable/lib/arm64-v8a, `
  build/android-deliverable/pipelines | Out-Null
Copy-Item build/android-arm64-v8a-plugin/libfy4_ewaib_support.so `
  build/android-deliverable/lib/arm64-v8a/ -Force
& "$llvm\llvm-strip.exe" --strip-unneeded `
  build/android-deliverable/lib/arm64-v8a/libfy4_ewaib_support.so
if ($LASTEXITCODE -ne 0) { throw 'strip 失败' }
Copy-Item pipelines/FY4-EWAIB.json build/android-deliverable/pipelines/ -Force
Copy-Item ANDROID.md build/android-deliverable/ -Force
Compress-Archive -Path build/android-deliverable/* `
  -DestinationPath build/EWAIB-Android-arm64-v8a-SatDump-1.2.2.zip -Force
Get-FileHash build/android-deliverable/lib/arm64-v8a/libfy4_ewaib_support.so -Algorithm SHA256
```

保留原始未去符号产物用于调试，只对分发副本执行 strip。分发包不包含从官方 APK 提取的宿主库；接收者必须使用匹配的 SatDump 宿主。发布时注明宿主版本、ABI、最低 API、FFT 后端和设备验证状态，遵守仓库及相关依赖许可证。

## 7. 集成到 Android SatDump

SatDump 1.2.2 Android 从 `ApplicationInfo.nativeLibraryDir` 扫描插件。插件须进入 APK 的：

```text
lib/arm64-v8a/libfy4_ewaib_support.so
```

只把 SO 放入 assets/plugins、Windows 插件目录或应用私有 files/plugins，不会按这条官方加载链生效。

推荐在官方 Android 工程中集成并重建 APK。在 `android/CMakeLists.txt` 的既有 `add_subdirectory(..)` 之后、`satdump_core` 和 `satdump_interface` 已存在时添加：

```cmake
set(EWAIB_BUILD_PLUGIN ON CACHE BOOL "" FORCE)
set(EWAIB_CHECK_PLUGIN_SOURCES OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(EWAIB_USE_FFTW ON CACHE BOOL "" FORCE)
add_subdirectory("/path/to/EWAIB-sd-plugin" "${CMAKE_BINARY_DIR}/ewaib")
```

父工程需要提供 SatDump 和依赖头文件路径；插件会复用实际的 `satdump_core`、`satdump_interface` 和 `fftw` target。官方 Android 完整工程还需要 Volk、FFTW3f、PNG、CPU features、zlib、wolfSSL、nng、curl、zstd 和 TIFF 等依赖，NDK 本身不提供它们。

若使用预编译 SO，通过 Gradle 的 jniLibs 输入将它加入目标 ABI 原生库目录，并确保最终 APK 的原生库包含该插件。使用官方既有 native-library 打包/提取配置；1.2.2 工程使用 `useLegacyPackaging=true` 和 `extractNativeLibs=true`。同时按官方工程的 assets 生成方式纳入 `FY4-EWAIB.json`。避免仅修改临时生成、下一次构建会被覆盖的 assets。

构建后签名 APK，再安装至设备。修改现有 APK 会使原签名失效；不同签名无法直接覆盖安装原应用。这里未执行 APK 重打包、签名或设备安装，不提供已验证的 APK 成品。

## 8. 当前移动端实现与设备验收

当前代码复用每线程、每 FFT 长度的计划与 `fftwf_malloc` 对齐工作区；live IQ 队列最多保留 8 个可复用块，每块容量不超过 1,048,576 个复采样，减少常见输入块的重复分配。队列仍按容量丢弃最旧数据并报告丢样，不承诺过载下无损。UI 根据字体与可用宽度切换两列或堆叠统计，显示 Real-time factor、Input backlog、Dropped samples，并在 Performance details 中显示 FFT backend、Workers、Overruns 和解码时间预算。这些是源码实现事实，没有 Android 手机上的速度、内存、温升或视觉验收证据。

桌面 FFTW 对 2.88 Msps、1 秒 fixture、Both IQ / Both LDRO、2 workers 的两次观测总时间为 527.8198 / 384.8521 ms；这是同一当前版本的两次运行，不是旧版/新版基线对比，也不是 Android 设备性能。仅将该 2.88 Msps fixture 的 `fs` 改成 1.5 Msps 不会重采样，不能作为有效的 1.5 Msps 性能或解码证据。详见 [PERFORMANCE.md](PERFORMANCE.md)。

设备连接后，至少验证：

1. 设备 ABI 支持 arm64-v8a，系统 API 不低于 26。
2. SatDump 启动日志显示插件加载成功，没有 `dlopen failed`、`cannot locate symbol` 或缺库信息。
3. 出现 FY-4 EWAIB 流水线及三个友好名称窗口。
4. 使用固定 IQ 验证 LoRa 输出，再以合法 SW fixture 验证文件恢复和最终 CRC。
5. 验证实时开始、停止、取消以及连续运行；观察处理倍率、Dropped samples 和 Overruns。
6. 在目标手机测试实际吞吐、温度和长时间内存占用，不能仅凭桌面结果认定通过。

独立测试可将 `live_iq_queue_test`、`interface_tests`、`upstream_business_test` 推送到 `/data/local/tmp` 下的专用目录运行。若它们采用默认 c++_shared 构建，还需推送匹配 NDK/ABI 的 `libc++_shared.so` 并设置 `LD_LIBRARY_PATH`。本次没有连接设备，因此这些 Android 测试程序尚未实际执行。

## 9. 常见问题

| 现象 | 检查方向 |
| --- | --- |
| 链接出现 ImGui 或 UI 符号缺失 | 是否传入匹配的 SatDump 界面库，头文件版本是否一致 |
| ELF 架构不匹配 | 核心库、界面库、插件是否来自同一 ABI |
| 缺少 libc++_shared.so | 构建时选择的 STL 与 APK 提供的运行库是否一致 |
| 插件文件存在但不加载 | 是否进入 nativeLibraryDir，APK 原生库提取配置是否正确 |
| 插件加载但无流水线 | pipeline JSON 是否纳入实际 assets，是否被生成任务覆盖 |
| cannot locate symbol | 宿主版本、C++ ABI、依赖导出是否一致；从 linker 日志定位具体符号 |
| Android 明显慢于 Windows | FFTW 是否启用、线程数、热降频和实际信号负载；重新做设备基准 |
| 系统盘满导致写入失败 | 确认 build/tmp 和工程盘空间，脚本会临时设置 TEMP/TMP/TMPDIR |

## 10. Git 记录

- `cad0e14`：插件实现、性能优化和官方风格 UI 基线。
- `e30fa97`：Android 核心/源码检查及构建脚本。
- `ecb04cb`：对接官方 APK 的真实库并成功链接完整 Android 插件。

本指南是后续文档整理；可在仓库内用 `git log --oneline` 查看最新记录。构建产物及提取的 APK/宿主库位于忽略的 build 目录，不进入源码提交。
