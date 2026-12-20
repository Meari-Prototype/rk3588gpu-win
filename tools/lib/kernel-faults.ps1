# kernel-faults.ps1：从本驱动的内核日志（C:\rock5t\gpu\logs\rk3588gpu-kernel.log）里认出页错误与超时恢复的事件行。
#   tools\board\ 下的 capture-check.ps1、d9-apps.ps1、d11-apps.ps1、d12-apps.ps1、x8-run.ps1 与 perf-bench.ps1 共用这一份判法，
#   脚本 dot-source 本文件后调用：
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
#     $kind   = Get-KernelEventKind $line        # 'fault'（页错误与 GPU 的总线错误等故障）、'tdr'（超时恢复）或 ''（不是这两类事件）
#     $events = Select-KernelFaultLines $lines   # 一段日志里的事件行，外加按累计计数补记的说明行
#
#   放在哪：仓库里是 tools\lib\kernel-faults.ps1；驱动包里由 tools\build.ps1 拷成 <包根>\lib\kernel-faults.ps1。
#   基准套件里由 tools\perf\pack-perf-kit.ps1 拷成 <套件>\lib\kernel-faults.ps1。
#   板上单独复制这几个脚本时，把本文件一并复制到脚本所在目录的 lib\ 下。脚本按 <脚本目录>\lib\、<脚本目录>\..\lib\
#   的次序找它，都找不到时停下并写出找过的位置；d9/d11/d12-apps.ps1 只在 run 子命令里找，list、prepare 不需要它。
#
#   行的格式："[<秒>] <级别> <消息>"，级别 D、I、W、E（driver/log.c 的 GpuLogWrite）；摘录里去掉时间戳的
#   "<级别> <消息>" 同样认。
#
#   判法：只认 W 与 E 两级、消息以驱动真正报这两类事件时写的前缀开头的行（"mmu: AS<n> fault "、"gpu: GPU_FAULT status="、"gpu: PROTM_FAULT" 只认 E 级）。只按词匹配会误判：
#     - 换出钩子的说明行 "I pg ... evict hook: ... (not a fault; ...) ... (an MMU fault on the reservation goes to the
#       page-fault path) ..."（driver/paging.c）不是故障；有在途作业时同一句以 W 级写出。
#     - 调度器的 "W sched: group ... kept on CSG ... raises an MMU fault ..."（group.c）是说明行。
#     - "W hwq: resume hw engine ... (DMA_COMPLETED or DMA_PAGE_FAULTED <n>, ...)"（hwq.c）是计数行。
#     - "I ddi: ResetFromTimeout -> ..."（DDI 返回行）、"I diag: stop device: ddi counts: ... ResetFromTimeout=1 ..."、
#       每秒一行的 "I sched counts (persist): ... pagefault <n> ...; tdr_flushed <n>; ..." 是 I 级的返回行与累计计数。
#     - I 级的 "vdec: page fault reported"、"video: venc page fault reported" 等跟在 E、W 级的事件行之后，不重复计。
#
#   页错误的前缀（全部取自 driver/ 下 GpuLog 的格式串）：
#     GPU：
#       "pagefault: "                 submit.c：上报给系统的 DMA_PAGE_FAULTED、HWQUEUE_PAGE_FAULTED，挂起与接管、
#                                     没有上报的说明行
#       "coldlost: DMA_PAGE_FAULTED"  submit.c：冷启动丢了上下文，按页错误上报
#       "hwq: HWQUEUE_PAGE_FAULTED "  hwq.c：硬件队列一路的上报行与没有上报的说明行
#       "ddi: node <n> page fault fence "  ddi.c：上报的 fence 低于上一次时改报的说明行
#       "vm: unhandled page fault "   vm.c
#       "mmu: AS<n> fault "           hw.c：MMU 中断的故障行，只认 E 级。FAULTSTATUS 为 0 时同一句以 W 级写出，
#                                     源码注释说这种读数的原因未查明（IRQ_TEST 触发的是命令完成位，不产生这一行）
#       "fw: AS0 page fault "         fw.c：固件启动失败时 AS0 的页错误
#       "fw: GPU bus fault on the MCU address space after a failed FW_START"
#                                     fw.c（GpuOpFwStart 的 StopMcu 一段）：固件启动失败时 MCU 地址空间上的 GPU 总线错误
#       "fw: fault state after a failed FW_START: <结论>;"
#                                     fw.c（GpuFwStartFailReport）：固件启动失败时的故障判读行，按冒号后的结论判，
#                                     不按 "fault" 一词匹配。算的结论："AS0 page fault"、
#                                     "GPU bus fault on the MCU address space"、"GPU bus fault on a user address space"、
#                                     "page fault on a user address space only"。不算的结论："no page fault and no bus fault"
#                                     （MCU 启动超时而没有任何故障位，这一句里也有 "fault" 一词）
#       "gpu: GPU_FAULT status="      hw.c（GpuIrqDpcLine 的 GPU 一路）：GPU_FAULTSTATUS 报告的 GPU 级故障，只认 E 级。
#                                     CSF GPU 的总线错误由 GPU_FAULTSTATUS 报告，不在 MMU 中断里（kbase
#                                     device/backend/mali_kbase_device_hw_csf.c 的 kbase_gpu_fault_interrupt）。
#                                     W 级的 "dump (<场合>): GPU_FAULT status=..." 是现场读数行，行首不同，不算
#       "gpu: PROTM_FAULT"            hw.c（GpuIrqDpcLine 的 GPU 一路）：保护模式故障，只认 E 级
#     这几类都不是页错误，但同样是 GPU 访存一侧的故障，按 'fault' 返回，不另设类别：各调用方只认 'fault'、'tdr' 与空串。
#     显示（vop_mmu，vopmmu.c）：
#       "vopmmu: grp<n> fault: "      一个垂直同步周期内的页错误与总线错误计数行
#       "vopmmu: grp<n> active fault "  停顿超时后由强制复位清掉的故障
#       "vopmmu: page fault storm: "  风暴保护屏蔽了故障中断（I 级的 "page fault storm cleared" 不算）
#     视频（vdec.c；单元名 venc、venc1、v121、jpgd、iep2、jpe0～jpe3、rga0～rga1，行首 "video: <单元> "）：
#       "vdec: page fault "           没有在途作业、地址在影子页表范围之外、上报之后、没有上报
#       "vdec: job <n> hit an IOMMU fault"、"vdec: job <n> hit an AV1 fault"
#       "vdec: job <n> AV1 page fault"（含 "... AV1 page fault walk"）、"vdec: job <n> page fault walk"、
#       "vdec: job <n>: page fault addr "（地址落在 SRAM 行缓冲窗口）
#       "vdec: engine <n> (node <n>): vsi fault "、"vdec: engine <n> (node <n>): AV1 page fault "
#       "video: <单元> page fault "   上报之后、没有在途作业、地址在影子页表范围之外、没有上报
#       "video: <单元> iommu group <n> addr "  没有在途作业的 IOMMU 故障
#       "video: <单元> iommu <故障名> at iova "、"video: [<单元> ]group <n> <故障名> at iova "
#                                     故障名为 page fault read、page fault write、bus error（各文件的 FaultName 表）。
#                                     各视频单元的中断 DPC 每类第一次写的 E 级行：jpgd、jpe<n>、v121 写 "iommu"
#                                     （video_jpgd_hw.c、video_jpege_hw.c、video_v121_hw.c），venc、venc1 与不带单元名的
#                                     vdec 写 "group <n>"（video_venc_hw.c、video_hw.c）。引擎正在复位时 vdec.c 只写
#                                     D 级行，这一行是这次故障唯一的 E 级记录
#       "video: <单元> job <n> hit an IOMMU fault"、"... ended by the hardware watchdog after a page fault"、
#       "... ended by the hardware timeout after a page fault"、"... page fault walk"
#   超时恢复的前缀：
#     系统的超时检测与恢复（TDR）：系统先调单引擎复位 DxgkDdiResetEngine，失败再整卡 DxgkDdiResetFromTimeout，最后
#     DxgkDdiRestartFromTimeout（docs/external/dxgkrnl/tdr.md 的"阶段"一表），三步都属同一次恢复：
#       "tdr: "                       ddi.c、submit.c：ResetFromTimeout、RestartFromTimeout、ResetEngine 与恢复期间的
#                                     状态行（ResetEngine 的 I 级快照行不算，同一次复位另有 W 级的结论行）
#       "sched: pre-reset"            group.c：复位前逐组的处置行
#       "vdec: ResetEngine "          vdec.c：视频节点的单引擎复位
#     硬件调度一路系统调 DxgkDdiResetHwEngine 时，驱动在这个 DDI 里自行复位判死的引擎（hwq.c）：
#       "hwq: reset hw engine node <n>: engine faulted "         自行复位成功的结论行（W）
#       "hwq: reset hw engine node <n>: <k> group(s) terminated"  这次复位终止与作废的汇总行（W；有作废失败时 E）
#     驱动自己在视频作业超时之后复位视频引擎（不经系统的 TDR，同样是一次超时恢复）：
#       "vdec: job <n> timed out"     vdec.c
#     不算 "reset: begin (<原因>)"（reset.c）：WDDM 下 ping、CSG ack、清缓存与 AS 超时只把引擎置为 Faulted、等系统的
#     TDR（reset.c 的 RkgResetRequest），慢复位 RkgResetRun 只剩手动触发一种原因，日志里只会有 "reset: begin (manual)"。
#
#   约束：本文件只定义函数，不运行程序，不读写文件，不改调用方的选项。

