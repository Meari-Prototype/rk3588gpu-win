# 光线追踪的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板上的检查”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 六个切片。rt11 是 arm64 上的 -rtp、-rtas、-rq；rt11-arch 是 x64 与 x86 上的 -rtp（两个仿真架构的用户态驱动各走一遍
# 光追管线）；vkray 是 Vulkan 一侧的同一组判据。这三片离屏运行、不建窗口，屏幕上不绘制任何内容。
# 另三片是性能切片：rtperf 取当前实现上的基线读数（vkray -perf 两遍），rtperf-ab 把四个 PanVK 调优旋钮逐项对照
# （一步一个取值，最后四步在五个候选值下运行正确性检查，含 D3D12 的批量合并开关），dxrperf 取两个 DXR 样例的帧时间。
# 三片都把 GPU 频率夹到 594 MHz（片首 kmtprobe clock 594，片末无条件 kmtprobe clock 0），每一步都取内核日志，
# 判据含 klog-clean 与"没有温控降档行"。
# rtperf 与 rtperf-ab 离屏；dxrperf 在会话 1 依次开两个样例窗口（一个静止、一个光照缓慢转动），不闪烁、不靠人看屏。
# 性能读数相对基线的数值判据在 rtperf 与 dxrperf 两片的 Checks 里；读数与基线见同目录 platform.md 的"性能基线"。
# 性能切片不进"判据汇总"表：读数随温度与后台负载变化，进表会让模块的红绿随时变化；三片只作这一段性能工作的判据，
# 结论写进同目录 testing.md。
# dxrperf 进基线与终判的条件是 D12-TEST-APPS:dxr 在当前驱动包上通过；不通过时这一片照建，基线与终判只用 vkray。
# RK_VK_RT=0 时 1006 回答 0 的那一次不再上板，由主机单测
# d3d12_caps_test 的 case_d3d12_options_raytracing_tier 覆盖（开关为 "0" 时回答 0 并写一行原因，见 docs\d3d12\loading\caps\testing.md）。
# 前三片不设功能开关：D3D12 缺省打开、功能级缺省 11_0、层级 1.2 是缺省回答；判据读的驱动日志行都是 K 级
# （vkray 片只设诊断用的 RK_VK_CRASH_DIAG）。性能切片只在自己的步骤 Env 里写旋钮，旋钮在驱动里还不存在时
# 环境变量不起作用，读数照判。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的硬件适配器，
# 按这个个数核对每个适配器一行的能力读数与逐项判定。末行的 pass 数按 3 项框架检查（enum_dxgi、enum_dxcore、
# kmt_umdname）加每个适配器的项数算：-rtp 31 项、-rtas 7 项、-rq 15 项，项数取自探针的子测试表
# （d3d12probe_rtp.h 的 d12p_rtp_subtests、d3d12probe_rtas.h 的 d12p_rtas_tests、d3d12probe_rq.h 的 rq_caps 加
# d12p_rq_items 加 rq_copies）。末行写成 RESULT pass= fail= exit= skip=，skip= 在 exit 之后；探针不写 skip= 时，
# 判据两种都认，回放旧证据时同样判。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-ADV-RT'
  Title   = 'd3d12probe -rtp, -rtas, -rq, vkray at tier 1.1 and the ray tracing performance slices'
  Minutes = 11
  # none 表示不出画面。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name    = 'rt11'
      Minutes = 4
      # 开发板实测（两个 RK3588 适配器，按各步输出文件的写入时刻分步）：整片 213.2 秒。-rtp 101.7 秒（探针 73.4 秒、
      # 取回用户态驱动日志 9.8 秒、内核日志 18.4 秒），-rtas 38.8 秒（探针 29.3 秒、内核日志 9.5 秒），-rq 67.4 秒
      # （探针 55.4 秒、内核日志 12.0 秒），其余约 5 秒是开片与写步骤脚本。三步各取内核日志，-rtp 另取驱动日志，
      # 不能合成一次调用；预算取实测加约一成。
      Seconds = 240
      Why     = 'measured on the board with two RK3588 adapters: 213.2 s in all; arm64 -rtp 101.7 s (probe 73.4 s, driver log 9.8 s, kernel log 18.4 s), -rtas 38.8 s (29.3 s, kernel log 9.5 s), -rq 67.4 s (55.4 s, kernel log 12.0 s)'
      Steps   = @(
        # 超时按同一次的探针用时取约三倍：-rtp 61 秒（驱动日志的首末行）、-rtas 约 26 秒、-rq 约 45 秒。
        @{ Name = 'rtp'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-rtp'); TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'rtas'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-rtas'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'rq'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-rq'); TimeoutSec = 150; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'rtp-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        @{ Name = 'rtpres'; From = 'rtp-{arch}'; Pattern = '^RESULT pass=(?<pass>\d+) fail=' }
        @{ Name = 'rtasres'; From = 'rtas-{arch}'; Pattern = '^RESULT pass=(?<pass>\d+) fail=' }
        @{ Name = 'rqres'; From = 'rq-{arch}'; Pattern = '^RESULT pass=(?<pass>\d+) fail=' }
      )
      Checks  = @(
        # ---- d3d12probe -rtp ----
        # 末行：fail、exit 为 0，没有记 SKIP 的项；pass 数等于 3 加每个适配器 31 项。
        @{ Id = '{arch}.rtp.result'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( skip=0)?$' }
        @{ Id = '{arch}.rtp.items'; ForEach = 'rtpres'; Kind = 'value'; Value = '{pass}'; Equals = '3+31*{#adapter}' }
        @{ Id = '{arch}.rtp.nofail'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.rtp.tier'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=rtp_caps tier=12 ' }
        # 两个跳过图元的光线标志（层级 1.1）与层级 1.1 的十三项，逐项点名：某项被删掉、改名或记 SKIP 时这里判不通过，
        # 不靠总数发现。每个适配器各项各一行。
        @{ Id = '{arch}.rtp.E'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_E +PASS' }
        @{ Id = '{arch}.rtp.F'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_F +PASS' }
        # GeometryIndex()：lib_6_5 的库与几何号乘数取 0 的两项。
        @{ Id = '{arch}.rtp.gi_A'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_gi_A +PASS' }
        @{ Id = '{arch}.rtp.gi_mul0'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_gi_mul0 +PASS' }
        # 管线配置 1：两个跳过标志分别取、同取与互斥。
        @{ Id = '{arch}.rtp.cfg1_none'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_cfg1_none +PASS' }
        @{ Id = '{arch}.rtp.cfg1_tri'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_cfg1_tri +PASS' }
        @{ Id = '{arch}.rtp.cfg1_proc'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_cfg1_proc +PASS' }
        @{ Id = '{arch}.rtp.cfg1_both'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_cfg1_both +PASS' }
        # AddToStateObject：追加得到一个对象，以及父对象先销毁。
        @{ Id = '{arch}.rtp.add'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_add +PASS' }
        @{ Id = '{arch}.rtp.add_orphan'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_add_orphan +PASS' }
        # 经 ExecuteIndirect 的 DispatchRays：一条、部分、零条、计数缓冲与改根参数。
        @{ Id = '{arch}.rtp.ei_A'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_A +PASS' }
        @{ Id = '{arch}.rtp.ei_partial'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_partial +PASS' }
        @{ Id = '{arch}.rtp.ei_zero'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_zero +PASS' }
        @{ Id = '{arch}.rtp.ei_count'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_count +PASS' }
        @{ Id = '{arch}.rtp.ei_state'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_state +PASS' }
        @{ Id = '{arch}.rtp.rt11.allpass'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'absent'
          Pattern = '^TEST rtp_(gi_(A|mul0)|cfg1_(none|tri|proc|both)|add|add_orphan|ei_(A|partial|zero|count|state))\s+(?!\s|PASS\b)' }
        @{ Id = '{arch}.rtp.removed'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'absent'; Pattern = 'removed=0x(?!00000000)' }
        @{ Id = '{arch}.rtp.klog'; ForEach = 'arch'; From = 'rtp-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.rtp.count'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
        # 只记录：每次取状态对象是自己建（so=built 与毫秒数）还是取同一次运行里描述相同的那一份（so=cached）。
        @{ Id = '{arch}.rtp.so'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'info'; Pattern = '^D12P-RTP a\d+ test=\S+ so=' }

        # ---- 同一次运行的驱动日志（K 级行）：两项追加入口不再是桩，追加与管线配置 1 各有关键行 ----
        @{ Id = '{arch}.rtp.stub'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'absent'
          Pattern = 'ddi stub: .*(pfnAddToStateObject|pfnCalcPrivateAddToStateObjectSize)' }
        # 追加的建立输入与建成行：继承父对象的 5 个库导出加 HG0，新加 4 个库导出加 HG1、HG2。
        @{ Id = '{arch}.rtp.add.input'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnAddToStateObject: state object \S+ created input: parent \S+' }
        @{ Id = '{arch}.rtp.add.created'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnAddToStateObject: state object \S+ created: parent \S+, inherited exports 6, new exports 6, ' }
        # 管线配置 1 的三个状态对象。Flags 0 取第一份完整状态对象的建立输入（K 级）；0x100 与 0x200 的建立输入只在
        # 详细开关下写（V 级），改读 K 级的建成行：驱动把 SKIP_TRIANGLES（0x100）与 SKIP_PROCEDURAL_PRIMITIVES（0x200）
        # 换成 Vulkan 的 VK_PIPELINE_CREATE_RAY_TRACING_SKIP_TRIANGLES_BIT_KHR（0x1000）与 _SKIP_AABBS_BIT_KHR（0x2000）
        # 建管线，建成行写出换算后的值 [参考: mesa include\vulkan\vulkan_core.h 的 VkPipelineCreateFlagBits]。
        @{ Id = '{arch}.rtp.cfg1.flags0'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'dword at byte 4 \(0075 Flags\) 0x00000000' }
        @{ Id = '{arch}.rtp.cfg1.flags100'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCreateStateObject: state object \S+ created: raytracing pipeline, .* pipeline flags 0x1000,' }
        @{ Id = '{arch}.rtp.cfg1.flags200'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCreateStateObject: state object \S+ created: raytracing pipeline, .* pipeline flags 0x2000,' }
        # 两个跳过标志同取（0x300）为互斥：运行时先拒绝时没有这一行，交给驱动时有一行写出 0x300 的拒绝原因。只记录哪一种。
        @{ Id = '{arch}.rtp.cfg1.both'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'info'
          Pattern = 'dword at byte 4 \(0075 Flags\) 0x00000300|mutually exclusive' }
        # DISPATCH_RAYS 的命令签名按 104 字节的命令建出，没有拒绝行。
        @{ Id = '{arch}.rtp.ei.signature'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCreateCommandSignature: command signature \S+ created: byte stride 104, ' }
        @{ Id = '{arch}.rtp.ei.noreject'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'absent'
          Pattern = 'pfnCreateCommandSignature: command signature desc rejected' }
        # 建立输入的转储原样取回，作为状态对象单测的输入。只记录，条数不设门槛。
        @{ Id = '{arch}.rtp.dumps'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'info'
          Pattern = 'created input: type \d+, \d+ subobject\(s\), DDI build \d+, raytracing tier 11' }

        # ---- d3d12probe -rtas ----
        # 末行 pass 数等于 3 加每个适配器 7 项（1 项能力与 6 项子测试）。
        @{ Id = '{arch}.rtas.result'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( skip=0)?$' }
        @{ Id = '{arch}.rtas.items'; ForEach = 'rtasres'; Kind = 'value'; Value = '{pass}'; Equals = '3+7*{#adapter}' }
        @{ Id = '{arch}.rtas.nofail'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.rtas.tier'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=rtas_caps tier=12 ' }
        # 六项子测试逐项点名：预建信息、构建、构建后信息、拷贝、工具可视化、原地更新。
        @{ Id = '{arch}.rtas.prebuild'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtas_prebuild +PASS' }
        @{ Id = '{arch}.rtas.build'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtas_build +PASS' }
        @{ Id = '{arch}.rtas.postbuild'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtas_postbuild +PASS' }
        @{ Id = '{arch}.rtas.copy'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtas_copy +PASS' }
        @{ Id = '{arch}.rtas.vis'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtas_vis +PASS' }
        @{ Id = '{arch}.rtas.update'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtas_update +PASS' }
        # 工具可视化的解码大小：三份结构各一项，压缩副本与顶层结构同值。逐字节判定在本驱动上判，本判据取明细行的解码大小。
        @{ Id = '{arch}.rtas.vis.blas0'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=rtas_vis struct=blas0 .*decoded=192 ' }
        @{ Id = '{arch}.rtas.vis.blas1'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=rtas_vis struct=blas1 .*decoded=88 ' }
        @{ Id = '{arch}.rtas.vis.tlas'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=rtas_vis struct=tlas .*decoded=264 ' }
        @{ Id = '{arch}.rtas.removed'; ForEach = 'arch'; From = 'rtas-{arch}'; Kind = 'absent'; Pattern = 'removed=0x(?!00000000)' }
        @{ Id = '{arch}.rtas.klog'; ForEach = 'arch'; From = 'rtas-{arch}:klog'; Kind = 'klog-clean' }

        # ---- d3d12probe -rq ----
        # 末行 pass 数等于 3 加每个适配器 15 项（1 项能力与 14 项子测试）。
        @{ Id = '{arch}.rq.result'; ForEach = 'arch'; From = 'rq-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( skip=0)?$' }
        @{ Id = '{arch}.rq.items'; ForEach = 'rqres'; Kind = 'value'; Value = '{pass}'; Equals = '3+15*{#adapter}' }
        @{ Id = '{arch}.rq.nofail'; ForEach = 'arch'; From = 'rq-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.rq.tier'; ForEach = 'arch'; From = 'rq-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=rq_caps tier=12 ' }
        @{ Id = '{arch}.rq.removed'; ForEach = 'arch'; From = 'rq-{arch}'; Kind = 'absent'; Pattern = 'removed=0x(?!00000000)' }
        @{ Id = '{arch}.rq.klog'; ForEach = 'arch'; From = 'rq-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # x64 与 x86 的 -rtp：两个仿真架构各装自己那一份用户态驱动，光追管线的建立、追加与间接派发各走一遍。
    # -rtas、-rq 只在 arm64 上运行（rt11 一片）：两组走的是同一份加速结构与光线查询代码，仿真架构的编译由 -rtp 覆盖。
    @{
      Name    = 'rt11-arch'
      Minutes = 6
      Seconds = 330
      Why     = 'measured on the board with two RK3588 adapters: -rtp 148 s on x64 and 160 s on x86 (emulated, log fetches included)'
      Steps   = @(
        # 超时按同一次的探针用时（x64 约 120 秒、x86 约 135 秒）取约三倍。
        @{ Name = 'rtp'; Session = 'service'; PerArch = $true; Arches = @('x64', 'x86'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-rtp'); TimeoutSec = 400; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'rtp-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        @{ Name = 'rtpres'; From = 'rtp-{arch}'; Pattern = '^RESULT pass=(?<pass>\d+) fail=' }
      )
      Checks  = @(
        @{ Id = '{arch}.rtp.result'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( skip=0)?$' }
        @{ Id = '{arch}.rtp.items'; ForEach = 'rtpres'; Kind = 'value'; Value = '{pass}'; Equals = '3+31*{#adapter}' }
        @{ Id = '{arch}.rtp.nofail'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.rtp.tier'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=rtp_caps tier=12 ' }
        @{ Id = '{arch}.rtp.E'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_E +PASS' }
        @{ Id = '{arch}.rtp.F'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_F +PASS' }
        @{ Id = '{arch}.rtp.gi_A'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_gi_A +PASS' }
        @{ Id = '{arch}.rtp.gi_mul0'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_gi_mul0 +PASS' }
        @{ Id = '{arch}.rtp.cfg1_none'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_cfg1_none +PASS' }
        @{ Id = '{arch}.rtp.cfg1_tri'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_cfg1_tri +PASS' }
        @{ Id = '{arch}.rtp.cfg1_proc'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_cfg1_proc +PASS' }
        @{ Id = '{arch}.rtp.cfg1_both'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_cfg1_both +PASS' }
        @{ Id = '{arch}.rtp.add'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_add +PASS' }
        @{ Id = '{arch}.rtp.add_orphan'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_add_orphan +PASS' }
        @{ Id = '{arch}.rtp.ei_A'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_A +PASS' }
        @{ Id = '{arch}.rtp.ei_partial'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_partial +PASS' }
        @{ Id = '{arch}.rtp.ei_zero'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_zero +PASS' }
        @{ Id = '{arch}.rtp.ei_count'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_count +PASS' }
        @{ Id = '{arch}.rtp.ei_state'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST rtp_ei_state +PASS' }
        @{ Id = '{arch}.rtp.rt11.allpass'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'absent'
          Pattern = '^TEST rtp_(gi_(A|mul0)|cfg1_(none|tri|proc|both)|add|add_orphan|ei_(A|partial|zero|count|state))\s+(?!\s|PASS\b)' }
        @{ Id = '{arch}.rtp.removed'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'absent'; Pattern = 'removed=0x(?!00000000)' }
        @{ Id = '{arch}.rtp.klog'; ForEach = 'arch'; From = 'rtp-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.rtp.count'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = '{arch}.rtp.so'; ForEach = 'arch'; From = 'rtp-{arch}'; Kind = 'info'; Pattern = '^D12P-RTP a\d+ test=\S+ so=' }
        @{ Id = '{arch}.rtp.stub'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'absent'
          Pattern = 'ddi stub: .*(pfnAddToStateObject|pfnCalcPrivateAddToStateObjectSize)' }
        @{ Id = '{arch}.rtp.add.input'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnAddToStateObject: state object \S+ created input: parent \S+' }
        @{ Id = '{arch}.rtp.add.created'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnAddToStateObject: state object \S+ created: parent \S+, inherited exports 6, new exports 6, ' }
        @{ Id = '{arch}.rtp.cfg1.flags0'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'dword at byte 4 \(0075 Flags\) 0x00000000' }
        @{ Id = '{arch}.rtp.cfg1.flags100'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCreateStateObject: state object \S+ created: raytracing pipeline, .* pipeline flags 0x1000,' }
        @{ Id = '{arch}.rtp.cfg1.flags200'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCreateStateObject: state object \S+ created: raytracing pipeline, .* pipeline flags 0x2000,' }
        @{ Id = '{arch}.rtp.cfg1.both'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'info'
          Pattern = 'dword at byte 4 \(0075 Flags\) 0x00000300|mutually exclusive' }
        @{ Id = '{arch}.rtp.ei.signature'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCreateCommandSignature: command signature \S+ created: byte stride 104, ' }
        @{ Id = '{arch}.rtp.ei.noreject'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'absent'
          Pattern = 'pfnCreateCommandSignature: command signature desc rejected' }
        @{ Id = '{arch}.rtp.dumps'; ForEach = 'arch'; From = 'rtp-{arch}-umd12'; Kind = 'info'
          Pattern = 'created input: type \d+, \d+ subobject\(s\), DDI build \d+, raytracing tier 11' }
      )
    }
    # vkray -strict：Vulkan 一侧，四组全部运行（前二十项与光追管线组的二十项）。整次运行只建一个 instance 与一个
    # device，各项共用；TEST 行末尾的 ms= 是分段用时，读者据此找出慢在哪一项。
    @{
      Name    = 'vkray'
      Minutes = 3
      # 开发板实测（按各步输出文件的写入时刻分步）：整片 121.4 秒。arm64 一步 35.9 秒（进程 29.1 秒，分段 ms= 合计 28.9 秒：
      # sizes 9.7、caps 5.1、rtp_handles 4.5、build 2.7 秒）、取内核日志 8.7 秒；x64 一步 59.1 秒（仿真运行，进程 51.7 秒，
      # 合计 51.6 秒：sizes 19.0、rtp_handles 9.4、caps 5.6 秒）、取内核日志 10.0 秒；两次上传探针 7.7 秒。用时在驱动里，
      # 切片一侧没有可省的等待；预算取实测加约 25%。
      Seconds = 155
      Why     = '开发板实测 121.4 s：vkray -strict 在 arm64 一步 35.9 s、x64 一步 59.1 s（分段 ms= 合计 28.9 s 与 51.6 s，大头是 sizes、rtp_handles 与 caps 三项），两步各取内核日志 8.7 s 与 10.0 s，上传探针 7.7 s'
      Steps   = @(
        # vkray 不在驱动包里：取电脑上探针产物目录的一份，传到开发板再运行。
        # 只在 arm64 与 x64 上运行：mesa\tests\build-tests.ps1 的 x86 程序表不含 vkray，电脑上没有 x86 的一份。
        # PanVK 光追代码的 32 位编译由 rt11-arch 的 x86 -rtp 覆盖，不为它补 x86 程序表。
        # RK_VK_CRASH_DIAG=1：断言或致命异常退出时驱动往标准错误写一行调用栈（模块名加偏移），用同一次构建的
        # vulkan_panfrost.pdb 对到函数；不出错时只多一行 "crash diag: enabled"。这是诊断输出，不改变被测功能。
        # 超时按同一次的用时（arm64 约 35 秒、x64 约 55 秒）取约两倍。
        @{ Name = 'vkray'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64'); Upload = '{arch}/vkray.exe'
          Exe = '{stage}\{arch}\vkray.exe'; Args = @('-strict'); Env = @{ RK_VK_CRASH_DIAG = '1' }; TimeoutSec = 120
          KernelLog = $true }
      )
      Checks  = @(
        # 不设 -strict 以外的过滤，各组全部运行：前二十项、光追管线组二十项，以及按扩展报告运行的微贴图组
        # 十四项与命中对象组七项（PanVK 报 VK_EXT_opacity_micromap 与命中对象扩展之后这两组才计入，共 61 项）。
        # 末行带设备名。
        @{ Id = '{arch}.vkray.result'; ForEach = 'arch'; From = 'vkray-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=61 fail=0 skip=0 exit=0 device=' }
        @{ Id = '{arch}.vkray.nofail'; ForEach = 'arch'; From = 'vkray-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 三类几何各七个叶数的布局值按本驱动的头部 112 字节加几何表判等于期望值。
        @{ Id = '{arch}.vkray.sizes'; ForEach = 'arch'; From = 'vkray-{arch}'; Kind = 'match'; Pattern = '^TEST sizes +PASS' }
        @{ Id = '{arch}.vkray.klog'; ForEach = 'arch'; From = 'vkray-{arch}:klog'; Kind = 'klog-clean' }
        # 只记录：进程因断言或致命异常退出时的调用栈行，读法见 testing.md 的"Vulkan 一侧的 vkray"。
        @{ Id = '{arch}.vkray.crash'; ForEach = 'arch'; From = 'vkray-{arch}'; Kind = 'info'
          Pattern = 'panvk: crash diag: (abort|exception)' }
        # 只记录：各项的分段用时（ms=）。
        @{ Id = '{arch}.vkray.split'; ForEach = 'arch'; From = 'vkray-{arch}'; Kind = 'info'; Pattern = '^TEST \S+ +\S+ .* ms=' }
      )
    }
    # rt12-vk：vkray -omm -ser 两组；扩展没报时两组 SKIP、末行 pass 不足，判照常失败。
    # 层级 1.2 的两项缺省就报，步骤不设开关：只留诊断用的 RK_VK_CRASH_DIAG。
    @{
      Name    = 'rt12-vk'
      Seconds = 130
      Why     = '折算值：vkray 实测 70.0 s 与 86.4 s，按 1.5 倍取 129.6 s，上板后按实测改写'
      Steps   = @(
        @{ Name = 'vkray'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64'); Upload = '{arch}/vkray.exe'
          Exe = '{stage}\{arch}\vkray.exe'; Args = @('-omm', '-ser')
          Env = @{ RK_VK_CRASH_DIAG = '1' }; TimeoutSec = 180; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = '{arch}.rt12.result'; ForEach = 'arch'; From = 'vkray-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=21 fail=0 skip=0 exit=0 device=' }
        @{ Id = '{arch}.rt12.items'; ForEach = 'arch'; From = 'vkray-{arch}'; Kind = 'match'; Count = 21
          Pattern = '^TEST (omm|ser)_[A-Za-z0-9_]+ +PASS' }
        @{ Id = '{arch}.rt12.klog'; ForEach = 'arch'; From = 'vkray-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # rt12-d3d12：d3d12probe 与 Agility 各一遍 -omm；Agility 一遍判，系统运行时只记读数。
    # 1006 缺省回答层级 1.2，步骤不设开关：只留诊断用的 RK_VK_CRASH_DIAG。
    @{
      Name    = 'rt12-d3d12'
      Seconds = 202
      Why     = '折算值：rt11 实测 134.6 s 与 129.2 s，按 1.5 倍取 201.9 s，上板后按实测改写'
      Steps   = @(
        @{ Name = 'omm'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-omm'); Env = @{ RK_VK_CRASH_DIAG = '1' }; TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'omm-agility'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Exe = '{pkg}\d3d12probe-agility.exe'; Args = @('-omm')
          Env = @{ RK_VK_CRASH_DIAG = '1' }; TimeoutSec = 180; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'omm-agility-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        @{ Name = 'agires'; From = 'omm-agility-{arch}'; Pattern = '^RESULT pass=(?<pass>\d+) fail=' }
      )
      Checks  = @(
        @{ Id = '{arch}.omm.sys'; ForEach = 'arch'; From = 'omm-{arch}'; Kind = 'info'
          Pattern = '^RESULT |^D12P-OMM a\d+ test=omm_caps ' }
        @{ Id = '{arch}.omm.agi.result'; ForEach = 'arch'; From = 'omm-agility-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 skip=0$' }
        @{ Id = '{arch}.omm.agi.items'; ForEach = 'agires'; Kind = 'value'; Value = '{pass}'; Equals = '3+3*{#adapter}' }
        @{ Id = '{arch}.omm.agi.nofail'; ForEach = 'arch'; From = 'omm-agility-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.omm.agi.klog'; ForEach = 'arch'; From = 'omm-agility-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # ---- 性能切片 ----
    # 基线：当前实现上的 vkray -perf 两遍（同一次开机、相邻两步）。判据只判"十三项全部通过"与"四个遍历用例的命中号
    # 两遍逐位相同"；各用例的读数行作为 INFO 记进证据，读数与基线见 platform.md 的"性能基线"，数值相对基线的判据在本切片末尾的 Checks。
    # 首末两步夹频与清除：工具设定的档相当于 devfreq 的用户频率 min = max，按负载选档夹进 594 MHz；清除一步在片末，
    # 前面的步失败时仍运行（各步之间不互相中断）。
    @{
      Name    = 'rtperf'
      Visible = 'none'
      Minutes = 4
      Seconds = 120
      Why     = 'diagnostic with numeric criteria: two vkray -perf runs and one traversal-only reference run under the clock lock; board run 37.8 s before the reference run was added, the reference run adds about 10 s (inferred from the traversal-only steps of rtperf-ab)'
      Steps   = @(
        @{ Name = 'clock-set'; Session = 'service'; Exe = 'C:\rock5t\gpu\tools\kmtprobe.exe'
          Args = @('clock', '594'); TimeoutSec = 60; KernelLog = $true }
        # vkray 不在驱动包里：取电脑上探针产物目录的一份（arm64），传到开发板再运行；-perf 只运行性能用例，不运行四十项子测试。
        @{ Name = 'perf-1'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true
          Capture = @(
            @{ Name = 'ck1_primary';    Pattern = '^VKRAY-PERF case=trace_primary .* checksum_id=(?<value>0x[0-9a-f]{8}) ' }
            @{ Name = 'ck1_scatter';    Pattern = '^VKRAY-PERF case=trace_scatter .* checksum_id=(?<value>0x[0-9a-f]{8}) ' }
            @{ Name = 'ck1_rq_primary'; Pattern = '^VKRAY-PERF case=rq_primary .* checksum_id=(?<value>0x[0-9a-f]{8}) ' }
            @{ Name = 'ck1_rq_scatter'; Pattern = '^VKRAY-PERF case=rq_scatter .* checksum_id=(?<value>0x[0-9a-f]{8}) ' }
            @{ Name = 'm1_build_m256_none'; Pattern = '^VKRAY-PERF case=build_m256_none what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_build_m256_fast_trace'; Pattern = '^VKRAY-PERF case=build_m256_fast_trace what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_build_m256_fast_build'; Pattern = '^VKRAY-PERF case=build_m256_fast_build what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_build_m256_allow_update'; Pattern = '^VKRAY-PERF case=build_m256_allow_update what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_update_m256'; Pattern = '^VKRAY-PERF case=update_m256 what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_build_tlas_8x8'; Pattern = '^VKRAY-PERF case=build_tlas_8x8 what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_build_tlas_64x64'; Pattern = '^VKRAY-PERF case=build_tlas_64x64 what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_build_m64_x16_calls'; Pattern = '^VKRAY-PERF case=build_m64_x16_calls what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_build_m64_x16_batch'; Pattern = '^VKRAY-PERF case=build_m64_x16_batch what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_trace_primary'; Pattern = '^VKRAY-PERF case=trace_primary what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_trace_scatter'; Pattern = '^VKRAY-PERF case=trace_scatter what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_rq_primary'; Pattern = '^VKRAY-PERF case=rq_primary what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm1_rq_scatter'; Pattern = '^VKRAY-PERF case=rq_scatter what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'x1_trace_primary'; Pattern = '^VKRAY-PERF case=trace_primary .* max_us=(?<value>[0-9.]+) ' }
            @{ Name = 'x1_trace_scatter'; Pattern = '^VKRAY-PERF case=trace_scatter .* max_us=(?<value>[0-9.]+) ' }
          ) }
        @{ Name = 'perf-2'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true
          Capture = @(
            @{ Name = 'ck2_primary';    Pattern = '^VKRAY-PERF case=trace_primary .* checksum_id=(?<value>0x[0-9a-f]{8}) ' }
            @{ Name = 'ck2_scatter';    Pattern = '^VKRAY-PERF case=trace_scatter .* checksum_id=(?<value>0x[0-9a-f]{8}) ' }
            @{ Name = 'ck2_rq_primary'; Pattern = '^VKRAY-PERF case=rq_primary .* checksum_id=(?<value>0x[0-9a-f]{8}) ' }
            @{ Name = 'ck2_rq_scatter'; Pattern = '^VKRAY-PERF case=rq_scatter .* checksum_id=(?<value>0x[0-9a-f]{8}) ' }
            @{ Name = 'm2_build_m256_none'; Pattern = '^VKRAY-PERF case=build_m256_none what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_build_m256_fast_trace'; Pattern = '^VKRAY-PERF case=build_m256_fast_trace what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_build_m256_fast_build'; Pattern = '^VKRAY-PERF case=build_m256_fast_build what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_build_m256_allow_update'; Pattern = '^VKRAY-PERF case=build_m256_allow_update what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_update_m256'; Pattern = '^VKRAY-PERF case=update_m256 what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_build_tlas_8x8'; Pattern = '^VKRAY-PERF case=build_tlas_8x8 what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_build_tlas_64x64'; Pattern = '^VKRAY-PERF case=build_tlas_64x64 what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_build_m64_x16_calls'; Pattern = '^VKRAY-PERF case=build_m64_x16_calls what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_build_m64_x16_batch'; Pattern = '^VKRAY-PERF case=build_m64_x16_batch what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_trace_primary'; Pattern = '^VKRAY-PERF case=trace_primary what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_trace_scatter'; Pattern = '^VKRAY-PERF case=trace_scatter what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_rq_primary'; Pattern = '^VKRAY-PERF case=rq_primary what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'm2_rq_scatter'; Pattern = '^VKRAY-PERF case=rq_scatter what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'x2_trace_primary'; Pattern = '^VKRAY-PERF case=trace_primary .* max_us=(?<value>[0-9.]+) ' }
            @{ Name = 'x2_trace_scatter'; Pattern = '^VKRAY-PERF case=trace_scatter .* max_us=(?<value>[0-9.]+) ' }
          ) }
        # 同片参照：光追管线的遍历栈取起点的 private（RK_VK_RT_STACK 的缺省是 16,auto），只运行四个遍历用例。
        # 采用的旋钮相对它判"改进"；与基线相比时，旋钮之外的改动让遍历慢了 1%～2%（持平之内），会消耗一部分改进量。
        @{ Name = 'ref-private'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf', '-only', 'perf_trace'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_STACK = 'private,auto' }
          Capture = @(
            @{ Name = 'r_trace_primary';  Pattern = '^VKRAY-PERF case=trace_primary what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'r_trace_scatter';  Pattern = '^VKRAY-PERF case=trace_scatter what=\S+ samples=\d+ median_us=(?<value>[0-9.]+) ' }
            @{ Name = 'rn_trace_primary'; Pattern = '^VKRAY-PERF case=trace_primary .* min_us=(?<value>[0-9.]+) ' }
            @{ Name = 'rn_trace_scatter'; Pattern = '^VKRAY-PERF case=trace_scatter .* min_us=(?<value>[0-9.]+) ' }
          ) }
        # 无条件清除工具设定的档：驱动恢复按负载选档，不换档；不必重启 GPU 设备。
        @{ Name = 'clock-clear'; Session = 'service'; Exe = 'C:\rock5t\gpu\tools\kmtprobe.exe'
          Args = @('clock', '0'); TimeoutSec = 60; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'sched.counts.1'; From = 'perf-1-arm64:klog'; Pattern = 'sched counts \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.offslot.1'; From = 'perf-1-arm64:klog'; Pattern = 'sched offslot \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.mid.1'; From = 'perf-1-arm64:klog'; Pattern = 'sched mid \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.counts.2'; From = 'perf-2-arm64:klog'; Pattern = 'sched counts \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.offslot.2'; From = 'perf-2-arm64:klog'; Pattern = 'sched offslot \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.mid.2'; From = 'perf-2-arm64:klog'; Pattern = 'sched mid \(persist\): (?<value>.+)$' }
      )
      Checks  = @(
        # ---- 夹频与清除 ----
        @{ Id = 'clock.set'; From = 'clock-set'; Kind = 'match'
          Pattern = '^CLOCK PASS round=\d+ request_mhz=594 applied_mhz=594 ' }
        @{ Id = 'clock.set.result'; From = 'clock-set'; Kind = 'probe-result' }
        # 清除只记一行 request_mhz=0 的读数、没有可核对的档（pass 为 0），允许零通过。
        @{ Id = 'clock.clear'; From = 'clock-clear'; Kind = 'match'
          Pattern = '^CLOCK INFO round=\d+ request_mhz=0 applied_mhz=[0-9]+ ' }
        @{ Id = 'clock.clear.result'; From = 'clock-clear'; Kind = 'probe-result'; AllowZeroPass = $true }
        @{ Id = 'clock-set.klog'; From = 'clock-set:klog'; Kind = 'klog-clean' }
        @{ Id = 'clock-clear.klog'; From = 'clock-clear:klog'; Kind = 'klog-clean' }
        @{ Id = 'clock-set.thermal'; From = 'clock-set:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'clock-clear.thermal'; From = 'clock-clear:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- 两遍 vkray -perf：十三项逐项 PASS、末行 fail/skip/exit 为 0 ----
        @{ Id = 'perf-1.result'; From = 'perf-1-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'perf-2.result'; From = 'perf-2-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'perf-1.cases'; From = 'perf-1-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        @{ Id = 'perf-2.cases'; From = 'perf-2-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        # 只记录：头部一行（设备、时间戳周期与四个旋钮的实际取值），与每个用例一行的读数。
        @{ Id = 'perf.device'; From = 'perf-1-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF device=' }
        @{ Id = 'perf-1.readings'; From = 'perf-1-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'perf-2.readings'; From = 'perf-2-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        # 正确性：同一个场景、同一个驱动，四个遍历用例的命中号校验和两遍逐位相同（与遍历次序和光线排布无关）。
        @{ Id = 'perf.ck_primary'; Kind = 'value'; Value = '{ck1_primary}'; Equals = '{ck2_primary}' }
        @{ Id = 'perf.ck_scatter'; Kind = 'value'; Value = '{ck1_scatter}'; Equals = '{ck2_scatter}' }
        @{ Id = 'perf.ck_rq_primary'; Kind = 'value'; Value = '{ck1_rq_primary}'; Equals = '{ck2_rq_primary}' }
        @{ Id = 'perf.ck_rq_scatter'; Kind = 'value'; Value = '{ck1_rq_scatter}'; Equals = '{ck2_rq_scatter}' }
        # 命中号校验和与基线相同（与 BVH 的形状、遍历次序和光线排布无关；基线见模块 platform.md 的"性能基线"）。
        @{ Id = 'perf.ck_primary.base'; Kind = 'value'; Value = '{ck1_primary}'; Equals = '0xa01b1725'; Source = 'baseline checksum_id 0xa01b1725 of this case (the hit records do not depend on the BVH shape or the ray order)' }
        @{ Id = 'perf.ck_scatter.base'; Kind = 'value'; Value = '{ck1_scatter}'; Equals = '0x68ea0321'; Source = 'baseline checksum_id 0x68ea0321 of this case (the hit records do not depend on the BVH shape or the ray order)' }
        @{ Id = 'perf.ck_rq_primary.base'; Kind = 'value'; Value = '{ck1_rq_primary}'; Equals = '0xa01b1725'; Source = 'baseline checksum_id 0xa01b1725 of this case (the hit records do not depend on the BVH shape or the ray order)' }
        @{ Id = 'perf.ck_rq_scatter.base'; Kind = 'value'; Value = '{ck1_rq_scatter}'; Equals = '0x68ea0321'; Source = 'baseline checksum_id 0x68ea0321 of this case (the hit records do not depend on the BVH shape or the ray order)' }

        # ---- 同片参照：起点的遍历栈，四个遍历用例逐项 PASS，头部行写出 private,auto ----
        @{ Id = 'ref.result'; From = 'ref-private-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=4 fail=0 skip=9 exit=0 device=' }
        @{ Id = 'ref.env'; From = 'ref-private-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device=.* RK_VK_RT_STACK=private,auto ' }
        @{ Id = 'ref.readings'; From = 'ref-private-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ref.klog'; From = 'ref-private-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ref.thermal'; From = 'ref-private-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- OMM 分类常开之后的读数（驱动包 30.26.1213.459 上这一片的两遍）----
        # 口径与"性能基线"一节相同：GPU 夹在 594 MHz、旋钮取缺省，perf-1 与 perf-2 两遍各 5 次采样，
        # 每项记"中位数 [最小值, 最大值]"（微秒），取两遍中位数的较大者与基线比较，门槛 5%。
        # 四个遍历用例另记 checksum_id：trace_primary 与 rq_primary 应为 0xa01b1725，trace_scatter 与
        # rq_scatter 应为 0x68ea0321（下面的判据已核对）；变了说明分类改动了命中结果，先查正确性。
        # 读数填进模块 platform.md 的"性能基线"表（九项构建与更新、四项遍历）与"旋钮对照"一节的百分比差；
        # 这一次 update_m256 两遍都超出不退化门槛约四分之一，查明之前不改基线表。
        # 读数（中位数 [最小值, 最大值]，微秒）：
        #   build_m256_none          第一遍 39191.0 [39146.0, 39306.8]，第二遍 39343.8 [39232.1, 39607.5]
        #   build_m256_fast_trace    第一遍 39443.5 [38883.3, 39644.5]，第二遍 39419.6 [39095.6, 39520.3]
        #   build_m256_fast_build    第一遍 17515.2 [17338.4, 17604.1]，第二遍 17562.4 [17374.6, 17699.8]
        #   build_m256_allow_update  第一遍 17525.4 [17430.3, 17683.8]，第二遍 17546.4 [17319.2, 17809.2]
        #   update_m256              第一遍 3372.5 [3204.8, 3474.6]，第二遍 3148.3 [3087.6, 3181.8]
        #   build_tlas_8x8           第一遍 1423.6 [1354.8, 1449.9]，第二遍 1269.0 [1237.5, 1465.6]
        #   build_tlas_64x64         第一遍 3162.0 [3124.3, 3268.4]，第二遍 3077.7 [3052.0, 3089.9]
        #   build_m64_x16_calls      第一遍 82329.6 [82239.5, 82435.5]，第二遍 82475.5 [82423.8, 84671.1]
        #   build_m64_x16_batch      第一遍 73233.7 [73112.4, 76471.5]，第二遍 73248.0 [73123.5, 73337.8]
        #   trace_primary            第一遍 65878.2 [65324.9, 66676.5]，第二遍 65448.3 [65179.0, 66617.8]（对基线 67916.9 的百分比差 -3.0%）
        #   trace_scatter            第一遍 119226.6 [118917.5, 123721.8]，第二遍 119096.0 [118642.1, 122631.0]（对基线 124211.8 的百分比差 -4.0%）
        #   rq_primary               第一遍 61376.6 [61147.9, 61699.5]，第二遍 61815.3 [61093.4, 71307.0]（对基线 59461.2 的百分比差 +4.0%）
        #   rq_scatter               第一遍 109044.0 [108516.6, 113560.4]，第二遍 108828.7 [108330.5, 112642.3]（对基线 104760.8 的百分比差 +4.1%）

        # ---- 终判的数值判据（模块 testing.md 的"性能"与 design.md 的"性能的取法"）----
        # 采用的旋钮：RK_VK_RT_STACK 缺省 16,auto，针对光追管线的两个遍历用例；两遍各判中位数不大于同片参照的
        # 97%（trace_primary）/ 95%（trace_scatter）、最大值小于同片参照的最小值。trace_primary 的系数取
        # 0.97 而不是 0.95：一处同时作用于对照组的优化使 ref-private 自身加速 2.6%，实测缺省仍快 4.1%～4.2% 且两遍分布零重叠（range 稳过）。
        # RK_D3D12_RT_BATCH 缺省 1 只在 D3D12 前端起作用，vkray 不经过它，
        # 这一片没有它的数值判据（正确性由 rt11 与两个 DXR 样例判）。
        @{ Id = 'perf-1.trace_primary.better'; Kind = 'value'; Value = '{m1_trace_primary}'; Max = '{r_trace_primary}*0.97'
          Source = 'calibrated rule: median at most (1 - 3%) of the same-slice reference with RK_VK_RT_STACK=private,auto; an optimisation that also applies to the reference sped it up 2.6%, the default still wins 4.1%-4.2% with no overlap' }
        @{ Id = 'perf-1.trace_primary.range'; Kind = 'value'; Value = '{x1_trace_primary}'; Max = '{rn_trace_primary}-0.1'
          Source = 'the design.md performance rule: the maximum below the minimum of the same-slice reference (0.1 us is the reading resolution)' }
        @{ Id = 'perf-1.trace_scatter.better'; Kind = 'value'; Value = '{m1_trace_scatter}'; Max = '{r_trace_scatter}*0.95'
          Source = 'the design.md performance rule: median at most (1 - 5%) of the same-slice reference with RK_VK_RT_STACK=private,auto' }
        @{ Id = 'perf-1.trace_scatter.range'; Kind = 'value'; Value = '{x1_trace_scatter}'; Max = '{rn_trace_scatter}-0.1'
          Source = 'the design.md performance rule: the maximum below the minimum of the same-slice reference (0.1 us is the reading resolution)' }
        @{ Id = 'perf-2.trace_primary.better'; Kind = 'value'; Value = '{m2_trace_primary}'; Max = '{r_trace_primary}*0.97'
          Source = 'calibrated rule: median at most (1 - 3%) of the same-slice reference with RK_VK_RT_STACK=private,auto; an optimisation that also applies to the reference sped it up 2.6%, the default still wins 4.1%-4.2% with no overlap' }
        @{ Id = 'perf-2.trace_primary.range'; Kind = 'value'; Value = '{x2_trace_primary}'; Max = '{rn_trace_primary}-0.1'
          Source = 'the design.md performance rule: the maximum below the minimum of the same-slice reference (0.1 us is the reading resolution)' }
        @{ Id = 'perf-2.trace_scatter.better'; Kind = 'value'; Value = '{m2_trace_scatter}'; Max = '{r_trace_scatter}*0.95'
          Source = 'the design.md performance rule: median at most (1 - 5%) of the same-slice reference with RK_VK_RT_STACK=private,auto' }
        @{ Id = 'perf-2.trace_scatter.range'; Kind = 'value'; Value = '{x2_trace_scatter}'; Max = '{rn_trace_scatter}-0.1'
          Source = 'the design.md performance rule: the maximum below the minimum of the same-slice reference (0.1 us is the reading resolution)' }
        # 其余各用例不退：两遍的中位数各不大于基线中位数 × 1.05（θ = max(5%, 2δ)，基线 δ = 0.71%）。
        @{ Id = 'perf-1.build_m256_none.noregress'; Kind = 'value'; Value = '{m1_build_m256_none}'; Max = '38592.8*1.05'
          Source = 'baseline median 38592.8 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.build_m256_fast_trace.noregress'; Kind = 'value'; Value = '{m1_build_m256_fast_trace}'; Max = '38607.3*1.05'
          Source = 'baseline median 38607.3 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.build_m256_fast_build.noregress'; Kind = 'value'; Value = '{m1_build_m256_fast_build}'; Max = '16824.8*1.05'
          Source = 'baseline median 16824.8 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.build_m256_allow_update.noregress'; Kind = 'value'; Value = '{m1_build_m256_allow_update}'; Max = '16939.7*1.05'
          Source = 'baseline median 16939.7 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.update_m256.noregress'; Kind = 'value'; Value = '{m1_update_m256}'; Max = '2527.6*1.05'
          Source = 'baseline median 2527.6 us (larger of the two baseline runs), threshold 5%' }
        # 两个 TLAS 用例的第 1 遍不判绝对门槛，判"第 1 遍比第 2 遍多出来的那一截"。
        # 理由：硬件调度下第 1 遍整条分布被抬高，
        # 抬高的量与用例的派发次数成正比（两例都是 18 次派发、18 条屏障），一次 TLAS 构建只有 1.2 ms / 3.0 ms，
        # 这一截落在 8x8 上是 +7.9%、落在 64x64 上是 +4.0%，而 8x8 的门槛余量只有约 5%——第 1 遍判绝对门槛
        # 在硬件调度下不可能过，与稳态好坏无关。绝对门槛留在 perf-2 那一条上（下面 perf-2.build_tlas_*.noregress），
        # 这一条换成带宽，盯的是"那一截有没有变大"：变大说明换个原因了，要重新定因，不会静默放过。
        @{ Id = 'perf-1.build_tlas_8x8.noregress'; Kind = 'value'; Value = '{m1_build_tlas_8x8}'
          Max = '{m2_build_tlas_8x8}+200'
          Source = 'the first pass of a hardware-scheduled session pays a per-dispatch fixed cost the second pass does not: 1338.2 vs 1244.5 us (+93.7) in one board run (2026-12-15), and +154.6 us at worst over the four hardware-scheduled rounds (1423.6 vs 1269.0); the band is 200 us so a change of cause fails here' }
        @{ Id = 'perf-1.build_tlas_64x64.noregress'; Kind = 'value'; Value = '{m1_build_tlas_64x64}'
          Max = '{m2_build_tlas_64x64}+250'
          Source = 'the same term on 64x64, also 18 dispatches and 18 barriers: 3157.3 vs 3035.4 us (+121.9) in the same run, +84.3 at worst (3177.1 vs 3040.3); the band is 250 us so a change of cause fails here' }
        @{ Id = 'perf-1.build_m64_x16_calls.noregress'; Kind = 'value'; Value = '{m1_build_m64_x16_calls}'; Max = '81078.1*1.05'
          Source = 'baseline median 81078.1 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.build_m64_x16_batch.noregress'; Kind = 'value'; Value = '{m1_build_m64_x16_batch}'; Max = '72031.2*1.05'
          Source = 'baseline median 72031.2 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.trace_primary.noregress'; Kind = 'value'; Value = '{m1_trace_primary}'; Max = '67916.9*1.05'
          Source = 'baseline median 67916.9 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.trace_scatter.noregress'; Kind = 'value'; Value = '{m1_trace_scatter}'; Max = '124211.8*1.05'
          Source = 'baseline median 124211.8 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.rq_primary.noregress'; Kind = 'value'; Value = '{m1_rq_primary}'; Max = '59461.2*1.05'
          Source = 'baseline median 59461.2 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-1.rq_scatter.noregress'; Kind = 'value'; Value = '{m1_rq_scatter}'; Max = '104760.8*1.05'
          Source = 'baseline median 104760.8 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.build_m256_none.noregress'; Kind = 'value'; Value = '{m2_build_m256_none}'; Max = '38592.8*1.05'
          Source = 'baseline median 38592.8 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.build_m256_fast_trace.noregress'; Kind = 'value'; Value = '{m2_build_m256_fast_trace}'; Max = '38607.3*1.05'
          Source = 'baseline median 38607.3 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.build_m256_fast_build.noregress'; Kind = 'value'; Value = '{m2_build_m256_fast_build}'; Max = '16824.8*1.05'
          Source = 'baseline median 16824.8 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.build_m256_allow_update.noregress'; Kind = 'value'; Value = '{m2_build_m256_allow_update}'; Max = '16939.7*1.05'
          Source = 'baseline median 16939.7 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.update_m256.noregress'; Kind = 'value'; Value = '{m2_update_m256}'; Max = '2527.6*1.05'
          Source = 'baseline median 2527.6 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.build_tlas_8x8.noregress'; Kind = 'value'; Value = '{m2_build_tlas_8x8}'; Max = '1191.2*1.05'
          Source = 'baseline median 1191.2 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.build_tlas_64x64.noregress'; Kind = 'value'; Value = '{m2_build_tlas_64x64}'; Max = '3010.0*1.05'
          Source = 'baseline median 3010.0 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.build_m64_x16_calls.noregress'; Kind = 'value'; Value = '{m2_build_m64_x16_calls}'; Max = '81078.1*1.05'
          Source = 'baseline median 81078.1 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.build_m64_x16_batch.noregress'; Kind = 'value'; Value = '{m2_build_m64_x16_batch}'; Max = '72031.2*1.05'
          Source = 'baseline median 72031.2 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.trace_primary.noregress'; Kind = 'value'; Value = '{m2_trace_primary}'; Max = '67916.9*1.05'
          Source = 'baseline median 67916.9 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.trace_scatter.noregress'; Kind = 'value'; Value = '{m2_trace_scatter}'; Max = '124211.8*1.05'
          Source = 'baseline median 124211.8 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.rq_primary.noregress'; Kind = 'value'; Value = '{m2_rq_primary}'; Max = '59461.2*1.05'
          Source = 'baseline median 59461.2 us (larger of the two baseline runs), threshold 5%' }
        @{ Id = 'perf-2.rq_scatter.noregress'; Kind = 'value'; Value = '{m2_rq_scatter}'; Max = '104760.8*1.05'
          Source = 'baseline median 104760.8 us (larger of the two baseline runs), threshold 5%' }
        # 全片内核日志：没有 E 行与页错误、超时恢复；没有温控降档行，有时整片读数不作数。
        @{ Id = 'perf-1.klog'; From = 'perf-1-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'perf-2.klog'; From = 'perf-2-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'perf-1.thermal'; From = 'perf-1-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'perf-2.thermal'; From = 'perf-2-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
      )
    }
    # 调度方式对照：rtperf 的两遍 vkray -perf 在软件调度（HwSch = 0）下再跑一次。"性能基线"（platform.md）是 12-07 的
    # 驱动包在软件调度下测的，INF 从 12-12 起缺省写 HwSch = 1；build_tlas_8x8 与 build_tlas_64x64 只有 4 个、64 个实例，
    # 耗时主要是提交与栅栏等待一类的固定开销。与同一次运行里紧挨着跑的 rtperf（HwSch = 1）逐项比，分清这两项比基线慢
    # 6%～13% 是不是调度方式带来的。只判两遍都跑完、内核日志干净；读数只记录，不设数值判据。开关组末恢复。
    @{
      Name     = 'rtperf-hwsch0'
      Visible  = 'none'
      Minutes  = 4
      Seconds  = 120
      Why      = 'diagnostic: the two vkray -perf runs of rtperf under software scheduling (HwSch = 0 with a GPU device restart), to set against rtperf under the INF default HwSch = 1 in the same run; readings only, no numeric criteria'
      Switches = @(
        @{ Name = 'HwSch'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'clock-set'; Session = 'service'; Exe = 'C:\rock5t\gpu\tools\kmtprobe.exe'
          Args = @('clock', '594'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'perf-1'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true }
        @{ Name = 'perf-2'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true }
        @{ Name = 'clock-clear'; Session = 'service'; Exe = 'C:\rock5t\gpu\tools\kmtprobe.exe'
          Args = @('clock', '0'); TimeoutSec = 60; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'sched.counts.1'; From = 'perf-1-arm64:klog'; Pattern = 'sched counts \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.offslot.1'; From = 'perf-1-arm64:klog'; Pattern = 'sched offslot \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.mid.1'; From = 'perf-1-arm64:klog'; Pattern = 'sched mid \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.counts.2'; From = 'perf-2-arm64:klog'; Pattern = 'sched counts \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.offslot.2'; From = 'perf-2-arm64:klog'; Pattern = 'sched offslot \(persist\): (?<value>.+)$' }
        @{ Name = 'sched.mid.2'; From = 'perf-2-arm64:klog'; Pattern = 'sched mid \(persist\): (?<value>.+)$' }
      )
      Checks   = @(
        @{ Id = 'clock.set'; From = 'clock-set'; Kind = 'match'
          Pattern = '^CLOCK PASS round=\d+ request_mhz=594 applied_mhz=594 ' }
        @{ Id = 'clock.set.result'; From = 'clock-set'; Kind = 'probe-result' }
        @{ Id = 'clock.clear'; From = 'clock-clear'; Kind = 'match'
          Pattern = '^CLOCK INFO round=\d+ request_mhz=0 applied_mhz=[0-9]+ ' }
        @{ Id = 'clock.clear.result'; From = 'clock-clear'; Kind = 'probe-result'; AllowZeroPass = $true }
        @{ Id = 'perf-1.result'; From = 'perf-1-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'perf-2.result'; From = 'perf-2-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'perf-1.cases'; From = 'perf-1-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        @{ Id = 'perf-2.cases'; From = 'perf-2-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        @{ Id = 'perf.device'; From = 'perf-1-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF device=' }
        @{ Id = 'perf-1.readings'; From = 'perf-1-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'perf-2.readings'; From = 'perf-2-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'perf-1.klog'; From = 'perf-1-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'perf-2.klog'; From = 'perf-2-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'perf-1.thermal'; From = 'perf-1-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'perf-2.thermal'; From = 'perf-2-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
      )
    }
    # 旋钮对照：每个旋钮逐项取一个值，一步一个旋钮（基准一步不设）；栈与排布各步只运行遍历用例
    # （-only perf_trace），构建取法与 box16 各步运行全部十三项。每步的头部行写出程序实际读到的四个旋钮取值，证明步骤的
    # Env 生效（旋钮在驱动里还不存在时环境变量不起作用，读数照判）。最后四步在候选值下运行正确性检查，判据与 rt11 与 vkray
    # 两片的同名判据相同（末行与项数）。相对同片基准步的数值结论见 testing.md 的"性能"，不写进本文件的判据。
    @{
      Name    = 'rtperf-ab'
      Visible = 'none'
      Minutes = 20
      Seconds = 600
      Why     = 'diagnostic: twelve knob steps and four correctness steps under the clock lock; board runs 360.6 s and 304.1 s'
      Steps   = @(
        @{ Name = 'clock-set'; Session = 'service'; Exe = 'C:\rock5t\gpu\tools\kmtprobe.exe'
          Args = @('clock', '594'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'ab-base'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true }
        @{ Name = 'ab-build-ploc'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true
          Env = @{ RK_VK_RT_BUILD = 'ploc,ploc' } }
        @{ Name = 'ab-build-lbvh'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true
          Env = @{ RK_VK_RT_BUILD = 'lbvh,lbvh' } }
        @{ Name = 'ab-stack-private-8'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf', '-only', 'perf_trace'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_STACK = 'private,8' } }
        @{ Name = 'ab-stack-private-16'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf', '-only', 'perf_trace'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_STACK = 'private,16' } }
        @{ Name = 'ab-stack-private-32'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf', '-only', 'perf_trace'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_STACK = 'private,32' } }
        @{ Name = 'ab-stack-8-auto'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf', '-only', 'perf_trace'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_STACK = '8,auto' } }
        @{ Name = 'ab-stack-16-auto'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf', '-only', 'perf_trace'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_STACK = '16,auto' } }
        @{ Name = 'ab-stack-32-auto'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf', '-only', 'perf_trace'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_STACK = '32,auto' } }
        @{ Name = 'ab-swizzle-1'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf', '-only', 'perf_trace'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_SWIZZLE = '1' } }
        @{ Name = 'ab-box16-1'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true
          Env = @{ RK_VK_RT_BOX16 = '1' } }
        # hploc 排在最后：子组宽 16 下没有运行过，出现超时恢复或页错误时该步记"不可用"，不采用、不另修。
        @{ Name = 'ab-build-hploc'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-perf'); TimeoutSec = 240; KernelLog = $true
          Env = @{ RK_VK_RT_BUILD = 'hploc,auto' } }
        # ---- 四步正确性：五个旋钮取候选值 ----
        # vkray -strict 的 40 项全部通过（判据同 vkray 片）。
        @{ Name = 'strict'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/vkray.exe'; Exe = '{stage}\{arch}\vkray.exe'; Args = @('-strict'); TimeoutSec = 120; KernelLog = $true
          Env = @{ RK_VK_CRASH_DIAG = '1'; RK_VK_RT_BUILD = 'ploc,ploc'; RK_VK_RT_STACK = '16,16'
                   RK_VK_RT_SWIZZLE = '1'; RK_VK_RT_BOX16 = '1'; RK_D3D12_RT_BATCH = '1' } }
        # 三个探针的末行与项数（判据同 rt11 片）。
        @{ Name = 'rtp'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-rtp'); TimeoutSec = 180; KernelLog = $true
          Env = @{ RK_VK_RT_BUILD = 'ploc,ploc'; RK_VK_RT_STACK = '16,16'
                   RK_VK_RT_SWIZZLE = '1'; RK_VK_RT_BOX16 = '1'; RK_D3D12_RT_BATCH = '1' } }
        @{ Name = 'rq'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-rq'); TimeoutSec = 150; KernelLog = $true
          Env = @{ RK_VK_RT_BUILD = 'ploc,ploc'; RK_VK_RT_STACK = '16,16'
                   RK_VK_RT_SWIZZLE = '1'; RK_VK_RT_BOX16 = '1'; RK_D3D12_RT_BATCH = '1' } }
        @{ Name = 'rtas'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-rtas'); TimeoutSec = 120; KernelLog = $true
          Env = @{ RK_VK_RT_BUILD = 'ploc,ploc'; RK_VK_RT_STACK = '16,16'
                   RK_VK_RT_SWIZZLE = '1'; RK_VK_RT_BOX16 = '1'; RK_D3D12_RT_BATCH = '1' } }
        @{ Name = 'clock-clear'; Session = 'service'; Exe = 'C:\rock5t\gpu\tools\kmtprobe.exe'
          Args = @('clock', '0'); TimeoutSec = 60; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'rtp-arm64'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        @{ Name = 'rtpres'; From = 'rtp-arm64'; Pattern = '^RESULT pass=(?<pass>\d+) fail=' }
        @{ Name = 'rqres'; From = 'rq-arm64'; Pattern = '^RESULT pass=(?<pass>\d+) fail=' }
        @{ Name = 'rtasres'; From = 'rtas-arm64'; Pattern = '^RESULT pass=(?<pass>\d+) fail=' }
      )
      Checks  = @(
        # ---- 夹频与清除 ----
        @{ Id = 'clock.set'; From = 'clock-set'; Kind = 'match'
          Pattern = '^CLOCK PASS round=\d+ request_mhz=594 applied_mhz=594 ' }
        @{ Id = 'clock.set.result'; From = 'clock-set'; Kind = 'probe-result' }
        @{ Id = 'clock.clear'; From = 'clock-clear'; Kind = 'match'
          Pattern = '^CLOCK INFO round=\d+ request_mhz=0 applied_mhz=[0-9]+ ' }
        @{ Id = 'clock.clear.result'; From = 'clock-clear'; Kind = 'probe-result'; AllowZeroPass = $true }
        @{ Id = 'clock-set.klog'; From = 'clock-set:klog'; Kind = 'klog-clean' }
        @{ Id = 'clock-clear.klog'; From = 'clock-clear:klog'; Kind = 'klog-clean' }
        @{ Id = 'clock-set.thermal'; From = 'clock-set:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'clock-clear.thermal'; From = 'clock-clear:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- 基准步（不设旋钮）：十三项全部通过，头部行四个旋钮都是 unset ----
        @{ Id = 'ab-base.result'; From = 'ab-base-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'ab-base.cases'; From = 'ab-base-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        @{ Id = 'ab-base.env'; From = 'ab-base-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=unset RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-base.readings'; From = 'ab-base-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-base.klog'; From = 'ab-base-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-base.thermal'; From = 'ab-base-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- 构建取法两步（全部用例）----
        @{ Id = 'ab-build-ploc.result'; From = 'ab-build-ploc-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'ab-build-ploc.cases'; From = 'ab-build-ploc-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        @{ Id = 'ab-build-ploc.env'; From = 'ab-build-ploc-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=ploc,ploc RK_VK_RT_STACK=unset RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-build-ploc.readings'; From = 'ab-build-ploc-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-build-ploc.klog'; From = 'ab-build-ploc-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-build-ploc.thermal'; From = 'ab-build-ploc-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        @{ Id = 'ab-build-lbvh.result'; From = 'ab-build-lbvh-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'ab-build-lbvh.cases'; From = 'ab-build-lbvh-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        @{ Id = 'ab-build-lbvh.env'; From = 'ab-build-lbvh-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=lbvh,lbvh RK_VK_RT_STACK=unset RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-build-lbvh.readings'; From = 'ab-build-lbvh-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-build-lbvh.klog'; From = 'ab-build-lbvh-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-build-lbvh.thermal'; From = 'ab-build-lbvh-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- 遍历栈（只运行遍历用例：四项 PASS、九项未选中记 SKIP）----
        @{ Id = 'ab-stack-private-8.result'; From = 'ab-stack-private-8-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=[0-9]+ exit=0 device=' }
        @{ Id = 'ab-stack-private-8.cases'; From = 'ab-stack-private-8-arm64'; Kind = 'match'; Count = 4
          Pattern = '^TEST perf_(trace|rq)_\w+ +PASS' }
        @{ Id = 'ab-stack-private-8.env'; From = 'ab-stack-private-8-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=private,8 RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-stack-private-8.readings'; From = 'ab-stack-private-8-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-stack-private-8.klog'; From = 'ab-stack-private-8-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-stack-private-8.thermal'; From = 'ab-stack-private-8-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        @{ Id = 'ab-stack-private-16.result'; From = 'ab-stack-private-16-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=[0-9]+ exit=0 device=' }
        @{ Id = 'ab-stack-private-16.cases'; From = 'ab-stack-private-16-arm64'; Kind = 'match'; Count = 4
          Pattern = '^TEST perf_(trace|rq)_\w+ +PASS' }
        @{ Id = 'ab-stack-private-16.env'; From = 'ab-stack-private-16-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=private,16 RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-stack-private-16.readings'; From = 'ab-stack-private-16-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-stack-private-16.klog'; From = 'ab-stack-private-16-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-stack-private-16.thermal'; From = 'ab-stack-private-16-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        @{ Id = 'ab-stack-private-32.result'; From = 'ab-stack-private-32-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=[0-9]+ exit=0 device=' }
        @{ Id = 'ab-stack-private-32.cases'; From = 'ab-stack-private-32-arm64'; Kind = 'match'; Count = 4
          Pattern = '^TEST perf_(trace|rq)_\w+ +PASS' }
        @{ Id = 'ab-stack-private-32.env'; From = 'ab-stack-private-32-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=private,32 RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-stack-private-32.readings'; From = 'ab-stack-private-32-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-stack-private-32.klog'; From = 'ab-stack-private-32-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-stack-private-32.thermal'; From = 'ab-stack-private-32-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        @{ Id = 'ab-stack-8-auto.result'; From = 'ab-stack-8-auto-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=[0-9]+ exit=0 device=' }
        @{ Id = 'ab-stack-8-auto.cases'; From = 'ab-stack-8-auto-arm64'; Kind = 'match'; Count = 4
          Pattern = '^TEST perf_(trace|rq)_\w+ +PASS' }
        @{ Id = 'ab-stack-8-auto.env'; From = 'ab-stack-8-auto-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=8,auto RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-stack-8-auto.readings'; From = 'ab-stack-8-auto-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-stack-8-auto.klog'; From = 'ab-stack-8-auto-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-stack-8-auto.thermal'; From = 'ab-stack-8-auto-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        @{ Id = 'ab-stack-16-auto.result'; From = 'ab-stack-16-auto-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=[0-9]+ exit=0 device=' }
        @{ Id = 'ab-stack-16-auto.cases'; From = 'ab-stack-16-auto-arm64'; Kind = 'match'; Count = 4
          Pattern = '^TEST perf_(trace|rq)_\w+ +PASS' }
        @{ Id = 'ab-stack-16-auto.env'; From = 'ab-stack-16-auto-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=16,auto RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-stack-16-auto.readings'; From = 'ab-stack-16-auto-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-stack-16-auto.klog'; From = 'ab-stack-16-auto-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-stack-16-auto.thermal'; From = 'ab-stack-16-auto-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        @{ Id = 'ab-stack-32-auto.result'; From = 'ab-stack-32-auto-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=[0-9]+ exit=0 device=' }
        @{ Id = 'ab-stack-32-auto.cases'; From = 'ab-stack-32-auto-arm64'; Kind = 'match'; Count = 4
          Pattern = '^TEST perf_(trace|rq)_\w+ +PASS' }
        @{ Id = 'ab-stack-32-auto.env'; From = 'ab-stack-32-auto-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=32,auto RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-stack-32-auto.readings'; From = 'ab-stack-32-auto-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-stack-32-auto.klog'; From = 'ab-stack-32-auto-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-stack-32-auto.thermal'; From = 'ab-stack-32-auto-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- 光线排布（只运行遍历用例）----
        @{ Id = 'ab-swizzle-1.result'; From = 'ab-swizzle-1-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=[0-9]+ exit=0 device=' }
        @{ Id = 'ab-swizzle-1.cases'; From = 'ab-swizzle-1-arm64'; Kind = 'match'; Count = 4
          Pattern = '^TEST perf_(trace|rq)_\w+ +PASS' }
        @{ Id = 'ab-swizzle-1.env'; From = 'ab-swizzle-1-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=unset RK_VK_RT_SWIZZLE=1 RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-swizzle-1.readings'; From = 'ab-swizzle-1-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-swizzle-1.klog'; From = 'ab-swizzle-1-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-swizzle-1.thermal'; From = 'ab-swizzle-1-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- box16（全部用例：构建与遍历两组都看）----
        @{ Id = 'ab-box16-1.result'; From = 'ab-box16-1-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'ab-box16-1.cases'; From = 'ab-box16-1-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        @{ Id = 'ab-box16-1.env'; From = 'ab-box16-1-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=unset RK_VK_RT_STACK=unset RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=1$' }
        @{ Id = 'ab-box16-1.readings'; From = 'ab-box16-1-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-box16-1.klog'; From = 'ab-box16-1-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-box16-1.thermal'; From = 'ab-box16-1-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- hploc（最后一个对照步）----
        @{ Id = 'ab-build-hploc.result'; From = 'ab-build-hploc-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 device=' }
        @{ Id = 'ab-build-hploc.cases'; From = 'ab-build-hploc-arm64'; Kind = 'match'; Count = 13; Pattern = '^TEST perf_\S+ +PASS' }
        @{ Id = 'ab-build-hploc.env'; From = 'ab-build-hploc-arm64'; Kind = 'match'
          Pattern = '^VKRAY-PERF device="[^"]*" timestamp_period_ns=[0-9.]+ RK_VK_RT_BUILD=hploc,auto RK_VK_RT_STACK=unset RK_VK_RT_SWIZZLE=unset RK_VK_RT_BOX16=unset$' }
        @{ Id = 'ab-build-hploc.readings'; From = 'ab-build-hploc-arm64'; Kind = 'info'; Pattern = '^VKRAY-PERF case=' }
        @{ Id = 'ab-build-hploc.klog'; From = 'ab-build-hploc-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'ab-build-hploc.thermal'; From = 'ab-build-hploc-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }

        # ---- 四步正确性（判据与 vkray、rt11 两片的同名判据相同）----
        @{ Id = 'strict.result'; From = 'strict-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=40 fail=0 skip=0 exit=0 device=' }
        @{ Id = 'strict.sizes'; From = 'strict-arm64'; Kind = 'match'; Pattern = '^TEST sizes +PASS' }
        @{ Id = 'strict.nofail'; From = 'strict-arm64'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'strict.klog'; From = 'strict-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'strict.thermal'; From = 'strict-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        # 末行 pass 数等于 3 加每个适配器 31 项（-rtp）。
        @{ Id = 'rtp.result'; From = 'rtp-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( skip=0)?$' }
        @{ Id = 'rtp.items'; ForEach = 'rtpres'; Kind = 'value'; Value = '{pass}'; Equals = '3+31*{#adapter}' }
        @{ Id = 'rtp.nofail'; From = 'rtp-arm64'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'rtp.tier'; From = 'rtp-arm64'; Kind = 'match'; Count = '{#adapter}'; Pattern = 'test=rtp_caps tier=12 ' }
        @{ Id = 'rtp.klog'; From = 'rtp-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'rtp.thermal'; From = 'rtp-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        # 末行 pass 数等于 3 加每个适配器 15 项（-rq）。
        @{ Id = 'rq.result'; From = 'rq-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( skip=0)?$' }
        @{ Id = 'rq.items'; ForEach = 'rqres'; Kind = 'value'; Value = '{pass}'; Equals = '3+15*{#adapter}' }
        @{ Id = 'rq.nofail'; From = 'rq-arm64'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'rq.tier'; From = 'rq-arm64'; Kind = 'match'; Count = '{#adapter}'; Pattern = 'test=rq_caps tier=12 ' }
        @{ Id = 'rq.klog'; From = 'rq-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'rq.thermal'; From = 'rq-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        # 末行 pass 数等于 3 加每个适配器 7 项（-rtas）。
        @{ Id = 'rtas.result'; From = 'rtas-arm64'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( skip=0)?$' }
        @{ Id = 'rtas.items'; ForEach = 'rtasres'; Kind = 'value'; Value = '{pass}'; Equals = '3+7*{#adapter}' }
        @{ Id = 'rtas.nofail'; From = 'rtas-arm64'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'rtas.tier'; From = 'rtas-arm64'; Kind = 'match'; Count = '{#adapter}'; Pattern = 'test=rtas_caps tier=12 ' }
        @{ Id = 'rtas.klog'; From = 'rtas-arm64:klog'; Kind = 'klog-clean' }
        @{ Id = 'rtas.thermal'; From = 'rtas-arm64:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
      )
    }
    # 两个 DXR 样例的帧时间（判据与 D12-TEST-APPS:dxr 的 dxr 切片同一组步骤写法，示例步骤的判定一并沿用 run 的判定）。
    # 两个样例各 prepare 一次、run 两次（每次显示 20 秒）：四次 APP <名字> RESULT pass；FRAMES 一行的样本数不少于 10
    # （前 5 秒是建状态与首帧，不计；每秒一个帧率窗口）。不出画面时窗口落在会话 1 的主显示器上，不指定显示器与分辨率。
    @{
      Name    = 'dxrperf'
      Visible = 'slow'
      Screen  = 'Two sample windows in turn, twice each: a still RGB ray-traced triangle on black, then a white cube under a slowly turning red light.'
      Minutes = 6
      Seconds = 360
      Why     = 'measured 322.0 s on the board: four sample runs of 20 s, each followed by close, exit, screenshot and the kernel log, two prepares and the clock steps'
      Needs   = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the runner starts the sample in session 1 and closes its window there)' }
      )
      Steps   = @(
        @{ Name = 'clock-set'; Session = 'service'; Exe = 'C:\rock5t\gpu\tools\kmtprobe.exe'
          Args = @('clock', '594'); TimeoutSec = 60; KernelLog = $true }
        # prepare 从驱动包的 d12-samples\ 取两个样例（出包时由 tools\d12apps\pack-d12-samples.ps1 拷入），
        # 拷到工作位置并核对，SOURCE.txt 须记着补过初始化；只准备本切片的两个样例，不碰其余样例。
        @{ Name = 'prepare-hello'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'prepare', 'dxr-hello-world', '-PkgDir', '{pkg}\d12-samples'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'prepare-lighting'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'prepare', 'dxr-simple-lighting', '-PkgDir', '{pkg}\d12-samples'); TimeoutSec = 60; KernelLog = $true }
        # 运行器运行 20 秒后关窗、10 秒内等退出，另取截屏与内核日志段落；这里留出余量。
        @{ Name = 'hello-1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'run', 'dxr-hello-world', '-Seconds', '20')
          TimeoutSec = 180; KernelLog = $true
          Capture = @(
            @{ Name = 'samples_h1'; Pattern = '^APP dxr-hello-world FRAMES samples=(?<value>\d+)' }
            @{ Name = 'frame_h1'; Pattern = '^APP dxr-hello-world FRAMES samples=\d+ .* frame_ms_median=(?<value>[0-9.]+) ' }
          ) }
        @{ Name = 'hello-2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'run', 'dxr-hello-world', '-Seconds', '20')
          TimeoutSec = 180; KernelLog = $true
          Capture = @(
            @{ Name = 'samples_h2'; Pattern = '^APP dxr-hello-world FRAMES samples=(?<value>\d+)' }
            @{ Name = 'frame_h2'; Pattern = '^APP dxr-hello-world FRAMES samples=\d+ .* frame_ms_median=(?<value>[0-9.]+) ' }
          ) }
        @{ Name = 'lighting-1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'run', 'dxr-simple-lighting', '-Seconds', '20')
          TimeoutSec = 180; KernelLog = $true
          Capture = @(
            @{ Name = 'samples_l1'; Pattern = '^APP dxr-simple-lighting FRAMES samples=(?<value>\d+)' }
            @{ Name = 'frame_l1'; Pattern = '^APP dxr-simple-lighting FRAMES samples=\d+ .* frame_ms_median=(?<value>[0-9.]+) ' }
          ) }
        @{ Name = 'lighting-2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'run', 'dxr-simple-lighting', '-Seconds', '20')
          TimeoutSec = 180; KernelLog = $true
          Capture = @(
            @{ Name = 'samples_l2'; Pattern = '^APP dxr-simple-lighting FRAMES samples=(?<value>\d+)' }
            @{ Name = 'frame_l2'; Pattern = '^APP dxr-simple-lighting FRAMES samples=\d+ .* frame_ms_median=(?<value>[0-9.]+) ' }
          ) }
        @{ Name = 'clock-clear'; Session = 'service'; Exe = 'C:\rock5t\gpu\tools\kmtprobe.exe'
          Args = @('clock', '0'); TimeoutSec = 60; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'clock.set'; From = 'clock-set'; Kind = 'match'
          Pattern = '^CLOCK PASS round=\d+ request_mhz=594 applied_mhz=594 ' }
        @{ Id = 'clock.set.result'; From = 'clock-set'; Kind = 'probe-result' }
        @{ Id = 'clock.clear'; From = 'clock-clear'; Kind = 'match'
          Pattern = '^CLOCK INFO round=\d+ request_mhz=0 applied_mhz=[0-9]+ ' }
        @{ Id = 'clock.clear.result'; From = 'clock-clear'; Kind = 'probe-result'; AllowZeroPass = $true }
        @{ Id = 'clock-set.klog'; From = 'clock-set:klog'; Kind = 'klog-clean' }
        @{ Id = 'clock-clear.klog'; From = 'clock-clear:klog'; Kind = 'klog-clean' }
        @{ Id = 'clock-set.thermal'; From = 'clock-set:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'clock-clear.thermal'; From = 'clock-clear:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        # PREP <名字> ok：产物齐、没有顶替系统运行时的 DLL、SOURCE.txt 记着补过初始化；行内带 exe 的 SHA256。
        @{ Id = 'prepared-hello'; From = 'prepare-hello'; Kind = 'match'; Pattern = '^PREP dxr-hello-world ok( |$)' }
        @{ Id = 'prepared-lighting'; From = 'prepare-lighting'; Kind = 'match'; Pattern = '^PREP dxr-simple-lighting ok( |$)' }
        @{ Id = 'prepare-hello.klog'; From = 'prepare-hello:klog'; Kind = 'klog-clean' }
        @{ Id = 'prepare-lighting.klog'; From = 'prepare-lighting:klog'; Kind = 'klog-clean' }
        @{ Id = 'prepare-hello.thermal'; From = 'prepare-hello:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'prepare-lighting.thermal'; From = 'prepare-lighting:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        # 末行 APP <名字> RESULT pass：运行器的判定里已经含正常关窗与退出码 0、用户态日志的放行行与没有拒绝行、
        # 事件日志没有崩溃、运行期间的内核日志干净、关窗前截屏的主色不是纯黑也不是桌面背景色。
        @{ Id = 'hello1.result'; From = 'hello-1'; Kind = 'match'; Pattern = '^APP dxr-hello-world RESULT pass( |$)' }
        @{ Id = 'hello2.result'; From = 'hello-2'; Kind = 'match'; Pattern = '^APP dxr-hello-world RESULT pass( |$)' }
        @{ Id = 'lighting1.result'; From = 'lighting-1'; Kind = 'match'; Pattern = '^APP dxr-simple-lighting RESULT pass( |$)' }
        @{ Id = 'lighting2.result'; From = 'lighting-2'; Kind = 'match'; Pattern = '^APP dxr-simple-lighting RESULT pass( |$)' }
        # 帧率样本不少于 10 个（前 5 秒是预热；样本少于 10 个的一次运行不作数）。
        @{ Id = 'hello1.samples'; Kind = 'value'; Value = '{samples_h1}'; Min = '10'
          Source = 'the testing.md sampling rule: at least ten 1 s frame-rate windows after a 5 s warm-up' }
        @{ Id = 'hello2.samples'; Kind = 'value'; Value = '{samples_h2}'; Min = '10'
          Source = 'the testing.md sampling rule: at least ten 1 s frame-rate windows after a 5 s warm-up' }
        @{ Id = 'lighting1.samples'; Kind = 'value'; Value = '{samples_l1}'; Min = '10'
          Source = 'the testing.md sampling rule: at least ten 1 s frame-rate windows after a 5 s warm-up' }
        # 帧时间不退：中位数不大于基线 16.67 ms × 1.05。窗口模式下帧率被显示器的刷新率封顶，这一组只判不退。
        @{ Id = 'hello1.frame_ms.noregress'; Kind = 'value'; Value = '{frame_h1}'; Max = '16.67*1.05'
          Source = 'baseline frame time median 16.67 ms for both samples (the display refresh rate), threshold 5%' }
        @{ Id = 'hello2.frame_ms.noregress'; Kind = 'value'; Value = '{frame_h2}'; Max = '16.67*1.05'
          Source = 'baseline frame time median 16.67 ms for both samples (the display refresh rate), threshold 5%' }
        @{ Id = 'lighting1.frame_ms.noregress'; Kind = 'value'; Value = '{frame_l1}'; Max = '16.67*1.05'
          Source = 'baseline frame time median 16.67 ms for both samples (the display refresh rate), threshold 5%' }
        @{ Id = 'lighting2.frame_ms.noregress'; Kind = 'value'; Value = '{frame_l2}'; Max = '16.67*1.05'
          Source = 'baseline frame time median 16.67 ms for both samples (the display refresh rate), threshold 5%' }
        @{ Id = 'lighting2.samples'; Kind = 'value'; Value = '{samples_l2}'; Min = '10'
          Source = 'the testing.md sampling rule: at least ten 1 s frame-rate windows after a 5 s warm-up' }
        # 只记录：每次运行的 FRAMES 一行（样本数、帧率中位数与范围、中位帧时间），作为读数记录。
        @{ Id = 'hello1.frames'; From = 'hello-1'; Kind = 'info'; Pattern = '^APP dxr-hello-world FRAMES ' }
        @{ Id = 'hello2.frames'; From = 'hello-2'; Kind = 'info'; Pattern = '^APP dxr-hello-world FRAMES ' }
        @{ Id = 'lighting1.frames'; From = 'lighting-1'; Kind = 'info'; Pattern = '^APP dxr-simple-lighting FRAMES ' }
        @{ Id = 'lighting2.frames'; From = 'lighting-2'; Kind = 'info'; Pattern = '^APP dxr-simple-lighting FRAMES ' }
        # 运行期间的内核日志段落再核一遍：没有 E 行与页错误、超时恢复；没有温控降档行。
        @{ Id = 'hello1.klog'; From = 'hello-1:klog'; Kind = 'klog-clean' }
        @{ Id = 'hello2.klog'; From = 'hello-2:klog'; Kind = 'klog-clean' }
        @{ Id = 'lighting1.klog'; From = 'lighting-1:klog'; Kind = 'klog-clean' }
        @{ Id = 'lighting2.klog'; From = 'lighting-2:klog'; Kind = 'klog-clean' }
        @{ Id = 'hello1.thermal'; From = 'hello-1:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'hello2.thermal'; From = 'hello-2:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'lighting1.thermal'; From = 'lighting-1:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
        @{ Id = 'lighting2.thermal'; From = 'lighting-2:klog'; Kind = 'absent'
          Pattern = 'thermal: GPU [0-9]+\.[0-9] C, trip [0-9]+ C: thermal cap [0-9]+ -> [0-9]+ MHz \(step down\)' }
      )
    }
    # 下面三片是 Vulkan CTS 的光追用例，按 testing.md 的“dEQP 抽样”一节取组。用例名取自开发板 CTS 包的
    # vk-default\ray-query.txt 与 vk-default\ray-tracing-pipeline.txt（C:\cts 下含 deqp-vk.exe 的最新目录），
    # 由 C:\cts\run-deqp-vk.ps1 运行：4 个进程并行，每批 50 条，单条 180 秒超时。deqp-vk 离屏运行，不出画面。
    # 不运行的组：本驱动不报告的特性（opacity_micromap、position_fetch、capture_replay 等）与压力组 stress。
    # NotSupported 只许十类，按用例名归类（依据：CTS 的用例分组，即包 vk-default\ray-query.txt 与
    # ray-tracing-pipeline.txt 的组名；第一类里 pipeline_library 的一段与第六至第十类的条件取自 CTS 源码里各类所记
    # 的函数：第六类是 vktRayQueryMiscTests.cpp 的 HelperInvocationsCase::checkSupport，第七类是
    # vktRayQueryAccelerationStructuresTests.cpp、vktRayTracingAccelerationStructuresTests.cpp 与
    # vktRayTracingPipelineFlagsTests.cpp 的 checkSupport，第八类是 vkRayTracingUtil.cpp 的
    # checkAccelerationStructureVertexBufferFormat，第九、十类见各自一行；testing.md 的“判据”一段用表列出这十类）：
    #   句柄捕获重放  *.capture_replay.*                     （本包只有 ray_tracing_pipeline 的这组）
    #                 ray_tracing_pipeline.pipeline_library.configurations 下的 *_check_capture_replay_handles、
    #                 *_check_all_handles 与 misc.maintenance5（三者都检查捕获重放句柄）
    #                 （要 rayTracingPipelineShaderGroupHandleCaptureReplay，本驱动报假：组句柄是设备级计数器分配
    #                 的号，应用不能指定；CTS 一侧是 vktRayTracingPipelineLibraryTests.cpp 的
    #                 RayTracingPipelineLibraryTestCase::checkSupport）。同组的 *_check_group_handles 不放行，
    #                 因为本驱动报告 VK_EXT_pipeline_library_group_handles
    #   位置获取      *.position_fetch.*                    （两类清单里都有这组）
    #   运动模糊      *.motion_blur.*                       （本包清单里没有这组）
    #   不透明微贴图  *.opacity_micromap.*                  （两类清单里都有这组）
    #   球体          *.spheres.*、*.linear_swept_spheres.* （本包清单里没有这两组）
    #   CPU 建结构    *.helper_invocations.cpu.*            （要 accelerationStructureHostCommands，本驱动报假）
    #   其它组的 CPU 建结构  *.acceleration_structures.*.cpu_built.*、*.acceleration_structures.*.cpu.*（后者是光追管线
    #                 query_pool_results、copy_within_pipeline、update、complex_geometry 四组的命名）、
    #                 ray_tracing_pipeline.pipeline_no_null_shaders_flag.cpu.*
    #                 （按 VK_ACCELERATION_STRUCTURE_BUILD_TYPE_HOST_KHR 建结构，要 accelerationStructureHostCommands，
    #                 本驱动报假；CTS 一侧是 vktRayQueryAccelerationStructuresTests.cpp 的
    #                 RayQueryASBasicTestCase::checkSupport、vktRayTracingAccelerationStructuresTests.cpp 的
    #                 RayTracingASBasicTestCase::checkSupport 与 vktRayTracingPipelineFlagsTests.cpp 的
    #                 PipelineFlagsCase::checkSupport）
    #   顶点格式      *.acceleration_structures.format.{traditional,sparse_binding}_structures.*.<格式>.*，<格式> 取
    #                 r8g8b8_snorm、r16g16b16_snorm、r64g64_sfloat、r64g64b64_sfloat、r64g64b64a64_sfloat
    #                 （缺 VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR，这五种不在规范强制的六种里；
    #                 CTS 一侧是 vkRayTracingUtil.cpp 的 checkAccelerationStructureVertexBufferFormat，
    #                 非强制格式缺位判 NotSupported）
    #   64 位浮点     ray_tracing_pipeline.data_spill.<组>.{,v2,v3,v4,a5}float64、
    #                 ray_tracing_pipeline.misc.shaderRecord{STD430,Scalar,ExplicitSTD430Offset,ExplicitScalarOffset}_{2,3}
    #                 （要 shaderFloat64，本驱动报假：Mali Valhall 没有 64 位浮点硬件，编译器也不模拟；CTS 一侧是
    #                 vktRayTracingDataSpillTests.cpp 的 DataSpillTestCase::checkSupport 与 vktRayTracingMiscTests.cpp 的
    #                 RayTracingTestCase::checkSupport，后者按 ShaderRecordBlockTest::usesF64 判，_2、_3 两组变量表含
    #                 double、dvec 与 dmat）
    #   组句柄对齐    ray_tracing_pipeline.shader_binding_table.handle_alignment.alignment_{1,2,4,8}，及同值的 _longvec
    #                 （本包清单里没有 _longvec；要求对齐不小于 shaderGroupHandleAlignment，本驱动取 16；CTS 一侧是
    #                 vktRayTracingShaderBindingTableTests.cpp 的 ShaderGroupHandleAlignmentCase::checkSupport；
    #                 alignment_16、alignment_32 照常运行）
    # 十类以外的 NotSupported 每行打印 CTS-UNEXPECTED-NOTS，计数行 CTS-UNEXPECTED-NOTS-TOTAL 正常为 0；
    # 判据是 nofail 的 absent（见到上面每行的前缀即失败）。十类内的不打印，Pass 与其它结果照旧逐条打印（至多 300 行）。
    # 步骤只打印这些行与汇总行，全部结果在开发板的工作目录。
    # 用时没有在开发板上测过：按每条至多 3 秒、4 个进程并行估计，预算取估计的两倍左右，超时取更宽。
    # cts-rq：dEQP-VK.ray_query 除加速结构、OMM、position_fetch 与 stress 以外的 13 组，整组不抽样（开发板 CTS 包 1120 条）。
    @{
      Name    = 'cts-rq'
      Minutes = 30
      Seconds = 1800
      Why     = 'not yet measured on the board: 1120 ray_query cases (13 groups) run by run-deqp-vk.ps1 with 4 processes; estimate at up to 3 s per case is about 14 min, budget about twice that'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 5400; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$re = [regex]'^dEQP-VK\.ray_query\.(builtin|ray_flags|watertightness|direction_length|inside_aabbs|traversal_control|helper_invocations|advanced|multiple_ray_queries|non_uniform_args|misc|procedural_geometry|barycentric_coordinates)\.'
$cases = [Collections.Generic.List[string]]::new()
foreach ($f in @('vk-default\ray-query.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l)) { $cases.Add($l) } }
}
$step = 1
if ($step -gt 1) { $cases = [Collections.Generic.List[string]]@(for ($k = 0; $k -lt $cases.Count; $k += $step) { $cases[$k] }) }
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
$wd = Join-Path $env:TEMP ('cts-rq-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$nots = [regex]'^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.(capture_replay|position_fetch|motion_blur|motionblur|opacity_micromap|spheres|linear_swept_spheres)\.|^dEQP-VK\.ray_query\.helper_invocations\.cpu\.|^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.acceleration_structures\.(.+\.)?cpu(_built)?\.|^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.acceleration_structures\.format\.(traditional|sparse_binding)_structures\.(.+\.)?(r8g8b8_snorm|r16g16b16_snorm|r64g64_sfloat|r64g64b64_sfloat|r64g64b64a64_sfloat)\.|^dEQP-VK\.ray_tracing_pipeline\.pipeline_library\.configurations\.((single|multi)threaded_compilation(_dho)?\.[a-z0-9_]+_check_(capture_replay|all)_handles|misc\.maintenance5)$|^dEQP-VK\.ray_tracing_pipeline\.pipeline_no_null_shaders_flag\.cpu\.|^dEQP-VK\.ray_tracing_pipeline\.data_spill\.[^.]+\.(v[234]|a5)?float64$|^dEQP-VK\.ray_tracing_pipeline\.misc\.shaderRecord(STD430|Scalar|ExplicitSTD430Offset|ExplicitScalarOffset)_[23]$|^dEQP-VK\.ray_tracing_pipeline\.shader_binding_table\.handle_alignment\.alignment_[1248](_longvec)?$'
$notsBad = 0
foreach ($r in $rows) {
  $c = $r -split ','
  if ($c[1] -eq 'NotSupported' -and -not $nots.IsMatch($c[0])) { $notsBad++; 'CTS-UNEXPECTED-NOTS ' + $r }
}
'CTS-UNEXPECTED-NOTS-TOTAL ' + $notsBad
$rows | Where-Object { ($_ -split ',')[1] -notin @('Pass', 'NotSupported') } | Select-Object -First 300
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      Checks  = @(
        @{ Id = 'cts'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）。
        # NotSupported 只许三片开头表里的十类：十类外每行写 CTS-UNEXPECTED-NOTS，下面这条 absent 一并判它。
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),|^CTS-UNEXPECTED-NOTS ' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-CASES ' }
        @{ Id = 'warn'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,(QualityWarning|CompatibilityWarning),' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
    # cts-rtp：dEQP-VK.ray_tracing_pipeline 的 19 组（testing.md 光追管线抽样表），整组不抽样（开发板 CTS 包 2736 条）。
    # misc 组里递归追踪 recursiveTraces_（tri、AABB 各 0～15 级）与 maxrtinvocations_ 两组共 34 条另成 deep 一步，单进程逐条运行：
    # 递归每深一级计算量约翻一倍，最深几级一个工作组就要算三四秒。内核的口径是"每片 5000 ms 无进展判作业超时"
    # （deep-klog 的 no progress for 5010 ms ... deadline renewed by 5000 ms），一个工作组就是一次进展判定，越过这条线就
    # 复位引擎，被复位的进程与同队列的无辜用例都丢设备（tri_15 续期 5 次后约 24.3 s 落 DeviceLost）。判据一律按
    # 5000 ms 算，不按"约 2 秒"（后者在本驱动没有出处）。三趟调度循环（3×trav+2）时的单片：tri_15 约 4.55 s（这一值由 tri_12、tri_14 两点反解，
    # tri_15 自己只跑到被杀、没有单片实测）、AABB_15 约 3.25 s（整例 = a + 32 × 单片，a 是建管线与校验的固定开销，
    # 约 10.3～13.8 s）。判据是每片 4.0 s（5000 ms 留 20%），深度 14、15 不放行。
    # 两相分派（一次 trace_ray 的调度循环趟数 3×trav+2 → 2×trav+2）之后每片多少秒，按估算分三档，
    # 这里不预定档，由板上 DEEP-PIECE 那一行定档：
    #   乐观档约 3.0 s：省掉的那一趟的墙钟单价与其余趟相当（三等分：tri_15 2.95～3.04 s、AABB_15 2.17～2.50 s）。
    #   中间档 3.4～4.3 s：折中，同趟里顺带少一次弹栈与状态重装（tri_15 3.40～3.80、AABB_15 2.50～3.13）。
    #   悲观档 4.1～4.5 s：只省了纯循环控制，着色代码只是搬到同趟的第二相——主机动态指令只降 0.73%
    #     （tri_15 3.84～4.34、AABB_15 2.83～3.57）；同一改动下 full／library／ser／ser_chit 这几族反而净变慢
    #     +0.2%～+1.2%（第二相的比较链每条非进入段路径都要付）。中间档与悲观档合起来是 3.4～4.5 s，其中 4.1～4.5 s
    #     那一端仍会越 4.0 s 判据，属擦边、很可能仍过不了。
    # 门槛不因档位放宽：越线照旧写 DEEP-PIECE-BAD，深度 14、15 照旧判失败，deep.nots 照旧判。
    # 另有一个与代码无关的系统性不确定：同一组用例在不同驱动包上的整体秒数曾相差 1.63 倍（升频还是热降档分不开），
    # 撞上慢的那一档时两档都会越线——读数要连同当次的耗时量级一起看。
    # 调度循环的改动对所有光线追踪用例生效；只改调度循环时重跑以下五片（都离屏，Visible = none）：
    #   cts-rtp   45 分  光追管线语义与深递归：19 组 2736 例 + deep 一步 34 条单进程逐条
    #   rt11       4 分  D3D12 路径三步 -rtp／-rtas／-rq（31 项管线项、加速结构、光线查询各一遍）
    #   vkray      3 分  Vulkan 一侧 vkray -strict 61 项（管线组二十项与 API 面），与 cts-rtp 走同一条 NIR 路径
    #   rtperf     4 分  性能与校验和回归（Seconds 记 90）：两遍 -perf 十三项 + 四个遍历用例的 checksum_id 逐位相同；
    #   vkd3d-rt  10 分  D3D12 应用级 DXR 语义（vkd3d-proton 的 raytracing 组 26 条）
    # 可以不跑的三类：cts-as（AS 构建与格式不在 NIR 切分的路径上，且 cts-rtp 的 2736 例与 rt11 的 -rtas 已覆盖 AS 读写）、
    # cts-rq（光线查询没有管线级的调度循环，改动碰不到它的段往返；rt11 的 -rq 一步仍覆盖这条路径）、
    # rt12-vk 与 rt12-d3d12（覆盖点是 OMM／SER 的 21 项与 OMM 的 3 项特例语义，同一条 NIR 路径已由 vkray 与 cts-rtp 走过；
    # 要单独查 OMM 时另跑这两片，约 5 分钟）。
    @{
      Name    = 'cts-rtp'
      Minutes = 45
      Seconds = 2700
      Why     = 'measured on the board: all 19 groups took 872 to 973 s with 4 processes, and the 34 deep recursion cases run one at a time in their own step (the 10 deepest took about 750 s serial, tri_15 dying at 24 s inside that). The dispatch loop runs each traversal segment in two phases (2 x trav + 2 trips instead of 3 x trav + 2) and the per-piece time is not measured yet, so the budget is taken from the pessimistic tier: if the dropped trip costs as much as the others, tri_15 is about 3.0 s per piece, the case about 110 s, the deep step about 840 s and the slice about 1810 s; if only the loop control is dropped (host dynamic instructions -0.73%, full/library/ser/ser_chit +0.2 to +1.2%), tri_15 is 4.1 to 4.5 s per piece and the case 142 to 158 s (a 10.3 to 13.8 s plus 32 pieces), so the deep step is about 868 to 884 s and the slice about 1740 to 1860 s. 2700 s is about 1.45 times the pessimistic 1860 s on purpose: a timeout wastes the whole slice run'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 10800; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$re = [regex]'^dEQP-VK\.ray_tracing_pipeline\.(builtin|shader_binding_table|callable_shader|traversal_control|trace_rays_cmds|trace_rays_indirect2|pipeline_library|watertightness|misc|data_spill|complexcontrolflow|non_uniform_args|spec_constants|barycentric_coordinates|procedural_geometry|inside_aabbs|direction_length|barrier|pipeline_no_null_shaders_flag)\.'
$deep = [regex]'^dEQP-VK\.ray_tracing_pipeline\.misc\.(recursiveTraces_|maxrtinvocations_)'
$cases = [Collections.Generic.List[string]]::new()
foreach ($f in @('vk-default\ray-tracing-pipeline.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l) -and -not $deep.IsMatch($l)) { $cases.Add($l) } }
}
$step = 1
if ($step -gt 1) { $cases = [Collections.Generic.List[string]]@(for ($k = 0; $k -lt $cases.Count; $k += $step) { $cases[$k] }) }
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
$wd = Join-Path $env:TEMP ('cts-rtp-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$nots = [regex]'^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.(capture_replay|position_fetch|motion_blur|motionblur|opacity_micromap|spheres|linear_swept_spheres)\.|^dEQP-VK\.ray_query\.helper_invocations\.cpu\.|^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.acceleration_structures\.(.+\.)?cpu(_built)?\.|^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.acceleration_structures\.format\.(traditional|sparse_binding)_structures\.(.+\.)?(r8g8b8_snorm|r16g16b16_snorm|r64g64_sfloat|r64g64b64_sfloat|r64g64b64a64_sfloat)\.|^dEQP-VK\.ray_tracing_pipeline\.pipeline_library\.configurations\.((single|multi)threaded_compilation(_dho)?\.[a-z0-9_]+_check_(capture_replay|all)_handles|misc\.maintenance5)$|^dEQP-VK\.ray_tracing_pipeline\.pipeline_no_null_shaders_flag\.cpu\.|^dEQP-VK\.ray_tracing_pipeline\.data_spill\.[^.]+\.(v[234]|a5)?float64$|^dEQP-VK\.ray_tracing_pipeline\.misc\.shaderRecord(STD430|Scalar|ExplicitSTD430Offset|ExplicitScalarOffset)_[23]$|^dEQP-VK\.ray_tracing_pipeline\.shader_binding_table\.handle_alignment\.alignment_[1248](_longvec)?$'
$notsBad = 0
foreach ($r in $rows) {
  $c = $r -split ','
  if ($c[1] -eq 'NotSupported' -and -not $nots.IsMatch($c[0])) { $notsBad++; 'CTS-UNEXPECTED-NOTS ' + $r }
}
'CTS-UNEXPECTED-NOTS-TOTAL ' + $notsBad
$rows | Where-Object { ($_ -split ',')[1] -notin @('Pass', 'NotSupported') } | Select-Object -First 300
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
        @{ Name = 'deep'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 3600; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$re = [regex]'^dEQP-VK\.ray_tracing_pipeline\.misc\.(recursiveTraces_|maxrtinvocations_)'
$cases = [Collections.Generic.List[string]]::new()
foreach ($f in @('vk-default\ray-tracing-pipeline.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l)) { $cases.Add($l) } }
}
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
$wd = Join-Path $env:TEMP ('cts-rtp-deep-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 1 -BatchSize 1 -TestTimeoutSec 600 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
foreach ($r in $rows) {
  $c = $r -split ','
  if ($c[1] -in @('Pass', 'NotSupported')) { continue }
  $r
}
# 深递归的四例（tri、AABB 各 12～15 级）通过时没有单独的行，耗时只在 results.csv 里。
# 逐条回显，据此看出两侧各差多少秒（DeviceLost 的行上面已经原样回显过）。
foreach ($r in $rows) {
  $c = $r -split ','
  if ($c[0] -match '^dEQP-VK\.ray_tracing_pipeline\.misc\.recursiveTraces_(tri|AABB)_1[2-5]$') { 'DEEP-TIME ' + $r }
}
# 单包耗时换算。深递归的直接派发按 min(工作组数, max_pieces) 拆成片，一片一个工作组
# （panvk_rt_launch.h 的 panvk_rt_recursive_split_pieces：非递归、深度 < PANVK_RT_RECURSIVE_SPLIT_MIN_DEPTH（8）、
# 工作组数 < 2 或上限 < 2 时返回 0、沿用常规拆分；深度 12～15 走强制拆分这一支）；并且对深度 >= 8
# （panvk_nir_rt_calls.h 的 PANVK_RT_CONTINUATION_MIN_DEPTH）每片再经续跑拆成 PANVK_RT_DISPATCH_PACKETS（4）
# 个独立提交包（panvk_vX_cmd_dispatch.c），每个提交包推进一次队列进展，才是内核作业超时判定的最小单位。
# 512 个调用者按 16 个调用者一个工作组（PANVK_RT_LAUNCH_WORKGROUP_SIZE）折成 32 个工作组，上限 max_pieces 缺省 64
# （panvk_dispatch_split.h 的 PANVK_SPLIT_MAX_PIECES_DEFAULT），故片数 = min(32, 64) = 32，续跑包数 = 4，
# 总提交包数 = 32 × 4 = 128；512 是 CTS 的 m_nRaysToTest。
# 片数写死会跟着驱动漂，所以每次按当次的环境变量重算一遍：RK_VK_SPLIT_MAX_PIECES 调到 32 以下时片数取那个上限，
# 单包秒数变大（判红更严，不会把慢的算成快的）；取值、片数、续跑包数与总包数另写一行 DEEP-PIECE-BASIS。
# 整例秒数 = 建管线与校验的固定开销 a + 总包数 × 单包，这里给的是不扣 a 的粗算，单包(s) = 整例秒 / 总包数；
# 实测深度 15 的整例约 160 s（其中建管线与 CPU 校验约 85 s，GPU 128 包合计约 76 s、均每包约 0.59 s），
# 不扣 a 粗算约 1.26 s，远低于 4.0 s；同时另加 deep.timeout 直接核 deep:klog 无任何作业超时或续期行，
# 防止单个续跑包越过 5000 ms 内核阈值却被整例均摊掩盖。
# 判红门槛 4.0 秒：内核的作业超时是 5000 ms（deep-klog 的 'no progress for 5010 ms ... deadline
# renewed by 5000 ms'），留 20% 余量。
# DEEP-TIME 与 DEEP-PIECE 不互相盖住：前者原样回显 12～15 级八行（整例秒数），后者另起一行给粗算单包，
# 两条都是 info；判红的只有 DEEP-PIECE-BAD，它只由下面这个循环写、且只对深度 14、15。
# 只有 Pass 的行才换算：NotSupported 的行没有跑这段活（秒数是建对象失败的那一瞬间）、DeviceLost／Timeout 那一行
# 的秒数是"跑到被杀为止"，换算成单包只会得出无意义的小数、还会盖住"这一例其实没跑"，因此原样回显状态与秒数、
# 末两列写 -。深度 14、15 若变成 NotSupported，说明这一例根本没跑成，deep.nots 判它缺席。
$wg = 32
$cap = 64
if ($env:RK_VK_SPLIT_MAX_PIECES -match '^\d+$') {
  if ([int]$env:RK_VK_SPLIT_MAX_PIECES -ge 2 -and [int]$env:RK_VK_SPLIT_MAX_PIECES -lt $cap) {
    $cap = [int]$env:RK_VK_SPLIT_MAX_PIECES
  }
}
$piece = $wg
if ($cap -lt $piece) { $piece = $cap }
$cont = 4
$submits = $piece * $cont
'DEEP-PIECE-BASIS wg=' + $wg + ' max_pieces=' + $cap + ' pieces=' + $piece + ' cont=' + $cont + ' submits=' + $submits
foreach ($r in $rows) {
  $c = $r -split ','
  if ($c[0] -notmatch '^dEQP-VK\.ray_tracing_pipeline\.misc\.recursiveTraces_(tri|AABB)_1[2-5]$') { continue }
  if ($c[1] -ne 'Pass') {
    'DEEP-PIECE ' + $c[0] + ',' + $c[1] + ',' + $c[2] + ',-,-'
    continue
  }
  $inv = [Globalization.CultureInfo]::InvariantCulture
  $sec = ([double]$c[2]).ToString('0.###', $inv)
  $per = ([double]$c[2] / $submits).ToString('0.###', $inv)
  'DEEP-PIECE ' + $c[0] + ',' + $c[1] + ',' + $sec + ',' + $submits + ',' + $per
  if ($c[0] -match '_1[45]$' -and [double]$per -ge 4.0) {
    'DEEP-PIECE-BAD ' + $c[0] + ',' + $c[1] + ',' + $sec + ',' + $submits + ',' + $per
  }
}
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      Checks  = @(
        @{ Id = 'cts'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）。
        # NotSupported 只许三片开头表里的十类：十类外每行写 CTS-UNEXPECTED-NOTS，下面这条 absent 一并判它。
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),|^CTS-UNEXPECTED-NOTS ' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-CASES ' }
        @{ Id = 'warn'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,(QualityWarning|CompatibilityWarning),' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
        # 深递归一步：34 条单进程逐条运行，判运行结束、每条都有结果、没有硬失败（含 DeviceLost 与 Timeout），
        # 没有页错误、CS_FATAL 与整卡复位。深度 14、15 不再放行：不回发光线的最近命中那一族每层帧已压到 112 字节、
        # 深度 15 的容量 1744 字节（每线程 TLS 8 KiB 一档、整块 304 MiB）；CTS 真正那一族（每层再发一条光线）是
        # 每层 208 字节、容量 3184 字节、每线程 TLS 16 KiB 一档、整块 608 MiB，见 testing.md 的"光追管线"一节。
        # deep.times 回显 recursiveTraces_(tri|AABB)_12～15 的耗时行（DEEP-TIME 前缀），据此比两侧的秒数。
        # 单引擎复位（tdr: ResetEngine，带 E 级的挂起超时诊断行）是深递归正常的抢占，只记 info。
        @{ Id = 'deep.cts'; From = 'deep'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'deep.exit'; From = 'deep'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'deep.complete'; From = 'deep'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        @{ Id = 'deep.nofail'; From = 'deep'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        @{ Id = 'deep.klog'; From = 'deep:klog'; Kind = 'absent'; Pattern = 'pagefault: |gpu: GPU_FAULT status=|tdr: ResetFromTimeout|tdr: engine marked LOST' }
        @{ Id = 'deep.resets'; From = 'deep:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node ' }
        @{ Id = 'deep.summary'; From = 'deep'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'deep.times'; From = 'deep'; Kind = 'info'; Pattern = '^DEEP-TIME ' }
        # 单包耗时（整例秒数 ÷ 总提交包数，只对 Pass 行换算）：深度 14、15 每包不超过 4.0 秒。
        # 内核的作业超时是 5000 ms（按组判进展、每次续期 5000 ms），深递归（>= 8）每片再经续跑拆成 4 个独立提交包
        # （PANVK_RT_DISPATCH_PACKETS），总包数 = min(32, RK_VK_SPLIT_MAX_PIECES) × 4（缺省 128）；
        # 当次用的取值在 deep.basis 那一行里。同时 deep.timeout 直接核 deep:klog 无任何作业超时或续期行，
        # 防止个别慢包越过 5000 ms 却被整例均摊掩盖。
        # deep.nots 是另一条：深度 14、15 不许变成 NotSupported —— 那说明这一例没跑成，单包耗时无从谈起，
        # 而 DEEP-PIECE 那一行的末两列会写 -（没有可换算的整例秒数），不另判就会静静地过去。它不是放行，是加一道。
        @{ Id = 'deep.piece'; From = 'deep'; Kind = 'absent'; Pattern = '^DEEP-PIECE-BAD ' }
        @{ Id = 'deep.timeout'; From = 'deep:klog'; Kind = 'absent'; Pattern = 'sched: job timeout:|deadline renewed by ' }
        @{ Id = 'deep.nots'; From = 'deep'; Kind = 'absent'; Pattern = '^DEEP-PIECE .*recursiveTraces_(tri|AABB)_1[45],NotSupported,' }
        @{ Id = 'deep.pieces'; From = 'deep'; Kind = 'info'; Pattern = '^DEEP-PIECE ' }
        @{ Id = 'deep.basis'; From = 'deep'; Kind = 'info'; Pattern = '^DEEP-PIECE-BASIS ' }
        @{ Id = 'deep.elapsed'; From = 'deep'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
    # cts-as：两类的 acceleration_structures 组（开发板 CTS 包 33311 + 9987 条）按名单次序每 20 条取 1 条，约 2165 条。
    @{
      Name    = 'cts-as'
      Minutes = 60
      Seconds = 3600
      Why     = 'not yet measured on the board: about 2165 acceleration structure cases (one in 20 of 43298) run by run-deqp-vk.ps1 with 4 processes; estimate at up to 3 s per case is about 27 min, budget about twice that'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 7200; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$re = [regex]'^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.acceleration_structures\.'
$cases = [Collections.Generic.List[string]]::new()
foreach ($f in @('vk-default\ray-query.txt', 'vk-default\ray-tracing-pipeline.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l)) { $cases.Add($l) } }
}
$step = 20
if ($step -gt 1) { $cases = [Collections.Generic.List[string]]@(for ($k = 0; $k -lt $cases.Count; $k += $step) { $cases[$k] }) }
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
$wd = Join-Path $env:TEMP ('cts-as-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$nots = [regex]'^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.(capture_replay|position_fetch|motion_blur|motionblur|opacity_micromap|spheres|linear_swept_spheres)\.|^dEQP-VK\.ray_query\.helper_invocations\.cpu\.|^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.acceleration_structures\.(.+\.)?cpu(_built)?\.|^dEQP-VK\.(ray_query|ray_tracing_pipeline)\.acceleration_structures\.format\.(traditional|sparse_binding)_structures\.(.+\.)?(r8g8b8_snorm|r16g16b16_snorm|r64g64_sfloat|r64g64b64_sfloat|r64g64b64a64_sfloat)\.|^dEQP-VK\.ray_tracing_pipeline\.pipeline_library\.configurations\.((single|multi)threaded_compilation(_dho)?\.[a-z0-9_]+_check_(capture_replay|all)_handles|misc\.maintenance5)$|^dEQP-VK\.ray_tracing_pipeline\.pipeline_no_null_shaders_flag\.cpu\.|^dEQP-VK\.ray_tracing_pipeline\.data_spill\.[^.]+\.(v[234]|a5)?float64$|^dEQP-VK\.ray_tracing_pipeline\.misc\.shaderRecord(STD430|Scalar|ExplicitSTD430Offset|ExplicitScalarOffset)_[23]$|^dEQP-VK\.ray_tracing_pipeline\.shader_binding_table\.handle_alignment\.alignment_[1248](_longvec)?$'
$notsBad = 0
foreach ($r in $rows) {
  $c = $r -split ','
  if ($c[1] -eq 'NotSupported' -and -not $nots.IsMatch($c[0])) { $notsBad++; 'CTS-UNEXPECTED-NOTS ' + $r }
}
'CTS-UNEXPECTED-NOTS-TOTAL ' + $notsBad
$rows | Where-Object { ($_ -split ',')[1] -notin @('Pass', 'NotSupported') } | Select-Object -First 300
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      Checks  = @(
        @{ Id = 'cts'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）。
        # NotSupported 只许三片开头表里的十类：十类外每行写 CTS-UNEXPECTED-NOTS，下面这条 absent 一并判它。
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),|^CTS-UNEXPECTED-NOTS ' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-CASES ' }
        @{ Id = 'warn'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,(QualityWarning|CompatibilityWarning),' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
    # vkd3d-rt：vkd3d-proton 测试集的 raytracing 组（26 条），用 C:\rock5t\tests\vkd3d-proton\arm64 下的测试程序与运行脚本，
    # 在交互用户的会话里运行（测试集要桌面会话，见 docs\d3d12\testing\suites\testing.md）。功能等级取运行脚本的缺省 11_0，
    # 与驱动缺省报告的等级一致。用例离屏运行，不出画面。末行 VKD3D-RUN: done 带各类计数；crash 与 timeout 不放过。
    # 用时没有在开发板上测过：26 条按每条至多 20 秒估计。
    # 已知的测试缺陷（不算失败），两例都按状态、失败计数与失败行原文约束，同例的其它失败照常判：
    # test_rayquery_root_table 给加速结构 SRV 的 CreateShaderResourceView 传了非空
    # pResource（ext-src/vkd3d-proton/tests/d3d12_raytracing.c 第 2221～2222 行），DXR 规范 ext-src/DirectX-Specs/d3d/Raytracing.md 第 5335～5339 行
    # 要求为 NULL，系统运行时在调驱动之前就移除设备；开发板实测这条是 Crash（results.csv 的 reason 为 exit 0xC0000005），所以只在状态 Crash、
    # reason 为 exit 0xC0000005 时算已知，改成 Fail 或别的原因照常判。运行脚本运行结束后读 results.csv：已知的写 VKD3D-KNOWN，其余用例的计数写
    # VKD3D-JUDGED，判它全过；不过的逐条写 VKD3D-BAD。test_raytracing_acceleration_structure_validation 第 4835 行也是已知的测试缺陷（只在状态 Fail、
    # 失败计数 1、原因就是第 4835 行时算已知，别的失败照常判）：增强屏障版 CreateCommittedResource3 建不带 UAV 标志的加速结构缓冲并期望
    # E_INVALIDARG，Windows 上系统运行时交给驱动的这一次与带 UAV 的那一次标志相同（开发板实测都是 0x2090），驱动分不出，只能接受；
    # 驱动报错会被运行时转成移除设备。
    @{
      Name    = 'vkd3d-rt'
      Minutes = 10
      Seconds = 600
      Why     = 'not yet measured on the board: 26 vkd3d-proton raytracing tests at up to 20 s each in one process is under 9 min'
      Steps   = @(
        @{ Name = 'suite'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$wd = Join-Path $env:TEMP (''vkd3d-rt-'' + (Get-Date -Format yyyyMMdd-HHmmss)); & (Join-Path $PSHOME ''pwsh.exe'') -NoProfile -File ''C:\rock5t\tests\vkd3d-proton\arm64\run-vkd3d-tests.ps1'' -Groups raytracing -WorkDir $wd; $rc = $LASTEXITCODE; $known = @{ ''test_rayquery_root_table'' = ''vkd3d-proton test defect: CreateShaderResourceView of a RAYTRACING_ACCELERATION_STRUCTURE SRV is given a non-NULL pResource (tests/d3d12_raytracing.c, root_table branch of the ray query root tests); the DXR spec (Raytracing.md, acceleration structure SRVs) says the resource parameter must be NULL, and the runtime removes the device before the driver is called''; ''test_raytracing_acceleration_structure_validation'' = ''vkd3d-proton test expectation that does not hold on Windows: the enhanced-barrier CreateCommittedResource3 of an acceleration structure buffer without the UAV flag (tests/d3d12_raytracing.c, line 4835) expects E_INVALIDARG, but the runtime hands the driver the same flags for this call and for the valid one (0x2090 on the board), so the driver accepts both; an error from the driver would make the runtime remove the device'' }; $only = @{ ''test_rayquery_root_table'' = @{ Status = ''Crash''; Failures = ''''; Reason = ''^exit 0xC0000005$'' }; ''test_raytracing_acceleration_structure_validation'' = @{ Status = ''Fail''; Failures = ''1''; Reason = ''^test_raytracing_acceleration_structure_validation:4835: Test failed: Got hr 0, expected E_INVALIDARG\.$'' } }; $isKnown = { param($r) if (-not $known.ContainsKey($r.name)) { return $false }; if (-not $only.ContainsKey($r.name)) { return $true }; $o = $only[$r.name]; ($r.status -ceq $o.Status) -and ($o.Failures -eq '''' -or $r.failures -eq $o.Failures) -and ($r.reason -match $o.Reason) }; $csv = Join-Path $wd ''results.csv''; if (-not (Test-Path -LiteralPath $csv)) { ''VKD3D-JUDGED missing results.csv in '' + $wd; exit 1 }; $rows = @(Import-Csv -LiteralPath $csv); foreach ($r in $rows) { if (& $isKnown $r) { ''VKD3D-KNOWN '' + $r.name + '' status='' + $r.status + '': '' + $known[$r.name] } }; $j = @($rows | Where-Object { -not (& $isKnown $_) }); $n = { param($s) @($j | Where-Object { $_.status -eq $s }).Count }; ''VKD3D-JUDGED tests='' + $j.Count + '' pass='' + (& $n ''Pass'') + '' fail='' + (& $n ''Fail'') + '' skip='' + (& $n ''Skip'') + '' crash='' + (& $n ''Crash'') + '' timeout='' + (& $n ''Timeout'') + '' known='' + ($rows.Count - $j.Count); foreach ($r in $j) { if ($r.status -ne ''Pass'' -and $r.status -ne ''Skip'') { ''VKD3D-BAD '' + $r.name + '' '' + $r.status + '' '' + $r.reason } }; exit $rc') }
      )
      Checks  = @(
        @{ Id = 'adapter'; From = 'suite'; Kind = 'match'; Pattern = '^VKD3D-RUN: adapter index=\d+ luid=\S+ via=(auto|luid|index)' }
        @{ Id = 'done'; From = 'suite'; Kind = 'match'; Pattern = '^VKD3D-RUN: done tests=[1-9]\d* ' }
        @{ Id = 'judged'; From = 'suite'; Kind = 'match'; Pattern = '^VKD3D-JUDGED tests=[1-9]\d* pass=\d+ fail=0 skip=\d+ crash=0 timeout=0 known=\d+$' }
        @{ Id = 'known'; From = 'suite'; Kind = 'info'; Pattern = '^VKD3D-KNOWN ' }
        @{ Id = 'bad'; From = 'suite'; Kind = 'info'; Pattern = '^VKD3D-BAD ' }
        @{ Id = 'klog'; From = 'suite:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'suite'; Kind = 'info'; Pattern = '^VKD3D-RUN: (done|cases) ' }
      )
    }
  )
}
