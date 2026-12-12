# Android 插件安装说明（中文）

本包适用于 **SatDump 1.2.2 / arm64-v8a / Android 8.0（API 26）及以上**。包内是原生插件 SO 和流水线配置，需要集成进 SatDump APK；本 ZIP 不是 APK，不能直接点击安装。

## 包内文件

- `lib/arm64-v8a/libfy4_ewaib_support.so`：LoRa / SW 解码和文件重组插件。
- `pipelines/FY4-EWAIB.json`：流水线及保存 LoRa、SW 原始记录的两个开关。
- `SHA256SUMS`：SO 校验值。
- `ANDROID.md`：完整编译、分发和集成指南。
- `LICENSE`：许可证。

## 安装方式：重新构建宿主 APK

1. 使用 SatDump 1.2.2 Android 工程和匹配依赖。保留官方原生库打包、提取配置。
2. 将本包 SO 作为 Gradle 的 `jniLibs` 输入，进入最终 APK 的 `lib/arm64-v8a/` 目录。常见输入位置为应用模块 `src/main/jniLibs/arm64-v8a/`，以实际工程配置为准。
3. 将 `FY4-EWAIB.json` 加入宿主流水线 assets 的实际输入目录，采用与已有流水线相同的布局；不要只修改构建时会覆盖的临时目录。
4. 构建并签名 APK，检查 APK 内存在插件及流水线配置，再安装至手机。重新签名后若与现有应用签名不同，不能直接覆盖安装；先备份数据，再决定卸载旧版或统一签名重建。
5. 启动 SatDump，查看日志是否成功加载插件，选择 `FY-4 EWAIB LoRa / SW (experimental)` 流水线。

SatDump 1.2.2 从 `ApplicationInfo.nativeLibraryDir` 发现原生插件。单独把 SO 复制到手机下载目录、assets/plugins 或桌面版本的插件路径，不能使该官方加载链生效。这里不提供已签名、已集成的 APK。

## 使用与验证

- 配置实际采样率、IQ 格式和 LoRa 参数；频率由实际接收任务确定。
- 如需保存中间记录，勾选 `Save LoRa raw records` 或 `Save SW raw records`；两个开关独立，默认关闭。
- 对应输出为 `.lora.ewr` 和 `.sw.ewr`，保留包边界与元数据，可以从对应流水线层级重放。
- 检查加载日志、包计数、SW 校验及最终文件 CRC；收到输入或流程结束不等于文件完整。
- 如出现 `dlopen failed` 或 `cannot locate symbol`，先检查 SatDump 版本、CPU ABI、宿主库及运行库是否一致。

## 当前验证状态

Actions 已验证 arm64 SO 编译、真实宿主库链接、ELF 架构和导出入口，并生成校验文件。**尚未验证 Android 设备上的 APK 集成、插件加载、实际解码和性能。** 当前 nightly Android 包使用固定 FFTW 3.3.10、arm64 NEON、静态 PIC 后端；若宿主 ABI 或构建链不匹配，需回退到 `EWAIB_USE_FFTW=OFF` 的便携 FFT 版本。nightly 是自动生成的预发布，适合测试；测试通过后再用于持续接收。

本插件使用 NDK 27 构建，官方 1.2.2 宿主使用较旧工具链；最终跨库 C++ ABI 需以设备实测为准。SO 的 16 KiB 段对齐不代表整个旧版宿主 APK 及其所有依赖支持 16 KiB 页设备。
