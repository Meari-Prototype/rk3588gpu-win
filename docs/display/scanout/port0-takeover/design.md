# 第一个口接管的设计

本文件写接管与交还的顺序、数据归属、并发规则与设计选择。

寄存器偏移与地址约束见 [platform.md](platform.md)。本模块按四套机制分成四个微模块。

## 概述

四套机制按时间顺序配合：

1. 接管与交还（`DSP-SCAN-PORT0-TAKE`）：开机读第一个口的扫描地址与四个时序寄存器，停机写回接管地址。
2. 唯一写点与换基址（`DSP-SCAN-PORT0-WRITE`）：接管之后的每一次换扫描地址都经这两笔写，每帧翻页与停机交还共用。
3. 桌面窗口（`DSP-SCAN-PORT0-DESK`）：接管之后按开关把桌面图层从 ESMART2 换到 CLUSTER2，停机前换回。
4. 固件帧缓冲（`DSP-SCAN-PORT0-FW`）：目标 0 离开拓扑时把扫描地址换回接管时读到的固件帧缓冲。

四者共用两个量：`Disp->Post.FwScanPa`（接管读回的地址，0 表示没接管）与 `Disp->Desk.DeskWin[0]`（第一个口当前的桌面窗口）。

## DSP-SCAN-PORT0-TAKE 接管与交还

### 触发条件

StartDevice 建显示上下文时接管，设备停止、移除或启动失败撤销时交还。

### 流程

接管在 StartDevice 里做，顺序固定：

1. `RkgDispCreate` 建显示上下文，映射 VOP2 主窗。
2. 映射成功后调 `RkgDispStart`。
3. `RkgDispStart` 读 ESMART2 的 MST 与 VP2 的 `DSP_CTRL`。
4. 再读 VP2 的四个时序寄存器，存进 `Disp->Post.Timing`。
5. MST 可用时记进 `FwScanPa`，同时作为源 0 的扫描地址初值。

接管的三个前置条件：

- `GpuDisplay` 与 `Vop2Irq` 都为 0 时没有上下文，接管直接返回。
- 只设 `Vop2Irq` 时不读第一个口的任何寄存器。
- 端口表不含第一个口时不读。当前只有 `GpuDisplay` 为 1 才把第一个口放进端口表。

时序读在判断 MST 之前，因此接管失败时时序仍然可用。

> 注意：接管前旧 HDMI 显示驱动必须已经停用。两个驱动同时管理第一个口会互相覆盖扫描地址。

#### 接管读到的地址是什么

MST 读回的是读这一刻已生效的扫描地址，语义见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#写与读的语义)。

- 冷启动时是固件设的帧缓冲。开发板实测读到 `0x00000000e76e0000`。
- 旧 HDMI 显示驱动还在运行时，读到的是它的扫描缓冲，不是固件的。开发板实测读到 `0x00000000ee6f7000`。
- 因此 `FwScanPa` 是"接管时的扫描地址"，不保证来自固件。停机交还返回的就是这个地址。

#### 交还

本节写 `RkgDispStop` 的写回机制。系统何时要求交回、回给系统什么信息，归[停机交回](../../boot-bugcheck/stop-handback/design.md)。

交还在 `RkgDispDestroy` 的第一件事做。

- 覆盖三条路径：StopDevice、RemoveDevice、StartDevice 失败的撤销都经 `RkgDispDestroy`。
- 当前扫描地址已经等于 `FwScanPa` 时只记一行、不写。
- 否则写回并轮询确认，再等 40 ms（约两帧）。
- 写回没确认时置 `Dev->Leaked`，光圈页表与内存池都不释放，要求重启。
- 先交还再屏蔽中断、排空 ISR、解除映射，因为写回要用 VOP2 映射。

`RkgDispStop` 可重复调用：第二次进来扫描地址已等于 `FwScanPa`，只读不写。

交还与"目标 0 离开拓扑"共用 `RkgDispPort0ScanToFw`：读回当前地址，不等于 `FwScanPa` 才经 `RkgDispSwitchScanBase` 写；没接管时一笔不写，返回 `STATUS_DEVICE_NOT_READY`。它不改源记录，交还自己再把 `Src[0].ScanPa` 记成 `FwScanPa`。

### 并发与加锁

