# 运行时对设备的调用

上级：[设备创建与销毁](README.md)。本文件写 Windows 的 D3D12 运行时（`D3D12Core.dll`，Windows 11 26100）在开发板上对本驱动**设备**的实际调用次序，是设备创建、销毁与能力回答顺序的实现依据。取值来自开发板上 `d3d12probe -device` 的输出与本驱动的日志（详细开关打开）。

## 核心级：建设备 → 查能力 → 取函数表 → 查节点映射 → 销毁设备

开关取 `RK_D3D12=1`（等级 `1_0_CORE`：当时驱动缺省报核心级；现在不设 `RK_D3D12_LEVEL` 时报逐项判定的最高等级，取 `RK_D3D12_LEVEL=core` 时等级同为 `1_0_CORE`）时，运行时每次 `D3D12CreateDevice` 重新调用 `OpenAdapter12`，建出设备后逐类查询能力，取完四张函数表，调节点映射，再查四类能力，然后销毁设备，最后调用 `CloseAdapter`。一次建设备里的调用如下：

| 次序 | 调用 | 入参 | 开发板实测时本驱动的回答 |
|---|---|---|---|
| 1 | `OpenAdapter12` | — | 放行后打开适配器，读一次私有信息 |
| 2 | `pfnGetCaps` | `Type=1074`（`D3D12DDICAPS_TYPE_0081_3DPIPELINESUPPORT1`），`DataSize=8` | `1_0_CORE (input 14)` |
| 3 | `pfnGetSupportedVersions` | `*puEntries=0`（取个数）、`*puEntries=1` | 1 个；`0x000C0050006E0000` |
| 4 | `pfnCreateDevice` | `Interface=0xC0050`，`Version=0x6E0000`，`Flags=0` | 建出设备，保存回调；运行时交下预留地址范围时按 64 KiB 取整、按地址堆裁剪、合并后逐条预留（这一次调用里运行时没有交下范围）；存活设备数加一 |
| 5 | `pfnGetCaps` | `Type=1006`，`DataSize=124` | `ResourceBindingTier=1 ResourceHeapTier=1` |
| 6～9 | `pfnGetCaps` | `Type=1077/1078/1079/1080`，`DataSize=4/16/8/4` | `unsupported (zeros)` |
| 10 | `pfnGetCaps` | `Type=1081`，`DataSize=4` | `ComputeOnlyCustomHeapSupported=TRUE` |
| 11 | `pfnGetCaps` | `Type=1013`，`DataSize=4` | `WorkGraphsTier=0` |
| 12 | `pfnGetCaps` | `Type=1087`，`DataSize=4` | `RecreateAtTier=1 (TIER_1)` |
| 13 | `pfnGetCaps` | `Type=1088`，`DataSize=4` | `ExecuteIndirectTier=10 (1_0)` |
| 14 | `pfnGetCaps` | `Type=1004`，`DataSize=64` | `MinPrecision=16_BIT TypedUAVLoad=TRUE WaveOps=FALSE wave_min=16 wave_max=16 lanes=64` |
| 15 | `pfnGetCaps` | `Type=1012`，`DataSize=16`，调用两次 | 先查询个数再取数组；`models=5_1,6_0 count=2` |
| 16 | `pfnGetOptionalDDITables` | `*puEntries=0`（取个数） | 0 张 |
| 17～20 | `pfnFillDDITable` | `TableType=0/1/2/27`，`TableSize=992/600/56/32` | 填出设备核心、命令列表、命令队列与扩展特性四张表 |
| 21 | 扩展特性 0096 的 `pfnGetSupportedExtendedFeatures` | 设备句柄 | `S_OK`，报着色器缓存一个特性（填完第 27 号表运行时立即调用） |
| 22 | `pfnGetCaps` | `Type=1005`，`DataSize=4` | `TileBasedDeferredRenderer=TRUE` |
| 23 | `pfnGetCaps` | `Type=1062`，`DataSize=4` | `SupportedQueueFlagsForGlobalRealtimeQueues=0` |
| 24 | `pfnGetCaps` | `Type=1067`，`DataSize=4` | `ComputeQueuesPer3DQueue=0` |
| 25 | 设备核心表的 `pfnQueryNodeMap` | 设备句柄；物理适配器个数与映射数组由运行时给 | 真函数：把数组写满，1 个物理适配器映射到节点 0（数组没有被写出时，运行时读到的是未初始化的内存） |
| 26 | `pfnGetCaps` | `Type=1002`，`DataSize=20` | `UMA=TRUE IOCoherent=FALSE CacheCoherent=FALSE tiers=0` |
| 27 | `pfnGetCaps` | `Type=1003`，`DataSize=20` | `subcaps=0 flags=0` |
| 28 | `pfnGetCaps` | `Type=1059`，`DataSize=4` | `queue_flags=0` |
| 29 | `pfnGetCaps` | `Type=1082`，`DataSize=16` | `samplers=4080 static_samplers=2048 views=1000000 samples_no_out=0`（回答全 0 与所报的绑定层级矛盾，采样器堆上限另受 `11_0` 的核对约束，见[能力回答的设计](../caps/design.md)） |
| 30 | `pfnDestroyDevice` | 设备句柄 | 释放设备对象与保留地址范围，存活设备数减一 |
| 31 | `CloseAdapter` | — | 写关闭行（含存活设备数）并释放；放掉的是最后一个引用、第 30 步之后已没有存活设备，先写计数汇总再写释放行（汇总改到最后一次放引用时写，见[适配器的设计](../adapter/design.md)的 `CloseAdapter` 一节） |

