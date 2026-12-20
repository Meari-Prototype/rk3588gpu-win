# 色彩变换矩阵的平台事实

本文件写系统下发 3×4 色彩变换矩阵的接口、矩阵字段的运算顺序与值域、系统改送类型 4 的条件，以及 VOP2 3D 查找表的硬件事实。矩阵与 1D 表怎样合成进这两张表写在 [design.md](design.md)。

## 接口与能力位

- 驱动经 `DxgkDdiSetTargetGamma`（`DXGKARG_SETTARGETGAMMA`）与 VidPn 路径的 `GammaRamp` 收矩阵。`DXGKARG_SETTARGETGAMMA` 含 `TargetId` 与 `GammaRamp` 两个字段。[SDK: d3dkmddi.h:9263-9280][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_settargetgamma][参考: ext-src/ms-learn-ctm/DXGKARG_SETTARGETGAMMA.html:795-798]
- `D3DDDI_GAMMARAMP_TYPE` 的取值：0 `UNINITIALIZED`、1 `DEFAULT`、2 `RGB256x3x16`、3 `DXGI_1`、4 `MATRIX_3x4`（WDDM 2.3 起）、5 `MATRIX_V2`（WDDM 2.6 起）。[SDK: d3dukmdt.h:1018-1030]
- `D3DKMDT_3x4_COLORSPACE_TRANSFORM` 含 `float ColorMatrix3x4[3][4]`、`float ScalarMultiplier` 与 `D3DDDI_DXGI_RGB LookupTable1D[4096]`，共 49 204 字节。`D3DDDI_DXGI_RGB` 是三个 `float`。[SDK: d3dukmdt.h:1039-1044、1053-1058]
- 第 2 版 `D3DKMDT_COLORSPACE_TRANSFORM_MATRIX_V2` 分三段：1D 去 Gamma 表 4096 项、3×3 矩阵、1D 再 Gamma 表 4096 项。每段带一个 `STAGE_CONTROL`，取值 0 不变、1 启用、2 旁路。[SDK: d3dukmdt.h:1060-1080]
- `ColorTransformCaps` 与 `GammaRampCaps` 是 `DXGK_DRIVERCAPS` 里同一个联合。[SDK: d3dkmddi.h:2418-2424] 各位的取值如下。[SDK: d3dkmddi.h:1889-1917]

| 位 | 名称 | 含义 |
|---|---|---|
| 0x1 | `Gamma_Rgb256x3x16` | 支持 GDI 兼容的 Gamma 斜坡 |
| 0x2 | `Gamma_Dxgi1` | 支持 DXGI 1.0 的 Gamma 斜坡，完整 WDDM 驱动须支持 |
| 0x4 | `Transform_3x4Matrix` | 显示管线硬件支持 3×4 矩阵色彩变换 |
| 0x8 | `Transform_3x4Matrix_WideColor` | 扫描广色域数据时支持 3×4 矩阵；支持者须同时支持 0x4。这一位与 `WideColorSpace` 能力位都置位时，系统才启用广色域模式 |
| 0x10 | `Transform_3x4Matrix_HighColor` | 扫描高色深数据时支持 3×4 矩阵；支持者须同时支持 0x8 |
| 0x20 | `Transform_Matrix_V2` | 支持第 2 版色彩空间变换矩阵 |

[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_colortransformcaps][参考: ext-src/ms-learn-ctm/DXGK_COLORTRANSFORMCAPS.html:798-829]

- 第 2 版矩阵另有按目标的查询类型 31 `QUERYTARGETGAMMACAPS`，出参为 `DXGK_TARGET_GAMMA_CAPS`。[SDK: d3dkmddi.h:1848、2939-3011] 本驱动对类型 31 返回 `STATUS_NOT_SUPPORTED`，见 [颜色与 Gamma](../../color/README.md)。
- 用户态没有可用的矩阵入口。dxgkrnl 的 `NtGdiDdDDISetGammaRamp` 仅收类型 2（`Size` 0x600）与类型 3（`Size` 0x3024），其余返回失败；`NtGdiDdDDISetMonitorColorSpaceTransform` 是共用的缺省桩，恒返回 `0xC00000BB`。因此第一个口的板上判据用驱动自己的诊断 Escape 设矩阵。[推断]

## 3×4 变换的运算顺序与值域

