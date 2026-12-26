# 能力与配置核对的测试

本文件列能力与核对的单元测试、覆盖哪些取值，以及开发板判据。

## 主机单测

在仓库根目录运行：

```pwsh
pwsh -NoProfile -File test\run-disp.ps1
```

结果须为 `RESULT: PASS`、`SELFTEST-DISP: PASS`，`hosttest_disp`、`edid_test` 与 `hosttest_mpo` 都是 0 FAIL。
脚本第 4 段编译并运行 `hosttest_mpo`，源文件是骨架 `test/hosttest_mpo.c`、`test/disp/` 下按名序收的 5 份 `mpo_*.c`（共用头 `test/disp/hosttest_mpo.h`）、`driver/dispout_mpo_calc.c` 与共用的
`driver/dispout_calc.c`（`/W4 /WX`，0 警告才算过）。

本模块的用例是同一支可执行文件里的十组：`DSP-MPO-CHECK caps`、`DSP-MPO-CHECK check`、`DSP-MPO-CHECK ports`、`DSP-MPO-CHECK ddi count`、`DSP-MPO-CHECK layers`、
`DSP-MPO-CHECK defaults`、`DSP-MPO-CHECK path map`、`DSP-MPO-YUV assign`、`DSP-MPO-YUV yuv check` 与 `DSP-MPO-CHECK layer window`，另有 `DSP-MPO-POOL pool` 属于图层池
（`TestMpoCaps`、`TestMpoCheck`、`TestMpoSourcePort`、`TestMpoDdiCount`、`TestMpoLayers`、`TestMpoDefaults`、
`TestMpoPathMap`、`TestMpoAssign`、`TestMpoYuvCheck`、`TestMpoLayerWindow`、`TestMpoPool`；caps、defaults、pool 在 `test/disp/mpo_pool.c`，check、ports、assign、layer window 在 `test/disp/mpo_check.c`，ddi count、layers 在 `test/disp/mpo_flip.c`，path map、yuv check 在 `test/disp/mpo_win.c`）。

### 输入

| 输入 | 来源 |
|---|---|
| 板上那一次第 3 版的单平面翻页：源 1、平面数 1、层号 0、开着、上下文 1、段 2 地址 `0xdf409000` | 开发板实测；平面参数的写法见[多平面翻页](../plane-flip/README.md) |
| 同一次的模式 1920×1080、格式 21、旋转 1 | 开发板实测 |
| 两个口的池：状态 A 的 `0x76543210` / `0xa5a47738` | 开发板实测 |
| 三种桌面窗口组合的池：都 Esmart（状态 A）、仅第二个口 Cluster（`DeskCluster` bit1）、两个都 Cluster（bit1 加第一个口的记录在 CLUSTER2） | 状态 A 同上；槽与归属见[图层池的平台事实](../layer-pool/platform.md) |
| 一次跨源的核对调用：平面 0 源 0（端口 1，桌面 CLUSTER1）、平面 1 源 1（端口 0，桌面 CLUSTER2），两个都是层 0、1920×1080、ARGB8888、1:1、无旋转与翻转 | 开发板实测；同一次运行的能力日志写 `port 0 pool … desktop CLUSTER2`、`port 1 pool … desktop CLUSTER1` |
| 同一次调用按两屏扩展的原值：两个源的桌面平面都是白点 0、格式 21、旋转 1、拉伸质量 2、颜色空间 0、混合 `0x1`、翻转 `0x0`；单屏时桌面是第一个口的 CLUSTER2，两屏扩展时源 0 的桌面是第二个口的 CLUSTER1 | 开发板实测（拒绝行与核对放行行） |
| Cluster 的缩放上限 4 倍与翻转位不可用 | 开发板实测；[参考: docs/external/vop2-hdmi/README.md 的缩放与翻转行] |
| 10 位主表面：格式 31、AFBC、1920×1080，两个 Cluster 桌面 | 开发板实测的翻页与核对原值把格式换成 31；AFBC 布局与行距见[Cluster 窗口与 AFBC](../cluster-afbc/design.md) |
| 10 位线性与格式 35 | 格式 31 的线性布局、格式 35 的线性标准分配；依据见[10 位主表面扫描](../../hdr/argb10-scanout/design.md) |
| 每个枚举的未定与未指定取值：旋转 0、混合 2、拉伸质量 0、颜色空间 4 与 `0xFFFFFFFF` | [SDK: d3dkmddi.h:314-325、:368-372；shared/d3dukmdt.h:938-966、:1276-1282] |
| 开发板实测的叠加平面换成 NV12：层 1、`src/dst 0,0,1920,1080`、拉伸质量 2、颜色空间 0、白点 0、混合 0、翻转 0；行距 2048、色度起点 `0x220000` | 开发板实测（叠加探针的拒绝行与放行行）；解码表面的形状见[YUV 平面](../yuv-planes/README.md) |

### `DSP-MPO-CHECK caps`

覆盖的用例（`TestMpoCaps`）：

1. 拉伸倍率的位型等于 `0x41000000`，逐位核对符号 0、指数 `0x82`（2^3）、尾数 0。
2. 缩小倍率的位型等于 `0x3F800000`，逐位核对符号 0、指数 `0x7F`（2^0）、尾数 0。
3. 两个平面：`MaxPlanes` 与 `MaxRgbPlanes` 都是 2、`MaxYuvPlanes` 是 0；能力位 `0x00D4`；
   两个倍率的位型原样带出。
