#!/bin/bash
# 会话 1 起 Edge（x8-run1 计划任务法，硬超时到点终止进程并收 D3D 用户态驱动日志）
# → 约 50 s 后用 Linkr 键盘打开 edge://gpu 并连拍 → 查 msedge 各进程架构 / 模块 → 等 x8-run1 结束。
# 命令行给的 edge://gpu 不会打开（截图里是新标签页），所以改用 Linkr 键盘：
# Ctrl+L 进地址栏、输入 edge://gpu 回车；再 Ctrl+F 找 GL_RENDERER、D3D11 feature level 各拍一张。
# 用法（PC 上 bash，从任意目录）：r-edge.sh [--board-host <主机>] <名字> <证据目录> [额外 Edge 参数，如 --disable-gpu-sandbox]
# 例（换成当次证据目录名；不要写尖括号占位符，bash 会当重定向）：
#     r-edge.sh edge-sb tmp/edge-sb
#     r-edge.sh edge-nosb tmp/edge-sb --disable-gpu-sandbox
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 开发板（Windows 一侧）的 ssh 主机名或别名不内置：头两个参数写 --board-host <主机> 时用它，否则取环境变量
# RK3588GPU_BOARD_HOST；两者都没有时报一行错误、退出码 2。
BOARD_HOST=${RK3588GPU_BOARD_HOST:-}
if [ "${1:-}" = --board-host ]; then BOARD_HOST=${2:-}; shift 2 || shift $#; fi
if [ -z "$BOARD_HOST" ]; then
  echo "r-edge.sh: no board host; pass --board-host <host> first or set RK3588GPU_BOARD_HOST" >&2
  exit 2
fi
N=$1
E=$2
X=${3:-}
H=150
S="-o ConnectTimeout=5 -o ServerAliveInterval=5 -o ServerAliveCountMax=3 -o BatchMode=yes"
EXE='C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
A="--user-data-dir=C:\rock5t\tmp\edge-$N --no-first-run --no-default-browser-check --enable-logging --v=1 $X"
# Linkr（键盘与截屏）的 linkr.py 在仓库外，是维护者的工具，不随仓库发布：优先用环境变量 GPUWIN_LINKR 给出路径
# （与 tools/ci/lib/board-exec.ps1 同一个变量），不设时取仓库相邻的 edk2-rock5t\tools\linkr.py。
D=$(cd "$(dirname "$0")" && pwd)
L=${GPUWIN_LINKR:-$D/../../edk2-rock5t/tools/linkr.py}
if [ -z "$L" ] || [ ! -f "$L" ]; then
  echo "r-edge.sh: linkr.py not found at '$L'; set GPUWIN_LINKR to its path" >&2
  exit 2
fi
mkdir -p "$E/a"
(timeout $((H + 120)) ssh $S "$BOARD_HOST" "& C:\rock5t\tmp\x8\x8-run1.ps1 -Name $N -Probe '$EXE' -ProbeArgs '$A' -HardTimeoutSec $H -SettleSec 3" 2>&1 | grep --line-buffered -v '^\*\* ' > "$E/app-$N.txt") &
SSHPID=$!
echo "$N ssh start $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"
# 等 x8-run1 报告计划任务已启动（内核日志很大时，x8-run1 的准备阶段会变长），再等浏览器窗口出现
for i in $(seq 1 60); do grep -q 'task state after start' "$E/app-$N.txt" 2>/dev/null && break; sleep 5; done
echo "$N task started $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"
sleep 30
python "$L" snap "$E/linkr-$N-0.jpg" > /dev/null 2>&1
python "$L" combo ControlLeft KeyL > /dev/null 2>&1
sleep 1
# Linkr 逐字敲键：type 后等字敲完再单按回车
python "$L" type edge://gpu > /dev/null 2>&1
sleep 2
python "$L" key Enter > /dev/null 2>&1
sleep 6
python "$L" snap "$E/linkr-$N-1.jpg" > /dev/null 2>&1
echo "linkr-$N-1 (edge://gpu top) $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"
for k in GL_RENDERER 'feature level'; do
  python "$L" combo ControlLeft KeyF > /dev/null 2>&1
  sleep 1
  python "$L" line "$k" > /dev/null 2>&1
  sleep 2
  python "$L" key Escape > /dev/null 2>&1
  sleep 1
  python "$L" snap "$E/linkr-$N-${k// /_}.jpg" > /dev/null 2>&1
  echo "linkr-$N-${k// /_} $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"
done
timeout 90 ssh $S "$BOARD_HOST" "pwsh -NoProfile -File C:\rock5t\tmp\appsel-procs.ps1 -Name msedge" 2>&1 | grep -v '^\*\* ' > "$E/app-$N-procs.txt"
# 验收：appsel-procs 只认转发 DLL 的名字，真 D3D 用户态驱动（rk3588gpu_umd_arm64.dll）看 umd-mods
timeout 90 ssh $S "$BOARD_HOST" "pwsh -NoProfile -File C:\rock5t\tmp\umd-mods.ps1 -Name msedge" 2>&1 | grep -v '^\*\* ' > "$E/app-$N-umdmods.txt"
wait $SSHPID
echo "$N done $(date +%H:%M:%S)"
