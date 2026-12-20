# 资源访问降低的设计

上级：[资源访问降低](README.md)。接口与日志行见 [reference.md](reference.md)。

D3D12 的计算着色器按描述符堆里的下标访问资源：每张资源表在堆里占一段，着色器按"表偏移 + 表内起点 + 寄存器偏移"得到下标，再从堆里取那一项。翻译库把 DXIL 的资源访问改写成这种下标访问，PanVK 一侧提供这套下标用的描述符集布局。本文件写四套布局的取值、辅助数组的字节位置与翻译库读它的位置、资源到绑定的映射表与拒绝的原因，以及表内范围到堆下标的映射。

## 为什么是四套布局

| 布局 | 放什么 | 为什么单独一套 |
|---|---|---|
| 第 0 套 | CBV、SRV、UAV 的堆 | 可变类型描述符允许同一个绑定的元素在 UBO、SSBO、两种 texel 缓冲与两种图像之间变化，但不能包含采样器 |
| 第 1 套 | 采样器堆 | 可变类型描述符的类型表不能包含 `SAMPLER` 与 `COMBINED_IMAGE_SAMPLER`，采样器只能放普通绑定 |
| 第 2 套 | 辅助数组，一个 SSBO | 辅助数组携带每个下标的偏移与 UAV 计数器地址，是普通缓冲。单独一套不占第 0 套的视图数，也不必与资源的类型一起变化 |
| 第 3 套 | 当前根签名的静态采样器集合 | 静态采样器不属于任何描述符堆：绑定号就是它在根签名里的序号，描述符放在根签名自己的 GPU 内存里。单独一套让每个根签名建拆自己的集合，不占第 1 套堆的下标 |

四套都由 `panvk_d3d12_internal_binding_layouts_create` 在内部逻辑设备上建出，交给编译入口；`panvk_d3d12_internal_binding_layouts_destroy` 收回。布局的个数与 D3D12 的 1082 报告一致：视图 1,000,000、采样器 4080，两处取 `d3d12_bind_layout.h` 的同一组宏；第 3 套的绑定个数与根签名的静态采样器上限一致（2032，`d3d12_root_signature.h` 的 `D3D12_RSIG_MAX_STATIC_SAMPLERS`，`d3d12_bind_layout.h` 写明同一来源）。

## 四套布局的取值

| 套 | 绑定 | 类型 | 个数 | 绑定标志 | 布局标志 |
|---|---|---|---|---|---|
| 0 | 0 号：CBV/SRV/UAV 堆 | `VK_DESCRIPTOR_TYPE_MUTABLE_EXT` | 1,000,000 | `UPDATE_AFTER_BIND`、`PARTIALLY_BOUND`、`VARIABLE_DESCRIPTOR_COUNT` | `UPDATE_AFTER_BIND_POOL` |
| 1 | 0 号：采样器堆 | `VK_DESCRIPTOR_TYPE_SAMPLER` | 4080 | 同上 | 同上 |
| 2 | 0 号：辅助数组 | `VK_DESCRIPTOR_TYPE_STORAGE_BUFFER` | 1 | 无 | 无 |
| 3 | 绑定 0～2031，绑定 i 是 1 个采样器 | `VK_DESCRIPTOR_TYPE_SAMPLER` | 2032 × 1 | 无 | 无 |

- 第 0 套的类型表：`UNIFORM_BUFFER`、`STORAGE_BUFFER`、`UNIFORM_TEXEL_BUFFER`、`STORAGE_TEXEL_BUFFER`、`SAMPLED_IMAGE`、`STORAGE_IMAGE`。这六种与 D3D12 的堆里能出现的资源一一对应。
- 四套的阶段标志都是 `VK_SHADER_STAGE_ALL`：PanVK 的描述符布局与描述符降低不读绑定的阶段标志，计算与图形两条编译路径共用这四套，同一个布局同时供给两个阶段，阶段标志不作过滤。
- 前两套的个数是布局允许的最大值（`VARIABLE_DESCRIPTOR_COUNT`），实际个数在建描述符集时给出。第 3 套不带 `VARIABLE_DESCRIPTOR_COUNT`：变长个数只落在最高号的绑定上，收绑定 2031 的个数会打乱按序号的绑定号映射；集合按根签名的静态采样器个数建（见"第 3 套的描述符位置"）。
- `UPDATE_AFTER_BIND` 要求布局带上 `UPDATE_AFTER_BIND_POOL` 标志。D3D12 的描述符堆在命令录制之间由程序自由改写，堆的描述符集因此要允许在绑定期更新。
- `PARTIALLY_BOUND` 允许堆里只填用到的下标。D3D12 的堆是整块提交给驱动的，没写的下标不能被访问，编译期按未定义处理即可。
- `UPDATE_AFTER_BIND` 与 `PARTIALLY_BOUND` 需要 Vulkan 1.2 的两项特性；可变类型描述符需要 `VK_EXT_mutable_descriptor_type`。PanVK 在 v9 起报告这两项与可变类型描述符（`panvk_vX_physical_device.c` 的可变类型那一项，`panvk_vX_descriptor_set_layout.c` 的 `is_supported_mutable_type`）。

## 第 3 套的描述符位置

