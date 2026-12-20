# WebGL 与 WebGPU 一致性测试的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'TST-CONF-WEB'
  Title   = 'Web conformance runner: stops in session 0 and accepts a group name that contains commas'
  Minutes = 3
  # 两步都不启动 Edge，屏幕上不绘制任何内容。
  Visible = 'none'
  # 判据引用的源码范围：运行器、两个驱动页、两张组表与比对脚本都在这里（README 的“代码位置”表只列了文件，
  # 这里补上目录前缀，改这一层里任何一份都选中本文件）。故障转储按它取 d3d10umd 一侧的日志。
  Paths   = @('tools/webcts/')
  Slices  = @(
    # 会话 0 的停止行与逗号组名。运行器与套件在板上 C:\rock5t\tests\web-cts\<套件名>\（按同目录的组表认出 WebGL 与
    # WebGPU 两个套件）；找不到时写 KIT-MISSING 一行。
    # 第一步经 ssh 落在会话 0：运行器不启动 Edge，写 WEB-CTS: stop reason=session0 一行，以 1 退出。
    # 第二步只算计划（-Plan 不受会话限制）：-Groups api,operation,adapter 在 PowerShell 里拆成三项，选组库拼回成一个组名，
    # 没有 unknown group 一行。
    @{
      Name   = 'session0'
      Steps  = @(
        @{ Name = 's0'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Args = @('-NoProfile', '-Command', '$r = Get-ChildItem -LiteralPath C:\rock5t\tests\web-cts -Filter run-web-cts.ps1 -Recurse -Depth 1 | Where-Object { Test-Path -LiteralPath (Join-Path $_.DirectoryName ''webgl-groups.psd1'') } | Select-Object -First 1; if (-not $r) { ''KIT-MISSING webgl''; exit 3 }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File $r.FullName -Suite webgl -Kit $r.DirectoryName -Versions 2.0.1 -Limit 1 -WorkDir C:\cts\webgl-s0; ''RUNNER-EXIT '' + $LASTEXITCODE') }
        @{ Name = 'comma'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Args = @('-NoProfile', '-Command', '$r = Get-ChildItem -LiteralPath C:\rock5t\tests\web-cts -Filter run-web-cts.ps1 -Recurse -Depth 1 | Where-Object { Test-Path -LiteralPath (Join-Path $_.DirectoryName ''webgpu-groups.psd1'') } | Select-Object -First 1; if (-not $r) { ''KIT-MISSING webgpu''; exit 3 }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File $r.FullName -Suite webgpu -Kit $r.DirectoryName -Plan -Groups api,operation,adapter -WorkDir C:\cts\webgpu-plan; ''RUNNER-EXIT '' + $LASTEXITCODE') }
      )
      Checks = @(
        @{ Id = 's0.kit'; From = 's0'; Kind = 'absent'; Pattern = '^KIT-MISSING' }
        @{ Id = 's0.stop'; From = 's0'; Kind = 'match'; Pattern = 'WEB-CTS: stop reason=session0' }
        @{ Id = 's0.exit'; From = 's0'; Kind = 'match'; Pattern = '^RUNNER-EXIT 1$' }
        @{ Id = 'comma.kit'; From = 'comma'; Kind = 'absent'; Pattern = '^KIT-MISSING' }
        @{ Id = 'comma.plan'; From = 'comma'; Kind = 'match'; Pattern = 'WEB-CTS: plan suite=webgpu' }
        @{ Id = 'comma.known'; From = 'comma'; Kind = 'absent'; Pattern = 'unknown group' }
        @{ Id = 'comma.exit'; From = 'comma'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
      )
    }
    # 五页在会话 1 单独复跑（2026-11-14 那次 1.0.4 的 971 页里，只有这五页按七段口径算成 driver）。
    # 五项在会话 1 里经 -Pages 逐页跑，选页规则见同目录 testing.md 的“开发板测试”第 3 步；页名与 11-14 的
    # 结果行同形（samples\board-1.0.4-9fail-10pass.jsonl 的 url 列）。
    # 判的是“五页各有一条结果、适配器是本 GPU、没有停在会话 0”：这五页现在通过还是失败是读数，不是判据——
    # 仍在失败的，按 testing.md 的“开发板测试”第 7 步用 PAGE 行的 status 与 first= 逐页查 d3d10umd。
    # 逐页看失败的原文与 GL/ANGLE 侧读数用下面的 x-t484-page-*（一页一片；本片是整段跑，一次 Edge、
    # 一条 PAGES-SUMMARY，失败页只留 first= 一行）。两处各判各的：本片是常设判据，那几片是探针。
    # 轮次语义（运行器这一版）：每轮真跑是缺省，上一轮留在 -WorkDir 里的 finished/results/info 先被挪进
    # stale-<时刻>\（写 FRESH moved …）；只有显式 -Resume 才复用，复用时写 REUSED results of … 与
    # WEB-CTS: skip reason=reused，退出码 3；真跑了却没见到 info 行时写 adapter: not seen …，退出码 4。
    # 本片按这三条各留一处置：REUSED 与退出码 3 判 SKIP（复用的一轮一页没跑，不能按上一轮的读数判本片）、
    # absent 'REUSED results of ' 兜住打印了 REUSED 却以 0 退出的情形、adapter: not seen 与 RUNNER-EXIT 各算一条 info。
    @{
      Name    = 'webgl-104-five-pages'
      Minutes = 3
      Seconds = 300
      Why     = 'five pages of the 1.0.4 list: Edge start and stop once, the five pages at 0.2 s to 1.8 s each (texture-size-cube-maps took 917 ms on 11-14), and the 420 s stall guard is per page, so the budget is the stall guard for one page plus the rest'
      Steps   = @(
        @{ Name = 'five'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$kit = Get-ChildItem -LiteralPath C:\rock5t\tests\web-cts -Filter run-web-cts.ps1 -Recurse -Depth 1 | Where-Object { Test-Path -LiteralPath (Join-Path $_.DirectoryName 'webgl-groups.psd1') } | Select-Object -First 1
if (-not $kit) { 'KIT-MISSING webgl'; exit 3 }
$pars = (Get-Command -Name $kit.FullName).Parameters
if (-not $pars.ContainsKey('Pages')) { 'KIT-STALE ' + $kit.FullName + ' has no -Pages parameter'; exit 3 }
# 探 -Resume：-Fresh/-Resume 与 REUSED/退出码 3、adapter: not seen/退出码 4 是同一处改动，-Pages 那种探针探不出它。
# 旧的一份运行器会按上一轮留下的 finished-1.0.4.txt 把这一轮当作已跑完，五页一页不跑、连 adapter: 行都不写
# （包 30.26.1214.2325 那一次的 FAIL 就是这么来的）。
if (-not $pars.ContainsKey('Resume')) { 'RUNNER-STALE ' + $kit.FullName + ' has no -Fresh/-Resume: it would reuse an earlier round instead of running the five pages'; exit 3 }
$pages = @(
  'sdk/tests/conformance/context/context-attributes-alpha-depth-stencil-antialias.html'
  'sdk/tests/conformance/extensions/webgl-polygon-mode.html'
  'sdk/tests/conformance/rendering/out-of-bounds-array-buffers.html'
  'sdk/tests/conformance/textures/misc/texture-size.html'
  'sdk/tests/conformance/textures/misc/texture-size-cube-maps.html')
$wd = 'C:\cts\webgl-104-five'
'KIT ' + $kit.DirectoryName + ' pages=' + $pars.ContainsKey('Pages') + ' fresh=' + $pars.ContainsKey('Fresh') + ' resume=' + $pars.ContainsKey('Resume') + ' adapterwait=' + $pars.ContainsKey('AdapterWaitSec')
# -Fresh 与缺省同义，写在明处：这一轮真跑五页，不复用 -WorkDir 里上一轮的 finished/results。
& $kit.FullName -Suite webgl -Kit $kit.DirectoryName -Versions 1.0.4 -Pages $pages -WorkDir $wd -Fresh -AdapterWaitSec 60
'RUNNER-EXIT ' + $LASTEXITCODE
$rows = [Collections.Generic.List[object]]::new()
$res = Join-Path $wd 'results-1.0.4.jsonl'
if (Test-Path -LiteralPath $res) {
  foreach ($l in [IO.File]::ReadLines($res)) { if ($l.Trim()) { $rows.Add(($l | ConvertFrom-Json)) } }
}
foreach ($r in $rows) {
  $first = ''
  if ($r.PSObject.Properties['msgs'] -and @($r.msgs).Count -gt 0) { $first = ("$(@($r.msgs)[0])" -replace '\s+', ' ') }
  if ($first.Length -gt 120) { $first = $first.Substring(0, 120) }
  'PAGE {0} {1} first={2}' -f $r.status, $r.url, $first
}
$by = @{}
foreach ($r in $rows) { $k = "$($r.status)"; $by[$k] = 1 + [int]$by[$k] }
'PAGES-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
$done = 0
foreach ($p in $pages) { if (@($rows | Where-Object { $_.url -eq $p }).Count -eq 1) { $done++ } }
'PAGES-COMPLETE ' + $(if ($done -eq $pages.Count) { 'yes' } else { 'no (' + $done + ' of ' + $pages.Count + ')' })
'@) }
      )
      # 运行器在本进程里调用：经 pwsh -File 调用时 $pages 拆成五个独立的参数，只有第一页落进 -Pages，第二页报
      # “找不到接受自变量的位置参数”，一页没跑（包 30.26.1214.715）。
      # 板上套件里的 run-web-cts.ps1 早于 -Pages 时判 SKIP 并写原因：套件要按 tools\webcts\run-web-cts.ps1
      # 重新部署（包 30.26.1214.613：套件 20261128-tstconf 的运行器不认 -Pages，五页一页没跑，判了 FAIL）。
      SkipWhen = @(
        @{ Id = 'stale-kit'; From = 'five'; Present = @('(?m)^KIT-STALE ')
          Text = 'the run-web-cts.ps1 of the web CTS kit on the board predates -Pages; copy tools\webcts\run-web-cts.ps1 of the repository into that kit before running this slice'
          Quote = '^KIT-STALE ' }
        @{ Id = 'old-runner'; From = 'five'; Present = @('(?m)^RUNNER-STALE ')
          Text = 'the run-web-cts.ps1 of the web CTS kit on the board predates the every-round-is-fresh fix (-Fresh/-Resume): it would count the finished marker of an earlier round as this round and run no page at all; copy tools\webcts\run-web-cts.ps1 of the repository into that kit'
          Quote = '^RUNNER-STALE ' }
        @{ Id = 'reused'; From = 'five'; Present = @('(?m)^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d REUSED results of ', '(?m)^RUNNER-EXIT 3$')
          Text = 'the runner reused the results of an earlier round (REUSED results of …, exit 3): no page ran this round, so this slice has no reading; run it again without -Resume'
          Quote = 'REUSED results of ' }
      )
      Checks  = @(
        @{ Id = 'kit'; From = 'five'; Kind = 'absent'; Pattern = '^KIT-MISSING' }
        # 复用的一轮一页没跑（SkipWhen 已先判 SKIP）：万一它打印了 REUSED 却以 0 退出，这里判 FAIL，不按上一轮的读数过。
        @{ Id = 'noreuse'; From = 'five'; Kind = 'absent'; Pattern = 'REUSED results of ' }
        # 会话 0 的停止行出现，说明这一步没转到会话 1（BoardSessions 的 console 转发没生效），五页都没跑。
        @{ Id = 'session'; From = 'five'; Kind = 'absent'; Pattern = 'WEB-CTS: stop reason=session0' }
        # 运行器自己写的行（它的 Say）带 'yyyy-MM-dd HH:mm:ss ' 前缀，这两条从前缀之后配；RUNNER-EXIT、PAGE 等是本步写的，没有前缀。
        @{ Id = 'adapter'; From = 'five'; Kind = 'match'; Pattern = '^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d adapter: renderer=.*(RK3588|Mali-G610)' }
        @{ Id = 'done'; From = 'five'; Kind = 'match'; Pattern = '^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d WEB-CTS: done suite=webgl versions=1\.0\.4 results=5 ' }
        @{ Id = 'exit'; From = 'five'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'rows'; From = 'five'; Kind = 'match'; Pattern = '^PAGES-SUMMARY rows=5 ' }
        @{ Id = 'complete'; From = 'five'; Kind = 'match'; Pattern = '^PAGES-COMPLETE yes$' }
        @{ Id = 'klog'; From = 'five:klog'; Kind = 'klog-clean' }
        @{ Id = 'kitline'; From = 'five'; Kind = 'info'; Pattern = '^KIT ' }
        @{ Id = 'pages'; From = 'five'; Kind = 'info'; Pattern = '^PAGE ' }
        @{ Id = 'summary'; From = 'five'; Kind = 'info'; Pattern = '^PAGES-SUMMARY ' }
        # 退出码 4 = 真跑了但整轮没见到 info 行（渲染器未核对）：adapter 那条 match 判据会先判 FAIL，这两条把读数写出来。
        @{ Id = 'exitline'; From = 'five'; Kind = 'info'; Pattern = '^RUNNER-EXIT ' }
        @{ Id = 'noseen'; From = 'five'; Kind = 'info'; Pattern = 'adapter: not seen ' }
      )
    }
    # 逐页切片（一页一片）。webgl-104-five-pages 是整段跑：一次 Edge、一条
    # PAGES-SUMMARY，失败的页只留 first= 一行（120 字符），既看不出是页面里的哪一条用例，也带不回 GL/ANGLE
    # 一侧的读数。这一片把一页单独再跑一遍：-Pages 只给那一页（路径与 webgl-104-five-pages 表里的五条逐字
    # 相同，选中规则见 testing.md 的“开发板测试”第 3 步），工作目录各自一份（同一个工作目录里上一轮留下的
    # finished-<版本>.txt 会让运行器一页都不跑），本步再把结果行原文（RAW 行，不截断）、本次启动的 Edge 日志
    # 里的错误行（GLLOG 行）与驱动自己那份日志里的抗锯齿读数（UMLOG 行，见 testing.md）打进证据。
    # 与 webgl-104-five-pages 的关系：那一片判“五页各有一条结果、适配器是本 GPU、没停在会话 0”，是常设判据；
    # 这一片是探针，判据只有 info、一条 absent 与 klog-clean（跑出来的失败原文是读数，不是判定条件）。
    #
    # 去留（2026-12-15 的读数之后）：原来五片（context-attrs / polygon-mode / oob-array-buffers / texture-size /
    # texture-size-cube-maps）里，polygon-mode、texture-size、texture-size-cube-maps 三页已判 PASS 且没有遗留
    # 问题，三片连同它们的探针已删（2026-12-15 开发板实测，三页各自 RAW 行的 status=pass）。
    # 留下的两片各挂一个还没答的问题：
    #   - x-t484-page-oob-array-buffers：越界取顶点打到未映射页（页错误，README 的“越界取数”一条）；
    #     修法在 mesa 侧的零尾巴（VbRobustPolicy.h），要这一片 6/0 且 klog-clean 才算答完；
    #   - x-t484-page-context-attrs：抗锯齿那 8 条（WebGL 说 antialias:true 而实际没有多重采样）；
    #     要这一片的 UMLOG 行判 ANGLE 到底有没有要 4x，见 testing.md。
    # 两个问题都答完、读数进证据之后，这两片与这段注释一起删，只留 webgl-104-five-pages 作回归。
    # 轮次语义（运行器这一版）：每轮真跑是缺省，上一轮留在工作目录里的 finished/results/info 先被挪进
    # stale-<时刻>\（写 FRESH moved …）；只有显式 -Resume 才复用，复用时写 REUSED results of … 与
    # WEB-CTS: skip reason=reused，退出码 3；真跑了却没见到 info 行时写 adapter: not seen …，退出码 4。
    # 所以这三条各留一处置：REUSED 与退出码 3 判 SKIP（没真跑就没有读数）、absent 'REUSED results of ' 兜住
    # 打印了 REUSED 却以 0 退出的情形、adapter: not seen 与 RUNNER-EXIT 各算一条 info；板上套件里的运行器
    # 没有 -Fresh/-Resume 时同样判 SKIP（它会拿上一轮的 finished 当作这一轮已跑完，一页都不跑——包
    # 30.26.1214.2325 就是这么复用 12-14 的结果的）。
    @{
      Name    = 'x-t484-page-context-attrs'
      Minutes = 1
      Seconds = 120
      Why     = 'one-time probe, deleted after the failing pages are attributed: one page only, so the budget is Edge start and stop once, that page at 0.2 s to 1.8 s, and the 60 s adapter wait; the 420 s stall guard is not expected to be reached'
      Steps   = @(
        @{ Name = 'page'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$page = 'sdk/tests/conformance/context/context-attributes-alpha-depth-stencil-antialias.html'
$kit = Get-ChildItem -LiteralPath C:\rock5t\tests\web-cts -Filter run-web-cts.ps1 -Recurse -Depth 1 | Where-Object { Test-Path -LiteralPath (Join-Path $_.DirectoryName 'webgl-groups.psd1') } | Select-Object -First 1
if (-not $kit) { 'KIT-MISSING webgl'; exit 3 }
$pars = (Get-Command -Name $kit.FullName).Parameters
if (-not $pars.ContainsKey('Pages')) { 'KIT-STALE ' + $kit.FullName + ' has no -Pages parameter'; exit 3 }
# 探 -Resume：-Fresh/-Resume 与 REUSED/退出码 3、adapter: not seen/退出码 4 是同一处改动，-Pages 那种探针
# 探不出它。旧的一份运行器会按上一轮的 finished-<版本>.txt 跳过本页，连 adapter: 行都不写。
if (-not $pars.ContainsKey('Resume')) { 'RUNNER-STALE ' + $kit.FullName + ' has no -Fresh/-Resume: it would reuse an earlier round instead of running this page'; exit 3 }
'KIT ' + $kit.DirectoryName + ' pages=' + $pars.ContainsKey('Pages') + ' fresh=' + $pars.ContainsKey('Fresh') + ' resume=' + $pars.ContainsKey('Resume') + ' adapterwait=' + $pars.ContainsKey('AdapterWaitSec')
$wd = 'C:\cts\t484-page-context-attrs'
New-Item -ItemType Directory -Force -Path $wd | Out-Null
# 本次运行的起点：下面取驱动日志时只要这之后写过的文件（更旧的是上一轮的）。
$t0 = Get-Date
$pages = @($page)
& $kit.FullName -Suite webgl -Kit $kit.DirectoryName -Versions 1.0.4 -Pages $pages -WorkDir $wd -Fresh -AdapterWaitSec 60
'RUNNER-EXIT ' + $LASTEXITCODE
$rows = [Collections.Generic.List[object]]::new()
$res = Join-Path $wd 'results-1.0.4.jsonl'
if (Test-Path -LiteralPath $res) {
  foreach ($l in [IO.File]::ReadLines($res)) { if ($l.Trim()) { 'RAW ' + $l; $rows.Add(($l | ConvertFrom-Json)) } }
}
foreach ($r in $rows) {
  $first = ''
  if ($r.PSObject.Properties['msgs'] -and @($r.msgs).Count -gt 0) { $first = ("$(@($r.msgs)[0])" -replace '\s+', ' ') }
  if ($first.Length -gt 120) { $first = $first.Substring(0, 120) }
  'PAGE {0} {1} first={2}' -f $r.status, $r.url, $first
}
$by = @{}
foreach ($r in $rows) { $k = "$($r.status)"; $by[$k] = 1 + [int]$by[$k] }
'PAGES-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'PAGES-COMPLETE ' + $(if (@($rows | Where-Object { $_.url -eq $page }).Count -eq 1) { 'yes' } else { 'no' })
# 只倒回最近两次启动的 Edge 日志（更旧的是上一轮的），一共最多 400 行。
$buf = 0
foreach ($lg in @(Get-ChildItem -LiteralPath $wd -Filter 'edge-*.log' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 2)) {
  $n = 0
  foreach ($ln in [IO.File]::ReadLines($lg.FullName)) {
    if ($ln -match 'ERROR|WARNING|ANGLE|GL_INVALID|GL_OUT_OF_MEMORY|CONTEXT_LOST|context lost|D3D11|shader|validate|Unsupported|out of memory') {
      if ($buf -lt 400) { 'GLLOG ' + $lg.Name + ' ' + $ln; $buf++ }
      $n++
    }
  }
  'GLLOG-COUNT ' + $lg.Name + ' matches=' + $n + ' bytes=' + $lg.Length
}
'WORKDIR ' + $wd + ' files=' + ((@(Get-ChildItem -LiteralPath $wd -File | ForEach-Object { $_.Name })) -join ',')
# 抗锯齿那 8 条的读数：驱动自己那份日志（C:\rock5t\tmp\d3d10umd-<pid>.log）里。
# 抗锯齿相关的关键行本来就在写——"CheckMultisampleQualityLevels: … samples=<n> -> <档数>"
#（运行时问驱动的档数）与 "CreateResource … multisampled <格式> <宽>x<高> … samples="
#（我们按 SampleDesc.Count 建了多重采样的渲染目标）。两行合起来能分开三件事：
#   - 一行都没有：ANGLE 没要到多重采样（要查它挑配置那一步，不是我们的资源路径）；
#   - 有档数行、没有 multisampled 行：ANGLE 要了，运行环境没拿这个档去建目标；
#   - 两行都有：目标建了，问题在覆盖或解析（再看像素）。
# 只取本次运行之后写过的文件（更旧的是上一轮的），每个文件最多 200 行。
$umdBuf = 0
$umdFiles = @(Get-ChildItem -LiteralPath 'C:\rock5t\tmp' -Filter 'd3d10umd-*.log' -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $t0.AddSeconds(-30) } | Sort-Object LastWriteTime -Descending | Select-Object -First 4)
'UMLOG-FILES ' + $umdFiles.Count + ' since ' + $t0.ToString('HH:mm:ss') + ' ' + (($umdFiles | ForEach-Object { $_.Name + '(' + $_.LastWriteTime.ToString('HH:mm:ss') + ',' + $_.Length + 'B)' }) -join ' ')
foreach ($lg in $umdFiles) {
  $n = 0
  foreach ($ln in [IO.File]::ReadLines($lg.FullName)) {
    if ($ln -match 'CheckMultisampleQualityLevels|multisampled|ResolveSub|fl101:') {
      if ($umdBuf -lt 200) { 'UMLOG ' + $lg.Name + ' ' + $ln; $umdBuf++ }
      $n++
    }
  }
  'UMLOG-COUNT ' + $lg.Name + ' matches=' + $n + ' bytes=' + $lg.Length
}
'@) }
      )
      SkipWhen = @(
        @{ Id = 'stale-kit'; From = 'page'; Present = @('(?m)^KIT-STALE ')
          Text = 'the run-web-cts.ps1 of the web CTS kit on the board predates -Pages; copy tools\webcts\run-web-cts.ps1 of the repository into that kit before running this slice'
          Quote = '^KIT-STALE ' }
        @{ Id = 'old-runner'; From = 'page'; Present = @('(?m)^RUNNER-STALE ')
          Text = 'the run-web-cts.ps1 of the web CTS kit on the board predates the every-round-is-fresh fix (-Fresh/-Resume): it would count the finished marker of an earlier round as this round and run no page at all; copy tools\webcts\run-web-cts.ps1 of the repository into that kit'
          Quote = '^RUNNER-STALE ' }
        @{ Id = 'reused'; From = 'page'; Present = @('(?m)^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d REUSED results of ', '(?m)^RUNNER-EXIT 3$')
          Text = 'the runner reused the results of an earlier round (REUSED results of …, exit 3): no page ran this round, so this slice has no reading; run it again without -Resume'
          Quote = 'REUSED results of ' }
      )
      Checks  = @(
        @{ Id = 'kitline'; From = 'page'; Kind = 'info'; Pattern = '^KIT ' }
        @{ Id = 'start'; From = 'page'; Kind = 'info'; Pattern = 'WEB-CTS: start ' }
        @{ Id = 'fresh'; From = 'page'; Kind = 'info'; Pattern = 'FRESH moved ' }
        @{ Id = 'adapter'; From = 'page'; Kind = 'info'; Pattern = 'adapter: ' }
        @{ Id = 'noseen'; From = 'page'; Kind = 'info'; Pattern = 'adapter: not seen ' }
        @{ Id = 'done'; From = 'page'; Kind = 'info'; Pattern = 'WEB-CTS: done ' }
        @{ Id = 'exitline'; From = 'page'; Kind = 'info'; Pattern = '^RUNNER-EXIT ' }
        @{ Id = 'noreuse'; From = 'page'; Kind = 'absent'; Pattern = 'REUSED results of ' }
        @{ Id = 'raw'; From = 'page'; Kind = 'info'; Pattern = '^RAW ' }
        @{ Id = 'pages'; From = 'page'; Kind = 'info'; Pattern = '^PAGE ' }
        @{ Id = 'summary'; From = 'page'; Kind = 'info'; Pattern = '^PAGES-SUMMARY ' }
        @{ Id = 'gllog'; From = 'page'; Kind = 'info'; Pattern = '^GLLOG ' }
        @{ Id = 'umdlog'; From = 'page'; Kind = 'info'; Pattern = '^UMLOG ' }
        @{ Id = 'umdfiles'; From = 'page'; Kind = 'info'; Pattern = '^UMLOG-FILES ' }
        @{ Id = 'klog'; From = 'page:klog'; Kind = 'klog-clean' }
      )
    }
    @{
      Name    = 'x-t484-page-oob-array-buffers'
      Minutes = 1
      Seconds = 120
      Why     = 'one-time probe, deleted after the failing pages are attributed: one page only, so the budget is Edge start and stop once, that page at 0.2 s to 1.8 s, and the 60 s adapter wait; the 420 s stall guard is not expected to be reached'
      Steps   = @(
        @{ Name = 'page'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$page = 'sdk/tests/conformance/rendering/out-of-bounds-array-buffers.html'
$kit = Get-ChildItem -LiteralPath C:\rock5t\tests\web-cts -Filter run-web-cts.ps1 -Recurse -Depth 1 | Where-Object { Test-Path -LiteralPath (Join-Path $_.DirectoryName 'webgl-groups.psd1') } | Select-Object -First 1
if (-not $kit) { 'KIT-MISSING webgl'; exit 3 }
$pars = (Get-Command -Name $kit.FullName).Parameters
if (-not $pars.ContainsKey('Pages')) { 'KIT-STALE ' + $kit.FullName + ' has no -Pages parameter'; exit 3 }
# 探 -Resume：-Fresh/-Resume 与 REUSED/退出码 3、adapter: not seen/退出码 4 是同一处改动，-Pages 那种探针
# 探不出它。旧的一份运行器会按上一轮的 finished-<版本>.txt 跳过本页，连 adapter: 行都不写。
if (-not $pars.ContainsKey('Resume')) { 'RUNNER-STALE ' + $kit.FullName + ' has no -Fresh/-Resume: it would reuse an earlier round instead of running this page'; exit 3 }
'KIT ' + $kit.DirectoryName + ' pages=' + $pars.ContainsKey('Pages') + ' fresh=' + $pars.ContainsKey('Fresh') + ' resume=' + $pars.ContainsKey('Resume') + ' adapterwait=' + $pars.ContainsKey('AdapterWaitSec')
$wd = 'C:\cts\t484-page-oob-array-buffers'
New-Item -ItemType Directory -Force -Path $wd | Out-Null
$pages = @($page)
& $kit.FullName -Suite webgl -Kit $kit.DirectoryName -Versions 1.0.4 -Pages $pages -WorkDir $wd -Fresh -AdapterWaitSec 60
'RUNNER-EXIT ' + $LASTEXITCODE
$rows = [Collections.Generic.List[object]]::new()
$res = Join-Path $wd 'results-1.0.4.jsonl'
if (Test-Path -LiteralPath $res) {
  foreach ($l in [IO.File]::ReadLines($res)) { if ($l.Trim()) { 'RAW ' + $l; $rows.Add(($l | ConvertFrom-Json)) } }
}
foreach ($r in $rows) {
  $first = ''
  if ($r.PSObject.Properties['msgs'] -and @($r.msgs).Count -gt 0) { $first = ("$(@($r.msgs)[0])" -replace '\s+', ' ') }
  if ($first.Length -gt 120) { $first = $first.Substring(0, 120) }
  'PAGE {0} {1} first={2}' -f $r.status, $r.url, $first
}
$by = @{}
foreach ($r in $rows) { $k = "$($r.status)"; $by[$k] = 1 + [int]$by[$k] }
'PAGES-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'PAGES-COMPLETE ' + $(if (@($rows | Where-Object { $_.url -eq $page }).Count -eq 1) { 'yes' } else { 'no' })
# 只倒回最近两次启动的 Edge 日志（更旧的是上一轮的），一共最多 400 行。
$buf = 0
foreach ($lg in @(Get-ChildItem -LiteralPath $wd -Filter 'edge-*.log' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 2)) {
  $n = 0
  foreach ($ln in [IO.File]::ReadLines($lg.FullName)) {
    if ($ln -match 'ERROR|WARNING|ANGLE|GL_INVALID|GL_OUT_OF_MEMORY|CONTEXT_LOST|context lost|D3D11|shader|validate|Unsupported|out of memory') {
      if ($buf -lt 400) { 'GLLOG ' + $lg.Name + ' ' + $ln; $buf++ }
      $n++
    }
  }
  'GLLOG-COUNT ' + $lg.Name + ' matches=' + $n + ' bytes=' + $lg.Length
}
'WORKDIR ' + $wd + ' files=' + ((@(Get-ChildItem -LiteralPath $wd -File | ForEach-Object { $_.Name })) -join ',')
'@) }
      )
      SkipWhen = @(
        @{ Id = 'stale-kit'; From = 'page'; Present = @('(?m)^KIT-STALE ')
          Text = 'the run-web-cts.ps1 of the web CTS kit on the board predates -Pages; copy tools\webcts\run-web-cts.ps1 of the repository into that kit before running this slice'
          Quote = '^KIT-STALE ' }
        @{ Id = 'old-runner'; From = 'page'; Present = @('(?m)^RUNNER-STALE ')
          Text = 'the run-web-cts.ps1 of the web CTS kit on the board predates the every-round-is-fresh fix (-Fresh/-Resume): it would count the finished marker of an earlier round as this round and run no page at all; copy tools\webcts\run-web-cts.ps1 of the repository into that kit'
          Quote = '^RUNNER-STALE ' }
        @{ Id = 'reused'; From = 'page'; Present = @('(?m)^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d REUSED results of ', '(?m)^RUNNER-EXIT 3$')
          Text = 'the runner reused the results of an earlier round (REUSED results of …, exit 3): no page ran this round, so this slice has no reading; run it again without -Resume'
          Quote = 'REUSED results of ' }
      )
      Checks  = @(
        @{ Id = 'kitline'; From = 'page'; Kind = 'info'; Pattern = '^KIT ' }
        @{ Id = 'start'; From = 'page'; Kind = 'info'; Pattern = 'WEB-CTS: start ' }
        @{ Id = 'fresh'; From = 'page'; Kind = 'info'; Pattern = 'FRESH moved ' }
        @{ Id = 'adapter'; From = 'page'; Kind = 'info'; Pattern = 'adapter: ' }
        @{ Id = 'noseen'; From = 'page'; Kind = 'info'; Pattern = 'adapter: not seen ' }
        @{ Id = 'done'; From = 'page'; Kind = 'info'; Pattern = 'WEB-CTS: done ' }
        @{ Id = 'exitline'; From = 'page'; Kind = 'info'; Pattern = '^RUNNER-EXIT ' }
        @{ Id = 'noreuse'; From = 'page'; Kind = 'absent'; Pattern = 'REUSED results of ' }
        @{ Id = 'raw'; From = 'page'; Kind = 'info'; Pattern = '^RAW ' }
        @{ Id = 'pages'; From = 'page'; Kind = 'info'; Pattern = '^PAGE ' }
        @{ Id = 'summary'; From = 'page'; Kind = 'info'; Pattern = '^PAGES-SUMMARY ' }
        @{ Id = 'gllog'; From = 'page'; Kind = 'info'; Pattern = '^GLLOG ' }
        @{ Id = 'klog'; From = 'page:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
