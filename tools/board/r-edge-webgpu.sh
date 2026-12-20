#!/bin/bash
# tools/board/r-edge-webgpu.sh：会话 1 起 Edge 打开 webgpu-compat.html，Linkr 截图一张，从 Edge 的
# --enable-logging 日志取结果行 "WEBGPU-COMPAT RESULT pass|fail adapter=... mode=... triangle=... reason=..."。
# 做法照 tools/board/r-edge.sh：x8-run1 经一次性计划任务起 Edge（硬超时到点杀进程），等窗口出现后
# 用 Linkr 拍一张截图；页面在仓库的 mesa/tests/webgl/webgpu-compat.html，先复制到开发板的
# C:\rock5t\apps\d3d11\webgpu-compat.html，再用 file:// 地址打开。
# 页面只画一帧静止的三角形，不更新（只画固定图样，不闪烁；规则见 docs/testing/display-safety.md），结果行由页面 console.log 写。
# Edge 版本低于 146 时兼容模式尚未提供，脚本把结论改记 info 并写版本号（依据：docs/d3d11/validation/samples-apps/testing.md
# 的 Edge 一节，Chrome 146 起提供 featureLevel: 'compatibility'）。
# 第三个参数写 d3d12 时改开 webgpu-d3d12.html：页面经 Dawn 的 D3D12 后端请求适配器，取结果行
# "WEBGPU-D3D12 RESULT pass|fail adapter=... pixel=... sum=... reason=..."。Edge 的参数另加
# --enable-unsafe-webgpu 与 --enable-webgpu-developer-features。本驱动的 D3D12 缺省打开；脚本仍建文件开关、
# 设环境变量，用来对照沙箱里的 GPU 进程看不看得到环境变量：
# - 文件开关 C:\rock5t\rk_d3d12_on.txt：运行前没有时建（内容是本次运行的标记串），并给 BUILTIN\Users
#   与 ALL APPLICATION PACKAGES 显式授读；Edge 结束后删掉。脚本被中断或出错退出时由 trap 删掉。只删
#   内容等于本次标记串的文件，运行前已有的不动。建立、授权、icacls 与删除的结果都存进 d3d12-on-file.txt。
#   文件开关不经环境变量，用来对照沙箱里的 GPU 进程看不看得到环境变量
#   （docs/d3d12/system-layers/webgpu/platform.md）。文件存在期间开发板上所有调用 D3D12CreateDevice
#   的进程都会用本驱动。
# - 环境变量：x8-run1 给 Edge 设 RK_D3D12=1 与 RK_D3D12_LEVEL=11_0（等级上限）。驱动日志的放行行固定写
#   "d3d12 on: default"，不能据此判断该进程看没看到环境变量。
# 第四个参数写 nosandbox 时再加 --disable-gpu-sandbox，用于对照；写 thirdparty 时保留 GPU 沙箱、只加
# --allow-third-party-modules：Chromium 的沙箱进程在降权时打开"只装载微软签名映像"的缓解策略，这个开关
# 只撤掉这一项（docs/d3d12/system-layers/webgpu/platform.md）。结束后取回本次新出现的
# C:\rock5t\tmp\d3d12umd-*.log，并打印其中的 OpenAdapter12: 行。
# d3d12 模式另取两项读数：Edge 运行中各 gpu-process 进程的命令行带没带 --allow-third-party-modules 与
# --disable-gpu-sandbox（gpu-process.txt）；Edge 结束后，本次运行时段内代码完整性日志的 3033、3089 事件与
# 缓解日志里 msedge.exe 的事件（ci-events.txt），并打印 msedge.exe 被拒装载本驱动文件的次数。
# 用法（PC 上 bash，从任意目录）：r-edge-webgpu.sh [--board-host <主机>] <名字> <证据目录> [d3d12 [nosandbox|thirdparty]]
# 例（webgpu-case 换成本轮目录名；别写尖括号占位符，bash 会当重定向）：
#     r-edge-webgpu.sh webgpu-compat logs/board/webgpu-case
#     r-edge-webgpu.sh webgpu-d3d12 logs/board/webgpu-case d3d12
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D12-LAYR-WGPU
# 开发板（Windows 一侧）的 ssh 主机名或别名不内置：头两个参数写 --board-host <主机> 时用它，否则取环境变量
# RK3588GPU_BOARD_HOST；两者都没有时报一行错误、退出码 2。
BOARD_HOST=${RK3588GPU_BOARD_HOST:-}
if [ "${1:-}" = --board-host ]; then BOARD_HOST=${2:-}; shift 2 || shift $#; fi
if [ -z "$BOARD_HOST" ]; then
  echo "r-edge-webgpu.sh: no board host; pass --board-host <host> first or set RK3588GPU_BOARD_HOST" >&2
  exit 2
