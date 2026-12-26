# 所有阶段的 UAV 的设计

上级：[所有阶段的 UAV](README.md)。字段、日志行与单测钩子见 [reference.md](reference.md)，单测见 [testing.md](testing.md)。

D3D12 允许每个着色器阶段读写 UAV。本驱动在 Mali v10 上不能直接按硬件执行写内存的顶点阶段，做法是让 PanVK 为它多编一份软件变体，绘制时改走计算路径。本模块管编译期：识别两个阶段写不写内存、把事实交给图形管线状态、在设备缺少这项特性时拒绝。

## 支持范围

| 阶段 | 读写 UAV | 本驱动的做法 |
|---|---|---|
| 顶点 | 支持（存储缓冲写、原子、图像写） | 多编一份软件变体，绘制时由内部直通几何着色器派发链的第一步执行 |
| 像素 | 支持 | 按硬件执行；写内存只影响提前深度的安排 |
| 几何、外壳、域、网格、放大 | 本段不接 | 五个阶段的建着色器入口都已实现，句柄经种类与根签名校验，管线状态按各自模块的判定收下（网格与放大见[网格与放大着色器](../../advanced/mesh-shaders/README.md)）；本模块不跟踪这五个阶段的写内存，映射规则仍按全部阶段写好 |

两个阶段能不能用 UAV 由设备特性决定：顶点阶段的读写要 `vertexPipelineStoresAndAtomics`，像素阶段要 `fragmentStoresAndAtomics`。内部逻辑设备按物理设备的报告取交集，两项都在启用名单里（见[内部设备的设计](../../backend/device-mode/design.md)）。本模块只关心顶点阶段的那一项，因为它决定要不要改路。

## 写内存的顶点段为什么走计算路径

v10 的硬件顶点着色（IDVS 的顶点着色段）会为无效索引投机执行：索引缓冲里出现无效索引时，硬件仍可能把对应的顶点着色执行一遍。着色器只算位置时这没有影响，写内存时副作用会多执行一次（存储缓冲被多写一次、原子被多加一次）。

PanVK 的做法是把这种着色器按计算执行：编译时多编一份软件变体（按 `MESA_SHADER_VERTEX` 阶段、`no_idvs` 编，由 `RUN_COMPUTE` 派发），绘制时绑一个不带流输出的内部直通几何着色器，让派发链的第一步执行软件变体。判断在 `panvk_vs_sidefx.h` 的 `panvk_vs_sidefx_sw_variant_needed`：设备启用了 `vertexPipelineStoresAndAtomics`，且顶点着色器的 `writes_memory` 为真。编译与绘制读同一个判断，要绑的绘制一定有编好的软件变体。

软件变体不只因写内存而编。下列任一条件成立时 PanVK 都编它：

- 下一阶段是几何或外壳着色器；
- 顶点着色器自己带流输出信息；
- 设备启用了 `fillModeNonSolid`，且管线状态的填充模式是线框（D3D12 的填充模式是静态的，图形编译入口按管线状态交给 PanVK；Vulkan 的编译回调不知道动态的多边形模式，只看启用位）；
- 设备启用了 `geometryShader`（邻接拓扑的绘制要绑直通几何着色器）；
- 写内存且设备启用了 `vertexPipelineStoresAndAtomics`。

因此摘要报的是"实际编没编"（变体 1 的二进制非空），不是"要不要改路"的判据本身。两者在写内存且特性启用时一致；写内存而特性未启用时两者都是假，管线状态据此拒绝（下一节）。

## 摘要的三位与设备特性一位

编译结果经三层结构交到图形管线状态，四处字段同名：

| 字段 | 取值 | 说明 |
|---|---|---|
| `vertex_writes_memory` | 顶点段硬件变体的 `pan_shader_info.writes_global` | 存储缓冲写、原子、图像写；与启用特性无关 |
| `vertex_software_variant` | 顶点段变体 1 的二进制非空 | 上面五条判据任一成立时为真 |
| `fragment_writes_memory` | 片元段的 `pan_shader_info.writes_global` | 像素着色器写 UAV |
| `vertex_stores_and_atomics` | `device->vk.enabled_features.vertexPipelineStoresAndAtomics` | 本次编译所用设备的启用特性，不是编译产物 |

前三位的来源是编译末尾的 `nir_shader_gather_info`：它在 `panvk_lower_nir` 的末尾收集一次，`pan_shader_update_info` 把 `writes_memory` 抄进 `writes_global`。顶点阶段另有一份 `panvk_shader::writes_memory`，但那一份只在设备启用了这项特性时才收集（PanVK 的编译回调按能力位判，能力没报时不收集）。本模块要在特性没启用时也如实报出写内存，因此取 `pan_shader_info.writes_global`，不取着色器对象上的那一份。

`vertex_stores_and_atomics` 不是编译产物，它随摘要交回是因为组装管线状态的一方无法取得内部设备的启用特性表：图形管线状态的组装在 D3D12 前端静态库里，不依赖 PanVK 的数据结构；后端表 shader 子表（`d3d12_shader_backend.h`）的后端入口由其它模块共用，本段不往里加查询。由交出编译结果的一方附带这一位，是改动最小的做法，也让假后端能在单测里交回两态。

