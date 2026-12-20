# 描述符堆的测试

本文件写记录、句柄与分配布局在电脑上的单测，以及开发板上的读数与验证记录。校验规则见 [design.md](design.md)。

这些函数不写日志，也不建堆。开发板上的实收参数与读数见"开发板实测"一节。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-BIND-DHEAP (rules)` 与 `D12-BIND-DHEAP (object)` 为 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| 32 位单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x86 -Test -Suites d3d12-bind -Src <mesa 工作树> -BuildDir <x86 构建目录>` | 末行 `meson test 退出码 0（…）`。GPU 句柄的截断只在 32 位构建里出现，x64 上的单测查不出 |

单测直接包含 `d3d12_descriptor_heap_rules.h`，不建适配器、不建设备、不建堆。头文件不写日志。用例核对返回值、原因串与 `HRESULT`。

## 单测的用例

`tests/d3d12_descriptor_heap_rules_test.c` 按下面的分组核对。

| 分组 | 覆盖的内容 |
|---|---|
| 常量与增量 | 记录 64 字节、三段偏移相加为 64、四类增量都是 64、类型 4 与 `0xFFFFFFFF` 的增量为 0；四套套号（第 3 套的套号宏一并定义在 `d3d12_bind_layout.h`，堆校验断言的是前三套）；辅助数组宏；上限 1000000 与 4080 |
| 收下的取值 | `Type` 取 0～3；`Flags` 取 0、1，以及 CBV/SRV/UAV 与采样器的 2、3；`NodeMask` 取 0、1；`NumDescriptors` 取 1、2048、2049、4080、4081、1000000、1000001、`UINT_MAX`。着色器可见的视图堆收到 1000000，采样器堆收到 4080。CPU 侧堆收到更大的个数。对象头为 0、8、16、32，以及与 64 字节记录相加后等于 `SIZE_MAX` 的值 |
| 拒绝的取值 | 描述指针为空；`Type` 取 4 与 `0xFFFFFFFF`；`Flags` 取 4 与 `0x80000000`；RTV、DSV 的 `Flags` 取 2 与 3；`NumDescriptors` 取 0；着色器可见视图堆取 1000001 与 `UINT_MAX`；着色器可见采样器堆取 4081、1000000、1000001；`NodeMask` 取 2。每条核对原因串与 `HRESULT`。多项同时不合法时按 design.md 的次序报告第一项 |
| 64 位溢出 | 个数乘 64 的边界：`UINT64_MAX / 64` 收下，再加 1 放不下。对象头为 `UINT64_MAX` 或 `UINT64_MAX - 63` 时返回 `E_OUTOFMEMORY`。和等于 `SIZE_MAX` 时收下 |
| GPU 分配 | 视图堆个数取 1、3、2049、1000000 与 `UINT64_MAX / 64`，三段偏移与字节数逐项核对，分配不小于个数乘 64。采样器堆个数取 1、3、2048、4080 与同一上限，尾段字节数为 0。CPU 侧、RTV、DSV 的分配为 0。个数大到 64 位乘法放不下时返回 `E_OUTOFMEMORY`，并且不改调用方的布局结构 |
| 句柄 | 起点取 `0x10000` 与开发板实测的地址堆起点 `0x102000000`。下标取 0、1、末项；越过末尾、未按 64 对齐、小于起点、起点为 0、个数为 0 都越界。起点为 `UINT64_MAX - 63` 时，下标不因末端超出 64 位而变成 0 |
| GPU 句柄的 DDI 形式 | 开发板实测的两块堆（探针 `-tex` 的 `tex_minlod`）：序号 1 的 12 条视图堆起点是 `0x100000000`，序号 2 的 2 条采样器堆起点是 `0x200000000`，`ptr` 是 8 字节，序号 0 的句柄是 0。探针四轮的表句柄（视图堆第 r×3 条与第 r×3+2 条，采样器堆第 0、0、1、1 条）都换回原下标；x86 上曾截出的起点 0 在两块堆里都换不出 |
| 所属堆地址 | 写入 `0x0123456789ABCDEF` 与 0。56～63 字节是这个值，0～55 字节保持原样。空指针读出 0 |

