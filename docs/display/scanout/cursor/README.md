---
id: DSP-SCAN-CURS
title: 硬件光标
paths:
  - driver/dispout_cursor.c
  - driver/dispout_vop2.c
  - driver/dispout_calc.c
  - driver/dispout_mpo_calc.c
  - driver/dispout_post.c
  - driver/dispout_regs.h
  - driver/dispout_core.c
  - driver/dispout_mode.c
  - driver/qai.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_scan_k.h
  - driver/ddi.c
---
# 硬件光标

用图层显示鼠标光标。开关 `HwCursor` = 1 时，两个口各在桌面之上叠一层光标图层：第一个口用 ESMART3，第二个口用
ESMART1。驱动向系统报硬件光标能力；系统把指针的形状与位置交给两个指针 DDI，驱动把形状转成 ARGB 写进光标缓冲，
按位置写光标窗口。扩展模式下指针在哪一台，就由哪个口的光标窗口显示；复制模式下一个源接两个口，两个口各开一个
窗口。本模块按五套机制分成五个微模块。

## 职责

- 用 `Parameters\HwCursor` 决定是否启用，缺省 1；显式设 0 才改用软件光标。
- 取 64 KiB 作光标缓冲，两个口的光标窗口共用它。`vop_mmu` 未就绪时光圈不可用，硬件光标不开，系统画软件光标；就绪后由驱动取 64 KiB 非分页页并映射在自管区的 IOVA `0x00400000`。
- 两个口的光标窗口作本口最上层的普通平面，采用同一条绑定与撤回：第一个口的 ESMART3 在设备启动时绑、停止设备时撤回；
  第二个口的 ESMART1 每次桌面窗口绑上之后绑定、桌面窗口解绑之前撤回。撤回值在写前读出。
- 第一个口的光标图层绑上时，在驱动能力里报硬件光标：64×64，单色、彩色、带掩码彩色三种。
- 应答 `DxgkDdiSetPointerShape`：把三种形状转成预乘 ARGB，写进缓冲里 VOP2 没在扫描的那个槽。形状按源各记一份。
- 应答 `DxgkDdiSetPointerPosition`：按每个口桌面窗口的几何裁剪、平移或缩放，写这个源接着的每个口的光标窗口的
  扫描地址、尺寸与位置；隐藏时关窗口。
- 换模式失败与 10 秒重写回的整组写回之后，写回那一笔提交确认自清时按同一条绑定路径重绑第一个口的光标，按当前
  形状与位置重开窗口；没自清时不重绑，记为不可用。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 绑定计划与写前核对 | `DSP-SCAN-CURS-PLAN` | 按图层的层序计划把光标排在本口最上面的槽，按槽表算混合器；核对窗口关着、电源域与 AXI 读通道号 | `driver/dispout_vop2.c` 的 `RkgDispCursorLayerBind` 前半；`driver/dispout_calc.c` 的 `RkgDispCalcCursorPlan`、`RkgDispCalcLayerPlan`、`RkgDispCalcMixer`；`driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoWinIds`、`RkgDispCalcMpoWinLiveIds`、`RkgDispCalcMpoPoolOpen` |
