# 编译接入的接口

上级：[编译接入](README.md)。步骤与理由见 [design.md](design.md)。

两个入口声明在 mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_shader.h`）的"着色器"一节，实现在 `src/panfrost/vulkan/panvk_d3d12_shader.c`；图形入口的两个入口声明在同一头文件的"图形着色器"一节，实现在 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c`。两个入口的调用方都是 D3D12 前端的后端表（`d3d12_shader_panvk.c`），图形入口由图形管线状态的组装调用。

## `panvk_d3d12_internal_shader_compile`

| 参数 | 含义 |
|---|---|
| `device` | 内部逻辑设备。不可为空 |
| `stage` | 阶段。只收 `VK_SHADER_STAGE_COMPUTE_BIT`（0x20） |
| `spirv`、`spirv_size` | SPIR-V 码流与字节数。首字须为 `0x07230203`，字节数不小于 20 且是 4 的倍数 |
| `entry_point` | SPIR-V 模块里的入口名。翻译库产出的码流一律是 `main` |
| `binding_layouts` | 同一逻辑设备上建好的四套描述符集布局（`struct panvk_d3d12_binding_layouts`）。四个句柄都必须已建出，不可为空 |
| `push_constant_size` | 推常量字节数。0 表示没有推常量 |
| `capture_ir` | 为真时编译带 `VK_SHADER_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_MESA`，PanVK 多留一份反汇编（着色器注释经管线一节的 `panvk_d3d12_internal_pipeline_describe` 取回，序列化时一并写出）；为假时不带。取值由调用方给：桥 `d3d12_shader_panvk.c` 按前端的反汇编快照（`RK_D3D12_SHADER_ASM`，见[抓帧与回放](../../integration/capture-replay/reference.md)）传，单测传 `false`；本入口不读前端的状态 |
| `out_shader` | 交出 PanVK 的着色器对象。不可为空 |
| `out_info` | 交出下面的信息结构。不可为空 |

| 返回 | 条件 |
|---|---|
| `VK_SUCCESS` | 编成，两个输出都已填好 |
| `VK_ERROR_INITIALIZATION_FAILED` | 参数为空、布局结构里缺一套（四个句柄未全部建出）、阶段不是计算、码流头不合法。对象没有交出去 |
| `VK_ERROR_UNKNOWN` | `vk_spirv_to_nir` 返回 `NULL`。调试版不中断进程：本节把 `skip_os_break_in_debug_build` 设为真，解析失败时仍然返回 `NULL` |
| `VK_ERROR_FEATURE_NOT_PRESENT` | 码流声明了内部逻辑设备未启用的 SPIR-V 能力。日志同时说明物理设备是否报告它 |
| `VK_ERROR_OUT_OF_HOST_MEMORY` | 分配按逻辑设备计算能力集的物理设备视图失败 |
| 编译器的 `VkResult` | `shader_ops->compile` 失败，原样返回 |

## `panvk_d3d12_internal_shader_destroy`

`device` 或 `shader` 为空时什么也不做。否则转调 `vk_shader_destroy`，放掉着色器对象、它的代码块与描述符内存。调用方在拆内部逻辑设备之前调用。

## `panvk_d3d12_internal_gfx_shader_compile`

