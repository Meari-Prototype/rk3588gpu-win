# 硬件光标的窗口、写表与撤回

本文件写本模块用的窗口、光标用的混合器、写表、撤回值与提交口径。窗口编号表、各口的 `cursor-win-id`、槽与归属的算法、
混合器 Alpha 的基址与位域见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#叠加图层与光标)，这里不复述。

## 本模块用的窗口

| 口 | 光标候选窗口 | 桌面窗口 | 桌面窗口的 WinOffset |
|---|---|---|---|
| 第一个口（VP2） | CLUSTER2、ESMART2、ESMART3 | ESMART2（`DeskCluster` bit0 = 1 时换到 CLUSTER2） | `0x1C00`（换到 CLUSTER2 后桌面在 `0x1400`） |
| 第二个口（VP1） | CLUSTER1、ESMART1 | ESMART0（`DeskCluster` bit1 = 1 时是 CLUSTER1） | `0x1800`（CLUSTER1 是 `0x1200`） |

- 窗口按编码固定，本驱动不读设备树。
- 运行时设备树给 VP2 的 `cursor-win-id` 是 ESMART2（编号 8）。该窗口在本驱动里装桌面，因此不能直接拿来当光标窗口。
  开发板实测属性值。
- VP2 名下另一个窗口是 CLUSTER2（编号 6、WinOffset `0x1400`、LayerSelWinID 4）
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data 的 layer_sel_id）]`。

第一个口的光标取 **ESMART3**（`0x1E00`，窗口编号 9，`LayerSelWinID` 7，归属字段 `[31:30]`）。三个候选的取舍：

| 候选 | 归属字段 | 槽位 | 结论 |
|---|---|---|---|
| CLUSTER2 | `[21:20]` | 4，在桌面 6 之下 | 不用：光标会被桌面盖住，另要 CLUSTER 的 2 笔与 Cluster 电源域 |
| ESMART1 | `[27:26]` | 3，落在 VP1 的槽区间 | 不用：开发板上端口 1 的掩码是 CLUSTER1 + ESMART1，ESMART1 还是它的光标窗口；要改它就得重排第二个口的槽 |
| ESMART3 | `[31:30]` | 7，在桌面 6 之上 | 用：寄存器布局与桌面窗口相同，两个口的桌面与叠加平面都不用它 |

第二个口的光标取 **ESMART1**（`0x1A00`，窗口编号 3，`LayerSelWinID` 3，归属字段 `[27:26]`）：

- 状态 A 下它已归 VP1、在槽 3，是第二个口最上面一格；桌面窗口是 ESMART0（槽 2）或 CLUSTER1（槽 1），都在它之下。
  层序、归属与 port mux 不用改。
- 设备树给 VP1 的 `cursor-win-id` 就是 3（ESMART1），与 Linux 的用法相同。
- 按"光标用的混合器"一节的规则：VP1 的起始混合器号是 0，ESMART1 的 zpos 是 3，用混合器 2（`0x670`）。Linux
  （Armbian）会话的转储里 VP1 的光标 ESMART1 也用 `0x670`，值是光标的四个 Alpha。
- 读通道号按图层池的表：总线 0，YRGB `0x0C`、UV `0x01`。同一条总线上 CLUSTER1 是 6/7，ESMART0 是 `0x0A`/`0x0B`。
- 第二个口的另一个候选 CLUSTER1 在槽 1，在桌面 ESMART0 之下，不能作光标。

- 开发板实测：端口 1 的 `plane-mask` 为 `0x0a`、`cursor-win-id` 为 3；端口 2 的 `cursor-win-id` 为 8；
  另一个布局（Linux 会话里读到）ESMART3 归 VP3，VP3 不用。
- 窗口偏移取 ESMART0 的 `0x1800` 加 `0x600`，与桌面的 ESMART2 只差 `0x200`，因此绑桌面那 11 笔写可以按新基址
  按原样写。

## 光标用的混合器

光标的四个 Alpha 写在 ESMART3 所在槽对应的混合器里。混合器按槽号统一编号，不按 VP 各自从 0 起。

规则：

1. `0x650`～`0x6BC` 是 7 个混合器（MIX0～MIX6），每个占 `0x10`，内含四个 Alpha 寄存器。8 个槽共用这 7 个混合器。
2. port mux 是该 VP 的最后一个槽号，8 表示该 VP 没有槽。VP 的槽从编号更小的 VP 用完的下一个槽起连续排。
3. VP 的起始混合器号 = 编号更小的 VP 占用的槽数之和，也就是本 VP 的首槽号。
4. 槽位 zpos（本 VP 内从 0 起）的层用混合器"起始号 + zpos − 1"，偏移 = `0x650` + 混合器号 × `0x10`。zpos 0
   是本 VP 的最底层，不经混合器。
5. 槽里放着没开的窗口时，它照样占一个槽，后面的层照样往上数。

依据：

- EDK2 只定义 `MIX0` 一组基址 `0x650`，下一组寄存器是 `0x6C0` 的 HDR0，中间正好 7 组；`NrMixers` 是 7
  `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/Vop2Regs.h:157-164]`、
  `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:382]`。
- EDK2 按 VP 顺序连续填槽，port mux 写"累计层数 − 1"，没有层写 8；`bg_ovl_dly` = (7 − port mux) × 2
  `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:884-900、:927-949]`。
  延迟按 port mux 之后剩下的混合器数补，因此混合链是全局的一条，VP 的输出取在本 VP 最后一个槽之后 `[推断]`。
- Linux（Armbian）会话的转储与规则相符。`OVL_LAYER_SEL` = `0x75643120`、`OVL_PORT_SEL` = `0xE4E47531`，
  四个 port mux 是 1、3、5、7，VP0～VP3 各占两个槽，起始混合器号 0、2、4、6。当时开着的是 VP0 的 CLUSTER0
  （槽 0）与光标 ESMART0（槽 1），VP1 的 CLUSTER1（槽 2）与光标 ESMART1（槽 3），VP2、VP3 没有窗口。
  两个光标都是 zpos 1，按规则用混合器 0（`0x650`）与 2（`0x670`），两处都是光标的四个值；VP2、VP3 的混合器 4、6
  （`0x690`、`0x6B0`）读 0。开发板实测。
- 同一转储里 `0x660`（混合器 1）也是这四个值。它对应 VP1 的首槽（zpos 0），按当时的状态推不出它，来由未确认。

开发板状态 A（Windows，`0x76543210` / `0xa5a47738`）：

| 层 | 槽 | VP | 起始混合器号 | zpos | 混合器 | 偏移 |
|---|---|---|---|---|---|---|
| CLUSTER2 | 4 | VP2 | 4 | 0 | 无 | — |
| CLUSTER3 | 5 | VP2 | 4 | 1 | 4 | `0x690` |
| 桌面 ESMART2 | 6 | VP2 | 4 | 2 | 5 | `0x6A0` |
| 光标 ESMART3 | 7 | VP2 | 4 | 3 | 6 | `0x6B0` |
| ESMART0（第二个口） | 2 | VP1 | 0 | 2 | 1 | `0x660` |

- VP0 的 port mux 是 8（没有槽），VP1 是 3（槽 0～3），因此 VP2 的起始混合器号是 4。
- 驱动只写光标的混合器 6，不改桌面的混合器 5。
- 纯函数 `RkgDispCalcMixer` 按这条规则计算，计划 `RkgDispCalcCursorPlan` 用它得出光标的偏移。

另一种现象（按低号 VP 上开着的窗口数计算起始混合器号）：

- 这样算时把光标算成级 1，写 `0x660`～`0x66C`。日志里 `lower-vp layers 0`、`alpha level 1 at 0x660`。
  开发板实测。
- 提交确认之后窗口 11 笔读回正确，四个 Alpha 读回不符，绑定撤回，系统改用软件光标。
- 同一次开机里第二个口（VP1）处于待机。日志写明待机的口不取影子寄存器，`CFG_DONE` 里 VP1 的位一直置着。
- 按上面的规则，`0x660` 是 VP1 的混合器 1。四个 Alpha 读不回，是因为写进了待机 VP1 的混合器 `[推断]`。
  改写 `0x6B0` 之后的读回已上板验证。

## 写前的只读核对

两个口同一组核对（`RkgDispCursorLayerBind`），任一不合就不写：

1. 光标窗口的归属字段是本口的 VP，或光标窗口不在任何 VP 的槽里（在别的 VP 的槽里时拒绝）。
2. 按层序计划，光标窗口在本口最上面的槽：已在本口槽区间里时槽与 port mux 不变；不在时排到区间末尾、port mux 加 1。
   已在本口但不在最上面时拒绝。桌面窗口要在本口的槽区间里。
3. ESMART 电源域已开：`SYS_PD_CTRL` 的 bit7 与 `SYS_STATUS0` 的 bit15 都是 0。
4. 光标窗口的 `WIN_EN` 为 0。
5. 光标窗口在读通道号表里的两个号与同一条总线上开着的每个窗口现在用着的号都不同。

- 混合槽区间从"前一个口的 port mux + 1"到"本口 port mux"，8 表示该 VP 没有层。
- 第 1、2 项由纯函数 `RkgDispCalcCursorPlan` 判，第 3～5 项读寄存器判。状态 A 是 Windows 下读到的布局（ESMART3 已归
  VP2、在槽 7，ESMART1 已归 VP1、在槽 3），层序不用改；状态 B 是 Linux（Armbian）会话里读到的布局，ESMART3 在 VP3 的
  槽 7，按第 1 项拒绝。
- 计入的细节与拒绝原因见 [design.md › DSP-SCAN-CURS-PLAN](design.md#DSP-SCAN-CURS-PLAN%20绑定计划与写前核对)。

## 绑定写表

两个口同一张写表，按一个写组连同本口 `CFG_DONE` 经中断同步一笔写完（组内都是影子寄存器，顺序不影响结果）。下表的偏移按
第一个口（ESMART3，块基址 `0x1E00`）写；第二个口的 ESMART1 块基址是 `0x1A00`，其余相同：

| 步 | 寄存器 | 值 | 说明 |
|---|---|---|---|
| 1 | `0x604` `OVL_LAYER_SEL`（与 `0x600` `OVL_CTRL`） | 本口最上面的槽写光标窗口的 LayerSelWinID | 只在层序要改时写，写法见[视频端口与图层](../../hdmi/vp-layers/design.md)；状态 A 下不写 |
| 2 | `0x1E08` `AXI_CTRL` | bit1 = 总线号（ESMART3 是 1，ESMART1 是 0） | 与现值相同时不写 |
| 3 | `0x6F8` `SMART_DLY_NUM` | 本窗口的一字节 = 23（ESMART3 `[31:24]`，ESMART1 `[15:8]`） | 与现值相同时不写 |
| 4 | 光标混合器的四组 Alpha（状态 A 下第一个口是混合器 6 的 `0x6B0`～`0x6BC`，第二个口是混合器 2 的 `0x670`～`0x67C`） | `0x00FF0124`、`0x00FF0060`、`0x00000024`、`0x00000074` | 直通像素 Alpha、全局 Alpha `0xff`。偏移按"光标用的混合器"一节由计划计算。桌面的混合器不写 |
| 5 | `0x1E34` `SCL_FACTOR_YRGB` | 0 | 1:1 |
| 6 | `0x1E30` `SCL_CTRL` | `0x44` | 不缩放、降采样双线性 |
| 7 | `0x1E04` `CTRL1` | 清 YMIRROR（bit31 = 0）；`[8:4]`、`[16:12]` = 读通道号表里本窗口的两个号（ESMART3 `0x0A`/`0x0B`，ESMART1 `0x0C`/`0x01`） | 掩码 `0x8001F1F0`。开发板上 ESMART3 从 `0x0000D0C0` 改成 `0x0000B0A0`，与窗口同一笔 `CFG_DONE` 提交；桌面窗口不写 |
| 8 | `0x1E10` `REGION0_CTRL` | 格式 ARGB8888 = 0、GT2/GT4 = 0、`WIN_EN` = 0 | |
| 9 | `0x1E1C` `REGION0_VIR` | 64（256 字节 ÷ 4） | 单位是 32 位字 |
| 10 | `0x1E14` `REGION0_YRGB_MST` | 光标缓冲槽 0 的扫描地址：`vop_mmu` 没就绪时是物理地址，就绪后是自管区的 IOVA `0x00400000` | 非 0、页对齐；就绪后整块缓冲在光标区间 `0x00400000`～`0x0040FFFF` 内，未就绪时末字节小于 4 GiB |
| 11 | `0x1E20` `REGION0_ACT_INFO` | `0x003F003F` | 64×64 |
| 12 | `0x1E24` `REGION0_DSP_INFO` | 同上 | |
| 13 | `0x1E28` `REGION0_DSP_ST` | 0 | |
| 14 | `0x1E10` `REGION0_CTRL` | `WIN_EN` = 0 | 窗口先关着，形状与位置由随后的位置更新写 |
| 15 | `0x1E00` `CTRL0` | RGB 时 RGB2YUV = 0、CSC = BT709L（`0x4`）；YCbCr 输出时 RGB2YUV = 1、CSC 按色彩空间 | 线路格式的转换位并在这一笔里 |
| 16 | `0x6E8` `BG_MIX_CTRL` 的 `[31:24]` 与 `0xE30` `PRE_SCAN_HTIMING` | `bg_dly` 按新 port mux 重算；预扫描 `[31:16]` 按新旧 `bg_dly` 之差改写 | 只在 port mux 改了时写；状态 A 下不写 |
| 17 | `0x000` `CFG_DONE` | 本口的提交值（第一个口 `0x00048004`），轮询到本口位自清 | 一笔提交全部影子寄存器 |

- 第 5～15 步是窗口自己的 11 笔，与绑定桌面窗口同构。
- 第二个口绑上桌面窗口不改第一个口光标的混合器：混合器只随 port mux 与层序变化，第二个口的层序计划把桌面窗口放在 VP1
  自己的槽区间里，要加槽时也不越过 VP2 的首槽。整组写回之后重绑时第二个口可能已绑着 ESMART0，计划照样接受，光标仍写
  `0x6B0`。
- 先层序、后开窗口的顺序与 Linux 一致
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_crtc_atomic_begin、vop2_plane_atomic_update）]`。
- 开发板固件把 8 个混合槽按 4/4 分给 VP1 与 VP2，VP2 的槽 4～7 里只用了槽 6，槽 7 本来就是 ESMART3（状态 A 的
  `WIN_EN` 未读，`[推断]`）。这种布局下第 1 步与第 16 步不写。