- 3×4 变换由三个可编程子阶段组成。[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dkmdt_3x4_colorspace_transform][参考: ext-src/ms-learn-ctm/D3DKMDT_3x4_COLORSPACE_TRANSFORM.html:783]
- `ColorMatrix3x4` 是 3×3 矩阵加 3×1 偏移，按行主序存放，在 CIEXYZ 空间内变换颜色。[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dkmdt_3x4_colorspace_transform][参考: ext-src/ms-learn-ctm/D3DKMDT_3x4_COLORSPACE_TRANSFORM.html:793]
- `ScalarMultiplier` 乘进 `ColorMatrix3x4` 的每个元素。[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dkmdt_3x4_colorspace_transform][参考: ext-src/ms-learn-ctm/D3DKMDT_3x4_COLORSPACE_TRANSFORM.html:795]
- `LookupTable1D` 是 1D 查找表，在 `DXGK_SET_TIMING_PATH_INFO` 指定的色彩空间内变换颜色。[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dkmdt_3x4_colorspace_transform][参考: ext-src/ms-learn-ctm/D3DKMDT_3x4_COLORSPACE_TRANSFORM.html:797]
- 运算顺序为：输入像素先查 `LookupTable1D`，再乘 `ColorMatrix3x4`，`ScalarMultiplier` 并入矩阵。dxgkrnl 的 `ConvertToMatrix_V2` 把 3×4 的 `LookupTable1D` 复制到第 2 版的去 Gamma 段并令 `STAGE_CONTROL` = 1，把 3×3 部分逐元素乘 `ScalarMultiplier` 后写入第 2 版的矩阵段并令 `STAGE_CONTROL` = 1，再令再 Gamma 段为恒等线性表且 `STAGE_CONTROL` = 2（旁路）。去 Gamma 段排在矩阵段之前，因此矩阵作用在去 Gamma 之后的线性值上。[推断]
- 值域：矩阵元素与 `ScalarMultiplier` 都是 `float`，SDK 与微软文档没有限定值域（结构只有 `float` 的定义 [SDK: d3dukmdt.h:1053-1058]，文档只写矩阵在 CIEXYZ 内变换、`ScalarMultiplier` 乘进每个元素）；色域转换矩阵一般含负系数与大于 1 的系数 [推断]。`LookupTable1D` 的定义域是 [0, 1]，4096 项均匀取样，项距 1/4095；分量按 [0, 1] 处理 [推断]。dxgkrnl 的 `ConvertToMatrix_3x4` 构造恒等 3×4 时，把 4096 项写成 (i/4095, i/4095, i/4095)，把 3×4 矩阵写成单位矩阵，把 `ScalarMultiplier` 写成 1.0。[SDK: d3dukmdt.h:1039-1044、1053-1058][推断]
- 结构在数据缓冲里的字节布局：`ColorMatrix3x4` 在 +0x00（48 字节），`ScalarMultiplier` 在 +0x30（4 字节），`LookupTable1D` 在 +0x34（49 152 字节）。dxgkrnl 的 `ConvertToMatrix_V2` 按这三个偏移读写。[SDK: d3dukmdt.h:1053-1058][推断]
- 类型 4 的数据大小是 49 204 字节，类型 2 是 1 536 字节，类型 3 是 12 324 字节。dxgkrnl 的 `GetSizeFromGammaRampType` 按类型返回这三个值。[SDK: d3dukmdt.h:1018-1030、1053-1058][推断]

## 系统改送类型 4 的条件

