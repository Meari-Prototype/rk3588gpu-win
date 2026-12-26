# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# display-topo.ps1：在开发板上把本驱动（适配器设备路径含 RKCP3005）的两个目标直接设成扩展、复制或单台，
#   只读列出所有 CCD 路径与数据库当前拓扑，或把本驱动的活动拓扑存成 JSON 再按文件恢复；或照显示设置里"检测"按钮
#   的做法要系统重新检测一次显示器，核对活动拓扑与模式没有变。
# 为什么不用 DisplaySwitch.exe /extend、/clone：它们只套 CCD 数据库里这组显示器已有的记录。板上这组的"扩展"记录是
#   "本驱动目标 1 + 基本显示驱动"，本驱动的显示配置接口一次都没被调到，目标 0 也从没被选进来（开发板实测）。
#   本脚本用 SetDisplayConfig 只交本驱动的路径。
# 为什么不往 idd\ccd-topo.ps1 里加：它只认单条路径，随虚拟显示器一起退役。CCD 结构的偏移与
#   VALIDATE → APPLY | SAVE_TO_DATABASE 的写法照它抄（flags 0x460 / 0x6A0 开发板实测返回 0）。
# 目标号、源号是本驱动报给系统的 id：目标 0 = 第一个口，目标 1 = 第二个口，目标 2 = DP。七种模式：
#   query           只读：QDC_ALL_PATHS 的每条路径、本驱动每个目标的摘要、数据库当前拓扑与它的路径。
#   extend [-Swap] [-Targets 0,1|0,1,2|…]
#                   扩展桌面：按目标 1、目标 0、目标 2 的次序交（目标 1 当主屏），每个目标接自己的源，位置依次在
#                   (0,0)、(Width,0)、(2*Width,0)；-Swap 只把目标 0 与目标 1 的源号对调，目标 2 恒接源 2。
#                   -Targets 选出这次扩展的目标，缺省 0,1（两个 HDMI 口）；给 0,1,2 时三台都扩展。
#   clone           源 0 同时接目标 1 与目标 0，都在 (0,0)。
#   single -Target  只交本驱动那一个目标，接源 0，在 (0,0)。
#   save -File      只读：把 QDC_ONLY_ACTIVE_PATHS 里本驱动的活动路径按目标写成 JSON。
#   restore -File   按 JSON 重建路径与模式，适配器按设备路径重新匹配（LUID 取恢复时的），路径的旋转与缩放按文件定、
#                   交了目标模式时路径的刷新率与扫描次序填 0（New-RestoreSupply），VALIDATE → APPLY | SAVE_TO_DATABASE，
#                   再按文件逐条核对。VALIDATE 不过时退一步再验一次：源模式与位置照文件，目标模式交给系统挑，核对时
#                   不核目标模式（New-RestoreRetrySupply）。save 与 restore 都经会话 1：显示配置按会话各自一份。
#   detect          照显示设置里"检测"按钮调一次 D3DKMTPollDisplayChildren（hAdapter 0，标志 0x1A：SynchronousPolling、
#                   PollAllAdapters、PollInterruptible；位定义见 WDK 10.0.26100.0 shared\d3dkmthk.h 的
#                   D3DKMT_POLLDISPLAYCHILDREN）。标志取自本机 SettingsHandlers_PCDisplay.dll（10.0.26100）的反汇编：
#                   设置页里唯一取 D3DKMTPollDisplayChildren 的函数（LoadLibrary gdi32.dll + GetProcAddress）把参数清零后
#                   把标志字写成 (x & ~5) | 0x1A，它的唯一调用者先置"正在检测"标志、记下显示器个数再调它。系统由此对每个
#                   适配器发 DxgkDdiDisplayDetectControl(POLLALL)（docs/external/dxgkrnl/connection-change.md 的"启用热插拔
#                   与轮询"）。调用前后各读一次 QDC_ONLY_ACTIVE_PATHS，等 $SettleMs 后的第二次与第一次逐条比：每条活动路径
#                   （按适配器 LUID 与目标号配对）的源号、位置、源模式宽高、目标模式的有效大小与刷新率、旋转与缩放都相同，
#                   也没有多出或少了的路径才算 VERIFY ok。不交任何配置；-DryRun 只读第一次、不调检测。
# 交配置的三种模式只交本驱动的这几条路径，别的适配器因此不在活动路径里。路径与模式取自 QDC_ALL_PATHS，这样填：
#   - 每个源交一份源模式，宽高为 -Width x -Height，位置为计划的。源正在用（路径带着源模式下标）时改它现有的那份，
#     留下像素格式；没在用时新建一份 32 bpp。
#   - 路径带着目标模式下标（这个目标正在用）：有效大小等于 -Width x -Height 才原样交，否则标 INVALID，让系统按源模式挑。
#     clone 加 -KeepTargetModes 时不比宽高，当前目标模式原样交（两台可以用各自的分辨率），路径缩放按 -Scaling 填；
#     两条路径的缩放都在 PATH_INFO 的 scaling 字段（偏移 44）。宽高相等时仍交 identity（系统对同尺寸只接受它）。
#     extend 加 -KeepTargetModes 时同样不比宽高：每个目标的当前目标模式原样交（时序不变，例如第一个口留在 3840x2160），
#     源模式仍是 -Width x -Height，路径缩放与 clone 同一规则（宽高不等按 -Scaling 填）。不加时，目标模式不是 -Width x -Height 的目标标 INVALID，
#     由系统按源模式挑时序：4K 的显示器因此落到 1920x1080。
#   - 计划里的目标号是驱动报的子设备号（0、1、2）。打开虚拟模式支持之后，系统给克隆的目标另编号：开发板实测目标 0 在
#     QueryDisplayConfig 里的号是 285212672（0x11000000），它的显示器设备路径仍以 UID0 结尾（…#PXO2700#…&UID0#{…}），
#     目标 1 的号不变、路径以 UID1 结尾。所以按号找不到时，再认"号的低 24 位等于计划的目标号、高 8 位不为 0、显示器设备路径
#     带 UID<目标号>"的路径（Test-TargetChild）。高 8 位的含义没有查到公开文档，这条规则只以开发板实测为依据 [推断]。
#   - 每条路径都带源模式，因为系统不收"带目标模式、不带源模式"的路径，VALIDATE 回 87（learn: SetDisplayConfig Remarks）。
#     目标在用、源没在用时 QDC_ALL_PATHS 正给出这种路径，例如复制切扩展时的源 1 → 目标 0（开发板实测）。
#   - 复制时两条路径同源：一个源只有一个模式，两条都指向同一份源模式（learn: 同上）。
#   - VALIDATE 不过时退一步再验一次：路径不变，源、目标模式全标 INVALID，不交模式数组，模式与位置都由系统按最佳模式补
#     （learn: 同上，SDC_TOPOLOGY_SUPPLIED 一段）。再不过就打返回码和交出去的配置，不 APPLY，也不换别的拓扑。
# APPLY 后等 1.5 s 重查活动路径，与计划逐条比（过了再在 APPLY 后 6 s 重查一次，见 $SettleMs）：目标在不在、接哪个源、位置、交了源模式的宽高、有没有多出来的路径。
# 会话 1：SetDisplayConfig 只认控制台会话，从 ssh（会话 0）调回 5（ERROR_ACCESS_DENIED）。照 tools\board\display-mode.ps1，
#   开发板上从会话 0 跑时建一次性交互计划任务，把本脚本以 -Session1 再跑一次，输出原样打印，退出码经
#   DISPLAYTOPO_EXIT_<n> 行带回，最后再打一遍里面那次的 RESULT 行，保证末行是 RESULT。
# 电脑上（没有 rk3588gpu 服务）只许 query 与 -DryRun：电脑的桌面不是判据对象，APPLY 会改掉正在用的拓扑。
# 用法（板上，管理员 pwsh 7；经 ssh 也能跑）：
#   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode query
#   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode extend [-Swap] [-Targets 0,1|0,1,2] [-KeepTargetModes] [-Scaling aspect] [-DryRun]
#   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode clone [-Width 1920 -Height 1080] [-KeepTargetModes] [-Scaling aspect] [-DryRun]
#   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode single -Target 2 [-DryRun]
#   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode save -File C:\rock5t\tmp\topo.json [-DryRun]
#   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode restore -File C:\rock5t\tmp\topo.json [-DryRun]
#   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode detect [-DryRun]
#   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -h
# -File 是 save 与 restore 用的 JSON 文件，两者都必须给；-h 打印用法后退出 0。
# -Match 是认本驱动适配器的正则（对适配器设备路径），缺省 RKCP3005；-WaitSec 是等会话 1 那次跑完的上限，缺省 60 s。
# 末行：RESULT mode=<…> validate=<rc|none> apply=<rc|none> verify=<ok|mismatch|skipped>（none = 没调；退一步再验过时
#   validate 写两次的返回码，逗号隔开，例如 87,0）。save 的 verify 核对写出的文件能否原样读回。detect 在末尾另写
#   poll=<D3DKMTPollDisplayChildren 的返回值，0x 加 8 位十六进制|none>，例如 RESULT mode=detect validate=none apply=none
#   verify=ok poll=0x00000000。
# 退出码：0 = query、save 成功、VERIFY ok，或 -DryRun 的 VALIDATE 回 0（detect 的 -DryRun 读完第一次即回 0）；
#   1 = QueryDisplayConfig、SetDisplayConfig 或 D3DKMTPollDisplayChildren 回非 0、脚本异常；2 = 找不到本驱动的适配器
#   或要交的路径（detect：本驱动没有活动路径）、会话 1 不可用、文件不存在或不是本脚本写的、电脑上要 APPLY、restore
#   或 detect；3 = VERIFY 不一致；4 = 用法错误。
# 电脑上（没有 rk3588gpu 服务）只跑 query、save 与 -DryRun：query 与 save 只读，找不到本驱动的适配器也以 0 退出；
#   APPLY 与 restore 会改掉这台电脑正在用的拓扑，detect 会让这台电脑的每个适配器重新检测显示器，不给 -DryRun 时都直接拒绝。
# 只支持 pwsh 7：Windows PowerShell 5.1 按 ANSI 代码页读无 BOM 的 UTF-8，中文注释会吃掉换行。
# 文档：TST-HLP-SCRPT
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Alias('h')][switch]$Help,
  [string]$Mode = 'query',
  [int]$Target = -1,
  [string[]]$Targets = @(),
  [switch]$Swap,
  [int]$Width = 1920,
  [int]$Height = 1080,
  [switch]$KeepTargetModes,
  [string]$Scaling = 'aspect',
  [string]$File = '',
  [string]$Match = 'RKCP3005',
  [switch]$DryRun,
  [switch]$Session1,
  [int]$WaitSec = 60
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
# 函数里的 $PSBoundParameters 是函数自己的；会话 1 那次要转交用户实际给了的参数，先存一份脚本级的。
$ScriptBound = $PSBoundParameters
$TargetIds = @()          # 解析后的 -Targets（extend 用）；空 = 缺省 0,1
$BoardKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu'
$TempDir = 'C:\rock5t\tmp'
$script:IsBoard = Test-Path -LiteralPath $BoardKey

# 走宿主输出、不进管道：函数要返回退出码，日志行混进返回值会把判断搞乱（照 display-mode.ps1）。
function Say([string]$s = '') { Write-Host $s }
# 调 SetDisplayConfig 与核对的行带时刻，好和内核日志里的提交行对时间。
function SayT([string]$s) { Write-Host ('[{0}] {1}' -f (Get-Date -Format 'HH:mm:ss.fff'), $s) }
function YesNo([bool]$b) { if ($b) { 'yes' } else { 'no' } }

if ($Help) {
  Say 'display-topo.ps1: list the display paths; set the targets of the GPU kernel driver (adapter device path'
  Say '  matches RKCP3005 by default) to extend, clone or single; save the active topology to JSON and restore it;'
  Say '  or ask the system to detect the displays again, as the Detect button of the display settings does.'
  Say ''
  Say '  usage: pwsh -NoProfile -File display-topo.ps1 [-h] [-Mode query|extend|clone|single|save|restore|detect]'
  Say '           [-Target 0|1|2] [-Targets LIST] [-Swap] [-Width N] [-Height N] [-File PATH] [-Match REGEX]'
  Say '           [-DryRun] [-WaitSec N]'
  Say ''
  Say '  modes:'
  Say '    -Mode query            read only: list QDC_ALL_PATHS, the per-target summary and the database topology'
  Say '    -Mode extend [-Swap] [-Targets LIST]'
  Say '                           extend: targets in the order 1, 0, 2 (target 1 is the main display), each on its own'
  Say '                           source at (0,0), (Width,0), (2*Width,0); -Swap exchanges the sources of targets 0'
  Say '                           and 1, target 2 stays on source 2; -Targets picks the targets, default 0,1'
  Say '    -Mode clone            source 0 drives target 1 and target 0, both at (0,0)'
  Say '    -Mode single -Target N only that target (0, 1 or 2) on source 0 at (0,0)'
  Say '    -Mode save -File P     read QDC_ONLY_ACTIVE_PATHS and write the active paths of the driver to JSON P'
  Say '    -Mode restore -File P  rebuild the paths and modes from P, match the adapter by its device path,'
  Say '                           VALIDATE then APPLY | SAVE_TO_DATABASE, then verify every path against P'
  Say '    -Mode detect           call D3DKMTPollDisplayChildren as the Detect button does (hAdapter 0, flags 0x1A:'
  Say '                           synchronous, all adapters, interruptible), read QDC_ONLY_ACTIVE_PATHS before and'
  Say '                           6000 ms after it, verify that every active path keeps its source, position, modes,'
  Say '                           rotation and scaling; supplies no configuration'
  Say ''
  Say '  save writes one entry per target: adapter device path, source id, target id, position, source mode'
  Say '  width/height and pixel format, target mode (active size, total size, refresh, scan line ordering) and'
  Say '  the two 64-byte mode records as hex, path rotation and scaling. restore matches the adapter by the saved'
  Say '  adapter device path and uses the LUID of now (the LUID changes across a reboot or a GPU restart), so the'
  Say '  file can be restored after a restart; it supplies the rotation and scaling from the file (identity when'
  Say '  the source and target sizes are the same) and refresh 0 and scan line ordering 0 in a path with a target'
  Say '  mode. When VALIDATE rejects the file, restore validates once more with the source modes and positions'
  Say '  from the file and every target mode INVALID; the verify then skips the target modes.'
  Say ''
  Say '  -Width N -Height N   source mode size, default 1920x1080; extend, clone and single only'
  Say '  -File P              JSON file for save and restore; both require it'
  Say '  -DryRun              stop after VALIDATE; for save, print the JSON and write no file; for detect, read the'
  Say '                       active paths once and do not call D3DKMTPollDisplayChildren'
  Say '  -Match REGEX         adapter device path regex, default RKCP3005'
  Say '  -WaitSec N           upper bound for the session 1 run, default 60 s'
  Say '  -h                   this help'
  Say ''
  Say '  APPLY and restore CHANGE THE DISPLAY TOPOLOGY and detect makes every adapter detect its displays again:'
  Say '  board only. On a computer only -Mode query, -Mode save and -DryRun run; query and save exit 0 even when'
  Say '  no RKCP3005 adapter is present.'
  Say ''
  Say '  session 1: SetDisplayConfig only accepts the console session. From ssh (session 0) the script registers'
  Say '  a one-shot interactive scheduled task and runs itself with -Session1; the exit code comes back in the'
  Say '  DISPLAYTOPO_EXIT_<n> line and the inner RESULT line is printed last.'
  Say ''
  Say '  last line: RESULT mode=<mode> validate=<rc|none> apply=<rc|none> verify=<ok|mismatch|skipped>'
  Say '  for restore: RESULT mode=restore validate=<rc> apply=<rc> verify=ok|mismatch'
  Say '  for detect: RESULT mode=detect validate=none apply=none verify=ok|mismatch|skipped poll=<0xXXXXXXXX|none>'
  Say '  after APPLY the active paths are checked 1500 ms and again 6000 ms later; verify=ok needs both to match'
  Say '  exit codes: 0 query, save or VERIFY ok, or the VALIDATE of a -DryRun run returned 0;'
  Say '              1 QueryDisplayConfig, SetDisplayConfig or D3DKMTPollDisplayChildren failed, or the script threw;'
  Say '              2 no driver adapter or no path to supply (detect: no active path of the driver), session 1'
  Say '                unavailable, a missing or invalid file, or APPLY or detect on a computer; 3 VERIFY mismatch;'
  Say '                4 usage error'
  Say '  no visible window is created.'
  exit 0
}

