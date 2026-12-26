# 管线统计与图元生成查询的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”“一致性测试”与“开发板判据”三节。
# 两个切片都离屏运行：vkgeom 画进 64x64 的离屏画布再读回，一致性测试画进离屏图像，不建窗口，屏幕上不画任何内容。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-GTS-STATS'
  Title   = 'Pipeline statistics and primitives generated queries: vkgeom -stats twenty times and three CTS groups of VK_EXT_primitives_generated_query'
  Minutes = 10
  Visible = 'none'
  # 路径相对各自的仓库：探针与运行脚本在本仓库，src 在 mesa 树。照 README.md 的“代码位置”表列全。
  Paths   = @(
    'mesa/tests/vkgeom/'
    'tools/cts/run-deqp-vk.ps1'
    'src/panfrost/vulkan/panvk_query_pool.h'
    'src/panfrost/vulkan/panvk_vX_query_pool.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_query.c'
    'src/panfrost/vulkan/panvk_query_copy.h'
    'src/panfrost/vulkan/csf/panvk_cmd_buffer.h'
    'src/panfrost/vulkan/panvk_vX_shader.c'
    'src/panfrost/vulkan/panvk_vX_shader_variants.c'
    'src/panfrost/vulkan/panvk_nir_lower_poly.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c'
    'src/panfrost/vulkan/panvk_cmd_gs_params.h'
    'src/panfrost/libpan/draw_helper.cl'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_tess.c'
    'src/panfrost/vulkan/panvk_cmd_tess_params.h'
    'src/panfrost/libpan/statistics.cl'
    'src/panfrost/libpan/tessellation.cl'
    'src/poly/cl/tessellator.h'
    'src/poly/geometry.h'
  )
  Slices  = @(
    # stats：testing.md“开发板测试”表的“统计组”与“渲染通道中途的计数内核”两行合在一片：ARM64 上把 vkgeom -stats
    # 运行 20 次，每次都是 8 项全过（RESULT pass=8 fail=0 skip=0 exit=0），每次 stats-heavy-first 都 PASS，每次的内核日志
    # 都干净。开发板只看 ARM64 版（testing.md 同一节）。vkgeom 不在驱动包里，取电脑上探针产物目录的 arm64 一份。
    # 没有本切片的实测：每次一个 vkgeom 进程（建设备、编着色器、八项各一次提交）与一次内核日志读取，按每次约 6 s 估
    # 120 s，预算取两倍。
    @{
      Name    = 'stats'
      Seconds = 240
      Why     = 'not yet measured on the board: twenty vkgeom -stats runs on arm64 (the count is from testing.md, the mid render pass counter kernel row), each with its own kernel log, estimated at about 6 s per run, budget about twice that'
      Steps   = @(
        @{ Name = 'stats'; Session = 'service'; Upload = 'arm64/vkgeom.exe'; Exe = '{stage}\arm64\vkgeom.exe'; Args = @('-stats')
          TimeoutSec = 120; KernelLog = $true
          Repeat = @{ Count = 20; Why = 'testing.md, board test table, mid render pass counter kernel row: run vkgeom -stats 20 times and stats-heavy-first must pass every time' } }
      )
      Checks  = @(
        @{ Id = 'result.{iter}'; From = 'stats'; Kind = 'match'; Pattern = '^RESULT pass=8 fail=0 skip=0 exit=0 ' }
        @{ Id = 'heavy.{iter}'; From = 'stats'; Kind = 'match'; Pattern = '^TEST stats-heavy-first +PASS ' }
        @{ Id = 'nofail.{iter}'; From = 'stats'; Kind = 'absent'; Pattern = '^TEST \S+\s+(FAIL|SKIP)' }
        @{ Id = 'klog.{iter}'; From = 'stats:klog'; Kind = 'klog-clean' }
      )
    }
    # cts-pgq：testing.md“一致性测试”一节图元生成查询的三组，共 592 条（vulkan-cts-1.4.4.2 的
    # vk-default\transform-feedback.txt）：
    #   get.queue_reset.32bit.{vert,tese}.* 中以 .single_draw.pqg_first.after 结尾的 112 条；
    #   get.queue_reset.32bit.geom.* 中以 .pgq_0.single_draw.pqg_first.after 结尾的 80 条；
    #   concurrent.* 400 条。
    # 判据是没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果；NotSupported 只记录。
    # 例外是 concurrent.pgq_secondary_cmd_buffers 的 40 条 .draw（次级命令缓冲里开查询并直接
    # 绘制）：这 40 条按 Pass 判（rows.pgq-secondary-draw）。它们曾在驱动包 30.26.1212.1805 上
    # 全是 ResourceError，结束录制报 VK_ERROR_OUT_OF_DEVICE_MEMORY，原因是次级命令缓冲首次
    # 用到 poly heap 时没有分描述符单元（已修）。只判"没有硬失败"时，
    # 这 40 条改报 NotSupported 或换一个结果码也能过，回归就看不出来。
    # 选设备：VK_LOADER_DRIVERS_SELECT=*panfrost* 让加载器只装本驱动的清单，开发板上另装的 Dozen 不进来；清单前加
    # dEQP-VK.info.device 一条，从 qpa 日志取它记下的设备名写一行 CTS-DEVICE，判它是 Mali。
    # CTS 产物取 C:\cts 下含 deqp-vk.exe 的最新目录，运行脚本取 C:\cts\run-deqp-vk.ps1，没有时取产物目录里的一份；
    # 找不到时写 CTS-MISSING 一行，整片记 SKIP。4 个进程并行，每批 150 条。
    @{
      Name    = 'cts-pgq'
      Minutes = 10
      Seconds = 600
      Why     = 'measured 224 s on the board for 593 cases with 4 processes (2026-12-12 run, CTS-ELAPSED 224); budget about twice that'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 3600; KernelLog = $true
          Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*' }
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$p = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.'
$re = [regex]($p + '(get\.queue_reset\.32bit\.(vert|tese)\..*\.single_draw\.pqg_first\.after|get\.queue_reset\.32bit\.geom\..*\.pgq_0\.single_draw\.pqg_first\.after|concurrent\..*)$')
$cases = [Collections.Generic.List[string]]::new()
$cases.Add('dEQP-VK.info.device')
foreach ($f in @('vk-default\transform-feedback.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l)) { $cases.Add($l) } }
}
'CTS-PKG ' + $pkg.FullName
'CTS-LOADER VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT
'CTS-CASES ' + ($cases.Count - 1) + ' plus dEQP-VK.info.device'
$wd = Join-Path $env:TEMP ('cts-pgq-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 150 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$dev = @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter '*.qpa' -File -ErrorAction SilentlyContinue | Select-String -Pattern 'deviceName: (.+)$' | Select-Object -First 1)
if ($dev.Count) { 'CTS-DEVICE ' + ($dev[0].Matches[0].Groups[1].Value -replace '</Text>.*$', '').Trim() } else { 'CTS-DEVICE none: no deviceName line from dEQP-VK.info.device in the qpa logs' }
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$rows
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-MISSING ')
          Text = 'the CTS artifacts are not staged under C:\cts; copy the package with deqp-vk.exe and vk-default\transform-feedback.txt there before running this slice'
          Quote = '^CTS-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'loader'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-LOADER VK_LOADER_DRIVERS_SELECT=\*panfrost\*$' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES 592 plus dEQP-VK\.info\.device$' }
        @{ Id = 'info'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.info\.device,Pass,' }
        @{ Id = 'device'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DEVICE Mali' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        # 每组各有一行结果：三组的条数与 testing.md 的表相同。
        @{ Id = 'rows.vert-tese'; From = 'cts'; Kind = 'match'; Count = 112
          Pattern = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.get\.queue_reset\.32bit\.(vert|tese)\.\S+,[A-Za-z]+,' }
        @{ Id = 'rows.geom'; From = 'cts'; Kind = 'match'; Count = 80
          Pattern = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.get\.queue_reset\.32bit\.geom\.\S+,[A-Za-z]+,' }
        @{ Id = 'rows.concurrent'; From = 'cts'; Kind = 'match'; Count = 400
          Pattern = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.concurrent\.\S+,[A-Za-z]+,' }
        # 次级命令缓冲里开查询并直接绘制的 40 条按 Pass 判（理由见上面对这一组的说明）。
        @{ Id = 'rows.pgq-secondary-draw'; From = 'cts'; Kind = 'match'; Count = 40
          Pattern = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.concurrent\.pgq_secondary_cmd_buffers\.\S+\.draw,Pass,' }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）。
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'notsupported'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,NotSupported,' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
    # cts-pgq-hws0：与 cts-pgq 同一组用例，按开关写 HwSch = 0 走软件调度，只在 cts-pgq 失败时运行。cts-pgq 在硬件调度
    # 下曾在第 60 条左右 Crash，同时 CSG 应答超时、整卡复位；本片通过而 cts-pgq 失败时，
    # 故障归硬件调度一侧（与 GPU 恢复时检测到的那一类相同），两片都失败时归查询本身。
    @{
      Name       = 'cts-pgq-hws0'
      OnlyIfFail = 'cts-pgq'
      Minutes = 10
      Seconds = 600
      Why     = 'diagnostic: the same 593 cases as cts-pgq under software scheduling (HwSch 0, one GPU device restart to set it and one to restore it, about 20 s each); runs only when cts-pgq fails, to tell a hardware scheduling fault from a query fault; budget as cts-pgq plus the two restarts'
      Switches = @(
        @{ Name = 'HwSch'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 3600; KernelLog = $true
          Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*' }
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$p = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.'
$re = [regex]($p + '(get\.queue_reset\.32bit\.(vert|tese)\..*\.single_draw\.pqg_first\.after|get\.queue_reset\.32bit\.geom\..*\.pgq_0\.single_draw\.pqg_first\.after|concurrent\..*)$')
$cases = [Collections.Generic.List[string]]::new()
$cases.Add('dEQP-VK.info.device')
foreach ($f in @('vk-default\transform-feedback.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l)) { $cases.Add($l) } }
}
'CTS-PKG ' + $pkg.FullName
'CTS-LOADER VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT
'CTS-CASES ' + ($cases.Count - 1) + ' plus dEQP-VK.info.device'
$wd = Join-Path $env:TEMP ('cts-pgq-hws0-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 150 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$dev = @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter '*.qpa' -File -ErrorAction SilentlyContinue | Select-String -Pattern 'deviceName: (.+)$' | Select-Object -First 1)
if ($dev.Count) { 'CTS-DEVICE ' + ($dev[0].Matches[0].Groups[1].Value -replace '</Text>.*$', '').Trim() } else { 'CTS-DEVICE none: no deviceName line from dEQP-VK.info.device in the qpa logs' }
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$rows
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-MISSING ')
          Text = 'the CTS artifacts are not staged under C:\cts; copy the package with deqp-vk.exe and vk-default\transform-feedback.txt there before running this slice'
          Quote = '^CTS-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'loader'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-LOADER VK_LOADER_DRIVERS_SELECT=\*panfrost\*$' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES 592 plus dEQP-VK\.info\.device$' }
        @{ Id = 'info'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.info\.device,Pass,' }
        @{ Id = 'device'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DEVICE Mali' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        # 每组各有一行结果：三组的条数与 testing.md 的表相同。
        @{ Id = 'rows.vert-tese'; From = 'cts'; Kind = 'match'; Count = 112
          Pattern = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.get\.queue_reset\.32bit\.(vert|tese)\.\S+,[A-Za-z]+,' }
        @{ Id = 'rows.geom'; From = 'cts'; Kind = 'match'; Count = 80
          Pattern = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.get\.queue_reset\.32bit\.geom\.\S+,[A-Za-z]+,' }
        @{ Id = 'rows.concurrent'; From = 'cts'; Kind = 'match'; Count = 400
          Pattern = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.concurrent\.\S+,[A-Za-z]+,' }
        # 次级命令缓冲里开查询并直接绘制的 40 条按 Pass 判（理由见上面对这一组的说明）。
        @{ Id = 'rows.pgq-secondary-draw'; From = 'cts'; Kind = 'match'; Count = 40
          Pattern = '^dEQP-VK\.transform_feedback\.primitives_generated_query\.concurrent\.pgq_secondary_cmd_buffers\.\S+\.draw,Pass,' }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）。
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'notsupported'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,NotSupported,' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
  )
}
