# 条件渲染的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“探针 vkcompute -cond”“一致性测试”与“开发板判据”三节。
# 两个切片都离屏运行：探针只做计算派发、填充、离屏绘制与清附件，一致性测试画进离屏图像再读回，不建窗口，屏幕上不画任何内容。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-CMD-COND'
  Title   = 'VK_EXT_conditional_rendering: the 26 vkcompute -cond items and the dEQP-VK.conditional_rendering group'
  Minutes = 10
  Visible = 'none'
  # 路径相对各自的仓库：探针与运行脚本在本仓库，src 在 mesa 树。照 README.md 的“代码位置”表列全。
  Paths   = @(
    'mesa/tests/vkcompute/'
    'mesa/tests/vkgfx/'
    'tools/cts/run-deqp-vk.ps1'
    'src/panfrost/vulkan/csf/panvk_cond_render.h'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_cond_render.c'
    'src/panfrost/vulkan/csf/panvk_cmd_buffer.h'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_precomp.c'
    'src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c'
    'src/panfrost/vulkan/panvk_vX_cmd_meta.c'
    'src/panfrost/vulkan/panvk_cmd_gs_params.h'
    'src/panfrost/vulkan/panvk_vX_physical_device.c'
  )
  Slices  = @(
    # cond：vkcompute -cond 在 ARM64 与 x64 上各运行一次。期望值取自 testing.md“探针 vkcompute -cond”一节：缺省三项加
    # 26 项（cond.1～10 是派发、基工作组、填充与次级命令缓冲继承，cond.11～26 是离屏的直接、索引、间接绘制与
    # vkCmdClearAttachments）都通过，末行 RESULT pass=29 fail=0 skip=0 exit=0；设备不报扩展、conditionalRendering 或
    # inheritedConditionalRendering 时对应项记 SKIP，所选队列族没有 GRAPHICS 位或设备不支持 R8G8B8A8_UNORM 的
    # COLOR_ATTACHMENT|TRANSFER_SRC 时 cond.11～26 各记 SKIP，本判据随之不成立（README.md 的“扩展与特性”写明
    # PAN_ARCH >= 10 时三项都报，PanVK 的队列族是图形+计算合一）。vkcompute 不在驱动包里：取电脑上探针产物目录的一份，
    # 传到板上再运行。
    # 没有本切片的实测：同一程序的 VK-CMD-COMP:copy-indirect 两个架构各一次、各取内核日志，开发板实测 50.1 s
    # （含一次挂死后的超时复位）；本片没有会挂死的一项。cond.11～26 各一次提交、图上只有 64×64，不额外加预算，
    # 取缺省的 60 秒。
    @{
      Name    = 'cond'
      Seconds = 60
      Needs   = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps   = @(
        @{ Name = 'cond'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkcompute.exe'
          Exe = '{stage}\{arch}\vkcompute.exe'; Args = @('-cond'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'cond-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=29 fail=0 skip=0 exit=0 ' }
        # 缺省三项逐项点名。
        @{ Id = '{arch}.defaults'; ForEach = 'arch'; From = 'cond-{arch}'; Kind = 'match'
          Pattern = '^TEST (dispatch|fill\+copy|resubmit) +PASS'; Count = 3 }
        # 26 项逐项都是 PASS：某项被删掉、改名或记 SKIP 时条数不足，不靠总数发现。
        @{ Id = '{arch}.items'; ForEach = 'arch'; From = 'cond-{arch}'; Kind = 'match'
          Pattern = '^TEST cond\.([1-9]|1[0-9]|2[0-6]) PASS$'; Count = 26 }
        # 绘制与清附件项的读数逐项留一行像素计数：六项画的是两个矩形（蓝 640、绿 384、背景 3072），
        # 清附件两项清出 384 个品红（背景 3712）。画错位置或遮挡先后反了时这两条数目不对。
        @{ Id = '{arch}.pixels'; ForEach = 'arch'; From = 'cond-{arch}'; Kind = 'match'
          Pattern = '^    cond\.(1[13579]|21): executed, background=3072 blue=640 green=384 magenta=0$|^    cond\.(23|25): executed, background=3712 blue=0 green=0 magenta=384$'; Count = 8 }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'cond-{arch}'; Kind = 'absent'
          Pattern = '^TEST \S+\s+(FAIL|SKIP)' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'cond-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # cts-cond：dEQP-VK.conditional_rendering 整组 1000 条，不抽样（testing.md“一致性测试”的子组表：clear_attachments 60、
    # conditional_ignore 158、dispatch 280、draw 384、draw_clear 109、transform_feedback 9），用例取 CTS 产物的
    # vk-default\conditional-rendering.txt（vulkan-cts-1.4.4.2 的 mustpass）。
    # 判据不是“1000 条全 Pass”：这一组有一半用例是 CTS 按设备能力自己跳过的（驱动包 30.26.1212.1805 实测 Pass 352、
    # NotSupported 642、Fail 6），要求全部 Pass 时这一片永远不过。改成四条：
    #   1. 没有 Fail、Crash、Timeout、DeviceLost、InternalError、ResourceError（运行脚本的六种硬失败）；
    #   2. NotSupported 的原因只许 testing.md“一致性测试”一节列的四条：VK_EXT_nested_command_buffer（实测 574 例）、
    #      Exclusive compute queue（64 例）、VK_EXT_shader_object（2 例）、VK_EXT_multi_draw（2 例）；
    #   3. 清单以外的原因、以及没有原因的 NotSupported 逐条判失败：这一步从 qpa 取每条 NotSupported 的原因写一行
    #      CTS-NS <用例> <原因>（去掉尾部 “ at <文件>:<行>”，不随 CTS 源码行号漂），判据用否定环视取 absent；
    #   4. Pass 不少于 352（本次实测值，写成下限）：能跑的用例变少了这一条就不成立。
    # 642 与四个分项数只写在注释里作实测记录，不进判据：CTS 版本一变就漂。第 2 条里 64 例是本驱动只报图形+计算合一
    # 的队列族（dispatch.compute_queue.* 要一条专用计算队列），不是缺陷；两条 *_ext 是 transform_feedback 的多重绘制。
    # 选设备：环境变量 VK_LOADER_DRIVERS_SELECT=*panfrost* 让加载器只装本驱动的清单（panfrost_icd.*.json，叠加件的清单
    # 同名），板上的 Dozen（dzn_icd.arm64.json）不进来，deqp-vk 的缺省设备号就只能落到本驱动上；清单前另加
    # dEQP-VK.info.device 一条，运行完从 qpa 日志取它记下的 deviceName，写一行 CTS-DEVICE，判它是 Mali。
    # CTS 产物取 C:\cts 下含 deqp-vk.exe 的最新目录，运行脚本取 C:\cts\run-deqp-vk.ps1，没有时取产物目录里的一份；
    # 找不到时写 CTS-MISSING 一行，整片记 SKIP。4 个进程并行，每批 250 条。
    @{
      Name    = 'cts-cond'
      Minutes = 15
      Seconds = 900
      Why     = 'not yet measured on the board: 1001 cases run by run-deqp-vk.ps1 with 4 processes; D12-ADV-RT:cts-rq ran 1120 ray query cases the same way in 240 to 522 s on the board, these cases are smaller, budget about 1.7 times the slowest of those runs'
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
$re = [regex]'^dEQP-VK\.conditional_rendering\.'
$cases = [Collections.Generic.List[string]]::new()
$cases.Add('dEQP-VK.info.device')
foreach ($f in @('vk-default\conditional-rendering.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l)) { $cases.Add($l) } }
}
'CTS-PKG ' + $pkg.FullName
'CTS-LOADER VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT
'CTS-CASES ' + ($cases.Count - 1) + ' plus dEQP-VK.info.device'
$wd = Join-Path $env:TEMP ('cts-cond-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 250 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$dev = @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter '*.qpa' -File -ErrorAction SilentlyContinue | Select-String -Pattern 'deviceName: (.+)$' | Select-Object -First 1)
if ($dev.Count) { 'CTS-DEVICE ' + ($dev[0].Matches[0].Groups[1].Value -replace '</Text>.*$', '').Trim() } else { 'CTS-DEVICE none: no deviceName line from dEQP-VK.info.device in the qpa logs' }
# 每条 NotSupported 的原因：逐批 qpa 里 <Result StatusCode="NotSupported"> 的文字就是 CTS 在 checkSupport 里抛出的那句
# （例如 “VK_EXT_nested_command_buffer is not supported at vktTestCase.cpp:1351”）。去掉末尾的 “ at <文件>:<行>” 后每条
# 用例写一行 CTS-NS <用例> <原因>，判据按原因清单核对、清单之外逐条判失败。qpa 在工作目录（TEMP）里，跑完就随系统
# 清理，所以原因必须在这一步取出来。
$nsTotal = 0
foreach ($f in @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter '*.qpa' -File -ErrorAction SilentlyContinue)) {
  $case = ''
  foreach ($l in [IO.File]::ReadAllLines($f.FullName)) {
    if ($l.StartsWith('#beginTestCaseResult ')) { $case = $l.Substring('#beginTestCaseResult '.Length).Trim(); continue }
    $m = [regex]::Match($l, '<Result StatusCode="NotSupported">(.*)</Result>')
    if (-not $m.Success) { continue }
    $why = ($m.Groups[1].Value -replace '\s+at\s+\S+$', '').Trim()
    if (-not $why) { $why = '(no reason given)' }
    'CTS-NS ' + $case + ' ' + $why
    $nsTotal++
  }
}
'CTS-NS-TOTAL ' + $nsTotal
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
          Text = 'the CTS artifacts are not staged under C:\cts; copy the package with deqp-vk.exe and vk-default\conditional-rendering.txt there before running this slice'
          Quote = '^CTS-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'loader'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-LOADER VK_LOADER_DRIVERS_SELECT=\*panfrost\*$' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES 1000 plus dEQP-VK\.info\.device$' }
        # 用例跑在本驱动的设备上：dEQP-VK.info.device 通过，它记下的设备名是 Mali（开发板上本驱动报 Mali-G610 MC4）。
        @{ Id = 'info'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.info\.device,Pass,' }
        @{ Id = 'device'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DEVICE Mali' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）。
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        # Pass 不少于 352（本次实测值，写下限）：记 NotSupported 的用例不算，能跑的用例少了这一条就不成立。
        # 这一条只数本组 1000 条，实测 Pass 352；运行汇总的 CTS-SUMMARY Pass=353 另含 dEQP-VK.info.device 一条。
        @{ Id = 'pass'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.conditional_rendering\.\S+,Pass,'; Min = 352 }
        # NotSupported 的原因：这一步写出的行数只记录。
        @{ Id = 'ns-total'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-NS-TOTAL ' }
        # 原因只许这四条（qpa 原文去掉尾部 “ at <文件>:<行>”；实测 nested 574、exclusive compute queue 64、
        # shader_object 2、multi_draw 2）。清单以外的原因、以及没有原因的 NotSupported 逐条判失败：这条 absent
        # 用否定环视，命中一行就是一条原因不在清单里的用例，原文写出条数与第一条。
        @{ Id = 'ns-reason'; From = 'cts'; Kind = 'absent'
          Pattern = '^CTS-NS \S+ (?!(VK_EXT_nested_command_buffer is not supported|Exclusive compute queue not supported\.|VK_EXT_shader_object is not supported|VK_EXT_multi_draw is not supported)$)' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'notsupported'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,NotSupported,' }
        @{ Id = 'warn'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,(QualityWarning|CompatibilityWarning),' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
  )
}
