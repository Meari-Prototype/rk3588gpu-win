# 光线追踪的设计

本文件写光线追踪的实现：D3D12 与 PanVK 的分工、BVH 的格式与布局、构建分成哪几遍、工具可视化的解码、软件遍历与栈怎样工作、光线查询的状态机怎样落到着色器代码、不透明度微图、命中对象、D3D12 的结构怎样换成 Vulkan 的结构、加速结构 SRV、屏障、能力与 `RK_VK_RT` 开关、Vulkan 一侧的加速结构与光线查询、D3D12 的状态对象、追加与经 `ExecuteIndirect` 的派发、PanVK 一侧的光线追踪管线，以及仍缺的功能。接口、结构字段与日志行见 [reference.md](reference.md)，规范条文与实测行为见 [platform.md](platform.md)。

## 概述

Mali-G610 没有光线追踪单元。加速结构的构建、遍历与光线查询都在计算着色器里完成：BVH 由 Vulkan 公共运行时的构建着色器与 PanVK 自己写的四份着色器建出，遍历与求交由 NIR 生成的软件代码执行。

D3D12 一侧只做三件事：把 DDI 的结构核对并换成不含 Vulkan 头的中立结构，把 GPU 地址经地址查找表换成堆缓冲加偏移，再经后端表调用 PanVK 一侧。PanVK 一侧把中立结构换成 Vulkan 的结构，调用公共运行时的构建入口与 PanVK 自己的拷贝入口。

`RaytracingTier` 回答 1.2，没有测试开关。层级 1.0 的内容是光追管线：状态对象、着色器表与 `DispatchRays`；层级 1.1 另加 `AddToStateObject`、经 `ExecuteIndirect` 的 `DispatchRays`、`GeometryIndex()`、两个跳过图元的光线标志与管线配置 1；层级 1.2 另加不透明度微图与着色器执行重排两项。三份内容都已实现，因此后端报光追管线时如实回答 1.2，不报时回答 0 并写原因（三份依据见"能力与开关"）。两项经 PanVK 的两个 Vulkan 扩展实现，D3D12 一侧经内部接口复用：不透明度微图（"不透明度微图"）与光追的命中对象（"命中对象"）。层级回答 12 之后，"报光追就要报着色器模型 6.3"与"报层级高于 1.0 就要 6.5"两条一致性下限生效；本驱动报出的最高着色器模型是 6.9，两条都满足。

## 分层

| 层 | 做什么 | 代码 |
|---|---|---|
| D3D12 前端 | 核对 DDI 入参、换算成中立编号、把地址换成堆缓冲与偏移、录命令、写原因 | `d3d12_rt_rules.h`、`d3d12_cmd_rtas.c`、`d3d12_query_area.c`、`d3d12_buffer_view.c` |
| D3D12 前端（光追管线） | 整理状态对象的子对象、按函数摘要取关联、逐导出译成 SPIR-V、取标识与栈大小、录 `SetPipelineState1` 与 `DispatchRays` | `d3d12_rtso_rules.h`、`d3d12_rt_state_object.c`、`d3d12_cmd_rays.c`、`d3d12_shader_dxil.c` |
| 后端表 | 十六个入口的声明与 PanVK 一侧的实现，前端与 PanVK 之间的唯一接口：加速结构五个、不透明度微图三个 | `d3d12_rt_backend.h`、`panvk_d3d12.h`（子头 `panvk_d3d12_api_rt.h`）、`panvk_d3d12_rt.c`、`panvk_d3d12_rt_pipeline.c` |
| PanVK | 布局函数、构建操作表、四个命令钩子、四个拷贝入口、两个查询、软件遍历、微贴图对象与构建、命中对象的降低、扩展与特性、光线追踪管线 | `panvk_vX_acceleration_structure.c`、`bvh/`、`panvk_nir_rt.c`、`panvk_nir_lower_ray_queries.c`、`panvk_nir_lower_hit_objects.c`、`panvk_vX_micromap.c`、`panvk_micromap.c`、`panvk_rt_pipeline.h`、`panvk_vX_rt_pipeline.c`、`panvk_nir_rt_pipeline.c`、`panvk_nir_rt_calls.c`、`csf/panvk_vX_cmd_trace_rays.c`、`panvk_vX_physical_device.c` |
| 公共运行时 | 叶结点、莫顿码、基数排序、内部结点（LBVH、PLOC、HPLOC）、管线缓存 | mesa 的 `src/vulkan/runtime/vk_acceleration_structure.c`、`src/vulkan/runtime/bvh/`、`src/vulkan/runtime/radix_sort/` |

- 前端不含 Vulkan 头。中立编号的取值与 Vulkan 的同名枚举相同，后端一侧用编译期断言核对两边同值后直接取值，换算表只有一份。
- 后端表的"光线追踪"一节只追加，不改动别的节。前端与 PanVK 都编在同一份 DLL 里，两侧之间没有导出表。
- 与 vkd3d-proton 不同：vkd3d-proton 只有公开的 Vulkan API，必须建真的 `VkAccelerationStructureKHR` 并按地址缓存视图。本驱动静态链接 PanVK，加速结构对象按地址在栈上临时搭出，没有视图的寿命问题。

## BVH 格式与布局

格式照 RADV 的 GFX10 一支（RADV 在没有硬件求交指令时用这一格式做软件遍历）：四叉树，内部结点是 `box32`，叶结点按几何类型分三种。格式头是 `src/panfrost/vulkan/bvh/pan_bvh.h`，C 一侧与四份计算着色器共用这一份定义，字段只用 C 与 GLSL 都认识的基本类型，偏移与大小用编译期断言固定。

### 加速结构的头部

头部 112 字节，字段偏移见下表。整个头部在结构的最前面；底层结构的头部之后是几何表（每份几何 16 字节），再之后是父链接、根结点、叶结点与其余内部结点。顶层结构不放几何表。

| 偏移 | 字段 | 内容 |
|---|---|---|
| 0 | `bvh_offset` | 根结点相对加速结构起点的偏移，64 字节对齐 |
| 4 | `root_flags` | 根结点的不透明标志，省去一次经 `bvh_offset` 的间接 |
| 8 | `aabb` | 整棵 BVH 的包围盒（6 个浮点数，24 字节） |
| 32 | `compacted_size` | 压缩后的大小，也是结构本体的大小 |
| 40 | `serialization_size` | 序列化后的大小，含 56 字节序列化头与底层指针数组 |
| 48 | `copy_dispatch_size[3]` | 拷贝着色器的派发大小，x 维按 16 × 64 字节一组 |
| 60 | `internal_node_end` | 已用内部结点的终点，相对 `bvh_offset`：编码一遍分配内部儿子结点的计数器 `dst_node_offset` 的终值。占用头部 4 字节的填充位 |
| 64 | `size` | 结构本体实际占用的字节数，即当前大小查询的结果：带 `ALLOW_COMPACTION` 时等于头部一遍计算的 `compacted_size`，可能小于预建大小；不带时等于布局函数的 `size`，即预建大小 |
| 72 | `geometry_type` | `VkGeometryTypeKHR` 的取值 |
| 76 | `geometry_count` | 几何个数（顶层结构为 0） |
| 80 | `instance_offset` | 顶层结构存实例叶结点的起点，相对加速结构起点；底层结构存 OMM 链接表的偏移，0 表示没有几何带 OMM 链接（"不透明度微图"）。两种用途不同时出现 |
| 88 | `instance_count` | 实例叶结点的个数，底层结构为 0 |
| 96 | `build_flags` | `VkBuildAccelerationStructureFlagsKHR` 的取值 |
| 100 | `d3d12_current_size` | D3D12 `CURRENT_SIZE` 报的值（32 位）：构建时写布局函数的 `size`（预建大小，与是否带 `ALLOW_COMPACTION` 无关）；压缩与反序列化改写成 `compacted_size`；克隆、序列化与异地更新原样带过去。占用头部末尾原本的 4 字节对齐空位，头部大小不变 |
| 104 | `tools_decoded_size` | 工具可视化的解码结果字节数，64 位，按几何描述在录构建时算好：底层三角形 `8 + 56 × 几何份数 + 80 × 带 OMM 链接的几何份数 + 36 × 图元数`（那 80 字节是解码缓冲里给每份带 OMM 链接的几何另写的两段描述）、底层 AABB `8 + 56 × 几何份数 + 24 × 图元数`、顶层 `8 + 64 × 实例个数`，图元数与实例个数都含未启用的 |

`size` 的取法与 RADV、ANV 相同（两者的 `header.comp` 与 C 一侧都把 `size` 写成压缩后的实际大小），Vulkan 的 `VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR` 读它。Vulkan 对这一查询的规定是"the number of bytes required by the acceleration structure"，克隆的目标只须"at least as large as the queried VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR size" [参考: ext-src\vulkan-docs\chapters\accelstructures.adoc:2729-2732、2961-2964]，不要求等于预建大小。

D3D12 的 `CURRENT_SIZE` 不读 `size`，读 `d3d12_current_size`。DXR 规范的规定是："If the acceleration structure hasn't had a compaction operation performed on it, this size is the same one reported by GetRaytracingAccelerationStructurePrebuildInfo(), and if it has been compacted this size is the same reported for postbuild info with D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE" [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4797]。`size` 对带 `ALLOW_COMPACTION` 的结构在构建后就是压缩后大小，小于预建大小，与这条规定不符，因此另设一个字段。vkd3d-proton 把 `CURRENT_SIZE` 直接换成 Vulkan 的当前大小查询 [参考: ext-src\vkd3d-proton\libs\vkd3d\acceleration_structure.c:387-396]，在本驱动上会得到压缩后大小，本驱动不照它。反序列化的结果按压缩后大小报：序列化数据里只有结构本体（`compacted_size` 字节），应用按 `DeserializedSizeInBytes` 分配目标，报预建大小会超出目标的实际占用（规范没有写反序列化的情况，这一条是推断）。

头部的三个大小字段与 D3D12 序列化头的三个字段逐项对应：`serialization_size` 对 `SerializedSizeInBytesIncludingHeader`，`compacted_size` 对 `DeserializedSizeInBytes`，`instance_count` 对 `NumBottomLevelAccelerationStructurePointersAfterHeader`。

### 三类叶结点与内部结点

| 结点 | 大小 | 字段 |
|---|---|---|
| 三角形叶 | 64 | `coords[3][3]`（物体空间三个顶点）、`reserved[3]`（偏移 36，`reserved[0]` 是 OMM 下标或特殊下标、`reserved[1]` 为 1 表示这个三角形带 OMM 链接）、`triangle_id`（偏移 48）、`geometry_id_and_flags`（偏移 52，低 28 位是几何号、最高位是不透明标志） |
| 程序化图元叶 | 64 | `primitive_id`（偏移 0）、`geometry_id_and_flags`（偏移 4），其余留空 |
| 实例叶 | 128 | `bvh_ptr`（偏移 0，底层结构的根结点号，高位放标志）、`custom_instance_and_mask`（偏移 8，低 24 位是实例号、高 8 位是可见性掩码）、`sbt_offset_and_flags`（偏移 12，低 24 位是 sbt offset、高 8 位是实例标志）、`wto_matrix`（偏移 16，世界到物体）、`instance_id`（偏移 64）、`bvh_offset`（偏移 68）、`otw_matrix`（偏移 80，物体到世界） |
| 内部结点 `box32` | 128 | `children[4]`（偏移 0，四个子结点号）、`coords[4]`（偏移 16，四个子结点的包围盒）、`flags`（偏移 112，每 8 位一个子结点） |
| 内部结点 `box16` | 64，占一个 128 字节的槽 | `children[4]`（偏移 0，与 `box32` 同位）、四个子结点的 f16 包围盒（偏移 16，每个 12 字节，取整时下界向下、上界向上） |

- 两种矩阵都是行主序的 3×4 矩阵，与 `VkTransformMatrixKHR` 同布局。`wto_matrix` 是物体到世界变换的逆，遍历进入实例时用它把光线的起点与方向变换到物体空间。
- 无效的子结点号写 `0xffffffff`，对应的包围盒写 NaN。遍历按 NaN 判这一格无效。
- 结点类型 4 是 `box16`，只在旋钮 `RK_VK_RT_BOX16` 为 1 时产生，缺省不产生（依据见"性能的取法"），这时内部结点只有 `box32`。产生时照 RADV 逐个内部儿子判：f16 保守取整后的表面积小于 f32 的 1.5 倍时编成 `box16`；根结点、AABB 几何的整个底层结构与带 `ALLOW_UPDATE` 的结构一律 `box32`（可视化解码从父结点的包围盒读 AABB 叶的包围盒，四叉折叠又可能把更下层的 AABB 叶提成儿子，所以整棵不用；更新一遍只改写 `box32`）。它仍占一个 128 字节的槽，布局函数、预建大小、可视化解码的步长、拷贝与序列化都不变；遍历按类型号的第 0 位区分 `box32`（5）与 `box16`（4），`box16` 一支把包围盒换成 f32 后走同一个 slab 测试。几何的描述写在头部之后的几何表里（布局照 RADV 的 `radv_accel_struct_geometry_info`），供工具可视化按几何号与图元号定位数据；RRA 的叶序号不写，解码用不到它。三类叶结点按 64 或 128 字节的固定步长排列，拷贝与遍历按步长处理，不读几何表。

### 结点号与父链接

- 结点号是 32 位：偏移（相对 `bvh_offset`）除以 8，再或上低 3 位的结点类型。三角形为 0、`box32` 为 5、实例为 6、程序化图元为 7。
- 结点号与 GPU 地址的换算与 RADV 相同：`addr_to_node` 把地址右移 3 位并取 45 位掩码，`node_to_addr` 清掉低 3 位后左移 3。结点号只有 32 位，高位在赋值时丢弃。
- 父链接每 64 字节 BVH 一项，都是 32 位结点号，紧挨 `bvh_offset` 之前按下标倒着放。遍历的栈溢出时用父链接找回待访问的结点。
- 遍历的状态变量与栈里存相对当前 BVH 基址的结点号，基址存"BVH 起点地址右移 3 位"。两者相加就是取地址要的绝对编码结点号，子结点号与父链接因此按编码时的相对值原样进出。

### 结构大小的算式

布局函数是 `panvk_as_layout`（`panvk_acceleration_structure.h`），纯整数运算，主机单测逐个核对：

```
internal_count = leaves × 4 ÷ 6 + 1            （整数除法）
bvh_size       = leaf_size × leaves + 128 × internal_count
geometry_size  = 16 × geometries               （顶层结构为 0）
omm_table_size = 16 × geometries               （只有底层结构带 OMM 链接时）
bvh_offset     = 向上取整到 64(112 + geometry_size + omm_table_size + bvh_size ÷ 64 × 4)
leaf_offset    = bvh_offset + 128
internal_offset = leaf_offset + leaf_size × leaves
size           = internal_offset + 128 × (internal_count − 1)
serialization_size = size + 56 + 8 × instance_count
```

- `leaf_size` 按几何类型取 64（三角形、程序化图元）或 128（实例）。
- 根结点是第一个 `box32`，叶结点按应用的顺序排在它后面，其余内部结点再排在叶结点之后。
- 内部结点按叶数的 4 ÷ 6 预留，与 RADV 的算式相同。父链接、几何表与对齐的余量都计入 `bvh_offset`。
- OMM 链接表紧跟在几何表之后，每份几何一项 16 字节（OMM 数组地址、标志、保留），只在底层结构有几何带 OMM 链接时存在（"不透明度微图"）。不带链接的结构布局、大小与编码结果与没有这张表时逐字节相同。
- 几何表每份几何 16 字节，四项依次是 `primitive_count`（这份几何的图元数，含未启用的）、`flags`、`type` 与 `primitive_base`（前面各份几何的图元数之和）。`primitive_base` 是本驱动比 RADV 多的一项，解码时不必逐线程求前缀和。本驱动一律写这张表，RADV 只在打开 RRA 抓取时写：应用随时可能对任一结构要可视化，构建时没有标志可查。
- 顶层结构不放表：实例描述就是可视化的全部内容，头部的 `geometry_count` 为 0。

| 叶数 | 三角形 size | 程序化图元 size | 实例 size |
|---|---|---|---|
| 0 | 320 | 320 | 256 |
| 1 | 384 | 384 | 384 |
| 3 | 768 | 768 | 960 |
| 4 | 832 | 832 | 1088 |
| 7 | 1344 | 1344 | 1792 |
| 100 | 16064 | 16064 | 22848 |
| 1000 | 158848 | 158848 | 226880 |

表的取值是几何份数为 1 的情形。几何份数增加时底层结构另加 16 字节乘份数的表与随之的对齐余量：两份几何、两个三角形的一份是大小 576、`bvh_offset` 192。

预建信息的 `ResultDataMaxSizeInBytes` 就是 `size`。D3D12 要求加速结构按 256 字节对齐摆放，预建信息的日志行另写出向上取整到 256 的值，供应用在缓冲里连续摆放。

## 构建的几遍

一次构建按下面的次序执行。前四遍由公共运行时派发，第五、六遍由本驱动的构建操作表派发。

1. 叶结点一遍（`leaf.comp`）：把几何描述换成中间表示的叶结点（`vk_ir_triangle_node`、`vk_ir_aabb_node`、`vk_ir_instance_node`），顶层结构的叶结点是实例，底层结构的叶结点是三角形或程序化图元。叶结点的图元号、几何号与不透明位在这一遍填入。
2. 莫顿码一遍（`morton.comp`）：按叶结点包围盒的中心算 24 位莫顿码，与叶序号组成 64 位排序键。
3. 基数排序一遍（`radix_sort`）：对 64 位键排序。配置按子组宽 16 取：`keyval_dwords = 2`，各步的工作组大小 2^8，`fill` 每块 8 行，`histogram` 与 `scatter` 每块 14 行，三处的子组宽都是 16。`scatter` 一步缺省用投票模拟 `match`，不需要 `GL_NV_shader_subgroup_partitioned`。`nonsequential_dispatch` 取真（照 lavapipe）：`scatter` 的工作组按全局原子计数器领分块号，前缀回看等的都是已在执行的工作组，不依赖硬件按工作组号递增发出工作组。
4. 内部结点一遍：拓扑按下列条件选一种，都是公共运行时的着色器。
   - 叶数不超过 4 时用 LBVH。
   - 顶层结构一律用 PLOC；底层结构带 `PREFER_FAST_BUILD` 或 `ALLOW_UPDATE` 时用 LBVH，其余用 PLOC。
   - 旋钮 `RK_VK_RT_BUILD` 给出一侧的拓扑时，驱动的钩子 `panvk_as_get_build_config` 按 `panvk_as_pick_build_type` 改写：更新模式、叶数不超过 4、该一侧为 `auto` 时保留上面的选择，否则取旋钮的拓扑。缺省 `auto,auto`，即上面两条（依据见"性能的取法"）。
   - HPLOC 不用。它的三份共享数组按子组宽定长，搜索循环里有一次下标为 -16 的先读后判；开发板实测这次读取越过工作组共享内存的映射、触发页错误；Mali 的工作组共享内存在显存里，经 load-store 缓存访问，越界读落到映射之外 [推断]。改它要改公共运行时的着色器，`hploc` 按旋钮的非法值处理。
5. 编码一遍（`panvk` 的 `encode.comp`）：把中间表示的结点写成四叉 `box32` 与三类叶结点。一个调用者编一个叶结点，内部结点倒着编；这一遍同时写父链接，并填头部的 `bvh_offset`、`root_flags` 与根结点包围盒。派发按组大小 64 向上取整，着色器自己判越界，叶结点为 0 时仍派一组，让根结点写出来。
   - 内部结点的分配：中间头部的 `dst_node_offset` 是分配计数器，每个内部儿子原子加一个 `box32`。公共运行时写中间头部时它是 0，驱动在编码派发之前用 `write_buffer_cp` 写起点：第一个内部结点（根结点与全部叶结点之后）相对 `bvh_offset` 的偏移，照 RADV 的 `radv_encode_as`。头部一遍用它的终值加 `bvh_offset` 得压缩后大小。
   - 父子之间的等待：处理非根内部结点的调用者等父结点经 `bvh_offset` 写来结点号（要编码）或 `VK_NULL_BVH_OFFSET`（已被父结点拆开）。等待的写法照 ANV：没等到的调用者越过编码一段走到循环尾，不用 `continue` 跳回循环头。原因：Mali 的分支汇合按程序计数器选执行的线程，同一子组里没等到的调用者若跳回循环头，程序计数器总比要写结点号的父结点调用者小，父结点调用者一直轮不到执行，子组永不结束 [推断]。`bvh_offset` 的读与写用原子操作，在二级缓存完成，不依赖各核一级缓存之间的一致性 [推断]。
   - 各遍对派发次序的要求：编码一遍的调用者只等结点号更小的父结点，父结点的调用者号更小；PLOC 的工作组按全局计数器领任务，只在单个调用者里自旋等前一阶段做完，已领到的任务都在已发出的工作组里。两者都只要求"已开始的工作组能继续执行、调用者号小的工作组先于或同时于调用者号大的发出"，不要求整个派发的工作组同时驻留。长派发拆分按线性工作组序切片、各片依次提交，满足这两条；PLOC 的工作组在第一片里做完全部阶段，后面各片的工作组领到无效任务号即退出。Mali 按工作组号递增发出工作组、自旋的调用者不阻塞同核的其它线程束，未查到 ARM 文档原文 [推断]。LBVH 的内部结点一遍按就绪计数自底向上，最后到达的调用者继续，不自旋。
