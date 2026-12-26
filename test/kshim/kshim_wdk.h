// kshim_wdk.h：kshim 的内核头入口。主机 x64 用户态编译时由它取 WDK 原件 km\ntddk.h（连同 wdm.h、ntdef.h、ntstatus.h），
// 内核的类型、状态码、宏、LIST_ENTRY、原子操作与函数原型全部来自原件，不手抄结构与偏移；随后把几处在用户态不能照原样
// 执行的内联函数改接到 kshim 的实现。DDI 结构（DXGKRNL_INTERFACE、DXGKARG_* 等）由生产代码照常包含的 <dispmprt.h>、
// <d3dkmddi.h> 取 WDK 与 SDK 的原件。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 编译约定（test\run-kshim.ps1 的 $kshimFlags 统一给出，生产源文件不改）：
//   /I test\kshim\inc            放在最前：inc\ntddk.h 与 WDK 原件同名，驱动的 #include <ntddk.h> 取到它，由它包含本文件。
//   /I <WDK>\Include\<版本>      本文件以 <km/ntddk.h> 取原件：同名的头不能再按原名包含原件。
//   /I <WDK>\Include\<版本>\km、<SDK>\Include\<版本>\shared、<WDK>\Include\<版本>\shared
//                                dispmprt.h、video.h、d3dkmddi.h、acpiioct.h、ntstrsafe.h 等按原名取原件。
//   /D _AMD64_ /D AMD64          WDK 头按 x64 展开；用户态 cl 不预定义这两个宏。
//   /D _KERNEL_MODE=1            /kernel 会定义它：驱动头（wddmif.h、etw.h）与 wdm.h 的 SharedUserData 一段按它选内核分支。
//   /D DECLSPEC_IMPORT=          内核函数的原型不带 __declspec(dllimport)：kshim 的 .c 直接定义同名函数，调用不经导入表。
//                                kshim 未实现、生产代码又调用了的函数在链接时报 LNK2019 并写出函数名，run-kshim.ps1 把它
//                                转写成一行 "KSHIM-LINK: kernel API <名字> ... is not implemented"。
//   /D RELOCATABLE_USER_SHARED_DATA  wdm.h 的 SharedUserData 改指 kshim_sched.c 的 ki_user_shared_data：
//                                KeQueryInterruptTime、KeQuerySystemTime、KeQueryTickCount 这几个宏读到虚拟时钟，
//                                不去读内核地址 0xFFFFF78000000000（用户态读它是访问违例）。
//   /D GPUWIN_HOST_KSHIM=1       生产代码里确需区分主机编译的地方用 #ifdef GPUWIN_HOST_KSHIM。
//   其余（NTDDI_VERSION、DXGKDDI_INTERFACE_VERSION、RKG_DDI_LEVEL、/Zp8）与内核构建相同。
//
// 在 x64 上，KeGetCurrentIrql、KfRaiseIrql、KeLowerIrql、自旋锁与池分配等都是外部函数（NTDDI_VERSION >= WIN8 且经
// ntddk.h 包含时），由 kshim 定义即可。下面改接的只有 wdm.h 里直接读写硬件或 GS 段的内联函数：
//   READ_REGISTER_* / WRITE_REGISTER_*   原件是对指针的 volatile 读写，改接后经 kshim_mmio.c 路由、记录轨迹。
//   KeGetCurrentThread / PsGetCurrentThread  原件读 GS:[0x188]（用户态那里是 TEB 的别的字段），改为 kshim 的每线程记录，
//                                ExGetCurrentResourceThread（宏，展开为 PsGetCurrentThread）随之改接。
// 这几个宏在原件之后定义，只影响此后的生产代码；原件中已经展开的内联函数体不受影响，生产代码不直接调用它们。
// 寄存器的缓冲区读写（READ_REGISTER_BUFFER_*）不改接，经它的访问照原件读写内存、不记录轨迹。
#pragma once

#if !defined(GPUWIN_HOST_KSHIM) || !defined(_KERNEL_MODE) || !defined(_AMD64_) || !defined(RELOCATABLE_USER_SHARED_DATA)
#error "kshim: compile with the flags of test/run-kshim.ps1 ($kshimFlags): GPUWIN_HOST_KSHIM, _KERNEL_MODE, _AMD64_, RELOCATABLE_USER_SHARED_DATA, DECLSPEC_IMPORT="
#endif

#include <km/ntddk.h>

#ifdef __cplusplus
extern "C" {
#endif

// 寄存器访问的路由（kshim_mmio.c）：va 须落在 kshim_mmio_add 登记的窗口内，按宽度对齐。
ULONG64 kshim_mmio_read(const volatile void *Va, ULONG Width);
VOID kshim_mmio_write(volatile void *Va, ULONG Width, ULONG64 Value);
// 当前线程在 kshim 中的记录（kshim_sync.c），作 PKTHREAD 与 ERESOURCE_THREAD 的取值；生产代码只比较、不解引用。
PKTHREAD kshim_current_thread(VOID);
// 生产代码的持锁断言（rk3588gpu.h 的 RkgLockAssertHeld、render.h 的 RkgHwGateAssert*）在主机编译下调它：当前线程没有持有
// Lock（Exclusive 为 TRUE 时须独占）就报 KSHIM-VERIFIER 违例退出。Func 是断言所在的函数，What 是锁的表达式（kshim_sync.c）。
VOID kshim_lock_assert_held(const VOID *Lock, BOOLEAN Exclusive, const char *Func, const char *What);

#ifdef __cplusplus
}
#endif

#define READ_REGISTER_UCHAR(r)      ((UCHAR)kshim_mmio_read((r), 1))
#define READ_REGISTER_USHORT(r)     ((USHORT)kshim_mmio_read((r), 2))
#define READ_REGISTER_ULONG(r)      ((ULONG)kshim_mmio_read((r), 4))
#define READ_REGISTER_ULONG64(r)    ((ULONG64)kshim_mmio_read((r), 8))
#define WRITE_REGISTER_UCHAR(r, v)  kshim_mmio_write((r), 1, (ULONG64)(UCHAR)(v))
#define WRITE_REGISTER_USHORT(r, v) kshim_mmio_write((r), 2, (ULONG64)(USHORT)(v))
#define WRITE_REGISTER_ULONG(r, v)  kshim_mmio_write((r), 4, (ULONG64)(ULONG)(v))
#define WRITE_REGISTER_ULONG64(r, v) kshim_mmio_write((r), 8, (ULONG64)(v))

#define KeGetCurrentThread()        kshim_current_thread()
#define PsGetCurrentThread()        ((PETHREAD)kshim_current_thread())