- `RkgDispStart` 与 `RkgDispStop` 只在 PASSIVE 调用，不拿 `Disp->Lock`。
- 理由：此刻 dxgkrnl 不会并发调用显示 DDI，且调用者已持 GPU 的锁；反过来拿会破坏锁序。
- 慢路径的轮询用 `KeDelayExecutionThread`，每步 5 ms、总预算 100 ms，只能在 PASSIVE 用。

## DSP-SCAN-PORT0-WRITE 唯一写点与换基址

### 触发条件

接管之后每一次换第一个口的扫描地址：每帧翻页、翻页的模式切换、停机交还、目标 0 离开拓扑、端口 0 在等缓冲。

### 流程

#### VOP2 寄存器访问层与软件缓存

本驱动对 VOP2 主窗的读写都经 `driver/dispout_vop2.c` 开头的访问层，各文件不再各写一对读写函数：

| 函数 | 作用 |
|---|---|
| `RkgDispVop2WriteReg` | 写硬件；偏移在缓存区间内时同时记下写入值 |
| `RkgDispVop2ReadReg` | 读硬件。读回核对、读生效值（扫描地址、时序、中断状态）用它 |
| `RkgDispVop2ReadCached` | 读改写的底值：缓存区间内回记下的值，没有记下时读硬件并填入；区间外读硬件 |
| `RkgDispVop2WriteMasked`、`RkgDispVop2WriteTable` | 按掩码读改写一笔或一张写表，底值取 `RkgDispVop2ReadCached`，不发 `CFG_DONE` |
| `RkgDispVop2CacheDrop` | 清空缓存 |

- 原因：窗口块与视频端口块的寄存器写进影子寄存器，本口 `CFG_DONE` 生效之前读回的是生效的旧值。以读回值为底做读改写时，同一次提交里对同一寄存器的后一笔会把前一笔写进去的位改回旧值。开发板实测：Cluster 的 AFBC 表对 `WIN_CTRL0` 写两笔（格式码、使能），按读回值读改写时提交之后 `WIN_CTRL0` 读回 `0x00004001`，格式码丢失。
- 缓存区间与 Linux 主线相同：`0x0C00`～`0x0FFF`（VP0～VP3）与 `0x1000`～`0x23FF`（窗口块）[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2755-2779]。区间之外的寄存器（`CFG_DONE`、中断寄存器、`OVL_*`、`SYS_STATUS0` 等）不进缓存，一律读硬件。
- 每格 64 位：bit32 表示已记下，低 32 位是值。写入用 `InterlockedExchange64`；没有记下的格第一次读时从硬件取值，用比较交换只在这一格仍为空时填入，读硬件与填入之间若有写入，取写入的值。任意 IRQL 可用，每帧翻页在 DIRQL 也经过这一层。
- 恢复接管（适配器回到 D0）时在 `Disp->Lock` 内先清空缓存，此后的读改写从硬件重新取值；参考在停用时同样整段丢弃缓存 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:943]。
- 写入方全部经访问层：窗口块、视频端口块（点亮、撤回、进待机、换编码，以及颜色模块 `dispout_color.c` 的 Gamma 表与 `dispout_ctm.c` 的 3D 表写的 `DSP_CTRL` 两位与 3D 表寄存器）和系统区的接口位。读改写的底值一律取 `RkgDispVop2ReadCached`，取到的是最后写入的值，不是硬件影子寄存器的生效旧值；视频端口一层与颜色模块都写 `DSP_CTRL`，一方的读改写不会盖掉另一方已写入、尚未随 `CFG_DONE` 生效的笔。只读诊断（Escape）直接读硬件。

#### 写第一个口的寄存器

翻页、交还与目标 0 离开拓扑经唯一写点写，只有两笔：

| 顺序 | 寄存器 | 值 |
|---|---|---|
| 1 | 本口图层的 MST | 新的扫描地址 |
| 2 | `CFG_DONE` | 本口的提交值 |

