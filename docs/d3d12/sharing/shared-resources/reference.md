# 共享堆与资源的参考

本文件写两个打开入口、描述块与头部的字段表、拒绝原因原文与日志行。做法与次序见 [design.md](design.md)，外部规则见 [platform.md](platform.md)。

## 两个打开入口

两个入口都在 `src/panfrost/d3d12/d3d12_memory_area.c`，声明与定义写 `APIENTRY`，装表处不做强制转换。原型是 `D3D12DDIARG_OPENHEAP_0003` 的 `_0043` 版 [SDK: um/d3d12umddi.h:6865-6866]。

| 表项 | 入参 | 返回 | 行为 |
|---|---|---|---|
| `pfnCalcPrivateOpenedHeapAndResourceSizes` | 设备、`D3D12DDIARG_OPENHEAP_0003 *`、受保护会话 | `D3D12DDI_HEAP_AND_RESOURCE_SIZES` | 堆部分回堆对象的大小，资源部分回资源对象的大小；两项与建时同一口径，与描述无关。写一行入参（`NumAllocations`、两级私有数据长度、`hKMResource`、受保护会话） |
| `pfnOpenHeapAndResource` | 设备、`D3D12DDIARG_OPENHEAP_0003 *`、堆句柄、运行时堆资源句柄、受保护会话、资源句柄 | `HRESULT` | 先清两级私有内存；受保护会话非空或堆私有内存为空时回 `E_OUTOFMEMORY`；其余交给 `d3d12_shared_open`。成功时写一行打开行与一行详细行，资源为空时只建堆 |

- 运行时堆资源句柄 `hRTHeap` 在整个打开成功之后交给堆对象（`d3d12_heap_adopt_open`）；堆销毁时放掉内存对象，再按它调 `pfnDeallocateCb` 关本进程的这次打开。打开失败时不交。`hRTHeap` 为空时写一行 `pfnOpenHeapAndResource: hRTHeap is NULL, the open of hAllocation=0x<分配> is not closed when heap <堆> is destroyed`（同一原因只写一次），销毁时不关。
- 打开成功后，堆对象的 `opened` 为真、`allocation_owned` 为假；资源对象的 `opened` 与 `from_desc` 按来源填。

## 描述块字段

`struct pan_wddm_shared_desc` 在 `src/panfrost/lib/kmod/pan_wddm_shared_desc.h`，C 与 C++ 都能包含，每个字段的偏移由编译期断言定下。长度 152 字节，加头部 56 字节共 208 字节。版本 2；读者只收版本 2，其余版本按"is not 2"拒绝（同一驱动包里的写者与读者一起更新）。

