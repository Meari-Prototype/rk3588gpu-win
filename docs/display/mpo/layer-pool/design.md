# 图层池的设计

本文件写图层池规划的判据、检查顺序、数据结构与设计选择。硬件事实见 [platform.md](platform.md)。

## 概述

池的输入是两个层序寄存器最后写入的值、端口号、复制模式、光标开关、`Mpo` 开关与当前桌面窗口的记录。规划函数是纯函数：
每个口算一份表，含桌面窗口加最多两个叠加窗口，以及每项的窗口编号、槽、混合器偏移、总线号与两个读通道号。
规划完成之后，启用函数按表核对叠加窗口并做一次性写（Esmart 的窗口延迟）；撤回函数关窗口。窗口的身份（读通道号与
总线号）随每帧翻页的写表写。

## DSP-MPO-POOL-PLAN 槽位与窗口规划

### 上下次序

WDK 规定层号 0 的平面在最上，层号自上而下连续："The top plane (in the z-direction) has index zero. The planes' index
values must be sequential from top to bottom."
[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_plane3.md:55-57]。
系统把自己合成的桌面放在层 0，要求预乘 Alpha（`Blend` = 1），视频等叠加平面放在层 1、层 2，桌面在叠加平面可见处是
透明洞（开发板实测：Chrome 播放视频时层 0 `Blend 0x1`、层 1 `Blend 0x0`）。因此每口的槽区间自上而下排成：

1. 光标窗口（本口最上面一格；第一个口 ESMART3、第二个口 ESMART1）。光标是系统单独的指针平面，不属于多平面叠加的层号。
2. 承载层 0 的桌面窗口。
3. 承载层 1 的叠加窗口。
4. 承载层 2 的叠加窗口。

槽号小的在下（VOP2 的 `OVL_LAYER_SEL` 每 4 位一个槽，见[平台事实](platform.md)）。

### 槽位表：按 CLUSTER0 的归属分两组

每口最多三个窗口进池：桌面窗口加两个叠加窗口。按桌面布局查表（`RkgDispMpoPortSelVp0`、`RkgDispMpoPortSelVp1`，
`driver/dispout_mpo_calc.c`），用哪一张由 `OVL_PORT_SEL` 的集群 0 归属字段（`cluster0_sel_port`）决定：归 VP0 时
CLUSTER0 是目标 2 的桌面窗口，第二个口的叠加窗口之下只剩槽 1，池报两个平面；归第二个口时 CLUSTER0 是它最底那一格
（槽 0），第二个口与第一个口同构，池报三个平面。归属字段是判据的一部分，不另传开关：池、层序计划与混合槽划分都按同一个
入参的 `OVL_PORT_SEL` 选表，三处不会各选一张布局。布局表里叠加窗口的个数另写在 `NOver`：CLUSTER0 的窗口编号就是 0，
不能用 0 当"没有这个窗口"。第一个口的两张布局没有 CLUSTER0，两组里逐个相同。

"层序"一列是两个口都按本表写定之后 `OVL_LAYER_SEL` 里本口的那几格（从开发板状态 A `0x76543210` 起，按本表算出的值）。
混合器偏移按 `RkgDispCalcMixer` 从写定的层序算，本口首槽不经混合器（记 0）。总线与读通道号见[平台事实](platform.md)
的读通道号表。

| CLUSTER0 归谁 | 配置 | 层序（本口的格） | 格 | 窗口 | 槽 | 混合器 | 总线 | 读通道号 |
|---|---|---|---|---|---|---|---|---|
| VP0 | 第一个口缺省（ESMART2 桌面，VP2 槽 4～7） | 状态 A 原样：`0x7654....` | 光标 | ESMART3 | 7 | `0x6B0` | 1 | `0x0A`/`0x0B` |
| | | | 层 0 桌面 | ESMART2 | 6 | `0x6A0` | 1 | `0x0C`/`0x0D` |
| | | | 层 1 | CLUSTER3 | 5 | `0x690` | 1 | 6/7 |
| | | | 层 2 | CLUSTER2 | 4 | 0（本口首槽） | 1 | 2/3 |
| VP0 | 第一个口 `DeskCluster` bit0 换窗之后（CLUSTER2 桌面） | 换窗对调槽 4 与槽 6：`0x7456....` | 光标 | ESMART3 | 7 | `0x6B0` | 1 | `0x0A`/`0x0B` |
| | | | 层 0 桌面 | CLUSTER2 | 6 | `0x6A0` | 1 | 2/3 |
| | | | 层 1 | CLUSTER3 | 5 | `0x690` | 1 | 6/7 |
| | | | 层 2 | ESMART2 | 4 | 0（本口首槽） | 1 | `0x0C`/`0x0D` |
| VP0 | 第二个口缺省（ESMART0 桌面，VP1 槽 1～3） | 状态 A 原样：`0x....3210` | 光标 | ESMART1 | 3 | `0x670` | 0 | `0x0C`/`0x01` |
| | | | 层 0 桌面 | ESMART0 | 2 | `0x660` | 0 | `0x0A`/`0x0B` |
| | | | 层 1 | CLUSTER1 | 1 | 固件布局 `0x650`；槽区间 1～3 时是本口首槽，不经混合器 | 0 | 6/7 |
| | | | 层 2 | 无（槽 0 是归 VP0 的 CLUSTER0） | — | — | — | — |
| VP0 | 第二个口 `DeskCluster` bit1 = 1（CLUSTER1 桌面） | 绑定对调槽 1 与槽 2：`0x....3120` | 光标 | ESMART1 | 3 | `0x670` | 0 | `0x0C`/`0x01` |
| | | | 层 0 桌面 | CLUSTER1 | 2 | `0x660` | 0 | 6/7 |
| | | | 层 1 | ESMART0 | 1 | 同上（槽区间 1～3 时不经混合器） | 0 | `0x0A`/`0x0B` |
| | | | 层 2 | 无（同上） | — | — | — | — |
| 第二个口 | 第二个口缺省（ESMART0 桌面，VP1 槽 0～3） | 四格：`0x74563210` | 光标 | ESMART1 | 3 | `0x670` | 0 | `0x0C`/`0x01` |
| | | | 层 0 桌面 | ESMART0 | 2 | `0x660` | 0 | `0x0A`/`0x0B` |
| | | | 层 1 | CLUSTER1 | 1 | `0x650` | 0 | 6/7 |
| | | | 层 2 | CLUSTER0 | 0 | 0（本口首槽） | 0 | 2/3 |
| 第二个口 | 第二个口 `DeskCluster` bit1 = 1（CLUSTER1 桌面） | 四格：`0x74563102` | 光标 | ESMART1 | 3 | `0x670` | 0 | `0x0C`/`0x01` |
| | | | 层 0 桌面 | CLUSTER1 | 2 | `0x660` | 0 | 6/7 |
| | | | 层 1 | CLUSTER0 | 1 | `0x650` | 0 | 2/3 |
| | | | 层 2 | ESMART0 | 0 | 0（本口首槽） | 0 | `0x0A`/`0x0B` |

