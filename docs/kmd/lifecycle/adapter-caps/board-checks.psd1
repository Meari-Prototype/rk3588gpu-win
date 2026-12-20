# 适配器能力报告的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 两个切片都整板重启，不用 restart-gpu：`qai: type … in … out … -> 0x…` 每个驱动加载只写一次（driver/qai.c 的
# RkgQaiLogFirst 用一张静态去重表，StopDevice 不清它），restart-gpu 重来一遍不会写这些行；整板重启后驱动重新加载，
# 重启之后的启动查询行才在日志里。DRIVERCAPS 的两行细节（misc caps、pointer caps）每次查询都写，重启设备也够，但
# 与启动行放在同一次加载的日志里，读数出自同一份代码。
# 两个切片都不出画面（探针只建设备、发 Escape），不需要人在场；整板重启会黑屏约 1～2 秒再回来。
#
# Paths 取本模块自己的一处实现与纯函数所在的两个文件：driver/qai.c 逐类型应答，driver/ddilevel.h 定能力位与
# 类型 34～46 的回答方式。诊断计数、显示开关等文件归各自的模块，改动它们不需要跑本模块的切片。
@{
  Schema  = 2
  Module  = 'KMD-LC-CAPS'
  Title   = 'Adapter capability queries: the capability bits and the query counts on the board'
  Minutes = 6
  Visible = 'none'
  Paths   = @('driver/qai.c', 'driver/ddilevel.h')
  Slices  = @(
    # 能力位与启动序列：整板重启后读本驱动内核日志里的启动查询行与 DRIVERCAPS 细节行，再运行 kmtprobe counters
    # 读诊断 Escape 0xE01 的查询计数表。判据照 testing.md：五类启动查询返回 0，逐类型的入出字节数等于结构大小，
    # 没有 0xC00000BB 以外的失败码，显示路径下 16 与 20 返回 0，MiscCaps 位 0（SupportContextlessPresent）为 1，
    # 必问项在计数表里非 0，未知类型只有 47。
    # 入出字节数：级别 30 的 DRIVERCAPS 592 字节、PHYSICALADAPTERCAPS 32 字节，其余取 reference.md 第 1 节的
    # 结构大小；HISTORYBUFFERPRECISION 的输出是每节点 4 字节，期望值由同一次开机的节点数一行（vdec: nodes N）推出：
    # 节点数随视频开关与上电结果在 1 到 RKG_VID_NODE_COUNT_MAX 之间变（12-07 实测 4 个节点，out 16）。两行没有共同的键，
    # 按日志级别 I 连接。
    # 必问项是启动序列与显示路径查的 13 个类型（1、10、11、13、14、15、16、20、24、25、26、27、29）。
    @{
      Name   = 'caps-base'
      # 开发板实测 151.4 s（30.0.1207.336，含一次整板重启）。
      Seconds = 180
      Why    = 'diagnostic: the capability query counters and the vdec node line are written only while the driver starts, so the slice reboots the board once before reading the escape counters (151.4 s measured on 30.0.1207.336)'
      Steps  = @(
        @{ Name = 'boot'; Action = 'reboot' }
        @{ Name = 'counters'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('counters'); TimeoutSec = 60; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'vn'; From = 'boot:klog'; Pattern = '\] (?<lv>I) vdec: nodes (?<nodes>\d+) ' }
        @{ Name = 'hb'; From = 'boot:klog'; Join = 'vn'; On = 'lv'
          Pattern = '\] (?<lv>I) qai: type 10 \(HISTORYBUFFERPRECISION\) in 4 out (?<out>\d+) -> 0x00000000' }
      )
      Checks = @(
        # 装的是 base 档：载入行的版本是 30.*、接口级别 3.0。
        @{ Id = 'boot.level'; From = 'boot:klog'; Kind = 'match'; Pattern = '\] I rk3588gpu 30\.\S+ loaded \(WDDM 3\.0 ' }
        # 五类启动查询返回 0，同时核入出字节数。
        @{ Id = 'qai.1'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 1 \(DRIVERCAPS\) in 0 out 592 -> 0x00000000' }
        @{ Id = 'qai.15'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 15 \(PHYSICALADAPTERCAPS\) in 4 out 32 -> 0x00000000' }
        @{ Id = 'qai.13'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 13 \(GPUMMUCAPS\) in 4 out 24 -> 0x00000000' }
        @{ Id = 'qai.14'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 14 \(PAGETABLELEVELDESC\) in 4 out 20 -> 0x00000000' }
        @{ Id = 'qai.11'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 11 \(QUERYSEGMENT4\) in 4 out 40 -> 0x00000000' }
        # 启动序列里的其余类型，入出字节数同样按结构大小。
        @{ Id = 'qai.29'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 29 \(WDDMDEVICECAPS\) in 4 out 4 -> 0x00000000' }
        @{ Id = 'qai.26'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 26 \(ADAPTERPERFDATA_CAPS\) in 4 out 28 -> 0x00000000' }
        @{ Id = 'qai.27'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 27 \(GPUVERSION\) in 4 out 128 -> 0x00000000' }
        @{ Id = 'qai.10'; ForEach = 'hb'; Kind = 'value'; Value = '{out}'; Equals = '4*{nodes}' }
        # 显示路径的两项；返回 0 才能建显示对象，否则系统在事件 549 停下。
        @{ Id = 'qai.16'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 16 \(DISPLAY_DRIVERCAPS_EXTENSION\) in 0 out 4 -> 0x00000000' }
        @{ Id = 'qai.20'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 20 \(DISPLAYID_DESCRIPTOR\) in 4 out 16 -> 0x00000000' }
        # 47 是唯一被容忍的未知类型，返回 0xC00000BB 并进未知类型表。
        @{ Id = 'qai.47'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: type 47 \(64BITONLYCAPS\) in 0 out 4 -> 0xc00000bb' }
        # 启动序列里没有 0xC00000BB 以外的失败码；24、25、26 的 0xc00000bb 由回归脚本容忍，这里同样是允许值。
        @{ Id = 'qai.statuses'; From = 'boot:klog'; Kind = 'absent'; Pattern = 'qai: type \d+ \([^)]*\) in \d+ out \d+ -> 0x(?!00000000|c00000bb)' }
        # MiscCaps 位 0 为 1（显示变体实现了 DxgkDdiPresent）；DRIVERCAPS 的细节行每次查询都写。
        @{ Id = 'caps.misc0'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: DRIVERCAPS preemption granularity[^\n]*misc caps 0x[0-9a-f]{7}[13579bdf]' }
        @{ Id = 'caps.ctxless'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: DRIVERCAPS flip/mpo items: [^\n]*SupportContextlessPresent 1( |$)' }
        # 查询计数表：必问项都非 0。
        @{ Id = 'counts.result'; From = 'counters'; Kind = 'probe-result' }
        @{ Id = 'counts.1'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[1\]=[1-9]' }
        @{ Id = 'counts.10'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[10\]=[1-9]' }
        @{ Id = 'counts.11'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[11\]=[1-9]' }
        @{ Id = 'counts.13'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[13\]=[1-9]' }
        @{ Id = 'counts.14'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[14\]=[1-9]' }
        @{ Id = 'counts.15'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[15\]=[1-9]' }
        @{ Id = 'counts.16'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[16\]=[1-9]' }
        @{ Id = 'counts.20'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[20\]=[1-9]' }
        @{ Id = 'counts.24'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[24\]=[1-9]' }
        @{ Id = 'counts.25'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[25\]=[1-9]' }
        @{ Id = 'counts.26'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[26\]=[1-9]' }
        @{ Id = 'counts.27'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[27\]=[1-9]' }
        @{ Id = 'counts.29'; From = 'counters'; Kind = 'match'; Pattern = 'qai\[29\]=[1-9]' }
        # 未知类型表只有 47。
        @{ Id = 'counts.unknown47'; From = 'counters'; Kind = 'match'; Pattern = 'unknown_qai type=47 count=[1-9]' }
        @{ Id = 'counts.unknown'; From = 'counters'; Kind = 'absent'; Pattern = 'unknown_qai type=(?!47 )' }
        # 整个切片的这一次加载没有 E 级的驱动日志行，也没有页错误与超时恢复事件。
        @{ Id = 'boot.clean'; From = 'boot:klog'; Kind = 'klog-clean' }
        @{ Id = 'counters.clean'; From = 'counters:klog'; Kind = 'klog-clean' }
      )
    }
    # 级别 32 的能力位：34、35 第一次被问时回 success（40 位物理地址、没有 IOMMU）；36～46 若被问回不支持并写原因，
    # 且不进未知类型表；MiscCaps 位 8（CursorDoesNotSupportXorBlendWithMultiPlaneOverlay）为 1，前提是同一次日志有
    # report 了硬件光标的那一行（pointer caps 0x7，本板第一个口报了硬件光标）。
    # 系统不一定问 34～46：driver/qai.c 的记录是级别 30 的包上一次也没问过，所以这几类的行只记录；判据是“被问时”
    # 的取值，用 absent 判反例：34、35 被问却回了失败，36～46 被问却回了 success 或进了未知表，都判不通过。
    # Package = 'wddm32'：位 8 只在级别 32 的包里写，3.1/3.2 的新类型也只有这一档的系统才会问。需使用对应档位的驱动包运行，
    # 测完后装回基线包。
    @{
      Name    = 'caps-level32'
      Package = 'wddm32'
      Seconds = 240
      Why     = 'diagnostic (level-32 capability bits): measured on the board: 147.7 s in all on package 32.0.1207.803 and 187.5 s on 32.26.1213.2035; the boot step reboots the board and waits 65 s for Windows and the session 1 logon, then the boot kernel log read (72194 lines) and the counters step'
      Steps   = @(
        @{ Name = 'boot'; Action = 'reboot' }
        @{ Name = 'counters'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('counters'); TimeoutSec = 60; KernelLog = $true }
      )
      Checks  = @(
        # 装的是 wddm32 档：载入行版本是 32.*，DRIVERCAPS 的 WDDMVersion 是 0x3200。
        @{ Id = 'boot.level'; From = 'boot:klog'; Kind = 'match'; Pattern = '\] I rk3588gpu 32\.\S+ loaded \(WDDM 3\.2 ' }
        @{ Id = 'caps.version'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: DRIVERCAPS flip/mpo items: WDDMVersion 0x3200' }
        # 34、35 被问时必须成功。成功行的原文写 40 位物理地址上限与三项都不支持，只记录。
        @{ Id = 'qai.34nofail'; From = 'boot:klog'; Kind = 'absent'; Pattern = 'qai: type 34 \(PHYSICAL_MEMORY_CAPS\) in \d+ out \d+ -> 0x' }
        @{ Id = 'qai.35nofail'; From = 'boot:klog'; Kind = 'absent'; Pattern = 'qai: type 35 \(IOMMU_CAPS\) in \d+ out \d+ -> 0x' }
        @{ Id = 'qai.34'; From = 'boot:klog'; Kind = 'info'; Pattern = 'qai: type 34 \(PHYSICAL_MEMORY_CAPS\) in \d+ out \d+ -> success: GPU physical address is 40 bits, highest visible address 0xFFFFFFFFFF' }
        @{ Id = 'qai.35'; From = 'boot:klog'; Kind = 'info'; Pattern = 'qai: type 35 \(IOMMU_CAPS\) in \d+ out \d+ -> success: no IOMMU isolation, no DMA remapping, no GPU VA IOMMU' }
        # 36～46 被问时必须回 0xC00000BB 并写原因；回 success 或回别的失败码都判不通过。
        @{ Id = 'qai.36-46nofail'; From = 'boot:klog'; Kind = 'absent'; Pattern = 'qai: type (3[6-9]|4[0-6]) \([^)]*\) in \d+ out \d+ -> 0x(?!c00000bb)' }
        @{ Id = 'qai.36-46nosuccess'; From = 'boot:klog'; Kind = 'absent'; Pattern = 'qai: type (3[6-9]|4[0-6]) \([^)]*\) in \d+ out \d+ -> success' }
        @{ Id = 'qai.36-46'; From = 'boot:klog'; Kind = 'info'; Pattern = 'qai: type (3[6-9]|4[0-6]) \([^)]*\) in \d+ out \d+ -> 0xc00000bb: ' }
        # 3.1/3.2 的已知类型不进未知类型表。
        @{ Id = 'counts.newtypes'; From = 'counters'; Kind = 'absent'; Pattern = 'unknown_qai type=(3[4-9]|4[0-6]) ' }
        # 位 8 与前提行：报告了硬件光标时这一位为 1。
        @{ Id = 'caps.pointer'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: DRIVERCAPS pointer caps 0x7, max \d+x\d+ \(hardware cursor on port 0\)' }
        @{ Id = 'caps.misc8'; From = 'boot:klog'; Kind = 'match'; Pattern = 'qai: DRIVERCAPS preemption granularity[^\n]*misc caps 0x[0-9a-f]{5}[13579bdf][0-9a-f]{2}' }
        @{ Id = 'counts.result'; From = 'counters'; Kind = 'probe-result' }
        @{ Id = 'boot.clean'; From = 'boot:klog'; Kind = 'klog-clean' }
        @{ Id = 'counters.clean'; From = 'counters:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
