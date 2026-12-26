---
id: DSP-TOP-S3D
title: 立体 3D
paths:
  - driver/dispout_s3d.h
  - driver/dispout_s3d_calc.c
  - driver/rk3588gpu_wddm.h
  - driver/dispout_vidpn.c
  - driver/dispout_mode.c
  - driver/dispout_vop2.c
  - driver/dispout_pll.c
  - driver/surfdesc.h
  - driver/alloc.c
  - driver/dispout_flip.c
  - driver/dispout_mpo.c
  - driver/dispout_blt.c
  - driver/dispout_cursor.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/StereoPrimary.h
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - test/hosttest_s3d.c
  - test/edid_test.c
  - test/hosttest_disp.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/StereoPrimary_test.cpp
  - mesa/tests/d3d11probe/d3d11probe.c
---
# 立体 3D

HDMI 1.4 帧封装（frame packing）与 WDDM 立体主表面的一条链：EDID 声明 3D、VidPN 报立体源模式、HDMI 口按加倍后的纵向时序输出、一个立体分配由左视图桌面窗口与借来的右视图窗口同扫，D3D 用户态驱动负责建立体主表面并按视图呈现。

- 文档状态：设计、接口与测试。

## 职责

- 负责：解析 HDMI VSDB 的 3D 字段，给每条收下的逐行模式算 `Fp3d`；显示器声明 3D 且至少一条模式可帧封装时置 `Stereo3d`。
- 负责：在 HDMI 目标上报告 `D3DKMDT_RMT_GRAPHICS_STEREO` 源模式与 `MonitorLinkInfo.Capabilities.Stereo`；配对时要求帧封装、逐行、源尺寸等于目标有效尺寸；立体源不接复制拓扑。
- 负责：立体源提交后记 `Src[].Stereo`，帧封装输出的像素时钟加倍，纵向有效、同步起止各加一个二维总行数，总行数翻倍；PHY、链路计划、写回链路计划与音频字符率统一按真正输出时钟记账。
- 负责：进入立体时发 `3D_Structure = 0` 的 HDMI 厂商信息帧；离开立体时给进过立体的口发“视频格式 0”的 2D 尾随帧；关停、拔线、显示器电源关闭与停设备时清使能。HDMI VIC 厂商信息帧（95/94/93/98 那四档）仍不发。
- 负责：立体主表面的内核核对与扫描。左视图在分配起点，右视图在 4 KiB 对齐的 `RightOffset`；桌面窗口扫左视图，本口池里的第一个叠加窗口扫右视图，两者同一组影子寄存器、同一笔 `CFG_DONE`。
- 负责：立体期间本源的叠加能力回 0 个平面，`SetPointerShape` 返回失败，使系统画软件光标；离开立体后恢复。
- 负责：单视图内容在立体源上由两个窗口同扫左视图；单目源扫立体分配时按 `FlipStereoPreferRight` 取右视图；内核态 blit 按 `BltStereoUseRight` 取右视图。
- 负责：D3D 用户态驱动建立体主表面（一个分配、两层、线性、右视图 4 KiB 对齐）、填 `RKG_SURF_PRIV` 的立体三项，并处理 DXGI 呈现、blit 与资源轮换。
- 不负责：上下（Top-and-Bottom）与左右半宽（Side-by-Side Half）3D 结构；DP 目标的立体；多平面叠加的立体格式；D3D9 立体；`D3DKMDT_RMT_GRAPHICS_STEREO_ADVANCED_SCAN`。
- 不负责：EDID 的读取、校验与普通模式收集，归[EDID 读取与解析](../../monitors/edid/README.md)；VidPN 的普通拓扑与缩放，归[VidPN 与模式枚举](../vidpn/README.md)；HDMI 控制器普通配置，归[HDMI 控制器](../../hdmi/controller/README.md)。
- 不负责：立体眼镜或显示端的同步；本模块只按帧封装时序与信息帧输出两个视图。

## 组成

