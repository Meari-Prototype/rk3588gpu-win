// 文档：TST-HOST-KMD
// hosttest_core.c：第 1 段纯逻辑库的主机自测——H3 页表属性与锁定区（mcupt.c）、KMD-MEM-VM vamap（区间树、分配器）、KMD-SCH-RING jobseq；KMD-MEM-ALLOC surfdesc（header-only）；
//   KMD-PWR-CLK gpuclk（header-only）；DSP-SCAN-PORT0 disponce（dispout_calc.c 的启动标记匹配与开关判定）；
//   DSP-PRES-BLT present（dispout_calc.c 的 Present 分类）；DSP-PRES-BLT blt（Blt / ColorFill 的矩形核对、行拷贝与填充）；
//   KMD-DIAG-KLOG logring（日志环的模拟）：logring.h 的落盘阈值判断、overwritten 记号行、环大小与一块的大小。
//   KMD-RCV-ENG enggreset（engreset_calc.c）：单引擎复位的判定——回成功/失败的条件、LastAbortedFenceId、受害组；
//       另含收尾与计数判定、挂起等待收尾判定。
//   KMD-DIAG-ETW diaginfo（header-only diaginfo.h）：CollectDiagnosticInfo 的分桶/说明字符串、类型与长度边界。
//   KMD-RCV-DET jobtimeout（header-only jobtimeout.h）：作业超时的续期判定（整组还有没有能运行的队列）与挂起恢复后的截止时间。
//   KMD-DIAG-DESC escabi（header-only rk3588gpu_wddm.h）：信封 ABI 的受理规则——发 abi 4 的调用方，哪些码仍
//       受理、0xE01 按调用方版本回 1048 或 1064 字节。
//   KMD-DIAG-DESC allocacct（header-only rk3588gpu_wddm.h）：分配计数记到哪个进程——建 / 毁按归属进程、开 / 关按本次
//       调用；归属进程先退出时销毁不计。
//   DSP-PRES-BLT pblt（dispout_calc.c）：呈现 GPU 拷贝的契约与纯函数——核用户态的登记、选红蓝交换模板、算每个子
//       矩形的参数块与工作组数、编码 REQ_RESOURCE / MOV48 / MOV32 / CALL。
//   KMD-MEM-PT resvlink（header-only resvlink.h）：页表预留区链接位在 Level 2 / 3 更新时的判定，按开发板实测的销毁再重建顺序回放。
//   KMD-MEM-PT resvlink groups（同一头文件）：预留区脱链与页错误时对在槽组的处理——进程退出脱链时没有在途作业的组挂起离槽、
//       不判出错；有在途作业的组留槽，真页错误仍判 FATAL_FAULT；预留区已不可达时一个都不挂起。
//   KMD-MEM-PT resvlink unlink order（同一头文件）：脱链处理排在写无效项之前，挂起时固件写回的 tiler 堆上下文落在映射里；按开发板
//       三次蓝屏的页错误地址（0x2110c0、0x211080、0x211000）回放。
//   KMD-MEM-PT resvlink swap gate（同一头文件）：调度器换出在槽组要求预留区可达；按开发板 8 个组在 6 个槽上 235 ms 里换出 28 次回放。
//   KMD-MEM-PT dma page fault report（hwq_calc.c 的 RkgDmaFaultPlan）：软件调度下找不到肇事作业的页错误不发 DMA_PAGE_FAULTED
//       （带 FENCE_INVALID 时系统判 0x119 子类型 0xD）；按开发板实测的载荷与系统反汇编的判定核对。
//   KMD-UAPI-SPRIV submitclass（dispout_calc.c）：提交路径对呈现包的四类分法——空包、用户态普通提交、内核写的呈现
//       记录、分类即拒绝；输入取开发板实测的真实取值（dwm 的 Present 空包与用户态普通提交）。
//   KMD-MEM-ALLOC allocseg（dispout_calc.c）：分配放哪个段的纯函数（主表面 / 可显示候选 / 普通 / 开关为 0）与直接翻转的
//       段门槛（200 MB，含硬件光标扣掉 64 KiB 的边界）。
//   KMD-MEM-SCAN apertureseg（dispout_calc.c）：vop_mmu 就绪后的光圈段——段描述（基址 = 光圈 IOVA、1 GiB、DirectFlip、只报
//       一个段与未就绪的 256 MiB 逐字段对照）、分配上报表的第二张表、直接翻转 / 可显示能力位的就绪判据，
//       输入含开发板原文的 4K 交接几何与 1080p 读数。
//   DSP-PRES-IFLIP flipalloc（dispout_calc.c）：翻页按分配记录核对——分类（主表面 / 可显示 / 其它）、与提交模式
//       比宽高、行距、格式、可显示分配带旋转；记录不可用与记录没填时回"记录不可用"。输入含板上原值。
//   DSP-PRES-IFLIP fliptrace（dispout_calc.c）：翻页诊断的纯函数——记录填充（含拒绝路径、板上 priv 0x21 缓冲与叠加层
//       的层号、窗口）、类别转变判定（NONE/主表面/可显示/其它，按源与层分别判；直接翻转发生 = 层 0 主表面 → 可显示
//       分配或叠加层出现可显示分配）、转储分类名、停设备 "disp flip counts" 行的取值与格名。
//   KMD-HIB-GSUSP pwrsave（pwrsave_calc.c）：断电前挂起全部在槽组的逐槽判定。
//   KMD-HIB-GSUSP psengine（pwrsave_calc.c）：引擎挂起与恢复的状态转移表（可用 / 已挂起 / 故障 / 停止 / 复位中与非法边）
//       与"已挂起时到达提交"的去向（只入队、不就地推入、不报错）。
//   KMD-HIB-WARM pswarm（pwrsave_calc.c）：D3 走温路径还是冷路径——ActionType 0~8、引擎状态、HwState 与开关 WarmPower。
//   KMD-HIB-WARM pwresume（pwrsave_calc.c）：D0 温重启的选路、五个失败步骤的名字与状态码、成功时的保留组数与 VM 数。
//   KMD-HIB-SEGF pwseg（pwrsave_calc.c）：段保留标志的组合判定——两个段的实际取值、四种合法组合、合法的补待机位与非法组合的拒绝。
//   KMD-HIB-CYCLE pscycle（pwrsave_calc.c）：电源循环测试入口的开关与入参判定——OffMs、Mode、PowerCycleTest、HwState 与引擎状态。
//   KMD-HIB-WARM psentry（pwrsave_calc.c）：渲染引擎入口的放行判定——状态与 rundown 两个入参；按温断电 → 温重启、挂起
//       失败回退、冷路径重装三条序列回放，输入取板上的引擎状态与 `0xC0000184` 那次查询。
//   KMD-HIB-CYCLE coldlost（pwrsave_calc.c）：冷路径旧组的冷丢失标志与退役表的上报顺序——组状态、入口、销毁与 DEAD 的
//       判定表；一批退役项先报故障后报完成，输入含板上的组状态 2 与被取消的 fence 307689。
//   KMD-MEM-ALLOC allocprio（header-only rk3588gpu_wddm.h）：建分配时给的初始优先级——主表面与扫描段里的可显示分配
//       HIGH、其余 NORMAL；输入取板上的普通分配、主表面、可显示、修正档与测试分配。
//   KMD-HWS-VER ddiver：接口版本升到 WDDM 2.7 的静态核对——初始化表 1224 -> 1232 只多最后一项、
//       PHYSICALADAPTERCAPS 24 -> 32，QUERYSEGMENT4 的输出与段描述的大小与偏移不变（版本码 0xC004、0x2700 与 DRIVERCAPS
//       不镜像，由驱动的赋值与 C_ASSERT 核对）。
//   KMD-LC-UPG ddilevel（header-only ddilevel.h）：接口级别 27、29、30、31、32 → 接口版本、WDDMVersion、名字；
//       0、0xB004（2.6 的接口版本）、0xD001（2.8 不提供）、28 等不认识的值回 NULL / 0 / "?"。
//   KMD-LC-UPG new DDI slots（header-only ddilevel.h）：2.9 与 3.0 追加的八个槽位的存在性与"挂不挂"（开关
//       NewDdiStubs），级别 27～32 × 开关 0 / 1 / 其它 × 8 个槽位逐格核对；另核硬件翻转队列的五个槽位在 3.0 与
//       3.2 档存在、NewDdiStubs=0 时不在记录桩那一批里（挂实体的判定在 hosttest_hwfq 的 RkgHwfqCalcHook）。
//   KMD-LC-CAPS new query types（header-only ddilevel.h）：2.9～3.2 的查询类型 34～46 的回答方式，33～48 ×
//       级别 27 与 32（另加 0、28～31、33 看引入级别的边界），以及表外的 3、32、47、48、0xFFFFFFFF。
//   KMD-LC-CAPS caps contextless present（header-only ddilevel.h）：DRIVERCAPS 的 MiscCaps.SupportContextlessPresent
//       ——位值（位 0）、起始版本（2.4）与变体门槛（挂了 DxgkDdiPresent 才报），级别 27～32 × 挂 / 不挂 × 五个不认识的
//       级别；输入取 HLK 报这一位为 0 的那一轮（级别 30、WDDMVersion 0x3000）。
//   KMD-LC-CAPS caps cross adapter resource（header-only ddilevel.h）：DRIVERCAPS 的 MemoryManagementCaps.CrossAdapterResource
//       ——位值（位 4）、起始版本（1.3）、用户态查询 22 的位 5，级别 27～32 与五个不认识的级别；输入取 HLK 报
//       SupportCrossAdapterResource 为 0 的那一轮（级别 30、WDDMVersion 0x3000、失败值 0xc0000001）。
//   KMD-LC-UPG feature interface（header-only feature.h）：3.2 特性表的 13 项与 QueryFeatureSupport /
//       QueryFeatureInterface 的判定——特性号 × HwSch 0/1/2 × FeatureProbe 0/1 × AllowExperimental 真假 × 接口版本 0/1/2。
//   KMD-LC-UPG feature probe（header-only feature.h）：系统侧查询的三条路（3.2 特性接口、2.9 起的 qfs、2.7 的 ife）
//       的选路与答复整理——三条路 × 系统允许 / 不允许 / 调用失败，另加板上 HWSCH 的实际答复与接口 2 版 56 / 1 版 48 字节。
//   INS-PKG-FW fwpath（header-only fwpath.h）：固件文件的路径——由服务键 ImagePath 推驱动库目录再拼固件文件名，
//       以及 FirmwarePath 是不是"没有覆盖"（旧缺省路径）的判定；输入取板上的 ImagePath 与本次包所在目录。
//   KMD-HWS-HWQ hwqueues（hwq_calc.c）：硬件上下文与硬件队列的参数判定与队列号分配——上下文私有数据长度 0 /
//       正确 / 短一字节 / 超长 × 字段三种不合格 × 队列数 0～9（上限 8 = CsSlotCount）；队列号分配 0～9 × 上限 8；
//       队列私有数据的四档长度与优先级 / 环长的不合格值；四个建毁 DDI 的名字。私有数据格式是本驱动自己定的
//       （RKG_CTX_PRIV / RKG_HWQ_PRIV），按头文件语义输入设想值。
//   DSP-PROT-OPM qiname（header-only qiname.h）：QueryInterface 的接口名表——板上 22 条接口查询的 GUID 文本
//       按原样输入，逐条查名字、原因与类别（17 个有名字、5 个 unknown）；名表内 17 个 GUID 互不相同、OPM 四个归
//       OPM 类；display mux 第 1 版（板上只问到 v2）也能查到；OPM v1 改一位、全 0 都回 unknown。
//   INS-ACPI-MVID vid-window（视频资源并入 GPU 节点，header-only video_calc.h 与 video_av1_calc.h）：GPU0 _CRS
//       第 8 块内存起的视频窗口识别——按基址查已知窗口表（vdec0 0xFDC38000，长度不小于 0x800；AV1 的两块基址
//       0xFDC70000/0xFDCA0000 视为已知、由 video_av1_calc.h 的识别另行认出）、未知块与长度不足块的序号、
//       重复窗口取第一块；另核 RkgDispCalcWinFromRes 的新规则：内存块多于 7 时前 7 块照常判定，第 8 块起不判
//       不合格，vdec0 排在 Gamma 之前时显示判定仍按现有规则回固定地址。输入给并入编码核之前的两种表：8 块内存
//       6 路中断（只到 vdec0）与 10 块内存 8 路中断（vdec0 与 AV1）；14 块内存 14 路中断的表见 venc-window 一节。
//   VID-PLAT-PWR snap（电源域与时钟，header-only video_calc.h）：PMU 与 CRU 快照的解码与两项判定——九个视频域的
//       状态（上电、断电、过渡中）、总线空闲与内存状态、vdec0 的十个门控与七根复位线、GPLL 的频率与核对、十个
//       时钟的源与频率；"能否上电"与"能否访问"返回第一个不满足的项、寄存器与读数；拒绝原因行"只记第一次、
//       原因变化时重写"的判定（RkgVidChkLogAgain，video_hw.c 写拒绝行前调用）同组核对。输入按 docs\video\platform\
//       power-clock\testing.md 的表：Windows 冷启动的 PMU、Linux 空闲时的 PMU 与 CRU、Windows 运行中的 rphys 读数，
//       另加全开、全关两组设想值。快照结构固定 23 个寄存器，字段顺序就是诊断出参的平铺顺序。
//   VID-PLAT-PWR seq（电源域与时钟，header-only video_calc.h 与 video_seq_calc.h）：vdec0 的上电与下电步骤表、执行器与回退——
//       上电 18 笔（内存复位走到时 22 笔）与下电 10 笔写的偏移、写值与写使能逐笔对照 design.md 的表，上电 12 个
//       与下电 6 个轮询点的超时、读回核对失败、三种回退范围与"失效"。用模拟寄存器跑驱动同一份表与执行器。
//   VID-PLAT-PWR vdpu（VDPU 公共段与引用计数，header-only video_calc.h）：原表拆出的公共段表（上电 20、下电 9 个
//       子步）与 vdec0 段表（上电 18、下电 7 个子步）——"原表 = 公共段 ∪ vdec0 段"的合并核对（全字段逐行、
//       相对次序）、掩码换算（RkgVidVdpuGetPlan / RkgVidVdpuPutPlan：首用上电、后到只置位、最后一个下电、
//       重复取放不变）、公共段上电与下电（10 笔与 6 笔写）逐笔对照、vdec0 段的上电与下电（8 笔与 4 笔写）逐笔
//       对照、两条完整场景（单元从掩码 0 取放到掩码回 0；vdec0 在别的单元占着公共段时取放）与公共段上电的
//       失败与回退（第 1～3 步与第 5～8 步失败各一例、回退也失败的"失效"一例）。用模拟寄存器跑驱动同一份表。
//   VID-MMU-RKMMU（瑞芯微 IOMMU 第 2 版，header-only rk_iommu_v2.h）：表项编码与解码（4 GiB 以上两个地址、
//       4 GiB 以下一个地址，编码后解码回原值）、打开分页 11 个子步与关闭分页 11 个子步逐行对照 design.md 的表、
//       两组各按同一张表（先组 0 后组 1、关闭相反）、七处命令轮询点的超时与重发（连写 4 次、每次 10000 下；
//       打开分页第 2 步只写一次、只轮询一轮，不重发）、
//       读回核对失败、打开失败后关闭已打开的那一组、故障解码（页错误与总线读错误、读或写、IOVA）、设备级空页
//       目录的检查（1024 项 × 4 字节，全 0 通过，第一个非 0 项的下标 + 1 报出）、开发板实测的两张空页目录地址
//       打开分页时第 4 步的读回（写编码值、读回去掉低 4 位）、关闭分页按 STATUS 跳过命令（分页没开时只写屏蔽与
//       地址并写一行说明、停顿已生效时不再请求、残留页错误先应答、停顿生效时才退出停顿）。
//       输入取开发板读数 STATUS 0x00000018 与 AUTO_GATING 0x80000003、两张空页目录的物理地址 0x4_4BF1_D000 与
//       0x1_08E6_7000，另加设想的页错误与总线读错误各一组。
//   VID-PLAT-DIAG probe（诊断探测的 Escape 布局，header-only rk3588gpu_wddm.h + video_calc.h）：Escape 0xE07
//       VIDEO_PROBE 的入参出参布局——入参 8 字节（单元、模式）、出参 1024 字节按 8 字节对齐（头部、失败阶段、
//       三行快照、模式 1 的读数、补齐、三行 AV1 快照、编码 CRU 的三行、vdec1 快照的三行），失败阶段常量 0～37
//       与三行快照的行号；快照一行的 23 个寄存器平铺顺序
//       与 RKG_VID_SNAP 字段的声明顺序一致（RkgVidSnapFlatten，探测入口 video_hw.c 填出参用同一份），AV1 与
//       vdec1 快照的平铺顺序同各自的声明顺序；模式 1
//       只读探测的 11 个寄存器的窗口内偏移（对照 docs\video\iommu\rk-iommu\README.md"只读探测"表的物理地址）
//       与读数判定 RkgVidProbeReadsOk（产品号为 0 或 0xFFFFFFFF、任一组 STATUS 为 0xFFFFFFFF 判无效，其余八个
//       寄存器不判；判为无效的取值按 0 与 0xFFFFFFFF 两个边界输入）；模式 2 通过入口
//       校验、模式 3 被拒（取值原样写进拒绝行）。
//   VID-PLAT-DIAG venc probe（探测单元 3、4，header-only video_venc_calc.h）：入参判定收 3、4，读数表 6 个
//       寄存器与读数判定，编码 CRU 的平铺，两核上电与下电表的串接与两段各失败一次的回退。
//   VID-PLAT-PWR switch（电源域与时钟的开关与接线，header-only video_calc.h）：开关 Parameters\VideoEnable 的
//       三个取值与非法值换算成"这一次要不要上电"（RkgVidSwitchPlan）——0 与没有这个值时不上电也不记日志、1 上电、
//       2 先写回 0 并刷新（两步都成功才上电，写回失败与刷新失败各判一次，刷新失败的输入取开发板实测的开机早期
//       STATUS_REGISTRY_IO_FAILED）、0xFFFFFFFF 一类非法值按 0 处理；上电链某一步失败之后要关什么
//       （RkgVidUpFailPlan）逐阶段核对：第 1、2 步没有寄存器与电源要收，第 3～6 步只下电，第 7、9 步还要关闭两组
//       分页。
//   VID-PLAT-PWR av1 chain（AV1 的上电链与下电链，header-only video_av1_calc.h）：开关 Parameters\VideoAv1 的
//       值名与换算（照 VideoEnable 的同一纯函数）、上电链失败点的回退表（RkgVidAv1UpFailPlan）与链条在模拟
//       寄存器上的执行次序——vdec0 的上电链先跑完，AV1 段各步失败时按下电表回退而 vdec0 的门控与 PMU 读数
//       保持不变；打开分页失败先关分页再下电；swreg0 按 0、0xFFFFFFFF 与设想读数三类输入。
//   VID-PLAT-PWR vdec1 + VID-PLAT-RST vdec1（第二个解码核，header-only video_vdec1_calc.h）：vdec1 快照的
//       17 个寄存器与平铺、九个门控与七根复位线的解码、"能否为 vdec1 上电"与"能否访问 vdec1"逐项拒绝、
//       上电 17 子步与下电 7 子步两张表（写值逐笔对照 design.md 的 vdec1 表）、软复位 5 子步与 CRU 复位 3 子步
//       （SOFTRST_CON(41) 拉住 0x01CC01CC、撤销 0x01CC0000）、回退切片与回退也失败的"失效"、写前通知的
//       序列名表。模拟寄存器的起点是公共段的上电表；vdec1 专有的 CRU 读数取
//       Windows 运行中 rphys 与 Linux 空闲两组开发板实测读数的组合（见 TestVidVdec1 一节的头注）。
//   VID-PLAT-IRQ（中断分派，header-only video_calc.h）：两组 INT_MASK 的开关表（上电链第 9 步写页错误与总线错两位、
//       下电链第 1 步写 0，组 0 在 0x71c、组 1 在 0x75c，每笔读回整字）、"屏蔽与标志的先后"状态表（上电链与下电链
//       逐步合法，先开屏蔽再置标志、先清标志再屏蔽、带着打开的屏蔽重新打开分页三种组合被拒）、vdec0 的 0x380 状态
//       位的解码（bit2～bit9，bit0 与 bit1 不算状态位）、故障的计数项（页错误读、页错误写、总线读错误，两位同时
//       置起时按两项计）、视频中断的登记路数与登记行（2、4、10 三张表的路数与选哪一行，其余路数写一行 W）。输入取
//       开发板实测的 INT_STATUS 0 与 STATUS 0x00000018，另加设想的页错误与总线读错误。
//   VID-ENG-VALID（作业校验，header-only video_calc.h）：寄存器写表的白名单与地址范围——合法写表与空写表各一份、
//       12 个原因码各一例（头四项、条目数与范围两项、白名单与重复两项、标志位一项、地址两项）、三个边界（预留区
//       两端、0xFFE00000 与其下的 0xFFDFF000）、判定顺序（0x022 与 0x028 同时出现返回 ALIGN；范围先于白名单、
//       白名单先于重复、重复先于标志位、标志位先于地址），0x458 以上的清 cache 六个与 0x518 按范围外返回码 6。
//       输入取开发板实测的行缓冲地址（vdec0 0xFFF00000、vdec1 0xFFE00000，各 1 MiB）与产品号 0x53813F05，
//       以及影子页表那组 4 GiB 以下的地址 0x004BF000 与预留区 [0x200000, 0x10200000)；真实写表另有 H.264、
//       VP9 与 HEVC 各两帧（`vdecprobe -dump -c` 按最终源码出表）。
//   VID-MMU-SHAD（影子页表，header-only video_calc.h）：表页与 GPU 页表的访问换成模拟回调，跑同一份同步引擎——
//       三条范围条件与槽号换算、同步计划（跨预留区边界给一段、跨 0xFFE00000 截到 1 页、跨 4 GiB 给 0 段、预留区
//       把范围切成两段）、叶级写入与无效项、上级项置无效的清空、上级项置有效（重走，单级与两级子表）、子表读失败
//       按不映射处理、首次填充（根表起四级走一遍）、清空整张影子、首项地址与起始下标不一致时一个都不写、
//       两种表格式（第 2 版与 VSI）各跑一遍，以及两份影子（vdec0 与 AV1）的同步计划与释放次序。
//       表项编码用开发板实测的一组：物理地址 0x44BF1D000 编码后是 0x4BF1D401、DTE_ADDR 读回 0x4BF1D400。
//       读表失败的用例按物理内存表里没有那张表页来造（模拟读表只在登记的地址上成功）。
//   VID-MMU-RCB（SRAM 行缓冲，header-only video_rcb_calc.h）：两个窗口的常量、九项固定表（次序、寄存器与按
//       8192×4352 算得的大小）、按优先次序的放置规则（两个真实窗口与一个假想的 256 KiB 窗口，跳过放不下的类、
//       偏移不前进）、一条用户条目要不要替换（寄存器在表里、带地址标志、这一类放得下）、窗口按页写进影子（槽号与
//       首末页表项的值），以及两条清除路径与上级同步在 0xFFE00000 处截断时窗口不被清掉。
//       真实输入：窗口的物理地址、长度与 IOVA 取开发板实测（Armbian 内核日志 vdec0 0xff001000 / 491520 / 0xfff00000、
//       vdec1 0xff079000 / 487424 / 0xffe00000）；替换的原值取真实写表（k_vidValidBaselineIframe 的 0x214 条目）；
//       影子沿用 VID-MMU-SHAD 一节的模拟表页池与读表回调。
//   KMD-RCV-PF fence report order（header-only wddmif.h）：上报给系统节点 0 的 fence 号——完成上报不大于最后上报值
//       就不报、页错误上报低于最后上报值就改报它，两种上报共用同一个值（RkgFenceReportCompleted /
//       RkgFenceReportFaulted）。输入取开发板实测：最后上报值 1874707、后提交的组 1874775 先页错误被杀、先提交的组
//       1874774 随后完成，以及转储里第二个页错误载荷带的 1874774；另加单组在飞、没有更早的在飞作业、还没报过任何
//       fence、fence 号环绕与出参为空。
//   KMD-MEM-VM mmu wait（header-only mmuwait.h）：AS 命令等 AS_ACTIVE 清零——GPU 挂死后 AS_ACTIVE 一直为 1 时只等一次、只请求
//       一次复位，之后的命令不等待直接跳过，TLB 失效没做成的分页包压到复位之后；复位清标记后恢复正常。按开发板
//       Superposition 那一段回放（AS_STATUS 00000001、AS1 与 AS5、183 个分页包），另测慢而不卡的等待与写命令之后才卡住。
//   KMD-MEM-VM mmu as disable（header-only mmuwait.h）：用户 AS 停用的次序——关故障中断位 → 置 UNMAPPED 并 UPDATE → 清缓存；
//       UPDATE 失败不清缓存，清缓存失败时 Unmapped 仍为 1。AS 号取开发板实测的出错 AS2 与最后一个用户 AS 槽 7。
//   VID-PLAT-RTPM comp（运行时电源的组件表，header-only video_rtpm_calc.h）：开关 Parameters\VideoRtpm 的换算、按
//       节点表建组件表（开关 0、1、2 与四种非法或缺失的读取）、组件 0 与视频组件的状态数与标志、F 状态的取值、
//       六个组件的 GUID 与名字、一次切换的动作判定（14 行）、驱动自管的空闲判定、POWERCOMPONENTINFO 的入参判定。
//       组件的节点组合取开发板实测的一行（VDPU381 与 VDPU981 两个视频节点，`vdec: jobs: nodes 2`），其余组合按
//       节点表的引擎集合造。
//   KMD-PWR-RTPM calc / plan / comp（整个 GPU 的运行时电源，header-only gpu_rtpm_calc.h）：F 状态的取值、组件 0 的应答、
//       开关的读法；一次切换的九种动作与判定次序（引擎状态与 HwState 取开发板实测的 READY 1、SUSPENDED 4、
//       FW_RUNNING 3、OFF_KEPT 5）；GpuRtpm × VideoRtpm × DisplayRtpm 二十四格的报告数调整、组件 0 的请求入参与能力位。
//   KMD-PWR-RTPM idle / gate（同一头）：驱动自管的空闲判定全表、布置时间与两个等待上限；断电期间的入口放行判定
//       （RtpmOff × 引擎状态 × rundown 二十四格与 RkgPsEntryGate 逐值对照，开发板温循环序列加上 RtpmOff 的取值）；建上下文在断电期间的放行（引擎状态 × RtpmOff 十二格）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 用驱动同一份 vamap.c、jobseq.c、mcupt.c 等纯逻辑源文件（driver 目录）在 x64 用户态编译运行。
// 用法：hosttest_core.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；退出码 = 失败条数。
// 编译（MSVC x64，见 test\run-core.ps1）：本文件与 test\core\test_*.c 各编成一个目标文件，再同 driver 下的纯逻辑源文件
//   一起链接；/W4 /WX /utf-8 /I ..\driver。
// 文件分工：本文件只有检查骨架（Check、Section、分节小计）、H10 一节与 main；其余各节按子系统分在
//   test/core/test_*.c，跨源文件共用的声明在 test/core/hosttest_core.h。H10 留在本文件：tools/test/test-doc-tools.ps1
//   取本文件里带 "//RKGPUDISPLAY" 的字符串核对注释扫描。新增一节时，在对应的 test_*.c 写入口函数、在
//   hosttest_core.h 声明、在 main 里按位置调用；main 的调用顺序就是输出顺序。
#include "core/hosttest_core.h"

