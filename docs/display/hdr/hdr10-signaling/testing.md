# HDR10 信令的测试

## 单元测试

`DSP-HDR-HDR10 default`（`test/hosttest_disp.c`，`test/run-disp.ps1`）：开关 `HdrCaps` 的缺省值、读法、有效值与它接到的各处判定。缺省值只引用 `driver/dispout_regs.h` 的 `RKG_DISP_DEF_HDR_CAPS`（驱动读开关时传的同一个常量），单测里不另写数值；新入口挂没挂取 `RKG_DISP_DEF_SET_TIMINGS` 经 `RkgDispCalcDisplaySwitch` 与 `RkgDispCalcSetTimingHook` 的结果。真实输入是两台开发板显示器的 EDID 原始字节与开发板模式的像素时钟（148 500 kHz 的 1080p60、594 000 kHz 的 3840×2160@60）。覆盖：

| 项 | 输入 | 期望 |
|---|---|---|
| 读法（`RkgDispCalcRawSwitch`，保留原值）与有效值 | 没写；写 0、1、2、`0xFFFFFFFF` | 没写 → 1；写 0 → 0；写 1 → 1；写 2 与 `0xFFFFFFFF` 保留原值；只有 1 报类型 16 的位（`0x18`） |
| 类型 16 的两位（`RkgDispCalcHdrCaps`） | 缺省值 × 接口 3.0、2.6 | 3.0 两位都报（`0x18`）；2.6 只有 `HdrARGB10ScanoutSupport`（`0x08`） |
| 有效值（`RkgDispCalcHdrCapsEffective`） | 原值 0、1、2、`0xFFFFFFFF` × 新入口挂与不挂；`GpuDisplay` 0 | 只有"1 而新入口没挂"被改成 0（原因码 `NO_SET_TIMINGS`）；其余回原值；`GpuDisplay` 0 时缺省值按 0（原因码 `NO_DISPLAY`）；原因指针可为空 |
| 模式行为请求（`RkgDispCalcModeBehaviorAnswer`） | 有效值为缺省值、为 0、缺省值而 `SetTimings` 写 0 | 缺省值满足 `PrioritizeHDR`；0 不满足；`SetTimings` 写 0 时不满足，类型 16 不报位，格式 31 的源模式不报、提交时不收 |
| Linkr（主屏，没有 HDR 静态元数据块） | EDID 原始字节，1080p60 | 链路能力位没有 `HighColorSpace`，不报格式 31 的源模式；1080p60 在第一个口上的目标模式为 `0x00038208`（RGB 8 位、YCbCr 4:4:4 8 位、4:2:2 8/10/12 位），`WireFormat` 取不是测试档的 4 时与 0 相同 |
| Pixio | EDID 原始字节，1080p60 与 3840×2160@60 | 报 `HighColorSpace` 与格式 31 的源模式；1080p60 的目标模式 `0x00638618`（RGB 8/10、YCbCr 4:4:4 8/10、4:2:2 8/10/12、4:2:0 8/10 位）；3840×2160@60 的 RGB 与 4:4:4 只有 8 位，4:2:2 有 8/10/12 位 |
| `DeepColor` 由注册表写 0 | Pixio 1080p60，`HdrCaps` 为缺省值 | RGB 只报 8 位（`DeepColor` 不被改成 1） |

色彩空间切换能不能现在写硬件（`RkgDispCalcHdrSwitchGate`）在 `DSP-MON-MPWR power events` 组里核：点亮且显示器开着 → 现在写；点亮而显示器关着 → 留给唤醒；没点亮 → 留给下一次点亮。

`DSP-HDR-HDR10 monitor link caps`（`test/hosttest_disp.c`，`test/run-disp.ps1`）：链路能力位纯函数 `RkgDispCalcMonitorLinkCaps` 与两个新字段。真实输入是两台开发板显示器的 EDID 原样解析（板上判据的对照两台：Pixio 报 `0x6`、Linkr 报 `0x0`）。覆盖：

