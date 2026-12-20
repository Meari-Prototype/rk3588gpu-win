# 叠加平面滤波的测试

本文件写主机单测覆盖了什么、开发板怎么判，以及验证记录。

## 主机单测

`test/hosttest_mpo.c` 的 `DSP-MPO-FILT scl filter` 一节（`TestMpoSclFilter`）覆盖：

| 用例 | 期望 |
|---|---|
| 滤波选择 18 格：模式 0、1、2 × 横向、竖向 × 拉伸质量 0、1、2 | 只有"放大、横向、拉伸质量 2"一格回 2（双三次），其余 17 格回 1 |
| 能力位：平面数 0、1（桌面窗口 CLUSTER2、ESMART2、0 各一次）、2、3，YUV 平面数 0 与 1 | 平面数 0 全 0；只有层 0 时 `0x000000D0`；多平面 `0x000000D4`；带拉伸 YUV 时 `0x000000F4`；倍率与平面数不变 |
| Esmart RGB：ESMART1、格式 21、480×270 → 960×540（探针 `-mpo -scaled` 的几何），拉伸质量 2 与 1 | `SCL_CTRL` 掩码 `0x000FFFFF`；质量 2 为 `0x00000059`、质量 1 为 `0x00000055`；其余 11 笔两次逐笔相同 |
| Esmart RGB 单轴与 1:1，拉伸质量 2 | 只横向放大 1280×1080 → 1920×1080 为 `0x49`；只竖向放大 1920×720 → 1920×1080 为 `0x54`；1:1 为 `0x44` |
| Esmart YUV 的 A、B、C 三组（NV12 1:1、NV12 1280×720 → 1920×1080、YUY2 1:1），拉伸质量 1 与 2 | 质量 1：`0x00005544`、`0x00005555`、`0x00004544`；质量 2：`0x00005944`、`0x00005959`、`0x00004944` |
| Cluster：开发板实测的叠加平面（层 1、源 0,0,960,540、拉伸质量 2、CLUSTER3），1:1 与目标放大 2 倍 | `WIN_CTRL1` 掩码 `0x3000F00C`；1:1 值 0、放大值 `0x00005000`；`[3:2]` 为 0 |
| Cluster 读改写：寄存器现值 `0x0000000C`、`0x1000500C` 按新掩码合成 | 两处都合成成 `0x00005000`（系数位与 GT2 被清掉） |
| 核对试算与翻页排表：同一个 ESMART0 平面（NV12 1280×720 → 1920×1080、拉伸质量 2） | 两次入参的拉伸质量相同，`SCL_CTRL` 都是 `0x00005959` |
| 层 0 的 Esmart 桌面：ESMART2、1280×720 → 1920×1080，拉伸质量 2 与 1；复制第二个口的同一缩放 | 层 0 质量 2 时低 8 位 `0x59`、质量 1 时 `0x55`；复制走不带滤波参数的入口，仍是 `0x55`；掩码仍是 `0xFF` |
| 枚举的未定值：拉伸质量 0（1:1）、`0xFFFFFFFF` | 0 且 1:1 时写 `0x44`；`0xFFFFFFFF` 核对拒，字段 `StretchQuality` |

`DSP-MPO-FILT scl flip chain` 一节（`TestMpoSclFlipChain`）按翻页一侧的纯函数链（平面属性搬进纯结构 →
`RkgDispCalcMpoOverlayPath` → `RkgDispCalcMpoAssign` → `RkgDispCalcMpoPlaneWinIn` → `RkgDispCalcMpoYuvCsc` →
`RkgDispCalcMpoFlipTable`）算 ESMART0 `+0x30`（`0x1830`）那一笔。输入取开发板实测：第二个口层序 `0x76543120`、归属
`0xA5A47730`，CLUSTER1 桌面、ESMART0 叠加，屏 1920×1080，目标 480,270,1440,810，ColorSpaceType 8；只提层 1 的稳态
翻页与提层 0、层 1 的开窗翻页各算一次。平面属性搬进纯结构之后与驱动一样经 `RkgDispCalcMpoFlipQuality` 换算拉伸质量，
拉伸质量 0 是开发板实测的翻页值：

| 用例 | 期望 |
|---|---|
| NV12 480×270（行距 512、色度起点 `0x21C00`）放大，拉伸质量 2、1、0 | `0x00005959`、`0x00005555`、`0x00005959`，掩码 `0x000FFFFF` |
| NV12 960×540（行距 1024、色度起点 `0x87000`）1:1，拉伸质量 2、1、0 | `0x00005944`、`0x00005544`、`0x00005944`，掩码 `0x000FFFFF` |

`DSP-MPO-FILT flip stretch quality` 一节（`TestMpoFlipQuality`）覆盖翻页一侧的换算：

| 用例 | 期望 |
|---|---|
| `RkgDispCalcMpoFlipQuality` 输入 0（开发板实测的翻页值）、1、2、3、`0xFFFFFFFF` | 2、1、2、2、2 |
| 桌面层：ESMART2、1280×720 → 1920×1080，翻页给 0，换算后进 `RkgDispCalcMpoLayer0Geom` 与桌面写表 | 复合几何的拉伸质量为 2，`SCL_CTRL` 低 8 位 `0x59` |

期望值由写单时放在临时目录下的 `scl_expect.py` 按 [design.md](design.md) 的规则计算（用 `python -I` 运行）。
能力位的断言另在 `DSP-MPO-CHECK caps`、`DSP-MPO-CHECK ddi count` 与 `DSP-MPO-YUV yuv board` 三节，值随本模块改为 `0xD4`、`0xF4`、`0xD0`；
Esmart 与 YUV 写表的掩码断言在 `DSP-MPO-FLIP win` 与 `DSP-MPO-YUV yuv win`，Cluster 的掩码断言在 `DSP-MPO-AFBC cluster` 与 `DSP-MPO-AFBC flip afbc overlay`。