| 偏移 | 字段 | 宽度 | 内容 |
|---|---|---|---|
| 0 | `magic` | 4 | `'D12S'`（0x44313253） |
| 4 | `version` | 2 | 2 |
| 6 | `size` | 2 | 152 |
| 8 | `flags` | 4 | 位 0 `HAS_RESOURCE`、位 1 `CROSS_API`、位 2 `HEAD_VALID`、位 3 `VK_EXPORT`（PanVK 导出 Vulkan 内存时写，不透明句柄导入按它认来源） |
| 12 | `compat_flags` | 4 | 恒 0，留给 D3D11On12 与 D3D9On12 |
| 16 | `heap_byte_size` | 8 | 堆描述的 `ByteSize` 原值 |
| 24 | `heap_alignment` | 8 | 堆描述的 `Alignment` 原值 |
| 32 | `heap_memory_pool` | 4 | 堆描述的 `MemoryPool` 原值 |
| 36 | `heap_cpu_page_property` | 4 | 堆描述的 `CPUPageProperty` 原值 |
| 40 | `heap_flags` | 4 | 堆描述的 `Flags` 原值，节点掩码不记 |
| 44 | `resource_type` | 4 | 资源描述的 `ResourceType` 原值 |
| 48 | `format` | 4 | `DXGI_FORMAT` 原值 |
| 52 | `width` | 4 | 纹理为像素；缓冲为 `buffer_byte_size` 截到 4294967295 的值 |
| 56 | `height` | 4 | 纹理高度 |
| 60 | `depth_or_array_size` | 4 | 二维数组为层数，三维为深度 |
| 64 | `mip_levels` | 4 | 解析成完整链之后的值 |
| 68 | `sample_count` | 4 | `SampleDesc.Count` 原值 |
| 72 | `sample_quality` | 4 | `SampleDesc.Quality` 原值 |
| 76 | `layout` | 4 | `D3D12DDI_TEXTURE_LAYOUT` 原值 |
| 80 | `resource_flags` | 4 | `D3D12DDI_RESOURCE_FLAG_*` 原值 |
| 84 | `plane_count` | 4 | 1，或两平面视频格式的 2 |
| 88 | `layout_class` | 4 | 线性 0、AFBC 1、u-interleaved 2、视频线性 3、D3D12 重建 4 |
| 96 | `modifier` | 8 | 64 位 DRM 修饰符 |
| 104 | `image_size` | 8 | 布局总长，字节 |
| 112 | `row_pitch` | 8 | mip 0、平面 0 的 WSI 行距，字节：线性为行距，16x16 交错为交错块行字节除以 16，AFBC 为超级块列数 × 超级块载荷字节 ÷ 超级块高（16x16 超级块即超级块列数 × 16 × 每像素字节数）；由 `pan_wddm_shared_wsi_row_pitch` 算 |
| 120 | `slice_pitch` | 8 | 层距，单层为 0 |
| 128 | `plane1_offset` | 8 | 两平面格式的色度起点，单平面为 0 |
| 136 | `reserved` | 8 | 恒 0，非 0 时核对拒绝 |
| 144 | `buffer_byte_size` | 8 | 缓冲的真实字节数（可以超过 4 GiB）；纹理与只建堆的描述块为 0 |