| 参数 | 含义 |
|---|---|
| `device` | 内部逻辑设备。不可为空 |
| `vertex_spirv`、`vertex_spirv_size` | 顶点段的 SPIR-V 码流与字节数。首字须为 `0x07230203`，字节数不小于 20 且是 4 的倍数。网格管线为空 |
| `vertex_entry_point` | 顶点段的 SPIR-V 入口名。翻译库产出的码流一律是 `main` |
| `task_spirv`、`task_spirv_size`、`task_entry_point` | 任务段（放大段）的三项，只在网格段给出时接受；没有时依次为 `NULL`、0、`NULL` |
| `mesh_spirv`、`mesh_spirv_size`、`mesh_entry_point` | 网格段的三项。顶点段与网格段恰好给一个；没有网格段时依次为 `NULL`、0、`NULL` |
| `hull_spirv`、`hull_spirv_size`、`hull_entry_point` | 外壳段的三项。没有外壳段时依次为 `NULL`、0、`NULL`；给出时码流规则与顶点段相同 |
| `domain_spirv`、`domain_spirv_size`、`domain_entry_point` | 域段的三项。没有域段时依次为 `NULL`、0、`NULL`；给出时规则同外壳段。两段成对：同时给出或同时为空 |
| `geometry_spirv`、`geometry_spirv_size`、`geometry_entry_point` | 几何段的三项。没有几何段时依次为 `NULL`、0、`NULL`；给出时码流规则与顶点段相同 |
| `fragment_spirv`、`fragment_spirv_size`、`fragment_entry_point` | 片元段的三项。没有片元段时依次为 `NULL`、0、`NULL`；给出时码流规则与顶点段相同 |
| `binding_layouts` | 同一逻辑设备上建好的四套描述符集布局。四个句柄都必须已建出 |
| `push_constant_size` | 推常量字节数。0 表示没有推常量；给出的各段各交一条同样长度的范围 |
| `state` | 图形状态子集（`struct panvk_d3d12_gfx_state`），不可为空 |
| `xfb` | 流输出表（`struct panvk_d3d12_xfb_plan`），可以为空。空指针与项数为 0 的表都表示这条管线没有流输出；表非空时施加在最后一个光栅化前的阶段：有几何段时是几何段，没有几何段而有域段时是域段，其余是顶点段 |
| `view_mask` | 渲染通道的视图掩码，0 表示单视图 |
| `primitive_inputs`、`primitive_input_count` | 网格管线像素段按图元取值的输入（最多 32 项）；顶点管线传空与 0 |
| `spec_info` | 各段共用的特化信息，可以为空 |
| `capture_ir` | 为真时给出的每一段都带 `VK_SHADER_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_MESA`（各段多留一份反汇编）；为假时不带。取值规则同计算入口：桥按前端的反汇编快照传，单测传 `false` |
| `out_vertex_shader`、`out_hull_shader`、`out_domain_shader`、`out_geometry_shader`、`out_fragment_shader` | 交出各段的着色器对象；缺席的段交出 `NULL`。五项都不可为空 |
| `out_task_shader`、`out_mesh_shader` | 交出任务段与网格段的着色器对象；可以为空（调用方不要这两段的对象时） |
| `out_info` | 交出各段的摘要（`struct panvk_d3d12_gfx_shader_info`）。不可为空 |

| 返回 | 条件 |
|---|---|
| `VK_SUCCESS` | 编成，六个输出都已填好 |
| `VK_ERROR_INITIALIZATION_FAILED` | 参数为空、可选的某段三项只给一部分、外壳与域两段只给一段、布局缺一套、状态字段不合法、任一份码流的头不合法，或流输出表与 NIR 对不上 |
| `VK_ERROR_UNKNOWN` | 任一份码流经 `vk_spirv_to_nir` 返回 `NULL`。调试版不中断进程（`skip_os_break_in_debug_build`） |
| `VK_ERROR_FEATURE_NOT_PRESENT` | 任一份码流声明了内部逻辑设备未启用的 SPIR-V 能力；几何段给出而 `geometryShader` 未启用；外壳与域两段给出而 `tessellationShader` 未启用 |
| `VK_ERROR_OUT_OF_HOST_MEMORY` | 分配按逻辑设备计算能力集的物理设备视图失败 |
| 编译器的 `VkResult` | `shader_ops->compile` 失败，原样返回。给出的段多于一段时这一行按链接失败写，只有顶点段时按编译失败写：PanVK 没有单独的链接入口，各段在同一调用里链接 |

## `panvk_d3d12_internal_gfx_shader_destroy`

`device` 为空时什么也不做；五段各自为空时跳过该项。按编译的相反次序收回：片元、几何、域、外壳、顶点，各转调 `panvk_d3d12_internal_shader_destroy`。

## 图形状态子集与摘要结构

`struct panvk_d3d12_gfx_state`：

| 字段 | 含义 | 合法取值 |
|---|---|---|
| `topology` | 具体的 Vulkan 拓扑 | `VK_PRIMITIVE_TOPOLOGY_POINT_LIST`（1）到 `TRIANGLE_FAN`（6）；带邻接的拓扑与补片列表拒绝 |
| `render_target_count` | 本次管线绑定的渲染目标个数 | 0 到 `PANVK_D3D12_GFX_RENDER_TARGET_COUNT`（8） |
| `render_target_formats[8]` | 渲染目标格式 | 0 到 `render_target_count-1` 项；`VK_FORMAT_UNDEFINED` 表示空附件（D3D12 的 `UNKNOWN`、不能作颜色附件的格式，或管线没有像素着色器），Vulkan 允许；未用到的项不读 |
| `rasterization_samples` | 采样数 | 1、2、4、8、16；其余拒绝 |
| `alpha_to_coverage_enable` | alpha 转覆盖 | 任意布尔值，不参与编译 |

