# 图层池的平台事实

本文件写 VOP2 的层序、归属、混合器、总线与读通道号里本模块用到的事实。通用规则在
[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，本文仅写结论。

## 两个口的槽与归属

开发板实测的 Windows 会话读到状态 A：`OVL_LAYER_SEL` = `0x76543210`、`OVL_PORT_SEL` = `0xa5a47738`。解出来是：

| 窗口 | 槽 | 归属 | 本驱动里的用途 |
|---|---|---|---|
| CLUSTER0 | 0 | VP0 | 目标 2（DP）的桌面窗口；归属改成第二个口时是它的第二层叠加窗口（槽 0），由本模块按目标 2 在不在已提交拓扑切 |
| CLUSTER1 | 1 | VP1 | 第二个口缺省布局的层 1；`DeskCluster` bit1 = 1 时是第二个口的桌面（绑定把它换到槽 2） |
| ESMART0 | 2 | VP1 | 第二个口的桌面；bit1 = 1 时降到槽 1，是层 1 |
| ESMART1 | 3 | VP1 | 第二个口的光标窗口（最上面一格） |
| CLUSTER2 | 4 | VP2 | 第一个口缺省布局的层 2；接管换窗之后是桌面（记录在 `DeskWin[0]`，换窗把它换到槽 6） |
| CLUSTER3 | 5 | VP2 | 第一个口两张布局的层 1 |
| ESMART2 | 6 | VP2 | 第一个口的桌面；CLUSTER2 桌面布局里降到槽 4，是层 2 |
| ESMART3 | 7 | VP2 | 第一个口的光标窗口（最上面一格） |

- 四个 port mux 依次是 8、3、7、7：VP0 没有槽，VP1 占槽 0～3，VP2 占槽 4～7，VP3 没有槽。CLUSTER0 的归属字段是 0（VP0）；
  改成 1（VP1）就是第二个口有四格的那种布局，`OVL_PORT_SEL` 是 `0xA5A57738`。
- 目标 2（DP）报出来时驱动改成 0、3、7、7，层序把 CLUSTER0 放在槽 0：VP0 占槽 0，VP1 占槽 1～3，VP2 仍占槽 4～7。
  开关 `DpPort` 为 0 时保持固件的 8、3、7、7。写入时机与位置见[显示目标接入的槽位一节](../../../usbc-dp/output/target/design.md#DPA-OUT-TGT-SET%20换模式与点亮)。
- 槽号小的在下。两个口都换到 Cluster 桌面、按多平面叠加的布局写定层序之后，`OVL_LAYER_SEL` 的写入值是 `0x74563102`（由层序计划计算得到，开发板上没有读过）：
  第一个口槽 4～7 是 ESMART2、CLUSTER3、CLUSTER2、ESMART3，第二个口槽 0～3 是 ESMART0、CLUSTER0、CLUSTER1、ESMART1；
  `OVL_PORT_SEL` 不变。只换一个口时另一个口的格保持状态 A 的值。
- CLUSTER0 归第二个口时第二个口有四格，层序按槽 0～3 排成 CLUSTER0、本口的两个叠加窗口、桌面、光标：CLUSTER1 桌面
  （`DeskCluster` bit1 = 1）是 `0x74563102`，ESMART0 桌面是 `0x74563210`（由状态 A 的归属值按槽位表算出）。
- 归属字段的次序与层序的窗口编号次序不同：`OVL_PORT_SEL` 里每个窗口一个 2 位字段，从 bit16 起依次是
  `cluster0_sel_port`、`cluster1_sel_port`、`cluster2_sel_port`、`cluster3_sel_port`、`esmart0_sel_port` …
  `esmart3_sel_port`（最后一个是 31:30）[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:9205-9300]；窗口表
  `RkgDispLayerWin` 的 `PortOffset` 就是这个序号（CLUSTER0 0、CLUSTER1 1、CLUSTER2 2、CLUSTER3 3、ESMART0 4 …）。
  `OVL_LAYER_SEL` 每 4 位一个槽，槽里写的是窗口的 `LayerSelId`（CLUSTER0 0、CLUSTER1 1、ESMART0 2、ESMART1 3、
  CLUSTER2 4、CLUSTER3 5、ESMART2 6、ESMART3 7），两个次序不能混用。
- 八个归属字段是每窗口 2 位，从 bit16 起；值是该窗口所属的 VP 号。
- 寄存器位定义见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。

开发板实测的 Armbian 会话读到状态 B：`OVL_LAYER_SEL` = `0x75643120`、`OVL_PORT_SEL` = `0xE4E47531`。
这份布局里每个 VP 占两个槽，VP2 占槽 4～5。槽 5 是 ESMART2，槽 6 是 CLUSTER3，槽 7 是 ESMART3 且归 VP3。
按本模块的判据，第二个口的桌面 ESMART0 归 VP0（不是 VP1），第一个口的叠加窗口 ESMART3 归 VP3，两口都不可用
（`TestMpoPool`，`test/disp/mpo_pool.c`）。

## 混合器

7 个混合器按槽号统一编号，8 个槽共用。混合器的第一个 Alpha 寄存器在 `0x650` + 混合器号 × `0x10`；
混合器号 = 本 VP 的起始号（编号更小的 VP 占用的槽数之和）+ 本 VP 内的槽位 − 1，槽位 0 是本 VP 最底层、不经混合器。
算式见 `RkgDispCalcMixer`（`driver/dispout_calc.c`）。

混合器跟着槽走，不跟着窗口走：固件的 port mux 下，VP1 的槽 1、2、3 用混合器 0、1、2（`0x650`、`0x660`、`0x670`），
VP2 的槽 5、6、7 用混合器 4、5、6（`0x690`、`0x6A0`、`0x6B0`），两个口的首槽（槽 0、槽 4）不经混合器。目标 2 报出来
之后 VP0 占槽 0、VP1 占槽 1～3：VP1 的槽 1 成了它的首槽、不经混合器，槽 2、3 用混合器 1、2（`0x660`、`0x670`）；
VP2 的混合器不变。CLUSTER0 归第二个口时不划槽给 VP0：VP1 占槽 0～3，槽 1、2、3 用混合器 0、1、2（`0x650`、`0x660`、
`0x670`），槽 0 是本口首槽、不经混合器。因此四种配置下桌面都在 `0x660`（第二个口）或 `0x6A0`（第一个口）；第二个口的层 1 在固件的
槽区间（0～3）下用 `0x650`，在新区间（1～3）下是首槽、不经混合器；第一个口的层 1 在 `0x690`，层 2 不经混合器。

谁写哪一组：光标绑定写光标窗口的混合器；第一个口换窗与第二个口绑桌面把桌面所在的混合器写成不透明；多平面翻页的写清单
按层 0 的混合写桌面的混合器、按各叠加平面的混合写它们的混合器；关掉最后一个叠加窗口时把桌面的混合器写回不透明
（取值见[叠加平面的翻页](../plane-flip/design.md#混合器)）。Cluster 窗口另有自己的混合级（`0x610` + Cluster 号 × `0x10`
起四个寄存器），随它的窗口写表一起写（详见[硬件光标的平台事实](../../scanout/cursor/platform.md)与
[图层绑定](../../hdmi/vp-layers/design.md)）。

## 总线与读通道号

VOP2 有两条 AXI 总线：总线 0 可读可写，挂 CLUSTER0/1、ESMART0/1；总线 1 只读，挂 CLUSTER2/3、ESMART2/3。
同一条总线上每个窗口要一对互不相同的读通道号（YRGB 一个、UV 一个），有效值 `0x1`～`0xE`。

| 窗口 | 总线 | YRGB | UV | 用途 |
|---|---|---|---|---|
| CLUSTER0 | 0 | `0x02` | `0x03` | 目标 2 的桌面窗口；归第二个口时作它的第二层叠加窗口，由翻页的写表写进 `CTRL2`（取自 Linux 的位域表，开发板没读过 CLUSTER0 块） |
| CLUSTER1 | 0 | `0x06` | `0x07` | 第二个口缺省布局的层 1；`DeskCluster` bit1 = 1 时第二个口桌面，由绑定写进 `WIN_CTRL2` |
| CLUSTER2 | 1 | `0x02` | `0x03` | 第一个口缺省布局的层 2；CLUSTER2 桌面时由换窗与第 6 步写进 `WIN_CTRL2` |
| CLUSTER3 | 1 | `0x06` | `0x07` | 第一个口两张布局的层 1，由翻页写表写进 `WIN_CTRL2` |
| ESMART0 | 0 | `0x0A` | `0x0B` | 第二个口桌面（开发板实测读回 `0x0000B0A0`）；bit1 = 1 时作层 1 |
| ESMART1 | 0 | `0x0C` | `0x01` | 第二个口光标（开发板实测读回 `0x000010C0`） |
| ESMART2 | 1 | `0x0C` | `0x0D` | 第一个口桌面（开发板实测读回 `0x0000D0C0`）；CLUSTER2 桌面布局里作层 2，号沿用开机值 |
| ESMART3 | 1 | `0x0A` | `0x0B` | 第一个口光标 |

- CLUSTER1 的 `6`/`7` 与总线 0、CLUSTER2 的 `2`/`3`、CLUSTER3 的 `6`/`7` 取自 Linux 给 RK3588 的分配表，开发板
  `gpudiag vop2` 的读数印证了同一张表的位域（窗口行里 ESMART0 的 `yrgb 0x0A uv 0x0B`）
  见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md) 的读通道号一节。池与桌面绑定共用同一张表（`RkgDispCalcMpoWinIds`）。
- 同一条总线上的号互不重复：总线 0 是 CLUSTER0 `2`/`3`、CLUSTER1 `6`/`7`、ESMART0 `0x0A`/`0x0B`、ESMART1 `0x0C`/`0x01`；总线 1 是
  CLUSTER2 `2`/`3`、CLUSTER3 `6`/`7`、ESMART2 `0x0C`/`0x0D`、ESMART3 `0x0A`/`0x0B`。四种配置下启用前的"读通道号不与
  同总线其它窗口重叠"核对都成立。
- ESMART2 与 ESMART3 开机时的读通道号相同（`0x0C`/`0x0D`）。两个窗口同在总线 1，同号同时取数会让画面错乱，
  因此开 ESMART3 时必须把它的号改成 `0x0A`/`0x0B`，与开窗口同一笔 `CFG_DONE` 提交
  见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md) 的读通道号一节。
- 桌面窗口正在取数，驱动不改它的读通道号；池里的表填的是它当前的号。

## 启用与撤回的寄存器

叠加窗口的身份寄存器由每帧翻页的写表写（主线每次平面更新写这三项
`[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1352-1356]`）；启用只做窗口延迟的一次性写。各项的位置与
开发板实测的现值：

| 寄存器 | 位 | 值 | 谁写 | 开发板实测的现值 |
|---|---|---|---|---|
| 窗口 `CTRL1`（`+0x04`，Esmart） | `[8:4]` YRGB、`[16:12]` UV | 池里的两个读通道号 | 每帧写表 | ESMART0 `0x0000B0A0`；ESMART1 `0x000010C0`；ESMART3 开机 `0x0000D0C0`，写表写 `0x0000B0A0` |
| 窗口 `AXI_CTRL`（`+0x08`，Esmart） | bit1 | 总线号 | 每帧写表 | ESMART0、ESMART1 读 `0x0`、ESMART3 读 `0x2` |
| `SMART_DLY_NUM`（`0x6F8`） | 本窗口那一字节 | 23 | 启用（值已对时不写） | Linux 会话读 `0x17171717`，四个 ESMART 都是 23 |
| 窗口 `CTRL2`（`+0x08`，Cluster） | `[3:0]` YRGB、`[8:5]` UV | 池里的两个读通道号 | 每帧写表 | Windows 下没读过 Cluster 块，CLUSTER3 按 `6`/`7` 写 |
| `CLUSTER_CTRL`（`+0x100`，Cluster） | bit13 | 总线号 | 每帧写表 | 同上没读过；CLUSTER3 在总线 1 |

启用的写入与读回见 `RkgDispMpoPoolEnable`（`driver/dispout_mpo.c`），写表见[叠加平面的翻页](../plane-flip/design.md)。

- Cluster 叠加窗口不写窗口延迟：开发板实测 `0x6F0`/`0x6F4` 每窗一字节已是 4，布局未逐字节核对（与打开写表的
  同一决定）。
- 开关 `Mpo` = 2（探查档）也启用：启用仅看 `Mpo` 非 0。窗口仍然关着（`WIN_EN` 为 0），翻页仍仅写单平面。
- 仅启用关着的窗口。窗口开着时它可能正在被别人取数（`RkgDispMpoPoolEnable`）。
- ESMART 电源域关着时写窗口读不回，按没启用处理：判 `SYS_PD_CTRL` bit7 与 `SYS_STATUS0` bit15
  （`RkgDispCalcMpoPoolOpen`，`driver/dispout_mpo_calc.c`）。
- 叠加窗口的读通道号与同总线的桌面窗口相同（重叠）时不启用。桌面正在取数，本驱动不改它的号
  （`RkgDispCalcMpoPoolOpen`）。
- 撤回只清窗口的使能位（Esmart 的 `REGION0_CTRL` `WIN_EN`；Cluster 的 `WIN_CTRL0` 与 `CLUSTER_CTRL` 两个 bit0），
  其余位保持现值，提交并等自清；读通道号与总线号不写回（`RkgDispMpoPoolDisable`）。
- ESMART3 上的两个读通道号第一次由光标绑定写进 `0x0A`/`0x0B`，开发板实测读回 `0x0000B0A0`。`HwCursor` = 0 时
  同一组值由本模块写。

## 电源域与窗口延迟

- ESMART1、ESMART2、ESMART3 共用 `PD_ESMART`，ESMART0 没有电源域。开关是 `SYS_PD_CTRL`（`0x034`）bit7，置 1 关电。
  开发板实测 `SYS_PD_CTRL` = 0，即 Esmart 都开着。
- 窗口延迟 `SMART_DLY_NUM`（`0x6F8`）每个 ESMART 一字节。Linux 给四个 ESMART 都写 23，Linux 会话读到 `0x17171717`；
  Windows 下没读过。启用叠加窗口时本模块读整字、仅改本窗口那一字节，写 23，与 Linux 相同的值
  （`RkgDispCalcMpoEnableIds`，`driver/dispout_mpo_calc.c`）。
- 往待机的口写的影子寄存器读不回，提交位一直置着。本模块的启用与撤回都在端口取数时做，判据是 `CFG_DONE` 自清；
  没有映射或窗口块算不出时一笔不写（`RkgDispMpoPoolEnable` 与 `RkgDispMpoPoolDisable`）。
