/*
 * gpu-win/mesa/tests/common/probe_result.h：探针末行 RESULT 的统一写法。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 * 末行契约：探针输出的最后一行 RESULT 行写成
 *
 *   RESULT pass=<N> fail=<M> skip=<K>[ exit=<E>][ <说明>…]
 *
 *   - N、M、K 是十进制的通过、失败、跳过项数，三个字段都要写，次序固定。
 *   - exit=<E> 可选；写出时 E 是进程的退出码，判定要求它为 0。
 *   - 其后可以跟空格分隔的说明字段（如 fl=11_1、proc=2），判定不看。
 *
 * 判定（上板判据 Kind = 'probe-result'，实现在 tools/ci/lib/board-checks.ps1）：取输出里最后一行以
 * "RESULT" 开头的行；fail 为 0、带 exit 时 exit 为 0、pass 不少于 1 时通过。判据写 AllowZeroPass = $true
 * 时 pass 可以为 0，用于本来就可能一项都不判的探针（例如只记录读数、或在没有目标硬件时整体跳过）。
 * pass 为 0 而不写 AllowZeroPass 时判失败：防止"什么都没测"被当成通过。
 *
 * 写法约定：
 *   - 末行之前可以有别的 RESULT 行（例如子进程各自的一行），判定只取最后一行；探针自己的结论行
 *     一律放在末行之前。
 *   - 一项都没判（没找到目标、只打计划、只记录不判）时 pass 为 0，skip 至少写 1，读者据此看出是跳过而不是漏测。
 *
 * 用法：C 探针直接包含本头。除 C 运行库的 <stdio.h>（随 Windows SDK 的 UCRT 提供）外不依赖其他文件。
 *   - PROBE_PRINT_RESULT(pass, fail, skip, exit_code)：用 printf 写一整行并刷新 stdout。
 *   - PROBE_RESULT_FMT：同一行的格式串，自己管输出的探针（例如一行一次 WriteFile）用它拼行，
 *     说明字段直接接在后面，如 PROBE_RESULT_FMT " proc=%d"。四个参数依次是 unsigned、unsigned、unsigned、int。
 */
#ifndef GPUWIN_PROBE_RESULT_H
#define GPUWIN_PROBE_RESULT_H

#include <stdio.h>

#define PROBE_RESULT_FMT "RESULT pass=%u fail=%u skip=%u exit=%d"

#define PROBE_PRINT_RESULT(pass, fail, skip, exit_code)                                                     \
  ((void)printf(PROBE_RESULT_FMT "\n", (unsigned)(pass), (unsigned)(fail), (unsigned)(skip), (int)(exit_code)), \
   (void)fflush(stdout))

#endif /* GPUWIN_PROBE_RESULT_H */
