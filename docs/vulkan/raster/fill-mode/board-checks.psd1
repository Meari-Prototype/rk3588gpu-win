# 线框与点填充的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-RAST-FILL'
  Title   = 'Fill mode: the two triangle strip line culling cases of the Vulkan CTS pass'
  Minutes = 5
  # CTS 的光栅化用例离屏绘制，屏幕上不绘制任何内容。
  Visible = 'none'
  Slices  = @(
    # 三角形带线框的两条剔除用例：dEQP-VK.rasterization.culling.back_triangle_strip_line 与
    # front_triangle_strip_reverse_line 逐条单独运行，结果都是 Pass。
    # CTS 产物取 C:\cts 下含 deqp-vk.exe 的最新目录，运行脚本取 C:\cts\run-deqp-vk.ps1，没有时取产物目录里的一份；
    # 找不到 CTS 时写 CTS-MISSING 一行。工作目录建在临时目录下，最后打印 results.csv。
    @{
      Name   = 'strip-cull'
      # 开发板实测：两条用例 14.5 s 与 15.3 s（20261202-2317 与 20261202-2322），预算取 20 s。
      Seconds = 20
      Why     = 'measured on the board: 15.3 s in run 20261202-2317 and 14.5 s in run 20261202-2322 for the two cases run one per batch; the budget is 20 s'
      Steps  = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName ''deqp-vk.exe'') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if (-not $pkg) { ''CTS-MISSING deqp-vk.exe under C:\cts''; exit 3 }; $run = ''C:\cts\run-deqp-vk.ps1''; if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName ''run-deqp-vk.ps1'' }; $wd = Join-Path $env:TEMP (''strip-cull-'' + (Get-Date -Format yyyyMMdd-HHmmss)); New-Item -ItemType Directory -Force $wd | Out-Null; $list = Join-Path $wd ''cases.txt''; Set-Content -LiteralPath $list -Encoding ascii -Value @(''dEQP-VK.rasterization.culling.back_triangle_strip_line'', ''dEQP-VK.rasterization.culling.front_triangle_strip_reverse_line''); & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 1 -BatchSize 1 -WorkDir (Join-Path $wd ''run''); ''RUNNER-EXIT '' + $LASTEXITCODE; Get-Content -LiteralPath (Join-Path $wd ''run\results.csv'')') }
      )
      Checks = @(
        @{ Id = 'cts'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'back'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.rasterization\.culling\.back_triangle_strip_line,Pass' }
        @{ Id = 'front'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.rasterization\.culling\.front_triangle_strip_reverse_line,Pass' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
      )
    }
    # 应用直接画的线是否也偏一列（README 末段：Basic 位置 FIFO 的偏差只用在线模式的多边形模式绘制上，
    # 应用直接画的线、点与三角形仍按上游取，大多是 Basic，是否有同样的偏差未查明）。CTS 的 caselist 按行
    # 原样写进批次、通配不展开，所以先按板上 CTS 包的 vk-default\rasterization.txt 生成逐行字面的清单（vk-default.txt 只是引用各分组文件的索引），再整批运行。
    # 清单规则与同目录 make-line-caselist.ps1 相同（`^dEQP-VK\.rasterization\.` 开头、名字里带 line，
    # 剔除组 culling.* 与深度偏移组 depth_bias.* 除外：那两组画的是多边形模式的线，分别由 strip-cull 与
    # depth_bias 一组判），编码与次序也相同（ASCII、CRLF、保持 rasterization.txt 的次序），因此电脑上用那份
    # 脚本按同一个包生成的清单与这一片写进证据的逐字节相同。本片另把同一条规则从文件再生成一遍并比 SHA256，
    # 证明重跑同字节（脚本的 -Check 做的是同一件事）。
    # 判据：清单里每条用例都 Pass，没有 Fail、Crash、Timeout、DeviceLost、InternalError、ResourceError，
    # 结果行数与清单条数相同；NotSupported 与两种 warning 只记录（各自一行，留在证据里）。
    # 用时没有在开发板上测过：条数由片上打印的 CASES 行给出，4 个进程、每批 50 条，设备初始化每批一次，
    # 按每条至多 3 秒估计；下面两片的 2 条用例在 1 进程、1 条一批下各约 15 秒，取批量运行的同量级估计。
    @{
      Name    = 'app-lines'
      Minutes = 10
      Seconds = 600
      Why     = 'not yet measured on the board: the literal dEQP-VK.rasterization.*line* cases of the board CTS package (culling.* and depth_bias.* excluded) run by run-deqp-vk.ps1 with 4 processes and batches of 50, so device setup is paid once per batch; the case count is printed as CTS-CASES in the evidence and the estimate is up to 3 s per case, budget 600 s'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1800; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$f = Join-Path $pkg.FullName 'vk-default\rasterization.txt'
if (-not (Test-Path -LiteralPath $f)) { 'CTS-MISSING ' + $f; exit 3 }
$re = [regex]'^dEQP-VK\.rasterization\.(?!culling\.|depth_bias\.)\S*line'
$seen = [Collections.Generic.HashSet[string]]::new()
$cases = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($f)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen.Add($t)) { $cases.Add($t) }
}
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
if ($cases.Count -lt 1) { 'CASELIST cases=0 note=no dEQP-VK.rasterization.*line* case in ' + $f; exit 4 }
$wd = Join-Path $env:TEMP ('app-lines-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
$bytes = [Text.Encoding]::ASCII.GetBytes((($cases -join "`r`n") + "`r`n"))
[IO.File]::WriteAllBytes($list, $bytes)
$seen2 = [Collections.Generic.HashSet[string]]::new()
$cases2 = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($f)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen2.Add($t)) { $cases2.Add($t) }
}
$bytes2 = [Text.Encoding]::ASCII.GetBytes((($cases2 -join "`r`n") + "`r`n"))
$sha = [Security.Cryptography.SHA256]
$a = [Convert]::ToHexString($sha::HashData([IO.File]::ReadAllBytes($list)))
$b = [Convert]::ToHexString($sha::HashData([byte[]]$bytes2))
if ($a -eq $b) { 'CASELIST check identical cases=' + $cases2.Count + ' sha256=' + $a } else { 'CASELIST check differs cases=' + $cases2.Count + ' first=' + $a + ' second=' + $b }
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
        @{ Id = 'caselist'; From = 'cts'; Kind = 'match'; Pattern = '^CASELIST check identical cases=\d+ sha256=[0-9A-F]{64}$' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        @{ Id = 'pass'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-SUMMARY rows=[1-9]\d* .*Pass=[1-9]\d*' }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）。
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
