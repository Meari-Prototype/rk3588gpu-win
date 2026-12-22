#!/bin/sh
# build-panvk-linux.sh：在 WSL 里用 meson 与 ninja 编 aarch64 版 PanVK 与 zink（OpenGL ES
# 经 Vulkan），由 build-panvk-linux.ps1 调用。
# 参数：<mesa 源码树> <交叉文件> <预生成产物目录> <构建目录> <产物目录> <计算程序源码>
# <GL 探针源码> <契约头目录>，都是 WSL 路径。契约头目录是 rk3588gpu_wddm.h、
# rk3588gpu_uapi.h 所在的 driver/，以 -Drk3588gpu-driver-dir 传给 meson setup。
# 构建目录与源码树分开：构建目录放在 Linux 文件系统上，避免经 /mnt 编得慢。
# 产物：<产物目录>/libvulkan_panfrost.so 与 panfrost_icd.aarch64.json；另用同一套交叉
# 工具链把来宾里的最小计算程序编到 <产物目录>/tests/vkcompute-linux。
# GL 产物：<产物目录>/gl/ 下的 libEGL.so.1、libGLESv2.so.2 与 libgallium-<mesa 版本>.so，
# 文件名取各库的 SONAME；GL 探针编到 <产物目录>/tests/glprobe-linux。
# 退出码：0 成功；1 用法错；2 路径不存在、建不出目录、找不到工具、复制或 strip 失败；
#   3 meson setup 失败；4 ninja 失败；5 产物缺失；6 产物核对不符（机器不是 AArch64，清单路径不是 /usr/lib，
#   GL 库没有 SONAME，或产物包含 /mnt/ 下的本机路径）；7 计算程序编译失败；8 GL 探针编译失败。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
set -u