6. 头部一遍（`panvk` 的 `header.comp` 或 C 一侧直写）：写出四个大小与实例个数。带 `ALLOW_COMPACTION` 时走派发，由着色器读中间头部的实际结点占用；不带时 C 一侧按布局函数的值直接写，省一次派发。C 一侧另写 `geometry_type`、`geometry_count`、`instance_offset` 与 `build_flags`。

### 更新

`VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR` 的构建不生成叶结点、不排序、不重建拓扑，只运行更新一遍（`update.comp`）：

- 每个调用者改一个叶结点的坐标：三角形叶改写 `coords`，程序化图元叶改写 AABB，实例叶改写矩阵。拓扑与结点号不变。
- 自底向上重算包围盒。草稿区里每个内部结点一个 32 位就绪计数，子结点全部处理完之后父结点才重算一次。计数在构建开始前由 `cmd_fill_buffer_addr` 清零，更新时原子加一，等于有效子结点数减一时父结点重算。
- 派发按几何分次，每次的派发大小是该几何的图元数。Mali 只能派整工作组，多出的调用者按 `primitive_count` 判越界后直接返回。
- 原地更新（源等于目标）与异地更新都支持。原地更新时内部结点无需从源写回，构建操作表的 `update_key` 带一位 `PAN_BUILD_FLAG_UPDATE_IN_PLACE`。
- 带 `ALLOW_OMM_UPDATE` 的结构在更新时按新的链接输入重写三角形叶的 OMM 下标与 OMM 链接表；不带这一位时两者保留原值。规范列出的其余更新时不许改动的项照旧（"不透明度微图"）。

### 拷贝

四种拷贝共用 `copy.comp`，由推常量里的模式区分：

| 模式 | 源与目的 | 做什么 |
|---|---|---|
| `COPY` | 两个加速结构 | 克隆：把结构本体移动到目标地址。结点号与父链接都是相对结构起点的偏移，移动后不用改写 |
| `COMPACT` | 两个加速结构 | 压缩：搬的字节与克隆相同（压缩后的结构本体与当前大小相同），另把目标头部的 `d3d12_current_size` 改成 `compacted_size` |
| `SERIALIZE` | 加速结构 → 内存 | 调用者 0 写 56 字节序列化头（两段 UUID 与三个大小字段），各调用者把实例结点的 `bvh_ptr` 换成底层结构的绝对地址写进头之后的数组，再搬结构本体 |
| `DESERIALIZE` | 内存 → 加速结构 | 从序列化头之后读底层结构的绝对地址，把实例结点的 `bvh_ptr` 换回结点号，再搬结构本体；目标头部的 `d3d12_current_size` 改成 `compacted_size` |
| `VISUALIZE` | 加速结构 → 内存 | 工具可视化：按 DXR 的格式把结构解码进目的缓冲，见下面的"可视化解码" |

- 一个调用者一次搬 16 字节，每次跳过"调用者总数乘 16"。实例结点只在搬它的起点那次改写 `bvh_ptr`，按 128 字节步长判定。
- OMM 数组与加速结构共用这一份着色器：D3D12 的拷贝与构建后信息只给地址，着色器按源头部第一个双字区分——等于 OMM 的魔数时按 OMM 数组处理，否则按加速结构处理（"不透明度微图"）。OMM 数组的序列化头用 `HEADER1`、块数 0；引用 OMM 的底层结构用一个类型 0 的块按几何序列出 OMM 数组的地址。
- 克隆、压缩与序列化按源头部 `copy_dispatch_size` 的三个字间接派发。反序列化的源是序列化缓冲，派发大小要等着色器读了序列化头才知道，按固定 256 组派发。
- 序列化头的前 32 字节是两个 UUID：前 16 字节是本物理设备的 `driverUUID`，后 16 字节是本格式的兼容 UUID。兼容 UUID 由标识 `0x50414e42`（"PANB"）、格式版本与架构号生成，格式或结点布局改动时版本加一，旧数据因此判为不兼容。
- 拷贝之前补一条"加速结构写 → 着色器读"的屏障：源侧是加速结构的构建与拷贝阶段、加速结构写访问，目的侧是计算着色器、着色器读与写。拷贝的读与写都在着色器里，这一条不能省。

### 可视化解码

工具可视化（拷贝模式的 `VISUALIZATION_DECODE_FOR_TOOLS`）把结构解码成 DXR 规定的格式。目的缓冲的排法是：头 8 字节（`Type` 与 `NumDescs`，分别是结构的类型与描述份数）；底层结构其后是每份几何一份 56 字节的几何描述，顶层结构其后是每个实例一份 64 字节的实例描述；再其后是本驱动自己放的数据区。规范只规定头与两份描述的类型，数据区的排法与解码大小由本驱动定。

解码由 `bvh/decode.comp` 的两遍计算派发完成，两遍都是 256 组、每组 64 个调用者，中间一条"着色器写 → 着色器读写"的屏障：

| 遍 | 做什么 |
|---|---|
| `fill` | 写头、全部描述与整个数据区的预填值。三角形与 AABB 的每个浮点写 NaN（`0x7fc00000`），实例描述全写 0 |
| `leaves` | 从根结点与 `[第一个内部结点, internal_node_end)` 里的每个 `box32` 出发，只解码儿子是叶的那些 |

- 数据区：三角形每个 36 字节，三个 `float3` 顶点；几何描述里写 `VertexFormat` 为 `R32G32B32_FLOAT`（DXGI 的 6）、无索引、`Transform3x4` 为 0，因为变换已折进顶点，规范允许。AABB 每个 24 字节，min 与 max 各三个浮点。几何描述里的地址指向目的缓冲自己的数据区，即目的缓冲的 GPU 地址加数据区的偏移。
- 三角形叶按叶里的几何号与图元号写到"数据区 + 36 × (`primitive_base` + 图元号)"；AABB 叶的包围盒不在叶里，取引用它的内部结点为那个儿子写的 `coords`；实例叶按 `instance_id` 写第 i 份描述，变换取 `otw_matrix`，底层结构的地址从 `bvh_ptr` 换回（与拷贝着色器序列化一支的换算互逆）。
- 只从内部结点出发的理由：未启用的三角形与 AABB 叶在 BVH 里是没写过的内存（编码一遍只写启用的叶），按叶的顺序扫会读到任意值；未启用的实例根本不编码。每个启用的叶恰好被一个内部结点的儿子引用，因此这条路恰好覆盖全部启用的叶，也不必知道哪些叶启用过。RADV 的 RRA 解码按叶的顺序读，本驱动不能照它。
- 头部没有"第一个内部结点偏移"一项：着色器按"根结点 128 字节加叶大小乘叶个数"自己算第一个内部结点。叶的个数按几何表各份的 `primitive_count` 之和（底层结构）或头部的 `instance_count`（顶层结构）算，两者都含未启用的；`internal_node_end` 是编码一遍分配内部儿子结点的计数器的终值，两个数都相对 `bvh_offset`。
- 解码大小的判定放在着色器里：两遍都先核头部偏移 104 的 `tools_decoded_size` 不大于目的缓冲余下的字节数，不满足时什么也不写。录制时在 CPU 上读不到加速结构头部（加速结构缓冲没有主机侧可读的映射），解码大小只有着色器读得到。
- 目的缓冲的可写范围由前端给出：目的地的位置取内存一侧的地址与缓冲，余下字节数是"缓冲总大小减它在缓冲里的偏移"。后端拿到地址与余下字节数，两次派发之前不再核对。

已知限制：未启用的实例解码成全 0 的描述，未启用的三角形与 AABB 解码成全 NaN。规范把首个分量为 NaN 的三角形与 AABB 定为未启用，与 BVH 里"这个叶没有写"的语义相同。可更新的结构里未启用的三角形被公共运行时改写成三个顶点全 0 的退化三角形并当作启用的保留，解码结果是三个全 0 的顶点，同样不会被光线命中。

## 遍历与栈

遍历的构件在 `panvk_nir_rt.c`，只接 `nir_builder` 与 `nir_def`，不建着色器变量，也不保存跨调用的状态。循环与栈由 `panvk_build_ray_traversal` 生成。

### 按结点类型分派

每取出一个结点，按结点号低 3 位的类型分到四条分支之一。结构照 RADV 的三层位测试，三个位与嵌套次序定义在 `pan_bvh.h` 的 `PAN_BVH_TEST_*` 与 `PAN_BVH_TRAVERSAL_CASE`，NIR 遍历与主机单测共用：

| 层 | 测试的位 | 为 1 的类型 | 为 0 时的分支 |
|---|---|---|---|
| 1 | 第 2 位 | `box32`（5）、实例（6）、程序化图元（7） | 三角形（0） |
| 2 | 第 1 位 | 实例、程序化图元 | `box32` |
| 3 | 第 0 位 | 程序化图元 | 实例 |

- 第一层的位不能从类型值推导。RADV 写 `ffs(radv_bvh_node_box16) - 1`，`box16` 是 4，得到第 2 位；本驱动没有 `box16`，若按原样写成 `ffs(box32) - 1`，`box32` 是 5，得到第 0 位，实例结点（6）的第 0 位为 0，会落进三角形分支，任何光线都进不了底层结构。
- `pan_bvh.h` 对四种类型各有一条编译期断言，核对它们落到同名分支；类型编码改动时编译失败。主机单测 `panvk_rt_dispatch_test` 另按同一布局手工搭"顶层根 `box32` → 实例 → 底层根 `box32` → 三角形"，用同一组位做一次 C 参照遍历，核对命中的 t、图元号与实例号。

### 包围盒求交

对 `box32` 的四个子结点各做一次 slab 测试：

- 每轴计算进入与离开的参数，进入取三轴的最大值，离开取三轴的最小值。
- 命中条件是：离开不小于 max(0, 进入)，且进入小于光线的 tmax。
- 方向的倒数由 `panvk_nir_rt_inv_dir` 逐分量取倒数并 clamp 到 ±FLT_MAX。方向分量为 0 时倒数为无穷，clamp 避免 Inf − Inf 产生 NaN。
- 四个命中的子结点按进入参数升序排序后返回，未命中的写 `PAN_BVH_INVALID_NODE`。遍历先访问最近的儿子（0 号），其余三个按 3、2、1 的顺序压栈，弹出的次序因此是 1、2、3，整体按进入参数升序访问。

### 三角形的水密求交

三角形的求交照 RADV 的 `intersect_ray_amd_software_tri` 写法，按规范的"Watertightness"与 top-left 规则判定，不用普通的 Möller 算法：两个三角形共边时只有一个被命中，共享顶点时只算一次。

- 边归属由 `panvk_nir_rt_intersect_edge` 判定，共享顶点的归属由 `panvk_nir_rt_intersect_vertex` 判定。两者都按重心坐标的符号与相等关系判，相等时按固定规则归给一个三角形。
- 返回 `vec4`：沿方向的距离 t、两个重心坐标与正反面符号。t 与两个重心坐标都已除以带符号的行列式，背面命中也为正。第三个重心坐标是 1 减前两个。
- 正反面是行列式的符号：+1 表示从光线起点看去顶点顺时针，是 Vulkan 与 D3D12 的正面；−1 表示背面。不变换与变换后的方向都按同一约定。
- 不命中或命中在起点后方时返回 `(INF, 0, 0, 0)`。
- 投影轴的三个编号打包在一个整数里，取第 2～3 位用移位加掩码。RADV 在这里用 `nir_ubfe_imm`：AMD 有位段提取指令，编译选项设 `has_bfe`。Bifrost 与 Valhall 没有这条指令，编译选项不设 `has_bfe`，后端遇到 `ubfe` 即断言 `Unknown ALU op`；`nir_opt_algebraic` 把移位加掩码合成 `ubfe` 的规则都以 `has_bfe` 为条件，不会重新合成。本驱动生成 NIR 的代码不直接写 `ubfe`、`ibfe`，要位段时写 `nir_ubitfield_extract`（由 `lower_bitfield_extract` 降成移位）或移位加掩码。

### 实例进入与剔除

- 可见性掩码的剔除由 `panvk_nir_rt_instance_cull` 判定：应用的 8 位掩码左移 24 位，与实例结点的 `custom_instance_and_mask` 高 8 位相与，结果为 0 时跳过该实例。
- 进入实例读实例结点的前 16 字节与 `wto_matrix`，把世界空间的起点与方向变换到物体空间，方向不归一化。物体空间的倒数由 `panvk_nir_rt_inv_dir` 重新算一次。
- 进入时记下实例结点号与底层结构的根结点号；退出时恢复世界空间的光线与顶层结构的基址。实例的掩码、标志与几何的不透明位三者一起决定命中是否按不透明处理。

### 遍历循环与三个结束条件

`panvk_build_ray_traversal` 按"当前结点、待访问的结点、栈"三样状态循环。循环只在三个条件下结束：

1. 所有可达结点都访问过了：栈空，或按父链接回溯回到根且父结点号为 `PAN_BVH_INVALID_NODE`。返回假，表示遍历完整。
2. 回调要求结束搜索：`ACCEPT_FIRST_HIT_AND_END_SEARCH`、`Abort` 与光线查询的 `Terminate` 属于这一种。回调直接跳出循环，返回真。
3. 回调要求暂停：遇到不透明的三角形候选时回调把它记为最近命中并继续；遇到非不透明三角形候选或程序化图元候选时，回调保存候选后跳出循环，返回真，交回着色器。

条件 2 与 3 对循环本身没有区别，都是回调跳出；返回真的 incomplete 由调用方按自己的状态区分。遍历没有其他退出缺口：栈满时按父链接回溯，回到根且无待访问结点时结束。

### 栈

栈的两种放法照 RADV：

- 计算着色器、工作组大小在编译期已知、共享内存放得下时，放共享内存。每条光线 16 项；一个着色器里有多个光线查询时每条光线 8 项。栈基址是本通道号乘 4 字节，步长是整个工作组一行的大小（工作组大小乘 4）。
- 其余情况放私有内存，每个光线查询一个 76 项的数组。

共享内存的判定另加"工作组大小已知"：工作组大小由 `LocalSizeId` 动态给出时，每条光线的栈基址与一行的大小都不是常量，照放会写错位置，只能放私有内存。

光追管线的遍历（单体路径与循环调度路径用同一份栈描述）缺省放共享内存：每条光线 16 项，栈基址是本调用者号乘 4 字节，步长是工作组大小乘 4（常规 64 字节、深递归档 16 字节），每个工作组 16 × 16 × 4 = 1024 字节（深递归档 4 × 16 × 4 = 256 字节），加到着色器的 `shared_size` 上。旋钮 `RK_VK_RT_STACK` 的前一项改项数（4～64）或取 `private`（私有内存 76 项）；后一项给光线查询的共享栈项数，`auto` 照上面的 16 与 8。回溯照原样按父链接走。依据见"性能的取法"。

## 光线查询状态机落到软件代码

SPIR-V 的 `OpRayQuery*` 在 NIR 里是 `nir_intrinsic_rq_*`。`panvk_nir_lower_ray_queries` 在一个着色器变量上建一份光线查询状态（`panvk_ray_query_vars`），把六条指令换成状态的读写与遍历调用。状态由两部分组成：

- 光线的输入与遍历状态：光线标志、8 位掩码、起点、方向、方向的倒数、tmin、tmax、当前 BVH 基址、栈指针、进入实例时记下的栈指针与栈低水位、当前与上一个结点、实例结点与底层根结点、当前实例地址与其 `sbt_offset_and_flags`、以及一个 incomplete 标志。
- 两个命中结构：候选（candidate）与最近命中（closest），字段相同：图元地址、图元号、几何号与标志、实例地址、命中类型、是否不透明、正反面、`sbt_offset_and_flags`、重心坐标与 t。

| 指令 | 落到什么 |
|---|---|
| `TraceRayInline`（`rq_initialize`） | 写光线标志、掩码、起点、方向、tmin 与最近命中的 t，最近命中的类型置"未命中"；读加速结构地址，地址为 0 时不读头部，基址落成 0、incomplete 为假，Proceed 直接返回未命中；否则读头部的 `bvh_offset`，基址取"地址加偏移后右移 3 位"。同时把遍历状态复位：当前结点是根、父结点与实例结点号无效、栈指针与低水位按栈的放法取初值 |
| `Proceed`（`rq_proceed`） | 调 `panvk_build_ray_traversal`。三角形候选先存进候选；不透明时复制到最近命中、更新 tmax，并按"命中即停"的标志决定是否结束；非不透明时保存候选、跳出循环，返回 incomplete 为真。程序化图元候选一律保存后跳出。返回值写回状态里的 incomplete |
| `CommitNonOpaqueTriangleHit`（`rq_confirm_intersection`） | 把候选复制到最近命中，再按 `TerminateOnFirstHit` 决定是否结束搜索 |
| `CommitProceduralPrimitiveHit`（`rq_generate_intersection`） | 先判给的距离在 tmin 与最近命中的 t 之间，再把候选复制到最近命中、写这一段距离，再按 `TerminateOnFirstHit` 决定是否结束 |
| `Abort`（`rq_terminate`） | incomplete 置假，结束搜索 |
| `GetIntersection` / `GetCandidateIntersection`（`rq_load`） | 从最近命中或候选读字段，按 `committed` 选结构。`GetIntersectionTriangleVertexPositionsKHR` 从图元地址读三角形结点的三个顶点 |

- 遍历的 tmax 变量存最近命中的 t，后续求交按它剔除更远的命中。提交候选时更新这个变量。
- 9 个光线标志按规范的四个剔除与两个强制标志互斥的约定逐位判定；`FORCE_OPAQUE` 优先于实例标志，`FORCE_NOT_OPAQUE` 最后判定。几何的不透明位、实例标志与光线标志三方折算后的结果决定候选是否交回着色器。
- 降低在变量降低之前进行（`panvk_preprocess_nir` 的回调里），D3D12 前端编出的着色器与 Vulkan 应用编出的着色器都经这一处。
- 不报 `VK_KHR_ray_tracing_position_fetch`，但 `GetIntersectionTriangleVertexPositionsKHR` 仍然实现：翻译库的能力表不拦这条指令，不设特性硬用到它时不能崩掉带断言的构建。

## 不透明度微图

不透明度微图（OMM）把一个三角形按重心坐标均分成 4^N 个微三角形，每个微三角形记一位或两位状态：透明、不透明、未知透明、未知不透明。OMM 数组是单独构建的结构，构建、预建信息、构建后信息与拷贝都复用加速结构的接口；底层结构的三角形几何按三角形引用 OMM 数组的一项 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1336、1360-1392]。

本驱动经 Vulkan 的 `VK_EXT_opacity_micromap` 实现，D3D12 一侧经内部接口按地址交出 OMM 数组与链接，PanVK 一侧不为它们建 `VkMicromapEXT` 对象。`VK_KHR_opacity_micromap` 不做：它依赖 `VK_KHR_device_address_commands`，mesa 树的 `vk.xml` 里两者都没有。

### 驱动格式

格式头是 `src/panfrost/vulkan/bvh/pan_omm.h`，C 一侧的微贴图对象、构建、拷贝与序列化与构建着色器 `bvh/omm_build.comp` 共用这一份定义。布局是 64 字节头、逐项描述数组与数据区：

