# 视频端口与图层：工作原理

本文件写视频端口与图层的时序计算、提交与待机、点亮与撤回、图层绑定与换基址。五个微模块共用一份输入结构 `RKG_DISP_EDID_MODE`（字段名同 `drm_display_mode`）与一张纯函数产出的写表。

## 概述

- 输入是 EDID 解析出的模式 `RKG_DISP_EDID_MODE`。时序、后处理区与图层几何都按它计算，不保留 1080p60 常量。
- 执行侧只做三件事：按写表落寄存器、发本口 `CFG_DONE`、读回需要的值。共享寄存器按掩码读改写，只动本口与本窗口的字段。
- 序列与算式分开：算式在 `driver/dispout_calc.c` 与 `driver/dispout_vop2.c` 的纯函数段，执行侧的映射与睡眠轮询在 `driver/dispout_vop2.c`。分开之后，1080p60 计算得到的值与既有常量能在电脑上逐项比对。
- 五个微模块的边界：TIME 产出时序与提交原语；LIT 调 TIME 点亮第二个口；PLAN 产出绑定计划；BIND 按计划写窗口并提交；BASE 负责每帧的 MST 换址与读回。

## DSP-HDMI-VP-TIME 时序与提交

### 触发条件

当点亮序列、换模式或图层绑定按一个模式写 VP 时，本微模块计算写表；当调用方需要确认配置已生效或端口已停时，本微模块轮询提交位或等待机回执。

### 流程

VOP2 一行/一场的顺序是"同步脉冲 → 后肩 → 有效区 → 前肩"，与 DRM 的 `hsync_start`/`hsync_end` 口径不同。换算规则：

| 寄存器字段 | 算法 |
|---|---|
| 行同步结束（`HTOTAL_HS_END` 低 16 位） | `HSyncEnd − HSyncStart`（同步宽度） |
| 行有效起点（`HACT_ST_END` 高 16 位） | `HTotal − HSyncStart`（同步宽度加后肩） |
| 行有效结束（`HACT_ST_END` 低 16 位） | 行有效起点加 `HDisplay` |
| 场同步结束、场有效区 | 同上一列，把 H 换成 V |

1080p60 核对（`HSyncStart/HSyncEnd/HTotal` = 2008/2052/2200、有效 1920）：同步结束 44、场有效 41，得到的四个字等于 1080p60 的既有常量。

写表用 `RKG_DISP_BASE_WRITE`（偏移 + 整字），共五项：四个时序寄存器按偏移升序，`PRE_SCAN_HTIMING` 最后。五项都是影子寄存器，由一笔 `CFG_DONE` 一起提交，顺序不影响结果。

1. `RkgDispCalcVpTiming` 产出四个时序字与 pre-scan。模式不可用、端口越界或缓冲不够时返回 0，一个字都不写。
2. `RkgDispCalcPostRegion` 与 `RkgDispCalcLineFlag` 按同一个模式计算后处理区与 `LINE_FLAG`。后处理区的两个值等于时序表的 `HACT_ST_END` / `VACT_ST_END`，`LINE_FLAG` 取场有效结束行。
3. 写完影子寄存器后写本口的 `CFG_DONE` 值；本口的端口位（bit(VP 号)）由硬件在取走影子寄存器时自清，读回只剩使能位 `0x8000`。
4. `RkgDispVpPollCfgDone` 轮询本口位自清，预算 100 ms、每步 5 ms。读回只剩使能位是配置已生效的证据。
5. 需要"待机已在当前帧结束时生效"的回执时，`RkgDispVpStandby` 清并等本口 `INT_RAW` 的 `DSP_HOLD_VALID`（bit6）。这一步只在关了图层、要释放扫描缓冲之前需要。

- 进待机之后不轮询提交位：端口在待机下不再取影子寄存器，提交位停在置位状态不会自清。开发板实测：轮询 8 次、114 ms 超时、读回 `0x00008002`；EDK2 的 `Vop2Disable` 同样只提交、不等。
- 两个 VP 的提交位互相独立：提交寄存器每个 VP 一个端口位，带写使能位，各 VP 在自己的帧开始取走影子寄存器。没有让两个 VP 在同一帧生效的机制，同一次翻页写两个口时，两个口各在自己的下一帧换图 `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（rk3588_vop2_cfg_done）]`。
- `RkgDispCalcBgOvlDly` 把调用方给的 port mux 与混合槽总数换成 `bg_ovl_dly`；port mux 越界时按 0，不给下溢值。`RkgDispCalcBgDly` 与 `RkgDispCalcPreScanHtiming` 分别计算 `bg_dly` 与 `pre_scan_htiming`。
- `pre_scan_max_dly` 与 port mux 由调用方给：前者的值随 VP 不同，后者从共享寄存器 `OVL_PORT_SEL` 现读，读取集中在点亮序列一处。
- 1080p60、port mux 3 的算例：`bg_ovl_dly` 8、`bg_dly` 46、`pre_scan_htiming` `0x03ED002C`。开发板实测：`0x6E4` 读回 `0x2E000000`，`0x0D30` 读回 `0x03ED002C`。

### 并发与加锁

| 项目 | 规则 |
|---|---|
| 时序与后处理纯函数 | 纯算术，任意 IRQL |
| `CFG_DONE` 轮询与进待机 | PASSIVE。轮询用 `KeDelayExecutionThread` |
| 锁 | 纯函数不拿锁；执行入口由调用方持 `Disp->Lock` |

## DSP-HDMI-VP-LIT 点亮与撤回

### 触发条件

当模式设置的点亮序列要打开第二个口时，调 `RkgDispVpLightUp`（带这次的线路编码与位深）；当关输出、显示器电源关停或点亮失败要撤回时，调 `RkgDispVpRestore`。端口差异（`pre_scan_max_dly`、`VO1_CON0` 里的极性字段、`VOP_CON2` 的 HDMITX 使能、`DSP_IF_EN` 与 `DSP_IF_CTRL` 的本口字段、CRU 的 dclk 源）按 `RkgDispCalcVpPortParam` 取。两个口都经它点亮：第一个口由固件点亮时本层没有记录，换模式先经 `RkgDispVpStandby` 让 VP2 进待机并等回执，再调 `RkgDispVpLightUp`（CRU 一步把 `dclk_vop2` 切到 PHY0 的像素时钟，接口位按参考的取值写）；按快照写回固件时序之后由 `RkgDispVpForget` 清掉本层记录。

### 流程