第 3 套的静态采样器不用堆：根签名有 N 个静态采样器时，建集合一侧建一块 N × 32 字节的 GPU 内存、写入编码，按 N 个描述符建外部集合（模块文档见[根签名](../../binding/root-signature/README.md)）。绑定 i 的描述符落在这块内存的第 i × 32 字节：

- PanVK 给每个绑定分描述符下标，按绑定号次序累加（`panvk_vX_descriptor_set_layout.c` 建布局时的 `desc_idx`）；单个采样器绑定的 stride 是 1（`panvk_descriptor_set_layout.h` 的 `panvk_get_desc_stride`，只有 `COMBINED_IMAGE_SAMPLER` 超过 1）。
- 2032 个绑定各装 1 个采样器时，绑定 i 的描述符下标因此恰是 i（布局结构核对的单测在 `d3d12_shader_compile_test.c`：bindings[i].desc_idx == i 逐绑定核对）。
- 一个描述符在集合内存里占 32 字节（`PANVK_DESCRIPTOR_SIZE`），与堆的硬件描述符同宽（`d3d12_bind_layout.h` 的 `D3D12_BIND_HW_DESCRIPTOR_BYTES`），外部集合的描述符数组就是调用方给的这块内存（`panvk_d3d12_bind.c` 的地址对齐核对）。两者相加，绑定 i 的描述符在集合内存的第 i × 32 字节，与着色器按序号映射一致。

## 不用第 3 套的着色器照原样编

加第 3 套不改变不用它的着色器编出的二进制：PanVK 的描述符降低按着色器实际访问的集合记入 `used_set_mask`（`panvk_vX_nir_lower_descriptors.c`），资源表只给用到的集合生成表项。计算语料共 21 份，仅 `cs_static_sample` 读静态采样器，使用第 3 套。其中十二份不用第 3 套的计算语料在三套布局与四套布局下各编一次，二进制逐份同大小（见 [testing.md](testing.md) 的验证记录）。限制：其余 8 份不用第 3 套的计算语料未做这项对比。

## 建之前的支持核对

每一套在建之前经设备的 `GetDescriptorSetLayoutSupport` 核对：

- `pCreateInfo->pNext` 带绑定标志与（第 0 套）可变类型表。支持查询要读类型表，缺了它按空指针读。
- 支持的判据有两项：`VkDescriptorSetLayoutSupport::supported` 为真；带变长绑定的一套，`maxVariableDescriptorCount` 不小于请求的个数。
- 不支持时写一行原因（套号、类型、个数、支持的取值），返回 `VK_ERROR_INITIALIZATION_FAILED`，已建出的套按相反次序收回。

PanVK 的布局上限：每个描述符 32 字节；Valhall 可用 7 套描述符集，每套最多 2^24 个描述符（对外报 2^20）。1,000,000、4080 与 2032 都在上限之内。

## 辅助数组的字节位置

第 2 套 0 号绑定的 SSBO 里，每个堆内下标占 32 字节：

| 字节 | 内容 | 读它的选项与取值 |
|---|---|---|
| 0～7 | 原始与结构化缓冲视图：字节偏移与字节大小（两个 32 位；写入 `{0, 视图字节数}`）。纹理视图与类型化缓冲视图：驻留表取值（64 位） | 原始与结构化缓冲：`BINDLESS_OFFSET_BUFFER_LAYOUT` 的 `untyped_offset = 0`；驻留表取值只由着色器降级读 |
| 8～15 | 类型化缓冲视图：元素偏移与元素个数（两个 32 位）。原始与结构化缓冲视图：驻留表取值（64 位） | 类型化缓冲：同上的 `typed_offset = 1`；驻留表取值只由着色器降级读 |
| 16～23 | UAV 计数器的 64 位地址；加速结构 SRV 的 64 位地址（同一格：加速结构 SRV 没有计数器，两种视图不会落在同一下标） | `PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` 的 `element_offset = 2` |
| 24～31 | 保留 | — |

- 两个选项的取值都以 8 字节（`uint64_t`）为单位。`BINDLESS_OFFSET_BUFFER_LAYOUT` 的 `stride = 4`，即每下标 32 字节；`PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` 的 `element_stride = 4`，同样是每下标 32 字节。
- 32 字节与 PanVK 的一个描述符大小相同，第 0 套与第 2 套的同一张表因此用同一个下标。
- 两个选项在翻译时由 `d3d12_shader_dxil.c` 设进转换器，取值由 `d3d12_dxil_bindings.h` 的 `D3D12_DXIL_BINDING_AUX_*` 按字节位置换算（`D3D12_DXIL_BINDING_AUX_LAYOUT_*`）；第 2 套的布局只保证这个 SSBO 存在。三者之间的一致性由绑定单测核对。

### 驻留表取值

层级 2 的着色器降级按辅助数组里的驻留表取值找到保留资源的驻留表（[层级 2 语义](../../tiled/tier2/README.md)）。每个视图有 8 字节的取值，放在翻译库对这类视图不读的那 8 字节里，不占新的字节，也不改每下标 32 字节的步长：