# 一行内核日志属于哪一类事件：'fault'（页错误与 GPU 的总线错误等故障）、'tdr'（超时恢复）或 ''。前缀与依据见文件头。
function Get-KernelEventKind {
    param([AllowEmptyString()][AllowNull()][string]$Line)
    if (-not $Line) { return '' }
    $m = [regex]::Match($Line, '^(?:\[\s*[0-9.]+\]\s+)?([WE])\s+(.*)$')
    if (-not $m.Success) { return '' }
    $level = $m.Groups[1].Value
    $msg = $m.Groups[2].Value
    $unit = '(?:venc1?|v121|jpgd|iep2|jpe\d|rga\d)'
    $fault = '^(?:pagefault: |coldlost: DMA_PAGE_FAULTED|hwq: HWQUEUE_PAGE_FAULTED |ddi: node \d+ page fault fence |' +
        'vm: unhandled page fault |fw: AS0 page fault |' +
        'fw: GPU bus fault on the MCU address space after a failed FW_START|' +
        'fw: fault state after a failed FW_START: (?:AS0 page fault|GPU bus fault on the MCU address space|' +
        'GPU bus fault on a user address space|page fault on a user address space only);|' +
        'vopmmu: grp\d+ fault: |vopmmu: grp\d+ active fault |vopmmu: page fault storm: |' +
        'vdec: page fault |vdec: job \d+ hit an (?:IOMMU|AV1) fault|vdec: job \d+ (?:AV1 )?page fault|' +
        'vdec: job \d+: page fault addr |vdec: engine \d+ \(node \d+\): (?:vsi fault |AV1 page fault )|' +
        "video: $unit (?:page fault |iommu group \d+ addr )|" +
        "video: (?:$unit )?(?:iommu|group \d+) (?:page fault (?:read|write)|bus error) at iova |" +
        "video: $unit job \d+ (?:hit an IOMMU fault|ended by the hardware (?:watchdog|timeout) after a page fault|page fault walk))"
    # 只认 E 级的故障行：MMU 中断的故障行（W 级是 FAULTSTATUS 为 0 的同一句，driver/hw.c 的 GpuLogAsFaults），
    # GPU 中断的 GPU_FAULT 与 PROTM_FAULT 行（driver/hw.c 的 GpuIrqDpcLine 只以 E 级写这两行）。
    $faultE = '^(?:mmu: AS\d+ fault |gpu: GPU_FAULT status=|gpu: PROTM_FAULT)'
    $tdr = '^(?:tdr: |sched: pre-reset|vdec: ResetEngine |vdec: job \d+ timed out|' +
        'hwq: reset hw engine node \d+: (?:engine faulted |\d+ group\(s\) terminated))'
    if ($msg -cmatch $fault) { return 'fault' }
    if ($level -ceq 'E' -and $msg -cmatch $faultE) { return 'fault' }
    if ($msg -cmatch $tdr) { return 'tdr' }
    return ''
}