3a. 两个平面、池里有一个 Esmart 叠加窗口：`MaxYuvPlanes` 是 1，能力位 `0x00F4`（加拉伸 YUV），两个倍率不变。
3b. 三个平面：YUV 平面数 0 时 `0x00D4`、1 时 `0x00F4`；两个 Esmart 叠加窗口时 `MaxYuvPlanes` 是 2；
   两个平面配两个 Esmart 叠加窗口时截到 1（不超过平面数减 1）。
4. 一个平面（开关 `Mpo` 为 0）：平面数与 RGB 平面数都是 1、YUV 平面数是 0，能力位 `0x00D0`（拉伸 RGB 与双线性），放大倍率 1.0。
5. 三个平面（三平面布局）：`MaxPlanes` 与 `MaxRgbPlanes` 都是 3，能力位与倍率照报。
6. 0 个平面（池不可用）：六项全是 0。
7. 超过每口上限：函数返回 0，六项全是 0。
8. 输出为空：函数返回 0。

### `DSP-MPO-CHECK ports`

覆盖源到端口与 `Mpo` 档位的用例（`TestMpoSourcePort`）：

1. 两台扩展：源 0 对端口 1、源 1 对端口 0，输入取 `Tgt[].Feed` 的相反配对。
2. 复制：两个目标都由同一个源提供，取第一个口。
3. `Tgt[].Feed` 全是 `0xFF` 时用 `Src[].TargetMask` 的第一个目标代替；这一路返回 `FromFeed` 为 0，
   能力行据此写 `unknown`（上面两台扩展与复制两路返回 1，求不到端口时也返回 0）。
4. 求不到端口：返回 `RKG_DISP_MPO_PORT_NONE` 与原因 `no target feeds this source`；源号越界也有独立原因。
5. `Mpo` 0/1/2 归一：其它非 0 值按 1。
6. 平面数上限：0 每源 1 个；1 按池（池不可用时 0）；2 能力按池、核对 1 个并置探测拒绝位，原因原文是 `probe mode`。

### `DSP-MPO-CHECK check`

覆盖的用例（`TestMpoCheck`）：

1. 板上那一次单平面请求放行：`Planes` 是 1，层 0 对到桌面窗口 ESMART2，格式 21、旋转 1。
2. 两个平面、8 倍放大：放行，两个平面。
3. 8.01 倍：拒，平面 1，字段 `scale factor (1/1000)`，取值 8010。
4. 奇宽降采样（源宽 401）：拒，平面 1，字段 `SrcRect.width (odd in a downscale)`，取值 401。
5. 偶宽四倍降采样：拒，字段 `scale factor (1/1000)`，取值 250（缩小上限是 1.0）。
6. 目标矩形越过模式右、下边：核对用写表试算，写表裁剪。8 倍放大的平面越过右边 1 列：裁剪后 960 列对源 99 列，
   拒，字段 `scale factor (1/1000)`、取值 9696；越过下边 1 行：取值 10909；1:1 的平面越过右下角：放行。
7. 目标矩形一部分在屏外（左 −100、上 −50）：8 倍放大裁剪后 700 列对源 87 列，拒，取值 8045；4 倍放大同样裁剪：
   放行；整块在左边界外：拒，字段 `DstRect.right`。
7a. 核对与写表同一结论（每组同时调核对与写表）：线性分配 1920×1088 取 1920×1080 两者都放行；CLUSTER3 叠加
    目标左边 −10 两者都拒；线性 CLUSTER3 源矩形从 (64, 32) 起两者都放行、地址按源起点后移；Esmart 叠加裁到
    2 列两者都拒；层 0 带垂直翻转拒（字段 `Flags`）；层 0 目标从 (100, 0) 起拒（字段 `DstRect.right`）。
8. 旋转 90°：拒，字段 `Rotation`，取值 2。
9. 仅垂直翻转：放行；水平翻转：拒，字段 `Flags`，取值 2。
10. YCbCr 颜色空间（9）：拒，字段 `ColorSpaceType`，取值 9。
11. `SDRWhiteLevel`：0（开发板的普通 SDR 桌面平面）与 1000 放行；1001、200 拒，取值原样。
    另按板上那一行拒绝复现一遍：源 0、层 0、CLUSTER1 桌面、单平面，白点 0 放行。
    再按两屏扩展与单屏的两组原值各一遍：单屏的 CLUSTER2 桌面与两屏扩展的 CLUSTER1 桌面，白点 0 放行，
    同一组改成 1001 与 200 照旧拒。那两行拒绝是驱动包版本的问题，不是取值的问题（见 `troubleshooting.md`）。
12. 合成后参数带垂直翻转（翻转位 1，其余恒等）：拒，平面 0，字段 `pPostComposition`，取值 1。
    折算的其余用例在 `DSP-MPO-PSCL post composition fold`（[合成后缩放的测试](../post-composition/testing.md)）。
13. 四个枚举的未定与未指定取值各一遍：旋转 0、混合 2、拉伸质量 0、颜色空间 4 与 `0xFFFFFFFF`，全部拒。
    其中拉伸质量 0 是 100×100→800×800 的缩放请求，不缩放的 0 见第 14 条。
