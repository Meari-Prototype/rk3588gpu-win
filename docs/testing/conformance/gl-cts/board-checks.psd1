# OpenGL 一致性测试的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明、期望值的出处与逐条归因的做法写在同目录 testing.md 的“开发板切片”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'TST-CONF-GLCTS'
  Title   = 'OpenGL CTS short run: the 326 VK-GTS cases of gl46-main.txt run one by one and every case has a result'
  Minutes = 25
  # glcts 把表面建在隐藏窗口上（--deqp-visibility=hidden），屏幕上不画任何内容。
  Visible = 'none'
  Slices  = @(
    # 短跑：gl46 清单里 VK-GTS 模块的 8 组（geometry_shader、tessellation_shader、
    # transform_feedback、transform_feedback2、transform_feedback3、transform_feedback_overflow_query_ARB、
    # separable_programs_tf、pipeline_statistics_query_tests_ARB），按 glcts-groups.psd1 的规则算出来共 326 条，
    # 本片把短跑固定成这一组。
    # 判的是这 326 条逐条都有结果、渲染器是 zink 建在本 GPU 上、整轮没有把运行器判成失败；
    # 通过/失败各几条是读数，不是判据：非通过的名与失败原文在 GLCTS-NONPASS 与 GLCTS-FAILED/GLCTS-ERR 行里，
    # 拿回电脑后按 testing.md 的“开发板切片”第 4 步逐条归因（上游已知的登记进 tools\cts\gl-expect.txt，其余作为本项目的问题提交并附失败原文）。
    @{
      Name    = 'short-326'
      Minutes = 25
      Seconds = 1500
      Why     = '326 cases at up to 3 s each (the estimate the Vulkan CTS slices use for the same board), plus device setup once per batch of 50 and one renderer probe; the renderer check and the per-case log scan add a few seconds'
      Steps   = @(
        @{ Name = 'short'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 2400; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts, C:\cts\glcts -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'glcts.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'GLCTS-MISSING glcts.exe under C:\cts or C:\cts\glcts'; exit 3 }
$run = 'C:\cts\run-glcts.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-glcts.ps1' }
if (-not (Test-Path -LiteralPath $run)) { 'GLCTS-MISSING run-glcts.ps1 next to glcts.exe or under C:\cts'; exit 3 }
'GLCTS-PKG ' + $pkg.FullName
$wd = Join-Path $env:TEMP ('gl46-gts-' + (Get-Date -Format yyyyMMdd-HHmmss))
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -GlVersion 46 -Modules VK-GTS -Jobs 2 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(GLCTS|PLAN|status|results|logs|warn|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
foreach ($r in $rows) { 'GLCTS-CASE ' + $r }
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'GLCTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'GLCTS-COMPLETE ' + $(if ($rows.Count -eq 326) { 'yes' } else { 'no (' + $rows.Count + ' of 326)' })
foreach ($r in @($rows | Where-Object { ($_ -split ',')[1] -ne 'Pass' })) { 'GLCTS-NONPASS ' + $r }
$logs = Join-Path $wd 'run\logs'
$fails = 0
if (Test-Path -LiteralPath $logs) {
  foreach ($f in @(Get-ChildItem -LiteralPath $logs -Filter 'b*.out')) {
    foreach ($l in [IO.File]::ReadLines($f.FullName)) {
      if ($l -match '^FAILED ') { 'GLCTS-FAILED ' + $l.Trim(); $fails++; if ($fails -ge 300) { break } }
    }
    if ($fails -ge 300) { break }
  }
  foreach ($f in @(Get-ChildItem -LiteralPath $logs -Filter 'b*.err')) {
    $n = 0
    foreach ($l in [IO.File]::ReadLines($f.FullName)) {
      if ($l.Trim()) { 'GLCTS-ERR ' + $f.Name + ': ' + $l.Trim(); $n++; if ($n -ge 3) { break } }
    }
  }
}
'GLCTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      # 产物目录在 C:\cts 或 C:\cts\glcts 下一层（开发板上的 GLCTS 包在 C:\cts\glcts\<时间>\，带 run-glcts.ps1、
      # run-deqp-vk.ps1 与 glcts-groups.psd1，旁边 C:\cts\glcts\lib\ 是 test-select.ps1）。两处都没有带 glcts.exe 的目录、
      # 或没有 run-glcts.ps1 时判 SKIP 并写原因：前提没备齐，不是驱动的失败（包 30.26.1214.613 时只找 C:\cts 一层，判了 FAIL）。
      SkipWhen = @(
        @{ Id = 'missing'; From = 'short'; Present = @('(?m)^GLCTS-MISSING ')
          Text = 'the OpenGL CTS package is not staged on the board: no directory under C:\cts or C:\cts\glcts with glcts.exe, or no run-glcts.ps1 next to it or under C:\cts; stage it as testing.md describes before running this slice'
          Quote = '^GLCTS-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'pkg'; From = 'short'; Kind = 'absent'; Pattern = '^GLCTS-MISSING' }
        # 运行器自己的失败行（打包不全、渲染器不符、参数被拒）：出现就不是“跑完 326 条”。
        @{ Id = 'runfail'; From = 'short'; Kind = 'absent'; Pattern = '^GLCTS: FAIL' }
        @{ Id = 'selected'; From = 'short'; Kind = 'match'; Pattern = '^GLCTS: selected groups=8 cases=326$' }
        @{ Id = 'renderer'; From = 'short'; Kind = 'match'; Pattern = '^GLCTS: renderer .* matches zink\.\*Mali-G610' }
        @{ Id = 'done'; From = 'short'; Kind = 'match'; Pattern = '^GLCTS: done exit=0' }
        @{ Id = 'exit'; From = 'short'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'rows'; From = 'short'; Kind = 'match'; Pattern = '^GLCTS-SUMMARY rows=326 ' }
        @{ Id = 'complete'; From = 'short'; Kind = 'match'; Pattern = '^GLCTS-COMPLETE yes$' }
        @{ Id = 'klog'; From = 'short:klog'; Kind = 'klog-clean' }
        @{ Id = 'pkline'; From = 'short'; Kind = 'info'; Pattern = '^GLCTS-PKG ' }
        @{ Id = 'list'; From = 'short'; Kind = 'info'; Pattern = '^GLCTS-CASE ' }
        @{ Id = 'summary'; From = 'short'; Kind = 'info'; Pattern = '^GLCTS-SUMMARY ' }
        @{ Id = 'nonpass'; From = 'short'; Kind = 'info'; Pattern = '^GLCTS-NONPASS ' }
        @{ Id = 'failed'; From = 'short'; Kind = 'info'; Pattern = '^GLCTS-FAILED ' }
        @{ Id = 'errs'; From = 'short'; Kind = 'info'; Pattern = '^GLCTS-ERR ' }
        @{ Id = 'elapsed'; From = 'short'; Kind = 'info'; Pattern = '^GLCTS-ELAPSED ' }
      )
    }
  )
}
