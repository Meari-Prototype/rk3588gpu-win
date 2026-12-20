# 设备创建与销毁的参考

上级：[设备创建与销毁](README.md)。流程与校验见 [design.md](design.md)。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `pfnCalcPrivateDeviceSize` | D3D12 运行时 | 入：适配器句柄、`D3D12DDIARG_CALCPRIVATEDEVICESIZE *`。返回设备对象的大小；`pArgs` 为空时返回 0 | 版本与标志不影响大小 |
| `pfnCreateDevice` | D3D12 运行时 | 入：适配器句柄、`D3D12DDIARG_CREATEDEVICE_0109 *`（经 0003 签名的函数指针传入）。返回 `S_OK`；校验失败 `E_INVALIDARG`；保留地址范围的副本或合并后的数组分配失败 `E_OUTOFMEMORY`；七步中某一步失败时返回该步折算的 `HRESULT`（内存不足 `E_OUTOFMEMORY`，其余 `E_FAIL`）；预留地址范围有一条占不住时 `E_INVALIDARG`；这一档没有编 PanVK 设备后端、内部设备没有报出 GPU 参数或架构没有编函数表时 `E_FAIL` | 设备对象建在 `hDrvDevice.pDrvPrivate` |
| `pfnDestroyDevice` | D3D12 运行时 | 入：设备句柄。无返回值 | 先销毁内部计算着色器、摘下保留资源残留的零页绑定，再按相反次序拆除内部绑定布局、逻辑设备、物理设备、实例、kmod 设备与其传输上下文；写 `allocations`、`contexts`、`sync objects`、`shaders`、`pipeline states` 五类未释放计数行；收尾后台处理与着色器缓存；释放保留地址范围的两个数组；存活设备数减一。逐条次序见 [design.md](design.md) 的"销毁流程" |