14. 拉伸质量按是否缩放判：平面 0（源 0，CLUSTER1 桌面）不缩放（源与目标都是 1920×1080）、取值 2 放行；
    同样不缩放、取值 0 放行；层 0 缩放（分配 960×540 到 1920×1080）拒，字段 `allocation width`、取值 960，原因是
    层 0 的规则；叠加层 ESMART0 源 960×540 放大到 1920×1080、取值 2 拒，字段 `StretchQuality`，取值 2，
    拒绝行在取值后补 `src 960x540 dst 1920x1080`；同样缩放、取值 1 放行。能力位连双线性一起报高于双线性的滤波；
    格式 `X8R8G8B8`（22）放行，格式 23 拒。
15. 平面数 3 而池仅 2 个平面：拒，字段 `pool plane count`，取值 2；平面数 4（超过每口上限 3）：拒，字段
    `PlaneCount`，取值 4；层号 2 而池仅 2 个平面：拒，字段 `LayerIndex`。
16. 层 1 写成桌面窗口：拒，字段 `window for the layer`，取值是窗口编号 2（ESMART0）。
17. 池仅报一个平面（第一个口 + 硬件光标）时两个平面：拒，字段 `pool plane count`，取值 1。
18. 源号越过 0～1：拒，字段 `VidPnSourceId`。
19. 关着的平面跳过；两个都关着时返回"关平面"。
20. 池没算过（开关关着）：单平面放行，两个平面拒。
21. 空入参与空输出：拒，字段 `plane table`。
22. 字段名的英文原文：`Format`、`scale factor (1/1000)`、`SDRWhiteLevel`，不认识的值返回 `unknown`。
23. 三种桌面窗口组合各过一遍：都 Esmart（上面各条两平面的用例）；仅第二个口 Cluster
    （CLUSTER1 桌面加 ESMART0、ESMART1，三平面整面请求放行，层 2 拿层 1 的窗口拒）；两个都 Cluster
    （CLUSTER2 桌面加 CLUSTER3、ESMART2，三平面整面请求放行）。
24. Cluster 平面 4.01 倍：拒，取值 4010；同样的请求落在 Esmart 叠加窗口放行；Cluster 平面两个轴都整 4 倍：放行。
25. Cluster 平面带垂直翻转：拒，字段 `Flags`，取值 1（Esmart 仅拒水平与保留位）。
26. 跨源分组（`RkgDispCalcMpoCheck3Groups`）：
    1. 板上这次的输入两个源各一个平面（源 0 对 CLUSTER1 桌面、源 1 对 CLUSTER2 桌面）：放行，两个平面。
    2. 把源 1 的那个平面（层 0）的源与目标改成 100 → 800：拒，**整次调用的**平面 1、源 1、
       字段 `SrcRect.right`、取值 100（层 0 不缩放）。
    3. 源 1 的平面格式 23：拒，平面 1、源 1、字段 `Format`、取值 23。
    4. 三个平面按源排成 0、1、0（组 0 的平面在整次调用里是第 0 与第 2 个）：放行三个平面；把其中一个改为格式 23，
       拒的是整次调用的平面 2、源 0（组内序号 1 经 `Global` 换成 2）。
    5. 单源单组（同一份两平面请求）：结论与直接调 `RkgDispCalcMpoCheck3` 相同（8.01 倍仍是平面 1、8010）。
    6. 两个组全关着：返回 OK 且 `Planes` 为 0，不写窗口。
    7. 没有组、组表为空、入参为空、输出为空：都返回拒，字段 `plane table`。
    8. 两屏那次的取值（两个源的桌面平面都是白点 0、格式 21、旋转 1、拉伸质量 2、颜色空间 0、
       混合 `0x1`、翻转 `0x0`）：放行两个平面。把源 0 的白点改成 1001：拒，失败源 0、整次调用的平面 0，
       字段 `SDRWhiteLevel`；归属是源 1（`RkgDispCalcMpoOtherSources` 返回 `0x2`），日志据此给源 1 写一行。

### `DSP-MPO-CHECK path map`

共 59 条断言，覆盖路径换算、复制与目标 2 核对及最终写表（`TestMpoPathMap`）：

1. 开发板实测的全屏输入：源 1920×1080、`src/dst 0,0,1920,1080`、目标 3840×2160，期望
   `dst 0,0,3840,2160`、因子 `0x7FF7/0x7FF0`。
2. 开发板实测的浏览器窗口输入：`src 0,0,1535,1004 dst 93,0,1628,1004`，期望
   `dst 186,0,3256,2008`、因子 `0x7FF5/0x7FEF`。两组都再过 `RkgDispCalcMpoCheck3` 与 AFBC Cluster 写表，
   逐字核对 `DSP_ST`、`DSP_INFO`、`SCL_FACTOR`。
3. 源与目标相同、`ClipRect` 全 0：输出矩形与输入逐项相同，两轴模式为 `NONE`、因子为 0。
4. 附加裁剪：源模式里裁到 `480,270,1440,810` 后经 2 倍路径映射为 `960,540,2880,1620`；垂直翻转的非对称行裁剪
   从源下边反向换算；求交为空返回 `clip`。