字段是否参与编译，以及传进 `vk_graphics_pipeline_state` 的最小状态子集，见 [design.md](design.md) 的"编译所需的状态子集"。

`struct panvk_d3d12_gfx_shader_info`：

| 字段 | 含义 | 取值来源 |
|---|---|---|
| `vertex_binary_size` | 顶点段的 Mali 二进制字节数 | 硬件变体（`variants[0]`）的 `bin_size` |
| `fragment_binary_size` | 片元段的 Mali 二进制字节数；没有片元段时为 0 | 片元变体的 `bin_size` |
| `vertex_shared_size` | 顶点段的共享内存字节数 | 硬件变体的 `info.wls_size` |
| `fragment_shared_size` | 片元段的共享内存字节数；没有片元段时为 0 | 片元变体的 `info.wls_size` |
| `has_fragment` | 这次编译有没有片元段 | 调用参数 |
| `vertex_writes_point_size` | 顶点段有没有写点大小 | 硬件变体的 `info.vs.writes_point_size` |

顶点段编出硬件与软件两个变体，摘要取实际绘制的硬件变体。`vertex_writes_point_size` 为假时，PanVK 绘制点图元按 1.0 补缺省点大小，编译不为它补指令。

## 信息结构

`struct panvk_d3d12_shader_info`，大小 20 字节，五个 `uint32_t`：

| 字段 | 偏移 | 含义 | 取值来源 |
|---|---|---|---|
| `binary_size` | 0 | Mali 二进制的字节数 | 变体的 `bin_size`。空程序为 0 |
| `workgroup_x` | 4 | 工作组第一维 | 变体的 `cs.local_size.x`，即 SPIR-V 声明的 `numthreads` |
| `workgroup_y` | 8 | 工作组第二维 | 同上 `.y` |
| `workgroup_z` | 12 | 工作组第三维 | 同上 `.z` |
| `shared_size` | 16 | 共享内存（workgroup 变量）字节数 | 变体 `info` 的 `wls_size` |

- 两个 api 单测核对结构的大小是 20 字节。前端按字段名取用，不用偏移。
- 二进制本身在着色器对象里，这个结构只给长度。空程序（一条指令也没有）的长度是 0，理由见 [design.md](design.md) 的"空程序"。

## 日志行

每一行都以 `panvk_d3d12:` 开头。同一原因仅写第一次，之后只计数。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `panvk_d3d12: shader compile rejected: device is <NULL 或 valid>, spirv is <NULL 或 valid>, entry_point is <NULL 或 valid>, binding_layouts is <NULL 或 valid> (set layouts <valid 或 incomplete>), out_shader is <NULL 或 valid>, out_info is <NULL 或 valid>; the call needs non-null objects and four built set layouts` | 参数不合法 | 只写第一次 |
| `panvk_d3d12: shader compile rejected: stage 0x<n>; only VK_SHADER_STAGE_COMPUTE_BIT (0x20) is supported` | 阶段不是计算 | 只写第一次 |
| `panvk_d3d12: shader compile rejected: spirv_size <n>, first word 0x<8 位>; the stream needs at least 20 bytes, a multiple of 4 and the SPIR-V magic 0x07230203` | 码流头不合法 | 只写第一次 |
| `panvk_d3d12: shader compile rejected: stage 0x<n>, spirv_size <n>: the module declares OpCapability <能力名> (<编号>), which the internal logical device does not enable (the physical device reports it)` | 内部逻辑设备未启用该能力，物理设备报告它 | 每个能力编号只写第一次 |
| `panvk_d3d12: shader compile rejected: stage 0x<n>, spirv_size <n>: the module declares OpCapability <能力名> (<编号>), which the internal logical device does not enable (the physical device does not report it either)` | 内部逻辑设备未启用该能力，物理设备也不报告 | 每个能力编号只写第一次 |
| `panvk_d3d12: shader compile capability view allocation failed: device <指针>, spirv_size <n>, allocation size <n>` | 按逻辑设备计算能力集时分配视图失败，返回 `VK_ERROR_OUT_OF_HOST_MEMORY` | 只写第一次 |
| `panvk_d3d12: shader compile rejected: stage 0x<n>, spirv_size <n>, entry_point "<名字>": translating SPIR-V to NIR failed` | `vk_spirv_to_nir` 回空 | 只写第一次 |
| `panvk_d3d12: shader compile failed: stage 0x<n>, entry_point "<名字>", compiler returned <n>` | 编译器返回失败，行末是 `VkResult` 的数值 | 只写第一次 |

