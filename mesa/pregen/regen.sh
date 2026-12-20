#!/usr/bin/env bash
# regen.sh：在 Docker 容器 rock5t-accel-build（ubuntu:26.04，llvm-21）里，用 gpu-win mesa 的一个提交重出本目录的预生成产物：
#   - libpan：8 个架构（4 5 6 7 9 10 12 13）× libpan_vN.spv、libpan_vN.cpp/.h、libpan_shaders_vN.c/.h = 40 个文件；
#   - libpoly：libpoly.spv、libpoly.cpp、libpoly.h（与架构无关）。
# host 工具 mesa_clc / vtn_bindgen2 / panfrost_compile 也用同一份源码在容器里现编，产物只取决于这一个提交。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（电脑上，在仓库根目录的 Git Bash 里运行；<sha> 换成提交号，<in> / <out> 换成自己新建的空目录，
# pwd -W 给出 F:/... 形式的仓库根路径）：
#   export MSYS_NO_PATHCONV=1
#   git -C mesa/src/mesa-26.0.8 archive --format=tar.gz -o <in>/mesa-<sha>.tar.gz <sha>
#   docker run --rm -v "<in>:/in:ro" -v "<out>:/out" -v "$(pwd -W)/mesa/pregen:/pregen:ro" \
#     rock5t-accel-build bash -c "tr -d '\r' < /pregen/regen.sh > /tmp/regen.sh && bash /tmp/regen.sh /in/mesa-<sha>.tar.gz <sha> /out"
#   核对 <out> 与 mesa/pregen 的差异后，把 <out> 下的 libpan_*、libpoly.*、SHA256SUMS、pregen-info.txt 拷回 mesa/pregen/。
#
# 不联网：只用镜像里已装的工具（meson、ninja、gcc、llvm-21、libclc-21、SPIRV-LLVM-Translator）。只写容器内的 /tmp 和 <out>。
set -euo pipefail

TAR=$1      # git archive 出的源码包
SHA=$2      # 该包对应的提交号（只记进 pregen-info.txt）
OUT=$3      # 输出目录
W=/tmp/regen
export LC_ALL=C

log() { printf '\n==== %s\n' "$*"; }

log "0. 工具与输入"
meson --version; ninja --version; gcc --version | head -n 1; llvm-config-21 --version
sha256sum "$TAR"

log "1. 解压源码"
rm -rf "$W"; mkdir -p "$W/src"
tar -xzf "$TAR" -C "$W/src"

log "2. host 工具（选项照 rock5t-accel 第 1 阶段的 build-host：release，断言开）"
# 上游 pan_nir_lower_xfb.c 在容器的 gcc 15.2 下触发 -Werror=missing-prototypes，只放宽主机工具这一项警告；产物不变
meson setup "$W/host" "$W/src" -Dbuildtype=release \
  -Dc_args=-Wno-error=missing-prototypes \
  -Dgallium-drivers=panfrost -Dvulkan-drivers= -Dplatforms= \
  -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=disabled \
  -Dmesa-clc=enabled -Dprecomp-compiler=enabled -Dllvm=enabled -Dshared-llvm=enabled \
  -Dvalgrind=disabled -Dlibunwind=disabled > "$W/host-setup.log" 2>&1 || { tail -n 40 "$W/host-setup.log"; exit 3; }
ninja -C "$W/host" -j "$(nproc)" \
  src/compiler/clc/mesa_clc src/compiler/spirv/vtn_bindgen2 src/panfrost/clc/panfrost_compile \
  > "$W/host-ninja.log" 2>&1 || { tail -n 60 "$W/host-ninja.log"; exit 4; }
tail -n 3 "$W/host-ninja.log"
mkdir -p "$W/tools"
cp "$W/host/src/compiler/clc/mesa_clc" "$W/host/src/compiler/spirv/vtn_bindgen2" \
   "$W/host/src/panfrost/clc/panfrost_compile" "$W/tools/"
export PATH="$W/tools:$PATH"