# 从一段内核日志行里取这次运行期间新发生的超时恢复与页错误（按 Get-KernelEventKind 判）。
# 调度器每秒一行的 "I sched counts (persist): ... pagefault <n> ...; tdr_flushed <n>; ..." 不按行计：取值是从加载驱动
# 起的累计数，前面的程序出过一次页错误之后，后面每次运行的每一行都带 "pagefault 1"（开发板实测：D3D9 模式的
# Tropics、Sanctuary 段里分别有 63、303 行，段内 E 行 0、超时恢复 0）。段内首末两行的取值增加了，说明这次运行里
# 真的出过页错误或超时恢复；这时段内若没有对应的事件行（事件行落在段的起点之前、轮转时丢了，或驱动换了写法而
# 前缀不再相符），补一条写明计数从多少增到多少的行，免得漏判。返回事件行（原样）与补记行。
function Select-KernelFaultLines {
    param([string[]]$KernelLines)
    $events = [Collections.Generic.List[string]]::new()
    $first = @{}
    $last = @{}
    $tdrSeen = $false
    $faultSeen = $false
    foreach ($line in @($KernelLines)) {
        if ($line -match 'sched counts') {
            foreach ($key in @('pagefault', 'tdr_flushed')) {
                if ($line -match "\b$key (\d+)\b") {
                    if (-not $first.ContainsKey($key)) { $first[$key] = [long]$Matches[1] }
                    $last[$key] = [long]$Matches[1]
                }
            }
            continue
        }
        $kind = Get-KernelEventKind $line
        if ($kind -eq 'tdr') { $tdrSeen = $true; $events.Add($line) }
        elseif ($kind -eq 'fault') { $faultSeen = $true; $events.Add($line) }
    }
    if ($last.ContainsKey('pagefault') -and $last['pagefault'] -gt $first['pagefault'] -and -not $faultSeen) {
        $events.Add("sched counts: pagefault rose from $($first['pagefault']) to $($last['pagefault']) during the run, but the segment has no page-fault line")
    }
    if ($last.ContainsKey('tdr_flushed') -and $last['tdr_flushed'] -gt $first['tdr_flushed'] -and -not $tdrSeen) {
        $events.Add("sched counts: tdr_flushed rose from $($first['tdr_flushed']) to $($last['tdr_flushed']) during the run, but the segment has no timeout-recovery line")
    }
    $events.ToArray()
}
