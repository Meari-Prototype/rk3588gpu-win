#!/usr/bin/env bash
# 在电脑上重启开发板并等它回到 Windows。
# 开机时刻与板上当前时刻取 FILETIME（UTC，100 ns 单位）：与系统语言、日期格式、小时位数无关，
# 也不用在 ssh 命令里嵌套引号（嵌套引号经板上 PowerShell 会被拆掉，查询报错，结果为空）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（两次调用，重启与等待分开）：
#   tools/board/reboot-wait.sh [--board-host <主机>] [--linux-host <主机>] <子命令> [参数]
#   开发板的 ssh 主机名或别名不内置：--board-host 给 Windows 一侧，缺省取环境变量 RK3588GPU_BOARD_HOST，两者都没有时
#   报 ERROR、退出码 3；--linux-host 给同一块板的 Armbian 一侧，缺省取环境变量 RK3588GPU_BOARD_LINUX_HOST，没有时
#   wait 不探测 Armbian。子命令：
#   tools/board/reboot-wait.sh reboot        记下当前开机时刻与发出时刻，按 rock5t-boot 设 BootNext 并重启；SD 卡上的
#                                            测试系统（tools/board/sdwin，没有 rock5t-boot.ps1）改用 fwboot.ps1 sd-next
#   tools/board/reboot-wait.sh wait [秒]      等到本次开机、会话 1 已登录且 GPU 与显示驱动问题码 0 为止，缺省最多 600 秒
#   tools/board/reboot-wait.sh now           只打印当前开机时刻
#   tools/board/reboot-wait.sh mark          只记下当前开机时刻与发出时刻，不重启。之后开发板不应答时用 wait 等它：
#                                            开机时刻晚于记录的发出时刻说明开发板自己重启过（蓝屏或掉电）
# 退出码：0 本次开机、会话 1 已登录且 GPU/显示驱动问题码 0；1 超时；2 进了 Armbian；3 连不上、参数或记录文件不对；
#         4 重启命令没有确认发出（rock5t-boot.ps1 或 SD 卡系统上 fwboot.ps1 的回答里没有 BootNext 行）；130 被 INT、TERM、
#         HUP 结束。
#
# wait 返回 0 只有一种结局：读到的开机时刻晚于记录里的发出时刻、会话 1 已登录，且 GPU（ACPI\RKCP3005\0）与在场显示驱动
# 问题码为 0（只计算形态没有显示类设备时 disp=none 放行）。其余结局都在最后一行写
# TIMEOUT、ARMBIAN UP、ERROR、REBOOT NOT CONFIRMED、INTERRUPTED 之一，退出码非 0。
set -u