log "3. 产物构建目录（release + NDEBUG，CL 里的 assert 不编进去，与 2026-10-08 那次相同；gallium panfrost 打开 with_poly）"
# 不开 PanVK：libpan 与 libpoly 只随 gallium panfrost 建，PanVK 打开时 meson 要求 glslangValidator（BVH 着色器），
# 镜像里没有。用 a6db15c1 核过：关掉 PanVK 前后，43 个产物逐字节相同。
meson setup "$W/pregen" "$W/src" -Dbuildtype=release -Db_ndebug=true \
  -Dgallium-drivers=panfrost -Dvulkan-drivers= -Dplatforms= \
  -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=disabled \
  -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system \
  -Dvalgrind=disabled -Dlibunwind=disabled -Dshader-cache=disabled -Dzstd=disabled \
  -Dvideo-codecs= > "$W/pregen-setup.log" 2>&1 || { tail -n 40 "$W/pregen-setup.log"; exit 5; }
grep -E "Program (mesa_clc|vtn_bindgen2|panfrost_compile) found" "$W/pregen-setup.log"

log "4. 只构建 libpan 的 24 个目标与 libpoly 的 2 个目标"
targets="src/poly/cl/libpoly.spv src/poly/cl/libpoly.cpp"
for v in 4 5 6 7 9 10 12 13; do
  targets="$targets src/panfrost/libpan/libpan_v$v.spv src/panfrost/libpan/libpan_v$v.cpp src/panfrost/libpan/libpan_shaders_v$v.c"
done
ninja -C "$W/pregen" -j "$(nproc)" $targets > "$W/pregen-ninja.log" 2>&1 || { tail -n 60 "$W/pregen-ninja.log"; exit 6; }
tail -n 3 "$W/pregen-ninja.log"

log "5. 产物 → $OUT"
mkdir -p "$OUT"
rm -f "$OUT"/libpan_* "$OUT"/libpoly.* "$OUT"/SHA256SUMS "$OUT"/pregen-info.txt
L="$W/pregen/src/panfrost/libpan"
P="$W/pregen/src/poly/cl"
cp "$L"/libpan_v*.spv "$L"/libpan_v*.cpp "$L"/libpan_v*.h "$L"/libpan_shaders_v*.h "$L"/libpan_shaders_v*.c "$OUT"/
cp "$P"/libpoly.spv "$P"/libpoly.cpp "$P"/libpoly.h "$OUT"/
cd "$OUT"
sha256sum libpan_* libpoly.* > SHA256SUMS
{
  echo "libpan 与 libpoly 预编译产物（design/13 第 7.7 节；design/s2k/S10-10.md）。重出方法见本目录 regen.sh 的文件头"
  echo "mesa            gpu-win 提交 $SHA（git archive 源码包 sha256 $(sha256sum "$TAR" | cut -d' ' -f1)）"
  echo "generated (utc) $(date -u '+%Y-%m-%d %H:%M:%S')"
  echo "container       rock5t-accel-build（$(. /etc/os-release; echo "$PRETTY_NAME")，llvm $(llvm-config-21 --version)）；host tools 用同一份源码现编"
  echo "host tools      $(cd "$W/tools" && for t in mesa_clc vtn_bindgen2 panfrost_compile; do printf '%s %s %s; ' "$t" "$(stat -c %s "$t")" "$(sha256sum "$t" | cut -c1-16)"; done)"
  echo "meson           $(meson --version)   ninja $(ninja --version)   gcc $(gcc -dumpfullversion)"
  echo "host options    -Dbuildtype=release -Dgallium-drivers=panfrost -Dvulkan-drivers= -Dplatforms= -Dmesa-clc=enabled -Dprecomp-compiler=enabled -Dllvm=enabled -Dshared-llvm=enabled"
  echo "pregen options  -Dbuildtype=release -Db_ndebug=true -Dgallium-drivers=panfrost -Dvulkan-drivers= -Dplatforms= -Dmesa-clc=system -Dprecomp-compiler=system -Dllvm=disabled"
  echo "targets         libpan: 8 arch (4 5 6 7 9 10 12 13) x (spv, cpp+h, shaders c+h) = 40 files; libpoly: spv, cpp+h = 3 files"
} > pregen-info.txt
ls "$OUT" | wc -l
cat pregen-info.txt
echo "DONE"
