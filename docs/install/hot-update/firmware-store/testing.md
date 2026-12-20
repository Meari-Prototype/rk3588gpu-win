# 固件随驱动库目录的测试

本文件写固件选路怎么验：主机自测、开发板测试与验证记录。行为见 [README.md](README.md)。

- 文档号：`INS-HU-FW`。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| 固件路径用例 | `RkgFwPathSibling` 与 `RkgFwPathSame` 的纯逻辑，以及 `StartDevice` 第 5 步的选路：输入服务键 `ImagePath` 的板上原值、旧缺省路径、没有分隔符与超长路径 | `pwsh -NoProfile -File test\run.ps1` |

- 结果：末行 `SELFTEST: PASS`，退出码 0。
- 输入取开发板实测：服务键 `ImagePath` 是 `ServiceBinary = %13%\rk3588gpu.sys` 展开后的全路径。

## 开发板测试

1. 装一个新包，重启开发板。
2. 看 `<GpuRoot>\logs\rk3588gpu-kernel.log` 的启动段。

   结果：有 `fw: reading <驱动库目录>\mali_csffw.bin`，随后是 `fw: image …` 与 `fw: sec…`；没有 `fw: no FirmwarePath override …` 的 W 行时说明服务键读到了路径。
3. 手工写一个别的 `Parameters\FirmwarePath`，重启设备。

   结果：日志的 `fw: reading` 指向写的那个路径，不再读驱动库那份；删掉这个值后回到驱动库那份。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | `0.0.1027.1150` | 固件加载成功（`firmware 0.3 hash 01050000, 8 sections`）；启动行打印的路径是旧缺省路径 `\SystemRoot\System32\drivers\rk3588gpu\mali_csffw.bin`，驱动库目录那份是否被读取未确认 |
