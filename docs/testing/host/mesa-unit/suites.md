# mesa 单测的套件与按改动选套件

- 文档号：`TST-HOST-MESA`。

本文说明 mesa 树中本项目登记的单测分在哪些 meson 套件（suite），改了哪些目录、文件时只需构建与运行哪些套件，`mesa\build.ps1 -Test -Suites` 怎样只构建选中的测试，以及 `tools\ci\host-ci.py` 另按组件选套件的规则。适用于带单测的 x64 与 x86 构建目录（`mesa\build.ps1 -D3d12 -Arch x64|x86`）。

## 套件

每个单测保留原来的套件（`d3d12`、`panfrost`、`d3d10umd`），另加一个按被测代码划分的模块套件。原来的套件名仍然可用，结果与以前相同。

| 套件 | 内容 | 登记位置 |
|---|---|---|
| `d3d12-<中模块>` | D3D12 用户态驱动的单测，按测试名的文档号取中模块，例如 `D12-CMD-*` 进 `d3d12-cmd`、`D12-TEX-*` 进 `d3d12-tex` | `src/panfrost/d3d12/tests/meson.build` |
| `d3d12-video` | D3D12 视频的单测（测试名多为 `VID-D12V-*`，`d3d12_vp_hw_test` 为 `VID-D11V-RGA (vp hw)`） | 同上 |
| `d3d12` | 以上 `d3d12-<中模块>` 与 `d3d12-video` 的并集（原有套件），另含只带 `d3d12` 的程序如 `dxil_buffer_test` | 同上、`src/microsoft/compiler/meson.build` |
| `kmod` | `src/panfrost/lib/kmod/` 的单测（WDDM 传输、kmod 设备、栅栏、驻留、视频提交） | `src/panfrost/lib/kmod/meson.build` |
| `d3d10umd-d3d9` | D3D 用户态驱动的 D3D9 一侧（`D3D9*_test.c`、`D3D9*_test.cpp`，不含视频） | `src/panfrost/lib/kmod/meson.build`、`src/gallium/frontends/d3d10umd/meson.build` |
| `d3d10umd-video` | D3D 用户态驱动的视频一侧（`Video*`、`D3D9Video*`） | 同上 |
| `d3d10umd-shader` | DXBC 到 TGSI、NIR 的着色器翻译（`ShaderTGSI`、`ShaderSM5`、`tgsi_to_nir_txd`） | 同上 |
| `d3d10umd-common` | D3D9 与 D3D11 两侧共用的日志、开关与共享资源（`Debug`、`UmdPolicy`、`SharedDesc`、`SharedSync`） | 同上 |
| `d3d10umd-d3d11` | D3D 用户态驱动其余的 D3D10/11 策略与呈现单测 | 同上 |
| `d3d10umd` | 以上五个 `d3d10umd-*` 的并集，另含只带 `d3d10umd` 的 `d3d10umd_stereo_primary` | 同上 |
| `pan-gallium` | `src/gallium/drivers/panfrost/` 的单测 | `src/gallium/drivers/panfrost/meson.build`、`src/panfrost/lib/kmod/meson.build` |
| `panvk` | `src/panfrost/vulkan/` 的单测 | `src/panfrost/vulkan/tests/meson.build`（`panvk symbols check` 在 `src/panfrost/vulkan/meson.build`） |
| `offline-compile` | 离线着色器编译：在不连适配器的离线传输（`lib/kmod/pan_wddm_offline.h`）上建 PanVK 设备，经建管线入口把计算、图形（含几何着色器）、网格、光线追踪四类真实样本管线编成 Valhall 二进制，核对不触发断言、每个阶段编出非空的二进制、拆设备后离线传输上没有未归还的分配。四类各登记一项（`offline_compile_compute`、`offline_compile_graphics`、`offline_compile_mesh`、`offline_compile_raytracing`），只带这一个套件名，`panvk` 与 `panfrost` 都不含它 | `src/panfrost/vulkan/tests/meson.build`（离线设备的依赖 `panvk_offline_compile_deps` 在 `src/panfrost/vulkan/meson.build`） |
| `rkiep2`、`rkvcore`、`rkvcodec`、`rkvenc`、`rkrga3` | IEP2 写表与会话、视频公共层、解码寄存器库、编码写表库、RGA3 库的单测 | `src/rockchip/*/meson.build` |
| `amd`、`asahi`、`broadcom`、`compiler`、`d3d10`、`egl`、`etnaviv`、`format`、`freedreno`、`gallium`、`gbm`、`glapi`、`glcpp`、`glsl`、`glx`、`imagination`、`intel`、`llvmpipe`、`mda`、`mesa`、`nir`、`nouveau`、`r600`、`rs`、`rusticl`、`spirv`、`st_mesa`、`util`、`util-win32-crt`、`virgl`、`vulkan`、`wgl`、`zink`、`panfrost` | 上游 mesa 与子项目自带的测试；`panfrost` 另含本项目早期登记在 kmod 目录的测试 | 各目录的 `meson.build` |

