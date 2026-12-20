# 显示源与 DDI 挂接的测试

- 文档号：`DSP-TOP-SRC`。

本文件写本模块的单元测试、开发板测试与验证记录。

## 单元测试

纯函数在 `driver/dispout_calc.c` 与 `driver/dispout_regs.h`，测试在 `test/hosttest_disp.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`compile: ok (0 warnings)`、`RESULT: PASS`、末行 `SELFTEST-DISP: PASS`，关键行是 `hosttest_disp: <n> ok, 0 FAIL`。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `D47` | `RkgDispCalcDisplaySwitch`：开关未设时取缺省 1，注册表写 0 时为 0，写 1 时为 1 | `test/run-disp.ps1` |
| `D49` | `RkgDispCalcWinFromRes`：6 块与 7 块内存资源、资源个数不足、类型不符、长度不够、空表与空指针 | `test/run-disp.ps1` |
| `D50` | 第 7 块内存作为 Gamma 窗口；只有 6 块时 Gamma 按固定地址 | `test/run-disp.ps1` |
| `D34` | `RkgDispCalcStopNext`：停止设备的步骤顺序，含光标图层与写回的组合 | `test/run-disp.ps1` |
| `D61` | `RkgDispCalcPort1HoldAction`：待机回执的四种判定（确认、再关一次确认、两次都没确认、关之前已在待机） | `test/run-disp.ps1` |

- `D47` 的另一半是光标读通道号，归[光标](../../scanout/cursor/README.md)。
- `D49` 的输入取自开发板的两份资源表：旧表 1 块内存，新表 6 块内存，加入 Gamma 后 7 块。
- `D34` 覆盖 `FirstPortModeset` 为 0 与非 0、重写回线程是否等到、光标是否绑着，共 8 种组合。

## 开发板测试

1. 装包并重启开发板。

   结果：内核日志有 `disp: context created: GpuDisplay 1, Vop2Irq 0, VOP2 mapped at …`，`disp: Hdmi1Port … PortMask 0x…`，`disp: port 0 taken over: <the acquire receipt|the per-boot record|the esmart2 readback> 0x…`，`disp: vop interrupt resource: gsiv 188 …`。

2. 重启 GPU 设备（`Restart-PnpDevice` 或安装脚本的停止与启动两步）。

   结果：停止时有 `disp: port 0 released: … settled 40 ms` 与 `stop device: disp leaks: scanout block n, display context n, port 1 standby unconfirmed n (n confirmed on the second close)`；再次启动后重新出现 `disp: context created` 与 `disp: port 0 taken over`。三个泄漏计数不增加。

3. 把 `Parameters\GpuDisplay` 写成 0 并重启。

   结果：没有 `disp: context created`、没有 `ddi: display DDIs hooked`，渲染路径正常工作；写回 1 后恢复。

判读要点：

- `VOP2 mapped at … (… bytes, ACPI resource list)` 表示窗口取自 `_CRS`；括号里是 `fixed addresses` 表示资源不合格，前面应有一行 `W start device: resource …`。
- `PortMask` 含第二个口时是 `0x3`，否则是 `0x1`；源数与子设备数都按它报告。
- `port 0 taken over` 不出现而出现 `port 0 takeover skipped: esmart2 mst … is not a usable scan address` 时，源数报告 0，系统看不到本适配器的显示源。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-21 | 0.0.1021.1558 | 上下文建立；接管读到固件扫描地址 `0xE76E0000`，源数报告 1。一次性启动项进新路径后 433 s 不蓝屏，回旧路径通过 |
| 2026-10-22 | 0.0.1022.137 | 重启 GPU 设备走普通停止：`port 0 released: wrote back the firmware scan address 0x00000000e76e0000 (was 0x00000000df409000), settled 40 ms`，画面黑约 2 秒后重新接管、回桌面；`stop device: disp leaks` 三个计数没有增加 |
| 2026-10-22 | 0.0.1022.1515 | 新路径开机：`disp: context created` 写 `GpuDisplay 1, Vop2Irq 0`，`Hdmi1Port` 不设时取缺省 1，`PortMask 0x3`，源数与子设备数都报告 2 |
| 2026-10-25 | 0.0.1025.1552 | 显示窗口取自 ACPI 资源：6 块内存时 VOP2、HDMI0/1、PHY0/1 用资源地址，Gamma 按固定地址；启动正常 |
