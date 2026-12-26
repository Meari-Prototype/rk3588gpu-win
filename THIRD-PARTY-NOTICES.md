# 第三方组件与许可

[English](THIRD-PARTY-NOTICES.en.md)

本项目原创的代码与文档按 MIT 许可证发布，全文见 `LICENSE`。仓库与驱动包里还有下列第三方的代码、数据与二进制，它们按各自的许可证发布。

- 许可证正文在 `LICENSES/`，文件名是 SPDX 标识符；SPDX 没有收录的许可以 `LicenseRef-` 开头。
- 单个源文件的许可以文件头的 `SPDX-License-Identifier` 为准；从第三方取来的部分在文件头保留原权利人的版权行。
- 驱动包根目录带 `LICENSE`、本文件（中文版 `THIRD-PARTY-NOTICES.md` 与英文版 `THIRD-PARTY-NOTICES.en.md`）与 `LICENSES/` 的副本。
- “Mesa 树”指本项目派生的 Mesa 26.0.8 源码树，维护在派生仓库 [rk3588gpu-mesa](https://github.com/Meari-Prototype/rk3588gpu-mesa)，不在本仓库中（构建前由 `mesa/fetch-mesa.ps1` 按 `mesa/mesa-source.txt` 拉取）；用户态驱动由它构建。
- `docs/` 中的少量原文引用（微软文档、DirectX 规范、Khronos 规范、芯片手册等）都在引用处标明出处，版权归原权利人。

## 按 MIT 使用

正文：`LICENSES/MIT.txt`；各组件的版权行见各自的文件头。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| Mesa 26.0.8 | Mesa 的作者（见各文件头） | 用户态驱动（Vulkan、OpenGL、D3D、OpenCL、视频编解码）由 Mesa 树构建 | Mesa 绝大部分是 MIT；编进用户态驱动的另有 Khronos 头文件、xxHash、Berkeley SoftFloat、Vulkan 运行时的 radix sort 与 C11 线程实现，分别列在下面的 Apache-2.0、BSD-2-Clause、BSD-3-Clause 与 BSL-1.0 各节。Mesa 用到的全部许可见 Mesa 树的 `licenses/`；本项目在 Mesa 树里新增的第三方内容另列在 Mesa 树的 `.github/THIRD-PARTY.md` |
| Linux panthor 驱动 | Collabora Ltd.、Linaro Ltd.（Rob Herring）、Marty E. Plummer、ARM Limited | `driver/` 中文件头写明移自 panthor 的文件；`driver/rk3588gpu_uapi.h` 的结构取自 Mesa 树的 `panthor_drm.h` | 上游许可是 `GPL-2.0 or MIT`，本项目按 MIT 使用 |
| Mesa 的 `panthor_drm.h` | Collabora Ltd. | `test/compat/panthor_drm.h` | Mesa 26.0.8 `include/drm-uapi/panthor_drm.h` 的原样副本（文件头 `SPDX-License-Identifier: MIT`），供主机单测核对 `driver/rk3588gpu_uapi.h` 的结构布局 |
| Linux DRM 的 `drm.h` | Precision Insight, Inc.、VA Linux Systems, Inc. | `driver/rk3588gpu_uapi.h` | syncobj 与 gem_close 的结构布局 |
| Linux DRM 的 `drm_edid.c`、`drm_eld.h` | Luc Verhaegen、Intel Corporation、Red Hat, Inc. | `driver/dispout_eld.h` | 由 EDID 构造 ELD；出处与改动见 `docs/display/audio/eld/README.md` |
| virtio-win-mesa 的 D3D9 前端 | Ake Rehnman | Mesa 树 `src/gallium/frontends/d3d10umd/d3d9/` 与 `video/` 的 `D3D9*` 文件 | 原样导入后按本项目修改 |
| Gallium Nine 的着色器翻译 | Joakim Sindholt、Christoph Bumiller | Mesa 树 `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c` | 文件头保留原版权与许可 |
| 瑞芯微 MPP 的 H.264 CABAC 表 | Rockchip Electronics Co., Ltd. | Mesa 树 `src/rockchip/vcodec/vcodec_h264_cabac.c` | 上游许可是 `Apache-2.0 OR MIT`，本项目按 MIT 使用 |
| Godot Engine 4.7 的 Forward+ 着色器 | Godot Engine contributors、Juan Linietsky、Ariel Manzur | Mesa 树 `src/panfrost/vulkan/tests/godot_spv/godot_*_spv.h`（35 个） | 由 Godot 首次编译出的 SPIR-V 原样收录，作为管线编译与派发的测试输入；文件头保留 Godot 的版权行 |
| SPIR-V 头文件 | The Khronos Group Inc.（"Copyright: 2014-2024 The Khronos Group Inc."） | Mesa 树 `src/compiler/spirv/`；dxil-spirv、dxbc-spirv、SPIRV-Tools 构建时用的同类头文件 | 头文件自注 `License: MIT`；枚举与语法表编进用户态驱动 |
| DirectX-Headers v1.618.1 | Microsoft Corporation（"Copyright (c) Microsoft Corporation."） | 构建时按 Mesa 树的 `subprojects/DirectX-Headers.wrap` 拉取 | Vulkan WSI、Media Foundation 前端等用它的头文件与 GUID 静态库，编进用户态驱动 |
| dxil-spirv（提交 `bb7e3607b868`） | Hans-Kristian Arntzen for Valve Corporation（"Copyright (c) 2019-2022 Hans-Kristian Arntzen for Valve Corporation"）；其中 `third_party/bc-decoder` 为 Baldur Karlsson（"Copyright (c) 2019-2020 Baldur Karlsson"） | 构建时按 `subprojects/dxil-spirv.wrap` 拉取；本项目的两份补丁在 Mesa 树 `subprojects/packagefiles/dxil-spirv/` | 静态链接进 D3D12 用户态驱动，把 DXIL 译成 SPIR-V；其中 glslang 的 `SpvBuilder` 列在 BSD-3-Clause 一节 |
| dxbc-spirv（提交 `76236b827e95`） | Philip Rebohle（"Copyright (c) 2025 Philip Rebohle"） | 构建时按 `subprojects/dxbc-spirv.wrap` 拉取 | 经 dxil-spirv 静态链接进 D3D12 用户态驱动，把 DXBC 译成 SPIR-V |
| Rust 标准库 | Rust 项目的贡献者 | OpenCL 实体（rusticl） | 上游许可是 `MIT OR Apache-2.0`，本项目按 MIT 使用，静态链接进 OpenCL 实体；标准库自带的第三方组件见 Rust 工具链的 `share/doc/rust/COPYRIGHT-library.html` |

## BSD-2-Clause-Patent

正文：`LICENSES/BSD-2-Clause-Patent.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| EDK2-rockchip（edk2-rk3588 固件的显示部分） | Rockchip Electronics Co. Ltd.、ARM Ltd.、Linaro, Ltd.、Mario Bălănică | `driver/` 与 `test/disp/test_hdmi.c` 中标 `MIT AND BSD-2-Clause-Patent` 的文件 | EDID 解析、HDMI 控制器与 PHY 的写入顺序与常量、VOP2 寄存器名 |

## BSD-2-Clause 与 AOM 专利许可

正文：`LICENSES/BSD-2-Clause.txt`、`LICENSES/LicenseRef-AOM-Patent-License-1.0.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| AV1 默认 CDF 表 | Alliance for Open Media | Mesa 树 `src/rockchip/vcodec/vcodec_av1_cdf_data.c` | 由导入脚本从 Linux 主线 `rockchip_av1_entropymode.c` 取出 |
| Mesa 的 xxHash | Yann Collet（"Copyright (C) 2012-2023 Yann Collet"） | Mesa 树 `src/util/xxhash.h` | 编进全部用户态驱动；AOM 专利许可与它无关 |
| libaom 的 AV1 测试码流 | Alliance for Open Media | `mesa/tests/vdecprobe/vdecprobe_av1_vectors.h`、Mesa 树 `src/rockchip/vcodec/vcodec_av1_vectors_data.h` | 由 `vdecvecgen -av1` 与 `vdecprobe -dump -c` 原样收录，解码探针与寄存器库测试用来核对；两个文件都标 `MIT AND BSD-2-Clause`，文件头附码流的版权行 |

## BSD-3-Clause

正文：`LICENSES/BSD-3-Clause.txt`；libvpx 另有专利授权 `LICENSES/LicenseRef-libvpx-Patent-Grant.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| libvpx v1.17.0 的 VP9 概率表 | The WebM project authors | Mesa 树 `src/rockchip/vcodec/vcodec_vp9_probs.c` | 逐字节取表 |
| libvpx v1.17.0 的 VP9 测试码流 | The WebM project authors | `mesa/tests/vdecprobe/vdecprobe_vp9_vectors.h`、Mesa 树 `src/rockchip/vcodec/vcodec_vp9_vectors_data.h` | 由 `vdecvecgen -vp9` 与 `vdecprobe -dump -c` 原样收录，解码探针与寄存器库测试用来核对；两个文件都标 `MIT AND BSD-3-Clause`，文件头附码流的版权行 |
| Mesa 的 Berkeley SoftFloat 3e | The Regents of the University of California（"Copyright 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018 The Regents of the University of California."） | Mesa 树 `src/util/softfloat.c`、`src/compiler/glsl/float64.glsl` | 编进全部用户态驱动 |
| Mesa 的 Vulkan 运行时 radix sort | The Fuchsia Authors（"Copyright 2019 The Fuchsia Authors."） | Mesa 树 `src/vulkan/runtime/radix_sort/` | 编进 Vulkan 驱动（加速结构的构建）与以它为后端的 D3D12 用户态驱动 |
| glslang 的 `SpvBuilder` | LunarG, Inc.（"Copyright (C) 2014-2015 LunarG, Inc."）、Google, Inc.（"Copyright (C) 2015-2016 Google, Inc."） | dxil-spirv 的 `third_party/glslang-spirv/` | 随 dxil-spirv 静态链接进 D3D12 用户态驱动 |
| HEVC 参考软件 HM-19.0 的 CABAC 初始化表 | ITU/ISO/IEC | Mesa 树 `src/rockchip/vcodec/vcodec_hevc_cabac.c` | 取 initValue 表，其余代码是本项目写的 |
| RFC 6386 第 20 节参考解码器的四张 VP8 概率表（`k_coeff_entropy_update_probs`、`k_default_coeff_probs`、`k_mv_entropy_update_probs`、`k_default_mv_probs`） | Google Inc.（RFC 6386 附带源码的版权行："Copyright (c) 2010, 2011, Google Inc. All rights reserved."，"Use of this source code is governed by a BSD-style license"，正文见 [RFC 6386](https://www.rfc-editor.org/rfc/rfc6386) 第 20.1 节起） | `mesa/tests/vdecprobe/vdecprobe_vp8_vectors.h` 的 `VDV8_COEFF_UPDATE_PROBS`、`VDV8_DEFAULT_COEFF_PROBS`、`VDV8_MV_UPDATE_PROBS`、`VDV8_DEFAULT_MV_PROBS` | 按 `[4][8][3][11]` 与 `[2][19]` 的次序原样展开，数值逐项相同；文件头标 `MIT AND BSD-3-Clause` |

## Apache-2.0

正文：`LICENSES/Apache-2.0.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| Khronos 的 API 头文件 | The Khronos Group Inc. | Mesa 树 `include/` | 编译用户态驱动时使用；Vulkan 头文件是 `Apache-2.0 OR MIT` |
| 瑞芯微 MPP 的编码表 | Rockchip Electronics Co., Ltd. | Mesa 树 `src/rockchip/venc/venc_tables_data.c`、`venc_jpeg_tables.c` | 生成脚本从 MPP 抽取，数值照原样；文件头写明经本项目修改 |
| Rockchip-Windows-Drivers 的 `pl330dma`、`rk3xi2c` | 上游作者 | 驱动包的 `pl330dma\`、`rk3xi2c\`（本项目的补丁版，出包时给出产物目录才有） | 随驱动附上游的 `LICENSE.txt`。这两个驱动相对上游有修改（Apache-2.0 第 4(b) 条）：`pl330dma` 接受不小于通道数的外设请求号，`rk3xi2c` 把缓冲区访问与传输的推进移到 DPC。修改后的源码在维护者 fork [Meari-Prototype/Rockchip-Windows-Drivers](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) 的 `rock5t` 分支，两项各自的 PR 分支是 `pl330dma-request-numbers` 与 `rk3xi2c-dpc` |
| VK-GL-CTS 的着色器与 SPIR-V 汇编 | The Khronos Group Inc.、Google LLC、Samsung Electronics Co., Ltd.、The Android Open Source Project（逐文件版权行见各文件头） | Mesa 树 `src/panfrost/vulkan/tests/poly_shaders/`、`src/panfrost/vulkan/tests/rt_spv/`、`src/panfrost/vulkan/tests/godot_spv/cts_*_spv.h` 中派生自 CTS 的部分（约 54 个） | 从 CTS 用例（`vktClippingTests`、`vktSpvAsm16bitStorageTests`、`vktPipelineNoPositionTests`、`vktTransformFeedbackSimpleTests`、`vktRayQueryBuiltinTests` 等）取着色器源码或它汇编出的 SPIR-V，作为一致性测试的输入；文件头保留 CTS 的版权行。CTS 的 NOTICE 文件随 Mesa 树放在 `.github/licenses/VK-GL-CTS-NOTICE.txt` |
| SPIRV-Tools v2026.4 | Google LLC、The Khronos Group Inc.、LunarG Inc.、Valve Corporation 等（逐文件版权行） | OpenCL 实体 | 静态链接（`-Dspirv-tools=enabled`），校验与优化 SPIR-V；上游没有 NOTICE 文件 |

## Apache-2.0 WITH LLVM-exception 与 NCSA

正文：`LICENSES/Apache-2.0.txt` 加例外条款 `LICENSES/LLVM-exception.txt`；LLVM 的旧许可（University of Illinois/NCSA）`LICENSES/NCSA.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| LLVM 20.1.8 与 Clang | LLVM 项目的贡献者；旧许可部分 "Copyright (c) 2003-2019 University of Illinois at Urbana-Champaign."（Clang 为 2007-2019） | OpenCL 实体 | 静态链接（`-Dllvm=enabled -Dshared-llvm=disabled`），编译 OpenCL C；LLVM 里另有许可的第三方代码按它的 `LICENSE.TXT` 在所在目录或文件头注明 |
| libclc（LLVM 20.1.8） | 同上；旧许可部分 "Copyright (c) 2011-2019 by the contributors listed in CREDITS.TXT"（NCSA 与 MIT 双许可） | OpenCL 实体 | 预编译的 SPIR-V 库编进 DLL（`-Dstatic-libclc=all`） |
| SPIRV-LLVM-Translator v20.1.18 | "Copyright (c) 2003-2014 University of Illinois at Urbana-Champaign." | OpenCL 实体 | 按 NCSA 发布；静态链接，LLVM IR 与 SPIR-V 互译 |

## BSL-1.0

正文：`LICENSES/BSL-1.0.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| Mesa 的 C11 线程实现 | yohhoy | Mesa 树 `src/c11/impl/threads_win32.c` | 编进用户态驱动 |

## Zlib

正文：`LICENSES/Zlib.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| zlib 1.3.1 | Jean-loup Gailly、Mark Adler | 构建时按 Mesa 树的 `subprojects/zlib.wrap` 拉取 | 静态链接进用户态驱动，压缩磁盘着色器缓存 |

## LGPL-2.1-or-later

正文：`LICENSES/LGPL-2.1-or-later.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| vkd3d-proton 的采样器反馈着色器（提交 `8293130ebe37` 的 `libs/vkd3d/shaders/`：编码与解码的 6 份着色器和两份头文件） | the vkd3d-proton project authors（"Copyright 2016-2024 the vkd3d-proton project authors (see the file AUTHORS for a complete list)"） | Mesa 树 `src/panfrost/d3d12/internal_shaders/sfb_common.glsl`、`sfb_*.comp`（6 个），编出的 SPIR-V 在 `src/panfrost/d3d12/d3d12_internal_spirv.h` | 移植后改写（改动写在各文件头），编成 SPIR-V 后编进 D3D12 用户态驱动。对应源码（含本项目的改动与生成脚本）在派生仓库 rk3588gpu-mesa 公开，驱动包的 `build-info.txt` 记着所用的 Mesa 提交；可以按该许可修改这些着色器，再用本仓库的构建脚本重新构建驱动 |

## MS-PL

正文：`LICENSES/MS-PL.txt`。

| 组件 | 权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| Windows-driver-samples 的 IddSampleDriver | Microsoft Corporation | `idd/rk3588idd.cpp`、`idd/rk3588idd.inf` | 虚拟显示器驱动由它删减改写而来，这两个文件按 MS-PL 发布 |

## 按硬件事实取用的寄存器数值

下列数值与写入顺序也见于按 GPL 发布的源文件（各行注明许可）。本项目只取寄存器、写入值、频点参数与写入的先后，不取代码、注释与程序结构，也不按 GPL 使用它们。本项目的口径：这些是厂商为这块硬件调定的参数，芯片手册不公开，驱动要让硬件按设计工作就只能写入同样的值，因此按不构成作品的硬件事实对待。用到它们的源文件仍按 MIT 发布（取自 EDK2 的部分按 BSD-2-Clause-Patent，见上文）；这里列出出处与权利人，供核对。

本项目按正常开源与善意的原则使用这些数值：只取让硬件工作所必需的参数与先后，不成段复制他人的代码。权利人如有异议，请联系本项目的维护者，我们会按意见处理。

| 数值 | 出处与权利人 | 在哪里 | 怎样使用 |
|---|---|---|---|
| RK3588 USB 与 DP 组合 PHY 的 PMA 初始化序列（66 组）与 24 MHz 参考时钟配置（73 组） | Linux 主线 `drivers/phy/rockchip/phy-rockchip-usbdp.c` 的 `rk_udphy_init_sequence`、`rk_udphy_24m_refclk_cfg`（GPL-2.0-or-later）；Rockchip Electronics Co., Ltd.、Collabora Ltd. | `usbc/phy_usbdp.c` 的 `UsbcPhyInitSequence`、`UsbcPhyRefClock24M` | 重新初始化 PHY 时按原顺序写入，偏移与数值逐项相同 |
| 同一 PHY 输出 DP 时各速率档的摆幅与预加重驱动参数（三张表，各 10 组、每组 4 个值） | 同一文件的 `rk3588_dp_tx_drv_ctrl_rbr_hbr_typec`、`rk3588_dp_tx_drv_ctrl_hbr2`、`rk3588_dp_tx_drv_ctrl_hbr3`（GPL-2.0-or-later）；权利人同上 | `usbc/phy_calc.h` 的 `UsbcPhyDrive` | 按速率、摆幅与预加重档查表写入，数值逐项相同 |
| RK3588 CRU 锁相环的 72 个频点与参数（频率、p、m、s、k） | Linux 主线 `drivers/clk/rockchip/clk-rk3588.c` 的 `rk3588_pll_rates`（GPL-2.0）；Rockchip Electronics Co. Ltd. | `driver/dispout_calc.c` 的 `RkgDispCalcV0pllRates` | DP 输出选像素时钟时查表，数值逐项相同 |
| HDMI PHY 锁相环（ROPLL）的 21 档参数 | 20 档取自 EDK2 `PhyRockchipSamsungHdptxHdmi.c` 的 `ROPLL_TMDS_CONFIG`（BSD-2-Clause-Patent，见上文），与 Linux `drivers/phy/rockchip/phy-rockchip-samsung-hdptx.c` 的 `rk_hdptx_tmds_ropll_cfg`（GPL-2.0-or-later）里同一批频点的数值相同；字符率 461.10125 MHz 一档取自后者；Rockchip Electronics Co., Ltd.、Collabora Ltd.、Linaro, Ltd. | `driver/dispout_pll.c` 的表、`driver/dispout_hdptx.h` 的 1080p60 一档；测试金标准 `test/disp/test_vop.c` | 按码率查表，查不到时按算式求 |
| HDMI PHY 的 lane 初始化与关断序列、上电前与关断时的 APB 复位脉冲（寄存器、写入值与先后） | 同一 Linux 文件的 `rk_hdptx_tmds_lane_init_seq`、`rk_hdptx_phy_disable`、`rk_hdptx_pre_power_up`（GPL-2.0-or-later）；Rockchip Electronics Co., Ltd.、Collabora Ltd. | `driver/dispout_hdptx.h` 的写入计划 | 两个口点亮与关断时按同样的先后写入 |

## 非开源许可

| 组件 | 权利人 | 在哪里 | 许可 |
|---|---|---|---|
| Arm Mali CSF 固件 `mali_csffw.bin` | Arm Ltd. | `firmware/`；驱动包的 `wddm\`、`mcdm\` | Arm 的最终用户许可，正文 `LICENSES/LicenseRef-Arm-Mali-CSF-Firmware.txt`。再分发须保留版权声明、随附许可正文，不得用 Arm 的商标做宣传，不得逆向 |
| Microsoft Agility SDK 的 `D3D12Core.dll` | Microsoft Corporation | 不在仓库。出包时从 `microsoft.direct3d.d3d12` 的 nupkg 取出，放在驱动包三个架构的 `D3D12\`，只给 `d3d12probe-agility.exe` 用 | 微软软件许可条款，nupkg 里的 `LICENSE.txt` 随 DLL 放在同一目录 |

- `D3D12Core.dll` 属 Agility SDK 允许分发的对象代码：nupkg 的 `distributable files.txt` 只列 `D3D12Core.dll`、`d3d12SDKLayers.dll` 与 `d3dconfig.exe`。本项目的驱动包原样分发它、不随带调试层，并在同一目录随附 nupkg 的 `LICENSE.txt`；使用与再分发受该文件的条款约束。