# 单次查询的总时限（秒）。ssh 的四个选项最坏用掉 5 + 5×3 = 20 秒（开发板手册第 3 节），板上 pwsh 启动与两次
# CIM 查询另需数秒，取 30 秒。关机与开机过程中 sshd 已接受连接而板上 pwsh 迟迟不返回时，由外面的 timeout 结束
# 这一次查询，wait 因此最多比 max 多用一次查询（与一次至多 15 秒的 Armbian 探测）的时间。
QUERY_SEC="${GPUWIN_RW_QUERY_TIMEOUT:-30}"
# 两轮查询之间的间隔（秒）；缺省 2 秒，与 ConnectTimeout=3 配合在 2 秒级发现开机完成。
POLL_SEC="${GPUWIN_RW_POLL:-2}"
# 单次 ssh 建连超时（秒）。
CONNECT_SEC="${GPUWIN_RW_CONNECT_TIMEOUT:-3}"
# 查 Armbian 的那一次 ssh 的总时限（秒）。
PROBE_SEC="${GPUWIN_RW_PROBE_TIMEOUT:-15}"
# 会话 1 已登录后等待 GPU 与显示驱动问题码归 0 的上限（秒）；0 表示跟随 wait 总时限。
DRV_WAIT_SEC="${GPUWIN_RW_DRV_TIMEOUT:-30}"
# 设为 1 时跳过 GPU/显示驱动问题码核对（如整机卸载后尚未装回驱动的重启）。
SKIP_DRV="${GPUWIN_RW_SKIP_DRV:-0}"
# 以上 GPUWIN_RW_* 与 GPUWIN_RW_STUB 可供单测设置。GPUWIN_RW_STUB 给出一个文件，本脚本在执行子命令之前载入它，
# 由它重新定义 sleep 与 rw_clock（虚拟时钟，见 tools/test/samples/crit/fake-clock.sh）。不设时用缺省值、真实的
# 时钟与 sleep。
# ssh 选项（ConnectTimeout 缩到 3 秒以加快开机轮询；LogLevel=ERROR 去掉主机密钥告警一类的杂行）。
SSH_OPT=(-o "ConnectTimeout=${CONNECT_SEC}" -o ServerAliveInterval=5 -o ServerAliveCountMax=3 -o BatchMode=yes -o LogLevel=ERROR)
BOARD=${RK3588GPU_BOARD_HOST:-}
LINUX_BOARD=${RK3588GPU_BOARD_LINUX_HOST:-}
while :; do
  case "${1:-}" in
    --board-host) BOARD=${2:-}; shift 2 || shift $# ;;
    --linux-host) LINUX_BOARD=${2:-}; shift 2 || shift $# ;;
    *) break ;;
  esac
done
# 板上一条命令同时取开机时刻、板上当前时刻、会话 1 是否已登录，以及 GPU（ACPI\RKCP3005\0）与在场显示类设备的问题码，
# 输出固定的一行。经 -EncodedCommand 传（UTF-16LE 的 Base64）：命令里没有引号与空格，ssh 命令行不需要转义。
# 会话 1 的判法与 board-agent.ps1 的 Get-ConsoleUser 相同，只看有没有控制台用户，不输出用户名。
# 除 GPU 之外被显式停用（问题码 22）的显示类设备不拦启动；只计算形态下没有显示类设备时 disp=none。
BOARD_CMD='$b=(Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToFileTimeUtc(); $n=(Get-Date).ToFileTimeUtc(); $u=""; try { $u=(Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10).UserName } catch {}; $g="unknown"; $d="unknown"; try { $e=@(Get-CimInstance -ClassName Win32_PnPEntity -Filter "PNPClass='\''Display'\'' OR DeviceID='\''ACPI\\RKCP3005\\0'\''" -OperationTimeoutSec 10); $go=$e | Where-Object { $_.DeviceID -ieq "ACPI\RKCP3005\0" } | Select-Object -First 1; $g=if (-not $go) { "absent" } elseif ($null -ne $go.ConfigManagerErrorCode) { [int]$go.ConfigManagerErrorCode } else { "unknown" }; $da=@($e | Where-Object { $_.PNPClass -ieq "Display" }); if ($da.Count -eq 0) { $d="none" } else { $bad=@($da | Where-Object { $x=$_.ConfigManagerErrorCode; if ($null -eq $x) { $true } else { $xi=[int]$x; ($xi -ne 0) -and (-not ($xi -eq 22 -and $_.DeviceID -ine "ACPI\RKCP3005\0")) } }); $d=if ($bad.Count -eq 0) { 0 } elseif ($null -ne $bad[0].ConfigManagerErrorCode) { [int]$bad[0].ConfigManagerErrorCode } else { "unknown" } } } catch {}; "RWQ boot=$b now=$n console=" + $(if ($u) { 1 } else { 0 }) + " gpu=$g disp=$d"'
QUERY_NOISE='^\*\*|post-quantum|store now|upgraded|^#< CLIXML|^<Objs'

