# 裁剪与剔除距离的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明与读数行写在同目录 testing.md 的“开发板切片”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-RAST-CLIP'
  Title   = 'Clip and cull distances: the two raster cases and the Vulkan CTS clipping groups pass on the board'
  Minutes = 30
  # 本程序与 deqp-vk 都离屏绘制，屏幕上不画任何内容。
  Visible = 'none'
  Slices  = @(
    # 模块自己的两项（testing.md 的“用例”与“开发板上要看的项”两张表）：raster-clip8 与 raster-cull8 各一条，
    # 走 vkgeom -raster 整组（25 项）。判据只判这两项，别的项属于别的模块；另判没有结构化 ERR 行与内核日志干净。
    # 本片此前被同一轮的设备丢失挡住、从未在板上测到，是这一组最短的确定性读数。
    @{
      Name    = 'vkgeom-raster'
      Seconds = 60
      Steps   = @(
        @{ Name = 'raster'; Session = 'service'; Exe = '{probe}\vkgeom.exe'; Args = @('-raster'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks  = @(
        # 裁剪与剔除两项都没被降低时，两项的形状判据会失败并打印原因，见 testing.md 的“用例”一节。
        @{ Id = 'clip8'; From = 'raster'; Kind = 'match'; Pattern = '^TEST raster-clip8 +PASS' }
        @{ Id = 'cull8'; From = 'raster'; Kind = 'match'; Pattern = '^TEST raster-cull8 +PASS' }
        @{ Id = 'caps'; From = 'raster'; Kind = 'info'; Pattern = 'clipDistance .*cullDistance ' }
        @{ Id = 'result'; From = 'raster'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = 'defects'; From = 'raster'; Kind = 'errors' }
        @{ Id = 'klog'; From = 'raster:klog'; Kind = 'klog-clean' }
      )
    }
    # CTS dEQP-VK.clipping.user_defined 一组（顶点、几何、细分各阶段与自己读距离的片元着色器，1～8 个距离与动态下标）。
    # 这一组正是修法要复跑的：11-01 还有 44 条在几何着色器当生产者时崩溃（断言 nir_src_is_const），16 条片元读剔除
    # 距离的用例画错。caselist 按行原样写进批次、通配不展开，所以按板上 CTS 包的 vk-default\clipping.txt 生成逐行字面清单（vk-default.txt 只是按相对路径引用各分组文件的索引，里面没有用例名）再跑；
    # 清单与条数都留在证据里。
    @{
      Name    = 'cts-user-defined'
      Minutes = 20
      Seconds = 1200
      Why     = 'not yet measured on the board: the whole dEQP-VK.clipping.user_defined group of the board CTS package (vertex, geometry and tessellation stages with 1 to 8 distances and the dynamic-index variants; the 11-01 run had 44 crashes and 16 wrong images here), run by run-deqp-vk.ps1 with 4 processes and batches of 50 so device setup is paid once per batch; the count is printed as CTS-CASES in the evidence and the estimate is up to 3 s per case, budget 1200 s'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 3600; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$f = Join-Path $pkg.FullName 'vk-default\clipping.txt'
if (-not (Test-Path -LiteralPath $f)) { 'CTS-MISSING ' + $f; exit 3 }
$re = [regex]'^dEQP-VK\.clipping\.user_defined\.'
$seen = [Collections.Generic.HashSet[string]]::new()
$cases = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($f)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen.Add($t)) { $cases.Add($t) }
}
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
if ($cases.Count -lt 1) { 'CASELIST cases=0 note=no dEQP-VK.clipping.user_defined case in ' + $f; exit 4 }
$wd = Join-Path $env:TEMP ('clip-user-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
foreach ($c in $cases) { 'CASE ' + $c }
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$odd = @($rows | Where-Object { ($_ -split ',')[1] -notin @('Pass', 'NotSupported') })
$odd | Select-Object -First 300
$rows | Where-Object { ($_ -split ',')[1] -eq 'NotSupported' } | Select-Object -First ([Math]::Max(0, 300 - $odd.Count))
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      Checks  = @(
        @{ Id = 'cts'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES [1-9]\d*$' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        @{ Id = 'pass'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-SUMMARY rows=[1-9]\d* .*Pass=[1-9]\d*' }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）：
        # 崩溃与画错分别记成 Crash 与 Fail，设备丢失记成 DeviceLost。
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'list'; From = 'cts'; Kind = 'info'; Pattern = '^CASE ' }
        @{ Id = 'other'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,(NotSupported|QualityWarning|CompatibilityWarning),' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
        @{ Id = 'pkg'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-PKG ' }
      )
    }
    # CTS dEQP-VK.clipping.clip_volume 一组：带邻接图元与点列表的裁剪体用例，10-31 有 17 条设备丢失。
    # 与上一片同一套写法，只是清单的组名与预算不同（这一组小）。
    @{
      Name    = 'cts-clip-volume'
      Minutes = 8
      Seconds = 400
      Why     = 'not yet measured on the board: the whole dEQP-VK.clipping.clip_volume group of the board CTS package (the adjacency topologies and point lists, which lost the device 17 times on 10-31), run by run-deqp-vk.ps1 with 4 processes and batches of 50; the count is printed as CTS-CASES in the evidence and the estimate is up to 3 s per case, budget 400 s'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1800; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$f = Join-Path $pkg.FullName 'vk-default\clipping.txt'
if (-not (Test-Path -LiteralPath $f)) { 'CTS-MISSING ' + $f; exit 3 }
$re = [regex]'^dEQP-VK\.clipping\.clip_volume\.'
$seen = [Collections.Generic.HashSet[string]]::new()
$cases = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($f)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen.Add($t)) { $cases.Add($t) }
}
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
if ($cases.Count -lt 1) { 'CASELIST cases=0 note=no dEQP-VK.clipping.clip_volume case in ' + $f; exit 4 }
$wd = Join-Path $env:TEMP ('clip-volume-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
foreach ($c in $cases) { 'CASE ' + $c }
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$odd = @($rows | Where-Object { ($_ -split ',')[1] -notin @('Pass', 'NotSupported') })
$odd | Select-Object -First 300
$rows | Where-Object { ($_ -split ',')[1] -eq 'NotSupported' } | Select-Object -First ([Math]::Max(0, 300 - $odd.Count))
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      Checks  = @(
        @{ Id = 'cts'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES [1-9]\d*$' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        @{ Id = 'pass'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-SUMMARY rows=[1-9]\d* .*Pass=[1-9]\d*' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'list'; From = 'cts'; Kind = 'info'; Pattern = '^CASE ' }
        @{ Id = 'other'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,(NotSupported|QualityWarning|CompatibilityWarning),' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
        @{ Id = 'pkg'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-PKG ' }
      )
    }
  )
}
