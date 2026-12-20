# check-abi.ps1：电脑上核对 gpudiag.ps1 的结构布局/常量/IOCTL 码与 driver\rk3588gpu_ioctl.h 一致（文本对照 + 用 MSVC 按 x64/ARM64 编一份全是 C_ASSERT 的 C 文件）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  头文件改了（或 gpudiag.ps1 改了）之后跑一次：两边任何一个字段偏移、大小、常量、IOCTL 码对不上都会失败。

.DESCRIPTION
  1. gpudiag.ps1 selftest -Header driver\rk3588gpu_ioctl.h：按文本逐项对照（常量、IOCTL 函数号、每个结构的字段名/类型/数组长度、
     头文件里的 C_ASSERT）。头文件里写成别名的结构与常量（typedef rkgpu_esc_x RK3588GPU_X、#define RK3588GPU_X RKGPU_ESC_X）
     跟到同目录 rk3588gpu_wddm.h 的定义再对照。
  2. gpudiag.ps1 selftest -EmitC：生成 abi-check.c（每个字段 FIELD_OFFSET/RTL_FIELD_SIZE、每个常量、每个 IOCTL 码各一条
     C_ASSERT），用 MSVC（BuildTools 2022，Hostx64\x64 与 Hostx64\arm64 的 cl.exe）+ Windows SDK 的用户态头
     （windows.h、winioctl.h）以 /W4 /WX /c 各编一次；编过 = 全部一致。只编不链接、不运行，不需要板子。
  3. 共享头带 0xE01 旧版兼容时，旧读者的字段偏移仍逐条核对；版本、最小出参与总大小三条断言分别核对旧短块和新布局。
  4. 虚拟显示器驱动 idd\idd_vmon_policy.h 手抄的 0xE03 常量（码、信封魔数与 abi、信封长度、出参长度与两个版本号）
     读出字面值，与共享头的定义各加一条 C_ASSERT，随第 2 步一起编。
  输出与 abi-check.c 留在 -WorkDir（缺省 %TEMP%\gpu-abi-check-<时间>）。退出码 0 = 一致。

.PARAMETER Header
  缺省 <gpu-win>\driver\rk3588gpu_ioctl.h。
.PARAMETER WorkDir
  生成文件放哪。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Header = (Join-Path $PSScriptRoot '..\driver\rk3588gpu_ioctl.h'),
  [string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) ('gpu-abi-check-' + (Get-Date -Format 'yyyyMMdd-HHmmss')))
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$Header = [IO.Path]::GetFullPath($Header)
New-Item -ItemType Directory -Force $WorkDir | Out-Null
$gpudiag = Join-Path $PSScriptRoot 'gpudiag.ps1'
$cfile = Join-Path $WorkDir 'abi-check.c'
$failed = @()

Write-Host "=== 1. gpudiag selftest -Header $Header"
& pwsh -NoProfile -File $gpudiag selftest -Header $Header -EmitC $cfile | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { Write-Host $_ }
if ($LASTEXITCODE) { $failed += 'selftest' }

# 0xE01 的 ABI 4 读者仍用旧信封与 1048 字节短块。保留其逐字段断言，只把三条“旧版就是当前版”的断言拆成旧前缀与新版检查。
$wddmHeader = Join-Path (Split-Path $Header -Parent) 'rk3588gpu_wddm.h'
$wddmText = [IO.File]::ReadAllText($wddmHeader)
if ($wddmText -match '(?m)^#define\s+RKGPU_WDDM_ABI_VERSION_4\s+4u(?:\s|$)') {
  $abiMatch = [regex]::Match($wddmText, '(?m)^#define\s+RKGPU_WDDM_ABI_VERSION\s+(\d+)u(?:\s|$)')
  $sizeMatch = [regex]::Match($wddmText, 'RKGPU_W_STATIC_ASSERT\(sizeof\(rkgpu_diag_counters\)\s*==\s*(\d+)')
  if (-not $abiMatch.Success -or -not $sizeMatch.Success) { throw 'cannot read the current WDDM ABI and rkgpu_diag_counters size' }
  $currentAbi = $abiMatch.Groups[1].Value
  $currentSize = $sizeMatch.Groups[1].Value
  $abiHex = '0x{0:X}ull' -f [uint32]$currentAbi
  $generated = [IO.File]::ReadAllText($cfile)
  $changes = @(
    [pscustomobject]@{
      Old = 'C_ASSERT ((unsigned long long)(RKGPU_WDDM_ABI_VERSION) == 0x4ull);'
      New = "C_ASSERT ((unsigned long long)(RKGPU_WDDM_ABI_VERSION_4) == 0x4ull);`nC_ASSERT ((unsigned long long)(RKGPU_WDDM_ABI_VERSION) == $abiHex);"
    },
    [pscustomobject]@{
      Old = '#define GD_O_DIAG_COUNTERS 1048ull'
      New = "#define GD_O_DIAG_COUNTERS ${currentSize}ull"
    },
    [pscustomobject]@{
      Old = 'C_ASSERT (sizeof (rkgpu_diag_counters) == 1048);'
      New = "C_ASSERT ((unsigned long long)(RKGPU_DIAG_COUNTERS_SIZE_ABI4) == 1048ull);`nC_ASSERT (FIELD_OFFSET (rkgpu_diag_counters, process_alloc) == 1048);`nC_ASSERT (sizeof (rkgpu_diag_process_alloc) == 16);`nC_ASSERT (sizeof (rkgpu_diag_counters) == $currentSize);"
    }
  )
  foreach ($change in $changes) {
    if ([regex]::Matches($generated, [regex]::Escape($change.Old)).Count -ne 1) {
      $failed += "legacy ABI assertion not found: $($change.Old)"
    } else {
      $generated = $generated.Replace($change.Old, $change.New)
    }
  }
  [IO.File]::WriteAllText($cfile, $generated, [Text.UTF8Encoding]::new($false))
  Write-Host "  0xE01 compatibility: ABI 4 / 1048 legacy reader and ABI $currentAbi / $currentSize current layout"
}

