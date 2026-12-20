#!/bin/sh
# recover.sh：在板上 Armbian（root）里救援 gpu-win 的 KMDF 驱动——Windows 开不了机时挪走 ACPITABL.DAT、改名禁用 rk3588gpu.sys、收集日志。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-SET-RECOV
#
# 安装时 install-gpu.ps1 把本文件拷到 C:\rock5t\gpu\tools\，Armbian 下就是 /workspace/rock5t/gpu/tools/recover.sh
# （/workspace = Windows 的 C:，Armbian 的 fstab 用 ntfs3 读写挂载 NVMe p4）。必须是 LF 换行。
#
# 用法：sh /workspace/rock5t/gpu/tools/recover.sh <命令>
#   status            只读：挂载状态、ACPITABL.DAT（哈希/OEM ID/Table ID）、驱动库里的 rk3588gpu.sys 与 .disabled-*、
#                     备份、驱动写穿日志 rk3588gpu-kernel.log 最后 60 行、最新 gpudiag/stage0 日志尾、setupapi.dev.log 里
#                     RKCP3005/rk3588gpu 的最后几行、Minidump 列表
#   pull-logs         只读：把上面这些文件拷到 /root/gpu-logs/<时间>/（带 SHA256SUMS），最后打印 OUT=<目录>
#   disable-driver    把 DriverStore/FileRepository/rk3588gpu.inf_arm64_*/rk3588gpu.sys（以及万一有的
#                     System32/drivers/rk3588gpu.sys）改名为 rk3588gpu.sys.disabled-<时间>：设备变成"无驱动"，表照常加载
#   enable-driver     把最新的 .disabled-* 改回 rk3588gpu.sys
#   remove-ssdt [--force]
#                     OEM ID "RKCP  " + OEM Table ID "RKGPU   "（我们的表）时，把 Windows/System32/ACPITABL.DAT 挪到
#                     /workspace/rock5t/gpu/backup/ACPITABL.DAT.removed-<时间>（挪而不删，留证据；同卷改名保留 NTFS 权限）；
#                     不是我们的表就拒绝，--force 才挪（同样只挪不删）
#   steps             打印下面这份"Windows 开不了机时的完整步骤"
# 改动类命令结束都 sync。脚本从不调用 rock5t-boot，何时切回 Windows 由操作者决定。
# /workspace 没有以 ntfs3 读写挂载时，改动类命令直接停下：ntfs3 对 dirty 卷不带 force 拒绝读写挂载，
# "mount -o remount,rw,force" 是 ntfs3 自己标注不推荐的选项，交给用户决定。
#
# ---- Windows 开不了机时的完整步骤（steps 命令打印同样内容）----
#  0. 现象判断：蓝屏 → Windows 自动重启，默认启动项就是 Armbian；整机停止响应（总线无响应）→ 没有看门狗，请用户断电重上电
#     （或按复位），之后也会进 Armbian。系统不通时也可以用 Linkr 走 edk2 菜单（菜单说明）。
#  1. 电脑上：ssh <开发板 Armbian>（root；Armbian 与 Windows 同一 IP，Windows 一侧的主机名此时会报主机密钥不符，正常）。
#  2. sh /workspace/rock5t/gpu/tools/recover.sh status
#     看 rk3588gpu-kernel.log 的最后一行：驱动在每个风险点之前写穿落盘，最后一行之后的那一步就是停止响应/蓝屏的地方；
#     开机就挂、日志没有新行 → 多半是表或驱动加载阶段，看 setupapi 段和 Minidump。
#  3. sh /workspace/rock5t/gpu/tools/recover.sh pull-logs   （先留证据）
#     电脑上（仓库根）：pwsh -File tools\fetch-logs.ps1 -FromArmbian
#  4. 二选一（先选影响小的）：
#     - 驱动的问题（日志里有 rk3588gpu 的行，或 Minidump 指向 rk3588gpu.sys）：recover.sh disable-driver
#     - 表的问题（没有任何 rk3588gpu 日志就挂、或 ACPI 相关蓝屏）：recover.sh remove-ssdt
#  5. rock5t-boot windows   （Armbian 里设 BootNext 并重启进 Windows）
#  6. Windows 起来后：disable-driver 过的，pwsh -File C:\rock5t\gpu\tools\uninstall-gpu.ps1 -DriverOnly 清掉驱动包；
#     remove-ssdt 过的，表已不在，设备节点自然消失。修好后重新 install-gpu.ps1。
#  7. 以上都不行（极少）：用 install-gpu.ps1 第一次放表时存的 C:\rock5t\gpu\backup\<时间>\SYSTEM.hiv 离线覆盖
#     /workspace/Windows/System32/config/SYSTEM（先问用户；覆盖前把原文件也拷一份）。
#
# 测试用环境变量：WINROOT（缺省 /workspace）、GPU_LOGS_OUT（pull-logs 的输出目录，缺省 /root/gpu-logs/<时间>）、
# RECOVER_SKIP_MOUNT_CHECK=1（在不是 ntfs3 挂载点的假目录上测试时跳过挂载检查）。
set -eu

