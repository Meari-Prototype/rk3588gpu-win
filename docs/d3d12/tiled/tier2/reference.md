# 层级 2 语义的参考

上级：[层级 2 语义](README.md)。做法与理由见 [design.md](design.md)。

## 对外函数

mesa 的路径相对 `src/panfrost/d3d12/`，PanVK 一侧相对 `src/panfrost/vulkan/`。

### 驻留表（`d3d12_tile_residency.h`）

| 函数 | 调用方 | 说明 |
|---|---|---|
| `d3d12_tile_residency_header_fill` | 建表、单测 | 按块号空间填表头。块号空间为空或标准级数超过 16 时返回假、不写输出（纯函数） |
| `d3d12_tile_residency_data_bytes` | 建表、单测 | 块字节的总数（不含表头）= 切片数 × 每切片字节数（纯函数） |
| `d3d12_tile_residency_byte_of_tile` | 单测 | 块号在块字节里的下标；打包块返回本切片打包字节的下标；越界返回 `UINT32_MAX`（纯函数） |
| `d3d12_tile_residency_compute` | 写表 | 按映射表算期望的块字节（纯函数） |
| `d3d12_tile_residency_create` | 建保留资源 | 建表：驱动内嵌堆（L0、写合并、只放缓冲，按 64 KiB 取整），CPU 写表头、块字节全 0。返回 `S_OK`；块号空间不合表头容量 `E_INVALIDARG`；内存不足 `E_OUTOFMEMORY`；建堆失败返回它的 HRESULT；表地址不按 64 KiB 对齐或不小于 2^40 返回 `E_FAIL`。失败时原因已写出 |
| `d3d12_tile_residency_destroy` | 销毁保留资源 | 拆表。调用方已等过最后一次写表的完成点 |
| `d3d12_tile_residency_address` | 视图 | 表的 GPU 地址；表为空时返回 0 |
| `d3d12_tile_residency_prepare` | 写表 | 算期望字节并与已交出的副本比较，有不同时返回真。调用方持设备的 `reserved_lock` |
| `d3d12_tile_residency_record` | 写表 | 把不同的一段（向 4 字节对齐扩展，每次至多 65536 字节）以 `cmd_update_buffer` 录进命令缓冲 |
| `d3d12_tile_residency_commit` | 写表 | 录进的拷贝已交出：期望字节成为已交出的副本 |
| `d3d12_tile_residency_has_null` | 零页清零 | 已交出的副本里有没有 0 字节 |
| `d3d12_tile_residency_bytes` | 单测 | 已交出的块字节 |
| `d3d12_tile_residency_texture_aux` | 纹理视图 | 组纹理视图的 8 字节；表地址为 0 时写 0、返回真；放不下时返回假、不写输出 |
| `d3d12_tile_residency_buffer_aux` | 缓冲视图 | 组缓冲视图的 8 字节；表地址为 0 时写 0、返回真；放不下时返回假、不写输出 |
| `d3d12_tile_residency_buffer_aux_address`、`_aux_tile`、`_aux_remainder`、`_aux_tile_at` | 单测、着色器降级的同一算式 | 拆缓冲视图的取值：表地址、起点块号、起点余数、视图内偏移处的块号 |

### 着色器降级（`d3d12_nir_lower_tiled.h`）

| 函数 | 说明 |
|---|---|
| `d3d12_nir_lower_tiled` | 改写 NIR。`ssbo_addr_format` 是这次 `spirv_to_nir` 的 SSBO 地址格式，辅助数组按它建描述符下标与加载。有改动时返回真。签名与 `panvk_d3d12.h`（子头 `panvk_d3d12_api_shader.h`）的 `panvk_d3d12_nir_lower_fn` 相同 |
| `d3d12_tiled_axis_footprint` | 一个坐标轴的足迹（CPU 版） |
| `d3d12_tiled_footprint_2d` | 二维足迹的块集合（CPU 版）：去重后按 (x, y) 升序，至多 9 项；任一轴无法确定时返回假 |
| `d3d12_tiled_clamp_bias` | 隐式 LOD 的采样在逐采样钳制之后的偏置（CPU 版）：改写后的 LOD = max(`lod` + `bias`, `min_lod`) |
| `d3d12_tiled_implicit_levels` | 隐式 LOD 的采样可能访问的级（CPU 版） |
| `d3d12_tiled_typed_buffer_tiles` | 类型化缓冲一次读可能落到的块（CPU 版，六种元素字节数各两项） |