- 状态 B（Linux 会话里读到的另一种布局，`0x75643120` / `0xE4E47531`）把两个槽分给 VP3，ESMART3 在 VP3 的槽 7。要用它
  就得把 VP3 槽里的 ESMART3 换出去、改 VP2 与 VP3 的 port mux，驱动不改别的口的槽，按核对第 1 项拒绝。参考的换法与
  迁移之后的取值（VP2 占槽 4～6、ESMART3 在槽 6、混合器 5 `0x6A0`、`bg_dly` 50、`0x32000000` 与 `0x03F1002C`）是开发板
  实测（Linux 会话）。
- 提交之后读回写组的每一笔，同一寄存器写了两笔的只比最后一笔，层序寄存器与 `OVL_CTRL` 不比。

## 撤回写表

两个口同一张，顺序与绑定相反，先关窗口：

| 步 | 寄存器 | 写回值 |
|---|---|---|
| 1 | `0x1E10` `REGION0_CTRL` | `WIN_EN` = 0，其余位保持 |
| 2 | `0x000` `CFG_DONE` | 本口的提交值，轮询到本口位自清，确认窗口已关 |
| 3 | 光标混合器的四组 Alpha | 绑定前读到的值 |
| 4 | `0x1E04` `CTRL1` | 只把 `[8:4]`、`[16:12]` 写回第一次绑定前的值；其它位保持现值 |
| 5 | `0x000` `CFG_DONE` | 同第 2 步 |