- 表的第 4 列是开发板取得这份序列时本驱动写出的回答，不随代码更新；第 4 行另写了现行的预留做法。现行的回答以[能力回答的参考](../caps/reference.md)、[版本协商](../versions/design.md)与[函数表与未实现项的设计](../ddi-tables/design.md)为准：例如版本档表现有 0110～0118 九档，扩展特性的查询缺省报着色器缓存与渲染通道两个特性。
- 1082 回答全 0 且节点映射不写输出的运行里，运行时走完取表之后的全部查询才销毁设备，`D3D12CreateDevice` 返回 `hr=0x887A0020`；拒绝发生在收集完能力之后 `开发板实测`、`[推断]`。这两个问题点现在都已改掉（节点映射写成真函数、1082 报绑定层级 1 的最低值）；改掉之后的现象与分岔见下面"x64 比 ARM64 更早销毁设备"。
- 一个进程里建设备 4 次、销毁 4 次，最后一行的 `live=0`；每次建设备的调用次序与入参相同，适配器对象每次重新打开。
- 只设 `RK_D3D12_COMPUTE_ONLY=1`（等级仍为核心级）时，次序与入参与上表相同。

## 只计算加通用级：多一次格式支持

开关取 `RK_D3D12_COMPUTE_ONLY=1` 与 `RK_D3D12_LEVEL=generic`（等级 `1_0_GENERIC`）时，运行时的调用与核心级一路相同，两处不同：

- 建设备之前不查 1004（第 14 步整段没有），能力查询到 1088 为止；建设备之后从第 16 步起与核心级相同。
- 第 22 步（1005）之后、第 23 步（1062）之前，运行时多调一次设备核心表的 `pfnCheckFormatSupport`。开发板实测那一轮本驱动的桩写出 0（不支持任何格式）；桩不写输出时，运行时读到的支持位是未初始化的内存。现在这一项由 textures 区装的格式能力实现回答，见[格式表与格式能力](../../textures/formats/README.md)。

`fl=1_0_generic` 的 `D3D12CreateDevice` 在第 27 号表填出的运行里为 `hr=0x887A0020`（第 27 号表被拒的运行里为 `0x80004001`）。

## x64 与 ARM64 的停止点不同

同一条命令 `d3d12probe -device`、同一个驱动包，两个架构的实体在同一处失败，但停止的位置不同。ARM64 第一次建设备查完 1002、1003、1059、1082 之后调设备核心表的根签名两个桩，`D3D12CreateDevice` 返回 `hr=0x887A0005`；同一个进程里其余三次建设备也查完这四类，走到 1082 就 `pfnDestroyDevice`，不再调这两个桩。x64 四次都查到 1002 就销毁设备，返回 `hr=0x887A0020`，既没有 1003、1059、1082，也没有根签名的两个桩 `开发板实测`。到 1002 为止（含每类能力的详细行）两个架构的调用次序、入参与本驱动的每一句回答逐字相同 `开发板实测`。

按开发板判据"x64 走到与 ARM64 相同的位置，即调根签名的桩"比较时，参照的是 ARM64 的第一次建设备；ARM64 的其余三次不调这两个桩，不能当作参照。

本驱动一侧已排除的疑点：