`vk_spirv_to_nir` 自己也会写行：它把 SPIR-V 的调试回调换成自己的，解析失败时打出 `SPIR-V parsing FAILED` 与出错位置。上一条 `translating SPIR-V to NIR failed` 与它相邻，读日志时按两行的先后配对。

图形入口的日志行同样以 `panvk_d3d12:` 开头，同一原因仅写第一次，之后只计数：

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `panvk_d3d12: graphics shader compile rejected: device is <NULL 或 valid>, vertex spirv is <…>, vertex entry_point is <…>, fragment spirv is <…>, fragment entry_point is <…>, binding_layouts is <…> (set layouts <valid 或 incomplete>), state is <…>, out_vertex_shader is <…>, out_fragment_shader is <…>, out_info is <…>; the call needs non-null objects, four built set layouts, a non-null state and a vertex SPIR-V stream, and the fragment stage needs both of its SPIR-V stream and entry point or neither` | 参数不合法，含片元段只给一项 | 只写第一次 |
| `panvk_d3d12: graphics shader compile rejected: state topology 0x<n>; the accepted topologies are VK_PRIMITIVE_TOPOLOGY_POINT_LIST (0x1) through VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN (0x6)` | 拓扑不合法 | 只写第一次 |
| `panvk_d3d12: graphics shader compile rejected: state render_target_count <n>; at most 8 render targets are accepted` | 渲染目标个数超过 8 | 只写第一次 |
| `panvk_d3d12: graphics shader compile rejected: state rasterization_samples 0x<n>; only 1, 2, 4, 8 and 16 samples are accepted` | 采样数不在 1、2、4、8、16 | 只写第一次 |
| `panvk_d3d12: graphics shader compile rejected: vertex SPIR-V stream, spirv_size <n>, first word 0x<8 位>; the stream needs at least 20 bytes, a multiple of 4 and the SPIR-V magic 0x07230203` | 顶点段的码流头不合法 | 只写第一次 |
| `panvk_d3d12: graphics shader compile rejected: fragment SPIR-V stream, spirv_size <n>, first word 0x<8 位>; …` | 片元段的码流头不合法（后半句与上一条相同） | 只写第一次 |
| `panvk_d3d12: graphics shader compile rejected: <vertex 或 fragment> stage, spirv_size <n>, entry_point "<名字>": translating SPIR-V to NIR failed` | 该段的 `vk_spirv_to_nir` 回空 | 只写第一次 |
| `panvk_d3d12: graphics shader link failed: vertex entry_point "<名字>", hull entry_point "<名字或 (none)>", domain entry_point "<名字或 (none)>", geometry entry_point "<名字或 (none)>", fragment entry_point "<名字或 (none)>", compiler returned <n>` | 给出的段多于一段而这次编译调用失败；缺席的段在日志里写 `(none)` | 只写第一次 |
| `panvk_d3d12: graphics shader compile failed: vertex stage, entry_point "<名字>", compiler returned <n>` | 只有顶点段的编译调用失败 | 只写第一次 |

## 前端编译入口的返回码

D3D12 前端的后端编译入口（mesa 的 `src/panfrost/d3d12/d3d12_shader_panvk.c`，经设备后端表的 `shader_compile` 与 `gfx_shader_compile` 调用）不扫描码流，把 `VkResult` 折成 `HRESULT`：`VK_SUCCESS` 为 `S_OK`，内存不足为 `E_OUTOFMEMORY`，`VK_ERROR_FEATURE_NOT_PRESENT`（码流声明了内部逻辑设备未启用的 SPIR-V 能力）为 `E_NOTIMPL`，其余为 `E_FAIL`。能力未启用时 PanVK 一侧按物理设备是否报告它写两种原因之一：

```
panvk_d3d12: shader compile rejected: stage 0x<阶段>, spirv_size <字节数>: the module declares OpCapability <能力名> (<编号>), which the internal logical device does not enable (the physical device reports it)
panvk_d3d12: shader compile rejected: stage 0x<阶段>, spirv_size <字节数>: the module declares OpCapability <能力名> (<编号>), which the internal logical device does not enable (the physical device does not report it either)
```

图形入口另把拓扑类型与采样数换成 Vulkan 值：补片与表外的拓扑类型换成 `VK_PRIMITIVE_TOPOLOGY_MAX_ENUM`，表外的采样数换成 0，交编译入口按非法值拒绝；换算之前先写出 D3D12 的原值：

```
d3d12_panvk_gfx_shader_compile: PrimitiveTopologyType=<值> has no Vulkan topology (patch or outside D3D12DDI_PRIMITIVE_TOPOLOGY_TYPE), the compile entry rejects it
d3d12_panvk_gfx_shader_compile: SampleDesc.Count=<值> is not 1, 2, 4, 8 or 16, the compile entry rejects it
```

