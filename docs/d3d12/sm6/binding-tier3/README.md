---
id: D12-SM6-BT3
title: 绑定层级 3 与动态资源
paths:
  - mesa:src/panfrost/d3d12/d3d12_caps_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_root_signature.h
  - mesa:src/panfrost/d3d12/d3d12_root_signature.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_root.c
  - mesa:src/panfrost/d3d12/d3d12_dxil_bindings.h
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_root_signature_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_root_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_bindings_test.c
  - mesa/tests/d3d12probe/d3d12probe_sm6.h
---
# 绑定层级 3 与动态资源

本模块写资源绑定层级 3 的判定与着色器模型 6.6 动态资源的落点：1006 的 `ResourceBindingTier` 的判定函数与按架构号的表值、根签名的两个直接索引标志、从 `ResourceDescriptorHeap` 与 `SamplerDescriptorHeap` 取出的资源到堆本身的映射，以及上传时缺少对应堆的原因行。

## 职责

- 负责：1006 的 `ResourceBindingTier` 的判定次序（层级 1、2、3）与每一条条件的名，以及按 GPU 架构号取的表值。
- 负责：根签名记下的两个直接索引标志、查询函数、与本地根签名同用时的拒绝，以及建成行里的 `heap_indexing=` 一项。
- 负责：`ResourceDescriptorHeap` 与 `SamplerDescriptorHeap` 取出的资源到第 0、1 套 0 号绑定的堆的映射，根签名缺对应标志时的拒绝。
- 负责：上传时带直接索引标志而对应堆没有设置的原因行。
- 不负责：1006 的查询分派、结构版本与摘要串，归[加载与设备的能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）；根签名的解析、布局、静态采样器与其余建成字段，归[根签名](../../binding/root-signature/README.md)（`D12-BIND-RSIG`）。
- 不负责：根参数的上传流程、堆代数与推常量，归[根参数](../../binding/root-arguments/README.md)（`D12-BIND-RARG`）；DXIL 资源到绑定的映射表与辅助数组，归[资源访问降低](../../shaders/resource-lowering/README.md)（`D12-DXIL-LOWER`）。
- 不负责：`ResourceDescriptorHeap` 与 `SamplerDescriptorHeap` 的语法与翻译库的重映射回调，归 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md)（`D12-DXIL-NIR`）；描述符堆本身的建立与容量，归[描述符与根签名](../../binding/README.md)（`D12-BIND`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_caps_rules.h` | `struct d3d12_caps_bind_tier_inputs`、判定函数 `d3d12_caps_bind_tier`、按架构号的表值函数 `d3d12_caps_bind_tier_inputs_for_arch` |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c`、`src/panfrost/d3d12/d3d12_caps_options.c` | 入口 `d3d12_caps_adapter_bind_tier`（原 `caps_bind_tier`，已避让 `d3d12_caps_rules.h` 同名纯函数）与层级 1、3 原因行（`d3d12_caps.c`）；1006 填写与摘要串里的 `ResourceBindingTier`（`d3d12_caps_options.c`） |
| mesa 的 `src/panfrost/d3d12/d3d12_root_signature.h` | 两个标志位的常量 `D3D12_RSIG_HEAP_INDEXED_VIEWS` 与 `_SAMPLERS`，查询函数声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_root_signature.c` | 本地根签名与直接索引标志同用的拒绝、`heap_indexing=` 的四种写法、查询函数 `d3d12_root_signature_heap_indexing` |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_root.c` | 上传入口里带标志而缺堆的原因行（计算与图形共用） |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_bindings.h` | 堆项的判断 `d3d12_dxil_bindings_is_global_heap` 与映射 `d3d12_dxil_bindings_map_heap` |
| mesa 的 `src/panfrost/d3d12/tests/` | `d3d12_caps_test.c` 的绑定层级一组、`d3d12_root_signature_test.c` 与 `d3d12_cmd_root_test.c` 的标志与上传用例、`d3d12_dxil_bindings_test.c` 的堆映射用例 |
| mesa 的 `tests/d3d12probe/d3d12probe_sm6.h` | 探针 `-sm6` 的 `bt3_unpopulated`、`bt3_heap_srv_uav`、`bt3_heap_sampler` 三项 |

## 本目录的文件

- [design.md](design.md)：层级的判定次序与理由、按架构号的表值、两个直接索引标志、堆映射、上传时缺堆的原因行，以及限制。
- [reference.md](reference.md)：1006 的字段与日志行、标志位的常量与查询函数、映射与拒绝的原因串、上传的原因行。
- [testing.md](testing.md)：单测分组、探针三项与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：无
<!-- docs-tree:deps:end -->