fi
N=$1
E=$2
MODE=$3
NS=$4
if [ -z "$N" ] || [ -z "$E" ]; then
  echo "usage: r-edge-webgpu.sh <name> <evidence dir>" >&2
  exit 2
fi
if { [ -n "$MODE" ] && [ "$MODE" != "d3d12" ]; } || { [ -n "$NS" ] && [ "$NS" != "nosandbox" ] && [ "$NS" != "thirdparty" ]; }; then
  echo "usage: r-edge-webgpu.sh <name> <evidence dir> [d3d12 [nosandbox|thirdparty]]" >&2
  exit 2
fi
H=150
S="-o ConnectTimeout=5 -o ServerAliveInterval=5 -o ServerAliveCountMax=3 -o BatchMode=yes"
EXE='C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
# 页面按脚本所在的工作树取（tools/board 的上两级是工作树根），不写死主仓库路径。
HERE=$(cd "$(dirname "$0")/../.." && pwd)
# 两种模式的差别集中在页面文件、开发板目录与 Edge 的参数。兼容页的参数与刚才的写法保持原样。
AB="--user-data-dir=C:\rock5t\tmp\edge-$N --no-first-run --no-default-browser-check --enable-logging --v=1 --log-file=C:\rock5t\tmp\edge-$N\chrome_debug.log"
if [ "$MODE" = "d3d12" ]; then
  TAG=WEBGPU-D3D12
  PAGE_FILE=webgpu-d3d12.html
  BOARD_SUB=d3d12
  EXTRA=""
  if [ "$NS" = "nosandbox" ]; then EXTRA=" --disable-gpu-sandbox"; fi
  if [ "$NS" = "thirdparty" ]; then EXTRA=" --allow-third-party-modules"; fi
  A="$AB --enable-unsafe-webgpu --enable-webgpu-developer-features$EXTRA file:///C:/rock5t/apps/d3d12/webgpu-d3d12.html"
  # 开头的空格是分隔符：这一串在下面直接拼在 -ProbeArgs 的收尾引号之后。
  # -SetEnv 的值不加引号：带引号时 PowerShell 把逗号列表当成一个元素，cmd 的 set 只设 RK_D3D12
  # 一个变量（值为 1,RK_D3D12_LEVEL=11_0）；不加引号的逗号列表才拆成两个元素，对应 x8-run1.ps1 的 [string[]]$SetEnv。
  S1ENV=" -SetEnv RK_D3D12=1,RK_D3D12_LEVEL=11_0"
else
  TAG=WEBGPU-COMPAT
  PAGE_FILE=webgpu-compat.html
  BOARD_SUB=d3d11
  A="$AB file:///C:/rock5t/apps/d3d11/webgpu-compat.html"
  S1ENV=""
fi
PAGE="$HERE/mesa/tests/webgl/$PAGE_FILE"

