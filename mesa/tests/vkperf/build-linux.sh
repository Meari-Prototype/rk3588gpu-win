#!/bin/sh
# build-linux.sh：在 Linux 上编译 vkperf，供开发板的 Armbian（aarch64）与 Windows 版对照。
# 测试项与输出格式与 Windows 版相同。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（在开发板上，本目录的 vkperf.c、*_spv.h 与本脚本放在同一目录）：
#   sh build-linux.sh                  在本脚本所在目录生成 vkperf
#   CC=gcc sh build-linux.sh           指定编译器；不指定时用 cc，没有 cc 时用 gcc
#   CFLAGS=-I<目录> sh build-linux.sh  追加编译选项，例如改用别处的 Vulkan 头文件
# 依赖：C 编译器；libvulkan-dev 的头文件 <vulkan/vulkan.h>，Vulkan 1.3 或更新。
# 不链接 libvulkan：vkperf 运行时 dlopen("libvulkan.so.1")，所以运行时要装 libvulkan1。
# 运行：./vkperf，参数与 Windows 版相同；末行是 RESULT summary pass=<p> fail=<f> device="<名字>"。
# 退出码：0 = 编译成功；1 = 编译失败；2 = 没有 C 编译器；3 = 缺 Vulkan 头文件或版本太旧。
set -eu

dir=$(cd "$(dirname "$0")" && pwd)

cc=${CC:-}
if [ -z "$cc" ]; then
    if command -v cc >/dev/null 2>&1; then
        cc=cc
    elif command -v gcc >/dev/null 2>&1; then
        cc=gcc
    else
        echo "build-linux.sh: no C compiler (cc or gcc) found; install package gcc" >&2
        exit 2
    fi
fi
# CFLAGS 可能是多个选项，下面故意不加引号，让 shell 按空格拆开
cflags=${CFLAGS:-}

# 先单独查头文件：缺 libvulkan-dev 时只打一行包名，不打一屏编译错误
if ! printf '#include <vulkan/vulkan.h>\n' | $cc $cflags -E -x c - >/dev/null 2>&1; then
    echo "build-linux.sh: <vulkan/vulkan.h> not found; install package libvulkan-dev" >&2
    exit 3
fi
# vkperf 用到 1.3 的结构（VkPhysicalDeviceShaderIntegerDotProductFeatures 等），旧头文件编不过
if ! printf '#include <vulkan/vulkan.h>\n#ifndef VK_API_VERSION_1_3\n#error old\n#endif\n' |
    $cc $cflags -E -x c - >/dev/null 2>&1; then
    echo "build-linux.sh: <vulkan/vulkan.h> is older than Vulkan 1.3; upgrade package libvulkan-dev" >&2
    exit 3
fi

echo "build-linux.sh: $cc -O2 -Wall -Wextra -Werror $cflags -o $dir/vkperf $dir/vkperf.c -ldl"
if ! $cc -O2 -Wall -Wextra -Werror $cflags -o "$dir/vkperf" "$dir/vkperf.c" -ldl; then
    echo "build-linux.sh: compile failed" >&2
    exit 1
fi
echo "build-linux.sh: built $dir/vkperf"
