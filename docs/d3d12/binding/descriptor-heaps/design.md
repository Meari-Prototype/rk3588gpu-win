# 描述符堆的记录与分配

本文件写描述符记录怎么排、两种句柄怎么换成下标、着色器可见堆的 GPU 内存怎么分，以及建堆参数的校验。纯函数在 `d3d12_descriptor_heap_rules.h` 与 `d3d12_bind_layout.h`：不分配内存，不做系统调用，不写日志。拒绝时把原因串与 `HRESULT` 交给调用方。

辅助数组每个下标内部的四段，与翻译库读取的位置，见[资源访问降低](../../shaders/resource-lowering/design.md)的“辅助数组的字节位置”。那里的宏与下面的套号都定义在 `d3d12_bind_layout.h`，仅定义一次。

## 记录

每条描述符在 CPU 侧是 64 字节。四类堆（CBV/SRV/UAV、采样器、RTV、DSV）用同一条记录，增量都是 64。

| 字节 | 内容 | 写入方 |
|---|---|---|
| 0～31 | 硬件描述符，32 字节；RTV、DSV 堆上是目标视图记录的前 32 字节（见下一节） | 写入描述符的模块 |
| 32～55 | 辅助数组那 32 字节里的前 24 字节；RTV、DSV 堆上保留为 0 | CBV/SRV/UAV 由缓冲视图填写。采样器写 0（见"采样器的记录"）；RTV、DSV 的 24 字节保留为 0（见下一节） |
| 56～63 | 所属描述符堆对象的地址，按 64 位存放 | 建堆时写入。本机是小端 |

32 + 24 + 8 = 64。硬件描述符的 32 字节与辅助数组一个下标的 32 字节相等，名字各写一处：`D3D12_BIND_HW_DESCRIPTOR_BYTES` 与 `D3D12_DXIL_BINDING_AUX_SLOT_BYTES`。

### RTV 与 DSV 的 56 字节

RTV 与 DSV 堆只在 CPU 侧使用：它们没有着色器可见的 GPU 内存，记录也不写 GPU 数组，因此第 0～31 字节不是硬件描述符。这两类记录的第 0～55 字节是 `struct d3d12_texture_target_record`（`src/panfrost/d3d12/d3d12_texture_view.h`），由 `pfnCreateRenderTargetView` 与 `pfnCreateDepthStencilView` 写。

载荷依次是视图句柄（8 字节）、DXGI 格式、`MipSlice`、层范围的起点、层数、二维的 `PlaneSlice` 与 DSV 的只读标志（各 4 字节），第 32～55 字节保留为 0；字节位置见[纹理视图的参考](../../textures/texture-views/reference.md)的"渲染目标视图与深度模板视图的入口"。

56～63 字节仍是所属堆的地址。写入与复制都经 `d3d12_descriptor_write`，与其它三类堆用同一条路径；`d3d12_descriptor_copy_simple` 复制这 56 字节时目标记录得到目的堆的地址。空记录是 56 字节全零；记录区之后的 16 字节视图参数在两类堆上保持空视图。

记录与载荷的写入理由见[纹理视图的设计](../../textures/texture-views/design.md)的"RTV、DSV 的记录载荷与入口"。

### 采样器的记录

采样器堆的记录与 CBV/SRV/UAV 堆同形：第 0～31 字节是一条 32 字节硬件描述（按架构编出的 Sampler），第 32～55 字节保留为 0，第 56～63 字节是所属堆的地址。由 `pfnCreateSampler`（`src/panfrost/d3d12/d3d12_sampler.c`）经 `d3d12_descriptor_write` 写，与其它三类堆用同一条路径；字段、编码与拒绝见[采样器的设计](../../textures/samplers/design.md)的"入口"与"记录"。

采样器堆的 24 字节保留区没有用途：采样器的辅助数据（过滤、寻址等）全在第 0～31 字节的硬件描述里。参数不合法时写 56 字节全零的空描述；目的是 RTV 或 DSV 堆的记录时不写。着色器可见的采样器堆把第 0～31 字节复制到 GPU 一侧的第 `index` 个 32 字节，第二段（保留 N × 32）不写、保持 0。记录区之后的 16 字节视图参数在采样器堆上不使用。

记录放在堆的私有内存里。记录区字节数是个数乘 64，对象头由调用方另加。着色器可见堆同样有这一份 CPU 侧记录；GPU 内存是另一块分配，不代替这份记录。

