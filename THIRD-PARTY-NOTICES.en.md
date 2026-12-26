# Third-Party Components and Licenses

[中文](THIRD-PARTY-NOTICES.md)

The original code and documentation of this project are released under the MIT License; the full text is in `LICENSE`. The repository and the driver package also contain the following third-party code, data, and binaries, which are released under their own licenses.

- License texts are in `LICENSES/`, each named by its SPDX identifier; the names of licenses not listed by SPDX start with `LicenseRef-`.
- For an individual source file, the `SPDX-License-Identifier` in its file header is authoritative; parts taken from third parties keep the original copyright holders' copyright lines in the file header.
- The root of the driver package contains copies of `LICENSE`, this file (both the Chinese version `THIRD-PARTY-NOTICES.md` and the English version `THIRD-PARTY-NOTICES.en.md`), and `LICENSES/`.
- "The Mesa tree" means this project's fork of the Mesa 26.0.8 source tree, maintained in the fork repository [rk3588gpu-mesa](https://github.com/Meari-Prototype/rk3588gpu-mesa) rather than in this repository (before a build, `mesa/fetch-mesa.ps1` fetches it according to `mesa/mesa-source.txt`); the user-mode drivers are built from it.
- The few verbatim quotations in `docs/` (Microsoft documentation, DirectX specifications, Khronos specifications, chip manuals, and so on) cite their sources where they are quoted; the copyright belongs to the original holders.

## Used under MIT

License text: `LICENSES/MIT.txt`; each component's copyright lines are in its own file headers.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| Mesa 26.0.8 | The Mesa authors (see each file header) | The user-mode drivers (Vulkan, OpenGL, D3D, OpenCL, video encode and decode) are built from the Mesa tree | Mesa is overwhelmingly MIT; the user-mode drivers also compile in the Khronos headers, xxHash, Berkeley SoftFloat, the radix sort of the Vulkan runtime, and the C11 threads implementation, listed in the Apache-2.0, BSD-2-Clause, BSD-3-Clause, and BSL-1.0 sections below. All licenses used by Mesa are in the Mesa tree's `licenses/`; third-party content this project added to the Mesa tree is listed separately in the Mesa tree's `.github/THIRD-PARTY.md` |
| Linux panthor driver | Collabora Ltd., Linaro Ltd. (Rob Herring), Marty E. Plummer, ARM Limited | Files in `driver/` whose headers state that they were moved from panthor; the structures in `driver/rk3588gpu_uapi.h` are taken from `panthor_drm.h` in the Mesa tree | The upstream license is `GPL-2.0 or MIT`; this project uses it under MIT |
| Mesa's `panthor_drm.h` | Collabora Ltd. | `test/compat/panthor_drm.h` | An unmodified copy of Mesa 26.0.8 `include/drm-uapi/panthor_drm.h` (file header `SPDX-License-Identifier: MIT`), used by host unit tests to check the structure layout of `driver/rk3588gpu_uapi.h` |
| Linux DRM `drm.h` | Precision Insight, Inc., VA Linux Systems, Inc. | `driver/rk3588gpu_uapi.h` | Structure layout of syncobj and gem_close |
| Linux DRM `drm_edid.c`, `drm_eld.h` | Luc Verhaegen, Intel Corporation, Red Hat, Inc. | `driver/dispout_eld.h` | Building the ELD from the EDID; the origin and the changes are described in `docs/display/audio/eld/README.md` |
| The D3D9 frontend of virtio-win-mesa | Ake Rehnman | The `D3D9*` files in the Mesa tree's `src/gallium/frontends/d3d10umd/d3d9/` and `video/` | Imported as is, then modified by this project |
| Gallium Nine's shader translator | Joakim Sindholt, Christoph Bumiller | The Mesa tree's `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c` | The file header keeps the original copyright and license |
| H.264 CABAC tables from Rockchip MPP | Rockchip Electronics Co., Ltd. | The Mesa tree's `src/rockchip/vcodec/vcodec_h264_cabac.c` | The upstream license is `Apache-2.0 OR MIT`; this project uses it under MIT |
| Forward+ shaders of Godot Engine 4.7 | Godot Engine contributors, Juan Linietsky, Ariel Manzur | The Mesa tree's `src/panfrost/vulkan/tests/godot_spv/godot_*_spv.h` (35 files) | SPIR-V produced by Godot's first compilation, included unmodified as test input for pipeline compilation and dispatch; the file headers keep Godot's copyright lines |
| SPIR-V headers | The Khronos Group Inc. ("Copyright: 2014-2024 The Khronos Group Inc.") | The Mesa tree's `src/compiler/spirv/`; the same kind of headers used when building dxil-spirv, dxbc-spirv, and SPIRV-Tools | The headers state `License: MIT`; the enumerations and grammar tables are compiled into the user-mode drivers |
| DirectX-Headers v1.618.1 | Microsoft Corporation ("Copyright (c) Microsoft Corporation.") | Fetched at build time according to the Mesa tree's `subprojects/DirectX-Headers.wrap` | The Vulkan WSI, the Media Foundation frontend, and others use its headers and GUID static library, compiled into the user-mode drivers |
| dxil-spirv (commit `bb7e3607b868`) | Hans-Kristian Arntzen for Valve Corporation ("Copyright (c) 2019-2022 Hans-Kristian Arntzen for Valve Corporation"); `third_party/bc-decoder` within it is by Baldur Karlsson ("Copyright (c) 2019-2020 Baldur Karlsson") | Fetched at build time according to `subprojects/dxil-spirv.wrap`; this project's two patches are in the Mesa tree's `subprojects/packagefiles/dxil-spirv/` | Statically linked into the D3D12 user-mode driver to translate DXIL into SPIR-V; glslang's `SpvBuilder` within it is listed in the BSD-3-Clause section |
| dxbc-spirv (commit `76236b827e95`) | Philip Rebohle ("Copyright (c) 2025 Philip Rebohle") | Fetched at build time according to `subprojects/dxbc-spirv.wrap` | Statically linked through dxil-spirv into the D3D12 user-mode driver to translate DXBC into SPIR-V |
| Rust standard library | The Rust project contributors | The OpenCL implementation (rusticl) | The upstream license is `MIT OR Apache-2.0`; this project uses it under MIT and links it statically into the OpenCL implementation; the third-party components bundled with the standard library are listed in the Rust toolchain's `share/doc/rust/COPYRIGHT-library.html` |