| 区 | 内容 |
|---|---|
| 头 | 第一个双字是魔数 `0x314d4d4f`（`OMM1`），其余是项数、描述数组与数据区的偏移与大小、压缩后大小、序列化大小 |
| 逐项描述 | 8 字节：数据偏移（32 位，相对数据区起点）、细分级（16 位）、格式（16 位），与 D3D12 的 `D3D12DDI_RAYTRACING_OPACITY_MICROMAP_DESC_0110` 和 Vulkan 的 `VkMicromapTriangleEXT` 同布局 |
| 数据区 | 按"细分级 × 格式"分 26 组（细分级 0～12 各两种格式），组内每项占这一组的固定字节数 |

- 每项占两态 `max(1, 4^N / 8)` 字节、四态 `max(1, 4^N / 4)` 字节；微三角形数据按编号从低位到高位打包，与规范"packed from LSB to MSB in each byte"一致 [参考: ext-src\vulkan-docs\chapters\micromaps.adoc:1-40]。
- 各组的起点由直方图在 CPU 上算出（预建大小按同一算式）；组内每项的位置由草稿区的一个组计数器原子分配，不用 GPU 前缀和。组内次序不是契约：单测按描述读回数据核对，不按字节比较整个数据区。
- 压缩不缩短结构：本驱动的压缩后大小等于预建大小。
- 序列化头 32 字节（本物理设备的 `driverUUID` 与 OMM 格式的兼容 UUID），之后是结构本体。兼容 UUID 由标识 `0x50414e4d`（"PANM"）、格式版本与架构号生成，与加速结构的 `PANB` 那一份不同；`vkGetDeviceMicromapCompatibilityEXT` 与 D3D12 的驱动匹配标识都读它。
- 魔数为奇数，任何 64 字节对齐的 `bvh_offset` 都不等于它，拷贝与构建后信息的着色器据此区分 OMM 数组与加速结构。

### 底层结构里的链接

- 底层结构在几何描述表之后放一张 OMM 链接表，每份几何一项 16 字节：OMM 数组的设备地址、标志与保留字。表的偏移记在头部的 `instance_offset`（底层结构里这个字段不存实例数组的偏移，0 表示没有几何带 OMM 链接）。
- 地址为 0 表示这份几何不带 OMM 数组，可能只用特殊下标。
- 三角形叶结点的 `reserved[0]` 存这个三角形的 OMM 下标：已加过 `baseTriangle`，特殊下标 −1～−4 原样保留；`reserved[1]` 为 1 表示这个三角形带 OMM，0 表示不带，此时遍历按几何的不透明位判。
- 下标由构建的编码一遍写：录构建时 CPU 按几何的 `VkAccelerationStructureTrianglesOpacityMicromapEXT` 上传一张链接输入表（下标缓冲地址与步长、下标格式、`baseTriangle`、微贴图地址），编码一遍按图元号读下标。代价：下标缓冲是构建输入，构建之后应用可以释放它，因此不能在遍历时读。
- 内部格式支持没有下标缓冲（三角形的序号就是 OMM 数组的项号）与 `u8` 下标：D3D12 允许这两种，Vulkan 只交 `u16` 与 `u32`。
- 头部与叶结点的含义都变了，格式版本因此是 3，旧的序列化数据判为不兼容。不带 OMM 链接的结构，其布局、大小与编码结果与没有这张表时逐字节相同。

### 遍历按微三角形分类

分类放在 `panvk_rt_traversal_triangle_case` 读完图元号与几何号之后、不透明判定之前，判定的次序是：

1. 叶结点的 `reserved[1]` 为 0，或实例带 `DISABLE_OMMS`，不分类，照旧按几何的不透明位判。
2. 特殊下标直接得状态（−1～−4 折成 0～3）。
3. 普通下标经 OMM 链接表取 OMM 数组地址，读逐项描述，按重心坐标算微三角形的编号，再读状态位。
4. 两态模式（光线标志 `0x400` 或实例的 `FORCE_OMM_2_STATE`）把未知透明折成透明、未知不透明折成不透明。

- 透明的微三角形不调回调、继续遍历；不透明与未知的用"状态是不透明"代替几何的不透明位，再交给 `panvk_rt_hit_is_opaque` 合成实例与光线的强制位。强制位在分类之后才生效，透明的微三角形不会因为强制不透明而变成命中 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1401-1416]。
- 微三角形编号按 Vulkan 附录的参考代码逐句移植，全部是标量整数与浮点运算、没有分支 [参考: ext-src\vulkan-docs\appendices\VK_EXT_opacity_micromap.adoc:86-143]。
- 分类常开，不按管线标志编出两份：规范规定未设 `ALLOW_OPACITY_MICROMAPS` 而遍历遇到 OMM 时行为未定义 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1396-1399]，按 OMM 处理是允许的；D3D12 着色器模型 6.9 以前的光线查询启用 OMM 的标志没有 DDI 定义，只能常开。代价：每次三角形命中多读同一叶结点里的 8 字节，性能判据因此要求遍历的用例不退（"性能的取法"）。

### 拷贝、构建后信息与序列化

- 拷贝与构建后信息只给地址，着色器按源头部第一个双字分支：等于魔数按 OMM 数组处理，否则按加速结构处理。五种拷贝模式与四种构建后信息对 OMM 数组同样有效，OMM 数组不参与更新。
- OMM 数组的序列化头用 `HEADER1`、块数 0（DXR 规定 OMM 数组没有附加块 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4881]）；引用 OMM 的底层结构的序列化头同样用 `HEADER1`，另加一个类型 0 的块，块里按几何列 OMM 数组的地址。
- 工具可视化对 OMM 数组按 DXR 的定义解码；对引用 OMM 的底层结构，在每份带链接的几何之后另写两段描述（48 字节的三角形描述与 32 字节的链接描述），解码大小因此按带链接的几何份数加 80 字节。
- `pfnCheckDriverMatchingIdentifier` 收 OMM 数组的序列化数据类型，用 OMM 的兼容 UUID 回答。

### 已知限制

- 微贴图的主机端命令（`vkBuildMicromapsEXT` 等）与捕获重放不做：特性 `micromapHostCommands`、`micromapCaptureReplay` 报假，与加速结构一侧相同。
- 位移微贴图（`VK_NV_displacement_micromap`）不做，不属于层级 1.2。
- OMM 数据的缓存排布与按细分级的快速路径不做优化，先量 `rtperf` 之后再定。

## 命中对象

着色器执行重排（SER）给 HLSL 加了两样东西：`HitObject` 与 `MaybeReorderThread`。`HitObject` 把一次 `TraceRay` 分成两步：遍历（含相交与任意命中），以及最近命中或未命中的着色 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1198-1203、1224-1226]。本驱动经 Vulkan 的 `VK_EXT_ray_tracing_invocation_reorder` 实现命中对象，重排提示是空操作。

### 表示

照光线查询：SPIR-V 前端只把命中对象的不透明值当作占位，驱动一侧给出真实表示。

- `OpTypeHitObjectEXT` 记成新的基础类型，glsl 类型用 `uint64` 占位；`HitObjectAttributeEXT` 存储类映射到 Private 模式（`nir_var_shader_temp`）：这些变量由 `HitObjectGetAttributesEXT` 写、由 `HitObjectRecordFromQueryEXT` 读、跨 `HitObjectExecuteShaderEXT` 存活，模块级私有变量正好具有这三条性质。
- 每条 `OpHitObject*EXT` 换成一条 `hit_object_*` 内建，第一个源是命中对象变量的 deref，其余源与 SPIR-V 操作数同序。`HitObjectTraceRayEXT` 的两个着色器表操作数合成一个 `uvec2`；`HitObjectRecordFromQueryEXT` 的命中种类操作数可选，缺省时补一个 undef，内建的形状因此固定。
- `OpReorderThreadWithHintEXT`、`OpReorderThreadWithHitObjectEXT` 与 `OpHitObjectReorderExecuteShaderEXT` 都换成重排内建；驱动把它删掉，后者另留一条执行内建。
- 前端不读也不写命中对象本身，也不记录 `OpacityMicromapIdKHR` 执行模式：PanVK 的遍历常开微贴图分类，光线查询一侧用不到它（"不透明度微图"）。

### 降低

命中对象变量降成一份结构体类型的功能局部变量，字段是种类（空、未命中、命中）、光线参数（标志、tmin、tmax、起点、方向）、命中信息（实例地址、实例号、自定义号、图元号、几何号、命中种类）、着色器表下标与命中属性。属性按规范的上限 32 字节存。

- 记录类内建写这些字段：`trace_ray`、`record_miss`、`record_empty` 与 `record_from_query`。`record_from_query` 先在光线查询的已提交状态上取值（把各字段换成读已提交状态的内建），再由随后的光线查询降低换成状态变量的读写。
- 读取类内建读字段，物体与世界的起点、方向与两个变换按实例地址换算，没有实例时按单位变换处理；属性一项拷进 `HitObjectAttributeEXT` 变量。
- 改着色器表下标的内建写下标；重排内建删除。执行着色之前把属性写回命中属性区，最近命中按那一块读命中属性。
- 功能局部变量而不是私有变量：循环调度路径在切分之前把功能局部变量降到本层栈帧里的暂存区，命中对象因此与载荷一样跨调用点存活、并按层各有一份；私有变量是整份着色器共享的一份静态存储，嵌套的一层会写坏外层。

### 两条路径

`trace_ray` 的降低拆成两个可复用的函数：遍历（写状态变量）与着色（按状态变量分派最近命中或未命中）。命中对象的两条内建按这两个函数拼出：

- `hit_object_trace_ray` = 遍历 + 把状态变量拷进命中对象。
- `hit_object_execute_shader` = 把命中对象拷回状态变量 + 着色，空对象不跑。
- `trace_ray` 本身 = 两者依次，降低结果与拆分前逐句相同（主机单测核对）。

单体路径把整条管线内联成一个直线程序，两个内建在整条管线那一遍降低：`execute_shader` 要按组句柄分派，需要管线与状态变量，阶段 NIR 里拿不到。最近命中或未命中里再发光线时，每一轮只降一条、从头再扫，轮数有界。

循环调度路径把 `hit_object_execute_shader` 与 `trace_ray` 一样当作调用点切分：命中对象与载荷一样放进暂存区，栈大小的计算把命中对象的大小算进去。两条路径用同一份栈描述。

### 不重排的理由

- 重排要在线程之间交换每个线程的全部存活状态（载荷、命中对象与光线生成着色器的局部变量），再按键排序。Mali-G610 没有排序与线程迁移的硬件，交换须经共享内存或显存，代价不低于所得的执行一致性 [推断]。
- 规范允许 `MaybeReorderThread` 为空操作，设备可以不重排；SER 提案的写法相同 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1226-1227、1275-1280]、[参考: ext-src\ms-hlsl-specs-sm69\0027-shader-execution-reordering.md:1558-1563]。
- 因此重排的提示报 `VK_RAY_TRACING_INVOCATION_REORDER_MODE_NONE_EXT`，`maxShaderBindingTableRecordIndex` 报实际的上限 2^28 − 1；D3D12 的 1095 回答假，运行时据此不认为设备真会重排。
- `HitObject` 的语义与是否重排无关，仍须实现：它只把遍历与着色分开。层级 1.2 要求支持 SER，SER 的最小实现是空操作，因此报告层级 1.2 与重排为空操作两者不矛盾。

### 已知限制

- `record_from_query` 记三角形命中时不取 AABB 才用的那个命中种类操作数；命中对象变量超过 8 个时，多出的变量静默保留内建，由后端报未处理的指令。
- 从光线查询记出的命中对象没有实例地址（已提交状态里没有这一项）：实例号与自定义号按光线查询的已提交值记下，物体空间的读取方法按无实例处理。
- D3D12 一侧的 SER 只在主机上验证：两种运行时都把着色器模型 6.9 截到 6.8，应用建不了 6.9 的着色器，等微软公开 0120 档的 WDK 头之后补开发板切片（[platform.md](platform.md) 的"层级 1.2 的现状"）。

## D3D12 到 Vulkan 的换算

### 类型、标志与布局

- 结构类型（顶层 0、底层 1）、几何类型（三角形 0、程序化图元 AABB 1）与 DDI 的枚举同值，也与 Vulkan 的枚举同值。
- 五个构建标志（`ALLOW_UPDATE` 0x01、`ALLOW_COMPACTION` 0x02、`PREFER_FAST_TRACE` 0x04、`PREFER_FAST_BUILD` 0x08、`MINIMIZE_MEMORY` 0x10）两边逐位相同。`PERFORM_UPDATE`（0x20）不是 Vulkan 标志，换成更新模式。已知标志的掩码是 0x3f。
- 两个几何标志（`OPAQUE` 0x01、`NO_DUPLICATE_ANYHIT_INVOCATION` 0x02）与四个实例标志（`TRIANGLE_CULL_DISABLE` 0x01、`TRIANGLE_FRONT_COUNTERCLOCKWISE` 0x02、`FORCE_OPAQUE` 0x04、`FORCE_NON_OPAQUE` 0x08）两边同值。
- 实例描述 `D3D12DDI_RAYTRACING_INSTANCE_DESC_0054` 与 `VkAccelerationStructureInstanceKHR` 都是 64 字节、同一布局：3×4 变换在前 48 字节，实例号与掩码一个 32 位，`sbt_offset_and_flags` 一个 32 位，底层结构地址一个 64 位。`Transform3x4` 是行主序 3×4 矩阵，与 `VkTransformMatrixKHR` 相同。
- 序列化头两边都是 56 字节：D3D12 是驱动匹配标识（16 字节 GUID 加 16 字节版本数据）之后三个 64 位数，Vulkan 是驱动 UUID 加兼容 UUID 之后同样三个 64 位数，逐项对应。
- 九种标志与两个布局的取值，以及结构大小，在单测里逐值核对。

### 顶点与索引格式

- 三角形的顶点格式：层级 1.0 六种、层级 1.1 再加七种，共 13 种。DXGI 的取值换成 `VkFormat` 的取值，`R10G10B10A2_UNORM` 换 `VK_FORMAT_A2B10G10R10_UNORM_PACK32`，与 vkd3d-proton 的格式表同口径。表外的取值拒绝，含 `R32G32B32A32_FLOAT` 与 `R8_UNORM`。
- 索引只有三种：无索引、`R16_UINT`、`R32_UINT`。`R8_UINT` 一类取值拒绝。
- `A2` 分量对 `R10G10B10A2_UNORM` 被忽略，`A8` 分量对 8 位格式被忽略，这些由公共运行时的叶结点着色器带着原格式使用。

### 拷贝模式、构建后信息与序列化

| D3D12 | 中立编号 | 备注 |
|---|---|---|
| `CLONE` | `COPY`（0） | |
| `COMPACT` | `COMPACT`（1） | |
| `SERIALIZE` | `SERIALIZE`（2） | DDI 的取值是 3 |
| `DESERIALIZE` | `DESERIALIZE`（3） | DDI 的取值是 4 |
| `VISUALIZATION_DECODE_FOR_TOOLS` | `VISUALIZE`（4） | DDI 的取值是 2。中立编号 4 不是 Vulkan 的取值，只在后端表与 PanVK 的 D3D12 一侧使用 |

构建后信息的四个类型与 DDI 的枚举同值，目标字节数按下表。四种信息都取自加速结构的头部，PanVK 一侧用 GPU 拷贝把字段移动到目标地址，不为它分配查询。

| 类型 | 字节数 | 来源字段 |
|---|---|---|
| `COMPACTED_SIZE`（0） | 8 | `compacted_size`（偏移 32） |
| `TOOLS_VISUALIZATION`（1） | 8 | `tools_decoded_size`（偏移 104），工具按它为解码结果分配缓冲 |
| `SERIALIZATION`（2） | 16 | `serialization_size`（偏移 40）与 `instance_count`（偏移 88） |
| `CURRENT_SIZE`（3） | 8 | `d3d12_current_size`（偏移 100）的 4 字节拷到低 4 字节，高 4 字节填 0 |

- 一次调用可以有多个源，输出是连续排列的结构，第 i 个目标地址是 `DestBuffer` 加 i 乘目标字节数。
- 构建随带的内联构建后信息在构建之后按同一组换算录，两步之间补一条"加速结构写 → 拷贝读"的屏障。
- 拷贝的源偏移是"加速结构在堆缓冲里的偏移 + 头部字段偏移"，不是设备地址：`vkCmdCopyBuffer2` 的偏移按缓冲之内计。录制前核对每一段源与整段目的地落在各自的缓冲之内，不通过时写原因、不录这一次调用。换算在纯头文件 `panvk_d3d12_rt_postbuild.h`，录制与主机单测共用。
- 驱动匹配标识是 32 字节：前 16 字节是物理设备的驱动 UUID，后 16 字节是本格式的兼容 UUID。比较给出四种状态：类型不是光线追踪加速结构返回不支持；GUID 不同返回无法识别；GUID 相同而版本数据不同返回版本不兼容；两项都相同返回兼容。GUID 按内存里的 16 字节比较。

### 对齐与地址

| 对象 | 对齐 |
|---|---|
| 加速结构的目标、源与草稿地址 | 256 |
| 实例描述数组或指针数组 | 16 |
| AABB 数组的地址 | 8 |
| 3×4 变换的地址（为 0 表示不变换） | 16 |

- 草稿偏移的物理设备属性取 128。Turnip 同取 128，RADV 取 256（为了 DOOM: The Dark Ages 的兼容）。D3D12 要求 256，是 128 的倍数，两边的换算不受影响。
- D3D12 的加速结构只有 GPU 地址，没有对象。前端把目标、源、草稿与构建后信息的目的地址经地址查找表（`d3d12_va_map.h`）换成"堆的 `VkBuffer` + 偏移"，随调用交出缓冲的总大小。顶点、索引、AABB、实例与变换数组的地址仍是 GPU 地址原值，公共构建代码按地址读输入数据。
- PanVK 一侧在栈上搭一个 `vk_acceleration_structure`（`buffer`、`offset`、`size` 取缓冲余下的字节），只在这一次录制里使用，返回前拆除。前提是公共构建代码与 PanVK 在录制期间只读对象的 `buffer` 与 `offset`、不保存对象指针：公共构建的构建状态在函数内分配与释放，PanVK 的构建回调与三个拷贝入口都在回调内解引用。
- 预建信息的调用没有源地址，带 `PERFORM_UPDATE` 时按规范用一个非 0 的占位值，核对与换算和构建共用同一次序。

## 描述符

加速结构 SRV 照 vkd3d-proton 的"辅助缓冲里的裸地址"：

- 描述符堆里的记录：第 0～31 字节的硬件描述符写空描述符，辅助数组第 16～23 字节写 `RaytracingAccelerationStructure.Location`。这一格与 UAV 计数器的 64 位地址是同一格，加速结构 SRV 没有计数器，两种视图不会落在同一下标。
- 翻译库的绑定：表内一项的 buffer 绑定指向第 2 套 0 号的辅助数组本身（`descriptor_type` 为 `SSBO`、`bindless.use_heap` 为真），按 `PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` 从堆下标的第 16～23 字节读出地址，再换成加速结构。这样第 0 套的可变类型表不加加速结构类型，PanVK 的 D3D12 描述符不改。
- 根描述符的加速结构 SRV 走缓冲设备地址，翻译库已支持。
- 地址 0 是空 SRV：描述符写 0，着色器的遍历入口判空，地址 0 不会被读。地址非 0 但不是 256 字节的倍数时写空描述符并写原因。
- 加速结构只有 SRV：落在 UAV 或 CBV 上时按种类拒绝。

## 屏障

D3D12 的加速结构缓冲终身处于加速结构状态，不转换状态。构建、拷贝与着色器读之间只能用 UAV 屏障同步。

- 传统屏障：加速结构状态位是终身状态，换算时不产生阶段与访问，两侧都是这一状态的一项什么都不录。UAV 屏障的源与目的两侧都补加速结构的构建与拷贝阶段、加速结构的读与写访问：加速结构不能转换状态，多等不会漏同步。
- 增强屏障：四个同步位逐个换算。`RAYTRACING` 换成计算着色器阶段（光追派发与内联光线查询在 Mali 上都落在计算子队列）；`BUILD_RAYTRACING_ACCELERATION_STRUCTURE` 换成加速结构的构建阶段；`COPY_RAYTRACING_ACCELERATION_STRUCTURE` 换成加速结构的拷贝阶段；`EMIT_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO` 换成加速结构的拷贝阶段加传输的复制阶段。两个访问位换成加速结构的读与写访问。
- PanVK 一侧：加速结构的构建与拷贝阶段在 CSF 上落在计算子队列，`panvk_get_subqueue_stages` 的掩码由 `barrier_subqueue_stages` 补上这两个阶段。屏障的源、目的阶段换算与缓存刷新的阶段过滤都经这个函数。
- 构建后信息由 GPU 拷贝写，源侧补"加速结构写"，目的侧是传输的复制阶段。