- `HAS_RESOURCE` 为 0 时只读堆字段，资源与布局字段不读。带资源时只收缓冲、一维、二维、三维四种 `ResourceType`。
- 缓冲的真实字节数在 `buffer_byte_size`：不为 0、不大于 `heap_byte_size`；`width` 必须等于它与 4294967295 中较小的一个；其余字段必须是 1×1、单 mip、单采样。纹理的 `buffer_byte_size` 必须为 0。
- `reserved` 必须为 0。
- 纹理的宽高上限 16384、层数上限 2048、mip 上限 15；`mip_levels` 不得超过完整链。
- 采样数只收 1、2、4、8；单采样时 `sample_quality` 为 0。
- 修饰符只收可共享布局表里的三种：线性、16x16 交错（`0x0810000000000001`）与 AFBC 0x51（`0x0800000000000051`）；`layout_class` 必须是表里这个修饰符那一行的类别，视频线性 3 只配线性修饰符与两个平面。
- 行距按表里修饰符那一行的对齐核（线性 64、16x16 交错 4、AFBC 0x51 16），层距按 64 字节对齐，行距上限 262144；图像大小不超过堆，也放得进分配。
- 布局类别 4（`PAN_WDDM_SHARED_LAYOUT_D3D12_REBUILD`，D3D12 之间按同一组建图参数重建的布局）不按上面三条核，收四种形状：深度模板纹理、一维纹理、三维纹理与多采样纹理。四种形状的修饰符都不是表里的三种（开发板实测深度纹理是 AFBC 16x16 SPARSE `0x0800000000000041`），行距、层距与色度起点都是 0。公共核对 `pan_wddm_shared_desc_check` 在布局一节最前按下面一条拒绝，排在"修饰符不在可共享布局表内"之前；只有 D3D12 用户态驱动调 `pan_wddm_shared_desc_check_d3d12` 按它自己的规则收下。
  - 公共核对的专门拒绝：字段 `layout_class`、原值 4、原因 `is the D3D12 rebuild layout, only the D3D12 driver opens it`。
  - D3D12 核对的规则（第一处不合格即返回）：二维纹理的 `layout` 是 `UNDEFINED`（`a 2D D3D12 rebuild layout has no row-major layout`；一维与三维可以带 `ROW_MAJOR`，打开方按它取仅线性掩码）；`flags` 不带 `CROSS_API`、`HEAD_VALID`、`VK_EXPORT`（`a D3D12 rebuild layout carries no cross-API, head or Vulkan export bit`）；`modifier` 是线性或 ARM 厂商号（第 56～63 位 `0x08`）下的任一种（`is not linear or an ARM modifier`）；`plane_count` 是 1 或 2（`is not 1 or 2`）；`row_pitch`、`slice_pitch`、`plane1_offset` 都是 0（`is not 0 for a D3D12 rebuild layout`）；`image_size` 不为 0 且不大于 `heap_byte_size`（`is zero`、`is larger than the heap`）。
  - 打开这一类描述块时，头部 56 字节必须全 0（`the head of a D3D12 rebuild description is not all zero`），路线是 `D3D12 rebuild`：按还原的资源描述与堆的 `CPUPageProperty` 算普通掩码建图像（一维、三维与多采样都按同一组参数建，子资源数一维与二维是 mip 级数 × 层数、三维只有 mip 级数），建成后要求修饰符、平面数与整幅大小与描述块逐值相等。一维与三维纹理只在这一类上打开，其余类别的描述块按 `only a D3D12 rebuild description block opens a 1D or 3D texture` 拒绝。类别不是 4 而资源标志带 `DEPTH_STENCIL` 的描述块按 `a depth-stencil description block is not the D3D12 rebuild layout` 拒绝。`resource_type` 与资源标志不再有专门规则：上文通用一条已限四种 `ResourceType`，四类形状都收。

## 头部字段

`struct pan_wddm_shared_head` 与 `RKG_SURF_PRIV` 逐字节相同，包含方用编译期断言核对。

| 偏移 | 字段 | 内容 |
|---|---|---|
| 0 | `magic`、`version` | `RKG_SURF_PRIV_MAGIC`、1 |
| 6 | `flags` | 0 |
| 8 | `width`、`height` | 资源描述的宽高 |
| 16 | `pitch` | 线性行距或 AFBC 0x51 的 WSI 行距（内核只收每像素 4 字节的格式，等于超级块列数 × 64） |
| 20 | `format` | `DXGI_FORMAT` 原值 |
| 24 | `bind_flags` | D3D10 DDI 的绑定位 |
| 28 | `misc_flags` | `SHARED`，交换链缓冲另加 `DISPLAYABLE_SURFACE` |
| 32 | `mip_levels`、`array_size` | 解析后的 mip 与层数 |
| 40 | `sample_count` | 1 |
| 44 | `reserved` | 0 |
| 48 | `modifier` | 线性、u-interleaved 或 AFBC 0x51 |

- 绑定换算：`SHADER_RESOURCE` 0x10 → 0x8，`RENDER_TARGET` 0x1 → 0x20，`UNORDERED_ACCESS` 0x80 → 0x100，`ALLOW_DEPTH_STENCIL` 0x2 → `DEPTH_STENCIL` 0x40；交换链缓冲另加 `PRESENT` 0x80。缓冲的四位（`VERTEX_BUFFER` 0x1、`INDEX_BUFFER` 0x2、`CONSTANT_BUFFER` 0x4、`STREAM_OUTPUT` 0x10）与 `DECODER`、`VIDEO_ENCODER` 本驱动不写：缓冲没有头部，DDI 的堆标志里也没有 `SHARED` 与 `ALLOW_DISPLAY`（见 `on12-interop/design.md` 的"不写的两项"）。
- 打开的一侧接受 D3D11 可能用到的整张表（上一条的四位加 `SHADER_RESOURCE`、`RENDER_TARGET`、`DEPTH_STENCIL`、`PRESENT`、`UNORDERED_ACCESS`、`DECODER`、`VIDEO_ENCODER`）；表外的位按 `the head has an unknown BindFlags bit` 拒，带 `DEPTH_STENCIL` 的另按 `a depth-stencil surface is not shareable with D3D11` 拒。
- 反向换算另加 `SIMULTANEOUS_ACCESS` 0x8；`PRESENT`、`DECODER`、`VIDEO_ENCODER` 与缓冲四位不进资源标志。

