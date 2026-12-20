# 视频队列与执行的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的"诊断开关""开发板步骤"与"判据汇总"三节；日志行的原文见 reference.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 两个切片各运行一次 d3d12probe -vaux（离屏，不出画面），读这一步的 D3D12 用户态驱动日志（'<步骤>-umd12'）：
#   worker-probe：打开诊断开关 RK_D3D12_VIDEO_SEGMENT_PROBE，核对工作线程专用队列（W 专用队列）的探针行、
#                 延后段的两种探针行、W 专用队列的建成行与拆除行；
#   worker-default：不设诊断开关，核对 vaux_queue 仍 PASS、没有任何探针行，W 专用队列照常建拆。
# 缺省状态验证：视频单元（Parameters\VideoEnable、VideoEnc）与专利开关（适配器类键 VideoDecodeH264、VideoEncodeH264）
# 按驱动缺省与测试板装包时补写的值启用；硬件调度（Parameters\HwSch，INF 缺省 1）下视频节点照报、走驱动的软件调度。两个切片不写开关、
# 不重启 GPU 设备，前提由 Preflight 核对。
# RK_D3D12=1 是 D3D12 用户态驱动放行进程的条件，RK_D3D12_LEVEL=11_0 是 d3d12probe 的运行条件（同 VID-ENG-JOB:next-done）。
# -vaux 的错误帧一段按设计造出失败作业（内核日志里有 E 级的 job failed 行），所以两个切片都不判内核日志。
# 期望的队列数不写死：建成行按队列类型取出解码、编码、视频处理三类队列，解码与编码的每一条都要有自己的 WORKER_QUEUE 角色行。
# 拆除行的条数等于三类队列的条数：视频处理队列也建上下文组（伴随队列为主，RGA3 与 IEP2 的上下文，不建 W 专用队列，
# 见 design.md 的"处理队列的上下文组"），两个硬件单元都不可用时它不建组，所以这一类的拆除行按"没有 W 专用队列"的条数计。
# 解码、编码的组都带 W 专用队列（worker_queue=1），视频处理的组不带（worker_queue=0）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-D12V-QUE'
  Title   = 'Video queues: the worker queue of the deferred segments is built, used by the probe and torn down with the group'
  Minutes = 2
  # d3d12probe -vaux 离屏运行，屏幕上不绘制任何内容。
  Visible = 'none'
  Paths   = @('src/panfrost/d3d12/d3d12_video_deferred.c', 'src/panfrost/d3d12/d3d12_video_deferred.h',
              'src/panfrost/d3d12/d3d12_video_queue_panvk.c', 'src/panfrost/d3d12/d3d12_video_exec.c',
              'src/panfrost/d3d12/d3d12_video_exec.h', 'src/panfrost/d3d12/d3d12_video_queue_rules.h')
  Slices  = @(
    # worker-probe：诊断开关打开时，工作线程在每个延后段里经 W 专用队列提交一张空命令缓冲并 CPU 等到完成，
    # 前 8 段各写一行 video worker queue probe；同一次运行里延后段另写 video segment probe 与 video segment order probe。
    # 没有本切片的实测：按同为一次 d3d12probe -vaux 的 VID-ENG-JOB:next-done 的预算（60 s，那一片另取内核日志）估计。
    @{
      Name      = 'worker-probe'
      Seconds   = 60
      Why       = 'diagnostic: RK_D3D12_VIDEO_SEGMENT_PROBE=1 is the diagnostic switch of the deferred segments that makes the worker thread submit one empty command buffer on its worker queue and write the probe lines; it changes no default state of the board. Not measured on the board yet: one d3d12probe -vaux run without the kernel log, budgeted like VID-ENG-JOB:next-done (60 s).'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' }; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc''); ''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264''); ''SWITCH VideoEncodeH264='' + (Read-Sw $c ''VideoEncodeH264'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'h264.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!(absent|1)$)' }
          @{ Id = 'h264e.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeH264=' }
          @{ Id = 'h264e.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeH264=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        # -expect-h264 on 由前提推出：适配器类键 VideoDecodeH264 为开（测试板装包时补写 1）。
        @{ Name = 'probe'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-vaux', '-expect-h264', 'on')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0'; RK_D3D12_VIDEO_SEGMENT_PROBE = '1' }; TimeoutSec = 230 }
      )
      Extract   = @(
        @{ Name = 'decq'; From = 'probe-umd12'; Pattern = 'pfnCreateCommandQueue: queue (?<q>\S+) created: type video_decode,' }
        @{ Name = 'encq'; From = 'probe-umd12'; Pattern = 'pfnCreateCommandQueue: queue (?<q>\S+) created: type video_encode,' }
        @{ Name = 'procq'; From = 'probe-umd12'; Pattern = 'pfnCreateCommandQueue: queue (?<q>\S+) created: type video_process,' }
        @{ Name = 'vgroup'; From = 'probe-umd12'; Pattern = 'video group destroyed: contexts=(?<ctx>\d+) fences=\d+ companion=\d+ worker_queue=\d+ skip_wait=\d+ vm_paging_noted=(?<vmp>\d+)' }
        # 拆除行按 worker_queue 分两种：解码、编码的组有 W 专用队列，视频处理的组没有。两个硬件单元都不可用时后者一条也没有。
        @{ Name = 'wq1'; From = 'probe-umd12'; Pattern = 'video group destroyed: .*worker_queue=1 ' }
        @{ Name = 'wq0'; From = 'probe-umd12'; Pattern = 'video group destroyed: .*worker_queue=0 '; Min = 0 }
        @{ Name = 'wprobe'; From = 'probe-umd12'; Pattern = 'video worker queue probe queue=(?<queue>video_decode|video_encode) k=(?<k>\d+) submit_wait_us=(?<us>\d+) hr=0x' }
        @{ Name = 'sprobe'; From = 'probe-umd12'; Pattern = 'video segment probe queue=(?<queue>video_decode|video_encode) k=(?<k>\d+) companion_us=\d+ deferred_signal_to_gpu_us=(?<us>\d+)' }
      )
      Checks    = @(
        @{ Id = 'vaux'; From = 'probe'; Kind = 'match'; Pattern = '^TEST vaux_queue +PASS' }
        @{ Id = 'result'; From = 'probe'; Kind = 'info'; Pattern = '^RESULT ' }
        # W 专用队列的探针行：解码、编码队列各至少一行，返回码都是 S_OK，提交加 CPU 等待的用时小于 10 ms。
        @{ Id = 'wprobe.decode'; From = 'probe-umd12'; Kind = 'match'
          Pattern = 'video worker queue probe queue=video_decode k=[0-9]+ submit_wait_us=[0-9]+ hr=0x00000000' }
        @{ Id = 'wprobe.encode'; From = 'probe-umd12'; Kind = 'match'
          Pattern = 'video worker queue probe queue=video_encode k=[0-9]+ submit_wait_us=[0-9]+ hr=0x00000000' }
        @{ Id = 'wprobe.hr'; From = 'probe-umd12'; Kind = 'absent'
          Pattern = 'video worker queue probe queue=\S+ k=[0-9]+ submit_wait_us=[0-9]+ hr=0x(?!00000000)' }
        @{ Id = 'wprobe.{queue}.{k}.us'; ForEach = 'wprobe'; Kind = 'value'; Value = '{us}'; Max = 9999
          Source = 'module testing.md, board step 5: submit_wait_us of the worker queue probe stays below 10,000 us' }
        # 延后段的两种探针行（本切片不改它们的判法，与 testing.md 第 5 步相同）：解码、编码队列各一行 video segment probe，
        # deferred_signal_to_gpu_us 小于 10 ms；各至少一行 order=ok 的 video segment order probe。
        @{ Id = 'sprobe.decode'; From = 'probe-umd12'; Kind = 'match'; Pattern = 'video segment probe queue=video_decode k=[0-9]+ ' }
        @{ Id = 'sprobe.encode'; From = 'probe-umd12'; Kind = 'match'; Pattern = 'video segment probe queue=video_encode k=[0-9]+ ' }
        @{ Id = 'sprobe.{queue}.{k}.us'; ForEach = 'sprobe'; Kind = 'value'; Value = '{us}'; Max = 9999
          Source = 'module testing.md, board step 5: deferred_signal_to_gpu_us of the segment probe stays below 10,000 us' }
        @{ Id = 'order.decode'; From = 'probe-umd12'; Kind = 'match'
          Pattern = 'video segment order probe queue=video_decode companion_k=1 deferred_k=2 p_wait=ok order=ok' }
        @{ Id = 'order.encode'; From = 'probe-umd12'; Kind = 'match'
          Pattern = 'video segment order probe queue=video_encode companion_k=1 deferred_k=2 p_wait=ok order=ok' }
        @{ Id = 'order.bad'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'video segment order probe queue=\S+ .*(p_wait=timeout|order=violated|order=unknown)' }
        @{ Id = 'seg.wait'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'video segment probe: queue \S+: CPU waiting the seg_start' }
        @{ Id = 'group.cpu-wait'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'video group CPU wait failed' }
        # 每条解码、编码队列的建成行里有一行 WORKER_QUEUE 角色：节点 0、单元 0、上下文非空。
        @{ Id = 'role.decode.{q}'; ForEach = 'decq'; From = 'probe-umd12'; Kind = 'match'
          Pattern = 'pfnCreateCommandQueue: queue {q} video group \S+ role WORKER_QUEUE: node 0, unit 0, context 0*[1-9A-Fa-f][0-9A-Fa-f]*, create [0-9]+ ns' }
        @{ Id = 'role.encode.{q}'; ForEach = 'encq'; From = 'probe-umd12'; Kind = 'match'
          Pattern = 'pfnCreateCommandQueue: queue {q} video group \S+ role WORKER_QUEUE: node 0, unit 0, context 0*[1-9A-Fa-f][0-9A-Fa-f]*, create [0-9]+ ns' }
        # 拆除行：每个上下文组一行，伴随队列拆掉、设备没有移除（skip_wait=0）。解码、编码、视频处理三类队列各建一个组，
        # 视频处理的组不建 W 专用队列，所以它的行是 worker_queue=0（一类一条，两个硬件单元都不可用时一条也没有）。
        @{ Id = 'teardown.count'; Kind = 'value'; Value = '{#vgroup}'; Equals = '{#decq}+{#encq}+{#wq0}' }
        @{ Id = 'teardown.wq'; Kind = 'value'; Value = '{#wq1}'; Equals = '{#decq}+{#encq}' }
        @{ Id = 'teardown.no-wq'; Kind = 'value'; Value = '{#wq0}'; Max = '{#procq}' }
        @{ Id = 'teardown.fields'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'video group destroyed: .*(companion=0|skip_wait=1) ' }
        @{ Id = 'teardown.paging'; From = 'probe-umd12'; Kind = 'info'; Pattern = 'video group destroyed: ' }
        @{ Id = 'unreleased'; From = 'probe-umd12'; Kind = 'match'; Pattern = 'pfnDestroyDevice: device \S+ unreleased after teardown: allocations=[0-9]+, contexts=0, sync objects=0,' }
        @{ Id = 'unreleased.none'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'unreleased after teardown: .*(contexts|sync objects)=[1-9]' }
        # W 专用队列与延后段的拒绝、失败行一行都没有。
        @{ Id = 'worker.failed'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'video worker queue[ :].*(failed|refused|cannot )' }
        @{ Id = 'worker.pool-left'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'the command pool \S+ is left' }
        @{ Id = 'group.backend'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'video group backend is missing' }
        # 写表提交之前交分页点的两支拒绝行（testing.md 第 8 步）：出现即说明这次提交没有交分页点。
        @{ Id = 'paging.not-noted'; From = 'probe-umd12'; Kind = 'absent'; Pattern = 'the paging point is not noted and the submit continues' }
        @{ Id = 'info.probe'; From = 'probe-umd12'; Kind = 'info'; Pattern = 'video (worker queue|segment|segment order) probe ' }
      )
    }
    # worker-default：不设诊断开关的同一次运行。W 专用队列随解码、编码队列照常建拆，但工作线程不经它提交探针段：
    # 没有 video worker queue probe 行，也没有延后段的两种探针行。
    # 没有本切片的实测：按同为一次 d3d12probe -vaux 的 VID-ENG-JOB:next-done 的预算（60 s，那一片另取内核日志）估计。
    @{
      Name      = 'worker-default'
      Seconds   = 60
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' }; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc''); ''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264''); ''SWITCH VideoEncodeH264='' + (Read-Sw $c ''VideoEncodeH264'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'h264.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!(absent|1)$)' }
          @{ Id = 'h264e.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeH264=' }
          @{ Id = 'h264e.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeH264=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'plain'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-vaux', '-expect-h264', 'on')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 230 }
      )
      Extract   = @(
        @{ Name = 'decq'; From = 'plain-umd12'; Pattern = 'pfnCreateCommandQueue: queue (?<q>\S+) created: type video_decode,' }
        @{ Name = 'encq'; From = 'plain-umd12'; Pattern = 'pfnCreateCommandQueue: queue (?<q>\S+) created: type video_encode,' }
        @{ Name = 'procq'; From = 'plain-umd12'; Pattern = 'pfnCreateCommandQueue: queue (?<q>\S+) created: type video_process,' }
        @{ Name = 'vgroup'; From = 'plain-umd12'; Pattern = 'video group destroyed: contexts=(?<ctx>\d+) fences=\d+ companion=\d+ worker_queue=\d+ skip_wait=\d+ vm_paging_noted=(?<vmp>\d+)' }
        # 拆除行按 worker_queue 分两种：解码、编码的组有 W 专用队列，视频处理的组没有。两个硬件单元都不可用时后者一条也没有。
        @{ Name = 'wq1'; From = 'plain-umd12'; Pattern = 'video group destroyed: .*worker_queue=1 ' }
        @{ Name = 'wq0'; From = 'plain-umd12'; Pattern = 'video group destroyed: .*worker_queue=0 '; Min = 0 }
      )
      Checks    = @(
        @{ Id = 'vaux'; From = 'plain'; Kind = 'match'; Pattern = '^TEST vaux_queue +PASS' }
        @{ Id = 'result'; From = 'plain'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = 'no-wprobe'; From = 'plain-umd12'; Kind = 'absent'; Pattern = 'video worker queue probe ' }
        @{ Id = 'no-sprobe'; From = 'plain-umd12'; Kind = 'absent'; Pattern = 'video segment (order )?probe queue=' }
        @{ Id = 'role.decode.{q}'; ForEach = 'decq'; From = 'plain-umd12'; Kind = 'match'
          Pattern = 'pfnCreateCommandQueue: queue {q} video group \S+ role WORKER_QUEUE: node 0, unit 0, context 0*[1-9A-Fa-f][0-9A-Fa-f]*, create [0-9]+ ns' }
        @{ Id = 'role.encode.{q}'; ForEach = 'encq'; From = 'plain-umd12'; Kind = 'match'
          Pattern = 'pfnCreateCommandQueue: queue {q} video group \S+ role WORKER_QUEUE: node 0, unit 0, context 0*[1-9A-Fa-f][0-9A-Fa-f]*, create [0-9]+ ns' }
        # 拆除行的判法与 worker-probe 相同：三类队列各一个组，视频处理的组没有 W 专用队列。
        @{ Id = 'teardown.count'; Kind = 'value'; Value = '{#vgroup}'; Equals = '{#decq}+{#encq}+{#wq0}' }
        @{ Id = 'teardown.wq'; Kind = 'value'; Value = '{#wq1}'; Equals = '{#decq}+{#encq}' }
        @{ Id = 'teardown.no-wq'; Kind = 'value'; Value = '{#wq0}'; Max = '{#procq}' }
        @{ Id = 'teardown.fields'; From = 'plain-umd12'; Kind = 'absent'; Pattern = 'video group destroyed: .*(companion=0|skip_wait=1) ' }
        @{ Id = 'teardown.paging'; From = 'plain-umd12'; Kind = 'info'; Pattern = 'video group destroyed: ' }
        @{ Id = 'unreleased'; From = 'plain-umd12'; Kind = 'match'; Pattern = 'pfnDestroyDevice: device \S+ unreleased after teardown: allocations=[0-9]+, contexts=0, sync objects=0,' }
        @{ Id = 'unreleased.none'; From = 'plain-umd12'; Kind = 'absent'; Pattern = 'unreleased after teardown: .*(contexts|sync objects)=[1-9]' }
        @{ Id = 'worker.failed'; From = 'plain-umd12'; Kind = 'absent'; Pattern = 'video worker queue[ :].*(failed|refused|cannot )' }
        @{ Id = 'worker.pool-left'; From = 'plain-umd12'; Kind = 'absent'; Pattern = 'the command pool \S+ is left' }
        @{ Id = 'group.backend'; From = 'plain-umd12'; Kind = 'absent'; Pattern = 'video group backend is missing' }
        @{ Id = 'paging.not-noted'; From = 'plain-umd12'; Kind = 'absent'; Pattern = 'the paging point is not noted and the submit continues' }
      )
    }
  )
}