## 能力与开关

### D3D12 的 RaytracingTier

1006 的 `RaytracingTier` 只有两个回答：后端报光追管线时答 12（`D3D12_RAYTRACING_TIER_1_2`），否则答 0（`NOT_SUPPORTED`）。光线追踪层级没有测试开关，`RaytracingTier` 不从环境变量取值。合成是纯函数 `d3d12_caps_rt_for_adapter`（`d3d12_caps_rules.h`），结果随其余能力一起算一次。

后端报不报光追管线按 PanVK 的同一判据在适配器上判一次：GPU 号换算出的架构号不小于 10，且 PanVK 的光追开关 `RK_VK_RT` 不为 `"0"`。D3D12 一侧没有单独查询这件事的入口：后端表的光追管线一节要逻辑设备，而能力回答发生在适配器上，那时设备尚未建立。

| 后端的回答 | 1006 的回答 | 日志 |
|---|---|---|
| 报光追管线 | 12（`D3D12_RAYTRACING_TIER_1_2`） | 只写能力摘要 |
| 不报光追管线 | 0（`NOT_SUPPORTED`） | 第一次回答写一行原因，写出是三条依据里的哪一条：没有硬件事实（`hw.valid=0`）、架构号小于 10、`RK_VK_RT=0`；另写架构号与 `RK_VK_RT` 的原文 |

- 三层的内容都已实现：1.0 是光追管线（状态对象、着色器表、`DispatchRays`），1.1 另加 `AddToStateObject`、经 `ExecuteIndirect` 的 `DispatchRays`、`GeometryIndex()`、两个跳过图元的光线标志与管线配置 1，1.2 另加不透明度微图与着色器执行重排。因此后端报光追管线时如实回答 12，回答不超过后端的能力。判定与理由见[能力回答的设计](../../loading/caps/design.md)的"1006 的光线追踪层级"。
- 层级 1.0 不再作为回答出现，只作两项设备级查询的判据阈值：加速结构的预建信息与序列化的驱动匹配标识属于层级 1.0，判据是层级不低于 1.0。层级回答 0 时两项仍由运行时交给驱动（开发板实测），入口第一步读适配器的层级，回答不支持并写原因，不调后端。
- 打开适配器的关键行写出这个回答：`OpenAdapter12: adapter … caps level=… compute_only=… shader_asm=… rt=<层级>`，`rt=` 一项是 1006 回答的取值（0 或 12）。
- 回答 12 之后，`d3d12_sm_rules.h` 的两条一致性下限生效：报光追要报着色器模型 6.3，报层级高于 1.0 要报 6.5。两条都不提层级 1.2 与 6.9 的关系；本驱动报出的最高着色器模型是 6.9，两条都满足，不会因层级为 12 而拒绝建设备。
- 开发板实测：层级为 0 时运行时仍把预建信息与驱动匹配标识两项设备级查询交给驱动，加速结构的缓冲创建被运行时拒绝；层级 11 时建设备成功，构建与构建后信息原样交给驱动。层级 12 由两种运行时原样接受，运行时的核对只查上面两条下限（[platform.md](platform.md) 的"层级 1.2 的现状"）。

### Vulkan 一侧的开关与扩展

PanVK 在架构 10 及以上报告八个扩展：`VK_KHR_acceleration_structure`、`VK_KHR_ray_query`、`VK_KHR_deferred_host_operations`（加速结构的依赖）、`VK_KHR_ray_tracing_maintenance1`、`VK_KHR_ray_tracing_pipeline`、`VK_EXT_pipeline_library_group_handles`（管线库的组句柄）、`VK_EXT_opacity_micromap` 与 `VK_EXT_ray_tracing_invocation_reorder`。

- 总开关 `RK_VK_RT`：未设、空串或不是 `"0"` 时打开，`"0"` 关闭。判定抽成纯函数 `panvk_rt_switch_from_text`。开关在枚举物理设备时读一次，进程内复用。
- 开关覆盖整组光追能力：八个扩展与它们的特性一起报告或一起不报告，光追管线与层级 1.2 的两项都不单独开关。后两个扩展没有自己的开关：不透明度微图的遍历分类常开、命中对象的降低对所有着色器一致，编出两份着色器没有依据（"不透明度微图"、"命中对象"）。设 `RK_VK_RT=0` 时设备不报 `VK_KHR_acceleration_structure`，按"先选报告加速结构的设备"选设备的程序（例如探针 `vkray`）在选设备这一步就跳过全部子测试，原因是 `no_acceleration_structure`，不是 `no_ray_tracing_pipeline`。
- 特性：`accelerationStructure`、`rayQuery`、`descriptorBindingAccelerationStructureUpdateAfterBind`、`rayTracingMaintenance1`、`rayTracingPipeline`、`rayTracingPipelineTraceRaysIndirect`、`rayTraversalPrimitiveCulling`、`rayTracingPipelineTraceRaysIndirect2`、`micromap` 与 `rayTracingInvocationReorder` 为真；`accelerationStructureCaptureReplay`、`accelerationStructureIndirectBuild`、`accelerationStructureHostCommands`、光追管线的两个捕获重放特性、`micromapCaptureReplay` 与 `micromapHostCommands` 为假，加速结构一侧的三项与 RADV 的缺省和 Turnip 相同。`rayTracingInvocationReorder` 为真而重排为空操作：命中对象的遍历、记录与执行是完整实现（"命中对象"）。
- 属性：`maxGeometryCount` 2^24、`maxInstanceCount` 2^24、`maxPrimitiveCount` 2^29，与 D3D12 的三个上限相同；四个加速结构描述符上限取存储缓冲的同一组上限（架构 10 上是 2^20）；`minAccelerationStructureScratchOffsetAlignment` 取 128。
- 不透明度微图的属性：`maxOpacity2StateSubdivisionLevel` 与 `maxOpacity4StateSubdivisionLevel` 都取 12，即 DXR 的上限，本驱动确实能构建到这个细分级。
- 命中对象的属性：`rayTracingInvocationReorderReorderingHint` 报 `VK_RAY_TRACING_INVOCATION_REORDER_MODE_NONE_EXT`，`maxShaderBindingTableRecordIndex` 报 2^28 − 1（着色器表下标是 32 位操作数，规范的下限是 2^28 − 1）。
- 内部逻辑设备随物理设备的报告启用这些扩展与特性，另加间接光追派发要的两项：`VK_KHR_ray_tracing_maintenance1` 的 `rayTracingPipelineTraceRaysIndirect2`（`vkCmdTraceRaysIndirect2KHR` 由它提供）只在物理设备报告这一项时启用，同一结构里的 `rayTracingMaintenance1` 照物理设备的报告取值。代价：物理设备报告前一项为假时，间接光追派发写原因拒绝，不录命令。物理设备没有报告时，后端表的五个入口写原因拒绝，前端在层级为 0 时不调用它们。

## D12-ADV-RT-PANVK Vulkan 一侧

本章写 PanVK 自己的实现，是同一小模块的 Vulkan 一侧。D3D12 一侧经后端表调用本章的入口。

### 扩展、特性与属性

见上一节"Vulkan 一侧的开关与扩展"。扩展表、特性表与属性表都按开关与架构回答；物理设备没有 kmod 设备时不报告这组能力。

### 接公共构建

构建的接线在 `panvk_vX_acceleration_structure.c`，结构照 Turnip：

- 构建操作表 `panvk_as_build_ops` 提供：大小查询 `get_as_size`（调布局函数）、构建配置 `get_build_config`（压缩与否决定头部是否走派发、原地更新置一位）、更新草稿大小、编码与头部两遍的绑定与执行、更新草稿的初始化、更新一遍的绑定与执行。
- 设备的四个命令钩子：`write_buffer_cp`（按地址写一小段）、`flush_buffer_write_cp`（让写落地的屏障）、`cmd_dispatch_unaligned`（派发恰好 x 个调用者）、`cmd_fill_buffer_addr`（按地址填一个 32 位值）。PanVK 没有命令处理器直接写内存的报文，前两个钩子用 nir_builder 写的两份小计算着色器实现。
- 非对齐派发：公共构建的叶结点、莫顿码与 LBVH 两份着色器按"调用者个数恰好是图元数或结点数"写成，叶结点与莫顿码两份不判越界。硬件的计算作业以工作组为单位，钩子按工作组大小向上取整，把 x 写进计算 sysval `unaligned_invocations_x`；这几份管线带 `VK_PIPELINE_CREATE_2_UNALIGNED_DISPATCH_BIT_MESA` 创建，编译时在入口加一条比较，`gl_GlobalInvocationID.x` 不小于它的调用者直接返回（`panvk_nir_lower_unaligned_dispatch.c`）。其余派发写 `UINT32_MAX`。做法照 ANV 的 `anv_nir_lower_unaligned_dispatch.c`。多出的调用者不返回时，它们把不存在的图元计入有效叶数、把结点与排序键写到各自区间之外，编码一遍按父结点等待的循环可能不结束。
- 管线绑定：`write_buffer_cp` 与异地更新的头部拷贝都是计算拷贝，会换掉命令缓冲里绑定的管线。编码、头部与更新三遍在每个结构派发之前重新绑定本遍的管线；公共运行时只在每批开头调一次绑定入口，同一批有多个结构时不重新绑定会派到拷贝管线上。
- 构建参数：子组宽 16，包围盒与根结点标志的偏移取头部字段偏移，不按结点传播剔除标志，不写调试标记。
- 编码、头部、更新三份管线与按地址读写的管线用驱动专用的 vk_meta key，不用公共运行时的 key，避免与其他驱动的叶结点、莫顿码管线取到同一份。
- 基数排序懒建并加锁，第一次构建时建出，之后复用。大小查询不建它：公共运行时算草稿大小只读基数排序的配置，查询用一份只带同一配置、管线全空的描述（`panvk_as_radix_sort_sizes_only`），是纯算术。
- `CmdBuildAccelerationStructuresKHR` 保存命令缓冲的计算状态，调公共运行时的 `vk_cmd_build_acceleration_structures`，返回前恢复。D3D12 前端的根签名与计算状态也在同一份命令缓冲状态里，恢复之后前端无需另设。
- 拷贝入口四个：克隆、压缩、序列化到内存、内存反序列化。每个入口保存并恢复计算状态，派发前补"加速结构写 → 着色器读"的屏障。工具可视化另有一个只供 D3D12 一侧使用的解码入口 `accel_struct_decode`（`bvh/decode.comp`，不进公开 Vulkan API），按架构编译，D3D12 一侧的录制代码经设备里的 `decode_cmd` 指针调它，做法与四个拷贝入口相同。
- 两个查询：`GetAccelerationStructureBuildSizesKHR` 转公共运行时的同名入口；`GetDeviceAccelerationStructureCompatibilityKHR` 按序列化头前 32 字节比较本设备的 `driverUUID` 与本格式的兼容 UUID。`AccelerationStructure` 的建、取地址与销毁走公共入口。

### 软件遍历与降低

遍历的构件、循环与栈见"遍历与栈"；光线查询的降低见"光线查询状态机落到软件代码"。两处都由 `panvk_preprocess_nir` 在变量降低之前调用，所有阶段都经过这一处，D3D12 前端编出的 `cs_6_5`、`ps_6_5`、`vs_6_5` 与 Vulkan 应用编出的着色器一致。

### D3D12 后端的五个入口

`panvk_d3d12_rt.c` 实现后端表"光线追踪"一节的五个入口：

| 入口 | 做什么 |
|---|---|
| `rt_build_sizes` | 把中立描述换成 `VkAccelerationStructureBuildGeometryInfoKHR` 与图元数上限，调 `vk_get_as_build_sizes`，返回三个大小 |
| `cmd_rt_build` | 按地址在栈上搭目标、源、草稿的加速结构对象，换出几何与范围信息，调 `CmdBuildAccelerationStructuresKHR`；构建之后补屏障，按内联构建后信息的类型与偏移逐个录 GPU 拷贝 |
| `cmd_rt_copy` | 按模式搭源与目标，调三个拷贝入口之一；序列化与反序列化的内存一侧交 GPU 地址原值 |
| `cmd_rt_postbuild_info` | 按类型与目的偏移，从头部字段录 GPU 拷贝；工具可视化写 8 字节 0 |
| `rt_driver_identifier` | 交出 32 字节标识：物理设备的 `driverUUID` 与兼容 UUID |

- 五个入口都不建对象、不改所有权、不加锁；同一命令缓冲的调用由调用方串行化。
- 内部逻辑设备没有启用加速结构时五个入口写原因拒绝。参数不合法时写原因并返回失败，不录命令。

不透明度微图另有三项，把 D3D12 的 OMM 数组按地址落到 PanVK 的微贴图构建上（"不透明度微图"）：

| 入口 | 做什么 |
|---|---|
| `rt_omm_build_sizes` | 按直方图换算出的 26 组项数算三个大小：结果大小是微贴图的压缩后大小，构建草稿是 26 个组计数器，更新草稿为 0 |
| `cmd_rt_omm_build` | 录一次微贴图构建（含内联构建后信息）；不建 `VkMicromapEXT` 对象，目标与草稿按地址交给构建一遍 |
| `rt_omm_driver_identifier` | 交出 32 字节标识：`driverUUID` 与微贴图格式的兼容 UUID |

- 三项的前提与五个入口相同；内部逻辑设备没有启用加速结构时写原因拒绝。
- 三角形几何的 OMM 链接（OMM 数组地址、下标缓冲地址与步长、下标格式、`BaseLocation`）随构建的中立描述一起交，不另设入口。

## D12-ADV-RT-RTP 光追管线

本章写 PanVK 的光线追踪管线：管线对象与着色器组、两条编译路径、载荷与命中属性的传递、段号与栈的约定、着色器表的寻址、光线到工作组的折算、间接派发的换算、光追绑定点的状态互换、栈大小与栈容量，以及管线库。Vulkan 应用直接调用本章的入口；D3D12 一侧经后端表的光追管线与光追命令两节间接调用它，见上一章。

### 管线对象与着色器组

光追管线以 `struct vk_pipeline` 为基类，另有 `struct panvk_rt_pipeline` 存本驱动的字段，并自带一套 `vk_pipeline_ops`。公共运行时按 `vk_pipeline` 取销毁入口与绑定点。本驱动不用公共运行时的 `struct vk_rt_pipeline`：那一个把每个阶段编成单独的 `vk_shader`，按硬件调度写着色器组记录 [参考: mesa/src/vulkan/runtime/vk_pipeline.c:2672]，是带硬件光线追踪单元的驱动的做法。Mali 没有着色器之间的调用，接不上。

| 字段 | 内容 |
|---|---|
| `layout` | 建管线时给的布局，管线活着期间不能释放；库管线可以为 `VK_NULL_HANDLE` |
| `is_library` | 带 `VK_PIPELINE_CREATE_2_LIBRARY_BIT_KHR` 时为真 |
| `max_ray_recursion_depth` | 建管线时给的 `maxPipelineRayRecursionDepth`，链接库时与最终管线核对 |
| `groups`、`group_count` | 组表，按 `pGroups` 的次序；从库收进来的组接在后面 |
| `stages`、`stage_count` | 阶段表，按 `pStages` 的次序；每项存 SPIR-V 转出的 NIR、NIR 的共享计数、阶段种类、显式布局后的局部变量字节数与命中属性字节数 |
| `shader` | 整条管线编出的一个计算着色器，光线生成、命中与可调用阶段都内联在里面；库管线为 NULL |
| `segments`、`segment_ctx` | 循环调度路径的段号表与它的内存；单体路径与库管线为 0 与 NULL |
| `stack_capacity` | 循环调度路径编进着色器暂存区的栈容量（字节）；单体路径与库管线为 0 |

组表项是 `struct panvk_rt_group`，四个着色器下标 `general`、`closest_hit`、`any_hit`、`intersection` 未用时写 `VK_SHADER_UNUSED_KHR`。三角形组忽略相交着色器；程序化组只在相交着色器存在时收任意命中 [参考: mesa/src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c:18-63]。

组句柄是设备级原子计数器分配的 32 位号，从 1 起，0 留给零组。`vkGetRayTracingShaderGroupHandlesKHR` 每组写 32 字节：前 4 字节是组号（小端），其余 28 字节为 0 [参考: mesa/src/gallium/frontends/lavapipe/lvp_private.h:498-500]。规范要求 `shaderGroupHandleSize` 恰为 32 [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:790-812]。记录里的句柄全 0 是零组，语义是"全部着色器都是 `VK_SHADER_UNUSED_KHR`"的组 [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:660-665]；按句柄逐组比较时 0 与任何组号都不相等，因此不必另生成判断。

当 `dataSize` 小于 `groupCount × 32` 时，`vkGetRayTracingShaderGroupHandlesKHR` 写一行原因并返回 `VK_ERROR_OUT_OF_HOST_MEMORY`；这个入口没有别的错误码可用。

阶段里对载荷（`nir_var_shader_call_data`）与命中属性（`nir_var_ray_hit_attrib`）的访问，在预处理时换成"固定名基址变量加偏移"的解引用。两个基址变量是 `nir_var_shader_temp` 变量，内联进整管线时按名字换成目标着色器的同名变量。基址的取值见"载荷与命中属性的传递"。命中属性块超过 32 字节时建管线失败并写原因，32 是物理设备报告的 `maxRayHitAttributeSize`。

### 两条编译路径

库管线不选路径、不编译，只建对象、各阶段的 NIR 与组表；最终管线按自己的阶段判断路径。判定按下面的次序，命中第一条即定：

| 条件 | 采用的路径 |
|---|---|
| 阶段数不少于 50 | 循环调度 |
| 有可调用阶段 | 循环调度 |
| 最近命中或未命中阶段里有 `trace_ray` | 循环调度 |
| 其余 | 单体 |

选择循环调度路径时写一行原因，写出管线、阶段数、组数与命中的条件。这一行不是拒绝，用于在日志里认出管线采用的路径。

单体路径把整条管线展开成一个直线程序，不经过暂存区栈，单层管线代价最小。光线生成按组句柄分派后内联到入口里；`trace_ray` 换成遍历加最近命中或未命中的分派；任意命中与相交着色器内联进遍历的两个回调 [参考: mesa/src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c:480-723]。

循环调度路径用于其余管线。光线生成、最近命中、未命中与可调用四类阶段各经 `nir_lower_shader_calls` 切成"开头段加每个调用点之后的恢复段" [参考: mesa/src/compiler/nir/nir_lower_shader_calls.c:1923-2058]；相交与任意命中不切，它们的 `report_ray_intersection`、`ignore_ray_intersection` 与 `terminate_ray` 内联进遍历回调。

选择循环调度路径的理由各有三项：当阶段数到 50 时，整份内联的着色器过大，编译时间与指令缓存都变差；当管线有可调用阶段时，目标着色器由着色器表在运行时指定，不能静态内联；当最近命中或未命中里再发光线时，单体路径要按嵌套层数重复内联，而 `maxRayRecursionDepth` 报 31，按深度展开的代码量随深度成指数增长。这三种情况都采用循环调度路径。

循环调度路径的计算着色器主体是一个循环，工作组大小 16×1×1（见"光线到工作组的折算"）。入口计算线性下标，越界的调用者直接返回；随后读光线生成表项，按组句柄取第一段的段号；循环按当前段号分派：

1. 段号为 0 时退出循环。
2. 段号为 1 时运行遍历段。
3. 其余段号逐个比较，命中即内联那一段；进入分派前先把段号置 0，没有段命中即退出。

### 内联前的降返回

两条路径内联的都是函数体：单体路径内联光线生成、最近命中与未命中阶段，两条路径都把任意命中与相交阶段内联进遍历回调，循环调度路径另把切出的每一段内联进调度循环。内联之前，阶段或段里的 `halt` 先换成 `return`，再把返回降成控制流，使它只结束本阶段或本段的区域。

降返回用整份着色器的 `nir_lower_returns`，不用只降一个函数的 `nir_lower_returns_impl`：

