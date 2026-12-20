# 故障检测的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在 testing.md 的第 2、3 节，验证记录在第 4 节。
# 切片按 '<文档号>:<切片名>' 组织：其它文档引用写 '<文档号>:<切片名>'，运行器按切片名选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-RCV-DET'
  Title   = 'A job that never ends ends with the device removed for the application, not with a quietly completed fence.'
  Minutes = 3
  # d3d12probe -hang 只在离屏缓冲上计算，不建窗口、不绘制屏幕内容。
  Visible = 'none'
  Slices  = @(
    # 一个永不结束的计算作业：探针在计算队列上派发死循环的着色器并等栅栏（d3d12probe_hang.h 文件头写了各步与判定）。
    # 应用必须知道这批工作被丢了：完成事件在超时内到达（step=fence_wait PASS），设备移除之后栅栏饱和到最大值
    # （step=fence_after_removed PASS，D3D12 的约定是移除之后 GetCompletedValue 回 UINT64_MAX；事件到达那一刻读到的
    # 值只打印，记在这一行的 first=），GetDeviceRemovedReason
    # 回 0x887A0005、0x887A0006、0x887A0007 之一（step=removed_reason PASS），之后重建设备还能跑一次小计算。
    # 不允许的结局是驱动在系统超时之前自己终止任务组、丢弃提交并让栅栏照常完成：探针的栅栏停在小值、
    # GetDeviceRemovedReason 回 S_OK，内核日志没有一行 tdr:。上面两条 PASS 已排除前两样。
    # 探针的两个适配器背靠背各挂起一次，第二次距第一次的单引擎复位约 3 s（开发板实测 2985 ms）。单引擎复位不设
    # 最小间隔，两次都由系统发起的单引擎复位收尾：reset 一条要求 ResetEngine 完成行至少 2 行，被丢的提交由它的
    # "最后中止的栅栏"交还系统；again 一条要求第二个适配器的移除原因是 device_hung（0x887A0006）。复位返回失败、
    # 升级整卡复位的行（escalate、full）只记录：出现时 reset 一条随之不成立。
    # "held submission(s) ... dropped: group terminated" 一行在系统发起的复位里同样会出现
    # （复位终止任务组时丢弃扣着的提交），不能单凭它判，只记录。挂起不应答的 E 行与超时恢复的行是这个用例本来
    # 就会有的，所以不用 klog-clean。
    @{
      Name     = 'hang-removed'
      # 开发板实测 26 s（5 次 PASS 的中位，20261204-1815～20261206-1417）。
      Seconds  = 60
      Switches = @()
      Steps    = @(
        @{ Name = 'hang'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-hang'); Env = @{ RK_D3D12 = '1' }; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        # 探针末行 RESULT pass=<N> fail=<M> exit=<E>（-hang 不打 skip=，probe-result 按 skip=0 算）：要求 fail 与 exit
        # 为 0，pass 不少于 1。两个适配器各 9 步，全部通过时为 RESULT pass=18 fail=0 exit=0。
        @{ Id = 'result'; From = 'hang'; Kind = 'probe-result' }
        @{ Id = 'fence'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a[0-9]+ step=fence_wait PASS' }
        @{ Id = 'settled'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a[0-9]+ step=fence_after_removed PASS' }
        @{ Id = 'removed'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a[0-9]+ step=removed_reason PASS' }
        @{ Id = 'again'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a2 step=fence_after_removed PASS removed_hr=0x887a0006 name=device_hung' }
        @{ Id = 'reset'; From = 'hang:klog'; Kind = 'match'; Min = 2; Pattern = 'tdr: ResetEngine node [0-9]+: done in' }
        @{ Id = 'escalate'; From = 'hang:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node [0-9]+ engine [0-9]+ -> STATUS_UNSUCCESSFUL' }
        @{ Id = 'full'; From = 'hang:klog'; Kind = 'info'; Pattern = 'tdr: ResetFromTimeout: engine' }
        @{ Id = 'drop'; From = 'hang:klog'; Kind = 'info'; Pattern = 'held submission\(s\) \(original fence [0-9]+\.\.[0-9]+\) dropped: group terminated' }
        # 驱动杀组的结论行：原因（cause）与杀组之后怎样让系统知道（report，design.md 第 3.4 节）。挂死先到系统超时还是先被
        # 驱动杀掉不确定，只记录；被杀掉时应用是否收到设备移除由 removed 一条判。
        @{ Id = 'killed'; From = 'hang:klog'; Kind = 'info'; Pattern = 'sched: group [0-9]+ killed \(.*\) cause [^,]+, report ' }
        @{ Id = 'suspend'; From = 'hang:klog'; Kind = 'info'; Pattern = 'suspend request not acked' }
        @{ Id = 'tdr'; From = 'hang:klog'; Kind = 'info'; Pattern = 'tdr' }
        @{ Id = 'breadcrumbs'; From = 'hang'; Kind = 'info'; Pattern = '^D12P-HANG a[0-9]+ step=breadcrumbs ' }
      )
    }
    # 同一个永不结束的作业，打开硬件调度（HwSch = 2 是一次性开关，驱动读到后写回 0）。硬件调度下系统用 SuspendContext
    # 挂起上下文；挂起不应答、驱动升级为终止任务组时，组带硬件上下文就置"待作废"标记、报 GPU_ENGINE_TIMEOUT，系统随后
    # 调 ResetHwEngine 作废这个上下文，应用收到设备移除。不允许的结局是终止之后按"挂起完成"报
    # SUSPEND_CONTEXT_COMPLETED、应用的栅栏停在小值。没报挂起完成的那一行与驱动杀组补报的组数只记录。
    # 两个适配器背靠背各挂起一次，第二次距第一次的单引擎复位约 4 s（开发板实测 3847 ms、3813 ms）。单引擎复位不设
    # 最小间隔，两次都由 ResetHwEngine 作废主因的硬件上下文：reset 一条要求作废了至少一个硬件上下文的汇总行至少 2 行；
    # again 一条要求第二个适配器的移除原因是 device_hung（0x887A0006），升级整卡复位时它是 device_reset 且 DRED 没有节点。
    # 挂死的组随后要被作废硬件上下文时，带错退役的作业不写进度栅栏，暂扣到作废结果出来（hwq-submit/design.md
    # 的"要作废硬件上下文的组的进度栅栏"）：完成事件到达时应用读到的栅栏已是 UINT64_MAX。挂死的组可能由复位核心
    # 收掉，也可能先被驱动的作业超时杀掉（驱动包 30.0.1206.1404 上即如此），两条路都暂扣，暂扣行的行首写出是哪一条
    # （holdsrc，只记录）。first 一条要求第一个适配器 fence_after_removed 行的 first=（完成事件到达时读到的值）为
    # 0xffffffffffffffff；hold 与 settle 两条要求至少一条队列被暂扣、暂扣的格有结算行（discarded、written back 或
    # dropped），不成立时这一次没有走到暂扣。
    # 前提（第一步 hwsch）：HwSch 在 DriverEntry 读，组首重启 GPU 设备之后，本次设备实例的启动
    # 设备一段要有 hwsch: switch 1, os allows 1（device.c 的握手行，一次性的 2 换算成 1）。没有这一行时开关没进这一次
    # 驱动加载、测到的是软件调度：不运行探针，切片判 INVALID（前提不满足），不判 FAIL。步骤读内核日志写穿文件末尾
    # 16 MB（不够时连同 .log.1），从最后一次加载的第一行（GpuLogInit 的 log: live log file limit）起原样写出 hwsch 各行，
    # 含 DriverEntry 的一次性写回行与持久状态的 reg: 行，前提不成立时原文带出读到了什么。
    @{
      Name     = 'hang-removed-hws'
      # 开发板实测 20.0 s、25.8 s（两次 PASS，20261207-0532、20261205-1418）。
      Seconds  = 60
      Why      = 'fault injection: the probe hangs a compute job so the system raises the suspend timeout and the driver holds or kills the group; the hwsch step reads the last 16 MB of the kernel log (about 10 s) and the probe waits out the 120 s fence timeout'
      Switches = @(
        @{ Name = 'HwSch'; Value = 2; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'hwsch'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'hwsch_on'; Pattern = '^HWSCH .*hwsch: switch (?<value>1), os allows 1 \(query ok 1\)'
            Premise = 'Hardware scheduling is on for this driver load: after the last load line the kernel log says hwsch: switch 1, os allows 1 (HwSch reached DriverEntry).' }
          Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
# 最后一次驱动加载行及其后的各行：驱动写穿内核日志约 300 KB/s（开发板实测：GPU 设备重启后 132 秒长到 48 MB），
# 文件缺省 64 MiB 一份、保留 4 份，几十秒就写满并轮转，只读当前文件末尾 N MB 找加载行时它早已在窗口之外（同一片的
# restart-on-klog 里那行就在当前文件里）。按代（当前文件、.log.1 … .log.16）从尾向前按 1 MiB 块找，合计最多扫 256 MiB；
# 找到后从加载行（Before 大于 0 时从它之前约那么多字节）起取其后 2 MiB：加载行之后一秒内的 start device 各行都在其中。
function Read-FromLoad([string]$p, [long]$Before = 0) {
  $pat = [regex]'(?m)^\[[^\]\r\n]*\] I rk3588gpu [0-9.]+ loaded \('
  [long]$scanned = 0
  foreach ($g in @('') + @(1..16 | ForEach-Object { '.' + $_ })) {
    $q = $p + $g
    if (-not (Test-Path -LiteralPath $q -PathType Leaf)) { continue }
    $f = [IO.File]::Open($q, 'Open', 'Read', 'ReadWrite, Delete')
    try {
      [long]$len = $f.Length; [long]$back = 0
      while ($back -lt $len -and $scanned -lt 256MB) {
        [long]$n = [Math]::Min(1MB, $len - $back); [long]$at = $len - $back - $n; [void]$f.Seek($at, 'Begin')
        $b = [byte[]]::new([int]$n); $r = 0
        while ($r -lt $n) { $x = $f.Read($b, $r, [int]($n - $r)); if ($x -le 0) { break }; $r += $x }
        $scanned += $n
        if (-not $pat.IsMatch([Text.Encoding]::UTF8.GetString($b, 0, $r))) { $back += $n; continue }
        [long]$a0 = [Math]::Max([long]0, $at - $Before); [long]$a1 = [Math]::Min($len, $at + $n + 2MB); [void]$f.Seek($a0, 'Begin')
        $fb = [byte[]]::new([int]($a1 - $a0)); $fr = 0
        while ($fr -lt ($a1 - $a0)) { $x = $f.Read($fb, $fr, [int]($a1 - $a0 - $fr)); if ($x -le 0) { break }; $fr += $x }
        $txt = [Text.Encoding]::UTF8.GetString($fb, 0, $fr); $mm = $pat.Matches($txt)
        return $txt.Substring([Math]::Max(0, $mm[$mm.Count - 1].Index - [int]$Before)) -split '\r?\n'
      }
    } finally { $f.Dispose() }
  }
  return @()
}
function Find-Load($t) { for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match '\] I rk3588gpu \S+ loaded \(WDDM') { return $j } }; return -1 }
$t = @(Read-FromLoad $L 64KB); $i = Find-Load $t
if ($i -lt 0) { 'HWSCH no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
$s = $i; for ($j = $i; $j -ge [Math]::Max(0, $i - 400); $j--) { if ($t[$j] -match '\] I log: live log file limit ') { $s = $j; break } }
'HWSCH load: ' + $t[$i]
$h = @($t[$s..($t.Count - 1)] | Where-Object { $_ -match 'hwsch: |feature: HWSCH |reg: persistent state HwSch ' })
if ($h.Count -eq 0) { 'HWSCH none: no hwsch line in this driver load, Parameters\HwSch reached DriverEntry as 0 or unset' }
$h | ForEach-Object { 'HWSCH ' + $_ }
'@) }
        @{ Name = 'hang'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-hang'); Env = @{ RK_D3D12 = '1' }; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'result'; From = 'hang'; Kind = 'probe-result' }
        @{ Id = 'fence'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a[0-9]+ step=fence_wait PASS' }
        @{ Id = 'settled'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a[0-9]+ step=fence_after_removed PASS' }
        @{ Id = 'removed'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a[0-9]+ step=removed_reason PASS' }
        @{ Id = 'first'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a1 step=fence_after_removed PASS .*first=0xffffffffffffffff( |$)' }
        @{ Id = 'again'; From = 'hang'; Kind = 'match'; Pattern = '^D12P-HANG a2 step=fence_after_removed PASS removed_hr=0x887a0006 name=device_hung' }
        @{ Id = 'reset'; From = 'hang:klog'; Kind = 'match'; Min = 2; Pattern = 'hwq: reset hw engine node 0: [0-9]+ group\(s\) terminated, [1-9][0-9]* hw context\(s\) invalidated' }
        @{ Id = 'hold'; From = 'hang:klog'; Kind = 'match'; Pattern = 'progress fence at [0-9A-Fa-f]+: value [0-9]+ held, not written' }
        @{ Id = 'settle'; From = 'hang:klog'; Kind = 'match'; Pattern = 'held value [0-9]+ \([0-9]+ job\(s\), fence memory [0-9]+ when held, [0-9]+ before settling\) (discarded|written back|dropped)' }
        @{ Id = 'readings'; From = 'hang'; Kind = 'info'; Pattern = '^D12P-HANG a[0-9]+ step=fence_after_removed ' }
        @{ Id = 'escalate'; From = 'hang:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node [0-9]+ engine [0-9]+ -> STATUS_UNSUCCESSFUL|tdr: ResetFromTimeout: engine' }
        @{ Id = 'skip'; From = 'hang:klog'; Kind = 'info'; Pattern = 'progress fences? (value [0-9]+ )?not held' }
        @{ Id = 'holdsrc'; From = 'hang:klog'; Kind = 'info'; Pattern = 'hwq: (reset hw engine|group killed by the driver|submission to a group killed by the driver): group [0-9]+ cs [0-9]+ progress fence at' }
        @{ Id = 'held'; From = 'hang:klog'; Kind = 'info'; Pattern = 'SUSPEND_CONTEXT_COMPLETED not reported: the group waits for ResetHwEngine' }
        @{ Id = 'pending'; From = 'hang:klog'; Kind = 'info'; Pattern = 'killed by the driver \(timeout or job error\) wait for their hw context' }
        # 驱动杀组的结论行：原因（cause）与杀组之后怎样让系统知道（report，design.md 第 3.4 节）。挂死先到系统超时还是先被
        # 驱动杀掉不确定，只记录；被杀掉时应用是否收到设备移除由 removed 一条判。
        @{ Id = 'killed'; From = 'hang:klog'; Kind = 'info'; Pattern = 'sched: group [0-9]+ killed \(.*\) cause [^,]+, report ' }
        @{ Id = 'suspend'; From = 'hang:klog'; Kind = 'info'; Pattern = 'suspend request not acked' }
        @{ Id = 'breadcrumbs'; From = 'hang'; Kind = 'info'; Pattern = '^D12P-HANG a[0-9]+ step=breadcrumbs ' }
      )
    }
  )
}
