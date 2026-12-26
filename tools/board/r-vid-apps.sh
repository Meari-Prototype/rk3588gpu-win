#!/bin/bash
# tools/board/r-vid-apps.sh：应用验证的电脑侧脚本。把测试页、三份短片与 vid-apps.ps1 复制到开发板的
# C:\rock5t\tmp\vidapps\，逐项经 ssh 运行 "vid-apps.ps1 run <项>"（会话 1 的浏览器或播放器），按时刻拍 Linkr
# 截图，取回每项的输出目录，最后汇总各项的 "APP <项> RESULT pass|fail|info|skip <原因>"（skip：开发板没有装这一项的程序）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（电脑上 bash，在 gpu-win 目录下运行）：
#   bash tools/board/r-vid-apps.sh decode <证据目录>
#   bash tools/board/r-vid-apps.sh encode <证据目录>
#   bash tools/board/r-vid-apps.sh edge-play-h264 chrome-mse-vp9 <证据目录>
#   bash tools/board/r-vid-apps.sh firstframe <证据目录>
#   bash tools/board/r-vid-apps.sh -h
# 参数：最后一个是证据目录，前面是组名（decode、encode、firstframe）或项名（见 vid-apps.ps1 list），可混用。
#   -Gpudiag <板上路径> 可另给（放在证据目录之前），原样交给 vid-apps.ps1 的 -Gpudiag：适配器按硬件 ID
#   （ACPI\RKCP3005\0）找不到驱动包时用它指路。反斜杠按正斜杠传，pwsh 两种都认。
#   --board-host <主机> 给开发板（Windows 一侧）的 ssh 主机名或别名（同样放在证据目录之前），缺省取环境变量
#   RK3588GPU_BOARD_HOST；本脚本不内置主机名，两者都没有时报一行错误、退出码 2。
# 环境变量：CLIPS=<目录> 改短片的来源（三份 MP4 与 MSE 用的两份 WebM，缺省 tmp/VID-TEST-APPS/T4，相对当前目录）。
#
# 各组的项与时长（每项的画面说明以 "vid-apps.ps1 list" 的 picture= 为准）：
#   decode（约 11 分钟）：edge-play-h264、chrome-play-h264、edge-play-h264-nosb、chrome-play-hevc、edge-play-hevc、
#     chrome-play-av1、edge-mse-vp9、chrome-mse-vp9、edge-mse-av1、chrome-mse-av1。
#     播放类窗口约 25 秒：深色页面上 640×360 的视频，静止的灰度渐变上一个 32×32 浅色方块每帧右移 8 像素，
#     10 秒循环。MSE 类窗口约 25 秒：640×360 的视频经 MediaSource 放同一图样的 720p WebM 短片一遍。
#     edge-mse-vp9-rec 与 WebRTC H.264 的三项对照（edge-rtc-h264-nosb、chrome-rtc-h264-nosb、edge-rtc-h264-3p）不在组里，按项名运行。
#   wmp-play-h264 不在任何组里，只能按项名单独运行：播放器的窗口框架与媒体库视图画什么没有查清，按不符合画面
#     规则处理（预约、维护者遮挡 Linkr 画面）；第一次启动的向导由运行器写注册表跳过，结束后恢复。
#   firstframe（约 2 分钟）：只运行 edge-play-h264 与 chrome-play-h264 各一次，运行器打出 PROGRAM-LAUNCH 之后每
#     0.25 秒拍一张 Linkr 截图、共 24 张（linkr-<项>-ff-<序号>.jpg），核实浏览器新窗口的第一帧是不是深色。等
#     PROGRAM-LAUNCH 而不是 CASE-STARTED：后者要等计划任务进入运行，开发板实测晚到约 6 秒（那时第一张已经是第
#     178 帧）。截图是抽样，短于 0.25 秒的一帧可能拍不到。核实为深色之前，decode、encode 两组按不符合画面规则处理。
#   encode（约 6 分钟）：edge-rtc-h264、chrome-rtc-h264、chrome-rtc-vp9、chrome-rtc-av1、chrome-rtc-hevc、
#     edge-rec-h264、edge-rec-screen。WebRTC 类窗口约 30 秒：左边 640×360 的画布（同一图样），右边它的回环
#     副本；录制类约 15～25 秒：640×360 的画布，edge-rec-screen 另由浏览器显示自己的"正在共享"提示条。
# 画面规则（docs/testing/display-safety.md）：所有画面只有同一种图样，没有闪烁、红色、条纹与整屏换色；
# 每项的窗口出现、换页、关闭相隔不少于 2 秒，相邻两项之间桌面停留不少于 3 秒（vid-apps.ps1 停 3 秒，本脚本
# 再等 3 秒）。
# 浏览器与播放器由计划任务直接启动；wmp-play-h264 另有运行器的窗口清单一个控制台窗口（深色、没有文字）。
# 浏览器新窗口的第一帧是否深色还没有核实（firstframe）。
# 本脚本为截图而运行，每项都给 vid-apps.ps1 -NoCover：窗口直接出现在屏上，所以要预约、维护者遮挡 Linkr 画面。
# 不需要截图时用开发板切片 VID-TEST-APPS:apps（运行器缺省在盖板下运行，不预约）。
# 截图：每项在 vid-apps.ps1 打印 "CASE-STARTED" 之后 +12 秒与 +20 秒各拍一张 linkr-<项>-12.jpg、-20.jpg；
# edge-rec-screen 等 vid-apps.ps1 打印 "PAGE-WAITING-KEY"（页面已挂上按键监听，最多等 30 秒）：运行器随即经 CDP
# 发空格键（"KEY-SENT"），本脚本再用 Linkr 按一次作后备（页面只认第一次按键，在按键事件里开始录屏），之后 +4 秒与
# +12 秒各拍一张。不逐字输入文字。
# 本脚本不改开发板设置：开关与驱动由运行者事先设好。ssh 连不上开发板时停止并打印
# "STOP: board not answering after <项>"，不继续下一项。末行 "R-VID-APPS DONE pass=<n> fail=<n> info=<n> skip=<n>"。

