---
id: D11-CS-LIMIT
title: 线程组上限
paths:
  - driver/engine.c
---
# 线程组上限

计算着色器的线程组上限：每组线程数、每维大小、组内共享内存与每线程寄存器约束。

## 职责

- 负责：panfrost 屏报告的计算上限要兑现 D3D11 的线程组上限。本机 Mali-G610 的每组线程数正好 1024，没有余量。
- 上报方式：D3D11 的线程组上限是 API 常量，驱动不上报。DDI 没有这些字段，`Dispatch` 只收三个方向的组数 `[SDK: um/d3d10umddi.h:2367-2372、:2540-2552]`。
- 依赖：`D11-SM5`（着色器模型 5.0 翻译）。每组 1024 个线程要能编出计算着色器，才能上板验证。

| 上限 | D3D11 | panfrost 报 | 依据 |
|---|---|---|---|
| 每组线程数 | 1024 | 1024 | `[SDK: um/d3d11.h:542]`、`[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_compute_caps.h:44-51]` |
| 每维线程数 X | 1024 | 1024 | `[SDK: um/d3d11.h:544]` |
| 每维线程数 Y | 1024 | 1024 | `[SDK: um/d3d11.h:546]` |
| 每维线程数 Z | 64 | 1024 | `[SDK: um/d3d11.h:548]` |
| 每维线程组数 | 65535 | 65535 | `[SDK: um/d3d11.h:516]`、`[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_screen.c:620-622]` |
| 组内共享内存 | 32 KiB（8192 个 32 位寄存器） | 32768 字节 | `[SDK: um/d3d11.h:518]`、`[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_compute_caps.h:51]` |

每维上限与每组总线程数相等，都是 1024。总数 1024 的组能在一维上排满，D3D11 需要的每维 1024 因此可用。Z 的 64 是 D3D11 的 API 限制，小于硬件上限。panfrost 按硬件报 1024，不缩小，OpenCL 与 Vulkan 用同一组数。

## 报告路径

- `pan_compute_limits_for_arch` 按架构算三个数 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_compute_caps.h:41-53]`。`panfrost_init_compute_caps` 把它们填进 `pipe_compute_caps` `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_screen.c:609-641]`。
- arch >= 6（Bifrost 及更新，本机 Mali-G610 是 arch 10）报每组 1024、每维 1024、共享内存 32768。
- arch < 6（Midgard）报每组 128、每维 128、共享内存 32768。
- 开发板实测的 Vulkan 驱动报值与前端一致：`maxComputeWorkGroupInvocations` 1024、`maxComputeWorkGroupSize` 1024 x 1024 x 1024、`maxComputeSharedMemorySize` 32768。
- Vulkan 驱动直接取 kmod 的 `props.max_threads_per_wg`，不读这三个值 `[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:805-819]`。
- OpenCL（rusticl）读 `pipe_compute_caps` 的 `max_block_size`、`max_threads_per_block`、`max_local_size` `[参考: mesa/src/mesa-26.0.8/src/gallium/frontends/rusticl/core/device.rs:1081-1091、:1135-1137]`。
- 两条路径报同一组数：每组 1024、每维 1024、共享内存 32768。
- 单测 `pan_compute_caps` 用开发板报值作期望，核对三个数与"每维不小于总数" `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_compute_caps_test.c:46-90、:99-118]`。

## 1024 个线程时的寄存器约束

D3D11 要求每组 1024 个线程能运行。约束在每核的寄存器文件与编译器的寄存器分配上。

| 硬件值 | 取值 | 依据 |
|---|---|---|
| 每核寄存器 | 65536 | 开发板实测 |
| 每核线程 | 2048 | 同上 |
| 每组线程 | 1024 | 同上 |
| 每核 TLS 实例 | 2048 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_kmod.c:470]` |

开发板日志的 `thread` 后四个数是 `thread_features`、每核线程、每组线程、最大屏障线程数，格式串见 `driver/engine.c`。开发板实测的 `thread_features` 为 0x04010000，低 22 位取出后为 0x010000，即 65536。

编译器把每线程寄存器压到 32 或 64：

1. arch >= 7 先按 32 个寄存器分配，arch 6 直接按 64 分配；两档都把每线程寄存器封顶在 64 `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_ra.c:1238-1254]`。
2. 分配失败时按 64 个寄存器（`BI_MAX_REGS`）分配 `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/compiler.h:1053]`。
3. 仍放不下的临时值逐个溢出到每线程 TLS，直到分配成功 `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_ra.c:1246-1280]`。

因此每线程寄存器不会超过 64 个。"每线程超过 64 个寄存器"的运行状态不存在，超出部分变成 TLS 字节，记进 `tls_size`，arch >= 9 按 16 字节对齐。

`pan_compute_max_thread_count` 按这两档算上限。它取 `max_threads_per_wg`、`max_threads_per_core`、`寄存器数 / 一档寄存器数` 三者的最小值 `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_props.c:57-75]`。Mali-G610 上两档都得 1024：32 个寄存器一档是 65536/32 = 2048，受每组 1024 与每核 2048 限制；64 个寄存器一档是 65536/64 = 1024。

- 1024 x 64 = 65536，正好用满一核寄存器文件。64 个寄存器一档的内核，一核同时驻留一组 1024 线程。
- 32 个寄存器一档可用满每核 2048 个线程，两组 1024 线程同时驻留。
- 溢出的内核每线程占一份 TLS，每核 2048 个实例够 1024 个线程用。
- 结论：寄存器压力大的内核变慢，线程数不变。1024 线程的组不会因寄存器限制失败。

## 校验位置

- 驱动翻译着色器时，`dcl_thread_group` 核三个维度在 1..1024、总数不超过 1024。超限回错并写出三个维度，规则见[计算阶段与组内共享内存的设计](../../sm5/compute-stage/design.md)。
- D3D11 的 Z 上限 64 只在 API 层出现。DDI 没有这一项，驱动收到的是已编译字节码，不核 64。
- 派发与每维组数归[调度与间接调度](../dispatch/README.md)。
- 组内共享内存的声明与寻址归[计算阶段与组内共享内存的设计](../../sm5/compute-stage/design.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 线程组大小的翻译校验、组内共享内存的分配 | [计算阶段与组内共享内存的设计](../../sm5/compute-stage/design.md) |
| `Dispatch`、`DispatchIndirect`、0 组不派发 | [调度与间接调度](../dispatch/README.md) |
| kmod 线程 props 的来源 | [panfrost Windows 后端](../../../d3d-umd/gallium/panfrost-win/README.md) |
| OpenCL 与 Vulkan 的报值 | [panfrost 计算能力](../../../compute/rusticl-win/panfrost-caps/README.md) |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[管线与绘制](../../../d3d-umd/pipeline/README.md)（`D3D-PIPE`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