- Pixio：色度块存在且声明 BT.2020（字节 1 = `0xE0`、无 xvYCC）、HDR 静态元数据块存在且声明 ST2084 与 HDR gamma（字节 1 = `0x07`），位 1 + 位 2 = `0x6`。
- Linkr：两块都没有，六个字段全 0，`0x0`。
- 构造输入（结构体字段直接置）：只有色度块（BT.2020 单独一位、xvYCC 单独一位各给位 1）；只有静态元数据块（ST2084 单独一位、HDR gamma 单独一位各给位 2）；块不存在时声明位不算；两块都有但什么都不声明、空指针、全零结构都回 `0x0`。

解析侧的字段核对在 `test/edid_test.c`（同一脚本编成 `edid_test`）：两台真实 EDID 逐字段断言（Pixio 与第一个口的 Linkr，SAMZHE、NATIVE、DUMMY 为"没有这两块"的对照），另加构造输入各一例——只有色度块（带 BT.2020）、只有静态元数据块（带 ST2084）、两块都有但什么都不声明、xvYCC 单档与 HDR gamma 单档（构造在 Pixio 副本上改块头与声明字节后重算校验和）。

`TestColorimetry`（同文件）：类型 19 要填的 `RKG_DISP_COLORIMETRY` 逐字段核对，按驱动的走法先解析一次（`RkgDispEdidLimitsFor` 的上限）再调 `RkgDispEdidColorimetryOf`；构造输入另核：HDR 静态元数据块不声明类型 1、只有两个亮度码时整份为 0。Pixio 的八个坐标（`689/322`、`277/656`、`151/36`、`318/316`）、三档亮度（`6160000`/`5920000`/`1297`，1/10000 nit）、三个标准色度位与线路位深的转交；第一个口的 Linkr 与 SAMZHE（没有 HDR 静态元数据块）整份为 0；解析不成功的输入（100 字节、头不对）不报；两个构造变体（最小亮度码 0、色度块声明字节清 0）。

`TestColorimetryQuery`（同文件）：类型 19 的整套判定 `RkgDispEdidColorimetryQuery` 与 52 字节应答。按开发板次序先按写缓存那一处的做法解析一次（同一组上限），把能力与模式列表填进输入：Pixio（target 1，板上 384 字节）填出与 `TestColorimetry` 相同的字段，存下的 `Chroma` 等于基本块字节 25～34；第一个口的 Linkr 与另一份 Linkr（板上 256 字节）返回成功、整份 0；长度不符（128 字节、383 字节、声明 3 块而只有 256 字节）在写缓存时解析不成功，`EdidInfoValid` 为 0，类型 19 拒绝；缓存为空（`EdidInfoValid` 0）与能力指针为空也拒绝；没有模式列表时按 8 位 RGB 报；另核没有上下文、目标号越界与空指针。线路位深在本文件里用桩转交（真的那份在 `DSP-HDR-HDR10`）。

`DSP-HDR-HDR10 colorimetry overrides`（`test/hosttest_disp.c`，同一脚本）：把两台真实 EDID 解析出的能力与 `RkgDispCalcWireFormat` 计算的线路位深（Pixio 1080p60，`DeepColor`、`WireFormat` 与 `SetTimings` 都取 0 时为 `0x38608`）一起输入 `RkgDispEdidColorimetryOf`，核对与 `edid_test` 同一组字段；另核 Linkr 的整份 0。这一组是"位深取自目标模式表同一份结论"那一步的单测。

