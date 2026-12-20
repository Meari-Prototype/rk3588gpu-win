# 缓冲资源的测试

本文件写缓冲描述、分配信息与放置规则在电脑上的单测与上板时要核对的项。校验规则见 [design.md](design.md)，拒绝的原因短语见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-MEM-BUF` 与 `D12-MEM-BUF (object)` 两行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测分两个可执行：`d3d12_resource_rules_test` 直接 `include` 纯函数头，不建适配器、不建设备、不建缓冲；缓冲描述与堆标志由用例自备。`d3d12_resource_test` 经填表入口装好 memory 一区，用假后端与假运行时建出设备，再建拆提交缓冲与放置缓冲，并对它们调五个资源查询。头文件不写日志，纯函数用例只核对返回值与错误结构。`D12-MEM-BUF` 的同一份用例也覆盖 [GPU 地址](../gpu-va/README.md)的预留范围裁剪，见[它的测试](../gpu-va/testing.md)。

## 单测的用例

`tests/d3d12_resource_rules_test.c` 按下面的分组逐项核对。

| 分组 | 覆盖的内容 |
|---|---|
| 接受的取值 | `ResourceType` 取 `D3D12DDI_RT_BUFFER`；`Width` 取 1、2、65535、65536、65537、`0xFFFF0000`；`Flags` 逐位取头文件里定义过的位与组合（`SAMPLER_FEEDBACK` 一位单独核对为拒绝）；`InitialBarrierLayout` 取 `UNDEFINED` 与 `COMMON`、`GENERIC_READ`、`COPY_SOURCE`、`UNORDERED_ACCESS`，都收下且回原值；`CreateAtVirtualAddress` 取 0 |
| 拒绝的字段 | `ResourceType` 取三种纹理与 0；`Width` 取 0、`0xFFFF0001`、`UINT32_MAX`、`UINT32_MAX + 1`、`UINT64_MAX`；`Height` 取 0、2、0xFFFFFFFF；`DepthOrArraySize` 与 `MipLevels` 各取 0、2、0xFFFF；`Format` 取 1 与 `DXGI_FORMAT_R8G8B8A8_UNORM`；`SampleDesc.Count` 取 0、2、0xFFFFFFFF；`SampleDesc.Quality` 取 1、0xFFFFFFFF；`Layout` 取 `TL_UNDEFINED`、`64KB_TILE_STANDARD_SWIZZLE`、`DEVICE_DEPENDENT_SWIZZLE_0`；`Flags` 取 0x4000、0x10000、0x800、0x80000000 与混合位；`CreateAtVirtualAddress` 取 1、整窗起点与 `UINT64_MAX`；描述指针为空。每次核对字段名、原值与原因短语 |
| 分配信息 | `Width` 取 0、1、65535、65536、65537、4194304、67108864、0xFE000001、`UINT32_MAX`（其中 1、65536、65537 是开发板上探针查询的三种宽度，65536、4194304、67108864 是开发板上运行时建堆时附带的缓冲宽度）；逐字段核对数据大小取整、数据对齐 64 KiB、附加数据的两个大小为 0 与两个对齐为 1、布局为行主序、两个过渡数组为 0；每个宽度的合成大小等于取整后的数据大小，对齐 65536 |
| 运行时的合成大小 | 初值与无法给出的回答逐字段核对；开发板实测的修前回答（两个附加数据对齐为 0、`ResourceDataSize` 65536）合成出 `UINT64_MAX`；只有一个附加数据对齐为 0 时同样失败；五步里每一处回绕各输入一次（`ResourceDataSize` 取 `UINT64_MAX`、`0xFFFFFFFFFFFF0001`、`0xFFFFFFFFFFFFFFF1`、`0xFFFFFFFFFFFFFFF0`）；`ResourceDataSize` 为 0 时回 0；带附加数据的一组核对取整次序与四个对齐取最大 |
| 放置偏移 | 偏移取 0、65535、65536、恰好到堆尾、越过堆尾、堆尾前的最后一个 64 KiB；堆的 `Flags` 取 `NONE`、只有 `BUFFERS`、只有两种纹理类别位、`BUFFERS` 与另一类类别位混合（收下）、`BUFFERS` 与 `0041_DENY_L0_DEMOTION`；另核对对齐、越界、堆标志三项的次序 |
| 紧密对齐的缓冲 | 带 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`（0x8000）的缓冲：分配信息的数据大小等于 `Width`、数据对齐取 `max(AlignmentRestriction, 256)`，限制为 0 或不是 2 的幂时回答 `UINT64_MAX` 并写原因；放置的分配大小是 `align(Width, 256)`、偏移按 256 字节核对，同一 64 KiB 的堆上偏移 0、256、65280 各放一块 `Width=100` 的缓冲都建成，偏移 128 拒绝并写原因；提交缓冲 `Width=100` 的已建资源分配信息对齐 4096、运行时大小 4096。见[紧密放置对齐的测试](../../textures/tight-alignment/testing.md) |
| 堆的类别位 | 三个类别位 0x2、0x4、0x20 的八种组合对缓冲、普通纹理、带 RT 的纹理、带 DS 的纹理各判一遍（需要的位在组合里就收下）；表外的类别号写原因拒绝 |
| 缓冲地址 | 堆地址 0 与偏移 0；开发板实测的地址堆起点加 0 与 64 KiB；第一次解除映射的 `0x1FF400000` 加 16 MiB |

