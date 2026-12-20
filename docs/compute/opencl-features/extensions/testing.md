# 扩展的测试

- 文档号：`CMP-FEAT-EXT`。

本文件写设备标识与子组这类扩展报告的验证记录：clinfo 在开发板上读出的扩展清单、OpenCL C 特性与 LUID，与期望逐项比对。报哪些、不报哪些及原因见 [README.md](README.md)；回归里 OpenCL 轮的步骤与 clprobe 的用法见 [回归的 OpenCL 轮与实际程序的测试](../../opencl-testing/apps/testing.md)。

## 判据

- clinfo 的扩展清单含 README"报什么"一节列出的各项，含 OpenCL C 特性 `__opencl_c_subgroups`。
- 清单不含 `cl_khr_fp64`、`cl_khr_subgroups`。清单含 `cl_khr_d3d11_sharing`：Windows 上缺省报，`RUSTICL_FEATURES=d3d11=0` 关掉。
- `CL_DEVICE_LUID_VALID_KHR` 为真，`CL_DEVICE_LUID_KHR` 与 `kmtprobe enum` 报的 GPU 适配器 LUID 相同。

## 开发板判据

子组运算的执行由 OpenCL CTS 的 `Subgroups` 组判，写成同目录 [board-checks.psd1](board-checks.psd1) 的切片 `cts-subgroups`。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `cts-subgroups` | CTS 快速清单的 `Subgroups` 一组（`subgroups\test_subgroups.exe`，全组），用驱动包 `wddm\` 里 ARM64 的 rusticl | `clprobe -icd` 读出的设备扩展含 `cl_khr_subgroup_shuffle` 与 `cl_khr_subgroup_shuffle_relative`、不含 `cl_khr_subgroups`；运行脚本按 driver version 选中 `rusticl` 平台、退出码 0；末行 `RESULT groups=1 … fail=0 … crash=0 timeout=0`；`sub_group_info_core`、`work_item_functions_core`、`subgroup_functions_core`、`barrier_functions_core`、`subgroup_functions_shuffle`、`subgroup_functions_shuffle_relative` 六项 `Pass`，没有一项 `Fail`、`Crash`、`Timeout`；内核日志干净 |

- 平台按驱动名选，不按序号：先以 `clprobe -icd` 直接载入包里的实体，取设备 `driver version` 里的提交号交给 `tools/cts/run-opencl-cts.ps1` 的 `-ExpectDriver`，运行脚本再从 `clprobe -loader` 列出的平台里选 driver version 含这个提交号的那一个（见[一致性测试的参考 › 平台怎么选](../../opencl-testing/cts/reference.md#平台怎么选)）。
- 组的结果记 `NotSupported`，不是 `Pass`：`*_ext` 各项只在设备报 `cl_khr_subgroups` 时运行，ballot、vote、clustered_reduce 等扩展设备不报，各项自己跳过；运行脚本取子测试里最差的一条，跳过不算失败。该运行的六项因此逐项点名。
- CTS 产物与 `run-opencl-cts.ps1` 不在驱动包里，运行前先拷到板上 `C:\cts` 下（[一致性测试的测试 › 开发板上的测试](../../opencl-testing/cts/testing.md#开发板上的测试)）；没拷时切片记 SKIP。

## 判据汇总

本表列出本模块的源码范围与开发板判据切片：`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module CMP-FEAT-EXT[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行取 README"代码位置"表里只装本模块取值与判定的三个头文件与三个主机单测；其余几个文件（`pan_compute_caps.h`、`pan_screen.c`、`pan_cmdstream.c`、`pan_context.c` 与 rusticl 的 `core/device.rs`、`api/device.rs`）另装着别的模块的代码，写进 `源码` 行会让别的模块的改动把本模块的读数判旧，因此不写进。判据文件的 `Paths` 照"代码位置"表列全，改动这些文件时切片同样入选。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/drivers/panfrost/pan_device_id.h`、`mesa:src/gallium/drivers/panfrost/pan_subgroup_caps.h`、`mesa:src/gallium/drivers/panfrost/pan_tex2d_from_buf.h`、`mesa:src/gallium/drivers/panfrost/pan_device_id_test.c`、`mesa:src/gallium/drivers/panfrost/pan_subgroup_caps_test.c`、`mesa:src/gallium/drivers/panfrost/pan_tex2d_from_buf_test.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites pan-gallium` | `^meson test 退出码 0` |
| `subgroups` | 切片 | `CMP-FEAT-EXT:cts-subgroups` | — |

`unit` 一行跑 `pan-gallium` 套件：三个主机单测 `pan_device_id`、`pan_subgroup_caps`、`pan_tex2d_from_buf` 都登记在这个套件里（`src/gallium/drivers/panfrost/meson.build`），用例见 [README.md](README.md) 的"测试"一节。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-30 | 开发板，0.0.1030.140，ARM64 与 x64 | 平台恰好 1 个（`rusticl`），设备 `Mali-G610 MC4 (Panfrost)`；目标扩展都在，有 `__opencl_c_subgroups`；没有 `cl_khr_fp64`、`cl_khr_subgroups`、`cl_khr_d3d11_sharing`；`Device LUID ba55-440000000000`、`Valid Device LUID Yes`，与 `kmtprobe enum` 的 `luid=0x00000000004455BA` 相同。两个架构只有 `Device ID (this run)` 一行不同 |