## 堆对象的用例

`tests/d3d12_descriptor_heap_test.c` 经 `d3d12_ddi_area_descriptors` 调用六个入口。设备用假后端与假运行时建出。着色器可见堆打开可写映射：缺省哨兵只有一个字节，整块清零会越过它。

| 分组 | 覆盖的内容 |
|---|---|
| 填表 | 六个入口非空。两个拷贝入口已经装上。常量缓冲视图、着色器资源视图、无序访问视图、渲染目标视图、深度模板视图与采样器已经装上。对象类型 `D3D12DDI_HT_DESCRIPTOR_HEAP` 为 24 |
| 增量与求大小 | 类型 0～3 的增量为 64，类型 4 与 `0xFFFFFFFF` 为 0。`Type` 取 0～3、4 与 `0xFFFFFFFF`；`Flags` 取 0、1、2、3、4；`NodeMask` 取 0、1、2；`NumDescriptors` 取 0、1、2048、2049、4080、4081、1000000、1000001、`UINT_MAX`。合法组合的私有字节数非 0，其余为 0 |
| CPU 侧日志 | 同一台设备上，第一块 CPU 侧堆写建立行。详细开关关闭时，第二块不再写。详细开关打开时，第二块也写 |
| CPU 侧日志与设备 | 拆掉设备、在同一块内存上重建：第一块 CPU 侧堆的建立行与销毁行各写一次关键行，第二块只在详细开关下写 |
| 拒绝的原因键 | 原因键按规则头给的类别：`Type=4` 与 `Type=4294967295` 两次拒绝只写第一次（`is not 0, 1, 2 or 3` 一行） |
| 拒绝建立 | 类型 4 与 `0xFFFFFFFF`、`Flags` 为 4、着色器可见的 RTV 与 DSV、个数 0、`NodeMask` 为 2、视图堆 1000001、采样器堆 4081、空描述、空私有内存。返回 `E_INVALIDARG`，不调用核心层分配 |
| 四类与两种可见性 | 四类各以 `Flags` 0 与 1 建拆。CBV/SRV/UAV 与采样器再以 `Flags` 2 与 3 建拆。CPU 侧堆的 GPU 起点为 0，没有内嵌堆 |
| 内嵌堆与映射次序 | 内存池 `L0`、`WRITE_COMBINE`、`D3D12DDI_HEAP_FLAG_BUFFERS`、对齐 0、两个节点掩码为 1。调用次序是导入、映射，销毁时是解除映射、释放。外部描述符集的建立在映射之后，拆在解除映射之前。两块堆同时存在时，GPU 句柄区间不重叠。分配句柄从 `0x40000740` 起递增 |
| 外部描述符集 | 着色器可见的 CBV/SRV/UAV 堆：建集合的次序是第 0 套、第 2 套，拆的次序相反，并且早于解除映射。第 0 套的 GPU 地址是堆的 GPU 起点，个数是描述符个数。第 2 套的 GPU 地址是尾部存储缓冲描述符的地址，个数是 1。这条描述符里的缓冲地址是辅助数组的 GPU 起点，字节数是堆的描述符个数乘 32。采样器堆只建第 1 套。CPU 侧堆不建集合。建成行的 `descriptor sets` 分别是 2、1。CPU 侧堆的三个指针都是空 |
| 集合建立失败 | 第 1 次建立注入 `E_OUTOFMEMORY`，以及第 2 次建立注入 `E_FAIL`。返回注入的 `HRESULT`。已建成的集合被拆掉。分配管理权为假时，核心层分配与释放次数相等，分配计数回到基线 |
| 写入 | CBV/SRV/UAV 堆的 CPU 记录、硬件描述符与辅助数组逐字节一致，辅助数组的后 8 字节为 0。采样器堆的保留区保持原字节。CPU 侧堆仅改记录 |
| 视图参数 | 4 条的参数建完都是空视图。第 2 条写入一条类型化 UAV 的六项后，第 1、3 条仍是空视图。写记录与写参数各不改对方的字节。写空参数把六项清 0。越界下标读写都失败。由 CPU 句柄取参数得到堆、下标与六项；类型不符、句柄为 0、下标越界都返回空。拆完之后读写都失败。私有字节数按每多一条 64 + 16 增长 |
| 导入失败 | 核心层分配与释放各 1 次，分配计数回到基线，没有 `memory:free` |
| 映射失败 | 分配管理权为假时，分配与释放次数相等。缺省（kmod 持有）时不调用 `pfnDeallocateCb`，仍有一次 `memory:free`，分配计数回到基线 |
| 两个线程 | 两个线程各建拆 20 块 CPU 侧堆。分配计数回到基线 |
| 句柄开关 | 递增开关关闭时，两块着色器可见堆的分配句柄都是 `0x40000740` |
| 开发板的私有内存 | 按开发板实测的三块堆核对私有字节数、记录区相对对象起点的偏移、最后一条记录的所属堆与块内最后一个字节，再按 CPU 句柄换下标。对象头里有指针，两种宽度各用本宽度进程的实测：64 位是 1 条与 3 条的着色器可见视图堆（偏移 0x1F0）和 3 条的 RTV 堆（偏移 0xB0）；32 位是 `-tex` 的 12 条与 13 条着色器可见视图堆（偏移 0x190）和 5 条的 RTV 堆（偏移 0x90）。字节数是偏移加个数 × 80 |
| 开发板的 GPU 起点 | 设备重建后按开发板实测建两块堆：视图堆 12 条、`Flags` 0x3、`NodeMask` 1，采样器堆 2 条、`Flags` 0x3、`NodeMask` 1。建堆行是 `gpu handle 0x100000000 (serial 1)` 与 `gpu handle 0x200000000 (serial 2)`；`pfnGetGPUDescriptorHandleForHeapStart` 交出的起点与这两个值相同，起点与第 11 条、采样器堆第 1 条换回原下标，起点 0 不属于任何一块。改动前的 32 位构建在这里交出 0 |