`DSP-HDR-HDR10 colorimetry overrides in board order`（同文件）：覆盖开发板次序中类型 19 的时点（EDID 已读进缓存、模式表尚未生成），两台真实 EDID 各一遍，`SetTimings` 取 0 与 1 各一遍。次序里的描述符查询（类型 20）在驱动侧由 `driver/qai.c` 的 `RkgQaiDisplayIdDescriptor` 回答，返回 `Length` 0，不改变 EDID 缓存与 `EdidInfoValid`；主机单测不链 `qai.c`，不调用它。类型 19 那一步先按写缓存那一处的做法解析一次（`RkgDispEdidLimitsFor(600000, SetTimings)`），把能力、模式列表与 `EdidInfoValid` = 1 与上下文取值填进 `RKG_DISP_COLORIMETRY_QUERY`，调用 `qai.c` 用的同一个纯函数；建模式表那一步按 `dispout_vidpn.c` 两个建表函数的上限与解析入口现算一份 52 字节（位深取全部可报模式的并集），逐字段比对。Pixio 在 `DeepColor` 与 `WireFormat` 都取 0 时的并集：`SetTimings` = 1 时是 `0xe38608`、= 0 时是 `0x00038608`（少了 4:2:0 的 8/10/12 位），两处上限的差别因此能被这一组发现。缺省档（`DeepColor` 1、`WireFormat` 按 4 算、`SetTimings` 1）另核并集 `0x208218`（rgb 0x06、yuv444 0x02、yuv422 0x02、yuv420 0x02；推导见 [design](design.md) 的"类型 19 的应答"）：当前生效模式取 1080p60、4K60 与"没有生效模式"（像素时钟 0、VIC 0）三种，应答相同；`SetTimings` 取 0 时并集回到 `0x08218`；`Preference` 两位是 `D3DKMDT_MP_UNINITIALIZED`（0）；线路位深函数的入口为空时按 8 位 RGB 报。同一组另按建表一侧的同一条流水线（逐条锁相环、端口过滤、去重）现算上报给系统的那 10 条，逐条取位深再或起来，与应答的并集逐位相同。门槛一组：板上的两个字节数解析成功并应答；128 字节、前 256 字节与少一字节在写缓存时解析不成功，类型 19 拒绝；`EdidInfoValid` 为 0 或能力指针为空时拒绝；没有模式列表时按 8 位 RGB 报。

`DSP-HDR-HDR10 drm infoframe`（`test/hosttest_disp.c`，同一脚本）：DRM 静态元数据信息帧的写序列。Pixio 的 30 字节帧（`DSP-HDR-HDR10` 的基准，校验和 `0x6E`）按 dw-hdmi-qp 的打包排成八个字，逐字核对 `0xC60`～`0xC7C`；缺省帧（校验和 `0x5C`）、容量不足与空指针、`PKT_EN` 的 bit17 置清；另核第一个口的白名单恰好放行这八个字（`0xC5C` 与 `0xC80` 不认识），快照项 `PKT_EN` 的掩码含 bit17、保存值 bit17 为 0 时写回把信息帧停掉。时序提交的接线已在本批接上，硬件动作归开发板判据。

`DSP-HDR-HDR10 hdr metadata handoff`（同文件）：翻页路径把 `pHDRMetaData` 落进待写槽、热插拔线程按序号重写。`RkgDispHdmiQpHdrMetaKeep` 对六个结果码逐码核对（`OK` 与 `DEFAULT` 收下，其余不收）；`RkgDispHdmiQpHdrMetaSlot` 用 `DSP-HDR-HDR10` 的 Pixio 元数据核对 28 字节逐字节拷贝、`Type` = 0 写 28 个 0、不收时一个字节都不写、空指针回 0；`RkgDispHdmiQpDrmTickWant` 核对 HDR 开着 × 待写序号 0/5 × 已写序号 0/4/5 × 最近一次尝试的序号 3/5 的组合，只有 HDR 开着、待写序号非 0 且与已写序号、尝试序号都不同才重写；序号锁 `RkgDispHdmiQpHdrMetaSeqOk` 核对前后相同的偶数可用、奇数与前后不同要重读，模拟两次撕裂之后第三次读到稳定序号、写侧一直在写时读满 4 次放弃。翻页路径的 `Interlocked` 与热插拔线程的持锁写不进电脑单测，归开发板判据。

同一组另核守卫跳过之后的记法与限流：`RkgDispHdmiQpDrmAttemptNext` 四个输入——跳过时保持上一值 4、写失败记 5、写成记 5、跳过且此前无尝试时为 0；把它们接回 `RkgDispHdmiQpDrmTickWant`，跳过之后同一序号 5 下一拍仍重写，写失败与写成之后不重写，序号 0 不重写。`RkgDispHdmiQpDrmDeferLog` 按（序号，最近一次写过 `W` 行的序号）核三个组合：这一序号没写过写一行、已写过只计数、换了新序号再写一行。真实输入是开发板实测的 `cmu_status` `0x0000025a`（控制器时钟关着、off 位 `0x0a`），经 `RkgDispCalcHdmiQpCmuClocksOn` 判为时钟未全开；喂寄存器窗口的那一侧不是纯函数，不进单测。

