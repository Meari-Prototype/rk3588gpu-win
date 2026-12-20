// ntddk.h（kshim）：与 WDK 的 km\ntddk.h 同名，test\kshim\inc 排在包含路径最前，生产代码的 #include <ntddk.h> 取到本文件。
// 本文件只转到 kshim_wdk.h：那里以 <km/ntddk.h> 取原件，再改接寄存器访问与当前线程。其余内核头（wdm.h 经 ntddk.h 带入，
// dispmprt.h、ntstrsafe.h 等由生产代码自己包含）按原名取原件，不在此目录放同名头。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#pragma once
#include "../kshim_wdk.h"