# d3d12 模式的文件开关。文件存在期间开发板上所有调用 D3D12CreateDevice 的进程都用本驱动，
# 所以脚本以任何方式结束（正常、出错、Ctrl+C、kill）都要删掉本次建的那一份。标记串每次运行不同，
# 删除前在远端核对文件内容恰为它：运行前已有的文件、别的运行建的文件都不会被删。
ONFILE_PATH='C:\rock5t\rk_d3d12_on.txt'
ONFILE_MARK="created by r-edge-webgpu.sh $(date +%Y%m%d-%H%M%S)-$$-$RANDOM"
ONFILE_ARMED=0
onfile_cleanup() {
  [ "$ONFILE_ARMED" = 1 ] || return 0
  ONFILE_ARMED=0
  # 结果行写进证据并打印：removed、gone（已不在）、kept（内容不是本次标记，不删）、remove-failed。
  timeout 90 ssh $S "$BOARD_HOST" "\$p = '$ONFILE_PATH'; if (-not (Test-Path -LiteralPath \$p)) { 'D3D12-ONFILE gone' } elseif ((Get-Content -LiteralPath \$p -Raw) -ceq '$ONFILE_MARK') { Remove-Item -LiteralPath \$p -Force; if (Test-Path -LiteralPath \$p) { 'D3D12-ONFILE remove-failed' } else { 'D3D12-ONFILE removed' } } else { 'D3D12-ONFILE kept: content is not the marker of this run' }" 2>&1 | grep -v '^\*\* ' | tr -d '\r' >> "$E/d3d12-on-file.txt"
  local r
  r=$(grep -E '^D3D12-ONFILE (gone|removed|remove-failed|kept)' "$E/d3d12-on-file.txt" | tail -1 | sed 's/^D3D12-ONFILE //')
  echo "D3D12 NOTE switch file $ONFILE_PATH cleanup: ${r:-unknown (no result line from the board)}"
}
# Linkr（键盘与截屏）的 linkr.py 在仓库外，是维护者的工具，不随仓库发布：优先用环境变量 GPUWIN_LINKR 给出路径
# （与 tools/ci/lib/board-exec.ps1 同一个变量），不设时取仓库相邻的 edk2-rock5t\tools\linkr.py。
D=$(cd "$(dirname "$0")" && pwd)
L=${GPUWIN_LINKR:-$D/../../edk2-rock5t/tools/linkr.py}
if [ -z "$L" ] || [ ! -f "$L" ]; then
  echo "r-edge-webgpu.sh: linkr.py not found at '$L'; set GPUWIN_LINKR to its path" >&2
  exit 2
fi
mkdir -p "$E/a"
echo "$N start $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"

# 页面复制到开发板（目录不存在时先建）。复制失败时脚本继续，结果行会写 fail 并带原因。
timeout 90 ssh $S "$BOARD_HOST" "New-Item -ItemType Directory -Force 'C:\rock5t\apps\\$BOARD_SUB' | Out-Null" 2>&1 | grep -v '^\*\* ' > "$E/page-copy.txt"
timeout 90 scp $S "$PAGE" "${BOARD_HOST}:C:/rock5t/apps/$BOARD_SUB/$PAGE_FILE" 2>&1 | grep -v '^\*\* ' >> "$E/page-copy.txt"