- `nir_lower_returns` 先运行 `nir_opt_remove_phis`，去掉只剩一个来源的 phi，再逐个函数降返回 [参考: mesa/src/compiler/nir/nir_lower_returns.c:300-312]。
- `nir_lower_returns_impl` 遇到"一支返回、另一支落到后面"的 if 时，把 if 之后的代码移进不返回的那一支，并断言 if 之后的块不以 phi 开头；断言的注释写明这类 phi 应先由 `opt_remove_phis` 去掉 [参考: mesa/src/compiler/nir/nir_lower_returns.c:130-141]。
- 循环调度路径切出的开头段带有这类 phi：`nir_lower_shader_calls` 在开头段的调用点之后插入 `halt`，调用点所在的那一支不再落到合并块，合并块里跨过调用点的值只剩另一支一个来源。它对恢复段运行了 `nir_opt_remove_phis`，对开头段没有运行 [参考: mesa/src/compiler/nir/nir_lower_shader_calls.c:2002-2014]。例如最近命中里 `if (depth == 0) { trace_ray …; 改记录 }` 之后再写记录，开头段的合并块以一串单来源的 phi 开头。
- 阶段内联同理：`halt` 换成的返回落在某一支的末尾时，合并块只剩另一支一个前驱。

RADV 与 lavapipe 降返回同样用整份着色器的这一遍 [参考: mesa/src/amd/vulkan/nir/radv_nir_rt_stage_cps.c:580]、[参考: mesa/src/amd/vulkan/nir/radv_nir_rt_stage_monolithic.c:273]、[参考: mesa/src/amd/vulkan/nir/radv_nir_rt_traversal_shader.c:395]、[参考: mesa/src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c:1086]。要内联的临时着色器只有入口一个函数，两种调用降的范围相同。

### 着色器记录缓冲的降低

阶段读着色器记录缓冲（SPIR-V 的 `ShaderRecordBufferKHR`）时，`spirv_to_nir` 不建变量，把访问转成以 `load_shader_record_ptr` 为基址的 `nir_var_mem_constant` cast 解引用 [参考: mesa/src/compiler/spirv/vtn_variables.c:459-466]。`panvk_lower_nir` 把 `nir_var_mem_global` 与 `nir_var_mem_constant` 放在同一遍里按 `nir_address_format_64bit_global` 降成 64 位地址的全局读，做法照 RADV 与 lavapipe [参考: mesa/src/amd/vulkan/radv_shader.c:814]、[参考: mesa/src/gallium/frontends/lavapipe/lvp_pipeline.c:374-376]。只降全局内存时，这类解引用留到 Bifrost 后端，后端断言 `should've been lowered`。记录指针的取法见"着色器表的寻址"。

### 载荷与命中属性的传递

两条路径都照 lavapipe 的做法：载荷是调用方的一个普通局部变量，`trace_ray` 与 `execute_callable` 的载荷操作数就是这个变量的地址；被调阶段按载荷基址变量加偏移读写同一块暂存区 [参考: mesa/src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c:741-748]。

- 单体路径：载荷操作数经显式布局后是调用方载荷变量的暂存区偏移，内联的最近命中、未命中、任意命中与相交阶段把它当载荷基址。命中属性放在暂存区开头的命中属性区（同上，下限 16、上限 32），基址是 0；着色器自己的变量从它之后排起 [参考: mesa/src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c:126、169-173]。
- 循环调度路径：载荷操作数是调用方载荷变量相对本层帧底的偏移，被调者的载荷基址是它减去本调用点压下的帧与返回项，即相对被调一层帧底的偏移，见"段号与栈的约定"。命中属性写在被调一层的帧底，最近命中阶段在自己帧的偏移 0 处读它。

不能照 RADV 用"载荷基址加变量的 `driver_location`"作操作数。RADV 先把光线生成阶段的载荷变量本身挪进一块专用的载荷存储，`driver_location` 指的是那块存储里的位置 [参考: mesa/src/amd/vulkan/nir/radv_nir_lower_hit_attrib_derefs.c:113-128、203-211]。本驱动的载荷变量仍是暂存区里的局部变量，按那个算式计算得到的是另一块地址：被调者写进那块地址，调用方读自己的局部变量，读到的是初值。

### 段号与栈的约定

段号是 32 位：0 是结束，1 是遍历段，从 2 起按阶段在管线里的次序连续分配。每个可切的阶段占"1 加该阶段的恢复段数"个号；相交与任意命中不占段号。

返回标记是 `0xffffffff`。段结束时调度变量仍是这个值，表示这一段没有发出调用，应当弹掉返回项并回到先前记下的恢复段；组句柄在表里查不到目标阶段时也给这个值，调用按"没有目标阶段"直接返回。

光线生成是唯一的例外：光线生成段是最外层，没有返回项可弹。光线生成段的段结束时段号仍是返回标记，就把段号置 0 而不弹栈，循环随即退出（`panvk_nir_rt_calls.c` 的 `panvk_rt_calls_emit_return`）。

栈放在调度循环着色器声明的暂存区开头，长度是建管线时定下的栈容量，栈指针的初值是 0；着色器自己的静态变量（遍历的栈、状态变量）排在栈之后。栈不能像 RADV 那样在编译之后另加：PanVK 的预处理 `bifrost_preprocess_nir` 先用 `nir_lower_scratch_to_var` 把整段暂存区换成一个按声明大小定长的数组，再按 vec4 对齐降回暂存区，声明范围之外的访问在这一步就没有对应的存储。lavapipe 同样把栈放在编译期声明的暂存区里 [参考: mesa/src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c:1060、1100-1110]。

每一层（一个阶段的一次执行）的帧从栈指针 S 起：

| 偏移 | 内容 |
|---|---|
| `[S, S + 局部变量)` | 阶段的局部变量；最近命中阶段的开头是该管线的命中属性区（各阶段声明的命中属性块大小的最大值，按 16 字节取整，下限 16、上限 32） |
| `[S + 局部变量, S + 帧大小)` | 切分存下的、跨过调用点仍要用的值 |

切分之前先把阶段的局部变量与载荷访问降成相对帧底的暂存区读写，再运行 `nir_lower_shader_calls`，与 RADV 的次序相同 [参考: mesa/src/amd/vulkan/radv_pipeline_rt.c:392、432]。切分把跨调用点的值排在局部变量之后 [参考: mesa/src/compiler/nir/nir_lower_shader_calls.c:564]。局部变量若留到切分之后才降低，开头段与恢复段各有一份，调用之后读到的是另一份的值。

段里的全部暂存区读写都按运行时的栈指针平移 [参考: mesa/src/amd/vulkan/nir/radv_nir_rt_stage_cps.c:250-258]。调用点（`trace_ray` 与 `execute_callable`）的做法照 RADV 的 CPS 写法，只把 64 位的恢复着色器地址换成 32 位段号 [参考: mesa/src/amd/vulkan/nir/radv_nir_rt_stage_cps.c:151-157、192-258]：

1. 令 `stack_ptr = S + 帧大小`，帧大小是调用点的栈字节数按 16 字节向上取整。
2. 在 `stack_ptr` 处存 32 位返回段号，按 16 字节对齐。
3. 再令 `stack_ptr = S + 帧大小 + 16`。
4. 被调者的载荷基址 = 载荷操作数 − 帧大小 − 16。

恢复段开头令 `stack_ptr -= 帧大小`；返回时令 `stack_ptr -= 16`，读该处的返回项并按它继续。于是调用者的局部变量与跨过调用点的值在 `[S, S + 帧大小)`，返回项在 `S + 帧大小`，被调者从 `S + 帧大小 + 16` 起；被调者按自己的栈指针加载荷基址读写，正好落回调用方的载荷变量。

两条不变量保证循环不会无界：段号 0 是唯一的出口；栈指针不小于初值，每次压栈至少加 16，每次弹栈都对应先前的一次压栈。

遍历段在被调一层的位置上运行，栈指针已是被调一层的帧底。任意命中与相交阶段内联在遍历段里，它们的局部变量是整份着色器的静态变量，不按栈指针寻址；遍历段因此在遍历期间把载荷基址换成绝对偏移（栈指针加载荷基址），把命中属性的基址置成栈指针，遍历结束后把载荷基址换回相对值。

遍历段用状态变量里存下的光线参数运行一遍遍历，两个回调里内联任意命中与相交着色器。遍历之后按结果选下一段：命中且未设 `SkipClosestHitShader` 时，按命中记录里的组句柄取最近命中的开头段；未命中时，按 `missIndex` 取未命中的开头段；命中但设了 `SkipClosestHitShader` 时，段号置返回标记，不运行命中与未命中的着色器。

### 着色器表的寻址

着色器读一份 `VkTraceRaysIndirectCommand2KHR`：四张表的地址、大小与步长，以及 `width`、`height`、`depth` [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:444-506]。它的 64 位地址放进计算 sysval `rt_table_addr`，着色器经推常量区读取。

| 表 | 记录下标 | 记录地址 |
|---|---|---|
| 命中 | `(实例结点的 24 位实例记录偏移) + (sbtRecordOffset 的低 4 位) + 几何号 × (sbtRecordStride 的低 4 位)` | 表基址 + 步长 × 下标 |
| 未命中 | `missIndex` 的低 16 位 | 表基址 + 步长 × 下标 |
| 可调用 | `sbtRecordIndex` | 表基址 + 步长 × 下标 |
| 光线生成 | 只有一条记录，不按下标 | 表基址 |

记录地址起的前 32 字节是组句柄，其后是应用数据；记录指针指应用数据的起点，即记录地址加 32。

命中记录的完整规则见规范 [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:790-812]；`sbtRecordOffset` 与 `sbtRecordStride` 只取低 4 位、`missIndex` 只取低 16 位的写法照 RADV 与 lavapipe [参考: mesa/src/amd/vulkan/nir/radv_nir_rt_stage_monolithic.c:316-322]。

取低 24、16、4 位用与运算，不用位域指令。理由：bifrost 的编译选项不设 `has_bfe`，`ubfe` 一类指令进后端即触发 `Unknown ALU op` 断言 [参考: mesa/src/panfrost/compiler/bifrost/bifrost_compile.h:132-135]。

同一组算式有 C 版本与 NIR 版本，逐项对应；单测按期望值核对 C 版本。

### 光线到工作组的折算

光线生成着色器的工作组大小是 16×1×1，等于 `pan_subgroup_size`。线性调用下标与三个启动下标按下面计算（`W` 是工作组大小）：

```
线性下标 = (工作组号.y × 组数.x + 工作组号.x) × W + 本组调用号.x
启动下标 = (下标 % w, (下标 / w) % h, 下标 / (w × h))
```

线性下标不小于 `w × h × d` 的调用者直接返回。三个维度的乘积按 64 位计算；按每维比较会遗漏"每一维都不超、乘积落在网格外"的情形。

组数按线性下标折成二维网格：`n = ceil(w × h × d / W)`，`组数.x = min(n, 65535)`，`组数.y = ceil(n / 65535)`，`组数.z = 1`。三个维度之积为 0 时不派发。

理由：光线数是应用给的任意三维，而 `maxComputeWorkGroupCount` 每维只有 65535（本驱动报告的值），`maxRayDispatchInvocationCount` 报 2^30；光线数不能直接视为组数 [参考: ext-src\vulkan-docs\chapters\commonvalidity\trace_rays_limits_common.adoc:8-23]。三维之积超过 `maxRayDispatchInvocationCount` 时属应用的错误：直接派发拒绝并写一行原因，间接派发由换算着色器写 0。

`gl_WorkGroupID` 经 PanVK 的 sysval 降低后已含拆片的基工作组号，线性下标因此在拆片派发时不变。

`W` 一律取 16，深递归不另调：把深递归档降到 4（每包的射线数降到四分之一）时，开发板上八例里七例通过但都比 16 那一档慢 25%～40%，深度 15 的三角形一例仍在同一个时刻丢设备（24.3 s，与工作组大小无关）。拆分侧仍是 `min(工作组数, max_pieces)` 一个工作组一片。

旋钮 `RK_VK_RT_SWIZZLE` 为 1、工作组是 16 个调用者、且 `w` 与 `h` 都不小于 4 时按 4×4 小块排布：一个工作组的 16 个调用者是同一个小块，组内号 `l` 的第 0、2 位给 x、第 1、3 位给 y（Z 序），小块按行排、一层接一层：

```
T = 线性下标 / 16，l = 线性下标 % 16
tiles_x = ceil(w / 4)，tiles_y = ceil(h / 4)，r = T % (tiles_x × tiles_y)
u = (l & 1) | ((l >> 1) & 2)，v = ((l >> 1) & 1) | ((l >> 2) & 2)
启动下标 = (4 × (r % tiles_x) + u, 4 × (r / tiles_x) + v, T / (tiles_x × tiles_y))
```

组数是小块数 `tiles_x × tiles_y × d`，折成二维网格的写法同上；启动下标的任一维不小于对应维度的调用者直接返回（小块边上多出来的格子与网格折成二维时多出来的组都在这里挡掉）。直接派发的组数、间接派发的换算着色器与光线生成着色器三处按同一条件选排布：管线建立时记下旋钮，派发按绑定管线记的值算组数，换算着色器按它分两份元管线，着色器从表里读三个维度、不另传模式位。`w` 或 `h` 小于 4 时整次派发照按行排布，不在同一次派发里混用两种排布：混用时一个像素可能被两个调用者各算一次。缺省 0，依据见"性能的取法"。

### 间接派发的换算

三种派发共用"命令缓冲内存里的一整份 `VkTraceRaysIndirectCommand2KHR` 加一次计算派发"的做法：

| 入口 | 表与维度的来源 | 驱动做什么 |
|---|---|---|
| `vkCmdTraceRaysKHR` | 应用按四份 `VkStridedDeviceAddressRegionKHR` 与三个维度直接给出 | 把整份结构写进命令缓冲内存，按折算出的三个组数派发 |
| `vkCmdTraceRaysIndirectKHR` | 四份表由应用给出，三个维度在应用的 `VkTraceRaysIndirectCommandKHR` 里 | 写四份表；换算着色器读三个维度、换算成组数写进命令缓冲内存，并把三个维度回写到驱动表的 `width` 处；屏障后用间接计算派发读三个组数 |
| `vkCmdTraceRaysIndirect2KHR` | 整份 `VkTraceRaysIndirectCommand2KHR` 由应用给出 | 表与三个维度都在应用内存里；换算着色器只写三个组数，不回写 |

回写地址是"表基址加 `width` 的偏移"，不是表基址。表基址的头两个字段是光线生成记录的地址与大小，从基址回写会覆盖这两个字段。

换算着色器是单线程的内部计算着色器，只有 32 位整数。两级相乘用 `umul_high` 的高位判越限，越限按 0 处理，下一级的因子因此不会溢出；除数是常数 16 与 65535。三个维度之积为 0 或任一级越限时，三个组数都写 0，这一段不派发。

换算着色器用 `nir_builder` 写、经 `vk_meta` 建管线，不进 libpan 的预编译。

换算着色器写组数与读取它们之间有一条屏障：源侧是计算着色器写，目的侧是 `DRAW_INDIRECT` 与光追着色器读。`INDIRECT_COMMAND_READ` 在处理间接绘制、派发与光追命令时出现，落在 `DRAW_INDIRECT` 阶段 [参考: ext-src\vulkan-docs\chapters\synchronization.adoc:994-1001]。

计算子队列的阶段掩码补上 `RAY_TRACING_SHADER_BIT_KHR` 与 `DRAW_INDIRECT`。不补这两项时，应用以 `DRAW_INDIRECT` 为目的阶段的屏障换算不到这条子队列，先写三个维度的计算着色器不会先执行完，换算着色器因此读到旧值。

### 光追绑定点的状态互换

命令缓冲有两份同构的计算状态：`state.compute` 是计算绑定点的一份，`state.rt` 是光追绑定点的一份。两份各有描述符集、着色器、sysval、推常量索引与脏位。

`panvk_cmd_get_desc_state` 对 `VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR` 返回 `state.rt`。绑描述符集或推描述符集时，六个光追阶段位（光线生成、任意命中、最近命中、未命中、相交、可调用）任一出现，就落到 `state.rt`。三组描述符状态各存一份，绑定一组不扰动其他两组。

派发时光追管线时，驱动做四件事：

1. 把 `state.compute` 与 `state.rt` 整份互换。
2. 把派发表地址写进互换后的计算 sysval。
3. 经现有的计算派发入口派发，直接派发按三个组数，间接派发按命令缓冲内存里的三个组数。
4. 派发之后换回，并把两组全标脏。

理由：计算派发路径读 `state.compute`；整份互换之后，派发路径不必知道光追。换回时两组都与 GPU 上的状态不再对应，因此全标脏，各自下一次派发重建资源表、着色器代码与推常量。

推常量不互换：规范规定推常量是命令缓冲级的状态，两组引用同一份。

绑定时把管线的计算着色器、缺省栈大小、栈容量与"是否要求动态栈"记进命令缓冲。每线程 TLS 就是编出着色器的 `info.tls_size`，由现有的计算派发路径写进 TLS 描述符，光追派发不改动它。

### 栈大小与栈容量

管线的缺省栈大小按规范公式 [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:921-945]：

```
rayGenStackMax + min(1, depth) × max(closestHitStackMax, missStackMax, intersectionStackMax + anyHitStackMax)
             + max(0, depth − 1) × max(closestHitStackMax, missStackMax) + 2 × callableStackMax
```

`depth` 是 `maxPipelineRayRecursionDepth`。计算按 64 位并饱和到 `UINT32_MAX`：`depth` 由应用给，乘法可能溢出；溢出后回绕会得到一个很小的值，编进着色器的栈因此过小。

一个阶段的栈大小是 `max(局部变量按 16 字节取整, 各调用点的帧大小 + 16)`：局部变量含最近命中阶段帧底的命中属性区（各阶段声明的命中属性块大小的最大值，按 16 字节取整，下限 16——三角形的两个重心坐标总要写进去——上限 32），帧大小见"段号与栈的约定"。单体路径与库管线为 0，因为那条路径没有栈。相交与任意命中为 0，它们内联在遍历段里，局部变量是整份着色器的静态变量。

`vkGetRayTracingShaderGroupStackSizeKHR` 的分支：一般、最近命中与相交取组里对应阶段的栈大小；组里有相交着色器时任意命中回答 0，因为任意命中内联在相交着色器里；表外值回答 0。组号越界时回答 0 并写一行原因。

栈容量是循环调度路径编进着色器暂存区的栈字节数，在建管线时按同一个公式计算，再加同一块命中属性区的栈顶预留（同上，下限 16、上限 32）：最深一层的遍历把命中属性写在被调一层的帧底，组里没有最近命中着色器时这一块不在任何阶段的栈大小里。预留只补差额——某一层在公式里记的帧不小于这一块时，那块写入落在该层的帧里、容量已覆盖，不再补（`panvk_rt_stack.h` 的 `panvk_rt_stack_capacity`）。可调用一项的层数：

| 管线 | 可调用一项 | 依据 |
|---|---|---|
| 不带 `VK_DYNAMIC_STATE_RAY_TRACING_PIPELINE_STACK_SIZE_KHR` | 2 倍，栈容量 = 缺省栈大小 + 32 | 规范的缺省栈大小就是这条管线可用的栈 |
| 带动态栈大小 | 31 倍 | 动态值在派发时才知道，而栈容量要在编译时定下；lavapipe 按最坏情况取 31 倍 [参考: mesa/src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c:1105-1109] |

栈容量的上限是 2^28 字节，即每线程 TLS 上限 2 GiB 的 1/8：栈在暂存区里每 4 字节占 16 字节 TLS，另给着色器自身的变量与寄存器溢出槽留出地方。超过时建管线失败，写出管线、深度、是否带动态栈、所需容量与上限。

线程栈整块：光追派发与其它派发一样，用命令池共用的一块 TLS，在 `vkEndCommandBuffer` 的 `emit_tls` 里分配，取法见[细分的设计](../../../vulkan/gs-tess-so/tessellation/design.md)的"VK-GTS-TESS-TLS 细分器的线程栈"一节。整块 = 每线程栈 × 每核 TLS 实例数 × 核号范围，每核实例数与上游相同取每核最大线程数 [参考: ext-src\mesa-main\src\panfrost\vulkan\csf\panvk_vX_cmd_buffer.c:54-57]，本板 2048，核号范围 19。每线程栈由编出着色器的 `tls_size` 定，应用设的栈大小（`pfnSetPipelineStackSize`、`vkCmdSetRayTracingPipelineStackSizeKHR`）不进这个算式。开发板上 `-rtp` 的光追管线每线程栈 8 KiB（`tls_size` 在 4097～8192 字节之间），整块 304 MiB。

