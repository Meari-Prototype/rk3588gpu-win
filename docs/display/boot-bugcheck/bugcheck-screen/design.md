# 蓝屏画面的设计

本文件写蓝屏两个 DDI 的数据来源、顺序、IRQL 规则、返回码与设计选择。

## 写哪块缓冲

蓝屏画面一律写一块事先备好的蓝屏缓冲：它由 PASSIVE 路径取页、建系统空间映射，并映射在 `vop_mmu` 自管区的 IOVA
`0x0100_0000`。`SystemDisplayEnable` 把每个要出画面的口的桌面窗口指到这块缓冲，`SystemDisplayWrite` 按锁存的 CPU 指针
逐行复制源图（`RkgDispPostBsEnableIova`、`RkgDispPostSystemDisplayWrite`，`driver/dispout_post.c`）。

不写正在扫描的主表面：扫描缓冲是光圈段里的散页，按 IOVA 经 `vop_mmu` 读，任意 IRQL 没有它们的 CPU 映射。蓝屏缓冲在
备的时候就建好系统映射，Enable 只改窗口寄存器。

`vop_mmu` 在接管时打开分页并置就绪，停机交回时由 `RkgDispDestroy` 经 `RkgDispIommuHandback` 先撤锁存、释放蓝屏缓冲，再关
分页、清就绪（见[停机交回 › 交回时的 vop_mmu 分页](../stop-handback/design.md#交回时的-vop_mmu-分页)）。就绪为 0 时不备
蓝屏缓冲，Enable 按"缓冲不存在"返回失败。

## 蓝屏缓冲的备与放

- 每次 `CommitVidPn` 与 `SetTimingsFromVidPn` 成功之后（`RkgDispCommitVidPnBody` 调 `RkgDispPostBsBufferSync`）按各目标
  当前模式取最大的 宽 × 4 × 高，按 4 KiB 页向上取整，纯函数是 `RkgDispCalcBsBufSize`（`driver/dispout_calc.c`）。模式
  1920×1080 与 3840×2160 一起时是 33,177,600 字节（8,100 页）；4096×2160 是 35,389,440 字节（8,640 页）。缓冲落在自管区
  的 IOVA `0x0100_0000` 起最多 48 MiB，更大的需要长度被拒绝。取页、系统空间写合并映射与写页表都在这一步
  （`RkgVopMmuSelfAlloc`）。`vop_mmu` 未就绪时不取。
- 备不了时写一行 `disp.post:` 的 `W`，写出原因（没有目标模式、最大一帧超过 48 MiB、或取页与映射失败）、目标数、需要的
  长度与上限；同一原因只写第一次，之后只计数。这时蓝屏不可用。
- 缓冲只增不减：需要的长度不大于现有的一块时什么都不做。需要变大时先清发布的指针、释放旧的一段、再取新的一段。同一个
  IOVA 只能有一段映射；提交时刻没有口在扫描这块缓冲（只有 `SystemDisplayEnable` 会切过去），先放旧的不会影响画面。两次
  之间 Enable 读到空指针，按"缓冲不存在"返回失败。
- 停机交回时先撤锁存（`BsActive` 为 0、`BsVa` 为空），再改指哑页、解除系统映射、还页（`RkgDispPostBsBufferFree`）。

## 出画面的目标清单

系统一次只对一个 target 调 `DxgkDdiSystemDisplayEnable`，文档要求驱动关掉或挡住其它显示器 [网页:
https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_enable]。
Enable 除了系统指定的目标，还把其余仍在出画面的目标一起指到同一块蓝屏缓冲，不论系统选中哪个目标，接在任一个在出画面的口
上的 Linkr 都能看到画面。清单由纯函数 `RkgDispCalcBsPick`（`driver/dispout_calc.c`）给出，入参是每个目标此刻的状态
（`RkgDispPostBsTargetState`，`driver/dispout_post.c`）：

| 目标 | 能当主目的地（系统指定它时） | 能当其余的一路 |
|---|---|---|
| 0（第一个口） | 恒可 | 恒可，但要有路径记录 |
| 1（第二个口） | 报进拓扑（`Hdmi1Port`）且接着显示器 | 同左，并且已点亮（`Port1AppliedValid`） |
| 2（DP） | 已点亮（`DpAppliedValid`） | 同左 |

- 源取为该目标提供画面的那一个（`Disp->Tgt[].Feed`，由 `RkgDispCalcMaskFeeds` 填写）。主目的地没有路径记录时退回同号源，
  这是拓扑记录缺失时的处理；其余各路没有路径记录时不进清单。
- 复制时几个目标由同一个源提供画面，各自写自己的窗口表，都指向同一块缓冲。
- 第二个口没点亮时那块分配可能已被释放，窗口表也指不出画面，因此"其余的一路"要求已点亮。

## 数据来源

两个 DDI 在任意 IRQL 运行，不能分配、不能获取锁、不能读可能分页的数据。所需数据全部由 PASSIVE 路径提前备好：

| 数据 | 字段 | 写方 |
|---|---|---|
| 各源的几何 | `Disp->Src[].Mode` | 接管与 `CommitVidPn` 写（`driver/dispout_post.c`、`driver/dispout_vidpn.c`） |
| 每个目标的供源与状态 | `Disp->Tgt[].Feed`、`Connected`、`Port1AppliedValid`、`DpAppliedValid` | 提交与连接态上报写 |
| 每口当前桌面窗口 | `Disp->Desk.DeskWin[]` | 接管时的换窗、桌面绑定与整组写回写（`driver/dispout_vop2.c`、`driver/dispout_mode.c`） |
| 蓝屏缓冲的 CPU 映射与长度 | `RkgDispPostBsBuf`（`driver/dispout_post.c`） | 提交之后备缓冲（`RkgDispPostBsBufferSync`）、停机交回释放（`RkgDispPostBsBufferFree`） |

Enable 不读 MST，也不取扫描地址的软件记录：画面不写主表面，正在扫哪一块与蓝屏无关。

## 顺序

Enable 的顺序（`RkgDispPostSystemDisplayEnable`，`driver/dispout_post.c`）：

1. 清零三个出参；任一出参为空时返回 `STATUS_UNSUCCESSFUL`。
2. 没有显示上下文（`GpuDisplay` 为 0）时返回 `STATUS_NOT_SUPPORTED`。
3. 按 `RkgDispCalcBsPick` 取清单（见上一节）。目标号不是 0、1 或 2，或系统指定的目标不能当主目的地时返回
   `STATUS_NOT_SUPPORTED`，一个寄存器都不访问。
4. Cluster 窗口电源域关着或正在关开（`PwrPdOff` 非 0，只在报告了显示组件、最后一个出帧的口关停之后出现）时返回
   `STATUS_UNSUCCESSFUL`，一个寄存器都不访问。下面几步都要读写窗口块，读关着的 Cluster 块会使整机停止响应，转储也写不
   出去；这时两个口都已关停，开域与点亮要等轮询、取锁，蓝屏路径做不了。WDK 要求打不开显示时让调用失败
   [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_enable]。
5. 清掉本驱动开着的叠加窗口（`RkgDispMpoBsClose`，`driver/dispout_mpo.c`）：只清窗口的 `WIN_EN`，再写本口的
   `CFG_DONE`。叠在桌面之上的叠加平面会盖住蓝屏画面。放在下面各步之前：后面任一步失败返回时，叠加窗口也已经关了。
6. 撤掉上一次的锁存：`BsActive` 为 0、每一路 `BsOtherActive` 为 0、`BsVa` 为空。
7. 核对蓝屏缓冲（`RkgDispPostBsEnableIova`）：缓冲不存在、主目标所接源的模式宽高为 0、或主目标整面 宽 × 4 × 高 大于缓冲
   长度时返回 `STATUS_UNSUCCESSFUL`。锁存值取主目标的模式：宽、高、行距 宽 × 4，格式恒为 `A8R8G8B8`。
8. 对清单里每个目标写一张线性整表，MST 是缓冲的 IOVA `0x01000000`，窗口宽高取该口所接源的模式与锁存值的较小者（该口比
   锁存值小时只显示左上角一块），行距是锁存宽 × 4（纯函数 `RkgDispCalcBsPlan`）。两个 HDMI 口写本口当前桌面窗口
   （`DeskWin[]` 所指的 ESMART2、CLUSTER2 或 CLUSTER1）的线性整表（`RkgDispVop2BsDeskTable`，`driver/dispout_vop2.c`：
   与每帧翻页同一个构造 `RkgDispVop2DeskTableBuild`，转换位按本口在出的编码，不按源可见性清使能位），目标 2 写 CLUSTER0
   的线性整表（`RkgDispPostBsPinDp`：读通道号与电源核对取点亮路径同一组纯函数，不写混合级），再各写本口的
   `CFG_DONE`。主目的地的表排不出来时返回 `STATUS_UNSUCCESSFUL`，这时主目的地一笔窗口寄存器都没写；其余目标排不出来时
   跳过。
   两个 HDMI 口的窗口几何取本口的窗口几何记录，与每帧翻页同一份。记录正赶上改写（蓝屏时别的处理器停在记录两次序号自增之间）
   时，每帧翻页按改写中拒绝、下一帧再排；蓝屏没有下一帧，这一支改按源尺寸 1:1 排表（纯函数 `RkgDispCalcDeskGeomUse`），
   不写日志。带缩放的桌面这时按源尺寸显示在左上角，不按改写中拒绝：拒绝会让主目的地整次返回失败、没有蓝屏画面。
9. 填 `BsSource`、`BsVa`、几何与格式，`BsOtherVa[]` 一律置空（所有口扫同一块缓冲，没有第二目的地），加屏障后置
   `BsActive` 为 1。
10. 返回模式：宽、高与格式 `A8R8G8B8`。

先置 `BsActive` 为 0 再改指针与几何，Write 不会读到新旧混合的一组值。

Write 的顺序（`RkgDispPostSystemDisplayWrite`，`driver/dispout_post.c`）：

1. `BsActive` 为 0（Enable 没有成功）时直接返回。
2. 取锁存的 `BsVa`；为空或源图为空时返回。
3. 用纯函数 `RkgDispCalcBsClip` 把源图矩形裁到锁存的宽高之内，得到目的起点与复制宽高；整体在屏外、零宽高或行距不够时返回。
4. 逐行 `RtlCopyMemory`。源行距取入参，目的行距取锁存值。
5. 每一路 `BsOtherActive` 为 1 时按它自己的几何再写一遍；Enable 不再置这些标志，这一步不写任何东西。
6. 加 `KeMemoryBarrier` 后返回：写合并内存在 VOP2 的 DMA 读之前可见。

## 显示器关闭期间的蓝屏

显示器被显式关闭期间（系统给显示子设备发了 D3），[显示器电源](../../monitors/monitor-power/README.md)（`DSP-MON-MPWR`）在
缺省配置下把两个口都关停：第二个口撤回输出，第一个口置 PHY0 的三个复位。这段时间发生蓝屏时第一个口没有画面：

- 本模块的两个入口不看 `PortPowerOff`。Enable 仍然锁存并写窗口表，Write 仍然把画面写进蓝屏缓冲；PHY0 在复位里，VP2 没有
  像素时钟，显示器收不到信号。
- 报告了显示组件（`DisplayRtpm` 为 1）时，最后一个出帧的口关停会随帧关掉 Cluster 窗口电源域（`PwrPdOff` 为 1）。这时
  Enable 返回 `STATUS_UNSUCCESSFUL`、一个寄存器都不访问（见"顺序"第 4 步）：窗口块读写不得，两个口也都没有画面。
- 本模块不重新点亮第一个口。点亮只有两条现成的路径：换模式六步（`RkgDispPort0SetMode`）与按快照写回
  （`RkgDispModeRestoreBody` 加 `RkgDispHdptxPhyRelock`，`driver/dispout_mode.c`、`driver/dispout_hdptx.c`）。两条都要获取
  `Disp->Lock`、映射 PHY0、GRF 与 CRU 的寄存器页、分配 PHY 的写入计划、睡眠轮询 `CFG_DONE` 并写日志。蓝屏入口在任意
  IRQL 运行，这几样都不能做；PHY0 的寄存器页没有常驻映射，驱动里没有不等待、不取锁的 PHY0 点亮序列可以复用。
- 第二个口随显示器关停时已撤回输出，同样没有画面。只有第一个口关着、第二个口仍在出图时，第二个口显示蓝屏画面。
- 显示器关着时系统提交的模式只记账：`RkgDispCommitPort1Mode` 记下 `Port1Applied` 并把 `Port1AppliedValid` 置 1，不写寄存器
  （`driver/dispout_vidpn.c`）。这时目标 1 仍进入清单，Enable 给待机中的 VP1 写一张窗口表与 `CFG_DONE`；VP1 不出帧，这一组
  写入没有画面，也不影响唤醒。

## 设备重启之后的蓝屏

重启 GPU 设备（`pnputil /restart-device`，或驱动更新）之后，第二个口的状态全部重新建立，不沿用重启之前的记录：

1. 停止设备时关掉第二个口（`disp.mode: port 1 off`：撤链路、关窗口、VP1 待机、PHY1 复位、恢复 `TX_ON`），释放蓝屏缓冲，
   销毁显示上下文。`Port1AppliedValid` 等字段随上下文一起释放。
2. 启动设备时第二个口保持关闭，只临时打开 PHY1 读 EDID，读完再复位（`disp.mode: port 1 edid while off`、
   `port 1 start: connected ... the os commit lights it`）。
3. 系统重新提交复制模式的 VidPN（源 0 同时接目标 0 与目标 1）。提交里第二个口按目标 1 的模式整次点亮
   （`disp.mode: port 1 mode change to ...`），点亮成功时置 `Port1AppliedValid`；同一次提交之后备好蓝屏缓冲
   （`disp.post: blue screen buffer ... taken and mapped at iova 0x01000000`）。
4. 第一帧可见之后绑定第二个口的桌面窗口（`disp.mode: port 1 bind (visibility)`）。

因此重启之后、第 3 步完成之前发生蓝屏时，蓝屏缓冲还没有备好，Enable 返回失败，第二个口也没有信号；第 3 步完成之后，目标 1
按点亮状态进入清单。开发板实测：同一个驱动包连续重启设备三次，每次重启之后都有第 3 步的点亮行，Linkr 截到第二个口的桌面。

Enable 与 Write 只写窗口寄存器、`CFG_DONE` 与蓝屏缓冲，不写时序、PHY、HDMI 控制器与时钟。蓝屏期间某个口没有 HDMI 信号
（Linkr 回 `snapshot failed`），说明这个口在 Enable 之前就没有输出，原因要在触发之前的内核日志里找，清单既不会造成、也不能
补救这种情况。

## 整卡复位之后、第一笔翻页之前的蓝屏

整卡复位（`DxgkDdiResetFromTimeout`）关掉扫描光圈的桌面窗口，并给三个目标都置上复位关窗标记（`RKG_DISP.Reset.TdrDeskHold`）：
复位之后窗口地址寄存器与翻页记下的主表面都是复位前的地址，系统已撤下它们的映射，复位之后的第一笔翻页之前，任何开窗
路径都不在这些地址上开窗（见[翻页 › 整卡复位之后桌面窗口的重开](../../scanout/flip/design.md#整卡复位之后桌面窗口的重开)）。

这段时间发生蓝屏时照样开窗：

- 每个目标写表之前，`RkgDispPostBsPinIova`（`driver/dispout_post.c`）经 `RkgDispDeskEnTake` 按蓝屏一支
  （`RKG_DISP_DESKEN_BUGCHECK`）向纯函数 `RkgDispCalcDeskEnPlan`（`driver/dispout_calc.c`）取处置。这一支对任何标记取值
  都回"开窗"，标记不动、不清多平面全关标记。
- 理由：蓝屏窗口的 MST 是蓝屏缓冲的 IOVA `0x01000000`（`RkgDispCalcBsPlan`），这块缓冲由 PASSIVE 路径事先取页、映射在
  `vop_mmu` 自管区，不在光圈之内，复位不撤它的映射。标记防的是在旧光圈地址上开窗，蓝屏路径不在旧地址上开窗；停机画面
  必须显示。
- 标记留着没有影响：蓝屏之后系统重启，不再有翻页。
- 处置不是"开窗"时这个目标一笔不写，主目的地按"窗口表排不出来"返回 `STATUS_UNSUCCESSFUL`。这是防御写法，按纯函数的规则
  不会出现。
- 取处置只读标记（`InterlockedCompareExchange`），不调 `RkgDispDeskEnDone`，不写日志、不拿锁，符合下一节的规则。

## IRQL 与加锁

两个 DDI 的 IRQL 是任意级 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_enable]。本模块遵守 DIRQL 规则：

- 代码与数据都在非分页内存。本驱动没有分页段。
- 不获取任何锁，不等待，不分配，不释放。
- 不写日志：IRQL 高于 DISPATCH 时日志被丢弃（`driver/log.c`）。
- 显示寄存器：不读 MST；清叠加窗口写各窗口的 `WIN_EN` 与本口 `CFG_DONE`；清单里每个目标写一张线性整表加本目标的
  `CFG_DONE`（三个目标全亮时三组）。不读回核对、不轮询提交位；不改时序、不访问 HDMI 控制器、不发 AUX、不调 PHY。
- 锁存字段由 Enable 写、Write 读，用 `InterlockedExchange` 与内存屏障定序。蓝屏缓冲的指针与长度由 PASSIVE 的提交路径写，
  Enable 只读（`ReadPointerAcquire`）。
- 不改 `DeskState` 与 `DeskWin`：这次调用之后系统重启，没有下一次翻页。
- 复位关窗标记只读不改（`InterlockedCompareExchange`），理由同上。

## 返回码

`SystemDisplayEnable` 只返回文档允许的值 [网页: 同一页]。

| 返回码 | 条件 | 系统的后续动作 |
|---|---|---|
| `STATUS_SUCCESS` | 已锁存缓冲与几何，出参已填 | 之后调 Write |
| `STATUS_NOT_SUPPORTED` | 没有显示上下文，或目标号不是 0、1 与 2，或目标 1 没有进拓扑、没有接显示器，或目标 2 没有点亮 | 按目标未连接处理 |
| `STATUS_UNSUCCESSFUL` | 出参为空；Cluster 窗口电源域关着或正在关开（`PwrPdOff` 非 0）；蓝屏缓冲不存在（`vop_mmu` 未就绪、还没有提交过、或备缓冲失败）；主目标的模式为 0；主目标整面装不下现有缓冲；主目的地的窗口表排不出来 | 可能调 `DxgkDdiResetDevice`，之后黑屏 |

`SystemDisplayWrite` 没有返回值 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_write]。