## BSD-2-Clause-Patent

License text: `LICENSES/BSD-2-Clause-Patent.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| EDK2-rockchip (the display part of the edk2-rk3588 firmware) | Rockchip Electronics Co. Ltd., ARM Ltd., Linaro, Ltd., Mario Bălănică | Files in `driver/` and `test/disp/test_hdmi.c` marked `MIT AND BSD-2-Clause-Patent` | EDID parsing; the write order and constants of the HDMI controller and PHY; VOP2 register names |

## BSD-2-Clause and the AOM Patent License

License texts: `LICENSES/BSD-2-Clause.txt`, `LICENSES/LicenseRef-AOM-Patent-License-1.0.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| AV1 default CDF tables | Alliance for Open Media | The Mesa tree's `src/rockchip/vcodec/vcodec_av1_cdf_data.c` | Extracted by an import script from Linux mainline `rockchip_av1_entropymode.c` |
| Mesa's xxHash | Yann Collet ("Copyright (C) 2012-2023 Yann Collet") | The Mesa tree's `src/util/xxhash.h` | Compiled into all user-mode drivers; the AOM patent license does not apply to it |
| AV1 test bitstreams from libaom | Alliance for Open Media | `mesa/tests/vdecprobe/vdecprobe_av1_vectors.h`, the Mesa tree's `src/rockchip/vcodec/vcodec_av1_vectors_data.h` | Included unmodified by `vdecvecgen -av1` and `vdecprobe -dump -c`, used by the decode probe and the register library tests for checking; both files are marked `MIT AND BSD-2-Clause`, and the file headers carry the bitstreams' copyright lines |

## BSD-3-Clause