- 用户态入口仅收类型 2 与类型 3，矩阵入口是恒返回失败的缺省桩。类型 4 与类型 5 由 dxgkrnl 在内部把斜坡规范化后使用。[推断]
- dxgkrnl 的 `ConvertToMatrix_3x4` 把类型 2、3、5 转成类型 4；`ConvertToMatrix_V2` 把类型 2、3、4 转成类型 5。两者表明 3×4 与第 2 版矩阵是 dxgkrnl 内部的规范表示。[推断]
- dxgkrnl 的 `MonitorGammaState::_GetMostCapableColorSpaceTransform` 读驱动报告的 `ColorTransformCaps`：位 2（0x4 `Transform_3x4Matrix`）置位时返回类型 4，否则位 0（0x1 `Gamma_Rgb256x3x16`）置位时返回类型 2，两者都不置位时返回失败。`MonitorGammaState::_IsTargetMatrix_3x4Supported` 以返回类型是否等于 4 判定目标能否收 3×4 矩阵。[推断]
- 因此系统向驱动下发类型 4 的前提是驱动报告 `Transform_3x4Matrix`。仅报这一位、不报 `Transform_3x4Matrix_WideColor` 与 `Transform_3x4Matrix_HighColor` 时，系统不进入广色域与高色深扫描模式，类型 4 的下发来自系统内部的颜色管理或斜坡规范化。[推断]
- 系统是否在 SDR 下也向驱动下发类型 4，以及每次下发的矩阵与 1D 表典型值，未确认。查过的函数是 `MonitorGammaState::_SetColorSpaceTransform`、`MonitorGammaState::_QueryColorSpaceTransformCaps`、`MonitorGammaState::_CombineDXGIGammaRamp` 与 `DmmUpdateGammaRampOnVidPnTarget`，它们里的判定分支没有逐条追到底。
- 反汇编用的公共符号取自 `dxgkrnl.pdb`：色彩变换一族是 `MonitorGammaState::_GetMostCapableColorSpaceTransform`、`_IsTargetMatrix_3x4Supported`、`_QueryColorSpaceTransformCaps`、`_SetColorSpaceTransform`、`ConvertToMatrix_3x4`、`ConvertToMatrix_V2`、`DmmUpdateGammaRampOnVidPnTarget`；广色域与自动颜色管理一族是 `MonitorIsMonitorAndDriverWCGCapable`、`MonitorColorState::GetMonitorAndLinkWcgCapable`、`WcgDriverCapsSet`、`SourcePixelFormatSupportsWCG`、`SetWcgPolicySupported`、`DpiDxgkDdiSetTargetAdjustedColorimetry` 与 `DpiDxgkDdiSetTargetAdjustedColorimetry2`。
- 本驱动在开关 `ColorTransform` 为 1（缺省）时报告 `Transform_3x4Matrix`（`0x4`），不报 `0x8` 与 `0x10`；类型 4 的接受与处置见 [design.md](design.md) 的“接入”一节。

## VOP2 的 3D 查找表

- RK3588 的 VP0、VP1 为 9×9×9（729 项），VP2 为 17×17×17（4 913 项），VP3 没有 3D 表。本驱动第一个口是 VP2，第二个口是 VP1。[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3034-3092] 口的对应关系见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。
- 网格顺序是 R 变化最快、G 次之、B 最慢，项索引 = b × N² + g × N + r，N 为网格边长。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4976-4981]
- 每个表项含 R、G、B 三个 12 位分量。厂商 `vop2_crtc_atomic_cubic_lut_set` 把相邻两项打包成 16 字节（4 个 32 位字）：两项的 12 位分量按位拼进前三个字，第 4 个字写 0；项数为奇数时，最后一项单独占 16 字节。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5078-5097]
- 缓冲长度 = (项数 + 1) / 2 × 16：729 项为 5 840 字节，4 913 项为 39 312 字节。缓冲由 `rockchip_gem_create_object` 分配连续物理内存，取 `dma_addr` 写入 `cubic_lut_mst`。`cubic_lut_mst` 是 32 位寄存器，地址须在 4 GiB 以下且页对齐。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5062-5076] 地址约束见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。
- 寄存器偏移按 VP 块基址（0xC00 + VP 号 × 0x100）计算，块基址的取法见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。

| 寄存器 | 块内偏移 | 字段 |
|---|---|---|
| `3D_LUT_CTRL` | +0x10 | `cubic_lut_en` 位 0，`cubic_lut_update_en` 位 2 |
| `3D_LUT_MST` | +0x20 | 32 位 DMA 起始地址 |
| `SYS_AXI_LUT_CTRL` | 全局 | `lut_dma_en` 位 0，`lut_dma_rid` 位 7 至位 4 |

[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:2960-2963、6412][参考: ext-src/rockchip-kernel-vop2/rockchip_vop_reg.h:1284-1285、1328-1329]