# 记录文件的位置：主工作树的 tmp 下。主工作树由 git 的公共目录求出，在槽位里运行时同样指向主工作树；
# 不放在 ${TMPDIR:-/tmp}：reboot 与 wait 常在不同的 shell 里运行，那份记录随调用者的环境变化。
# GPUWIN_REBOOT_STATE 可另给（单测用）。
record_path() {
  if [ -n "${GPUWIN_REBOOT_STATE:-}" ]; then printf '%s' "$GPUWIN_REBOOT_STATE"; return 0; fi
  local root common
  root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd) || return 1
  common=$(git -C "$root" rev-parse --path-format=absolute --git-common-dir 2>/dev/null) || return 1
  [ -n "$common" ] || return 1
  printf '%s/tmp/rock5t-lastboot' "$(dirname "$common")"
}

# FILETIME 转成电脑本地时刻
ft_hms() {
  date -d "@$(( $1 / 10000000 - 11644473600 ))" +%H:%M:%S
}

# 一次查询，结果放进 RW_BOOT、RW_NOW、RW_CONSOLE、RW_GPU、RW_DISP。读不出时返回 1，读到的原文（前 80 个字符）放进 RW_RAW。
# 只有唯一一行、且完全符合 RWQ 格式时才算读出：输出里混进别的行（clixml 进度块、告警、别的数字）时按读不出处理，
# 不把其中的数字当开机时刻。查询命令的编码只算一次（RW_ENC）；逐行筛选用 bash 内建：Windows 上 Git Bash 每起一个
# 外部进程要几十到几百毫秒，wait 每轮都要查一次。
RW_ENC=''
rw_query() {
  local out l kept=0 line=''
  if [ -z "$RW_ENC" ]; then
    RW_ENC=$(printf '%s' "$BOARD_CMD" | iconv -f UTF-8 -t UTF-16LE | base64 -w 0) || { RW_ENC=''; RW_RAW='cannot encode the board query'; return 1; }
  fi
  out=$(timeout "$QUERY_SEC" ssh "${SSH_OPT[@]}" "$BOARD" "pwsh -NoProfile -EncodedCommand $RW_ENC" 2>&1)
  out=${out//$'\r'/}
  # 去掉杂行（QUERY_NOISE）与空白行，数剩下几行
  while IFS= read -r l; do
    [[ $l =~ $QUERY_NOISE || $l =~ ^[[:space:]]*$ ]] && continue
    kept=$((kept + 1)); line=$l
  done <<< "$out"
  if [ "$kept" -eq 1 ] && [[ $line =~ ^RWQ\ boot=([0-9]+)\ now=([0-9]+)\ console=([01])\ gpu=([0-9]+|absent|unknown)\ disp=([0-9]+|none|unknown)$ ]]; then
    RW_BOOT=${BASH_REMATCH[1]}; RW_NOW=${BASH_REMATCH[2]}; RW_CONSOLE=${BASH_REMATCH[3]}
    RW_GPU=${BASH_REMATCH[4]}; RW_DISP=${BASH_REMATCH[5]}
    return 0
  fi
  RW_RAW=$(printf '%s' "$out" | tr '\n' ' ' | cut -c1-80)
  return 1
}

# SD 卡上的测试系统（tools/board/sdwin，只插 SD 卡时就是它）没有 rock5t-boot.ps1。rock5t-boot.ps1 的回答里没有
# BootNext 行时再问一次：系统盘在 SD 卡上、板上又没有 rock5t-boot.ps1 时，用 fwboot.ps1 sd-next 把一次性的 BootNext
# 设成 SD 卡的启动项，再 shutdown /r /t 5（留 5 秒把回答传回来）。不是这种系统时只答一行 SDWIN no，什么也不做，所以
# rock5t-boot.ps1 已经发出重启、只是回答丢了的情形不会再重启一次。经 -EncodedCommand 传，命令里的引号不经 ssh 拆。
read -r -d '' SD_CMD <<'PS'
$ErrorActionPreference = 'Stop'; $ProgressPreference = 'SilentlyContinue'
try {
  if (Test-Path -LiteralPath 'C:\rock5t\tools\rock5t-boot.ps1') { 'SDWIN no: C:\rock5t\tools\rock5t-boot.ps1 is on this system'; exit 0 }
  $fw = 'C:\rock5t\sdwin\fwboot.ps1'
  $bus = [string](Get-Partition -DriveLetter $env:SystemDrive.Substring(0, 1) | Get-Disk).BusType
  if ($bus -ne 'SD') { "SDWIN no: the system disk is on $bus, not on the SD card"; exit 0 }
  if (-not (Test-Path -LiteralPath $fw)) { "SDWIN FAIL: the system disk is on the SD card but $fw is missing"; exit 1 }
  'SDWIN yes: the system disk is on the SD card and there is no rock5t-boot.ps1'
  $o = @(& pwsh -NoProfile -File $fw -Mode sd-next 2>&1 | ForEach-Object { [string]$_ })
  $o
  $m = [regex]::Match(($o -join "`n"), '(?m)^OK sd-next BootNext (Boot[0-9A-F]{4})')
  if (-not $m.Success) { 'SDWIN FAIL: fwboot.ps1 -Mode sd-next did not set BootNext'; exit 1 }
  & shutdown.exe /r /t 5
  if ($LASTEXITCODE) { "SDWIN FAIL: shutdown /r /t 5 exit $LASTEXITCODE"; exit 1 }
  'BootNext: ' + $m.Groups[1].Value + ' (SD card system, fwboot.ps1 -Mode sd-next)'
  'Reboot: shutdown /r /t 5'
} catch { 'SDWIN FAIL: ' + $_.Exception.Message; exit 1 }
PS

# rw_clock：电脑本地时刻（秒）放进 RW_SEC，wait 的时限与 t+<秒> 按它算。printf 的 %(%s)T 是 bash 内建，不起 date。
# 与 sleep 一起由 GPUWIN_RW_STUB 换成虚拟时钟时，wait 走过的秒数只取决于轮数，与查询本身用了多久无关。
rw_clock() { printf -v RW_SEC '%(%s)T' -1; }

# wait 的当前状态与起点，写在 TIMEOUT、INTERRUPTED 的原因里
WAIT_START=0
WAIT_LAST='no query done'
wait_interrupted() {
  trap - INT TERM HUP
  rw_clock
  echo "INTERRUPTED after $(( RW_SEC - WAIT_START ))s: ${WAIT_LAST}"
  exit 130
}

write_record() {
  local rec
  rec=$(record_path) || { echo "ERROR: cannot find the main work tree for the boot record; set GPUWIN_REBOOT_STATE"; return 1; }
  mkdir -p "$(dirname "$rec")" || { echo "ERROR: cannot create the directory of the boot record $rec"; return 1; }
  printf '%s %s %s\n' "$1" "$2" "$3" > "$rec" || { echo "ERROR: cannot write the boot record $rec"; return 1; }
  return 0
}

if [ -n "${GPUWIN_RW_STUB:-}" ]; then
  . "$GPUWIN_RW_STUB" || { echo "ERROR: cannot load GPUWIN_RW_STUB=$GPUWIN_RW_STUB"; exit 3; }
fi

case "${1:-}" in
  now|mark|reboot|wait)
    [ -n "$BOARD" ] || { echo "ERROR: no board host; pass --board-host <host> or set RK3588GPU_BOARD_HOST"; exit 3; }
    ;;