- 顺序不能反，见 [platform.md](platform.md) 的"写与读的语义"。
- 两笔写之前加内存屏障，保证帧拷贝对 VOP2 的 DMA 读可见。
- 参数不合格时一笔都不写，并限频记一行 'W'。
- 唯一写点只写 MST 与 `CFG_DONE`，换地址路径的其它显示控制器寄存器只读。
- 第一个口的模式切换另有写扫描地址的路径，不经唯一写点：那里每次都连发一笔 `CFG_DONE`，而这里要让地址与窗口同一笔生效。
  - 按快照原样写回的提交点：提交前读回 MST，不在固件帧缓冲上就写成 `FwScanPa`，再发 `CFG_DONE`，与写回的窗口同一笔生效。规则见[第一个口的模式切换](../../hdmi/port0-mode-switch/design.md)。
  - 换模式第 6 步只关桌面窗口并记下待写描述，不写地址；下一笔翻页把整张窗口表与地址写进同一笔 `CFG_DONE`，见[翻页的设计 › 桌面窗口：一份描述、一个写点](../flip/design.md#桌面窗口：一份描述、一个写点)。
- 中断屏蔽、清除、使能在另一条写路径里，见[垂直同步中断的设计](../vsync/design.md#接入与使能)。

什么时机写：

| 时机 | 路径 | 上下文 |
|---|---|---|
| 每帧翻页 | `RkgDispIssueDeskTable`（整张表）或 `RkgDispIssueBaseLayout`（只写地址） | DISPATCH 或 DIRQL，写完不等 |
| 接管之后换桌面窗口 | `RkgDispPort0DeskSwitchTo` | PASSIVE，14 笔加一笔 `CFG_DONE`，等自清后读回比对 |
| 停机前换回 ESMART2 | `RkgDispPort0DeskSwitchTo` | PASSIVE，4 笔加一笔 `CFG_DONE` |
| 翻页的模式切换 | `RkgDispSwitchScanBase` | PASSIVE，写后轮询读回 |
| 停机交还 | `RkgDispStop` 经 `RkgDispPort0ScanToFw` → `RkgDispSwitchScanBase` | PASSIVE |
| 目标 0 离开拓扑 | `RkgDispCommitPort0Left` 经 `RkgDispPort0ScanToFw` → `RkgDispSwitchScanBase` | PASSIVE，不持锁 |
| 按快照原样写回的提交点 | `RkgDispModeRestoreCommit` 直接写 MST 与 `CFG_DONE` | PASSIVE。换模式失败与重写回时持 `Disp->Lock`，停止设备时不拿锁 |
| 换模式第 6 步 | `RkgDispModePort0Layer` 直接写窗口寄存器（含 MST）与 `CFG_DONE` | PASSIVE，持 `Disp->Lock` |

- 停机交还与目标 0 离开拓扑都经 `RkgDispPort0ScanToFw` 写回固件扫描地址。
- 按快照原样写回的提交点直接写 `FwScanPa`，第 6 步可能选 `FwScanPa`。
- 翻页判断送来的缓冲比端口 0 的窗口短时，也经唯一写点把端口 0 换到 `FwScanPa`。

### 并发与加锁

- 每帧路径不加锁、不分配、不睡眠；与中断共享的量只用 `Interlocked*`。
- 慢路径的轮询只能用在 PASSIVE。
- 句柄与偏移的核对在读写钩子里：越界或非 4 字节对齐的访问直接丢弃。

## DSP-SCAN-PORT0-DESK 桌面窗口

### 触发条件

- 开关 `DeskCluster` bit0 = 1 且接管成功时，接管之后换到 CLUSTER2。VP2 在出帧、ESMART2 正在扫描固件帧缓冲时当场换窗
  （下文"接管之后换桌面窗口"）；VP2 不出帧（`Port0VpStandby` = 1，判定见下文"接管时 VP2 是否出帧"）或桌面窗口
  已为分页关掉时，屏幕上没有桌面窗口的画面，只关两个窗口、写层序并改记录（`RkgDispPort0DeskToClusterClosed`，判定
  `RkgDispCalcPort0DeskTakeoverHow` 与 `RkgDispCalcPort0DeskClosedPlan`；VP2 不出帧时写组只进影子寄存器，随六步点亮的
  第一笔 `CFG_DONE` 生效）。
- 整组写回把记录移回 ESMART2 之后，由换模式第 6 步在桌面窗口关着时用同一函数移回 CLUSTER2。判定、写组、缩放规则与日志
  见[10 位主表面扫描的设计](../../hdr/argb10-scanout/design.md)的"桌面窗口的来源"。
- 停止设备的整组写回与交回固件之前换回 ESMART2。

### 流程

#### 接管之后换桌面窗口

开关 `DeskCluster` bit0 = 1 时，接管之后把第一个口的桌面从 ESMART2 换到 CLUSTER2。

1. 前提四条都在才算换：接管成功（`FwScanPa` 可用）、VP2 出图（`Port0VpStandby` = 0，否则提交位不会自清；不出帧时
   接管改走只移记录的一路）、快照完整（快照有效且 CLUSTER2、CLUSTER3 与混合器 4、5 的
   28 项都取到，`ClusterValid` = 1）、开关 bit0 = 1。缺任一条留在 ESMART2 并写一行 'W' 带原因。
2. 与每帧翻页互斥的上下文里一笔 `CFG_DONE` 写完：CLUSTER2 按[Cluster 窗口与 AFBC](../../mpo/cluster-afbc/design.md)
   的 13 笔打开写表整幅打开，地址取 ESMART2 当前读回的 MST，宽高与行距取 ESMART2 当前的 `ACT_INFO` 与 `VIR`，
   读通道号按池的表是 2/3；再加一笔 ESMART2 的 `WIN_EN` 清 0，共 14 笔，然后写 `0x00048004`。
3. 等本口提交位自清（VP2 在运行，位自清就是配置已生效），再按写组逐笔读回比对（`RkgDispVop2GroupCheck`）：CLUSTER2 的 13 笔加 ESMART2 的
   `WIN_EN`。
4. 读回不符或提交没确认：当场按快照原样写回三笔（ESMART2 的 `REGION0_CTRL` 按快照的掩码与值合入、CLUSTER2 的两个
   使能位清 0），写原因，留在 ESMART2，"当前桌面窗口"的记录不动。
5. 全部一致：把 `DeskWin[0]` 改成 CLUSTER2。翻页的写点与中断读回从下一帧起按 CLUSTER2 的 MST `0x1410` 取。

换窗的回滚与换回基准都取自快照里 ESMART2 的 `REGION0_CTRL`（窗口块槽 3）。取这一项按块号与块内序号查表
（`RkgDispCalcSnapFind`），不按项表下标：项表在表尾追加 VO1_GRF 两项之后，"运行期表长减窗口块项数"一类的表尾
算式落到别的槽，快照里有值也判成没有基准，正向换窗被跳过。快照无效或没取到这一项（记下的偏移为 0）时，正向按
第 1 步留在 ESMART2 并写原因，换回只置 `WIN_EN`、格式位保持现值并写原因。

#### 接管时 VP2 是否出帧

`RkgDispStart` 在取第一个口快照之后判一次，结果记进 `Port0VpStandby`（纯函数 `RkgDispCalcPort0TakeoverStandby`），
此后 `RkgDispPort0NotScanning` 按它与 `PortPowerOff`、`Port0LeftOff` 判第一个口不出帧：

| 读数 | 判定 |
|---|---|
| `DSP_CTRL` 带待机位（bit31） | 不出帧 |
| 快照的 PHY0 结论 DARK 或 NOCLOCK（PHY0 没出像素时钟） | 不出帧 |
| 快照的 PHY0 结论 EXACT、RATE 或 FOREIGN（PHY0 在出像素时钟） | 出帧 |
| 快照的 PHY0 结论 UNREAD（12 项没取全），不带待机位 | 只发一次 VP2 的 `CFG_DONE`（写组为空），等它自清，预算 100 ms：自清为出帧，等不到为不出帧（`RkgDispCalcPort0TakeoverProbe`） |

- UNREAD 不直接判不出帧：PHY0 实际在出时钟时，接管会走只移记录一路、不等提交就关掉 ESMART2，固件画面黑到系统第一次
  翻页。等一次提交位就能分清：VP2 在出帧才取影子寄存器，提交位才会自清。这一步在驱动写 VP2 的任何影子寄存器之前，
  这一笔提交不带新值；等不到时提交位留着，之后的写组随六步点亮里的第一笔 `CFG_DONE` 生效。
- 判定与依据写一行 `disp: port 0 takeover scan state:`（见 [reference](reference.md)）。

#### vop_mmu 分页与桌面窗口

接管里分页的次序见[开机接管](../../boot-bugcheck/boot-takeover/design.md)。与第一个口有关的两点：

- 固件帧缓冲不能恒等映射时，打开分页之前先关第一个口的桌面窗口（`RkgDispIommuTakeover`）。等不等提交位按
  `RkgDispPort0NotScanning` 的同一口径：不出帧时关窗口只写进影子寄存器、不等（VOP2 此时不读任何窗口的缓冲，打开分页
  不会读到没有表项的地址），出帧时等提交位自清，等不到就不打开分页。冷启动（`dsp_ctrl` `0x0000000f` 不带待机位、PHY0
  不出时钟）因此不会空等 100 ms 后放弃分页。
- 关窗之后接管走只移记录一路，记录是 CLUSTER2，第一笔翻页按主表面（光圈 IOVA）打开窗口。

现状与风险（没有改，涉及交回固件与整组写回，归[停机交回](../../boot-bugcheck/stop-handback/README.md)与
[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)另行处理）：分页开着而固件帧缓冲没有恒等窗口时，下面两处仍按
`FwScanPa` 打开 ESMART2：

1. 整组写回（换模式失败、10 秒重写回、唤醒与停止设备的 RESTORE 步）按快照原样写 ESMART2 的项，MST 写 `FwScanPa`。分页
   开着时 VOP2 按 IOVA `FwScanPa` 读，这个地址不在页表里，会报页错误 `[推断]`，画面是哑页或错乱。
2. 交回固件（停止设备的 HANDOVER 步）先把 MST 写回 `FwScanPa`，再核对每个开着的窗口都在恒等窗口里
   （`RkgDispIommuHandback`）；没有恒等窗口时核对不过，分页不关、页表与蓝屏缓冲故意不放（`Dev->Leaked`），交回之后到
   关分页之前同样可能有页错误，固件画面不恢复，要重启。

两处都只在"分页开着、固件帧缓冲恒等不了"时出现。开发板实测固件帧缓冲能恒等映射（`firmware window 0x00000000e74d0000 +
0x7e9000 is identity mapped`），没有遇到过。

本节的执行函数（`RkgDispPort0DeskSwitchTo` 的正向）调用点只有 `RkgDispStart`（接管日志之后）：此刻系统没有调用显示
DDI，热插拔线程与重写回线程都没有启动，与每帧翻页天然互斥。换窗执行函数对"记录已等于目标窗口"是空操作：不写寄存器、不计数、不记日志。

#### 停机前换回 ESMART2

整组写回（停止设备的第 3 步）按快照原样写 ESMART2 的项并把扫描地址写成 `FwScanPa`，交回固件（第 4 步）把 `FwScanPa`
写进"当前桌面窗口"的 MST 偏移。两步都按 ESMART2 的寄存器写，因此桌面在 CLUSTER2 时要先换回：

- 写清单四笔：ESMART2 的 MST 写当前正在扫描的地址（CLUSTER2 的 MST 读回值，画面留在同一个缓冲上）、
  `REGION0_CTRL` 按快照合入（`WIN_EN` 回 1）、CLUSTER2 的两个使能位清 0，同一笔 `CFG_DONE` 提交。
- 调用点两处，执行函数对已在 ESMART2 的是空操作：整组写回之前（`RkgDispStop` 的 RESTORE 步）与交回固件之前
  （HANDOVER 步；`FirstPortModeset` = 0 时没有 RESTORE，只有这一处）。
- 换回没确认时记录照样移回 ESMART2，写一行 'W' 带读回值：随后的写回与交回都按 ESMART2 的偏移写，记录必须先行，
  'W' 行说明硬件当时的样子。
- 此刻热插拔线程与重写回线程都已停（停止顺序的前两步），与每帧翻页互斥的理由同上。

### 并发与加锁

- 换窗只在 PASSIVE 调用，调用点保证没有并发的显示 DDI。
- 停机换回在停止设备的两条线程停下之后执行，不拿 `Disp->Lock`。

## DSP-SCAN-PORT0-FW 固件帧缓冲

### 触发条件

Commit 发现目标 0 由某个源变为没有源时，把第一个口的扫描地址换成固件帧缓冲 `FwScanPa`。

### 流程

#### 目标 0 离开拓扑

为什么换：

- 目标 0 没有源时，翻页按源的目标位图选口，不再写端口 0。
- 端口 0 因此停在上一个源的缓冲上。那块显存仍是那个源的主表面 `[推断]`。
- 那个源换到 2560×1440 后行距 10240 字节，端口 0 仍按 1920×1080、行距 7680 扫描，画面横向重复三遍。

两个纯函数都通过才换：

| 判据 | 不通过时 | 函数 |
|---|---|---|
| 目标 0 由源 0 或源 1 变为没有源 | 不写；目标 0 一直没有源时只读端口 0 并记一行当前地址 | `RkgDispCalcPort0ToFw` |
| 已接管（`FwScanPa` 可用） | 不写，记 'W' 行 | `RkgDispCalcPort0ToFw` |
| 复制已退出 | 不写，记 'W' 行。复制时 VP2 还在给 `hdmi1` 供像素，换地址会连第二台一起换 | `RkgDispCalcPort0ToFw` |
| 端口 0 的窗口放得进缓冲：窗口的行距 × 高不超过缓冲的行距 × 高（开发板实测 7680 × 1080 = 8 294 400 字节） | 不写，记 'W' 行，带窗口的宽、高、行距与长度，缓冲的几何与长度 | `RkgDispCalcPort0FwFit` |

- 窗口取 `Port0Win`：端口 0 当前桌面窗口的几何（桌面在 CLUSTER2 时记 CLUSTER2 的窗口）。取快照时按 ESMART2 的
  读回填，换模式第 6 步与按快照原样写回之后改。Commit 整体原子读一次。
- 长度判定用 `RkgDispCalcPort0ScanPick`：把固件帧缓冲当成一块长"行距 × 高"的缓冲，判它装不装得下当前窗口
  （[第一个口的模式切换](../../hdmi/port0-mode-switch/design.md)）。
- 长度不超过缓冲时，VOP2 不会读到缓冲之外 `[推断]`。
- 行距不等时也换。这里只换扫描地址，不改图层行距，每行的起点逐行错开，静止画面是斜的 `[推断]`。斜的固件画面比
  留在源的旧缓冲上好：那个源换模式、主表面重新分配后，第一个口就是横向条纹的画面错乱。
- 第一个口的四档已验模式都判换。1920×1080、1280×720、1360×768、1600×1200 的窗口（行距 = 宽 × 4）分别长
  8 294 400、3 686 400、4 177 920、7 680 000 字节。
- 开关 `FirstPortModeset` 为 0 时窗口是快照读回的固件 1080p、行距 7680，长度正好等于缓冲，判换，与按长度判断之前相同。
- `Port0Win` 为 0（快照没取到窗口）或缓冲的几何不知道时，按已生效的模式判断：没换过模式（`Port0AppliedValid` = 0）
  就换；换过模式时 `Port0Applied` 的宽、高都不超过缓冲且 `Port0AppliedPitch` 等于缓冲的行距才换。
- 缓冲的几何取接管时的 `AcquireInfo`：回执，或 `FwScanPa` + VP2 读回时序。开发板实测是 1920×1080、行距 7680。

顺序与写法：

1. Commit 在锁里记下旧的 `Tgt[0].Feed`，再重建 `Feed`。
2. 第二个口那一段按现有顺序进出复制。
3. 锁外调 `RkgDispCommitPort0Left` 判断并换地址。

- 只经 `RkgDispPort0ScanToFw` 写 MST 与 `CFG_DONE`，写后轮询读回；不改时序，不改 `Src[].ScanPa`（那个源可能还在
  输入第二个口）。
- 换地址没确认时不置 `Dev->Leaked`：端口 0 停着的是源仍在用的主表面，不是要还给系统的块。停设备的交还会再写一次。
- 与第一个口的换模式互斥：换模式只在目标 0 有源时做。
- 目标 0 再进拓扑时不另加代码：下一次翻页按位图把源的地址写回端口 0。
- 未验证：Commit 改完位图之后，若同一源还有按旧位图正在执行的翻页，它可能在换地址之后再写一次端口 0 `[推断]`。

### 并发与加锁

- `RkgDispCommitPort0Left` 在 PASSIVE 调用，不持 `Disp->Lock`。
- `Port0Win` 用 `Interlocked*` 整体读写；Commit 一次原子读。

## 数据结构与归属

| 字段 | 内容 | 归属与访问 |
|---|---|---|
| `Disp->Post.FwScanPa` | 接管时读到的扫描地址；0 表示没接管 | 只由 `RkgDispStart` 写，`RkgDispStop` 与 `RkgDispCounts` 读 |
| `Disp->Src[0].ScanPa` | 源 0 当前的扫描地址 | 接管、交还、翻页的 ISR 都写，只用 `InterlockedExchange64` |
| `Disp->Src[0].PendingPa` | 已交给翻页、等垂直同步确认的地址 | 翻页写，ISR 清 |
| `Disp->Post.Timing` | 四个时序寄存器原文与 `DSP_CTRL` | `RkgDispStart` 写，VidPn 每次枚举读 |
| `Dev->Leaked` | 1 = 有内存故意不还 | 交还失败时置位，设备释放路径据此保留 |
| `Disp->Port0.Port0AppliedPitch` | 第一个口换模式成功时写给 ESMART2 的行距（字节），`Port0AppliedValid` 非 0 时才有意义 | Commit 换模式成功后写，目标 0 离开拓扑时读（只在 `Port0Win` 不知道时用来判断），都在 `Disp->Lock` 里 |
| `Disp->Port0.Port0Win` | 端口 0 当前桌面窗口的几何：宽、高、行距合成一个 64 位量，0 = 不知道（桌面换到 CLUSTER2 后记 CLUSTER2 的窗口） | 取快照、换模式第 6 步与按快照原样写回时写；翻页与目标 0 离开拓扑时读。只用 `Interlocked*` 整体读写 |
| `Disp->Desk.DeskWin[Port]` | 每口"当前桌面窗口"：翻页写点与中断读回按它取 MST 偏移 | 建立上下文时定初值；第一个口由换窗执行函数在提交确认之后改（正向到 CLUSTER2、停机换回 ESMART2），端口 0 不出帧时写进影子寄存器即改（接管只移记录、停机换回）；换模式失败的写回、10 秒重写回与唤醒写回把记录移回 ESMART2 |
| `Disp->DeskSw*` | 第一个口换窗的次数（分方向）、最近一次的结果码与原因名 | 换窗执行函数写（PASSIVE），0xE03 尾块读 |

## 依赖

- 依赖：VOP2 主窗的映射。本模块自己建。
- 依赖：设备生命周期里的两处挂钩，见 [README.md](README.md) 的"代码位置"表。
- 依赖：服务键 `Parameters` 的两个开关。
- 被依赖：[翻页](../flip/README.md)经唯一写点换地址。
- 被依赖：[扫描行查询](../scanline/README.md)读 VP2 的总行数。
- 被依赖：[VidPn 与模式枚举](../../topology/vidpn/README.md)用接管读到的时序填模式。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 接管只读，不写 VP2 时序 | 固件按接着的显示器选分辨率；硬编码时序会让画面错乱 | 接管时按 1080p60 写一组固定时序 | 维护者决定 |
| 接管与交还挂在 `RkgDispCreate` / `RkgDispDestroy` | 这两个函数已覆盖 StartDevice、StopDevice、RemoveDevice | 在 `device.c` 的 StartDevice、StopDevice 各加一处调用 | 维护者决定 |
| 接管失败只降级，不让设备启动失败 | 显示失败不该影响 GPU 渲染路径 | 接管失败就让 StartDevice 返回错误 | 维护者决定 |
| 写前读旧值、写后轮询读回 | 影子寄存器下写不等于生效，要读回确认 | 写完即认为生效 | 维护者决定 |
| 只有两笔写，且都经一个函数 | 白名单集中在一处，主机单测能数写入笔数 | 各调用点直接写寄存器 | 维护者决定 |
| 交还后等 40 ms | 影子语义下 VOP2 可能仍在扫描旧地址 | 写完立刻释放块 | 维护者决定 |
| 交还失败时宁漏不放 | 未知地址的 DMA 比少释放一块内存更危险 | 失败也释放块与池 | 维护者决定 |
| 开机读一次、时序只读一次 | 第一阶段不改时序，重复读没有用处 | 每次枚举都读寄存器 | 维护者决定 |