`tests/d3d12_resource_test.c` 的用例：

| 分组 | 覆盖的内容 |
|---|---|
| 私有内存与填表 | 资源部分只算缓冲对象，只有资源描述时堆部分为 0，只有堆描述时资源部分为 0，两个描述都为空时两部分都为 0 |
| 提交缓冲 | 先建堆（核心层分配、导入），再在偏移 0 建缓冲；缓冲与堆的分配句柄、GPU 地址、`Width`、清除值非空时照收下；描述里的放置字段不起作用 |
| Width | 0 与 `UINT32_MAX + 1` 回 `E_INVALIDARG`；1 收下并按 64 KiB 取整；上限 `0xFFFF0000` 由纯函数收下，放不进 64 KiB 的堆时按放置越界拒绝；按分配信息建堆时 `0xFFFF0000` 的提交缓冲可以创建；`0xFFFF0001` 的分配信息回答 `UINT64_MAX`、建立回 `E_INVALIDARG`，两行都写出 `Width=4294901761` 与上限 |
| 每个堆一个 VkBuffer | 提交缓冲引用堆的 VkBuffer、偏移 0，查找表一条；一个堆上放 1000 块放置缓冲，后端一次也不建缓冲、查找表仍只有 1 条，最后一块的偏移是 999 × 65536；覆盖区首地址、第 500 块的末 4 字节与堆的末 4 字节都一次命中堆的 VkBuffer，从地址到堆末尾的字节数不被截在放置缓冲的末尾；拆掉一半放置缓冲后端不动作、查找仍然命中；拆堆时 VkBuffer 与内存对象各放一次 |
| 别的字段 | `Height`、`DepthOrArraySize`、`MipLevels`、`Format`、`SampleDesc.Count`、`SampleDesc.Quality`、`Layout`、`Flags`、`CreateAtVirtualAddress` 各给一个非法值，核对原因行与收尾 |
| 纹理与受保护会话 | 纹理（`TEXTURE2D`、`R8G8B8A8_UNORM`、256×256）按类型分派到纹理模块建出，建成后先放图像再拆堆；受保护会话非空时在建堆之前回 `E_INVALIDARG`，一个分配也不建 |
| 放置 | 堆经 `hHeap` 指明：偏移 0、65535、65536、恰好到堆尾、越过堆尾；堆的 `Flags` 取 `NONE`、只有 `BUFFERS`、只有两种纹理类别位（拒绝）、三类位齐全的混放（收下）；`hHeap` 与基资源都为空、`hHeap` 指向没有建出的堆各拒绝并核对拒绝行原文 |
| 放置在运行时建的堆里 | 开发板实测的次序与取值：堆描述 `ByteSize=131072 Alignment=65536 MemoryPool=0 CPUPageProperty=1 Flags=0x2e` 连同缓冲描述 `Width=131072 Flags=0x90 Layout=1` 一起建；放置缓冲的堆描述、`hHeap`、`hRTHeap` 都为空，`ReuseBufferGPUVA.BaseAddress.UMD.hResource` 是那块缓冲，`Width=65536`，`Offset` 取 0 与 65536。核对所在的堆、偏移、地址（堆的地址加偏移，偏移 0 的一块与基缓冲同址）、放置缓冲不调后端建缓冲而引用堆的 VkBuffer 加各自的偏移、地址查找表只有堆的一条且两块里的地址都查到堆的 VkBuffer（偏移按堆算）。四种拆除次序：先两块放置缓冲再堆与基缓冲；先基缓冲（放置缓冲的地址仍查得到）；先堆（写原因行，三块缓冲由堆的拆除入口拆掉，之后的拆除调用不动作）；堆与基缓冲一起而放置缓冲还在。每种次序下堆的 VkBuffer 与内存对象各放一次、查找表为空、分配计数回到基线 |
| 基资源指法的拒绝 | 偏移 131072 配 `Width=65536`、偏移 65536 配 `Width=131072`（越界）；基资源是放置缓冲；基资源没有建出；两种指法都没有。各回 `E_INVALIDARG`、核对拒绝行里的原值、不调后端、不改变堆与它上面的缓冲 |
| 失败注入 | 核心层分配失败、导入失败、描述校验失败、建缓冲失败各注入一次；核对停止位置、收尾次序、`allocations` 计数，以及核心层建成的分配要么被核心层释放、要么由后端放掉内存对象 |
| 销毁 | 缓冲先拆、堆后拆；两个句柄都为空或缓冲没建出时不动作 |
| 资源查询（缓冲） | 资源地址等于开发板实测的地址堆起点 `0x102000000`（提交缓冲在偏移 0）；分配信息的描述版取 `Width` 65536、65537 与上限 `0xFFFF0000`，数据大小 65536、131072、`0xFFFF0000`，对齐 64 KiB，附加数据的两个大小为 0、两个对齐为 1，两个过渡数组为 0，合成大小等于数据大小，`AlignmentRestriction` 与 `VisibleNodeMask` 取非 0 也不改对齐；已建出的缓冲的分配信息取同一组值；子资源 0 的偏移与三个步长为 0；分配句柄是开发板实测的 `0x40000740`（取自所在堆） |
| 资源查询（纹理与非法对象） | 纹理描述（`TEXTURE2D`、`TEXTURE3D`）的分配信息写 `UINT64_MAX` 并写原因；把建出的缓冲对象的描述副本改成纹理后，四个按句柄的查询回 0 或 `UINT64_MAX` 并写原因；没建出的对象（全零私有内存）与空的句柄各走一遍；子资源编号 1 输出全 0 并写原因；描述为空、输出指针为空各写一行原因 |
| 分配信息的答复行 | 开发板上探针查询的三种宽度 1、65536、65537：第一次回答写关键行并核对整行原文，详细开关关着时之后不写，打开时每次写详细行；无法给出的描述与纹理不写这一行；无法给出的回答两个附加数据对齐仍是 1、合成大小是 `UINT64_MAX` |
| 照运行时的次序建堆 | 开发板实测的七种调用：先查缓冲的分配信息，照合成出的大小填堆描述的 `ByteSize`，连同与堆同宽的缓冲描述（`Flags=0x90`、`Layout=1`）一起建。堆描述取 `Alignment` 65536 与 4194304、`MemoryPool=0`、`CPUPageProperty` 0（`Flags=0x26`）与 1、2（`Flags=0x2e`）、两个节点掩码 1，宽度取 65536、4194304、67108864；每种都建成、没有拒绝行、堆与缓冲的大小等于宽度。另输入修前的回答：合成出的 `ByteSize` 是 18446744073709551615，建堆回 `E_OUTOFMEMORY` |
| 缓冲的地址与堆的种类无关 | 开发板实测的三行入参各建一块提交缓冲（缓冲都是 `Width=65536`、`Flags=0x90`、`Layout=1`）：上传堆 `CPUPageProperty=1`、`Flags=0x2e`、`InitialBarrierLayout=31`；回读堆 `CPUPageProperty=2`、`Flags=0x2e`、`InitialBarrierLayout=2147483649`；默认堆 `CPUPageProperty=0`、`Flags=0x26`、`InitialBarrierLayout=0`。三块的 `pfnCheckResourceVirtualAddress` 都回堆的地址，不是 0；建成行写出各自的 `InitialBarrierLayout`；地址的答复行写出缓冲、堆、偏移 0 与地址 |
| 资源查询的真实输入 | 地址取开发板实测的地址堆起点；分配句柄取开发板实测的 `hAllocation=0x40000740`；纹理分支的 `ResourceType` 取头文件的 3 与 4 |

