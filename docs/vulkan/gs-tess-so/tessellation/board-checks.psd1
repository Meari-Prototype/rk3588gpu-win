# 细分模拟的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”一节。
# 测试的个数不写死：判据以探针自己的 RESULT 行与逐项的 TEST 行为准。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-GTS-TESS'
  Title   = 'vkgeom -tess'
  Minutes = 3
  # 离屏渲染到 64x64 的画布，不出画面。
  Visible = 'none'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'mesa/tests/vkgeom/'
    'src/panfrost/libpan/tessellation.cl'
    'src/panfrost/vulkan/panvk_cmd_tess_params.h'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_tess.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c'
    # 线程栈的每核实例数与整块大小：细分器内核是用线程栈最多的一组，改了取法要重跑细分组。
    'src/panfrost/vulkan/panvk_tls_layout.h'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # all：原第 1 版的整份切片（vkgeom -tess），名字保留为 all，切片名仍写 VK-GTS-TESS:all。
    @{
      Name    = 'all'
      # 开发板实测（按各步输出文件的写入时刻分步）：整片 145.4 秒。arm64 一步 48.4 秒（vkgeom 进程 41.9 秒）、取内核日志 10.0 秒；
      # x64 一步 72.3 秒（仿真运行，进程 65.2 秒）、取内核日志 8.1 秒；两次上传探针合计 6.6 秒。28 项的提交加等待合计只有约
      # 0.3 秒，进程的用时在建设备（约 6 秒）与逐项建管线上，切片一侧没有可省的等待；预算取实测加约 25%。
      Seconds = 185
      Why     = '开发板实测 145.4 s：vkgeom -tess 在 arm64 一步 48.4 s、x64 一步 72.3 s（进程 41.9 s 与 65.2 s，用时在建设备与逐项建管线上，GPU 提交加等待合计约 0.3 s），两步各取内核日志 10.0 s 与 8.1 s，上传探针 6.6 s'
      Steps   = @(
        # vkgeom 不在驱动包里：取电脑上探针产物目录的一份，传到板上再运行。
        # vkgeom 只编 arm64 与 x64，x86 的程序表里没有它：按架构展开时只在有它的这两个架构上运行。
        @{ Name = 'tess'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkgeom.exe'; Exe = '{stage}\{arch}\vkgeom.exe'; Args = @('-tess')
          TimeoutSec = 230; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0\b' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'tess-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.nonpass'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'info'; Pattern = '^TEST \S+\s+(?!\s|PASS\b)' }
      )
    }
    # cts-tess：板上 CTS 包的 dEQP-VK.tessellation 全组（1103 条）。最后一次完整运行是 11-10（失败 65、崩溃 105、
    # 设备丢失 12），之后只复跑过部分子组；单进程长序列曾在第 186 条中途退出。分组文件按行原样取用例名，
    # 四进程、每批 50 条；判法与 VK-RAST-CLIP 的 CTS 两片相同：跑完、无失败类结果、内核日志干净。
    @{
      Name    = 'cts-tess'
      Minutes = 30
      Seconds = 1800
      Why     = 'not yet measured on the board as a whole group since 11-10: the 1103 dEQP-VK.tessellation cases of the board CTS package, run by run-deqp-vk.ps1 with 4 processes and batches of 50; a full single-process run of 10000 cases on 11-12 suggests well under 30 minutes'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 2700; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$f = Join-Path $pkg.FullName 'vk-default\tessellation.txt'
if (-not (Test-Path -LiteralPath $f)) { 'CTS-MISSING ' + $f; exit 3 }
$re = [regex]'^dEQP-VK\.tessellation\.'
$seen = [Collections.Generic.HashSet[string]]::new()
$cases = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($f)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen.Add($t)) { $cases.Add($t) }
}
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
if ($cases.Count -lt 1) { 'CASELIST cases=0 note=no dEQP-VK.tessellation case in ' + $f; exit 4 }
$wd = Join-Path $env:TEMP ('cts-tess-' + (Get-Date -Format yyyyMMdd-HHmmss))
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
