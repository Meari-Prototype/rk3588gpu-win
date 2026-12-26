# 内核日志的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”一节；限频的规则与 15 处清单见 reference.md 的“限频的行”。
# 写法规则见 docs/testing/board/criteria.md：缺省状态验证、期望值由读数推出、门槛写出处、维护者在场的窗口。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-DIAG-KLOG'
  Title   = 'Kernel log: debug lines at submission, fence and interrupt rate are sampled; allocation and page-table lines are kept'
  Minutes = 3
  # 离屏渲染的探针负载，不出画面。
  Visible = 'none'
  # 显式写出：不写时按 README“代码位置”第一列取（log.c、rk3588gpu.h、wddmif.h、logring.h），漏掉限频调用点所在的
  # 7 个文件，又多出两个与行量无关的头。
  Paths   = @(
    'driver/rk3588gpu.h'
    'driver/log.c'
    'driver/hwq_exec.c'
    'driver/submit.c'
    'driver/paging.c'
    'driver/iface.c'
    'driver/group.c'
    'driver/ddi_submit.c'
    'driver/hwq.c'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # 日志量：arm64 上跑一次 d3d12probe -sm6（与 D12-SM6-SM66:sm6 同一负载），取整份内核日志。
    #   - 15 类限频行各数行数，每类不超过 256 行（新驱动只有首次或前 32 次与每 1024 次一行）；
    #   - 受保护的 alloc created 与 pg upd#… queued 行照写（各至少一行）；
    #   - 下面 info 一条读全部 D 行：板上按判据与取值的正则筛 D 行（board-exec.ps1 的 Get-BoardKlogKeep），有了这一条
    #     一行 D 也不筛，证据里是整份日志（load-arm64-klog-filter.txt 应是 KLOGR-FILTER dropped=0），用来按类统计行数、估算日志写满一份的时间。
    # 不加 klog-clean：本片只量日志，-sm6 本身的 E 行不归本模块。
    @{
      Name     = 'volume'
      # 时长预算：同一负载 D12-SM6-SM66:sm6 在 20261216-0543 那一批里三个架构合计约 1 分钟（证据目录里步骤脚本与输出的
      # 时刻 05:46 → 05:47），本片只跑 arm64；TimeoutSec 230 照 sm6 那一步，只是上限。
      Seconds  = 60
      Steps    = @(
        # RK_D3D12=1 打开本驱动的 D3D12；不设时装载策略拒绝进程，探针一项都不运行。
        @{ Name = 'load'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'; Args = @('-sm6')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 230; KernelLog = $true }
      )
      # 15 类限频行，按行首的原文前缀认（不依赖新加的行尾计数），新旧驱动的行都认得；反常情形照常每次写的那几类
      # （第 7、9、10、11 类）的反常行也算进去，板上很少。编号与 reference.md“限频的行”一表相同。
      Extract  = @(
        # 1：hwq_exec.c RkgHwqSubmitToQueue。行尾要求 staged (submit #n)，排除同样以 'hwq: submit to hw queue' 开头的
        #    呈现记录行（行尾是 (present record #n, submit #n)，前 32 加每 256 次）。
        @{ Name = 's01_hwq_submit'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] [ID] hwq: submit to hw queue \S+ \(group \d+ cs \d+\): .* staged \(submit #\d+\)' }
        # 2、3：hwq_exec.c RkgHwqSubmitToSystemQueue 的内联与暂存两支（共用 RkgHwqSysSubmits）
        @{ Name = 's02_sys_inline'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] [ID] hwq: submit to system context hw queue \S+: .*paging table executed inline on the CPU' }
        @{ Name = 's03_sys_staged'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] [ID] hwq: submit to system context hw queue \S+: .*command table copied \(\d+ bytes\)' }
        # 4、5：submit.c RkgQueuePushLocked 的硬件队列与软件调度两种作业写环
        @{ Name = 's04_hwq_push'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] [ID] hwq: progress fence \d+ -> group \d+ CSG -?\d+ CS \d+: ' }
        @{ Name = 's05_sched_push'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] [ID] sched: fence \d+ -> group \d+ CSG -?\d+ CS \d+: ' }
        # 6：ddi_submit.c 核对通过的那一行（fence 号后面是冒号；同前缀的 'ddi: submit fence <n> context' 是另一行，不限频）
        @{ Name = 's06_ddi_submit'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] [ID] ddi: submit fence \d+: \d+ queue submission\(s\), ' }
        # 7：hwq_exec.c RkgHwqRunPagingTable 的执行结果行
        @{ Name = 's07_sys_run'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] D hwq: system context submit fence \d+: \d+/\d+ paging record\(s\) executed on the CPU' }
        # 8：hwq_exec.c RkgHwqRunSystemSubmits
        @{ Name = 's08_sys_round'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] D hwq: executed no-group context submissions on \d+ queue\(s\)' }
        # 9：ddi_submit.c 软件调度的分页包
        @{ Name = 's09_ddi_paging'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] D ddi: paging fence \d+: \d+/\d+ record\(s\) executed, ' }
        # 10：paging.c RkgPgAsFlush（update 与 flush_tlb 两种记录；失败支是 E）
        @{ Name = 's10_pg_asflush'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] [DE] pg \S+: process \S+ vm \d+ AS-?\d+ LOCK/UNLOCK \[' }
        # 11：iface.c GpuIfaceGlbEvents（只带 GLB_IDLE 的限频；带别的位的照写，同算进来）
        @{ Name = 's11_glb_events'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] D glb: events [0-9a-f]{8} \(req [0-9a-f]{8} ack [0-9a-f]{8}\)' }
        # 12：group.c RkgSchedBindWaitingLocked 的聚焦呈现让出检查
        @{ Name = 's12_focus_skip'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] D sched: focus present: yield check #\d+ found nothing to rotate' }
        # 13、14：submit.c RkgWddmSubmit 受理入队的两种行（共用 RkgSchedQueuedSubmits）
        @{ Name = 's13_queued_unbound'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] D submit: fence \d+ on wddm group \d+ queued \(not bound yet; ' }
        @{ Name = 's14_queued_csg'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] D submit: fence \d+ on wddm group \d+ queued on CSG -?\d+' }
        # 15：hwq.c RkgHwqFenceRecExecute 写成功的那一行（重放与栅栏已到位两行另写，不在其中）
        @{ Name = 's15_fence_write'; From = 'load-{arch}:klog'; Min = 0
          Pattern = '\] D hwq: signal_monitored_fence #\d+ from .* submission \d+: \d+ written at ' }
      )
      Checks   = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'load-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=\d+ fail=0 exit=0( |$)' }
        # 每类不超过 256 行。旧驱动同一窗口约 6 万行（2026-12-16 开发板实测 D12-SM6-SM66:sm6 的 kjudge 读数
        # lines=2146 + KLOGR-FILTER dropped=58508），提交与分页类各有数千行，这条判据能把新旧驱动分开。
        @{ Id = 'sampled.s01_hwq_submit'; Kind = 'value'; Value = '{#s01_hwq_submit}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s02_sys_inline'; Kind = 'value'; Value = '{#s02_sys_inline}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s03_sys_staged'; Kind = 'value'; Value = '{#s03_sys_staged}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s04_hwq_push'; Kind = 'value'; Value = '{#s04_hwq_push}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s05_sched_push'; Kind = 'value'; Value = '{#s05_sched_push}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s06_ddi_submit'; Kind = 'value'; Value = '{#s06_ddi_submit}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s07_sys_run'; Kind = 'value'; Value = '{#s07_sys_run}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s08_sys_round'; Kind = 'value'; Value = '{#s08_sys_round}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s09_ddi_paging'; Kind = 'value'; Value = '{#s09_ddi_paging}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s10_pg_asflush'; Kind = 'value'; Value = '{#s10_pg_asflush}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s11_glb_events'; Kind = 'value'; Value = '{#s11_glb_events}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s12_focus_skip'; Kind = 'value'; Value = '{#s12_focus_skip}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s13_queued_unbound'; Kind = 'value'; Value = '{#s13_queued_unbound}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s14_queued_csg'; Kind = 'value'; Value = '{#s14_queued_csg}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        @{ Id = 'sampled.s15_fence_write'; Kind = 'value'; Value = '{#s15_fence_write}'; Max = 256
          Source = '230 s at no more than 1000 events/s is 224 sampled lines plus the first 32; the busiest Civilization VI capture of 12-26 peaked at 502 hwq submissions/s' }
        # 受保护的行原样照写（GPU 地址占用的逐行重建靠它们）：alloc created（前 32 次是 I）与 pg upd#… queued 各至少一行。
        @{ Id = '{arch}.kept.alloc_created'; ForEach = 'arch'; From = 'load-{arch}:klog'; Kind = 'match'; Min = 1
          Pattern = '\] [ID] alloc \S+ \(#\d+\): created ' }
        @{ Id = '{arch}.kept.pg_upd'; ForEach = 'arch'; From = 'load-{arch}:klog'; Kind = 'match'; Min = 1
          Pattern = 'pg upd#\d+ queued: ' }
        # 全部 D 行（读数是窗口里的 D 行数）。作用是让板上不筛 D 行，证据里留整份日志（见切片前的说明）。
        @{ Id = '{arch}.dlines'; ForEach = 'arch'; From = 'load-{arch}:klog'; Kind = 'info'; Pattern = '^\[[^\]]*\] D ' }
        # 限频行的采样行（行尾带累计数的那几种；第 7 类的后缀是 '; run #n)'，第 6 类的 ' (#n)' 由它自己的 Extract 计数）
        @{ Id = '{arch}.samples'; ForEach = 'arch'; From = 'load-{arch}:klog'; Kind = 'info'
          Pattern = '(\(|; )(submit|system submit|push|run|round|flush|idle ack|skip|queued submit|write|paging run) #\d+\)' }
        @{ Id = '{arch}.logrot'; ForEach = 'arch'; From = 'load-{arch}:klog'; Kind = 'info'; Pattern = '\] I log: ' }
      )
    }
  )
}
