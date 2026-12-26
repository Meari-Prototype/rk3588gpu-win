// host_tdr.h：宿主窄头——视频与显示文件读"整卡复位（超时恢复）进行中"的唯一入口 RkgHostTdrActive（实现在
//   core_state.c）。调用方不再包含 render.h、不读引擎上下文 RKG_ENGINE 的内部（Tdr.Active）。只包含 rk3588gpu.h。
// 文档：KMD-RCV-TDR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu.h"

// 整卡复位进行中（引擎上下文的 Tdr.Active 非 0：从 DxgkDdiResetFromTimeout 入口到 RestartFromTimeout 或 RkgTdrAbandon
// 末尾）时返回 TRUE；没有引擎上下文（Dev->Eng 为空）时返回 FALSE。Tdr.Active 只取 0、1。读法是
// InterlockedCompareExchange（完全屏障）：视频运行时电源"先写切换中、再读本标志"的互斥靠它（video_rtpm.c 的
// vidRtpmBeginSwitch）。不拿锁、不等待。
_IRQL_requires_max_(DISPATCH_LEVEL) BOOLEAN RkgHostTdrActive(_In_ PGPU_DEVICE Dev);