`offline-compile` 的测试源是 `src/panfrost/vulkan/tests/panvk_offline_compile_test.c`。样本取自 DirectX-Graphics-Samples（MIT 许可）的 HLSL，经 dxc 转成 SPIR-V，再由本仓库的 `mesa/tests/tools/spv2h.py` 生成 `tests/offline_compile/` 下的头文件；来源文件、dxc 版本与命令写在测试源文件开头。九份头文件与测试源文件开头写着上游的版权行 `Copyright (c) 2015 Microsoft` 与 `SPDX-License-Identifier: MIT`，`spv2h.py` 不生成这两行，重新生成头文件后要补回。只在 x64 主机、`panthor-win` 打开的构建目录里登记。离线设备的参数固定，四类管线要的扩展与特性都应报出；物理设备不报其中某项时，该项写一行 `FAIL <管线> (...): unsupported, ...`（管线、阶段、缺的项与物理设备名）并以 1 退出，meson 判失败，不记为跳过。

`src/gallium/frontends/d3d10umd/meson.build` 中登记的单测（`d3d10umd_shader`、`d3d10umd_shader_sm5`、`d3d10umd_d3d9_*`、`d3d10umd_video_core`、`d3d10umd_d3d9_video_*`、`d3d10umd_debug` 等，含 `d3d10umd_d3d9_nine_shader`）只在处理这个前端的构建目录（`-Dgallium-d3d10umd=true`）中编译。除 `d3d10umd_stereo_primary` 只要求 `with_gallium_panfrost` 且主机为 x86_64、不受 `build-tests` 约束外，其余都在 `with_tests and with_gallium_panfrost` 之内，因此还要求 `-Dbuild-tests=true` 且 `gallium-drivers` 含 `panfrost`。`mesa\build.ps1 -D3d10umd` 不满足这些条件：它固定写 `-Dgallium-drivers=softpipe`、`-Dbuild-tests=false`（`mesa\build.ps1` 第 434、438 行），这种目录编不出这些测试。要编它们用 `mesa\build.ps1 -Tests -Arch x64`（缺省目录 `mesa\build\tests-x64`）：这一档写 `-Dgallium-drivers=panfrost,softpipe`、`-Dgallium-d3d10umd=true`、`-Dbuild-tests=true`，编完直接跑 `meson test`（`-Suites` 只编选中测试的依赖）。主机 CI（`tools\ci\host-ci.py`）的 mesa 一项把 `d3d10umd` 与 `pan-gallium` 两个套件交给这一档（`TESTS_SUITES`），其余套件仍在 `-D3d12` 的目录里跑。`b-d12-x64` 的 `gallium-drivers` 为空、`h-d3d-x64` 的 `build-tests` 为 `false`，都编不出 `d3d10umd_d3d9_nine_shader`；`-Tests` 那一档两项都满足，编得出；`-D3d12` 构建目录没有这些测试。

## 改动的目录与要运行的套件

