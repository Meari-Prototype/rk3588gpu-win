#!/bin/sh
# build-dxgprobe.sh：在 WSL 里编两档 dxgprobe，由 build-dxgprobe.ps1 调用。
# 参数：<源文件> <输出目录>，两个都是 WSL 路径。
# 目录里出 x86_64/dxgprobe 与 aarch64/dxgprobe。
# 退出码：0 成功；1 用法错；2 目录建不出来；3/4 分别是 x86_64、aarch64 编不过；
#   5 找不到编译器。编译器原文照原样打到标准输出与标准错误，由调用方转述。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
set -u

if [ $# -ne 2 ]; then
    printf 'DXGPROBE-BUILD: error=usage expected="<source.c> <out-dir>"\n'
    exit 1
fi

src=$1
out=$2

if [ ! -f "$src" ]; then
    printf 'DXGPROBE-BUILD: error=source-missing path=%s\n' "$src"
    exit 1
fi

build_one()
{
    arch=$1
    compiler=$2
    code=$3

    printf 'DXGPROBE-BUILD: stage=%s compiler=%s\n' "$arch" "$compiler"
    if ! command -v "$compiler" >/dev/null 2>&1; then
        printf 'DXGPROBE-BUILD: stage=%s error=compiler-not-found compiler=%s\n' "$arch" "$compiler"
        return "$code"
    fi
    if ! mkdir -p "$out/$arch"; then
        printf 'DXGPROBE-BUILD: stage=%s error=mkdir path=%s\n' "$arch" "$out/$arch"
        return 2
    fi
    # 参数按任务单：-std=gnu11 -O2 -Wall -Wextra -Werror，链接 -ldl
    "$compiler" -std=gnu11 -O2 -Wall -Wextra -Werror \
        -o "$out/$arch/dxgprobe" "$src" -ldl
    rc=$?
    printf 'DXGPROBE-BUILD: stage=%s exit=%d\n' "$arch" "$rc"
    return "$rc"
}

build_one x86_64 gcc 3 || exit $?
build_one aarch64 aarch64-linux-gnu-gcc 4 || exit $?

printf 'DXGPROBE-BUILD: stages=2 ok\n'
exit 0