| 步 | 点亮 | 撤回（逆序） |
|---|---|---|
| 1 | 按模式计算时序写表；模式不可用时一笔都不写 | 进待机（`DSP_CTRL` 以软件寄存器缓存里最后写入的整字为底加 standby 位）；此后 `RkgDispVpLit` 回 FALSE |
| 2 | CRU `CLKSEL_CON112` 切到本口 PHY 的像素时钟：端口 1 是 `[10:9]` = 2（PHY1），端口 0 是 `[12:11]` = 1（PHY0）；已是目标值就跳过 | 接口位的本口字段写回进入前值 |
| 3 | 接口位：`VOP_GRF` 的 `HDMITX1_EN`、`VO1_CON0` 的 `[8:7]` 极性（两个 GRF 字段当场写）；`DSP_IF_EN` 与 `DSP_IF_CTRL` 的 hdmi1 字段排进第 4 步的写组 | 第 2 步的本口 dclk 源字段写回进入前值 |
| 4 | VP1：`CLK_CTRL`（core 分频按编码）、`DSP_CTRL` 整字一笔（`RkgDispCalcVpDspCtrl`，standby 0）、五个时序寄存器、背景（按编码）、`OVL_CTRL` 的本 VP 位、后处理 1:1、`bg_dly`、`LINE_FLAG` | 无 |
| 5 | 第 3 步的两个 VOP2 接口寄存器与第 4 步排成一张写表，连同本口 `CFG_DONE` 经中断同步一笔发出（`RkgDispVop2Settle`），等提交位自清 | 无 |

- 点亮的第一笔是 CRU：接口位与像素时钟到位之前不访问时序寄存器。顺序照 EDK2 的 `Vop2Init`。
- VOP2 一侧的写组经中断同步发出，与 DIRQL 的翻页和 ISR 串行：翻页写自己的 `CFG_DONE` 时不会把写到一半的时序提前锁存。编码切换（`RkgDispVpYuvVpSet`）的 VP 级四项同样排成写表一笔发出，与现值相同的笔不排。
- VP 级四项（`DSP_CTRL`、`DSP_BG`、`DSP_CLK_CTRL` 的 core 分频、`OVL_CTRL` 的本 VP 位）按状态整字算，不记进入前值，撤回也不写回：参考在每次启用时从 0 拼出 `DSP_CTRL` 与背景色，停用只写 standby [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1033-1044、1643-1680、1846-1856、1945-1947]。上一会话留下的 R2Y、两位交换与 `OUT_MODE`（例如驱动重载前停在 4:2:0 的 `0x8000800e`）被下一次点亮的整字直接盖掉。
- `DSP_CTRL` 在点亮序列里只写一笔：`RkgDispCalcVpDspCtrl` 按编码定 `OUT_MODE`、R2Y 与两位交换，五个抖动位（`[20:16]`）由 `RkgDispCalcVpDither` 按编码与位深定，standby 清 0；本层的位以外（开表 bit28、表更新 bit22）取软件寄存器缓存里最后写入的值。抖动的口径取厂商在设模式时按总线格式一次定的做法 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11089-11158]，取值见下表 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop.h:335-343]。

  | 线路 | bit16 `pre_dither_down_en` | bit17 `dither_down_en` | `[19:18]` `dither_down_sel` | bit20 `dither_down_mode` |
  |---|---|---|---|---|
  | RGB 8 位 | 1 | 0 | 0（`DITHER_DOWN_ALLEGRO`） | 0 |
  | RGB 10、12 位 | 0 | 0 | 0（`DITHER_DOWN_ALLEGRO`） | 0 |
  | YCbCr 4:4:4、4:2:2、4:2:0（8、10 位） | 0 | 0 | 0（`DITHER_DOWN_ALLEGRO`） | 0 |

  - `dither_down_sel` 写 ALLEGRO：RK3588 的四个 VP 都没有 `VOP_FEATURE_POST_FRC_V2`，参考只在有这一特性时写 `DITHER_DOWN_FRC`（= 1）。
  - `dither_down_en` 与 `dither_down_mode` 只在 RGB565、RGB666 面板格式下置位，HDMI 不用这两种格式。
  - 主线另在 8 位 YCbCr 与 `OUT_MODE` 不是 AAAA 时置 bit16 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1614-1641]；本驱动取厂商的 RK3588 口径，YCbCr 不置。
- 进待机、退出待机（`RkgDispVpWake`）与编码切换（`RkgDispVpYuvVpSet`）都以 VOP2 访问层的软件寄存器缓存（`RkgDispVop2ReadCached`）为底置 standby 位或改编码位，不以读回的生效值为底：同一提交周期里尚未生效的写不会被盖回旧值。颜色模块写 `DSP_CTRL` 的两位也经访问层，缓存里的整字同时含两方最后写入的位。`DSP_IF_EN`、`DSP_IF_CTRL`、`BG_MIX_CTRL` 与 `LINE_FLAG` 的读改写同样以缓存为底。
- 背景按编码写黑（RGB 0，YCbCr `0x20010200`）：桌面由 ESMART0 图层整屏覆盖，没覆盖到的地方露黑比露固件残留的颜色干净。
- 点亮失败自动按相反顺序撤回：半组时序会让端口出一屏乱画面，留下 hdmi1 的使能与时钟源更糟。`RkgDispVpLightUp` 的 Fail 出口调 `RkgDispVpRestore`。
- 共享寄存器只动本口的字段：两个 GRF 页与 CRU 用 hiword 写，`DSP_IF_EN` 与 `DSP_IF_CTRL` 读改写；`OVL_PORT_SEL` 只读一次，用来计算 `bg_ovl_dly`。`VO1_CON0` 的极性两个口都在这一页：第一个口 `[6:5]`、第二个口 `[8:7]`，字段内低位行同步、高位场同步，负极性置位 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1678-1686、1716-1732]。
- `bg_dly` = `pre_scan_max_dly` − `bg_ovl_dly`，`pre_scan_max_dly` 按端口取：VP1（第二个口）54，VP2（第一个口）52 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3048、3062、3078、3089]。`PRE_SCAN_HTIMING` 的高 16 位是 `bg_dly + roundup(hdisplay, 2)/2 − 1`，低 16 位是行同步宽度，小于 8 时按 8 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:14678-14688]。
- 接口位与 CRU 的进入前值放在显示上下文的 `Disp->Desk.VpEntry[]` 里（每口一份，`RKG_DISP_VP_ENTRY`），上下文分配时清零，新驱动启动时每口都是"没点亮"。`RkgDispVpLit(Disp, 口)` 只读其中的状态位，任意 IRQL 可调。撤回按步清状态位：映射不到页时保留该位并记 `W`，下次还能补做；第 1 步进了待机就清"时序在出"那一位，撤回中途失败时 `RkgDispVpLit` 因此也回 FALSE，剩下的位只让 `RkgDispVpLightUp` 拒绝重复点亮。
- 撤回也用于显示器关闭：[显示器电源](../../monitors/monitor-power/design.md)按拔线的顺序先关 ESMART0、再撤回（等待机回执），之后 PHY1 复位、恢复 TX_ON。唤醒时按生效模式重新点亮。
- `CFG_DONE` 的提交值一律取端口表的 `CfgDone`，本模块不自己拼提交值。