## 拒绝原因原文

### D3D12 打开入口

| 字段 | 原因短语 | 返回 |
|---|---|---|
| `pOpenHeap` | `the open arguments are NULL` | `E_OUTOFMEMORY` |
| `NumAllocations` | `an opened heap carries exactly one allocation` | `E_OUTOFMEMORY` |
| `pOpenAllocationInfo` | `the open allocation info array is NULL` | `E_OUTOFMEMORY` |
| `pOpenAllocationInfo[0].hAllocation` | `the first open allocation handle is NULL` | `E_OUTOFMEMORY` |
| `pPrivateDriverData` | `the resource private data is shorter than the 56-byte head` | `E_OUTOFMEMORY` |
| `RKG_STD_ALLOC_PRIV.GdiType`（跨适配器堆） | `the standard allocation is not a cross-adapter GDI surface; only cross-adapter heaps are opened without resource private data` | `E_OUTOFMEMORY` |
| `RKG_STD_ALLOC_PRIV.Format`（跨适配器堆） | `a cross-adapter surface with a format is not a heap; cross-adapter textures are not supported` | `E_OUTOFMEMORY` |
| `RKG_STD_ALLOC_PRIV.Height`（跨适配器堆） | `a cross-adapter heap is Width bytes by 1 row` | `E_OUTOFMEMORY` |
| `RKG_STD_ALLOC_PRIV.Width`（跨适配器堆） | `a cross-adapter heap is a non-zero multiple of 4 KiB with Pitch and RKG_ALLOC_PRIV2.Size equal to Width` | `E_OUTOFMEMORY` |
| `RKG_ALLOC_PRIV2.Flags`（跨适配器堆） | `a cross-adapter heap is CPU visible system memory and not a scanout surface` | `E_OUTOFMEMORY` |
| `pPrivateDriverData (allocation)` | `the allocation private data is shorter than 48 bytes`、`the allocation private data is not an RKG_ALLOC_PRIV2`、`RKG_ALLOC_PRIV2.Size is zero`、`RKG_ALLOC_PRIV2.Alignment is not 0 or a power of two above 4 KiB` | `E_OUTOFMEMORY` |
| `PrivateDriverDataSize` | `is longer than the head but shorter than a complete description block` | `E_OUTOFMEMORY` |
| `resource_type`（一维或三维纹理而布局类别不是 4） | `only a D3D12 rebuild description block opens a 1D or 3D texture` | `E_OUTOFMEMORY` |
| `resource_flags` | `has CROSS_ADAPTER: a cross-adapter texture is not supported (the driver does not report SupportsRowMajorTexture, and the runtime only offers cross-adapter textures to drivers that report it)` | `E_OUTOFMEMORY` |
| `pPrivateDriverData`（布局类别 4 的头部非全 0） | `the head of a D3D12 rebuild description is not all zero`；取值是第一个非 0 字节的偏移 | `E_OUTOFMEMORY` |
| `resource_flags`（布局类别不是 4 的深度模板描述块） | `a depth-stencil description block is not the D3D12 rebuild layout` | `E_OUTOFMEMORY` |
| `format` | `the format has no pipe format`；描述块的资源标志带 `DEPTH_STENCIL` 时按深度模板一侧的代表查（四个深度 DXGI 格式与四族的母格式都有） | `E_OUTOFMEMORY` |
| `PrivateDriverDataSize`（描述块不带资源） | `the open gave resource private memory but the description block carries no resource` | `E_OUTOFMEMORY` |
| 还原出的堆描述（`d3d12_heap_open`） | 堆描述校验的字段与原因，行尾 `the heap description restored from the description block is not usable, return E_OUTOFMEMORY (0x8007000e)`；分配句柄或大小为空时 `the borrowed allocation is not usable` | `E_OUTOFMEMORY` |

