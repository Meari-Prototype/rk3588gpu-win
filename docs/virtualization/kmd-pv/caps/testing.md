# 能力声明与观测日志的测试

- 文档号：`VRT-KPV-CAPS`。

本文件写本模块的主机单测、上板看哪几行、判据是什么，以及验证记录。开关的取值与每一行日志的原文见 [reference.md](reference.md)。

## 主机单测

判定都在 `driver/vmpolicy.h` 里，全是仅头文件的 `static __inline`，没有单独的 `.c` 可编。因此单测编进主机自测的 `hosttest_core`。

1. 在仓库根目录编译并运行主机自测。

   ```
   pwsh -NoProfile -File test\run-core.ps1
   ```

   结果：`compile: ok (0 warnings)`；末行 `RESULT: PASS`；汇总行是 `hosttest_core: <n> ok, 0 FAIL`。
2. 看 `=== summary` 里的 `VRT-KPV-CAPS gpu-pv` 一行，必须是 `<n> passed, 0 failed`。

组覆盖什么（`test/hosttest_core.c` 的 H41 组）：

| 情形 | 判据 |
|---|---|
| 开关取值：没有这个值、0、1、`0xFFFFFFFF` | `RkgPvParseSwitch` 只返回 0 或 1；查询不成功按缺省 1，写 0 返回 0，非 0 返回 1 |
| 进程标志：都没有、只有 `VirtualMachineProcess`、只有 `VirtualMachineWorkerProcess`、两个都有 | `RkgPvProcessClass` 返回 0、1、2、3 |
| 进程名：NULL、长度 0、超过 64 个字符、长度含结尾 NUL | 截到 0～64 个字符，日志写 `(none)` 或截断后的名字；含 NUL 的口径去掉 NUL |
| 适配器查询的槽号 | 0～63 各占一个槽，64 及以上共用最后一个槽 |
| "已记过"的位 | 第一次回真、第二次回假，位图按字置位 |

改了内核代码还要运行一次正式构建，两个变体 0 错误 0 警告。

## 开发板测试

工具：内核日志、`kmtprobe open`、`tools\board\virt-probe.ps1`、回归脚本 `tools\run-stage2-t4b.ps1`。

缺省状态的一轮（不写开关、不重启，对应切片 `VRT-KPV-CAPS:default-on`）：

1. 核对 `Parameters\GpuPv` 为缺省（未设或 1），本次驱动加载的内核日志有 `start device: gpu-pv 1 (GpuPv; …)`。
2. 运行 `kmtprobe open`：末行 `RESULT pass=<n> fail=0`，内核日志无 `E` 级别行或故障。
3. 监控程序启用时，运行 `Get-VMHostPartitionableGpu` 或 `virt-probe.ps1`：列出 `\\?\ACPI#RKCP3005#0#…\GPUPARAV`，`pvgpu` 不为 0。未启用监控程序（常规宿主机启动）时 `vmms` 无法启动，列不出可分区 GPU，切片的 `gpupv.host` 一项判 SKIP 并写明原因；同一切片在开监控程序的那次启动里原样运行时判这一项。
   切片另经 `cfgmgr32` 列出 GPU 半虚拟化设备接口 `{064092b3-625e-43bf-9eb5-dc845897dd59}` 的现有实例，记本适配器有没有 `\GPUPARAV` 一项（`gpupv.iface`，只记录）。可分区 GPU 列表的名字就是这个接口的路径；常规启动下系统启不启用它还没有开发板读数，读数确认之后可改为常规启动下的判定项。
4. 如需在来宾里完整验证观测行，按下面第 5～6 步在来宾内运行 `d3d11probe` 并核对三行观测日志。

关闭回退的一轮（显式设 `GpuPv` = 0）：

```
reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v GpuPv /t REG_DWORD /d 0 /f
pnputil /restart-device ACPI\RKCP3005\0
```

结果：内核日志有 `start device: gpu-pv 0`，DRIVERCAPS 的半虚拟化能力位为 0，`Get-VMHostPartitionableGpu` 列表为空。收尾把 `GpuPv` 改回 1 或删除并重启 GPU 设备，回到 `gpu-pv 1`。

5. 在来宾里运行一次 D3D 测试程序。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name d3d11 -Probe <包里的 d3d11probe.exe>
   ```

   结果：末行 `RESULT exit=<n>`。
6. 在宿主上看内核日志，找下面三行。三行各只写第一次。

| 行 | 含义 |
|---|---|
| `pg create_process %p: virtual machine process #%ld flags 0x%x …` | 建进程带了虚拟机标志（`driver/paging.c` 的 `RkgDxgkCreateProcess`） |
| `qai: type %u (%s) asked for a virtual machine #%ld …` | 适配器查询带了虚拟机标志（`driver/qai.c` 的 `RkgQaiLogVirtual`） |
| `ddi: virtual machine submission #%ld fence %u context %p …` | 提交带了 `VirtualMachineData`（`driver/ddi_submit.c` 的 `RkgPvNoteSubmit`） |

判据：

- 缺省（未设或 1）时 DRIVERCAPS 的半虚拟化位为 1，启动日志有 `start device: gpu-pv 1`，监控程序启用时系统把本适配器列为可分区 GPU。
- 三行观测日志各只写第一次，之后只计数。`#N` 出现在第一次那一行，日志不随提交次数增长。
- 显式设 `GpuPv` = 0 并重启设备后，半虚拟化位为 0、日志为 `start device: gpu-pv 0`；恢复缺省后回到 `gpu-pv 1`。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板切片（`VRT-KPV-CAPS:default-on`）：

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/vmpolicy.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `unit-reg` | L2 | `pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_reg` | `^SELFTEST-KSHIM: PASS` |
| `default-on` | 切片 | `VRT-KPV-CAPS:default-on` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 0.0.1028.2326 | 不设 `GpuPv`：`start device: gpu-pv 0`，回归第 6 步失败，是回归判据的问题。 |
| 2026-10-29 | 0.0.1028.2326 | 监控程序下设 `GpuPv` = 1 并重启 GPU 设备：`start device: gpu-pv 1`，设备 OK，桌面正常。`Get-VMHostPartitionableGpu` 列出 `\\?\ACPI#RKCP3005#0#{064092b3-625e-43bf-9eb5-dc845897dd59}\GPUPARAV`，分区数 32；显存、解码、计算的总量都是 1000000000，编码是 18446744073709551615。删开关再重启设备后回到 `gpu-pv 0`。 |
| 2026-10-29 | 0.0.1029.1606 | 开关打开的一轮通过：`start device: gpu-pv 1`；可分区 GPU `pvgpu=1`，分区数 32；来宾里 D3D11 探针 8 项通过；建进程、适配器查询、虚拟机提交三类观测行各写一次。开关关着那一轮的整套回归没有运行 |
| 2026-12-10 | 30.26.1210.1513 | 缺省开的一轮通过（切片 `VRT-KPV-CAPS:default-on`，普通启动、不开监控程序）：注册表 `GPUPV-REG gpupv=1`，内核日志 `start device: gpu-pv 1`，`RESULT pass=9 fail=0 skip=0 exit=0`；这次开机没有监控程序，可分区 GPU 一项记 `pvgpu=na` |