usage() {
  cat <<'EOF'
usage: bash tools/board/r-vid-apps.sh <decode|encode|case>... <evidence dir>
  decode     : edge-play-h264 chrome-play-h264 edge-play-h264-nosb chrome-play-hevc edge-play-hevc
               chrome-play-av1 edge-mse-vp9 chrome-mse-vp9 edge-mse-av1 chrome-mse-av1 (about 11 min)
  encode     : edge-rtc-h264 chrome-rtc-h264 chrome-rtc-vp9 chrome-rtc-av1 chrome-rtc-hevc edge-rec-h264
               edge-rec-screen (about 6 min)
  firstframe : edge-play-h264 and chrome-play-h264 once each, 24 Linkr snaps every 0.25 s from
               PROGRAM-LAUNCH, to check that a new browser window is dark from its first frame
               (about 2 min)
  case       : any name printed by "pwsh -File tools/board/vid-apps.ps1 list"; wmp-play-h264 runs only
               when named (its player frame and library view are NOT verified)
  -Gpudiag <path> : gpudiag.ps1 on the board, handed to vid-apps.ps1 as -Gpudiag; without it the
               runner takes the driver package of the GPU device (hardware ID ACPI\RKCP3005\0)
  --board-host <host> : ssh host name or alias of the board; default: environment variable
               RK3588GPU_BOARD_HOST (one of the two is required)
  CLIPS=<dir> overrides the clip folder (default tmp/VID-TEST-APPS/T4).
picture: every page shows one pattern only - a static grey gradient with one 32x32 light square
  moving right (8 px per frame for the 1280x720 clips, 4 px for the 640x360 canvas), on a dark page;
  no flashing, no red, no stripes. Each case opens one window for 15-30 s; the desktop stays at least
  3 s between cases. Every case runs with vid-apps.ps1 -NoCover so that Linkr sees the window.
  NOT verified yet: whether a new browser window is dark from its first frame (run firstframe
  first), and the Windows Media Player frame. Until verified, treat decode, encode and wmp-play-h264
  as not meeting the display rules (book a time, the viewer covers Linkr). Without screenshots use
  the board slice VID-TEST-APPS:apps instead (every case under a static dark cover, no booking).
screenshots: Linkr snaps at CASE-STARTED +12 s and +20 s; edge-rec-screen waits for PAGE-WAITING-KEY
  (at most 30 s; the runner sends Space over CDP), sends one more Space through Linkr as a fallback,
  then snaps at +4 s and +12 s; firstframe starts at PROGRAM-LAUNCH and snaps every 0.25 s.
last line: R-VID-APPS DONE pass=<n> fail=<n> info=<n> skip=<n>
EOF
}

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
  '') usage; exit 2 ;;
