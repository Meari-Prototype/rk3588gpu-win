---
id: D12-DXIL-SM60
title: SM 6.0 能力
paths:
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.h
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_compile_test.c
---
# SM 6.0 能力

着色器能力与 SM 6.0 的回答；16 宽的波操作与 64 位整数。

SM 6.0 要求的两项能力在 1004（`D3D12DDICAPS_TYPE_SHADER`）里回答。本模块写这两项的取值依据与编译路径：GPU 的子组宽是 16、子组操作覆盖计算与像素两个阶段，PanVK 报告 `shaderInt64`，翻译库据此把波操作与 64 位整数译成 SPIR-V 的指令，语料里的 `cs_wave` 与 `cs_int64` 在电脑上编成 Mali 二进制。1004 的回答表、六版结构的认版规则与日志行归[能力回答](../../loading/caps/design.md)（`D12-LOAD-CAPS`）；着色器模型 6.1 以上的报告归[绑定层级 3 与着色器模型 6.x](../../sm6/README.md)（`D12-SM6`）。

## 职责

- 负责：1004 的 `WaveOps` 报真，依据是子组操作在计算与像素两个阶段可用。
- 负责：1004 的 `Int64Ops` 报真，依据是 PanVK 报告 `shaderInt64` 与翻译库的 64 位整数路径。
- 负责：翻译 DXIL 时把翻译库的子组大小固定为 16（选项 `SUBGROUP_PROPERTIES` 的上下限都是 16）。
- 不负责：1004 其余字段（最低精度、类型化 UAV 的附加格式、波宽与总通道数、64 位原子、波矩阵乘）的取值。归本模块所在中模块的各行与[能力回答](../../loading/caps/design.md)；波矩阵乘（1075）尚未实现。
- 不负责：1004 的回答表、按 `DataSize` 认版本、编译期位移断言与日志行。
- 不负责：着色器模型 6.1 以上与绑定层级 3。归 `D12-SM6`。

步骤与理由见 [design.md](design.md)。字段、选项与日志行见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | `caps_shader`：1004 六版结构的回答，`WaveOps` 与 `Int64Ops` 两项报真；`Int64Ops` 的位移断言 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | 翻译时加 `SUBGROUP_PROPERTIES` 选项，上下限都取 16 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.h` | `D3D12_SHADER_DXIL_SUBGROUP_SIZE`：子组大小 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_caps_test.c` | 1004 的单测：六版结构各输入一次，含开发板实测的 64 字节查询 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_compile_test.c` | 语料 `cs_wave` 与 `cs_int64` 编成 Mali 二进制的单测 |

## 本目录的文件

- [design.md](design.md)：两项报真的依据、报告位置与结构版本、子组大小固定为 16 的理由、单测怎样证明编译路径、设计选择。
- [reference.md](reference.md)：1004 的版本与字段位移、两项的取值与摘要、子组大小常量、翻译库选项的字段、日志行。
- [testing.md](testing.md)：两个单测的输入与核对、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）、[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）、[绑定层级 3 与着色器模型 6.x](../../sm6/README.md)（`D12-SM6`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 波（wave） | GPU 上同时执行的一条通道组。Mali 的子组大小是 16 |
| 子组 | Vulkan 对波的称呼。`subgroupSize` 报 16，子组操作在计算与像素两个阶段可用 |
| 波操作 | `WaveActiveSum`、`WavePrefixSum`、`WaveReadLaneAt`、`QuadReadAcrossX` 一类在波内交换数据的指令 |
| 子组大小固定 | 翻译时告诉翻译库波宽恒为 16，SPIR-V 里按固定子组大小生成指令 |
| SM 6.0 的两项 | 1004 的 `WaveOps` 与 `Int64Ops`。前者报波操作可用，后者报 64 位整数可用 |