| 改动 | 运行的套件 |
|---|---|
| `src/panfrost/d3d12/tests/` 中的单个测试文件 | 该文件所在的 `d3d12-<中模块>`，见下面"D3D12 测试文件与套件"一表 |
| `src/panfrost/d3d12/d3d12_<名称>.c` | `tests/d3d12_<名称>_test.c` 或 `tests/d3d12_<名称>_rules_test.c` 所在的套件；找不到同名测试时运行 `d3d12` |
| `src/panfrost/d3d12/` 中多个中模块共用的文件：`d3d12_device.*`、`d3d12_adapter.*`、`d3d12_log.*`、`d3d12_ddi*.c`、被多数文件包含的头文件、`tests/d3d12_fake_*`、`meson.build` | `d3d12` |
| `src/panfrost/d3d12/d3d12_*_panvk.c`、`src/panfrost/vulkan/panvk_d3d12*` | `d3d12-pvk` 与该文件所属中模块的套件 |
| `src/panfrost/d3d12/d3d12_video_*` | `d3d12-video` |
| `src/panfrost/lib/kmod/` | `kmod`；改了 D3D12 用到的 kmod 接口（队列、栅栏、驻留）时另加 `d3d12-que`、`d3d12-mem`、`d3d12-pvk` |
| `src/gallium/frontends/d3d10umd/video/` | `d3d10umd-video`、`rkvcore` |
| `src/gallium/frontends/d3d10umd/d3d9/` | `d3d10umd-d3d9` |
| `src/gallium/frontends/d3d10umd/` 根目录与 `d3d11/` 的 `Shader*` | `d3d10umd-shader`（在 `-Dgallium-d3d10umd=true -Dbuild-tests=true` 且 `gallium-drivers` 含 `panfrost` 的构建目录中运行） |
| `src/gallium/frontends/d3d10umd/` 根目录的 `Debug` 与 `common/` 的 `UmdPolicy`、`SharedDesc`、`SharedSync` | `d3d10umd` |
| `src/gallium/frontends/d3d10umd/` 的其余文件 | `d3d10umd-d3d11` |
| `src/rockchip/vcore/` | `rkvcore`、`d3d10umd-video`、`d3d12-video` |
| `src/rockchip/iep2/` | `rkiep2` |
| `src/rockchip/vcodec/`、`venc/`、`rga3/` | 各自的 `rkvcodec`、`rkvenc`、`rkrga3`，再加 `rkvcore` |
| `src/gallium/drivers/panfrost/` | `pan-gallium` |
| `src/panfrost/vulkan/`（`panvk_d3d12*` 以外） | `panvk`；改到建管线或着色器编译的路径时另加 `offline-compile` |
| 主仓库 `driver/` 的共享契约头 | `kmod`、`d3d12`、`rkvcore` |

## D3D12 测试文件与套件

