# Windows 插件安装说明

适用：Windows x64、SatDump 1.2.2 官方 x64 版本。请关闭 SatDump 后复制文件。

1. 将 `plugins/fy4_ewaib_support.dll` 复制到 SatDump 安装目录中的 `lib/satdump/plugins/`。
2. 将 `pipelines/FY4-EWAIB.json` 复制到安装目录中的 `share/satdump/pipelines/`。
3. 重启 SatDump，选择 `FY-4 EWAIB LoRa / SW (experimental)` 流水线。
4. 设置实际采样率、IQ 格式及 LoRa 参数。需要记录中间数据时，勾选 Save LoRa raw records 或 Save SW raw records。

本包需要宿主原有 `satdump_core.dll`、`fftw3f.dll` 及其运行依赖。不要覆盖宿主核心 DLL，不适用于 ARM64 Windows 或其他 SatDump ABI。SHA256SUMS 提供插件校验值。

nightly 是最新提交自动构建的预发布。CI 验证构建与导出入口；实际数据解码结果仍应检查最终文件 CRC。Android 安装方法位于 Android 分发包，不要将 Android SO 安装到 Windows。
