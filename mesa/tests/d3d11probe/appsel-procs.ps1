# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  列进程的 PE 架构与图形模块——判"真实应用是不是 x64 仿真进程"（x64 进程装不进纯 ARM64 的 UMD）。
  板上一份（拷到 C:\rock5t\tmp\appsel-procs.ps1），从 ssh（会话 0）跑；只读，不改任何东西。

.DESCRIPTION
  架构按 exe 文件的 PE 头判：machine = x86 / x64 / arm64；装载配置里有 CHPE 元数据时 arm64 → arm64x、x64 → arm64ec
  （判法同 d3d11probe 的 -appsel 模式）。x64 / x86 进程在 ARM64 板上走仿真，只装得进 x64 / ARM64EC /
  ARM64X（x86 进程走 SysWOW64 与 UserModeDriverNameWow）的 DLL。
  图形模块只列 UMD 与 D3D / DXGI / D2D1 / OpenGL / Vulkan 的运行库，另把 d3d10warp 的装载名大小写原样打出来：
  'D3D10Warp.dll' = 应用自己要了 D3D_DRIVER_TYPE_WARP；'d3d10warp.dll' = 设备建在 Basic Render 适配器上
  （按 LUID 选的，或运行时回退）。
  参数（都用分号分隔的单个字符串，避免经 ssh 的 pwsh -File 把数组拆坏，见 set-allow.ps1 的注）：
    -Exe   'C:\a.exe;C:\b.exe'      只看这些文件的 PE 架构（PE 行）；
    -Name  'chrome;Honeyview'        只列这些进程名（不带 .exe）；
    -Since 'yyyy-MM-dd HH:mm:ss'     只列此刻之后起的进程；
    -Name / -Since 都不给时列"装了 d3d11 / d3d12 / dxgi 任一"的全部进程。
  输出：
    PE   <arch> <path>
    PROC <name> pid=<pid> s<session> start=<HH:mm:ss> arch=<arch> umd=<0/1> warp=<装载名|-> mods=<…> path=<exe>
    umd=1 = 装了 rk3588gpu_umd.dll / rk3588gpu_umd_arm64.dll / rk3588gpu_umd_x64.dll 任一（三件式的真 UMD）；
    也认 32 位 x86 版 rk3588gpu_umd_x86.dll（PC 上 64 位 pwsh 7 读得到 WoW64 进程的 32 位模块；板上以 probe 与 UMD 日志为准）。
  用法（PC 上经 ssh）：
    ssh $env:RK3588GPU_BOARD_HOST "pwsh -NoProfile -File C:\rock5t\tmp\appsel-procs.ps1 -Name 'chrome;Honeyview;msedge;msedgewebview2'"
    ssh $env:RK3588GPU_BOARD_HOST "pwsh -NoProfile -File C:\rock5t\tmp\appsel-procs.ps1 -Exe 'C:\Program Files\Google\Chrome\Application\chrome.exe'"
#>
# 文档：TST-BRD-PROBE
# 文档：D3D-LOAD-FWD
param(
    [string]$Exe = '',
    [string]$Name = '',
    [string]$Since = ''
)
$ErrorActionPreference = 'Continue'