License text: `LICENSES/BSD-3-Clause.txt`; libvpx also has a patent grant, `LICENSES/LicenseRef-libvpx-Patent-Grant.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| VP9 probability tables from libvpx v1.17.0 | The WebM project authors | The Mesa tree's `src/rockchip/vcodec/vcodec_vp9_probs.c` | Tables taken byte for byte |
| VP9 test bitstreams from libvpx v1.17.0 | The WebM project authors | `mesa/tests/vdecprobe/vdecprobe_vp9_vectors.h`, the Mesa tree's `src/rockchip/vcodec/vcodec_vp9_vectors_data.h` | Included unmodified by `vdecvecgen -vp9` and `vdecprobe -dump -c`, used by the decode probe and the register library tests for checking; both files are marked `MIT AND BSD-3-Clause`, and the file headers carry the bitstreams' copyright lines |
| Mesa's Berkeley SoftFloat 3e | The Regents of the University of California ("Copyright 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018 The Regents of the University of California.") | The Mesa tree's `src/util/softfloat.c`, `src/compiler/glsl/float64.glsl` | Compiled into all user-mode drivers |
| Radix sort of Mesa's Vulkan runtime | The Fuchsia Authors ("Copyright 2019 The Fuchsia Authors.") | The Mesa tree's `src/vulkan/runtime/radix_sort/` | Compiled into the Vulkan driver (acceleration structure builds) and into the D3D12 user-mode driver that uses the Vulkan driver as its backend |
| glslang's `SpvBuilder` | LunarG, Inc. ("Copyright (C) 2014-2015 LunarG, Inc."), Google, Inc. ("Copyright (C) 2015-2016 Google, Inc.") | dxil-spirv's `third_party/glslang-spirv/` | Statically linked into the D3D12 user-mode driver together with dxil-spirv |
| CABAC initialization tables from the HEVC reference software HM-19.0 | ITU/ISO/IEC | The Mesa tree's `src/rockchip/vcodec/vcodec_hevc_cabac.c` | The initValue tables are taken; the rest of the code was written by this project |
| The four VP8 probability tables of the reference decoder in RFC 6386 section 20 (`k_coeff_entropy_update_probs`, `k_default_coeff_probs`, `k_mv_entropy_update_probs`, `k_default_mv_probs`) | Google Inc. (copyright line of the source code attached to RFC 6386: "Copyright (c) 2010, 2011, Google Inc. All rights reserved.", "Use of this source code is governed by a BSD-style license"; the text is in [RFC 6386](https://www.rfc-editor.org/rfc/rfc6386) from section 20.1 on) | `VDV8_COEFF_UPDATE_PROBS`, `VDV8_DEFAULT_COEFF_PROBS`, `VDV8_MV_UPDATE_PROBS`, `VDV8_DEFAULT_MV_PROBS` in `mesa/tests/vdecprobe/vdecprobe_vp8_vectors.h` | Expanded unmodified in `[4][8][3][11]` and `[2][19]` order, with every value identical; the file header is marked `MIT AND BSD-3-Clause` |

## Apache-2.0

License text: `LICENSES/Apache-2.0.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| Khronos API headers | The Khronos Group Inc. | The Mesa tree's `include/` | Used when compiling the user-mode drivers; the Vulkan headers are `Apache-2.0 OR MIT` |
| Encoder tables from Rockchip MPP | Rockchip Electronics Co., Ltd. | The Mesa tree's `src/rockchip/venc/venc_tables_data.c`, `venc_jpeg_tables.c` | Extracted from MPP by a generator script with the values unchanged; the file headers state that they were modified by this project |
| `pl330dma` and `rk3xi2c` from Rockchip-Windows-Drivers | The upstream authors | `pl330dma\` and `rk3xi2c\` in the driver package (this project's patched versions, present only when their output directories are given at package time) | Shipped with the upstream `LICENSE.txt`. Both drivers are modified relative to upstream (Apache-2.0 section 4(b)): `pl330dma` accepts peripheral request numbers not smaller than the channel count, and `rk3xi2c` moves buffer access and the advancing of transfers into the DPC. The modified source is in the `rock5t` branch of the maintainer's fork [Meari-Prototype/Rockchip-Windows-Drivers](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t); the PR branches for the two changes are `pl330dma-request-numbers` and `rk3xi2c-dpc` |
| Shaders and SPIR-V assembly from VK-GL-CTS | The Khronos Group Inc., Google LLC, Samsung Electronics Co., Ltd., The Android Open Source Project (per-file copyright lines in each file header) | The parts derived from CTS (about 54 files) in the Mesa tree's `src/panfrost/vulkan/tests/poly_shaders/`, `src/panfrost/vulkan/tests/rt_spv/`, and `src/panfrost/vulkan/tests/godot_spv/cts_*_spv.h` | Shader source, or the SPIR-V assembled from it, taken from CTS cases (`vktClippingTests`, `vktSpvAsm16bitStorageTests`, `vktPipelineNoPositionTests`, `vktTransformFeedbackSimpleTests`, `vktRayQueryBuiltinTests`, and others) as input for conformance tests; the file headers keep the CTS copyright lines. The CTS NOTICE file is in the Mesa tree at `.github/licenses/VK-GL-CTS-NOTICE.txt` |
| SPIRV-Tools v2026.4 | Google LLC, The Khronos Group Inc., LunarG Inc., Valve Corporation, and others (per-file copyright lines) | The OpenCL implementation | Statically linked (`-Dspirv-tools=enabled`) to validate and optimize SPIR-V; upstream has no NOTICE file |

## Apache-2.0 WITH LLVM-exception and NCSA

License texts: `LICENSES/Apache-2.0.txt` plus the exception `LICENSES/LLVM-exception.txt`; LLVM's legacy license (University of Illinois/NCSA), `LICENSES/NCSA.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| LLVM 20.1.8 and Clang | The LLVM project contributors; for the legacy-license parts, "Copyright (c) 2003-2019 University of Illinois at Urbana-Champaign." (2007-2019 for Clang) | The OpenCL implementation | Statically linked (`-Dllvm=enabled -Dshared-llvm=disabled`) to compile OpenCL C; third-party code in LLVM under other licenses is marked in its directory or file header as described by LLVM's `LICENSE.TXT` |
| libclc (LLVM 20.1.8) | As above; for the legacy-license parts, "Copyright (c) 2011-2019 by the contributors listed in CREDITS.TXT" (dual-licensed under NCSA and MIT) | The OpenCL implementation | The precompiled SPIR-V library is compiled into the DLL (`-Dstatic-libclc=all`) |
| SPIRV-LLVM-Translator v20.1.18 | "Copyright (c) 2003-2014 University of Illinois at Urbana-Champaign." | The OpenCL implementation | Released under NCSA; statically linked to translate between LLVM IR and SPIR-V |