- 头文件没有的枚举按"未定""未指定"取值输入：`DXGI_FORMAT_UNKNOWN`、`TL_UNDEFINED`、`D3D12DDI_RESOURCE_FLAG_0003_NONE`、`D3D12DDI_BARRIER_LAYOUT_UNDEFINED`。
- 资源标志的已知位之和、三个尺寸常量与分配信息结构的前两个字段的偏移用编译期断言核对。
- 缓冲对象用例的设备用假后端与假运行时建出；假后端多一项建缓冲的失败注入（`d3d12_fake_backend_fail_buffer_create`），只供单测。

## 开发板上的检查

用 `d3d12probe -mem` 与 `-bind` 核对（[计算探针](../../testing/probe-compute/README.md)）。探针的 `mem_alloc_info` 对宽度 1、65536、65537 的缓冲各调一次 `GetResourceAllocationInfo`；其余子测试建堆与提交缓冲。

| 驱动包 | 现象 | 结论 |
|---|---|---|
| 30.0.1111.2350（2026-11-12） | `mem_alloc_info` 三种宽度都是 `size=18446744073709486080`（`0xFFFFFFFFFFFF0000`）、`align=65536`，与宽度无关。驱动日志里每次建堆的 `ByteSize=18446744073709551615`，建堆回 `E_OUTOFMEMORY`；两个适配器各 12 次建堆都是这样，`-bind` 的上传堆提交缓冲相同 | 分配信息的两个附加数据对齐填了 0，运行时每次都合成出 `UINT64_MAX`（[design.md](design.md) 的"运行时怎样合成大小"）。两个对齐改填 1 |
| 30.0.1112.204（2026-11-12） | `-bind` 的 `bind_views`：`resource=upload bytes=65536 hr=0x00000000 gpu=0x0`，`resource=default … gpu=0x1fffd0000`；`-compute` 的 `compute_root`：`cbv_gpu=0x0`。同一进程的驱动日志里两块缓冲都有建成行，上传堆 `GPU address=0x00000001fffe0000`、`InitialBarrierLayout=31`，默认堆 `GPU address=0x00000001fffd0000`、`InitialBarrierLayout=0`；能力 1081 的回答是 `unsupported (zeros)` | 驱动的地址没有错。运行时在核心级设备上、1081 报假时不向驱动取默认堆以外的缓冲的地址，存 0（[design.md](design.md) 的"地址怎样交给运行时"）。1081 改报真 |
| 30.0.1112.204（2026-11-12） | `-mem` 的 `mem_placed`：`create_hr=0x887a0005`（`heap=upload`），之后 `mem_resident`、`mem_budget` 同码。驱动日志：建 131072 字节的堆与同宽的缓冲成功；放置缓冲的调用 `heap desc NULL; hRTHeap=0000000000000000; resource desc … Width=65536`，被拒 `placing a buffer requires a created heap: hHeap=0000000000000000, hAllocation=0, ReuseBufferGPUVA.BaseAddress.UMD.hResource=000002B37D1ABC00 Offset=0, Width=65536`，基资源句柄是建堆时连带建出的缓冲 | 运行时经基资源与偏移指明放置的堆。驱动已改为收这种指法，待下一个驱动包复核 |

