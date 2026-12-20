# 栅栏的参考

上级：[栅栏](README.md)。运行时与驱动的分工、校验规则见 [design.md](design.md)。

## 入口

五个入口在 `src/panfrost/d3d12/d3d12_fence.c`，由 `d3d12_queue_area.c` 装进设备核心表与命令队列表。栅栏对象就地构造在运行时给的私有内存里，字段对模块外不透明。

| 入口 | 表 | 入参 | 返回值 | 说明 |
|---|---|---|---|---|
| `pfnCalcPrivateFenceSize` | 设备核心 | 设备、`D3D12DDIARG_CREATE_FENCE *` | 对象字节数；描述为空时 0 | 只回答对象大小，参数是否可用由建栅栏判定 |
| `pfnCreateFence` | 设备核心 | 设备、`D3D12DDI_HFENCE`、`D3D12DDIARG_CREATE_FENCE *` | 成功 `S_OK`；校验失败 `E_INVALIDARG` | 校验描述后保存两个 GPU 地址与标志；成功时同步对象计数加一并写建成行 |
| `pfnDestroyFence` | 设备核心 | 设备、`D3D12DDI_HFENCE` | 无 | 同步对象计数减一并写销毁行；对象没有建出时只写原因 |
| `pfnSignalFence` | 命令队列 | `D3D12DDI_HCOMMANDQUEUE`、`D3D12DDIARG_FENCE_OPERATION *` | 无 | 校验队列与栅栏句柄，不改 `PhysicalAdapterMask`；每台设备第一次调用写一行收到的值 |
| `pfnWaitForFence` | 命令队列 | 同上 | 无 | 同上 |

栅栏对象的只读查询函数（`d3d12_fence.h`，供单测使用）：

| 函数 | 返回值 |
|---|---|
| `d3d12_fence_private_size` | 对象字节数 |
| `d3d12_fence_is_created` | 对象是否建出 |
| `d3d12_fence_value_address` | `FenceValue.BaseAddress`；没有建出时 0 |
| `d3d12_fence_monitored_address` | `FenceMonitoredValue.BaseAddress`；没有建出时 0 |
| `d3d12_fence_flags` | 建栅栏时收下的 `Flags`；没有建出时 0 |

`d3d12_fence_reset_log_for_test` 只供单测：清空"每台设备第一次信号与等待"的记录。

## 对象字段

