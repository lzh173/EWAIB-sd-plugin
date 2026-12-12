# 通用 SatDump 外部插件 GitHub Actions 构建指南

本文介绍如何为独立仓库中的 SatDump C++ 插件建立 Windows、Linux、Android 构建、检查、打包及 nightly 发布流程。示例以 **SatDump 1.2.2、Windows x64/MSVC、Ubuntu 24.04 x86_64、Android arm64-v8a** 为参考组合；其他版本必须重新确认接口、依赖和 ABI。

阅读顺序：先完成第 1–4 节的版本与构建约定，再复制第 5–8 节所需的 job，最后采用第 10–11 节的打包发布步骤。第 9 节 FFTW 和第 12 节缓存均为可选。所有模板都需替换插件名称和路径；它们提供可复用结构，尚未作为另一个独立插件执行三平台构建。

指南根据本仓库已通过的 [三平台工作流](.github/workflows/build.yml) 整理。完整验证记录见 [Actions run 48929904408](https://github.com/lzh173/EWAIB-sd-plugin/actions/runs/48929904408)，对应提交 `5655f0324d9d31dfbbc40621a58489b2d41773b2`。其中的 EWAIB 解码器、FFTW 和业务流水线不是每个 SatDump 插件都需要的依赖。

> 建议先完成一个平台的真实宿主链接与加载，再扩展矩阵。CI 的编译、链接和符号检查不能代替真实 SatDump 中的插件加载、流水线执行或 RF/设备测试。

## 1. 先确定构建契约

开始写 YAML 前，将以下内容记录进仓库。不能只写“支持 SatDump”。

| 项目 | 需要固定或明确的内容 |
| --- | --- |
| 宿主 | SatDump 版本或提交、发行包名称、下载地址、SHA-256 |
| 目标 | 操作系统、CPU 架构、Linux 发行版基线、Android ABI/API |
| 工具链 | MSVC 工具集、GCC/Clang、NDK 完整版本、C++ 标准 |
| 头文件 | 对应宿主源码或 SDK，以及 VOLK、ImGui、JSON、日志等传递依赖 |
| 链接库 | 真正目标平台的 `satdump_core`；使用界面 API 时还需对应界面库或宿主实际导出库 |
| 可选库 | FFTW、VOLK 等采用宿主动态库还是插件私有静态库 |
| 资源 | pipeline JSON、配置、图标或查找表等实际运行资源 |
| 检查 | 纯核心测试、插件入口、架构、动态依赖、必要的设备测试 |
| 发布 | PR 只验证；main 成功后更新 nightly；是否允许手动发布 |

SatDump 插件会跨动态库边界使用 C++ 类型。相同源码版本不自动保证 ABI 相同：编译器、标准库、构建选项和宿主依赖都可能影响兼容性。Windows 的 MinGW DLL 不能仅因同为 x64 就视为兼容 MSVC 宿主。

两种常见模式：

- **源码树内构建**：把插件作为子目录加入对应 SatDump 源码构建，复用 `satdump_core` 等 target 和依赖传播。
- **外部插件构建**：拉取匹配头文件，下载或自行构建匹配宿主库，独立生成 DLL/SO。本文主要讨论这种模式。

## 2. 推荐仓库布局

```text
my-satdump-plugin/
├── CMakeLists.txt
├── main.cpp
├── src/
├── tests/
├── pipelines/
├── scripts/
│   ├── prepare-ci-sdk.py
│   └── prepare-windows-sdk.ps1
├── .github/workflows/build.yml
├── README.md
└── LICENSE
```

依赖准备、二进制检查等复杂逻辑放脚本，YAML 负责组织步骤。这样本地能够复现同一条构建路径。

本仓库提供的辅助脚本可作为起点：

| 脚本 | 当前实现及移植边界 |
| --- | --- |
| [prepare-ci-sdk.py](scripts/prepare-ci-sdk.py) | 固定提取 SatDump 1.2.2 Windows ZIP、Linux DEB、Android APK 中的构建输入；不是通用包管理器。当前下载器没有强制校验宿主发行包 SHA-256，移植时应补充。 |
| [prepare-windows-sdk.ps1](scripts/prepare-windows-sdk.ps1) | 从实际 DLL 导出表生成 x64 MSVC 导入库，正确区分函数与 DATA，并生成 VOLK 3.1.2 头文件。当前生成 core/FFTW 导入库；其他宿主 DLL 需要扩展。 |
| [build-android-fftw.sh](scripts/build-android-fftw.sh) | 可选：固定 FFTW 3.3.10、NDK 27.0.12077973、API 26、ARM64 NEON、静态 PIC；不用 FFTW 的插件无需引入。 |

脚本的许可证也应随移植保留。下载输入建议保存 URL、版本、摘要和解包记录；依赖存在缓存中不代表内容正确。

## 3. CMake 最小外部插件结构

以下是通用结构示例，假设入口位于 `main.cpp`。`MYPLUGIN_*` 是**示例自定义选项**；`EWAIB_*` 是本项目自定义选项，两者都不是 SatDump 内置参数。

```cmake
cmake_minimum_required(VERSION 3.16)
project(my_satdump_plugin LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(MYPLUGIN_BUILD_PLUGIN "Build the loadable SatDump plugin" ON)
set(SATDUMP_EXTRA_INCLUDE_DIRS "" CACHE STRING "Dependency header directories")

if(MSVC)
  add_compile_options(/EHsc /utf-8)
endif()

# 可将纯算法单独做成 myplugin_core，供主机测试使用。
# add_library(myplugin_core STATIC src/decoder.cpp)
# set_target_properties(myplugin_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MYPLUGIN_BUILD_PLUGIN)
  if(NOT TARGET satdump_core)
    find_path(SATDUMP_INCLUDE_DIR core/plugin.h PATH_SUFFIXES satdump REQUIRED)
    find_library(SATDUMP_CORE_LIBRARY NAMES satdump_core REQUIRED)
    add_library(satdump_core UNKNOWN IMPORTED)
    set_target_properties(satdump_core PROPERTIES
      IMPORTED_LOCATION "${SATDUMP_CORE_LIBRARY}"
      INTERFACE_INCLUDE_DIRECTORIES "${SATDUMP_INCLUDE_DIR};${SATDUMP_INCLUDE_DIR}/..")
  endif()

  add_library(my_satdump_plugin SHARED main.cpp)
  target_include_directories(my_satdump_plugin PRIVATE ${SATDUMP_EXTRA_INCLUDE_DIRS})
  target_link_libraries(my_satdump_plugin PRIVATE satdump_core)

  # 如果代码使用界面库 API，传入匹配目标平台的实际链接库。
  set(SATDUMP_INTERFACE_LIBRARY "" CACHE FILEPATH "Host UI link library")
  if(TARGET satdump_interface)
    target_link_libraries(my_satdump_plugin PRIVATE satdump_interface)
  elseif(SATDUMP_INTERFACE_LIBRARY)
    target_link_libraries(my_satdump_plugin PRIVATE "${SATDUMP_INTERFACE_LIBRARY}")
  endif()

  if(WIN32)
    set_target_properties(my_satdump_plugin PROPERTIES
      PREFIX "" WINDOWS_EXPORT_ALL_SYMBOLS ON)
  endif()
endif()

include(CTest)
# if(BUILD_TESTING)
#   add_executable(myplugin_core_test tests/core_test.cpp)
#   target_link_libraries(myplugin_core_test PRIVATE myplugin_core)
#   add_test(NAME myplugin_core_contract COMMAND myplugin_core_test)
# endif()
```

使用对应版本的 `PLUGIN_LOADER(...)` 宏定义插件入口，并检查最终导出的 C 名称 `loader`。不要只检查文件存在。上例开启 Windows 全符号导出是便捷起点；成熟插件可收紧为明确导出入口，遵循宿主版本要求。

如果可选加速库被用户明确开启，找不到库时应配置失败；显式关闭才走 fallback。配置日志最好输出最终后端。否则 CI 可能以为测了 FFTW，实际只构建了便携 FFT。

## 4. 工作流公共设置

下面各平台的 job 片段插入同一个 `jobs:` 下。将 target 名、文件名、pipeline 和选项换成自己的实现。辅助脚本必须已放入新仓库并按目标版本适配。

```yaml
name: Build SatDump plugin

on:
  push:
    branches: [main]
    paths-ignore: ['**.md', 'LICENSE']
  pull_request:
    paths-ignore: ['**.md', 'LICENSE']
  workflow_dispatch:
    inputs:
      publish_nightly:
        description: Publish nightly after successful builds
        type: boolean
        default: false

permissions:
  contents: read

concurrency:
  group: build-${{ github.workflow }}-${{ github.ref }}
  cancel-in-progress: true

env:
  SATDUMP_REF: '1.2.2'

jobs:
  # 把后续 job 放到这里；保持两个空格缩进。
```

此配置没有 `schedule`。忽略 Markdown 意味着纯文档提交不更新构建包中的文档；需要重打包时可手动运行。

示例沿用参考项目验证过的 `checkout@v4`、`upload-artifact@v4`、`download-artifact@v4`。实际采用时应检查当前受支持版本及 runner 要求；需要更强可复现性时固定 action 的完整提交 SHA，升级后重新验证。GitHub Enterprise Server 的 artifact action 支持情况应另查部署版本。

不要使用有写权限的 `pull_request_target` 执行来自 PR 的任意构建脚本。普通 PR 构建只需要只读权限；发布权限仅授予发布 job。

## 5. 核心测试独立于宿主和交叉编译

如果插件有可独立运行的算法、解析器或队列，把它们做成 host executable，在 Ubuntu/Windows 上运行。以下片段要求你已经实现对应选项和测试；没有核心代码时可省略该 job，并调整发布 job 的 `needs`。

```yaml
  core:
    strategy:
      fail-fast: false
      matrix:
        os: [ubuntu-24.04, windows-2022]
    runs-on: ${{ matrix.os }}
    timeout-minutes: 15
    steps:
      - uses: actions/checkout@v4
      - name: Configure host tests
        run: cmake -S . -B build/core -DMYPLUGIN_BUILD_PLUGIN=OFF -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
      - name: Build host tests
        run: cmake --build build/core --config Release --parallel 2
      - name: Run host tests
        run: ctest --test-dir build/core -C Release --output-on-failure --no-tests=error
```

只有注释掉的测试模板时，`--no-tests=error` 会失败，这是为了防止零测试被误报为测试通过。数值实现有多个后端时，分别构建和运行对应测试，并确认编译定义与链接库确实传到测试 target。

## 6. Windows：匹配 MSVC 宿主

先区分两种 CI 路径：

1. **使用官方预编译宿主**：下载与 SatDump 版本匹配的 portable 包或 SDK，只提取头文件、DLL 和导入库；插件不需要重新编译 SatDump。
2. **从 SatDump 源码构建宿主**：必须先按 SatDump 该版本的 Windows 依赖文档安装完整依赖（通常包括 VOLK、PNG、TIFF、curl、zstd、图像/压缩库以及构建工具），并把 include/lib 前缀传给 SatDump 和插件。不能把“拉取 SatDump 源码”误认为已经提供这些第三方依赖，也不能只安装 VOLK 就宣称宿主可构建。

在 GitHub-hosted Windows runner 上，优先使用 SatDump 官方发行包或 SatDump 项目明确支持的 vcpkg/依赖安装流程。不要在通用模板中猜测一个固定 vcpkg triplet、库版本或安装目录；它们必须和 SatDump 的锁定版本、MSVC 工具集及 CMake 配置一致。若源码配置报 `volk/volk.h`、`png.h`、`tiffio.h`、`curl/curl.h` 或 `zstd.h` 缺失，应回到宿主依赖安装步骤，而不是修改插件 include 路径来掩盖问题。

准备步骤必须得到匹配宿主的头文件及 `.lib`。官方 portable 中没有所需导入库时，可以根据**该 DLL 的实际导出表**生成 `.def`，再用 MSVC `lib.exe /machine:x64` 生成导入库。

关键点：

- C++ 修饰名必须原样保留；不能把 dumpbin 的反修饰说明当作导出名。
- 导出数据必须在 `.def` 标注 `DATA`；函数和数据不能一律处理。
- `lib.exe` 生成导入库只解决链接元数据，不会转换 C++ ABI。
- 用到其他 DLL 的 API 时，也要准备它们的导入库。不能假设所有 ImGui/UI API 都在 core DLL；按宿主实际导出检查。
- DLL 形式的 FFTW 头文件可能需要 `FFTW_DLL` 编译定义。仅在对应动态库配置启用，不能套到静态库。

以下片段使用本仓库辅助脚本约定；插件不使用 FFTW 时，可在移植脚本中删除对应准备逻辑。

```yaml
  windows:
    runs-on: windows-2022
    timeout-minutes: 25
    steps:
      - uses: actions/checkout@v4
      - uses: actions/checkout@v4
        with:
          repository: SatDump/SatDump
          ref: ${{ env.SATDUMP_REF }}
          path: build/satdump-source
          submodules: false
      - uses: actions/checkout@v4
        with:
          repository: gnuradio/volk
          ref: v3.1.2
          path: build/volk-source
          submodules: false
      - run: python -m pip install mako==1.3.10
      - name: Prepare matching SDK
        shell: pwsh
        run: |
          python scripts/prepare-ci-sdk.py windows
          if ($LASTEXITCODE -ne 0) { throw 'SDK extraction failed' }
          ./scripts/prepare-windows-sdk.ps1 -SdkRoot "$PWD/build/ci-sdk" -Python (Get-Command python.exe).Source
      - name: Configure and build
        shell: pwsh
        run: |
          cmake -S . -B build/windows -G 'Visual Studio 17 2022' -A x64 `
            -DMYPLUGIN_BUILD_PLUGIN=ON -DBUILD_TESTING=OFF `
            -DSATDUMP_INCLUDE_DIR="$PWD/build/satdump-source/src-core" `
            -DSATDUMP_EXTRA_INCLUDE_DIRS="$PWD/build/ci-sdk/include" `
            -DSATDUMP_CORE_LIBRARY="$PWD/build/ci-sdk/lib/satdump_core.lib"
          if ($LASTEXITCODE -ne 0) { throw 'Configure failed' }
          cmake --build build/windows --config Release --parallel 2
          if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
      - name: Package
        shell: pwsh
        run: |
          $dll = 'build/windows/Release/my_satdump_plugin.dll'
          if (!(Test-Path $dll)) { throw "Missing $dll" }
          # 在这里执行 dumpbin /headers、/exports、/dependents；见下文。
          New-Item -ItemType Directory -Force build/package/plugins,build/package/pipelines | Out-Null
          Copy-Item $dll build/package/plugins/
          Copy-Item pipelines/*.json build/package/pipelines/
          Copy-Item README.md,LICENSE build/package/
          $hash = (Get-FileHash $dll -Algorithm SHA256).Hash.ToLowerInvariant()
          "$hash  plugins/my_satdump_plugin.dll" | Set-Content -Encoding utf8 build/package/SHA256SUMS
      - uses: actions/upload-artifact@v4
        with:
          name: plugin-Windows-x64-SatDump-1.2.2
          path: build/package/
          retention-days: 7
          if-no-files-found: error
```

在已初始化的 MSVC Developer PowerShell 中，检查命令为：

```powershell
dumpbin /headers build/windows/Release/my_satdump_plugin.dll
dumpbin /exports build/windows/Release/my_satdump_plugin.dll
dumpbin /dependents build/windows/Release/my_satdump_plugin.dll
```

普通 Actions PowerShell 未必已将 dumpbin 加入 PATH，可用 `vswhere` 查找 MSVC 的 `bin/Hostx64/x64`，参考辅助脚本。把结果转成断言：机器类型应为 x64、导出表应包含**精确的 `loader` 名称**，依赖应符合宿主环境；原生命令非零退出要立即失败。加载或运行测试时，SatDump runtime DLL 所在目录也必须可被 Windows loader 找到。

## 7. Linux：构建基线就是分发约束

以 Ubuntu 24.04 runner 链接官方 Ubuntu 24.04 发行库，可以作为该组合的构建证据。不能据此保证产物能在 Ubuntu 20.04、所有 Debian 或所有 Linux 上运行：glibc、libstdc++ 符号版本及第三方依赖可能更高。

本节示例使用 **官方预编译 SatDump DEB**，插件 job 不重新构建 SatDump，因此 `prepare-ci-sdk.py linux` 只负责提取宿主库，系统包按插件实际头文件需求安装。如果你改为从 SatDump 1.2.2 源码构建宿主，先安装 SatDump 自身的完整依赖；该列表不能用插件的最小依赖替代：

```bash
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential cmake ninja-build pkg-config \
  libfftw3-dev libpng-dev libtiff-dev libjemalloc-dev \
  libcurl4-openssl-dev libvolk-dev libnng-dev libzstd-dev
```

SatDump 版本或构建选项变化时，以对应源码的 `README`/`CMakeLists.txt` 为准。`libpng-dev`、`libtiff-dev`、`libcurl4-openssl-dev`、`libzstd-dev`、`libnng-dev` 和 `libjemalloc-dev` 是宿主源码配置常见的缺失项；报错时应补齐宿主依赖或使用官方预编译宿主，而不是把系统库路径硬塞进插件 target。若采用源码宿主，必须把同一构建树产生的 `satdump_core`、传递头文件和必要的 interface 库传给插件。

```yaml
  linux:
    runs-on: ubuntu-24.04
    timeout-minutes: 25
    steps:
      - uses: actions/checkout@v4
      - uses: actions/checkout@v4
        with:
          repository: SatDump/SatDump
          ref: ${{ env.SATDUMP_REF }}
          path: build/satdump-source
          submodules: false
      - name: Install build dependencies
        run: |
          sudo apt-get update -qq
          sudo apt-get install -y --no-install-recommends ninja-build libvolk-dev
      - run: python3 scripts/prepare-ci-sdk.py linux
      - name: Configure and build
        run: |
          cmake -S . -B build/linux -G Ninja \
            -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
            -DMYPLUGIN_BUILD_PLUGIN=ON \
            -DSATDUMP_INCLUDE_DIR="$PWD/build/satdump-source/src-core" \
            -DSATDUMP_EXTRA_INCLUDE_DIRS=/usr/include \
            -DSATDUMP_CORE_LIBRARY="$PWD/build/ci-sdk/lib/satdump_core.so" \
            -DSATDUMP_INTERFACE_LIBRARY="$PWD/build/ci-sdk/lib/satdump_interface.so"
          cmake --build build/linux --parallel 2
      - name: Inspect and package
        run: |
          so=build/linux/libmy_satdump_plugin.so
          test -f "$so"
          readelf -h "$so" > build/elf-header.txt
          grep -q 'Machine:.*X86-64' build/elf-header.txt
          nm -D --defined-only "$so" > build/exports.txt
          grep -Eq '[[:space:]]T[[:space:]]loader$' build/exports.txt
          readelf -d "$so"
          readelf --version-info "$so"
          mkdir -p build/package/plugins build/package/pipelines
          cp "$so" build/package/plugins/
          cp pipelines/*.json build/package/pipelines/
          cp README.md LICENSE build/package/
          (cd build/package && sha256sum plugins/libmy_satdump_plugin.so > SHA256SUMS)
      - uses: actions/upload-artifact@v4
        with:
          name: plugin-Linux-x86_64-SatDump-1.2.2
          path: build/package/
          retention-days: 7
          if-no-files-found: error
```

列出 `DT_NEEDED` 后，还应按项目的依赖白名单检查。不要通过忽略全部未解析符号来“修好”链接。插件若需要宿主进程提供某些 API，必须明确列出并验证；通常优先链接真实 core/interface 库。对于能够完全通过显式共享库解决的目标，增加 `-Wl,-z,defs` 可提前发现缺符号。

如果要支持更旧系统，使用与宿主兼容的较老构建容器及依赖，并在该基线上验证。仅将产物名改成 `Linux` 不会扩大兼容范围。

## 8. Android：在 Ubuntu 上交叉编译

Android job 运行在 Ubuntu，不代表它可以链接 Ubuntu 的 `.so`、`.a`。所有**目标库**必须是 Android 对应 ABI/API 构建。仅在确认兼容时复用平台无关头文件；不要把整套 `/usr/include` 放进 Android include 路径，否则可能意外选中 glibc 头。

以下示例沿用已验证的 NDK/API 组合和 VOLK 头文件用法。`c++_static` 是参考宿主组合的构建选择，不是所有插件的通用答案；与宿主跨库传递 STL、异常或分配对象时，应优先匹配其工具链与运行库策略并实测。

```yaml
  android:
    runs-on: ubuntu-24.04
    timeout-minutes: 35
    steps:
      - uses: actions/checkout@v4
      - uses: actions/checkout@v4
        with:
          repository: SatDump/SatDump
          ref: ${{ env.SATDUMP_REF }}
          path: build/satdump-source
          submodules: false
      - uses: android-actions/setup-android@v3
        with:
          packages: platform-tools
      - name: Install NDK and header inputs
        run: |
          sudo apt-get update -qq
          sudo apt-get install -y --no-install-recommends ninja-build libvolk-dev
          sdkmanager 'ndk;27.0.12077973'
          mkdir -p build/dependency-headers
          cp -r /usr/include/volk build/dependency-headers/
      - run: python3 scripts/prepare-ci-sdk.py android
      - name: Configure and build
        run: |
          cmake -S . -B build/android -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE="$ANDROID_HOME/ndk/27.0.12077973/build/cmake/android.toolchain.cmake" \
            -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
            -DANDROID_STL=c++_static -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON \
            -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
            -DMYPLUGIN_BUILD_PLUGIN=ON \
            -DSATDUMP_INCLUDE_DIR="$PWD/build/satdump-source/src-core" \
            -DSATDUMP_EXTRA_INCLUDE_DIRS="$PWD/build/dependency-headers" \
            -DSATDUMP_CORE_LIBRARY="$PWD/build/ci-sdk/arm64-v8a/libsatdump_core.so" \
            -DSATDUMP_INTERFACE_LIBRARY="$PWD/build/ci-sdk/arm64-v8a/libsatdump_interface.so"
          cmake --build build/android --parallel 2
      - name: Inspect and package
        run: |
          llvm="$ANDROID_HOME/ndk/27.0.12077973/toolchains/llvm/prebuilt/linux-x86_64/bin"
          so=build/android/libmy_satdump_plugin.so
          "$llvm/llvm-readelf" -h "$so" > build/android-header.txt
          grep -q 'Machine:.*AArch64' build/android-header.txt
          "$llvm/llvm-readelf" -d "$so"
          "$llvm/llvm-readelf" -lW "$so"
          "$llvm/llvm-nm" -D --defined-only "$so" > build/android-exports.txt
          grep -Eq '[[:space:]]T[[:space:]]loader$' build/android-exports.txt
          mkdir -p build/package/lib/arm64-v8a build/package/pipelines
          cp "$so" build/package/lib/arm64-v8a/
          "$llvm/llvm-strip" --strip-unneeded build/package/lib/arm64-v8a/libmy_satdump_plugin.so
          cp pipelines/*.json build/package/pipelines/
          cp README.md LICENSE build/package/
          (cd build/package && sha256sum lib/arm64-v8a/libmy_satdump_plugin.so > SHA256SUMS)
      - uses: actions/upload-artifact@v4
        with:
          name: plugin-Android-arm64-v8a-SatDump-1.2.2
          path: build/package/
          retention-days: 7
          if-no-files-found: error
```

Android 检查还应覆盖：

1. ELF 为 ELF64/AArch64，`DT_NEEDED` 不出现桌面库或缺失的额外运行库。
2. 按所需页大小检查所有 `PT_LOAD` 的 `p_align` 以及 offset/vaddr 对齐；NDK 27 配置灵活页大小后仍需检查最终 ELF。
3. 若宿主希望通过 APK 原生库目录发现插件，SO 必须集成到匹配 APK 的 `lib/arm64-v8a/`；pipeline 等资源也需进入宿主实际读取的位置。
4. **16 KiB ELF 段对齐不等于 APK 完整支持 16 KiB 页**：其他 SO、APK ZIP 对齐、安装方式和宿主本身同样相关。
5. Ubuntu runner 不能直接运行 AArch64 Android `ctest`。需要匹配设备或模拟器，并提供真正的部署与执行步骤；否则只报告交叉编译通过。

SO ZIP 是集成材料，不是可直接安装的 APK。修改/重签 APK 还会影响原有签名、更新和数据保留，分发说明应写清楚。

## 9. 可选 FFTW：检查最终绑定，不能只看配置标签

不使用 FFTW 的插件跳过本节。使用时，应明确动态共享宿主版本，还是静态私有版本。

### 9.1 私有静态库的链接顺序

宿主可能已经导出同名 FFTW API。如果静态归档放在宿主 `.so` 后面，一部分 API 可能由宿主满足，最后形成“部分静态、部分宿主”的混合实现。

```cmake
# 真实静态库路径放在 core 和宿主库之间。
# 仅放一个 INTERFACE wrapper 不足以证明最终顺序，需检查实际链接命令。
target_link_libraries(my_satdump_plugin PRIVATE
  myplugin_core "${FFTW3F_LIBRARY}" satdump_core)

# 适用于本例 GNU/LLVM ELF 链接器和此归档名称。
if(ANDROID AND FFTW3F_LIBRARY MATCHES "libfftw3f\\.a$")
  target_link_options(my_satdump_plugin PRIVATE "LINKER:--exclude-libs,libfftw3f.a")
endif()
```

`--exclude-libs` 用于隐藏归档符号、避免抢占；它**不会强制提取尚未需要的归档成员**。用 `cmake --build ... --verbose` 确认真实库顺序。若库依靠无引用注册对象，才考虑窄范围 whole-archive，并验证体积和符号；不应对全部宿主库使用。

### 9.2 最终 ELF 检查

```bash
# strip 前检查内部实现，命名模式以目标库实际符号为准。
llvm-nm --defined-only libmy_satdump_plugin.so > symbols.txt
grep -E 'fftwf_.*neon' symbols.txt

# 私有 FFTW 方案不应导入或公开任何 fftwf_* 动态符号。
llvm-nm -D libmy_satdump_plugin.so > dynamic-symbols.txt
if grep -E '[[:space:]]fftwf_' dynamic-symbols.txt; then
  echo 'Unexpected FFTW dynamic binding'
  exit 1
fi
llvm-readelf -d libmy_satdump_plugin.so
```

这里的零动态 FFTW 符号规则仅适用于**静态私有方案**，动态共享宿主 FFTW 时应采用对应的依赖和 ABI 检查。后端字符串只代表编译分支；最终绑定、NEON codelet 存在和设备实际执行是三个不同证据层级。

FFTW autotools 脚本还需注意：干净目录中直接 `make libfftw3f.la` 不会自动完成所有子目录构建。参考脚本先递归构建配置树，再只复制归档与头文件，避免把跨编译工具的安装流程当作必要步骤。库必须使用正确架构和 PIC，归档内每个对象都应检查。

## 10. Artifact、安装目录与校验

推荐每个平台上传独立 artifact，名称带上插件、架构、宿主版本；Android 可再加 API，Linux 可再加发行版基线。artifact 名必须唯一，避免并行 job 互相覆盖。

桌面包可组织为：

```text
plugins/<插件 DLL 或 SO>
pipelines/<实际 pipeline JSON>
README.md
LICENSE
SHA256SUMS
```

此目录是**分发组织方式**。安装时按宿主实际插件和资源目录复制，不要把包结构当成所有 SatDump 的固定安装规则。Android 使用 APK 的原生库目录及资源布局。

建议同时保留：

- 未 strip 的产物或独立调试符号，放在诊断 artifact 中。
- 分发包内的二进制 SHA-256；最终 ZIP 外层再生成一份 SHA-256。
- 提交 SHA、宿主版本、工具链、目标 ABI、依赖摘要和检查结果。

GitHub artifact 的服务端摘要与自行生成的发布 ZIP 摘要不是同一个对象，不能互相替代。使用 artifact 保留期控制临时存储；需要长期下载的包上传 Release。

## 11. 全平台成功后更新 nightly

下面 job 依赖前文的 `core/windows/linux/android`。它只下载**当前工作流 run** 中匹配名称的 artifact，重新打 ZIP 并更新滚动 prerelease。无需长期个人访问令牌，仓库策略允许时使用内置 `github.token` 即可。

```yaml
  release:
    needs: [core, windows, linux, android]
    if: github.ref == 'refs/heads/main' && (github.event_name == 'push' || (github.event_name == 'workflow_dispatch' && inputs.publish_nightly))
    runs-on: ubuntu-24.04
    timeout-minutes: 10
    permissions:
      contents: write
    steps:
      - uses: actions/checkout@v4
      - uses: actions/download-artifact@v4
        with:
          pattern: plugin-*
          path: build/release-input
      - name: Create archives
        run: |
          mkdir -p build/release
          count=0
          for dir in build/release-input/*; do
            test -d "$dir" || continue
            name="$(basename "$dir")"
            (cd "$dir" && zip -qr "$GITHUB_WORKSPACE/build/release/$name.zip" .)
            count=$((count + 1))
          done
          test "$count" -eq 3
          (cd build/release && sha256sum *.zip > SHA256SUMS)
      - name: Publish nightly
        env:
          GH_TOKEN: ${{ github.token }}
        run: |
          printf 'Commit: %s\n\nBuilt for the documented SatDump/toolchain combinations. Device/runtime verification is recorded separately.\n' "$GITHUB_SHA" > build/release-notes.md
          if gh api "repos/$GITHUB_REPOSITORY/git/ref/tags/nightly" >/dev/null 2>&1; then
            gh api -X PATCH "repos/$GITHUB_REPOSITORY/git/refs/tags/nightly" -f sha="$GITHUB_SHA" -F force=true
          else
            gh api -X POST "repos/$GITHUB_REPOSITORY/git/refs" -f ref=refs/tags/nightly -f sha="$GITHUB_SHA"
          fi
          if gh release view nightly >/dev/null 2>&1; then
            gh release edit nightly --prerelease --title 'Nightly' --notes-file build/release-notes.md
          else
            gh release create nightly --verify-tag --prerelease --title 'Nightly' --notes-file build/release-notes.md
          fi
          gh release upload nightly build/release/*.zip build/release/SHA256SUMS --clobber
```

采用该方案时明确以下行为：

- nightly 是会移动的测试标签；正式版本标签不应套用强制更新策略。
- `needs` 中任何必要 job 失败，都不能发布半套新版本。
- 同 ref 新提交取消旧构建；上传 Release 的多次 API 请求不具备事务性，取消发布可能短暂造成 tag/文件不同步。要求更强一致性时，改为每个 SHA 独立版本包，最后更新索引或另建发布串行队列。
- `--clobber` 仅替换同名附件；移除平台、改包名时要处理历史遗留附件。
- 组织 token 策略、受保护 tag/ruleset 可能阻止更新；应诊断具体权限，不要直接换成高权限 PAT。
- `count=3` 对应三个平台分发包；增加诊断 artifact 或架构时调整 pattern、数量和发布逻辑。

发布后再下载 Release 附件，核对 ZIP 外层摘要、包内摘要、nightly tag 的 SHA 和本次构建 SHA。不要只以发布 job 绿色作为交付检查。

## 12. 缓存策略

先让完全无缓存的构建成功，再添加缓存。优先缓存下载输入、按目标构建的第三方静态库、编译器缓存；不要跨工具链复用整个 CMake build 目录。

缓存 key 至少包含平台、架构、宿主版本、编译器/NDK 版本、依赖版本及构建脚本摘要。例如 Android FFTW：

```yaml
      - uses: actions/cache@v4
        with:
          path: build/android-fftw
          key: fftw-3.3.10-${{ runner.os }}-arm64-api26-ndk27.0.12077973-${{ hashFiles('scripts/build-android-fftw.sh') }}
```

上述 key 仅适用于固定组合；修改编译参数、API、STL 或脚本时要使 key 变化。缓存命中后仍执行摘要/架构检查。保留周期性人工触发的干净构建能力即可，无需为此默认增加定时构建。

## 13. 常见故障与定位

| 现象 | 优先检查 |
| --- | --- |
| SatDump 源码配置在 `png.h`、`tiffio.h`、`curl/curl.h`、`zstd.h` 等处失败 | 这是宿主依赖未安装，不是插件 include 问题；Linux 补齐 SatDump 版本对应的 PNG/TIFF/curl/zstd/NNG/jemalloc 等开发包，Windows 使用 SatDump 支持的 vcpkg/官方依赖流程，或改用官方预编译宿主 |
| `core/plugin.h` 缺失 | include 路径应指向含 `core/` 的 `src-core` 或 SDK 根；检查源码 ref |
| VOLK/ImGui/JSON 头缺失 | 宿主头文件的传递依赖是否齐全；VOLK 部分公开头需生成，单纯 configure 未必生成 |
| Windows `LNK2019 __imp_*` | DLL 实际是否导出该 API、导入库是否匹配、DATA 标记和 DLL 宏是否正确 |
| Windows DLL 退出 `0xC0000135` | 通常是运行时依赖未找到；检查宿主 DLL 搜索路径，不是继续修改算法代码 |
| Android undefined ImGui/UI 符号 | 是否链接同 ABI 的真实 interface 库；不要用忽略未解析符号掩盖 |
| `file in wrong format` / relocation 错误 | 是否误用了桌面库、错误 ABI、非 PIC 静态库 |
| Android 主机测试 `Exec format error` | 在 Ubuntu 直接执行了 Android 产物；改为 host 测试或设备部署 |
| FFTW `kernel/libkernel.la` 无规则 | 是否跳过 autotools 递归子目录构建；检查全新工作目录行为 |
| FFTW 标签正确却无 NEON | 检查最终 ELF codelet、真实链接顺序、动态符号，防止宿主同名 API 抢先解析 |
| Linux `GLIBC_*` / `GLIBCXX_*` 缺失 | 构建系统比目标新，或标准库/宿主基线不匹配 |
| CI 有包但宿主找不到插件 | 入口是否导出、插件目录是否正确、架构/依赖是否匹配、宿主日志是否给出加载失败 |
| 插件出现但 pipeline 不见 | JSON 未分发、资源目录错误、module ID 与 JSON 不一致或 live 索引不匹配 |
| nightly skipped | 先查必要 job、分支、事件和手动布尔输入；PR 本就不应发布 |
| Release 更新失败 | 检查该 job 的 contents:write、tag 保护和组织策略 |

排查 Actions 时先找第一处失败，不要只看末尾退出码。`gh run view --log-failed` 不方便时可直接取 job 日志：

```bash
gh run view RUN_ID -R OWNER/REPO --json headSha,conclusion,jobs
gh api repos/OWNER/REPO/actions/jobs/JOB_ID/logs > job.log
```

使用失败 run 的 `headSha` 对照当时的 YAML 和脚本。下载失败时检查 HTTP 状态、大小、摘要及文件格式；状态 200 也可能下载到 HTML。

## 14. 新插件采用时的最短检查表

- [ ] 固定宿主版本、目标平台及 ABI，脚本与源码 ref 一致。
- [ ] 自定义 CMake 选项已实现；示例 target、pipeline、包名全部替换。
- [ ] 不需要的 FFTW、UI、VOLK 等依赖已移除；需要的库采用真实目标平台版本。
- [ ] 无缓存构建通过；Windows/core、Linux/core 测试确实执行而非零测试。
- [ ] DLL/SO 架构、精确入口、动态依赖和符号绑定符合约定。
- [ ] Android 检查段对齐；没有把交叉编译成功写成设备运行成功。
- [ ] 资源和许可证随包分发，内外两层摘要可验证。
- [ ] PR 不发布；main 全部成功后发布；没有意外开启 schedule。
- [ ] 发布 tag、提交 SHA、三个平台包一致，并完成至少一次真实宿主加载/流水线测试。

进一步参考：本仓库 [CMake 实现](CMakeLists.txt)、[完整工作流](.github/workflows/build.yml)、[Android 构建说明](ANDROID.md)、[Windows 安装说明](WINDOWS-INSTALL-ZH.md)、[Linux 安装说明](LINUX-INSTALL-ZH.md)。外部规范可查 [GitHub Actions artifacts](https://docs.github.com/en/actions/how-tos/store-and-share-data)、[GitHub token 权限](https://docs.github.com/en/actions/security-for-github-actions/security-guides/automatic-token-authentication)、[Android 16 KiB 页支持](https://developer.android.com/guide/practices/page-sizes)。