`DSP-TOP-STIM set timing paths` 的本批增补（同文件）：输出色彩空间 `G2084_P2020` 的两条拓扑门槛。目标 0 在 `FirstPortModeset` = 0 时回 `color-unsupported`（字段 `color`、原值 12），同一个开关只拦 12、不拦 0；复制模式（`Copy` = 1）的两个目标都回 `color-unsupported`；第二个口不受 `FirstPortModeset` 影响。色彩空间 0、4、12、30、31 与 `0xFFFFFFFF` 的原有用例一条未删。

DDI 层不进电脑单测，归开发板判据：`driver/dispout_vidpn.c` 的 `RkgDispUpdateMonitorLinkInfo`（有效值恰为 1 才报、同一目标同一结果的日志去重）；`driver/qai.c` 的 `RkgQaiColorimetryOverrides`（类型 19 的开关判定、拒绝原因行与目标号、长度）；`driver/dispout_core.c` 的 `RkgDispCreate`（读开关、定有效值、写启动日志）。

开发板实测（`HdrCaps` 为 1 时 `advcolor.ps1` 的读数）：Pixio `supported=1`、`hdrSupported=1`、`wideColorSupported=0`、`hdrUserEnabled=0`，Linkr 三个读数全 0。`wideColorSupported` 为 0 的原因见 [design](design.md) 的"广色域能力位由哪几项决定"，不属于本模块的判据。系统在模式表生成之前查类型 19，单测用 `DSP-HDR-HDR10` 与 `TestColorimetryQuery` 覆盖这条次序。

`DSP-HDR-HDR10 hdr caps`（同文件，既有组）继续覆盖类型 16 扩展位的开关口径（0/1 × 接口 2.6/2.7、非 1 值不报位），与 DSP-HDR-HDR10 互不替代。

`DSP-HDR-HDR10 hdr source mode`（同文件）：打开 HDR 时驱动侧的两处改法（[design](design.md) 的"打开 HDR 时驱动侧的上报与系统的要求"）。源模式部分的用例见 [10 位主表面扫描的测试](../argb10-scanout/testing.md)，线路格式部分见 [线路格式的测试](../wire-format/testing.md)。真实输入是两台开发板显示器的 EDID（链路能力位 `0x6` 与 `0x0`）、开发板实测提交行的 `fmt 21` 与目标 1 模式表的四条线路位。同一组还覆盖 `DxgkDdiControlModeBehavior` 的判定纯函数（`RkgDispCalcModeBehaviorAnswer`）：请求取 0、`0x1`、`0x2`、`0x3`、`0xFFFFFFFC`（只置保留位）与 `0xFFFFFFFF`，`HdrCaps` 取 0、1、2 与 `0xFFFFFFFF`，另各输入一遍显示上下文不在的组合——`PrioritizeHDR` 只在显示上下文在且 `HdrCaps` 恰为 1 时满足，`ColorimetricControl` 恒不满足，没请求的位与保留位两个结果都是 0。DDI 本体与登记不进电脑单测（`dispout_vidpn.c` 不在主机单测的源清单里），归开发板判据：开机日志有 `disp.vidpn: mode behavior: request …` 行，写请求的两位、两个结果、原因与调用次数。

`DSP-HDR-HDR10 hdr source mode per size`（同文件）：逐条源模式另报不报格式 31 的判定 `RkgDispCalcHdrSourceModeFormat`（[design](design.md) 的"哪些源模式报 10 位格式"）。真实输入是开发板实测的枚举行（Pixio 在第二个口，12 条源模式里 6 条是 31）与两台显示器的 EDID。覆盖：

| 项 | 输入 | 期望 |
|---|---|---|
| 板上的枚举 | Pixio 的 EDID 现场解析出的尺寸，开关 `HdrCaps` 1、`SetTimings` 1、桌面窗口 CLUSTER1 | 6 个尺寸全部报 31，其中有 3840×2160 与 1920×1080，最大的是 3840×2160 |
| 3840×2160@60 与 1920×1080@60 的桌面 | 3840×2160、1920×1080，其余同上 | 都报 31；原因指针可为空 |
| 路径的三个条件 | `HdrCaps` 0、1、2、`0xFFFFFFFF` × `SetTimings` 0、1 × 链路能力位 0、2、4、6 | 与路径级判定 `RkgDispCalcHdrSourceFormat` 逐项相同；原因依次是开关、`SetTimings`、链路能力位；Linkr（`0x0`）不报 |
| 桌面窗口（被限制的情形） | 8 个窗口号、记录未知的 0、表外的 4 与 `0xFFFFFFFF` | 只有 CLUSTER1、CLUSTER2、CLUSTER3 报；其余不报，原因是窗口。第二个口的桌面在 ESMART0 时 1920×1080 也不报 |
| 尺寸（被限制的情形） | 640×480、4096×2304、4096×4320、4097×2160、3840×4321、宽或高为 0、`0xFFFFFFFF` | 不超过 4096×4320 的报；其余不报，原因是尺寸；窗口与尺寸都不成立时原因是窗口 |
| 原因码的说明 | 六个原因码与表外的值 | 各有一条互不相同的说明，表外的值是 `unknown` |