if [ $# -ne 8 ]; then
    printf 'PANVK-LINUX-BUILD: error=usage got=%d expected="<mesa-src> <cross-file> <pregen-dir> <build-dir> <out-dir> <test-source> <gl-probe-source> <driver-dir>"\n' "$#"
    exit 1
fi

src=$1
cross=$2
pregen=$3
build=$4
out=$5
testprog=$6
glprobe=$7
drvdir=$8

# meson 装在 ~/.local/bin；wsl.exe --exec 起的非登录 shell 的 PATH 里没有它。
PATH="$HOME/.local/bin:$PATH"
export PATH

for p in "$src/meson.build" "$cross" "$pregen" "$testprog" "$glprobe" "$drvdir/rk3588gpu_wddm.h"; do
    if [ ! -e "$p" ]; then
        printf 'PANVK-LINUX-BUILD: error=path-missing path=%s\n' "$p"
        exit 2
    fi
done

for tool in meson ninja aarch64-linux-gnu-readelf aarch64-linux-gnu-strip aarch64-linux-gnu-gcc; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        printf 'PANVK-LINUX-BUILD: error=tool-not-found tool=%s\n' "$tool"
        exit 2
    fi
done

if ! mkdir -p "$build" "$out"; then
    printf 'PANVK-LINUX-BUILD: error=mkdir build=%s out=%s\n' "$build" "$out"
    exit 2
fi

# __FILE__ 按编译命令行里的路径展开，源码树在 /mnt/<盘符>/ 下时本机路径会写入产物的断言文本。
# 去除源码树的前缀（meson 用相对构建目录的路径，也可能用绝对路径），契约头目录替换为 driver/，
# 预生成产物目录替换为 pregen/。
src_rel=$(realpath --relative-to="$build" "$src")
prefix_map="['-ffile-prefix-map=$src_rel/=','-ffile-prefix-map=$src/=','-ffile-prefix-map=$drvdir/=driver/','-ffile-prefix-map=$pregen/=pregen/']"

# PanVK 与 zink（OpenGL ES 经 Vulkan）合一档。platforms 为空：来宾没有 X 与 Wayland，
# EGL 的 surfaceless 平台在 egl 打开时由 mesa 自动加入，运行时用 EGL_PLATFORM 选。
# 不用 glvnd：来宾不装 libglvnd，产物自带 libEGL.so.1。
set -- \
    --cross-file "$cross" --prefix=/usr --libdir=lib \
    -Dplatforms= -Dvulkan-drivers=panfrost -Dgallium-drivers=zink -Dopengl=true \
    -Dgles1=disabled -Dgles2=enabled -Degl=enabled -Dglvnd=disabled -Dgbm=disabled -Dglx=disabled \
    -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system \
    -Dpan-precomp-dir="$pregen" \
    -Dshader-cache=disabled -Dzlib=disabled -Dzstd=disabled \
    -Dexpat=disabled -Dxmlconfig=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
    -Dperfetto=false -Dbuild-tests=false -Dvulkan-layers= -Dtools= -Dvideo-codecs= \
    -Dgallium-va=disabled -Dvulkan-manifest-per-architecture=true \
    -Dpanthor-linux-guest=enabled \
    -Drk3588gpu-driver-dir="$drvdir" \
    "-Dc_args=$prefix_map" "-Dcpp_args=$prefix_map"

# 契约头目录每次都传：--reconfigure 与 --wipe 两条路径都按本次的值重设，构建目录原先
# 记的目录（或没记、取 mesa 缺省的源码树上三级 driver/）与本次不同时以本次为准。
# 上一次的值取自 meson-private/cmd_line.txt 的 rk3588gpu-driver-dir = <路径> 一行，只用于输出。
prev_drv=''
if [ -f "$build/meson-private/cmd_line.txt" ]; then
    prev_drv=$(sed -n 's/^rk3588gpu-driver-dir = //p' "$build/meson-private/cmd_line.txt" | head -n 1)
fi
if [ "$prev_drv" != "$drvdir" ]; then
    printf 'PANVK-LINUX-BUILD: setup driver-dir changed prev=%s now=%s\n' "${prev_drv:-none}" "$drvdir"
fi

# 第二次起用 --reconfigure，参数按现状更新；构建目录还没配置过就全新配置。
# meson 在构建目录里记下首次配置时交叉文件的绝对路径，--reconfigure 先读这份旧文件，
# 换了工作树（旧路径已删或不是本次的交叉文件）就失败或沿用旧文件。此时改用 --wipe：
# 同一构建目录清空后按本次参数重新配置，代价是全部重编一次。
# 上一次配置用的交叉文件取自 meson-private/cmd_line.txt 的 cross_file = ['<路径>'] 一行。
prev_cross=''
if [ -f "$build/meson-private/cmd_line.txt" ]; then
    prev_cross=$(sed -n "s/^cross_file = \['\([^']*\)'\]\$/\1/p" "$build/meson-private/cmd_line.txt" | head -n 1)
fi
printf 'PANVK-LINUX-BUILD: stage=setup build=%s prev_cross=%s\n' "$build" "${prev_cross:-none}"
if [ -f "$build/meson-private/coredata.dat" ] && [ "$prev_cross" != "$cross" ]; then
    printf 'PANVK-LINUX-BUILD: setup mode=wipe reason=cross-file-changed prev=%s now=%s\n' "${prev_cross:-none}" "$cross"
    meson setup --wipe "$build" "$src" "$@"
elif [ -f "$build/meson-private/coredata.dat" ]; then
    meson setup --reconfigure "$build" "$src" "$@"
else
    meson setup "$build" "$src" "$@"
fi
rc=$?
printf 'PANVK-LINUX-BUILD: stage=setup exit=%d\n' "$rc"
[ "$rc" -eq 0 ] || exit 3

printf 'PANVK-LINUX-BUILD: stage=ninja\n'
ninja -C "$build"
rc=$?
printf 'PANVK-LINUX-BUILD: stage=ninja exit=%d\n' "$rc"
[ "$rc" -eq 0 ] || exit 4

so="$build/src/panfrost/vulkan/libvulkan_panfrost.so"
json="$build/src/panfrost/vulkan/panfrost_icd.aarch64.json"
for f in "$so" "$json"; do
    if [ ! -f "$f" ]; then
        printf 'PANVK-LINUX-BUILD: error=artifact-missing path=%s\n' "$f"
        exit 5
    fi
done

printf 'PANVK-LINUX-BUILD: stage=collect out=%s\n' "$out"
if ! cp -f "$so" "$out/libvulkan_panfrost.so" || ! cp -f "$json" "$out/panfrost_icd.aarch64.json"; then
    printf 'PANVK-LINUX-BUILD: error=copy-failed out=%s\n' "$out"
    exit 2
fi

# 只 strip 产物目录里的那一份，构建目录里保留未 strip 的：打包与上板用产物目录，
# 调试仍可取带符号的原件。strip 不改变机器类型与清单里的路径。
build_size=$(stat -c %s "$so")
if ! aarch64-linux-gnu-strip --strip-unneeded "$out/libvulkan_panfrost.so"; then
    printf 'PANVK-LINUX-BUILD: error=strip-failed path=%s\n' "$out/libvulkan_panfrost.so"
    exit 2
fi
out_size=$(stat -c %s "$out/libvulkan_panfrost.so")
printf 'PANVK-LINUX-BUILD: strip size build=%s out=%s\n' "$build_size" "$out_size"

# 核对产物：机器须是 AArch64；清单的 library_path 须是 --prefix=/usr --libdir=lib
# 得到的绝对路径 /usr/lib/libvulkan_panfrost.so。
machine=$(aarch64-linux-gnu-readelf -h "$out/libvulkan_panfrost.so" | sed -n 's/^[[:space:]]*Machine:[[:space:]]*//p')
printf 'PANVK-LINUX-BUILD: readelf machine=%s\n' "$machine"
libpath=$(sed -n 's/.*"library_path"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$out/panfrost_icd.aarch64.json" | head -n 1)
printf 'PANVK-LINUX-BUILD: icd library_path=%s\n' "$libpath"

if [ "$machine" != "AArch64" ]; then
    printf 'PANVK-LINUX-BUILD: error=machine machine=%s expected=AArch64\n' "$machine"
    exit 6
fi
if [ "$libpath" != "/usr/lib/libvulkan_panfrost.so" ]; then
    printf 'PANVK-LINUX-BUILD: error=library-path value=%s expected=/usr/lib/libvulkan_panfrost.so\n' "$libpath"
    exit 6
fi

# 来宾里的最小计算程序：头文件用源码树的 include/vulkan，入口经 dlopen 取，链接只需 libdl。
# 它不进驱动包，只供上板核对 PanVK 能提交一笔计算。
printf 'PANVK-LINUX-BUILD: stage=testprog out=%s/tests/vkcompute-linux\n' "$out"
if ! mkdir -p "$out/tests"; then
    printf 'PANVK-LINUX-BUILD: error=mkdir path=%s\n' "$out/tests"
    exit 2
fi
aarch64-linux-gnu-gcc -std=c11 -O2 -Wall -Wextra -Werror -I "$src/include" \
    -o "$out/tests/vkcompute-linux" "$testprog" -ldl
rc=$?
printf 'PANVK-LINUX-BUILD: stage=testprog exit=%d\n' "$rc"
[ "$rc" -eq 0 ] || exit 7
if [ ! -s "$out/tests/vkcompute-linux" ]; then
    printf 'PANVK-LINUX-BUILD: error=artifact-missing path=%s\n' "$out/tests/vkcompute-linux"
    exit 5
fi

# GL 产物：libEGL 与 libGLESv2 在构建目录里的文件名带完整版本号（.so.1.0.0），来宾里的
# 动态链接器与探针按 SONAME 找，所以按 SONAME 命名，不复制符号链接（驱动包只能带普通文件）。
# libgallium 的 SONAME 带 mesa 版本，按通配取构建目录里唯一的那一份。
# 先清空 gl/：换 mesa 版本后旧的 libgallium-<旧版本>.so 不能留下，打包脚本按目录内容核对 INF。
printf 'PANVK-LINUX-BUILD: stage=gl out=%s/gl\n' "$out"
gallium_count=0
gallium=''
for f in "$build"/src/gallium/targets/dri/libgallium-*.so; do
    [ -f "$f" ] || continue
    gallium=$f
    gallium_count=$((gallium_count + 1))
done
if [ "$gallium_count" -ne 1 ]; then
    printf 'PANVK-LINUX-BUILD: error=artifact-missing path=%s/src/gallium/targets/dri/libgallium-*.so count=%d expected=1\n' "$build" "$gallium_count"
    exit 5
fi
if ! rm -rf "$out/gl" || ! mkdir -p "$out/gl"; then
    printf 'PANVK-LINUX-BUILD: error=mkdir path=%s\n' "$out/gl"
    exit 2
fi
for f in "$build/src/egl/libEGL.so.1.0.0" "$build/src/mesa/glapi/es2api/libGLESv2.so.2.0.0" "$gallium"; do
    if [ ! -f "$f" ]; then
        printf 'PANVK-LINUX-BUILD: error=artifact-missing path=%s\n' "$f"
        exit 5
    fi
    soname=$(aarch64-linux-gnu-readelf -d "$f" | sed -n 's/.*(SONAME).*\[\(.*\)\].*/\1/p')
    if [ -z "$soname" ]; then
        printf 'PANVK-LINUX-BUILD: error=soname-missing path=%s\n' "$f"
        exit 6
    fi
    dst="$out/gl/$soname"
    if ! cp -f "$f" "$dst" || ! aarch64-linux-gnu-strip --strip-unneeded "$dst"; then
        printf 'PANVK-LINUX-BUILD: error=copy-or-strip-failed path=%s target=%s\n' "$f" "$dst"
        exit 2
    fi
    gl_machine=$(aarch64-linux-gnu-readelf -h "$dst" | sed -n 's/^[[:space:]]*Machine:[[:space:]]*//p')
    printf 'PANVK-LINUX-BUILD: gl file=%s build_size=%s out_size=%s machine=%s\n' "$soname" "$(stat -c %s "$f")" "$(stat -c %s "$dst")" "$gl_machine"
    if [ "$gl_machine" != "AArch64" ]; then
        printf 'PANVK-LINUX-BUILD: error=machine path=%s machine=%s expected=AArch64\n' "$dst" "$gl_machine"
        exit 6
    fi
done

# GL 探针：头文件用源码树的 include/EGL 与 include/GLES2，入口经 dlopen 取，链接只需 libdl。
printf 'PANVK-LINUX-BUILD: stage=glprobe out=%s/tests/glprobe-linux\n' "$out"
aarch64-linux-gnu-gcc -std=c11 -O2 -Wall -Wextra -Werror -I "$src/include" \
    -o "$out/tests/glprobe-linux" "$glprobe" -ldl
rc=$?
printf 'PANVK-LINUX-BUILD: stage=glprobe exit=%d\n' "$rc"
[ "$rc" -eq 0 ] || exit 8
if [ ! -s "$out/tests/glprobe-linux" ]; then
    printf 'PANVK-LINUX-BUILD: error=artifact-missing path=%s\n' "$out/tests/glprobe-linux"
    exit 5
fi

# 产物随驱动包发布，不得包含本机路径。
for f in "$out/libvulkan_panfrost.so" "$out"/gl/*.so* "$out/tests/vkcompute-linux" "$out/tests/glprobe-linux"; do
    if grep -aqE '/mnt/[a-z]/' "$f"; then
        printf 'PANVK-LINUX-BUILD: error=local-path path=%s value=%s expected=no-/mnt-path\n' "$f" "$(grep -aoE '/mnt/[a-z]/[A-Za-z0-9._/-]*' "$f" | head -n 1)"
        exit 6
    fi
done

printf 'PANVK-LINUX-BUILD: artifacts so=%s json=%s testprog=%s gl=%s glprobe=%s\n' "$out/libvulkan_panfrost.so" "$out/panfrost_icd.aarch64.json" "$out/tests/vkcompute-linux" "$out/gl" "$out/tests/glprobe-linux"
exit 0
