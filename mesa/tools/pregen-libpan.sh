#!/usr/bin/env bash
# pregen-libpan.sh：在 rock5t-accel 的 Docker 容器（rock5t-accel-build，含 llvm-21 与已编好的 host 工具）里，
# 对干净的 Mesa 26.0.8 源码只生成 libpan 的 24 个预编译着色器目标，产物连同 SHA256SUMS 放到 gpu-win/mesa/pregen/。
# 用法（电脑上，在仓库根目录的 Git Bash 里运行，要先 export MSYS_NO_PATHCONV=1；pwd -W 给出 F:/... 形式的路径）：
#   docker run --rm -v rock5t-accel-work:/work -v "$(pwd -W)/mesa:/gpu" rock5t-accel-build \
#     bash -c "tr -d '\r' < /gpu/tools/pregen-libpan.sh > /tmp/pregen.sh && bash /tmp/pregen.sh"
# 容器镜像与数据卷借用 rock5t-accel 项目的，不改该项目的文件。
# 文档：VK
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
set -euo pipefail

MESA_VERSION=26.0.8
MESA_SHA256=caf1c0061a68e88dfa74967a7e780c0e85d65b6c4e334cd69095a5dc54ad78bc
WORK=/work/gpuwin-pregen        # 放在 docker 卷里（Windows 挂载慢）
GPU=/gpu                          # gpu-win/mesa 的挂载点
OUT=$GPU/pregen
HOST_TOOLS=/work/host-tools/bin   # rock5t-accel 第 1 阶段编出的 mesa_clc / vtn_bindgen2 / panfrost_compile（同版 26.0.8，llvm-21）

log() { printf '\n==== %s\n' "$*"; }

log "0. 前置检查"
for t in mesa_clc vtn_bindgen2 panfrost_compile; do
  [ -x "$HOST_TOOLS/$t" ] || { echo "缺 $HOST_TOOLS/$t（rock5t-accel 的 stage 1 没跑过？）"; exit 2; }
done
echo "$MESA_SHA256  $GPU/dl/mesa-$MESA_VERSION.tar.xz" | sha256sum -c -
export PATH=$HOST_TOOLS:$PATH
meson --version; ninja --version

log "1. 解压干净源码到 $WORK"
rm -rf "$WORK"; mkdir -p "$WORK"
tar -xJf "$GPU/dl/mesa-$MESA_VERSION.tar.xz" -C "$WORK"
cd "$WORK"

log "2. meson setup（本机 x86_64，只为生成 libpan 目标；不编驱动）"
meson setup build "mesa-$MESA_VERSION" -Dbuildtype=release -Db_ndebug=true \
  -Dgallium-drivers= -Dvulkan-drivers=panfrost -Dplatforms= \
  -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=disabled -Dopengl=false \
  -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system \
  -Dvalgrind=disabled -Dlibunwind=disabled -Dshader-cache=disabled -Dzstd=disabled \
  -Dvideo-codecs= > setup.log 2>&1 || { tail -n 40 setup.log; exit 3; }
grep -i "mesa-clc\|precomp\|panfrost\|Vulkan drivers" build/meson-logs/meson-log.txt | tail -n 8 || true

log "3. 只构建 libpan 的 24 个目标"
targets=""
for v in 4 5 6 7 9 10 12 13; do
  targets="$targets src/panfrost/libpan/libpan_v$v.spv src/panfrost/libpan/libpan_v$v.cpp src/panfrost/libpan/libpan_shaders_v$v.c"
done
ninja -C build -j "$(nproc)" $targets > ninja.log 2>&1 || { tail -n 60 ninja.log; exit 4; }

log "4. 产物 → $OUT"
mkdir -p "$OUT"
rm -f "$OUT"/libpan_v*.spv "$OUT"/libpan_v*.cpp "$OUT"/libpan_v*.h "$OUT"/libpan_shaders_v*.h "$OUT"/libpan_shaders_v*.c "$OUT"/SHA256SUMS "$OUT"/pregen-info.txt
cp build/src/panfrost/libpan/libpan_v*.spv build/src/panfrost/libpan/libpan_v*.cpp build/src/panfrost/libpan/libpan_v*.h \
   build/src/panfrost/libpan/libpan_shaders_v*.h build/src/panfrost/libpan/libpan_shaders_v*.c "$OUT"/
cd "$OUT"
sha256sum libpan_* > SHA256SUMS
{
  echo "libpan 预编译着色器产物（预编译着色器产物）"
  echo "mesa            $MESA_VERSION  tarball sha256 $MESA_SHA256（干净源码，未打补丁）"
  echo "generated (utc) $(date -u '+%Y-%m-%d %H:%M:%S')"
  echo "container       rock5t-accel-build（ubuntu:26.04，llvm-21）；host tools: $HOST_TOOLS（rock5t-accel stage 1 产物，同版 26.0.8）"
  echo "host tools      $(ls -la $HOST_TOOLS | tail -n +4 | awk '{print $9, $5, $6, $7, $8}' | tr '\n' ';')"
  echo "meson           $(meson --version)   ninja $(ninja --version)"
  echo "targets         8 arch (4 5 6 7 9 10 12 13) x (spv, cpp+h, shaders c+h) = 40 files"
  echo "meson options   -Dvulkan-drivers=panfrost -Dgallium-drivers= -Dplatforms= -Dmesa-clc=system -Dprecomp-compiler=system -Dllvm=disabled"
} > pregen-info.txt
ls -la "$OUT" | tail -n +2 | wc -l
cat pregen-info.txt
echo "DONE"