| 字段 | 用途 |
|---|---|
| 魔数 | 判断对象是否建出；拆掉时清掉 |
| 设备 | 未释放计数与首次日志的归属 |
| `FenceValue.BaseAddress` | 运行时给的栅栏值地址，原样保存 |
| `FenceMonitoredValue.BaseAddress` | 运行时给的监视值地址，原样保存 |
| `Flags` | `NONE` 或 `BOTTOM_OF_PIPE` |

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12_FENCE_MAGIC` | `0x46454E43`（`"FENC"`） | 栅栏对象的魔数 |
| `D3D12_FENCE_FLAGS_KNOWN` | 0x1 | 头文件里定义过的 `Flags` 位之和 |
| `D3D12_FENCE_DEVICE_SLOTS` | 16 | "每台设备第一次信号与等待"的记录条数上限 |

## 接受的取值

| 字段 | 取值 |
|---|---|
| `FenceCount` | 1 |
| `Fences` | 非空指针 |
| `Fences[0].Flags` | 0（`D3D12DDI_FENCE_FLAG_NONE`）、1（`D3D12DDI_FENCE_FLAG_BOTTOM_OF_PIPE`） |
| `Fences[0].FenceValue.BaseAddress` | 任意 64 位地址，含 0 |
| `Fences[0].FenceMonitoredValue.BaseAddress` | 任意 64 位地址，含 0 |
| `D3D12DDIARG_FENCE_OPERATION.Value` | 任意 64 位值，含 0 与 `UINT64_MAX` |
| `D3D12DDIARG_FENCE_OPERATION.PhysicalAdapterMask` | 不改，原样保留 |

`D3D12_FENCE_FLAG_SHARED`（0x1）、`SHARED_CROSS_ADAPTER`（0x2）与 `NON_MONITORED`（0x4）是 API 一侧的位，不进 DDI；`pfnCreateFence` 收到的 `Flags` 只有 0 与 1。共享栅栏的创建、打开与推进由运行时与 dxgkrnl 完成（[共享栅栏](../../sharing/shared-fences/design.md)）。

## 拒绝的字段与原因

| 入口 | 字段名（`field`） | 原因短语（`reason`） |
|---|---|---|
| `pfnCreateFence` | `FenceCount` | `is not 1 (this driver has one node)` |
| `pfnCreateFence` | `Fences` | `is NULL while FenceCount is 1` |
| `pfnCreateFence` | `Flags` | `has unknown bits` |
| `pfnSignalFence`、`pfnWaitForFence` | `hQueue.pDrvPrivate` | `is NULL` |
| `pfnSignalFence`、`pfnWaitForFence` | 队列对象 | `was not created` |
| `pfnSignalFence`、`pfnWaitForFence` | `pOperation` | `is NULL` |
| `pfnSignalFence`、`pfnWaitForFence` | `Fence.pDrvPrivate` | `is NULL` |
| `pfnSignalFence`、`pfnWaitForFence` | 栅栏对象 | `was not created` |

- 建栅栏的校验次序固定：设备、私有内存、描述、`FenceCount`、`Fences`、`Flags`。一份描述只有第一个不合格的字段被写出。
- 每个拒绝写一行对象、字段与取值；同一原因只写第一次，之后只计数。

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 算大小时描述为空 | `pfnCalcPrivateFenceSize: invalid argument: pArgs is NULL, return 0` |
| 建栅栏的设备或私有内存为空 | `pfnCreateFence: invalid argument: hDevice is NULL, …` 或 `hFence.pDrvPrivate is NULL, …` |
| 建栅栏的描述为空 | `pfnCreateFence: invalid argument: pArgs is NULL, return E_INVALIDARG (0x80070057)` |
| `FenceCount` 不是 1 | `pfnCreateFence: invalid argument: FenceCount=<值> is not 1 (this driver has one node), return E_INVALIDARG (0x80070057)` |
| `Fences` 为空 | `pfnCreateFence: invalid argument: Fences is NULL while FenceCount is 1, return E_INVALIDARG (0x80070057)` |
| `Flags` 带未知位 | `pfnCreateFence: invalid argument: Flags=0x<值> has unknown bits, return E_INVALIDARG (0x80070057)` |
| 栅栏建成 | `pfnCreateFence: fence <地址> created: fence value 0x<值>, monitored value 0x<值>, flags 0x<值>, FenceValue=0x<值> MonitoredValue=0x<值>`；任一地址为 0 时同一行末尾加 `: the runtime did not map a GPU address for this fence`。第一次写关键行，之后只在详细日志开关下写 |
| 拆没有建出的栅栏 | `pfnDestroyFence: fence <地址> was not created (magic 0x<值>), the fence is not destroyed` |
| 栅栏销毁 | `pfnDestroyFence: fence <地址> destroyed: fence value 0x<值>, monitored value 0x<值>`；第一次写关键行，之后只在详细日志开关下写 |
| 信号或等待的队列句柄为空 | `pfnSignalFence: invalid argument: hQueue.pDrvPrivate is NULL, the operation is not recorded`（等待入口把前缀换成 `pfnWaitForFence`） |
| 信号或等待的队列没有建出 | `pfnSignalFence: queue <地址> was not created, the operation is not recorded` |
| 信号或等待的操作结构为空 | `pfnSignalFence: invalid argument: pOperation is NULL, the operation is not recorded` |
| 信号或等待的栅栏句柄为空 | `pfnSignalFence: invalid argument: Fence.pDrvPrivate is NULL, the operation is not recorded` |
| 信号或等待的栅栏没有建出 | `pfnSignalFence: fence <地址> was not created, the operation is not recorded` |
| 每台设备第一次信号 | `pfnSignalFence: queue <地址> fence <地址>: value <值>, physical adapter mask 0x<值>` |
| 每台设备第一次等待 | `pfnWaitForFence: queue <地址> fence <地址>: value <值>, physical adapter mask 0x<值>` |