放置缓冲的判据：`mem_placed`、`mem_resident`、`mem_budget` 通过；驱动日志有放置缓冲的建成行（`offset` 等于应用给的偏移，`GPU address` 等于堆的地址加偏移），没有 `resource placement rejected`、`already registered`、`is not registered` 与 `is still in it` 行。

能力 1081 报真时的判据：

1. `bind_views` 的 `resource=upload` 行 `gpu` 不为 0，`compute_root` 行 `cbv_gpu` 不为 0。
2. 驱动日志里 1081 的回答是 `ComputeOnlyCustomHeapSupported=TRUE`，有 `pfnCheckResourceVirtualAddress: buffer … -> GPU address=…` 行（第一次是关键行）。

两个附加数据对齐填 1 时的判据：

1. `mem_alloc_info` 三种宽度的 `size` 依次是 65536、65536、131072，`align=65536`。
2. 驱动日志第一条答复行 `pfnCheckResourceAllocationInfo: buffer Width=… runtime SizeInBytes=…` 的 `runtime SizeInBytes` 与探针同一宽度的 `size` 相同。
3. 驱动日志里建堆入参行的 `ByteSize` 没有 18446744073709551615，等于同一行资源描述的 `Width`；没有 `heap desc rejected` 行；每次建堆有 `heap … created` 行与 `buffer … created in heap` 行。
4. CPU 能映射的堆（入参行 `CPUPageProperty=1` 或 `2`）的 `Flags=0x2e` 被收下，同样有建成行。