| 疑点 | 核对方法 | 结论 |
|---|---|---|
| 两个架构的结构体大小或字段偏移不同 | `src/panfrost/d3d12/tests/` 的 `d3d12_layout_probe.c` 与 `d3d12_layout_assert.h`：同一份 WDK 头按 `x86_64-pc-windows-msvc` 与 `aarch64-pc-windows-msvc` 各编一次，35 个结构的 `sizeof` 与 17 项 `offsetof` 共 52 条静态断言两次都要过（32 位一支另按 i686 编出并运行，见同一节），命令见[构建与装载的测试](../build-load/testing.md) | 两次都过，两个架构逐项相同 `编译电脑实测`；开发板上 1002 之前运行时给的 15 类能力（1074、1006、1077～1081、1013、1087、1088、1004、1012、1005、1062、1067）连同 1002 本身共 16 个 `DataSize`，两个架构逐项相同且逐项被收下（没有 `E_INVALIDARG` 行）`开发板实测` |
| x64 实体的函数表有差别 | 开发板上日志的 `TableSize`；四张表由同一组展开宏生成，`src/panfrost/d3d12/` 里没有按架构或按指针宽度的条件编译 | 992、600、56、32 两个架构相同，四张表结构的 `sizeof` 也相同 `开发板实测`、`编译电脑实测`；两个实体导出同一个 `OpenAdapter12` |
| 节点映射没有写输出 | 节点映射已写成真函数，日志为 `pfnQueryNodeMap: … NumPhysicalAdapters=1, one node: map[0]=0` | 写成真函数之后仍然分岔，"运行时读了桩没写的内存"不能解释 x64 的停止点 `开发板实测` |
| 某一类能力回答的取值 | 1082 的三个堆上限、节点映射与格式支持的输出都已核对 | 这些类不是原因；原因是 1002 的 `IOCoherent`，见下面的根因 `开发板实测` |

剩下的证据在探针的 `D12P-CREATE` 行：`loaded=` 列出这一次建设备期间新装载的模块，四次建设备各有一行。第一次建设备 ARM64 比 x64 多六个：`dxilconv.dll`、`USERENV.dll`、`D3DSCache.dll`、`windows.storage.dll`、`SHCORE.dll`、`shlwapi.dll`（`dxilconv.dll` 在结束时又被卸掉）；其余三次 ARM64 只多 `dxilconv.dll`——ARM64 的 `loaded=` 是 `rk3588gpu_umd12.dll,dxilconv.dll`，x64 是 `rk3588gpu_umd12.dll`。第一次多出的这六个与 `d3d12probe -warp` 在 ARM64 上建出设备那一次的列表完全相同，也不在本驱动的导入表里（`dumpbin /imports` 只有 `KERNEL32.dll` 与运行库，两个实体都只导出 `OpenAdapter12`）——本驱动到 1002 为止没有申请过着色器，它们是运行时自己的着色器转换与缓存组件 `编译电脑实测`、`开发板实测`。x64 四次都没有装载其中任何一个，且 1002 的回答写出之后到 `pfnDestroyDevice` 之间没有对本驱动的任何调用，说明运行时退出的是它自己的建设备阶段 `[推断]`。时间上也相符：四次建设备在 1002 的回答与 `pfnDestroyDevice` 之间，ARM64 各花 47、8、19、16 ms，x64 各花 3、0、0、14 ms（末一次的 14 ms 含进程收尾），x64 这一段没有做装载 `开发板实测`。

`hr=0x887A0020`（`DXGI_ERROR_DRIVER_INTERNAL_ERROR`）是运行时"核对不成立、被拒的设备直接销毁、不建任何对象"的结果码，见[D3D 运行时的行为](../../../external/d3d-runtime/README.md)。两个架构的日志里都没有本驱动返回失败值的行 `开发板实测`。

## 根因：x86/amd64 版运行时对 1002 的 IOCoherent 核对

分岔点在 1002 的回答被运行时收下之后的内部核对上，证据有三路：

1. x64 版 `D3D12Core.dll` 的反汇编（电脑上 10.0.26100.9549，与开发板上同为 26100 系）里，第二段能力查询的代码先经设备对象取回 1002 的回答（不发新的驱动调用，开发板上 1002 每次建设备只回答一次），随后立即核对 `IOCoherent` 这一位：为假时写一条校验信息、按 `0x887A0020` 终止建设备，设备由调用方销毁，1003 及其后的查询一次也不发生。停止点、返回码与"1002 之后没有驱动调用"三项都与开发板上 x64 的现场吻合 `编译电脑实测`、`开发板实测`。
2. 校验信息原文写明这是 x86/amd64 的要求：`Driver set D3D12DDICAPS_MEMORY_ARCHITECTURE::IOCoherent FALSE on an x86 or amd64 system. PCIe support IOCoherence, and the hardware must use it. UMA systems must set TRUE, to avoid the runtime flushing the CPU cache manually.` `编译电脑实测`。
3. 同一个假回答，ARM64 版运行时收下并继续查 1003，x64 版运行时拒——这条核对只在 x86/amd64 的运行时里生效 `开发板实测`。WARP 的 x64 实体（`d3d10warp.dll` 反汇编）对 1002 回答 `UMA`、`IOCoherent`、`CacheCoherent` 三项全真，从核对前通过，与"x64 的 WARP 能建出设备"相符 `编译电脑实测`。

