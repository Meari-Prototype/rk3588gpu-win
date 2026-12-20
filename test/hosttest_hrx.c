// hosttest_hrx.c：采集驱动纯函数的主机自测。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（组名用文档号）：
// - HRX-CAP-AVS-DRV（资源解析，hrx_calc.h）：真实输入为 HRX0 的 _CRS 的真实顺序
//   （docs/hdmi-rx/capture/controller/design.md "HRX-CAP-CTRL-ACPI ACPI 节点"一节）：
//   内存 0xFDEE0000 + 0x6000，中断 GSIV 211（电平、高有效、独占），GpioInt \_SB.GPI2
//   第 15 脚（双沿，转换后带 CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT 标志）。
//   开发板还没有 Windows 下的转换后读数，中断向量按 _CRS 字面值输入（211 与脚号 15）；
//   上板读数写进 controller/platform.md 的"开发板读数"一节后，作为第二组输入补进本文件。
//   其余各组按设计的规则表输入设想值：没有第二个中断、第二个中断不带 SECONDARY
//   标志、内存长度 0x5000（不足）、起点不是 0xFDEE0000、多一块内存、没有内存、
//   没有中断、多一个未知描述符、窗口长于 0x6000。
// - HRX-CAP-CTRL-REG（快照解码与判定，hrx_regs.h / hrx_calc.h）：
//   快照表（29 项的块与偏移，controller/design.md "快照"表）、
//   两组开发板实测输入（controller/platform.md "开发板读数"：Armbian 一组、Windows 运行中
//   一组；没有读数的项按该节说明处理，掩码如实）与全开、全关两组（输入设想值，覆盖
//   "能否上电"4 项与"能否访问"3 项的全部不满足分支）。频率按文档的母钟取值计算：
//   GPLL 1188 MHz、CPLL 1500 MHz、AUPLL 786.432 MHz、晶振 24 MHz；
//   clk_hdmitrx_refsrc 的半分频除数 = 码×2+3（Linux clk-half-divider.c 的公式）。
// - HRX-CAP-CTRL-PWR（上电与下电的步骤表与执行器，hrx_calc.h）：步骤表逐项与
//   controller/design.md 的"上电步骤表""下电步骤表"对照（偏移、写值含写使能、回读核对）；
//   执行器在模拟寄存器上运行（CRU/GRF/IOC 的高 16 位写使能语义，接收控制器寄存器整字写）。
//   输入：
//   初始寄存器取 platform.md"开发板读数"的 Armbian 一组（PMU1CRU、IOC、VO1_GRF 该组没有
//   读数，按该节说明取 0）；第 16、18 步跳过的分支用设想输入（PCLK_VO1GRF 已打开）；
//   回读不符与恢复失败的注入值是设想值（核对期望值按掩码取反）。
// - HRX-CAP-AVS-PROP（诊断结构的布局与专属输入，hrx_diag.h）：结构与字段偏移逐项锁定——
//   hrxdiag（tools/hrxdiag.ps1）按这些偏移解码驱动与工具共用的结构（STATE、LOG、POWER、
//   PROBE、SIGNAL 与只读探测的 11 个偏移）；加字段、改布局时对应结构的版本常量递增，本节与
//   hrxdiag 同步更新。STATE 的布局版本是 6（原因槽由 96 增到 128，Reject 之后的字段各后移
//   2176 字节，总大小 9200 = HRX_DIAG_STATE_SIZE）；SIGNAL 的版本是 1（224 字节，信号描述、
//   原始读数与三个锁定条件按 hrx_calc.h 的结构整体放入）。去重键总数（diag reject keys）
//   扫描 hdmirx\ 的源码（注释与预处理行除外）数出四种来源的键：HrxLogRejectOnce 的字面量键、
//   HrxHwLogNotReady 与开关拒绝的键、各守卫的 What；核对总数不超过 HRX_DIAG_REJECT_SLOTS，
//   且每个非字面量的键参数都出自转发表里的函数（新增转发函数不补表时本组失败）。专属输入的核对覆盖长度不足、恰好 4 字节与多于 4
//   字节三种输入；恰好 4 字节的一组用开发板实测的 28 字节请求（KSPROPERTY 24 字节加 4
//   字节参数，hrxdiag 的 probe 0、probe 1 与 power on）原样输入。拒绝路径的出参
//   （diag reject）按 hrx_diag.h 的字段偏移填写、按 hrxdiag 读的字节偏移取回，返回值取
//   开发板实测的 STATUS_DEVICE_NOT_READY 与 STATUS_DEVICE_DATA_ERROR；快照比较排除
//   SYS_GRF 0x384 与 GPIO2 0x070 两项实时输入，输入是 227-hrx-log.txt 里只差这两项的两份快照。
//   SIGNAL 的解码规则另成一组（diag signal）：输入是 1920x1080p59.94 的解码结果与由它
//   反推的原始读数（不是开发板读数），核对工具按偏移读到的宽高、v 后沿、像素时钟、帧率
//   分子分母与锁定条件，以及锁定条件之一消失时的未锁定判决。FRAME 的出参（HRX_DIAG_FRAME，
//   属性号 9、版本 1、432 字节）同样逐字段锁定：头、模式、缓冲池布局、导出帧的序号与时刻、
//   文件路径（128 个 16 位单元）、事件计数、七个环计数、转换耗时与六个寄存器读回；
//   拒绝路径（diag reject）按开发板实测的 STATUS_DEVICE_NOT_READY 与 STATUS_DEVICE_BUSY
//   填 Result，写成字节后按 hrxdiag 读的偏移取回、断言不为 0。标准属性（std props）核对
//   PROPSETID_VIDCAP_VIDEODECODER 三个出参与 PROPSETID_VIDCAP_DROPPEDFRAMES 出参的大小
//   （KSPROPERTY 头 24 字节加字段）与 SignalLocked 的判定（已锁定且受支持，avstream/
//   design.md 的"标准属性"；判定规则在 hrx_filter.c 的处理函数里，本节按同一规则复核）：
//   真实输入是开发板实测的 1080p 读数（BoardRawDiag）解码出的信号描述——判 1，同一描述
//   未锁定判 0，宽 4098（超过能力上限，不受支持）判 0。
// - HRX-CAP-CTRL-EDID（两档 EDID 的生成，hrx_edid.h；写 EDID 的四项寄存器序列与写入后的
//   校验纯函数 HrxVerifyEdidWrite，hrx_calc.h）：生成部分输入是 controller/design.md
//   "HRX-CAP-CTRL-EDID"一节的内容表与 controller/platform.md"EDID 与 CTA-861"的时序取值；
//   解析核对另编译 driver/dispout_edid.c，用 RkgDispEdidParseEx 解析生成的 EDID（该文件
//   只编译，不修改）。写序列核对四项（寄存器、掩码、写值与次序），第 1 项按开发板实测的
//   PHY_CONFIG 0x00000103 算出清两位后的 0x00000100。校验纯函数在模拟存储上
//   核对四种情况：第一遍从第 1 字节起、第二遍从第 0 字节起判一致，第 0 档第一遍相等 107、
//   第 1 档 97（开发板实测）；两遍都从第 0 字节起判一致、第一遍 256；两遍都从第 1 字节起
//   判不一致、首个不同偏移 0；存储里有一字节确实写错判不一致、偏移与两个值都对。读起点
//   错开一位的模型按开发板实测构造：越界取 0x00，前 8 字节 FF FF FF FF FF FF 00 49。
//   等待回调核对按次序调用两次、每次 10 ms。输入是两档 HrxBuildEdid 与开发板实测取值。
//   另有开发板实测的 256 × 0x71 读回（HPD 已置、信号源读过之后）进校验：判不一致、只有 1 个取值。
//   读出与期望字节的比较 HrxEdidCompare（edid compare 组）输入开发板实测的三种读回：256 × 0x71、
//   256 × 0x00（掩码写成位号时）、错开一个字节（相等 107），另加一致、存着另一档、末字节写错、
//   0 个字节；不同取值个数用另一种算法对照。
//   DDC 两根线与 HPD 脚的电平采样（ddc lines 组，HrxGpio3Readable 与 HrxDdcBusCount）：门控判定输入
//   开发板实测的 CLKGATE_CON(17) = 0x00000000；GPIO3 的 EXT_PORT 在开发板上还没有读过，计数用设想值。
// - HRX-CAP-CTRL-HPD（5V 去抖，hrx_calc.h 的 HrxFiveVDebounce）：间隔 1 ms 采样 10 次、
//   至少 7 次为 0 判"有 5V"（controller/design.md"5V 检测"），覆盖 7 次与 6 次低电平的
//   边界与全低、全高、乱序 7 次低；采样值是设想值（开发板实测只有单次电平：platform.md
//   "开发板读数"Windows 一组的 GPIO2 0x070 = 0xFF1137CB，bit15 = 0，已在本文件的
//   decode: Windows 组核对）。五种接线（没接、回接第二个口的下电与上电、拔下的上电中与
//   下电）实测 10 次采样全是低，本组逐行输入并核对去抖的结论。5V 检测脚的配置序列
//   （hrx_calc.h 的 HrxBuildFiveVPinPlan）用开发板实测的寄存器读数核对：
//   BUS_IOC 0x04C = 0x00000099、VCCIO3_5_IOC 0x124 = 0x00005F7F（B7 为下拉），
//   写入后 0x124 = 0x00001F7F（B7 不上拉不下拉）。HPD 的读改写用开发板实测的
//   SCDC_CONFIG 0x00001000 核对：掩码 2 把 HPDLOW 置 1 得 0x1002、清 0 得 0x1000，
//   bit0 POWERPROVIDED 与 bit12 保留；位号 1 当掩码会改到 bit0（0x1001）。
// - HRX-CAP-CTRL-SIG（锁定条件、时序与色彩格式的解析，hrx_calc.h 的 HrxSignalLockCondition、
//   HrxSignalDecode、HrxSignalTimingValid、HrxSignalUnsupported）：三个锁定条件的判定；
//   时序的输入由解码结果反推，不是开发板读数——依据是开发板那次锁定的解码结果
//   （1920x1080p59.94、总长 2200x1125、行前沿 88、行同步 44、
//   行后沿 148、场前沿 4、场同步 5、两个同步极性都为负、像素时钟 148,356,000 Hz）与
//   docs/external/rk3588-hdmirx/registers.md 的字段定义反推：宽高、总长、同步宽与前后沿
//   按寄存器的位拆开，TMDS 时钟按 4 kHz 为单位（148,356,000 ÷ 4000 = 37089）。其余几组
//   （3840×2160 30 Hz、1280×720 60 Hz、720×480 59.94 Hz、1080i 隔行）按同一规则构造，
//   同样是反推值。覆盖：四种色彩格式、AVI 信息帧缺失（版本或长度不符）与为缺省值时的
//   VIC 规则、DVI 模式、每条合理性规则各一个不通过的输入、三条"不支持"（宽大于 4096、
//   高大于 2160、像素时钟在 20～600 MHz 之外）。
// - HRX-CAP-CTRL-SIG-STATE（信号状态机的状态转换，hrx_calc.h 的 HrxSignalTransition）：
//   逐行覆盖 controller/design.md "状态转换"表的六行（IDLE 有 5V、WAIT 判定锁定条件、
//   WAIT 超过上限、WAIT 与 LOCKED 没有 5V、LOCKED 信号变化、LOCKED 的 SCDC 时钟比），
//   另加上限前一个周期（4619 ms）与上限当周期（4620 ms）、第 5 次与第 6 次失败的边界、
//   合理性检查的重读次数（第 9 次还没有翻转、第 10 次翻转同步极性、第 20 次还在重读、
//   第 21 次按未锁定处理）、重读次数在一次锁定尝试的边界上归零（用满 20 次失败后的下一次
//   尝试从 0 计数并走完整的进入锁定序列、信号变化回到 WAIT 后重新在第 10 次翻转极性）
//   与每条合理性规则各自的原因码。另核对 HPD 的两个动作在动作列表里的位置：IDLE 有 5V
//   时置 HPD 排在最前（子模块初始化与 PHY 配置之前），去抖后没有 5V（WAIT 与 LOCKED
//   两处）与等待锁定失败（4620 ms 超时与 20 次重读仍不通过）时列表里都有撤销 HPD，
//   信号变化时列表里没有撤销 HPD（源还接着，厂商的信号变化路径是重新置位）。
//   按原样输入的开发板实测值：
//   厂商驱动那次锁定的日志"i:340"（按每次 7.0～7.7 ms 算是 2380 ms，在 4620 ms 的上限之内）
//   与同一批的解码结果 1920x1080p59.94（反推值，不是开发板读数）。
// - HRX-CAP-CTRL-SIG-THREAD（信号线程的一轮处理，hrx_calc.h 的 HrxSignalPlanRound、
//   HrxSignalActionKind、HrxSignalActionWaitMs、HrxSignalStatePollMs、HrxSignalPublish、
//   HrxSignalNextGeneration）：动作的执行顺序（状态机给出的 7 个动作原样进入执行计划）、
//   单飞闸被占时跳过这一轮的动作且状态与两个计数不变、收到退出请求时不执行动作、两个
//   等待动作各自的毫秒数（300 ms 与 50 ms）与其余动作的种类、三个状态的轮询周期
//   （100、10、20 ms）、信号描述的更新（锁定时写入解码结果，无信号时整份清零）与代号
//   每次变化加 1（到 0xFFFFFFFF 后回到 1）。输入是开发板那次锁定的解码结果
//   1920x1080p59.94（反推值，不是开发板读数）。
// - HRX-CAP-CTRL-SIG-EXIT（信号线程的退出与收尾序列，hrx_calc.h 的 HrxSignalWake、
//   HrxWaitRemainingMs、HrxTeardownNeedGate、HrxTeardownPlan）：等待数组里退出事件排第一、
//   退出请求在任何等待结果之上；5V 变化事件一直置位时主循环在收到退出请求的那一圈退出；等线程
//   的时限自退出请求起算（含 32 位回绕）；线程阻塞时停止设备、移除、进入 D3 与关机通知按闸是否
//   取到的处置（撤销 HPD 与下电、闸留着、映射与上下文），线程已退出的几种作对照。按原样输入的
//   开发板实测值：禁用一直不返回时两份转储里的事件状态（退出请求 1、退出与 5V 变化事件都置位）与
//   控制器状态（IDLE、单飞闸空闲），关机日志的两个时刻（850989 ms 与 855795 ms），0x9F 的
//   参数 2（0x12C 秒）。收尾路径上其余几处等待（teardown waits 组：缓存更新工作项、驱动间接口的
//   状态工作项、日志的落盘工作项与落盘互斥体、启动与收尾序列的互斥体）的时限常量，轮询判定
//   HrxPollStep（先看条件再看时限、恰在时限满足算满足、跨 32 位回绕）在模拟时钟上按 1 ms 与
//   10 ms 两种步长走一遍，释放判定 HrxAsyncMayRelease（超时一律保留执行体会访问的资源）；
//   这几处等待在开发板上还没有超时过，输入是模拟时钟上的退出时刻。
// - HRX-CAP-CTRL-SIG-PHY（子模块初始化与 PHY 配置失败的处理，hrx_calc.h 的 HrxSignalPhyFailed，
//   节名 signal phy fail）：动作列表整份换成"等待锁定失败"的处理（按拔出处理、撤销 HPD、只在
//   第一次写原因）、失败计数加 1、转 IDLE、前 4 次 200 ms 与第 5 次起 1 秒后重试、原因码 14，
//   以及两种状态下的提交（IDLE 那一行不发布信号描述，LOCKED 信号变化那一行发布"无信号"）。
//   HrxSignalTransition 先给出 4 个或 7 个动作，失败处理要能整份替换它们。按原样输入的开发板
//   实测值是 1080p 读数（BoardRawDiag）的三个锁定条件；开发板上 PHY 一直全部成功，失败的
//   PHY 结果是设想值。同一组的 signal timing 一节另加前沿用例：四份开发板实测读数（诊断路径
//   的 1080p、信号线程的 1080p 各一份，720p 两份）与以信号线程那份（BoardRawThread）为底改
//   一个寄存器构造的五行总长偏小的读数（设想值）。
// - HRX-CAP-FDMA-BUF（帧布局，hrx_calc.h 的 HrxFrameLayoutCompute）：存储格式码、DMA_CONFIG6
//   的交换位、Y 与 UV 的行距与偏移、缓冲字节数（按 64 KB 向上取整）与行标志行号，期望值按
//   frame-dma/design.md 的"大小"表算出。覆盖 RGB、4:4:4、
//   4:2:2、4:2:0 四种存储格式的整十行（开发板实测的 1080p 与 720p 在内）、隔行的行标志行号
//   （帧高 1080 为 270，逐行为 540）、五条不支持（宽 4098、高 2162、宽 721、未锁定、位深 30）。
//   按原样输入的开发板实测值：14 个原始读数（DMA_STATUS11 = 0x01111020、DMA_STATUS2 = 0x07800438 等）
//   经 HrxSignalDecode 得到的信号描述——期望 1920×1080 RGB、Y 行距 5760、缓冲 6 225 920 字节、行标志 540。
// - HRX-CAP-FDMA-DMA（缓冲状态机，hrx_calc.h 的 HRX_RING、HRX_COPY_GATE 与取还/释放协调函数）：
//   按 frame-dma/design.md"缓冲状态机"的两张表，并交错核对关闭新取、活动计数与最后归还。
//   逐条核对。4 块逐行：前 6 次事件不处理，第 7 次行标志写块 1、
//   第 7 次 DMA 空闲块 0 完成（序号 1），连续 20 帧每帧取走并归还后完成帧数 14、丢帧 0；不取帧
//   时行标志取最旧的完成块计丢帧 11 次、Take 取序号最大的块（14）、其余两块各计丢帧（合计 13）；
//   只来 DMA 空闲的帧计覆盖 1；隔行只在偶数次处理（第 8、10、12 次，完成 3 帧）；DMA 空闲、
//   行标志与 FIFO 上溢同批（0x184）时先完成再写地址且完成块带"可能不完整"、标记用掉即清除；
//   总线错误（0x1）要求停止 DMA、锁定丢失（0x40）要求唤醒信号线程；2 块与 3 块各跑一遍 20 帧
//   （分配降级后的块数）；中止时复制中的块留待归还、复位后全部回到块 0 为当前。真实输入：
//   开发板实测的 DMA_STATUS10 = 0x0000001C（只核对位定义，不进 OnEvents，说明见
//   TestBufferRing 末尾的真实输入一段）。同一组另有寄存器写值的核对（TestDmaConfigWords，
//   hrx_regs.h 的 HrxDmaConfig1Word、HrxDmaConfig6Update、HrxDmaConfig7Word 与
//   HRX_CTRL_DMA_INT_OPEN_MASK）：真实输入是 BoardRawDiag 解码出的 1080p 信号描述——
//   DMA_CONFIG1 整字 0x12000001（[15:12] 存储格式 0、UV_WID 1、Y_WID 2、ABANDON_EN 1）、
//   DMA_CONFIG6 读改写 bit9（RGB 置 1、4:2:2 清 0，其余位不动）、DMA_CONFIG7 整字
//   0x021C0002（行号 540、锁定帧数 2）、DMA_CONFIG4 的打开位 0x1E7（bit0、1、2、5、6、7、8）。
// - HRX-CAP-FDMA-CONV（格式转换，hrx_conv.h / hrx_conv.c 的 HrxConvPlanInit、HrxConvFrame 与
//   HrxConvFillBlack）：色度与缩放规则按 frame-dma/design.md 的"格式转换"一节，
//   平均的取整 2 个 (a+b+1)>>1、4 个 (a+b+c+d+2)>>2；YCbCr 到 RGB32 与 RGB 到 YCbCr 的公式
//   与系数见 design.md"色彩"一节。覆盖：NV16 到 NV12 的上下两行平均（4×2 的源，UV 第 0 行
//   (10, 200)、第 1 行 (13, 203) → (12, 202)）、NV24 到 NV12 的 2×2 平均（2×2 块的 Cb 为
//   10、11、12、13 → 12）、NV12 到 NV12 不缩放逐字节相同（源行距 1920，输出行距 1920 与 2048
//   两种，行距填充不写）、NV12 到 YUY2 的交织与第 0、1 行用同一行色度、缩放映射表
//   （1920×1080→1280×720 的 MapX[1279] = 1918、MapY[719] = 1078，1280×720→1920×1080 的
//   MapX[1919] = 1279、MapY[1079] = 719）与 4×2→2×2、2×2→4×2 的整帧缩放、黑帧三种输出的
//   首 8 字节与 RGB32 自下而上（第 0 行写在末行）、YCbCr 到 RGB32 的有限/全范围与两种标准
//   （design.md"色彩"一节表的再转回值与全范围三条，NV24 逐像素色度一行核四个值）、BGR24 输入
//   的三个输出（九行色彩值表两种标准的 RGB 到 YCbCr 与再转回 RGB、有限范围展开 16 → 0、
//   235 → 255、126 → 128、10 → 0、240 → 255、到 RGB32 自下而上 2×2 的逐字节结果、到 NV12
//   与 YUY2 的 2×2 与水平色度平均）、输出宽 1919 等七条拒绝。真实输入：开发板实测的 1080p
//   读数（BoardRawDiag）解码出的信号描述——源是 BGR24，计划生成选到 BT.709、全范围不展开
//   的一组；同一时序按 4:2:0 反推一份（宽高取开发板读数，色彩格式改 4:2:0，不是开发板读数）
//   用于缩放计划。
// - HRX-CAP-AVS-FLT（过滤器的模式表与交集，hrx_calc.h 的 HrxModeTableBuild、
//   HrxModeIntersect 与 HrxModeImageBytes）：模式数与顺序按 avstream/design.md 的
//   "数据范围"（第 0 档 13 个、第 1 档 15 个，当前信号排第一且与表中的模式不重复）；
//   帧间隔的容差按设计的 ±0.5%（60 档 165 833～167 668、50 档 199 000～201 000、
//   30 档 331 666～335 335、25 档 398 000～402 000、24 档 414 583～419 169，标称值
//   166 667、200 000、333 333、400 000、416 667）。交集与 biSizeImage（紧密排列）
//   逐项核对：NV12 1920×1080 间隔 166 667 接受、间隔 200 000 对 1080p60 档拒绝、
//   不在三种子类型之内的码拒绝、宽 1919 拒绝、间隔 0 取模式的标称值。数据范围个数
//   是模式数 × 3（13 × 3 = 39），前三个子类型依次 NV12、YUY2、RGB32（顺序常量核对）。
//   真实输入：开发板实测的 1080p 读数（BoardRawDiag）与 720p 读数（BoardRaw720a）
//   解码出的信号描述——1080p 的实测帧间隔 166 662 落在 60 档内，替换该档并保留范围。
// - HRX-CAP-AVS-PIN（引脚处理函数的判定，hrx_calc.h 的 HrxPinInputReady、
//   HrxPinGenerationChanged、HrxPinStride 与 HrxPinFrameAction）：输入画面能否交出按
//   avstream/design.md 的"引脚与帧交付"——未锁定、不受支持或锁定不足 1 秒交无信号帧
//   （HRX_PIN_LOCK_STABLE_100NS 是 1 秒），连续锁定 1 秒以上才从黑色切到输入画面；一个领先
//   边沿的处置按"处理函数"第 2～5 步（"可能不完整"的归还并计丢帧继续取、锁定不足 1 秒的
//   归还并计丢帧交黑帧、可交出的转换交出、节拍到期的黑帧只在无画面可交时写、其余 PENDING）。
//   行距固定为协商格式的紧密值，lSurfacePitch 的 0、正负短值与补齐值都夹到同一结果；
//   同引脚 720p→1080p 的映射表分开核对实际容量与需要量，扩容失败保留旧表，成功后才替换。
//   代号变化判定
//   （持有与当前不同）。真实输入：开发板实测的 1080p 读数（BoardRawDiag）与 720p 读数
//   （BoardRaw720a）解码出的信号描述。
//   同文档的 `dma start fence` 节核对"开始"的挡标志 `HrxDmaStartGate` 与占用凭据的交接：挡
//   标志、开关与控制状态的 8 组取值（挡标志 1 与 2 都判 FENCED，且先于开关与控制状态）；收尾
//   序列置挡之后"停止"关掉 DMA 时的先后（`HrxPinDmaLost` 判 DMA 丢失、`HrxPinStartRetryDue`
//   判重试到期、下电之前控制状态仍是 IDLE 时判 FENCED、"开始"成功而未打开时
//   `HrxPinStartNeedsRetry` 保留重试）与回到 D0 清挡之后可以打开；`FRAME` 导出与采集引脚按
//   同一规则领、放占用凭据（`HrxPinDmaClaimGated` 与 `HrxPinDmaRelease`，起始 serial 41，
//   依次领到 42、43、44，停止失败保留，适配器释放期间拒绝）。真实输入是开发板实测的 1080p
//   读数（BoardRawDiag）解码出的信号描述——计划可建成；置挡、重试与凭据交接的先后在开发板上
//   没有出现过，先后是设想值。
// - HRX-CAP-AUD-SRC（音频的纯函数，hrx_calc.h）：采样率（HrxAudioFsFromAcr）——TMDS 用开发板实测的
//   CMU_TMDSQPCLK_FREQ 读数 37126（0x9106，148 504 000 Hz）与 18562（74 248 000 Hz，
//   audio/platform.md"接收控制器的音频"），N 与 CTS 按寄存器位构造（4096/148500、6272/165000、
//   6144/148500、6272/82500；另 CTS 为 0、N=24576 超出接受范围、原始值恰为 88200），
//   以及 1% 容差的上下边界（48 480 与 48 481、47 520 与 47 519、32 320 与 32 321 Hz）与两档之间的读数。
//   AUPLL 频率（HrxPllRateRk3588）——开发板实测的 AUPLL_CON0～CON2 = 0x00000106、0x00000082、
//   0xFFFF24DD（audio/platform.md，计算得 786 431 991 Hz），另负小数 k、s=0 与 p=0 三个分支，
//   以及 TRM 范围的边界（m 为 63 与 64、s 为 6 与 7、m 为 0 加负小数时返回 0 而不回绕）。
//   时钟计划（HrxAudClkPlan）——AUPLL 786 431 991 Hz 下三种采样率与 ±450 ppm 的分子分母、
//   CLKSEL_CON(139) 写值与实际频率、分子小于 4 且分母为奇数时的放大规则、输入为 0 时的全 0 输出；
//   写入前的判定（HrxAudClkPlanCheck）——AUPLL 范围的上下界、全 0 计划、分子为 0 与分子大于分母。
//   微调（HrxAudTune）——速度式 PI 的逐项算例（死区边界 ±16 与 ±17、首轮不加比例项、积分向零取整、
//   水位回落时比例项抵消、±1000 的上下限）、水位 0 保持、上溢与下溢位要求重设、采样率换档要求重设与
//   FsNow 为 0 不重设；另有闭环仿真：水位按"每 ppm 每轮漂 0.016～0.096 项"的对象模型变化，读数加
//   ±8 项起伏，信号源偏 −950～+950 ppm，4000 轮内水位离目标不超过 300 项，最后 800 轮的平均偏差在
//   ±24 项、平均微调量与信号源偏差相差不超过 60 ppm。FIFO 状态还没有开发板实测读数，增益与范围是
//   按对象模型设的值，接信号源上板后按读数再定。
// - HRX-CAP-AUD-IF（驱动间接口的消息布局，hrx_audio_if.h）：HRX_AUDIO_MSG 的大小 28 与七个字段的
//   偏移（Size 0、Version 4、Type 8、Generation 12、Valid 16、SampleRate 20、Channels 24）、版本 1、
//   两个类型、声道 2 与回调对象名。布局是采集驱动与输入音频驱动两个工程编译时共用的接口契约，
//   输入即两个工程按它编码与解码的取值（audio/design.md"HRX-CAP-AUD-IF"）；消息核对
//   （HrxAudioMsgCheck）另输入 Size 不足与版本不符的边界（Size 27 与 32、Version 0 与 2）。
//   接口还没有在开发板上运行过，没有开发板实测读数。
// - HRX-CAP-AUD-EP（录音端点的纯函数与桥引脚类别，hdmirxaud/aud_calc.h）：桥引脚类别初始化器
//   AUD_BRIDGE_PIN_CATEGORY_INIT 按 GUID 16 字节布局展开为 KSNODETYPE_DIGITAL_AUDIO_INTERFACE
//   （USB 外部终端 0x0602，首字节 0xE2、Data1 = 0xDFF21FE2），并与开发板实测误报为 "Microphone" 时的
//   KSNODETYPE_MICROPHONE（终端 0x0201，Data1 = 0xDFF21BE1）对照；帧字节数、包字节数、包帧数与
//   静音时钟周期（缓冲 19 200 字节、两包、16 位 2 声道 → 每包 9 600 字节、2 400 帧；48 kHz
//   → 周期 500 000（100 ns）、44.1 kHz → 544 217（向下取整）、32 kHz → 750 000）。包缓冲的几何、
//   DMA 环到包缓冲的复制、追账、静音时钟、格式表、INF 一致性，以及拔插与改分辨率期间插孔恒连接与
//   DMA/静音时钟连续切换在节 audio ep packets（输入见该节的函数头：开发板实测的三次建流请求 2 包 ×
//   1 280 / 1 764 / 1 920 字节、板载麦克风的 48 字节设备格式，以及拔插与改分辨率的四条状态消息）。
//   同一节核对 DMA 写位置的换算（`AudCalcDmaWritePos`）：偏移 12064 是开发板实测的起始写位置
//   （48000 Hz、2 包 × 1920 字节），环长 16384 与基址 0x0A3F0000 中前者取 `AUD_DMA_RING_BYTES`、
//   后者是设想值（开发板日志没有记录缓冲的物理地址）；另按评审场景核对"通道没在跑时读到 0"的
//   那一次被跳过、下一次按真实位置只交 512 字节。
// - 输入音频驱动的启动与收尾（hdmirxaud/aud_calc.h，节名 audio prepare）：资源核对
//   （AudCalcCheckResources）——开发板实测：ACPI\RKCP3009\0 收到的翻译后资源为内存 1 块
//   0xFDDF8000+0x1000、中断 1 个（驱动日志 "prepare: memory window is 0xFDDF8000+0x1000"，
//   个数核对已通过），期望合格；窗口常量与 HRXA 的 _CRS（Memory32Fixed 0xFDDF8000, 0x1000）
//   一致；另构造个数 0 与 2、基址 0xFDDF（截掉低 16 位的写法）、0xFDDF9000、4 GB 以上与长度
//   0x2000。收尾等端点工作项的时限 2000 ms，远小于 PnP 等待的 0x12C 秒。
// - 输入音频驱动的 _DSD 解析（hdmirxaud/aud_calc.h 的 AudCalcParseDsd，节名 audio dsd）：缓冲按
//   acpiioct.h 的 V1 布局构造。开发板实测：ACPI.sys 对 HRXA 的 rockchip,rx 交来 type 0、length 8 的
//   整数（驱动日志 "_DSD rockchip,rx is not an integer (type 0, length 8)"），HRXA 写的值为 21、
//   rockchip,dma 为 "DMA2"——这块缓冲（98 字节，rx 的值在偏移 86，长度与偏移按
//   ACPI_METHOD_ARGUMENT_LENGTH 由脚本算出）期望合格。另构造 4 字节整数 21（合格，94 字节）、
//   8 字节 0x100000015（超出 32 位，写出原值）、rx 的类型取 ACPI_METHOD_ARGUMENT_* 其余四个值
//   1～4 与整数长度 2（不是整数）、31/32/4 字节 0xFFFFFFFF（范围）、"DMA1" 与不带结尾 0 的
//   "DMA2" 与整数型的 dma、缺键、未知键与重复键、不带结尾 0 的键、裸字符串成员、头的签名与长度、
//   个数 3、UUID、属性包的类型与越界。
// - 输入音频驱动上下文清理回调的 IRQL 约定（hdmirxaud/aud_calc.h 的 AudCalcCleanupMayTearDown，节名
//   audio cleanup）：判据在 PASSIVE_LEVEL 为 1，APC 1、DISPATCH 2、CLOCK 13 与 255 为 0；另读
//   hdmirxaud\aud_driver.c 里 AudEvtContextCleanup 的函数体（注释清空后），核对两条收尾调用都在、
//   不再按 IRQL 分支跳过、约定由 NT_ASSERT 钉住，且那一行写在对数收尾之前。
// 用法：hosttest_hrx.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS"
// 或 "RESULT: FAIL (n)"；退出码 = 失败条数。编译与运行见 test\run-hrx.ps1。
#include <io.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "hrx_calc.h"
#include "hrx_conv.h"
#include "hrx_diag.h"
#include "hrx_edid.h"
#include "hrx_audio_if.h"
#include "../hdmirxaud/aud_calc.h"
#include "dispout_edid.h"

__declspec(dllimport) int __stdcall QueryPerformanceCounter(long long *lpPerformanceCount);
__declspec(dllimport) int __stdcall QueryPerformanceFrequency(long long *lpFrequency);

// 缓存维护单测的事件记录器：记录整块缓存维护调用与 CPU 读取发生的先后次序。
#define HRX_TEST_CACHE_EVT_SYNC 1u
#define HRX_TEST_CACHE_EVT_READ 2u

typedef struct {
  uint32_t Kind;
  uint32_t Block;
  uint32_t Bytes;
  uint32_t Op;
} HRX_TEST_CACHE_EVENT;

typedef struct {
  HRX_TEST_CACHE_EVENT Evt[32];
  uint32_t             Count;
} HRX_TEST_CACHE_LOG;

static void
TestCacheSyncRecord (void *Context, uint32_t Block, uint32_t Bytes, uint32_t Op)
{
  HRX_TEST_CACHE_LOG *log = (HRX_TEST_CACHE_LOG *)Context;

  if (log->Count < (uint32_t)(sizeof (log->Evt) / sizeof (log->Evt[0]))) {
    log->Evt[log->Count].Kind = HRX_TEST_CACHE_EVT_SYNC;
    log->Evt[log->Count].Block = Block;
    log->Evt[log->Count].Bytes = Bytes;
    log->Evt[log->Count].Op = Op;
    log->Count++;
  }
}

// ---- 检查与分节小计（格式与 test\hosttest_core.c 相同） --------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[96][96];
static int         gSecCount;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

static void
Section (const char *Name)
{
  if (gSecName != NULL && gSecCount < (int)(sizeof(gSummary) / sizeof(gSummary[0]))) {
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-12s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// =====================================================================================================================
// 注册表开关的取值（hrx_calc.h 的 HrxSwitchValue）
// =====================================================================================================================
static void
TestSwitches (void)
{
  Section("switches");
  // 开关只接受 0 与 1：读到的值不在 0、1 时按 0（缺省值同样是 0）。
  Check(HrxSwitchValue(0u) == 0u && HrxSwitchValue(1u) == 1u,
        "the switch keeps 0 and 1");
  Check(HrxSwitchValue(2u) == 0u && HrxSwitchValue(0xFFFFFFFFu) == 0u,
        "a value outside 0 and 1 becomes 0");
}

// =====================================================================================================================
// HdmiRxEnable 的缺省开启（hrx_calc.h 的 HrxSwitchEnableValue）
// =====================================================================================================================
static void
TestSwitchEnable (void)
{
  uint32_t inv;

  Section("switch enable");
  // 开发板实测：判据开始前读回 HdmiRxEnable 为 'absent'（值不存在）——缺省开启。
  Check(HrxSwitchEnableValue(0u, 0u, &inv) == 1u && inv == 0u, "absent value: on (default 1), no reason line");
  Check(HrxSwitchEnableValue(1u, 0u, &inv) == 0u && inv == 0u, "0: off");
  // 开发板实测：判据写 1 之后读回 1。
  Check(HrxSwitchEnableValue(1u, 1u, &inv) == 1u && inv == 0u, "1: on");
  Check(HrxSwitchEnableValue(1u, 2u, &inv) == 1u && inv == 1u, "2: invalid, on with a reason line");
  Check(HrxSwitchEnableValue(1u, 0xFFFFFFFFu, &inv) == 1u && inv == 1u, "0xFFFFFFFF: invalid, on with a reason line");
  Check(HRX_SWITCH_ENABLE_DEFAULT == 1u, "the default is 1");
}

// =====================================================================================================================
// replug 各阶段毫秒差（hrx_calc.h 的 HrxElapsedMsFrom100ns）
// 开发板实测 replug 的 revoke_ms=4267109718 是 24 MHz QPC 出参除以 10000 当起点、再被 10 MHz 的
// 精确中断时间相减的下溢；同一个时钟的 100 ns 返回值与起点毫秒相减、倒挂保护返回 0。
// =====================================================================================================================
static void
TestElapsedMs (void)
{
  Section("elapsed ms");
  // 正常毫秒差：起点 1,200,000 ms，结束 1,200,547 ms → 547 ms；不足 1 ms 的部分舍去。
  Check(HrxElapsedMsFrom100ns(12005470000ull, 1200000u) == 547u,
        "elapsed: 12005470000 (100 ns) from 1200000 ms -> 547 ms");
  Check(HrxElapsedMsFrom100ns(12005479999ull, 1200000u) == 547u,
        "elapsed: sub-millisecond ticks are dropped (547 ms)");
  // 同一毫秒：返回 0。
  Check(HrxElapsedMsFrom100ns(12000000000ull, 1200000u) == 0u,
        "elapsed: same millisecond -> 0");
  Check(HrxElapsedMsFrom100ns(12000009999ull, 1200000u) == 0u,
        "elapsed: same millisecond with 9999 x 100 ns -> 0");
  // 大开机秒数：30 天（2,592,000,000 ms，超过 32 位有符号整数）时差值仍正确。
  Check(HrxElapsedMsFrom100ns(25920001230000ull, 2592000000u) == 123u,
        "elapsed: 30 days uptime (2592000000 ms) -> 123 ms");
  // 输入早于起点：返回 0，不折成 42 亿级（旧算式 (uint32_t)(End/10000 - StartMs) 会得 0xFFFFFFFF）。
  Check(HrxElapsedMsFrom100ns(12000000000ull, 1200001u) == 0u,
        "elapsed: end 1 ms before the start -> 0, not a wrapped 4-billion value");
  Check(HrxElapsedMsFrom100ns(40000000000000ull, 4200000000u) == 0u,
        "elapsed: end 200,000,000 ms before a large 32-bit start -> 0, not a wrapped 4-billion value");
  {
    volatile uint64_t end100ns = 12000000000ull;
    volatile uint32_t oldStartMs = 1200001u;
    uint32_t          wrapped = (uint32_t)((end100ns / 10000ull) - oldStartMs);

    Check(wrapped == 0xFFFFFFFFu,
          "elapsed: the old unsigned subtraction reproduces the wrapped board reading (%u)", wrapped);
  }
}

// =====================================================================================================================
// 就绪结论（hrx_calc.h 的 HrxReadyVerdict、HrxReadyCodeText）与帧 DMA 自检的时限、亮度取点
// =====================================================================================================================
static void
ReadyIn (HRX_READY_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->Enabled = 1u;
  In->ThreadAlive = 1u;
  In->BringUp = HRX_BRINGUP_DONE;
}

static void
TestReadyVerdict (void)
{
  HRX_READY_IN in;
  HRX_READY_OUT out;
  uint32_t c;
  int allText = 1;

  Section("ready verdict");
  ReadyIn(&in);
  in.Enabled = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_SWITCH_OFF && out.Video == HRX_READY_VIDEO_NO_APP && out.Audio == HRX_READY_AUDIO_NA,
        "switch 0: SWITCH_OFF first, video and audio not judged");
  ReadyIn(&in);
  in.BringUp = HRX_BRINGUP_FAILED;
  in.ThreadAlive = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_BRINGUP_FAILED, "bring-up failed is reported even though the thread only waits");
  ReadyIn(&in);
  in.ThreadAlive = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_NO_THREAD, "no thread: NO_THREAD");
  ReadyIn(&in);
  in.BringUp = HRX_BRINGUP_PENDING;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_BRINGUP, "bring-up pending: BRINGUP");
  // 没有 5V、有 5V 等锁定、等锁定失败过（开发板实测的状态 IDLE 0、WAIT 1、LOCKED 2）。
  ReadyIn(&in);
  in.SigState = HRX_SIG_STATE_IDLE;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_NO_SOURCE, "IDLE without 5V: NO_SOURCE");
  in.FiveV = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_WAIT_LOCK, "IDLE with 5V (HPD about to be asserted): WAIT_LOCK");
  in.SigState = HRX_SIG_STATE_WAIT;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_WAIT_LOCK, "WAIT with 5V and no failure: WAIT_LOCK");
  in.FailCount = 3u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_LOCK_FAILED, "WAIT with 3 failures: LOCK_FAILED");
  in.SigState = HRX_SIG_STATE_IDLE;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_LOCK_FAILED, "IDLE with 5V after failures (retrying): LOCK_FAILED");
  // 锁定：开发板实测 1920x1080p60 HDMI，音频 48000 Hz 有效，没有应用在采集。
  ReadyIn(&in);
  in.SigState = HRX_SIG_STATE_LOCKED;
  in.FiveV = 1u;
  in.AudioValid = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_OK && out.Video == HRX_READY_VIDEO_NO_APP && out.Audio == HRX_READY_AUDIO_VALID,
        "locked 1080p60 HDMI with audio, no application: OK, NO_APP, VALID");
  in.DmaOpen = 1u;
  in.FramesInWindow = 60u;
  HrxReadyVerdict(&in, &out);
  Check(out.Video == HRX_READY_VIDEO_FLOWING, "DMA open, 60 frames in the window: FLOWING");
  in.FramesInWindow = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Video == HRX_READY_VIDEO_STALLED, "DMA open, no frame in the window: STALLED");
  in.AudioValid = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Audio == HRX_READY_AUDIO_NONE, "HDMI without valid audio (board reading: present 0): NONE");
  // Audio 信息帧写的编码类型不是 PCM（交叉核对置 AudioNotPcm）：ACR 有效时判 NOT_PCM；ACR 无效时仍是 NONE。
  in.AudioNotPcm = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Audio == HRX_READY_AUDIO_NONE, "not-PCM info frame but no valid ACR rate: still NONE");
  in.AudioValid = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Audio == HRX_READY_AUDIO_NOT_PCM && out.Code == HRX_READY_OK,
        "valid ACR rate and an AC-3 audio info frame: audio NOT_PCM, the overall code stays OK");
  in.AudioNotPcm = 0u;
  in.AudioValid = 0u;
  in.DviMode = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Audio == HRX_READY_AUDIO_DVI, "DVI mode: DVI");
  in.Unsupported = HRX_UNSUPPORTED_WIDTH;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_UNSUPPORTED, "locked but unsupported: UNSUPPORTED");
  for (c = HRX_READY_OK; c <= HRX_READY_UNSUPPORTED; c++) {
    if (HrxReadyCodeText(c) == NULL) {
      allText = 0;
    }
  }
  Check(allText != 0 && HrxReadyCodeText(HRX_READY_UNSUPPORTED + 1u) == NULL &&
        strncmp(HrxReadyCodeText(HRX_READY_OK), "ready", 5) == 0 &&
        strncmp(HrxReadyCodeText(HRX_READY_NO_SOURCE), "not ready: ", 11) == 0,
        "every code has a text, OK starts with 'ready', the rest with 'not ready: ', unknown codes give NULL");

  Section("dma probe");
  // 开发板实测的 1080p60：帧率 148504/2475 → 12 × 16.67 + 20 = 220 ms（改动前 3 帧 70 ms，自检每次超时）。
  Check(HrxDmaProbeWaitMs(148504u, 2475u) == 220u, "1080p60 (148504/2475): 220 ms");
  // 开发板实测 1080p60 连续 7 次锁定后的自检：第一帧在开始后 139、152、158、158、142、149、155 ms 到。
  // 时限要比最长的 158 ms 至少多 2 个帧间隔（2 × 16.67 ms）。
  Check(HrxDmaProbeWaitMs(148504u, 2475u) >= 158u + 34u, "1080p60: the limit is 2 frame intervals beyond the measured 158 ms");
  Check(HrxDmaProbeWaitMs(24u, 1u) == 520u, "24 Hz: 520 ms");
  Check(HrxDmaProbeWaitMs(24000u, 1001u) == 521u, "23.976 Hz: 521 ms");
  Check(HrxDmaProbeWaitMs(240u, 1u) == 70u, "240 Hz: 70 ms");
  Check(HrxDmaProbeWaitMs(500u, 1u) == HRX_DMA_PROBE_WAIT_MIN_MS, "500 Hz: clamped to the 50 ms floor");
  Check(HrxDmaProbeWaitMs(0u, 0u) == HRX_DMA_PROBE_WAIT_MAX_MS, "unknown rate: 600 ms");
  Check(HrxDmaProbeWaitMs(1u, 1u) == HRX_DMA_PROBE_WAIT_MAX_MS, "1 Hz: clamped to the 600 ms ceiling");
  Check(HRX_DMA_PROBE_YIELD_MS >= HRX_DMA_PROBE_WAIT_MAX_MS + 150u,
        "the pin yield limit covers the longest self-check plus DMA start and stop");
  // 读数距今：开发板实测读数方的时间比结算时刻早约 1 ms，旧算法折成 3133608138 ms；新函数给 0。
  Check(HrxIntTimeAgeMs(12000000000ull, 12000010000ull) == 0u, "age: now 1 ms before the settle time gives 0, not a wrapped value");
  Check(HrxIntTimeAgeMs(12000000000ull, 12000000000ull) == 0u, "age: same time gives 0");
  Check(HrxIntTimeAgeMs(12005470000ull, 12000000000ull) == 547u, "age: 547 ms");
  Check(HrxIntTimeAgeMs(0xFFFFFFFFFFFFFFFFull, 0ull) == 0xFFFFFFFEu, "age: beyond 32 bits saturates below the none marker");
  {
    volatile uint64_t oldNow = 12000000000ull, oldThen = 12000010000ull;
    uint64_t          wrapped = (oldNow - oldThen) / 10000ull;

    Check((uint32_t)(wrapped & 0xFFFFFFFFull) == 3133608138u,
          "age: the old unsigned subtraction reproduces the board reading 3133608138 ms");
  }
  {
    // 自检时限要盖住缓冲状态机的过滤：逐场（逐行时一场即一帧）喂事件，每场先行标志（场的中间，行标志行
    // 取半场）、后 DMA 空闲（场末）。两种开法：开在 DMA 空闲之后（第 k 次 DMA 空闲在 k 场处）与开在行标志
    // 之后（先到一次只隔半场的 DMA 空闲，第 k 次在 k - 0.5 场处）。时刻以四分之一帧间隔计：逐行一场 4 份，
    // 隔行一场 2 份。最坏情形是逐行、开在行标志之后：第 8 次 DMA 空闲，7.5 个帧间隔；开发板实测另有约 2 帧的
    // 生效延迟（最长 9.5 帧），12 帧再多出 2.5 帧。
    HRX_RING        ring;
    HRX_RING_EVENTS ev;
    uint32_t        worstQuarters = 0u;
    uint32_t        il, afterLf;

    for (il = 0u; il < 2u; il++) {
      for (afterLf = 0u; afterLf < 2u; afterLf++) {
        uint32_t fieldQ = (il != 0u) ? 2u : 4u;
        uint32_t idles = 0u, step, atQ;
        int      done = -1;

        (void)HrxRingReset(&ring, 4u);
        for (step = 0u; step < 64u && done < 0; step++) {
          if (step > 0u || afterLf == 0u) {
            HrxRingOnEvents(&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)step, il, &ev);
          }
          HrxRingOnEvents(&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)step, il, &ev);
          idles++;
          done = ev.DoneBlock;
        }
        Check(done >= 0, "the ring completes a first frame after the filtered events");
        atQ = idles * fieldQ - ((afterLf != 0u) ? fieldQ / 2u : 0u);
        if (atQ > worstQuarters) {
          worstQuarters = atQ;
        }
      }
    }
    Check(worstQuarters == 30u, "worst case: progressive, DMA opened after a line flag, 8th DMA idle at 7.5 frame intervals");
    Check(HRX_DMA_PROBE_WAIT_FRAMES * 4u >= worstQuarters + 8u + 8u,
          "the self-check waits the worst case plus the measured 2-frame start latency plus 2 frame intervals");
  }
  {
    // 开发板实测的布局：1920x1080 BGR24（存储格式码 0）、Y 行距 5760、一块 6225920 字节；NV12（码 2）Y 行距 1920。
    static uint8_t buf[6225920];
    uint32_t max;
    uint32_t mean;
    uint32_t pts;

    memset(buf, 0, sizeof(buf));
    pts = HrxFrameLumaProbe(buf, sizeof(buf), 0u, 1920u, 1080u, 5760u, &max, &mean);
    Check(pts == 144u && max == 0u && mean == 0u && max <= HRX_FRAME_PROBE_BLACK_MAX,
          "BGR24 all zero: 144 points, max 0, black");
    memset(buf, 16, sizeof(buf));
    pts = HrxFrameLumaProbe(buf, sizeof(buf), 0u, 1920u, 1080u, 5760u, &max, &mean);
    Check(pts == 144u && max == 16u && max <= HRX_FRAME_PROBE_BLACK_MAX, "BGR24 limited-range black 16: still black");
    // 一个取点（第 0 行第 0 列：x = 60、y = 60）放白色：(77 + 150 + 29) × 255 >> 8 = 255。
    buf[60u * 5760u + 60u * 3u + 0u] = 255u;
    buf[60u * 5760u + 60u * 3u + 1u] = 255u;
    buf[60u * 5760u + 60u * 3u + 2u] = 255u;
    pts = HrxFrameLumaProbe(buf, sizeof(buf), 0u, 1920u, 1080u, 5760u, &max, &mean);
    Check(max == 255u && max > HRX_FRAME_PROBE_BLACK_MAX, "BGR24 one white point: max 255, not black");
    memset(buf, 0, sizeof(buf));
    buf[1020u * 1920u + 1860u] = 200u;     // NV12 Y 平面最后一个取点（x = 1860、y = 1020）
    pts = HrxFrameLumaProbe(buf, 1920u * 1080u, 2u, 1920u, 1080u, 1920u, &max, &mean);
    Check(pts == 144u && max == 200u, "NV12 Y plane: the last grid point is read (200)");
    pts = HrxFrameLumaProbe(buf, 1920u * 540u, 2u, 1920u, 1080u, 1920u, &max, &mean);
    Check(pts == 64u, "points beyond the buffer are skipped (half the rows: 4 of 9 rows x 16)");
    pts = HrxFrameLumaProbe(NULL, 0u, 0u, 1920u, 1080u, 5760u, &max, &mean);
    Check(pts == 0u && max == 0u, "NULL buffer: no point");
  }
}

// =====================================================================================================================
// 画面判读（hrx_calc.h 的 HrxFramePoisonFill/Left/RowLeft/RowRows、HrxFrameCoverage、HrxFrameRowDiff/Offset、
// HrxFrameRangeOut、HrxFrameGridHash、HrxFrameCompare、HrxFrameByteDiff、HrxFrameFresh）：合成帧覆盖六种
// （正确布局、行距少 64 字节、UV 互换、末 10 行没写、毒值残留、随机噪声）。
// 开发板实测的 frame-a.bmp（1920×1080 BGR24，6 220 854 字节）：tools/test/analyze-hrx-frame-a.ps1 算得 16×9
// 网格的 144 个点全部有内容（覆盖 1000），相邻行平均绝对亮度差在 0 偏移最小（1.558，64 字节偏移 6.564），
// 也就是行距与打包正确。数值写进 test-hrx-check.ps1 的合成出参（覆盖率 1000、RowOffset 0、RowDiff 1558）。
// =====================================================================================================================
static void
TestFrameJudge (void)
{
  static uint8_t a[6225920];
  static uint8_t b[6225920];
  HRX_FRAME_LAYOUT layout;
  HRX_FRAME_LAYOUT shifted;
  HRX_FRAME_LAYOUT nv12;
  uint32_t left;
  uint32_t checked;
  uint32_t milli0;
  uint32_t milli64;
  uint32_t milli;
  uint32_t first;
  uint32_t diff;
  uint32_t seed;
  uint32_t y;
  uint32_t x;
  uint32_t p;

  Section("frame judge");
  memset(&layout, 0, sizeof(layout));
  layout.StoreFormat = 0u;      // BGR24（开发板实测的 1080p RGB）
  layout.YStride = 5760u;
  layout.UvOffset = 0u;
  layout.UvStride = 0u;
  layout.UvRows = 0u;
  layout.BufferBytes = sizeof(a);
  layout.Width = 1920u;
  layout.Height = 1080u;
  layout.ColorFormat = HRX_COLOR_FMT_RGB;

  // 1) 正确布局：毒值先写进首、中、末行，随后整帧内容覆盖它（也不含 0xA5），残留为 0；覆盖 100%。
  (void)HrxFramePoisonFill(a, sizeof(a), &layout);
  for (y = 0u; y < 1080u; y++) {
    for (x = 0u; x < 1920u; x++) {
      uint32_t v = ((x / 8u) + (y / 4u)) & 0x7Fu;   // 0..127：不会与毒值 0xA5 相同
      uint32_t q = y * 5760u + x * 3u;

      a[q] = (uint8_t)v;
      a[q + 1u] = (uint8_t)v;
      a[q + 2u] = (uint8_t)v;
    }
  }
  left = HrxFramePoisonLeft(a, sizeof(a), &layout, &checked);
  Check(left == 0u && checked == 3u * 5760u,
        "correct layout: the three poison rows are overwritten (0 left of 3 rows of 5760 bytes)");
  Check(HrxFrameCoverage(a, sizeof(a), &layout) == 1000u, "correct layout: every row is filled (100.0%, board frame-a)");
  Check(HrxFrameRowOffset(a, sizeof(a), &layout, &milli0) == 0u,
        "correct layout: the minimum row difference is at offset 0 (board frame-a: 1558 at 0, 6564 at 64)");
  (void)HrxFrameRowDiff(a, sizeof(a), &layout, 0u, &milli);
  Check(milli < 2000u, "correct layout: the row difference at offset 0 is small (below 2.0)");

  // 2) 行距少 64 字节：内容按真实的 5760 排列，布局报 5696，偏移 0 比 64 多差一行 64 字节，最小值在 64。
  shifted = layout;
  shifted.YStride = 5696u;
  Check(HrxFrameRowOffset(a, sizeof(a), &shifted, &milli64) == 64u,
        "row stride 64 bytes short: the minimum row difference is at offset 64");

  // 3) UV 互换：NV12 布局的 Y 相同、UV 的 Cb/Cr 互换，逐字节比较在 UV 起点报出整片差异。
  memset(&nv12, 0, sizeof(nv12));
  nv12.StoreFormat = 2u;        // NV12（4:2:0）
  nv12.YStride = 1920u;
  nv12.UvOffset = 1920u * 1080u;
  nv12.UvStride = 1920u;
  nv12.UvRows = 540u;
  nv12.BufferBytes = sizeof(a);
  nv12.Width = 1920u;
  nv12.Height = 1080u;
  nv12.ColorFormat = HRX_COLOR_FMT_420;
  memset(a, 0, sizeof(a));
  memset(b, 0, sizeof(b));
  for (p = 0u; p < 1920u * 540u; p++) {
    a[nv12.UvOffset + p] = (uint8_t)((p & 0x7Fu) + 16u);       // Cb
    b[nv12.UvOffset + p] = (uint8_t)((p & 0x3Fu) + 64u);       // Cr（与 a 不同）
  }
  diff = HrxFrameByteDiff(a, b, sizeof(a), &first);
  Check(diff == 1920u * 540u && first == nv12.UvOffset,
        "UV swapped: every UV byte differs and the first is at the UV offset");
  Check(HrxFrameRangeOut(a, sizeof(a), &nv12) == 1000u,
        "range out: all-zero NV12 Y samples fall outside 16..235 (recorded share 1000)");

  // 4) 末 10 行没写：毒值写满首、中、末行，内容只填前 1070 行；末行整行保留毒值。
  (void)HrxFramePoisonFill(a, sizeof(a), &layout);
  for (y = 0u; y < 1070u; y++) {
    for (x = 0u; x < 1920u; x++) {
      uint32_t v = ((x / 8u) + (y / 4u)) & 0x7Fu;
      uint32_t q = y * 5760u + x * 3u;

      a[q] = (uint8_t)v;
      a[q + 1u] = (uint8_t)v;
      a[q + 2u] = (uint8_t)v;
    }
  }
  left = HrxFramePoisonLeft(a, sizeof(a), &layout, &checked);
  Check(left == 5760u, "last 10 rows not written: the last row keeps 5760 poison bytes");

  // 5) 毒值残留：只覆盖首行，中、末行保留毒值；分行接口给出各自的行与字节数。
  (void)HrxFramePoisonFill(a, sizeof(a), &layout);
  for (x = 0u; x < 1920u; x++) {
    uint32_t q = x * 3u;

    a[q] = 0u;
    a[q + 1u] = 0u;
    a[q + 2u] = 0u;
  }
  left = HrxFramePoisonLeft(a, sizeof(a), &layout, &checked);
  Check(left == 2u * 5760u, "poison left: the middle and last rows keep two rows of poison");
  Check(HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 0u) == 0u &&
        HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 540u) == 5760u &&
        HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 1079u) == 5760u,
        "poison per row: first 0, middle 5760, last 5760 (the tool names the row)");
  // 正常灰 0xA5（BGR 三分量都是 165）不判残留：单字节值不是签名。
  memset(a, 0xA5, sizeof(a));
  Check(HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 0u) == 0u &&
        HrxFramePoisonLeft(a, sizeof(a), &layout, &checked) == 0u,
        "normal gray 0xA5 rows are not poison (the signature is DE AD BE EF, not one byte)");
  // 少量偶然出现的签名（连着的 4 个字节与 8 个字节）不算残留；连续 16 字节才判出。
  memset(a, 0, sizeof(a));
  a[0] = 0xDE; a[1] = 0xAD; a[2] = 0xBE; a[3] = 0xEF;
  a[8] = 0xDE; a[9] = 0xAD; a[10] = 0xBE; a[11] = 0xEF;
  Check(HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 0u) == 0u,
        "short signature runs (4 and 8 bytes) are not poison");
  for (p = 0u; p < 16u; p++) {
    a[p] = HrxFramePoisonByteAt(p);
  }
  Check(HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 0u) == 16u,
        "16 consecutive signature bytes are poison");

  // 6) 随机噪声：整帧伪随机（两条不同的序列），覆盖仍是 100%，相邻行差远大于正确布局，两帧网格哈希不同。
  seed = 12345u;
  for (p = 0u; p < sizeof(a); p++) {
    seed = seed * 1103515245u + 12345u;
    a[p] = (uint8_t)(seed >> 16);
  }
  seed = 54321u;
  for (p = 0u; p < sizeof(b); p++) {
    seed = seed * 1103515245u + 12345u;
    b[p] = (uint8_t)(seed >> 16);
  }
  Check(HrxFrameCoverage(a, sizeof(a), &layout) == 1000u, "random noise: every row is filled");
  (void)HrxFrameRowDiff(a, sizeof(a), &layout, 0u, &milli);
  Check(milli > 20000u, "random noise: the row difference is far above the correct layout (recorded, not a bar)");
  Check(HrxFrameGridHash(a, sizeof(a), &layout) != HrxFrameGridHash(b, sizeof(b), &layout),
        "random noise: two frames give different 16x9 grid hashes");

  // 新鲜与序号：相等不通过（严格增加）。
  Check(HrxFrameFresh(1u, 100u, 2u, 200u) == 1u &&
        HrxFrameFresh(1u, 100u, 1u, 200u) == 0u &&
        HrxFrameFresh(1u, 100u, 2u, 100u) == 0u,
        "fresh: the sequence and the ISR time must both strictly increase (equal fails)");
}

// =====================================================================================================================
// 最近一秒的交帧读数（hrx_calc.h 的 HrxPinRateRecord、HrxPinRateRunTotal、HrxPinRateCentiFps）
// =====================================================================================================================
static void
TestPinRate (void)
{
  HRX_PIN_RATE_WINDOW w;
  HRX_PIN_RATE_REPORT r;
  uint64_t t;
  uint32_t i;
  uint32_t reports = 0u;
  uint32_t lastFps = 0u;

  Section("pin rate");
  // 开发板实测：Edge 一轮 delivered 7752 用了 310.40 s → 24.97 帧每秒。
  Check(HrxPinRateCentiFps(7752u, 3104000000ull) == 2497u, "7752 frames in 310.40 s: 24.97 fps (board)");
  Check(HrxPinRateCentiFps(0u, 0ull) == 0u, "zero elapsed: 0");
  // 开发板实测的帧间隔 166 662（100 ns）：一秒的窗口结算 60 个间隔、60.00 fps。
  HrxPinRateReset(&w);
  t = 5000000000ull;
  // 一窗在第 61 个间隔（10 166 382 ≥ 10 000 000）结算，第二窗从那一刻起再过 61 个间隔：共 123 个样本。
  for (i = 0u; i <= 122u; i++) {
    if (HrxPinRateRecord(&w, t, 1u, 1747u + (i % 3u), 0u, 0u, &r) != 0u) {
      reports++;
      lastFps = r.CentiFps;
    }
    t += 166662ull;
  }
  Check(reports == 2u && lastFps == 6000u && r.Samples == 61u && r.Input == 61u && r.ConvMaxUs == 1749u,
        "1080p60 frames (interval 166662): a report per second, 60.00 fps, conversion max 1749 us");
  HrxPinRateRunTotal(&w, &r);
  Check(r.Samples == 122u && r.Input == 123u && r.Elapsed == 122ull * 166662ull && r.CentiFps == 6000u,
        "run total: 122 samples after the first, 123 input frames, 60.00 fps");
  // 丢帧与 FIFO 上溢的增量；FIFO 计数在 DMA 重开时清零（小于基准按从 0 起算）。
  HrxPinRateReset(&w);
  (void)HrxPinRateRecord(&w, 1000ull, 0u, 0u, 5u, 77u, &r);   // 开发板实测 fifo overflow 77
  Check(HrxPinRateRecord(&w, 1000ull + HRX_PIN_RATE_WINDOW_100NS, 1u, 900u, 7u, 80u, &r) == 1u &&
        r.Dropped == 2u && r.FifoOverflow == 3u && r.Samples == 1u && r.Input == 1u,
        "window deltas: dropped 7 - 5 = 2, fifo overflow 80 - 77 = 3");
  Check(HrxPinRateRecord(&w, 1000ull + 2u * HRX_PIN_RATE_WINDOW_100NS, 0u, 0u, 7u, 4u, &r) == 1u &&
        r.FifoOverflow == 4u && r.Input == 0u,
        "fifo counter reset by a DMA restart (4 < 80): counted from 0");
  // 黑帧（无信号节拍，开发板实测 25 帧每秒交不上时的另一种可能）：样本计入、输入画面不计入。
  HrxPinRateReset(&w);
  t = 1ull;
  for (i = 0u; i <= 25u; i++) {
    (void)HrxPinRateRecord(&w, t, 0u, 0u, 0u, 0u, &r);
    t += 400000ull;
  }
  Check(r.Samples == 25u && r.Input == 0u && r.CentiFps == 2500u, "25 black samples per second: 25.00 fps, input 0");
}

// =====================================================================================================================
// READY 出参与电平报告消息的布局（hrx_diag.h 的 HRX_DIAG_READY、hrx_audio_if.h 的 HRX_AUDIO_LEVEL_MSG）、
// AUDIO_PROC_STATUS1 的两个位段（hrx_regs.h）
// =====================================================================================================================
static void
TestReadyLayout (void)
{
  HRX_AUDIO_LEVEL_MSG m;

  Section("ready layout");
  Check(sizeof(HRX_DIAG_READY) == 808u && offsetof(HRX_DIAG_READY, Code) == 12u &&
        offsetof(HRX_DIAG_READY, RateCentiFps) == 24u && offsetof(HRX_DIAG_READY, RateAgeMs) == 44u &&
        offsetof(HRX_DIAG_READY, Text) == 48u && HRX_DIAG_READY_TEXT_BYTES == 640u,
        "HRX_DIAG_READY: 808 bytes, Code@12, RateCentiFps@24, RateAgeMs@44, Text@48 (640 bytes; tools/hrxdiag.ps1)");
  Check(offsetof(HRX_DIAG_READY, Generation) == HRX_DIAG_READY_V1_SIZE && HRX_DIAG_READY_V1_SIZE == 688u &&
        offsetof(HRX_DIAG_READY, AudioGeneration) == 692u && offsetof(HRX_DIAG_READY, EventTotal) == 696u &&
        offsetof(HRX_DIAG_READY, DebugRemainingMs) == 700u && offsetof(HRX_DIAG_READY, Count) == 704u,
        "version 2 tail after the 688-byte version 1: Generation@688, AudioGeneration@692, EventTotal@696,"
        " DebugRemainingMs@700, Count@704");
  Check(HRX_DIAG_PROP_READY == 14u && HRX_DIAG_READY_VERSION == 2u && HRX_DIAG_READY_RATE_NONE == 0xFFFFFFFFu,
        "READY is property 14, version 2, no-rate marker 0xFFFFFFFF");
  Check(sizeof(HRX_DIAG_EVENTS) == 2192u && offsetof(HRX_DIAG_EVENTS, Count) == 12u &&
        offsetof(HRX_DIAG_EVENTS, Total) == 16u && offsetof(HRX_DIAG_EVENTS, Generation) == 20u &&
        offsetof(HRX_DIAG_EVENTS, Now) == 24u && offsetof(HRX_DIAG_EVENTS, AudioGeneration) == 32u &&
        offsetof(HRX_DIAG_EVENTS, DebugRemainingMs) == 36u && offsetof(HRX_DIAG_EVENTS, Counters) == 40u &&
        offsetof(HRX_DIAG_EVENTS, Item) == 144u,
        "HRX_DIAG_EVENTS: 2192 bytes, Count@12, Total@16, Generation@20, Now@24, Counters@40, Item@144");
  Check(sizeof(HRX_DIAG_DEBUG) == 24u && offsetof(HRX_DIAG_DEBUG, Active) == 12u &&
        offsetof(HRX_DIAG_DEBUG, RemainingMs) == 16u && offsetof(HRX_DIAG_DEBUG, Seconds) == 20u,
        "HRX_DIAG_DEBUG: 24 bytes, Active@12, RemainingMs@16, Seconds@20");
  Check(HRX_DIAG_PROP_EVENTS == 15u && HRX_DIAG_PROP_DEBUG == 16u && HRX_DIAG_PROP_REPLUG == 17u &&
        HRX_DIAG_EVENTS_VERSION == 1u && HRX_DIAG_DEBUG_VERSION == 1u && HRX_DIAG_REPLUG_VERSION == 1u &&
        HRX_DEBUG_QUERY == 0xFFFFFFFFu && HRX_DEBUG_SECONDS_MAX == 600u && sizeof(HRX_DIAG_REPLUG) == 64u &&
        HRX_REPLUG_LOW_MIN_MS == 143u,
        "EVENTS is property 15, DEBUG 16, REPLUG 17 (64 bytes, version 1); low level at least 143 ms");
  Check(sizeof(HRX_AUDIO_LEVEL_MSG) == HRX_AUDIO_LEVEL_BYTES && HRX_AUDIO_LEVEL_BYTES == 48u &&
        offsetof(HRX_AUDIO_LEVEL_MSG, Type) == 8u && offsetof(HRX_AUDIO_LEVEL_MSG, Samples) == 24u &&
        offsetof(HRX_AUDIO_LEVEL_MSG, RingNonzero) == 28u && offsetof(HRX_AUDIO_LEVEL_MSG, AcxPeak) == 40u &&
        offsetof(HRX_AUDIO_LEVEL_MSG, Ms) == 44u,
        "HRX_AUDIO_LEVEL_MSG: 48 bytes, the first three fields as HRX_AUDIO_MSG, RingNonzero@28, Ms@44");
  memset(&m, 0, sizeof(m));
  m.Size = HRX_AUDIO_LEVEL_BYTES;
  m.Version = HRX_AUDIO_MSG_VERSION;
  m.Type = HRX_AUDIO_MSG_TYPE_LEVEL;
  Check(HrxAudioMsgCheck((const HRX_AUDIO_MSG *)&m) == 0u && HrxAudioLevelCheck(&m) == 0u,
        "a 48-byte level report passes both checks");
  m.Size = HRX_AUDIO_MSG_BYTES;
  Check(HrxAudioMsgCheck((const HRX_AUDIO_MSG *)&m) == 0u && HrxAudioLevelCheck(&m) == 1u,
        "a 28-byte message of type 3 passes the common check but fails the level length check");
  Check(HrxAudioLevelCheck(NULL) == 1u, "NULL level report: refused");
  // AUDIO_PROC_STATUS1：[20:17] 有样本、[16:13] 平样本（厂商 rk_hdmirx.h 的 GENMASK）。
  Check(HRX_CTRL_AUDIO_PROC_STATUS1 == 0x0490u &&
        HRX_CTRL_AUD_SAMPLE_PRESENT_MASK == (0xFu << HRX_CTRL_AUD_SAMPLE_PRESENT_SHIFT) &&
        HRX_CTRL_AUD_SAMPLE_FLAT_MASK == (0xFu << HRX_CTRL_AUD_SAMPLE_FLAT_SHIFT) &&
        HRX_CTRL_AUD_SAMPLE_PRESENT_SHIFT == 17u && HRX_CTRL_AUD_SAMPLE_FLAT_SHIFT == 13u,
        "AUDIO_PROC_STATUS1 0x0490: present [20:17], flat [16:13]");
  // 设想值：两个子包有样本（0x3）、没有平样本；一个子包平（0x1）。
  Check(((0x00060000u & HRX_CTRL_AUD_SAMPLE_PRESENT_MASK) >> HRX_CTRL_AUD_SAMPLE_PRESENT_SHIFT) == 0x3u &&
        ((0x00002000u & HRX_CTRL_AUD_SAMPLE_FLAT_MASK) >> HRX_CTRL_AUD_SAMPLE_FLAT_SHIFT) == 0x1u,
        "decode present 0x3 from 0x00060000 and flat 0x1 from 0x00002000");
}

// =====================================================================================================================
// 常量与状态分类
// =====================================================================================================================
static void
TestConstants (void)
{
  Section("constants");
  Check(HRX_RES_TYPE_INTERRUPT == 2u && HRX_RES_TYPE_MEMORY == 3u,
        "descriptor types match wdm.h CmResourceTypeInterrupt / CmResourceTypeMemory");
  Check(HRX_RES_FLAG_SECONDARY == 0x10u,
        "secondary flag matches wdm.h CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT (0x10)");
  Check(HRX_CTRL_WINDOW_BASE == 0xFDEE0000ull && HRX_CTRL_WINDOW_MIN == 0x6000u,
        "controller window base 0xFDEE0000, minimum length 0x6000");
  Check(!HrxResourceFailed(HRX_RES_OK) && !HrxResourceFailed(HRX_RES_NO_SECOND_INTERRUPT) &&
        !HrxResourceFailed(HRX_RES_SECOND_INTERRUPT_NOT_SECONDARY),
        "statuses 0..15 continue startup (0 fully qualified, 1..2 fall back to 5V polling)");
  Check(HrxResourceFailed(HRX_RES_MEMORY_NOT_ONE) && HrxResourceFailed(HRX_RES_MEMORY_BAD_BASE) &&
        HrxResourceFailed(HRX_RES_MEMORY_BAD_LENGTH) && HrxResourceFailed(HRX_RES_NO_INTERRUPT),
        "statuses 16..19 fail startup");
  // PHY_CONFIG 的两位：清它们之后板上读数 0x103 -> 0x100（HDMI_DISABLE 仍为 1）。
  Check(HRX_CTRL_PHY_CONFIG == 0x00C0u && HRX_CTRL_PHY_RESET_BIT == 0u && HRX_CTRL_PHY_PDDQ_BIT == 1u &&
        HRX_CTRL_PHY_WAKE_MASK == 0x00000003u,
        "PHY_CONFIG at 0x00C0, PHY_RESET bit 0, PHY_PDDQ bit 1, wake mask 0x3");
  Check(HrxCtrlUpdateValue(0x00000103u, HRX_CTRL_PHY_WAKE_MASK, 0u) == 0x00000100u &&
        HrxCtrlUpdateValue(0x00000100u, HRX_CTRL_PHY_WAKE_MASK, HRX_CTRL_PHY_WAKE_MASK) == 0x00000103u,
        "PHY wake clears bits 0..1 (0x103 -> 0x100), restore sets them again (0x100 -> 0x103)");
}

// =====================================================================================================================
// HRX0 的 _CRS 真实顺序
// =====================================================================================================================
static void
TestRealCrs (void)
{
  // _CRS 的描述符按原样摊平：内存、GSIV 211 的中断（电平、标志 0）、GPI2 脚 15 的
  // GPIO 中断（转换后带 SECONDARY 标志）。向量取 _CRS 字面值（见文件头说明）。
  static const HRX_RESOURCE_DESC Crs[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
  };
  HRX_RESOURCE_PARSE r = HrxParseResources(Crs, 3u);

  Section("real CRS");
  Check(r.Status == HRX_RES_OK && !HrxResourceFailed(r.Status), "the real _CRS order parses fully qualified (status %u)", r.Status);
  Check(r.WindowBase == 0xFDEE0000ull && r.WindowLength == 0x6000u,
        "window is the memory descriptor 0xFDEE0000+0x6000");
  Check(r.DmaIndex == 1, "first interrupt (GSIV 211) is dma, descriptor index 1");
  Check(r.FiveVIndex == 2, "second interrupt (GPI2 pin 15 with secondary flag) is 5V, descriptor index 2");
  Check(r.IgnoredCount == 0u && r.IgnoredIndex == -1, "nothing ignored");
}

// =====================================================================================================================
// 失败组：设备启动失败（Start 返回 STATUS_DEVICE_CONFIGURATION_ERROR）
// =====================================================================================================================
static void
TestFailures (void)
{
  // 内存长度 0x5000，不足 0x6000（任务单的边界取值）。
  static const HRX_RESOURCE_DESC ShortMem[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x5000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
  };
  // 起点不是 0xFDEE0000。
  static const HRX_RESOURCE_DESC WrongBase[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDE00000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
  };
  // 多一块内存：第二块排在两个中断之后（未知设备多声明的内存）。
  static const HRX_RESOURCE_DESC TwoMem[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
    { HRX_RES_TYPE_MEMORY,    0xFD8D8000ull, 0x1000u, 0u,   0u },
  };
  // 一块内存都没有。
  static const HRX_RESOURCE_DESC NoMem[] = {
    { HRX_RES_TYPE_INTERRUPT, 0u, 0u, 211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u, 0u, 15u,  HRX_RES_FLAG_SECONDARY },
  };
  // 只有一块内存，没有任何中断。
  static const HRX_RESOURCE_DESC NoInt[] = {
    { HRX_RES_TYPE_MEMORY, 0xFDEE0000ull, 0x6000u, 0u, 0u },
  };
  HRX_RESOURCE_PARSE r;

  Section("failures");
  r = HrxParseResources(ShortMem, 3u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_MEMORY_BAD_LENGTH,
        "memory length 0x5000 (< 0x6000) -> status %u, startup fails", r.Status);
  Check(r.BadIndex == 0 && r.WindowBase == 0ull && r.WindowLength == 0u,
        "bad descriptor is the memory at index 0, window stays unset");

  r = HrxParseResources(WrongBase, 3u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_MEMORY_BAD_BASE && r.BadIndex == 0,
        "memory start 0xFDE00000 (not 0xFDEE0000) -> status %u, bad descriptor index 0", r.Status);

  r = HrxParseResources(TwoMem, 4u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_MEMORY_NOT_ONE,
        "two memory descriptors -> status %u, startup fails", r.Status);
  Check(r.BadIndex == 3, "the offending one is the second memory block at index 3");

  r = HrxParseResources(NoMem, 2u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_MEMORY_NOT_ONE && r.BadIndex == -1,
        "no memory descriptor -> status %u, no descriptor to blame (index -1)", r.Status);

  r = HrxParseResources(NoInt, 1u);
  Check(HrxResourceFailed(r.Status) && r.Status == HRX_RES_NO_INTERRUPT && r.BadIndex == -1,
        "no interrupt descriptor -> status %u, startup fails", r.Status);
}

// =====================================================================================================================
// 5V 缺失组：设备仍然启动，5V 改为轮询
// =====================================================================================================================
static void
TestFiveVPolling (void)
{
  // 没有第二个中断。
  static const HRX_RESOURCE_DESC NoSecond[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
  };
  // 第二个中断不带 SECONDARY 标志（不是 GPIO 中断）。
  static const HRX_RESOURCE_DESC NoFlag[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      212u, 0u },
  };
  HRX_RESOURCE_PARSE r;

  Section("5V polling");
  r = HrxParseResources(NoSecond, 2u);
  Check(!HrxResourceFailed(r.Status) && r.Status == HRX_RES_NO_SECOND_INTERRUPT,
        "no second interrupt -> status %u, device still starts, 5V by polling", r.Status);
  Check(r.FiveVIndex == -1 && r.DmaIndex == 1 && r.WindowBase == 0xFDEE0000ull,
        "5V index stays -1, dma and window parse as usual");

  r = HrxParseResources(NoFlag, 3u);
  Check(!HrxResourceFailed(r.Status) && r.Status == HRX_RES_SECOND_INTERRUPT_NOT_SECONDARY,
        "second interrupt without secondary flag -> status %u, 5V by polling", r.Status);
  Check(r.FiveVIndex == -1, "5V index stays -1");
}

// =====================================================================================================================
// 忽略与窗口边界
// =====================================================================================================================
static void
TestIgnored (void)
{
  // 多一个未知描述符：类型 1（wdm.h 的 CmResourceTypePort），排在 _CRS 之后。
  static const HRX_RESOURCE_DESC ExtraPort[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x6000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,      15u,  HRX_RES_FLAG_SECONDARY },
    { 1u,                     0u,            0u,      0u,   0u },
  };
  // 窗口长于最小值：长度不小于 0x6000 即合格，映射按实有长度建立。
  static const HRX_RESOURCE_DESC BigWindow[] = {
    { HRX_RES_TYPE_MEMORY,    0xFDEE0000ull, 0x10000u, 0u,   0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,       211u, 0u },
    { HRX_RES_TYPE_INTERRUPT, 0u,            0u,       15u,  HRX_RES_FLAG_SECONDARY },
  };
  HRX_RESOURCE_PARSE r;

  Section("ignored");
  r = HrxParseResources(ExtraPort, 4u);
  Check(!HrxResourceFailed(r.Status) && r.Status == HRX_RES_OK,
        "an unknown descriptor (type 1) is ignored, device still starts");
  Check(r.IgnoredCount == 1u && r.IgnoredIndex == 3,
        "one descriptor ignored, the first (and only) at index 3");
  Check(r.WindowBase == 0xFDEE0000ull && r.DmaIndex == 1 && r.FiveVIndex == 2,
        "memory and interrupts parse as usual despite the ignored descriptor");

  Section("window size");
  r = HrxParseResources(BigWindow, 3u);
  Check(!HrxResourceFailed(r.Status) && r.Status == HRX_RES_OK && r.WindowLength == 0x10000u,
        "window length above the minimum is kept (0x10000)");
}

// =====================================================================================================================
// 自映射块表
// =====================================================================================================================
static void
TestBlockTable (void)
{
  int i;

  Section("block table");
  Check(HRX_BLOCK_COUNT == 8, "eight blocks: controller plus seven fixed ones");
  Check(HRX_BLOCK_CONTROLLER == 0 && HRX_BLOCK_PMU1 == 1 && HRX_BLOCK_CRU == 2 &&
        HRX_BLOCK_PMU1CRU == 3 && HRX_BLOCK_SYS_GRF == 4 && HRX_BLOCK_VO1_GRF == 5 &&
        HRX_BLOCK_BUS_IOC == 6 && HRX_BLOCK_GPIO2 == 7,
        "block indices follow the design table order");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_CONTROLLER].Name, "controller") == 0 &&
        HrxBlockDesc[HRX_BLOCK_CONTROLLER].Base == 0ull && HrxBlockDesc[HRX_BLOCK_CONTROLLER].Length == 0u,
        "controller row is the placeholder filled from resource parsing");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_PMU1].Name, "pmu1") == 0 &&
        HrxBlockDesc[HRX_BLOCK_PMU1].Base == 0xFD8D8000ull && HrxBlockDesc[HRX_BLOCK_PMU1].Length == 0x1000u,
        "pmu1 at 0xFD8D8000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_CRU].Name, "cru") == 0 &&
        HrxBlockDesc[HRX_BLOCK_CRU].Base == 0xFD7C0000ull && HrxBlockDesc[HRX_BLOCK_CRU].Length == 0x1000u,
        "cru at 0xFD7C0000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_PMU1CRU].Name, "pmu1cru") == 0 &&
        HrxBlockDesc[HRX_BLOCK_PMU1CRU].Base == 0xFD7F0000ull && HrxBlockDesc[HRX_BLOCK_PMU1CRU].Length == 0x1000u,
        "pmu1cru at 0xFD7F0000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_SYS_GRF].Name, "sys_grf") == 0 &&
        HrxBlockDesc[HRX_BLOCK_SYS_GRF].Base == 0xFD58C000ull && HrxBlockDesc[HRX_BLOCK_SYS_GRF].Length == 0x1000u,
        "sys_grf at 0xFD58C000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_VO1_GRF].Name, "vo1_grf") == 0 &&
        HrxBlockDesc[HRX_BLOCK_VO1_GRF].Base == 0xFD5A8000ull && HrxBlockDesc[HRX_BLOCK_VO1_GRF].Length == 0x1000u,
        "vo1_grf at 0xFD5A8000+0x1000");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_BUS_IOC].Name, "bus_ioc") == 0 &&
        HrxBlockDesc[HRX_BLOCK_BUS_IOC].Base == 0xFD5F8000ull && HrxBlockDesc[HRX_BLOCK_BUS_IOC].Length == 0x3000u,
        "bus_ioc maps 0x3000 bytes covering VCCIO3_5_IOC (0xFD5FA000+0x1000)");
  Check(HrxBlockDesc[HRX_BLOCK_BUS_IOC].Base + HrxBlockDesc[HRX_BLOCK_BUS_IOC].Length == 0xFD5FA000ull + 0x1000ull,
        "bus_ioc mapping ends exactly past VCCIO3_5_IOC");
  Check(strcmp(HrxBlockDesc[HRX_BLOCK_GPIO2].Name, "gpio2") == 0 &&
        HrxBlockDesc[HRX_BLOCK_GPIO2].Base == 0xFEC30000ull && HrxBlockDesc[HRX_BLOCK_GPIO2].Length == 0x1000u,
        "gpio2 at 0xFEC30000+0x1000");
  for (i = 0; i < HRX_BLOCK_COUNT; i++) {
    Check(HrxBlockDesc[i].Name != NULL && HrxBlockDesc[i].Name[0] != '\0',
          "block %d has a name for logs and diagnostics", i);
  }
}

// =====================================================================================================================
// 快照表与状态常量（HRX-CAP-CTRL-REG）：29 项的块与偏移照 controller/design.md 的"快照"表
// =====================================================================================================================
static void
TestSnapshotTable (void)
{
  static const struct {
    uint8_t  Block;
    uint16_t Offset;
  } Want[HRX_SNAP_COUNT] = {
    { HRX_BLOCK_PMU1,    0x150 },
    { HRX_BLOCK_PMU1,    0x290 },
    { HRX_BLOCK_CRU,     0x500 },
    { HRX_BLOCK_CRU,     0x504 },
    { HRX_BLOCK_CRU,     0x528 },
    { HRX_BLOCK_CRU,     0x52C },
    { HRX_BLOCK_CRU,     0x530 },
    { HRX_BLOCK_CRU,     0x574 },
    { HRX_BLOCK_CRU,     0x844 },
    { HRX_BLOCK_CRU,     0x8EC },
    { HRX_BLOCK_CRU,     0x8F0 },
    { HRX_BLOCK_CRU,     0x8F4 },
    { HRX_BLOCK_CRU,     0x904 },
    { HRX_BLOCK_CRU,     0xAEC },
    { HRX_BLOCK_CRU,     0xAF0 },
    { HRX_BLOCK_CRU,     0xAF4 },
    { HRX_BLOCK_CRU,     0xB04 },
    { HRX_BLOCK_PMU1CRU, 0x33C },
    { HRX_BLOCK_PMU1CRU, 0x810 },
    { HRX_BLOCK_SYS_GRF, 0x304 },
    { HRX_BLOCK_SYS_GRF, 0x384 },
    { HRX_BLOCK_VO1_GRF, 0x004 },
    { HRX_BLOCK_VO1_GRF, 0x008 },
    { HRX_BLOCK_BUS_IOC, 0x04C },
    { HRX_BLOCK_BUS_IOC, 0x078 },
    { HRX_BLOCK_BUS_IOC, 0x07C },
    { HRX_BLOCK_BUS_IOC, 0x2124 },   // VCCIO3_5_IOC（bus_ioc 映射块 +0x2000 起）
    { HRX_BLOCK_BUS_IOC, 0x213C },
    { HRX_BLOCK_GPIO2,   0x070 },
  };
  int i;
  int tableOk = 1;
  int namesOk = 1;

  Section("snapshot table");
  Check(HRX_SNAP_COUNT == 29u, "the snapshot holds 29 registers");
  for (i = 0; i < (int)HRX_SNAP_COUNT; i++) {
    if (HrxSnapRegs[i].Block != Want[i].Block || HrxSnapRegs[i].Offset != Want[i].Offset) {
      tableOk = 0;
      Check(0, "snapshot entry %d: want block %d offset 0x%03X, got block %d offset 0x%03X",
            i, (int)Want[i].Block, (unsigned)Want[i].Offset,
            (int)HrxSnapRegs[i].Block, (unsigned)HrxSnapRegs[i].Offset);
    }
  }
  if (tableOk) {
    Check(1, "all 29 entries match the design table order (blocks and offsets)");
  }
  for (i = 0; i < (int)HRX_SNAP_COUNT; i++) {
    if (HrxSnapRegs[i].Name == NULL || HrxSnapRegs[i].Name[0] == '\0') {
      namesOk = 0;
    }
  }
  Check(namesOk, "every snapshot entry has a name for logs and diagnostics");
  Check(HRX_PLL_GPLL_HZ == 1188000000ull && HRX_PLL_CPLL_HZ == 1500000000ull &&
        HRX_PLL_AUPLL_HZ == 786432000ull && HRX_XTAL_HZ == 24000000ull,
        "parent clock frequencies: GPLL 1188 MHz, CPLL 1500 MHz, AUPLL 786.432 MHz, crystal 24 MHz");
  Check(HRX_CTRL_STATE_OFF == 0u && HRX_CTRL_STATE_FAILED == 4u, "control states: OFF = 0, FAILED = 4");
  // 判定结果的无寄存器/无位标记不与任何实有的下标或位号相撞。
  Check(HRX_SNAP_REG_NONE > HRX_SNAP_COUNT && HRX_SNAP_BIT_NONE > 31u,
        "NONE markers (0xFFFFFFFF) never collide with real indices or bit numbers");
  // 接收控制器自身：EDID 存储与 HPD 的偏移与位（registers.md 的"控制与状态寄存器"
  // "帧 DMA 与 EDID 寄存器"两表；写序列见 design.md 的"写入与回读""HPD"）。
  Check(HRX_CTRL_CORE_CONFIG == 0x0050u && HRX_CTRL_SCDC_CONFIG == 0x0580u,
        "CORE_CONFIG at 0x0050 (HPD level), SCDC_CONFIG at 0x0580 (HPDLOW, POWERPROVIDED)");
  Check(HRX_CTRL_DMA_CONFIG10 == 0x4424u && HRX_CTRL_DMA_CONFIG11 == 0x4428u &&
        HRX_CTRL_DMA_STATUS14 == 0x4464u,
        "DMA_CONFIG10 at 0x4424 (EDID write data), DMA_CONFIG11 at 0x4428, DMA_STATUS14 at 0x4464");
  Check(HRX_CTRL_HPDLOW_BIT == 1u && HRX_CTRL_EDID_READ_EN_BIT == 8u &&
        HRX_CTRL_EDID_WRITE_EN_BIT == 7u && HRX_CTRL_EDID_SLAVE_ADDR_MASK == 0x7Fu &&
        HRX_CTRL_EDID_SLAVE_ADDR == 0x50u,
        "HPDLOW bit 1, EDID_READ_EN bit 8, EDID_WRITE_EN bit 7, slave address field [6:0] = 0x50");
  // 读改写用的掩码：位号是位移用的小整数，掩码是该位在寄存器里的取值。位号 1 的掩码是 2，
  // 位号 7、8 的掩码是 0x80、0x100。驱动把这几个掩码传给 HrxHwCtrlUpdateBits。
  Check(HRX_CTRL_HPDLOW_MASK == 0x00000002u && HRX_CTRL_EDID_WRITE_EN_MASK == 0x00000080u &&
        HRX_CTRL_EDID_READ_EN_MASK == 0x00000100u && HRX_CTRL_EDID_EN_MASK == 0x00000180u &&
        HRX_CTRL_EDID_CFG_MASK == 0x000001FFu,
        "read-modify-write masks: HPDLOW 2, WRITE_EN 0x80, READ_EN 0x100, both 0x180, with address 0x1FF");
}

// 构造一次快照：掩码为 0 的项不填（保持 0）。Valid 由调用方按读数器的规则给定。
static HRX_SNAPSHOT
MakeSnap (const uint32_t *Vals, uint32_t Mask, uint32_t Valid)
{
  HRX_SNAPSHOT s;
  uint32_t i;

  memset(&s, 0, sizeof(s));
  s.Valid = Valid;
  s.ReadMask = Mask;
  for (i = 0; i < HRX_SNAP_COUNT; i++) {
    if ((Mask >> i) & 1u) {
      s.Value[i] = Vals[i];
    }
  }
  return s;
}

// "能否上电"通过的基础输入（全开组）：PD_VO1 已上电、门控全开、复位全撤销。
static void
FillAllOn (uint32_t *V)
{
  memset(V, 0, HRX_SNAP_COUNT * sizeof(uint32_t));
  V[HRX_SNAP_PMU1_290] = 0x00040000u;  // bit18 = 1：PD_VO1 已上电
}

// =====================================================================================================================
// 快照解码：Armbian 实测一组（platform.md "开发板读数"）
// =====================================================================================================================
static void
TestDecodeArmbian (void)
{
  // Armbian 厂商内核、接收控制器驱动已加载、未采集时的读数（platform.md 的表）。
  // PMU1CRU 两项没有读数，按该节说明取同一时刻的时钟树：[6:0] = 0、bit11 = 0，即两项为 0。
  // 其余各项（SYS_GRF、VO1_GRF、IOC、GPIO2）没有读数，掩码如实为 0。
  static const uint32_t V[HRX_SNAP_COUNT] = {
    0x00000441u,  // PMU1 0x150：bit3 = 0，PD_VO1 请求上电
    0xFEDF0001u,  // PMU1 0x290：bit18 = 1，PD_VO1 已上电
    0x00001140u,  // CLKSEL_CON(128)
    0x00000940u,  // CLKSEL_CON(129)
    0x0000000Bu,  // CLKSEL_CON(138)
    0x0749BFABu,  // CLKSEL_CON(139)
    0x00000000u,  // CLKSEL_CON(140)
    0x0000008Bu,  // CLKSEL_CON(157)
    0x000001C0u,  // CLKGATE_CON(17)
    0x0000D048u,  // CLKGATE_CON(59)
    0x000006FEu,  // CLKGATE_CON(60)
    0x00002000u,  // CLKGATE_CON(61)
    0x000000FFu,  // CLKGATE_CON(65)
    0x00000000u,  // SOFTRST_CON(59)
    0x00000000u,  // SOFTRST_CON(60)
    0x00000000u,  // SOFTRST_CON(61)
    0x00000000u,  // SOFTRST_CON(65)
    0x00000000u,  // PMU_CLKSEL_CON(15)（按该节说明取 0）
    0x00000000u,  // PMU_CLKGATE_CON(4)（按该节说明取 0）
    0u, 0u,       // SYS_GRF 0x304、0x384（未读）
    0u, 0u,       // VO1_GRF 0x004、0x008（未读）
    0u, 0u, 0u,   // BUS_IOC 0x04C、0x078、0x07C（未读）
    0u, 0u,       // VCCIO3_5_IOC 0x124、0x13C（未读）
    0u,           // GPIO2 0x070（未读）
  };
  // 已读：PMU1（0..1）、CRU（2..16）、PMU1CRU（17..18）。
  const uint32_t   mask = 0x0007FFFFu;
  HRX_SNAPSHOT     s = MakeSnap(V, mask, 1u);
  HRX_SNAP_DECODE  d;
  HRX_GATE_CHECK   c;

  Section("decode: Armbian");
  HrxDecodeSnapshot(&s, &d);
  Check(d.PdVo1Request == 0u && d.PdVo1Powered == 1u, "PD_VO1: request on (bit3 = 0), powered (bit18 = 1)");
  Check(d.AclkRootSrc == 1u && d.AclkRootDiv == 3u && d.AclkRootHz == 500000000u,
        "aclk_hdmirx_root = CPLL / 3 = 500000000 Hz ([12:7] = 0x22)");
  Check(d.Hdcp1RootSrc == 2u && d.Hdcp1RootDiv == 1u, "aclk_hdcp1_root source 2 (clk_hdmitrx_refsrc) / 1");
  Check(d.RefsrcSrc == 1u && d.RefsrcDivCode == 2u, "clk_hdmitrx_refsrc = CPLL half divider, code 2 (0x574 = 0x8B)");
  Check(d.RefsrcHz == 428571429u, "clk_hdmitrx_refsrc = ceil(2 x 1500 MHz / (2 x 2 + 3)) = 428571429 Hz");
  Check(d.Hdcp1RootHz == 428571429u, "aclk_hdcp1_root = clk_hdmitrx_refsrc / 1 = 428571429 Hz");
  Check(d.AudSrc == 0u && d.AudDiv == 12u && d.AudSrcHz == 99000000u,
        "clk_hdmirx_aud_src = GPLL / 12 = 99000000 Hz (0x528 = 0x0B)");
  Check(d.AudFracNum == 0x0749u && d.AudFracDen == 0xBFABu && d.AudFracSel == 0u,
        "audio fractional divider num 0x0749 den 0xBFAB, not selected (0x530 bit0 = 0)");
  Check(d.AudHz == 99000000u, "CLK_HDMIRX_AUD takes the direct source, 99000000 Hz");
  Check(d.CrParaSrc == 0u && d.CrParaDiv == 1u && d.CrParaHz == 24000000u,
        "CLK_CR_PARA = crystal / 1 = 24000000 Hz (PMU_CLKSEL_CON(15) [6:0] = 0)");
  Check(d.GatePclkGpio2 == 0u, "PCLK_GPIO2 gate open (0x844 bit0 = 0)");
  Check(d.GatePclkVo1Grf == 1u, "PCLK_VO1GRF gate closed (0x8EC bit12 = 1)");
  Check(d.GateAclkHdcp1Root == 0u && d.GateAclkHdmirxRoot == 0u && d.GateHclkVo1Root == 0u &&
        d.GatePclkVo1Root == 0u && d.GatePclkVo1SRoot == 0u && d.GateHclkVo1 == 0u,
        "VO1 parent gates in 0x8EC bits 0/1/2/4/5/9 all open");
  Check(d.GateHclkI2s7 == 0u && d.GateMclkI2s7Rx == 1u, "I2S7: HCLK open (0x8F0 bit0 = 0), MCLK closed (bit3 = 1)");
  Check(d.GateAclkHdmirx == 0u && d.GatePclkHdmirx == 0u && d.GateClkHdmirxRef == 0u &&
        d.GateAudSrc == 0u && d.GateClkHdmirxAud == 0u && d.GateAudFrac == 1u,
        "0x8F4: receiver gates 9..12 and 14 open, fractional divider gate 13 closed");
  Check(d.GatePclkSHdmirx == 0u && d.GateClkHdmitrxRefsrc == 0u,
        "0x904: PCLK_S_HDMIRX (bit8) and clk_hdmitrx_refsrc (bit9) open");
  Check(d.GateClkCrPara == 0u, "CLK_CR_PARA gate open (PMU_CLKGATE_CON(4) bit11 = 0)");
  Check(d.RstBiu == 0u && d.RstAxi == 0u && d.RstApb == 0u && d.RstRef == 0u && d.RstPSHdmirx == 0u,
        "all five resets released (four reset registers read 0)");
  Check(d.MuxD1 == 0u && d.MuxD2 == 0u && d.MuxD3 == 0u && d.MuxD4 == 0u && d.MuxGpio2B7 == 0u &&
        d.PullD1 == 0u && d.PullD2 == 0u && d.PullD3 == 0u && d.PullD4 == 0u,
        "IOC not read: mux and pull fields stay 0 (check the mask first)");
  Check(d.FiveVValid == 0u, "GPIO2 not read: 5V level marked invalid");
  // 两项判定：platform.md 写明"在此输入下两项判定都应通过"（读数器保证 Valid = 1 时
  // PMU、CRU、PMU1CRU、IOC 四块已读；此处掩码缺的只是条件读的 VO1_GRF 与 GPIO2）。
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == 0u, "power check passes on the Armbian readings (item %u)", c.Item);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == 0u, "access check passes on the Armbian readings (item %u)", c.Item);
}

// =====================================================================================================================
// 快照解码：Windows 运行中实测一组（platform.md "开发板读数"第二组）
// =====================================================================================================================
static void
TestDecodeWindows (void)
{
  // Windows 运行中（GPU 内核驱动显示两个 HDMI 输出口，本模块没有驱动）的读数。
  // PMU1CRU 0x33C、SYS_GRF 0x384、VO1_GRF 两项、IOC 五项没有读数（现有读工具不覆盖），
  // 掩码如实为 0；其余照表输入。
  static const uint32_t V[HRX_SNAP_COUNT] = {
    0x00000000u,  // PMU1 0x150：bit3 = 0
    0xFFFF8003u,  // PMU1 0x290：bit18 = 1
    0x00001140u,  // CLKSEL_CON(128)：与 Armbian 相同
    0x00000140u,  // CLKSEL_CON(129)：bit11 = 0（I2S7 的源与 Armbian 不同）
    0x00000003u,  // CLKSEL_CON(138)：GPLL ÷4
    0x03355460u,  // CLKSEL_CON(139)：分子 0x0335、分母 0x5460
    0x000000A0u,  // CLKSEL_CON(140)：bit0 = 0
    0x0000008Bu,  // CLKSEL_CON(157)：与 Armbian 相同
    0x00000000u,  // CLKGATE_CON(17)
    0x00000000u,  // CLKGATE_CON(59)
    0x00000000u,  // CLKGATE_CON(60)
    0x00000000u,  // CLKGATE_CON(61)
    0x00000000u,  // CLKGATE_CON(65)
    0x00000000u,  // SOFTRST_CON(59)
    0x00000000u,  // SOFTRST_CON(60)
    0x00000000u,  // SOFTRST_CON(61)
    0x00000000u,  // SOFTRST_CON(65)
    0u,           // PMU_CLKSEL_CON(15)（未读）
    0x00000000u,  // PMU_CLKGATE_CON(4)：bit11 = 0
    0x00000000u,  // SYS_GRF 0x304
    0u,           // SYS_GRF 0x384（未读）
    0u, 0u,       // VO1_GRF 0x004、0x008（未读）
    0u, 0u, 0u,   // BUS_IOC 0x04C、0x078、0x07C（未读）
    0u, 0u,       // VCCIO3_5_IOC 0x124、0x13C（未读）
    0xFF1137CBu,  // GPIO2 0x070：bit15 = 0，GPIO2_B7 读为低
  };
  // 已读：PMU1（0..1）、CRU（2..16）、PMU_CLKGATE_CON(4)（18）、SYS_GRF 0x304（19）、GPIO2（28）。
  const uint32_t   mask = 0x0001FFFFu | 0x00040000u | 0x00080000u | 0x10000000u;
  HRX_SNAPSHOT     s = MakeSnap(V, mask, 1u);
  HRX_SNAP_DECODE  d;
  HRX_GATE_CHECK   c;

  Section("decode: Windows");
  HrxDecodeSnapshot(&s, &d);
  Check(d.PdVo1Request == 0u && d.PdVo1Powered == 1u, "PD_VO1 powered (0x290 bit18 = 1)");
  Check(d.AclkRootDiv == 3u && d.AclkRootHz == 500000000u, "aclk_hdmirx_root = CPLL / 3, same as Armbian");
  Check(d.AudSrc == 0u && d.AudDiv == 4u && d.AudSrcHz == 297000000u,
        "clk_hdmirx_aud_src = GPLL / 4 = 297000000 Hz (0x528 = 0x03)");
  Check(d.AudFracNum == 0x0335u && d.AudFracDen == 0x5460u && d.AudFracSel == 0u,
        "audio fractional divider num 0x0335 den 0x5460, not selected");
  Check(d.RefsrcHz == 428571429u, "clk_hdmitrx_refsrc = 428571429 Hz (0x574 = 0x8B, same as Armbian)");
  Check(d.GatePclkGpio2 == 0u && d.GatePclkVo1Grf == 0u && d.GateAudFrac == 0u,
        "all gates open (0x844, 0x8EC, 0x8F0, 0x8F4, 0x904 read 0)");
  Check(d.RstBiu == 0u && d.RstAxi == 0u && d.RstApb == 0u && d.RstRef == 0u && d.RstPSHdmirx == 0u,
        "all resets released");
  Check(d.FiveVValid == 1u && d.FiveVLevel == 0u,
        "GPIO2_B7 reads low (bit15 = 0), i.e. 5V present by the board polarity");
  // platform.md：这组读数下"能否上电"的第 2、3 项与"能否访问"的第 2、3 项都已满足。
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == 0u, "power check passes (item %u)", c.Item);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == 0u, "access check passes (item %u)", c.Item);
}

// =====================================================================================================================
// "能否上电"的 4 项逐项（全开通过 + 每项一个不满足的分支）
// =====================================================================================================================
static void
TestPowerGate (void)
{
  uint32_t       v[HRX_SNAP_COUNT];
  HRX_SNAPSHOT   s;
  HRX_GATE_CHECK c;
  const uint32_t all = 0x1FFFFFFFu;  // 29 项全部已读

  Section("power gate");
  FillAllOn(v);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == 0u, "all on: power check passes");
  Check(HrxCheckAccessReady(&s).Item == 0u, "all on: access check passes too");

  // 第 1 项：快照无效（设想输入：读数器在某块未映射时给出 Valid = 0）。
  s = MakeSnap(v, all, 0u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_VALID && c.Reg == HRX_SNAP_REG_NONE,
        "invalid snapshot -> item %u, no register to blame", c.Item);

  // 第 2 项之一：0x150 bit3 = 1（请求下电）。
  FillAllOn(v);
  v[HRX_SNAP_PMU1_150] = 0x00000008u;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PD_VO1 && c.Reg == HRX_SNAP_PMU1_150 && c.Bit == HRX_PMU1_PD_VO1_REQ_BIT &&
        c.Value == 0x00000008u,
        "0x150 bit3 = 1 -> item %u, register %u, bit %u, value 0x%08X", c.Item, c.Reg, c.Bit, c.Value);

  // 第 2 项之二：0x290 bit18 = 0（未上电）。
  FillAllOn(v);
  v[HRX_SNAP_PMU1_290] = 0x00000000u;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PD_VO1 && c.Reg == HRX_SNAP_PMU1_290 && c.Bit == HRX_PMU1_PD_VO1_DONE_BIT,
        "0x290 bit18 = 0 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之一：CLKGATE_CON(59) bit0（aclk_hdcp1_root 的父时钟门控）关闭。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_59] = 0x00000001u;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PARENTS && c.Reg == HRX_SNAP_CLKGATE_59 && c.Bit == 0u,
        "0x8EC bit0 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之二：CLKGATE_CON(59) bit9（HCLK_VO1）关闭——检查顺序中最后一位。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_59] = (1u << 9);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PARENTS && c.Reg == HRX_SNAP_CLKGATE_59 && c.Bit == 9u,
        "0x8EC bit9 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之三：CLKGATE_CON(65) bit9（clk_hdmitrx_refsrc）关闭。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_65] = (1u << 9);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PARENTS && c.Reg == HRX_SNAP_CLKGATE_65 && c.Bit == 9u,
        "0x904 bit9 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 4 项：状态是 FAILED（回退失败后寄存器状态未知）。
  FillAllOn(v);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_FAILED);
  Check(c.Item == HRX_PWR_ITEM_STATE && c.Reg == HRX_SNAP_REG_NONE && c.Value == HRX_CTRL_STATE_FAILED,
        "state FAILED -> item %u, no register, value = state %u", c.Item, c.Value);

  // PMU1 未读（构造输入：读数器在块未映射时先给第 1 项；这里验证判定不把未读当 0）。
  FillAllOn(v);
  s = MakeSnap(v, all & ~((1u << HRX_SNAP_PMU1_150) | (1u << HRX_SNAP_PMU1_290)), 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PD_VO1 && c.Reg == HRX_SNAP_PMU1_150 && c.Bit == HRX_SNAP_BIT_NONE,
        "PMU1 unread -> item %u, register %u, no bit", c.Item, c.Reg);
}

// =====================================================================================================================
// "能否访问"的 3 项逐项（第 1 项复用"能否上电"的第 2、3 项）
// =====================================================================================================================
static void
TestAccessGate (void)
{
  uint32_t       v[HRX_SNAP_COUNT];
  HRX_SNAPSHOT   s;
  HRX_GATE_CHECK c;
  const uint32_t all = 0x1FFFFFFFu;

  Section("access gate");
  // 第 1 项：PD_VO1 不满足时按"能否访问"的第 1 项报出（寄存器与位照带）。
  FillAllOn(v);
  v[HRX_SNAP_PMU1_150] = 0x00000008u;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_POWER && c.Reg == HRX_SNAP_PMU1_150 && c.Bit == HRX_PMU1_PD_VO1_REQ_BIT,
        "power item unmet -> access item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 2 项之一：CLKGATE_CON(61) bit9（ACLK_HDMIRX）关闭。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_61] = (1u << 9);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_CLKGATE_61 && c.Bit == 9u,
        "0x8F4 bit9 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 2 项之二：CLKGATE_CON(61) bit11（CLK_HDMIRX_REF）关闭（bit9、bit10 开时才轮到它）。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_61] = (1u << 11);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_CLKGATE_61 && c.Bit == 11u,
        "0x8F4 bit11 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 2 项之三：CLKGATE_CON(65) bit8（PCLK_S_HDMIRX）关闭。
  FillAllOn(v);
  v[HRX_SNAP_CLKGATE_65] = (1u << 8);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_CLKGATE_65 && c.Bit == 8u,
        "0x904 bit8 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 2 项之四：PMU_CLKGATE_CON(4) bit11（CLK_CR_PARA）关闭。
  FillAllOn(v);
  v[HRX_SNAP_PMU_CLKGATE_4] = (1u << 11);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_PMU_CLKGATE_4 && c.Bit == 11u,
        "PMU_CLKGATE_CON(4) bit11 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之一：SOFTRST_CON(61) bit9（axi）仍置位。
  FillAllOn(v);
  v[HRX_SNAP_SOFTRST_61] = (1u << 9);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_RESETS && c.Reg == HRX_SNAP_SOFTRST_61 && c.Bit == 9u,
        "0xAF4 bit9 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之二：SOFTRST_CON(59) bit7（biu）仍置位。
  FillAllOn(v);
  v[HRX_SNAP_SOFTRST_59] = (1u << 7);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_RESETS && c.Reg == HRX_SNAP_SOFTRST_59 && c.Bit == 7u,
        "0xAEC bit7 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 第 3 项之三：SOFTRST_CON(65) bit8（p_s_hdmirx）仍置位。
  FillAllOn(v);
  v[HRX_SNAP_SOFTRST_65] = (1u << 8);
  s = MakeSnap(v, all, 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_RESETS && c.Reg == HRX_SNAP_SOFTRST_65 && c.Bit == 8u,
        "0xB04 bit8 = 1 -> item %u, register %u, bit %u", c.Item, c.Reg, c.Bit);

  // 判定所用的寄存器未读时不把未读当 0（构造输入：CLKGATE_CON(61) 缺）。
  FillAllOn(v);
  s = MakeSnap(v, all & ~(1u << HRX_SNAP_CLKGATE_61), 1u);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_GATES && c.Reg == HRX_SNAP_CLKGATE_61 && c.Bit == HRX_SNAP_BIT_NONE,
        "CLKGATE_CON(61) unread -> item %u, register %u, no bit", c.Item, c.Reg);

  // 全关组：门控全关、复位全置位，两项判定的第一个不满足项都能报出。
  memset(v, 0, HRX_SNAP_COUNT * sizeof(uint32_t));
  v[HRX_SNAP_PMU1_150] = 0x00000008u;              // PD_VO1 请求下电
  v[HRX_SNAP_CLKGATE_59] = 0xFFFFFFFFu;            // 父时钟门控全关（含 bit12 PCLK_VO1GRF）
  v[HRX_SNAP_CLKGATE_61] = 0xFFFFFFFFu;
  v[HRX_SNAP_CLKGATE_65] = 0xFFFFFFFFu;
  v[HRX_SNAP_PMU_CLKGATE_4] = 0xFFFFFFFFu;
  v[HRX_SNAP_SOFTRST_59] = 0xFFFFFFFFu;
  v[HRX_SNAP_SOFTRST_61] = 0xFFFFFFFFu;
  v[HRX_SNAP_SOFTRST_65] = 0xFFFFFFFFu;
  s = MakeSnap(v, all, 1u);
  c = HrxCheckPowerReady(&s, HRX_CTRL_STATE_OFF);
  Check(c.Item == HRX_PWR_ITEM_PD_VO1, "all off: power check first fails at item %u", c.Item);
  c = HrxCheckAccessReady(&s);
  Check(c.Item == HRX_ACC_ITEM_POWER, "all off: access check first fails at item %u", c.Item);
}

// =====================================================================================================================
// 上电与下电的步骤表与执行器（HRX-CAP-CTRL-PWR）：模拟寄存器 + 回调记录
// =====================================================================================================================

// 模拟寄存器的一项：块下标、块内偏移、当前值。
typedef struct {
  uint32_t Block;
  uint32_t Offset;
  uint32_t Value;
} SimRegEntry;

// 模拟寄存器的初始值：platform.md"开发板读数"的 Armbian 一组（快照单测同一来源）。
// PMU1CRU、IOC、VO1_GRF 该组没有读数，按该节说明取 0（VO1_GRF 在上电前门关读不到）。
// PHY_CONFIG 取上电后的读数 0x103（bit0 PHY_RESET、bit1 PHY_PDDQ、bit8 HDMI_DISABLE 都是 1）。
static const SimRegEntry PowerInit[] = {
  { HRX_BLOCK_CONTROLLER, 0x00C0u, 0x00000103u },
  { HRX_BLOCK_PMU1,    0x150u,  0x00000441u },
  { HRX_BLOCK_PMU1,    0x290u,  0xFEDF0001u },
  { HRX_BLOCK_CRU,     0x500u,  0x00001140u },
  { HRX_BLOCK_CRU,     0x8ECu,  0x0000D048u },
  { HRX_BLOCK_CRU,     0x8F4u,  0x00002000u },
  { HRX_BLOCK_CRU,     0x904u,  0x000000FFu },
  { HRX_BLOCK_CRU,     0xAECu,  0x00000000u },
  { HRX_BLOCK_CRU,     0xAF4u,  0x00000000u },
  { HRX_BLOCK_PMU1CRU, 0x33Cu,  0x00000000u },
  { HRX_BLOCK_PMU1CRU, 0x810u,  0x00000000u },
  { HRX_BLOCK_BUS_IOC, 0x078u,  0x00000000u },
  { HRX_BLOCK_BUS_IOC, 0x07Cu,  0x00000000u },
  { HRX_BLOCK_BUS_IOC, 0x213Cu, 0x00000000u },
  { HRX_BLOCK_VO1_GRF, 0x008u,  0x00000000u },
  { HRX_BLOCK_BUS_IOC, 0x223Cu, 0x00000000u },   // VCCIO3_5_IOC 0x23C：Windows 下开发板实测 0x00000000
};
#define POWER_INIT_COUNT ((int)(sizeof(PowerInit) / sizeof(PowerInit[0])))
#define SIM_REG_MAX 24
#define SIM_LOG_MAX 48
#define SIM_WAIT_MAX 8

typedef struct {
  SimRegEntry Reg[SIM_REG_MAX];
  int         RegCount;
  SimRegEntry Log[SIM_LOG_MAX];    // 收到的写入（原样含写使能高位），按执行顺序
  int         LogCount;
  uint32_t    WaitUs[SIM_WAIT_MAX];
  int         WaitCount;
  int         BeforeCount;         // 每步之前的通知次数
  // 注入一：这一笔（块、偏移、写值）之后的下一次读返回错值——覆盖写步回读不符。
  int         FaultWriteOn;
  uint32_t    FaultBlock;
  uint32_t    FaultOffset;
  uint32_t    FaultWriteVal;
  // 注入二：第 N 次读之后全部读返回错值——覆盖上电第 19 步（"能否访问"）的注入。
  int         ArmAfterReads;
  uint32_t    FaultReadVal;        // 注入的读数
  int         ReadCount;
  int         FaultPending;
  int         FaultAllReads;
} SimState;

static void
SimInit (SimState *s)
{
  memset(s, 0, sizeof(*s));
  s->RegCount = POWER_INIT_COUNT;
  memcpy(s->Reg, PowerInit, sizeof(PowerInit));
}

static SimRegEntry *
SimFind (SimState *s, uint32_t Block, uint32_t Offset)
{
  int i;

  for (i = 0; i < s->RegCount; i++) {
    if (s->Reg[i].Block == Block && s->Reg[i].Offset == Offset) {
      return &s->Reg[i];
    }
  }
  return NULL;
}

static uint32_t
SimReadCb (void *Cookie, uint32_t Block, uint32_t Offset)
{
  SimState *s = (SimState *)Cookie;

  if (s->FaultPending) {
    s->FaultPending = 0;
    return s->FaultReadVal;
  }
  if (s->FaultAllReads) {
    return s->FaultReadVal;
  }
  s->ReadCount++;
  if (s->ArmAfterReads != 0 && s->ReadCount > s->ArmAfterReads) {
    return s->FaultReadVal;          // 写步回读之后的读（第 19 步的重读）注入错值
  }
  {
    SimRegEntry *r = SimFind(s, Block, Offset);
    return r != NULL ? r->Value : 0u;
  }
}

static void
SimWriteCb (void *Cookie, uint32_t Block, uint32_t Offset, uint32_t Value)
{
  SimState    *s = (SimState *)Cookie;
  SimRegEntry *r = SimFind(s, Block, Offset);
  uint32_t     mask = Value >> 16;   // CRU/GRF/IOC 的写使能：高 16 位为 1 的位才写入

  if (s->LogCount < SIM_LOG_MAX) {
    s->Log[s->LogCount].Block = Block;
    s->Log[s->LogCount].Offset = Offset;
    s->Log[s->LogCount].Value = Value;
    s->LogCount++;
  }
  if (s->FaultWriteOn && s->FaultBlock == Block && s->FaultOffset == Offset && s->FaultWriteVal == Value) {
    s->FaultPending = 1;             // 下一读（本步的回读）返回错值
  }
  if (r == NULL) {
    if (s->RegCount >= SIM_REG_MAX) {
      return;
    }
    r = &s->Reg[s->RegCount++];
    r->Block = Block;
    r->Offset = Offset;
    r->Value = 0u;
  }
  if (Block == HRX_BLOCK_CONTROLLER) {
    // 接收控制器的寄存器没有写使能（registers.md"访问规则"）：整字写入。
    r->Value = Value;
  } else {
    r->Value = (r->Value & ~mask) | (Value & mask);
  }
}

static void
SimWaitCb (void *Cookie, uint32_t Us)
{
  SimState *s = (SimState *)Cookie;

  if (s->WaitCount < SIM_WAIT_MAX) {
    s->WaitUs[s->WaitCount++] = Us;
  }
}

static void
SimBeforeCb (void *Cookie, uint32_t Num)
{
  SimState *s = (SimState *)Cookie;

  (void)Num;
  s->BeforeCount++;
}

static const HRX_STEP_CALLBACKS SimCb = { SimReadCb, SimWriteCb, SimWaitCb, SimBeforeCb };

// 全部寄存器是否都回到初始值（回退与下电的判据）。
static int
SimMatchesInit (const SimState *s)
{
  int i;

  if (s->RegCount != POWER_INIT_COUNT) {
    return 0;
  }
  for (i = 0; i < s->RegCount; i++) {
    if (s->Reg[i].Block != PowerInit[i].Block || s->Reg[i].Offset != PowerInit[i].Offset ||
        s->Reg[i].Value != PowerInit[i].Value) {
      return 0;
    }
  }
  return 1;
}

// 上电前快照（"真实输入"的 Armbian 组：常开域九项已读、VO1_GRF 未读；跳步分支的设想
// 输入另行给定 CLKGATE_CON(59) 与 VO1_GRF 0x008 的读数）。
static HRX_SNAPSHOT
MakePowerSnap (uint32_t Clkgate59, uint32_t Vo1Grf008, int Vo1Read)
{
  uint32_t     v[HRX_SNAP_COUNT];
  uint32_t     mask = 0x0007FFFFu;   // 已读：PMU1（0..1）、CRU（2..16）、PMU1CRU（17..18）
  HRX_SNAPSHOT s;

  memset(v, 0, sizeof(v));
  v[HRX_SNAP_PMU1_150] = 0x00000441u;
  v[HRX_SNAP_PMU1_290] = 0xFEDF0001u;
  v[HRX_SNAP_CLKSEL_128] = 0x00001140u;
  v[HRX_SNAP_CLKGATE_59] = Clkgate59;
  v[HRX_SNAP_CLKGATE_61] = 0x00002000u;
  v[HRX_SNAP_CLKGATE_65] = 0x000000FFu;
  v[HRX_SNAP_VO1_GRF_008] = Vo1Grf008;
  if (Vo1Read) {
    mask |= (1u << HRX_SNAP_VO1_GRF_008);
  }
  s = MakeSnap(v, mask, 1u);
  return s;
}

// 步骤表的一项与期望逐字段比较（偏移、写值含写使能、回读核对的掩码与期望值、名字）。
// 延时步以 WantWrite 传微秒数。
static void
CheckStep (const HRX_PWR_PLAN *Plan, int Idx, uint32_t WantNum, uint32_t WantKind, uint32_t WantBlock,
           uint32_t WantOffset, uint32_t WantWrite, uint32_t WantMask, uint32_t WantRd, const char *WantName)
{
  const HRX_PWR_STEP *s = &Plan->Step[Idx];
  int same = s->Kind == WantKind && s->Num == WantNum && (uint32_t)s->Block == WantBlock &&
             (uint32_t)s->Offset == WantOffset && s->RdMask == WantMask && s->RdValue == WantRd;

  if (WantKind == HRX_STEP_WRITE) {
    same = same && s->Write == WantWrite && s->Name != NULL && strcmp(s->Name, WantName) == 0;
  } else if (WantKind == HRX_STEP_UPDATE) {
    same = same && s->Write == 0u && s->Name != NULL && strcmp(s->Name, WantName) == 0;
  } else if (WantKind == HRX_STEP_DELAY) {
    same = same && s->Us == WantWrite;
  }
  Check(same, "step %u: block %u offset 0x%03X write 0x%08X, check mask 0x%X expect 0x%X",
        WantNum, WantBlock, WantOffset, WantWrite, WantMask, WantRd);
}

// 上电步骤表与 design.md 的"上电步骤表"逐项对照（21 步，Armbian 输入下第 16、18 步在场）。
static void
TestPowerOnPlan (void)
{
  HRX_SNAPSHOT snap = MakePowerSnap(0x0000D048u, 0u, 0);
  HRX_PWR_PLAN plan;

  Section("power-on plan");
  HrxBuildPowerOnPlan(&snap, &plan);
  Check(plan.Count == 21u && HRX_PWR_STEP_MAX == 21u, "Armbian input (PCLK_VO1GRF closed): all 21 steps present");
  Check(plan.Step[0].Num == 1u && plan.Step[15].Num == 16u && plan.Step[16].Num == 17u &&
        plan.Step[17].Num == 18u && plan.Step[18].Num == 19u && plan.Step[19].Num == 20u &&
        plan.Step[20].Num == 21u,
        "step numbers keep the design numbering when nothing is skipped");
  CheckStep(&plan, 0,  1, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x500, 0x1F801100u, 0x1F80u, 0x1100u, "CLKSEL_CON(128)");
  CheckStep(&plan, 1,  2, HRX_STEP_WRITE, HRX_BLOCK_PMU1CRU, 0x33C, 0x007F0000u, 0x7Fu, 0u, "PMU_CLKSEL_CON(15)");
  CheckStep(&plan, 2,  3, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x00020000u, 0x2u, 0u, "CLKGATE_CON(59)");
  CheckStep(&plan, 3,  4, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8F4, 0x0E000000u, 0xE00u, 0u, "CLKGATE_CON(61)");
  CheckStep(&plan, 4,  5, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x904, 0x01000000u, 0x100u, 0u, "CLKGATE_CON(65)");
  CheckStep(&plan, 5,  6, HRX_STEP_WRITE, HRX_BLOCK_PMU1CRU, 0x810, 0x08000000u, 0x800u, 0u, "PMU_CLKGATE_CON(4)");
  CheckStep(&plan, 6,  7, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000E00u, 0xE00u, 0xE00u, "SOFTRST_CON(61)");
  CheckStep(&plan, 7,  8, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800080u, 0x80u, 0x80u, "SOFTRST_CON(59)");
  CheckStep(&plan, 8,  9, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  CheckStep(&plan, 9,  10, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000000u, 0xE00u, 0u, "SOFTRST_CON(61)");
  CheckStep(&plan, 10, 11, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800000u, 0x80u, 0u, "SOFTRST_CON(59)");
  CheckStep(&plan, 11, 12, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  CheckStep(&plan, 12, 13, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x078, 0xFFF05550u, 0xFFF0u, 0x5550u, "BUS_IOC 0x078");
  CheckStep(&plan, 13, 14, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x07C, 0x000F0005u, 0xFu, 0x5u, "BUS_IOC 0x07C");
  CheckStep(&plan, 14, 15, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x213C, 0x03FC0000u, 0x3FCu, 0u, "VCCIO3_5_IOC 0x13C");
  CheckStep(&plan, 15, 16, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x10000000u, 0x1000u, 0u, "CLKGATE_CON(59)");
  CheckStep(&plan, 16, 17, HRX_STEP_WRITE, HRX_BLOCK_VO1_GRF, 0x008, 0x00060006u, 0x6u, 0x6u, "VO1_GRF 0x008");
  CheckStep(&plan, 17, 18, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x10001000u, 0x1000u, 0x1000u, "CLKGATE_CON(59)");
  Check(plan.Step[18].Kind == HRX_STEP_ACCESS && plan.Step[18].Num == 19u,
        "step 19 re-reads the access registers and re-checks access");
  CheckStep(&plan, 19, 20, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0xC0, 0u, 0x3u, 0u, "PHY_CONFIG");
  Check(plan.Step[19].RdMask == HRX_CTRL_PHY_WAKE_MASK && HRX_CTRL_PHY_WAKE_MASK == 0x3u,
        "step 20 clears PHY_RESET (bit 0) and PHY_PDDQ (bit 1), leaving HDMI_DISABLE (bit 8) alone");
  CheckStep(&plan, 20, 21, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x223C, 0x000C000Cu, 0xCu, 0xCu, "VCCIO3_5_IOC 0x23C");

  // 第 16、18 步跳过（设想输入：PCLK_VO1GRF 已打开，CLKGATE_CON(59) bit12 = 0）：
  // 19 步，编号保留 17、19、20 与 21，没有开关门的两笔写，第 17 步仍写固定值。
  {
    HRX_SNAPSHOT snapOpen = MakePowerSnap(0x0000C048u, 0u, 1);
    HRX_PWR_PLAN planOpen;

    HrxBuildPowerOnPlan(&snapOpen, &planOpen);
    Check(planOpen.Count == 19u, "PCLK_VO1GRF open: steps 16 and 18 skipped (19 steps)");
    Check(planOpen.Step[15].Num == 17u && planOpen.Step[16].Num == 19u && planOpen.Step[17].Num == 20u &&
          planOpen.Step[18].Num == 21u,
          "skip keeps the numbering of steps 17, 19, 20 and 21");
    CheckStep(&planOpen, 15, 17, HRX_STEP_WRITE, HRX_BLOCK_VO1_GRF, 0x008, 0x00060006u, 0x6u, 0x6u,
              "VO1_GRF 0x008");
    CheckStep(&planOpen, 17, 20, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0xC0, 0u, 0x3u, 0u, "PHY_CONFIG");
    CheckStep(&planOpen, 18, 21, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x223C, 0x000C000Cu, 0xCu, 0xCu,
              "VCCIO3_5_IOC 0x23C");
  }
}

// 恢复步骤表与 design.md 的"下电步骤表"对照：相反顺序、复位先置位再恢复、
// 临时开关 PCLK_VO1GRF、快照值原样恢复。
static void
TestPowerOffPlan (void)
{
  HRX_SNAPSHOT snap = MakePowerSnap(0x0000D048u, 0u, 0);
  HRX_PWR_PLAN plan;

  Section("power-off plan");
  HrxBuildPowerOffPlan(&snap, 20u, 1, &plan);
  Check(plan.Count == 18u, "full recovery: 18 steps (17 writes and one 150 us wait)");
  CheckStep(&plan, 0,  1, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0xC0, 0u, 0x3u, 0x3u, "PHY_CONFIG");
  CheckStep(&plan, 1,  2, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x10000000u, 0x1000u, 0u, "CLKGATE_CON(59)");
  CheckStep(&plan, 2,  3, HRX_STEP_WRITE, HRX_BLOCK_VO1_GRF, 0x008, 0x00060000u, 0x6u, 0u, "VO1_GRF 0x008");
  CheckStep(&plan, 3,  4, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x10001000u, 0x1000u, 0x1000u, "CLKGATE_CON(59)");
  CheckStep(&plan, 4,  5, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x213C, 0x03FC0000u, 0x3FCu, 0u, "VCCIO3_5_IOC 0x13C");
  CheckStep(&plan, 5,  6, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x07C, 0x000F0000u, 0xFu, 0u, "BUS_IOC 0x07C");
  CheckStep(&plan, 6,  7, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x078, 0xFFF00000u, 0xFFF0u, 0u, "BUS_IOC 0x078");
  CheckStep(&plan, 7,  8, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000E00u, 0xE00u, 0xE00u, "SOFTRST_CON(61)");
  CheckStep(&plan, 8,  9, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800080u, 0x80u, 0x80u, "SOFTRST_CON(59)");
  CheckStep(&plan, 9,  10, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  CheckStep(&plan, 10, 11, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800000u, 0x80u, 0u, "SOFTRST_CON(59)");
  CheckStep(&plan, 11, 12, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000000u, 0xE00u, 0u, "SOFTRST_CON(61)");
  CheckStep(&plan, 12, 13, HRX_STEP_WRITE, HRX_BLOCK_PMU1CRU, 0x810, 0x08000000u, 0x800u, 0u, "PMU_CLKGATE_CON(4)");
  CheckStep(&plan, 13, 14, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x904, 0x01000000u, 0x100u, 0u, "CLKGATE_CON(65)");
  CheckStep(&plan, 14, 15, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8F4, 0x0E000000u, 0xE00u, 0u, "CLKGATE_CON(61)");
  CheckStep(&plan, 15, 16, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x8EC, 0x00020000u, 0x2u, 0u, "CLKGATE_CON(59)");
  CheckStep(&plan, 16, 17, HRX_STEP_WRITE, HRX_BLOCK_PMU1CRU, 0x33C, 0x007F0000u, 0x7Fu, 0u, "PMU_CLKSEL_CON(15)");
  CheckStep(&plan, 17, 18, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0x500, 0x1F801100u, 0x1F80u, 0x1100u, "CLKSEL_CON(128)");

  // 下电（N = 21）：第 21 步最先恢复——两脚的施密特位清 0（上电前的开发板实测值），其后与
  // N = 20 的 18 步相同。
  {
    HRX_PWR_PLAN p20 = plan;
    int          i;
    int          same = 1;

    HrxBuildPowerOffPlan(&snap, 21u, 1, &plan);
    Check(plan.Count == 19u, "full power-off (N = 21): 19 steps, the Schmitt restore first");
    CheckStep(&plan, 0, 1, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x223C, 0x000C0000u, 0xCu, 0u, "VCCIO3_5_IOC 0x23C");
    for (i = 0; i < 18; i++) {
      const HRX_PWR_STEP *a = &plan.Step[i + 1];
      const HRX_PWR_STEP *b = &p20.Step[i];
      if (a->Kind != b->Kind || a->Block != b->Block || a->Offset != b->Offset || a->Write != b->Write ||
          a->RdMask != b->RdMask || a->RdValue != b->RdValue) {
        same = 0;
      }
    }
    Check(same, "after the Schmitt restore, N = 21 recovers exactly the N = 20 steps in the same order");
    // 控制器不可访问：PHY_CONFIG 不恢复，IOC 里的施密特位照样恢复。
    HrxBuildPowerOffPlan(&snap, 21u, 0, &plan);
    Check(plan.Count == 18u && (uint32_t)plan.Step[0].Offset == 0x223Cu && plan.Step[1].Offset == 0x8ECu,
          "N = 21 without access: 18 steps, Schmitt restore first, then the gate (no PHY_CONFIG)");
  }

  // 控制器不可访问（上电早步失败后的回退、或下电时撤销 HPD 被"能否访问"拒绝）：
  // 恢复表不含 PHY_CONFIG 的读改步，范围是第 1～18 步（CRU、IOC、GRF）。
  HrxBuildPowerOffPlan(&snap, 20u, 0, &plan);
  Check(plan.Count == 17u, "no access: recovery has 17 steps (steps 1..18 only)");
  Check(plan.Step[0].Kind == HRX_STEP_WRITE && plan.Step[0].Offset == 0x8ECu,
        "no access: the first recovery step is the PCLK_VO1GRF gate, not PHY_CONFIG");
  {
    int i;
    int noPhy = 1;
    for (i = 0; i < (int)plan.Count; i++) {
      if (plan.Step[i].Kind == HRX_STEP_UPDATE && plan.Step[i].Offset == 0x00C0u) {
        noPhy = 0;
      }
    }
    Check(noPhy, "no access: no PHY_CONFIG step is generated");
  }

  // 判定层：接收控制器窗口未映射时，即使"能否访问"通过也不允许恢复 PHY_CONFIG——该步的
  // 读改写会读到 0、写 0，回读核对的期望值 0x3 不可能满足，恢复会误报失败。
  {
    HRX_GATE_CHECK ok = HrxGateCheckOk();
    HRX_GATE_CHECK gates = HrxGateCheckFail(HRX_ACC_ITEM_GATES, HRX_SNAP_CLKGATE_61,
                                            HRX_GATE_PCLK_HDMIRX_BIT, 0xFFFFFFFFu);

    Check(HrxPhyRestoreAllowed(0, &ok) == 0,
          "window unmapped: PHY restore not allowed even when the access check passes");
    Check(HrxPhyRestoreAllowed(1, &ok) == 1,
          "window mapped and access passes: PHY restore allowed");
    Check(HrxPhyRestoreAllowed(1, &gates) == 0 && HrxPhyRestoreAllowed(0, &gates) == 0,
          "access check fails: PHY restore not allowed whether the window is mapped or not");
  }

  // 第 19 步（"能否访问"）失败：没有写 PHY_CONFIG，恢复表与第 18 步失败时相同（17 步）。
  HrxBuildPowerOffPlan(&snap, 19u, 1, &plan);
  Check(plan.Count == 17u && plan.Step[0].Kind == HRX_STEP_WRITE && plan.Step[0].Offset == 0x8ECu,
        "recovery for step 19 (access check only) has no PHY step: 17 steps, first is the gate");

  // 部分恢复（上电第 13 步失败）：只含第 1～13 步的字段——没有第 15、17 步的三个寄存器。
  HrxBuildPowerOffPlan(&snap, 13u, 1, &plan);
  Check(plan.Count == 12u, "recovery for steps 1..13 has 12 steps");
  Check((uint32_t)plan.Step[0].Block == HRX_BLOCK_BUS_IOC && (uint32_t)plan.Step[0].Offset == 0x078u,
        "first restore is the last written field (BUS_IOC 0x078, reverse order)");
  {
    int i;
    int clean = 1;
    for (i = 0; i < (int)plan.Count; i++) {
      if ((plan.Step[i].Block == HRX_BLOCK_BUS_IOC &&
           (plan.Step[i].Offset == 0x07C || plan.Step[i].Offset == 0x213C)) ||
          plan.Step[i].Block == HRX_BLOCK_VO1_GRF) {
        clean = 0;
      }
    }
    Check(clean, "recovery for steps 1..13 touches none of the step-15/17 registers");
  }
}

// DDC 最小复位：四根接收控制器复位与 DDC 恢复项，不关电源域，不改显示输出。
static void
TestDdcResetPlan (void)
{
  HRX_PWR_PLAN plan;
  HRX_STEP_RESULT res;
  SimState sim;

  Section("ddc reset plan");
  HrxBuildDdcResetPlan(&plan);
  Check(plan.Count == HRX_DDC_RESET_PLAN_STEPS && plan.Count == 13u && HRX_PWR_STEP_MAX >= plan.Count,
        "DDC reset has 13 steps and fits the shared power-step executor");
  CheckStep(&plan, 0, 1, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000E00u, 0xE00u, 0xE00u, "SOFTRST_CON(61)");
  CheckStep(&plan, 1, 2, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800080u, 0x80u, 0x80u, "SOFTRST_CON(59)");
  CheckStep(&plan, 2, 3, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  CheckStep(&plan, 3, 4, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAF4, 0x0E000000u, 0xE00u, 0u, "SOFTRST_CON(61)");
  CheckStep(&plan, 4, 5, HRX_STEP_WRITE, HRX_BLOCK_CRU, 0xAEC, 0x00800000u, 0x80u, 0u, "SOFTRST_CON(59)");
  CheckStep(&plan, 5, 6, HRX_STEP_DELAY, 0, 0, 150u, 0, 0, "");
  Check(plan.Step[6].Kind == HRX_STEP_ACCESS && plan.Step[6].Num == 7u,
        "step 7 rechecks receiver access after all four resets are released");
  CheckStep(&plan, 7, 8, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0xC0, 0u, 0x3u, 0u, "PHY_CONFIG");
  CheckStep(&plan, 8, 9, HRX_STEP_WRITE, HRX_BLOCK_BUS_IOC, 0x223C, 0x000C000Cu, 0xCu, 0xCu,
            "VCCIO3_5_IOC 0x23C");
  CheckStep(&plan, 9, 10, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0x2F0, 0u, 0x6u, 0x2u, "HDCP2_CONFIG");
  CheckStep(&plan, 10, 11, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0x164, 0u, 0xFFFFu, 0x8015u,
            "I2C_SLAVE_CONFIG1");
  CheckStep(&plan, 11, 12, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0x5C0, 0u, 0xFFu, 1u,
            "SCDC_REGBANK_CONFIG0");
  CheckStep(&plan, 12, 13, HRX_STEP_UPDATE, HRX_BLOCK_CONTROLLER, 0x4428, 0u, 0x1FFu, 0x50u,
            "DMA_CONFIG11");

  SimInit(&sim);
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 0u && res.DoneSteps == 13u && sim.WaitCount == 2 &&
        sim.WaitUs[0] == 150u && sim.WaitUs[1] == 150u,
        "all 13 reset steps pass with two 150 us reset waits");
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0xAF4u)->Value == 0u &&
        SimFind(&sim, HRX_BLOCK_CRU, 0xAECu)->Value == 0u &&
        SimFind(&sim, HRX_BLOCK_CRU, 0x500u)->Value == 0x00001140u &&
        SimFind(&sim, HRX_BLOCK_PMU1, 0x150u)->Value == 0x00000441u,
        "axi/apb/ref/biu are released; clocks and PD_VO1 are not changed");
  Check(SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x00C0u)->Value == 0x00000100u &&
        SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x223Cu)->Value == 0x0000000Cu &&
        SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x02F0u)->Value == 0x00000002u,
        "PHY is awake, Schmitt inputs are on and HDCP2 override is restored");
  Check(SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x0164u)->Value == 0x00008015u &&
        SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x05C0u)->Value == 1u &&
        SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x4428u)->Value == 0x50u,
        "SDA holds, SCDC version, slave 0x50 and idle EDID read/write enables are restored");
  SimInit(&sim);
  sim.FaultWriteOn = 1;
  sim.FaultBlock = HRX_BLOCK_CRU;
  sim.FaultOffset = 0xAF4u;
  sim.FaultWriteVal = 0x0E000000u;
  sim.FaultReadVal = 0x00000E00u;
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 4u && res.DoneSteps == 3u && SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x0164u) == NULL,
        "a reset-release readback failure stops at step 4 and never writes the DDC restore registers");
}

// 执行器在模拟寄存器上运行：全部成功、每一步回读不符、恢复中回读不符、第 19 步不通过。
static void
TestPowerRun (void)
{
  HRX_SNAPSHOT   snap = MakePowerSnap(0x0000D048u, 0u, 0);
  HRX_PWR_PLAN   plan;
  HRX_PWR_PLAN   back;
  HRX_STEP_RESULT res;
  SimState       sim;
  int            i;

  Section("power run");
  // 全部成功：21 步、18 笔写（17 个写步加第 20 步的读改写）、两处 150 µs、每一步之前落盘通知。
  SimInit(&sim);
  HrxBuildPowerOnPlan(&snap, &plan);
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 0u && res.FailCount == 0u && res.DoneSteps == 21u,
        "all 21 steps pass on the Armbian state");
  Check(sim.WaitCount == 2 && sim.WaitUs[0] == 150u && sim.WaitUs[1] == 150u,
        "two 150 us waits (steps 9 and 12)");
  Check(sim.BeforeCount == 21, "persist notified before every step");
  // 每一笔写与步骤表逐项一致（块、偏移、写值含写使能）。第 20 步的读改写夹在第 18 步与
  // 第 21 步之间，比较时跳过它在记录里的那一笔。
  {
    int w = 0;
    int same = sim.LogCount == 18;
    for (i = 0; same && i < (int)plan.Count; i++) {
      if (plan.Step[i].Kind == HRX_STEP_UPDATE) {
        w++;
        continue;
      }
      if (plan.Step[i].Kind != HRX_STEP_WRITE) {
        continue;
      }
      same = w < sim.LogCount && sim.Log[w].Block == plan.Step[i].Block &&
             sim.Log[w].Offset == plan.Step[i].Offset && sim.Log[w].Value == plan.Step[i].Write;
      w++;
    }
    Check(same && w == 18, "every write matches its plan entry (block, offset, value with write-enable)");
  }
  Check(SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x223Cu)->Value == 0x0000000Cu,
        "VCCIO3_5_IOC 0x23C: step 21 turns the Schmitt input on for SCL and SDA (bits 2..3)");
  // 写使能语义下的终值：选源分频、门控、复位、引脚复用与 GRF 位，其余位不动。
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0x500u)->Value == 0x00001140u,
        "CLKSEL_CON(128): [12:7] = 0x22 (CPLL / 3), other bits unchanged");
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0x8ECu)->Value == 0x0000D048u,
        "CLKGATE_CON(59): aclk_hdmirx_root opened (bit1), PCLK_VO1GRF closed again (bit12)");
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0x8F4u)->Value == 0x00002000u &&
        SimFind(&sim, HRX_BLOCK_CRU, 0x904u)->Value == 0x000000FFu,
        "CLKGATE_CON(61)/(65): receiver gates 9..11 and bit8 written open, audio gate 13 untouched");
  Check(SimFind(&sim, HRX_BLOCK_CRU, 0xAECu)->Value == 0u && SimFind(&sim, HRX_BLOCK_CRU, 0xAF4u)->Value == 0u,
        "SOFTRST_CON(59)/(61): resets set and released again");
  Check(SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x078u)->Value == 0x00005550u &&
        SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x07Cu)->Value == 0x5u,
        "BUS_IOC 0x078/0x07C: GPIO3_D1..D4 muxed to function 5");
  Check(SimFind(&sim, HRX_BLOCK_BUS_IOC, 0x213Cu)->Value == 0u,
        "VCCIO3_5_IOC 0x13C: pulls cleared ([9:2] = 0)");
  Check(SimFind(&sim, HRX_BLOCK_VO1_GRF, 0x008u)->Value == 0x6u,
        "VO1_GRF 0x008: SCLIN/SDAIN masks set (bits 1..2)");
  Check(SimFind(&sim, HRX_BLOCK_PMU1CRU, 0x33Cu)->Value == 0u && SimFind(&sim, HRX_BLOCK_PMU1CRU, 0x810u)->Value == 0u,
        "PMU_CLKSEL_CON(15) [6:0] = 0 and PMU_CLKGATE_CON(4) bit11 = 0 (already at the target values)");
  Check(SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x00C0u)->Value == 0x00000100u,
        "PHY_CONFIG: PHY_RESET and PHY_PDDQ cleared (0x103 -> 0x100), HDMI_DISABLE (bit 8) kept");

  // 第 16、18 步跳过的运行（设想输入）：19 步、16 笔写，PCLK_VO1GRF 保持打开。
  // 模拟寄存器的初值照前提改：门开着（0x8EC bit12 = 0，其余仍为 Armbian 读数）。
  {
    HRX_SNAPSHOT   snapOpen = MakePowerSnap(0x0000C048u, 0u, 1);
    HRX_PWR_PLAN   planOpen;
    HRX_STEP_RESULT rOpen;

    HrxBuildPowerOnPlan(&snapOpen, &planOpen);
    SimInit(&sim);
    SimFind(&sim, HRX_BLOCK_CRU, 0x8ECu)->Value = 0x0000C048u;
    HrxRunSteps(&planOpen, &SimCb, &sim, 1, &rOpen);
    Check(rOpen.FailedNum == 0u && rOpen.DoneSteps == 19u && sim.LogCount == 16 && sim.WaitCount == 2,
          "skip run: 19 steps, 16 writes, two waits, no failures");
    Check(SimFind(&sim, HRX_BLOCK_CRU, 0x8ECu)->Value == 0x0000C048u,
          "PCLK_VO1GRF gate left open (bit12 untouched)");
    Check(SimFind(&sim, HRX_BLOCK_VO1_GRF, 0x008u)->Value == 0x6u,
          "VO1_GRF 0x008 still written to the fixed value");
    Check(SimFind(&sim, HRX_BLOCK_CONTROLLER, 0x00C0u)->Value == 0x00000100u,
          "skip run: PHY is still taken out of reset (step 20 has no skip condition)");
    // 跳过分支的下电（设想输入）：快照中门开着，恢复不含临时开关的两步，VO1_GRF 恢复为快照值。
    HrxBuildPowerOffPlan(&snapOpen, 20u, 1, &planOpen);
    Check(planOpen.Count == 16u, "skip recovery: no temporary gate steps (16 steps)");
    Check((uint32_t)planOpen.Step[1].Block == HRX_BLOCK_VO1_GRF && planOpen.Step[1].Write == 0x00060000u,
          "skip recovery: VO1_GRF restored to the pre-power value, no gate writes");
  }

  // 只执行到第 16 步（设想输入：第 16 步成功、第 17 步之前中止）：恢复不含第 17 步的
  // 字段，但要把第 16 步打开的 PCLK_VO1GRF 关回去。
  {
    HRX_PWR_PLAN back16;

    HrxBuildPowerOffPlan(&snap, 16u, 1, &back16);
    Check(back16.Count == 15u, "recovery for steps 1..16 has 15 steps");
    Check((uint32_t)back16.Step[0].Block == HRX_BLOCK_CRU &&
          (uint32_t)back16.Step[0].Offset == 0x8ECu && back16.Step[0].Write == 0x10001000u,
          "recovery for steps 1..16 closes the gate opened by step 16 first");
  }

  // 每一个写步回读不符：执行器停在第一步不符处，报告步号、偏移、期望值与读数；
  // 对第 1～N 步恢复后，寄存器全部回到初始值。
  for (i = 0; i < (int)plan.Count; i++) {
    const HRX_PWR_STEP *s = &plan.Step[i];
    SimState       s2;
    HRX_STEP_RESULT r2;
    uint32_t       faultRead;

    if (s->Kind != HRX_STEP_WRITE) {
      continue;
    }
    faultRead = ~s->RdValue & s->RdMask;   // 设想注入值：核对位必不符
    SimInit(&s2);
    s2.FaultWriteOn = 1;
    s2.FaultBlock = s->Block;
    s2.FaultOffset = s->Offset;
    s2.FaultWriteVal = s->Write;
    s2.FaultReadVal = faultRead;
    HrxRunSteps(&plan, &SimCb, &s2, 1, &r2);
    Check(r2.FailedNum == s->Num && r2.FailedOffset == s->Offset && r2.Expected == s->RdValue &&
          r2.Read == faultRead && r2.DoneSteps == (uint32_t)i,
          "fault at step %u: stops there, reports num/offset/expected/read", s->Num);
    s2.FaultWriteOn = 0;                   // 恢复运行不带注入（恢复的写值可能与本步写值相同）
    s2.FaultPending = 0;
    HrxBuildPowerOffPlan(&snap, s->Num, 1, &back);
    HrxRunSteps(&back, &SimCb, &s2, 0, &r2);
    Check(r2.FailedNum == 0u && SimMatchesInit(&s2),
          "fault at step %u: recovery clean, registers back to the pre-power values", s->Num);
  }

  // 第 19 步（"能否访问"）不通过：报告步号 19 与判定的第一项，全部字段恢复。
  SimInit(&sim);
  sim.ArmAfterReads = 16;                  // 16 笔写的回读之后（第 19 步的重读）开始注入
  sim.FaultReadVal = 0xFFFFFFFFu;
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 19u && res.FailedOffset == 0u && res.Expected == HRX_ACC_ITEM_POWER &&
        res.Read == 0xFFFFFFFFu,
        "fault at step 19: access check fails at item 1 (all-ones read), full recovery follows");
  sim.ArmAfterReads = 0;                   // 恢复运行不带注入
  HrxBuildPowerOffPlan(&snap, 19u, 1, &back);
  HrxRunSteps(&back, &SimCb, &sim, 0, &res);
  Check(res.FailedNum == 0u && SimMatchesInit(&sim),
        "step 19 failure: recovery of all steps clean, registers back to initial");

  // 第 20 步（清 PHY_RESET 与 PHY_PDDQ）回读不符：报告步号 20、偏移 0xC0、期望 0、读数 1；
  // 恢复先把这两位置回 1（0x103），再恢复其余字段。
  SimInit(&sim);
  sim.FaultWriteOn = 1;
  sim.FaultBlock = HRX_BLOCK_CONTROLLER;
  sim.FaultOffset = 0x00C0u;
  sim.FaultWriteVal = 0x00000100u;         // 0x103 读改写之后写入的值
  sim.FaultReadVal = 0x00000001u;          // 读回的 PHY_RESET 位仍为 1
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 20u && res.FailedOffset == 0x00C0u && res.Expected == 0u &&
        res.Read == 1u && res.DoneSteps == 19u,
        "fault at step 20: PHY readback mismatch reported (num 20, offset 0xC0)");
  sim.FaultWriteOn = 0;
  sim.FaultPending = 0;
  HrxBuildPowerOffPlan(&snap, 20u, 1, &back);
  HrxRunSteps(&back, &SimCb, &sim, 0, &res);
  Check(res.FailedNum == 0u && SimMatchesInit(&sim),
        "step 20 failure: recovery puts PHY_RESET and PHY_PDDQ back and restores the other fields");

  // 第 21 步（施密特输入）回读不符：报告步号 21 与偏移 0x223C；此时第 19 步已通过、第 20 步
  // 写过 PHY_CONFIG，恢复按 N = 21 进行，全部字段回到初始值（施密特位为 0、PHY 为 0x103）。
  SimInit(&sim);
  sim.FaultWriteOn = 1;
  sim.FaultBlock = HRX_BLOCK_BUS_IOC;
  sim.FaultOffset = 0x223Cu;
  sim.FaultWriteVal = HRX_DDC_SMT_ON_WRITE;
  sim.FaultReadVal = 0u;                   // 读回两位仍为 0
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  Check(res.FailedNum == 21u && res.FailedOffset == 0x223Cu && res.Expected == 0xCu && res.Read == 0u &&
        res.DoneSteps == 20u,
        "fault at step 21: Schmitt readback mismatch reported (num 21, offset 0x223C, want 0xC got 0)");
  sim.FaultWriteOn = 0;
  sim.FaultPending = 0;
  HrxBuildPowerOffPlan(&snap, 21u, 1, &back);
  HrxRunSteps(&back, &SimCb, &sim, 0, &res);
  Check(res.FailedNum == 0u && SimMatchesInit(&sim),
        "step 21 failure: recovery clears the Schmitt bits, puts PHY back and restores the other fields");

  // 恢复中某一步回读不符：只记录，继续恢复其余步骤。
  SimInit(&sim);
  HrxRunSteps(&plan, &SimCb, &sim, 1, &res);
  HrxBuildPowerOffPlan(&snap, 21u, 1, &back);
  sim.FaultWriteOn = 1;
  sim.FaultBlock = HRX_BLOCK_VO1_GRF;
  sim.FaultOffset = 0x008u;
  sim.FaultWriteVal = back.Step[3].Write;  // 恢复第 4 步：VO1_GRF 的恢复写（第 1 步施密特、第 2 步 PHY、第 3 步开门）
  sim.FaultReadVal = ~back.Step[3].RdValue & back.Step[3].RdMask;
  HrxRunSteps(&back, &SimCb, &sim, 0, &res);
  Check(res.FailedNum == 4u && res.FailCount == 1u && res.DoneSteps == 18u,
        "recovery fault at step 4: recorded once, the remaining steps still executed");
  Check(sim.LogCount == 36, "18 power-on writes plus all 18 recovery writes despite the fault");
  Check(SimMatchesInit(&sim), "recovery fault: every other register still restored to initial");
}

// =====================================================================================================================
// 5V 去抖（HRX-CAP-CTRL-HPD）：间隔 1 ms 采样 10 次、至少 7 次为 0 判"有 5V"
// （controller/design.md 的"5V 检测"，与主线驱动相同）。边界：恰 7 次低判有、6 次低判无。
// =====================================================================================================================
static void
TestFiveVDebounce (void)
{
  uint32_t s[HRX_FIVEV_SAMPLES];
  int      i;

  Section("5V debounce");
  Check(HRX_FIVEV_SAMPLES == 10u && HRX_FIVEV_LOW_MIN == 7u,
        "ten samples, at least 7 low samples mean 5V present");
  // 边界一：恰 7 次低（0）判"有 5V"。低电平不要求连续（采样间隔 1 ms，与位置无关）。
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = (i < 3) ? 1u : 0u;          // 3 高 7 低
  }
  Check(HrxFiveVDebounce(s) == 1, "exactly 7 low samples -> 5V present (the passing boundary)");
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = (i < 4) ? 1u : 0u;          // 4 高 6 低
  }
  Check(HrxFiveVDebounce(s) == 0, "only 6 low samples -> no 5V (the failing boundary)");
  // 全低与全高。
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = 0u;
  }
  Check(HrxFiveVDebounce(s) == 1, "all 10 low -> 5V present");
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = 1u;
  }
  Check(HrxFiveVDebounce(s) == 0, "all 10 high -> no 5V");
  // 乱序 7 次低（低电平分散在 10 次里，不连续；高电平在下标 0、2、5）。
  {
    static const uint32_t Mixed[HRX_FIVEV_SAMPLES] = { 1u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u };
    Check(HrxFiveVDebounce(Mixed) == 1, "7 low samples scattered over the 10 reads -> 5V present");
  }
  // 电平的极性：platform.md"开发板读数"Windows 一组 GPIO2 0x070 = 0xFF1137CB 的 bit15 = 0
  // （GPIO2_B7 读为低 = 信号源供 5V）。作为一次真实输入取它的电平，其余 9 次与它相同。
  for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
    s[i] = (0xFF1137CBu >> HRX_GPIO2_B7_BIT) & 1u;
  }
  Check(s[0] == 0u && HrxFiveVDebounce(s) == 1,
        "the board reading 0xFF1137CB (bit15 = 0, low) repeats as 10 low samples -> 5V present");
  // 开发板实测的五种接线（controller/platform.md "开发板读数"的五行）：没接、回接第二个口
  // （下电）、回接第二个口（上电）、拔下（上电中）、拔下（下电），10 次采样全是低。去抖对
  // 每一行都判"有 5V"——错在脚的电平与配置，不在去抖；上电的两行实测就是 "5V present"。
  // GPIO 中断计数在五种情况下都是 1（启动时的自检），插拔不增加。
  {
    int row;
    int allPresent = 1;

    for (row = 0; row < 5; row++) {
      for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
        s[i] = 0u;
      }
      if (HrxFiveVDebounce(s) != 1) {
        allPresent = 0;
      }
    }
    Check(allPresent, "all five board wirings sample ten lows: debounce reports 5V present for each");
  }

  // 采样的文字（就绪结论代码 5 的读数）：L 为低、H 为高，返回低电平个数，与去抖同一口径。
  {
    char text[HRX_FIVEV_SAMPLES + 1u];
    uint32_t low;
    int row;
    int allLow = 1;

    // 开发板实测的五种接线（同上）：10 次采样全是低，文字为 LLLLLLLLLL、低电平 10 个。
    for (row = 0; row < 5; row++) {
      for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
        s[i] = 0u;
      }
      memset(text, 'x', sizeof(text));
      low = HrxFiveVSampleText(s, text);
      if (low != 10u || strcmp(text, "LLLLLLLLLL") != 0) {
        allLow = 0;
      }
    }
    Check(allLow, "the five board wirings: sample text LLLLLLLLLL, 10 low");
    // 开发板实测（改正上下拉之后，线接回显示器而 HDMI IN 没有信号源）：hrxdiag 5v 十个采样 H、去抖为 no 5V。
    for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
      s[i] = 1u;
    }
    memset(text, 'x', sizeof(text));
    low = HrxFiveVSampleText(s, text);
    Check(low == 0u && strcmp(text, "HHHHHHHHHH") == 0 && HrxFiveVDebounce(s) == 0,
          "board reading without a source: sample text HHHHHHHHHH, 0 low, no 5V");
    // 设想值：两个边界（3 高 7 低、4 高 6 低）与乱序的 7 次低，个数与去抖一致，末尾补 0。
    for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
      s[i] = (i < 3) ? 1u : 0u;
    }
    memset(text, 'x', sizeof(text));
    low = HrxFiveVSampleText(s, text);
    Check(low == 7u && strcmp(text, "HHHLLLLLLL") == 0 && HrxFiveVDebounce(s) == 1,
          "3 high 7 low: text HHHLLLLLLL, 7 low, 5V present");
    for (i = 0; i < (int)HRX_FIVEV_SAMPLES; i++) {
      s[i] = (i < 4) ? 1u : 0u;
    }
    memset(text, 'x', sizeof(text));
    low = HrxFiveVSampleText(s, text);
    Check(low == 6u && strcmp(text, "HHHHLLLLLL") == 0 && HrxFiveVDebounce(s) == 0,
          "4 high 6 low: text HHHHLLLLLL, 6 low, no 5V");
    {
      static const uint32_t Mixed[HRX_FIVEV_SAMPLES] = { 1u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u };
      memset(text, 'x', sizeof(text));
      low = HrxFiveVSampleText(Mixed, text);
      Check(low == 7u && strcmp(text, "HLHLLHLLLL") == 0 && text[HRX_FIVEV_SAMPLES] == '\0',
            "scattered 7 low: text HLHLLHLLLL, terminated after 10 characters");
    }
  }
}

// =====================================================================================================================
// 5V 检测脚的配置（HRX-CAP-CTRL-HPD）：controller/design.md 的"5V 检测"。
// 序列是 hrx_calc.h 的 HrxBuildFiveVPinPlan，驱动 hrx_driver.c 的 HrxFiveVPinSetup 在启动
// 设备时按它写并回读。真实输入是开发板实测的寄存器读数（platform.md "开发板读数"
// Windows 一组）：BUS_IOC 0x04C = 0x00000099（[15:12] = 0，已是 GPIO）、
// VCCIO3_5_IOC 0x124 = 0x00005F7F（[15:14] = 1，下拉——这就是脚一直读低的原因）。
// =====================================================================================================================
static void
TestFiveVPin (void)
{
  HRX_FIVEV_PIN_PLAN p;
  uint32_t           mux = 0x00000099u;   // 开发板实测：BUS_IOC 0x04C
  uint32_t           pull = 0x00005F7Fu;  // 开发板实测：VCCIO3_5_IOC 0x124
  uint32_t           i;

  Section("5V pin");
  // 板上读数：复用已是 GPIO，上下拉是下拉（1），配置未就位。
  Check(HrxFiveVPinConfigured(mux, pull) == 0,
        "board values (0x04C 0x00000099, 0x124 0x00005F7F): pull 1 = pull-down, not configured");
  Check(((pull >> HRX_PULL_GPIO2B7_SHIFT) & 3u) == 1u, "VCCIO3_5_IOC 0x124 [15:14] = 1 (pull-down)");
  Check(((mux >> HRX_MUX_GPIO2B7_SHIFT) & 0xFu) == 0u, "BUS_IOC 0x04C [15:12] = 0 (GPIO)");

  HrxBuildFiveVPinPlan(&p);
  Check(p.Count == HRX_FIVEV_PIN_OP_MAX && p.Count == 2u, "two writes: mux, then pull");
  Check(p.Op[0].Offset == 0x04Cu && p.Op[0].Write == 0xF0000000u && p.Op[0].Mask == 0xF000u &&
        p.Op[0].Value == 0u && strcmp(p.Op[0].Name, "BUS_IOC 0x04C") == 0,
        "step 1 BUS_IOC 0x04C: write enable 0xF000, mux 0 (GPIO)");
  Check(p.Op[1].Offset == HRX_SNAP_OFF_VCCIO35_124 && p.Op[1].Write == 0xC0000000u &&
        p.Op[1].Mask == 0xC000u && p.Op[1].Value == 0u &&
        strcmp(p.Op[1].Name, "VCCIO3_5_IOC 0x124") == 0,
        "step 2 VCCIO3_5_IOC 0x124: write enable 0xC000, pull 0 (none)");

  // 按写使能语义套到板上读数：只改 B7 的字段，同组其余脚不动。
  for (i = 0; i < p.Count; i++) {
    uint32_t mask = p.Op[i].Write >> 16;
    uint32_t value = p.Op[i].Write & 0xFFFFu;
    uint32_t *reg = (p.Op[i].Offset == 0x04Cu) ? &mux : &pull;

    *reg = (*reg & ~mask) | (value & mask);
  }
  Check(mux == 0x00000099u, "after the mux write: 0x04C unchanged (B7 already GPIO, B4/B1 stay)");
  Check(pull == 0x00001F7Fu, "after the pull write: 0x124 = 0x00001F7F (B7 none, B0..B6 unchanged)");
  Check(HrxFiveVPinConfigured(mux, pull) == 1, "after both writes the pin is configured");
  Check((mux & p.Op[0].Mask) == p.Op[0].Value && (pull & p.Op[1].Mask) == p.Op[1].Value,
        "readback of both fields equals the expected values");

  // 快照解码带上 5V 脚的上下拉：同一份板上读数（加上 GPIO2 0x070 的电平）。
  {
    uint32_t v[HRX_SNAP_COUNT];
    uint32_t mask = (1u << HRX_SNAP_BUS_IOC_04C) | (1u << HRX_SNAP_VCCIO35_124) |
                    (1u << HRX_SNAP_GPIO2_070);
    HRX_SNAPSHOT    s;
    HRX_SNAP_DECODE d;

    memset(v, 0, sizeof(v));
    v[HRX_SNAP_BUS_IOC_04C] = 0x00000099u;
    v[HRX_SNAP_VCCIO35_124] = 0x00005F7Fu;
    v[HRX_SNAP_GPIO2_070] = 0xFF1137CBu;
    s = MakeSnap(v, mask, 1u);
    HrxDecodeSnapshot(&s, &d);
    Check(d.MuxGpio2B7 == 0u && d.PullGpio2B7 == 1u && d.FiveVValid == 1u && d.FiveVLevel == 0u,
          "decode: mux 0 (GPIO), pull 1 (pull-down), level 0 (low) on the board snapshot");
  }
}

// 从"第 1 字节起"读满 256 次时，最后一次的下标是 256，超出存储（合法下标 0..255）。
// 前 255 次与写入字节错开一位比较：第 0 档相等 107、第 1 档 97（开发板实测）。
// 第 0 档存储末字节是 0xB6；越界处若返回 0xB6，相等数会多 1，与实测不符。
// 因此越界取值取 0x00，这个取值是为与开发板实测的相等数一致。
#define HRX_TEST_EDID_PAST_END 0x00u

// 校验纯函数的模拟存储：两遍读各有起点（0 = 第 0 字节起，1 = 第 1 字节起），
// Wait 记下每次的毫秒数，Read 按当前遍的起点从存储取字节。
typedef struct {
  uint8_t  Storage[HRX_EDID_SIZE];
  uint32_t Origin[2];
  uint32_t ReadCount;
  uint32_t WaitCount;
  uint32_t WaitMs[4];
} HRX_TEST_VERIFY_CTX;

// 等待回调：按次序记下每次的毫秒数。
static void
VerifyWait (void *Cookie, uint32_t Ms)
{
  HRX_TEST_VERIFY_CTX *c = (HRX_TEST_VERIFY_CTX *)Cookie;

  if (c->WaitCount < 4u) {
    c->WaitMs[c->WaitCount] = Ms;
  }
  c->WaitCount++;
}

// 读出 256 字节回调：按当前遍的起点从模拟存储取字节，越界取 HRX_TEST_EDID_PAST_END。
static void
VerifyRead (void *Cookie, uint8_t *Out)
{
  HRX_TEST_VERIFY_CTX *c = (HRX_TEST_VERIFY_CTX *)Cookie;
  uint32_t origin = (c->ReadCount < 2u) ? c->Origin[c->ReadCount] : 0u;
  uint32_t k;

  for (k = 0u; k < HRX_EDID_SIZE; k++) {
    uint32_t idx = k + origin;

    Out[k] = (idx < HRX_EDID_SIZE) ? c->Storage[idx] : (uint8_t)HRX_TEST_EDID_PAST_END;
  }
  c->ReadCount++;
}

// 在模拟存储上跑校验纯函数。BadIndex 小于 HRX_EDID_SIZE 时，把该存储字节设为 BadValue，
// 用来核对"存储里有一字节确实写错"。
static void
RunVerify (const uint8_t *Expected, uint32_t Origin1, uint32_t Origin2,
           uint32_t BadIndex, uint32_t BadValue,
           HRX_TEST_VERIFY_CTX *Ctx, HRX_EDID_VERIFY_RESULT *Out)
{
  static const HRX_EDID_VERIFY_CALLBACKS cb = { VerifyWait, VerifyRead };

  memcpy(Ctx->Storage, Expected, HRX_EDID_SIZE);
  if (BadIndex < HRX_EDID_SIZE) {
    Ctx->Storage[BadIndex] = (uint8_t)BadValue;
  }
  Ctx->Origin[0] = Origin1;
  Ctx->Origin[1] = Origin2;
  Ctx->ReadCount = 0u;
  Ctx->WaitCount = 0u;
  memset(Ctx->WaitMs, 0, sizeof(Ctx->WaitMs));
  HrxVerifyEdidWrite(Expected, &cb, Ctx, Out);
}

// 写 EDID 序列在模拟寄存器上的执行：模拟序列里出现的读改写寄存器、定时器基准与 MAINUNIT_0
// 的状态，256 字节一项只计数。
// DMA_CONFIG11 的 bit7（EDID_WRITE_EN）读回恒为 0：开发板实测写入 0x600100D0 后读回
// 0x60010050，而随后写的 256 个字节都进了存储。
// MAINUNIT_0_INT_STATUS：写定时器基准后置 bit26（模拟锁定；NoLock 为 1 时不置，模拟屏蔽关闭
// 时状态不记录事件），写清除寄存器按位清掉。
typedef struct {
  uint32_t PhyConfig;
  uint32_t Hdcp2Config;
  uint32_t I2cSlaveConfig1;
  uint32_t ScdcRegbankConfig0;
  uint32_t DmaConfig11;
  uint32_t TimerRefBase;
  uint32_t Mu0Status;
  uint32_t NoLock;            // 1 = 写基准后不置锁定位
  uint32_t Dma11Write[4];     // 依次写进 DMA_CONFIG11 的整字
  uint32_t Dma11WriteCount;
  uint32_t I2cWriteCount;     // 写 I2C_SLAVE_CONFIG1 的次数
  uint32_t I2cBeforeBytes;    // 1 = 写 I2C_SLAVE_CONFIG1 发生在写 256 字节之前
  uint32_t PrepWrites;        // HDCP2_CONFIG、SCDC_REGBANK_CONFIG0 与定时器基准的写入次数（都应在写字节之前）
  uint32_t PrepAfterBytes;    // 上一项里发生在写字节之后的次数
  uint32_t ClearStatusRead;   // CLEAR 项写之前读到的状态（应为清除寄存器 - 0x8 的读数）
  uint32_t ClearBeforeBase;   // 1 = 清锁定位发生在写基准之前
  uint32_t PollDone;
  uint32_t PollMs;
  uint32_t BytesWritten;
  uint32_t Unknown;           // 序列碰到了模拟以外的偏移
} HRX_TEST_EDID_REGS;

static uint32_t *
EdidRegSlot (HRX_TEST_EDID_REGS *R, uint32_t Offset)
{
  if (Offset == HRX_CTRL_PHY_CONFIG) {
    return &R->PhyConfig;
  }
  if (Offset == HRX_CTRL_HDCP2_CONFIG) {
    return &R->Hdcp2Config;
  }
  if (Offset == HRX_CTRL_I2C_SLAVE_CONFIG1) {
    return &R->I2cSlaveConfig1;
  }
  if (Offset == HRX_CTRL_SCDC_REGBANK_CONFIG0) {
    return &R->ScdcRegbankConfig0;
  }
  if (Offset == HRX_CTRL_DMA_CONFIG11) {
    return &R->DmaConfig11;
  }
  R->Unknown++;
  return NULL;
}

// 与 hrx_hw.c 的执行同一套语义：UPDATE 读、按掩码改、写；WRITE 整字写；CLEAR 先读状态再写
// 清除寄存器；POLL 每 1 ms 判一次，至多 Ms 毫秒。
static void
RunEdidPlan (const HRX_EDID_PLAN *P, HRX_TEST_EDID_REGS *R)
{
  uint32_t i;

  for (i = 0u; i < P->Count; i++) {
    const HRX_EDID_OP *op = &P->Op[i];
    uint32_t          *slot;
    uint32_t           old;
    uint32_t           v;

    if (op->Kind == HRX_EDID_OP_BYTES) {
      R->BytesWritten += HRX_EDID_SIZE;
      continue;
    }
    if (op->Kind == HRX_EDID_OP_WRITE) {
      if (op->Offset != HRX_CTRL_GLOBAL_TIMER_REF_BASE) {
        R->Unknown++;
        continue;
      }
      R->TimerRefBase = op->Value;
      R->PrepWrites++;
      R->PrepAfterBytes += (R->BytesWritten != 0u) ? 1u : 0u;
      if (!R->NoLock) {
        R->Mu0Status |= HRX_CTRL_TIMER_BASE_LOCKED_MASK;
      }
      continue;
    }
    if (op->Kind == HRX_EDID_OP_CLEAR) {
      if (op->Offset != HRX_CTRL_MAINUNIT_0_INT_CLEAR ||
          op->Offset - HRX_CTRL_INT_STATUS_FROM_CLEAR != HRX_CTRL_MAINUNIT_0_INT_STATUS) {
        R->Unknown++;
        continue;
      }
      R->ClearStatusRead = R->Mu0Status;
      R->Mu0Status &= ~op->Value;
      R->ClearBeforeBase = (R->TimerRefBase == 0u) ? 1u : 0u;
      continue;
    }
    if (op->Kind == HRX_EDID_OP_POLL) {
      uint32_t ms = 0u;

      if (op->Offset != HRX_CTRL_MAINUNIT_0_INT_STATUS) {
        R->Unknown++;
        continue;
      }
      while (!HrxEdidPollDone(op, R->Mu0Status) && ms < op->Ms) {
        ms++;
      }
      R->PollDone = HrxEdidPollDone(op, R->Mu0Status) ? 1u : 0u;
      R->PollMs = ms;
      continue;
    }
    slot = EdidRegSlot(R, op->Offset);
    if (slot == NULL) {
      continue;
    }
    if (op->Offset == HRX_CTRL_HDCP2_CONFIG || op->Offset == HRX_CTRL_SCDC_REGBANK_CONFIG0) {
      R->PrepWrites++;
      R->PrepAfterBytes += (R->BytesWritten != 0u) ? 1u : 0u;
    }
    old = *slot;
    if (op->Offset == HRX_CTRL_DMA_CONFIG11) {
      old &= ~HRX_CTRL_EDID_WRITE_EN_MASK;    // 写使能读回为 0（开发板实测）
    }
    v = HrxCtrlUpdateValue(old, op->Mask, op->Value);
    *slot = v;
    if (op->Offset == HRX_CTRL_DMA_CONFIG11 && R->Dma11WriteCount < 4u) {
      R->Dma11Write[R->Dma11WriteCount++] = v;
    }
    if (op->Offset == HRX_CTRL_I2C_SLAVE_CONFIG1) {
      R->I2cWriteCount++;
      R->I2cBeforeBytes = (R->BytesWritten == 0u) ? 1u : 0u;
    }
  }
}

// =====================================================================================================================
// 写 EDID 的十项寄存器序列（HRX-CAP-CTRL-EDID 的"写入与回读"）与写入后的校验纯函数：
// 序列核对寄存器、掩码、写值与次序，并在模拟寄存器上执行一遍；HrxVerifyEdidWrite 在模拟存储上
// 核对四种读起点组合与一个真实写错的字节，输入取两档 HrxBuildEdid 与开发板实测取值。
// =====================================================================================================================
static void
TestEdidSequence (void)
{
  // 开发板实测：edid write 0 写入后，单独回读的前 16 字节。
  static const uint8_t kBoardHead[16] = {
    0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u,
    0x49u, 0x70u, 0x08u, 0x30u, 0x00u, 0x00u, 0x00u, 0x00u
  };
  // 开发板实测：写完之后紧接着的那一遍读错开一个字节，回读的前 8 字节。
  static const uint8_t kBoardShifted[8] = {
    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u, 0x49u
  };
  HRX_EDID_PLAN           p;
  HRX_TEST_VERIFY_CTX     ctx;
  HRX_EDID_VERIFY_RESULT  r;
  uint8_t                 ed0[HRX_EDID_SIZE];
  uint8_t                 ed1[HRX_EDID_SIZE];
  uint32_t                bad;

  Section("edid sequence");

  // 真实输入：两档 EDID 由 HrxBuildEdid 生成，开发板上 edid write 0/1 写入的就是它们。
  Check(HrxBuildEdid(0u, ed0) == 0 && HrxBuildEdid(1u, ed1) == 0,
        "both profiles build (0 = success)");
  Check(memcmp(ed0, kBoardHead, sizeof(kBoardHead)) == 0,
        "profile 0 first 16 bytes match the board read of the stored EDID");
  Check(ed0[0] == 0x00u && ed0[255] == 0xB6u,
        "profile 0 byte 0 is 0x00 and the last byte is 0xB6");
  Check(HRX_TEST_EDID_PAST_END != ed0[255],
        "the past-end read value differs from the last stored byte");

  // ---- 写序列：十项，核对寄存器、掩码、写值与次序 ----
  HrxBuildEdidWritePlan(&p);
  Check(p.Count == HRX_EDID_OP_MAX && p.Count == 10u,
        "ten steps: wake PHY, HDCP2 switch override, SDA hold, SCDC sink version, timer base (clear, write, wait),"
        " write enable + slave address, 256 bytes, clear both enables");
  Check(p.Op[0].Kind == HRX_EDID_OP_UPDATE && p.Op[0].Offset == HRX_CTRL_PHY_CONFIG &&
        p.Op[0].Mask == HRX_CTRL_PHY_WAKE_MASK && p.Op[0].Value == 0u,
        "step 1: PHY_CONFIG mask 0x3, value 0 clears PHY_RESET and PHY_PDDQ before EDID is written");
  Check(HrxCtrlUpdateValue(0x00000103u, p.Op[0].Mask, p.Op[0].Value) == 0x00000100u,
        "step 1 on the board reading 0x00000103 leaves 0x00000100 (HDMI_DISABLE stays set)");
  Check(HRX_CTRL_HDCP2_CONFIG == 0x02F0u && HRX_CTRL_HDCP2_SWITCH_MASK == 0x6u && HRX_CTRL_HDCP2_SWITCH_VALUE == 0x2u,
        "HDCP2_CONFIG at 0x02F0: bit2 override value, bit1 override enable (mainline writes enable 1, value 0)");
  Check(p.Op[1].Kind == HRX_EDID_OP_UPDATE && p.Op[1].Offset == HRX_CTRL_HDCP2_CONFIG &&
        p.Op[1].Mask == 0x6u && p.Op[1].Value == 0x2u && strcmp(p.Op[1].Name, "HDCP2_CONFIG") == 0,
        "step 2: HDCP2_CONFIG mask 0x6, value 0x2 (switch override on, override value 0)");
  Check(HRX_CTRL_I2C_SLAVE_CONFIG1 == 0x0164u && HRX_CTRL_I2C_SDA_HOLD_MASK == 0x0000FFFFu &&
        HRX_CTRL_I2C_SDA_OUT_HOLD == 0x80u && HRX_CTRL_I2C_SDA_IN_HOLD == 0x15u &&
        HRX_CTRL_I2C_SDA_HOLD_VALUE == 0x8015u,
        "I2C_SLAVE_CONFIG1 at 0x0164: [15:8] SDA out hold 0x80, [7:0] SDA in hold 0x15 (both Linux drivers)");
  Check(p.Op[2].Kind == HRX_EDID_OP_UPDATE && p.Op[2].Offset == HRX_CTRL_I2C_SLAVE_CONFIG1 &&
        p.Op[2].Mask == 0x0000FFFFu && p.Op[2].Value == 0x00008015u &&
        strcmp(p.Op[2].Name, "I2C_SLAVE_CONFIG1") == 0,
        "step 3: I2C_SLAVE_CONFIG1 mask 0xFFFF, value 0x8015");
  Check(p.Op[3].Kind == HRX_EDID_OP_UPDATE && p.Op[3].Offset == 0x05C0u && p.Op[3].Mask == 0xFFu &&
        p.Op[3].Value == 0x01u && strcmp(p.Op[3].Name, "SCDC_REGBANK_CONFIG0") == 0,
        "step 4: SCDC_REGBANK_CONFIG0 (0x05C0) mask 0xFF, sink version 1");
  Check(HRX_CTRL_MAINUNIT_0_INT_STATUS == 0x5010u && HRX_CTRL_MAINUNIT_0_INT_MASK_N == 0x5014u &&
        HRX_CTRL_MAINUNIT_0_INT_CLEAR == 0x5018u && HRX_CTRL_TIMER_BASE_LOCKED_MASK == 0x04000000u &&
        HRX_CTRL_MAINUNIT_0_INT_CLEAR - HRX_CTRL_INT_STATUS_FROM_CLEAR == HRX_CTRL_MAINUNIT_0_INT_STATUS,
        "MAINUNIT_0 group: status 0x5010, mask 0x5014, clear 0x5018 (status = clear - 8), TIMER_BASE_LOCKED bit26");
  Check(p.Op[4].Kind == HRX_EDID_OP_CLEAR && p.Op[4].Offset == HRX_CTRL_MAINUNIT_0_INT_CLEAR &&
        p.Op[4].Value == 0x04000000u,
        "step 5: clear TIMER_BASE_LOCKED only (0x04000000 to MAINUNIT_0_INT_CLEAR, status read first)");
  Check(p.Op[5].Kind == HRX_EDID_OP_WRITE && p.Op[5].Offset == 0x0028u && p.Op[5].Value == 428571429u &&
        p.Op[5].Value == 0x198B7B25u && strcmp(p.Op[5].Name, "GLOBAL_TIMER_REF_BASE") == 0,
        "step 6: GLOBAL_TIMER_REF_BASE (0x0028) written 428571429 = 0x198B7B25, not read back");
  Check(p.Op[6].Kind == HRX_EDID_OP_POLL && p.Op[6].Offset == HRX_CTRL_MAINUNIT_0_INT_STATUS &&
        p.Op[6].Mask == 0x04000000u && p.Op[6].Value == 0x04000000u && p.Op[6].Ms == 20u,
        "step 7: wait at most 20 ms for TIMER_BASE_LOCKED in MAINUNIT_0_INT_STATUS");
  Check(p.Op[7].Kind == HRX_EDID_OP_UPDATE && p.Op[7].Offset == HRX_CTRL_DMA_CONFIG11 &&
        p.Op[7].Mask == 0x1FFu && p.Op[7].Value == 0xD0u,
        "step 8: DMA_CONFIG11 mask 0x1FF, value 0xD0 = WRITE_EN (0x80) | slave address 0x50");
  Check(p.Op[8].Kind == HRX_EDID_OP_BYTES && p.Op[8].Read == 0u &&
        p.Op[8].Offset == HRX_CTRL_DMA_CONFIG10,
        "step 9: 256 bytes written to DMA_CONFIG10");
  Check(p.Op[9].Kind == HRX_EDID_OP_UPDATE && p.Op[9].Offset == HRX_CTRL_DMA_CONFIG11 &&
        p.Op[9].Mask == 0x180u && p.Op[9].Value == 0u,
        "step 10: DMA_CONFIG11 mask 0x180, value 0 clears both enables");

  // ---- 序列在模拟寄存器上执行一遍 ----
  // 开发板实测输入：PHY_CONFIG 上电后 0x00000100（旧驱动下为 0x00000103，两者都试）；
  // I2C_SLAVE_CONFIG1 上电后 0x00008015；DMA_CONFIG11 读 0x60010050（上一次写 EDID 的最后一项
  // 读回）；MAINUNIT_0_INT_STATUS 上电后 0xC40000C3（bit26 TIMER_BASE_LOCKED 已是 1）。
  // HDCP2_CONFIG 与 SCDC_REGBANK_CONFIG0 在开发板上还没有读过，取 0、全 1 与一个各段都不为 0
  // 的设想值。
  {
    static const uint32_t unread[3] = { 0x00000000u, 0xFFFFFFFFu, 0x12345678u };
    uint32_t k;

    for (k = 0u; k < 3u; k++) {
      HRX_TEST_EDID_REGS regs;

      memset(&regs, 0, sizeof(regs));
      regs.PhyConfig = (k == 0u) ? 0x00000100u : 0x00000103u;
      regs.Hdcp2Config = unread[k];
      regs.I2cSlaveConfig1 = 0x00008015u;
      regs.ScdcRegbankConfig0 = unread[k];
      regs.DmaConfig11 = 0x60010050u;
      regs.Mu0Status = 0xC40000C3u;
      RunEdidPlan(&p, &regs);
      Check(regs.Hdcp2Config == ((unread[k] & ~0x6u) | 0x2u),
            "HDCP2_CONFIG 0x%08X -> 0x%08X: override enable 1, override value 0, other bits kept",
            unread[k], regs.Hdcp2Config);
      Check(regs.ScdcRegbankConfig0 == ((unread[k] & 0xFFFFFF00u) | 0x01u),
            "SCDC_REGBANK_CONFIG0 0x%08X -> 0x%08X: sink version 1, bits 31..8 kept",
            unread[k], regs.ScdcRegbankConfig0);
      Check(regs.I2cWriteCount == 1u && regs.I2cBeforeBytes == 1u && regs.I2cSlaveConfig1 == 0x00008015u,
            "I2C_SLAVE_CONFIG1 board reading 0x00008015 stays 0x00008015: written once, before the bytes");
      Check(regs.PrepWrites == 3u && regs.PrepAfterBytes == 0u,
            "HDCP2_CONFIG, SCDC_REGBANK_CONFIG0 and the timer base are all written before the 256 bytes");
      Check(regs.ClearStatusRead == 0xC40000C3u && regs.ClearBeforeBase == 1u && regs.TimerRefBase == 428571429u,
            "lock bit cleared before the base is written (status read first: board value 0xC40000C3)");
      Check(regs.PollDone == 1u && regs.PollMs == 0u && regs.Mu0Status == 0xC40000C3u,
            "simulated lock after the base write: the wait ends at once, the other MAINUNIT_0 bits untouched");
      Check(regs.PhyConfig == 0x00000100u && regs.BytesWritten == HRX_EDID_SIZE && regs.Unknown == 0u,
            "PHY_CONFIG ends 0x00000100, 256 bytes written, no register outside the sequence touched");
      Check(regs.Dma11WriteCount == 2u && regs.Dma11Write[0] == 0x600100D0u && regs.Dma11Write[1] == 0x60010050u,
            "DMA_CONFIG11 from the board reading 0x60010050: writes 0x600100D0 then 0x60010050 (board-measured), "
            "bits 31..9 kept (got 0x%08X, 0x%08X)", regs.Dma11Write[0], regs.Dma11Write[1]);
    }
  }

  // 状态位在屏蔽关闭时不记录事件（设想输入）：等满 20 ms 判为没锁定，序列仍然走完。上电后
  // 状态里已有的锁定位（开发板实测 0xC40000C3）被第 5 项清掉，不会被当成本次的锁定。
  {
    HRX_TEST_EDID_REGS regs;
    HRX_EDID_PLAN      noClear;
    uint32_t           i;
    uint32_t           n = 0u;

    memset(&regs, 0, sizeof(regs));
    regs.PhyConfig = 0x00000100u;
    regs.I2cSlaveConfig1 = 0x00008015u;
    regs.DmaConfig11 = 0x60010050u;
    regs.Mu0Status = 0xC40000C3u;
    regs.NoLock = 1u;
    RunEdidPlan(&p, &regs);
    Check(regs.PollDone == 0u && regs.PollMs == 20u && regs.BytesWritten == HRX_EDID_SIZE &&
          regs.Dma11WriteCount == 2u,
          "no lock event: the wait gives up after 20 ms and the rest of the sequence still runs");
    // 去掉第 5 项（清锁定位）时，上电后留下的 bit26 会让等待立即"成功"：清这一位不可省。
    memset(&noClear, 0, sizeof(noClear));
    for (i = 0u; i < p.Count; i++) {
      if (p.Op[i].Kind != HRX_EDID_OP_CLEAR) {
        noClear.Op[n++] = p.Op[i];
      }
    }
    noClear.Count = n;
    memset(&regs, 0, sizeof(regs));
    regs.Mu0Status = 0xC40000C3u;
    regs.NoLock = 1u;
    regs.DmaConfig11 = 0x60010050u;
    RunEdidPlan(&noClear, &regs);
    Check(n == 9u && regs.PollDone == 1u && regs.PollMs == 0u,
          "without the clear step the stale reset-time lock bit (board 0xC40000C3) fakes a lock: the clear is needed");
  }

  // ---- 校验纯函数：四种情况 ----
  // (1) 开发板实测：第一遍从第 1 字节起、第二遍从第 0 字节起，判一致。
  //     第 0 档第一遍相等 107、第 1 档 97，前 8 字节 FF FF FF FF FF FF 00 49。
  RunVerify(ed0, 1u, 0u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 1u && r.BadOffset == HRX_EDID_VERIFY_BAD_NONE,
        "pass 1 from byte 1, pass 2 from byte 0: judged consistent (pass 2 decides)");
  Check(r.Pass[0].Equal == 107u && memcmp(r.Pass[0].Head, kBoardShifted, 8) == 0,
        "board-measured pass 1: 107 equal, first 8 are FF FF FF FF FF FF 00 49");
  Check(r.Pass[1].Equal == HRX_EDID_SIZE && memcmp(r.Pass[1].Head, ed0, 8) == 0,
        "pass 2: 256 equal, first 8 are the stored EDID header");
  Check(ctx.WaitCount == 2u && ctx.WaitMs[0] == HRX_EDID_SETTLE_MS &&
        ctx.WaitMs[1] == HRX_EDID_SETTLE_MS && HRX_EDID_SETTLE_MS == 10u,
        "wait callback called twice in order, 10 ms each");

  // 第 1 档同样判一致，第一遍相等 97（开发板实测）。
  RunVerify(ed1, 1u, 0u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 1u && r.Pass[0].Equal == 97u,
        "profile 1: pass 1 from byte 1 gives 97 equal (board-measured), still judged consistent");

  // (2) 两遍都从第 0 字节起：判一致，第一遍相等 256。
  RunVerify(ed0, 0u, 0u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 1u && r.Pass[0].Equal == HRX_EDID_SIZE && r.Pass[1].Equal == HRX_EDID_SIZE,
        "both passes from byte 0: judged consistent, pass 1 has 256 equal");

  // (3) 两遍都从第 1 字节起：判不一致，首个不同偏移 0，wrote 0x00 read 0xFF。
  RunVerify(ed0, 1u, 1u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 0u && r.BadOffset == 0u && r.Wrote == 0x00u && r.Read == 0xFFu,
        "both passes from byte 1: judged inconsistent, first diff at byte 0 (wrote 0x00 read 0xFF)");

  // (4) 存储里有一字节确实写错：判不一致，偏移与两个值都对。校验不能只会放行。
  bad = 40u;
  RunVerify(ed0, 0u, 0u, bad, (uint32_t)(ed0[bad] ^ 0xFFu), &ctx, &r);
  Check(r.Match == 0u && r.BadOffset == bad && r.Wrote == ed0[bad] &&
        r.Read == (uint8_t)(ed0[bad] ^ 0xFFu),
        "one byte really wrong in storage: judged inconsistent, offset 40 and both values correct");
  Check(r.Distinct > 1u, "one wrong byte: pass 2 still reads many distinct values (%u)", r.Distinct);

  // (5) 开发板实测（第 31 包，HPD 已置、信号源读过之后的 hrxdiag edid read）：每次读都是 0x71。
  //     同样的读数若出现在写入后的校验里：判不一致，首个不同在字节 0（wrote 0x00 read 0x71），
  //     第二遍只有 1 个取值——与"读起点错开"（多个取值）分开。
  {
    static const HRX_EDID_VERIFY_CALLBACKS cb = { VerifyWait, VerifyRead };

    memset(ctx.Storage, 0x71, sizeof(ctx.Storage));
    ctx.Origin[0] = 0u;
    ctx.Origin[1] = 0u;
    ctx.ReadCount = 0u;
    ctx.WaitCount = 0u;
    HrxVerifyEdidWrite(ed0, &cb, &ctx, &r);
    Check(r.Match == 0u && r.BadOffset == 0u && r.Wrote == 0x00u && r.Read == 0x71u &&
          r.Pass[1].Equal == 3u && r.Distinct == 1u,
          "board readback of 256 x 0x71: inconsistent at byte 0 (wrote 0x00 read 0x71), 3 equal, 1 distinct value");
  }
  // 两遍从第 0 字节起判一致时，第二遍的不同取值个数就是这份 EDID 自身的取值个数（大于 1）。
  RunVerify(ed0, 0u, 0u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 1u && r.Distinct > 1u, "consistent readback: pass 2 has %u distinct values", r.Distinct);
}

// =====================================================================================================================
// 读出与期望字节的比较（HRX-CAP-CTRL-EDID 的"存储核对与线电平"，hrx_calc.h 的 HrxEdidCompare）：
// 相等的个数、第一个不同的偏移与两个值、读出的不同取值个数。真实输入：开发板实测的三种读回——
// 第 31 包 HPD 已置、信号源读过之后的 256 × 0x71，0.0.1105.158 掩码写成位号时的 256 × 0x00，
// 写完紧接着那一遍的错开一个字节（相等 107）；另加一致、存着另一档、末字节写错与 0 个字节三种。
// =====================================================================================================================
static void
TestEdidCompare (void)
{
  uint8_t          ed0[HRX_EDID_SIZE];
  uint8_t          ed1[HRX_EDID_SIZE];
  uint8_t          got[HRX_EDID_SIZE];
  HRX_EDID_COMPARE c;
  uint32_t         i;
  uint32_t         n71 = 0u;
  uint32_t         zeros = 0u;
  uint32_t         naive = 0u;
  uint32_t         v;

  Section("edid compare");
  Check(HrxBuildEdid(0u, ed0) == 0 && HrxBuildEdid(1u, ed1) == 0, "both profiles build");
  for (i = 0u; i < HRX_EDID_SIZE; i++) {
    n71 += (ed0[i] == 0x71u) ? 1u : 0u;
    zeros += (ed0[i] == 0x00u) ? 1u : 0u;
  }
  // 不同取值个数的对照值用另一种算法（逐个取值找一遍），不复用被测函数的位图。
  for (v = 0u; v < 256u; v++) {
    for (i = 0u; i < HRX_EDID_SIZE; i++) {
      if (ed0[i] == v) {
        naive++;
        break;
      }
    }
  }

  // 开发板实测：第 31 包 HPD 已置、信号源读过两轮之后，hrxdiag edid read 读回 256 字节全是 0x71。
  memset(got, 0x71, sizeof(got));
  c = HrxEdidCompare(ed0, got, HRX_EDID_SIZE);
  Check(n71 == 3u && ed0[58] == 0x71u && ed0[131] == 0x71u && ed0[171] == 0x71u,
        "profile 0 holds 0x71 at 58 (DTD 1 byte 4), 131 (CTA byte 3) and 171 (native DTD byte 4) only");
  Check(c.Equal == 3u && c.BadOffset == 0u && c.Want == 0x00u && c.Got == 0x71u && c.Distinct == 1u,
        "board readback 256 x 0x71 vs profile 0: 3 equal, first at byte 0 (want 0x00 read 0x71), 1 distinct value");

  // 开发板实测：0.0.1105.158 读回全 0，日志 readback mismatch at byte 1: wrote 0xFF read 0x00。
  memset(got, 0x00, sizeof(got));
  c = HrxEdidCompare(ed0, got, HRX_EDID_SIZE);
  Check(c.BadOffset == 1u && c.Want == 0xFFu && c.Got == 0x00u && c.Distinct == 1u && c.Equal == zeros,
        "board readback 256 x 0x00: first at byte 1 (want 0xFF read 0x00), %u equal (the zero bytes), 1 distinct",
        c.Equal);

  // 开发板实测：写完紧接着的那一遍从第 1 字节起读，末尾越界取 0x00：相等 107，首个不同在字节 0。
  for (i = 0u; i < HRX_EDID_SIZE; i++) {
    got[i] = (i + 1u < HRX_EDID_SIZE) ? ed0[i + 1u] : (uint8_t)HRX_TEST_EDID_PAST_END;
  }
  c = HrxEdidCompare(ed0, got, HRX_EDID_SIZE);
  Check(c.Equal == 107u && c.BadOffset == 0u && c.Want == 0x00u && c.Got == 0xFFu && c.Distinct > 1u,
        "board pass shifted by one byte: 107 equal, first at byte 0 (want 0x00 read 0xFF), %u distinct values",
        c.Distinct);

  // 一致：256 相等，没有不同的偏移，不同取值个数与对照算法相同。
  c = HrxEdidCompare(ed0, ed0, HRX_EDID_SIZE);
  Check(c.Equal == HRX_EDID_SIZE && c.BadOffset == HRX_EDID_VERIFY_BAD_NONE && c.Want == 0u && c.Got == 0u &&
        c.Distinct == naive && naive > 1u,
        "identical: 256 equal, no offset, %u distinct values (reference count %u)", c.Distinct, naive);

  // 存储里是另一档：两档第一个不同的字节是范围限制的行频上限（第 116 字节，68 与 136 kHz）。
  c = HrxEdidCompare(ed0, ed1, HRX_EDID_SIZE);
  Check(c.BadOffset == 116u && c.Want == 68u && c.Got == 136u && c.Distinct > 1u,
        "profile 1 stored, profile 0 expected: first at byte 116 (want 68 read 136 kHz)");

  // 末字节写错：255 相等，偏移 255。
  memcpy(got, ed0, sizeof(got));
  got[255] = (uint8_t)(ed0[255] ^ 0x01u);
  c = HrxEdidCompare(ed0, got, HRX_EDID_SIZE);
  Check(c.Equal == 255u && c.BadOffset == 255u && c.Want == ed0[255] && c.Got == got[255],
        "last byte wrong: 255 equal, first at byte 255");

  // 0 个字节：什么都不比，计数全 0。
  c = HrxEdidCompare(ed0, got, 0u);
  Check(c.Equal == 0u && c.BadOffset == HRX_EDID_VERIFY_BAD_NONE && c.Distinct == 0u,
        "count 0: nothing compared, no offset, 0 distinct values");

  // 存储核对的两个时刻：撤销之后 10 ms 与 1000 ms，后者晚于本板显示驱动关掉输出的约 120 ms。
  Check(HRX_EDID_CHECK_REVOKE_EARLY_MS == 10u && HRX_EDID_CHECK_REVOKE_LATE_MS == 1000u &&
        HRX_EDID_CHECK_REVOKE_LATE_MS > HRX_EDID_CHECK_REVOKE_EARLY_MS + 120u,
        "store checks 10 ms and 1000 ms after the revoke (the late one after the source turns its output off)");
}

// =====================================================================================================================
// DDC 两根线与 HPD 脚的电平采样（hrx_calc.h 的 HrxGpio3Readable 与 HrxDdcBusCount）：GPIO3 的基址与
// EXT_PORT 偏移、三个脚的位、PCLK_GPIO3 的门控位。门控判定的真实输入是开发板实测的快照读数
// CLKGATE_CON(17) = 0x00000000（全开）；EXT_PORT 在开发板上还没有读过，采样计数用设想值：全高、全低、
// 只有 SDA 低、只有相邻脚低、隔一次低一次与 0 次采样。
// =====================================================================================================================
static void
TestDdcLines (void)
{
  uint32_t    s[HRX_DDC_BUS_SAMPLES];
  HRX_DDC_BUS b;
  uint32_t    i;

  Section("ddc lines");
  Check(HRX_GPIO3_PHYS == 0xFEC40000ull && HRX_GPIO3_MAP_LEN == 0x1000u &&
        HRX_GPIO_EXT_PORT_OFF == 0x070u && HRX_GPIO_EXT_PORT_OFF == HrxSnapRegs[HRX_SNAP_GPIO2_070].Offset,
        "GPIO3 at 0xFEC40000 (one page mapped), EXT_PORT at +0x70 like GPIO2");
  Check(HRX_GPIO3_SCL_BIT == 3u * 8u + 2u && HRX_GPIO3_SDA_BIT == 3u * 8u + 3u && HRX_GPIO3_HPD_BIT == 3u * 8u + 4u,
        "GPIO3_D2 (SCL) = bit 26, D3 (SDA) = bit 27, D4 (HPD) = bit 28");
  Check(HRX_GATE_PCLK_GPIO3_BIT == 2u && HrxSnapRegs[HRX_SNAP_CLKGATE_17].Offset == 0x844u,
        "PCLK_GPIO3 gate is CLKGATE_CON(17) (0x844) bit2");
  // 开发板实测：快照的 CLKGATE_CON(17) = 0x00000000。
  Check(HrxGpio3Readable(0x00000000u) == 1, "board CLKGATE_CON(17) 0x00000000: GPIO3 readable");
  Check(HrxGpio3Readable(0x00000004u) == 0 && HrxGpio3Readable(0xFFFFFFFFu) == 0,
        "PCLK_GPIO3 gated (bit2 set): not readable");
  Check(HrxGpio3Readable(0x00000001u) == 1 && HrxGpio3Readable(0xFFFFFFFBu) == 1,
        "other gate bits (PCLK_GPIO2 and the rest) do not block GPIO3");
  Check(HRX_DDC_BUS_SAMPLES * HRX_DDC_BUS_STEP_US >= 400u,
        "one sampling spans %u us, longer than a 0.4 ms single-byte read", HRX_DDC_BUS_SAMPLES * HRX_DDC_BUS_STEP_US);

  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = 0xFFFFFFFFu;
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.Samples == 64u && b.SclLow == 0u && b.SdaLow == 0u && b.HpdLow == 0u && b.First == 0xFFFFFFFFu,
        "all high: 0 low on SCL, SDA and HPD");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = 0u;
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 64u && b.SdaLow == 64u && b.HpdLow == 64u, "all low: 64 of 64 low on each pin");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = ~(1u << HRX_GPIO3_SDA_BIT);
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 0u && b.SdaLow == 64u && b.HpdLow == 0u, "SDA held low alone: SDA 64, SCL 0, HPD 0");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = ~((1u << 25) | (1u << 29));
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 0u && b.SdaLow == 0u && b.HpdLow == 0u,
        "neighbour pins D1 (bit 25) and D5 (bit 29) low: no count leaks into SCL, SDA or HPD");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = ((i & 1u) != 0u) ? ~(1u << HRX_GPIO3_SCL_BIT) : 0xFFFFFFFFu;
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 32u && b.SdaLow == 0u && b.First == 0xFFFFFFFFu,
        "SCL low every other sample: 32 of 64 (traffic during the sampling)");
  b = HrxDdcBusCount(s, 0u);
  Check(b.Samples == 0u && b.SclLow == 0u && b.SdaLow == 0u && b.HpdLow == 0u && b.First == 0u &&
        !HrxDdcSdaHeldLow(&b),
        "0 samples: all counts 0 and SDA is not considered held low (no automatic reset)");
  // 开发板实测：撤销 HPD 后 SDA 仍低时首值 0x2750398F；下电再上电后为 0x2F70398F。
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) { s[i] = 0x2750398Fu; }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 0u && b.SdaLow == 64u && b.HpdLow == 64u && HrxDdcSdaHeldLow(&b),
        "board 64 x 0x2750398F: SCL high, SDA and HPD low; automatic reset is required");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) { s[i] = 0x2F70398Fu; }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 0u && b.SdaLow == 0u && b.HpdLow == 64u && !HrxDdcSdaHeldLow(&b),
        "board 64 x 0x2F70398F after power cycling: SDA is released; no reset is required");
}

// =====================================================================================================================
// HPD 的读改写（HRX-CAP-CTRL-HPD 的"HPD"）：SCDC_CONFIG 的 HPDLOW 按掩码改，其余位保留
// =====================================================================================================================
static void
TestHpdUpdateBits (void)
{
  // 开发板实测的 SCDC_CONFIG 读数：0x00001000，只有 bit12，bit1 HPDLOW 与 bit0 POWERPROVIDED
  // 都是 0（controller/platform.md 的上电读数表）。
  const uint32_t board = 0x00001000u;
  // 与 HrxHwCtrlUpdateBits 同一算式：v = (v & ~Mask) | (Value & Mask)。
  uint32_t revocationOld;  // 撤销 HPD，旧代码把位号 1 当掩码
  uint32_t revocationNew;  // 撤销 HPD，掩码 HRX_CTRL_HPDLOW_MASK
  uint32_t assertionNew;   // 置 HPD，掩码 HRX_CTRL_HPDLOW_MASK、值 0

  Section("hpd update bits");
  revocationOld = (board & ~HRX_CTRL_HPDLOW_BIT) | (HRX_CTRL_HPDLOW_BIT & HRX_CTRL_HPDLOW_BIT);
  revocationNew = (board & ~HRX_CTRL_HPDLOW_MASK) | (HRX_CTRL_HPDLOW_MASK & HRX_CTRL_HPDLOW_MASK);
  assertionNew = (board & ~HRX_CTRL_HPDLOW_MASK) | (0u & HRX_CTRL_HPDLOW_MASK);
  Check(revocationOld == 0x00001001u,
        "the old mask 1 (the bit number) sets bit0 POWERPROVIDED: 0x1000 -> 0x1001");
  Check(revocationNew == 0x00001002u && (revocationNew & 0x00000001u) == 0u &&
        (revocationNew & 0x00001000u) != 0u,
        "mask 2 sets HPDLOW only: 0x1000 -> 0x1002, POWERPROVIDED (bit0) and bit12 kept");
  Check(assertionNew == 0x00001000u,
        "mask 2 with value 0 clears HPDLOW and keeps bit12: 0x1000 -> 0x1000");
}

// =====================================================================================================================
// 置 HPD 之前的 POWERPROVIDED（HRX-CAP-CTRL-HPD 的"HPD"）：按 5V 去抖决定写 1 或 0，没能采样时
// 不写；写入按 HRX_CTRL_POWERPROVIDED_MASK 读改写 SCDC_CONFIG，不动 HPDLOW 与 bit12。
// 输入：开发板实测两组 10 次采样（接线插着全低、拔下全高）、7 次与 6 次低的边界、没能采样。
// =====================================================================================================================
static void
TestPowerProvided (void)
{
  // 开发板实测：信号源接上时 `hrxdiag 5v` 的 10 个采样全是 L，拔下时全是 H。
  static const uint32_t boardPlugged[HRX_FIVEV_SAMPLES] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
  static const uint32_t boardUnplugged[HRX_FIVEV_SAMPLES] = { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u };
  static const uint32_t low7[HRX_FIVEV_SAMPLES] = { 0u, 1u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 0u };
  static const uint32_t low6[HRX_FIVEV_SAMPLES] = { 0u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 0u };
  // 开发板实测的 SCDC_CONFIG：0x00001000（只有 bit12）；撤销 HPD 后 HPDLOW 为 1 的 0x00001002 由它算出。
  const uint32_t board = 0x00001000u;
  HRX_POWERPROVIDED_PLAN pp;

  Section("powerprovided");
  Check(HRX_CTRL_POWERPROVIDED_MASK == 0x1u && HRX_CTRL_HPDLOW_MASK == 0x2u,
        "SCDC_CONFIG: POWERPROVIDED is bit0 (mask 1), HPDLOW is bit1 (mask 2)");
  pp = HrxPowerProvidedPlan(1u, boardPlugged);
  Check(pp.Write == 1u && pp.Value == 1u && pp.Low == 10u,
        "board samples with the source plugged (10 x L): write POWERPROVIDED = 1, 10 low");
  Check(HrxCtrlUpdateValue(board, HRX_CTRL_POWERPROVIDED_MASK, pp.Value) == 0x00001001u &&
        HrxCtrlUpdateValue(0x00001002u, HRX_CTRL_POWERPROVIDED_MASK, pp.Value) == 0x00001003u,
        "board SCDC_CONFIG 0x1000 -> 0x1001; with HPDLOW set 0x1002 -> 0x1003 (HPDLOW and bit12 kept)");
  pp = HrxPowerProvidedPlan(1u, boardUnplugged);
  Check(pp.Write == 1u && pp.Value == 0u && pp.Low == 0u,
        "board samples with the source unplugged (10 x H): write POWERPROVIDED = 0");
  Check(HrxCtrlUpdateValue(0x00001003u, HRX_CTRL_POWERPROVIDED_MASK, pp.Value) == 0x00001002u,
        "clearing POWERPROVIDED keeps HPDLOW and bit12: 0x1003 -> 0x1002");
  pp = HrxPowerProvidedPlan(1u, low7);
  Check(pp.Write == 1u && pp.Value == 1u && pp.Low == 7u, "7 of 10 low: 5V present, POWERPROVIDED = 1");
  pp = HrxPowerProvidedPlan(1u, low6);
  Check(pp.Write == 1u && pp.Value == 0u && pp.Low == 6u, "6 of 10 low: no 5V, POWERPROVIDED = 0");
  pp = HrxPowerProvidedPlan(0u, boardPlugged);
  Check(pp.Write == 0u && pp.Value == 0u && pp.Low == 0u,
        "5V not sampled (Valid 0): POWERPROVIDED is not written, whatever the sample buffer holds");
}

// =====================================================================================================================
// DDC 两个脚的施密特输入与驱动强度的解码（上电成功后的核对日志用；HRX-CAP-CTRL-EDID）：
// 位置照 pinctrl-rockchip.c 的 RK3588 表，GPIO3_D2 是 0x078 的 [11:8] 与 0x23C 的 bit2，
// GPIO3_D3 是 [15:12] 与 bit3。输入取 0、全 1、只有相邻脚的位、逐字段不同的设想值，与开发板
// 实测的一组读数；另核对上电第 21 步（施密特输入打开）与它的恢复写值。
// =====================================================================================================================
static void
TestDdcPins (void)
{
  HRX_DDC_PINS d;

  Section("ddc pins");
  Check(HRX_DDC_PIN_DRV_OFF == 0x2078u && HRX_DDC_PIN_SMT_OFF == 0x223Cu,
        "bus_ioc offsets: VCCIO3_5_IOC 0x078 at +0x2078, 0x23C at +0x223C (inside the 0x3000 mapping)");
  Check(HRX_DDC_PIN_SMT_OFF + 4u <= 0x3000u, "the Schmitt register lies inside the bus_ioc window");
  d = HrxDecodeDdcPins(0u, 0u);
  Check(d.SclSchmitt == 0u && d.SdaSchmitt == 0u && d.SclDrive == 0u && d.SdaDrive == 0u,
        "all zero: Schmitt off, drive fields 0");
  d = HrxDecodeDdcPins(0xFFFFFFFFu, 0xFFFFFFFFu);
  Check(d.SclSchmitt == 1u && d.SdaSchmitt == 1u && d.SclDrive == 0xFu && d.SdaDrive == 0xFu,
        "all ones: Schmitt on, drive fields 0xF");
  d = HrxDecodeDdcPins(0xFFFF00FFu, 0xFFFFFFF3u);
  Check(d.SclSchmitt == 0u && d.SdaSchmitt == 0u && d.SclDrive == 0u && d.SdaDrive == 0u,
        "neighbour pins set (D0, D1, D4..D7) and D2/D3 clear: decoded as 0, no field leaks");
  d = HrxDecodeDdcPins(0x0000AB00u, 0x00000004u);
  Check(d.SclSchmitt == 1u && d.SdaSchmitt == 0u && d.SclDrive == 0xBu && d.SdaDrive == 0xAu,
        "SCL is D2 (bit2, [11:8] = 0xB), SDA is D3 (bit3, [15:12] = 0xA)");
  // 开发板实测（上电后、第 21 步加入之前）：0x078 = 0x00006666、0x23C = 0x00000000。
  d = HrxDecodeDdcPins(0x00006666u, 0x00000000u);
  Check(d.SclSchmitt == 0u && d.SdaSchmitt == 0u && d.SclDrive == 0x6u && d.SdaDrive == 0x6u,
        "board reading 0x00006666 / 0x00000000: Schmitt off on both pins, drive 0x6 on both");
  // 第 21 步的写值按写使能语义作用在开发板读数 0 上：两位置 1、其余位不动；解出两个脚都打开。
  {
    uint32_t we = HRX_DDC_SMT_ON_WRITE >> 16;
    uint32_t after = (0x00000000u & ~we) | (HRX_DDC_SMT_ON_WRITE & we);
    uint32_t back = (after & ~(HRX_DDC_SMT_OFF_WRITE >> 16)) | (HRX_DDC_SMT_OFF_WRITE & (HRX_DDC_SMT_OFF_WRITE >> 16));

    Check(HRX_DDC_SMT_MASK == 0xCu && we == 0xCu && after == 0x0000000Cu,
          "step 21 write 0x000C000C on the board reading 0 gives 0x0000000C (write-enable covers bits 2..3 only)");
    d = HrxDecodeDdcPins(0x00006666u, after);
    Check(d.SclSchmitt == 1u && d.SdaSchmitt == 1u, "after step 21 both DDC pins decode as Schmitt on");
    Check(((0xFFFFFFF3u & ~we) | (HRX_DDC_SMT_ON_WRITE & we)) == 0xFFFFFFFFu,
          "step 21 leaves the other GPIO3_D pins' Schmitt bits (D0, D1, D4..D7) as they were");
    Check(back == 0u, "the restore write 0x000C0000 clears both bits back to the board reading 0");
  }
}

// =====================================================================================================================
// 子模块与 PHY 的步骤表、执行器与 HPD 后的采样时刻表（HRX-CAP-CTRL-PHY / HPD）。
// =====================================================================================================================
typedef struct {
  uint32_t Ctrl[0x6000 / 4];
  uint32_t Sys[0x400 / 4];
  uint32_t CurrentStep;
  uint32_t TimeoutStep;
  uint32_t ReadbackStep;
  uint32_t AfterCount;
  uint32_t WaitMs;
  uint32_t WaitUs;
  uint32_t WriteCount;
  uint32_t WriteOff[8];
  uint32_t WriteValue[8];
  uint32_t FirstPhyCount;
  uint32_t FirstPhyOff[8];
  uint32_t FirstPhyValue[8];
  uint64_t Now100ns;
  uint32_t BeforeWaitCalls;
} HRX_TEST_PHY_MOCK;

static HRX_TEST_PHY_MOCK gPhy;

static uint32_t
TestPhyRead (void *Cookie, uint32_t Block, uint32_t Offset)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  if (Block == HRX_BLOCK_CONTROLLER) { return m->Ctrl[Offset / 4u]; }
  if (Block == HRX_BLOCK_SYS_GRF) { return m->Sys[Offset / 4u]; }
  return 0u;
}

static void
TestPhyWrite (void *Cookie, uint32_t Block, uint32_t Offset, uint32_t Value)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  if (m->WriteCount < 8u) {
    m->WriteOff[m->WriteCount] = Offset;
    m->WriteValue[m->WriteCount] = Value;
  }
  m->WriteCount++;
  if (Block == HRX_BLOCK_SYS_GRF) {
    uint32_t mask = Value >> 16;
    m->Sys[Offset / 4u] = (m->Sys[Offset / 4u] & ~mask) | (Value & mask);
    return;
  }
  if (Block != HRX_BLOCK_CONTROLLER) { return; }
  if (Offset >= 0x5000u && (Offset & 0xFu) == 0x8u) {
    m->Ctrl[(Offset - 8u) / 4u] = 0u;
    return;
  }
  m->Ctrl[Offset / 4u] = Value;
  if (Offset == HRX_CTRL_GLOBAL_TIMER_REF_BASE && m->TimeoutStep != 6u) {
    m->Ctrl[HRX_CTRL_MAINUNIT_0_INT_STATUS / 4u] |= HRX_CTRL_TIMER_BASE_LOCKED_MASK;
  }
  if (Offset == HRX_CTRL_PHYCREG_CONTROL && m->CurrentStep != m->TimeoutStep) {
    m->Ctrl[HRX_CTRL_MAINUNIT_2_INT_STATUS / 4u] |= HRX_CTRL_PHYCREG_WRITE_DONE;
  }
  if (m->CurrentStep == m->ReadbackStep && Offset == HRX_CTRL_HDCP2_CONFIG) {
    m->Ctrl[Offset / 4u] ^= 0x4u;
  }
}

static void
TestPhyWaitMs (void *Cookie, uint32_t Ms)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  m->WaitMs += Ms;
  m->Now100ns += (uint64_t)Ms * 10000u;
}

static void
TestPhyWaitUs (void *Cookie, uint32_t Us)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  m->WaitUs += Us;
  m->Now100ns += (uint64_t)Us * 10u;
}

static void
TestPhyBefore (void *Cookie, uint32_t Num)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  m->CurrentStep = Num;
  m->WriteCount = 0u;
  m->Now100ns += 10000u;  // 设想每步的 MMIO 与记录耗时 1 ms，核对汇总行使用实际总用时
}

static uint64_t
TestPhyNow100ns (void *Cookie)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  return m->Now100ns;
}

static void
TestPhyBeforeWait (void *Cookie)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  m->BeforeWaitCalls++;
}

static void
TestPhyAfter (void *Cookie, uint32_t Num, const HRX_PHY_OP *Op, const HRX_PHY_STEP_RESULT *Result)
{
  HRX_TEST_PHY_MOCK *m = (HRX_TEST_PHY_MOCK *)Cookie;
  uint32_t i;
  (void)Op;
  (void)Result;
  m->AfterCount++;
  if (Num == 22u) {
    m->FirstPhyCount = m->WriteCount;
    for (i = 0u; i < m->WriteCount && i < 8u; i++) {
      m->FirstPhyOff[i] = m->WriteOff[i];
      m->FirstPhyValue[i] = m->WriteValue[i];
    }
  }
}

static void
TestPhyRunMock (const HRX_PHY_PLAN *Plan, uint32_t TimeoutStep, uint32_t ReadbackStep,
                uint32_t ScdcRatio, HRX_PHY_RESULT *Result)
{
  static const HRX_PHY_CALLBACKS cb = {
    TestPhyRead, TestPhyWrite, TestPhyWaitMs, TestPhyWaitUs, TestPhyBefore, TestPhyAfter,
    TestPhyNow100ns, TestPhyBeforeWait
  };
  memset(&gPhy, 0, sizeof(gPhy));
  gPhy.TimeoutStep = TimeoutStep;
  gPhy.ReadbackStep = ReadbackStep;
  // 开发板实测输入：PHY_CONFIG、I2C 保持值、SCDC_CONFIG、MAINUNIT_0 状态与 SYS_GRF 基值。
  gPhy.Ctrl[HRX_CTRL_PHY_CONFIG / 4u] = 0x00000100u;
  gPhy.Ctrl[HRX_CTRL_I2C_SLAVE_CONFIG1 / 4u] = 0x00008015u;
  gPhy.Ctrl[HRX_CTRL_SCDC_CONFIG / 4u] = 0x00001000u;
  gPhy.Ctrl[HRX_CTRL_MAINUNIT_0_INT_STATUS / 4u] = 0xC40000C3u;
  gPhy.Ctrl[HRX_CTRL_HDCP2_CONFIG / 4u] = 0x00001002u;
  gPhy.Ctrl[HRX_CTRL_SCDC_REGBANK_STATUS1 / 4u] = ScdcRatio;
  gPhy.Sys[0x384u / 4u] = 0x1DFF2250u | ((TimeoutStep == 20u) ? 0u : HRX_SYS_GRF_SRAM_INIT_DONE);
  if (TimeoutStep == 38u) { gPhy.Ctrl[HRX_CTRL_PHY_STATUS / 4u] |= HRX_CTRL_PHY_STATUS_PDDQ_ACK; }
  if (TimeoutStep == 40u) { gPhy.Ctrl[HRX_CTRL_PHY_STATUS / 4u] |= HRX_CTRL_PHY_STATUS_DISABLE_ACK; }
  HrxRunPhyPlan(Plan, &cb, &gPhy, Result);
}

static void
TestPhyPlan (void)
{
  static const uint16_t masks[10] = {
    0x5014u, 0x5024u, 0x5034u, 0x5044u, 0x5054u, 0x5084u, 0x5094u, 0x50A4u, 0x50C4u, 0x5104u
  };
  static const uint16_t clears[12] = {
    0x5018u, 0x5028u, 0x5038u, 0x5048u, 0x5058u, 0x5088u,
    0x5098u, 0x50A8u, 0x50C8u, 0x50D8u, 0x50E8u, 0x5108u
  };
  static const uint16_t phyAddr[15] = {
    0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu,
    0x20E9u, 0x20EAu, 0x20EBu, 0x20FBu, 0x20FCu
  };
  static const uint16_t phyValue[15] = {
    2u, 3u, 2u, 2u, 3u, 2u, 0u, 1u, 0u, 0u, 0x52DAu, 0x43CDu, 0x35B3u, 0x2799u, 0x1B65u
  };
  HRX_PHY_PLAN p;
  HRX_PHY_PLAN first;
  HRX_PHY_RESULT r;
  const HRX_PHY_OP *o;
  uint32_t i;
  int same;

  Section("phy plan");
  HrxBuildPhyPlan(0, 428571429u, &p);
  HrxBuildPhyPlan(1, 0u, &first);
  Check(p.Count == HRX_PHY_REGULAR_STEPS && p.Count == 41u && p.FirstCount == 0u,
        "regular PHY plan has 41 steps and no one-time interrupt prefix");
  Check(first.Count == 63u && first.FirstCount == HRX_PHY_FIRST_STEPS && first.FirstCount == 22u,
        "first PHY plan adds 10 mask writes and 12 interrupt clears (63 total)");
  same = 1;
  for (i = 0u; i < 10u; i++) {
    if (first.Op[i].Kind != HRX_PHY_OP_WRITE || first.Op[i].Offset != masks[i] ||
        first.Op[i].Mask != 0xFFFFFFFFu || first.Op[i].Value != 0u) { same = 0; }
  }
  Check(same, "first steps 1..10: Linux order of interrupt mask registers, full-mask write zero");
  same = 1;
  for (i = 0u; i < 12u; i++) {
    if (first.Op[10u + i].Kind != HRX_PHY_OP_CLEAR || first.Op[10u + i].Offset != clears[i] ||
        first.Op[10u + i].Value != 0xFFFFFFFFu) { same = 0; }
  }
  Check(same, "first steps 11..22: Linux order of all 12 interrupt clear registers");
  same = 1;
  for (i = 0u; i < p.Count; i++) {
    const HRX_PHY_OP *a = &first.Op[22u + i];
    const HRX_PHY_OP *b = &p.Op[i];
    if (a->Kind != b->Kind || a->Block != b->Block || a->Offset != b->Offset ||
        a->Mask != b->Mask || a->Value != b->Value || a->WaitMs != b->WaitMs ||
        strcmp(a->Name, b->Name) != 0) { same = 0; }
  }
  Check(same, "the regular 41-step suffix is identical with and without the first-time prefix");

  o = &p.Op[0];
  Check(o->Kind == HRX_PHY_OP_UPDATE && o->Offset == 0x02F0u && o->Mask == 0x6u && o->Value == 0x2u,
        "step 1: HDCP2_CONFIG switch override enable=1 value=0");
  Check(p.Op[1].Offset == 0x0164u && p.Op[1].Mask == 0xFFFFu && p.Op[1].Value == 0x8015u &&
        p.Op[2].Offset == 0x05C0u && p.Op[2].Mask == 0xFFu && p.Op[2].Value == 1u,
        "steps 2..3: I2C SDA hold 0x80/0x15, then SCDC sink version 1");
  Check(p.Op[3].Kind == HRX_PHY_OP_CLEAR && p.Op[3].Offset == 0x5018u && p.Op[3].Value == 0xFFFFFFFFu &&
        p.Op[4].Kind == HRX_PHY_OP_WRITE_NR && p.Op[4].Offset == 0x0028u && p.Op[4].Value == 428571429u &&
        p.Op[5].Kind == HRX_PHY_OP_POLL && p.Op[5].Offset == 0x5010u && p.Op[5].WaitMs == 20u,
        "steps 4..6: clear MAINUNIT_0, write the reference base, poll TIMER_BASE_LOCKED for 20 ms");
  Check(p.Op[6].Offset == 0x0060u && p.Op[6].Mask == 0x7FFF0E00u && p.Op[6].Value == 0x00020200u &&
        p.Op[7].Offset == 0x0210u && p.Op[7].Mask == 3u && p.Op[7].Value == 1u,
        "steps 7..8: CMU margins 2/1 and descrambler selection 1");
  Check(p.Op[8].Offset == 0x0760u && p.Op[8].Mask == 0x0F007FFFu && p.Op[8].Value == 0x0B000010u &&
        p.Op[9].Offset == 0x0270u && p.Op[9].Mask == 0x103u && p.Op[9].Value == 0x103u &&
        p.Op[10].Offset == 0x0580u && p.Op[10].Mask == 1u && p.Op[10].Value == 1u,
        "steps 9..11: CED checks, mainline deframer filter, then POWERPROVIDED");
  Check(p.Op[11].Kind == HRX_PHY_OP_CLEAR && p.Op[11].Offset == 0x50C8u &&
        p.Op[12].Offset == 0x00C0u && p.Op[12].Mask == 0xE00u && p.Op[12].Value == 0u &&
        p.Op[13].Offset == 0x00C0u && p.Op[13].Mask == 0x8000u && p.Op[13].Value == 0x8000u,
        "steps 12..14: clear SCDC events, REFFREQ_SEL=0, RXDATA_WIDTH=1");
  Check(p.Op[14].Mask == 1u && p.Op[14].Value == 1u && p.Op[15].Kind == HRX_PHY_OP_DELAY_US &&
        p.Op[15].Value == 100u && p.Op[16].Mask == 1u && p.Op[16].Value == 0u &&
        p.Op[17].Kind == HRX_PHY_OP_DELAY_US && p.Op[17].Value == 100u,
        "steps 15..18: PHY_RESET 1, 100 us, 0, 100 us");
  Check(p.Op[18].Kind == HRX_PHY_OP_WRITE_NR && p.Op[18].Offset == 0x00E0u && p.Op[18].Value == 3u &&
        p.Op[19].Kind == HRX_PHY_OP_POLL && p.Op[19].Block == HRX_BLOCK_SYS_GRF &&
        p.Op[19].Offset == 0x384u && p.Op[19].Mask == 0x400u && p.Op[19].Value == 0x400u &&
        p.Op[19].WaitMs == 10u,
        "steps 19..20: select CR parallel interface, poll SRAM_INIT_DONE bit10 for 10 ms");
  Check(p.Op[20].Kind == HRX_PHY_OP_WRITE && p.Op[20].Block == HRX_BLOCK_SYS_GRF &&
        p.Op[20].Offset == 0x304u && p.Op[20].Value == 0x00020002u && p.Op[20].Mask == 2u,
        "step 21: SYS_GRF_SOC_CON1 bit1 with hiword write enable, readback checks bit1");
  same = 1;
  for (i = 0u; i < 15u; i++) {
    o = &p.Op[21u + i];
    if (o->Kind != HRX_PHY_OP_PHY_WRITE || o->Offset != phyAddr[i] || o->Value != phyValue[i] ||
        o->WaitMs != 20u) { same = 0; }
  }
  Check(same, "steps 22..36: all 15 PHY addresses, values and order match both Linux drivers");
  Check(p.Op[36].Offset == 0x00C0u && p.Op[36].Mask == 2u && p.Op[36].Value == 0u &&
        p.Op[37].Offset == 0x00C8u && p.Op[37].Mask == 1u && p.Op[37].Value == 0u && p.Op[37].WaitMs == 10u,
        "steps 37..38: clear PHY_PDDQ and wait up to 10 ms for PDDQ_ACK=0");
  Check(p.Op[38].Offset == 0x00C0u && p.Op[38].Mask == 0x100u && p.Op[38].Value == 0u &&
        p.Op[39].Offset == 0x00C8u && p.Op[39].Mask == 2u && p.Op[39].Value == 0u && p.Op[39].WaitMs == 50u,
        "steps 39..40: clear HDMI_DISABLE and wait up to 50 ms for HDMI_DISABLE_ACK=0");
  Check(p.Op[40].Kind == HRX_PHY_OP_TMDS_RATIO && p.Op[40].Offset == 0x00C0u && p.Op[40].Mask == 0x10000u,
        "step 41: apply SCDC_REGBANK_STATUS1 bit1 to PHY TMDS_CLOCK_RATIO");
  Check(first.Op[22u + 4].Value == 428571429u,
        "a zero reference frequency input falls back to the Linux constant 428571429 Hz");

  Section("phy run");
  TestPhyRunMock(&p, 0u, 0u, 0u, &r);
  Check(r.FailedNum == 0u && r.DoneSteps == 41u && gPhy.AfterCount == 41u,
        "all 41 steps execute successfully on simulated registers");
  Check(r.ElapsedMs == 41u && r.FinalPhyConfig == gPhy.Ctrl[HRX_CTRL_PHY_CONFIG / 4u] &&
        r.FinalSramStatus == gPhy.Sys[0x384u / 4u],
        "summary records 41 ms actual elapsed time and the final PHY_CONFIG / SYS_GRF values");
  same = 1;
  for (i = 0u; i < 41u; i++) { if (r.Step[i].Status != HRX_PHY_STEP_OK) { same = 0; } }
  Check(same, "every successful step reports HRX_PHY_STEP_OK");
  Check(gPhy.FirstPhyCount == 5u &&
        gPhy.FirstPhyOff[0] == 0x5038u && gPhy.FirstPhyValue[0] == 0xFFFFFFFFu &&
        gPhy.FirstPhyOff[1] == 0x00E4u && gPhy.FirstPhyValue[1] == 0x004Fu &&
        gPhy.FirstPhyOff[2] == 0x00E8u && gPhy.FirstPhyValue[2] == 2u &&
        gPhy.FirstPhyOff[3] == 0x00F0u && gPhy.FirstPhyValue[3] == 2u &&
        gPhy.FirstPhyOff[4] == 0x5038u && gPhy.FirstPhyValue[4] == 0xFFFFFFFFu,
        "one PHY write is clear, address, data, control, poll, clear (no interrupt mask write)");
  Check((gPhy.Ctrl[HRX_CTRL_PHY_CONFIG / 4u] & 0x00018103u) == 0x00008000u &&
        gPhy.Ctrl[HRX_CTRL_GLOBAL_TIMER_REF_BASE / 4u] == 428571429u,
        "final PHY_CONFIG: reset/PDDQ/HDMI_DISABLE clear, RXDATA_WIDTH set, ratio clear; timer base kept");
  Check((gPhy.Sys[0x304u / 4u] & 2u) == 2u && gPhy.WaitUs == 200u && gPhy.WaitMs == 0u,
        "GRF hiword write sets SRAM_EXT_LD_DONE; two 100-us delays; immediate polls do not sleep");
  TestPhyRunMock(&p, 0u, 0u, 2u, &r);
  Check((gPhy.Ctrl[HRX_CTRL_PHY_CONFIG / 4u] & 0x10000u) == 0x10000u && r.Step[40].Extra == 2u,
        "SCDC ratio=1 sets TMDS_CLOCK_RATIO and the step records the SCDC status");

  // 五种轮询超时都必须在原步停止：定时器、SRAM、第一次 PHY 写、PDDQ_ACK、HDMI_DISABLE_ACK。
  for (i = 0u; i < 5u; i++) {
    static const uint32_t step[5] = { 6u, 20u, 22u, 38u, 40u };
    static const uint32_t limit[5] = { 20u, 10u, 20u, 10u, 50u };
    TestPhyRunMock(&p, step[i], 0u, 0u, &r);
    Check(r.FailedNum == step[i] && r.DoneSteps == step[i] - 1u &&
          r.Step[step[i] - 1u].Status == HRX_PHY_STEP_TIMEOUT &&
          r.Step[step[i] - 1u].WaitMs == limit[i] && gPhy.AfterCount == step[i],
          "poll timeout at step %u stops after that step with limit %u ms", step[i], limit[i]);
    if (i == 0u) {
      Check(gPhy.BeforeWaitCalls == 20u && r.ElapsedMs == 26u,
            "20 one-ms polls each offer a scheduling point; elapsed is 6 attempted steps + 20 ms waiting");
    }
  }
  TestPhyRunMock(&p, 0u, 1u, 0u, &r);
  Check(r.FailedNum == 1u && r.DoneSteps == 0u && r.Step[0].Status == HRX_PHY_STEP_READBACK &&
        gPhy.AfterCount == 1u && r.FailedOffset == 0x02F0u && r.ElapsedMs == 1u,
        "a readback mismatch stops before later writes and the summary names step 1, offset and 1 ms elapsed");
}

static void
TestHpdDdcSchedule (void)
{
  static const uint32_t want[6] = { 50u, 150u, 300u, 600u, 1200u, 2500u };
  uint32_t i;

  Section("hpd ddc times");
  Check(HRX_HPD_DDC_SAMPLE_COUNT == 6u, "six DDC samples follow each successful HPD assertion");
  for (i = 0u; i < 6u; i++) {
    Check(HrxHpdDdcSampleMs[i] == want[i] &&
          HrxHpdDdcRemainingMs(want[i], 0u) == want[i] &&
          HrxHpdDdcRemainingMs(want[i], want[i] - 1u) == 1u &&
          HrxHpdDdcRemainingMs(want[i], want[i]) == 0u &&
          HrxHpdDdcRemainingMs(want[i], want[i] + 100u) == 0u,
          "sample %u is %u ms; wait remaining=target-elapsed, clamped to zero", i + 1u, want[i]);
  }
  Check(HrxHpdDdcSampleMs[0] < 100u && HrxHpdDdcSampleMs[1] > 100u,
        "50/150 ms samples bracket the board transmitter's EDID read starting about 100 ms after HPD");
  Check(!HrxHpdDdcSampleDue(0u, 49u) && HrxHpdDdcSampleDue(0u, 50u) &&
        !HrxHpdDdcSampleDue(HRX_HPD_DDC_SAMPLE_COUNT, 2500u) &&
        HrxHpdDdcElapsedMs(1000000u, 1520000u) == 52u,
        "50 ms is not due at 49 ms, is due at 50 ms, an out-of-range index is never due, actual can be 52 ms");
  {
    uint32_t next = 0u;
    while (HrxHpdDdcSampleDue(next, HrxHpdDdcElapsedMs(0u, 10640000u))) {
      next++;
    }
    Check(next == 4u && HrxHpdDdcElapsedMs(0u, 10640000u) == 1064u &&
          HrxHpdDdcRemainingMs(HrxHpdDdcSampleMs[next], 1064u) == 136u,
          "at actual 1064 ms, 50/150/300/600 ms are all immediately due; 1200 ms still waits 136 ms");
  }
}

// =====================================================================================================================
// 诊断结构的布局（HRX-CAP-AVS-PROP）：驱动与 hrxdiag 共用的结构，偏移逐项锁定
// =====================================================================================================================
static void
TestDiagLayout (void)
{
  Section("diag layout");
  Check(HRX_DIAG_STATE_VERSION == 6u,
        "STATE layout version is 6 (128 rejection slots move the fields after Reject)");
  Check(HRX_DIAG_LOG_VERSION == 1u && HRX_DIAG_POWER_VERSION == 1u && HRX_DIAG_PROBE_VERSION == 1u,
        "LOG / POWER / PROBE layout versions are 1");
  Check(HRX_DIAG_EDID_VERSION == 2u && HRX_DIAG_HPD_VERSION == 1u && HRX_DIAG_FIVEV_VERSION == 2u,
        "EDID is 2 (Variant appended), HPD is 1, FIVEV is 2 (Result appended)");
  Check(HRX_DIAG_PROP_STATE == 0u && HRX_DIAG_PROP_LOG == 1u && HRX_DIAG_PROP_POWER == 2u &&
        HRX_DIAG_PROP_PROBE == 3u, "property ids: STATE = 0, LOG = 1, POWER = 2, PROBE = 3");
  Check(HRX_DIAG_PROP_EDID == 4u && HRX_DIAG_PROP_HPD == 5u && HRX_DIAG_PROP_FIVEV == 6u &&
        HRX_DIAG_PROP_EDID_WRITE == 7u,
        "property ids: EDID = 4, HPD = 5, FIVEV = 6, EDID_WRITE = 7");
  Check(HRX_DIAG_PROP_SIGNAL == 8u && HRX_DIAG_SIGNAL_VERSION == 2u && HRX_DIAG_SIGNAL_V1_SIZE == 224u,
        "property id SIGNAL = 8 (9 is reserved for FRAME); signal layout v2 (v1 was 224 bytes)");
  Check(HRX_DIAG_PROP_DDC == 10u && HRX_DIAG_DDC_VERSION == 2u &&
        HRX_DIAG_PROP_PHY == 11u && HRX_DIAG_PHY_VERSION == 1u,
        "property ids DDC = 10 and PHY = 11 (8 and 9 reserved); DDC layout v2, PHY layout v1");
  Check(HRX_DIAG_PROP_DDC_RESET == 12u && HRX_DIAG_DDC_RESET_VERSION == 1u,
        "property id DDC_RESET = 12; reset result layout v1");
  Check(HRX_DIAG_PROP_AUDIO == 13u && HRX_DIAG_AUDIO_VERSION == 1u,
        "property id AUDIO = 13 (read only, no admin, no hardware access); audio layout v1");
  Check(HRX_DIAG_BLOCK_MAX == HRX_BLOCK_COUNT, "diag block table covers all %d mapped blocks", HRX_BLOCK_COUNT);
  Check(HRX_DIAG_REJECT_SLOTS == 128u,
        "128 rejection reason slots (the driver has more than 96 dedupe keys, so 96 slots could drop a reason;"
        " group 'diag reject keys' recounts them from the sources)");
  Check(HRX_DIAG_STATE_SIZE == 9200u && HRX_DIAG_STATE_HEAD_BYTES == 336u && HRX_DIAG_STATE_TAIL_BYTES == 160u,
        "HRX_DIAG_STATE_SIZE = 336 + 128 x 68 + 160 = 9200 bytes (size follows the slot count)");

  // HRX_DIAG_BLOCK：块名、物理基址、长度、已映射标志
  Check(offsetof(HRX_DIAG_BLOCK, Name) == 0 && offsetof(HRX_DIAG_BLOCK, PhysicalBase) == 16 &&
        offsetof(HRX_DIAG_BLOCK, Length) == 24 && offsetof(HRX_DIAG_BLOCK, Mapped) == 28 &&
        sizeof(HRX_DIAG_BLOCK) == 32,
        "HRX_DIAG_BLOCK: Name@0, PhysicalBase@16, Length@24, Mapped@28, 32 bytes");
  Check(HRX_DIAG_BLOCK_NAME_MAX == 12, "block name holds 'controller' plus NUL (12 bytes)");

  // HRX_DIAG_REJECT：原因文本与出现次数
  Check(offsetof(HRX_DIAG_REJECT, Reason) == 0 && offsetof(HRX_DIAG_REJECT, Count) == 64 &&
        sizeof(HRX_DIAG_REJECT) == 68,
        "HRX_DIAG_REJECT: Reason@0 (64 bytes), Count@64, 68 bytes");

  // HRX_DIAG_STATE：头两个字段是版本与大小，基址按 8 字节对齐，块表与原因表在固定偏移
  Check(offsetof(HRX_DIAG_STATE, Version) == 0 && offsetof(HRX_DIAG_STATE, Size) == 4,
        "HRX_DIAG_STATE: Version@0, Size@4 (size-and-version header)");
  Check(offsetof(HRX_DIAG_STATE, WindowBase) == 8, "WindowBase@8 (8-byte aligned)");
  Check(offsetof(HRX_DIAG_STATE, VerA) == 16 && offsetof(HRX_DIAG_STATE, VerD) == 28,
        "driver version VerA..VerD@16..28");
  Check(offsetof(HRX_DIAG_STATE, ResourceStatus) == 32 && offsetof(HRX_DIAG_STATE, WindowLength) == 36 &&
        offsetof(HRX_DIAG_STATE, DmaIndex) == 40 && offsetof(HRX_DIAG_STATE, FiveVIndex) == 44,
        "resource fields: status@32, length@36, dma@40, 5V@44");
  Check(offsetof(HRX_DIAG_STATE, DeviceStarted) == 48 && offsetof(HRX_DIAG_STATE, BlockCount) == 52 &&
        offsetof(HRX_DIAG_STATE, MappedCount) == 56 && offsetof(HRX_DIAG_STATE, SwitchesRead) == 60 &&
        offsetof(HRX_DIAG_STATE, HdmiRxEnable) == 64 && offsetof(HRX_DIAG_STATE, EdidProfile) == 68,
        "started/block counts@48..56, switches@60..68 (not read in this batch)");
  Check(offsetof(HRX_DIAG_STATE, RejectUsed) == 72 && offsetof(HRX_DIAG_STATE, RejectOverflow) == 76,
        "rejection bookkeeping@72..76");
  Check(offsetof(HRX_DIAG_STATE, Blocks) == 80 && offsetof(HRX_DIAG_STATE, Reject) == 336,
        "HRX_DIAG_STATE: Blocks@80 (8 x 32), Reject@336 (128 x 68)");

  // 快照与两项判定（版本 6：原因槽由 96 增到 128，Reject 之后的字段各后移 2176 字节）
  Check(offsetof(HRX_DIAG_STATE, CtrlState) == 9040 && offsetof(HRX_DIAG_STATE, SnapshotValid) == 9044 &&
        offsetof(HRX_DIAG_STATE, SnapshotReadMask) == 9048,
        "snapshot header: CtrlState@9040, SnapshotValid@9044, SnapshotReadMask@9048");
  Check(offsetof(HRX_DIAG_STATE, PowerCheckItem) == 9052 && offsetof(HRX_DIAG_STATE, PowerCheckReg) == 9056 &&
        offsetof(HRX_DIAG_STATE, PowerCheckBit) == 9060 && offsetof(HRX_DIAG_STATE, PowerCheckValue) == 9064,
        "power check result@9052..9064 (item, register, bit, value)");
  Check(offsetof(HRX_DIAG_STATE, AccessCheckItem) == 9068 && offsetof(HRX_DIAG_STATE, AccessCheckReg) == 9072 &&
        offsetof(HRX_DIAG_STATE, AccessCheckBit) == 9076 && offsetof(HRX_DIAG_STATE, AccessCheckValue) == 9080,
        "access check result@9068..9080");
  Check(offsetof(HRX_DIAG_STATE, Snapshot) == 9084 && sizeof(HRX_DIAG_STATE) == 9200 &&
        sizeof(HRX_DIAG_STATE) == HRX_DIAG_STATE_SIZE,
        "Snapshot[29]@9084, 9200 bytes total (= HRX_DIAG_STATE_SIZE)");
  Check(offsetof(HRX_DIAG_STATE, Reject) == HRX_DIAG_STATE_HEAD_BYTES &&
        sizeof(HRX_DIAG_STATE) - offsetof(HRX_DIAG_STATE, CtrlState) == HRX_DIAG_STATE_TAIL_BYTES,
        "the fixed head (336) and tail (160) around the rejection table match the structure");

  // HRX_DIAG_SIGNAL：头字段、信号描述、原始读数与锁定条件判定的偏移（SIGNAL 的出参）
  Check(offsetof(HRX_DIAG_SIGNAL, Version) == 0 && offsetof(HRX_DIAG_SIGNAL, Size) == 4 &&
        offsetof(HRX_DIAG_SIGNAL, Result) == 8 && offsetof(HRX_DIAG_SIGNAL, Managed) == 12 &&
        offsetof(HRX_DIAG_SIGNAL, Fresh) == 16 && offsetof(HRX_DIAG_SIGNAL, State) == 20 &&
        offsetof(HRX_DIAG_SIGNAL, FailCount) == 24 && offsetof(HRX_DIAG_SIGNAL, LastReason) == 28 &&
        offsetof(HRX_DIAG_SIGNAL, StateMs) == 32,
        "HRX_DIAG_SIGNAL: Version@0, Size@4, Result@8, Managed@12, Fresh@16, state@20, counts@24..32");
  Check(offsetof(HRX_DIAG_SIGNAL, Signal) == 40 && offsetof(HRX_DIAG_SIGNAL, Raw) == 160 &&
        offsetof(HRX_DIAG_SIGNAL, Lock) == 280 && sizeof(HRX_SIGNAL) == 120 && sizeof(HRX_SIGNAL_RAW) == 120 &&
        sizeof(HRX_SIGNAL_RAW) == HRX_SIGNAL_RAW_WORDS * 4u,
        "HRX_DIAG_SIGNAL: Signal@40 (120), Raw@160 (120 = 30 registers), Lock@280 (16)");
  Check(offsetof(HRX_DIAG_SIGNAL, Source) == 296 && sizeof(HRX_SIGNAL_SOURCE) == 124 &&
        offsetof(HRX_DIAG_SIGNAL, Xchk) == 420 && sizeof(HRX_SIG_XCHK) == 104 &&
        offsetof(HRX_DIAG_SIGNAL, Unsupported) == 524 && offsetof(HRX_DIAG_SIGNAL, TmdsZeroMs) == 528 &&
        sizeof(HRX_DIAG_SIGNAL) == 536,
        "HRX_DIAG_SIGNAL: Source@296 (124), Xchk@420 (104), Unsupported@524, TmdsZeroMs@528, 536 bytes total");
  // 原始读数的字段次序：前 14 个沿用版本 1（工具按版本 1 的次序读旧驱动），其后 16 个依次追加。
  Check(offsetof(HRX_SIGNAL_RAW, ScdcRegbankStatus1) == 52 && offsetof(HRX_SIGNAL_RAW, AviPb11_8) == 56 &&
        offsetof(HRX_SIGNAL_RAW, AviPb27_24) == 72 && offsetof(HRX_SIGNAL_RAW, AudPh2_1) == 76 &&
        offsetof(HRX_SIGNAL_RAW, DrmPh2_1) == 88 && offsetof(HRX_SIGNAL_RAW, Hdcp14Status) == 96 &&
        offsetof(HRX_SIGNAL_RAW, HdcpIntStatus) == 104 && offsetof(HRX_SIGNAL_RAW, DescrandStatus) == 116,
        "HRX_SIGNAL_RAW: the first 14 words keep the v1 order, AVI PB8..PB27, audio, DRM, HDCP, CED, descrambler follow");
  Check(offsetof(HRX_SIGNAL, Generation) == 108 && offsetof(HRX_SIGNAL, Eotf) == 112 &&
        offsetof(HRX_SIGNAL, AviVersion) == 116,
        "HRX_SIGNAL: the v1 fields keep their offsets, Eotf@112 and AviVersion@116 follow");

  // HRX_DIAG_FRAME：头字段、模式、缓冲池布局、导出帧、文件路径、计数、分段耗时直方图与寄存器读回的偏移
  // （FRAME 的出参；hrxdiag 的 $frOff 与本组用同一套偏移）
  Check(HRX_DIAG_PROP_FRAME == 9u && HRX_DIAG_FRAME_VERSION == 3u,
        "property id FRAME = 9 (the number reserved between SIGNAL and DDC); frame layout v3");
  Check(offsetof(HRX_DIAG_FRAME, Version) == 0 && offsetof(HRX_DIAG_FRAME, Size) == 4 &&
        offsetof(HRX_DIAG_FRAME, Result) == 8 && offsetof(HRX_DIAG_FRAME, Mode) == 12 &&
        offsetof(HRX_DIAG_FRAME, Width) == 16 && offsetof(HRX_DIAG_FRAME, Height) == 20 &&
        offsetof(HRX_DIAG_FRAME, StoreFormat) == 24 && offsetof(HRX_DIAG_FRAME, YStride) == 28 &&
        offsetof(HRX_DIAG_FRAME, UvOffset) == 32 && offsetof(HRX_DIAG_FRAME, UvStride) == 36 &&
        offsetof(HRX_DIAG_FRAME, UvRows) == 40 && offsetof(HRX_DIAG_FRAME, BufferBytes) == 44 &&
        offsetof(HRX_DIAG_FRAME, Blocks) == 48,
        "HRX_DIAG_FRAME: Version@0, Size@4, Result@8, Mode@12, pool layout@16..48");
  Check(offsetof(HRX_DIAG_FRAME, FrameSequence) == 56 && offsetof(HRX_DIAG_FRAME, FrameIsrTime) == 64 &&
        offsetof(HRX_DIAG_FRAME, FilePath) == 72 && HRX_DIAG_FRAME_PATH_WCHARS == 128u,
        "HRX_DIAG_FRAME: FrameSequence@56, FrameIsrTime@64 (bytes 52..55 are alignment padding),"
        " FilePath@72 (128 16-bit units)");
  Check(offsetof(HRX_DIAG_FRAME, LineFlagCount) == 328 && offsetof(HRX_DIAG_FRAME, DmaIdleCount) == 336 &&
        offsetof(HRX_DIAG_FRAME, Dropped) == 344 && offsetof(HRX_DIAG_FRAME, Overwrite) == 352 &&
        offsetof(HRX_DIAG_FRAME, FifoOverflow) == 360 && offsetof(HRX_DIAG_FRAME, FifoUnderflow) == 368 &&
        offsetof(HRX_DIAG_FRAME, BusError) == 376 && offsetof(HRX_DIAG_FRAME, LockLost) == 384 &&
        offsetof(HRX_DIAG_FRAME, CompletedFrames) == 392,
        "HRX_DIAG_FRAME: event counts@328/336, the seven ring counters@344..392");
  Check(offsetof(HRX_DIAG_FRAME, ConvAvgUs) == 400 && offsetof(HRX_DIAG_FRAME, ConvMaxUs) == 404 &&
        offsetof(HRX_DIAG_FRAME, DmaConfig1) == 408 && offsetof(HRX_DIAG_FRAME, DmaConfig4) == 412 &&
        offsetof(HRX_DIAG_FRAME, DmaConfig6) == 416 && offsetof(HRX_DIAG_FRAME, DmaConfig7) == 420 &&
        offsetof(HRX_DIAG_FRAME, DmaStatus1) == 424 && offsetof(HRX_DIAG_FRAME, DmaStatus10) == 428 &&
        offsetof(HRX_DIAG_FRAME, CacheAvgUs) == 432 && offsetof(HRX_DIAG_FRAME, CacheMaxUs) == 436 &&
        offsetof(HRX_DIAG_FRAME, WaitAvgUs) == 440 && offsetof(HRX_DIAG_FRAME, WaitMaxUs) == 444 &&
        offsetof(HRX_DIAG_FRAME, SchedAvgUs) == 448 && offsetof(HRX_DIAG_FRAME, SchedMaxUs) == 452 &&
        offsetof(HRX_DIAG_FRAME, StageSamples) == 456 &&
        offsetof(HRX_DIAG_FRAME, ConvHist) == 460 && offsetof(HRX_DIAG_FRAME, CacheHist) == 480 &&
        offsetof(HRX_DIAG_FRAME, WaitHist) == 500 && sizeof(HRX_DIAG_FRAME) == 616 &&
        offsetof(HRX_DIAG_FRAME, PoisonBytes) == 520 && offsetof(HRX_DIAG_FRAME, PoisonRowsChecked) == 524 &&
        offsetof(HRX_DIAG_FRAME, PoisonY0) == 528 && offsetof(HRX_DIAG_FRAME, PoisonYMid) == 532 &&
        offsetof(HRX_DIAG_FRAME, PoisonYLast) == 536 && offsetof(HRX_DIAG_FRAME, PoisonU0) == 540 &&
        offsetof(HRX_DIAG_FRAME, PoisonUMid) == 544 && offsetof(HRX_DIAG_FRAME, PoisonULast) == 548 &&
        offsetof(HRX_DIAG_FRAME, CoveragePermille) == 552 && offsetof(HRX_DIAG_FRAME, RowDiffPermille) == 556 &&
        offsetof(HRX_DIAG_FRAME, RowOffset) == 560 && offsetof(HRX_DIAG_FRAME, RangeOutPermille) == 564 &&
        offsetof(HRX_DIAG_FRAME, GridHash) == 568 && offsetof(HRX_DIAG_FRAME, CompareMoving) == 572 &&
        offsetof(HRX_DIAG_FRAME, CompareDiffPermille) == 576 && offsetof(HRX_DIAG_FRAME, CompareFiles) == 580 &&
        offsetof(HRX_DIAG_FRAME, NextSequence) == 584 && offsetof(HRX_DIAG_FRAME, NextIsrTime) == 592 &&
        offsetof(HRX_DIAG_FRAME, CompareBytes) == 600 && offsetof(HRX_DIAG_FRAME, ChromaStandard) == 604 &&
        offsetof(HRX_DIAG_FRAME, QuantRange) == 608 && offsetof(HRX_DIAG_FRAME, Reserved) == 612,
        "HRX_DIAG_FRAME: conversion@400..404, regs@408..428, stage timings & 5-bin histograms@432..519,"
        " picture readings@520..612, 616 bytes total");
  // HRX_DIAG_AUDIO：音频的最近一次读数（头字段之后逐字段；hrxdiag 按同一组偏移解码）
  Check(offsetof(HRX_DIAG_AUDIO, Version) == 0 && offsetof(HRX_DIAG_AUDIO, Size) == 4 &&
        offsetof(HRX_DIAG_AUDIO, Result) == 8 && offsetof(HRX_DIAG_AUDIO, Valid) == 12 &&
        offsetof(HRX_DIAG_AUDIO, SampleRate) == 16 && offsetof(HRX_DIAG_AUDIO, AcrN) == 20 &&
        offsetof(HRX_DIAG_AUDIO, AcrCts) == 24 && offsetof(HRX_DIAG_AUDIO, TmdsHz) == 28 &&
        offsetof(HRX_DIAG_AUDIO, AupllHz) == 32,
        "HRX_DIAG_AUDIO: header@0..8, Valid@12, SampleRate@16, ACR@20..24, TMDS@28, AUPLL@32");
  Check(offsetof(HRX_DIAG_AUDIO, Clksel138Write) == 36 && offsetof(HRX_DIAG_AUDIO, Clksel138Read) == 40 &&
        offsetof(HRX_DIAG_AUDIO, Clksel139Write) == 44 && offsetof(HRX_DIAG_AUDIO, Clksel139Read) == 48 &&
        offsetof(HRX_DIAG_AUDIO, Clksel140Write) == 52 && offsetof(HRX_DIAG_AUDIO, Clksel140Read) == 56 &&
        offsetof(HRX_DIAG_AUDIO, Clkgate61Write) == 60 && offsetof(HRX_DIAG_AUDIO, Clkgate61Read) == 64,
        "HRX_DIAG_AUDIO: the four clock registers' write/read pairs@36..64");
  Check(offsetof(HRX_DIAG_AUDIO, FifoLevel) == 68 && offsetof(HRX_DIAG_AUDIO, OvfCount) == 72 &&
        offsetof(HRX_DIAG_AUDIO, UnfCount) == 76 && offsetof(HRX_DIAG_AUDIO, ResetCount) == 80 &&
        offsetof(HRX_DIAG_AUDIO, Ppm) == 84 && offsetof(HRX_DIAG_AUDIO, TuneAgeMs) == 88 &&
        offsetof(HRX_DIAG_AUDIO, AudioGeneration) == 92 && sizeof(HRX_DIAG_AUDIO) == 96,
        "HRX_DIAG_AUDIO: FifoLevel@68, counts@72..80, Ppm@84, TuneAgeMs@88, AudioGeneration@92, 96 bytes");

  // HRX_DIAG_LOG：头两个字段是版本与大小，之后是下一位置、行数与未落盘被覆盖的字节数
  Check(offsetof(HRX_DIAG_LOG, Version) == 0 && offsetof(HRX_DIAG_LOG, Size) == 4 &&
        offsetof(HRX_DIAG_LOG, NextPos) == 8 && offsetof(HRX_DIAG_LOG, Lines) == 16 &&
        offsetof(HRX_DIAG_LOG, Dropped) == 20 && sizeof(HRX_DIAG_LOG) == 24,
        "HRX_DIAG_LOG: Version@0, Size@4, NextPos@8, Lines@16, Dropped@20, 24 bytes");

  // HRX_DIAG_POWER：头两个字段是版本与大小，之后是结果与失败步（无失败时后四个字段为 0）
  Check(offsetof(HRX_DIAG_POWER, Version) == 0 && offsetof(HRX_DIAG_POWER, Size) == 4 &&
        offsetof(HRX_DIAG_POWER, Result) == 8 && offsetof(HRX_DIAG_POWER, FailedNum) == 12 &&
        offsetof(HRX_DIAG_POWER, FailedOffset) == 16 && offsetof(HRX_DIAG_POWER, Expected) == 20 &&
        offsetof(HRX_DIAG_POWER, Read) == 24 && sizeof(HRX_DIAG_POWER) == 28,
        "HRX_DIAG_POWER: Version@0, Size@4, Result@8, failed step@12..24, 28 bytes");

  // HRX_DIAG_PROBE_SNAP：与驱动侧 HRX_SNAPSHOT 同布局，PROBE 出参按整体拷贝填入
  Check(offsetof(HRX_DIAG_PROBE_SNAP, Valid) == 0 && offsetof(HRX_DIAG_PROBE_SNAP, ReadMask) == 4 &&
        offsetof(HRX_DIAG_PROBE_SNAP, Value) == 8 && sizeof(HRX_DIAG_PROBE_SNAP) == 124,
        "HRX_DIAG_PROBE_SNAP: Valid@0, ReadMask@4, Value[29]@8, 124 bytes (same layout as HRX_SNAPSHOT)");

  // HRX_DIAG_PROBE：头两个字段是版本与大小，之后是结果、三次快照与 11 个探测读数
  Check(offsetof(HRX_DIAG_PROBE, Version) == 0 && offsetof(HRX_DIAG_PROBE, Size) == 4 &&
        offsetof(HRX_DIAG_PROBE, Result) == 8 && offsetof(HRX_DIAG_PROBE, Snap) == 12 &&
        offsetof(HRX_DIAG_PROBE, Probe) == 12 + 3 * 124 && sizeof(HRX_DIAG_PROBE) == 428,
        "HRX_DIAG_PROBE: Version@0, Size@4, Result@8, Snap[3]@12 (124 each), Probe[11]@384, 428 bytes");

  // 只读探测的 11 个偏移（controller/platform.md 的"只读探测的 11 个偏移"表，顺序一致）：
  // 主线驱动探测阶段最先读的接收控制器寄存器；表进 hrx_diag.h，驱动按它读（hrx_hw.c）。
  Check(HRX_PROBE_COUNT == 11, "probe table has 11 offsets");
  Check(HrxProbeOffsets[0] == 0x00C0u, "probe  1: PHY_CONFIG at 0x00C0");
  Check(HrxProbeOffsets[1] == 0x5030u, "probe  2: MAINUNIT_2_INT_STATUS at 0x5030");
  Check(HrxProbeOffsets[2] == 0x5034u, "probe  3: MAINUNIT_2_INT_MASK_N at 0x5034");
  Check(HrxProbeOffsets[3] == 0x5010u, "probe  4: MAINUNIT_0_INT_STATUS at 0x5010");
  Check(HrxProbeOffsets[4] == 0x5020u, "probe  5: MAINUNIT_1_INT_STATUS at 0x5020");
  Check(HrxProbeOffsets[5] == 0x5040u, "probe  6: AVPUNIT_0_INT_STATUS at 0x5040");
  Check(HrxProbeOffsets[6] == 0x5050u, "probe  7: AVPUNIT_1_INT_STATUS at 0x5050");
  Check(HrxProbeOffsets[7] == 0x5080u, "probe  8: PKT_0_INT_STATUS at 0x5080");
  Check(HrxProbeOffsets[8] == 0x50A0u, "probe  9: PKT_2_INT_STATUS at 0x50A0");
  Check(HrxProbeOffsets[9] == 0x50C0u, "probe 10: SCDC_INT_STATUS at 0x50C0");
  Check(HrxProbeOffsets[10] == 0x0580u, "probe 11: SCDC_CONFIG at 0x0580");

  // HRX_DIAG_EDID（EDID 读与 EDID_WRITE 写共用）：头两个字段是版本与大小，之后是结果、
  // 档位、第一个不符的偏移与 256 字节。
  Check(offsetof(HRX_DIAG_EDID, Version) == 0 && offsetof(HRX_DIAG_EDID, Size) == 4 &&
        offsetof(HRX_DIAG_EDID, Result) == 8 && offsetof(HRX_DIAG_EDID, Profile) == 12 &&
        offsetof(HRX_DIAG_EDID, BadOffset) == 16 && offsetof(HRX_DIAG_EDID, Data) == 20 &&
        offsetof(HRX_DIAG_EDID, Variant) == 276 && sizeof(HRX_DIAG_EDID) == 280,
        "HRX_DIAG_EDID: Version@0, Size@4, Result@8, Profile@12, BadOffset@16, Data[256]@20, Variant@276, 280 bytes");
  Check(HRX_DIAG_EDID_BAD_NONE == 0xFFFFFFFFu && HRX_EDID_SIZE == 256u,
        "BAD_NONE is all ones, the EDID holds 256 bytes");
  // HRX_DIAG_HPD：版本与大小、结果、操作后的电平。
  Check(offsetof(HRX_DIAG_HPD, Version) == 0 && offsetof(HRX_DIAG_HPD, Size) == 4 &&
        offsetof(HRX_DIAG_HPD, Result) == 8 && offsetof(HRX_DIAG_HPD, Level) == 12 &&
        sizeof(HRX_DIAG_HPD) == 16,
        "HRX_DIAG_HPD: Version@0, Size@4, Result@8, Level@12, 16 bytes");
  // HRX_DIAG_FIVEV：版本与大小、去抖结果、有效位、10 个采样、中断计数、是否轮询与
  // 第一个失败步骤的返回值（追加在尾部，版本 2）。
  Check(offsetof(HRX_DIAG_FIVEV, Version) == 0 && offsetof(HRX_DIAG_FIVEV, Size) == 4 &&
        offsetof(HRX_DIAG_FIVEV, Present) == 8 && offsetof(HRX_DIAG_FIVEV, Valid) == 12 &&
        offsetof(HRX_DIAG_FIVEV, Sample) == 16 && offsetof(HRX_DIAG_FIVEV, IrqCount) == 56 &&
        offsetof(HRX_DIAG_FIVEV, Polling) == 60 && offsetof(HRX_DIAG_FIVEV, Result) == 64 &&
        sizeof(HRX_DIAG_FIVEV) == 68,
        "HRX_DIAG_FIVEV: Version@0, Size@4, Present@8, Valid@12, Sample[10]@16, IrqCount@56, Polling@60, Result@64, 68 bytes");
  // HRX_DIAG_DDC：版本与大小、结果、状态、HPD 电平、两个"已读"标记、4 个引脚读数与 10 个
  // 接收控制器读数。两张偏移表的顺序是 hrxdiag 取名的顺序。
  Check(offsetof(HRX_DIAG_DDC, Version) == 0 && offsetof(HRX_DIAG_DDC, Size) == 4 &&
        offsetof(HRX_DIAG_DDC, Result) == 8 && offsetof(HRX_DIAG_DDC, CtrlState) == 12 &&
        offsetof(HRX_DIAG_DDC, HpdLevel) == 16 && offsetof(HRX_DIAG_DDC, PinRead) == 20 &&
        offsetof(HRX_DIAG_DDC, CtrlRead) == 24 && offsetof(HRX_DIAG_DDC, Pin) == 28 &&
        offsetof(HRX_DIAG_DDC, Ctrl) == 44 && offsetof(HRX_DIAG_DDC, SramStatusRead) == 84 &&
        offsetof(HRX_DIAG_DDC, SramStatus) == 88 && sizeof(HRX_DIAG_DDC) == 92,
        "HRX_DIAG_DDC: Version@0, Size@4, Result@8, CtrlState@12, HpdLevel@16, PinRead@20, CtrlRead@24,"
        " Pin[4]@28, Ctrl[10]@44, SramStatusRead@84, SramStatus@88, 92 bytes");
  Check(HRX_DIAG_DDC_PIN_COUNT == 4 && HrxDiagDdcPinOffsets[0] == 0x0078u && HrxDiagDdcPinOffsets[1] == 0x213Cu &&
        HrxDiagDdcPinOffsets[2] == HRX_DDC_PIN_DRV_OFF && HrxDiagDdcPinOffsets[3] == HRX_DDC_PIN_SMT_OFF,
        "ddc pins: BUS_IOC 0x078 mux, VCCIO3_5_IOC 0x13C pull, 0x078 drive, 0x23C Schmitt (bus_ioc offsets)");
  Check(HrxDiagDdcPinOffsets[3] + 4u <= 0x3000u, "all ddc pin registers lie inside the 0x3000 bus_ioc window");
  Check(HRX_DIAG_DDC_CTRL_COUNT == 10 && HrxDiagDdcCtrlOffsets[0] == 0x0024u &&
        HrxDiagDdcCtrlOffsets[1] == HRX_CTRL_PHY_CONFIG && HrxDiagDdcCtrlOffsets[2] == HRX_CTRL_I2C_SLAVE_CONFIG1 &&
        HrxDiagDdcCtrlOffsets[3] == HRX_CTRL_HDCP2_CONFIG && HrxDiagDdcCtrlOffsets[4] == HRX_CTRL_SCDC_CONFIG &&
        HrxDiagDdcCtrlOffsets[5] == HRX_CTRL_SCDC_REGBANK_CONFIG0 && HrxDiagDdcCtrlOffsets[6] == HRX_CTRL_DMA_CONFIG11 &&
        HrxDiagDdcCtrlOffsets[7] == HRX_CTRL_MAINUNIT_0_INT_STATUS &&
        HrxDiagDdcCtrlOffsets[8] == HRX_CTRL_MAINUNIT_0_INT_MASK_N && HrxDiagDdcCtrlOffsets[9] == 0x50C0u,
        "ddc controller registers: GLOBAL_SWENABLE, PHY_CONFIG, I2C_SLAVE_CONFIG1, HDCP2_CONFIG, SCDC_CONFIG,"
        " SCDC_REGBANK_CONFIG0, DMA_CONFIG11, MAINUNIT_0 status and mask, SCDC_INT_STATUS");
  {
    // 读出表不含两份 Linux 驱动只写不读的两个偏移，也不含读一次推进一个字节的 DMA_STATUS14。
    int i;
    int clean = 1;
    for (i = 0; i < HRX_DIAG_DDC_CTRL_COUNT; i++) {
      if (HrxDiagDdcCtrlOffsets[i] == HRX_CTRL_GLOBAL_TIMER_REF_BASE ||
          HrxDiagDdcCtrlOffsets[i] == HRX_CTRL_CORE_CONFIG || HrxDiagDdcCtrlOffsets[i] == HRX_CTRL_DMA_STATUS14) {
        clean = 0;
      }
    }
    Check(clean, "ddc read table skips GLOBAL_TIMER_REF_BASE, CORE_CONFIG and DMA_STATUS14");
  }
  Check(offsetof(HRX_DIAG_DDC_RESET, DoneSteps) == 12 && offsetof(HRX_DIAG_DDC_RESET, FailedNum) == 16 &&
        offsetof(HRX_DIAG_DDC_RESET, FailedOffset) == 20 && offsetof(HRX_DIAG_DDC_RESET, Expected) == 24 &&
        offsetof(HRX_DIAG_DDC_RESET, Read) == 28,
        "HRX_DIAG_DDC_RESET: result@8, reset steps@12, failure details@16..28");
  Check(offsetof(HRX_DIAG_DDC_RESET, BeforeBusStatus) == 32 && offsetof(HRX_DIAG_DDC_RESET, AfterBusStatus) == 36 &&
        offsetof(HRX_DIAG_DDC_RESET, BeforeReadStatus) == 40 && offsetof(HRX_DIAG_DDC_RESET, AfterReadStatus) == 44 &&
        offsetof(HRX_DIAG_DDC_RESET, BeforeSclLow) == 48 && offsetof(HRX_DIAG_DDC_RESET, BeforeSdaLow) == 52 &&
        offsetof(HRX_DIAG_DDC_RESET, AfterSclLow) == 56 && offsetof(HRX_DIAG_DDC_RESET, AfterSdaLow) == 60,
        "DDC_RESET: bus/read statuses@32..44, before/after SCL/SDA low counts@48..60");
  Check(offsetof(HRX_DIAG_DDC_RESET, BeforeEqual) == 64 && offsetof(HRX_DIAG_DDC_RESET, AfterEqual) == 68 &&
        offsetof(HRX_DIAG_DDC_RESET, BeforeDistinct) == 72 && offsetof(HRX_DIAG_DDC_RESET, AfterDistinct) == 76,
        "DDC_RESET: before/after EDID equal and distinct counts@64..76");
  Check(offsetof(HRX_DIAG_DDC_RESET, PhyConfig) == 80 && offsetof(HRX_DIAG_DDC_RESET, I2cSlave) == 84 &&
        offsetof(HRX_DIAG_DDC_RESET, DmaConfig) == 88 && offsetof(HRX_DIAG_DDC_RESET, Schmitt) == 92 &&
        offsetof(HRX_DIAG_DDC_RESET, Profile) == 96 && offsetof(HRX_DIAG_DDC_RESET, HpdLevel) == 100 &&
        sizeof(HRX_DIAG_DDC_RESET) == 104,
        "DDC_RESET: restored registers@80..92, profile@96, HPD@100, 104 bytes total");
  Check(HRX_DIAG_PHY_STEP_MAX == HRX_PHY_OP_MAX && sizeof(HRX_DIAG_PHY_STEP) == 40 &&
        offsetof(HRX_DIAG_PHY_STEP, Kind) == 0 && offsetof(HRX_DIAG_PHY_STEP, Block) == 4 &&
        offsetof(HRX_DIAG_PHY_STEP, Offset) == 8 && offsetof(HRX_DIAG_PHY_STEP, Mask) == 12 &&
        offsetof(HRX_DIAG_PHY_STEP, Value) == 16 && offsetof(HRX_DIAG_PHY_STEP, Status) == 20 &&
        offsetof(HRX_DIAG_PHY_STEP, Written) == 24 && offsetof(HRX_DIAG_PHY_STEP, Read) == 28 &&
        offsetof(HRX_DIAG_PHY_STEP, Extra) == 32 && offsetof(HRX_DIAG_PHY_STEP, WaitMs) == 36,
        "HRX_DIAG_PHY_STEP: ten uint32 fields @0..36, 40 bytes, 64 slots matching the PHY plan capacity");
  Check(offsetof(HRX_DIAG_PHY, Version) == 0 && offsetof(HRX_DIAG_PHY, Size) == 4 &&
        offsetof(HRX_DIAG_PHY, Result) == 8 && offsetof(HRX_DIAG_PHY, DoneSteps) == 12 &&
        offsetof(HRX_DIAG_PHY, FailedNum) == 16 && offsetof(HRX_DIAG_PHY, FailedOffset) == 20 &&
        offsetof(HRX_DIAG_PHY, Expected) == 24 && offsetof(HRX_DIAG_PHY, Read) == 28 &&
        offsetof(HRX_DIAG_PHY, Count) == 32 && offsetof(HRX_DIAG_PHY, RefHz) == 36 &&
        offsetof(HRX_DIAG_PHY, PhyConfig) == 40 && offsetof(HRX_DIAG_PHY, SramStatus) == 44 &&
        offsetof(HRX_DIAG_PHY, Step) == 48 && sizeof(HRX_DIAG_PHY) == 2608,
        "HRX_DIAG_PHY: 48-byte summary, Step[64]@48, total 2608 bytes");
  // 快照比较排除的两项：下标指向 SYS_GRF 0x384 与 GPIO2 0x070（实时输入状态，
  // 上电序列不写它们），hrxdiag 的 $snapCompareSkip 用同一组下标。
  Check(HRX_DIAG_SNAP_COMPARE_SKIP_COUNT == 2u && HrxDiagSnapCompareSkip[0] == 20u &&
        HrxDiagSnapCompareSkip[1] == 28u,
        "snapshot comparison skips index 20 and 28");
  Check(strcmp(HrxSnapRegs[HrxDiagSnapCompareSkip[0]].Name, "SYS_GRF 0x384") == 0 &&
        strcmp(HrxSnapRegs[HrxDiagSnapCompareSkip[1]].Name, "GPIO2 0x070") == 0,
        "the skipped indices are SYS_GRF 0x384 and GPIO2 0x070, not another pair");
}

// =====================================================================================================================
// 拒绝原因的去重键总数（HRX-CAP-AVS-PROP）：扫描 hdmirx\ 的源码数出全部去重键，核对总数不超过
// 原因槽数 HRX_DIAG_REJECT_SLOTS。槽满后新出现的原因只计数、不写日志行（hrx_log.c），所以
// 新增原因使总数超过槽数时，本组失败并写出总数，提示加大槽数（同时递增 STATE 的版本）。
// =====================================================================================================================

// 接收去重键的函数与键所在参数的下标（从 0 起）。HrxLogRejectOnce 是去重本身；其余函数把收到
// 的键原样转给它。调用这些函数时，键参数里的每个字符串字面量都是一个去重键（条件表达式的两个
// 分支各算一个）。键参数不是字面量（形参名 What、Key 一类）的调用点是转发：它必须位于本表某个
// 函数的函数体内，否则本组写出所在的函数名并失败——新增的转发函数要补进本表，否则经它传入的
// 字面量会漏数。
typedef struct {
  const char *Name;
  int         KeyArg;
} HRX_KEY_FN;

static const HRX_KEY_FN gHrxKeyFns[] = {
  { "HrxLogRejectOnce", 1 },   // (Level, Reason, Format, ...)
  { "HrxHwLogNotReady", 0 },   // (Key, Chk)
  { "HrxDiagSwitchBusy", 2 },  // (Ctx, Name, Key)
  { "HrxHwEdidHpdGuard", 2 },  // (Ctx, AccessSnap, What)
  { "HrxHwSignalGuard", 2 },   // (Ctx, AccessSnap, What, Persist)
  { "HrxAudioGuard", 2 },      // (Ctx, AccessSnap, What)
};

#define HRX_SCAN_KEYS_MAX 512
#define HRX_SCAN_KEY_LEN  HRX_DIAG_REASON_MAX

typedef struct {
  char Keys[HRX_SCAN_KEYS_MAX][HRX_SCAN_KEY_LEN];
  int  KeyCount;       // 不同的键的个数
  int  Literal;        // 以字面量给出的键参数个数（含重复）
  int  Forwarded;      // 转发的调用点个数
  int  Unknown;        // 不在转发表内的非字面量调用点个数
  int  Files;          // 扫描的文件数
  int  TooMany;        // 键多于 HRX_SCAN_KEYS_MAX 时置 1
  int  Quiet;          // 1 = 不在表内的转发只计数、不写失败行（扫描器自身的合成用例）
} HRX_KEY_SCAN;

// 把注释与预处理行替换为空格（保留字符串与字符字面量），之后的扫描只看代码。
static void
HrxScanBlankComments (char *Text)
{
  char *p = Text;
  int   lineStart = 1;

  while (*p != '\0') {
    if (lineStart) {
      char *q = p;
      while (*q == ' ' || *q == '\t') {
        q++;
      }
      if (*q == '#') {               // 预处理行（含续行）整行清空：宏体里的花括号不计入层数
        while (*q != '\0' && !(*q == '\n' && q[-1] != '\\')) {
          *q++ = ' ';
        }
        p = q;
        continue;
      }
      lineStart = 0;
    }
    if (p[0] == '/' && p[1] == '/') {
      while (*p != '\0' && *p != '\n') {
        *p++ = ' ';
      }
    } else if (p[0] == '/' && p[1] == '*') {
      *p++ = ' ';
      *p++ = ' ';
      while (*p != '\0' && !(p[0] == '*' && p[1] == '/')) {
        if (*p != '\n') {
          *p = ' ';
        }
        p++;
      }
      if (*p != '\0') {
        *p++ = ' ';
        *p++ = ' ';
      }
    } else if (*p == '"' || *p == '\'') {
      char quote = *p++;
      while (*p != '\0' && *p != quote) {
        p += (*p == '\\' && p[1] != '\0') ? 2 : 1;
      }
      if (*p != '\0') {
        p++;
      }
    } else {
      if (*p == '\n') {
        lineStart = 1;
      }
      p++;
    }
  }
}

static int
HrxScanIsIdent (char C)
{
  return (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '_';
}

static void
HrxScanAddKey (HRX_KEY_SCAN *Scan, const char *Key)
{
  int i;

  for (i = 0; i < Scan->KeyCount; i++) {
    if (strcmp(Scan->Keys[i], Key) == 0) {
      return;
    }
  }
  if (Scan->KeyCount >= HRX_SCAN_KEYS_MAX) {
    Scan->TooMany = 1;
    return;
  }
  snprintf(Scan->Keys[Scan->KeyCount++], HRX_SCAN_KEY_LEN, "%s", Key);
}

// 解析从 P（指向左括号）开始的一次调用，取第 KeyArg 个参数：其中的字符串字面量逐个记为键
// （相邻的字面量按 C 的规则拼成一个）；没有字面量时按转发处理。返回右括号之后的位置。
static const char *
HrxScanCall (HRX_KEY_SCAN *Scan, const char *P, int KeyArg, const char *Callee, const char *Func,
             const char *File)
{
  int         depth = 0;
  int         arg = 0;
  int         literals = 0;
  char        key[HRX_SCAN_KEY_LEN];
  size_t      len = 0;
  int         inKey = 0;            // 1 = 正在拼接一个键（上一个字面量之后只有空白）
  const char *argStart = P + 1;
  const char *argEnd = NULL;

  for (; *P != '\0'; P++) {
    char c = *P;
    if (c == '"' || c == '\'') {
      char quote = c;
      int  take = (quote == '"' && depth == 1 && arg == KeyArg);
      if (take && !inKey) {
        len = 0;
      }
      for (P++; *P != '\0' && *P != quote; P++) {
        if (take && len + 1 < sizeof(key)) {
          key[len++] = *P;
        }
        if (*P == '\\' && P[1] != '\0') {
          P++;
          if (take && len + 1 < sizeof(key)) {
            key[len++] = *P;
          }
        }
      }
      if (take) {
        const char *n = P + 1;
        while (*n == ' ' || *n == '\t' || *n == '\r' || *n == '\n') {
          n++;
        }
        inKey = (*n == '"');
        if (!inKey) {
          key[len] = '\0';
          HrxScanAddKey(Scan, key);
          literals++;
        }
      }
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      depth++;
    } else if (c == ')' || c == ']' || c == '}') {
      depth--;
      if (depth == 0) {
        if (arg == KeyArg && argEnd == NULL) {
          argEnd = P;
        }
        P++;
        break;
      }
    } else if (c == ',' && depth == 1) {
      if (arg == KeyArg) {
        argEnd = P;
      }
      arg++;
      if (arg == KeyArg) {
        argStart = P + 1;
      }
    }
  }
  if (literals > 0) {
    Scan->Literal += literals;
  } else if (argEnd != NULL) {
    // 键参数没有字面量：是转发，所在函数必须在转发表里
    size_t i;
    int    known = 0;
    for (i = 0; i < sizeof(gHrxKeyFns) / sizeof(gHrxKeyFns[0]); i++) {
      if (strcmp(gHrxKeyFns[i].Name, Func) == 0) {
        known = 1;
      }
    }
    if (known) {
      Scan->Forwarded++;
    } else {
      char   text[64];
      size_t n = (size_t)(argEnd - argStart);
      while (n > 0 && (*argStart == ' ' || *argStart == '\n' || *argStart == '\r')) {
        argStart++;
        n--;
      }
      if (n >= sizeof(text)) {
        n = sizeof(text) - 1;
      }
      memcpy(text, argStart, n);
      text[n] = '\0';
      Scan->Unknown++;
      if (!Scan->Quiet) {
        Check(0, "%s: %s passes the non-literal key '%s' from function '%s', which is not in the forwarder"
                 " table gHrxKeyFns (add it, or its keys are not counted)", File, Callee, text, Func);
      }
    }
  }
  return P;
}

// 扫描一段源码（就地清空注释，Text 可写）：跟踪花括号层数，层数 0 时记下最近的"标识符("作为
// 函数名候选，遇到紧跟在右括号之后的左花括号时取它为当前函数；层数不为 0 时查找表内函数的调用。
static void
HrxScanText (HRX_KEY_SCAN *Scan, char *Text, const char *Name)
{
  char *p;
  int   depth = 0;
  char  cand[64] = "";
  char  func[64] = "";
  char  lastNonSpace = '\0';

  HrxScanBlankComments(Text);
  for (p = Text; *p != '\0';) {
    char c = *p;
    if (c == '"' || c == '\'') {
      char quote = *p++;
      while (*p != '\0' && *p != quote) {
        p += (*p == '\\' && p[1] != '\0') ? 2 : 1;
      }
      if (*p != '\0') {
        p++;
      }
      lastNonSpace = quote;
      continue;
    }
    if (HrxScanIsIdent(c) && !(c >= '0' && c <= '9')) {
      char        ident[64];
      size_t      n = 0;
      const char *q;
      while (HrxScanIsIdent(*p)) {
        if (n + 1 < sizeof(ident)) {
          ident[n++] = *p;
        }
        p++;
      }
      ident[n] = '\0';
      q = p;
      while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') {
        q++;
      }
      if (*q == '(') {
        if (depth == 0) {
          snprintf(cand, sizeof(cand), "%s", ident);
        } else {
          size_t i;
          for (i = 0; i < sizeof(gHrxKeyFns) / sizeof(gHrxKeyFns[0]); i++) {
            if (strcmp(gHrxKeyFns[i].Name, ident) == 0) {
              p = (char *)HrxScanCall(Scan, q, gHrxKeyFns[i].KeyArg, ident, func, Name);
              break;
            }
          }
        }
      }
      lastNonSpace = 'a';
      continue;
    }
    if (c == '{') {
      if (depth == 0) {
        snprintf(func, sizeof(func), "%s", lastNonSpace == ')' ? cand : "");
      }
      depth++;
    } else if (c == '}') {
      depth--;
    }
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
      lastNonSpace = c;
    }
    p++;
  }
}

// 读入一个源文件并扫描。
static void
HrxScanFile (HRX_KEY_SCAN *Scan, const char *Path, const char *Name)
{
  FILE *f;
  long  size;
  char *text;

  f = fopen(Path, "rb");
  if (f == NULL) {
    Check(0, "open %s", Path);
    return;
  }
  fseek(f, 0, SEEK_END);
  size = ftell(f);
  fseek(f, 0, SEEK_SET);
  text = (size >= 0) ? (char *)malloc((size_t)size + 1u) : NULL;
  if (text == NULL || fread(text, 1, (size_t)size, f) != (size_t)size) {
    fclose(f);
    free(text);
    Check(0, "read %s", Path);
    return;
  }
  fclose(f);
  text[size] = '\0';
  Scan->Files++;
  HrxScanText(Scan, text, Name);
  free(text);
}

static int
HrxScanHasKey (const HRX_KEY_SCAN *Scan, const char *Key)
{
  int i;

  for (i = 0; i < Scan->KeyCount; i++) {
    if (strcmp(Scan->Keys[i], Key) == 0) {
      return 1;
    }
  }
  return 0;
}

static void
TestDiagRejectKeys (void)
{
  static HRX_KEY_SCAN scan;      // 约 32 KiB，不放在栈上
  char                root[512];
  char                pattern[600];
  char                path[700];
  char               *sep;
  intptr_t            h;
  struct _finddata_t  fd;
  int                 pass;

  Section("diag reject keys");
  // 扫描器自身的合成用例：注释与宏里的调用不算；跨行、相邻字面量拼接的键算一个；字面量里的
  // 逗号与括号不影响分参数；声明（层数 0）不算；不在转发表内的函数 NewGuard 转发 Why 时计为
  // 未知转发，经它传入的 "lost key" 不计入（真实源码出现这种情况时本组失败）。
  {
    char synth[] =
      "// HrxLogRejectOnce(HRX_LOG_WARNING, \"comment key\", \"x\");\n"
      "#define M { HrxLogRejectOnce(HRX_LOG_WARNING, \"macro key\", \"x\"); }\n"
      "VOID HrxLogRejectOnce(CHAR Level, PCSTR Reason, PCSTR Format, ...);\n"
      "static VOID NewGuard(PCSTR Why)\n{\n  HrxLogRejectOnce(HRX_LOG_WARNING, Why, \"%s\", Why);\n}\n"
      "static NTSTATUS HrxAudioGuard(PVOID Ctx, PVOID Snap, PCSTR What)\n{\n"
      "  HrxLogRejectOnce(HRX_LOG_WARNING, What, \"%s\", What);\n}\n"
      "VOID Caller(VOID)\n{\n  if (x) {\n    HrxLogRejectOnce(HRX_LOG_WARNING,\n"
      "                     \"split\" \" key\", \"a, (b\");\n  }\n"
      "  NewGuard(\"lost key\");\n  HrxAudioGuard(Ctx, Snap, \"guard key\");\n"
      "  HrxHwLogNotReady(c ? \"one\" : \"two\", &chk);\n}\n";
    memset(&scan, 0, sizeof(scan));
    scan.Quiet = 1;
    HrxScanText(&scan, synth, "synthetic");
    Check(scan.KeyCount == 4 && HrxScanHasKey(&scan, "split key") && HrxScanHasKey(&scan, "guard key") &&
          HrxScanHasKey(&scan, "one") && HrxScanHasKey(&scan, "two"),
          "scanner on a synthetic source: keys 'split key', 'guard key', 'one', 'two' (got %d)", scan.KeyCount);
    Check(scan.Forwarded == 1 && scan.Unknown == 1 && !HrxScanHasKey(&scan, "lost key") &&
          !HrxScanHasKey(&scan, "comment key") && !HrxScanHasKey(&scan, "macro key"),
          "scanner: one known forwarder (HrxAudioGuard), one unknown (NewGuard), comment and macro calls ignored");
  }
  memset(&scan, 0, sizeof(scan));
  // 源码目录由本文件的路径推出：run-hrx.ps1 以绝对路径编译 test\hosttest_hrx.c，
  // __FILE__ 即该绝对路径；去掉末两级得到仓库根。
  snprintf(root, sizeof(root), "%s", __FILE__);
  sep = strrchr(root, '\\');
  if (sep != NULL) {
    *sep = '\0';
    sep = strrchr(root, '\\');
  }
  if (sep == NULL) {
    Check(0, "cannot derive the repository root from __FILE__ (%s); compile with an absolute path", __FILE__);
    return;
  }
  sep[1] = '\0';
  for (pass = 0; pass < 2; pass++) {
    snprintf(pattern, sizeof(pattern), "%shdmirx\\%s", root, pass == 0 ? "*.c" : "*.h");
    h = _findfirst(pattern, &fd);
    if (h == -1) {
      continue;
    }
    do {
      snprintf(path, sizeof(path), "%shdmirx\\%s", root, fd.name);
      HrxScanFile(&scan, path, fd.name);
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
  }

  Check(scan.Files >= 10, "scanned %d source files under %shdmirx\\", scan.Files, root);
  Check(scan.TooMany == 0, "key table of the scan holds every key (limit %d)", HRX_SCAN_KEYS_MAX);
  Check(scan.Unknown == 0, "every non-literal key argument is forwarded from a function in gHrxKeyFns"
                           " (%d forwarding call sites)", scan.Forwarded);
  // 四种来源各取一个已知的键，确认扫描认得每一种写法
  Check(HrxScanHasKey(&scan, "prop power: request in flight"),
        "direct literal key found: 'prop power: request in flight' (HrxLogRejectOnce)");
  Check(HrxScanHasKey(&scan, "power ready: pd vo1") && HrxScanHasKey(&scan, "power ready: parents"),
        "both branches of the conditional key of HrxHwLogNotReady are counted");
  Check(HrxScanHasKey(&scan, "prop phy: switch enabled"),
        "switch rejection key found: 'prop phy: switch enabled' (HrxDiagSwitchBusy, third argument)");
  Check(!HrxScanHasKey(&scan, "edid write") && !HrxScanHasKey(&scan, "probe"),
        "property names (second argument of HrxDiagSwitchBusy: 'edid write', 'probe') are not taken as keys");
  Check(HrxScanHasKey(&scan, "audio round") && HrxScanHasKey(&scan, "sync polarity") &&
        HrxScanHasKey(&scan, "ddc reset"),
        "guard names passed as What are counted (HrxAudioGuard, HrxHwSignalGuard, HrxHwEdidHpdGuard)");
  Check(scan.KeyCount <= HRX_DIAG_REJECT_SLOTS,
        "%d distinct rejection dedupe keys in hdmirx\\ (%d literal key arguments) fit in %u slots",
        scan.KeyCount, scan.Literal, (unsigned)HRX_DIAG_REJECT_SLOTS);
}

// =====================================================================================================================
// 诊断属性的专属输入（HRX-CAP-AVS-PROP）：ks.sys 交给属性处理函数的请求在系统地址空间，
// 处理函数只核对长度（avstream/design.md 的"私有诊断属性集"）。hrxdiag 的请求是
// KSPROPERTY 24 字节之后紧跟属性专属输入：POWER、PROBE、EDID_WRITE 与 HPD 是 4 字节参数，
// LOG 是 8 字节起始位置。28 字节的一组取开发板实测的原样字节。
// =====================================================================================================================
static void
TestDiagInput (void)
{
  // 开发板实测：hrxdiag probe 0、probe 1 与 power on 发出的是 28 字节请求。GUID 16 字节
  // （f54bf4dc-115f-41e1-8aa6-f020187323f2 的字节序）、Id 4 字节、Flags 4 字节（1 GET、
  // 2 SET）、参数 4 字节。POWER 的字节是属性还只支持 SET 时采的；现在八个属性都只支持 GET，
  // 当前请求与它只差 Flags 这一字节（下面按偏移读参数，不受 Flags 影响）。
  static const unsigned char probe0[28] = {
    0xDC, 0xF4, 0x4B, 0xF5, 0x5F, 0x11, 0xE1, 0x41, 0x8A, 0xA6, 0xF0, 0x20, 0x18, 0x73, 0x23, 0xF2,
    0x03, 0x00, 0x00, 0x00,        // Id = HRX_DIAG_PROP_PROBE
    0x01, 0x00, 0x00, 0x00,        // Flags = KSPROPERTY_TYPE_GET
    0x00, 0x00, 0x00, 0x00,        // 模式 0：上电后立即下电
  };
  static const unsigned char probe1[28] = {
    0xDC, 0xF4, 0x4B, 0xF5, 0x5F, 0x11, 0xE1, 0x41, 0x8A, 0xA6, 0xF0, 0x20, 0x18, 0x73, 0x23, 0xF2,
    0x03, 0x00, 0x00, 0x00,        // Id = HRX_DIAG_PROP_PROBE
    0x01, 0x00, 0x00, 0x00,        // Flags = KSPROPERTY_TYPE_GET
    0x01, 0x00, 0x00, 0x00,        // 模式 1：在上下电之间读只读探测的 11 个寄存器
  };
  static const unsigned char powerOn[28] = {
    0xDC, 0xF4, 0x4B, 0xF5, 0x5F, 0x11, 0xE1, 0x41, 0x8A, 0xA6, 0xF0, 0x20, 0x18, 0x73, 0x23, 0xF2,
    0x02, 0x00, 0x00, 0x00,        // Id = HRX_DIAG_PROP_POWER
    0x02, 0x00, 0x00, 0x00,        // Flags = KSPROPERTY_TYPE_SET
    0x01, 0x00, 0x00, 0x00,        // 1：上电
  };
  uint32_t Value;

  Section("diag input");
  Check(HRX_DIAG_KSPROPERTY_SIZE == 24u, "KSPROPERTY is 24 bytes: GUID 16, id 4, flags 4");

  // 长度不足：KSPROPERTY 之后拼不满 4 字节参数
  Check(HrxDiagInputOffset(24u, 4u) == 0u && HrxDiagInputOffset(27u, 4u) == 0u,
        "24 and 27 bytes are rejected: the 4-byte value has no room after KSPROPERTY");
  // 恰好 4 字节：开发板实测的 28 字节请求
  Check(HrxDiagInputOffset(28u, 4u) == 24u, "28 bytes is accepted: the value sits at offset 24");
  // 多于 4 字节：多出的字节不参与
  Check(HrxDiagInputOffset(32u, 4u) == 24u, "32 bytes is accepted: extra bytes after the value are ignored");
  // LOG 的 8 字节起始位置同一规则
  Check(HrxDiagInputOffset(24u, 8u) == 0u && HrxDiagInputOffset(31u, 8u) == 0u &&
        HrxDiagInputOffset(32u, 8u) == 24u,
        "LOG: 32 bytes is accepted, 24 and 31 are rejected (8-byte position at offset 24)");

  // 按驱动读取的位置读出三个真实请求的参数
  memcpy(&Value, probe0 + HrxDiagInputOffset(sizeof(probe0), sizeof(uint32_t)), sizeof(Value));
  Check(Value == 0u, "board probe 0: the 28-byte request carries mode 0");
  memcpy(&Value, probe1 + HrxDiagInputOffset(sizeof(probe1), sizeof(uint32_t)), sizeof(Value));
  Check(Value == 1u, "board probe 1: the 28-byte request carries mode 1");
  memcpy(&Value, powerOn + HrxDiagInputOffset(sizeof(powerOn), sizeof(uint32_t)), sizeof(Value));
  Check(Value == 1u, "board power on: the 28-byte request carries 1 (power up)");
}

// =====================================================================================================================
// 诊断属性的拒绝路径与快照比较（HRX-CAP-AVS-PROP）：驱动拒绝的请求，出参的 Result 必须不是 0，
// 否则工具把拒绝当成成功（开发板实测：EDID 写入回读不符、没写 EDID 时置 HPD 都被显示成
// STATUS_SUCCESS）。这里按 hdmirx/hrx_diag.h 的字段偏移填出参、按 hrxdiag 读的字节偏移取回，
// 取值用开发板实测的返回值。快照比较排除 SYS_GRF 0x384 与 GPIO2 0x070 两项实时输入，
// 与 hrxdiag 的 Test-SnapshotEqual 同一规则（hrx_diag.h 的 HrxDiagSnapCompareSkip）。
// =====================================================================================================================

// 按偏移写、读一个 uint32_t：写用结构的字段偏移，读用工具硬编码的字节偏移，两边必须一致。
static void
StoreU32 (unsigned char *Buf, size_t Offset, uint32_t Value)
{
  memcpy(Buf + Offset, &Value, sizeof(Value));
}

static uint32_t
LoadU32 (const unsigned char *Buf, size_t Offset)
{
  uint32_t v;

  memcpy(&v, Buf + Offset, sizeof(v));
  return v;
}

// 两份快照的读数是否全部相同（不排除任何项）：用来证明排除规则确实起作用。
static int
SnapEqualAll (const uint32_t *A, const uint32_t *B)
{
  uint32_t i;

  for (i = 0; i < HRX_SNAP_COUNT; i++) {
    if (A[i] != B[i]) {
      return 0;
    }
  }
  return 1;
}

// 两份快照的读数是否相同，跳过 hrx_diag.h 列出的实时输入项（hrxdiag 的 Test-SnapshotEqual
// 用同一组下标）。
static int
SnapEqualSkippingInputs (const uint32_t *A, const uint32_t *B)
{
  uint32_t i;
  uint32_t k;

  for (i = 0; i < HRX_SNAP_COUNT; i++) {
    int skip = 0;

    for (k = 0; k < HRX_DIAG_SNAP_COMPARE_SKIP_COUNT; k++) {
      if (HrxDiagSnapCompareSkip[k] == i) {
        skip = 1;
      }
    }
    if (skip == 0 && A[i] != B[i]) {
      return 0;
    }
  }
  return 1;
}

static void
TestDiagReject (void)
{
  // 开发板实测的两份快照：hrxdiag 输出 "snapshot regs:" 行的读数
  // （49471.044487 与 49501.100831，都是 probe 上电后的读数）。两份只差 SYS_GRF 0x384
  // （1DBF2240 / 1DBF2270）与 GPIO2 0x070（FF1137CB / FF1137C9）。
  static const uint32_t SnapA[HRX_SNAP_COUNT] = {
    0x00000000u, 0xFFFF8003u, 0x00001140u, 0x00000140u,
    0x00000003u, 0x03355460u, 0x000000A0u, 0x0000008Bu,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x1DBF2240u, 0x00000000u, 0x00000006u, 0x00000099u,
    0x00005550u, 0x00000005u, 0x00005F7Fu, 0x00000403u,
    0xFF1137CBu,
  };
  static const uint32_t SnapB[HRX_SNAP_COUNT] = {
    0x00000000u, 0xFFFF8003u, 0x00001140u, 0x00000140u,
    0x00000003u, 0x03355460u, 0x000000A0u, 0x0000008Bu,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x1DBF2270u, 0x00000000u, 0x00000006u, 0x00000099u,
    0x00005550u, 0x00000005u, 0x00005F7Fu, 0x00000403u,
    0xFF1137C9u,
  };
  unsigned char Out[sizeof(HRX_DIAG_EDID)];
  unsigned char FrameOut[sizeof(HRX_DIAG_FRAME)];
  uint32_t GateVals[HRX_SNAP_COUNT];
  HRX_SNAPSHOT GateSnap;
  HRX_GATE_CHECK GateCheck;
  uint32_t i;
  uint32_t k;
  uint32_t diffs = 0u;
  uint32_t dataZero;

  Section("diag reject");

  // 快照比较：两份实测快照只在被排除的两项上不同，排除后相同；去掉排除规则就不同。
  for (i = 0u; i < HRX_SNAP_COUNT; i++) {
    if (SnapA[i] != SnapB[i]) {
      diffs++;
    }
  }
  Check(diffs == 2u && SnapA[20] != SnapB[20] && SnapA[28] != SnapB[28],
        "the two board snapshots differ at exactly two readings (index 20 and 28)");
  Check(SnapEqualSkippingInputs(SnapA, SnapB) == 1,
        "the two board snapshots compare equal once SYS_GRF 0x384 and GPIO2 0x070 are excluded");
  Check(SnapEqualAll(SnapA, SnapB) == 0,
        "without the exclusion the same pair differs (the exclusion is load-bearing)");

  // POWER 被拒（STATUS_DEVICE_NOT_READY，开发板实测的拒绝值）：Result 在偏移 8，失败步在 12。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_POWER, Version), HRX_DIAG_POWER_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_POWER, Size), sizeof(HRX_DIAG_POWER));
  StoreU32(Out, offsetof(HRX_DIAG_POWER, Result), 0xC00000A3u);
  StoreU32(Out, offsetof(HRX_DIAG_POWER, FailedNum), 4u);
  StoreU32(Out, offsetof(HRX_DIAG_POWER, FailedOffset), 0x14Cu);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "power rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  Check(LoadU32(Out, 12) == 4u, "power rejection: the failed step is at offset 12");

  // EDID 写入被拒（回读不符，开发板实测 STATUS_DEVICE_DATA_ERROR）：Result 8、档位 12、
  // 第一个不符的偏移 16；一致时偏移 16 是 0xFFFFFFFF，两种响应可分。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Version), HRX_DIAG_EDID_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Size), sizeof(HRX_DIAG_EDID));
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Result), 0xC000009Cu);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Profile), 0u);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, BadOffset), 1u);
  Check(LoadU32(Out, 8) == 0xC000009Cu, "edid write rejection: the tool reads 0xC000009C at offset 8 (not 0)");
  Check(LoadU32(Out, 16) == 1u, "edid write rejection: the first mismatching byte is at offset 16");
  Check(HRX_DIAG_EDID_BAD_NONE == 0xFFFFFFFFu && LoadU32(Out, 16) != HRX_DIAG_EDID_BAD_NONE,
        "edid write: a rejected write differs from the all-ones BadOffset of a verified one");

  // EDID 读被拒（未上电 STATUS_DEVICE_NOT_READY、闸被占 STATUS_DEVICE_BUSY）：Result@8
  // 不是 0，BadOffset 仍是"无"、Data 不填（全 0）——工具在 Result 非 0 时不打印字节。
  // 第三条拒绝是回读守卫失败（hrx_hw.c 的 HrxHwEdidHpdGuard），与未上电同为
  // STATUS_DEVICE_NOT_READY（0xC00000A3），走同一分支、由下面同一条断言覆盖；守卫的两个判据
  // 在本节末尾单独核实。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Version), HRX_DIAG_EDID_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Size), sizeof(HRX_DIAG_EDID));
  StoreU32(Out, offsetof(HRX_DIAG_EDID, BadOffset), HRX_DIAG_EDID_BAD_NONE);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Result), 0xC00000A3u);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "edid read rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  Check(LoadU32(Out, 16) == HRX_DIAG_EDID_BAD_NONE,
        "edid read rejection: BadOffset keeps BAD_NONE (no write took place)");
  dataZero = 1u;
  for (k = 0u; k < HRX_EDID_SIZE; k++) {
    if (Out[offsetof(HRX_DIAG_EDID, Data) + k] != 0u) {
      dataZero = 0u;
    }
  }
  Check(dataZero == 1u, "edid read rejection: Data is not filled, so no bytes can be decoded");
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Result), 0x80000011u);
  Check(LoadU32(Out, 8) == 0x80000011u, "edid read rejection: the busy path reads 0x80000011 at offset 8");
  // 拒绝时也带最近一次写入的档位（写过档位 1 再下电后 edid read 仍显示 1）：Profile@12 与
  // 成功路径同源，工具照常打印 profile written before。
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Profile), 1u);
  Check(LoadU32(Out, 12) == 1u,
        "edid read rejection: Profile@12 still carries the last written profile");

  // 回读守卫的两个判据：窗口未映射是 Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual 的空指针
  // （主机上构造不出 HRX_DEVICE，本组不覆盖），"能否访问"不通过由 HrxCheckAccessReady 判定。
  // 守卫在这种情况下返回 STATUS_DEVICE_NOT_READY，与未上电同一个码，出参同样是上面那一份。
  FillAllOn(GateVals);
  GateVals[HRX_SNAP_PMU1_150] = 0x00000008u;          // PD_VO1 请求下电
  GateSnap = MakeSnap(GateVals, 0x1FFFFFFFu, 1u);
  GateCheck = HrxCheckAccessReady(&GateSnap);
  Check(GateCheck.Item != 0u,
        "readback guard: a failed access check makes HrxHwEdidHpdGuard return STATUS_DEVICE_NOT_READY");
  FillAllOn(GateVals);
  GateSnap = MakeSnap(GateVals, 0x1FFFFFFFu & ~(1u << HRX_SNAP_PMU1_150), 1u);
  GateCheck = HrxCheckAccessReady(&GateSnap);
  Check(GateCheck.Item != 0u && GateCheck.Bit == HRX_SNAP_BIT_NONE,
        "readback guard: an unread access register fails the same check (item %u, no bit)", GateCheck.Item);

  // HPD 置位被拒（没写 EDID，开发板实测 STATUS_DEVICE_NOT_READY）：Result 8、电平 12。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_HPD, Version), HRX_DIAG_HPD_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_HPD, Size), sizeof(HRX_DIAG_HPD));
  StoreU32(Out, offsetof(HRX_DIAG_HPD, Result), 0xC00000A3u);
  StoreU32(Out, offsetof(HRX_DIAG_HPD, Level), 0u);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "hpd rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  Check(LoadU32(Out, 12) == 0u, "hpd rejection: the level stays 0 (revoked) at offset 12");

  // 5V 未上电（开发板实测：prop fivev 拒绝）：Result 追加在偏移 64，Valid 为 0。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_FIVEV, Version), HRX_DIAG_FIVEV_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_FIVEV, Size), sizeof(HRX_DIAG_FIVEV));
  StoreU32(Out, offsetof(HRX_DIAG_FIVEV, Valid), 0u);
  StoreU32(Out, offsetof(HRX_DIAG_FIVEV, Result), 0xC00000A3u);
  Check(LoadU32(Out, 64) == 0xC00000A3u, "5v rejection: the tool reads 0xC00000A3 at offset 64 (not 0)");
  Check(LoadU32(Out, 12) == 0u, "5v rejection: Valid@12 is 0, so no reading is decoded");
  Check(sizeof(HRX_DIAG_FIVEV) == 68u && offsetof(HRX_DIAG_FIVEV, Result) == 64u,
        "5v rejection: Result is the last field, 68 bytes total");

  // PROBE 被拒（状态不是 OFF 或 IDLE）：Result 8。与成功时的 0 可分。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_PROBE, Version), HRX_DIAG_PROBE_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_PROBE, Size), sizeof(HRX_DIAG_PROBE));
  StoreU32(Out, offsetof(HRX_DIAG_PROBE, Result), 0xC00000A3u);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "probe rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  StoreU32(Out, offsetof(HRX_DIAG_PROBE, Result), 0u);
  Check(LoadU32(Out, 8) == 0u, "probe success: the same offset reads 0, so the two responses differ");

  // FRAME 被拒（模式 1：开发板实测的 STATUS_DEVICE_NOT_READY 与 STATUS_DEVICE_BUSY）：
  // Result 在偏移 8、Mode 在偏移 12。两个取值按 hrxdiag 读的偏移取回，都不为 0——全 0 的
  // 出参（SET 请求后的样子）会被当成成功，拒绝路径必须与它可分；拒绝时没有导出，文件路径
  // 仍为空。
  memset(FrameOut, 0, sizeof(FrameOut));
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Version), HRX_DIAG_FRAME_VERSION);
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Size), sizeof(HRX_DIAG_FRAME));
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Mode), 1u);
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Result), 0xC00000A3u);
  Check(LoadU32(FrameOut, 8) == 0xC00000A3u,
        "frame rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  Check(LoadU32(FrameOut, 12) == 1u, "frame rejection: the requested mode is echoed at offset 12");
  Check(LoadU32(FrameOut, offsetof(HRX_DIAG_FRAME, FilePath)) == 0u,
        "frame rejection: no file path is filled (nothing was exported)");
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Result), 0x80000011u);
  Check(LoadU32(FrameOut, 8) == 0x80000011u,
        "frame busy rejection: the same offset reads 0x80000011, so the two rejections are distinct");
  // AUDIO 的结果字段（布局核对）：本属性不访问硬件，驱动侧恒为 0；结果字段与其它属性同布局，
  // 用开发板实测的 0xC00000A3 写入后按 hrxdiag 的偏移取回，证明工具能读到非 0 的拒绝值。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_AUDIO, Version), HRX_DIAG_AUDIO_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_AUDIO, Size), sizeof(HRX_DIAG_AUDIO));
  StoreU32(Out, offsetof(HRX_DIAG_AUDIO, Result), 0xC00000A3u);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "audio rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  StoreU32(Out, offsetof(HRX_DIAG_AUDIO, Valid), 0u);
  Check(LoadU32(Out, 12) == 0u, "audio rejection: Valid@12 stays 0, so no reading is decoded");
}

// =====================================================================================================================
// 两档 EDID 的生成（HRX-CAP-CTRL-EDID）：内容表见 controller/design.md 的
// "HRX-CAP-CTRL-EDID"一节，时序取值见 controller/platform.md 的"EDID 与 CTA-861"
// 一节。生成后用 RkgDispEdidParseEx 解析核对（driver/dispout_edid.c，只编译不修改）。
// =====================================================================================================================

// 解析出的模式表里是否有某个 VIC。
static int
HasVic (const RKG_DISP_EDID_MODE *Modes, uint32_t Count, uint32_t Vic)
{
  uint32_t i;

  for (i = 0; i < Count; i++) {
    if (Modes[i].Vic == Vic) {
      return 1;
    }
  }
  return 0;
}

static void
TestEdid (void)
{
  // 收模式的上限：600 MHz、4096x2304、按链路上限过滤（两档的链路上限在 Info 里核对）。
  const RKG_DISP_EDID_LIMITS lim = { 600000u, 4096u, 2304u, 1u };
  // 内容表的 VIC 表里出现在解析模式中的 VIC（VIC 3 并入 2、18 并入 17：解析器
  // 的去重只比时间参数，不比宽高比）；第 1 档另加 97、96。
  static const uint8_t VicList0[13] = { 16u, 31u, 34u, 33u, 32u, 4u, 19u, 2u, 17u, 1u, 95u, 94u, 93u };
  static const uint8_t SvdBytes0[15] = {
    0x90u, 31u, 34u, 33u, 32u, 4u, 19u, 2u, 3u, 17u, 18u, 1u, 95u, 94u, 93u,
  };
  static const uint8_t SvdBytes1[17] = {
    0x90u, 31u, 34u, 33u, 32u, 4u, 19u, 2u, 3u, 17u, 18u, 1u, 95u, 94u, 93u, 97u, 96u,
  };
  static const uint8_t EdidHeader[8] = { 0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u };
  // 色度的 8 个坐标按 1/1024 编码后的期望值（sRGB 三基色与 D65 白点）：红 x、红 y、
  // 绿 x、绿 y、蓝 x、蓝 y、白 x、白 y。
  static const uint16_t ChromaExpect[8] = { 655u, 338u, 307u, 614u, 154u, 61u, 320u, 337u };
  uint8_t           ed0[HRX_EDID_SIZE];
  uint8_t           ed1[HRX_EDID_SIZE];
  uint8_t           edv[HRX_EDID_SIZE];
  RKG_DISP_EDID_INFO info;
  RKG_DISP_EDID_MODE modes[RKG_DISP_EDID_MAX_MODES];
  uint32_t          count;
  uint32_t          sum;
  uint32_t          i;
  uint32_t          v;
  uint32_t          Low;
  char              mfr[4] = { 0, 0, 0, 0 };   // 解析器不写 Out[3]，先清零

  Section("edid");
  Check(HrxBuildEdid(0u, ed0) == 0 && HrxBuildEdid(1u, ed1) == 0, "both profiles build (0 = success)");
  Check(HrxBuildEdid(2u, ed0) == -1 && HrxBuildEdid(0u, 0) == -1,
        "profile 2 and a NULL output are rejected (-1, output untouched)");
  Check(memcmp(ed0, ed1, HRX_EDID_SIZE) != 0, "the two profiles differ (VIC 97/96, forum block, range limits)");

  // 校验和：两档、两块各 128 字节之和为 0 模 256。
  sum = 0u;
  for (i = 0u; i < 128u; i++) {
    sum += ed0[i];
  }
  Check((sum & 0xFFu) == 0u, "profile 0 block 0 checksum is 0 mod 256");
  sum = 0u;
  for (i = 128u; i < 256u; i++) {
    sum += ed0[i];
  }
  Check((sum & 0xFFu) == 0u, "profile 0 block 1 checksum is 0 mod 256");
  sum = 0u;
  for (i = 0u; i < 128u; i++) {
    sum += ed1[i];
  }
  Check((sum & 0xFFu) == 0u, "profile 1 block 0 checksum is 0 mod 256");
  sum = 0u;
  for (i = 128u; i < 256u; i++) {
    sum += ed1[i];
  }
  Check((sum & 0xFFu) == 0u, "profile 1 block 1 checksum is 0 mod 256");

  // 第 0 档：解析通过、13 个模式（VIC 2/3 与 17/18 各合并为一个，VIC 16 与 4
  // 同时序的 DTD 并入同一模式）。
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(ed0, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && count == 13u,
        "profile 0 parses via RkgDispEdidParseEx (13 modes after merging same-timing VIC pairs)");
  Check(memcmp(ed0, EdidHeader, 8) == 0, "block 0 header is the fixed 00 FF..00 sequence");
  Check(info.Version == 1u && info.Revision == 3u, "EDID version 1.3");
  Check(info.ManufacturerId == 0x4970u, "manufacturer id 0x4970 encodes RKP (5:5:5, A = 1)");
  RkgDispEdidManufacturerString(info.ManufacturerId, mfr);
  Check(strcmp(mfr, "RKP") == 0, "manufacturer string is RKP");
  Check(info.ProductCode == 0x3008u, "product code 0x3008");
  Check(info.HasRangeLimits == 1u && info.MinVertRate == 24u && info.MaxVertRate == 60u &&
        info.MinHorzKhz == 15u && info.MaxHorzKhz == 68u && info.MaxPixelClockMhz == 300u,
        "profile 0 range limits: 24-60 Hz, 15-68 kHz, pixel clock cap 300 MHz");
  Check(strcmp(info.MonitorName, "ROCK 5T HDMI") == 0, "monitor name descriptor is ROCK 5T HDMI");
  Check(modes[0].Preferred == 1u && modes[0].Vic == 16u && modes[0].Native == 1u &&
        modes[0].HDisplay == 1920u && modes[0].VDisplay == 1080u && modes[0].ClockKhz == 148500u &&
        modes[0].HTotal == 2200u && modes[0].VTotal == 1125u &&
        modes[0].HSyncPositive == 1u && modes[0].VSyncPositive == 1u,
        "preferred mode is 1920x1080 60 Hz (VIC 16 native, 148.5 MHz, 2200x1125, +/+)");
  Check(ed0[126] == 1u, "one extension block declared");
  Check(info.HasCta == 1u && info.CtaRevision == 3u && info.CtaNativeDtdCount == 1u,
        "CTA extension revision 3 with 1 native DTD");
  Check(ed0[128 + 3] == 0x71u, "CTA header byte 3 = 0x71 (basic audio, Y444, Y422, 1 native DTD)");
  Check(ed0[128 + 2] == 39u, "CTA byte 2 (DTD start offset) = 39 = 4 + 15 SVDs + 3 blocks");
  Check(ed0[128 + 4] == 0x4Fu, "video data block header: tag 2, 15 SVDs");
  Check(memcmp(&ed0[128 + 5], SvdBytes0, 15u) == 0,
        "SVD bytes are the design VIC list (VIC 16 native, then 31 34 33 32 4 19 2 3 17 18 1 95 94 93)");
  Check(ed0[128 + 20] == 0x23u && ed0[128 + 21] == 0x09u && ed0[128 + 22] == 0x07u && ed0[128 + 23] == 0x07u,
        "audio descriptor bytes are 09 07 07 (LPCM, 2 ch, 32/44.1/48 kHz, 16/20/24 bit)");
  Check(ed0[128 + 24] == 0x83u && ed0[128 + 25] == 0x01u && ed0[128 + 26] == 0x00u && ed0[128 + 27] == 0x00u,
        "speaker allocation is front left + right (bit0), the rest 0");
  Check(info.HasHdmiVsdb == 1u && info.VsdbMaxTmdsMhz == 300u,
        "HDMI vendor block: TMDS cap 300 MHz (byte 7 = 60 x 5)");
  Check(info.VsdbDc30Bit == 0u && info.VsdbDc36Bit == 0u && info.VsdbDc48Bit == 0u && info.VsdbDcY444 == 0u,
        "no deep color declared (VSDB byte 6 bits 3..6 all 0)");
  Check(info.HasHfBlock == 0u, "profile 0 has no HDMI forum block");
  Check(info.LinkMaxKhz == 300000u && info.LinkWhy == RKG_DISP_EDID_LINK_WHY_VSDB,
        "link max = the VSDB's 300 MHz");
  Check(info.HasCtaVcdb == 1u && info.CtaQy == 1u && info.CtaQs == 1u,
        "video capability block: QY and QS both selectable");
  Check(memcmp(&ed0[128 + 39], &ed0[54], 18u) == 0, "CTA native DTD repeats the preferred 1080p timing");
  Check(ed0[35] == 0x21u && ed0[36] == 0x08u && ed0[37] == 0x00u,
        "established timings: 640x480@60, 800x600@60, 1024x768@60");
  Check(ed0[38] == 0x81u && ed0[39] == 0x40u && ed0[40] == 0xA9u && ed0[41] == 0xC0u &&
        ed0[42] == 0x01u && ed0[43] == 0x01u,
        "standard timings: 1280x1024@60 (4:3), 1600x900@60 (16:9), the rest unused");
  // 色度块按 EDID 1.3 的布局解码后逐一比对：字节 25 依次放红 x、红 y、绿 x、绿 y
  // 的最低 2 位，字节 26 依次放蓝 x、蓝 y、白 x、白 y 的最低 2 位，字节 27..34
  // 依次放 8 个坐标的高 8 位。
  for (i = 0u; i < 8u; i++) {
    Low = (ed0[(i < 4u) ? 25u : 26u] >> (6u - 2u * (i % 4u))) & 3u;
    Check((((uint32_t)ed0[27u + i] << 2u) | Low) == ChromaExpect[i],
          "chromaticity coordinate %u decodes to %u (sRGB/D65, 1/1024)", i, ChromaExpect[i]);
  }
  for (i = 0u; i < 13u; i++) {
    Check(HasVic(modes, count, VicList0[i]), "VIC %u present in the parsed mode table", VicList0[i]);
  }

  // 第 1 档：另加论坛块、VIC 97/96 与更宽的范围限制。
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(ed1, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && count == 15u,
        "profile 1 parses (15 modes = profile 0 plus 4K60 and 4K50)");
  Check(info.HasRangeLimits == 1u && info.MaxHorzKhz == 136u && info.MaxPixelClockMhz == 600u,
        "profile 1 range limits: 15-136 kHz, pixel clock cap 600 MHz");
  Check(ed1[128 + 2] == 49u, "CTA byte 2 = 49 = 4 + 17 SVDs + 4 blocks (forum block added)");
  Check(ed1[128 + 4] == 0x51u, "profile 1 video data block header: tag 2, 17 SVDs");
  Check(memcmp(&ed1[128 + 5], SvdBytes1, 17u) == 0,
        "SVD bytes are the design VIC list plus 97 and 96 at the end");
  Check(ed1[128 + 22] == 0x23u && ed1[128 + 23] == 0x09u && ed1[128 + 24] == 0x07u && ed1[128 + 25] == 0x07u,
        "profile 1 audio descriptor is also 09 07 07");
  Check(info.HasHdmiVsdb == 1u && info.VsdbMaxTmdsMhz == 340u,
        "profile 1 HDMI vendor block: TMDS cap 340 MHz (the block's encoded maximum)");
  Check(info.HasHfBlock == 1u && info.HfVersion == 1u && info.HfMaxTmdsCharMhz == 600u &&
        info.HfScdcPresent == 1u,
        "HDMI forum block: version 1, TMDS character rate cap 600 MHz, SCDC_Present");
  Check(info.LinkMaxKhz == 600000u && info.LinkWhy == RKG_DISP_EDID_LINK_WHY_FORUM,
        "link max = the forum block's 600 MHz (overrides the VSDB's 340)");
  Check(modes[0].Preferred == 1u && modes[0].Vic == 16u && modes[0].HDisplay == 1920u &&
        modes[0].VDisplay == 1080u && modes[0].ClockKhz == 148500u,
        "profile 1 preferred mode is also 1920x1080 60 Hz");
  Check(memcmp(&ed1[128 + 49], &ed1[54], 18u) == 0, "profile 1 native DTD also repeats the preferred timing");

  // ---- 诊断 replug 的五种 EDID 变体 ----
  // 每个变体：生成成功、两块校验和为 0、RkgDispEdidParseEx 解析通过、按变体逐项核对。
  Section("edid variants");
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_DEFAULT, edv) == -1 &&
        HrxBuildEdidVariant(HRX_EDID_VARIANT_COUNT, edv) == -1 &&
        HrxBuildEdidVariant(1u, 0) == -1,
        "variants 0 (the default profile) and 6 and a NULL output are rejected (-1)");
  for (v = 1u; v < HRX_EDID_VARIANT_COUNT; v++) {
    memset(edv, 0, sizeof(edv));
    Check(HrxBuildEdidVariant(v, edv) == 0, "variant %u builds (0 = success)", v);
    Check(HrxEdidBlockSum(&edv[0]) == 0u && HrxEdidBlockSum(&edv[128]) == 0u,
          "variant %u: both 128-byte block sums are 0 mod 256", v);
    memset(&info, 0, sizeof(info));
    memset(modes, 0, sizeof(modes));
    Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
              RKG_DISP_EDID_OK,
          "variant %u parses via RkgDispEdidParseEx", v);
    Check(HrxEdidParseOk(edv) == 1, "variant %u passes the driver-side EDID self check", v);
  }

  // 变体 1：首选 1280x720p60；第 2 个 DTD 与 CTA 原生 DTD 也按这一份写。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_720P, edv) == 0, "variant 1 (720p) builds");
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && modes[0].Preferred == 1u && modes[0].HDisplay == 1280u &&
            modes[0].VDisplay == 720u && modes[0].ClockKhz == 74250u && modes[0].HTotal == 1650u &&
            modes[0].VTotal == 750u,
        "variant 1 preferred mode is 1280x720 60 Hz (74.25 MHz, 1650x750)");
  Check(memcmp(&edv[54], &ed0[72], 18u) == 0 && memcmp(&edv[128 + 39], &edv[54], 18u) == 0,
        "variant 1: the preferred DTD is the 720p timing, repeated as the CTA native DTD");

  // 变体 2：CTA 头字节 3 的 Y444（bit5）与 Y422（bit4）清 0，基本音频与原生 DTD 数不变。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_NO_YCBCR, edv) == 0, "variant 2 (no YCbCr) builds");
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && info.CtaYcbcr444 == 0u && info.CtaYcbcr422 == 0u &&
            edv[128 + 3] == 0x41u,
        "variant 2: CTA byte 3 = 0x41 (basic audio kept, Y444/Y422 cleared, 1 native DTD)");

  // 变体 3：没有 CTA 扩展块：基础块扩展块数 0、第 1 块全 0；解析器看不到 CTA。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_NO_CTA, edv) == 0, "variant 3 (no CTA) builds");
  Check(edv[126] == 0u, "variant 3: the base block declares 0 extension blocks");
  for (i = 128u; i < 256u; i++) {
    if (edv[i] != 0u) {
      break;
    }
  }
  Check(i == 256u, "variant 3: the second 128-byte block is all 0 (no CTA, no audio)");
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && info.HasCta == 0u,
        "variant 3 parses with no CTA extension (a source sees DVI, no audio)");

  // 变体 4：音频数据块只声明 44.1 kHz。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_SAD441, edv) == 0, "variant 4 (44.1 kHz only) builds");
  Check(edv[128 + 21] == 0x09u && edv[128 + 22] == 0x02u && edv[128 + 23] == 0x07u,
        "variant 4: SAD is LPCM 2 ch, 44.1 kHz only (byte 07 -> 02), 16/20/24 bit kept");

  // 变体 5：视频能力数据块的 QS 位清 0，QY 保持 1。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_QS0, edv) == 0, "variant 5 (QS = 0) builds");
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && info.HasCtaVcdb == 1u && info.CtaQy == 1u && info.CtaQs == 0u &&
            edv[128 + 38] == 0x80u,
        "variant 5: video capability byte is 0x80 (QY 1, QS 0)");
}

// =====================================================================================================================
// =====================================================================================================================
// HRX-CAP-CTRL-SIG：锁定条件、时序与色彩格式的解析
// =====================================================================================================================
// 一次输入的构造：把有效宽高、同步宽、前沿与后沿、TMDS 时钟、色彩格式与位深、AVI 信息帧的
// 三个字段换算成寄存器读数。
typedef struct {
    uint32_t Width;        // 有效宽
    uint32_t Height;       // 有效高（隔行时是帧高，寄存器里是场高）
    uint32_t Interlaced;   // 1 = 隔行
    uint32_t HSync;        // 行同步宽
    uint32_t VSync;        // 场同步宽
    uint32_t HFront;       // 行前沿
    uint32_t VFront;       // 场前沿
    uint32_t HBack;        // 行后沿
    uint32_t VBack;        // 场后沿
    uint32_t TmdsFreq;     // CMU_TMDSQPCLK_FREQ，单位 4 kHz
    uint32_t DepthCode;    // DMA_STATUS11[6:3]
    uint32_t Format;       // DMA_STATUS11[2:0]
    uint32_t Dvi;          // 1 = DVI 模式
    uint32_t AviValid;     // 1 = 收到了 AVI 信息帧（版本与长度都对）
    uint32_t RgbRange;     // AVI 数据字节 2 的 [3:2]
    uint32_t YRange;       // AVI 数据字节 4 的 [7:6]
    uint32_t Vic;          // AVI 数据字节 3 的 [6:0]
} SignalInput;

// 由输入构造一次原始读数。行总长、场总长按"有效 + 同步 + 前沿 + 后沿"算出；
// 4:2:0 时原始寄存器记的是字符（半个亮度样本）单位，总长、行同步与行后沿是 RGB 同分辨率的
// 一半，驱动按 4:2:0 乘 2 换回亮度样本单位。依据：两份 Linux 驱动在 4:2:0 时只把行总长、
// 行同步与行后沿乘 2，有效宽不乘 2
// （参考厂商 snps_hdmirx.c 与 rk_hdmirx.c 的实现）。
// 输入由解码结果反推，不是开发板读数。
// AVI 的三个包寄存器：版本与长度对得上才是收到了 AVI 信息帧；包体里留着上一次收到的值
// （VIC 等）在信息帧缺失时仍按缺省处理。收到时 PB1 的 Y 写成输入的色彩格式（两者同编码），PB0 写成使
// 校验和为 0 的值（驱动校验和不为 0 时不用这一份）；C 与 EC 为 0（无数据），色度按高取缺省值。
static void
BuildRaw (const SignalInput *In, HRX_SIGNAL_RAW *Raw)
{
  uint32_t htotal, vtotal, vact, hsync, hback;

  memset (Raw, 0, sizeof (*Raw));
  Raw->MainUnitStatus = HRX_CTRL_TMDSVALID_STABLE_MASK;
  Raw->DmaStatus10 = HRX_CTRL_HDMIRX_LOCK_MASK;
  Raw->CmuStatus = HRX_CTRL_TMDSQPCLK_LOCKED_MASK;
  Raw->CmuTmdsQpClkFreq = In->TmdsFreq;
  vact = In->Interlaced ? In->Height / 2u : In->Height;
  htotal = In->Width + In->HSync + In->HFront + In->HBack;
  vtotal = vact + In->VSync + In->VFront + In->VBack;
  hsync = In->HSync;
  hback = In->HBack;
  if (In->Format == HRX_COLOR_FMT_420) {
    // 4:2:0：总长、行同步与行后沿在寄存器里是字符单位，是亮度样本单位的一半。
    htotal /= 2u;
    hsync /= 2u;
    hback /= 2u;
  }
  Raw->DmaStatus2 = (In->Width << 16) | vact;
  Raw->DmaStatus3 = (htotal << 16) | vtotal;
  Raw->DmaStatus4 = (hsync << 16) | In->VSync;
  Raw->DmaStatus5 = (hback << 16) | In->VBack;
  Raw->DmaStatus11 = (In->Interlaced ? (1u << HRX_CTRL_DMA_STATUS_INTERLACED_BIT) : 0u) |
                     (In->DepthCode << HRX_CTRL_DMA_STATUS_DEPTH_SHIFT) | In->Format;
  Raw->DeframerStatus = In->Dvi ? 0u : 0x70u;
  if (In->AviValid) {
    Raw->AviPh2_1 = HRX_AVIIF_VERSION | (HRX_AVIIF_LENGTH << 8);
  }
  Raw->AviPb3_0 = In->RgbRange << HRX_CTRL_AVIIF_RGB_RANGE_SHIFT;
  Raw->AviPb7_4 = (In->Vic & HRX_CTRL_AVIIF_VIC_MASK) |
                  (In->YRange << HRX_CTRL_AVIIF_Y_RANGE_SHIFT);
  Raw->ScdcRegbankStatus1 = 0u;
  if (In->AviValid) {
    Raw->AviPb3_0 |= (In->Format & 3u) << 13;   // PB1 的 [6:5]：Y
    Raw->AviPb3_0 |= (0x100u - HrxAviChecksum (Raw)) & 0xFFu;
  }
}

// 1920×1080 59.94 Hz：由解码结果反推的输入，不是开发板读数。
// 依据：开发板那次锁定的解码结果——1920x1080p59.94、
// 总长 2200x1125、行前沿 88、行同步 44、行后沿 148、场前沿 4、场同步 5，两个同步极性都为负；
// 像素时钟 148,356,000 Hz 是同一条解码结果里的读数。TMDS 时钟寄存器以 4 kHz 为单位：
// 148,356,000 ÷ 4000 = 37089。位深编码 4 是 24 位。
static const SignalInput Sig1080p5994 = {
  1920u, 1080u, 0u, 44u, 5u, 88u, 4u, 148u, 36u,
  37089u, 4u, HRX_COLOR_FMT_RGB, 0u, 1u, HRX_RANGE_LIMITED, HRX_RANGE_LIMITED, 16u
};

// 3840×2160 30 Hz：同一规则构造的反推值。TMDS 时钟 297,000,000 Hz（74250 × 4000），
// 总长 4400×2250，帧率 30 Hz。
static const SignalInput Sig4k30 = {
  3840u, 2160u, 0u, 44u, 4u, 88u, 4u, 428u, 82u,
  74250u, 4u, HRX_COLOR_FMT_RGB, 0u, 1u, HRX_RANGE_FULL, HRX_RANGE_LIMITED, 93u
};

// 1280×720 60 Hz：反推值。74.25 MHz 在 4 kHz 为单位的寄存器里表示不了（18562.5），
// 取 18562（74,248,000 Hz），因此帧率是 148496/2475 Hz 而不是整 60。
static const SignalInput Sig720p60 = {
  1280u, 720u, 0u, 40u, 5u, 110u, 5u, 220u, 20u,
  18562u, 4u, HRX_COLOR_FMT_RGB, 0u, 1u, HRX_RANGE_DEFAULT, HRX_RANGE_DEFAULT, 4u
};

// 720×480 59.94 Hz：反推值。TMDS 时钟 27,000,000 Hz（6750 × 4000），总长 858×525，
// 帧率 60000/1001 Hz。高小于 720，色度标准是 BT.601。色彩格式取 4:2:2。
static const SignalInput Sig480p5994 = {
  720u, 480u, 0u, 62u, 6u, 16u, 10u, 60u, 29u,
  6750u, 4u, HRX_COLOR_FMT_422, 0u, 1u, HRX_RANGE_DEFAULT, HRX_RANGE_LIMITED, 18u
};

// 1920×1080i：反推值。隔行时寄存器里的有效高是场高 540，场总长 563；
// TMDS 时钟取 74,248,000 Hz（同 720p60 的 4 kHz 取整）。
static const SignalInput Sig1080i = {
  1920u, 1080u, 1u, 44u, 5u, 88u, 4u, 148u, 14u,
  18562u, 4u, HRX_COLOR_FMT_RGB, 0u, 1u, HRX_RANGE_LIMITED, HRX_RANGE_LIMITED, 20u
};

// 改一项之后的输入是否被合理性检查拒绝。
static int
TimingRejected (SignalInput In)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;

  BuildRaw (&In, &raw);
  HrxSignalDecode (&raw, &sig);
  return HrxSignalTimingValid (&sig) ? 0 : 1;
}

// =====================================================================================================================
// 三个锁定条件
// =====================================================================================================================
static void
TestSignalLock (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_LOCK_CONDITION lock;

  Section ("signal lock");
  BuildRaw (&Sig1080p5994, &raw);
  HrxSignalLockCondition (&raw, &lock);
  Check (lock.TmdsValidStable == 1u && lock.DmaLock == 1u && lock.TmdsClockLocked == 1u && lock.All == 1u,
         "MAINUNIT_STATUS bit1, DMA_STATUS10 bit3 and CMU_STATUS bit4 all set -> locked");
  raw.MainUnitStatus = 0u;
  HrxSignalLockCondition (&raw, &lock);
  Check (lock.TmdsValidStable == 0u && lock.DmaLock == 1u && lock.TmdsClockLocked == 1u && lock.All == 0u,
         "MAINUNIT_STATUS bit1 clear -> not locked");
  raw.MainUnitStatus = HRX_CTRL_TMDSVALID_STABLE_MASK;
  raw.DmaStatus10 = 0u;
  HrxSignalLockCondition (&raw, &lock);
  Check (lock.DmaLock == 0u && lock.TmdsValidStable == 1u && lock.TmdsClockLocked == 1u && lock.All == 0u,
         "DMA_STATUS10 bit3 clear -> not locked");
  raw.DmaStatus10 = HRX_CTRL_HDMIRX_LOCK_MASK;
  raw.CmuStatus = 0u;
  HrxSignalLockCondition (&raw, &lock);
  Check (lock.TmdsClockLocked == 0u && lock.TmdsValidStable == 1u && lock.DmaLock == 1u && lock.All == 0u,
         "CMU_STATUS bit4 clear -> not locked");
}

// =====================================================================================================================
// 开发板实测的原始读数：同一路 1920x1080 信号源，诊断路径一次、信号线程两次；另有两份
// 1280x720p60 的读数。时序、锁定后的比较与 PHY 失败几组都用这几份输入（读数原样抄自
// hrxdiag signal 的 raw reads）。
// =====================================================================================================================

// 开发板实测：诊断路径 power on → edid write 0 → hpd on → phy，5 秒后读。
static const HRX_SIGNAL_RAW BoardRawDiag = {
  0x00000002u, 0x0000001Cu, 0x10000051u, 0x00009106u, 0x07800438u, 0x08980465u, 0x00300005u,
  0x00940024u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x082000F7u, 0x00004010u, 0x00000000u
};
// 开发板实测：信号线程管理时的读数（行同步宽 0x2C，其余与诊断路径相同）。
static const HRX_SIGNAL_RAW BoardRawThread = {
  0x00000002u, 0x0000001Cu, 0x10000051u, 0x00009106u, 0x07800438u, 0x08980465u, 0x002C0005u,
  0x00940024u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x082000F7u, 0x00004010u, 0x00000000u
};
// 开发板实测：信号线程管理时的另一份读数（TMDS 时钟 0x90E0，DMA_STATUS11 为 0x00222220）。
static const HRX_SIGNAL_RAW BoardRawThread2 = {
  0x00000002u, 0x0000001Cu, 0x10000051u, 0x000090E0u, 0x07800438u, 0x08980465u, 0x00300005u,
  0x00940024u, 0x00222220u, 0x00000011u, 0x00000D02u, 0x082000F7u, 0x00004010u, 0x00000000u
};
// 开发板实测：1280x720p60 信号源，信号线程的两份读数。行总长（DMA_STATUS3 的高 16 位）在
// 0x0674 与 0x0670（1652 与 1648）之间交替，标准值是 1650；TMDS 时钟 0x4882 与 0x4883。
static const HRX_SIGNAL_RAW BoardRaw720a = {
  0x00000002u, 0x00000018u, 0x10000051u, 0x00004882u, 0x050002D0u, 0x067402EEu, 0x002C0005u,
  0x00DC0014u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x0828102Bu, 0x00000004u, 0x00000000u
};
static const HRX_SIGNAL_RAW BoardRaw720b = {
  0x00000002u, 0x00000018u, 0x10000051u, 0x00004883u, 0x050002D0u, 0x067002EEu, 0x00280005u,
  0x00DC0014u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x0828102Bu, 0x00000004u, 0x00000000u
};

// =====================================================================================================================
// 时序：1920×1080 59.94、3840×2160 30、1280×720 60、720×480 59.94（BT.601）、1080i 隔行
// =====================================================================================================================
static void
TestSignalTiming (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;

  Section ("signal timing");

  BuildRaw (&Sig1080p5994, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Locked == 1u && sig.Width == 1920u && sig.Height == 1080u && sig.Interlaced == 0u,
         "1080p59.94: 1920x1080 progressive, locked");
  Check (sig.HTotal == 2200u && sig.VTotal == 1125u && sig.HSync == 44u && sig.VSync == 5u &&
         sig.HFrontPorch == 88u && sig.VFrontPorch == 4u && sig.HBackPorch == 148u && sig.VBackPorch == 36u,
         "1080p59.94: totals 2200x1125, sync 44/5, front porch 88/4, back porch 148/36");
  Check (sig.PixelClock == 148356000ull,
         "1080p59.94: pixel clock 148356000 Hz (TMDS 37089 x 4000 x 24 / 24)");
  Check (sig.FrameNum == 16484ull && sig.FrameDen == 275ull,
         "1080p59.94: frame rate 16484/275 Hz (reduced from 148356000 / 2475000)");
  Check (sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.BitDepth == 24u &&
         sig.QuantRange == HRX_RANGE_LIMITED && sig.ChromaStandard == HRX_CHROMA_BT709,
         "1080p59.94: RGB 24-bit, limited range, BT.709 (height 1080)");
  Check (sig.Vic == 16u && sig.DviMode == 0u && sig.TmdsRatio40 == 0u,
         "1080p59.94: VIC 16, HDMI, 1/1 TMDS clock ratio");

  BuildRaw (&Sig4k30, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Width == 3840u && sig.Height == 2160u && sig.Interlaced == 0u &&
         sig.HTotal == 4400u && sig.VTotal == 2250u,
         "4K30: 3840x2160 progressive, totals 4400x2250");
  Check (sig.PixelClock == 297000000ull && sig.FrameNum == 30ull && sig.FrameDen == 1ull,
         "4K30: pixel clock 297000000 Hz, frame rate 30/1 Hz");
  Check (sig.QuantRange == HRX_RANGE_FULL && sig.ChromaStandard == HRX_CHROMA_BT709 && sig.Vic == 93u,
         "4K30: full range (AVI says so), BT.709, VIC 93");

  BuildRaw (&Sig720p60, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Width == 1280u && sig.Height == 720u && sig.HTotal == 1650u && sig.VTotal == 750u,
         "720p60: 1280x720, totals 1650x750");
  Check (sig.PixelClock == 74248000ull,
         "720p60: pixel clock 74248000 Hz (18562 x 4000; 74.25 MHz is not representable)");
  Check (sig.FrameNum == 148496ull && sig.FrameDen == 2475ull,
         "720p60: frame rate 148496/2475 Hz (the 4 kHz granularity keeps it off 60.000)");
  Check (sig.QuantRange == HRX_RANGE_LIMITED,
         "720p60: AVI range is the default value, VIC 4 -> limited range");
  Check (sig.ChromaStandard == HRX_CHROMA_BT709,
         "720p60: height 720 is not below 720 -> BT.709");

  BuildRaw (&Sig480p5994, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Width == 720u && sig.Height == 480u && sig.HTotal == 858u && sig.VTotal == 525u,
         "480p59.94: 720x480, totals 858x525");
  Check (sig.PixelClock == 27000000ull && sig.FrameNum == 60000ull && sig.FrameDen == 1001ull,
         "480p59.94: pixel clock 27000000 Hz, frame rate 60000/1001 Hz");
  Check (sig.ColorFormat == HRX_COLOR_FMT_422 && sig.QuantRange == HRX_RANGE_LIMITED,
         "480p59.94: 4:2:2, limited range (AVI YCbCr range)");
  Check (sig.ChromaStandard == HRX_CHROMA_BT601,
         "480p59.94: height 480 is below 720 -> BT.601");

  BuildRaw (&Sig1080i, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Interlaced == 1u && sig.Width == 1920u && sig.Height == 1080u,
         "1080i: interlaced, 1920x1080 (field height 540 doubled)");
  Check (sig.HTotal == 2200u && sig.VTotal == 563u && sig.VSync == 5u && sig.VFrontPorch == 4u,
         "1080i: totals 2200x563 per field, vertical sync 5, vertical front porch 4");
  Check (sig.PixelClock == 74248000ull && sig.FrameNum == 371240ull && sig.FrameDen == 6193ull,
         "1080i: pixel clock 74248000 Hz, frame rate 371240/6193 Hz");
  Check (sig.ChromaStandard == HRX_CHROMA_BT709 && sig.Vic == 20u,
         "1080i: BT.709 (height 1080), VIC 20");

  // 前沿：前沿 = 总长 − 有效 − 同步 − 后沿，总长小于三项之和时按 0 计（无符号直接相减会下溢成
  // 约 42.9 亿的读数）。开发板实测的四份读数解码后前沿不变、合理性检查通过。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.HFrontPorch == 84u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "board 1080p (diag path): front porch 84 / 4, the timing check passes");
  HrxSignalDecode (&BoardRawThread, &sig);
  Check (sig.HFrontPorch == 88u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "board 1080p (signal thread): front porch 88 / 4, the timing check passes");
  HrxSignalDecode (&BoardRaw720a, &sig);
  Check (sig.HFrontPorch == 108u && sig.VFrontPorch == 5u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "board 720p (h total 1652): front porch 108 / 5, the timing check passes");
  HrxSignalDecode (&BoardRaw720b, &sig);
  Check (sig.HFrontPorch == 108u && sig.VFrontPorch == 5u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "board 720p (h total 1648): front porch 108 / 5, the timing check passes");

  // 总长偏小的读数：开发板上没有采到过，以下五行是以开发板实测的 1080p 读数为底改一个寄存器
  // 构造的设想值，期望值按修法算出。合理性检查照旧判前沿为 0 不合格（HFRONT / VFRONT）。
  raw = BoardRawThread;
  raw.DmaStatus3 = 0x07D00465u;                 // 行总长 2000 < 1920 + 44 + 148
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 0u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_HFRONT,
         "h total 2000 below active + sync + back porch: h front 0 (was 4294967184), HFRONT");
  raw = BoardRawThread;
  raw.DmaStatus3 = 0x08980400u;                 // 场总长 1024 < 1080 + 5 + 36
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 88u && sig.VFrontPorch == 0u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_VFRONT,
         "v total 1024 below active + sync + back porch: v front 0 (was 4294967199), VFRONT");
  raw = BoardRawThread;
  raw.DmaStatus3 = 0x08400465u;                 // 行总长 2112 = 1920 + 44 + 148
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 0u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_HFRONT,
         "h total equal to active + sync + back porch: h front 0, HFRONT");
  raw = BoardRawThread;                         // 4:2:0：行总长、同步与后沿乘 2 后为 2200、44、148
  raw.DmaStatus11 = 0x01111023u;
  raw.DmaStatus3 = 0x044C0465u;
  raw.DmaStatus4 = 0x00160005u;
  raw.DmaStatus5 = 0x004A0024u;
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 88u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "4:2:0 with h total, sync and back porch doubled: front porch 88 / 4, the timing check passes");
  raw.DmaStatus3 = 0x03E80465u;                 // 4:2:0，乘 2 后行总长 2000 < 1920 + 44 + 148
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 0u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_HFRONT,
         "4:2:0 h total 2000 after doubling: h front 0 (was 4294967184), HFRONT");
}

// =====================================================================================================================
// 色彩格式：四种格式、AVI 缺失与缺省值、DVI 模式
// =====================================================================================================================
static void
TestSignalColor (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;
  SignalInput in;

  Section ("signal color");

  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_RGB;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.PixelClock == 148356000ull && sig.HTotal == 2200u,
         "RGB: format 0, pixel clock and totals unchanged");

  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_422;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_422 && sig.PixelClock == 148356000ull && sig.HTotal == 2200u,
         "4:2:2: format 1, pixel clock and totals unchanged");

  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_444;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_444 && sig.PixelClock == 148356000ull && sig.HTotal == 2200u,
         "4:4:4: format 2, pixel clock and totals unchanged");

  // 4:2:0：TMDS 时钟是同分辨率 RGB 的一半（74.25 MHz，寄存器以 4 kHz 为单位，取 18562
  // 即 74,248,000 Hz；74.25 MHz 在这个单位下表示不了），时序寄存器记的是字符单位。
  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_420;
  in.TmdsFreq = 18562u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_420 && sig.PixelClock == 148496000ull && sig.HTotal == 2200u &&
         sig.HSync == 44u && sig.HBackPorch == 148u && sig.HFrontPorch == 88u,
         "4:2:0: format 3, char-unit registers doubled back to the RGB totals, pixel clock 148496000 Hz");
  Check (sig.FrameNum == 148496ull && sig.FrameDen == 2475ull,
         "4:2:0: frame rate 148496/2475 Hz (60 Hz as far as the 4 kHz TMDS clock register allows)");

  in = Sig1080p5994;
  in.DepthCode = 5u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.BitDepth == 30u && sig.PixelClock == 118684800ull,
         "depth code 5 -> 30 bits, pixel clock 148356000 x 24 / 30");

  // AVI 信息帧缺失：版本与长度都不对，寄存器里的值当作没有信息帧。
  in = Sig1080p5994;
  in.AviValid = 0u;
  in.Vic = 0u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_FULL,
         "AVI missing and VIC 0 -> full range for RGB");
  in.Vic = 16u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_LIMITED,
         "AVI missing and VIC 16 -> limited range for RGB");

  // AVI 信息帧在但量化范围是缺省值：同样按 VIC 决定。
  in = Sig1080p5994;
  in.RgbRange = HRX_RANGE_DEFAULT;
  in.Vic = 16u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_LIMITED,
         "AVI range is the default value and VIC 16 -> limited range");
  in.Vic = 1u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_FULL,
         "AVI range is the default value and VIC 1 -> full range");

  // YCbCr：AVI 缺失或为缺省值时一律有限范围。
  in = Sig480p5994;
  in.AviValid = 0u;
  in.YRange = HRX_RANGE_DEFAULT;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_422 && sig.QuantRange == HRX_RANGE_LIMITED,
         "YCbCr with the AVI missing -> limited range");
  in.YRange = HRX_RANGE_FULL;
  in.AviValid = 1u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_FULL,
         "YCbCr with the AVI saying full range -> full range");

  // DVI 模式：没有 AVI 信息帧，RGB 按全范围。
  in = Sig1080p5994;
  in.Dvi = 1u;
  in.AviValid = 0u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.DviMode == 1u && sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.QuantRange == HRX_RANGE_FULL,
         "DVI mode (DEFRAMER_STATUS[6:4] = 0): RGB full range, no AVI info frame");

  // TMDS 1/40 时钟比取自 SCDC_REGBANK_STATUS1 bit1。
  BuildRaw (&Sig1080p5994, &raw);
  raw.ScdcRegbankStatus1 = HRX_CTRL_SCDC_TMDS_RATIO;
  HrxSignalDecode (&raw, &sig);
  Check (sig.TmdsRatio40 == 1u, "SCDC_REGBANK_STATUS1 bit1 set -> TMDS 1/40 clock ratio");
}

// =====================================================================================================================
// 合理性检查：每条规则各一个不通过的输入
// =====================================================================================================================
static void
TestSignalTimingValid (void)
{
  SignalInput in;

  Section ("signal sanity");

  Check (!TimingRejected (Sig1080p5994), "the 1080p59.94 input passes the sanity check");

  in = Sig1080p5994; in.Width = 99u;
  Check (TimingRejected (in), "width 99 (< 100) is rejected");
  in = Sig1080p5994; in.Width = 5001u;
  Check (TimingRejected (in), "width 5001 (> 5000) is rejected");
  in = Sig1080p5994; in.Height = 99u;
  Check (TimingRejected (in), "height 99 (< 100) is rejected");
  in = Sig1080p5994; in.Height = 5001u;
  Check (TimingRejected (in), "height 5001 (> 5000) is rejected");
  in = Sig1080p5994; in.HSync = 0u;
  Check (TimingRejected (in), "horizontal sync 0 is rejected");
  in = Sig1080p5994; in.HSync = 201u;
  Check (TimingRejected (in), "horizontal sync 201 (> 200) is rejected");
  in = Sig1080p5994; in.VSync = 0u;
  Check (TimingRejected (in), "vertical sync 0 is rejected");
  in = Sig1080p5994; in.VSync = 101u;
  Check (TimingRejected (in), "vertical sync 101 (> 100) is rejected");
  in = Sig1080p5994; in.HBack = 0u;
  Check (TimingRejected (in), "horizontal back porch 0 is rejected");
  in = Sig1080p5994; in.HBack = 3001u;
  Check (TimingRejected (in), "horizontal back porch 3001 (> 3000) is rejected");
  in = Sig1080p5994; in.VBack = 0u;
  Check (TimingRejected (in), "vertical back porch 0 is rejected");
  in = Sig1080p5994; in.VBack = 3001u;
  Check (TimingRejected (in), "vertical back porch 3001 (> 3000) is rejected");
  in = Sig1080p5994; in.HFront = 0u;
  Check (TimingRejected (in), "horizontal front porch 0 is rejected");
  in = Sig1080p5994; in.HFront = 3001u;
  Check (TimingRejected (in), "horizontal front porch 3001 (> 3000) is rejected");
  in = Sig1080p5994; in.VFront = 0u;
  Check (TimingRejected (in), "vertical front porch 0 is rejected");
  in = Sig1080p5994; in.VFront = 3001u;
  Check (TimingRejected (in), "vertical front porch 3001 (> 3000) is rejected");
}

// =====================================================================================================================
// "不支持"：宽大于 4096、高大于 2160、像素时钟在 20～600 MHz 之外
// =====================================================================================================================
static void
TestSignalUnsupported (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;
  SignalInput in;

  Section ("signal unsupported");

  in = Sig1080p5994;
  in.Width = 4097u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_WIDTH,
         "width 4097 (> 4096) -> unsupported (width)");
  in.Width = 4096u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "width 4096 is within the limit");

  in = Sig1080p5994;
  in.Height = 2161u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_HEIGHT,
         "height 2161 (> 2160) -> unsupported (height)");
  in.Height = 2160u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "height 2160 is within the limit");

  in = Sig1080p5994;
  in.TmdsFreq = 4999u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.PixelClock == 19996000ull && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_PIXEL_CLOCK,
         "pixel clock 19996000 Hz (< 20 MHz) -> unsupported (pixel clock)");
  in.TmdsFreq = 5000u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.PixelClock == 20000000ull && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "pixel clock 20000000 Hz is within the limit");
  in.TmdsFreq = 150001u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.PixelClock == 600004000ull && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_PIXEL_CLOCK,
         "pixel clock 600004000 Hz (> 600 MHz) -> unsupported (pixel clock)");
  in.TmdsFreq = 150000u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.PixelClock == 600000000ull && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "pixel clock 600000000 Hz is within the limit");

  // 两处"不支持"共用一套原因码：HrxSignalUnsupported 含帧布局的各项，HrxFrameLayoutCompute 对布局的各项给出
  // 同一个码；EOTF 与色度只由 HrxSignalUnsupported 判，不影响布局。底是开发板实测的 1080p 读数（BoardRawDiag）。
  {
    HRX_SIGNAL base, s;
    HRX_FRAME_LAYOUT lay;
    uint32_t r;
    int named = 1;

    HrxSignalDecode (&BoardRawDiag, &base);
    Check (HrxSignalUnsupported (&base) == HRX_UNSUPPORTED_NONE &&
           HrxFrameLayoutCompute (&base, &lay) == HRX_UNSUPPORTED_NONE,
           "board 1080p: both checks give NONE");
    s = base;
    s.Width = 1921u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_SIZE_PARITY && HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_SIZE_PARITY &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_SIZE_PARITY) == 1921u,
           "odd width 1921: both give size_parity, value 1921");
    s = base;
    s.Height = 1079u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_SIZE_PARITY && HrxUnsupportedValue (&s, HRX_UNSUPPORTED_SIZE_PARITY) == 1079u,
           "odd height 1079: size_parity, value 1079 (the odd side)");
    s = base;
    s.BitDepth = 36u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_BIT_DEPTH && HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_BIT_DEPTH &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_BIT_DEPTH) == 36u,
           "36-bit: both give bit_depth, value 36");
    s = base;
    s.ColorFormat = 4u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_COLOR_FORMAT &&
           HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_COLOR_FORMAT &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_COLOR_FORMAT) == 4u,
           "color format 4 (reserved): both give color_format, value 4");
    s = base;
    s.Eotf = HRX_EOTF_HLG;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_HDR && HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_NONE &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_HDR) == HRX_EOTF_HLG,
           "EOTF HLG: the signal check gives eotf 3, the frame layout is still computable");
    s = base;
    s.Width = 4098u;
    s.BitDepth = 30u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_WIDTH && HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_WIDTH,
           "width 4098 and 30-bit: width is judged first by both");
    s = base;
    s.Locked = 0u;
    Check (HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_NOT_LOCKED &&
           strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_NOT_LOCKED), "locked") == 0 &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_NOT_LOCKED) == 0u,
           "not locked: the frame layout gives 'locked' (value 0)");
    for (r = 0u; r < HRX_UNSUPPORTED_COUNT; r++) {
      if (strcmp (HrxUnsupportedName (r), "unknown") == 0) {
        named = 0;
      }
    }
    Check (named != 0 && strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_COUNT), "unknown") == 0 &&
           strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_PIXEL_CLOCK), "pixel_clock") == 0,
           "every reason code has a field name; out-of-range codes give 'unknown'");
  }
}

// =====================================================================================================================
// 信号源属性（hrx_calc.h 的 HrxSignalSourceDecode）与交叉核对（HrxSignalCrossCheck）
// =====================================================================================================================
// 开发板实测：1920x1080p60 RGB 信号源，hrxdiag signal 的 14 个原始读数（先后两次读取相同）。AVI 的 PB0～PB4
// 是 1F 10 28 08 10：Y 0（RGB）、C 0、EC 0、Q 2（全范围）、VIC 16，校验和为 0。其后 16 个寄存器（AVI 的
// PB8～PB27、Audio 与 DRM 信息帧、HDCP、字符误码与解扰）开发板上还没有读过，取 0。
static const HRX_SIGNAL_RAW BoardRawSig1080 = {
  0x00000002u, 0x0000001Cu, 0x10000051u, 0x00009106u, 0x07800438u, 0x08980465u, 0x00300005u,
  0x00940024u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x0828101Fu, 0x00000010u, 0x00000000u
};

// 写 AVI 的第 N 个包体字节（PB0～PB27）。
static void
SetAviPb (HRX_SIGNAL_RAW *Raw, uint32_t N, uint32_t Value)
{
  uint32_t *word;
  uint32_t shift = 8u * (N % 4u);

  switch (N / 4u) {
  case 0u: word = &Raw->AviPb3_0; break;
  case 1u: word = &Raw->AviPb7_4; break;
  case 2u: word = &Raw->AviPb11_8; break;
  case 3u: word = &Raw->AviPb15_12; break;
  case 4u: word = &Raw->AviPb19_16; break;
  case 5u: word = &Raw->AviPb23_20; break;
  default: word = &Raw->AviPb27_24; break;
  }
  *word = (*word & ~(0xFFu << shift)) | ((Value & 0xFFu) << shift);
}

// 重算 PB0，使 AVI 的校验和为 0。
static void
FixAviChecksum (HRX_SIGNAL_RAW *Raw)
{
  SetAviPb (Raw, 0u, 0u);
  SetAviPb (Raw, 0u, (0x100u - HrxAviChecksum (Raw)) & 0xFFu);
}

// 写 Audio 信息帧：版本 1、长度 10，PB1 = 编码类型 << 4 | 声道码，PB2 = 采样率码 << 2 | 样本位数码，PB4 = 声道分配。
static void
SetAudIf (HRX_SIGNAL_RAW *Raw, uint32_t Coding, uint32_t ChannelCode, uint32_t RateCode, uint32_t SizeCode,
          uint32_t Allocation)
{
  Raw->AudPh2_1 = HRX_AUDIF_VERSION | (HRX_AUDIF_LENGTH << 8);
  Raw->AudPb3_0 = (((Coding << 4) | ChannelCode) << 8) | (((RateCode << 2) | SizeCode) << 16);
  Raw->AudPb7_4 = Allocation;
}

// 解码一份读数并交叉核对（ACR 求出的采样率给 AcrRate）。
static void
DecodeAndCheck (const HRX_SIGNAL_RAW *Raw, uint32_t AcrRate, HRX_SIGNAL *Sig, HRX_SIGNAL_SOURCE *Src,
                HRX_SIG_XCHK *Xchk)
{
  HrxSignalDecode (Raw, Sig);
  HrxSignalSourceDecode (Raw, Src);
  HrxSignalCrossCheck (Sig, Src, AcrRate, Xchk);
}

static void
TestSignalSource (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;
  HRX_SIGNAL_SOURCE src;
  HRX_SIG_XCHK x;
  RKG_DISP_EDID_MODE mode;
  uint32_t i, vic, found, same;

  Section ("signal source");

  // 开发板实测（BoardRawSig1080）：AVI 版本 2、长度 13、校验和 0，字段按 PB1～PB5 解出。
  DecodeAndCheck (&BoardRawSig1080, 0u, &sig, &src, &x);
  Check (HrxAviChecksum (&BoardRawSig1080) == 0u && HrxAviUsable (&BoardRawSig1080) == 1u &&
         src.AviState == HRX_IF_DECODED && src.AviVersion == 2u && src.AviLength == 13u && src.AviChecksum == 0u,
         "board 1080p (AVI PB0..PB4 1F 10 28 08 10): version 2, length 13, checksum 0 -> decoded");
  Check (src.AviY == 0u && src.AviC == 0u && src.AviEc == 0u && src.AviQ == HRX_RANGE_FULL && src.AviVic == 16u &&
         src.AviYq == 0u && src.AviCn == 0u && src.AviPr == 0u,
         "board 1080p: Y 0 (RGB), C 0, EC 0, Q 2 (full), VIC 16, YQ 0, CN 0, PR 0");
  Check (sig.Locked == 1u && sig.Width == 1920u && sig.Height == 1080u && sig.PixelClock == 148504000ull &&
         sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.QuantRange == HRX_RANGE_FULL &&
         sig.ChromaStandard == HRX_CHROMA_BT709 && sig.Eotf == HRX_EOTF_SDR && sig.AviVersion == 2u &&
         sig.Vic == 16u,
         "board 1080p: 1920x1080, 148504 kHz, RGB full range, BT.709 (RGB by height), EOTF SDR, AVI version 2");
  Check (x.Mismatch == 0u && x.Mask == 0u && x.VicCheck == HRX_VIC_CHECK_DONE && x.AudioNotPcm == 0u &&
         HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "board 1080p: VIC 16 agrees with 1920x1080, 2200x1125 and 148504 kHz; no mismatch; supported");
  Check (src.AudState == HRX_IF_ABSENT && src.DrmState == HRX_IF_ABSENT && src.Hdcp14 == HRX_HDCP14_OFF &&
         src.Hdcp2Selected == 0u && src.Hdcp2Decrypted == 0u && HrxHdcpActive (&src) == 0u &&
         src.CedCh0 == 0u && src.CedCh1 == 0u && src.CedCh2 == 0u && src.Scrambled == 0u &&
         src.DescramblerSync == 0u,
         "board 1080p (the 16 new registers read 0): audio and DRM info frames absent, HDCP off, no errors");

  // 开发板实测的另外三份读数：BoardRawDiag（1080p，AVI F7 00 20 08 10 40）与 720p 的两份（AVI 2B 10 28 08 04）。
  // 720p 的行总长在 1652 与 1648 之间交替（标准 1650），在 1% 的容差内，不算不一致。
  DecodeAndCheck (&BoardRawDiag, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_DECODED && src.AviVic == 16u && src.AviYq == 1u && x.Mismatch == 0u &&
         x.VicCheck == HRX_VIC_CHECK_DONE,
         "board 1080p (diag path): checksum 0, VIC 16 agrees, no mismatch");
  DecodeAndCheck (&BoardRaw720a, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_DECODED && src.AviVic == 4u && sig.HTotal == 1652u && sig.PixelClock == 74248000ull &&
         x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_DONE,
         "board 720p (h total 1652, 74248 kHz): VIC 4 agrees within the 1% total tolerance");
  DecodeAndCheck (&BoardRaw720b, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_DECODED && src.AviVic == 4u && sig.HTotal == 1648u && x.Mismatch == 0u,
         "board 720p (h total 1648, 74252 kHz): VIC 4 agrees");

  // VIC 表与 driver/dispout_edid.c 的表逐档相同（同一张 Linux 表抄出），档数也相同。
  same = 1u;
  for (i = 0u; i < (uint32_t)HRX_VIC_TIMING_COUNT; i++) {
    const HRX_VIC_TIMING *t = &HrxVicTimings[i];

    if (RkgDispEdidModeFromVic (t->Vic, &mode) == 0 || mode.HDisplay != t->HActive || mode.HTotal != t->HTotal ||
        mode.VDisplay != t->VActive || mode.VTotal != t->VTotal || mode.ClockKhz != t->ClockKhz ||
        mode.Interlaced != t->Interlaced || HrxVicLookup (t->Vic) != t) {
      same = 0u;
    }
  }
  found = 0u;
  for (vic = 1u; vic < 256u; vic++) {
    if (RkgDispEdidModeFromVic (vic, &mode) != 0) {
      found++;
    }
  }
  Check (same == 1u && found == (uint32_t)HRX_VIC_TIMING_COUNT && HRX_VIC_TIMING_COUNT == 100u,
         "the VIC table (100 entries) matches driver/dispout_edid.c entry by entry");

  // 尚未在开发板上读过的寄存器：按头文件把"看码流""无数据""保留"一类的取值各输入一遍。
  raw = BoardRawSig1080;
  SetAudIf (&raw, HRX_AUD_CODING_STREAM, 0u, 0u, 0u, 0u);
  HrxSignalSourceDecode (&raw, &src);
  Check (src.AudState == HRX_IF_DECODED && src.AudVersion == 1u && src.AudCodingType == HRX_AUD_CODING_STREAM &&
         src.AudChannels == 0u && src.AudSampleRate == 0u && src.AudSampleSize == 0u,
         "audio info frame with every field 'refer to stream header': decoded, channels 0, rate 0");
  same = 1u;
  for (i = 1u; i <= 7u; i++) {
    static const uint32_t rates[8] = { 0u, 32000u, 44100u, 48000u, 88200u, 96000u, 176400u, 192000u };

    if (HrxAudIfRateHz (i) != rates[i]) {
      same = 0u;
    }
  }
  Check (same == 1u && HrxAudIfRateHz (0u) == 0u && HrxAudIfRateHz (8u) == 0u,
         "audio sample rate codes 1..7 -> 32, 44.1, 48, 88.2, 96, 176.4, 192 kHz; 0 (stream) -> 0");
  raw.AudPh2_1 = 2u | (HRX_AUDIF_LENGTH << 8);
  HrxSignalSourceDecode (&raw, &src);
  Check (src.AudState == HRX_IF_UNKNOWN && src.AudVersion == 2u && src.AudCodingType == 0u && src.AudChannels == 0u,
         "audio info frame version 2 (unknown): fields not decoded");
  raw = BoardRawSig1080;
  raw.DrmPh2_1 = HRX_DRMIF_VERSION | (HRX_DRMIF_LENGTH << 8);
  raw.DrmPb3_0 = (4u << 8) | (1u << 16);   // EOTF 4（保留）、元数据类型 1（保留）
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.DrmState == HRX_IF_DECODED && src.DrmEotf == 4u && src.DrmMetadata == 1u && sig.Eotf == 4u &&
         HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_HDR,
         "DRM info frame with the reserved EOTF 4: not SDR -> unsupported (eotf 4)");
  raw.DrmPh2_1 = 2u | (HRX_DRMIF_LENGTH << 8);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.DrmState == HRX_IF_UNKNOWN && src.DrmEotf == 0u && sig.Eotf == HRX_EOTF_SDR,
         "DRM info frame version 2 (unknown): EOTF taken as SDR");
  raw = BoardRawSig1080;
  SetAviPb (&raw, 2u, 0xC0u | 0x28u);   // C 3（看 EC）
  SetAviPb (&raw, 3u, (7u << 4) | 0x08u);   // EC 7（保留）
  FixAviChecksum (&raw);
  raw.DmaStatus11 = (raw.DmaStatus11 & ~7u) | HRX_COLOR_FMT_444;
  SetAviPb (&raw, 1u, 0x10u | (HRX_COLOR_FMT_444 << 5));
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviC == 3u && src.AviEc == 7u && sig.ChromaStandard == HRX_CHROMA_BT709 && x.Mismatch == 0u,
         "4:4:4 with C 3 and the reserved EC 7: colorimetry by height (BT.709 for 1080)");

  // 色度按 C 与 EC 取（YCbCr 输入）；RGB 与 AVI 不能用时按高。
  Check (HrxSignalChroma (HRX_COLOR_FMT_444, 1080u, 1u, 1u, 0u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_422, 480u, 1u, 2u, 0u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_444, 1080u, 1u, 0u, 6u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_444, 480u, 1u, 0u, 6u) == HRX_CHROMA_BT601,
         "C 1 -> BT.601 at 1080, C 2 -> BT.709 at 480, C 0 (no data) -> by height");
  Check (HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 0u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 480u, 1u, 3u, 1u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 2u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 3u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 480u, 1u, 3u, 4u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 5u) == HRX_CHROMA_BT2020 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 6u) == HRX_CHROMA_BT2020,
         "C 3: EC 0/2/3 -> BT.601, EC 1 -> BT.709, EC 4 (opRGB) -> by height, EC 5/6 -> BT.2020");
  Check (HrxSignalChroma (HRX_COLOR_FMT_RGB, 2160u, 1u, 3u, 6u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_444, 2160u, 0u, 3u, 6u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_444, 576u, 0u, 2u, 0u) == HRX_CHROMA_BT601,
         "RGB input or an unusable AVI: by height regardless of C and EC");

  // HDCP 1.4 的四种状态与 HDCP 2。
  raw = BoardRawSig1080;
  raw.Hdcp14Status = 0u;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_OFF && HrxHdcpActive (&src) == 0u, "HDCP 1.4 state 0 -> off, picture not encrypted");
  raw.Hdcp14Status = 1u;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_AUTHENTICATING && HrxHdcpActive (&src) == 1u,
         "HDCP 1.4 state 1 -> authenticating (encrypted)");
  raw.Hdcp14Status = 2u | HRX_CTRL_HDCP14_DECRYPT_ON;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_AUTHENTICATED && HrxHdcpActive (&src) == 1u,
         "HDCP 1.4 state 2 with decryption on -> authenticated (encrypted)");
  raw.Hdcp14Status = 3u | HRX_CTRL_HDCP14_DECRYPT_ON;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_AUTHENTICATED, "HDCP 1.4 state 3 with decryption on -> authenticated");
  raw.Hdcp14Status = 3u;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_FAILED && HrxHdcpActive (&src) == 0u,
         "HDCP 1.4 state 3 with decryption off -> failed (picture not encrypted)");
  raw.Hdcp14Status = 0u;
  raw.Hdcp2Status = HRX_CTRL_HDCP2_TYPE_SEL | HRX_CTRL_HDCP2_DECRYPTED;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp2Selected == 1u && src.Hdcp2Decrypted == 1u && HrxHdcpActive (&src) == 1u,
         "HDCP 2 selected and decrypted -> encrypted");

  // 字符误码计数与解扰状态：每个通道 15 位。
  raw = BoardRawSig1080;
  raw.CedDynStatus1 = 0xFFFF0012u;
  raw.CedDynStatus2 = 0x80000034u;
  raw.DescrandStatus = HRX_CTRL_DESCRAND_SCRAMBLED | HRX_CTRL_DESCRAND_SYNC;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.CedCh0 == 0x12u && src.CedCh1 == 0x7FFFu && src.CedCh2 == 0x34u && src.Scrambled == 1u &&
         src.DescramblerSync == 1u,
         "CED counts take 15 bits per channel; scrambling detected and the descrambler synchronised");
}

static void
TestSignalCrossCheck (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;
  HRX_SIGNAL_SOURCE src;
  HRX_SIG_XCHK x;
  SignalInput in;

  Section ("signal xchk");

  // 4:2:2 + BT.2020 + PQ：EOTF 先于色度判，原因是 eotf。
  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_422;
  BuildRaw (&in, &raw);
  SetAviPb (&raw, 2u, 0xC0u | 0x28u);   // C 3（看 EC）、M 2、R 8
  SetAviPb (&raw, 3u, 6u << 4);          // EC 6（BT.2020）
  FixAviChecksum (&raw);
  raw.DrmPh2_1 = HRX_DRMIF_VERSION | (HRX_DRMIF_LENGTH << 8);
  raw.DrmPb3_0 = HRX_EOTF_PQ << 8;       // PB1 = EOTF 2（PQ），PB2 = 元数据类型 0
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (sig.ColorFormat == HRX_COLOR_FMT_422 && sig.ChromaStandard == HRX_CHROMA_BT2020 && sig.Eotf == HRX_EOTF_PQ &&
         src.AviY == HRX_COLOR_FMT_422 && src.AviC == 3u && src.AviEc == 6u && src.DrmState == HRX_IF_DECODED &&
         src.DrmEotf == HRX_EOTF_PQ && src.DrmMetadata == 0u,
         "4:2:2 + BT.2020 + PQ: Y 1, C 3, EC 6 -> BT.2020; DRM EOTF 2 -> PQ");
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_HDR &&
         strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_HDR), "eotf") == 0 &&
         HrxUnsupportedValue (&sig, HRX_UNSUPPORTED_HDR) == HRX_EOTF_PQ,
         "4:2:2 + BT.2020 + PQ -> unsupported (eotf 2): EOTF is judged before the colorimetry");
  Check (x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_DONE,
         "4:2:2 + BT.2020 + PQ: AVI Y agrees with DMA_STATUS11, VIC 16 agrees with the timing");
  raw.DrmPh2_1 = 0u;
  raw.DrmPb3_0 = 0u;
  HrxSignalDecode (&raw, &sig);
  Check (sig.Eotf == HRX_EOTF_SDR && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_COLORIMETRY &&
         strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_COLORIMETRY), "colorimetry") == 0 &&
         HrxUnsupportedValue (&sig, HRX_UNSUPPORTED_COLORIMETRY) == HRX_CHROMA_BT2020,
         "4:2:2 + BT.2020 without a DRM info frame (SDR) -> unsupported (colorimetry 2)");
  SetAviPb (&raw, 3u, 5u << 4);          // EC 5（BT.2020 恒定亮度）
  FixAviChecksum (&raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ChromaStandard == HRX_CHROMA_BT2020, "EC 5 (BT.2020 constant luminance) is BT.2020 as well");
  in.Format = HRX_COLOR_FMT_RGB;
  BuildRaw (&in, &raw);
  SetAviPb (&raw, 2u, 0xC0u | 0x28u);
  SetAviPb (&raw, 3u, 6u << 4);
  FixAviChecksum (&raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ChromaStandard == HRX_CHROMA_BT709 && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "RGB with C 3 / EC 6: colorimetry by height, supported (only YCbCr BT.2020 is rejected)");

  // AVI 缺失（开发板实测的 1080p 读数去掉 PH2_1）：按缺省取值，VIC 不核。
  raw = BoardRawSig1080;
  raw.AviPh2_1 = 0u;
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_ABSENT && src.AviVic == 0u && sig.AviVersion == 0u &&
         sig.QuantRange == HRX_RANGE_LIMITED && sig.ChromaStandard == HRX_CHROMA_BT709 &&
         x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NO_AVI,
         "AVI absent: Q ignored (RGB by VIC 16 -> limited), BT.709 by height, VIC not checked, no mismatch");

  // AVI 版本 3 与 4：字节布局未查到，不解码，按缺失取缺省值（校验和照样算，为 0）。
  raw = BoardRawSig1080;
  raw.AviPh2_1 = 3u | (13u << 8);
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_UNKNOWN && src.AviVersion == 3u && src.AviChecksum == 0u && src.AviVic == 0u &&
         sig.AviVersion == 3u && sig.QuantRange == HRX_RANGE_LIMITED && x.Mismatch == 0u &&
         x.VicCheck == HRX_VIC_CHECK_NO_AVI,
         "AVI version 3 (length 13, checksum 0): not decoded, defaults used, no mismatch");
  raw.AviPh2_1 = 4u | (14u << 8);
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_UNKNOWN && src.AviVersion == 4u && src.AviLength == 14u && sig.AviVersion == 4u &&
         x.VicCheck == HRX_VIC_CHECK_NO_AVI,
         "AVI version 4 (length 14): not decoded");

  // 校验和错（开发板实测的 1080p 读数，PB0 加 1）：字段不用，交叉核对记一项。
  raw = BoardRawSig1080;
  SetAviPb (&raw, 0u, 0x20u);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_BAD_CHECKSUM && src.AviChecksum == 1u && HrxAviUsable (&raw) == 0u &&
         sig.QuantRange == HRX_RANGE_LIMITED,
         "AVI checksum 1: bad checksum, Q 2 not used (RGB by VIC 16 -> limited)");
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_AVI_CHECKSUM) && x.Want[HRX_XCHK_AVI_CHECKSUM] == 0u &&
         x.Got[HRX_XCHK_AVI_CHECKSUM] == 1u && x.VicCheck == HRX_VIC_CHECK_NO_AVI &&
         strcmp (HrxXchkObj (HRX_XCHK_AVI_CHECKSUM), "avi") == 0 &&
         strcmp (HrxXchkField (HRX_XCHK_AVI_CHECKSUM), "checksum") == 0,
         "AVI checksum 1: one mismatch {obj=avi field=checksum want=0 got=1}, VIC not checked");

  // VIC 与时序不符。
  raw = BoardRawSig1080;
  SetAviPb (&raw, 4u, 4u);              // VIC 4（1280x720p60）写在 1080p 上
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.VicCheck == HRX_VIC_CHECK_DONE && x.Mismatch == 5u &&
         x.Mask == ((1u << HRX_XCHK_VIC_WIDTH) | (1u << HRX_XCHK_VIC_HEIGHT) | (1u << HRX_XCHK_VIC_HTOTAL) |
                    (1u << HRX_XCHK_VIC_VTOTAL) | (1u << HRX_XCHK_VIC_CLOCK)) &&
         x.Want[HRX_XCHK_VIC_WIDTH] == 1280u && x.Got[HRX_XCHK_VIC_WIDTH] == 1920u &&
         x.Want[HRX_XCHK_VIC_VTOTAL] == 750u && x.Got[HRX_XCHK_VIC_VTOTAL] == 1125u &&
         x.Want[HRX_XCHK_VIC_CLOCK] == 74250u && x.Got[HRX_XCHK_VIC_CLOCK] == 148504u,
         "VIC 4 on the board 1080p reading: width, height, h/v total and pixel clock disagree");
  SetAviPb (&raw, 4u, 34u);             // VIC 34（1080p30，74.25 MHz）写在 148.5 MHz 上
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_VIC_CLOCK) && x.Want[HRX_XCHK_VIC_CLOCK] == 74250u &&
         x.Got[HRX_XCHK_VIC_CLOCK] == 148504u && strcmp (HrxXchkObj (HRX_XCHK_VIC_CLOCK), "vic") == 0 &&
         strcmp (HrxXchkField (HRX_XCHK_VIC_CLOCK), "pixel_clock_khz") == 0,
         "VIC 34 at 148504 kHz: same totals as VIC 16, the clock is nearer VIC 16 -> {vic pixel_clock_khz 74250 148504}");
  SetAviPb (&raw, 4u, 0u);
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NO_VIC, "VIC 0: not a CTA timing, not checked");
  SetAviPb (&raw, 4u, 120u);
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NOT_IN_TABLE, "VIC 120: not in the table, not checked");
  SetAviPb (&raw, 4u, 16u);
  SetAviPb (&raw, 5u, 1u);              // PR 1（像素重复一次）
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviPr == 1u && x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_REPEAT,
         "PR 1: whether the measured width includes the repetition is unknown, VIC not checked");
  in = Sig1080i;
  in.Vic = 5u;
  BuildRaw (&in, &raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_DONE, "1080i with VIC 5: width, height, scan, h total agree");
  in.Vic = 20u;
  BuildRaw (&in, &raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_VIC_HTOTAL) && x.Want[HRX_XCHK_VIC_HTOTAL] == 2640u &&
         x.Got[HRX_XCHK_VIC_HTOTAL] == 2200u,
         "1080i60 timing with VIC 20 (1080i50): h total 2640 vs 2200; v total and clock not checked when interlaced");
  in = Sig1080p5994;
  in.Vic = 5u;
  BuildRaw (&in, &raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check ((x.Mask & (1u << HRX_XCHK_VIC_SCAN)) != 0u && x.Want[HRX_XCHK_VIC_SCAN] == 1u && x.Got[HRX_XCHK_VIC_SCAN] == 0u,
         "progressive 1080p with VIC 5 (1080i): {vic interlaced want 1 got 0}");

  // AVI 的 Y 与 DMA_STATUS11 的色彩格式不符（以开发板实测的 1080p 读数为底，DMA_STATUS11 取 4:4:4，AVI 写 RGB）。
  raw = BoardRawSig1080;
  raw.DmaStatus11 = (raw.DmaStatus11 & ~7u) | HRX_COLOR_FMT_444;
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_AVI_Y) && x.Want[HRX_XCHK_AVI_Y] == HRX_COLOR_FMT_444 &&
         x.Got[HRX_XCHK_AVI_Y] == HRX_COLOR_FMT_RGB,
         "DMA_STATUS11 4:4:4 but AVI Y 0: {avi y want 2 got 0}");

  // DVI：没有信息帧，包寄存器里的旧内容（校验和错的 AVI、PQ 的 DRM）一概不用、不核。
  in = Sig1080p5994;
  in.Dvi = 1u;
  BuildRaw (&in, &raw);
  raw.AviPh2_1 = HRX_AVIIF_VERSION | (HRX_AVIIF_LENGTH << 8);
  raw.AviPb3_0 |= 0x55u;
  raw.DrmPh2_1 = HRX_DRMIF_VERSION | (HRX_DRMIF_LENGTH << 8);
  raw.DrmPb3_0 = HRX_EOTF_PQ << 8;
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (sig.DviMode == 1u && sig.Eotf == HRX_EOTF_SDR && sig.QuantRange == HRX_RANGE_FULL &&
         HrxAviUsable (&raw) == 0u && x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NO_AVI &&
         HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "DVI: stale AVI and DRM registers ignored (SDR, RGB full), no cross-check, supported");

  // 未锁定：整个交叉核对不做（时序没有意义）。
  raw = BoardRawSig1080;
  raw.CmuStatus = 0u;
  SetAviPb (&raw, 0u, 0x20u);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (sig.Locked == 0u && x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NOT_LOCKED,
         "not locked: no cross-check even with a bad AVI checksum");

  // Audio 信息帧：8 声道 LPCM 48 kHz（声道码 7，分配 0x13）；ACR 48000 一致，声道数多于 EDID 的 2。
  raw = BoardRawSig1080;
  SetAudIf (&raw, HRX_AUD_CODING_PCM, 7u, 3u, 1u, 0x13u);
  DecodeAndCheck (&raw, 48000u, &sig, &src, &x);
  Check (src.AudState == HRX_IF_DECODED && src.AudCodingType == HRX_AUD_CODING_PCM && src.AudChannels == 8u &&
         src.AudSampleRate == 48000u && src.AudSampleSize == 1u && src.AudAllocation == 0x13u,
         "audio info frame 8-channel LPCM 48 kHz 16-bit, allocation 0x13: decoded");
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_AUD_CHANNELS) && x.Want[HRX_XCHK_AUD_CHANNELS] == 2u &&
         x.Got[HRX_XCHK_AUD_CHANNELS] == 8u && x.AudioNotPcm == 0u &&
         strcmp (HrxXchkObj (HRX_XCHK_AUD_CHANNELS), "audio_if") == 0,
         "8 channels: {audio_if channels want 2 got 8}; the EDID declares 2-channel LPCM only");
  // 2 声道 LPCM 44.1 kHz，ACR 求出 48000：采样率不一致；ACR 没有读数时不核。
  SetAudIf (&raw, HRX_AUD_CODING_PCM, 1u, 2u, 1u, 0u);
  DecodeAndCheck (&raw, 48000u, &sig, &src, &x);
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_AUD_RATE) && x.Want[HRX_XCHK_AUD_RATE] == 48000u &&
         x.Got[HRX_XCHK_AUD_RATE] == 44100u,
         "info frame 44.1 kHz, ACR 48 kHz: {audio_if sample_rate want 48000 got 44100}");
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 0u, "no ACR rate: the sample rate is not checked");
  // AC-3（编码类型 2）：不是 PCM，置 AudioNotPcm；"看码流"（0）不核。
  SetAudIf (&raw, HRX_AUD_CODING_AC3, 1u, 0u, 0u, 0u);
  DecodeAndCheck (&raw, 48000u, &sig, &src, &x);
  Check (src.AudCodingType == HRX_AUD_CODING_AC3 && x.AudioNotPcm == 1u && x.Mismatch == 1u &&
         x.Mask == (1u << HRX_XCHK_AUD_CODING) && x.Want[HRX_XCHK_AUD_CODING] == HRX_AUD_CODING_PCM &&
         x.Got[HRX_XCHK_AUD_CODING] == HRX_AUD_CODING_AC3,
         "AC-3: {audio_if coding_type want 1 got 2}, AudioNotPcm set");
  SetAudIf (&raw, HRX_AUD_CODING_STREAM, 0u, 0u, 0u, 0u);
  DecodeAndCheck (&raw, 48000u, &sig, &src, &x);
  Check (x.Mismatch == 0u && x.AudioNotPcm == 0u, "coding type 0 (refer to stream header): not checked");

  // 字段名表：每项都有名字，越界为 unknown。
  Check (strcmp (HrxXchkField (HRX_XCHK_AUD_RATE), "sample_rate") == 0 &&
         strcmp (HrxXchkField (HRX_XCHK_AUD_CODING), "coding_type") == 0 &&
         strcmp (HrxXchkField (HRX_XCHK_COUNT), "unknown") == 0 && strcmp (HrxXchkObj (HRX_XCHK_COUNT), "unknown") == 0,
         "cross-check field names; out-of-range items give 'unknown'");

  // TMDS 时钟为 0 的时长（代码 6、7 区分信号源睡着与锁不上）。
  Check (HrxTmdsZeroSince (0u, 0u, 5000u) == 5000u && HrxTmdsZeroSince (5000u, 0u, 6000u) == 5000u &&
         HrxTmdsZeroSince (5000u, 37126u, 7000u) == 0u && HrxTmdsZeroSince (0u, 0u, 0u) == 1u,
         "TMDS zero since: set on the first zero reading, kept while zero, cleared by a non-zero reading (37126)");
  Check (HrxTmdsZeroMs (5000u, 7500u) == 2500u && HrxTmdsZeroMs (0u, 7500u) == 0u &&
         HrxTmdsZeroMs (0xFFFFFF00u, 0x100u) == 0x200u,
         "TMDS zero duration: 2500 ms; 0 when the clock is present; survives the 32-bit wrap");
}

// =====================================================================================================================
// 信号状态机：状态转换（HRX-CAP-CTRL-SIG，hrx_calc.h 的 HrxSignalTransition）
// =====================================================================================================================
// 输入说明：去抖后的 5V、三个锁定条件、信号变化位、时序合理性、已过毫秒数、连续失败次数
// 都是线程自己的量，开发板上没有直接对应的读数。按原样输入的开发板实测值有两处：
// - 厂商驱动那次锁定的日志"hdmirx_wait_lock_and_get_timing signal lock ok, i:340!"
//   （开发板实测）。按厂商每次循环 7.0 ms 算是 340 × 7.0 = 2380 ms，用它作为
//   "上限之内锁定"的真实输入。
// - 同一批的解码结果 1920x1080p59.94（Sig1080p5994，由解码结果反推、不是开发板读数），
//   时序合理性按它判定通过。
// 其余取值是按设计规则的设想值：上限前一个周期与上限当周期、第 5 次与第 6 次失败、
// 合理性检查的每条规则各一个不通过的输入、重读次数与第 10 次翻转。

// 动作列表里有没有某个动作。
static int
ActionHas (const HRX_SIG_OUTPUT *Out, uint32_t Act)
{
  uint32_t i;

  for (i = 0; i < Out->ActionCount; i++) {
    if (Out->Action[i] == Act) {
      return 1;
    }
  }
  return 0;
}

// 动作列表与期望的次序逐项相同。
static int
ActionListIs (const HRX_SIG_OUTPUT *Out, const uint32_t *Expect, uint32_t Count)
{
  uint32_t i;

  if (Out->ActionCount != Count) {
    return 0;
  }
  for (i = 0; i < Count; i++) {
    if (Out->Action[i] != Expect[i]) {
      return 0;
    }
  }
  return 1;
}

// 一次状态机判定的输入：先把各字段清零，再由各组用例填自己关心的项。
static void
BuildStateInput (HRX_SIG_INPUT *In, uint32_t State)
{
  memset (In, 0, sizeof (*In));
  In->State = State;
}

// 由输入构造解码后的信号描述（合理性检查的对象）。
static void
BuildSignal (const SignalInput *In, HRX_SIGNAL *Sig)
{
  HRX_SIGNAL_RAW raw;

  BuildRaw (In, &raw);
  HrxSignalDecode (&raw, Sig);
}

// IDLE：去抖后有 5V 就置 HPD 并初始化并转 WAIT，否则继续等。
static void
TestSignalState (void)
{
  HRX_SIG_INPUT in;
  HRX_SIG_OUTPUT out;
  uint32_t expect[4];

  Section ("signal state");

  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_IDLE_POLL_MS,
         "IDLE without 5V: no action, stays IDLE, waits 100 ms");

  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_SET_HPD;
  expect[1] = HRX_SIG_ACT_INIT_SUBMODULE;
  expect[2] = HRX_SIG_ACT_POWER_PROVIDED;
  expect[3] = HRX_SIG_ACT_PHY_CONFIG;
  Check (ActionListIs (&out, expect, 4) && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS,
         "IDLE with 5V: HPD asserted first, then submodule init, POWERPROVIDED and PHY config, goes to WAIT");

  // 置 HPD 排在最前：信号源先看到 HPD 才会读 EDID、才会送信号。
  Check (out.ActionCount >= 1u && out.Action[0] == HRX_SIG_ACT_SET_HPD &&
         !ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD),
         "IDLE with 5V: the HPD assert is the first action and no revoke is in the list");

  // 连续失败之后重新插上：失败次数照旧带到下一次等待里，退避不重置。
  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  in.FailCount = 5u;
  HrxSignalTransition (&in, &out);
  Check (out.FailCount == 5u && out.NextState == HRX_SIG_STATE_WAIT,
         "IDLE with 5V after 5 failures: the failure count is kept for the next wait");

  // 未知状态按 IDLE 处理：不动，只等 5V。
  BuildStateInput (&in, 99u);
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_IDLE_POLL_MS,
         "unknown state: treated as IDLE, no action, waits 100 ms");
}

// WAIT：等锁定、超时与合理性检查的重读。
static void
TestSignalWait (void)
{
  HRX_SIG_INPUT in;
  HRX_SIG_OUTPUT out;
  HRX_SIGNAL sig;
  SignalInput sin;
  uint32_t expect[5];
  int ok;

  Section ("signal wait");

  // 三个锁定条件没有同时满足：继续等，每 10 ms 判一次。
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 0u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS && out.Reason == HRX_SIG_REASON_LOCK,
         "WAIT with one lock condition missing: no action, stays WAIT, waits 10 ms");

  // 上限前一个周期（4619 ms）：还在等。
  in.ElapsedMs = 4619u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS,
         "WAIT at 4619 ms (one cycle before the bound): still waiting");

  // 上限当周期（4620 ms）：失败，按拔出处理并撤销 HPD，200 ms 后重试，第一次写原因。
  in.ElapsedMs = 4620u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.Action[2] == HRX_SIG_ACT_LOG_REASON &&
         out.NextState == HRX_SIG_STATE_IDLE && out.NextWaitMs == HRX_SIG_RETRY_MS &&
         out.FailCount == 1u && out.Reason == HRX_SIG_REASON_TIMEOUT,
         "WAIT at 4620 ms (the bound): treated as unplug, HPD revoked, retries in 200 ms, reason written once");
  Check (ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD) &&
         !ActionHas (&out, HRX_SIG_ACT_SET_HPD),
         "WAIT at 4620 ms (the bound): the HPD revoke is in the list and no assert is");

  // 第 5 次失败（此前失败 4 次）：重试间隔为每 1 秒。
  in.ElapsedMs = 4620u;
  in.FailCount = 4u;
  HrxSignalTransition (&in, &out);
  Check (out.FailCount == 5u && out.NextWaitMs == HRX_SIG_RETRY_BACKOFF_MS &&
         out.ActionCount == 2u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD,
         "WAIT 5th failure: retries every 1000 ms, HPD revoked, reason not written again");

  // 第 6 次失败（此前失败 5 次）：仍是每 1 秒。
  in.FailCount = 5u;
  HrxSignalTransition (&in, &out);
  Check (out.FailCount == 6u && out.NextWaitMs == HRX_SIG_RETRY_BACKOFF_MS &&
         out.ActionCount == 2u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         !ActionHas (&out, HRX_SIG_ACT_LOG_REASON),
         "WAIT 6th failure: still retries every 1000 ms, HPD revoked, reason not written again");

  // 三个条件都满足且时序合理：走进入锁定的序列，转 LOCKED。
  // 时序用开发板那次锁定的解码结果 1920x1080p59.94（反推值，不是开发板读数）。
  BuildSignal (&Sig1080p5994, &sig);
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = HrxSignalTimingValid (&sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_DATAPATH_RESET;
  expect[1] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
  expect[2] = HRX_SIG_ACT_DELAY_50MS;
  expect[3] = HRX_SIG_ACT_DECODE_TIMING;
  Check (ActionListIs (&out, expect, 4) && out.NextState == HRX_SIG_STATE_LOCKED &&
         out.NextWaitMs == HRX_SIG_LOCKED_POLL_MS && out.FailCount == 0u &&
         out.Reason == HRX_SIG_REASON_NONE,
         "WAIT with all three lock conditions and valid timing: reset datapath, wait AVI, 50 ms, decode -> LOCKED");

  // 开发板实测：厂商驱动那次锁定用了 340 次，按每次 7.0 ms 是 2380 ms，在 4620 ms 的上限之内。
  in.ElapsedMs = 2380u;
  HrxSignalTransition (&in, &out);
  Check (out.NextState == HRX_SIG_STATE_LOCKED,
         "board reading: lock after 340 vendor iterations (2380 ms) is inside the 4620 ms bound");

  // 合理性检查不通过：算出是哪一条规则不通过，每 10 ms 重读。
  // 宽 50（< 100）是不合理的输入，对应"宽"这一条。
  sin = Sig1080p5994;
  sin.Width = 50u;
  BuildSignal (&sin, &sig);
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = HrxSignalTimingValid (&sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_DATAPATH_RESET;
  expect[1] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
  expect[2] = HRX_SIG_ACT_DELAY_50MS;
  expect[3] = HRX_SIG_ACT_DECODE_TIMING;
  expect[4] = HRX_SIG_ACT_REREAD_TIMING;
  Check (ActionListIs (&out, expect, 5) && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS && out.TimingRetry == 1u &&
         out.Reason == HRX_SIG_REASON_WIDTH,
         "WAIT with invalid timing: reason is the width rule, re-read in 10 ms");

  // 第 10 次重读：加上翻转同步极性的覆盖。
  in.TimingRetry = 9u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_DECODE_TIMING &&
         out.Action[1] == HRX_SIG_ACT_REREAD_TIMING &&
         out.Action[2] == HRX_SIG_ACT_FLIP_SYNC_POLARITY && out.TimingRetry == 10u,
         "WAIT 10th timing re-read: sync polarity flip added");

  // 第 9 次重读还没有翻转。
  in.TimingRetry = 8u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 2u && !ActionHas (&out, HRX_SIG_ACT_FLIP_SYNC_POLARITY) &&
         out.TimingRetry == 9u,
         "WAIT 9th timing re-read: no sync polarity flip yet");

  // 第 20 次重读：还在重读。
  in.TimingRetry = 19u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 2u && out.NextState == HRX_SIG_STATE_WAIT &&
         out.TimingRetry == 20u,
         "WAIT 20th timing re-read: still re-reading");

  // 第 21 次判定仍不合理：按未锁定处理，撤销 HPD，失败次数加 1。
  in.TimingRetry = 20u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.Action[2] == HRX_SIG_ACT_LOG_REASON &&
         out.NextState == HRX_SIG_STATE_IDLE && out.FailCount == 1u &&
         out.NextWaitMs == HRX_SIG_RETRY_MS && out.Reason == HRX_SIG_REASON_WIDTH,
         "WAIT after 20 timing re-reads: treated as not locked, HPD revoked, failure counted");

  // 第一次尝试用满 20 次重读后失败：重新插上时的第二次尝试重新从 0 计数，走完整的进入
  // 锁定序列，第 10 次翻转同步极性的机会重新有。
  ok = 1;
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = 0u;
  in.Sig = &sig;
  in.TimingRetry = 20u;
  HrxSignalTransition (&in, &out);
  if (out.NextState != HRX_SIG_STATE_IDLE || out.TimingRetry != 0u) {
    ok = 0;
  }
  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  HrxSignalTransition (&in, &out);
  if (out.NextState != HRX_SIG_STATE_WAIT || out.TimingRetry != 0u) {
    ok = 0;
  }
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = 0u;
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_DATAPATH_RESET;
  expect[1] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
  expect[2] = HRX_SIG_ACT_DELAY_50MS;
  expect[3] = HRX_SIG_ACT_DECODE_TIMING;
  expect[4] = HRX_SIG_ACT_REREAD_TIMING;
  if (!ActionListIs (&out, expect, 5) || out.TimingRetry != 1u) {
    ok = 0;
  }
  Check (ok,
         "after the first attempt used all 20 re-reads: the second attempt counts from 0 and runs the enter-lock sequence again");

  // 每条合理性规则各对应一个原因，转换函数要能分开给出。
  sin = Sig1080p5994;
  sin.Height = 50u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  in.TimingRetry = 0u;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_HEIGHT, "timing rule: height out of range -> height reason");

  sin = Sig1080p5994;
  sin.HSync = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_HSYNC, "timing rule: hsync 0 -> hsync reason");

  sin = Sig1080p5994;
  sin.VSync = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_VSYNC, "timing rule: vsync 0 -> vsync reason");

  sin = Sig1080p5994;
  sin.HBack = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_HBACK, "timing rule: hback porch 0 -> hback reason");

  sin = Sig1080p5994;
  sin.VBack = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_VBACK, "timing rule: vback porch 0 -> vback reason");

  sin = Sig1080p5994;
  sin.HFront = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_HFRONT, "timing rule: hfront porch 0 -> hfront reason");

  sin = Sig1080p5994;
  sin.VFront = 0u;
  BuildSignal (&sin, &sig);
  in.Sig = &sig;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_VFRONT, "timing rule: vfront porch 0 -> vfront reason");

  // 没有信号描述可查时给一个笼统的原因，不当成通过。
  in.Sig = NULL;
  HrxSignalTransition (&in, &out);
  Check (out.Reason == HRX_SIG_REASON_TIMING && out.NextState == HRX_SIG_STATE_WAIT,
         "timing invalid without a signal description: generic timing reason");

  // 去抖后没有 5V：按拔出处理，撤销 HPD，信号描述置为"无信号"、代号加 1，失败次数清零。
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FailCount = 3u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.Action[2] == HRX_SIG_ACT_CLEAR_SIGNAL &&
         out.NextState == HRX_SIG_STATE_IDLE && out.NextWaitMs == HRX_SIG_IDLE_POLL_MS &&
         out.FailCount == 0u && out.Reason == HRX_SIG_REASON_NO_5V,
         "WAIT without 5V: unplug, HPD revoked, signal cleared, failure count reset");
  Check (ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD) &&
         !ActionHas (&out, HRX_SIG_ACT_SET_HPD),
         "WAIT without 5V: the HPD revoke is in the list and no assert is");
}

// LOCKED：信号变化、SCDC 时钟比与 5V 消失。
static void
TestSignalLocked (void)
{
  HRX_SIG_INPUT in;
  HRX_SIG_OUTPUT out;
  uint32_t expect[7];
  int ok;

  Section ("signal locked");

  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 0u && out.NextState == HRX_SIG_STATE_LOCKED &&
         out.NextWaitMs == HRX_SIG_LOCKED_POLL_MS,
         "LOCKED without any change: no action, stays LOCKED, waits 20 ms");

  // SCDC_INT_STATUS bit2 置位：按 SCDC_REGBANK_STATUS1 重设 TMDS_CLOCK_RATIO。
  in.ScdcRatioChanged = 1u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 1u && out.Action[0] == HRX_SIG_ACT_SET_TMDS_RATIO &&
         out.NextState == HRX_SIG_STATE_LOCKED,
         "LOCKED with SCDC_INT_STATUS bit2: TMDS clock ratio reset, stays LOCKED");

  // 信号变化：停止 DMA、复位 axi、清信号描述，50 ms 后重新初始化，转 WAIT。
  // HPD 不动：信号源还接着，厂商的信号变化路径是重新置位而不是拔下。
  in.ScdcRatioChanged = 0u;
  in.SignalChanged = 1u;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_STOP_DMA;
  expect[1] = HRX_SIG_ACT_RESET_AXI;
  expect[2] = HRX_SIG_ACT_CLEAR_SIGNAL;
  expect[3] = HRX_SIG_ACT_DELAY_50MS;
  expect[4] = HRX_SIG_ACT_INIT_SUBMODULE;
  expect[5] = HRX_SIG_ACT_POWER_PROVIDED;
  expect[6] = HRX_SIG_ACT_PHY_CONFIG;
  Check (ActionListIs (&out, expect, 7) && out.NextState == HRX_SIG_STATE_WAIT &&
         out.NextWaitMs == HRX_SIG_WAIT_POLL_MS && out.FailCount == 0u &&
         out.Reason == HRX_SIG_REASON_SIGNAL_CHANGED,
         "LOCKED with a signal change: stop DMA, reset axi, clear signal, 50 ms, re-init -> WAIT");
  Check (!ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD) &&
         !ActionHas (&out, HRX_SIG_ACT_SET_HPD),
         "LOCKED with a signal change: no HPD revoke and no assert is in the list");

  // 三个锁定条件之一消失：按信号变化处理。
  in.SignalChanged = 0u;
  in.LockTmdsClock = 0u;
  HrxSignalTransition (&in, &out);
  Check (ActionListIs (&out, expect, 7) && out.NextState == HRX_SIG_STATE_WAIT &&
         out.Reason == HRX_SIG_REASON_SIGNAL_CHANGED,
         "LOCKED with one lock condition lost: handled as a signal change");

  // 去抖后没有 5V：按拔出处理，撤销 HPD，信号描述置为"无信号"、代号加 1。
  in.LockTmdsClock = 1u;
  in.FiveV = 0u;
  HrxSignalTransition (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.Action[2] == HRX_SIG_ACT_CLEAR_SIGNAL &&
         out.NextState == HRX_SIG_STATE_IDLE && out.NextWaitMs == HRX_SIG_IDLE_POLL_MS &&
         out.FailCount == 0u && out.Reason == HRX_SIG_REASON_NO_5V,
         "LOCKED without 5V: unplug, HPD revoked, signal cleared, goes to IDLE");
  Check (ActionHas (&out, HRX_SIG_ACT_CLEAR_HPD) &&
         !ActionHas (&out, HRX_SIG_ACT_SET_HPD),
         "LOCKED without 5V: the HPD revoke is in the list and no assert is");

  // 信号变化回到 WAIT：重读次数归零，新的等待里第 10 次重读仍然翻转同步极性。
  ok = 1;
  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.SignalChanged = 1u;
  in.TimingRetry = 12u;
  HrxSignalTransition (&in, &out);
  if (out.NextState != HRX_SIG_STATE_WAIT || out.TimingRetry != 0u) {
    ok = 0;
  }
  BuildStateInput (&in, HRX_SIG_STATE_WAIT);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.TimingValid = 0u;
  in.TimingRetry = 9u;
  HrxSignalTransition (&in, &out);
  if (out.TimingRetry != 10u || !ActionHas (&out, HRX_SIG_ACT_FLIP_SYNC_POLARITY)) {
    ok = 0;
  }
  Check (ok,
         "after a signal change back to WAIT: the re-read count is 0 and the 10th re-read flips the sync polarity again");
}

// 信号线程的一轮处理：动作的执行顺序、单飞闸被占与收到退出请求时的处置、动作的种类与
// 各自的等待、三个状态的轮询周期、信号描述的更新与代号。输入是开发板那次锁定的解码结果
// 1920x1080p59.94（反推值，不是开发板读数）。
static void
TestSignalThread (void)
{
  HRX_SIG_INPUT  in;
  HRX_SIG_OUTPUT out;
  HRX_SIG_ROUND  round;
  HRX_SIGNAL     sig;
  HRX_SIGNAL     decoded;
  uint32_t       expect[7];
  uint32_t       i;
  int            ok;

  Section ("signal thread");

  // 动作的执行顺序：状态机给出的动作列表原样进入这一轮的执行计划。
  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.SignalChanged = 1u;
  HrxSignalTransition (&in, &out);
  expect[0] = HRX_SIG_ACT_STOP_DMA;
  expect[1] = HRX_SIG_ACT_RESET_AXI;
  expect[2] = HRX_SIG_ACT_CLEAR_SIGNAL;
  expect[3] = HRX_SIG_ACT_DELAY_50MS;
  expect[4] = HRX_SIG_ACT_INIT_SUBMODULE;
  expect[5] = HRX_SIG_ACT_POWER_PROVIDED;
  expect[6] = HRX_SIG_ACT_PHY_CONFIG;
  HrxSignalPlanRound (&out, 0u, 0u, HRX_SIG_LOCKED_POLL_MS, &round);
  ok = (round.ActionCount == 7u) && (round.AdvanceState == 1u) &&
       (round.SkipReason == HRX_SIG_SKIP_NONE) && (round.NextWaitMs == HRX_SIG_WAIT_POLL_MS);
  for (i = 0; ok && i < 7u; i++) {
    if (round.Action[i] != expect[i]) {
      ok = 0;
    }
  }
  Check (ok, "the round keeps the action order the state machine gives");

  // 单飞闸被诊断操作占着：跳过这一轮的动作，状态与两个计数不变，下一个周期重新判定。
  HrxSignalPlanRound (&out, 1u, 0u, HRX_SIG_LOCKED_POLL_MS, &round);
  Check (round.ActionCount == 0u && round.AdvanceState == 0u &&
         round.SkipReason == HRX_SIG_SKIP_GATE && round.NextWaitMs == HRX_SIG_LOCKED_POLL_MS,
         "the single-flight gate busy: the round is skipped and the state is kept");

  // 收到退出请求：不执行动作，也不推进状态。
  HrxSignalPlanRound (&out, 0u, 1u, HRX_SIG_LOCKED_POLL_MS, &round);
  Check (round.ActionCount == 0u && round.AdvanceState == 0u &&
         round.SkipReason == HRX_SIG_SKIP_EXIT,
         "the exit request: no action is executed and the state is kept");

  // 两个等待动作带自己的等待毫秒数，其余动作是硬件、状态或日志。
  Check (HrxSignalActionKind (HRX_SIG_ACT_WAIT_AVI_INFOFRAME) == HRX_SIG_KIND_WAIT &&
         HrxSignalActionWaitMs (HRX_SIG_ACT_WAIT_AVI_INFOFRAME) == 300u &&
         HrxSignalActionKind (HRX_SIG_ACT_DELAY_50MS) == HRX_SIG_KIND_WAIT &&
         HrxSignalActionWaitMs (HRX_SIG_ACT_DELAY_50MS) == 50u &&
         HrxSignalActionKind (HRX_SIG_ACT_CLEAR_SIGNAL) == HRX_SIG_KIND_STATE &&
         HrxSignalActionKind (HRX_SIG_ACT_LOG_REASON) == HRX_SIG_KIND_LOG &&
         HrxSignalActionKind (HRX_SIG_ACT_DATAPATH_RESET) == HRX_SIG_KIND_HW &&
         HrxSignalActionWaitMs (HRX_SIG_ACT_DATAPATH_RESET) == 0u,
         "the two wait actions carry their own wait time, the others are hardware, state or log");

  // 三个状态的轮询周期。
  Check (HrxSignalStatePollMs (HRX_SIG_STATE_IDLE) == HRX_SIG_IDLE_POLL_MS &&
         HrxSignalStatePollMs (HRX_SIG_STATE_WAIT) == HRX_SIG_WAIT_POLL_MS &&
         HrxSignalStatePollMs (HRX_SIG_STATE_LOCKED) == HRX_SIG_LOCKED_POLL_MS,
         "the poll period of the three states");

  // 信号描述的更新：锁定时写入解码结果，无信号时整份清零，代号每次变化加 1。
  memset (&sig, 0, sizeof (sig));
  memset (&decoded, 0, sizeof (decoded));
  decoded.Locked = 1u;
  decoded.Width = 1920u;
  decoded.Height = 1080u;
  HrxSignalPublish (&sig, &decoded, 1u);
  ok = (sig.Locked == 1u) && (sig.Width == 1920u) && (sig.Height == 1080u) &&
       (sig.Generation == 1u);
  HrxSignalPublish (&sig, &decoded, 0u);
  ok = ok && (sig.Locked == 0u) && (sig.Width == 0u) && (sig.Height == 0u) &&
       (sig.Generation == 2u);
  Check (ok, "the description is written on lock and cleared on no signal, the generation grows by one");

  // 代号：每次变化加 1，到 0xFFFFFFFF 后回到 1。
  Check (HrxSignalNextGeneration (0u) == 1u && HrxSignalNextGeneration (7u) == 8u &&
         HrxSignalNextGeneration (0xFFFFFFFFu) == 1u,
         "the generation grows by one and wraps to 1");
}

// KeWaitForMultipleObjects 的 WaitAny 的模型：返回下标最小的已置位对象，都没有置位时返回
// STATUS_TIMEOUT（0x102）。
static uint32_t
WaitAnyModel (const uint32_t *Signaled, uint32_t Count)
{
  uint32_t i;

  for (i = 0u; i < Count; i++) {
    if (Signaled[i] != 0u) {
      return i;
    }
  }
  return 0x102u;
}

// 信号线程的退出（hrx_calc.h 的 HrxSignalWake 与 HrxWaitRemainingMs）：醒来之后的处置与等线程
// 退出的时限。开发板实测（禁用设备一直不返回时取的 live 转储与随后重启时 0x9F 的完整转储，同一次
// 开机）：设备上下文的 SignalExitRequested 为 1，退出事件与 5V 变化事件的 SignalState 都为 1，
// 诊断请求事件为 0；5V 变化事件当时是手动复位的，5V 中断只来过 1 次（FiveVIrqCount 1）之后
// 一直置位。线程在主循环里空转，KernelTime 7:32 与 14:13，与禁用开始以来的时长相同。
static void
TestSignalExit (void)
{
  uint32_t signaled[HRX_SIG_WAIT_COUNT];
  uint32_t exitRequested;
  uint32_t pass;

  Section ("signal exit");

  Check (HRX_SIG_WAIT_EXIT == 0u && HRX_SIG_WAIT_FIVEV == 1u && HRX_SIG_WAIT_REQUEST == 2u &&
         HRX_SIG_WAIT_COUNT == 3u,
         "wait array: exit first (WaitAny reports the lowest signaled index), then 5V, then request");

  // 开发板实测的事件状态：退出与 5V 变化都置位、诊断请求未置位，退出请求为 1。
  signaled[HRX_SIG_WAIT_EXIT] = 1u;
  signaled[HRX_SIG_WAIT_FIVEV] = 1u;
  signaled[HRX_SIG_WAIT_REQUEST] = 0u;
  Check (WaitAnyModel (signaled, HRX_SIG_WAIT_COUNT) == HRX_SIG_WAIT_EXIT &&
         HrxSignalWake (WaitAnyModel (signaled, HRX_SIG_WAIT_COUNT), 1u) == HRX_SIG_WAKE_EXIT,
         "board dump: exit requested 1, exit and 5V events both signaled -> the wait reports exit, the thread exits");

  // 等待报告的不是退出事件（例如 5V 变化先满足了等待），退出请求已置位时仍然退出。
  Check (HrxSignalWake (HRX_SIG_WAIT_FIVEV, 1u) == HRX_SIG_WAKE_EXIT &&
         HrxSignalWake (HRX_SIG_WAIT_REQUEST, 1u) == HRX_SIG_WAKE_EXIT &&
         HrxSignalWake (0x102u, 1u) == HRX_SIG_WAKE_EXIT,
         "exit requested: the thread exits whatever the wait reports (5V, request, timeout 0x102)");
  Check (HrxSignalWake (HRX_SIG_WAIT_EXIT, 0u) == HRX_SIG_WAKE_EXIT &&
         HrxSignalWake (HRX_SIG_WAIT_FIVEV, 0u) == HRX_SIG_WAKE_FIVEV &&
         HrxSignalWake (HRX_SIG_WAIT_REQUEST, 0u) == HRX_SIG_WAKE_ROUND &&
         HrxSignalWake (0x102u, 0u) == HRX_SIG_WAKE_ROUND,
         "no exit request: exit event -> exit, 5V -> debounce round, request and timeout -> round");

  // 卡在等待中：5V 变化事件一直置位（开发板上的情形），主循环第 3 圈收到退出请求，同一圈退出。
  signaled[HRX_SIG_WAIT_EXIT] = 0u;
  signaled[HRX_SIG_WAIT_FIVEV] = 1u;
  signaled[HRX_SIG_WAIT_REQUEST] = 0u;
  exitRequested = 0u;
  for (pass = 0u; pass < 100u; pass++) {
    if (pass == 2u) {
      exitRequested = 1u;
      signaled[HRX_SIG_WAIT_EXIT] = 1u;
    }
    if (HrxSignalWake (WaitAnyModel (signaled, HRX_SIG_WAIT_COUNT), exitRequested) == HRX_SIG_WAKE_EXIT) {
      break;
    }
  }
  Check (pass == 2u, "the 5V event left signaled: the loop exits in the pass of the exit request (pass %u, want 2)",
         pass);

  // 等线程退出的时限自退出请求起算。开发板实测（关机）：自 850989 ms 起算，先同步落盘、再等 2000 ms 的次序要到
  // 855795 ms 才结束（4806 ms，落盘约 2806 ms）。因此先发退出请求、不在中间落盘，按同样的时刻
  // 算，等待最晚在请求后 2000 ms 结束。
  Check (HrxWaitRemainingMs (850990u, 850990u, HRX_TEARDOWN_THREAD_WAIT_MS) == 2000u &&
         HrxWaitRemainingMs (850990u + 500u, 850990u, HRX_TEARDOWN_THREAD_WAIT_MS) == 1500u,
         "the wait for the thread counts from the exit request: 2000 ms at once, 1500 ms after 500 ms");
  Check (HrxWaitRemainingMs (850990u + 2806u, 850990u, HRX_TEARDOWN_THREAD_WAIT_MS) == 0u &&
         HrxWaitRemainingMs (855795u, 850990u, HRX_TEARDOWN_THREAD_WAIT_MS) == 0u,
         "board shutdown times: 2806 ms or 4805 ms after the request nothing is left to wait (only a poll)");
  Check (HrxWaitRemainingMs (0x00000100u, 0xFFFFFF00u, HRX_TEARDOWN_THREAD_WAIT_MS) == 1488u,
         "across the 32-bit wrap: 512 ms elapsed, 1488 ms left");
}

// 计划的五项是否等于期望值。
static int
TeardownIs (const HRX_TEARDOWN_PLAN *Plan, uint32_t PowerOff, uint32_t KeepGate, uint32_t ReleaseGate,
            uint32_t Unmap, uint32_t FreeContext)
{
  return Plan->PowerOff == PowerOff && Plan->KeepGate == KeepGate && Plan->ReleaseGate == ReleaseGate &&
         Plan->Unmap == Unmap && Plan->FreeContext == FreeContext;
}

// 收尾序列的计划（hrx_calc.h 的 HrxTeardownNeedGate 与 HrxTeardownPlan）：信号线程卡在等待中、
// 没有在时限内退出时，停止设备、移除、进入 D3 与关机通知各自的处置；线程已退出的几种作对照。
// 开发板实测（禁用一直不返回时的 live 转储）：控制器状态 1（IDLE）、状态机 2（LOCKED）、单飞闸空闲
// （HrxDiagPowerInFlight 0）、线程没有退出——按这一组，收尾取得到闸。
static void
TestTeardown (void)
{
  HRX_TEARDOWN_PLAN plan;

  Section ("teardown");

  // 时限：等线程与等闸各有上限，加起来远小于开发板 0x9F 里系统等即插即用锁的 300 秒（参数 2 为 0x12C）。
  Check (HRX_TEARDOWN_THREAD_WAIT_MS == 2000u && HRX_TEARDOWN_GATE_WAIT_MS == 2000u &&
         HRX_TEARDOWN_THREAD_WAIT_MS + HRX_TEARDOWN_GATE_WAIT_MS < 0x12Cu * 1000u,
         "each teardown waits at most 2000 ms for the thread and 2000 ms for the gate (board 0x9F limit 0x12C s)");

  // 线程阻塞、控制器 IDLE（开发板实测）：要取闸；取到时撤销 HPD、下电，闸留着挡住线程。
  Check (HrxTeardownNeedGate (0u, 0u) == 1u && HrxTeardownNeedGate (0u, 1u) == 1u,
         "thread stuck: the gate is taken whether the controller is IDLE or OFF");
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 0u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 1u, 0u, 1u, 0u),
         "stop, thread stuck, gate taken: HPD revoke and power off, gate kept, mappings released");
  HrxTeardownPlan (HRX_TEARDOWN_REMOVE, 0u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 1u, 0u, 0u, 0u),
         "remove, thread stuck, gate taken: power off, gate kept, the context (with the mappings) goes to the thread");
  HrxTeardownPlan (HRX_TEARDOWN_KEEP, 0u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 1u, 0u, 0u, 0u),
         "D3 and shutdown, thread stuck, gate taken: power off, gate kept, mappings and context kept");

  // 线程阻塞、闸取不到（线程或诊断请求卡在一次访问里）：三条路径都不访问硬件，移除仍不释放上下文。
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 0u, 0u, 0u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 0u, 0u),
         "stop, thread stuck, gate busy: no hardware access, mappings kept");
  HrxTeardownPlan (HRX_TEARDOWN_REMOVE, 0u, 0u, 0u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 0u, 0u),
         "remove, thread stuck, gate busy: no hardware access, the context goes to the thread");
  HrxTeardownPlan (HRX_TEARDOWN_KEEP, 0u, 0u, 0u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 0u, 0u),
         "D3 and shutdown, thread stuck, gate busy: HPD and power left as they are");

  // 线程阻塞、上一次收尾已经持闸下电（闸留着）：再次收尾不再下电，闸照样留着。
  HrxTeardownPlan (HRX_TEARDOWN_KEEP, 0u, 1u, 1u, &plan);
  Check (TeardownIs (&plan, 0u, 1u, 0u, 0u, 0u),
         "thread still stuck after an earlier fenced power off: nothing to power off, gate still kept");

  // 对照：线程已退出。控制器 OFF 时不取闸，停止设备解除映射。
  Check (HrxTeardownNeedGate (1u, 1u) == 0u && HrxTeardownNeedGate (1u, 0u) == 1u,
         "thread gone: the gate is taken only when the controller is not OFF");
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 1u, 0u, 1u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 1u, 0u),
         "stop, thread gone, controller OFF: no gate, no power off, mappings released");
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 1u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 0u, 1u, 1u, 0u),
         "stop, thread gone, gate taken: power off, gate released, mappings released");
  HrxTeardownPlan (HRX_TEARDOWN_REMOVE, 1u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 0u, 1u, 0u, 1u),
         "remove, thread gone, gate taken: power off, gate released, the context is freed");
  HrxTeardownPlan (HRX_TEARDOWN_KEEP, 1u, 1u, 0u, &plan);
  Check (TeardownIs (&plan, 1u, 0u, 1u, 0u, 0u),
         "D3 and shutdown, thread gone, gate taken: power off, gate released, mappings kept");

  // 线程已退出、闸被诊断请求占着超过时限：不下电；停止设备不解除映射（诊断请求还可能访问寄存器）。
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 1u, 0u, 0u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 0u, 0u, 0u),
         "stop, thread gone, gate busy with a request: no power off, mappings kept");

  // 线程在上一次超时之后退出了（闸是上一次留下的，控制器已下电）：这一次放闸并解除映射。
  HrxTeardownPlan (HRX_TEARDOWN_STOP, 1u, 1u, 1u, &plan);
  Check (TeardownIs (&plan, 0u, 0u, 1u, 1u, 0u),
         "the thread exited after an earlier timeout: the kept gate is released, mappings released");
}

// 轮询等待按 HrxPollStep 走一遍（模拟时钟）：从 Since 起每 StepMs 查一次，条件在 DoneAtMs 满足
// （UINT32_MAX = 一直不满足）。返回最后一步的结果，*ExitMs 带回退出时距 Since 的毫秒数。
// 与 hrx_filter.c 的 HrxFilterCacheRelease（1 ms 一步）、hrx_log.c 的 HrxLogDetachDevice（10 ms
// 一步）的循环同一写法：先判一次，AGAIN 时睡一步再判。
static uint32_t
PollRun (uint32_t Since, uint32_t StepMs, uint32_t LimitMs, uint32_t DoneAtMs, uint32_t *ExitMs)
{
  uint32_t elapsed = 0u;
  uint32_t r;

  for (;;) {
    r = HrxPollStep ((DoneAtMs != 0xFFFFFFFFu && elapsed >= DoneAtMs) ? 1u : 0u, Since + elapsed, Since, LimitMs);
    if (r != HRX_POLL_AGAIN) {
      break;
    }
    elapsed += StepMs;
  }
  *ExitMs = elapsed;
  return r;
}

// 停用、移除、进入 D3 与关机路径上其余几处等待的时限（hrx_calc.h 的 HRX_CACHE_WORKER_WAIT_MS
// 一段）与轮询判定 HrxPollStep、释放判定 HrxAsyncMayRelease。输入是模拟时钟上的退出时刻（不是
// 开发板读数：这几处等待在开发板上还没有超时过）；回绕一组从 0xFFFFFF00 起算，跨过 32 位毫秒数
// 的回绕点。
static void
TestTeardownWaits (void)
{
  uint32_t exitMs = 0u;
  uint32_t r;

  Section ("teardown waits");
  Check (HRX_CACHE_WORKER_WAIT_MS == 2000u && HRX_AUDIO_IF_IDLE_WAIT_MS == 2000u &&
         HRX_LOG_DETACH_WAIT_MS == 2000u && HRX_LOG_FILE_MUTEX_WAIT_MS == 1000u,
         "cache worker 2000 ms, audio status work item 2000 ms, log flush work item 2000 ms, log mutex 1000 ms");
  Check (HRX_PATH_MUTEX_NOTE_MS == HRX_TEARDOWN_THREAD_WAIT_MS + HRX_TEARDOWN_GATE_WAIT_MS &&
         HRX_PATH_MUTEX_NOTE_MS == 4000u,
         "the sequence mutex note comes after 4000 ms, the longest bounded hold (thread 2000 + gate 2000)");
  Check (HRX_CACHE_WORKER_WAIT_MS + HRX_AUDIO_IF_IDLE_WAIT_MS + HRX_LOG_DETACH_WAIT_MS +
         2u * HRX_LOG_FILE_MUTEX_WAIT_MS + HRX_TEARDOWN_THREAD_WAIT_MS + 2u * HRX_TEARDOWN_GATE_WAIT_MS <
         0x12Cu * 1000u,
         "all teardown limits of one removal together (14000 ms) stay far below the board 0x9F limit 0x12C s");

  // 一步判定：先看条件再看时限；恰在时限那一刻满足的算满足。
  Check (HrxPollStep (1u, 100u, 100u, 2000u) == HRX_POLL_DONE, "done at 0 ms -> DONE");
  Check (HrxPollStep (0u, 100u, 100u, 2000u) == HRX_POLL_AGAIN, "not done at 0 ms -> AGAIN");
  Check (HrxPollStep (0u, 100u + 1999u, 100u, 2000u) == HRX_POLL_AGAIN, "not done at 1999 ms -> AGAIN");
  Check (HrxPollStep (0u, 100u + 2000u, 100u, 2000u) == HRX_POLL_TIMEOUT, "not done at 2000 ms -> TIMEOUT");
  Check (HrxPollStep (1u, 100u + 2000u, 100u, 2000u) == HRX_POLL_DONE,
         "done exactly at 2000 ms -> DONE (the condition is checked before the limit)");
  Check (HrxPollStep (0u, 0xFFFFFF00u + 1999u, 0xFFFFFF00u, 2000u) == HRX_POLL_AGAIN &&
         HrxPollStep (0u, 0xFFFFFF00u + 2000u, 0xFFFFFF00u, 2000u) == HRX_POLL_TIMEOUT,
         "across the 32-bit wrap (since 0xFFFFFF00): AGAIN at 1999 ms, TIMEOUT at 2000 ms");

  // 缓存更新工作项的等待（1 ms 一步）：37 ms 退出 -> 37 ms 判 DONE；一直不退出 -> 2000 ms 判 TIMEOUT。
  r = PollRun (5000u, 1u, HRX_CACHE_WORKER_WAIT_MS, 37u, &exitMs);
  Check (r == HRX_POLL_DONE && exitMs == 37u, "cache worker exits at 37 ms: DONE after 37 ms (got %u at %u)", r, exitMs);
  r = PollRun (5000u, 1u, HRX_CACHE_WORKER_WAIT_MS, 0xFFFFFFFFu, &exitMs);
  Check (r == HRX_POLL_TIMEOUT && exitMs == 2000u, "cache worker never exits: TIMEOUT after 2000 ms (got %u at %u)",
         r, exitMs);
  // 日志落盘工作项的等待（10 ms 一步）：37 ms 退出 -> 下一步 40 ms 判 DONE；不退出 -> 2000 ms 判 TIMEOUT；
  // 跨回绕同样 2000 ms。
  r = PollRun (5000u, 10u, HRX_LOG_DETACH_WAIT_MS, 37u, &exitMs);
  Check (r == HRX_POLL_DONE && exitMs == 40u, "log flush item exits at 37 ms: DONE at the 40 ms step (got %u at %u)",
         r, exitMs);
  r = PollRun (0xFFFFFF00u, 10u, HRX_LOG_DETACH_WAIT_MS, 0xFFFFFFFFu, &exitMs);
  Check (r == HRX_POLL_TIMEOUT && exitMs == 2000u,
         "log flush item never exits, clock wraps during the wait: TIMEOUT after 2000 ms (got %u at %u)", r, exitMs);

  // 释放判定：只有执行体已退出才释放；超时（或还在等）一律保留它会访问的资源。
  Check (HrxAsyncMayRelease (HRX_POLL_DONE) == 1u, "executor exited: its work item / object / context may be freed");
  Check (HrxAsyncMayRelease (HRX_POLL_TIMEOUT) == 0u && HrxAsyncMayRelease (HRX_POLL_AGAIN) == 0u,
         "executor still running at the limit: everything it may touch is kept (leaked), not freed");

  // 专用高优先级唤醒线程的停止上限与引脚关闭排空上限，以及计入唤醒线程停止上限后的单次移除总上限。
  Check (HRX_PIN_KICK_WAIT_MS == 2000u && HRX_PIN_KICK_DRAIN_WAIT_MS == 2000u &&
         HRX_CACHE_WORKER_WAIT_MS + HRX_AUDIO_IF_IDLE_WAIT_MS + HRX_LOG_DETACH_WAIT_MS +
         2u * HRX_LOG_FILE_MUTEX_WAIT_MS + HRX_TEARDOWN_THREAD_WAIT_MS + 2u * HRX_TEARDOWN_GATE_WAIT_MS +
         HRX_PIN_KICK_WAIT_MS < 300000u,
         "pin kick stop 2000 ms, pin close drain 2000 ms, removal limits with pin kick (16000 ms) < 300000 ms (300 s)");
}

// =====================================================================================================================
// 锁定后的比较（hrx_calc.h 的 HrxSignalTimingDiff）。输入是开发板实测的三份原始读数：同一路
// 1920x1080 信号源，诊断路径一次、信号线程两次（读数原样抄自 hrxdiag signal 的 raw reads）。
// 三份之间 DMA_STATUS11 的 [31:9]、行同步宽与 TMDS 时钟不同，旧的比较（DMA_STATUS2 与
// DMA_STATUS11 整个寄存器字）把它们判为信号变化，锁定后反复丢锁。
// =====================================================================================================================

static void
TestSignalCompare (void)
{
  HRX_SIGNAL     a, b, c, now;
  HRX_SIGNAL_RAW raw;
  HRX_SIG_DIFF   d;

  Section ("signal compare");

  HrxSignalDecode (&BoardRawDiag, &a);
  HrxSignalDecode (&BoardRawThread, &b);
  HrxSignalDecode (&BoardRawThread2, &c);

  // 三份读数的寄存器字确实不同：旧的比较按整个寄存器字判定，会判为信号变化。
  Check (BoardRawDiag.DmaStatus11 != BoardRawThread2.DmaStatus11 &&
         BoardRawDiag.DmaStatus4 != BoardRawThread.DmaStatus4 &&
         BoardRawDiag.CmuTmdsQpClkFreq != BoardRawThread2.CmuTmdsQpClkFreq,
         "board readings: DMA_STATUS11 0x01111020 / 0x00222220, h sync 48 / 44, TMDS 37126 / 37088 differ");
  Check (a.HSync == 48u && b.HSync == 44u && a.HFrontPorch == 84u && b.HFrontPorch == 88u &&
         a.PixelClock == 148504000ull && c.PixelClock == 148352000ull &&
         a.ColorFormat == c.ColorFormat && a.BitDepth == c.BitDepth && a.Interlaced == c.Interlaced,
         "board readings decode to the same 1920x1080 RGB 24-bit, only h sync, h front and pixel clock move");

  // 稳定信号：三份两两比较都相同，不判为信号变化。
  Check (HrxSignalTimingDiff (&a, &b, &d) == HRX_SIG_DIFF_NONE && d.Field == HRX_SIG_DIFF_NONE,
         "board: diag reading vs thread reading (h sync 48 vs 44) -> no difference");
  Check (HrxSignalTimingDiff (&a, &c, &d) == HRX_SIG_DIFF_NONE,
         "board: DMA_STATUS11 upper bits and TMDS 37126 vs 37088 (0.1%%) -> no difference");
  Check (HrxSignalTimingDiff (&b, &c, &d) == HRX_SIG_DIFF_NONE &&
         HrxSignalTimingDiff (&c, &a, &d) == HRX_SIG_DIFF_NONE,
         "board: the other pairs, both directions -> no difference");

  // 720p 行总长 1648 与 1652 交替（开发板实测）：锁定在任一读数上，之后交替的读数都不丢锁。
  {
    HRX_SIGNAL     p720a, p720b, locked;
    uint32_t       k, lost = 0u;

    HrxSignalDecode (&BoardRaw720a, &p720a);
    HrxSignalDecode (&BoardRaw720b, &p720b);
    Check (p720a.Width == 1280u && p720a.Height == 720u && p720a.HTotal == 1652u && p720b.HTotal == 1648u &&
           p720a.VTotal == 750u && p720b.VTotal == 750u,
           "board 720p readings decode to 1280x720, h total 1652 / 1648, v total 750");
    Check (HrxSignalTimingDiff (&p720a, &p720b, &d) == HRX_SIG_DIFF_NONE &&
           HrxSignalTimingDiff (&p720b, &p720a, &d) == HRX_SIG_DIFF_NONE,
           "board 720p: h total locked 1652, now 1648 (and reverse) -> no difference");
    locked = p720b;
    for (k = 0u; k < 150u; k++) {
      if (HrxSignalTimingDiff (&locked, ((k & 1u) != 0u) ? &p720a : &p720b, &d) != HRX_SIG_DIFF_NONE) {
        lost++;
      }
    }
    Check (lost == 0u, "board 720p: 150 alternating readings after the lock -> no unlock (lost %u)", lost);

    // 容差的边界：1650 的 1% 是 16.5，相差 16 不算不同，相差 17 算不同。
    locked.HTotal = 1650u;
    now = locked;
    now.HTotal = 1666u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_NONE, "h total 1650 -> 1666 (0.97%%) -> no difference");
    now.HTotal = 1667u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_HTOTAL && d.Locked == 1650ull && d.Now == 1667ull,
           "h total 1650 -> 1667 (1.03%%) -> differs with both values");
    now.HTotal = 1633u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_HTOTAL, "h total 1650 -> 1633 -> differs");
    now = locked;
    now.VTotal = 757u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_NONE, "v total 750 -> 757 (0.93%%) -> no difference");
    now.VTotal = 758u;
    Check (HrxSignalTimingDiff (&locked, &now, &d) == HRX_SIG_DIFF_VTOTAL, "v total 750 -> 758 (1.07%%) -> differs");

    // 分辨率真的改了要重锁：720p 锁定后信号源改为 1080p60（开发板实测的 1080p 读数），报宽；
    // 1080p 锁定后改为 720p 同样报宽；720p60 改为 720p50（行总长 1980），报行总长。
    Check (HrxSignalTimingDiff (&p720b, &a, &d) == HRX_SIG_DIFF_WIDTH && d.Locked == 1280ull && d.Now == 1920ull,
           "720p -> 1080p: width differs, locked 1280, now 1920");
    Check (HrxSignalTimingDiff (&a, &p720a, &d) == HRX_SIG_DIFF_WIDTH && d.Locked == 1920ull && d.Now == 1280ull,
           "1080p -> 720p: width differs, locked 1920, now 1280");
    now = p720b;
    now.HTotal = 1980u;
    Check (HrxSignalTimingDiff (&p720b, &now, &d) == HRX_SIG_DIFF_HTOTAL && d.Now == 1980ull,
           "720p60 -> 720p50: h total 1648 -> 1980 differs");
    now = a;
    now.HTotal = 2750u;
    a.HTotal = 2640u;
    Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_HTOTAL,
           "1080p25 -> 1080p24: h total 2640 -> 2750 (4%%) differs");
    a.HTotal = 2200u;
  }

  // 真实的分辨率变化：信号源改为 1280x800（DMA_STATUS2 0x05000320），报宽与两边的值。
  raw = BoardRawThread2;
  raw.DmaStatus2 = 0x05000320u;
  HrxSignalDecode (&raw, &now);
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_WIDTH && d.Locked == 1920ull && d.Now == 1280ull,
         "1920x1080 -> 1280x800: width differs, locked 1920, now 1280");
  now = a;
  now.Height = 720u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_HEIGHT && d.Locked == 1080ull && d.Now == 720ull,
         "height 1080 -> 720: height differs with both values");

  // 真实的帧率变化：1080p50 的行总长 2640，报行总长；1080p30 总长相同、像素时钟减半，报像素时钟。
  now = a;
  now.HTotal = 2640u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_HTOTAL && d.Locked == 2200ull && d.Now == 2640ull,
         "1080p60 -> 1080p50: h total 2200 -> 2640 differs");
  now = a;
  now.PixelClock = 74250000ull;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_PIXEL_CLOCK &&
         d.Locked == 148504000ull && d.Now == 74250000ull,
         "1080p60 -> 1080p30: pixel clock 148504000 -> 74250000 Hz differs");
  now = a;
  now.VTotal = 1250u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_VTOTAL, "v total 1125 -> 1250 differs");

  // 其余精确比较的字段。
  now = a;
  now.Interlaced = 1u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_INTERLACED, "progressive -> interlaced differs");
  now = a;
  now.ColorFormat = HRX_COLOR_FMT_422;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_COLOR_FORMAT && d.Now == HRX_COLOR_FMT_422,
         "RGB -> 4:2:2 differs");
  now = a;
  now.BitDepth = 30u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_BIT_DEPTH && d.Locked == 24ull && d.Now == 30ull,
         "24-bit -> 30-bit differs");
  now = a;
  now.DviMode = 1u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_DVI_MODE, "HDMI -> DVI differs");

  // 不参与比较的字段：同步宽、前后沿、量化范围、VIC、代号。
  now = a;
  now.HSync = 60u;
  now.VFrontPorch = 9u;
  now.HBackPorch = 100u;
  now.QuantRange = HRX_RANGE_LIMITED;
  now.Vic = 0u;
  now.Generation = 99u;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_NONE,
         "sync, porches, range, VIC and generation are not compared");

  // 像素时钟的容差边界：相差正好 1% 不算不同，多 1 Hz 即不同。
  a.PixelClock = 148500000ull;
  now = a;
  now.PixelClock = 148500000ull + 1485000ull;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_NONE, "pixel clock +1%% exactly -> no difference");
  now.PixelClock = 148500000ull + 1485001ull;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_PIXEL_CLOCK, "pixel clock +1%% + 1 Hz -> differs");
  now.PixelClock = 148500000ull - 1485001ull;
  Check (HrxSignalTimingDiff (&a, &now, &d) == HRX_SIG_DIFF_PIXEL_CLOCK, "pixel clock -1%% - 1 Hz -> differs");

  // 字段名（日志行用）。
  Check (strcmp (HrxSignalDiffName (HRX_SIG_DIFF_WIDTH), "width") == 0 &&
         strcmp (HrxSignalDiffName (HRX_SIG_DIFF_PIXEL_CLOCK), "pixel clock") == 0 &&
         strcmp (HrxSignalDiffName (HRX_SIG_DIFF_NONE), "none") == 0 &&
         strcmp (HrxSignalDiffName (99u), "none") == 0,
         "field names for the log line");
}

// =====================================================================================================================
// 一轮的提交（hrx_calc.h 的 HrxSignalCommit）：状态与信号描述同一轮写入，状态为 LOCKED 时
// 信号描述一定是已锁定的读数。开发板上见过的不一致：状态 LOCKED、信号描述为空（复位数据通路
// 之后重读的那一份没有通过，此时仍转入 LOCKED）。
// =====================================================================================================================

// WAIT 状态下三个锁定条件都满足、有 5V 的输入。
static void
BuildLockedWaitInput (HRX_SIG_INPUT *In, uint32_t TimingValid)
{
  BuildStateInput (In, HRX_SIG_STATE_WAIT);
  In->FiveV = 1u;
  In->LockTmdsValid = 1u;
  In->LockDma = 1u;
  In->LockTmdsClock = 1u;
  In->TimingValid = TimingValid;
}

static void
TestSignalCommit (void)
{
  HRX_SIG_INPUT  in;
  HRX_SIG_OUTPUT out;
  HRX_SIG_COMMIT c;
  HRX_SIGNAL     shared;
  HRX_SIGNAL     locked;

  Section ("signal commit");

  // WAIT：复位之前的读数通过，转换给出 LOCKED。
  BuildLockedWaitInput (&in, 1u);
  in.FailCount = 3u;
  HrxSignalTransition (&in, &out);
  Check (out.NextState == HRX_SIG_STATE_LOCKED, "WAIT with lock and valid timing: the transition says LOCKED");

  // 复位之后重读的那一份没有通过：留在 WAIT，计数不变，不发布。
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_WAIT && c.Publish == HRX_SIG_PUBLISH_NONE && c.FailCount == 3u &&
         c.TimingRetry == 0u && c.NextWaitMs == HRX_SIG_WAIT_POLL_MS,
         "the reading after the reset fails: stay in WAIT, counters kept, nothing published");

  // 通过：进入 LOCKED 并发布，计数清零。
  HrxSignalCommit (&in, &out, 1u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_LOCKED && c.Publish == HRX_SIG_PUBLISH_LOCKED && c.FailCount == 0u &&
         c.NextWaitMs == HRX_SIG_LOCKED_POLL_MS,
         "the reading after the reset passes: LOCKED and published");

  // 合理性重读那一行：重读通过即进入 LOCKED；不通过照转换的输出留在 WAIT、重读次数加 1。
  BuildLockedWaitInput (&in, 0u);
  in.TimingRetry = 4u;
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 1u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_LOCKED && c.Publish == HRX_SIG_PUBLISH_LOCKED && c.TimingRetry == 0u,
         "timing re-read row, the decode passes: LOCKED and published, re-read count cleared");
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_WAIT && c.Publish == HRX_SIG_PUBLISH_NONE && c.TimingRetry == 5u,
         "timing re-read row, the decode fails: WAIT, re-read count 5, nothing published");

  // LOCKED 信号变化：清信号描述，转 WAIT。
  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.SignalChanged = HRX_SIG_CHG_TIMING_DIFF;
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 1u, &c);
  Check (c.State == HRX_SIG_STATE_WAIT && c.Publish == HRX_SIG_PUBLISH_CLEAR,
         "LOCKED, signal changed: WAIT and the description cleared in the same commit");

  // LOCKED 去抖后没有 5V：清信号描述，转 IDLE。
  in.FiveV = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 1u, &c);
  Check (c.State == HRX_SIG_STATE_IDLE && c.Publish == HRX_SIG_PUBLISH_CLEAR,
         "LOCKED, no 5V: IDLE and the description cleared");

  // LOCKED 稳定：仍是 LOCKED，信号描述不动。
  in.FiveV = 1u;
  in.SignalChanged = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_LOCKED && c.Publish == HRX_SIG_PUBLISH_NONE &&
         c.NextWaitMs == HRX_SIG_LOCKED_POLL_MS,
         "LOCKED steady: still LOCKED, the description untouched");

  // 开发板的那一次：信号变化后描述已清空（代号为偶数 218），复位之后重读的那一份不通过——
  // 提交后状态不是 LOCKED；下一轮通过后状态 LOCKED 且描述是开发板读数 1920x1080。
  memset (&shared, 0, sizeof (shared));
  shared.Generation = 217u;
  HrxSignalPublish (&shared, &shared, 0u);
  BuildLockedWaitInput (&in, 1u);
  HrxSignalTransition (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (shared.Generation == 218u && shared.Locked == 0u && c.State != HRX_SIG_STATE_LOCKED,
         "board case: generation 218, description empty -> the state is not LOCKED");
  HrxSignalDecode (&BoardRawThread2, &locked);
  HrxSignalCommit (&in, &out, 1u, 0u, &c);
  if (c.Publish == HRX_SIG_PUBLISH_LOCKED) {
    HrxSignalPublish (&shared, &locked, 1u);
  }
  Check (c.State == HRX_SIG_STATE_LOCKED && shared.Locked == 1u && shared.Width == 1920u &&
         shared.Height == 1080u && shared.PixelClock == 148352000ull && shared.Generation == 219u,
         "board case: next round passes -> LOCKED with 1920x1080, pixel clock 148352000 Hz, generation 219");
}

// =====================================================================================================================
// 子模块初始化与 PHY 配置失败（hrx_calc.h 的 HrxSignalPhyFailed）：这一轮改按"等待锁定失败"
// 处理，不等锁定上限。三个锁定条件取开发板实测的 1080p 读数；开发板上 PHY 一直全部成功
// （controller/testing.md 的"验证记录"一节），失败的 PHY 结果是设想的，计数与重试间隔按修法算出。
// =====================================================================================================================
static void
TestSignalPhyFail (void)
{
  HRX_SIG_INPUT      in;
  HRX_SIG_OUTPUT     out;
  HRX_SIG_COMMIT     c;
  HRX_LOCK_CONDITION lock;

  Section ("signal phy fail");

  // IDLE 去抖后有 5V 那一行（置 HPD、子模块初始化、POWERPROVIDED、PHY 配置）里的 PHY 失败。
  // 失败处理把动作列表整份换掉：按拔出处理、撤销 HPD、只在第一次写原因。
  HrxSignalLockCondition (&BoardRawDiag, &lock);
  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  in.LockTmdsValid = lock.TmdsValidStable;
  in.LockDma = lock.DmaLock;
  in.LockTmdsClock = lock.TmdsClockLocked;
  in.ElapsedMs = 0u;
  in.TimingRetry = 0u;

  in.FailCount = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  Check (out.ActionCount == 3u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD && out.Action[2] == HRX_SIG_ACT_LOG_REASON &&
         out.FailCount == 1u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_RETRY_MS && out.Reason == HRX_SIG_REASON_PHY &&
         out.TimingRetry == 0u,
         "first failure: unplug, clear HPD, log the reason; count 1, IDLE, retry 200 ms, reason 14");

  // 连续失败：原因只在第一次写；第 5 次起改为 1 秒后重试。
  in.FailCount = 3u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  Check (out.ActionCount == 2u && out.Action[0] == HRX_SIG_ACT_UNPLUG &&
         out.Action[1] == HRX_SIG_ACT_CLEAR_HPD &&
         out.FailCount == 4u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_RETRY_MS && out.Reason == HRX_SIG_REASON_PHY &&
         out.TimingRetry == 0u,
         "fourth failure: unplug and clear HPD only; count 4, IDLE, retry 200 ms");

  in.FailCount = 4u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  Check (out.ActionCount == 2u && out.FailCount == 5u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_RETRY_BACKOFF_MS && out.Reason == HRX_SIG_REASON_PHY &&
         out.TimingRetry == 0u,
         "fifth failure: count 5, IDLE, retry 1000 ms");

  in.FailCount = 7u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  Check (out.ActionCount == 2u && out.FailCount == 8u && out.NextState == HRX_SIG_STATE_IDLE &&
         out.NextWaitMs == HRX_SIG_RETRY_BACKOFF_MS && out.Reason == HRX_SIG_REASON_PHY &&
         out.TimingRetry == 0u,
         "eighth failure: count 8, IDLE, retry 1000 ms");

  // 提交：IDLE 那一行失败后按一次失败处理，没有执行过"清信号描述"，不发布。
  in.FailCount = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 0u, &c);
  Check (c.State == HRX_SIG_STATE_IDLE && c.FailCount == 1u && c.TimingRetry == 0u &&
         c.NextWaitMs == HRX_SIG_RETRY_MS && c.Publish == HRX_SIG_PUBLISH_NONE,
         "commit after an IDLE-row failure: IDLE, count 1, retry 200 ms, nothing published");

  // LOCKED 信号变化那一行的失败：本轮已执行"清信号描述"，提交时发布无信号。
  BuildStateInput (&in, HRX_SIG_STATE_LOCKED);
  in.FiveV = 1u;
  in.LockTmdsValid = 1u;
  in.LockDma = 1u;
  in.LockTmdsClock = 1u;
  in.SignalChanged = HRX_SIG_CHG_TIMING_DIFF;
  in.FailCount = 0u;
  HrxSignalTransition (&in, &out);
  HrxSignalPhyFailed (&in, &out);
  HrxSignalCommit (&in, &out, 0u, 1u, &c);
  Check (c.State == HRX_SIG_STATE_IDLE && c.FailCount == 1u && c.NextWaitMs == HRX_SIG_RETRY_MS &&
         c.Publish == HRX_SIG_PUBLISH_CLEAR,
         "commit after a LOCKED-row failure: IDLE, count 1, retry 200 ms, the description cleared");
}

// =====================================================================================================================
// 驱动计数、状态转换环与调试开关（hrx_calc.h 的 HrxSignalCount*、HrxSignalEvent*、HrxDebug*；
// controller/design.md 的"计数、事件环与调试开关"）。一轮按 hrx_signal.c 的次序走：转换、（PHY 失败时）
// 重排计划、提交、计数、按需写一项。锁定条件与时序摘要的真实输入是开发板实测的 1080p 读数
// （BoardRawDiag）。
// =====================================================================================================================

// 一轮：转换 → 可选的 PHY 失败 → 提交 → 计数 → 按需写一项。返回提交后的状态。
static uint32_t
CountRound (HRX_SIG_COUNTERS *C, HRX_SIG_EVENT_RING *R, HRX_SIG_INPUT *In, uint32_t PhyFail,
            uint32_t DecodeLocked, uint32_t Cleared, uint64_t Time, const HRX_SIGNAL_RAW *Raw,
            uint32_t Generation)
{
  HRX_SIG_OUTPUT     out;
  HRX_SIG_COMMIT     c;
  HRX_SIG_EVENT      e;
  HRX_SIGNAL         sig;
  HRX_LOCK_CONDITION lock;

  HrxSignalTransition (In, &out);
  if (PhyFail != 0u) {
    HrxSignalPhyFailed (In, &out);
  }
  HrxSignalCommit (In, &out, DecodeLocked, Cleared, &c);
  HrxSignalCountRound (C, In->State, c.State, out.Reason, c.Publish, In->FailCount, c.FailCount);
  if (HrxSignalEventDue (In->State, c.State, In->FailCount, c.FailCount) != 0u) {
    HrxSignalLockCondition (Raw, &lock);
    HrxSignalDecode (Raw, &sig);
    HrxSignalEventMake (&e, Time, In->State, c.State, out.Reason, &lock, &sig, Raw, Generation, In->FiveV,
                        c.FailCount);
    HrxSignalEventPush (R, &e);
  }
  In->State = c.State;
  In->FailCount = c.FailCount;
  In->TimingRetry = c.TimingRetry;
  return c.State;
}

static void
TestSignalCounters (void)
{
  HRX_SIG_COUNTERS   c;
  HRX_SIG_EVENT_RING r;
  HRX_SIG_INPUT      in;
  HRX_SIG_OUTPUT     out;
  HRX_SIG_COMMIT     commit;
  HRX_SIGNAL         sig;
  HRX_LOCK_CONDITION lock;
  const HRX_SIG_EVENT *e;
  uint32_t           i;
  uint32_t           sum;
  uint32_t           expectLost[7];
  uint32_t           expectLock[4];

  Section ("signal counters");
  Check (sizeof (HRX_SIG_COUNTERS) == 104u && offsetof (HRX_SIG_COUNTERS, Lock) == 16u &&
         offsetof (HRX_SIG_COUNTERS, PhyFail) == 28u && offsetof (HRX_SIG_COUNTERS, FiveVLevel) == 32u &&
         offsetof (HRX_SIG_COUNTERS, LockLostBy) == 40u && HRX_SIG_REASON_COUNT == HRX_SIG_REASON_PHY + 2u,
         "HRX_SIG_COUNTERS: 104 bytes, Lock@16, PhyFail@28, FiveVLevel@32, LockLostBy[16]@40 (tools/hrxdiag.ps1)");

  // 5V：只计去抖结论的变化；起点是"没有 5V"。三次插拔各计一次上升、一次下降。
  memset (&c, 0, sizeof (c));
  HrxSignalCountFiveV (&c, 0u);
  Check (c.FiveVRise == 0u && c.FiveVFall == 0u, "5V absent from the start: nothing counted");
  for (i = 0u; i < 3u; i++) {
    HrxSignalCountFiveV (&c, 1u);
    HrxSignalCountFiveV (&c, 1u);
    HrxSignalCountFiveV (&c, 0u);
  }
  Check (c.FiveVRise == 3u && c.FiveVFall == 3u && c.FiveVLevel == 0u,
         "three plug cycles, each 5V level reported twice: rise 3, fall 3");
  HrxSignalCountFiveV (&c, 7u);
  Check (c.FiveVRise == 4u && c.FiveVLevel == 1u, "a non-zero level counts as present");

  // HPD：重复置位、重复撤销不计。
  HrxSignalCountHpd (&c, 0u);
  HrxSignalCountHpd (&c, 1u);
  HrxSignalCountHpd (&c, 1u);
  HrxSignalCountHpd (&c, 0u);
  HrxSignalCountHpd (&c, 0u);
  Check (c.HpdAssert == 1u && c.HpdRevoke == 1u, "HPD assert twice, revoke twice: one of each counted");

  // 一串真实的轮次：IDLE 有 5V → WAIT；等锁定超时 → IDLE（失败 1）；再进 WAIT 时 PHY 失败
  // → IDLE（失败 2，PHY）；再进 WAIT，锁定（读数为开发板实测的 1080p）；锁定后信号变化 → WAIT；
  // 再锁定；5V 消失 → IDLE。
  memset (&c, 0, sizeof (c));
  memset (&r, 0, sizeof (r));
  HrxSignalLockCondition (&BoardRawDiag, &lock);
  BuildStateInput (&in, HRX_SIG_STATE_IDLE);
  in.FiveV = 1u;
  Check (CountRound (&c, &r, &in, 0u, 0u, 0u, 100u, &BoardRawDiag, 0u) == HRX_SIG_STATE_WAIT,
         "round 1: IDLE with 5V -> WAIT");
  in.ElapsedMs = HRX_SIG_LOCK_TIMEOUT_MS;
  Check (CountRound (&c, &r, &in, 0u, 0u, 0u, 200u, &BoardRawDiag, 0u) == HRX_SIG_STATE_IDLE &&
         c.LockFail == 1u && c.PhyFail == 0u && c.Lock == 0u,
         "round 2: WAIT without the three conditions past the limit -> IDLE, lock failures 1");
  in.ElapsedMs = 0u;
  Check (CountRound (&c, &r, &in, 1u, 0u, 0u, 300u, &BoardRawDiag, 0u) == HRX_SIG_STATE_IDLE &&
         c.LockFail == 2u && c.PhyFail == 1u,
         "round 3: IDLE -> WAIT, the PHY configuration fails -> IDLE, lock failures 2, PHY failures 1");
  (void) CountRound (&c, &r, &in, 0u, 0u, 0u, 400u, &BoardRawDiag, 0u);
  in.LockTmdsValid = lock.TmdsValidStable;
  in.LockDma = lock.DmaLock;
  in.LockTmdsClock = lock.TmdsClockLocked;
  in.TimingValid = 1u;
  Check (CountRound (&c, &r, &in, 0u, 1u, 0u, 500u, &BoardRawDiag, 1u) == HRX_SIG_STATE_LOCKED && c.Lock == 1u,
         "round 5: WAIT with the board 1080p reading, the decode passes -> LOCKED, locks 1");
  in.SignalChanged = HRX_SIG_CHG_TIMING_DIFF;
  Check (CountRound (&c, &r, &in, 0u, 0u, 1u, 600u, &BoardRawDiag, 2u) == HRX_SIG_STATE_WAIT &&
         c.LockLost == 1u && c.LockLostBy[HRX_SIG_REASON_SIGNAL_CHANGED] == 1u && c.LockFail == 2u,
         "round 6: LOCKED, the signal changes -> WAIT, lock losses 1 (signal changed), no lock failure");
  in.SignalChanged = 0u;
  (void) CountRound (&c, &r, &in, 0u, 1u, 0u, 700u, &BoardRawDiag, 3u);
  in.FiveV = 0u;
  Check (CountRound (&c, &r, &in, 0u, 0u, 1u, 800u, &BoardRawDiag, 4u) == HRX_SIG_STATE_IDLE &&
         c.Lock == 2u && c.LockLost == 2u && c.LockLostBy[HRX_SIG_REASON_NO_5V] == 1u,
         "round 8: LOCKED, 5V gone -> IDLE, locks 2, lock losses 2 (one signal changed, one no 5V)");
  // 没有转换的轮次不计也不记：IDLE 没有 5V。
  (void) CountRound (&c, &r, &in, 0u, 0u, 0u, 900u, &BoardRawDiag, 4u);
  for (sum = 0u, i = 0u; i < HRX_SIG_REASON_COUNT; i++) {
    sum += c.LockLostBy[i];
  }
  Check (sum == c.LockLost && r.Total == 8u && r.Count == 8u,
         "the per-reason lock losses add up to the total; 8 rounds changed something, 8 events");
  e = HrxSignalEventAt (&r, 2u);
  Check (e != NULL && e->OldState == HRX_SIG_STATE_IDLE && e->NewState == HRX_SIG_STATE_IDLE &&
         e->Reason == HRX_SIG_REASON_PHY && e->FailCount == 2u && e->Time == 300u,
         "event 2: IDLE -> IDLE, reason PHY, failure count 2 (recorded by the failure count, not the state)");
  e = HrxSignalEventAt (&r, 7u);
  Check (e != NULL && e->OldState == HRX_SIG_STATE_LOCKED && e->NewState == HRX_SIG_STATE_IDLE &&
         e->Reason == HRX_SIG_REASON_NO_5V && e->FiveV == 0u && e->Generation == 4u,
         "event 7: LOCKED -> IDLE, reason no 5V, 5V 0, generation 4");

  // 越界的原因码归入最后一格。
  memset (&c, 0, sizeof (c));
  HrxSignalCountRound (&c, HRX_SIG_STATE_LOCKED, HRX_SIG_STATE_WAIT, 99u, HRX_SIG_PUBLISH_CLEAR, 0u, 0u);
  Check (c.LockLost == 1u && c.LockLostBy[HRX_SIG_REASON_COUNT - 1u] == 1u && HrxSignalReasonSlot (14u) == 14u,
         "reason 99 is counted in the last slot; reason 14 (PHY) keeps its own slot");

  // 诊断 replug 的那个序列：LOCKED → 锁定条件消失 → WAIT → 重锁。核对动作、计数与代号：
  // 动作是停止 DMA、复位 axi、清信号描述、等 50 ms、重新初始化与 PHY；计数一次失锁（原因
  // SIGNAL_CHANGED）、一次重锁；代号每次发布加 1（失锁一次、重锁一次）。
  memset (&c, 0, sizeof (c));
  memset (&sig, 0, sizeof (sig));
  memset (&in, 0, sizeof (in));
  sig.Generation = 5u;
  HrxSignalLockCondition (&BoardRawDiag, &lock);
  in.State = HRX_SIG_STATE_LOCKED;
  in.FiveV = 1u;
  in.LockTmdsValid = 0u;   // 撤销 HPD 后信号源停发：三个锁定条件不再同时满足
  in.LockDma = 0u;
  in.LockTmdsClock = 0u;
  HrxSignalTransition (&in, &out);
  expectLost[0] = HRX_SIG_ACT_STOP_DMA;
  expectLost[1] = HRX_SIG_ACT_RESET_AXI;
  expectLost[2] = HRX_SIG_ACT_CLEAR_SIGNAL;
  expectLost[3] = HRX_SIG_ACT_DELAY_50MS;
  expectLost[4] = HRX_SIG_ACT_INIT_SUBMODULE;
  expectLost[5] = HRX_SIG_ACT_POWER_PROVIDED;
  expectLost[6] = HRX_SIG_ACT_PHY_CONFIG;
  Check (out.NextState == HRX_SIG_STATE_WAIT && out.Reason == HRX_SIG_REASON_SIGNAL_CHANGED &&
         ActionListIs (&out, expectLost, 7u),
         "replug sequence: LOCKED without the lock conditions -> WAIT, stop/reset/clear/50 ms/init/PHY");
  HrxSignalCommit (&in, &out, 0u, 0u, &commit);
  HrxSignalCountRound (&c, in.State, commit.State, out.Reason, commit.Publish, in.FailCount, commit.FailCount);
  HrxSignalPublish (&sig, &sig, 0u);
  Check (commit.State == HRX_SIG_STATE_WAIT && c.LockLost == 1u &&
         c.LockLostBy[HRX_SIG_REASON_SIGNAL_CHANGED] == 1u && sig.Generation == 6u,
         "replug sequence: one lock loss (signal changed); the published generation is 6");
  in.State = HRX_SIG_STATE_WAIT;
  in.ElapsedMs = 0u;
  in.LockTmdsValid = lock.TmdsValidStable;
  in.LockDma = lock.DmaLock;
  in.LockTmdsClock = lock.TmdsClockLocked;
  in.TimingValid = 1u;
  HrxSignalTransition (&in, &out);
  expectLock[0] = HRX_SIG_ACT_DATAPATH_RESET;
  expectLock[1] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
  expectLock[2] = HRX_SIG_ACT_DELAY_50MS;
  expectLock[3] = HRX_SIG_ACT_DECODE_TIMING;
  Check (out.NextState == HRX_SIG_STATE_LOCKED && ActionListIs (&out, expectLock, 4u),
         "replug sequence: WAIT with the three conditions -> LOCKED (datapath reset, AVI, 50 ms, decode)");
  HrxSignalCommit (&in, &out, 1u, 0u, &commit);
  HrxSignalCountRound (&c, in.State, commit.State, out.Reason, commit.Publish, in.FailCount, commit.FailCount);
  HrxSignalPublish (&sig, &sig, 1u);
  Check (commit.State == HRX_SIG_STATE_LOCKED && c.Lock == 1u && c.LockLost == 1u && sig.Generation == 7u,
         "replug sequence: one relock; the published generation is 7 (forward from 5)");

  // replug 的 pending/完成/超时纯函数：受理分支、低电平规整与就绪判断。
  Check (HrxReplugAccept (1u, 1u, 0u) == HRX_REPLUG_ACCEPT_OK &&
         HrxReplugAccept (0u, 0u, 0u) == HRX_REPLUG_ACCEPT_OFF &&
         HrxReplugAccept (1u, 0u, 0u) == HRX_REPLUG_ACCEPT_NO_THREAD &&
         HrxReplugAccept (1u, 1u, 1u) == HRX_REPLUG_ACCEPT_BUSY,
         "replug accept: managed + thread + idle accepted; switch off, no thread and a pending one rejected");
  Check (HrxReplugSeqMatches (3u, 3u) == 1u && HrxReplugSeqMatches (3u, 4u) == 0u &&
         HrxReplugSeqMatches (0u, 0u) == 1u,
         "replug sequence: an old run (seq 3) does not match the new registration (seq 4) and is discarded");
  Check (HrxReplugLowMs (0u) == 143u && HrxReplugLowMs (142u) == 143u && HrxReplugLowMs (200u) == 200u &&
         HrxReplugLowMs (5000u) == HRX_REPLUG_LOW_MAX_MS,
         "replug low level: below 143 ms becomes 143, above the cap becomes the cap");
  Check (HrxReplugReadiness (100u, 3100u, HRX_REPLUG_READY_BUDGET_MS) == HRX_REPLUG_READY_IN_BUDGET &&
         HrxReplugReadiness (100u, 3101u, HRX_REPLUG_READY_BUDGET_MS) == HRX_REPLUG_READY_LATE &&
         HrxReplugReadiness (100u, 0u, HRX_REPLUG_READY_BUDGET_MS) == HRX_REPLUG_READY_TIMEOUT &&
         HrxReplugReadiness (0u, 2000u, HRX_REPLUG_READY_BUDGET_MS) == HRX_REPLUG_READY_TIMEOUT,
         "replug readiness: exactly 3000 ms is in budget, 3001 is late, no ready is a timeout");
  Check (HrxReplugFollow (200u, 900u, 1500u, 5u, 7u) == HRX_REPLUG_FOLLOWED &&
         HrxReplugFollow (0u, 0u, 0u, 5u, 5u) == HRX_REPLUG_IGNORED_HPD &&
         HrxReplugFollow (200u, 0u, 0u, 5u, 6u) == HRX_REPLUG_IGNORED_RELOCK &&
         HrxReplugFollow (200u, 900u, 0u, 5u, 6u) == HRX_REPLUG_DRIVER_LAG &&
         HrxReplugFollow (200u, 900u, 1500u, 5u, 5u) == HRX_REPLUG_DRIVER_LAG,
         "replug follow: followed vs source ignored HPD / relock vs driver lag (no ready or generation not forward)");
}

static void
TestSignalEventRing (void)
{
  HRX_SIG_EVENT_RING   r;
  HRX_SIG_EVENT        e;
  HRX_SIGNAL           sig;
  HRX_LOCK_CONDITION   lock;
  const HRX_SIG_EVENT *p;
  uint8_t              avi[HRX_SIG_AVI_BYTES];
  uint32_t             i;
  int                  ok;

  Section ("event ring");
  Check (sizeof (HRX_SIG_EVENT) == 64u && offsetof (HRX_SIG_EVENT, Seq) == 8u &&
         offsetof (HRX_SIG_EVENT, Lock) == 24u && offsetof (HRX_SIG_EVENT, CentiHz) == 40u &&
         offsetof (HRX_SIG_EVENT, TmdsKhz) == 44u && offsetof (HRX_SIG_EVENT, FailCount) == 56u &&
         HRX_SIG_EVENT_MAX == 32u,
         "HRX_SIG_EVENT: 64 bytes, Seq@8, Lock@24, CentiHz@40, TmdsKhz@44, FailCount@56; 32 entries");

  // 时序摘要：开发板实测的 1080p 读数。三个锁定条件都满足；1920x1080 逐行 HDMI；帧率
  // 148504 kHz ÷ (2200 × 1125) = 60.0016 Hz，取 6000；TMDS 0x9106 × 4 = 148504 kHz。
  HrxSignalLockCondition (&BoardRawDiag, &lock);
  HrxSignalDecode (&BoardRawDiag, &sig);
  HrxSignalEventMake (&e, 123456789ull, HRX_SIG_STATE_WAIT, HRX_SIG_STATE_LOCKED, HRX_SIG_REASON_NONE, &lock, &sig,
                      &BoardRawDiag, 5u, 1u, 0u);
  Check (e.Lock == 7u && e.Width == 1920u && e.Height == 1080u && e.Flags == 0u && e.CentiHz == 6000u &&
         e.TmdsKhz == 148504u && e.Generation == 5u && e.Time == 123456789ull,
         "board 1080p reading: lock 7, 1920x1080, progressive HDMI, 60.00 Hz, TMDS 148504 kHz (got %u %ux%u %u %u)",
         e.Lock, e.Width, e.Height, e.CentiHz, e.TmdsKhz);
  sig.Interlaced = 1u;
  sig.DviMode = 1u;
  HrxSignalEventMake (&e, 0ull, 0u, 1u, 0u, &lock, &sig, &BoardRawDiag, 0u, 1u, 0u);
  Check (e.Flags == (HRX_SIG_EVENT_FLAG_INTERLACED | HRX_SIG_EVENT_FLAG_DVI), "interlaced DVI: flags 3");
  Check (HrxSignalCentiHz (60000ull, 1001ull) == 5994u && HrxSignalCentiHz (60ull, 0ull) == 0u &&
         HrxSignalCentiHz (24000ull, 1001ull) == 2398u,
         "frame rate x 100: 59.94, 23.98; denominator 0 gives 0");
  HrxSignalAviBytes (&BoardRawDiag, avi);
  Check (avi[0] == 0x02u && avi[1] == 0x0Du && avi[2] == 0xF7u && avi[3] == 0x00u && avi[4] == 0x20u &&
         avi[5] == 0x08u && avi[6] == 0x10u && avi[7] == 0x40u && avi[8] == 0x00u && avi[9] == 0x00u,
         "AVI bytes of the board reading: 02 0D F7 00 20 08 10 40 00 00 (version 2, length 13, VIC 16)");
  Check (HrxSignalEventDue (1u, 2u, 0u, 0u) == 1u && HrxSignalEventDue (0u, 0u, 1u, 2u) == 1u &&
         HrxSignalEventDue (2u, 2u, 0u, 0u) == 0u && HrxSignalEventDue (1u, 1u, 2u, 2u) == 0u,
         "an event is due on a state change or a new failure, not otherwise");

  // 不满的环：从旧到新。
  memset (&r, 0, sizeof (r));
  for (i = 0u; i < 5u; i++) {
    e.Time = 1000u + i;
    HrxSignalEventPush (&r, &e);
  }
  p = HrxSignalEventAt (&r, 0u);
  Check (r.Count == 5u && r.Total == 5u && p != NULL && p->Seq == 0u && p->Time == 1000u &&
         HrxSignalEventAt (&r, 4u)->Seq == 4u && HrxSignalEventAt (&r, 5u) == NULL,
         "5 events: count 5, oldest seq 0, newest seq 4, index 5 is NULL");

  // 满 32 项之后覆盖最旧的：第 33 项写入后最旧的是序号 1。
  memset (&r, 0, sizeof (r));
  for (i = 0u; i < 33u; i++) {
    e.Time = i;
    HrxSignalEventPush (&r, &e);
  }
  Check (r.Count == 32u && r.Total == 33u && HrxSignalEventAt (&r, 0u)->Seq == 1u &&
         HrxSignalEventAt (&r, 31u)->Seq == 32u && HrxSignalEventAt (&r, 31u)->Time == 32u &&
         HrxSignalEventAt (&r, 32u) == NULL,
         "33 events: count stays 32, the oldest (seq 0) is overwritten, oldest seq 1, newest seq 32");

  // 序号跨过 0xFFFFFFFF 回绕：从 0xFFFFFFF0 起写 40 项，环里是最后 32 项，序号连续、时刻递增。
  memset (&r, 0, sizeof (r));
  r.Total = 0xFFFFFFF0u;
  for (i = 0u; i < 40u; i++) {
    e.Time = 5000u + i;
    HrxSignalEventPush (&r, &e);
  }
  ok = (r.Count == 32u && r.Total == 0x18u);
  for (i = 0u; i < 32u && ok; i++) {
    p = HrxSignalEventAt (&r, i);
    ok = (p != NULL && p->Seq == 0xFFFFFFF8u + i && p->Time == 5008u + i);
  }
  Check (ok, "total wraps from 0xFFFFFFF0 past 0xFFFFFFFF (40 events): 32 kept, seq 0xFFFFFFF8..0x17 in order");
}

static void
TestDebugTimer (void)
{
  uint64_t now = 1234567890123ull;
  uint64_t until;

  Section ("debug timer");
  Check (HrxDebugSecondsValid (0u) == 1u && HrxDebugSecondsValid (1u) == 1u && HrxDebugSecondsValid (600u) == 1u &&
         HrxDebugSecondsValid (HRX_DEBUG_QUERY) == 1u && HrxDebugSecondsValid (601u) == 0u &&
         HrxDebugSecondsValid (0xFFFFFFFEu) == 0u,
         "input: 0, 1..600 and 0xFFFFFFFF are valid; 601 and 0xFFFFFFFE are not");
  until = HrxDebugUntil (now, 10u);
  Check (until == now + 100000000ull && HrxDebugUntil (now, 0u) == 0ull,
         "10 s expire 100,000,000 x 100 ns later; 0 s means off");
  Check (HrxDebugActive (until, now) == 1u && HrxDebugActive (until, until - 1ull) == 1u &&
         HrxDebugActive (until, until) == 0u && HrxDebugActive (0ull, now) == 0u,
         "on until the expiry (exclusive); off when the expiry is 0");
  Check (HrxDebugRemainingMs (until, now) == 10000u && HrxDebugRemainingMs (until, until - 1ull) == 1u &&
         HrxDebugRemainingMs (until, until) == 0u && HrxDebugRemainingMs (0ull, now) == 0u,
         "remaining 10000 ms at the start, 1 ms 100 ns before the expiry (rounded up), 0 after");
  Check (HrxDebugRemainingMs (HrxDebugUntil (now, HRX_DEBUG_SECONDS_MAX), now) == 600000u,
         "the longest window: 600 s = 600000 ms");
  Check (HrxDebugRawDue (1u, 0u, 5u, 0u) == 1u && HrxDebugRawDue (0u, 1u, 150u, 100u) == 0u &&
         HrxDebugRawDue (0u, 1u, 200u, 100u) == 1u && HrxDebugRawDue (0u, 0u, 5000u, 100u) == 0u,
         "raw dump: always the first round; a change 50 ms after the last dump waits, 100 ms later it is due;"
         " no change, no dump");
  Check (HrxDebugRawDue (0u, 3u, 0x00000040u, 0xFFFFFFC0u) == 1u,
         "raw dump interval across the 32-bit millisecond wrap (128 ms)");
}

// =====================================================================================================================
// 帧布局（HRX-CAP-FDMA-BUF，hrx_calc.h 的 HrxFrameLayoutCompute）。
// 期望值按 frame-dma/design.md 的"大小"表算出：行距 = 一行的
// 字节数按 64 字节向上取整，UV 平面紧跟 Y 平面，缓冲字节数按 64 KB 向上取整，行标志行号
// 逐行为高 ÷ 2、隔行为高 ÷ 4。真实输入是开发板实测的 14 个原始读数（见文件头的本组说明）。
// =====================================================================================================================
static void
MakeSignal (HRX_SIGNAL *Sig, uint32_t Locked, uint32_t Width, uint32_t Height, uint32_t Interlaced,
            uint32_t ColorFormat, uint32_t BitDepth)
{
  memset (Sig, 0, sizeof (*Sig));
  Sig->Locked = Locked;
  Sig->Width = Width;
  Sig->Height = Height;
  Sig->Interlaced = Interlaced;
  Sig->ColorFormat = ColorFormat;
  Sig->BitDepth = BitDepth;
}

static int
CheckLayout (const HRX_SIGNAL *Sig, uint32_t WantFormat, uint32_t WantUvSwap, uint32_t WantYStride,
             uint32_t WantUvOffset, uint32_t WantUvStride, uint32_t WantUvRows, uint32_t WantBytes,
             uint32_t WantLineFlag, const char *What)
{
  HRX_FRAME_LAYOUT lay = { 0 };
  uint32_t status = HrxFrameLayoutCompute (Sig, &lay);
  int ok = status == HRX_UNSUPPORTED_NONE &&
           lay.StoreFormat == WantFormat && lay.UvSwapEn == WantUvSwap &&
           lay.YStride == WantYStride && lay.UvOffset == WantUvOffset &&
           lay.UvStride == WantUvStride && lay.UvRows == WantUvRows &&
           lay.BufferBytes == WantBytes && lay.LineFlag == WantLineFlag &&
           lay.Width == Sig->Width && lay.Height == Sig->Height &&
           lay.ColorFormat == Sig->ColorFormat;

  Check(ok,
        "%s: store %u swap %u, y stride %u, uv at %u stride %u rows %u, %u bytes, line flag %u",
        What, lay.StoreFormat, lay.UvSwapEn, lay.YStride, lay.UvOffset, lay.UvStride, lay.UvRows,
        lay.BufferBytes, lay.LineFlag);
  return ok;
}

static void
TestFrameLayout (void)
{
  HRX_SIGNAL sig;
  HRX_FRAME_LAYOUT lay;
  HRX_SIGNAL_RAW board;
  HRX_SIGNAL boardSig;
  uint32_t status;

  Section ("frame layout");

  // 十行期望值：输入与期望逐一对照（"大小"表；1920×1080 与 1280×720 是开发板实测的两种信号，
  // 事实第 3 条；缓冲字节数按 64 KB 向上取整）。
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 5760u, 0u, 0u, 0u, 6225920u, 540u,
               "1920x1080 RGB");
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_444, 24u);
  CheckLayout (&sig, 6u, 1u, 1920u, 2073600u, 3840u, 1080u, 6225920u, 540u,
               "1920x1080 4:4:4");
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_422, 24u);
  CheckLayout (&sig, 4u, 0u, 1920u, 2073600u, 1920u, 1080u, 4194304u, 540u,
               "1920x1080 4:2:2");
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_420, 24u);
  CheckLayout (&sig, 2u, 1u, 1920u, 2073600u, 1920u, 540u, 3145728u, 540u,
               "1920x1080 4:2:0");
  MakeSignal (&sig, 1u, 1280u, 720u, 0u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 3840u, 0u, 0u, 0u, 2818048u, 360u,
               "1280x720 RGB");
  MakeSignal (&sig, 1u, 720u, 480u, 0u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 2176u, 0u, 0u, 0u, 1048576u, 240u,
               "720x480 RGB");
  MakeSignal (&sig, 1u, 720u, 480u, 0u, HRX_COLOR_FMT_444, 24u);
  CheckLayout (&sig, 6u, 1u, 768u, 368640u, 1472u, 480u, 1114112u, 240u,
               "720x480 4:4:4");
  MakeSignal (&sig, 1u, 720u, 576u, 0u, HRX_COLOR_FMT_420, 24u);
  CheckLayout (&sig, 2u, 1u, 768u, 442368u, 768u, 288u, 720896u, 288u,
               "720x576 4:2:0");
  MakeSignal (&sig, 1u, 4096u, 2160u, 0u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 12288u, 0u, 0u, 0u, 26542080u, 1080u,
               "4096x2160 RGB");
  MakeSignal (&sig, 1u, 3840u, 2160u, 0u, HRX_COLOR_FMT_420, 24u);
  CheckLayout (&sig, 2u, 1u, 3840u, 8294400u, 3840u, 1080u, 12451840u, 1080u,
               "3840x2160 4:2:0");

  // 隔行：行标志行号取高 ÷ 4（帧高 1080 为 270），逐行取高 ÷ 2（1080 为 540）。缓冲的高
  // 是帧高（两场），缓冲字节数与逐行相同。
  MakeSignal (&sig, 1u, 1920u, 1080u, 1u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 5760u, 0u, 0u, 0u, 6225920u, 270u,
               "1920x1080i RGB: line flag is a quarter of the frame height");
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE &&
        lay.BufferBytes == 6225920u && lay.UvOffset == 0u,
        "1920x1080i RGB: the buffer keeps the frame height (two fields)");

  // 不支持的原因：宽 4098、高 2162、宽 721（奇数）、未锁定、位深 30。
  MakeSignal (&sig, 1u, 4098u, 1080u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_WIDTH,
        "width 4098 is rejected (HRX_SIGNAL_MAX_WIDTH is 4096)");
  MakeSignal (&sig, 1u, 1920u, 2162u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_HEIGHT,
        "height 2162 is rejected (HRX_SIGNAL_MAX_HEIGHT is 2160)");
  MakeSignal (&sig, 1u, 721u, 480u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_SIZE_PARITY,
        "width 721 (odd) is rejected");
  MakeSignal (&sig, 1u, 720u, 481u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_SIZE_PARITY,
        "height 481 (odd) is rejected");
  MakeSignal (&sig, 0u, 1920u, 1080u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NOT_LOCKED,
        "an unlocked signal is rejected");
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_RGB, 30u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_BIT_DEPTH,
        "bit depth 30 is rejected (the mainline driver stores 8-bit samples only)");

  // 开发板实测：1920x1080p 60.00 Hz
  // RGB 24-bit full BT.709 HDMI 的 14 个原始读数按原样输入，经现有解码得到信号描述，
  // 再输入布局计算。期望：RGB 的存储格式 0、Y 行距 5760、缓冲 6 225 920 字节、行标志 540。
  memset (&board, 0, sizeof (board));
  board.MainUnitStatus = 0x00000002u;
  board.DmaStatus10 = 0x0000001Cu;
  board.CmuStatus = 0x10000051u;
  board.CmuTmdsQpClkFreq = 0x00009106u;
  board.DmaStatus2 = 0x07800438u;
  board.DmaStatus3 = 0x08980465u;
  board.DmaStatus4 = 0x00300005u;
  board.DmaStatus5 = 0x00940024u;
  board.DmaStatus11 = 0x01111020u;
  board.DeframerStatus = 0x00000011u;
  board.AviPh2_1 = 0x00000D02u;
  board.AviPb3_0 = 0x0828101Fu;
  board.AviPb7_4 = 0x00000010u;
  board.ScdcRegbankStatus1 = 0x00000000u;
  HrxSignalDecode (&board, &boardSig);
  Check(boardSig.Locked == 1u && boardSig.Width == 1920u && boardSig.Height == 1080u &&
        boardSig.ColorFormat == HRX_COLOR_FMT_RGB && boardSig.BitDepth == 24u &&
        boardSig.Interlaced == 0u,
        "board reading decodes to 1920x1080p RGB 24-bit (DMA_STATUS11 0x01111020)");
  status = HrxFrameLayoutCompute (&boardSig, &lay);
  Check(status == HRX_UNSUPPORTED_NONE && lay.StoreFormat == 0u && lay.UvSwapEn == 1u &&
        lay.YStride == 5760u && lay.UvOffset == 0u && lay.UvStride == 0u && lay.UvRows == 0u &&
        lay.BufferBytes == 6225920u && lay.LineFlag == 540u,
        "board reading layout: store 0, y stride 5760, 6225920 bytes, line flag 540");
}

// =====================================================================================================================
// 缓冲状态机（HRX-CAP-FDMA-DMA，hrx_calc.h 的 HRX_RING 与五个函数）。期望值按 frame-dma/
// design.md"缓冲状态机"的两张表逐条算出：行距无关，事件按位输入。真实输入是开发板实测的
// DMA_STATUS10 = 0x0000001C（本组末尾的一条，只核对位定义）。
// =====================================================================================================================

// 从第 from 帧喂到第 to 帧（每帧先行标志后 DMA 空闲，计数控制前 6 次的过滤），每帧完成后
// 立即取走并归还。返回完成帧数（隔行的奇数次不处理，完成数会少于帧数）。
static uint64_t
FeedFrames (HRX_RING *ring, uint32_t From, uint32_t To, uint32_t Interlaced)
{
  HRX_RING_EVENTS ev;
  HRX_RING_TAKEN  taken;
  uint32_t        i;
  uint64_t        done = 0;
  int             b;

  for (i = From; i <= To; i++) {
    HrxRingOnEvents (ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, Interlaced, &ev);
    HrxRingOnEvents (ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, Interlaced, &ev);
    if (ev.DoneBlock >= 0) {
      done++;
      b = HrxRingTake (ring, &taken);
      if (b >= 0) {
        HrxRingReturn (ring, (uint32_t)b);
      }
    }
  }
  return done;
}

static void
TestBufferRing (void)
{
  HRX_RING       ring;
  HRX_RING_EVENTS ev;
  HRX_RING_TAKEN taken;
  uint32_t       i;
  uint32_t       writes;
  uint32_t       completions;
  int            b;

  Section ("buffer ring");

  // 情形 1（4 块逐行）：复位后块 0 为当前、其余空闲、计数全 0；行标志与 DMA 空闲各 6 次
  // 都不处理；第 7 次行标志写块 1；第 7 次 DMA 空闲块 0 完成（序号 1、时刻 700）、块 1 为当前。
  Check (HrxRingReset (&ring, 4u) == 0u, "HrxRingReset returns block 0 (written to DMA_CONFIG2/3)");
  Check (ring.Block[0].State == HRX_RING_CURRENT && ring.Block[1].State == HRX_RING_FREE &&
         ring.Block[2].State == HRX_RING_FREE && ring.Block[3].State == HRX_RING_FREE &&
         ring.CompletedFrames == 0ull && ring.Dropped == 0ull,
         "reset: block 0 current, the others free, counters zero");
  for (i = 1u; i <= 6u; i++) {
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    Check (ev.WriteBlock == -1 && ev.DoneBlock == -1 && ring.Overwrite == 0ull,
           "line flag and dma idle %u (the first 6): nothing happens, no overwrite", (unsigned)i);
  }
  HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 700ull, 0u, &ev);
  Check (ev.WriteBlock == 1 && ev.DoneBlock == -1 && ring.Block[1].State == HRX_RING_NEXT,
         "7th line flag: block 1 becomes the next block");
  HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 700ull, 0u, &ev);
  Check (ev.DoneBlock == 0 && ev.WriteBlock == -1 && ring.Block[0].State == HRX_RING_DONE &&
         ring.Block[0].Sequence == 1ull && ring.Block[0].IsrTime == 700ull &&
         ring.Block[1].State == HRX_RING_CURRENT && ring.CompletedFrames == 1ull,
         "7th dma idle: block 0 done with sequence 1 and the ISR time, block 1 current");

  // 连续 20 帧，每帧完成后立即取走并归还（第 7 帧在这里取走）：完成帧数 14、丢帧 0，
  // 行标志与 DMA 空闲各计数 20（含前 6 次不处理的）。
  b = HrxRingTake (&ring, &taken);
  Check (b == 0 && taken.Sequence == 1ull && ring.Block[0].State == HRX_RING_COPYING,
         "frame 7 is taken right away (sequence 1, copying)");
  HrxRingReturn (&ring, (uint32_t)b);
  Check (FeedFrames (&ring, 8u, 20u, 0u) == 13ull, "frames 8..20: 13 more frames completed and taken");
  Check (ring.CompletedFrames == 14ull && ring.Dropped == 0ull &&
         ring.LineFlagCount == 20ull && ring.DmaIdleCount == 20ull,
         "20 frames with take and return each time: 14 completed, 0 dropped, 20 events of each kind");

  // 情形 2（不取帧）：第 1～20 帧之间不调 Take。空闲块用完后，第 10～20 次行标志每次取
  // 最旧的完成块并计一次丢帧（共 11 次），完成帧数 14；最后的 Take 取序号最大的块（14）
  // 改为复制中，其余两块完成块回空闲并各计一次丢帧（合计 13），之后没有完成块。
  HrxRingReset (&ring, 4u);
  writes = 0u;
  for (i = 1u; i <= 20u; i++) {
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
    if (ev.WriteBlock >= 0) {
      writes++;
    }
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
  }
  Check (writes == 14u && ring.CompletedFrames == 14ull && ring.Dropped == 11ull,
         "20 frames without take: 14 writes, 14 completed, the line flag took the oldest done block 11 times");
  b = HrxRingTake (&ring, &taken);
  Check (b >= 0 && taken.Sequence == 14ull && ring.Block[b].State == HRX_RING_COPYING,
         "take returns the block with the largest sequence (14), it becomes copying");
  Check (ring.Dropped == 13ull && ring.DropRing == 13ull,
         "the other two done blocks return to free and each count a ring dropped frame");
  HrxRingReturn (&ring, (uint32_t)b);
  Check (ring.Block[b].State == HRX_RING_FREE && HrxRingTake (&ring, &taken) == -1,
         "the taken block returns to free; no done block is left");

  // 情形 3：某帧的行标志没来（只来 DMA 空闲）。覆盖计数加 1，当前块不变、不完成。
  HrxRingReset (&ring, 4u);
  FeedFrames (&ring, 1u, 7u, 0u);
  Check (ring.CompletedFrames == 1ull && ring.Block[1].State == HRX_RING_CURRENT,
         "one frame completed and taken, block 1 current");
  HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 800ull, 0u, &ev);
  Check (ring.Overwrite == 1ull && ev.DoneBlock == -1 && ev.WriteBlock == -1 &&
         ring.Block[1].State == HRX_RING_CURRENT && ring.CompletedFrames == 1ull,
         "dma idle without the line flag: overwrite 1, the current block unchanged, nothing completed");

  // 情形 4（隔行）：12 帧的行标志与 DMA 空闲里只有偶数次（第 8、10、12 次）处理，
  // 写地址 3 次、完成 3 帧、丢帧 0（每帧完成后立即取走并归还）。
  HrxRingReset (&ring, 4u);
  writes = 0u;
  completions = 0u;
  for (i = 1u; i <= 12u; i++) {
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 1u, &ev);
    if (ev.WriteBlock >= 0) {
      writes++;
    }
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 1u, &ev);
    if (ev.DoneBlock >= 0) {
      completions++;
      b = HrxRingTake (&ring, &taken);
      Check (b >= 0, "interlaced frame %u: the completed block is taken", (unsigned)i);
      HrxRingReturn (&ring, (uint32_t)b);
    }
  }
  Check (writes == 3u && completions == 3u && ring.CompletedFrames == 3ull && ring.Dropped == 0ull,
         "interlaced: only the even events (8, 10, 12) are processed, 3 frames completed, 0 dropped");

  // 情形 5：DMA 空闲（bit7）、行标志（bit8）与 FIFO 上溢（bit2）同时（0x00000184）。
  // 一次调用内先 FIFO 位（计数并把"下一个完成的块"标"可能不完整"）、再 DMA 空闲（完成）、
  // 最后行标志（写地址）：完成块带"可能不完整"、序号 1，待标记标志用掉即清除，
  // 下一个完成块不再带。
  HrxRingReset (&ring, 4u);
  FeedFrames (&ring, 1u, 6u, 0u);
  HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 700ull, 0u, &ev);
  HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE | HRX_DMA_EVT_LINE_FLAG | HRX_DMA_EVT_FIFO_OVERFLOW,
                   800ull, 0u, &ev);
  Check (ev.DoneBlock == 0 && ev.WriteBlock == 2 && ring.FifoOverflow == 1ull &&
         ring.PendingIncomplete == 0u && ring.Block[0].State == HRX_RING_DONE &&
         ring.Block[0].Sequence == 1ull && ring.Block[0].MaybeIncomplete == 1u &&
         ring.Block[2].State == HRX_RING_NEXT,
         "0x184: the completion comes before the address write, the completed block is marked (fifo overflow 1)");
  HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 900ull, 0u, &ev);
  Check (ev.DoneBlock == 1 && ring.Block[1].MaybeIncomplete == 0u,
         "the mark applies to the next completed block only");

  // 情形 6：总线错误（0x00000001）要求停止 DMA、总线错误计数 1；锁定丢失（0x00000040）
  // 要求唤醒信号线程、锁定丢失计数 1。两者都不改各块的状态、不写地址、不完成帧。
  HrxRingReset (&ring, 4u);
  HrxRingOnEvents (&ring, HRX_DMA_EVT_BUS_ERROR, 100ull, 0u, &ev);
  Check (ev.StopDma == 1u && ev.WakeSignal == 0u && ring.BusError == 1ull &&
         ev.DoneBlock == -1 && ev.WriteBlock == -1 && ring.Block[0].State == HRX_RING_CURRENT,
         "bus error: stop requested, bus error count 1, no buffer state change");
  HrxRingOnEvents (&ring, HRX_DMA_EVT_LOCK_LOST, 200ull, 0u, &ev);
  Check (ev.WakeSignal == 1u && ev.StopDma == 0u && ring.LockLost == 1ull,
         "lock lost: wake requested, lock lost count 1, no stop requested");

  // 情形 7：2 块与 3 块各跑一遍情形 1（分配降级后的块数）：完成帧数 14、丢帧 0。
  Check (HrxRingReset (&ring, 2u) == 0u && FeedFrames (&ring, 1u, 20u, 0u) == 14ull,
         "2 buffers: 14 frames completed in 20, each taken and returned");
  Check (ring.CompletedFrames == 14ull && ring.Dropped == 0ull, "2 buffers: 14 completed, 0 dropped");
  Check (HrxRingReset (&ring, 3u) == 0u && FeedFrames (&ring, 1u, 20u, 0u) == 14ull,
         "3 buffers: 14 frames completed in 20, each taken and returned");
  Check (ring.CompletedFrames == 14ull && ring.Dropped == 0ull, "3 buffers: 14 completed, 0 dropped");

  // 情形 8（中止）：中止时有一块"复制中"：除它之外全部回空闲、置"已中止"；它仍是复制中，
  // 归还后为空闲；再复位后块 0 为当前、其余空闲、"已中止"清除。
  HrxRingReset (&ring, 4u);
  for (i = 1u; i <= 7u; i++) {
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
  }
  b = HrxRingTake (&ring, &taken);
  Check (ring.CompletedFrames == 1ull && b == 0 && ring.Block[0].State == HRX_RING_COPYING,
         "frame 7 completed without take, block 0 is copying");
  HrxRingAbort (&ring);
  Check (ring.Aborted == 1u && ring.Block[0].State == HRX_RING_COPYING &&
         ring.Block[1].State == HRX_RING_FREE && ring.Block[2].State == HRX_RING_FREE &&
         ring.Block[3].State == HRX_RING_FREE,
         "abort: the copying block stays copying, the others are free, aborted is set");
  HrxRingReturn (&ring, (uint32_t)b);
  Check (ring.Block[0].State == HRX_RING_FREE, "the copying block returns to free after the abort");
  HrxRingReset (&ring, 4u);
  Check (ring.Aborted == 0u && ring.Block[0].State == HRX_RING_CURRENT &&
         ring.Block[1].State == HRX_RING_FREE && ring.Block[2].State == HRX_RING_FREE &&
         ring.Block[3].State == HRX_RING_FREE,
         "reset after the abort: aborted cleared, block 0 current, the others free");

  // 情形 9（释放与活动复制交错）：两个已完成块分别进入 COPYING；关闭后拒绝新取帧，
  // 第一次归还不置完成条件，最后一次归还才置位。重复关闭与重复归还均不改变计数。
  {
    HRX_COPY_GATE gate;
    int second;

    memset (&gate, 0, sizeof (gate));
    HrxRingReset (&ring, 4u);
    for (i = 1u; i <= 7u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    }
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 800ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 800ull, 0u, &ev);
    second = HrxRingTakeTracked (&ring, &gate, &taken);
    Check (b == 0 && second == 1 && gate.Active == 2u && gate.Closed == 0u &&
           ring.Block[b].State == HRX_RING_COPYING && ring.Block[second].State == HRX_RING_COPYING,
           "two completed ring event sequences produce two tracked COPYING blocks");
    Check (HrxCopyGateClose (&gate) == 2u && HrxCopyGateClose (&gate) == 2u &&
           HrxRingTakeTracked (&ring, &gate, &taken) == -1 &&
           taken.Sequence == 0ull && taken.IsrTime == 0ull && taken.MaybeIncomplete == 0u &&
           gate.Active == 2u,
           "release closes new takes idempotently and reports both active copies");
    Check (HrxRingReturnTracked (&ring, &gate, (uint32_t)b) == 0u && gate.Active == 1u &&
           ring.Block[b].State == HRX_RING_FREE,
           "the first returned copy does not signal release completion");
    Check (HrxRingReturnTracked (&ring, &gate, (uint32_t)second) == 1u && gate.Active == 0u &&
           ring.Block[second].State == HRX_RING_FREE &&
           HrxRingReturnTracked (&ring, &gate, (uint32_t)second) == 0u && gate.Active == 0u,
           "the last return signals completion; a duplicate return cannot underflow the count");

    // 正常 Abort 不释放池：COPYING 保留到原处理路径归还，关闭等待也在该归还时完成。
    HrxCopyGateOpen (&gate);
    HrxRingReset (&ring, 4u);
    for (i = 1u; i <= 7u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    }
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    HrxRingAbort (&ring);
    Check (b == 0 && ring.Aborted == 1u && ring.Block[b].State == HRX_RING_COPYING &&
           HrxCopyGateClose (&gate) == 1u,
           "normal Abort preserves the tracked COPYING block while release waits");
    Check (HrxRingReturnTracked (&ring, &gate, (uint32_t)b) == 1u && gate.Active == 0u &&
           ring.Block[b].State == HRX_RING_FREE,
           "the normal post-Abort return completes the pending release wait");

    // 下一次成功开始复用同一状态：复位环后打开，能取到新 DONE；无活动时关闭不需等待。
    HrxCopyGateOpen (&gate);
    HrxRingReset (&ring, 4u);
    for (i = 1u; i <= 7u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    }
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    Check (b == 0 && gate.Active == 1u && gate.Closed == 0u &&
           HrxRingReturnTracked (&ring, &gate, (uint32_t)b) == 1u &&
           HrxCopyGateClose (&gate) == 0u,
           "a restarted ring takes and returns normally; an idle repeated close needs no wait");
    HrxCopyGateOpen (&gate);
  }

  // 情形 10（可缓存帧缓冲的缓存维护调用序列）：开发板实测 4 块、每块 6,225,920 字节（64 字节
  // 缓存行共 97,280 条）。验证：分配清零后交给 DMA 前 4 块各做一次整块清脏，冷启动紧接着再调
  // HrxDmaCachePreparePool 跳过已清脏块（不产生 8 块双刷）；块 0 完成 → 取帧 → 完成后 CPU 读前
  // 做整块失效维护 → 转换仅在失效之后读取且不改写帧缓冲 → 直接归还并再交给 DMA，不再做冗余第二次刷写。
  {
    static uint8_t         dmaBuf0[8192u];
    static uint8_t         dmaRef0[8192u];
    static uint8_t         convDst[8192u];
    static uint32_t        convMap[16u];
    HRX_DMA_CACHE_TRACKER  tracker;
    HRX_TEST_CACHE_LOG     clog;
    HRX_COPY_GATE          gate;
    HRX_SIGNAL             sigSmall;
    HRX_FRAME_LAYOUT       laySmall;
    HRX_CONV_PLAN          convPlan;
    const uint32_t         boardBlockBytes = 6225920u;

    Check (HrxCacheLineCount (boardBlockBytes) == 97280u &&
           HrxCacheLineCount (26542080u) == 414720u &&
           HrxCacheLineCount (65u) == 2u &&
           HrxCacheLineCount (0u) == 0u,
           "64-byte cache line count: 1080p block 6225920 -> 97280 lines, 4K max 26542080 -> 414720");

    memset (&clog, 0, sizeof (clog));
    memset (&gate, 0, sizeof (gate));
    HrxDmaCacheInit (&tracker, 4u, boardBlockBytes);
    HrxDmaCachePreparePool (&tracker, TestCacheSyncRecord, &clog);
    Check (clog.Count == 4u &&
           clog.Evt[0].Block == 0u && clog.Evt[0].Bytes == boardBlockBytes && clog.Evt[0].Op == HRX_CACHE_SYNC_FOR_DEVICE &&
           clog.Evt[1].Block == 1u && clog.Evt[1].Bytes == boardBlockBytes && clog.Evt[1].Op == HRX_CACHE_SYNC_FOR_DEVICE &&
           clog.Evt[2].Block == 2u && clog.Evt[2].Bytes == boardBlockBytes && clog.Evt[2].Op == HRX_CACHE_SYNC_FOR_DEVICE &&
           clog.Evt[3].Block == 3u && clog.Evt[3].Bytes == boardBlockBytes && clog.Evt[3].Op == HRX_CACHE_SYNC_FOR_DEVICE &&
           tracker.State[0] == HRX_CACHE_STATE_CLEAN && tracker.State[3] == HRX_CACHE_STATE_CLEAN,
           "before DMA start: all 4 newly allocated blocks of 6225920 bytes get one FOR_DEVICE clean");

    // 紧接着第二次调 PreparePool（模拟冷启动 HrxBufPoolEnsure 后 HrxDmaStart 再调一次）：0 次重复刷写。
    HrxDmaCachePreparePool (&tracker, TestCacheSyncRecord, &clog);
    Check (clog.Count == 4u,
           "repeated HrxDmaCachePreparePool on already-clean pool emits 0 extra flushes (no cold-start double flush)");

    HrxRingReset (&ring, 4u);
    HrxCopyGateOpen (&gate);
    for (i = 1u; i <= 6u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    }
    // 模拟硬件向块 0 写入一帧像素：写入时块 0 处于已清脏态（CPU 缓存无脏行）。
    Check (tracker.State[0] == HRX_CACHE_STATE_CLEAN, "DMA writes block 0 while state is CLEAN (no dirty lines)");
    for (i = 0u; i < sizeof (dmaBuf0); i++) {
      dmaBuf0[i] = (uint8_t)((i * 37u + 19u) & 0xFFu);
      dmaRef0[i] = dmaBuf0[i];
    }
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 700ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 700ull, 0u, &ev);
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    Check (b == 0 && ev.DoneBlock == 0, "completed block 0 is taken for CPU conversion");

    // 完成后 CPU 读之前做整块失效维护，随后执行只读转换并记录读取事件；归还前不再做第二次整块刷写。
    HrxDmaCacheBeforeCpuRead (&tracker, (uint32_t)b, TestCacheSyncRecord, &clog);
    MakeSignal (&sigSmall, 1u, 4u, 2u, 0u, HRX_COLOR_FMT_RGB, 24u);
    sigSmall.QuantRange = HRX_RANGE_FULL;
    sigSmall.ChromaStandard = HRX_CHROMA_BT709;
    HrxFrameLayoutCompute (&sigSmall, &laySmall);
    HrxConvPlanInit (&convPlan, &sigSmall, &laySmall, HRX_CONV_OUT_NV12, 4u, 2u, 4u, 0u,
                     convMap, sizeof (convMap));
    clog.Evt[clog.Count].Kind = HRX_TEST_CACHE_EVT_READ;
    clog.Evt[clog.Count].Block = (uint32_t)b;
    clog.Evt[clog.Count].Bytes = boardBlockBytes;
    clog.Count++;
    HrxConvFrame (&convPlan, dmaBuf0, dmaBuf0, convDst);
    Check (memcmp (dmaBuf0, dmaRef0, sizeof (dmaBuf0)) == 0,
           "CPU conversion reads the frame buffer without writing a single byte to it");

    Check (HrxRingReturnTracked (&ring, &gate, (uint32_t)b) == 1u,
           "block 0 returned to FREE directly after read-only conversion (no redundant return flush)");
    // 块 1 当前，块 2、3 依次进 NEXT/CURRENT 后下一次行标志再次选中空闲的块 0 交给 DMA。
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 800ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 800ull, 0u, &ev);
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    HrxRingReturnTracked (&ring, &gate, (uint32_t)b);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 900ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 900ull, 0u, &ev);
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    HrxRingReturnTracked (&ring, &gate, (uint32_t)b);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 1000ull, 0u, &ev);
    Check (ev.WriteBlock == 0 && tracker.State[0] == HRX_CACHE_STATE_CLEAN,
           "block 0 is handed back to DMA clean without dirty lines");
    Check (clog.Count == 6u &&
           clog.Evt[4].Kind == HRX_TEST_CACHE_EVT_SYNC && clog.Evt[4].Block == 0u &&
           clog.Evt[4].Bytes == boardBlockBytes && clog.Evt[4].Op == HRX_CACHE_SYNC_FOR_CPU &&
           clog.Evt[5].Kind == HRX_TEST_CACHE_EVT_READ && clog.Evt[5].Block == 0u,
           "cache trace: single FOR_CPU (6225920 B) -> read-only CPU conversion, 0 redundant FOR_DEVICE on return");
  }

  // 情形 11（PAUSE -> RUN 预热丢弃与计数对齐）：ACQUIRE 到 RUN 之间无人消费导致环溢出，进入 RUN
  // 前调 HrxRingDiscardDone 丢弃陈旧 DONE 块并清零预热计数，保留 CURRENT/NEXT 与前 6 帧过滤进度，
  // 随后到达的第一帧为新鲜画面且 DropCount 与不连续标志均为 0；暂停恢复保留已累计计数。
  {
    HRX_PIN_STREAM_STATS st;
    uint32_t             discarded;

    HrxRingReset (&ring, 4u);
    HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
    for (i = 1u; i <= 11u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 166667ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 166667ull, 0u, &ev);
    }
    Check (ring.CompletedFrames == 5ull && ring.DropRing > 0ull && ring.Dropped > 0ull,
           "pre-RUN warmup overflows unconsumed ring (completed 5, dropRing %llu)", (unsigned long long)ring.DropRing);

    discarded = HrxRingDiscardDone (&ring, 1u);
    HrxPinStreamStatsSyncBaseline (&st, 1ull, ring.CompletedFrames, ring.DropRing);
    Check (discarded == 3u && ring.CompletedFrames == 0ull && ring.Dropped == 0ull &&
           ring.DropRing == 0ull && ring.Overwrite == 0ull &&
           ring.LineFlagCount == 11u && ring.DmaIdleCount == 11u &&
           HrxRingTake (&ring, &taken) == -1,
           "initial PAUSE->RUN discards 3 stale DONE blocks and clears warmup ring counters while keeping 6-frame filter passed");

    // 下一帧到达即直接进入完成态且无预热假丢帧、无首帧不连续。
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 12ull * 166667ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 12ull * 166667ull, 0u, &ev);
    b = HrxRingTake (&ring, &taken);
    HrxPinSyncRingCounters (&st, 1ull, ring.CompletedFrames, ring.DropRing);
    Check (b >= 0 && taken.IsrTime == 12ull * 166667ull &&
           st.CompletedFrames == 1ull && st.DropCount == 0ull && st.Discontinuity == 0u,
           "first frame in RUN is fresh with 0 drops and discontinuity 0");
    HrxRingReturn (&ring, (uint32_t)b);
    st.PictureNumber = 1ull;

    // 模拟 RUN -> PAUSE 停顿期间完成 5 帧并溢出，随后 PAUSE -> RUN（PictureNumber > 0，不清历史环计数）。
    for (i = 13u; i <= 17u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 166667ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 166667ull, 0u, &ev);
    }
    discarded = HrxRingDiscardDone (&ring, 0u);
    HrxPinStreamStatsSyncBaseline (&st, 1ull, ring.CompletedFrames, ring.DropRing);
    Check (discarded == 3u && st.PictureNumber == 1ull && st.DropCount == 0ull && st.Discontinuity == 0u &&
           ring.CompletedFrames == 6ull,
           "resume PAUSE->RUN discards 3 stale DONE blocks and aligns baseline without mutating PictureNumber or DropCount");
  }

  // 真实输入（开发板实测：
  // "DMA_STATUS10 0x4454 = 0x0000001C"）：只核对位定义，不进 OnEvents——DMA_STATUS10 不是
  // 中断状态（中断状态在 DMA_STATUS1，位同 DMA_CONFIG4）。位定义按 TRM 25.4.3 对这个寄存器
  // 的逐位说明：bit3 为 hdmirx_lock、bit4 为 hdmirx_dma_idle
  // [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3078 页]
  // [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:12122-12126]；读数里 bit3、bit4 都为
  // 1，与信号已锁定、DMA 尚未开始（空闲）一致。0x1C 的 bit2 若误当 DMA_STATUS1 的 FIFO 上溢
  // 位喂进 OnEvents 会多计一次上溢，因此这个读数不喂给状态机。
  Check ((0x0000001Cu & HRX_CTRL_HDMIRX_LOCK_MASK) != 0u,
         "board DMA_STATUS10 0x1C: bit3 is HDMIRX_LOCK (the dma side is locked, registers.md)");
  Check ((0x0000001Cu & 0x00000010u) != 0u,
         "board DMA_STATUS10 0x1C: bit4 is 1 (dma idle; the dma had not been started yet)");
}

// =====================================================================================================================
// 寄存器写值（HRX-CAP-FDMA-DMA，hrx_regs.h 的 HrxDmaConfig1Word、HrxDmaConfig6Update、
// HrxDmaConfig7Word 与 HRX_CTRL_DMA_INT_OPEN_MASK）。真实输入是开发板实测的 1080p 原始读数
// （BoardRawDiag，14 个读数，经 HrxSignalDecode 得到 1920x1080 RGB 24-bit）；期望值按
// frame-dma/design.md 的"配置与开始"与主线 hdmirx_dma_config 的写值算出（registers.md 的
// "帧 DMA"一节：UV_WID 1、Y_WID 2、ABANDON_EN 1，锁定帧数 2，行标志行号 = 高 ÷ 2）。
// =====================================================================================================================
static void
TestDmaConfigWords (void)
{
  HRX_SIGNAL       sig;
  HRX_SIGNAL       sig422;
  HRX_FRAME_LAYOUT lay1080;
  HRX_FRAME_LAYOUT lay422;

  Section ("dma config words");

  // 真实输入：开发板实测的 1080p（BoardRawDiag）解码出的信号描述与帧布局。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.Locked == 1u && sig.Width == 1920u && sig.Height == 1080u &&
         sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.BitDepth == 24u && sig.Interlaced == 0u,
         "board reading decodes to locked 1920x1080p RGB 24-bit");
  Check (HrxFrameLayoutCompute (&sig, &lay1080) == HRX_UNSUPPORTED_NONE && lay1080.StoreFormat == 0u &&
         lay1080.UvSwapEn == 1u && lay1080.LineFlag == 540u,
         "board signal layout: store 0, uv swap 1, line flag 540");

  // DMA_CONFIG1 整字写值：UV_WID 1（[31:28]）、Y_WID 2（[27:24]）、存储格式 0（[15:12]）、
  // ABANDON_EN 1（bit0）→ 0x12000001。
  Check (HrxDmaConfig1Word (lay1080.StoreFormat) == 0x12000001u,
         "board 1080p RGB: DMA_CONFIG1 word is 0x12000001 (uv_wid 1, y_wid 2, store 0, abandon 1)");
  Check (((HrxDmaConfig1Word (lay1080.StoreFormat) & HRX_CTRL_DMA_STORE_MASK) >> HRX_CTRL_DMA_STORE_SHIFT) == 0u &&
         ((HrxDmaConfig1Word (lay1080.StoreFormat) & HRX_CTRL_DMA_UV_WID_MASK) >> HRX_CTRL_DMA_UV_WID_SHIFT) == 1u &&
         ((HrxDmaConfig1Word (lay1080.StoreFormat) & HRX_CTRL_DMA_Y_WID_MASK) >> HRX_CTRL_DMA_Y_WID_SHIFT) == 2u &&
         (HrxDmaConfig1Word (lay1080.StoreFormat) & HRX_CTRL_DMA_ABANDON_EN) == 1u,
         "board 1080p RGB: DMA_CONFIG1 fields [15:12]=0, UV_WID 1, Y_WID 2, ABANDON_EN 1");

  // DMA_CONFIG6 读改写 uv_swap_en（bit9）：RGB 置 1，其余位（两个翻转使能 0x30、DMA_EN 等）不动。
  Check (HrxDmaConfig6Update (0x00000030u, lay1080.UvSwapEn) == 0x00000230u,
         "board 1080p RGB: DMA_CONFIG6 update sets bit 9 and keeps 0x30");

  // DMA_CONFIG7 整字写值：行标志行号 540 在 [31:16]、锁定帧数 2 在 [11:0] → 0x021C0002。
  Check (HrxDmaConfig7Word (lay1080.LineFlag) == 0x021C0002u,
         "board 1080p RGB: DMA_CONFIG7 word is 0x021C0002 (line flag 540, lock frames 2)");
  Check (((HrxDmaConfig7Word (lay1080.LineFlag) & HRX_CTRL_DMA_LINE_FLAG_MASK) >> HRX_CTRL_DMA_LINE_FLAG_SHIFT) == 540u &&
         (HrxDmaConfig7Word (lay1080.LineFlag) & HRX_CTRL_DMA_LOCK_FRAME_MASK) == 2u,
         "board 1080p RGB: DMA_CONFIG7 line number 540 and lock frame count 2");

  // DMA_CONFIG4 的打开位：0x1E7（bit0、1、2、5、6、7、8，七个中断）；bit3（时序不符）与
  // bit4（假帧结束）两个中断不开（frame-dma/design.md 的"配置与开始"）。
  Check (HRX_CTRL_DMA_INT_OPEN_MASK == 0x1E7u,
         "the opened interrupt bits of DMA_CONFIG4 are 0x1E7 (bits 0, 1, 2, 5, 6, 7, 8)");
  Check (HRX_CTRL_DMA_INT_OPEN_MASK ==
         (HRX_CTRL_DMA_INT_BUS_ERROR | HRX_CTRL_DMA_INT_FIFO_UNDERFLOW |
          HRX_CTRL_DMA_INT_FIFO_OVERFLOW | HRX_CTRL_DMA_INT_AXI_UNFINISH |
          HRX_CTRL_DMA_INT_LOCK_DISABLE | HRX_CTRL_DMA_INT_DMA_IDLE |
          HRX_CTRL_DMA_INT_LINE_FLAG),
         "the open mask is the union of the seven interrupt enable bits");
  Check ((HRX_CTRL_DMA_INT_OPEN_MASK & 0x00000018u) == 0u,
         "bit 3 (timing mismatch) and bit 4 (false frame end) stay closed");

  // 4:2:2（NV16）：存储格式 4，uv_swap_en 清 0（表 25-17：格式为 YCbCr422 时置 0），其余位不动。
  MakeSignal (&sig422, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_422, 24u);
  Check (HrxFrameLayoutCompute (&sig422, &lay422) == HRX_UNSUPPORTED_NONE && lay422.StoreFormat == 4u &&
         lay422.UvSwapEn == 0u && lay422.LineFlag == 540u,
         "1920x1080 4:2:2 layout: store 4, uv swap 0, line flag 540");
  Check (HrxDmaConfig1Word (lay422.StoreFormat) == 0x12004001u,
         "1920x1080 4:2:2: DMA_CONFIG1 word is 0x12004001 (store 4)");
  Check (HrxDmaConfig6Update (0x00000230u, lay422.UvSwapEn) == 0x00000030u,
         "4:2:2: DMA_CONFIG6 update clears bit 9 and keeps 0x30");
  Check (HrxDmaConfig7Word (lay422.LineFlag) == 0x021C0002u,
         "1920x1080 4:2:2: DMA_CONFIG7 word is 0x021C0002 (line flag 540, lock frames 2)");
}

// =====================================================================================================================
// 格式转换（HRX-CAP-FDMA-CONV，hrx_conv.h / hrx_conv.c 的 HrxConvPlanInit、HrxConvFrame 与
// HrxConvFillBlack）。色度与缩放规则按 frame-dma/design.md 的"格式转换"一节，
// 平均的取整 2 个 (a+b+1)>>1、4 个 (a+b+c+d+2)>>2；YCbCr 到 RGB32 与 RGB 到 YCbCr 的公式
// 与系数见 design.md"色彩"一节。真实输入见文件头的本组说明：开发板实测的 1080p 读数解码出
// 的信号描述（BGR24 源，计划生成选到 BT.709、全范围不展开的一组）与同一时序按 4:2:0 反推的
// 信号描述。
// =====================================================================================================================
static void
TestConv (void)
{
  HRX_SIGNAL sig;
  HRX_SIGNAL boardSig;
  HRX_FRAME_LAYOUT lay;
  HRX_CONV_PLAN plan;
  uint32_t status;
  uint32_t i;
  uint32_t j;
  uint32_t y;
  uint32_t u;
  uint32_t v;
  int same;

  // 全尺寸的缓冲与映射表（NV12 1920×1080：源与紧密输出各 3 110 400 字节，行距 2048 的输出
  // 3 317 760 字节）：静态数组不占栈。映射表 4 × (1920 + 1080) = 12 000 字节。
  static uint8_t  SrcNv12Full[3110400u];
  static uint8_t  DstNv12Full[3110400u];
  static uint8_t  DstNv12Pad[3317760u];
  static uint8_t  SrcRgbFull[6225920u];
  static uint8_t  DstRgbFull[8294408u];
  static uint32_t MapFull[3000u];
  static uint32_t MapS[16u];
  static uint8_t  SrcS[1024u];  // 小情形的源（最大的是 8×4 的 NV12：Y 平面 256 字节 + UV 128）
  static uint8_t  DstS[64u];
  // 九行色彩值表（design.md"色彩"一节；期望值由脚本按同一公式算出）：每行 = 输入的 B、G、R；
  // BT.601 的 Y、Cb、Cr 与再转回 RGB 的 B、G、R；BT.709 同。
  static const uint32_t ColorTable[9][15] = {
      { 255, 255, 255,  235, 128, 128,  255, 255, 255,  235, 128, 128,  255, 255, 255 },
      { 191, 191, 191,  180, 128, 128,  191, 191, 191,  180, 128, 128,  191, 191, 191 },
      {   0, 191, 191,  161,  44, 141,    0, 191, 190,  168,  44, 135,    0, 191, 189 },
      { 191, 191,   0,  131, 156,  44,  190, 191,   0,  145, 147,  44,  190, 191,   0 },
      {   0, 191,   0,  112,  73,  58,    1, 190,   0,  133,  64,  52,    1, 190,   0 },
      { 191,   0, 191,   84, 183, 198,  190,   1, 191,   63, 192, 204,  190,   1, 191 },
      {   0,   0, 191,   65, 100, 212,    1,   0, 191,   51, 109, 212,    1,   0, 191 },
      { 191,   0,   0,   35, 212, 115,  191,   0,   1,   28, 212, 121,  191,   0,   1 },
      {   0,   0,   0,   16, 128, 128,    0,   0,   0,   16, 128, 128,    0,   0,   0 },
  };

  Section ("conv");

  // ---- 情形 3（NV12 到 NV12 不缩放）：源行距 1920（1920 按 64 取整不变），全部字节填确定性
  // 图案。输出行距 1920 的转换逐字节相同；输出行距 2048 的可见字节相同、每行的填充不动。
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.YStride == 1920u &&
         lay.UvOffset == 2073600u && lay.UvStride == 1920u && lay.UvRows == 540u,
         "1920x1080 4:2:0 layout: y stride 1920, uv at 2073600 stride 1920 rows 540");
  for (i = 0u; i < 3110400u; i++) {
    SrcNv12Full[i] = (uint8_t)(i * 7u + 13u);
  }
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                            MapFull, sizeof (MapFull));
  Check (status == HRX_CONV_OK, "plan for 1920x1080 NV12 -> NV12 stride 1920 (status %u)", status);
  memset (DstNv12Full, 0xA5, sizeof (DstNv12Full));
  HrxConvFrame (&plan, SrcNv12Full, SrcNv12Full + lay.UvOffset, DstNv12Full);
  Check (memcmp (DstNv12Full, SrcNv12Full, 3110400u) == 0,
         "NV12 -> NV12 without scaling, stride 1920: the output is byte-identical");

  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 2048u, 0u,
                            MapFull, sizeof (MapFull));
  Check (status == HRX_CONV_OK, "plan for NV12 -> NV12 with output stride 2048 (status %u)", status);
  memset (DstNv12Pad, 0xA5, sizeof (DstNv12Pad));
  HrxConvFrame (&plan, SrcNv12Full, SrcNv12Full + lay.UvOffset, DstNv12Pad);
  same = 1;
  for (y = 0u; y < 1080u; y++) {
    if (memcmp (DstNv12Pad + y * 2048u, SrcNv12Full + y * 1920u, 1920u) != 0) {
      same = 0;
    }
    for (j = 1920u; j < 2048u; j++) {
      if (DstNv12Pad[y * 2048u + j] != 0xA5u) {
        same = 0;
      }
    }
  }
  for (v = 0u; v < 540u; v++) {
    if (memcmp (DstNv12Pad + 2211840u + v * 2048u, SrcNv12Full + 2073600u + v * 1920u, 1920u) != 0) {
      same = 0;
    }
    for (j = 1920u; j < 2048u; j++) {
      if (DstNv12Pad[2211840u + v * 2048u + j] != 0xA5u) {
        same = 0;
      }
    }
  }
  Check (same == 1,
         "NV12 -> NV12 with output stride 2048: the visible bytes match and the stride padding stays 0xA5");

  // ---- 情形 1（NV16 到 NV12：UV 取上下两行的平均）。4×2 的源，Y 全 100，UV 第 0 行的两个
  // 样本都是 (Cb, Cr) = (10, 200)、第 1 行都是 (13, 203)：输出 4×2 NV12 的两个样本都是
  // (12, 202)（(10 + 13 + 1) >> 1 = 12，(200 + 203 + 1) >> 1 = 202）。
  MakeSignal (&sig, 1u, 4u, 2u, 0u, HRX_COLOR_FMT_422, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.YStride == 64u &&
         lay.UvOffset == 128u && lay.UvStride == 64u && lay.UvRows == 2u,
         "4x2 4:2:2 layout: y stride 64, uv at 128 stride 64 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 100, 128u);
  SrcS[128] = 10u;
  SrcS[129] = 200u;
  SrcS[130] = 10u;
  SrcS[131] = 200u;
  SrcS[192] = 13u;
  SrcS[193] = 203u;
  SrcS[194] = 13u;
  SrcS[195] = 203u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 4u, 2u, 4u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.MapXLen == 4u && plan.MapYLen == 2u,
         "plan for 4x2 NV16 -> NV12 (status %u)", status);
  memset (DstS, 0xA5, 8u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 100u && DstS[1] == 100u && DstS[2] == 100u && DstS[3] == 100u &&
         DstS[4] == 100u && DstS[5] == 100u && DstS[6] == 100u && DstS[7] == 100u,
         "NV16 -> NV12: Y is copied row by row (all 100)");
  Check (DstS[8] == 12u && DstS[9] == 202u && DstS[10] == 12u && DstS[11] == 202u,
         "NV16 -> NV12: UV is the average of the two source chroma rows, (10+13+1)>>1 = 12, (200+203+1)>>1 = 202");

  // ---- 情形 2（NV24 到 NV12：UV 取 2×2 的平均）。4×2 的源，两个 2×2 块的 Cb 都是
  // 10、11、12、13：输出 NV12 的两个样本的 Cb 都是 12（(10 + 11 + 12 + 13 + 2) >> 2 = 12）；
  // Cr 200、201、202、203 → 202。
  MakeSignal (&sig, 1u, 4u, 2u, 0u, HRX_COLOR_FMT_444, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u &&
         lay.UvStride == 64u && lay.UvRows == 2u,
         "4x2 4:4:4 layout: uv at 128 stride 64 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 90, 128u);
  SrcS[128] = 10u;
  SrcS[129] = 200u;
  SrcS[130] = 11u;
  SrcS[131] = 201u;
  SrcS[132] = 10u;
  SrcS[133] = 200u;
  SrcS[134] = 11u;
  SrcS[135] = 201u;
  SrcS[192] = 12u;
  SrcS[193] = 202u;
  SrcS[194] = 13u;
  SrcS[195] = 203u;
  SrcS[196] = 12u;
  SrcS[197] = 202u;
  SrcS[198] = 13u;
  SrcS[199] = 203u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 4u, 2u, 4u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 4x2 NV24 -> NV12 (status %u)", status);
  memset (DstS, 0xA5, 12u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 90u && DstS[3] == 90u && DstS[7] == 90u,
         "NV24 -> NV12: Y is copied (all 90)");
  Check (DstS[8] == 12u && DstS[9] == 202u && DstS[10] == 12u && DstS[11] == 202u,
         "NV24 -> NV12: UV is the 2x2 average, (10+11+12+13+2)>>2 = 12, (200+201+202+203+2)>>2 = 202");

  // ---- 情形 4（NV12 到 YUY2）：Y 与 Cb、Cr 交织，第 0、1 行用同一行色度（UV 第 0 行的
  // 四个样本都是 (30, 40)），第 2、3 行用 UV 第 1 行（都是 (50, 60)）。Y(x, y) = 50 + 64y + x。
  MakeSignal (&sig, 1u, 8u, 4u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.YStride == 64u &&
         lay.UvOffset == 256u && lay.UvRows == 2u,
         "8x4 4:2:0 layout: y stride 64, uv at 256 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  for (i = 0u; i < 256u; i++) {
    SrcS[i] = (uint8_t)(50u + i);
  }
  for (u = 0u; u < 4u; u++) {
    SrcS[256u + 2u * u] = 30u;
    SrcS[257u + 2u * u] = 40u;
    SrcS[320u + 2u * u] = 50u;
    SrcS[321u + 2u * u] = 60u;
  }
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_YUY2, 8u, 4u, 16u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 8x4 NV12 -> YUY2 (status %u)", status);
  memset (DstS, 0xA5, 64u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 50u && DstS[2] == 51u && DstS[4] == 52u && DstS[48] == 242u && DstS[50] == 243u,
         "NV12 -> YUY2: Y0 and Y1 interleave with Cb and Cr (Y(x, y) = 50 + 64y + x)");
  same = 1;
  for (y = 0u; y < 4u; y++) {
    uint32_t cb = (y < 2u) ? 30u : 50u;
    uint32_t cr = (y < 2u) ? 40u : 60u;

    for (u = 0u; u < 4u; u++) {
      if (DstS[y * 16u + 4u * u + 1u] != cb || DstS[y * 16u + 4u * u + 3u] != cr) {
        same = 0;
      }
    }
  }
  Check (same == 1, "NV12 -> YUY2: rows 0 and 1 use chroma row 0 (30, 40), rows 2 and 3 row 1 (50, 60)");

  // ---- 情形 5（缩放）：映射表按最近邻（MapX[x] = floor(x × 源宽 ÷ 输出宽)，MapY 同理）。
  // 真实输入的反推值：开发板实测的 1080p 读数（BoardRawDiag）的宽高按 4:2:0 反推，1920×1080
  // → 1280×720 的 MapX[1279] = 1918、MapY[719] = 1078；1280×720 → 1920×1080 的 MapX[1919] =
  // 1279、MapY[1079] = 719。
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "1920x1080 4:2:0 layout ok");
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1280u, 720u, 1280u, 0u,
                            MapFull, sizeof (MapFull));
  Check (status == HRX_CONV_OK && plan.MapXLen == 1280u && plan.MapYLen == 720u &&
         plan.MapX[0] == 0u && plan.MapY[0] == 0u &&
         plan.MapX[1279] == 1918u && plan.MapY[719] == 1078u,
         "1920x1080 -> 1280x720: MapX[1279] = 1918, MapY[719] = 1078 (floor(x * 1920 / 1280))");
  MakeSignal (&sig, 1u, 1280u, 720u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "1280x720 4:2:0 layout ok");
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                            MapFull, sizeof (MapFull));
  Check (status == HRX_CONV_OK && plan.MapX[1919] == 1279u && plan.MapY[1079] == 719u,
         "1280x720 -> 1920x1080: MapX[1919] = 1279, MapY[1079] = 719 (floor(x * 1280 / 1920))");

  // 缩放的整帧核对（缩小两向）：源 4×2 NV12 → 输出 2×2 NV12。MapX = 0、2，MapY = 0、1：
  // 输出像素 (0,0)、(1,0)、(0,1)、(1,1) 取源 (0,0)、(2,0)、(0,1)、(2,1)；色度样本是四个映射
  // 像素的色度的平均，Cb 为 (10, 13, 10, 13) → 12、Cr 为 (200, 203, 200, 203) → 202。
  MakeSignal (&sig, 1u, 4u, 2u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u && lay.UvRows == 1u,
         "4x2 4:2:0 layout: uv at 128 rows 1");
  memset (SrcS, 0, sizeof (SrcS));
  for (i = 0u; i < 128u; i++) {
    SrcS[i] = (uint8_t)(60u + i);
  }
  SrcS[128] = 10u;
  SrcS[129] = 200u;
  SrcS[130] = 13u;
  SrcS[131] = 203u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 2u, 2u, 2u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.MapX[0] == 0u && plan.MapX[1] == 2u && plan.MapY[1] == 1u,
         "plan for 4x2 -> 2x2: MapX = 0, 2; MapY = 0, 1");
  memset (DstS, 0xA5, 8u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 60u && DstS[1] == 62u && DstS[2] == 124u && DstS[3] == 126u,
         "4x2 -> 2x2 NV12: Y of the mapped source pixels (60, 62, 124, 126)");
  Check (DstS[4] == 12u && DstS[5] == 202u,
         "4x2 -> 2x2 NV12: chroma is the average of the four mapped pixels, Cb 12, Cr 202");

  // 放大一向：源 2×2 NV12 → 输出 4×2 NV12。MapX = 0、0、1、1，MapY = 0、1：Y 行为
  // 70、70、71、71 与 134、134、135、135；源只有一个色度样本 (10, 200)，四个输出像素都映射
  // 到它，输出 UV 的两个样本都是 (10, 200)。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u && lay.UvRows == 1u,
         "2x2 4:2:0 layout: uv at 128 rows 1");
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[0] = 70u;
  SrcS[1] = 71u;
  SrcS[64] = 134u;
  SrcS[65] = 135u;
  SrcS[128] = 10u;
  SrcS[129] = 200u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 4u, 2u, 4u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.MapX[0] == 0u && plan.MapX[2] == 1u && plan.MapY[1] == 1u,
         "plan for 2x2 -> 4x2: MapX = 0, 0, 1, 1; MapY = 0, 1");
  memset (DstS, 0xA5, 12u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 70u && DstS[1] == 70u && DstS[2] == 71u && DstS[3] == 71u &&
         DstS[4] == 134u && DstS[5] == 134u && DstS[6] == 135u && DstS[7] == 135u,
         "2x2 -> 4x2 NV12: each source pixel fills the output pixels mapped to it");
  Check (DstS[8] == 10u && DstS[9] == 200u && DstS[10] == 10u && DstS[11] == 200u,
         "2x2 -> 4x2 NV12: both output chroma samples repeat the one source sample they cover");

  // ---- 情形 6（黑帧）：NV12 为 Y = 16、UV = 128；YUY2 为 16、128 交织；RGB32 为 0、0、0、
  // 0xFF。RGB32 自下而上：第 0 行写在缓冲的最后一行（两种行序内容相同，核对全部字节都写了）。
  memset (DstS, 0xA5, 64u);
  HrxConvFillBlack (HRX_CONV_OUT_NV12, 8u, 4u, 8u, 0u, DstS);
  Check (DstS[0] == 16u && DstS[1] == 16u && DstS[2] == 16u && DstS[3] == 16u &&
         DstS[4] == 16u && DstS[5] == 16u && DstS[6] == 16u && DstS[7] == 16u,
         "NV12 black frame: the first 8 bytes are Y = 16");
  same = 1;
  for (i = 8u; i < 32u; i++) {
    if (DstS[i] != 16u) { same = 0; }
  }
  for (i = 32u; i < 48u; i++) {
    if (DstS[i] != 128u) { same = 0; }
  }
  Check (same == 1 && DstS[48] == 0xA5u && DstS[63] == 0xA5u,
         "NV12 black frame: the Y plane is 16, the UV plane (at 4 x stride) is 128, bytes past the frame stay");
  // 输出缓冲为 NULL：直接返回，不写（能运行到下一句即通过）
  HrxConvFillBlack (HRX_CONV_OUT_NV12, 8u, 4u, 8u, 0u, NULL);
  Check (1, "NV12 black frame with a NULL output buffer returns without writing");
  memset (DstS, 0xA5, 64u);
  HrxConvFillBlack (HRX_CONV_OUT_YUY2, 8u, 4u, 16u, 0u, DstS);
  Check (DstS[0] == 16u && DstS[1] == 128u && DstS[2] == 16u && DstS[3] == 128u &&
         DstS[4] == 16u && DstS[5] == 128u && DstS[6] == 16u && DstS[7] == 128u,
         "YUY2 black frame: the first 8 bytes are 16, 128, 16, 128, 16, 128, 16, 128");
  same = 1;
  for (i = 8u; i < 64u; i++) {
    if (DstS[i] != (((i & 1u) == 0u) ? 16u : 128u)) { same = 0; }
  }
  Check (same == 1, "YUY2 black frame: every row is 16, 128 alternating (Cb = Cr = 128)");
  memset (DstS, 0xA5, 64u);
  HrxConvFillBlack (HRX_CONV_OUT_RGB32, 2u, 4u, 8u, 1u, DstS);
  Check (DstS[0] == 0u && DstS[1] == 0u && DstS[2] == 0u && DstS[3] == 0xFFu &&
         DstS[4] == 0u && DstS[5] == 0u && DstS[6] == 0u && DstS[7] == 0xFFu,
         "RGB32 black frame: the first 8 bytes are 0, 0, 0, 0xFF twice");
  same = 1;
  for (i = 8u; i < 32u; i++) {
    if (DstS[i] != (((i & 3u) == 3u) ? 0xFFu : 0u)) { same = 0; }
  }
  Check (same == 1 && DstS[32] == 0xA5u,
         "RGB32 black frame bottom-up: all four rows written, bytes past the 4 x stride frame stay");

  // RGB32 自下而上（转换，非黑帧）：源 2×2 NV16，第 0 行 Y = 161、UV 第 0 行 = (44, 141)
  // （黄），第 1 行 Y = 16、UV 第 1 行 = (128, 128)（黑）；BottomUp = 1 时输出第 0 行（黄）
  // 写在缓冲的末 8 字节，第 1 行（黑）写在首 8 字节。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_422, 24u);
  sig.QuantRange = HRX_RANGE_LIMITED;
  sig.ChromaStandard = HRX_CHROMA_BT601;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u && lay.UvRows == 2u,
         "2x2 4:2:2 layout: uv at 128 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 161u, 64u);
  memset (SrcS + 64u, 16u, 64u);
  SrcS[128] = 44u;
  SrcS[129] = 141u;
  SrcS[192] = 128u;
  SrcS[193] = 128u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 1u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.BottomUp == 1u, "plan for RGB32 bottom-up (status %u)", status);
  memset (DstS, 0xA5, 16u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 0u && DstS[2] == 0u && DstS[3] == 0xFFu &&
         DstS[4] == 0u && DstS[5] == 0u && DstS[6] == 0u && DstS[7] == 0xFFu &&
         DstS[8] == 0u && DstS[9] == 191u && DstS[10] == 190u && DstS[11] == 0xFFu &&
         DstS[12] == 0u && DstS[13] == 191u && DstS[14] == 190u && DstS[15] == 0xFFu,
         "RGB32 bottom-up: output row 0 (yellow, B G R = 0 191 190) is written to the last 8 bytes, row 1 (black) to the first");

  // ---- YCbCr 到 RGB32（design.md"色彩"一节的公式与系数表）。有限范围 BT.601：
  // 白 (235, 128, 128) → (255, 255, 255)、黑 (16, 128, 128) → (0, 0, 0)、黄 (161, 44, 141) →
  // (190, 191, 0)（表"BT.601 再转回 RGB"列的三个值）。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_420, 24u);
  sig.QuantRange = HRX_RANGE_LIMITED;
  sig.ChromaStandard = HRX_CHROMA_BT601;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "2x2 4:2:0 layout ok");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 235u, 128u);
  SrcS[128] = 128u;
  SrcS[129] = 128u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.ChromaStandard == HRX_CHROMA_BT601 &&
         plan.QuantRange == HRX_RANGE_LIMITED,
         "plan carries the color info of the signal (BT.601, limited)");
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 255u && DstS[1] == 255u && DstS[2] == 255u && DstS[3] == 0xFFu &&
         DstS[4] == 255u && DstS[5] == 255u && DstS[6] == 255u && DstS[7] == 0xFFu,
         "limited BT.601 (235, 128, 128) -> RGB 255, 255, 255 (white)");
  memset (SrcS, 16u, 128u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 0u && DstS[2] == 0u && DstS[3] == 0xFFu &&
         DstS[4] == 0u && DstS[5] == 0u && DstS[6] == 0u && DstS[7] == 0xFFu,
         "limited BT.601 (16, 128, 128) -> RGB 0, 0, 0 (black)");
  memset (SrcS, 161u, 128u);
  SrcS[128] = 44u;
  SrcS[129] = 141u;
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 191u && DstS[2] == 190u && DstS[3] == 0xFFu,
         "limited BT.601 (161, 44, 141) -> RGB 190, 191, 0 (yellow 75%)");

  // 有限范围 BT.709：黄 (168, 44, 135) → (189, 191, 0)（"BT.709 再转回 RGB"列）。
  sig.ChromaStandard = HRX_CHROMA_BT709;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.ChromaStandard == HRX_CHROMA_BT709,
         "plan re-initialized with BT.709");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 168u, 128u);
  SrcS[128] = 44u;
  SrcS[129] = 135u;
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 191u && DstS[2] == 189u && DstS[3] == 0xFFu,
         "limited BT.709 (168, 44, 135) -> RGB 189, 191, 0 (yellow 75%)");

  // 全范围 BT.709（t = 256 × Y，"全范围"一列）：白 (255, 128, 128) → (255, 255, 255)、
  // 黑 (0, 128, 128) → (0, 0, 0)、灰 (128, 128, 128) → (128, 128, 128)。
  sig.QuantRange = HRX_RANGE_FULL;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.QuantRange == HRX_RANGE_FULL, "plan with full range");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 255u, 128u);
  SrcS[128] = 128u;
  SrcS[129] = 128u;
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 255u && DstS[1] == 255u && DstS[2] == 255u && DstS[3] == 0xFFu,
         "full-range BT.709 (255, 128, 128) -> RGB 255, 255, 255");
  memset (SrcS, 0u, 128u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 0u && DstS[2] == 0u && DstS[3] == 0xFFu,
         "full-range BT.709 (0, 128, 128) -> RGB 0, 0, 0");
  memset (SrcS, 128u, 128u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 128u && DstS[1] == 128u && DstS[2] == 128u && DstS[3] == 0xFFu,
         "full-range BT.709 (128, 128, 128) -> RGB 128, 128, 128");

  // 量化范围为 DEFAULT（枚举的其余取值，按有限范围处理）：Y = 161、(44, 141)、BT.601 的结果
  // 与有限范围相同。
  sig.QuantRange = HRX_RANGE_DEFAULT;
  sig.ChromaStandard = HRX_CHROMA_BT601;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.QuantRange == HRX_RANGE_DEFAULT, "plan with the default range");
  memset (SrcS, 0, sizeof (SrcS));
  memset (SrcS, 161u, 128u);
  SrcS[128] = 44u;
  SrcS[129] = 141u;
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 191u && DstS[2] == 190u && DstS[3] == 0xFFu,
         "default range is treated as limited: (161, 44, 141) -> RGB 190, 191, 0");

  // NV24（4:4:4）源到 RGB32：逐像素取自己的色度。2×2 的四个像素按 design.md"色彩"一节表的
  // 四行再转回值核对：黄 (161, 44, 141) → (190, 191, 0)、青 (131, 156, 44) → (0, 191, 190)、
  // 红 (65, 100, 212) → (191, 0, 1)、蓝 (35, 212, 115) → (1, 0, 191)（有限范围 BT.601）。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_444, 24u);
  sig.QuantRange = HRX_RANGE_LIMITED;
  sig.ChromaStandard = HRX_CHROMA_BT601;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u &&
         lay.UvStride == 64u && lay.UvRows == 2u,
         "2x2 4:4:4 layout: uv at 128 stride 64 rows 2");
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[0] = 161u;
  SrcS[1] = 131u;
  SrcS[64] = 65u;
  SrcS[65] = 35u;
  SrcS[128] = 44u;
  SrcS[129] = 141u;
  SrcS[130] = 156u;
  SrcS[131] = 44u;
  SrcS[192] = 100u;
  SrcS[193] = 212u;
  SrcS[194] = 212u;
  SrcS[195] = 115u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 2x2 NV24 -> RGB32 (status %u)", status);
  memset (DstS, 0xA5, 16u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 191u && DstS[2] == 190u && DstS[3] == 0xFFu &&
         DstS[4] == 190u && DstS[5] == 191u && DstS[6] == 0u && DstS[7] == 0xFFu &&
         DstS[8] == 1u && DstS[9] == 0u && DstS[10] == 191u && DstS[11] == 0xFFu &&
         DstS[12] == 191u && DstS[13] == 0u && DstS[14] == 1u && DstS[15] == 0xFFu,
         "NV24 -> RGB32: every pixel takes its own chroma (yellow, cyan, red, blue of the HRX-CAP.T37 table)");

  // ---- BGR24 输入（design.md"色彩"一节的公式与系数表；期望值由脚本按同一公式算出）。
  // 2×2 的 BGR24 源：存储格式 0，YStride = 64，每像素 B、G、R 三字节，没有 UV 平面。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_RGB, 24u);
  sig.QuantRange = HRX_RANGE_FULL;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.StoreFormat == 0u &&
         lay.YStride == 64u && lay.UvOffset == 0u && lay.UvRows == 0u,
         "2x2 RGB layout: store 0, y stride 64, no uv plane");

  // 到 RGB32：B、G、R 原样，第 4 字节 0xFF；自下而上 2×2 的逐字节结果——源四像素的
  // BGR = (1,2,3)、(4,5,6)、(7,8,9)、(10,11,12)，输出第 0 行写在缓冲的末 8 字节。
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[0] = 1u; SrcS[1] = 2u; SrcS[2] = 3u;
  SrcS[3] = 4u; SrcS[4] = 5u; SrcS[5] = 6u;
  SrcS[64] = 7u; SrcS[65] = 8u; SrcS[66] = 9u;
  SrcS[67] = 10u; SrcS[68] = 11u; SrcS[69] = 12u;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 1u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.BottomUp == 1u,
         "plan for 2x2 BGR24 -> RGB32 bottom-up (status %u)", status);
  memset (DstS, 0xA5, 16u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 7u && DstS[1] == 8u && DstS[2] == 9u && DstS[3] == 0xFFu &&
         DstS[4] == 10u && DstS[5] == 11u && DstS[6] == 12u && DstS[7] == 0xFFu &&
         DstS[8] == 1u && DstS[9] == 2u && DstS[10] == 3u && DstS[11] == 0xFFu &&
         DstS[12] == 4u && DstS[13] == 5u && DstS[14] == 6u && DstS[15] == 0xFFu,
         "BGR24 -> RGB32 bottom-up: source row 1 (B G R 0xFF per pixel) lands in the first 8 bytes, row 0 in the last");

  // 有限范围展开：分量小于 16 取 0，否则 min(255, ((v − 16) × 298 + 128) >> 8)。
  // 输入 16 → 0、235 → 255、126 → 128、10 → 0、240 → 255（另核 0、17、255）。
  sig.QuantRange = HRX_RANGE_LIMITED;
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK && plan.QuantRange == HRX_RANGE_LIMITED,
         "plan for limited-range BGR24 -> RGB32 (status %u)", status);
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[0] = 16u; SrcS[1] = 235u; SrcS[2] = 126u;    // → 0、255、128
  SrcS[3] = 10u; SrcS[4] = 240u; SrcS[5] = 255u;    // → 0、255、255
  SrcS[65] = 17u; SrcS[66] = 235u;                  // → 1、255（B = 0 → 0）
  SrcS[67] = 126u; SrcS[68] = 16u; SrcS[69] = 10u;  // → 128、0、0
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 0u && DstS[1] == 255u && DstS[2] == 128u && DstS[3] == 0xFFu &&
         DstS[4] == 0u && DstS[5] == 255u && DstS[6] == 255u && DstS[7] == 0xFFu &&
         DstS[8] == 0u && DstS[9] == 1u && DstS[10] == 255u && DstS[11] == 0xFFu &&
         DstS[12] == 128u && DstS[13] == 0u && DstS[14] == 0u && DstS[15] == 0xFFu,
         "limited RGB expands to full range: 16->0, 235->255, 126->128, 10->0, 240->255 (0->0, 17->1)");

  // 九行色彩值表（全范围 RGB 输入）：2×2 的源四像素同色到 NV12，Y 平面与 UV 样本即
  // "BT.601 YCbCr"与"BT.709 YCbCr"两列，设信号描述的色度标准后各生成一次计划；
  // 同一组 Y、Cb、Cr 经 NV24 源到 RGB32 给出"再转回 RGB"列。
  sig.QuantRange = HRX_RANGE_FULL;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "2x2 RGB layout ok");
  for (j = 0u; j < 2u; j++) {
    uint32_t col = 3u + j * 6u;
    sig.ChromaStandard = (j == 0u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709;
    status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 2u, 2u, 2u, 0u, MapS, sizeof (MapS));
    Check (status == HRX_CONV_OK && plan.ChromaStandard == sig.ChromaStandard &&
           plan.QuantRange == HRX_RANGE_FULL,
           "plan for the color table std %u: BGR24 -> NV12, full range (status %u)", j, status);
    for (i = 0u; i < 9u; i++) {
      uint32_t yv = ColorTable[i][col];
      uint32_t cbv = ColorTable[i][col + 1u];
      uint32_t crv = ColorTable[i][col + 2u];

      SrcS[0] = (uint8_t)ColorTable[i][0];
      SrcS[1] = (uint8_t)ColorTable[i][1];
      SrcS[2] = (uint8_t)ColorTable[i][2];
      SrcS[3] = SrcS[0]; SrcS[4] = SrcS[1]; SrcS[5] = SrcS[2];
      SrcS[64] = SrcS[0]; SrcS[65] = SrcS[1]; SrcS[66] = SrcS[2];
      SrcS[67] = SrcS[0]; SrcS[68] = SrcS[1]; SrcS[69] = SrcS[2];
      memset (DstS, 0xA5, 8u);
      HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
      Check (DstS[0] == yv && DstS[1] == yv && DstS[2] == yv && DstS[3] == yv &&
             DstS[4] == cbv && DstS[5] == crv,
             "color row %u std %u: BGR24 (%u,%u,%u) -> BT.%s YCbCr (%u,%u,%u)",
             i, j, ColorTable[i][0], ColorTable[i][1], ColorTable[i][2],
             (j == 0u) ? "601" : "709", yv, cbv, crv);
    }
  }
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_444, 24u);
  sig.QuantRange = HRX_RANGE_LIMITED;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE && lay.UvOffset == 128u &&
         lay.UvStride == 64u && lay.UvRows == 2u,
         "2x2 4:4:4 layout for the roundtrip: uv at 128 stride 64 rows 2");
  for (i = 0u; i < 9u; i++) {
    for (j = 0u; j < 2u; j++) {
      uint32_t col = 3u + j * 6u;
      uint32_t yv = ColorTable[i][col];
      uint32_t cbv = ColorTable[i][col + 1u];
      uint32_t crv = ColorTable[i][col + 2u];

      sig.ChromaStandard = (j == 0u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709;
      memset (SrcS, 0, sizeof (SrcS));
      SrcS[0] = (uint8_t)yv; SrcS[1] = (uint8_t)yv;
      SrcS[64] = (uint8_t)yv; SrcS[65] = (uint8_t)yv;
      SrcS[128] = (uint8_t)cbv; SrcS[129] = (uint8_t)crv;
      SrcS[130] = (uint8_t)cbv; SrcS[131] = (uint8_t)crv;
      SrcS[192] = (uint8_t)cbv; SrcS[193] = (uint8_t)crv;
      SrcS[194] = (uint8_t)cbv; SrcS[195] = (uint8_t)crv;
      status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 2u, 2u, 8u, 0u, MapS, sizeof (MapS));
      Check (status == HRX_CONV_OK, "color row %u std %u: plan for NV24 -> RGB32 (status %u)", i, j, status);
      memset (DstS, 0xA5, 16u);
      HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
      Check (DstS[0] == ColorTable[i][col + 3u] && DstS[1] == ColorTable[i][col + 4u] &&
             DstS[2] == ColorTable[i][col + 5u] && DstS[3] == 0xFFu &&
             DstS[4] == ColorTable[i][col + 3u] && DstS[5] == ColorTable[i][col + 4u] &&
             DstS[6] == ColorTable[i][col + 5u] && DstS[7] == 0xFFu &&
             DstS[8] == ColorTable[i][col + 3u] && DstS[9] == ColorTable[i][col + 4u] &&
             DstS[10] == ColorTable[i][col + 5u] && DstS[11] == 0xFFu &&
             DstS[12] == ColorTable[i][col + 3u] && DstS[13] == ColorTable[i][col + 4u] &&
             DstS[14] == ColorTable[i][col + 5u] && DstS[15] == 0xFFu,
             "color row %u: limited BT.%s YCbCr (%u,%u,%u) converts back to RGB (R %u, G %u, B %u)",
             i, (j == 0u) ? "601" : "709", yv, cbv, crv,
             ColorTable[i][col + 5u], ColorTable[i][col + 4u], ColorTable[i][col + 3u]);
    }
  }

  // BGR24 到 NV12、YUY2 的色度平均（"组合"一节：RGB 源的色度是它自己的；NV12 输出取 2×2
  // 平均，YUY2 取水平 2 个）。四像素为黑 (0,0,0)、红 (255,0,0)、绿 (0,255,0)、蓝 (0,0,255)
  // （BGR24 按 B、G、R 存），全范围 BT.601 的逐像素 YCbCr = (16,128,128)、(82,90,240)、
  // (144,54,34)、(41,240,110)（脚本算出）。
  MakeSignal (&sig, 1u, 2u, 2u, 0u, HRX_COLOR_FMT_RGB, 24u);
  sig.QuantRange = HRX_RANGE_FULL;
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "2x2 RGB layout ok");
  memset (SrcS, 0, sizeof (SrcS));
  SrcS[5] = 255u;    // 像素 (1,0) 红：BGR = 0、0、255
  SrcS[65] = 255u;   // 像素 (0,1) 绿：BGR = 0、255、0
  SrcS[67] = 255u;   // 像素 (1,1) 蓝：BGR = 255、0、0
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 2u, 2u, 2u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 2x2 BGR24 -> NV12 averaging (status %u)", status);
  memset (DstS, 0xA5, 8u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 16u && DstS[1] == 82u && DstS[2] == 144u && DstS[3] == 41u,
         "BGR24 -> NV12: Y of black, red, green, blue is 16, 82, 144, 41");
  Check (DstS[4] == 128u && DstS[5] == 128u,
         "BGR24 -> NV12: the UV sample is the 2x2 average of the four per-pixel chromas (128, 128)");
  status = HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_YUY2, 2u, 2u, 4u, 0u, MapS, sizeof (MapS));
  Check (status == HRX_CONV_OK, "plan for 2x2 BGR24 -> YUY2 (status %u)", status);
  memset (DstS, 0xA5, 8u);
  HrxConvFrame (&plan, SrcS, SrcS + lay.UvOffset, DstS);
  Check (DstS[0] == 16u && DstS[1] == 109u && DstS[2] == 82u && DstS[3] == 184u &&
         DstS[4] == 144u && DstS[5] == 147u && DstS[6] == 41u && DstS[7] == 72u,
         "BGR24 -> YUY2: each row carries Y0, Cb, Y1, Cr with the horizontal chroma average (109, 184; 147, 72)");

  // ---- 情形 7 与各条拒绝：输出宽 1919（奇数）、输出高奇数、宽高为 0、输出格式不在三种之内、
  // 行距小于该格式的最小行距、映射表内存不足（差一字节）、映射表为 NULL；信号描述与布局的
  // 色彩格式不一致判 HRX_CONV_SRC_MISMATCH；真实输入：开发板实测的 1080p 读数解码出的信号
  // 描述（BGR24 源）三种输出的计划都能生成，选到 BT.709、全范围不展开的一组。
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_420, 24u);
  Check (HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE, "1920x1080 4:2:0 layout ok");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1919u, 1080u, 1919u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_DIMS,
         "output width 1919 (odd) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1081u, 1920u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_DIMS,
         "output height 1081 (odd) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 0u, 0u, 0u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_DIMS,
         "output width and height 0 are rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, 99u, 1920u, 1080u, 1920u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_FORMAT,
         "output format 99 is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1919u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_STRIDE,
         "NV12 stride 1919 (below the width) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_YUY2, 1920u, 1080u, 3839u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_STRIDE,
         "YUY2 stride 3839 (below 2 x width) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_RGB32, 1920u, 1080u, 7679u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OUT_STRIDE,
         "RGB32 stride 7679 (below 4 x width) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                          MapFull, 11999u) == HRX_CONV_MAP_SPACE,
         "map storage 11999 bytes (one short of 4 x (1920 + 1080)) is rejected");
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                          NULL, 12000u) == HRX_CONV_MAP_SPACE,
         "a null map storage is rejected");
  HrxSignalDecode (&BoardRawDiag, &boardSig);
  Check (boardSig.Locked == 1u && boardSig.Width == 1920u && boardSig.Height == 1080u &&
         boardSig.ColorFormat == HRX_COLOR_FMT_RGB && boardSig.QuantRange == HRX_RANGE_FULL &&
         boardSig.ChromaStandard == HRX_CHROMA_BT709,
         "board reading decodes to locked 1920x1080 RGB, full range, BT.709 (the real input)");
  Check (HrxFrameLayoutCompute (&boardSig, &lay) == HRX_UNSUPPORTED_NONE && lay.StoreFormat == 0u,
         "board signal layout: BGR24 (store 0)");
  Check (HrxConvPlanInit (&plan, &boardSig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OK &&
         plan.ChromaStandard == HRX_CHROMA_BT709 && plan.QuantRange == HRX_RANGE_FULL,
         "board RGB source: the NV12 plan is built and selects BT.709 without expansion");
  Check (HrxConvPlanInit (&plan, &boardSig, &lay, HRX_CONV_OUT_YUY2, 1920u, 1080u, 3840u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OK &&
         HrxConvPlanInit (&plan, &boardSig, &lay, HRX_CONV_OUT_RGB32, 1920u, 1080u, 7680u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_OK,
         "board RGB source: YUY2 and RGB32 plans are built as well");
  // 开发板实测的 1920×1080 全范围 BT.709 BGR24 布局；画面是合成的八条静态 75% 彩条。
  // 三种格式逐像素核对既有 ColorTable，帧尾的哨兵同时检查写入没有超过协商的大小。
  for (y = 0u; y < 1080u; y++) {
    for (i = 0u; i < 1920u; i++) {
      uint32_t bar = i / 240u + 1u;
      uint8_t *p = SrcRgbFull + y * lay.YStride + i * 3u;

      p[0] = (uint8_t)ColorTable[bar][0];
      p[1] = (uint8_t)ColorTable[bar][1];
      p[2] = (uint8_t)ColorTable[bar][2];
    }
  }
  for (j = 0u; j < 3u; j++) {
    static const uint32_t ImageBytes[3] = { 3110400u, 4147200u, 8294400u };
    uint32_t stride = HrxPinStride (0, j, 1920u);

    status = HrxConvPlanInit (&plan, &boardSig, &lay, j, 1920u, 1080u, stride,
                              (j == HRX_CONV_OUT_RGB32) ? 1u : 0u, MapFull, sizeof (MapFull));
    Check (status == HRX_CONV_OK && HrxModeImageBytes (j, 1920u, 1080u) == ImageBytes[j],
           "1080p RGB bars format %u: plan ok, negotiated DataUsed %u", j, ImageBytes[j]);
    memset (DstRgbFull, 0xA5, sizeof (DstRgbFull));
    HrxConvFrame (&plan, SrcRgbFull, SrcRgbFull, DstRgbFull);
    same = 1;
    for (y = 0u; y < 1080u; y++) {
      for (i = 0u; i < 1920u; i++) {
        uint32_t bar = i / 240u + 1u;
        const uint32_t *color = ColorTable[bar];
        const uint8_t *p = DstRgbFull + y * stride;

        if (j == HRX_CONV_OUT_NV12) {
          const uint8_t *uv = DstRgbFull + 2073600u + (y / 2u) * stride + (i & ~1u);

          if (p[i] != color[9] || uv[0] != color[10] || uv[1] != color[11]) { same = 0; }
        } else if (j == HRX_CONV_OUT_YUY2) {
          const uint8_t *pair = p + (i & ~1u) * 2u;

          if (p[i * 2u] != color[9] || pair[1] != color[10] || pair[3] != color[11]) { same = 0; }
        } else {
          p += i * 4u;
          if (p[0] != color[0] || p[1] != color[1] || p[2] != color[2] || p[3] != 255u) { same = 0; }
        }
      }
    }
    Check (same && DstRgbFull[ImageBytes[j]] == 0xA5u,
           "1080p RGB bars format %u: all pixels match the existing color table, frame tail intact", j);
    {
      // 对照验证：按 64 位整块复制到独立池缓冲后转换（模拟旧池副本路径），以及直接读帧缓冲分四段
      // 行范围转换（HrxConvRows：[0,270)、[270,540)、[540,810)、[810,1080)），三者输出逐字节相同。
      static uint64_t StageWords[6225920u / 8u];
      static uint8_t  DstStaged[8294408u];
      static uint8_t  DstBands[8294408u];
      const uint64_t *srcWords = (const uint64_t *)(const void *)SrcRgbFull;
      uint32_t        w;

      for (w = 0u; w < 6225920u / 8u; w++) {
        StageWords[w] = srcWords[w];
      }
      memset (DstStaged, 0xA5, sizeof (DstStaged));
      HrxConvFrame (&plan, StageWords, StageWords, DstStaged);
      Check (memcmp (DstStaged, DstRgbFull, ImageBytes[j] + 8u) == 0,
             "1080p RGB bars format %u: staged pool copy vs direct frame buffer is byte-identical (%u bytes)",
             j, ImageBytes[j]);

      memset (DstBands, 0xA5, sizeof (DstBands));
      HrxConvRows (&plan, SrcRgbFull, SrcRgbFull, DstBands, 0u, 270u);
      HrxConvRows (&plan, SrcRgbFull, SrcRgbFull, DstBands, 270u, 540u);
      HrxConvRows (&plan, SrcRgbFull, SrcRgbFull, DstBands, 540u, 810u);
      HrxConvRows (&plan, SrcRgbFull, SrcRgbFull, DstBands, 810u, 1080u);
      Check (memcmp (DstBands, DstRgbFull, ImageBytes[j] + 8u) == 0,
             "1080p RGB bars format %u: 4-band HrxConvRows matches full-frame HrxConvFrame byte-for-byte",
             j);
    }
  }
  // 行范围边界检查与主机转换耗时测量（供参考，不作为通过阈值）。
  {
    static uint8_t GuardDst[64u];
    long long      freq = 0, t0 = 0, t1 = 0;
    double         us[3] = { 0.0, 0.0, 0.0 };
    uint32_t       fmt, iter;

    MakeSignal (&sig, 1u, 4u, 4u, 0u, HRX_COLOR_FMT_420, 24u);
    HrxFrameLayoutCompute (&sig, &lay);
    HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 4u, 4u, 4u, 0u, MapS, sizeof (MapS));
    memset (GuardDst, 0x5Au, sizeof (GuardDst));
    HrxConvRows (&plan, SrcS, SrcS + lay.UvOffset, GuardDst, 2u, 2u);
    HrxConvRows (&plan, SrcS, SrcS + lay.UvOffset, GuardDst, 3u, 1u);
    HrxConvRows (&plan, SrcS, SrcS + lay.UvOffset, GuardDst, 1u, 3u);
    same = 1;
    for (i = 0u; i < sizeof (GuardDst); i++) {
      if (GuardDst[i] != 0x5Au) { same = 0; }
    }
    Check (same == 1, "HrxConvRows: empty ranges and odd NV12 row bounds leave Dst untouched");

    QueryPerformanceFrequency (&freq);
    for (fmt = 0u; fmt < 3u; fmt++) {
      uint32_t stride = HrxPinStride (0, fmt, 1920u);

      HrxFrameLayoutCompute (&boardSig, &lay);
      HrxConvPlanInit (&plan, &boardSig, &lay, fmt, 1920u, 1080u, stride,
                       (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, MapFull, sizeof (MapFull));
      QueryPerformanceCounter (&t0);
      for (iter = 0u; iter < 16u; iter++) {
        HrxConvFrame (&plan, SrcRgbFull, SrcRgbFull, DstRgbFull);
      }
      QueryPerformanceCounter (&t1);
      if (freq > 0) {
        us[fmt] = ((double)(t1 - t0) * 1000000.0) / ((double)freq * 16.0);
      }
    }
    printf ("  note  host 1920x1080 BGR24 conv avg (16 runs): NV12 %.1f us, YUY2 %.1f us, RGB32 %.1f us\n",
            us[0], us[1], us[2]);
  }
  Check (HrxConvPlanInit (&plan, &sig, &lay, HRX_CONV_OUT_NV12, 1920u, 1080u, 1920u, 0u,
                          MapFull, sizeof (MapFull)) == HRX_CONV_SRC_MISMATCH,
         "a 4:2:0 signal with the RGB layout of the board reading is rejected (color format mismatch)");
}

// =====================================================================================================================
// 过滤器的模式表与交集（HRX-CAP-AVS-FLT，hrx_calc.h 的 HrxModeTableBuild、HrxModeIntersect、
// HrxModeImageBytes）。期望值按 avstream/design.md 的"数据范围"（EDID 两档声明的模式表、
// 当前信号排第一且与表中的模式不重复）与 ±0.5% 的帧间隔容差逐项算出（见文件头的组说明）。
// =====================================================================================================================

// 构造一份信号描述：只填模式表用到的字段（锁定、宽高、帧率、位深、色彩格式与
// "支持"判定用的像素时钟）。
static void
MakeModeSig (HRX_SIGNAL *s, unsigned locked, unsigned w, unsigned h,
             unsigned long long num, unsigned long long den)
{
  memset (s, 0, sizeof (*s));
  s->Locked = locked;
  s->Width = w;
  s->Height = h;
  s->BitDepth = 24u;
  s->ColorFormat = HRX_COLOR_FMT_RGB;
  s->PixelClock = 148500000ull;
  s->FrameNum = num;
  s->FrameDen = den;
}

static void
TestFilterModes (void)
{
  HRX_SIGNAL      sig;
  HRX_MODE_TABLE  table;
  HRX_MODE_MATCH  match;

  Section ("filter modes");

  // 子类型的顺序常量：数据范围按模式 × 三种子类型生成，前三个依次 NV12、YUY2、RGB32；
  // 13 个模式的第 0 档生成 39 个数据范围。三个码与格式转换的输出码同值（hrx_filter.c
  // 里有 C_ASSERT，这里同样锁定）。
  Check (HRX_MODE_FMT_NV12 == 0u && HRX_MODE_FMT_YUY2 == 1u && HRX_MODE_FMT_RGB32 == 2u,
         "subtype order is NV12, YUY2, RGB32 (codes 0, 1, 2)");
  Check (HRX_MODE_FMT_NV12 == HRX_CONV_OUT_NV12 && HRX_MODE_FMT_YUY2 == HRX_CONV_OUT_YUY2 &&
         HRX_MODE_FMT_RGB32 == HRX_CONV_OUT_RGB32,
         "the mode subtypes and the conversion output formats use the same codes");

  // 未锁定（设想值）：只有 EDID 第 0 档声明的 13 个模式，第一项 1920×1080 60 Hz。
  memset (&sig, 0, sizeof (sig));
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u,
         "profile 0, unlocked: 13 modes");
  Check (table.Mode[0].Width == 1920u && table.Mode[0].Height == 1080u &&
         table.Mode[0].AvgTimePerFrame == 166667ull &&
         table.Mode[0].MinFrameInterval == 165833ull &&
         table.Mode[0].MaxFrameInterval == 167668ull,
         "mode 0 is 1920x1080 60 Hz, interval 166667, range 165833..167668 (60 and 59.94)");

  // 五个帧间隔档的容差与标称值（1080p 的 60、50、30、25、24 五行）。
  Check (table.Mode[1].Width == 1920u && table.Mode[1].AvgTimePerFrame == 200000ull &&
         table.Mode[1].MinFrameInterval == 199000ull &&
         table.Mode[1].MaxFrameInterval == 201000ull,
         "1080p50: interval 200000, range 199000..201000 (single 50 Hz)");
  Check (table.Mode[2].AvgTimePerFrame == 333333ull &&
         table.Mode[2].MinFrameInterval == 331666ull &&
         table.Mode[2].MaxFrameInterval == 335335ull,
         "1080p30: interval 333333, range 331666..335335 (30 and 29.97)");
  Check (table.Mode[3].AvgTimePerFrame == 400000ull &&
         table.Mode[3].MinFrameInterval == 398000ull &&
         table.Mode[3].MaxFrameInterval == 402000ull,
         "1080p25: interval 400000, range 398000..402000 (single 25 Hz)");
  Check (table.Mode[4].AvgTimePerFrame == 416667ull &&
         table.Mode[4].MinFrameInterval == 414583ull &&
         table.Mode[4].MaxFrameInterval == 419169ull,
         "1080p24: interval 416667, range 414583..419169 (24 and 23.976)");
  Check (table.Mode[5].Width == 1280u && table.Mode[5].Height == 720u &&
         table.Mode[5].AvgTimePerFrame == 166667ull,
         "mode 5 is 1280x720 60 Hz");
  Check (table.Mode[12].Width == 640u && table.Mode[12].Height == 480u,
         "mode 12 is 640x480 60 Hz (the last of profile 0)");

  // EDID 第 1 档：3840×2160 另加 60 与 50 Hz，共 15 个模式。
  Check (HrxModeTableBuild (&sig, 1u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 15u,
         "profile 1: 15 modes");
  Check (table.Mode[7].Width == 3840u && table.Mode[7].Height == 2160u &&
         table.Mode[7].AvgTimePerFrame == 166667ull &&
         table.Mode[8].Width == 3840u && table.Mode[8].AvgTimePerFrame == 200000ull,
         "profile 1 adds 4K 60 Hz and 50 Hz (modes 7 and 8)");

  // 真实输入：开发板实测的 1080p 读数（BoardRawDiag，事实第 3 条）解码出的信号描述。
  // 实测帧间隔 166 662 落在 60 档的容差范围内：当前信号排第一（实测帧率），替换 60 档
  // 并保留该档的范围，模式数不变。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.Locked == 1u && sig.FrameNum == 148504ull && sig.FrameDen == 2475ull,
         "board reading decodes to the frame rate 148504/2475 (60.002 Hz, the real input)");
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u,
         "profile 0, board signal: still 13 modes (the 60 Hz entry is replaced, not added)");
  Check (table.Mode[0].Width == 1920u && table.Mode[0].Height == 1080u &&
         table.Mode[0].AvgTimePerFrame == 166662ull,
         "mode 0 is the board signal: 1920x1080 with the measured interval 166662");
  Check (table.Mode[0].MinFrameInterval == 165833ull &&
         table.Mode[0].MaxFrameInterval == 167668ull,
         "the replaced entry keeps the 60 Hz range 165833..167668");
  Check (table.Mode[1].AvgTimePerFrame == 200000ull,
         "mode 1 is back to 1080p50 (interval 200000): no duplicate 1080p 60 Hz entry");

  // 隔行（设想值）：FrameNum/FrameDen 是场率，一帧含两场，HrxModeTableBuild 的
  // AvgTimePerFrame 与范围都按交帧率（场率 ÷ 2）算。1080i50 的交帧间隔 40000 µs
  //（400000 个 100 ns）落在 1080p25 档的容差内：替换那一档、保留 25 Hz 的范围，
  // 模式数仍是 13。
  MakeModeSig (&sig, 1u, 1920u, 1080u, 50u, 1u);
  sig.Interlaced = 1u;
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u,
         "interlaced 1080i50 (field rate 50/1): 13 modes (the 1080p25 entry is replaced)");
  Check (table.Mode[0].Width == 1920u && table.Mode[0].Height == 1080u &&
         table.Mode[0].AvgTimePerFrame == 400000ull &&
         table.Mode[0].MinFrameInterval == 398000ull &&
         table.Mode[0].MaxFrameInterval == 402000ull,
         "1080i50 delivers frames at 25 Hz: interval 400000 (40000 us), range 398000..402000");
  Check (table.Mode[1].AvgTimePerFrame == 166667ull &&
         table.Mode[4].AvgTimePerFrame == 416667ull,
         "the 1080p 60, 50, 30 and 24 Hz entries follow the 1080i50 signal (25 Hz was replaced)");

  // 480i60（设想值）：交帧率 30 Hz，交帧间隔 333333（33333 µs）；表中的 720×480 60 Hz
  // 档的帧间隔是逐行的 166667，不含它，因此自成一档排第一，共 14 个模式；范围按
  // 交帧间隔 ±0.5%（331666..335000）。
  MakeModeSig (&sig, 1u, 720u, 480u, 60u, 1u);
  sig.Interlaced = 1u;
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 14u,
         "interlaced 480i60: 14 modes (its own entry, the 720x480 progressive entry does not match)");
  Check (table.Mode[0].Width == 720u && table.Mode[0].Height == 480u &&
         table.Mode[0].AvgTimePerFrame == 333333ull &&
         table.Mode[0].MinFrameInterval == 331666ull &&
         table.Mode[0].MaxFrameInterval == 335000ull,
         "480i60 delivers frames at 30 Hz: interval 333333, range 331666..335000");

  // 真实输入：开发板实测的 720p 读数（BoardRaw720a）。实测帧率落在 60 档内：同样替换
  // 第一行并保留范围（标称值按实测帧率四舍五入，公式由上面的整值核对锁定）。
  HrxSignalDecode (&BoardRaw720a, &sig);
  Check (sig.Locked == 1u && sig.Width == 1280u && sig.Height == 720u,
         "board 720p reading decodes to 1280x720 (the real input)");
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u &&
         table.Mode[0].Width == 1280u && table.Mode[0].Height == 720u &&
         table.Mode[0].AvgTimePerFrame == HrxModeIntervalRound (sig.FrameNum, sig.FrameDen) &&
         table.Mode[0].MinFrameInterval == 165833ull &&
         table.Mode[0].MaxFrameInterval == 167668ull,
         "board 720p replaces the 60 Hz entry and keeps its range (interval within 0.5%)");

  // 支持但不在 EDID 表里的信号（1024×768 60 Hz，设想值）：排第一，范围按实测值 ±0.5%
  //（没有配对的低场频，上限按它自己的间隔 × 1.005：166 666.67 × 1.005 = 167 500）。
  MakeModeSig (&sig, 1u, 1024u, 768u, 60u, 1u);
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 14u &&
         table.Mode[0].Width == 1024u && table.Mode[0].Height == 768u &&
         table.Mode[0].AvgTimePerFrame == 166667ull &&
         table.Mode[0].MinFrameInterval == 165833ull &&
         table.Mode[0].MaxFrameInterval == 167500ull,
         "a supported signal outside the EDID table (1024x768 60) is prepended with its own 0.5% range");
  Check (table.Mode[1].Width == 1920u && table.Mode[1].AvgTimePerFrame == 166667ull,
         "the EDID modes follow the current signal (mode 1 is 1080p60)");

  // 不支持的信号（宽大于 4096）不进表：只有 EDID 的 13 个。
  MakeModeSig (&sig, 1u, 4200u, 1080u, 60u, 1u);
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u && table.Mode[0].Width == 1920u,
         "an unsupported signal (width 4200) is not added");

  // 档位 1（EDID 15 个模式）加表外的受支持信号：另插一行共 16 个，正好是上限之内，
  // 过滤器照常建立（hrx_filter.c 的 Create 按同一上限传 HRX_MODE_MAX）。
  MakeModeSig (&sig, 1u, 1024u, 768u, 60u, 1u);
  Check (HRX_MODE_MAX == 16u &&
         HrxModeTableBuild (&sig, 1u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 16u &&
         table.Mode[0].Width == 1024u && table.Mode[1].Width == 1920u,
         "profile 1 plus an out-of-table signal: 16 modes (the maximum), filter create succeeds");

  // 容量不足：Max 放不下生成的模式数时返回 SPACE。
  MakeModeSig (&sig, 0u, 0u, 0u, 0u, 1u);
  Check (HrxModeTableBuild (&sig, 0u, &table, 12u) == HRX_MODE_TABLE_SPACE,
         "a table of 12 entries cannot hold profile 0's 13 modes");

  // biSizeImage（紧密排列）：1920×1080 与 1280×720 的三种输出。
  Check (HrxModeImageBytes (HRX_MODE_FMT_NV12, 1920u, 1080u) == 3110400u &&
         HrxModeImageBytes (HRX_MODE_FMT_YUY2, 1920u, 1080u) == 4147200u &&
         HrxModeImageBytes (HRX_MODE_FMT_RGB32, 1920u, 1080u) == 8294400u,
         "1920x1080 image bytes: NV12 3110400, YUY2 4147200, RGB32 8294400");
  Check (HrxModeImageBytes (HRX_MODE_FMT_NV12, 1280u, 720u) == 1382400u &&
         HrxModeImageBytes (HRX_MODE_FMT_YUY2, 1280u, 720u) == 1843200u &&
         HrxModeImageBytes (HRX_MODE_FMT_RGB32, 1280u, 720u) == 3686400u,
         "1280x720 image bytes: NV12 1382400, YUY2 1843200, RGB32 3686400");

  // 交集：用真实输入（BoardRawDiag）生成的表逐项判定。
  HrxSignalDecode (&BoardRawDiag, &sig);
  HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX);
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_NV12, 1920u, 1080u, 166667ull, &match) == 1 &&
         match.Subtype == HRX_MODE_FMT_NV12 && match.Width == 1920u && match.Height == 1080u &&
         match.AvgTimePerFrame == 166667ull && match.SizeImage == 3110400u,
         "intersect: NV12 1920x1080 interval 166667 is accepted on the board 60 Hz entry");
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_YUY2, 1920u, 1080u, 166662ull, &match) == 1 &&
         match.AvgTimePerFrame == 166662ull && match.SizeImage == 4147200u,
         "intersect: the measured interval 166662 is inside the tolerance, YUY2 is accepted");
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_NV12, 1920u, 1080u, 200000ull, &match) == 0,
         "intersect: interval 200000 (50 Hz) is rejected on the 1080p60 entry (above 167668)");
  Check (HrxModeIntersect (&table.Mode[0], 3u, 1920u, 1080u, 166667ull, &match) == 0,
         "intersect: a subtype outside NV12/YUY2/RGB32 (code 3, NV16 and the like) is rejected");
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_NV12, 1919u, 1080u, 166667ull, &match) == 0,
         "intersect: width 1919 is rejected (not the mode's width)");
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_RGB32, 1920u, 1080u, 0ull, &match) == 1 &&
         match.AvgTimePerFrame == 166662ull && match.SizeImage == 8294400u,
         "intersect: interval 0 means no preference and takes the mode's nominal value");
  Check (HrxModeIntersect (&table.Mode[5], HRX_MODE_FMT_NV12, 1280u, 720u, 167000ull, &match) == 1 &&
         match.SizeImage == 1382400u,
         "intersect: 1280x720 interval 167000 is accepted on the 720p60 entry");
}

// =====================================================================================================================
// 引脚处理函数的判定（HRX-CAP-AVS-PIN，hrx_calc.h 的 HrxPinInputReady、
// HrxPinGenerationChanged、HrxPinStride 与 HrxPinFrameAction）。
// 输入画面能否交出、一个领先边沿的处置与行距的规则见 avstream/design.md 的
// "引脚与帧交付"一节；黑到画面的切换要求连续锁定 1 秒以上（frame-dma/design.md 的
// "无信号帧"）。真实输入是开发板实测的 1080p（BoardRawDiag）与 720p（BoardRaw720a）读数
// 解码出的信号描述。
// =====================================================================================================================
static void
TestPinDecisions (void)
{
  HRX_SIGNAL sig1080, sig720;
  uint64_t   held;

  Section ("avs pin");

  {
    uint64_t owner = 0ull, serial = 0ull, first = 0ull, second = 0ull;

    Check (HrxPinDmaClaim (&owner, &serial, &first) && HrxPinOwnsDma (owner, first),
           "the first pin claims the frame DMA");
    Check (!HrxPinDmaClaim (&owner, &serial, &second),
           "a second filter pin cannot replace the current DMA owner");
    HrxPinDmaRelease (&owner, second, 1u);
    Check (HrxPinOwnsDma (owner, first), "STOP of a refused non-owner preserves the first pin");
    HrxPinDmaRelease (&owner, first, 0u);
    Check (HrxPinOwnsDma (owner, first) && !HrxPinDmaClaim (&owner, &serial, &second),
           "a failed stop keeps the integer claim and refuses a new capture");
    // 设备成功释放适配器后清占用、保留 serial；旧引脚的迟到 STOP 不得停止新一轮。
    owner = 0ull;
    Check (HrxPinDmaClaim (&owner, &serial, &second) && second != first,
           "after device resource release a new claim has a different token");
    HrxPinDmaRelease (&owner, first, 1u);
    Check (HrxPinOwnsDma (owner, second), "a stale pin token cannot release the new DMA owner");
    HrxPinDmaRelease (&owner, second, 1u);
    Check (owner == 0ull, "a successful owner STOP releases the claim");
    serial = UINT64_MAX;
    second = 0ull;
    Check (HrxPinDmaClaim (&owner, &serial, &second) && second == 1ull,
           "claim serial wraps past zero without issuing the empty token");
  }

  // 设备释放与旧引脚 STOP 交错：释放中即使 owner 被旧 STOP 清零，也不能提前发新 token；
  // 释放结束后才允许新一轮，旧 token 的登记与重复 STOP 都不影响新 owner。
  {
    uint64_t owner = 0ull, serial = 40ull, stale = 0ull, current = 0ull;
    uint32_t releasing = 1u;

    Check (HrxPinDmaClaimGated (&owner, &serial, &stale, 0u) && stale == 41ull,
           "a pre-release pin owns token 41");
    HrxPinDmaRelease (&owner, stale, 1u);   // 旧引脚 STOP 在设备释放等待期间清 owner。
    Check (owner == 0ull &&
           !HrxPinDmaClaimGated (&owner, &serial, &current, releasing) &&
           owner == 0ull && serial == 41ull && current == 0ull,
           "resource release blocks a new claim even after the stale STOP clears the owner");
    releasing = 0u;
    Check (HrxPinDmaClaimGated (&owner, &serial, &current, releasing) && current == 42ull &&
           HrxPinDmaRegistrationValid (owner, current, releasing) &&
           !HrxPinDmaRegistrationValid (owner, stale, releasing) &&
           !HrxPinDmaRegistrationValid (owner, current, 1u),
           "after release only the new token registers; release-in-progress and stale tokens fail");
    HrxPinDmaRelease (&owner, stale, 1u);
    Check (HrxPinOwnsDma (owner, current), "the stale repeated STOP preserves the post-release owner");
    HrxPinDmaRelease (&owner, current, 1u);
    HrxPinDmaRelease (&owner, current, 1u);
    Check (owner == 0ull, "repeated successful STOP of the same token is idempotent");
  }

  // "锁定已满 1 秒"的时长常量：1 秒（100 ns 单位，KeQueryInterruptTime 的单位）。
  Check (HRX_PIN_LOCK_STABLE_100NS == 10000000ull,
         "the lock-stable span is 1 s in 100 ns units (HRX_PIN_LOCK_STABLE_100NS = %llu)",
         (unsigned long long)HRX_PIN_LOCK_STABLE_100NS);

  // 代号变化的判定：持有与当前不同时要先停后开，相同时不重开。
  Check (HrxPinGenerationChanged (5u, 6u) == 1u,
         "held generation 5 vs current 6 -> changed (stop, then start)");
  Check (HrxPinGenerationChanged (5u, 5u) == 0u,
         "held generation 5 vs current 5 -> unchanged");

  // 拔插与改分辨率时流的规则（HrxPinStreamRule），按开发板实测的代号序列（拔插窗口的驱动日志）：
  // 第 3 代锁定 1920x1080p60（协商 1920x1080 NV12、帧间隔 166,666）→ 第 4 代拔线（无 5V）→
  // 第 5 代锁定 1920x1080p60 → 第 6 代无信号 → 第 7 代锁定 1280x720p 59.93 Hz（引脚重开时协商
  // 帧间隔 166,864）。信号描述由开发板原始读数（BoardRawDiag、BoardRaw720a）解码后经
  // HrxSignalPublish 逐代发布，代号与驱动日志相同。
  {
    HRX_SIGNAL       dec1080, dec720, g3, g4, g5, g6, g7;
    HRX_FRAME_LAYOUT heldSrc, lay720;
    HRX_PIN_RULE     r, r56, r46;
    const uint64_t   lock5 = 53287838170ull;          // 第 5 代锁定的时刻（100 ns，取驱动日志 5328.783817 s）
    HRX_PIN_STREAM_STATS st;

    HrxSignalDecode (&BoardRawDiag, &dec1080);
    dec1080.Locked = 1u;
    HrxSignalDecode (&BoardRaw720a, &dec720);
    dec720.Locked = 1u;
    dec720.FrameNum = 10000000ull;                    // 开发板实测 59.93 Hz：帧间隔 166,864
    dec720.FrameDen = 166864ull;
    memset (&g3, 0, sizeof (g3));
    g3.Generation = 2u;
    HrxSignalPublish (&g3, &dec1080, 1u);
    g4 = g3;
    HrxSignalPublish (&g4, &dec1080, 0u);
    g5 = g4;
    HrxSignalPublish (&g5, &dec1080, 1u);
    g6 = g5;
    HrxSignalPublish (&g6, &dec1080, 0u);
    g7 = g6;
    HrxSignalPublish (&g7, &dec720, 1u);
    Check (g3.Generation == 3u && g4.Generation == 4u && g5.Generation == 5u && g6.Generation == 6u &&
           g7.Generation == 7u && g4.Locked == 0u && g7.Width == 1280u && g7.Height == 720u,
           "board generation sequence 3 (1080p) -> 4 (unplugged) -> 5 (1080p) -> 6 (no signal) -> 7 (720p)");
    Check (HrxFrameLayoutCompute (&g3, &heldSrc) == HRX_UNSUPPORTED_NONE && heldSrc.Width == 1920u &&
           HrxFrameLayoutCompute (&g7, &lay720) == HRX_UNSUPPORTED_NONE && lay720.Width == 1280u,
           "the board 1080p and 720p signals have frame layouts");

    HrxPinStreamRule (3u, &heldSrc, &g3, 1920u, 1080u, &r);
    Check (r.Mode == HRX_PIN_RULE_NONE && r.StopDma == 0u && r.StartDma == 0u,
           "generation 3 held, signal still generation 3 -> nothing to do");

    HrxPinStreamRule (3u, &heldSrc, &g4, 1920u, 1080u, &r);
    Check (r.Mode == HRX_PIN_RULE_BLACK && r.StopDma == 1u && r.BuildPlan == 0u && r.StartDma == 0u &&
           r.MarkResume == 0u,
           "3 -> 4 unplugged (no 5V): stop DMA, do not reopen it, show black frames");
    Check (HrxPinTickWantsProcess (HrxPinInputReady (&g4, 0ull), 4u, 4u, 0u, 0u) == 1u &&
           HrxPinFrameAction (-1, 0u, 0u, 1u) == HRX_PIN_ACT_BLACK,
           "during generation 4 every due tick runs the process function and it writes a black frame");

    HrxPinStreamRule (4u, &heldSrc, &g5, 1920u, 1080u, &r);
    Check (r.Mode == HRX_PIN_RULE_SAME && r.StopDma == 1u && r.BuildPlan == 1u && r.StartDma == 1u &&
           r.MarkResume == 1u && r.Scaled == 0u,
           "4 -> 5 locked 1920x1080p60: reopen DMA, the source side of the plan is unchanged");
    Check (HrxPinInputReady (&g5, HrxPinLockHeld100ns (&g5, lock5, lock5 + 5000000ull)) == 0u &&
           HrxPinFrameAction (0, 0u, 0u, 0u) == HRX_PIN_ACT_DROP_BLACK &&
           HrxPinInputReady (&g5, HrxPinLockHeld100ns (&g5, lock5, lock5 + 10000000ull)) == 1u &&
           HrxPinFrameAction (0, 0u, 1u, 0u) == HRX_PIN_ACT_FRAME,
           "generation 5: black frames until the lock has held 1 s, input pictures after that");
    // 开发板上流停住的原因：第 5 代锁定满 1 秒以后节拍只在"交不出输入画面"时调处理函数，而
    // 引脚还持有第 4 代、DMA 关着。按新规则代号未处理或 DMA 未开时节拍仍调处理函数。
    Check (HrxPinTickWantsProcess (1u, 4u, 5u, 0u, 0u) == 1u && HrxPinTickWantsProcess (1u, 4u, 5u, 1u, 0u) == 1u &&
           HrxPinTickWantsProcess (1u, 5u, 5u, 0u, 0u) == 1u && HrxPinTickWantsProcess (1u, 5u, 5u, 1u, 0u) == 0u,
           "after a 1 s lock the tick still runs the pin while generation 5 is unhandled or DMA is closed");
    HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
    st.ResumePending = r.MarkResume;
    Check (HrxPinConsumeSampleDiscontinuity (&st, 0u) == 0u && st.ResumePending == 1u &&
           HrxPinConsumeSampleDiscontinuity (&st, 1u) == 1u && st.ResumePending == 0u &&
           HrxPinConsumeSampleDiscontinuity (&st, 1u) == 0u,
           "black frames keep the resume mark; the first input picture of generation 5 carries discontinuity");

    HrxPinStreamRule (5u, &heldSrc, &g6, 1920u, 1080u, &r56);
    Check (r56.Mode == HRX_PIN_RULE_BLACK && r56.StopDma == 1u && r56.StartDma == 0u,
           "5 -> 6 no signal: stop DMA, black frames");
    HrxPinStreamRule (4u, &heldSrc, &g6, 1920u, 1080u, &r46);
    Check (memcmp (&r46, &r56, sizeof (r46)) == 0,
           "a pin that missed generation 5 (4 -> 6) acts exactly as 5 -> 6");

    HrxPinStreamRule (6u, &heldSrc, &g7, 1920u, 1080u, &r);
    Check (r.Mode == HRX_PIN_RULE_RESOURCE && r.BuildPlan == 1u && r.StartDma == 1u && r.Scaled == 1u &&
           r.MarkResume == 1u && !HrxPinLayoutMatches (&heldSrc, &lay720, lay720.BufferBytes),
           "6 -> 7 locked 1280x720p 59.93 Hz: rebuild the source side (1280x720 -> 1920x1080 scaled), reopen DMA");
    HrxPinStreamRule (6u, &lay720, &g7, 1280u, 720u, &r);
    Check (r.Mode == HRX_PIN_RULE_SAME && r.Scaled == 0u,
           "a 1280x720 pin that held a 720p plan sees the same source layout, no scaling");
    {
      HRX_SIGNAL bad = g7;

      bad.Width = 4098u;
      HrxPinStreamRule (6u, &heldSrc, &bad, 1920u, 1080u, &r);
      Check (r.Mode == HRX_PIN_RULE_BLACK && r.StartDma == 0u && r.Unsupported == HRX_UNSUPPORTED_WIDTH,
             "a locked but unsupported signal (width 4098) stops DMA and shows black frames");
      HrxPinStreamRule (6u, NULL, &g5, 1920u, 1080u, &r);
      Check (r.Mode == HRX_PIN_RULE_RESOURCE && r.StartDma == 1u,
             "a pin that never built a plan treats a locked signal as a new source layout");
    }
  }

  // 无信号节拍到期而 DMA 没有打开（信号未锁定或计划未建成）：照样交黑帧。
  Check (HrxPinTickWantsProcess (1u, 7u, 7u, 0u, 0u) == 1u && HrxPinFrameAction (-1, 0u, 0u, 1u) == HRX_PIN_ACT_BLACK,
         "a due tick with DMA closed still runs the pin and writes one black frame");

  // 黑帧节拍（HrxPinBlackDue / HrxPinBlackDefer）：协商帧间隔 166,666（开发板实测）。定时器 DPC
  // 受 15.625 ms 时钟粒度限制、每 312,500（两个时钟中断）才触发一次时，1 秒内仍交出 60 张黑帧，
  // 采集时刻恰差一个帧间隔，全部通过时间戳守护。
  {
    const uint64_t   interval = 166666ull;
    const uint64_t   t0 = 14543978310ull;             // 开发板帧导出的 isr time
    uint64_t         next = 0ull, ft = 0ull, prevFt = 0ull, now;
    uint32_t         count = 0u, stepsOk = 1u, guardOk = 1u, k;
    HRX_PIN_TS_STATE ts;
    int64_t          pts;

    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 0, t0);
    for (k = 0u; k <= 32u; k++) {
      now = t0 + (uint64_t)k * 312500ull;
      while (HrxPinBlackDue (&next, now, interval, &ft)) {
        if (count != 0u && ft - prevFt != interval) {
          stepsOk = 0u;
        }
        if (!HrxPinTimestampNext (&ts, ft, interval, &pts)) {
          guardOk = 0u;
        }
        prevFt = ft;
        count++;
      }
    }
    Check (count == 61u && stepsOk == 1u && guardOk == 1u,
           "33 coarse ticks over 1 s (every 312500) deliver %u black frames spaced 166666 apart, none guarded",
           count);

    next = t0 + interval;
    Check (HrxPinBlackDue (&next, t0 + 600ull * 10000ull, interval, &ft) == 1u && ft == t0 + 6000000ull &&
           next == t0 + 6000000ull + interval,
           "after a 600 ms gap (dma stop waited 500 ms) the black cadence restarts from now, no backlog burst");

    HrxPinBlackDefer (&next, t0, interval);
    Check (HrxPinBlackDue (&next, t0 + interval, interval, &ft) == 0u &&
           HrxPinBlackDue (&next, t0 + 249999ull, interval, &ft) == 1u && ft == t0 + 249999ull,
           "a DMA frame at t defers the next black frame to t + 1.5 frame intervals (249999)");
  }

  // 同一代号内的恢复（HrxPinStartNeedsRetry / HrxPinStartRetryDue / HrxPinDmaLost / HrxPinDmaStall）：
  // 协商帧间隔 166,666（开发板实测），ISR 时刻基值取开发板帧导出的 isr time。
  {
    const uint64_t   interval = 166666ull;
    const uint64_t   t0 = 14543978310ull;
    const uint64_t   last = t0 + 9ull * interval;     // DMA 停止出帧之前最后一帧的完成时刻
    uint64_t         next = 0ull, ft = 0ull, prevPts = 0ull;
    uint32_t         j, blacks = 0u, firstStallJ = 0u, restartJ = 0u, stepsOk = 1u, guardOk = 1u;
    uint32_t         blacksAt30 = 0u, runEntered = 0u;
    HRX_PIN_TS_STATE ts;
    int64_t          pts;

    // 情形 1："开始"没有打开 DMA。
    Check (HrxPinStartNeedsRetry (1u, 1u, 0u, 0u) == 1u && HrxPinStartNeedsRetry (1u, 0u, 1u, 0u) == 1u &&
           HrxPinStartNeedsRetry (1u, 0u, 1u, 1u) == 0u && HrxPinStartNeedsRetry (0u, 1u, 0u, 0u) == 0u &&
           HrxPinStartNeedsRetry (1u, 0u, 0u, 0u) == 0u,
           "start retry: gate busy or success without open (control state not IDLE) with a plan -> retry;"
           " opened, no plan or a hard failure -> no retry");
    Check (HrxPinStartRetryDue (1u, 1u, 1u, 0u, t0 + HRX_PIN_START_RETRY_100NS, t0 + 1999999ull) == 0u &&
           HrxPinStartRetryDue (1u, 1u, 1u, 0u, t0 + HRX_PIN_START_RETRY_100NS, t0 + 2000000ull) == 1u &&
           HrxPinStartRetryDue (1u, 1u, 0u, 0u, 0ull, t0) == 0u &&
           HrxPinStartRetryDue (1u, 1u, 1u, 1u, 0ull, t0) == 0u &&
           HrxPinStartRetryDue (0u, 1u, 1u, 0u, 0ull, t0) == 0u,
           "a busy start at t is retried from t + 200 ms, not while the generation is unhandled or DMA is open");
    Check (HrxPinTickWantsProcess (1u, 5u, 5u, 0u, HRX_PIN_STALL_NONE) == 1u,
           "locked 1 s but DMA not opened (start pending retry): the tick runs the process function");

    // 情形 2：DPC 因总线错误关掉 DMA。
    Check (HrxPinDmaLost (1u, 0u, 1u) == 1u && HrxPinDmaLost (1u, 0u, 0u) == 0u &&
           HrxPinDmaLost (0u, 0u, 1u) == 0u && HrxPinDmaLost (1u, 1u, 1u) == 0u,
           "dma closed without a pin stop in the same generation -> lost; a generation change or a pin stop is not");

    // 情形 3：DMA 开着却不出帧。
    Check (HrxPinDmaStall (1u, last, t0, last + 3ull * interval, interval) == HRX_PIN_STALL_NONE &&
           HrxPinDmaStall (1u, last, t0, last + 3ull * interval + 1ull, interval) == HRX_PIN_STALL_BLACK &&
           HrxPinDmaStall (1u, last, t0, last + 4999999ull, interval) == HRX_PIN_STALL_BLACK &&
           HrxPinDmaStall (1u, last, t0, last + 5000000ull, interval) == HRX_PIN_STALL_RESTART &&
           HrxPinDmaStall (0u, last, t0, last + 5000000ull, interval) == HRX_PIN_STALL_NONE,
           "no DMA idle interrupt for more than 3 intervals -> black frames, for 500 ms -> stop and restart");
    Check (HrxPinDmaStall (1u, last, last + 4000000ull, last + 5000000ull, interval) == HRX_PIN_STALL_BLACK &&
           HrxPinDmaStall (1u, 0ull, last, last + interval, interval) == HRX_PIN_STALL_NONE,
           "the stall age counts from the later of the last idle interrupt and the dma open time");
    Check (HrxPinDmaStall (1u, last, t0, last + 5000000ull, 2000000ull) == HRX_PIN_STALL_NONE &&
           HrxPinDmaStall (1u, last, t0, last + 6000001ull, 2000000ull) == HRX_PIN_STALL_RESTART,
           "at 5 fps (interval 2000000) a normal 400 ms gap is not a stall");
    Check (HrxPinTickWantsProcess (1u, 5u, 5u, 1u, HRX_PIN_STALL_BLACK) == 1u &&
           HrxPinTickWantsProcess (1u, 5u, 5u, 1u, HRX_PIN_STALL_NONE) == 0u,
           "an open but stalled DMA makes the tick run the process function");

    // 开发板拔线时 DMA 开着却没有中断：最后一帧之后每个帧间隔调一次处理函数。超过 3 个帧间隔
    // 起按黑帧节拍补交（首张黑帧在最后一帧之后 1.5 个帧间隔），全部通过时间戳守护；满 500 ms
    // 时停 DMA 并重新"开始"。
    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 1000000, last);
    (void)HrxPinTimestampNext (&ts, last, interval, &pts);
    prevPts = (uint64_t)pts;
    HrxPinBlackDefer (&next, last, interval);
    for (j = 1u; j <= 40u; j++) {
      uint64_t now = last + (uint64_t)j * interval;
      uint32_t stall = HrxPinDmaStall (1u, last, t0, now, interval);

      if (stall != HRX_PIN_STALL_NONE && firstStallJ == 0u) {
        firstStallJ = j;
      }
      if (stall == HRX_PIN_STALL_RESTART && restartJ == 0u) {
        restartJ = j;
      }
      while (stall != HRX_PIN_STALL_NONE && HrxPinBlackDue (&next, now, interval, &ft)) {
        if (!HrxPinTimestampNext (&ts, ft, interval, &pts)) {
          guardOk = 0u;
        } else {
          if ((uint64_t)pts - prevPts != ((blacks == 0u) ? 249999ull : interval)) {
            stepsOk = 0u;
          }
          prevPts = (uint64_t)pts;
        }
        blacks++;
      }
      if (j == 30u) {
        blacksAt30 = blacks;
      }
    }
    Check (firstStallJ == 4u && restartJ == 31u && blacksAt30 == 29u && stepsOk == 1u && guardOk == 1u,
           "unplugged with DMA open: stall from interval 4, %u black frames by interval 30 (first 249999 after"
           " the last frame, then 166666 apart, none guarded), stop and restart at interval %u",
           blacksAt30, restartJ);

    // 首次进 RUN：RUN -> PAUSE -> RUN（暂停之前一帧也没有交出）不再清零环计数；下一次 ACQUIRE 清标志。
    Check (HrxPinRunEnterFirst (&runEntered) == 1u && HrxPinRunEnterFirst (&runEntered) == 0u &&
           runEntered == 1u,
           "the first RUN after ACQUIRE clears the warm-up ring counters, a RUN after PAUSE does not");
    runEntered = 0u;
    Check (HrxPinRunEnterFirst (&runEntered) == 1u, "a new ACQUIRE clears the flag, its first RUN clears again");
  }

  {
    HRX_SIGNAL real;
    HRX_FRAME_LAYOUT plan, dma;
    HRX_RING ring;
    HRX_COPY_GATE gate;
    HRX_RING_TAKEN taken;
    int block;

    HrxSignalDecode (&BoardRawDiag, &real);
    HrxFrameLayoutCompute (&real, &plan);
    dma = plan;
    Check (HrxPinLayoutMatches (&plan, &dma, plan.BufferBytes),
           "the board 1080p RGB plan matches its DMA layout and allocated block");
    Check (!HrxPinLayoutMatches (&plan, &dma, plan.BufferBytes - 1u),
           "a shorter actual DMA allocation cannot be read using the full plan size");
    HrxSignalDecode (&BoardRaw720a, &real);
    HrxFrameLayoutCompute (&real, &dma);
    Check (!HrxPinLayoutMatches (&plan, &dma, dma.BufferBytes),
           "the board 720p DMA layout is not read with the previous 1080p plan");
    memset (&ring, 0, sizeof (ring));
    memset (&gate, 0, sizeof (gate));
    ring.Blocks = 1u;
    ring.Block[0].State = HRX_RING_DONE;
    ring.Block[0].Sequence = 1ull;
    block = HrxRingTakeTracked (&ring, &gate, &taken);
    Check (block == 0 && gate.Active == 1u && !HrxPinLayoutMatches (&plan, &dma, dma.BufferBytes) &&
           HrxRingReturnTracked (&ring, &gate, (uint32_t)block) == 1u && gate.Active == 0u &&
           ring.Block[0].State == HRX_RING_FREE,
           "a real 1080p -> 720p layout mismatch returns its tracked block and completes release");
  }

  // 同一引脚从 720p 改为 1080p：实际容量先为 8000 字节，新需要量为 12000 字节。
  // 输入源使用开发板实测的 1080p 读数；用两个独立存储模拟先分配成功再替换，并检查尾部哨兵。
  {
    HRX_SIGNAL real;
    HRX_FRAME_LAYOUT layout;
    HRX_CONV_PLAN plan;
    static uint32_t map720[2000u + 4u];
    static uint32_t map1080[3000u + 4u];
    uint32_t *map = map720;
    uint32_t *candidate = NULL;
    uint32_t actual = HrxPinMapBytes (1280u, 720u);
    uint32_t needed = HrxPinMapBytes (1920u, 1080u);
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
      map720[2000u + i] = 0xA5A5A5A5u;
      map1080[3000u + i] = 0x5A5A5A5Au;
    }
    Check (actual == 8000u && needed == 12000u &&
           HrxPinMapCapacityEnough (actual, actual) &&
           !HrxPinMapCapacityEnough (actual, needed),
           "same pin 720p -> 1080p: actual capacity 8000 remains distinct from required 12000");
    HrxSignalDecode (&BoardRawDiag, &real);
    HrxFrameLayoutCompute (&real, &layout);
    Check (HrxConvPlanInit (&plan, &real, &layout, HRX_CONV_OUT_NV12, 1280u, 720u,
                            HrxPinStride (0, HRX_MODE_FMT_NV12, 1280u), 0u,
                            map, actual) == HRX_CONV_OK &&
           plan.MapX[1279] == 1918u && plan.MapY[719] == 1078u &&
           map720[2000] == 0xA5A5A5A5u && map720[2003] == 0xA5A5A5A5u,
           "the initial 720p plan uses the real 8000-byte allocation without touching its guards");

    // 分配失败时指针与实际容量都不变；把新需要量误记成容量会使这里错误通过并写越界。
    if (candidate != NULL) {
      map = candidate;
      actual = needed;
    }
    Check (map == map720 && actual == 8000u &&
           HrxConvPlanInit (&plan, &real, &layout, HRX_CONV_OUT_NV12, 1920u, 1080u,
                            HrxPinStride (0, HRX_MODE_FMT_NV12, 1920u), 0u,
                            map, actual) == HRX_CONV_MAP_SPACE &&
           map720[2000] == 0xA5A5A5A5u && map720[2003] == 0xA5A5A5A5u,
           "a failed 1080p map allocation retains the old pointer/capacity and rejects the large plan");

    candidate = map1080;
    if (candidate != NULL) {
      map = candidate;
      actual = needed;
    }
    Check (map == map1080 && actual == 12000u &&
           HrxConvPlanInit (&plan, &real, &layout, HRX_CONV_OUT_NV12, 1920u, 1080u,
                            HrxPinStride (0, HRX_MODE_FMT_NV12, 1920u), 0u,
                            map, actual) == HRX_CONV_OK &&
           plan.MapX[1919] == 1919u && plan.MapY[1079] == 1079u &&
           map1080[3000] == 0x5A5A5A5Au && map1080[3003] == 0x5A5A5A5Au,
           "the same pin grows 720p -> 1080p only after replacement and writes 3000 entries in bounds");
  }

  // 行距：分配器帧固定为紧密排列。lSurfacePitch 为 0、正负短值或补齐值都夹到同一
  // 紧密值，既不能按短行距重叠写行，也不能按长行距越过帧尾。
  Check (HrxPinStride (-7680, HRX_MODE_FMT_RGB32, 1920u) == 7680u,
         "surface pitch -7680 (RGB32 1920 wide, bottom-up) -> stride 7680");
  Check (HrxPinStride (8192, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (7681, HRX_MODE_FMT_RGB32, 1920u) == 7680u,
         "surface pitch 8192 or 7681 on RGB32 1920 (tight 7680) clamps to 7680");
  Check (HrxPinStride (0, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (0, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (0, HRX_MODE_FMT_YUY2, 1280u) == 2560u,
         "pitch 0 -> tight strides (RGB32 x4, NV12 x1, YUY2 x2)");
  Check (HrxPinStride (-3840, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (4096, HRX_MODE_FMT_NV12, 1920u) == 1920u,
         "negative and padded pitches beyond the NV12 tight stride (1920) clamp to 1920");
  Check (HrxPinStride (3840, HRX_MODE_FMT_YUY2, 1920u) == 3840u,
         "surface pitch equal to the tight stride (YUY2 1920, 3840) is kept");
  Check (HrxPinStride (1, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (-1, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (1919, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (-1919, HRX_MODE_FMT_NV12, 1920u) == 1920u,
         "NV12 positive/negative short pitches clamp to tight 1920 instead of overlapping rows");
  Check (HrxPinStride (1, HRX_MODE_FMT_YUY2, 1920u) == 3840u &&
         HrxPinStride (-1, HRX_MODE_FMT_YUY2, 1920u) == 3840u &&
         HrxPinStride (3839, HRX_MODE_FMT_YUY2, 1920u) == 3840u &&
         HrxPinStride (-3839, HRX_MODE_FMT_YUY2, 1920u) == 3840u,
         "YUY2 positive/negative short pitches clamp to tight 3840 instead of overlapping rows");
  Check (HrxPinStride (1, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (-1, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (7679, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (-7679, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (INT32_MIN, HRX_MODE_FMT_RGB32, 1920u) == 7680u,
         "RGB32 positive/negative short pitches, including INT32_MIN, clamp to tight 7680");
  Check (HrxPinStride (0, 3u, 1920u) == 0u,
         "a subtype outside NV12/YUY2/RGB32 yields no stride (0)");

  // 输入画面能否交出：真实输入（开发板实测的 1080p 与 720p 读数解码出的信号描述）。
  HrxSignalDecode (&BoardRawDiag, &sig1080);
  HrxSignalDecode (&BoardRaw720a, &sig720);
  Check (sig1080.Locked == 1u && sig1080.Width == 1920u && sig720.Locked == 1u,
         "board readings decode to locked signals (1080p %ux%u, 720p %ux%u)",
         sig1080.Width, sig1080.Height, sig720.Width, sig720.Height);
  Check (HrxPinInputReady (&sig1080, HRX_PIN_LOCK_STABLE_100NS) == 1u,
         "board 1080p RGB locked, held exactly 1 s -> input is ready");
  Check (HrxPinInputReady (&sig720, HRX_PIN_LOCK_STABLE_100NS + 2000000ull) == 1u,
         "board 720p locked, held 1.2 s -> input is ready");
  Check (HrxPinInputReady (&sig1080, 5000000ull) == 0u,
         "board 1080p locked only 0.5 s -> black frames (not ready)");
  Check (HrxPinInputReady (&sig1080, HRX_PIN_LOCK_STABLE_100NS - 1ull) == 0u,
         "held 1 s minus one 100 ns tick -> still black (not ready)");
  {
    HRX_SIGNAL unlocked = sig1080;

    unlocked.Locked = 0u;
    Check (HrxPinInputReady (&unlocked, HRX_PIN_LOCK_STABLE_100NS * 10ull) == 0u,
           "the same board signal unlocked -> black frames regardless of the held time");
  }
  {
    HRX_SIGNAL       deep = sig1080;
    HRX_FRAME_LAYOUT layout;

    deep.BitDepth = 30u;   // 主线只按 8 位存储：两处"不支持"用同一套原因码，HrxSignalUnsupported 与
                           // HrxFrameLayoutCompute 都判 HRX_UNSUPPORTED_BIT_DEPTH——计划建不起来，
                           // 处理函数交黑帧
    Check (HrxSignalUnsupported (&deep) == HRX_UNSUPPORTED_BIT_DEPTH &&
           HrxFrameLayoutCompute (&deep, &layout) == HRX_UNSUPPORTED_BIT_DEPTH,
           "a board-sized 30-bit signal: the signal check and the frame layout give the same reason"
           " (bit depth), so the pin shows black frames");
  }

  // 一个领先边沿的处置（HrxPinFrameAction）：
  // 未锁定（InputReady 0）：有帧也要归还并交黑帧；没有帧而节拍到期交黑帧；否则 PENDING。
  Check (HrxPinFrameAction (-1, 0u, 0u, 1u) == HRX_PIN_ACT_BLACK,
         "no frame, tick due, not locked -> black frame");
  Check (HrxPinFrameAction (0, 0u, 0u, 1u) == HRX_PIN_ACT_DROP_BLACK,
         "a frame while not locked -> return it, count the drop, deliver black");
  Check (HrxPinFrameAction (-1, 0u, 0u, 0u) == HRX_PIN_ACT_PENDING,
         "no frame, no tick -> STATUS_PENDING");
  // 锁定 0.5 秒（InputReady 0）：同样归还并交黑帧。
  held = 5000000ull;
  Check (HrxPinInputReady (&sig1080, held) == 0u &&
         HrxPinFrameAction (1, 0u, HrxPinInputReady (&sig1080, held), 0u) == HRX_PIN_ACT_DROP_BLACK,
         "locked 0.5 s with a completed frame -> return it, deliver black");
  // 锁定 1.2 秒且有完成帧：转换并交出。
  held = HRX_PIN_LOCK_STABLE_100NS + 2000000ull;
  Check (HrxPinInputReady (&sig1080, held) == 1u &&
         HrxPinFrameAction (2, 0u, HrxPinInputReady (&sig1080, held), 1u) == HRX_PIN_ACT_FRAME,
         "locked 1.2 s with a completed frame -> convert and deliver");
  // "可能不完整"的帧：归还并计丢帧，继续取（即使锁定已满 1 秒）。
  Check (HrxPinFrameAction (0, 1u, 1u, 0u) == HRX_PIN_ACT_DROP_CONTINUE,
         "a maybe-incomplete frame -> return it, count the drop, keep taking");
  // 节拍残留而画面可交出：不写黑帧（等帧 DMA 的下一次 KsPinAttemptProcessing）。
  Check (HrxPinFrameAction (-1, 0u, 1u, 1u) == HRX_PIN_ACT_PENDING,
         "stale tick while the input is ready -> PENDING (no black flash)");

  {
    uint64_t total = 0ull, cacheTotal = 0ull;
    uint32_t count = 0u, maximum = 0u, cacheCount = 0u, cacheMax = 0u, i;
    HRX_PIN_TS_STATE ts;
    int64_t stamp = 0, prev = -1;

    // 原始间隔 16,667 微秒等于 166,670 个 100 ns，不能取近似 60 Hz 的 166,667。
    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 0, 13430057335ull);
    for (i = 0u; i < 3u; i++) {
      uint32_t ok = HrxPinTimestampNext (&ts, 13430057335ull + (uint64_t)i * 16667ull * 10ull,
                                         166666ull, &stamp);

      Check (ok == 1u && stamp == (int64_t)i * 166670 && stamp > prev,
             "frame %u: 16667 us completion spacing gives timestamp %lld in 100 ns", i, (long long)stamp);
      prev = stamp;
      HrxPinConvertAccount (&total, &count, &maximum, (i + 1u) * 100u);
      HrxPinConvertAccount (&cacheTotal, &cacheCount, &cacheMax, (i + 2u) * 200u);
    }
    Check (total / count == 200ull && maximum == 300u,
           "conversion samples 100/200/300 us: average 200, maximum 300");
    Check (cacheTotal / cacheCount == 600ull && cacheMax == 800u,
           "cache maintenance samples 400/600/800 us: average 600, maximum 800");
    Check (HrxPinTimestampNext (&ts, 13430057335ull, 166666ull, &stamp) == 0u &&
           ts.LastPresentation == prev,
           "non-increasing completion time is rejected by timestamp guard instead of previous + 1");
  }

  // 开发板实测基值（帧导出 isr time = 14,543,978,310）：k = 0..5 按 166,667 递增，首帧帧龄
  // 20,000，锚点流时间 1,000,000，k = 2 丢弃 -> 交出 980,000、1,146,667、1,480,001、1,646,668、
  // 1,813,335，相邻差 166,667、333,334、166,667、166,667，且 k = 3 携带一次不连续标志。
  {
    const uint64_t       baseIsr = 14543978310ull;
    const uint64_t       step = 166667ull;
    static const int64_t wantPts[5] = { 980000, 1146667, 1480001, 1646668, 1813335 };
    static const int64_t wantDiff[4] = { 166667, 333334, 166667, 166667 };
    static const uint32_t wantDisc[5] = { 0u, 0u, 1u, 0u, 0u };
    HRX_PIN_TS_STATE     ts;
    HRX_PIN_STREAM_STATS st;
    int64_t              outPts[5];
    uint32_t             outDisc[5];
    uint32_t             k, outIdx = 0u;

    Check (HrxPinTimestampMinStep (166666ull) == 83333ull &&
           HrxPinTimestampMinStep (166667ull) == 83333ull &&
           HrxPinTimestampMinStep (333333ull) == 166666ull &&
           HrxPinTimestampMinStep (0ull) == 83333ull,
           "half-frame minimum step: 1080p60 (166666 / 166667) -> 83333, 30 Hz -> 166666");

    HrxPinTimestampReset (&ts);
    HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
    for (k = 0u; k <= 5u; k++) {
      uint64_t frameTime = baseIsr + (uint64_t)k * step;
      int64_t  pts = 0;

      if (k == 2u) {
        HrxPinRecordDrop (&st, HRX_DROP_REASON_INCOMPLETE);
        continue;
      }
      if (ts.AnchorValid == 0u) {
        HrxPinTimestampAnchor (&ts, 1000000, frameTime + 20000ull);
      }
      Check (HrxPinTimestampNext (&ts, frameTime, step, &pts) == 1u,
             "board isr base sequence k=%u accepted (pts %lld)", k, (long long)pts);
      outPts[outIdx] = pts;
      outDisc[outIdx] = HrxPinConsumeDiscontinuity (&st);
      st.PictureNumber++;
      outIdx++;
    }
    Check (outIdx == 5u && memcmp (outPts, wantPts, sizeof (wantPts)) == 0,
           "k=0..5 with k=2 dropped delivers 980000, 1146667, 1480001, 1646668, 1813335");
    Check ((outPts[1] - outPts[0]) == wantDiff[0] &&
           (outPts[2] - outPts[1]) == wantDiff[1] &&
           (outPts[3] - outPts[2]) == wantDiff[2] &&
           (outPts[4] - outPts[3]) == wantDiff[3],
           "adjacent deltas are 166667, 333334, 166667, 166667");
    Check (memcmp (outDisc, wantDisc, sizeof (wantDisc)) == 0 && st.DropCount == 1ull,
           "discontinuity flag is set on k=3 right after dropped k=2 and cleared thereafter");
  }

  // 首帧帧龄大于当前流时间（age > StreamNow）：首帧钳为 0，锚点随之平移 age - StreamNow，第 2 帧
  // 起与首帧相差真实的采集间隔。
  {
    const uint64_t   baseIsr = 14543978310ull;
    const uint64_t   step = 166667ull;
    HRX_PIN_TS_STATE ts;
    int64_t          pts0 = -1, pts1 = -1, pts2 = -1;

    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 50000, baseIsr + 120000ull);
    Check (HrxPinTimestampNext (&ts, baseIsr, step, &pts0) == 1u && pts0 == 0 && ts.StreamAnchor == 120000,
           "age (120000) > StreamNow (50000): frame 0 clamps to 0 and the stream anchor moves by 70000");
    Check (HrxPinTimestampNext (&ts, baseIsr + step, step, &pts1) == 1u && pts1 == 166667,
           "frame 1 lands one capture interval after frame 0 (166667)");
    Check (HrxPinTimestampNext (&ts, baseIsr + 2ull * step, step, &pts2) == 1u &&
           pts2 == 333334 && (pts2 - pts1) == 166667,
           "frame 2 continues at 333334 (+166667)");

    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 0, baseIsr + 2000ull);
    Check (HrxPinTimestampNext (&ts, baseIsr, step, &pts0) == 1u && pts0 == 0 &&
           HrxPinTimestampNext (&ts, baseIsr + step, step, &pts1) == 1u && pts1 == 166667,
           "StreamNow 0 with 0.2 ms frame age: frame 0 clamps to 0, frame 1 lands at 166667 without ts_guard drop");

    // 首帧帧龄 200,000 大于"当前流时间 10,000 + 半帧 83,333"：旧做法第 2 帧为
    // 10,000 + 166,667 - 200,000 = -23,333，与被钳为 0 的首帧相差不到半帧而被守护丢弃并计真实丢帧。
    // 锚点平移之后 k = 0～5 全部交出，相邻差都是 166,667。ISR 完成时刻取开发板帧导出的 isr time。
    {
      static const int64_t want[6] = { 0, 166667, 333334, 500001, 666668, 833335 };
      HRX_PIN_STREAM_STATS st;
      int64_t              got[6];
      uint32_t             k, delivered = 0u;

      HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
      HrxPinTimestampReset (&ts);
      HrxPinTimestampAnchor (&ts, 10000, baseIsr + 200000ull);
      for (k = 0u; k < 6u; k++) {
        int64_t pts = -1;

        if (HrxPinTimestampNext (&ts, baseIsr + (uint64_t)k * step, 166666ull, &pts)) {
          got[delivered++] = pts;
        } else {
          (void)HrxPinRecordTsGuard (&st, HRX_PIN_ACT_FRAME);
        }
      }
      Check (delivered == 6u && memcmp (got, want, sizeof (want)) == 0 && st.DropTsGuard == 0ull &&
             st.DropCount == 0ull,
             "first frame age 200000 > StreamNow 10000 + half frame: k=0..5 delivered 0, 166667 .. 833335,"
             " no ts_guard drop (delivered %u)", delivered);
    }
  }

  // 黑帧在 k = 1 的 ISR 完成时刻之后 10,000 写出，随后到达 k = 1 与 k = 2：
  // k = 1 因时间倒退被守护丢弃、ts_guard 计数加 1；随后交出的 k = 2 严格递增且差 >= 83,333。
  // 同时核对稳定期换黑帧与纯节拍黑帧触发守护时不计入 dropped。
  {
    const uint64_t       baseIsr = 14543978310ull;
    const uint64_t       step = 166667ull;
    HRX_PIN_TS_STATE     ts;
    HRX_PIN_STREAM_STATS st;
    int64_t              pts0 = 0, ptsBlack = 0, ptsK1 = 0, ptsEarly = 0, ptsK2 = 0;

    HrxPinTimestampReset (&ts);
    HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
    HrxPinTimestampAnchor (&ts, 1000000, baseIsr + 20000ull);
    Check (HrxPinTimestampNext (&ts, baseIsr, step, &pts0) == 1u && pts0 == 980000,
           "k=0 delivered at 980000");
    Check (HrxPinTimestampNext (&ts, baseIsr + step + 10000ull, step, &ptsBlack) == 1u &&
           ptsBlack == 1156667 && (ptsBlack - pts0) >= 83333,
           "black frame at k=1 + 10000 delivered at 1156667 (delta 176667 >= 83333)");
    Check (HrxPinTimestampNext (&ts, baseIsr + step, step, &ptsK1) == 0u,
           "late k=1 (1146667 < 1156667) is rejected by timestamp guard");
    Check (HrxPinRecordTsGuard (&st, HRX_PIN_ACT_FRAME) == 1u &&
           st.DropTsGuard == 1ull && st.DropCount == 1ull && st.Discontinuity == 1u,
           "ts_guard on live frame increments DropTsGuard, DropCount and sets Discontinuity");
    Check (HrxPinTimestampNext (&ts, baseIsr + step + 10000ull + 83332ull, step, &ptsEarly) == 0u,
           "forward sample with delta 83332 (< half frame 83333) is also rejected");
    Check (HrxPinTimestampNext (&ts, baseIsr + 2ull * step, step, &ptsK2) == 1u &&
           ptsK2 == 1313334 && (ptsK2 - ptsBlack) == 156667 && (ptsK2 - ptsBlack) >= 83333 &&
           HrxPinConsumeDiscontinuity (&st) == 1u,
           "k=2 delivered at 1313334 (delta 156667 >= 83333) with discontinuity flag set");

    Check (HrxPinRecordTsGuard (&st, HRX_PIN_ACT_DROP_BLACK) == 0u &&
           st.StabilizeBlack == 1ull && st.DropTsGuard == 1ull && st.DropCount == 1ull &&
           st.Discontinuity == 0u,
           "ts_guard on stabilization black frame accounts StabilizeBlack without incrementing dropped or Discontinuity");
    Check (HrxPinRecordTsGuard (&st, HRX_PIN_ACT_BLACK) == 0u &&
           st.StabilizeBlack == 1ull && st.DropTsGuard == 1ull && st.DropCount == 1ull &&
           st.Discontinuity == 0u,
           "ts_guard on synthetic no-signal tick black frame does not count a dropped input frame");
  }

  // 开流锁定起点与稳定期换黑帧统计：
  // 1) 信号已连续锁定 300 秒时开流 -> 第一帧即交输入画面，dropped 为 0；
  // 2) 开流前 0.5 秒才锁定 -> 前 30 帧（未满 1 秒）交黑帧且计入 stabilize_black、dropped 保持 0，
  //    满 1 秒起（第 31 帧）切换为输入画面；
  // 3) 开流前缓冲环残留计数（stats-start.txt 实测 completed 4, dropped 1）不计入新流。
  {
    const uint64_t       lockAt = 500000000ull;
    uint64_t             acquire300s = lockAt + 300ull * HRX_PIN_LOCK_STABLE_100NS;
    uint64_t             acquireHalf = lockAt + 5000000ull;
    HRX_PIN_STREAM_STATS st;
    uint32_t             k, blackFrames = 0u, liveFrames = 0u;

    HrxPinStreamStatsInit (&st, 1ull, 4ull, 1ull);
    HrxPinSyncRingCounters (&st, 1ull, 4ull, 1ull);
    Check (st.CompletedFrames == 0ull && st.DropCount == 0ull && st.DropRing == 0ull,
           "pre-stream residual ring counts (completed 4, dropped 1) do not leak into the new stream");

    held = HrxPinLockHeld100ns (&sig1080, lockAt, acquire300s);
    Check (held == 300ull * HRX_PIN_LOCK_STABLE_100NS &&
           HrxPinInputReady (&sig1080, held) == 1u &&
           HrxPinFrameAction (0, 0u, HrxPinInputReady (&sig1080, held), 0u) == HRX_PIN_ACT_FRAME &&
           st.DropCount == 0ull && st.StabilizeBlack == 0ull,
           "signal locked for 300 s before ACQUIRE: frame 0 delivers input video with 0 drops");

    HrxPinStreamStatsInit (&st, 2ull, 0ull, 0ull);
    for (k = 0u; k < 60u; k++) {
      uint64_t now = acquireHalf + (uint64_t)k * 166667ull;
      uint32_t ready = HrxPinInputReady (&sig1080, HrxPinLockHeld100ns (&sig1080, lockAt, now));
      uint32_t act = HrxPinFrameAction (0, 0u, ready, 0u);

      if (act == HRX_PIN_ACT_DROP_BLACK) {
        HrxPinRecordStabilizeBlack (&st);
        blackFrames++;
      } else if (act == HRX_PIN_ACT_FRAME) {
        liveFrames++;
      }
      st.PictureNumber++;
    }
    Check (blackFrames == 30u && liveFrames == 30u &&
           st.StabilizeBlack == 30ull && st.DropCount == 0ull && st.Discontinuity == 0u,
           "locked 0.5 s before ACQUIRE: 30 stabilization black frames, then 30 live frames, dropped stays 0");
    Check (HrxPinLockHeld100ns (&sig1080, 0ull, acquire300s) == 0ull &&
           HrxPinLockHeld100ns (&sig1080, acquire300s, lockAt) == 0ull,
           "HrxPinLockHeld100ns guards zero lock timestamp and clock skew");
  }
}

// =====================================================================================================================
// 帧 DMA 的"开始"挡标志（节名 dma start fence，hrx_calc.h 的 HrxDmaStartGate）：设备停止、意外
// 移除、移除、进入 D3 与关机通知五条收尾路径在调"停止"之前置位设备级挡标志，"开始"在入口与取闸
// 之后各判一次，置位时不打开 DMA（frame-dma/design.md 的"开始与停止持单飞闸"）。FRAME 导出与
// 采集引脚按同一规则领取 DMA 占用凭据（avstream/design.md 的"引脚与帧交付"的占用序列）。
// 输入：信号描述是开发板实测的 1080p 读数（BoardRawDiag）经 HrxSignalDecode 得到的，判为受支持、
// 帧布局可建成（计划已建成）；收尾置挡之后"停止"关掉 DMA、引脚置重试与回到 D0 清挡的先后在开发板
// 上没有出现过（触发难，以代码审查为主），先后是设想值。
// =====================================================================================================================
static void
TestDmaStartFence (void)
{
  HRX_SIGNAL       sig;
  HRX_FRAME_LAYOUT layout;
  const uint64_t   now = 14543978310ull;   // 开发板实测：帧导出的 isr time（100 ns）
  uint64_t         owner = 0ull, serial = 41ull, diagTok = 0ull, pinTok = 0ull;

  Section ("dma start fence");

  // 判定次序：挡标志排第一，其次是开关，最后是控制状态。挡标志 1（还没写过原因）与 2（已写过）
  // 都判 FENCED。
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_OPEN,
         "no fence, the device is on, control state IDLE -> the frame DMA may open");
  Check (HrxDmaStartGate (1u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_FENCED,
         "fence 1 (the reason is not written yet) -> FENCED");
  Check (HrxDmaStartGate (2u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_FENCED,
         "fence 2 (the reason is already written) -> FENCED");
  Check (HrxDmaStartGate (1u, 0u, HRX_CTRL_STATE_OFF) == HRX_DMA_START_FENCED,
         "the fence is judged before the switch and the control state");
  Check (HrxDmaStartGate (0u, 0u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_DISABLED,
         "switch 0 -> DISABLED");
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_OFF) == HRX_DMA_START_NOT_IDLE,
         "control state OFF -> NOT_IDLE");
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_WAIT) == HRX_DMA_START_NOT_IDLE,
         "control state WAIT -> NOT_IDLE");
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_FAILED) == HRX_DMA_START_NOT_IDLE,
         "control state FAILED -> NOT_IDLE");

  // 收尾序列的先后。真实输入：开发板实测的 1080p 读数解码出的信号描述——受支持、计划可建成。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.Locked == 1u && sig.Width == 1920u && sig.Height == 1080u &&
         HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE &&
         HrxFrameLayoutCompute (&sig, &layout) == HRX_UNSUPPORTED_NONE,
         "board reading 0x01111020 decodes to a supported 1920x1080 signal whose plan is built");

  // 引脚打开过 DMA，收尾置挡之后"停止"把它关掉：引脚按"DMA 丢失"处置（代号未变）。
  Check (HrxPinDmaLost (1u, 0u, 1u) == 1u,
         "expect open 1, dma open 0 after the teardown stop, same generation -> DMA lost");
  // 引脚置"开始"重试，处理函数此刻重试。
  Check (HrxPinStartRetryDue (1u, 1u, 1u, 0u, now, now) == 1u,
         "start retry pending, plan ready, same generation, dma closed, retry time reached -> retry now");
  // 下电之前控制状态仍是 IDLE：挡标志先判，DMA 不打开。对照是起点的判定（没有挡标志时打开），
  // 也就是原单的窗口。
  Check (HrxDmaStartGate (1u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_FENCED &&
         HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_OPEN,
         "before power off the control state is still IDLE: fenced -> FENCED, unfenced -> OPEN");
  // "开始"成功返回而没有打开 DMA：引脚保留重试（返回错误会让它停在黑帧）。
  Check (HrxPinStartNeedsRetry (1u, 0u, 1u, 0u) == 1u,
         "start succeeded without opening the dma -> the pin keeps the retry");
  // 下电之后控制状态是 OFF，仍然 FENCED；回到 D0、清挡、重新上电之后可以打开。
  Check (HrxDmaStartGate (1u, 1u, HRX_CTRL_STATE_OFF) == HRX_DMA_START_FENCED,
         "after power off (control state OFF) the fence still keeps the dma closed");
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_OPEN,
         "after returning to D0 and clearing the fence a new start may open the dma");

  // 导出与引脚按同一规则领、放占用凭据：起始 owner 0、serial 41。
  Check (HrxPinDmaClaimGated (&owner, &serial, &diagTok, 0u) == 1u &&
         diagTok == 42ull && owner == 42ull,
         "the FRAME export claims token 42 while nobody owns the dma");
  pinTok = 0ull;
  Check (HrxPinDmaClaimGated (&owner, &serial, &pinTok, 0u) == 0u && pinTok == 0ull &&
         owner == 42ull,
         "while the export owns the dma a capture pin cannot claim and gets no token");
  HrxPinDmaRelease (&owner, diagTok, 1u);
  Check (owner == 0ull && HrxPinDmaClaimGated (&owner, &serial, &pinTok, 0u) == 1u &&
         pinTok == 43ull,
         "a successful export stop releases the claim; the pin then claims token 43");
  diagTok = 0ull;
  Check (HrxPinDmaClaimGated (&owner, &serial, &diagTok, 0u) == 0u && diagTok == 0ull,
         "while the pin owns the dma the FRAME export cannot claim");
  HrxPinDmaRelease (&owner, pinTok, 0u);
  Check (owner == 43ull && HrxPinDmaClaimGated (&owner, &serial, &diagTok, 0u) == 0u,
         "a failed pin stop keeps token 43 and the export stays refused");
  // 适配器释放期间（DmaResourceRelease 为 1）即使 owner 已清也不能领下一轮。
  owner = 0ull;
  Check (HrxPinDmaClaimGated (&owner, &serial, &diagTok, 1u) == 0u && owner == 0ull &&
         HrxPinDmaClaimGated (&owner, &serial, &diagTok, 0u) == 1u && diagTok == 44ull,
         "the resource release refuses a new claim; after it ends the export claims token 44");
}

// =====================================================================================================================
// SIGNAL 的出参（HRX-CAP-CTRL-SIG）：驱动与 hrxdiag 共用的解码规则与工具读的偏移。
// 输入是开发板那次锁定的解码结果 1920x1080p59.94（原始读数由解码结果反推，不是开发板读数）。
// =====================================================================================================================
static void
TestDiagSignal (void)
{
  HRX_SIGNAL_RAW      raw;
  HRX_SIGNAL          sig;
  HRX_LOCK_CONDITION  lock;
  HRX_DIAG_SIGNAL     out;
  const unsigned char *buf = (const unsigned char *)&out;

  Section ("diag signal");

  BuildRaw (&Sig1080p5994, &raw);
  HrxSignalDecode (&raw, &sig);
  HrxSignalLockCondition (&raw, &lock);
  memset (&out, 0, sizeof (out));
  out.Version = HRX_DIAG_SIGNAL_VERSION;
  out.Size = sizeof (HRX_DIAG_SIGNAL);
  out.Signal = sig;
  out.Raw = raw;
  out.Lock = lock;

  // 工具按 Signal 的偏移读宽高、像素时钟与帧率，按 Lock 的偏移读三个锁定条件。
  Check (LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, Width)) == 1920u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, Height)) == 1080u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, VBackPorch)) == 36u,
         "SIGNAL: the tool reads 1920 x 1080 with a 36-line v back porch at the Signal offsets");
  Check (LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, PixelClock)) == 148356000u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, FrameNum)) == 16484u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, FrameDen)) == 275u,
         "SIGNAL: pixel clock 148356000 Hz, frame rate 16484/275 Hz (59.94 Hz) at the Signal offsets");
  Check (LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Lock) + offsetof (HRX_LOCK_CONDITION, All)) == 1u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Raw) + offsetof (HRX_SIGNAL_RAW, CmuTmdsQpClkFreq)) == 37089u,
         "SIGNAL: Lock.All at Lock+12 is 1 and the raw TMDS clock reading is 37089 at the Raw offset");

  // 锁定条件之一消失：信号描述与工具读的判决都为未锁定，时序字段照样解出。
  raw.CmuStatus = 0u;
  HrxSignalDecode (&raw, &out.Signal);
  HrxSignalLockCondition (&raw, &out.Lock);
  Check (out.Signal.Locked == 0u && out.Signal.Width == 1920u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Lock) + offsetof (HRX_LOCK_CONDITION, All)) == 0u,
         "SIGNAL: CMU_STATUS bit4 clear -> not locked (Lock.All 0), timing still decoded");
}

// =====================================================================================================================
// 过滤器与引脚的标准属性（HRX-CAP-AVS-PROP）：出参结构的大小与 SignalLocked 的判定。
// 驱动侧处理函数在 hrx_filter.c（PROPSETID_VIDCAP_VIDEODECODER 的三个只读属性）与
// hrx_pin.c（PROPSETID_VIDCAP_DROPPEDFRAMES 的当前计数），规则按 avstream/design.md 的
// "标准属性"。真实输入：开发板实测的 1080p 读数（BoardRawDiag）解码出的信号描述。
// =====================================================================================================================
static uint32_t
StdSignalLocked (const HRX_SIGNAL *Sig)
{
  // 与驱动处理函数同一规则：已锁定且受支持（hrx_calc.h 的 HrxSignalUnsupported 为 NONE）。
  return (Sig != NULL && Sig->Locked != 0u &&
          HrxSignalUnsupported (Sig) == HRX_UNSUPPORTED_NONE) ? 1u : 0u;
}

static void
TestStdProps (void)
{
  HRX_SIGNAL sig;

  Section ("std props");
  // 出参结构的大小（x64 与 ARM64 相同：字段只有 4、8 字节整数，没有指针）。
  // KSPROPERTY_VIDEODECODER_CAPS_S = KSPROPERTY 24 + 4 个字段 × 4；STATUS_S = 24 + 2 × 4；
  // STATUS2_S = 24 + 3 × 4（多一个 ChromaLock）；KSPROPERTY_DROPPEDFRAMES_CURRENT_S =
  // KSPROPERTY 24 + 8 + 8 + 4（PictureNumber 按 8 字节对齐，末尾补 4 字节）。
  Check (40u == 24u + 4u * 4u && 32u == 24u + 2u * 4u && 36u == 24u + 3u * 4u,
         "VIDEODECODER CAPS/STATUS/STATUS2 data are 40/32/36 bytes (KSPROPERTY header 24)");
  Check (48u == 24u + 8u + 8u + 4u + 4u,
         "DROPPEDFRAMES_CURRENT data is 48 bytes (PictureNumber and DropCount 8 bytes, tail padding)");

  // SignalLocked：真实输入（开发板实测的 1080p 读数解码）判 1；同一描述未锁定判 0；
  // 宽 4098（超过能力上限，不受支持）判 0。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.Locked == 1u && sig.Width == 1920u && StdSignalLocked (&sig) == 1u,
         "board 1080p reading: locked and supported -> SignalLocked 1");
  sig.Locked = 0u;
  Check (StdSignalLocked (&sig) == 0u,
         "the same reading with Locked 0 -> SignalLocked 0");
  sig.Locked = 1u;
  sig.Width = 4098u;
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_WIDTH && StdSignalLocked (&sig) == 0u,
         "width 4098 is unsupported -> SignalLocked 0");
}

// =====================================================================================================================
// 分段耗时五档直方图、BGR24 NEON 逐字节等价性与专用高优先级线程排空状态机
// =====================================================================================================================
static void
TestStageTimingHist (void)
{
  HRX_STAGE_TIMING conv;
  HRX_STAGE_TIMING cache;
  HRX_STAGE_TIMING waitSt;
  // 开发板实测三组格式采集停止汇总行的真实耗时读数（微秒）：
  // NV12 conv avg 13124 / max 48098, cache avg 99 / max 285；
  // YUY2 conv avg 13592 / max 46866, cache avg 101 / max 276；
  // BGR0 conv avg 8185 / max 17946, cache avg 133 / max 345。
  static const uint32_t boardConvUs[6] = { 8185u, 13124u, 13592u, 17946u, 46866u, 48098u };
  static const uint32_t boardCacheUs[6] = { 99u, 285u, 101u, 276u, 133u, 345u };
  uint32_t i;

  Section ("stage timing");
  Check (HrxPinStageBinIndex (0u) == 0u && HrxPinStageBinIndex (7999u) == 0u &&
         HrxPinStageBinIndex (8000u) == 1u && HrxPinStageBinIndex (11999u) == 1u &&
         HrxPinStageBinIndex (12000u) == 2u && HrxPinStageBinIndex (15999u) == 2u &&
         HrxPinStageBinIndex (16000u) == 3u && HrxPinStageBinIndex (23999u) == 3u &&
         HrxPinStageBinIndex (24000u) == 4u && HrxPinStageBinIndex (48098u) == 4u,
         "5-bin boundaries: [0,8000)->0, [8000,12000)->1, [12000,16000)->2, [16000,24000)->3, >=24000->4");

  HrxPinStageTimingReset (&conv);
  HrxPinStageTimingReset (&cache);
  HrxPinStageTimingReset (&waitSt);
  Check (conv.Count == 0u && conv.TotalUs == 0ull && conv.MaxUs == 0u &&
         HrxPinStageTimingAvgUs (&conv) == 0u,
         "empty stage timing reports avg 0, max 0, count 0");

  for (i = 0u; i < 6u; i++) {
    HrxPinStageTimingRecord (&conv, boardConvUs[i]);
    HrxPinStageTimingRecord (&cache, boardCacheUs[i]);
  }
  Check (conv.Count == 6u && conv.MaxUs == 48098u &&
         HrxPinStageTimingAvgUs (&conv) ==
         (8185u + 13124u + 13592u + 17946u + 46866u + 48098u) / 6u &&
         conv.Bins[0] == 0u && conv.Bins[1] == 1u && conv.Bins[2] == 2u &&
         conv.Bins[3] == 1u && conv.Bins[4] == 2u,
         "board measured conv samples -> bins [0/1/2/1/2], max 48098 us");
  Check (cache.Count == 6u && cache.MaxUs == 345u &&
         HrxPinStageTimingAvgUs (&cache) == (99u + 285u + 101u + 276u + 133u + 345u) / 6u &&
         cache.Bins[0] == 6u && cache.Bins[1] == 0u && cache.Bins[2] == 0u &&
         cache.Bins[3] == 0u && cache.Bins[4] == 0u,
         "board measured cache samples (99..345 us) -> all 6 in [0,8000) bin, max 345 us");

  // 同一轮 HrxPinProcess 连续交出两帧：第 1 帧起点为函数入口，第 2 帧起点更新为第 1 帧
  // KsStreamPointerAdvance 返回时刻，不把第 1 帧转换耗时（3200 us）重复算进第 2 帧等待。
  {
    const uint64_t procEntry100ns = 14543978310ull;
    const uint64_t f0C0 = procEntry100ns + 350ull;        // 第 1 帧等待 35 us
    const uint64_t f0AdvanceDone = f0C0 + 990ull + 32000ull + 120ull; // cache 99 us + conv 3200 us + advance 12 us
    const uint64_t f1C0 = f0AdvanceDone + 180ull;         // 第 2 帧等待 18 us

    HrxPinStageTimingRecord (&waitSt, HrxElapsedUs32 (procEntry100ns, f0C0));
    HrxPinStageTimingRecord (&waitSt, HrxElapsedUs32 (f0AdvanceDone, f1C0));
    Check (waitSt.Count == 2u && waitSt.MaxUs == 35u &&
           HrxPinStageTimingAvgUs (&waitSt) == 26u && waitSt.Bins[0] == 2u,
           "loop multi-frame wait uses post-Advance timestamp (35 us and 18 us, excluding frame 0 conv)");
    Check (HrxElapsedUs32 (1000ull, 500ull) == 0u && HrxElapsedUs32 (1000ull, 1000ull) == 0u,
           "HrxElapsedUs32 clamps equal or reversed timestamps to 0");
  }

  // ACQUIRE 开流清零复位：计数、总和、最大值与全部五档桶均归零。
  HrxPinStageTimingReset (&conv);
  Check (conv.TotalUs == 0ull && conv.Count == 0u && conv.MaxUs == 0u &&
         conv.Bins[0] == 0u && conv.Bins[1] == 0u && conv.Bins[2] == 0u &&
         conv.Bins[3] == 0u && conv.Bins[4] == 0u,
         "HrxPinStageTimingReset clears total, count, max and all 5 histogram bins");
}

// 专用处理线程的处理器选择与每帧转换所在处理器的计数（hrx_calc.h 的 HrxCpuPickFastest、
// HrxCpuClassMap、HrxConvCpuCountRecord）。输入取自本板固件 MADT 的 GICC 项（edk2-rk3588
// Silicon/Rockchip/RK3588/AcpiTables/Madt.aslc）：处理器 0～3 为 Cortex-A55、能效等级 0，
// 处理器 4～7 为 Cortex-A76、能效等级 1。
static void
TestCpuPick (void)
{
  static const uint8_t rk3588[HRX_CPU_TABLE_MAX] = { 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u };
  static const uint8_t uniform[HRX_CPU_TABLE_MAX] = { 0u };
  static const uint8_t three[HRX_CPU_TABLE_MAX] = { 0u, 0u, 2u, 2u, 1u, 1u, 2u, 1u };
  HRX_CPU_PICK pick;
  HRX_CONV_CPU_COUNT cnt;

  Section ("cpu pick");
  HrxCpuPickFastest (rk3588, 0xFFull, &pick);
  Check (pick.FastMask == 0xF0ull && pick.FastClass == 1u && pick.MinClass == 0u && pick.Present == 8u,
         "RK3588 MADT classes A55=0 x4, A76=1 x4 -> affinity 0xF0 (processors 4..7), classes 0..1");
  Check (HrxCpuClassMap (rk3588, 0xFFull) == 0xFFFFFFFF11110000ull,
         "RK3588 class map for the log line -> 0xFFFFFFFF11110000 (0xF = no reading)");

  // 固件不填能效等级（全为 0）或没有大小核之分：不限制亲和性。
  HrxCpuPickFastest (uniform, 0xFFull, &pick);
  Check (pick.FastMask == 0ull && pick.FastClass == 0u && pick.MinClass == 0u && pick.Present == 8u,
         "all 8 processors class 0 -> affinity 0 (no restriction)");
  // 查询失败（没有任何读数）：不限制亲和性。
  HrxCpuPickFastest (rk3588, 0ull, &pick);
  Check (pick.FastMask == 0ull && pick.Present == 0u && pick.FastClass == 0u && pick.MinClass == 0u,
         "no processor reading -> affinity 0, present 0");
  // 只读到处理器 4～7（同一等级）：不限制亲和性。
  HrxCpuPickFastest (rk3588, 0xF0ull, &pick);
  Check (pick.FastMask == 0ull && pick.Present == 4u && pick.FastClass == 1u && pick.MinClass == 1u,
         "readings only for processors 4..7 (all class 1) -> affinity 0");
  // 三档等级：只取最高的一档。
  HrxCpuPickFastest (three, 0xFFull, &pick);
  Check (pick.FastMask == 0x4Cull && pick.FastClass == 2u && pick.MinClass == 0u,
         "classes 0,0,2,2,1,1,2,1 -> affinity 0x4C (class 2 only)");

  // 每帧计数：按结束时所在处理器的等级判定，起止编号不同计一次换核。
  HrxCpuPickFastest (rk3588, 0xFFull, &pick);
  HrxConvCpuCountReset (&cnt);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, 5u, 5u);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, 1u, 1u);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, 6u, 2u);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, 2u, 7u);
  HrxConvCpuCountRecord (&cnt, rk3588, 0xFFull, pick.FastClass, HRX_CPU_TABLE_MAX, HRX_CPU_TABLE_MAX);
  Check (cnt.Fast == 2u && cnt.Slow == 3u && cnt.Migrated == 2u,
         "frames on 5->5, 1->1, 6->2, 2->7, outside group 0 -> fast 2, slow 3, migrated 2");
  // 能效表为空（线程没有启动过、表未填）：全部计为 slow，不误报 fast。
  HrxConvCpuCountReset (&cnt);
  HrxConvCpuCountRecord (&cnt, rk3588, 0ull, 0u, 4u, 4u);
  Check (cnt.Fast == 0u && cnt.Slow == 1u && cnt.Migrated == 0u,
         "empty class table -> counted slow");
  HrxConvCpuCountReset (&cnt);
  Check (cnt.Fast == 0u && cnt.Slow == 0u && cnt.Migrated == 0u, "HrxConvCpuCountReset clears all counts");
}

// 构造直接比对标量与 NEON 的 BGR24 转换计划（支持奇偶任意宽高与非紧致行距）。
static void
BuildDirectBgrPlan (HRX_CONV_PLAN *Plan, uint32_t SrcW, uint32_t SrcH, uint32_t SrcYStride,
                    uint32_t OutFmt, uint32_t OutW, uint32_t OutH, uint32_t OutStride,
                    uint32_t Chroma, uint32_t Range, uint32_t BottomUp,
                    uint32_t *MapBuf)
{
  uint32_t x, y;

  memset (Plan, 0, sizeof (*Plan));
  Plan->SrcLayout.StoreFormat = 0u;
  Plan->SrcLayout.UvSwapEn = 1u;
  Plan->SrcLayout.YStride = SrcYStride;
  Plan->SrcLayout.BufferBytes = SrcYStride * SrcH;
  Plan->SrcLayout.Width = SrcW;
  Plan->SrcLayout.Height = SrcH;
  Plan->SrcLayout.ColorFormat = HRX_COLOR_FMT_RGB;
  Plan->SrcWidth = SrcW;
  Plan->SrcHeight = SrcH;
  Plan->ChromaStandard = Chroma;
  Plan->QuantRange = Range;
  Plan->OutFormat = OutFmt;
  Plan->OutWidth = OutW;
  Plan->OutHeight = OutH;
  Plan->OutStride = OutStride;
  Plan->BottomUp = BottomUp;
  Plan->MapX = MapBuf;
  Plan->MapXLen = OutW;
  Plan->MapY = MapBuf + OutW;
  Plan->MapYLen = OutH;
  for (x = 0u; x < OutW; x++) {
    MapBuf[x] = (uint32_t)((uint64_t)x * (uint64_t)SrcW / (uint64_t)OutW);
  }
  for (y = 0u; y < OutH; y++) {
    MapBuf[OutW + y] = (uint32_t)((uint64_t)y * (uint64_t)SrcH / (uint64_t)OutH);
  }
}

static uint32_t
NextXorShift32 (uint32_t *State)
{
  uint32_t x = *State;

  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *State = x;
  return x;
}

static void
TestConvNeon (void)
{
  static uint8_t  NeonSrc[6225920u];
  static uint8_t  NeonSrcBackup[6225920u];
  static uint8_t  DstRef[8600000u];
  static uint8_t  DstVec[8600000u];
  static uint32_t NeonMap[8192u];
  HRX_SIGNAL       boardSig;
  HRX_FRAME_LAYOUT lay;
  HRX_CONV_PLAN    plan;
  long long        freq = 0, t0 = 0, t1 = 0;
  double           cUs[3] = { 0.0, 0.0, 0.0 };
  double           nUs[3] = { 0.0, 0.0, 0.0 };
  uint32_t         fmt, stdIdx, rngIdx, x, y, i;

  Section ("conv neon");

  // 1) 有限范围展开覆盖全部 256 个输入字节值（0..255）：32x2 帧在三种输出与两种色度标准下逐字节一致。
  {
    uint32_t allMatch = 1u;

    for (i = 0u; i < 256u; i++) {
      NeonSrc[i * 3u + 0u] = (uint8_t)i;
      NeonSrc[i * 3u + 1u] = (uint8_t)(255u - i);
      NeonSrc[i * 3u + 2u] = (uint8_t)((i * 73u + 19u) & 0xFFu);
    }
    memcpy (NeonSrcBackup, NeonSrc, 256u * 3u);
    for (stdIdx = 0u; stdIdx < 2u; stdIdx++) {
      uint32_t chroma = (stdIdx == 0u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709;

      for (fmt = 0u; fmt < 3u; fmt++) {
        uint32_t stride = (fmt == HRX_CONV_OUT_NV12) ? 128u
                        : (fmt == HRX_CONV_OUT_YUY2) ? 256u : 512u;
        size_t   totalBytes = (fmt == HRX_CONV_OUT_NV12) ? (size_t)stride * 3u + 16u
                                                         : (size_t)stride * 2u + 16u;

        BuildDirectBgrPlan (&plan, 128u, 2u, 384u, fmt, 128u, 2u, stride,
                            chroma, HRX_RANGE_LIMITED, (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, NeonMap);
        memset (DstRef, 0x5Au, totalBytes);
        memset (DstVec, 0x5Au, totalBytes);
        HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
        HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
        if (memcmp (DstRef, DstVec, totalBytes) != 0 ||
            memcmp (NeonSrc, NeonSrcBackup, 256u * 3u) != 0) {
          allMatch = 0u;
        }
      }
    }
    Check (allMatch == 1u,
           "limited-range BGR24 covering all 256 byte values: NEON == scalar across NV12/YUY2/RGB32 & BT.601/709, src untouched");
  }

  // 2) 开发板实测 1920x1080 BGR24 布局（YStride = 5760，BufferBytes = 6,225,920）八条静态彩条：
  //    三种输出、全范围与有限范围、BT.709 与 BT.601 全组合逐字节比对，并测量主机耗时。
  HrxSignalDecode (&BoardRawDiag, &boardSig);
  HrxFrameLayoutCompute (&boardSig, &lay);
  memset (NeonSrc, 0x3Cu, lay.BufferBytes);
  for (y = 0u; y < 1080u; y++) {
    static const uint8_t bars[8][3] = {
      { 191u, 191u, 191u }, { 0u, 191u, 191u }, { 191u, 191u, 0u }, { 0u, 191u, 0u },
      { 191u, 0u, 191u },   { 0u, 0u, 191u },   { 191u, 0u, 0u },   { 0u, 0u, 0u },
    };
    for (x = 0u; x < 1920u; x++) {
      uint32_t bIdx = x / 240u;
      uint8_t *p = NeonSrc + (size_t)y * lay.YStride + (size_t)x * 3u;

      p[0] = bars[bIdx][0];
      p[1] = bars[bIdx][1];
      p[2] = bars[bIdx][2];
    }
  }
  memcpy (NeonSrcBackup, NeonSrc, lay.BufferBytes);

  QueryPerformanceFrequency (&freq);
  for (fmt = 0u; fmt < 3u; fmt++) {
    uint32_t stride = HrxPinStride (0, fmt, 1920u);
    uint32_t imgBytes = HrxModeImageBytes (fmt, 1920u, 1080u);
    uint32_t allCombOk = 1u;
    uint32_t iter;

    for (stdIdx = 0u; stdIdx < 2u; stdIdx++) {
      for (rngIdx = 0u; rngIdx < 2u; rngIdx++) {
        HRX_SIGNAL sigVar = boardSig;

        sigVar.ChromaStandard = (stdIdx == 0u) ? HRX_CHROMA_BT709 : HRX_CHROMA_BT601;
        sigVar.QuantRange = (rngIdx == 0u) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED;
        HrxConvPlanInit (&plan, &sigVar, &lay, fmt, 1920u, 1080u, stride,
                         (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, NeonMap, sizeof (NeonMap));
        memset (DstRef, 0xA5u, (size_t)imgBytes + 16u);
        memset (DstVec, 0xA5u, (size_t)imgBytes + 16u);
        HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
        HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
        if (memcmp (DstRef, DstVec, (size_t)imgBytes + 16u) != 0) {
          allCombOk = 0u;
        }
      }
    }
    Check (allCombOk == 1u && memcmp (NeonSrc, NeonSrcBackup, lay.BufferBytes) == 0,
           "1920x1080 BGR24 8-bar format %u: NEON == scalar across BT.709/601 x full/limited (%u bytes), src untouched",
           fmt, imgBytes);

    HrxConvPlanInit (&plan, &boardSig, &lay, fmt, 1920u, 1080u, stride,
                     (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, NeonMap, sizeof (NeonMap));
    QueryPerformanceCounter (&t0);
    for (iter = 0u; iter < 8u; iter++) {
      HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
    }
    QueryPerformanceCounter (&t1);
    if (freq > 0) {
      cUs[fmt] = ((double)(t1 - t0) * 1000000.0) / ((double)freq * 8.0);
    }
    QueryPerformanceCounter (&t0);
    for (iter = 0u; iter < 8u; iter++) {
      HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
    }
    QueryPerformanceCounter (&t1);
    if (freq > 0) {
      nUs[fmt] = ((double)(t1 - t0) * 1000000.0) / ((double)freq * 8.0);
    }
  }
  printf ("  note  host 1920x1080 BGR24 scalar C avg (8 runs): NV12 %.1f us, YUY2 %.1f us, RGB32 %.1f us"
          " (x64 lane-emulated NEON: NV12 %.1f us, YUY2 %.1f us, RGB32 %.1f us)\n",
          cUs[0], cUs[1], cUs[2], nUs[0], nUs[1], nUs[2]);

  // 3) 1920x1080 BGR24 伪随机内容一帧：覆盖任意像素配对平均与舍入边界，三种输出逐字节比对。
  {
    uint32_t rng = 0x9E3779B9u;

    for (y = 0u; y < 1080u; y++) {
      uint8_t *row = NeonSrc + (size_t)y * lay.YStride;

      for (x = 0u; x < 1920u; x++) {
        uint32_t r = NextXorShift32 (&rng);

        row[x * 3u + 0u] = (uint8_t)(r & 0xFFu);
        row[x * 3u + 1u] = (uint8_t)((r >> 8) & 0xFFu);
        row[x * 3u + 2u] = (uint8_t)((r >> 16) & 0xFFu);
      }
    }
    memcpy (NeonSrcBackup, NeonSrc, lay.BufferBytes);
    for (fmt = 0u; fmt < 3u; fmt++) {
      uint32_t stride = HrxPinStride (0, fmt, 1920u);
      uint32_t imgBytes = HrxModeImageBytes (fmt, 1920u, 1080u);
      uint32_t randOk = 1u;

      for (rngIdx = 0u; rngIdx < 2u; rngIdx++) {
        HRX_SIGNAL sigVar = boardSig;

        sigVar.QuantRange = (rngIdx == 0u) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED;
        HrxConvPlanInit (&plan, &sigVar, &lay, fmt, 1920u, 1080u, stride,
                         (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, NeonMap, sizeof (NeonMap));
        memset (DstRef, 0x5Au, (size_t)imgBytes + 16u);
        memset (DstVec, 0x5Au, (size_t)imgBytes + 16u);
        HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
        HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
        if (memcmp (DstRef, DstVec, (size_t)imgBytes + 16u) != 0) {
          randOk = 0u;
        }
      }
      Check (randOk == 1u && memcmp (NeonSrc, NeonSrcBackup, lay.BufferBytes) == 0,
             "1920x1080 BGR24 pseudo-random frame format %u: NEON == scalar (full & limited, 0 byte diff)",
             fmt);
    }
  }

  // 4) 奇数宽高、非 16 倍数尾部边界、非紧致源/目标行距及水平垂直缩放：
  //    覆盖 1919x1079、33x17、18x19、1x1、1918x1078、34x18 及 1280x720->1920x1080。
  {
    static const struct {
      uint32_t SrcW, SrcH, SrcPad, OutW, OutH, OutPad;
    } cases[] = {
      { 1919u, 1079u, 37u, 1919u, 1079u, 32u },
      {   33u,   17u, 19u,   33u,   17u, 16u },
      {   18u,   19u, 11u,   18u,   19u, 20u },
      {    1u,    1u,  5u,    1u,    1u,  8u },
      { 1918u, 1078u, 64u, 1918u, 1078u, 64u },
      {   34u,   18u,  0u,   34u,   18u,  0u },
      { 1280u,  720u, 64u, 1920u, 1080u, 64u },
    };
    uint32_t c;

    for (c = 0u; c < (uint32_t)(sizeof (cases) / sizeof (cases[0])); c++) {
      uint32_t srcStride = cases[c].SrcW * 3u + cases[c].SrcPad;
      uint32_t caseOk = 1u;

      for (fmt = 0u; fmt < 3u; fmt++) {
        uint32_t minOut = (fmt == HRX_CONV_OUT_NV12) ? ((cases[c].OutW + 1u) & ~1u)
                        : (fmt == HRX_CONV_OUT_YUY2) ? (cases[c].OutW * 2u)
                                                     : (cases[c].OutW * 4u);
        uint32_t outStride = minOut + cases[c].OutPad;
        uint32_t outRows = (fmt == HRX_CONV_OUT_NV12)
                         ? (cases[c].OutH + (cases[c].OutH + 1u) / 2u)
                         : cases[c].OutH;
        size_t totalBytes = (size_t)outStride * outRows + 32u;

        for (rngIdx = 0u; rngIdx < 2u; rngIdx++) {
          BuildDirectBgrPlan (&plan, cases[c].SrcW, cases[c].SrcH, srcStride,
                              fmt, cases[c].OutW, cases[c].OutH, outStride,
                              (c & 1u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709,
                              (rngIdx == 0u) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED,
                              (fmt == HRX_CONV_OUT_RGB32 && (c & 1u) == 0u) ? 1u : 0u,
                              NeonMap);
          memset (DstRef, 0xC3u, totalBytes);
          memset (DstVec, 0xC3u, totalBytes);
          HrxConvFrameScalar (&plan, NeonSrc, NeonSrc, DstRef);
          HrxConvFrameNeon (&plan, NeonSrc, NeonSrc, DstVec);
          if (memcmp (DstRef, DstVec, totalBytes) != 0) {
            caseOk = 0u;
          }
        }
      }
      Check (caseOk == 1u,
             "boundary %ux%u (srcStride+%u) -> %ux%u (outStride+%u): NEON == scalar across NV12/YUY2/RGB32 & padding",
             cases[c].SrcW, cases[c].SrcH, cases[c].SrcPad,
             cases[c].OutW, cases[c].OutH, cases[c].OutPad);
    }
  }
}

// 整帧转换一次写到 Ref，再按 n = NFrom..NTo 逐条带转换（顺序执行）写到 Out，核对两块缓冲的前
// Total 字节逐字节相同（两块缓冲先填 0x5A，含行距填充区与缓冲尾）。Engine 0 = 标量入口，1 = 驱动在
// ARM64 上走的 NEON 入口。全部一致返回 1；不一致的 n 写一行 info。
static uint32_t
ConvBandsMatchWhole (const HRX_CONV_PLAN *Plan, const uint8_t *Src, size_t Total, uint32_t NFrom,
                     uint32_t NTo, uint32_t Engine, uint8_t *Ref, uint8_t *Out)
{
  uint32_t ok = 1u;
  uint32_t n, i, s, e;

  memset (Ref, 0x5Au, Total);
  if (Engine == 0u) {
    HrxConvFrame (Plan, Src, Src, Ref);
  } else {
    HrxConvFrameNeon (Plan, Src, Src, Ref);
  }
  for (n = NFrom; n <= NTo; n++) {
    memset (Out, 0x5Au, Total);
    for (i = 0u; i < n; i++) {
      (void)HrxConvBandRange (Plan->OutHeight, n, i, &s, &e);
      if (s >= e) {
        continue;
      }
      if (Engine == 0u) {
        HrxConvRows (Plan, Src, Src, Out, s, e);
      } else {
        HrxConvRowsNeon (Plan, Src, Src, Out, s, e);
      }
    }
    if (memcmp (Ref, Out, Total) != 0) {
      ok = 0u;
      printf ("  info  format %u, %ux%u, engine %u: %u bands differ from the whole frame\n",
              Plan->OutFormat, Plan->OutWidth, Plan->OutHeight, Engine, n);
    }
  }
  return ok;
}

// 分带并行转换（hrx_conv.h 的 HrxConvBandRange、hrx_calc.h 的 HrxConvBandCount 与
// HrxCpuFastCount；frame-dma/design.md 的"性能"一节）。条带期望值由脚本按规则算出：起点
// floor(H × i ÷ n) 向下取偶数，末条终点 H，其余终点 floor(H × (i + 1) ÷ n) 向下取偶数。
// 逐字节一致的真实输入是开发板实测的 1080p 读数（BoardRawDiag）解码出的信号描述（BGR24、
// BT.709、全范围，与 conv 组同一份），处理器等级取本板 MADT（A55 = 0 x4、A76 = 1 x4，
// 开发板实测亲和性 0xF0）。
static void
TestConvBands (void)
{
  static const struct {
    uint32_t H, N;
    uint32_t S[4], E[4];
  } table[] = {
    { 1080u, 2u, { 0u, 540u }, { 540u, 1080u } },
    { 1080u, 3u, { 0u, 360u, 720u }, { 360u, 720u, 1080u } },
    { 1080u, 4u, { 0u, 270u, 540u, 810u }, { 270u, 540u, 810u, 1080u } },
    {  720u, 2u, { 0u, 360u }, { 360u, 720u } },
    {  720u, 4u, { 0u, 180u, 360u, 540u }, { 180u, 360u, 540u, 720u } },
    { 1082u, 4u, { 0u, 270u, 540u, 810u }, { 270u, 540u, 810u, 1082u } },
    {    2u, 4u, { 0u, 0u, 0u, 0u }, { 0u, 0u, 0u, 2u } },
    {    4u, 4u, { 0u, 0u, 2u, 2u }, { 0u, 2u, 2u, 4u } },
  };
  static const uint32_t switches[] = { 0u, 1u, 2u, 3u, 4u, 5u, 0xFFFFFFFFu };
  static const uint32_t cores[] = { 0u, 1u, 2u, 4u };
  static const uint8_t rk3588[HRX_CPU_TABLE_MAX] = { 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u };
  static const uint8_t uniform[HRX_CPU_TABLE_MAX] = { 0u };
  static uint8_t  BandSrc[6225920u];
  static uint8_t  BandRef[8400000u];
  static uint8_t  BandOut[8400000u];
  static uint32_t BandMap[8192u];
  HRX_SIGNAL       boardSig;
  HRX_FRAME_LAYOUT lay;
  HRX_CONV_PLAN    plan;
  HRX_CPU_PICK     pick;
  uint32_t         c, i, h, n, s, e, x, y;
  uint32_t         ok;
  uint32_t         rng = 0x9E3779B9u;

  Section ("conv bands");

  // 1) 条带切分：期望值表 8 组逐条核对。
  for (c = 0u; c < (uint32_t)(sizeof (table) / sizeof (table[0])); c++) {
    ok = 1u;
    for (i = 0u; i < table[c].N; i++) {
      if (HrxConvBandRange (table[c].H, table[c].N, i, &s, &e) != HRX_CONV_BAND_OK ||
          s != table[c].S[i] || e != table[c].E[i]) {
        ok = 0u;
      }
    }
    Check (ok == 1u, "band range H %u, n %u: [%u,%u) [%u,%u) [%u,%u) [%u,%u) (first n bands)",
           table[c].H, table[c].N, table[c].S[0], table[c].E[0], table[c].S[1], table[c].E[1],
           table[c].S[2], table[c].E[2], table[c].S[3], table[c].E[3]);
  }
  s = 7u;
  e = 7u;
  Check (HrxConvBandRange (1080u, 0u, 0u, &s, &e) == HRX_CONV_BAND_INVALID && s == 0u && e == 0u,
         "band range with Bands 0 -> invalid, outputs 0");
  s = 7u;
  e = 7u;
  Check (HrxConvBandRange (1080u, 2u, 2u, &s, &e) == HRX_CONV_BAND_INVALID && s == 0u && e == 0u,
         "band range with Index 2 >= Bands 2 -> invalid, outputs 0");
  s = 7u;
  e = 7u;
  Check (HrxConvBandRange (1080u, 4u, 9u, &s, &e) == HRX_CONV_BAND_INVALID && s == 0u && e == 0u,
         "band range with Index 9 >= Bands 4 -> invalid, outputs 0");

  // 每个偶数 H（2..2160）与 n = 1..4：首尾相接、覆盖 [0, H)、非末条的起止都是偶数。
  ok = 1u;
  for (h = 2u; h <= 2160u; h += 2u) {
    for (n = 1u; n <= 4u; n++) {
      uint32_t prevEnd = 0u;

      for (i = 0u; i < n; i++) {
        if (HrxConvBandRange (h, n, i, &s, &e) != HRX_CONV_BAND_OK || s != prevEnd || e < s) {
          ok = 0u;
        }
        if (i + 1u < n && ((s & 1u) != 0u || (e & 1u) != 0u)) {
          ok = 0u;
        }
        prevEnd = e;
      }
      if (prevEnd != h) {
        ok = 0u;
      }
    }
  }
  Check (ok == 1u, "every even H 2..2160 x n 1..4: bands are contiguous, cover [0,H), non-last bounds even");

  // 每个奇数 H（1..2161）与 n = 1..4：同上，并核对末条起点为偶数、终点为 H（奇数行只落在末条，
  // NV12 的最后一个色度行只由末条写）。
  ok = 1u;
  for (h = 1u; h <= 2161u; h += 2u) {
    for (n = 1u; n <= 4u; n++) {
      uint32_t prevEnd = 0u;

      for (i = 0u; i < n; i++) {
        if (HrxConvBandRange (h, n, i, &s, &e) != HRX_CONV_BAND_OK || s != prevEnd || e < s ||
            (s & 1u) != 0u) {
          ok = 0u;
        }
        if (i + 1u < n && (e & 1u) != 0u) {
          ok = 0u;
        }
        if (i + 1u == n && e != h) {
          ok = 0u;
        }
        prevEnd = e;
      }
    }
  }
  Check (ok == 1u,
         "every odd H 1..2161 x n 1..4: bands contiguous, all starts and non-last ends even, last band ends at H");
  ok = 1u;
  for (i = 0u; i < 3u; i++) {
    (void)HrxConvBandRange (1081u, 3u, i, &s, &e);
    if (s != ((i == 0u) ? 0u : (i == 1u) ? 360u : 720u) || e != ((i == 0u) ? 360u : (i == 1u) ? 720u : 1081u)) {
      ok = 0u;
    }
  }
  Check (ok == 1u, "band range H 1081, n 3: [0,360) [360,720) [720,1081)");

  // 2) 条带数选择：开关 x 大核个数的全部组合。
  ok = 1u;
  for (c = 0u; c < (uint32_t)(sizeof (switches) / sizeof (switches[0])); c++) {
    for (i = 0u; i < (uint32_t)(sizeof (cores) / sizeof (cores[0])); i++) {
      uint32_t invalid = 7u;
      uint32_t got = HrxConvBandCount (switches[c], cores[i], &invalid);
      uint32_t wantInvalid = (switches[c] < 1u || switches[c] > 4u) ? 1u : 0u;
      uint32_t eff = (wantInvalid != 0u) ? 2u : switches[c];
      uint32_t cap = (cores[i] == 0u) ? 1u : cores[i];
      uint32_t want = (eff < cap) ? eff : cap;

      if (got != want || invalid != wantInvalid || got < 1u) {
        ok = 0u;
        printf ("  info  ConvBands %u, fast cores %u -> %u (invalid %u), want %u (invalid %u)\n",
                switches[c], cores[i], got, invalid, want, wantInvalid);
      }
    }
  }
  Check (ok == 1u,
         "band count: switches 0,1,2,3,4,5,0xFFFFFFFF x fast cores 0,1,2,4 -> min(valid switch, cores), at least 1;"
         " 0, 5, 0xFFFFFFFF flagged invalid and counted as 2");
  {
    uint32_t invalid = 7u;

    Check (HrxConvBandCount (0u, 4u, &invalid) == 2u && invalid == 1u &&
           HrxConvBandCount (4u, 4u, &invalid) == 4u && invalid == 0u &&
           HrxConvBandCount (4u, 0u, &invalid) == 1u && invalid == 0u,
           "band count spot checks: (0, 4) -> 2 invalid; (4, 4) -> 4; (4, 0) -> 1");
  }
  HrxCpuPickFastest (rk3588, 0xFFull, &pick);
  Check (pick.FastMask == 0xF0ull && HrxCpuFastCount (&pick) == 4u,
         "RK3588 MADT classes (board affinity 0xF0) -> 4 processors in the fastest class");
  HrxCpuPickFastest (uniform, 0xFFull, &pick);
  Check (HrxCpuFastCount (&pick) == 8u, "8 processors of one class -> all 8 are the fastest class");
  HrxCpuPickFastest (rk3588, 0ull, &pick);
  Check (HrxCpuFastCount (&pick) == 0u && HrxConvBandCount (2u, HrxCpuFastCount (&pick), &n) == 1u,
         "no processor reading -> 0 fast processors -> 1 band");

  // 3) 逐字节一致：整帧转换一次，再按 n = 2、3、4 逐条带转换到另一块缓冲（顺序执行），两块缓冲
  //    逐字节相同（含行距填充区保持 0x5A）。标量入口与驱动在 ARM64 上走的 NEON 入口各核对一遍。
  HrxSignalDecode (&BoardRawDiag, &boardSig);
  HrxFrameLayoutCompute (&boardSig, &lay);
  for (y = 0u; y < 1080u; y++) {
    uint8_t *row = BandSrc + (size_t)y * lay.YStride;

    for (x = 0u; x < lay.YStride; x++) {
      row[x] = (uint8_t)(NextXorShift32 (&rng) & 0xFFu);
    }
  }
  for (c = 0u; c < 4u; c++) {
    // 计划 0～2：开发板实测 1080p BGR24 到 NV12、YUY2、RGB32（自下而上）；计划 3：720p BGR24
    // 缩放到 1080p NV12。输出行距比最小行距多 64 字节，核对填充区不被改写。
    uint32_t fmt = (c == 3u) ? HRX_CONV_OUT_NV12 : c;
    uint32_t minStride = (fmt == HRX_CONV_OUT_NV12) ? 1920u : (fmt == HRX_CONV_OUT_YUY2) ? 3840u : 7680u;
    uint32_t stride = minStride + 64u;
    uint32_t rows = (fmt == HRX_CONV_OUT_NV12) ? 1620u : 1080u;
    size_t   total = (size_t)stride * rows + 64u;
    uint32_t engine;

    if (c < 3u) {
      Check (HrxConvPlanInit (&plan, &boardSig, &lay, fmt, 1920u, 1080u, stride,
                              (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, BandMap, sizeof (BandMap)) == HRX_CONV_OK,
             "plan for board 1080p BGR24 -> format %u stride %u", fmt, stride);
    } else {
      BuildDirectBgrPlan (&plan, 1280u, 720u, 3840u, fmt, 1920u, 1080u, stride,
                          HRX_CHROMA_BT709, HRX_RANGE_FULL, 0u, BandMap);
    }
    for (engine = 0u; engine < 2u; engine++) {
      ok = 1u;
      memset (BandRef, 0x5Au, total);
      if (engine == 0u) {
        HrxConvFrame (&plan, BandSrc, BandSrc, BandRef);
      } else {
        HrxConvFrameNeon (&plan, BandSrc, BandSrc, BandRef);
      }
      for (n = 2u; n <= 4u; n++) {
        memset (BandOut, 0x5Au, total);
        for (i = 0u; i < n; i++) {
          (void)HrxConvBandRange (plan.OutHeight, n, i, &s, &e);
          if (s >= e) {
            continue;
          }
          if (engine == 0u) {
            HrxConvRows (&plan, BandSrc, BandSrc, BandOut, s, e);
          } else {
            HrxConvRowsNeon (&plan, BandSrc, BandSrc, BandOut, s, e);
          }
        }
        if (memcmp (BandRef, BandOut, total) != 0) {
          ok = 0u;
          printf ("  info  plan %u engine %u: %u bands differ from the whole frame\n", c, engine, n);
        }
      }
      Check (ok == 1u,
             "%s %s: bands n = 2, 3, 4 byte-identical to the whole-frame conversion (%u bytes incl. stride padding)",
             (c == 0u) ? "board 1080p -> NV12" : (c == 1u) ? "board 1080p -> YUY2"
             : (c == 2u) ? "board 1080p -> RGB32 bottom-up" : "720p -> 1080p NV12 scaled",
             (engine == 0u) ? "HrxConvRows" : "HrxConvRowsNeon", (uint32_t)total);
    }
  }

  // 4) 输出高不能被条带数整除（1082、726，n = 3、4）与输出高为奇数（1081、725，n = 2、3、4）：
  //    开发板实测 1080p BGR24 源纵向缩放到这些高度，条带转换逐字节等于整帧转换。HrxConvPlanInit
  //    拒绝奇数输出高，驱动不会建出奇数高的计划；奇数高的计划由 BuildDirectBgrPlan 直接构造，
  //    核对 HrxConvBandRange 与 HrxConvRows 在奇数高上的约定本身（末条独占奇数行）。
  {
    static const uint32_t heights[] = { 1082u, 726u, 1081u, 725u };
    static const uint32_t fmts[] = { HRX_CONV_OUT_NV12, HRX_CONV_OUT_RGB32, HRX_CONV_OUT_YUY2 };
    uint32_t hi, fi, engine;

    for (hi = 0u; hi < 4u; hi++) {
      uint32_t oh = heights[hi];
      uint32_t odd = oh & 1u;

      for (fi = 0u; fi < 3u; fi++) {
        uint32_t fmt = fmts[fi];
        uint32_t stride = ((fmt == HRX_CONV_OUT_NV12) ? 1920u : (fmt == HRX_CONV_OUT_YUY2) ? 3840u : 7680u) + 64u;
        uint32_t rows = (fmt == HRX_CONV_OUT_NV12) ? (oh + (oh + 1u) / 2u) : oh;
        size_t   total = (size_t)stride * rows + 64u;

        // 偶数高只核对 NV12 与 RGB32（自下而上）；奇数高三种格式都核对。
        if (odd == 0u && fmt == HRX_CONV_OUT_YUY2) {
          continue;
        }
        BuildDirectBgrPlan (&plan, 1920u, 1080u, lay.YStride, fmt, 1920u, oh, stride,
                            HRX_CHROMA_BT709, HRX_RANGE_FULL, (fmt == HRX_CONV_OUT_RGB32) ? 1u : 0u, BandMap);
        for (engine = 0u; engine < 2u; engine++) {
          ok = ConvBandsMatchWhole (&plan, BandSrc, total, (odd != 0u) ? 2u : 3u, 4u, engine, BandRef, BandOut);
          Check (ok == 1u,
                 "board 1080p -> %s 1920x%u (%s height) %s: bands n = %s byte-identical to the whole frame",
                 (fmt == HRX_CONV_OUT_NV12) ? "NV12" : (fmt == HRX_CONV_OUT_YUY2) ? "YUY2" : "RGB32 bottom-up",
                 oh, (odd != 0u) ? "odd" : "even, bands of unequal size",
                 (engine == 0u) ? "HrxConvRows" : "HrxConvRowsNeon", (odd != 0u) ? "2, 3, 4" : "3, 4");
        }
      }
    }
  }

  // 5) NV12 奇数高的末行：最后一个色度行只有一行亮度，色度取该行样本自身（纵向复用末行样本）。
  //    对照：高 H + 1 的计划，第 H 行映射到与第 H - 1 行相同的源行；两者的亮度前 H 行与全部色度行
  //    应逐字节相同（色度平面的起点分别在 H 行与 H + 1 行之后）。
  {
    static uint32_t BandMap2[8192u];
    static const uint32_t oddH[] = { 1081u, 725u };
    HRX_CONV_PLAN plan2;
    uint32_t hi, engine;

    for (hi = 0u; hi < 2u; hi++) {
      uint32_t oh = oddH[hi];
      uint32_t stride = 1920u + 64u;
      uint32_t uvRows = (oh + 1u) / 2u;
      size_t   total = (size_t)stride * (oh + 1u + uvRows) + 64u;

      BuildDirectBgrPlan (&plan, 1920u, 1080u, lay.YStride, HRX_CONV_OUT_NV12, 1920u, oh, stride,
                          HRX_CHROMA_BT709, HRX_RANGE_FULL, 0u, BandMap);
      BuildDirectBgrPlan (&plan2, 1920u, 1080u, lay.YStride, HRX_CONV_OUT_NV12, 1920u, oh + 1u, stride,
                          HRX_CHROMA_BT709, HRX_RANGE_FULL, 0u, BandMap2);
      // BuildDirectBgrPlan 把纵向映射放在 MapBuf + OutW 处。
      for (y = 0u; y < oh; y++) {
        BandMap2[1920u + y] = BandMap[1920u + y];
      }
      BandMap2[1920u + oh] = BandMap[1920u + oh - 1u];
      for (engine = 0u; engine < 2u; engine++) {
        memset (BandRef, 0x5Au, total);
        memset (BandOut, 0x5Au, total);
        if (engine == 0u) {
          HrxConvFrame (&plan, BandSrc, BandSrc, BandRef);
          HrxConvFrame (&plan2, BandSrc, BandSrc, BandOut);
        } else {
          HrxConvFrameNeon (&plan, BandSrc, BandSrc, BandRef);
          HrxConvFrameNeon (&plan2, BandSrc, BandSrc, BandOut);
        }
        Check (memcmp (BandRef, BandOut, (size_t)stride * oh) == 0 &&
               memcmp (BandRef + (size_t)stride * oh, BandOut + (size_t)stride * (oh + 1u),
                       (size_t)stride * uvRows) == 0,
               "NV12 1920x%u %s: last chroma row reuses the last luma row's samples (equals height %u with"
               " row %u mapped like row %u)", oh, (engine == 0u) ? "HrxConvFrame" : "HrxConvFrameNeon",
               oh + 1u, oh, oh - 1u);
      }
    }
  }
}

// 格式转换工作线程池的派发与停止判定（hrx_calc.h 的 HrxConvDispatchBands、HrxConvStopRequestSince、
// HrxConvStopAfterDrain，配合 HrxPollStep）。时刻是模拟时钟（毫秒），时限 HRX_PIN_KICK_WAIT_MS。
// 重点是"第一次停止等不到派发权、之后再停止"：第二次停止置退出事件时，等线程退出的时限必须从
// 置位时刻起算，不能沿用第一次停止请求的时刻（否则一开始就已超时，线程与设备上下文被白白保留）。
// 条带数取开发板实测的缺省 2 条带（1 个工作线程）与开关 4（3 个工作线程）。
static void
TestConvPoolStop (void)
{
  uint32_t since, poll, setExit = 7u, exitSince = 7u, t, exitAt;

  Section ("conv pool stop");

  // 派发：没有工作线程、没取到派发权、池不可派发、条带数 1 时都整帧单线程；条带数不超过线程数 + 1。
  Check (HrxConvDispatchBands (0u, 1u, 1u, 2u) == 1u && HrxConvDispatchBands (3u, 0u, 1u, 4u) == 1u &&
         HrxConvDispatchBands (3u, 1u, 0u, 4u) == 1u && HrxConvDispatchBands (3u, 1u, 1u, 1u) == 1u,
         "dispatch: no worker, dispatch flag not acquired, pool not ready or 1 band -> whole frame on the kick thread");
  Check (HrxConvDispatchBands (1u, 1u, 1u, 2u) == 2u && HrxConvDispatchBands (3u, 1u, 1u, 4u) == 4u &&
         HrxConvDispatchBands (1u, 1u, 1u, 4u) == 2u,
         "dispatch: board default 1 worker / 2 bands -> 2; 3 workers / 4 bands -> 4; 1 worker / 4 bands -> 2");

  // 停止请求的时刻：第一次停止（清掉 ConvPoolReady）或从未记过时取当前时刻，否则沿用。
  Check (HrxConvStopRequestSince (1u, 0u, 500u) == 500u && HrxConvStopRequestSince (1u, 400u, 500u) == 500u &&
         HrxConvStopRequestSince (0u, 0u, 700u) == 700u && HrxConvStopRequestSince (0u, 1000u, 9000u) == 1000u,
         "stop request time: first stop or unset -> now; a later stop keeps the first request time");

  // 正常停止：派发权立即回收，退出事件本次才置，等线程退出从置位时刻（503 ms）起算。
  Check (HrxConvStopAfterDrain (HRX_POLL_DONE, 0u, 500u, 503u, &setExit, &exitSince) == HRX_CONV_STOP_EXIT &&
         setExit == 1u && exitSince == 503u,
         "normal stop: dispatch drained -> set the exit event now, exit wait counted from 503 ms");

  // 第一次停止（1000 ms）：一帧卡在派发中，派发权一直未回收，在 3000 ms 超时；不置退出事件。
  since = HrxConvStopRequestSince (1u, 0u, 1000u);
  for (t = since;; t++) {
    poll = HrxPollStep (0u, t, since, HRX_PIN_KICK_WAIT_MS);
    if (poll != HRX_POLL_AGAIN) {
      break;
    }
  }
  Check (poll == HRX_POLL_TIMEOUT && t == 3000u &&
         HrxConvStopAfterDrain (poll, 0u, since, t, &setExit, &exitSince) == HRX_CONV_STOP_KEEP &&
         setExit == 0u && exitSince == 1000u,
         "first stop at 1000 ms: dispatch still held at 3000 ms -> keep, exit event not set");

  // 那一帧在 4000 ms 做完、放开派发权；第二次停止在 10000 ms：请求时刻仍是 1000 ms，派发权已回收，
  // 本次置退出事件，等线程退出从 10000 ms 起算。工作线程在置位后 5 ms 退出，判定为退出完成。
  since = HrxConvStopRequestSince (0u, since, 10000u);
  poll = HrxPollStep (1u, 10000u, since, HRX_PIN_KICK_WAIT_MS);
  Check (since == 1000u && poll == HRX_POLL_DONE &&
         HrxConvStopAfterDrain (poll, 0u, since, 10000u, &setExit, &exitSince) == HRX_CONV_STOP_EXIT &&
         setExit == 1u && exitSince == 10000u,
         "second stop at 10000 ms: dispatch drained -> set the exit event, exit wait counted from 10000 ms");
  exitAt = 0u;
  for (t = exitSince;; t++) {
    poll = HrxPollStep ((t >= exitSince + 5u) ? 1u : 0u, t, exitSince, HRX_PIN_KICK_WAIT_MS);
    if (poll != HRX_POLL_AGAIN) {
      exitAt = t;
      break;
    }
  }
  Check (poll == HRX_POLL_DONE && exitAt == 10005u && HrxAsyncMayRelease (poll) == 1u,
         "second stop: worker exits 5 ms after the exit event -> DONE, thread reference released");
  Check (HrxPollStep (0u, 10000u, 1000u, HRX_PIN_KICK_WAIT_MS) == HRX_POLL_TIMEOUT,
         "counting the exit wait from the first request (1000 ms) would time out at once at 10000 ms");

  // 退出事件已置（上一次停止置过而线程未在时限内退出，或建池失败的分支置过）：不再置，沿用置位时刻。
  Check (HrxConvStopAfterDrain (HRX_POLL_DONE, 1u, 10000u, 15000u, &setExit, &exitSince) == HRX_CONV_STOP_EXIT &&
         setExit == 0u && exitSince == 10000u,
         "exit event already set at 10000 ms -> not set again, exit wait keeps 10000 ms");
  Check (HrxConvStopAfterDrain (HRX_POLL_TIMEOUT, 1u, 10000u, 15000u, &setExit, &exitSince) == HRX_CONV_STOP_KEEP &&
         setExit == 0u && exitSince == 10000u,
         "dispatch not drained -> keep regardless of the exit event");
}

static void
TestPinKickDrain (void)
{
  HRX_PIN_KICK_STATE ks;
  uint64_t           counter = 0ull, s1, s2, wrapCounter = ~0ull, active = 0ull;
  uint32_t           elapsed = 0u, steps = 0u;

  Section ("pin kick drain");
  s1 = HrxPinNextSerial (&counter);
  s2 = HrxPinNextSerial (&counter);
  Check (s1 == 1ull && s2 == 2ull && HrxPinNextSerial (&wrapCounter) == 1ull,
         "pin serial increments monotonically from 1 and skips 0 across 64-bit wraparound");

  HrxPinKickStateInit (&ks);
  Check (ks.RunningSerial == 0ull && ks.ActiveSerial == 0ull &&
         HrxPinKickAcquire (&ks, &active) == 0u && active == 0ull,
         "idle kick state refuses acquire when no pin is registered");

  // Pin 1 进入 ACQUIRE 登记；唤醒线程取走占用；STOP 在持 Processing Mutex 期间只解除登记、不阻塞。
  HrxPinKickRegister (&ks, s1);
  Check (HrxPinKickAcquire (&ks, &active) == 1u && active == s1 &&
         HrxPinKickIsActiveFor (&ks, s1) == 1u &&
         HrxPinKickAcquire (&ks, &active) == 0u,
         "registered pin 1 acquired once by kick thread; re-entrant acquire refused while active");

  HrxPinKickUnregister (&ks, s1);
  Check (ks.RunningSerial == 0ull && HrxPinKickIsActiveFor (&ks, s1) == 1u,
         "STOP unregisters RunningSerial immediately without blocking while kick thread is active");

  // Pin 1 进入 Close（仅持 Filter Control Mutex），而 Pin 2 同时请求登记时：Pin 1 的排空精确跟踪 s1，
  // 唤醒线程在 12 ms 返回释放 s1 后，Close 的 HrxPollStep 立即判定 DONE。
  HrxPinKickRegister (&ks, s2);
  for (elapsed = 0u, steps = 0u;; elapsed += 1u, steps++) {
    uint32_t busy, poll;

    if (elapsed == 12u) {
      Check (HrxPinKickRelease (&ks, s1) == 1u, "kick thread releases pin 1 serial at 12 ms");
    }
    busy = HrxPinKickIsActiveFor (&ks, s1);
    poll = HrxPollStep ((busy == 0u) ? 1u : 0u, 1000u + elapsed, 1000u, HRX_PIN_KICK_DRAIN_WAIT_MS);
    if (poll != HRX_POLL_AGAIN) {
      Check (poll == HRX_POLL_DONE && elapsed == 12u && ks.RunningSerial == s2,
             "Close drains pin 1 in 12 ms via HrxPollStep without disturbing pin 2 registration");
      break;
    }
  }

  // 唤醒线程随后可以继续取走 Pin 2；若内核调用卡住不归还，Close 与设备停止都在 2000 ms 有界超时。
  Check (HrxPinKickAcquire (&ks, &active) == 1u && active == s2,
         "kick thread acquires pin 2 after pin 1 drain completes");
  Check (PollRun (500u, 1u, HRX_PIN_KICK_DRAIN_WAIT_MS, 0xFFFFFFFFu, &elapsed) == HRX_POLL_TIMEOUT &&
         elapsed == HRX_PIN_KICK_DRAIN_WAIT_MS && HRX_PIN_KICK_WAIT_MS == 2000u,
         "stuck kick dispatch times out cleanly at 2000 ms in both pin Close and device Stop");
  Check (HrxPinKickRelease (&ks, s2) == 1u && HrxPinKickIsActiveFor (&ks, s2) == 0u,
         "releasing pin 2 clears ActiveSerial back to idle");
}

// =====================================================================================================================
// 音频的纯函数（HRX-CAP-AUD-SRC）：采样率、AUPLL 频率、时钟计划与微调
// =====================================================================================================================
// ACR 包体寄存器的构造：CTS 放进 PB3_0 的第 1～3 字节、N 放进 PB7_4 的第 0～2 字节，高位字节在前。
static uint32_t
AcrPb3_0 (uint32_t Cts)
{
  return (((Cts >> 16) & 0x0Fu) << 8) | (((Cts >> 8) & 0xFFu) << 16) | ((Cts & 0xFFu) << 24);
}

static uint32_t
AcrPb7_4 (uint32_t N)
{
  return ((N >> 16) & 0x0Fu) | (((N >> 8) & 0xFFu) << 8) | ((N & 0xFFu) << 16);
}

static void
TestAudioFs (void)
{
  uint32_t raw;

  Section("audio fs");
  // 包体字节的拼法：开发板上读到的两组寄存器值（CTS 148500 与 165000、N 4096 与 6272）。
  Check(HrxAcrCts(0x14440200u) == 148500u && HrxAcrCts(0x88840200u) == 165000u &&
        HrxAcrN(0x00001000u) == 4096u && HrxAcrN(0x00801800u) == 6272u,
        "ACR fields: CTS from bytes 1-3 of PB3_0, N from bytes 0-2 of PB7_4, high byte first");
  Check(AcrPb3_0(148500u) == 0x14440200u && AcrPb7_4(6272u) == 0x00801800u,
        "test builders reproduce the board register values");
  // TMDS 时钟用开发板实测的 CMU_TMDSQPCLK_FREQ 读数（audio/platform.md"接收控制器的音频"）：
  // 37126（0x9106，148 504 000 Hz）与 18562（74 248 000 Hz）。原始采样率四舍五入到整 Hz。
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x14440200u, 0x00001000u, &raw) == 32000u && raw == 32001u,
        "N=4096 CTS=148500 at TMDS 148504000 Hz -> raw 32001 (32000.86), accepted 32000");
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x88840200u, 0x00801800u, &raw) == 44100u && raw == 44101u,
        "N=6272 CTS=165000 at TMDS 148504000 Hz -> raw 44101, accepted 44100");
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x14440200u, 0x00001800u, &raw) == 48000u && raw == 48001u,
        "N=6144 CTS=148500 at TMDS 148504000 Hz -> raw 48001, accepted 48000");
  raw = 0u;
  Check(HrxAudioFsFromAcr(18562u, 0x44420100u, 0x00801800u, &raw) == 44100u && raw == 44099u,
        "N=6272 CTS=82500 at TMDS 74248000 Hz -> raw 44099 (44098.81), accepted 44100");
  raw = 0xFFFFFFFFu;
  Check(HrxAudioFsFromAcr(37126u, 0x00000000u, 0x00801800u, &raw) == 0u && raw == 0u,
        "CTS = 0 -> 0 (invalid), raw 0");
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x14440200u, 0x00006000u, &raw) == 0u && raw == 192005u,
        "N=24576 CTS=148500 -> raw 192005, out of the accepted rates -> 0");
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x77D20000u, 0x00001000u, &raw) == 0u && raw == 88200u,
        "raw 88200 (over the declared rates) -> 0");
  // 1% 容差的边界：TMDS 读数 1（4 kHz）、CTS 125，原始采样率 = N ÷ 4，正好落在整 Hz 上。
  raw = 0u;
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(48480u * 4u), &raw) == 48000u && raw == 48480u,
        "raw 48480 (+1.0%% of 48000) -> accepted 48000");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(48481u * 4u), &raw) == 0u && raw == 48481u,
        "raw 48481 (just over +1%%) -> 0");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(47520u * 4u), &raw) == 48000u && raw == 47520u,
        "raw 47520 (-1.0%% of 48000) -> accepted 48000");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(47519u * 4u), &raw) == 0u && raw == 47519u,
        "raw 47519 (just over -1%%) -> 0");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(32320u * 4u), &raw) == 32000u && raw == 32320u,
        "raw 32320 (+1.0%% of 32000) -> accepted 32000");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(32321u * 4u), &raw) == 0u && raw == 32321u,
        "raw 32321 (just over +1%%) -> 0");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(46000u * 4u), &raw) == 0u && raw == 46000u,
        "raw 46000 (between 44.1 and 48 khz, 4.2%% from 48000) -> 0");
}

static void
TestAudioPll (void)
{
  Section("audio pll");
  // AUPLL_CON0～CON2 的取值来自开发板实测（audio/platform.md"接收控制器的音频"）；
  // 负小数、s 与 p 的分支按寄存器位构造。
  Check(HrxPllRateRk3588(0x00000106u, 0x00000082u, 0x000024DDu, 24000000ull) == 786431991ull,
        "AUPLL m=262 p=2 s=2 k=9437 -> 786431991 Hz (786432000 table row)");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000082u, 0xFFFF24DDu, 24000000ull) == 786431991ull,
        "board reading Con2 = 0xFFFF24DD masks to k = 9437 -> 786431991 Hz");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000082u, 0x0000DB23u, 24000000ull) == 785568008ull,
        "k = 0xDB23 (bit15 set, negative fraction) -> 785568008 Hz");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000002u, 0x000024DDu, 24000000ull) == 3145727966ull,
        "s = 0 keeps the pre-shift rate -> 3145727966 Hz");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000000u, 0x000024DDu, 24000000ull) == 24000000ull,
        "p = 0 -> parent rate (mainline recalc behavior)");
  // TRM 的硬件范围（64 <= m <= 1023、0 <= s <= 6）之外的读数算不出频率，返回 0；
  // m = 0 加负小数的读数不得回绕成很大的频率（期望值由脚本按同一算式算出）。
  Check(HrxPllRateRk3588(0x00000040u, 0x00000082u, 0x00000000u, 24000000ull) == 192000000ull,
        "m = 64 (lowest in range) p=2 s=2 k=0 -> 192000000 Hz");
  Check(HrxPllRateRk3588(0x0000003Fu, 0x00000082u, 0x00000000u, 24000000ull) == 0ull,
        "m = 63 (below 64) -> 0");
  Check(HrxPllRateRk3588(0x00000000u, 0x00000082u, 0x0000DB23u, 24000000ull) == 0ull,
        "m = 0 with a negative fraction -> 0, no unsigned wrap");
  Check(HrxPllRateRk3588(0x00000106u, 0x000001C2u, 0x000024DDu, 24000000ull) == 0ull,
        "s = 7 (above 6) -> 0");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000182u, 0x000024DDu, 24000000ull) == 49151999ull,
        "s = 6 (highest in range) -> 49151999 Hz");
}

static void
TestAudioPlan (void)
{
  // 源频率由开发板实测的 AUPLL 寄存器读数计算（真实输入，audio/platform.md）。
  const uint64_t aupll = HrxPllRateRk3588(0x00000106u, 0x00000082u, 0xFFFF24DDu, 24000000ull);
  HRX_AUD_CLK_PLAN p;
  uint32_t m;
  uint32_t n;

  Section("audio plan");
  Check(aupll == 786431991ull, "plan source is the board AUPLL reading 786431991 Hz");
  // 三种采样率与 ±450 ppm 的分子分母、CLKSEL_CON(139) 写值与实际频率（audio/design.md 的表）。
  HrxAudClkPlan(aupll, 6144000ull, &p);
  Check(p.Clksel138Write == 0x01FF0100u && p.Clksel140Write == 0x00010001u &&
        p.Clkgate61Write == 0x70000000u,
        "fixed writes: 138 = 0x01FF0100 (wen 0x01FF, mux AUPLL, div /1), 140 = 0x00010001 (wen 0x0001, frac), gate61 = 0x70000000 (wen 0x7000, ungate)");
  Check(p.Clksel139Write == 0x00010080u && p.ActualHz == 6143999ull,
        "48000 ppm 0: 1/128 -> 139 = 0x00010080, actual 6143999 Hz");
  HrxAudClkPlan(aupll, 6146765ull, &p);
  Check(p.Clksel139Write == 0x014AA4EDu && p.ActualHz == 6146764ull,
        "48000 ppm +450: 330/42221 -> 139 = 0x014AA4ED, actual 6146764 Hz");
  HrxAudClkPlan(aupll, 6141235ull, &p);
  Check(p.Clksel139Write == 0x01279391u && p.ActualHz == 6141235ull,
        "48000 ppm -450: 295/37777 -> 139 = 0x01279391, actual 6141235 Hz");
  HrxAudClkPlan(aupll, 5644800ull, &p);
  Check(p.Clksel139Write == 0x00935000u && p.ActualHz == 5644799ull,
        "44100 ppm 0: 147/20480 -> 139 = 0x00935000, actual 5644799 Hz");
  HrxAudClkPlan(aupll, 5647340ull, &p);
  Check(p.Clksel139Write == 0x0162C091u && p.ActualHz == 5647340ull,
        "44100 ppm +450: 354/49297 -> 139 = 0x0162C091, actual 5647340 Hz");
  HrxAudClkPlan(aupll, 5642260ull, &p);
  Check(p.Clksel139Write == 0x013FADAFu && p.ActualHz == 5642259ull,
        "44100 ppm -450: 319/44463 -> 139 = 0x013FADAF, actual 5642259 Hz");
  HrxAudClkPlan(aupll, 4096000ull, &p);
  Check(p.Clksel139Write == 0x000100C0u && p.ActualHz == 4095999ull,
        "32000 ppm 0: 1/192 -> 139 = 0x000100C0, actual 4095999 Hz");
  HrxAudClkPlan(aupll, 4097843ull, &p);
  Check(p.Clksel139Write == 0x00DCA4EDu && p.ActualHz == 4097843ull,
        "32000 ppm +450: 220/42221 -> 139 = 0x00DCA4ED, actual 4097843 Hz");
  HrxAudClkPlan(aupll, 4094157ull, &p);
  Check(p.Clksel139Write == 0x00513CC7u && p.ActualHz == 4094157ull,
        "32000 ppm -450: 81/15559 -> 139 = 0x00513CC7, actual 4094157 Hz");
  // 目标频率的取整式：标称 + round(标称 × |ppm| ÷ 10^6)（带符号）。
  Check(HrxAudTargetHz(6144000ull, 450) == 6146765ull && HrxAudTargetHz(6144000ull, -450) == 6141235ull,
        "target 48000: +450 -> 6146765, -450 -> 6141235");
  Check(HrxAudTargetHz(5644800ull, 450) == 5647340ull && HrxAudTargetHz(5644800ull, -450) == 5642260ull,
        "target 44100: +450 -> 5647340, -450 -> 5642260");
  Check(HrxAudTargetHz(4096000ull, 450) == 4097843ull && HrxAudTargetHz(4096000ull, -450) == 4094157ull,
        "target 32000: +450 -> 4097843, -450 -> 4094157");
  Check(HrxAudTargetHz(6144000ull, 0) == 6144000ull, "ppm 0 keeps the nominal rate");
  // 放大规则：分子小于 4 且分母为奇数时放大；分母为偶数与分子为 0 时不放大。
  m = 1u;
  n = 3u;
  HrxAudFracEnlarge(&m, &n);
  Check(m == 4u && n == 12u, "enlarge 1/3 (odd denominator) -> 4/12");
  m = 1u;
  n = 128u;
  HrxAudFracEnlarge(&m, &n);
  Check(m == 1u && n == 128u, "keep 1/128 (even denominator)");
  m = 0u;
  n = 5u;
  HrxAudFracEnlarge(&m, &n);
  Check(m == 0u && n == 5u, "keep 0/5 (zero numerator)");
  // AUPLL ÷ 3 的目标（设想输入）：逼近得 1/3，放大为 4/12，实际频率恰为目标。
  HrxAudClkPlan(aupll, 262143997ull, &p);
  Check(p.Clksel139Write == 0x0004000Cu && p.ActualHz == 262143997ull,
        "target 262143997 (AUPLL/3): 1/3 enlarged to 4/12 -> 139 = 0x0004000C, actual 262143997 Hz");
  // 输入为 0 时输出全 0（调用方不得写入）。
  HrxAudClkPlan(0ull, 6144000ull, &p);
  Check(p.Clksel138Write == 0u && p.Clksel139Write == 0u && p.Clksel140Write == 0u &&
        p.Clkgate61Write == 0u && p.ActualHz == 0ull,
        "zero AUPLL rate -> all-zero plan");
  HrxAudClkPlan(aupll, 0ull, &p);
  Check(p.ActualHz == 0ull && p.Clksel139Write == 0u, "zero target -> all-zero plan");
  // 写入前的计划判定（HrxAudClkPlanCheck）：判定次序为 AUPLL 范围、固定写值、分子分母。
  // 分子分母与实际频率由脚本按同一算式算出。
  HrxAudClkPlan(aupll, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_OK, "check: board AUPLL, 48000 Hz -> ok");
  HrxAudClkPlan(aupll, 0ull, &p);
  Check(HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_BAD_FIXED, "check: all-zero plan (zero target) -> fixed writes");
  HrxAudClkPlan(0ull, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(0ull, &p) == HRX_AUD_PLAN_BAD_AUPLL, "check: AUPLL 0 -> AUPLL range");
  HrxAudClkPlan(24000000ull, 6144000ull, &p);
  Check(p.Clksel139Write == 0x0020007Du && HrxAudClkPlanCheck(24000000ull, &p) == HRX_AUD_PLAN_BAD_AUPLL,
        "check: AUPLL 24000000 (p = 0 reading) -> AUPLL range, although 32/125 is a usable fraction");
  HrxAudClkPlan(37000000ull, 6144000ull, &p);
  Check(p.Clksel139Write == 0x03001211u && HrxAudClkPlanCheck(37000000ull, &p) == HRX_AUD_PLAN_OK,
        "check: AUPLL 37000000 (lower bound) -> ok, 768/4625");
  HrxAudClkPlan(36999999ull, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(36999999ull, &p) == HRX_AUD_PLAN_BAD_AUPLL, "check: AUPLL 36999999 -> AUPLL range");
  HrxAudClkPlan(0xFFFFFFFFull, 6144000ull, &p);
  Check(p.Clksel139Write == 0x004FD7B9u && HrxAudClkPlanCheck(0xFFFFFFFFull, &p) == HRX_AUD_PLAN_OK,
        "check: AUPLL 4294967295 (upper bound) -> ok, 79/55225");
  HrxAudClkPlan(0x100000000ull, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(0x100000000ull, &p) == HRX_AUD_PLAN_BAD_AUPLL,
        "check: AUPLL 4294967296 (above the 32-bit cache) -> AUPLL range");
  HrxAudClkPlan(4611686018426955912ull, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(4611686018426955912ull, &p) == HRX_AUD_PLAN_BAD_AUPLL,
        "check: the wrapped rate of the old m = 0 negative-fraction reading -> AUPLL range");
  HrxAudClkPlan(aupll, 1ull, &p);
  Check(p.Clksel139Write == 0x00000001u && HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_BAD_FRAC,
        "check: target 1 Hz -> numerator 0 -> fraction");
  HrxAudClkPlan(aupll, 1000000000ull, &p);
  Check(p.Clksel139Write == 0x39ED2D8Eu && HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_BAD_FRAC,
        "check: target above AUPLL -> 14829/11662, numerator above denominator -> fraction");
  HrxAudClkPlan(aupll, aupll, &p);
  Check(p.Clksel139Write == 0x00040004u && HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_OK,
        "check: target equal to AUPLL -> 4/4 -> ok");
}

// 闭环仿真的一次运行：水位真值以千分之一项计，每轮按 G（千分之一项/ppm）×（信号源偏差 − 微调量）变化；
// 读数是真值四舍五入再加 ±Noise 项的伪随机起伏（至少 1，水位 0 另有含义）。返回 1 表示满足收敛条件。
static int
AudioTuneSim (int32_t G, int32_t Delta, int32_t Noise, int32_t *WorstOut, int32_t *MeanErrOut, int32_t *MeanPpmOut)
{
  HRX_AUD_TUNE t;
  int64_t      truth = (int64_t)HRX_AUD_FIFO_TARGET * 1000;
  uint32_t     pre = 0u;
  int32_t      ppm = 0;
  int32_t      worst = 0;
  int64_t      sumErr = 0;
  int64_t      sumPpm = 0;
  uint32_t     seed = 12345u;
  int32_t      k;

  for (k = 0; k < 4000; k++) {
    int64_t  read;
    int32_t  err;

    seed = seed * 1103515245u + 12345u;
    read = (truth + 500) / 1000 + (Noise != 0 ? (int32_t)((seed >> 16) % (uint32_t)(2 * Noise + 1)) - Noise : 0);
    if (read < 1) {
      read = 1;
    }
    HrxAudTune((uint32_t)read, pre, ppm, 48000u, 48000u, &t);
    if (t.Reset != 0u) {
      return 0;
    }
    ppm = t.Ppm;
    pre = t.Level;
    truth += (int64_t)G * (Delta - ppm);
    err = (int32_t)((truth - (int64_t)HRX_AUD_FIFO_TARGET * 1000) / 1000);
    if (err < 0) {
      err = -err;
    }
    if (err > worst) {
      worst = err;
    }
    if (k >= 3200) {
      sumErr += truth - (int64_t)HRX_AUD_FIFO_TARGET * 1000;
      sumPpm += ppm;
    }
  }
  *WorstOut = worst;
  *MeanErrOut = (int32_t)(sumErr / 800 / 1000);
  *MeanPpmOut = (int32_t)(sumPpm / 800);
  return worst < 300 && *MeanErrOut >= -24 && *MeanErrOut <= 24 && *MeanPpmOut - Delta >= -60 &&
         *MeanPpmOut - Delta <= 60;
}

static void
TestAudioTune (void)
{
  static const int32_t kG[] = { 16, 24, 48, 96 };
  static const int32_t kDelta[] = { -950, -600, -300, -100, -20, 0, 20, 100, 300, 600, 950 };
  static const int32_t kNoise[] = { 0, 8, 16 };
  HRX_AUD_TUNE t;
  uint32_t     gi;
  uint32_t     di;
  uint32_t     ni;
  uint32_t     runs = 0u;
  uint32_t     bad = 0u;

  Section("audio tune");
  // 逐项算例：速度式 PI，新值 = 当前 + 偏差 ÷ 2（向零取整）+ 4 ×（本轮 − 上一轮），死区 ±16 内保持。
  HrxAudTune(512u, 512u, 0, 48000u, 48000u, &t);
  Check(t.Reset == 0u && t.Ppm == 0 && t.Level == 512u, "level 512 (at target) -> keep 0");
  HrxAudTune(528u, 520u, 37, 48000u, 48000u, &t);
  Check(t.Ppm == 37 && t.Level == 528u, "offset +16 (inside the dead band) -> keep the current 37 ppm");
  HrxAudTune(496u, 500u, -12, 48000u, 48000u, &t);
  Check(t.Ppm == -12, "offset -16 (inside the dead band) -> keep -12 ppm");
  HrxAudTune(529u, 512u, 0, 48000u, 48000u, &t);
  Check(t.Ppm == 76 && t.Level == 529u, "offset +17, rose 17 -> 0 + 8 + 68 = 76 ppm");
  HrxAudTune(529u, 0u, 0, 48000u, 48000u, &t);
  Check(t.Ppm == 8, "offset +17 on the first poll (previous level unknown) -> integral only, 8 ppm");
  HrxAudTune(495u, 512u, 0, 48000u, 48000u, &t);
  Check(t.Ppm == -76, "offset -17, fell 17 -> 0 - 8 - 68 = -76 ppm (the half rounds toward zero)");
  HrxAudTune(540u, 560u, 200, 48000u, 48000u, &t);
  Check(t.Ppm == 134, "offset +28 but falling 20 -> 200 + 14 - 80 = 134 ppm");
  HrxAudTune(900u, 700u, 900, 48000u, 48000u, &t);
  Check(t.Ppm == 1000, "far above and rising -> clamped to +1000 ppm");
  HrxAudTune(100u, 300u, -900, 48000u, 48000u, &t);
  Check(t.Ppm == -1000, "far below and falling -> clamped to -1000 ppm");
  // 水位为 0：没有样本，保持当前值；水位照记 0。
  HrxAudTune(0u, 512u, 55, 48000u, 48000u, &t);
  Check(t.Reset == 0u && t.Ppm == 55 && t.Level == 0u, "level 0 -> keep 55 ppm, level stored as 0");
  // 上溢与下溢：要求重设，水位清 0、微调量回 0。
  HrxAudTune(0x01000020u, 512u, 120, 48000u, 48000u, &t);
  Check(t.Reset == 1u && t.Ppm == 0 && t.Level == 0u, "overflow bit24 -> reset, level and ppm cleared");
  HrxAudTune(0x02000020u, 512u, -120, 48000u, 48000u, &t);
  Check(t.Reset == 1u && t.Ppm == 0 && t.Level == 0u, "underflow bit25 -> reset, level and ppm cleared");
  // 采样率：换档要求重设；同一档与 FsNow 为 0（求不出，由调用方关音频）不在这里重设。
  HrxAudTune(512u, 512u, 0, 48000u, 44100u, &t);
  Check(t.Reset == 1u && t.Level == 0u, "fs 44100 -> 48000 -> reset");
  HrxAudTune(512u, 512u, 0, 44100u, 44100u, &t);
  Check(t.Reset == 0u, "same fs -> no reset");
  HrxAudTune(512u, 512u, 30, 0u, 48000u, &t);
  Check(t.Reset == 0u && t.Ppm == 30, "fs unknown (0) -> no reset here, keep 30 ppm");

  // 闭环仿真：四种对象增益 × 十一种信号源偏差 × 三档读数起伏。
  for (gi = 0u; gi < sizeof(kG) / sizeof(kG[0]); gi++) {
    for (di = 0u; di < sizeof(kDelta) / sizeof(kDelta[0]); di++) {
      for (ni = 0u; ni < sizeof(kNoise) / sizeof(kNoise[0]); ni++) {
        int32_t worst = 0;
        int32_t meanErr = 0;
        int32_t meanPpm = 0;

        runs++;
        if (AudioTuneSim(kG[gi], kDelta[di], kNoise[ni], &worst, &meanErr, &meanPpm) == 0) {
          if (bad == 0u) {
            Check(0, "first miss: gain %d/1000, source %+d ppm, noise %d: worst %d, tail error %d, tail ppm %d",
                  kG[gi], kDelta[di], kNoise[ni], worst, meanErr, meanPpm);
          }
          bad++;
        }
      }
    }
  }
  Check(bad == 0u, "closed loop: %u runs converge (worst < 300, tail error within 24, tail ppm within 60 of the source)",
        runs);
}

// =====================================================================================================================
// 驱动间接口的消息布局与核对（HRX-CAP-AUD-IF）：采集驱动与输入音频驱动两个工程编译时共用
// hrx_audio_if.h，偏移逐项锁定
// =====================================================================================================================
static void
TestAudioMsg (void)
{
  HRX_AUDIO_MSG m;

  Section("audio msg");
  Check(sizeof(HRX_AUDIO_MSG) == 28u,
        "HRX_AUDIO_MSG is 28 bytes (seven 32-bit fields)");
  Check(offsetof(HRX_AUDIO_MSG, Size) == 0u, "Size at 0");
  Check(offsetof(HRX_AUDIO_MSG, Version) == 4u, "Version at 4");
  Check(offsetof(HRX_AUDIO_MSG, Type) == 8u, "Type at 8");
  Check(offsetof(HRX_AUDIO_MSG, Generation) == 12u, "Generation at 12");
  Check(offsetof(HRX_AUDIO_MSG, Valid) == 16u, "Valid at 16");
  Check(offsetof(HRX_AUDIO_MSG, SampleRate) == 20u, "SampleRate at 20");
  Check(offsetof(HRX_AUDIO_MSG, Channels) == 24u, "Channels at 24");
  Check(HRX_AUDIO_MSG_VERSION == 1u && HRX_AUDIO_MSG_BYTES == 28u && HRX_AUDIO_MSG_CHANNELS == 2u,
        "message version 1, 28 bytes, 2 channels (audio/design.md HRX-CAP-AUD-IF)");
  Check(HRX_AUDIO_MSG_TYPE_STATUS == 1u && HRX_AUDIO_MSG_TYPE_QUERY == 2u,
        "type 1 = status from the capture driver, 2 = query from the input audio driver");
  Check(wcscmp(HRX_AUDIO_CALLBACK_NAME, L"\\Callback\\RkHdmiRxAudio") == 0,
        "the callback object name is \\Callback\\RkHdmiRxAudio");
  // 消息核对（HrxAudioMsgCheck）：两种驱动都先比 Size 与 Version 再读 Type。接口还没有在
  // 开发板上运行过，输入取边界与设想值：恰好 28 与未来版本按 Size 追加字段（32）时通过，
  // 差一字节（27）判短，版本 0 与 2 判不符。
  m.Size = 28u; m.Version = 1u; m.Type = 1u; m.Generation = 7u; m.Valid = 1u;
  m.SampleRate = 48000u; m.Channels = 2u;
  Check(HrxAudioMsgCheck(&m) == 0u, "size 28, version 1 -> ok");
  m.SampleRate = 0u; m.Valid = 0u;
  Check(HrxAudioMsgCheck(&m) == 0u, "an invalid-status message passes the same check");
  m.Size = 32u;
  Check(HrxAudioMsgCheck(&m) == 0u, "size 32 (a future version appending fields) -> ok, read by its size");
  m.Size = 27u;
  Check(HrxAudioMsgCheck(&m) == 1u, "size 27 (one byte short) -> too small");
  m.Size = 0u;
  Check(HrxAudioMsgCheck(&m) == 1u, "size 0 -> too small");
  m.Size = 28u; m.Version = 0u;
  Check(HrxAudioMsgCheck(&m) == 2u, "version 0 -> version mismatch");
  m.Version = 2u;
  Check(HrxAudioMsgCheck(&m) == 2u, "version 2 -> version mismatch");
  Check(HrxAudioMsgCheck(NULL) == 1u, "a NULL message is refused as too small");
}

// =====================================================================================================================
// 录音端点的纯函数与桥引脚类别（HRX-CAP-AUD-EP）：桥引脚类别 GUID、帧字节数、包字节数、包帧数、
// 静音时钟周期与 DMA 环几何。头 hdmirxaud/aud_calc.h 仅含标准整数类型，主机与本驱动编译同一份定义
// =====================================================================================================================
static void
TestAudioEp (void)
{
  typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
  } AUD_GUID_LAYOUT;
  // KSNODETYPE_DIGITAL_AUDIO_INTERFACE ({DFF21FE2-F70F-11D0-B917-00A0C9223196}) 的 16 字节小端内存布局
  static const uint8_t kExpectedDigitalAudioIf[16] = {
    0xE2u, 0x1Fu, 0xF2u, 0xDFu, 0x0Fu, 0xF7u, 0xD0u, 0x11u,
    0xB9u, 0x17u, 0x00u, 0xA0u, 0xC9u, 0x22u, 0x31u, 0x96u
  };
  // 开发板实测：桥引脚使用 KSNODETYPE_MICROPHONE ({DFF21BE1-F70F-11D0-B917-00A0C9223196}，USB 终端 0x0201)
  // 时，MMDevices\Audio\Capture 将录音端点形态与描述上报为 "state 0x8 | Microphone | ROCK 5T HDMI Input"
  static const uint8_t kBoardMicrophoneGuid[16] = {
    0xE1u, 0x1Bu, 0xF2u, 0xDFu, 0x0Fu, 0xF7u, 0xD0u, 0x11u,
    0xB9u, 0x17u, 0x00u, 0xA0u, 0xC9u, 0x22u, 0x31u, 0x96u
  };
  const AUD_GUID_LAYOUT bridgeCat = AUD_BRIDGE_PIN_CATEGORY_INIT;

  Section("audio ep");
  // 桥引脚类别：单一来源 AUD_BRIDGE_PIN_CATEGORY_INIT 展开为 KSNODETYPE_DIGITAL_AUDIO_INTERFACE（终端 0x0602）
  Check(sizeof(bridgeCat) == 16u && memcmp(&bridgeCat, kExpectedDigitalAudioIf, 16u) == 0,
        "bridge pin category is KSNODETYPE_DIGITAL_AUDIO_INTERFACE {DFF21FE2-F70F-11D0-B917-00A0C9223196}");
  Check(bridgeCat.Data1 - AUD_USB_TERMINAL_BASE == 0x0602u && AUD_USB_TERMINAL_DIGITAL_AUDIO_IF == 0x0602u,
        "bridge pin USB terminal ID is 0x0602 (Digital Audio Interface)");
  Check(memcmp(&bridgeCat, kBoardMicrophoneGuid, 16u) != 0 && bridgeCat.Data1 != 0xDFF21BE1u,
        "bridge pin category is not KSNODETYPE_MICROPHONE (0xDFF21BE1, which reported Microphone on board)");
  // 帧字节数：16 位 2 声道 = 4
  Check(AudCalcBytesPerFrame(16u, 2u) == 4u, "16-bit stereo is 4 bytes per frame");
  Check(AudCalcBytesPerFrame(24u, 2u) == 6u, "24-bit stereo is 6 bytes per frame");
  // 包与帧（缓冲 19 200 字节、两包、16 位 2 声道）
  Check(AudCalcPacketBytes(19200u, 2u) == 9600u, "19200 bytes in 2 packets -> 9600 bytes per packet");
  Check(AudCalcPacketBytes(19200u, 0u) == 0u, "0 packets -> 0 (guarded)");
  Check(AudCalcPacketFrames(9600u, 4u) == 2400u, "9600 bytes at 4 bytes per frame -> 2400 frames");
  Check(AudCalcPacketFrames(9600u, 0u) == 0u, "0 bytes per frame -> 0 (guarded)");
  // 静音时钟周期（100 ns，向下取整）：48k → 500 000，44.1k → 544 217，32k → 750 000
  Check(AudCalcPeriodHns(9600u, 4u, 48000u) == 500000ull, "9600 bytes at 48000 Hz -> 500000 hns (50 ms)");
  Check(AudCalcPeriodHns(9600u, 4u, 44100u) == 544217ull, "9600 bytes at 44100 Hz -> 544217 hns (floor)");
  Check(AudCalcPeriodHns(9600u, 4u, 32000u) == 750000ull, "9600 bytes at 32000 Hz -> 750000 hns (75 ms)");
  Check(AudCalcPeriodHns(9600u, 4u, 0u) == 0ull, "sample rate 0 -> 0 (guarded)");
  Check(AudCalcPeriodHns(9600u, 0u, 48000u) == 0ull, "bytes per frame 0 -> 0 (guarded)");
}

// =====================================================================================================================
// 录音端点的包缓冲、DMA 环复制、追账、静音时钟、格式表、名称、INF 一致性与拔插模式切换
// （hdmirxaud/aud_calc.h 与 hdmirxaud/rk3588hdmirxaud.inf，节名 audio ep packets）。开发板实测输入：
// 引擎三次建流请求的包为 2 包 × 1280 / 1764 / 1920 字节（32 / 44.1 / 48 kHz 的 10 ms）；板载麦克风端点
// 的设备格式为 48 字节 WAVE_FORMAT_EXTENSIBLE、2 声道、48000 Hz、16 位；拔线 10 秒插回并切 1280x720 期间
// 收到的四条驱动间状态消息为代号 2..5（"valid 0, fs 0, channels 2" 与 "valid 1, fs 48000, channels 2" 交替）。
// =====================================================================================================================

// 流的第 x 个字节在模拟源上的取值（任意可辨认的序列）
static uint8_t
AudEpSrcByte (unsigned long long X)
{
  return (uint8_t)((X * 7u + 3u) ^ (X >> 8));
}

// 读入整个文件（以 0 结尾；调用方 free）。失败回 NULL。
static char *
AudEpReadFile (const char *Path, long *Size)
{
  FILE *f = fopen(Path, "rb");
  char *text;
  long  n;

  if (f == NULL) {
    return NULL;
  }
  fseek(f, 0, SEEK_END);
  n = ftell(f);
  fseek(f, 0, SEEK_SET);
  text = (n >= 0) ? (char *)malloc((size_t)n + 1u) : NULL;
  if (text != NULL && fread(text, 1, (size_t)n, f) != (size_t)n) {
    free(text);
    text = NULL;
  }
  fclose(f);
  if (text != NULL) {
    text[n] = '\0';
    *Size = n;
  }
  return text;
}

// INF 里 "Key = "value"" 一行的引号内取值（行首为 Key，其后可有空格）；找不到回 0。
static int
AudEpInfString (const char *Text, const char *Key, char *Out, size_t OutBytes)
{
  const char *p = Text;
  size_t      klen = strlen(Key);

  while ((p = strstr(p, Key)) != NULL) {
    if ((p == Text || p[-1] == '\n') && (p[klen] == ' ' || p[klen] == '=')) {
      const char *q = strchr(p, '"');
      const char *e = (q != NULL) ? strchr(q + 1, '"') : NULL;
      const char *nl = strchr(p, '\n');
      if (q != NULL && e != NULL && (nl == NULL || e < nl) && (size_t)(e - q - 1) < OutBytes) {
        memcpy(Out, q + 1, (size_t)(e - q - 1));
        Out[e - q - 1] = '\0';
        return 1;
      }
      return 0;
    }
    p += klen;
  }
  return 0;
}

static void
TestAudioEpPackets (void)
{
  // 板载麦克风端点 PKEY_AudioEngine_DeviceFormat 的 48 字节（开发板实测的格式；VT_BLOB 头 + 40 字节）
  static const uint8_t kOem48k[48] = {
    0x41, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0xFE, 0xFF, 0x02, 0x00, 0x80, 0xBB, 0x00, 0x00,
    0x00, 0xEE, 0x02, 0x00, 0x04, 0x00, 0x10, 0x00, 0x16, 0x00, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
  };
  typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
  } AUD_GUID_LAYOUT;
  const AUD_GUID_LAYOUT nameGuid = AUD_BRIDGE_PIN_NAME_INIT;
  const AUD_GUID_LAYOUT catGuid = AUD_BRIDGE_PIN_CATEGORY_INIT;
  static const unsigned int kRates[AUD_FORMAT_RATE_COUNT] = AUD_FORMAT_RATES_INIT;
  static uint8_t src[AUD_DMA_RING_BYTES];
  static uint8_t buf0[AUD_CALC_PAGE_BYTES];
  static uint8_t buf1[AUD_CALC_PAGE_BYTES];
  uint8_t            blob[AUD_OEM_FORMAT_BLOB_BYTES];
  char               text[64];
  AUD_PKT_GEOMETRY   g;
  AUD_RING_SEG       seg[AUD_RING_SEG_MAX];
  unsigned int       n, i, k;
  unsigned long long cp, cb, sk;

  Section("audio ep packets");

  // ---- 名称与类别 ----
  snprintf(text, sizeof(text), "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", nameGuid.Data1,
           nameGuid.Data2, nameGuid.Data3, nameGuid.Data4[0], nameGuid.Data4[1], nameGuid.Data4[2],
           nameGuid.Data4[3], nameGuid.Data4[4], nameGuid.Data4[5], nameGuid.Data4[6], nameGuid.Data4[7]);
  Check(strcmp(text, AUD_BRIDGE_PIN_NAME_STRING) == 0, "bridge pin name GUID initializer matches its string %s (got %s)",
        AUD_BRIDGE_PIN_NAME_STRING, text);
  Check(sizeof(nameGuid) == 16u && memcmp(&nameGuid, &catGuid, 16u) != 0 && nameGuid.Data1 != 0xDFF21BE1u &&
        nameGuid.Data1 != 0xDFF21FE2u,
        "bridge pin name GUID differs from the category and from KSNODETYPE_MICROPHONE");
  Check(strcmp(AUD_CIRCUIT_NAME_ASCII, "HdmiIn1") == 0 && strcmp(AUD_CIRCUIT_NAME_ASCII, "HdmiIn0") != 0,
        "circuit name is HdmiIn1, not the HdmiIn0 whose endpoint stored the description Microphone");

  // ---- 格式表 ----
  Check(kRates[AUD_FORMAT_DEFAULT_RATE_INDEX] == 48000u && kRates[0] == 48000u && kRates[1] == 44100u &&
        kRates[2] == 32000u, "format table order is 48000, 44100, 32000 and the default is the first (48000)");
  Check(AudCalcFormatSupported(48000u, 16u, 2u) && AudCalcFormatSupported(44100u, 16u, 2u) &&
        AudCalcFormatSupported(32000u, 16u, 2u), "board input 48000 Hz 16-bit stereo and the two other rates are in the table");
  Check(!AudCalcFormatSupported(96000u, 16u, 2u) && !AudCalcFormatSupported(48000u, 24u, 2u) &&
        !AudCalcFormatSupported(48000u, 16u, 1u) && !AudCalcFormatSupported(0u, 0u, 0u),
        "96000 Hz, 24-bit, mono and the unspecified 0/0/0 are refused");

  // ---- PKEY_AudioEngine_OEMFormat ----
  AudCalcBuildOemFormatBlob(48000u, blob);
  Check(memcmp(blob, kOem48k, sizeof(kOem48k)) == 0,
        "OEM format blob for 48000 Hz equals the board's 48-byte WAVE_FORMAT_EXTENSIBLE 2ch 16-bit device format");
  AudCalcBuildOemFormatBlob(44100u, blob);
  Check(blob[12] == 0x44 && blob[13] == 0xAC && blob[16] == 0x10 && blob[17] == 0xB1 && blob[18] == 0x02,
        "OEM format blob for 44100 Hz: rate 0x0000AC44, bytes per second 176400 (0x0002B110)");

  // ---- INF 与源码一致（引用串、名称 GUID、OEMFormat 的 48 字节、纯 ASCII）----
  {
    char  root[512];
    char  path[600];
    char  val[128];
    char *sep;
    char *inf;
    long  size = 0;
    long  j;
    int   ascii = 1;

    snprintf(root, sizeof(root), "%s", __FILE__);
    sep = strrchr(root, '\\');
    if (sep != NULL) {
      *sep = '\0';
      sep = strrchr(root, '\\');
    }
    if (sep == NULL) {
      Check(0, "cannot derive the repository root from __FILE__ (%s); compile with an absolute path", __FILE__);
    } else {
      sep[1] = '\0';
      snprintf(path, sizeof(path), "%shdmirxaud\\rk3588hdmirxaud.inf", root);
      inf = AudEpReadFile(path, &size);
      Check(inf != NULL, "read %s", path);
      if (inf != NULL) {
        for (j = 0; j < size; j++) {
          if ((unsigned char)inf[j] > 0x7Fu) {
            ascii = 0;
          }
        }
        Check(ascii, "the INF is ASCII only");
        Check(AudEpInfString(inf, "KSNAME_HdmiIn", val, sizeof(val)) && strcmp(val, AUD_CIRCUIT_NAME_ASCII) == 0,
              "INF KSNAME_HdmiIn equals the circuit name %s", AUD_CIRCUIT_NAME_ASCII);
        Check(AudEpInfString(inf, "Aud.BridgePinNameGuid", val, sizeof(val)) &&
              strcmp(val, AUD_BRIDGE_PIN_NAME_STRING) == 0, "INF Aud.BridgePinNameGuid equals %s",
              AUD_BRIDGE_PIN_NAME_STRING);
        Check(AudEpInfString(inf, "Aud.EndpointName", val, sizeof(val)) && strcmp(val, "HDMI Input") == 0,
              "INF Aud.EndpointName is HDMI Input");
        Check(strstr(inf, "HKR,MediaCategories\\%Aud.BridgePinNameGuid%,Name,,%Aud.EndpointName%") != NULL,
              "INF registers the name under MediaCategories\\<bridge pin name GUID>");
        Check(AudEpInfString(inf, "PKEY_AudioEngine_OEMFormat", val, sizeof(val)) &&
              strcmp(val, "{E4870E26-3CC5-4CD2-BA46-CA0A9A70ED04},3") == 0,
              "INF PKEY_AudioEngine_OEMFormat is {E4870E26-3CC5-4CD2-BA46-CA0A9A70ED04},3");
        {
          const char *key = "HKR,EP\\0,%PKEY_AudioEngine_OEMFormat%,%REG_BINARY%,";
          const char *p = strstr(inf, key);
          unsigned int got[64];
          unsigned int cnt = 0;
          int          same = 1;

          if (p != NULL) {
            p += strlen(key);
            while (cnt < 64u && sscanf(p, "%2x", &got[cnt]) == 1) {
              cnt++;
              p += 2;
              if (*p != ',') {
                break;
              }
              p++;
            }
          }
          for (k = 0; k < cnt && k < 48u; k++) {
            if (got[k] != kOem48k[k]) {
              same = 0;
            }
          }
          AudCalcBuildOemFormatBlob(48000u, blob);
          Check(p != NULL && cnt == 48u && same && memcmp(blob, kOem48k, 48u) == 0,
                "INF EP\\0 OEMFormat line has the same 48 bytes as AudCalcBuildOemFormatBlob(48000) (got %u bytes)", cnt);
        }
        free(inf);
      }
    }
  }

  // ---- 包几何：开发板实测的三次请求（2 包 × 10 ms）与 50 ms 包 ----
  Check(AudCalcPacketAlloc(2u, 1280u, 4u, &g) == AUD_PKT_OK && g.PacketCount == 2u && g.PacketBytes == 1280u &&
        g.AllocBytes == 4096u && g.FirstOffset == 2816u, "32 kHz: 2 x 1280 -> 4096-byte buffers, packet 0 at 2816");
  Check(AudCalcPacketAlloc(2u, 1764u, 4u, &g) == AUD_PKT_OK && g.AllocBytes == 4096u && g.FirstOffset == 2332u,
        "44.1 kHz: 2 x 1764 -> 4096-byte buffers, packet 0 at 2332");
  Check(AudCalcPacketAlloc(2u, 1920u, 4u, &g) == AUD_PKT_OK && g.AllocBytes == 4096u && g.FirstOffset == 2176u,
        "48 kHz: 2 x 1920 -> 4096-byte buffers, packet 0 at 2176");
  Check(AudCalcPacketAlloc(2u, 9600u, 4u, &g) == AUD_PKT_OK && g.AllocBytes == 12288u && g.FirstOffset == 2688u,
        "2 x 9600 -> 12288-byte buffers, packet 0 at 2688");
  Check(AudCalcPacketAlloc(2u, 4096u, 4u, &g) == AUD_PKT_OK && g.AllocBytes == 4096u && g.FirstOffset == 0u,
        "2 x 4096 -> 4096-byte buffers, packet 0 at 0");
  // 一包（定时器驱动）：页首到页尾、偏移 0，包长取整到整页且整帧
  Check(AudCalcPacketAlloc(1u, 4096u, 4u, &g) == AUD_PKT_OK && g.PacketCount == 1u && g.PacketBytes == 4096u &&
        g.AllocBytes == 4096u && g.FirstOffset == 0u, "1 x 4096 -> one 4096-byte packet at offset 0");
  Check(AudCalcPacketAlloc(1u, 8192u, 4u, &g) == AUD_PKT_OK && g.PacketBytes == 8192u && g.FirstOffset == 0u,
        "1 x 8192 -> one 8192-byte packet");
  Check(AudCalcPacketAlloc(1u, 1920u, 4u, &g) == AUD_PKT_OK && g.PacketBytes == 4096u && g.AllocBytes == 4096u,
        "1 x 1920 (10 ms at 48 kHz) -> rounded up to one page (1024 frames)");
  Check(AudCalcPacketAlloc(1u, 1764u, 4u, &g) == AUD_PKT_OK && g.PacketBytes == 4096u,
        "1 x 1764 (10 ms at 44.1 kHz) -> rounded up to one page");
  Check(AudCalcPacketAlloc(1u, 1920u, 6u, &g) == AUD_PKT_OK && g.PacketBytes == 12288u && g.PacketBytes % 6u == 0u,
        "1 x 1920 at 6 bytes per frame -> 12288 (3 pages: a page multiple that ends on a frame)");
  Check(AudCalcPacketAlloc(1u, AUD_CALC_PACKET_MAX, 4u, &g) == AUD_PKT_OK && g.PacketBytes == AUD_CALC_PACKET_MAX,
        "1 x 8 MB (the limit, a page multiple) is accepted");
  // 拒绝：包数、帧长、大小、对齐
  Check(AudCalcPacketAlloc(0u, 1920u, 4u, &g) == AUD_PKT_BAD_COUNT && g.PacketCount == 0u, "packet count 0 -> bad count");
  Check(AudCalcPacketAlloc(3u, 1920u, 4u, &g) == AUD_PKT_BAD_COUNT, "packet count 3 -> bad count");
  Check(AudCalcPacketAlloc(2u, 1920u, 0u, &g) == AUD_PKT_BAD_FRAME, "0 bytes per frame -> bad frame");
  Check(AudCalcPacketAlloc(2u, 0u, 4u, &g) == AUD_PKT_BAD_SIZE, "packet size 0 -> bad size");
  Check(AudCalcPacketAlloc(2u, AUD_CALC_PACKET_MAX + 4u, 4u, &g) == AUD_PKT_BAD_SIZE, "packet above 8 MB -> bad size");
  Check(AudCalcPacketAlloc(1u, 8388600u, 12u, &g) == AUD_PKT_BAD_SIZE,
        "1 x 8388600 at 12 bytes per frame rounds up to 8392704 (683 x 12288), above 8 MB -> bad size");
  Check(AudCalcPacketAlloc(2u, 1921u, 4u, &g) == AUD_PKT_NOT_ALIGNED && g.AllocBytes == 0u, "1921 bytes -> not whole frames");

  // ---- DMA 写位置的差值 ----
  Check(AudCalcRingDelta(1024u, 512u, AUD_DMA_RING_BYTES) == 512u, "position 512 -> 1024 is 512 bytes");
  Check(AudCalcRingDelta(256u, 16128u, AUD_DMA_RING_BYTES) == 512u, "position 16128 -> 256 wraps to 512 bytes");
  Check(AudCalcRingDelta(700u, 700u, AUD_DMA_RING_BYTES) == 0u, "same position -> 0");
  Check(AudCalcRingDelta(AUD_DMA_RING_BYTES, 0u, AUD_DMA_RING_BYTES) == 0u && AudCalcRingDelta(0u, 0u, 0u) == 0u,
        "a position outside the ring or a 0-byte ring -> 0 (guarded)");
  Check(AUD_DMA_RING_BYTES % AUD_DMA_PERIOD_BYTES == 0u && AUD_DMA_PERIOD_BYTES % AUD_CALC_DMA_BURST_BYTES == 0u &&
        AUD_DMA_RING_BYTES % AUD_CALC_PAGE_BYTES == 0u, "dma ring 16384 / period 512 are 32-byte multiples, period divides ring");

  // ---- DMA 写位置：PL330 的目的地址换算成环内的偏移（AudCalcDmaWritePos）----
  // 基址 0x0A3F0000 是设想值（开发板日志没有记录缓冲的物理地址），环长取 AUD_DMA_RING_BYTES；
  // 偏移 12064 是开发板实测的起始写位置（48000 Hz、2 包 × 1920 字节，audio/testing.md）。
  // 等于环长是正常的环尾：永久循环回到开头重新装入 DAR 之前，目的地址正好是"基址 + 环长"。
  {
    const unsigned int base = 0x0A3F0000u;
    unsigned int       pos;

    pos = 0u;
    Check(AudCalcDmaWritePos(0x0A3F2F20u, base, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 12064u,
          "destination base + 12064 (board-measured start) -> offset 12064");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(base, base, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 0u,
          "destination equal to the base -> offset 0");
    pos = 0u;
    Check(AudCalcDmaWritePos(0x0A3F3FFFu, base, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 16383u,
          "destination one byte before the ring end -> offset 16383");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0x0A3F4000u, base, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 0u,
          "destination base + ring bytes (the ring end before DAR is reloaded) -> offset 0");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0x0A3F4001u, base, AUD_DMA_RING_BYTES, &pos) == 0 && pos == 0xDEADBEEFu,
          "destination one byte past the ring end -> no position, pos untouched");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0x00000000u, base, AUD_DMA_RING_BYTES, &pos) == 0 && pos == 0xDEADBEEFu,
          "destination 0 (the channel is not running) -> no position, pos untouched");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0x0A3EFFFCu, base, AUD_DMA_RING_BYTES, &pos) == 0 && pos == 0xDEADBEEFu,
          "destination 4 bytes below the base -> no position, pos untouched");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(base, base, 0u, &pos) == 0 && pos == 0xDEADBEEFu,
          "a 0-byte ring -> no position, pos untouched");
    // 缓冲紧贴 4 GB：环尾的目的地址回绕成 0，按 2^32 取模后仍得到环长
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0u, 0xFFFFC000u, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 0u,
          "destination 0 with the buffer just below 4 GB (the ring end wraps) -> offset 0");
    pos = 0u;
    Check(AudCalcDmaWritePos(0xFFFFFF00u, 0xFFFFC000u, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 16128u,
          "destination 0xFFFFFF00 with the buffer just below 4 GB -> offset 16128");
    // 评审场景：上一次位置 8192，一次周期通知读到的目的地址是 0（通道没在跑的那一瞬间）——这一次
    // 不报位置（回 0，周期通知跳过）；下一次读到真实位置 8704 时只交 512 字节。按起点"越出环就报 0
    // 并回 TRUE"的规则，这一次会算成 8192 字节、下一次 8704 字节，合计 16896 字节。
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0u, base, AUD_DMA_RING_BYTES, &pos) == 0 && pos == 0xDEADBEEFu,
          "review case: destination 0 at last position 8192 -> this notification is skipped");
    Check(AudCalcRingDelta(8704u, 8192u, AUD_DMA_RING_BYTES) == 512u,
          "review case: the next real position 8704 after last 8192 hands over 512 bytes");
  }

  // ---- 44.1 kHz 两包：每 512 字节一次 DMA 周期，推进 40 个周期（跨过源环回绕），每个写满的包逐字节核对 ----
  {
    const unsigned int P = 1764u;
    const unsigned int start = 15000u;      // 源环上的起点（第一次 DMA 写位置），40 个周期内回绕一次
    unsigned long long mbytes = 0;
    unsigned int       last = start;
    unsigned int       verified = 0;
    unsigned int       bad = 0;
    unsigned int       segMax = 0;
    unsigned int       tick;
    unsigned long long next = 0;            // 下一个待核对的包号
    int                guard = 1;

    (void)AudCalcPacketAlloc(2u, P, 4u, &g);
    memset(buf0, 0, sizeof(buf0));
    memset(buf1, 0, sizeof(buf1));
    for (tick = 1; tick <= 40u; tick++) {
      unsigned int pos = (start + tick * AUD_DMA_PERIOD_BYTES) % AUD_DMA_RING_BYTES;
      unsigned int delta = AudCalcRingDelta(pos, last, AUD_DMA_RING_BYTES);
      unsigned long long x;
      // DMA 把流字节 [mbytes, mbytes + delta) 写到源环的 last 起
      for (x = 0; x < delta; x++) {
        src[(last + x) % AUD_DMA_RING_BYTES] = AudEpSrcByte(mbytes + x);
      }
      n = AudCalcPacketRingPlan(g.PacketBytes, g.PacketCount, mbytes, AUD_DMA_RING_BYTES, last, delta, seg);
      segMax = (n > segMax) ? n : segMax;
      for (i = 0; i < n; i++) {
        uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
        memcpy(dst, src + seg[i].SrcOffset, seg[i].Bytes);
      }
      mbytes += delta;
      last = pos;
      // 新写满且包槽仍完整（下一包还没写进同一槽）的包：逐字节对照流字节
      while ((next + 1u) * P <= mbytes) {
        if (mbytes <= (next + 2u) * P) {
          const uint8_t *slot = ((next % 2u) == 0u) ? buf0 + g.FirstOffset : buf1;
          for (k = 0; k < P; k++) {
            if (slot[k] != AudEpSrcByte(next * P + k)) {
              bad++;
              break;
            }
          }
          verified++;
        }
        next++;
      }
    }
    for (k = 0; k < g.FirstOffset; k++) {
      if (buf0[k] != 0u) {
        guard = 0;
      }
    }
    for (k = P; k < sizeof(buf1); k++) {
      if (buf1[k] != 0u) {
        guard = 0;
      }
    }
    Check(mbytes == 40u * AUD_DMA_PERIOD_BYTES && verified >= 10u && bad == 0u,
          "44.1 kHz 2 x 1764: %u packets over 40 dma periods (source ring wraps) match the source byte for byte"
          " (%u mismatched)", verified, bad);
    Check(guard, "44.1 kHz: bytes outside the two packet windows stay zero (no write before packet 0 or after packet 1)");
    Check(segMax >= 2u && segMax <= AUD_RING_SEG_MAX, "a 512-byte period splits into at most %u segments (max seen %u)",
          AUD_RING_SEG_MAX, segMax);
  }

  // ---- 积压超过包缓冲容量：只写最新一圈，流偏移与源偏移同步跳过 ----
  {
    const unsigned int P = 1764u;
    const unsigned int total = 2u * P;
    const unsigned int copy = 5000u;
    const unsigned int srcOff = 16000u;
    unsigned long long streamOff = 1000u;
    unsigned int       sum = 0;
    unsigned int       bad = 0;
    unsigned int       x;

    for (x = 0; x < AUD_DMA_RING_BYTES; x++) {
      src[x] = (uint8_t)(x * 13u + 1u);
    }
    memset(buf0, 0, sizeof(buf0));
    memset(buf1, 0, sizeof(buf1));
    (void)AudCalcPacketAlloc(2u, P, 4u, &g);
    n = AudCalcPacketRingPlan(P, 2u, streamOff, AUD_DMA_RING_BYTES, srcOff, copy, seg);
    for (i = 0; i < n; i++) {
      uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
      memcpy(dst, src + seg[i].SrcOffset, seg[i].Bytes);
      sum += seg[i].Bytes;
    }
    // 写入的是流字节 [streamOff + copy - total, streamOff + copy)，对应源偏移 srcOff + (copy - total) 起
    for (x = 0; x < total; x++) {
      unsigned long long s = streamOff + (copy - total) + x;
      unsigned int       slot = (unsigned int)((s / P) % 2u);
      unsigned int       off = (unsigned int)(s % P);
      uint8_t            have = (slot == 0u) ? buf0[g.FirstOffset + off] : buf1[off];
      if (have != src[(srcOff + (copy - total) + x) % AUD_DMA_RING_BYTES]) {
        bad++;
      }
    }
    Check(n >= 1u && n <= AUD_RING_SEG_MAX && sum == total && bad == 0u,
          "a 5000-byte backlog into 2 x 1764 writes only the newest 3528 bytes at the right slots (%u segments, %u bad)",
          n, bad);
    n = AudCalcPacketRingPlan(P, 2u, 0u, 1024u, 0u, 3000u, seg);
    for (i = 0, sum = 0; i < n; i++) {
      sum += seg[i].Bytes;
    }
    Check(n >= 1u && sum == 1024u && seg[0].SrcOffset == (3000u - 1024u) % 1024u,
          "a copy larger than the source ring is capped to the ring size (1024 bytes, source offset %u)",
          (n >= 1u) ? seg[0].SrcOffset : 0u);
  }

  // ---- 静音写零：只动目标包，不碰另一包 ----
  {
    memset(buf0, 0xAA, sizeof(buf0));
    memset(buf1, 0xAA, sizeof(buf1));
    (void)AudCalcPacketAlloc(2u, 1920u, 4u, &g);
    n = AudCalcPacketRingPlan(1920u, 2u, 0u, 0u, 12345u, 1920u, seg);
    for (i = 0; i < n; i++) {
      uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
      memset(dst, 0, seg[i].Bytes);
    }
    Check(n == 1u && seg[0].Slot == 0u && seg[0].SrcOffset == 0u && buf0[g.FirstOffset] == 0u &&
          buf0[g.FirstOffset + 1919u] == 0u && buf0[g.FirstOffset - 1u] == 0xAAu && buf1[0] == 0xAAu,
          "silence writes zeros into packet 0 only (source offset ignored without a source)");
  }

  // ---- 一包 4096 字节：跨包尾回绕 ----
  n = AudCalcPacketRingPlan(4096u, 1u, 3000u + 4096u * 5u, AUD_DMA_RING_BYTES, 100u, 2000u, seg);
  Check(n == 2u && seg[0].Slot == 0u && seg[0].SlotOffset == 3000u && seg[0].Bytes == 1096u && seg[0].SrcOffset == 100u &&
        seg[1].Slot == 0u && seg[1].SlotOffset == 0u && seg[1].Bytes == 904u && seg[1].SrcOffset == 1196u,
        "1 x 4096: 2000 bytes at stream offset 3000 (mod 4096) wrap into 1096 + 904 bytes");

  // ---- 参数不合格时不写 ----
  Check(AudCalcPacketRingPlan(0u, 2u, 0u, 0u, 0u, 100u, seg) == 0u &&
        AudCalcPacketRingPlan(1920u, 0u, 0u, 0u, 0u, 100u, seg) == 0u &&
        AudCalcPacketRingPlan(1920u, 3u, 0u, 0u, 0u, 100u, seg) == 0u &&
        AudCalcPacketRingPlan(1920u, 2u, 0u, 0u, 0u, 0u, seg) == 0u &&
        AudCalcPacketRingPlan(1920u, 2u, 0u, AUD_DMA_RING_BYTES, AUD_DMA_RING_BYTES, 100u, seg) == 0u,
        "plan refuses packet size 0, packet count 0 or 3, 0 bytes and a source offset outside the ring");

  // ---- 追账 ----
  cp = 0; cb = 0;
  sk = AudCalcCatchUpPackets(5ull * 1764u + 100u, 1764u, 2u, &cp, &cb);
  Check(sk == 4u && cp == 4u && cb == 4ull * 1764u,
        "2 packets, 5 packets + 100 bytes written, none notified -> keep 1, skip 4, resume at packet 4");
  cp = 0; cb = 0;
  sk = AudCalcCatchUpPackets(6ull * 1764u, 1764u, 2u, &cp, &cb);
  Check(sk == 4u && cp == 4u && cb == 4ull * 1764u,
        "2 packets, exactly 6 packets written, none notified -> keep 2, resume at packet 4");
  cp = 3; cb = 3ull * 1764u;
  sk = AudCalcCatchUpPackets(5ull * 1764u + 100u, 1764u, 2u, &cp, &cb);
  Check(sk == 1u && cp == 4u, "2 packets, notified up to 3, 5 packets + 100 bytes written -> skip 1");
  cp = 4; cb = 4ull * 1764u;
  sk = AudCalcCatchUpPackets(5ull * 1764u + 100u, 1764u, 2u, &cp, &cb);
  Check(sk == 0u && cp == 4u && cb == 4ull * 1764u, "only the newest packet is pending -> no change");
  cp = 0; cb = 0;
  sk = AudCalcCatchUpPackets(3ull * 4096u + 5u, 4096u, 1u, &cp, &cb);
  Check(sk == 2u && cp == 2u && cb == 2ull * 4096u, "1 packet: keep only the newest completed packet");
  cp = 0; cb = 0;
  Check(AudCalcCatchUpPackets(100000u, 0u, 2u, &cp, &cb) == 0u && AudCalcCatchUpPackets(100000u, 1764u, 0u, &cp, &cb) == 0u &&
        cp == 0u, "packet size 0 or packet count 0 -> no change (guarded)");

  // ---- 静音时钟 ----
  Check(AudCalcSilenceTimerMs(100000ull, 2u) == 5u, "2 packets of 10 ms -> 5 ms timer");
  Check(AudCalcSilenceTimerMs(30000ull, 2u) == 3u, "2 packets of 3 ms -> 3 ms timer");
  Check(AudCalcSilenceTimerMs(5000ull, 2u) == 1u && AudCalcSilenceTimerMs(0ull, 2u) == 1u,
        "packets shorter than 1 ms -> 1 ms (a 0 ms period would make a one-shot timer)");
  Check(AudCalcSilenceTimerMs(213333ull, 1u) == 5u, "1 packet (timer-driven) -> 5 ms");
  Check(AudCalcSilenceTargetBytes(777u, 123456u, 0u, 48000u, 4u) == 777u &&
        AudCalcSilenceTargetBytes(777u, 123456u, 24000000u, 0u, 4u) == 777u &&
        AudCalcSilenceTargetBytes(777u, 123456u, 24000000u, 48000u, 0u) == 777u,
        "QPC frequency, sample rate or frame size 0 -> the base (guarded)");
  Check(AudCalcSilenceTargetBytes(0u, 480ull * 24000000u, 24000000u, 48000u, 4u) == 480ull * 48000u * 4u,
        "480 s at 24 MHz QPC, 48 kHz -> 23040000 frames (92160000 bytes)");
  Check(AudCalcSilenceTargetBytes(400u, 480ull * 10000000u + 3333333u, 10000000u, 44100u, 4u) ==
        400u + (480ull * 44100u + 14699u) * 4u, "480.3333333 s at 10 MHz QPC, 44.1 kHz -> 21182699 frames after the base");
  Check(AudCalcSilenceTargetBytes(0u, 100000000000ull * 24000000u + 12000000u, 24000000u, 32000u, 4u) ==
        (100000000000ull * 32000u + 16000u) * 4u, "1e11 s of QPC at 24 MHz does not overflow (32 kHz)");
  Check(AudCalcSilenceTargetBytes(0u, 499u, 24000000u, 48000u, 4u) == 0u &&
        AudCalcSilenceTargetBytes(0u, 500u, 24000000u, 48000u, 4u) == 4u, "frames are whole: 499 ticks -> 0, 500 ticks -> 1 frame");

  // ---- 静音时钟的触发间隔与追账（开发板实测：48000 Hz、两包、每包 1920 字节）----
  // 每次触发按经过时间推进到目标位置，再追账并通知全部写满的包。缺省分辨率下 5 ms 的周期实际
  // 约 15.625 ms 才触发（每次约 1.56 包）：会跳包。高分辨率计时器至多晚约 1 ms、不提前，按每次
  // 6 ms 的最坏情形：每次推进不到一包，不跳包。
  {
    static const unsigned long long kTickHns[2] = { 156250ull, 60000ull };
    unsigned long long skippedTotal[2] = { 0ull, 0ull };
    unsigned long long mb, tick;
    unsigned int       t;

    Check(AudCalcPeriodHns(1920u, 4u, 48000u) == 100000ull &&
          AudCalcSilenceTimerMs(AudCalcPeriodHns(1920u, 4u, 48000u), 2u) == 5u,
          "board packet 1920 bytes at 48 kHz is 10 ms, the silence timer period is 5 ms");
    for (t = 0u; t < 2u; t++) {
      cp = 0; cb = 0;
      for (tick = 1ull; tick <= 400ull; tick++) {
        mb = AudCalcSilenceTargetBytes(0u, tick * kTickHns[t], 10000000ull, 48000u, 4u);
        skippedTotal[t] += AudCalcCatchUpPackets(mb, 1920u, 2u, &cp, &cb);
        while (mb - cb >= 1920u) {
          cb += 1920u;
          cp++;
        }
      }
    }
    Check(skippedTotal[0] != 0ull, "ticks every 15.625 ms (default resolution) skip packets (skipped %llu in 400 ticks)",
          skippedTotal[0]);
    Check(skippedTotal[1] == 0ull, "ticks every 6 ms (5 ms high resolution, 1 ms late) skip no packet (skipped %llu)",
          skippedTotal[1]);
  }

  // ---- 包的开始时刻（QPCPacketStart）----
  // 开发板实测的包：48000 Hz、1920 字节、每帧 4 字节 -> 包时长 100000 hns；QPC 24 MHz 下一包 240000 计数，
  // 10 MHz 下 100000 计数
  Check(AudCalcHnsToQpc(100000ull, 24000000ull) == 240000ull && AudCalcHnsToQpc(100000ull, 10000000ull) == 100000ull,
        "10 ms is 240000 ticks at 24 MHz and 100000 ticks at 10 MHz");
  Check(AudCalcHnsToQpc(3ull * 10000000ull + 1ull, 24000000ull) == 72000002ull,
        "3.0000001 s at 24 MHz -> 72000002 ticks (quotient and remainder apart)");
  Check(AudCalcPacketStartQpc(1000000ull, 0ull, 100000ull, 24000000ull, 1485000ull) == 1000000ull,
        "first packet of a batch starts at the previous notification time");
  Check(AudCalcPacketStartQpc(1000000ull, 1ull, 100000ull, 24000000ull, 1485000ull) == 1240000ull,
        "second packet of a batch of 2 (48 kHz, 1920 bytes, 24 MHz) starts one packet later, not at the completion time");
  Check(AudCalcPacketStartQpc(1000000ull, 2ull, 100000ull, 24000000ull, 1485000ull) == 1480000ull,
        "after 1 skipped packet the second notified packet starts 2 packets later");
  Check(AudCalcPacketStartQpc(1000000ull, 3ull, 100000ull, 24000000ull, 1485000ull) == 1485000ull,
        "a start later than now is clamped to now");
  Check(AudCalcPacketStartQpc(1000000ull, 1ull, 100000ull, 10000000ull, 1300000ull) == 1100000ull,
        "48 kHz 1920 bytes at 10 MHz QPC -> +100000 ticks");
  Check(AudCalcPacketStartQpc(1000000ull, 1ull, 0ull, 24000000ull, 1485000ull) == 1000000ull &&
        AudCalcPacketStartQpc(1000000ull, 1ull, 100000ull, 0ull, 1485000ull) == 1000000ull,
        "packet duration 0 or QPC frequency 0 -> the previous time (guarded)");
  Check(AudCalcPacketStartQpc(2000000ull, 0ull, 100000ull, 24000000ull, 1485000ull) == 1485000ull,
        "previous time later than now -> now");
  Check(AudCalcPacketStartQpc(1000000ull, ~0ull, 100000ull, 24000000ull, 1485000ull) == 1000000ull &&
        AudCalcPacketStartQpc(~0ull - 10ull, 1ull, 100000ull, 24000000ull, ~0ull) == ~0ull,
        "index x duration overflow -> the previous time; start overflow -> now (guarded)");

  // ---- 插孔恒连接、目标流模式与动态格式变化通知去重 ----
  // 设备刚启动尚未收到首条驱动间消息时（Valid = 0, SampleRate = 0），插孔存在状态已为 1（已连接）
  Check(AudCalcJackConnected() == 1u,
        "jack presence is always connected (1) while the audio device is running, including before the first status message");
  Check(AudCalcDesiredStreamMode(0u, 1u, 48000u, 1u, 48000u) == AUD_STREAM_MODE_OFF &&
        AudCalcDesiredStreamMode(1u, 0u, 48000u, 1u, 48000u) == AUD_STREAM_MODE_OFF,
        "stream not running or not prepared -> mode OFF");
  Check(AudCalcDesiredStreamMode(1u, 1u, 48000u, 0u, 0u) == AUD_STREAM_MODE_SILENCE &&
        AudCalcDesiredStreamMode(1u, 1u, 48000u, 1u, 44100u) == AUD_STREAM_MODE_SILENCE &&
        AudCalcDesiredStreamMode(1u, 1u, 48000u, 1u, 48000u) == AUD_STREAM_MODE_DMA,
        "running stream: valid=0 or mismatched fs -> SILENCE, valid=1 with matching fs -> DMA");
  {
    unsigned int rep = 0u;
    Check(AudCalcFormatChangeStep(1u, 1u, 48000u, 1u, 44100u, &rep) == 1u && rep == 44100u &&
          AudCalcFormatChangeStep(1u, 1u, 48000u, 1u, 44100u, &rep) == 0u && rep == 44100u,
          "format mismatch 48000 vs 44100 notifies once and deduplicates repeated 44100");
    Check(AudCalcFormatChangeStep(1u, 1u, 48000u, 0u, 0u, &rep) == 0u && rep == 0u &&
          AudCalcFormatChangeStep(1u, 1u, 48000u, 1u, 44100u, &rep) == 1u && rep == 44100u &&
          AudCalcFormatChangeStep(1u, 1u, 48000u, 1u, 48000u, &rep) == 0u && rep == 0u,
          "format mismatch state resets on invalid or matching rate and notifies again on the next mismatch");
  }

  // ---- 开发板实测拔插与改分辨率序列：插孔全程保持连接，DMA 与静音时钟平滑切换，位置与包计数单调连续 ----
  // 开发板实测输入：流格式 48000 Hz、16 位、2 声道（每帧 4 字节），2 包 × 1920 字节，DMA 环 16384 字节、
  // 周期 512 字节、起始写位置 12064，拔线时刻流累计位置为 18541280 字节；驱动间状态序列依次为初始锁定
  // （generation 1: "valid 1, fs 48000, channels 2"）及实测四条切换消息：
  //   generation 2: "valid 0, fs 0, channels 2"（拔线）
  //   generation 3: "valid 1, fs 48000, channels 2"（插回）
  //   generation 4: "valid 0, fs 0, channels 2"（切 1280x720 失锁）
  //   generation 5: "valid 1, fs 48000, channels 2"（切 1280x720 重新锁定）
  {
    static const HRX_AUDIO_MSG kBoardSeq[5] = {
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 1u, 1u, 48000u, 2u },
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 2u, 0u, 0u,     2u },
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 3u, 1u, 48000u, 2u },
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 4u, 0u, 0u,     2u },
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 5u, 1u, 48000u, 2u }
    };
    static const unsigned int kWantModes[5] = {
      AUD_STREAM_MODE_DMA,
      AUD_STREAM_MODE_SILENCE,
      AUD_STREAM_MODE_DMA,
      AUD_STREAM_MODE_SILENCE,
      AUD_STREAM_MODE_DMA
    };
    const unsigned int       P = 1920u;
    const unsigned long long qpcFreq = 24000000ull;
    const unsigned long long periodHns = AudCalcPeriodHns(P, 4u, 48000u);
    unsigned int             modes[5];
    unsigned int             msgOk = 1u;
    unsigned int             jackAllConnected = AudCalcJackConnected();
    unsigned int             fmtNotifies = 0u;
    unsigned int             repFs = 0u;
    unsigned int             monotonic = 1u;
    unsigned int             dmaBad = 0u;
    unsigned int             silNonZero = 0u;
    unsigned int             dmaChecked = 0u;
    unsigned int             silChecked = 0u;
    unsigned long long       skippedTotal = 0ull;
    // 从拔线点 18541280 字节前 16 个 DMA 周期（8192 字节）起算：阶段 0 结束时恰好到达开发板实测的 18541280 字节
    unsigned long long       mbytes = 18541280ull - 16ull * AUD_DMA_PERIOD_BYTES;
    unsigned long long       unplugBytes = 0ull;
    unsigned long long       nowQpc = 10000000ull;
    unsigned long long       prevQpc = nowQpc;
    unsigned int             step;

    cp = mbytes / P;
    cb = cp * P;
    (void)AudCalcPacketAlloc(2u, P, 4u, &g);
    memset(buf0, 0, sizeof(buf0));
    memset(buf1, 0, sizeof(buf1));

    for (step = 0u; step < 5u; step++) {
      const HRX_AUDIO_MSG *m = &kBoardSeq[step];
      unsigned int         tick;

      if (HrxAudioMsgCheck(m) != 0u) {
        msgOk = 0u;
      }
      if (AudCalcJackConnected() != 1u) {
        jackAllConnected = 0u;
      }
      fmtNotifies += AudCalcFormatChangeStep(1u, 1u, 48000u, m->Valid, m->SampleRate, &repFs);
      modes[step] = AudCalcDesiredStreamMode(1u, 1u, 48000u, m->Valid, m->SampleRate);

      if (modes[step] == AUD_STREAM_MODE_DMA) {
        unsigned long long dmaBase = mbytes;
        unsigned int       lastPos = 12064u;   // 开发板实测 DMA 起始写位置
        for (tick = 1u; tick <= 16u; tick++) {
          unsigned int       pos = (12064u + tick * AUD_DMA_PERIOD_BYTES) % AUD_DMA_RING_BYTES;
          unsigned int       delta = AudCalcRingDelta(pos, lastPos, AUD_DMA_RING_BYTES);
          unsigned long long prevMb = mbytes;
          unsigned long long prevCp = cp;
          unsigned long long x;

          for (x = 0ull; x < delta; x++) {
            src[(lastPos + x) % AUD_DMA_RING_BYTES] = AudEpSrcByte(mbytes + x);
          }
          n = AudCalcPacketRingPlan(g.PacketBytes, g.PacketCount, mbytes, AUD_DMA_RING_BYTES, lastPos, delta, seg);
          for (i = 0u; i < n; i++) {
            uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
            memcpy(dst, src + seg[i].SrcOffset, seg[i].Bytes);
          }
          mbytes += delta;
          lastPos = pos;
          nowQpc += 64000ull;            // 约 2.67 ms 一次 DMA 周期通知
          sk = AudCalcCatchUpPackets(mbytes, P, 2u, &cp, &cb);
          skippedTotal += sk;
          while (mbytes - cb >= P) {
            unsigned long long pkt = cp;
            const uint8_t     *slot = ((pkt % 2u) == 0u) ? buf0 + g.FirstOffset : buf1;
            // 阶段切换处跨模式的半包前部来自上一阶段，仅对整包均在本 DMA 阶段写入的包逐字节比对源样本
            if (pkt * P >= dmaBase) {
              for (k = 0u; k < P; k++) {
                if (slot[k] != AudEpSrcByte(pkt * P + k)) {
                  dmaBad++;
                  break;
                }
              }
              dmaChecked++;
            }
            (void)AudCalcPacketStartQpc(prevQpc, 0ull, periodHns, qpcFreq, nowQpc);
            cb += P;
            cp++;
            prevQpc = nowQpc;
          }
          if (mbytes < prevMb || cp < prevCp) {
            monotonic = 0u;
          }
        }
        if (step == 0u) {
          unplugBytes = mbytes;
        }
      } else {
        unsigned long long silBase = mbytes;
        unsigned long long silStartQpc = nowQpc;
        // 5 ms 高分辨率计时器（24 MHz 下 120000 个计数）推进 40 次（200 ms = 38400 字节 = 20 包）
        for (tick = 1u; tick <= 40u; tick++) {
          unsigned long long prevMb = mbytes;
          unsigned long long prevCp = cp;
          unsigned long long target;

          nowQpc = silStartQpc + (unsigned long long)tick * 120000ull;
          target = AudCalcSilenceTargetBytes(silBase, nowQpc - silStartQpc, qpcFreq, 48000u, 4u);
          if (target > mbytes) {
            unsigned int delta = (unsigned int)(target - mbytes);
            n = AudCalcPacketRingPlan(g.PacketBytes, g.PacketCount, mbytes, 0u, 0u, delta, seg);
            for (i = 0u; i < n; i++) {
              uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
              memset(dst, 0, seg[i].Bytes);
            }
            mbytes += delta;
          }
          sk = AudCalcCatchUpPackets(mbytes, P, 2u, &cp, &cb);
          skippedTotal += sk;
          while (mbytes - cb >= P) {
            unsigned long long pkt = cp;
            const uint8_t     *slot = ((pkt % 2u) == 0u) ? buf0 + g.FirstOffset : buf1;
            if (pkt * P >= silBase) {
              for (k = 0u; k < P; k++) {
                if (slot[k] != 0u) {
                  silNonZero++;
                  break;
                }
              }
              silChecked++;
            }
            (void)AudCalcPacketStartQpc(prevQpc, 0ull, periodHns, qpcFreq, nowQpc);
            cb += P;
            cp++;
            prevQpc = nowQpc;
          }
          if (mbytes < prevMb || cp < prevCp) {
            monotonic = 0u;
          }
        }
      }
    }

    Check(msgOk == 1u && jackAllConnected == 1u && fmtNotifies == 0u,
          "board sequence gen 1..5: all 5 status messages pass check, jack stays connected (1), 0 format-change notifications");
    Check(memcmp(modes, kWantModes, sizeof(modes)) == 0,
          "board sequence gen 1..5 switches stream modes DMA -> SILENCE -> DMA -> SILENCE -> DMA (%u,%u,%u,%u,%u)",
          modes[0], modes[1], modes[2], modes[3], modes[4]);
    Check(unplugBytes == 18541280ull && monotonic == 1u && skippedTotal == 0ull && cb == cp * P && mbytes - cb < P,
          "board unplug at 18541280 bytes continues monotonically to %llu bytes (%llu packets, %llu skipped)",
          mbytes, cp, skippedTotal);
    Check(dmaChecked >= 6u && dmaBad == 0u && silChecked >= 36u && silNonZero == 0u,
          "DMA packets match source bytes (%u checked, %u bad) and silence packets are all zero (%u checked, %u nonzero)",
          dmaChecked, dmaBad, silChecked, silNonZero);
  }
}

// =====================================================================================================================
// 输入音频驱动的启动与收尾：_CRS 资源核对与收尾等待的时限（hdmirxaud/aud_calc.h）
// =====================================================================================================================
static void
TestAudioPrepare (void)
{
  Section("audio prepare");
  // 窗口常量与 HRXA 的 _CRS 一致（acpi/gpu0-ssdt.asl：Memory32Fixed (ReadWrite, 0xFDDF8000, 0x00001000)）
  Check(AUD_I2S_BASE == 0xFDDF8000ull && AUD_I2S_LEN == 0x1000u,
        "the I2S7 window constant is 0xFDDF8000+0x1000 (the HRXA _CRS)");
  // 开发板实测：RKCP3009 收到内存 1 块 0xFDDF8000+0x1000、中断 1 个 -> 合格
  Check(AudCalcCheckResources(1u, 1u, 0xFDDF8000ull, 0x1000u) == AUD_RES_OK,
        "board resources (memory 0xFDDF8000+0x1000, 1 interrupt) are qualified");
  // 个数先于窗口核对
  Check(AudCalcCheckResources(0u, 1u, 0ull, 0u) == AUD_RES_BAD_COUNT, "no memory descriptor -> bad count");
  Check(AudCalcCheckResources(2u, 1u, 0xFDDF8000ull, 0x1000u) == AUD_RES_BAD_COUNT, "2 memory descriptors -> bad count");
  Check(AudCalcCheckResources(1u, 0u, 0xFDDF8000ull, 0x1000u) == AUD_RES_BAD_COUNT, "no interrupt -> bad count");
  Check(AudCalcCheckResources(1u, 2u, 0xFDDF8000ull, 0x1000u) == AUD_RES_BAD_COUNT, "2 interrupts -> bad count");
  // 窗口不符
  Check(AudCalcCheckResources(1u, 1u, 0xFDDFull, 0x1000u) == AUD_RES_BAD_WINDOW,
        "base 0xFDDF (the low 16 bits cut off) -> bad window");
  Check(AudCalcCheckResources(1u, 1u, 0xFDDF9000ull, 0x1000u) == AUD_RES_BAD_WINDOW, "base 0xFDDF9000 -> bad window");
  Check(AudCalcCheckResources(1u, 1u, 0x1FDDF8000ull, 0x1000u) == AUD_RES_BAD_WINDOW,
        "base 0x1FDDF8000 (above 4 GB, same low 32 bits) -> bad window");
  Check(AudCalcCheckResources(1u, 1u, 0xFDDF8000ull, 0x2000u) == AUD_RES_BAD_WINDOW, "length 0x2000 -> bad window");
  // 收尾等端点工作项的时限：2000 ms，远小于 PnP 等驱动回调的 0x12C 秒
  Check(AUD_EP_IDLE_WAIT_MS == 2000u && AUD_EP_IDLE_WAIT_MS < 0x12Cu * 1000u,
        "the endpoint work item wait in release hardware is 2000 ms, far below 0x12C s");
  // 日志收尾的两处时限与采集驱动的日志相同（aud_calc.h 的注释写明取值的出处）
  Check(AUD_LOG_DETACH_WAIT_MS == HRX_LOG_DETACH_WAIT_MS && AUD_LOG_FILE_MUTEX_WAIT_MS == HRX_LOG_FILE_MUTEX_WAIT_MS,
        "the input audio log waits equal the capture log waits (%u ms work item, %u ms file mutex)",
        AUD_LOG_DETACH_WAIT_MS, AUD_LOG_FILE_MUTEX_WAIT_MS);
  // 时限判定：起点 5000 ms、时限 2000 ms；跨过 32 位回绕的起点按无符号差计算
  Check(AudCalcWaitExpired(5000u, 5000u, AUD_LOG_DETACH_WAIT_MS) == 0u &&
        AudCalcWaitExpired(6999u, 5000u, AUD_LOG_DETACH_WAIT_MS) == 0u &&
        AudCalcWaitExpired(7000u, 5000u, AUD_LOG_DETACH_WAIT_MS) == 1u &&
        AudCalcWaitExpired(9000u, 5000u, AUD_LOG_DETACH_WAIT_MS) == 1u,
        "wait from 5000 ms with a 2000 ms limit: 0 ms and 1999 ms not expired, 2000 ms and 4000 ms expired");
  Check(AudCalcWaitExpired(0x000005CFu, 0xFFFFFE00u, AUD_LOG_DETACH_WAIT_MS) == 0u &&
        AudCalcWaitExpired(0x000005D0u, 0xFFFFFE00u, AUD_LOG_DETACH_WAIT_MS) == 1u,
        "wait across the 32-bit wrap (since 0xFFFFFE00): 1999 ms not expired, 2000 ms expired");
}

// =====================================================================================================================
// 输入音频驱动的 _DSD 解析（hdmirxaud/aud_calc.h 的 AudCalcParseDsd）。缓冲按 acpiioct.h 的 V1 布局
// 构造：头 12 字节（'BoeA'、含头的总长、个数 2），参数 = Type 2 字节 + DataLength 2 字节 + 数据，
// 占 4 + max(4, DataLength) 字节，不足 4 字节的数据补 0；包的数据是成员参数的紧排。
// =====================================================================================================================

// 写一个参数，回它占的字节数
static unsigned int
DsdPutArg (unsigned char *P, unsigned int Type, const void *Data, unsigned int Len)
{
  unsigned int Slot = 4u + (Len > 4u ? Len : 4u);

  memset(P, 0, Slot);
  P[0] = (unsigned char)Type;
  P[1] = (unsigned char)(Type >> 8);
  P[2] = (unsigned char)Len;
  P[3] = (unsigned char)(Len >> 8);
  if (Len != 0u) {
    memcpy(P + 4, Data, Len);
  }
  return Slot;
}

// 写一个带结尾 0 的字符串参数
static unsigned int
DsdPutStr (unsigned char *P, const char *S)
{
  return DsdPutArg(P, 1u, S, (unsigned int)strlen(S) + 1u);
}

// 写一个参数，数据为 V 的小端前 Len 字节（Len <= 8；类型由 Type 给，可故意不是整数）
static unsigned int
DsdPutNum (unsigned char *P, unsigned int Type, unsigned long long V, unsigned int Len)
{
  unsigned char B[8];
  unsigned int  I;

  for (I = 0u; I < 8u; I++) {
    B[I] = (unsigned char)(V >> (8u * I));
  }
  return DsdPutArg(P, Type, B, Len);
}

// 写一个属性 Package { Key, 值 }；值已按参数格式写在 Val（ValBytes 字节）
static unsigned int
DsdPutProp (unsigned char *P, const char *Key, const unsigned char *Val, unsigned int ValBytes)
{
  unsigned char Tmp[160];
  unsigned int  N = DsdPutStr(Tmp, Key);

  memcpy(Tmp + N, Val, ValBytes);
  return DsdPutArg(P, 3u, Tmp, N + ValBytes);
}

// 整块 _DSD 输出缓冲：头 + UUID 缓冲 + 属性包（成员已写在 Props）；回总字节数（= 头的 Length）
static unsigned int
DsdBuild (unsigned char *Out, const unsigned char *Props, unsigned int PropsBytes)
{
  // daffd814-6eba-4d8c-8a91-bc9bbf4aa301 按 ToUUID 的字节序
  static const unsigned char Uuid[16] = { 0x14, 0xD8, 0xFF, 0xDA, 0xBA, 0x6E, 0x8C, 0x4D,
                                          0x8A, 0x91, 0xBC, 0x9B, 0xBF, 0x4A, 0xA3, 0x01 };
  unsigned int N = 12u;

  N += DsdPutArg(Out + N, 2u, Uuid, 16u);
  N += DsdPutArg(Out + N, 3u, Props, PropsBytes);
  Out[0] = 0x41; Out[1] = 0x65; Out[2] = 0x6F; Out[3] = 0x42;   // 'BoeA' 的小端字节
  Out[4] = (unsigned char)N; Out[5] = (unsigned char)(N >> 8); Out[6] = 0; Out[7] = 0;
  Out[8] = 2; Out[9] = 0; Out[10] = 0; Out[11] = 0;
  return N;
}

// HRXA 的 _DSD：rockchip,dma = 字符串 Dma（带结尾 0），rockchip,rx = 类型 RxType、长度 RxLen、取值 RxValue
static unsigned int
DsdHrxa (unsigned char *Out, const char *Dma, unsigned int RxType, unsigned int RxLen, unsigned long long RxValue)
{
  unsigned char Val[32];
  unsigned char Props[192];
  unsigned int  P = 0u;

  P += DsdPutProp(Props + P, "rockchip,dma", Val, DsdPutStr(Val, Dma));
  P += DsdPutProp(Props + P, "rockchip,rx", Val, DsdPutNum(Val, RxType, RxValue, RxLen));
  return DsdBuild(Out, Props, P);
}

static void
TestAudioDsd (void)
{
  unsigned char  B[512];
  unsigned char  Val[32];
  unsigned char  Props[256];
  unsigned int   N;
  unsigned int   P;
  unsigned int   T;
  AUD_DSD_RESULT R;

  Section("audio dsd");
  Check(strcmp(AUD_DSD_DMA_NAME, "DMA2") == 0 && AUD_DSD_RX_REQUEST_MAX == 32u,
        "rockchip,dma must be \"DMA2\", rockchip,rx below 32 (PL330_MAX_PERI)");

  // 开发板实测：HRXA 的 _DSD（Package (2) { "rockchip,dma", "DMA2" }、Package (2) { "rockchip,rx", 21 }），
  // ACPI.sys 交来的 rockchip,rx 为 type 0, length 8。总长 98、rx 的值在偏移 86（脚本按
  // ACPI_METHOD_ARGUMENT_LENGTH 算出）
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  Check(N == 98u, "board _DSD buffer (8-byte integer 21, \"DMA2\") is 98 bytes (got %u)", N);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_OK && strcmp(R.DmaName, "DMA2") == 0 && R.RxRequest == 21u &&
        R.RxBytes == 8u && R.HaveDma == 1u && R.HaveRx == 1u,
        "board _DSD buffer is accepted: dma \"%s\", rx %u from an %u-byte integer (why %u)",
        R.DmaName, R.RxRequest, R.RxBytes, R.Why);
  Check(AudCalcParseDsd(B, N + 16u, &R) == AUD_DSD_OK && R.RxRequest == 21u,
        "a buffer allocated larger than the header length is parsed up to the length");

  // 4 字节整数（V1 结构的 ACPI_METHOD_SET_ARGUMENT_INTEGER 写法）
  N = DsdHrxa(B, "DMA2", 0u, 4u, 21ull);
  Check(N == 94u && AudCalcParseDsd(B, N, &R) == AUD_DSD_OK && R.RxRequest == 21u && R.RxBytes == 4u,
        "4-byte integer 21 is accepted (buffer %u bytes, rx %u, %u bytes)", N, R.RxRequest, R.RxBytes);

  // 8 字节整数超出 32 位：写出原值拒绝
  N = DsdHrxa(B, "DMA2", 0u, 8u, 0x100000015ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_TOO_WIDE && R.Raw == 0x100000015ull && R.Offset == 86u &&
        R.Type == 0u && R.Length == 8u,
        "8-byte integer 0x100000015 -> too wide, raw 0x%llX at offset %u (type %u, length %u)",
        R.Raw, R.Offset, R.Type, R.Length);

  // 类型不符：ACPI_METHOD_ARGUMENT_* 的其余四个取值（STRING 1、BUFFER 2、PACKAGE 3、PACKAGE_EX 4）
  for (T = 1u; T <= 4u; T++) {
    N = DsdHrxa(B, "DMA2", T, 8u, 21ull);
    Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_NOT_INTEGER && R.Type == T && R.Length == 8u,
          "rockchip,rx of type %u (length 8) -> not an integer", T);
  }
  // 整数但长度不是 4 或 8
  N = DsdHrxa(B, "DMA2", 0u, 2u, 21ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_NOT_INTEGER && R.Type == 0u && R.Length == 2u,
        "rockchip,rx integer of length 2 -> not an integer");

  // 范围：31 收，32 与 0xFFFFFFFF 拒（4 字节的 0xFFFFFFFF 不超出 32 位，按范围拒）
  N = DsdHrxa(B, "DMA2", 0u, 8u, 31ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_OK && R.RxRequest == 31u, "rockchip,rx 31 is accepted");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 32ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_OUT_OF_RANGE && R.Raw == 32ull, "rockchip,rx 32 -> out of range");
  N = DsdHrxa(B, "DMA2", 0u, 4u, 0xFFFFFFFFull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_OUT_OF_RANGE && R.Raw == 0xFFFFFFFFull,
        "4-byte rockchip,rx 0xFFFFFFFF -> out of range (fits 32 bits)");

  // rockchip,dma
  N = DsdHrxa(B, "DMA1", 0u, 8u, 21ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_DMA && strcmp(R.DmaName, "DMA1") == 0 && R.Length == 5u,
        "rockchip,dma \"DMA1\" -> refused, the value is kept for the log (\"%s\")", R.DmaName);
  P = DsdPutProp(Props, "rockchip,dma", Val, DsdPutArg(Val, 1u, "DMA2", 4u));
  P += DsdPutProp(Props + P, "rockchip,rx", Val, DsdPutNum(Val, 0u, 21ull, 8u));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_DMA && R.Length == 4u,
        "rockchip,dma \"DMA2\" without the terminating 0 (length 4) -> refused");
  P = DsdPutProp(Props, "rockchip,dma", Val, DsdPutNum(Val, 0u, 2ull, 8u));
  P += DsdPutProp(Props + P, "rockchip,rx", Val, DsdPutNum(Val, 0u, 21ull, 8u));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_DMA && R.Type == 0u && R.DmaName[0] == 0,
        "rockchip,dma as an integer -> refused (type 0, empty name)");

  // 键缺失、未知键、键的次序与重复
  P = DsdPutProp(Props, "rockchip,dma", Val, DsdPutStr(Val, "DMA2"));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_KEY_MISSING && R.HaveDma == 1u && R.HaveRx == 0u,
        "only rockchip,dma -> key missing (rockchip,rx)");
  P = DsdPutProp(Props, "rockchip,rx", Val, DsdPutNum(Val, 0u, 21ull, 8u));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_KEY_MISSING && R.HaveDma == 0u && R.HaveRx == 1u,
        "only rockchip,rx -> key missing (rockchip,dma)");
  P = DsdPutProp(Props, "rockchip,rx", Val, DsdPutNum(Val, 0u, 21ull, 8u));
  P += DsdPutProp(Props + P, "rockchip,tplg", Val, DsdPutStr(Val, "i2s-jack"));
  P += DsdPutProp(Props + P, "rockchip,dma", Val, DsdPutStr(Val, "DMA2"));
  P += DsdPutProp(Props + P, "rockchip,rx", Val, DsdPutNum(Val, 0u, 5ull, 8u));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_OK && R.RxRequest == 21u,
        "rx before dma, an unknown key, and a repeated rx: accepted, the first rx (21) wins (got %u)", R.RxRequest);

  // 属性包成员的形状：键不带结尾 0；成员不是包
  P = DsdPutProp(Props, "rockchip,dma", Val, DsdPutStr(Val, "DMA2"));
  {
    unsigned char Tmp[64];
    unsigned int  K = DsdPutArg(Tmp, 1u, "rockchip,rx", 11u);
    K += DsdPutNum(Tmp + K, 0u, 21ull, 8u);
    P += DsdPutArg(Props + P, 3u, Tmp, K);
  }
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_ENTRY && R.Type == 1u && R.Length == 11u,
        "key \"rockchip,rx\" without the terminating 0 -> malformed entry (type %u, length %u)", R.Type, R.Length);
  P = DsdPutStr(Props, "rockchip,dma");
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_ENTRY && R.Offset == 36u && R.Type == 1u,
        "a bare string in the property package -> malformed entry at offset %u", R.Offset);

  // 头、个数、UUID 与属性包
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  Check(AudCalcParseDsd(B, 8u, &R) == AUD_DSD_BAD_HEADER, "an 8-byte buffer -> bad header");
  Check(AudCalcParseDsd(B, N - 1u, &R) == AUD_DSD_BAD_HEADER && R.Length == 98u,
        "header length 98 larger than the 97-byte buffer -> bad header");
  B[0] = 0x42;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_HEADER && R.Type == 0x426F6542u,
        "signature 0x426F6542 (not 'BoeA') -> bad header");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  B[8] = 3;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_COUNT && R.Length == 3u, "Count 3 -> bad count");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  B[16] ^= 0xFFu;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_UUID && R.Offset == 12u, "UUID byte changed -> bad UUID at offset 12");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  B[32] = 2;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_PACKAGE && R.Offset == 32u && R.Type == 2u,
        "second argument of type 2 (buffer) -> bad package at offset 32");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  B[34] = 63;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_PACKAGE && R.Length == 63u,
        "package length 63 runs past the 98-byte buffer -> bad package");
}

// =====================================================================================================================
// 输入电平的统计与判读（hdmirxaud/aud_calc.h 的 AudCalcLevelScan、AudCalcLevelWindowDue、AudCalcLevelWindowMs、
// AudCalcLevelVerdict 与短时接收自检的常量，节名 audio level）。输入：
//   - 开发板实测：信号源 1920x1080p60，采集驱动读到 valid yes、48000 Hz；wasrec 录到的每一秒 frames 48000、
//     peak -inf dBFS（全零）。按原样输入 1 秒 48000 帧 × 2 声道全 0（192 000 字节），并按录音流的 DMA 周期
//     512 字节分 375 次统计（第 375 次窗口满）；
//   - 边界（设想值）：-32768、32767、1、-1 各一个样本；不足一帧的尾巴；
//   - 设想值：100 帧，左声道 (i mod 10) × 1000 − 5000、右声道 0（非零 90 个、峰值 5000）。
// 期望值由取值直接数出，写在各条 Check 的说明里。
// =====================================================================================================================
static void
TestAudioLevel (void)
{
  static int16_t Pcm[48000u * 2u];          // 1 秒 48 kHz 立体声 16 位（开发板实测的全零秒）
  int16_t        B[8];
  unsigned int   Nz;
  unsigned int   Pk;
  unsigned int   Sm;
  unsigned int   I;
  unsigned long long Win;
  int            DueAt;

  Section("audio level");

  // 报告的布局：内核一侧以 C_ASSERT 核对同一个值（aud_stream.c），这里锁住本模块填写的字段
  Check(sizeof(HRX_AUDIO_LEVEL_MSG) == HRX_AUDIO_LEVEL_BYTES && HRX_AUDIO_LEVEL_BYTES == 48u,
        "HRX_AUDIO_LEVEL_MSG is 48 bytes (twelve 32-bit fields)");
  Check(HRX_AUDIO_MSG_TYPE_LEVEL == 3u && HRX_AUDIO_LEVEL_SRC_STREAM == 1u && HRX_AUDIO_LEVEL_SRC_PROBE == 2u,
        "level report type 3, source 1 = stream, 2 = probe");

  // 开发板实测：48000 Hz 的全零一秒
  memset(Pcm, 0, sizeof(Pcm));
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(Pcm, (unsigned int)sizeof(Pcm), &Nz, &Pk, &Sm);
  Check(Nz == 0u && Pk == 0u && Sm == 96000u,
        "board: 1 s at 48000 Hz, 48000 frames x 2 channels all zero -> nonzero 0, peak 0, samples 96000 (got %u, %u, %u)",
        Nz, Pk, Sm);
  Check(AudCalcLevelVerdict(1u, 0u, Sm, Nz, Nz) == AUD_LEVEL_RX_SILENT,
        "board: stream with the ring all zero -> digital silence from the receiver");
  // 同一秒按 DMA 周期 512 字节分次统计：第 375 次（192000 字节）窗口满，之前不满
  Nz = 0u; Pk = 0u; Sm = 0u; Win = 0ull; DueAt = -1;
  for (I = 0u; I < 375u; I++) {
    AudCalcLevelScan((const unsigned char *)Pcm + I * 512u, 512u, &Nz, &Pk, &Sm);
    Win += 512u;
    if (DueAt < 0 && AudCalcLevelWindowDue(Win, 48000u, 4u)) {
      DueAt = (int)I + 1;
    }
  }
  Check(DueAt == 375 && Sm == 96000u && Nz == 0u && AudCalcLevelWindowMs(Win, 48000u, 4u) == 1000u,
        "board: 512-byte DMA periods at 48000 Hz settle on period 375 (got %d), 96000 samples, 1000 ms", DueAt);
  Check(AudCalcLevelWindowDue(191996ull, 48000u, 4u) == 0u && AudCalcLevelWindowDue(192000ull, 48000u, 4u) == 1u,
        "48000 Hz window: 191996 bytes not yet, 192000 bytes due");

  // 边界：-32768 记 32768；32767；1；-1 的绝对值 1
  memset(B, 0, sizeof(B));
  B[0] = (int16_t)-32768;
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 4u, &Nz, &Pk, &Sm);
  Check(Nz == 1u && Pk == 32768u && Sm == 2u, "sample -32768 -> nonzero 1, peak 32768 (got %u, %u)", Nz, Pk);
  B[0] = 0; B[1] = 32767;
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 4u, &Nz, &Pk, &Sm);
  Check(Nz == 1u && Pk == 32767u, "sample 32767 (right channel) -> nonzero 1, peak 32767 (got %u, %u)", Nz, Pk);
  B[0] = 1; B[1] = 0;
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 4u, &Nz, &Pk, &Sm);
  Check(Nz == 1u && Pk == 1u, "sample 1 -> nonzero 1, peak 1");
  B[0] = -1; B[1] = 1;
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 4u, &Nz, &Pk, &Sm);
  Check(Nz == 2u && Pk == 1u, "samples -1 and 1 -> nonzero 2, peak 1");
  // 累加：峰值保留较大者，计数与样本数相加；不足一帧的尾巴（6 字节 = 1 帧 + 2 字节）不计
  B[0] = (int16_t)-32768; B[1] = 0; B[2] = 5; B[3] = 0;
  Nz = 3u; Pk = 100u; Sm = 10u;
  AudCalcLevelScan(B, 6u, &Nz, &Pk, &Sm);
  Check(Nz == 4u && Pk == 32768u && Sm == 12u,
        "accumulate: 6 bytes count 1 frame (the 2-byte tail is ignored), nonzero 3+1, peak max(100, 32768), samples 10+2");
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 0u, &Nz, &Pk, &Sm);
  Check(Nz == 0u && Pk == 0u && Sm == 0u, "0 bytes -> nothing counted");

  // 设想值：100 帧的一段，左声道 (i mod 10) x 1000 - 5000，右声道 0
  for (I = 0u; I < 100u; I++) {
    Pcm[2u * I] = (int16_t)((int)(I % 10u) * 1000 - 5000);
    Pcm[2u * I + 1u] = 0;
  }
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(Pcm, 400u, &Nz, &Pk, &Sm);
  Check(Nz == 90u && Pk == 5000u && Sm == 200u,
        "100 frames, left (i mod 10) x 1000 - 5000, right 0 -> nonzero 90, peak 5000, samples 200 (got %u, %u, %u)",
        Nz, Pk, Sm);

  // 窗口：44100 Hz 176400 字节为 1000 ms，少 4 字节为 999 ms（向下取整）；32000 Hz 128000 字节满；
  // 采样率或帧长为 0 不结算、0 ms
  Check(AudCalcLevelWindowDue(176400ull, 44100u, 4u) == 1u && AudCalcLevelWindowMs(176400ull, 44100u, 4u) == 1000u,
        "44100 Hz: 176400 bytes is due, 1000 ms");
  Check(AudCalcLevelWindowDue(176396ull, 44100u, 4u) == 0u && AudCalcLevelWindowMs(176396ull, 44100u, 4u) == 999u,
        "44100 Hz: 176396 bytes not due, 999 ms (floor)");
  Check(AudCalcLevelWindowDue(128000ull, 32000u, 4u) == 1u && AudCalcLevelWindowMs(128000ull, 32000u, 4u) == 1000u,
        "32000 Hz: 128000 bytes is due, 1000 ms");
  Check(AudCalcLevelWindowDue(192000ull, 0u, 4u) == 0u && AudCalcLevelWindowDue(192000ull, 48000u, 0u) == 0u &&
        AudCalcLevelWindowMs(192000ull, 0u, 4u) == 0u, "rate 0 or frame size 0 -> never due, 0 ms (guarded)");
  Check(AudCalcLevelWindowMs(192000ull * 5000000ull, 48000u, 4u) == 0xFFFFFFFFu,
        "5e6 s of bytes -> ms capped at 0xFFFFFFFF");

  // 判读：录音流的四种与自检
  Check(AudCalcLevelVerdict(1u, 1u, 0u, 0u, 0u) == AUD_LEVEL_SILENCE_CLOCK &&
        AudCalcLevelVerdict(1u, 1u, 96000u, 5u, 5u) == AUD_LEVEL_SILENCE_CLOCK,
        "silence clock -> silence clock whatever the counters say");
  Check(AudCalcLevelVerdict(1u, 0u, 96000u, 90u, 0u) == AUD_LEVEL_DRIVER_ZEROED,
        "stream: ring nonzero 90, packets nonzero 0 -> the driver zeroed the data");
  Check(AudCalcLevelVerdict(1u, 0u, 96000u, 90u, 90u) == AUD_LEVEL_SOUND, "stream: ring and packets nonzero -> sound");
  Check(AudCalcLevelVerdict(1u, 0u, 0u, 0u, 0u) == AUD_LEVEL_NO_SAMPLES, "0 samples -> no samples");
  Check(AudCalcLevelVerdict(0u, 0u, 9600u, 90u, 0u) == AUD_LEVEL_SOUND,
        "probe: ring nonzero (packets are not counted) -> sound");
  Check(AudCalcLevelVerdict(0u, 0u, 9600u, 0u, 0u) == AUD_LEVEL_RX_SILENT, "probe: ring all zero -> receiver silence");
  Check(AUD_LEVEL_NONE != AUD_LEVEL_SILENCE_CLOCK && AUD_LEVEL_NONE != AUD_LEVEL_SOUND,
        "the 'no verdict yet' value differs from every verdict, so a new stream's first report is always logged");

  // 短时接收自检的缓冲：周期 32 字节的倍数且整除缓冲（pl330dma 的要求）；装得下 48 kHz 的 300 ms
  // （开始接收的 50 ms + 统计 100 ms，再留同样长的线程晚到）
  Check(AUD_PROBE_PERIOD_BYTES % 32u == 0u && AUD_PROBE_BUFFER_BYTES % AUD_PROBE_PERIOD_BYTES == 0u,
        "probe period %u bytes is a multiple of 32 and divides the %u-byte buffer", AUD_PROBE_PERIOD_BYTES,
        AUD_PROBE_BUFFER_BYTES);
  Check(AUD_PROBE_BUFFER_BYTES >= 48000u * 4u * 300u / 1000u && AUD_PROBE_RUN_MS == 100u,
        "probe buffer holds 300 ms at 48000 Hz stereo 16-bit (57600 bytes), run 100 ms");
}

// =====================================================================================================================
// 格式列表跟随输入（hdmirxaud/aud_calc.h 的 AudCalcFormatListTarget、AudCalcFormatListInitial、AudCalcRateIndex、
// AudCalcFormatInList，节名 audio format list）。输入：
//   - 开发板实测：设备启动时的列表（三种、缺省 48000）收到 valid 1、fs 48000；拔插与改分辨率的状态序列
//     generation 1 valid 1 fs 48000 → 2 valid 0 fs 0 → 3 valid 1 fs 48000 → 4 valid 0 fs 0 → 5 valid 1 fs 48000
//     （testing.md 的 audio ep packets 一节同一序列）；
//   - 设想值：44100、32000 与表外的 96000、0；缺省不在掩码里的异常记录。
// =====================================================================================================================
static void
TestAudioFormatList (void)
{
  // 开发板实测的拔插序列，每行是一条状态消息的（Valid, SampleRate）
  static const unsigned int kSeq[5][2] = { { 1u, 48000u }, { 0u, 0u }, { 1u, 48000u }, { 0u, 0u }, { 1u, 48000u } };
  AUD_FORMAT_LIST Cur;
  AUD_FORMAT_LIST Tgt;
  unsigned int    Changes;
  unsigned int    I;

  Section("audio format list");

  Check(AudCalcRateIndex(48000u) == 0u && AudCalcRateIndex(44100u) == 1u && AudCalcRateIndex(32000u) == 2u,
        "rate index follows the table order 48000, 44100, 32000");
  Check(AudCalcRateIndex(96000u) == AUD_FORMAT_RATE_COUNT && AudCalcRateIndex(0u) == AUD_FORMAT_RATE_COUNT,
        "96000 and 0 are not in the table");
  AudCalcFormatListInitial(&Cur);
  Check(Cur.Mask == 0x7u && Cur.DefaultRate == 48000u && AUD_FORMAT_MASK_ALL == 0x7u,
        "device start: all three rates, default 48000");

  // 开发板实测：启动时的列表收到 valid 1、fs 48000 -> 只有 48000、缺省 48000
  Check(AudCalcFormatListTarget(1u, 48000u, &Cur, &Tgt) == 1u && Tgt.Mask == 0x1u && Tgt.DefaultRate == 48000u,
        "board: valid 1, fs 48000 on the start list -> change to 48000 only, default 48000 (mask 0x%X)", Tgt.Mask);
  Cur = Tgt;
  Check(AudCalcFormatListTarget(1u, 48000u, &Cur, &Tgt) == 0u && Tgt.Mask == 0x1u,
        "the same status again -> no change");
  Check(AudCalcFormatListTarget(0u, 0u, &Cur, &Tgt) == 0u && Tgt.Mask == 0x1u && Tgt.DefaultRate == 48000u,
        "board: valid 0, fs 0 (cable out) -> the list stays 48000 only");
  // 开发板实测的拔插序列：从启动时的列表起，五条状态只改一次
  AudCalcFormatListInitial(&Cur);
  Changes = 0u;
  for (I = 0u; I < 5u; I++) {
    Changes += AudCalcFormatListTarget(kSeq[I][0], kSeq[I][1], &Cur, &Tgt);
    Cur = Tgt;
  }
  Check(Changes == 1u && Cur.Mask == 0x1u && Cur.DefaultRate == 48000u,
        "board: generations 1..5 (valid 1/0/1/0/1 at 48000) change the list once, end 48000 only (changes %u)",
        Changes);

  // 设想值：换到 44100、32000；表外与 0 不动
  Check(AudCalcFormatListTarget(1u, 44100u, &Cur, &Tgt) == 1u && Tgt.Mask == 0x2u && Tgt.DefaultRate == 44100u,
        "valid 1, fs 44100 on the 48000-only list -> 44100 only, default 44100");
  Cur = Tgt;
  Check(AudCalcFormatListTarget(1u, 32000u, &Cur, &Tgt) == 1u && Tgt.Mask == 0x4u && Tgt.DefaultRate == 32000u,
        "valid 1, fs 32000 -> 32000 only, default 32000");
  Cur = Tgt;
  Check(AudCalcFormatListTarget(1u, 96000u, &Cur, &Tgt) == 0u && Tgt.Mask == 0x4u && Tgt.DefaultRate == 32000u,
        "valid 1, fs 96000 (not in the table) -> the list stays");
  Check(AudCalcFormatListTarget(1u, 0u, &Cur, &Tgt) == 0u && Tgt.Mask == 0x4u, "valid 1, fs 0 -> the list stays");
  Cur.Mask = 0x1u; Cur.DefaultRate = 44100u;
  Check(AudCalcFormatListTarget(1u, 48000u, &Cur, &Tgt) == 1u && Tgt.Mask == 0x1u && Tgt.DefaultRate == 48000u,
        "mask already 48000 only but default 44100 -> change (the default is part of the target)");

  // 引脚格式核对：只接受当前列表里的 PCM 2 声道 16 位
  Check(AudCalcFormatInList(0x1u, 48000u, 16u, 2u) == 1 && AudCalcFormatInList(0x1u, 44100u, 16u, 2u) == 0,
        "list 48000 only: 48000 accepted, 44100 refused");
  Check(AudCalcFormatInList(0x1u, 48000u, 24u, 2u) == 0 && AudCalcFormatInList(0x1u, 48000u, 16u, 1u) == 0,
        "list 48000 only: 24-bit or mono refused");
  Check(AudCalcFormatInList(0x7u, 32000u, 16u, 2u) == 1 && AudCalcFormatInList(0x7u, 96000u, 16u, 2u) == 0 &&
        AudCalcFormatInList(0x0u, 48000u, 16u, 2u) == 0 && AudCalcFormatInList(0x7u, 0u, 0u, 0u) == 0,
        "start list: 32000 accepted; 96000, an empty list and the unspecified 0/0/0 refused");
}

// =====================================================================================================================
// 上下文清理回调的 IRQL 约定（hdmirxaud/aud_calc.h 的 AudCalcCleanupMayTearDown，节名 audio cleanup）：
//   这个回调登记为设备对象的 EvtCleanupCallback，只在 PnP 移除与驱动卸载两条 PASSIVE 路径上被框架调用，
//   因此它在 PASSIVE 上做日志收尾、不按 IRQL 分支（设计见 docs/hdmi-rx/capture/audio/design.md 的"输入音频
//   驱动"一节与 hdmirxaud/aud_driver.c 的 AudEvtContextCleanup）。
//   输入两类：
//   - 判据：PASSIVE_LEVEL（0）、APC_LEVEL（1）、DISPATCH_LEVEL（2）、CLOCK_LEVEL（13）与 255；
//   - 源码：hdmirxaud\aud_driver.c 里的 AudEvtContextCleanup 函数体（注释与预处理行清空之后），核对它不再
//     按 IRQL 分支跳过收尾，并且两条收尾调用都在。
// =====================================================================================================================
static void
TestAudioCleanup (void)
{
  char      *text;
  char      *body;
  char      *end;
  char      *open;
  char      *p;
  long       size = 0;
  int        depth;
  int        skipped;
  char       root[512];
  char       path[600];
  char      *sep;
  size_t     i;

  Section("audio cleanup");

  // 判据：只有 PASSIVE 允许做收尾（等待 + 文件 I/O）；APC、DISPATCH、CLOCK 与中断级都不允许
  Check(AUD_CLEANUP_IRQL_PASSIVE == 0u && AUD_CLEANUP_IRQL_DISPATCH == 2u,
        "the predicate names the same levels as wdm.h (PASSIVE_LEVEL 0, DISPATCH_LEVEL 2)");
  Check(AudCalcCleanupMayTearDown(AUD_CLEANUP_IRQL_PASSIVE) == 1u,
        "PASSIVE_LEVEL lets the cleanup run the log teardown");
  Check(AudCalcCleanupMayTearDown(1u) == 0u && AudCalcCleanupMayTearDown(AUD_CLEANUP_IRQL_DISPATCH) == 0u &&
        AudCalcCleanupMayTearDown(13u) == 0u && AudCalcCleanupMayTearDown(255u) == 0u,
        "APC_LEVEL 1, DISPATCH_LEVEL 2, CLOCK_LEVEL 13 and 255 do not (the assertion fires instead of a silent skip)");

  // 源码：由 __FILE__ 推出仓库根（run-hrx.ps1 以绝对路径编译本文件），读 hdmirxaud\aud_driver.c
  snprintf(root, sizeof(root), "%s", __FILE__);
  sep = strrchr(root, '\\');
  if (sep != NULL) {
    *sep = '\0';
    sep = strrchr(root, '\\');
  }
  if (sep == NULL) {
    Check(0, "cannot derive the repository root from __FILE__ (%s); compile with an absolute path", __FILE__);
    return;
  }
  sep[1] = '\0';
  snprintf(path, sizeof(path), "%shdmirxaud\\aud_driver.c", root);
  text = AudEpReadFile(path, &size);
  Check(text != NULL && size > 0, "%s is readable (%ld bytes)", path, size);
  if (text == NULL) {
    return;
  }
  HrxScanBlankComments(text);                 /* 注释与预处理行清空：只看代码 */

  // 函数体：取文件里最后一次出现的签名（前向声明在前、定义在后），之后的第一个 { 就是函数体
  body = NULL;
  for (p = strstr(text, "AudEvtContextCleanup(WDFOBJECT Device)"); p != NULL;
       p = strstr(p + 1, "AudEvtContextCleanup(WDFOBJECT Device)")) {
    body = p;
  }
  open = (body != NULL) ? strchr(body, '{') : NULL;
  Check(body != NULL && open != NULL && (open - body) < 64,
        "AudEvtContextCleanup(WDFOBJECT Device) is in the file");
  if (body == NULL || open == NULL) {
    free(text);
    return;
  }
  depth = 0;
  end = NULL;
  for (p = open; *p != '\0'; p++) {
    if (*p == '{') {
      depth++;
    } else if (*p == '}') {
      depth--;
      if (depth == 0) {
        end = p;
        break;
      }
    }
  }
  Check(end != NULL && (size_t)(end - open) > 40u, "its body is a balanced block (%ld bytes)",
        (long)((end != NULL) ? (end - open) : 0L));
  if (end == NULL) {
    free(text);
    return;
  }
  *end = '\0';
  body = open;

  // 两条收尾都在（日志收尾要等工作项出队并做文件 I/O，之后停文件 I/O）
  Check(strstr(body, "AudLogDetachDevice()") != NULL && strstr(body, "AudLogStopFile(0)") != NULL,
        "the body calls AudLogDetachDevice() and AudLogStopFile(0) unconditionally");
  // 不再按 IRQL 分支跳过收尾：旧写法是 "if (KeGetCurrentIrql() == PASSIVE_LEVEL) { ... }"
  Check(strstr(body, "KeGetCurrentIrql() ==") == NULL,
        "no 'KeGetCurrentIrql() == ...' gate that would skip the teardown on another IRQL");
  // 约定由断言钉住：判据函数与读数的写法都在
  skipped = (strstr(body, "NT_ASSERT(AudCalcCleanupMayTearDown") != NULL) ? 1 : 0;
  Check(skipped == 1, "the PASSIVE-only convention is pinned by NT_ASSERT(AudCalcCleanupMayTearDown(...))");
  // 收尾之前先写一行（judged by the ring/file split: the line has to be written before the file is closed）
  p = strstr(body, "AudLogLine(");
  Check(p != NULL && p < strstr(body, "AudLogDetachDevice()"),
        "the line about this last-resort teardown is written before the log is detached (otherwise it never reaches the file)");

  // 三个计数器各出现一次，确认上面的判据落在这个函数体上而不是同一个文件里的别处
  for (i = 0u, skipped = 0; (p = strstr(body, "AudLogDetachDevice()")) != NULL; i++) {
    if (i > 8u) {
      break;
    }
    skipped++;
    body = p + 1;
  }
  Check(skipped == 1, "AudLogDetachDevice() appears exactly once in the body (%d)", skipped);

  free(text);
}

int
main (void)
{
  int s;

  TestConstants();
  TestSwitches();
  TestSwitchEnable();
  TestElapsedMs();
  TestReadyVerdict();
  TestFrameJudge();
  TestPinRate();
  TestReadyLayout();
  TestRealCrs();
  TestFailures();
  TestFiveVPolling();
  TestIgnored();
  TestBlockTable();
  TestSnapshotTable();
  TestDecodeArmbian();
  TestDecodeWindows();
  TestPowerGate();
  TestAccessGate();
  TestPowerOnPlan();
  TestPowerOffPlan();
  TestDdcResetPlan();
  TestPowerRun();
  TestPhyPlan();
  TestHpdDdcSchedule();
  TestDiagLayout();
  TestDiagRejectKeys();
  TestDiagInput();
  TestDiagReject();
  TestFiveVDebounce();
  TestFiveVPin();
  TestEdidSequence();
  TestEdidCompare();
  TestHpdUpdateBits();
  TestPowerProvided();
  TestDdcPins();
  TestDdcLines();
  TestEdid();
  TestSignalLock();
  TestSignalTiming();
  TestSignalColor();
  TestSignalTimingValid();
  TestSignalUnsupported();
  TestSignalSource();
  TestSignalCrossCheck();
  TestSignalState();
  TestSignalWait();
  TestSignalLocked();
  TestSignalThread();
  TestSignalExit();
  TestTeardown();
  TestTeardownWaits();
  TestSignalCompare();
  TestSignalCommit();
  TestSignalPhyFail();
  TestSignalCounters();
  TestSignalEventRing();
  TestDebugTimer();
  TestFrameLayout();
  TestBufferRing();
  TestDmaConfigWords();
  TestConv();
  TestFilterModes();
  TestPinDecisions();
  TestDmaStartFence();
  TestDiagSignal();
  TestStdProps();
  TestStageTimingHist();
  TestCpuPick();
  TestConvNeon();
  TestConvBands();
  TestConvPoolStop();
  TestPinKickDrain();
  TestAudioFs();
  TestAudioPll();
  TestAudioPlan();
  TestAudioTune();
  TestAudioMsg();
  TestAudioEp();
  TestAudioPrepare();
  TestAudioDsd();
  TestAudioEpPackets();
  TestAudioLevel();
  TestAudioFormatList();
  TestAudioCleanup();
  Section(NULL);

  printf("\n=== summary\n");
  for (s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
    return gFail;
  }
  printf("RESULT: PASS\n");
  return 0;
}
