# 立体 3D 的设计

本文件写 HDMI 1.4 帧封装、立体主表面与两个扫描窗口的规则。HDMI 1.4b 规范原文不是公开文档，本模块不引用未取得的条文；外部规则按 Linux 现行实现、WDDM/SDK 公开头与本项目已核对的代码路径写，逐条出处见 [platform.md](platform.md)。

## DSP-TOP-S3D-CAPS EDID 能力

`RkgS3dVsdbParse` 从 HDMI VSDB 块头起解析 3D 字段，字节次序与边界条件照 Linux `do_hdmi_vsdb_modes`：短块、缺 `HDMI_Video_Present`、延迟字节、3D 长度越界与最后一条缺 `3D_Detail` 都保留原因码。结果是 `Present`、`Multi`、`Mandatory`、前 16 个 SVD 的帧封装位图与原因码。EDID 里有多条 HDMI VSDB 时，3D 字段只取第一条带 `HDMI_Video_Present` 的块；深色位与最大 TMDS 仍按既有规则跨块合并。

`Fp3d` 在模式收集时逐条算好，重复时序按或合并。置位条件同时满足：模式逐行；它属于三条必备帧封装格式（1920×1080@24、1280×720@50、1280×720@60，按整数赫兹比较），或它的 SVD 序号被 `3D_Structure_ALL` × `3D_MASK` 覆盖，或逐条 `2D_VIC_order` 指到它且 `3D_Structure = 0`；并且 2 × 像素时钟不超过这台显示器的链路上限，也不超过源端 600 MHz。

不来自 SVD 的 DTD 用 `RKG_S3D_SVD_NONE`，只按必备三条判。`Stereo3d` 只在 `3D_Present = 1` 且收下的模式表里至少有一条 `Fp3d = 1` 时置位；被内部上限丢弃的模式不参与汇总。关键边界是“派生而不是新增”：显示器声明必备格式，只表示模式表里已有的这些 2D 模式可帧封装；EDID 原本没有 1080p24 或 720p50 时不会凭空补出来。

## DSP-TOP-S3D-VIDPN VidPN 与模式清单