WIN=${WINROOT:-/workspace}
SYS32="$WIN/Windows/System32"
TABLE="$SYS32/ACPITABL.DAT"
REPO="$SYS32/DriverStore/FileRepository"
GPU="$WIN/rock5t/gpu"
TS=$(date +%Y%m%d-%H%M%S)

say() { printf '%s\n' "$*"; }
die() { printf 'recover.sh: %s\n' "$*" >&2; exit 1; }

# 改动前确认 $WIN 是 ntfs3 读写挂载
need_rw() {
  [ "${RECOVER_SKIP_MOUNT_CHECK:-0}" = 1 ] && return 0
  fstype=$(findmnt -n -o FSTYPE "$WIN" 2>/dev/null || true)
  opts=$(findmnt -n -o OPTIONS "$WIN" 2>/dev/null || true)
  case "$fstype" in
    ntfs3) ;;
    *) die "$WIN is not an ntfs3 mount point (fstype '$fstype'); stop and ask the user" ;;
  esac
  case ",$opts," in
    *,rw,*) ;;
    *) die "$WIN is mounted read-only ($opts): ntfs3 refuses rw on a dirty volume; stop and ask the user (remount,rw,force is their call)" ;;
  esac
}

# 表头字段：table_field <文件> <偏移> <长度>（ASCII，保留结尾空格）
table_field() { dd if="$1" bs=1 skip="$2" count="$3" 2>/dev/null | tr -d '\000'; }
is_our_table() {
  [ "$(table_field "$1" 0 4)" = "SSDT" ] && [ "$(table_field "$1" 10 6)" = "RKCP  " ] && [ "$(table_field "$1" 16 8)" = "RKGPU   " ]
}

cmd_status() {
  say "== $WIN"
  if command -v findmnt >/dev/null 2>&1; then findmnt "$WIN" || say "(not a mount point)"; fi
  say ""
  say "== $TABLE"
  if [ -f "$TABLE" ]; then
    ls -l "$TABLE"
    sha256sum "$TABLE"
    say "signature '$(table_field "$TABLE" 0 4)'  OEM ID '$(table_field "$TABLE" 10 6)'  OEM Table ID '$(table_field "$TABLE" 16 8)'"
    if is_our_table "$TABLE"; then say "-> the gpu-win table (remove-ssdt moves it)"; else say "-> NOT the gpu-win table"; fi
  else
    say "not present"
  fi
  say ""
  say "== driver store ($REPO/rk3588gpu.inf_arm64_*)"
  found=0
  for d in "$REPO"/rk3588gpu.inf_arm64_*; do
    [ -d "$d" ] || continue
    found=1
    say "$d:"
    ls -l "$d" | sed 's/^/  /'
  done
  [ $found = 1 ] || say "no rk3588gpu package directory"
  for f in "$SYS32/drivers/rk3588gpu.sys" "$SYS32"/drivers/rk3588gpu.sys.disabled-*; do
    [ -f "$f" ] && ls -l "$f"
  done
  say ""
  say "== backups ($GPU/backup)"
  ls -l "$GPU/backup" 2>/dev/null || say "none"
  say ""
  say "== $GPU/logs/rk3588gpu-kernel.log (last 60 lines; the last line = the last checkpoint written through before a hang)"
  if [ -f "$GPU/logs/rk3588gpu-kernel.log" ]; then
    ls -l "$GPU/logs/rk3588gpu-kernel.log"
    tail -n 60 "$GPU/logs/rk3588gpu-kernel.log"
  else
    say "not present"
  fi
  f=$(ls -1t "$GPU"/logs/gpudiag-*.log 2>/dev/null | head -n 1 || true)
  if [ -n "$f" ]; then say ""; say "== $f (last 30 lines)"; tail -n 30 "$f"; fi
  f=$(ls -1t "$GPU"/logs/stage0-*.txt 2>/dev/null | head -n 1 || true)
  if [ -n "$f" ]; then say ""; say "== $f (last 15 lines)"; tail -n 15 "$f"; fi
  say ""
  sl="$WIN/Windows/INF/setupapi.dev.log"
  say "== $sl (lines with RKCP3005 / rk3588gpu, last 40)"
  if [ -f "$sl" ]; then
    if [ "$(head -c 2 "$sl" | od -An -tx1 | tr -d ' \n')" = "fffe" ]; then
      iconv -f UTF-16LE -t UTF-8 "$sl" | grep -a -n -i -e 'RKCP3005' -e 'rk3588gpu' | tail -n 40 || true
    else
      grep -a -n -i -e 'RKCP3005' -e 'rk3588gpu' "$sl" | tail -n 40 || true
    fi
  else
    say "not present"
  fi
  say ""
  say "== minidumps"
  ls -l "$WIN/Windows/Minidump" 2>/dev/null || say "no Minidump directory"
  ls -l "$WIN/Windows/MEMORY.DMP" 2>/dev/null || true
}

