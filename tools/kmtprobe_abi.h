// kmtprobe_abi.h：kmtprobe.c 的驱动接口头。它就是共享契约头 driver/rk3588gpu_wddm.h 本身，本文件只做包含。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 接口全部取自共享头，本工具不自拟接口常量：
//   * 标识块就是 RKG_QAI_PRIV_HDR（20 B；共享头里的
//     typedef rkgpu_wddm_ident），魔数 RKG_QAI_PRIV_MAGIC = 'QKGR' = 0x514B4752；
//   * 0xE01 的计数块 = rkgpu_diag_counters（920 B，计数全 u32）；
//   * Escape 的发送方式（Level、权限）一律查 RKGPU_ESC_ATTR_LIST 的属性位；
//   * 码表里没有隧道码。
// 共享头不 include rk3588gpu_uapi.h；要用 0xC00 段结构或 struct rkgpu_version（QAI VERSION 载荷）的 TU
// 自己包含 ../driver/rk3588gpu_uapi.h（该头在 C 下干净，kmtprobe 是 C）。
// 路径相对本文件（tools/ → ../driver/），build-kmtprobe.ps1 不需要额外的 /I。
#pragma once

#include "../driver/rk3588gpu_wddm.h"
