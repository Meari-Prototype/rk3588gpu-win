# 显存与地址映射的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”与“开发板判据”两节。
# 一个切片：一致性测试在离屏图像上运行，不建窗口，屏幕上不画任何内容。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-DEV-MEM'
  Title   = 'Vulkan device memory: the external memory query reports no fd handle types (dEQP-VK.drm_format_modifiers.bound_to_dma_buf)'
  Minutes = 5
  Visible = 'none'
  # 路径相对各自的仓库：运行脚本在本仓库，src 在 mesa 树。外部内存查询侧的句柄类型在下面三个文件里。
  Paths   = @(
    'tools/cts/run-deqp-vk.ps1'
    'src/panfrost/vulkan/panvk_physical_device.c'
    'src/panfrost/vulkan/panvk_memory_type_rules.h'
    'src/panfrost/vulkan/panvk_ext_mem_win32.h'
    'src/panfrost/vulkan/panvk_image.c'
  )
  Slices  = @(
    # memtypes：内存类型表。孔径段只报写合并映射时表只有 0x1 与 0x7 两项，Vulkan 视频的
    # 码流缓冲按 HOST_VISIBLE|HOST_COHERENT|HOST_CACHED 建，一致性测试因此报 "No compatible memory type found"
    # （186 条）。内核在光圈段分配上按私有标志报 Cached、kmod 报 WB_MMAP 之后，表里多出两种可缓存的类型：
    # 第 2 项 DEVICE_LOCAL|HOST_VISIBLE|HOST_CACHED（不一致，上游语义）、第 3 项
    # DEVICE_LOCAL|HOST_VISIBLE|HOST_COHERENT|HOST_CACHED（一致性由 VidMm 负责，视频的码流缓冲用这一项）。
    # 第 1 项是写合并的 DEVICE_LOCAL|HOST_VISIBLE|HOST_COHERENT：Mesa 9ed629443 起缺省把它排在非一致
    # HOST_CACHED 之前（panvk_memory_type_rules.h，反向开关 CACHED_BEFORE_COHERENT）。
    # 判据取 vkmini（驱动包 vulkan\ 下的 ARM64 一份）不带参数运行时打印的内存类型段，末行照它判设备与退出码。
    @{
      Name    = 'memtypes'
      Minutes = 1
      Seconds = 30
      Why     = 'not measured on the board yet: one vkmini start plus the device queries, a few seconds; budget 30 s'
      Steps   = @(
        @{ Name = 'vkmini'; Session = 'service'; Exe = '{pkg}\vulkan\vkmini.exe'; TimeoutSec = 60 }
      )
      Checks  = @(
        @{ Id = 'types'; From = 'vkmini'; Kind = 'match'; Pattern = '^  memory types: 4$' }
        @{ Id = 'coherent'; From = 'vkmini'; Kind = 'match'; Pattern = '^    type\[1\] heap 0, flags DEVICE_LOCAL\|HOST_VISIBLE\|HOST_COHERENT$' }
        @{ Id = 'cached'; From = 'vkmini'; Kind = 'match'; Pattern = '^    type\[2\] heap 0, flags DEVICE_LOCAL\|HOST_VISIBLE\|HOST_CACHED$' }
        @{ Id = 'cached-coherent'; From = 'vkmini'; Kind = 'match'; Pattern = '^    type\[3\] heap 0, flags DEVICE_LOCAL\|HOST_VISIBLE\|HOST_COHERENT\|HOST_CACHED$' }
        @{ Id = 'result'; From = 'vkmini'; Kind = 'match'; Pattern = '^RESULT devices=[1-9][0-9]* mali=[1-9][0-9]* exit=0$' }
      )
    }
    # cts-dmabuf：dEQP-VK.drm_format_modifiers.bound_to_dma_buf 整组 127 条（vulkan-cts-1.4.4.2 的
    # vk-default\drm-format-modifiers.txt），判据取自 testing.md“开发板测试”：每条是 NotSupported 或 Pass，没有 Fail 与
    # Crash（另把运行脚本算作硬失败的其余四种结果一并排除）。Windows 上查询侧不报 DMA_BUF_BIT_EXT，用例按
    # VK_ERROR_FORMAT_NOT_SUPPORTED 记 NotSupported。运行完从各批的 .err 与 .out 里数驱动的 vkCreateImage external memory
    # 拒绝行：有这一行说明查询侧上报了创建侧拒绝的句柄类型。
    # 选设备：VK_LOADER_DRIVERS_SELECT=*panfrost* 让加载器只装本驱动的清单，开发板上另装的 Dozen 不进来；清单前加
    # dEQP-VK.info.device 一条，从 qpa 日志取它记下的设备名写一行 CTS-DEVICE，判它是 Mali。
    # CTS 产物取 C:\cts 下含 deqp-vk.exe 的最新目录，运行脚本取 C:\cts\run-deqp-vk.ps1，没有时取产物目录里的一份；
    # 找不到时写 CTS-MISSING 一行，整片记 SKIP。4 个进程并行，每批 40 条。
    @{
      Name    = 'cts-dmabuf'
      Seconds = 180
      Why     = 'not yet measured on the board: 128 cases run by run-deqp-vk.ps1 with 4 processes, most of them stop at the format query; D12-ADV-RT:cts-rq ran 1120 cases the same way in 240 to 522 s, budget a little above the share of the slowest run plus the deqp-vk starts'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1800; KernelLog = $true
          Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*' }
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$re = [regex]'^dEQP-VK\.drm_format_modifiers\.bound_to_dma_buf\.'
$cases = [Collections.Generic.List[string]]::new()
$cases.Add('dEQP-VK.info.device')
foreach ($f in @('vk-default\drm-format-modifiers.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l)) { $cases.Add($l) } }
}
'CTS-PKG ' + $pkg.FullName
'CTS-LOADER VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT
'CTS-CASES ' + ($cases.Count - 1) + ' plus dEQP-VK.info.device'
$wd = Join-Path $env:TEMP ('cts-dmabuf-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 40 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$dev = @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter '*.qpa' -File -ErrorAction SilentlyContinue | Select-String -Pattern 'deviceName: (.+)$' | Select-Object -First 1)
if ($dev.Count) { 'CTS-DEVICE ' + ($dev[0].Matches[0].Groups[1].Value -replace '</Text>.*$', '').Trim() } else { 'CTS-DEVICE none: no deviceName line from dEQP-VK.info.device in the qpa logs' }
$logs = @(Get-ChildItem -Path (Join-Path $wd 'run\logs\*') -File -Include '*.err', '*.out' -ErrorAction SilentlyContinue)
$hits = @($logs | Select-String -SimpleMatch 'vkCreateImage external memory')
'CTS-DRVLOG files={0} createimage-reject={1}' -f $logs.Count, $hits.Count
$hits | Select-Object -First 5 | ForEach-Object { 'CTS-DRVLOG-HIT ' + $_.Filename + ': ' + $_.Line }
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
          Text = 'the CTS artifacts are not staged under C:\cts; copy the package with deqp-vk.exe and vk-default\drm-format-modifiers.txt there before running this slice'
          Quote = '^CTS-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'loader'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-LOADER VK_LOADER_DRIVERS_SELECT=\*panfrost\*$' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES 127 plus dEQP-VK\.info\.device$' }
        @{ Id = 'info'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.info\.device,Pass,' }
        @{ Id = 'device'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DEVICE Mali' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        # 127 条每条都是 NotSupported 或 Pass。
        @{ Id = 'verdicts'; From = 'cts'; Kind = 'match'; Count = 127
          Pattern = '^dEQP-VK\.drm_format_modifiers\.bound_to_dma_buf\.\S+,(NotSupported|Pass),' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        # 驱动日志读到了（至少一个 .err 或 .out），且没有一行 vkCreateImage external memory 拒绝。
        @{ Id = 'drvlog.read'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DRVLOG files=[1-9]\d* ' }
        @{ Id = 'drvlog.reject'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DRVLOG files=[1-9]\d* createimage-reject=0$' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
  )
}