| 视图 | 位置 | 翻译库不读这 8 字节的依据 | 编码 |
|---|---|---|---|
| 纹理视图（SRV、UAV） | 0～7 字节（`D3D12_DXIL_BINDING_AUX_TEXTURE_RESIDENCY`） | 纹理不建偏移数组：`dxil_converter.cpp` 的 `get_ssbo_offset_buffer_id` 对非缓冲种类直接返回 | `表地址 \| 起始 mip \| 起始切片 << 4`（表地址按 64 KiB 对齐，起始 mip 在第 0～3 位，起始切片在第 4～15 位） |
| 原始与结构化缓冲视图 | 8～15 字节（`D3D12_DXIL_BINDING_AUX_RAW_RESIDENCY`） | 按 `untyped_offset` 读 0～7 字节，不读类型化的一对（`dxil_resources.cpp` 的 `build_load_buffer_offset` 按存储类别与种类二选一） | `起点余数 \| 起点块号 << 16 \| 表地址 >> 16 << 40` |
| 类型化缓冲视图 | 0～7 字节（`D3D12_DXIL_BINDING_AUX_TYPED_RESIDENCY`） | 按 `typed_offset` 读 8～15 字节，不读原始的一对 | 同上 |

- 不是保留资源时整 8 字节为 0；着色器降级据此回答"全部映射"。
- 16～23 字节由带计数器的缓冲 UAV（计数器地址）与加速结构 SRV（加速结构地址）写，两种视图互斥，与三处都不重叠。
- 着色器降级以 8 字节为单位定位，取值是 `D3D12_DXIL_BINDING_AUX_LAYOUT_RESIDENCY_TEXTURE`、`_RAW`、`_TYPED`，与翻译库两个选项同一单位。三个位置由 `d3d12_buffer_view.c` 的 `_Static_assert` 核对：原始视图的取值在类型化的一对里，类型化视图的取值在原始的一对里，纹理视图的取值在辅助数组的前 8 字节里。
- 复制描述符时 CPU 记录的第 32～55 字节（辅助数组前 24 字节的副本）随记录一起复制，取值随之带到目的下标。
- 位段、上界与放不下时的处理见[层级 2 语义的参考](../../tiled/tier2/reference.md)的"辅助数组里的驻留表取值"。

## 翻译库在堆模式下怎样读辅助数组

三个选项决定翻译库读第 2 套的哪几字节：

| 选项 | 打开后翻译库做什么 | 读到的字节 |
|---|---|---|
| `BINDLESS_TYPED_BUFFER_OFFSETS` | 堆里的类型化缓冲除了 texel 缓冲描述符，另从偏移数组取元素偏移与个数 | 8～15 |
| `BINDLESS_OFFSET_BUFFER_LAYOUT` | 偏移数组的定位：`uvec2 下标 = 堆下标 × stride + 偏移字段`，原始与结构化缓冲用 `untyped_offset`、类型化缓冲用 `typed_offset` | 每下标 32 字节，类型化那一对在 8～15 |
| `PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` | 计数器绑定只当地址的存放处：`uvec2 下标 = 堆下标 × element_stride + element_offset`，读出的一对 32 位是一个 64 位 GPU 地址 | 16～23 |

