# gpudiag.ps1：板上诊断工具——WDDM 驱动经 D3DKMT Escape 给 rk3588gpu.sys 发诊断码（契约 driver\rk3588gpu_wddm.h，信封 abi 4 = RKGPU_WDDM_ABI_VERSION），
# KMDF 驱动经 \\.\rk3588gpu 发 IOCTL（契约 driver\rk3588gpu_ioctl.h，ABI 1）；解码打印并记日志。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-DIAG
<#
.SYNOPSIS
  rk3588gpu 诊断与手动推进工具（PowerShell 7 64 位，管理员；SSH 里 meari 已是管理员会话）。
  0xE04 DISP_LINK 的出参长度由 -OutLen 指定：0（缺省）= 自动先要第 2 版的 392 B，272 = 只给第 1 版的容量，392 = 钉死第 2 版。

.DESCRIPTION
  调用：pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 <命令> [参数] [开关]
  只有 <命令> 和其后的参数是位置参数，其余一律写 -名字（[CmdletBinding(PositionalBinding = $false)]；
  rtwdiag 当年 "monitor 36" 把 36 绑到 -DwellMs 上的坑，这里不会再出现）。数字可写十进制或 0x 十六进制。

  传输（第一次要发请求时自动选）：
    WDDM 驱动（设备在 Display/ComputeAccelerator 类）：D3DKMT 序列——EnumAdapters2 → 认我们的适配器（QAI
      UMDRIVERPRIVATE 应答头 magic 'QKGR' = 0x514B4752，退回 DRIVER_DESCRIPTION 含 RK3588/Mali；自动认时跳过 ADAPTERTYPE
      render=0（display-only，如 rk3588disp）与 soft=1 的适配器、qai-magic 优先；-AdapterLuid 可手指）→
      每个请求 OpenAdapterFromLuid → CreateDevice → Escape → DestroyDevice → CloseAdapter（不长期持有句柄）。
      缓冲 = 32 B 信封 rkgpu_esc_hdr（'RKG2'、abi 4、code = 原功能号）+ KMDF 的 IOCTL 结构；KMDF 风格码 args_size 入 = 入参
      大小、出 = 写出字节数。管理级（0x800 段、ENGINE_CTL）与渲染级（0xC00 段、0xE01）一律带 hDevice，
      0xE00 回环、0xE03 DISP_STATE 与 0xE08 VIDEO_STATE 不带（公开级）；管理级要 elevated（不是会回 EACCES）；Level 2 码置 HardwareAccess。
    KMDF 驱动（回退包，设备在 System 类）：找不到 WDDM 适配器而 \\.\rk3588gpu 打得开时，退回 KMDF 的
      CreateFileW + DeviceIoControl（install-gpu.ps1 切换前会用新包的 gpudiag 对正在跑的 KMDF 驱动做 state / power off）。
    state 的第一行 transport 说明这次走的是哪条。

  WDDM 驱动下的差别：
    power / reset / l2 / fw load|start|stop|unload：驱动恒回 EOPNOTSUPP（电源/固件归 dxgkrnl 的 StartDevice/SetPowerState，
      码表里没有它）；命令保留，只发一次码确认 EOPNOTSUPP 并提示用 pnputil /restart-device 或 engine，退出码 1。
    bringup：StartDevice 已上电、装固件、启动 MCU；这里只在引擎 OFF 时补 engine start。
    irqtest：前后各读一次 0xE01 计数，判据 = 该路 isr_claimed 增量 ≥ 1（驱动不因引擎在运行而拒绝）且
      LatencyUs ≤ 50 ms；NotOurs 是适配器级计数（下标 0），各路之后单独报一行，增量 > 4 记 WARN、
      不影响退出码。
    ping / acpi：引擎 READY 时驱动拦下（Step = STATE），要先 engine stop。
    write / wphys：引擎运行时驱动拒绝（status INVALID_DEVICE_STATE），要先 engine stop。
    Level 2 码（read/regs/rphys/irqtest/ping/as0/mcu/acpi/engine ctl）在驱动里等 CtlLock 最多 2 s，取不到回 DEVICE_BUSY；慢时日志里有耗时。

  命令（括号里是对应的码；"查询"失败时请求本身失败（IOCTL：DeviceIoControl 失败；Escape：信封 status 非 0），
  "操作"的结果在 RK3588GPU_RESULT / rkgpu_esc_result 里）：
    state                         GET_STATE：版本、HwState、MMIO、三个中断（GSIV/向量/IRQL/计数）、PMU 四个寄存器、池/页表/固件/MCU、最后一次操作
    powercycle [off_ms] [wait_ms]  0x813 POWER_CYCLE：管理级 + Level 2，需 Parameters\PowerCycleTest = 1。
                                  模式 2 等组件 0 进入 F1 后发一次温电源循环，不提交作业；off_ms 缺省 100（0～500），
                                  wait_ms 缺省 600（0～60000），其它模式直接发送。
    pmu                           READ_PHYS 读 P0 快照列出的 PMU1/CRU 寄存器并解码（常开域，任何时候都安全）
    log [-Follow] [-All] [-Tail n] [-Saved] [-Kernel]
                                  GET_LOG：缺省只打印上次 log 之后的新内容（位置存 <LogDir>\.logpos）；-All 从环里最老的开始；
                                  -Tail n 只打印最后 n 行（不改 .logpos）；-Follow 一直跟（Ctrl+C 退出，每轮重新开句柄）；
                                  -Saved 读服务键子键里的 SavedLog（驱动写在持久状态键）；-Kernel 读写穿文件 rk3588gpu-kernel.log 的尾部（设备不在时用）
    read <off> [count]            READ_REG：GPU MMIO（偏移相对 0xFB000000），按"偏移 = 值  寄存器名"打印
    write <off> <val> [-NoRead]   WRITE_REG：打印写前/写后值
    regs                          READ_REG 读一组常用寄存器（ID、三组 INT、MCU、AS0、L2…）
    rphys <phys> [count]          READ_PHYS（别名 peek）：只限 PMU1 0xFD8D8000+0x400、CRU 0xFD7C0000+0x1000 两个窗口
                                  （0x811 也接受 VOP2 主窗前 0x2000 字节，见下面的 vop2 命令）
    wphys <phys> <val> [-NoRead]  WRITE_PHYS（别名 poke）：同上窗口；Rockchip 寄存器高 16 位是写使能，值按原样写
    （下面 power / reset / l2 / fw 四类只对 KMDF 驱动有效；WDDM 驱动恒回 EOPNOTSUPP，见上"WDDM 驱动下的差别"）
    power on [-Acpi] [-Force] [-SkipAcpi]
                                  POWER_ON：缺省驱动直接写 PMU/CRU（P0～P5）；-Acpi 置 RK3588GPU_F_USE_ACPI，
                                  改走 SSDT 的 CKDV(5)/CLKE/PWON；-Force 置 RK3588GPU_F_FORCE（跳过 PMU/CRU 前置检查，可能挂总线；
                                  特征值不符只警告）；-SkipAcpi 置 RK3588GPU_F_SKIP_ACPI（不跑任何上电序列，电源已用 wphys/acpi 手动开好）
    power off [-Acpi] [-SkipAcpi] POWER_OFF（任何状态都可以，必要时驱动先停 MCU、复位；下电走与上电相同的路径）
    reset [soft|hard] [-Hard] [-Irq] [-TimeoutMs n]
                                  RESET：缺省软复位、轮询 GPU_INT_RAWSTAT（RK3588GPU_F_POLL）；-Irq 改为等中断
    l2 on|off [-TimeoutMs n]      L2_POWER
    irqtest [job|mmu|gpu|all] [-TimeoutMs n]
                                  IRQ_TEST：缺省 all（依次 job、mmu、gpu）；WDDM 驱动下前后各读 0xE01，判据 = 该路 isr_claimed
                                  增量 ≥ 1 且延迟 ≤ 50 ms，适配器级 NotOurs 单列（> 4 WARN，
                                  不影响退出码）；-TimeoutMs 0 = 驱动上限 500 ms
    fw load [path] [-AnyImage]    FW_LOAD：缺省 C:\rock5t\firmware\mali_csffw.bin；发送前核对 sha256 = a27847ea…2405b，
                                  不符拒绝（-AnyImage 跳过核对）
    fw start [-Irq] [-TimeoutMs n] FW_START：缺省轮询 JOB_INT_RAWSTAT bit31；-Irq 改为等中断
    fw stop [-TimeoutMs n]        FW_STOP
    fw unload                     FW_UNLOAD
    ping [-Count n] [-Irq] [-TimeoutMs n]
                                  PING n 次（缺省 1），遇到失败就停；打印每次耗时
    as0 [va] [-As n]              AS_DUMP（缺省 AS0）；给了 va 就带 RK3588GPU_AS_F_WALK 走一遍驱动自己的页表
    mcu <va> [len]                MCU_READ：按 32 位字 + ASCII 打印（len 缺省 64，4 的倍数，≤ 65536）
    acpi <NAME> [arg ...]         ACPI_EVAL：调 \_SB.GPU0.<NAME>，最多 4 个整数参数（例：acpi PWST；acpi CKDV 5）
    engine start|stop|reset|fault <reason>|info [-Force] [-TimeoutMs n]
                                  第 1 段渲染引擎（driver\rk3588gpu_uapi.h 的 ENGINE_CTL / DEVICE_INFO，带 32 字节请求信封，
                                  结果在信封 status）：start = FW_RUNNING 上启动引擎（OFF → READY）；stop = 停引擎（所有组失效；
                                  -Force 只进驱动日志）；reset = 手动复位（所有组失效，回 READY；-TimeoutMs 内没做完报
                                  PENDING/ETIME，不算失败，复位仍在进行，用 engine info 查）；info = 引擎状态与计数；
                                  fault <reason 1..6> = 只对 WDDM 驱动（ENGINE_CTL op 4）：注入内部复位原因，引擎置 Faulted、停报完成，
                                  之后提交的作业 fence 不推进 → VidSch TDR（在板上走超时恢复路径）
    bringup [path] [-Acpi|-SkipAcpi|-Force] [-Irq] [-AnyImage]
                                  开机后管理员跑一次：power on → reset soft → l2 on → fw load [path] → fw start
                                  → engine start，引擎保持运行。从当前 HwState 接着做（已经 READY 就什么都不做），任一步失败就停；
                                  -Acpi/-SkipAcpi/-Force 交给 power on，-Irq 交给 reset 与 fw start，-AnyImage 交给 fw load。
                                  WDDM 驱动：StartDevice 已做完前五步，这里只在 HwState FW_RUNNING + 引擎 OFF 时补 engine start
    （下面四个只对 WDDM 驱动有效：kmtprobe 同名子命令的 PowerShell 版快捷方式）
    loopback <n> [n ...]          0xE00 回环（公开级，不建设备）：每档 n 字节载荷逐字节比对；n = 1048576 时按 1 MiB 信封上限收成
                                  1048540（36 B 头 + 载荷 = 1 MiB）
    counters                      0xE01 计数块（920 B）：QAI 类型计数（含未知表）、DDI 计数、三路 ISR、DPC、Escape 按段、分页引擎
                                  计数；必问 QAI（DRIVERCAPS/NUMPOWERCOMPONENTS/QUERYSEGMENT4/GPUMMUCAPS/PAGETABLELEVELDESC）核对 ≥ 1
    escctx                        0xE01 尾部：DxgkDdiEscape 的进程/线程 ID 与本进程比、IRQL（期望 0）、调用形态位（hdevice/admin…）
    disp                          0xE03 DISP_STATE（200 B，公开级、只读）：光圈基址/大小、已映射字节、MAP/UNMAP/故障计数、
                                  测试分配的段号与段内地址、扫描地址与翻页计数。出参要 1276 B：200 B 之后依次是多平面叠加状态、桌面窗口、两个
                                  多平面 DDI 的计数、线路状态、Present 计数（调用总数、flip/blt/fill/other 分类与被拒数）、
                                  多平面翻页两版的 count/off/reject、Gamma 查找表状态、VOP2 系统中断（两组总线错误的次数与
                                  最近状态，每次设备启动以来）与目标 2（DP）的状态（开关、窗口与连接器绑定、控制器与链路、
                                  连接态与时序、计数、最近一次失败），每块带 size/version；驱动没写某一块时打一行 not reported
                                  （最后一块 DP 不写时整段不打）。
                                  rkgpu_disp_state 认第 1、2 版：第 1 版的 Present 计数在 Reserved[8]
    ports                         0xE0E DISP_PORTS（304 B，公开级、只读、不读寄存器）：每口最近一次结论（就绪或停在哪一步、
                                  用时、接收端名、首选与生效模式、扫描与连接状态、结论距今毫秒）与硬件翻转队列的合计
                                  （入队、显示、late、取消、清空、按时、有计数的层数）。判据读这一行，不为读结论重启设备。
    flipreject <value>            0xE0F DISP_FLIP_REJECT（管理级、入参 8 B、出参 16 B；只写显示上下文里的标志，不读寄存器）：
                                  运行中设定拒绝注入开关 FlipRejectOnce，下一笔翻页立即按新值（不必重启 GPU 设备，也不等
                                  热插拔线程每 1 s 的注册表重读）。0 = 关掉注入；1（或其它不是 2、3 的非 0 值）= 下一笔
                                  翻转在入口按"段号不是 2"拒绝一次；2 = 下一笔每帧翻页在写点之前按"写点拒绝"一次；
                                  3 = 下一笔慢路径翻页在写点写入并读回之后按超时一次。只注入一次，命中之后要再注入必须
                                  重新设定。打印驱动存下的值与是否还没有被翻页用掉
    disp-reset                    0xE0D DISP_RESET（管理级 + Level 2，入参无、出参 160 B；需要 Parameters\PowerCycleTest = 1）：
                                  做一次显示引擎复位——停两个口的输出、复位 VOP2 的 AXI 主口、按交回与接管的次序停与重接
                                  VOP2 的 IOMMU，再按软件状态重新点亮。两个口黑约 1～3 s 再回桌面，只切换一次。打印结论码名、
                                  每一步的用时、复位前后的五项读回（十六进制）与两个口和目标 2 的出图掩码。
    link [-OutLen 0|272|392]     0xE04 DISP_LINK（最小 272 B、容量够时 392 B，管理级 + Level 2、只读）：每口一行 HDMI 2.0
                                  链路状态——是否出图、生效模式的像素时钟/字符率/码率、时钟比档（1/10 或 1/40）、LNTOP 0x804
                                  写值、扰码状态、SCRAMB_CONFIG0 最后写值、CLKSEL_CON112 [10:9] 点时钟源、SCDC 是否声明与
                                  0x01/0x20/0x21/0x40 最后读数与距今毫秒数、写/失败/重写次数与最后原因码、链路上限与来源、
                                  生效模式宽高、VP 时序读回总尺寸与有效区、VP INT_RAW（bit4 = POST_BUF_EMPTY）、三条通道的
                                  字符错误计数与那次现场读距今毫秒数。除 err_lane0..2 那三格（查询放锁后只持 DDC 锁现场读
                                  显示器 SCDC 0x50～0x55，一笔事务、整笔最多等 2 s，只在端口 1 出图 + 真实 HPD 高 + 这台
                                  显示器声明 SCDC 时才读）之外都取 Disp->Link[] 的缓存值；除那一笔 SCDC 入口自己的 I2CM
                                  初始化与收尾外不写寄存器，读不到不报错。
                                  出参长度（共享头 §16b）：-OutLen 缺省 0 = 先要 392 B，驱动回第 2 版时每个目标多一行诊断
                                  （connectivity、topology、link、modeset、monitor、scanout、error、bandwidth、crc、
                                  substatus，取值与显示诊断接口的两个读法同源），旧驱动只回 272 B（第 1 版）时按第 1 版
                                  打印并多一行 note；-OutLen 272 只给第 1 版的容量（272 B），驱动必须回块头 Size 272 /
                                  Version 1 且没有那三行诊断（不符判失败、退出码 3）；-OutLen 392 钉死第 2 版，必须回
                                  Size 392 / Version 2 与三个目标各一行（不符判失败、退出码 3，旧驱动在该长度下会判失败）。
    hdcp [-Port 0|1]              0xE05 DISP_HDCP（64 B，管理级 + Level 2、只读）：按需读一个口的显示器 HDCP 端口
                                  （从机 0x3A 只读 0x40 Bcaps、0x00～0x04 Bksv、0x50 HDCP2Version，只读不认证），一行结果：
                                  结果码、是否支持 HDCP 1.x 与 2.2、Bksv 里 1 的个数（原值不出驱动）、中继器、Bcaps 与
                                  HDCP2Version 原值、NACK 与超时次数、耗时。缺省只读端口 1：端口 0 接远程通道 Linkr，
                                  要 -Port 0 才读
    video units                   0xE11 VIDEO_UNITS（3744 B，公开级、只读、不读寄存器）：每个视频单元的上电结论与电源状态。
                                  视频单元按需上电——启动设备与回到 D0 时一个单元都不上电，第一个打开这个节点的视频
                                  上下文或第一笔视频作业到达时才上电，空闲之后下电。每行一个单元：单元名、开关是否要求
                                  上电、现在上电了没有、是否失效、上电用时、停在的步骤与链条第几步、那一笔的期望与读数、
                                  上下电次数，以及驱动写下的结论行（video unit <n>: ready in <ms> ms (...) 或
                                  video unit <n>: not ready: <步骤> <原因> (<读数>)）。判据读这一条与结论行，不解析
                                  整份日志去推断。
    video probe <mode> [count] [unit]
                                  0xE07 VIDEO_PROBE（2184 B，管理级 + Level 2）：按需为 vdec0、vdec1、AV1、编码核、VDPU121、
                                  rkjpegd、VEPU121 的四个核、RGA3 的两个核或 IEP2 上电／下电。
                                  [unit] 缺省 0 = vdec0，1 = vdec1，2 = AV1，3 = 编码核 0，4 = 编码核 1，5 = VDPU121，
                                  6 = rkjpegd，7 = VEPU121（按 Parameters\VideoJpegeCores 选中的核依次做），8 = RGA3
                                  （按 Parameters\VideoRgaCores 选中的核依次做），9 = IEP2。单元 0：模式 0 上电后
                                  立即下电，不访问 vdec0 的寄存器；模式 1 在两者之间读产品号（高 16 位是产品号）与两组
                                  IOMMU 的各五个寄存器，STATUS 解出各状态位；模式 2 在模式 1 之前加软复位与经复位线的
                                  硬复位（硬复位之后打开两组分页），读数之后关闭分页再下电。单元 2：模式 0 先执行 vdec0
                                  的上电序列再执行 AV1 的，随即反序下电，不访问 AV1 的寄存器；模式 1 在 AV1 上电之后读
                                  swreg0、swreg1 与 VSI 的三个寄存器（只读 Linux 在同一状态下读过的寄存器），
                                  swreg0 解出 ID；模式 2 对单元 0 与单元 2 都已接入，单元 2 先做 AV1 复位与 VSI 分页的
                                  关闭再打开，再读寄存器、关闭 VSI 分页、下电。单元 3（编码核 0）与单元 4（编码核 1）：
                                  模式 0 只执行上电表、随即反序下电（单元 4 先核 0 再核 1，下电先核 1 再核 0），不访问
                                  编码窗口；模式 1 在"能否访问编码核"判定通过之后读编码核的 0x000、0x02C 与两组
                                  IOMMU 的 DTE_ADDR、STATUS；模式 2 先做编码核的软复位、用设备级空页目录打开两组
                                  分页，读数之后关闭两组分页再下电。编码的三个 CRU 快照行（SnapVenc）与 AV1 的快照行一起打。
                                  单元 1（vdec1）：经 VDPU 公共段的取放上电（vdec0 不陪着上电），视频单元任一在运行时
                                  按 STATUS_DEVICE_BUSY 拒绝；模式 0 取公共段 → vdec1 上电表 → 立即下电 → 放公共段，
                                  不访问 vdec1 的窗口；模式 1 在两者之间做"能否访问 vdec1"判定并读产品号与两组 IOMMU
                                  的 DTE_ADDR、STATUS（与单元 0 同一张读数表，换 vdec1 的窗口 0xFDC48000）；模式 2 在
                                  判定与读数之间加 vdec1 的软复位与用设备级空页目录打开两组分页，读数之后关闭两组
                                  分页再下电。vdec1 的三个快照行（SnapVdec1：rkvdec1 与 vdpu 的状态、CLKSEL_CON(93)、
                                  (94)、GATE_CON(41)、SOFTRST_CON(41)、GPLL 频率）与 AV1 的快照行一起打。单元 7
                                  （VEPU121 四核）：先取 VDPU 公共段与低速段，再对 VideoJpegeCores 选中的核依次做；模式 0
                                  只跑每核的上电表与下电表、不访问窗口；模式 1 在"能否访问核 n"通过之后读 0x1B4、
                                  0x19C、0x0D4 与一组 IOMMU 的 DTE_ADDR、STATUS、INT_MASK、AUTO_GATING，全部核读完
                                  之后再读 0xC10；模式 2 每核做通路核对、强制复位并打开一组分页、CRU 复位、关闭分页。
                                  JpeCoreMask 与四个核的段在单元 7 时打印，未选中的核不打印。单元 8（RGA3 两核）：核 0
                                  经 VDPU 公共段、核 1 是顶层电源域不取公共段；模式 0 取公共段（核 0）→ 上电表 → 下电表
                                  → 放公共段，不访问窗口；模式 1 在"能否访问核 n"通过后读 0x000、0x018、0x024、0x030、
                                  0x034、0x040 与本核 IOMMU 的 DTE_ADDR、STATUS、INT_MASK、AUTO_GATING（只读）；模式 2
                                  读版本号做通路核对、强制复位并打开本核一组分页、CRU 复位、关闭分页。RgaCoreMask 与
                                  Rga[2] 在单元 8 时打印，未选中的核不打印。单元 9（IEP2）：经 VDPU 公共段与低速段的
                                  取放上电；模式 0 取公共段 → 判定 → 取低速段 → 上电表 → 下电表 → 放两段，不访问
                                  窗口；模式 1 在"能否访问 IEP2"通过后读 0x008、0x014、0x028、0x02C、0x054 与一组
                                  IOMMU 的 DTE_ADDR、STATUS、INT_MASK、AUTO_GATING（只读）；模式 2 读 0x054 做通路
                                  核对（[31:28] 必须是 2）、强制复位并打开一组分页、读软复位前后的 STATUS 与
                                  DTE_ADDR、做软复位与 CRU 复位、关闭分页。IEP2 段在单元 9 时打印。
                                  [count] 次连续执行（缺省 1，最多 1000），
                                  任一次 Result 不为 0 停止；每次一行结果，第一次与失败的那一次另解三份 vdec0 快照、
                                  三份 AV1 快照、三份编码 CRU 快照、三份 vdec1 快照与 VDPU121、rkjpegd、VEPU121、RGA3、
                                  IEP2 的段
                                  （电源域的状态、门控与复位寄存器、
                                  GPLL 频率）与模式 1 的读数；结束一行汇总。退出码：全部成功 0，有一次失败 1
    vop2 [-raw]                   READ_PHYS 读 VOP2 主窗前 0x2000 字节（0xFDD90000 起）：OVL_CTRL、OVL_LAYER_SEL、
                                  OVL_PORT_SEL、0x650～0x6BC 的七个混合器、0x6E0～0x6F8 的窗口延迟，以及八个窗口块
                                  的主要寄存器；解出每口的槽区间与归属、开着的窗口（槽、总线、读通道号、尺寸与位置）、
                                  同一总线上重复的读通道号、非零混合器、ESMART 的窗口延迟与电源域；-raw 另打每个寄存器原值
    wire [-Port 0|1]               READ_PHYS 读两个 HDMI 控制器的 14 个信息帧寄存器（PKTSCHED_PKT_EN 0xAA8、AVI 五个字
                                  0xBE0～0xBF0、DRM 八个字 0xC60～0xC7C）与对应 VP 的 DSP_CTRL（端口 0 = VP2 0x0E00、
                                  端口 1 = VP1 0x0D00），解码后每块一行：pkt_en 的两个使能位、AVI 的版本/长度/校验和/
                                  Y/C/EC/Q/VIC、DRM 的 EOTF/描述符/最大最小亮度/MaxCLL/MaxFALL、DSP_CTRL 的输出模式/
                                  R2Y/两级抖动。-Port 缺省两个口都打；某一块读不到时该行写 unreadable，不影响其它行，
                                  有读不到的块时退出码 2。0x811 的这个窗口在本笔内映射、读完即解；端口没点亮、开关
                                  Parameters\DiagPhysAccess 不是 1、或控制器三路时钟没全开时一笔都不读
    snapshot [-Tail n]            一次取齐状态、引擎与显存、计数（0xE01）、显示（0xE03/0xE0E/0xE04）、视频与电源
                                  （0xE08/0xE11）及驱动日志末尾（缺省 200 行，-Tail 可改），供失败转储调用；每节以
                                  SNAP <节名> 开头，单节读不到写 ENV 行并继续读其余各节
    selftest [-Header <h>] [-EmitC <c>]
                                  不碰设备：核对本脚本的结构布局与 C_ASSERT 大小；给了 -Header 再逐项对照头文件
                                  （IOCTL 值、常量、结构字段、C_ASSERT；同目录有 rk3588gpu_wddm.h 时再对 Escape 码表的名字与码）；
                                  -EmitC 生成一个 C 文件（全是 C_ASSERT，含 rk3588gpu_wddm.h 的码表属性/入出参大小/信封与计数块布局），
                                  tools\check-abi.ps1 用 MSVC 编它做编译期核对
    help                          打印本说明

  每条命令（selftest/help 除外）：
    1. 先 GET_STATE 核对 Size = 328、AbiVersion = 1（不等就报错退出），记下驱动版本与 HwState；
    2. 记下 GET_LOG 的末尾位置，命令结束后把驱动日志的新增部分打印出来；
       0x800、0x801 是管理级码：调用方不是 elevated 管理员时 GET_STATE 被拒（信封 status STATUS_ACCESS_DENIED），
       state、powercycle、bringup 照旧报错退出，其余命令打一行 note、跳过第 1、2 步，照常发本命令的码，由驱动逐码判权限；
    3. 把命令行、每个请求（十六进制）、返回（十六进制，或 Win32 错误 / NTSTATUS / 信封 status）、耗时、解码结果和驱动日志
       增量追加到 <LogDir>\gpudiag-<yyyyMMdd>.log（UTF-8，写穿，整机卡死后从 Armbian 也能看到最后一个请求）。
  每个请求都开、用、关句柄（IOCTL：设备句柄；Escape：适配器 + D3DKMT 设备），不长期持有（换驱动/重启设备时打开着的句柄
  会让旧映像卸载不了）。

  退出码：0 成功；1 操作失败（Result.Status / 信封 status 非 0，或 WDDM 下已退役的命令）；2 请求失败、打不开设备/找不到
          适配器、用法错误或 ABI 不符；3 硬性核对项与期望值不符（期望值来自驱动契约的头文件与码表），或 powercycle 等待 F1 超时。

.PARAMETER Cmd
  命令名，见上表。
.PARAMETER Rest
  命令参数（偏移、值、子命令、路径……）。
.PARAMETER LogDir
  日志目录，缺省 C:\rock5t\gpu\logs（不存在就建）。
.PARAMETER PassThru
  命令结束时向管道输出一个结果对象（Cmd、ExitCode、Data、Checks、Calls、DriverLog），run-stage0.ps1 用它判定每一步。
.PARAMETER Raw
  同时在控制台打印每个请求的十六进制请求/返回（日志文件里总是有）。
.PARAMETER AdapterLuid
  WDDM 驱动：直接指定适配器（64 位十六进制 LUID，可带 0x，或 "<high>:<low>"，与 kmtprobe -Adapter 同格式）；缺省自动认。
  给了它就只走 Escape，不退回 \\.\rk3588gpu。
.PARAMETER OutLen
  link（0xE04 DISP_LINK）这一笔的出参字节数，只认三个值：
    0（缺省）= 自动，先按第 2 版的 392 B 要；驱动只回 272 B（第 1 版）时按第 1 版打印并多一行 note（换驱动版本时用这一档）。
    272 = 只给第 1 版的容量，驱动必须回块头 Size 272、Version 1 且没有三个目标的诊断段；不符判失败、退出码 3。
    392 = 钉死第 2 版，必须回块头 Size 392、Version 2 与三个目标各一行诊断；不符判失败、退出码 3（旧驱动在这一档会判失败）。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 state
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 read 0x0 8
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 fw start -Irq -TimeoutMs 2000
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 counters
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 loopback 4096 65536 -AdapterLuid 0x0000000000012345
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 link -OutLen 272
  只给第 1 版的容量：期望 `link: OK  size 272 version 1, …`、两个口各一行、没有三个目标的诊断行；驱动回了 392 / 2
  或 272 / 2 时打 `ERROR: link: obj=rkgpu_disp_link field=Size|Version want=… got=…` 并以退出码 3 结束。
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 link -OutLen 392
  钉死第 2 版：期望 `link: OK  size 392 version 2, …` 之后再打三个目标各一行诊断（target 0、1、2）。

.NOTES
  测试钩子：环境变量 RK3588GPU_MOCK 指向一个 .ps1（tools\test\mock-ioctl.ps1）时，不调 DeviceIoControl / D3DKMT，改由它按
  KMDF 回退包的 IOCTL 语义模拟驱动（传输记作 mock），只用于电脑上回归测试本脚本与 run-stage0.ps1。板上不要设这个变量。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory, Position = 0)]
  [ValidateSet('help', 'state', 'pmu', 'log', 'read', 'write', 'regs', 'rphys', 'wphys', 'peek', 'poke', 'power', 'reset',
               'l2', 'irqtest', 'fw', 'ping', 'as0', 'mcu', 'acpi', 'engine', 'bringup', 'loopback', 'counters', 'escctx', 'disp',
               'ports', 'disp-reset', 'link', 'vop2', 'wire', 'hdcp', 'video', 'powercycle', 'flipreject', 'snapshot',
               'selftest')]
  [string]$Cmd,
  [Parameter(Position = 1, ValueFromRemainingArguments)][string[]]$Rest,
  [switch]$Follow,
  [switch]$All,
  [uint32]$Tail = 0,
  [switch]$Saved,
  [switch]$Kernel,
  [switch]$Acpi,
  [switch]$SkipAcpi,
  [switch]$Force,
  [switch]$Hard,
  [switch]$Irq,
  [switch]$NoRead,
  [switch]$AnyImage,
  [uint32]$TimeoutMs = 0,
  [uint32]$Count = 1,
  [uint32]$As = 0,
  [uint32]$Port = 1,                              # hdcp：要读的显示口（0|1）；缺省 1——端口 0 接远程通道，只在明确给出时读
  [uint32]$OutLen = 0,                            # link：0xE04 的出参字节数（0 = 自动先要 392；272 = 钉死第 1 版；392 = 钉死第 2 版）
  [string]$LogDir = 'C:\rock5t\gpu\logs',
  [string]$Header,
  [string]$EmitC,
  [switch]$PassThru,
  [switch]$Raw,
  [string]$AdapterLuid = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
if ($null -eq $Rest) { $Rest = @() }
# 经 SSH 重定向输出时 .NET 按 OEM 代码页（中文 Windows 是 936）编码，电脑端会乱码：统一 UTF-8
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)

# =====================================================================================================================
# 契约常量（from driver\rk3588gpu_ioctl.h, ABI 1）。改头文件就要改这里；selftest -Header 会逐项对照。
# WDDM 驱动的 Escape 码表与信封在下面 $EscDefs / $W（from driver\rk3588gpu_wddm.h）；$IoctlDefs / $Ioctl1Defs 只给
# KMDF 回退包的 \\.\rk3588gpu 传输用（码 = 同一个功能号，变的只是发送方式）。
# =====================================================================================================================
$DevicePath = '\\.\rk3588gpu'                                # 只有 KMDF 驱动（回退包）有这个符号链接
$AbiVersion = 1
$FirmwareDefault = 'C:\rock5t\firmware\mali_csffw.bin'
$FirmwareSha256 = 'a27847ea11f8efb3136340c3ba8aab413ae25145eeb4a7f64ff5edd829a2405b'   # 板上固件的 SHA256（开发板实测）
$FirmwareGitSha = '95a25d71030715381f33105394285e1dcc860a65'                           # board-ref/armbian/dmesg-gpu.txt
$ServiceKey = 'SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'

# IOCTL：名字 → @(函数号, 头文件注释里的码值)。码值 = CTL_CODE(0x8588, 函数号, METHOD_BUFFERED, FILE_ANY_ACCESS)
$IoctlDefs = [ordered]@{
  GET_STATE  = @(0x800, 0x85882000u); GET_LOG    = @(0x801, 0x85882004u); READ_REG   = @(0x802, 0x85882008u)
  WRITE_REG  = @(0x803, 0x8588200Cu); POWER_ON   = @(0x804, 0x85882010u); POWER_OFF  = @(0x805, 0x85882014u)
  RESET      = @(0x806, 0x85882018u); L2_POWER   = @(0x807, 0x8588201Cu); IRQ_TEST   = @(0x808, 0x85882020u)
  FW_LOAD    = @(0x809, 0x85882024u); FW_START   = @(0x80A, 0x85882028u); FW_STOP    = @(0x80B, 0x8588202Cu)
  FW_UNLOAD  = @(0x80C, 0x85882030u); PING       = @(0x80D, 0x85882034u); AS_DUMP    = @(0x80E, 0x85882038u)
  MCU_READ   = @(0x80F, 0x8588203Cu); ACPI_EVAL  = @(0x810, 0x85882040u); READ_PHYS  = @(0x811, 0x85882044u)
  WRITE_PHYS = @(0x812, 0x85882048u)
}
$IoctlType = 0x8588u
$Ioctl = @{}; $IoctlByFunc = @{}
foreach ($n in $IoctlDefs.Keys) {
  $code = [uint32](($IoctlType -shl 16) -bor ($IoctlDefs[$n][0] -shl 2))     # METHOD_BUFFERED = 0, FILE_ANY_ACCESS = 0
  if ($code -ne $IoctlDefs[$n][1]) { throw "internal: IOCTL $n computes to 0x$('{0:X8}' -f $code), table says 0x$('{0:X8}' -f $IoctlDefs[$n][1])" }
  $Ioctl[$n] = $code; $IoctlByFunc[[int]$IoctlDefs[$n][0]] = $n
}
# KMDF 驱动（driver\rk3588gpu_uapi.h 的两个 Windows 专有 IOCTL）（RKGPU_CTL_CODE，同一号段 0x8588、功能号 0xC00 起）。
# 不在 rk3588gpu_ioctl.h 里：selftest -Header / -EmitC 只对照上面的 $IoctlDefs。
$Ioctl1Defs = [ordered]@{ DEVICE_INFO = @(0xC80, 0x85883200u); ENGINE_CTL = @(0xCC0, 0x85883300u) }
foreach ($n in $Ioctl1Defs.Keys) {
  $code = [uint32](($IoctlType -shl 16) -bor ($Ioctl1Defs[$n][0] -shl 2))
  if ($code -ne $Ioctl1Defs[$n][1]) { throw "internal: IOCTL $n computes to 0x$('{0:X8}' -f $code), table says 0x$('{0:X8}' -f $Ioctl1Defs[$n][1])" }
  $Ioctl[$n] = $code
}
# driver\rk3588gpu_wddm.h 的 Escape 信封常量（§1/§3/§6/§7）
$W = @{
  ESC_MAGIC = 0x32474B52u; ABI = 4; ARGS_OFFSET = 32; MAX_SIZE = 0x100000; LOOPBACK_DATA_OFFSET = 36     # 当前 ABI 4
  DIAG_MAGIC = 0x44474B52u; QAI_PRIV_MAGIC = 0x514B4752u; QAI_PRIV_PAYLOAD_OFFSET = 20                # §7 RKG_QAI_PRIV_PAYLOAD_OFFSET
  QAI_VERSION_BYTES_V1 = 152; QAI_VERSION_BYTES_HW = 168; QAI_VERSION_BYTES = 176; QAI_VERSION_HW_OFFSET = 152   # §7：VERSION 载荷的三种长度与两段的偏移
  QAI_VERSION_LUID_OFFSET = 168
  DISP_STATE_VERSION_1 = 1; DISP_STATE_VERSION = 2       # §16：0xE03 两版只差 Reserved[8]（第 1 版装 Present 计数，第 2 版恒 0）
  # 0xE0D 的出参版本与"没有走判定"的结论码。u 后缀让常量是 UInt32 的 4294967295：不带后缀的 0xFFFFFFFF 是 Int32 的 -1，
  # 转 [uint32] 会抛错
  DISP_RESET_VERSION = 1; DISP_RESET_CODE_NONE = 0xFFFFFFFFu
}
# RKGPU_ESCF_*（码的属性位）
$EscF = [ordered]@{ LEVEL2 = 0x01; ADMIN = 0x02; DEVICE = 0x04; EOPNOTSUPP = 0x08; INPLACE = 0x10; GUEST = 0x20 }
# Escape 码表 = RKGPU_ESC_ATTR_LIST：名字 → @(码, 属性 RKGPU_ESCF_*, 入参字节 = 入 args_size, 最小出参字节)。名字与码同共享头；
# selftest -Header 对照名字与码，-EmitC 逐行生成 C_ASSERT 对照属性与大小（编不过 = 不一致）。码表里没有隧道码。
# 属性：0x02 = 管理级 Level 0（DIAG0）、0x03 = 管理级 Level 2（DIAG2）、0x0B = 同上 + EOPNOTSUPP、0x14 = 渲染级 + KMDF
# INPLACE 风格（RENDER）、0x13 = 管理级 + Level 2 + KMDF INPLACE 风格（ENGINE_CTL）、0x10 = 公开级 + KMDF INPLACE 风格（LOOPBACK）、
# 0x00 = 公开级 + KMDF 计数风格（DISP_STATE）、0x04 = 渲染级 + KMDF 计数风格（DIAG_COUNTERS）。0x20 = 来宾可发（GUEST，虚拟机进程只能
# 发带这一位的码）：0x34 = 渲染级 + KMDF INPLACE 风格 + 来宾可发，0x20 = 公开级 + KMDF 计数风格 + 来宾可发（VIDEO_STATE、VIDEO_ENC_RESULT）。
$EscDefs = [ordered]@{
  GET_STATE                  = @(0x800, 0x02, 0, 328)
  GET_LOG                    = @(0x801, 0x02, 8, 17)
  READ_REG                   = @(0x802, 0x03, 8, 4)
  WRITE_REG                  = @(0x803, 0x03, 16, 8)
  POWER_ON                   = @(0x804, 0x0B, 0, 0)
  POWER_OFF                  = @(0x805, 0x0B, 0, 0)
  RESET                      = @(0x806, 0x0B, 0, 0)
  L2_POWER                   = @(0x807, 0x0B, 0, 0)
  IRQ_TEST                   = @(0x808, 0x03, 8, 32)
  FW_LOAD                    = @(0x809, 0x0B, 0, 0)
  FW_START                   = @(0x80A, 0x0B, 0, 0)
  FW_STOP                    = @(0x80B, 0x0B, 0, 0)
  FW_UNLOAD                  = @(0x80C, 0x0B, 0, 0)
  PING                       = @(0x80D, 0x03, 8, 32)
  AS_DUMP                    = @(0x80E, 0x03, 16, 120)
  MCU_READ                   = @(0x80F, 0x03, 16, 4)
  ACPI_EVAL                  = @(0x810, 0x03, 48, 88)
  READ_PHYS                  = @(0x811, 0x03, 16, 4)
  WRITE_PHYS                 = @(0x812, 0x03, 16, 8)
  POWER_CYCLE                = @(0x813, 0x03, 8, 80)       # 管理级 + Level 2（共享头 §4 rkgpu_esc_power_cycle_in/out）
  DISP_RESUME                = @(0x814, 0x03, 0, 96)       # 管理级 + Level 2、入参无（共享头 §4 rkgpu_esc_disp_resume_out）
  DISP_RESET                 = @(0xE0D, 0x03, 0, 160)      # 管理级 + Level 2、入参无（共享头 §4 rkgpu_esc_disp_reset_out）；要 PowerCycleTest = 1
  HWC_SAMPLE                 = @(0x815, 0x03, 8, 96)       # 管理级 + Level 2（共享头 §19 rkgpu_esc_hwc_in/out；出参 96 字节后接样本）
  BSTOR_PEEK                 = @(0x816, 0x03, 32, 24)      # 管理级 + Level 2（共享头 §4 rkgpu_esc_bstor_in/out；共享后备存储的 16 字节读写）
  CPUEV_FIRE                 = @(0x817, 0x03, 8, 4)        # 管理级 + Level 2（共享头 §4 rkgpu_esc_cpuev_fire_in/out；对调用者的设备置位一次调试用的 CPU 事件，只登记码表）
  PANTHOR_DEV_QUERY          = @(0xC00, 0x34, 16, 16)
  VM_GET_STATE               = @(0xC04, 0x34, 8, 8)
  GROUP_GET_STATE            = @(0xC0A, 0x34, 16, 16)
  PANTHOR_TILER_HEAP_CREATE  = @(0xC0B, 0x34, 40, 40)
  PANTHOR_TILER_HEAP_DESTROY = @(0xC0C, 0x34, 8, 8)
  VERSION                    = @(0xC40, 0x14, 152, 152)
  PRESENT_BLT_REG            = @(0xC41, 0x34, 48, 48)      # 渲染级 Level 0（rk3588gpu_uapi.h §7 rkgpu_present_blt_reg）
  PRESENT_DURATION_QUERY     = @(0xC42, 0x14, 24, 24)      # 渲染级 Level 0（rk3588gpu_uapi.h §7.1 RKG_PRESENT_DURATION_QUERY）
  DEVICE_INFO                = @(0xC80, 0x14, 176, 176)
  ENGINE_CTL                 = @(0xCC0, 0x13, 32, 32)
  LOOPBACK                   = @(0xE00, 0x10, 4, 4)
  DIAG_COUNTERS              = @(0xE01, 0x04, 0, 1048)     # ABI 3 起 1048（ABI 2 时 920）
  PT_WALK                    = @(0xE02, 0x02, 16, 144)      # 走表（共享头 §2 尾行、§12 rkgpu_pt_walk_in/out；DIAG0 = 管理级 Level 0）
  DISP_STATE                 = @(0xE03, 0x00, 0, 200)       # 公开级 Level 0、只读（共享头 §16 rkgpu_disp_state）
  DISP_PORTS                 = @(0xE0E, 0x00, 0, 304)       # 公开级 Level 0、只读（共享头 §16g rkgpu_disp_ports_out；每口结论与翻转队列合计）
  DISP_FLIP_REJECT           = @(0xE0F, 0x02, 8, 16)        # 管理级 Level 0、写入（共享头 §16h rkgpu_esc_disp_flip_reject_in/out；只写内存标志）
  DISP_WB                    = @(0xE10, 0x03, 16, 96)       # 管理级 + Level 2（共享头 §16i rkgpu_esc_disp_wb_in/out；写回通道的校准、取帧、读出、释放；读出时其后接数据）
  DISP_LINK                  = @(0xE04, 0x03, 0, 272)       # 管理级 + Level 2、只读（共享头 §16b rkgpu_disp_link；同 0x814 的属性）
  DISP_HDCP                  = @(0xE05, 0x03, 8, 64)        # 管理级 + Level 2、只读（共享头 §16c rkgpu_esc_hdcp_in / rkgpu_disp_hdcp；同 0x814 的属性）
  GPU_CLOCK                  = @(0xE06, 0x03, 8, 32)        # 管理级 + Level 2、操作类（共享头 §20 rkgpu_esc_gpu_clock_in/out；同 0x814 的属性）
  VIDEO_PROBE                = @(0xE07, 0x03, 8, 2184)      # 视频平台诊断：管理级 + Level 2（共享头 §16d rkgpu_esc_video_probe_in / rkgpu_esc_video_probe_out；同 0x814 的属性；按需为 vdec0、vdec1、AV1、编码核、VDPU121、rkjpegd、VEPU121 四核、RGA3 两核或 IEP2 上电／下电；出参版本 3 末尾追加编码的 CRU 三行，版本 4 再追加 vdec1 快照的三行，版本 5 再追加 VDPU121 段，版本 6 再追加 rkjpegd 段，版本 7 再追加 VEPU121 段，版本 8 再追加 RGA3 段，版本 9 再追加 IEP2 段）
  VIDEO_STATE                = @(0xE08, 0x20, 0, 144)       # 公开级 + 来宾可发、只读（共享头 §16e rkgpu_video_state；同 0xE03 的属性；不读写视频寄存器；版本 2 追加 AV1 段，版本 3 追加编码段，版本 4 追加在途作业段，版本 5 追加 VDPU121 段与 rkjpegd 段，版本 6 追加两个第二引擎段与两个节点段；最小出参是版本 3 的 144 字节）
  DISP_CTM                   = @(0xE09, 0x03, 8, 40)        # 0xE09 DISP_CTM：管理级 + Level 2，入参 8 B，出参 40 B
  VIDEO_ENC_RESULT           = @(0xE0A, 0x20, 16, 64)        # 编码作业的结果读回：公开级 + 来宾可发、必须带 hContext（共享头 §21.1 rkgpu_esc_video_enc_result_in / rkgpu_video_enc_result；入参是 16 字节的用户序号，出参一项 64 字节的结果，不读写视频寄存器）
  VIDEO_DEC_RESULT           = @(0xE0B, 0x20, 16, 56)        # 解码作业的结果读回：公开级 + 来宾可发、必须传入 hContext（共享头 §21.2 rkgpu_esc_video_dec_result_in / rkgpu_video_dec_result；入参 16 字节用户序号，出参 56 字节结果，不读写视频寄存器）
  VIDEO_IEP_RESULT           = @(0xE0C, 0x20, 16, 264)       # IEP2 作业的检测结果读回：公开级 + 来宾可发、必须传入 hContext（共享头 §21.3 rkgpu_esc_video_enc_result_in / rkgpu_video_iep_result；入参 16 字节用户序号，出参 264 字节检测寄存器原值，不读写视频寄存器）
  VIDEO_UNITS                = @(0xE11, 0x00, 0, 3744)       # 公开级 Level 0、只读（共享头 §16j rkgpu_video_units_out；每个视频单元的上电结论与电源状态，按需上电）
  BO_CPU_SYNC                = @(0xE12, 0x14, 16, 16)       # 渲染级 Level 0（rk3588gpu_uapi.h §7.2 RKG_BO_CPU_SYNC；用户态在映射边界请内核按地址清缓存，本工具不发）
}
$EscCount = 53                                              # RKGPU_ESC_COUNT（0x800 段 24 个 + 0xC00 段 10 个 + 0xE00 段 19 个）
if ($EscDefs.Count -ne $EscCount) { throw "internal: escape table has $($EscDefs.Count) rows, RKGPU_ESC_COUNT is $EscCount" }
$EscByCode = @{}
foreach ($n in $EscDefs.Keys) { $EscByCode[[int]$EscDefs[$n][0]] = $n }
# KMDF 常量。REQ_MAGIC（'RKG1'）、UAPI_ABI 与 REQ_ARGS_OFFSET 是 KMDF 驱动包的 IOCTL 请求信封，驱动源码里已没有这个
# 信封，值按那个驱动包写在这里，只有 IOCTL 传输用；其余（RKGPU_ENGINE_*、RKGPU_RESET_*）照 rk3588gpu_uapi.h。
$U = @{
  REQ_MAGIC = 0x31474B52u; UAPI_ABI = 1; REQ_ARGS_OFFSET = 32
  ENGINE_OP_START = 1; ENGINE_OP_STOP = 2; ENGINE_OP_RESET = 3; ENGINE_OP_FAULT_INJECT = 4; ENGINE_F_FORCE = 0x1   # 4 = 诊断注入（rk3588gpu_wddm.h §14，只对 WDDM 驱动）
  ENGINE_OFF = 0; ENGINE_READY = 1; ENGINE_RESETTING = 2; ENGINE_LOST = 3; RESET_MANUAL = 7
}
$EngineNames = @{ 0 = 'OFF'; 1 = 'READY'; 2 = 'RESETTING'; 3 = 'LOST' }
$ResetReasonNames = @{ 0 = 'none'; 1 = 'ping timeout'; 2 = 'CSG ack timeout'; 3 = 'flush timeout'; 4 = 'AS timeout'; 5 = 'CS unrecoverable'
  6 = 'MCU fault'; 7 = 'manual'; 8 = 'TDR (VidSch)'; 9 = 'engine reset' }   # 8 = RKGPU_RESET_TDR（render.h）；9 = 单引擎复位
# 信封 status（NTSTATUS 数值）→ W1 的 errno 名（rkgpu_status_to_errno）
$Errno1 = @{
  0x00000000L = 'OK'; 0xC0000061L = 'EPERM'; 0xC0000225L = 'ENOENT'; 0x00000101L = 'EINTR'; 0xC0000206L = 'E2BIG'; 0xC000009AL = 'ENOMEM'
  0xC0000022L = 'EACCES'; 0xC0000005L = 'EFAULT'; 0x80000011L = 'EBUSY'; 0xC0000184L = 'ENODEV'; 0xC000000DL = 'EINVAL'
  0xC0000044L = 'ENOSPC'; 0x00000102L = 'ETIME'; 0xC00000BBL = 'EOPNOTSUPP'; 0xC0000120L = 'ECANCELED'; 0xC0000483L = 'EIO'
}

# #define RK3588GPU_<名字> 的值。Optional = 头文件里可以没有的标志位。
$K = [ordered]@{
  ABI_VERSION = 1; IOCTL_TYPE = 0x8588
  HW_OFF = 0; HW_ON = 1; HW_FW_LOADED = 2; HW_FW_RUNNING = 3; HW_BROKEN = 4
  IRQ_JOB = 0; IRQ_MMU = 1; IRQ_GPU = 2; IRQ_COUNT = 3
  STEP_DONE = 0; STEP_STATE = 1; STEP_ACPI = 2; STEP_PRECHECK = 3; STEP_FIRST_READ = 4; STEP_RESET = 5; STEP_L2 = 6
  STEP_IRQ = 7; STEP_FW_PARSE = 8; STEP_FW_ALLOC = 9; STEP_FW_MAP = 10; STEP_AS_ENABLE = 11; STEP_MCU_BOOT = 12
  STEP_GLB_IFACE = 13; STEP_PING = 14; STEP_MCU_HALT = 15
  F_POLL = 0x1
  F_FORCE = 0x2         # POWER_ON：跳过 PMU/CRU 前置检查；特征值不符只警告（GPU_ID 为 0/全 1 仍失败）
  F_SKIP_ACPI = 0x4     # POWER_ON/OFF：不跑任何上/下电序列（驱动侧 P1～P4 和 ACPI 都不做），电源由人用 wphys/acpi 手动处理
  F_USE_ACPI = 0x8      # POWER_ON/OFF：改走 SSDT 方法：上电 CKDV(5)=5 → CLKE=0 → PWON=0；下电 PWOF=0 → CLKD=0xD2
  STATE_F_POOL = 0x1; STATE_F_LIVELOG = 0x2; STATE_F_ACPI_ON = 0x4; STATE_F_LEAKED = 0x8
  STATE_F_POOL_WC = 0x10      # 池按 PAGE_WRITECOMBINE 分到（清零 = PAGE_NOCACHE 或没有池）
  STATE_F_PWR_DRIVER = 0x20   # 驱动侧 P1～P4 序列给 GPU 上的电，之后还没下电
  REG_READ_MAX = 1024; WRITE_F_NO_READ = 0x1; ACPI_NOT_CALLED = 0xFFFFFFFFFFFFFFFFul
  RESET_SOFT = 1; RESET_HARD = 2; FW_MAX_SIZE = 0x00400000; FW_MAX_SECTIONS = 16; AS_F_WALK = 0x1
  ACPI_MAX_ARGS = 4; ACPI_MAX_VALUES = 8; ACPI_TYPE_NONE = 0xFFFFFFFFu
}
# 头文件里可以暂时没有的常量（selftest 只警告）。F_USE_ACPI 已在头文件里（值 0x8），现在没有可选项。
$KOptional = @()

$HwNames = @{ 0 = 'OFF'; 1 = 'ON'; 2 = 'FW_LOADED'; 3 = 'FW_RUNNING'; 4 = 'BROKEN'; 5 = 'OFF_KEPT' }
$StepNames = @{}
foreach ($n in $K.Keys) { if ($n -like 'STEP_*') { $StepNames[[int]$K[$n]] = $n.Substring(5) } }
$IrqNames = @('job', 'mmu', 'gpu')
$McuStatusNames = @{ 0L = 'DISABLED'; 1L = 'ENABLED'; 2L = 'HALT'; 3L = 'FATAL'; 0xFFFFFFFFL = 'never read' }   # 键一律 Int64（查表时用 [int64]）
$NtNames = @{
  0x00000000L = 'STATUS_SUCCESS'; 0x00000102L = 'STATUS_TIMEOUT'; 0x80000005L = 'STATUS_BUFFER_OVERFLOW'
  0xC0000001L = 'STATUS_UNSUCCESSFUL'; 0xC0000002L = 'STATUS_NOT_IMPLEMENTED'; 0xC000000DL = 'STATUS_INVALID_PARAMETER'
  0xC000000EL = 'STATUS_NO_SUCH_DEVICE'; 0xC0000010L = 'STATUS_INVALID_DEVICE_REQUEST'; 0xC0000022L = 'STATUS_ACCESS_DENIED'
  0xC0000023L = 'STATUS_BUFFER_TOO_SMALL'; 0xC0000034L = 'STATUS_OBJECT_NAME_NOT_FOUND'; 0xC000007BL = 'STATUS_INVALID_IMAGE_FORMAT'
  0xC000009AL = 'STATUS_INSUFFICIENT_RESOURCES'; 0xC00000A3L = 'STATUS_DEVICE_NOT_READY'; 0xC00000B5L = 'STATUS_IO_TIMEOUT'
  0xC00000BBL = 'STATUS_NOT_SUPPORTED'; 0xC0000120L = 'STATUS_CANCELLED'; 0xC0000182L = 'STATUS_DEVICE_CONFIGURATION_ERROR'
  0xC0000184L = 'STATUS_INVALID_DEVICE_STATE'; 0xC0000185L = 'STATUS_IO_DEVICE_ERROR'; 0xC0000206L = 'STATUS_INVALID_BUFFER_SIZE'
  0xC00002B6L = 'STATUS_DEVICE_REMOVED'; 0xC0000483L = 'STATUS_DEVICE_HARDWARE_ERROR'
  # KMDF 信封 status 另用到的（rk3588gpu_uapi.h RKGPU_ST_*）
  0x00000101L = 'STATUS_ALERTED'; 0x80000011L = 'STATUS_DEVICE_BUSY'; 0xC0000005L = 'STATUS_ACCESS_VIOLATION'
  0xC0000044L = 'STATUS_QUOTA_EXCEEDED'; 0xC0000061L = 'STATUS_PRIVILEGE_NOT_HELD'; 0xC0000225L = 'STATUS_NOT_FOUND'
  # WDDM 驱动 Escape 通道（DDI 返回值，见 rk3588gpu_wddm.h 的 ESCAPE 定义）
  0xC0000059L = 'STATUS_REVISION_MISMATCH'; 0xC00000E5L = 'STATUS_INTERNAL_ERROR'
}

# =====================================================================================================================
# 结构布局（逐字段对应 rk3588gpu_ioctl.h 的 RK3588GPU_*；其中别名结构的字段定义在 rk3588gpu_wddm.h 第 4 节；
# 偏移按自然对齐算，启动时与 C_ASSERT 的大小/偏移核对，不符就退出）
# 类型：i32 = LONG、u32 = ULONG、u64 = ULONG64、char = CHAR；其它名字是本表里已定义的结构。数组写 [n]。
# =====================================================================================================================
$LayoutSpec = [ordered]@{
  RESULT        = 'Status:i32 Step:u32 ElapsedUs:u64'
  IRQ_INFO      = 'Gsiv:u32 Vector:u32 Irql:u32 Flags:u32 Mask:u32 LastStat:u32 IsrCount:u64 LastIsrTime:u64 NotOurs:u32 WhileOff:u32'
  STATE         = 'Size:u32 AbiVersion:u32 DriverVersion:char[32] HwState:u32 Flags:u32 MmioPhys:u64 MmioLength:u32 GpuId:u32 ' +
                  'PmuRepair:u32 PmuIdle:u32 PmuIdleAck:u32 PmuPwrGate:u32 Irq:IRQ_INFO[3] PoolCpuVa:u64 PoolPhys:u64 PoolSize:u32 ' +
                  'PoolUsed:u32 PtRootPhys:u64 SharedPhys:u64 FwSize:u32 FwVersionHash:u32 McuStatus:u32 GlbVersion:u32 ' +
                  'LastStatus:i32 LastIoctl:u32 LogTotal:u64 GpuRtpmMode:u32 Reserved0:u32 Reserved:u64[3]'
  LOG_IN        = 'From:u64'
  LOG_OUT       = 'Next:u64 Dropped:u64'
  REG_READ_IN   = 'Offset:u32 Count:u32'
  REG_WRITE_IN  = 'Offset:u32 Value:u32 Flags:u32 Reserved:u32'
  REG_WRITE_OUT = 'Before:u32 After:u32'
  POWER_IN      = 'Flags:u32 Reserved:u32'
  POWER_OUT     = 'Result:RESULT AcpiResult:u64[4] PmuRepairBefore:u32 PmuRepairAfter:u32 PmuIdleBefore:u32 PmuIdleAfter:u32 ' +
                  'GpuId:u32 GpuStatus:u32 L2Features:u32 MmuFeatures:u32 AsPresent:u32 CsfId:u32 ShaderPresent:u64'
  RESET_IN      = 'Type:u32 Flags:u32 TimeoutMs:u32 Reserved:u32'
  RESET_OUT     = 'Result:RESULT ByIrq:u32 GpuRawStat:u32 GpuStatus:u32 Reserved:u32'
  L2_IN         = 'On:u32 Flags:u32 TimeoutMs:u32 Reserved:u32'
  L2_OUT        = 'Result:RESULT L2Present:u64 L2Ready:u64 L2PwrTrans:u64 ShaderReady:u64'
  IRQ_TEST_IN   = 'Which:u32 TimeoutMs:u32'
  IRQ_TEST_OUT  = 'Result:RESULT Fired:u32 RawStatAfter:u32 LatencyUs:u64'
  FW_LOAD_IN    = 'Size:u32 Flags:u32 Reserved:u64'
  FW_SECTION    = 'Flags:u32 McuVaStart:u32 McuVaEnd:u32 DataSize:u32 Phys:u64 Loaded:u32 Reserved:u32'
  FW_LOAD_OUT   = 'Result:RESULT VersionMajor:u32 VersionMinor:u32 VersionHash:u32 SectionCount:u32 PtRootPhys:u64 PoolUsed:u32 ' +
                  'Reserved:u32 BuildInfo:char[64] Section:FW_SECTION[16]'
  FW_START_IN   = 'Flags:u32 TimeoutMs:u32'
  FW_START_OUT  = 'Result:RESULT McuStatus:u32 ByIrq:u32 JobRawStat:u32 GlbVersion:u32 GlbFeatures:u32 GlbInputVa:u32 ' +
                  'GlbOutputVa:u32 GroupNum:u32 GroupStride:u32 PerfcntSize:u32 InstrFeatures:u32 Reserved:u32'
  FW_STOP_IN    = 'Flags:u32 TimeoutMs:u32'
  FW_STOP_OUT   = 'Result:RESULT McuStatus:u32 Reserved:u32'
  PING_IN       = 'TimeoutMs:u32 Flags:u32'
  PING_OUT      = 'Result:RESULT ReqBefore:u32 ReqAfter:u32 Ack:u32 ByIrq:u32'
  AS_DUMP_IN    = 'As:u32 Flags:u32 Va:u64'
  AS_DUMP_OUT   = 'Transtab:u64 Memattr:u64 Lockaddr:u64 FaultAddress:u64 Transcfg:u64 FaultExtra:u64 FaultStatus:u32 Status:u32 ' +
                  'MmuRawStat:u32 GpuFaultStatus:u32 GpuFaultAddress:u64 WalkPte:u64[4] WalkPhys:u64 WalkLevels:u32 Reserved:u32'
  MCU_READ_IN   = 'McuVa:u64 Length:u32 Reserved:u32'
  ACPI_EVAL_IN  = 'Name:char[8] ArgCount:u32 Reserved:u32 Args:u64[4]'
  ACPI_EVAL_OUT = 'Result:RESULT Type:u32 Count:u32 Value:u64[8]'
  PHYS_READ_IN  = 'Phys:u64 Count:u32 Reserved:u32'
  PHYS_WRITE_IN = 'Phys:u64 Value:u32 Flags:u32'
  POWER_CYCLE_IN  = 'OffMs:u32 Mode:u32'
  POWER_CYCLE_OUT = 'Result:RESULT SuspendUs:u64 OffUs:u64 ResumeUs:u64 SuspendStatus:i32 SuspendStep:u32 ResumeStatus:i32 ' +
                    'ResumeStep:u32 GroupsSuspended:u32 GroupsTerminated:u32 HwStateAfterSuspend:u32 HwStateAfterResume:u32 Mode:u32 Reserved:u32'
  DISP_RESUME_OUT = 'Result:RESULT PrepareUs:u64 HoldUs:u64 PowerUpUs:u64 FwScanPa:u64 ClassBefore:u32 ClassAfter:u32 ClassUp:u32 ' +
                    'PortsLit:u32 Port0Wanted:u32 Port1Wanted:u32 TimingHTotalHsEnd:u32 TimingHactStEnd:u32 TimingVTotalVsEnd:u32 ' +
                    'TimingVactStEnd:u32 PrepareStatus:i32 Reserved:u32'
}
# C_ASSERT 里的大小与偏移（rk3588gpu_ioctl.h 末尾）
$ExpectSize = [ordered]@{
  RESULT = 16; IRQ_INFO = 48; STATE = 328; LOG_IN = 8; LOG_OUT = 16; REG_READ_IN = 8; REG_WRITE_IN = 16; REG_WRITE_OUT = 8
  POWER_IN = 8; POWER_OUT = 96; RESET_IN = 16; RESET_OUT = 32; L2_IN = 16; L2_OUT = 48; IRQ_TEST_IN = 8; IRQ_TEST_OUT = 32
  FW_LOAD_IN = 16; FW_SECTION = 32; FW_LOAD_OUT = 624; FW_START_IN = 8; FW_START_OUT = 64; FW_STOP_IN = 8; FW_STOP_OUT = 24
  PING_IN = 8; PING_OUT = 32; AS_DUMP_IN = 16; AS_DUMP_OUT = 120; MCU_READ_IN = 16; ACPI_EVAL_IN = 48; ACPI_EVAL_OUT = 88
  PHYS_READ_IN = 16; PHYS_WRITE_IN = 16
  POWER_CYCLE_IN = 8; POWER_CYCLE_OUT = 80
  DISP_RESUME_OUT = 96
}
$ExpectOffset = [ordered]@{
  'STATE.HwState' = 40; 'STATE.Irq' = 80; 'STATE.PoolCpuVa' = 224; 'STATE.LogTotal' = 288; 'STATE.GpuRtpmMode' = 296; 'POWER_OUT.GpuId' = 64
  'FW_LOAD_OUT.BuildInfo' = 48; 'FW_LOAD_OUT.Section' = 112; 'AS_DUMP_OUT.WalkPte' = 72
  'POWER_CYCLE_OUT.SuspendUs' = 16; 'POWER_CYCLE_OUT.HwStateAfterSuspend' = 64
  'DISP_RESUME_OUT.ClassBefore' = 48; 'DISP_RESUME_OUT.PrepareStatus' = 88
}
# KMDF 驱动：IOCTL 请求信封 REQ_HDR（KMDF 驱动包的布局，驱动源码里已没有）与 rk3588gpu_uapi.h 的
# struct rkgpu_engine_ctl / rkgpu_device_info（字段名照头文件；
# 大小是头文件 RKGPU_STATIC_ASSERT 的值）。不进 $LayoutSpec：selftest -Header / -EmitC 只对照 rk3588gpu_ioctl.h。
$Layout1Spec = [ordered]@{
  REQ_HDR     = 'magic:u32 abi:u32 total_size:u32 args_size:u32 status:i32 flags:u32 user_tag:u64'
  ENGINE_CTL  = 'op:u32 flags:u32 timeout_ms:u32 reason:u32 engine_state:u32 hw_state:u32 elapsed_us:u64'
  DEVICE_INFO = 'hw_state:u32 engine_state:u32 gpu_id:u32 csg_slots_total:u32 csg_slots_used:u32 user_as_total:u32 user_as_used:u32 ' +
                'render_files:u32 groups:u32 vms:u32 syncobjs:u32 user_mappings:u32 bo_count:u64 bo_bytes:u64 kernel_bo_bytes:u64 ' +
                'jobs_submitted:u64 jobs_completed:u64 reset_count:u64 last_reset_reason:u32 watchdog_ms:u32 job_timeout_ms:u32 ' +
                'orphan_mappings:u32 engine_reset_count:u64 reserved:u64[7]'
}
$Expect1Size = [ordered]@{ REQ_HDR = 32; ENGINE_CTL = 32; DEVICE_INFO = 176 }
$Expect1Offset = [ordered]@{ 'REQ_HDR.status' = 16; 'DEVICE_INFO.bo_count' = 48; 'DEVICE_INFO.last_reset_reason' = 96
  'DEVICE_INFO.engine_reset_count' = 112 }
# rk3588gpu_wddm.h 的 Escape 信封 rkgpu_esc_hdr 与 0xE01 计数块 rkgpu_diag_counters（ABI 3：1048 B，ABI 2 时 920 B；
# 计数全 u32；paging_ext / alloc 在尾部追加，已有偏移不变）。字段名照头文件；大小/偏移是头文件 RKGPU_W_STATIC_ASSERT 的值。-EmitC 对它们逐字段生成 C_ASSERT。
# 诊断段 0x800～0x814 的参数结构用上面 $LayoutSpec 的 KMDF 布局：rk3588gpu_ioctl.h 的 RK3588GPU_* 就是共享头 §4 rkgpu_esc_* 的别名。
$LayoutWSpec = [ordered]@{
  ESC_HDR       = 'magic:u32 abi:u32 total_size:u32 args_size:u32 status:i32 code:u32 user_tag:u64'
  # 0x816 BSTOR_PEEK 的入参与出参（共享头 §4；不随 rk3588gpu_ioctl.h，只在本头）
  BSTOR_IN      = 'Label:u64 Offset:u32 Flags:u32 Write:u8[16]'
  BSTOR_OUT     = 'Found:u32 Size:u32 Read:u8[16]'
  UNKNOWN_QAI   = 'type:u32 count:u32'
  DIAG_PAGING   = 'op:u32[32] immediate:u32 records:u32 executed:u32 insufficient:u32 pte_written:u32 bad:u32 reserved_hits:u32 ' +
                  'evict_notify:u32 process_created:u32 process_destroyed:u32 resv_ok:u32 resv_fail:u32 set_root:u32 dc_clean:u32 reserved:u32[2]'
  # ABI 3 追加的分页扩展与分配计数（共享头 §6 rkgpu_diag_paging_ext / rkgpu_diag_alloc）
  DIAG_PAGING_EXT = 'resv_rewrite:u32 resv_unlink:u32 resv_leaf_write:u32 leaf_alloc:u32 leaf_free:u32 leaf_fail:u32 excl_mismatch:u32 ' +
                    'halloc_ours:u32 halloc_foreign:u32 halloc_null:u32 as_flush:u32 as_flush_fail:u32 root_as_update:u32 proc_gone:u32 ' +
                    'kobj_map:u32 kobj_unmap:u32 kobj_fail:u32 resv_relink_l2:u32 reserved:u32[2]'   # ABI 4：占用原 reserved[0]
  DIAG_ALLOC    = 'created:u32 destroyed:u32 freed:u32 opened:u32 closed:u32 rejected:u32 bad_handle:u32 resident_on:u32 resident_off:u32 ' +
                  'residency_foreign:u32 null_submits:u32 reserved:u32'
  DIAG_COUNTERS = 'magic:u32 abi:u32 size:u32 flags:u32 qai_slots:u32 ddi_slots:u32 ddi_count:u32 irq_lines:u32 qai:u32[64] ddi:u32[64] ' +
                  'isr_claimed:u32[3] isr_not_ours:u32[3] isr_while_off:u32[3] dpc:u32 notify_interrupt:u32 escape_by_seg:u32[3] ' +
                  'unknown_qai_total:u32 unknown_qai_slots:u32 unknown_qai:UNKNOWN_QAI[8] paging:DIAG_PAGING esc_process_id:u64 ' +
                  'esc_thread_id:u64 esc_irql:u32 esc_flags:u32 reserved:u64[4] paging_ext:DIAG_PAGING_EXT alloc:DIAG_ALLOC'
  # 0xE03 DISP_STATE（共享头 §16）
  # Reserved[8]：第 2 版恒 0（Present 计数在出参末尾的追加块里，见 Get-DispPresentText）；第 1 版装 Present 计数
  # （见 Get-DispPresentV1Text）
  DISP_STATE    = 'Size:u32 Version:u32 GpuDisplay:u32 PortMask:u32 ConnectedMask:u32 ConnectedSeq:u32 ApertureBase:u64 ApertureSize:u64 ' +
                  'MappedBytes:u64 MapCount:u64 UnmapCount:u64 FaultCount:u64 TestAllocAddr:u64 TestAllocSeg:u32 AddrForm:u32 ' +
                  'ScanPa:u64[2] VsyncCount:u64 IsrCount:u64 FlipCount:u64 FlipReject:u64 Mode:u32[2][4] Reserved:u32[8]'
  # 0xE0E DISP_PORTS（共享头 §16g）：每口 128 B，两个口平铺；块头 16 B，末尾七项合计与保留。字段名与头文件逐字段相同。
  DISP_PORTS_PORT = 'Port:u32 Flags:u32 ElapsedMs:u32 AgeMs:u32 PreferredW:u32 PreferredH:u32 PreferredHz:u32 ' +
                    'CommittedW:u32 CommittedH:u32 CommittedHz:u32 Step:u32 Reserved:u32 Receiver:char[16] Reason:char[64]'
  # 0xE11 VIDEO_UNITS（共享头 §16j）：每个视频单元一份 264 B，14 份平铺；块头 48 B。字段名与头文件逐字段相同。
  VIDEO_UNITS_UNIT = 'flags:u32 step:u32 chain_step:u32 elapsed_ms:u32 age_ms:u32 state:u32 up_count:u32 down_count:u32 ' +
                     'last_value:u32 last_read:u32 hwid:u32 reserved:u32 name:char[24] line:char[192]'
  VIDEO_UNITS   = 'size:u32 version:u32 query_ms:u32 unit_count:u32 nodes:u32 components:u32 reported:u32 rtpm_mode:u32 ' +
                  'powered:u32 ready:u32 switching:u32 reserved:u32 Unit:VIDEO_UNITS_UNIT[14]'
  DISP_PORTS    = 'size:u32 version:u32 query_ms:u32 port_count:u32 Port:DISP_PORTS_PORT[2] ' +
                  'hwfq_queued:u32 hwfq_shown:u32 hwfq_late:u32 hwfq_cancelled:u32 hwfq_flushed:u32 hwfq_os_late:u32 ' +
                  'hwfq_layers:u32 reserved:u32'
  # 0xE10 DISP_WB（共享头 §16i）：入参 16 B、出参固定部分 96 B；读出时出参之后接数据。
  DISP_WB_IN    = 'Op:u32 Port:u32 Offset:u32 Bytes:u32'
  DISP_WB_OUT   = 'Version:u32 Status:i32 Reason:u32 Port:u32 Vp:u32 SrcW:u32 SrcH:u32 OutW:u32 OutH:u32 Stride:u32 ' +
                  'Format:u32 ScaleX:u32 YThrow:u32 Polarity:u32 Seq:u32 FsWaited:u32 ElapsedUs:u32 TailDirty:u32 ' +
                  'RawBefore:u32 RawAfter:u32 VpRawBefore:u32 VpRawAfter:u32 Step:u32 Reserved:u32'
  # 0xE0F DISP_FLIP_REJECT（共享头 §16h）：入参 8 B、出参 16 B，字段名与头文件逐字段相同
  FLIP_REJECT_IN  = 'Value:u32 Reserved:u32'
  FLIP_REJECT_OUT = 'size:u32 version:u32 applied:u32 done:u32'
  # 0xE04 DISP_LINK（共享头 §16b；每口一列 u32[2]，下标 = 端口号，字段顺序与头文件逐字段相同；
  # 尾部 ScdcErrLane0/1/2 与 ScdcErrAgeMs 四格只有第二个口读得到（查询在端口 0 不发 DDC），所以是单值不是 [2]）
  DISP_LINK     = 'Size:u32 Version:u32 GpuDisplay:u32 PortMask:u32 Lit:u32[2] PixelKhz:u32[2] CharRateKhz:u32[2] TmdsRateKhz:u32[2] ' +
                  'Lane140:u32[2] LnTop804:u32[2] ScrambleState:u32[2] ScrambLast:u32[2] ClkSrc109:u32[2] ScdcPresent:u32[2] ' +
                  'SinkVer:u32[2] Scdc20:u32[2] Scdc21:u32[2] Scdc40:u32[2] RegAgeMs:u32[2] WriteCount:u32[2] FailCount:u32[2] ' +
                  'RestoreCount:u32[2] LastWhy:u32[2] LinkMaxKhz:u32[2] LinkWhy:u32[2] ModeWidth:u32[2] ModeHeight:u32[2] ' +
                  'VpHTotal:u32[2] VpVTotal:u32[2] VpHActive:u32[2] VpVActive:u32[2] IntRaw:u32[2] ' +
                  'ScdcErrLane0:u32 ScdcErrLane1:u32 ScdcErrLane2:u32 ScdcErrAgeMs:u32 DeepPack:u32[2] DeepTmdsKhz:u32[2]'
  # 0xE04 第 2 版的诊断段（共享头 §16b 的 rkgpu_disp_diag_tgt）：一个目标 10 个 u32，次序即偏移；字段名与
  # dispmprt.h 的对应枚举同值（取值与名字见 Get-DispLinkDiagText 的名字表）
  DISP_DIAG_TGT = 'Connectivity:u32 Topology:u32 LinkState:u32 ModeSet:u32 MonitorState:u32 ScanoutState:u32 ' +
                  'ErrorState:u32 Bandwidth:u32 BufferCrc:u32 SubStatus:u32'
  # 0xE04 第 2 版出参（392 B）：第 1 版整块 + 三个目标各一段诊断；块头在 Link 里（Size 392、Version 2）
  DISP_LINK2    = 'Link:DISP_LINK Tgt:DISP_DIAG_TGT[3]'
  # 0xE0D DISP_RESET 的出参（共享头 rkgpu_esc_disp_reset_out，160 B）。WDDM 驱动专有，rk3588gpu_ioctl.h 不给它起
  # RK3588GPU_* 别名，所以放在本表、按共享头的名字核对。StepUs 的下标 = 步骤码 - 1。
  DISP_RESET_OUT = 'Result:RESULT Version:u32 Code:u32 Seq:u32 StepsRun:u32 FailedStep:u32 LitBefore:u32 LitAfter:u32 ' +
                   'RegChangedMask:u32 RegBefore:u32[5] RegAfter:u32[5] StepUs:u64[9]'
  # 0xE05 DISP_HDCP（共享头 §16c；入参 8 B rkgpu_esc_hdcp_in、出参 64 B 全 u32，字段名与头文件逐字段相同）
  HDCP_IN       = 'port:u32 reserved:u32'
  DISP_HDCP     = 'port:u32 result:u32 read_mask:u32 ksv_ones:u32 bcaps:u32 hdcp2_version:u32 hdcp14:u32 repeater:u32 ' +
                  'hdcp22:u32 nacks:u32 timeouts:u32 elapsed_ms:u32 reserved:u32[4]'
  # 视频平台诊断：0xE07 VIDEO_PROBE（共享头 §16d；入参 8 B rkgpu_esc_video_probe_in、出参 2184 B 全 u32，
  # Snap 是三行 vdec0 快照各 23 个寄存器、Mmu 是两组 IOMMU 各 5 个寄存器（单元 1 与单元 3、4 时 [g][0]、[g][1]
  # 收组 g 的 DTE_ADDR 与 STATUS，单元 2 时 [0][0..2] 收 VSI 的 0x388/0x384/0x380）、SnapAv1 是三行 AV1 快照
  # 各 17 个寄存器、SnapVenc 是三行编码 CRU 快照各 6 个寄存器（版本 3）、SnapVdec1 是三行 vdec1 快照各 17 个
  # 寄存器（版本 4）、V121* 是 VDPU121 段的 43 个字（版本 5）、Jpgd* 是 rkjpegd 段的 43 个字（版本 6）、
  # JpeCoreMask/JpeCru* 与 Jpe[4] 是 VEPU121 段的 120 个字（版本 7）、RgaCoreMask 与 Rga[2] 是 RGA3 段的 81 个字
  # （版本 8）、Iep2 是 IEP2 段的 46 个字（版本 9）；字段名与头文件逐字段相同）
  # VEPU121 一个核的一段（共享头 §16d rkgpu_esc_video_probe_core）：26 个 u32，四个核按 Jpe[0..3] 平铺
  VIDEO_PROBE_JPE_CORE = 'CruUpClksel98:u32 CruUpGate44:u32 CruUpGate45:u32 CruUpRst44:u32 CruUpRst45:u32 ' +
                         'CruDownClksel98:u32 CruDownGate44:u32 CruDownGate45:u32 CruDownRst44:u32 CruDownRst45:u32 ' +
                         'IntStatus:u32 EncCtrl:u32 StrmLimit:u32 ' +
                         'MmuPreDte:u32 MmuPreStatus:u32 MmuPreIntMask:u32 MmuPreAutoGating:u32 ' +
                         'MmuOnDte:u32 MmuOnStatus:u32 MmuOnIntMask:u32 MmuOnAutoGating:u32 ' +
                         'ForceResetPolls:u32 DtePreRst:u32 DtePostRst:u32 StatusPostRst:u32 ClrCache:u32'
  # RGA3 一个核的一段（共享头 §16d rkgpu_esc_video_probe_rga3）：40 个 u32，两个核按 Rga[0..1] 平铺
  VIDEO_PROBE_RGA3 = 'Path:u32 CruPre:u32[6] CruUp:u32[6] CruDown:u32[6] ' +
                     'SysCtrl:u32 Version:u32 IntRaw:u32 RoSrst:u32 Status0:u32 CmdState:u32 ' +
                     'MmuPreDte:u32 MmuPreStatus:u32 MmuPreIntMask:u32 MmuPreAutoGating:u32 ' +
                     'MmuOnDte:u32 MmuOnStatus:u32 MmuOnIntMask:u32 MmuOnAutoGating:u32 ' +
                     'ForceResetPolls:u32 DtePreRst:u32 DtePostRst:u32 StatusPostRst:u32 VerPostRst:u32 ' +
                     'FailStage:u32 FailStep:u32'
  # IEP2 一段（共享头 §16d rkgpu_esc_video_probe_iep2）：46 个 u32（45 个有效字 + 1 个补齐字）
  VIDEO_PROBE_IEP2 = 'Path:u32 CruPre:u32[6] CruUp:u32[6] CruDown:u32[6] ' +
                     'WorkMode:u32 Status:u32 IntSts:u32 IntRaw:u32 Version:u32 ' +
                     'MmuPreDte:u32 MmuPreStatus:u32 MmuPreIntMask:u32 MmuPreAutoGating:u32 ' +
                     'MmuOnDte:u32 MmuOnStatus:u32 MmuOnIntMask:u32 MmuOnAutoGating:u32 ' +
                     'ForceResetPolls:u32 SoftPolls:u32 SoftOk:u32 ' +
                     'StatusPreSoftRst:u32 DtePreSoftRst:u32 StatusPostSoftRst:u32 DtePostSoftRst:u32 ' +
                     'MmuStatusPostSoftRst:u32 DtePostRst:u32 StatusPostRst:u32 VerPostRst:u32 ' +
                     'FailStage:u32 FailStep:u32 Reserved:u32'
  VIDEO_PROBE_IN  = 'unit:u32 mode:u32'
  VIDEO_PROBE_OUT = 'Version:u32 Result:u32 FailStage:u32 FailStep:u32 FailOffset:u32 FailExpect:u32 FailValue:u32 ElapsedUs:u32 ' +
                    'Snap:u32[3][23] HwId:u32 Mmu:u32[2][5] Reserved:u32[2] SnapAv1:u32[3][17] Reserved2:u32 SnapVenc:u32[3][6] ' +
                    'SnapVdec1:u32[3][17] Reserved3:u32 ' +
                    'V121CruPreClksel98:u32 V121CruPreClksel99:u32 V121CruPreGate44:u32 V121CruPreGate45:u32 ' +
                    'V121CruPreRst44:u32 V121CruPreRst45:u32 ' +
                    'V121CruUpClksel98:u32 V121CruUpClksel99:u32 V121CruUpGate44:u32 V121CruUpGate45:u32 ' +
                    'V121CruUpRst44:u32 V121CruUpRst45:u32 ' +
                    'V121CruDownClksel98:u32 V121CruDownClksel99:u32 V121CruDownGate44:u32 V121CruDownGate45:u32 ' +
                    'V121CruDownRst44:u32 V121CruDownRst45:u32 ' +
                    'V121IntStatus:u32 V121SoftRst:u32 V121StrmBase:u32 ' +
                    'V121MmuPreFrDte:u32 V121MmuPreFrStatus:u32 V121MmuPreFrIntMask:u32 V121MmuPreFrAutoGating:u32 ' +
                    'V121MmuPostOnDte:u32 V121MmuPostOnStatus:u32 V121MmuPostOnIntMask:u32 V121MmuPostOnAutoGating:u32 ' +
                    'V121SoftRstRead0:u32 V121SoftRstRead1:u32 V121SoftRstRead2:u32 V121SoftRstRead3:u32 V121SoftRstRead4:u32 ' +
                    'V121SoftRstRead5:u32 V121SoftRstRead6:u32 V121SoftRstRead7:u32 V121SoftRstRead8:u32 V121SoftRstRead9:u32 ' +
                    'V121DtePreSoftRst:u32 V121DtePostSoftRst:u32 V121ForceResetPolls:u32 V121ClrCache:u32 Reserved4:u32 ' +
                    'JpgdCruPreClksel98:u32 JpgdCruPreClksel99:u32 JpgdCruPreGate44:u32 JpgdCruPreGate45:u32 ' +
                    'JpgdCruPreRst44:u32 JpgdCruPreRst45:u32 ' +
                    'JpgdCruUpClksel98:u32 JpgdCruUpClksel99:u32 JpgdCruUpGate44:u32 JpgdCruUpGate45:u32 ' +
                    'JpgdCruUpRst44:u32 JpgdCruUpRst45:u32 ' +
                    'JpgdCruDownClksel98:u32 JpgdCruDownClksel99:u32 JpgdCruDownGate44:u32 JpgdCruDownGate45:u32 ' +
                    'JpgdCruDownRst44:u32 JpgdCruDownRst45:u32 ' +
                    'JpgdId:u32 JpgdIntStatus:u32 JpgdPerfCnt:u32 ' +
                    'JpgdMmuPreFrDte:u32 JpgdMmuPreFrStatus:u32 JpgdMmuPreFrIntMask:u32 JpgdMmuPreFrAutoGating:u32 ' +
                    'JpgdMmuPostOnDte:u32 JpgdMmuPostOnStatus:u32 JpgdMmuPostOnIntMask:u32 JpgdMmuPostOnAutoGating:u32 ' +
                    'JpgdSoftRstRead0:u32 JpgdSoftRstRead1:u32 JpgdSoftRstRead2:u32 JpgdSoftRstRead3:u32 JpgdSoftRstRead4:u32 ' +
                    'JpgdSoftRstRead5:u32 JpgdSoftRstRead6:u32 JpgdSoftRstRead7:u32 JpgdSoftRstRead8:u32 JpgdSoftRstRead9:u32 ' +
                    'JpgdDtePreSoftRst:u32 JpgdDtePostSoftRst:u32 JpgdMmuStatusPostSoftRst:u32 JpgdForceResetPolls:u32 ' +
                    'JpeCoreMask:u32 ' +
                    'JpeCruCommonClksel98:u32 JpeCruCommonGate44:u32 JpeCruCommonGate45:u32 JpeCruCommonRst44:u32 JpeCruCommonRst45:u32 ' +
                    'JpeCruLowClksel98:u32 JpeCruLowGate44:u32 JpeCruLowGate45:u32 JpeCruLowRst44:u32 JpeCruLowRst45:u32 ' +
                    'JpeCruEndClksel98:u32 JpeCruEndGate44:u32 JpeCruEndGate45:u32 JpeCruEndRst44:u32 JpeCruEndRst45:u32 ' +
                    'Jpe:VIDEO_PROBE_JPE_CORE[4] ' +
                    'RgaCoreMask:u32 Rga:VIDEO_PROBE_RGA3[2] ' +
                    'Iep2:VIDEO_PROBE_IEP2'
  # 0xE08 VIDEO_STATE（共享头 §16e；1400 B 全 u32，字段名与头文件逐字段相同，作业计数的名字与 "vdec: jobs:" 一行相同；
  # Running 表示 vdec0 能否接作业，按需上电下未上电也为 1；真实的上电状态由 0xE11 VIDEO_UNITS / gpudiag video units 读。
  # 版本 2 在 64 B 的 vdec0 段之后追加 AV1 段，版本 3 在 104 B 之后追加编码段，版本 4 在 144 B 之后追加在途作业段，
  # 版本 5 在 168 B 之后追加 VDPU121 段与 rkjpegd 段，版本 6 在 264 B 之后追加 vdec1 段、编码核 1 段与两个节点的
  # 两核调度段，版本 7 在 392 B 之后追加运行时电源的四项与 16 段，版本 8 在 1048 B 之后追加 VEPU121 四核的四段
  # （每段 12 个 u32，段号按核号、不按节点序），版本 9 在 1240 B 之后追加 RGA3 两核的两段（每段 12 个 u32，段号按
  # 核号）与 "RGA3" 节点的两核调度段（4 个 u32），版本 10 在 1352 B 之后追加 IEP2 段（12 个 u32），已有字段的偏移不变）
  # 运行时电源的一段（版本 7）：10 个 u32，段序等于组件序，每段 40 B。
  VIDEO_STATE_RTPM_SEG = 'Node:u32 FState:u32 ToF1:u32 ToF0:u32 Refused:u32 ArrivedInF1:u32 Fail:u32 ' +
                         'LastDownUs:u32 LastUpUs:u32 MaxUpUs:u32'
  VIDEO_STATE     = 'Size:u32 Version:u32 Nodes:u32 VideoEnable:u32 Running:u32 Submit:u32 Ok:u32 Start:u32 Done:u32 Fail:u32 ' +
                    'Timeout:u32 Reject:u32 Nostart:u32 Queued:u32 Preempt:u32 Last:u32 Av1Submit:u32 Av1Ok:u32 Av1Start:u32 Av1Done:u32 Av1Fail:u32 Av1Timeout:u32 Av1Reset:u32 Av1Reject:u32 Av1Fault:u32 Av1Last:u32 ' +
                    'EncSubmit:u32 EncOk:u32 EncStart:u32 EncDone:u32 EncFail:u32 EncTimeout:u32 EncReset:u32 EncReject:u32 EncFault:u32 EncLast:u32 ' +
                    'VdecNode:u32 VdecInflightMax:u32 Av1Node:u32 Av1InflightMax:u32 EncNode:u32 EncInflightMax:u32 ' +
                    'LegSubmit:u32 LegOk:u32 LegStart:u32 LegDone:u32 LegFail:u32 LegTimeout:u32 LegReset:u32 LegReject:u32 LegFault:u32 LegLast:u32 LegNode:u32 LegInflightMax:u32 ' +
                    'JpgSubmit:u32 JpgOk:u32 JpgStart:u32 JpgDone:u32 JpgFail:u32 JpgTimeout:u32 JpgReset:u32 JpgReject:u32 JpgFault:u32 JpgLast:u32 JpgNode:u32 JpgInflightMax:u32 ' +
                    'Vd1Submit:u32 Vd1Ok:u32 Vd1Start:u32 Vd1Done:u32 Vd1Fail:u32 Vd1Timeout:u32 Vd1Reset:u32 Vd1Reject:u32 Vd1Fault:u32 Vd1Last:u32 Vd1Node:u32 Vd1InflightMax:u32 ' +
                    'Ve1Submit:u32 Ve1Ok:u32 Ve1Start:u32 Ve1Done:u32 Ve1Fail:u32 Ve1Timeout:u32 Ve1Reset:u32 Ve1Reject:u32 Ve1Fault:u32 Ve1Last:u32 Ve1Node:u32 Ve1InflightMax:u32 ' +
                    'DecMcNodeInflightMax:u32 DecMcPairStart:u32 DecMcOrderHeld:u32 DecMcOrderHeldMax:u32 ' +
                    'EncMcNodeInflightMax:u32 EncMcPairStart:u32 EncMcOrderHeld:u32 EncMcOrderHeldMax:u32 ' +
                    'RtpmMode:u32 RtpmComps:u32 RtpmPmState:u32 RtpmIdleMs:u32 RtpmSeg:VIDEO_STATE_RTPM_SEG[16] ' +
                    'Jpe0Submit:u32 Jpe0Ok:u32 Jpe0Start:u32 Jpe0Done:u32 Jpe0Fail:u32 Jpe0Timeout:u32 Jpe0Reset:u32 Jpe0Reject:u32 Jpe0Fault:u32 Jpe0Last:u32 Jpe0Node:u32 Jpe0InflightMax:u32 ' +
                    'Jpe1Submit:u32 Jpe1Ok:u32 Jpe1Start:u32 Jpe1Done:u32 Jpe1Fail:u32 Jpe1Timeout:u32 Jpe1Reset:u32 Jpe1Reject:u32 Jpe1Fault:u32 Jpe1Last:u32 Jpe1Node:u32 Jpe1InflightMax:u32 ' +
                    'Jpe2Submit:u32 Jpe2Ok:u32 Jpe2Start:u32 Jpe2Done:u32 Jpe2Fail:u32 Jpe2Timeout:u32 Jpe2Reset:u32 Jpe2Reject:u32 Jpe2Fault:u32 Jpe2Last:u32 Jpe2Node:u32 Jpe2InflightMax:u32 ' +
                    'Jpe3Submit:u32 Jpe3Ok:u32 Jpe3Start:u32 Jpe3Done:u32 Jpe3Fail:u32 Jpe3Timeout:u32 Jpe3Reset:u32 Jpe3Reject:u32 Jpe3Fault:u32 Jpe3Last:u32 Jpe3Node:u32 Jpe3InflightMax:u32 ' +
                    'Rg0Submit:u32 Rg0Ok:u32 Rg0Start:u32 Rg0Done:u32 Rg0Fail:u32 Rg0Timeout:u32 Rg0Reset:u32 Rg0Reject:u32 Rg0Fault:u32 Rg0Last:u32 Rg0Node:u32 Rg0InflightMax:u32 ' +
                    'Rg1Submit:u32 Rg1Ok:u32 Rg1Start:u32 Rg1Done:u32 Rg1Fail:u32 Rg1Timeout:u32 Rg1Reset:u32 Rg1Reject:u32 Rg1Fault:u32 Rg1Last:u32 Rg1Node:u32 Rg1InflightMax:u32 ' +
                    'RgMcNodeInflightMax:u32 RgMcPairStart:u32 RgMcOrderHeld:u32 RgMcOrderHeldMax:u32 ' +
                    'IepSubmit:u32 IepOk:u32 IepStart:u32 IepDone:u32 IepFail:u32 IepTimeout:u32 IepReset:u32 IepReject:u32 IepFault:u32 IepLast:u32 IepNode:u32 IepInflightMax:u32'
}
$ExpectWSize = [ordered]@{ ESC_HDR = 32; UNKNOWN_QAI = 8; DIAG_PAGING = 192; DIAG_PAGING_EXT = 80; DIAG_ALLOC = 48; DIAG_COUNTERS = 1048
                          DISP_STATE = 200; DISP_PORTS_PORT = 128; DISP_PORTS = 304; DISP_LINK = 272; HDCP_IN = 8; DISP_HDCP = 64
                          VIDEO_UNITS_UNIT = 264; VIDEO_UNITS = 3744
                          FLIP_REJECT_IN = 8; FLIP_REJECT_OUT = 16; DISP_WB_IN = 16; DISP_WB_OUT = 96
                          VIDEO_PROBE_IN = 8; VIDEO_PROBE_JPE_CORE = 104; DISP_DIAG_TGT = 40; DISP_LINK2 = 392; DISP_RESET_OUT = 160
                          VIDEO_PROBE_RGA3 = 160; VIDEO_PROBE_IEP2 = 184; VIDEO_PROBE_OUT = 2184
                          VIDEO_STATE_RTPM_SEG = 40; VIDEO_STATE = 1400; BSTOR_IN = 32; BSTOR_OUT = 24 }
$ExpectWOffset = [ordered]@{
  'ESC_HDR.status' = 16; 'ESC_HDR.code' = 20; 'DIAG_COUNTERS.qai' = 32; 'DIAG_COUNTERS.ddi' = 288; 'DIAG_COUNTERS.isr_claimed' = 544
  'BSTOR_IN.Write' = 16; 'BSTOR_OUT.Read' = 8                                                      # 共享头 §4（0x816）
  'DIAG_COUNTERS.unknown_qai' = 608; 'DIAG_COUNTERS.paging' = 672; 'DIAG_COUNTERS.esc_process_id' = 864
  'DIAG_COUNTERS.paging_ext' = 920; 'DIAG_COUNTERS.alloc' = 1000                                    # ABI 3
  'DISP_STATE.GpuDisplay' = 8; 'DISP_STATE.ApertureBase' = 24; 'DISP_STATE.MappedBytes' = 40        # 共享头 §16
  'DISP_PORTS.Port' = 16; 'DISP_PORTS.hwfq_queued' = 272                                            # 共享头 §16g
  'VIDEO_UNITS.unit_count' = 12; 'VIDEO_UNITS.Unit' = 48                                             # 共享头 §16j
  'VIDEO_UNITS_UNIT.name' = 48; 'VIDEO_UNITS_UNIT.line' = 72
  'DISP_PORTS_PORT.Receiver' = 48; 'DISP_PORTS_PORT.Reason' = 64; 'DISP_PORTS_PORT.Step' = 40
  'DISP_STATE.TestAllocAddr' = 72; 'DISP_STATE.ScanPa' = 88; 'DISP_STATE.Mode' = 136; 'DISP_STATE.Reserved' = 168
  'DISP_LINK.Lit' = 16; 'DISP_LINK.ScrambleState' = 64; 'DISP_LINK.RegAgeMs' = 128                  # 共享头 §16b
  'DISP_LINK.IntRaw' = 232; 'DISP_LINK.ScdcErrLane0' = 240; 'DISP_LINK.ScdcErrAgeMs' = 252
  'DISP_LINK.DeepPack' = 256; 'DISP_LINK.DeepTmdsKhz' = 264
  'DISP_DIAG_TGT.MonitorState' = 16; 'DISP_DIAG_TGT.SubStatus' = 36                                    # 共享头 §16b 第 2 版
  'DISP_LINK2.Link' = 0; 'DISP_LINK2.Tgt' = 272
  'DISP_RESET_OUT.Version' = 16; 'DISP_RESET_OUT.RegBefore' = 48; 'DISP_RESET_OUT.StepUs' = 88       # 0xE0D
  'FLIP_REJECT_OUT.applied' = 8; 'FLIP_REJECT_OUT.done' = 12                                          # 0xE0F
  'DISP_WB_OUT.Status' = 4; 'DISP_WB_OUT.Polarity' = 52; 'DISP_WB_OUT.TailDirty' = 68; 'DISP_WB_OUT.Step' = 88   # 0xE10
  'DISP_HDCP.read_mask' = 8; 'DISP_HDCP.hdcp14' = 24; 'DISP_HDCP.hdcp22' = 32; 'DISP_HDCP.reserved' = 48   # 共享头 §16c
  'VIDEO_PROBE_OUT.Snap' = 32; 'VIDEO_PROBE_OUT.HwId' = 308; 'VIDEO_PROBE_OUT.Mmu' = 312; 'VIDEO_PROBE_OUT.Reserved' = 352   # 视频平台诊断（共享头 §16d）
  'VIDEO_PROBE_OUT.SnapAv1' = 360; 'VIDEO_PROBE_OUT.Reserved2' = 564; 'VIDEO_PROBE_OUT.SnapVenc' = 568   # 版本 3 追加编码的 CRU 三行
  'VIDEO_PROBE_OUT.SnapVdec1' = 640; 'VIDEO_PROBE_OUT.Reserved3' = 844   # 版本 4 追加 vdec1 快照的三行
  'VIDEO_PROBE_OUT.V121CruPreClksel98' = 848; 'VIDEO_PROBE_OUT.V121ClrCache' = 1016; 'VIDEO_PROBE_OUT.Reserved4' = 1020   # 版本 5 追加 VDPU121 段（43 个字）
  'VIDEO_PROBE_OUT.JpgdCruPreClksel98' = 1024; 'VIDEO_PROBE_OUT.JpgdId' = 1096; 'VIDEO_PROBE_OUT.JpgdForceResetPolls' = 1192   # 版本 6 追加 rkjpegd 段（43 个字）
  'VIDEO_PROBE_OUT.JpeCoreMask' = 1196; 'VIDEO_PROBE_OUT.JpeCruCommonClksel98' = 1200; 'VIDEO_PROBE_OUT.JpeCruEndRst45' = 1256
  'VIDEO_PROBE_OUT.Jpe' = 1260   # 版本 7 追加 VEPU121 段（120 个字：段首 16 项 + 四个核各 26 项）
  'VIDEO_PROBE_JPE_CORE.CruDownClksel98' = 20; 'VIDEO_PROBE_JPE_CORE.IntStatus' = 40; 'VIDEO_PROBE_JPE_CORE.MmuPreDte' = 52
  'VIDEO_PROBE_JPE_CORE.MmuOnDte' = 68; 'VIDEO_PROBE_JPE_CORE.ForceResetPolls' = 84; 'VIDEO_PROBE_JPE_CORE.DtePreRst' = 88
  'VIDEO_PROBE_JPE_CORE.ClrCache' = 100
  'VIDEO_PROBE_OUT.RgaCoreMask' = 1676; 'VIDEO_PROBE_OUT.Rga' = 1680   # 版本 8 追加 RGA3 段（81 个字：段首 1 项 + 两个核各 40 项）
  'VIDEO_PROBE_RGA3.CruPre' = 4; 'VIDEO_PROBE_RGA3.CruUp' = 28; 'VIDEO_PROBE_RGA3.CruDown' = 52
  'VIDEO_PROBE_RGA3.SysCtrl' = 76; 'VIDEO_PROBE_RGA3.MmuPreDte' = 100; 'VIDEO_PROBE_RGA3.MmuOnDte' = 116
  'VIDEO_PROBE_RGA3.ForceResetPolls' = 132; 'VIDEO_PROBE_RGA3.DtePreRst' = 136; 'VIDEO_PROBE_RGA3.VerPostRst' = 148
  'VIDEO_PROBE_RGA3.FailStage' = 152
  'VIDEO_PROBE_OUT.Iep2' = 2000   # 版本 9 追加 IEP2 段（46 个字：45 个有效字 + 1 个补齐字）
  'VIDEO_PROBE_IEP2.CruPre' = 4; 'VIDEO_PROBE_IEP2.CruUp' = 28; 'VIDEO_PROBE_IEP2.CruDown' = 52
  'VIDEO_PROBE_IEP2.WorkMode' = 76; 'VIDEO_PROBE_IEP2.Version' = 92; 'VIDEO_PROBE_IEP2.MmuPreDte' = 96
  'VIDEO_PROBE_IEP2.MmuOnDte' = 112; 'VIDEO_PROBE_IEP2.ForceResetPolls' = 128; 'VIDEO_PROBE_IEP2.SoftPolls' = 132
  'VIDEO_PROBE_IEP2.StatusPreSoftRst' = 140; 'VIDEO_PROBE_IEP2.DtePostRst' = 160
  'VIDEO_PROBE_IEP2.FailStage' = 172; 'VIDEO_PROBE_IEP2.Reserved' = 180
  'VIDEO_STATE.Nodes' = 8; 'VIDEO_STATE.VideoEnable' = 12; 'VIDEO_STATE.Running' = 16; 'VIDEO_STATE.Submit' = 20; 'VIDEO_STATE.Last' = 60   # 共享头 §16e
  'VIDEO_STATE.Av1Submit' = 64; 'VIDEO_STATE.Av1Ok' = 68; 'VIDEO_STATE.Av1Start' = 72; 'VIDEO_STATE.Av1Done' = 76
  'VIDEO_STATE.Av1Fail' = 80; 'VIDEO_STATE.Av1Timeout' = 84; 'VIDEO_STATE.Av1Reset' = 88; 'VIDEO_STATE.Av1Reject' = 92
  'VIDEO_STATE.Av1Fault' = 96; 'VIDEO_STATE.Av1Last' = 100                      # 版本 2 追加的 AV1 段
  'VIDEO_STATE.EncSubmit' = 104; 'VIDEO_STATE.EncOk' = 108; 'VIDEO_STATE.EncStart' = 112; 'VIDEO_STATE.EncDone' = 116
  'VIDEO_STATE.EncFail' = 120; 'VIDEO_STATE.EncTimeout' = 124; 'VIDEO_STATE.EncReset' = 128; 'VIDEO_STATE.EncReject' = 132
  'VIDEO_STATE.EncFault' = 136; 'VIDEO_STATE.EncLast' = 140                      # 版本 3 追加的编码段
  'VIDEO_STATE.VdecNode' = 144; 'VIDEO_STATE.VdecInflightMax' = 148; 'VIDEO_STATE.Av1Node' = 152
  'VIDEO_STATE.Av1InflightMax' = 156; 'VIDEO_STATE.EncNode' = 160; 'VIDEO_STATE.EncInflightMax' = 164   # 版本 4 追加的在途作业段
  'VIDEO_STATE.LegSubmit' = 168; 'VIDEO_STATE.LegLast' = 204; 'VIDEO_STATE.LegNode' = 208; 'VIDEO_STATE.LegInflightMax' = 212
  'VIDEO_STATE.JpgSubmit' = 216; 'VIDEO_STATE.JpgLast' = 252; 'VIDEO_STATE.JpgNode' = 256; 'VIDEO_STATE.JpgInflightMax' = 260   # 版本 5 追加的两段
  'VIDEO_STATE.Vd1Submit' = 264; 'VIDEO_STATE.Vd1Last' = 300; 'VIDEO_STATE.Vd1Node' = 304; 'VIDEO_STATE.Vd1InflightMax' = 308
  'VIDEO_STATE.Ve1Submit' = 312; 'VIDEO_STATE.Ve1Last' = 348; 'VIDEO_STATE.Ve1Node' = 352; 'VIDEO_STATE.Ve1InflightMax' = 356   # 版本 6 追加的两个第二引擎段
  'VIDEO_STATE.DecMcNodeInflightMax' = 360; 'VIDEO_STATE.DecMcPairStart' = 364; 'VIDEO_STATE.DecMcOrderHeld' = 368
  'VIDEO_STATE.DecMcOrderHeldMax' = 372; 'VIDEO_STATE.EncMcNodeInflightMax' = 376; 'VIDEO_STATE.EncMcPairStart' = 380
  'VIDEO_STATE.EncMcOrderHeld' = 384; 'VIDEO_STATE.EncMcOrderHeldMax' = 388                            # 版本 6 追加的两个节点段
  'VIDEO_STATE.RtpmMode' = 392; 'VIDEO_STATE.RtpmComps' = 396; 'VIDEO_STATE.RtpmPmState' = 400
  'VIDEO_STATE.RtpmIdleMs' = 404; 'VIDEO_STATE.RtpmSeg' = 408
  'VIDEO_STATE_RTPM_SEG.LastDownUs' = 28; 'VIDEO_STATE_RTPM_SEG.MaxUpUs' = 36                          # 版本 7 追加的运行时电源段（每段 40 B）
  'VIDEO_STATE.Jpe0Submit' = 1048; 'VIDEO_STATE.Jpe0Last' = 1084; 'VIDEO_STATE.Jpe0Node' = 1088; 'VIDEO_STATE.Jpe0InflightMax' = 1092
  'VIDEO_STATE.Jpe1Submit' = 1096; 'VIDEO_STATE.Jpe1Last' = 1132; 'VIDEO_STATE.Jpe1Node' = 1136; 'VIDEO_STATE.Jpe1InflightMax' = 1140
  'VIDEO_STATE.Jpe2Submit' = 1144; 'VIDEO_STATE.Jpe2Last' = 1180; 'VIDEO_STATE.Jpe2Node' = 1184; 'VIDEO_STATE.Jpe2InflightMax' = 1188
  'VIDEO_STATE.Jpe3Submit' = 1192; 'VIDEO_STATE.Jpe3Last' = 1228; 'VIDEO_STATE.Jpe3Node' = 1232; 'VIDEO_STATE.Jpe3InflightMax' = 1236   # 版本 8 追加的 VEPU121 四核四段（每段 12 个字）
  'VIDEO_STATE.Rg0Submit' = 1240; 'VIDEO_STATE.Rg0Last' = 1276; 'VIDEO_STATE.Rg0Node' = 1280; 'VIDEO_STATE.Rg0InflightMax' = 1284
  'VIDEO_STATE.Rg1Submit' = 1288; 'VIDEO_STATE.Rg1Last' = 1324; 'VIDEO_STATE.Rg1Node' = 1328; 'VIDEO_STATE.Rg1InflightMax' = 1332
  'VIDEO_STATE.RgMcNodeInflightMax' = 1336; 'VIDEO_STATE.RgMcPairStart' = 1340; 'VIDEO_STATE.RgMcOrderHeld' = 1344
  'VIDEO_STATE.RgMcOrderHeldMax' = 1348                                              # 版本 9 追加的 RGA3 两核两段与节点段
  'VIDEO_STATE.IepSubmit' = 1352; 'VIDEO_STATE.IepLast' = 1388; 'VIDEO_STATE.IepNode' = 1392
  'VIDEO_STATE.IepInflightMax' = 1396                                                # 版本 10 追加的 IEP2 段（12 个字）
}
# 本脚本结构名 → 共享头 typedef 名（-EmitC 用）；KMDF 结构的 rkgpu_esc_* 名字一并核对（RK3588GPU_* 是它们的别名）
$WTypeName = [ordered]@{
  ESC_HDR = 'rkgpu_esc_hdr'; UNKNOWN_QAI = 'rkgpu_diag_unknown_qai'; DIAG_PAGING = 'rkgpu_diag_paging'; DIAG_COUNTERS = 'rkgpu_diag_counters'
  DIAG_PAGING_EXT = 'rkgpu_diag_paging_ext'; DIAG_ALLOC = 'rkgpu_diag_alloc'; DISP_STATE = 'rkgpu_disp_state'
  DISP_PORTS_PORT = 'rkgpu_disp_ports_port'; DISP_PORTS = 'rkgpu_disp_ports_out'                    # 共享头 §16g
  VIDEO_UNITS_UNIT = 'rkgpu_video_units_unit'; VIDEO_UNITS = 'rkgpu_video_units_out'              # 共享头 §16j
  DISP_LINK = 'rkgpu_disp_link'                                                                     # 共享头 §16b
  DISP_DIAG_TGT = 'rkgpu_disp_diag_tgt'; DISP_LINK2 = 'rkgpu_disp_link2'                            # 第 2 版的诊断段与 392 B 出参
  DISP_RESET_OUT = 'rkgpu_esc_disp_reset_out'                                                       # 0xE0D
  FLIP_REJECT_IN = 'rkgpu_esc_disp_flip_reject_in'; FLIP_REJECT_OUT = 'rkgpu_esc_disp_flip_reject_out'   # 0xE0F（共享头 §16h）
  DISP_WB_IN = 'rkgpu_esc_disp_wb_in'; DISP_WB_OUT = 'rkgpu_esc_disp_wb_out'                        # 0xE10（共享头 §16i）
  HDCP_IN = 'rkgpu_esc_hdcp_in'; DISP_HDCP = 'rkgpu_disp_hdcp'                                      # 共享头 §16c
  VIDEO_PROBE_IN = 'rkgpu_esc_video_probe_in'; VIDEO_PROBE_OUT = 'rkgpu_esc_video_probe_out'        # 视频平台诊断（共享头 §16d）
  VIDEO_PROBE_JPE_CORE = 'rkgpu_esc_video_probe_core'                                              # 单元 7 的一个核（版本 7 追加）
  VIDEO_PROBE_RGA3 = 'rkgpu_esc_video_probe_rga3'                                                  # 单元 8 的一个核（版本 8 追加）
  VIDEO_STATE = 'rkgpu_video_state'                                                                # 共享头 §16e
  VIDEO_STATE_RTPM_SEG = 'rkgpu_video_state_rtpm_seg'                                              # 共享头 §16e（版本 7 追加）
  RESULT = 'rkgpu_esc_result'; IRQ_INFO = 'rkgpu_esc_irq_info'; STATE = 'rkgpu_esc_state'; LOG_IN = 'rkgpu_esc_log_in'; LOG_OUT = 'rkgpu_esc_log_out'
  BSTOR_IN = 'rkgpu_esc_bstor_in'; BSTOR_OUT = 'rkgpu_esc_bstor_out'                                # 共享头 §4（0x816）
  REG_READ_IN = 'rkgpu_esc_reg_read_in'; REG_WRITE_IN = 'rkgpu_esc_reg_write_in'; REG_WRITE_OUT = 'rkgpu_esc_reg_write_out'
  PHYS_READ_IN = 'rkgpu_esc_phys_read_in'; PHYS_WRITE_IN = 'rkgpu_esc_phys_write_in'; IRQ_TEST_IN = 'rkgpu_esc_irq_test_in'
  IRQ_TEST_OUT = 'rkgpu_esc_irq_test_out'; PING_IN = 'rkgpu_esc_ping_in'; PING_OUT = 'rkgpu_esc_ping_out'; AS_DUMP_IN = 'rkgpu_esc_as_dump_in'
  AS_DUMP_OUT = 'rkgpu_esc_as_dump_out'; MCU_READ_IN = 'rkgpu_esc_mcu_read_in'; ACPI_EVAL_IN = 'rkgpu_esc_acpi_eval_in'
  ACPI_EVAL_OUT = 'rkgpu_esc_acpi_eval_out'; POWER_CYCLE_IN = 'rkgpu_esc_power_cycle_in'; POWER_CYCLE_OUT = 'rkgpu_esc_power_cycle_out'
  DISP_RESUME_OUT = 'rkgpu_esc_disp_resume_out'
}
# 码表入出参大小 ↔ 本脚本结构（启动时核对：$EscDefs 里的数与布局表算出来的一致）。@(入参结构或 '', 出参结构或 '', 出参附加字节)
$EscLayout = [ordered]@{
  GET_STATE = @('', 'STATE', 0); GET_LOG = @('LOG_IN', 'LOG_OUT', 1); READ_REG = @('REG_READ_IN', '', 4); WRITE_REG = @('REG_WRITE_IN', 'REG_WRITE_OUT', 0)
  IRQ_TEST = @('IRQ_TEST_IN', 'IRQ_TEST_OUT', 0); PING = @('PING_IN', 'PING_OUT', 0); AS_DUMP = @('AS_DUMP_IN', 'AS_DUMP_OUT', 0)
  MCU_READ = @('MCU_READ_IN', '', 4); ACPI_EVAL = @('ACPI_EVAL_IN', 'ACPI_EVAL_OUT', 0); READ_PHYS = @('PHYS_READ_IN', '', 4)
  WRITE_PHYS = @('PHYS_WRITE_IN', 'REG_WRITE_OUT', 0); DEVICE_INFO = @('DEVICE_INFO', 'DEVICE_INFO', 0); ENGINE_CTL = @('ENGINE_CTL', 'ENGINE_CTL', 0)
  POWER_CYCLE = @('POWER_CYCLE_IN', 'POWER_CYCLE_OUT', 0)
  DISP_RESUME = @('', 'DISP_RESUME_OUT', 0); DISP_RESET = @('', 'DISP_RESET_OUT', 0)
  BSTOR_PEEK = @('BSTOR_IN', 'BSTOR_OUT', 0)
  DIAG_COUNTERS = @('', 'DIAG_COUNTERS', 0)
  DISP_STATE = @('', 'DISP_STATE', 0)
  DISP_PORTS = @('', 'DISP_PORTS', 0)
  VIDEO_UNITS = @('', 'VIDEO_UNITS', 0)
  DISP_FLIP_REJECT = @('FLIP_REJECT_IN', 'FLIP_REJECT_OUT', 0)
  DISP_WB = @('DISP_WB_IN', 'DISP_WB_OUT', 0)
  DISP_LINK = @('', 'DISP_LINK', 0)
  DISP_HDCP = @('HDCP_IN', 'DISP_HDCP', 0)
  VIDEO_PROBE = @('VIDEO_PROBE_IN', 'VIDEO_PROBE_OUT', 0)
  VIDEO_STATE = @('', 'VIDEO_STATE', -1256)  # 最小出参是版本 3 的 144 字节：结构末尾 24 字节的在途作业段（版本 4）、96 字节的 VDPU121、rkjpegd 两段（版本 5）、128 字节的两个第二引擎段与两个节点段（版本 6）、656 字节的运行时电源四项与 16 段（版本 7）、192 字节的 VEPU121 四核四段（版本 8）、112 字节的 RGA3 两核两段与节点段（版本 9）与 48 字节的 IEP2 段（版本 10）不在最小出参里
}

$Prim = @{ i32 = 4; u32 = 4; u64 = 8; char = 1; u8 = 1; u16 = 2 }
$L = @{}
$AllSpecs = [ordered]@{}
foreach ($sk in $LayoutSpec.Keys) { $AllSpecs[$sk] = $LayoutSpec[$sk] }
foreach ($sk in $Layout1Spec.Keys) { $AllSpecs[$sk] = $Layout1Spec[$sk] }
foreach ($sk in $LayoutWSpec.Keys) { $AllSpecs[$sk] = $LayoutWSpec[$sk] }
foreach ($sname in $AllSpecs.Keys) {
  $off = 0; $align = 1; $fields = [Collections.Generic.List[object]]::new(); $by = @{}
  foreach ($tok in ($AllSpecs[$sname] -split '\s+' | Where-Object { $_ })) {
    if ($tok -notmatch '^(\w+):(\w+)((?:\[\d+\])*)$') { throw "internal: bad layout token '$tok' in $sname" }
    $fname = $Matches[1]; $type = $Matches[2]
    $dims = @([regex]::Matches($Matches[3], '\[(\d+)\]') | ForEach-Object { [int]$_.Groups[1].Value })
    $isArr = $dims.Count -gt 0
    $cnt = 1; foreach ($d in $dims) { $cnt *= $d }
    if ($Prim.ContainsKey($type)) { $es = $Prim[$type]; $ea = $Prim[$type]; $isStruct = $false }
    elseif ($L.ContainsKey($type)) { $es = $L[$type].Size; $ea = $L[$type].Align; $isStruct = $true }
    else { throw "internal: unknown type '$type' in $sname" }
    $off = [int]([Math]::Ceiling($off / $ea) * $ea)
    $f = [pscustomobject]@{ Name = $fname; Type = $type; Count = $cnt; IsArray = $isArr; Dims = $dims; IsStruct = $isStruct; ElemSize = $es; Offset = $off }
    $fields.Add($f); $by[$fname] = $f
    $off += $es * $cnt
    if ($ea -gt $align) { $align = $ea }
  }
  $size = [int]([Math]::Ceiling($off / $align) * $align)
  $L[$sname] = [pscustomobject]@{ Name = $sname; Size = $size; Align = $align; Fields = $fields; By = $by }
}
# 启动时核对（"结构体布局严格按头文件，用 C_ASSERT 过的大小写成常量并在脚本里校验"）
$layoutErrors = @()
foreach ($s in $ExpectSize.Keys) { if ($L[$s].Size -ne $ExpectSize[$s]) { $layoutErrors += "sizeof RK3588GPU_$s = $($L[$s].Size), C_ASSERT says $($ExpectSize[$s])" } }
foreach ($p in $ExpectOffset.Keys) {
  $s, $f = $p -split '\.'
  if ($L[$s].By[$f].Offset -ne $ExpectOffset[$p]) { $layoutErrors += "FIELD_OFFSET RK3588GPU_$s.$f = $($L[$s].By[$f].Offset), C_ASSERT says $($ExpectOffset[$p])" }
}
foreach ($s in $Expect1Size.Keys) { if ($L[$s].Size -ne $Expect1Size[$s]) { $layoutErrors += "sizeof struct rkgpu_$($s.ToLower()) = $($L[$s].Size), uapi says $($Expect1Size[$s])" } }
foreach ($p in $Expect1Offset.Keys) {
  $s, $f = $p -split '\.'
  if ($L[$s].By[$f].Offset -ne $Expect1Offset[$p]) { $layoutErrors += "offsetof rkgpu_$($s.ToLower()).$f = $($L[$s].By[$f].Offset), uapi says $($Expect1Offset[$p])" }
}
foreach ($s in $ExpectWSize.Keys) { if ($L[$s].Size -ne $ExpectWSize[$s]) { $layoutErrors += "sizeof $($WTypeName[$s]) = $($L[$s].Size), rk3588gpu_wddm.h says $($ExpectWSize[$s])" } }
foreach ($p in $ExpectWOffset.Keys) {
  $s, $f = $p -split '\.'
  if ($L[$s].By[$f].Offset -ne $ExpectWOffset[$p]) { $layoutErrors += "offsetof $($WTypeName[$s]).$f = $($L[$s].By[$f].Offset), rk3588gpu_wddm.h says $($ExpectWOffset[$p])" }
}
# Escape 码表的入出参大小 = 本脚本布局算出来的大小（两张表不会各说各话）
foreach ($n in $EscLayout.Keys) {
  $inS, $outS, $extra = $EscLayout[$n]
  $wantIn = if ($inS) { $L[$inS].Size } else { 0 }
  $wantOut = $(if ($outS) { $L[$outS].Size } else { 0 }) + $extra
  if ($EscDefs[$n][2] -ne $wantIn -or $EscDefs[$n][3] -ne $wantOut) { $layoutErrors += "escape $n in/out $($EscDefs[$n][2])/$($EscDefs[$n][3]), layouts say $wantIn/$wantOut" }
}
if ($layoutErrors) { [Console]::Error.WriteLine("gpudiag: layout table does not match the C_ASSERTs of rk3588gpu_ioctl.h / rk3588gpu_wddm.h:`n  " + ($layoutErrors -join "`n  ")); exit 2 }

function Read-Elem([byte[]]$b, [int]$o, [string]$type) {
  switch ($type) {
    'u8'  { return $b[$o] }
    'u16' { return [BitConverter]::ToUInt16($b, $o) }
    'u32' { return [BitConverter]::ToUInt32($b, $o) }
    'i32' { return [BitConverter]::ToUInt32($b, $o) }      # NTSTATUS：按 32 位无符号取，方便十六进制打印
    'u64' { return [BitConverter]::ToUInt64($b, $o) }
    default { return (Read-Struct $b $o $type) }
  }
}
# 从 $b 的 $base 处按结构 $name 解码成对象（缓冲区不够长时缺的部分按 0）
function Read-Struct([byte[]]$b, [int]$base, [string]$name) {
  $lay = $L[$name]
  if ($b.Length -lt $base + $lay.Size) { $t = [byte[]]::new($base + $lay.Size); [Array]::Copy($b, $t, $b.Length); $b = $t }
  $o = [ordered]@{}
  foreach ($f in $lay.Fields) {
    $at = $base + $f.Offset
    if ($f.Type -eq 'char') {
      $n = 0; while ($n -lt $f.Count -and $b[$at + $n] -ne 0) { $n++ }
      $o[$f.Name] = [Text.Encoding]::ASCII.GetString($b, $at, $n)
    } elseif ($f.IsArray) {
      $o[$f.Name] = @(for ($i = 0; $i -lt $f.Count; $i++) { Read-Elem $b ($at + $i * $f.ElemSize) $f.Type })
    } else {
      $o[$f.Name] = Read-Elem $b $at $f.Type
    }
  }
  return [pscustomobject]$o
}
function Write-Elem([byte[]]$b, [int]$o, [string]$type, $v) {
  switch ($type) {
    'u8'  { $b[$o] = [byte]$v }
    'u16' { [Array]::Copy([BitConverter]::GetBytes([uint16]$v), 0, $b, $o, 2) }
    'u32' { [Array]::Copy([BitConverter]::GetBytes([uint32]$v), 0, $b, $o, 4) }
    'i32' { [Array]::Copy([BitConverter]::GetBytes([uint32]$v), 0, $b, $o, 4) }
    'u64' { [Array]::Copy([BitConverter]::GetBytes([uint64]$v), 0, $b, $o, 8) }
    default { throw "internal: cannot encode nested struct $type" }
  }
}
# 按结构 $name 编码；$v 里没给的字段为 0
function New-Struct([string]$name, [hashtable]$v = @{}) {
  $lay = $L[$name]; $b = [byte[]]::new($lay.Size)
  foreach ($k in $v.Keys) {
    $f = $lay.By[$k]
    if (-not $f) { throw "internal: $name has no field $k" }
    if ($f.Type -eq 'char') {
      $s = [Text.Encoding]::ASCII.GetBytes([string]$v[$k])
      if ($s.Length -ge $f.Count) { throw "internal: $name.$k too long" }
      [Array]::Copy($s, 0, $b, $f.Offset, $s.Length)
    } elseif ($f.IsArray) {
      $arr = @($v[$k]); if ($arr.Count -gt $f.Count) { throw "internal: $name.$k has more than $($f.Count) elements" }
      for ($i = 0; $i -lt $arr.Count; $i++) { Write-Elem $b ($f.Offset + $i * $f.ElemSize) $f.Type $arr[$i] }
    } else { Write-Elem $b $f.Offset $f.Type $v[$k] }
  }
  return , $b
}

# =====================================================================================================================
# 输出与日志
# =====================================================================================================================
$script:ExitCode = 0
$script:Checks = [Collections.Generic.List[object]]::new()
$script:Calls = [Collections.Generic.List[object]]::new()
$script:Data = $null
$script:DriverLogText = ''
$script:LogPath = $null
$script:LogWarned = $false
$script:PreDenied = $false      # 开头的 GET_STATE 被驱动因权限拒绝（调用方不是 elevated 管理员）：主流程置位，提示据此选写法
$script:PreIo = $null           # snapshot 用的开头 GET_STATE 原始结果（失败时按节写 ENV，不中断其余各节）
$script:PreBadAbi = ''          # snapshot 用的开头 ABI 不符说明
$script:LastIo = $null          # 最近一次 Invoke-Gpu 的原始结果
$script:SnapSection = $null     # 非空时处于 snapshot 的某一节：Test-IoOk 改记 SnapErr、不打 ERROR 并继续其余各节
$script:SnapErr = $null

# 退出码优先级：2（请求失败）> 1（操作失败）> 3（核对不符）> 0
function Set-Exit([int]$code) {
  $rank = @{ 0 = 0; 3 = 1; 1 = 2; 2 = 3 }
  if ($rank[$code] -gt $rank[$script:ExitCode]) { $script:ExitCode = $code }
}
# 写穿追加一行（或一段）到当天的日志；打不开只警告一次
function Write-DiagLog([string]$s) {
  if (-not $script:LogPath) { return }
  try {
    $fs = [IO.FileStream]::new($script:LogPath, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite, 4096, [IO.FileOptions]::WriteThrough)
    try { $bytes = $Utf8.GetBytes($s + "`n"); $fs.Write($bytes, 0, $bytes.Length); $fs.Flush($true) } finally { $fs.Dispose() }
  } catch {
    if (-not $script:LogWarned) { $script:LogWarned = $true; [Console]::Error.WriteLine("gpudiag: warning: cannot append to $($script:LogPath): $($_.Exception.Message)") }
  }
}
# 控制台 + 日志（经 SSH 时要逐行 Flush，否则攒到最后才出来）
function Out-Line([string]$s = '') { [Console]::Out.WriteLine($s); [Console]::Out.Flush(); Write-DiagLog $s }
function Out-Text([string]$s) {
  if (-not $s) { return }
  if (-not $s.EndsWith("`n")) { $s += "`n" }
  [Console]::Out.Write($s); [Console]::Out.Flush(); Write-DiagLog $s.TrimEnd("`n")
}
function X8($v) { '0x{0:X8}' -f [uint64]$v }
function X16($v) { '0x{0:X16}' -f [uint64]$v }
function Format-Hex([byte[]]$b, [int]$max) {
  if ($null -eq $b -or $b.Length -eq 0) { return '-' }
  $n = [Math]::Min($b.Length, $max)
  $s = [BitConverter]::ToString($b, 0, $n).Replace('-', '').ToLower()
  $s = ($s -replace '(.{8})', '$1 ').TrimEnd()
  if ($n -lt $b.Length) { $s += " ...(+$($b.Length - $n) bytes)" }
  return $s
}
function Get-NtName($st) { $k = [int64]([uint32]$st); if ($NtNames.ContainsKey($k)) { $NtNames[$k] } else { '?' } }
# 驱动按 32 位原样报的取值（翻转拒绝的取值就是 NTSTATUS，例如 0xC000000D）：最高位为 1 的值按无符号的十六进制打，
# 查得到名字时附 NTSTATUS 名，查不到时附有符号值（负的源矩形一类的取值也走这一支）。不能用 [int] 转换：
# 3221225485 超过 Int32 的范围，转换直接抛异常，这一行之后的内容都不再输出。
function Format-DispValue($v) {
  if ($v -is [string]) { return $v }                     # 解不出来的字段已是一句带字段名的说明，照原样打
  $u = [uint32]$v
  if ($u -lt 0x80000000L) { return "$u" }
  $n = Get-NtName $u
  if ($n -ne '?') { return ('{0} ({1})' -f (X8 $u), $n) }
  return ('{0} ({1})' -f (X8 $u), ([int64]$u - 4294967296L))
}
function Get-StepName($st) { if ($StepNames.ContainsKey([int]$st)) { $StepNames[[int]$st] } else { '?' } }
# "键 值" 行；给了期望值就核对并记入 Checks（-Soft：不符只警告，不影响退出码）
function Show-KV([string]$key, [string]$text, [int]$width = 17) { Out-Line ('  {0} {1}' -f $key.PadRight($width), $text) }
function Format-DiagToken([AllowNull()][string]$Value) {
  if ($null -eq $Value -or $Value -eq '') { return '-' }
  $v = $Value -replace '\r?\n', ' '
  if ($v -match '[\s"=]') { return '"' + ($v.Replace('\', '\\').Replace('"', '\"')) + '"' }
  return $v
}
function Test-Expect([string]$key, $actual, $expected, [string]$text, [switch]$Soft, [string]$expText) {
  $ok = ([uint64]$actual -eq [uint64]$expected)
  if (-not $expText) { $expText = X8 $expected }
  $mark = if ($ok) { 'ok' } elseif ($Soft) { "WARN expected $expText" } else { "FAIL expected $expText" }
  Show-KV $key "$text  [$mark]"
  $script:Checks.Add([pscustomobject]@{ Name = $key; Actual = [uint64]$actual; Expected = [uint64]$expected; ActualText = $text; ExpectedText = $expText; Ok = $ok; Soft = [bool]$Soft })
  if (-not $ok -and -not $Soft) { Set-Exit 3 }
}
function Test-Cond([string]$key, [bool]$ok, [string]$text, [string]$want, [switch]$Soft) {
  $mark = if ($ok) { 'ok' } elseif ($Soft) { "WARN want $want" } else { "FAIL want $want" }
  Show-KV $key "$text  [$mark]"
  $script:Checks.Add([pscustomobject]@{ Name = $key; Actual = $text; Expected = $want; ActualText = $text; ExpectedText = $want; Ok = $ok; Soft = [bool]$Soft })
  if (-not $ok -and -not $Soft) { Set-Exit 3 }
}

# 数字参数：十进制、0x 十六进制；负数按 32 位补码（PowerShell 有时把 0xFFFFFFFF 变成 -1）
function ConvertTo-Num([string]$s, [string]$what, [uint64]$max = [uint64]::MaxValue) {
  if ($null -eq $s -or $s -eq '') { throw [Management.Automation.PSArgumentException]::new("missing $what") }
  $t = $s.Trim(); $u = [uint64]0
  try {
    if ($t -match '^-\d+$') {
      $v = [int64]$t; if ($v -lt [int32]::MinValue) { throw 'range' }
      $u = [uint64]($v -band 0xFFFFFFFFL)
    } elseif ($t -match '^0[xX][0-9a-fA-F_]+$') { $u = [Convert]::ToUInt64(($t.Substring(2) -replace '_', ''), 16) }
    elseif ($t -match '^\d+$') { $u = [uint64]::Parse($t) }
    else { throw 'syntax' }
  } catch { throw [Management.Automation.PSArgumentException]::new("bad number for ${what}: '$s'") }
  if ($u -gt $max) { throw [Management.Automation.PSArgumentException]::new("$what out of range (max $(X16 $max)): $s") }
  return $u
}
function Get-Arg([int]$i, [string]$what) { if ($Rest.Count -le $i) { throw [Management.Automation.PSArgumentException]::new("missing $what") }; return $Rest[$i] }

# 在主流程打开适配器之前校验，参数错误时连 GET_STATE 也不发。
function Get-PowerCycleArgs([string[]]$Arguments) {
  if ($Arguments.Count -gt 2) {
    throw [Management.Automation.PSArgumentException]::new("powercycle: expected [off_ms] [wait_ms], got extra argument '$($Arguments[2])'")
  }
  $values = [uint32[]]@(100, 600)
  $names = @('off_ms', 'wait_ms')
  $limits = @(500, 60000)
  for ($i = 0; $i -lt $Arguments.Count; $i++) {
    try {
      $values[$i] = ConvertTo-Num $Arguments[$i] $names[$i] $limits[$i]
    } catch [Management.Automation.PSArgumentException] {
      throw [Management.Automation.PSArgumentException]::new("powercycle: $($names[$i]) '$($Arguments[$i])' must be in 0..$($limits[$i])")
    }
  }
  return @{ OffMs = $values[0]; WaitMs = $values[1] }
}

# =====================================================================================================================
# 传输：WDDM 驱动走 D3DKMT Escape / KMDF 回退包走 IOCTL / mock（电脑上测试）
# =====================================================================================================================
$script:Mock = $false
$script:Transport = $null       # 'escape' | 'ioctl' | 'mock'：第一次发请求前由 Resolve-Transport 定
$NativeDllVer = '1.0.34477.7694'
$script:Adapter = $null         # escape：选中的适配器（[Rk3588GpuW.AdapterInfo]）
$script:MockEscCodes = @()      # mock 能按 Escape 语义回答的码（由 mock 自己声明；空 = 只模拟 KMDF IOCTL）
if ($env:RK3588GPU_MOCK) {
  . $env:RK3588GPU_MOCK                 # 定义 Invoke-MockIoctl（只用于电脑上测试；KMDF IOCTL 语义）
  $script:Mock = $true
} elseif (-not ('Rk3588GpuW.Kmt' -as [type])) {
  $dllLoaded = $false
  $dllReason = 'absent'
  $dllName = 'gpudiag.native.dll'
  $dllCandidates = @(if (-not [string]::IsNullOrEmpty($env:GPUWIN_BOARD_TOOLS_DIR)) {
    Join-Path $env:GPUWIN_BOARD_TOOLS_DIR $dllName
  } elseif ($PSScriptRoot) {
    Join-Path $PSScriptRoot $dllName
    Join-Path $PSScriptRoot "lib\$dllName"
  })
  foreach ($cand in $dllCandidates) {
    if (-not (Test-Path -LiteralPath $cand -PathType Leaf)) { continue }
    try {
      $gotVer = [System.Reflection.AssemblyName]::GetAssemblyName($cand).Version.ToString()
      if ($gotVer -eq $NativeDllVer) {
        $null = [System.Reflection.Assembly]::LoadFrom($cand)
        if ('Rk3588GpuW.Kmt' -as [type]) { $dllLoaded = $true; break }
        $dllReason = 'missing_type'
      } else {
        $dllReason = $gotVer
      }
    } catch {
      $dllReason = 'unreadable'
    }
  }
  if (-not $dllLoaded) {
    [Console]::Error.WriteLine(('ENV gpudiag case=preload obj=assembly field=version want={0} got={1} ctx="dll={2},fallback=inline"' -f $NativeDllVer, $dllReason, $dllName))
    # 命名空间 Rk3588GpuW（不是旧版的 Rk3588Gpu）：install-gpu.ps1 在同一进程里可能先后调新旧两版 gpudiag，同名类型再 Add-Type 会失败
    Add-Type -TypeDefinition @'
#pragma warning disable 0649, 0169
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace Rk3588GpuW {
  public sealed class IoResult {
    public int Error;          // 0 = 成功；IOCTL：Win32 错误码（GetLastError）；Escape：1（详情在 Nt / Status / Stage）
    public bool OpenFailed;    // IOCTL：CreateFileW 失败；Escape：OpenAdapterFromLuid / CreateDevice 失败
    public int Returned;       // 返回的字节数（Escape、stage-0 风格代码：出参 args_size）
    public byte[] Output;      // 输出截到 Returned 长度
    public double ElapsedUs;   // 仅 DeviceIoControl / D3DKMTEscape
    public bool Esc;           // true = 走的是 D3DKMTEscape
    public string Name;        // Escape：代码名
    public uint Nt;            // Escape：失败的 D3DKMT 调用的 NTSTATUS（0 = escape 到达了驱动）
    public uint Status;        // Escape：信封状态（rkgpu_esc_hdr.status）
    public string Stage;       // Escape：open_adapter / create_device / escape / envelope / no_adapter
    public int ArgsOut;        // Escape：调用后的 rkgpu_esc_hdr.args_size
    public uint Tid;           // Escape：调用 D3DKMTEscape 的 OS 线程 id（escctx）
  }
  public sealed class AdapterInfo {
    public long Luid; public string Desc = ""; public bool Ours; public string How = ""; public uint NtPriv; public uint NtDesc;
    public uint NtType = 0xC0000001u; public uint TypeValue;   // QAI(ADAPTERTYPE)（bit0 render、bit1 display、bit2 soft）
    public byte[] Priv;                                         // UMDRIVERPRIVATE 的应答原样（Get-QaiHw 从中取 GPU 号与核掩码）
  }
  public sealed class EscResult { public uint Nt; public string Stage = ""; public double ElapsedUs; public uint Tid; }

  // KMDF 驱动：\\.\rk3588gpu + DeviceIoControl
  public static class Native {
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr sa, uint disposition, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, byte[] inBuf, int inLen, byte[] outBuf, int outLen, out int returned, IntPtr overlapped);

    // 打开设备、发一个 IOCTL，再关掉句柄（调用之间不保留句柄）。
    public static IoResult Call(string path, uint code, byte[] input, int outLen) {
      IoResult r = new IoResult();
      r.Output = new byte[0];
      using (SafeFileHandle h = CreateFileW(path, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
        if (h.IsInvalid) { r.Error = Marshal.GetLastWin32Error(); r.OpenFailed = true; return r; }
        byte[] output = outLen > 0 ? new byte[outLen] : null;
        int n = 0;
        long t0 = Stopwatch.GetTimestamp();
        bool ok = DeviceIoControl(h, code, input, input == null ? 0 : input.Length, output, outLen, out n, IntPtr.Zero);
        int err = ok ? 0 : Marshal.GetLastWin32Error();
        long t1 = Stopwatch.GetTimestamp();
        r.Error = err;
        r.ElapsedUs = (t1 - t0) * 1e6 / Stopwatch.Frequency;
        r.Returned = ok ? n : 0;
        if (output != null) {
          if (r.Returned < output.Length) Array.Resize(ref output, r.Returned);
          r.Output = output;
        }
      }
      return r;
    }
    // 0 = 设备能打开（KMDF 驱动在运行），否则为 CreateFileW 的 Win32 错误码
    public static int TryOpen(string path) {
      using (SafeFileHandle h = CreateFileW(path, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
        return h.IsInvalid ? Marshal.GetLastWin32Error() : 0;
      }
    }
    public static string Message(int err) { return new Win32Exception(err).Message; }
  }

  // WDDM 驱动：gdi32 的 D3DKMT*（SDK shared\d3dkmthk.h；64 位布局，板上与 PC 上的 pwsh 7 都是 64 位进程）
  public static class Kmt {
    [StructLayout(LayoutKind.Sequential)] public struct ADAPTERINFO { public uint hAdapter; public uint LuidLow; public int LuidHigh; public uint NumOfSources; public int bPrecisePresentRegionsPreferred; }
    [StructLayout(LayoutKind.Sequential)] public struct ENUMADAPTERS2 { public uint NumAdapters; public IntPtr pAdapters; }
    [StructLayout(LayoutKind.Sequential)] public struct OPENADAPTERFROMLUID { public uint LuidLow; public int LuidHigh; public uint hAdapter; }
    [StructLayout(LayoutKind.Sequential)] public struct CLOSEADAPTER { public uint hAdapter; }
    [StructLayout(LayoutKind.Sequential)] public struct CREATEDEVICE {
      public IntPtr hAdapter;            // union { D3DKMT_HANDLE hAdapter; VOID *pAdapter; }：句柄放在低 32 位
      public uint Flags; public uint hDevice;
      public IntPtr pCommandBuffer; public uint CommandBufferSize;
      public IntPtr pAllocationList; public uint AllocationListSize;
      public IntPtr pPatchLocationList; public uint PatchLocationListSize;
    }
    [StructLayout(LayoutKind.Sequential)] public struct DESTROYDEVICE { public uint hDevice; }
    [StructLayout(LayoutKind.Sequential)] public struct QUERYADAPTERINFO { public uint hAdapter; public int Type; public IntPtr pPrivateDriverData; public uint PrivateDriverDataSize; }
    [StructLayout(LayoutKind.Sequential)] public struct ESCAPE { public uint hAdapter; public uint hDevice; public int Type; public uint Flags; public IntPtr pPrivateDriverData; public uint PrivateDriverDataSize; public uint hContext; }

    // D3DKMT_ENUMADAPTERS3（d3dkmthk.h）：Filter 是 64 位位域（bit0 IncludeComputeOnly、bit1 IncludeDisplayOnly），+ NumAdapters + pAdapters = 24 B。
    // MCDM 的 compute-only 适配器不在 EnumAdapters2 的缺省枚举里，只用 EnumAdapters2 时 MCDM 包上连 -AdapterLuid 都选不到适配器
    [StructLayout(LayoutKind.Sequential)] public struct ENUMADAPTERS3 { public ulong Filter; public uint NumAdapters; public IntPtr pAdapters; }
    [DllImport("gdi32.dll")] static extern int D3DKMTEnumAdapters2(ref ENUMADAPTERS2 e);
    [DllImport("gdi32.dll")] static extern int D3DKMTEnumAdapters3(ref ENUMADAPTERS3 e);   // gdi32.dll 导出（SDK 的 .lib 没有，同 kmtprobe 运行时取址）
    [DllImport("gdi32.dll")] static extern int D3DKMTOpenAdapterFromLuid(ref OPENADAPTERFROMLUID o);
    [DllImport("gdi32.dll")] static extern int D3DKMTCloseAdapter(ref CLOSEADAPTER c);
    [DllImport("gdi32.dll")] static extern int D3DKMTCreateDevice(ref CREATEDEVICE c);
    [DllImport("gdi32.dll")] static extern int D3DKMTDestroyDevice(ref DESTROYDEVICE d);
    [DllImport("gdi32.dll")] static extern int D3DKMTQueryAdapterInfo(ref QUERYADAPTERINFO q);
    [DllImport("gdi32.dll")] static extern int D3DKMTEscape(ref ESCAPE e);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();

    const int QAI_UMDRIVERPRIVATE = 0;          // KMTQAITYPE_UMDRIVERPRIVATE
    const int QAI_ADAPTERTYPE = 15;             // KMTQAITYPE_ADAPTERTYPE（D3DKMT_ADAPTERTYPE = 一个 UINT 位域）
    const int QAI_DRIVER_DESCRIPTION = 65;      // KMTQAITYPE_DRIVER_DESCRIPTION（缓冲必须是整个 WCHAR[4096]）
    const uint QAI_PRIV_MAGIC = 0x514B4752;     // RKG_QAI_PRIV_MAGIC 'QKGR'（rk3588gpu_wddm.h §7）

    static uint U(int v) { return unchecked((uint)v); }

    static void CheckLayout() {
      if (IntPtr.Size != 8) throw new PlatformNotSupportedException("64-bit PowerShell required (D3DKMT structure layout)");
      if (Marshal.SizeOf(typeof(ESCAPE)) != 32 || Marshal.SizeOf(typeof(CREATEDEVICE)) != 64 || Marshal.SizeOf(typeof(QUERYADAPTERINFO)) != 24 ||
          Marshal.SizeOf(typeof(ENUMADAPTERS2)) != 16 || Marshal.SizeOf(typeof(ADAPTERINFO)) != 20 || Marshal.SizeOf(typeof(OPENADAPTERFROMLUID)) != 12)
        throw new InvalidOperationException("internal: D3DKMT structure sizes differ from d3dkmthk.h");
    }

    static uint Qai(uint hAdapter, int type, byte[] buf) {
      GCHandle g = GCHandle.Alloc(buf, GCHandleType.Pinned);
      try {
        QUERYADAPTERINFO q = new QUERYADAPTERINFO();
        q.hAdapter = hAdapter; q.Type = type; q.pPrivateDriverData = g.AddrOfPinnedObject(); q.PrivateDriverDataSize = (uint)buf.Length;
        return U(D3DKMTQueryAdapterInfo(ref q));
      } finally { g.Free(); }
    }

    // "是不是我们的"：UMDRIVERPRIVATE 发 RKG_QAI_PRIV_HDR{Magic, Version 1, Type = RKG_QAI_VERSION}，应答头 magic 对上
    //（只看 NTSTATUS 不够：WARP 回成功但清零），否则描述串含 RK3588/Mali（同 kmtprobe）
    static void Probe(AdapterInfo ai, uint low, int high) {
      OPENADAPTERFROMLUID o = new OPENADAPTERFROMLUID(); o.LuidLow = low; o.LuidHigh = high;
      int nt = D3DKMTOpenAdapterFromLuid(ref o);
      if (nt != 0) { ai.NtPriv = U(nt); ai.NtDesc = U(nt); ai.NtType = U(nt); return; }
      try {
        byte[] type = new byte[4];
        ai.NtType = Qai(o.hAdapter, QAI_ADAPTERTYPE, type);
        if (ai.NtType == 0) ai.TypeValue = BitConverter.ToUInt32(type, 0);
        byte[] desc = new byte[8192];
        ai.NtDesc = Qai(o.hAdapter, QAI_DRIVER_DESCRIPTION, desc);
        if (ai.NtDesc == 0) { string s = Encoding.Unicode.GetString(desc); int z = s.IndexOf('\0'); ai.Desc = z >= 0 ? s.Substring(0, z) : s; }
        byte[] priv = new byte[256];                       // RKG_QAI_PRIV_HDR（20 B）+ rkgpu_version 载荷（152 B）+ 余量
        BitConverter.GetBytes(QAI_PRIV_MAGIC).CopyTo(priv, 0);
        BitConverter.GetBytes((ushort)1).CopyTo(priv, 4);  // Version = RKG_QAI_PRIV_VERSION
        BitConverter.GetBytes((ushort)1).CopyTo(priv, 6);  // Type = RKG_QAI_VERSION
        ai.NtPriv = Qai(o.hAdapter, QAI_UMDRIVERPRIVATE, priv);
        if (ai.NtPriv == 0) ai.Priv = priv;
        if (ai.NtPriv == 0 && BitConverter.ToUInt32(priv, 0) == QAI_PRIV_MAGIC) { ai.Ours = true; ai.How = "qai-magic"; }
        else if (ai.Desc.Contains("RK3588") || ai.Desc.Contains("Mali")) { ai.Ours = true; ai.How = "desc-match"; }
      } finally {
        CLOSEADAPTER c = new CLOSEADAPTER(); c.hAdapter = o.hAdapter; D3DKMTCloseAdapter(ref c);
      }
    }

    // 两段式枚举（先拿个数，再拿数组）；它返回的适配器句柄逐个关掉。首选 D3DKMTEnumAdapters3（Filter = IncludeComputeOnly |
    // IncludeDisplayOnly，与 kmtprobe -All 同款：MCDM 变体只有这样才列得出来），这台 gdi32 没有该入口或它失败时退回 EnumAdapters2
    public static AdapterInfo[] Enumerate() {
      CheckLayout();
      List<AdapterInfo> list = new List<AdapterInfo>();
      int sz = Marshal.SizeOf(typeof(ADAPTERINFO));
      uint num = 0; IntPtr mem = IntPtr.Zero; bool via3 = false;
      try {
        ENUMADAPTERS3 e3 = new ENUMADAPTERS3(); e3.Filter = 3;
        int nt3 = D3DKMTEnumAdapters3(ref e3);
        if ((nt3 == 0 || U(nt3) == 0xC0000023u || U(nt3) == 0x80000005u) && e3.NumAdapters != 0) {
          mem = Marshal.AllocHGlobal(sz * (int)e3.NumAdapters);
          e3.pAdapters = mem;
          nt3 = D3DKMTEnumAdapters3(ref e3);
          if (nt3 == 0) { num = e3.NumAdapters; via3 = true; }
          else { Marshal.FreeHGlobal(mem); mem = IntPtr.Zero; }
        }
      } catch (EntryPointNotFoundException) { }
      if (!via3) {
        ENUMADAPTERS2 e = new ENUMADAPTERS2();
        int nt = D3DKMTEnumAdapters2(ref e);
        if (nt != 0 && U(nt) != 0xC0000023u && U(nt) != 0x80000005u) throw new InvalidOperationException(string.Format("D3DKMTEnumAdapters2 (count) nt 0x{0:X8}", U(nt)));
        if (e.NumAdapters == 0) return list.ToArray();
        mem = Marshal.AllocHGlobal(sz * (int)e.NumAdapters);
        e.pAdapters = mem;
        nt = D3DKMTEnumAdapters2(ref e);
        if (nt != 0) { Marshal.FreeHGlobal(mem); throw new InvalidOperationException(string.Format("D3DKMTEnumAdapters2 nt 0x{0:X8}", U(nt))); }
        num = e.NumAdapters;
      }
      try {
        for (int i = 0; i < (int)num; i++) {
          ADAPTERINFO a = (ADAPTERINFO)Marshal.PtrToStructure(IntPtr.Add(mem, i * sz), typeof(ADAPTERINFO));
          AdapterInfo ai = new AdapterInfo();
          ai.Luid = (long)(((ulong)(uint)a.LuidHigh << 32) | a.LuidLow);
          Probe(ai, a.LuidLow, a.LuidHigh);
          list.Add(ai);
          CLOSEADAPTER c = new CLOSEADAPTER(); c.hAdapter = a.hAdapter; D3DKMTCloseAdapter(ref c);
        }
      } finally { Marshal.FreeHGlobal(mem); }
      return list.ToArray();
    }

    // 一次 Escape：OpenAdapterFromLuid →（device 时）CreateDevice → D3DKMTEscape(DRIVERPRIVATE, HardwareAccess = hwAccess)
    // → DestroyDevice → CloseAdapter。buf 就地回写（in/out 同一块）。不长期持有句柄。
    public static EscResult Escape(long luid, byte[] buf, bool hwAccess, bool device) {
      CheckLayout();
      EscResult r = new EscResult();
      OPENADAPTERFROMLUID o = new OPENADAPTERFROMLUID();
      o.LuidLow = (uint)((ulong)luid & 0xFFFFFFFFUL); o.LuidHigh = (int)(luid >> 32);
      int nt = D3DKMTOpenAdapterFromLuid(ref o);
      if (nt != 0) { r.Nt = U(nt); r.Stage = "open_adapter"; return r; }
      uint hDevice = 0;
      try {
        if (device) {
          CREATEDEVICE cd = new CREATEDEVICE(); cd.hAdapter = new IntPtr((long)o.hAdapter);
          nt = D3DKMTCreateDevice(ref cd);
          if (nt != 0) { r.Nt = U(nt); r.Stage = "create_device"; return r; }
          hDevice = cd.hDevice;
        }
        GCHandle g = GCHandle.Alloc(buf, GCHandleType.Pinned);
        try {
          ESCAPE e = new ESCAPE();
          e.hAdapter = o.hAdapter; e.hDevice = hDevice; e.Type = 0;          // D3DKMT_ESCAPE_DRIVERPRIVATE
          e.Flags = hwAccess ? 1u : 0u;                                     // D3DDDI_ESCAPEFLAGS.HardwareAccess = bit 0
          e.pPrivateDriverData = g.AddrOfPinnedObject(); e.PrivateDriverDataSize = (uint)buf.Length;
          r.Tid = GetCurrentThreadId();
          long t0 = Stopwatch.GetTimestamp();
          nt = D3DKMTEscape(ref e);
          r.ElapsedUs = (Stopwatch.GetTimestamp() - t0) * 1e6 / Stopwatch.Frequency;
          r.Nt = U(nt); r.Stage = "escape";
        } finally { g.Free(); }
      } finally {
        if (hDevice != 0) { DESTROYDEVICE d = new DESTROYDEVICE(); d.hDevice = hDevice; D3DKMTDestroyDevice(ref d); }
        CLOSEADAPTER c = new CLOSEADAPTER(); c.hAdapter = o.hAdapter; D3DKMTCloseAdapter(ref c);
      }
      return r;
    }
  }
}
'@
  }
}
function Get-Win32Message([int]$e) {
  if ($script:Mock) { return "win32 error $e" }
  try { return [Rk3588GpuW.Native]::Message($e) } catch { return "win32 error $e" }
}

# -AdapterLuid：64 位十六进制（可带 0x）或 "<high>:<low>"（与 kmtprobe -Adapter 同格式）
function ConvertTo-Luid([string]$s) {
  $t = $s.Trim()
  if ($t -match '^(?:0[xX])?([0-9a-fA-F]{1,8}):(?:0[xX])?([0-9a-fA-F]{1,8})$') {
    return ([Convert]::ToInt64($Matches[1], 16) -shl 32) -bor [Convert]::ToInt64($Matches[2], 16)
  }
  if ($t -match '^(?:0[xX])?([0-9a-fA-F]{1,16})$') { return [Convert]::ToInt64($Matches[1], 16) }
  throw [Management.Automation.PSArgumentException]::new("bad -AdapterLuid '$s' (64-bit hex, or <high>:<low>)")
}
function Format-Luid([long]$l) { '0x{0:X16}' -f $l }
# 适配器私有信息 VERSION 应答里的硬件事实（rk3588gpu_uapi.h 第 5 节的 struct rkgpu_adapter_hw，在应答缓冲的偏移 172）：
# 应答头的魔数对、PayloadSize（偏移 16）不小于 168、flags 带 RKGPU_ADAPTER_HW_F_VALID 时回 GPU 号、核掩码与核数，否则 $null
# （旧驱动只回 152 字节；StartDevice 之前驱动还没读到硬件）。适配器 LUID（载荷偏移 168，PayloadSize 不小于 176 才有）
# 在 D3DKMTEnumAdapters2 里已经有，这里不读。
function Get-QaiHw([byte[]]$priv) {
  if ($null -eq $priv -or $priv.Length -lt ($W.QAI_PRIV_PAYLOAD_OFFSET + $W.QAI_VERSION_BYTES_HW)) { return $null }
  if ([BitConverter]::ToUInt32($priv, 0) -ne $W.QAI_PRIV_MAGIC -or [BitConverter]::ToUInt32($priv, 16) -lt $W.QAI_VERSION_BYTES_HW) { return $null }
  $o = $W.QAI_PRIV_PAYLOAD_OFFSET + $W.QAI_VERSION_HW_OFFSET
  if (-not ([BitConverter]::ToUInt32($priv, $o + 4) -band 1)) { return $null }
  $cores = [BitConverter]::ToUInt64($priv, $o + 8)
  $n = 0; $x = $cores; while ($x -ne 0) { $n += [int]($x -band 1); $x = $x -shr 1 }
  [pscustomobject]@{ GpuId = [BitConverter]::ToUInt32($priv, $o); Cores = $cores; CoreCount = $n }
}
function Show-Adapters($all) {
  if (-not $all) { Out-Line '  (D3DKMTEnumAdapters2 listed no adapters)'; return }
  foreach ($a in $all) {
    $ty = if (-not $a.PSObject.Properties['NtType']) { 'type ?' } elseif ($a.NtType -eq 0) { 'type 0x{0:X}' -f $a.TypeValue } else { "type_nt $(X8 $a.NtType)" }
    $hw = if ($a.PSObject.Properties['Priv']) { Get-QaiHw $a.Priv } else { $null }
    $hwText = if ($hw) { '  gpu_id 0x{0:X8} cores 0x{1:X} ({2})' -f $hw.GpuId, $hw.Cores, $hw.CoreCount } else { '' }
    Out-Line ('  adapter luid {0}  ours {1} {2}  render_pick {3}  {4}  priv_nt {5}{6}  "{7}"' -f (Format-Luid $a.Luid), [int]$a.Ours, $a.How,
      [int](Test-RenderPick $a), $ty, (X8 $a.NtPriv), $hwText, $a.Desc)
  }
}
# 开发板实测：rk3588disp（display-only，"RK3588 display (display-only skeleton)"）按 desc-match 也认成 ours 且
# 枚举排第一，自动认选中它 → Escape 返回 0xC00000BB。自动认只要渲染适配器：ADAPTERTYPE 查得到时 render=0 或 soft=1 不选（同
# kmtprobe IsRenderPick）。同一进程里先前 Add-Type 的 AdapterInfo 没有 NtType 字段时（见 Add-Type 处）不筛，照旧。
function Test-RenderPick($a) {
  if (-not $a.Ours) { return $false }
  if (-not $a.PSObject.Properties['NtType'] -or $a.NtType -ne 0) { return $true }
  return ([bool]($a.TypeValue -band 1)) -and -not ($a.TypeValue -band 4)
}

# 选传输（第一次发请求前）：WDDM 适配器（-AdapterLuid 或自动认）→ Escape；否则 \\.\rk3588gpu 打得开 → IOCTL（KMDF 回退包；
# install-gpu.ps1 切换前会用新包的 gpudiag 对正在跑的 KMDF 驱动做 state / power off）。-Quiet：log -Follow 重试时不刷屏、不动退出码
function Resolve-Transport([switch]$Quiet) {
  if ($script:Transport) { return $true }
  if ($script:Mock) { $script:Transport = 'mock'; return $true }
  $want = $null
  if ($AdapterLuid) { $want = ConvertTo-Luid $AdapterLuid }
  $all = @()
  try { $all = @([Rk3588GpuW.Kmt]::Enumerate()) } catch { if (-not $Quiet) { Out-Line "WARNING: D3DKMT adapter enumeration failed: $($_.Exception.Message)" } }
  $pick = if ($null -ne $want) { $all | Where-Object { $_.Luid -eq $want } | Select-Object -First 1 } else {
    $cand = @($all | Where-Object { Test-RenderPick $_ })          # 渲染适配器里先 qai-magic、再 desc-match
    (@($cand | Where-Object { $_.How -eq 'qai-magic' }) + $cand) | Select-Object -First 1
  }
  if ($pick) {
    $script:Transport = 'escape'; $script:Adapter = $pick
    Write-DiagLog ('transport: escape, adapter luid {0} ({1}) "{2}"' -f (Format-Luid $pick.Luid), $(if ($null -ne $want) { 'manual' } else { $pick.How }), $pick.Desc)
    return $true
  }
  if ($null -ne $want) {
    if (-not $Quiet) { Out-Line ("ERROR: -AdapterLuid {0}: no such adapter" -f $AdapterLuid); Show-Adapters $all; Set-Exit 2 }
    return $false
  }
  $e = [Rk3588GpuW.Native]::TryOpen($DevicePath)
  if ($e -eq 0) { $script:Transport = 'ioctl'; Write-DiagLog "transport: ioctl, $DevicePath (KMDF driver)"; return $true }
  if (-not $Quiet) {
    Out-Line ("ERROR: no RK3588 WDDM adapter found (D3DKMT) and {0} cannot be opened (win32 {1} {2})" -f $DevicePath, $e, (Get-Win32Message $e))
    Show-Adapters $all
    Out-Line "  hint: is ACPI\RKCP3005\0 started? (Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0'); run as administrator; -AdapterLuid <luid> picks an adapter by hand"
    Set-Exit 2
  }
  return $false
}
function Get-TransportText {
  switch ($script:Transport) {
    'escape' { 'D3DKMT Escape (WDDM driver), adapter luid {0} ({1}) "{2}"' -f (Format-Luid $script:Adapter.Luid), $(if ($AdapterLuid) { 'manual' } else { $script:Adapter.How }), $script:Adapter.Desc }
    'ioctl' { "DeviceIoControl on $DevicePath (KMDF driver)" }
    'mock' { "mock ($env:RK3588GPU_MOCK)" }
    default { 'none' }
  }
}

# 发一块参数区已填好的 Escape 缓冲：填信封 rkgpu_esc_hdr → D3DKMT 序列 → 读回信封（缓冲就地回写）。
# 发送方式全由码表属性定：LEVEL2 → HardwareAccess = 1；ADMIN/DEVICE → 建 D3DKMT 设备带 hDevice（
# 0xE00 回环与 0xE03 DISP_STATE 不带）。返回 IoResult：Error 非 0 = 失败（Stage/Nt/Status 说明在哪一层）。
function Send-Escape([string]$name, [byte[]]$buf, [int]$argsSize) {
  $d = $EscDefs[$name]; $code = [uint32]$d[0]; $flags = [int]$d[1]
  $hdr = New-Struct 'ESC_HDR' @{ magic = $W.ESC_MAGIC; abi = $W.ABI; total_size = $buf.Length; args_size = $argsSize; code = $code; user_tag = $code }
  [Array]::Copy($hdr, $buf, $hdr.Length)
  $hw = [bool]($flags -band $EscF.LEVEL2)
  $dev = [bool]($flags -band ($EscF.ADMIN -bor $EscF.DEVICE))
  $k = [Rk3588GpuW.Kmt]::Escape($script:Adapter.Luid, $buf, $hw, $dev)
  $r = [Rk3588GpuW.IoResult]::new()
  $r.Esc = $true; $r.Name = $name; $r.Nt = $k.Nt; $r.Stage = $k.Stage; $r.ElapsedUs = $k.ElapsedUs; $r.Tid = $k.Tid; $r.Output = [byte[]]::new(0)
  if ($k.Stage -ne 'escape') { $r.OpenFailed = $true; $r.Error = 1; return $r }
  if ($k.Nt) { $r.Error = 1; return $r }
  $h = Read-Struct $buf 0 'ESC_HDR'
  if ($h.magic -ne $W.ESC_MAGIC -or $h.abi -ne $W.ABI -or $h.total_size -ne $buf.Length -or $h.code -ne $code) { $r.Stage = 'envelope'; $r.Error = 1; return $r }
  $r.Status = [uint32]$h.status
  $r.ArgsOut = [int]$h.args_size
  if ($r.Status) { $r.Error = 1 }
  return $r
}
# KMDF 计数风格（0x800 段、0xE01）：缓冲 = 32 + max(入参, 出参容量) 向上取 8，args_size = 入参大小；出参 = 偏移 32 起的
# 出 args_size 字节（写出字节数，GET_LOG 靠它算文本长度）
function Invoke-Escape([string]$name, [byte[]]$in, [int]$outLen) {
  $inLen = if ($null -eq $in) { 0 } else { $in.Length }
  $total = ($W.ARGS_OFFSET + [Math]::Max($inLen, $outLen) + 7) -band -8
  $buf = [byte[]]::new($total)
  if ($inLen) { [Array]::Copy($in, 0, $buf, $W.ARGS_OFFSET, $inLen) }
  $r = Send-Escape $name $buf $inLen
  if (-not $r.Error) {
    $n = [Math]::Max(0, [Math]::Min($r.ArgsOut, $total - $W.ARGS_OFFSET))
    $o = [byte[]]::new($n); [Array]::Copy($buf, $W.ARGS_OFFSET, $o, 0, $n)
    $r.Output = $o; $r.Returned = $n
  }
  return $r
}
# 通道级失败（DDI 返回值，rk3588gpu_wddm.h §1）与信封 status 的提示
function Get-EscChannelHint([uint32]$nt) {
  if ($nt -eq 0xC0000010L) { return 'the driver does not know this code (driver older than this gpudiag?)' }
  if ($nt -eq 0xC000000DL) { return "envelope refused: sizes do not match the driver's code table (driver and gpudiag from different packages?)" }
  if ($nt -eq 0xC0000059L) { return 'envelope abi differs: use the gpudiag.ps1 of the same package as the driver' }
  if ($nt -eq 0xC00000BBL) { return 'this adapter does not take driver-private escapes (not rk3588gpu?)' }
  return 'rejected before it reached the driver code'
}
# 0x811 与 0x812 被拒（STATUS_ACCESS_DENIED）的两种原因：开关 Parameters\DiagPhysAccess 不是 REG_DWORD 1，或者
# 现场复核没过（调用方不是 elevated 管理员）／地址不在允许的三个窗口内。驱动在每一笔 0x811、0x812 判定之前重读这个
# 开关，改完不必重启 GPU 设备，下一次调用即按新值。只在这两个码被拒时读一次注册表，其余情况不读。
function Get-DiagPhysHint {
  $val = $null
  $kind = $null
  try {
    $key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($ServiceKey)
    if ($key) {
      if (@($key.GetValueNames()) -contains 'DiagPhysAccess') { $val = $key.GetValue('DiagPhysAccess'); $kind = "$($key.GetValueKind('DiagPhysAccess'))" }
      $key.Close()
    }
  } catch { }
  if (("$kind" -eq 'DWord') -and ("$val" -eq '1')) {
    return 'Parameters\DiagPhysAccess is 1, so this refusal is either the admin check (run as an elevated administrator) or an address outside PMU1 0xFD8D8000+0x400, CRU 0xFD7C0000+0x1000 and VOP2 0xFDD90000+0x2000 (0x811 only)'
  }
  return 'READ_PHYS and WRITE_PHYS are off: set Parameters\DiagPhysAccess = 1 (REG_DWORD) and run the command again; the driver reads the switch again for each 0x811 and 0x812 escape, no GPU device restart needed'
}
function Get-EscStatusHint([string]$name, [uint32]$st) {
  $f = [int]$EscDefs[$name][1]
  if ($st -eq 0xC0000022L) {
    # 开头的 GET_STATE 已因权限被拒：驱动先判设备的管理员位、后判开关，非 elevated 管理员发的管理级码都拒在权限一步
    if ($script:PreDenied -and ($f -band $EscF.ADMIN)) { return 'admin-level code: this process is not an elevated administrator (GET_STATE was refused too): run from an elevated administrator prompt' }
    if ($name -in @('READ_PHYS', 'WRITE_PHYS')) { return (Get-DiagPhysHint) }
    if ($f -band $EscF.ADMIN) { return 'admin-level code (0x800 segment / ENGINE_CTL): run from an elevated administrator prompt; gpudiag always creates the D3DKMT device' }
    return 'render-level code: needs a D3DKMT device (gpudiag always creates one)'
  }
  if ($st -eq 0xC000000DL -and ($f -band $EscF.LEVEL2)) { return 'Level 2 code (sent with HardwareAccess = 1): the driver refused the arguments' }
  if ($st -eq 0xC00000BBL) { return 'not available on the WDDM driver (reserved code)' }
  if ($st -eq 0xC0000184L -and ($name -in @('WRITE_REG', 'WRITE_PHYS'))) { return 'the render engine is running: writes are refused until gpudiag engine stop' }
  if ($st -eq 0x80000011L -and ($name -in @('AS_DUMP', 'MCU_READ'))) { return 'the control lock stayed busy for 2 s (reset / engine operation in progress): try again' }
  return ''
}
function Format-EscResp($r, [int]$logOutMax) {
  if ($r.OpenFailed) { return ('< D3DKMT {0} failed: nt {1} ({2})' -f $r.Stage, (X8 $r.Nt), (Get-NtName $r.Nt)) }
  if ($r.Stage -eq 'envelope') { return '< envelope came back malformed (magic/abi/total_size/code)' }
  if ($r.Nt) { return ('< D3DKMTEscape nt {0} ({1})  {2:N1}us' -f (X8 $r.Nt), (Get-NtName $r.Nt), $r.ElapsedUs) }
  if ($r.Status) { return ('< status {0} ({1}) args_out {2}  {3:N1}us' -f (X8 $r.Status), (Get-NtName $r.Status), $r.ArgsOut, $r.ElapsedUs) }
  return ('< ok out[{0}] {1:N1}us {2}' -f $r.Returned, $r.ElapsedUs, (Format-Hex $r.Output $logOutMax))
}

# 发一个请求（按传输走 Escape / IOCTL / mock）；请求/返回的十六进制与耗时写进日志（-Raw 时也打印到控制台）
function Invoke-Gpu([string]$name, [byte[]]$in, [int]$outLen, [int]$logInMax = 256, [int]$logOutMax = 1024, [switch]$Quiet) {
  $inLen = if ($null -eq $in) { 0 } else { $in.Length }
  if (-not $script:Transport -and -not (Resolve-Transport -Quiet)) {
    # 适配器暂时不在（log -Follow 时设备正在重启）：按"打不开"报
    $r = [Rk3588GpuW.IoResult]::new(); $r.Esc = $true; $r.Name = $name; $r.OpenFailed = $true; $r.Error = 1; $r.Stage = 'no_adapter'; $r.Output = [byte[]]::new(0)
    return $r
  }
  if ($script:Transport -eq 'escape') {
    $code = [uint32]$EscDefs[$name][0]
    $req = '> {0} esc 0x{1:X3} in[{2}] out[{3}] {4}' -f $name, $code, $inLen, $outLen, (Format-Hex $in $logInMax)
    if (-not $Quiet) { Write-DiagLog $req; if ($Raw) { [Console]::Out.WriteLine($req) } }
    $r = Invoke-Escape $name $in $outLen
    $resp = Format-EscResp $r $logOutMax
    if (-not $Quiet -and $r.ElapsedUs -gt 2e6) {
      # Level 2 码在驱动里等 CtlLock 最多 2 s（取不到回 DEVICE_BUSY）；整个 Escape 超过 2 s 时提示耗时
      Out-Line ('  note: {0} took {1:N0} ms inside D3DKMTEscape (Level 2 codes wait up to 2 s for CtlLock, then return DEVICE_BUSY)' -f $name, ($r.ElapsedUs / 1000))
    }
  } else {
    # mock 没有 KMDF 的码、但声明了能按 Escape 语义回答的码（例如 VIDEO_PROBE）：仍按码表的属性发，
    # 日志行写成 esc 的样子，方便与板上的日志对照。
    $isEsc = -not $Ioctl.ContainsKey($name)
    $code = if ($isEsc) { [uint32]$EscDefs[$name][0] } else { $Ioctl[$name] }
    if ($isEsc) { $req = '> {0} esc 0x{1:X3} in[{2}] out[{3}] {4}' -f $name, $code, $inLen, $outLen, (Format-Hex $in $logInMax) }
    else { $req = '> {0} 0x{1:X8} in[{2}] {3}' -f $name, $code, $inLen, (Format-Hex $in $logInMax) }
    if (-not $Quiet) { Write-DiagLog $req; if ($Raw) { [Console]::Out.WriteLine($req) } }
    if ($script:Mock) { $r = Invoke-MockIoctl $name $code $in $outLen }
    else { $r = [Rk3588GpuW.Native]::Call($DevicePath, $code, $in, $outLen) }
    if ($r.Error) {
      $what = if ($r.OpenFailed) { "open $DevicePath failed" } else { 'DeviceIoControl failed' }
      $resp = '< {0}: win32 {1} (0x{1:X}) {2}  {3:N1}us' -f $what, $r.Error, (Get-Win32Message $r.Error), $r.ElapsedUs
    } else {
      $resp = '< ok out[{0}] {1:N1}us {2}' -f $r.Returned, $r.ElapsedUs, (Format-Hex $r.Output $logOutMax)
    }
  }
  if (-not $Quiet) { Write-DiagLog $resp; if ($Raw) { [Console]::Out.WriteLine($resp) } }
  $script:LastIo = $r
  $script:Calls.Add([pscustomobject]@{ Ioctl = $name; Code = $code; InLen = $inLen; Error = $r.Error; OpenFailed = $r.OpenFailed; Returned = $r.Returned; ElapsedUs = $r.ElapsedUs })
  return $r
}
function Get-IoEnvInfo($io, [string]$EscName) {
  if (Test-EscIo $io) {
    if ($io.Stage -eq 'no_adapter') {
      return [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = 'no_adapter'; Ctx = "code=$EscName" }
    }
    if ($io.OpenFailed) {
      return [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = ('nt:{0}' -f (X8 $io.Nt)); Ctx = ("code={0},stage={1}" -f $EscName, $io.Stage) }
    }
    if ($io.Stage -eq 'envelope') {
      return [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = 'bad_envelope'; Ctx = "code=$EscName" }
    }
    if ($io.Nt) {
      return [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = ('nt:{0}' -f (X8 $io.Nt)); Ctx = ("code={0},name={1}" -f $EscName, (Get-NtName $io.Nt)) }
    }
    if ([uint32]$io.Status -eq 0xC0000022L) {
      return [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = 'access_denied'; Ctx = ("code={0},status={1}" -f $EscName, (X8 $io.Status)) }
    }
    return [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = ('status:{0}' -f (X8 $io.Status)); Ctx = ("code={0},name={1}" -f $EscName, (Get-NtName $io.Status)) }
  }
  if ($io -and $io.PSObject.Properties['OpenFailed'] -and $io.OpenFailed) {
    return [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = ("open_failed:win32:{0}" -f $io.Error); Ctx = "code=$EscName" }
  }
  $code = if ($io -and $io.PSObject.Properties['Error']) { $io.Error } else { 'unknown' }
  return [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = ("win32:{0}" -f $code); Ctx = "code=$EscName" }
}
# 查询类出错：打印错误（IOCTL：Win32 错误；Escape：哪一层、NTSTATUS / 信封 status 与提示）并置退出码 2；返回 $false
function Test-IoOk($r, [string]$what) {
  if (-not $r.Error) { return $true }
  if ($script:SnapSection) {
    $esc = if ($r.PSObject.Properties['Name'] -and $r.Name) { $r.Name } elseif ($EscByWhat.ContainsKey($what)) { $EscByWhat[$what] } else { $what }
    $script:SnapErr = Get-IoEnvInfo $r $esc
    return $false
  }
  if ($r.PSObject.Properties['Esc'] -and $r.Esc) {
    if ($r.Stage -eq 'no_adapter') {
      Out-Line ("ERROR: {0}: the RK3588 adapter is not there any more (device restarting?)" -f $what)
    } elseif ($r.OpenFailed) {
      Out-Line ("ERROR: {0}: D3DKMT {1} failed: nt {2} ({3})" -f $what, $r.Stage, (X8 $r.Nt), (Get-NtName $r.Nt))
      Out-Line '  hint: the adapter LUID changes when the device restarts (pnputil /restart-device): run the command again'
    } elseif ($r.Stage -eq 'envelope') {
      Out-Line ("ERROR: {0}: the driver returned a malformed envelope (magic/abi/total_size/code changed)" -f $what)
    } elseif ($r.Nt) {
      Out-Line ("ERROR: {0}: D3DKMTEscape nt {1} ({2}): {3}" -f $what, (X8 $r.Nt), (Get-NtName $r.Nt), (Get-EscChannelHint $r.Nt))
    } else {
      Out-Line ("ERROR: {0}: driver status {1}" -f $what, (Format-St1 $r.Status))
      $h = Get-EscStatusHint $r.Name $r.Status
      if ($h) { Out-Line "  hint: $h" }
    }
    Set-Exit 2
    return $false
  }
  if ($r.OpenFailed) {
    Out-Line ("ERROR: {0}: cannot open {1}: win32 {2} {3}" -f $what, $DevicePath, $r.Error, (Get-Win32Message $r.Error))
    Out-Line "  hint: is ACPI\RKCP3005\0 started with rk3588gpu? (Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0'); run as administrator"
  } else {
    Out-Line ("ERROR: {0}: win32 {1} (0x{1:X}) {2}" -f $what, $r.Error, (Get-Win32Message $r.Error))
  }
  Set-Exit 2
  return $false
}
# 操作类的结果头：第一行 "<命令>: OK  elapsed=…us" 或 "<命令>: FAIL status=… step=…"
function Show-Result([string]$what, $res) {
  if ([uint32]$res.Status -eq 0) {
    Out-Line ('{0}: OK  elapsed={1}us' -f $what, $res.ElapsedUs)
    return $true
  }
  Out-Line ('{0}: FAIL status={1} ({2}) step={3} ({4}) elapsed={5}us' -f $what, (X8 $res.Status), (Get-NtName $res.Status), $res.Step, (Get-StepName $res.Step), $res.ElapsedUs)
  Set-Exit 1
  return $false
}
# 操作类：发请求、核对返回长度、解码
function Invoke-Op([string]$name, [byte[]]$in, [string]$outStruct, [string]$what) {
  $r = Invoke-Gpu $name $in $L[$outStruct].Size
  if (-not (Test-IoOk $r $what)) { return $null }
  if ($r.Returned -lt $L[$outStruct].Size) {
    Out-Line ("ERROR: {0}: driver returned {1} bytes, RK3588GPU_{2} is {3}" -f $what, $r.Returned, $outStruct, $L[$outStruct].Size)
    Set-Exit 2; return $null
  }
  $o = Read-Struct $r.Output 0 $outStruct
  [void](Show-Result $what $o.Result)
  return $o
}

function Get-State([switch]$Quiet) {
  $r = Invoke-Gpu 'GET_STATE' $null $L.STATE.Size -Quiet:$Quiet
  if ($r.Error) { return [pscustomobject]@{ Io = $r; State = $null } }
  return [pscustomobject]@{ Io = $r; State = (Read-Struct $r.Output 0 'STATE') }
}
# 开头的 GET_STATE 被驱动在权限一步拒绝：经 Escape 到达驱动、信封合法、信封 status 是 STATUS_ACCESS_DENIED。
# 0x800 是管理级码，这一拒绝只说明调用方不是 elevated 管理员（或线程令牌、虚拟机进程一类的权限原因），不说明 ABI 不符。
function Test-RightsDenied($io) { return [bool]((Test-EscIo $io) -and $io.Error -and [uint32]$io.Status -eq 0xC0000022L) }
# 要用开头 GET_STATE 读数的命令（$script:Pre）：开头被拒时照旧报错退出，不带着空读数往下走
$NeedsPreState = @('state', 'powercycle', 'bringup')
# GET_LOG 读一段；返回 Next/Dropped/Text（或 Io 错误）
function Read-LogChunk([uint64]$from) {
  $r = Invoke-Gpu 'GET_LOG' (New-Struct 'LOG_IN' @{ From = $from }) (16 + 0x10000) -Quiet
  if ($r.Error) { return [pscustomobject]@{ Io = $r; Next = $from; Dropped = [uint64]0; Text = '' } }
  $h = Read-Struct $r.Output 0 'LOG_OUT'
  $text = if ($r.Returned -gt 16) { $Utf8.GetString($r.Output, 16, $r.Returned - 16) } else { '' }
  return [pscustomobject]@{ Io = $r; Next = $h.Next; Dropped = $h.Dropped; Text = $text }
}
# 这个结果是不是走 Escape 来的（IoResult.Esc；mock 的结果对象没有这个字段）
function Test-EscIo($io) { return [bool]($io -and $io.PSObject.Properties['Esc'] -and $io.Esc) }
# 从 $from 读到末尾
function Read-DriverLog([uint64]$from) {
  $sb = [Text.StringBuilder]::new(); $dropped = [uint64]0; $pos = $from; $io = $null
  for ($i = 0; $i -lt 64; $i++) {
    $c = Read-LogChunk $pos
    if ($c.Io.Error) { $io = $c.Io; break }
    $dropped += $c.Dropped
    if (-not $c.Text) { $pos = $c.Next; break }
    [void]$sb.Append($c.Text); $pos = $c.Next
  }
  return [pscustomobject]@{ Error = if ($io) { $io.Error } else { 0 }; Io = $io; Next = $pos; Dropped = $dropped; Text = $sb.ToString() }
}
function Get-LogEnd { $c = Read-LogChunk ([uint64]::MaxValue); if ($c.Io.Error) { return $null }; return $c.Next }

# =====================================================================================================================
# 名字表（只用于打印）
# =====================================================================================================================
$GpuRegNames = @{
  0x000 = 'GPU_ID'; 0x004 = 'GPU_L2_FEATURES'; 0x008 = 'GPU_CORE_FEATURES'; 0x00C = 'GPU_TILER_FEATURES'; 0x010 = 'GPU_MEM_FEATURES'
  0x014 = 'GPU_MMU_FEATURES'; 0x018 = 'GPU_AS_PRESENT'; 0x01C = 'GPU_CSF_ID'; 0x020 = 'GPU_INT_RAWSTAT'; 0x024 = 'GPU_INT_CLEAR'
  0x028 = 'GPU_INT_MASK'; 0x02C = 'GPU_INT_STAT'; 0x030 = 'GPU_CMD'; 0x034 = 'GPU_STATUS'; 0x03C = 'GPU_FAULT_STATUS'
  0x040 = 'GPU_FAULT_ADDR_LO'; 0x044 = 'GPU_FAULT_ADDR_HI'; 0x048 = 'GPU_L2_CONFIG'; 0x050 = 'GPU_PWR_KEY'; 0x054 = 'GPU_PWR_OVERRIDE0'
  0x058 = 'GPU_PWR_OVERRIDE1'; 0x060 = 'GPU_FEATURES_LO'; 0x064 = 'GPU_FEATURES_HI'; 0x088 = 'GPU_TIMESTAMP_OFFSET_LO'
  0x08C = 'GPU_TIMESTAMP_OFFSET_HI'; 0x090 = 'GPU_CYCLE_COUNT_LO'; 0x094 = 'GPU_CYCLE_COUNT_HI'; 0x098 = 'GPU_TIMESTAMP_LO'
  0x09C = 'GPU_TIMESTAMP_HI'; 0x0A0 = 'GPU_THREAD_MAX_THREADS'; 0x0A4 = 'GPU_THREAD_MAX_WORKGROUP_SIZE'
  0x0A8 = 'GPU_THREAD_MAX_BARRIER_SIZE'; 0x0AC = 'GPU_THREAD_FEATURES'; 0x0B0 = 'GPU_TEXTURE_FEATURES0'; 0x0B4 = 'GPU_TEXTURE_FEATURES1'
  0x0B8 = 'GPU_TEXTURE_FEATURES2'; 0x0BC = 'GPU_TEXTURE_FEATURES3'; 0x280 = 'GPU_REVID'; 0x300 = 'GPU_COHERENCY_FEATURES'
  0x304 = 'GPU_COHERENCY_PROTOCOL'; 0x700 = 'MCU_CONTROL'; 0x704 = 'MCU_STATUS'
  0x1000 = 'JOB_INT_RAWSTAT'; 0x1004 = 'JOB_INT_CLEAR'; 0x1008 = 'JOB_INT_MASK'; 0x100C = 'JOB_INT_STAT'
  0x2000 = 'MMU_INT_RAWSTAT'; 0x2004 = 'MMU_INT_CLEAR'; 0x2008 = 'MMU_INT_MASK'; 0x200C = 'MMU_INT_STAT'
  0x10000 = 'CSF_GPU_LATEST_FLUSH_ID'
}
foreach ($pair in @(@(0x100, 'SHADER_PRESENT'), @(0x110, 'TILER_PRESENT'), @(0x120, 'L2_PRESENT'), @(0x140, 'SHADER_READY'),
                    @(0x150, 'TILER_READY'), @(0x160, 'L2_READY'), @(0x180, 'SHADER_PWRON'), @(0x190, 'TILER_PWRON'),
                    @(0x1A0, 'L2_PWRON'), @(0x1C0, 'SHADER_PWROFF'), @(0x1D0, 'TILER_PWROFF'), @(0x1E0, 'L2_PWROFF'),
                    @(0x200, 'SHADER_PWRTRANS'), @(0x210, 'TILER_PWRTRANS'), @(0x220, 'L2_PWRTRANS'),
                    @(0x240, 'SHADER_PWRACTIVE'), @(0x250, 'TILER_PWRACTIVE'), @(0x260, 'L2_PWRACTIVE'))) {
  $GpuRegNames[$pair[0]] = "$($pair[1])_LO"; $GpuRegNames[$pair[0] + 4] = "$($pair[1])_HI"
}
for ($a = 0; $a -lt 8; $a++) {
  $b0 = 0x2400 + 0x40 * $a
  foreach ($pair in @(@(0x00, 'TRANSTAB_LO'), @(0x04, 'TRANSTAB_HI'), @(0x08, 'MEMATTR_LO'), @(0x0C, 'MEMATTR_HI'), @(0x10, 'LOCKADDR_LO'),
                      @(0x14, 'LOCKADDR_HI'), @(0x18, 'COMMAND'), @(0x1C, 'FAULTSTATUS'), @(0x20, 'FAULTADDRESS_LO'),
                      @(0x24, 'FAULTADDRESS_HI'), @(0x28, 'STATUS'), @(0x30, 'TRANSCFG_LO'), @(0x34, 'TRANSCFG_HI'),
                      @(0x38, 'FAULTEXTRA_LO'), @(0x3C, 'FAULTEXTRA_HI'))) {
    $GpuRegNames[$b0 + $pair[0]] = "AS${a}_$($pair[1])"
  }
}
for ($d = 0; $d -lt 8; $d++) { $GpuRegNames[0x80000 + 0x10000 * $d] = "CSF_DOORBELL($d)" }

$PmuBase = 0xFD8D8000L; $CruBase = 0xFD7C0000L
$PhysNames = @{
  ($PmuBase + 0x10C) = 'PMU1 BUS_IDLE_SFTCON0'; ($PmuBase + 0x118) = 'PMU1 BUS_IDLE_ACK0'; ($PmuBase + 0x120) = 'PMU1 BUS_IDLE_ST0'
  ($PmuBase + 0x14C) = 'PMU1 PWR_GATE_SFTCON0'; ($PmuBase + 0x180) = 'PMU1 PWR_GATE_ST0'; ($PmuBase + 0x290) = 'PMU1 BISR_STATUS4'
  ($CruBase + 0x1C0) = 'CRU GPLL_CON0'; ($CruBase + 0x1C4) = 'CRU GPLL_CON1'; ($CruBase + 0x578) = 'CRU CLKSEL_CON158'
  ($CruBase + 0x57C) = 'CRU CLKSEL_CON159'; ($CruBase + 0x580) = 'CRU CLKSEL_CON160'; ($CruBase + 0x584) = 'CRU CLKSEL_CON161'
  ($CruBase + 0x840) = 'CRU GATE_CON16'; ($CruBase + 0x908) = 'CRU GATE_CON66'; ($CruBase + 0x90C) = 'CRU GATE_CON67'
  ($CruBase + 0xB08) = 'CRU SOFTRST_CON66'; ($CruBase + 0xB0C) = 'CRU SOFTRST_CON67'
}
function Get-RegName([uint64]$off) { $k = [int]$off; if ($GpuRegNames.ContainsKey($k)) { $GpuRegNames[$k] } else { '' } }
function Get-PhysName([uint64]$p) { $k = [int64]$p; if ($PhysNames.ContainsKey($k)) { $PhysNames[$k] } else { '' } }
function Format-GpuId([uint64]$id) {
  if ($id -eq 0) { return 'never read' }
  'arch {0}.{1} rev {2}, product {3}, r{4}p{5}, status {6}' -f ($id -shr 28), (($id -shr 24) -band 0xF), (($id -shr 20) -band 0xF),
    (($id -shr 16) -band 0xF), (($id -shr 12) -band 0xF), (($id -shr 4) -band 0xFF), ($id -band 0xF)
}
function Format-GlbVersion([uint64]$v) { if ($v -eq 0) { 'not booted' } else { 'v{0}.{1}.{2}' -f ($v -shr 24), (($v -shr 16) -band 0xFF), ($v -band 0xFFFF) } }
function Format-SectionFlags([uint64]$f) {
  $s = @()
  if ($f -band 1) { $s += 'RD' }; if ($f -band 2) { $s += 'WR' }; if ($f -band 4) { $s += 'EX' }
  $s += @('NONE', 'CACHED', 'UNCACHED_COHERENT', 'CACHED_COHERENT')[[int](($f -shr 3) -band 3)]
  if ($f -band 0x20) { $s += 'PROT' }; if ($f -band 0x40000000L) { $s += 'SHARED' }; if ($f -band 0x80000000L) { $s += 'ZERO' }
  return ($s -join ' ')
}
function Format-Flags([uint64]$v, [hashtable]$names) {
  $s = @(); foreach ($bit in ($names.Keys | Sort-Object)) { if ($v -band $bit) { $s += $names[$bit] } }
  if ($s) { $s -join ' ' } else { '-' }
}
# 0xE01 计数块的下标名（counters / escctx 打印用；与 kmtprobe.c 同表）
# DXGKQAITYPE_*（WDK 26100 shared\d3dkmddi.h；32 未定义）
$QaiNames = @(
  'UMDRIVERPRIVATE', 'DRIVERCAPS', 'QUERYSEGMENT', 'RESERVED', 'QUERYSEGMENT2', 'QUERYSEGMENT3', 'NUMPOWERCOMPONENTS', 'POWERCOMPONENTINFO',
  'PREFERREDGPUNODE', 'POWERCOMPONENTPSTATEINFO', 'HISTORYBUFFERPRECISION', 'QUERYSEGMENT4', 'SEGMENTMEMORYSTATE', 'GPUMMUCAPS',
  'PAGETABLELEVELDESC', 'PHYSICALADAPTERCAPS', 'DISPLAY_DRIVERCAPS_EXTENSION', 'INTEGRATED_DISPLAY_DESCRIPTOR', 'UEFIFRAMEBUFFERRANGES',
  'QUERYCOLORIMETRYOVERRIDES', 'DISPLAYID_DESCRIPTOR', 'FRAMEBUFFERSAVESIZE', 'HARDWARERESERVEDRANGES', 'INTEGRATED_DISPLAY_DESCRIPTOR2',
  'NODEPERFDATA', 'ADAPTERPERFDATA', 'ADAPTERPERFDATA_CAPS', 'GPUVERSION', 'DEVICE_TYPE_CAPS', 'WDDMDEVICECAPS', 'GPUPCAPS',
  'QUERYTARGETGAMMACAPS', '', 'SCANOUT_CAPS', 'PHYSICAL_MEMORY_CAPS', 'IOMMU_CAPS', 'HARDWARERESERVEDRANGES2', 'NATIVE_FENCE_CAPS',
  'USERMODESUBMISSION_CAPS', 'DIRTYBITTRACKINGCAPS', 'DIRTYBITTRACKINGSEGMENTCAPS', 'SCATTER_RESERVE', 'QUERYPAGINGBUFFERINFO',
  'QUERYSEGMENTCOUNT', 'QUERYSEGMENT5', 'QUERYMMUCOUNT', 'QUERYMMUS', '64BITONLYCAPS', 'PAGINGPROCESSGPUVASIZE'
)
# RKGPU_DIAG_DDI_LIST（= wddmif.h RKG_DDI_* 顺序，63 项；selftest -Header 同目录有 rk3588gpu_wddm.h 时逐项对照）
$DdiNames = @(
  'ADD_DEVICE', 'START_DEVICE', 'STOP_DEVICE', 'REMOVE_DEVICE', 'UNLOAD', 'RESET_DEVICE', 'SET_POWER_STATE', 'INTERRUPT_ROUTINE',
  'DPC_ROUTINE', 'CREATEDEVICE', 'DESTROYDEVICE', 'CREATECONTEXT', 'DESTROYCONTEXT', 'SUBMITCOMMANDVIRTUAL', 'PREEMPTCOMMAND',
  'CREATEALLOCATION', 'DESTROYALLOCATION', 'DESCRIBEALLOCATION', 'OPENALLOCATION', 'CLOSEALLOCATION', 'RESETFROMTIMEOUT',
  'RESTARTFROMTIMEOUT', 'COLLECTDBGINFO', 'QUERYDEPENDENTENGINEGROUP', 'QUERYENGINESTATUS', 'RESETENGINE', 'GETNODEMETADATA',
  'QUERY_CHILD_RELATIONS', 'QUERY_CHILD_STATUS', 'QUERY_DEVICE_DESCRIPTOR', 'GETSTANDARDALLOCATIONDRIVERDATA', 'CALIBRATEGPUCLOCK',
  'FORMATHISTORYBUFFER', 'SETSTABLEPOWERSTATE', 'SETVIRTUALMACHINEDATA', 'DISPATCH_IO_REQUEST', 'CONTROL_ETW_LOGGING', 'QUERY_INTERFACE',
  'CANCELCOMMAND', 'NOTIFY_ACPI_EVENT', 'QUERYADAPTERINFO', 'ESCAPE', 'CREATEPROCESS', 'DESTROYPROCESS', 'SETROOTPAGETABLE',
  'GETROOTPAGETABLESIZE', 'BUILDPAGINGBUFFER',
  'IS_SUPPORTED_VIDPN', 'ENUMVIDPNCOFUNCMODALITY', 'RECOMMENDFUNCTIONALVIDPN', 'SETVIDPNSOURCEVISIBILITY', 'COMMITVIDPN',
  'UPDATEACTIVEVIDPNPRESENTPATH', 'QUERYVIDPNHWCAPABILITY', 'RECOMMENDMONITORMODES', 'SETVIDPNSOURCEADDRESS', 'GETSCANLINE',
  'SETPOINTERPOSITION', 'SETPOINTERSHAPE', 'SYSTEMDISPLAYENABLE', 'SYSTEMDISPLAYWRITE',
  'STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP', 'GETCHILDCONTAINERID'
)
# DXGK_BUILDPAGINGBUFFER_OPERATION（WDK d3dkmddi.h）
$PagingOpNames = @(
  'TRANSFER', 'FILL', 'DISCARD_CONTENT', 'READ_PHYSICAL', 'WRITE_PHYSICAL', 'MAP_APERTURE_SEGMENT', 'UNMAP_APERTURE_SEGMENT',
  'SPECIAL_LOCK_TRANSFER', 'VIRTUAL_TRANSFER', 'VIRTUAL_FILL', 'INIT_CONTEXT_RESOURCE', 'UPDATE_PAGE_TABLE', 'FLUSH_TLB',
  'UPDATE_CONTEXT_ALLOCATION', 'COPY_PAGE_TABLE_ENTRIES', 'NOTIFY_RESIDENCY', 'SIGNAL_MONITORED_FENCE', 'MAP_APERTURE_SEGMENT2',
  'NOTIFY_FENCE_RESIDENCY', 'MAP_MMU', 'UNMAP_MMU', 'NOTIFY_RESIDENCY2', 'NOTIFY_ALLOC'
)
function Get-QaiName([int64]$t) { if ($t -ge 0 -and $t -lt $QaiNames.Count -and $QaiNames[$t]) { $QaiNames[$t] } else { 'unknown' } }
# RKGPU_ESCCTX_F_*
$EscCtxFlagNames = @{ 1 = 'hw_access'; 2 = 'hdevice'; 4 = 'hcontext'; 8 = 'hkmdprocess'; 0x10 = 'admin' }

# =====================================================================================================================
# 命令
# =====================================================================================================================
function Show-State($st) {
  Show-KV 'transport' (Get-TransportText)
  Show-KV 'driver' ("{0}  abi {1}  size {2}" -f $(if ($st.DriverVersion) { $st.DriverVersion } else { '(empty)' }), $st.AbiVersion, $st.Size)
  Test-Cond 'hw_state' ($st.HwState -ne $K.HW_BROKEN) ("{0} ({1})" -f $HwNames[[int]$st.HwState], $st.HwState) 'not BROKEN'
  Show-KV 'flags' ("{0} ({1})" -f (X8 $st.Flags), (Format-Flags $st.Flags @{ 1 = 'POOL'; 2 = 'LIVELOG'; 4 = 'ACPI_ON'; 8 = 'LEAKED'; 0x10 = 'POOL_WC'; 0x20 = 'PWR_DRIVER' }))
  if ($st.Flags -band $K.STATE_F_POOL) { Show-KV 'pool_mapping' $(if ($st.Flags -band $K.STATE_F_POOL_WC) { 'PAGE_WRITECOMBINE' } else { 'PAGE_NOCACHE' }) }
  Test-Expect 'mmio_phys' $st.MmioPhys 0xFB000000L (X16 $st.MmioPhys)
  Test-Expect 'mmio_length' $st.MmioLength 0x200000 (X8 $st.MmioLength)
  Show-KV 'gpu_id' ("{0}  ({1})" -f (X8 $st.GpuId), (Format-GpuId $st.GpuId))
  Show-KV 'pmu_repair' ("{0}  PD_GPU {1} (PMU1+0x290 bit1)" -f (X8 $st.PmuRepair), $(if ($st.PmuRepair -band 2) { 'on' } else { 'off' }))
  Show-KV 'pmu_idle' ("{0}  GPU bus {1} (PMU1+0x120 bit0)" -f (X8 $st.PmuIdle), $(if ($st.PmuIdle -band 1) { 'idle' } else { 'active' }))
  Show-KV 'pmu_idle_ack' ("{0}  ack bit0 = {1} (PMU1+0x118)" -f (X8 $st.PmuIdleAck), ($st.PmuIdleAck -band 1))
  Show-KV 'pmu_pwr_gate' ("{0}  {1} (PMU1+0x14C bit0)" -f (X8 $st.PmuPwrGate), $(if ($st.PmuPwrGate -band 1) { 'power-off requested' } else { 'power-on requested' }))
  Out-Line '  irq  idx name gsiv vector irql trig  mask       laststat   isr_count  last_isr_s     not_ours while_off'
  $wantGsiv = @(124, 125, 126)
  for ($i = 0; $i -lt 3; $i++) {
    $q = $st.Irq[$i]
    Out-Line ('       {0}   {1}  {2,4} {3,6} {4,4} {5,-5} {6} {7} {8,10} {9,13:N6} {10,8} {11,9}' -f $i, $IrqNames[$i], $q.Gsiv, $q.Vector, $q.Irql,
      $(if ($q.Flags -band 1) { 'edge' } else { 'level' }), (X8 $q.Mask), (X8 $q.LastStat), $q.IsrCount, ($q.LastIsrTime / 1e7), $q.NotOurs, $q.WhileOff)
  }
  for ($i = 0; $i -lt 3; $i++) {
    $q = $st.Irq[$i]
    # WDDM：中断资源归 dxgkrnl（GSIV/触发方式由路 1 从翻译后的资源表填，不一定有），只警告不判失败
    $soft = ($script:Transport -eq 'escape')
    Test-Expect ("irq_{0}_gsiv" -f $IrqNames[$i]) $q.Gsiv $wantGsiv[$i] ("{0}" -f $q.Gsiv) -expText "$($wantGsiv[$i])" -Soft:$soft
    Test-Cond ("irq_{0}_trigger" -f $IrqNames[$i]) (($q.Flags -band 1) -eq 0) $(if ($q.Flags -band 1) { 'edge' } else { 'level' }) 'level' -Soft:$soft
  }
  Show-KV 'pool' ("phys {0} size {1} used {2} cpu_va {3}" -f (X16 $st.PoolPhys), (X8 $st.PoolSize), (X8 $st.PoolUsed), (X16 $st.PoolCpuVa))
  Show-KV 'pt_root' (X16 $st.PtRootPhys)
  Show-KV 'shared_phys' (X16 $st.SharedPhys)
  Show-KV 'fw' ("size {0} version_hash {1}" -f $st.FwSize, (X8 $st.FwVersionHash))
  $ms = [int64]$st.McuStatus
  Show-KV 'mcu_status' ("{0} ({1})" -f (X8 $st.McuStatus), $(if ($McuStatusNames.ContainsKey($ms)) { $McuStatusNames[$ms] } else { '?' }))
  Show-KV 'glb_version' ("{0} ({1})" -f (X8 $st.GlbVersion), (Format-GlbVersion $st.GlbVersion))
  $lastName = if ($IoctlByFunc.ContainsKey([int]$st.LastIoctl)) { $IoctlByFunc[[int]$st.LastIoctl] } elseif ($st.LastIoctl -eq 0) { 'none' } else { '?' }
  Show-KV 'last_op' ("{0} (0x{1:X3}) status {2} ({3})" -f $lastName, $st.LastIoctl, (X8 $st.LastStatus), (Get-NtName $st.LastStatus))
  Show-KV 'log_total' ("{0} bytes" -f $st.LogTotal)
  if ($st.Flags -band $K.STATE_F_LEAKED) { Out-Line '  WARNING: STATE_F_LEAKED: a teardown failed, the pool is deliberately kept; reboot before more tests' }
}

function Invoke-CmdState { Out-Line 'state: OK'; Show-State $script:Pre; Show-VidJobs $script:Pre; $script:Data = $script:Pre }

# =====================================================================================================================
# 视频节点与作业计数（Escape 0xE08 VIDEO_STATE，共享头 §16e）
#   公开级、只读。不读日志环：日志量大时 "vdec: nodes" 与 "vdec: jobs:" 会被冲掉，state 却要在设备重启之后任何时刻
#   都能读到节点数。驱动仍写那两行，留给事后查日志。本码不读写任何视频寄存器，视频关闭时也可以调用。
#   输出的文字格式保持旧版的 "nodes N, submit ..."；版本 2 另打一行 video_jobs_av1（引擎 1 / 节点 2 的计数与最近一次
#   swreg1 读数），版本 3 再打一行 video_jobs_enc（引擎 2 / 编码核 0 的计数与最近一次 0x02C 读数），版本 4 再打一行
#   video_jobs_inflight（每个视频节点"已受理而未完成"的作业数出现过的最大值，启动设备时清零；没有节点的引擎写
#   no node）。旧驱动不认识 0xE08 时打一行 not reported；旧驱动只回版本 1 的 64 字节、版本 2 的 104 字节、版本 3 的
#   144 字节时，video_jobs 仍然打印，后面各自的段写 not reported 与原因（版本号、实际字节数、该段结束的偏移）。都不
#   把 state 判失败。出参里的 Running 表示 vdec0 能否接作业（开关开、未失效且有节点，按需上电下未上电也为 1），真实
#   的上电状态由 video units（0xE11）读。版本 5 追加的 VDPU121 段（字段名前缀 Leg）在 LegNode 非 0（这次启动设备为它
#   上报了节点）时在 video_jobs_inflight 行的末尾加 vdpu121 一项，写法与编码核 0 那一项相同；计数全 0 也加（开发板判据
#   要在不执行作业时核它的节点序），LegNode 为 0（没有节点、旧驱动的短出参补零后解出 0）时不加，多一行全 0 的输出只会
#   干扰判读。rkjpegd 段（前缀 Jpg）同样在 JpgNode 非 0 时加 rkjpegd 一项，计数全 0 也加；JpgNode 为 0 时不加。
#   版本 6 的两个第二引擎段（Vd1 是 vdec1、Ve1 是编码核 1）与两个节点段（DecMc、EncMc）也只解码：第二引擎段非 0 时
#   把它加到 video_jobs_inflight 一行的末尾，节点段非 0 时另打一行 video_mcore；两段全 0 时不打。
#   版本 7 的运行时电源段打一行 video_rtpm 的头（视频开关、组件数、电源管理状态、空闲时长，state 命令另在末尾加
#   GET_STATE 读到的整个 GPU 运行时电源模式 gpu_rtpm），开关非 0 时每个组件再一行
#   （组件序、节点序、F 状态与八项计数）；旧驱动的版本 1～6 打一行 video_rtpm 的 not reported 与版本号。
#   版本 8 追加的 VEPU121 四核四段（段号按核号，Jpe0～Jpe3 是核 0～3）也只并入 video_jobs_inflight 一行：
#   Jpe<n>Node 非 0（这次启动设备为该核上报了节点）时在 rkjpegd 之后按核号加 vepu121-<n> 一项，
#   写法与 rkjpegd 一项相同，计数全 0 也加；Jpe<n>Node 为 0（没有节点、旧驱动的短出参补零后解出 0）时不加。
#   版本 9 追加的 RGA3 两核两段（段号按核号，Rg0、Rg1 是核 0、1）同样只并入 video_jobs_inflight 一行：
#   Rg<n>Node 非 0 时在 vepu121-3 之后按核号加 rga3-0、rga3-1 各一项，写法与 vepu121-<n> 一项相同，计数全 0 也加；
#   Rg<n>Node 为 0（没有节点、旧驱动的短出参补零后解出 0）时不加。Rg1Node 非 0（核 1 在 "RGA3" 节点的引擎集合里）
#   时 video_mcore 一行再加 rga3 node 一段（写法与 dec node、enc node 相同，node 后取 Rg0Node）；Rg1Node 为 0 时
#   不加这一段，其余两段照旧按四项全 0 的判据。
#   版本 10 追加的 IEP2 段（前缀 Iep，单核、没有第二引擎）同样只并入 video_jobs_inflight 一行：IepNode 非 0 时在
#   rga3-1 之后加 iep2 一项，写法与 vdpu121 一项相同，计数全 0 也加；IepNode 为 0（没有节点、旧驱动的短出参补零后
#   解出 0）时不加。
# =====================================================================================================================
# 0x380 的位名：bit2～bit9 与 driver\video_hw.c 的 Vdec0Name 逐字相同（那是按 RKG_VID_VDEC0_ST_* 的位序排的名字表，
#   见 docs\video\engine\jobs\reference.md 第 4 节的位表）；bit0、bit1 是中断与中断的原状态（同文件第 3 节），另加在这里
$VidStatusBits = @{ 0 = 'irq'; 1 = 'irq-raw'; 2 = 'ready'; 3 = 'bus'; 4 = 'error'; 5 = 'timeout'
  6 = 'buffer empty'; 7 = 'colmv ref error'; 8 = 'cabac end'; 9 = 'soft reset ready' }

# 0x380 的置起位，按位号从小到大写名字。读数是 0 时打 no bit set（一个位都没置起）；置起的位都在本表之外
#   （bit10 及以上）时打 no named bit——两种情况分开写，免得把"读到 0"与"读到不认识的位"混成一句话
function Format-VidStatus([uint32]$v) {
  if ($v -eq 0) { return 'no bit set' }
  $bits = @()
  for ($b = 0; $b -lt 10; $b++) { if ($v -band (1 -shl $b)) { $bits += ('bit{0} {1}' -f $b, $VidStatusBits[$b]) } }
  if (-not $bits) { return 'no named bit' }
  return ($bits -join ', ')
}

# VIDEO_STATE 的段序等于组件序，段 0 由整卡运行时电源填写。
function Get-VideoComponent0($videoState) { return $videoState.RtpmSeg[0] }

function Show-VidJobs([object]$State = $null) {
  # $State 是同一次运行的 GET_STATE 解码结果：取其 GpuRtpmMode 打在 video_rtpm 头一行；不给时头一行不带这一项
  $r = Invoke-Gpu 'VIDEO_STATE' $null $L.VIDEO_STATE.Size -Quiet
  if ($r.Error) {
    $nt = if ($r.PSObject.Properties.Name -contains 'Nt') { [uint32]$r.Nt } else { [uint32]0 }
    if ($nt -eq 0xC0000010L) {
      Show-KV 'video_jobs' 'not reported: the driver does not know Escape 0xE08 VIDEO_STATE'
    } elseif ($nt) {
      Show-KV 'video_jobs' ("not reported: Escape 0xE08 VIDEO_STATE failed (nt {0})" -f (X8 $nt))
    } else {
      Show-KV 'video_jobs' ("not reported: Escape 0xE08 VIDEO_STATE was not answered (win32 {0})" -f $r.Error)
    }
    return
  }
  # 十个版本的出参长度：版本 1 只有 vdec0 段，版本 2 加 AV1 段，版本 3 再加编码段，版本 4 再加在途作业段，版本 5 再加
  #   VDPU121 段与 rkjpegd 段，版本 6 再加两个第二引擎段与两个节点段，版本 7 再加运行时电源的四项与每个组件一段，
  #   版本 8 再加 VEPU121 四核的四段，版本 9 再加 RGA3 两核的两段与节点段，版本 10 再加 IEP2 段（本脚本的结构）
  $baseSize = 64                                   # 版本 1 的出参
  $av1End = 104                                    # 版本 2 的出参
  $encEnd = 144                                    # 版本 3 的出参
  $inflEnd = 168                                   # 版本 4 的出参
  $legEnd = 264                                    # 版本 5 的出参
  $v6End = 392                                     # 版本 6 的出参
  $v7End = 1048                                    # 版本 7 的出参（运行时电源段到这里为止）
  $v8End = 1240                                    # 版本 8 的出参（VEPU121 四段到这里为止）
  $v9End = 1352                                    # 版本 9 的出参（RGA3 三段到这里为止）
  $fullSize = [int]$L.VIDEO_STATE.Size             # 版本 10 的出参
  if ($r.Returned -lt $baseSize) {
    Show-KV 'video_jobs' ("not reported: the driver wrote {0} bytes, rkgpu_video_state is {1}" -f $r.Returned, $L.VIDEO_STATE.Size)
    return
  }
  # 旧驱动的短出参只有前缀：补零到当前长度再解，已认识的那一段的字段偏移不变
  $buf = $r.Output
  if ($r.Returned -lt $fullSize) {
    $buf = [byte[]]::new($fullSize)
    [Array]::Copy($r.Output, $buf, [Math]::Min([int]$r.Returned, $r.Output.Length))
  }
  $d = Read-Struct $buf 0 'VIDEO_STATE'
  if ($d.Size -ne $baseSize -and $d.Size -ne $av1End -and $d.Size -ne $encEnd -and $d.Size -ne $inflEnd -and
      $d.Size -ne $legEnd -and $d.Size -ne $v6End -and $d.Size -ne $v7End -and $d.Size -ne $v8End -and
      $d.Size -ne $v9End -and $d.Size -ne $fullSize) {
    Show-KV 'video_jobs' ("not reported: block size {0}, want {1}, {2}, {3}, {4}, {5}, {6}, {7}, {8}, {9} or {10}" -f $d.Size, $baseSize, $av1End, $encEnd, $inflEnd, $legEnd, $v6End, $v7End, $v8End, $v9End, $fullSize)
    return
  }
  if ($d.Version -lt 1 -or $d.Version -gt 10) {
    Show-KV 'video_jobs' ("not reported: block version {0}, want 1, 2, 3, 4, 5, 6, 7, 8, 9 or 10" -f $d.Version)
    return
  }
  $t = ('nodes {0}, submit {1}, ok {2}, start {3}, done {4}, fail {5}, timeout {6}, reject {7}, nostart {8}, ' +
        'queued {9}, preempt {10}') -f $d.Nodes, $d.Submit, $d.Ok, $d.Start, $d.Done, $d.Fail,
    $d.Timeout, $d.Reject, $d.Nostart, $d.Queued, $d.Preempt
  Show-KV 'video_jobs' ('{0}, last {1} ({2})' -f $t, (X8 $d.Last), (Format-VidStatus ([uint32]$d.Last)))
  # 版本 2 的 AV1 段在 64 字节之后：驱动报的版本是 2 而实际回的长度不足时，补零的缓冲会解出全零的 AV1 段，
  #   因此按 not reported 写原因（版本、实际字节数、这一段结束的偏移），不打这一行
  if ($d.Version -ge 2 -and $r.Returned -lt $av1End) {
    Show-KV 'video_jobs_av1' ("not reported: the driver reports rkgpu_video_state version {0} but wrote {1} bytes, the AV1 segment ends at {2} bytes" -f $d.Version, $r.Returned, $av1End)
  } elseif ($d.Version -ge 2) {
    $a = ('submit {0}, ok {1}, start {2}, done {3}, fail {4}, timeout {5}, reset {6}, reject {7}, fault {8}' -f
      $d.Av1Submit, $d.Av1Ok, $d.Av1Start, $d.Av1Done, $d.Av1Fail, $d.Av1Timeout, $d.Av1Reset, $d.Av1Reject, $d.Av1Fault)
    Show-KV 'video_jobs_av1' ('{0}, last {1}' -f $a, (X8 $d.Av1Last))
  } else {
    Show-KV 'video_jobs_av1' ("not reported: the driver reports rkgpu_video_state version {0} ({1} bytes), which has no AV1 segment" -f $d.Version, $d.Size)
  }
  # 版本 3 的编码段在 104 字节之后：判据与上面 AV1 段相同
  if ($d.Version -ge 3 -and $r.Returned -lt $encEnd) {
    Show-KV 'video_jobs_enc' ("not reported: the driver reports rkgpu_video_state version {0} but wrote {1} bytes, the encoding segment ends at {2} bytes" -f $d.Version, $r.Returned, $encEnd)
  } elseif ($d.Version -ge 3) {
    $e = ('submit {0}, ok {1}, start {2}, done {3}, fail {4}, timeout {5}, reset {6}, reject {7}, fault {8}' -f
      $d.EncSubmit, $d.EncOk, $d.EncStart, $d.EncDone, $d.EncFail, $d.EncTimeout, $d.EncReset, $d.EncReject, $d.EncFault)
    Show-KV 'video_jobs_enc' ('{0}, last {1}' -f $e, (X8 $d.EncLast))
  } else {
    Show-KV 'video_jobs_enc' ("not reported: the driver reports rkgpu_video_state version {0} ({1} bytes), which has no encoding segment" -f $d.Version, $d.Size)
  }
  # 版本 4 的在途作业段在 144 字节之后：判据与上面两段相同。每个引擎写"名字 node <节点序> max <最大值>"，
  #   节点序 0 表示这次启动设备没有为它报节点（写 no node，最大值不写）。版本 6 的两个第二引擎（vdec1、enc1）在
  #   它的一段不全为 0 时加到这一行的末尾；回包不足版本 6 的长度（版本 5 或更早）时不解新段。
  if ($d.Version -ge 4 -and $r.Returned -lt $inflEnd) {
    Show-KV 'video_jobs_inflight' ("not reported: the driver reports rkgpu_video_state version {0} but wrote {1} bytes, the in-flight segment ends at {2} bytes" -f $d.Version, $r.Returned, $inflEnd)
  } elseif ($d.Version -ge 4) {
    $parts = @(foreach ($eng in @(@('vdec0', $d.VdecNode, $d.VdecInflightMax), @('av1', $d.Av1Node, $d.Av1InflightMax),
                                 @('enc', $d.EncNode, $d.EncInflightMax))) {
      if ($eng[1] -eq 0) { '{0} no node' -f $eng[0] } else { '{0} node {1} max {2}' -f $eng[0], $eng[1], $eng[2] }
    })
    if ($d.Version -ge 6 -and $r.Returned -ge $v6End) {
      # 第二引擎段：十二个字段全为 0 表示这一次没有那个引擎在跑（驱动整段写 0），不加这一项
      foreach ($eng in @(@('vdec1', @($d.Vd1Submit, $d.Vd1Ok, $d.Vd1Start, $d.Vd1Done, $d.Vd1Fail, $d.Vd1Timeout,
                                   $d.Vd1Reset, $d.Vd1Reject, $d.Vd1Fault, $d.Vd1Last)),
                          @('enc1', @($d.Ve1Submit, $d.Ve1Ok, $d.Ve1Start, $d.Ve1Done, $d.Ve1Fail, $d.Ve1Timeout,
                                   $d.Ve1Reset, $d.Ve1Reject, $d.Ve1Fault, $d.Ve1Last)))) {
        if (@($eng[1] | Where-Object { $_ -ne 0 }).Count -eq 0) { continue }
        $node = if ($eng[0] -eq 'vdec1') { $d.Vd1Node } else { $d.Ve1Node }
        $max = if ($eng[0] -eq 'vdec1') { $d.Vd1InflightMax } else { $d.Ve1InflightMax }
        $parts += if ($node -eq 0) { '{0} no node' -f $eng[0] } else { '{0} node {1} max {2}' -f $eng[0], $node, $max }
      }
    }
    # VDPU121 段（版本 5）：LegNode 非 0 = 这次启动设备为它上报了节点（上电链完成过），计数全 0 也加这一项，便于在
    #   不执行作业时核它的节点序；LegNode 为 0（没有上电、旧驱动的短出参补零后解出 0）时不加
    if ($d.LegNode -ne 0) {
      $parts += 'vdpu121 node {0} max {1}' -f $d.LegNode, $d.LegInflightMax
    }
    # rkjpegd 段（版本 5）：JpgNode 非 0 = 这次启动设备为它上报了节点（上电链完成过），计数全 0 也加这一项，
    #   便于在不执行作业时核它的节点序；JpgNode 为 0 时不加
    if ($d.JpgNode -ne 0) {
      $parts += 'rkjpegd node {0} max {1}' -f $d.JpgNode, $d.JpgInflightMax
    }
    # VEPU121 四核段（版本 8）：Jpe<n>Node 非 0 = 这次启动设备为核 n 上报了节点（上电链完成过），计数全 0 也加，
    #   便于在不执行作业时核它的节点序；Jpe<n>Node 为 0（没有上电、旧驱动的短出参补零后解出 0）时不加。
    #   段号按核号：Jpe0～Jpe3 永远是核 0～3，与节点序无关（节点序写在 node 之后）
    if ($d.Version -ge 8 -and $r.Returned -ge $v8End) {
      foreach ($j in 0..3) {
        $node = $d."Jpe${j}Node"
        if ($node -ne 0) {
          $parts += 'vepu121-{0} node {1} max {2}' -f $j, $node, $d."Jpe${j}InflightMax"
        }
      }
    }
    # RGA3 两核段（版本 9）：Rg<n>Node 非 0 = 这次启动设备为核 n 上报了节点，计数全 0 也加（判据与 VEPU121 的
    #   四段相同）；Rg<n>Node 为 0（没有上电、旧驱动的短出参补零后解出 0）时不加。段号按核号：rga3-0、rga3-1
    #   永远是核 0、1，与节点序无关（节点序写在 node 之后）
    if ($d.Version -ge 9 -and $r.Returned -ge $v9End) {
      foreach ($j in 0..1) {
        $node = $d."Rg${j}Node"
        if ($node -ne 0) {
          $parts += 'rga3-{0} node {1} max {2}' -f $j, $node, $d."Rg${j}InflightMax"
        }
      }
    }
    # IEP2 段（版本 10）：IepNode 非 0 = 这次启动设备为它上报了节点（上电链完成过），计数全 0 也加（判据与 vdpu121
    #   一项相同）；IepNode 为 0（没有上电、旧驱动的短出参补零后解出 0）时不加。单核单元，没有第二引擎
    if ($d.Version -ge 10 -and $r.Returned -ge $fullSize -and $d.IepNode -ne 0) {
      $parts += 'iep2 node {0} max {1}' -f $d.IepNode, $d.IepInflightMax
    }
    Show-KV 'video_jobs_inflight' ($parts -join ', ')
  } else {
    Show-KV 'video_jobs_inflight' ("not reported: the driver reports rkgpu_video_state version {0} ({1} bytes), which has no in-flight segment" -f $d.Version, $d.Size)
  }
  # 版本 6 的两个节点段：DecMc 是节点 1、EncMc 是编码节点的四项计数。一段四项全为 0 表示那个节点不是两引擎节点，
  #   不加它；两段都全为 0 时不打 video_mcore 一行。版本 9 的 RgMc 是 "RGA3" 节点的同一段：Rg1Node 非 0（核 1 在
  #   节点的引擎集合里，节点是两引擎节点）时加 rga3 node 一段，计数全 0 也加（开发板判据要在不执行作业时核它的
  #   节点序）；Rg1Node 为 0（旧驱动的短出参补零后解出 0，或只选核 0）时不加
  if ($d.Version -ge 6 -and $r.Returned -ge $v6End) {
    $mc = @()
    if (@($d.DecMcNodeInflightMax, $d.DecMcPairStart, $d.DecMcOrderHeld, $d.DecMcOrderHeldMax |
        Where-Object { $_ -ne 0 }).Count -ne 0) {
      $mc += ('dec node {0}: node_inflight_max {1}, pair_start {2}, order_held {3} (max {4})' -f
        $d.VdecNode, $d.DecMcNodeInflightMax, $d.DecMcPairStart, $d.DecMcOrderHeld, $d.DecMcOrderHeldMax)
    }
    if (@($d.EncMcNodeInflightMax, $d.EncMcPairStart, $d.EncMcOrderHeld, $d.EncMcOrderHeldMax |
        Where-Object { $_ -ne 0 }).Count -ne 0) {
      $mc += ('enc node {0}: node_inflight_max {1}, pair_start {2}, order_held {3} (max {4})' -f
        $d.EncNode, $d.EncMcNodeInflightMax, $d.EncMcPairStart, $d.EncMcOrderHeld, $d.EncMcOrderHeldMax)
    }
    if ($d.Version -ge 9 -and $r.Returned -ge $v9End -and $d.Rg1Node -ne 0) {
      $mc += ('rga3 node {0}: node_inflight_max {1}, pair_start {2}, order_held {3} (max {4})' -f
        $d.Rg0Node, $d.RgMcNodeInflightMax, $d.RgMcPairStart, $d.RgMcOrderHeld, $d.RgMcOrderHeldMax)
    }
    if ($mc.Count) { Show-KV 'video_mcore' ($mc -join '; ') }
  }
  # 版本 7 的运行时电源段：一行头写视频开关 VideoRtpm、组件数、电源管理状态与空闲时长；视频开关非 0 时每个组件再一行
  #   （段序等于组件序，组件 0 是节点 0）。旧驱动回旧版本时写 not reported 与版本号，不判失败。运行时电源段在 1048 字节
  #   处结束：版本 8 的回包多出 VEPU121 四核四段，按 1048 判、不按整个结构判。
  #   组件 0 的一段：驱动在开关 GpuRtpm 不为 0 时填整个 GPU 运行时电源的 F 状态与计数（视频一侧这一段恒为 0）。
  #   GpuRtpm 的模式取自 GET_STATE 的 GpuRtpmMode（给了 $State 时在头一行末尾写 gpu_rtpm <模式>）。按视频开关算出的
  #   行数为 0 时（视频开关为 0，或视频没有建出组件），GpuRtpm 模式不为 0 或"段 0 的九项有一项不为 0"就打印组件 0
  #   一行：GpuRtpm 为 0 时这一段全 0，输出与没有这一行时相同。读这一段不唤醒 GPU
  $gpuMode = if ($null -ne $State) { [int]$State.GpuRtpmMode } else { -1 }
  if ($d.Version -ge 7 -and $r.Returned -ge $v7End) {
    $head = 'mode {0} comps {1} pm {2} idle_ms {3}' -f $d.RtpmMode, $d.RtpmComps, $d.RtpmPmState, $d.RtpmIdleMs
    if ($gpuMode -ge 0) { $head += (' gpu_rtpm {0}' -f $gpuMode) }
    Show-KV 'video_rtpm' $head
    $segs = [int]$L.VIDEO_STATE.By['RtpmSeg'].Count
    $n = 0
    if ($d.RtpmMode -ne 0) {
      $n = [Math]::Min([int]$d.RtpmComps, $segs)
    }
    if ($n -eq 0 -and $gpuMode -gt 0) {
      $n = 1
    }
    if ($n -eq 0) {
      $s0 = Get-VideoComponent0 $d
      if (@($s0.FState, $s0.ToF1, $s0.ToF0, $s0.Refused, $s0.ArrivedInF1, $s0.Fail, $s0.LastDownUs, $s0.LastUpUs, $s0.MaxUpUs |
          Where-Object { $_ -ne 0 }).Count -ne 0) {
        $n = 1
      }
    }
    for ($k = 0; $k -lt $n; $k++) {
      $sg = $d.RtpmSeg[$k]
      Show-KV 'video_rtpm' ('comp {0} node {1} F{2} to_f1 {3} to_f0 {4} refused {5} arrived {6} fail {7} down_us {8} up_us {9} max_up_us {10}' -f
        $k, $sg.Node, $sg.FState, $sg.ToF1, $sg.ToF0, $sg.Refused, $sg.ArrivedInF1, $sg.Fail, $sg.LastDownUs, $sg.LastUpUs, $sg.MaxUpUs)
    }
  } elseif ($d.Version -ge 7) {
    Show-KV 'video_rtpm' ("not reported: the driver reports version {0} but wrote {1} bytes, the runtime power segment ends at {2} bytes" -f $d.Version, $r.Returned, $v7End)
  } else {
    Show-KV 'video_rtpm' ("not reported (version {0})" -f $d.Version)
  }
}

function Read-PowerCycleComponent0([switch]$After) {
  $r = Invoke-Gpu 'VIDEO_STATE' $null $L.VIDEO_STATE.Size -Quiet
  if ($r.Error -and -not $After) {
    [void](Test-IoOk $r 'powercycle: VIDEO_STATE')
    return
  }
  $reason = if ($r.Error) {
    "VIDEO_STATE request failed (error $($r.Error))"
  } else {
    $d = Read-Struct $r.Output 0 'VIDEO_STATE'
    $seg = $L.VIDEO_STATE.By['RtpmSeg']
    $end = $seg.Offset + $seg.Count * $seg.ElemSize
    if ($d.Version -lt 7) {
      "VIDEO_STATE version $($d.Version) has no runtime power segment (need version 7 or later)"
    } elseif ($r.Returned -lt $end -or $d.Size -lt $end) {
      "VIDEO_STATE wrote $($r.Returned) bytes (block size $($d.Size)), the runtime power segment ends at $end bytes"
    }
  }
  if ($reason) {
    if ($After) { Show-KV 'component0' "not reported: $reason" 13 }
    else { Out-Line "ERROR: powercycle: $reason"; Set-Exit 2 }
    return
  }
  return (Get-VideoComponent0 $d)
}

function Invoke-CmdPowerCycle([uint32]$OffMs, [uint32]$WaitMs) {
  if (-not (Test-EscapeOnly 'powercycle' 'POWER_CYCLE')) { return }
  $mode = $script:Pre.GpuRtpmMode
  if ($mode -ne 2) {
    Out-Line "powercycle: gpu_rtpm $mode, not waiting for F1 (only mode 2 lets the driver enter F1 on this board)"
  } else {
    $component = Read-PowerCycleComponent0
    if ($null -eq $component) { return }
    Out-Line "powercycle: gpu_rtpm 2, component 0 F$($component.FState) at start, waiting up to $WaitMs ms for F1"
    $elapsed = 0
    if ($component.FState -ne 1) {
      $timer = [Diagnostics.Stopwatch]::StartNew()
      while ($component.FState -ne 1) {
        $remaining = $WaitMs - $timer.ElapsedMilliseconds
        if ($remaining -le 0) { break }
        Start-Sleep -Milliseconds ([Math]::Min(50, $remaining))
        $component = Read-PowerCycleComponent0
        if ($null -eq $component) { return }
        $elapsed = $timer.ElapsedMilliseconds
      }
    }
    if ($component.FState -ne 1) {
      Out-Line ("ERROR: powercycle: component 0 still F{0} after {1} ms (to_f1 {2}, to_f0 {3}, arrived {4}), escape 0x813 not sent" -f
        $component.FState, $WaitMs, $component.ToF1, $component.ToF0, $component.ArrivedInF1)
      Set-Exit 3
      return
    }
    Out-Line "powercycle: component 0 F1 after $elapsed ms, sending escape 0x813 (warm, off_ms $OffMs)"
  }

  $outSize = $L.POWER_CYCLE_OUT.Size
  $r = Invoke-Gpu 'POWER_CYCLE' (New-Struct 'POWER_CYCLE_IN' @{ OffMs = $OffMs; Mode = 0 }) $outSize
  try {
    if (-not (Test-IoOk $r 'powercycle')) { return }
    if ($r.Returned -lt $outSize) {
      Out-Line "ERROR: powercycle: the driver wrote $($r.Returned) bytes, rkgpu_esc_power_cycle_out is $outSize"
      Set-Exit 2
      return
    }
    $d = Read-Struct $r.Output 0 'POWER_CYCLE_OUT'
    $status = [uint32]$d.Result.Status
    $step = [uint32]$d.Result.Step
    $steps = @('done', 'refused', 'suspend failed', 'resume failed')
    $stepText = if ($step -lt [uint32]$steps.Count) { $steps[$step] } else { "value $step" }
    if ($status -eq 0) { Out-Line 'powercycle: OK' }
    else { Out-Line 'powercycle: FAILED'; Set-Exit 1 }
    Show-KV 'status' ('{0} ({1})' -f (Get-NtName $status), (X8 $status)) 13
    Show-KV 'step' ('{0}, elapsed {1} us' -f $stepText, $d.Result.ElapsedUs) 13
    Show-KV 'suspend' ('{0} us (status {1}, step {2})' -f $d.SuspendUs, (X8 $d.SuspendStatus), $d.SuspendStep) 13
    Show-KV 'off' "$($d.OffUs) us" 13
    Show-KV 'resume' ('{0} us (status {1}, step {2})' -f $d.ResumeUs, (X8 $d.ResumeStatus), $d.ResumeStep) 13
    Show-KV 'groups' ('{0} suspended, {1} terminated' -f $d.GroupsSuspended, $d.GroupsTerminated) 13
    Show-KV 'hw_state' ('after suspend {0}, after resume {1}' -f $HwNames[[int]$d.HwStateAfterSuspend], $HwNames[[int]$d.HwStateAfterResume]) 13
    if ($step -eq 1) {
      Show-KV 'note' "refused by the driver; the driver log line 'escape POWER_CYCLE refused' gives the reason (PowerCycleTest must be 1)" 13
    }
  } finally {
    $component = Read-PowerCycleComponent0 -After
    if ($null -ne $component) {
      Show-KV 'component0' ('F{0} to_f1 {1} to_f0 {2} arrived {3}' -f $component.FState, $component.ToF1, $component.ToF0, $component.ArrivedInF1) 13
    }
  }
}

# P0 快照：只读常开域
function Invoke-CmdPmu {
  $list = @(
    ($PmuBase + 0x10C), ($PmuBase + 0x118), ($PmuBase + 0x120), ($PmuBase + 0x14C), ($PmuBase + 0x180), ($PmuBase + 0x290),
    ($CruBase + 0x1C0), ($CruBase + 0x1C4), ($CruBase + 0x578), ($CruBase + 0x57C), ($CruBase + 0x580), ($CruBase + 0x584),
    ($CruBase + 0x840), ($CruBase + 0x908), ($CruBase + 0x90C), ($CruBase + 0xB08), ($CruBase + 0xB0C))
  $v = [Collections.Generic.Dictionary[long, uint32]]::new()          # 按插入顺序枚举；不用 [ordered]（整数键的坑）
  foreach ($p in $list) {
    $r = Invoke-Gpu 'READ_PHYS' (New-Struct 'PHYS_READ_IN' @{ Phys = $p; Count = 1 }) 4
    if (-not (Test-IoOk $r ("read_phys {0}" -f (X8 $p)))) { return }
    $v[[int64]$p] = [BitConverter]::ToUInt32($r.Output, 0)
  }
  Out-Line 'pmu: OK'
  foreach ($p in $v.Keys) { Out-Line ('  {0} = {1}  {2}' -f (X8 $p), (X8 $v[$p]), (Get-PhysName $p)) }
  $g = { param($off) $v[[int64]($PmuBase + $off)] }; $c = { param($off) $v[[int64]($CruBase + $off)] }
  $gpll = 24.0 * ((& $c 0x1C0) -band 0x3FF) / [Math]::Max(1, ((& $c 0x1C4) -band 0x3F)) / [Math]::Pow(2, (((& $c 0x1C4) -shr 6) -band 7))
  $s158 = & $c 0x578; $div = $s158 -band 0x1F; $mux = ($s158 -shr 5) -band 7; $pvt = ($s158 -shr 14) -band 1
  $src = @(@('GPLL', $gpll), @('CPLL', 1500), @('AUPLL', 786), @('NPLL', 850), @('SPLL', 702))
  $clk = if ($pvt) { 'PVTPLL path (bit14 = 1)' } elseif ($mux -lt 5) { '{0}/{1} = {2:F0} MHz' -f $src[$mux][0], ($div + 1), ($src[$mux][1] / ($div + 1)) } else { "mux $mux ?" }
  $g66 = & $c 0x908
  $closed = @(); foreach ($bit in 1, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14) { if ($g66 -band (1 -shl $bit)) { $closed += "bit$bit" } }
  $rst66 = (& $c 0xB08) -band 0x5F30; $rst67 = (& $c 0xB0C) -band 0x1C
  Out-Line ('  PD_GPU        {0} (BISR_STATUS4 bit1), PWR_GATE_ST0 bit0 = {1}, PWR_GATE_SFTCON0 bit0 = {2}' -f $(if ((& $g 0x290) -band 2) { 'on' } else { 'off' }), ((& $g 0x180) -band 1), ((& $g 0x14C) -band 1))
  Out-Line ('  GPU bus       idle req {0}, ack {1}, idle {2} (bit0 of 0x10C/0x118/0x120)' -f ((& $g 0x10C) -band 1), ((& $g 0x118) -band 1), ((& $g 0x120) -band 1))
  Out-Line ('  GPLL          {0:F0} MHz;  clk_gpu_src {1}' -f $gpll, $clk)
  Out-Line ('  GATE_CON66    {0}: closed {1} (bit1/4/6/7 = src/gpu/coregroup/stacks; 1 = gate closed)' -f (X8 $g66), $(if ($closed) { $closed -join ',' } else { 'none' }))
  Out-Line ('  GATE_CON67    {0}: pclk_gpu_grf {1}, clk_gpu_pvtpll {2};  GATE_CON16 bit11 pclk_mailbox0 {3}' -f (X8 (& $c 0x90C)), $(if ((& $c 0x90C) -band 4) { 'closed' } else { 'open' }), $(if ((& $c 0x90C) -band 8) { 'closed' } else { 'open' }), $(if ((& $c 0x840) -band 0x800) { 'closed' } else { 'open' }))
  Out-Line ('  SOFTRST       CON66 GPU bits {0}, CON67 GPU bits {1} (0 = not in reset)' -f (X8 $rst66), (X8 $rst67))
  $script:Data = [pscustomobject]@{ Values = $v; PdGpuOn = [bool]((& $g 0x290) -band 2); Gate66 = $g66; Clksel158 = $s158 }
}

function Invoke-CmdLog {
  if ($Saved) {
    # SavedLog 在驱动的持久状态键（IoOpenDriverRegistryKey 的 DriverRegKeyPersistentState）：它是服务键下与
    # Parameters 并列的子键，名字由系统给出，所以逐个找带这个值的子键，不写死名字。
    # Parameters 要跳过：驱动包 INF 写的缺省值在那里，原地升级前旧驱动可能把 SavedLog 留在那里，读到的是旧值。
    $svcPath = $ServiceKey -replace '\\Parameters$', ''
    $b = $null
    $where = ''
    $svc = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($svcPath)
    if ($svc) {
      foreach ($name in $svc.GetSubKeyNames()) {
        if ($name -eq 'Parameters') { continue }
        $sub = $svc.OpenSubKey($name)
        $v = if ($sub) { $sub.GetValue('SavedLog') } else { $null }
        if ($sub) { $sub.Close() }
        if ($v) { $b = $v; $where = "$svcPath\$name"; break }
      }
      $svc.Close()
    }
    if (-not $b) {
      Out-Line "log -Saved: no SavedLog in the persistent state key under HKLM\$svcPath (Parameters skipped: it can hold a value left by the previous driver); the driver writes it when the device stops or start fails"
      Set-Exit 2
      return
    }
    Out-Line ("--- HKLM\{0}\SavedLog ({1} bytes)" -f $where, $b.Length)
    Out-Text ($Utf8.GetString([byte[]]$b).TrimEnd([char]0))
    return
  }
  if ($Kernel) {
    $f = Join-Path $LogDir 'rk3588gpu-kernel.log'
    if (-not (Test-Path -LiteralPath $f)) { Out-Line "log -Kernel: $f not found"; Set-Exit 2; return }
    $fs = [IO.FileStream]::new($f, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
    try { $sr = [IO.StreamReader]::new($fs, $Utf8); $text = $sr.ReadToEnd() } finally { $fs.Dispose() }
    $lines = $text -split "`r?`n"; $n = if ($Tail) { [int]$Tail } else { 60 }
    Out-Line ("--- {0} (last {1} of {2} lines)" -f $f, [Math]::Min($n, $lines.Count), $lines.Count)
    $tailText = ($lines | Select-Object -Last $n) -join "`n"
    Out-Text $tailText
    $script:Data = [pscustomobject]@{ Source = $f; Text = $tailText }
    return
  }
  $posFile = Join-Path $LogDir '.logpos'
  if ($Tail) {
    $d = Read-DriverLog 0
    if ($d.Error) { [void](Test-IoOk $(if (Test-EscIo $d.Io) { $d.Io } else { [pscustomobject]@{ Error = $d.Error; OpenFailed = $false } }) 'get_log'); return }
    $lines = $d.Text.TrimEnd("`n") -split "`n"
    Out-Line ("--- driver log (last {0} lines)" -f [Math]::Min([int]$Tail, $lines.Count))
    $tailText = ($lines | Select-Object -Last ([int]$Tail)) -join "`n"
    Out-Text $tailText
    $script:Data = [pscustomobject]@{ Source = 'GET_LOG'; Text = $tailText }
    return
  }
  $from = [uint64]0
  if (-not $All -and (Test-Path -LiteralPath $posFile)) {
    try { $from = [uint64]::Parse((Get-Content -LiteralPath $posFile -Raw).Trim()) } catch { $from = 0 }
    if ($script:Pre -and $from -gt $script:Pre.LogTotal) { Out-Line "(log position $from is past the end $($script:Pre.LogTotal): the driver was reloaded; reading from the start)"; $from = 0 }
  }
  $savePos = { param($p) try { [IO.File]::WriteAllText($posFile, "$p") } catch { } }
  do {
    $d = Read-DriverLog $from
    if ($d.Error) {
      if (-not $Follow) { [void](Test-IoOk $(if (Test-EscIo $d.Io) { $d.Io } else { [pscustomobject]@{ Error = $d.Error; OpenFailed = $true } }) 'get_log'); return }
      if (Test-EscIo $d.Io) {
        # WDDM：设备重启后适配器 LUID 会变——下一轮重新认适配器
        [Console]::Out.WriteLine(("(adapter not available: {0} nt {1} status {2}; retrying)" -f $d.Io.Stage, (X8 $d.Io.Nt), (X8 $d.Io.Status)))
        $script:Transport = $null
      } else {
        [Console]::Out.WriteLine("(device not available: win32 $($d.Error); retrying)")
      }
      Start-Sleep -Seconds 1; continue
    }
    if ($d.Next -lt $from) { Out-Line '(driver log restarted)'; $from = 0; continue }
    if ($d.Dropped) { Out-Line "($($d.Dropped) bytes dropped: overwritten before they were read)" }
    Out-Text $d.Text
    $from = $d.Next; & $savePos $from
    if ($Follow -and -not $d.Text) { Start-Sleep -Milliseconds 250 }
  } while ($Follow)
}

function Invoke-CmdRead {
  $off = ConvertTo-Num (Get-Arg 0 'offset') 'offset' 0x1FFFFC
  $cnt = if ($Rest.Count -gt 1) { ConvertTo-Num $Rest[1] 'count' $K.REG_READ_MAX } else { 1 }
  if ($off -band 3) { throw [Management.Automation.PSArgumentException]::new('offset must be 4-byte aligned') }
  if ($cnt -lt 1) { throw [Management.Automation.PSArgumentException]::new('count must be >= 1') }
  if ($off + 4 * $cnt -gt 0x200000) { throw [Management.Automation.PSArgumentException]::new('offset + 4 * count exceeds the 2 MB MMIO window') }
  $r = Invoke-Gpu 'READ_REG' (New-Struct 'REG_READ_IN' @{ Offset = $off; Count = $cnt }) ([int](4 * $cnt))
  if (-not (Test-IoOk $r 'read')) { return }
  Out-Line 'read: OK'
  $vals = for ($i = 0; $i -lt $r.Returned / 4; $i++) { [BitConverter]::ToUInt32($r.Output, 4 * $i) }
  for ($i = 0; $i -lt @($vals).Count; $i++) { $o = $off + 4 * $i; Out-Line ('  0x{0:X5} = {1}  {2}' -f $o, (X8 @($vals)[$i]), (Get-RegName $o)) }
  $script:Data = [pscustomobject]@{ Offset = $off; Values = [uint32[]]@($vals) }
}

function Invoke-CmdWrite {
  $off = ConvertTo-Num (Get-Arg 0 'offset') 'offset' 0x1FFFFC
  $val = ConvertTo-Num (Get-Arg 1 'value') 'value' 0xFFFFFFFFL
  if ($off -band 3) { throw [Management.Automation.PSArgumentException]::new('offset must be 4-byte aligned') }
  $flags = if ($NoRead) { $K.WRITE_F_NO_READ } else { 0 }
  $r = Invoke-Gpu 'WRITE_REG' (New-Struct 'REG_WRITE_IN' @{ Offset = $off; Value = $val; Flags = $flags }) $L.REG_WRITE_OUT.Size
  if (-not (Test-IoOk $r 'write')) { return }
  $o = Read-Struct $r.Output 0 'REG_WRITE_OUT'
  Out-Line 'write: OK'
  Out-Line ('  0x{0:X5} {1}: {2} -> wrote {3} -> {4}' -f $off, (Get-RegName $off), (X8 $o.Before), (X8 $val), (X8 $o.After))
  $script:Data = $o
}

function Invoke-CmdRegs {
  $groups = @(@(0x000, 8), @(0x020, 4), @(0x034, 1), @(0x03C, 3), @(0x100, 2), @(0x110, 2), @(0x120, 2), @(0x140, 2), @(0x150, 2),
              @(0x160, 2), @(0x200, 2), @(0x210, 2), @(0x220, 2), @(0x280, 1), @(0x300, 2), @(0x700, 2), @(0x1000, 4), @(0x2000, 4),
              @(0x2400, 16), @(0x10000, 1))
  $all = [Collections.Generic.SortedDictionary[int, uint32]]::new()   # 不能用 [ordered]：int 键会走按位置的索引器
  foreach ($gr in $groups) {
    $r = Invoke-Gpu 'READ_REG' (New-Struct 'REG_READ_IN' @{ Offset = $gr[0]; Count = $gr[1] }) (4 * $gr[1])
    if (-not (Test-IoOk $r ('read 0x{0:X}' -f $gr[0]))) { return }
    for ($i = 0; $i -lt $gr[1]; $i++) { $all[[int]($gr[0] + 4 * $i)] = [BitConverter]::ToUInt32($r.Output, 4 * $i) }
  }
  Out-Line 'regs: OK'
  foreach ($o in $all.Keys) {
    # MMU_INT_RAWSTAT bit16 只加说明、不做判定。bit16 是 AS0 的命令完成（REQ_COMPLETE），不是故障：第 0～15 位是 AS n 的
    # 页错误，第 16～31 位是 AS n 的命令完成（panthor_mmu.c panthor_mmu_fault_mask()）；CSF GPU 的总线错误由 GPU_FAULTSTATUS
    # 报告。开发板实测：固件装载写 AS0 UPDATE 之后 bit16 置上并一直保持，同时 AS_STATUS、FAULTSTATUS、GPU_FAULT 都是 0，
    # MCU 启动与 PING 正常。
    $n16 = if ($o -eq 0x2000 -and ($all[$o] -band 0x10000)) { '  (bit16: set after AS0 UPDATE on this board, not a fault; it is the AS0 command done bit (REQ_COMPLETE))' } else { '' }
    Out-Line ('  0x{0:X5} = {1}  {2}{3}' -f $o, (X8 $all[$o]), (Get-RegName $o), $n16)
  }
  $script:Data = [pscustomobject]@{ Values = $all }
}

function Invoke-CmdRphys {
  $p = ConvertTo-Num (Get-Arg 0 'physical address') 'physical address' 0xFFFFFFFFL
  $cnt = if ($Rest.Count -gt 1) { ConvertTo-Num $Rest[1] 'count' $K.REG_READ_MAX } else { 1 }
  if ($p -band 3) { throw [Management.Automation.PSArgumentException]::new('address must be 4-byte aligned') }
  $r = Invoke-Gpu 'READ_PHYS' (New-Struct 'PHYS_READ_IN' @{ Phys = $p; Count = $cnt }) ([int](4 * $cnt))
  if (-not (Test-IoOk $r 'rphys')) { Out-Line '  (0x811 reads PMU1 0xFD8D8000..+0x400, CRU 0xFD7C0000..+0x1000 and VOP2 0xFDD90000..+0x2000 with the display context up; 0x812 writes PMU1 and CRU only)'; return }
  Out-Line 'rphys: OK'
  $vals = for ($i = 0; $i -lt $r.Returned / 4; $i++) { [BitConverter]::ToUInt32($r.Output, 4 * $i) }
  for ($i = 0; $i -lt @($vals).Count; $i++) { $a = $p + 4 * $i; Out-Line ('  {0} = {1}  {2}' -f (X8 $a), (X8 @($vals)[$i]), (Get-PhysName $a)) }
  $script:Data = [pscustomobject]@{ Phys = $p; Values = [uint32[]]@($vals) }
}

# VOP2 寄存器解码（纯函数，主机测试单独取出喂读数）。$Reg 按 VOP2 窗内偏移存 32 位原值。
# 槽区间与归属的算法见 docs/external/vop2-hdmi/README.md 的"层序"与"端口归属"；读通道号与总线号的位域见
# 同一文件的"AXI 总线与读通道号"与 Cluster 表。地址都相对 VOP2 主窗。
function Get-Vop2Decoded($Reg) {
  $wins = @(
    @{ Name = 'CLUSTER0'; Off = 0x1000; Sel = 0; PortOff = 0; Cluster = $true },
    @{ Name = 'CLUSTER1'; Off = 0x1200; Sel = 1; PortOff = 1; Cluster = $true },
    @{ Name = 'ESMART0';  Off = 0x1800; Sel = 2; PortOff = 4; Cluster = $false },
    @{ Name = 'ESMART1';  Off = 0x1A00; Sel = 3; PortOff = 5; Cluster = $false },
    @{ Name = 'CLUSTER2'; Off = 0x1400; Sel = 4; PortOff = 2; Cluster = $true },
    @{ Name = 'CLUSTER3'; Off = 0x1600; Sel = 5; PortOff = 3; Cluster = $true },
    @{ Name = 'ESMART2';  Off = 0x1C00; Sel = 6; PortOff = 6; Cluster = $false },
    @{ Name = 'ESMART3';  Off = 0x1E00; Sel = 7; PortOff = 7; Cluster = $false }
  )
  $layerSel = [uint32]$Reg[0x604]
  $portSel = [uint32]$Reg[0x608]
  $pd = [uint32]$Reg[0x034]
  $status0 = [uint32]$Reg[0x060]

  # 槽区间：起始 = 前一个口的 port mux + 1，终止 = 本口 port mux；8 = 该口没有层。
  $mux = @()
  for ($vp = 0; $vp -lt 4; $vp++) { $mux += [int](($portSel -shr (4 * $vp)) -band 0xF) }
  $slots = @()
  $start = 0
  for ($vp = 0; $vp -lt 4; $vp++) {
    if ($mux[$vp] -eq 8 -or $mux[$vp] -lt $start) {
      $slots += $null
    } else {
      $slots += ,@($start, $mux[$vp])
      $start = $mux[$vp] + 1
    }
  }

  $list = @()
  # Esmart 的线性 YUV 格式码（REGION0_CTRL 的 [5:1]）与名字。0x04～0x06 是半平面，0x08～0x0B 是打包，
  # 0x14～0x16 是紧凑 10 位。名字取本驱动写这个格式时的叫法（NV12、NV16、NV24、YUY2），其余按 TRM 的格式码表。
  $yuvNames = @{
    0x04 = 'NV12'; 0x05 = 'NV16'; 0x06 = 'NV24'
    0x08 = 'YVYU422'; 0x09 = 'YVYU420'; 0x0A = 'YUY2'; 0x0B = 'VYUY420'
    0x14 = 'YUV420_10B'; 0x15 = 'YUV422_10B'; 0x16 = 'YUV444_10B'
  }
  # CTRL0 的 [3:2] 是 CSC 模式，名字与内核日志 flip3 行的 csc 一格相同。
  $cscNames = @('bt601l', 'bt709l', 'bt601f', 'bt2020')
  foreach ($w in $wins) {
    $b = [int]$w.Off
    # Cluster：CTRL0 +0x00 的 bit0 = WIN_EN、[5:1] = 格式，CTRL2 +0x08 = 读通道号，CLUSTER_CTRL +0x100 bit13 = 总线。
    # Esmart：REGION0_CTRL +0x10 的 bit0 = WIN_EN、[5:1] = 格式，CTRL1 +0x04 = 读通道号，AXI_CTRL +0x08 bit1 = 总线。
    $fmtReg = if ($w.Cluster) { [uint32]$Reg[$b + 0x00] } else { [uint32]$Reg[$b + 0x10] }
    if ($w.Cluster) {
      $chReg = [uint32]$Reg[$b + 0x08]
      $chY = [int]($chReg -band 0xF)
      $chU = [int](($chReg -shr 5) -band 0xF)
      $bus = [int]((([uint32]$Reg[$b + 0x100]) -shr 13) -band 1)
    } else {
      $chReg = [uint32]$Reg[$b + 0x04]
      $chY = [int](($chReg -shr 4) -band 0x1F)
      $chU = [int](($chReg -shr 12) -band 0x1F)
      $bus = [int]((([uint32]$Reg[$b + 0x08]) -shr 1) -band 1)
    }
    $owner = [int](($portSel -shr (16 + 2 * [int]$w.PortOff)) -band 3)
    $fmtCode = [int](($fmtReg -shr 1) -band 0x1F)
    # YUV 的六项只对 Esmart 窗口有意义：Cluster 的 YUV 只走 AFBC，寄存器也不同。
    $yuvName = $null
    $uvSwap = 0
    $y2r = 0
    $csc = $null
    $uvAddr = [uint32]0
    $uvVir = [uint32]0
    if (-not $w.Cluster) {
      if ($yuvNames.ContainsKey($fmtCode)) { $yuvName = $yuvNames[$fmtCode] }
      $ctrl0 = [uint32]$Reg[$b + 0x00]
      $uvSwap = [int](($fmtReg -shr 16) -band 1)
      $y2r = [int]($ctrl0 -band 1)
      $csc = $cscNames[[int](($ctrl0 -shr 2) -band 3)]
      $uvAddr = [uint32]$Reg[$b + 0x18]
      $uvVir = [uint32]$Reg[$b + 0x1C]
    }
    $slot = -1
    if ($null -ne $slots[$owner]) {
      $first = [int]$slots[$owner][0]
      $last = [int]$slots[$owner][1]
      for ($s = $first; $s -le $last; $s++) {
        if ([int](($layerSel -shr (4 * $s)) -band 0xF) -eq [int]$w.Sel) { $slot = $s }
      }
    }
    # 缩放：Esmart 的 SCL_CTRL（块内 +0x30）每轴一个模式位与一个滤波位，亮度在 [7:0]、色度在 [15:8] 同序，
    # [19:16] 是两组双三次系数；Cluster 的 WIN_CTRL1（块内 +0x04）只有两个模式位 [13:12]、[15:14]，
    # 横向放大由硬件固定双三次，[3:2] 是双三次系数选择 [TRM]。位域与写表一侧同序（driver\dispout_regs.h）。
    $sclInfo = if ($w.Cluster) {
      $ctrl1 = [uint32]$Reg[$b + 0x04]
      [pscustomobject]@{
        Cluster = $true
        HMode = [int](($ctrl1 -shr 12) -band 3); VMode = [int](($ctrl1 -shr 14) -band 3)
        Coe = [int](($ctrl1 -shr 2) -band 3)
      }
    } else {
      $scl = [uint32]$Reg[$b + 0x30]
      [pscustomobject]@{
        Cluster = $false
        HMode = [int]($scl -band 3); HFilter = [int](($scl -shr 2) -band 3)
        VMode = [int](($scl -shr 4) -band 3); VFilter = [int](($scl -shr 6) -band 3)
        ChromaHMode = [int](($scl -shr 8) -band 3); ChromaHFilter = [int](($scl -shr 10) -band 3)
        ChromaVMode = [int](($scl -shr 12) -band 3); ChromaVFilter = [int](($scl -shr 14) -band 3)
        CoeH = [int](($scl -shr 16) -band 3); CoeV = [int](($scl -shr 18) -band 3)
      }
    }
    $act = [uint32]$Reg[$b + 0x20]
    $dsp = [uint32]$Reg[$b + 0x24]
    $st = [uint32]$Reg[$b + 0x28]
    $list += [pscustomobject]@{
      Name = $w.Name; Offset = $b; Sel = [int]$w.Sel; PortOff = [int]$w.PortOff
      Enabled = (($fmtReg -band 1) -ne 0); Format = $fmtCode
      Owner = $owner; Slot = $slot; Bus = $bus; Yrgb = $chY; Uv = $chU
      SrcW = [int]($act -band 0xFFFF) + 1; SrcH = [int](($act -shr 16) -band 0xFFFF) + 1
      DstW = [int]($dsp -band 0xFFFF) + 1; DstH = [int](($dsp -shr 16) -band 0xFFFF) + 1
      X = [int]($st -band 0xFFFF); Y = [int](($st -shr 16) -band 0xFFFF)
      Yuv = $yuvName; UvSwap = $uvSwap; Y2r = $y2r; Csc = $csc; UvAddr = $uvAddr; UvVir = $uvVir; Scl = $sclInfo
    }
  }

  # 同一总线上同时取数的窗口读通道号必须不同；只比开着的窗口（关着的窗口不取数）。
  $dups = @()
  foreach ($bus in @(0, 1)) {
    $on = @($list | Where-Object { $_.Enabled -and $_.Bus -eq $bus })
    for ($i = 0; $i -lt $on.Count; $i++) {
      for ($j = $i + 1; $j -lt $on.Count; $j++) {
        if ($on[$i].Yrgb -ne 0 -and $on[$i].Yrgb -eq $on[$j].Yrgb) {
          $dups += ('bus {0}: {1} and {2} share yrgb 0x{3:X2}' -f $bus, $on[$i].Name, $on[$j].Name, $on[$i].Yrgb)
        }
        if ($on[$i].Uv -ne 0 -and $on[$i].Uv -eq $on[$j].Uv) {
          $dups += ('bus {0}: {1} and {2} share uv 0x{3:X2}' -f $bus, $on[$i].Name, $on[$j].Name, $on[$i].Uv)
        }
      }
    }
  }

  $mix = @()
  for ($m = 0; $m -lt 7; $m++) {
    $o = 0x650 + 0x10 * $m
    $vals = @([uint32]$Reg[$o], [uint32]$Reg[$o + 4], [uint32]$Reg[$o + 8], [uint32]$Reg[$o + 0xC])
    if (($vals[0] -bor $vals[1] -bor $vals[2] -bor $vals[3]) -ne 0) {
      $mix += [pscustomobject]@{ Index = $m; Offset = $o; Values = $vals }
    }
  }

  # SYS_PD_CTRL：bit0～3 = CLUSTER0～3、bit7 = PD_ESMART，1 = 关电；SYS_STATUS0：bit8～11、bit15，0 = 已上电。
  $clOff = @(); $clSt = @()
  for ($i = 0; $i -lt 4; $i++) {
    if (($pd -band (1 -shl $i)) -ne 0) { $clOff += $i }
    if (($status0 -band (1 -shl (8 + $i))) -ne 0) { $clSt += $i }
  }
  $pw = [pscustomobject]@{
    PdCtrl = $pd; Status0 = $status0
    ClusterPdOff = $clOff; EsmartPdOff = (($pd -band 0x80) -ne 0)
    ClusterStatusSet = $clSt; EsmartStatusSet = (($status0 -band 0x8000) -ne 0)
  }

  # 窗口延迟：SMART_DLY_NUM（0x6F8）每字节一个 ESMART，布局见 docs/external/vop2-hdmi/README.md 的"窗口延迟
  # SMART_DLY_NUM"。Cluster 的 0x6F0、0x6F4 逐窗口字节布局未查到，只报原值，不猜。
  $dly = [pscustomobject]@{
    Esmart = @(0..3 | ForEach-Object { [int](([uint32]$Reg[0x6F8] -shr (8 * $_)) -band 0xFF) })
    ClusterRaw = @([uint32]$Reg[0x6F0], [uint32]$Reg[0x6F4])
  }

  [pscustomobject]@{
    Mux = $mux; Slots = $slots; Owners = @($list | ForEach-Object { $_.Owner })
    Windows = $list; Dups = $dups; Mixers = $mix; Power = $pw; Delays = $dly
  }
}

# 一行 win 的原文。YUV 的六项只在 Esmart 窗口的格式码认得时追加：格式码不认得时只打 `fmt` 的数字，
# 与不带 YUV 字段的行相同。开着的窗口在行尾追加 scl：缩放模式与滤波、双三次系数。解码与格式化分开，
# 单测可以只喂解码结果核对整行。
function Format-Vop2WinLine($Win) {
  $slot = if ($Win.Slot -ge 0) { 'slot ' + $Win.Slot } else { 'no slot' }
  $line = '  win {0,-8} {1} {2,-8} owner VP{3} bus {4} yrgb 0x{5:X2} uv 0x{6:X2} {7}x{8} -> {9}x{10} at {11},{12} fmt {13}' -f
    $Win.Name, $(if ($Win.Enabled) { 'on ' } else { 'off' }), $slot, $Win.Owner, $Win.Bus, $Win.Yrgb, $Win.Uv,
    $Win.SrcW, $Win.SrcH, $Win.DstW, $Win.DstH, $Win.X, $Win.Y, $Win.Format
  if ($null -ne $Win.Yuv) {
    $line += ' yuv {0} uv_swap {1} y2r {2} csc {3} uv 0x{4:X8} uvvir 0x{5:X8}' -f
      $Win.Yuv, [int]$Win.UvSwap, [int]$Win.Y2r, $Win.Csc, [uint32]$Win.UvAddr, [uint32]$Win.UvVir
  }
  if ($Win.Enabled) {
    # Esmart 每轴写"模式/滤波"。模式 1 是放大、2 是缩小，0 与 3 都是不缩放（TRM 写 2'b11 是保留值，
    # 按不缩放判）；滤波码按模式解：放大 0 最近邻、1 双线性、2 双三次，缩小 2 是平均，码 3 保留。
    # 不缩放时滤波位无意义，写 '-'。
    $none = 'none/-'
    $up = @('up/nearest', 'up/bilinear', 'up/bicubic', 'up/rsv3')
    $down = @('down/nearest', 'down/bilinear', 'down/average', 'down/rsv3')
    $axis = {
      param([int]$Mode, [int]$Filter)
      if ($Mode -eq 1) { $up[$Filter] } elseif ($Mode -eq 2) { $down[$Filter] } else { $none }
    }
    if ($Win.Scl.Cluster) {
      # Cluster：横向放大没有滤波位，硬件固定双三次；竖向与两个缩小的滤波由硬件固定双线性。
      $h = if ($Win.Scl.HMode -eq 1) { 'up/bicubic(fixed)' } elseif ($Win.Scl.HMode -eq 2) { 'down/bilinear' } else { $none }
      $v = if ($Win.Scl.VMode -eq 1) { 'up/bilinear' } elseif ($Win.Scl.VMode -eq 2) { 'down/bilinear' } else { $none }
      $line += ' scl h={0} v={1} coe {2}' -f $h, $v, $Win.Scl.Coe
    } else {
      $line += ' scl y h={0} v={1}' -f (& $axis $Win.Scl.HMode $Win.Scl.HFilter), (& $axis $Win.Scl.VMode $Win.Scl.VFilter)
      if ($null -ne $Win.Yuv) {
        # 色度一组的模式位与滤波位按色度源宽高另算，与亮度一组不同源，因此单独写出。
        $line += ' c h={0} v={1}' -f (& $axis $Win.Scl.ChromaHMode $Win.Scl.ChromaHFilter),
          (& $axis $Win.Scl.ChromaVMode $Win.Scl.ChromaVFilter)
      }
      $line += ' coe {0}/{1}' -f $Win.Scl.CoeH, $Win.Scl.CoeV
    }
  }
  return $line
}

# ---- gpudiag wire：两个 HDMI 控制器的信息帧寄存器与对应 VP 的 DSP_CTRL ------------------------------------------------
# 端口到控制器与 VP 的对应取自驱动端口表（driver\dispout_regs.h 的 RKG_DISP_PORT_HW_INIT）：端口 0 = HDMI0
# 0xFDE80000、VP2（0x0E00）；端口 1 = HDMI1 0xFDEA0000、VP1（0x0D00）。0x811 的 HDMI 只读窗口在本笔内映射、读完即解。
$HdmiPortPhys = @(0xFDE80000L, 0xFDEA0000L)
$HdmiPortVp = @(2, 1)
$WireVop2Base = 0xFDD90000L

# 信息帧里的数据字节（1 起）：数据字节 1～3 在字 1 的 [23:8]，其后每四个字节一个字（低字节在前）。
# 字 0 只放版本与长度，所以第一个数据字节从字 1 的 [15:8] 起。纯函数，不访问设备。
function Get-WireDataByte([uint32[]]$Words, [int]$Index) {
  if ($null -eq $Words -or $Index -lt 1) { return 0 }
  if ($Index -le 3) { return ([uint32]$Words[1] -shr (8 * $Index)) -band 0xFF }
  $k = $Index - 4
  $wi = 2 + [int][Math]::Floor($k / 4)
  if ($wi -ge $Words.Count) { return 0 }
  return ([uint32]$Words[$wi] -shr (8 * ($k % 4))) -band 0xFF
}

# AVI 五个字解码。字 0 的 [15:8] 是版本、[23:16] 是长度；字 1 的低字节是校验和，其后从数据字节 1 起。
# 字段按 CTA-861 的 AVI 布局：DB1 [6:5] Y、DB2 [7:6] C、DB3 [6:4] EC 与 [3:2] Q、DB4 是 VIC（7 位）。
# 校验和按"类型字节 0x82 + 版本 + 长度 + 校验和 + 13 个数据字节之和模 256 为 0"核。纯函数。
function Get-WireAviText([uint32[]]$Words) {
  $ver = ([uint32]$Words[0] -shr 8) -band 0xFF
  $len = ([uint32]$Words[0] -shr 16) -band 0xFF
  $csum = [uint32]$Words[1] -band 0xFF
  $sum = 0x82 + $ver + $len + $csum
  for ($i = 1; $i -le 13; $i++) { $sum += (Get-WireDataByte $Words $i) }
  $ck = if (($sum % 256) -eq 0) { 'ok' } else { 'bad' }
  $db1 = Get-WireDataByte $Words 1
  $db2 = Get-WireDataByte $Words 2
  $db3 = Get-WireDataByte $Words 3
  $db4 = Get-WireDataByte $Words 4
  return ('ver={0} len={1} checksum={2} Y={3} C={4} EC={5} Q={6} VIC={7}' -f $ver, $len, $ck,
    (($db1 -band 0x60) -shr 5), (($db2 -band 0xC0) -shr 6), (($db3 -band 0x70) -shr 4), (($db3 -band 0x0C) -shr 2),
    ($db4 -band 0x7F))
}

# DRM 八个字解码。字 0 的 [15:8] 是版本、[23:16] 是长度；字 1 的低字节是校验和，其后从数据字节 1 起：
# DB1 是 EOTF、DB2 是描述符类型，DB19～DB26 是最大母版亮度、最小母版亮度、MaxCLL、MaxFALL（各 16 位低字节在前）。
# 校验和按"类型字节 0x87 + 版本 + 长度 + 校验和 + 26 个数据字节之和模 256 为 0"核。纯函数。
function Get-WireDrmText([uint32[]]$Words) {
  $ver = ([uint32]$Words[0] -shr 8) -band 0xFF
  $len = ([uint32]$Words[0] -shr 16) -band 0xFF
  $csum = [uint32]$Words[1] -band 0xFF
  $sum = 0x87 + $ver + $len + $csum
  for ($i = 1; $i -le 26; $i++) { $sum += (Get-WireDataByte $Words $i) }
  $ck = if (($sum % 256) -eq 0) { 'ok' } else { 'bad' }
  $eotf = Get-WireDataByte $Words 1
  $smd = Get-WireDataByte $Words 2
  $maxLum = (Get-WireDataByte $Words 19) + ((Get-WireDataByte $Words 20) -shl 8)
  $minLum = (Get-WireDataByte $Words 21) + ((Get-WireDataByte $Words 22) -shl 8)
  $maxCll = (Get-WireDataByte $Words 23) + ((Get-WireDataByte $Words 24) -shl 8)
  $maxFall = (Get-WireDataByte $Words 25) + ((Get-WireDataByte $Words 26) -shl 8)
  $eName = switch ($eotf) { 0 { 'SDR' } 1 { 'HDR' } 2 { 'ST2084' } 3 { 'HLG' } default { 'reserved' } }
  return ('ver={0} len={1} checksum={2} eotf={3}({4}) smd={5} max_lum={6} min_lum={7} maxcll={8} maxfall={9}' -f
    $ver, $len, $ck, $eotf, $eName, $smd, $maxLum, $minLum, $maxCll, $maxFall)
}

# PKTSCHED_PKT_EN：bit13 AVI 数据岛使能、bit17 DRM 静态元数据信息帧使能。纯函数。
function Get-WirePktEnText([uint32]$Value) {
  return ('avi_tx={0} drmi_tx={1}' -f [int][bool]($Value -band 0x2000), [int][bool]($Value -band 0x20000))
}

# DSP_CTRL：[3:0] OUT_MODE、bit15 输出转 YUV（POST_DSP_OUT_R2Y）、bit16 pre_dither_down_en、
# bit17 dither_down_en。纯函数。
function Get-WireDspCtrlText([uint32]$Value) {
  return ('out_mode=0x{0:X} r2y={1} pre_dither={2} dither={3}' -f ($Value -band 0xF), [int][bool]($Value -band 0x8000),
    [int][bool]($Value -band 0x10000), [int][bool]($Value -band 0x20000))
}

# 读不到时那一行写 0x811 的状态名（信封 status 优先，其次通道级 NTSTATUS；mock 只有 Win32 错误码，照原样写）。
function Get-WireStatusName($r) {
  if ($r.PSObject.Properties['Status'] -and [uint32]$r.Status -ne 0) { return (Get-NtName $r.Status) }
  if ($r.PSObject.Properties['Nt'] -and [uint32]$r.Nt -ne 0) { return (Get-NtName $r.Nt) }
  if ($r.PSObject.Properties['OpenFailed'] -and $r.OpenFailed) { return 'open failed' }
  if ($r.PSObject.Properties['Error'] -and [int]$r.Error -ne 0) { return ('win32 error {0}' -f $r.Error) }
  return 'unknown'
}

# gpudiag wire：每个口打四行（pkt_en、avi、drm、dsp_ctrl）。某一块读不到只写该行的 unreadable，其余块照打。
# 有读不到的块时退出码 2（与 rphys/vop2 的请求失败同一口径）。
function Invoke-CmdWire([int[]]$Ports) {
  $bad = 0
  foreach ($p in $Ports) {
    if ($p -lt 0 -or $p -gt 1) { throw [Management.Automation.PSArgumentException]::new('wire -Port must be 0 or 1') }
    $vp = $HdmiPortVp[$p]
    $base = $HdmiPortPhys[$p]
    $r = Invoke-Gpu 'READ_PHYS' (New-Struct 'PHYS_READ_IN' @{ Phys = ($base + 0xAA8L); Count = 1 }) 4
    if ($r.Error) {
      Out-Line ('wire port{0} pkt_en unreadable: {1}' -f $p, (Get-WireStatusName $r))
      $bad++
    } else {
      $v = [BitConverter]::ToUInt32($r.Output, 0)
      Out-Line ('wire port{0} vp{1} pkt_en 0x{2:X8} {3}' -f $p, $vp, $v, (Get-WirePktEnText $v))
    }
    $r = Invoke-Gpu 'READ_PHYS' (New-Struct 'PHYS_READ_IN' @{ Phys = ($base + 0xBE0L); Count = 5 }) 20
    if ($r.Error) {
      Out-Line ('wire port{0} avi unreadable: {1}' -f $p, (Get-WireStatusName $r))
      $bad++
    } else {
      $words = @(for ($i = 0; $i -lt 5; $i++) { [BitConverter]::ToUInt32($r.Output, 4 * $i) })
      Out-Line ('wire port{0} avi {1}' -f $p, (Get-WireAviText $words))
    }
    $r = Invoke-Gpu 'READ_PHYS' (New-Struct 'PHYS_READ_IN' @{ Phys = ($base + 0xC60L); Count = 8 }) 32
    if ($r.Error) {
      Out-Line ('wire port{0} drm unreadable: {1}' -f $p, (Get-WireStatusName $r))
      $bad++
    } else {
      $words = @(for ($i = 0; $i -lt 8; $i++) { [BitConverter]::ToUInt32($r.Output, 4 * $i) })
      Out-Line ('wire port{0} drm {1}' -f $p, (Get-WireDrmText $words))
    }
    # DSP_CTRL 在 VOP2 只读窗口（0x811 的第三个窗口），偏移按端口表里的 VP 号算
    $r = Invoke-Gpu 'READ_PHYS' (New-Struct 'PHYS_READ_IN' @{ Phys = ($WireVop2Base + 0x0C00L + 0x100L * $vp); Count = 1 }) 4
    if ($r.Error) {
      Out-Line ('wire port{0} dsp_ctrl unreadable: {1}' -f $p, (Get-WireStatusName $r))
      $bad++
    } else {
      $v = [BitConverter]::ToUInt32($r.Output, 0)
      Out-Line ('wire port{0} dsp_ctrl 0x{1:X8} {2}' -f $p, $v, (Get-WireDspCtrlText $v))
    }
  }
  if ($bad) { Set-Exit 2 }
}

# gpudiag vop2。经 0x811 读 VOP2 主窗前 0x2000 字节，按块解码并打印。显示没起来时 0x811 回
# STATUS_DEVICE_NOT_READY（驱动日志写第一次原因）；命令按请求失败退出码 2，并提示要先起显示。
function Invoke-CmdVop2 {
  $base = 0xFDD90000L
  $wins = @(0x1000, 0x1200, 0x1400, 0x1600, 0x1800, 0x1A00, 0x1C00, 0x1E00)
  # 循环变量叫 $win 不叫 $w：PowerShell 的变量名不分大小写，$w 会遮蔽脚本级的 $W（信封布局的那张表），
  # 于是 Invoke-Gpu → Invoke-Escape 读到的 $W 成了这里的整数（0x1E00），每次报 ARGS_OFFSET 找不到属性。
  $ranges = @(@(0x034, 1), @(0x060, 1), @(0x600, 3), @(0x650, 28), @(0x6E0, 7))
  foreach ($win in $wins) {
    $ranges += ,@($win, 16)                                 # 块内 +0x00～+0x3C：CTRL0/CTRL1、读通道号、尺寸与位置
    if ($win -lt 0x1800) { $ranges += ,@(($win + 0x100), 1) }   # Cluster 的 CLUSTER_CTRL（总线号）
  }
  $v = [Collections.Generic.SortedDictionary[int, uint32]]::new()
  foreach ($rg in $ranges) {
    $r = Invoke-Gpu 'READ_PHYS' (New-Struct 'PHYS_READ_IN' @{ Phys = ($base + $rg[0]); Count = $rg[1] }) ([int](4 * $rg[1]))
    if (-not (Test-IoOk $r ('vop2 read 0x{0:X3}' -f $rg[0]))) {
      Out-Line '  (vop2 reads VOP2 through the display context: start the display with GpuDisplay or Vop2Irq)'
      return
    }
    for ($i = 0; $i -lt $rg[1]; $i++) {
      $v[[int]($rg[0] + 4 * $i)] = [BitConverter]::ToUInt32($r.Output, 4 * $i)
    }
  }
  $d = Get-Vop2Decoded $v
  Out-Line 'vop2: OK'
  Out-Line ('  OVL_CTRL 0x600 = {0}, OVL_LAYER_SEL 0x604 = {1}, OVL_PORT_SEL 0x608 = {2}' -f
    (X8 $v[0x600]), (X8 $v[0x604]), (X8 $v[0x608]))
  for ($vp = 0; $vp -lt 4; $vp++) {
    $txt = if ($null -eq $d.Slots[$vp]) { 'none' } else { '{0}..{1}' -f $d.Slots[$vp][0], $d.Slots[$vp][1] }
    Out-Line ('  port VP{0} mux {1} slots {2}' -f $vp, $d.Mux[$vp], $txt)
  }
  Out-Line ('  owners ' + (($d.Windows | ForEach-Object { '{0}->VP{1}' -f $_.Name, $_.Owner }) -join ' '))
  foreach ($win in $d.Windows) {
    if (-not $win.Enabled -and -not $Raw) { continue }
    Out-Line (Format-Vop2WinLine $win)
  }
  foreach ($bus in @(0, 1)) {
    $on = @($d.Windows | Where-Object { $_.Enabled -and $_.Bus -eq $bus })
    if ($on.Count -eq 0) {
      Out-Line ('  chan bus {0}: none open' -f $bus)
    } else {
      Out-Line ('  chan bus {0}: {1}' -f $bus, (($on | ForEach-Object { '{0} 0x{1:X2}/0x{2:X2}' -f $_.Name, $_.Yrgb, $_.Uv }) -join ', '))
    }
  }
  foreach ($s in $d.Dups) { Out-Line ('  chan DUP {0}' -f $s) }
  if ($d.Mixers.Count -eq 0) {
    Out-Line '  mixers none'
  } else {
    foreach ($m in $d.Mixers) {
      Out-Line ('  mixer {0} (0x{1:X3}) = 0x{2:X8} 0x{3:X8} 0x{4:X8} 0x{5:X8}' -f
        $m.Index, $m.Offset, $m.Values[0], $m.Values[1], $m.Values[2], $m.Values[3])
    }
  }
  $dl = $d.Delays
  Out-Line ('  delay ESMART0..3 {0} (SMART_DLY_NUM 0x6F8 = {1})' -f ($dl.Esmart -join '/'), (X8 $v[0x6F8]))
  Out-Line ('  delay CLUSTER raw 0x6F0 = {0}, 0x6F4 = {1} (per-window byte layout not found)' -f
    (X8 $dl.ClusterRaw[0]), (X8 $dl.ClusterRaw[1]))
  $p = $d.Power
  $clPd = if ($p.ClusterPdOff.Count -eq 0) { 'on' } else { 'off: ' + (($p.ClusterPdOff | ForEach-Object { "CLUSTER$_" }) -join ', ') }
  $clSt = if ($p.ClusterStatusSet.Count -eq 0) { 'up' } else { 'not up: ' + (($p.ClusterStatusSet | ForEach-Object { "CLUSTER$_" }) -join ', ') }
  Out-Line ('  power SYS_PD_CTRL 0x034 = {0}: CLUSTER0..3 {1}; ESMART {2} (bit = 1 means power off)' -f
    (X8 $p.PdCtrl), $clPd, $(if ($p.EsmartPdOff) { 'off' } else { 'on' }))
  Out-Line ('        SYS_STATUS0 0x060 = {0}: CLUSTER0..3 {1}; ESMART {2} (bit = 0 means powered)' -f
    (X8 $p.Status0), $clSt, $(if ($p.EsmartStatusSet) { 'not up' } else { 'up' }))
  if ($Raw) {
    foreach ($k in $v.Keys) { Out-Line ('  0x{0:X4} = {1}' -f $k, (X8 $v[$k])) }
  }
  $script:Data = [pscustomobject]@{ Values = $v; Decoded = $d }
}

function Invoke-CmdWphys {
  $p = ConvertTo-Num (Get-Arg 0 'physical address') 'physical address' 0xFFFFFFFFL
  $val = ConvertTo-Num (Get-Arg 1 'value') 'value' 0xFFFFFFFFL
  if ($p -band 3) { throw [Management.Automation.PSArgumentException]::new('address must be 4-byte aligned') }
  $flags = if ($NoRead) { $K.WRITE_F_NO_READ } else { 0 }
  $r = Invoke-Gpu 'WRITE_PHYS' (New-Struct 'PHYS_WRITE_IN' @{ Phys = $p; Value = $val; Flags = $flags }) $L.REG_WRITE_OUT.Size
  if (-not (Test-IoOk $r 'wphys')) { Out-Line '  (only PMU1 0xFD8D8000..+0x400 and CRU 0xFD7C0000..+0x1000 are open)'; return }
  $o = Read-Struct $r.Output 0 'REG_WRITE_OUT'
  Out-Line 'wphys: OK'
  Out-Line ('  {0} {1}: {2} -> wrote {3} -> {4}' -f (X8 $p), (Get-PhysName $p), (X8 $o.Before), (X8 $val), (X8 $o.After))
  $script:Data = $o
}

# WDDM 驱动下已退役的 KMDF 命令（POWER_ON/OFF、RESET、L2_POWER、FW_* 八个码恒 EOPNOTSUPP，电源/固件生命周期唯一化到
# dxgkrnl 的 StartDevice/SetPowerState）。命令保留：发一次码让驱动亲口回 EOPNOTSUPP（驱动在码表层就拦下，不看参数、不碰硬件），
# 再提示替代做法；退出码 1（没做成）。
function Invoke-Retired([string]$what, [string]$name) {
  $r = Invoke-Gpu $name $null 0
  if ((Test-EscIo $r) -and -not $r.Nt -and -not $r.OpenFailed -and $r.Stage -ne 'envelope') {
    $said = if ($r.Status -eq 0xC00000BBL) { 'the driver answered EOPNOTSUPP as expected' } else { 'the driver answered status {0} (expected EOPNOTSUPP 0xC00000BB)' -f (Format-St1 $r.Status) }
  } else {
    $said = 'the request itself failed (see the log)'
  }
  Out-Line ("{0}: not available on the WDDM driver: power and firmware are owned by dxgkrnl (StartDevice / SetPowerState); {1}" -f $what, $said)
  Out-Line "  use: pnputil /restart-device ACPI\RKCP3005\0   (power cycle + firmware reload by StartDevice), or gpudiag engine stop|start|reset"
  Set-Exit 1
}

function Invoke-CmdPower {
  $sub = (Get-Arg 0 'on|off').ToLower()
  if ($sub -notin 'on', 'off') { throw [Management.Automation.PSArgumentException]::new("power: expected on or off, got '$sub'") }
  if ($script:Transport -eq 'escape') { Invoke-Retired "power $sub" $(if ($sub -eq 'on') { 'POWER_ON' } else { 'POWER_OFF' }); return }
  $flags = 0
  if ($Acpi) { $flags = $flags -bor $K.F_USE_ACPI }
  if ($SkipAcpi) { $flags = $flags -bor $K.F_SKIP_ACPI }
  if ($Force) { if ($sub -ne 'on') { throw [Management.Automation.PSArgumentException]::new('-Force only applies to power on') }; $flags = $flags -bor $K.F_FORCE }
  $name = if ($sub -eq 'on') { 'POWER_ON' } else { 'POWER_OFF' }
  $o = Invoke-Op $name (New-Struct 'POWER_IN' @{ Flags = $flags }) 'POWER_OUT' "power $sub"
  if (-not $o) { return }
  $path = if ($Acpi) { 'USE_ACPI: SSDT methods' } elseif ($SkipAcpi) { 'SKIP_ACPI: no power sequence (manual)' } else { 'driver PMU/CRU sequence' }
  Show-KV 'flags' ("{0} ({1})" -f (X8 $flags), $path)
  # AcpiResult[] 的含义（头文件 POWER_OUT 注释）：上电 [0] CKDV(5) 期望 5、[1] CLKE 期望 0、[2] PWON 期望 0、[3] 失败回退时的 PWOF；
  # 下电 [0] PWOF 期望 0、[1] CLKD 期望 0xD2
  $acpiNames = @(if ($sub -eq 'on') { @('CKDV(5)', 'CLKE', 'PWON', 'PWOF (rollback)') } else { @('PWOF', 'CLKD', '[2]', '[3]') })   # lint：if 赋值产出数组套 @()（两个分支都是非空 4 元素，语义不变）
  for ($i = 0; $i -lt 4; $i++) { if ([uint64]$o.AcpiResult[$i] -ne $K.ACPI_NOT_CALLED) { Show-KV "acpi[$i]" ("{0}  {1}" -f (X16 $o.AcpiResult[$i]), $acpiNames[$i]) } }
  Show-KV 'pmu_repair' ("{0} -> {1}  (bit1 PD_GPU on)" -f (X8 $o.PmuRepairBefore), (X8 $o.PmuRepairAfter))
  Show-KV 'pmu_idle' ("{0} -> {1}  (bit0 GPU bus idle)" -f (X8 $o.PmuIdleBefore), (X8 $o.PmuIdleAfter))
  $okOp = ([uint32]$o.Result.Status -eq 0)
  if ($sub -eq 'on') {
    if ($okOp) {
      Test-Expect 'gpu_id' $o.GpuId 0xA8670005L ("{0}  ({1})" -f (X8 $o.GpuId), (Format-GpuId $o.GpuId))
      Test-Expect 'l2_features' $o.L2Features 0x07120306 (X8 $o.L2Features)
      Test-Expect 'mmu_features' $o.MmuFeatures 0x2830 (X8 $o.MmuFeatures)
      Test-Expect 'as_present' $o.AsPresent 0xFF (X8 $o.AsPresent)
      Test-Expect 'shader' $o.ShaderPresent 0x50005 (X16 $o.ShaderPresent)
      Show-KV 'gpu_status' (X8 $o.GpuStatus); Show-KV 'csf_id' (X8 $o.CsfId)
      Test-Cond 'pd_gpu_after' ([bool]($o.PmuRepairAfter -band 2)) $(if ($o.PmuRepairAfter -band 2) { 'on' } else { 'off' }) 'on'
      Test-Cond 'bus_after' (-not ($o.PmuIdleAfter -band 1)) $(if ($o.PmuIdleAfter -band 1) { 'idle' } else { 'active' }) 'active'
    } else {
      Show-KV 'gpu_id' ("{0}  ({1})" -f (X8 $o.GpuId), (Format-GpuId $o.GpuId))
    }
  } elseif ($okOp) {
    Test-Cond 'pd_gpu_after' (-not ($o.PmuRepairAfter -band 2)) $(if ($o.PmuRepairAfter -band 2) { 'on' } else { 'off' }) 'off'
    Test-Cond 'bus_after' ([bool]($o.PmuIdleAfter -band 1)) $(if ($o.PmuIdleAfter -band 1) { 'idle' } else { 'active' }) 'idle'
  }
  $script:Data = $o
}

function Invoke-CmdReset {
  $type = $K.RESET_SOFT
  if ($Rest.Count -gt 0) {
    switch ($Rest[0].ToLower()) { 'soft' { } 'hard' { $type = $K.RESET_HARD } default { throw [Management.Automation.PSArgumentException]::new("reset: expected soft or hard, got '$($Rest[0])'") } }
  }
  if ($Hard) { $type = $K.RESET_HARD }
  $flags = if ($Irq) { 0 } else { $K.F_POLL }
  $what = if ($type -eq $K.RESET_HARD) { 'reset hard' } else { 'reset soft' }
  if ($script:Transport -eq 'escape') { Invoke-Retired $what 'RESET'; return }     # 手动复位走 engine reset（0xCC0）
  $o = Invoke-Op 'RESET' (New-Struct 'RESET_IN' @{ Type = $type; Flags = $flags; TimeoutMs = $TimeoutMs }) 'RESET_OUT' $what
  if (-not $o) { return }
  Show-KV 'wait' $(if ($Irq) { 'interrupt' } else { 'poll (F_POLL)' })
  Show-KV 'gpu_rawstat' (X8 $o.GpuRawStat); Show-KV 'gpu_status' (X8 $o.GpuStatus)
  if ([uint32]$o.Result.Status -eq 0) {
    Test-Cond 'elapsed' ($o.Result.ElapsedUs -le 100000) ("{0} us" -f $o.Result.ElapsedUs) '<= 100000 us'
    if ($Irq) { Test-Expect 'by_irq' $o.ByIrq 1 "$($o.ByIrq)" -Soft -expText '1' } else { Show-KV 'by_irq' "$($o.ByIrq)" }
  }
  $script:Data = $o
}

function Invoke-CmdL2 {
  $sub = (Get-Arg 0 'on|off').ToLower()
  if ($sub -notin 'on', 'off') { throw [Management.Automation.PSArgumentException]::new("l2: expected on or off, got '$sub'") }
  if ($script:Transport -eq 'escape') { Invoke-Retired "l2 $sub" 'L2_POWER'; return }
  $o = Invoke-Op 'L2_POWER' (New-Struct 'L2_IN' @{ On = [uint32]($sub -eq 'on'); TimeoutMs = $TimeoutMs }) 'L2_OUT' "l2 $sub"
  if (-not $o) { return }
  Show-KV 'l2_present' (X16 $o.L2Present); Show-KV 'l2_ready' (X16 $o.L2Ready)
  Show-KV 'l2_pwrtrans' (X16 $o.L2PwrTrans); Show-KV 'shader_ready' (X16 $o.ShaderReady)
  if ([uint32]$o.Result.Status -eq 0) {
    if ($sub -eq 'on') {
      Test-Cond 'l2_ready' (($o.L2Present -ne 0) -and (($o.L2Ready -band $o.L2Present) -eq $o.L2Present)) (X16 ($o.L2Ready -band $o.L2Present)) 'L2Ready & L2Present = L2Present != 0'
      Test-Expect 'l2_present' $o.L2Present 1 (X16 $o.L2Present) -Soft
    } else {
      Test-Cond 'l2_ready' (($o.L2Ready -band $o.L2Present) -eq 0) (X16 ($o.L2Ready -band $o.L2Present)) 'L2Ready & L2Present = 0'
    }
    Test-Expect 'l2_pwrtrans' $o.L2PwrTrans 0 (X16 $o.L2PwrTrans)
  }
  $script:Data = $o
}

function Invoke-CmdIrqTest {
  $which = if ($Rest.Count -gt 0) { $Rest[0].ToLower() } else { 'all' }
  $list = switch ($which) { 'job' { , 0 } 'mmu' { , 1 } 'gpu' { , 2 } 'all' { 0, 1, 2 } default { throw [Management.Automation.PSArgumentException]::new("irqtest: expected job, mmu, gpu or all, got '$which'") } }
  if ($script:Transport -eq 'escape') { Invoke-IrqTestEsc $list; return }
  $res = @()
  # 循环变量叫 $line 不叫 $w：变量名不分大小写，$w 会遮蔽脚本级的 $W（信封布局表），Invoke-Op → Invoke-Gpu →
  # Invoke-Escape 读到的 $W 成了路号，报 ARGS_OFFSET 找不到属性（Invoke-CmdVop2 的说明）。
  foreach ($line in $list) {
    $o = Invoke-Op 'IRQ_TEST' (New-Struct 'IRQ_TEST_IN' @{ Which = $line; TimeoutMs = $TimeoutMs }) 'IRQ_TEST_OUT' ("irqtest {0}" -f $IrqNames[$line])
    if (-not $o) { return }
    if ([uint32]$o.Result.Status -eq 0) {
      Test-Expect ("{0}_fired" -f $IrqNames[$line]) $o.Fired 1 "$($o.Fired)" -expText '1'
      # 不要求 RawStatAfter 整体 == 0：RAWSTAT 里会留着与本测试无关的位（如 gpu 路的 0x600 = POWER_CHANGED_SINGLE|ALL，
      # 来自此前的 L2 上电；不在任何屏蔽里，不触发中断）。只核对"被测位已被 ISR 清掉"（job bit0，mmu bit16
      # 即 AS0 命令完成，gpu bit17 CLEAN_CACHES_COMPLETED，与驱动 IRQ_TEST 触发的位一致），其余位只 WARN（rawstat_other）。
      # job 与 gpu 路被测位硬核对（FAIL、退出码 3）；mmu 路只 WARN：去位之后到读 RawStatAfter 之间，别的路径写 AS0 的
      # AS_COMMAND 会重新置上 bit16（不在屏蔽里，不触发中断），留 0x00010000 不是故障。
      $raw = [uint64][uint32]$o.RawStatAfter
      $tbit = [uint64]$(switch ($line) { 2 { 0x20000 } 1 { 0x10000 } default { 0x1 } })
      Test-Cond ("{0}_rawstat_after" -f $IrqNames[$line]) (($raw -band $tbit) -eq 0) (X8 $raw) ("tested bit {0} clear" -f (X8 $tbit)) -Soft:($line -eq 1)
      Test-Expect ("{0}_rawstat_other" -f $IrqNames[$line]) ($raw -band (-bnot $tbit)) 0 (X8 ($raw -band (-bnot $tbit))) -Soft
      Show-KV 'latency' ("{0} us" -f $o.LatencyUs)
    } else { Show-KV 'fired' "$($o.Fired)"; Show-KV 'rawstat_after' (X8 $o.RawStatAfter) }
    $res += [pscustomobject]@{ Which = $IrqNames[$line]; Out = $o }
  }
  $script:Data = $res
}

# ---- WDDM 驱动：0xE01 计数块、irqtest、loopback / counters / escctx ----

# u32 计数的增量（回绕按模 2^32）
function Get-U32Delta($a, $b) { return [uint32](([int64]$b - [int64]$a) -band 0xFFFFFFFFL) }
# 命令名 → 码表名（mock 放行与 snapshot 写 ENV 用）
$EscByWhat = @{
  counters = 'DIAG_COUNTERS'; escctx = 'DIAG_COUNTERS'; disp = 'DISP_STATE'; ports = 'DISP_PORTS'
  link = 'DISP_LINK'; hdcp = 'DISP_HDCP'; 'disp-reset' = 'DISP_RESET'; flipreject = 'DISP_FLIP_REJECT'
  loopback = 'LOOPBACK'; 'video units' = 'VIDEO_UNITS'; 'video probe' = 'VIDEO_PROBE'
  'engine info' = 'DEVICE_INFO'
}
function Test-EscapeAvailable([string]$EscName) {
  if ($script:Transport -eq 'escape') { return $true }
  if ($script:Mock -and $EscName -and $script:MockEscCodes -contains $EscName) { return $true }
  return $false
}
# 只对 WDDM 驱动有效的命令：传输不是 Escape 就报错（退出码 2）
# 这些命令只有 WDDM 的 Escape 段有。mock 声明了自己能按 Escape 语义回答的码时也放行（电脑上测结构编解码用）；
# $EscName 是码表里的名字，缺省按命令名反查。
function Test-EscapeOnly([string]$what, [string]$EscName = '') {
  $esc = if ($EscName) { $EscName } elseif ($EscByWhat.ContainsKey($what)) { $EscByWhat[$what] } else { '' }
  if (Test-EscapeAvailable $esc) { return $true }
  Out-Line ("ERROR: {0}: needs the WDDM driver (Escape 0xE00/0xE01/0xE03/0xE04/0xE05 do not exist on the KMDF driver); transport: {1}" -f $what, (Get-TransportText))
  Set-Exit 2
  return $false
}
# 0xE01 读一次计数块（渲染级：Send-Escape 按码表属性建 D3DKMT 设备带 hDevice；KMDF 计数风格：入 0、出 1048（ABI 3）= 写出字节数）
function Get-Counters([string]$what) {
  $r = Invoke-Gpu 'DIAG_COUNTERS' $null $L.DIAG_COUNTERS.Size
  if (-not (Test-IoOk $r $what)) { return $null }
  if ($r.Returned -lt $L.DIAG_COUNTERS.Size) {
    Out-Line ("ERROR: {0}: the driver wrote {1} bytes (out args_size), rkgpu_diag_counters is {2}" -f $what, $r.Returned, $L.DIAG_COUNTERS.Size)
    Set-Exit 2; return $null
  }
  $c = Read-Struct $r.Output 0 'DIAG_COUNTERS'
  if ($c.magic -ne $W.DIAG_MAGIC -or $c.abi -ne $W.ABI -or $c.size -ne $L.DIAG_COUNTERS.Size) {
    Out-Line ("ERROR: {0}: counter block magic {1} abi {2} size {3}, want {4} / {5} / {6}" -f $what, (X8 $c.magic), $c.abi, $c.size, (X8 $W.DIAG_MAGIC), $W.ABI, $L.DIAG_COUNTERS.Size)
    Set-Exit 2; return $null
  }
  $tid = if ($r.PSObject.Properties['Tid']) { $r.Tid } else { [uint32]0 }
  $c | Add-Member -NotePropertyName CallerTid -NotePropertyValue $tid      # 调 D3DKMTEscape 的 OS 线程（escctx 对照）
  return $c
}

# WDDM 的 irqtest：IRQ_TEST 不因引擎在运行而拒绝；每路 = 前后各读一次 0xE01，判据 = 该路 isr_claimed
# 增量 >= 1（不屏蔽其它路）。引擎在跑时 job 路本来就有固件中断，所以还要操作本身成功（Result.Status = 0）才算这一路通。
# 再加 LatencyUs <= 50 ms 为必要条件（单入口 ISR 每次读三个 INT_STAT 分别认领，别路中断可能顺带认领本路 STAT）。
# NotOurs 是适配器级计数（线中断 MessageNumber 恒 0，全记下标 0），不按路判：取第一次 before 与最后一次 after
#   的下标 0 之差，在各路之后单独报一行（增量 > 4 记 WARN，-Soft，不影响退出码）；与 kmtprobe irqtest 同口径。
# IRQ_TEST 是管理级 + Level 2：Send-Escape 带 hDevice + HardwareAccess；-TimeoutMs 0 = 驱动上限 500 ms。
$IrqMaxLatencyUs = 50000      # 阈值（上板后按实测再调）
$IrqNotOursWarn = 4           # 观察阈值（工具自定）
function Invoke-IrqTestEsc($list) {
  $res = @()
  $notFirst = $null; $notLast = $null
  try {
    # 循环变量不能叫 $w：会遮蔽脚本级的 $W，原因见 Invoke-CmdIrqTest 的说明
    foreach ($line in $list) {
      $n = $IrqNames[$line]
      $c0 = Get-Counters ("irqtest {0}: counters before" -f $n)
      if (-not $c0) { return }
      if ($null -eq $notFirst) { $notFirst = $c0.isr_not_ours[0] }
      $o = Invoke-Op 'IRQ_TEST' (New-Struct 'IRQ_TEST_IN' @{ Which = $line; TimeoutMs = $TimeoutMs }) 'IRQ_TEST_OUT' ("irqtest {0}" -f $n)
      if (-not $o) { return }
      Start-Sleep -Milliseconds 100                                     # 给 DPC 一点时间落计数
      $c1 = Get-Counters ("irqtest {0}: counters after" -f $n)
      if (-not $c1) { return }
      $notLast = $c1.isr_not_ours[0]
      $dClaim = Get-U32Delta $c0.isr_claimed[$line] $c1.isr_claimed[$line]
      if ([uint32]$o.Result.Status -eq 0) {
        Test-Cond ("{0}_isr_claimed_delta" -f $n) ($dClaim -ge 1) "$dClaim" '>= 1 (isr_claimed delta of this line)'
        Test-Cond ("{0}_latency" -f $n) ([uint64]$o.LatencyUs -le $IrqMaxLatencyUs) ("{0} us" -f $o.LatencyUs) ("<= $IrqMaxLatencyUs us")
        if ([uint64]$o.LatencyUs -gt $IrqMaxLatencyUs) {
          Out-Line "  hint: latency over 50 ms: possibly claimed on the back of another line's interrupt"
        }
        Test-Expect ("{0}_fired" -f $n) $o.Fired 1 "$($o.Fired)" -expText '1' -Soft
        Show-KV 'rawstat_after' (X8 $o.RawStatAfter)
      } else {
        Show-KV 'isr_claimed_delta' "$dClaim"; Show-KV 'fired' "$($o.Fired)"; Show-KV 'rawstat_after' (X8 $o.RawStatAfter)
        if ([int]$o.Result.Step -eq $K.STEP_STATE) {
          Out-Line '  hint: refused by hw.c GpuOpIrqTest (HwState gate, or on any of the three lines HwGate held by a single-engine reset); the kernel log has the reason line'
        }
      }
      $res += [pscustomobject]@{ Which = $n; Out = $o; IsrClaimedDelta = $dClaim }
    }
  } finally {
    # 适配器级 NotOurs（下标 0），各路之外只报一次；中途退出时按已读到的区间报
    if ($null -ne $notFirst -and $null -ne $notLast) {
      $dNot = Get-U32Delta $notFirst $notLast
      Test-Cond 'adapter_not_ours_delta' ($dNot -le $IrqNotOursWarn) "$dNot" ("<= $IrqNotOursWarn (adapter-level, index 0; WARN only)") -Soft
    }
    $script:Data = $res
  }
}

# 0xE00 回环（kmtprobe loopback 的 PowerShell 版；公开级：与 0xE03 一样不带 hDevice）。每档 n = 载荷字节数；n 恰为 1 MiB 时按 1 MiB 信封
# 上限收成 1048540（36 B 头 + 载荷 = 1 MiB）。KMDF INPLACE 风格：args_size = 4 入出不变，载荷原样回。
function Invoke-CmdLoopback {
  if (-not (Test-EscapeOnly 'loopback')) { return }
  if ($Rest.Count -eq 0) { throw [Management.Automation.PSArgumentException]::new('loopback: give at least one size, e.g. loopback 4096 65536 262144 1048576') }
  $maxPayload = $W.MAX_SIZE - $W.LOOPBACK_DATA_OFFSET
  $res = @()
  foreach ($a in $Rest) {
    $n = ConvertTo-Num $a 'size' $W.MAX_SIZE
    if ($n -lt 1) { throw [Management.Automation.PSArgumentException]::new('loopback: size must be >= 1') }
    $payload = [int][Math]::Min([uint64]$n, [uint64]$maxPayload)
    $total = ($W.LOOPBACK_DATA_OFFSET + $payload + 7) -band -8
    $buf = [byte[]]::new($total)
    $pat = [byte[]]::new($payload); [Random]::new().NextBytes($pat)
    [Array]::Copy([BitConverter]::GetBytes([uint32]$payload), 0, $buf, $W.ARGS_OFFSET, 4)
    [Array]::Copy($pat, 0, $buf, $W.LOOPBACK_DATA_OFFSET, $payload)
    $what = "loopback $n"
    Write-DiagLog ('> LOOPBACK esc 0xE00 payload[{0}] total[{1}]' -f $payload, $total)
    $r = Send-Escape 'LOOPBACK' $buf 4
    Write-DiagLog (Format-EscResp $r 64)
    $script:Calls.Add([pscustomobject]@{ Ioctl = 'LOOPBACK'; Code = 0xE00; InLen = $total; Error = $r.Error; OpenFailed = $r.OpenFailed; Returned = $total; ElapsedUs = $r.ElapsedUs })
    if (-not (Test-IoOk $r $what)) { $res += [pscustomobject]@{ Size = $n; Ok = $false }; continue }
    $echo = [BitConverter]::ToUInt32($buf, $W.ARGS_OFFSET)
    $back = [byte[]]::new($payload); [Array]::Copy($buf, $W.LOOPBACK_DATA_OFFSET, $back, 0, $payload)
    $same = ($r.ArgsOut -eq 4) -and ($echo -eq $payload) -and
      ([Convert]::ToBase64String([Security.Cryptography.SHA256]::HashData($back)) -eq [Convert]::ToBase64String([Security.Cryptography.SHA256]::HashData($pat)))
    $clamp = if ($payload -ne $n) { " (payload clamped to ${payload}: 1 MiB envelope)" } else { '' }
    Test-Cond ("loopback_{0}" -f $n) $same ("payload {0}, total {1}, args_out {2}, echoed size {3}, {4:N1} us{5}" -f $payload, $total, $r.ArgsOut, $echo, $r.ElapsedUs, $clamp) 'byte-exact echo, args_size 4'
    $res += [pscustomobject]@{ Size = $n; Payload = $payload; Total = $total; Ok = $same; ElapsedUs = $r.ElapsedUs }
  }
  if ($script:ExitCode -eq 0) { Out-Line ('loopback: OK  {0} size(s)' -f $res.Count) }
  $script:Data = $res
}

# 0xE01 尾部的执行上下文：DxgkDdiEscape 的进程/线程 ID 与本进程比、IRQL（期望 0）、调用形态位
function Show-EscCtx($c) {
  $samePid = ([uint64]$c.esc_process_id -eq [uint64]$PID)
  $sameTid = ([uint64]$c.esc_thread_id -eq [uint64]$c.CallerTid)
  Show-KV 'esc_process' ("{0} (gpudiag pid {1}; same process {2})" -f $c.esc_process_id, $PID, [int]$samePid)
  Show-KV 'esc_thread' ("{0} (calling thread {1}; same thread {2})" -f $c.esc_thread_id, $c.CallerTid, [int]$sameTid)
  Show-KV 'esc_flags' ("{0} ({1})" -f (X8 $c.esc_flags), (Format-Flags $c.esc_flags $EscCtxFlagNames))
}
function Invoke-CmdEscCtx {
  if (-not (Test-EscapeOnly 'escctx')) { return }
  $c = Get-Counters 'escctx'
  if (-not $c) { return }
  Out-Line 'escctx: OK'
  Show-EscCtx $c
  Test-Expect 'esc_irql' $c.esc_irql 0 "$($c.esc_irql)" -expText '0 (PASSIVE_LEVEL; DxgkDdiEscape is documented PASSIVE)'
  Test-Cond 'esc_hdevice' ([bool]($c.esc_flags -band 2)) $(if ($c.esc_flags -band 2) { 'seen' } else { 'missing' }) 'the driver sees our hDevice'
  $elev = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  $adminBit = [bool]($c.esc_flags -band 0x10)
  Test-Cond 'esc_admin_bit' ($adminBit -eq $elev) ("admin bit {0}, this process elevated {1}" -f [int]$adminBit, [int]$elev) 'equal (CreateDevice caches the administrator bit)' -Soft
  Out-Line '  note: this records the Escape context; same process = 0 is a finding, not a failure'
  $script:Data = $c
}

# 0xE03 出参末尾追加的桌面窗口状态（驱动侧结构见 dispout_diagout.h 的 RKG_DISP_DESK_STATE，96 字节）。
# 位置在 MPO 那一块（200 + 240）之后；驱动只在调用方的缓冲容得下整块时才写这一块，所以出参短于 504 字节时整段
# 不打（旧驱动）。每个数字都是结构里的字节偏移，与头文件逐字段相同：
#   [0] Size、[4] Version、[8] DeskCluster、[12] Port0Win、[16] Port1Win、[20] FwdTries、[24] FwdOk、
#   [28] BackTries、[32] BackOk、[36] LastDir（0xFF = 没换过）、[40] LastResult、[48..96) 原因名 48 字节。
function Get-DispDeskText([byte[]]$o) {
  $base = 440
  $size = 96
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  $u32 = { param([int]$off) [BitConverter]::ToUInt32($o, $base + $off) }
  # 名字按 RKG_DISP_WIN_* 的编号取下标（0,1,2,3,6,7,8,9；编号 4、5 没有窗口，占位 $null）。
  $winNames = @('CLUSTER0', 'CLUSTER1', 'ESMART0', 'ESMART1', $null, $null, 'CLUSTER2', 'CLUSTER3', 'ESMART2', 'ESMART3')
  # 记录到 MST 偏移的换算（RkgDispCalcDeskMstOff 的桌面窗口那几格）；不是桌面窗口的编号不换算，照名字打。
  $mst = @{ 1 = 0x1210; 6 = 0x1410; 2 = 0x1814; 8 = 0x1C14 }
  $why = [Text.Encoding]::ASCII.GetString($o, $base + 48, 48).TrimEnd([char]0)
  $lastDir = [uint32](& $u32 36)
  if ($lastDir -eq 0xFF) {
    $lastTxt = 'no switch yet'
  } else {
    $dirTxt = if ($lastDir -eq 0) { '->cluster2' } else { '->esmart2' }
    $lastTxt = ('last {0}: {1}' -f $dirTxt, $(if ($why) { $why } else { 'name not recorded' }))
  }
  $d0 = [uint32](& $u32 12); $d1 = [uint32](& $u32 16)
  $d0Txt = if ($d0 -lt $winNames.Count -and $mst.ContainsKey([int]$d0)) { '{0} (mst 0x{1:x4})' -f $winNames[$d0], $mst[[int]$d0] } else {
    if ($d0 -lt $winNames.Count) { '{0} (mst not a desktop window)' -f $winNames[$d0] } else { 'none' } }
  $d1Txt = if ($d1 -lt $winNames.Count -and $mst.ContainsKey([int]$d1)) { '{0} (mst 0x{1:x4})' -f $winNames[$d1], $mst[[int]$d1] } else {
    if ($d1 -lt $winNames.Count) { '{0} (mst not a desktop window)' -f $winNames[$d1] } else { 'none' } }
  $lines = @()
  # 拼接要先于 -f：PowerShell 里 -f 的优先级比 + 高，不加这层括号只有后半段会被格式化（单测 242 抓过）。
  $lines += (('desk: size {0} version {1}, DeskCluster {2}; port0 desktop {3}, port1 desktop {4}; ->cluster2 tries {5} ok {6}, ' +
    '->esmart2 tries {7} ok {8}; {9}') -f [uint32](& $u32 0), [uint32](& $u32 4), [uint32](& $u32 8), $d0Txt, $d1Txt,
    [uint32](& $u32 20), [uint32](& $u32 24), [uint32](& $u32 28), [uint32](& $u32 32), $lastTxt)
  return $lines
}

# 0xE03 出参末尾追加的两个多平面 DDI 的计数（驱动侧结构见 dispout_diagout.h 的 RKG_DISP_MPO_DDI_STATE，
# 104 字节）。位置在桌面窗口那一块（200 + 240 + 96）之后；驱动只在缓冲容得下整块时才写，出参短于 640 字节时
# 整段不打（旧驱动）。每个数字都是结构里的字节偏移，与头文件逐字段相同：
#   [0] Size、[4] Version、[8] 每源核对调用、[16] 每源放行、[24] 每源拒绝、[32] 平面数 0 的调用、[36] 没有合法源的调用、
#   [40] 每源能力查询、[48] 源号越界的能力查询、[56..104) 每源最近一次报的六个字段（每源 24 字节）。
function Get-DispMpoDdiText([byte[]]$o) {
  $base = 536
  $size = 104
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  $u32 = { param([int]$off) [BitConverter]::ToUInt32($o, $base + $off) }
  # 倍率按 float 位型存：照原样打位型，再按 float 读出来打三位小数（读法与驱动日志的 x/1000 一致）
  $fl = { param([int]$off) [BitConverter]::ToSingle($o, $base + $off).ToString('0.000', [Globalization.CultureInfo]::InvariantCulture) }
  $lines = @()
  $lines += (('mpo check: size {0} version {1}; source 0 calls {2} pass {3} reject {4}, source 1 calls {5} pass {6} ' +
    'reject {7}; plane off {8}, no source {9}') -f [uint32](& $u32 0), [uint32](& $u32 4), [uint32](& $u32 8),
    [uint32](& $u32 16), [uint32](& $u32 24), [uint32](& $u32 12), [uint32](& $u32 20), [uint32](& $u32 28),
    [uint32](& $u32 32), [uint32](& $u32 36))
  $capsTxt = @()
  for ($s = 0; $s -lt 2; $s++) {
    $b = 56 + 24 * $s
    $capsTxt += ('source {0} calls {1}, last MaxPlanes {2} MaxRGBPlanes {3} MaxYUVPlanes {4} OverlayCaps 0x{5:x8} ' +
      'MaxStretchFactor {6} (0x{7:x8}) MaxShrinkFactor {8} (0x{9:x8})') -f $s, [uint32](& $u32 (40 + 4 * $s)),
      [uint32](& $u32 $b), [uint32](& $u32 ($b + 4)), [uint32](& $u32 ($b + 8)), [uint32](& $u32 ($b + 12)),
      (& $fl ($b + 16)), [uint32](& $u32 ($b + 16)), (& $fl ($b + 20)), [uint32](& $u32 ($b + 20))
  }
  $lines += ('mpo caps: {0}; {1}; bad source {2}' -f $capsTxt[0], $capsTxt[1], [uint32](& $u32 48))
  return $lines
}

# 同一块第 2 版末尾的每源最近一次完成上报（驱动侧结构见 dispout_diagout.h 的 RKG_DISP_MPO_VSYNC_REC，每源
# 120 字节；整块从 104 字节变成 352 字节）。块首的 Size 小于 352（第 1 版驱动）或出参短于 888 字节时整段不打。
# 偏移从这一块的首字节算：[104] Now（驱动填这一块的时刻）、[112 + 120 × 源] 每源一份：[0] RepId[3] 最近一张通知里
# 层 0～2 的编号（0 = 不在通知里）、[24] DoneId[3] 各层报出过的最近一个非 0 编号、[48] AccId[3] 各层第 3 版翻页收下的
# 最新编号、[72] AccT[3] 它收下的时刻、[96] RepT 最近一张通知的时刻、[104] ChangeT 通知里的编号上一次变的时刻、
# [112] RepKind（3 = CRTC_VSYNC、10 = CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2、0 = 还没报过）、[116] WaitLines。
# 时刻是 100 ns 单位，与内核日志行首同一个钟：按日志的写法打秒，再按 Now 算"多久以前"。
function Get-DispMpoVsyncText([byte[]]$o) {
  $base = 536
  $size = 352
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  $u32 = { param([int]$off) [BitConverter]::ToUInt32($o, $base + $off) }
  $u64 = { param([int]$off) [BitConverter]::ToUInt64($o, $base + $off) }
  if ([uint32](& $u32 0) -lt $size) { return $null }
  $now = [uint64](& $u64 104)
  $when = { param([uint64]$t)
    if ($t -eq 0) { return 'never' }
    $sec = '{0}.{1:D6} s' -f [uint64][Math]::Floor($t / 1e7), [uint64][Math]::Floor(($t % 10000000) / 10)
    if ($now -ge $t) { return ('{0} ({1} ms ago)' -f $sec, [uint64][Math]::Floor(($now - $t) / 1e4)) }
    return $sec
  }
  $kindNames = @{ 0 = 'none yet'; 3 = 'CRTC_VSYNC'; 10 = 'CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2' }
  $lines = @()
  for ($s = 0; $s -lt 2; $s++) {
    $b = 112 + 120 * $s
    $kind = [uint32](& $u32 ($b + 112))
    $kindTxt = if ($kindNames.ContainsKey([int]$kind)) { $kindNames[[int]$kind] } else { "type $kind" }
    $hand = @()
    # 层号的循环变量不叫 $l：变量名不分大小写，会遮蔽脚本级的结构布局表 $L（见 Invoke-CmdDisp 的说明）
    for ($ly = 0; $ly -lt 3; $ly++) {
      $acc = [uint64](& $u64 ($b + 48 + 8 * $ly))
      if ($acc -eq 0) { continue }
      $done = [uint64](& $u64 ($b + 24 + 8 * $ly))
      $state = if ($acc -eq $done) { 'reported' } else { "NOT REPORTED (last reported $done)" }
      $hand += ('layer {0} {1} at {2}, {3}' -f $ly, $acc, (& $when ([uint64](& $u64 ($b + 72 + 8 * $ly)))), $state)
    }
    $handTxt = if ($hand.Count) { $hand -join '; ' } else { 'none' }
    $lines += (('mpo vsync source {0}: last report {1} at {2}: layer 0 {3}, layer 1 {4}, layer 2 {5}; ids changed at {6}; ' +
      'handed over: {7}; wait lines {8}') -f $s, $kindTxt, (& $when ([uint64](& $u64 ($b + 96)))),
      [uint64](& $u64 $b), [uint64](& $u64 ($b + 8)), [uint64](& $u64 ($b + 16)), (& $when ([uint64](& $u64 ($b + 104)))),
      $handTxt, [uint32](& $u32 ($b + 116)))
  }
  return $lines
}

# 0xE03 出参末尾追加的线路状态（驱动侧结构见 dispout_state.h 的 RKG_DISP_WIRE_STATE，64 字节）。
# 位置在 mpo DDI 那一块（200 + 240 + 96 + 352 = 888 字节）之后；驱动只在缓冲容得下整块时才写，出参短于 952 字节
# 时整段不打（没有这一块的旧驱动）。每个数字都是结构里的字节偏移，与头文件逐字段相同：
#   [0] Size、[4] Version、[8] SetTimings、[12] FirstPortModeset、[16 + 24*p + 0] Valid、+4 Encoding、+8 Bits、
#   +12 ColorSpace（0xFFFFFFFF = SetTimings 0 或目标记录无效）、+16 ContentType（0xFF = 没有收到过请求）、
#   +20 ContentItc（UInt16，0 或 1）、+22 ContentCn（UInt16，CN 字节 0x00/0x10/0x20/0x30）。
function Get-DispWireText([byte[]]$o) {
  $base = 888
  $size = 64
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  $u32 = { param([int]$off) [BitConverter]::ToUInt32($o, $base + $off) }
  $u16 = { param([int]$off) [BitConverter]::ToUInt16($o, $base + $off) }
  if ([uint32](& $u32 0) -lt $size) { return $null }
  $encNames = @('rgb', 'yuv422', 'yuv444', 'yuv420')
  # 内容类型编号见 dispout_hdmiqp.h 的 RKG_DISP_CONTENT_*，与 AVI 的 CN 取值同值。
  $contentNames = @('graphics', 'photo', 'cinema', 'game')
  $lines = @()
  $lines += (('wire: size {0} version {1}, SetTimings {2}, FirstPortModeset {3}') -f
    [uint32](& $u32 0), [uint32](& $u32 4), [uint32](& $u32 8), [uint32](& $u32 12))
  for ($p = 0; $p -lt 2; $p++) {
    $b = 16 + 24 * $p
    $valid = [uint32](& $u32 ($b + 0))
    $enc = [uint32](& $u32 ($b + 4))
    $bits = [uint32](& $u32 ($b + 8))
    $cs = [uint32](& $u32 ($b + 12))
    $ct = [uint32](& $u32 ($b + 16))
    $itc = [uint16](& $u16 ($b + 20))
    $cnb = [uint16](& $u16 ($b + 22))
    $cn = $cnb -shr 4
    $encTxt = if ($valid -ne 0 -and $enc -lt $encNames.Count) { '{0} {1}-bit' -f $encNames[$enc], $bits } else {
      if ($valid -ne 0) { 'encoding {0}, {1}-bit' -f $enc, $bits } else { 'not written by the driver' } }
    $csTxt = if ($cs -eq 0xFFFFFFFFu) { 'not set (SetTimings 0 or no accepted path)' } else {
      switch ($cs) { 0 { '0 (g22_p709)' } 12 { '12 (g2084_p2020)' } default { "$cs (unknown)" } } }
    # 打最后一次真正写进 AVI 的值；请求与生效不一致时说明还没写成。
    $writtenTxt = if ($itc -ne 0 -and $cn -lt $contentNames.Count) {
      '{0} (itc 1 cn {1}, cn byte 0x{2:x2})' -f $contentNames[$cn], $cn, $cnb
    } else {
      'no it content (itc 0, cn byte 0x{0:x2})' -f $cnb
    }
    $ctTxt = if ($ct -eq 0xFF) {
      'not set, ' + $writtenTxt
    } elseif ($ct -lt $contentNames.Count) {
      if ($itc -ne 0 -and $cn -eq $ct) { $writtenTxt } else {
        '{0}, requested {1} not written yet' -f $writtenTxt, $contentNames[$ct] }
    } else {
      'unknown requested type {0}, {1}' -f $ct, $writtenTxt
    }
    $lines += (('wire port{0}: {1}, cs {2}, content {3}') -f $p, $encTxt, $csTxt, $ctTxt)
  }
  return $lines
}

# 0xE03 出参末尾的 Present 计数（驱动侧结构见 dispout_diagout.h 的 RKG_DISP_PRESENT_STATE，48 字节，出参偏移 952）：
#   [0] Size、[4] Version、[8] Calls（u64）、[16] Reject（u64）、[24..39] Kinds[4]（flip/blt/fill/other）。
# 驱动没写这一块（出参短于 1000 字节）时回 $null。第 1 版驱动的 Present 计数不在这里，见 Get-DispPresentV1Text。
function Get-DispPresentText([byte[]]$o) {
  $base = 952
  $size = 48
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  if ([BitConverter]::ToUInt32($o, $base) -lt $size) { return $null }
  $k = @(0, 1, 2, 3 | ForEach-Object { [BitConverter]::ToUInt32($o, $base + 24 + 4 * $_) })
  return @(("calls {0} (flip {1}, blt {2}, fill {3}, other {4}), reject {5}" -f [BitConverter]::ToUInt64($o, $base + 8),
    $k[0], $k[1], $k[2], $k[3], [BitConverter]::ToUInt64($o, $base + 16)))
}

# 第 1 版 rkgpu_disp_state 的 Present 计数在 Reserved[8]（出参偏移 168）：[0] Calls（u64）、[8..23] Kinds[4]
# （flip/blt/fill/other）、[24] Reject（u64）。打印格式与 Get-DispPresentText 相同。
function Get-DispPresentV1Text([byte[]]$o) {
  $base = 168
  $k = @(0, 1, 2, 3 | ForEach-Object { [BitConverter]::ToUInt32($o, $base + 8 + 4 * $_) })
  return @(("calls {0} (flip {1}, blt {2}, fill {3}, other {4}), reject {5}" -f [BitConverter]::ToUInt64($o, $base),
    $k[0], $k[1], $k[2], $k[3], [BitConverter]::ToUInt64($o, $base + 24)))
}

# 0xE03 出参末尾的多平面翻页计数（RKG_DISP_MPO_COUNT_STATE，32 字节，出参偏移 1000）：
#   [0] Size、[4] Version、[8] V1Count、[12] V1Off、[16] V1Reject、[20] V3Count、[24] V3Off、[28] V3Reject。
# count 是收下的调用、off 是关平面（没写地址）的调用、reject 是回 STATUS_INVALID_PARAMETER 的调用；两个 reject
# 之和就是 "mpo:" 行的 rejects。驱动没写这一块（出参短于 1032 字节）时回 $null。
function Get-DispMpoCountText([byte[]]$o) {
  $base = 1000
  $size = 32
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  if ([BitConverter]::ToUInt32($o, $base) -lt $size) { return $null }
  $v = @(0..5 | ForEach-Object { [BitConverter]::ToUInt32($o, $base + 8 + 4 * $_) })
  return @(("v1 count {0} / off {1} / reject {2}; v3 count {3} / off {4} / reject {5}" -f $v[0], $v[1], $v[2], $v[3], $v[4], $v[5]))
}

# 0xE03 出参末尾的 Gamma 查找表状态（RKG_DISP_GAMMA_DIAG，64 字节，出参偏移 1032）：
#   [0] Size、[4] Version、[8] Valid（有显示上下文）、[12] RegsValid（本次读了 VOP2 寄存器）、[16] RegsSkipped、
#   [20] LutPortSel、[24 + 20*p] Last、+4 On、+8 Count、+12 LutEn（DSP_CTRL bit28）、+16 GammaUpdate（bit22）。
# 结果码与 dispout_regs.h 的 RKG_DISP_GAMMA_* 同号。驱动没写这一块（出参短于 1096 字节）时回 $null。
function Get-DispGammaBlock([byte[]]$o) {
  $base = 1032
  $size = 64
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  $u32 = { param([int]$off) [BitConverter]::ToUInt32($o, $base + $off) }
  if ([uint32](& $u32 0) -lt $size) { return $null }
  $ports = @(0, 1 | ForEach-Object {
    $b = 24 + 20 * $_
    [pscustomobject]@{ Last = [uint32](& $u32 $b); On = [uint32](& $u32 ($b + 4)); Count = [uint32](& $u32 ($b + 8))
      LutEn = [uint32](& $u32 ($b + 12)); GammaUpdate = [uint32](& $u32 ($b + 16)) } })
  return [pscustomobject]@{ Size = [uint32](& $u32 0); Version = [uint32](& $u32 4); Valid = [uint32](& $u32 8)
    RegsValid = [uint32](& $u32 12); RegsSkipped = [uint32](& $u32 16); LutPortSel = [uint32](& $u32 20); Port = $ports }
}

# Gamma 块的一行文字（不含 deep 部分）。RegsValid 为 0（适配器不在 D0）时寄存器字段打 unread。
function Get-DispGammaText($g) {
  $gammaNames = @('installed', 'port number out of range', 'port not in the port mask',
    'port is in standby (clone mode)', 'null argument', 'table off', 'GammaLut is 0',
    'gamma LUT window not mapped', 'entry count is not 1024', 'CFG_DONE did not self clear',
    'DSP_CTRL readback changed other bits')
  $text = @()
  for ($i = 0; $i -lt 2; $i++) {
    $p = $g.Port[$i]
    $why = if ($p.Last -lt $gammaNames.Count) { $gammaNames[$p.Last] } else { "result $($p.Last)" }
    $ctrl = if ($g.RegsValid -ne 0) { 'dsp_ctrl bit28 {0}, bit22 {1}' -f $p.LutEn, $p.GammaUpdate } else { 'dsp_ctrl unread' }
    $text += ("port{0} {1}, table {2}, installs {3}, last {4} ({5})" -f $i, $ctrl, $(if ($p.On) { 'on' } else { 'off' }),
      $p.Count, $p.Last, $why)
  }
  $sel = if ($g.RegsValid -ne 0) { "$($g.LutPortSel)" } else {
    'unread (adapter not in D0, {0} quer(ies) skipped)' -f $g.RegsSkipped }
  return ("LUT_PORT_SEL [13:12] {0}; {1}; {2}" -f $sel, $text[0], $text[1])
}

# 0xE03 出参末尾的 VOP2 系统中断块（RKG_DISP_IRQ_STATE，24 字节，出参偏移 1096）：
#   [0] Size、[4] Version、[8] BusErr[2]（SYS0、SYS1 的 BUS_ERRPR 次数，每次设备启动以来）、
#   [16] BusErrStatus[2]（最近一次读到的非 0 INT_STATUS，0 = 没有过）。
# 驱动没写这一块（出参短于 1120 字节）时回 $null。
function Get-DispIrqText([byte[]]$o) {
  $base = 1096
  $size = 24
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  if ([BitConverter]::ToUInt32($o, $base) -lt $size) { return $null }
  $parts = foreach ($n in 0, 1) {
    $cnt = [BitConverter]::ToUInt32($o, $base + 8 + 4 * $n)
    $st = [BitConverter]::ToUInt32($o, $base + 16 + 4 * $n)
    'sys{0} {1} (last status {2})' -f $n, $cnt, $(if ($st -eq 0) { 'none' } else { X8 $st })
  }
  return @(('bus errors since the device started: {0}, {1}' -f $parts[0], $parts[1]))
}

# 0xE03 出参末尾的目标 2（DP）状态块（RKG_DISP_DP_STATE，156 字节，出参偏移 1120）：
#   [0] Size、[4] Version、[8] Valid、[12] DpPort、[16] Mapped、[20] Bound、[24] Binds、
#   [28..56] 最近一次连接器状态快照（Available、DpConfigured、PinAssignment、DpLanes、HpdHigh、HpdSeq、IrqHpdSeq、
#   PhyFailed）、[60..92] DP0 控制器（Powered、DpcdRevision、MaxRate、MaxLanes、Rate、Lanes、Trained、StreamOn、
#   EdidLen）、[96..108] Tgt[2] 的连接态与当前时序（宽、高、像素时钟 kHz）、[112..132] 计数、
#   [136..140] 最近一次失败的阶段号与读数、[144..152] 最近一次 AUX 失败的地址、AUX_STATUS 与结果码。
# 0xFFFFFFFF 的字段是驱动读不到的：连接器快照的八项在没有显示上下文、或热插拔线程还没有取过一次连接器快照时打 unread；
# 接上、断开两个计数只在没有显示上下文时打 unread，有上下文时按实际值打（没有处置过就是 0）。
# 驱动没写这一块（出参短于 1276 字节）时回 $null，调用方整段不打。
function Get-DispDpText([byte[]]$o) {
  $base = 1120
  $size = 156
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  $u32 = { param([int]$off) [uint32][BitConverter]::ToUInt32($o, $base + $off) }
  if ([uint32](& $u32 0) -lt $size) { return $null }
  $unread = 0xFFFFFFFFL
  $val = { param([int]$off)
    $v = [uint32](& $u32 $off)
    if ($v -eq $unread) { return 'unread' }
    return "$v" }
  # 引脚分配的数值与 DP 交替模式的字母顺序相同：3 = C（4 通道）、4 = D（2 通道加 USB3）、5 = E（4 通道）。
  $pin = [uint32](& $u32 36)
  $pinTxt = switch ($pin) {
    0 { 'none' }
    3 { 'C' }
    4 { 'D' }
    5 { 'E' }
    default { if ($pin -eq $unread) { 'unread' } else { "$pin" } }
  }
  $rev = [uint32](& $u32 64)
  $revTxt = if ($rev -eq 0) { 'unread' } else { '0x{0:x2}' -f $rev }
  $lines = @()
  $lines += (('dp: size {0} version {1}, valid {2}, switch {3}, mapped {4}, bound {5} (binds {6}); connector available {7}, ' +
    'configured {8}, pin {9}, lanes {10}, hpd {11} (seq {12}, irq {13}), phy failed {14}') -f
    [uint32](& $u32 0), [uint32](& $u32 4), [uint32](& $u32 8), [uint32](& $u32 12), [uint32](& $u32 16),
    [uint32](& $u32 20), [uint32](& $u32 24), (& $val 28), (& $val 32), $pinTxt, (& $val 40), (& $val 44),
    (& $val 48), (& $val 52), (& $val 56))
  $lines += (('dp link: powered {0}, dpcd rev {1}, max {2} x {3} khz, link {4} x {5} khz, trained {6}, stream {7}, ' +
    'edid {8} bytes, target 2 connected {9}, mode {10}x{11} at {12} khz') -f
    [uint32](& $u32 60), $revTxt, [uint32](& $u32 68), [uint32](& $u32 72), [uint32](& $u32 76), [uint32](& $u32 80),
    [uint32](& $u32 84), [uint32](& $u32 88), [uint32](& $u32 92), [uint32](& $u32 96), [uint32](& $u32 100),
    [uint32](& $u32 104), [uint32](& $u32 108))
  $lines += (('dp counts: connect {0}, disconnect {1}, train ok {2}, failed {3}, retrain {4}, aux failed {5}, ' +
    'last failure stage {6} value {7}; last aux failure address 0x{8:x5} status {9} result {10}') -f
    (& $val 112), (& $val 116), [uint32](& $u32 120), [uint32](& $u32 124), [uint32](& $u32 128),
    [uint32](& $u32 132), (& $val 136), (X8 (& $u32 140)), [uint32](& $u32 144), (X8 (& $u32 148)),
    [uint32](& $u32 152))
  return $lines
}

# 解末尾的一块状态：整块解不出来时写一行说明（块名与原因），这一行之后的块照常输出。
# 一块里的字段读不出来（越界、数值转换失败）不该让整条 disp 停在这里，后面的 wire 与计数段还要看得到。
# 驱动没写这一块时函数本身返回 $null，由调用方打 "not reported"。
function Get-DispTailLines([string]$name, [scriptblock]$read) {
  try { return (& $read) } catch { return @(('{0}: decode failed: {1}; the rows after it still print' -f $name, $_.Exception.Message)) }
}

# 0xE03 出参末尾追加的多平面叠加状态（驱动侧结构见 dispout_diagout.h 的 RKG_DISP_MPO_STATE，240 字节）。
# 位置紧接 rkgpu_disp_state（200 字节）之后；驱动只在调用方的缓冲容得下整块时才写这一块，所以出参短于 440 字节时
# 这一段整段不打（老的驱动或只给 200 字节的调用方）。每个数字都是结构里的字节偏移，与头文件逐字段相同：
#   [0] Size、[4] Version、[8] Mpo、[12] MpoCapsOn、[16] FlipCount、[20] RejTotal、[24..48] 最近一次拒绝
#   （源、平面序号、层号、端口、原因码、字段码、取值）、[56..120) 原因名 64 字节、[120] 每源被拒次数、[128..) 每口 56 字节。
function Get-DispMpoText([byte[]]$o) {
  $base = 200
  $size = 240
  if ($null -eq $o -or $o.Length -lt $base + $size) { return $null }
  $u32 = { param([int]$off) [BitConverter]::ToUInt32($o, $base + $off) }
  $u64 = { param([int]$off) [BitConverter]::ToUInt64($o, $base + $off) }
  # 名字按 RKG_DISP_WIN_* 的编号取下标（0,1,2,3,6,7,8,9；编号 4、5 没有窗口，占位 $null）。
  $winNames = @('CLUSTER0', 'CLUSTER1', 'ESMART0', 'ESMART1', $null, $null, 'CLUSTER2', 'CLUSTER3', 'ESMART2', 'ESMART3')
  $why = [Text.Encoding]::ASCII.GetString($o, $base + 56, 64).TrimEnd([char]0)
  # 拒绝记录逐个字段解：某个字段解不出来时写出字段名并用 <…> 代替，这一行与后面的块（桌面、mpo DDI、
  # vsync、线路、计数）照常打完。
  $lastField = { param([int]$off, [string]$name)
    try { return [uint32](& $u32 $off) } catch { return ('<{0} unreadable: {1}>' -f $name, $_.Exception.Message) } }
  $lastSrc = & $lastField 24 'LastSrc'
  if ($lastSrc -eq 0xFF) {
    $lastTxt = 'no flip refused yet'
  } else {
    $lastTxt = ('last reject source {0} plane {1} layer {2} port {3}, reason {4} ({5}), field {6}, value {7}' -f
      $lastSrc, (& $lastField 28 'LastPlane'), (& $lastField 32 'LastLayer'), (& $lastField 36 'LastPort'),
      (& $lastField 40 'LastWhy'), $(if ($why) { $why } else { 'name not recorded' }), (& $lastField 44 'LastField'),
      (Format-DispValue (& $lastField 48 'LastValue')))
  }
  $lines = @()
  # flips 是排出叠加写清单的次数；rejects 是两个多平面设扫描地址 DDI 合计被拒的次数，等于下面 "mpo v1 … v3" 那一行的
  # 两个 reject 之和（驱动的每一次拒绝都计一格，按源分开）。
  $lines += ('mpo: size {0} version {1}, switch {2}, caps {3}, flips {4}, rejects {5} (source 0 {6}, source 1 {7}); {8}' -f
    [uint32](& $u32 0), [uint32](& $u32 4), [uint32](& $u32 8), [uint32](& $u32 12), [uint32](& $u32 16),
    [uint32](& $u32 20), [uint32](& $u32 120), [uint32](& $u32 124), $lastTxt)
  for ($p = 0; $p -lt 2; $p++) {
    $b = 128 + 56 * $p
    $src = [uint32](& $u32 ($b + 28))
    $planes = [uint32](& $u32 ($b + 32))
    $win = [uint32](& $u32 ($b + 40))
    $desk = [uint32](& $u32 ($b + 48))
    $srcTxt = if ($src -lt 2) { "$src" } else { 'none' }
    $winTxt = if ($planes -ge 2 -and $win -lt $winNames.Count) { $winNames[$win] } else { 'none' }
    $deskTxt = if ($planes -ge 1 -and $desk -lt $winNames.Count) { $winNames[$desk] } else { 'none' }
    $lines += (('mpo port{0}: source {1}, {2} plane(s), overlay {3} (enabled {4}), win_en {5}, desktop {6}, window pa {7}, ' +
      'scanned pa {8} (present id {9})') -f [uint32](& $u32 ($b + 24)), $srcTxt, $planes, $winTxt, [uint32](& $u32 ($b + 36)),
      [uint32](& $u32 ($b + 44)), $deskTxt, (X16 (& $u64 $b)), (X16 (& $u64 ($b + 8))), (X16 (& $u64 ($b + 16))))
  }
  return $lines
}

# 0xE0D DISP_RESET：做一次显示引擎复位（管理级 + Level 2，需要 Parameters\PowerCycleTest = 1）。入参无、出参 160 B。
# 打印结论码名、每一步的用时、复位前后的五项读回（十六进制）与两个口和目标 2 的出图掩码。Result.Status 非 0 时退出码 1。
function Invoke-CmdDispReset {
  if (-not (Test-EscapeOnly 'disp-reset')) { return }
  $r = Invoke-Gpu 'DISP_RESET' $null $L.DISP_RESET_OUT.Size
  if (-not (Test-IoOk $r 'disp-reset')) { return }
  if ($r.Returned -lt $L.DISP_RESET_OUT.Size) {
    Out-Line ("ERROR: disp-reset: the driver wrote {0} bytes, rkgpu_esc_disp_reset_out is {1}" -f $r.Returned, $L.DISP_RESET_OUT.Size)
    Set-Exit 2; return
  }
  $d = Read-Struct $r.Output 0 'DISP_RESET_OUT'
  if ($d.Version -ne $W.DISP_RESET_VERSION) {
    Out-Line ("ERROR: disp-reset: block version {0}, want {1}" -f $d.Version, $W.DISP_RESET_VERSION)
    Set-Exit 2; return
  }
  # 结论码名与 dispout_calc.h 的 RKG_DISP_RST_* 同序（0..5）；开关拒绝时驱动写 RKGPU_ESC_DISP_RESET_CODE_NONE。
  $codeNames = @('NO_DISPLAY', 'BUGCHECK', 'TDR_ACTIVE', 'BUSY', 'POWERED_DOWN', 'RUN')
  $stepNames = @('done', 'refused', 'failed at a step')
  # Read-Struct 把 Status（共享头里是 int32_t 的 NTSTATUS）、Code、Step 都按 UInt32 取回。比较与下标一律在 UInt32
  # 上做：0xC0000001 一类的 NTSTATUS 与 0xFFFFFFFF 转 [int] 会抛错。NTSTATUS 按十六进制与名字打印。
  $st = [uint32]$d.Result.Status
  $stTxt = if ($st -eq 0) { 'OK' } else { 'FAILED' }
  $code = [uint32]$d.Code
  $codeTxt = if ($code -eq $W.DISP_RESET_CODE_NONE) { 'NONE (the escape switch refused)' }
             elseif ($code -lt [uint32]$codeNames.Count) { $codeNames[$code] } else { "code $code" }
  $stepIdx = [uint32]$d.Result.Step
  $stepTxt = if ($stepIdx -lt [uint32]$stepNames.Count) { $stepNames[$stepIdx] } else { "value $stepIdx" }
  Out-Line ("disp-reset: {0}" -f $stTxt)
  Show-KV 'status' ("{0} ({1})" -f (Get-NtName $st), (X8 $st))
  Show-KV 'step' ("{0}, elapsed {1} us" -f $stepTxt, [uint64]$d.Result.ElapsedUs)
  Show-KV 'result' ("code {0}, reset #{1}, steps {2}, failed step {3}" -f $codeTxt, $d.Seq, $d.StepsRun, $d.FailedStep)
  Show-KV 'lit_mask' ("before {0}, after {1} (bit0/bit1 = the two ports, bit2 = target 2)" -f (X8 $d.LitBefore), (X8 $d.LitAfter))
  Show-KV 'registers' ("{0} (changed mask {1})" -f $(if ([uint32]$d.RegChangedMask -eq 0) { 'kept' } else { 'changed' }),
    (X8 $d.RegChangedMask))
  for ($i = 0; $i -lt 5; $i++) {
    Show-KV ("reg[{0}]" -f $i) ("before {0}, after {1}" -f (X8 $d.RegBefore[$i]), (X8 $d.RegAfter[$i]))
  }
  # 步骤用时：下标 = 步骤码 - 1（1 持锁、2 停口、3 停 IOMMU、4 读回、5 AXI、6 比较、7 接 IOMMU、8 恢复全局状态并重新点亮、
  # 9 判定）
  for ($i = 0; $i -lt 9; $i++) {
    $us = [uint64]$d.StepUs[$i]
    if ($us -ne 0) { Show-KV ("step_us[{0}]" -f ($i + 1)) "$us" }
  }
  if ($st -ne 0) { Set-Exit 1 }
}

# 0xE0E DISP_PORTS 的每口结论（共享头 §16g）。一个模式写成 <w>x<h>@<hz>，没有点亮时写 none。
$PortReadySteps = @{ 0 = 'none'; 1 = 'connect'; 2 = 'apply'; 3 = 'bind' }
function Get-DispPortModeText([uint32]$width, [uint32]$height, [uint32]$hz) {
  if ($width -eq 0 -or $height -eq 0) { return 'none' }
  return ('{0}x{1}@{2}' -f $width, $height, $hz)
}
# 0xE0E DISP_PORTS（共享头 §16g）：每口最近一次的结论与硬件翻转队列的合计。公开级、只读，字段全部取自驱动的记录，
# 不读寄存器，因此设备在任何电源状态下都能查。判据读这一行，不为读结论重启设备。
function Invoke-CmdPorts {
  if (-not (Test-EscapeOnly 'ports')) { return }
  $r = Invoke-Gpu 'DISP_PORTS' $null $L.DISP_PORTS.Size
  if (-not (Test-IoOk $r 'ports')) { return }
  if ($r.Returned -lt $L.DISP_PORTS.Size) {
    Out-Line ("ERROR: ports: the driver wrote {0} bytes (out args_size), rkgpu_disp_ports_out is {1}" -f $r.Returned, $L.DISP_PORTS.Size)
    Set-Exit 2; return
  }
  $d = Read-Struct $r.Output 0 'DISP_PORTS'
  Out-Line 'ports: OK'
  Test-Expect 'size' $d.size $L.DISP_PORTS.Size "$($d.size)" -expText "$($L.DISP_PORTS.Size)"
  Test-Cond 'version' ([uint32]$d.version -eq 1) "$($d.version)" '1'
  Show-KV 'query' ("{0} ms after start, {1} port(s)" -f $d.query_ms, $d.port_count)
  for ($i = 0; $i -lt [Math]::Min([int]$d.port_count, 2); $i++) {
    $p = $d.Port[$i]
    $flags = [uint32]$p.Flags
    $state = @()
    if ($flags -band 2) { $state += 'ready' } else { $state += 'not ready' }
    if ($flags -band 4) { $state += 'scan ok' } else { $state += 'scan not ok' }
    if ($flags -band 8) { $state += 'connected' } else { $state += 'not connected' }
    if ($flags -band 0x10) { $state += 'edid' }
    $age = if ([uint32]$p.AgeMs -eq 0xFFFFFFFFu) { 'never' } else { '{0} ms ago' -f $p.AgeMs }
    $step = if ($PortReadySteps.ContainsKey([int]$p.Step)) { $PortReadySteps[[int]$p.Step] } else { '?' }
    if (($flags -band 1) -eq 0) {
      $head = 'no conclusion yet'
    } elseif ($flags -band 2) {
      $head = ('ready in {0} ms' -f $p.ElapsedMs)
    } else {
      $reason = if ($p.Reason) { $p.Reason } else { 'no reason recorded' }
      $head = ('not ready: {0} {1} ({2} ms)' -f $step, $reason, $p.ElapsedMs)
    }
    Show-KV ("port {0}" -f $i) ("{0}; {1}, receiver {2}; preferred {3}, committed {4}; concluded {5}" -f
      $head, ($state -join ', '), $(if ($p.Receiver) { $p.Receiver } else { 'unknown' }),
      (Get-DispPortModeText $p.PreferredW $p.PreferredH $p.PreferredHz),
      (Get-DispPortModeText $p.CommittedW $p.CommittedH $p.CommittedHz), $age)
  }
  Show-KV 'hwfq' ("queued {0}, shown {1}, late {2}, cancelled {3}, flushed {4}, os late {5}, {6} layer(s) with counters" -f
    $d.hwfq_queued, $d.hwfq_shown, $d.hwfq_late, $d.hwfq_cancelled, $d.hwfq_flushed, $d.hwfq_os_late, $d.hwfq_layers)
  $script:Data = $d
}

# 0xE0F DISP_FLIP_REJECT（共享头 §16h）：运行中设定拒绝注入开关 FlipRejectOnce，下一笔翻页立即按新值（不必重启 GPU
# 设备，也不等热插拔线程每 1 s 的注册表重读）。管理级、入参 8 B、出参 16 B。取值与注册表相同：0 = 关掉注入；1（或其它
# 不是 2、3 的非 0 值）= 下一笔翻转在入口按"段号不是 2"拒绝一次；2 = 下一笔每帧翻页在写点之前按"写点拒绝"一次；
# 3 = 下一笔慢路径翻页在写点写入并读回之后按超时一次。只注入一次，命中之后要再注入必须重新设定。
function Invoke-CmdFlipReject([uint32]$Value) {
  if (-not (Test-EscapeOnly 'flipreject')) { return }
  $r = Invoke-Gpu 'DISP_FLIP_REJECT' (New-Struct 'FLIP_REJECT_IN' @{ Value = $Value; Reserved = 0 }) $L.FLIP_REJECT_OUT.Size
  if (-not (Test-IoOk $r 'flipreject')) { return }
  if ($r.Returned -lt $L.FLIP_REJECT_OUT.Size) {
    Out-Line ("ERROR: flipreject: the driver wrote {0} bytes (out args_size), rkgpu_esc_disp_flip_reject_out is {1}" -f
      $r.Returned, $L.FLIP_REJECT_OUT.Size)
    Set-Exit 2; return
  }
  $d = Read-Struct $r.Output 0 'FLIP_REJECT_OUT'
  if ($d.size -ne $L.FLIP_REJECT_OUT.Size -or $d.version -ne 1) {
    Out-Line ("ERROR: flipreject: block size {0} version {1}, want {2} / 1" -f $d.size, $d.version, $L.FLIP_REJECT_OUT.Size)
    Set-Exit 2; return
  }
  $armed = if ([uint32]$d.done -ne 0) { 'already injected once (set the value again to arm another injection)' }
           elseif ([uint32]$d.applied -eq 0) { 'no injection' }
           else { 'armed, the next flip is injected' }
  Out-Line ("flipreject: set {0}, applied {1}; {2}" -f $Value, $d.applied, $armed)
  $script:Data = $d
}

# 0xE03 DISP_STATE：光圈段与测试分配的状态。公开级、只读、KMDF 计数风格（入 0、出 200 = 写出字节数）；
# 显示侧字段由后续小单填，未实现的为 0。只核块头（size/version），其余按值打印。
function Invoke-CmdDisp {
  if (-not (Test-EscapeOnly 'disp')) { return }
  # 出参要 200 + 240 + 96 + 352 + 64 + 48 + 32 + 64 + 24 + 156 = 1276 字节：200 字节之后的九块（多平面叠加状态、
  # 桌面窗口、两个多平面 DDI 的计数、线路状态、Present 计数、多平面翻页计数、Gamma 查找表、VOP2 系统中断、
  # 目标 2 的状态）驱动只在缓冲容得下时才写。老驱动只写到 640、888、952、1096 或 1120 字节，按出参实际长度打。
  $r = Invoke-Gpu 'DISP_STATE' $null ($L.DISP_STATE.Size + 240 + 96 + 352 + 64 + 48 + 32 + 64 + 24 + 156)
  if (-not (Test-IoOk $r 'disp')) { return }
  if ($r.Returned -lt $L.DISP_STATE.Size) {
    Out-Line ("ERROR: disp: the driver wrote {0} bytes (out args_size), rkgpu_disp_state is {1}" -f $r.Returned, $L.DISP_STATE.Size)
    Set-Exit 2; return
  }
  $d = Read-Struct $r.Output 0 'DISP_STATE'
  # 两版的前缀字段相同，只有 Reserved[8] 的含义不同（第 1 版装 Present 计数，第 2 版恒 0），下面按版本取 Present 计数
  if ($d.Size -ne $L.DISP_STATE.Size -or ($d.Version -ne $W.DISP_STATE_VERSION_1 -and $d.Version -ne $W.DISP_STATE_VERSION)) {
    Out-Line ("ERROR: disp: block size {0} version {1}, want {2} / {3} or {4}" -f $d.Size, $d.Version, $L.DISP_STATE.Size,
      $W.DISP_STATE_VERSION_1, $W.DISP_STATE_VERSION)
    Set-Exit 2; return
  }
  Out-Line 'disp: OK'
  Test-Expect 'size' $d.Size $L.DISP_STATE.Size "$($d.Size)" -expText "$($L.DISP_STATE.Size)"
  Test-Cond 'version' ($d.Version -eq $W.DISP_STATE_VERSION_1 -or $d.Version -eq $W.DISP_STATE_VERSION) "$($d.Version)" '1 or 2'
  Show-KV 'gpu_display' ("{0} (port mask {1})" -f $d.GpuDisplay, (X8 $d.PortMask))
  # bit n = 目标 n 接着显示器（端口 0 查询时读 HPD，端口 1 取热插拔线程的连接态，bit2 是 Type-C 的 DP 输出，
  # 取 DP 目标的连接态；都已套 HpdForceMask）；seq 是报出的掩码变化的次数，设备重启后从 0 重新计。
  $conn = @(0, 1, 2 | Where-Object { [uint32]$d.ConnectedMask -band (1 -shl $_) } |
    ForEach-Object { if ($_ -eq 2) { 'dp' } else { "port$_" } })
  Show-KV 'connected' ("{0} (mask {1}), seq {2}" -f $(if ($conn.Count) { $conn -join ' ' } else { 'none' }), (X8 $d.ConnectedMask), [uint32]$d.ConnectedSeq)
  if ([uint64]$d.ApertureSize -ne 0) {
    Show-KV 'aperture' ("base {0} size {1} ({2} MiB), mapped {3} bytes" -f (X16 $d.ApertureBase), (X16 $d.ApertureSize), ([uint64]$d.ApertureSize / 1MB), $d.MappedBytes)
    Test-Cond 'aperture_base' ([uint64]$d.ApertureBase -lt 0x100000000L) (X16 $d.ApertureBase) '< 4 GiB (VOP2 scans 32-bit addresses)'
  } else {
    Show-KV 'aperture' 'none (vop_mmu not ready: aperture segment unavailable)'
  }
  Show-KV 'seg_counts' ("map {0}, unmap {1}, faults {2}" -f $d.MapCount, $d.UnmapCount, $d.FaultCount)
  Show-KV 'test_alloc' $(if ([uint32]$d.TestAllocSeg -eq 0) { 'none' } else { "segment {0} offset {1}" -f $d.TestAllocSeg, (X16 $d.TestAllocAddr) })
  Show-KV 'scan' ("addr form {0}, scan pa {1} / {2}, vsync {3}, isr {4}, flip {5} / reject {6}" -f $d.AddrForm,
    (X16 $d.ScanPa[0]), (X16 $d.ScanPa[1]), $d.VsyncCount, $d.IsrCount, $d.FlipCount, $d.FlipReject)
  # Present 计数：第 2 版在出参偏移 952 的追加块，第 1 版在 Reserved[8]。calls 与内核日志的 "E ddi: Present" 行数对照。
  if ($d.Version -eq $W.DISP_STATE_VERSION_1) {
    $presentLines = Get-DispTailLines 'present' { Get-DispPresentV1Text $r.Output }
  } else {
    $presentLines = Get-DispTailLines 'present' { Get-DispPresentText $r.Output }
  }
  if ($null -eq $presentLines) {
    Show-KV 'present' ("not reported: the driver wrote {0} bytes, the tail block needs {1} (driver without the present block?)" -f
      $r.Returned, 1000)
  } else {
    foreach ($presentLine in $presentLines) { Show-KV 'present' $presentLine }
  }
  for ($i = 0; $i -lt 2; $i++) {
    $m = $d.Mode[($i * 4)..($i * 4 + 3)]
    if ($m[0] -or $m[1]) { Show-KV ("mode[{0}]" -f $i) ("{0}x{1} pitch {2} format {3}" -f $m[0], $m[1], $m[2], $m[3]) }
  }
  # 出参末尾那一块（rkgpu_disp_state 之后的 240 字节，见 docs/kmd/diagnostics/diag-escapes/reference.md 的
  # 0xE03 一节）。驱动没写这一块时（老驱动，出参只报了 200）打一行说明，不打半截。
  # 循环变量不能叫 $l：变量名不分大小写，$l 会遮蔽脚本级的 $L（结构布局表），下面读计数块时
  # $L.DIAG_COUNTERS 就成了字符串的属性，报"找不到属性 DIAG_COUNTERS"，计数段整段不打。
  $mpoLines = Get-DispTailLines 'mpo' { Get-DispMpoText $r.Output }
  if ($null -eq $mpoLines) {
    Show-KV 'mpo' ("not reported: the driver wrote {0} bytes, the tail block needs {1} (driver older than the multi-plane tail block?)" -f
      $r.Returned, 440)
  } else {
    foreach ($mpoLine in $mpoLines) { Out-Line ('  ' + $mpoLine) }
  }
  # 桌面窗口那一块（MPO 之后的 96 字节）。驱动没写这一块时（旧驱动，出参只报 440）
  # 打一行说明，不打半截。
  $deskLines = Get-DispTailLines 'desk' { Get-DispDeskText $r.Output }
  if ($null -eq $deskLines) {
    Show-KV 'desk' ("not reported: the driver wrote {0} bytes, the tail block needs {1} (driver older than the desktop window block?)" -f
      $r.Returned, 536)
  } else {
    foreach ($deskLine in $deskLines) { Out-Line ('  ' + $deskLine) }
  }
  # 两个多平面 DDI 的计数那一块（桌面窗口之后的 104 字节）。驱动没写这一块时（旧驱动，
  # 出参只报 536 或更短）打一行说明，不打半截。
  $ddiLines = Get-DispTailLines 'mpo ddi' { Get-DispMpoDdiText $r.Output }
  if ($null -eq $ddiLines) {
    Show-KV 'mpo ddi' ("not reported: the driver wrote {0} bytes, the tail block needs {1} (driver older than the multi-plane DDI counter block?)" -f
      $r.Returned, 640)
  } else {
    foreach ($ddiLine in $ddiLines) { Out-Line ('  ' + $ddiLine) }
  }
  # 同一块第 2 版末尾的每源最近一次完成上报（每源一行）。第 1 版驱动（块 104 字节、出参 640）打一行说明。
  $vsLines = Get-DispTailLines 'mpo vsync' { Get-DispMpoVsyncText $r.Output }
  if ($null -eq $vsLines) {
    Show-KV 'mpo vsync' ("not reported: the driver wrote {0} bytes, the record needs {1} (driver older than the per-source vsync record?)" -f
      $r.Returned, 888)
  } else {
    foreach ($vsLine in $vsLines) { Out-Line ('  ' + $vsLine) }
  }
  # 每口的线路编码、位深、色彩空间与内容类型（mpo DDI 块之后的 64 字节）。驱动没写这一块时
  # （没有这一块的旧驱动，出参只报 888 或更短）打一行说明，不打半截。
  $wireLines = Get-DispTailLines 'wire' { Get-DispWireText $r.Output }
  if ($null -eq $wireLines) {
    Show-KV 'wire' ("not reported: the driver wrote {0} bytes, the tail block needs {1} (driver without the wire block?)" -f
      $r.Returned, 952)
  } else {
    foreach ($wireLine in $wireLines) { Out-Line ('  ' + $wireLine) }
  }
  # 多平面翻页两版的计数（出参偏移 1000 的追加块）。第 3 版的 reject 就是源 1 的每帧翻页被拒的次数；
  # 这一行让上面 scan 行的 "reject 0" 不再掩盖它。拒绝的翻页留在队列里、每次垂直同步重发，见 docs/external/dxgkrnl/flip-vsync.md。
  $mcLines = Get-DispTailLines 'mpo counts' { Get-DispMpoCountText $r.Output }
  if ($null -eq $mcLines) {
    Show-KV 'mpo counts' ("not reported: the driver wrote {0} bytes, the tail block needs {1} (driver without the mpo count block?)" -f
      $r.Returned, 1032)
  } else {
    foreach ($mcLine in $mcLines) { Show-KV 'mpo' $mcLine }
  }
  # Gamma 查找表（出参偏移 1032 的追加块）。没有显示上下文（Valid 0）时不打；驱动没写这一块时打一行说明。
  $gamma = $null
  try { $gamma = Get-DispGammaBlock $r.Output } catch { Show-KV 'color' ("decode failed: {0}; the rows after it still print" -f $_.Exception.Message) }
  if ($null -eq $gamma) {
    if ($r.Returned -lt 1096) {
      Show-KV 'color' ("not reported: the driver wrote {0} bytes, the tail block needs {1} (driver without the gamma block?)" -f
        $r.Returned, 1096)
    }
  } elseif ($gamma.Valid -ne 0) {
    # 每口的位深、GRF [7:0]、PHY 码率、0x218 与抖动位，取 0xE04 DISP_LINK 尾部的 DeepPack[2] 与 DeepTmdsKhz[2]
    # （驱动在 escape.c 现场读 VO1 GRF / PHY 0x218 / DSP_CTRL 后打包；位段见共享头 §16b 的 RKGPU_DISP_LINK_DEEP_*）。
    # 读不到时不阻塞颜色行，逐口打 unreadable。
    $deepText = @('port0 registers unreadable', 'port1 registers unreadable')
    $r3 = Invoke-Gpu 'DISP_LINK' $null $L.DISP_LINK.Size -Quiet
    if (-not $r3.Error -and $r3.Returned -ge $L.DISP_LINK.Size) {
      $dl = Read-Struct $r3.Output 0 'DISP_LINK'
      if ([uint32]$dl.Size -eq $L.DISP_LINK.Size -and [uint32]$dl.Version -eq 1) {
        for ($i = 0; $i -lt 2; $i++) {
          $pk = [uint32]$dl.DeepPack[$i]
          if ((($pk -shr 31) -band 1L) -eq 0) { continue }
          $grf = [int]($pk -band 0xFFL)
          $cmn = [int](($pk -shr 8) -band 0xFFL)
          $dth = [int](($pk -shr 16) -band 0x1FL)
          $bits = $(if ((($pk -shr 24) -band 1L) -ne 0) { 10 } else { 8 })
          $rate = [uint32]$dl.DeepTmdsKhz[$i]
          $rateTxt = if ($rate -eq 0xFFFFFFFFL) { 'n/a' } else { "$rate" }
          $deepText[$i] = ("port{0} {1} bit, vo_grf[7:0] 0x{2:x2}, phy 0x218 0x{3:x2}, tmds {4} khz, dither [20:16] 0x{5:x2}" -f
            $i, $bits, $grf, $cmn, $rateTxt, $dth)
        }
      }
    }
    Show-KV 'color' ((Get-DispGammaText $gamma) + ("; deep {0}, {1}" -f $deepText[0], $deepText[1]))
  }
  # VOP2 系统中断（出参偏移 1096 的追加块）：两组 BUS_ERRPR 的次数与最近一次的状态。驱动没写这一块时打一行说明
  $irqLines = Get-DispTailLines 'vop2 irq' { Get-DispIrqText $r.Output }
  if ($null -eq $irqLines) {
    Show-KV 'vop2 irq' ("not reported: the driver wrote {0} bytes, the tail block needs {1} (driver without the vop2 interrupt block?)" -f
      $r.Returned, 1120)
  } else {
    foreach ($irqLine in $irqLines) { Show-KV 'vop2 irq' $irqLine }
  }
  # 目标 2（DP）的状态（出参偏移 1120 的追加块）：开关、窗口与连接器绑定、控制器与链路、连接态与时序、计数与最近一次
  # 失败。出参短于 1276 字节（没有这一块的旧驱动）时整段不打：这是最后一块，前面几块的 not reported 已经说明出参的长度。
  $dpLines = Get-DispTailLines 'dp' { Get-DispDpText $r.Output }
  if ($null -ne $dpLines) {
    foreach ($dpLine in $dpLines) { Out-Line ('  ' + $dpLine) }
  }
  $script:Data = $d
}

# 0xE04 DISP_LINK：每口一行 HDMI 2.0 链路状态。管理级 + Level 2、只读、KMDF 计数风格（入 0、出 = 写出字节数）。
# 出参取 Disp->Link[]/Tgt[] 与 VP 现成状态与守护缓存的最后读数：SCDC 0x01/0x20/0x21/0x40 与写/失败/重写次数都是守护
# 上一拍缓存值，RegAgeMs 是那份缓存距今的毫秒数（没读过 = 0xFFFFFFFF）。三条通道的字符错误计数（err_lane*）是查询
# 在放掉 Disp->Lock 之后只持 DdcLock 现场读显示器 SCDC 0x50～0x55 读到的那一份（一次查询最多一笔 DDC 事务，整笔 2 s
# 封顶；只在第二个口出图 + 真实 HPD 高 + 这台显示器声明 SCDC 时才读），err_age_ms 是那次现场读距今的毫秒数
# （0 = 本次读到；unread = 这个驱动加载以来一次都没读成）。读不到不报错、不阻塞换模式。查询不改变链路状态，
# 除那一笔 SCDC 入口自己的 I2CM 初始化与收尾（与守护、读 EDID 同一口径）之外不写寄存器（VP INT_RAW 只读不清）。
# 出参先要 392 字节：驱动回第 2 版时每个目标多一行诊断（Get-DispLinkDiagText），旧驱动只回 272 字节时按第 1 版打印
# 并加一行 note。格式化拆进下面三个函数；tools\test\cases\tools\06-gpudiag-disp.ps1 用按新布局造的模拟出参逐字段核对；
# 出参长度不够或块头不对时回错、不静默出半截（共享头 §16b）。
function Get-DispLinkBlockText($d) {
  $conn = @(0, 1 | Where-Object { [uint32]$d.PortMask -band (1 -shl $_) } | ForEach-Object { "port$_" })
  return ('link: OK  size {0} version {1}, gpu_display {2}, port_mask 0x{3:x2} ({4})' -f $d.Size, $d.Version, $d.GpuDisplay,
    [uint32]$d.PortMask, $(if ($conn.Count) { $conn -join ' ' } else { 'none' }))
}

# 每口一列（下标 = 端口号）：0 = 第一个口（hdmi0/VP2）、1 = 第二个口（hdmi1/VP1）。字段名固定、英文，与共享头 §16b 逐字段对应。
function Get-DispLinkPortText($d, [int]$port) {
  $unread = 0xFFFFFFFFL                                                              # RKG_DISP_LINK_UNREAD：没读过 / 没写过
  $stateNames = @('off', 'on', 'unknown')                                            # RKG_DISP_LINK_STATE_OFF/ON/UNKNOWN（dispout_hdmiqp.h）
  $whyNames = @('none', 'plan', 'guard', 'hpd', 'sink', 'scdc_read', 'scdc_write', 'scramb', 'mmap', 'param')   # RKG_DISP_LINK_WHY_*（dispout_state.h）
  $ss = [int]$d.ScrambleState[$port]; $lw = [int]$d.LastWhy[$port]
  $ssTxt = if ($ss -ge 0 -and $ss -lt $stateNames.Count) { $stateNames[$ss] } else { "state $ss" }
  $lwTxt = if ($lw -ge 0 -and $lw -lt $whyNames.Count) { $whyNames[$lw] } else { "why $lw" }
  $sl = [uint32]$d.ScrambLast[$port]; $cs = [uint32]$d.ClkSrc109[$port]
  $c20 = [uint32]$d.Scdc20[$port]; $c21 = [uint32]$d.Scdc21[$port]; $c40 = [uint32]$d.Scdc40[$port]; $age = [uint32]$d.RegAgeMs[$port]
  $slTxt = if ($sl -eq $unread) { 'none' } else { "$sl" }
  $csTxt = if ($cs -eq $unread) { 'n/a' } else { "$cs" }
  $c20Txt = if ($c20 -eq $unread) { 'unread' } else { ('0x{0:x2}' -f $c20) }
  $c21Txt = if ($c21 -eq $unread) { 'unread' } else { ('0x{0:x2}' -f $c21) }
  $c40Txt = if ($c40 -eq $unread) { 'unread' } else { ('0x{0:x2}' -f $c40) }
  $ageTxt = if ($age -eq $unread) { 'unread' } else { "$age" }
  $peb = if (([uint32]$d.IntRaw[$port] -band 0x10L) -ne 0) { 'set' } else { 'clear' }   # bit4 = POST_BUF_EMPTY
  # 三条通道的字符错误计数（查询现场读显示器 SCDC 0x50～0x55 那一份）与那次现场读距今的毫秒数。只有第二个口读得到：
  # 查询在端口 0 不发一笔 DDC、不碰 hdmi0 控制器窗（VP2 的时序与 INT_RAW 照读），所以端口 0 打 n/a（出参里没有这四格）。
  $errTxt = 'err_lanes n/a'
  if ($port -eq 1) {
    $el = @(foreach ($v in @([uint32]$d.ScdcErrLane0, [uint32]$d.ScdcErrLane1, [uint32]$d.ScdcErrLane2)) {
      if ($v -eq $unread) { 'unread' } else { ('0x{0:x}' -f $v) } })
    $ea = [uint32]$d.ScdcErrAgeMs
    $errTxt = ('err_lanes {0}/{1}/{2}, err_age_ms {3}' -f $el[0], $el[1], $el[2],
      $(if ($ea -eq $unread) { 'unread' } else { "$ea" }))
  }
  return ('port{0}: lit {1}, pixel_khz {2}, char_khz {3}, tmds_khz {4}, lane {5}, ln_top804 0x{6:x2}, scrambler {7}, ' +
    'scramb_last {8}, clk_src109 {9}, scdc_present {10}, sink_ver {11}, scdc20 {12}, scdc21 {13}, scdc40 {14}, ' +
    'reg_age_ms {15}, writes {16}, fails {17}, restores {18}, last_why {19}, link_max_khz {20}, link_why {21}, ' +
    'mode {22}x{23}, vp_total {24}x{25}, vp_active {26}x{27}, int_raw 0x{28:x8} post_buf_empty {29}, {30}') -f `
    $port, $(if ([uint32]$d.Lit[$port]) { 'on' } else { 'off' }), [uint32]$d.PixelKhz[$port], [uint32]$d.CharRateKhz[$port], `
    [uint32]$d.TmdsRateKhz[$port], $(if ([uint32]$d.Lane140[$port]) { '1/40' } else { '1/10' }), [uint32]$d.LnTop804[$port], `
    $ssTxt, $slTxt, $csTxt, $(if ([uint32]$d.ScdcPresent[$port]) { 'yes' } else { 'no' }), [uint32]$d.SinkVer[$port], `
    $c20Txt, $c21Txt, $c40Txt, $ageTxt, [uint32]$d.WriteCount[$port], [uint32]$d.FailCount[$port], `
    [uint32]$d.RestoreCount[$port], $lwTxt, [uint32]$d.LinkMaxKhz[$port], [uint32]$d.LinkWhy[$port], `
    [uint32]$d.ModeWidth[$port], [uint32]$d.ModeHeight[$port], [uint32]$d.VpHTotal[$port], [uint32]$d.VpVTotal[$port], `
    [uint32]$d.VpHActive[$port], [uint32]$d.VpVActive[$port], [uint32]$d.IntRaw[$port], $peb, $errTxt
}

# 诊断段的取值换成名字：头文件枚举比表新时打 "value <n>"，不猜含义。
function Get-DispDiagName($names, $v) {
  $i = [int64][uint32]$v
  if ($i -ge 0 -and $i -lt $names.Count) { return $names[[int]$i] }
  return "value $i"
}

# 第 2 版每个目标的一行诊断（共享头 §16b 的 rkgpu_disp_diag_tgt）。名字取 dispmprt.h 的枚举名去掉前缀再转小写：
# 连接态 DXGK_DIAG_DISPLAY_、拓扑 DXGK_DIAG_DISPLAY_CONNECTED_、链路 DXGK_DIAG_DISPLAY_LINK_STATE_、模式设置
# DXGK_DIAG_DISPLAY_MODE_SET_、显示器 DXGK_DIAG_MONITOR_、扫描 DXGK_DIAG_DISPLAY_SCANOUT_STATE_、错误
# DXGK_DIAG_DISPLAY_HARDWARE_ERROR_、带宽 DXGK_DIAG_DISPLAY_HARDWARE_、校验 DXGK_DIAG_DISPLAY_SCANOUT_BUFFER_CRC_。
# 子状态是一组位，按十六进制打印（0x0 = 没有错误）。
function Get-DispLinkDiagText($t, [int]$target) {
  $conn = @('uninitialized', 'not_connected', 'connected')
  $topo = @('uninitialized', 'directly', 'indirectly_convertor', 'indirectly_hub', 'indirectly', 'unknown')
  $link = @('uninitialized', 'notapplicable', 'stable', 'failed', 'continuous_training', 'continuous_training_stable',
    'continuous_training_failed')
  $mode = @('uninitialized', 'no', 'yes')
  $mon = @('uninitialized', 'ready', 'not_ready', 'ready_notapplicable')
  $scan = @('uninitialized', 'disabled', 'active', 'active_black')
  $err = @('uninitialized', 'none', 'scanout_underflow', 'tdrnorecovery', 'unspecified')
  $bw = @('uninitialized', 'sufficient', 'link_bandwidth_limited', 'soc_bandwidth_limited', 'bandwidth_error', 'unknown')
  $crc = @('uninitialized', 'black', 'non_black', 'error', 'unknown')
  return ('target {0}: connectivity {1} topology {2} link {3} modeset {4} monitor {5} scanout {6} error {7} ' +
    'bandwidth {8} crc {9} substatus 0x{10:x}') -f $target,
    (Get-DispDiagName $conn $t.Connectivity), (Get-DispDiagName $topo $t.Topology),
    (Get-DispDiagName $link $t.LinkState), (Get-DispDiagName $mode $t.ModeSet),
    (Get-DispDiagName $mon $t.MonitorState), (Get-DispDiagName $scan $t.ScanoutState),
    (Get-DispDiagName $err $t.ErrorState), (Get-DispDiagName $bw $t.Bandwidth),
    (Get-DispDiagName $crc $t.BufferCrc), [uint32]$t.SubStatus
}

function Invoke-CmdLink {
  if (-not (Test-EscapeOnly 'link')) { return }
  # 出参长度（共享头 §16b）：容量 ≥ 392 B 时驱动回第 2 版（块头 Size 392、Version 2，272 B 之后接三个目标的诊断段），
  # 容量 272～391 B 时只回第 1 版（块头 Size 272、Version 1，逐字节与加入第 2 版之前相同）。
  # -OutLen 0 = 自动：先按第 2 版要 392，旧驱动只写 272 时按第 1 版打印；272 / 392 = 钉死容量，块头与容量不符判失败。
  $ask = if ($null -eq $OutLen) { 0 } else { [int]$OutLen }
  if ($ask -ne 0 -and $ask -ne [int]$L.DISP_LINK.Size -and $ask -ne [int]$L.DISP_LINK2.Size) {
    throw [Management.Automation.PSArgumentException]::new("link: -OutLen must be 0 (auto), $($L.DISP_LINK.Size) (version 1) or $($L.DISP_LINK2.Size) (version 2), got $ask")
  }
  $cap = if ($ask -ne 0) { $ask } else { [int]$L.DISP_LINK2.Size }
  $r = Invoke-Gpu 'DISP_LINK' $null $cap
  if (-not (Test-IoOk $r 'link')) { return }
  if ($r.Returned -lt $L.DISP_LINK.Size) {                     # 出参长度不够：回错，不静默补零出半截
    Out-Line ("ERROR: link: the driver wrote {0} bytes (out args_size), rkgpu_disp_link is {1}" -f $r.Returned, $L.DISP_LINK.Size)
    Set-Exit 2; return
  }
  $d = Read-Struct $r.Output 0 'DISP_LINK2'
  $v1 = $d.Link                                              # 块头在第 1 版整块里
  if ($ask -ne 0) {
    # 钉死了容量：块头必须与容量对得上，驱动也不许越过给的容量写（回写的 args_size = 它实际写出的字节数）
    $wantSize = if ($ask -eq [int]$L.DISP_LINK2.Size) { [int]$L.DISP_LINK2.Size } else { [int]$L.DISP_LINK.Size }
    $wantVer = if ($ask -eq [int]$L.DISP_LINK2.Size) { 2 } else { 1 }
    $miss = @()
    if ([int]$v1.Size -ne $wantSize) { $miss += "obj=rkgpu_disp_link field=Size want=$wantSize got=$($v1.Size)" }
    if ([int]$v1.Version -ne $wantVer) { $miss += "obj=rkgpu_disp_link field=Version want=$wantVer got=$($v1.Version)" }
    if ([int]$r.Returned -ne $cap) { $miss += "obj=rkgpu_esc_hdr field=args_size want=$cap got=$($r.Returned)" }
    if ($miss.Count) {
      foreach ($m in $miss) { Out-Line ("ERROR: link: $m (-OutLen $ask)") }
      Set-Exit 3; return
    }
  }
  if ($v1.Size -eq $L.DISP_LINK2.Size -and $v1.Version -eq 2) {
    Out-Line (Get-DispLinkBlockText $v1)
    for ($p = 0; $p -lt 2; $p++) { Out-Line ('  ' + (Get-DispLinkPortText $v1 $p)) }
    for ($t = 0; $t -lt 3; $t++) { Out-Line ('  ' + (Get-DispLinkDiagText $d.Tgt[$t] $t)) }
  } elseif ($v1.Size -eq $L.DISP_LINK.Size -and $v1.Version -eq 1) {
    Out-Line (Get-DispLinkBlockText $v1)
    for ($p = 0; $p -lt 2; $p++) { Out-Line ('  ' + (Get-DispLinkPortText $v1 $p)) }
    if ($ask -eq 0) {
      Out-Line '  note: driver returned version 1 (no display diagnostics section)'
    } else {
      Out-Line ("  note: -OutLen {0} gives the version-1 capacity only, the three target diagnostics sections are not requested" -f $ask)
    }
  } else {                                                   # 块头 size/version 不对：回错并给原因（同 0xE03 的口径）
    Out-Line ("ERROR: link: block size {0} version {1}, want {2} / 1 or {3} / 2" -f $v1.Size, $v1.Version,
      $L.DISP_LINK.Size, $L.DISP_LINK2.Size)
    Set-Exit 2; return
  }
  $script:Data = $d
}

# 0xE05 DISP_HDCP：按需读一个口的显示器 HDCP 端口。管理级 + Level 2、只读、KMDF 计数风格
# （入 8 = rkgpu_esc_hdcp_in、出 64 = rkgpu_disp_hdcp）。缺省只读端口 1：端口 0 接远程通道 Linkr，要 -Port 0 才读。
# 打印拆进 Get-DispHdcpText；tools\test\cases\tools\06-gpudiag-disp.ps1 用一份按新布局造的 64 字节模拟出参逐字段核对，并核对
# 出参长度不对时回错不出半截（同 0xE04 的口径）。Bksv 原值不出驱动，工具也拿不到。
# 一行的字段名固定、英文；结果码八个取值与 driver/dispout_calc.c 的 RkgDispCalcHdcpResultName 一致。
function Get-DispHdcpText($d) {
  $resNames = @('ok', 'no-hdcp-port', 'partial', 'ddc-timeout', 'hpd-low', 'port-refused', 'bad-port', 'not-ready')
  $yn = @('no', 'yes')
  $res = [uint32]$d.result
  $resTxt = if ($res -lt [uint32]$resNames.Count) { $resNames[$res] } else { "result $res" }
  $h22 = [uint32]$d.hdcp22
  $h22Txt = if ($h22 -le 2) { @('no', 'yes', 'unknown')[$h22] } else { "value $h22" }   # 0 否、1 是、2 未知；其余只报原值
  return ('hdcp port={0} result={1} hdcp14={2} ksv-ones={3} repeater={4} bcaps=0x{5:x2} hdcp22={6} hdcp2ver=0x{7:x2} ' +
    'nacks={8} timeouts={9} ms={10}') -f [uint32]$d.port, $resTxt, $yn[[uint32]$d.hdcp14 -band 1], [uint32]$d.ksv_ones, `
    $yn[[uint32]$d.repeater -band 1], [uint32]$d.bcaps, $h22Txt, [uint32]$d.hdcp2_version, [uint32]$d.nacks, `
    [uint32]$d.timeouts, [uint32]$d.elapsed_ms
}

function Invoke-CmdHdcp {
  if (-not (Test-EscapeOnly 'hdcp')) { return }
  if ($Port -gt 1) { throw [Management.Automation.PSArgumentException]::new("hdcp: -Port must be 0 or 1, got $Port") }
  $r = Invoke-Gpu 'DISP_HDCP' (New-Struct 'HDCP_IN' @{ port = $Port }) $L.DISP_HDCP.Size
  if (-not (Test-IoOk $r 'hdcp')) { return }
  if ($r.Returned -lt $L.DISP_HDCP.Size) {                     # 出参长度不够：回错，不静默补零出半截
    Out-Line ("ERROR: hdcp: the driver wrote {0} bytes (out args_size), rkgpu_disp_hdcp is {1}" -f $r.Returned, $L.DISP_HDCP.Size)
    Set-Exit 2; return
  }
  $d = Read-Struct $r.Output 0 'DISP_HDCP'
  Out-Line (Get-DispHdcpText $d)
  $script:Data = $d
}

# 0xE07 VIDEO_PROBE（视频平台诊断）：按需为 vdec0、AV1、编码核、VDPU121 或 rkjpegd 上电／下电。管理级 + Level 2、KMDF 计数风格
# （入 8 = rkgpu_esc_video_probe_in、出 1196 = rkgpu_esc_video_probe_out）。[unit] 缺省 0 = vdec0，1 = vdec1，2 = AV1，
# 3 = 编码核 0，4 = 编码核 1，5 = VDPU121，6 = rkjpegd。
# 单元 0：模式 0 上电后立即下电，不访问 vdec0 的寄存器；模式 1 在上电与下电之间读产品号与两组 IOMMU 的各五个
# 寄存器（11 个，寄存器表见 docs/video/iommu/rk-iommu/README.md 的"只读探测"）；模式 2 在读数之前加软复位与经
# 复位线的硬复位（硬复位之后打开两组分页），读数之后关闭分页再下电。单元 2：模式 0 先执行 vdec0 的上电序列再
# 执行 AV1 的，随即反序下电；模式 1 在 AV1 上电之后读 swreg0、swreg1 与 VSI 的 0x384、0x388、0x380（只读 Linux
# 在同一状态下读过的寄存器，表见 driver/video_av1_calc.h 的 RkgVidAv1ProbeReadOff）；模式 2 对单元 0 与单元 2
# 都已接入，单元 2 先做 AV1 复位与 VSI 分页的关闭再打开，读数之后关闭 VSI 分页再下电。单元 3、4：模式 0 只执行
# 上电表、随即反序下电（单元 4 先核 0 再核 1，下电反序），不访问编码窗口；模式 1 在"能否访问编码核"判定通过之后
# 读编码核的 0x000、0x02C 与两组 IOMMU 的 DTE_ADDR、STATUS（表见 driver/video_venc_calc.h 的
# RkgVidVencProbeReadOff）；模式 2 先做编码核的软复位、用设备级空页目录打开两组分页，读数之后关闭两组分页再下电。
# 单元 1（vdec1）：探测经 VDPU 公共段的取放上电（driver/video_vdec1_hw.c 的探测体），不夹在 vdec0 的上下电之间；
# 模式 0 取公共段 → vdec1 上电表 → 立即下电 → 放公共段，不访问 vdec1 的窗口；模式 1 在两者之间做"能否访问 vdec1"
# 判定并读产品号与两组 IOMMU 的 DTE_ADDR、STATUS（与单元 0 同一张读数表，换 vdec1 的窗口 0xFDC48000）；模式 2 在
# 判定与读数之间加 vdec1 的软复位与用设备级空页目录打开两组分页，读数之后关闭两组分页再下电。视频单元任一在运行
# 时（vdec0 的上电链已上电，或 vdec1 已由自己的上电链上电）按 STATUS_DEVICE_BUSY 拒绝。单元 5（VDPU121）：探测经
# VDPU 公共段与低速段的取放上电（RkgVidVdpuGet / RkgVidVdpuLowGet），模式 0 不访问窗口；模式 1 读 0x4DC、0x4E8、
# 0x500、强制复位之前的 IOMMU 四个寄存器与清缓存寄存器 0xC10（读 0xC10 之前写一行 D 并落盘）；模式 2 先读通路核对表，
# 再强制复位并打开一组分页，记下强制复位的长轮询读次数，读打开分页之后的四个寄存器、软复位前后的 DTE_ADDR 与 0x4E8
# 的 10 次读，关闭分页再下电。视频单元任一在运行时按 STATUS_DEVICE_BUSY 拒绝。单元 6（rkjpegd）：探测经 VDPU 公共段
# 的取放上电（RkgVidVdpuGet / RkgVidVdpuPut），模式 0 不访问窗口；模式 1 读 0x000、0x004、0x09C 与强制复位之前的
# IOMMU 四个寄存器（第一笔读之前写一行 D 并落盘）；模式 2 先读 0x000 做通路核对，再强制复位并打开一组分页，记下强制
# 复位的长轮询读次数，读打开分页之后的四个寄存器、逐笔做软复位并在之后每 1 µs 读一次 0x004 共 10 次，读软复位前后的
# DTE_ADDR 与软复位之后的 STATUS，关闭分页再下电。视频单元任一在运行时按 STATUS_DEVICE_BUSY 拒绝。
# [count] 次连续执行，
# 任一次 Result 不为 0 停止循环；每次一行结果，第一次与失败的那一次另解三份 vdec0 快照、三份 AV1 快照、
# 三份编码 CRU 快照、三份 vdec1 快照（有读数才打）与模式 1 的读数；单元 5 另解 VDPU121 段、单元 6 另解 rkjpegd 段
# （有读数才打）；结束一行汇总。快照解码只解判定用
# 得到的位：vdec0 的三个电源域（vcodec 按 PWR/STATUS 的 bit2、vdpu 按 REPAIR bit9 与 PWR bit10、rkvdec0 按
# REPAIR bit7 与 PWR bit8，口径同 driver/video_calc.h 的 RkgVidPdState）、AV1 与 vdpu（按 REPAIR 与 PWR 的位，
# 口径同 driver/video_av1_calc.h 的判定）、vdec1 的 rkvdec1 与 vdpu（按 REPAIR 的 bit8、bit9 与 PWR 的 bit9、
# bit10，口径同 driver/video_vdec1_calc.h 的判定）、门控与复位寄存器原值、GPLL 的频率（24 MHz × m / p >> s，
# 取整到 MHz）；一行全 0 的快照是"没有执行到"，照 driver/video_hw.c 的口径打 (not captured)。结构与常量的核对
# 在两处：test/core/test_vid_diag.c 的 VID-PLAT-DIAG 组按头文件核出参偏移与快照平铺顺序；tools\check-abi.ps1 把本脚本
# 登记的结构、常量与 IOCTL 码同 driver 的头文件逐项对照。
function Get-VidPdText([uint32]$repair, [uint32]$pwr, [uint32]$status) {
  # 三个域的状态，口径同 driver/video_calc.h 的 RkgVidPdState：
  # vcodec 没有 repair 位：PWR bit2 与 STATUS bit2 一致时 1 = 已断电、0 = 已上电，不一致 = 过渡中；
  # vdpu / rkvdec0 有 repair 位：REPAIR 位为 1 = 已上电；为 0 时 PWR 位 1 = 已断电、0 = 过渡中
  $vc = if ((($pwr -shr 2) -band 1) -eq (($status -shr 2) -band 1)) {
          if ((($status -shr 2) -band 1) -eq 1) { 'off' } else { 'on' }
        } else { 'trans' }
  $vdpu = if ((($repair -shr 9) -band 1) -eq 1) { 'on' } elseif ((($pwr -shr 10) -band 1) -eq 1) { 'off' } else { 'trans' }
  $rkvdec0 = if ((($repair -shr 7) -band 1) -eq 1) { 'on' } elseif ((($pwr -shr 8) -band 1) -eq 1) { 'off' } else { 'trans' }
  return ('vcodec {0}, vdpu {1}, rkvdec0 {2}' -f $vc, $vdpu, $rkvdec0)
}

function Get-VidSnapRowText([uint32[]]$s) {
  # $s 是一行快照的 23 个寄存器（RKG_VID_SNAP 平铺顺序）：[3] PWR 0x14C、[4] STATUS 0x180、[8] REPAIR 0x290、
  # [14][15][16] 门控三份、[17][18] 复位两份、[19][20][21] GPLL CON0/1/2
  if (@($s | Where-Object { $_ -ne 0 }).Count -eq 0) { return '(not captured)' }
  $m = [uint64]($s[19] -band 0x3FF); $p = [uint64]($s[20] -band 0x3F); $sh = [int](($s[20] -shr 6) -band 7)
  $khz = if ($p -eq 0) { [uint64]0 } else { [uint64]([math]::Floor(24000 * $m / $p)) -shr $sh }
  return ('{0}; gate40 0x{1:x3} gate44 0x{2:x3} gate45 0x{3:x3}; rst40 0x{4:x} rst44 0x{5:x}; gpll {6} MHz' -f `
    (Get-VidPdText $s[8] $s[3] $s[4]), ([uint64]$s[14] -band 0x3FF), ([uint64]$s[15] -band 0xFFFF), ([uint64]$s[16] -band 0x1FF), `
    ([uint64]$s[17] -band 0x3FF), ([uint64]$s[18] -band 0x7F), ([uint64](($khz + 500) / 1000)))
}

function Get-VidMmuStatusText([uint32]$v) {
  # 两组 IOMMU 的 STATUS 各状态位（docs/video/iommu/rk-iommu/platform.md 的表，主线 rockchip-iommu.c 同名位）：
  # bit0 分页已打开、bit1 有未处理的页错误、bit2 已停顿、bit3 空闲、bit4 重放缓冲为空、bit5 页错误由写引起、
  # bit31 未停顿；6～30 位表里没有，置位时按剩余位另加 +0x<十六进制>
  $names = @('paging', 'fault', 'stall', 'idle', 'replay-empty', 'fault-write')
  $parts = @()
  for ($b = 0; $b -lt 6; $b++) { if ((($v -shr $b) -band 1) -eq 1) { $parts += $names[$b] } }
  if ((($v -shr 31) -band 1) -eq 1) { $parts += 'stall-not-active' }
  $rest = [uint32]($v -band 0x7FFFFF80)
  if ($rest -ne 0) { $parts += ('+0x{0:x}' -f $rest) }
  if ($parts.Count -eq 0) { return '-' }
  return ($parts -join '|')
}

function Get-VidStageText([uint32]$v) {
  # 出参 FailStage 的取值（driver/rk3588gpu_wddm.h 的 RKGPU_VID_PROBE_STAGE_*，含义见
  # docs/video/platform/diagnostics/reference.md 的出参表）。表外的值照旧打数字
  $names = @('none', 'power-on check', 'power-on sequence', 'access check', 'read', 'power-off sequence',
             'rollback', 'reset', 'iommu', 'av1 power-on check', 'av1 power-on sequence', 'av1 access check',
             'av1 read', 'av1 power-off sequence', 'av1 rollback', 'av1 reset', 'av1 iommu',
             'venc power-on check', 'venc power-on sequence', 'venc core 1 power-on check',
             'venc core 1 power-on sequence', 'venc access check', 'venc read', 'venc core 1 power-off sequence',
             'venc power-off sequence', 'venc rollback', 'vdec1 vdpu power-on check', 'vdec1 vdpu power-on sequence',
             'vdec1 vdpu rollback', 'vdec1 vdpu power-off sequence', 'vdec1 power-on check', 'vdec1 power-on sequence',
             'vdec1 rollback', 'vdec1 access check', 'vdec1 reset', 'vdec1 iommu', 'vdec1 read',
             'vdec1 power-off sequence', 'vdp121 vdpu power-on check', 'vdp121 vdpu power-on sequence',
             'vdp121 vdpu rollback', 'vdp121 vdpu power-off sequence', 'vdp121 low-speed get', 'vdp121 low-speed put',
             'vdp121 power-on check', 'vdp121 power-on sequence', 'vdp121 rollback', 'vdp121 access check',
             'vdp121 guard', 'vdp121 iommu', 'vdp121 power-off sequence',
             'jpegd vdpu power-on check', 'jpegd vdpu power-on sequence', 'jpegd vdpu rollback',
             'jpegd vdpu power-off sequence', 'jpegd power-on check', 'jpegd power-on sequence', 'jpegd rollback',
             'jpegd access check', 'jpegd path check', 'jpegd iommu', 'jpegd power-off sequence',
             'jpege vdpu power-on check', 'jpege vdpu power-on sequence', 'jpege vdpu rollback',
             'jpege vdpu power-off sequence', 'jpege low-speed get', 'jpege low-speed put',
             'jpege power-on check', 'jpege power-on sequence', 'jpege rollback', 'jpege access check',
             'jpege guard', 'jpege iommu', 'jpege power-off sequence',
             'rga3 vdpu power-on check', 'rga3 vdpu power-on sequence', 'rga3 vdpu rollback',
             'rga3 vdpu power-off sequence', 'rga3 power-on check', 'rga3 power-on sequence', 'rga3 rollback',
             'rga3 access check', 'rga3 path check', 'rga3 iommu', 'rga3 power-off sequence',
             'iep2 vdpu power-on check', 'iep2 vdpu power-on sequence', 'iep2 vdpu rollback',
             'iep2 vdpu power-off sequence', 'iep2 low-speed get', 'iep2 low-speed put',
             'iep2 power-on check', 'iep2 power-on sequence', 'iep2 rollback', 'iep2 access check',
             'iep2 path check', 'iep2 iommu', 'iep2 power-off sequence')
  if ($v -lt $names.Count) { return $names[$v] }
  return 'unknown'
}

function Get-VidAv1StateText([uint32]$repair, [uint32]$pwr) {
  # PD_AV1 与 PD_VDPU 的状态，口径同 driver/video_av1_calc.h 的 RKG_VID_AV1_CANPOWERON 判定用的位：
  # 两个域都有 repair 位：REPAIR 位为 1 = 已上电；为 0 时 PWR 位 1 = 已断电、0 = 过渡中
  # （PD_AV1：0x290 bit11 与 0x14C bit12；PD_VDPU：0x290 bit9 与 0x14C bit10）
  $av1 = if ((($repair -shr 11) -band 1) -eq 1) { 'on' } elseif ((($pwr -shr 12) -band 1) -eq 1) { 'off' } else { 'trans' }
  $vdpu = if ((($repair -shr 9) -band 1) -eq 1) { 'on' } elseif ((($pwr -shr 10) -band 1) -eq 1) { 'off' } else { 'trans' }
  return ('av1 {0}, vdpu {1}' -f $av1, $vdpu)
}

function Get-VidAv1SnapRowText([uint32[]]$s) {
  # $s 是一行 AV1 快照的 17 个寄存器（RKG_VID_AV1_SNAP 平铺顺序）：[3] PWR 0x14C、[8] REPAIR 0x290、
  # [9] SEL163、[10] GATE44、[11] GATE68、[12] RST68、[13][14][15] GPLL CON0/1/2
  if (@($s | Where-Object { $_ -ne 0 }).Count -eq 0) { return '(not captured)' }
  $m = [uint64]($s[13] -band 0x3FF); $p = [uint64]($s[14] -band 0x3F); $sh = [int](($s[14] -shr 6) -band 7)
  $khz = if ($p -eq 0) { [uint64]0 } else { [uint64]([math]::Floor(24000 * $m / $p)) -shr $sh }
  return ('{0}; sel163 0x{1:x3} gate44 0x{2:x4} gate68 0x{3:x2} rst68 0x{4:x2}; gpll {5} MHz' -f `
    (Get-VidAv1StateText $s[8] $s[3]), ([uint64]$s[9] -band 0x1FF), ([uint64]$s[10] -band 0xFFFF), `
    ([uint64]$s[11] -band 0x3F), ([uint64]$s[12] -band 0x3F), ([uint64](($khz + 500) / 1000)))
}

function Get-VidVencCruRowText([uint32[]]$s) {
  # $s 是一行编码 CRU 快照的 6 个寄存器（RKG_VID_VENC_SNAP 的声明顺序，driver/video_venc_calc.h 的
  # RkgVidVencCruFlatten）：[0] CLKSEL_CON(102)、[1] CLKSEL_CON(104)、[2] GATE_CON(47)、[3] GATE_CON(48)、
  # [4] SOFTRST_CON(47)、[5] SOFTRST_CON(48)。选源与分频的低 16 位全打，门控与复位的低 7 位全打
  if (@($s | Where-Object { $_ -ne 0 }).Count -eq 0) { return '(not captured)' }
  return ('sel102 0x{0:x4} sel104 0x{1:x4}; gate47 0x{2:x2} gate48 0x{3:x2}; rst47 0x{4:x2} rst48 0x{5:x2}' -f `
    ([uint64]$s[0] -band 0xFFFF), ([uint64]$s[1] -band 0xFFFF), ([uint64]$s[2] -band 0x7F), `
    ([uint64]$s[3] -band 0x7F), ([uint64]$s[4] -band 0x7F), ([uint64]$s[5] -band 0x7F))
}

function Get-VidVdec1SnapRowText([uint32[]]$s) {
  # $s 是一行 vdec1 快照的 17 个寄存器（RKG_VID_VDEC1_SNAP 平铺顺序，driver/video_vdec1_calc.h 的
  # RkgVidVdec1SnapFlatten）：[3] PWR 0x14C、[8] REPAIR 0x290、[9] SEL93、[10] SEL94、[11] GATE41、[12] RST41、
  # [13][14][15] GPLL CON0/1/2。电源域打 rkvdec1 与 vdpu（按 REPAIR 的 bit8、bit9 与 PWR 的 bit9、bit10，
  # 口径同 driver/video_vdec1_calc.h 的判定）；两个选源寄存器按写使能盖住的全字段位宽打，门控九位、复位线
  # bit2～bit8（掩码 0x1FC）的原值，GPLL 频率取整到 MHz
  if (@($s | Where-Object { $_ -ne 0 }).Count -eq 0) { return '(not captured)' }
  $m = [uint64]($s[13] -band 0x3FF); $p = [uint64]($s[14] -band 0x3F); $sh = [int](($s[14] -shr 6) -band 7)
  $khz = if ($p -eq 0) { [uint64]0 } else { [uint64]([math]::Floor(24000 * $m / $p)) -shr $sh }
  $rkvdec1 = if ((($s[8] -shr 8) -band 1) -eq 1) { 'on' } elseif ((($s[3] -shr 9) -band 1) -eq 1) { 'off' } else { 'trans' }
  $vdpu = if ((($s[8] -shr 9) -band 1) -eq 1) { 'on' } elseif ((($s[3] -shr 10) -band 1) -eq 1) { 'off' } else { 'trans' }
  return ('rkvdec1 {0}, vdpu {1}; sel93 0x{2:x4} sel94 0x{3:x4}; gate41 0x{4:x3} rst41 0x{5:x3}; gpll {6} MHz' -f `
    $rkvdec1, $vdpu, ([uint64]$s[9] -band 0x7FFF), ([uint64]$s[10] -band 0x1FFF), ([uint64]$s[11] -band 0x1FF), `
    ([uint64]$s[12] -band 0x1FC), ([uint64](($khz + 500) / 1000)))
}

function Get-VidV121Rows([uint32[]]$s) {
  # $s 是 VDPU121 段的 43 个字（版本 5 追加，相对段首的偏移 +0..+168，见 driver/rk3588gpu_wddm.h §16d）：
  # [0..17] 三组 CRU 读数（每组 6 个：sel98、sel99、gate44、gate45、rst44、rst45）、[18..20] B1（0x4DC、0x4E8、
  # 0x500）、[21..24] 强制复位之前的 IOMMU 四个（DTE_ADDR、STATUS、INT_MASK、AUTO_GATING）、[25..28] 打开分页之后
  # 的同四个、[29..38] 软复位的 10 次读（0x4E8）、[39][40] 软复位前后的 DTE_ADDR、[41] 强制复位的长轮询读次数、
  # [42] 清缓存寄存器 0xC10。整段全 0 是"没有执行到"，打 (not captured)
  if (@($s | Where-Object { $_ -ne 0 }).Count -eq 0) { return @('(not captured)') }
  $rows = @()
  $phases = @('pre', 'up', 'down')
  for ($ph = 0; $ph -lt 3; $ph++) {
    $b = $ph * 6
    $rows += ('  vdp121 cru {0}: sel98 0x{1:x8} sel99 0x{2:x8} gate44 0x{3:x8} gate45 0x{4:x8} rst44 0x{5:x8} rst45 0x{6:x8}' -f `
      $phases[$ph], [uint32]$s[$b], [uint32]$s[$b + 1], [uint32]$s[$b + 2], [uint32]$s[$b + 3], [uint32]$s[$b + 4], [uint32]$s[$b + 5])
  }
  $rows += ('  vdp121 b1: int 0x{0:x8} soft 0x{1:x8} strm 0x{2:x8}' -f `
    [uint32]$s[18], [uint32]$s[19], [uint32]$s[20])
  $rows += ('  vdp121 mmu before force reset: dte 0x{0:x8} status 0x{1:x8} int_mask 0x{2:x8} gating 0x{3:x8}' -f `
    [uint32]$s[21], [uint32]$s[22], [uint32]$s[23], [uint32]$s[24])
  $rows += ('  vdp121 mmu open: dte 0x{0:x8} status 0x{1:x8} int_mask 0x{2:x8} gating 0x{3:x8}' -f `
    [uint32]$s[25], [uint32]$s[26], [uint32]$s[27], [uint32]$s[28])
  $reads = @(for ($i = 29; $i -le 38; $i++) { '0x{0:x8}' -f [uint32]$s[$i] })
  $rows += ('  vdp121 soft reset reads: ' + ($reads -join ' '))
  $rows += ('  vdp121 dte pre soft reset 0x{0:x8} post soft reset 0x{1:x8}; force reset polls {2}; clr cache 0x{3:x8}' -f `
    [uint32]$s[39], [uint32]$s[40], [uint32]$s[41], [uint32]$s[42])
  return $rows
}

function Get-VidJpgdRows([uint32[]]$s) {
  # $s 是 rkjpegd 段的 43 个字（版本 6 追加，相对段首的偏移 +0..+168，见 driver/rk3588gpu_wddm.h §16d）：
  # [0..17] 三组 CRU 读数（每组 6 个：sel98、sel99、gate44、gate45、rst44、rst45）、[18..20] B5（0x000、0x004、
  # 0x09C）、[21..24] 强制复位之前的 IOMMU 四个（DTE_ADDR、STATUS、INT_MASK、AUTO_GATING）、[25..28] 打开分页之后
  # 的同四个、[29..38] 软复位的 10 次读（0x004）、[39][40] 软复位前后的 DTE_ADDR、[41] 软复位之后的 STATUS、
  # [42] 强制复位的长轮询读次数。整段全 0 是"没有执行到"，打 (not captured)
  if (@($s | Where-Object { $_ -ne 0 }).Count -eq 0) { return @('(not captured)') }
  $rows = @()
  $phases = @('pre', 'up', 'down')
  for ($ph = 0; $ph -lt 3; $ph++) {
    $b = $ph * 6
    $rows += ('  jpegd cru {0}: sel98 0x{1:x8} sel99 0x{2:x8} gate44 0x{3:x8} gate45 0x{4:x8} rst44 0x{5:x8} rst45 0x{6:x8}' -f `
      $phases[$ph], [uint32]$s[$b], [uint32]$s[$b + 1], [uint32]$s[$b + 2], [uint32]$s[$b + 3], [uint32]$s[$b + 4], [uint32]$s[$b + 5])
  }
  $rows += ('  jpegd b5: id 0x{0:x8} int 0x{1:x8} perf 0x{2:x8}' -f `
    [uint32]$s[18], [uint32]$s[19], [uint32]$s[20])
  $rows += ('  jpegd mmu before force reset: dte 0x{0:x8} status 0x{1:x8} int_mask 0x{2:x8} gating 0x{3:x8}' -f `
    [uint32]$s[21], [uint32]$s[22], [uint32]$s[23], [uint32]$s[24])
  $rows += ('  jpegd mmu open: dte 0x{0:x8} status 0x{1:x8} int_mask 0x{2:x8} gating 0x{3:x8}' -f `
    [uint32]$s[25], [uint32]$s[26], [uint32]$s[27], [uint32]$s[28])
  $reads = @(for ($i = 29; $i -le 38; $i++) { '0x{0:x8}' -f [uint32]$s[$i] })
  $rows += ('  jpegd soft reset reads: ' + ($reads -join ' '))
  $rows += ('  jpegd dte pre soft reset 0x{0:x8} post soft reset 0x{1:x8}; mmu status 0x{2:x8}; force reset polls {3}' -f `
    [uint32]$s[39], [uint32]$s[40], [uint32]$s[41], [uint32]$s[42])
  return $rows
}

function Get-VidJpeRows([uint32]$mask, $jpe) {  # $mask 是 JpeCoreMask（Parameters\VideoJpegeCores 换算后的四位），$jpe 是 Jpe[4]（每核 26 个字段，版本 7 追加，
  # 见 driver/rk3588gpu_wddm.h §16d 与 vjk_ref.py 第 8 节）。只打印选中的核：未选中的核一笔寄存器都没读。
  # 三组 CRU 读数在段首（Common、Low、End），这里只打每核的上下电之后那一组与读数
  if ($mask -eq 0) { return @('  jpe core mask 0x0 (no core selected)') }
  $rows = @(('  jpe core mask 0x{0:x}' -f $mask))
  for ($n = 0; $n -lt 4; $n++) {
    if ((($mask -shr $n) -band 1) -eq 0) { continue }
    $c = $jpe[$n]
    $rows += ('  jpe core {0} cru up: sel98 0x{1:x8} gate44 0x{2:x8} gate45 0x{3:x8} rst44 0x{4:x8} rst45 0x{5:x8}' -f `
      $n, [uint32]$c.CruUpClksel98, [uint32]$c.CruUpGate44, [uint32]$c.CruUpGate45, [uint32]$c.CruUpRst44, [uint32]$c.CruUpRst45)
    $rows += ('  jpe core {0} cru down: sel98 0x{1:x8} gate44 0x{2:x8} gate45 0x{3:x8} rst44 0x{4:x8} rst45 0x{5:x8}' -f `
      $n, [uint32]$c.CruDownClksel98, [uint32]$c.CruDownGate44, [uint32]$c.CruDownGate45, [uint32]$c.CruDownRst44, [uint32]$c.CruDownRst45)
    $rows += ('  jpe core {0} b1: int 0x{1:x8} enc 0x{2:x8} strm 0x{3:x8}' -f `
      $n, [uint32]$c.IntStatus, [uint32]$c.EncCtrl, [uint32]$c.StrmLimit)
    $rows += ('  jpe core {0} mmu before force reset: dte 0x{1:x8} status 0x{2:x8} int_mask 0x{3:x8} gating 0x{4:x8}' -f `
      $n, [uint32]$c.MmuPreDte, [uint32]$c.MmuPreStatus, [uint32]$c.MmuPreIntMask, [uint32]$c.MmuPreAutoGating)
    $rows += ('  jpe core {0} mmu open: dte 0x{1:x8} status 0x{2:x8} int_mask 0x{3:x8} gating 0x{4:x8}' -f `
      $n, [uint32]$c.MmuOnDte, [uint32]$c.MmuOnStatus, [uint32]$c.MmuOnIntMask, [uint32]$c.MmuOnAutoGating)
    $rows += ('  jpe core {0} reset: polls {1}; dte pre 0x{2:x8} post 0x{3:x8}; status 0x{4:x8}' -f `
      $n, [uint32]$c.ForceResetPolls, [uint32]$c.DtePreRst, [uint32]$c.DtePostRst, [uint32]$c.StatusPostRst)
    $rows += ('  jpe core {0} clr cache 0x{1:x8}' -f $n, [uint32]$c.ClrCache)
  }
  return $rows
}

function Get-VidRgaRows([uint32]$mask, $rga) {
  # $mask 是 RgaCoreMask（Parameters\VideoRgaCores 换算后的两位），$rga 是 Rga[2]（每核 40 个字段，版本 8 追加，
  # 见 driver/rk3588gpu_wddm.h §16d）。只打印选中的核：未选中的核一笔寄存器都没读。三组六项 CRU 快照在每核的段内
  if ($mask -eq 0) { return @('  rga core mask 0x0 (no core selected)') }
  $rows = @(('  rga core mask 0x{0:x}' -f $mask))
  for ($n = 0; $n -lt 2; $n++) {
    if ((($mask -shr $n) -band 1) -eq 0) { continue }
    $c = $rga[$n]
    $path = switch ([uint32]$c.Path) { 0 { 'full' } 1 { 'firmware-on' } 0xFF { 'not powered' } default { '?' } }
    $rows += ('  rga core {0} path: {1} (0x{2:x})' -f $n, $path, [uint32]$c.Path)
    $names = @('sel100', 'sel174', 'gate45', 'gate76', 'rst45', 'rst76')
    foreach ($ph in @('pre', 'up', 'down')) {
      $arr = if ($ph -eq 'pre') { $c.CruPre } elseif ($ph -eq 'up') { $c.CruUp } else { $c.CruDown }
      $vals = @()
      for ($k = 0; $k -lt 6; $k++) { $vals += ('{0} 0x{1:x8}' -f $names[$k], [uint32]($arr[$k])) }
      $rows += ('  rga core {0} cru {1}: {2}' -f $n, $ph, ($vals -join ' '))
    }
    $rows += ('  rga core {0} window: sys 0x{1:x8} version 0x{2:x8} int_raw 0x{3:x8} ro_srst 0x{4:x8} status0 ' -f `
      $n, [uint32]$c.SysCtrl, [uint32]$c.Version, [uint32]$c.IntRaw, [uint32]$c.RoSrst)
    $rows += ('  rga core {0} window: status0 0x{1:x8} cmd_state 0x{2:x8}' -f $n, [uint32]$c.Status0,
      [uint32]$c.CmdState)
    $rows += ('  rga core {0} mmu before force reset: dte 0x{1:x8} status 0x{2:x8} int_mask 0x{3:x8} gating 0x{4:x8}' -f `
      $n, [uint32]$c.MmuPreDte, [uint32]$c.MmuPreStatus, [uint32]$c.MmuPreIntMask, [uint32]$c.MmuPreAutoGating)
    $rows += ('  rga core {0} mmu open: dte 0x{1:x8} status 0x{2:x8} int_mask 0x{3:x8} gating 0x{4:x8}' -f `
      $n, [uint32]$c.MmuOnDte, [uint32]$c.MmuOnStatus, [uint32]$c.MmuOnIntMask, [uint32]$c.MmuOnAutoGating)
    $rows += ('  rga core {0} reset: polls {1}; dte pre 0x{2:x8} post 0x{3:x8}; status 0x{4:x8}; version 0x{5:x8}' -f `
      $n, [uint32]$c.ForceResetPolls, [uint32]$c.DtePreRst, [uint32]$c.DtePostRst, [uint32]$c.StatusPostRst,
      [uint32]$c.VerPostRst)
    if (([uint32]$c.FailStage -ne 0) -or ([uint32]$c.FailStep -ne 0)) {
      $rows += ('  rga core {0} failed: stage {1} ({2}) step {3}' -f $n, [uint32]$c.FailStage,
        (Get-VidStageText ([uint32]$c.FailStage)), [uint32]$c.FailStep)
    }
  }
  return $rows
}

function Get-VidIep2Rows($c) {
  # $c 是 IEP2 段（46 个字段，版本 9 追加，见 driver/rk3588gpu_wddm.h §16d）。三组六项 CRU 快照各六项；窗口的五个
  # 读数；强制复位之前与打开分页之后的 IOMMU 各四个；强制复位的读次数、软复位的轮询次数与结果；软复位前后与 CRU
  # 复位之后的读数。Path 为 0 是"没有上电"，整段全 0 是"没有执行到"
  $rows = @()
  $path = switch ([uint32]$c.Path) { 0 { 'not powered' } 1 { 'powered' } default { '?' } }
  $rows += ('  iep2 path: {0} (0x{1:x})' -f $path, [uint32]$c.Path)
  $names = @('sel98', 'sel99', 'gate44', 'gate45', 'rst44', 'rst45')
  foreach ($ph in @('pre', 'up', 'down')) {
    $arr = if ($ph -eq 'pre') { $c.CruPre } elseif ($ph -eq 'up') { $c.CruUp } else { $c.CruDown }
    $vals = @()
    for ($k = 0; $k -lt 6; $k++) { $vals += ('{0} 0x{1:x8}' -f $names[$k], [uint32]($arr[$k])) }
    $rows += ('  iep2 cru {0}: {1}' -f $ph, ($vals -join ' '))
  }
  $rows += ('  iep2 window: work 0x{0:x8} status 0x{1:x8} int_sts 0x{2:x8} int_raw 0x{3:x8} version 0x{4:x8}' -f `
    [uint32]$c.WorkMode, [uint32]$c.Status, [uint32]$c.IntSts, [uint32]$c.IntRaw, [uint32]$c.Version)
  $rows += ('  iep2 mmu before force reset: dte 0x{0:x8} status 0x{1:x8} int_mask 0x{2:x8} gating 0x{3:x8}' -f `
    [uint32]$c.MmuPreDte, [uint32]$c.MmuPreStatus, [uint32]$c.MmuPreIntMask, [uint32]$c.MmuPreAutoGating)
  $rows += ('  iep2 mmu open: dte 0x{0:x8} status 0x{1:x8} int_mask 0x{2:x8} gating 0x{3:x8}' -f `
    [uint32]$c.MmuOnDte, [uint32]$c.MmuOnStatus, [uint32]$c.MmuOnIntMask, [uint32]$c.MmuOnAutoGating)
  $rows += ('  iep2 force reset polls {0}; soft reset polls {1} ok {2}' -f [uint32]$c.ForceResetPolls,
    [uint32]$c.SoftPolls, [uint32]$c.SoftOk)
  $rows += ('  iep2 soft reset: status 0x{0:x8} -> 0x{1:x8}; dte 0x{2:x8} -> 0x{3:x8}; mmu status 0x{4:x8}' -f `
    [uint32]$c.StatusPreSoftRst, [uint32]$c.StatusPostSoftRst, [uint32]$c.DtePreSoftRst,
    [uint32]$c.DtePostSoftRst, [uint32]$c.MmuStatusPostSoftRst)
  $rows += ('  iep2 cru reset: dte 0x{0:x8}; mmu status 0x{1:x8}; version 0x{2:x8}' -f `
    [uint32]$c.DtePostRst, [uint32]$c.StatusPostRst, [uint32]$c.VerPostRst)
  if (([uint32]$c.FailStage -ne 0) -or ([uint32]$c.FailStep -ne 0)) {
    $rows += ('  iep2 failed: stage {0} ({1}) step {2}' -f [uint32]$c.FailStage,
      (Get-VidStageText ([uint32]$c.FailStage)), [uint32]$c.FailStep)
  }
  return $rows
}

# 0xE11 VIDEO_UNITS（共享头 §16j）：每个视频单元的上电结论与电源状态。公开级、只读，字段全部取自驱动的记录，
# 不读寄存器，因此设备在任何电源状态下都能查。按需上电之后，开机时一个单元都不上电是正常状态（判据据此判"没有
# 上电"）；跑一次 vdecprobe 之后对应的单元应当就绪并写出用时；空闲之后回"没有上电"。
$VideoUnitSteps = @{ 0 = 'none'; 1 = 'switch'; 2 = 'hardware scheduling'; 3 = 'prerequisite'; 4 = 'power-on chain'; 5 = 'state' }
function Get-VideoUnitStateText([uint32]$flags) {
  $parts = @()
  if ($flags -band 2) { $parts += 'ready' } elseif ($flags -band 1) { $parts += 'not ready' } else { $parts += 'no conclusion yet' }
  if ($flags -band 4) { $parts += 'powered' } else { $parts += 'not powered' }
  if (-not ($flags -band 8)) { $parts += 'switch off' }
  if ($flags -band 0x10) { $parts += 'broken' }
  return ($parts -join ', ')
}
function Invoke-CmdVideoUnits {
  if (-not (Test-EscapeOnly 'video units' 'VIDEO_UNITS')) { return }
  $r = Invoke-Gpu 'VIDEO_UNITS' $null $L.VIDEO_UNITS.Size
  if (-not (Test-IoOk $r 'video units')) { return }
  if ($r.Returned -lt $L.VIDEO_UNITS.Size) {
    Out-Line ("ERROR: video units: the driver wrote {0} bytes (out args_size), rkgpu_video_units_out is {1}" -f $r.Returned, $L.VIDEO_UNITS.Size)
    Set-Exit 2; return
  }
  $d = Read-Struct $r.Output 0 'VIDEO_UNITS'
  Out-Line 'video units: OK'
  Test-Expect 'size' $d.size $L.VIDEO_UNITS.Size "$($d.size)" -expText "$($L.VIDEO_UNITS.Size)"
  Test-Cond 'version' ([uint32]$d.version -eq 1) "$($d.version)" '1'
  Show-KV 'query' ("{0} ms after start, {1} unit(s), {2} powered, {3} ready" -f $d.query_ms, $d.unit_count, $d.powered, $d.ready)
  Show-KV 'table' ("{0} video node(s), {1} component(s), {2} reported, VideoRtpm {3}{4}" -f $d.nodes, $d.components,
    $d.reported, $d.rtpm_mode, $(if ([uint32]$d.switching -ne 0) { ', a switch is in progress' } else { '' }))
  for ($i = 0; $i -lt [Math]::Min([int]$d.unit_count, 14); $i++) {
    $u = $d.Unit[$i]
    $flags = [uint32]$u.flags
    $name = if ($u.name) { $u.name } else { '?' }
    $key = '{0} {1}' -f $i, $name
    if (($flags -band 1) -eq 0) {
      Show-KV $key ("no conclusion yet; {0}" -f (Get-VideoUnitStateText $flags))
      continue
    }
    $step = if ($VideoUnitSteps.ContainsKey([int]$u.step)) { $VideoUnitSteps[[int]$u.step] } else { '?' }
    $detail = if ($flags -band 2) {
      'ready in {0} ms' -f $u.elapsed_ms
    } else {
      'not ready: {0}{1} ({2} ms)' -f $step, $(if ([uint32]$u.chain_step -ne 0) { ' step ' + $u.chain_step } else { '' }), $u.elapsed_ms
    }
    $line = if ($u.line) { $u.line } else { '(no line recorded)' }
    Show-KV $key ("{0}; {1}; up {2}, down {3}, state {4}{5}; line: {6}" -f $detail, (Get-VideoUnitStateText $flags),
      $u.up_count, $u.down_count, $u.state,
      $(if ([uint32]$u.chain_step -ne 0) { ', expect 0x{0:x8} read 0x{1:x8}' -f $u.last_value, $u.last_read } else { '' }), $line)
  }
  $script:Data = $d
}

function Invoke-CmdVideo {
  $sub = (Get-Arg 0 'probe').ToLower()
  if ($sub -eq 'units') { Invoke-CmdVideoUnits; return }
  if ($sub -ne 'probe') { throw [Management.Automation.PSArgumentException]::new("video: expected probe or units, got '$sub'") }
  if (-not (Test-EscapeOnly 'video probe' 'VIDEO_PROBE')) { return }
  $mode = ConvertTo-Num (Get-Arg 1 'mode') 'mode' 0xFFFFFFFFu
  if ($mode -gt 2) { throw [Management.Automation.PSArgumentException]::new("video probe: mode must be 0, 1 or 2, got $mode") }
  $count = [uint32]1
  if ($Rest.Count -gt 2) { $count = ConvertTo-Num $Rest[2] 'count' 1000 }
  if ($count -lt 1 -or $count -gt 1000) { throw [Management.Automation.PSArgumentException]::new("video probe: count must be 1..1000, got $count") }
  $unit = [uint32]0                                            # 单元号：缺省 0 = vdec0，1 = vdec1，2 = AV1，3、4 = 编码核 0、1，5 = VDPU121，6 = rkjpegd，7 = VEPU121 四核，8 = RGA3 两核，9 = IEP2
  if ($Rest.Count -gt 3) { $unit = ConvertTo-Num $Rest[3] 'unit' 0xFFFFFFFFu }
  if ($unit -ne 0 -and $unit -ne 1 -and $unit -ne 2 -and $unit -ne 3 -and $unit -ne 4 -and $unit -ne 5 -and $unit -ne 6 -and $unit -ne 7 -and $unit -ne 8 -and $unit -ne 9) {
    throw [Management.Automation.PSArgumentException]::new("video probe: unit must be 0, 1, 2, 3, 4, 5, 6, 7, 8 or 9, got $unit")
  }
  $okRuns = 0; $runs = 0; $first = $null; $identical = $true
  for ($i = 1; $i -le $count; $i++) {
    $r = Invoke-Gpu 'VIDEO_PROBE' (New-Struct 'VIDEO_PROBE_IN' @{ unit = [uint32]$unit; mode = [uint32]$mode }) $L.VIDEO_PROBE_OUT.Size
    if (-not (Test-IoOk $r 'video probe')) { return }
    if ($r.Returned -lt $L.VIDEO_PROBE_OUT.Size) {             # 出参长度不够：回错，不静默补零出半截
      Out-Line ("ERROR: video probe: the driver wrote {0} bytes (out args_size), rkgpu_esc_video_probe_out is {1}" -f $r.Returned, $L.VIDEO_PROBE_OUT.Size)
      Set-Exit 2; return
    }
    $d = Read-Struct $r.Output 0 'VIDEO_PROBE_OUT'
    $runs++
    if ($null -eq $first) { $first = $d }
    else {
      # 模式 1 与 2 的读数 = 产品号与两组 IOMMU 共 11 个字（单元 2 时 Mmu[0][0..2] 是 VSI 的三个），各次之间逐字
      # 比较（模式 0 恒 0，汇总照写 n/a）
      if ([uint32]$first.HwId -ne [uint32]$d.HwId) { $identical = $false }
      $fMmu = [uint32[]]$first.Mmu; $dMmu = [uint32[]]$d.Mmu
      for ($k = 0; $k -lt 10; $k++) { if ($fMmu[$k] -ne $dMmu[$k]) { $identical = $false; break } }
      # 单元 7 的选核是每次探测都要读的：它变了就说明设置或换算变了，按"读数不同"报出；四个核的寄存器读数不逐字比
      if ($unit -eq 7 -and [uint32]$first.JpeCoreMask -ne [uint32]$d.JpeCoreMask) { $identical = $false }
      # 单元 8 同：选中的核变化按"读数不同"报出
      if ($unit -eq 8 -and [uint32]$first.RgaCoreMask -ne [uint32]$d.RgaCoreMask) { $identical = $false }
      # 单元 9 的读数在 IEP2 段里（HwId 与 Mmu 恒 0）：版本号变了按"读数不同"报出
      if ($unit -eq 9 -and [uint32]$first.Iep2.Version -ne [uint32]$d.Iep2.Version) { $identical = $false }
    }
    $res = [uint32]$d.Result
    $ok = ($res -eq 0)
    if ($ok) { $okRuns++ }
    # 单元 0 的行保持原样；单元 2 在 mode 前面带 unit 号
    $uTag = if ($unit -eq 0) { 'mode {0}' -f $mode } else { 'unit {0} mode {1}' -f $unit, $mode }
    $line = ('video probe {0}/{1} {2}: result 0x{3:x8} ({4}), elapsed {5} us' -f `
      $i, $count, $uTag, $res, $(if ($ok) { 'ok' } else { Get-NtName $res }), [uint32]$d.ElapsedUs)
    if (-not $ok) { $line += (', stage {0} ({1}) step {2}' -f [uint32]$d.FailStage, (Get-VidStageText ([uint32]$d.FailStage)), [uint32]$d.FailStep) }
    Out-Line $line
    if ($i -eq 1 -or -not $ok) {                               # 第一次与失败的那一次：快照与模式 1、2 的读数
      $snap = [uint32[]]$d.Snap
      Out-Line ('  before: ' + (Get-VidSnapRowText $snap[0..22]))
      Out-Line ('  on:     ' + (Get-VidSnapRowText $snap[23..45]))
      Out-Line ('  after:  ' + (Get-VidSnapRowText $snap[46..68]))
      $snapAv1 = [uint32[]]$d.SnapAv1
      if (@($snapAv1 | Where-Object { $_ -ne 0 }).Count -gt 0) {   # 单元 2 才填（单元 0 的探测全 0，不打）
        Out-Line ('  av1 before: ' + (Get-VidAv1SnapRowText $snapAv1[0..16]))
        Out-Line ('  av1 on:     ' + (Get-VidAv1SnapRowText $snapAv1[17..33]))
        Out-Line ('  av1 after:  ' + (Get-VidAv1SnapRowText $snapAv1[34..50]))
      }
      $snapVenc = [uint32[]]$d.SnapVenc
      if (@($snapVenc | Where-Object { $_ -ne 0 }).Count -gt 0) {   # 单元 3、4 才填（版本 3 追加的三行）
        Out-Line ('  venc before: ' + (Get-VidVencCruRowText $snapVenc[0..5]))
        Out-Line ('  venc on:     ' + (Get-VidVencCruRowText $snapVenc[6..11]))
        Out-Line ('  venc after:  ' + (Get-VidVencCruRowText $snapVenc[12..17]))
      }
      $snapVdec1 = [uint32[]]$d.SnapVdec1
      if (@($snapVdec1 | Where-Object { $_ -ne 0 }).Count -gt 0) {  # 单元 1 才填（版本 4 追加的三行）
        Out-Line ('  vdec1 before: ' + (Get-VidVdec1SnapRowText $snapVdec1[0..16]))
        Out-Line ('  vdec1 on:     ' + (Get-VidVdec1SnapRowText $snapVdec1[17..33]))
        Out-Line ('  vdec1 after:  ' + (Get-VidVdec1SnapRowText $snapVdec1[34..50]))
      }
      # 单元 5 的 VDPU121 段（版本 5 追加的 43 个字）：有读数才打，整段全 0 是"没有执行到"
      $v121 = @(
        [uint32]$d.V121CruPreClksel98, [uint32]$d.V121CruPreClksel99, [uint32]$d.V121CruPreGate44,
        [uint32]$d.V121CruPreGate45, [uint32]$d.V121CruPreRst44, [uint32]$d.V121CruPreRst45,
        [uint32]$d.V121CruUpClksel98, [uint32]$d.V121CruUpClksel99, [uint32]$d.V121CruUpGate44,
        [uint32]$d.V121CruUpGate45, [uint32]$d.V121CruUpRst44, [uint32]$d.V121CruUpRst45,
        [uint32]$d.V121CruDownClksel98, [uint32]$d.V121CruDownClksel99, [uint32]$d.V121CruDownGate44,
        [uint32]$d.V121CruDownGate45, [uint32]$d.V121CruDownRst44, [uint32]$d.V121CruDownRst45,
        [uint32]$d.V121IntStatus, [uint32]$d.V121SoftRst, [uint32]$d.V121StrmBase,
        [uint32]$d.V121MmuPreFrDte, [uint32]$d.V121MmuPreFrStatus, [uint32]$d.V121MmuPreFrIntMask,
        [uint32]$d.V121MmuPreFrAutoGating, [uint32]$d.V121MmuPostOnDte, [uint32]$d.V121MmuPostOnStatus,
        [uint32]$d.V121MmuPostOnIntMask, [uint32]$d.V121MmuPostOnAutoGating,
        [uint32]$d.V121SoftRstRead0, [uint32]$d.V121SoftRstRead1, [uint32]$d.V121SoftRstRead2,
        [uint32]$d.V121SoftRstRead3, [uint32]$d.V121SoftRstRead4, [uint32]$d.V121SoftRstRead5,
        [uint32]$d.V121SoftRstRead6, [uint32]$d.V121SoftRstRead7, [uint32]$d.V121SoftRstRead8,
        [uint32]$d.V121SoftRstRead9, [uint32]$d.V121DtePreSoftRst, [uint32]$d.V121DtePostSoftRst,
        [uint32]$d.V121ForceResetPolls, [uint32]$d.V121ClrCache)
      if (@($v121 | Where-Object { $_ -ne 0 }).Count -gt 0) {
        foreach ($row in (Get-VidV121Rows $v121)) { Out-Line $row }
      }
      # 单元 6 的 rkjpegd 段（版本 6 追加的 43 个字）：有读数才打，整段全 0 是"没有执行到"
      $jpgd = @(
        [uint32]$d.JpgdCruPreClksel98, [uint32]$d.JpgdCruPreClksel99, [uint32]$d.JpgdCruPreGate44,
        [uint32]$d.JpgdCruPreGate45, [uint32]$d.JpgdCruPreRst44, [uint32]$d.JpgdCruPreRst45,
        [uint32]$d.JpgdCruUpClksel98, [uint32]$d.JpgdCruUpClksel99, [uint32]$d.JpgdCruUpGate44,
        [uint32]$d.JpgdCruUpGate45, [uint32]$d.JpgdCruUpRst44, [uint32]$d.JpgdCruUpRst45,
        [uint32]$d.JpgdCruDownClksel98, [uint32]$d.JpgdCruDownClksel99, [uint32]$d.JpgdCruDownGate44,
        [uint32]$d.JpgdCruDownGate45, [uint32]$d.JpgdCruDownRst44, [uint32]$d.JpgdCruDownRst45,
        [uint32]$d.JpgdId, [uint32]$d.JpgdIntStatus, [uint32]$d.JpgdPerfCnt,
        [uint32]$d.JpgdMmuPreFrDte, [uint32]$d.JpgdMmuPreFrStatus, [uint32]$d.JpgdMmuPreFrIntMask,
        [uint32]$d.JpgdMmuPreFrAutoGating, [uint32]$d.JpgdMmuPostOnDte, [uint32]$d.JpgdMmuPostOnStatus,
        [uint32]$d.JpgdMmuPostOnIntMask, [uint32]$d.JpgdMmuPostOnAutoGating,
        [uint32]$d.JpgdSoftRstRead0, [uint32]$d.JpgdSoftRstRead1, [uint32]$d.JpgdSoftRstRead2,
        [uint32]$d.JpgdSoftRstRead3, [uint32]$d.JpgdSoftRstRead4, [uint32]$d.JpgdSoftRstRead5,
        [uint32]$d.JpgdSoftRstRead6, [uint32]$d.JpgdSoftRstRead7, [uint32]$d.JpgdSoftRstRead8,
        [uint32]$d.JpgdSoftRstRead9, [uint32]$d.JpgdDtePreSoftRst, [uint32]$d.JpgdDtePostSoftRst,
        [uint32]$d.JpgdMmuStatusPostSoftRst, [uint32]$d.JpgdForceResetPolls)
      if (@($jpgd | Where-Object { $_ -ne 0 }).Count -gt 0) {
        foreach ($row in (Get-VidJpgdRows $jpgd)) { Out-Line $row }
      }
      # 单元 7 的 VEPU121 段（版本 7 追加的 120 个字）：只有单元 7 会填；未选中的核不打印
      if ($unit -eq 7) {
        foreach ($row in (Get-VidJpeRows ([uint32]$d.JpeCoreMask) $d.Jpe)) { Out-Line $row }
      }
      # 单元 8 的 RGA3 段（版本 8 追加的 81 个字）：只有单元 8 会填；未选中的核不打印
      if ($unit -eq 8) {
        foreach ($row in (Get-VidRgaRows ([uint32]$d.RgaCoreMask) $d.Rga)) { Out-Line $row }
      }
      # 单元 9 的 IEP2 段（版本 9 追加的 46 个字）：只有单元 9 会填
      if ($unit -eq 9) {
        foreach ($row in (Get-VidIep2Rows $d.Iep2)) { Out-Line $row }
      }
      $mmu = [uint32[]]$d.Mmu
      # 读数不全为 0 才打（模式 0 与没有执行到的失败全 0）；HwId 为 0 的失败（读数判为无效）也要能看出其余读数
      if ([uint32]$d.HwId -ne 0 -or (@($mmu | Where-Object { $_ -ne 0 }).Count -gt 0)) {
        if ($unit -eq 2) {
          # 单元 2 的读数：HwId 是 AV1 的 swreg0，Mmu[0][0..2] 是 VSI 的 0x388、0x384、0x380（ctrl 的 bit0 是
          # 分页开关，板判据期望 0；int 与 pfa 原值，三个状态位的含义没有资料）
          $ctrl = [uint32]$mmu[0]
          Out-Line ('  av1 swreg0 0x{0:x8}' -f [uint32]$d.HwId)
          Out-Line ('  vsi ctrl 0x{0:x8} (paging {1}) int 0x{2:x8} pfa 0x{3:x8}' -f $ctrl, `
            $(if ((($ctrl -band 1) -eq 1)) { 'on' } else { 'off' }), [uint32]$mmu[1], [uint32]$mmu[2])
        } elseif ($unit -eq 1) {
          # 单元 1 的读数：HwId 是 vdec1 的产品号（function 段偏移 0，与 vdec0 同一布局，窗口 0xFDC48000），
          # Mmu[g][0] 与 Mmu[g][1] 是组 g 的 DTE_ADDR 与 STATUS（窗口 +0x700 与 +0x740，STATUS 按第 2 版的
          # 状态位解码，与单元 0 同一套）
          Out-Line ('  vdec1 id 0x{0:x8} (product 0x{1:x4})' -f [uint32]$d.HwId, ([uint32]$d.HwId -shr 16))
          for ($mm = 0; $mm -lt 2; $mm++) {
            $dte = [uint32]$mmu[($mm * 5)]
            $st = [uint32]$mmu[($mm * 5 + 1)]
            Out-Line ('  mmu{0} dte 0x{1:x8} status 0x{2:x8} ({3})' -f $mm, $dte, $st, (Get-VidMmuStatusText $st))
          }
        } elseif ($unit -eq 3 -or $unit -eq 4) {
          # 单元 3、4 的读数：HwId 是编码核的 0x000（ID 的字段编号还没有板上读数，只打原值），Mmu[g][0] 与
          # Mmu[g][1] 是组 g 的 DTE_ADDR 与 STATUS（STATUS 按第 2 版的状态位解码）
          Out-Line ('  venc{0} id 0x{1:x8}' -f $(if ($unit -eq 4) { 1 } else { 0 }), [uint32]$d.HwId)
          for ($mm = 0; $mm -lt 2; $mm++) {
            $dte = [uint32]$mmu[($mm * 5)]
            $st = [uint32]$mmu[($mm * 5 + 1)]
            Out-Line ('  mmu{0} dte 0x{1:x8} status 0x{2:x8} ({3})' -f $mm, $dte, $st, (Get-VidMmuStatusText $st))
          }
        } else {
          Out-Line ('  vdec0 id 0x{0:x8} (product 0x{1:x4})' -f [uint32]$d.HwId, ([uint32]$d.HwId -shr 16))
          for ($mm = 0; $mm -lt 2; $mm++) {
            $row = $mmu[($mm * 5)..($mm * 5 + 4)]
            # 命令参数的写法里 `[uint32]$row[1]` 会先取整行再转 uint32（参数模式），括号不能省
            Out-Line ('  mmu{0} dte 0x{1:x8} status 0x{2:x8} ({3}) pfa 0x{4:x8} int 0x{5:x8} gating 0x{6:x8}' -f `
              $mm, [uint32]$row[0], [uint32]$row[1], (Get-VidMmuStatusText ([uint32]$row[1])), `
              [uint32]$row[2], [uint32]$row[3], [uint32]$row[4])
          }
        }
      }
    }
    if (-not $ok) { break }
  }
  $ident = if ($mode -ge 1) { if ($identical) { 'yes' } else { 'no' } } else { 'n/a' }   # 模式 0 没有读数
  Out-Line ('video probe summary: {0} run(s), {1} ok, readings identical: {2}' -f $runs, $okRuns, $ident)
  if ($okRuns -lt $runs) { Set-Exit 1 }
  $script:Data = $first
}

# 0xE01 全表（kmtprobe counters 的 PowerShell 版）：QAI 类型计数（含未知表）、DDI 计数、三路 ISR、DPC、按段 Escape、分页引擎
function Invoke-CmdCounters {
  if (-not (Test-EscapeOnly 'counters')) { return }
  $c = Get-Counters 'counters'
  if (-not $c) { return }
  Out-Line 'counters: OK'
  Show-KV 'block' ("magic {0} abi {1} size {2}; qai_slots {3} ddi_slots {4} ddi_count {5} irq_lines {6}" -f (X8 $c.magic), $c.abi, $c.size, $c.qai_slots, $c.ddi_slots, $c.ddi_count, $c.irq_lines)
  if ([int]$c.ddi_count -ne $DdiNames.Count) { Out-Line ("  note: driver ddi_count {0}, this gpudiag knows {1} DDI names" -f $c.ddi_count, $DdiNames.Count) }
  Show-EscCtx $c
  Out-Line '  irq  name claimed  not_ours while_off'
  for ($i = 0; $i -lt 3; $i++) { Out-Line ('       {0}  {1,8} {2,9} {3,9}' -f $IrqNames[$i], $c.isr_claimed[$i], $c.isr_not_ours[$i], $c.isr_while_off[$i]) }
  Show-KV 'dpc' ("{0}, notify_interrupt {1}" -f $c.dpc, $c.notify_interrupt)
  Show-KV 'escapes' ("diag {0}, render {1}, wddm {2}" -f $c.escape_by_seg[0], $c.escape_by_seg[1], $c.escape_by_seg[2])
  Out-Line '  qai (DXGKQAITYPE_*, non-zero):'
  for ($i = 0; $i -lt $c.qai.Count; $i++) { if ($c.qai[$i]) { Out-Line ('    qai[{0,2}] = {1,6}  {2}' -f $i, $c.qai[$i], (Get-QaiName $i)) } }
  Show-KV 'unknown_qai' ("total {0} (types the KMD answered NOT_SUPPORTED)" -f $c.unknown_qai_total)
  foreach ($u in $c.unknown_qai) { if ([uint32]$u.type -ne 0xFFFFFFFFL -and $u.count) { Out-Line ('    type {0,3} x{1}  {2}' -f $u.type, $u.count, (Get-QaiName $u.type)) } }
  Out-Line '  ddi (non-zero):'
  for ($i = 0; $i -lt $c.ddi.Count; $i++) { if ($c.ddi[$i]) { Out-Line ('    ddi[{0,2}] = {1,6}  {2}' -f $i, $c.ddi[$i], $(if ($i -lt $DdiNames.Count) { $DdiNames[$i] } else { '?' })) } }
  $p = $c.paging
  Out-Line '  paging (BuildPagingBuffer operations, non-zero):'
  for ($i = 0; $i -lt $p.op.Count; $i++) { if ($p.op[$i]) { Out-Line ('    op[{0,2}] = {1,6}  {2}' -f $i, $p.op[$i], $(if ($i -lt $PagingOpNames.Count) { $PagingOpNames[$i] } else { '?' })) } }
  Show-KV 'paging' ("immediate {0}, records {1}, executed {2}, insufficient {3}, pte_written {4}, bad {5}, dc_clean {6}" -f $p.immediate, $p.records, $p.executed, $p.insufficient, $p.pte_written, $p.bad, $p.dc_clean)
  Show-KV 'paging_proc' ("process created {0} / destroyed {1}, resv ok {2} / fail {3}, reserved_hits {4}, evict_notify {5}, set_root {6}" -f $p.process_created, $p.process_destroyed, $p.resv_ok, $p.resv_fail, $p.reserved_hits, $p.evict_notify, $p.set_root)
  # ABI 3 的分页扩展与分配计数（键名同驱动 StopDevice 的 'paging counts' / 'alloc counts' 行）
  $e = $c.paging_ext; $al = $c.alloc
  Show-KV 'paging_resv' ("resv_rewrite {0}, resv_unlink {1}, resv_relink_l2 {9}, resv_leaf_write {2}, leaf alloc {3} / free {4} / fail {5}, kobj map {6} / unmap {7} / fail {8}" -f $e.resv_rewrite, $e.resv_unlink, $e.resv_leaf_write, $e.leaf_alloc, $e.leaf_free, $e.leaf_fail, $e.kobj_map, $e.kobj_unmap, $e.kobj_fail, $e.resv_relink_l2)
  Show-KV 'paging_misc' ("halloc ours {0} / foreign {1} / null {2} (Level 0), excl_mismatch {3}, as_flush {4} / fail {5}, root_as_update {6}, proc_gone {7}" -f $e.halloc_ours, $e.halloc_foreign, $e.halloc_null, $e.excl_mismatch, $e.as_flush, $e.as_flush_fail, $e.root_as_update, $e.proc_gone)
  Show-KV 'alloc' ("created {0}, destroyed {1}, freed {2}, opened {3}, closed {4}, rejected {5}, bad_handle {6}, resident on {7} / off {8} / foreign {9}, null_submits {10}" -f $al.created, $al.destroyed, $al.freed, $al.opened, $al.closed, $al.rejected, $al.bad_handle, $al.resident_on, $al.resident_off, $al.residency_foreign, $al.null_submits)
  $called = ($p.op[11] -or $p.immediate -or $p.records)
  Show-KV 'paging_called' ("{0}  (evidence that dxgkrnl drives the paging engine; driver log keywords 'pg upd#', 'pg create_process', 'pg resv:', 'pg set_root')" -f [int][bool]$called)
  # counters 的必问项
  foreach ($t in 1, 6, 11, 13, 14) { Test-Cond ("qai_{0}" -f (Get-QaiName $t).ToLower()) ($c.qai[$t] -ge 1) "$($c.qai[$t])" '>= 1 (a type dxgkrnl always queries)' }
  $script:Data = $c
}

function Invoke-CmdFw {
  $sub = (Get-Arg 0 'load|start|stop|unload').ToLower()
  if ($script:Transport -eq 'escape') {
    $fwName = @{ load = 'FW_LOAD'; start = 'FW_START'; stop = 'FW_STOP'; unload = 'FW_UNLOAD' }[$sub]
    if (-not $fwName) { throw [Management.Automation.PSArgumentException]::new("fw: expected load, start, stop or unload, got '$sub'") }
    Out-Line '  (WDDM: StartDevice reads the firmware itself from \SystemRoot\System32\drivers\rk3588gpu\mali_csffw.bin or Parameters\FirmwarePath)'
    Invoke-Retired "fw $sub" $fwName
    return
  }
  switch ($sub) {
    'load' {
      $path = if ($Rest.Count -gt 1) { $Rest[1] } else { $FirmwareDefault }
      if (-not (Test-Path -LiteralPath $path)) { Out-Line "ERROR: fw load: $path not found"; Set-Exit 2; return }
      $img = [IO.File]::ReadAllBytes($path)
      $sha = [BitConverter]::ToString([Security.Cryptography.SHA256]::HashData($img)).Replace('-', '').ToLower()
      Out-Line ("fw load: image {0} ({1} bytes, sha256 {2})" -f $path, $img.Length, $sha)
      if ($sha -ne $FirmwareSha256) {
        if (-not $AnyImage) { Out-Line "ERROR: fw load: sha256 differs from $FirmwareSha256 (the board's mali_csffw.bin); -AnyImage to send it anyway"; Set-Exit 2; return }
        Out-Line '  WARNING: not the expected image (-AnyImage)'
      }
      if ($img.Length -gt $K.FW_MAX_SIZE) { Out-Line "ERROR: fw load: image larger than RK3588GPU_FW_MAX_SIZE ($($K.FW_MAX_SIZE))"; Set-Exit 2; return }
      $hdr = New-Struct 'FW_LOAD_IN' @{ Size = $img.Length }
      $in = [byte[]]::new($hdr.Length + $img.Length)
      [Array]::Copy($hdr, $in, $hdr.Length); [Array]::Copy($img, 0, $in, $hdr.Length, $img.Length)
      $r = Invoke-Gpu 'FW_LOAD' $in $L.FW_LOAD_OUT.Size -logInMax 64
      if (-not (Test-IoOk $r 'fw load')) { return }
      $o = Read-Struct $r.Output 0 'FW_LOAD_OUT'
      [void](Show-Result 'fw load' $o.Result)
      Show-KV 'image' ("v{0}.{1} version_hash {2}" -f $o.VersionMajor, $o.VersionMinor, (X8 $o.VersionHash))
      Show-KV 'build_info' $(if ($o.BuildInfo) { $o.BuildInfo } else { '(none)' })
      Show-KV 'pt_root' (X16 $o.PtRootPhys); Show-KV 'pool_used' (X8 $o.PoolUsed)
      Out-Line '  sec flags      mcu_va                 size     data     phys               loaded  attributes'
      $n = [Math]::Min([int]$o.SectionCount, $K.FW_MAX_SECTIONS)
      for ($i = 0; $i -lt $n; $i++) {
        $s = $o.Section[$i]
        Out-Line ('  {0,3} {1} {2}-{3} {4,8:X} {5,8:X} {6} {7,6}  {8}' -f $i, (X8 $s.Flags), (X8 $s.McuVaStart), (X8 $s.McuVaEnd), ($s.McuVaEnd - $s.McuVaStart),
          $s.DataSize, (X16 $s.Phys), $s.Loaded, (Format-SectionFlags $s.Flags))
      }
      if ([uint32]$o.Result.Status -eq 0) {
        $secs = @($o.Section | Select-Object -First $n)
        Test-Expect 'section_count' $o.SectionCount 8 "$($o.SectionCount)" -expText '8'
        $prot = @($secs | Where-Object { $_.Flags -band 0x20 })
        Test-Cond 'prot_skipped' (($prot.Count -eq 1) -and -not ($prot | Where-Object { $_.Loaded })) ("{0} PROT section(s), loaded {1}" -f $prot.Count, (@($prot | Where-Object { $_.Loaded }).Count)) '1 PROT section, not loaded'
        $other = @($secs | Where-Object { -not ($_.Flags -band 0x20) })
        Test-Cond 'others_loaded' (-not ($other | Where-Object { -not $_.Loaded -or -not $_.Phys })) ("{0} of {1} loaded" -f @($other | Where-Object { $_.Loaded }).Count, $other.Count) 'all non-PROT sections loaded'
        $shared = @($secs | Where-Object { $_.McuVaStart -eq 0x04000000 })
        Test-Cond 'shared_section' (($shared.Count -eq 1) -and ($shared[0].Flags -band 0x40000000L) -and $shared[0].Loaded) $(if ($shared) { "flags $(X8 $shared[0].Flags) loaded $($shared[0].Loaded)" } else { 'missing' }) 'one SHARED section at 0x04000000, loaded'
        Test-Cond 'build_info' ($o.BuildInfo.StartsWith($FirmwareGitSha)) $o.BuildInfo $FirmwareGitSha -Soft:$AnyImage
        Test-Cond 'pt_root_lt_4g' (($o.PtRootPhys -ne 0) -and ($o.PtRootPhys -lt 0x100000000L)) (X16 $o.PtRootPhys) '0 < pt_root < 4 GiB'
      }
      $script:Data = $o
    }
    'start' {
      $flags = if ($Irq) { 0 } else { $K.F_POLL }
      $o = Invoke-Op 'FW_START' (New-Struct 'FW_START_IN' @{ Flags = $flags; TimeoutMs = $TimeoutMs }) 'FW_START_OUT' 'fw start'
      if (-not $o) { return }
      Show-KV 'wait' $(if ($Irq) { 'interrupt' } else { 'poll JOB_INT_RAWSTAT bit31 (F_POLL)' })
      $ms = [int64]$o.McuStatus
      Show-KV 'job_rawstat' (X8 $o.JobRawStat)
      if ([uint32]$o.Result.Status -eq 0) {
        Test-Expect 'mcu_status' $o.McuStatus 1 ("{0} ({1})" -f (X8 $o.McuStatus), $McuStatusNames[$ms]) -Soft -expText '1 (ENABLED)'
        Test-Expect 'glb_version' $o.GlbVersion 0x01050000 ("{0} ({1})" -f (X8 $o.GlbVersion), (Format-GlbVersion $o.GlbVersion))
        Test-Expect 'glb_features' $o.GlbFeatures 0 (X8 $o.GlbFeatures)
        Test-Expect 'group_num' $o.GroupNum 8 "$($o.GroupNum)" -expText '8'
        Test-Expect 'instr_features' $o.InstrFeatures 0x71 (X8 $o.InstrFeatures)
        Test-Expect 'glb_input_va' $o.GlbInputVa 0x04002000 (X8 $o.GlbInputVa) -Soft
        Test-Expect 'glb_output_va' $o.GlbOutputVa 0x04006000 (X8 $o.GlbOutputVa) -Soft
        Test-Expect 'group_stride' $o.GroupStride 0xA0 (X8 $o.GroupStride) -Soft
        Show-KV 'perfcnt_size' (X8 $o.PerfcntSize)
        if ($Irq) { Test-Expect 'by_irq' $o.ByIrq 1 "$($o.ByIrq)" -Soft -expText '1' } else { Show-KV 'by_irq' "$($o.ByIrq)" }
      } else {
        Show-KV 'mcu_status' ("{0} ({1})" -f (X8 $o.McuStatus), $(if ($McuStatusNames.ContainsKey($ms)) { $McuStatusNames[$ms] } else { '?' }))
        Show-KV 'glb_version' (X8 $o.GlbVersion)
      }
      $script:Data = $o
    }
    'stop' {
      $o = Invoke-Op 'FW_STOP' (New-Struct 'FW_STOP_IN' @{ TimeoutMs = $TimeoutMs }) 'FW_STOP_OUT' 'fw stop'
      if (-not $o) { return }
      $ms = [int64]$o.McuStatus
      $txt = "{0} ({1})" -f (X8 $o.McuStatus), $(if ($McuStatusNames.ContainsKey($ms)) { $McuStatusNames[$ms] } else { '?' })
      if ([uint32]$o.Result.Status -eq 0) { Test-Expect 'mcu_status' $o.McuStatus 0 $txt -expText '0 (DISABLED)' } else { Show-KV 'mcu_status' $txt }
      $script:Data = $o
    }
    'unload' {
      $r = Invoke-Gpu 'FW_UNLOAD' $null $L.RESULT.Size
      if (-not (Test-IoOk $r 'fw unload')) { return }
      $o = Read-Struct $r.Output 0 'RESULT'
      [void](Show-Result 'fw unload' $o)
      $script:Data = [pscustomobject]@{ Result = $o }
    }
    default { throw [Management.Automation.PSArgumentException]::new("fw: expected load, start, stop or unload, got '$sub'") }
  }
}

function Invoke-CmdPing {
  if ($Count -lt 1) { throw [Management.Automation.PSArgumentException]::new('-Count must be >= 1') }
  $flags = if ($Irq) { 0 } else { $K.F_POLL }
  $res = @(); $times = @()
  for ($i = 1; $i -le $Count; $i++) {
    $o = Invoke-Op 'PING' (New-Struct 'PING_IN' @{ TimeoutMs = $TimeoutMs; Flags = $flags }) 'PING_OUT' ("ping {0}/{1}" -f $i, $Count)
    if (-not $o) { break }
    $res += $o
    Show-KV 'req' ("{0} -> {1}  ack {2}  by_irq {3}" -f (X8 $o.ReqBefore), (X8 $o.ReqAfter), (X8 $o.Ack), $o.ByIrq)
    if ([uint32]$o.Result.Status -ne 0) {
      if ($script:Transport -eq 'escape' -and [int]$o.Result.Step -eq $K.STEP_STATE) {
        Out-Line '  hint: the render engine is READY: PING is refused while it runs (the firmware watchdog already proves the MCU is alive); gpudiag engine stop first'
      }
      break
    }
    $times += [double]$o.Result.ElapsedUs
    Test-Cond ("ping_{0}_ack" -f $i) ((($o.Ack -bxor $o.ReqAfter) -band 0x100) -eq 0) ("ack bit8 {0}, req bit8 {1}" -f (($o.Ack -shr 8) -band 1), (($o.ReqAfter -shr 8) -band 1)) 'ack bit8 = req bit8'
    Test-Cond ("ping_{0}_time" -f $i) ($o.Result.ElapsedUs -lt 100000) ("{0} us" -f $o.Result.ElapsedUs) '< 100000 us'
    if ($Irq) { Test-Expect ("ping_{0}_by_irq" -f $i) $o.ByIrq 1 "$($o.ByIrq)" -Soft -expText '1' }
  }
  if ($times) { Out-Line ('ping: {0}/{1} acked, min {2:N0} / avg {3:N0} / max {4:N0} us' -f $times.Count, $Count, ($times | Measure-Object -Minimum).Minimum, ($times | Measure-Object -Average).Average, ($times | Measure-Object -Maximum).Maximum) }
  if ($times.Count -lt $Count -and $script:ExitCode -eq 0) { Set-Exit 1 }
  $script:Data = $res
}

function Invoke-CmdAs0 {
  if ($As -gt 7) { throw [Management.Automation.PSArgumentException]::new('-As must be 0..7') }
  $walk = $Rest.Count -gt 0
  $va = if ($walk) { ConvertTo-Num $Rest[0] 'va' } else { [uint64]0 }
  $flags = if ($walk) { $K.AS_F_WALK } else { 0 }
  $r = Invoke-Gpu 'AS_DUMP' (New-Struct 'AS_DUMP_IN' @{ As = $As; Flags = $flags; Va = $va }) $L.AS_DUMP_OUT.Size
  if (-not (Test-IoOk $r 'as0')) { return }
  $o = Read-Struct $r.Output 0 'AS_DUMP_OUT'
  Out-Line ("as{0}: OK" -f $As)
  $loaded = $script:Pre -and $script:Pre.HwState -ge $K.HW_FW_LOADED -and $As -eq 0
  $adr = @{ 1 = 'UNMAPPED'; 2 = 'IDENTITY'; 6 = 'AARCH64_4K'; 8 = 'AARCH64_64K' }[[int]($o.Transcfg -band 0xF)]
  Show-KV 'transtab' (X16 $o.Transtab)
  if ($loaded) {
    Test-Expect 'transtab' $o.Transtab $script:Pre.PtRootPhys (X16 $o.Transtab) -expText ("pt_root " + (X16 $script:Pre.PtRootPhys))
    Test-Expect 'memattr' $o.Memattr 0x4C4C4C4C8C4C8F4Cul (X16 $o.Memattr) -expText '0x4C4C4C4C8C4C8F4C'
    Test-Expect 'transcfg' $o.Transcfg 0x420001C6 ("{0}  adrmode {1}" -f (X16 $o.Transcfg), $adr) -expText '0x00000000420001C6'
    Test-Cond 'status_idle' (-not ($o.Status -band 1)) (X8 $o.Status) 'AS_STATUS bit0 = 0'
    Test-Expect 'faultstatus' $o.FaultStatus 0 (X8 $o.FaultStatus)
  } else {
    Show-KV 'memattr' (X16 $o.Memattr); Show-KV 'transcfg' ("{0}  adrmode {1}" -f (X16 $o.Transcfg), $adr)
    Show-KV 'status' (X8 $o.Status); Show-KV 'faultstatus' (X8 $o.FaultStatus)
  }
  Show-KV 'lockaddr' (X16 $o.Lockaddr); Show-KV 'faultaddress' (X16 $o.FaultAddress); Show-KV 'faultextra' (X16 $o.FaultExtra)
  # bit16 只加说明、不做判定：AS0 的命令完成（REQ_COMPLETE），不是故障（同 Invoke-CmdRegs，panthor_mmu.c panthor_mmu_fault_mask()）
  Show-KV 'mmu_rawstat' ((X8 $o.MmuRawStat) + $(if ($o.MmuRawStat -band 0x10000) { '  (bit16: set after AS0 UPDATE on this board, not a fault; it is the AS0 command done bit (REQ_COMPLETE))' } else { '' }))
  Show-KV 'gpu_fault' ("status {0} addr {1}" -f (X8 $o.GpuFaultStatus), (X16 $o.GpuFaultAddress))
  if ($walk) {
    Show-KV 'walk_va' (X16 $va)
    for ($i = 0; $i -lt [Math]::Min(4, [int]$o.WalkLevels); $i++) { Show-KV "  L$i pte" (X16 $o.WalkPte[$i]) }
    Show-KV 'walk_levels' "$($o.WalkLevels)"
    if ($loaded -and $va -eq 0x04000000) {
      Test-Expect 'walk_phys' $o.WalkPhys $script:Pre.SharedPhys (X16 $o.WalkPhys) -expText ("shared_phys " + (X16 $script:Pre.SharedPhys))
    } else { Show-KV 'walk_phys' (X16 $o.WalkPhys) }
  }
  $script:Data = $o
}

function Invoke-CmdMcu {
  $va = ConvertTo-Num (Get-Arg 0 'mcu va') 'mcu va' 0xFFFFFFFFL
  $len = if ($Rest.Count -gt 1) { ConvertTo-Num $Rest[1] 'length' 65536 } else { 64 }
  if (($va -band 3) -or ($len -band 3) -or $len -lt 4) { throw [Management.Automation.PSArgumentException]::new('va and length must be 4-byte multiples, length 4..65536') }
  $r = Invoke-Gpu 'MCU_READ' (New-Struct 'MCU_READ_IN' @{ McuVa = $va; Length = $len }) ([int]$len) -logOutMax 256
  if (-not (Test-IoOk $r 'mcu')) { return }
  Out-Line ("mcu: OK  {0} bytes at MCU VA {1}" -f $r.Returned, (X8 $va))
  for ($o = 0; $o -lt $r.Returned; $o += 16) {
    $n = [Math]::Min(16, $r.Returned - $o)
    # 行内的字节偏移不叫 $w：会遮蔽脚本级的 $W（见 Invoke-CmdIrqTest 的说明）
    $words = for ($wo = 0; $wo + 4 -le $n; $wo += 4) { '{0:X8}' -f [BitConverter]::ToUInt32($r.Output, $o + $wo) }
    $asc = -join ($r.Output[$o..($o + $n - 1)] | ForEach-Object { if ($_ -ge 0x20 -and $_ -lt 0x7F) { [char]$_ } else { '.' } })
    Out-Line ('  {0}: {1,-35}  |{2}|' -f (X8 ($va + $o)), (@($words) -join ' '), $asc)
  }
  $script:Data = [pscustomobject]@{ McuVa = $va; Bytes = $r.Output }
}

function Invoke-CmdAcpi {
  $name = (Get-Arg 0 'method name').ToUpper()
  if ($name -notmatch '^[A-Z][A-Z0-9_]{0,3}$') { throw [Management.Automation.PSArgumentException]::new("acpi: method name must be 1-4 characters [A-Z0-9_], not starting with a digit or '_' (got '$name')") }
  $args2 = @(); for ($i = 1; $i -lt $Rest.Count; $i++) { $args2 += ConvertTo-Num $Rest[$i] "argument $i" 0xFFFFFFFFL }
  if ($args2.Count -gt $K.ACPI_MAX_ARGS) { throw [Management.Automation.PSArgumentException]::new("acpi: at most $($K.ACPI_MAX_ARGS) arguments") }
  $in = New-Struct 'ACPI_EVAL_IN' @{ Name = $name; ArgCount = $args2.Count; Args = $args2 }
  $o = Invoke-Op 'ACPI_EVAL' $in 'ACPI_EVAL_OUT' ("acpi {0}({1})" -f $name, (($args2 | ForEach-Object { X8 $_ }) -join ', '))
  if (-not $o) { return }
  if ($script:Transport -eq 'escape' -and [uint32]$o.Result.Status -ne 0 -and [int]$o.Result.Step -eq $K.STEP_STATE) {
    Out-Line '  hint: the render engine is running: ACPI_EVAL is refused until gpudiag engine stop (an ACPI method can switch the GPU power domain and clocks under the running engine)'
  }
  $types = @{ 0L = 'Integer'; 1L = 'String'; 2L = 'Buffer'; 3L = 'Package'; 0xFFFFFFFFL = 'none' }
  Show-KV 'type' ("{0} ({1})" -f $o.Type, $(if ($types.ContainsKey([int64]$o.Type)) { $types[[int64]$o.Type] } else { '?' }))
  Show-KV 'count' "$($o.Count)"
  for ($i = 0; $i -lt [Math]::Min([int]$o.Count, $K.ACPI_MAX_VALUES); $i++) { Show-KV "value[$i]" ("{0}  ({1})" -f (X16 $o.Value[$i]), $o.Value[$i]) }
  $script:Data = $o
}

# ---- KMDF 驱动：engine / bringup ----

# 发一个 KMDF IOCTL：请求 = 信封（REQ_HDR，KMDF 驱动包的布局）+ 参数结构，输入与输出同一块；信封合法时 IRP 成功、
# 结果在信封 status。
# 返回 { Status; Args（解码后的参数结构）}，请求失败（打不开、坏信封）返回 $null 并置退出码 2。
function Invoke-Gpu1([string]$name, [string]$argStruct, [hashtable]$fields, [string]$what) {
  $argLen = $L[$argStruct].Size
  if ($script:Transport -eq 'escape') {
    # WDDM 驱动：信封换成 rkgpu_esc_hdr（'RKG2'、abi 4、code = 同一个功能号），参数结构不变；KMDF 风格（INPLACE）：args_size = 结构
    # 大小、入出同一块、结果在信封 status（与 KMDF 信封同义）。DEVICE_INFO = 渲染级，ENGINE_CTL = 管理级 + Level 2。
    $total = ($W.ARGS_OFFSET + $argLen + 7) -band -8
    $buf = [byte[]]::new($total)
    $a = New-Struct $argStruct $fields
    [Array]::Copy($a, 0, $buf, $W.ARGS_OFFSET, $a.Length)
    $req = '> {0} esc 0x{1:X3} args[{2}] {3}' -f $name, $EscDefs[$name][0], $argLen, (Format-Hex $a 256)
    Write-DiagLog $req; if ($Raw) { [Console]::Out.WriteLine($req) }
    $r = Send-Escape $name $buf $argLen
    if (-not $r.Error -or (-not $r.OpenFailed -and -not $r.Nt -and $r.Stage -ne 'envelope')) {
      $out = [byte[]]::new($argLen); [Array]::Copy($buf, $W.ARGS_OFFSET, $out, 0, $argLen); $r.Output = $out; $r.Returned = $argLen
    }
    $resp = Format-EscResp $r 256
    Write-DiagLog $resp; if ($Raw) { [Console]::Out.WriteLine($resp) }
    $script:Calls.Add([pscustomobject]@{ Ioctl = $name; Code = $EscDefs[$name][0]; InLen = $total; Error = $r.Error; OpenFailed = $r.OpenFailed; Returned = $r.Returned; ElapsedUs = $r.ElapsedUs })
    if ($r.OpenFailed -or $r.Nt -or $r.Stage -eq 'envelope') { [void](Test-IoOk $r $what); return $null }    # 通道级 = 请求失败
    if ($r.ArgsOut -ne $argLen) {
      Out-Line ("ERROR: {0}: args_size came back {1}, the in-place structure is {2} (rk3588gpu_wddm.h s1)" -f $what, $r.ArgsOut, $argLen)
      Set-Exit 2; return $null
    }
    return [pscustomobject]@{ Status = [uint32]$r.Status; Args = (Read-Struct $buf $W.ARGS_OFFSET $argStruct) }
  }
  $total = $U.REQ_ARGS_OFFSET + $argLen
  $in = [byte[]]::new($total)
  $hdr = New-Struct 'REQ_HDR' @{ magic = $U.REQ_MAGIC; abi = $U.UAPI_ABI; total_size = $total; args_size = $argLen; user_tag = $Ioctl[$name] }
  [Array]::Copy($hdr, $in, $hdr.Length)
  $a = New-Struct $argStruct $fields
  [Array]::Copy($a, 0, $in, $U.REQ_ARGS_OFFSET, $a.Length)
  $r = Invoke-Gpu $name $in $total
  if (-not (Test-IoOk $r $what)) { return $null }
  if ($r.Returned -lt $total) {
    Out-Line ("ERROR: {0}: driver returned {1} bytes, request is {2}" -f $what, $r.Returned, $total)
    Set-Exit 2; return $null
  }
  $h = Read-Struct $r.Output 0 'REQ_HDR'
  return [pscustomobject]@{ Status = [uint32]$h.status; Args = (Read-Struct $r.Output $U.REQ_ARGS_OFFSET $argStruct) }
}
function Format-St1($st) {
  $k = [int64]([uint32]$st)
  '{0} ({1}, {2})' -f (X8 $st), (Get-NtName $st), $(if ($Errno1.ContainsKey($k)) { $Errno1[$k] } else { '?' })
}
function Get-EngineName($v) { if ($EngineNames.ContainsKey([int]$v)) { $EngineNames[[int]$v] } else { '?' } }
function Get-ResetReasonName($v) { if ($ResetReasonNames.ContainsKey([int]$v)) { $ResetReasonNames[[int]$v] } else { '?' } }

function Show-DeviceInfo($d) {
  Show-KV 'hw_state' ("{0} ({1})" -f $d.hw_state, $HwNames[[int]$d.hw_state])
  Show-KV 'engine_state' ("{0} ({1})" -f $d.engine_state, (Get-EngineName $d.engine_state))
  Show-KV 'gpu_id' (X8 $d.gpu_id)
  Show-KV 'csg_slots' ("{0} used of {1}" -f $d.csg_slots_used, $d.csg_slots_total)
  Show-KV 'user_as' ("{0} used of {1}" -f $d.user_as_used, $d.user_as_total)
  Show-KV 'objects' ("render_files {0}, groups {1}, vms {2}, syncobjs {3}, user_mappings {4} (orphan {5})" -f $d.render_files, $d.groups,
    $d.vms, $d.syncobjs, $d.user_mappings, $d.orphan_mappings)
  Show-KV 'bo' ("count {0}, bytes {1} (kernel {2})" -f $d.bo_count, (X16 $d.bo_bytes), (X16 $d.kernel_bo_bytes))
  Show-KV 'jobs' ("submitted {0}, completed {1}" -f $d.jobs_submitted, $d.jobs_completed)
  Show-KV 'resets' ("{0}, last reason {1} ({2})" -f $d.reset_count, $d.last_reset_reason, (Get-ResetReasonName $d.last_reset_reason))
  Show-KV 'engine resets' ("{0} (single-engine resets that returned success; switch EngineReset)" -f $d.engine_reset_count)
  Show-KV 'timeouts' ("watchdog {0} ms, job {1} ms" -f $d.watchdog_ms, $d.job_timeout_ms)
}

function Invoke-CmdEngine {
  $sub = (Get-Arg 0 'start|stop|reset|fault|info').ToLower()
  if ($sub -eq 'info') {
    $o = Invoke-Gpu1 'DEVICE_INFO' 'DEVICE_INFO' @{} 'engine info'
    if (-not $o) { return }
    if ($o.Status -ne 0) {
      Out-Line ("engine info: FAIL status={0}" -f (Format-St1 $o.Status)); Set-Exit 1
      if ($script:Transport -eq 'escape') { $h = Get-EscStatusHint 'DEVICE_INFO' $o.Status; if ($h) { Out-Line "  hint: $h" } }
      return
    }
    Out-Line 'engine info: OK'
    $d = $o.Args
    Show-DeviceInfo $d
    if ($d.engine_state -eq $U.ENGINE_READY) {
      # 本板 CSG 槽 8、用户 AS 7（AS1～AS7）、GPU_ID 0xA8670005
      Test-Expect 'csg_slots_total' $d.csg_slots_total 8 "$($d.csg_slots_total)" -expText '8'
      Test-Expect 'user_as_total' $d.user_as_total 7 "$($d.user_as_total)" -expText '7'
      Test-Expect 'engine_gpu_id' $d.gpu_id 0xA8670005L (X8 $d.gpu_id)
    }
    $script:Data = $d
    return
  }
  $op = switch ($sub) {
    'start' { $U.ENGINE_OP_START } 'stop' { $U.ENGINE_OP_STOP } 'reset' { $U.ENGINE_OP_RESET } 'fault' { $U.ENGINE_OP_FAULT_INJECT }
    default { throw [Management.Automation.PSArgumentException]::new("engine: expected start, stop, reset, fault or info, got '$sub'") }
  }
  # engine fault <reason 1..6> 只对 WDDM 驱动——驱动置 Faulted、停报完成，等 VidSch 的 TDR
  # （先 kmtsmoke 提交或注入后再提交：fence 不推进 → TdrDelay 后 TDR，ResetFromTimeout 用该原因，PING/CSG_ACK 类不发 TERMINATE）
  $reason = 0
  if ($sub -eq 'fault') {
    $reason = [int](Get-Arg 1 'fault reason (1 ping timeout, 2 CSG ack timeout, 3 flush timeout, 4 AS timeout, 5 CS unrecoverable, 6 MCU fault)')
    if ($reason -lt 1 -or $reason -gt 6) { throw [Management.Automation.PSArgumentException]::new("engine fault: reason must be 1..6, got $reason") }
    if ($script:Transport -ne 'escape') { Out-Line 'engine fault: only the WDDM driver has FAULT_INJECT (op 4)'; Set-Exit 1; return }
  }
  $flags = if ($Force -and $sub -eq 'stop') { $U.ENGINE_F_FORCE } else { 0 }   # -Force 只对 stop 有意义（bringup 里它是给 power on 的）
  if ($script:Transport -eq 'escape' -and $TimeoutMs -gt 4000) {
    Out-Line ('  note: the WDDM driver clamps timeout_ms {0} to 4000 (RKGPU_ESC_ENGINE_CTL_MAX_MS)' -f $TimeoutMs)
  }
  $o = Invoke-Gpu1 'ENGINE_CTL' 'ENGINE_CTL' @{ op = $op; flags = $flags; timeout_ms = $TimeoutMs; reason = $reason } "engine $sub"
  if (-not $o) { return }
  if ($script:Transport -eq 'escape' -and $o.Status -ne 0 -and $o.Status -ne 0x102L) {
    $h = Get-EscStatusHint 'ENGINE_CTL' $o.Status
    if ($h) { Out-Line "  hint: $h" }
  }
  $a = $o.Args
  # RESET 在 timeout_ms 内没做完时驱动回 STATUS_TIMEOUT（0x102，成功类 NTSTATUS，W1 映射 ETIME），
  # 复位仍会在调度线程里做完——不当失败，提示用 engine info 查结果（engine_state / reset_count / last_reset_reason）
  $pending = ($sub -eq 'reset' -and $o.Status -eq 0x102L)
  if ($o.Status -eq 0) {
    Out-Line ('engine {0}: OK  elapsed={1}us' -f $sub, $a.elapsed_us)
  } elseif ($pending) {
    Out-Line ('engine {0}: PENDING status={1} elapsed={2}us' -f $sub, (Format-St1 $o.Status), $a.elapsed_us)
  } else {
    Out-Line ('engine {0}: FAIL status={1} elapsed={2}us' -f $sub, (Format-St1 $o.Status), $a.elapsed_us)
    Set-Exit 1
  }
  $want = if ($sub -eq 'stop') { $U.ENGINE_OFF } else { $U.ENGINE_READY }
  $txt = "{0} ({1})" -f $a.engine_state, (Get-EngineName $a.engine_state)
  if ($o.Status -eq 0) { Test-Expect 'engine_state' $a.engine_state $want $txt -expText ("{0} ({1})" -f $want, (Get-EngineName $want)) }
  else { Show-KV 'engine_state' $txt }
  if ($pending) { Out-Line '  hint: the reset is still in progress (not a failure); check the result with gpudiag engine info (engine_state, resets)' }
  Show-KV 'hw_state' ("{0} ({1})" -f $a.hw_state, $HwNames[[int]$a.hw_state])
  if ($sub -eq 'reset' -and $o.Status -eq 0) {
    Test-Expect 'reason' $a.reason $U.RESET_MANUAL ("{0} ({1})" -f $a.reason, (Get-ResetReasonName $a.reason)) -expText '7 (manual)'
  }
  if ($sub -eq 'fault' -and $o.Status -eq 0) {
    Test-Expect 'reason' $a.reason $reason ("{0} ({1})" -f $a.reason, (Get-ResetReasonName $a.reason)) -expText ("{0} ({1})" -f $reason, (Get-ResetReasonName $reason))
    Out-Line '  hint: the engine is now faulted: completions stop until the VidSch TDR runs; submit work (kmtsmoke) to trigger it, or engine reset to recover by hand'
  }
  if ($o.Status -eq 0xC0000184L -and $sub -eq 'start') { Out-Line '  hint: the engine starts only on HwState FW_RUNNING (gpudiag bringup)' }
  $script:Data = [pscustomobject]@{ Status = $o.Status; Ctl = $a }
}

# 开机后管理员跑一次——power on → reset soft → l2 on → fw load → fw start → engine start，引擎保持运行。
# 按当前 HwState 从对应的一步接着做；每一步就是同名命令本身（同样的打印与核对），任一步退出码非 0 就停。
function Invoke-CmdBringup {
  $fwPath = if ($Rest.Count -gt 0) { $Rest[0] } else { $FirmwareDefault }
  $plan = @(
    @{ Name = 'power on'; From = $K.HW_OFF; Run = { $script:Rest = @('on'); Invoke-CmdPower } }
    @{ Name = 'reset soft'; From = $K.HW_ON; Run = { $script:Rest = @('soft'); Invoke-CmdReset } }
    @{ Name = 'l2 on'; From = $K.HW_ON; Run = { $script:Rest = @('on'); Invoke-CmdL2 } }
    @{ Name = 'fw load'; From = $K.HW_ON; Run = { $script:Rest = @('load', $fwPath); Invoke-CmdFw } }
    @{ Name = 'fw start'; From = $K.HW_FW_LOADED; Run = { $script:Rest = @('start'); Invoke-CmdFw } }
    @{ Name = 'engine start'; From = $K.HW_FW_RUNNING; Run = { $script:Rest = @('start'); Invoke-CmdEngine } }
  )
  $hw = [int]$script:Pre.HwState
  if ($script:Transport -eq 'escape') {
    Out-Line '  (WDDM driver: StartDevice powers the GPU, loads the firmware and boots the MCU; only engine start can be left to do)'
  }
  if ($hw -eq $K.HW_BROKEN) { Out-Line 'bringup: FAIL  HwState BROKEN: reboot required'; Set-Exit 1; return }
  $info = Invoke-Gpu1 'DEVICE_INFO' 'DEVICE_INFO' @{} 'bringup: device info'
  if (-not $info) { return }
  $eng = [int]$info.Args.engine_state
  if ($hw -eq $K.HW_FW_RUNNING -and $eng -eq $U.ENGINE_READY) {
    Out-Line 'bringup: OK  already up (HwState FW_RUNNING, engine READY): nothing to do'
    $script:Data = [pscustomobject]@{ Steps = @(); HwState = $hw; EngineState = $eng }
    return
  }
  if ($eng -ne $U.ENGINE_OFF) {
    Out-Line ("bringup: FAIL  engine {0} on HwState {1}: gpudiag engine stop [-Force] first" -f (Get-EngineName $eng), $HwNames[$hw])
    Set-Exit 1; return
  }
  if ($script:Transport -eq 'escape' -and $hw -ne $K.HW_FW_RUNNING) {
    Out-Line ("bringup: FAIL  HwState {0} on the WDDM driver: power and firmware come from StartDevice; pnputil /restart-device ACPI\RKCP3005\0" -f $HwNames[$hw])
    Set-Exit 1; return
  }
  $done = @()
  $i = 0
  foreach ($s in $plan) {
    $i++
    if ($s.From -ne $hw) { continue }                 # 这一步的起点不是当前状态：已经做过
    Out-Line ("=== bringup step {0}/{1}: {2}" -f $i, $plan.Count, $s.Name)
    & $s.Run
    $done += $s.Name
    if ($script:ExitCode -ne 0) {
      Out-Line ("bringup: STOP at step {0} '{1}' (exit {2})" -f $i, $s.Name, $script:ExitCode)
      $script:Data = [pscustomobject]@{ Steps = $done; Failed = $s.Name }
      return
    }
    if ($s.Name -ne 'reset soft' -and $s.Name -ne 'l2 on') {
      $g = Get-State -Quiet
      if (-not (Test-IoOk $g.Io 'bringup: get_state')) { return }
      $script:Pre = $g.State; $hw = [int]$g.State.HwState
    }
  }
  Out-Line ("bringup: OK  {0} step(s): {1}; HwState {2}, engine READY" -f $done.Count, ($done -join ', '), $HwNames[$hw])
  $script:Data = [pscustomobject]@{ Steps = $done; HwState = $hw; EngineState = $U.ENGINE_READY }
}

function Write-SnapEnv([string]$Obj, [string]$Field, [string]$Want, [string]$Got, [string]$Ctx = '') {
  $line = 'ENV gpudiag case=snapshot obj={0} field={1} want={2} got={3}' -f (Format-DiagToken $Obj), (Format-DiagToken $Field), (Format-DiagToken $Want), (Format-DiagToken $Got)
  if ($Ctx) { $line += ' ctx=' + (Format-DiagToken $Ctx) }
  Out-Line $line
}

# 一次取齐状态与内存、引擎与 BO、计数（0xE01）、显示（0xE03/0xE0E/0xE04）、视频与电源（0xE08/0xE11）及日志末尾，
# 供失败转储调用（一次 pwsh 启动免多次冷起与 Add-Type）；单节读不到写 ENV 行，其余各节照读。
function Invoke-CmdSnapshot {
  $tailN = if ($Tail) { [int]$Tail } else { 200 }
  $results = [ordered]@{}
  $runSection = {
    param([string]$Section, [string]$EscName, [scriptblock]$Body)
    Out-Line ("SNAP {0}" -f $Section)
    if ($EscName -and -not (Test-EscapeAvailable $EscName)) {
      Write-SnapEnv $Section 'transport' 'escape' $script:Transport "code=$EscName"
      $results[$Section] = 'env'
      return
    }
    $savedExit = $script:ExitCode
    $script:SnapSection = $Section
    $script:SnapErr = $null
    try {
      & $Body
    } catch {
      $script:SnapErr = [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = 'exception'; Ctx = $_.Exception.Message }
    } finally {
      $script:SnapSection = $null
    }
    if ($null -ne $script:SnapErr) {
      Write-SnapEnv $Section $script:SnapErr.Field $script:SnapErr.Want $script:SnapErr.Got $script:SnapErr.Ctx
      $script:ExitCode = $savedExit
      $results[$Section] = 'env'
    } elseif ($script:ExitCode -eq 2 -and $savedExit -ne 2) {
      Write-SnapEnv $Section 'read' 'ok' 'bad_response' $(if ($EscName) { "code=$EscName" } else { '' })
      $script:ExitCode = $savedExit
      $results[$Section] = 'env'
    } else {
      $results[$Section] = 'ok'
    }
  }
  & $runSection 'state' '' {
    if ($null -ne $script:Pre) {
      Out-Line 'state: OK'
      Show-State $script:Pre
    } elseif ($script:PreBadAbi) {
      $script:SnapErr = [pscustomobject]@{
        Field = 'abi'; Want = ('size={0},abi={1}' -f $L.STATE.Size, $AbiVersion); Got = $script:PreBadAbi; Ctx = 'code=GET_STATE'
      }
    } elseif ($null -ne $script:PreIo) {
      $script:SnapErr = Get-IoEnvInfo $script:PreIo 'GET_STATE'
    } else {
      $script:SnapErr = [pscustomobject]@{ Field = 'read'; Want = 'ok'; Got = 'unavailable'; Ctx = 'code=GET_STATE' }
    }
  }
  & $runSection 'engine' '' {
    $o = Invoke-Gpu1 'DEVICE_INFO' 'DEVICE_INFO' @{} 'engine info'
    if (-not $o) { return }
    if ($o.Status -ne 0) {
      $script:SnapErr = [pscustomobject]@{
        Field = 'read'; Want = 'ok'; Got = ('status:{0}' -f (X8 $o.Status)); Ctx = ('code=DEVICE_INFO,name={0}' -f (Get-NtName $o.Status))
      }
      return
    }
    Out-Line 'engine info: OK'
    $d = $o.Args
    Show-DeviceInfo $d
    if ($d.engine_state -eq $U.ENGINE_READY) {
      Test-Expect 'csg_slots_total' $d.csg_slots_total 8 "$($d.csg_slots_total)" -expText '8'
      Test-Expect 'user_as_total' $d.user_as_total 7 "$($d.user_as_total)" -expText '7'
      Test-Expect 'engine_gpu_id' $d.gpu_id 0xA8670005L (X8 $d.gpu_id)
    }
  }
  & $runSection 'counters' 'DIAG_COUNTERS' { Invoke-CmdCounters }
  & $runSection 'disp' 'DISP_STATE' { Invoke-CmdDisp }
  & $runSection 'ports' 'DISP_PORTS' { Invoke-CmdPorts }
  & $runSection 'link' 'DISP_LINK' { Invoke-CmdLink }
  & $runSection 'video' 'VIDEO_STATE' {
    $before = $script:Calls.Count
    $script:LastIo = $null
    Show-VidJobs $script:Pre
    if ($script:Calls.Count -gt $before -and $script:LastIo -and $script:LastIo.Error) {
      $script:SnapErr = Get-IoEnvInfo $script:LastIo 'VIDEO_STATE'
    }
  }
  & $runSection 'video-units' 'VIDEO_UNITS' { Invoke-CmdVideoUnits }
  & $runSection 'log' '' {
    $d = Read-DriverLog 0
    if ($d.Error) {
      $io = if ($null -ne $d.Io) { $d.Io } else { [pscustomobject]@{ Error = $d.Error; OpenFailed = $false } }
      $script:SnapErr = Get-IoEnvInfo $io 'GET_LOG'
      return
    }
    if (-not $d.Text) {
      Out-Line '--- driver log (0 lines)'
      return
    }
    $lines = @($d.Text.TrimEnd("`n") -split "`n")
    $take = [Math]::Min($tailN, $lines.Count)
    Out-Line ("--- driver log (last {0} lines)" -f $take)
    Out-Text (($lines | Select-Object -Last $take) -join "`n")
  }
  $okCount = @($results.Values | Where-Object { $_ -eq 'ok' }).Count
  $envCount = @($results.Values | Where-Object { $_ -eq 'env' }).Count
  $total = $results.Count
  $verdict = if ($okCount -gt 0) { 'OK' } else { 'FAILED' }
  Out-Line ("snapshot: {0}  sections={1}/{2}, env={3}" -f $verdict, $okCount, $total, $envCount)
  if ($okCount -eq 0) { Set-Exit 2 }
  $script:Data = [pscustomobject]@{ Sections = $results; Ok = $okCount; Total = $total; Env = $envCount }
}

# ---- selftest：不碰设备 ----
# 头文件的文本解析（selftest -Header 用）。rk3588gpu_ioctl.h 的 RK3588GPU_* 名字有两种写法：本头自己的定义，
# 与共享头 rk3588gpu_wddm.h 的别名（typedef rkgpu_esc_x RK3588GPU_X; #define RK3588GPU_X RKGPU_ESC_X）。
# 下面两个函数把两个头一起读：别名跟到共享头的定义，再取字段与取值。
function Remove-CComments([string]$text) {
  $t = [regex]::Replace($text, '(?s)/\*.*?\*/', ' ')
  return [regex]::Replace($t, '//[^\n]*', ' ')
}
# 返回 名字 → 数值：#define 的值是整数字面量（可带括号与 u/ul/ull 后缀），或另一个已定义的名字（逐级跟下去）。
function Get-HeaderDefines([string[]]$texts) {
  $num = @{}; $ref = @{}
  foreach ($t in $texts) {
    foreach ($m in [regex]::Matches($t, '(?m)^\s*#define\s+(\w+)\s+\(?\s*(0x[0-9A-Fa-f]+|\d+)(?:u|U|ul|UL|ull|ULL)?\s*\)?\s*$')) {
      $v = $m.Groups[2].Value
      $num[$m.Groups[1].Value] = [Convert]::ToUInt64(($v -replace '^0x', ''), $(if ($v -like '0x*') { 16 } else { 10 }))
    }
    foreach ($m in [regex]::Matches($t, '(?m)^\s*#define\s+(\w+)\s+([A-Za-z_]\w*)\s*$')) { $ref[$m.Groups[1].Value] = $m.Groups[2].Value }
  }
  foreach ($n in @($ref.Keys)) {
    $target = $ref[$n]; $hops = 0
    while ($ref.ContainsKey($target) -and $hops -lt 16) { $target = $ref[$target]; $hops++ }
    if ($num.ContainsKey($target)) { $num[$n] = $num[$target] }
  }
  return $num
}
# 返回 RK3588GPU_ 之后的结构名 → @{ Body = 字段文本; Via = 别名目标（本头自己定义的为空串） }。别名目标在共享头里找不到时
# Body 为 $null。
function Get-HeaderStructs([string]$ioctlText, [string]$wddmText) {
  $r = [ordered]@{}
  foreach ($m in [regex]::Matches($ioctlText, '(?s)typedef\s+struct\s+_RK3588GPU_(\w+)\s*\{(.*?)\}\s*RK3588GPU_\1\s*;')) {
    $r[$m.Groups[1].Value] = @{ Body = $m.Groups[2].Value; Via = '' }
  }
  foreach ($m in [regex]::Matches($ioctlText, '(?m)^\s*typedef\s+(\w+)\s+RK3588GPU_(\w+)\s*;')) {
    $target = $m.Groups[1].Value; $body = $null
    if ($wddmText) {
      $d = [regex]::Match($wddmText, '(?s)typedef\s+struct\s+\w*\s*\{([^{}]*)\}\s*' + [regex]::Escape($target) + '\s*;')
      if ($d.Success) { $body = $d.Groups[1].Value }
    }
    $r[$m.Groups[2].Value] = @{ Body = $body; Via = $target }
  }
  return $r
}

function Invoke-CmdSelftest {
  $bad = 0
  Out-Line 'selftest: layouts (computed with natural alignment) vs the C_ASSERT sizes/offsets in this script'
  foreach ($s in $ExpectSize.Keys) { Out-Line ('  ok    sizeof RK3588GPU_{0,-14} = {1}' -f $s, $L[$s].Size) }
  foreach ($p in $ExpectOffset.Keys) { $s, $f = $p -split '\.'; Out-Line ('  ok    FIELD_OFFSET {0,-22} = {1}' -f $p, $L[$s].By[$f].Offset) }
  foreach ($n in $Ioctl.Keys | Sort-Object { $Ioctl[$_] }) { Out-Line ('  ok    IOCTL_RK3588GPU_{0,-11} = 0x{1:X8}' -f $n, $Ioctl[$n]) }
  foreach ($s in $ExpectWSize.Keys) { Out-Line ('  ok    sizeof {0,-24} = {1}' -f $WTypeName[$s], $L[$s].Size) }
  foreach ($n in $EscDefs.Keys) {
    $d = $EscDefs[$n]
    Out-Line ('  ok    RKGPU_ESC_{0,-26} = 0x{1:X3}  flags 0x{2:X2}  in {3,3}  out {4,3}' -f $n, $d[0], $d[1], $d[2], $d[3])
  }
  # 适配器私有信息的硬件事实：按驱动的三种应答各造一份缓冲（168 字节带 VALID、旧驱动的 152 字节、168 字节不带 VALID）
  $mk = {
    param([uint32]$payload, [uint32]$flags)
    $b = [byte[]]::new(256)
    [BitConverter]::GetBytes([uint32]$W.QAI_PRIV_MAGIC).CopyTo($b, 0); [BitConverter]::GetBytes([uint32]$payload).CopyTo($b, 16)
    $o = $W.QAI_PRIV_PAYLOAD_OFFSET + $W.QAI_VERSION_HW_OFFSET
    [BitConverter]::GetBytes([uint32]0xA8670005u).CopyTo($b, $o); [BitConverter]::GetBytes($flags).CopyTo($b, $o + 4)
    [BitConverter]::GetBytes([uint64]0x50005).CopyTo($b, $o + 8)
    , $b
  }
  $hw = Get-QaiHw (& $mk 168 1)
  if ($hw -and $hw.GpuId -eq 0xA8670005u -and $hw.Cores -eq 0x50005 -and $hw.CoreCount -eq 4) {
    Out-Line '  ok    qai VERSION 168 bytes: gpu_id 0xA8670005 cores 0x50005 (4) at reply offset 172'
  } else { Out-Line '  FAIL  qai VERSION 168 bytes: hardware facts not read back'; $bad++ }
  if ($null -eq (Get-QaiHw (& $mk 152 1)) -and $null -eq (Get-QaiHw (& $mk 168 0))) {
    Out-Line '  ok    qai VERSION 152 bytes (older driver) or no VALID flag: no hardware facts'
  } else { Out-Line '  FAIL  qai VERSION 152 bytes or no VALID flag: hardware facts reported'; $bad++ }
  # wire 的解码函数：输入取开发板实测的 Pixio EDID 算出的帧。AVI 的 BT.2020 帧
  # 0x82 02 0D 3D 02 C0 60 10（VIC 16、Q 缺省、RGB）打包成五个字；DRM 的 Pixio 帧（校验和 0x6E）与缺省帧
  # （校验和 0x5C）各八个字。另用不符合校验和的一个字与 EOTF = 4（reserved）各验一次。
  $wireAvi = @(0x000D0200u, 0x60C0023Du, 0x00000010u, 0u, 0u)
  $wireDrmPixio = @(0x001A0100u, 0x6B00026Eu, 0xD53D6B83u, 0xCD7D1F34u, 0xA706DE1Cu, 0x693C463Cu, 0x00051102u, 0u)
  $wireDrmDefault = @(0x001A0100u, 0x0000025Cu, 0u, 0u, 0u, 0u, 0u, 0u)
  $wireDrmBad = @(0x001A0100u, 0x6B00026Fu, 0xD53D6B83u, 0xCD7D1F34u, 0xA706DE1Cu, 0x693C463Cu, 0x00051102u, 0u)
  $wireDrmReserved = @(0x001A0100u, 0x6B00046Cu, 0xD53D6B83u, 0xCD7D1F34u, 0xA706DE1Cu, 0x693C463Cu, 0x00051102u, 0u)
  $wireCases = [ordered]@{
    'wire avi bt2020'                 = @((Get-WireAviText $wireAvi), 'ver=2 len=13 checksum=ok Y=0 C=3 EC=6 Q=0 VIC=16')
    'wire drm pixio'                  = @((Get-WireDrmText $wireDrmPixio),
      'ver=1 len=26 checksum=ok eotf=2(ST2084) smd=0 max_lum=617 min_lum=1297 maxcll=0 maxfall=0')
    'wire drm default'                = @((Get-WireDrmText $wireDrmDefault),
      'ver=1 len=26 checksum=ok eotf=2(ST2084) smd=0 max_lum=0 min_lum=0 maxcll=0 maxfall=0')
    'wire drm bad checksum'           = @((Get-WireDrmText $wireDrmBad),
      'ver=1 len=26 checksum=bad eotf=2(ST2084) smd=0 max_lum=617 min_lum=1297 maxcll=0 maxfall=0')
    'wire drm eotf reserved'          = @((Get-WireDrmText $wireDrmReserved),
      'ver=1 len=26 checksum=ok eotf=4(reserved) smd=0 max_lum=617 min_lum=1297 maxcll=0 maxfall=0')
    'wire pkt_en avi only (0x3008)'   = @((Get-WirePktEnText 0x00003008u), 'avi_tx=1 drmi_tx=0')
    'wire pkt_en avi and drm (0x23008)' = @((Get-WirePktEnText 0x00023008u), 'avi_tx=1 drmi_tx=1')
    'wire pkt_en none (0)'            = @((Get-WirePktEnText 0u), 'avi_tx=0 drmi_tx=0')
    'wire dsp_ctrl r2y and dither'    = @((Get-WireDspCtrlText 0x0003800Fu), 'out_mode=0xF r2y=1 pre_dither=1 dither=1')
    'wire dsp_ctrl yuv420 plain'      = @((Get-WireDspCtrlText 0x0000000Eu), 'out_mode=0xE r2y=0 pre_dither=0 dither=0')
  }
  foreach ($wcKey in $wireCases.Keys) {
    $got = [string]$wireCases[$wcKey][0]
    $want = [string]$wireCases[$wcKey][1]
    if ($got -eq $want) {
      Out-Line ('  ok    {0}: {1}' -f $wcKey, $got)
    } else {
      Out-Line ('  FAIL  {0}: got "{1}", want "{2}"' -f $wcKey, $got, $want)
      $bad++
    }
  }
  if ($Header) {
    Out-Line "selftest: against $Header"
    $h = [IO.File]::ReadAllText($Header)
    $hNoCmt = Remove-CComments $h
    # 同目录的共享头：别名的定义在那里，WDDM 驱动的码表也在那里对照
    $wh = Join-Path (Split-Path -Parent ([IO.Path]::GetFullPath($Header))) 'rk3588gpu_wddm.h'
    $wt = if (Test-Path -LiteralPath $wh) { [IO.File]::ReadAllText($wh) } else { $null }
    $wNoCmt = if ($wt) { Remove-CComments $wt } else { '' }
    $chk = { param($ok, $what) if ($ok) { Out-Line "  ok    $what" } else { Out-Line "  FAIL  $what"; $script:selfBad++ } }
    $script:selfBad = 0
    # 常量：本头的整数定义与共享头别名一起解析，$defs 以 RK3588GPU_ 之后的名字为键
    $allDefs = Get-HeaderDefines @($hNoCmt, $wNoCmt)
    $defs = @{}
    foreach ($n in $allDefs.Keys) { if ($n -like 'RK3588GPU_*') { $defs[$n.Substring(10)] = $allDefs[$n] } }
    foreach ($n in $K.Keys) {
      if (-not $defs.ContainsKey($n)) {
        if ($n -in $KOptional) { Out-Line "  WARN  RK3588GPU_$n not defined in the header (this script uses $(X8 $K[$n]))" }
        else { & $chk $false "RK3588GPU_$n defined in the header" }
        continue
      }
      & $chk ([uint64]$defs[$n] -eq [uint64]$K[$n]) ("RK3588GPU_{0} = {1} (script {2})" -f $n, (X8 $defs[$n]), (X8 $K[$n]))
    }
    foreach ($n in $defs.Keys | Sort-Object) { if (-not $K.Contains($n)) { Out-Line ("  info  header constant RK3588GPU_{0} = {1} not used by this script" -f $n, (X8 $defs[$n])) } }
    # IOCTL
    $hio = @{}
    foreach ($m in [regex]::Matches($hNoCmt, '(?m)^\s*#define\s+IOCTL_RK3588GPU_(\w+)\s+RK3588GPU_CTL\s*\(\s*(0x[0-9A-Fa-f]+)\s*\)')) { $hio[$m.Groups[1].Value] = [Convert]::ToInt32($m.Groups[2].Value.Substring(2), 16) }
    foreach ($n in $IoctlDefs.Keys) { & $chk ($hio.ContainsKey($n) -and $hio[$n] -eq $IoctlDefs[$n][0]) ("IOCTL_RK3588GPU_{0} function 0x{1:X3}" -f $n, $IoctlDefs[$n][0]) }
    foreach ($n in $hio.Keys) { if (-not $IoctlDefs.Contains($n)) { & $chk $false "header IOCTL_RK3588GPU_$n known to this script" } }
    # 结构字段
    $tmap = @{ LONG = 'i32'; ULONG = 'u32'; ULONG64 = 'u64'; CHAR = 'char'; UCHAR = 'u8'; USHORT = 'u16'
               int32_t = 'i32'; uint32_t = 'u32'; uint64_t = 'u64'; uint8_t = 'u8'; uint16_t = 'u16' }   # 哈希表键不分大小写：CHAR 也认 char
    $structs = Get-HeaderStructs $hNoCmt $wNoCmt
    # 共享头里的结构名 → RK3588GPU_ 之后的名字：别名结构的字段类型（例如 rkgpu_esc_result）按它换回本脚本的名字
    $viaName = @{}
    foreach ($sname in $structs.Keys) { if ($structs[$sname].Via) { $viaName[$structs[$sname].Via] = $sname } }
    $seen = @{}
    foreach ($sname in $structs.Keys) {
      $seen[$sname] = $true
      $sd = $structs[$sname]
      if ($null -eq $sd.Body) { & $chk $false "struct RK3588GPU_$sname = $($sd.Via) defined in $wh"; continue }
      $hf = @()
      foreach ($fm in [regex]::Matches($sd.Body, '(\w+)\s+(\w+)\s*(?:\[\s*(\w+)\s*\])?\s*;')) {
        $ct = $fm.Groups[1].Value
        $t = if ($tmap.ContainsKey($ct)) { $tmap[$ct] } elseif ($ct -like 'RK3588GPU_*') { $ct.Substring(10) } elseif ($viaName.ContainsKey($ct)) { $viaName[$ct] } else { "?$ct" }
        $cnt = ''
        if ($fm.Groups[3].Success) {
          $cv = $fm.Groups[3].Value
          $cnt = if ($cv -match '^\d+$') { $cv } elseif ($allDefs.ContainsKey($cv)) { "$($allDefs[$cv])" } else { "?$cv" }
        }
        $hf += "{0}:{1}{2}" -f $fm.Groups[2].Value, $t, $(if ($cnt) { "[$cnt]" } else { '' })
      }
      if (-not $L.ContainsKey($sname)) { & $chk $false "header struct RK3588GPU_$sname known to this script"; continue }
      $mine = ($LayoutSpec[$sname] -split '\s+' | Where-Object { $_ }) -join ' '
      $theirs = $hf -join ' '
      & $chk ($mine -ceq $theirs) ("struct RK3588GPU_{0}: fields match ({1} fields)" -f $sname, $hf.Count)
      if ($mine -cne $theirs) { Out-Line "        header: $theirs"; Out-Line "        script: $mine" }
    }
    foreach ($s in $LayoutSpec.Keys) { if (-not $seen.ContainsKey($s)) { & $chk $false "struct RK3588GPU_$s found in the header" } }
    # C_ASSERT
    foreach ($m in [regex]::Matches($hNoCmt, 'C_ASSERT\s*\(\s*sizeof\s*\(\s*RK3588GPU_(\w+)\s*\)\s*==\s*(\d+)\s*\)')) {
      $s = $m.Groups[1].Value; $v = [int]$m.Groups[2].Value
      & $chk ($L.ContainsKey($s) -and $L[$s].Size -eq $v -and $ExpectSize[$s] -eq $v) ("C_ASSERT sizeof RK3588GPU_{0} == {1}" -f $s, $v)
    }
    foreach ($m in [regex]::Matches($hNoCmt, 'C_ASSERT\s*\(\s*FIELD_OFFSET\s*\(\s*RK3588GPU_(\w+)\s*,\s*(\w+)\s*\)\s*==\s*(\d+)\s*\)')) {
      $s = $m.Groups[1].Value; $f = $m.Groups[2].Value; $v = [int]$m.Groups[3].Value
      & $chk ($L.ContainsKey($s) -and $L[$s].By.ContainsKey($f) -and $L[$s].By[$f].Offset -eq $v) ("C_ASSERT FIELD_OFFSET RK3588GPU_{0}.{1} == {2}" -f $s, $f, $v)
    }
    & $chk ($h -match '0xd4ababd3,\s*0xe6ef,\s*0x4362') 'GUID_DEVINTERFACE_RK3588GPU {D4ABABD3-E6EF-4362-...}'
    & $chk ($h -match [regex]::Escape('L"\\DosDevices\\rk3588gpu"')) 'symbolic link \DosDevices\rk3588gpu (user mode \\.\rk3588gpu)'
    # WDDM 驱动：-Header 同目录的 rk3588gpu_wddm.h（属性位与入出参大小由 -EmitC 的 C_ASSERT 在编译期核对）
    if ($wt) {
      Out-Line "selftest: escape table against $wh"
      $hdrEsc = [ordered]@{}
      foreach ($m in [regex]::Matches($wt, '(?m)^\s*P\(X,\s*(\w+),\s*(0x[0-9A-Fa-f]+),')) { $hdrEsc[$m.Groups[1].Value] = [Convert]::ToInt32($m.Groups[2].Value.Substring(2), 16) }
      & $chk ($hdrEsc.Count -eq $EscDefs.Count) ("RKGPU_ESC_TABLE rows: header {0}, script {1}" -f $hdrEsc.Count, $EscDefs.Count)
      foreach ($n in $EscDefs.Keys) { & $chk ($hdrEsc.Contains($n) -and $hdrEsc[$n] -eq $EscDefs[$n][0]) ("RKGPU_ESC_{0} = 0x{1:X3}" -f $n, $EscDefs[$n][0]) }
      foreach ($n in $hdrEsc.Keys) { if (-not $EscDefs.Contains($n)) { & $chk $false "header escape code $n known to this script" } }
      $mc = [regex]::Match($wt, '#define\s+RKGPU_ESC_COUNT\s+(\d+)u?')
      & $chk ($mc.Success -and [int]$mc.Groups[1].Value -eq $EscCount) "RKGPU_ESC_COUNT = $EscCount"
      $blk = [regex]::Match($wt, '(?s)#define\s+RKGPU_DIAG_DDI_LIST\(X\)(.*?)#define\s+RKGPU_DIAG_DDI_ENUM')
      # 同 install-gpu.ps1 的写法：空结果时 $hdrDdi 会是 $null，下一行 .Count 在 StrictMode 下抛；套 @()
      $hdrDdi = @(if ($blk.Success) { @([regex]::Matches($blk.Groups[1].Value, 'X\((\w+)\)') | ForEach-Object { $_.Groups[1].Value }) } else { @() })
      & $chk (($hdrDdi -join ',') -ceq ($DdiNames -join ',')) ("RKGPU_DIAG_DDI_LIST: {0} names in order (script {1})" -f $hdrDdi.Count, $DdiNames.Count)
    } else {
      Out-Line "  info  $wh not found: escape table not compared"
    }
    $bad = $script:selfBad
  }
  if ($EmitC) {
    $c = [Collections.Generic.List[string]]::new()
    $c.Add('/* abi-check.c - generated by tools\gpudiag.ps1 selftest -EmitC: every layout, constant and IOCTL code gpudiag.ps1 uses, */')
    $c.Add('/* as compile-time checks against driver\rk3588gpu_ioctl.h. Compile only (cl /c); a failing C_ASSERT = a mismatch.      */')
    $c.Add('#include <windows.h>'); $c.Add('#include <winioctl.h>'); $c.Add('#include "rk3588gpu_ioctl.h"'); $c.Add('')
    $ctype = @{ i32 = 'LONG'; u32 = 'ULONG'; u64 = 'ULONG64'; char = 'CHAR'; u8 = 'UCHAR'; u16 = 'USHORT' }
    foreach ($s in $LayoutSpec.Keys) {
      $c.Add(("C_ASSERT (sizeof (RK3588GPU_{0}) == {1});" -f $s, $L[$s].Size))
      foreach ($f in $L[$s].Fields) {
        $c.Add(("C_ASSERT (FIELD_OFFSET (RK3588GPU_{0}, {1}) == {2});" -f $s, $f.Name, $f.Offset))
        $c.Add(("C_ASSERT (RTL_FIELD_SIZE (RK3588GPU_{0}, {1}) == {2});" -f $s, $f.Name, ($f.ElemSize * $f.Count)))
        if (-not $f.IsStruct) {
          $elem = if ($f.Type -eq 'char') { "{0}[0]" -f $f.Name } elseif ($f.IsArray) {
            $x = $f.Name; foreach ($d in $f.Dims) { $x += '[0]' }; $x
          } else { $f.Name }
          $c.Add(("C_ASSERT (sizeof (((RK3588GPU_{0} *)0)->{1}) == sizeof ({2}));" -f $s, $elem, $ctype[$f.Type]))
        }
      }
    }
    $c.Add('')
    foreach ($n in $K.Keys) {
      $lit = if ([uint64]$K[$n] -gt 0xFFFFFFFFL) { '0x{0:X}ULL' -f [uint64]$K[$n] } else { '0x{0:X}u' -f [uint64]$K[$n] }
      if ($n -in $KOptional) { $c.Add("#ifdef RK3588GPU_$n"); $c.Add("C_ASSERT (RK3588GPU_$n == $lit);"); $c.Add('#else'); $c.Add("#pragma message (""RK3588GPU_$n not defined in the header; gpudiag.ps1 uses $lit"")"); $c.Add('#endif') }
      else { $c.Add("C_ASSERT (RK3588GPU_$n == $lit);") }
    }
    foreach ($n in $IoctlDefs.Keys) { $c.Add(("C_ASSERT (IOCTL_RK3588GPU_{0} == 0x{1:X8}u);" -f $n, $Ioctl[$n])) }
    # WDDM 驱动：rk3588gpu_wddm.h（与 rk3588gpu_ioctl.h 同目录，check-abi.ps1 的 /I 已含）——信封常量、属性位、码表逐行（属性/入出参
    # 大小，经 RKGPU_ESC_ATTR_LIST 展开：表里多一行少一行都编不过）、信封与 0xE01 计数块逐字段、KMDF 结构的 rkgpu_esc_* 别名
    $c.Add('')
    $c.Add('#include "rk3588gpu_wddm.h"')
    $wconst = [ordered]@{
      RKGPU_ESC_MAGIC = $W.ESC_MAGIC; RKGPU_WDDM_ABI_VERSION = $W.ABI; RKGPU_ESC_ARGS_OFFSET = $W.ARGS_OFFSET; RKGPU_ESC_MAX_SIZE = $W.MAX_SIZE
      RKGPU_ESC_LOOPBACK_DATA_OFFSET = $W.LOOPBACK_DATA_OFFSET; RKGPU_DIAG_MAGIC = $W.DIAG_MAGIC; RKG_QAI_PRIV_MAGIC = $W.QAI_PRIV_MAGIC
      RKG_QAI_PRIV_PAYLOAD_OFFSET = $W.QAI_PRIV_PAYLOAD_OFFSET; RKG_QAI_VERSION_BYTES_V1 = $W.QAI_VERSION_BYTES_V1
      RKG_QAI_VERSION_BYTES = $W.QAI_VERSION_BYTES; RKG_QAI_VERSION_HW_OFFSET = $W.QAI_VERSION_HW_OFFSET
      RKG_QAI_VERSION_BYTES_HW = $W.QAI_VERSION_BYTES_HW; RKG_QAI_VERSION_LUID_OFFSET = $W.QAI_VERSION_LUID_OFFSET
      RKGPU_ESC_COUNT = $EscCount; RKGPU_DIAG_DDI_COUNT = $DdiNames.Count
      RKGPU_DISP_STATE_VERSION_1 = $W.DISP_STATE_VERSION_1; RKGPU_DISP_STATE_VERSION = $W.DISP_STATE_VERSION
    }
    foreach ($n in $wconst.Keys) { $c.Add(("C_ASSERT ((unsigned long long)({0}) == 0x{1:X}ull);" -f $n, [uint64]$wconst[$n])) }
    foreach ($n in $EscF.Keys) { $c.Add(("C_ASSERT ((unsigned long long)(RKGPU_ESCF_{0}) == 0x{1:X}ull);" -f $n, $EscF[$n])) }
    foreach ($n in $EscDefs.Keys) {
      $d = $EscDefs[$n]
      $c.Add(("#define GD_C_{0} 0x{1:X}ull" -f $n, $d[0])); $c.Add(("#define GD_F_{0} 0x{1:X}ull" -f $n, $d[1]))
      $c.Add(("#define GD_I_{0} {1}ull" -f $n, $d[2])); $c.Add(("#define GD_O_{0} {1}ull" -f $n, $d[3]))
    }
    $c.Add('#define GD_ESC_ROW(n, c, f, i, o) C_ASSERT ((unsigned long long)(c) == GD_C_##n && (unsigned long long)(f) == GD_F_##n && (unsigned long long)(i) == GD_I_##n && (unsigned long long)(o) == GD_O_##n);')
    $c.Add('RKGPU_ESC_ATTR_LIST (GD_ESC_ROW)')
    foreach ($s in $WTypeName.Keys) {
      $t = $WTypeName[$s]
      $c.Add(("C_ASSERT (sizeof ({0}) == {1});" -f $t, $L[$s].Size))
      foreach ($f in $L[$s].Fields) {
        $c.Add(("C_ASSERT (FIELD_OFFSET ({0}, {1}) == {2});" -f $t, $f.Name, $f.Offset))
        $c.Add(("C_ASSERT (RTL_FIELD_SIZE ({0}, {1}) == {2});" -f $t, $f.Name, ($f.ElemSize * $f.Count)))
        if (-not $f.IsStruct) {
          $elem = if ($f.Type -eq 'char') { "{0}[0]" -f $f.Name } elseif ($f.IsArray) {
            $x = $f.Name; foreach ($d in $f.Dims) { $x += '[0]' }; $x
          } else { $f.Name }
          $c.Add(("C_ASSERT (sizeof ((({0} *)0)->{1}) == sizeof ({2}));" -f $t, $elem, $ctype[$f.Type]))
        }
      }
    }
    [IO.File]::WriteAllLines($EmitC, $c, $Utf8)
    Out-Line "selftest: wrote $EmitC ($($c.Count) lines)"
  }
  if ($bad) { Out-Line "selftest: FAIL ($bad mismatches)"; Set-Exit 2 } else { Out-Line 'selftest: OK' }
}

# 打印脚本开头注释里 .DESCRIPTION 一节（不依赖 Get-Help 的对象结构）
function Show-Usage {
  $src = [IO.File]::ReadAllText($PSCommandPath)
  $m = [regex]::Match($src, '(?s)\.DESCRIPTION\s*\r?\n(.*?)\r?\n\.PARAMETER')
  if ($m.Success) { Out-Text $m.Groups[1].Value } else { Out-Line 'see the comment at the top of gpudiag.ps1' }
}

# =====================================================================================================================
# 主流程
# =====================================================================================================================
$cmdLine = 'gpudiag ' + (@($Cmd) + $Rest -join ' ')
foreach ($p in $PSBoundParameters.Keys) {
  if ($p -in 'Cmd', 'Rest', 'PassThru', 'LogDir') { continue }
  $v = $PSBoundParameters[$p]
  $cmdLine += if ($v -is [switch]) { if ($v) { " -$p" } else { '' } } else { " -$p $v" }
}
$needsDevice = $Cmd -notin 'help', 'selftest' -and -not ($Cmd -eq 'log' -and ($Saved -or $Kernel))
# 模拟模式（电脑上测试）绝不写缺省的 C:\rock5t\gpu\logs：没显式给 -LogDir 就改到 %TEMP%
if ($script:Mock -and -not $PSBoundParameters.ContainsKey('LogDir')) { $LogDir = Join-Path ([IO.Path]::GetTempPath()) 'rk3588gpu-mock-logs' }
if ($Cmd -notin 'help', 'selftest') {
  try {
    if (-not (Test-Path -LiteralPath $LogDir)) { New-Item -ItemType Directory -Force $LogDir | Out-Null }
    $script:LogPath = Join-Path $LogDir ('gpudiag-{0}.log' -f (Get-Date -Format 'yyyyMMdd'))
  } catch { [Console]::Error.WriteLine("gpudiag: warning: no log file ($($_.Exception.Message))") }
}
$t0 = [Diagnostics.Stopwatch]::StartNew()
Write-DiagLog ''
Write-DiagLog ('===== {0}  {1}  (pid {2}{3})' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss.fff zzz'), $cmdLine, $PID, $(if ($script:Mock) { ', MOCK' } else { '' }))
$script:Pre = $null
$logStart = $null
try {
  if ($Cmd -eq 'powercycle') { $powerCycleArgs = Get-PowerCycleArgs $Rest }
  if ($Cmd -eq 'snapshot' -and $Rest.Count -gt 0) {
    throw [Management.Automation.PSArgumentException]::new("snapshot takes no positional arguments (use -Tail <n> for log lines)")
  }
  if ($needsDevice) {
    if (-not (Resolve-Transport)) { throw [OperationCanceledException]::new() }   # WDDM Escape / KMDF IOCTL / mock
    $g = Get-State
    if ($Cmd -eq 'snapshot') {
      if ($g.Io.Error) {
        $script:PreIo = $g.Io
        if (Test-RightsDenied $g.Io) { $script:PreDenied = $true }
      } elseif ($g.State.Size -ne $L.STATE.Size -or $g.State.AbiVersion -ne $AbiVersion) {
        $script:PreBadAbi = ('size={0},abi={1}' -f $g.State.Size, $g.State.AbiVersion)
      } else {
        $script:Pre = $g.State
        Write-DiagLog ('pre: driver {0}, hw {1}, log_total {2}' -f $script:Pre.DriverVersion, $HwNames[[int]$script:Pre.HwState], $script:Pre.LogTotal)
      }
    } elseif ((Test-RightsDenied $g.Io) -and $Cmd -notin $NeedsPreState) {
      # 0x800 与 0x801 是管理级码：调用方不是 elevated 管理员时驱动在权限一步拒绝，开头的核对做不了。信封已经过了
      # 驱动的 ABI 与码表入出参大小两步才被拒，所以照常发本命令的码，每个码的权限由驱动按码表再判一次。
      $script:PreDenied = $true
      Out-Line ("note: get_state: driver status {0}: this process is not an elevated administrator, so the ABI check and the driver log tail are skipped; '{1}' sends its own codes and the driver checks the rights of each" -f (Format-St1 $g.Io.Status), $Cmd)
      Write-DiagLog 'pre: GET_STATE refused at the rights check (not an elevated administrator): ABI check and log tail skipped'
    } else {
      if (-not (Test-IoOk $g.Io 'get_state')) { throw [OperationCanceledException]::new() }
      $script:Pre = $g.State
      if ($script:Pre.Size -ne $L.STATE.Size -or $script:Pre.AbiVersion -ne $AbiVersion) {
        Out-Line ("ERROR: ABI mismatch: driver reports Size {0} AbiVersion {1}, this gpudiag.ps1 expects {2} / {3}; use the gpudiag.ps1 of the same package" -f $script:Pre.Size, $script:Pre.AbiVersion, $L.STATE.Size, $AbiVersion)
        Set-Exit 2; throw [OperationCanceledException]::new()
      }
      Write-DiagLog ('pre: driver {0}, hw {1}, log_total {2}' -f $script:Pre.DriverVersion, $HwNames[[int]$script:Pre.HwState], $script:Pre.LogTotal)
      if ($Cmd -ne 'log') { $logStart = Get-LogEnd }
    }
  }
  switch ($Cmd) {
    'help' { Show-Usage }
    'state' { Invoke-CmdState }
    'pmu' { Invoke-CmdPmu }
    'log' { Invoke-CmdLog }
    'read' { Invoke-CmdRead }
    'write' { Invoke-CmdWrite }
    'regs' { Invoke-CmdRegs }
    { $_ -in 'rphys', 'peek' } { Invoke-CmdRphys }
    { $_ -in 'wphys', 'poke' } { Invoke-CmdWphys }
    'power' { Invoke-CmdPower }
    'powercycle' { Invoke-CmdPowerCycle @powerCycleArgs }
    'reset' { Invoke-CmdReset }
    'l2' { Invoke-CmdL2 }
    'irqtest' { Invoke-CmdIrqTest }
    'fw' { Invoke-CmdFw }
    'ping' { Invoke-CmdPing }
    'as0' { Invoke-CmdAs0 }
    'mcu' { Invoke-CmdMcu }
    'acpi' { Invoke-CmdAcpi }
    'engine' { Invoke-CmdEngine }
    'bringup' { Invoke-CmdBringup }
    'loopback' { Invoke-CmdLoopback }
    'counters' { Invoke-CmdCounters }
    'escctx' { Invoke-CmdEscCtx }
    'disp' { Invoke-CmdDisp }
    'ports' { Invoke-CmdPorts }
    'flipreject' { Invoke-CmdFlipReject ([uint32](ConvertTo-Num (Get-Arg 0 'value') 'value' 0xFFFFFFFFL)) }
    'disp-reset' { Invoke-CmdDispReset }
    'link' { Invoke-CmdLink }
    'vop2' { Invoke-CmdVop2 }
    'wire' { if ($PSBoundParameters.ContainsKey('Port')) { Invoke-CmdWire @([int]$Port) } else { Invoke-CmdWire @(0, 1) } }
    'hdcp' { Invoke-CmdHdcp }
    'video' { Invoke-CmdVideo }
    'snapshot' { Invoke-CmdSnapshot }
    'selftest' { Invoke-CmdSelftest }
  }
} catch [OperationCanceledException] {
  # 已经打印过错误
} catch [Management.Automation.PSArgumentException] {
  Out-Line "usage error: $($_.Exception.Message)  (gpudiag.ps1 help)"
  Set-Exit 2
} catch {
  Out-Line ("ERROR: {0}" -f $_.Exception.Message)
  Write-DiagLog ($_.ScriptStackTrace)
  Set-Exit 2
} finally {
  if ($null -ne $logStart) {
    $d = Read-DriverLog $logStart
    if (-not $d.Error -and $d.Text) {
      $script:DriverLogText = $d.Text
      Out-Line ("--- driver log (+{0} bytes{1})" -f $d.Text.Length, $(if ($d.Dropped) { ", $($d.Dropped) dropped" } else { '' }))
      Out-Text $d.Text
    }
  }
  $fails = @($script:Checks | Where-Object { -not $_.Ok -and -not $_.Soft })
  if ($fails) {
    foreach ($c in $fails) {
      $wantTxt = if ($c.PSObject.Properties['ExpectedText'] -and $c.ExpectedText) { "$($c.ExpectedText)" } else { "$($c.Expected)" }
      $gotTxt = if ($c.PSObject.Properties['ActualText'] -and $c.ActualText) { "$($c.ActualText)" } else { "$($c.Actual)" }
      Out-Line ('ERR gpudiag case={0} obj={1} field=check want={2} got={3}' -f (Format-DiagToken $Cmd), (Format-DiagToken $c.Name), (Format-DiagToken $wantTxt), (Format-DiagToken $gotTxt))
    }
    Out-Line ("CHECK FAILED: {0}" -f (($fails | ForEach-Object { $_.Name }) -join ', '))
  }
  Write-DiagLog ('===== end exit={0} ({1:N0} ms)' -f $script:ExitCode, $t0.Elapsed.TotalMilliseconds)
  if ($script:LogPath -and $Cmd -ne 'log') { [Console]::Out.WriteLine("logged: $($script:LogPath)") }
}
if ($PassThru) {
  [pscustomobject]@{
    Cmd = $cmdLine; ExitCode = $script:ExitCode; Ok = ($script:ExitCode -eq 0); Transport = $script:Transport; Pre = $script:Pre; Data = $script:Data
    Checks = $script:Checks.ToArray(); Calls = $script:Calls.ToArray(); DriverLog = $script:DriverLogText; LogPath = $script:LogPath
  }
}
exit $script:ExitCode
