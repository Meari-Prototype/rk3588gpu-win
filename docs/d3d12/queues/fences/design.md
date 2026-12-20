# 栅栏的设计

本文件写运行时与驱动在栅栏上的分工、建栅栏的校验、信号与等待的校验，以及栅栏在驻留与逐出里的处理。接口与日志行见 [reference.md](reference.md)。

## 运行时与驱动的分工

D3D12 的栅栏是监视栅栏。运行时经 `D3D12DDIARG_CREATE_FENCE` 交给驱动一个或几个 `D3D12DDI_FENCE`，每项是两个 GPU 地址与标志 [SDK: um/d3d12umddi.h:1594-1598]。运行时自己建栅栏、自己用：GPU 侧的 `Signal` 与 `Wait` 由运行时在队列的上下文上发出，CPU 等待由运行时自己做，时钟校准也由运行时经内核取 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12CommandQueueDdi.cpp:43-58]。

驱动因此只做三件事：

- 保存运行时给的两个 GPU 地址与标志，供开发板上核对。
- 在 `pfnSignalFence` 与 `pfnWaitForFence` 上校验队列与栅栏句柄，不改 `PhysicalAdapterMask`。
- 把每个栅栏记进同步对象的未释放计数，拆栅栏时减回。

驱动不建内核对象，也不读写两个地址指向的内存。GPU 写的时间戳与运行时报的频率由内核的时间基保证，与栅栏无关（见[时间戳频率与校准](../timestamps/README.md)）。

### 共享栅栏

D3D12 的栅栏带 `D3D12_FENCE_FLAG_SHARED` 时，运行时交出 NT 句柄，另一个进程或同一进程的 D3D11 设备按句柄打开。打开的一方在自己的队列上下文上发出 GPU 信号与等待；内核里是同一个监视栅栏，由 dxgkrnl 推进。D3D11 一侧的 `ID3D11Device5::CreateFence`、`ID3D11Fence::CreateSharedHandle` 与 `ID3D11Device5::OpenSharedFence` 都在 D3D11 运行时里，D3D 用户态驱动没有对应的 DDI。

- 本驱动的 `pfnCreateFence` 收下打开的共享栅栏与本进程建的栅栏同一口径：只保存两个地址与标志，不建对象。运行时交下的地址可能为 0（`NoGPUAccess` 或由 dxgkrnl 完全接管的共享栅栏），建成行把两个地址都写出，任一为 0 时写明原因。
- kmod 的共享栅栏打开（先按 `NoGPUAccess=1`、被拒再按 `=0`）不在本驱动的路径里；D3D 运行时建的栅栏不经过 kmod。
- 跨适配器标志只在 API 一侧，DDI 只收 `NONE` 与 `BOTTOM_OF_PIPE`。探针的 `fence_cross_adapter` 只记录 `hr`。

详细规则见[共享栅栏](../../sharing/shared-fences/design.md)。

## 建栅栏的校验

`pfnCreateFence` 只校验与保存，不建任何对象。校验次序固定：设备、私有内存、描述、`FenceCount`、`Fences`、`Flags`。一处的拒绝不再看后面的字段。

| 字段 | 接受的取值 | 拒绝原因（`reason`） | 依据 |
|---|---|---|---|
| `FenceCount` | 1 | `is not 1 (this driver has one node)` | 本驱动只有一个节点（节点 0） |
| `Fences` | 非空指针 | `is NULL while FenceCount is 1` | `_Field_size_(FenceCount)` [SDK: um/d3d12umddi.h:1594-1598] |
| `Flags` | 0（`NONE`）、1（`BOTTOM_OF_PIPE`） | `has unknown bits` | 头文件只有这两位 [SDK: um/d3d12umddi.h:1580-1584] |

- 两个 GPU 地址（`FenceValue.BaseAddress` 与 `FenceMonitoredValue.BaseAddress`）不校验：0 与非 0 都按原样保存。它们是运行时分配的显存地址，驱动只保存。
- 收下时把栅栏对象就地构造在 `D3D12DDI_HFENCE` 的 `pDrvPrivate` 里，同步对象计数加一，写一行建成行。建成行写 `fence value` 与 `monitored value` 的原值，另写 `FenceValue=` 与 `MonitoredValue=` 两个 GPU 地址；任一为 0 时同一行加一句 `the runtime did not map a GPU address for this fence`。
- 拆栅栏时同步对象计数减一，写一行销毁行，清掉魔数。对象没有建出时只写一行原因，不改计数。

## 0112 与 0116 版的核心表入口