描述块的逐字段核对用同一组原因短语，例如 `is not the D3D12 shared description block ('D12S')`、`is not 2`、`is not the size of this description block`、`has unknown bits`、`is not 0`、`is zero`、`is larger than the allocation`、`is not 0, 65536 or 4194304`、`is not L0 or L1`、`is not NOT_AVAILABLE, WRITE_COMBINE or WRITE_BACK`、`is not BUFFER, TEXTURE1D, TEXTURE2D or TEXTURE3D`、`buffer size is 0`、`buffer size is larger than the heap`、`is not the buffer size clamped to 4294967295`、`a buffer is not 1x1 with one mip and one sample`、`is not 0 for a texture`、`is DXGI_FORMAT_UNKNOWN`、`texture width is 0 or above 16384`、`texture height is 0 or above 16384`、`depth or array size is 0 or above 2048`、`mip levels is 0 or above 15`、`is more than the full mip chain`、`is not 1, 2, 4 or 8`、`is not 0 for one sample`、`is not UNDEFINED or ROW_MAJOR`、`is not in the shareable layout table`、`is not 1 or 2`、`is 0 for a two-plane layout`、`is not 0 for a one-plane layout`、`is not linear, AFBC, u-interleaved or video`、`does not match the layout class in the shareable layout table`、`a video layout is not linear with two planes`、`is 0 or above 262144`、`is not a multiple of the row pitch alignment of its modifier`、`is zero`、`is larger than the heap`、`is not a multiple of 64`、`is not inside the image`。

只有头部的来源另有：

| 字段 | 原因短语 |
|---|---|
| `magic` | `the head is neither a description block nor an RKG_SURF_PRIV` |
| `flags` | `the head has a non-zero flags or reserved field` |
| `width` | `the head width or height is 0 or above 16384` |
| `mip_levels` | `the head mip levels or array size is out of range` |
| `sample_count` | `the head is not a single-sample surface` |
| `pitch` | `the head pitch is 0, above 262144 or not a multiple of 64` |
| `bind_flags` | `the head has an unknown BindFlags bit`、`a depth-stencil surface is not shareable with D3D11` |
| `modifier` | `the head is neither linear nor AFBC 0x51` |
| `format` | `the head format has no pipe format` |
| `surface` | `RkgSurfValidate` 的原因串 |
| `mip_levels`（AFBC 多 mip） | `an AFBC surface is single mip and single layer` |

### 纹理一侧