| 绑定、重绑与撤回 | `DSP-SCAN-CURS-BIND` | 两个口同一条路径：写组经中断同步提交、读回；撤回写回绑定前的值；整组写回之后重绑 | `driver/dispout_vop2.c` 的 `RkgDispCursorLayerBind`、`RkgDispCursorLayerUnbind`、`RkgDispCursorLayerForget`；`driver/dispout_cursor.c` 的 `RkgDispCursorStart`、`RkgDispCursorStop`、`RkgDispCursorPortRefresh`、`RkgDispCursorPortClosed`；`driver/dispout_calc.c` 的 `RkgDispCalcWinTableIds`、`RkgDispCalcWinTableYuv`、`RkgDispCalcPreScanRebase` |
| 形状 | `DSP-SCAN-CURS-SHAPE` | 三种指针形状转成预乘 ARGB，逐行写进 VOP2 没在扫描的槽；按源各记一份 | `driver/dispout_cursor.c` 的 `RkgDispSetPointerShape`；`driver/dispout_calc.c` 的 `RkgDispCalcCursorShapeCheck`、`RkgDispCalcCursorShapeRow`、`RkgDispCalcCursorPorts`、`RkgDispCalcCursorFreeSlot` |
| 位置 | `DSP-SCAN-CURS-PLACE` | 按每个口桌面窗口的几何裁剪、平移或缩放，写扫描地址、尺寸、位置与 `WIN_EN`；状态没变时零写入 | `driver/dispout_cursor.c` 的 `RkgDispSetPointerPosition`、`RkgDispCursorApply`、`RkgDispCursorWant`；`driver/dispout_calc.c` 的 `RkgDispCalcCursorPlace`、`RkgDispCalcCursorPlaceGeom`、`RkgDispCalcCursorWindowWritesWin` |
| 整组写回之后 | `DSP-SCAN-CURS-AFTER` | 写回之后按提交是否自清决定重绑或记为没绑；开关为 0 时改调图层池 | `driver/dispout_cursor.c` 的 `RkgDispCursorAfterRestore`、`RkgDispCursorAfterPowerOn`；`driver/dispout_calc.c` 的 `RkgDispCalcCursorAfterRestore` |

## 边界

- 主表面的扫描地址与每帧翻页归[翻页](../flip/README.md)。
- 第一个口的接管、VP2 时序与扫描地址寄存器归[第一个口接管](../port0-takeover/README.md)。
- 第一个口的快照项表、取快照与整组写回归[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)。那张表里有状态 A 下
  光标改到的 6 项（混合器 6 的四个 Alpha、ESMART3 的 `REGION0_CTRL` 与 `CTRL0`），整组写回按它们恢复；本模块的撤回不读
  快照，写回绑定前读出的值。整组写回之后的光标一步由那边调到本模块。
- 层序寄存器的写法（`RkgDispVop2OvlApply`）与两个共享寄存器最后写入的值（`RkgDispVop2OvlRead`）归
  [视频端口与图层](../../hdmi/vp-layers/design.md)。
- 第二个口的图层与 VP 时序归[视频端口与图层](../../hdmi/vp-layers/README.md)。
- 光标缓冲的预留、段描述与段长归[光圈段与 `vop_mmu` 映射](../../../kmd/memory/scanout-segment/README.md)。
- 驱动能力里其余各项归适配器查询（`driver/qai.c`）；本模块只管光标那三项。
- 垂直同步与扫描行归[垂直同步中断](../vsync/README.md)与[扫描行查询](../scanline/README.md)。
- 多层叠加归[多平面叠加](../../mpo/plane-flip/README.md)；开关 `HwCursor` 为 0 时 ESMART3 与 ESMART1 的读通道号、
  总线号与窗口延迟归[图层池](../../mpo/layer-pool/README.md)，为 1 时图层池不报这两个窗口；颜色处理归
  [颜色与 Gamma](../../color/README.md)。