0110 与 0111 档的核心表装上面三个入口（`D3D12DDIARG_CREATE_FENCE`：个数加数组）。0112 档的第 39、40 项换成 `D3D12DDIARG_CREATE_FENCE_0112` [SDK: um/d3d12umddi.h:14113-14123]，0116 档换成 `_0116` [SDK: um/d3d12umddi.h:14739-14750]：两版在 `FenceType` 之后用联合体给出监视栅栏的描述（`D3D12DDI_FENCE`）、原生栅栏的建立参数，0116 起多一个打开共享原生栅栏的参数。

- 两个入口（`d3d12_ddi_core_ver.c` 的 `d3d12_ddi_0112_pfnCreateFence`、`d3d12_ddi_0112_pfnCalcPrivateFenceSize`，0116 两个同型）只收监视栅栏：`FenceType` 为 `D3D12DDI_FENCE_TYPE_MONITORED`（0）时把联合体里的描述按一个栅栏构造 `D3D12DDIARG_CREATE_FENCE`，交给本模块现有的建栅栏与私有大小函数，结果与 0110 档同一参数相同。
- `NATIVE`（1）、`OPENED_NATIVE`（2）与表外取值写一行原因（入口名、`FenceType` 的取值与名字、`NativeGpuFenceSupported is FALSE` 与结果），按取值各写一次。建栅栏回 `E_INVALIDARG` 并把私有内存清零，私有大小回监视栅栏的大小。
- 能力 1093 报 `NativeGpuFenceSupported=FALSE`（[能力回答](../../loading/caps/design.md)），运行时因此不应交来原生栅栏；驱动实现原生栅栏要等 GPU 内核驱动支持硬件调度与原生栅栏。

## 信号与等待的校验

`pfnSignalFence` 与 `pfnWaitForFence` 的入参是队列句柄与 `D3D12DDIARG_FENCE_OPERATION` [SDK: um/d3d12umddi.h:2712-2720]。两者都校验：

- 队列句柄非空，且指向建出的队列对象。
- 操作结构非空。
- 栅栏句柄非空，且指向建出的栅栏对象。

`PhysicalAdapterMask` 是输出（要广播到的物理适配器集合），驱动不改它，与参考实现一致 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12CommandQueueDdi.cpp:43-58]。`Value` 不校验，0、1 与 `UINT64_MAX` 都按原样接受；每台设备第一次信号与第一次等待各写一行收到的值，之后不再写：应用会对同一队列反复信号与等待，逐次写行会占满日志。

## 驻留与逐出

栅栏的对象类型是 `D3D12DDI_HT_FENCE`（23），背后没有分配。驻留、逐出、让出与收回都跳过它：

- 一批里只有栅栏时按"没有对象"处理，不调核心层回调，也不依赖核心层回调或后端是否存在。
- 栅栏与堆、资源混排时只把堆与资源换算成分配，栅栏不占去重后的项。
- 收回时栅栏的 `pDiscarded` 写 `FALSE`：内容由运行时管，驱动没有它的丢弃结果。

细节见[驻留与逐出](../../memory/residency/design.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只保存两个地址与标志，不建内核对象 | 运行时自己做 GPU 信号、GPU 等待与 CPU 等待，驱动没有要交内核的动作 | 为每个栅栏建一个同步对象 | [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12CommandQueueDdi.cpp:43-58] |
| 0112、0116 的建栅栏入口只收监视栅栏 | 原生栅栏要 GPU 内核驱动支持硬件调度与原生栅栏，本驱动没有实现；1093 报告不支持 | 收下原生栅栏再忽略 | [SDK: um/d3d12umddi.h:14105-14123]、[SDK: um/d3d12umddi.h:14099-14103] |
| `FenceCount` 只收 1 | 本驱动只有一个节点；运行时的多节点数组不会出现 | 收下多个再取第一项 | [推断] |
| `Flags` 只收 `NONE` 与 `BOTTOM_OF_PIPE` | 头文件只有这两位，其它位没有定义的行为 | 收下未知位再忽略 | [SDK: um/d3d12umddi.h:1580-1584] |
| 不改 `PhysicalAdapterMask` | 它是输出；本驱动只有一个节点，运行时按多 GPU 的情形填写 | 写 0 或写 1 | [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12CommandQueueDdi.cpp:43-58] |
| 建成行第一次写关键行，之后只在详细日志开关下写 | 应用会建大量栅栏，逐次写行会占满日志 | 每次都写关键行 | [推断] |
| 共享栅栏由运行时建、按 NT 句柄互开，驱动只保存地址 | D3D12 与 D3D11 的栅栏都是监视栅栏，dxgkrnl 推进；驱动建第二个同步对象只会与运行时的分工重复 | 驱动为共享栅栏建一个内核对象 | [参考: docs/kmd/scheduling/fences/README.md] |
