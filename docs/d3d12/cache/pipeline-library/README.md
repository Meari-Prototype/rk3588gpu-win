---
id: D12-CACH-PLIB
title: 管线库
paths:
  - mesa:src/panfrost/d3d12/d3d12_pipeline_library.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_ddi_members.h
  - mesa:src/panfrost/d3d12/d3d12_cache_rules.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/tests/d3d12_pipeline_library_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_ddi_tables_test.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/panfrost/d3d12/d3d12_shader_backend.h
---
# 管线库

管线库的创建、加入与序列化。

## 职责

- 负责：`pfnCalcPrivatePipelineLibrarySize`、`pfnCreatePipelineLibrary`、`pfnDestroyPipelineLibrary`、`pfnAddPipelineStateToLibrary`、`pfnCalcSerializedLibrarySize` 与 `pfnSerializeLibrary` 六个设备核心表项。
- 负责：库对象。对象就地构造在运行时给的私有内存里；条目表与各阶段的序列化字节在进程堆上，销毁时释放。
- 负责：条目。一个 `PipelineIndex` 一条：计算管线一条一段；图形管线一条存阶段表列出的 1～5 段（顶点系或网格系）与一块第 5 版链接块，视图实例化按实际编出的份数（最多 15）存全部变体，深度范围测试补出的空片元段用合成键；条目表按下标升序。
- 负责：序列化格式。库头 72 字节（魔数、格式版本、编译器标识、设备标识与条目数）加各条目（长度前缀、变体数与 64 位校验和）。
- 负责：建库时的校验。头不符时建库失败并写一行原因；条目逐个按 64 位核长度，截断或损坏的条目丢弃，建库仍然成功。
- 负责：只读接口，供建管线状态时按 `PipelineIndex` 取条目：`d3d12_pipeline_library_entry_count` 与 `d3d12_pipeline_library_get_entry`。
- 不负责：缓存的管线状态（`GetCachedBlob`、`CachedPSO`）。没有专门的 DDI，由运行时经本模块的入口实现，见[缓存的管线状态](../cached-pso/README.md)（`D12-CACH-CPSO`）。
- 不负责：着色器缓存的键与查存。条目里的键取自管线状态创建时存下的副本，序列化字节与着色器缓存同一条 PanVK 路径，规则归[着色器缓存回调](../shader-cache/README.md)（`D12-CACH-SHC`）。
- 不负责：管线状态本身的建立与各阶段编译，归[计算管线](../../shaders/compute-pso/README.md)与[图形管线](../../gfx-pipelines/graphics-pso/README.md)。
- 不负责：库的名字表与"描述须与库里的数据一致"的核对，由运行时维护；DDI 只有整数下标。

做法与理由见 [design.md](design.md)。入口、格式、返回码、日志行见 [reference.md](reference.md)。单测与开发板判据见 [testing.md](testing.md)。外部规则见 [platform.md](platform.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_library.c`、`.h` | 六个设备核心表项、库对象、条目的读写、序列化与只读接口 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | `pipelines` 区把下标 85～90 换成本模块的实现 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_members.h` | 六个函数的下标（85～90） |
| mesa 的 `src/panfrost/d3d12/d3d12_cache_rules.h` | 库头、条目头的校验与定宽读写（纯函数，header-only） |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline.c`、`d3d12_pipeline_gfx.c` | 建管线状态时按 `LibraryReference` 取条目；管线状态交出的键与各阶段着色器 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_pipeline_library_test.c` | 本模块的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_ddi_tables_test.c` | 下标 85～90 的装表核对 |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | 源文件登记（父级）与单测登记（`tests/meson.build`） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_backend.h` | 设备后端表的 shader 子表 `struct d3d12_shader_backend`：本模块的 `shader_deserialize`、`shader_serialize` |

## 本目录的文件

- [platform.md](platform.md)：管线库六个 DDI 的原型与语义；序列化数据与版本不符时的返回码；各版结构里的库引用 `LibraryReference`；与光线追踪加速结构序列化的区别。
- [design.md](design.md)：库对象与生存期、条目、序列化格式、建库时的校验与丢弃规则、六个入口的行为、建管线时取条目的条件、与着色器缓存的关系、设计选择。
- [reference.md](reference.md)：六个 DDI 的下标与原型、建库参数结构、库对象字段、库头与条目的偏移表、返回码表、六个入口的返回与日志、只读接口与上限。
- [testing.md](testing.md)：单测目标与末行、用例与真实输入、探针 `-cache` 与 `-second`、开发板判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：无
<!-- docs-tree:deps:end -->