esac
if [ $# -lt 2 ]; then usage; exit 2; fi

E="${!#}"
DECODE="edge-play-h264 chrome-play-h264 edge-play-h264-nosb chrome-play-hevc edge-play-hevc chrome-play-av1 edge-mse-vp9 chrome-mse-vp9 edge-mse-av1 chrome-mse-av1"
ENCODE="edge-rtc-h264 chrome-rtc-h264 chrome-rtc-vp9 chrome-rtc-av1 chrome-rtc-hevc edge-rec-h264 edge-rec-screen"
FIRSTFRAME="edge-play-h264 chrome-play-h264"
CASES=""
FF=0
GPUD=""
BOARD_HOST=${RK3588GPU_BOARD_HOST:-}
# -Gpudiag 与 --board-host 各带一个值，按序号走参（for 循环跳不过它的值）。
ARGS=("${@:1:$#-1}")
i=0
while [ "$i" -lt "${#ARGS[@]}" ]; do
  a="${ARGS[$i]}"
  case "$a" in
    decode) CASES="$CASES $DECODE" ;;
    encode) CASES="$CASES $ENCODE" ;;
    firstframe) CASES="$CASES $FIRSTFRAME"; FF=1 ;;
    -Gpudiag)
      i=$((i + 1))
      if [ "$i" -ge "${#ARGS[@]}" ]; then echo "-Gpudiag needs the path of gpudiag.ps1 on the board" >&2; usage; exit 2; fi
      GPUD="${ARGS[$i]}" ;;
    --board-host)
      i=$((i + 1))
      if [ "$i" -ge "${#ARGS[@]}" ]; then echo "--board-host needs the ssh host name or alias of the board" >&2; usage; exit 2; fi
      BOARD_HOST="${ARGS[$i]}" ;;
    -*) echo "unknown option $a" >&2; usage; exit 2 ;;
    *) CASES="$CASES $a" ;;
  esac
  i=$((i + 1))
done
if [ -z "$BOARD_HOST" ]; then echo "r-vid-apps.sh: no board host; pass --board-host <host> or set RK3588GPU_BOARD_HOST" >&2; exit 2; fi
# 板上路径按正斜杠写进 pwsh 的单引号串（反斜杠在 ssh 的双引号里会被吃掉一层）。
GPUSW=""
if [ -n "$GPUD" ]; then GPUSW=" -Gpudiag '$(printf '%s' "$GPUD" | sed 's|\\|/|g')'"; fi

S="-o ConnectTimeout=10 -o ServerAliveInterval=10 -o ServerAliveCountMax=6 -o BatchMode=yes -o LogLevel=ERROR"
# 页面与运行器按本脚本所在的工作树取（tools/board 的上两级是工作树根）；短片按当前目录取。
HERE=$(cd "$(dirname "$0")/../.." && pwd)
L="$HERE/../edk2-rock5t/tools/linkr.py"
CLIPS=${CLIPS:-tmp/VID-TEST-APPS/T4}
B='C:\rock5t\tmp\vidapps'
mkdir -p "$E/a"
: > "$E/a/results.txt"
note() { echo "$*"; echo "$(date +%H:%M:%S) $*" >> "$E/a/r-vid-apps-times.txt"; }
snap() { python -I "$L" snap "$1" > /dev/null 2>&1 || note "linkr snap failed: $1"; }
alive() { timeout 30 ssh $S "$BOARD_HOST" "echo board-ok" 2>/dev/null | grep -q board-ok; }