### 降级回调的登记（`panvk_d3d12.h`，PanVK 一侧）

| 函数 | 说明 |
|---|---|
| `panvk_d3d12_shader_nir_lowering_register` | 为一台内部逻辑设备登记降级回调。登记之后这台设备的编译放行 `SparseResidency`（41）与 `MinLod`（42），并在 `vk_spirv_to_nir` 之后、`preprocess_nir` 之前调用回调。同一台设备再登记一次时换成新的回调。返回 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；分配登记项失败 `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `panvk_d3d12_shader_nir_lowering_unregister` | 撤销登记。拆逻辑设备之前调用；设备为空或没有登记时不动作 |

### 层级判定

| 函数 | 文件 | 说明 |
|---|---|---|
| `d3d12_tile_tier_verdict` | `d3d12_tile_rules.h` | 按输入判出层级与回答（纯函数） |
| `d3d12_tile_tier_switch_cap` | `d3d12_tile_rules.h` | 开关原文换成上限 |
| `d3d12_tile_tier_mip_tail_bounds` | `d3d12_tile_rules.h` | 后端报 `residencyAlignedMipSize` 时，按层级 1 的打包起点给规则表每一项的 mip 尾起点上界 |
| `d3d12_tile_sparse_report_for_arch` | `d3d12_tile_rules.h` | 按架构号取 PanVK 的稀疏特性表值；架构 10、12、13 之外返回假 |
| `d3d12_tile_tier_cond_name`、`d3d12_tile_tier_cond_text` | `d3d12_tile_rules.h` | 条件的短名与原因句 |
| `d3d12_caps_tiled_tier_inputs` | `d3d12_caps_options.c` | 适配器一侧的判定输入；没有适配器的快照时稀疏特性、mip 尾与功能等级按未知 |
| `d3d12_reserved_tiled_tier` | `d3d12_reserved.c` | 设备一侧的层级：适配器的回答与后端报告重判两者取小，在设备上第一次读时定下 |
| `d3d12_reserved_zero_pages_clear` | `d3d12_reserved.c` | 层级 2 时在本队列上清本批可能写到（带可写标志，或在本批各命令列表的 `reserved_writes` 里）、已绑过且有 NULL 块的保留资源的零页，同一份只清一次。调用方持本队列的提交锁 |
| `d3d12_cmd_list_track_reserved_write` | `d3d12_cmd_list_state.c` | 层级 2 时把拷贝、解析、块拷贝与查询解析的写目的（保留资源）记进命令列表的小集合，去重；复位清空。内存不足时列表进入出错态、报 `E_OUTOFMEMORY` |

## 驻留表的表头

全部字段 32 位小端，共 288 字节。偏移常量是 `D3D12_TILE_RESIDENCY_OFF_*`，结构是 `struct d3d12_tile_residency_header`，两者由 `_Static_assert` 核对一致。

| 偏移 | 字段 | 内容 |
|---|---|---|
| 0 | `version` | `D3D12_TILE_RESIDENCY_VERSION`（1） |
| 4 | `header_bytes` | 表头字节数，即第一个块字节的偏移（288） |
| 8 | `tile_width` | 块宽：纹理按纹素，缓冲为 65536（字节） |
| 12 | `tile_height` | 块高：纹理按纹素，缓冲为 1 |
| 16 | `standard_mips` | 标准级数；缓冲为 1 |
| 20 | `packed_mips` | 打包级数；没有打包级时为 0 |
| 24 | `array_size` | 切片数；缓冲为 1 |
| 28 | `slice_bytes` | 每切片的块字节数 = 每切片标准块数 +（有打包级时）1 |
| 32 | `mips[16]` | 每个标准级 16 字节，见下表；标准级之后的项为 0 |

每级一项（`struct d3d12_tile_residency_mip`，偏移相对该项的起点，常量 `D3D12_TILE_RESIDENCY_MIP_OFF_*`）：

| 偏移 | 字段 | 内容 |
|---|---|---|
| 0 | `start_tile_in_slice` | 本级在切片内的起始块号 |
| 4 | `width_in_tiles` | 宽方向块数 |
| 8 | `height_in_tiles` | 高方向块数 |
| 12 | `reserved` | 0 |

表头里每级一项的个数 `D3D12_TILE_RESIDENCY_MAX_MIPS` 是 16，与 `d3d12_tile_rules.h` 的 `D3D12_TILE_MAX_MIPS` 相同。

### 块字节

| 块 | 字节在表内的偏移 |
|---|---|
| 纹理标准级 m 上块 (x, y)、切片 s | `header_bytes + s × slice_bytes + mips[m].start_tile_in_slice + y × mips[m].width_in_tiles + x` |
| 纹理切片 s 的打包段（整体一个字节） | `header_bytes + s × slice_bytes + slice_bytes − 1` |
| 缓冲块 i | `header_bytes + i` |

取值：1 表示已映射到堆，0 表示 NULL；打包段在本切片的打包块全部映射时为 1。

表的大小：`header_bytes + array_size × slice_bytes`，经驱动内嵌堆按 64 KiB 取整。

## 辅助数组里的驻留表取值

### 位置（`d3d12_bind_layout.h`）

| 宏 | 取值（字节） | 视图 |
|---|---|---|
| `D3D12_DXIL_BINDING_AUX_TEXTURE_RESIDENCY` | 0 | 纹理视图（SRV、UAV） |
| `D3D12_DXIL_BINDING_AUX_RAW_RESIDENCY` | 8 | 原始与结构化缓冲视图 |
| `D3D12_DXIL_BINDING_AUX_TYPED_RESIDENCY` | 0 | 类型化缓冲视图 |

着色器降级以 8 字节为单位定位，取值是 `D3D12_DXIL_BINDING_AUX_LAYOUT_RESIDENCY_TEXTURE`、`_RAW`、`_TYPED`（上表的字节数 ÷ 8）。位置相对每个堆内下标的 32 字节起点。

### 纹理视图的编码

| 位 | 内容 | 宏 |
|---|---|---|
| 0～3 | 视图起始 mip（`MostDetailedMip` 或 `MipSlice`） | `D3D12_TILE_RESIDENCY_AUX_MIP_SHIFT`（0）、`_MIP_MASK`（`0xf`） |
| 4～15 | 视图起始切片（`FirstArraySlice`） | `D3D12_TILE_RESIDENCY_AUX_SLICE_SHIFT`（4）、`_SLICE_MASK`（`0xfff`） |
| 16～63 | 表地址的第 16～63 位（表地址按 64 KiB 对齐） | `D3D12_TILE_RESIDENCY_AUX_ADDRESS_MASK`（`~0xffff`） |

表地址 = 取值 & `D3D12_TILE_RESIDENCY_AUX_ADDRESS_MASK`；为 0 表示不是保留资源，这时整 8 字节为 0。对齐常量 `D3D12_TILE_RESIDENCY_TABLE_ALIGN` 是 65536。

### 缓冲视图的编码

| 位 | 内容 | 宏 |
|---|---|---|
| 0～15 | 视图起点对 65536 的余数 | `D3D12_TILE_RESIDENCY_BUFFER_AUX_REMAINDER_SHIFT`（0）、`_REMAINDER_MASK`（`0xffff`） |
| 16～39 | 视图起点所在的块号 | `D3D12_TILE_RESIDENCY_BUFFER_AUX_TILE_SHIFT`（16）、`_TILE_MASK`（`0xffffff`） |
| 40～63 | 表地址右移 16 位 | `D3D12_TILE_RESIDENCY_BUFFER_AUX_ADDRESS_SHIFT`（40）、`_ADDRESS_MASK`（`0xffffff`）、`_ADDRESS_DROP`（16） |

- 视图起点（字节）= `FirstElement` × 元素字节数（原始 4，结构化 `StructureByteStride`，类型化为格式的字节数）。
- 视图内字节偏移 `off` 处的块号 = 第 16～39 位 + (第 0～15 位 + `off`) ÷ 65536（`d3d12_tile_residency_buffer_aux_tile_at`）。
- 表地址 = 第 40～63 位 << 16；为 0 表示不是保留资源，这时整 8 字节为 0。
- 表地址的上界 `D3D12_TILE_RESIDENCY_ADDRESS_LIMIT` 是 2^40（不含）；块号的上界是 2^24。

## 着色器降级的常量

| 常量 | 取值 | 用途 |
|---|---|---|
| `D3D12_TILED_LOD_MARGIN` | 1/256 | 级的范围上下各放宽的量：`nir_texop_lod` 回答的级与采样实际用的级可能有定点舍入之差 |
| `D3D12_TILED_ANISO_MARGIN` | 1.0 | 各向异性足迹每个半轴的余量（纹素） |
| `D3D12_TILED_COORD_LIMIT` | 16777216.0 | 浮点坐标换成整数之前的钳制范围；超出时一定越出一个周期，结果为未映射 |
| `D3D12_TILED_AUX_DESC_TYPE` | 7 | 辅助数组 SSBO 的描述符类型（`VK_DESCRIPTOR_TYPE_STORAGE_BUFFER`），由 `d3d12_shader_panvk.c` 在编译期与 Vulkan 的枚举核对 |
| `d3d12_tiled_typed_element_bytes` | 1、2、4、8、12、16 | 类型化缓冲视图可能的元素字节数 |

`enum d3d12_tiled_filter`：`POINT`（一个纹素）、`LINEAR`（2×2，权重恰为 0 的纹素不计；跨度大于 0 时另加各向异性跨度、不去纹素）、`GATHER`（恒取 floor(x − 0.5) 与它的下一个纹素）。

## 层级判定的输入与条件

### 条件

`enum d3d12_tile_tier_cond`，次序即判定的次序：

| 条件 | 短名 | 层级 | 原因句 |
|---|---|---|---|
| `D3D12_TILE_TIER_NO_ENTRIES` | `entries` | 1 | `the tile entries are not all in the DDI tables (pfnGetMipPacking, pfnUpdateTileMappings, pfnCopyTileMappings, pfnCopyTiles)` |
| `D3D12_TILE_TIER_NO_FEATURES` | `sparse_features` | 1 | `the sparse feature report of the backend is not available` |
| `D3D12_TILE_TIER_NO_SPARSE_BINDING` | `sparseBinding` | 1 | `the backend does not report sparseBinding` |
| `D3D12_TILE_TIER_NO_SPARSE_BUFFER` | `sparseResidencyBuffer` | 1 | `the backend does not report sparseResidencyBuffer` |
| `D3D12_TILE_TIER_NO_SPARSE_IMAGE_2D` | `sparseResidencyImage2D` | 1 | `the backend does not report sparseResidencyImage2D` |
| `D3D12_TILE_TIER_NO_STANDARD_2D` | `residencyStandard2DBlockShape` | 1 | `the backend does not report residencyStandard2DBlockShape` |
| `D3D12_TILE_TIER_NO_TIER1` | `tier1` | 2 | `tier 1 is not met` |
| `D3D12_TILE_TIER_NO_BUFFER_FEEDBACK` | `buffer_feedback` | 2 | `status-returning loads from raw and structured buffers cannot be translated: they map to SSBOs (descriptor heap) or buffer device addresses (root descriptors), and dxil-spirv has no sparse feedback for either` |
| `D3D12_TILE_TIER_NO_RESIDENCY_TABLE` | `residency_table` | 2 | `the residency table and the zero page clear are not built in` |
| `D3D12_TILE_TIER_NO_SHADER_LOWERING` | `shader_lowering` | 2 | `the shader lowering of status-returning loads and per-sample LOD clamps is not built in (SparseResidency and MinLod are rejected at shader compile time)` |
| `D3D12_TILE_TIER_NO_FILTER_MINMAX` | `filterMinmaxSingleComponentFormats` | 2 | `the backend does not report filterMinmaxSingleComponentFormats (min/max reduction filtering)` |
| `D3D12_TILE_TIER_MIP_TAIL_EARLY` | `mip_tail` | 2 | `the backend mip tail starts before the tier 2 packed mip start` |
| `D3D12_TILE_TIER_MIP_TAIL_UNKNOWN` | `mip_tail_unknown` | 2 | `the backend mip tail start is not known, the tier 2 packed mip start cannot be checked` |
| `D3D12_TILE_TIER_LEVEL_BELOW_11_1` | `feature_level` | 2 | `the reported feature level is below 11_1 (tier 2 needs feature level 11_1; the runtime answers tier 1 for tier 2 on an 11_0 device)` |

### 结果（`struct d3d12_tile_tier_result`）

| 字段 | 内容 |
|---|---|
| `judged` | 判定的层级：0、1 或 2 |
| `reported` | 回答 = min(`judged`, 开关的上限) |
| `tier1_unmet` | 层级 1 第一条不满足的条件；满足时为 `D3D12_TILE_TIER_MET` |
| `tier2_unmet` | 层级 2 次序最前的不满足条件 |
| `tier2_mask` | 层级 2 全部不满足的条件，按 `1u << 条件` 记 |
| `mip_case` | 第一个不满足的规则表项下标；没有时为 −1 |
| `mip_tail_lod`、`mip_tail_bound`、`mip_rule_lod` | 该项的后端起点、起点是否只是上界、层级 2 的打包起点 |

### mip 尾规则表（`d3d12_tile_tier_mip_cases`）

| 名称 | 格式 | 宽×高 | 级数 | 块形状 | G610 上的上界（层级 1 打包起点） | 层级 2 打包起点 |
|---|---|---|---|---|---|---|
| A | `R8G8B8A8_UNORM` | 1024×1024 | 11 | 128×128 | 4 | 4 |
| B | `R8G8B8A8_UNORM` | 300×200 | 9 | 128×128 | 0 | 1 |
| C | `BC1_UNORM` | 2048×2048 | 12 | 512×256 | 3 | 3 |
| D | `R16G16B16A16_FLOAT` | 512×256 | 10 | 128×64 | 3 | 3 |
| E | `R8_UNORM` | 4096×4096 | 13 | 256×256 | 5 | 5 |
| 300x200 | `R8G8B8A8_UNORM` | 300×200 | 9 | 128×128 | 0 | 1 |
| 640x480 | `R8G8B8A8_UNORM` | 640×480 | 10 | 128×128 | 0 | 2 |
| 1000x1000 | `R8G8B8A8_UNORM` | 1000×1000 | 10 | 128×128 | 0 | 3 |

- "B"与"300x200"两项取值相同：前五项是块号空间的五张期望纹理，后三项是宽高不是块尺寸整数倍的三张纹理，两组各自完整列出。
- 上界按层级 1 的规则计算（A～E 五项与 `d3d12_caps_test` 的断言相同）。
- B、300x200、640x480、1000x1000 四项的上界早于层级 2 的打包起点，判为 `mip_tail`，原因行记第一项 B；A、C、D、E 的上界等于打包起点，判为 `mip_tail_unknown`。

## 开关

| 环境变量 | 取值 | 作用 |
|---|---|---|
| `RK_D3D12_TILED_TIER` | 未设、`3` | 不截断：回答等于判定 |
| | `0`、`1`、`2` | 回答 = min(判定, 取值) |
| | 其余 | 按 0 截断，写一行原因 |
| `RK_VK_SPARSE` | `0` | PanVK 不报稀疏三项；适配器一侧的表值随之为假，层级 1 停在 `sparseBinding` |

`RK_D3D12_TILED_TIER` 每次回答 1006 时读一次；设备一侧的层级在这台设备上第一次读时定下。

## 日志行

| 场合 | 原文 | 次数 |
|---|---|---|
| 1006 的回答 | `pfnGetCaps: Type=1006 TiledResourcesTier=<回答> (judged <判定>, RK_D3D12_TILED_TIER=<原文\|unset>): tier 1: <原因句>; tier 2: <原因句> (unmet: <短名，逗号分隔\|none>)[; mip tail case <名> (<宽>x<高> format <格式号> MipLevels=<级数>): backend tail starts at [or before ]level <起点>, tier 2 packs from level <打包起点>]` | 每组取值第一次 |
| 开关取值不认识 | `caps switch: RK_D3D12_TILED_TIER="<原文>": unknown value, use 0 (accepted: 0, 1, 2, 3)` | 第一次 |
| 判定达到 2 时不报层级 3 | `pfnGetCaps: Type=1006 TiledResourcesTier=<回答>: volume tiled resources need the standard 3D tile shapes; Mali v10 layouts split a 32 bpp 32x32x16 tile into 2 KiB pieces, below the 4 KiB GPU page (the judged tier is <判定>)` | 第一次 |
| 设备一侧与适配器的层级不同 | `pfnCreateDevice: device <设备>: the tiled resources tier from the backend sparse report is <设备判定>, the adapter answered TiledResourcesTier=<回答>; tier <取用> is used for reserved resources (backend: tier 1: <原因句>; tier 2: <原因句>)` | 每组取值第一次 |
| 纹理视图放不下驻留表取值 | `<入口>: descriptor heap <堆> index <下标> resource <资源>: the reserved texture <类别> cannot carry its residency table: table address 0x<地址> (low 16 bits must be 0), first mip <m> (at most 15), first array slice <s> (at most 4095), the descriptor is null` | 第一次 |
| 缓冲视图放不下驻留表取值 | `<入口>: descriptor heap <堆> index <下标> resource <资源>: the reserved buffer view cannot carry its residency table: table address 0x<地址> (low 16 bits must be 0, must be below 0x0000010000000000), view start <字节> bytes is in tile <块号> (must be below 16777216), the descriptor is null` | 第一次 |
| 零页清零的命令录不出 | `<入口>: reserved resource <资源>: the zero page is not cleared: zero page buffer is <NULL\|valid>, cmd_fill_buffer is <NULL\|valid>, return E_FAIL (0x80004005)`；`<入口>: reserved resource <资源>: recording the 64 KiB fill of zero page <堆> failed (HRESULT 0x<码>)` | 每种原因第一次 |
| 写目的记不下 | `<入口>: command list <列表>: cannot record reserved resource <资源> as a write destination: no host memory for <n> entries, HRESULT 0x8007000e` | 第一次 |
| 零页清零交出（第一次） | `<入口>: queue <队列>: <n> reserved resource(s): 64 KiB zero page filled with 0 after the batch, submitted at point <点>` | 第一次 |
| 零页清零失败 | `pfnExecuteCommandLists: queue <队列>: clearing the zero pages of reserved resources after the batch failed (HRESULT 0x<码>), <reporting\|reported> 0x<码> via pfnSetErrorCb` | 第一次 |
| 登记降级回调失败（D3D12 一侧） | `pfnCreateDevice: cannot register the tiled resources shader lowering on the internal PanVK device, device <设备>, VkResult <值>` | 每次 |
| 登记降级回调失败（PanVK 一侧） | `panvk_d3d12: shader lowering register rejected: device is <NULL\|valid>, fn is <NULL\|valid>; the call needs a device and a callback`；`panvk_d3d12: shader lowering register failed: device <设备>, allocation size <字节>` | 第一次 |

驻留表建立与写入的日志行见[保留资源的参考](../reserved/reference.md)的"日志行"。编译接入对未放行能力的拒绝行（`panvk_d3d12: shader compile rejected: … OpCapability <名> (<号>) …`）见[编译接入的参考](../../shaders/compile-hook/reference.md)。