// ---- 常量与契约一致（编译期） ----------------------------------------------------------------------------------------
CSF_C_ASSERT(JS_HEAP_MAX_PER_POOL == RKGPU_MAX_HEAPS_PER_VM);
CSF_C_ASSERT(JS_JOB_BYTES == 128);
CSF_C_ASSERT(MCUPT_LOCK_REGION_MIN_SIZE == 0x8000);

// ---- 检查与分节小计 -------------------------------------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
// 汇总表按 Section() 的先后存每节一行，main 末尾统一打印。节数要运行到最后才知道，编译期核对不了，所以在
// Section() 里核对：行数用完时记一条 FAIL（RESULT 随之为 FAIL）并提示加大 HT_SUMMARY_ROWS，不静默丢掉汇总行。
// 行宽要放得下最长的节名再加约 25 个字符的计数，放不下时 snprintf 截断该行。
#define HT_SUMMARY_ROWS   256
#define HT_SUMMARY_WIDTH  128
static char gSummary[HT_SUMMARY_ROWS][HT_SUMMARY_WIDTH];
static int  gSecCount;

void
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

void
Section (const char *Name)
{
  if (gSecName != NULL) {
    if (gSecCount < HT_SUMMARY_ROWS) {
      snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-12s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
    } else {
      Check(0, "summary table full (%d rows), no summary row for section \"%s\": raise HT_SUMMARY_ROWS",
            HT_SUMMARY_ROWS, gSecName);
    }
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// =====================================================================================================================
// DSP-SCAN-PORT0 disponce：只管一次开机的显示开关——SystemStartOptions 里按词找启动标记，与注册表开关一起定本次的 GpuDisplay
// =====================================================================================================================
// 原型取 dispout_calc.h 的原型段；本体在 dispout_calc.c。

// 与 dispout.h 的 RKG_DISP_BOOT_MARKER 是同一个词。
#define HT_BOOT_MARKER  "RKGPUDISPLAY"
// 开发板实测的 SystemStartOptions 原文
#define HT_BOARD_OPTS   L" TESTSIGNING  NOEXECUTE=OPTIN  FVEBOOT=9932800  NOVGA"

uint32_t
WLen (const wchar_t *S)
{
  uint32_t N = 0;

  while (S[N] != 0) {
    N++;
  }
  return N;
}

static int
AtLoadIs (const wchar_t *Opts, uint32_t Reg, uint32_t WantGd, uint32_t WantBoot)
{
  uint32_t Boot = 0xDEADBEEFu;
  uint32_t Got = RkgDispCalcSwitchAtLoad((const uint16_t *)Opts, WLen(Opts), HT_BOOT_MARKER, Reg, &Boot);

  return Got == WantGd && Boot == WantBoot;
}

static int
HasMarker (const wchar_t *Opts)
{
  return RkgDispCalcOptHasWord((const uint16_t *)Opts, WLen(Opts), HT_BOOT_MARKER) != 0;
}

void
TestDispOnce (void)
{
  static const wchar_t Nul[] = L"NOVGA\0RKGPUDISPLAY";   // 中间带 NUL：NUL 也算分隔
  uint32_t             Boot;

  Section("DSP-SCAN-PORT0 disponce");

  // 五种组合
  Check(AtLoadIs(HT_BOARD_OPTS, 1, 1, 0), "只有注册表开关 GpuDisplay = 1：按 1 走，来源是注册表");
  Check(AtLoadIs(HT_BOARD_OPTS L" RKGPUDISPLAY", 0, 1, 1), "只有启动标记：按 1 走，来源是启动标记");
  Check(AtLoadIs(HT_BOARD_OPTS L" RKGPUDISPLAY", 1, 1, 1), "两者都有：按 1 走，来源记启动标记");
  Check(AtLoadIs(HT_BOARD_OPTS, 0, 0, 0), "都没有（板上原文）：按 0 走");
  Check(AtLoadIs(HT_BOARD_OPTS L" XRKGPUDISPLAY", 0, 0, 0) && AtLoadIs(HT_BOARD_OPTS L" RKGPUDISPLAYX", 0, 0, 0) &&
        AtLoadIs(L" FOO=RKGPUDISPLAY", 0, 0, 0) && AtLoadIs(L" RKGPUDISPLAY=1", 0, 0, 0) &&
        AtLoadIs(L" RKGPU", 0, 0, 0),
        "标记只是别的词的一部分（前后多字母、在 = 两边、只有前半截）：不算，按 0 走");

  // 按词匹配的边界
  Check(HasMarker(L" testsigning rkgpudisplay") && HasMarker(L" RkGpuDisplay "), "不分大小写");
  Check(HasMarker(L" /RKGPUDISPLAY") && !HasMarker(L" //RKGPUDISPLAY"), "词首可带一个 '/'，两个不算");
  Check(HasMarker(L"RKGPUDISPLAY\tNOVGA") && HasMarker(L"NOVGA\r\nRKGPUDISPLAY"), "串首、制表符、换行分隔都认");
  Check(RkgDispCalcOptHasWord((const uint16_t *)Nul, (uint32_t)(sizeof(Nul) / sizeof(Nul[0]) - 1), HT_BOOT_MARKER) == 1,
        "中间带 NUL 时 NUL 也算分隔");
  Check(RkgDispCalcOptHasWord((const uint16_t *)(HT_BOARD_OPTS L" RKGPUDISPLAY"), WLen(HT_BOARD_OPTS),
                              HT_BOOT_MARKER) == 0,
        "只看前 Chars 个字符：标记在范围之外不算");
  Check(RkgDispCalcOptHasWord((const uint16_t *)L" RKGPUDISPLAY", 13, "") == 0 &&
        RkgDispCalcOptHasWord((const uint16_t *)L" RKGPUDISPLAY", 13, NULL) == 0,
        "标记词为空或 NULL：不匹配");

  // 读不到 SystemStartOptions（Opts = NULL 或 0 个字符）时取注册表原值
  Boot = 0xDEADBEEFu;
  Check(RkgDispCalcSwitchAtLoad(NULL, 0, HT_BOOT_MARKER, 1, &Boot) == 1 && Boot == 0 &&
        RkgDispCalcSwitchAtLoad(NULL, 0, HT_BOOT_MARKER, 0, &Boot) == 0 && Boot == 0,
        "读不到 SystemStartOptions：注册表 1 → 1，0 → 0");
  Check(AtLoadIs(HT_BOARD_OPTS, 2, 2, 0), "没有标记时注册表的非 1 值原样返回（2）");
  Check(RkgDispCalcSwitchAtLoad((const uint16_t *)L" RKGPUDISPLAY", 13, HT_BOOT_MARKER, 0, NULL) == 1,
        "FromBoot 输出为 NULL 时照样给出结果");
}

// =====================================================================================================================
int
main (void)
{
  TestPgtable();
  TestPtVerify();
  TestIrqTestTrigger();
  TestIrqTestMask();
  TestMcuReadRange();
  TestStartLeft();
  TestVamap();
  TestJobseq();
  TestSurfdesc();
  TestGpuclk();
  TestDispOnce();
  TestPresent();
  TestBlt();
  TestLogring();
  TestEngreset();
  TestDiaginfo();
  TestJobtimeout();
  TestEscAbi();
  TestAllocAcct();
  TestPBlt();
  TestPresentDurationQuery();
  TestResvLink();
  TestPgCohFlushPick();
  TestResvGroup();
  TestResvUnlinkOrder();
  TestResvSwapGate();
  TestDmaFaultReport();
  TestMmuWait();
  TestVmHwGate();
  TestMmuAsDisable();
  TestSubmitClass();
  TestAllocSeg();
  TestApertureSeg();
  TestAperturePte();
  TestFlipAlloc();
  TestFlipTrace();
  TestPwrsave();
  TestPsEngine();
  TestPsWarm();
  TestPsResume();
  TestPsSegFlags();
  TestPsCycle();
  TestPsEntry();
  TestColdLost();
  TestAllocPriority();
  TestDdiVersion();
  TestHwSch();
  TestDdiLevel();
  TestNewDdiSlots();
  TestBstor();
  TestCpuev();
  TestQaiNewTypes();
  TestQaiContextlessPresent();
  TestQaiCrossAdapterResource();
  TestFeatureInterface();
  TestFeatureProbe();
  TestFwPath();
  TestFwReload();
  TestAllocCpuVis();
  TestAllocCached();
  TestHwQueues();
  TestHwqSubmit();
  TestHwqReport();
  TestHwqBands();
  TestHwqSuspend();
  TestHwqEngineReset();
  TestHwqKernelFence();
  TestHwqSchedLog();
  TestHwqDdiContract();
  TestHwqContextQueues();
  TestGpuclkRuntime();
  TestGpuLoad();
  TestGpuClockEnvelope();
  TestGpuDvfs();
  TestGpuThermal();
  TestQiname();
  TestGpuPv();
  TestVmProcess();
  TestVmData();
  TestEscapePolicy();
  TestSecureVm();
  TestSubmitPriv();
  TestFaultAttr();
  TestErCulpritAttr();
  TestAttrText();
  TestVmCleanup();
  TestVmLifetime();
  TestQaiVersionBytes();
  TestMidSuspendWait();
  TestHwsSuspendReport();
  TestHwcCounters();
  TestHwqReorder();
  TestHwqSysRunPlan();
  TestHwqJobOwner();
  TestSchedNoFileIo();
  TestFenceReportOrder();
  TestDevQueryLayout();
  TestVidWindow();
  TestVopMmuWindow();
  TestVopMmuPlan();
  TestVopMmuSeq();
  TestVopMmuAperture();
  TestVopMmuSelf();
  TestVopMmuBs();
  TestVopMmuLifecycle();
  TestVopMmuStopAndUnmap();
  TestVidVencWindow();
  TestVidPower();
  TestVidSeq();
  TestVidVdpu();
  TestVidAv1();
  TestVidVdec1();
  TestVidVdec1RstPlan();
  TestVidVenc();
  TestVidVencProbe();
  TestVidVencChain();
  TestVidVenc1Chain();
  TestVidVencRst();
  TestVidUnitShared();
  TestVidVsi();
  TestVidAv1Probe();
  TestVidAv1Chain();
  TestVidVdec1Chain();
  TestVidV121Chain();
  TestVidJpgdChain();
  TestVidJpegeChain();
  TestVidRga3Chain();
  TestVidIep2Chain();
  TestVidJpgdIrq();
  TestVidAv1Irq();
  TestVidVencIrq();
  TestVidAv1Rst();
  TestVidMmu();
  TestVidRst();
  TestVidJobTmo();
  TestVidJobTmoClamp();
  TestVidDiag();
  TestVidState();
  TestVidSwitch();
  TestVidIrq();
  TestVidValid();
  TestVidValidVenc();
  TestVidWtab();
  TestVidValidLegacy();
  TestVidValidJpege();
  TestVidValidRga3();
  TestVidValidIep2();
  TestVidRejField();
  TestVidSfmt();
  TestVidShad();
  TestVidShadHold();
  TestVidRcb();
  TestVidNode();
  TestVidNodeVenc();
  TestVidNodeEngSlots();
  TestVidNodeMcore();
  TestVidEnc1();
  TestVidJob();
  TestVidJobUserStart();
  TestVidJobVdp121();
  TestVidJobJpgd();
  TestVidJobJpege();
  TestVidNodeJpgd();
  TestVidNodeJpege();
  TestVidNodeRga3();
  TestVidIep2Eng();
  TestVidEngineReset();
  TestVidPreemptPlan();
  TestVidPf();
  TestVidMcore();
  TestVidRtpmComp();
  TestVidRtpmNode();
  TestVidRtpmFState();
  TestVidRtpmIdle();
  TestDispRtpmComp();
  TestDispRtpmHook();
  TestGpuRtpmCalc();
  TestGpuRtpmPlan();
  TestGpuRtpmComp();
  TestGpuRtpmIdle();
  TestGpuRtpmGate();
  TestVidDiagEtw();
  TestVidEncResult();
  TestVidDecResult();
  TestVidIepResult();
  TestSuspendReorderTimeout();
  TestEscCalc();
  TestEscPolicy();
  TestSysSegBudgetFlags();
  TestTimebase();
  TestHistBuf();
  TestStdAlloc();
  TestDiagrep();
  TestDispDiagIface();
  Section(NULL);

  printf("\n=== summary\n");
  for (int s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}