CPU 句柄就是这条记录的地址。`d3d12_descriptor_record_owner` 读出 56～63 字节里的堆地址。`d3d12_descriptor_cpu_index` 用记录区起点、句柄与个数计算下标，不读取堆对象。

限制：下标函数不识别这个地址上的对象是不是描述符堆。调用方取得地址后，自行核对该对象。

## 视图参数

每条描述符另有 16 字节的视图参数，放在全部记录之后。这一份参数只在 CPU 侧使用：CPU 句柄不在其中，增量、记录与句柄换算都不变。命令一侧只看 CPU 句柄就能取回视图的格式与元素窗口，不必读硬件描述符。

| 字节 | 类型 | 内容 |
|---|---|---|
| 0～3 | `uint32_t` | DXGI 格式。CBV、原始缓冲与结构化缓冲是 `DXGI_FORMAT_UNKNOWN`（0） |
| 4 | `uint8_t` | 视图类别 |
| 5 | `uint8_t` | 视图标志，目前只有 RAW（1） |
| 6～7 | `uint16_t` | 元素字节数。CBV 按 1 字节一个元素 |
| 8～11 | `uint32_t` | 首元素 |
| 12～15 | `uint32_t` | 元素个数 |

类别是 `enum d3d12_descriptor_view_kind`：`NONE`（0，没有写过或空视图）、`CBV`（1）、`SRV_RAW`（2）、`SRV_STRUCTURED`（3）、`SRV_TYPED`（4）、`UAV_RAW`（5）、`UAV_STRUCTURED`（6）、`UAV_TYPED`（7）、`SRV_TEXTURE`（8）、`UAV_TEXTURE`（9）。空视图是 `NONE`，六项全为 0；建堆时这一份参数全部写成 0，零即空视图。

纹理类别的六项按另一种读法：

| 字节 | 类型 | 内容 |
|---|---|---|
| 0～3 | `uint32_t` | 视图的 DXGI 格式 |
| 4 | `uint8_t` | `SRV_TEXTURE` 或 `UAV_TEXTURE` |
| 5 | `uint8_t` | 为 0 |
| 6～7 | `uint16_t` | mip 范围：低 8 位是起点，高 8 位是级数 |
| 8～11 | `uint32_t` | 层范围的起点（一维与二维的数组层、立方的面、三维的 z 片） |
| 12～15 | `uint32_t` | 层数 |

D3D12 的 mip 链最多 15 级，mip 的两位都放得下；层范围按 32 位存放。mip 与层的范围就是纹理视图缓存的键里的范围（[纹理视图](../../textures/texture-views/design.md)的"视图参数"）。

元素窗口是 `[首元素, 首元素 + 元素个数)`，换算成字节要乘元素字节数，按 64 位做，写法在 UAV 清除的规则头。这一条只对缓冲类别成立；纹理类别没有元素窗口，命令一侧读 mip 与层的范围。类型化视图的硬件基址按 64 字节对齐，视图参数里的首元素仍是描述给出的 `FirstElement`。

首元素超过 2^32−1，或元素字节数超过 65535 的视图不写视图参数：写成空视图并写原因，硬件描述符仍按原值写入。结构化缓冲的步长上限是 2048 [SDK: um/d3d12.h:1196]，首元素越过 32 位只有极大的分配才可能给出 [推断]。这两处界落在 16 字节之外，视图参数因此不为它们保留位数。

读写的三个函数在堆对象上。`d3d12_descriptor_view_write` 写第 index 条的 16 字节，参数为空时写成空视图。`d3d12_descriptor_view_read` 读第 index 条。`d3d12_descriptor_view_from_cpu_handle` 由 CPU 句柄找堆、下标与参数，任一步不成立时返回空。读的两个函数不写日志，调用方写原因。写入描述符的模块随后单独写这一份：空描述符同样把参数清 0，避免留下与描述符不符的参数。

## 两种句柄

增量对四类都是 64。类型不是 0～3 时，增量函数返回 0。

CPU 句柄换下标：设记录区起点为 `base`，句柄为 `handle`，个数为 N。

- `base` 为 0 时没有记录区，任何句柄都越界。
- `handle` 小于 `base` 时越界。
- `handle - base` 不是 64 的整数倍时越界。
- 下标 = (`handle` - `base`) / 64。下标不小于 N 时越界。

GPU 句柄不用上面这套算式。它按 `(堆序号 << 32) | (下标 × 64)` 编码：

| 位 | 内容 |
|---|---|
| 高 32 位 | 堆序号：建堆时向设备取，从 1 起；CPU 侧堆、RTV 堆与 DSV 堆没有序号，写 0 |
| 低 32 位 | 下标 × 64 |