5. 1 像素源放大到 2 像素：两个因子均为 0，不发生无符号下溢；最小尺寸仍由原写表拒绝。
6. 平面自身 5 倍、路径 2 倍，合计 10 倍：返回 `scale`，取值 10000。
7. 复制：`TargetMask` 为 `0x3`、`0x5`、`0x6`、`0x7` 且含叠加层或多于 1 个平面时 `RkgDispCalcMpoCloneReject` 返回拒绝，
   `RkgDispCalcMpoCloneTargetsName` 分别返回 `targets 0 and 1`、`targets 0 and 2`、`targets 1 and 2`、`targets 0, 1 and 2`；
   仅桌面单平面，以及 `0x0`、`0x1`、`0x2`、`0x4` 与高位越界单目标位图不因复制拒绝；`0xB`、`0xD`、`0xE`、`0xFFFFFFFF`
   按低三位有效目标判复制拒绝。
8. 源单独接目标 2（掩码 `0x4`，覆盖源 0、1、2）：`RkgDispCalcMpoSourcePort` 对单屏或扩展下 `TargetMask = 0x4` 的源 0、1
   返回 `NOPORT`（不误分配 HDMI 口叠加池）；`RkgDispCalcMpoDpOnlySource` 与 `RkgDispCalcMpoDpTargetReject` 对源 0、1、2
   接 `0x4` 的单平面层 0 放行，2～3 个平面返回 `REJ_COUNT`、层 1/2 单平面返回 `REJ_LAYER`；`RkgDispCalcMpoDpPrimaryCheck`
   按开发板实测 1920×1080 桌面原值（线性 8 位、AFBC 8 位与 10 位）放行，10 位线性、层 0 子矩形裁剪与缩放、附加子矩形裁剪，
   以及 SDK 未定枚举值（旋转 0、翻转 1、混合 2、颜色空间 12 与 `0xFFFFFFFF`、拉伸质量 3）和越界源号/空指针逐项拒绝。

### `DSP-MPO-YUV assign`

覆盖的用例（`TestMpoAssign`），池取状态 A 的三张布局：

1. 第一个口 CLUSTER2 桌面（上窗口 CLUSTER3、下窗口 ESMART2）：单层 1 线性 RGB → CLUSTER3、单层 1 NV12 →
   ESMART2、单层 1 AFBC → CLUSTER3；单层 2 NV12 → ESMART2、单层 2 AFBC → CLUSTER3、单层 2 线性 RGB → ESMART2。
2. 两层：线性 RGB 加线性 RGB → CLUSTER3、ESMART2，分到的池项带对槽与混合器；层 1 NV12 加层 2 RGB → 拒，
   `a yuv plane needs an esmart window`，取值 CLUSTER3；层 1 RGB 加层 2 NV12 → CLUSTER3、ESMART2；
   层 1 AFBC 加层 2 NV12 → CLUSTER3、ESMART2；层 1 NV12 加层 2 AFBC → 拒。
3. 带原来所在的窗口（翻页才有）：层 1 没列出而开着、在 ESMART2，这次列出层 2 → 拒，
   `layer 1 is not in this call and sits on ESMART2; the layer order needs it on CLUSTER3`；层 1 原来在 ESMART2、
   这次列出而关着，同时列出层 2 → 层 2 分到 ESMART2，没有要关的窗口；层 1 原来在 CLUSTER3、这次列出 NV12 →
   ESMART2、要关 CLUSTER3；层 1 原来在 ESMART2、这次列出 RGB → CLUSTER3、要关 ESMART2；层 1 AFBC 在 CLUSTER3、
   这次没列出，列出层 2 NV12 → 层 2 取 ESMART2，没有要关的窗口。
4. 第二个口 CLUSTER1 桌面（只有 ESMART0）：单层 1 NV12 → ESMART0、单层 1 AFBC → 拒（取值 ESMART0）、
   单层 1 线性 RGB → ESMART0。
5. 缺省的两种 ESMART 桌面布局（叠加窗口全在 Cluster 上）：单层 1 NV12 拒；单层 1 RGB → CLUSTER3；
   第一个口单层 2 RGB → CLUSTER2；两层 RGB → CLUSTER3、CLUSTER2（与按层号固定取相同）；第二个口单层 1 RGB → CLUSTER1。
6. 池里没有叠加窗口：拒，取值 0；入参或输出为空：回参数无效。
7. 平面的窗口类别：NV12、YUY2 → Esmart；AFBC → Cluster；线性 RGB → 任意。

### `DSP-MPO-YUV yuv check`

覆盖的用例（`TestMpoYuvCheck`），池是第一个口 CLUSTER2 桌面：

1. 开发板那一组换成 NV12、颜色空间 0：拒，字段 `ColorSpaceType`，取值 0，原因
   `a yuv plane needs a ycbcr color space`；字段名的英文原文是 `ColorSpaceType`。
2. 颜色空间 8（限幅 BT.709）1:1：放行两个平面，层 1 分到 ESMART2（下窗口是 Esmart）。
3. 同一平面加垂直翻转（`Flags` 1）：放行。
4. 层 0 给 NV12：拒，字段 `Format`，取值是 NV12 的原值。
5. P010：拒，字段 `Format`，原因 `p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only`。
6. 分配不在光圈段（段集合 1）：拒，字段 `allocation segment`（英文原文），取值 1，原因
   `a yuv plane must be in a scanout segment`。
7. 色度起点为 0：写表按参数拒，核对字段 `allocation chroma offset`，取值 0。
8. 本源的输出色彩空间是 1（既不是 SDR 也不是 HDR10）：拒，字段 `output color space`、取值 1，
   原因 `output color space takes no yuv plane`。
