# Linux x86_64 插件安装说明

适用：x86_64 Linux、与构建版本匹配的 SatDump 1.2.2。插件使用宿主已有的 `libsatdump_core.so`、`libsatdump_interface.so`、FFTW 和系统 C++ 运行库，不要用其他 SatDump 版本的核心库替换它们。

## 安装

1. 解压 Linux 分发包。
2. 将 `plugins/libfy4_ewaib_support.so` 复制到 SatDump 插件目录。源码安装通常为 `/usr/local/lib/satdump/plugins/`，发行版路径以 `satdump --version`、启动日志或实际安装目录为准。
3. 将 `pipelines/FY4-EWAIB.json` 复制到 SatDump pipeline 目录，通常为 `/usr/local/share/satdump/pipelines/`。
4. 确认动态链接器可以找到宿主库，例如使用宿主已有的 `LD_LIBRARY_PATH` 或系统库配置；不要把 Windows DLL 或 Android SO 放到 Linux 目录。
5. 启动 SatDump，选择 `FY-4 EWAIB LoRa / SW (experimental)`。

两个原始记录开关默认关闭：`Save LoRa raw records` 保存 `.lora.ewr`，`Save SW raw records` 保存 `.sw.ewr`。保存文件可从对应流水线层级重放。

## 检查

```bash
file plugins/libfy4_ewaib_support.so
readelf -d plugins/libfy4_ewaib_support.so | grep NEEDED
nm -D plugins/libfy4_ewaib_support.so | grep ' loader$'
sha256sum -c SHA256SUMS
```

CI 只验证 x86_64 ELF 构建、依赖和 `loader` 导出；实际 SatDump 启动、设备采集和 RF 解码仍需在目标发行版上验证。不同发行版的 glibc、libstdc++、FFTW 和 SatDump 编译选项可能影响兼容性。nightly 是最新 main 推送的预发布，适合测试，不代表稳定版本。