function Get-Label {
  switch ($Mode) {
    'extend' { if ($Swap) { return 'extend-swap' } else { return 'extend' } }
    'single' { if ($Target -ge 0) { return "single-target$Target" } else { return 'single' } }
    default { return $Mode }
  }
}
# RESULT 里 validate / apply 记实际调到的返回码；没调到写 none。异常出口也用这两个值。
$script:RcV = 'none'
$script:RcA = 'none'
# detect 另记 D3DKMTPollDisplayChildren 的返回值（0x 加 8 位十六进制）；没调到写 none。
$script:RcPoll = 'none'
function Say-Result([string]$Verify) {
  $tail = if ($Mode -eq 'detect') { ' poll={0}' -f $script:RcPoll } else { '' }
  Say ('RESULT mode={0} validate={1} apply={2} verify={3}{4}' -f (Get-Label), $script:RcV, $script:RcA, $Verify, $tail)
}
function Fail-Usage([string]$Why) {
  Say "ERROR: usage: $Why"
  Say-Result 'skipped'
  exit 4
}

# ---- CCD 接口 ---------------------------------------------------------------------------------------------------------
# QueryDisplayConfig 的 currentTopologyId 只在 QDC_DATABASE_CURRENT 时给指针，其余必须 NULL（learn: QueryDisplayConfig）。
$NativeDllVer = '1.0.8385.11421'
if (-not ('RkTopoNative' -as [type])) {
  $dllLoaded = $false
  $dllReason = 'absent'
  $dllName = 'display-topo.native.dll'
  $dllCandidates = @(if (-not [string]::IsNullOrEmpty($env:GPUWIN_BOARD_TOOLS_DIR)) {
    Join-Path $env:GPUWIN_BOARD_TOOLS_DIR $dllName
  } elseif ($PSScriptRoot) {
    Join-Path $PSScriptRoot $dllName
    Join-Path $PSScriptRoot "lib\$dllName"
  })
  foreach ($cand in $dllCandidates) {
    if (-not (Test-Path -LiteralPath $cand -PathType Leaf)) { continue }
    try {
      $gotVer = [System.Reflection.AssemblyName]::GetAssemblyName($cand).Version.ToString()
      if ($gotVer -eq $NativeDllVer) {
        $null = [System.Reflection.Assembly]::LoadFrom($cand)
        if ('RkTopoNative' -as [type]) { $dllLoaded = $true; break }
        $dllReason = 'missing_type'
      } else {
        $dllReason = $gotVer
      }
    } catch {
      $dllReason = 'unreadable'
    }
  }
  if (-not $dllLoaded) {
    [Console]::Error.WriteLine(('ENV display-topo case=preload obj=assembly field=version want={0} got={1} ctx="dll={2},fallback=inline"' -f $NativeDllVer, $dllReason, $dllName))
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class RkTopoNative
{
    [DllImport("user32.dll")]
    public static extern int GetDisplayConfigBufferSizes(uint flags, out uint numPaths, out uint numModes);

    [DllImport("user32.dll")]
    public static extern int QueryDisplayConfig(uint flags, ref uint numPaths, IntPtr paths, ref uint numModes, IntPtr modes, IntPtr topologyId);

    [DllImport("user32.dll")]
    public static extern int SetDisplayConfig(uint numPaths, IntPtr paths, uint numModes, IntPtr modes, uint flags);

    [DllImport("user32.dll")]
    public static extern int DisplayConfigGetDeviceInfo(IntPtr requestPacket);

    // D3DKMT_POLLDISPLAYCHILDREN（shared\d3dkmthk.h）：hAdapter 一个 UINT，其后一个 UINT 的位域。
    [StructLayout(LayoutKind.Sequential)]
    public struct PollDisplayChildren
    {
        public uint hAdapter;
        public uint Flags;
    }

    [DllImport("gdi32.dll")]
    public static extern int D3DKMTPollDisplayChildren(ref PollDisplayChildren poll);

    [DllImport("kernel32.dll")]
    public static extern uint WTSGetActiveConsoleSessionId();
}
'@
  }
}

# wingdi.h（WDK 10.0.26100.0 um\wingdi.h）：
$QDC_ALL_PATHS = [uint32]0x00000001
$QDC_ONLY_ACTIVE_PATHS = [uint32]0x00000002
$QDC_DATABASE_CURRENT = [uint32]0x00000004
$DISPLAYCONFIG_PATH_ACTIVE = [uint32]0x00000001
$IDX_INVALID = [uint32]::MaxValue
$MODE_TYPE_SOURCE = [uint32]1
$MODE_TYPE_TARGET = [uint32]2
$PIXELFORMAT_32BPP = [uint32]4
$SCALING_IDENTITY = [uint32]1
$SCALING_CENTERED = [uint32]2
$SCALING_STRETCHED = [uint32]3
$SCALING_ASPECT = [uint32]4
$SDC_USE_SUPPLIED_DISPLAY_CONFIG = [uint32]0x00000020
$SDC_VALIDATE = [uint32]0x00000040
$SDC_APPLY = [uint32]0x00000080
$SDC_SAVE_TO_DATABASE = [uint32]0x00000200
$SDC_ALLOW_CHANGES = [uint32]0x00000400
$SDC_BASE = $SDC_USE_SUPPLIED_DISPLAY_CONFIG -bor $SDC_ALLOW_CHANGES
$SDC_VALIDATE_FLAGS = $SDC_BASE -bor $SDC_VALIDATE
$SDC_APPLY_FLAGS = $SDC_BASE -bor $SDC_APPLY -bor $SDC_SAVE_TO_DATABASE
$GET_SOURCE_NAME = 1; $GET_TARGET_NAME = 2; $GET_ADAPTER_NAME = 4
# D3DKMT_POLLDISPLAYCHILDREN 的标志位（WDK 10.0.26100.0 shared\d3dkmthk.h）：NonDestructiveOnly 0x1、
# SynchronousPolling 0x2、DisableModeReset 0x4、PollAllAdapters 0x8、PollInterruptible 0x10。显示设置的"检测"给
# 0x1A（文件头 detect 一条：SettingsHandlers_PCDisplay.dll 的反汇编），hAdapter 为 0。
$POLL_SYNCHRONOUS = [uint32]0x2
$POLL_ALL_ADAPTERS = [uint32]0x8
$POLL_INTERRUPTIBLE = [uint32]0x10
$POLL_DETECT_FLAGS = $POLL_SYNCHRONOUS -bor $POLL_ALL_ADAPTERS -bor $POLL_INTERRUPTIBLE
# 结构大小与偏移（wingdi.h）：
#   PATH_INFO 72 B：source adapterId 0、id 8、modeInfoIdx 12；target adapterId 20、id 28、modeInfoIdx 32、
#     outputTechnology 36、rotation 40、scaling 44、refreshRate 48/52、scanLineOrdering 56、targetAvailable 60；flags 68。
#   MODE_INFO 64 B：infoType 0、id 4、adapterId 8、联合体 16 起。源模式 width 16、height 20、pixelFormat 24、
#     position 28/32；目标模式 vSyncFreq 32/36、activeSize 40/44、totalSize 48/52、videoStandard 56、scanLineOrdering 60
#     （DISPLAYCONFIG_VIDEO_SIGNAL_INFO 里 videoStandard 在联合体内偏移 40、scanLineOrdering 在联合体内偏移 44，
#     模式偏移各加 16）。
#   DEVICE_INFO_HEADER 20 B；SOURCE_DEVICE_NAME 84 B（GDI 名 @20，32 字）；TARGET_DEVICE_NAME 420 B（友好名 @36，64 字；
#   monitorDevicePath @164，128 字）；ADAPTER_NAME 276 B（路径 @20，128 字）。
$PATH_BYTES = 72
$MODE_BYTES = 64

function Get-U32([byte[]]$B, [int]$Off) { return [BitConverter]::ToUInt32($B, $Off) }
function Get-I32([byte[]]$B, [int]$Off) { return [BitConverter]::ToInt32($B, $Off) }
function Set-U32([byte[]]$B, [int]$Off, [uint32]$V) { [Array]::Copy([BitConverter]::GetBytes($V), 0, $B, $Off, 4) }
function Set-I32([byte[]]$B, [int]$Off, [int]$V) { [Array]::Copy([BitConverter]::GetBytes($V), 0, $B, $Off, 4) }
function Format-Luid([uint32]$Low, [uint32]$High) { return ('{0:X8}:{1:X8}' -f $High, $Low) }
function Format-Rational([uint32]$Num, [uint32]$Den) { if ($Den) { return ('{0:N3}' -f ($Num / $Den)) } else { return 'n/a' } }

function Get-TopologyName([uint32]$Value) {
  switch ($Value) {
    1 { return 'INTERNAL' }
    2 { return 'CLONE' }
    4 { return 'EXTEND' }
    8 { return 'EXTERNAL' }
    default { return ('0x{0:X8}' -f $Value) }
  }
}

function Get-OutputTechnologyName([uint32]$Value) {
  $names = @{
    ([uint32]0) = 'HD15'; ([uint32]1) = 'SVIDEO'; ([uint32]2) = 'COMPOSITE'; ([uint32]3) = 'COMPONENT'; ([uint32]4) = 'DVI'
    ([uint32]5) = 'HDMI'; ([uint32]6) = 'LVDS'; ([uint32]8) = 'D_JPN'; ([uint32]9) = 'SDI'; ([uint32]10) = 'DISPLAYPORT_EXTERNAL'
    ([uint32]11) = 'DISPLAYPORT_EMBEDDED'; ([uint32]12) = 'UDI_EXTERNAL'; ([uint32]13) = 'UDI_EMBEDDED'; ([uint32]14) = 'SDTV'
    ([uint32]15) = 'MIRACAST'; ([uint32]16) = 'INDIRECT_WIRED'; ([uint32]17) = 'INDIRECT_VIRTUAL'
    ([uint32]::MaxValue) = 'OTHER'; ([Convert]::ToUInt32('80000000', 16)) = 'INTERNAL'
  }
  if ($names.ContainsKey($Value)) { return $names[$Value] }
  return ('0x{0:X8}' -f $Value)
}

# SetDisplayConfig / QueryDisplayConfig 的返回码（learn: 两个函数的 Return value 表）。
function Get-RcText([int]$Rc) {
  switch ($Rc) {
    0 { return 'ERROR_SUCCESS' }
    5 { return "ERROR_ACCESS_DENIED: not the console session (process session $script:SessionId, console session $script:ConsoleSession)" }
    31 { return 'ERROR_GEN_FAILURE' }
    50 { return 'ERROR_NOT_SUPPORTED (no WDDM display driver)' }
    87 { return 'ERROR_INVALID_PARAMETER (flags or path / mode arrays rejected)' }
    122 { return 'ERROR_INSUFFICIENT_BUFFER (config changed between size query and query)' }
    1610 { return 'ERROR_BAD_CONFIGURATION (no workable source / target mode for the supplied paths)' }
    default { return 'see winerror.h' }
  }
}