9. 线路是 YCbCr444：线路 CSC BT709L 时颜色空间 8 直通放行；线路 CSC BT2020 时拒，原因
   `the plane matrix differs from the ycbcr wire matrix`。
10. 拉伸质量：1:1 时 0 放行；放大 2 倍时 0 拒（字段 `StretchQuality`，取值 0）。
11. 旋转 0、颜色空间 4 与 `0xFFFFFFFF`：各拒（`Rotation` 取值 0；`ColorSpaceType` 取值原样）。
12. 源矩形左边 1（奇数）：放行，按同一组入参调写表，源 x 是 2、源宽 1918（厂商内核的取整）。
13. 200×120 放大到 1602×960（8.01 倍）：拒，字段 `scale factor (1/1000)`，取值 8010。
14. 开关 0（没有池）两个平面：拒，字段 `pool plane count`，取值 1。

### 10 位与 AFBC 平面

同一组 `DSP-MPO-CHECK check` 里的用例：

1. 单平面、层 0、CLUSTER2 桌面、格式 31、AFBC、源矩形整幅 1920×1080：放行。
2. 同一个平面改成线性布局：拒，字段 `Format`、取值 31，原因 `10-bit linear cannot be scanned`。
3. 格式 35：拒，字段 `Format`、取值 35，同一个原因。
4. 31 加 AFBC、桌面 ESMART2：拒，字段 `Format`、取值 31，原因 `10-bit afbc needs a cluster window`。
5. 8 位 AFBC、桌面 ESMART2：拒，字段 `window for the layer`、取值 `ESMART2`，原因
   `an afbc plane needs a cluster window`。
6. AFBC 裁剪：层 0（CLUSTER2 桌面）取 1280×720 拒，字段 `SrcRect.right`、取值 1280，原因是层 0 的规则；同一裁剪在
   叠加层 CLUSTER3 上放行；叠加层 (64,32)-(1344,752) 1:1 放行；源左 60、源上 30、裁剪宽 1272、裁剪高 716、越过
   分配右边 1936 与下边 1096 各拒一次，原因串是超块规则的原文。
7. 布局值 2：拒，字段 `allocation layout`、取值 2。
8. 叠加平面（层 1、CLUSTER3）格式 31 加 AFBC、源矩形整幅 1920×1080：放行；只取分配里 100×100 的一块：
   拒，字段 `allocation width`、取值 1920。
9. 两屏扩展的原值（源 0 对 CLUSTER1、源 1 对 CLUSTER2）把两个桌面平面换成格式 31 加 AFBC：放行；
   源 1 改成线性 31：失败源 1、整次调用的平面 1、字段 `Format` 取值 31，原因
   `10-bit linear cannot be scanned`。
10. 输出色彩空间 0：颜色空间 12、14 与 `0xFFFFFFFF` 各拒一次；输出色彩空间 12：平面 12 放行，平面 0、14 与
    `0xFFFFFFFF` 各拒一次（字段 `ColorSpaceType`，原因 `the plane color space must equal the output color space`）。
    分组核对另核两个源各为输出 12、平面 12 时放行，源 1 的平面改回 0 时失败源 1、整次调用的平面 1。

每条拒绝都同时断言结果、平面序号、字段与取值，日志按这三项写得出原因；带原因串的拒绝另断言
`RKG_DISP_MPO_CHECK3.Why` 的英文原文。

### `DSP-MPO-CHECK layer window`

日志里一个平面写的窗口（`RkgDispCalcMpoLayerWindow`，`TestMpoLayerWindow`）。放行行与拒绝的取证行都按它写，
与核对、翻页写硬件用的是同一份分派结果。池取开发板实测的两张：第一个口 CLUSTER2 桌面（叠加窗口 CLUSTER3、
ESMART2）、第二个口 CLUSTER1 桌面（只有一个叠加窗口 ESMART0，池 2 个平面）；平面取那一次被拒的平面（第二个口、
层 1、格式 21、布局 1、分配 1920×1080、源与目标 0,0,1920,1080）。

1. 布局常量：`RKG_DISP_MPO_LAYOUT_LINEAR` 与 `RKG_DISP_LAYOUT_LINEAR` 相等（0）、`_AFBC` 与 `RKG_DISP_LAYOUT_AFBC`
   相等（1）；内核侧的编译期断言在主机上同样核一遍。
2. 第二个口的池：2 个平面、桌面 CLUSTER1、第一层叠加 ESMART0。
3. 层 0 + 线性层 1：分派放行，层 1 分到 ESMART0；层 0 的窗口写 CLUSTER1，层 1 写分派到的 ESMART0。
4. 层 2（池只有两个平面）与层 3（越过两个叠加层）：没有窗口，写 `none`；真正判过的窗口由拒绝行给出。
5. 层 1 换成 AFBC：分派拒绝（取值 ESMART0），没有窗口可分，取证行写 `none`。
6. 第一个口的两个叠加窗口：层 1 → CLUSTER3；单独列出层 2 → ESMART2。
7. 没有分派结果（池没算过、开关 0 或分派失败）：层 0 仍写桌面窗口，叠加层写 `none`。

### `DSP-MPO-CHECK ddi count`