这块的分配标志与上游的 TLS 池相同，是 `PAN_KMOD_BO_FLAG_NO_MMAP`（第 2 位，分配失败行里的 `flags=0x4`），用户态从不 `Lock2` 它 [参考: ext-src\mesa-main\src\panfrost\vulkan\csf\panvk_vX_cmd_buffer.c:989-996；ext-src\mesa-main\src\panfrost\lib\kmod\pan_kmod.h:103-104]。kmod 把它换成私有标志 `RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE`（`pan_wddm_kmod.c` 的 `wddm_bo_alloc`）。内核驱动只报一个光圈段，dxgkrnl 拒绝光圈段里 `CpuVisible` 为 0 的分配，因此这块与其它 PanVK 分配一样报 `CpuVisible` 与 `PermanentSysMem`（`driver/alloc.c` 的 `RkgDxgkCreateAllocation`；内核日志 `flags2 3 (cpuvis 1) priv flags 1`）。

32 位进程里的大块：按每核 4096 个实例分配时这块是 608 MiB。D3D12 光追探针的 32 位进程在一块存活期间再建一块，`D3DKMTCreateAllocation2` 回 `0xC01E0100`（`STATUS_GRAPHICS_NO_VIDEO_MEMORY`）：内核驱动已建成并打开这份分配，0.3 ms 后 dxgkrnl 关闭并销毁了它，内核驱动一侧没有拒绝。同样时序下 ARM64 与 x64 进程不失败，且建第二块那一刻内核驱动记录的存活分配在两个架构上相同（53 份，共 `0x2ED40000` 字节）（以上为开发板实测）。差别只在进程位数；dxgkrnl 在打开之后的哪一步对 32 位进程失败，资料里没有查到：CPU 可见的分配以 section 对象作后备 [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\allocation-usage-tracking.md:41]，建分配时是否占用进程的地址空间没有写明 [推断]。按上游的每核实例数，块减半为 304 MiB，两块合计等于当时在 32 位进程里建成的一块。

动态栈大小：`vkCmdSetRayTracingPipelineStackSizeKHR` 把值记在命令缓冲上 [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:7940-7962]。这个值不决定任何分配，与 lavapipe 相同，lavapipe 对这条命令不做任何事 [参考: mesa/src/gallium/frontends/lavapipe/lvp_execute.c:5319-5320]。派发时它只用于一项诊断：超过栈容量时仍然派发，写一次警告。管线要求动态栈而命令缓冲没有调用过这个入口时，驱动按缺省值并写一行原因。单体路径没有栈，动态栈大小对它不生效。

限制：调用嵌套比栈容量覆盖的更深时（不带动态栈大小的管线里可调用着色器嵌套超过 2 层，带动态栈大小的超过 31 层），栈会越过声明的暂存区。规范把栈大小够用作为应用的义务，驱动在录制时查不出调用深度。

### 管线库

带 `VK_PIPELINE_CREATE_2_LIBRARY_BIT_KHR` 的管线只建对象、各阶段的 NIR 与组表，不编译，组句柄仍然分配。库的布局可以为 `VK_NULL_HANDLE`，因为库不编译。

最终管线经 `VkPipelineLibraryCreateInfoKHR` 把各库的阶段接在自己阶段之后、组接在自己组之后。组里四个着色器下标按该库的阶段起点换算，`VK_SHADER_UNUSED_KHR` 不变，句柄沿用 [参考: mesa/src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c:64-94]。规范要求从库取出的句柄在链接它的管线里相同。

库的阶段 NIR 与最终管线共用同一份，靠引用计数存活：库先销毁不影响最终管线；编译前先克隆，不改动库里存下的 NIR。

链接时核对三项，不符时拒绝并写原因：

1. `pLibraries` 的每一项都是用 LIBRARY 位建的光追管线。
2. 各库的 `maxPipelineRayRecursionDepth` 与最终管线相等 [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:6971-6975]。
3. `pLibraryInterface` 的两个上限（载荷与命中属性）不被任何一个阶段超过，各库的这两个上限也与最终管线相等 [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:6981-6985]。

库管线不能直接绑定：它的 `shader` 为 NULL，`vkCmdTraceRays*` 写一行原因并跳过这次派发。光追管线不进 `VkPipelineCache`，只在最终管线上编译一次。

### 管线二进制

本驱动不为光追管线出管线二进制。

- `vkCreatePipelineBinariesKHR` 遇到光追管线（管线句柄的绑定点是光追，或创建信息的 pNext 链里有光追管线创建信息）返回 `VK_PIPELINE_BINARY_MISSING_KHR` 并写一行原因。
- `vkGetPipelineKeyKHR` 遇到同一个结构返回 `VK_ERROR_FEATURE_NOT_PRESENT` 并写一行原因。

理由两项：光追管线不进管线缓存，内部缓存里没有对应项，规范允许此时返回 `VK_PIPELINE_BINARY_MISSING_KHR` [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:9368-9373]；公共实现按 `struct vk_rt_pipeline` 取阶段数与阶段表，而 `panvk_rt_pipeline` 的字段顺序不同，读出的阶段数落在别的字段上，随后按这个数取阶段表即访问无效地址。

### 已知限制

- 任意命中或相交阶段里有 `trace_ray` 的管线两条路径都编不出来。单体路径会随嵌套层数重复内联同一个阶段；循环调度路径不切这两类阶段，它们的 `trace_ray` 留在遍历段里，而遍历段不可挂起与恢复。创建时返回 `VK_ERROR_FEATURE_NOT_PRESENT`，原因里写阶段号、阶段种类与该阶段的 `trace_ray` 条数。
- 命中属性块的上限是 32 字节，即物理设备报告的 `maxRayHitAttributeSize`。
- 单体路径没有栈，动态栈大小对它不生效。
- 循环调度路径的栈容量在建管线时定下：可调用着色器嵌套超过 2 层（带动态栈大小的管线超过 31 层）不受支持，见"栈大小与栈容量"。
- 光追管线不进 `VkPipelineCache`，也不出管线二进制。

## D12-ADV-RT-RTSO 状态对象、派发与属性

本章写 D3D12 一侧的光追管线：状态对象收哪些子对象、关联从哪里取、管线配置与库里的 `GeometryIndex()` 怎样换算、每个导出怎样译成 SPIR-V、局部根签名与静态采样器怎样落进着色器记录、标识与栈大小怎样回答、`AddToStateObject` 怎样追加、`DispatchRays` 与经 `ExecuteIndirect` 的 `DispatchRays` 怎样录制。PanVK 一侧的管线对象与整管线编译见上一章。

### 状态对象收哪些类型

建立入口收两种类型：类型 0 的集合与类型 3 的光追管线。类型 4 是可执行状态对象（通用程序与工作图），写一行原因并返回 `E_NOTIMPL`；其余取值不是状态对象类型，写一行原因并返回 `E_INVALIDARG`。

子对象按类型分派。根签名、DXIL 库、已有集合与命中组各类的上限是 256 个，导出也是 256 个。超过上限时整份建立被拒绝，不做部分收录：少收一个子对象会静默丢掉导出或关联。

状态对象配置子对象的标志：

| 标志 | 属于 | 处理 |
|---|---|---|
| `ALLOW_LOCAL_DEPENDENCIES_ON_EXTERNAL_DEFINITIONS`（`0x1`） | 层级 1.0 的集合 | 收下。集合因此允许延迟编译：整理的结果留下，由引用它的光追管线一并编译 |
| `ALLOW_EXTERNAL_DEPENDENCIES_ON_LOCAL_DEFINITIONS`（`0x2`） | 层级 1.0 的集合 | 收下。它是允许容器的其余部分依赖集合的导出，不是要求它这样做 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3383] |
| `ALLOW_STATE_OBJECT_ADDITIONS`（`0x4`） | 层级 1.1 的 `AddToStateObject` | 收下。两种状态对象上含义不同：光追管线表示可被追加，建立入口据此把它建成"库加自链接"两步；集合上是"带这一位的集合可被任意可执行状态对象引用，不带这一位的只能被同样不带这一位的引用"，这一对规则由运行时把关，本驱动不校验也不写原因 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3385、3791-3794] |

- 多个配置子对象的标志按位累积。
- 集合带外部依赖且确实缺定义时写一行原因并返回 `E_INVALIDARG`：集合必须自洽，而追加部分同样必须自洽，`AddToStateObject` 补不上这类定义。只有集合确实带着解不开的依赖时才拒绝：它的导出表里没有定义的导出，或命中组导入的着色器不在集合里；标志本身是"允许"。
- 带 `0x1` 的集合在下列情形延迟编译：摘要里有带未解析标志的导出、命中组的 `SummaryFlags` 不为 0、命中组导入的着色器不在导出表里、缺两个配置之一。

### DXIL 库的两种形态

DXIL 库子对象的描述 `D3D12DDI_DXIL_LIBRARY_DESC_0054` 只有码流指针 `pDXILLibrary`、导出个数与导出表，没有码流长度；`NumExports` 为 0 时库里的全部导出都交出 [SDK: um/d3d12umddi.h:7844-7849]。规范写明码流由运行时持有，在状态对象存续期间有效，驱动不必复制 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9551]，没有写码流是哪种形态。应用交给 API 的是编译器写出的 DXBC 容器；开发板实测运行时经 DDI 交来的是容器里 DXIL 部分的数据，以 DXIL 程序头开头，首个双字是程序版本 `0x00060063`（种类 6 的库、着色器模型 6.3），与普通着色器入口收到的代码同一形态。驱动两种形态都收：

| 形态 | 识别 | 长度 |
|---|---|---|
| DXBC 容器 | 首个双字是 `DXBC`（`0x43425844`） | 第 24 字节处的总大小，不小于 32 字节的容器头 |
| DXIL 程序 | 首个双字不是 `DXBC`，第 8 字节起是位码头的 `DXIL`（`0x4C495844`） | 第 4 字节处以双字计的长度乘 4，不小于 24 字节的程序头 [参考: ext-src\DirectXShaderCompiler-docs\docs\DXIL.rst:3546-3556] |

- 判定次序与普通着色器的代码读法相同：先认容器，再认程序头。整理子对象时只读头里这几个双字。
- 两种头都不是、长度小于头的大小、长度超过 64 MiB 时写一行原因并返回 `E_INVALIDARG`。原因里写子对象号、形态、首个双字与长度；两种头都不是时另写第 8 字节处的双字，长度写作未知。拒绝行的格式见 [reference.md](reference.md) 的"状态对象、属性与派发"一节。
- 两种形态之后的读法相同：码流与长度原样交给翻译库。`d3d12_dxil_program_read` 对容器先从部分表取 `DXIL` 部分，对程序直接读程序头，再核对种类是库（6）、着色器模型与位码。程序的种类不在整理子对象时核对，两种形态的种类核对都在这一处。
- 导出名不从码流里取。函数摘要给出每个导出的未修饰名与修饰名 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9605-9616]；翻译库从位码的 `dx.entryPoints` 元数据列出入口，按修饰名或未修饰名找函数 [参考: ext-src\dxil-spirv\dxil_spirv_c.cpp:514-538, 590-604]。容器里的运行时数据部分（`RDAT`）不读，程序形态因此不缺导出信息。
- 库里用 HLSL 定义的子对象（命中组、配置、关联等）由运行时拆成普通的 DDI 子对象交下，驱动在库里看不到它们 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9486-9488]。

### 关联从哪里取

运行时会先把 API 一层的子对象关联（含默认关联）折算成每个导出的一份列表，放进它生成的函数摘要子对象交给驱动，驱动不必再解默认关联与显式关联的规则 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9485-9494]。DDI 一层因此收不到 `SUBOBJECT_TO_EXPORTS_ASSOCIATION` 与 `DXIL_SUBOBJECT_TO_EXPORTS_ASSOCIATION` 两种子对象，收到时按不合格拒绝。

函数摘要只列着色器导出，不列命中组：「For each shader export (not function export) in a state object being created, this struct tells the driver which subobjects have been associated with it」[参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9605-9607]。命中组的未解析标志写在命中组描述自己的 `SummaryFlags` 里 [SDK: um/d3d12umddi.h:7889-7897]。开发板实测：HelloWorld 的命中组 `MyHitGroup` 不在摘要里。驱动因此为摘要里没有结点的每个命中组在导出表末尾追加一项：名字是 `HitGroupExport`，没有修饰名，也没有关联。命中组的标识、栈大小与着色器表都按这一项取用。摘要里列了命中组的结点时用那个结点，不再追加。

可关联的子对象只有四类：全局根签名、局部根签名、着色器配置与管线配置。关联按子对象指针认。冲突按子对象的定义判，不按出现次数判：同一子对象可以被多处关联引用，只有不同的子对象定义落到同一个导出上才是冲突 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1827-1829, 1842-1844]。运行时把命中组上的关联折到组内着色器的结点上，着色器自己另有同一份关联时，结点里就有两次 [推断]。开发板实测：探针 `-rtp` 的 `rtp_hg0_chit` 两次关联局部根签名子对象 7。下表中拒绝的情形写一行原因并返回 `E_INVALIDARG`：

| 情形 | 结果 |
|---|---|
| 同一个根签名子对象在一个导出的关联里出现两次，或两个子对象引用同一个根签名对象 | 收下，按一个算 |
| 一个导出关联两个不同的根签名对象（全局或局部） | 拒绝。一处导出只能用一套根参数 |
| 着色器配置或管线配置与状态对象的那一份取值不同 | 拒绝。规范要求整个状态对象取值一致 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1925-1927, 3595-3598, 3620-3623]。取值相同的配置出现几次都收下 |
| 关联到不可关联的子对象 | 拒绝 |
| 库导出的名字在函数摘要里没有结点 | 拒绝 |
| 导出名出现在两份 DXIL 库里 | 拒绝 |
| 光追管线的导出带未解析标志，或命中组的 `SummaryFlags` 不为 0 | 拒绝。只有集合可以带未解析的依赖 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9632-9636] |
| 命中组与组内三个着色器的局部根签名不同 | 拒绝。规范要求两者一致 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1886-1899] |
| 导出表已有 256 项时还要追加命中组 | 拒绝 |
| `NumExports` 为 0，或摘要里没有结点 | 整段跳过，不拒绝 |

- 命中组的局部根签名判据：摘要里有命中组的结点且带局部根签名时以它为准，否则取组内第一个着色器的关联，其余着色器与它比。两个关联"相同"指同一个根签名子对象，或两个子对象引用同一个根签名对象。
- 命中组三个位置上的着色器阶段与位置相符同样当场核对：任意命中位置必须是任意命中阶段，最近命中与相交同理。
- 管线配置读哪一版结构，按适配器回答的光追层级与 DDI 构建号定：
  - 层级不低于 11（即 1.1 与 1.2）且构建号不低于 0075 时按 `D3D12DDI_RAYTRACING_PIPELINE_CONFIG_0075` 读，另读 `Flags`。带 `Flags` 的 API 结构 `D3D12_RAYTRACING_PIPELINE_CONFIG1` 要求层级 1.1 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3641]，本驱动回答 1.2，因此这一路是常规路径。开发板实测：层级 1.1 下运行时对普通的管线配置同样交 8 字节，第 4 字节起为 `0x00000000`；本级实测 24 行全部为 0。
  - 层级低于 11（1.0 与 0）时一律按 `_0054` 读，只读 `MaxTraceRecursionDepth`，不读结构之后的 4 字节，也不以 `Flags` 拒绝。开发板实测：按 `_0075` 读时，层级 1.0 的探针进程在两块适配器上第 4 字节起分别读出 0 与 `0x287`（含 `D3D12DDI_RAYTRACING_PIPELINE_FLAGS` 之外的位），那 4 字节不是运行时写的标志。层级回答 0 时后端不报光追管线，运行时不交出这一子对象。
  - 层级取自适配器：打开适配器时按回答 1006 的 `RaytracingTier` 的同一判定算一次，按进程记一份（`d3d12_adapter.c` 的 `d3d12_adapter_rt_tier`）。一个进程里的适配器来自同一台机器，几个适配器的回答相同。建立输入的转储总述一行写出所用的层级。

`Flags` 的判定次序，任一处不合格都写一行原因并返回 `E_INVALIDARG`：

| 取值 | 处理 |
|---|---|
| 0 | 收下，管线不带跳过图元的标志 |
| `0x100`（`SKIP_TRIANGLES`）、`0x200`（`SKIP_PROCEDURAL_PRIMITIVES`） | 收下，换成中立的建管线标志 |
| `0x300`（两位同设） | 拒绝，原因写明两位互斥：等同于给每一次 `TraceRay` 同时上两个互相排斥的光线标志 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5485-5486] |
| 含 `0x400`（`ALLOW_OPACITY_MICROMAPS_0110`） | 收下，换成 Vulkan 的 `VK_PIPELINE_CREATE_RAY_TRACING_OPACITY_MICROMAP_BIT_EXT`（bit 24，与 D3D12 的 `0x400` 不同值，不能按掩码下传），并按它打开翻译库的不透明度微图选项（"不透明度微图"）[SDK: um/d3d12umddi.h] |
| 含其它位 | 拒绝，原因列出 DDI 的三位取值：收下猜不出含义的标志会让管线少做遍历而不报错 |

- 两个收下的标志换成中立描述 `create_flags` 的两位置，取值与 Vulkan 的 `VK_PIPELINE_CREATE_RAY_TRACING_SKIP_TRIANGLES_BIT_KHR`（`0x1000`）和 `..._SKIP_AABBS_BIT_KHR`（`0x2000`）相同，同值由编译期断言核对；PanVK 一侧按原值或进 `VkRayTracingPipelineCreateInfoKHR::flags`，建管线时去掉对应图元的遍历回调。做法照 vkd3d-proton [参考: ext-src\vkd3d-proton\libs\vkd3d\raytracing_pipeline.c:2547-2552]。状态对象建的每一条后端管线与管线库都带同样的位：集合与追加部分的配置必须一致，库与最终管线的标志因此相同。
- 两个标志等同于给管线里每一次 `TraceRay` 上对应的光线标志，但 `RayFlags()` 读不到 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3677-3678]。代价：带 `SKIP_TRIANGLES` 的管线对三角形几何不产生相交，探针 `rtp_cfg1_tri` 与 `rtp_cfg1_proc` 的校验和因此互不相同。
- `Flags` 与 `MaxTraceRecursionDepth` 一起属于"管线配置一致"的比较项：同一个状态对象里的多个管线配置、被引用集合的配置与追加部分相对父对象的配置，任一项取值不同即拒绝。

### 导出怎样译成 SPIR-V

库里的每个导出各译一次，逐导出调用翻译库（`d3d12_shader_dxil_translate_export`）：解析库、按名字取阶段、建转换器、交局部根参数、设通用选项与着色器记录选项、设入口点、装四个资源回调、转换、取码流。名字先按修饰名查、查不到再按未修饰名查：翻译库的入口表对非重载的导出记函数名本身，对重载的导出记修饰名。

- 阶段由翻译库按名字查询，只收六个光追阶段（光线生成、任意命中、最近命中、未命中、相交、可调用）。库对象不收计算与图形阶段。
- 资源先按导出关联的全局根签名映射，全局没有覆盖时再按局部根签名映射一次。两份都没有覆盖时拒绝，原因里写两次的结果。
- 着色器记录里一项描述符的大小按对数 6 交给翻译库，即一项 64 字节。它与着色器可见描述符堆的 GPU 句柄编码里下标乘的 64 是同一个数，翻译库据此把记录里的堆句柄右移 6 位换成堆内下标。
- 与 vkd3d-proton 不同：本驱动不按全局根签名做堆降级（描述符表一律映射到着色器可见堆），也不为空的描述符表补一个占位范围（空表写原因拒绝）。

### 库里的 `GeometryIndex()`

`GeometryIndex()` 是着色器模型 6.5 的库内建函数，翻译与 PanVK 两侧都不改，整条路已通：