### 并发与加锁

- IRQL：PASSIVE。要睡眠轮询、要分页映射（`MmMapIoSpaceEx`）。
- 持有的锁：本模块不拿锁；调用者在 PASSIVE 持 `Disp->Lock`。
- 日志：`disp.vop2:` 前缀。DIRQL 上 `GpuLog` 自己丢弃，计数仍然记。

## DSP-HDMI-VP-PLAN 图层绑定计划

### 触发条件

当调用方要绑一个窗口到某个端口时，`RkgDispLayerBindGeom`（经 `RkgDispLayerBindCommon`）先调本微模块计算一份 `RKG_DISP_LAYER_PLAN`；没有计划不写寄存器。

### 流程

1. 参数与前置：入口把端口 0 的绑定请求只转给 ESMART3（硬件光标），桌面图层不绑；桌面图层要求端口已点亮、窗口编号在表里、模式能计算几何、地址非 0、小于 4 GiB、页对齐、长度装得下整面。任一项不合格时零写入。
2. 选桌面窗口：调用方传的仍是本口固定桌面（ESMART0），每口"当前桌面窗口"的记录是 CLUSTER1 时（`DeskCluster` bit1 = 1），绑定与解绑都换到它。`RkgDispCalcBindWindow` 做这次选择。
3. `RkgDispCalcLayerPlan` 计算本口槽区间、窗口落在哪个槽、新旧 port mux、归属字段、两笔共享寄存器的整字。
4. `RkgDispCalcLayerGeomPitch` 把 EDID 模式与要扫描的那块缓冲的行距换成有效宽高、行距、行同步宽度（`HSyncEnd − HSyncStart`）与整面字节数。行距取缓冲的行距，不按宽 × 4 推：系统给主表面分配的行距是宽 × 4 按 256 字节向上取整（`RkgDispCalcPrimaryPitch`），宽不是 64 的倍数时两者不等，VIR 写宽 × 4 整屏斜。第二个口的绑定传源提交的行距，它等于分配的行距（源模式就按它报给系统）。模式几何为 0、同步宽度为 0、行距装不下一行或不是 4 的倍数或超过 VIR 的 16 位、整面到 4 GiB 时返回 0，一笔都不写。
5. 绑定按窗口几何（`RKG_DISP_WIN_GEOM`：源宽、源高、源行距、本口有效区与缩放计划）写窗口寄存器组：`RkgDispCalcLayerGeom` 核对几何并回整面字节数（`RkgDispCalcPort1BindCheckScale` 的核对按源算整面），`RkgDispCalcLayerWindowWrites` 产出 Esmart 的 11 笔；CLUSTER 桌面的 13 笔按同一几何填源矩形与目标矩形（`RkgDispCalcDeskLinearGeom`，目标矩形的左上角与右下角都按缩放计划）。缩放计划 1:1（`RkgDispCalcGeomIdentity`）时写表与按模式计算的写法逐笔相同；带缩放的写法见[复制模式 › 缩放](../clone-mode/design.md#缩放)。
6. `RkgDispCalcLayerBgMix` 计算 `BG_MIX_CTRL` 的 `[31:24]` 整字。

槽的算法：

- 槽区间按厂商内核的 port mux 编码算（`RkgDispCalcVpSlots`，层序计划、光标计划与混合器位置共用这一个函数）[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:14419-14452]：各 VP 按编号依次占槽，port mux 是到本 VP 为止累计的层数减 1，只有前面所有 VP 都没有层时才写 8。本口槽区间因此是前一口（VP 号小一号）的 port mux 加 1 到本口的 port mux；前一口为 8 时从 0 开始；本口为 8 或等于前一口的 port mux 时本口没有层。编号更小的 VP 出现"8 在槽号之后"或槽号倒退时按编码不符拒绝。窗口已在区间里时槽与 port mux 都不变；不在时排到区间末尾的上面，port mux 跟着加 1。
- 新 port mux 还要落在下一口（VP 号大一号）的首个槽之前，否则返回 `REJ_FULL`：本口加的槽一旦推过这个起点，就与下一口已经写在 `OVL_LAYER_SEL` 里的图层共用同一个槽，把下一口的一层换掉。下一口已有层时它的首个槽就是本口的上限：开发板上第一个口占槽 4～7，因此端口 1 的槽最多到 3（端口 1 上绑 CLUSTER2、id 4 被拒）。下一口没有层时它的槽表是空的，上限按 8 个槽。端口 0 的下一口是 VP3，不属本驱动，同样按 8 个槽。挪下一口的槽不属本模块。
- 重复绑定按幂等处理：第二个口的 ESMART0 已在 VP1 的槽 2、归属已是 VP1，两笔共享寄存器的读改写值与读到的原值相同。
- 共享寄存器只改本口与本窗口的字段：`OVL_LAYER_SEL` 只改本槽那 4 位（掩码 `0xF << 4×槽号`），`OVL_PORT_SEL` 只改本 VP 的 4 位 port mux 与本窗口的 2 位归属（掩码 `0xF << 4×VP` 与 `3 << (16 + 2×序号)` 的或）。两笔都以读到的原值为底，别的口与别的窗口的位逐位不变。
- 拒绝码分两类：空指针返回 `RKG_DISP_LAYER_REJ_PARAM`（定义在 `dispout_calc.c`），端口、窗口、槽与 mux 的问题返回 `dispout_regs.h` 那一组里的码。两者混用会让日志把"调用方传了空指针"读成"端口越界"。
- 端口 0 的桌面图层虽然能计算得到计划（主机单测用它核"加一层、槽 6、只改本口字段"），绑定入口不执行：第一个口多一层会改它自己的 port mux，跟着要重算它正在用的合成时序，还会挪 VP2 的槽区间。入口对端口 0 只受理 ESMART3，作为硬件光标交给[扫描输出与光标](../../scanout/cursor/README.md)；其它窗口记一条 `W` 后返回 FALSE，一笔都不写。
- Cluster 桌面的读通道号写在写表里（`WIN_CTRL2`，CLUSTER1 用 6/7），号从[图层池](../../mpo/layer-pool/README.md)的表取，两边共用同一张表。
- 绑的是本口的桌面窗口时，层序按[图层池](../../mpo/layer-pool/design.md#层序计划)的层序计划写定（`RkgDispCalcMpoLayerOrder`）：本口槽区间自上而下是光标 ESMART1、桌面、层 1 的叠加窗口。CLUSTER1 桌面时它与 ESMART0 对调槽 1 与槽 2（`OVL_LAYER_SEL` 的低 16 位 `0x3210` → `0x3120`），ESMART0 桌面在状态 A 下不用改；只改本口的格。计划算不出来时沿用上面的计划并写一行 W。
- 限制：本微模块绑定的桌面窗口按窗口几何写。第二个口的桌面向 `RkgDispLayerBindGeom` 传带缩放的几何（源 1920×1080、目标 3840×2160 时 Esmart 窗口放大 2 倍）；`Geom` 为空时入口按 `Mode` 造 1:1 的几何；光标图层走[硬件光标](../../scanout/cursor/README.md)的绑定路径，不经这个入口。窗口按源尺寸取数、按另一尺寸显示的规则（缩放因子、模式、隔行取与各类窗口的倍率上限）见[显示控制器 VOP2 与 HDMI › 位置、尺寸与缩放](../../../external/vop2-hdmi/README.md#位置、尺寸与缩放)与[复制模式 › 缩放](../clone-mode/design.md#缩放)。

### 并发与加锁

纯算术，任意 IRQL，不读寄存器。

## DSP-HDMI-VP-BIND 图层绑定执行

### 触发条件

当模式设置的 Commit 路径在换模式成功后要绑桌面窗口，或换模式前要解绑时，分别调 `RkgDispLayerBindGeom`（经 `RkgDispPort1Bind`）与 `RkgDispLayerUnbind`。绑定入口自己选桌面窗口，调用方仍写 ESMART0。源 1 没有扫描地址时不绑，地址送上、源 1 可见之后补绑。绑定入口只受理端口 1：第一个口的桌面窗口由接管与翻页写，两个口的光标图层走[硬件光标](../../scanout/cursor/README.md)的绑定路径（层序与写组的写法与这里相同）；端口 0 的请求记一条 `W` 后返回 FALSE。

### 流程

1. 只读核对电源域：Esmart 判 `SYS_PD_CTRL` bit7 与 `SYS_STATUS0` bit15；Cluster 判 `SYS_STATUS0` 的 CLUSTER0～3 四位，有一位不是 0 就不开，并写是父域还是本域。窗口 `WIN_EN` 必须为 0（Esmart 在 `REGION0_CTRL`，Cluster 在 `WIN_CTRL0`）。
2. 层序与归属（绑本口桌面窗口时按多平面叠加的层序计划，见上一节；`RkgDispVop2OvlApply`，次序照 Linux `rk3568_vop2_setup_layer_mixer` [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2135-2312]）。`OVL_LAYER_SEL` 与 `OVL_PORT_SEL` 由所有 VP 共用，随 `OVL_CTRL` `[31:30]`（`LAYERSEL_REGDONE_SEL`）选定的那个 VP 的帧同步生效，bit28（`LAYERSEL_REGDONE_IMD`）置 1 时立即生效：
   - 计划以两个寄存器最后写入的值为底，不读硬件：生效之前读回的是旧值。最后写入的值由访问层在写这两个偏移时记下（`RKG_DISP` 的 `Vop2Io.OvlLayerSel`、`OvlPortSel`，同 Linux 的 `old_layer_sel`、`old_port_sel`）；没有记录时（启动、恢复接管丢弃缓存之后）从硬件取一次（`RkgDispVop2OvlRead`）[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:914-915]。
   - 两笔都不变时不写，也不改 `OVL_CTRL`。
   - 层序要改、而别的 VP 上一次改的层序未生效（`OVL_LAYER_SEL` 读回不等于最后写入的值，且 `CFG_DONE` 里别的 VP 的位仍置着）时，先自旋等它生效（10 us 一步、至多 50 ms）：否则新值会盖掉它，或让它随本 VP 的帧同步一起生效 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2271-2295]。
   - 已知不出帧的 VP 不等（`RkgDispCalcOvlWaitVps`）：现只有第一个口的 VP2 有可靠的不出帧记录（`RkgDispPort0NotScanning`：冷启动 PHY0 不出时钟、接管时等不到提交位、关输出或显示器电源关）。它不取影子寄存器，提交位不会自清，等只会持 `Disp->Lock` 忙等满 50 ms 后写 W；新值以最后写入的值为底、已含它那一笔，随本 VP 的帧同步一起生效，与等超时后按原样写入同一结果。日志行写 `written over` 与没等的位（`not waited for 0x4`），级别 I。VP1、VP0 照旧等。混合槽划分（`RkgDispVpSlotsSplitApply`）用 bit28 立即生效、轮询的是读回而不是提交位，不受 VP2 不出帧影响。
   - 有变化时读 `OVL_CTRL`，清 bit28、`[31:30]` 写本 VP，其余位不动。
   - port mux 或归属有变化时，`OVL_CTRL` 与 `OVL_PORT_SEL` 连同本口 `CFG_DONE` 经中断同步写一笔，再自旋等 `OVL_PORT_SEL` 读回等于新值（10 us 一步、至多 50 ms，与 Linux 相同），超时写一行 W（读回与期望）。窗口从一个 VP 挪到另一个 VP 时，窗口的配置要在 port mux 生效之后才生效。
   - `OVL_LAYER_SEL`（port mux 不变时连同 `OVL_CTRL`）排进第 3～6 步的写组，由第 7 步的 `CFG_DONE` 与窗口一起生效。
   - 日志一行 `layer order on port <口> (vp <号>): ovl_ctrl … -> …; earlier layer order of another vp …; ovl_port_sel … -> … <结论>; ovl_layer_sel … -> …`。
3. 窗口写表经 `RkgDispVop2WinTable`（与每帧翻页的桌面整张表、第一个口换窗同一个函数：Esmart 是 `RkgDispCalcLayerWindowWrites`，Cluster 见[Cluster 窗口与 AFBC](../../mpo/cluster-afbc/design.md)），有掩码的读改写（底值取软件缓存）；表拒绝时一行 `layer bind SKIP (window …): the open write table is rejected: 字段 = 值, needs …`。
4. 窗口的线路格式转换位（`R2Y`、`CSC`）并在写表的 `CTRL0` 那一笔里（`RkgDispCalcWinTableYuv`）：整张表连转换位一笔定下，RGB 时清 `R2Y`（Cluster 也清 `CSC`），编码取本口实际在出的线路编码（`Wire.Port[]`）。
5. 桌面窗口所在混合器的四个 Alpha 写成不透明（`0x00FF01A0`、`0x00FF0060`、`0x20`、`0x74`，照 Linux `vop2_parse_alpha`，见[叠加平面的翻页](../../mpo/plane-flip/design.md#混合器)）：叠加窗口在桌面之下，桌面的混合器决定它盖不盖住下层，多平面翻页再按层 0 的混合改写它。桌面在本口首槽时不经混合器，没有这一步。Cluster 桌面另写它自己的混合级四笔（`RkgDispCalcMpoClusterMixWrites`）。
6. `BG_MIX_CTRL` 的 `[31:24]`（读改写）与 `PRE_SCAN_HTIMING`。
7. 第 2～6 步排成一个写组，连同本口 `CFG_DONE` 经中断同步一笔写完（`RkgDispVop2CommitSync`），与 DIRQL 的翻页串行；等提交位自清，按写组逐笔读回（同一寄存器只比最后一笔，共享的层序寄存器不比）。
8. 失败收口：参数与前置不合格时零写入；写过窗口之后的失败（提交未确认、读回不一致）不回滚，窗口留给 `RkgDispLayerUnbind` 关掉。VOP2 可能还在读这块缓冲，把窗口收回比留着更危险。

撤回先撤本口的光标图层与叠加窗口，再只关桌面窗口：Esmart 把写入前的 `REGION0_CTRL` 的 `WIN_EN` 与格式位写回再提交；Cluster 清 `WIN_CTRL0` 与 `CLUSTER_CTRL` 的 bit0 两笔（格式、行缓冲与总线号是共享位，关窗口不动它们）。槽、port mux 与桌面的混合器都不写：回收一个槽要连带挪后面口的槽区间，下一次绑定会重写混合器。

- 写入前的 `REGION0_CTRL` 记在显示上下文的 `LayerEntry`（`RKG_DISP_LAYER_ENTRY`）里，与点亮记录 `VpEntry` 同样随上下文分配清零，初值即没绑。
- 绑定由 Commit、翻页、可见性与唤醒调用：换模式先解绑，Commit 按生效模式与源提交的缩放记下窗口描述，`RkgDispPort1Bind` 按描述与同号提交的地址绑。绑定的前提是 PHY 与 HDMI 控制器已按同一个模式配好。生效时序不变而窗口几何变了时不解绑：翻页按新描述写整张窗口表，见[翻页 › 第二个口的描述与绑定](../../scanout/flip/design.md#第二个口的描述与绑定)。
- 复制期间两个口各绑自己的桌面窗口，两个窗口扫描同一个源：第二个口照常点亮，没有"图层不绑"的特例；带缩放的几何见[复制模式 › 缩放](../clone-mode/design.md#缩放)。
- 第二个口绑桌面时，`RkgDispPort1Bind` 经 `RkgDispLayerBindGeom` 把窗口几何的源宽高（即源提交模式的宽高）当作缓冲宽高。本口当前布局是 AFBC 时，缓冲宽高等于几何的源宽高才按 `RkgDispCalcMpoClusterAfbcWrites` 的 20 笔打开；不等时零写入、等下一帧并写原因（`layer bind held ...`）。AFBC 写表可裁源矩形，比的是缓冲与窗口取数的源，不是生效模式：带缩放时源与生效模式尺寸不同，照样按 AFBC 表打开。AFBC 的 20 笔与 11/13 笔线性表用同一份窗口几何：源矩形取源宽高，目标矩形（左上角与宽高）与缩放取缩放计划，本口有效区取几何的有效区（AFBC 入参由 `RkgDispCalcDeskAfbcGeom` 填，线性 Cluster 13 笔的入参由 `RkgDispCalcDeskLinearGeom` 填，见 [Cluster 窗口与 AFBC › 桌面窗口的窗口几何与缩放](../../mpo/cluster-afbc/design.md#桌面窗口的窗口几何与缩放)）。居中与保持宽高比时目标矩形的左上角不在原点，CLUSTER1 的 `WIN_DSP_ST` 写左上角、`WIN_DSP_INFO` 写目标矩形的宽高，与 ESMART0 的 11 笔同值。当前布局是线性（含未记录 0）时按线性表打开。`Geom` 为空时 `RkgDispLayerBindGeom` 按生效模式造 1:1 的几何，把模式的宽高当作缓冲宽高。
- 绑定写完桌面窗口并确认提交后，把这次的窗口几何记进本口的窗口几何记录（`RkgDispDeskGeomPublish`）；翻页之后写整张表（换成 AFBC 表，或退回、重写线性表）时按这份记录填源矩形、目标矩形与缩放。

### 并发与加锁

- IRQL：PASSIVE。要睡眠轮询与多次读改写。
- 持有的锁：调用者在 PASSIVE 持 `Disp->Lock`，与点亮同一把锁。

## 混合槽划分

CLUSTER0 是目标 2（DP）的桌面窗口，按"目标 2 在不在已提交拓扑"在 VP0 与第二个口之间搬：不在时它是第二个口的第二个叠加
窗口，在时归 VP0 作目标 2 的桌面。两个方向的两笔值由同一个纯函数 `RkgDispCalcMpoSlotSplit`
（`driver/dispout_mpo_calc.c`）给出，时机、次序与失败处置见[图层池](../../mpo/layer-pool/design.md)的"CLUSTER0 的归属"
一节。本模块写这两个共享寄存器：

| 时机 | 调用点 | `OVL_PORT_SEL` | `OVL_LAYER_SEL` |
|---|---|---|---|
| 显示上下文建立、接管快照之后、任何点亮之前 | `RkgDispVpSlotsSplitApply`（`driver/dispout_vop2.c`，由 `RkgDispMpoStartup` 调一次） | 按"目标 2 不在拓扑"：port mux VP0 8、VP1 3、VP2 7、VP3 7，CLUSTER0 归第二个口 | 第二个口当前桌面的四格布局（`0x74563102` 或 `0x74563210`） |
| 目标 2 进入已提交拓扑（点亮 VP0 之前）、离开（关完输出之后） | `RkgDispCluster0Move`（同文件） | 按方向：给 VP0 时 VP0 0、CLUSTER0 归 VP0；还给第二个口时回到上一行那一组 | 同上，随方向换 |

- port mux 按"到本 VP 为止累计的层数减 1"写：给 VP0 时 VP0 0、不在时 VP0 没有槽（8），VP1 两种方向都是 3、VP2 7、
  VP3 7（RK3588 固定）[参考:
  ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:2164-2184]、[参考: 同文件 :2217-2258]。
  两个方向只差 VP0 的 mux 与 `cluster0_sel_port`（`OVL_PORT_SEL` 差 `0x00010008`），其余位逐位保持入参的值。
- 启动时还没有提交过拓扑，目标 2 一定不在；开关 `DpPort` 为 0 表示目标 2 永不进拓扑，同样按"不在"算，于是 CLUSTER0
  一直归第二个口。启动这一笔不改固件画面：第二个口正由固件扫描，层序只在 VP1 的槽 0～3 之内对调、VP1 的 port mux 两种
  方向都是 3（背景延迟因此不变），第一个口 VP2 与 VP3 的格、CLUSTER0 之外各窗口的归属逐位保持原值；第二个口在出的那个
  窗口（固件的桌面）在四格层序里落在 zpos 0，也就是本口最底层、不经混合器，内容与缓冲都不变。
- CLUSTER0 的使能位读出为 1 时先关它再改归属（`RkgDispDpDeskClose`：两个使能位清 0、VP0 的 `CFG_DONE`、出帧时等自清），
  关不掉时两笔都不写并写一行 W。开着改归属会让这个窗口在两个 VP 之间被两个混合链同时选中，厂商内核明确避免这一情形。
- 两个共享寄存器随 `OVL_CTRL` `[31:30]` 选定的那个 VP 的帧同步生效。显示上下文建立时第一个口（VP2）可能没有被固件
  点亮（接管的跳过路径），它的 `CFG_DONE` 不自清，按帧同步写进去的值不生效。启动那一笔的做法：置 `OVL_CTRL` 的 bit28
  （`LAYERSEL_REGDONE_IMD`，立即生效），把 `OVL_CTRL`、`OVL_PORT_SEL` 与要改的 `OVL_LAYER_SEL` 一笔写完，再把 bit28
  恢复成写前的值。恢复是本驱动的选择，后续的帧同步写组依赖这一位为 0；参考只置位、不恢复 [参考:
  edk2-rk3588-pr/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:857-880]。
- 启动那一笔写完按"哪个寄存器变了就轮询哪个"读回（10 us 一步、至多 50 ms）：两笔都变了就两个都轮询，只变一个就只轮询
  它。任一读回不等于新值时写一行 W，写出两笔的读回值、"没有 VP 在取影子寄存器"这一原因与 `OVL_CTRL` 的 `[31:30]`、
  bit28，并丢掉两个寄存器的软件记录（`OvlValid` 的两位），下一次读从硬件取，池与混合器按硬件值算。两笔在同一组影子里，
  任一没生效都说明没有 VP 在取这组影子寄存器。
- 层序排不出来时启动那一笔两笔都不写并写一行 W（对象是划分、字段是 `OVL_LAYER_SEL`、取值是现值与目标值）：目标 2 不在
  拓扑的方向排不出四格层序时没有别的处置办法，写一半会让第二个口的桌面留在错位的槽上。
- 层序算不出来时搬口也整笔拒绝（`RkgDispCalcCluster0MovePlan` 回 `RKG_DISP_CL0_ORDER`），搬口只在两个方向上各写一次。
- 运行中只在目标 2 进出已提交拓扑时搬（`RkgDispCluster0Move` 的四步：关窗口等自清 → 写两笔等读回 → 层序与第二个口
  层 1 的混合器随写组一笔提交 → 还给第二个口时按池核对）。插拔、显示器电源与子设备电源事件都不搬：那些事件里只有提交
  拓扑会让系统重查各源的叠加能力。
- 目标 2 在拓扑时第二个口的槽区间是 1～3：槽 1 成了它的首槽、不经混合器，桌面 CLUSTER1 仍在槽 2、用混合器 `0x660`；
  不在时是 0～3，层 1 是槽 1 的 CLUSTER0（混合器 `0x650`）、层 2 是槽 0 的 ESMART0（本口首槽、不经混合器）。第一个口的
  区间两种情况下都是 4～7，混合器不变。

## DSP-HDMI-VP-BASE 换基址与桌面窗口

### 触发条件

当翻页要换扫描地址、中断路径要读回扫描地址、第一个口的接管或显示器电源要交还地址时，调本微模块。每帧路径在 DIRQL，只写、只读。

### 流程

每口"当前桌面窗口"的记录在显示上下文里：建立时按 `DeskCluster` 定值（bit1 = 1 时第二个口是 CLUSTER1），第一个口仍是 ESMART2。翻页的写点与中断读回都按它取 MST 偏移，记录只在端口没出图的上下文里改。

| 口 | 记录 | MST 偏移 | 何时用 |
|---|---|---|---|
| 第二个口 | ESMART0 | `0x1814`（块 `0x1800` + `0x14`） | `DeskCluster` bit1 = 0（含 `Mpo` = 0 时 `DeskCluster` 的缺省 0）；也是记录的回退值 |
| 第二个口 | CLUSTER1 | `0x1210`（块 `0x1200` + `0x10`） | `DeskCluster` bit1 = 1 |
| 第一个口 | ESMART2 | `0x1C14`（块 `0x1C00` + `0x14`） | 缺省；也是记录的回退值 |
| 第一个口 | CLUSTER2 | `0x1410`（块 `0x1400` + `0x10`） | 第一个口的换窗路径（见[第一个口的接管](../../scanout/port0-takeover/README.md)） |

- 桌面窗口绑上之后，翻页每帧写整张窗口表（`RkgDispIssueDeskTable`），与地址同一笔 `CFG_DONE`；表的 VIR 按送来的缓冲自己的行距写，缓冲行距与绑定时不同（例如模式切换那一次送来的分配与提交模式不同）时画面也不斜。第二个口的窗口描述是 `RKG_DISP.Port1.Port1Win`（宽、高、行距打成一个 64 位量，提交 VidPn 时记下，翻页只读不写），判定见[翻页的设计 › 桌面窗口：一份描述、一个写点](../../scanout/flip/design.md#桌面窗口：一份描述、一个写点)。
- 窗口不归本驱动描述时（没绑桌面、第一个口沿用固件窗口）翻页只写地址：`RkgDispIssueBaseLayout` 写本口图层的 MST 再提交。`RkgDispReadBase` 读回已生效的地址。
- 慢路径 `RkgDispSwitchDesk` 先读回、再写整张表或新地址、按预算轮询读回；整张表超时关窗口，只写地址超时按进入前地址回滚，结果由出参给出。`RkgDispSwitchScanBase` 是它线性只写地址的入口。写组、提交、等待与读回都经 `RkgDispVop2Settle`，写组在中断同步里与翻页串行。
- `RkgDispVop2DeskWin` 按每口记录取当前桌面窗口，`RkgDispCalcDeskMstOff` 把它换成 MST 偏移。开关为 0 时换算结果与端口表常量逐项相同。
- Cluster 块内的偏移与 Esmart 不同：`YRGB_MST` 在块内 `+0x10`，Esmart 在 `+0x14`。位定义见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#Cluster%20窗口)与 [Cluster 窗口与 AFBC](../../mpo/cluster-afbc/README.md)。
- 换模式关掉的桌面窗口与慢路径超时关掉的窗口都由翻页按描述写整张表重开（`RkgDispIssueDeskTable`、`RkgDispSwitchDesk`），第一个口见[第一个口的模式切换](../port0-mode-switch/README.md)。
- 第一个口的快照项表（[项表与写回顺序](../port0-mode-switch/design.md#DSP-HDMI-P0SW-TAB%20项表与写回顺序)）涉及本模块管理的窗口寄存器（窗口块槽 3 是 ESMART2 的 `REGION0_CTRL`，即第一个口的桌面窗口）。从项表取单项一律按块号与块内序号查（`RkgDispCalcSnapFind`），不按正向下标：项表在表尾追加 VO1_GRF 两项之后，下标随表的增删改变，块号与块内序号才是稳定的名字；"运行期表长减某块项数"一类的表尾算式会取到别的槽。桌面换窗取回滚基准按这条规则（见[第一个口的接管 › 桌面窗口](../../scanout/port0-takeover/design.md#DSP-SCAN-PORT0-DESK%20桌面窗口)）。

### 并发与加锁

| 项目 | 规则 |
|---|---|
| 每帧换基址 | DIRQL，只写、只读，不分配、不拿锁 |
| 记录 | 只在端口没出图的上下文里改；翻页的写点与中断读回按记录取偏移 |
| `CFG_DONE` 轮询 | PASSIVE，用 `KeDelayExecutionThread` |

## 依赖

- 依赖 VOP2 主窗的映射（`RKG_DISP.Vop2`；新表时基址取自 `GPU0` `_CRS` 的资源，旧表自映射 `0xFDD90000`）、`GpuLog`、端口描述表 `RkgDispPortHw`。
- 点亮与撤回要按需映射 CRU 与两个 GRF 页，并在结束时解掉；这三页不经 `RKG_DISP` 的常驻映射。
- 点亮与撤回的入口由[模式设置](../../topology/mode-set/README.md)的接上、换模式与关输出序列调用。换基址的入口已被[翻页](../../scanout/flip/README.md)与[第一个口的接管](../../scanout/port0-takeover/README.md)调用。
- [显示器电源](../../monitors/monitor-power/README.md)按拔线撤回的顺序调 `RkgDispLayerUnbind`、`RkgDispVpRestore`（等待机回执）关停第二个口，唤醒时经模式设置的点亮序列重新点亮，再绑 ESMART0，最后用 `RkgDispSwitchScanBase` 写当前扫描地址。`DSP_IF_EN` 的 `[19:18]` 只由点亮序列写 1（VP1），撤回时写回进入前值，没有别的入口改它。
- 绑定的几何按模式来：模式结构 `RKG_DISP_EDID_MODE` 由 [EDID 读取与解析](../../monitors/edid/README.md)给出。
- 端口是否已点亮由 `RkgDispVpLit` 给出，翻页路径也用它。
- 点亮的前提是 PHY 与 HDMI 控制器已按同一个模式配好，两者都归本模块之外。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 时序做成纯函数产出写表 | 判据（1080p60 等于既有常量）只能在电脑上核；执行部分要内核头与映射 | 在点亮序列里直接写常量 | `driver/dispout_calc.c` 的 `RkgDispCalcVpTiming` |
| 时序值按模式计算，不留 1080p60 常量 | 第二个口要按 EDID 换分辨率，一份算法两处用 | 保留常量，换模式时另写一套 | `driver/dispout_calc.c` 的 `RkgDispCalcVpTiming` |
| 待机不轮询提交位 | 待机下端口不取影子寄存器，轮询必然超时 | 与点亮路径一样轮询 | `driver/dispout_vop2.c` 的 `RkgDispVpStandby` |
| 另等 `DSP_HOLD_VALID` 作为待机回执 | 释放扫描缓冲前要确认端口真的停了 | 只写不确认 | `driver/dispout_vop2.c` 的 `RkgDispVpStandby` |
| `bg_dly` 用 Linux 的算式而不是 EDK2 的固定值 | 混合槽与 port mux 不同，固定值只对一种接法成立 | 写死 46 | `driver/dispout_calc.c` 的 `RkgDispCalcBgDly` |
| port mux 由点亮序列从 `OVL_PORT_SEL` 现读后传给算式 | 共享寄存器只读，而纯函数读不了寄存器；读取集中在点亮一处 | 纯函数自己读，或把 port mux 写死 | `driver/dispout_vop2.c` 的 `RkgDispVpReadPortMux` |
| 五个时序偏移只在 `dispout_regs.h` 一处 | 同一组偏移曾有三份三个名字，改一处漏两处 | 纯函数文件与执行侧各写一份 | `driver/dispout_regs.h` 的 `RKG_DISP_VOP2_VP_*` |
| 点亮与撤回各一个入口，失败自动撤回 | 调用者只管顺序与回落，不用记半个状态机 | 由调用者逐步调底层写函数、失败自己收口 | `driver/dispout_vop2.c` 的 `RkgDispVpLightUp` 与 `RkgDispVpRestore` |
| 接口位进入前值记在显示上下文 | 状态与上下文同生命周期，随上下文清零；调用方都有上下文 | 文件静态：驱动重新加载、多个上下文时状态不跟上下文走 | `driver/dispout_state.h` 的 `RKG_DISP_VP_ENTRY`、`Disp->Desk.VpEntry` |
| VP 级四项按状态整字算，撤回不写回 | 参考每次启用整字算、停用只写 standby；按"进入前值 + 残留判定 + 待机前补提交"叠加的做法每种新组合都要再加一支 | 记进入前值、撤回写回 | `driver/dispout_calc.c` 的 `RkgDispCalcVpDspCtrl` 与 `RkgDispCalcYuvVpWrites`；[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1033-1044、1846-1856] |
| 端口常量按端口取（`pre_scan_max_dly`、极性字段、接口位） | 第一个口（VP2）没有 HDR 表，`pre_scan_max_dly` 是 52，按 VP1 的 54 算会让 `bg_dly` 与预扫描多 2 | 调用方传常量 | `driver/dispout_calc.c` 的 `RkgDispCalcVpPortParam` |
| 后处理区与 `LINE_FLAG` 做成纯函数，与时序字同源 | 三处同值只在一处计算，换分辨率不会漏改；能在电脑上核 1080p60 等于既有常量 | 各写一份常量，或在点亮序列里现算 | `driver/dispout_calc.c` 的 `RkgDispCalcPostRegion` 与 `RkgDispCalcLineFlag` |
| 背景写黑 | 彩条不迁移，背景没有诊断用途；露黑比露固件残留的颜色干净 | 沿用旧实现的纯蓝 | `driver/dispout_vop2.c` 的 `RkgDispVpLightUp` |
| 共享寄存器按掩码写 | 两个口共用同一批寄存器，动别的位会打断第一个口 | 整字写 | `driver/dispout_vop2.c` 的 `RkgDispVpHiWordWrite` |
| 撤回的等待回执做成参数 | 只有要释放扫描缓冲的调用者才需要等 `DSP_HOLD_VALID` | 一律等，或一律不等 | `driver/dispout_vop2.c` 的 `RkgDispVpRestore` |
| 图层绑定按（窗口, 端口）取参数，窗口做成表 | 一个口一个窗口绑一次，参数按口不同；表与外部文档一一对应，加窗口只改表 | 每个口一个专用函数、参数写死 | `driver/dispout_regs.h` 的 `RkgDispLayerWin` |
| 绑定的槽与共享寄存器值由纯函数计算 | "VP1 绑 ESMART0 计算得到的值等于既有写入值"只能在电脑上核 | 在入口里现算现写 | `driver/dispout_calc.c` 的 `RkgDispCalcLayerPlan` |
| 绑定的几何与行同步宽度按模式计算 | 第二个口按 EDID 换分辨率，几何与 pre-scan 要跟着变；一份模式算法两处用（点亮与绑定）。第二个口另按窗口几何绑定，模式只用来取行同步宽度 | 沿用 1920×1080 的常量；几何一律按模式 1:1 | `driver/dispout_calc.c` 的 `RkgDispCalcLayerGeom`、`RkgDispLayerBindGeom` |
| 绑定的行距取缓冲的行距，不按宽 × 4 | 窗口按 VIR 逐行取像素，VIR 与缓冲的行距不等时整屏斜；系统给主表面的行距按 256 字节取整，720、1360 等宽度比宽 × 4 多一截 | 行距 = 宽 × 4 | `driver/dispout_calc.c` 的 `RkgDispCalcLayerGeomPitch` |
| 每帧写整张窗口表，VIR 取缓冲的行距 | 每帧送来的缓冲正常与绑定时同一行距；不同时（例如模式切换那一次送来的分配与提交模式不同）整张表按缓冲行距写，画面不斜；参考的平面更新每次写整份窗口状态 | 只写 MST、行距不同时另补一笔 VIR（替换前的做法） | `driver/dispout_calc.c` 的 `RkgDispCalcDeskFlipPlan`；参考 `ext-src/linux-mainline-vop2/rockchip_drm_vop2.c` 的 `vop2_plane_atomic_update` |
| 绑定前要求端口已点亮 | 端口没点亮时写窗口是往一个没有时序的口写图层，写进去也看不到 | 不检查，由调用者保证顺序 | `driver/dispout_vop2.c` 的 `RkgDispLayerBindCommon` |
| 桌面图层只放行端口 1，端口 0 的绑定转给硬件光标 | 端口 0 多一层要改第一个口的 port mux 与合成时序，还要挪 VP2 的槽区间；第一个口的图层只有光标那一层 | 端口 0 也按桌面图层绑 | `driver/dispout_vop2.c` 的 `RkgDispLayerBindCommon` |
| 重复绑定按幂等做 | 第二个口现在就是"ESMART0 在 VP1 的槽里"，先查再决定加不加槽，比每次加一层安全 | 每次绑定都新增一层 | `driver/dispout_calc.c` 的 `RkgDispCalcLayerPlan` |
| 加槽以下一口的首个槽为上限 | 下一口的槽表是硬件正在用的，推过去就换掉它的一层 | 只核前一口，让 mux 越过下一口 | `driver/dispout_calc.c` 的 `RkgDispCalcLayerPlan` |
| 空指针返回参数码，不返回端口码 | 日志里"调用方传了空指针"与"端口越界"要分得开 | 沿用 `REJ_PORT` | `driver/dispout_calc.c` 的 `RkgDispCalcLayerPlan` |
| 撤回只关窗口，不回收槽 | 回收一个槽要连带挪后面口的槽区间 | 撤回时把 mux 减一 | `driver/dispout_vop2.c` 的 `RkgDispLayerUnbind` |
| 桌面窗口按记录选，调用方不换名字 | 调 `RkgDispLayerBindGeom` 的路径（Commit、换模式、翻页补绑、显示器电源），每处都要认得 `DeskCluster` 就把开关散开了；入口按记录统一换，调用方仍写 ESMART0 | 各调用点自己按开关挑窗口 | `driver/dispout_calc.c` 的 `RkgDispCalcBindWindow` |
| 桌面的混合器绑定时一律写不透明，Cluster 桌面另写自己的混合级 | 叠加窗口在桌面之下，桌面混合器留着上一次多平面翻页写的预乘 Alpha 时，桌面像素的 Alpha 会透出下层；取值照 Linux 算 | 只给 Cluster 桌面写全 0、Esmart 桌面不写（替换前的做法） | `driver/dispout_vop2.c` 的 `RkgDispLayerBindCommon` |
| 换基址的偏移按记录取 | bit1 = 1 时桌面在 CLUSTER1，MST 在 `0x1210`；翻页每帧写、中断读回，写错窗口会把地址送进别人的寄存器。记录只在端口没出图的上下文里改 | 各写点继续用端口表常量 `MstOff` | `driver/dispout_calc.c` 的 `RkgDispCalcDeskMstOff` 与 `driver/dispout_vop2.c` 的 `RkgDispIssueBaseLayout` |