- 序号从 1 起，0 留给没有 GPU 内存的堆，因此高 32 位非 0 即表示这是着色器可见堆的句柄。
- 下标乘 64 只落在低 32 位：着色器可见堆的个数上限是 1,000,000，乘 64 之后仍小于 2^32。
- 换回下标的判据三项：高 32 位等于本堆的序号、低 32 位是 64 的整数倍、换出的下标小于个数。三项任一不成立都视为不属于本堆，句柄因此自带归属判定。
- 句柄是标识，不是硬件描述符的 GPU 地址。硬件描述符彼此相距 32 字节而句柄按 64 递增，句柄区间与辅助数组才落在同一块分配里。内嵌堆的真实 GPU 地址另存一处，供描述符集与辅助数组的 SSBO 描述符使用。
- 着色器读局部根签名表里的句柄时，按低 32 位右移 6 位换成堆内下标。翻译库侧的交法是在光追导出翻译时把着色器记录里一项描述符的大小设为 2^6 = 64 字节（`SBT_DESCRIPTOR_SIZE_LOG2`），右移的位数由此与这里的乘数一致。
- 两种句柄的 `ptr` 宽度不同：GPU 句柄是 `UINT64`，在 32 位与 64 位构建里都是 64 位；CPU 句柄是 `SIZE_T`，在 32 位构建里只有 32 位 [SDK: um/d3d12umddi.h:1426-1434]。驱动交给运行时的 GPU 句柄都由规则头的 `d3d12_descriptor_gpu_handle` 按 DDI 类型给出，编码值直接写进 64 位的 `ptr`，不经 `SIZE_T`、`uintptr_t` 一类随指针宽度变化的类型。经这类类型转换时，32 位构建会截掉放序号的高 32 位：堆起点成为 0，运行时与应用按它算出的句柄都换不回本堆，上传按坏句柄把表偏移写成 0，着色器读到的是堆里第 0 条描述符（开发板实测：x86 进程里 12 条的着色器可见视图堆建堆行是 `gpu handle 0x100000000 (serial 1)`，上传行却是 `table handle 0x0 heap … gpu start 0x0 descriptors 12, offset written as 0`，四轮派发读回全为 0）。规则头对 GPU 句柄 `ptr` 的位数另有编译期断言：放不下序号所在的高 32 位时编译失败。

序号的发出与回收由设备记事：已发出的最大序号、已回收可复用的序号表，以及一把 `SRWLOCK`。分配时优先复用已回收的序号，没有时把最大序号加一；拆堆时归还序号。代价：序号表按需增长，增长失败时丢弃那个序号，分配改用更大的新序号。

序号用尽（32 位全部发出）时分配失败并写原因；此后新的着色器可见堆无法创建。

## 着色器可见堆的分配

带着色器可见标志的 CBV/SRV/UAV 堆和采样器堆才有 GPU 分配。CPU 侧堆、RTV、DSV 的分配字节数为 0。

CBV/SRV/UAV 堆分三段。N 是描述符个数。

| 段 | 起点 | 字节数 |
|---|---|---|
| 硬件描述符 | 0 | N × 32 |
| 辅助数组 | N × 32 | N × 32 |
| 辅助数组的 SSBO 描述符 | N × 64 | 32 |

分配字节数是 N × 64 + 32。第三段是辅助数组的 SSBO 描述符：地址是辅助数组的 GPU 地址，字节数是 N × 32。

采样器堆分两段。

| 段 | 起点 | 字节数 |
|---|---|---|
| 硬件描述符 | 0 | N × 32 |
| 保留 | N × 32 | N × 32 |

分配字节数是 N × 64。没有第三段，布局结构里尾段的字节数为 0。

两种分配都不小于 N × 64，第三个描述符放在末尾。各堆的分配彼此独立；GPU 句柄用堆序号区分归属，同一个序号不会同时发给两个堆。

四套描述符集的套号：第 0 套是 CBV/SRV/UAV 堆，第 1 套是采样器堆，第 2 套是辅助数组，第 3 套是静态采样器集合（不建堆，随根签名建拆）。第 2 套的编号就是 `D3D12_DXIL_BINDING_AUX_SET`，数值 2 仅写在那个宏上。

## 校验

`D3D12DDIARG_CREATE_DESCRIPTOR_HEAP_0001` 的字段是 `Type`、`NumDescriptors`、`Flags`、`NodeMask` [SDK: um/d3d12umddi.h:808-832]。校验次序固定，一处失败就不再看后面的字段。

