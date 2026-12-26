---
id: TST-HOST-MESA
title: mesa 单元测试
paths:
  - mesa/build.ps1
  - mesa:src/panfrost/lib/kmod/meson.build
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/gallium/drivers/panfrost/pan_compute_caps_test.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_offer_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/RotateIdentity_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/SharedSync_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test_priv.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyPresent_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyResource_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/PresentKitNir_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/drivers/panfrost/pan_bo_cache_test.c
  - mesa:src/gallium/drivers/panfrost/pan_device_id_test.c
  - mesa:src/gallium/drivers/panfrost/pan_resource_ext_mem_win32_test.c
  - mesa:src/gallium/drivers/panfrost/pan_subgroup_caps_test.c
  - mesa:src/util/meson.build
  - mesa:src/compiler/nir/meson.build
  - mesa:src/compiler/spirv/meson.build
  - mesa:src/panfrost/shared/meson.build
  - mesa:src/panfrost/lib/meson.build
  - mesa:src/panfrost/genxml/meson.build
  - mesa:src/panfrost/vulkan/meson.build
  - mesa:src/panfrost/vulkan/tests/meson.build
  - mesa/tests/mesa-unit-tests.json
  - mesa/tests/tools/gen-unit-tests.py
  - mesa/tests/package-tests.ps1
  - tools/run-mesa-tests.ps1
---
# mesa 单元测试

在电脑上构建 x64 与 x86 版 mesa，用 meson 运行单元测试。测试覆盖本项目改过的 kmod Windows 后端与 D3D10 驱动前端。上游 mesa 的公共库测试也一起运行。

## 职责

- 运行全部测试，或按 suite 过滤，只运行指定的几个。命令、判据与测试清单见 [testing.md](testing.md)。
- 套件的划分、改了哪些文件运行哪些套件、`-Suites` 怎样只构建选中的测试，见 [suites.md](suites.md)。
- 判据固定为汇总行 `Fail: 0` 加脚本退出码 0。明细留在构建目录的日志里。
- 每个测试覆盖什么，写在被测模块的测试文档里。本目录只记测试名与链接。

## 边界

- 只在电脑上运行。测试不需要 GPU、内核驱动和显示器，涉及内核调用的测试用假的运行时回调表。
- 不运行 ARM64 产物。`mesa/build.ps1` 在 `-Arch arm64` 下拒绝 `-Test`，因为交叉档的测试不能在本机执行。
- 不测呈现、交换链、设备丢失恢复这类运行时行为。它们在开发板上测，见[开发板测试](../../board/README.md)。
- 不测 D3D 用户态驱动 DLL 的加载与注册。那部分见[安装与发布](../../../install/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/build.ps1` | 构建与运行测试：`-Arch x64` 或 `x86`、`-Test`、`-Suites` |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/meson.build` | 本项目 kmod、D3D 用户态驱动与 gallium panfrost 各测试的注册，注册条件与 suite 都在这里；D3D12 用户态驱动的单测注册在 `src/panfrost/d3d12/tests/meson.build`（由父级 `src/panfrost/d3d12/meson.build` `subdir('tests')` 引入） |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/` | 13 个测试源文件：`pan_wddm_*_test.c`、`pan_compute_caps_test.c`、`pan_resource_offer_test.c` |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/` | 测试源文件 `*_test.cpp`（例如 `RotateIdentity_test.cpp`、`SharedSync_test.cpp`、`UmdPolicy_test.cpp` 及拆分后的 `UmdPolicyCaps_test.cpp`、`UmdPolicyPresent_test.cpp`、`UmdPolicyResource_test.cpp` 和私有头 `UmdPolicy_test_priv.h`）与 `PresentKitNir_test.c`；`ShaderTGSI_test.c` 与 `ShaderSM5_test.c` 只在带 panfrost 的测试档运行 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/` | 4 个测试源文件：`pan_bo_cache_test.c`、`pan_device_id_test.c`、`pan_resource_ext_mem_win32_test.c`、`pan_subgroup_caps_test.c` |
| `mesa/src/mesa-26.0.8/src/util/meson.build`、`src/compiler/nir/meson.build`、`src/compiler/spirv/meson.build`、`src/panfrost/shared/meson.build`、`src/panfrost/lib/meson.build`、`src/panfrost/genxml/meson.build`、`src/panfrost/vulkan/meson.build`、`src/panfrost/vulkan/tests/meson.build` | 上游与本项目测试的注册（PanVK 的主机单测与离线着色器编译登记在 `src/panfrost/vulkan/tests/meson.build`，父级只留 `panvk symbols check`） |
| `mesa/tests/mesa-unit-tests.json`、`mesa/tests/tools/gen-unit-tests.py`、`mesa/tests/package-tests.ps1`、`tools/run-mesa-tests.ps1` | 开发板上运行单元测试的清单与脚本，不在生成驱动包的流程里 |

- 源码树 `mesa/src/mesa-26.0.8/` 不在主仓库里。本项目对测试的改动在派生仓库 rk3588gpu-mesa 里，`mesa\fetch-mesa.ps1` 按 `mesa\mesa-source.txt` 记的提交号把它检出到这个目录。

## 依赖与被依赖

- 依赖 VS 2022 生成工具（脚本用固定路径）、clang-cl 的本机构建配置 `cross/win-x64-clangcl.ini`、Python 用户目录里的 meson。脚本自己找这三样。
- 电脑侧运行方法以本目录为准。[电脑上的测试](../README.md)的下级模块列表与 [GPU 内核驱动单元测试](../kmd-unit/README.md) 的边界一节链接到本目录。

## 本目录的文件

- `README.md`：本文件。
- [testing.md](testing.md)：运行方法、判据、测试清单、加新测试的写法、开发板上的旧清单。
- [suites.md](suites.md)：套件表、按改动选套件、只构建与运行选中的套件、耗时的来源。