`d3d12_texture_open` 的拒绝另写一行，格式是 `pfnOpenHeapAndResource: opened texture rejected: hAllocation=0x<分配> hKMResource=0x<内核资源> route=<路线> modifier=0x<修饰符，16 位十六进制> mips=<级数> layers=<层数>: <字段>=<取值> (<原因>), return E_OUTOFMEMORY (0x8007000e)`。路线名是 `explicit linear`、`implicit linear`、`AFBC 0x51`、`AFBC explicit modifier`、`video linear`、`u-interleaved`、`D3D12 rebuild` 之一。返回码一律是 `E_OUTOFMEMORY`（依据见 [design.md](design.md) 的"打开方的核对"），失败的性质由字段与原因区分。后端失败的两条把后端交回的 HRESULT 按 32 位写：取值一段是它的无符号十进制，原因一段另写十六进制，例如 `image_create=2147500037 (the backend could not create the image on the borrowed allocation: HRESULT 0x80004005)`；查询失败是 `image_query=… (the backend could not answer the layout of the built image: HRESULT 0x…)`，HRESULT 为成功值而回答不合格时原因结尾加 `, the answer is not valid`。原因还包括 `the opened heap has not been built`、`the open plan does not carry a texture`、`only a D3D12 rebuild description block opens a 1D or 3D texture`、`this build has no image create, query, subresource or destroy backend`、`the recorded row pitch is smaller than one row of pixels`、`the built image takes %llu bytes, the allocation is %llu bytes`、`shared_layout_match=0 (the built image layout differs from the layout the shared layout function gives for the same attributes (first difference: …))`、视频线性路线的 `the built video image has modifier 0x… and %u planes, the shared private data records 0x… and %u planes` 与 `row_pitch=<行距> (the recorded video layout (row pitch …, chroma offset …, slice pitch …, image size …) does not hold a <宽>x<高> format <格式> texture)`（键是 `open texture video layout record`：记下的行距与色度起点放不下这张纹理，见下文"视频布局"），类别 4 路线的 `<字段>=<取值> (the built image has modifier 0x…, %u planes, %llu bytes; the shared description records modifier 0x…, %u planes, %llu bytes)`（键是 `open texture rebuild layout`，字段取三项中第一处不等的 `modifier`、`plane_count` 或 `image_size`，取值取建成的那个值），以及三个打开方共用的布局核对报的第一处差异：`<字段>=<记录值> (the shared private data records <记录值>, the layout this process builds has <本进程的值>: <原因>)`，字段是描述块的 `modifier`、`plane_count`、`row_pitch`、`slice_pitch`、`plane1_offset`、`image_size`、`layout_class` 或头部的 `Modifier`、`Pitch`、`Size`；共用布局函数算不出时字段是 `format`，原因 `the shared layout function cannot lay out the recorded attributes (see the pan_wddm_shared_layout line above)`。

视频布局：视频线性路线打开的纹理按创建方记下的行距与色度起点记下视频布局（`d3d12_video_res_layout_recorded`），解码、编码与视频处理经 `d3d12_video_res_layout_get` 取到的就是这一份，不按本进程的布局函数重算。对齐高度取色度起点前的整行数，单层时层距为 0、层大小与总大小取资源大小，种类是 `plain`。打开成功后写一行与建纹理入口相同的视频布局行（`video texture … row_pitch=… aligned_height=… plane1_offset=…`，同一形状只写第一次）。

### D3D 用户态驱动打开描述块

| 日志行 | 含义 |
|---|---|
| `OpenResource #n: bad args (NumAllocations=… hAlloc=0x… privSize=… need 56)` | 入参不满足现有的四条 |
| `OpenResource #n: D3D12 shared description rejected: <字段>=<取值> (<原因>) hAllocation=0x… hRTResource=…` | 描述块一路的拒绝；同一"字段\|原因"只写第一次 |
| `OpenResource: D3D12 shared description rejected: the 16 reason buckets are full, later reasons are counted only` | 原因分桶满了之后仅计数 |
| `OpenResource #n: opened D3D12 shared description WxH mips M layers A pitch P size S modifier 0x… hAllocation=0x… hRTResource=… cpu_invisible=…` | 描述块一路打开成功 |

描述块一路的原因包括 `created by D3D12 with a layout the D3D11 driver cannot reproduce`、`has no resource description`、`is not a 2D texture`、`is not one sample`、`is a two-plane video layout: the video route reads the head only`、`has a depth stencil, cross adapter or protected content flag`、`an AFBC texture bound for UAV writes into the shadow copy the opener does not read`、`is not a format the D3D11 driver translates`、`the screen does not support this format with these bind flags`、`the import rejected the shared layout`、`the opened allocation carries no allocation private data`。

## 日志行