| 次序 | 条件 | HRESULT | 原因串 |
|---|---|---|---|
| 1 | 描述指针为空 | `E_INVALIDARG` | `descriptor heap: desc=NULL` |
| 2 | `Type` 不是 0～3 | `E_INVALIDARG` | `descriptor heap: Type=<值> is not 0, 1, 2 or 3` |
| 3 | `Flags` 含 0x1、0x2 以外的位 | `E_INVALIDARG` | `descriptor heap: Flags=0x<值> has bits other than CPU_VISIBLE (0x1) and SHADER_VISIBLE (0x2)` |
| 4 | RTV 或 DSV 带着色器可见位 | `E_INVALIDARG` | `descriptor heap: Type=<名> (<值>), Flags=0x<值>; an RTV or DSV heap cannot be shader visible` |
| 5 | `NumDescriptors` 为 0 | `E_INVALIDARG` | `descriptor heap: NumDescriptors=0` |
| 6 | 着色器可见的 CBV/SRV/UAV 堆，个数大于 1000000 | `E_INVALIDARG` | `descriptor heap: Type=CBV_SRV_UAV, NumDescriptors=<值> exceeds 1000000` |
| 7 | 着色器可见的采样器堆，个数大于 4080 | `E_INVALIDARG` | `descriptor heap: Type=SAMPLER, NumDescriptors=<值> exceeds 4080` |
| 8 | `NodeMask` 不是 0 或 1 | `E_INVALIDARG` | `descriptor heap: NodeMask=<值> is not 0 or 1` |
| 9 | 对象头 + 个数 × 64 + 个数 × 16 放不进 `SIZE_T` | `E_OUTOFMEMORY` | `descriptor heap: header_bytes=<值> plus record_bytes=<值> does not fit in SIZE_T` |

- `Type` 的 0～3 是 CBV/SRV/UAV、采样器、RTV、DSV。4 是 `NUM_TYPES`，不表示一种堆 [SDK: um/d3d12umddi.h:808-815]。
- `Flags` 的 0 是 `NONE`，两位都没置，按 CPU 侧堆收下。0x1 是 CPU 可见，0x2 是着色器可见，0x3 是两位都置、按着色器可见处理 [SDK: um/d3d12umddi.h:818-823]。
- 1000000 与 4080 是能力 1082 的现值，也是内部绑定布局前两套的个数（`d3d12_bind_layout.h` 的同一组宏）。1000000 是着色器可见视图堆的层级 1 上限 [SDK: um/d3d12.h:1065]；4080 是 `D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE`（2048）[SDK: um/d3d12.h:1069] 加根签名的静态采样器个数上限（2032，`d3d12_root_signature.h` 的 `D3D12_RSIG_MAX_STATIC_SAMPLERS`），运行时在功能等级 11_0 及以上要求 1082 的采样器堆上限不小于 4000（见[能力回答的平台事实](../../loading/caps/platform.md)的"1082 回答的核对"）。CPU 侧堆不受这两个数限制。
- 私有内存 = 调用方传入的对象头字节数 + 个数 × 64 + 个数 × 16。个数是 32 位无符号数时，两项乘积都放得进 64 位；放不进 `SIZE_T` 的是再加上对象头之后。视图参数区按对象头的一部分交给纯函数，因此原因串里的 `header_bytes` 是对象头加个数 × 16。
- 参数不合法或私有内存放不进 `SIZE_T` 时，私有内存字节数返回 0。成功时结果至少为 80，不会与失败相混。
- 成功时不改调用方传入的错误结构。错误结构为空时仍返回同一个 `HRESULT`。

GPU 分配的字节数另外计算。类型、标志或个数不合法时返回与上表相同的 `E_INVALIDARG`，并且不改调用方已经准备的布局结构。个数按 64 位相乘放不下时返回 `E_OUTOFMEMORY`，原因串写出个数。

## 64 位溢出

乘法：`count * stride` 在 `stride` 非 0 且 `count` 大于 `UINT64_MAX / stride` 时放不下。加法：`b` 大于 `UINT64_MAX - a` 时放不下。

私有内存再比一次 `SIZE_MAX`。在 64 位的 `SIZE_T` 上，`SIZE_MAX` 等于 `UINT64_MAX`，因此“和超出 64 位”与“和超出 `SIZE_T`”是同一条件。函数仍先相加、再与 `SIZE_MAX` 比较，避免把两件事写成一个假设。