- 层序、`OVL_PORT_SEL`、`BG_MIX_CTRL`、`PRE_SCAN_HTIMING`、总线号与窗口延迟不写回：回收一个槽要连带挪后面口的槽区间
  （与桌面窗口撤回同一口径），总线号与窗口延迟与图层池撤回叠加窗口同一口径。第一个口停止设备时，随后的整组写回按快照
  恢复层序与快照里的 6 项。
- 撤回值在写前读出，不按公式反推：开发板上读到过两种槽布局，`BG_MIX_CTRL` 与 `PRE_SCAN_HTIMING` 的旧值不一定等于按
  当前 mux 计算出的值。例：状态 A 的 VP1 `0x6E4` 读 `0x20000000`（`bg_dly` 32），而 mux 3 按 `54 − 8` 应得 46。开发板实测。
- 只等窗口关闭的那笔提交被取走，不必等一整帧。
- 位置频繁变动时，一帧走过 15/16 就把这次更新推到下一帧，避免部分寄存器跨 VSYNC 生效
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_setup_port_mux、legacy_cursor_update 分支）]`。
- 第二个口的光标图层与层序要改的那一支未上板验证。

## 位置与尺寸

- `DSP_ST` 不收负坐标。光标贴左边或上边时把目标矩形裁到有效区，再把源矩形的起点前移、宽高缩小，扫描地址改成
  裁剪后的首像素，`ACT_INFO` 用裁剪后的源尺寸
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_check 的 drm_atomic_helper_check_plane_state、vop2_plane_atomic_update 的 offset 与 act_info）]`。
- 尺寸：源与目标都不小于 4×4，源不超过 4096×4320，缩放 1/8 到 8 倍 `[网页: 同上（vop2_plane_atomic_check）；
  网页: https://www.mail-archive.com/barebox@lists.infradead.org/msg50386.html（rockchip_vop2_reg.c 的 rk3588_vop）]`。
  光标取 1:1，源不超过 64×64。