- 每个口桌面窗口的几何记录（源宽高、桌面在本口有效区里的目标矩形与缩放）归
  [视频端口与图层](../../hdmi/vp-layers/README.md)与[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)；
  本模块只读它。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_cursor.c` | 启停（`RkgDispCursorStart` 取缓冲、清成透明、绑定；`RkgDispCursorStop` 打计数、解绑）、整组写回之后的光标一步 `RkgDispCursorAfterRestore`、两个指针 DDI、第二个口图层绑上之后的重写 `RkgDispCursorPortRefresh`；开关为 0 时启停与写回之后改调图层池的启用与撤回 |
| `driver/dispout_vop2.c` | 光标图层的绑定、撤回与整组写回之后的改记录 `RkgDispCursorLayerBind`、`RkgDispCursorLayerUnbind`、`RkgDispCursorLayerForget`；第二个口由端口 1 的桌面绑定末尾与解绑开头调；写组的预算、日志与读回 `RkgDispVop2GroupPredict`、`RkgDispVop2GroupLog`、`RkgDispVop2GroupCheck` |
| `driver/dispout_calc.c` | 纯函数：两个口的绑定计划 `RkgDispCalcCursorPlan`；读通道号与转换位并进窗口写表；port mux 改了之后的 pre-scan；读回比对；快照项表里光标的 6 项；停止设备的光标一步；形状转 ARGB、位置裁剪与按桌面几何的放置、窗口写表、源到口的判定、新形状的槽、整组写回之后的处置；混合器编号 `RkgDispCalcMixer` |
| `driver/dispout_mpo_calc.c` | 读通道号表 `RkgDispMpoChan`（两个口的光标窗口、图层池与桌面绑定同一张）；窗口身份三笔 `RkgDispCalcMpoEnableIds`；开着的窗口现在用着的号 `RkgDispCalcMpoWinLiveIds` |
| `driver/dispout_post.c` | 交回之前确认两个口的光标窗口都关着 |
| `driver/dispout_regs.h` | 光标的窗口、尺寸、缓冲长度、快照项用的混合器号与 Alpha 的四个值、计划的结构体与结果码；槽、指针标志、形状的拒绝原因、放置结构体、写回之后的处置码；混合器编号的结构体与结果码 |
| `driver/dispout_core.c` | 读开关、在接管之后调启动、在停止设备的光标一步调停止 |
| `driver/dispout_mode.c` | 换模式失败、10 秒重写回与停止设备的写回之后调光标一步，并把写回那一笔是否自清传过去 |
| `driver/qai.c` | 驱动能力里的 `MaxPointerWidth`、`MaxPointerHeight`、`PointerCaps` |
| `driver/dispout.h` | 开关名与缺省；两个 DDI 入口 `RkgDispSetPointerShape`、`RkgDispSetPointerPosition` 的原型 |
| `driver/dispout_state.h` | `RKG_DISP_CURSOR`、两个口的光标图层状态 `RKG_DISP_CURSOR_LAYER`（绑没绑、被拒、撤回值）、`RKG_DISP` 的 `Pointer` 子结构（缓冲地址与形状位置一组）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_scan_k.h` | `dispout_cursor.c` 一节的原型（`RkgDispCursorStart`、`RkgDispCursorStop`、`RkgDispCursorLayerBind` 等）；只经 `driver/dispout.h` 包含 |
| `driver/ddi.c` | `GpuDisplay` = 1 时把两个指针 DDI 挂进初始化数据表 |

## 绑定与撤回

两个口的光标图层采用同一条路径（`driver/dispout_vop2.c` 的 `RkgDispCursorLayerBind`、`RkgDispCursorLayerUnbind`）。
光标窗口是本口最上层的普通平面，与 Linux 的光标平面同一口径：层序与混合器按图层的同一套计算，窗口按写表写
[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2135-2312]。

时机：

- 第一个口在设备启动时绑：`RkgDispStart` 接管扫描地址之后、点亮第二个口与启动热插拔线程之前调 `RkgDispCursorStart`。
  就绪后取 64 KiB（自管区的页与 IOVA 映射）清成 ARGB 全 0；未就绪硬件光标不开。取不到就不绑，系统仍然用
  软件光标；就绪后取不到时也不开硬件光标：分页开着，寄存器写物理地址就是页错误。
- 第二个口在每次桌面窗口提交确认之后绑，在桌面窗口解绑之前撤回。第二个口的输出会随热插拔、换模式与显示器电源关掉
  再点亮，待机的口不取影子寄存器。
