# 堆的测试

本文件写堆描述规则在电脑上的单测与上板时要核对的项。校验规则见 [design.md](design.md)，拒绝的原因短语见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-MEM-HEAP` 与 `D12-MEM-HEAP (object)` 两行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测直接 `include` 纯函数头，不建适配器、不建设备、不建堆；堆描述与常量由用例自备。头文件不写日志，用例只核对返回值与错误结构。

堆对象的单测（`tests/d3d12_heap_test.c`）经 `d3d12_ddi_area_memory` 装好 memory 一区的五个入口，用假后端与假运行时的核心层分配回调建出一个设备，再建拆堆。设备与堆描述不需要真的适配器；分配句柄与地址堆起点取开发板实测的取值，运行时堆资源句柄取相邻值（见下面的"堆对象"一组）。

## 单测的用例

`tests/d3d12_heap_rules_test.c` 按下面的分组逐项核对。

| 分组 | 覆盖的内容 |
|---|---|
| 接受的取值 | `ByteSize` 取 1、65535、65536、65537、0xFE000000、0xFE000001；`Alignment` 取 0、64 KiB、4 MiB；`MemoryPool` 取 0、1；`CPUPageProperty` 取 0、1、2；`Flags` 逐位（0x2、0x4、0x20、0x40）与组合，`COHERENT_SYSTEMWIDE`（0x8）单独、与 `BUFFERS` 混合、在 CPU 不能映射的堆上各一次；两个节点掩码取 0、1；另取默认、上传、回读、自定义写合并与写回五种堆描述；另取开发板实测的七种堆描述（`ByteSize` 65536、4194304、67108864，`Alignment` 65536 与 4194304，`MemoryPool=0`，`CPUPageProperty` 0 配 `Flags=0x26`、1 与 2 配 `Flags=0x2e`，两个节点掩码 1） |
| 拒绝的字段 | `ByteSize` 取 0 与取整回绕的两级，另取开发板实测的 18446744073709551615（`UINT64_MAX`）与 `UINT64_MAX - 65534`（拒绝）、`UINT64_MAX - 65535`（收下）；`Alignment` 取 4096、65537、8 MiB、0xFFFFFFFF；`MemoryPool` 取 2、3；`CPUPageProperty` 取 3；`Flags` 取 0x1、0x80、0x100、0x80000000、混合位、`PRIMARY`（单独、与 `BUFFERS` 混合、与 `COHERENT_SYSTEMWIDE` 混合）；两个节点掩码取 2、0xFFFFFFFF；描述指针为空。每次核对字段名、原值、原因短语与返回码（取整回绕是 `E_OUTOFMEMORY`，其余是 `E_INVALIDARG`） |
| 大小取整 | 0、1、65535、65536、65537、0xFE000000、0xFE000001 与上限；65537 取整到 131072，0xFE000001 取整到 0xFE010000 |
| GPU 地址对齐 | `Alignment` 取 0、64 KiB 时回 64 KiB，取 4 MiB 时回 4 MiB |
| 内存对象的属性位 | 三种 `CPUPageProperty` 在两个内存池下各取一次：不可见只要 `DEVICE_LOCAL`，写合并与写回要三位，都不带 `HOST_CACHED` |
| 分配私有数据 | 三种 `CPUPageProperty` 与三个大小各组合一次，逐字段核对 `RKG_ALLOC_PRIV2`：`Magic`、`Version 2`、`Size` 取整、`Alignment` 0、其余为 0；`NOT_AVAILABLE` 时 `Flags` 为 `NO_CPU_VISIBLE` |
| 堆描述的文本 | 开发板实测的 `ByteSize` 配默认堆的其余字段、全零的描述、每个字段取最大值（181 个字符，不截断）、描述为空（`NULL`）、缓冲太小时截断 |
| 地址堆的容纳判定 | 开发板实测的 `[0x102000000, 0x200000000)`：整窗大小放得下，多 64 KiB 放不下；起点没有 4 MiB 对齐时先抬对齐；第一次解除映射的 `0x1FF400000` 到区间末尾；长度 0、大小为 0、对齐不是 2 的幂、区间回绕 |

- 头文件没有的枚举按"未定""未指定"取值输入：`NOT_AVAILABLE`、`HEAP_FLAG_NONE`。
- `RKG_ALLOC_PRIV2` 的 48 字节布局、三个 Vulkan 属性位与三个尺寸常量用编译期断言核对；`HOST_CACHED` 位在用例里按取值核对。

## 堆对象的单测的用例

`tests/d3d12_heap_test.c` 按下面的分组逐项核对。

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表与大小 | memory 一区的五个入口非空；`Heap` 回堆对象的大小、`Resource` 回 0；堆描述为空时两项都回 0 |
| 建堆与销毁 | 开发板实测的分配句柄与地址堆起点，运行时堆资源句柄取相邻值：`hAllocation=0x40000740`、运行时堆资源句柄 `0x40000741`、地址 `0x102000000`；一个分配、这一条分配的私有数据 48 字节且其中的 `Size` 是取整后的大小、资源一级的私有数据 200 字节（头部 56 字节加描述块 144 字节）、`hResource` 取运行时句柄、导入的 size/alignment/属性位与纯函数头一致；建成行写出大小、池、CPU 属性、标志、`hAllocation` 与 GPU 地址；放缓冲的堆导入之后在整块内存上建 VkBuffer（偏移 0、大小为分配大小）、查找表一条，销毁时先销毁 VkBuffer 再放内存对象，不放缓冲的堆只放内存对象；分配计数归零 |
| 放缓冲的堆 | 查找表的一条覆盖整个堆（末 4 字节命中、堆尾之后不命中）；只放纹理的堆不建 VkBuffer；只建堆的 `PRIMARY` 堆（单独、带 `BUFFERS`）回 `E_INVALIDARG`，原因行写 `pResourceDesc=0`，VkBuffer 与内存对象都不建；`0xFFFF0000` 字节的放缓冲的堆可以创建；4 GiB 的放缓冲的堆超过单个 VkBuffer 的上限，回 `E_OUTOFMEMORY` 并写出 `ByteSize`、分配大小、`Flags` 与上限 4294967295，刚建的分配随之放掉，同样大小的只放纹理的堆可以创建；建 VkBuffer 失败时回它的 HRESULT 并放掉分配 |
| 整块 VkBuffer 的按需建立 | 放缓冲的堆直接返回建堆时的对象，不新增内存记录；只放纹理的堆第一次调用建偏移 0、整堆大小的对象，地址表仍为 0，第二次复用，拆堆次序为 `buffer:destroy`、`memory:free`；`DENY_BUFFERS` 对应的两个纹理类别位同样覆盖；建缓冲失败不缓存、恢复后重试成功；4 GiB 堆只写上限原因、不调建缓冲；空堆与未建出的堆返回空并写原因 |
| 逐字段取值 | `ByteSize` 取 0、1、65535、65536、65537、0xFE000000、0xFE000001；`Alignment` 取 0、4096、64 KiB、4 MiB、8 MiB；`MemoryPool` 取 0、1、2、3；`CPUPageProperty` 取 0、1、2、3；`Flags` 逐位（0x2、0x4、0x8、0x20、0x40）、组合、开发板实测的 0x26 与 0x2e（后者配 `CPUPageProperty` 1 与 2、`Alignment` 65536 与 4194304）与非法位；两个节点掩码取 0、1、2。能收的建出再拆掉，不能收的回 `E_INVALIDARG`、没有分配，日志写出字段、原值、原因与整份堆描述 |
| 放不进地址堆 | `ByteSize` 取 0xFE000001：取整后是 `0xFE010000`，比开发板实测的地址堆多 64 KiB，回 `E_OUTOFMEMORY`，日志写出堆大小、对齐与地址堆区间，核心层分配与导入都不调；`0xFE000000` 恰好放得下，仍然建出再拆掉 |
| 取整回绕 | `ByteSize` 取开发板实测的 18446744073709551615 与 `UINT64_MAX - 65534`：回 `E_OUTOFMEMORY`，核心层分配与导入都不调，拒绝行写出字段、原值、原因、整份堆描述、运行时堆资源句柄与返回码，行里没有 `E_INVALIDARG`；`UINT64_MAX - 65535` 不回绕，由容纳判定回 `E_OUTOFMEMORY` |
| 入参行 | 两个入口在进程里第一次调用时各写一行，字段齐全；第二次调用在详细开关关闭时不写，打开时写；堆描述为空、资源描述为空与两者都为空时那一段只写 `NULL`；资源描述非空时写出四个字段 |
| 失败注入 | 核心层分配失败：回它的 HRESULT，没有导入、没有释放；后端导入失败：分配 → 导入 → 释放的次序，核心层分配与释放次数相等、收的是同一个分配句柄，分配计数为 0 |
| 假运行时照内核驱动核对 | 直接调假运行时的核心层 `pfnAllocateCb`。开发板实测的形状（`RKG_ALLOC_PRIV2` 48 字节在资源一级，每条分配的私有数据指针为空、0 字节，`hResource` 为空，1 条分配）回 `E_INVALIDARG`，原因是 `no RKG_ALLOC_PRIV private data`，不交回句柄；同一份私有数据挪到每条分配里则收下。其余规则各输入一次：长度 31、`Magic` 为 0、`Version` 取 1 与 3、长度 47、`Size` 取 0 与 `UINT64_MAX - 4094`、`Alignment` 取 2048 与 12288、`Reserved` 取 1，原因与内核驱动的相同；`Alignment` 取 4096 与 65536 收下；分配信息数组为空而条数为 1 拒绝；两条分配里第 1 条不合格时整次拒绝并写出是第 1 条；预设的失败值优先于核对 |
| 空句柄 | `hHeap.pDrvPrivate` 为空写错误行；没有建出的堆再拆一次不改变计数、不再放内存对象 |
| 堆上的资源 | 在 `tests/d3d12_resource_test.c`：照开发板实测的次序建堆（连带一块覆盖整个堆的缓冲），经基资源在偏移 0 与 65536 各放一块缓冲；四种拆除次序（先放置缓冲、先连带的缓冲、先堆、堆与连带的缓冲一起而放置缓冲还在）下每个后端缓冲恰好放一次、内存对象放一次、分配计数回到基线，堆先拆时写出原因行，之后对资源的拆除调用不动作 |
| 真实输入 | 分配句柄与地址堆起点按开发板实测值输入，运行时堆资源句柄取相邻值；堆描述另取 L0/NA、L1/NA、L1/WC 与 L1/WB 四种 |

创建方与打开方的差别：创建的堆由 `d3d12_heap_create` 或 `d3d12_heap_create_displayable` 建出，资源级私有数据 200 字节交给运行时；打开的堆由 `d3d12_heap_open` 用借来的分配建出，资源级私有数据由另一进程的创建方写，本进程不写、也不改。打开的堆的单测在 `tests/d3d12_shared_test.c`：只有内存对象与地址，`hResource` 为空、`allocation_owned` 为假，销毁放掉内存对象，再按打开时的 `hRTHeap` 调一次 `pfnDeallocateCb`，分配计数不加；打开失败的收尾不调。`tests/d3d12_heap_test.c` 的 `case_open_adopt` 直接核 `d3d12_heap_adopt_open` 的三种情形：没交出、交出空句柄、交出运行时堆资源句柄，以及对运行时建的堆不动作。

## 开发板上的检查

`d3d12probe -mem` 的堆子测试与 `-bind` 的着色器可见描述符堆（它的内嵌堆经同一条建堆路径）在开发板上走到建堆入口，判据见[测试与回归](../../testing/README.md)。核对的项：

- 用户态驱动日志有堆的建成行，`hAllocation` 与 `GPU address` 都不为 0；内嵌堆的建成行 `hResource=0000000000000000`。
- 内核日志没有 `W alloc: create … rejected` 行。
- 详细开关打开时（`RK_D3D12_VERBOSE=1`），用户态驱动日志有 `pfnCalcPrivateHeapAndResourceSizes: args:` 与 `pfnCreateHeapAndResource: args:` 两种入参行，每次调用各一行；关闭时各只有进程里的第一行。

### 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-11 | 30.0.1111.1949 | `d3d12probe -bind`，三次运行：用户态驱动日志有 `pfnCreateHeapAndResource: pfnAllocateCb failed for hResource=0000000000000000 size=65536 (HRESULT 0x80070057), no allocation was created, return 0x80070057`；内核日志有 `W alloc: create 0/1 rejected: no RKG_ALLOC_PRIV private data (private data 0000000000000000, 0 bytes)` 与 `W ddi: CreateAllocation #1 -> 0xc000000d: 1 allocation(s) flags 0x0 resource priv 48; [0] priv 0 …`，共 6 次；探针随后获得 `0x887a0005`。不通过：`RKG_ALLOC_PRIV2` 放在资源一级而内核驱动按每条分配读（现行实现放在每条分配里，见 [design.md](design.md) 的"分配私有数据"） |
| 2026-11-11 | 30.0.1111.1949 | `d3d12probe -mem`，两个架构各一次：探针第一次 `CreateHeap`（`SizeInBytes=65536`、`Alignment=65536`、默认堆、`ALLOW_ONLY_BUFFERS`）时，用户态驱动日志有 `pfnCreateHeapAndResource: heap desc rejected: ByteSize=18446744073709551615 (rounding to 64 KiB overflows), return E_INVALIDARG (0x80070057)`；探针获得 `0x887a0005`。不通过：分配信息的两个附加数据对齐填了 0，运行时由分配信息合成堆的大小时交下 `UINT64_MAX`（[缓冲资源](../buffers/design.md) 的"运行时怎样合成大小"） |
| 2026-11-12 | 30.0.1111.2350 | `d3d12probe -mem` 与 `-bind`，两个架构：入参行齐全，每次建堆的堆描述与资源描述都非空，`ByteSize=18446744073709551615`，资源描述是与堆同宽的缓冲（`Width` 65536、4194304、67108864，`Flags=0x90`，`Layout=1`）；CPU 不能映射的堆 `Flags=0x26`，`CPUPageProperty` 为 1、2 的堆 `Flags=0x2e`；每次建堆回 `E_OUTOFMEMORY`，设备没有被移除。不通过，原因同上一行：两个附加数据对齐填 0；现行实现改填 1，并收下 `COHERENT_SYSTEMWIDE`（0x8），判据见 [缓冲资源的测试](../buffers/testing.md) 的"开发板上的检查" |
| 2026-11-12 | 30.0.1112.204 | `d3d12probe -mem`，两个架构：应用建 131072 字节的上传堆，堆描述与一份 `Width=131072` 的缓冲描述一起交下，建成（堆 `GPU address=0x00000001fffd0000`）。放置缓冲的调用是 `pfnCreateHeapAndResource: args: heap desc NULL; hRTHeap=0000000000000000; resource desc … ResourceType=1 Width=65536 Flags=0x90 Layout=1`，驱动回 `placing a buffer requires a created heap: hHeap=0000000000000000, hAllocation=0, ReuseBufferGPUVA.BaseAddress.UMD.hResource=000002B37D1ABC00 Offset=0, Width=65536, return E_INVALIDARG (0x80070057)`，其中基资源句柄就是与堆一起建出的缓冲；探针 `mem_placed` 得到 `0x887a0005`，之后的子测试同码。不通过：运行时放置缓冲时不给堆句柄，经基资源与偏移指明堆；现行实现两种指法都收，判据是 `mem_placed` 通过、日志没有 `resource placement rejected`、`already registered` 与 `is not registered` |

现行实现的建堆路径尚未上板复核，当前按未上板处理。