function Get-PeArch([string]$Path) {
    try { $b = [IO.File]::ReadAllBytes($Path) } catch { return "unreadable" }
    if ($b.Length -lt 0x40 -or $b[0] -ne 0x4d -or $b[1] -ne 0x5a) { return 'not_pe' }
    $pe = [BitConverter]::ToInt32($b, 0x3c)
    if ($pe -lt 0 -or $pe + 0x108 -gt $b.Length) { return 'bad_pe' }
    $mach = [BitConverter]::ToUInt16($b, $pe + 4)
    $nsec = [BitConverter]::ToUInt16($b, $pe + 6)
    $optsz = [BitConverter]::ToUInt16($b, $pe + 20)
    $opt = $pe + 24
    $magic = [BitConverter]::ToUInt16($b, $opt)
    $arch = switch ($mach) { 0x14c { 'x86' } 0x8664 { 'x64' } 0xaa64 { 'arm64' } 0x1c4 { 'arm' } default { '0x{0:x}' -f $mach } }
    if ($magic -ne 0x20b) { return $arch }
    $ddir = $opt + 112
    $nrva = [BitConverter]::ToUInt32($b, $ddir - 4)
    if ($nrva -le 10) { return $arch }
    $lcRva = [BitConverter]::ToUInt32($b, $ddir + 10 * 8)
    if ($lcRva -eq 0) { return $arch }
    $soff = $opt + $optsz
    for ($i = 0; $i -lt $nsec; $i++) {
        $s = $soff + 40 * $i
        if ($s + 40 -gt $b.Length) { break }
        $vsz = [BitConverter]::ToUInt32($b, $s + 8); $va = [BitConverter]::ToUInt32($b, $s + 12)
        $rsz = [BitConverter]::ToUInt32($b, $s + 16); $rp = [BitConverter]::ToUInt32($b, $s + 20)
        $span = [Math]::Max($vsz, $rsz)
        if ($lcRva -ge $va -and $lcRva -lt $va + $span) {
            $off = $lcRva - $va + $rp
            if ($off + 0xD0 -gt $b.Length) { break }
            $size = [BitConverter]::ToUInt32($b, $off)
            # IMAGE_LOAD_CONFIG_DIRECTORY64.CHPEMetadataPointer 在 0xC8
            if ($size -ge 0xD0 -and [BitConverter]::ToUInt64($b, $off + 0xC8) -ne 0) {
                if ($mach -eq 0xaa64) { $arch = 'arm64x' } elseif ($mach -eq 0x8664) { $arch = 'arm64ec' } else { $arch = "$arch+chpe" }
            }
            break
        }
    }
    $arch
}

foreach ($f in @($Exe.Split(';') | ForEach-Object { $_.Trim() } | Where-Object { $_ })) {
    if (Test-Path -LiteralPath $f) { 'PE   {0} {1}' -f (Get-PeArch $f), $f } else { "PE   missing $f" }
}
if ($Exe -and -not $Name -and -not $Since) { return }

$names = @($Name.Split(';') | ForEach-Object { $_.Trim() -replace '\.exe$', '' } | Where-Object { $_ })
$t = if ($Since) { Get-Date $Since } else { [datetime]::MinValue }
# 三件式下我们的 UMD = 转发 rk3588gpu_umd.dll + 真 UMD _arm64 / _x64，mods= 与 umd= 三个都认
# 再认 32 位 x86 版 rk3588gpu_umd_x86.dll（UserModeDriverNameWow）
$gfx = '^(rk3588gpu_umd|rk3588gpu_umd_arm64|rk3588gpu_umd_x64|rk3588gpu_umd_x86|d3d10warp|d3d11|d3d12|d3d12core|d2d1|dxgi|opengl32|libGLESv2|vulkan-1)\.dll$'
$archCache = @{}
foreach ($p in @(Get-Process | Sort-Object ProcessName, Id)) {
    if ($names.Count -gt 0 -and $names -notcontains $p.ProcessName) { continue }
    $st = $null
    try { $st = $p.StartTime } catch { }
    if ($Since -and ($null -eq $st -or $st -le $t)) { continue }
    $mods = @()
    $readable = $true
    try { $mods = @($p.Modules | Where-Object { $_.ModuleName -match $gfx } | ForEach-Object ModuleName) } catch { $readable = $false }
    if ($names.Count -eq 0 -and -not $Since -and -not ($mods | Where-Object { $_ -match '^(d3d11|d3d12|dxgi)\.dll$' })) { continue }
    $path = ''
    try { $path = $p.Path } catch { }
    $arch = '?'
    if ($path) {
        if (-not $archCache.ContainsKey($path)) { $archCache[$path] = Get-PeArch $path }
        $arch = $archCache[$path]
    }
    $umd = [int][bool]($mods | Where-Object { $_ -match '^rk3588gpu_umd(_arm64|_x64|_x86)?\.dll$' })
    $warp = @($mods | Where-Object { $_ -match '^d3d10warp\.dll$' })
    $warpName = if ($warp.Count) { $warp -join '+' } else { '-' }
    $modStr = if ($readable) { ($mods -join ',') } else { '(modules not readable)' }
    $stStr = if ($st) { $st.ToString('HH:mm:ss') } else { '?' }
    'PROC {0} pid={1} s{2} start={3} arch={4} umd={5} warp={6} mods={7} path={8}' -f $p.ProcessName, $p.Id, $p.SessionId, $stStr, $arch, $umd, $warpName, $modStr, $path
}
