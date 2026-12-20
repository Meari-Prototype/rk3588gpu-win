# 固件文件的测试

固件本身不执行代码，测试分三处：文件哈希、路径纯函数的单元测试、开发板上固件能否加载。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `INS-PKG-FW fwpath` | `RkgFwPathSibling` 由服务键 `ImagePath` 推出同目录固件路径；`RkgFwPathSame` 判断 `FirmwarePath` 是否等于旧缺省路径；空路径、没有分隔符、缓冲不足、大小写与分隔符差异 | `pwsh -NoProfile -File test\run.ps1` |

- 被测函数在 `driver/fwpath.h`，`driver/fw.c` 与测试编同一份。
- 输入含开发板实值：服务键 `ImagePath` 的取值形状取自开发板的 `ServiceBinary`，旧缺省路径按 `driver/fw.c` 的常量输入。

## 文件核对

- `tools/build.ps1` 在组包前要求 `firmware\mali_csffw.bin` 存在，不存在就停。
- 安装脚本核对包里的固件哈希：`tools/install-gpu.ps1` 打印 `package firmware wddm\mali_csffw.bin ok`，哈希不符时输出 `WARNING`。
- 文件大小与 SHA-256 见 [README.md](README.md)。

## 开发板测试

1. 装包并重启，看内核日志的 `start device: firmware path` 行。

   结果：路径以服务键所在目录开头，来源写 `driver library directory (service ImagePath)`。

2. 看同一段日志的固件加载行。

   结果：`bringup (start device): firmware <版本> hash <值>, <N> sections`。

3. 看 `E`、`W` 行。

   结果：没有 `fw: firmware not found` 与 `falling back to`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.1150 | 固件加载成功（`firmware 0.3 hash 01050000, 8 sections`）；启动行打印的路径是旧缺省路径 `\SystemRoot\System32\drivers\rk3588gpu\mali_csffw.bin`，驱动库目录那份是否被读取未确认 |