## BSL-1.0

License text: `LICENSES/BSL-1.0.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| Mesa's C11 threads implementation | yohhoy | The Mesa tree's `src/c11/impl/threads_win32.c` | Compiled into the user-mode drivers |

## Zlib

License text: `LICENSES/Zlib.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| zlib 1.3.1 | Jean-loup Gailly, Mark Adler | Fetched at build time according to the Mesa tree's `subprojects/zlib.wrap` | Statically linked into the user-mode drivers to compress the on-disk shader cache |

## LGPL-2.1-or-later

License text: `LICENSES/LGPL-2.1-or-later.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| Sampler feedback shaders from vkd3d-proton (`libs/vkd3d/shaders/` at commit `8293130ebe37`: six encode and decode shaders and two headers) | the vkd3d-proton project authors ("Copyright 2016-2024 the vkd3d-proton project authors (see the file AUTHORS for a complete list)") | The Mesa tree's `src/panfrost/d3d12/internal_shaders/sfb_common.glsl` and `sfb_*.comp` (6 files); the compiled SPIR-V is in `src/panfrost/d3d12/d3d12_internal_spirv.h` | Ported and rewritten (the changes are described in each file header), compiled to SPIR-V, and compiled into the D3D12 user-mode driver. The corresponding source (including this project's changes and the generator scripts) is public in the fork repository rk3588gpu-mesa, and the driver package's `build-info.txt` records the Mesa commit used; you may modify these shaders under that license and rebuild the driver with this repository's build scripts |

## MS-PL

License text: `LICENSES/MS-PL.txt`.

| Component | Copyright holder | Where | How it is used |
|---|---|---|---|
| IddSampleDriver from Windows-driver-samples | Microsoft Corporation | `idd/rk3588idd.cpp`, `idd/rk3588idd.inf` | The virtual display driver was derived from it by trimming and rewriting; these two files are released under MS-PL |

## Register values taken as hardware facts

The following values and write orders also appear in source files released under the GPL (the license is noted on each row). This project takes only the registers, the values written, the clock-rate parameters, and the order of the writes; it does not take code, comments, or program structure, and it does not use these values under the GPL. This project's position: these are parameters the vendor tuned for this hardware and does not publish in the chip manual, and a driver can make the hardware work as designed only by writing the same values, so they are treated as hardware facts that do not constitute a work. The source files that use them are still released under MIT (the parts taken from EDK2 under BSD-2-Clause-Patent, see above); the origins and copyright holders are listed here for checking.

This project uses these values in line with ordinary open-source practice and in good faith: it takes only the parameters and ordering the hardware needs in order to work, and does not copy passages of other people's code. If a copyright holder objects, please contact the maintainer of this project, and we will act on the objection.

| Values | Origin and copyright holder | Where | How it is used |
|---|---|---|---|
| The PMA initialization sequence (66 entries) and the 24 MHz reference clock configuration (73 entries) of the RK3588 USB and DP combo PHY | `rk_udphy_init_sequence` and `rk_udphy_24m_refclk_cfg` in Linux mainline `drivers/phy/rockchip/phy-rockchip-usbdp.c` (GPL-2.0-or-later); Rockchip Electronics Co., Ltd., Collabora Ltd. | `UsbcPhyInitSequence` and `UsbcPhyRefClock24M` in `usbc/phy_usbdp.c` | Written in the original order when the PHY is reinitialized, with every offset and value identical |
| The swing and pre-emphasis drive parameters for each link rate when the same PHY outputs DP (three tables, 10 entries each, 4 values per entry) | `rk3588_dp_tx_drv_ctrl_rbr_hbr_typec`, `rk3588_dp_tx_drv_ctrl_hbr2`, and `rk3588_dp_tx_drv_ctrl_hbr3` in the same file (GPL-2.0-or-later); copyright holders as above | `UsbcPhyDrive` in `usbc/phy_calc.h` | Looked up and written by link rate, swing level, and pre-emphasis level, with every value identical |
| The 72 rates and parameters (frequency, p, m, s, k) of the RK3588 CRU PLLs | `rk3588_pll_rates` in Linux mainline `drivers/clk/rockchip/clk-rk3588.c` (GPL-2.0); Rockchip Electronics Co. Ltd. | `RkgDispCalcV0pllRates` in `driver/dispout_calc.c` | Looked up when choosing the pixel clock for DP output, with every value identical |
| The 21 parameter sets of the HDMI PHY PLL (ROPLL) | 20 sets are taken from `ROPLL_TMDS_CONFIG` in EDK2 `PhyRockchipSamsungHdptxHdmi.c` (BSD-2-Clause-Patent, see above) and have the same values as the same rates in `rk_hdptx_tmds_ropll_cfg` in Linux `drivers/phy/rockchip/phy-rockchip-samsung-hdptx.c` (GPL-2.0-or-later); the 461.10125 MHz character rate set is taken from the latter; Rockchip Electronics Co., Ltd., Collabora Ltd., Linaro, Ltd. | The table in `driver/dispout_pll.c` and the 1080p60 set in `driver/dispout_hdptx.h`; the test golden values in `test/disp/test_vop.c` | Looked up by bit rate, and computed by formula when not found |
| The HDMI PHY lane initialization and shutdown sequences, and the APB reset pulses before power-up and at shutdown (registers, values written, and order) | `rk_hdptx_tmds_lane_init_seq`, `rk_hdptx_phy_disable`, and `rk_hdptx_pre_power_up` in the same Linux file (GPL-2.0-or-later); Rockchip Electronics Co., Ltd., Collabora Ltd. | The write plan in `driver/dispout_hdptx.h` | Written in the same order when either port is lit up or shut down |

## Non-open-source licenses

| Component | Copyright holder | Where | License |
|---|---|---|---|
| Arm Mali CSF firmware `mali_csffw.bin` | Arm Ltd. | `firmware/`; `wddm\` and `mcdm\` in the driver package | Arm's end-user license, text in `LICENSES/LicenseRef-Arm-Mali-CSF-Firmware.txt`. Redistribution must keep the copyright notice and include the license text; Arm's trademarks must not be used for promotion, and the firmware must not be reverse engineered |
| `D3D12Core.dll` from the Microsoft Agility SDK | Microsoft Corporation | Not in the repository. At package time it is taken from the `microsoft.direct3d.d3d12` nupkg and placed in `D3D12\` for each of the three architectures in the driver package, used only by `d3d12probe-agility.exe` | Microsoft Software License Terms; the nupkg's `LICENSE.txt` is placed in the same directory as the DLL |

- `D3D12Core.dll` is object code the Agility SDK allows to be distributed: the nupkg's `distributable files.txt` lists only `D3D12Core.dll`, `d3d12SDKLayers.dll`, and `d3dconfig.exe`. This project's driver package distributes it unmodified, without the debug layer, and ships the nupkg's `LICENSE.txt` in the same directory; use and redistribution are subject to the terms of that file.