着色器可见视图堆的分配是个数 × 64 再加 32。个数 × 64 已经放得进 64 位时，再加 32 也放得下：64 的倍数离 `UINT64_MAX` 至少还有 63。采样器堆的分配就是个数 × 64，没有这 32 字节。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 所属堆的地址放在记录的 56～63 字节 | CPU 句柄只能是一个数。堆与下标都要从它得出。地址放在记录里，查找不需要设备级的表与锁 | 设备级按地址区间做有序表，每次查找取共享锁 | [推断] |
| 不用按对齐把堆与下标编进句柄 | 私有内存由运行时分配，驱动不能要求堆对象按 2 的幂对齐 | 按对齐编码堆指针与下标 | [参考: ext-src\vkd3d-proton\libs\vkd3d\vkd3d_private.h:1834-1852] |
| 着色器可见堆另有一份 CPU 侧记录 | 读取与拷贝经过这份记录，不去读写合并的 GPU 内存 | 从 GPU 映射读回描述符 | [参考: ext-src\vkd3d-proton\libs\vkd3d\vkd3d_private.h:1796-1797] |
| GPU 句柄按 64 递增，不是硬件描述符的地址 | 硬件描述符相距 32 字节。句柄区间用 64，分配不小于 N × 64，区间才落在本堆的分配里 | 句柄直接等于第 index 个硬件描述符的 GPU 地址 | [推断] |
| 着色器可见才套用 1000000 与 4080 | 这两个数是着色器可见堆的上限。CPU 侧堆按私有内存是否放得进 `SIZE_T` 拒绝，返回 `E_OUTOFMEMORY` | CPU 侧堆也套用着色器可见的上限 | [SDK: um/d3d12.h:1065-1069]；[参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:10339-10367] |
| `Flags` 仅收 0x1 与 0x2 两位 | 头文件里描述符堆的标志只有这两位。其它位无法实现，拒绝时写出整份标志 | 忽略未知位 | [SDK: um/d3d12umddi.h:818-823] |
| RTV 与 DSV 不能着色器可见 | 这两类堆没有着色器可见的 GPU 内存 | 收下后当作 CPU 侧堆 | [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:10341-10344] |
| 视图参数放在记录之后的单独数组 | 记录的 64 字节已被硬件描述符、辅助数组与所属堆占满。放在记录之后，增量 64、句柄换算与 GPU 布局都不变 | 把格式与元素区间挤进记录的辅助数组 | [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:16341] |

## 堆对象

描述符堆对象放在运行时分配的私有内存里。`pfnCalcPrivateDescriptorHeapSize` 返回对象头加 N × 64 加 N × 16。

对象头有两种长度。着色器可见的 CBV/SRV/UAV 堆与采样器堆，在对象头和记录之间放一块内存堆对象。CPU 侧堆、RTV、DSV 不放这块对象。

记录区从对象头之后开始。每条记录的 56～63 字节在建立时写成这块描述符堆的地址。视图参数区在全部记录之后，建立时全部写成 0。

## 建立与销毁

参数不合法时，求大小返回 0，并写入原因。建立用同一套校验。参数不合法时返回 `E_INVALIDARG`。私有内存放不进 `SIZE_T` 时返回 `E_OUTOFMEMORY`。

着色器可见堆在校验通过后建立内嵌的内存堆。运行时堆资源句柄为空。堆描述取下表的值 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12DescriptorHeapGpuVa.cpp:13-48]。

| 字段 | 取值 |
|---|---|
| `ByteSize` | 分配布局的字节数 |
| `Alignment` | 0 |
| `MemoryPool` | `L0` |
| `CPUPageProperty` | `WRITE_COMBINE` |
| `Flags` | `D3D12DDI_HEAP_FLAG_BUFFERS` |
| `CreationNodeMask` | 1 |
| `VisibleNodeMask` | 1 |

内嵌堆由堆模块的 `d3d12_heap_create_embedded` 建立并映射一次，映射到的内存全部写成 0（[堆](../../memory/heaps/design.md)）。清零的内存是空描述符。根签名的静态采样器集合用同一个函数，堆描述、建立、映射、清零与失败收尾只写在堆模块里。这次映射保持到外部描述符集拆掉之后。销毁时先拆集合，再经 `d3d12_heap_destroy_embedded` 解除映射并销毁内嵌堆。

建立或映射失败时，堆模块写出步骤与原始 `HRESULT` 并收尾（核心层分配已释放，分配计数回到调用前），描述符堆再写一行堆类型与个数，返回这一步的 `HRESULT`。映射交回的指针为空或映射大小放不进 `SIZE_T` 时返回 `E_OUTOFMEMORY`。