依据：

- 窗口的块偏移与 LayerSelWinID 取 `driver/dispout_regs.h` 的窗口表；状态 A 的层序与归属是开发板实测
  （`OVL_LAYER_SEL` = `0x76543210`、`OVL_PORT_SEL` = `0xa5a47738`）。CLUSTER0 归第二个口的两笔（归属 `0xA5A57738`、
  层序 `0x74563102` 与 `0x74563210`）由状态 A 的归属值按本表算出，只改 `cluster0_sel_port` 与第二个口的格。
- Cluster 与 Esmart 窗口能放的槽：Linux 主线按 zpos 把本 VP 的任一平面写进 `OVL_LAYER_SEL` 的任一格，窗口类别不限
  [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2193-2268]；混合器按 zpos 从本 VP 的起始混合器号排
  [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2006-2058]。因此 Cluster 窗口放在 Esmart 桌面之下、Esmart 窗口
  放在 Cluster 桌面之下都可以，混合器只看槽。
- 同一条总线上的读通道号互不重复：总线 1 是 ESMART3 `0x0A`/`0x0B`、ESMART2 `0x0C`/`0x0D`、CLUSTER3 6/7、CLUSTER2 2/3；
  总线 0 是 CLUSTER0 2/3、ESMART1 `0x0C`/`0x01`、ESMART0 `0x0A`/`0x0B`、CLUSTER1 6/7。
- 光标窗口在任何配置下都在最上面一格，光标开关不影响平面数。
- CLUSTER0 归 VP0 时第二个口少一个叠加平面：叠加窗口之下只剩槽 1，没有第二格。池报两个平面，原因码
  `RKG_DISP_MPO_R_NO_OVER2`（`this layout has no second overlay window: the slot below the first overlay holds
  cluster0, which belongs to vp0`），State 仍是"可用"。CLUSTER0 归第二个口时不出现这一条。
- 第二个口的槽区间有两种取值：归 VP0 时是 1～3（VP0 占槽 0）；归第二个口时是固件的 0～3。两种都是本表选出来的那一种
  布局的槽数，层 1 的混合器因此差一格（`0x650` 与"本口首槽、不经混合器"）。

其余规则：

- 桌面按"当前桌面窗口"的记录算：池的入参带 `DeskWin`，它取自 `RKG_DISP.Desk.DeskWin[Port]`。
  第一个口的记录在换窗成功之后才写成 CLUSTER2，失败时留在 ESMART2，因此能力跟着记录走，不跟着开关位走。
  没有记录的老调用方退回按 `DeskCluster` bit1 推导第二个口，再退回缺省布局（`RkgDispMpoLayoutOf`，池与层序计划共用）。
  位定义见[注册表参数的参考](../../../kmd/diagnostics/registry/reference.md)。
- 最下面一层叠加窗口可以在本口首槽（第一个口的层 2 在槽 4），混合器记 0（不经混合器）。
- CLUSTER1 作桌面时绑定会用它的 13 笔写表（读通道号写 `WIN_CTRL2`），序列见
  [视频端口与图层](../../hdmi/vp-layers/design.md)；池仅负责把窗口、槽、混合器与读通道号算对。

### 层与叠加窗口的对应按调用分派

槽位表给出两个叠加窗口与桌面窗口在槽里的次序，不规定层 1、层 2 固定落在哪一个叠加窗口。每层分到哪个窗口按
这一次调用算（`RkgDispCalcMpoAssign`，`driver/dispout_mpo_calc.c`）：

- 线性 YUV 只能进 Esmart（Y2R 与色度平面在 Esmart 窗口里），AFBC 只能进 Cluster（AFBC 解码器在 Cluster 里），
  线性 RGB 两种都行。
- 这次调用之后开着的叠加层数为 2 时，层 1 取上窗口（池的 `Overlay`）、层 2 取下窗口（池的 `Overlay2`），
  与按层号固定取相同。
- 只有一层时，没列出而开着的那层留在原窗口；列出的那层先取层号对应的缺省窗口，不合需要时取另一个叠加窗口，
  两个都不合时拒并写窗口与原因。线性 RGB 因此总回到缺省窗口；只有线性 YUV 与 AFBC 会用到另一个窗口。
- 池里的叠加窗口原来开着、这一笔没有层落在它上面时，这一笔关掉它（按窗口关，不按层关）；同一窗口不会既写又关。