# DisplayConfigGetDeviceInfo：头里的 adapterId 取路径原始字节 $LuidOff 处的 8 字节，返回 $StrOff 起 $Chars 个 WCHAR。
# QDC_ALL_PATHS 每个源、目标会出现在多条路径里，按 (类型, LUID, id, 偏移) 缓存，免得重复调用。
$script:NameCache = @{}
function Get-DeviceInfoText([byte[]]$PathBytes, [int]$LuidOff, [uint32]$Id, [int]$Type, [int]$Size, [int]$StrOff, [int]$Chars) {
  $key = '{0}/{1}/{2}/{3}' -f $Type, [BitConverter]::ToString($PathBytes, $LuidOff, 8), $Id, $StrOff
  if ($script:NameCache.ContainsKey($key)) { return $script:NameCache[$key] }
  $buf = [Runtime.InteropServices.Marshal]::AllocHGlobal($Size)
  try {
    $req = New-Object byte[] $Size
    Set-U32 $req 0 ([uint32]$Type)
    Set-U32 $req 4 ([uint32]$Size)
    [Array]::Copy($PathBytes, $LuidOff, $req, 8, 8)
    Set-U32 $req 16 $Id
    [Runtime.InteropServices.Marshal]::Copy($req, 0, $buf, $Size)
    $rc = [RkTopoNative]::DisplayConfigGetDeviceInfo($buf)
    if ($rc -ne 0) {
      $s = "(DisplayConfigGetDeviceInfo type $Type rc=$rc)"
    } else {
      $s = ([Runtime.InteropServices.Marshal]::PtrToStringUni([IntPtr]::Add($buf, $StrOff), $Chars)).Split([char]0)[0]
    }
  } finally {
    [Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
  }
  $script:NameCache[$key] = $s
  return $s
}

# 模式下标只在越界检查与类型都对时才用：QDC_ALL_PATHS 里不活动的路径下标是 INVALID。
function Get-PathRecords([byte[]]$PathBytes, [byte[]]$ModeBytes, [uint32]$PathCount, [uint32]$ModeCount) {
  $records = [Collections.Generic.List[object]]::new()
  for ($i = 0; $i -lt $PathCount; $i++) {
    $one = New-Object byte[] $PATH_BYTES
    [Array]::Copy($PathBytes, $i * $PATH_BYTES, $one, 0, $PATH_BYTES)
    $srcIdx = Get-U32 $one 12
    $tgtIdx = Get-U32 $one 32
    $srcValid = $false; $w = 0; $h = 0; $x = 0; $y = 0; $fmt = 0; $srcHex = ''
    if ($srcIdx -lt $ModeCount -and (Get-U32 $ModeBytes ($srcIdx * $MODE_BYTES)) -eq $MODE_TYPE_SOURCE) {
      $m = $srcIdx * $MODE_BYTES
      $srcValid = $true; $w = Get-U32 $ModeBytes ($m + 16); $h = Get-U32 $ModeBytes ($m + 20); $fmt = Get-U32 $ModeBytes ($m + 24)
      $x = Get-I32 $ModeBytes ($m + 28); $y = Get-I32 $ModeBytes ($m + 32)
      $srcHex = [Convert]::ToHexString($ModeBytes, [int]$m, $MODE_BYTES)
    }
    $tgtValid = $false; $tw = 0; $th = 0; $ttw = 0; $tth = 0; $tnum = 0; $tden = 0; $tscan = 0; $tgtHex = ''
    if ($tgtIdx -lt $ModeCount -and (Get-U32 $ModeBytes ($tgtIdx * $MODE_BYTES)) -eq $MODE_TYPE_TARGET) {
      $m = $tgtIdx * $MODE_BYTES
      $tgtValid = $true; $tw = Get-U32 $ModeBytes ($m + 40); $th = Get-U32 $ModeBytes ($m + 44)
      $tnum = Get-U32 $ModeBytes ($m + 32); $tden = Get-U32 $ModeBytes ($m + 36)
      $ttw = Get-U32 $ModeBytes ($m + 48); $tth = Get-U32 $ModeBytes ($m + 52); $tscan = Get-U32 $ModeBytes ($m + 60)
      $tgtHex = [Convert]::ToHexString($ModeBytes, [int]$m, $MODE_BYTES)
    }
    $sourceId = Get-U32 $one 8
    $targetId = Get-U32 $one 28
    $adapterPath = Get-DeviceInfoText $one 20 0 $GET_ADAPTER_NAME 276 20 128
    $records.Add([pscustomobject]@{
      Index = $i
      Raw = $one
      Active = ((Get-U32 $one 68) -band $DISPLAYCONFIG_PATH_ACTIVE) -ne 0
      TargetAvailable = (Get-U32 $one 60) -ne 0
      SourceLuid = Format-Luid (Get-U32 $one 0) (Get-U32 $one 4)
      AdapterLuid = Format-Luid (Get-U32 $one 20) (Get-U32 $one 24)
      SourceId = $sourceId
      TargetId = $targetId
      SourceModeIdx = $srcIdx
      TargetModeIdx = $tgtIdx
      OutputTechnology = Get-OutputTechnologyName (Get-U32 $one 36)
      Rotation = Get-U32 $one 40
      Scaling = Get-U32 $one 44
      Refresh = Format-Rational (Get-U32 $one 48) (Get-U32 $one 52)
      ScanLine = Get-U32 $one 56
      SourceModeValid = $srcValid; Width = $w; Height = $h; PixelFormat = $fmt; PositionX = $x; PositionY = $y
      SourceModeHex = $srcHex
      TargetModeValid = $tgtValid; TargetWidth = $tw; TargetHeight = $th
      TargetTotalWidth = $ttw; TargetTotalHeight = $tth
      TargetRefreshNum = $tnum; TargetRefreshDen = $tden; TargetScanLine = $tscan
      TargetModeHex = $tgtHex
      GdiName = Get-DeviceInfoText $one 0 $sourceId $GET_SOURCE_NAME 84 20 32
      MonitorName = Get-DeviceInfoText $one 20 $targetId $GET_TARGET_NAME 420 36 64
      MonitorPath = Get-DeviceInfoText $one 20 $targetId $GET_TARGET_NAME 420 164 128
      AdapterPath = $adapterPath
      IsRk = [bool]($Match -and $adapterPath -match $Match)
    })
  }
  return , $records.ToArray()
}

# 拍一份快照：原始路径与模式字节拷进托管数组后立即释放非托管内存。Result 非 0 时 Records 为空。
function Get-Snapshot([uint32]$Flags) {
  $rc = 0
  for ($try = 0; $try -lt 3; $try++) {
    $np = [uint32]0
    $nm = [uint32]0
    $rc = [RkTopoNative]::GetDisplayConfigBufferSizes($Flags, [ref]$np, [ref]$nm)
    if ($rc -ne 0) { break }
    $pp = [Runtime.InteropServices.Marshal]::AllocHGlobal([int]([Math]::Max(1, [int]$np) * $PATH_BYTES))
    $pm = [Runtime.InteropServices.Marshal]::AllocHGlobal([int]([Math]::Max(1, [int]$nm) * $MODE_BYTES))
    $pt = [IntPtr]::Zero
    if ($Flags -band $QDC_DATABASE_CURRENT) { $pt = [Runtime.InteropServices.Marshal]::AllocHGlobal(4) }
    try {
      $rc = [RkTopoNative]::QueryDisplayConfig($Flags, [ref]$np, $pp, [ref]$nm, $pm, $pt)
      if ($rc -eq 122) { continue }
      if ($rc -ne 0) { break }
      $pb = New-Object byte[] ([int]$np * $PATH_BYTES)
      $mb = New-Object byte[] ([int]$nm * $MODE_BYTES)
      if ($pb.Length) { [Runtime.InteropServices.Marshal]::Copy($pp, $pb, 0, $pb.Length) }
      if ($mb.Length) { [Runtime.InteropServices.Marshal]::Copy($pm, $mb, 0, $mb.Length) }
      $topo = [uint32]0
      if ($pt -ne [IntPtr]::Zero) { $topo = [BitConverter]::ToUInt32([BitConverter]::GetBytes([Runtime.InteropServices.Marshal]::ReadInt32($pt)), 0) }
      return [pscustomobject]@{
        Result = 0; PathCount = $np; ModeCount = $nm; ModeBytes = $mb; TopologyId = $topo
        Records = (Get-PathRecords $pb $mb $np $nm)
      }
    } finally {
      [Runtime.InteropServices.Marshal]::FreeHGlobal($pp)
      [Runtime.InteropServices.Marshal]::FreeHGlobal($pm)
      if ($pt -ne [IntPtr]::Zero) { [Runtime.InteropServices.Marshal]::FreeHGlobal($pt) }
    }
  }
  return [pscustomobject]@{ Result = $rc; PathCount = 0; ModeCount = 0; ModeBytes = $null; TopologyId = 0; Records = @() }
}

# ---- 打印 -------------------------------------------------------------------------------------------------------------
function Format-Pos([object]$P) { if ($P.SourceModeValid) { return ('({0},{1})' -f $P.PositionX, $P.PositionY) } else { return 'n/a' } }

function Format-PathLine([object]$P) {
  $mode = if ($P.SourceModeValid) { '{0}x{1}' -f $P.Width, $P.Height } else { 'n/a' }
  $tmode = if ($P.TargetModeValid) { '{0}x{1}' -f $P.TargetWidth, $P.TargetHeight } else { 'n/a' }
  return ('path[{0}] rk={1} adapter={2} source={3} target={4} active={5} available={6} output={7} position={8} mode={9} targetMode={10} refresh={11} gdi={12}' -f
    $P.Index, (YesNo $P.IsRk), $P.AdapterLuid, $P.SourceId, $P.TargetId, $P.Active, $P.TargetAvailable, $P.OutputTechnology,
    (Format-Pos $P), $mode, $tmode, $P.Refresh, $P.GdiName)
}

# 本驱动的路径全打。别的适配器只打活动的或目标可用的：虚拟显示器一类的适配器每个源配每个目标都有一条路径
# （电脑上一个适配器 100 条），全打会把本驱动的几行淹掉；没打的按适配器记个数。
function Write-Paths([object]$Snap, [string]$Tag) {
  Say ('{0}: paths={1} modes={2}' -f $Tag, $Snap.PathCount, $Snap.ModeCount)
  $skipped = [ordered]@{}
  foreach ($p in $Snap.Records) {
    if (-not ($p.IsRk -or $p.Active -or $p.TargetAvailable)) {
      $skipped[$p.AdapterLuid] = 1 + $(if ($skipped.Contains($p.AdapterLuid)) { $skipped[$p.AdapterLuid] } else { 0 })
      continue
    }
    Say (Format-PathLine $p)
    Say ('path[{0}]   monitor="{1}" monitorPath={2}' -f $p.Index, $p.MonitorName, $p.MonitorPath)
  }
  foreach ($k in $skipped.Keys) { Say ('adapter {0}: {1} inactive path(s) with targetAvailable=False not listed' -f $k, $skipped[$k]) }
}

# 适配器一行一个：设备路径只在这里打一次，路径行里只写 LUID。
function Write-Adapters([object]$Snap) {
  $seen = [ordered]@{}
  foreach ($p in $Snap.Records) {
    if ($seen.Contains($p.AdapterLuid)) { $seen[$p.AdapterLuid].N++ }
    else { $seen[$p.AdapterLuid] = [pscustomobject]@{ P = $p; N = 1 } }
  }
  foreach ($k in $seen.Keys) {
    $e = $seen[$k]
    Say ('adapter {0} rk={1} paths={2} adapterPath={3}' -f $k, (YesNo $e.P.IsRk), $e.N, $e.P.AdapterPath)
  }
}

# 本驱动的适配器：路径里适配器设备路径匹配 -Match 的 LUID。正好一个才算找到。
function Find-RkAdapter([object]$Snap) {
  $luids = @($Snap.Records | Where-Object { $_.IsRk } | ForEach-Object { $_.AdapterLuid } | Select-Object -Unique)
  return [pscustomobject]@{ Luids = $luids; Luid = $(if ($luids.Count -eq 1) { $luids[0] } else { '' }) }
}

function Say-NoAdapter([object]$Found) {
  if ($Found.Luids.Count -eq 0) {
    Say ("ERROR: no $Match adapter: no path in QDC_ALL_PATHS has an adapter device path matching '{0}' (driver not installed, display path off, or not the board)" -f $Match)
  } else {
    Say ('ERROR: {0} adapters match {1} ({2}); expected one' -f $Found.Luids.Count, $Match, ($Found.Luids -join ', '))
  }
}

# 每个目标一行：能接哪些源、现在接哪个源、在哪、显示器设备路径。上板判据看这里有没有目标 0、目标 1 与目标 2。
# 路径的目标是不是驱动的第 Child 个子设备（纯函数；规则与依据见文件头"计划里的目标号"一条）。
function Test-TargetChild([object]$Rec, [uint32]$Child) {
  $id = [uint32]$Rec.TargetId
  if ($id -eq $Child) { return $true }
  if (($id -band 0xFF000000) -eq 0 -or ($id -band 0x00FFFFFF) -ne $Child) { return $false }
  return [bool]("$($Rec.MonitorPath)" -match ('(?i)[&#]UID{0}#' -f $Child))
}

function Write-RkTargets([object]$Snap, [string]$Luid) {
  $rk = @($Snap.Records | Where-Object { $_.IsRk -and $_.AdapterLuid -eq $Luid })
  $tids = @($rk | ForEach-Object { $_.TargetId } | Sort-Object -Unique)
  Say ('rk adapter {0}: {1} target(s) in QDC_ALL_PATHS: {2}' -f $Luid, $tids.Count, ($tids -join ', '))
  foreach ($t in $tids) {
    $ps = @($rk | Where-Object { $_.TargetId -eq $t })
    $act = @($ps | Where-Object { $_.Active })
    $srcs = ($ps | ForEach-Object { $_.SourceId } | Sort-Object -Unique) -join ','
    $now = if ($act.Count) { 'source={0} position={1} mode={2}x{3}' -f $act[0].SourceId, (Format-Pos $act[0]), $act[0].Width, $act[0].Height } else { 'source=none' }
    # 带高位的目标号另写它对应的子设备号（child=），脚本按它把这一行认成目标 0、1 或 2
    $child = @(0, 1, 2 | Where-Object { [uint32]$t -ne [uint32]$_ -and (Test-TargetChild $ps[0] ([uint32]$_)) }) | Select-Object -First 1
    $childText = if ($null -ne $child) { ' child={0}' -f $child } else { '' }
    Say ('rk target {0}: available={1} active={2} {3} sources={4} output={5} monitor="{6}" monitorPath={7}{8}' -f
      $t, $ps[0].TargetAvailable, [bool]$act.Count, $now, $srcs, $ps[0].OutputTechnology, $ps[0].MonitorName, $ps[0].MonitorPath, $childText)
  }
  if (-not (@($rk | Where-Object { Test-TargetChild $_ 2 }).Count)) {
    Say 'rk target 2: not present in QDC_ALL_PATHS (DP not reported, not connected, or the OS has no path to it)'
  }
}

# 数据库当前拓扑（QDC_DATABASE_CURRENT：数据库里为当前连着的这组显示器记的配置，下次同一组出现时系统按它点亮）。
function Write-Db {
  $db = Get-Snapshot $QDC_DATABASE_CURRENT
  if ($db.Result -ne 0) { Say ('QueryDisplayConfig(DATABASE_CURRENT) rc={0} ({1})' -f $db.Result, (Get-RcText $db.Result)); return }
  Say ('dbTopology={0} paths={1}' -f (Get-TopologyName $db.TopologyId), $db.PathCount)
  foreach ($p in $db.Records) {
    $mode = if ($p.SourceModeValid) { '{0}x{1}' -f $p.Width, $p.Height } else { 'n/a' }
    Say ('db path[{0}] rk={1} adapter={2} source={3} target={4} position={5} mode={6}' -f
      $p.Index, (YesNo $p.IsRk), $p.AdapterLuid, $p.SourceId, $p.TargetId, (Format-Pos $p), $mode)
  }
}

function Write-Active([string]$Tag) {
  $act = Get-Snapshot $QDC_ONLY_ACTIVE_PATHS
  if ($act.Result -ne 0) { Say ('QueryDisplayConfig(ONLY_ACTIVE_PATHS) rc={0} ({1})' -f $act.Result, (Get-RcText $act.Result)); return $act }
  Say ('-- active paths {0}: {1} --' -f $Tag, $act.PathCount)
  foreach ($p in $act.Records) { Say ('active ' + (Format-PathLine $p)) }
  return $act
}

# APPLY 返回之后核两次活动路径：1.5 s 一次，$SettleMs 再一次。Pixio 从无信号收到信号约 1.3～1.6 s 后自己把 HPD 拉低
# 约 0.65 s；这一下被报成断开时，系统在 APPLY 返回约 1.7 s 后提交不含它的拓扑（开发板实测），1.5 s 那一次可能早于这次提交。
# 驱动对出图时不超过 2 s 的拉低先压 2 s 再定，6 s 盖住"收到信号、拉低、压满 2 s、去抖与系统重新提交"整段。
$SettleMs = 6000
$script:ApplyWatch = $null
function Wait-Settled {
  if ($script:ApplyWatch) {
    $left = $SettleMs - [int]$script:ApplyWatch.ElapsedMilliseconds
    if ($left -gt 0) { Start-Sleep -Milliseconds $left }
  }
  return (Write-Active ('{0} ms after APPLY' -f $SettleMs))
}

# ---- 计划与要交的配置 -------------------------------------------------------------------------------------------------
# 计划的顺序就是交出去的路径顺序。extend 把目标 1 放第一条（它是当主屏的那块），然后目标 0、目标 2；
# clone 把目标 1 放第一条，两条路径都在 (0,0)。
function Get-Plan {
  switch ($Mode) {
    'extend' {
      $want = if ($TargetIds.Count) { $TargetIds } else { @(0, 1) }
      $s1 = if ($Swap) { 1 } else { 0 }
      $s0 = if ($Swap) { 0 } else { 1 }
      $order = @(1, 0, 2) | Where-Object { $want -contains $_ }
      $plan = [Collections.Generic.List[object]]::new()
      $i = 0
      foreach ($t in $order) {
        $s = switch ($t) { 0 { $s0 } 1 { $s1 } default { 2 } }
        $plan.Add([pscustomobject]@{ Source = [uint32]$s; Target = [uint32]$t; X = [int]($i * $Width); Y = 0 })
        $i++
      }
      return $plan.ToArray()
    }
    'clone' {
      return @(
        [pscustomobject]@{ Source = [uint32]0; Target = [uint32]1; X = 0; Y = 0 },
        [pscustomobject]@{ Source = [uint32]0; Target = [uint32]0; X = 0; Y = 0 })
    }
    'single' { return @([pscustomobject]@{ Source = [uint32]0; Target = [uint32]$Target; X = 0; Y = 0 }) }
  }
}

function Format-PlanEntry([object]$E) { return ('source {0} -> target {1} at ({2},{3})' -f $E.Source, $E.Target, $E.X, $E.Y) }

# 按计划从 QDC_ALL_PATHS 里取路径、填模式（规则见文件头）。同一 (源, 目标) 有多条时取最靠前的
# （learn: QueryDisplayConfig 按优先级排路径）。找不到就返回 $null 并打出本驱动现有的路径。
function New-Supply([object]$Snap, [string]$Luid, [object[]]$Plan) {
  $rk = @($Snap.Records | Where-Object { $_.IsRk -and $_.AdapterLuid -eq $Luid })
  $chosen = [Collections.Generic.List[object]]::new()
  foreach ($e in $Plan) {
    $rec = @($rk | Where-Object { $_.SourceLuid -eq $Luid -and $_.SourceId -eq $e.Source -and $_.TargetId -eq $e.Target }) | Select-Object -First 1
    if (-not $rec) {
      $rec = @($rk | Where-Object { $_.SourceLuid -eq $Luid -and $_.SourceId -eq $e.Source -and (Test-TargetChild $_ $e.Target) }) | Select-Object -First 1
      if ($rec) { Say ('target {0}: taken as the path with target id {1} (0x{1:X8}); its monitor path carries UID{0}' -f $e.Target, $rec.TargetId) }
    }
    if (-not $rec) {
      Say ('ERROR: no path source={0} -> target={1} on adapter {2} in QDC_ALL_PATHS; {3} path(s) of this adapter:' -f $e.Source, $e.Target, $Luid, $rk.Count)
      foreach ($p in $rk) { Say ('  ' + (Format-PathLine $p)) }
      return $null
    }
    $chosen.Add([pscustomobject]@{ E = $e; R = $rec })
  }

  $modes = [Collections.Generic.List[byte[]]]::new()
  $modeText = [Collections.Generic.List[string]]::new()
  $srcIdx = @{}
  $srcFrom = @{}
  # 第一遍：每个源一份源模式，一个源只放一份。先扫完带源模式下标的路径再新建：复制时同源的两条路径
  # 只要有一条带着下标，就用现成的那份。
  foreach ($pass in 'existing', 'new') {
    foreach ($c in $chosen) {
      $r = $c.R; $e = $c.E; $key = [string]$e.Source
      if ($srcIdx.ContainsKey($key) -or ($pass -eq 'existing' -and -not $r.SourceModeValid)) { continue }
      $m = New-Object byte[] $MODE_BYTES
      if ($pass -eq 'existing') {
        [Array]::Copy($Snap.ModeBytes, [int]($r.SourceModeIdx * $MODE_BYTES), $m, 0, $MODE_BYTES)
        $was = 'from the path to target {0}: was {1}x{2} at ({3},{4})' -f $e.Target, $r.Width, $r.Height, $r.PositionX, $r.PositionY
      } else {
        # adapterId 取路径里源的 adapterId（PATH_INFO 偏移 0）。
        Set-U32 $m 0 $MODE_TYPE_SOURCE
        Set-U32 $m 4 $e.Source
        [Array]::Copy($r.Raw, 0, $m, 8, 8)
        Set-U32 $m 24 $PIXELFORMAT_32BPP
        $was = 'new: source {0} is not in use, no source mode index in QDC_ALL_PATHS' -f $e.Source
      }
      Set-U32 $m 16 ([uint32]$Width)
      Set-U32 $m 20 ([uint32]$Height)
      Set-I32 $m 28 ([int]$e.X)
      Set-I32 $m 32 ([int]$e.Y)
      $srcIdx[$key] = $modes.Count
      $srcFrom[$key] = $e.Target
      $modeText.Add(('mode[{0}] source id={1} {2}x{3} pixelFormat={4} position=({5},{6}) ({7})' -f
        $modes.Count, $e.Source, $Width, $Height, (Get-U32 $m 24), $e.X, $e.Y, $was))
      $modes.Add($m)
    }
  }
  # 第二遍：路径。每条路径都指向它那个源的源模式（第一遍已给每个源放了一份），目标模式因此可以交。
  # 目标模式只在路径带着目标模式下标、有效大小等于请求的宽高时原样交。
  # QDC_ALL_PATHS 里目标正在用时，它的不活动路径也带着这个目标的模式下标（电脑上实测）。
  $paths = [Collections.Generic.List[byte[]]]::new()
  $pathText = [Collections.Generic.List[string]]::new()
  $n = 0
  foreach ($c in $chosen) {
    $r = $c.R; $e = $c.E; $key = [string]$e.Source
    $path = [byte[]]$r.Raw.Clone()
    Set-U32 $path 12 ([uint32]$srcIdx[$key])
    $sText = if ($srcFrom[$key] -eq $e.Target) { "mode[$($srcIdx[$key])]" } else { "mode[$($srcIdx[$key])] (same source as target $($srcFrom[$key]))" }
    $tgtW = 0; $tgtH = 0
    $keepTarget = $r.TargetModeValid -and ($KeepTargetModes -or ($r.TargetWidth -eq $Width -and $r.TargetHeight -eq $Height))
    if ($keepTarget) {
      $m = New-Object byte[] $MODE_BYTES
      [Array]::Copy($Snap.ModeBytes, [int]($r.TargetModeIdx * $MODE_BYTES), $m, 0, $MODE_BYTES)
      Set-U32 $path 32 ([uint32]$modes.Count)
      $tgtW = Get-U32 $m 40; $tgtH = Get-U32 $m 44
      $tText = "mode[$($modes.Count)]"
      $modeText.Add(('mode[{0}] target id={1} activeSize={2}x{3} totalSize={4}x{5} vsync={6}Hz (current mode of target {1})' -f
        $modes.Count, $e.Target, $tgtW, $tgtH, (Get-U32 $m 48), (Get-U32 $m 52), (Format-Rational (Get-U32 $m 32) (Get-U32 $m 36))))
      $modes.Add($m)
    } else {
      Set-U32 $path 32 $IDX_INVALID
      $why = if (-not $r.TargetModeValid) { 'no target mode index in QDC_ALL_PATHS' }
             else { 'current target mode {0}x{1} is not {2}x{3}' -f $r.TargetWidth, $r.TargetHeight, $Width, $Height }
      $tText = "INVALID ($why)"
    }
    # clone 与带 -KeepTargetModes 的 extend：同尺寸交 identity（系统对同尺寸只接受它），宽高不等交 -Scaling 选的那一档（缺省 aspect）。
    $pathScaling = $SCALING_IDENTITY
    $setScaling = $Mode -eq 'clone' -or ($Mode -eq 'extend' -and $KeepTargetModes)
    if (-not $setScaling) { $pathScaling = $r.Scaling }
    if ($setScaling -and $keepTarget -and ($tgtW -ne $Width -or $tgtH -ne $Height)) {
      $pathScaling = switch ($Scaling) {
        'identity' { $SCALING_IDENTITY }
        'centered' { $SCALING_CENTERED }
        'stretched' { $SCALING_STRETCHED }
        default { $SCALING_ASPECT }
      }
    }
    if ($setScaling) { Set-U32 $path 44 ([uint32]$pathScaling) }
    Set-U32 $path 68 ((Get-U32 $path 68) -bor $DISPLAYCONFIG_PATH_ACTIVE)
    $paths.Add($path)
    $pathText.Add(('path[{0}] adapter={1} source={2} -> target={3} want=({4},{5}) was: active={6} available={7} output={8} rotation={9} scaling={10} refresh={11} scanline={12}; sourceMode={13} targetMode={14}; suppliedScaling={15}' -f
      $n, $Luid, $e.Source, $e.Target, $e.X, $e.Y, $r.Active, $r.TargetAvailable, $r.OutputTechnology, $r.Rotation, $r.Scaling, $r.Refresh, $r.ScanLine, $sText, $tText, $pathScaling))
    $n++
  }
  return [pscustomobject]@{
    Chosen = $chosen.ToArray(); Paths = $paths; Modes = $modes; PathText = $pathText; ModeText = $modeText
    SourceSupplied = $srcIdx; Note = ''
  }
}

# 退一步的配置（规则见文件头）：路径照抄，模式下标全标 INVALID，不交模式数组。没交源模式，核对时不核宽高。
function New-RetrySupply([object]$Sup) {
  $paths = [Collections.Generic.List[byte[]]]::new()
  $pathText = [Collections.Generic.List[string]]::new()
  for ($i = 0; $i -lt $Sup.Paths.Count; $i++) {
    $p = [byte[]]$Sup.Paths[$i].Clone()
    Set-U32 $p 12 $IDX_INVALID
    Set-U32 $p 32 $IDX_INVALID
    $paths.Add($p)
    $pathText.Add(($Sup.PathText[$i] -replace '; sourceMode=.*$', '; sourceMode=INVALID targetMode=INVALID'))
  }
  return [pscustomobject]@{
    Chosen = $Sup.Chosen; Paths = $paths; Modes = [Collections.Generic.List[byte[]]]::new(); PathText = $pathText
    ModeText = [Collections.Generic.List[string]]::new(); SourceSupplied = @{}
    Note = 'retry: same paths, every source and target mode INVALID, no mode array: the system fills the modes and the positions'
  }
}

function Write-Supply([object]$Sup) {
  Say ('supply: {0} path(s), {1} mode(s); VALIDATE flags=0x{2:X} (SUPPLIED|ALLOW_CHANGES|VALIDATE), APPLY flags=0x{3:X} (SUPPLIED|ALLOW_CHANGES|APPLY|SAVE_TO_DATABASE)' -f
    $Sup.Paths.Count, $Sup.Modes.Count, $SDC_VALIDATE_FLAGS, $SDC_APPLY_FLAGS)
  foreach ($t in $Sup.PathText) { Say "supply $t" }
  foreach ($t in $Sup.ModeText) { Say "supply $t" }
  if ($Sup.Note) { Say "supply NOTE: $($Sup.Note)" }
  foreach ($c in $Sup.Chosen) {
    if (-not $c.R.TargetAvailable) { Say ('supply WARNING: target {0} reports targetAvailable=False; the system is likely to reject this path' -f $c.E.Target) }
  }
}

# 唯一一个调 SetDisplayConfig 的地方：-DryRun 下带 APPLY 的调用直接抛（调用方已经在 VALIDATE 后返回，这里是第二道闸）。
function Invoke-Sdc([uint32]$NumPaths, [IntPtr]$Paths, [uint32]$NumModes, [IntPtr]$Modes, [uint32]$Flags) {
  if ($DryRun -and ($Flags -band $SDC_APPLY)) { throw ('internal error: SetDisplayConfig APPLY (flags=0x{0:X}) under -DryRun' -f $Flags) }
  return [RkTopoNative]::SetDisplayConfig($NumPaths, $Paths, $NumModes, $Modes, $Flags)
}

# 先 VALIDATE；-DryRun 到此为止；再 APPLY | SAVE_TO_DATABASE。两次调用交的是同一份字节。返回 VALIDATE 的返回码。
function Invoke-Supplied([object]$Sup) {
  $np = $Sup.Paths.Count
  $nm = $Sup.Modes.Count
  $pathPtr = [Runtime.InteropServices.Marshal]::AllocHGlobal($PATH_BYTES * $np)
  $modePtr = if ($nm) { [Runtime.InteropServices.Marshal]::AllocHGlobal($MODE_BYTES * $nm) } else { [IntPtr]::Zero }
  try {
    for ($i = 0; $i -lt $np; $i++) { [Runtime.InteropServices.Marshal]::Copy($Sup.Paths[$i], 0, [IntPtr]::Add($pathPtr, $i * $PATH_BYTES), $PATH_BYTES) }
    for ($i = 0; $i -lt $nm; $i++) { [Runtime.InteropServices.Marshal]::Copy($Sup.Modes[$i], 0, [IntPtr]::Add($modePtr, $i * $MODE_BYTES), $MODE_BYTES) }
    $rcV = [int](Invoke-Sdc ([uint32]$np) $pathPtr ([uint32]$nm) $modePtr $SDC_VALIDATE_FLAGS)
    $script:RcV = if ($script:RcV -eq 'none') { "$rcV" } else { "$($script:RcV),$rcV" }
    SayT ('SetDisplayConfig(SUPPLIED|ALLOW_CHANGES|VALIDATE flags=0x{0:X}) rc={1} ({2})' -f $SDC_VALIDATE_FLAGS, $rcV, (Get-RcText $rcV))
    if ($rcV -ne 0 -or $DryRun) { return $rcV }
    $rcA = [int](Invoke-Sdc ([uint32]$np) $pathPtr ([uint32]$nm) $modePtr $SDC_APPLY_FLAGS)
    $script:ApplyWatch = [Diagnostics.Stopwatch]::StartNew()
    $script:RcA = "$rcA"
    SayT ('SetDisplayConfig(SUPPLIED|ALLOW_CHANGES|APPLY|SAVE_TO_DATABASE flags=0x{0:X}) rc={1} ({2})' -f $SDC_APPLY_FLAGS, $rcA, (Get-RcText $rcA))
    return $rcV
  } finally {
    [Runtime.InteropServices.Marshal]::FreeHGlobal($pathPtr)
    if ($modePtr -ne [IntPtr]::Zero) { [Runtime.InteropServices.Marshal]::FreeHGlobal($modePtr) }
  }
}

# 重查后的活动路径与计划逐条比，返回不一致的描述（空 = 一致）。位置按计划核；宽高只核交了源模式的源，
# 标 INVALID 的由系统挑，不算不一致。
function Get-VerifyProblems([object]$After, [string]$Luid, [object]$Sup) {
  $act = @($After.Records | Where-Object { $_.Active })
  $bad = [Collections.Generic.List[string]]::new()
  foreach ($c in $Sup.Chosen) {
    $e = $c.E
    $onT = @($act | Where-Object { $_.AdapterLuid -eq $Luid -and (Test-TargetChild $_ $e.Target) })
    if ($onT.Count -eq 0) { $bad.Add(('target {0} is not active (wanted {1})' -f $e.Target, (Format-PlanEntry $e))); continue }
    $hit = @($onT | Where-Object { $_.SourceId -eq $e.Source })
    if ($hit.Count -eq 0) {
      $bad.Add(('target {0} is on source {1}, wanted source {2}' -f $e.Target, (($onT | ForEach-Object { $_.SourceId }) -join '/'), $e.Source))
      continue
    }
    $a = $hit[0]
    if (-not $a.SourceModeValid) { $bad.Add(('target {0}: the active path has no source mode in the query' -f $e.Target)); continue }
    if ($a.PositionX -ne $e.X -or $a.PositionY -ne $e.Y) {
      $bad.Add(('target {0} (source {1}) is at ({2},{3}), wanted ({4},{5})' -f $e.Target, $e.Source, $a.PositionX, $a.PositionY, $e.X, $e.Y))
    }
    if ($Sup.SourceSupplied.ContainsKey([string]$e.Source) -and ($a.Width -ne $Width -or $a.Height -ne $Height)) {
      $bad.Add(('target {0} (source {1}) source mode is {2}x{3}, supplied {4}x{5}' -f $e.Target, $e.Source, $a.Width, $a.Height, $Width, $Height))
    }
  }
  foreach ($a in $act) {
    $planned = @($Sup.Chosen | Where-Object { $a.AdapterLuid -eq $Luid -and (Test-TargetChild $a $_.E.Target) })
    if ($planned.Count -eq 0) {
      $bad.Add(('extra active path: rk={0} adapter={1} source={2} target={3} position={4} gdi={5}' -f
        (YesNo $a.IsRk), $a.AdapterLuid, $a.SourceId, $a.TargetId, (Format-Pos $a), $a.GdiName))
    }
  }
  return , $bad.ToArray()
}

# ---- 检测（detect） ----------------------------------------------------------------------------------------------------
# 一条活动路径里检测前后要相同的字段写成一句：源号、源模式（宽高与位置）、目标模式（有效大小与刷新率）、旋转与缩放。
function Format-DetectEntry([object]$R) {
  $src = if ($R.SourceModeValid) { '{0}x{1} at ({2},{3})' -f $R.Width, $R.Height, $R.PositionX, $R.PositionY } else { 'no source mode' }
  $tgt = if ($R.TargetModeValid) { '{0}x{1} {2}/{3} Hz' -f $R.TargetWidth, $R.TargetHeight, $R.TargetRefreshNum, $R.TargetRefreshDen } else { 'no target mode' }
  return ('target {0} source {1} {2}, target mode {3}, rotation {4}, scaling {5}' -f $R.TargetId, $R.SourceId, $src, $tgt, $R.Rotation, $R.Scaling)
}

# 检测前后的活动路径逐条比（纯函数，自测从 AST 取出）：按"适配器 LUID + 目标号"配对，Format-DetectEntry 的字段
# 要逐字相同；少了的、多出来的各记一条。返回问题列表（英文，一条一句）；空表 = 拓扑与模式都没变。
function Get-DetectProblems([object[]]$Before, [object[]]$After) {
  $bad = [Collections.Generic.List[string]]::new()
  $left = [ordered]@{}
  foreach ($a in @($After)) { $left[('{0}/{1}' -f $a.AdapterLuid, $a.TargetId)] = $a }
  foreach ($b in @($Before)) {
    $k = '{0}/{1}' -f $b.AdapterLuid, $b.TargetId
    if (-not $left.Contains($k)) {
      $bad.Add(('adapter {0} target {1} is no longer active; it was: {2}' -f $b.AdapterLuid, $b.TargetId, (Format-DetectEntry $b)))
      continue
    }
    $was = Format-DetectEntry $b
    $now = Format-DetectEntry $left[$k]
    $left.Remove($k)
    if ($was -cne $now) { $bad.Add(('adapter {0} changed: {1} -> {2}' -f $b.AdapterLuid, $was, $now)) }
  }
  foreach ($k in @($left.Keys)) {
    $bad.Add(('adapter {0} has an extra active path after the poll: {1}' -f $left[$k].AdapterLuid, (Format-DetectEntry $left[$k])))
  }
  return , $bad.ToArray()
}

function Write-DetectPaths([object[]]$Records, [string]$Tag) {
  foreach ($r in $Records) { Say ('{0} rk={1} adapter {2}: {3}' -f $Tag, (YesNo $r.IsRk), $r.AdapterLuid, (Format-DetectEntry $r)) }
}

function Invoke-Detect {
  $before = Get-Snapshot $QDC_ONLY_ACTIVE_PATHS
  if ($before.Result -ne 0) {
    Say ('ERROR: QueryDisplayConfig(ONLY_ACTIVE_PATHS) rc={0} ({1})' -f $before.Result, (Get-RcText $before.Result))
    Say-Result 'skipped'
    return 1
  }
  $act0 = @($before.Records)
  Say ('-- active paths before the poll: {0} --' -f $act0.Count)
  Write-DetectPaths $act0 'before'
  $rk = @($act0 | Where-Object { $_.IsRk })
  Say ('poll: D3DKMTPollDisplayChildren hAdapter 0x0 flags 0x{0:X} (synchronous, all adapters, interruptible: the Detect button of the display settings)' -f $POLL_DETECT_FLAGS)
  if (-not $rk.Count) {
    if (-not $script:IsBoard) {
      Say ('NOTE: no active path of a {0} adapter on this computer; nothing was called' -f $Match)
      Say-Result 'skipped'
      return 0
    }
    Say ("ERROR: no active path of a $Match adapter: a detect here would not reach this driver with a display to keep")
    Say-Result 'skipped'
    return 2
  }
  if ($DryRun) {
    Say 'DRY RUN: D3DKMTPollDisplayChildren not called, nothing changed'
    Say-Result 'skipped'
    return 0
  }
  $req = New-Object 'RkTopoNative+PollDisplayChildren'
  $req.hAdapter = 0
  $req.Flags = $POLL_DETECT_FLAGS
  SayT 'poll: calling D3DKMTPollDisplayChildren'
  $st = [RkTopoNative]::D3DKMTPollDisplayChildren([ref]$req)
  $script:RcPoll = '0x{0:X8}' -f $st
  SayT ('poll: D3DKMTPollDisplayChildren returned {0}' -f $script:RcPoll)
  if ($st -ne 0) {
    Say ('ERROR: D3DKMTPollDisplayChildren returned {0}: the detect request did not go through' -f $script:RcPoll)
    Say-Result 'skipped'
    return 1
  }
  # 与 APPLY 之后同一个等待（$SettleMs）：检测之后系统若因显示器事件重新提交拓扑，这段时间盖住提交与显示器的反应。
  Start-Sleep -Milliseconds $SettleMs
  $after = Get-Snapshot $QDC_ONLY_ACTIVE_PATHS
  if ($after.Result -ne 0) {
    Say ('ERROR: QueryDisplayConfig(ONLY_ACTIVE_PATHS) after the poll rc={0} ({1})' -f $after.Result, (Get-RcText $after.Result))
    Say-Result 'skipped'
    return 1
  }
  $act1 = @($after.Records)
  Say ('-- active paths {0} ms after the poll: {1} --' -f $SettleMs, $act1.Count)
  Write-DetectPaths $act1 'after'
  $bad = Get-DetectProblems $act0 $act1
  if (-not $bad.Count) {
    SayT ('VERIFY ok: {0} active path(s), {1} of the driver, keep their source, position, modes, rotation and scaling {2} ms after the poll' -f $act1.Count, $rk.Count, $SettleMs)
    Say-Result 'ok'
    return 0
  }
  SayT ('VERIFY mismatch: {0} problem(s)' -f $bad.Count)
  foreach ($b in $bad) { Say "VERIFY mismatch: $b" }
  Say-Result 'mismatch'
  return 3
}

# ---- 保存与恢复（save / restore） -------------------------------------------------------------------------------------
# 保存的 JSON 只记本驱动活动路径的字段。适配器只记设备路径：LUID 在重启后会变，恢复时按设备路径重新匹配。
function Get-TopoField([object]$Obj, [string]$Name) {
  if ($null -eq $Obj) { return $null }
  if ($Obj -is [System.Collections.IDictionary]) {
    if ($Obj.Contains($Name)) { return $Obj[$Name] }
    return $null
  }
  $p = $Obj.PSObject.Properties[$Name]
  if ($null -eq $p) { return $null }
  return $p.Value
}

function Format-TopoEntry([object]$E) {
  $rn = [uint32](Get-TopoField $E 'refreshNumerator')
  $rd = [uint32](Get-TopoField $E 'refreshDenominator')
  return ('source {0} -> target {1} at ({2},{3}) mode={4}x{5} pixelFormat={6} targetMode={7}x{8} refresh={9}' -f
    (Get-TopoField $E 'sourceId'), (Get-TopoField $E 'targetId'),
    (Get-TopoField $E 'positionX'), (Get-TopoField $E 'positionY'),
    (Get-TopoField $E 'sourceWidth'), (Get-TopoField $E 'sourceHeight'), (Get-TopoField $E 'pixelFormat'),
    (Get-TopoField $E 'targetActiveWidth'), (Get-TopoField $E 'targetActiveHeight'), (Format-Rational $rn $rd))
}

# 一条活动路径写成 JSON 的一项。字段名与 restore 读的一致。
function New-TopoPathEntry([object]$R) {
  return [ordered]@{
    adapterPath = $R.AdapterPath
    sourceId = $R.SourceId
    targetId = $R.TargetId
    positionX = $R.PositionX
    positionY = $R.PositionY
    sourceModeValid = $R.SourceModeValid
    sourceWidth = $R.Width
    sourceHeight = $R.Height
    pixelFormat = $R.PixelFormat
    targetModeValid = $R.TargetModeValid
    targetActiveWidth = $R.TargetWidth
    targetActiveHeight = $R.TargetHeight
    targetTotalWidth = $R.TargetTotalWidth
    targetTotalHeight = $R.TargetTotalHeight
    refreshNumerator = $R.TargetRefreshNum
    refreshDenominator = $R.TargetRefreshDen
    scanLineOrdering = $R.TargetScanLine
    sourceModeHex = $R.SourceModeHex
    targetModeHex = $R.TargetModeHex
    # 路径的旋转与缩放（PATH_INFO 偏移 40、44）：restore 按它们交，不取恢复时 QDC_ALL_PATHS 里那条路径的现值
    # （Get-RestorePathTransform）。没有这两项的旧文件照样能恢复。
    rotation = $R.Rotation
    scaling = $R.Scaling
  }
}

# 写出的文件读回来与内存里的文档逐字段比。返回不一致的描述（空 = 一致）。
function Get-SaveVerifyProblems([object]$Doc, [object]$Back) {
  $bad = [Collections.Generic.List[string]]::new()
  if ((Get-TopoField $Back 'version') -ne (Get-TopoField $Doc 'version')) {
    $bad.Add(('version is {0}, wrote {1}' -f (Get-TopoField $Back 'version'), (Get-TopoField $Doc 'version')))
  }
  $a = Get-TopoField $Doc 'paths'; if ($null -eq $a) { $a = @() } else { $a = @($a) }
  $b = Get-TopoField $Back 'paths'; if ($null -eq $b) { $b = @() } else { $b = @($b) }
  if ($a.Count -ne $b.Count) {
    $bad.Add(('{0} path(s) read back, wrote {1}' -f $b.Count, $a.Count))
    return , $bad.ToArray()
  }
  $fields = @('adapterPath', 'sourceId', 'targetId', 'positionX', 'positionY', 'sourceModeValid', 'sourceWidth',
    'sourceHeight', 'pixelFormat', 'targetModeValid', 'targetActiveWidth', 'targetActiveHeight', 'targetTotalWidth',
    'targetTotalHeight', 'refreshNumerator', 'refreshDenominator', 'scanLineOrdering', 'sourceModeHex', 'targetModeHex',
    'rotation', 'scaling')
  for ($i = 0; $i -lt $a.Count; $i++) {
    foreach ($f in $fields) {
      $x = Get-TopoField $a[$i] $f
      $y = Get-TopoField $b[$i] $f
      if ([string]$x -ne [string]$y) { $bad.Add(('path[{0}].{1} is "{2}", wrote "{3}"' -f $i, $f, $y, $x)) }
    }
  }
  return , $bad.ToArray()
}

# restore 交的路径旋转与缩放（纯函数，自测从 AST 取出）。路径字节取自恢复时 QDC_ALL_PATHS 里同一 (源, 目标) 的那条，
# 它的旋转与缩放是现状的，不是文件的：开发板实测（12-24 第 1 批批末，VALIDATE 回 87）切片与 GPU 设备重启之后
# 源 1 接目标 0、1920x1080 的源模式拉伸到 3840x2160 的目标模式（内核日志 path 1->0 … scaling 3），文件要的源 0 → 目标 0、
# 源 1 → 目标 1 在现状里都是不活动的路径，原样拿它们的旋转与缩放去配文件里 3840x2160 → 3840x2160 的模式。所以：
#   旋转：文件有 1～4（DISPLAYCONFIG_ROTATION）时用文件的，否则现值是 1～4 时用现值，否则 1（IDENTITY）。
#   缩放：只在交了目标模式时定。源模式与目标模式有效区同尺寸（旋转 90/270 时宽高对调再比）交 IDENTITY（系统对同尺寸
#   只接受它，见文件头 clone 一条）；尺寸不同时取文件里不是 IDENTITY 的有效值，没有就取现值里不是 IDENTITY 的有效值，
#   再没有就交 ASPECT（缺省档，与 -Scaling 一致）。没交目标模式时缩放用文件的有效值，没有就照现值（与 New-Supply 一致）。
# 有效的缩放：1～5 与 128（DISPLAYCONFIG_SCALING 的 IDENTITY、CENTERED、STRETCHED、ASPECTRATIOCENTEREDMAX、CUSTOM、PREFERRED）。
function Get-RestorePathTransform([uint32]$RawRotation, [uint32]$RawScaling, [object]$Entry, [bool]$TargetSupplied) {
  $okRot = { param($v) $null -ne $v -and "$v" -match '^\d{1,9}$' -and [uint32]$v -ge 1 -and [uint32]$v -le 4 }
  $okScale = { param($v) $null -ne $v -and "$v" -match '^\d{1,9}$' -and (([uint32]$v -ge 1 -and [uint32]$v -le 5) -or [uint32]$v -eq 128) }
  $fRot = Get-TopoField $Entry 'rotation'
  $fScale = Get-TopoField $Entry 'scaling'
  $rot = if (& $okRot $fRot) { [uint32]$fRot } elseif (& $okRot $RawRotation) { $RawRotation } else { [uint32]1 }
  if (-not $TargetSupplied) {
    $sc = if (& $okScale $fScale) { [uint32]$fScale } else { $RawScaling }
    return [pscustomobject]@{ Rotation = $rot; Scaling = $sc; Why = 'no target mode supplied' }
  }
  $sw = [uint32](Get-TopoField $Entry 'sourceWidth'); $sh = [uint32](Get-TopoField $Entry 'sourceHeight')
  $tw = [uint32](Get-TopoField $Entry 'targetActiveWidth'); $th = [uint32](Get-TopoField $Entry 'targetActiveHeight')
  if ($rot -eq 2 -or $rot -eq 4) { $x = $tw; $tw = $th; $th = $x }
  if ($sw -eq $tw -and $sh -eq $th) {
    return [pscustomobject]@{ Rotation = $rot; Scaling = $SCALING_IDENTITY; Why = 'same size' }
  }
  if ((& $okScale $fScale) -and [uint32]$fScale -ne $SCALING_IDENTITY) { return [pscustomobject]@{ Rotation = $rot; Scaling = [uint32]$fScale; Why = 'from the file' } }
  if ((& $okScale $RawScaling) -and $RawScaling -ne $SCALING_IDENTITY) { return [pscustomobject]@{ Rotation = $rot; Scaling = $RawScaling; Why = 'current path' } }
  [pscustomobject]@{ Rotation = $rot; Scaling = $SCALING_ASPECT; Why = 'default aspect' }
}

# 按文件重建一份要交的配置。找不到适配器或路径时写原因并返回 $null。
# 适配器按设备路径认，LUID 取恢复时的：路径字节取自这次 QDC_ALL_PATHS，源模式与目标模式里的 adapterId（偏移 8）
# 用那条路径里源、目标的 adapterId 改写，文件里记的 LUID（adapters[].luid 与模式字节里的）一概不用。同一 (源, 目标)
# 有几条时先取源也在这块适配器上的。交了目标模式的路径，路径里的 refreshRate 与 scanLineOrdering 填 0：交了目标模式时
# 系统用目标模式里的值，调用方应填 0 与 UNSPECIFIED（learn: DISPLAYCONFIG_PATH_TARGET_INFO），现状那条路径的值可能是
# 别的时序的；旋转与缩放见 Get-RestorePathTransform。
function New-RestoreSupply([object]$Snap, [object]$Doc, [string]$File = '') {
  $saved = Get-TopoField $Doc 'paths'
  if ($null -eq $saved) { $saved = @() } else { $saved = @($saved) }
  if ($saved.Count -eq 0) {
    Say 'ERROR: the file has no path: nothing to restore'
    return $null
  }
  $paths = [Collections.Generic.List[byte[]]]::new()
  $modes = [Collections.Generic.List[byte[]]]::new()
  $pathText = [Collections.Generic.List[string]]::new()
  $modeText = [Collections.Generic.List[string]]::new()
  $expected = [Collections.Generic.List[object]]::new()
  $srcIdx = @{}
  $n = 0
  foreach ($e in $saved) {
    $ap = [string](Get-TopoField $e 'adapterPath')
    $srcId = [uint32](Get-TopoField $e 'sourceId')
    $tgtId = [uint32](Get-TopoField $e 'targetId')
    $recs = @($Snap.Records | Where-Object { $_.AdapterPath -eq $ap })
    if ($recs.Count -eq 0) {
      Say ('ERROR: no adapter with the saved device path "{0}"; adapters now:' -f $ap)
      foreach ($p in @($Snap.Records | ForEach-Object { $_.AdapterPath } | Select-Object -Unique)) { Say ('  ' + $p) }
      return $null
    }
    $luid = $recs[0].AdapterLuid
    $pair = @($recs | Where-Object { $_.SourceId -eq $srcId -and $_.TargetId -eq $tgtId })
    $rec = @($pair | Where-Object { $_.SourceLuid -eq $_.AdapterLuid }) + @($pair) | Select-Object -First 1
    if (-not $rec) {
      Say ('ERROR: no path source={0} -> target={1} on adapter "{2}"; paths of that adapter:' -f $srcId, $tgtId, $ap)
      foreach ($p in $recs) { Say ('  ' + (Format-PathLine $p)) }
      return $null
    }
    $px = [int](Get-TopoField $e 'positionX')
    $py = [int](Get-TopoField $e 'positionY')
    $sw = [uint32](Get-TopoField $e 'sourceWidth')
    $sh = [uint32](Get-TopoField $e 'sourceHeight')
    $pf = [uint32](Get-TopoField $e 'pixelFormat')
    if ($pf -eq 0) { $pf = $PIXELFORMAT_32BPP }
    # 一个源在模式数组里只能有一份：复制模式的两条路径同源。位置或宽高对不上时拒绝，不猜。
    $key = '{0}|{1}' -f $ap, $srcId
    $si = -1
    if ($srcIdx.ContainsKey($key)) {
      $si = [int]$srcIdx[$key]
      $old = $modes[$si]
      if ((Get-U32 $old 16) -ne $sw -or (Get-U32 $old 20) -ne $sh -or (Get-U32 $old 24) -ne $pf -or
          (Get-I32 $old 28) -ne $px -or (Get-I32 $old 32) -ne $py) {
        Say ('ERROR: the file has two entries for source {0} on "{1}" with different modes or positions; a source has one mode' -f $srcId, $ap)
        return $null
      }
    } else {
      $sm = New-Object byte[] $MODE_BYTES
      $shex = [string](Get-TopoField $e 'sourceModeHex')
      if ($shex.Length -eq 128) {
        try {
          [Array]::Copy([Convert]::FromHexString($shex), 0, $sm, 0, $MODE_BYTES)
        } catch {
          Say ('ERROR: sourceModeHex in "{0}" path[{1}] is not valid hex ({2} characters): {3}' -f $File, $n, $shex.Length, $shex)
          return $null
        }
      } elseif ($rec.SourceModeValid) {
        [Array]::Copy($Snap.ModeBytes, [int]($rec.SourceModeIdx * $MODE_BYTES), $sm, 0, $MODE_BYTES)
      }
      Set-U32 $sm 0 $MODE_TYPE_SOURCE
      Set-U32 $sm 4 $srcId
      [Array]::Copy($rec.Raw, 0, $sm, 8, 8)
      Set-U32 $sm 16 $sw
      Set-U32 $sm 20 $sh
      Set-U32 $sm 24 $pf
      Set-I32 $sm 28 $px
      Set-I32 $sm 32 $py
      $si = $modes.Count
      $srcIdx[$key] = $si
      $modes.Add($sm)
      $modeText.Add(('mode[{0}] source id={1} {2}x{3} pixelFormat={4} position=({5},{6}) (from the file)' -f
        $si, $srcId, $sw, $sh, $pf, $px, $py))
    }
    $tgtValid = [bool](Get-TopoField $e 'targetModeValid')
    $ti = $IDX_INVALID
    if ($tgtValid) {
      $tw = [uint32](Get-TopoField $e 'targetActiveWidth')
      $th = [uint32](Get-TopoField $e 'targetActiveHeight')
      $tm = New-Object byte[] $MODE_BYTES
      $thex = [string](Get-TopoField $e 'targetModeHex')
      if ($thex.Length -eq 128) {
        try {
          [Array]::Copy([Convert]::FromHexString($thex), 0, $tm, 0, $MODE_BYTES)
        } catch {
          Say ('ERROR: targetModeHex in "{0}" path[{1}] is not valid hex ({2} characters): {3}' -f $File, $n, $thex.Length, $thex)
          return $null
        }
      } elseif ($rec.TargetModeValid) {
        # 当前目标模式的 id 原样保留：这份模式属于那个目标，文件只补可读字段。
        [Array]::Copy($Snap.ModeBytes, [int]($rec.TargetModeIdx * $MODE_BYTES), $tm, 0, $MODE_BYTES)
      } else {
        # 文件没有模式字节、当前也没有这个目标的模式：新建一份，id 填目标号（这份模式属于该目标）。
        Set-U32 $tm 4 $tgtId
      }
      Set-U32 $tm 0 $MODE_TYPE_TARGET
      [Array]::Copy($rec.Raw, 20, $tm, 8, 8)
      Set-U32 $tm 40 $tw
      Set-U32 $tm 44 $th
      $ttw = [uint32](Get-TopoField $e 'targetTotalWidth')
      $tth = [uint32](Get-TopoField $e 'targetTotalHeight')
      $rn = [uint32](Get-TopoField $e 'refreshNumerator')
      $rd = [uint32](Get-TopoField $e 'refreshDenominator')
      if ($ttw) { Set-U32 $tm 48 $ttw }
      if ($tth) { Set-U32 $tm 52 $tth }
      if ($rn -and $rd) { Set-U32 $tm 32 $rn; Set-U32 $tm 36 $rd }
      Set-U32 $tm 60 ([uint32](Get-TopoField $e 'scanLineOrdering'))
      $ti = $modes.Count
      $modes.Add($tm)
      $modeText.Add(('mode[{0}] target id={1} activeSize={2}x{3} totalSize={4}x{5} vsync={6}Hz (from the file)' -f
        $ti, $tgtId, $tw, $th, (Get-U32 $tm 48), (Get-U32 $tm 52), (Format-Rational (Get-U32 $tm 32) (Get-U32 $tm 36))))
    }
    $path = [byte[]]$rec.Raw.Clone()
    Set-U32 $path 12 ([uint32]$si)
    Set-U32 $path 32 $ti
    $xf = Get-RestorePathTransform (Get-U32 $path 40) (Get-U32 $path 44) $e $tgtValid
    Set-U32 $path 40 $xf.Rotation
    Set-U32 $path 44 $xf.Scaling
    if ($tgtValid) {
      Set-U32 $path 48 0; Set-U32 $path 52 0
      Set-U32 $path 56 0
    }
    Set-U32 $path 68 ((Get-U32 $path 68) -bor $DISPLAYCONFIG_PATH_ACTIVE)
    $paths.Add($path)
    $pathText.Add(('path[{0}] adapter={1} source={2} -> target={3} want=({4},{5}) from the file; was: active={6} rotation={7} scaling={8} refresh={9} scanline={10}; sourceMode=mode[{11}] targetMode={12}; suppliedRotation={13} suppliedScaling={14} ({15}){16}' -f
      $n, $rec.AdapterLuid, $srcId, $tgtId, $px, $py, $rec.Active, $rec.Rotation, $rec.Scaling, $rec.Refresh, $rec.ScanLine, $si,
      $(if ($tgtValid) { "mode[$ti]" } else { 'INVALID' }), $xf.Rotation, $xf.Scaling, $xf.Why,
      $(if ($tgtValid) { ' refresh=0/0 scanline=0 (the target mode carries them)' } else { '' })))
    $expected.Add($e)
    $n++
  }
  return [pscustomobject]@{
    Chosen = @(); Paths = $paths; Modes = $modes; PathText = $pathText; ModeText = $modeText
    SourceSupplied = @{}; Note = ''; Expected = $expected.ToArray(); NoTargetModes = $false
  }
}

# restore 的 VALIDATE 不过时退一步的配置：路径照抄，目标模式下标标 INVALID，模式数组只留源模式（下标重排），源模式的
# 宽高与位置仍是文件的，目标时序由系统按源模式挑。只多一次 VALIDATE（不上屏），APPLY 仍至多一次；核对时不核目标模式
# （NoTargetModes）。与 New-RetrySupply 不同：位置与桌面尺寸照文件恢复，批末还原要的就是这两样。纯函数，自测从 AST 取出。
function New-RestoreRetrySupply([object]$Sup) {
  $paths = [Collections.Generic.List[byte[]]]::new()
  $modes = [Collections.Generic.List[byte[]]]::new()
  $pathText = [Collections.Generic.List[string]]::new()
  $modeText = [Collections.Generic.List[string]]::new()
  $map = @{}
  for ($i = 0; $i -lt $Sup.Paths.Count; $i++) {
    $p = [byte[]]$Sup.Paths[$i].Clone()
    $old = [int](Get-U32 $p 12)
    if (-not $map.ContainsKey($old)) {
      $map[$old] = $modes.Count
      $modes.Add([byte[]]$Sup.Modes[$old].Clone())
      $modeText.Add(('mode[{0}] source id={1} {2}x{3} pixelFormat={4} position=({5},{6}) (from the file)' -f
        $map[$old], (Get-U32 $Sup.Modes[$old] 4), (Get-U32 $Sup.Modes[$old] 16), (Get-U32 $Sup.Modes[$old] 20),
        (Get-U32 $Sup.Modes[$old] 24), (Get-I32 $Sup.Modes[$old] 28), (Get-I32 $Sup.Modes[$old] 32)))
    }
    Set-U32 $p 12 ([uint32]$map[$old])
    Set-U32 $p 32 $IDX_INVALID
    $paths.Add($p)
    $pathText.Add(($Sup.PathText[$i] -replace '; sourceMode=mode\[\d+\] targetMode=[^;]*', ('; sourceMode=mode[{0}] targetMode=INVALID' -f $map[$old])))
  }
  return [pscustomobject]@{
    Chosen = @(); Paths = $paths; Modes = $modes; PathText = $pathText; ModeText = $modeText
    SourceSupplied = @{}; Expected = $Sup.Expected; NoTargetModes = $true
    Note = 'retry: the source modes and positions from the file, every target mode INVALID: the system picks the target timings'
  }
}

# 恢复后按文件逐条核对：目标在不在、接哪个源、位置、源模式宽高与像素格式、目标模式大小与刷新，外加多出来的路径。
# SkipTargetModes：退一步重验过的配置没交目标模式，目标模式由系统挑，不核。
function Get-RestoreVerifyProblems([object]$After, [object[]]$Expected, [switch]$SkipTargetModes) {
  $act = @($After.Records | Where-Object { $_.Active })
  $bad = [Collections.Generic.List[string]]::new()
  foreach ($e in $Expected) {
    $ap = [string](Get-TopoField $e 'adapterPath')
    $tgtId = [uint32](Get-TopoField $e 'targetId')
    $srcId = [uint32](Get-TopoField $e 'sourceId')
    $onT = @($act | Where-Object { $_.AdapterPath -eq $ap -and $_.TargetId -eq $tgtId })
    if ($onT.Count -eq 0) {
      $bad.Add(('target {0} is not active (wanted {1})' -f $tgtId, (Format-TopoEntry $e)))
      continue
    }
    if ($onT.Count -gt 1) {
      $bad.Add(('target {0} has {1} active paths (wanted one)' -f $tgtId, $onT.Count))
    }
    $hit = @($onT | Where-Object { $_.SourceId -eq $srcId })
    if ($hit.Count -eq 0) {
      $bad.Add(('target {0} is on source {1}, wanted source {2}' -f $tgtId, (($onT | ForEach-Object { $_.SourceId }) -join '/'), $srcId))
      continue
    }
    $a = $hit[0]
    if (-not $a.SourceModeValid) {
      $bad.Add(('target {0}: the active path has no source mode in the query' -f $tgtId))
      continue
    }
    $px = [int](Get-TopoField $e 'positionX')
    $py = [int](Get-TopoField $e 'positionY')
    if ($a.PositionX -ne $px -or $a.PositionY -ne $py) {
      $bad.Add(('target {0} (source {1}) is at ({2},{3}), wanted ({4},{5})' -f $tgtId, $srcId, $a.PositionX, $a.PositionY, $px, $py))
    }
    $sw = [uint32](Get-TopoField $e 'sourceWidth')
    $sh = [uint32](Get-TopoField $e 'sourceHeight')
    if ($a.Width -ne $sw -or $a.Height -ne $sh) {
      $bad.Add(('target {0} (source {1}) source mode is {2}x{3}, wanted {4}x{5}' -f $tgtId, $srcId, $a.Width, $a.Height, $sw, $sh))
    }
    $pf = [uint32](Get-TopoField $e 'pixelFormat')
    # 文件里的 0 在重建时按 32bpp 交出去，核对也用替换后的值。
    if ($pf -eq 0) { $pf = $PIXELFORMAT_32BPP }
    if ($a.PixelFormat -ne $pf) {
      $bad.Add(('target {0} (source {1}) pixel format is {2}, wanted {3}' -f $tgtId, $srcId, $a.PixelFormat, $pf))
    }
    if (-not $SkipTargetModes -and [bool](Get-TopoField $e 'targetModeValid')) {
      if (-not $a.TargetModeValid) {
        $bad.Add(('target {0}: the active path has no target mode in the query' -f $tgtId))
      } else {
        $tw = [uint32](Get-TopoField $e 'targetActiveWidth')
        $th = [uint32](Get-TopoField $e 'targetActiveHeight')
        if ($a.TargetWidth -ne $tw -or $a.TargetHeight -ne $th) {
          $bad.Add(('target {0} target mode is {1}x{2}, wanted {3}x{4}' -f $tgtId, $a.TargetWidth, $a.TargetHeight, $tw, $th))
        }
        $rn = [uint32](Get-TopoField $e 'refreshNumerator')
        $rd = [uint32](Get-TopoField $e 'refreshDenominator')
        if ($rn -and $rd -and ($a.TargetRefreshNum -ne $rn -or $a.TargetRefreshDen -ne $rd)) {
          $bad.Add(('target {0} refresh is {1}, wanted {2}' -f $tgtId, (Format-Rational $a.TargetRefreshNum $a.TargetRefreshDen), (Format-Rational $rn $rd)))
        }
        $ttw = [uint32](Get-TopoField $e 'targetTotalWidth')
        $tth = [uint32](Get-TopoField $e 'targetTotalHeight')
        if (($ttw -and $a.TargetTotalWidth -ne $ttw) -or ($tth -and $a.TargetTotalHeight -ne $tth)) {
          $bad.Add(('target {0} total size is {1}x{2}, wanted {3}x{4}' -f $tgtId, $a.TargetTotalWidth, $a.TargetTotalHeight, $ttw, $tth))
        }
        $tscan = [uint32](Get-TopoField $e 'scanLineOrdering')
        if ($a.TargetScanLine -ne $tscan) {
          $bad.Add(('target {0} scan line ordering is {1}, wanted {2}' -f $tgtId, $a.TargetScanLine, $tscan))
        }
      }
    }
  }
  foreach ($a in $act) {
    $planned = @($Expected | Where-Object {
      (Get-TopoField $_ 'adapterPath') -eq $a.AdapterPath -and [uint32](Get-TopoField $_ 'targetId') -eq $a.TargetId
    })
    if ($planned.Count -eq 0) {
      $bad.Add(('extra active path: rk={0} adapter={1} source={2} target={3} position={4} gdi={5}' -f
        (YesNo $a.IsRk), $a.AdapterLuid, $a.SourceId, $a.TargetId, (Format-Pos $a), $a.GdiName))
    }
  }
  return , $bad.ToArray()
}

# ---- 实际动作（在会话 1 里跑的那份） ----------------------------------------------------------------------------------
function Invoke-Query {
  $all = Get-Snapshot $QDC_ALL_PATHS
  if ($all.Result -ne 0) {
    Say ('ERROR: QueryDisplayConfig(ALL_PATHS) rc={0} ({1})' -f $all.Result, (Get-RcText $all.Result))
    Say-Result 'skipped'
    return 1
  }
  Write-Adapters $all
  Write-Paths $all 'QDC_ALL_PATHS'
  Write-Db
  $found = Find-RkAdapter $all
  if (-not $found.Luid) {
    if (-not $script:IsBoard) {
      if ($found.Luids.Count -eq 0) {
        Say ('NOTE: no {0} adapter on this computer: the listing above is complete and nothing was changed' -f $Match)
      } else {
        Say ('NOTE: {0} adapters match {1} on this computer ({2}); the listing above is complete and nothing was changed' -f $found.Luids.Count, $Match, ($found.Luids -join ', '))
      }
      Say-Result 'skipped'
      return 0
    }
    Say-NoAdapter $found
    Say-Result 'skipped'
    return 2
  }
  Write-RkTargets $all $found.Luid
  Say-Result 'skipped'
  return 0
}

function Invoke-Set {
  $plan = @(Get-Plan)
  Say ('plan: {0}' -f (($plan | ForEach-Object { Format-PlanEntry $_ }) -join '; '))
  $all = Get-Snapshot $QDC_ALL_PATHS
  if ($all.Result -ne 0) {
    Say ('ERROR: QueryDisplayConfig(ALL_PATHS) rc={0} ({1})' -f $all.Result, (Get-RcText $all.Result))
    Say-Result 'skipped'
    return 1
  }
  $found = Find-RkAdapter $all
  if (-not $found.Luid) {
    Write-Adapters $all
    Say-NoAdapter $found
    Say-Result 'skipped'
    return 2
  }
  Say ('rk adapter {0}' -f $found.Luid)
  [void](Write-Active 'before')
  $sup = New-Supply $all $found.Luid $plan
  if (-not $sup) { Say-Result 'skipped'; return 2 }
  Write-Supply $sup
  $rc = Invoke-Supplied $sup
  if ($rc -ne 0 -and $sup.Modes.Count) {
    Say ('RETRY: VALIDATE rejected the supplied config: rc={0} ({1}); validating once more with the same paths and all modes left to the system' -f $rc, (Get-RcText $rc))
    $sup = New-RetrySupply $sup
    Write-Supply $sup
    $rc = Invoke-Supplied $sup
  }
  if ($rc -ne 0) {
    # 失败时把交出去的东西再打一遍：返回码与配置挨着，看日志的人不用往上翻。
    Say ('ERROR: VALIDATE rejected the supplied config: rc={0} ({1}); APPLY not called, no other topology tried' -f $rc, (Get-RcText $rc))
    Write-Supply $sup
    Say-Result 'skipped'
    return 1
  }
  if ($DryRun) {
    Say 'DRYRUN: VALIDATE succeeded; APPLY was not called'
    Say-Result 'skipped'
    return 0
  }
  if ($script:RcA -ne '0') {
    Say ('ERROR: APPLY failed: rc={0} ({1})' -f $script:RcA, (Get-RcText ([int]$script:RcA)))
    [void](Write-Active 'after')
    Say-Result 'skipped'
    return 1
  }
  Start-Sleep -Milliseconds 1500
  $after = Write-Active 'after'
  Write-Db
  if ($after.Result -ne 0) {
    Say 'VERIFY skipped: QueryDisplayConfig(ONLY_ACTIVE_PATHS) failed after APPLY'
    Say-Result 'skipped'
    return 1
  }
  # 不能套 @()：函数用 , 返回整个数组，@() 会再包一层，空数组也成了 Count 1。
  $bad = Get-VerifyProblems $after $found.Luid $sup
  if ($bad.Count -eq 0) {
    SayT ('VERIFY early ok (1500 ms after APPLY); checking again at {0} ms' -f $SettleMs)
    $late = Wait-Settled
    if ($late.Result -ne 0) {
      Say ('VERIFY skipped: QueryDisplayConfig(ONLY_ACTIVE_PATHS) failed {0} ms after APPLY' -f $SettleMs)
      Say-Result 'skipped'
      return 1
    }
    $bad = Get-VerifyProblems $late $found.Luid $sup
    if ($bad.Count -eq 0) {
      SayT ('VERIFY ok: active paths are exactly the plan {0} ms after APPLY: {1}' -f $SettleMs, (($plan | ForEach-Object { Format-PlanEntry $_ }) -join '; '))
      Say-Result 'ok'
      return 0
    }
    SayT ('VERIFY mismatch: {0} problem(s) {1} ms after APPLY, the 1500 ms check was ok: a path left later (look for hdmi1 status change and child reported disconnected in the kernel log)' -f $bad.Count, $SettleMs)
    foreach ($b in $bad) { Say "VERIFY mismatch: $b" }
    Write-Db
    Say-Result 'mismatch'
    return 3
  }
  SayT ('VERIFY mismatch: {0} problem(s)' -f $bad.Count)
  foreach ($b in $bad) { Say "VERIFY mismatch: $b" }
  Say-Result 'mismatch'
  return 3
}

# 保存：只读活动路径，写成 JSON；-DryRun 只打印，不写文件。写出的文件读回来逐字段核对。
function Invoke-Save {
  $snap = Get-Snapshot $QDC_ONLY_ACTIVE_PATHS
  if ($snap.Result -ne 0) {
    Say ('ERROR: QueryDisplayConfig(ONLY_ACTIVE_PATHS) rc={0} ({1})' -f $snap.Result, (Get-RcText $snap.Result))
    Say-Result 'skipped'
    return 1
  }
  $found = Find-RkAdapter $snap
  $entries = [Collections.Generic.List[object]]::new()
  $adapterPath = ''
  $luid = ''
  if ($found.Luid) {
    $luid = $found.Luid
    $rk = @($snap.Records | Where-Object { $_.IsRk -and $_.AdapterLuid -eq $luid -and $_.Active })
    if ($rk.Count) { $adapterPath = $rk[0].AdapterPath }
    foreach ($r in $rk) { $entries.Add((New-TopoPathEntry $r)) }
    Say ('save: {0} active path(s) on adapter {1} ({2})' -f $rk.Count, $luid, $adapterPath)
  } else {
    if ($script:IsBoard) {
      if ($found.Luids.Count -gt 1) {
        Say-NoAdapter $found
      } else {
        Say ('ERROR: no active path on a {0} adapter: the driver is not presenting a desktop or is not installed; run -Mode query' -f $Match)
      }
      Say-Result 'skipped'
      return 2
    }
    Say ('NOTE: no {0} adapter on this computer: writing an empty path list' -f $Match)
    Say 'save: 0 active path(s)'
  }
  foreach ($e in $entries) { Say ('save path: ' + (Format-TopoEntry $e)) }
  $adapters = @()
  if ($luid) { $adapters = @([ordered]@{ adapterPath = $adapterPath; luid = $luid }) }
  $doc = [ordered]@{
    version = 1
    saved = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
    computer = $env:COMPUTERNAME
    match = $Match
    adapters = $adapters
    paths = @($entries)
  }
  $json = $doc | ConvertTo-Json -Depth 6
  if ($DryRun) {
    Say 'DRYRUN: the file was not written; the JSON follows'
    Say $json
    Say-Result 'skipped'
    return 0
  }
  $full = [IO.Path]::GetFullPath($File)
  $dir = Split-Path -Parent $full
  if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force $dir | Out-Null }
  [IO.File]::WriteAllText($full, $json + "`n", [Text.UTF8Encoding]::new($false))
  Say ('wrote {0} ({1} byte(s), {2} path(s))' -f $full, (Get-Item -LiteralPath $full).Length, $entries.Count)
  $back = Get-Content -LiteralPath $full -Raw | ConvertFrom-Json
  $bad = Get-SaveVerifyProblems $doc $back
  if ($bad.Count -eq 0) {
    Say ('VERIFY ok: the file reads back with the same {0} path(s)' -f $entries.Count)
    Say-Result 'ok'
    return 0
  }
  Say ('VERIFY mismatch: {0} problem(s) in the written file' -f $bad.Count)
  foreach ($b in $bad) { Say "VERIFY mismatch: $b" }
  Say-Result 'mismatch'
  return 3
}

