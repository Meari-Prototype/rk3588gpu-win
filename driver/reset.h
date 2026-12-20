// reset.h：看门狗与复位用到的第 0 段助手（fw.c、iface.c 实现）——私有头，写法同 render.h。
// SPDX-License-Identifier: MIT
// Copyright 2018 Marty E. Plummer <hanetzer@startmail.com>
// Copyright 2019 Linaro, Ltd, Rob Herring <robh@kernel.org>
// Copyright 2023 Collabora ltd.
// Copyright 2025 ARM Limited. All rights reserved.
// Copyright (c) 2026 Meari
// 上面的上游版权行照 Linux drivers/gpu/drm/panthor/panthor_device.c 与 panthor_fw.c 保留；panthor 按其双许可中的 MIT 使用。
//
// 文档：KMD-RCV-ENG、KMD-HW-RST
// reset.c 对外的原型（RkgWatchdog*、RkgReset*）在 render.h；这里只放第 0 段 fw.c / iface.c 的三个助手，
// 它们只用第 0 段的 GPU_DEVICE，fw.c / iface.c 包含本头以便编译器核对声明与定义一致。
// 对照的 Linux panthor：panthor_device.c panthor_device_reset_work、panthor_fw.c panthor_fw_pre_reset /
// panthor_fw_post_reset / panthor_fw_ping_work。
#pragma once

#include "render.h"

// 复位④（fw.c）：panthor_fw_pre_reset(on_hang = true) + panthor_hw_soft_reset + panthor_hw_l2_power_on，由设备启停层的
// GpuFwPreReset(OnHang = TRUE) 组合而成：不发 GLB_HALT，JOB 屏蔽 0、MCU_CONTROL = DISABLE（等 DISABLED 100 ms，超时只记日志）
// → 清缓存（失败忽略）→ 软复位（100 ms）
// → L2 上电（20 ms）。软复位超时 → GpuEnterBroken（不自动硬复位）；成功后 HwState = FW_LOADED、AS0 视为未启用。
// 前提：HwState == FW_RUNNING；调用者持 HwGate 独占。慢复位（RkgResetRun）另持 CtlLock；TDR 路径（ResetFromTimeout）
// 不持 CtlLock（持 HwGate 之后再拿它与慢复位反序），靠 dxgkrnl 对 TDR DDI 的互斥 + HwGate 独占。PASSIVE。
// 返回：成功；INVALID_DEVICE_STATE（前提不满足，没访问硬件）；DEVICE_HARDWARE_ERROR（软复位或 L2 超时）。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuFwResetHalt(_In_ PGPU_DEVICE Dev);

// 复位⑥与 D0 温重启（fw.c）：panthor_fw_post_reset 的慢复位——AS0 用原页表重新启用（GpuAs0Enable），再走 FW_START 本身
// （Fw.Ran → 清缓存 + 全部段重拷、L2、MCU_CONTROL = AUTO 等 GLOBAL_IF、GpuIfaceInit、GpuIfaceGlobalInit）。
// 失败按 FW_START 的回退路径：MCU 停下 → FW_LOADED；停不下 → BROKEN。AS0 启用超时：能置回 UNMAPPED 就留 FW_LOADED（之后要
// 拆除后重新装载），否则 BROKEN。前提：HwState == FW_LOADED 且固件已装；硬件门与 CtlLock 的规则同 GpuFwResetHalt
// （慢复位持 CtlLock，TDR 不持）。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuFwReloadAndStart(_In_ PGPU_DEVICE Dev, _In_ ULONG TimeoutMs);

// 看门狗 ping（iface.c）：panthor_fw_ping_work 的一次 ping——ReqLock 内翻 GLB_PING、写全局门铃寄存器、等 ack（GpuIfaceWaitAck）。
// 不改中断屏蔽（引擎态 JOB 屏蔽常开）。接口没就绪 → INVALID_DEVICE_STATE；超时 → STATUS_IO_TIMEOUT（并导出现场）。
// 调用者持 HwGate 共享（硬件可用）。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuIfacePing(_In_ PGPU_DEVICE Dev, _In_ ULONG TimeoutMs);