# 虚拟显示器驱动（idd\idd_vmon_policy.h）不包含内核头，0xE03 的信封与出参常量是手抄的一份。逐个读出它的字面值，
# 与共享头的定义各加一条 C_ASSERT 一起编：共享头改了而 idd 没跟上时编译失败。表里的名字在 idd 头里找不到也算失败。
$iddHeader = Join-Path (Split-Path (Split-Path $Header -Parent) -Parent) 'idd\idd_vmon_policy.h'
$iddPairs = [ordered]@{
  kEscDispState      = 'RKGPU_ESC_DISP_STATE'
  kEscMagic          = 'RKGPU_ESC_MAGIC'
  kEscAbi            = 'RKGPU_WDDM_ABI_VERSION'
  kEscArgsOffset     = 'sizeof(rkgpu_esc_hdr)'
  kDispStateSize     = 'sizeof(rkgpu_disp_state)'
  kDispStateVersion1 = 'RKGPU_DISP_STATE_VERSION_1'
  kDispStateVersion  = 'RKGPU_DISP_STATE_VERSION'
}
$iddText = [IO.File]::ReadAllText($iddHeader)
$iddAsserts = @("`n/* idd\idd_vmon_policy.h 的手抄常量与共享头一致（check-abi.ps1 追加） */")
foreach ($name in $iddPairs.Keys) {
  $m = [regex]::Match($iddText, "(?m)^static constexpr uint32_t $name = (0x[0-9A-Fa-f]+|\d+)u?;")
  if (-not $m.Success) { $failed += "idd constant not found: $name"; continue }
  $iddAsserts += "C_ASSERT ((unsigned long long)($($iddPairs[$name])) == $([uint64]$m.Groups[1].Value)ull);   /* $name */"
}
[IO.File]::AppendAllText($cfile, ($iddAsserts -join "`n") + "`n", [Text.UTF8Encoding]::new($false))
Write-Host "  idd constants: $($iddPairs.Count) from $iddHeader checked against the shared header"

Write-Host '=== 2. compile abi-check.c with MSVC (x64 and ARM64, /W4 /WX)'
$vc = Get-ChildItem 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC' -Directory -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -Last 1
$kitInc = Get-ChildItem 'C:\Program Files (x86)\Windows Kits\10\Include' -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path (Join-Path $_.FullName 'um\windows.h') } | Sort-Object Name | Select-Object -Last 1
if (-not $vc -or -not $kitInc) { throw 'MSVC BuildTools 2022 or the Windows SDK include directory not found' }
$inc = @((Join-Path $vc.FullName 'include'), (Join-Path $kitInc.FullName 'ucrt'), (Join-Path $kitInc.FullName 'um'), (Join-Path $kitInc.FullName 'shared'), (Split-Path $Header -Parent))
Write-Host "  MSVC $($vc.Name), SDK headers $($kitInc.Name)"
foreach ($arch in 'x64', 'arm64') {
  $cl = Join-Path $vc.FullName "bin\Hostx64\$arch\cl.exe"
  if (-not (Test-Path $cl)) { Write-Host "  ($arch compiler not installed, skipped)"; continue }
  # /utf-8：头文件含 UTF-8 中文注释（无 BOM），本机代码页 936，不加会 C4819 并把注释读坏
  $a = @('/nologo', '/c', '/utf-8', '/W4', '/WX', '/TC', "/Fo$(Join-Path $WorkDir "abi-check-$arch.obj")") + ($inc | ForEach-Object { "/I$_" }) + @($cfile)
  $env:VSLANG = '1033'
  $o = & $cl @a 2>&1
  $code = $LASTEXITCODE
  $o | Where-Object { $_ -and $_ -notmatch '^abi-check\.c$' } | ForEach-Object { Write-Host "    $_" }
  if ($code) { Write-Host "  FAIL  $arch (cl exit $code)"; $failed += "cl $arch" } else { Write-Host "  ok    ${arch}: all C_ASSERTs hold" }
}
Write-Host ''
if ($failed) { Write-Host "RESULT: FAIL ($($failed -join ', '))  workdir $WorkDir"; exit 1 }
Write-Host "RESULT: OK  (gpudiag.ps1 matches $Header)  workdir $WorkDir"
exit 0