| 触发 | 日志行关键内容 |
|---|---|
| 创建方算完计划 | `shared desc: heap %p resource %p modifier=0x%016llx head=valid\|zero cross_api=yes\|no (ByteSize=%llu, ResourceType=%u, %ux%u, mip %u)`，详细开关下写 |
| 布局与共用函数不同 | `shared desc: heap %p resource desc %p: the image layout differs from the layout the two frontends share (%s), modifier=0x…, the description block is written without the cross-API bit` |
| 描述块过不了打开核对 | `shared desc: heap %p resource desc %p: the description block fails the open check: %s=%llu (%s), the cross-API bit is cleared` |
| 计划算不出（后端缺席、查询失败或回答不可用、没有架构、布局函数拒绝、视频重建帧算不出） | 各条原因结尾都是 `the shared description carries no resource`：描述块只写堆一段（不置 `HAS_RESOURCE`），资源照建；如 `shared desc: this build has no image query backend, resource desc %p (…): the shared description carries no resource`、`the shared layout function rejects format %u, %llux%u, mip %u, modifier 0x…, the shared description carries no resource`、`the image query failed before the allocation was made (…)`、`the backend returned size=%llu, planes=%u, layout=0x%x …`、`plane 1 starts at %llu and the two planes take %llu bytes, more than the image size %llu the backend returned` |
| 类别 4 的形状格式没有资源格式 | `pfnCreateHeapAndResource: texture <类型> <宽>x<高>x<深>, mips <n>, samples <n>, format <n> (<名>): a texture is shared by rebuilding the same image parameters only when its format has a resource format; the texture uses the normal layout and the shared description carries no resource`；键是 `shared rebuild format`，描述块只写堆一段、资源照建 |
| 类别 4 的描述块过不了创建方自己的核对 | `shared desc: heap %p resource desc %p: the rebuild description fails its own check: <字段>=<取值> (<原因>), the shared description carries no resource`；键是字段名，同一字段只写第一次，字段为空时键是 `shared rebuild`，描述块退回只写堆一段、资源照建 |
| 建成后核对不符或核不了 | 各条原因结尾都是 `marked not openable and the resource stays created`：`pfnCreateHeapAndResource: image %p: the built image has AFBC header size=…`、`plane 0 starts at …`（两平面视频）、`has row pitch … (WSI …), the shared plan asks …`、`has slice pitch … , the shared plan asks … (modifier=0x…)`（行主序描述，计划与建图同一个函数交出的片距不符）、`occupies %llu bytes across %u planes (mips=%u, layers=%u), the shared plan asks %llu`、类别 4 的 `the built image has modifier 0x…, %u planes, %llu bytes; the shared plan records 0x…, %u planes, %llu bytes`（比修饰符、平面数与整幅大小三项，与打开方按同一组参数重建之后的比较同组）；核不了的两条是 `cannot be checked: the backend has no image subresource entry` 与 `querying the layout of image %p [plane %u] failed (HRESULT 0x…)` |
| 打开入口的入参 | `pfnCalcPrivateOpenedHeapAndResourceSizes: args: open heap desc %p; NumAllocations=%u; hKMResource=0x…; resource private data valid\|NULL size=%u; allocation private data size=%u; protected session valid\|NULL` |
| 打开成功 | `pfnOpenHeapAndResource: opened: hAllocation=0x… hKMResource=0x… source=description block\|head\|cross-adapter heap heap(ByteSize=… Flags=0x… MemoryPool=… CPUPageProperty=… GPU address=0x…) resource=buffer\|texture\|none(ResourceType=… Width=… Format=… Flags=0x…) InitialResourceState=…`；第一次写关键行 |
| 打开详细行 | `pfnOpenHeapAndResource: opened detail: heap %p memory %p buffer %p size=…; resource %p type=… Width=…; allocation private flags=0x%04x no CPU mapping=yes\|no` |
| 打开的堆被拒 | `pfnOpenHeapAndResource: opened heap rejected: hAllocation=0x… hKMResource=0x…: <字段>=<取值> (<原因>), NumAllocations=… PrivateDriverDataSize=…, allocation PrivateDriverDataSize=… magic=0x…, return E_OUTOFMEMORY (0x8007000e)`；`magic` 是第一项分配私有数据的首 4 字节（`0x414b4752` 即 `'AKGR'`），不够 4 字节时为 0 |
| 打开的纹理建成 | `pfnOpenHeapAndResource: opened texture: hAllocation=0x… hKMResource=0x… source=… texture=%p heap=%p route=… modifier=0x… WxH mip M array A format N row pitch=… size=… allocation=… GPU address=0x…` |
| 打开的纹理被拒 | `pfnOpenHeapAndResource: opened texture rejected: hAllocation=0x… hKMResource=0x… route=… modifier=0x… mips=… layers=…: <字段>=<取值> (<原因>), return E_OUTOFMEMORY (0x8007000e)`；同一原因只写第一次，原因见上文"纹理一侧" |
| 打开的纹理详细行 | `pfnOpenHeapAndResource: opened texture detail: texture %p image %p layout=… planes=%u, shared layout match=yes\|no, description offset=… size=…, the allocation is not released by this process` |
| 打开的堆详细行 | `pfnOpenHeapAndResource: heap %p opened: size=…, MemoryPool=…, CPUPageProperty=…, Flags=0x…, hAllocation=0x…, GPU address=0x…, the borrowed allocation is not released by this process` |
| 销毁打开的堆 | `pfnDestroyHeapAndResource: heap %p destroyed: size=…, hAllocation=0x…, GPU address=0x…, opened=yes, allocations=…` |
| 形状不能用显式修饰符 | `pfnCreateHeapAndResource: texture <类型> <宽>x<高>x<深>, mips <n>, samples <n>, format <n> (<名>): the shared plan does not use an explicit modifier (<后端给的原因>); the texture uses the normal layout and the shared description carries no resource`；同一原因只写第一次（类别 4 的四类形状不走这一路线，因此这里只剩二维单采样颜色纹理） |
| 显式修饰符路线失败后退回普通布局 | `pfnCreateHeapAndResource: texture <类型> <宽>x<高>x<深>, mips <n>, samples <n>, format <n> (<名>): the explicit-modifier query failed (HRESULT 0x<码>); the texture uses the normal layout and the shared description carries no resource`；同一 HRESULT 只写第一次 |

