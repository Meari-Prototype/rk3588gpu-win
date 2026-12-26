# YUV 平面的测试

## 单元测试

内核一侧在 `test/disp/mpo_win.c`（`assign` 在 `test/disp/mpo_check.c`，`yuv board` 在 `test/disp/mpo_flip.c`），随 `test/run-disp.ps1` 的 `hosttest_mpo` 一支编译运行。

| 组名 | 覆盖 |
|---|---|
| `DSP-MPO-CHECK caps` | 建池后经 `RkgDispCalcMpoYuvPlanes` 与 `RkgDispCalcMpoCaps` 数 YUV 平面：池里有 Esmart 叠加窗口时报 1，能力位 `0xf4`；两种 Esmart 桌面布局与没有 Esmart 叠加窗口时报 0、`0xd4` |
| `DSP-MPO-YUV yuv format` | NV12、YUY2 的格式码、抽样倍数、平面数、亮度每像素字节、UV 交换与名字逐个核对；P010 回 0 且原因串是原文；21、22、32、31、`D3DDDIFMT_UYVY`、AYUV 与 0 回 0 |
| `DSP-MPO-YUV yuv csc` | 输出 SDR 下颜色空间 0～24 与 `0xFFFFFFFF` 逐个核结论与原因串；输出 HDR10 下 13、16 收（`CTRL0` `0x0000000D`）、8 拒；线路 YCbCr 时矩阵相同直通（`CTRL0` 0）、不同拒；输出既不是 SDR 也不是 HDR10 时拒 |
| `DSP-MPO-YUV yuv win` | 五组 NV12 与 YUY2 的 14 笔逐笔核偏移、掩码与值：1:1、放大、缩小、垂直翻转与 ESMART0、ESMART2 两个窗口；色度地址、`VIR` 两段行距、4 GiB 上限与各种拒绝 |
| `DSP-MPO-YUV assign` | 分派：两层、单层（层 1 与层 2 各一次）、原来开着而没列出的层、让出的窗口的关窗笔、窗口类别不合与层序不合的原因 |
| `DSP-MPO-YUV yuv check` | 核对的 YUV 判据：层 0 不收 YUV、格式、光圈段、色度起点、颜色空间、线路矩阵，以及字段与取值 |
| `DSP-MPO-YUV yuv flip` | 翻页：单层 NV12 的清单笔数、换窗口两个方向、只关窗口一笔、同一窗口冲突、色度地址与整块长度 |
| `DSP-MPO-YUV yuv board` | 开发板实测输入：第二个口 NV12 960×540（行距 1024、色度起点 552960、`ColorSpaceType` 8、目标 `480,270,1440,810`）的 Esmart0 写表、双缓冲翻页同一次 `CFG_DONE` 原子更新亮度与色度地址、第一个口 NV12 960×540 放大至 1920×1080（`scale 0x7fee 0x7fe1`）、第一个口全部平面关闭一笔：桌面窗口 CLUSTER2 扫描的地址不在光圈之内时保持开启并仅关闭 ESMART2，在光圈之内（`0x41030000`）时随同关闭（规则见[多平面翻页 › 全部平面关闭的规则](../plane-flip/design.md#全部平面关闭的规则)）、RGB 平面两口与第二个口 AFBC 拒绝不变 |

显存管理一侧在 `test/hosttest_core.c`：`H7` 核 YUY2 共享表面的描述（线性、宽偶数、行距上限、恰好装下的边界），
`H22` 核可显示 YUV 表面的降回表与段集合，`H23` 核翻页快照的 72 字节与色度起点。

D3D 用户态驱动一侧在 mesa 的单测：`MpoPresent_test.cpp`（格式位、能力组、1.4 叠加颜色空间核对、1.2 呈现的颜色空间换算）、
`UmdPolicyResource_test.cpp`（`DisplayableFormatOk`、`VideoAllocPlanFor` 的私有标志、`Primary` 与 `NO_SCANOUT`；骨架 `UmdPolicy_test.cpp`）、
`VideoFormat_test.cpp`（视频格式的分配布局）、`RotateIdentity_test.cpp`（含 `video` 身份的双缓冲与多缓冲轮换及归位销毁）与
`VideoResourceSlot_test.cpp`（双缓冲 NV12 与 YUY2 交换链连续轮换多次时输出视图的亮度、色度与 `packed422` 别名每次跟随当前槽切换、
奇偶次轮换后归位释放计数成对）。六支可执行文件的通过末行分别是 `d3d10umd_mpo_present: all passed`、
`UmdPolicy_test: all passed (<n> checks)`、`VideoFormat: pass=<n> fail=0`、`d3d10umd_rotate_identity: all passed`、
`VideoResourceSlot_test: <n> checks, 0 failures` 与 `d3d12_present_rules_test: PASS (0 checks failed)`
（最后一支核对共用头未改变 D3D12 的结论）。

工具一侧对 `gpudiag.ps1` 的 `Get-Vop2Decoded` 与 `Format-Vop2WinLine` 离线回归，输入一份模拟转储（ESMART2 开着 NV12），核对解出的六项与整个 `win` 行原文。

## 探针

`d3d11probe -mpoyuv` 建 NV12 或 YUY2 的合成交换链并呈现。画面是固定深灰底 `(26,26,31)` 加一个 48×48 的青绿方块
`(0,204,179)`，方块先平移后停在正中，每秒的亮暗与颜色变化不超过 3 次，符合不闪烁规则。画面说明见
[开发板图形探针](../../../testing/board/graphics-probes/README.md)。

## 开发板判据

缺省开关（`Mpo` = 1、`DeskCluster` 跟着取 3）。两个 HDMI 口一个接 Pixio、一个接 Linkr，哪台接哪个口不固定；扩展
模式，全程不插拔线缆。步骤按口写、按口判：除第 5 步的 `wb-nv12` 外，各切片先运行 `display-route.ps1`（用法见[开发板辅助脚本](../../../testing/helpers/board-scripts/README.md)），
认出 Pixio，再从 `ROUTE` 行取每个口的源号 `<s>` 与显示器序号；下文的 `-display <第二个口>`、`-display <第一个口>` 按
这个序号代入（与探针自己列显示器的次序相同）。识别不到 Pixio 或某个口没有显示器时，切片在前提一步判 INVALID，写出读到
了什么、缺了什么，不判 FAIL。开发板实测：Pixio 在第一个口（目标 0），Linkr 在第二个口（目标 1）。Linkr 截图只截到
Linkr 所在的口。可见画面只有桌面与 `d3d11probe -mpo`、`-mpoyuv` 的深灰窗口加 48×48 方块，符合不闪烁规则。ETW 用
`tools\board\dflip-trace.ps1` 录、`tools\board\dflip-decode.ps1` 在电脑上解。
第 5 步的切片 `wb-nv12` 不运行 `display-route.ps1`：它用 `-NonPrimary` 在不是主屏的那一台（Pixio；主显示器是 Linkr）上运行，端口与窗口按实际接法判。

1. 装包，重启一次 GPU 设备（离屏；能力行只在驱动启动时写出）。判：
   - 内核日志：两个口的能力行 `MaxYUVPlanes 1`、`OverlayCaps 0x000000f4`；`gpudiag disp` 的 `mpo caps` 一行同值。
   - RGB 不退步（改了 RGB 写表的掩码与关窗）：`d3d11probe -mpo -display <第二个口> -seconds 6 -hold 10` 与
     `-display <第一个口>` 各一次，`TEST mpo PASS`，内核日志的 `flip3` 行窗口是第二个口 CLUSTER0（内核回答可以扫描 AFBC，
     这块缓冲按 AFBC 建，层 1 落 CLUSTER0）、第一个口 CLUSTER3，拒绝 0；Linkr 截图有深灰窗口与青绿方块。窗口取
     `flip3 source <s> pass #<n> plane` 或 `flip3 source <s> set #<n> plane` 的平面行：两种出自同一个格式串，
     `pass` 行每源前 16 次之后每 256 次才写一次，叠加层打开或关掉那一次的 `set` 行每次都写。
2. 第二个口 NV12（离屏）：录 ETW，运行 `d3d11probe -mpoyuv -display <第二个口> -fmt nv12 -cs 8 -seconds 6 -hold 20`。判：
   - 探针：`TEST mpoyuv PASS`；`mpoyuv output` 行的 `CheckOverlaySupport(NV12)` 的 `flags` 非 0，
     `CheckOverlayColorSpaceSupport(NV12, 8)` 的 `flags` 为 1；`overlay` 计数大于 0。
   - 用户态驱动日志：交换链缓冲的 `CreateResource` 行 `class=displayable primary=1`（记下 `bind`、`misc` 原文）。
   - 内核日志：`check source <s> pass … format 842094158 (NV12) … ColorSpaceType 8`；
     `flip3 … window ESMART0 … yuv NV12 y2r 1 csc bt709l`（第二个口是 YCbCr 线路时为 `y2r 0` 直通）；
     静止段 `gpudiag vop2` 的 ESMART0 行 `yuv NV12 uv_swap 1`。
   - ETW：静止段有 `MMIOFlipMultiPlaneOverlay3`，平面数 2。
   - Linkr 截图：方块中心 8×8 的中位数在 `(0,204,179)` 每通道 ±8 以内，底色在 `(27,26,31)` ±8 以内
     （用 `tools\board\linkr-pix.py` 或同目录脚本取值）。
   - 若探针的 `overlay` 为 0 且内核日志没有 YUV 平面的核对行：系统没有对 YUV 交换链提叠加层。记下 `mpoyuv output`
     与 ETW 的 DWM 事件原文，先查系统规则，再改代码，不按现象逐次改。
3. 第二个口的其它格式与颜色空间（离屏）：依次 `-fmt yuy2 -cs 6`、`-fmt nv12 -cs 7`、`-fmt nv12 -cs 9`，各
   `-seconds 3 -hold 10`。判：
   - `yuy2 -cs 6`：内核日志 `yuv YUY2 … csc bt601l`，截图方块 `(0,204,178)` ±8。
   - `nv12 -cs 7`：`csc bt601f`，截图 `(0,204,179)` ±8。
   - `nv12 -cs 9`：核对拒绝一次、原因 `full-range bt.709 has no esmart matrix`，之后只计数；探针 `composed`
     大于 0；截图颜色仍在 ±8 以内（桌面窗口管理器合成）。
4. 第一个口的分派（离屏）：`-mpoyuv -display <第一个口> -fmt nv12 -cs 8 -seconds 3 -hold 15`，紧接着
   `-mpo -display <第一个口> -seconds 3 -hold 5`。判：
   - 第一次：`flip3` 行 `layer 1 … window ESMART2 … yuv NV12`，`gpudiag vop2` 静止段 ESMART2 开着、CLUSTER3 关着。
   - 第二次：层 1 的 RGB 平面在 CLUSTER3（`flip3 … window CLUSTER3`，平面行取法同第 1 步：第一次已用过本源
     `pass` 行的前 16 次，这里通常是层 1 重新打开那一次的 `set` 行；两个探针之间层 1 关过时没有 `moved` 行，
     层 1 没关时有 `layer 1 moved from ESMART2 to CLUSTER3`），拒绝 0。
   - 两次之后 `pnputil /restart-device ACPI\RKCP3005\0` 一次（约 1 秒开机画面）：起来后 `gpudiag vop2` 两个叠加
     窗口都关、ESMART2 的 `uv_swap 0 y2r 0`。
5. 画面回读（切片 `DSP-MPO-YUV:wb-nv12`，自动批次运行，不需要人在场）：`capture-check.ps1 -Scene mpoyuv -Method wb
   -NonPrimary` 在不是主屏的那一台（Pixio）上运行 `d3d11probe -mpoyuv -fmt nv12 -cs 8 -seconds 4 -hold 40`，由
   `capprobe -method wb` 从写回通道连拍 12 帧，判读区域是窗口所在的正中 960×540。判：
   - `CAPCHECK scene=mpoyuv method=wb … verdict=PASS`：底色与方块色的容差、方块逐行、方块居中与“先动后停”全部成立，
     判读规则与门槛见[写回取帧的测试](../../scanout/writeback/testing.md)的“capprobe -method wb 的判读”一节。
   - 内核日志有 `disp.mpo: flip3 source <s> port <p>: plane <n> layer <m> window ESMART[02] yuv NV12 y2r 1 csc bt709l`：
     端口号与窗口不写死：Pixio 在第一个口时 YUV 窗口是 ESMART2（第 4 步），在第二个口时是 ESMART0（第 2 步）。
   - 这一步的内核日志干净。
6. （可选，需要人在场，不写成切片）：
   1. HDR10 开着时（`tools\board\advcolor.ps1` 打开 Pixio 的 HDR）运行 `-cs 16`：内核日志 `csc bt2020`；`-cs 8` 时
      核对拒绝一次（`an sdr plane on an hdr output needs tone mapping`）。画面同上。做完关掉 HDR。
   2. 浏览器全屏播放一段视频约 30 秒：内核日志出现 NV12 或 YUY2 叠加平面行时记下，不出现时只记录。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-MPO-YUV[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列本模块的三个驱动文件；`test/hosttest_mpo.c` 与 `test/disp/` 下的 `mpo_*.c` 是单测，`src/panfrost/win32_umd_common/pan_wddm_display.h` 是两个用户态驱动共用的头，`tools/gpudiag.ps1` 是各模块共用的诊断工具，都不写进来。用户态的格式位、能力组与可显示的共享视频表面分别归[多平面叠加呈现](../../../d3d-umd/present/mpo-present/README.md)与[共享资源](../../../d3d-umd/resources/shared-resources/design.md)，也不写进本表。`driver/dispout_mpo_calc.c` 与 `driver/dispout_mpo.h` 同时含[多平面翻页](../plane-flip/README.md)的实现，两个模块的改动互相让对方的读数变旧。

`wb-nv12` 的画面由写回取帧判（`capprobe -method wb`，连拍 12 帧判“先动后停”与居中）；切片不带 `Attended`，自动批次收它。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_mpo.c`、`gpu-win:driver/dispout_mpo_calc.c`、`gpu-win:driver/dispout_mpo.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `caps-rgb` | 切片 | `DSP-MPO-YUV:caps-rgb` | — |
| `nv12-port2` | 切片 | `DSP-MPO-YUV:nv12-port2` | — |
| `fmt-port2` | 切片 | `DSP-MPO-YUV:fmt-port2` | — |
| `yuv-port1` | 切片 | `DSP-MPO-YUV:yuv-port1` | — |
| `wb-nv12` | 切片 | `DSP-MPO-YUV:wb-nv12` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-18 | 30.26.1217.1818 | `DSP-MPO-YUV:wb-nv12` PASS（开发板实测，2026-12-18）：`CAPCHECK scene=mpoyuv method=wb arch=arm64 frames=12 app=12 black=0 stale=0 other=0 verdict=PASS reason=none`，内核日志记录 32 行 `disp.mpo: flip3 source 1 port 0: plane 1 layer 1 window ESMART2 yuv NV12 y2r 1 csc bt709l`，`E=0`、无故障与超时复位 |