# d3d12 模式先记下开发板上已有的用户态驱动日志名，运行后据此找出本次新出现的文件。
if [ "$MODE" = "d3d12" ]; then
  timeout 90 ssh $S "$BOARD_HOST" "Get-ChildItem 'C:\rock5t\tmp\d3d12umd-*.log' -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name" 2>&1 | grep -v '^\*\* ' | tr -d '\r' | grep -E '^d3d12umd-' | sort > "$E/d3d12umd-before.txt"
  # 文件开关。先装好清理再建文件：建文件的 ssh 返回之前被中断时，远端可能已经建成。
  # 清理只删内容恰为本次标记串的文件，因此"已装清理、实际没建"或"运行前已有"都不会误删。
  ONFILE_ARMED=1
  trap 'onfile_cleanup' EXIT
  trap 'exit 130' INT
  trap 'exit 143' TERM
  # 运行前没有时建文件并写入标记串，再给 BUILTIN\Users（S-1-5-32-545，受限令牌的限制组里有它）
  # 与 ALL APPLICATION PACKAGES（S-1-15-2-1，AppContainer）显式授读；运行前已有的不动、不改授权。
  # 结果行带 D3D12-ONFILE 前缀，判定按前缀取，不受 ssh 警告行的影响；其后是 icacls 的输出。
  timeout 90 ssh $S "$BOARD_HOST" "\$p = '$ONFILE_PATH'; if (Test-Path -LiteralPath \$p) { 'D3D12-ONFILE exists' } else { Set-Content -LiteralPath \$p -Value '$ONFILE_MARK' -NoNewline; 'D3D12-ONFILE created'; icacls \$p /grant '*S-1-5-32-545:R' '*S-1-15-2-1:R'; 'D3D12-ONFILE grant exit ' + \$LASTEXITCODE }; icacls \$p" 2>&1 | grep -v '^\*\* ' | tr -d '\r' > "$E/d3d12-on-file.txt"
  ONFILE=$(grep -E '^D3D12-ONFILE (created|exists)$' "$E/d3d12-on-file.txt" | tail -1 | cut -d' ' -f2)
  # 运行前已有的文件不归本脚本，不再清理；取不到结果行时保持清理（可能已经建成）。
  [ "$ONFILE" = "exists" ] && ONFILE_ARMED=0
  echo "D3D12 NOTE switch file $ONFILE_PATH: ${ONFILE:-unknown}$(grep -E '^D3D12-ONFILE grant exit ' "$E/d3d12-on-file.txt" | tail -1 | sed 's/^D3D12-ONFILE /, /')"
  # 开发板上的当前时刻，作为结束后取事件的起点。用开发板的时钟：电脑与开发板的时钟可能不一致。
  T0=$(timeout 90 ssh $S "$BOARD_HOST" "(Get-Date).ToString('yyyy-MM-ddTHH:mm:ss')" 2>&1 | grep -v '^\*\* ' | tr -d '\r' | grep -E '^[0-9]{4}-[0-9]{2}-[0-9]{2}T' | tail -1)
fi

(timeout $((H + 120)) ssh $S "$BOARD_HOST" "& C:\rock5t\tmp\x8\x8-run1.ps1 -Name $N -Probe '$EXE' -ProbeArgs '$A'$S1ENV -HardTimeoutSec $H -SettleSec 3" 2>&1 | grep --line-buffered -v '^\*\* ' > "$E/app-$N.txt") &
SSHPID=$!
echo "$N ssh start $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"
for i in $(seq 1 60); do
  grep -q 'task state after start' "$E/app-$N.txt" 2>/dev/null && break
  sleep 5
done
echo "$N task started $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"
# 浏览器窗口出现并加载完页面后拍一张。页面不再更新，这一张就是最终画面。
sleep 35
python "$L" snap "$E/linkr-$N-triangle.jpg" > /dev/null 2>&1
echo "linkr-$N-triangle $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"
# d3d12 模式：Edge 仍在运行，记下各 gpu-process 进程收到的两个开关。--allow-third-party-modules 要由浏览器抄给
# GPU 进程才起作用；thirdparty 那一次看这一行核对 Edge 确实抄过去了。只写进程号与两个开关的有无，不写整条命令行。
if [ "$MODE" = "d3d12" ]; then
  timeout 90 ssh $S "$BOARD_HOST" "Get-CimInstance Win32_Process -Filter 'Name = ''msedge.exe''' | Where-Object { \$_.CommandLine -match '--type=gpu-process' } | ForEach-Object { 'GPUPROC pid=' + \$_.ProcessId + ' allow-third-party-modules=' + [int](\$_.CommandLine -match '--allow-third-party-modules') + ' disable-gpu-sandbox=' + [int](\$_.CommandLine -match '--disable-gpu-sandbox') }" 2>&1 | grep -v '^\*\* ' | tr -d '\r' > "$E/gpu-process.txt"
  grep -E '^GPUPROC ' "$E/gpu-process.txt" | sed 's/^/D3D12 NOTE /'
  grep -qE '^GPUPROC ' "$E/gpu-process.txt" || echo "D3D12 NOTE no msedge.exe gpu-process found while Edge was running (see $E/gpu-process.txt)"