# 复制：页面、公共脚本、运行器与五份短片。缺的短片只记一行，相应的项由运行器记 info。
alive || { echo "STOP: board not answering before the first case"; exit 3; }
timeout 60 ssh $S "$BOARD_HOST" "New-Item -ItemType Directory -Force '$B' | Out-Null" 2>&1 | grep -v '^\*\* ' > "$E/a/copy.txt"
for f in "$HERE"/mesa/tests/vidapps/*.html "$HERE"/mesa/tests/vidapps/vid-common.js "$HERE"/tools/board/vid-apps.ps1; do
  timeout 120 scp $S "$f" "${BOARD_HOST}:C:/rock5t/tmp/vidapps/$(basename "$f")" >> "$E/a/copy.txt" 2>&1 || note "copy failed: $f"
done
for c in pattern-720p-h264.mp4 pattern-720p-hevc.mp4 pattern-720p-av1.mp4 pattern-720p-vp9.webm pattern-720p-av1.webm; do
  if [ -f "$CLIPS/$c" ]; then
    timeout 120 scp $S "$CLIPS/$c" "${BOARD_HOST}:C:/rock5t/tmp/vidapps/$c" >> "$E/a/copy.txt" 2>&1 || note "copy failed: $CLIPS/$c"
  else
    note "clip missing on this PC: $CLIPS/$c"
  fi
done
note "copied to $B (see $E/a/copy.txt)"

for n in $CASES; do
  O="$E/app-$n.txt"
  note "$n start"
  # 超时放宽到 600 秒：一项最坏约 300 秒（等结果行、能力表、两次 gpudiag state、hmftprobe list）。超时被结束时
  # 远端的 finally 可能不运行，下一项开头由 vid-apps.ps1 注销留下的计划任务。
  (timeout 600 ssh $S "$BOARD_HOST" "pwsh -NoProfile -File $B\\vid-apps.ps1 run $n -NoCover$GPUSW" 2>&1 | grep --line-buffered -v '^\*\* ' > "$O") &
  SP=$!
  # 等计划任务进入运行（前提不满足时运行器不启动程序，直接打印末行）。firstframe 等 PROGRAM-LAUNCH（程序启动之前那一行），
  # 每 0.05 秒查一次，从窗口还没出现就开始拍；其余项等 CASE-STARTED。
  WAITFOR='^CASE-STARTED '
  WSTEP=0.2
  if [ "$FF" = 1 ]; then WAITFOR='^PROGRAM-LAUNCH '; WSTEP=0.05; fi
  for i in $(seq 1 600); do
    grep -q "$WAITFOR" "$O" 2>/dev/null && break
    kill -0 $SP 2>/dev/null || break
    sleep $WSTEP
  done
  if grep -q "$WAITFOR" "$O" 2>/dev/null; then
    note "$n $(grep -a "$WAITFOR" "$O" | head -n 1)"
    if [ "$FF" = 1 ]; then
      # 第一帧：每 0.25 秒在后台起一次截图，共 24 张（约 6 秒），不等前一张拍完。
      FP=""
      for k in $(seq -w 1 24); do
        snap "$E/linkr-$n-ff-$k.jpg" &
        FP="$FP $!"
        sleep 0.25
      done
      for p in $FP; do wait "$p"; done
      note "$n linkr-$n-ff-01..24.jpg"
    elif [ "$n" = edge-rec-screen ]; then
      # 页面写出等按键的一行之后运行器经 CDP 发空格键；这里再用 Linkr 按一次作后备（页面只认第一次）。
      for i in $(seq 1 60); do
        grep -q '^PAGE-WAITING-KEY ' "$O" 2>/dev/null && break
        kill -0 $SP 2>/dev/null || break
        sleep 0.5
      done
      if grep -q '^PAGE-WAITING-KEY ' "$O" 2>/dev/null; then
        note "$n $(grep -a '^PAGE-WAITING-KEY ' "$O" | head -n 1)"
      else
        note "$n no PAGE-WAITING-KEY within 30 s; Space sent anyway"
      fi
      python -I "$L" key Space > /dev/null 2>&1 || note "linkr key Space failed"
      note "$n key Space"
      sleep 4
      snap "$E/linkr-$n-12.jpg"; note "$n linkr-$n-12.jpg"
      sleep 8
      snap "$E/linkr-$n-20.jpg"; note "$n linkr-$n-20.jpg"
    else
      sleep 12
      snap "$E/linkr-$n-12.jpg"; note "$n linkr-$n-12.jpg"
      sleep 8
      snap "$E/linkr-$n-20.jpg"; note "$n linkr-$n-20.jpg"
    fi
  fi
  wait $SP
  R=$(grep -a "^APP $n RESULT " "$O" | tail -n 1 | tr -d '\r')
  if [ -z "$R" ]; then
    if ! alive; then echo "STOP: board not answering after $n"; exit 3; fi
    R="APP $n RESULT fail no APP line from vid-apps.ps1 (see $O)"
  fi
  # 取回输出目录（运行器打印 "out dir: <路径>; …"）。
  D=$(grep -a '^out dir: ' "$O" | head -n 1 | sed 's/^out dir: \([^;]*\);.*/\1/' | tr -d '\r')
  if [ -n "$D" ]; then
    timeout 120 scp -r $S "${BOARD_HOST}:${D//\\//}" "$E/" > /dev/null 2>&1 || note "fetch failed: $D"
  fi
  echo "$R" >> "$E/a/results.txt"
  note "$R"
  sleep 3
done

echo "=== results"
P=0; F=0; I=0; K=0
while IFS= read -r l; do
  echo "$l"
  case "$l" in
    *" RESULT pass"*) P=$((P + 1)) ;;
    *" RESULT fail"*) F=$((F + 1)) ;;
    *" RESULT info"*) I=$((I + 1)) ;;
    *" RESULT skip"*) K=$((K + 1)) ;;
  esac
done < <(grep -a '^APP ' "$E/a/results.txt" 2>/dev/null)
echo "R-VID-APPS DONE pass=$P fail=$F info=$I skip=$K"
