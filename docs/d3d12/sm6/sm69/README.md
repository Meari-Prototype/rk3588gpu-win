---
id: D12-SM6-SM69
title: 着色器模型 6.9
paths:
  - mesa:src/panfrost/d3d12/d3d12_sm_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_dxil_program.h
  - mesa:src/panfrost/d3d12/tests/dxil/gen_dxil_corpus.py
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_corpus.h
  - mesa:src/panfrost/d3d12/tests/d3d12_sm_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_program_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_compile_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader.c
  - mesa/tests/d3d12probe/d3d12probe_sm6.h
---
# 着色器模型 6.9

本模块写着色器模型 6.9 一级的判定条件与次序、DDI 构建号的截断、1004 的三项必需能力自检、DXIL 程序头的上限、两种 dxc 生成的 6.9 语料，以及长向量在 D3D12 一侧的打开：内部设备启用长向量、编译入口的能力核对。

## 职责

- 负责：6.9 一级的七条条件与次序，以及判定输入里为 6.9 新增的字段。
- 负责：1012 列表里 6.9 正式版一项的取值，以及适配器一侧按驱动报告的 DDI 构建号截断到 6.8 的规则与原因行。
- 负责：1004 回答函数的 6.9 必需能力自检。
- 负责：DXIL 程序头接受的着色器模型上限，6.9 相关的拒绝原因。
- 负责：`sm69_*` 三份语料（16 位特殊值判断、四分量原生向量、八分量长向量）与生成它们的第二个 dxc。
- 负责：长向量在 D3D12 一侧的输入：内部设备启用 `longVector` 之后着色器能力的两项，以及内部设备未启用时 `panvk_d3d12_spirv_caps_supported` 的拒绝原因行。
- 不负责：着色器模型判定的整体、两处输入来源、1012 与 1004 的回答函数，归[着色器模型报告](../sm-caps/README.md)（`D12-SM6-CAPS`）；DXIL 程序头的读取、位码与哈希的核对，归 [DXIL 容器](../../shaders/dxil-container/README.md)（`D12-DXIL-CONT`）。
- 不负责：原生 16 位与 64 位整数的翻译选项，归 [16 位与 64 位运算](../int64-fp16/README.md)（`D12-SM6-I64`）；资源到绑定的映射，归[资源访问降低](../../shaders/resource-lowering/README.md)（`D12-DXIL-LOWER`）；探针 `-sm6` 的两项，归[探针：12_x](../../testing/probe-12x/README.md)（`D12-TEST-P12X`）。
- 不负责：长向量的编译（SPIR-V 前端的降低、循环合并、PanVK 报告扩展），归[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/README.md)（`UMC-CC-SM6`）；内部设备启用名单的建立，归[后端设备模式](../../backend/device-mode/README.md)（`D12-PVK-DEV`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_sm_rules.h` | 6.9 一级的七条条件、本地常量 `D3D12_SM_6_9_RELEASE_0118`、列表的第十一项、截断函数 `d3d12_sm_rules_cap_for_ddi`、判定输入与表值的新字段 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | 1012 与 1004 共用的报出档位函数、DDI 截断原因行、1012 的 `capped_by=`、1004 的 6.9 必需能力自检 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_program.h` | 程序头上限 `D3D12_DXIL_SHADER_MODEL_6_9` 与拒绝原因 |
| mesa 的 `src/panfrost/d3d12/tests/dxil/gen_dxil_corpus.py` | `cs_6_9` 一档、`--dxc69` 参数、三份语料 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxil_corpus.h` | 生成的三份 6.9 语料字节 |
| mesa 的 `src/panfrost/d3d12/tests/` | `d3d12_sm_rules_test.c`、`d3d12_caps_test.c`、`d3d12_dxil_program_test.c`、`d3d12_shader_dxil_test.c`、`d3d12_shader_compile_test.c` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c` | 内部设备随 `VK_EXT_shader_long_vector` 启用 `longVector`；着色器能力的 `long_vector` 与 `max_vector_components` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_shader.c` | 能力核对拒绝时写原因的一处（能力编号与长向量的一句） |
| mesa 的 `tests/d3d12probe/d3d12probe_sm6.h` | 探针 `-sm6` 的 `sm69_isspecial_f16` 与 `sm69_long_vector8` 两项 |

## 限制

- 运行时一侧：开发板现装的 ARM64 `D3D12Core.dll` 10.0.26100.9457 不识别 6.9 正式版 `0x00060095`，1012 的核对把最高档截到 6.8（静态反汇编）。驱动一侧判到 6.9、1012 列出十一项，应用在现装运行时上仍得到 6.8；上板验证 6.9 的行为需用 Agility SDK 的应用本地加载新运行时。运行时侧的事实见[运行时对能力的查询](../../loading/caps/platform.md)。

## 已知限制

- 经 Agility SDK 1.620 的 D3D12 运行时，应用得到的最高着色器模型是 6.8：这一版运行时要驱动在用户态接口上协商到 0120 档，才承认 1012 回答里的 6.9；协商到 0118 档时把 6.9 截到 6.8，不报错（开发板实测，运行时 1.620.2）。定义 0120 档的 WDK 头文件尚未公开（WDK 10.0.28000 仅定义到 0119 档），驱动最高报告 0118 档。
- 驱动在 1012 中仍列出 6.9，建设备行写 `shader model 6.9 (no condition unmet)`。
- 公开头文件取得后，0119、0120 两档一起加入，6.9 正式版的门槛改为 0120 档。

## 本目录的文件

- [design.md](design.md)：6.9 的条件与次序、DDI 构建号的截断、1004 自检、程序头上限、两种 dxc、长向量在 D3D12 一侧的打开，以及设计选择。
- [reference.md](reference.md)：条件名与字段、正式版常量、1012 与 1004 的日志行、程序头与语料、拒绝原因串。
- [testing.md](testing.md)：单测分组、探针两项的输入与期望、上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：无
<!-- docs-tree:deps:end -->