- 驱动的做法：按 `DSP_ST` 不收负坐标裁剪，扫描地址后移 `SrcY × 256 + SrcX × 4` 字节；窗口至少 4×4，形状小于 4
  时多取槽里的透明像素，贴边只剩不到 4 像素时窗口仍取 4 像素贴边放，图像错开不到 4 像素。
- 桌面带缩放时光标窗口按同一比例缩放：`SCL_FACTOR_YRGB`、`SCL_CTRL` 与 `REGION0_CTRL` 的隔行取位按缩放计划写，
  `DSP_INFO` 写显示的宽高。Esmart 横向缩小时源宽与目标宽都要是偶数。
  理由与写哪几笔见 [design.md › DSP-SCAN-CURS-PLACE](design.md#DSP-SCAN-CURS-PLACE%20位置)。

## 写与提交

- 绑定的写组连同本口的 `CFG_DONE` 经中断同步一笔写完，再轮询到端口的提交位自清。
- 光标在提交未确认或读回不一致时当场按撤回写表写回绑定前的值，再返回错误。窗口开着而状态记成没绑，停止设备时就没人
  关它。
- 开发板上第一次绑定时，读回有 4 处不一致，就是当时写进待机 VP1 混合器的四个 Alpha：汇总行打出的窗口 11 笔里，
  只有被覆盖的格式那一笔与读回不同，它不参加比对。驱动按失败撤回，系统改用软件光标。开发板实测。
- 位置与形状的更新只写扫描地址、尺寸、`DSP_ST` 与 `WIN_EN`，发一笔 `CFG_DONE`：挪位置不等提交，换形状等提交
  自清（旧槽之后才能再写）。见 [design.md › 写与提交](design.md#写与提交)。
