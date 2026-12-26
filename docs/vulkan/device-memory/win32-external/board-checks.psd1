# Win32 外部内存与同步的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节；探针各项的判定见“探针 vkinterop 的扩展组”一节。
# 两个切片：hwsch-km（硬件调度下不报键控互斥）与 rt-priv（运行时私有数据的取样与活数据比对）。vkinterop 与 d3d12probe
# 都在离屏缓冲与共享资源上执行，不创建窗口，屏幕上不画任何内容。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-DEV-W32X'
  Title   = 'Win32 external memory and sync: keyed mutex under hardware scheduling, D3D12 runtime private data samples and live comparison'
  Minutes = 5
  Visible = 'none'
  # 路径相对各自的仓库：探针在本仓库，src 在 mesa 树。两片共用：硬件调度下报不报键控互斥的判定（hwsch-km），运行时
  # 私有数据的版本三档、比对规则、本进程的比对结论与导出导入的取舍，以及取样的探针（rt-priv）在下面几个文件里。
  Paths   = @(
    'mesa/tests/vkinterop/'
    'mesa/tests/d3d12probe/'
    'src/panfrost/vulkan/panvk_vX_physical_device.c'
    'src/panfrost/vulkan/panvk_keyed_mutex.c'
    'src/panfrost/vulkan/panvk_keyed_mutex.h'
    'src/panfrost/lib/kmod/pan_wddm_fence.c'
    'src/panfrost/lib/kmod/pan_wddm_fence.h'
    'src/panfrost/lib/kmod/pan_wddm_rt_priv.h'
    'src/panfrost/lib/kmod/pan_wddm_rt_version.c'
    'src/panfrost/lib/kmod/pan_wddm_rt_version.h'
    'src/panfrost/lib/kmod/pan_wddm_bo.c'
  )
  Slices  = @(
    # hwsch-km：硬件调度打开时不报 VK_KHR_win32_keyed_mutex（design.md“设计选择”与 platform.md“硬件调度下的键控互斥”）。
    # 开关 HwSch = 2（DriverEntry 读，一次性的 2 换算成 1；写法同 KMD-RCV-DET:hang-removed-hws，同一批里两片开关相同时
    # 合用一次 GPU 设备重启），组首重启 GPU 设备，组末恢复并再重启一次。
    # 前提（第一步 hwsch）：本次驱动加载的启动段要有 hwsch: switch 1, os allows 1；没有时开关没进这一次加载、测到的是
    # 软件调度，不运行探针，切片判 INVALID。步骤读内核日志末尾 16 MB（不够时连同 .log.1），从最后一次加载的第一行起
    # 原样写出 hwsch 各行。
    # 探针：会话 0 运行 vkinterop -ext d3d11（ARM64）。期望值取自 panvk_vX_physical_device.c 的 panvk_has_win32_keyed_mutex
    # 与探针的跳过规则：建设备时驱动写一行不报的原因（适配器 LUID 与 legacy fence）；探针的 init 行 keyed_mutex=0；
    # 三个键控互斥项按规范不报告跳过（TEST <名> SKIP reason=no_extension query=device_extension_not_reported），其余
    # 带键控互斥的项同样不出 PASS、FAIL 或 PARTIAL；没有提交路径的拒绝行（没有一次带键控互斥的提交）。其余各组项在
    # 硬件调度下的结果不归本片判，只要求程序跑到末行。
    # 没有本切片的实测：两次 GPU 设备重启各约 50 s（KMD-RCV-PF:zink-fill 的实测），vkinterop -ext d3d11 一次估 60 s。
    @{
      Name     = 'hwsch-km'
      Seconds  = 240
      Why      = 'subject under test: hardware scheduling is off by default and HwSch is read when the device starts, so the slice sets HwSch and restarts the GPU device to see the driver drop the extension; time not yet measured on the board: two GPU device restarts of about 50 s each (measured in KMD-RCV-PF:zink-fill), one kernel log read for the hwsch lines and one vkinterop -ext d3d11 run estimated at 60 s'
      Needs    = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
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
        @{ Name = 'km'; Session = 'service'; Upload = 'arm64/vkinterop.exe'; Exe = '{stage}\arm64\vkinterop.exe'
          Args = @('-ext', 'd3d11'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks   = @(
        # 驱动建物理设备时判出硬件调度打开，写一行不报的原因。
        @{ Id = 'reason'; From = 'km'; Kind = 'match'
          Pattern = 'panvk: VK_KHR_win32_keyed_mutex not advertised: hardware scheduling is enabled on adapter [0-9a-f]{16}, and the keyed mutex sync object is a legacy fence that hardware queues do not accept$' }
        # 探针看到的设备扩展表里没有它；外部内存两项照报。
        @{ Id = 'init'; From = 'km'; Kind = 'match'
          Pattern = '^VKI-EXT d3d11 init vk=".*" vkapi=\S+ ext_mem=1 ext_mem_win32=1 keyed_mutex=0 ' }
        @{ Id = 'skip.nt'; From = 'km'; Kind = 'match'
          Pattern = '^TEST keyed_mutex_nt\s+SKIP reason=no_extension query=device_extension_not_reported$' }
        @{ Id = 'skip.kmt'; From = 'km'; Kind = 'match'
          Pattern = '^TEST keyed_mutex_kmt\s+SKIP reason=no_extension query=device_extension_not_reported$' }
        @{ Id = 'skip.timeout'; From = 'km'; Kind = 'match'
          Pattern = '^TEST keyed_mutex_timeout\s+SKIP reason=no_extension query=device_extension_not_reported$' }
        # 带键控互斥的各项都没有执行：不出 PASS、FAIL 或 PARTIAL，也没有提交路径的拒绝行。
        @{ Id = 'km.none'; From = 'km'; Kind = 'absent'; Pattern = '^TEST (keyed_mutex_\S+|s_km_\S+)\s+(PASS|FAIL|PARTIAL)' }
        @{ Id = 'submit.none'; From = 'km'; Kind = 'absent'; Pattern = 'keyed mutex sync object is a legacy fence; hardware queues' }
        @{ Id = 'ran'; From = 'km'; Kind = 'match'; Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ ' }
        @{ Id = 'result'; From = 'km'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = 'klog'; From = 'km:klog'; Kind = 'klog-clean' }
      )
    }
    # rt-priv：运行时私有数据的取样与活数据上的比对（platform.md“运行时私有数据的版本”）。版本三档与比对规则在
    # pan_wddm_rt_priv.h，本进程的比对结论在 pan_wddm_rt_version.h。每次开发板 Windows 更新之后跑一次本片：系统
    # 运行时换了修订号时这里取到新样本。
    # 取样：d3d12probe -share -rtpriv 在 ARM64、x64、x86 三个进程与 Agility 运行时（d3d12probe-agility，只有 ARM64
    # 的一份）各跑一次：D12P-RTPRIV-RUNTIME 行是本进程装载的 D3D12Core.dll，D12P-RTPRIV 行是每个 NT 句柄经 D3DKMT
    # 读回的运行时私有数据与资源级私有数据（样本进 mesa 的 pan_wddm_rt_priv_samples.h，做法见该文件头）。share_heap、
    # share_buffer 与只取样的 share_rtpriv_tex64 是样本库的 heap、buffer、tex_plain64 同一建法，各要 280 字节。
    # 比对：vkinterop -ext d3d12（ARM64）的 d3d12_heap 在同一进程里把 D3D12 自建的共享堆按 NT 句柄导入 Vulkan，
    # kmod 拿描述块打包与运行时的原文逐双字比，写一行结果（开发板系统运行时 9457 在版本表内时 class=verified，
    # 只作正对照）；之后的 vk_export_to_d3d12 照旧通过、导出不出“不写运行时私有数据”的原因行。
    # D3D12 缺省打开，步骤不设环境变量。没有本切片的实测：三个架构的 -share 各约 40 s（D12-SHR-RES:share-ds 的实测），
    # Agility 一次同样约 40 s，vkinterop -ext d3d12 估 60 s，各步另读内核日志。
    @{
      Name     = 'rt-priv'
      Seconds  = 300
      Why      = 'time not yet measured on the board: d3d12probe -share -rtpriv on arm64, x64 and x86 at about 40 s each (measured for -share in D12-SHR-RES:share-ds), one d3d12probe-agility run of about 40 s and one vkinterop -ext d3d12 run estimated at 60 s, each step with its kernel log'
      Needs    = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps    = @(
        @{ Name = 'd12share'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64', 'x86')
          Exe = '{probe}\d3d12probe.exe'; Args = @('-share', '-rtpriv'); TimeoutSec = 230; KernelLog = $true }
        @{ Name = 'd12share-agility'; Session = 'service'; Exe = '{pkg}\d3d12probe-agility.exe'; Args = @('-share', '-rtpriv')
          TimeoutSec = 230; KernelLog = $true }
        @{ Name = 'vkx'; Session = 'service'; Upload = 'arm64/vkinterop.exe'; Exe = '{stage}\arm64\vkinterop.exe'
          Args = @('-ext', 'd3d12'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks   = @(
        # ---- 取样：每个架构与 Agility 各一行运行时，三类对象各 280 字节，全部 D12P-RTPRIV 行收进证据 ----
        @{ Id = '{arch}.runtime'; ForEach = 'arch'; From = 'd12share-{arch}'; Kind = 'match'; Pattern = '^D12P-RTPRIV-RUNTIME arch=' }
        @{ Id = '{arch}.heap'; ForEach = 'arch'; From = 'd12share-{arch}'; Kind = 'match'
          Pattern = '^D12P-RTPRIV test=share_heap item=heap .* rt_bytes=280 dwords=' }
        @{ Id = '{arch}.buffer'; ForEach = 'arch'; From = 'd12share-{arch}'; Kind = 'match'
          Pattern = '^D12P-RTPRIV test=share_buffer item=buffer .* rt_bytes=280 dwords=' }
        @{ Id = '{arch}.tex64'; ForEach = 'arch'; From = 'd12share-{arch}'; Kind = 'match'
          Pattern = '^D12P-RTPRIV test=share_rtpriv_tex64 item=tex64 .* rt_bytes=280 dwords=' }
        @{ Id = '{arch}.samples'; ForEach = 'arch'; From = 'd12share-{arch}'; Kind = 'info'; Pattern = '^D12P-RTPRIV' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'd12share-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = 'agility.runtime'; From = 'd12share-agility'; Kind = 'match'; Pattern = '^D12P-RTPRIV-RUNTIME arch=' }
        @{ Id = 'agility.heap'; From = 'd12share-agility'; Kind = 'match'
          Pattern = '^D12P-RTPRIV test=share_heap item=heap .* rt_bytes=280 dwords=' }
        @{ Id = 'agility.buffer'; From = 'd12share-agility'; Kind = 'match'
          Pattern = '^D12P-RTPRIV test=share_buffer item=buffer .* rt_bytes=280 dwords=' }
        @{ Id = 'agility.tex64'; From = 'd12share-agility'; Kind = 'match'
          Pattern = '^D12P-RTPRIV test=share_rtpriv_tex64 item=tex64 .* rt_bytes=280 dwords=' }
        @{ Id = 'agility.samples'; From = 'd12share-agility'; Kind = 'info'; Pattern = '^D12P-RTPRIV' }
        @{ Id = 'agility.klog'; From = 'd12share-agility:klog'; Kind = 'klog-clean' }
        # ---- 活数据上的比对：导入 D3D12 自建的堆时比对一致，核实版本的导出照旧 ----
        @{ Id = 'vkx.heap'; From = 'vkx'; Kind = 'match'; Pattern = '^TEST d3d12_heap\s+PASS' }
        @{ Id = 'vkx.export'; From = 'vkx'; Kind = 'match'; Pattern = '^TEST vk_export_to_d3d12\s+PASS' }
        @{ Id = 'vkx.compare'; From = 'vkx'; Kind = 'match'
          Pattern = 'pan_wddm_kmod: runtime private data compare: D3D12-created buffer .* result=equal compared=39' }
        @{ Id = 'vkx.compare_line'; From = 'vkx'; Kind = 'info'; Pattern = 'runtime private data compare: ' }
        @{ Id = 'vkx.export_written'; From = 'vkx'; Kind = 'absent'; Pattern = 'gets no D3D12 runtime private data' }
        @{ Id = 'vkx.klog'; From = 'vkx:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