- 只在 HDMI 目标且 `Stereo3d = 1` 时准备立体源；目标 2（DP）显式排除。第一个口归固件时链路能力不报立体、广色域或 HDR。
- 对每个能被某条 `Fp3d` 目标模式支持的源尺寸，把普通图形源模式（含可选 HDR 源格式）复制一份，只把 `Type` 改成 `D3DKMDT_RMT_GRAPHICS_STEREO`；尺寸、行距、格式集合不变。帧封装不缩放。
- 目标已 pin 时，源模式先受那条目标限制；源已 pin 立体时，目标模式集只留同尺寸、逐行、`Fp3d = 1` 的 HDMI 模式。过滤后为空时不创建空目标模式集，保留原集合。
- 配对门禁显式区分源是否已 pin：未 pin 是正常候选状态；已 pin 的普通图形不受立体门禁；已 pin 的立体源先核目标类型，DP 即使未 pin 目标也拒绝，HDMI 未 pin 目标仍可协商。
- 提交只收 `GRAPHICS` 与 `GRAPHICS_STEREO`；`GRAPHICS_STEREO_ADVANCED_SCAN`、TEXT、UNINITIALIZED 写原因拒绝。`GRAPHICS_STEREO` 的路径记 `Src[].Stereo = 1`，立体源同时接两个目标按复制拓扑拒绝。
- `Capabilities.Stereo` 只由 HDMI 目标的 `Stereo3d` 决定，不受 HDR 开关控制；广色域/HDR 两位仍按原开关规则叠加。
- 立体期间叠加能力对本源回 0 个平面，硬件光标形状入口回 `STATUS_UNSUCCESSFUL`；旧形状作废、硬件窗口关闭，由系统合成路径与软件光标接管。离开立体后的第一次能力/形状查询写恢复行，不凭空恢复旧形状。
- 立体目标（HDMI 且 `Stereo3d = 1`）上每次建好源模式集后写一行 D：`enum: path <源>-><目标> stereo source modes <n> (target not pinned)` 或 `(target pinned <宽>x<高> fp3d <0|1> interlaced <0|1>)`；`n` 为 0 时行尾写原因（没有可帧封装的同尺寸目标模式、pin 的目标模式不是逐行帧封装），复制源写 `the source drives two targets (clone)`。同一组（源、目标、是否已 pin、pin 的宽高与两位、是否加了）只写第一次，去重表 16 项，满后不再写新组合，只计数，第一次溢出写一行 D：`the stereo source mode log table is full`。系统的显示模式表只从这一步报的 `GRAPHICS_STEREO` 源模式得到 `Stereo` 位（[platform.md](platform.md#系统开放立体模式的条件)），这一行用来区分"驱动没报"与"系统没列"。原有的 I 行 `source <s> stereo source modes <n> for target <t>` 不变，仍只在条数变化时写。
- 系统一侧的两道门不在驱动里：dxgkrnl 在源处于 HDR 时从模式表去掉立体模式；DXGI 在系统立体开关为 0 时只带 `DXGI_ENUM_MODES_STEREO` 不列立体模式。驱动不改写这两项，也不调 `D3DKMTSetStereoEnabled`：开关是系统设置，归用户或系统组件。

## DSP-TOP-S3D-MODE 模式设置与信息帧

`RkgS3dTiming` 输入二维模式，输出给 VOP/PHY 的帧封装时序：像素时钟乘 2，`VDisplay/VSyncStart/VSyncEnd` 各加一次二维 `VTotal`，`VTotal` 乘 2；右视图起始行是原二维 `VTotal`，两个视图之间的有效空白行数是二维纵向消隐。水平参数、极性与 CTA VIC 不变。

输出时钟不是简单“立体就加倍”：`RkgDispCalcFpOutClockKhz` 只在立体源、模式 `Fp3d`、逐行三者同时成立时加倍；加倍或纵向字段装不下时在预检拒绝，一笔硬件不写。真正输出时钟统一传给 VP 时序、PHY 取档、链路计划、写回链路计划与音频字符率；点亮成功后才记 `PortAppliedStereo` 与 `PortOutClockKhz`。`RkgDispModeWireSame` 比较的不只是编码/位深：它按这次目标模式推出期望输出时钟与 VSI 状态，再对照 `PortOutClockKhz`、`PortAppliedStereo` 与 `VsiState`；同一二维时序但帧封装或非帧封装不同也按完整换模式处理。`PortOutClockKhz == 0` 只表示没有可信记录（固件输出或快照写回后），不能由二维 desired mode 反推当前硬件；此时期望帧封装必须完整重编程，期望非帧封装才可按固件/快照二维输出匹配。

AVI 仍按原二维模式的 CTA VIC 写。立体 VSI 与 HDMI VIC 厂商帧是两件事：本模块只在进出 3D 时写 3D/2D 厂商信息帧；HDMI 1.4b 四档高分辨率所需的 HDMI VIC 厂商信息帧仍然不发，AVI 的既有 `HDMI_NO_VSI` 规则不变。

VSI 写序照 Linux：清 `VSI_TX_EN` → 写三个内容字 → 清 `VSI_FIELDRATE` → 置 `VSI_TX_EN` → 读回内容与使能位。写 3D/2D 帧时，只有内容、field-rate 与使能位都读回无误才记 `3d frame packing` 或 `2d trailer`；明确关闭时只有 `VSI_TX_EN` 读回已清才记 `off`。写帧路径在写硬件后遇到访问拒绝或读回不匹配时记 `unknown`；关闭路径只在访问被拒时记 `unknown`，使能位确认仍置位或时钟守卫跳过都保持原状态。后续非立体编程仍补 2D 尾随帧，关停仍再清一次。DVI 接收端不启用帧封装，也不写 3D/2D VSI；从未进过立体的 HDMI 口不多写任何 VSI。

VSI 状态迁移按四条路径记：

| 路径 | 状态结果 |
|---|---|
| 写 3D/2D 帧 | 全部写入并读回无误才记请求的状态；内容打包前提失败、入口前提/映射失败或控制器三路时钟关闭都发生在写硬件前，状态保持；开始写硬件后访问被拒，或内容/使能读回不匹配，记 `unknown`；完整点亮把时钟守卫跳过当失败回滚，但状态仍保持 |
| 明确关闭 | `VSI_TX_EN` 读回已清才记 `off`；访问被拒记 `unknown`；读回确认 `VSI_TX_EN` 仍置位表示硬件确定还在发原帧，返回失败但状态保持；时钟守卫跳过发生在写硬件前，状态保持 |
| 时钟已关的关停路径 | 跳过关闭且一笔未写，不改成 `off`；日志写清 `state unchanged (not confirmed off)` |
| 快照 SNAP 写回 | `PortAppliedStereo` 与 `PortOutClockKhz` 归零；写回前 VSI 不是 `off` 就记 `unknown`，因为逐项写回没有 VSI 读回确认，不能假报硬件已停 |


## DSP-TOP-S3D-SURF 立体分配与核对

立体主表面是一个线性分配里的两个全尺寸视图：左视图在分配起点，右视图在 `RightOffset = ⌈pitch × height ÷ 4096⌉ × 4096`。UMD 生产布局把分配大小取成 `2 × RightOffset`；内核与打开方验收的是下限 `RightOffset + pitch × height`，不把生产布局等于 `2 × RightOffset` 当通用要求。1920×1080、pitch 7680 的 `RightOffset` 是 8 294 400；1280×720、pitch 5120 是 3 686 400。

`RKG_SURF_PRIV` 版本仍是 1、布局仍是 56 字节：`Flags` bit0 为立体，`ArraySize = 2`，原保留格同一偏移改名 `RightOffset`。非立体表面这三项的规则不变（`Flags` 与 `RightOffset` 为 0）。内核先按普通线性表面核格式、宽与行距，再按固定次序核未知 Flags、线性修饰符、层数、4 KiB 对齐、右视图下限与分配上限；合格分配的 `Stereo` 与 `RightOffset` 显式记入分配记录，并随翻页中断级快照、blit 查询和主表面记录带出。

## DSP-TOP-S3D-FLIP 翻页与扫描窗口

`RkgS3dWindows` 输出五种结论：`both views`、`mono on stereo`、`prefer right`、`left`、`temporary mono unexpected`。第一种桌面窗口扫左视图、右窗扫右视图；立体源上的单视图内容两个窗口都扫左视图；非立体源扫立体分配且 `PreferRight` 时只让主窗口扫右视图。`TemporaryMono` 只在立体源分支进入意外结论：本驱动不报 `ADVANCED_SCAN`，系统不应把它送来；作为最后的处理仍是两个窗口都扫左视图并首次写 `W`。

第 1 版 `SetVidPnSourceAddress`、第 1 版多平面入口与第 3 版入口的调用级标志换算成同一组内部位。右窗不是叠加层号，也不进多平面完成记账；它是本口池里第一个叠加窗口的一次借用。VidPN 提交在发布 `Src[].Stereo` 前非破坏性预约，借不到则整次提交在硬件未动前失败；提交失败只归还本次新借的窗口，成功后离开立体或源迁到另一个 HDMI 口时关窗归还。关窗必须读回确认；不能确认且右窗可能开着时，借用与硬件状态一起保留，池不把窗口再分给别人。

右窗写表的目标矩形是 `(0, RightLine, Width, RightLine + Height)`，源矩形是整个右视图，不缩放；`ScreenH = RightLine + Height`，不是 `RightLine × 2`。扫右视图前核 32 位边界与 VOP2 IOMMU 首页/末页。每帧路径和慢速模式切换/恢复重写都把桌面笔与右窗笔合进同一个写组，由同一笔 `CFG_DONE` 生效；排不出右表时整次失败，不写半个立体画面。慢路径写组超时先保守关右窗，再按桌面语义回滚。完成上报仍是一笔翻页一个完成。

`BltStereoUseRight` 只在 blt 源是立体分配时把源地址加 `RightOffset`；矩形仍按一个视图核。

## DSP-TOP-S3D-UMD 用户态分量

UMD 不用“层数、MiscFlags 或尺寸”猜测立体身份；`Resource` 在建立与打开时显式记录 `stereo_primary` 槽属性。建立条件：`pPrimaryDesc` 带 `DXGI_DDI_PRIMARY_STEREO`、`ArraySize = 2`、单 mip、单采样。层数不是 2 是 `E_INVALIDARG`；mip/采样或布局不满足是 `E_OUTOFMEMORY`；强制线性，不能线性扫描的格式（含只能 AFBC 扫描的 R10G10B10A2）拒绝。建立一个分配，`D3DDDI_ALLOCATIONINFO.Flags.Primary` 与 `.Stereo` 同置，大小取两个 `RightOffset`。

`Present` 的 Flip 帧置 `FlipStereo`，`PreferRight`/`TemporaryMono` 只在 Flip 时转成 flip-only 位；立体 Flip 必须以源子资源 0 表示整个两视图分配。Blt 到单目时，`PreferRight` 或源子资源 1 都表示右视图，置 `BltStereoUseRight`。`Blt1DXGI` 按源子资源取左/右层；拷贝式轮换对两个视图都拷，立体主表面随身份整体轮换。

打开方按与内核同一口径核对 `RKG_SURF_PRIV` 与分配大小，合格才恢复 `stereo_primary` 与数组层距。非立体主表面的私有数据与旧行为逐字段不变。

## 并发、IRQL 与加锁

- `dispout_s3d` 与 `dispout_calc` 的判定是纯函数，任意 IRQL 可调；不读寄存器、不取锁。
- EDID 解析与模式表在写缓存时完成；VidPN 报告与提交按快照判定，提交事务失败回滚到提交前状态。
- 右窗借还在 PASSIVE 的 VidPN 提交里做，翻页在 DIRQL 只读借用记录；写硬件经中断同步写组。
- 翻页、ISR 与恢复重写共享主表面记录的序号保护快照；右视图地址、立体位与 `RightOffset` 显式随记录保存，不在恢复时重新猜翻页标志。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只做帧封装 | 两个视图都是全分辨率，与 WDDM 的两个全尺寸视图一一对应；三条必备格式由 Linux 明确列出 | 上下或左右半宽（每个视图要缩成一半，主表面形状不同） | — |
| 只报 `GRAPHICS_STEREO` | 驱动总是两个视图一起扫；少一种 `TemporaryMono` 合法组合 | 报 `ADVANCED_SCAN` 后还要实现只扫左/右 | — |
| 右窗借第一个叠加窗口 | VOP2 一个窗口只能扫连续缓冲，帧封装两个视图隔一段有效空白 | 一个窗口扫整帧或第二个光标窗口 | — |
| 立体期间叠加回 0、硬件光标拒绝 | 叠加窗口已借给右视图；一个硬件光标不能按两个视图各画一次 | 立体期间继续报叠加或用硬件光标 | — |
| HDMI VSI 进 3D 发 3D、出 3D 发 2D 尾随 | Linux 注释指出有的接收端不能只靠停发信息帧切回 2D | 从来没进过 3D 的口也发，或离开 3D 后只停发 | Linux 注释 |
| `RKG_SURF_PRIV` 版本不变、原保留格改名 | 旧核对遇到置位会拒绝，不会错读；现有非立体数据不受影响 | 升版本并扩大结构，牵动所有长度核对 | — |
| 两个窗口同一写组、同一 `CFG_DONE` | 帧封装一帧同时输出两个视图，不能出现只换半幅的中间态 | 分别提交桌面与右窗 | — |
| 输出时钟显式记账 | PHY、链路、音频、固件写回与恢复都必须按真实加倍时钟判断 | 用二维时钟或本次 desired mode 反推当前硬件 | — |