- 第一个口在停止设备的光标一步撤回，排在两条线程停下之后、整组写回之前（见[第一个口的模式切换 › 停止设备的先后](../../hdmi/port0-mode-switch/design.md#停止设备的先后)）；
  停止设备关叠加窗口之前再撤回一次第二个口，已撤回时是空操作。

绑定：

1. 计划（纯函数 `RkgDispCalcCursorPlan`）：以两个共享层序寄存器最后写入的值为底（`RkgDispVop2OvlRead`）。
   - 层序按 `RkgDispCalcLayerPlan`（与第二个口的桌面绑定同一个函数）：光标窗口已在本口槽区间里时槽与 port mux 不变；
     不在时排到区间末尾、port mux 加 1，下一口的槽不够时拒绝。
   - 光标要在本口最上面的槽，桌面窗口要在本口的槽区间里；光标窗口在别的 VP 的槽里时拒绝（不在 VP 之间搬窗口）。
   - 混合器按计算出的层序取，规则见 [platform.md › 光标用的混合器](platform.md#光标用的混合器)。开发板状态 A 下第一个口
     的 ESMART3 在槽 7、用混合器 6（`0x6B0`），第二个口的 ESMART1 在槽 3、用混合器 2（`0x670`）。
2. 只读核对，与图层池启用叠加窗口同一个判定（`RkgDispCalcMpoPoolOpen`）：光标窗口关着；ESMART 电源域开着；光标窗口
   在读通道号表（`RkgDispMpoChan`）里的两个号，与同一条总线上开着的每个窗口现在用着的号都不同（按寄存器现值，
   `RkgDispCalcMpoWinLiveIds`）。开着的窗口正在取数，驱动不改它的号。
3. 记撤回值：混合器的四个 Alpha 每次绑定都重读；`CTRL1` 只在第一次绑定前记一次。
4. 层序要改时先按 Linux 的次序写层序（`RkgDispVop2OvlApply`，见[视频端口与图层](../../hdmi/vp-layers/README.md)）。
5. 写组：窗口身份三笔（`RkgDispCalcMpoEnableIds`：`CTRL1` 的两个读通道号并进窗口写表的 `CTRL1`
   一笔，`AXI_CTRL` 的总线号与 `SMART_DLY_NUM` 里本窗口的一字节与现值不同时才写）、混合器的四个 Alpha、关着的窗口
   11 笔（扫描地址指全透明的槽 0，线路格式的 R2Y 与 CSC 并在 `CTRL0` 那一笔里），层序改了时另有 `BG_MIX_CTRL` 的
   `bg_dly` 与按差值改写的 `PRE_SCAN_HTIMING`。写组连同本口 `CFG_DONE` 经中断同步一笔写完（`RkgDispVop2CommitSync`），
   与 DIRQL 的翻页串行。
6. 等提交位自清，按写组逐笔读回，同一寄存器写了两笔的只比最后一笔。提交没确认或读回不一致时当场撤回、记为不可用。
7. 绑上之后按接到这个口的源当前的形状与位置把窗口写一遍（`RkgDispCursorPortRefresh`）。

撤回：

1. 关窗口：`REGION0_CTRL` 只清 `WIN_EN`，一个写组连同本口 `CFG_DONE`，等窗口关掉。
2. 混合器的四个 Alpha 写回绑定前的值，`CTRL1` 只把两个读通道号写回第一次绑定前的值；一个写组，等自清。
3. 层序、port mux、`BG_MIX_CTRL` 与 `PRE_SCAN_HTIMING` 不写回，与桌面窗口撤回同一口径：回收一个槽要连带挪后面口的槽。
   第一个口停止设备时，随后的整组写回按快照恢复层序。总线号与窗口延迟不写回，与图层池撤回叠加窗口相同。

- 第一个口的绑定与撤回在设备启停的单线程里调，热插拔线程与重写回线程都没在运行，不拿 `Disp->Lock`；调用者持 GPU 的
  `CtlLock`，不能反序拿。第二个口与整组写回之后的重绑在 `Disp->Lock` 里调。
- 绑定被拒或失败时记为不可用（`CursorLayer[].Failed`）：接着这个口的源不收形状，系统对那个源画软件光标。第二个口在
  下一次桌面窗口绑上时再试一次。同一原因连续出现时取值行与结论行只写第一次，之后只计数。
- 换模式失败与 10 秒重写回按快照原样写回整组项时，光标窗口被关掉；写回那一笔提交确认自清后按同一条绑定路径重绑，
  没自清时不重绑、记为不可用，见 [design.md › 整组写回之后](design.md#DSP-SCAN-CURS-AFTER%20整组写回之后)。
- 写表、撤回值与选窗口的理由见 [platform.md](platform.md)。形状、位置、提交与并发见 [design.md](design.md)。
- 第二个口的光标图层与层序要改的那一支未上板验证，见 [testing.md](testing.md)。

## 整屏变黑的原因与修法

ESMART2 与 ESMART3 都在 AXI 总线 1。每个窗口的 YRGB 与 UV 读通道号必须与同总线的其它窗口不同。固件把两个窗口的
`CTRL1` 都留成 `0x0000D0C0`，即 YRGB `0x0C`、UV `0x0D`；打开光标后两个窗口的读数据发生冲突，第一个口整屏变黑。
依据见[显示控制器 VOP2 与 HDMI › AXI 总线与读通道号](../../../external/vop2-hdmi/README.md#AXI%20总线与读通道号)。

开发板实测：ESMART3 关着时把它的 YRGB 号改成 `0x0A`、UV 号改成 `0x0B`，与开窗口同一笔提交；`CTRL1` 从 `0x0000D0C0`
变成 `0x0000B0A0` 后，光标正常显示并跟随移动，桌面不再变黑。

驱动的做法：光标窗口的两个号只取读通道号表（ESMART3 是 `0x0A`/`0x0B`，与图层池、桌面绑定同一张表），并进绑定写表的
`CTRL1` 一笔，不改正在扫描的窗口。同一条总线上开着的窗口现在用着的号与它重叠时拒绝绑定。撤回只恢复首次绑定前的两个
通道字段。缺省打开的这一支已上板验证：绑定写入 `0x0000B0A0`、读回 0 处不一致，光标跟随移动、桌面不黑，见
[testing.md](testing.md) 的验证记录。未验证的是另一支：开着的窗口用着 `0x0A`/`0x0B` 时拒绝绑定。

## 开关

| 名称 | 取值 | 缺省 | 含义 | 生效时机 |
|---|---|---|---|---|
| `HwCursor` | 0 / 非 0 | 1 | 非 0 = 两个口各叠一层光标图层，缓冲 64 KiB（未就绪硬件光标不开，就绪后是自管区的一块），第一个口绑上后报硬件光标 | 启动设备时读一次，只在 `GpuDisplay` = 1 时读 |

- 开关为 0 时：不扣段，光标功能自己不写光标窗口与层序寄存器；两个指针 DDI 返回成功、不做动作，不报光标能力；
  整组写回之后的光标一步也不做。
- 开关为 0 时 ESMART3 归[图层池](../../mpo/layer-pool/README.md)：设备启动时按池启用它，写两个读通道号
  `0x0A`/`0x0B`、总线号与窗口延迟；停设备、整组写回之后按池撤回或重新启用。窗口的内容与 `WIN_EN` 归每帧翻页。
- 但 `FirstPortModeset` = 1 时，整组写回仍写这几个寄存器，写的是启动时读到的原值。整组写回发生在停止设备、
  换模式失败与 10 秒重写回时。涉及的项是 ESMART3 的 `REGION0_CTRL`、`CTRL0`，光标混合器 6 的 Alpha
  （`0x6B0`～`0x6BC`）与 `OVL_LAYER_SEL`。
- 启动日志总是写出开关值与来源。未设时显示 `default`，注册表显式设值时显示 `registry`。

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `disp: HwCursor 1 (default): cursor layer on port 0 after the takeover` | I | 开关值与来源；注册表设值时来源为 `registry` |
| `vopmmu: self buffer 0000000000400000+0x10000 taken (16 page(s), write-combine, below 4 GiB) and mapped into the page table` | I | 就绪：光标缓冲取到并映射在 IOVA `0x00400000` |
| `vopmmu: self buffer 0000000000400000+0x10000 now reads the dummy page in the page table; its pages and system mapping are released` | I | 停止设备：缓冲改指哑页并还页 |
| `disp.cursor: hardware cursor not started: the vop_mmu aperture is ready but the 64 KiB cursor buffer could not be taken and mapped at iova 0x00400000 …` | W | 就绪但取页或写表失败；不退回块尾，系统画软件光标 |
| `disp.vop2: cursor bind (port P): window W at slot S on top of the desktop window D (slot S), mixer M at 0x…; layer order unchanged\|changes (ovl_layer_sel … -> …, ovl_port_sel … -> …)` | I | 计划：光标窗口、槽、桌面窗口、混合器与层序要不要改 |
| `disp.vop2: cursor bind (port P): ovl_layer_sel …, ovl_port_sel …, cursor window W, desktop window D (slot S); plan 原因: slot …, port mux … -> …` | W | 计划拒绝时的取值；同一原因连续出现时只写第一次 |
| `disp.vop2: cursor bind (port P): window W read ids yrgb … uv … (bus B) overlap window X, which is on and reads with id register @0x… 0x…: yrgb … uv …` | W | 读通道号与同一总线上开着的窗口重叠 |
| `disp.vop2: cursor bind (port P): window W region0_ctrl win_en …, sys_pd_ctrl …, sys_status0 …` | W | 只读核对不过时的取值 |
| `disp.vop2: cursor bind: 名称 @0x…: 0x… -> write 0x… (mask 0x…)` | I | 写组逐笔：写前的软件缓存值与写入的整字 |
| `disp.vop2: cursor bind: readback mismatch 名称 @0x…: wrote 0x…, read 0x…` | W | 提交确认后的一处不一致，每处一行；名称是 `alpha src_color_ctrl` 一类或窗口那笔的名字 |
| `disp.vop2: cursor bind (port P): window W ctrl1 @0x… … -> … (axi read ids yrgb … uv …, bus B), axi_ctrl … -> …, smart_dly … -> …, alpha @0x… … -> …, rgb\|yuv… conversion; cfg_done confirmed (polls …), 0 mismatch(es)` | I / W | 写入、提交与读回的结论 |
| `disp.vop2: cursor layer bound: window W on port P slot S above the desktop window D (slot S), buffer pa …, mixer M at 0x… (writes and readback match); …` | I | 绑定成功；窗口先关着。`buffer pa` 是扫描地址：槽 0 的 IOVA `0x00400000` |
| `disp.vop2: cursor bind (port P) rejected: 原因; pointer shapes of the source on port P are declined …` | W | 绑定被拒或失败，接着它的源改由系统画软件光标；同一原因连续出现时只写第一次，行里带累计次数 |
| `disp.vop2: cursor unbind (port P): window W closed, commit …; mixer alpha @0x… written back …, ctrl1 read ids written back to the values before the first bind (-> 0x…); commit …; readback region0_ctrl … (win_en 0); the layer order is kept` | I / W | 撤回；整组写回之后没重绑时只写回读通道号（`was already closed by the write back`） |
| `disp.cursor: cursor layer on: esmart3 bound to port 0, buffer … 0x… len 0x… (cleared to transparent); pointer caps reported, shapes go to slots 1 to 3 of the buffer; …` | I | 启动完成；来源处是 `iova mapped by the vop page table`（扫描地址是 IOVA） |
| `disp.cursor: cursor layer deferred on port 0: port 0 is not scanning yet (PortPowerOff …, Port0LeftOff …, Port0VpStandby …), buffer iova\|pa 0x… len 0x… reserved and cleared; esmart3 binds when port 0 lights up` | I | 启动时第一个口不出帧：缓冲已取到并清成透明（就绪时连同 IOVA 映射一起保留），不计为绑定拒绝 |
| `disp.cursor: cursor layer on: esmart3 bound to port 0 after light-up (buffer iova\|pa 0x…)` | I | 第一个口点亮或唤醒恢复出帧之后补绑；就绪时扫描地址是 IOVA `0x00400000` |
| `disp.cursor: cursor layer was never bound (port 0 did not light up); buffer iova 0x00400000 unmapped and released` | I | 停止设备时推迟的绑定一直没补上：就绪时的缓冲照样改指哑页并还页，下一次启动可以重新取这段 IOVA |
| `disp.cursor: port 1 cursor layer bound: window written from the current shape and position of source S (N write(s), window on\|off)` | I | 第二个口绑上之后按当前形状与位置写窗口 |
| `qai: DRIVERCAPS pointer caps 0x7, max 64x64 (hardware cursor on port 0)` | I | 上报了硬件光标能力 |
| `disp.cursor: shape #N: source S flags 0x… WxH pitch P hot (x,y) -> slot K pa 0x… (premultiplied argb), ports 0xM: port 0 window on\|off at (x,y) WxH, port 1 window on\|off at (x,y) WxH, N write(s)` | I | 收下一个形状；`ports` 是这个源接着的口的位图；`pa` 是槽的扫描地址（未就绪时物理地址，就绪后 IOVA）；前 16 次逐条，之后每 256 次一条 |
| `disp.cursor: SetPointerShape declined: source S flags 0x… WxH pitch P hot (x,y): 原因 (target 0 feed … layer usable …, target 1 feed … layer usable … bound …, target 2 feed … no cursor layer, rotation …, xor pixels …); the installed shape of this source is dropped …; STATUS_UNSUCCESSFUL, …` | W | 不收这个形状，这个源改由系统画软件光标；同一原因只写第一次。`target 2 feed` 是为目标 2（DP）提供像素的源（没有报告目标 2 时是 255）；它等于 `S` 时原因是 `a target the source is shown on has no usable cursor layer (the dp target, target 2, never has one)` |
| `disp.cursor: position #N: source S (x,y) visible V -> port 0 (feed F) window on\|off at (x,y) WxH slot K, port 1 (feed F) window on\|off at (x,y) WxH slot K, N write(s)` | I | 位置；前 16 次逐条，之后每 256 次一条 |
| `disp.cursor: port P cursor window on at (x,y) WxH from (x,y) WxH of slot K (source S), N write(s)` | I | 一个口的光标窗口由关到开；前一组是显示的位置与尺寸，后一组是从槽里取的那一块 |
| `disp.cursor: port P cursor window off: 原因, N write(s)` | I | 一个口的光标窗口由开到关 |
| `disp.cursor: port P cursor window stays off: 原因 (取值) (reason logged once, later ones counted)` | I | 一个口的窗口该开没开，每个口每个原因只写第一次 |
| `disp.cursor: after the port 0 write back (commit-fail\|retry\|stop): layer was bound B, visible V -> 处置` | I | 整组写回之后的光标一步；重绑走绑定的同一组日志行 |
| `disp.cursor: cursor stays unbound after the port 0 write back (commit-fail\|retry): restore commit not confirmed (cfg_done did not self clear, …); no rebind, …` | W | 写回那一笔提交没自清，不重绑、记为不可用，之后形状 DDI 返回失败、系统画软件光标 |
| `disp.cursor: pointer counts: shape N (taken N; declined: flags …, size …, pitch …, pixels …, xor …, unbound …, source …, rotation …), position N (N with register writes), window stays off on either port N (…)` | I | 停止设备时的计数；窗口该开没开的各项是两个口之和 |
| `disp.cursor: cursor layer off: esmart3 unbound from port 0 (window closed, mixer alpha and read ids written back; …)` | I | 停止设备的光标一步 |
| `disp: SetPointerPosition: HwCursor is 0 (no hardware cursor), nothing to do -> STATUS_SUCCESS` | I | 开关为 0 时每个 DDI 第一次被调 |

计划的拒绝原因：参数（端口、桌面窗口不认识或就是光标窗口）、本口或下一口的 port mux 编码不合格、光标窗口在别的 VP 的
槽里、本口没有可加的槽或桌面窗口不在本口的槽里、槽表推不出混合器、光标窗口在本口但不在最上面的槽。

形状的拒绝原因：标志、尺寸、行距、像素指针、反色像素、源接着的目标里有一个没有可用的光标图层（含接着目标 2）、源
没有接任何一个目标、源带旋转。

第二个口计划的拒绝原因：第二个口没有可用的槽区间、ESMART1 不归 VP1、ESMART1 或桌面窗口不在第二个口的槽区间、
ESMART1 的槽不高于桌面窗口的槽、槽表推不出混合器。

## 测试

主机单测 `DSP-SCAN-CURS`～`DSP-SCAN-CURS` 覆盖绑定、形状、位置、写回后的重绑与源到口的判定；`DSP-SCAN-CURS` 覆盖窗口该不该开的判定；`DSP-SCAN-CURS` 覆盖
按桌面几何的放置与缩放、第二个口的窗口写表与绑定计划；`DSP-SCAN-CURS` 覆盖两个开关的缺省值、AXI 通道冲突、写表合入与
撤回。开发板判据包括缺省启动、桌面不黑、720p/1080p 换模式、显式关闭后的软件光标，以及第二个口与复制模式下的
光标。命令、判据与验证记录见 [testing.md](testing.md)。

## 已知的硬件能力

- 显示控制器没有独立的光标寄存器组。光标是一个普通叠加窗口，与桌面图层共用窗口寄存器，层序靠混合槽排到桌面之上。
  寄存器序列、层序、Alpha、位置与缩放的口径见[显示控制器 VOP2 与 HDMI › 叠加图层与光标](../../../external/vop2-hdmi/README.md#叠加图层与光标)。
- 开发板固件把 8 个混合槽按 4/4 分给 VP1 与 VP2，ESMART3 已在 VP2 的槽 7、归 VP2。这种布局下叠光标不用改层序、
  port mux、背景延迟与预扫描，只开这个窗口。
- 7 个混合器的 Alpha 寄存器在 `0x650`～`0x6BC`，每个混合器 `0x10`。8 个槽共用这 7 个混合器，按槽号统一编号。
  基址、位域与编号规则见[显示控制器 VOP2 与 HDMI › Alpha](../../../external/vop2-hdmi/README.md#Alpha)。
- 开发板运行 Linux（Armbian）时，`0x650`～`0x670`（混合器 0～2）都是光标要写的那四个值，由 Linux 驱动写入。
  这份读数取自 Linux 会话，不是 Windows 下读的。开发板实测。
- 固件（EDK2 的 `Vop2Dxe`）不写这组寄存器：`Vop2Dxe.c` 没有 `MIX0_*` 的引用。
  Windows 下开机时 `0x660`～`0x66C` 都是 0（第一个口快照读回）。
  诊断包读到桌面混合器 5（`0x6A0`）为 0，光标混合器 6（`0x6B0`）为绑定写入的四个值。开发板实测。
- 混合器按"低号 VP 的槽数之和 + zpos − 1"计算。按低号 VP 上开着的窗口数计算时，光标的 Alpha 会写进待机 VP1 的
  混合器 `0x660`，读回与写入值不同，绑定失败。待机的口不取影子寄存器，提交位一直置着。开发板实测。见
  [platform.md › 光标用的混合器](platform.md#光标用的混合器)。
- 窗口已定：第一个口（VP2）的桌面占 ESMART2（`0x1C00`，槽 6），光标取 ESMART3（`0x1E00`，槽 7）。
  选窗口的理由、写表与撤回值见 [platform.md](platform.md)。
- 写显示控制器寄存器的规则见[第一个口接管 › platform.md](../port0-takeover/platform.md)。

## 系统要求

- 两个 DDI 都是可选的，没挂不会拒绝启动，见 [other.md](../../../external/dxgkrnl/other.md#哪些%20DDI%20可以不实现)。
- 两个 DDI 都是 `_IRQL_requires_(PASSIVE_LEVEL)` `[SDK: d3dkmddi.h:1742、:1790]`，因此可以拿 `Disp->Lock`、写日志、
  等提交，见 [design.md › 并发与 IRQL](design.md#并发与%20IRQL)。
- 硬件光标能力在驱动能力的 `MaxPointerWidth`、`MaxPointerHeight` 与 `PointerCaps` 三项 `[SDK: d3dkmddi.h:2412-2414]`。
  三项为 0 时系统用软件光标，开关为 0 时就是这样。
- `SetPointerPosition` 只返回 `STATUS_SUCCESS`：dxgkrnl 的 DDI 包装把任何非 0 都记成"驱动返回了非法状态"
  （事件 494，值 `0xC0000002`），开发板上每个合成帧一条；而隐藏路径本来就不看这个返回值。依据反汇编，
  那条记录产生在 `ADAPTER_DISPLAY::DdiSetPointerPosition` 里。
- `SetPointerShape` 对做不出来的形状返回 `STATUS_UNSUCCESSFUL`。包装同样记一条 triage，但只在形状变化时调用，
  不是每帧；系统随后改画软件光标 `[推断]`，未验证。
- 系统隐藏显示源前先调 `SetPointerPosition`；开发板上旧显示驱动收到的第一笔就是 Visible 0。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- `README.md`：职责、边界、组成、代码位置、绑定与撤回、开关、日志、测试、系统要求、依赖。
- [design.md](design.md)：形状与位置怎么写进光标窗口、整组写回之后的重绑、并发与 IRQL、设计选择。
- [platform.md](platform.md)：光标用哪个窗口与混合器、写前读哪些寄存器、绑定与撤回的写表、位置与尺寸口径、提交失败时的收口。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