# 恢复：按文件重建路径与模式，VALIDATE → APPLY | SAVE_TO_DATABASE，再按文件逐条核对。
# VALIDATE 不过时只退一步：源模式与位置仍照文件（批末还原要的是桌面布局），只把目标时序交给系统挑
# （New-RestoreRetrySupply）；不像 New-RetrySupply 那样连源模式与位置都放掉。APPLY 至多一次。
function Invoke-Restore {
  $full = [IO.Path]::GetFullPath($File)
  if (-not (Test-Path -LiteralPath $full)) {
    Say ('ERROR: the file does not exist: {0}' -f $full)
    Say-Result 'skipped'
    return 2
  }
  $doc = $null
  try { $doc = Get-Content -LiteralPath $full -Raw | ConvertFrom-Json } catch {
    Say ('ERROR: the file is not valid JSON: {0} ({1})' -f $full, $_.Exception.Message)
    Say-Result 'skipped'
    return 2
  }
  if ((Get-TopoField $doc 'version') -ne 1) {
    Say ('ERROR: the file version is {0}, wanted 1: {1}' -f (Get-TopoField $doc 'version'), $full)
    Say-Result 'skipped'
    return 2
  }
  Say ('restore: file {0}' -f $full)
  $all = Get-Snapshot $QDC_ALL_PATHS
  if ($all.Result -ne 0) {
    Say ('ERROR: QueryDisplayConfig(ALL_PATHS) rc={0} ({1})' -f $all.Result, (Get-RcText $all.Result))
    Say-Result 'skipped'
    return 1
  }
  $sup = New-RestoreSupply $all $doc $full
  if (-not $sup) { Say-Result 'skipped'; return 2 }
  foreach ($e in $sup.Expected) { Say ('restore path: ' + (Format-TopoEntry $e)) }
  # 交之前的活动路径打一遍：VALIDATE 不过时对照现状（哪条源接哪个目标、什么时序）用。
  [void](Write-Active 'before')
  Write-Supply $sup
  $rc = Invoke-Supplied $sup
  if ($rc -ne 0 -and @($sup.Paths | Where-Object { (Get-U32 $_ 32) -ne $IDX_INVALID }).Count) {
    Say ('RETRY: VALIDATE rejected the config from the file: rc={0} ({1}); validating once more with the source modes and positions from the file and the target modes left to the system' -f $rc, (Get-RcText $rc))
    $sup = New-RestoreRetrySupply $sup
    Write-Supply $sup
    $rc = Invoke-Supplied $sup
  }
  if ($rc -ne 0) {
    Say ('ERROR: VALIDATE rejected the config from the file: rc={0} ({1}); APPLY not called' -f $rc, (Get-RcText $rc))
    Write-Supply $sup
    Say-Result 'skipped'
    return 1
  }
  if ($DryRun) {
    Say 'DRYRUN: VALIDATE succeeded; APPLY was not called'
    Say-Result 'skipped'
    return 0
  }
  if ($script:RcA -ne '0') {
    Say ('ERROR: APPLY failed: rc={0} ({1})' -f $script:RcA, (Get-RcText ([int]$script:RcA)))
    [void](Write-Active 'after')
    Say-Result 'skipped'
    return 1
  }
  Start-Sleep -Milliseconds 1500
  $after = Write-Active 'after'
  Write-Db
  if ($after.Result -ne 0) {
    Say 'VERIFY skipped: QueryDisplayConfig(ONLY_ACTIVE_PATHS) failed after APPLY'
    Say-Result 'skipped'
    return 1
  }
  $bad = Get-RestoreVerifyProblems $after $sup.Expected -SkipTargetModes:$sup.NoTargetModes
  if ($bad.Count -eq 0) {
    SayT ('VERIFY early ok (1500 ms after APPLY); checking again at {0} ms' -f $SettleMs)
    $late = Wait-Settled
    if ($late.Result -ne 0) {
      Say ('VERIFY skipped: QueryDisplayConfig(ONLY_ACTIVE_PATHS) failed {0} ms after APPLY' -f $SettleMs)
      Say-Result 'skipped'
      return 1
    }
    $bad = Get-RestoreVerifyProblems $late $sup.Expected -SkipTargetModes:$sup.NoTargetModes
    if ($bad.Count -eq 0) {
      SayT ('VERIFY ok: active paths match the file {0} ms after APPLY: {1}' -f $SettleMs, (($sup.Expected | ForEach-Object { Format-TopoEntry $_ }) -join '; '))
      Say-Result 'ok'
      return 0
    }
    SayT ('VERIFY mismatch: {0} problem(s) {1} ms after APPLY, the 1500 ms check was ok: a path left later (look for hdmi1 status change and child reported disconnected in the kernel log)' -f $bad.Count, $SettleMs)
    foreach ($b in $bad) { Say "VERIFY mismatch: $b" }
    Write-Db
    Say-Result 'mismatch'
    return 3
  }
  SayT ('VERIFY mismatch: {0} problem(s)' -f $bad.Count)
  foreach ($b in $bad) { Say "VERIFY mismatch: $b" }
  Say-Result 'mismatch'
  return 3
}