| 套件 | 测试文件（`src/panfrost/d3d12/tests/`） |
|---|---|
| `d3d12-adv` | `d3d12_cmd_rays_test.c`、`d3d12_cmd_rtas_test.c`、`d3d12_feedback_rules_test.c`、`d3d12_rt_rules_test.c`、`d3d12_rt_state_object_test.c`、`d3d12_rtso_rules_test.c` |
| `d3d12-bind` | `d3d12_buffer_view_test.c`、`d3d12_cmd_root_test.c`、`d3d12_descriptor_copy_test.c`、`d3d12_descriptor_heap_rules_test.c`、`d3d12_descriptor_heap_test.c`、`d3d12_root_signature_test.c`、`d3d12_vX_views_test.c` |
| `d3d12-cach` | `d3d12_asd_test.c`、`d3d12_cache_rules_test.c`、`d3d12_compile_device_test.c`、`d3d12_offline_kmod_test.c`、`d3d12_pipeline_library_test.c`、`d3d12_plugin_e2e_test.c`、`d3d12_plugin_test.c`、`d3d12_shader_cache_test.c` |
| `d3d12-cmd` | `d3d12_barrier_rules_test.c`、`d3d12_cmd_clear_test.c`、`d3d12_cmd_copy_test.c`、`d3d12_cmd_dispatch_test.c`、`d3d12_cmd_list_test.c`、`d3d12_cmd_pool_test.c`、`d3d12_cmd_rules_test.c`、`d3d12_indirect_test.c`、`d3d12_internal_shader_test.c`、`d3d12_query_heap_test.c`、`d3d12_uav_clear_rules_test.c` |
| `d3d12-draw` | `d3d12_cmd_bundle_test.c`、`d3d12_cmd_draw_test.c`、`d3d12_cmd_tcopy_test.c`、`d3d12_draw_rules_test.c`、`d3d12_tcopy_rules_test.c` |
| `d3d12-dxil` | `d3d12_dxil_bindings_test.c`、`d3d12_dxil_board_test.c`、`d3d12_dxil_program_test.c`、`d3d12_dxil_spirv_smoke_test.c`、`d3d12_pipeline_test.c`、`d3d12_shader_compile_test.c`、`d3d12_shader_dxil_test.c`、`d3d12_shader_test.c` |
| `d3d12-gsh` | `d3d12_dxbc_container_test.c`、`d3d12_dxbc_program_test.c`、`d3d12_dxbc_signature_test.c`、`d3d12_element_layout_test.c`、`d3d12_gfx_shader_compile_test.c`、`d3d12_shader_dxbc_test.c`、`d3d12_shader_link_test.c` |
| `d3d12-gts` | `d3d12_so_rules_test.c`、`d3d12_tess_rules_test.c` |
| `d3d12-intg` | `d3d12_removed_rules_test.c`、`d3d12_shader_comment_test.c` |
| `d3d12-load` | `d3d12_adapter_test.c`、`d3d12_background_test.c`、`d3d12_caps_test.c`、`d3d12_ddi_bypass_test.cpp`、`d3d12_ddi_stubs_test.cpp`、`d3d12_ddi_tables_test.c`、`d3d12_device_test.c`、`d3d12_ext_features_test.c`、`d3d12_fl_rules_test.c`、`d3d12_fsc_rules_test.c`、`d3d12_log_test.c`、`d3d12_pipeline_trace_test.c`、`d3d12_policy_test.c`、`d3d12_versions_test.c` |
| `d3d12-mem` | `d3d12_heap_rules_test.c`、`d3d12_heap_test.c`、`d3d12_residency_test.c`、`d3d12_residency_video_test.c`、`d3d12_resource_rules_test.c`、`d3d12_resource_test.c`、`d3d12_va_map_test.c` |
| `d3d12-pres` | `d3d12_dflip_rules_test.c`、`d3d12_displayable_test.c`、`d3d12_dxgi_test.c`、`d3d12_present_blt_test.c`、`d3d12_present_rules_test.c`、`d3d12_present_test.c` |
| `d3d12-pso` | `d3d12_blend_vk_test.c`、`d3d12_depth_stencil_vk_test.c`、`d3d12_pipeline_gfx_test.c`、`d3d12_rasterizer_vk_test.c`、`d3d12_state_objects_test.c` |
| `d3d12-pvk` | `d3d12_arch_test.c`、`d3d12_panvk_device_test.c` 与它编入的 `d3d12_*_panvk_cases.c`、`d3d12_panvk_api_test.c`、`d3d12_panvk_api_test.cpp`、`d3d12_panvk_api_coverage.py` |
| `d3d12-qry` | `d3d12_cmd_predicate_test.c`、`d3d12_query_rules_test.c` |
| `d3d12-que` | `d3d12_fence_test.c`、`d3d12_queue_rules_test.c`、`d3d12_queue_test.c` |
| `d3d12-rt` | `d3d12_cmd_pass_test.c`、`d3d12_cmd_resolve_test.c`、`d3d12_cmd_rt_test.c`、`d3d12_resolve_rules_test.c` |
| `d3d12-shr` | `d3d12_shared_rules_test.c`、`d3d12_shared_test.c` |
| `d3d12-sm6` | `d3d12_sm_rules_test.c` |
| `d3d12-test` | `d3d12_walk_test.c` |
| `d3d12-tex` | `d3d12_format_support_test.c`、`d3d12_format_test.c`、`d3d12_layout_rules_test.c`、`d3d12_sampler_rules_test.c`、`d3d12_sampler_test.c`、`d3d12_texture_rules_test.c`、`d3d12_texture_test.c`、`d3d12_texture_view_rules_test.c`、`d3d12_texture_view_test.c`、`d3d12_vX_sampler_test.c` |
| `d3d12-tile` | `d3d12_cmd_tile_copy_test.c`、`d3d12_nir_lower_tiled_test.c`、`d3d12_reserved_test.c`、`d3d12_tile_map_test.c`、`d3d12_tile_residency_test.c`、`d3d12_tile_rules_test.c` |
| `d3d12-video` | `d3d12_video_aux_test.c`、`d3d12_video_caps_test.c`、`d3d12_video_ddi_ver_test.c`、`d3d12_video_dec_post_rules_test.c`、`d3d12_video_dec_rules_test.c`、`d3d12_video_dec_test.c`、`d3d12_video_deferred_test.c`、`d3d12_video_enc_e2e_test.c`、`d3d12_video_enc_exec_test.c`、`d3d12_video_enc_test.c`、`d3d12_video_exec_test.c`、`d3d12_video_facts_test.c`、`d3d12_video_list_test.c`、`d3d12_video_lut_rules_test.c`、`d3d12_video_queue_rules_test.c`、`d3d12_video_vp_rules_test.c`、`d3d12_video_vp_test.c`、`d3d12_vp_hw_test.c` |
| `d3d12-x12` | `d3d12_cmd_ebar_test.c`、`d3d12_cmd_rpass_test.c`、`d3d12_ebar_rules_test.c`、`d3d12_rpass_rules_test.c`、`d3d12_vinst_rules_test.c` |