- `Type`、`Flags`、`NodeMask`、`NumDescriptors` 按头文件的取值与未定取值输入，见上表。开发板实测的取值：`NodeMask` 都是 1；CPU 侧堆的 `Flags` 是 0x1，着色器可见堆是 0x3；着色器可见视图堆的个数是 1、16 与 1000000，着色器可见采样器堆是 1、2048 与 2049；CPU 侧堆的个数是 1、16 与 4096。个数 16 与 4096 不在上表的输入里，其余取值都在。这两个个数落在上表已输入的取值之间（16 在 1 与 2048 之间，4096 在 2049 与 1000000 之间），按同一条规则收下。
- 1000000 与 4080 是能力 1082 的现值（`views=1000000`、`samplers=4080`），也是 `d3d12_bind_layout.h` 的 `D3D12_BIND_MAX_SHADER_VISIBLE_VIEWS` 与 `D3D12_BIND_MAX_SHADER_VISIBLE_SAMPLERS`。1082 的回答直接引用这两个常量。

## 驻留

驻留用例在 `tests/d3d12_residency_test.c`，随 `D12-MEM-RES (object)` 运行。设备、假后端与假运行时的分配句柄与驻留单测共用。分配句柄缺省从 `0x40000740` 起按调用次序递增。三块内存堆占掉前三个句柄，着色器可见描述符堆的内嵌堆是 `0x40000743`。

