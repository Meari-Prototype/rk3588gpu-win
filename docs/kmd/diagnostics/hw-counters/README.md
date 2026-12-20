---
id: KMD-DIAG-HWC
title: Mali 硬件性能计数器
paths:
  - driver/iface.c
  - driver/fw.c
  - driver/device.c
  - driver/escape.c
  - driver/rk3588gpu_wddm.h
  - driver/csffw.h
  - driver/rk3588gpu.h
  - tools/kmtprobe.c
  - test/hosttest_core.c
---
# Mali 硬件性能计数器

本模块经 CSF 固件全局接口里的性能计数器字段取 Mali 的硬件计数器样本，由诊断 Escape 0x815 与 `kmtprobe hwcnt` 读出。它是判断本板能否取到计数器的实验，由注册表开关 `Parameters\HwCounters` 打开，缺省关闭。

## 职责

- 负责：开关为 1 时，在固件装载时分配环形缓冲并映射进 AS0；每次固件启动后配置并打开计数器；应答计数器的两个事件。
- 负责：Escape 0x815：请求一个样本、等应答、把环里新的样本原样复制给调用者；失败时写出原因。
- 负责：`kmtprobe hwcnt`：按间隔取样，打印块头与非零计数器。
- 负责：样本布局、使能掩码与环位置的纯函数及其主机自测。
- 不负责：开关关闭时的任何动作。开关没有或为 0 时，驱动的行为与没有本模块时相同。
- 不负责：把计数器报告给 D3D11、Vulkan 或系统的性能数据接口。
- 不负责：全局接口的初始化、CFG 请求与 PING，归 [MCU 启动与全局接口](../../firmware/mcu-boot/README.md)。
- 不负责：AS0 页表与连续池本身，归[固件地址空间](../../firmware/address-space/README.md)。
- 不负责：Escape 的信封、码表与权限检查，归[诊断类 Escape](../diag-escapes/README.md)。
- 不负责：注册表的读取通道，归[注册表参数](../registry/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/iface.c` | `GpuHwcMapRing`（环形缓冲）、`GpuHwcEnable`（打开计数器）、`GpuHwcSample`（0x815 的执行体）、`GpuHwcRefuse`（失败结果与日志）；`GpuIfaceGlbEvents` 应答两个计数器事件；`GpuIfaceGlobalInit` 末尾调用 `GpuHwcEnable` |
| `driver/fw.c` | `GpuOpFwLoad` 在启用 AS0 之前调用 `GpuHwcMapRing` |
| `driver/device.c` | `GpuReadStartParams` 读开关 `HwCounters` |
| `driver/escape.c` | `RkgEscDiag` 的 0x815 分支：钳位超时、获取锁、调用执行体 |
| `driver/rk3588gpu_wddm.h` | 第 19 节：0x815 的码表行、入参与出参、样本布局与环位置的纯函数 |
| `driver/csffw.h` | `GLB_REQ` 的四个计数器位、`perfcnt_config` 与 `perfcnt_size` 的编码 |
| `driver/rk3588gpu.h` | `GPU_FW` 里环的描述与 `HwcActive`，`GPU_DEVICE` 里的开关与失败计数，四个函数的原型 |
| `tools/kmtprobe.c` | `hwcnt` 子命令与 Mali-G710 计数器名表 |
| `test/hosttest_core.c` | `DIAG-HWC hw-counters` 一组主机自测 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../lifecycle/README.md)（`KMD-LC`）
被依赖：无
<!-- docs-tree:deps:end -->

- 依赖固件装载与全局初始化的流程：两处调用点分别在 `GpuOpFwLoad` 与 `GpuIfaceGlobalInit`。
- 依赖控制锁 `CtlLock`、`HwGate` 与 `ReqLock`，与启动、复位、看门狗互斥。

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：环形缓冲、打开计数器、取样本的步骤，开关、0x815 与 `kmtprobe hwcnt` 的格式，锁与设计选择。
- [platform.md](platform.md)：全局接口的计数器字段与握手、样本布局、本板的块数、计数器名的来源。
- [testing.md](testing.md)：主机自测、开发板上判断可用与不可用的步骤与判据、验证记录。