cmd_pull_logs() {
  OUT=${GPU_LOGS_OUT:-/root/gpu-logs/$TS}
  mkdir -p "$OUT"
  cp -p "$WIN/Windows/INF/setupapi.dev.log" "$OUT/" 2>/dev/null || say "(no setupapi.dev.log)"
  cp -p "$SYS32/winevt/Logs/System.evtx" "$OUT/" 2>/dev/null || say "(no System.evtx)"
  if [ -d "$WIN/Windows/Minidump" ]; then mkdir -p "$OUT/Minidump"; cp -p "$WIN/Windows/Minidump/"* "$OUT/Minidump/" 2>/dev/null || true; fi
  if [ -d "$GPU/logs" ]; then cp -rp "$GPU/logs" "$OUT/gpu-logs"; fi
  [ -f "$TABLE" ] && cp -p "$TABLE" "$OUT/ACPITABL.DAT.current"
  cmd_status > "$OUT/status.txt" 2>&1 || true
  (cd "$OUT" && find . -type f ! -name SHA256SUMS -exec sha256sum {} + > SHA256SUMS)
  say "copied $(find "$OUT" -type f | wc -l) files"
  say "OUT=$OUT"
  say "on the PC, in the repo root: pwsh -File tools\\fetch-logs.ps1 -FromArmbian   (or: scp -r <开发板 Armbian>:$OUT logs/board/)"
}

cmd_disable_driver() {
  need_rw
  found=0
  for f in "$REPO"/rk3588gpu.inf_arm64_*/rk3588gpu.sys "$SYS32/drivers/rk3588gpu.sys"; do
    [ -f "$f" ] || continue
    mv "$f" "$f.disabled-$TS"
    say "disabled $f -> $(basename "$f").disabled-$TS"
    found=1
  done
  sync
  if [ $found = 1 ]; then
    say "next: rock5t-boot windows; then in Windows: pwsh -File C:\\rock5t\\gpu\\tools\\uninstall-gpu.ps1 -DriverOnly"
  else
    say "no rk3588gpu.sys found (already disabled? see: recover.sh status)"
  fi
}

cmd_enable_driver() {
  need_rw
  found=0
  for d in "$REPO"/rk3588gpu.inf_arm64_* "$SYS32/drivers"; do
    [ -d "$d" ] || continue
    last=$(ls -1 "$d"/rk3588gpu.sys.disabled-* 2>/dev/null | sort | tail -n 1 || true)
    [ -n "$last" ] || continue
    if [ -f "$d/rk3588gpu.sys" ]; then say "$d/rk3588gpu.sys exists; left $last alone"; continue; fi
    mv "$last" "$d/rk3588gpu.sys"
    say "enabled $d/rk3588gpu.sys (from $(basename "$last"))"
    found=1
  done
  sync
  [ $found = 1 ] || say "nothing to enable"
}

cmd_remove_ssdt() {
  need_rw
  if [ ! -f "$TABLE" ]; then say "no $TABLE: nothing to do"; return 0; fi
  sig=$(table_field "$TABLE" 0 4); oem=$(table_field "$TABLE" 10 6); tid=$(table_field "$TABLE" 16 8)
  if ! is_our_table "$TABLE"; then
    if [ "${1:-}" != "--force" ]; then
      die "$TABLE is not the gpu-win table (signature '$sig' OEM '$oem' table '$tid'): left alone (--force moves it anyway)"
    fi
    say "not the gpu-win table (signature '$sig' OEM '$oem' table '$tid'), moving it anyway (--force)"
  fi
  mkdir -p "$GPU/backup"
  to="$GPU/backup/ACPITABL.DAT.removed-$TS"
  mv "$TABLE" "$to"
  sync
  say "moved $TABLE -> $to"
  say "next: rock5t-boot windows (the GPU device is gone after that boot; reinstall with install-gpu.ps1 when fixed)"
}

cmd_steps() {
  sed -n '/^# ---- Windows 开不了机时的完整步骤/,/^# 测试用环境变量/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'
}

usage() {
  sed -n '2,27p' "$0" | sed 's/^# \{0,1\}//'
  exit 2
}

[ $# -ge 1 ] || usage
cmd=$1
shift
case "$cmd" in
  status) cmd_status ;;
  pull-logs) cmd_pull_logs ;;
  disable-driver) cmd_disable_driver ;;
  enable-driver) cmd_enable_driver ;;
  remove-ssdt) cmd_remove_ssdt "${1:-}" ;;
  steps) cmd_steps ;;
  -h|--help|help) usage ;;
  *) say "unknown command: $cmd"; usage ;;
esac