枚举的日志与去重不进电脑单测（`dispout_vidpn.c` 不在主机单测的源清单里），归开发板判据。

## 开发板测试

读数工具是 `tools/board/advcolor.ps1`。日志行的原文见 [README](README.md) 的"日志行"。

源端的线上格式另经 `gpudiag wire -Port <P>` 现场读（0x811 的 HDMI 只读窗口，解码规则见[诊断工具的参考](../../../testing/helpers/diag-tools/reference.md#wire%20的用法与读数)）：打开 HDR 的那个口 `pkt_en` 行 `avi_tx=1`、`drmi_tx=1`；`avi` 行 `checksum=ok`、`Y=0 C=3 EC=6 Q=<0|2> VIC=<模式 VIC>`；`drm` 行 `checksum=ok eotf=2(ST2084)`、`max_lum`/`min_lum`/`maxcll`/`maxfall` 等于提交的元数据（没有元数据时按缺省帧、四项都是 0）；`dsp_ctrl` 行的 `out_mode` 与 `r2y` 是该口的输出模式与 RGB→YUV 转换位。端口没点亮或三路时钟没全开时控制器三块（`pkt_en`、`avi`、`drm`）会 `unreadable`（`dsp_ctrl` 行走 VOP2 只读窗口，不受控制器端口点亮与时钟守卫影响）；只有显示上下文不在、或开关 `DiagPhysAccess` 为 0 时四块都 `unreadable`，先看驱动日志里的原因行。

两个 HDMI 口一个接 Pixio、一个接 Linkr，哪台接哪个口不固定。除 `wb-hdr4k`（见下文"4K HDR 的画面回读"）外，各切片先运行 `display-route.ps1`（用法见[开发板辅助脚本](../../../testing/helpers/board-scripts/README.md)），从读数认出 Pixio：`advcolor` 报 `hdrSupported=1` 的目标，或内核日志 `link info` 行写 `hdr yes` 的目标；两种读数不一致时判 INVALID。下文 `<P>` 是 Pixio 的目标号（也是口号），`<L>` 是 Linkr 的目标号，`<S>` 是驱动 Pixio 的源号；`advcolor.ps1 -Target`、`display-mode.ps1 -Display`、探针的 `-display` 与寄存器地址都按读数代入。读不到 Pixio（关着或没接）时切片在前提一步判 INVALID，写出读到了什么、缺了什么，不判 FAIL。开发板实测：Pixio 在目标 0，Linkr 在目标 1。

缺省配置的判据（不写 `HdrCaps`、`SetTimings` 与 `DeepColor`，AFBC 主表面缺省打开）：

1. 启动日志有 `disp: HdrCaps 1 (default): display driver caps extension bits 0x00000018 (HdrARGB10ScanoutSupport 1, Hdr10MetadataSupport 1); the hdr10 output path is on: …` 一行，没有 `disp: WireFormat 4 (implied by HdrCaps 1)` 一行。
2. `advcolor.ps1` 读数：Pixio `supported=1`、`hdrSupported=1`、`hdrUserEnabled=0`；Linkr 三项都是 0。链路能力位的日志：`link info: target <P> caps 0x6, …`、`link info: target <L> caps 0x0, stereo no (stereo3d 0), wide color no (colorimetry block 0: …), hdr no (hdr static metadata block 0: …)`。
3. Linkr 一侧没有可见变化：桌面正常显示，系统设置里这台显示器没有 HDR 开关，`set timings:` 行里目标 `<L>` 是 `rgb 8-bit cs 0`。

回退的判据（各写一个开关后重启 GPU 设备）：

| 写入 | 启动日志 | 读数 |
|---|---|---|
| `HdrCaps` = 0 | `disp: HdrCaps 0 (registry): display driver caps extension bits 0x00000000 (…); the hdr10 output path (metadata info frame, bt2020/st2084) stays off` | 两个目标 `hdrSupported=0`；两个目标的 `link info: target <n> caps 0x0, …, dithering rgb 8bpc …`；类型 19 回 `0xc00000bb` |
| `SetTimings` = 0（`HdrCaps` 不写） | `W disp: HdrCaps 1 (default) ignored, treated as 0: DxgkDdiSetTimingsFromVidPn is not hooked (SetTimings 0), …` | 同上一行：系统不显示 HDR 开关 |
| `DeepColor` = 0（`HdrCaps` 不写） | `disp: DeepColor 0 (registry): …` 之后有 `disp: DeepColor 0 (registry) with HdrCaps 1: hdr output keeps an 8-bit wire, a 10-bit scan is dithered` | Pixio 1080p60 打开 HDR 时 `set timings:` 行是 `rgb 8-bit cs 12`，`gpudiag disp` 颜色行的深色部分是 `port<P> 8 bit, … , dither [20:16] 0x01`（线路 8 位、扫描 10 位） |

让主表面按线性建时要同时写 `HdrCaps` = 0：现行的关闭写法是在测试进程设环境变量 `RK_UMD_AFBC_PRIMARY` = `0`（只对设了它的进程生效，内核读不到）；dwm 的主表面由内核报告决定——某个口的桌面窗口不是 Cluster 窗口时用户态按线性建（见[Cluster 窗口写表的设计](../../mpo/cluster-afbc/design.md)"桌面不在 Cluster 时用户态退回线性"，这一格内核自己就知道桌面不在 Cluster 上）。不写 `HdrCaps` = 0 时系统仍能打开 HDR，而 10 位桌面扫描不出来。

显示器关着时切换色彩空间（`Port0PowerOff` 缺省为 1）：关显示器之后切 HDR，切换行是 `… output color space 0 -> 12 (G2084_P2020): deferred to the wake-up (the display is off); avi display off, deferred to the wake-up mode set …`，没有 `avi rewrite` 与 `drm infoframe` 的硬件行；唤醒之后的换模式或点亮写出带 `colorimetry 1` 的 AVI 与信息帧。

打开 HDR 的判据（缺省配置，Pixio 目标 3840×2160@60 与 1920×1080@60 各一轮）：

1. `advcolor.ps1 -Set on -Target <P>` 之后 `activeColorMode=HDR(2)`。
2. 内核日志按 [design](design.md) 末尾"上板核对的日志行"一表逐行出现：`pinned fmt 31` 的提交行、目标 `<P>` `cs 12` 的 `set timings:` 行（4K60 为 `rgb 8-bit`，1080p60 为 `rgb 10-bit`）、色彩空间 `0 -> 12` 的切换行（AVI `colorimetry 1`、信息帧 `on`）。
3. `gpudiag rphys` 读 Pixio 桌面窗口（`display-route.ps1` 的 `desktop=` 一项）的 `WIN_CTRL0`（`win_ctrl0=` 一项）的 `[5:1]` 为 3、`AFBCD_CTRL`（`afbcd_ctrl=` 一项）为 `0xC8`。开发板实测：Pixio 在目标 0 时桌面窗口是 CLUSTER2，`WIN_CTRL0` 在 `0xFDD91400`、`AFBCD_CTRL` 在 `0xFDD9146C`。
4. `-Set off` 之后 `activeColorMode=SDR(0)`，提交行回到不带 `pinned fmt 31` 的 `fmt 21`，切换行是 `12 -> 0`，线路位深与打开前相同（4K60 与 1080p60 都是 8 位）。1080p60 在现行提交入口下按系统的 SDR 选择是 8 位（[输出位深与抖动](../../color/deep-color/testing.md)的"现行提交入口的线路位深"一节）；旧入口（位深策略）在 1080p60 给 10 位，本判据按现行入口，`bitsPerColorChannel=8` 与这一行一致。
5. 若第 1 步仍是 `SDR(0)` 且日志里没有 `pinned fmt 31`：先看目标 `<P>` 的 `enum:` 行有没有 `(… also in fmt 31 for hdr, up to …)`；有而系统仍不提交时，阻断项不在源模式，按 [design](design.md) 的对照表查下一项。没有这一段而有 `W disp.vidpn: enum: … source mode(s) not reported in fmt 31 for hdr …` 一行时，原因写在该行里（桌面窗口不是 Cluster，或尺寸超过上限）。

3840×2160 桌面打开 HDR 的判据（缺省配置，Pixio 目标 3840×2160@60）：

1. 先把 Pixio 的桌面换成 3840×2160，并且要保存：运行 `display-mode.ps1 -Display <Pixio 的设备名> -Width 3840 -Height 2160 -Save`，`RESULT` 行应为 `saved=yes`，`saved mode of ...` 一行应为 `same=yes`；或在"设置 › 系统 › 屏幕"里选 3840×2160 并保留更改。前提：开关 HDR 之前换的分辨率必须是保存的。不加 `-Save` 时脚本以不保存的方式换分辨率，只在当次生效；这样换的桌面在打开 HDR 时回到保存的分辨率（开发板实测：回到 1920×1080），原因见 [design](design.md) 的"打开 HDR 时系统选哪个桌面尺寸"。加 `-Save` 之后桌面保持 3840×2160 `[推断，待开发板验证]`。
2. 目标 `<P>` 的 `enum:` 行带 `(6 size(s) also in fmt 31 for hdr, up to 3840x2160)`。
3. `advcolor.ps1 -Set on -Target <P>` 之后 `activeColorMode=HDR(2)`；`display-mode.ps1 -Query` 里 Pixio 仍是 `3840x2160`。
4. 内核日志有 `is supported: path <S>-><P> … src 3840x2160 fmt 31 tgt 3840x2160`、`commit: source <S> … 3840x2160 stride 15360 fmt 21 (pinned fmt 31, …)`、`set timings: target <P> output color space 0 -> 12 (G2084_P2020): switched; …, wire rgb 8-bit`；dwm 建的主表面是 `created: 3840x2160 dxgi fmt 24 -> d3dddi fmt 31`。
5. `d3d11probe -hdr10 -display <Pixio 的序号> -hold 20` 为 `TEST hdr10 PASS`（切片 `open-hdr` 的 `probe` 一步）。画面由切片
   `DSP-HDR-HDR10:wb-hdr4k` 判：`capture-check.ps1 -Scene hdr10 -Method wb -NonPrimary` 在 Pixio 上运行
   `d3d11probe -hdr10 -hold 20`，再由 `capprobe -method wb` 从写回通道取帧，`CAPCHECK scene=hdr10 method=wb … verdict=PASS`；
   判读规则与门槛见[写回取帧的测试](../../scanout/writeback/testing.md)的“capprobe -method wb 的判读”一节。
6. `-Set off` 之后 `activeColorMode=SDR(0)`，Pixio 仍是 `3840x2160`。
7. 第 3 步的桌面不是 3840×2160 时，看 `is supported:` 行里带 `fmt 31` 的源尺寸：它是系统 pin 的 10 位源模式。日志里没有 `src 3840x2160 fmt 31` 而枚举行带 `up to 3840x2160`，说明系统没有选这个尺寸，驱动没有拒绝；先核第 1 步的分辨率是否已保存。

4K HDR 的画面回读（切片 `DSP-HDR-HDR10:wb-hdr4k`）：切片不运行 `display-route.ps1`，按 `advcolor.ps1` 的
`color2` 行 `hdrSupported=1` 认 Pixio（恰好一个，`<P>` 是它的目标号），截屏取不是主屏的那一台（主显示器是 Linkr），把该目标换成 3840×2160@60 并保存、打开 HDR，判：

1. `gpudiag disp` 的颜色行 `port<P> 8 bit, … tmds 5940000 khz`：4K60 无论 SDR 还是 HDR 都是 RGB 8 位（本文件
   “打开 HDR 的判据”第 2 条与第 4 条）。GRF 与 `0x218` 随端口可能不同，切片把原行另记一行。
2. `gpudiag wire -Port <P>` 的 `avi` 行 `checksum=ok Y=0 C=3 EC=6`、`drm` 行 `checksum=ok eotf=2(ST2084) smd=0`、
   `dsp_ctrl` 行 `r2y=0`、`pkt_en` 行 `avi_tx=1 drmi_tx=1`：AVI 是 BT.2020 RGB、DRM 信息帧的 EOTF 是 ST 2084、
   输出是 RGB、两种信息帧在发（出处见[输出位深与抖动](../../color/deep-color/testing.md)的“HDR 的画面回读”一节）。
3. 上一段第 5 条的 `CAPCHECK … verdict=PASS` 与 `capprobe wb display` 行的 `target`、`port` 都是 `<P>`；取帧期间
   `vp_raw` 前后没有新置 `POST_BUF_EMPTY`、`tail_dirty=0`，内核日志干净。
4. `gpudiag vop2` 的主表面与窗口写表只记录；AFBC 的判据仍按本文件“3840×2160 桌面打开 HDR 的判据”第 3 条。
5. 末步关 HDR、恢复 1920×1080@60 并保存，`RESULT` 行带 `saved=yes`。

Pixio 自己的菜单里也有一个 HDR 开关。它关着时，系统打开 HDR 之后桌面明显发灰（显示器按 SDR 显示 ST2084 编码的信号）；在 Pixio 的菜单里打开 HDR 之后颜色正常。看 HDR 画面之前先在显示器菜单里打开它（开发板实测）。切片 `wb-hdr4k` 取的是源端扫描出去的码，不受这个开关影响；这一项只在人看画面时核对。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-05 | 0.0.1105.158 | 开关不设与删开关后的读数与改动前相同。不通过：`HdrCaps` = 1 时 Pixio `hdrSupported=1`、`wideColorSupported=0`。系统在模式表生成之前查类型 19，这时 EDID 字节已在缓存，解析结果尚未写出，日志 `QUERYCOLORIMETRYOVERRIDES: target N refused … (EdidInfoValid 0)`，两个目标都被拒绝 |
| 2026-11-07 | 30.0.1106.2320 | `HdrCaps` = 1 时类型 19 对两个目标都回 `0x00000000`，没有 `refused` 行；Pixio `supported=1`、`hdrSupported=1`、`hdrUserEnabled=0`，`wideColorSupported` 仍为 0；Linkr 三项都是 0；线路格式不变。开关不设与删开关后都回 `0xc00000bb`，三项都是 0 |

## 打开 HDR 后 180 秒

`advcolor.ps1 -Set on -Target <P>` 之后，`activeColorMode` 当场变为 `HDR(2)`；此后每 10 秒读一次目标 `<P>`，180 秒内不得
回到 `SDR(0)`。180 秒的依据是注册表该行“正在做”记录的开发板实测：此前出现过约 71 秒后换回 SDR，在打开后 180 秒内
没有再出现，判为没有驱动侧诱因；再出现时取日志查明。切片 `open-hdr` 的 `stay` 一步按这一条判。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-HDR-HDR10[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列本模块的驱动代码与读数工具（`dispout.h`、`dispout_regs.h` 是共用头，`test/` 下的单测不写进来）。
`wb-hdr4k` 的画面由写回取帧判（`capprobe -method wb`），线上位深与 AVI、DRM 信息帧由寄存器判；切片不带 `Attended`，
自动批次收它。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_calc.c`、`gpu-win:driver/dispout_core.c`、`gpu-win:driver/dispout_flip.c`、`gpu-win:driver/dispout_hdmiqp.c`、`gpu-win:driver/dispout_mode.c`、`gpu-win:driver/qai.c`、`gpu-win:driver/dispout_vidpn.c`、`gpu-win:driver/dispout_edid.c`、`gpu-win:driver/dispout_edid.h`、`gpu-win:tools/board/advcolor.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `default` | 切片 | `DSP-HDR-HDR10:default` | — |
| `open-hdr` | 切片 | `DSP-HDR-HDR10:open-hdr` | — |
| `caps-off` | 切片 | `DSP-HDR-HDR10:caps-off` | — |
| `settimings-off` | 切片 | `DSP-HDR-HDR10:settimings-off` | — |
| `deepcolor-off` | 切片 | `DSP-HDR-HDR10:deepcolor-off` | — |
| `wb-hdr4k` | 切片 | `DSP-HDR-HDR10:wb-hdr4k` | — |