- 三个函数在 `D3D12DDI_ADAPTERFUNCS` 里的位置与签名见[适配器入口的参考](../adapter/reference.md)。
- 版本：`Interface` 与 `Version` 按[版本协商](../versions/design.md)的版本档表核对，表有 0110～0118 九档。开发板实测运行时传入接口号 `0xC0050`、构建号 `0x006E0000`（0110 档）[SDK: um/d3d12umddi.h:10148-10149、:13656-13657]。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCalcPrivateDeviceSize: invalid argument: pArgs is NULL, return 0` | 入参为空 | 只写第一次 |
| `pfnCalcPrivateDeviceSize: Interface=0x<8 位> Version=0x<8 位> is not in the reported version table, continuing, Flags=0x<8 位>` | 入参的版本不在版本档表里，仍回答大小 | 只写第一次 |
| `pfnCreateDevice: invalid argument: pArgs is NULL, return E_INVALIDARG (0x80070057)` | 参数结构为空 | 只写第一次 |
| `pfnCreateDevice: invalid argument: pArgs->hDrvDevice.pDrvPrivate is NULL, return E_INVALIDARG (0x80070057)` | 设备私有内存为空 | 只写第一次 |
| `pfnCreateDevice: invalid argument: Interface=0x<8 位> Version=0x<8 位> is not in the reported version table, return E_INVALIDARG (0x80070057)` | 版本不在版本档表里 | 只写第一次 |
| `pfnCreateDevice: invalid argument: pArgs->pKTCallbacks is NULL, return E_INVALIDARG (0x80070057)` | 内核回调表为空 | 只写第一次 |
| `pfnCreateDevice: invalid argument: pArgs->p12UMCallbacks_0062 is NULL, return E_INVALIDARG (0x80070057)` | 核心层回调表为空 | 只写第一次 |
| `pfnCreateDevice: invalid argument: pArgs->pReserveRanges is NULL but pArgs->NumReserveRanges=<条数>, return E_INVALIDARG (0x80070057)` | 保留范围条数大于 0 而数组为空 | 只写第一次 |
| `pfnCreateDevice: unknown flags 0x<8 位> (known 0x<8 位>), continuing` | 标志里有头文件之外的位，仍建设备 | 只写第一次 |
| `pfnCreateDevice: out of memory for <条数> reserve ranges (<字节数> bytes), return E_OUTOFMEMORY (0x8007000e)` | 保留地址范围的副本分配失败 | 只写第一次 |
| `pfnCreateDevice: out of memory for the <条数> merged reserve ranges (<字节数> bytes), return E_OUTOFMEMORY (0x8007000e)` | 合并后的数组分配失败；已分配的副本随即释放 | 只写第一次 |
| `pfnCreateDevice: reserve range[<序号>] StartAddress=0x<16 位> SizeInBytes=0x<16 位>` | 每条保留地址范围的起点与大小 | 每次建设备的每条 |
| `pfnCreateDevice: this build has no PanVK device backend, the kmod device and the internal PanVK devices cannot be created, return E_FAIL (0x80004005)` | 这一档没有编 PanVK 的设备后端 | 只写第一次 |
| `pfnCreateDevice: step <步号> of 7 (<步名>) failed (HRESULT 0x<8 位>), tearing down the <条数> built step(s) in reverse order: <步名，逗号分隔>` | 某一步失败：步号、步名、返回码与此前建成的步名；随后按相反次序拆除。步表的七项依次是 `kmod device`、`internal PanVK instance`、`internal physical device`、`internal logical device`、`reserved GPU address ranges`（预留）、`internal zero vertex buffer`、`internal binding layouts` | 每次失败 |
| `pfnCreateDevice: GPU id 0x<8 位> variant 0x<8 位>, compute core mask 0x<16 位>, L2 <片数> slice(s), <位数>-bit GPU addresses` | 建成之后的一行 GPU 参数：GPU 号、变体号、计算核心掩码、L2 切片数与 GPU 地址位数 | 每次建成 |
| `pfnCreateDevice: the internal PanVK device did not report the GPU parameters (gpu id, core mask, L2 slices, address bits), the per-arch function table cannot be selected, return E_FAIL (0x80004005)` | 内部物理设备没有报出 GPU 参数，选不了架构函数表；六步按相反次序拆掉 | 只写第一次 |
| `pfnCreateDevice: gpu_id=0x<8 位> is arch <架构号> (<表名>), per-arch function table selected` | 按 GPU 号选中了按架构的函数表 | 每次建成 |
| `pfnCreateDevice: gpu_id=0x<8 位> is arch <架构号>, this driver only builds function tables for the CSF architectures 10, 12 and 13, return E_FAIL (0x80004005)` | 内核报的 GPU 号对应的架构没有编函数表，建设备失败；六步按相反次序拆掉 | 只写第一次 |
| `pfnCreateDevice: reserve ranges: <条数> requested, <条数> after merging, <条数> reserved` | 运行时要求的条数、取整裁剪合并后的条数与预留成功的条数 | 条数大于 0 时每次建设备，全部预留成功时 |
| `pfnCreateDevice: the backend could not reserve StartAddress=0x<16 位> SizeInBytes=0x<16 位> (it is not free in the GPU address allocator), the runtime asked this range to be kept free for a replay tool, return E_INVALIDARG (0x80070057)` | 某条范围在主地址堆里已被分出去，预留失败；设备随后按失败行拆掉 | 只写第一次 |
| `pfnCreateDevice: reserve ranges: <条数> requested, <条数> after merging, <条数> reserved, <条数> failed, return E_INVALIDARG (0x80070057)` | 有范围没预留成功时的汇总行：多写失败的条数与返回码 | 条数大于 0 且有一条失败时每次建设备 |
| `background processing disabled by RK_D3D12_BGP=0` | `RK_D3D12_BGP=0` 时在 `d3d12_bgp_init` 停用后台排队（见[后台处理的参考](../background/reference.md)） | 进程内写一次 |
| `d3d12_bgp_init: device <地址> pfnQueueBackgroundProcessingWorkCb=<指针>` | 设备建立末尾初始化后台处理模块，记下运行时排队回调地址（回调为空时写 `is NULL (background work will run inline)`） | 每次建设备 |
| `pfnCreateDevice: device <地址> created, hRTDevice=<值>, Interface=0x<8 位> Version=0x<8 位> Flags=0x<8 位>, reserve=<条数>, kmod device <地址>, instance <地址>, physical device <地址>, logical device <地址>, live=<存活设备数>, corelayer callbacks <回调版本>, create native fence cb <指针>, open native fence cb <指针>` | 设备已建出，含 PanVK 一侧四个对象的地址；行尾是所选档的核心层回调版本（62、112 或 116）与两个原生栅栏回调（该档没有时为空指针） | 每次建设备 |
| `pfnDestroyDevice: invalid argument: hDevice is NULL` | 设备句柄为空 | 只写第一次 |
| `pfnDestroyDevice: device <地址> tearing down: logical device <地址>, physical device <地址>, instance <地址>, kmod device <地址>` | 开始按相反次序拆除，写出四个对象的地址 | 每次销毁 |
| `pfnDestroyDevice: device <地址> unreleased after teardown: allocations=<条数>, contexts=<条数>, sync objects=<条数>, shaders=<条数>, pipeline states=<条数>` | 拆除之后五类对象的未释放条数，五项都应为 0 | 每次销毁 |
| `d3d12_bgp_finish: device <地址> background work: queued <n>, ran <n>, cancelled <n>, inline <n> (switch <n>, no callback <n>, disabled mode <n>, no memory <n>, queue failed <n>, cancelled while queuing <n>)` | 设备销毁时写入后台处理排队与内联统计（存在未完成差值时随后再写一行 `incomplete background work items at destroy` 警告，先于着色器缓存汇总；见[后台处理的参考](../background/reference.md)） | 每次销毁 |
| `pfnDestroyDevice: device <地址> destroyed, live=<存活设备数>` | 设备已销毁 | 每次销毁 |
| `d3d12_device_live_add: invalid argument: dev is <NULL 或 valid>, kind is <种类号>, the count is not changed` | 加计数时入参无效，计数不变 | 只写第一次 |
| `d3d12_device_live_remove: invalid argument: dev is <NULL 或 valid>, kind is <种类号>, the count is not changed` | 减计数时入参无效，计数不变 | 只写第一次 |
| `d3d12_device_live_remove: <条数> object(s) of kind <种类号> released while <条数> were recorded, the count is now <条数>` | 减到负数：释放的条数多于记录的条数 | 只写第一次 |

- 建设备期间另有几组日志行记载在各自的模块里，这里不重复：着色器模型的判定行见[着色器模型报告的参考](../../sm6/sm-caps/reference.md#日志行)；视口号与层号、视图实例化与重心坐标三项的核对行见[能力回答的参考](../caps/reference.md#日志行)；按功能级逐项判定用的几项能力的核对行见[功能等级的参考](../feature-level-11-1/reference.md#日志行)；取应用特定驱动状态（`pfnQueryAdapterInfoCb2`）的行与保留地址范围取整、裁剪后被丢弃的三种行见[抓帧与回放的驱动支持的参考](../../integration/capture-replay/reference.md#日志行)；销毁时已移除设备的汇总行（`was removed`）见[设备移除与恢复的参考](../../integration/device-removed/reference.md#日志行)；着色器缓存的汇总行见[着色器缓存](../../cache/shader-cache/README.md)。
- 日志里的 GPU 参数取自内部设备：`gpu id` 是内核报的 32 位原值，与型号表的 16 位产品号不是同一个量，取法与对照方法见[内部设备的设计](../../backend/device-mode/design.md)的"建成之后的一行 GPU 参数"。
- 关键行与错误行由日志模块立即写盘；同一原因只写第一次的计数以"调用点 + 原因"为键，见[日志的参考](../logging/reference.md)。
- `pfnCloseAdapter` 的关闭行带 `live=<存活设备数>`，见[适配器入口的参考](../adapter/reference.md)。
