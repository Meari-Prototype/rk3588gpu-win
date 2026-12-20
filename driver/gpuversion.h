// gpuversion.h：驱动版本号 GPU_DRIVER_VERSION（GET_STATE 回答与第一行日志报告它）。
// 版本号写在生成的头 gpuversion_build.h 里：rk3588gpu.vcxproj 的 RkgWriteVersionHeader 目标在编译之前按
// MSBuild 属性 Rk3588GpuVersion 写它（内容不变时不写），.rc 的版本资源取同一个属性，所以直接运行 MSBuild 与经
// tools\build.ps1 时 .sys 的 FileVersion 与本版本串总是相同。生成的头在各变体的中间目录里，不纳入版本管理。
// 只有报告版本的源文件包含本文件，其余源文件不含版本号，版本号变化不会触发它们重编。
// 不经 MSBuild 的单文件编译（test\compile-kernel-one.ps1）找不到生成的头，版本按 0.0.0.0。
// 文档：INS-PKG-BUILD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#if __has_include("gpuversion_build.h")
#include "gpuversion_build.h"
#else
#define GPU_DRIVER_VERSION "0.0.0.0"
#endif

#ifndef GPU_DRIVER_BUILD_ID
#define GPU_DRIVER_BUILD_ID "local"
#endif
