// kshim_os.c：kshim 用到的少量 Win32 功能（线程、让出 CPU、毫秒时钟）。windows.h 与 WDK 的 wdm.h 定义了大量同名类型，
// 不能放进同一编译单元，所以这几项单独成文件，接口只用 C 的基本类型（声明在 kshim.h 末尾）。
// 本文件与其余 kshim 源文件同一组编译选项：先撤销只对内核头有意义的宏，再包含 windows.h。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#undef _KERNEL_MODE
#undef DECLSPEC_IMPORT
#include <windows.h>
#include <process.h>

void *kshim_os_thread_start(unsigned(__stdcall *Fn)(void *), void *Ctx)
{
  return (void *)_beginthreadex(NULL, 0, Fn, Ctx, 0, NULL);
}

void kshim_os_thread_join(void *Handle)
{
  WaitForSingleObject((HANDLE)Handle, INFINITE);
  CloseHandle((HANDLE)Handle);
}

// 让出 CPU：kshim 等待别的线程放锁、置事件时在循环里调用，不空转占满一个核。
void kshim_os_yield(void)
{
  if (!SwitchToThread()) Sleep(0);
}

unsigned long long kshim_os_ms(void)
{
  return GetTickCount64();
}

// 抛出结构化异常（内核在 MmProbeAndLockPages 等处同样抛异常，驱动以 __try/__except 接住）。
void kshim_os_raise(unsigned long Code)
{
  RaiseException(Code, 0, 0, NULL);
}