两个 DDI 的计数归属与日志限频，纯函数是 `RkgDispCalcMpoLogDue`、`RkgDispCalcMpoSourceBit`、`RkgDispCalcMpoTally`、
`RkgDispCalcMpoCapsDiffer` 与 `RkgDispCalcMpoFactorMilli`（`TestMpoDdiCount`）。
板上的输入：跨源调用（平面 0 源 0、平面 1 源 1），源 0 单平面因拉伸质量 2 被拒，源 1 单平面，
两源的能力 3 个平面、RGB 3、能力位 `0x54`。

1. 限频：第 1～1024 次不变时共写 12 次（前 8 次与 256、512、768、1024）；8 写、9 不写、255 不写、256 写、257 不写；
   变了时第 9 次与第 1000 次也写；第 0 次（没计上数）变不变都不写。
2. 源号的计数位：0 → `0x1`、1 → `0x2`；2 与 SDK 的未定值 `D3DDDI_ID_UNINITIALIZED`（`0xFFFFFFFF`）没有位
   [SDK: shared/d3dukmdt.h:1111]。
3. 板上的跨源调用放行：两个源各记一次调用、一次放行；同一调用整次拒绝：两个源各记一次拒绝。
4. 源 0 单平面被拒：仅源 0 记一次调用、一次拒绝；源 1 单平面放行：仅源 1 记。
5. 没有合法源：平面数 0 记"关平面"；一个平面的源号是未定值、两个空平面：记"没有合法源"；两个源以外的掩码位不算。
6. 不变式：掩码 0～3 × 平面数 0～2 × 两种结论，每源调用数等于放行数加拒绝数，且等于掩码的那一位；
   没有源时"关平面"与"没有合法源"恰好记一个。
7. 能力的变化：板上的能力与自身相同；六个字段任改一个都算变了；3 个平面对池不可用时的全 0 算变了；任一侧为空算变了。
8. 倍率位型换千分之一：`0x41000000` → 8000、`0x3F800000` → 1000、`0x40800000` → 4000、`0x3E000000` → 125；
   0.1 与 1.1 向下取整成 100 与 1100；0 → 0；−1.0、正无穷、NaN、非规格化数 → `0xFFFFFFFF`；最大的 float 饱和成 `0xFFFFFFFE`。
9. 整次拒绝的归属：`RkgDispCalcMpoOtherSources` 在掩码 3、失败源 0 时返回 `0x2`，失败源 1 时返回 `0x1`；仅有源 0
   参与时返回 0；掩码里两个源以外的位不算；失败源号越界（没有自己的计数格）时返回整份掩码。
   板上两屏那次（源 0 的组因白点 0 被拒、源 1 的组本身合格）就是掩码 3、失败源 0 这一种。

### `DSP-MPO-CHECK layers`

核对与第 3 版翻页共用的层号归位 `RkgDispCalcMpoLayerSet`，与多平面翻页的拒绝行限频同在 `DSP-MPO-CHECK`
（`TestMpoLayers`）。输入是板上核对放行的两个平面（层 0 的 CLUSTER2 桌面加层 1 的 CLUSTER3 叠加，
960×540 放在 480,270）。

1. 板上那组两个平面放行；倒过来排（叠加在前）同样放行：归位看层号不看次序。
2. 同一个层号出现两次：核对拒，平面 1，字段 `LayerIndex (used by two planes)`，取值是那个层号；
   归位函数同样返回这个字段与取值。
3. 仅提层 1（桌面没提）：放行，层 0 不写。
4. 层 1 提了而关着：放行，`Listed` 有它、`On` 没有，翻页据此关它的窗口。
5. 两个平面都关着：返回"关平面"。
6. 本口仅放行一个平面时层 1 开着：拒，字段 `LayerIndex`，取值 1；放行数 0 按 1 算。
7. 字段名的英文原文：`LayerIndex (used by two planes)`。

### `DSP-MPO-CHECK defaults`

缺省档、适配器能力与合成后参数（`TestMpoDefaults`）。输入是开发板实测：接口 3.2 包开机时 `Mpo` 0、第一个口的池
1 个平面（光标占 ESMART3）、第二个口的池 2 个平面、`HwCursor` 1；`DeskCluster` 3、`Mpo` 1 时两个口各 3 个平面、能力报 3。
层序与归属取状态 A。

1. `DeskCluster` 没写时的取值：`Mpo` 1 与未定义的非 0 值（按 1 处理）取 3，`Mpo` 0 与 2 取 0。
2. 适配器能力两项：接口 3.2、`Mpo` 0、池 1 与 2 时报 1 个平面（仅桌面）；接口 3.0 同样输入不报；`Mpo` 1 时按两个口池的
   较大值报，超过 3 夹到 3；接口 3.0、两个池都只有 1 个平面时不报，接口 3.2 同样输入报 1 个平面；出参为空回 0。
3. 缺省配置（`Mpo` 1、`DeskCluster` 3、`HwCursor` 1）下两个口的池：第二个口 CLUSTER1 桌面加 ESMART0、ESMART1，
   第一个口 CLUSTER2 桌面加 CLUSTER3、ESMART2，光标仍占 ESMART3；接口 3.0 下能力报 3。`Mpo` 0 时第一个口只有 ESMART2 桌面。
4. 第一个口换窗的前置：`Mpo` 1 的缺省值换到 CLUSTER2，`Mpo` 0 的缺省值不换。
5. 合成后参数：整幅、源等于目标、旋转 1 或 0 时恒等；本源未提交模式时不比尺寸；旋转 90°、垂直翻转、1280×720 缩放到
   1920×1080、只占模式的一块、不从 (0,0) 起、全 0 的一项与空入参都判不恒等。