function Invoke-Work {
  $script:SessionId = [Diagnostics.Process]::GetCurrentProcess().SessionId
  $script:ConsoleSession = [RkTopoNative]::WTSGetActiveConsoleSessionId()
  Say ('display-topo mode={0} dryrun={1} size={2}x{3} keepTargetModes={4} scaling={5} match={6} on {7}, process session {8}, console session {9}' -f
    (Get-Label), (YesNo $DryRun), $Width, $Height, (YesNo $KeepTargetModes), $Scaling, $Match, $env:COMPUTERNAME, $script:SessionId, $script:ConsoleSession)
  try {
    if ($Mode -eq 'query') { return (Invoke-Query) }
    if ($Mode -eq 'save') { return (Invoke-Save) }
    if ($Mode -eq 'restore') { return (Invoke-Restore) }
    if ($Mode -eq 'detect') { return (Invoke-Detect) }
    return (Invoke-Set)
  } catch {
    Say ('ERROR: {0} (line {1})' -f $_.Exception.Message, $_.InvocationInfo.ScriptLineNumber)
    Say-Result 'skipped'
    return 1
  }
}

# ---- 会话 1（计划任务），照 display-mode.ps1 -----------------------------------------------------------------------
function Get-ConsoleUser {
  try { return (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { return '' }
}
function Test-Admin {
  $id = [Security.Principal.WindowsIdentity]::GetCurrent()
  return ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}
# 计划任务的动作是 cmd.exe：/v:on + !ERRORLEVEL! 延迟展开，不然退出码恒记 0。整串外面再包一层引号：
# cmd 对 /c 后的串只去掉首尾各一个引号，内层的 "exe" 与 "out" 原样保留。
function Get-TaskCmdArgs([string]$Exe, [string]$ExeArgs, [string]$OutFile) {
  return "/d /v:on /c `"`"$Exe`" $ExeArgs > `"$OutFile`" 2>&1 & echo DISPLAYTOPO_EXIT_!ERRORLEVEL! >> `"$OutFile`"`""
}
# 计划任务没有交互式的 PATH 展开，用 pwsh 的绝对路径。
function Get-PwshExe {
  try { $p = [Environment]::ProcessPath; if ($p -and (Test-Path -LiteralPath $p)) { return $p } } catch { }
  $c = Join-Path $PSHOME 'pwsh.exe'
  if (Test-Path -LiteralPath $c) { return $c }
  return 'pwsh.exe'
}
# >>> session1-principal
# 会话 1 一次性计划任务的 principal：交互登录的控制台用户，缺省以最高权限运行（RunLevel Highest）。
# 不写 RunLevel 时任务以最低权限的用户账户（LUA）运行 [网页: https://learn.microsoft.com/powershell/module/scheduledtasks/new-scheduledtaskprincipal?view=windowsserver2025-ps]：
# 子进程不带 Administrators 组，读写不了只许 SYSTEM 与 Administrators 访问的位置，例如内核日志目录 C:\rock5t\gpu\logs
# （开发板实测：capture-check.ps1 的子进程读日志时 Access ... is denied）与 gpudiag 的管理员级 Escape（返回 0xC0000022）。
# 缺省与会话 1 常驻代理（tools\board\lc\lc-agent-run.ps1 的 ensure）同为 Highest：同一份脚本经代理或经计划任务进会话 1，
# 权限相同。给 -Limited 时必须给 -Reason，写明为何要受限令牌，例如第三方应用要按控制台用户平常的样子不提升运行。
function New-Session1Principal {
    param([Parameter(Mandatory)][string]$UserId, [switch]$Limited, [string]$Reason = '')
    if ($Limited -and -not $Reason.Trim()) {
        throw 'New-Session1Principal -Limited needs -Reason: say why the session 1 child must not get the admin token'
    }
    $level = if ($Limited) { 'Limited' } else { 'Highest' }
    return New-ScheduledTaskPrincipal -UserId $UserId -LogonType Interactive -RunLevel $level
}
# <<< session1-principal
function Invoke-InSession1 {
  $user = Get-ConsoleUser
  if (-not $user) {
    Say 'ERROR: no console user: session 1 needs a user logged on at the board console; log in there, then re-run'
    Say-Result 'skipped'
    return 2
  }
  $script = $PSCommandPath
  if (-not $script) { $script = $MyInvocation.MyCommand.Path }
  $exe = Get-PwshExe
  # 只转交用户给了的参数：query 不收 -Width/-Height，缺省值也不必重复。
  $inner = @('-NoProfile', '-File', "`"$script`"", '-Session1', '-Mode', $Mode)
  if ($ScriptBound.ContainsKey('Target')) { $inner += @('-Target', $Target) }
  if ($ScriptBound.ContainsKey('Targets')) { $inner += @('-Targets', ($Targets -join ',')) }
  if ($ScriptBound.ContainsKey('Width')) { $inner += @('-Width', $Width) }
  if ($ScriptBound.ContainsKey('Height')) { $inner += @('-Height', $Height) }
  if ($Swap) { $inner += '-Swap' }
  if ($KeepTargetModes) { $inner += '-KeepTargetModes' }
  if ($PSBoundParameters.ContainsKey('Scaling') -or $ScriptBound.ContainsKey('Scaling')) { $inner += @('-Scaling', "`"$Scaling`"") }
  if ($DryRun) { $inner += '-DryRun' }
  if ($ScriptBound.ContainsKey('File')) { $inner += @('-File', "`"$File`"") }
  if ($ScriptBound.ContainsKey('Match')) { $inner += @('-Match', "`"$Match`"") }
  $innerText = ($inner -join ' ')

  if (-not (Test-Path -LiteralPath $TempDir)) { New-Item -ItemType Directory -Force $TempDir | Out-Null }
  $stamp = Get-Date -Format 'HHmmss'
  $out = Join-Path $TempDir "display-topo-$stamp.txt"
  $taskName = "rock5t-displaytopo-$stamp"
  Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
  Say ('  console user {0}: task {1} runs the script once in session 1' -f $user, $taskName)
  Say ('  command: {0} {1}' -f $exe, $innerText)

  $code = '?'
  $registered = $false
  try {
    $action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument (Get-TaskCmdArgs $exe $innerText $out)
    $principal = New-Session1Principal -UserId $user
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($WaitSec + 30))
    Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
    $registered = $true
    Start-ScheduledTask -TaskName $taskName
    # 先等它进 Running（刚注册时读到 Ready 会被当成已跑完），再等它跑完。
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
    while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) {
      Start-Sleep -Milliseconds 200
      $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
    }
    while ($st -eq 'Running' -and $sw.Elapsed.TotalSeconds -lt $WaitSec) {
      Start-Sleep -Milliseconds 300
      $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
    }
    if ($st -eq 'Running') {
      Say ('ERROR: the session 1 task is still running after {0} s: stopped it, no result' -f $WaitSec)
      try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
    }
    # 退出码行是 cmd 的最后一句：见到它才算跑完。
    $waitFile = [Diagnostics.Stopwatch]::StartNew()
    while ($waitFile.Elapsed.TotalSeconds -lt 10) {
      if (Test-Path -LiteralPath $out) {
        if ((Get-Content -LiteralPath $out -Raw -ErrorAction SilentlyContinue) -match 'DISPLAYTOPO_EXIT_') { break }
      }
      Start-Sleep -Milliseconds 250
    }
  } catch {
    Say ('ERROR: the session 1 task could not run: {0}' -f $_.Exception.Message)
    Say '       run this from an elevated pwsh 7 as the board console user'
  } finally {
    if ($registered) {
      try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
      try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { Say "WARNING: could not delete the task $taskName" }
    }
  }

  $lines = @()
  if (Test-Path -LiteralPath $out) { $lines = @(Get-Content -LiteralPath $out) }
  Say '-- session 1 output --'
  foreach ($l in $lines) { if ("$l".Trim()) { Say "  $(("$l").TrimEnd())" } }
  $result = ''
  foreach ($l in $lines) {
    if ($l -match '^DISPLAYTOPO_EXIT_') { $code = ($l -replace '^DISPLAYTOPO_EXIT_', '').Trim() }
    if ($l -match '^RESULT ') { $result = "$l".TrimEnd() }
  }
  Say ('  session 1 exit {0}' -f $code)
  if ($code -eq '?') {
    Say 'ERROR: the session 1 task wrote no exit code; see the ERROR line above'
    Say-Result 'skipped'
    return 2
  }
  # 输出文件留着：上板时与内核日志一起取回当证据。
  Say ('  output kept: {0}' -f $out)
  if ($result) { Say $result } else { Say 'ERROR: the session 1 output has no RESULT line'; Say-Result 'skipped' }
  return [int]$code
}

# ---- 主流程 -----------------------------------------------------------------------------------------------------------
if (@('query', 'extend', 'clone', 'single', 'save', 'restore', 'detect') -notcontains $Mode) { Fail-Usage ("-Mode '{0}': pick query, extend, clone, single, save, restore or detect" -f $Mode) }
$Mode = $Mode.ToLowerInvariant()
if ($Mode -eq 'single' -and @(0, 1, 2) -notcontains $Target) { Fail-Usage '-Mode single needs -Target 0, -Target 1 or -Target 2' }
if ($Mode -ne 'single' -and $PSBoundParameters.ContainsKey('Target')) { Fail-Usage '-Target only applies to -Mode single' }
if ($PSBoundParameters.ContainsKey('Targets')) {
  if ($Mode -ne 'extend') { Fail-Usage '-Targets only applies to -Mode extend' }
  $TargetIds = @()
  foreach ($part in @($Targets | ForEach-Object { $_ -split '[,\s]+' })) {
    if (-not $part) { continue }
    $v = 0
    if (-not [int]::TryParse($part, [ref]$v) -or @(0, 1, 2) -notcontains $v) {
      Fail-Usage ("-Targets '{0}': pick targets 0, 1 or 2" -f ($Targets -join ','))
    }
    $TargetIds += $v
  }
  if ($TargetIds.Count -lt 1) { Fail-Usage '-Targets needs at least one target (0, 1 or 2)' }
  if (@($TargetIds | Sort-Object -Unique).Count -ne $TargetIds.Count) {
    Fail-Usage ("-Targets '{0}': each target once" -f ($Targets -join ','))
  }
}
if ($Swap -and $Mode -ne 'extend') { Fail-Usage '-Swap only applies to -Mode extend' }
if ($Mode -ne 'clone' -and $Mode -ne 'extend' -and ($PSBoundParameters.ContainsKey('KeepTargetModes') -or $PSBoundParameters.ContainsKey('Scaling'))) {
  Fail-Usage '-KeepTargetModes and -Scaling only apply to -Mode clone and -Mode extend'
}
$Scaling = $Scaling.ToLowerInvariant()
if (@('identity', 'centered', 'stretched', 'aspect') -notcontains $Scaling) {
  Fail-Usage ("-Scaling '{0}': pick identity, centered, stretched or aspect" -f $Scaling)
}
if ($Mode -eq 'query' -and ($PSBoundParameters.ContainsKey('Width') -or $PSBoundParameters.ContainsKey('Height') -or $DryRun)) {
  Fail-Usage '-Width, -Height and -DryRun do not apply to -Mode query (it only reads)'
}
if (($Mode -eq 'save' -or $Mode -eq 'restore') -and -not $File) { Fail-Usage ("-Mode {0} needs -File <path>" -f $Mode) }
if ($Mode -ne 'save' -and $Mode -ne 'restore' -and $PSBoundParameters.ContainsKey('File')) { Fail-Usage '-File only applies to -Mode save or restore' }
if ($Mode -eq 'detect' -and ($PSBoundParameters.ContainsKey('Width') -or $PSBoundParameters.ContainsKey('Height'))) {
  Fail-Usage '-Width and -Height do not apply to -Mode detect (it supplies no configuration)'
}
if (($Mode -eq 'save' -or $Mode -eq 'restore') -and ($PSBoundParameters.ContainsKey('Width') -or $PSBoundParameters.ContainsKey('Height'))) {
  Fail-Usage '-Width and -Height do not apply to -Mode save or restore (the file carries the modes)'
}
if ($Width -lt 16 -or $Width -gt 16384 -or $Height -lt 16 -or $Height -gt 16384) { Fail-Usage ("{0}x{1} is out of range (16..16384)" -f $Width, $Height) }
if (-not $Match) { Fail-Usage '-Match must not be empty (regex for the adapter device path, default RKCP3005)' }

if ($Session1) { exit (Invoke-Work) }

# 不是开发板时只许只读与 -DryRun：APPLY 与 restore 会改掉这台电脑正在用的拓扑，而且判据说的不是这台机器。
$psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
if (-not $script:IsBoard) {
  Say ('NOTE: {0} is not the board (no rk3588gpu service): running here without a session 1 task' -f $env:COMPUTERNAME)
  if (@('query', 'save') -notcontains $Mode -and -not $DryRun) {
    Say ('ERROR: {0} is not the board: only -Mode query, -Mode save and -DryRun run here' -f $env:COMPUTERNAME)
    Say-Result 'skipped'
    exit 2
  }
  exit (Invoke-Work)
}
# 已经在桌面会话里（控制台窗口、或计划任务里那次）：不用再绕计划任务。
if ($psid -ne 0) {
  Say ('NOTE: already in session {0}: no scheduled task needed' -f $psid)
  exit (Invoke-Work)
}
if (-not (Test-Admin)) {
  Say 'ERROR: run display-topo.ps1 from an elevated pwsh 7 on the board (the session 1 task needs it)'
  Say-Result 'skipped'
  exit 2
}
Say 'display-topo: mapping the call into session 1 (this shell is in session 0)'
exit (Invoke-InSession1)