CPU 侧堆不建立内嵌堆。`pfnGetGPUDescriptorHandleForHeapStart` 返回 0。

四类堆的 `pfnGetDescriptorSizeInBytes` 都返回 64。类型不是 0～3 时返回 0，并写入原因。

`pfnGetCPUDescriptorHandleForHeapStart` 返回第一条记录的地址。着色器可见堆的 GPU 起点是内嵌堆的 GPU 地址。

## 外部描述符集

着色器可见堆在映射并清零之后建立外部描述符集。集合经设备后端表的 `heap_set_create` 建立。拆堆时先经 `heap_set_destroy` 拆集合，再解除映射。

CBV/SRV/UAV 堆建立两套。

| 套 | GPU 地址 | CPU 映射 | 个数 |
|---|---|---|---|
| 0 | 堆的 GPU 起点，即硬件描述符的起点 | 硬件描述符的映射 | 堆的描述符个数 |
| 2 | 辅助数组尾部那一个存储缓冲描述符的地址 | 同一条描述符的映射 | 1 |

第 2 套的 GPU 地址不是辅助数组的起点，也不是堆的 GPU 起点。建立第 2 套之前，先把这条描述符写好。缓冲地址是辅助数组的 GPU 起点。字节数是堆的描述符个数乘 32。编码用设备上的 `pack_buffer`。

采样器堆只建立第 1 套。GPU 地址是堆的 GPU 起点。个数是堆的描述符个数。采样器堆没有尾部描述符。

CPU 侧堆、RTV 与 DSV 不建立集合。

任一步失败时，已建成的集合按相反次序拆掉，然后解除映射并销毁内嵌堆。返回这一步的 `HRESULT`。分配计数回到调用前。

`d3d12_descriptor_heap_sets` 按套号把三个指针写进调用方的数组。没有建立的套是空指针。

## 写入

`d3d12_descriptor_write` 把 56 字节写进记录的 0～55 字节。56～63 字节仍是所属堆的地址。

着色器可见堆随后把前 32 字节写到 GPU 上第 index 个硬件描述符。CBV/SRV/UAV 堆再把辅助的 24 字节和 8 个 0 写到辅助数组的第 index 个 32 字节。每次写满 32 字节。函数不读取 GPU 一侧的写合并内存。

视图参数另经 `d3d12_descriptor_view_write` 写进第 index 条的 16 字节。这一份只在 CPU 侧，不写 GPU 内存。

采样器堆不写保留区。

同一条描述符上的并发写入由应用避免。不同描述符的写入互不影响。本函数不加锁。

## 按 CPU 句柄查找

查找读记录的 56～63 字节，得到堆地址。然后核对该对象的标记、类型，以及句柄落在该堆的记录区内。句柄与记录起点的差必须是 64 的整数倍。

任一条件不成立时返回空。查找本身不写日志。调用方写入原因。

## 日志

着色器可见堆每次建立与销毁都写一行。CPU 侧堆在每台设备上，第一块的建立行与第一块的销毁行各写一行关键行。其后的 CPU 侧堆仅在详细开关打开时写。"第一块"的两个标志在设备对象里（`struct d3d12_device` 的 `log_cpu_dheap_created` 与 `log_cpu_dheap_destroyed`），由 0 改 1 成功的那次写关键行；标志随设备建立清零，拆设备之后在同一地址上建的新设备照样写它的第一块。

建立行的格式是：

`pfnCreateDescriptorHeap: descriptor heap <地址> created: type <名>, <n> descriptors, flags 0x<x>, node mask 0x<x>, increment 64, cpu start 0x<x>, gpu start 0x<x>, descriptor sets <n>, embedded heap <地址>`

`descriptor sets` 是这块堆建成的外部描述符集个数。着色器可见的 CBV/SRV/UAV 堆是 2。采样器堆是 1。CPU 侧堆、RTV 与 DSV 是 0。`embedded heap` 的地址与内嵌堆建成行里的堆地址相同。两行据此对应。CPU 侧堆的内嵌堆地址是空指针，GPU 起点是 0。

内嵌堆的建成行仍用内存堆的格式，前缀是 `pfnCreateHeapAndResource:`，`hResource` 为空。

销毁行的格式是：

`pfnDestroyDescriptorHeap: descriptor heap <地址> destroyed`

拒绝写出对象、字段与取值。同一原因仅写第一次，之后计数。