## 特性未启用时的拒绝

判定在两段编译成功之后、写对象之前：

```
顶点段写内存（vertex_writes_memory 为真）且设备没有启用 vertexPipelineStoresAndAtomics
  → 回 E_NOTIMPL（0x80004001），写一行原因，两段编译结果成对交回后端表的 gfx_shader_destroy
顶点段写内存且设备启用了这一项
  → 照建，摘要的软件变体一位为真
像素段写内存（fragment_writes_memory 为真）
  → 照建，与顶点阶段这一位无关
```

理由：特性没启用时 PanVK 不编软件变体，绘制也不改路，写内存的顶点着色器会按硬件执行，副作用在无效索引上多执行。D3D12 规定应用只有在设备报告 `vertexPipelineStoresAndAtomics` 时才允许在顶点着色器里写 UAV，运行时先按能力回答决定应用的写法；驱动这边建出管线而实际执行不对，比拒绝更难查。因此这种管线状态拒绝而不照建。

拒绝的原因写出对象（管线状态地址与顶点着色器哈希）、特性名（`vertexPipelineStoresAndAtomics`）、报告值（`FALSE`）与返回码，同一原因只写第一次。写原因之前先把两段编译结果成对交回后端，设备上不留半个对象；后端没有 `gfx_shader_destroy` 时另写一行说明 GPU 内存留在设备上。

像素着色器写内存不拒绝：片元段本来就按硬件执行，`fragmentStoresAndAtomics` 不在启用名单里时 D3D12 也不允许应用这样写，运行时一侧会先挡住。本段不为它多加一道判定。

## 绘制一侧的分工

绘制一侧不另做绑定。PanVK 在绘制时按顶点着色器的 `writes_memory` 与设备的启用特性自动绑内部直通几何着色器（`csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_bind_passthrough`），前提是绘制经过 PanVK 的绘制路径。D3D12 的绘制路径把管线状态里的两段着色器对象与图形状态交给 PanVK 的绘制入口，这条判断因此在 PanVK 内部生效，D3D12 前端不需要另写一套"这次绘制要不要绑直通几何着色器"。

这也是本模块只做编译期三件事的理由：改路所需的两样东西（着色器对象上的 `writes_memory`、设备的启用特性）都在 PanVK 一侧，前端多写一份判断只会多一个可能与 PanVK 不一致的地方。

## 提前深度与写内存

写内存改变提前深度与提前剔除的安排，规则在 `pan_earlyzs.c` 的 `analyze`：

- 片元段写内存（`writes_global` 为真）时，`late_kill` 置真：深度与模板测试的剔除必须推迟到着色器之后，否则着色器可能在被剔除的像素上不执行，副作用丢失。
- 着色器显式写 `[earlydepthstencil]` 时，`late_update` 与 `late_kill` 都被清掉：显式的提前深度要求压过上面那条规则。D3D12 里这个写法表示应用明确要求提前测试，写内存与它同时出现时按应用的要求办。
- 片元段写深度、写模板或写覆盖时另有各自的推迟规则（见[像素着色器系统值的设计](../../gfx-shaders/ps-sysvals/design.md)的"提前深度的取舍"）。
- 绘制侧另有一项：片元段写内存时不启用"允许前向像素被剔除"（`allow_forward_pixel_to_be_killed`）。

摘要里的"提前深度测试"一位只表示着色器显式写了 `[earlydepthstencil]`（`info.fs.early_fragment_tests`），不表示上面这些推迟规则的合成结果：推迟由 PanVK 在绘制时按片元段的完整信息算，前端不重复算一遍。写内存与写深度同时出现时，摘要的两位各自独立，绘制按 PanVK 的规则取舍。

## 建成行

三位写进图形管线状态的建成行，位置在三种状态的摘要之后、片元段五项之前：

```
, uav vertex=<0 或 1> sw-variant=<0 或 1> fragment=<0 或 1>
```

`vertex` 是顶点段写内存，`sw-variant` 是顶点段多编了软件变体，`fragment` 是片元段写内存。没有像素着色器时 `fragment` 为 0。设备特性一位不进建成行：管线状态建成时它必然为真（为假且顶点段写内存的组合已在上一节拒绝），单独写一行不会带来新信息。

## 与其它模块的边界

- 映射与堆：UAV 到描述符的映射、表内偏移与堆绑定归[图形资源访问降低](../../gfx-shaders/gfx-lowering/design.md)。本模块只看编译结果，不看资源个数。
- 设备特性表：启用名单与交集归[内部设备](../../backend/device-mode/design.md)。本模块读表里的一项，不改表。
- 编译入口：两段链接、启用特性的传递与四套布局归[编译接入](../../shaders/compile-hook/design.md)与[图形阶段编译](../../gfx-shaders/stage-compile/design.md)。本模块的字段挂在它们的输出结构上。
- 管线状态的组装：拒绝判定、对象摘要与建成行归[图形 PSO 组装](../graphics-pso/design.md)。本模块写判定规则，代码在那里。