fi
# Edge 的版本：兼容模式只在 146 及以后提供。
timeout 90 ssh $S "$BOARD_HOST" "pwsh -NoProfile -Command \"(Get-Item '$EXE').VersionInfo.ProductVersion\"" 2>&1 | grep -v '^\*\* ' > "$E/edge-version.txt"
wait $SSHPID
echo "$N done $(date +%H:%M:%S)" >> "$E/a/linkr-times.txt"
# Edge 已结束：本次建的文件开关在这里删掉，后面的结果判定不再依赖它。
onfile_cleanup

# d3d12 模式：列出运行后新出现的 D3D12 用户态驱动日志，复制到证据目录，并打印 OpenAdapter12: 行。
# 取不到新日志时写一行 NOTE，不判失败：GPU 进程是否经过本驱动由这一行与结果行一起判读。
if [ "$MODE" = "d3d12" ]; then
  timeout 90 ssh $S "$BOARD_HOST" "Get-ChildItem 'C:\rock5t\tmp\d3d12umd-*.log' -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name" 2>&1 | grep -v '^\*\* ' | tr -d '\r' | grep -E '^d3d12umd-' | sort > "$E/d3d12umd-after.txt"
  comm -13 "$E/d3d12umd-before.txt" "$E/d3d12umd-after.txt" > "$E/d3d12umd-new.txt"
  NEW=$(grep -c '^d3d12umd-' "$E/d3d12umd-new.txt")
  if [ "$NEW" -eq 0 ]; then
    echo "D3D12 NOTE no new d3d12umd log in C:\\rock5t\\tmp (the GPU process may run without the D3D12 user-mode driver)"
  else
    while read -r f; do
      [ -n "$f" ] || continue
      timeout 120 scp $S "${BOARD_HOST}:C:/rock5t/tmp/$f" "$E/d3d12umd-$N-$f" 2>&1 | grep -v '^\*\* ' >> "$E/d3d12umd-copy.txt"
    done < "$E/d3d12umd-new.txt"
    grep -ah 'OpenAdapter12:' "$E"/d3d12umd-$N-*.log 2>/dev/null | tr -d '\r' | head -20
  fi
  # 本次运行时段内的映像拒绝记录：代码完整性日志的 3033（映像不满足进程要求的签名级别）与 3089（被拒文件的
  # 签名信息），以及缓解日志里 msedge.exe 的事件。只写 EventData 的字段名与取值（英文与路径），不写本地化的
  # 消息文字：经 ssh 传回的中文会成为乱码。取不到起点时只写一行 NOTE。
  if [ -n "$T0" ]; then
    timeout 120 ssh $S "$BOARD_HOST" "\$t = [datetime]::ParseExact('$T0', 'yyyy-MM-ddTHH:mm:ss', \$null); \$fmt = { param(\$ev, \$tag) \$x = [xml]\$ev.ToXml(); \$tag + ' log=' + \$ev.LogName + ' id=' + \$ev.Id + ' time=' + \$ev.TimeCreated.ToString('HH:mm:ss') + ' ' + ((@(\$x.Event.EventData.Data) | ForEach-Object { \$_.Name + '=' + \$_.InnerText }) -join ' ') }; foreach (\$ev in @(Get-WinEvent -FilterHashtable @{ LogName = 'Microsoft-Windows-CodeIntegrity/Operational'; Id = 3033, 3089; StartTime = \$t } -ErrorAction SilentlyContinue)) { & \$fmt \$ev 'CIEVENT' }; foreach (\$l in @(Get-WinEvent -ListLog '*Security-Mitigations*' -ErrorAction SilentlyContinue)) { foreach (\$ev in @(Get-WinEvent -FilterHashtable @{ LogName = \$l.LogName; StartTime = \$t } -ErrorAction SilentlyContinue | Where-Object { \$_.ToXml() -match 'msedge\.exe' })) { & \$fmt \$ev 'MITEVENT' } }; 'CIEVENTS done'" 2>&1 | grep -v '^\*\* ' | tr -d '\r' > "$E/ci-events.txt"
    # 3033 一行里 FileNameBuffer 是被拒的文件，ProcessNameBuffer 是装载它的进程。
    CI12=$(grep -E '^CIEVENT .* id=3033 ' "$E/ci-events.txt" | grep -i 'ProcessNameBuffer=[^=]*msedge\.exe' | grep -ci 'FileNameBuffer=[^=]*rk3588gpu_umd12\.dll')
    CIVK=$(grep -E '^CIEVENT .* id=3033 ' "$E/ci-events.txt" | grep -i 'ProcessNameBuffer=[^=]*msedge\.exe' | grep -ci 'FileNameBuffer=[^=]*vulkan_panfrost\.dll')
    if grep -q '^CIEVENTS done' "$E/ci-events.txt"; then
      echo "D3D12 NOTE codeintegrity since $T0: msedge.exe refused rk3588gpu_umd12.dll $CI12 time(s), vulkan_panfrost.dll $CIVK time(s) (event 3033; all events in ci-events.txt)"
    else
      echo "D3D12 NOTE codeintegrity events not read (no CIEVENTS done line; see $E/ci-events.txt)"
    fi
  else
    echo "D3D12 NOTE codeintegrity events not read: the board time before the run is unknown"
  fi
