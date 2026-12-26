# 适配器入口的设计

本文件写 `OpenAdapter12` 的流程、适配器对象、私有信息的读取、按进程记的光追层级、适配器函数的实现与 `CloseAdapter`。日志行见 [reference.md](reference.md)。

## 概述

D3D12 运行时装载用户态驱动后，先调用导出 `OpenAdapter12`，取得驱动的适配器句柄与 8 个适配器函数 [SDK: um/d3d12umddi.h:2674-2694]。之后的版本协商、能力查询、填表与建设备都经这 8 个函数进行，见[加载与设备](../README.md#装载与建设备的次序)。

适配器对象 `struct d3d12_adapter` 是每次 `OpenAdapter12` 成功时在堆上分配的一块内存，句柄 `hAdapter.pDrvPrivate` 指向它；结构定义在 `d3d12_adapter.c`，对本模块外不透明（调用方只经句柄与函数表访问）。它保存：

| 字段 | 内容 | 来源 |
|---|---|---|
| 运行时句柄 | `hRTAdapter` | `D3D12DDIARG_OPENADAPTER` |
| 适配器回调 | `pAdapterCallbacks` 指向的表的副本 | 同上 |
| 私有信息的结果 | 回调的返回值、应答头的魔数与载荷长度、`rkgpu_version` 的副本 | `pfnQueryAdapterInfoCb` |
| 引用计数 | 运行时持有 1 个，每台存活的设备持有 1 个 | 本模块（见"适配器对象的生存期"） |
| 分配日志已注册 | 本对象注册过系统的分配日志 provider | 本模块（见"分配日志的注册与注销"） |
| 命令列表表的运行时表句柄 | `ddi.command_list[0..1]` | `pfnFillDDITable`（[函数表与未实现项](../ddi-tables/README.md)） |

- 本进程 exe 的文件名不存进适配器对象：开关与放行模块与日志模块的 open 行都经日志模块的 `d3d12_process_basename` 取（`GetModuleFileNameW` 换成 ANSI 代码页，`\` 与 `/` 都算分隔符，路径超过 `MAX_PATH` 按取不到处理）。
- 光追层级不存进适配器对象：打开适配器时计算一次，按进程记一份，见下文"按进程记的光追层级"。

## 适配器对象的生存期

运行时在每次 `D3D12CreateDevice` 结束时调用 `CloseAdapter`，此时设备仍然存活，应用随后建命令列表（[平台事实](platform.md)）。建命令列表要读适配器对象里的命令列表表句柄，因此适配器对象按引用计数释放：

| 时机 | 计数 |
|---|---|
| `OpenAdapter12` 成功 | 置 1（运行时的引用） |
| `pfnCreateDevice` 成功 | 加 1（设备的引用）；建设备失败时不加，运行时不会对失败的设备调 `pfnDestroyDevice` |
| `pfnCloseAdapter` | 减 1 |
| `pfnDestroyDevice` | 在 `d3d12_device_destroy` 之后减 1；适配器指针在销毁之前从设备对象里取出 |

- 减到 0 的一方：进程里存活设备数为 0 时先写计数汇总，再写一行释放行并释放对象（汇总的时机见下文 `CloseAdapter` 一节）。计数用 `InterlockedIncrement` 与 `InterlockedDecrement`：设备可能在别的线程上销毁。
- 减到 0 的一方在释放对象之前注销分配日志的 provider（见"分配日志的注册与注销"）。对象此后不再被访问。
- 加 1 发生在 `pfnCreateDevice` 之内，运行时那时还持有自己的引用，计数不会先减到 0。
- 引用由适配器函数管：直接调用 `d3d12_device_create` 与 `d3d12_device_destroy` 的单测不经过适配器函数，不增减计数。
- 微软示例驱动 `CosUmd12Adapter.cpp` 的 `CloseAdapter` 直接删除适配器对象，`CosUmd12CommandList.cpp` 建命令列表时仍经设备读适配器的表句柄；示例本身有同一隐患，本驱动不照搬 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12Adapter.cpp:71-78][参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12CommandList.cpp:22-27]。

## `OpenAdapter12` 的流程

1. 校验参数。`pOpenData`、`pOpenData->pAdapterCallbacks`、`pOpenData->pAdapterFuncs` 任一为空时，写一行错误行（写出为空的字段），返回 `E_INVALIDARG`。这一步在开关判定之前，不读开关、不访问回调表。
2. 调用开关判定。拒绝时返回 `E_FAIL`，日志由开关与放行模块写。
3. 分配适配器对象。分配失败时写一行错误行，返回 `E_OUTOFMEMORY`。
4. 读一次适配器私有信息（下一节）。读取失败时只写日志，继续打开。
5. 把这次私有信息里的 AFBC 报告打包写进本进程的一份（`d3d12_adapter_store_afbc`，见[可显示资源的参考](../../present/displayable/reference.md#内核的%20AFBC%20回答)）。
6. 读一次能力回答的开关（`d3d12_caps_read_switches`），把硬件事实与内核 VERSION 载荷的能力位存进快照，再按逐项判定的结果定下最终等级（`d3d12_caps_level_decide`）：写出三行判定行与最终行（见[功能等级 11_1 的设计](../feature-level-11-1/design.md)的"最终等级"）。
7. 按能力回答 1006 的 `RaytracingTier` 的同一判定计算光追层级，写进本进程的一份（见"按进程记的光追层级"）。
8. 读一次版本协商的上限开关（`RK_D3D12_DDI_MAX`），记进适配器对象（见[版本协商](../versions/README.md)）。
9. 读一次着色器注释的反汇编开关（`RK_D3D12_SHADER_ASM`），存进本进程的快照（[抓帧与回放的驱动支持](../../integration/capture-replay/design.md)的"反汇编开关"）。
10. 填写 8 个适配器函数，`pOpenData->hAdapter.pDrvPrivate` 指向适配器对象。
11. 写一行关键行：运行时句柄、私有信息的结果、驱动版本串、能力回答的两个实验开关（`RK_D3D12_LEVEL`、`RK_D3D12_COMPUTE_ONLY`）与反汇编开关的生效值、标记开关与内核能力位的合成判定（`markers=`）、1006 回答的光线追踪层级、最终等级。
12. 注册分配日志的 provider（见"分配日志的注册与注销"）。返回 `S_OK`。

- 第 1 步排在开关判定之前的原因：电脑上演练垫片装载时调用 `OpenAdapter12(NULL)`，实体必须返回与垫片自身失败值（`E_FAIL`）不同的 `E_INVALIDARG`，演练才能区分"实体已执行"与"垫片失败"。见[构建与装载](../build-load/design.md#D3D12%20垫片)。
- 运行时可能对同一适配器多次调用 `OpenAdapter12`，每次得到一个新的适配器对象 [推断]。适配器对象之间不共享可变状态。

## 适配器私有信息

- 经 `pfnQueryAdapterInfoCb` 读取，入参结构 `D3DDDICB_QUERYADAPTERINFO` 只有输出缓冲与长度 [SDK: um/d3dumddi.h:3399-3403][SDK: um/d3dumddi.h:4633-4640]。
- 输出缓冲为 20 字节的应答头 `RKG_QAI_PRIV_HDR` 加 168 字节载荷（152 字节的 `struct rkgpu_version` 与其后 16 字节的硬件事实 `struct rkgpu_adapter_hw`），共 188 字节，调用前清零。GPU 内核驱动按载荷空间回答：现行内核回 168 字节，只认 152 字节载荷的旧内核回 152 字节（见[适配器私有信息的参考](../../../kmd/uapi/adapter-private-info/reference.md)的长度表）。GPU 内核驱动在没有请求头时回答 `VERSION` 子类型，规则见[适配器私有信息的设计](../../../kmd/uapi/adapter-private-info/design.md)的"请求头从哪来"一节。
- 结构定义在主仓库的共享头 `driver/rk3588gpu_wddm.h` 与 `driver/rk3588gpu_uapi.h`，目录取 mesa 的构建选项 `rk3588gpu-driver-dir`（缺省为主仓库的 `driver/`）。
- 核对：回调返回成功、魔数为 `'QKGR'`（`0x514B4752`）、载荷长度为 152 或 168。任一不符时写一行说明（写出返回值、魔数与载荷长度），适配器仍然打开。
- 硬件事实：载荷 168 且 `flags` 带 `RKGPU_ADAPTER_HW_F_VALID` 时，从应答缓冲的偏移 172 按字节拷出 GPU 号与着色核掩码，存进适配器对象，能力回答按它们回答（见[能力回答的设计](../caps/design.md)的"1004 与 1006 的两项能力"）。载荷 152（旧内核）或 `flags` 没有有效位（设备尚未启动）时记作没有硬件事实，写一行原因。
- 用途：日志写出 GPU 内核驱动的名称、版本与硬件事实，便于对照驱动包。D3D12 运行时只为注册了本驱动的适配器装载本 DLL。因此核对失败不作为拒绝的理由。

## 按进程记的光追层级

`d3d12_adapter_rt_tier`（声明在 `d3d12_adapter.h`）返回适配器回答的光线追踪层级，取值同 `D3D12DDI_RAYTRACING_TIER`：0（不支持）或 11（层级 1.1）。它没有入参，读进程内的一份值，不读适配器对象。

| 项 | 内容 |
|---|---|
| 写入时机 | 每次 `OpenAdapter12` 在硬件事实存进能力回答的快照之后写一次，覆盖前一次的值 |
| 取值来源 | 能力回答 1006 的 `RaytracingTier` 所用的纯函数 `d3d12_caps_rt_for_adapter`（`d3d12_caps_rules.h`） |
| 输入 | 打开时读取的开关快照里的 PanVK 光追开关 `RK_VK_RT` 与硬件事实；与能力回答的输入是同一份 |
| 没有打开过适配器时 | 返回 0（不支持） |
| 不写入的打开 | 参数为空、被开关或名单拒绝、适配器对象分配失败的打开不改动这一值 |
| 读写方式 | 写用 `InterlockedExchange`，读用 `InterlockedCompareExchange`，不持锁 |
| 读取方 | 光追状态对象的校验与建立输入的转储（`d3d12_rt_state_object.c`） |

- 取值与运行时查询 1006 得到的回答相同：两处调用同一函数，输入同一份快照。合成规则见[能力回答的设计](../caps/design.md#1006%20的光线追踪层级)。
- 按进程记、不按适配器句柄读的原因：光追状态对象的建立入口只收到设备，读适配器对象要解引用设备上的适配器句柄。单测直接创建设备时，这个句柄是不可解引用的标识值（`0x55667788`），无法按句柄读取。因此，层级按进程记一份，真设备与单测设备经同一路径取值。
- 一份值足够的原因：一个进程里的适配器来自同一台机器，`RK_VK_RT` 是进程的环境变量，几个适配器计算得到的层级相同。几个线程同时打开适配器时，以最后一次写入为准。
- 同一做法：`d3d12_adapter_afbc_qai` 按进程记 GPU 内核驱动对 AFBC 扫描能力的报告，打包格式见[可显示资源的参考](../../present/displayable/reference.md#内核的%20AFBC%20回答)。
- 用途：光追状态对象的校验按这一层级决定管线配置子对象按 `D3D12DDI_RAYTRACING_PIPELINE_CONFIG_0054` 还是 `_0075` 读；建立输入的转储写出所用的层级。读法与依据见[光线追踪的设计](../../advanced/raytracing/design.md#关联从哪里取)中"管线配置读哪一版结构"一条。
- 单测：光追状态对象的单测（`tests/d3d12_rt_state_object_test.c`）在 `RK_VK_RT` 未设时打开两次适配器，私有信息一次取开发板实测的应答（架构号 10，有硬件事实），一次取只带版本头的旧应答（没有硬件事实），核对记下的层级分别为 12 与 0；适配器的单测（`tests/d3d12_adapter_test.c`）核对这两种打开的关键行分别带 ` rt=12` 与 ` rt=0`。

## 适配器函数的实现

适配器函数表必须 8 项都有函数，运行时不检查空指针 [推断]。8 个函数都已实现：六个由所属模块实现，本模块只做句柄检查或直接转交；其余两个（`pfnGetSupportedVersions`、`pfnCloseAdapter`）在本模块。

| 函数 | 实现的模块 | 本模块做的事 |
|---|---|---|
| `pfnCalcPrivateDeviceSize` | [设备创建与销毁](../device/README.md) | 转交 `d3d12_device_calc_private_size` |
| `pfnCreateDevice` | 设备创建与销毁 | 把 0003 签名的参数指针转成 0109 版，转交 `d3d12_device_create`；成功时适配器对象加一个引用 |
| `pfnCloseAdapter` | 本模块 | 写关闭行，放掉运行时的引用（最后一个引用、且没有存活设备时先写计数汇总） |
| `pfnGetSupportedVersions` | 本模块（[版本协商](../versions/README.md)） | 两次调用约定与报告的版本 |
| `pfnGetCaps` | [能力回答](../caps/README.md) | 句柄为空时写错误行，转交 `d3d12_caps_get` |
| `pfnGetOptionalDDITables` | [函数表与未实现项](../ddi-tables/README.md) | 转交 `d3d12_ddi_tables_get_optional` |
| `pfnFillDDITable` | 函数表与未实现项 | 句柄为空时写错误行，转交 `d3d12_ddi_tables_fill` |
| `pfnDestroyDevice` | [设备创建与销毁](../device/README.md) | 转交 `d3d12_device_destroy`，随后放掉设备持有的适配器引用 |

- `pfnCreateDevice` 的函数指针在 `D3D12DDI_ADAPTERFUNCS` 里是版本无关的 0003 签名 [SDK: um/d3d12umddi.h:2677]；协商到 0110 时运行时按 0109 版参数调用，0109 版只在尾部追加 `pReserveRanges` 与 `NumReserveRanges`，前缀一致 [SDK: um/d3d12umddi.h:13618-13636]。本模块把参数指针转成 0109 版交给设备模块；版本不是 0110 时设备模块先返回 `E_INVALIDARG`，不读尾部字段。按 0003 版参数调用时因此不会越界 [推断]。
- 入口参数为空的检查在所属模块：`pfnCalcPrivateDeviceSize` 的 `pArgs`、`pfnCreateDevice` 的各指针、`pfnCreateDevice` 与 `pfnDestroyDevice` 的设备句柄、`pfnGetCaps` 的 `pCaps`、`pfnGetOptionalDDITables` 的 `puEntries` 与 `pfnFillDDITable` 的 `pTable` 都有检查，写出的行见各模块的 `reference.md`。本模块只检查适配器句柄：`pfnGetCaps` 与 `pfnFillDDITable` 在转交前检查，`pfnCloseAdapter` 在关闭前检查。运行时按 DDI 约定不会传空 [推断]。
- 能力回答、填表与设备的日志行见[能力回答的参考](../caps/reference.md)、[函数表与未实现项的参考](../ddi-tables/reference.md)、[设备创建与销毁的参考](../device/reference.md)。

## `CloseAdapter`

1. 写一行关闭行：适配器地址、进程内存活的设备数（`live=`）与持有本适配器的设备数（`device references=`）。
2. 放掉运行时的引用，返回 `S_OK`。这是最后一个引用时写释放行并释放对象（进程里没有存活设备时先写计数汇总，见下）；否则对象留到最后一台设备销毁时释放。

- 计数汇总（日志模块的 `d3d12_log_summary`；一行装不下时拆成续行）由放掉适配器最后一个引用的一方写，条件是进程里已没有存活设备（`d3d12_device_live_count() == 0`），写在释放行之前。存活设备数在 `d3d12_device_destroy` 里先减，`pfnDestroyDevice` 之后才放适配器引用，设备一侧放最后一个引用时读到的已是减过的数。判定按适配器对象：同一进程开着几个适配器、都没有存活设备时，每个适配器放掉最后一个引用时各写一份全量汇总。
- 两种关闭次序都覆盖：先拆设备再关适配器时，汇总在 `CloseAdapter` 里写；设备存活时运行时先关适配器（上文"适配器对象的生存期"）时，汇总在最后一台设备拆完、`pfnDestroyDevice` 放掉最后一个引用时写，计数包含整段运行。
- 行首一律是 `summary CloseAdapter:`：`CloseAdapter` 是汇总的名字，不是写出的位置。原因：二十多份模块文档与开发板判据（`D12-LOAD-DDI` 的 `device.summary`）都按这个名字读适配器汇总，改名的代价远大于收益。
- 不在每次 `CloseAdapter` 都写的原因：游戏进程里运行时每建拆一台临时设备就关一次适配器，以前每次都把整张登记表重写一遍。文明 6 一局 20 次、条目从 17 涨到 206，共约 130 KB，占 1 MiB 缺省上限的八分之一。现在这一局只在头两次（还没有长期存活的设备）写；主设备一直不拆、它的适配器也不关时，后面没有汇总，读数靠 `d3d12_log_first_n` 的计数行（见[日志](../logging/README.md)）。

- 句柄为空时写一行错误行，返回 `E_INVALIDARG`。
- 存活设备数由[设备创建与销毁](../device/design.md#存活设备数)维护。关闭行里的两个数用于核对建拆是否配平。

## 分配日志的注册与注销

`OpenAdapter12` 的最后一步调一次 `pan_wddm_umdetw_register`。注册计数由 kmod 库按进程维护：

- 计数从 0 到 1 时 `EventRegister`，并写一行关键行，写出生效的计数。
- 同一进程再打开适配器只把计数加一，不写关键行。
- 最后一个适配器对象释放时调一次 `pan_wddm_umdetw_unregister`；计数回到 0 时 `EventUnregister`，详细开关打开时写一行注销行。

- 注册放在最后一步的原因：此前的失败都发生在注册之前，打开失败时不会留下已注册的计数；注册之后没有失败路径，不需要撤回。
- 注销由放掉最后一个引用的一方做：设备存活时 `CloseAdapter` 只放掉运行时的引用，适配器对象与 provider 都留到设备销毁。这样 provider 的注册与注销各只一次。
- 属主规则、放置资源的记录与销毁次序见[ETW 与标记的设计](../../integration/etw-markers/design.md)。

## 并发

- `OpenAdapter12` 与 `CloseAdapter` 只访问本次的适配器对象，不持锁；引用计数用 Interlocked 操作增减。日志模块自己加锁。
- 例外：`OpenAdapter12` 另写进程内的光追层级，用 Interlocked 操作写入，几个线程同时打开时以最后一次为准（见"按进程记的光追层级"）。
- 运行时对同一适配器的调用次序由运行时保证，本模块不另加锁 [推断]。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 空参数在开关判定之前返回 `E_INVALIDARG` | 当演练装载调用 `OpenAdapter12(NULL)` 时，需要一个与垫片失败值不同的返回值。因此参数校验排在最前 | 先判开关 | `umdfwd/shimcore.h` 的失败值 |
| 私有信息读取失败时仍然打开适配器 | 运行时只为本项目的适配器装载本 DLL；私有信息只用于日志 | 读取失败即拒绝 | `[推断]` |
| 适配器对象按引用计数释放，设备各持一个引用 | 运行时在设备存活时就关闭适配器，建命令列表仍要读适配器对象里的表句柄 | `CloseAdapter` 直接释放（示例驱动的做法，释放后读取）；建设备时把表句柄拷进设备（开发板实测填表在建设备之后，拷不到） | [平台事实](platform.md)、[设备的平台事实](../device/platform.md) |
| 适配器函数按所属模块转交，入口只做适配器句柄检查 | 校验、日志与状态都在所属模块，入口不重复实现；以后某个模块改实现时不动本模块 | 8 个函数全部实现在 `d3d12_adapter.c` | [加载与设备的次序](../README.md#装载与建设备的次序) |
| 光追层级按进程记一份，光追状态对象的校验不经适配器句柄读取 | 状态对象的建立入口只收到设备，单测设备上的适配器句柄是不可解引用的标识值；一个进程里几个适配器计算得到的层级相同 | 经设备上的适配器句柄读适配器对象（单测设备上无法解引用） | `d3d12_adapter_afbc_qai` 的同一做法；[光线追踪的设计](../../advanced/raytracing/design.md#关联从哪里取) |