- 表中的对应关系可以从构建目录核对：`meson-info\intro-tests.json` 每个测试的 `suite` 与 `depends`，`depends` 里的目标在 `meson-info\intro-targets.json` 的 `target_sources` 中列出源文件。
- 表里其余路径都相对 `src/panfrost/d3d12/tests/`。两个程序不在这个目录：`pan_present_kit_test.c` 在 `src/panfrost/lib/kmod/`，同时登记在 `panfrost`、`d3d10umd`、`d3d10umd-d3d11`、`d3d12` 与 `d3d12-pres`；`dxil_buffer_test.c` 在 `src/microsoft/compiler/`，只登记在 `d3d12`。

## `host-ci.py` 选的套件

`tools/ci/host-ci.py` 的 mesa 一项另有一份组件到套件的对应 `COMPONENT_SUITES`，与上面"改动的目录与要运行的套件"一表分开维护，输入与粒度都不同。选测的其余规则见[电脑上的测试 › 按改动选测](../README.md#按改动选测)。

- 输入是本仓库里的改动：`mesa/` 下的文件（`mesa/tests/out/` 除外）、`tools/pkg/abi-headers.txt` 与其中列出的契约头。mesa 源码树（`mesa\src\mesa-*`）不入库，树里的改动不进 `host-ci.py` 的改动集；上表按 mesa 树里的路径写，在 mesa 树上改动时按它手工选套件。
- 改动文件按 `tools/build.ps1` 的组件表映射成组件，再按下表换成套件，取并集：

| 组件 | 套件 |
|---|---|
| `umd-d3d` | `d3d10umd`、`kmod`、`rkvcore` |
| `umd-d3d12` | `d3d12`、`kmod`、`rkvcore`、`offline-compile` |
| `umd-vk-gl` | `panvk`、`offline-compile`、`pan-gallium`、`kmod` |
| `umd-cl` | `pan-gallium`、`kmod` |
| `hmft` | `rkvcore`、`rkvenc`、`d3d12-video` |

- 组件表里 `mesa/winshim`、`mesa/cross`、`mesa/pregen`、`mesa/tools`、`tools/pkg/abi-headers.txt` 与契约头同属上表五个组件，改其中任一文件即运行五个组件的并集：`d3d10umd`、`kmod`、`rkvcore`、`d3d12`、`offline-compile`、`panvk`、`pan-gallium`、`rkvenc`、`d3d12-video`。`mesa/cross/` 下的机器文件例外：按整个文件名查，只有用于 D3D12 档 x64 构建的 `win-x64-clangcl.ini` 选中这一项（x64 是本机档，`mesa\build.ps1` 不给构建机文件），例如 `aarch64-clangcl.txt` 只选多架构编译的 ARM64 各项，排查用的 `aarch64-clangcl-fpoff.txt`、`aarch64-clangcl-zfill.txt` 不选任何项。构建目录已配置时，只改机器文件不运行这一项（记 `SKIP`，终端另写一行 `NOTE` 写出要做的事）：meson 每次重新生成都重读机器文件，但编译器、链接器与已经找到的依赖沿用第一次配置的结果，`[built-in options]` 只在第一次配置时取，增量构建编不进这几类改动（哪些项生效见[电脑上的测试 › 按改动选测](../README.md#按改动选测)），`host-ci.py` 又分不出改的是哪一项。`mesa/build.ps1` 属于 `umd-d3d12`、`umd-vk-gl`、`hmft`。`mesa/tests/` 属于 `probes`，表中没有它的套件：只写一条说明，不运行 meson。
- 运行的命令是 `mesa\build.ps1 -D3d12 -Arch x64 -Src <源码树> -BuildDir <构建目录> -Test -Suites <套件>`，即后面"只构建与运行选中的套件"一节的路径；构建目录未配置（没有 `build.ninja`）时另传 `-DriverDir <仓库>\driver`，由脚本按本工作树的契约头新配置。主工作树缺省用 `mesa\src\mesa-26.0.8` 与 `mesa\build\d3d12-x64`；可用 `--mesa-src` 与 `--mesa-build` 更换目录，目录不存在时这一项失败并写明路径。`--asan` 对这一项不起作用。
- 已配置的构建目录先只读核对归属：存的源码目录、契约头、预编译产物与头替身目录、登记的机器文件不全属于本工作树时，这一项记 `SKIP` 并写明哪一项指向哪里与改法，不改写、不编译，规则同[电脑上的测试 › 按改动选测](../README.md#按改动选测)中多架构编译的"构建目录的归属"。全属于本工作树时不传 `-DriverDir`。

与上表的差别：

- 粒度粗：`umd-d3d12` 运行整个 `d3d12`，不按 `d3d12-<中模块>` 细分；`umd-d3d` 运行 `d3d10umd` 的并集。
- `offline-compile` 由 `umd-vk-gl` 与 `umd-d3d12` 的改动触发：这两个组件的产物（`vulkan_panfrost.dll`，与静态链接 PanVK 的 `rk3588gpu_umd12.dll`）都经 PanVK 的建管线入口编译着色器。`--suite panvk` 不含它，因此在表中单列。
- 只用 `-D3d12 -Arch x64` 的构建目录：`d3d10umd-shader` 的测试不在这个目录里编译；x86 与 `-D3d10umd` 的构建目录不运行 meson 测试，它们只由 `host-ci.py` 的多架构编译（`arch`）一项增量编译驱动产物，见[电脑上的测试 › 按改动选测](../README.md#按改动选测)。
- 不会选中 `rkiep2`、`rkvcodec`、`rkrga3`、`panfrost` 与上游套件。改到这些单测覆盖的代码时，按上表手工运行。
- 上表"主仓库 `driver/` 的共享契约头"一行写 `kmod`、`d3d12`、`rkvcore`；`host-ci.py` 对契约头运行五个组件的并集，范围更大。

## 只构建与运行选中的套件

在仓库根目录运行，`-Suites` 取逗号分隔的套件名：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -DriverDir <仓库>\driver -Test -Suites d3d12-cmd,kmod
```

- `-DriverDir` 与构建目录存的值不同时，`mesa\build.ps1` 会改写这个目录的配置。目录由别的工作树配置时不手工这样运行，由配置它的那个工作树重新配置。

- 给了 `-Test -Suites`、没有给 `-Target` 时，脚本不编译整个构建目录，输出一行 `== meson compile skipped: -Suites selects the tests, meson test builds what they need`，然后在构建名额内依次：
  1. 运行 `ninja -C <构建目录> build.ninja`，`meson.build` 有改动时重新生成构建文件与 `meson-info\` 下的内省文件。
  2. 从 `intro-tests.json` 选出套件匹配的测试，把它们 `depends` 中的目标经 `intro-targets.json` 换成输出路径，交给 ninja 编译；`depends` 里有 `intro-targets.json` 查不到的目标 id 时停止并写出测试名与 id（`meson test` 自身遇到这种 id 同样中止）。输出一行 `== ninja (<架构>)：<n> 个测试依赖的 <m> 个目标`。
  3. 释放名额，再以 `--no-rebuild` 运行选中的测试。
- 套件名的匹配规则与 `meson test --suite` 相同：`名` 匹配项目名或套件名，`:套件` 只匹配套件名，`项目:套件` 两者都要相同。一个测试都没有选中时，脚本停止并写出给的套件名。
- 这条路径不更新驱动产物：不核对 DLL，不写 `mesa\out\` 与 `source.txt`。需要产物时不带 `-Suites`。
- 改了公共库（`libd3d12umd_fe`、PanVK、kmod）时，整编会重新链接全部单测程序（实测改一个前端源文件：111 个程序，约 93 s）；只选套件时只链接选中套件的程序。
- 新建的 `-Dgallium-d3d10umd=true -Dbuild-tests=true` 构建目录，第一次 `meson test --suite` 之前先运行 `ninja -C <构建目录> src/git_sha1.h`。`panfrost` 的 `pan_screen.c` 与 `pan_disk_cache.c` 包含生成的 `git_sha1.h`，而 `libpanfrost` 的源列表里没有 `src/meson.build` 的 `sha1_h` 目标，测试程序经 `depends` 也取不到它；只编选中的测试时这两个文件报 `git_sha1.h file not found`。`sha1_h` 在 `src/meson.build` 里带 `build_by_default : true`，整编按默认目标会生成它，所以只有新建目录后第一次按套件构建会遇到。`mesa\build.ps1 -Test -Suites` 走同一条只编测试依赖的路径，同样要先运行这一条。
- 不带 `-Suites` 的 `-Test` 照旧先整编（`== meson compile (<架构>)`），再运行全部测试；给了 `-Target` 时只编列出的目标再运行。

## 耗时的来源

- 每个链接 PanVK 的 D3D12 单测程序约 27 MB（`/WHOLEARCHIVE` 带入整个 Vulkan 运行时），单个链接约 3 s。
- 测试在构建名额之外运行。同机的其它构建占满处理器时，同一批测试比空闲时慢约 15～40 倍：例如 `rkvcodec_regs` 由 0.27 s 变为 4.0 s，`u_format_test` 由 0.73 s 变为 13.7 s，`nir_tests`（约 5900 项 gtest，输出约 0.9 MB）由 1.8 s 变为超过上游给它的 60 s 超时。`mesa\build.ps1 -Test` 因此给 `meson test` 加 `--timeout-multiplier 3`；直接调 `meson test` 时在负载高的电脑上同样加这一项。
- 超时只反映运行那一刻的机器负载：x86 的 `nir_tests` 单独运行约 2 s（`meson test` 单项 1.4 s，直接运行写文件 4.1 s），本机处理器占满时整组 8 进程运行仍是 1.6～2.2 s，整组 164 项 46～67 s；同一个测试在另一次整组运行里实测到 199 s 超时。x86 本身不比 x64 慢（x64 单项 1.4 s）。降低并行进程数或给某个套件单独的倍数都不能排除同机其它构建的影响，因此 `mesa\build.ps1 -Test` 在整组只有超时、没有失败时，把超时的几项按 1 个进程单独再运行一次，以再次运行的结果为准（[testing.md](testing.md) 的"在电脑上运行"）。
- `D12-PVK-DEV`（`d3d12_panvk_device_test`）在 `meson.build` 中的超时是 60 s，配 `--timeout-multiplier 3` 实际上限 180 s：它在内部逻辑设备上运行队列、绑定、命令、纹理与绘制五组用例，空闲时约 1.5 s，负载高时实测 42～82 s，超过 meson 缺省的 30 s。
- 不需要运行上游的测试套件（`util`、`compiler`、`nir`、`format` 等）验证本项目的改动；其中 `util_tests` 单个约 10～20 s（x86 约 63 s）。