本驱动的假回答出自硬件：`GPU_COHERENCY_PROTOCOL` 为 31（NONE），GPU 页表遍历不与 CPU 侦听（依据见[能力回答的设计](../caps/design.md)的 1002 一节）。arm64 实体保持开发板上的实测回答（假，运行时自己冲缓存）；x86/amd64 实体报真以满足运行时的核对，回答函数写一行原因（对象、取值、原因与硬件实测，见[能力回答的参考](../caps/reference.md)的日志行表）。运行时在 x86/amd64 上不冲 CPU 缓存，这块硬件需要的缓存维护归本驱动的内存与同步路径实现时核对（`D12-MEM`、`D12-QUE`）。

## 约束与未核实

- 1012 的列表必须包含 5.1：运行时缺 5.1 时以 `0x887A0020` 终止建设备。实现从 5.1 逐档列到按着色器模型判定出的最高一档；诊断开关 `RK_D3D12_SM_MAX` 只向下截断最高一档，见[着色器模型报告的参考](../../sm6/sm-caps/reference.md#1012%20的列表)。
- x64 进程的 1002 回答与 1003 之后的调用次序尚未上板核对；核对项是 1002 回答行 `UMA=TRUE IOCoherent=TRUE CacheCoherent=FALSE tiers=0`、它前面一行 `IOCoherent=TRUE on the x86/amd64 entity` 的原因，以及随后出现的 1003、1059、1082 与根签名两个桩。
- x64 的 WARP 能建出设备（`hr=0x00000000`），症结在本驱动一侧，根因见上一节。

## 结论

- 运行时在建设备之后、销毁设备之前依次做三件事：查能力（两段：1006～1012 与 1005～1082，中间夹着取表与节点映射）、取四张函数表、调节点映射。设备对象在这整段时间内有效；`pfnDestroyDevice` 在 1082 之后（x64 上运行时提前退出，见上一节）。
- 填表在建设备之后：第 17～20 步在第 4 步之后，设备创建时适配器还没有填过表。
- 取表之后唯一没有实现的设备核心表调用是 `pfnQueryNodeMap`（通用级另有 `pfnCheckFormatSupport`）；两者不写输出时，运行时读到的都是未初始化的内存。本驱动把输出写满：节点映射按真函数写节点 0 与 `HIDE_NODE`，见[函数表与未实现项的设计](../ddi-tables/design.md)的"有确定答复的查询"；格式支持由 textures 区装的实现回答，见同一文件的"pfnCheckFormatSupport 与 pfnCheckMultisampleQualityLevels：textures 区装实现"。
- 取表之后回答为 0 的几类（1003、1059、1062、1067，以及 1082 的三个堆上限）逐字段核查后只有 1082 的三个堆上限与所报的绑定层级矛盾，改为层级 1 要求的最低值；核查与依据见[能力回答的设计](../caps/design.md)的"取表之后查询的六类逐字段核查"。
- x64 的停止点在 1002 的 `IOCoherent` 一位上：x86/amd64 版运行时拒假，ARM64 版运行时收假，根因见上一节。

## 对设备模块的要求

- 设备对象在 `pfnCreateDevice` 与 `pfnDestroyDevice` 之间有效；运行时在这两条路径上都在取表、节点映射与两段能力查询之后才调用 `pfnDestroyDevice`。
- 同一进程里适配器对象不唯一，设备对象也不假设只有一个；每个进程的建设备与销毁次数相同。
- 设备核心表的 `pfnQueryNodeMap` 与 `pfnCheckFormatSupport` 在建设备过程中被调用，两者都必须写出运行时给的输出缓冲；其余未实现的项到目前为止没有被调用。
- 能力回答的逐类取值见[能力回答的参考](../caps/reference.md)；两条路径在 1004 处分岔，见[能力回答的平台实测](../caps/platform.md)。
- 两个架构的实体对同一段 `pData` 用同一套结构解释：同一个结构的 `sizeof` 与字段位移不许出现按架构的差别，运行时给的 `DataSize` 必须逐项收下。核对方法见上一节的表。