理由：第一个口的两个叠加窗口一个 Cluster、一个 Esmart，而系统只给一个叠加层时多用层 1（开发板实测：Chrome
播放视频时层 0 `Blend 0x1`、层 1 `Blend 0x0`）。固定对应时第一个口收不下 YUV。下窗口的槽号低于上窗口，单层
放到下窗口仍在桌面之下，上下次序不变。CLUSTER0 归 VP0 时第二个口只有一个叠加窗口，分派结果与按层号固定取相同；
归第二个口时它有两个叠加窗口（CLUSTER0 与 ESMART0），与第一个口一样按这一次调用的需要分。窗口的分派与
换窗口的写清单一同生效，步骤见[多平面翻页](../plane-flip/design.md)。

### 层序计划

纯函数 `RkgDispCalcMpoLayerOrder`（`driver/dispout_mpo_calc.c`）按布局算本口要写的 `OVL_LAYER_SEL`：

1. 输入是两个层序寄存器最后写入的值（`RkgDispVop2OvlRead`）、端口号与本口要用的桌面窗口；`OVL_PORT_SEL` 的集群 0
   归属字段另外决定用哪一张布局（见上面槽位表一节的归属字段一段）。
2. 自上而下取光标、桌面、层 1、层 2 四个窗口（第二个口三格或四格，按 CLUSTER0 的归属），目标槽从本口末槽往下排。
3. 逐个把窗口放到目标槽；目标槽原来的窗口换到这个窗口原来的槽，一个窗口不会被两个槽同时选中（与 Linux
   `rk3568_vop2_setup_layer_mixer` 的做法相同 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2260-2268]）。
4. 只改本口槽区间里的格，别的口的格逐位保持原值。port mux 与归属不改：布局里的窗口必须都已在本口槽区间里，不在时
   回 `RKG_DISP_MPO_ORD_NOT_IN_RANGE`，本口的槽少于布局的格数时回 `RKG_DISP_MPO_ORD_FULL`，层序一格都不改。

层序在下面三处写定，写法是 `RkgDispVop2OvlApply`（别的口上一次改的层序未生效时先等，见
[视频端口与图层](../../hdmi/vp-layers/design.md)），与窗口同一笔本口 `CFG_DONE` 生效：

| 时机 | 调用点 | 写什么 |
|---|---|---|
| 第一个口换桌面窗口（接管换到 CLUSTER2；停止设备与交回固件之前换回 ESMART2；换窗读回不符时的当场回滚） | `RkgDispPort0DeskSwitchTo` → `RkgDispPort0OrderAppend`（`driver/dispout_vop2.c`） | 层序（对调槽 4 与槽 6）、桌面窗口所在混合器的不透明四值、Cluster 桌面自己的混合级四值 |
| 第二个口绑桌面窗口 | `RkgDispLayerBindCommon`（`driver/dispout_vop2.c`） | 同上（CLUSTER1 桌面对调槽 1 与槽 2；ESMART0 桌面在状态 A 下不用改） |
| CLUSTER0 的搬口（目标 2 进入已提交拓扑之前、离开并关完输出之后） | `RkgDispCluster0Move`（`driver/dispout_vop2.c`） | 层序与第二个口层 1 的混合器：给 VP0 时 CLUSTER0 与槽 0 的窗口对调，还给第二个口时排四格布局（详见下面"CLUSTER0 的归属"一节） |

- 缺省布局在状态 A 下不用改层序：第一个口 ESMART2 桌面与第二个口 ESMART0 桌面的层序就是固件留下的样子。
- 整组写回按快照恢复第一个口的层序（状态 A），同时把桌面记录搬回 ESMART2，两者一致（见
  [第一个口的模式切换](../../hdmi/port0-mode-switch/design.md)）。