fi

# 结果行：先看 x8-run1 收集的进程输出（--enable-logging=stderr 时 console.log 在这里），再看日志文件。
RESULT=$(grep -a "$TAG RESULT" "$E/app-$N.txt" 2>/dev/null | tail -1)
if [ -z "$RESULT" ]; then
  timeout 90 ssh $S "$BOARD_HOST" "pwsh -NoProfile -Command \"Get-Content 'C:/rock5t/tmp/edge-$N/chrome_debug.log' -ErrorAction SilentlyContinue | Select-String -SimpleMatch '$TAG RESULT' | Select-Object -Last 1 -ExpandProperty Line\"" 2>&1 | grep -v '^\*\* ' > "$E/webgpu-log-line.txt"
  RESULT=$(grep -a "$TAG RESULT" "$E/webgpu-log-line.txt" 2>/dev/null | tail -1)
fi
VER=$(tr -d '\r' < "$E/edge-version.txt" | grep -E '^[0-9]' | head -1)
if [ -z "$RESULT" ]; then
  if [ "$MODE" = "d3d12" ]; then
    echo "WEBGPU-D3D12 RESULT fail adapter=none pixel=none sum=none reason=no result line in the Edge log (edge=${VER:-unknown}; see $E/app-$N.txt and $E/webgpu-log-line.txt)"
  else
    echo "WEBGPU-COMPAT RESULT fail adapter=none mode=none triangle=none reason=no result line in the Edge log (edge=${VER:-unknown}; see $E/app-$N.txt and $E/webgpu-log-line.txt)"
  fi
  exit 1
fi
[ -f "$E/linkr-$N-triangle.jpg" ] || echo "$TAG NOTE screenshot missing: $E/linkr-$N-triangle.jpg"
if [ "$MODE" = "d3d12" ]; then
  # 这一页不请求兼容模式，没有 mode 一项，也不按 Edge 版本改写结论。
  echo "$RESULT"
else
  MAJOR=${VER%%.*}
  if [ -n "$MAJOR" ] && [ "$MAJOR" -lt 146 ] 2>/dev/null; then
    echo "$RESULT" | sed "s/^WEBGPU-COMPAT RESULT pass/WEBGPU-COMPAT RESULT info/; s/ reason=/ edge=$VER reason=compatibility mode is not shipped before Edge 146; /"
  elif echo "$RESULT" | grep -q ' mode=core '; then
    echo "$RESULT" | sed 's/^WEBGPU-COMPAT RESULT pass/WEBGPU-COMPAT RESULT info/; s/ reason=/ reason=the adapter is core, compatibility mode was not applied; /'
  else
    echo "$RESULT"
  fi
fi