| 分组 | 覆盖的内容 |
|---|---|
| 只有描述符堆 | 着色器可见的 CBV/SRV/UAV 堆：驻留与逐出各交 1 个分配 `0x40000743`；让出与收回不调核心层，收回的 `pDiscarded` 为 `FALSE`。本设备第一次让出写 `descriptor heap <地址> is not offered (it stays mapped for descriptor writes)`，同一台设备再让出不再写这行。CPU 侧 CBV/SRV/UAV、RTV、DSV 三个对象一批：四个入口都不调核心层 |
| 与堆混排 | 着色器可见堆在前、普通堆在后。驻留与逐出交 `0x40000743` 与 `0x40000740`。让出与收回只交 `0x40000740`。收回时描述符堆的 `pDiscarded` 为 `FALSE`，普通堆为 `TRUE` |
| 与缓冲资源混排 | 着色器可见堆在前、缓冲资源在后。驻留与逐出交 `0x40000743` 与资源所在堆的 `0x40000741`。让出与收回只交 `0x40000741` |
| CPU 侧与着色器可见混排 | 驻留与逐出只交着色器可见堆的 `0x40000743`。让出与收回不调核心层，两个对象的 `pDiscarded` 都是 `FALSE` |
| 去重 | 着色器可见堆与它的内嵌内存堆一起列出，驻留只交一次 `0x40000743` |
| 1082 | `MaxSamplerDescriptorHeapSize` 等于 `D3D12_BIND_MAX_SHADER_VISIBLE_SAMPLERS`（4080），`MaxSamplerDescriptorHeapSizeWithStaticSamplers` 等于 `D3D12_BIND_MAX_SHADER_VISIBLE_SAMPLERS_WITH_STATIC`（2048），`MaxViewDescriptorHeapSize` 等于 `D3D12_BIND_MAX_SHADER_VISIBLE_VIEWS`（1000000） |
- GPU 句柄用开发板实测的地址堆起点 `0x102000000` 作为换算起点。这个数不是一块描述符堆的 GPU 地址。

## 开发板实测

运行条件：两个架构（ARM64、x64），`RK_D3D12=1`，缺省等级（当时驱动缺省报核心级）与 `RK_D3D12_LEVEL=11_0` 各运行一次；ARM64 另设 `RK_D3D12_VERBOSE=1` 各再运行一次。

### 建设备期间

- `d3d12probe -device` 的缺省、`generic`、`11_0` 三种等级：建设备期间运行时不建描述符堆，驱动日志没有 `pfnCreateDescriptorHeap` 行。
- 本模块的入口在建设备期间只调到驻留一项：每台设备以 `NumObjects=0` 调一次 `pfnMakeResident`。原文：`pfnMakeResident: NumObjects=0 map to 0 allocations (...), nothing is passed to the core layer, *pPagingFenceValue=0 and WaitMask=0`。
- 建设备时建出四个内部描述符集布局：`4 descriptor set layouts (heap 1000000 variable descriptors, samplers 4080, offset buffer 1, static samplers 2032)`。
- 能力 1082 的回答：`answer=samplers=4080 static_samplers=2048 views=1000000`。

### 两种拒绝

- 运行时先拒绝：`d3d12probe -bind` 的 `bind_heaps` 建着色器可见视图堆 1000001 个、着色器可见 RTV 堆与 DSV 堆，两个架构、两种等级都是 `hr=0x80070057`。驱动日志没有这几块堆的建堆行，也没有 `descriptor heap:` 开头的原因行，即驱动没有收到调用。缺省等级（当时驱动缺省报核心级）建出的是核心级设备，运行时另把采样器堆与 CPU 侧的 RTV、DSV 堆一并拒绝（探针打印 `reason=core_level`）。
- 驱动拒绝：着色器可见采样器堆超过 4080 个时，驱动回 `E_INVALIDARG` 并写 `descriptor heap: Type=SAMPLER, NumDescriptors=<值> exceeds 4080`（见 [design.md](design.md) 的校验次序）。探针的采样器堆最多 2049 个，低于上限，开发板上不触发这一条；由单测 `D12-BIND-DHEAP (rules)` 与 `D12-BIND-DHEAP (object)` 的 4081 用例核对。
- `11_0` 下 2049 个描述符的着色器可见采样器堆建成：`pfnCreateDescriptorHeap: descriptor heap … created: type SAMPLER, 2049 descriptors, flags 0x3, node mask 0x1, increment 64, …, descriptor sets 1, …`。

### x86 进程里的 GPU 起点

`d3d12probe -tex` 的 `tex_minlod`，x86 与 x64 各运行一次，详细日志打开。两次的建堆行相同：12 条的视图堆是 `type CBV_SRV_UAV, 12 descriptors, flags 0x3, node mask 0x1, … gpu handle 0x100000000 (serial 1)`，2 条的采样器堆是 `type SAMPLER, 2 descriptors, flags 0x3, node mask 0x1, … gpu handle 0x200000000 (serial 2)`。