### 探查档的自退出（`hosttest_disp` 的 `DSP-MPO-VSYNC mpo flip done`）

判定是纯函数 `RkgDispCalcMpoProbeExit`，与完成上报的用例同在 `hosttest_disp` 的 `DSP-MPO-VSYNC` 一组
（`driver/dispout_calc.c`）。输入取探查档第一次开机：31.1 s 第一次呈现、33.4 s 第一次超时恢复；转储那次开机共
10 次超时恢复。

1. 开关 2、未有超时恢复：不退。
2. 开关 2、一次超时恢复：退；10 次也退；计数回绕成 `0xFFFFFFFF` 也退。
3. 本次加载已经退过：不再写。
4. 开关 0、1、3、`0xFFFFFFFF`：不退。

## 开发板判据

在开发板上按下列步骤运行。第 1、2 条已在探查档上看到；第 3 条要等系统提两个以上平面；第 4 条是探查档自退出的判据；
第 5 条是两个 DDI 的计数与放行行，未上板。

1. 启动日志写 `disp.mpo: Mpo <值> (registry|default)` 与 `disp: DeskCluster <值> (registry|default, follows Mpo): …`，
   随后每个口一行池：可用时写桌面与叠加窗口、槽与混合器，不可用时写原因；`Mpo` 为 0 时行尾注明叠加平面没启用。
   不设两个开关时是 `Mpo 1 (default)` 与 `DeskCluster 3 (default, follows Mpo)`，两个口的池各 3 个平面。
2. `Mpo` = 2 时，日志里有 `qai: multi-plane overlay support 1, max 2 plane(s) ...`，能力查询日志写每源的平面数。
3. 系统提两个以上平面时，前 8 次请求逐平面写一行属性，每行写该平面自己的 `VidPnSourceId`；探测档把平面数超过 1 的
   那一组拒掉，原因写 `probe mode`（一个平面一个源的跨源调用照旧放行）。
4. 拒绝时有一行写源号、平面序号（整次调用里的）、层号、窗口、字段与取值；同一个原因仅写第一次，之后仅计数。
   一次调用带两个源的平面时，两个源各自核对，没有"两个源的平面一起被拒"这种行。
   整次调用因一个源被拒时，同一次调用里的另一个源另有一行 `… the call was rejected for source <失败源> (…);
   no plane of this source was judged`，它的 `mpo check` 拒绝计数因此也有对应的原因行。
   拒绝时另按平面写取证行 `disp.mpo: check source <源> rejected plane <序号>: layer … window … format … layout …,
   allocation <句柄> <宽>x<高>, pid <进程号>, kind <种类>`，本源的每个平面一行：读 `pid` 与 `kind` 可知被拒的平面是
   谁建的（`dwm primary surface` 是桌面主表面、`displayable allocation` 是应用的可显示缓冲、`other` 是别的分配），
   读同一次调用里的其它行可知还有谁的哪个平面。限频与放行行相同：每源前 8 次拒绝写，之后每 256 次一次。
   判据切片 `DSP-SCAN-HWFQ:mpo-layer1`（[硬件翻转队列](../../scanout/hw-flip-queue/testing.md)）把这一行记成 `info`，
   上板一次就能分清"第二个口上的 AFBC 平面属于谁"。
5. 设 `Mpo` = 2 并重启 GPU 设备后若仍有超时恢复：第一次 `E tdr: ResetFromTimeout` 之后有
   `W disp.mpo: probe mode exit (…)`，写值、打开持久状态键与刷盘三个状态码都是 `0x00000000`。写回的 0 落在持久状态键
   （服务键下与 `Parameters` 并列、带 `Mpo` 的子键），参数键里的 2 不动；重启后读开关时持久状态优先，所以
   开机正常、不再蓝屏，启动日志是 `disp.mpo: Mpo 0 (registry)`。
6. 计数与放行行：`DeskCluster` = 3、`Mpo` = 1、扩展模式，两个口各运行一次 `d3d11probe -mpo -display <口> -seconds 6 -hold 20`，
   前后各运行一次 `gpudiag disp`。`mpo check` 一行写每源的调用、放行与拒绝次数，`mpo caps` 一行写每源能力查询的次数与
   最近一次报的六个字段。内核日志里能力查询每源前 8 次与返回值变化时各有一行 `disp.mpo: caps source …`；
   核对放行时每源前 8 次与本源平面数变化时，本源每个平面一行 `disp.mpo: check source … pass …`，写系统给的属性。
   读法：探针前后 `mpo caps` 的 calls 没涨，是系统在查询驱动之前就停了（见 platform.md 的"系统用叠加平面的条件"）；
   `mpo check` 的 calls 没涨，是 dwm 没有对探针的交换链提叠加平面。
7. 能力行的端口：`port 0`/`port 1` 是当前拓扑里提供这个源的口；写 `unknown` 说明那一刻 `CommitVidPn` 未记下这个源
   （重启设备之后、第一次提交之前），括号里的 `pool by port <口>` 是算池用的口。要看到 `port 1`，等系统提交完拓扑
   再看下一次能力查询：`mpo caps` 的 calls 会继续涨。
