---
id: KMD-HIB-PLAT
title: 休眠平台前提
paths:
  - tools/board/hiber-diag.ps1
---
# 休眠平台前提

本模块没有自己的代码：系统按设备电源的 D3 与 D0 通知驱动，GPU 一侧的处理在[设备电源状态](../../power/device-power-states/README.md)。本文件写本板能用哪种睡眠方式、受什么限制，以及要开休眠时缺哪些平台条件。

驱动侧对 D3 与 D0 的处理已经完整：温断电与温重启见[温断电与温重启](../warm-power/README.md)。能否真的走完一次休眠，取决于固件与存储栈。

## 现在能不能用

| 方式 | 结论 | 依据 |
|---|---|---|
| S1、S2、S3 | 不可用。固件是硬件精简 ACPI，没有 `_Sx` 对象与睡眠寄存器 | 开发板实测 `powercfg /a`；`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Fadt.aslc:63-79]` |
| S0 低电量待机 | 不实施。要固件置 FADT 标志并另写 SoC 电源引擎插件，成本超出本项目 | 开发板实测；`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Fadt.aslc:63]` |
| 休眠（S4） | 暂不支持：映像写得完，恢复不了；绕过转储栈的第二次初始化后，恢复停在补丁 NVMe 小端口的中断风暴。平时关着 | 开发板实测 `powercfg /a` 与真休眠 |
| 混合睡眠、快速启动 | 不可用，各自依赖 S3 或休眠 | 开发板实测 `powercfg /a` |

- `powercfg /a` 把 S1 到 S3 的原因报成“图形”，不是固件。
- 即使消掉图形这一条，普通睡眠也进不去：固件侧同样不具备条件，见 [platform.md](platform.md)。
- 最强的“图形”来源候选是 Microsoft Basic Display Driver，未确认 `[推断]`。
- S0 低电量待机要改的是固件：FADT 没有置低电量待机位，也没有对应的 SoC 电源引擎插件。

## 休眠的现状

- 系统的休眠关着，快速启动也关着（开发板实测）。
- 开启休眠要改系统设置（`powercfg /hibernate on`），需要管理员权限。
- 开休眠后测过多次，都恢复不了，测完已关回。GPU 驱动每次都按温路径进 D3，四步做完（挂起任务组、停微控制器、关 L2、断 GPU 电）。
- 本板固件在休眠结束时会断电。按电源键后最终进 Armbian，要再切回 Windows。
- 系统在下次进 Windows 时记录转储写入没完成（`volmgr` 161），休眠文件头的签名是 `WAKE`，不是 `HIBR`。切回 Windows 都是冷启动，系统事件记“休眠进行中”（`Kernel-Power` 41，`SleepInProgress` 5）。
- 文件头的校验和对应 `HIBR`：内核写完了映像与文件头，签名是之后被恢复程序改写的。推断的过程是：按电源键后先按一次性启动项尝试恢复，恢复时补丁小端口第二次做转储模式初始化失败而蓝屏，蓝屏转储也因同一原因写不成，再重启进 Armbian `[推断]`。依据与分辨实验见 [platform.md](platform.md) 的“休眠写盘”。
- 与 Armbian 是否挂 Windows 分区、固件是否断电、硬盘写缓存是否打开都无关。
- 把转储设置 `ResumeCapable` 设为 0 后（实验 3），不再出现转储栈初始化失败，内核能恢复运行，但约 2 分钟后 `DPC_WATCHDOG_VIOLATION (0x133)`：转储里 NVMe 设备的 D0 请求停在补丁小端口 `rk3588nvme`，它的电平中断在 CPU 0 上每秒约 96 万次，中断处理认为无事可做。退出固件前先关掉 NVMe 控制器，风暴照旧。
- 拦路的是本板的存储驱动。GPU 驱动在唤醒顺序里排在 NVMe 之后，还没等到 D0，GPU 的休眠恢复路径在本板上从没走到过；本项目驱动在恢复时有没有问题因此也还不知道。
- 后续计划：用装在 USB 盘上的 Windows 11 启动、停用 NVMe，让 `rk3588nvme` 不在转储栈与唤醒顺序里，分别验证平台本身、本项目驱动包与 NVMe 一侧。
- 休眠恢复后 GPU 的上下文全部失效，见[设备电源状态的设计](../../power/device-power-states/design.md#D3%20之后保留什么、失效什么)。
- 驱动挂的 `DxgkDdiNotifyAcpiEvent` 是空实现，只写一行日志后忽略。

## 要开休眠的前提

- 开休眠期间保持快速启动关闭。
- 休眠前设一次性启动项，否则恢复时进 Armbian。
- 恢复后画面归显示输出与内置虚拟显示器两个大模块处理，不在本模块。
- 恢复时不能再次初始化补丁小端口的转储栈副本。把转储设置 `ResumeCapable` 设为 0 能绕过这一步（实验 3 已证实），但恢复随后停在 NVMe 的中断风暴，见上一节；做法、风险与实验见 [platform.md](platform.md) 的“修法”与 [testing.md](testing.md) 的“休眠恢复的分辨实验”。
- NVMe 小端口是第三方二进制，不在本项目范围；本驱动不改系统的休眠设置。

## 诊断与上板

- 只读诊断脚本是 [tools/board/hiber-diag.ps1](../../../../tools/board/hiber-diag.ps1)：收集 `powercfg /a`、`HibernateEnabled` 与 `HiberbootEnabled`、`Kernel-Boot` 16/20/27/29、`Kernel-Power` 40/41/42/107/109、`Power-Troubleshooter` 1、`volmgr` 46/161/162 与 `bcdedit /enum {current}` 的恢复对象。
- 每项一行 `HIBER <key>=<value>`，末行给出 `resume-failed status=…`、`resume-dump-failed progress=…`、`image-not-written`、`resumed` 或 `unknown`。脚本不改任何系统设置。
- 判读规则、`-Since` 用法与上板步骤见 [testing.md](testing.md)。

## 本目录文件

- [design.md](design.md)：三条平台决定的做法与理由、为什么普通睡眠进不去。
- [platform.md](platform.md)：固件与系统的睡眠事实（FADT、DSDT、PSCI 关机、启动顺序、图形原因的判定条件）。
- [testing.md](testing.md)：休眠诊断脚本的用法、判读与上板步骤、验证记录。