- 装表写序：先由 CPU 填好缓冲，再依次写 `lut_dma_rid`、`cubic_lut_mst`、`cubic_lut_update_en` = 1、`cubic_lut_en` = 1、`lut_dma_en` = 1。拼接模式下另写配对 VP 的 `cubic_lut_mst`、`cubic_lut_update_en` 与 `cubic_lut_en`。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5099-5111]
- `cubic_lut_update_en`（位 2）不由硬件自清：手册只把它写成 3D 查找表的更新使能（0 = 关闭、1 = 打开），没有自清的说法，同一寄存器的位 3 是装载方式（0 = 由 AXI 从系统内存取表、1 = 由 AHB 逐项写进 LUT），位 1 是旁路、位 0 是使能。[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13135-13170，§7.5.3.4，TRM 第 936 页] 因此这一位由软件置位与清位：颜色管理状态变化时装表并置 1，其余提交把它清 0；关闭 3D 表时把 `cubic_lut_update_en` 与 `cubic_lut_en` 一并清 0。厂商源码没有轮询这一位自清的代码，也没有读回确认。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16606-16618、6765-6768] 开发板实测写 `0x215`、读回 `0x315`，位 2 仍在，与"不自清"一致；本驱动的读回核对因此要求位 2 仍在（见 [design.md](design.md) 的"装表"第 7 步）。
- `3D_LUT_CTRL` 的位 8：装表提交生效之后读回多出这一位。开发板实测两个口都是写 `0x00000215`、读回 `0x00000315`；写前读数第一个口为 `0x00000210`，第二个口为 `0x00000211`。
  - 厂商源码只定义了这个寄存器的位 0 与位 2，其余各位（包括写前就有的位 4、位 9 与位 8）没有字段定义。[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:2896-2897、2961-2962] 主线只定义了寄存器偏移，没有字段。[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:492]
  - 厂商写寄存器时按软件副本 `regsbak` 读改写，写完不读回这个寄存器，因此位 8 即使由硬件置起也不影响厂商驱动。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1325-1349]
  - 位 8 的名称与含义未查到：在 `ext-src/rockchip-kernel-vop2/` 与 `ext-src/linux-mainline-vop2/` 中搜索过 `3D_LUT_CTRL`、`cubic_lut`、`0xD10`、`0xE10`。本驱动把它当作硬件置起的只读状态位（例如表已由 DMA 读入）处理：读回核对不比这一位，清更新位时按写入值计算、不把这一位写回。[推断]
- 3D 表在 VOP 内部的 LUT 存储器上插值，系统内存里的缓冲只是装载源：`3d_lut_ctrl` 位 3 选装载方式、位 2 是装载请求，`3dlut_mst` 是"3D_LUT memory start address"（装载源地址）。[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13135-13170、13210-13217] 手册按网格给出的存储器面积每一档都乘 2（`17*17*17 memory area 0.1742*2 = 0.3484 mm2`），与 Gamma 表"单口存储器靠乒乓双表换表"是同一手法。[参考: 同文件:1874-1876、1936-1945] 因此装载发生在本口带更新位的那一次提交，表开着时改写缓冲不会让插值器读到写了一半的表，依据与复核判据见 [design.md](design.md) 的"装表"与 [testing.md](testing.md)。
- 3D 表与 1D Gamma 表可同开：颜色管理状态变化时，`vop2_crtc_atomic_gamma_set` 与 `vop2_crtc_atomic_cubic_lut_set` 各自独立调用，两组寄存器不重叠。1D Gamma 表用 `DSP_CTRL` 的位 28、位 22 与 `LUT_PORT_SEL`，3D 表用上表列出的寄存器。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16606-16616] 1D 表的写序见 [Gamma 查找表的设计](../../color/gamma-lut/design.md)。
- 3D 表在 VP 颜色管线里位于 1D Gamma 表之前还是之后，手册与源码都没有写明：厂商与主线源码里装 1D 表与装 3D 表是两个互不引用的函数（查过的词是 `gamma`、`cubic`、`3d`、`before`、`after`、`pipeline`，目录是 `ext-src/rockchip-kernel-vop2/` 与 `ext-src/linux-mainline-vop2/`）[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4955-5103、:16606-16620]；手册 §7.1 的功能清单按"BCSH → 3D_LUT → CSC → Gamma → Dither"列、§7.2 的框图一节却按"gamma, BCSH, 3D-LUT"点一遍，两处次序相反 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:42-128、:358-361]。这一顺序决定 1D 表承担去 Gamma 还是再 Gamma，两种顺序下的合成写法与不需要采集器的判据（画面回读，两种顺序的期望颜色至少差 12 个量化级）都列在 [design.md](design.md) 与 [testing.md](testing.md)。

## 待核实

- 系统向驱动下发类型 4 的完整触发链与典型矩阵值。
- 3D 表相对 1D Gamma 表的管线顺序：手册与源码都不写，判据是画面回读（[testing.md](testing.md) 的"3D 表与 1D 表的先后"），不需要采集器。
- 3D 表存储器是否真是双 bank（面积表每档乘 2 的推断），以及装载是否只发生在那一次提交：复核判据是交替装表时画面不出现第三种颜色或横向接缝，见 [testing.md](testing.md)。
- `3D_LUT_CTRL` 位 8 的名称与含义，以及关表之后它是否清零。
