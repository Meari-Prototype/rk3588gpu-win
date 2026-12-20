# 设备标识与子组扩展的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。
# 按切片组织：引用写 'CMP-FEAT-EXT:<切片名>'。
# CTS 产物与运行脚本不在驱动包里：运行前先把 ARM64 的 CTS 产物目录与 tools\cts\run-opencl-cts.ps1 拷到板上 C:\cts 下
# （docs\compute\opencl-testing\cts\testing.md 的“开发板上的测试 › 拷什么”）；clprobe 经 Upload 从电脑的探针产物目录传到板上。
# 测试程序离屏运行，不建窗口，不出画面。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'CMP-FEAT-EXT'
  Title   = 'OpenCL subgroups: the CTS Subgroups group on the ARM64 rusticl of the package, platform picked by its driver version'
  Minutes = 15
  # none 表示不出画面。
  Visible = 'none'
  # 路径相对 mesa 树。照 README.md 的“代码位置”表列全。
  Paths   = @(
    'src/gallium/drivers/panfrost/pan_device_id.h'
    'src/gallium/drivers/panfrost/pan_subgroup_caps.h'
    'src/gallium/drivers/panfrost/pan_compute_caps.h'
    'src/gallium/drivers/panfrost/pan_screen.c'
    'src/gallium/drivers/panfrost/pan_tex2d_from_buf.h'
    'src/gallium/drivers/panfrost/pan_cmdstream.c'
    'src/gallium/drivers/panfrost/pan_context.c'
    'src/gallium/frontends/rusticl/core/device.rs'
    'src/gallium/frontends/rusticl/api/device.rs'
  )
  Slices  = @(
    # cts-subgroups：快速清单的 Subgroups 一组（subgroups/test_subgroups，不带参数运行全组），用驱动包里 ARM64 的 rusticl。
    # 平台按驱动名选，不按序号：先以 clprobe -icd 直接载入包里的 RusticlOpenCL_arm64.dll，读设备的 driver version
    # （形如 26.0.8 (git-<提交>)），取其中的提交号交给 run-opencl-cts.ps1 的 -ExpectDriver；运行脚本再以 clprobe -loader
    # 列出全部平台，选 driver version 含这个提交号的那一个（tools\cts\run-opencl-cts.ps1 的 Select-OpenClPlatform）。
    # 包里的 OpenCL 驱动同时向系统注册时同一份实现列成两个平台，driver version 相同，脚本取第一个并写一行说明。
    # 期望值：README.md 的“报什么”一表与“开发板判据”一段——设备报 cl_khr_subgroup_shuffle 与
    # cl_khr_subgroup_shuffle_relative，不报 cl_khr_subgroups。CTS 的 *_ext 各项只在设备报 cl_khr_subgroups 时运行，
    # 其余扩展（ballot、vote、clustered_reduce 等）设备不报时各项自己跳过，因此组的结果按跳过的子测试记 NotSupported
    # （运行脚本取子测试里最差的一条，跳过不算失败），只判没有 Fail、Crash、Timeout，并逐项点名该运行的六项：
    # OpenCL 3.0 下按 __opencl_c_subgroups 运行的四个 *_core 项，与设备报了扩展的两个 shuffle 项。
    @{
      Name    = 'cts-subgroups'
      Seconds = 900
      Why     = 'Not measured on the board yet: the Subgroups group has 18 tests in one process; the core and shuffle tests build and run one small kernel per data type and work-group size with the ARM64 rusticl, the rest skip themselves. Estimated at several minutes, budget 900 s with clprobe, the runner and the kernel log; the runner kills the group after 3600 s and the step times out at 4200 s.'
      Parts   = @('opencl')
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Upload = 'arm64/clprobe.exe'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 4200; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
function Get-PeMachine([string]$p) { try { $b = [IO.File]::ReadAllBytes($p); $o = [BitConverter]::ToInt32($b, 0x3c); [int][BitConverter]::ToUInt16($b, $o + 4) } catch { 0 } }
$cts = Get-ChildItem -LiteralPath 'C:\cts' -Directory -ErrorAction SilentlyContinue | Where-Object { (Test-Path -LiteralPath (Join-Path $_.FullName 'opencl_conformance_tests_mesa.csv')) -and ((Get-PeMachine (Join-Path $_.FullName 'subgroups\test_subgroups.exe')) -eq 0xAA64) } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $cts) { 'CTS-SG-MISSING no ARM64 OpenCL CTS directory with subgroups\test_subgroups.exe and opencl_conformance_tests_mesa.csv under C:\cts'; exit 3 }
$run = 'C:\cts\run-opencl-cts.ps1'
if (-not (Test-Path -LiteralPath $run)) { 'CTS-SG-MISSING no ' + $run + ' (copy tools\cts\run-opencl-cts.ps1 there)'; exit 3 }
$icd = '{pkg}\wddm\RusticlOpenCL_arm64.dll'
if (-not (Test-Path -LiteralPath $icd)) { 'CTS-SG-MISSING no RusticlOpenCL_arm64.dll in the wddm directory of the package'; exit 3 }
$probe = '{stage}\arm64\clprobe.exe'
'CTS-SG-PKG ' + $cts.FullName
$dev = @(& $probe -icd $icd 2>&1 | ForEach-Object { "$_" })
$drv = @($dev | Where-Object { $_ -match '^\s+driver version\s+\S' } | Select-Object -First 1)
$ext = @($dev | Where-Object { $_ -match '^\s+extensions\s{2,}\S' } | Select-Object -First 1)
if ($drv.Count -eq 0) { 'CTS-SG-NODEV clprobe -icd printed no device driver version'; $dev | Select-Object -Last 20; exit 4 }
$version = ($drv[0] -replace '^\s+driver version\s+', '').Trim()
'CTS-SG-DRIVER ' + $version
'CTS-SG-EXT ' + $(if ($ext.Count) { ($ext[0] -replace '^\s+extensions\s+', '').Trim() } else { '(none)' })
$want = if ($version -match 'git-([0-9a-f]{7,40})') { $Matches[1] } else { $version }
$wd = Join-Path $env:TEMP ('cts-subgroups-' + (Get-Date -Format yyyyMMdd-HHmmss))
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -CtsDir $cts.FullName -Icd $icd -ExpectDriver $want -ClProbe $probe -Filter '^Subgroups$' -TimeoutSec 3600 -OutDir $wd 2>&1 | ForEach-Object { "$_" }
'CTS-SG-RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'results.csv'
if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -match '^Subgroups' } | ForEach-Object { 'CTS-SG-ROW ' + $_ } } else { 'CTS-SG-NORESULTS ' + $csv }
@(Get-ChildItem -LiteralPath (Join-Path $wd 'logs') -File -ErrorAction SilentlyContinue) | Select-String -Pattern ' FAILED|ERROR:' | Select-Object -First 40 | ForEach-Object { 'CTS-SG-LOG ' + $_.Filename + ': ' + $_.Line.Trim() }
'CTS-SG-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      # 产物或运行脚本没拷到板上时记 SKIP，不读成失败：切片没有运行，条件不满足。
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-SG-MISSING ')
          Text = 'the ARM64 OpenCL CTS artifacts or C:\cts\run-opencl-cts.ps1 are not staged on the board, or the package has no RusticlOpenCL_arm64.dll; copy them there before running this slice'
          Quote = '^CTS-SG-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'pkg'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SG-PKG ' }
        # clprobe -icd 读出包里实体的设备与 driver version：读不到说明实现本身没起来。
        @{ Id = 'driver'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-SG-DRIVER \S' }
        # README.md“开发板判据”一段的扩展取值。
        @{ Id = 'ext-shuffle'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-SG-EXT .*\bcl_khr_subgroup_shuffle\b' }
        @{ Id = 'ext-shuffle-relative'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-SG-EXT .*\bcl_khr_subgroup_shuffle_relative\b' }
        @{ Id = 'ext-no-khr-subgroups'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-SG-EXT .*\bcl_khr_subgroups\b' }
        # 运行脚本按 driver version 选中的平台是 rusticl。
        @{ Id = 'platform'; From = 'cts'; Kind = 'match'; Pattern = '^platform: index=[0-9]+ name="rusticl" driver=' }
        @{ Id = 'runner'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-SG-RUNNER-EXIT 0$' }
        # 一组：跳过的子测试使组记 NotSupported，pass= 与 notsupported= 两项合计为 1，不判各自的取值；失败、崩溃、超时都为 0。
        @{ Id = 'result'; From = 'cts'; Kind = 'match'; Pattern = '^RESULT groups=1 \S+ fail=0 \S+ crash=0 timeout=0 ' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-SG-ROW Subgroups(@\w+)?,(Fail|Crash|Timeout),' }
        # 该运行的六项逐项点名：某项被跳过、改名或失败时这里判不通过，不靠组的结果发现。
        @{ Id = 'core'; From = 'cts'; Kind = 'match'; Count = 4
          Pattern = '^CTS-SG-ROW Subgroups@(sub_group_info_core|work_item_functions_core|subgroup_functions_core|barrier_functions_core),Pass,' }
        @{ Id = 'shuffle'; From = 'cts'; Kind = 'match'; Count = 2; Pattern = '^CTS-SG-ROW Subgroups@subgroup_functions_shuffle(_relative)?,Pass,' }
        @{ Id = 'group'; From = 'cts'; Kind = 'info'; Pattern = '^[0-9]{3} Subgroups: ' }
        @{ Id = 'rows'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SG-ROW ' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SG-ELAPSED ' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