## 前置条件与被依赖

- 显示上下文存在，`GpuDisplay` 为 1。
- `vop_mmu` 已就绪，蓝屏缓冲已由提交之后的 PASSIVE 路径备好，主目标的模式装得下。
- 各源的几何已由 PASSIVE 路径填好。
- 被依赖：无。系统取得模式之后自行调 Write。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 按 `TargetId` 锁存为该目标提供画面的源 | 系统指定的是要显示停机画面的那个 target；复制或交叉供源时，目标号不等于源号。因此按 `Tgt[].Feed` 取源，拓扑记录缺失时才退回同号 | 一律按目标号取同号源，或一律锁存源 0 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_enable] |
| 其余在出画面的目标也指到蓝屏缓冲 | 系统只对一个 target 调 Enable；开发板上只能看到 Linkr 接的那个口 | 只处理系统指定的目标，其余口留旧画面 | [网页: 同一页] |
| 其余一路要求口在输出 | 显示器被拔掉或口没点亮时窗口表指不出画面，那块分配也可能已被释放 | 只看有没有路径就写 | [推断] |
| 另备一块蓝屏缓冲并切窗口 | 扫描缓冲是光圈段里的散页，任意 IRQL 没有 CPU 映射；切窗口只写寄存器 | 在 Enable 里映射散页，或每次映射都建系统映射 | 代码：`RkgDispPostBsBufferSync`、`RkgDispPostBsEnableIova`（`driver/dispout_post.c`） |
| 蓝屏缓冲只增不减，变大时先放旧的再取新的 | 同一个 IOVA 只能有一段映射；提交时刻没有口在扫描这块缓冲（只有 Enable 会切过去），先放旧的不会影响画面 | 每次提交都重建；同时保留两段 | 代码：`RkgDispPostBsBufferSync`（`driver/dispout_post.c`） |
| 所有口扫同一块蓝屏缓冲，不设第二目的地 | 各口按自己的窗口几何扫同一块缓冲，省一份内存与一次拷贝；Write 只写一遍 | 每个口各备一块 | 代码：`RkgDispPostBsEnableIova`（`driver/dispout_post.c`） |
| 一律写线性整表 | Write 按 32 位线性像素逐行复制；蓝屏缓冲是线性的，桌面原来按 AFBC 扫的口也按线性表指过去 | 按桌面布局分别处理 | 代码：`RkgDispCalcBsPlan`（`driver/dispout_calc.c`） |
| 每口窗口取该口模式与锁存值的较小者 | 各口模式可以不同；缓冲按主目标锁存的行距写，窗口不能超出写过的范围 | 各口按自己的模式整面扫 | 代码：`RkgDispCalcBsPlan`（`driver/dispout_calc.c`） |
| Enable 只用 PASSIVE 备好的 RAM 与已映射的 VOP2 窗口 | 任意 IRQL 不能分配，也不能读可能分页的数据 | 在 Enable 里映射或分配缓冲 | 维护者决定 |
| Write 用 CPU 逐行复制 | 当蓝屏由连续 TDR 引起时，GPU 状态未知，不能提交 GPU 操作 | 用 GPU 做位块传输 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_write] |
| 不动 GPU、不等复位 | 蓝屏路径在 HIGH_LEVEL 不能等待复位；VOP2 扫描独立于 GPU，不动 GPU 也能继续扫描 [推断] | 在 Enable 里复位 GPU 或取消全部 GPU 操作 | [推断] |
| 裁剪写成纯函数并有单测 | 越界写入会覆盖别人的内存；纯函数能在主机上覆盖边界 | 只靠调用方保证矩形在屏内 | 代码：`RkgDispCalcBsClip`（`driver/dispout_calc.c`） |
| 复位关窗标记置着时照样开窗 | 窗口指向自管区的蓝屏缓冲，不是复位前的光圈地址；停机画面必须显示；蓝屏之后没有翻页 | 标记置着时不开窗，等复位之后的翻页 | 代码：`RkgDispPostBsPinIova`（`driver/dispout_post.c`）、`RkgDispCalcDeskEnPlan`（`driver/dispout_calc.c`） |
| 不写日志 | 日志在 DIRQL 上被丢弃，写了也没有用；备缓冲与释放的日志在 PASSIVE 的提交与交回路径上 | 每个 DDI 记一行 | 代码：`driver/log.c` |
| 蓝屏时不重新点亮关着的第一个口 | 现成的点亮路径都要取锁、映射寄存器页、分配与睡眠等待，蓝屏入口不能做 | 在 Enable 里调换模式六步或按快照写回；另写一套不等待的 PHY0 点亮序列（没有在开发板上验证过的序列，PHY0 的寄存器页也没有常驻映射） | 代码：`RkgDispPostSystemDisplayEnable`（`driver/dispout_post.c`）、`RkgDispHdptxPhyRelock`（`driver/dispout_hdptx.c`） |
| 只返回 32 位 RGB | 蓝屏缓冲按 `A8R8G8B8` 逐行写，VOP2 窗口也按 32 位像素配置。文档两页对源图格式的说法矛盾，取舍见 [reference.md](reference.md#接口) | 按提交格式返回 | [网页: 同一页] |
