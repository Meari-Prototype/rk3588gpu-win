---
id: D12-CACH-SHC
title: 着色器缓存回调
paths:
  - mesa:src/panfrost/d3d12/d3d12_ext_features.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_shader_backend.h
  - mesa:src/panfrost/d3d12/d3d12_cache_rules.h
  - mesa:src/panfrost/d3d12/d3d12_shader_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_shader_cache.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader_cache.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_cache_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cache_rules_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_cache.h
---
# 着色器缓存回调

按 DXIL 哈希、根签名与编译器版本缓存 Mali 二进制。

## 职责

- 负责：扩展特性登记表里着色器缓存一行的内容：报告并启用 `D3D12DDI_FEATURE_0021_SHADERCACHING`（特性号 4），收下表类型 10 的 `D3D12DDI_SHADERCACHE_CALLBACKS_0021`，把两个函数指针复制进设备对象。四个函数的分派与登记表本身归[函数表](../../loading/ddi-tables/README.md)（`D12-LOAD-DDI`）。
- 负责：拼缓存键（七部分，1884 字节）与条目头（1904 字节，含顶点段的配对记录），校验读到值的头与键。
- 负责：图形两段都命中时判两段能否配成一对（varying 的位宽与 noperspective 掩码），不相容时两段按未命中一起重编。
- 负责：查缓存：经取值回调先取长度、再取值，按 64 位核长度，核条目头，再把后面的 PanVK 序列化字节读回成着色器对象。运行时回 `DXGI_ERROR_NOT_FOUND`（没有这个键）时按普通未命中计进 `misses`，不写原因行。
- 负责：存缓存：把着色器经 PanVK 一侧序列化、加条目头、交给存值回调。回调回 `DXGI_ERROR_ALREADY_EXISTS`（同键的条目已存在）时按条目已存在计进 `stores`，不写原因行。
- 负责：失败处理。九类查失败按未命中处理，存失败（`DXGI_ERROR_ALREADY_EXISTS` 除外）按未存入处理，都不向应用报错；每种原因写一行，同一原因之后只计数。
- 负责：计数 9 项，设备销毁时写一行汇总。
- 负责：详细档下每次查询与每次存入各写一行整份键的摘要，用于在板上判断两侧是不是同一个键。
- 负责：建管线状态时的接入。计算路径一段、图形路径两段，命中时用反序列化交回的着色器并跳过翻译与编译；摘要经后端表的两个读回入口取回。
- 不负责：PanVK 的序列化字节格式。运行时的 80 字节头、SHA1、编译环境由 Vulkan 运行时与 PanVK 一侧写与核，见 [PanVK 内部接口](../../backend/internal-api/README.md)。
- 不负责：管线库与缓存的管线状态，归[管线库](../pipeline-library/README.md)（`D12-CACH-PLIB`）与[缓存的管线状态](../cached-pso/README.md)（`D12-CACH-CPSO`）。
- 不负责：键里的根签名布局从 DDI 结构到纯数据的换算来源，归[描述符与根签名](../../binding/README.md)；图形变体键的内容归[阶段链接](../../gfx-shaders/linkage/README.md)与[输入布局](../../gfx-shaders/input-layout/README.md)。

做法与理由见 [design.md](design.md)。入口、字段、原因码、日志行见 [reference.md](reference.md)。单测与开发板判据见 [testing.md](testing.md)。外部规则见 [platform.md](platform.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_ext_features.c` | 扩展特性表（表类型 27）的四个函数与登记表；着色器缓存一行的版本表、启用函数与收表函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.h`、`d3d12_shader_backend.h` | 设备结构末尾的两项：`shader_cache_enabled` 与 `shader_cache_callbacks`（前者）；后端表 shader 子表的两个读回入口与两段接口一项（后者） |
| mesa 的 `src/panfrost/d3d12/d3d12_cache_rules.h` | 键、条目头、配对记录与两段的配对判定、库头、原因码与定宽读写（纯函数，header-only） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_panvk.c` | 后端表 `gfx_shader_pair_interface`：从两段着色器取 varying 的槽、位宽与 noperspective 掩码 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_cache.c`、`.h` | 查、存、计数与汇总 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline.c` | 计算路径的接入点、命中行与建成行 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c` | 图形路径的两段接入点、两段成对换用、两段的配对判定与原因行、命中行 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_shader_cache.c` | PanVK 一侧的序列化与反序列化两个入口 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_cache_test.c` | 本模块的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cache_rules_test.c` | 键与头的纯函数单测 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_cache.h` | 内部接口的"着色器缓存"一节（子头，只经伞头 `panvk_d3d12.h` 包含） |

## 本目录的文件

- [platform.md](platform.md)：扩展特性表怎样协商着色器缓存特性；运行时两个缓存回调的约定；API 一侧其它缓存机制与驱动的关系；微软示例驱动与本驱动的回答；与 D3D11 前端运行时着色器缓存的对照。
- [design.md](design.md)：缓存的来源与开关、键的七部分、值（头加 PanVK 序列化）、查的两步与九类查失败、两类正常结果（没有这个键、同键条目已存在）、存、两条建管线路径的接入点、图形两段的配对、命中与未命中的日志、计数与汇总、设计选择。
- [reference.md](reference.md)：设备字段、扩展特性表四项、回调表字段、回调的返回码、键与条目头的偏移表、13 个原因码、配对记录与配对判定的结果码、编译器标识、查与存的函数、计数 9 项、后端表的三个入口、日志行。
- [testing.md](testing.md)：三个单测目标与末行、用例与真实输入、探针、开发板判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：无
<!-- docs-tree:deps:end -->