esac

case "${1:-}" in
  now)
    rw_query || { echo "ERROR: windows not reachable"; exit 3; }
    echo "boot $(ft_hms "$RW_BOOT") (filetime $RW_BOOT)"
    ;;
  mark)
    rw_query || { echo "ERROR: windows not reachable; nothing marked"; exit 3; }
    write_record "$RW_BOOT" "$RW_NOW" mark || exit 3
    echo "boot $(ft_hms "$RW_BOOT") marked (filetime $RW_BOOT)"
    ;;
  reboot)
    rw_query || { echo "ERROR: windows not reachable before reboot; nothing done"; exit 3; }
    write_record "$RW_BOOT" "$RW_NOW" reboot || exit 3
    echo "previous boot $(ft_hms "$RW_BOOT"); reboot issued at $(ft_hms "$RW_NOW")"
    out=$(timeout 90 ssh "${SSH_OPT[@]}" "$BOARD" 'pwsh -NoProfile -File C:\rock5t\tools\rock5t-boot.ps1 -Target windows' 2>&1)
    rc=$?
    out=${out//$'\r'/}
    last=$(printf '%s\n' "$out" | sed '/^[[:space:]]*$/d' | tail -n 1)
    printf '%s\n' "$out" | sed '/^[[:space:]]*$/d' | tail -n 3
    # 只认 BootNext 行：ssh 连不上、rock5t-boot.ps1 出错或 90 秒超时时都得不到这一行，重启命令没有确认发出。
    if printf '%s\n' "$out" | grep -a -q '^BootNext:'; then
      exit 0
    fi
    sd_out=''
    sd_rc=0
    if sd_enc=$(printf '%s' "$SD_CMD" | iconv -f UTF-8 -t UTF-16LE | base64 -w 0); then
      sd_out=$(timeout 90 ssh "${SSH_OPT[@]}" "$BOARD" "pwsh -NoProfile -EncodedCommand $sd_enc" 2>&1)
      sd_rc=$?
      sd_out=${sd_out//$'\r'/}
    fi
    if printf '%s\n' "$sd_out" | grep -a -q -E '^SDWIN (yes|FAIL)'; then
      printf '%s\n' "$sd_out" | sed '/^[[:space:]]*$/d' | tail -n 4
      if printf '%s\n' "$sd_out" | grep -a -q '^BootNext:'; then
        exit 0
      fi
      sd_last=$(printf '%s\n' "$sd_out" | sed '/^[[:space:]]*$/d' | tail -n 1)
      echo "REBOOT NOT CONFIRMED: no 'BootNext:' line in the answer of fwboot.ps1 sd-next on the SD card system (ssh exit $sd_rc, last line: '${sd_last}')"
      exit 4
    fi
    echo "REBOOT NOT CONFIRMED: no 'BootNext:' line in the answer of rock5t-boot.ps1 (ssh exit $rc, last line: '${last}')"
    exit 4
    ;;
  wait)
    max="${2:-600}"
    case "$max" in
      ''|*[!0-9]*) echo "ERROR: the time limit '$max' is not a positive number of seconds"; exit 3 ;;
    esac
    [ "$max" -gt 0 ] || { echo "ERROR: the time limit must be greater than 0"; exit 3; }
    rec=$(record_path) || { echo "ERROR: cannot find the main work tree for the boot record; set GPUWIN_REBOOT_STATE"; exit 3; }
    [ -f "$rec" ] || { echo "ERROR: no boot record at $rec; run 'reboot' or 'mark' first"; exit 3; }
    rec_line=$(cat "$rec" 2>/dev/null)
    # 旧版的记录文件只有一个开机时刻，损坏时是任意内容：都不是这三种形态，不能拿来比较，否则第一次查询就按
    # “开机时刻不等于记录”误判成已开机。
    if ! [[ $rec_line =~ ^([0-9]+)\ ([0-9]+)\ (reboot|mark)$ ]]; then
      echo "ERROR: the boot record $rec is not '<boot time> <issued time> reboot|mark' (old format or damaged): '$(printf '%s' "$rec_line" | cut -c1-80)'"
      exit 3
    fi
    issued=${BASH_REMATCH[2]}
    case "$DRV_WAIT_SEC" in
      ''|*[!0-9]*) echo "ERROR: GPUWIN_RW_DRV_TIMEOUT '$DRV_WAIT_SEC' is not a non-negative number of seconds"; exit 3 ;;
    esac
    rw_clock
    WAIT_START=$RW_SEC
    WAIT_LAST='no query done'
    drv_since=''
    trap wait_interrupted INT TERM HUP
    n=0
    while :; do
      rw_clock
      el=$(( RW_SEC - WAIT_START ))
      # 时限在每轮查询之前判：一次查询最多用掉 QUERY_SEC，wait 因此不会超过 max 加一轮的时间。
      if [ "$el" -ge "$max" ]; then
        echo "TIMEOUT after ${el}s: ${WAIT_LAST}"
        exit 1
      fi
      sleep "$POLL_SEC"
      n=$((n + 1))
      if rw_query; then
        rw_clock
        el=$(( RW_SEC - WAIT_START ))
        hms=$(ft_hms "$RW_BOOT")
        if [ "$RW_BOOT" -le "$issued" ]; then
          WAIT_LAST="still on the old boot $hms"
          echo "t+${el}s: windows still on the old boot (boot $hms)"
        elif [ "$RW_CONSOLE" = 0 ]; then
          # Windows 的 sshd 先于自动登录可用：会话 1 还没有用户时不能算开机完成，调用方随即要在会话 1 运行程序。
          WAIT_LAST="up since boot $hms but session 1 not logged in"
          echo "t+${el}s: windows up (boot $hms), session 1 not logged in yet"
        elif [ "$SKIP_DRV" != 1 ] && { [ "$RW_GPU" != 0 ] || { [ "$RW_DISP" != 0 ] && [ "$RW_DISP" != none ]; }; }; then
          # 会话 1 已登录后核对 GPU（ACPI\RKCP3005\0）与在场显示驱动问题码 0；持续非 0 超过 DRV_WAIT_SEC 即判超时。
          [ -n "$drv_since" ] || drv_since=$RW_SEC
          WAIT_LAST="up since boot $hms, session 1 logged in, GPU/display driver not ready (gpu=$RW_GPU disp=$RW_DISP)"
          echo "t+${el}s: windows up (boot $hms), session 1 logged in, GPU/display driver not ready (gpu=$RW_GPU disp=$RW_DISP)"
          if [ "$DRV_WAIT_SEC" -gt 0 ] && [ $(( RW_SEC - drv_since )) -ge "$DRV_WAIT_SEC" ]; then
            echo "TIMEOUT after ${el}s: ${WAIT_LAST}"
            exit 1
          fi
        else
          echo "WINDOWS UP: boot $hms (waited ${el}s); session 1 logged in; gpu=$RW_GPU disp=$RW_DISP"
          exit 0
        fi
      else
        rw_clock
        el=$(( RW_SEC - WAIT_START ))
        WAIT_LAST='windows down'
        # 每三次查一下 Armbian：蓝屏或普通重启后固件缺省进 Armbian。这是 ssh 里的一条短命令，不用 pwsh；
        # 输出一律丢掉，它只是“能否连上”的问与答，不能混进本脚本的行。没有 Armbian 一侧的主机名时不查。
        if [ -n "$LINUX_BOARD" ] && [ $((n % 3)) -eq 0 ] && timeout "$PROBE_SEC" ssh "${SSH_OPT[@]}" "$LINUX_BOARD" true > /dev/null 2>&1; then
          echo "ARMBIAN UP (waited ${el}s): run 'ssh $LINUX_BOARD rock5t-boot windows', then 'reboot-wait.sh wait' again"
          exit 2
        fi
        if [ -n "$RW_RAW" ]; then
          echo "t+${el}s: windows down (read '${RW_RAW}')"
        else
          echo "t+${el}s: windows down"
        fi
      fi
    done
    ;;
  *)
    echo "usage: reboot-wait.sh [--board-host <host>] [--linux-host <host>] reboot | wait [max_s] | now | mark"
    exit 3
    ;;
esac