## 开发板判据

装含本模块的包，缺省开关，两台显示器扩展（第一个口是目标 0，第二个口是目标 1、主屏）。不插拔线缆，全部由内核日志、
`gpudiag` 与第二个口的截图判。

1. 能力：`gpudiag disp` 的 `mpo caps` 一行，两个源的 `OverlayCaps` 分别是 `0x000000D4` 或 `0x000000F4`
   （有 Esmart 叠加窗口的源）。`d3d11probe -mpo -display 1 -seconds 3 -hold 0` 的 `mpo output[n]` 行
   `CheckOverlaySupport` 的 `flags` 只记录，与改动前的基线对照。
2. 第一个口 Cluster 放大：`d3d11probe -mpo -display 2 -scaled -seconds 3 -hold 20`，静止段取 `gpudiag vop2` 与
   `gpudiag vop2 -raw`。判：内核日志有层 1 放在 CLUSTER3 的翻页或核对放行行且 `StretchQuality 2`；`vop2` 的 CLUSTER3
   行是 `scl h=up/bicubic(fixed) v=up/bilinear coe 0`；`-raw` 中 CLUSTER3 的 `WIN_CTRL1` 的 `[3:2]` 为 0。
   第一个口不截图。
3. 第二个口 Esmart 放大：`d3d11probe -mpoyuv -display 1 -scaled -fmt nv12 -cs 8 -seconds 3 -hold 20`，
   静止段取 `gpudiag vop2`、`gpudiag vop2 -raw` 各三次（间隔约 2 秒）与第二个口的截图。判：层 1 在 ESMART0；
   `vop2` 的 ESMART0 行是 `scl y h=up/bicubic v=up/bilinear c h=up/bicubic v=up/bilinear coe 0/0`；
   `-raw` 的 ESMART0 块 `+0x30` 三次都是 `0x00005959`（交换链是窗口一半、窗口 960×540 时）；内核日志有翻页一侧的缩放行
   `layer 1 window ESMART0 StretchQuality <原值>->2 SCL_CTRL 0x00005959`（原值是系统翻页给的值，开发板实测为 0；见
   [design.md](design.md) 的"翻页时的拉伸质量"）；截图里方块居中、约 96×96、边缘没有错位或重影，底色与方块的颜色与
   YUV 平面判据的截图一致。
4. 同一命令去掉 `-scaled`（1:1）：ESMART0 块 `+0x30` 三次都是 `0x00005944`，缩放行是
   `StretchQuality <原值>->2 SCL_CTRL 0x00005944`；截图与改动前一致。三次读数相同，说明寄存器没有在两种滤波之间交替。
5. 两段内核日志没有 `E` 级别的行、没有新的拒绝行。

排障：`-raw` 的 `+0x30` 与缩放行的 `SCL_CTRL` 不同，说明翻页之后另有写入覆盖了这个寄存器，按 design.md"翻页时的拉伸质量"
列的其余写入路径逐个查；缩放行箭头后的值是 1，说明系统这次翻页明确要了双线性，驱动照它写（`0x00005555`、`0x00005544`）。

两条命令的用法：

- `-scaled`：探针的窗口按 `-size` 开在显示器正中（缺省 960×540），交换链取窗口的一半、向下取整为偶数，由 dwm
  把画面放大到整个窗口。方块在交换链里仍是 48×48，屏上约 96×96，因此截图里量到的边长是交换链的两倍。
  `mpoyuv window` 行在加 `-scaled` 时行尾有 `scaled=1`，前面的交换链尺寸是窗口的一半。
- `gpudiag vop2`：在 `-hold` 的静止段运行，窗口开着的那一行才有 `scl` 字段；先看不带 `-raw` 的输出判模式与滤波，
  再用 `gpudiag vop2 -raw` 取同一个窗口块的原值（ESMART0 的 `+0x30` 是 `SCL_CTRL`，CLUSTER3 的 `+0x04` 是
  `WIN_CTRL1`）。`-raw` 只多输出寄存器原值行，窗口行与不带 `-raw` 时相同。

`gpudiag vop2` 的 `scl` 字段的格式与取值见[诊断工具 › reference.md](../../../testing/helpers/diag-tools/reference.md)的
`vop2` 一节；探针的画面与用法见[开发板图形探针](../../../testing/board/graphics-probes/README.md)的 `-mpoyuv` 一节。

## 验证记录

| 时间 | 包 | 设置 | 结论 |
|---|---|---|---|
| 2026-11-27 | 30.0.1127.640 | 缺省开关，扩展；目标 0 `PX27U Wave`，目标 1 `Linkr 1080P60` | 第 1 条：两个源 `OverlayCaps 0x000000f4`，`MaxStretchFactor 8.000`。第 2 条：核对行 `window CLUSTER3 ... StretchQuality 2`；`vop2` 的 CLUSTER3 行 `scl h=up/bicubic(fixed) v=up/bilinear coe 0`；`WIN_CTRL1` 原值没有单独核对。第 3 条：ESMART0 `+0x30` 三次 `0x00005959`；缩放行 `layer 1 window ESMART0 StretchQuality 0->2 SCL_CTRL 0x00005959`；前两次 `vop2` 读数为 `scl y h=up/bicubic v=up/bilinear c h=up/bicubic v=up/bilinear coe 0/0`，第三次读数时窗口已关（`win ESMART0 off`），没有 `scl` 字段；截图方块居中。第 4 条：三次 `0x00005944`，缩放行 `SCL_CTRL 0x00005944`；1:1 的截图没有与改动前对照。第 5 条：三段内核日志 `E` 行 0、拒绝行 0。第 1～3、5 条通过 |