拓扑类型 0（未指定）换成三角形列表，与图形管线状态把 0 按三角形处理的口径一致。

## 编译登记

| 项 | 取值 |
|---|---|
| 静态库 | `d3d12_panvk_dev_shader`（`src/panfrost/d3d12/meson.build`） |
| 源文件 | `src/panfrost/vulkan/panvk_d3d12_shader.c`、`src/panfrost/vulkan/panvk_d3d12_gfx_shader.c`、`src/panfrost/vulkan/panvk_d3d12_bind.c`、`src/panfrost/vulkan/panvk_d3d12_cmd_shader.c` |
| 编译参数 | `no_override_init_args`、`-DPAN_ARCH=10`、主仓库 `driver/` 的 `-I` |
| 包含目录 | `include`、`src`、`src/panfrost`、`src/panfrost/vulkan` |
| 依赖 | 与内部设备那份库相同：`dep_libdrm`、`idep_nir`、`idep_pan_packers`、`panvk_deps`、`idep_vulkan_util`、`idep_vulkan_runtime_headers`、`idep_vulkan_wsi_headers`、`idep_mesautil` |
| 链接方 | `rk3588gpu_umd12.dll` 与全部 D3D12 单测，经 `d3d12_panvk_dev_link` |

- 单测名 `D12-DXIL-HOOK`，可执行文件 `d3d12_shader_compile_test`，源文件 `tests/d3d12_shader_compile_test.c` 与 `tests/d3d12_fake_kmod.c`，链接语言 `cpp`（翻译库是 C++），依赖里另有 `dxil_spirv_dep`。
- 图形一至五段的单测名 `D12-GSH-COMP`，可执行文件 `d3d12_gfx_shader_compile_test`，源文件 `tests/d3d12_gfx_shader_compile_test.c` 与 `tests/d3d12_fake_kmod.c`，链接行与依赖同上。
- `-DPAN_ARCH=10` 的取值与字段偏移见 [design.md](design.md) 的"编译登记与 `PAN_ARCH`"。

## 假 kmod 设备

`tests/d3d12_fake_kmod.c`、`.h` 是单测共用的假 kmod 设备：一张假的 `pan_wddm` 传输表加一个记录 `free` 的分配器，用 `pan_wddm_kmod_dev_create_with_xport` 建出真的 kmod 设备。

| 成员 | 含义 |
|---|---|
| `props` | 为真时按 `DEV_QUERY` 的类型填开发板实测的应答；为假时保持全 0，物理设备在查 GPU 型号处停下 |
| `escape_xport` | 只实现 `escape` 的表，建预设设备够用 |
| `full_xport` | 另实现 VM、分配、CPU 映射与驻留的表，建拆逻辑设备与上传着色器要用 |
| `escapes` | `escape` 的调用次数。建预设设备用掉 4 次 |
| `frees`、`freed_dev` | 分配器的 `free` 次数与最后一次的指针 |
| `watched_dev`、`watched_frees` | 盯住一个设备时的 `free` 次数（kmod 的分配器也分配 VM 与 BO 对象，`frees` 的总数不能直接当"销毁了几个设备"用） |
| `hallocation`、`allocs`、`alloc_frees` | 假分配句柄的起点、`create_allocation2` 建成的分配数与 `destroy_allocation2` 销毁的分配数 |
| `map_mem` | 1 MiB 的假 CPU 映射区。结构要放静态区或堆上，不放栈上 |

- 开发板实测的适配器 LUID 是 `0x00000000004455BA`。开发板实测的 `DEV_QUERY` 应答（GPU 号 `0xa8670005`、核心掩码 `0x50005`、`MEM_FEATURES` `0x301` 等）与假设值的分界写在 `d3d12_fake_kmod.c` 的文件头。
- 内部设备的单测 `D12-PVK-DEV` 用的就是这一份，用例与加入本节之前相同。

## 导出与大小

`rk3588gpu_umd12.dll` 仍只导出 `OpenAdapter12`。计算入口与图形入口都由前端的后端表调用；`panvk_d3d12_gfx_shader.c` 的目标文件随静态库 `d3d12_panvk_dev_shader` 链进 DLL。两个架构的实体大小随各模块的改动变化，本文件不记与加入图形入口之前的差值，也不列旧的字节数；需要时按构建产物核对。

## 术语

本模块的术语见 [README.md](README.md) 的术语表。
