---
id: D12-CACH-CPSO
title: 缓存的管线状态
paths:
  - mesa:src/panfrost/d3d12/d3d12_pipeline_library.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_shader.c
  - mesa:src/panfrost/d3d12/d3d12_cache_rules.h
  - mesa:src/panfrost/d3d12/tests/d3d12_pipeline_library_test.c
---
# 缓存的管线状态

缓存管线状态的序列化与载入。

## 职责

- 负责：说明 `GetCachedBlob` 与 `CachedPSO` 在驱动侧的落点：没有专门的入口，由运行时经管线库实现（推断），驱动只经 `pfnCreatePipelineLibrary`、`pfnAddPipelineStateToLibrary`、`pfnCalcSerializedLibrarySize`、`pfnSerializeLibrary` 与建管线状态参数里的 `LibraryReference` 参与。
- 负责：这两条路径上驱动返回的码。库头不符时 `pfnCreatePipelineLibrary` 返回 `D3D12_ERROR_DRIVER_VERSION_MISMATCH`（0x887E0002）或 `D3D12_ERROR_ADAPTER_NOT_FOUND`（0x887E0001）；条目损坏时丢弃该条目、建库仍然成功。
- 负责：与管线库共用条目格式。一份缓存的管线状态就是库里的一个条目：该管线各阶段的键与序列化着色器。
- 不负责：库对象的建立、条目、序列化与六个入口本身的规则，归[管线库](../pipeline-library/README.md)（`D12-CACH-PLIB`）。
- 不负责：着色器缓存的键与查存，归[着色器缓存回调](../shader-cache/README.md)（`D12-CACH-SHC`）。
- 不负责：运行时的内部做法（它建几个库、下标怎么取、是否原样转出驱动的返回码）。资料没有写明，见 [platform.md](platform.md)。

做法与理由见 [design.md](design.md)。API 与 DDI 的对照、返回码、日志行见 [reference.md](reference.md)。单测与开发板判据见 [testing.md](testing.md)。外部规则见 [platform.md](platform.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_library.c` | 库头校验与返回码、条目的键与序列化字节 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline.c`、`d3d12_pipeline_gfx.c` | 建管线状态时读 `LibraryReference`，从库取回各阶段 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader.c` | 建着色器时读 `LibraryReference`，写一行原因后忽略 |
| mesa 的 `src/panfrost/d3d12/d3d12_cache_rules.h` | 库头、条目头的字段与校验 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_pipeline_library_test.c` | 覆盖库的载入与 `LibraryReference` 取回 |

## 本目录的文件

- [platform.md](platform.md)：`GetCachedBlob` 与建管线状态时给出的缓存数据怎样到达驱动；两类不符时应用看到的返回码，以及资料没有写明由谁判的部分。
- [design.md](design.md)：两条路径在驱动侧的落点、与管线库共用条目、返回码、为什么没有专门的入口与格式、设计选择。
- [reference.md](reference.md)：API 一侧的字段与错误码、DDI 一侧的入口、`LibraryReference` 出现的位置、与管线库格式的对照、日志行。
- [testing.md](testing.md)：覆盖本模块的单测、探针 `-cache`、开发板判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：无
<!-- docs-tree:deps:end -->