8. 10 位主表面：HDR 打开后按[10 位主表面扫描的测试](../../hdr/argb10-scanout/testing.md)的判据做；核对日志里没有
   `10-bit linear cannot be scanned` 与 `10-bit afbc needs a cluster window` 两行。
9. 路径缩放与复制：仅用 Pixio、桌面 1920×1080、目标 3840×2160 时，浏览器全屏视频铺满，窗口与全屏切换没有错位；
   改回复制模式后运行 `d3d11probe -mpo -display 1 -hold 20`，`SupportsOverlays=0`，各输出的叠加区域均由 `dwm` 合成，第二个口不是纯黑。
   双 HDMI 复制源的核对拒绝行写 `clone: targets 0 and 1 share this source`（含目标 2 的复制拓扑 `0x5`、`0x6`、`0x7` 分别写 `targets 0 and 2`、`targets 1 and 2`、`targets 0, 1 and 2`），同一原因仅写第一次；`TEST mpo PASS`，内核日志没有 `E` 行。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 无（未上板，仅主机单测） | 主机单测 `hosttest_mpo` 80 ok、0 FAIL；两个 DDI 已挂，板上未验证 |
| 2026-10-28 | 0.0.1028.1229 | 探查档：第 1、2 条如判据；系统没调核对（转储里 `MpoCheckCalls` 两个源都是 0）；dwm 第一帧之后约 2 秒超时恢复，反复后蓝屏 `0x116`，开关留在 2，之后每次开机都蓝屏 |
| 2026-10-29 | 未生成驱动包 | 加探查档自退出；主机单测 `DSP-MPO-VSYNC mpo flip done` 0 FAIL，板上未验证 |
| 2026-10-31 | 0.0.1031.1138 | `Mpo` = 1、扩展模式，两个源都报 3 个平面，系统仍 `SupportsOverlays=0`、`overlay=0`。系统仅调了一次核对，平面分属两个源，被按"平面的源和第一个平面不同"整体拒绝：`check source 0 rejected (Mpo 1): plane 1 layer 0 window none, field VidPnSourceId, value 1`。核对要改成按源分组 |
| 2026-10-31 | 0.0.1031.1456 | 第一个口不缩放（源与目标都是 1920×1080）却被 `StretchQuality` 2 拒，`overlay=0`；第二个口没有核对调用。改为不缩放 0/1/2 放行、缩放仅收 1 |
| 2026-10-31 | 0.0.1031.1901 | 没有拒绝行，两个口仍 `overlay=0`，`CheckOverlaySupport` 由 `flags=0x2` 变成 `0x0`；设备重启后日志没有一行能力查询。核对放行时不计数，看不出调没调。加两个 DDI 的计数与放行行（第 6 条），主机单测 `DSP-MPO-CHECK ddi count` 0 FAIL，板上未验证 |
| 2026-11-01 | 0.0.1101.815 | 单屏与两屏扩展的核对都被 `SDRWhiteLevel` 0 拒，而另一个包同一取值放行：815 从 `main` 的树生成驱动包，`main` 里没有这条放行（见 `troubleshooting.md`）。两屏时 `mpo check` 两个源各记一次拒绝，日志仅有源 0 的原因行。第 3、4、7 条由此补写，主机单测 `DSP-MPO-CHECK` 加用例，板上未验证 |
| 2026-11-08 | 30.0.1108.543 | 多平面叠加缺省打开（只接第一个口）：开机行齐全，桌面在 CLUSTER2；`d3d11probe -mpo` 短测 `overlay=25`，静止 10 分钟 `overlay=605` |
| 2026-11-08 | 32.0.1108.650（接口 3.2 变体） | 适配器报多平面之后开机仍黑屏。`Mpo` 1：`qai: multi-plane overlay support 1, max 3 plane(s) …`，`mpo caps` 源 0 被查 26 次、`MaxPlanes 3`，`mpo check` 两个源都是 `calls 0`，`v3 count 0 / off 33`（约每 2 秒一笔关平面调用），`present` 全是 `blt`。`Mpo` 0：`max 1 plane(s) … primary plane only …`，能力查询 24 次、核对 0 次、`off 29`，同样全黑。系统查了能力却没有调核对，dwm 没有送帧；原因未确认 |
| 2026-11-09 | 30.0.1109.1019（2026-11-09 10:19，out\20261109-101943，未上板） | 10 位与 AFBC 平面判据接进 `DSP-MPO-CHECK check`（101 ok）与 `DSP-PRES-IFLIP flipalloc`（53 ok），0 FAIL；板上未验证 |
| 2026-11-22 | 30.0.1122.648 | 两个 HDMI 口复制模式（目标掩码 `0x3`），`d3d11probe -mpo -display 1 -seconds 6 -hold 20` 的叠加层核对：满足。`IDXGIOutput2::SupportsOverlays=0`，拒绝行与 30.0.1121.2008 的 `0x3` 一行相同，没有 `value [4-7]` 的复制目标掩码 |
| 2026-11-22 | 30.0.1122.648 | 同一次探针的结果与画面：满足。`RESULT pass=3 fail=0`，Linkr 截图上探针窗口正常，内核 E 行 0 |
| 2026-11-22 | 30.0.1122.648 | 源连接目标 2 时（复制掩码 `0x5`、`0x6`、`0x7` 与单独连接目标 2）的叠加层核对：未运行，等 DP 显示器能出图 |