- 整组写回之后设备继续运行时（提交失败、10 秒重写回），桌面要回到 CLUSTER2：桌面主表面是 AFBC 缓冲，ESMART2
  不能扫描。搬回经 `RkgDispPort0DeskToClusterClosed`（关 ESMART2 与 CLUSTER2、写 CLUSTER2 桌面的层序、改记录并
  计入 `->cluster2` 的次数，窗口由随后的翻页打开），调用点是换模式第 6 步、提交失败回到提交前的模式时与之后时序
  不变的提交；10 秒重写回的第二次写回提交位自清之后经并发版本 `RkgDispPort0DeskToClusterLive` 搬。判定次序见
  [模式设置](../../topology/mode-set/design.md#写回快照之后第一个口的桌面窗口)。停止设备的整组写回不搬。
- 层序算不出来时只写一行 `W`（`layer order ... not written: <原因>`），桌面照换、照绑；池按层序现值判，判不过时少报
  叠加平面。

### 判据

一个窗口能进池仅看三条：

1. 窗口在 `OVL_PORT_SEL` 里的归属字段等于本口的视频端口号（第一个口是 2，第二个口是 1）。
2. 窗口的槽在本口的槽区间里。槽区间从"前一口的 port mux + 1"到"本口 port mux"。
3. 叠加窗口的槽低于桌面（或上一层叠加）窗口的槽。槽号小的在下；不低于时上下次序与系统交来的层号相反，叠加平面会
   盖住桌面上本该压在它上面的窗口、控件与字幕。

桌面判不过就整口不可用；层 1 判不过也整口不可用（原因码用 `RKG_DISP_MPO_R_OVER_*` 那一组）；
层 2 判不过时层 1 照报：`Planes` = 2、State 仍是"可用"，原因码用 `RKG_DISP_MPO_R_OVER2_*` 那一组。
判据用的是层序寄存器最后写入的值，不与开发板状态 A 的两个字面量比较：层序没有写定（例如第一个口的记录已在 CLUSTER2
而层序仍是状态 A）时按实际不符的那一条给出原因（`RkgDispMpoPoolFill`，`driver/dispout_mpo_calc.c`）。

检查顺序固定，先判不需要槽表的三条：

1. 端口号越界：返回 `port number out of range`。
2. 开关 `Mpo` 为 0：不看布局，返回 `the Mpo switch is 0`。
3. 桌面窗口：归属、槽、混合器依次判，失败分别返回三条原因。
4. 复制模式下的第二个口：桌面项保留，返回 `RKG_DISP_MPO_POOL_DESKTOP`、`Planes` = 1，叠加项为空，原因码是
   `RKG_DISP_MPO_R_DUAL_TARGET`。复制时 VP2 扫目标 0、VP1 扫目标 1，两个桌面窗口都取数；这里的限制来自现行
   MPO 写清单只有一个 `Port`、完成记录按源只有一份，不是 VP1 不取数。复制源含叠加层时由核对以 `clone` 拒绝。
5. 硬件光标占着本口的光标窗口而这张布局的第一个叠加格就是它时：结论是"仅桌面"。光标窗口在本口最上面一格，六张
   布局的叠加窗口都在桌面之下，这一条只防布局表被改错。
6. 叠加窗口按层号逐个判（层 1、层 2，自上而下），最多两个：归属、槽、与上一层的上下关系、混合器依次判。布局没有
   层 2 时（CLUSTER0 归 VP0 的第二个口）报两个平面，原因写 `RKG_DISP_MPO_R_NO_OVER2`。

混合器偏移 = `0x650` + 混合器号 × `0x10`。混合器号由 `RkgDispCalcMixer` 按槽表现算，本模块不另写一份算法。
窗口在本口首槽（zpos 0）时不经混合器，偏移记 0：第一个口的层 2 在槽 4 就是这一种。

没有平面覆盖的区域显示视频端口的背景色：WDK 要求这样的区域扫黑，可当作最底下有一层黑色的虚拟平面
[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:14]。
桌面不再是最底层之后，桌面在叠加平面处是透明洞，洞里没有叠加平面（叠加层关着、或系统给的洞比叠加平面大）时露出的就是
最底层空槽之下的背景：

- 背景色是本 VP 的 `DSP_BG`：点亮序列按线路编码写黑（RGB 时 0，YCbCr 时 `0x20010200`，见
  [视频端口与图层](../../hdmi/vp-layers/design.md)与[线路格式](../../hdr/wire-format/design.md)）。
- 最底层的空槽是关着的窗口（第一个口的层 2 关着时的槽 4、第二个口归 VP0 的槽 0），不出像素，背景原样透出。
- 桌面的混合器在没有开着的叠加层时保持不透明（见[叠加平面的翻页](../plane-flip/design.md#混合器)）：列出叠加层的翻页与
  关窗路径写不透明，只提层 0 的翻页不写（本口没有开着的叠加层时）。桌面像素的 Alpha 不会让背景透出来。

总线号与两个读通道号按窗口编号查表。ESMART3 在 Windows 下读到的缺省值与 ESMART2 相同（都是 `0x0D` 作 UV），
同总线又同号，因此池里取 `0x0A`/`0x0B`；这一对与光标绑定写表写下的号相同（`RkgDispCalcMpoWinIds`，
`driver/dispout_mpo_calc.c`）。

| 结构 | 谁填 | 谁读 |
|---|---|---|
| `RKG_DISP_MPO_POOL_IN` | 调用方：两个寄存器现值、端口号、复制模式、光标开关、`Mpo` 开关、`DeskCluster` 位掩码原值、本口"当前桌面窗口"的记录 `DeskWin` | 规划函数仅读 |
| `RKG_DISP_MPO_POOL` 与桌面加两个叠加共三项 `RKG_DISP_MPO_WIN` | 规划函数每次整份填好，不可用时把窗口项清 0；第二层叠加不在这张布局时 `Overlay2` 为 0 | 后续能力与核对、翻页、完成上报；诊断把每口的池打出来 |

输出里的 `Owner`、`FirstSlot`、`LastSlot` 是判过的窗口归属原值与本口的槽区间，供日志写出"哪个对象、哪个字段、取值多少"。
槽区间在归属判断之前算好，归属失败时也有值（`RkgDispMpoPoolFill`）。
同一个原因仅写第一次、之后仅计数的规则由调用方做。

## CLUSTER0 的归属（目标 2 进出已提交拓扑时）

CLUSTER0 是目标 2（DP）的桌面窗口，也是"第二个口能不能用 AFBC 主表面直接扫描"的关键：目标 2 不在已提交拓扑时它归第二个
口，作它最底那一格（槽 0）的 Cluster 叠加窗口，第二个口因此有三个平面的池（见上面的槽位表）。判据、时机与次序如下：

| 序号 | 做什么 | 理由 |
|---|---|---|
| 1 | 只看已提交拓扑：目标 2 进入时在点亮 VP0 之前搬给 VP0，离开时在目标 2 关输出（CLUSTER0 关、VP0 待机）之后搬回第二个口 | 只有提交拓扑时系统会重查各源的叠加能力；显示器休眠与唤醒频繁，按电源或热插拔信号搬会反复写共享寄存器 |
| 2 | 一次搬动只改三处：VP0 的 port mux（8 ↔ 0）、`cluster0_sel_port`（第二个口 ↔ VP0）、第二个口的两格层序（槽 0 与槽 1 对调或排四格）。VP1 的 port mux 两种情况都是 3 | 第二个口的背景延迟按 port mux 算，VP1 的 mux 不变它就不变；VP2、VP3 的 mux 与 CLUSTER2/3、ESMART2/3 的归属逐位保持 |
| 3 | 次序照 Linux：开着时先关 CLUSTER0 并等提交位自清 → 经 `RkgDispVop2OvlApply`（端口取第二个口）写 port mux 与归属（中断同步写、自旋等读回）→ 层序与第二个口层 1 的混合器随第二个口的写组一笔 `CFG_DONE` 提交 → 还给第二个口时按池核对 | 厂商内核的注释"a win move from one VP to another need wait one vsync until port_mut take effect before this win can be enabled"：窗口搬到别的 VP 之后要等 port mux 生效才能打开。先改归属再关窗口会让这个窗口被两个混合链同时选中 |
| 4 | 第二个口的叠加层正在 CLUSTER0 上时，搬给 VP0 的那一帧里叠加区露出 VP1 的背景色（黑）一次，dwm 改为合成之后画出来 | 系统会不会先撤回其他源的叠加平面未查到；一次变黑再恢复在 1 秒内是 2 次变化，不超过 P0 的 3 次 |

做法：

- 次序与"要不要写混合器"由纯函数 `RkgDispCalcCluster0MovePlan`（`driver/dispout_calc.c`）给出：入参是方向、两个共享
  寄存器的现值、调用方算好的两笔目标值与层序结果（`RkgDispCalcMpoSlotSplit` 的出参，不另写一份算式）、CLUSTER0 的
  使能位、第二个口层 1 是不是 CLUSTER0，出参是两笔目标值与步骤表（`RKG_DISP_CL0_STEP_*`：关窗口、写两笔、层序与
  混合器、按池核对）。计划另核两件小事：目标值的形状要与方向相符（`RKG_DISP_CL0_TARGET`），层序那一步的结果不是
  成功时整笔拒绝（`RKG_DISP_CL0_ORDER`），所以 `driver/dispout_calc.c` 不引用 `driver/dispout_mpo_calc.c` 的符号。
- 驱动一侧的 `RkgDispCluster0Move`（`driver/dispout_vop2.c`）只按步骤表执行：关窗口用 `RkgDispMpoPoolCloseWindow`，
  写两笔用 `RkgDispVop2OvlApply`，层序与混合器用 `RkgDispVop2Settle` 一笔提交，最后读回两个共享寄存器，都等于目标值
  才算搬成；成功之后按新的两笔再写一行每个口的池结论（格式同启动那一行），切片按这些行判。PASSIVE，调用方持
  `Disp->Lock`（两个共享寄存器的写不在 DIRQL 路径上，与 `RkgDispVop2OvlApply` 同一条件）。
- 四种拒绝：入参或输出为空、窗口表里没有 CLUSTER0（`RKG_DISP_CL0_PARAM`）；还给第二个口时 CLUSTER0 的使能位还是 1，
  也就是目标 2 的桌面窗口还开着（`RKG_DISP_CL0_CL0_ON`）；两笔目标值与方向不符，例如方向是给 VP0、而目标值的
  `cluster0_sel_port` 仍归第二个口（`RKG_DISP_CL0_TARGET`，方向与目标值由 `RkgDispCalcCluster0MovePlan` 比对，一个口
  只能有一个 CLUSTER0）；层序排不出来（`RKG_DISP_CL0_ORDER`，`OrderResult` 给出哪一步）。四种都一笔不写、一个窗口
  不动，由调用方写一行 W（对象 CLUSTER0、字段 `OVL_LAYER_SEL`/`OVL_PORT_SEL`、取值是现值与目标值）。
- 执行步骤时的失败（关窗口的提交位没自清或读回使能位还是 1、port mux 读回不符、层序那一笔提交超时或读回不符、按池核对
  没把 CLUSTER0 认成第二个口的叠加窗口）各写一行 W 并按原因记数（`RKG_DISP.Desk.Cl0MoveRejects`），同一种只写第一次；
  失败时没有写 CLUSTER0 的窗口，窗口交给后续的翻页或收尾路径。
- 步骤走不完时两个共享寄存器的状态：`OVL_PORT_SEL` 在 port mux 那一步已经写过（`OVL_CTRL` 写成本口那个 VP，两笔连同本口
  `CFG_DONE` 经中断同步提交，再等读回）；`OVL_LAYER_SEL` 与层 1 的混合器排进层序那一组写，随那一笔 `CFG_DONE` 提交。因此层序
  那一笔提交超时或读回不符、也就是层序没有提交时，两笔都可能生效、也可能还是旧值，所以两笔的记录一并丢掉（`OvlValid`
  的低两位），池与混合器按硬件值重算，不按计划值算。
- `RKG_DISP.Desk.Cl0Vp` 记"CLUSTER0 现归谁"：启动的划分、搬口成功与整组写回之后按读回值写；关窗口、port mux、层序三步任一
  失败时也重读 `OVL_PORT_SEL` 并按读回值写（`RkgDispCluster0MoveRecordOwner`），归属不能停在旧值——还给第二个口之后，目标 2
  的桌面窗口能不能拿回第二个口靠 `Cl0Vp == RKG_DISP_VP0` 判，读回值已经换主时那个判断必须跟着换。
- 启动的划分（`RkgDispVpSlotsSplitApply`）按"目标 2 不在拓扑"写：port mux 保持固件的 8、3、7、7，`cluster0_sel_port`
  写第二个口，层序排第二个口当前桌面的四格布局。这一笔不改固件画面，理由见
  [视频端口与图层](../../hdmi/vp-layers/design.md)的"混合槽划分"一节。层序排不出来时两笔都不写并写一行 W：目标 2 不在
  拓扑的方向排不出四格层序时 `OrderMissing` 是 0，判据取 `OrderResult`。
- 第二个口绑桌面时的层序计划按同一个布局算（`RkgDispLayerBindCommon`），已经是目标值时一笔不写。

### 窗口编号 0 与"没有窗口"

窗口编号 0 就是 CLUSTER0，所以"这一格/这一层有没有窗口"不能拿 0 当哨兵，一律另给一位有效位；窗口编号照抄寄存器里的
值，按窗口身份打印的地方 0 写 `CLUSTER0`。三处同一个约定：

| 位置 | 值 | 有效位 |
|---|---|---|
| `RKG_DISP.Plane.MpoFlipWin[源][层]`（翻页与关窗写下的"这一层用哪个窗口"） | 窗口编号（可以是 CLUSTER0） | `RKG_DISP.Plane.MpoFlipWinOn[源]` 的位 1、位 2 |
| 翻页表与关窗表的 `CloseWin` / `OvWin`（`RKG_DISP_MPO_FLIP_IN`、`_FLIP`、`_CLOSE_IN`） | 窗口编号（可以是 CLUSTER0） | `CloseOn` 的位 0/1；`OverOn`（关一个窗口）；`OvWin` 由 `OvPresent[]` 与 `Layer`/`Layer2` 给 |
| 复位与蓝屏清单的 `Win` / `Closed`（`RKG_DISP_MPO_RESET_IN`、`_RESET`） | 窗口编号（可以是 CLUSTER0） | `WinOn[口]`、`DeskOn`、`ClosedOn[口]` |

于是 CLUSTER0 当第二个口的第二个叠加窗口时（`cluster0_sel_port` 归 VP1）：按层关窗（`RkgDispMpoCloseWin` →
`RkgDispCalcMpoCloseTable`）关得到它；翻页让出的窗口排得进写清单（`RkgDispCalcMpoFlipTable` 的关窗笔排在各个平面之前）；
复位与蓝屏的清单也放得进它，`RkgDispMpoBsClose` 不再另按归属字段补关一次——CLUSTER0 归 VP0 时它是目标 2 的桌面窗口，
收集候选时按 `OVL_PORT_SEL` 的归属字段跳过（那条路由 `RkgDispDpDeskClose` 收尾）。分派一侧同样按位判：池里有没有这一项
看 `RKG_DISP_MPO_POOL.Planes`（不看窗口编号），没列出而开着的层有没有窗口看 `WasOn`（没有记录时按层序拒，原因写
`layer <L> is open and no window is recorded for it`），不留第二套"没有窗口"。

立体源右视图借的"第一个叠加窗口"按同一套判：CLUSTER0 当第二个口的层 1 时，借来的第一个叠加窗口就是 CLUSTER0（编号 0）。
借到没有看池的平面数（`RKG_DISP_MPO_POOL.Planes >= 2`）与借用记录（`RKG_DISP.Plane.StereoRightOwner`），不看窗口编号；归还、
"桌面窗口回右视图"与复位同步清借用同样只按记录判，`0` 只当窗口编号用（`RkgDispMpoStereoBorrow` 另回窗口号）。

立体这两处（借用与右视图写表）算池时按寄存器现值的两笔（`RkgDispMpoPoolCalcAs` 的 `NoTopology` 为 0），不按"目标 2
不在已提交拓扑"的布局算：右视图要占的是硬件现在这一格。目标 2 在已提交拓扑时 CLUSTER0 归 VP0 作它的桌面，第二个口的
第一层叠加按现值是 ESMART0，借到的也是 ESMART0；按"不在"的布局算会算出 CLUSTER0，右视图的写表与归还就写到目标 2
的桌面窗口上。复位与蓝屏清单只取桌面窗口的混合器，两种两笔的桌面槽与混合器同值，按现值取。

## DSP-MPO-POOL-ENB 叠加窗口的启用与撤回

端口绑上桌面之后，本模块核对池里的叠加窗口能不能交给翻页，并做一次性写；窗口的身份（两个读通道号与总线号）、
内容与 `WIN_EN` 都由每帧翻页的写表写。理由：主线每次平面更新都写 `AXI_BUS_ID`、`AXI_YRGB_R_ID` 与 `AXI_UV_R_ID`
`[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1352-1356]`，窗口的全部状态在同一张表里、同一笔
`CFG_DONE` 生效，不依赖启用时写过的值，也不需要撤回时写回（叠加窗口的写表见[叠加平面的翻页](../plane-flip/design.md)）。
三平面布局里两个叠加窗口各走一遍。

一次性写只有一项，由纯函数 `RkgDispCalcMpoPoolInit` 给出：

| 窗口类别 | 寄存器 | 改哪几位 | 值 |
|---|---|---|---|
| Esmart | `SMART_DLY_NUM`（`0x6F8`） | 本窗口那一字节 | 23，与 Linux 给四个 ESMART 写的值相同；现值已是 23 时不写 |
| Cluster | 无 | — | — |

写入与核对见 `RkgDispMpoPoolEnable`（`driver/dispout_mpo.c`）与[平台事实](platform.md)的启用一节。

- Cluster 叠加窗口不写窗口延迟：`0x6F0`/`0x6F4` 开发板实测每窗一字节已是 4（Linux 给 Cluster 写的值），
  "每窗一字节"的布局没有在板上核对过，写错会动到别的窗口，与打开写表同一决定。
- 启用前的核对按类别：窗口关着、读通道号与同总线其它窗口不重叠是两条共用的判据（第二格的读通道号还要
  与第一格比一遍）；电源域 Esmart 看 `SYS_PD_CTRL` bit7 与 `SYS_STATUS0` bit15，Cluster 看 `SYS_STATUS0`
  bit8～11（父域 CLUSTER0 加本窗口，用打开写表同一套核对）。
- 有一次性写时写本口的 `CFG_DONE` 并等到自清，再读回；值已对时不提交。
- 仅启用关着的窗口：窗口开着时它可能正在被别人取数。开着时本模块不动它，写一行日志。
- 开关 `Mpo` = 2（探查档）也按池启用：启用仅看 `Mpo` 非 0。窗口仍然关着（`WIN_EN` 为 0），翻页仍仅写单平面。
- 读通道号与同总线的桌面窗口相同（重叠）时不启用。桌面正在取数，本驱动不改它的号
  （读通道号规则见[硬件光标的平台事实](../../scanout/cursor/platform.md)）。六张布局核对过这一条都成立：
  第一个口（总线 1）ESMART2 `0x0C`/`0x0D`、CLUSTER3 6/7、CLUSTER2 2/3；第二个口（总线 0）ESMART0 `0x0A`/`0x0B`、
  CLUSTER1 6/7——同总线互不相同，与光标窗口的号（ESMART3 `0x0A`/`0x0B`、ESMART1 `0x0C`/`0x01`）也不同。
- 池报不出两个平面时没有窗口可启用，例如复制模式的第二个口。
- 启用与撤回按窗口编号判，编号 0（CLUSTER0）是合法的窗口：有没有这一格由池报的平面数与启用记录
  （`MpoOverlayOn`）给，不用 0 表示"没有窗口"。CLUSTER0 归第二个口时它是层 1 的叠加窗口，启用那一步只过三条核对
  （Cluster 没有一次性写）。

撤回两个叠加格按层号从大到小撤（层 2 先、层 1 后）：

1. 清窗口的使能位（Esmart 的 `REGION0_CTRL` `WIN_EN`；Cluster 的 `WIN_CTRL0` 与 `CLUSTER_CTRL` 两个 bit0），
   其余位保持现值，提交并等自清，读回使能位。读通道号与总线号不写回：下一次翻页的写表照样写全。
2. 记下"没启用"，并清这一层（层 1、层 2 对应各自的格）的待确认与已扫编号记录，之后重复调用是空操作。

- 调用点在桌面绑定的两头，不在翻页里：第二个口在 `RkgDispLayerBindCommon` 末尾启用、在 `RkgDispLayerUnbind` 开头撤回；
  第一个口仅在 `HwCursor` = 0 时归池，在 `RkgDispCursorStart`、`RkgDispCursorStop` 与整组写回之后的
  `RkgDispCursorAfterRestore` 里启用与撤回（`driver/dispout_vop2.c`、`driver/dispout_cursor.c`）。
- `DeskCluster` bit0 换到 CLUSTER2 桌面后，`HwCursor` = 1 的第一个口没有启用调用点。翻页的写表本身带全部身份
  （Cluster 的 13 笔里就有 `CTRL2` 与 `CLUSTER_CTRL`），窗口仍然能打开；中断确认与关窗按"这一层翻页写过的窗口"
  的记录（`RKG_DISP.Plane.MpoFlipWin`）找窗口，不经过本模块的启用记录（`RkgDispMpoFlipEmit`，`driver/dispout_mpo.c`）。
- 停设备时在 `RkgDispStop` 的关表那一步之前关两个口的叠加窗口。理由：那一步排在两条线程退出之后，而随后的整组写回
  会按快照重写窗口块；`HwCursor` = 0 时光标那一步不走，第一个口没有别的关窗机会。
- 整组写回按快照重写了所有窗口项，叠加窗口因此是关的。写回那一笔确认自清后，`RkgDispCursorAfterRestore`
  把两个启用格都清掉，再按池重新启用；没自清时不重开，等下一次写回（`driver/dispout_cursor.c`）。
- 蓝屏时清本驱动开着的叠加窗口的使能位（Cluster 窗口连 `CLUSTER_CTRL` 的 bit0 一起清）并写本口 `CFG_DONE`。
  蓝屏画面写进正在扫的缓冲，叠在桌面之上的平面会盖住它。这一路不等待、不拿锁、不分配、不写日志
  （`RkgDispMpoBsClose`，`driver/dispout_mpo.c`；`RkgDispPostSystemDisplayEnable`，`driver/dispout_post.c`）。
  CLUSTER0 的窗口编号是 0，进不了那份清单（清单用 0 表示"这一格没有窗口"），所以另按归属字段关一次：归第二个口
  （VP1）且使能位为 1 时清两个使能位并写 VP1 的 `CFG_DONE`；归 VP0 时它是目标 2 的桌面窗口，由目标 2 的收尾路径
  （`RkgDispDpDeskClose`）关。
## 依赖

- 依赖：`OVL_LAYER_SEL`、`OVL_PORT_SEL` 最后写入的值与端口描述表 `RkgDispPortHw`，由调用方读好传进来；`DeskCluster`
  的位掩码原值由显示上下文提供（位定义见[注册表参数的参考](../../../kmd/diagnostics/registry/reference.md)）。
- 依赖：`driver/dispout_calc.c` 的窗口表、槽区间、归属字段与混合器编号四个纯函数。
- 依赖[第一个口接管](../../scanout/port0-takeover/design.md)（`DSP-SCAN-PORT0`）：本口换到 CLUSTER2 之后才写 `DeskWin[0]`，
  池的三平面布局按这条记录选。记录不存在时退回缺省布局，因此接管完成之前也能工作。
- 依赖[硬件光标](../../scanout/cursor/design.md)（`DSP-SCAN-CURS`）：光标窗口（ESMART3、ESMART1）在本口最上面一格，
  层序计划把它留在那里，池的布局不用它。
- 依赖[视频端口与图层](../../hdmi/vp-layers/design.md)（`DSP-HDMI-VP`）：层序的写法 `RkgDispVop2OvlApply`。
- 被依赖：[能力与配置核对](../caps-check/design.md)（`DSP-MPO-CHECK`）、[多平面翻页](../plane-flip/design.md)
  （`DSP-MPO-FLIP`）与[多平面完成上报](../plane-vsync/design.md)（`DSP-MPO-VSYNC`）都读本模块计算出的池。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 按三条判据算，不与状态 A 的两个字面量比较 | 层序与归属随谁最后写过而变；按字面量比会把"换个布局仍可用"与"这个布局不可用"混成一种拒绝 | 直接判 `LayerSel == 0x76543210 && PortSel == 0xa5a47738` | `RkgDispMpoPoolFill` |
| 槽、归属与混合器复用 `driver/dispout_calc.c` 的纯函数 | 那几处已有单测，重写一份会让两处算法各自漂移 | 在本模块里重写槽表与混合器算式 | `RkgDispCalcLayerSlotRange`、`RkgDispCalcLayerOwner`、`RkgDispCalcMixer` |
| 层 0 的桌面在最上，叠加窗口按层号自上而下排在桌面之下，光标在本口最上面一格 | WDK 规定层号 0 在最上、自上而下连续；系统把桌面放在层 0 并在叠加平面处留透明洞，叠加窗口盖在桌面之上会盖住遮挡视频的窗口、页面控件与字幕。光标是系统单独的指针平面，不属于层号 | 叠加窗口放在桌面之上的槽（替换前的规则：开发板实测视频盖住了遮挡它的窗口） | [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_plane3.md:55-57] |
| 层序在第一个口换窗与第二个口绑桌面时写定，不随叠加层开关与每帧翻页改写 | `OVL_LAYER_SEL` 由两个口共用，改写要等别的口上一次的层序生效（自旋至多 50 ms），不适合在 DIRQL 的翻页里做；布局只随桌面窗口变，桌面窗口只在这两处变 | 照 Linux 每次提交都按 zpos 重写层序：Linux 的提交在进程上下文，本驱动的翻页在 DIRQL | [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2132-2312] |
| 缺省布局的叠加窗口用状态 A 里桌面之下的两格（第一个口 CLUSTER3、CLUSTER2；第二个口 CLUSTER1） | 状态 A 下这几格已归本口、已在桌面之下，层序不用改；光标窗口留在最上面一格，光标开关与平面数互不影响 | 改层序把 Esmart 窗口挪到桌面之下 | 槽表见[平台事实](platform.md) |
| 两张换桌面的布局对调桌面与原来那一格的槽 | 换上来的 Cluster 桌面原来在槽 4（第一个口）或槽 1（第二个口），在叠加窗口之下；对调之后其余格不动，原来的 Esmart 桌面降为叠加窗口 | 不改层序，Cluster 桌面留在最底层（叠加窗口无处可放） | `RkgDispCalcMpoLayerOrder` |
| CLUSTER0 的归属按"目标 2 在不在已提交拓扑"定：不在时归第二个口、作它的第二层叠加窗口，在时归 VP0、作目标 2 的桌面 | 用户态按内核的回答决定应用的可显示缓冲建不建 AFBC，而 AFBC 只能进 Cluster：第二个口的叠加窗口之一是 Cluster，用户的 AFBC 主表面才进得了叠加层；只接两个 HDMI 口时目标 2 不在，CLUSTER0 空着不用。厂商内核两个显示时每个 VP 两个 Cluster，与这里同构 | 按 `DpPort` 静态划分（缺省不接 DP 时缺口还在）；第二个口的桌面改回 ESMART0（它的 dwm 主表面也是 AFBC，Esmart 扫不了）；用 CLUSTER1 的两窗口模式（子窗口与主窗口共用一个混合槽，放不到桌面之下） | 本文件"槽位表"一节；[显示目标接入](../../../usbc-dp/output/target/design.md)的槽位一节 |
| 第二个口的池与层序计划按寄存器现算的槽区间判，不写死 0～3 | 目标 2 报出来之后 VP0 占槽 0，第二个口的区间变成 1～3；两种区间下三个窗口的槽与归属都成立，层序不用改，按现值判就不用为开关注备两套窗口表 | 把 0～3 写进布局表，开关不同时走两支 | `RkgDispMpoPoolFill`、`RkgDispCalcMpoLayerOrder` |
| 桌面按"当前桌面窗口"的记录算，不按 `DeskCluster` 位算 | 记录在换窗成功之后才写，失败留在 ESMART2：能力跟事实走，不跟意图走 | 池里按位推桌面，换窗失败后仍报 CLUSTER2 的三平面 | `DeskWin` 的写法见 `driver/dispout_core.c` 的 `RkgDispCreate` |
| 第二层叠加判不过时报两层（Planes = 2）不整口拒绝 | 少一层叠加仅少一个平面，桌面加第一层仍然能用；整口拒绝会让桌面这一层也没了 | 第二层判不过也返回不可用 | `RkgDispMpoPoolFill` |
| 复制源的 MPO 写表只取第一个口，第二个口的池仅保留桌面 | VP1、VP2 在复制时都取数，但现行 MPO 写清单与完成记录只有单端口、每源一份；只写第一个口会让第二个口的透明洞变黑，因此含叠加层的复制请求由核对以 `clone` 拒绝 | 把同一组叠加窗口直接复制到两个口：两个目标的有效区与缩放可以不同，完成记录也会互相覆盖；认为 VP1 不取数：与逐口翻页和绑定代码不符 | `RkgDispMpoPoolFill`；`RkgDispMpoCheck3Body`；[复制模式](../../hdmi/clone-mode/design.md) |
| 叠加窗口不低于桌面（或上一层叠加）时该格不可用 | 上下次序与系统的层号相反时叠加平面盖住桌面上本该在它之上的内容，系统会按显示成功处理 | 仍然报平面 | `RkgDispMpoPoolFill` |
| 池与桌面绑定共用同一张读通道号表（`RkgDispCalcMpoWinIds`） | 绑定写 CLUSTER1 的 `CTRL2` 与池的日志、核对要说同一对号，两处各写一份会漂移 | 绑定自己抄一份 6/7 | `RkgDispCalcMpoWinIds` |
| Cluster 叠加窗口的启用不写窗口延迟 | 开发板实测 `0x6F0`/`0x6F4` 每窗一字节已是 4，布局未逐字节核对，写错动到别的窗口（与打开写表同一决定） | 给 Cluster 也排一笔 `SMART_DLY_NUM` 的读改写 | `RkgDispMpoPoolEnable` |

## 并发与加锁

规划函数是纯函数：入参是寄存器现值，输出是一份表，不访问硬件、不改驱动状态、不分配内存，可在任意 IRQL 调用。
启用与撤回都在 PASSIVE、持显示锁或设备启停的单线程上下文里运行；写组与本口 `CFG_DONE` 经中断同步整笔做
（`RkgDispVop2CommitSync`，`driver/dispout_vop2.c`），与 DIRQL 的翻页串行。
