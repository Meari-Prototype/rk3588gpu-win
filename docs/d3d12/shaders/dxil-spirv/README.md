---
id: D12-DXIL-DXSPV
title: dxil-spirv 接入
paths:
  - mesa:subprojects/dxil-spirv.wrap
  - mesa:subprojects/dxbc-spirv.wrap
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_spirv_smoke_test.c
  - mesa:src/panfrost/d3d12/d3d12_abort_guard.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_board_test.c
  - mesa/tools/d3d12-subprojects.ps1
  - mesa:subprojects/.gitignore
---
# dxil-spirv 接入

把翻译库 dxil-spirv、它依赖的 dxbc-spirv 和 SPIR-V 头放进 mesa 的子项目，使 D3D12 用户态驱动在打开 D3D12 选项时能链接翻译库的 C 接口。

## 职责

- 负责：`-Dpanfrost-d3d12=true` 时把翻译库放进静态库 `d3d12umd_fe` 的依赖。
- 负责：核对链接进来的库，主版本与次版本是 2 与 77，并且七个选项都被库识别。
- 负责：本项目对翻译库的补丁（`subprojects/packagefiles/dxil-spirv/`），以及翻译库内的断言不结束进程（`d3d12_abort_guard.c`，翻译按失败返回，建管线状态回 `E_INVALIDARG`）。
- 不负责：把 DXIL 译成 SPIR-V。那一步归 [DXIL 转 NIR](../dxil-to-nir/README.md)（`D12-DXIL-NIR`）。
- 不负责：根签名的推常量布局，归 [根签名](../../binding/root-signature/README.md)（`D12-BIND-RSIG`）。
- 不负责：描述符绑定与计算管线状态，归同一中模块的资源访问降低与计算管线。
- 不负责：Vulkan 驱动。选项关闭时不进入 `d3d12` 目录，`vulkan_panfrost.dll` 不链接翻译库。

来源、提交与三种许可见 [reference.md](reference.md)。复制方法与为什么 dxbc-spirv 放在主项目的 `subprojects` 见 [design.md](design.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `subprojects/dxil-spirv.wrap` | dxil-spirv 的上游地址与复制时的提交 |
| mesa 的 `subprojects/dxbc-spirv.wrap` | dxbc-spirv 的上游地址与复制时的提交 |
| mesa 的 `src/panfrost/d3d12/meson.build` | `subproject('dxil-spirv')`，依赖进入 `d3d12umd_fe` |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxil_spirv_smoke_test.c` | 版本与七个选项的单测 |
| mesa 的 `subprojects/packagefiles/dxil-spirv/*.patch` | 本项目对翻译库的补丁 |
| mesa 的 `src/panfrost/d3d12/d3d12_abort_guard.c`、`.h` | 翻译库调用期间的 `abort()` 拦截 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxil_board_test.c`、`tests/d3d12_test_gemm.c` | SM 5 着色器经本机 fxc 与 `dxilconv` 现编后的离线翻译与中止拦截的单测（缺 DLL 记跳过） |
| 主仓库 `mesa/tools/d3d12-subprojects.ps1` | 把三份来源复制进源码树，或仅核对 |

复制进去的源码不进 git。`subprojects/.gitignore` 放行的是 `*.wrap` 与 `packagefiles/`。

## 本目录的文件

- [design.md](design.md)：子项目怎样进入构建、dxbc-spirv 的位置、SPIR-V 头的来源、补丁、翻译库内的断言、设计选择。
- [reference.md](reference.md)：三份来源与许可、`SOURCE.txt`、复制命令、DLL 的导出与体积。
- [testing.md](testing.md)：单测 `D12-DXIL-DXSPV` 核对的两项，运行时现编的 GEMM（SM 5 着色器经 `dxilconv` 转出的 DXIL）的离线翻译与中止拦截。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）、[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）、[绑定层级 3 与着色器模型 6.x](../../sm6/README.md)（`D12-SM6`）
<!-- docs-tree:deps:end -->