- x86 的上传行：`d3d12_root_apply_compute: root state … parameter 0: CBV_SRV_UAV table handle 0x0 heap … gpu start 0x0 descriptors 12, offset written as 0, upload continues`。`gpu start` 就是 `pfnGetGPUDescriptorHandleForHeapStart` 交出的值，序号 1 的堆交出 0，说明起点在交出时被截成了低 32 位。四轮派发的 `dispatch rate learned` 行推常量散列（`pc=`）四轮相同，四个视图读回全为 `0x00000000`。
- x64 的同一运行没有上传行，四轮的推常量散列各不相同，读回与期望相同。
- 结论：GPU 起点经 `SIZE_T` 交出，32 位构建截掉了序号。现在起点由 `d3d12_descriptor_gpu_handle` 按 64 位的 `ptr` 给出（[design.md](design.md) 的"两种句柄"），回归单测是上文的"GPU 句柄的 DDI 形式"与"开发板的 GPU 起点"两组。

### `bind_loop` 的句柄与私有字节

ARM64，`RK_D3D12_VERBOSE=1`。`shader_view` 一行反复建拆 20 块 1000000 个描述符的着色器可见视图堆；`cpu` 一行反复建拆 200 块 4096 个描述符的 CPU 侧堆。只记录，不作判据。

| 等级 | 适配器 | 种类 | 句柄（前→后） | 私有字节（前→后） | 私有字节差 |
|---|---|---|---|---|---|
| 缺省 | a1 | `shader_view` | 182→182 | 78548992→78372864 | −176128 |
| 缺省 | a1 | `cpu` | 182→182 | 78372864→78372864 | 0 |
| 缺省 | a2 | `shader_view` | 182→182 | 142778368→142553088 | −225280 |
| 缺省 | a2 | `cpu` | 182→182 | 142553088→142553088 | 0 |
| `11_0` | a1 | `shader_view` | 182→182 | 79040512→78594048 | −446464 |
| `11_0` | a1 | `cpu` | 182→182 | 78594048→78917632 | +323584 |
| `11_0` | a2 | `shader_view` | 182→182 | 143233024→142749696 | −483328 |
| `11_0` | a2 | `cpu` | 182→182 | 142749696→78946304 | −63803392 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-10 | 30.0.1110.1831 | 两个架构 `RK_D3D12=1 d3d12probe -device`（ARM64 另开详细日志一次）：运行时建设备时调到的描述符入口只有取描述符大小一项，原先排在建命令池之前的这一项桩行已没有（实现只在拒绝时写行）；建设备时建出三个内部描述符集布局（`heap 1000000 variable descriptors, samplers 2048, offset buffer 1`）。本模块的入口都没有桩行。建设备仍在建命令池的桩处结束（`hr=0x887a0005`），四次销毁设备后五类未释放计数都是 0，内核日志 E 0。设备建不成，`-bind` 与 `-devloop 50` 未运行 |
| 2026-11-17 | 30.0.1117.130 | 两个架构 `RK_D3D12=1 d3d12probe -device`：缺省与 `11_0` 等级下两个适配器的核心级与通用级设备都建成（`hr=0x00000000`），`generic` 等级下通用级设备建成、核心级设备 `hr=0x887a0004`；建设备期间不建描述符堆，只以 `NumObjects=0` 调一次 `pfnMakeResident`；内部描述符集布局为 `samplers 4080`、`static samplers 2032`。两个架构 `-bind` 缺省等级与 `11_0` 都是 `RESULT pass=10 fail=0 exit=0`；着色器可见视图堆 1000001 个与着色器可见 RTV、DSV 由运行时先拒绝（`hr=0x80070057`，驱动日志没有建堆行）；`11_0` 下 2049 个描述符的采样器堆建成。读数见"开发板实测"一节 |
| 2026-12-05 | 30.0.1205.1608 | x86 `RK_D3D12=1 d3d12probe -tex` 的 `tex_minlod` 四个视图读回 `0x00000000`，ARM64 与 x64 通过。上传行写出 `gpu start 0x0`：GPU 起点在 32 位构建里被截掉了序号（见"x86 进程里的 GPU 起点"）。起点改按 64 位的 `ptr` 给出，32 位与 64 位单测通过，开发板待下一个驱动包复测 |