| 微模块 | 文档号 | 职责 | 函数与代码 |
|---|---|---|---|
| EDID 能力 | `DSP-TOP-S3D-CAPS` | VSDB 3D 字段、`Fp3d`、`Stereo3d` 与日志列表 | `RkgS3dVsdbParse`、`RkgS3dModeFp`（`driver/dispout_s3d_calc.c`）；`RkgDispEdidCollect`、`RkgDispEdidFp3dList`（`driver/dispout_edid.c`） |
| VidPN | `DSP-TOP-S3D-VIDPN` | 立体源模式、配对、提交类型、链路能力、叠加与光标让出 | `RkgDispCalcS3dPair*`、`RkgDispCalcMonitorLinkCaps`（`driver/dispout_calc.c`）；`RkgDispAddSourceModes`、`RkgDispCommitPlanSource`（`driver/dispout_vidpn.c`）；`driver/dispout_mpo.c`、`driver/dispout_cursor.c` |
| 模式与信息帧 | `DSP-TOP-S3D-MODE` | 帧封装时序、输出时钟、VSI 状态与读回 | `RkgS3dTiming`、`RkgS3dVsiPack/Words`、`RkgDispCalcFpOutClockKhz`；`RkgDispModeProgram`（`driver/dispout_mode.c`）；`RkgDispHdmiQpVsi*`（`driver/dispout_hdmiqp.c`） |
| 立体分配 | `DSP-TOP-S3D-SURF` | 布局核对、分配记录与中断级快照 | `RkgS3dRightOffset`、`RkgS3dSurfCheck`；`RkgSurfValidate`（`driver/surfdesc.h`）；`RkgAllocNoteSurf`、`RkgAllocQueryFlip`（`driver/alloc.c`） |
| 翻页与 blit | `DSP-TOP-S3D-FLIP` | 两个窗口几何、右窗借还、同组提交、单目口取视图 | `RkgS3dWindows`；`RkgDispFlipApply`、`RkgDispDeskRewrite`（`driver/dispout_flip.c`）；`RkgDispMpoStereo*`（`driver/dispout_mpo.c`）；`driver/dispout_blt.c` |
| 用户态分量 | `DSP-TOP-S3D-UMD` | 立体主表面建立/打开、呈现、blit、轮换 | `d3d11/StereoPrimary.h`、`Resource.cpp`、`DxgiFns.cpp`（mesa 的 `src/gallium/frontends/d3d10umd/` 下；后两个是上游原有文件，在目录根） |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_s3d.h`、`driver/dispout_s3d_calc.c` | 不含 WDK 头的纯函数：VSDB、能力、时序、VSI、表面布局与窗口几何 |
| `driver/rk3588gpu_wddm.h` | `RKG_SURF_PRIV` 的立体位与 `RightOffset` 契约 |
| `driver/dispout_edid.[ch]` | `Stereo3d`、`S3dCaps`、`Fp3d` 与日志列表 |
| `driver/dispout_calc.[ch]`、`driver/dispout_vidpn.c` | 配对纯函数、链路能力、立体源模式与提交记账 |
| `driver/dispout_mode.c`、`driver/dispout_vop2.c`、`driver/dispout_pll.c` | 输出时序、PHY/链路/音频时钟与两个口的点亮路径 |
| `driver/dispout_hdmiqp.[ch]` | VSI 写序、读回比对、状态记账与关停 |
| `driver/surfdesc.h`、`driver/alloc.c` | 表面核对与分配快照 |
| `driver/dispout_flip.c`、`driver/dispout_mpo.c`、`driver/dispout_blt.c` | 两窗口翻页、右窗借还与 blit 选视图 |
| `driver/dispout_cursor.c` | 立体期间硬件光标让出 |
| mesa `src/gallium/frontends/d3d10umd/d3d11/StereoPrimary.h`、`src/gallium/frontends/d3d10umd/Resource.cpp`、`src/gallium/frontends/d3d10umd/DxgiFns.cpp` | 用户态立体主表面与 DXGI 入口 |
| `test/hosttest_s3d.c`、`test/edid_test.c`、`test/hosttest_disp.c`、mesa `src/gallium/frontends/d3d10umd/d3d11/StereoPrimary_test.cpp` | 主机单测 |
| `mesa/tests/d3d11probe/d3d11probe.c` | `-stereo` 开发板探针 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

- 依赖[EDID 读取与解析](../../monitors/edid/README.md)的模式表、SVD 次序与链路上限。
- 依赖[VidPN 与模式枚举](../vidpn/README.md)的报告、配对与提交事务。
- 依赖[图层池](../../mpo/layer-pool/README.md)提供每口第一个叠加窗口；依赖[扫描与翻页](../../scanout/flip/README.md)的中断同步写组与完成上报。
- 依赖[共享资源](../../../d3d-umd/resources/shared-resources/README.md)的 `RKG_SURF_PRIV` 通道，内核与 UMD 对布局必须逐字节一致。

## 排障

| 现象 | 先看 | 常见原因 | 处理 |
|---|---|---|---|
| `disp.edid` 是 `frame packing modes 0` | EDID 是否有带 `HDMI_Video_Present` 与 `3D_Present` 的 VSDB；对应 2D 模式是否在收下的模式表里；2×像素时钟是否超过链路上限 | 显示器未声明 3D；必备格式不在模式表；隔行或链路上限过滤 | 对照 `present/multi` 与模式表；注入样本只在已有模式上派生，不会新增 1080p24/720p50 |
| 没有 `stereo source modes` | 目标是不是 HDMI、`Stereo3d` 是否为 1、目标是否归固件 | DP 目标、DVI 接收端或无 `Fp3d` 模式不报 | 看 `link info` 的 `stereo yes/no` 与原因 |
| 驱动已报告立体源模式，`d3d11probe -stereo` 的 `modes` 行仍是 `stereo=0` | 同一口的 `modes_disabled` 与 `kmt` 两行；内核 `stereo source modes <n> (target …)` 的 D 行 | 系统立体开关为 0（桌面类系统的缺省），DXGI 只在带 `DXGI_ENUM_MODES_DISABLED_STEREO` 时列立体模式；源处于 HDR 时 dxgkrnl 去掉立体模式；系统列模式时驱动没报 | 按 [platform.md](platform.md#对开发板读数的判定) 的三种情形区分；开关是系统设置，驱动不改 |
| 立体配对被拒 | `stereo pair rejected` 行的源类型、尺寸、`fp3d`、隔行位 | 尺寸不等、目标模式无 `Fp3d`、隔行、立体源复制 | 让系统 pin 报告过的同尺寸立体源与帧封装目标模式 |
| 没有 `frame packing` 模式日志 | 提交类型是否真的是 `GRAPHICS_STEREO`；DVI/DP 是否被排除；输出时钟是否溢出 | 系统未进入立体；DVI 接收端；时钟/纵向字段装不下 | 查提交行的 `type` 与 `lightup` 失败步骤 |
| VSI 不是预期 | `disp.hdmi: port <p> vsi …` 与读回字 | 读写失败会记 `unknown`；时钟已关时跳过；DVI 不写 | 失败后按日志重查控制器时钟与 hdmi0 访问守卫；不要凭软件状态断定硬件已停 |
| 右视图不出现或整笔翻页不写 | `stereo right-view …` 拒绝行、借用行、翻页结论行 | 第一个叠加窗口借不到；`RightOffset`/IOMMU 页不合格；右窗表排不出 | 立体提交应已失败；运行中整笔保持上一帧，查借用 owner 与扫描地址 |
| 立体期间叠加/光标异常 | `disp.mpo: caps` 与 `disp.cursor` 让出行 | 这是设计行为：叠加回 0 个平面，系统画软件光标 | 离开立体后应有恢复行；没有时查提交是否成功 |

## 本目录的文件

- [design.md](design.md)：六个微模块的规则、状态与设计选择。
- [reference.md](reference.md)：常量、私有数据、日志行与计数。
- [platform.md](platform.md)：WDDM、HDMI/Linux 与硬件平台事实。
- [testing.md](testing.md)：主机单测、探针与开发板判据。