- 翻译库把 DXIL 的操作码 213 译成 SPIR-V 的 `BuiltIn RayGeometryIndexKHR` [参考: ext-src/DirectXShaderCompiler-docs/docs/DXIL.rst]、[参考: subprojects/dxil-spirv/opcodes/dxil/dxil_ray_tracing.cpp:317]。
- PanVK 把 `nir_intrinsic_load_ray_geometry_index` 在三处降低（`panvk_nir_rt_pipeline.c` 的遍历回调、`panvk_nir_rt_calls.c` 的可调用路径与 `panvk_vX_rt_pipeline.c` 的段生成），遍历段与光线查询两条路都取得到几何号。
- 前端读 DXIL 程序头时放着色器模型 6.0～6.9 通过，`lib_6_5` 的库因此直接收下，不需要为它加分支。代价：库里的导出按 6.5 编出的位码在只用 6.3 特性的机器上同样运行，本驱动不核这一版本差。
- 几何号是命中所在的几何在构建时的序号。着色器表的记录选择里，几何号乘数取 0 表示几何号不参与选取，同一个命中记录给所有几何命中复用；那是应用给的值，驱动按记录步长换算，不判这两个取值 [参考: ext-src/DirectX-Specs/d3d/Raytracing.md:1973]。

### 局部根签名怎样落到着色器记录

局部根参数按根签名的声明次序逐项交给翻译库，五种调用对应五类参数：根常量、描述符表的开始、表内范围、描述符表的结束、根描述符。表内范围的起点取根签名已经换算的表偏移。

- 局部根签名的上限按规范是着色器记录步长的上限 4096 字节减 32 字节的标识，即 4064 字节 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:965-968]。
- 全局根签名的推常量上限 64 个双字由翻译入口核对：它读根签名的 `push_constant_dwords`，超过 `D3D12_RSIG_MAX_DWORDS` 时拒绝（`d3d12_shader_dxil.c`）。局部根签名不经过这条核对，上限只有规范的那一条。

- 翻译库对空的描述符表返回 `DXIL_SPV_ERROR_INVALID_ARGUMENT`，因此范围数为 0 的表写原因拒绝，不补占位项。
- 局部根签名与全局根签名占用同一个寄存器时拒绝。规范要求两者的寄存器不重叠 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:971-975]。
- 静态采样器合并成状态对象自己的第 3 套：全局根签名的采样器在前，各局部根签名子对象的块按子对象次序接在后面，块内按声明次序。着色器取的绑定号是采样器在自己的根签名里的序号加上那个块的起点，起点在翻译每个导出时交进去。
- 只有全局静态采样器时不另建这一套：此时当前计算根签名的那一套与合并后的内容相同，绑定号都从 0 起，建第二份只多一次 GPU 内存分配。
- 三种情形写原因拒绝：全局根签名不止一个而它们的静态采样器表按位置对不上；两个局部根签名在同一空间与寄存器上定义了不同的采样器（规范要求定义相同 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:974-983]）；合并后的总数超过静态采样器上限 2032。
- 链接进来的已编译集合自带局部静态采样器时按块起点定：它每份带采样器的局部根签名在本次合并表里的块起点与集合建库时相同，就按库链接（绑定号落在同一套上、导出不重译）；起点被挪动（本对象自己的局部根签名排在前面，或另一个集合先占了块），就把这份集合改为并入本次翻译、按最终管线的第 3 套重译它的导出。集合建库时的块起点记在状态对象里，供引用方核对。

### 建管线与集合

全部导出译完之后建组，再经后端表建一条管线：每个光线生成、未命中与可调用导出各一个通用组，每个命中组子对象一个三角形或程序化命中组。集合建成一条管线库，光追管线建一条最终管线。

- 带 `ALLOW_STATE_OBJECT_ADDITIONS` 的光追管线建成"库加自链接"两步：自己的阶段与组、连同已编译集合的库，先建成一条管线库；再建一条只链接这条库、自己没有阶段与组的最终管线，派发用的是后者。依据：追加出来的对象要拿自己的库当父对象的链接目标，而按库取组句柄与按最终管线取组号都要一条稳定的库。不带这一位的光追管线仍是一条管线，不多一步。代价：这条管线每次追加都整条重新编译一次，翻译只做新加的导出。
- 光追管线引用已编译的集合时，经 `VkPipelineLibraryCreateInfoKHR` 把它们链接进来。链接进来的集合的导出不重新翻译，标识沿用集合里的那一份，因此集合与引用它的管线对同名导出返回同一个标识；组栈大小一律按导出在最终管线里的组号重查，见"标识与栈大小"。
- 引用延迟编译的集合时，把它自己的根签名、命中组与函数摘要里的关联并入本次翻译，导出由这条管线编译。
- 引用两个以上集合时，导出按名字在全部被引用集合的导出表里找。同一个名字出现在两个集合里按同一个导出处理、只取一次，两份码流不同时写原因返回 `E_INVALIDARG`。
- 集合交出的导出里，管线导出表还没有的都追加进来。交出哪些按 `EXISTING_COLLECTION` 的导出表，表为空时全部交出 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3535]。函数摘要不列命中组，集合的命中组只能这样进管线的导出表。集合的 DXIL 导出是否逐个出现在管线的摘要里没有查到参考，没有出现时同样补上。导出表写了集合里没有的名字时写原因返回 `E_INVALIDARG`。
- 管线自己没有着色器配置或管线配置时，取第一个带着它的集合的那一份。只由集合组成的光追管线（例如探针的 `rtp_collection`）就是这种情形。两边都有时取值必须相同 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3595-3598, 3620-3623]，不同时写原因返回 `E_INVALIDARG`。
- 管线自身既没有阶段也没有组时按一并编译处理：Vulkan 允许只带 `VkPipelineLibraryCreateInfoKHR` 建管线，D3D12 的集合链接需要它。两者都为 0 的空管线写原因拒绝。

建立失败时不留半个对象：已建出的后端管线、第 3 套与堆内存按相反次序收回。

### 标识与栈大小

| 入口 | 回答 | 名字的形式 |
|---|---|---|
| `pfnGetShaderIdentifier` | 32 字节标识的地址 | 未修饰名或修饰名。只有光线生成、命中组、未命中与可调用四种导出有标识 |
| `pfnGetShaderStackSize` | 该着色器的栈字节数 | 通用组用导出名；命中组写 `组名::closesthit`、`::anyhit` 或 `::intersection` |
| `pfnGetPipelineStackSize` | 当前的管线栈大小 | 无参数 |
| `pfnSetPipelineStackSize` | 无返回值 | 新值 |

- 标识就是后端管线的组句柄，寿命同状态对象。单独的命中着色器（不属于任何命中组）、尚未编译的集合，以及名字写成 `组名::着色器种类` 的查询都返回空：D3D12 的标识给的是整个组 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5155-5168]。
- `pfnGetShaderStackSize` 对不带后缀的命中组名返回 `0xffffffff`。名字不在导出表里、对象没有建成、后缀不是组里有的那个位置同样返回 `0xffffffff`；取到 0 字节是合法回答。
- 组栈大小一律按导出在最终管线里的组号量：组号 = 最终管线自己的组数 + 排在它前面的各库的组数 + 它在库里的组号。PanVK 把库的组接在自己的组之后，库链接库时同样逐层接在后面。理由：PanVK 对管线库回答的组栈大小恒为 0，而追加之后整条管线的编译路径可能变（例如加了可调用着色器之后改走循环调度），按库里的值算会得到 0。标识仍取库里的那一份，不变。
- 缺省管线栈大小按规范公式计算：光线生成的最大栈，加 `min(1, depth)` 乘 `max(最近命中, 未命中, 相交 + 任意命中)`，加 `max(depth − 1, 0)` 乘 `max(最近命中, 未命中)`，再加可调用栈的两倍 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:2650-2708]。`depth` 是管线配置里的最大递归深度。
- 追加出来的对象按规范从父对象此刻的值起步：`pfnGetPipelineStackSize` 返回父对象当时的值，公式算出的那个数只写进建立行 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3782]。
- 集合没有管线栈大小：`pfnGetPipelineStackSize` 返回 0，`pfnSetPipelineStackSize` 写一行原因后忽略。
- 运行时按规范丢弃大于等于 `0xffffffff` 的设定值，驱动收不到这样的值，因此取值原样收下、不做判断 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5244-5245]。

### 追加：`pfnCalcPrivateAddToStateObjectSize` 与 `pfnAddToStateObject`

两个入口在设备核心表的下标 115、116，收 `D3D12DDIARG_ADD_TO_STATE_OBJECT_0072`：类型、子对象数组与 `StateObjectToGrowFrom`（父对象的驱动句柄）[SDK: um/d3d12umddi.h]。追加部分是一份可以单独交给 `pfnCreateStateObject` 的完整描述，不引用父对象的内容 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3786]。

判定次序：

1. 参数与设备指针非空。
2. 父对象建成、类型 3 且带 `ALLOW_STATE_OBJECT_ADDITIONS`；不成立时写一行原因返回 `E_INVALIDARG`。
3. 追加部分的类型必须是 3；集合与可执行状态对象都不能追加 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3793-3798]。
4. 追加部分按一次独立建立整理并核对（子对象、关联、导出、第 3 套），并与父对象比三项：追加部分自己也带 `ALLOW_STATE_OBJECT_ADDITIONS`（父子都要 opt-in）、着色器配置的两个上限、管线配置的递归深度与 `Flags`。追加部分自己没有配置时取父对象的那一份，有而取值不同即拒绝 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3786-3797]。推常量范围不做相等比较，取两侧的较大者：父对象的着色器按父对象那一份的双字数译过，子对象要装得下两者。全局根签名按位置对不上父对象的表时照上文全局根签名合并的规则返回 `E_NOTIMPL`。
5. 带标识的导出（光线生成、未命中、可调用与命中组）不得与父对象的导出重名；没有标识的导出允许重定义。重名时写一行原因返回 `E_INVALIDARG`。

- 只有 `pfnAddToStateObject` 拒绝导出重名一类，`pfnCalcPrivateAddToStateObjectSize` 仍然返回私有内存的字节数。原因：运行时的次序是先要大小、再调建立，而重名要等逐导出翻译之后才看得见，在求大小这一步为这一类返回 0 不现实。
- 子对象建成之后不持有父对象的任何后端句柄或指针：它建自己的管线库 `L`（链接父对象的库 `L_P`）与只链接 `L` 的最终管线 `F`，导出名与修饰名的指针指向父对象的 DDI 描述（运行时随子对象保住 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9659-9671]），标识从 `L` 的组句柄抄 32 字节。父对象先销毁时子对象仍可派发：PanVK 的光追管线把自己的阶段与组收进自己的表，阶段 NIR 按引用计数共享，库先销毁不影响用它链接出来的管线。代价：前端不必给状态对象里的库计数。
- 生效的导出是父对象公开的加上追加部分新加的：父对象那几项整份继承，组号按它在 `F` 里的位置重新算，见"标识与栈大小"。兄弟对象的导出不继承。
- 集合上 `ALLOW_STATE_OBJECT_ADDITIONS` 的配对规则由运行时把关，本驱动不校验、不写原因：集合上的这一位只约束哪些可执行状态对象能引用它。
- 集合带外部依赖且确实缺定义时返回 `E_INVALIDARG`（不是 `E_NOTIMPL`）：追加部分必须自洽，`AddToStateObject` 补不上这类定义。
- 建立失败时按相反次序收回：先交回 `F`，再交回 `L`，最后释放堆内存；不留半个对象。

### DispatchRays 的录制

`pfnSetPipelineState1` 只改列表的状态：状态对象存进当前管线状态，与计算、图形管线状态共用同一个槽位，后设者替换前者 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5004-5024]。

`pfnDispatchRays` 按下面的次序录制：

1. 核对录制态、结束开着的渲染通道、取设备与当前命令缓冲。
2. 当前管线状态须是建成的光追管线状态。
3. 核对参数：四块表的起点对齐 64 字节；三块带步长的表的记录步长是 32 的倍数且不超过 4096；三维之积不超过 2^30 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5026-5110]。
4. 任一维为 0 时不录，也不写原因：规范规定此时不发线程。
5. 按六个光追阶段之或把计算根签名与根参数上传到光追绑定点。没有设计算根签名时写一行原因、不录。
6. 命令缓冲里绑的不是这条光追管线时绑定一次；栈大小与这块命令缓冲里设过的不相同时设一次，取状态对象的当前值。
7. 录一次 `TraceRays`，四块表与三维线程数原样交给后端。光线生成区的步长不交：一块表里只有一条记录，后端录制时取它的大小。

- 参数不合格与没有设光追管线时写一行原因、不录、不进入出错态。后端缺失与失败按录制中的失败处理：进入出错态并经 `pfnSetCommandListErrorCb` 报一次。
- 谓词：`DispatchRays` 不在可被谓词的操作里，因此不开谓词区间。编程指南的 Predication 一节列 13 项可被谓词的操作，其中没有 `DispatchRays` [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\predication.md:46-60]。
- Bundle 上同样允许这两项，各录成一个命令包：前者存状态对象句柄，后者存整份派发描述。重放经与直接列表共用的两个入口，Bundle 与直接列表的表现因此相同。

### 间接派发：`ExecuteIndirect` 的 `DISPATCH_RAYS`

命令签名收 `D3D12DDI_INDIRECT_ARGUMENT_TYPE_DISPATCH_RAYS`（9）作动作参数：一条命令的动作参数是一份 `D3D12DDIARG_DISPATCH_RAYS_0054`（104 字节），只能排在签名最后一项，不能与顶点、索引缓冲项同用，根参数来自计算根签名 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4019-4036]。签名对象据此单独记一种种类（光追派发），执行时走光追管线的间接派发一路，与计算的间接派发分开。

- `D3D12_DISPATCH_RAYS_DESC` 与 `VkTraceRaysIndirectCommand2KHR` 逐字段同位：四块表的地址、大小与步长共十一个 8 字节字段，再是三个 32 位维度。因此参数缓冲里的那份描述可以原样当 Vulkan 的结构用，不做换算 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c]。
- 改根参数的签名把根参数项排在动作参数之前，一条命令的字节数因此大于 104（探针的一个两项根常量的签名步长 112）。这些项与计算签名同一套补丁表，见本节的执行次序。

执行次序：

1. 核对当前管线状态须是 `pfnSetPipelineState1` 设的光追管线状态，取状态对象、后端管线与栈大小（`d3d12_cmd_rays_pipeline`）。规范写明执行间接光追时列表上必须已设光追管线状态，否则行为未定义 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5137]。
2. 开谓词区间：`ExecuteIndirect` 在可被谓词的操作里，`DispatchRays` 不在，因此间接的这一路要包在谓词区间里。
3. 带计数缓冲时先改写：内部计算着色器 `indirect_rays_count` 按计数把前 min(计数, `MaxCommandCount`) 条命令整份复制（每条 104 字节、26 个 32 位字）进命令池的临时缓冲，其余条整份写 0，随后一条屏障把着色器写接到间接读。改写换掉了绑定的管线并作废了根参数状态。
4. 重做光追准备：上传计算根参数到光追绑定点、重绑光追管线、按状态对象当前值设栈大小（`d3d12_cmd_rays_prepare`）。
5. 逐条录：不改状态的签名逐条调后端 `cmd_trace_rays_indirect2`，参数是参数缓冲里的那条命令的动作参数地址；改根参数的签名交 `d3d12_cmd_istat_rays`，PanVK 一侧逐条先把本条命令的状态值补进刚打包的推常量块、再录一次 `vkCmdTraceRaysIndirect2KHR`。
6. 关谓词区间。

- 参数地址只要求 4 字节对齐：Vulkan 对这个地址的 `indirectDeviceAddress` 只要求 4 字节，PanVK 的换算着色器按 4 字节读三个维度、光追着色器按 64 位读四块表，两条路都以 4 字节对齐为前提，因此不必另拷一份 8 字节对齐的副本。代价：8 字节不对齐的参数由硬件按两次 4 字节访问完成。
- 三维为 0 的命令由 PanVK 的换算着色器写 0 个组，不派发；计数之外的条目同样如此。
- 改根参数的补丁表用计算的补丁表，阶段位换成六个光追阶段之或（`0x3f00`），补丁落在光追绑定点在用的那份推常量块上。补丁不落到 `vkCmdTraceRaysIndirect2KHR` 内部的换算组数着色器上：那只着色器也读推常量，补丁落到它的块上会改掉它的入参（启动地址、组数地址与表地址），因此 PanVK 把光追管线的着色器变体记进间接执行状态，打包处按它筛。
- 间接光追派发要逻辑设备启用 `rayTracingPipelineTraceRaysIndirect2` 特性与这两个扩展：内部逻辑设备只在物理设备报告时启用它们。没有启用时后端写原因拒绝，前端不录这一次执行。


### 已知限制

- 局部根签名与全局根签名寄存器重叠的核对不看 `ShaderVisibility`：可见性不同的两组参数同样被拒绝。这是保守拒绝，代价是这类状态对象无法创建。
- 命中组名的拆分按第一个 `::` 切。参考实现按第一个 `:` 切，两者对规范的名字形式结果相同，名字里带单个 `:` 的形式不同。
- 单测里内嵌的库字节是探针生成头的副本，两者由不同路径产生，改动其中一处时另一处可能不同步。
- 有局部静态采样器时要合并建第 3 套，全局根签名不止一个而采样器表按位置对不上的一类因此不再放行：只有全局采样器时这类组合允许（派发按当前计算根签名选那一套），要合并建一套时回 `E_NOTIMPL`。链接进来的已编译集合自带局部静态采样器时也把组合带进这一条——它自己的全局根签名与管线的对不上时同样回 `E_NOTIMPL`，因为一套表表达不了两种全局序号。
- 非延迟编译的集合同样建自己的一套第 3 套，但派发不使用它：光追派发用最终管线的那一套。

## 性能的取法

光追的性能按"先量后改"取：测量程序与判法先定下，几处可能的优化各做成一个旋钮，在开发板上同一个驱动包里逐个切换旋钮对照，按读数定缺省值。读数写在 [platform.md](platform.md) 的"开发板实测：光追的性能读数"，切片与判据写在 [testing.md](testing.md) 的"性能"。

### 测量

- 程序：`vkray -perf`，走 Vulkan 一侧，不经 D3D12 前端。场景由程序生成、可重复：网格 `M(G)` 是 xy 平面 `[-1, 1]²` 上 G×G 个方格、2G² 个三角形，z 方向有小幅起伏，`M64` 8,192 个三角形，`M256` 131,072 个；顶层 `T(K, M)` 是 K×K 个互不重叠的实例。
- 九个构建用例（四种构建标志的 `M256`、一次原地更新、两种顶层、16 份 `M64` 分 16 次调用与一次调用）与四个遍历用例（光追管线与光线查询各有主光线与散射光线两例，场景 `T(8, M256)`，1280×720 条光线）。每例 1 次预热、5 次采样，每次采样是一次提交、前后各写一个时间戳（24 MHz），取中位数与 `[最小值, 最大值]`，不用平均值：单次异常值会拉偏它。
- 遍历的正确性：每条光线记 `(状态, customIndex, primitiveId, t)`，`checksum_id` 是前三项的哈希之和。几何都不透明、只取最近命中、水密求交按规范的归属规则判定，结果与 BVH 的形状、遍历次序和光线排布无关，各变体必须与基线逐位相同。
- 夹频：GPU 缺省按负载选档，空闲时降到 198 MHz，读数随频率变化；测量前用 `kmtprobe clock 594` 夹在 594 MHz，测完 `kmtprobe clock 0` 恢复，全程内核日志不得有温控降档行，有时整片读数不作数。
- 判法：同一片里运行两遍。基线噪声 `δ` 取各用例两遍中位数之差的最大比例，门槛 `θ = max(5%, 2δ)`。"改进"要两遍都是"中位数不大于 (1 − θ) × 对照中位数，且最大值小于对照最小值"；"退步"是任一遍"中位数不小于 (1 + θ) × 对照中位数，且最小值大于对照最大值"；其余记持平。一个旋钮的候选值要对它针对的用例判改进、其余用例无一退步、正确性全部通过才采用；几个候选值都满足时取中位数最小的一个；结论矛盾（一组改进、另一组退步）时不采用。

### 旋钮与缺省值

