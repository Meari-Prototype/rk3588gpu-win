#!/bin/sh
# recover-disable-mcdm.sh：在 Armbian 上把 Windows C: 里第 2 段（MCDM / Display 类 WDDM 变体）包的 rk3588gpu.sys 改名，让下次
# 启动 Windows 时设备绑定的驱动加载失败（Code 39，不蓝屏；开发板实测 PnP 会自己退回仍完整的 KMDF 留档包），然后进 Windows
# 用 install-gpu.ps1 回退或重装。只在 recover.sh disable-driver 不覆盖第 2 段包目录时用。
# 目标 = DriverStore 里每个 rk3588gpu*.inf_arm64_*/ 目录中 INF 的 Class 为 Display 或 ComputeAccelerator 的（KMDF 留档包的
# Class 是 System，不动）。按 Class 挑而不写死目录哈希：目录哈希随包变化。
# 用法：sh recover-disable-mcdm.sh [--force-rw]   （不带 --force-rw 只报告，不改动）
#   --force-rw：卷是 dirty（Windows 蓝屏没干净关机）时 ntfs3 拒绝 rw 挂载，这里用 -o rw,force 挂到 /mnt/winrw 做改名；
#               这是 ntfs3 标注不推荐的选项，需用户批准。改完立即 sync + umount。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
set -e
DEV=/dev/nvme0n1p4
TS=$(date +%Y%m%d-%H%M%S)
say() { echo "recover-disable-mcdm: $*"; }

# 列出目标：$1 = 挂载点
targets() {
  for d in "$1"/Windows/System32/DriverStore/FileRepository/rk3588gpu*.inf_arm64_*; do
    [ -d "$d" ] || continue
    inf=$(ls "$d"/*.inf 2>/dev/null | head -1)
    [ -n "$inf" ] || continue
    if tr -d '\r' < "$inf" | grep -qi '^Class *= *\(Display\|ComputeAccelerator\)'; then
      [ -f "$d/rk3588gpu.sys" ] && echo "$d/rk3588gpu.sys"
    fi
  done
}

if [ "$1" != "--force-rw" ]; then
  say "dry run (no --force-rw): would rename these files:"
  mkdir -p /mnt/winro; mountpoint -q /mnt/winro || mount -t ntfs3 -o ro "$DEV" /mnt/winro
  targets /mnt/winro | while read -r f; do ls -la "$f"; done
  say "(KMDF package, left alone:)"
  for d in /mnt/winro/Windows/System32/DriverStore/FileRepository/rk3588gpu*.inf_arm64_*; do
    inf=$(ls "$d"/*.inf 2>/dev/null | head -1); [ -n "$inf" ] || continue
    tr -d '\r' < "$inf" | grep -qi '^Class *= *System' && echo "  $d"
  done
  exit 0
fi
MNT=/mnt/winrw
# 释放只读挂载（同一设备不能同时 ro/rw 两种挂）
mountpoint -q /mnt/winro && umount /mnt/winro
mountpoint -q /workspace && umount /workspace || true
mkdir -p "$MNT"
mount -t ntfs3 -o rw,force "$DEV" "$MNT"
say "mounted $DEV rw,force at $MNT"
found=0
for f in $(targets "$MNT"); do
  mv "$f" "$f.disabled-$TS"
  say "disabled $f -> $(basename "$f").disabled-$TS"
  found=$((found + 1))
done
sync
umount "$MNT"
say "unmounted; renamed $found file(s)"
say "next: rock5t-boot windows; Windows comes up on the KMDF package (PnP fallback) or Code 39; then install-gpu.ps1 from the wanted package"