## 常量

| 名称 | 值 |
|---|---|
| `PAN_WDDM_SHARED_HEAD_BYTES` | 56 |
| `PAN_WDDM_SHARED_PRIV_BYTES` | 208 |
| `PAN_WDDM_SHARED_DESC_MAGIC` | 0x44313253（`'D12S'`） |
| `PAN_WDDM_SHARED_DESC_VERSION` | 2 |
| `PAN_WDDM_SHARED_DESC_F_HAS_RESOURCE` | 0x1 |
| `PAN_WDDM_SHARED_DESC_F_CROSS_API` | 0x2 |
| `PAN_WDDM_SHARED_DESC_F_HEAD_VALID` | 0x4 |
| `PAN_WDDM_SHARED_DESC_F_VK_EXPORT` | 0x8 |
| `PAN_WDDM_SHARED_MOD_U_INTERLEAVED` | 0x0810000000000001 |
| `PAN_WDDM_SHARED_MOD_AFBC_0X51` | 0x0800000000000051 |
| `PAN_WDDM_SHARED_MAX_TEXTURE_DIMENSION` | 16384 |
| `PAN_WDDM_SHARED_MAX_MIP_LEVELS` | 15 |
| `PAN_WDDM_SHARED_MAX_ARRAY_SIZE` | 2048 |
| `PAN_WDDM_SHARED_MAX_PITCH` | 262144 |
| `PAN_WDDM_SHARED_PITCH_ALIGN` | 64 |