| 变量 | 取值 | 缺省 | 作用 | 开发板实测与结论 |
|---|---|---|---|---|
| `RK_VK_RT_STACK` | `<光追管线>,<光线查询>`：前者 `private` 或 4～64，后者 `auto` 或 4～64 | `16,auto` | 光追管线的遍历栈放共享内存时的项数；光线查询的共享栈项数（"遍历与栈"） | 采用 `16,auto`：光追管线的两个遍历用例快 5.5%～7.3%，两遍都判改进，光线查询两例持平；8 项与 32 项各有一例只是持平；光线查询一侧取 8、16、32 项都持平 |
| `RK_D3D12_RT_BATCH` | `0`、`1` | `1` | 连续的构建合成一批（"批量合并"） | 采用：16 份构建一次调用比分 16 次调用快 11.2%，两遍都判改进 |
| `RK_VK_RT_SWIZZLE` | `0`、`1` | `0` | 光线生成按 4×4 小块排布（"光线到工作组的折算"） | 不采用：遍历四例持平，光追管线快 1.0%～2.7% |
| `RK_VK_RT_BOX16` | `0`、`1` | `0` | 编码产生 `box16` 结点（"BVH 格式与布局"） | 不采用：遍历四例慢 11.7%～21.6%，`build_m256_fast_build` 与 `build_tlas_64x64` 两例构建慢 7.1%～12.8% |
| `RK_VK_RT_BUILD` | `<顶层>,<底层>`，各取 `auto`、`lbvh`、`ploc` | `auto,auto` | 非更新构建、叶数大于 4 时的拓扑（"构建的几遍"） | 不采用：`lbvh,lbvh` 的构建快 23%～64%，但光追管线主光线慢约 21.5%、光线查询两例快 8.2%～10.5%，结论矛盾；`ploc,ploc` 让带 `PREFER_FAST_BUILD` 或 `ALLOW_UPDATE` 的构建慢 126%～128%、更新慢 34.8%～35.7% |

- 五个旋钮都是进程的环境变量，进程里读一次；未设与空串取缺省值，非法值取缺省值并写一行说明（[reference.md](reference.md) 的"开关"与"日志行"）。PanVK 的四个集中在 `panvk_rt_tuning.h` 解析，各处只读结果。
- `RK_VK_RT_STACK`、`RK_VK_RT_SWIZZLE`、`RK_VK_RT_BOX16` 改变编出的着色器，进编译环境与着色器缓存键：旋钮不同的两个进程不共用磁盘缓存，缺省值变了旧缓存也不再命中。`RK_VK_RT_BUILD` 只改构建着色器的派发；`RK_D3D12_RT_BATCH` 只在 D3D12 前端起作用。
- 两项各有第二种取值：`RK_VK_RT_STACK=private,auto` 把光追管线的遍历栈放私有内存；`RK_D3D12_RT_BATCH=0` 不做批量合并。

### 批量合并

`RK_D3D12_RT_BATCH` 为 1 时，`BuildRaytracingAccelerationStructure` 把整理好的一份构建（含内联构建后信息）追加进命令列表的待建批，不立即调后端：

- 先冲刷再追加：待建批里是另一种类型（底层与顶层不同批，两者之间有数据依赖时不能在同一次调用里建 [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:21690-21692]）；本份的目的、草稿或更新源与批里任一份的地址区间相交（一次调用里各份互不重叠 [参考: ext-src\vulkan-docs\chapters\commonvalidity\build_acceleration_structure_common.adoc:75-98]）；批里已有 64 份。地址区间按"从地址到所在堆末尾"算：前端拿不到每份结构的实际字节数，这样只会把不相交判成相交、多冲刷一次，不会漏判。
- 冲刷点：录制关口交出列表之前（任何别的写命令缓冲的命令，含屏障、`DispatchRays`、拷贝与查询）与 `Close`；`Reset` 丢弃待建批，构建入口自己取列表时不冲刷。
- 冲刷时后端对整批只调一次 `vkCmdBuildAccelerationStructuresKHR`，公共运行时的各遍在整批之后共用屏障；内联构建后信息在全部构建之后写。每次冲刷写一行日志，写出份数与触发冲刷的入口名或原因。

## 尚未实现的功能

| 功能 | 现状 | 去向 |
|---|---|---|
| `accelerationStructureCaptureReplay` | 报假 | 这是 Vulkan 一侧的捕获重放特性，D3D12 没有对应的 API。 |
| `accelerationStructureIndirectBuild` | 报假 | 同上；间接的加速结构操作属层级 2.0 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3214]，RADV 对这一项同样报假 |
| `accelerationStructureHostCommands` | 报假 | 同上；RADV 同样报假 |
| `VK_KHR_ray_tracing_position_fetch` | 不报；`GetIntersectionTriangleVertexPositionsKHR` 仍实现 | 对应 D3D12 的 `TriangleObjectPositions()`，属着色器模型 6.10 与层级 2.0 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3214]；去向不变，随规范与硬件重新评估 |
| `box16` 压缩结点省空间 | 已实现、缺省关（"性能的取法"）：开发板实测遍历慢 11.7%～21.6%，软件解码多出的整数运算抵过了读带宽的节省；结点仍占 128 字节的槽，压缩后大小不变 | 改用 64 字节的槽要先改可视化解码按步长扫内部结点的做法，读数没有显示收益，不做 |
| 真正的重排（按键在线程之间迁移状态） | 不做：重排提示为空操作，属性报 `VK_RAY_TRACING_INVOCATION_REORDER_MODE_NONE_EXT`，1095 回答假 | 软件遍历上不划算，规范允许空操作，层级 1.2 的其余内容不受影响（"命中对象"） |
| 微贴图的主机端命令与捕获重放 | 特性 `micromapHostCommands`、`micromapCaptureReplay` 报假 | 与加速结构一侧相同（"不透明度微图"的已知限制） |
| RRA 导出 | 几何信息已写进头部之后的几何表；叶序号不写 | RRA 导出不适用：解码按几何表与叶里的图元号定位，用不到叶序号；RRA 的抓取层只在 RADV 上，与 Mali 无关 |
| 硬件遍历与相交指令 | 不使用，Mali 没有 | 不适用 |

本驱动不建空的加速结构：着色器在入口判空，地址 0 不会被读。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 构建用公共运行时，本驱动只提供编码、头部、更新与钩子 | 叶结点、莫顿码、排序与内部结点已有共用的实现，RADV、Turnip 与 ANV 都这样做；本驱动只需给出本格式的编码 | 自己写全部构建着色器 | |
| BVH 格式照 RADV 的 GFX10 一支 | 四叉 `box32` 与三类叶结点的布局已经过软件遍历的验证，结点号与父链接的编码可以直接照搬 | 自定格式，或照 GFX12 的 `box16` | |
| 遍历用 RADV 的软件分支 | 求交、实例进出与栈的处理都有现成写法，水密求交按规范判定 | 自写 Möller 求交，共边时会重复命中 | |
| 加速结构对象按地址在栈上搭出 | 前端只有 GPU 地址，建真的 `VkAccelerationStructureKHR` 要按地址缓存视图并处理寿命 | 照 vkd3d-proton 建对象并缓存视图 | |
| 构建后信息直接读头部 | 四种信息都在头部，用 GPU 拷贝写即可，无需为每次构建后信息分配查询 | 照 vkd3d-proton 经查询池和 `vkCmdCopyQueryPoolResults` | |
| 加速结构 SRV 走辅助数组里的裸地址 | 第 0 套的可变类型表不加加速结构类型，PanVK 的 D3D12 描述符不改 | 在第 0 套加加速结构描述符类型 | |
| 回答层级 1.2，没有测试开关 | 层级 1.0、1.1 与 1.2 的内容都已实现，后端报光追管线时如实报告；层级为 0 时运行时拒绝加速结构缓冲，回答 0 会让已实现的功能用不上 | 回答 0 或 1.1；或用环境变量把层级截到下档当测试开关 | 三份依据见"能力与开关" |
| 不透明度微图与命中对象都做成 Vulkan 扩展，D3D12 经内部接口复用 | D3D12 的光追全部建在 PanVK 之上；Vulkan 一侧能用探针在开发板上直接验证，不受微软 0120 档未公开的影响 | 照 D3D12 的 DDI 各写一份；或等 0120 档再实现 | "不透明度微图"、"命中对象" |
| 微贴图数据区按"细分级 × 格式"分组、组内由计数器原子分配 | 预建大小只能由直方图算（D3D12 与 Vulkan 的预建都只给直方图），按组分配不用 GPU 前缀和 | 按项序紧凑排列（要一次前缀和派发，且预建大小与数据区大小不一致） | "不透明度微图" |
| 三角形叶结点的 OMM 下标由构建的编码一遍写进 `reserved[0]` | 下标缓冲是构建输入，构建之后应用可以释放它，遍历时不能再读；软件求交不读这三个字 | 遍历时读下标缓冲，或为每个三角形另存一份链接 | "不透明度微图" |
| 遍历的 OMM 分类常开，不按管线标志编出两份 | 未设标志而遇到 OMM 时规范定的行为未定义，按 OMM 处理是允许的；6.9 以前的光线查询启用 OMM 的标志没有 DDI 定义 | 按管线标志编两份遍历，或按 D3D12 的状态对象标志挑选 | "不透明度微图" |
| 命中对象降成功能局部变量，与载荷共用跨调用点存活的机制 | 循环调度路径在切分前把功能局部变量降到本层帧的暂存区，命中对象与载荷的处理相同；私有变量是整份着色器共享的一份，嵌套一层会写坏外层 | 用私有变量，或为命中对象另建一份存储 | "命中对象" |
| 重排为空操作，命中对象完整实现 | 规范允许 `MaybeReorderThread` 不做事，而 `HitObject` 的语义与是否重排无关；Mali 没有排序与线程迁移的硬件 | 在软件遍历上做真正的重排（交换全部存活状态并排序） | "命中对象" |
| 两个加速结构阶段落在计算子队列 | CSF 上构建与拷贝都是计算派发 | 硬件队列没有单独的加速结构引擎 | |
| 栈按共享内存优先、溢出按父链接回溯 | 共享内存的容量有限，回溯保证正确性，代价只是变慢 | 一律放私有内存，或栈满即失败 | |
| 光追管线另建对象，不用公共运行时的 `vk_rt_pipeline` | 公共运行时把每个阶段编成单独的 `vk_shader` 并写硬件着色器组记录，Mali 没有着色器之间的调用 | 沿用公共运行时的对象与写记录的做法 | |
| 单体与循环调度两条路径并存 | 单层管线内联成直线程序，不经过暂存区栈，代价最小 | 只做循环调度，简单管线也要经栈与调度循环 | |
| 循环调度用"循环加段号"代替间接跳转 | Mali 没有着色器之间的间接跳转，段号是驱动能控制的唯一续接方式 | 按递归深度展开，代码量随深度成指数增长 | |
| 光线生成用 16 线程工作组（深递归 4），组数折成二维网格 | 每维工作组数只有 65535，光线数不能直接视为组数 | 一个工作组执行一条光线，组数等于光线数，会超过每维上限 | 深递归取 4：一个工作组越过 2 s 作业超时 |
| 间接派发由内部计算着色器换算组数 | 三个维度只在 GPU 上，命令流没有乘法与除法 | 在 CPU 上换算，录制时读不到三个维度 | |
| 光追绑定点另存一份计算状态，派发时整份互换 | 计算派发路径读 `state.compute`，互换之后派发路径不必知道光追 | 改派发路径，按绑定点取状态 | |
| 缺省栈大小按规范公式，可调用项取 2 倍 | 规范给出公式；不带动态栈大小的管线只能用这个值 | lavapipe 对所有管线都按最坏情况取 31 倍 | |
| 循环调度路径的栈编在着色器声明的暂存区开头，容量在建管线时定下 | PanVK 的预处理只给声明的暂存区范围分配存储，声明之外的访问没有存储；做法照 lavapipe | 照 RADV 在派发时按应用的栈大小加大暂存区，本编译器做不到 | |
| 带动态栈大小的管线按 31 层可调用定栈容量，应用给的值只用于诊断 | 动态值在派发时才知道，栈容量要在编译时定下；lavapipe 同样忽略这个值 | 超过栈容量时拒绝派发，应用给得宽裕时也会丢掉派发 | |
| 载荷操作数取调用方载荷变量的地址 | 载荷是调用方的局部变量，被调者按基址读写同一块，做法照 lavapipe | 照 RADV 取"基址加 `driver_location`"，需先把载荷变量挪进专用存储 | |
| 光追管线不进管线缓存，也不出管线二进制 | 公共实现按 `struct vk_rt_pipeline` 取字段，与本对象布局不同；规范允许缓存缺少对应项 | 为光追管线另设缓存键与二进制 | |
| 任意命中或相交阶段里的 `trace_ray` 直接拒绝 | 遍历段不可挂起与恢复，两条路径都没有能降低它的地方 | 把遍历段也切分，留到后续阶段 | |
| 关联只读运行时交下的函数摘要 | 运行时已把默认关联与显式关联折算成每个导出的一份列表，驱动再解一遍是重复实现且容易与运行时不一致 | 照 vkd3d-proton 在驱动里解默认关联与显式关联 | |
| 每个导出各译一次、整条管线建一条后端管线 | D3D12 的着色器表按导出名寻址，翻译库一次译一段；建一条管线让 PanVK 的组句柄直接充当 D3D12 的标识 | 一个命中组译成一整段，或每个导出建一条管线 | |
| 集合建成管线库，光追管线链接它 | 规范把集合的用途定为一次交给驱动编译；链接进来的库的组句柄在最终管线里不变，标识因此可以沿用 | 把集合的子对象全部并入最终管线重新编译 | |
| 链接进来的集合的导出沿用集合里的标识，栈大小按最终管线的组号重查 | 同一导出在集合与引用它的管线里必须是同一个标识，否则着色器表里填的句柄随对象不同而不同；而 PanVK 对管线库回答的组栈大小恒为 0，照抄会得到 0 | 在最终管线里重新取一遍组句柄，或照抄集合里的栈大小 | |
| 静态采样器合并成状态对象自己的第 3 套 | 派发时第 3 套只有一套，而光追着色器同时读全局与各局部根签名的静态采样器 | 派发前按导出切换第 3 套（一条派发里有多个导出，切换不了） | |
| 只有全局静态采样器时不另建第 3 套 | 此时两处的绑定号与内容相同，第二份只多一次 GPU 内存分配 | 一律建一套（每次派发都要多一次分配与释放） | |
| 已编译集合自带局部静态采样器时按块起点决定链接还是并入重译 | 一套第 3 套只有一种序号：起点相同就能直接按库链接，起点挪动了只有重译能兼顾两者，同时不丢集合的库 | 一律回 `E_NOTIMPL`（这类集合用不了）；一律并入（每次多译一遍、集合的库白建） | |
| 管线自身没有阶段与组时按一并编译处理 | Vulkan 允许只带库建管线，而 D3D12 的集合链接正需要这种形态 | 要求非库管线自带阶段（集合链接无法创建） | |
| 缺省管线栈大小在建成时按规范公式计算 | 运行时与属性入口都在派发之前就要这个值；公式只依赖各阶段的栈大小与递归深度 | 派发时再计算（属性入口在派发之前被调用） | |
| 参数核对放在前端，后端只核非空与扩展 | 后端不知道 D3D12 的对齐与步长规则；前端一处核对，直接列表与 Bundle 重放共用 | 后端按 D3D12 规则核对（后端同时服务 Vulkan 应用） | |
| `DispatchRays` 不开谓词区间 | 编程指南列出的 13 项可被谓词的操作里没有它 | 与其他命令一样包在谓词区间里 | |
| 追加出来的子对象只持有自己的库与最终管线 | 运行时只替子对象保住父对象的 DDI 描述，不保住父对象的驱动句柄，父对象可以先销毁；子对象建成之后引用父对象的任何后端对象都会成为释放后使用 | 子对象持有父对象的库、由前端给库记引用计数 | [参考: ext-src/DirectX-Specs/d3d/Raytracing.md:9659-9671] |
| 带 `ALLOW_STATE_OBJECT_ADDITIONS` 的光追管线建成"库加自链接"两步 | 追加时子对象要链接父对象的库，按库取组句柄、按最终管线取组号各要一条稳定的管线；一次建一条则两件事落在同一个对象上 | 只建一条管线，追加时链接父对象的最终管线 | [参考: ext-src/vkd3d-proton/libs/vkd3d/raytracing_pipeline.c:2520-2531、2604-2624] |
| 组栈大小一律按最终管线的组号量 | PanVK 对管线库回答的组栈大小恒为 0，而追加之后整条管线的编译路径可能变 | 照抄集合或父对象里的栈大小 | |
| 两个跳过图元的标志换成 Vulkan 的建管线位，终值落在中立描述 | 前端与 PanVK 都不必再读 DDI 的标志枚举，同值由编译期断言核对 | 在后端按 DDI 的取值再判一次 | [参考: ext-src/vkd3d-proton/libs/vkd3d/raytracing_pipeline.c:2547-2552] |
| 头部用 4 字节的填充位放 `internal_node_end`，末尾加 `tools_decoded_size` | 头部的字段只追加、不改已有偏移；两项各占一处空位与末尾，`size` 与其余字段的偏移不变 | 找别的字段复用，或把新字段放到头部之外 | |
| 底层结构的头部之后放几何表，一律写 | 应用随时可能对任一结构要可视化，构建时没有标志可查；每份 16 字节、带 `primitive_base`，解码时不必逐线程求前缀和 | 照 RADV 只在打开 RRA 抓取时写，每项 12 字节 | [参考: mesa/src/amd/vulkan/bvh/bvh.h:51-55] |
| 可视化解码只从根结点与已用内部结点区间出发 | 未启用的三角形与 AABB 叶在 BVH 里是没写过的内存，未启用的实例根本不编码，按叶顺序扫会读到任意值；每个启用的叶恰好被一个内部结点引用 | 按叶顺序扫描解码（照 RADV 的 RRA 解码） | |
| 间接光追逐条录，支持计数缓冲 | 计数只在 GPU 上，逐条展开让补丁表能按条落进推常量；计数缓冲交给内部着色器一次改写 | 照 vkd3d-proton 只派第一条、不支持计数缓冲（它那里只写 `FIXME`） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:18792-18820] |
| 间接光追的参数地址只要求 4 字节对齐 | Vulkan 对这个地址只要求 4 字节，换算着色器按 4 字节读维度、光追着色器按 64 位读表，都不要求 8 字节 | 8 字节不对齐时先拷到对齐的临时缓冲（多一次改写与一份内存） | [参考: ext-src/vulkan-docs/chapters/commonvalidity/trace_rays_indirect_common.adoc:12-13] |
| 光追派发的线程栈按上游的每核实例数（每核最大线程数）分配，块仍由命令池共用 | 上游 PanVK 的 `emit_tls` 就是这个取法；多分一倍时每线程 8 KiB 的块是 608 MiB，32 位进程里第二块无法创建（开发板实测） | 把共用的块从命令池提到设备一级（峰值只剩一块）：不同队列、不同命令池的作业会并发使用这一块，参考里查不到并发的作业不写同一处的保证 | [参考: ext-src\mesa-main\src\panfrost\vulkan\csf\panvk_vX_cmd_buffer.c:54-57] |
| 四处优化各做成一个旋钮，在同一个驱动包里切换对照后再定缺省值 | 正确性判据与基线读数都不应变化，错误能定位到单处改动；同一包里切换不受两包之间别的改动影响 | 直接改缺省、按前后两包的读数比较 | |
| 测量时把 GPU 夹在 594 MHz | 缺省按负载每 50 ms 选一次档，空闲时降到 198 MHz，读数随频率变化，判不出改进；594 MHz 是缺省的上限档 | 不夹频，按缺省调频取读数 | |
| 按中位数与 `[最小值, 最大值]` 比较，改进还要求范围不重叠 | 单次异常值会拉偏平均值与标准差 | 按平均值与标准差比较 | |
| `box16` 仍占 128 字节的槽 | 可视化解码按 128 字节步长扫内部结点，64 字节的槽会使这种扫法失效；先量读带宽的收益 | 用 64 字节的槽，压缩后大小随之变小 | |
| 小块排布按"w 与 h 都不小于 4"整次派发选一种，越界的调用者直接返回 | 两种下标在同一次派发里混用时，一个像素可能被两个调用者各算一次 | 照 ACO 对越界的调用者退回不排布的下标 | |
| 终判对采用的旋钮按同片参照判改进，其余用例按基线判不退 | 旋钮未设时光追管线两个遍历用例比基线慢 0.96%～1.92%（持平之内，原因未查），拿基线判改进会把这部分算进旋钮的效果 | 全部按基线判改进 | |
