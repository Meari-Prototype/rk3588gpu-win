# 所有阶段的 UAV 的接口

上级：[所有阶段的 UAV](README.md)。步骤与理由见 [design.md](design.md)，单测见 [testing.md](testing.md)。

本模块没有自己的设备核心表项。工作分在两处：PanVK 的图形编译入口交出四位，D3D12 的图形管线状态读这四位做一次判定并写进对象摘要与建成行。本文件写这四位在四处结构里的同名字段、拒绝行与建成行的原文、单测钩子与语料。

## 四个结构里的同名字段

四位从 PanVK 的编译结果一路复制到图形管线状态对象，四处字段名相同：

| 结构 | 头文件 | 谁填 |
|---|---|---|
| `struct panvk_d3d12_gfx_shader_info` | `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_shader.h`） | `panvk_d3d12_internal_gfx_shader_compile`（`panvk_d3d12_gfx_shader.c`） |
| `struct d3d12_device_gfx_shader_info` | `d3d12_device.h` | `d3d12_panvk_gfx_shader_compile`（`d3d12_shader_panvk.c`）复制上者 |
| `struct d3d12_pipeline_gfx_info` | `d3d12_pipeline_gfx.h` | `d3d12_pipeline_gfx_create`（`d3d12_pipeline_gfx.c`）复制上者 |
| 建成行 | `d3d12_pipeline_gfx.c` | 同上，按下面"建成行"的格式 |

| 字段 | 取值 | 含义 |
|---|---|---|
| `vertex_writes_memory` | `pan_shader_info.writes_global`（顶点段硬件变体） | 存储缓冲写、原子、图像写；与启用特性无关 |
| `vertex_software_variant` | 顶点段变体 1 的二进制非空 | 顶点段多编了一份软件变体 |
| `fragment_writes_memory` | `pan_shader_info.writes_global`（片元段硬件变体） | 像素着色器写 UAV |
| `vertex_stores_and_atomics` | `device->vk.enabled_features.vertexPipelineStoresAndAtomics` | 编译所用设备的启用特性 |

`vertex_stores_and_atomics` 只在前三个结构里，不进 `struct d3d12_pipeline_gfx_info`：它只用来判定，判定通过之后管线状态不再需要它。取值的完整依据见 [design.md](design.md) 的"摘要的三位与设备特性一位"。

没有像素着色器时 `fragment_writes_memory` 为假；`has_fragment` 为假时其余片元段字段同样为假。

## 拒绝

判定在两段编译成功之后、写对象之前，条件与结果如下：

| 条件 | 结果 |
|---|---|
| `compiled.vertex_writes_memory` 为真，且 `compiled.vertex_stores_and_atomics` 为假 | 回 `E_NOTIMPL`（0x80004001），写一行原因，两段编译结果成对交回后端表的 `gfx_shader_destroy`，设备上不留半个对象 |
| 同上，但设备启用了 `vertexPipelineStoresAndAtomics` | 管线建成，摘要的 `vertex_software_variant` 为真 |
| 只有 `compiled.fragment_writes_memory` 为真 | 与顶点阶段的这一项无关，照建 |
| 两段都不写内存 | 照建，三位全为 0 |

原因行（原因键 `vertex uav unsupported`，同一原因只写第一次）：

```
pfnCreatePipelineState: graphics pipeline state <地址> rejected: vertex shader hash <哈希> writes memory (vertex_writes_memory=1) but the internal device does not enable feature vertexPipelineStoresAndAtomics (reported value FALSE by the physical device), E_NOTIMPL (0x80004001) returned to the runtime
```

后端没有 `gfx_shader_destroy` 时另写一行（原因键 `no graphics shader destroy`），说明两段编译结果留在该设备上。与像素段写模板参考值的拒绝同一写法：原因在返回之前写出，两段成对交回。

## 建成行

三位在三种状态的摘要之后、片元段五项之前：

```
, uav vertex=<0 或 1> sw-variant=<0 或 1> fragment=<0 或 1>
```

- `vertex`：`vertex_writes_memory`
- `sw-variant`：`vertex_software_variant`
- `fragment`：`fragment_writes_memory`

建成行全文见[图形 PSO 组装的接口](../graphics-pso/reference.md)的"建成行"。

## 单测钩子

`d3d12_fake_backend_set_gfx_vertex_summary(writes_memory, software_variant, stores_and_atomics, fragment_writes_memory)` 只供单测：假后端的图形编译入口按这四个值交回摘要，模拟真编译在四种组合下的结果。`d3d12_fake_backend_reset` 恢复三个假与特性真（正常设备上 PanVK 报这一项）。驱动代码不调用它。

真编译一侧不需要钩子：用例把物理设备的报告临时改成假，再建一台内部逻辑设备，编出的摘要自然带假特性一位。

## 语料

| 语料 | 形状 | 用途 |
|---|---|---|
| `gfx_vs_uav` | `vs_6_0`、没有输入、一个 `SV_Position` 输出；写 `register(u0, space0)` 的 `RWByteAddressBuffer` 并做一次 `InterlockedAdd` | 顶点段写内存 |
| `gfx_ps_uav` | `ps_6_0`、没有输入、一个 `SV_Target0` 输出；读写 `register(u0, space0)` 的 `RWTexture2D<float4>` | 像素段写内存 |

两份都在 `tests/dxil/` 下，由 `gen_dxil_corpus.py` 编进 `tests/d3d12_dxil_corpus.h`。顶点那份要根签名覆盖 `u0`：单测用一张 UAV 表（`u0`、space0、1 个描述符、可见性 ALL）。