- 偏移数组的元素是一对 32 位字（8 字节），两个选项的量都按这个单位数。依据：`BINDLESS_OFFSET_BUFFER_LAYOUT` 的三个字段直接乘加在堆下标上，取的是 `uvec2` 数组的一项 `[参考: ext-src\dxil-spirv\opcodes\dxil\dxil_resources.cpp:1397]`、`:1416`、`:1419`、`:1442`；`PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` 的注释写明以 `uint64_t` 地址为单位 `[参考: ext-src\dxil-spirv\dxil_converter.hpp:547]`，同样的乘加在 `[参考: ext-src\dxil-spirv\opcodes\dxil\dxil_resources.cpp:880]`、`:884`、`:893`。
- 类型化缓冲：打开 `BINDLESS_TYPED_BUFFER_OFFSETS` 后，堆里的类型化缓冲一律建一个偏移数组的变量 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1714]`、`:1719-1726`。读到的两个字是元素偏移与元素个数：texel 缓冲描述符本身没有元素个数，D3D12 的视图大小只能放在这里。
- 原始与结构化缓冲：偏移只在资源对齐不是 `SSBO_ALIGNMENT`（这里设 4）的倍数时读 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1694-1712]`。翻译库交给重映射回调的对齐：原始缓冲恒为 16，结构化缓冲是结构步长的最低位 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1307]`、`:1900`。因此只有步长不是 4 的倍数的结构化缓冲读偏移，例如元素为 `half` 的结构化缓冲（步长 2；DirectML 的半精度着色器即是）。读到的两个字是字节偏移与字节大小，翻译库按元素大小右移后用作下标偏移与越界上限 `[参考: ext-src\dxil-spirv\opcodes\dxil\dxil_resources.cpp:1453-1478]`、`[参考: ext-src\dxil-spirv\opcodes\dxil\dxil_buffer.cpp:568-610]`。缓冲视图把这一段写成 `{0, 视图字节数}`：硬件描述符里的地址已经是视图的起点，偏移为 0（`d3d12_buffer_view.c` 的 `d3d12_bview_write_buffer`）。
- 偏移数组本身是第 2 套 0 号的一个普通 SSBO，不是堆里的描述符。翻译库只用 `offset_binding` 的 `set` 与 `binding` 建这一个变量（块名 `SSBO_Offsets`，块内是 `uvec2` 的运行时数组，变量本身不是描述符数组）；下标取资源自己的堆下标（按 `buffer_binding` 计算），不读 `offset_binding` 的 `heap_root_offset` 与 `root_constant_index` `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1719-1730]`、`:525-526`、`[参考: ext-src\dxil-spirv\opcodes\dxil\dxil_resources.cpp:1631-1635]`。上一条的那一支另要求 `offset_binding.bindless.use_heap` 为假，否则报 `SSBO offset buffer must be a bindless buffer.` 并中止翻译 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1705-1709]`；类型化缓冲那一支（`BINDLESS_TYPED_BUFFER_OFFSETS`）不看 `offset_binding` 的 `use_heap` `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1714-1717]`。vkd3d-proton 同样只填 `offset_binding` 的 `set` 与 `binding` `[参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:375-379]`、`:385-389`、`:544-548`、`:561-565`、`:577-581`。
- UAV 计数器：计数器绑定必须是堆，即 `use_heap` 为真、堆内偏移与表偏移所在的根常量字都与 buffer 绑定相同；否则翻译库报错中止 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:2212-2237]`。打开 `PHYSICAL_STORAGE_BUFFER`（本驱动一直打开）且计数器绑定的 `descriptor_type` 既不是 SSBO 也不是 texel 缓冲时，翻译库把计数器当物理地址：先从辅助数组读出 64 位地址，再按该地址访问 4 字节计数器 `[参考: ext-src\dxil-spirv\opcodes\dxil\dxil_resources.cpp:1800-1812]`、`:905-988`。计数器绑定的类型因此留 `IDENTITY`：填 SSBO 会改用一份独立的计数器 SSBO 描述符，而不是读 16～23 字节处的地址。
- 结论：翻译库读计数器地址与偏移的位置与"辅助数组的字节位置"一节一致，取值不必改。

## 映射表

映射规则写成纯函数头 `src/panfrost/d3d12/d3d12_dxil_bindings.h` 的 `d3d12_dxil_bindings_map`：输入根签名与翻译库交给重映射回调的一项资源（阶段、种类、类别、空间、寄存器、范围大小、对齐、有无计数器），输出翻译库的绑定，或一条写出对象、字段与取值的原因。函数不分配内存、不写日志，调用方把原因写进日志。头文件包含 `d3d12_root_signature.h`（两个序号查询）与翻译库的 `dxil_spirv_c.h`（绑定结构）。

### 根参数到绑定

| 命中的根参数 | 类别 | 种类 | 翻译库的绑定 | 取值 |
|---|---|---|---|---|
| 根常量（`32BIT_CONSTANTS`） | CBV | `CONSTANT_BUFFER` | 推常量 | `push_constant = TRUE`，`offset_in_words` 是该根常量的第一个字 |
| 根描述符（CBV、SRV、UAV） | 与参数类型相同 | CBV 为 `CONSTANT_BUFFER`；SRV、UAV 为原始、结构化、类型化缓冲与（SRV）加速结构 | 缓冲设备地址 | `DXIL_SPV_VULKAN_DESCRIPTOR_TYPE_BUFFER_DEVICE_ADDRESS`，`root_constant_index` 是第几个根描述符 |
| 描述符表 | CBV | `CONSTANT_BUFFER` | 第 0 套 0 号绑定的堆 | `set = 0`、`binding = 0`、`bindless.use_heap = TRUE`、`root_constant_index` 是表偏移所在的根常量字、`heap_root_offset` 是下面的堆内偏移 |
| 描述符表 | SRV | 原始、结构化、类型化缓冲 | 第 0 套 0 号绑定的堆，另加第 2 套 0 号的偏移数组 | 同上；另填 `offset_binding` |
| 描述符表 | SRV | `RT_ACCELERATION_STRUCTURE` | 第 2 套 0 号的辅助数组本身 | `set = 2`、`binding = 0`、`descriptor_type` 为 `SSBO`、`bindless.use_heap = TRUE`，`root_constant_index` 与 `heap_root_offset` 照同一表内范围的算法；不填 `offset_binding` 与 `counter_binding`。描述符堆里的硬件描述符是空描述符，64 位地址在辅助数组 16～23 字节，翻译库按 `PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` 读出后换成加速结构 |
| 描述符表 | UAV | 原始、结构化、类型化缓冲 | 第 0 套 0 号绑定的堆，另加第 2 套 0 号的偏移数组；带计数器时再加计数器 | 同上；另填 `offset_binding`，带计数器时填 `counter_binding` |

- 三种绑定都只填翻译库的对应成员：CBV 用 `dxil_spv_cbv_vulkan_binding`，SRV 与 UAV 用各自结构里的 `buffer_binding`。
- 加速结构 SRV（种类 `RT_ACCELERATION_STRUCTURE`）：描述符堆里的硬件描述符是空描述符，64 位地址在辅助数组 16～23 字节（与 UAV 计数器地址同一格，加速结构 SRV 没有计数器），表内一项的 buffer 绑定因此直接指向第 2 套 0 号的辅助数组；翻译库把这一项建成 `RTASHeap` 存储缓冲（`uvec2` 的运行时数组），按 `PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` 从堆下标的 16～23 字节处读出地址再经 `OpConvertUToAccelerationStructureKHR` 换成加速结构 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:506-518]`、`[参考: ext-src\dxil-spirv\opcodes\dxil\dxil_resources.cpp:1330-1370]`；与 vkd3d-proton 写辅助缓冲里裸地址的做法相同 `[参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:6690-6720]`。根描述符一项是缓冲设备地址，翻译库对根描述符的加速结构同样支持 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1443-1470]`。地址 0 是空 SRV，由着色器入口判空。动态资源（着色器模型 6.6）的加速结构不支持，按种类拒绝。
- 偏移绑定（`offset_binding`）取 `set = 2`、`binding = 0`、`descriptor_type = SSBO`、`bindless.use_heap = FALSE`，`root_constant_index` 与 `heap_root_offset` 为 0：偏移数组是一个普通存储缓冲，翻译库按资源自己的堆下标取其中一项，见上一节。
- 计数器绑定（`counter_binding`）取 `set = 2`、`binding = 0`、`bindless.use_heap = TRUE`，`root_constant_index` 与 `heap_root_offset` 与同一项的 `buffer_binding` 相同：辅助数组与堆同下标，buffer 绑定在堆里时翻译库要求计数器绑定也在堆里。`descriptor_type` 留 `IDENTITY`，翻译库据此从辅助数组读出计数器的 64 位地址，见上一节。不带计数器的 UAV 与所有 CBV 的 `counter_binding` 为零。
- 匹配次序是根常量（只有 CBV）、根描述符、描述符表，各自按声明次序取第一个命中。根常量与根描述符要求空间与寄存器完全相等；根签名不允许同类型的根参数重叠，因此次序不改变结果。
- 两个序号都取自根签名的查询：根描述符用 `d3d12_root_signature_root_descriptor_index`，根常量与描述符表用 `d3d12_root_signature_root_constant_word`。后者返回的字序号已扣除根描述符段，正是翻译库要的 `root_constant_index` 与 `offset_in_words`（推常量三段见[根签名的设计](../../binding/root-signature/design.md)的"布局"）。
- 计算阶段不看根参数的 `ShaderVisibility`，全部参数按 `ALL` 参与匹配（D3D12 对计算管线忽略可见性）。图形各阶段只匹配可见性为 `ALL` 或与本阶段对应的根参数与静态采样器（顶点 1、外壳 2、域 3、几何 4、像素 5、放大 6、网格 7）；可见性不符导致没有根参数覆盖时，原因写出阶段与命中参数的下标、可见性。纹理与采样器也由本函数映射，规则见[图形资源访问降低](../../gfx-shaders/gfx-lowering/design.md)。

### 堆里的描述符类型

| 类别 | 种类 | `descriptor_type` |
|---|---|---|
| CBV | `CONSTANT_BUFFER` | `DXIL_SPV_VULKAN_DESCRIPTOR_TYPE_UBO` |
| SRV、UAV | `RAW_BUFFER`、`STRUCTURED_BUFFER` | `DXIL_SPV_VULKAN_DESCRIPTOR_TYPE_SSBO` |
| SRV、UAV | `TYPED_BUFFER`、`TBUFFER` | `DXIL_SPV_VULKAN_DESCRIPTOR_TYPE_TEXEL_BUFFER` |
| SRV | `RT_ACCELERATION_STRUCTURE` | `DXIL_SPV_VULKAN_DESCRIPTOR_TYPE_SSBO`（绑定是第 2 套的辅助数组，不是第 0 套的堆；见上表） |

### 表内范围的覆盖与堆内偏移

一张资源表（根签名的 `DESCRIPTOR_TABLE` 参数）在堆里有一个起点。表内每个范围再给一段寄存器区间：

```
堆内偏移 = 表内起点 + (寄存器号 − 范围的起始寄存器)
堆下标   = 表偏移 + 堆内偏移
```

- 覆盖的条件：范围类型与类别相同、空间相等、寄存器号不小于范围的起始寄存器。
- 有界范围（`NumDescriptors` 不是 `0xFFFFFFFF`）：寄存器偏移小于个数，且着色器里的数组放得下，即 `range_size` 不大于剩余的个数。无界数组（`range_size` 为 `UINT32_MAX`）只核对起点。
- 无界范围（`NumDescriptors` 为 `UINT32_MAX`）：只给起点，上界由 D3D12 的堆大小负责。
- 表内起点是范围相对表首的偏移，按范围声明次序累加；`OffsetInDescriptorsFromTableStart` 取 `0xFFFFFFFF`（紧随前一个范围）时同样累加。表偏移按表在根签名里的声明次序排在推常量的第三段，每张表 1 个双字。
- 翻译库侧的写法：`bindless.use_heap = TRUE`；`root_constant_index` 是表偏移所在的根常量字；`heap_root_offset` 是上式的堆内偏移。

堆里的 SRV 与 UAV 同时给出辅助数组的偏移与计数器（见"辅助数组的字节位置"与"翻译库在堆模式下怎样读辅助数组"）。偏移数组对每一项表内 SRV 与 UAV 都填：翻译库按需读，用不到时这一项的内容不被访问。根描述符只有一份缓冲地址，没有放计数器地址的地方，带计数器的根描述符写原因拒绝。

### 动态资源（着色器模型 6.6）

翻译库为 `ResourceDescriptorHeap[i]` 与 `SamplerDescriptorHeap[i]` 交来的项，`register_space`、`register_index` 与 `range_size` 都是 `UINT32_MAX`。映射函数在入口判断这三项（`d3d12_dxil_bindings_is_global_heap`），命中时不再匹配根参数，直接映射到堆本身：

| 类别 | 绑定 | 其余字段 |
|---|---|---|
| CBV、SRV、UAV（视图堆） | 第 0 套 0 号 | `bindless.use_heap = TRUE`、`heap_root_offset = 0`、`root_constant_index = UINT32_MAX` |
| 采样器 | 第 1 套 0 号 | 同上 |
| SRV、UAV 的辅助数组 | 第 2 套 0 号 | `descriptor_type` 为 `SSBO` |
| 带计数器 UAV 的计数器 | 第 2 套 0 号 | `descriptor_type` 留 `IDENTITY` |

- 堆内偏移为 0、`root_constant_index` 为 `UINT32_MAX`：堆里的下标由着色器自己计算得出，没有常量偏移可加；翻译库对这一项不加推常量 [参考: ext-src/dxil-spirv/opcodes/dxil/dxil_resources.cpp:839-857]。
- 描述符类型照"堆里的描述符类型"表；纹理留 `IDENTITY` 且不填辅助数组。
- 根签名缺对应标志时拒绝：视图类要求 `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED`（`0x400`），采样器要求 `SAMPLER_HEAP_DIRECTLY_INDEXED`（`0x800`）。原因写出类别、种类、三项 `0xffffffff` 取值、资源来自哪个堆、根签名的 `Flags` 与要求的标志名。
- 已有的映射不受影响：三项不是 `UINT32_MAX` 的项照原来的根常量、根描述符、描述符表匹配，结果不变。规则与理由见[绑定层级 3 与动态资源](../../sm6/binding-tier3/design.md)。

### 拒绝

函数拒绝以下情形，原因串写出对象（`resource` 或 `root signature`）、字段与取值，调用方把第一条写进日志：

| 情形 | 原因里的字段 |
|---|---|
| 没有根参数覆盖 | 类别、种类（编号与名字）、空间、寄存器、范围大小、对齐、有无计数器；有可见性不符但覆盖该寄存器的根参数时，另写阶段（编号与名字）与它的下标、可见性；采样器有可见性不符的静态采样器时，另写它的下标、可见性 |
| 寄存器越过有界范围的终点 | 类别、种类、空间、寄存器、范围的起始寄存器与个数、表内起点、根参数与范围的下标 |
| 着色器里的数组放不下有界范围 | 类别、种类、空间、寄存器、范围大小、余下的描述符个数（范围的起始寄存器加个数减寄存器）、根参数与范围的下标 |
| 纹理命中根描述符 | 类别、种类、空间、寄存器、根参数的下标与可见性 |
| 类别与种类不符（CBV 不是常量缓冲、SRV 与 UAV 不是缓冲；加速结构只有类别 SRV，命中 UAV 或 CBV 即此拒绝） | 类别、种类、空间、寄存器 |
| 带计数器的根描述符（UAV） | 类别、种类、空间、寄存器、是第几个根参数 |
| 根签名为空、资源为空 | 能写出的字段与取值 |

- 拒绝时输出清零：三类绑定、采样器绑定与位置都为零，不留上一次的绑定。
- 反馈纹理（`FEEDBACK_TEXTURE_2D` 与 `FEEDBACK_TEXTURE_2D_ARRAY`）与同寄存器的 UAV 纹理经过同一条路径：描述符表、第 0 套 0 号绑定的堆、`descriptor_type` 留 `IDENTITY`、不填辅助数组。根 UAV、根 SRV 与没有表覆盖的情形按普通纹理的同一原因拒绝，理由见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)的"着色器一侧的降低与前提"。
- 其余纹理、表内采样器与静态采样器由本函数映射，规则见[图形资源访问降低](../../gfx-shaders/gfx-lowering/design.md)。

## 局部根签名

光线追踪的状态对象另有一套局部根签名：它不落在推常量上，而落在着色器记录里。应用按根参数的声明次序把参数录进记录，驱动按同一次序把每一项交给翻译库，由翻译库生成从记录里读参数的 SPIR-V。

- 每个导出的资源先按全局根签名映射；全局没有覆盖时再按这个导出关联的局部根签名映射一次（`d3d12_shader_dxil_translate_export` 的两个入参）。两份都没有覆盖时翻译失败，原因里写两次映射的结果。
- 局部根签名的描述符表内的资源与全局表一样落到第 0、1、2 套的堆，翻译库从着色器记录里的 64 位句柄取描述符。着色器记录里一项描述符的大小按 2^6 = 64 字节交给翻译库（`SBT_DESCRIPTOR_SIZE_LOG2` 的视图与采样器两项都是 6），与描述符堆的 GPU 句柄编码里下标乘的 64 一致。
- 局部根签名的静态采样器落到第 3 套：绑定号是它在自己的根签名里的序号加上块起点（`d3d12_dxil_bindings_map_base` 的 `static_sampler_base`）。全局根签名的采样器从 0 号起，块起点传 0。光线追踪状态对象把全局与各局部根签名的采样器合并成一套，各局部块按子对象次序接在全局之后，起点由状态对象计算后传进来（见[光线追踪的设计](../../advanced/raytracing/design.md)的"局部根签名怎样落到着色器记录"）。

### 交给翻译库的调用序列

`d3d12_dxil_bindings_local_root_plan`（`d3d12_dxil_bindings.h`）把一份局部根签名换成一份调用计划，调用项按根参数的声明次序排列。五种调用与翻译库的五个入口一一对应：

| 调用项 | 翻译库入口 | 参数 |
|---|---|---|
| 根常量 | `dxil_spv_converter_add_local_root_constants` | 空间、寄存器、`Num32BitValues` |
| 描述符表的开始 | `dxil_spv_converter_begin_local_root_descriptor_table` | 无 |
| 表内范围 | `dxil_spv_converter_add_local_root_descriptor_table` | 类别、空间、寄存器、个数、表内起点 |
| 描述符表的结束 | `dxil_spv_converter_end_local_root_descriptor_table` | 无 |
| 根描述符 | `dxil_spv_converter_add_local_root_descriptor` | 类别、空间、寄存器 |

- 表内起点取根签名已经换算的 `table_offset`：`OffsetInDescriptorsFromTableStart` 取 `0xFFFFFFFF`（紧随前一个范围）时由根签名换成上一个范围之后的序号，无界范围之后的范围同样继承。
- 项数上限是每个根参数 1 项，每张描述符表再加 2 项与表内范围数（`d3d12_dxil_bindings_local_root_plan_capacity`）。计划失败时带原因串，调用方不得据它调用翻译库。
- 函数不分配内存、不写日志；数组由调用方给出。

### 拒绝

| 情形 | 结果 |
|---|---|
| 描述符表里没有范围 | 拒绝。翻译库对空的描述符表返回 `DXIL_SPV_ERROR_INVALID_ARGUMENT`，本驱动不补占位项 |
| 局部根签名与全局根签名占用同一个寄存器 | 拒绝。规范要求两者的寄存器不重叠 |
| 根常量、表内范围与根描述符的类别与种类不符 | 与全局映射同一批拒绝，见"拒绝"一节 |
| 计划放不下 | 拒绝，原因写需要的项数与上限 |

- 限制：重叠核对不看 `ShaderVisibility`，可见性不同的两组参数同样被拒绝（保守拒绝）。
- 上限：局部根签名按规范是着色器记录步长的上限 4096 字节减 32 字节的标识，即 4064 字节 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:965-968]。全局根签名的推常量上限 64 个双字由翻译入口核对（它读 `push_constant_dwords`）；局部根签名只有规范的那一条上限，翻译入口不另核。
- 三处拒绝都写一行原因，写出根参数下标、空间、寄存器与取值。

## 接线

映射规则由 `d3d12_shader_dxil.c` 的四个重映射回调调用。回调把翻译库交来的一项资源（种类、空间、寄存器、范围大小、对齐、有无计数器）与这次的根签名交给 `d3d12_dxil_bindings_map`：

- 命中时把绑定复制进翻译库的输出结构并返回真。SRV 填 `buffer_binding` 与 `offset_binding`；UAV 填 `buffer_binding` 与 `offset_binding`，带计数器时再填 `counter_binding`；CBV 填整份 `dxil_spv_cbv_vulkan_binding`（推常量、缓冲设备地址或堆里的 UBO）。
- 被拒绝时把原因留作这次翻译的第一条错误（因此调用方收到的 `reason` 里有类别、种类、空间与寄存器），写一行 `remap failed: <原因>` 日志并返回假，同一类别、种类、空间与寄存器只写第一次。翻译库收到假即中止。
- 回调从不留空：没有安装回调时，翻译库把寄存器空间当作描述符集、寄存器号当作绑定，带资源的着色器能编完但绑定与根签名不一致。

推常量按三段交给翻译库的两个设置入口：

| 设置 | 取值 | 翻译库的用处 |
|---|---|---|
| `dxil_spv_converter_set_root_descriptor_count` | 根描述符的个数 | 推常量块开头的 `u32x2` 成员数；回调给出的根描述符序号查这些成员 |
| `dxil_spv_converter_set_root_constant_word_count` | 推常量字数 − 2 × 根描述符个数，即根常量加表偏移的字数 | 推常量块里标量成员的个数 |

- 两个入口在根签名为空时不调用：翻译库不声明推常量块，空着色器照原样编出。
- 回调给出的 `root_constant_index` 与 `offset_in_words` 已扣除根描述符段；翻译库自己再加上根描述符的 2 个双字，两个数的基准不能重复扣。

计算管线状态把四套绑定布局与推常量的字节数交给编译：布局由设备建成之后的第五步建出、由后端表保存，`d3d12_pipeline.c` 把根签名的 `push_constant_dwords * 4` 交给后端 `shader_compile`，PanVK 编译时按一条覆盖整个推常量区的范围声明。

## 限制

- 本节只建四套布局并规定映射，不建描述符池，也不写描述符。堆的内存、视图的填写与硬件资源表的绑定在[描述符与根签名](../../binding/README.md)。着色器可见堆持有 GPU 内存与外部描述符集。缓冲视图写入描述符。上传把三套绑进计算命令缓冲。
- 纹理与采样器的降低、静态采样器集合归图形着色器（`D12-GSH`）；纹理与采样器的映射规则见[图形资源访问降低](../../gfx-shaders/gfx-lowering/design.md)。本节的第 1 套只建布局，堆里的采样器由那一阶段填。
- UAV 计数器只支持描述符表里的 UAV。根描述符的计数器写原因拒绝。计数器地址由缓冲视图写入辅助数组的 16～23 字节，加速结构 SRV 的地址写在同一格（加速结构 SRV 没有计数器；缓冲视图的 UAV 不与加速结构 SRV 重叠——一条描述符只有一种维度）。这块内存属于[描述符与根签名](../../binding/README.md)的着色器可见 CBV/SRV/UAV 堆。
- 支持核对只在建布局时做一次。设备建成之后，布局的取值不变。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 第 0 套用可变类型描述符 | 一个堆里混放 CBV、SRV、UAV，类型只在写描述符时确定 | 每类资源一套布局 | `[推断]` |
| 采样器单独一套 | 可变类型描述符的类型表不能包含 `SAMPLER` | 把采样器放进第 0 套的类型表 | `[推断]` |
| 辅助数组单独一套、一个 SSBO | 每个下标的偏移与计数器地址不能用可变类型描述符表达；独立一套不占视图数 | 每个下标一个描述符 | `[推断]` |
| 前两套带 `UPDATE_AFTER_BIND` 与 `PARTIALLY_BOUND` | 堆在命令录制之间被改写，且只填用到的下标 | 绑定期许不可变，整堆预填 | `[推断]` |
| 前两套的个数取 1,000,000 与 4080 | 与 1082 报的视图数、采样器数一致（同一组宏）；运行时在功能等级 11_0 及以上要求采样器堆上限不小于 4000；1,000,000 在 PanVK 每套 2^24 的上限内 | 取 `UINT32_MAX` 或 PanVK 的 2^24 | `[推断]` |
| 建之前用 `GetDescriptorSetLayoutSupport` 核对 | 不同 GPU 的可变类型与变长支持不同；拒绝要写套号、类型与个数 | 直接建，失败只看返回值 | `[推断]` |
| 两个选项以 8 字节为单位 | 选项结构按 `uint64_t` 计数；32 字节与 PanVK 的描述符大小对齐 | 以字节或 32 位字为单位 | `[参考: ext-src\dxil-spirv\dxil_converter.hpp:547]` |
| 计数器绑定留 `IDENTITY` | 类型不是 SSBO 也不是 texel 缓冲时，翻译库把 16～23 字节读成 64 位地址再访问计数器；填 SSBO 会改用一份独立的计数器描述符 | 计数器用独立的 SSBO 描述符 | `[参考: ext-src\dxil-spirv\opcodes\dxil\dxil_resources.cpp:1800]`、`[参考: ext-src\dxil-spirv\dxil_converter.cpp:2019]` |
| 偏移绑定不在堆里（`use_heap` 为假），只填套号、绑定号与类型 | 偏移数组是一个普通 SSBO，翻译库按资源的堆下标取元素；按不是 4 的倍数的对齐访问结构化缓冲时，翻译库要求偏移绑定不在堆里 | 与计数器绑定一样按堆填（`use_heap` 为真、堆内偏移同 buffer 绑定）：步长 2 字节的结构化缓冲翻译失败 | `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1705-1709]`、`[参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:375-379]` |
| 偏移数组对每一项表内 SRV 与 UAV 都填 | 填与不填都要分支，翻译库只在需要时读；多填不改变生成的码 | 只给类型化缓冲填 | `[推断]` |
| 带计数器的根描述符拒绝 | 根描述符只有一份缓冲地址，辅助数组与堆同下标，没有第二个槽放计数器 | 把计数器映射到同一份地址 | `[推断]` |
| 动态资源的堆项映射到堆本身，缺标志时拒绝 | 堆里的下标由着色器计算得出，没有常量偏移；规范把缺标志定为着色器与根签名的校验失败；先判三项 `UINT32_MAX` 可以保持已有映射的匹配次序与结果 | 按普通表项匹配，或照 vkd3d-proton 在标志缺席时仍加堆绑定 | `[参考: ext-src\DirectX-Specs\d3d\HLSL_SM_6_6_DynamicResources.md:130-138]`、`[参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:84-90]` |
| 计算阶段按 `ALL` 匹配根参数 | 计算只有一个阶段，D3D12 对计算管线要求 `ALL` | 按 `ShaderVisibility` 过滤，把计算着色器看不到的参数判成没有覆盖 | `[网页: https://learn.microsoft.com/windows/win32/api/d3d12/ne-d3d12-d3d12_shader_visibility]` |
| 根常量先于描述符表匹配 | 根签名不允许同类型的根参数重叠，两种命中的取值不同；先取更具体的推常量 | 先扫描述符表，用堆下标读一个没有写的堆位置 | `[推断]` |

## 术语

术语见 [README.md](README.md) 的术语表。
