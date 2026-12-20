# 共享栅栏的参考

本文件写 D3D12 的五个栅栏入口、D3D11 的建与打开接口、接受的标志与日志行。分工与理由见 [design.md](design.md)，平台规则见 [platform.md](platform.md)。

## D3D12 入口

五个入口在 `src/panfrost/d3d12/d3d12_fence.c`，由 `d3d12_queue_area.c` 装进设备核心表与命令队列表。

| 入口 | 表 | 入参 | 返回 | 行为 |
|---|---|---|---|---|
| `pfnCalcPrivateFenceSize` | 设备核心 | 设备、`D3D12DDIARG_CREATE_FENCE *` | 对象字节数；描述为空时 0 | 只回答对象大小 |
| `pfnCreateFence` | 设备核心 | 设备、`D3D12DDI_HFENCE`、`D3D12DDIARG_CREATE_FENCE *` | 成功 `S_OK`；校验失败 `E_INVALIDARG` | 校验描述，保存两个 GPU 地址与标志；成功时同步对象计数加一并写建成行 |
| `pfnDestroyFence` | 设备核心 | 设备、`D3D12DDI_HFENCE` | 无 | 同步对象计数减一并写销毁行；对象没有建出时只写原因 |
| `pfnSignalFence` | 命令队列 | 队列句柄、`D3D12DDIARG_FENCE_OPERATION *` | 无 | 校验队列与栅栏句柄，不改 `PhysicalAdapterMask`；每台设备第一次调用写一行收到的值 |
| `pfnWaitForFence` | 命令队列 | 同上 | 无 | 同上 |

建栅栏的校验次序固定：设备、私有内存、描述、`FenceCount`、`Fences`、`Flags`。一处的拒绝不再看后面的字段。

| 字段 | 接受的取值 | 拒绝原因 |
|---|---|---|
| `FenceCount` | 1 | `is not 1 (this driver has one node)` |
| `Fences` | 非空指针 | `is NULL while FenceCount is 1` |
| `Flags` | 0（`D3D12DDI_FENCE_FLAG_NONE`）、1（`D3D12DDI_FENCE_FLAG_BOTTOM_OF_PIPE`） | `has unknown bits` |

两个 GPU 地址不校验：0 与非 0 都按原样保存。

## D3D11 的建与打开

| 接口 | 提供方 | 用途 |
|---|---|---|
| `ID3D11Device5::CreateFence` | D3D11 运行时 | 建一个监视栅栏；`D3D11_FENCE_FLAG_SHARED` 表示可交出 NT 句柄 |
| `ID3D11Fence::CreateSharedHandle` | D3D11 运行时 | 可继承的 NT 句柄；不带 `D3D11_FENCE_FLAG_SHARED` 时返回 `E_INVALIDARG` |
| `ID3D11Device5::OpenSharedFence` | D3D11 运行时 | 按 NT 句柄打开另一个进程或 D3D12 建的栅栏 |
| `ID3D11DeviceContext4::Signal`、`Wait` | D3D11 运行时 | 在上下文上发出 GPU 信号与等待 |
| `ID3D11Fence::GetCompletedValue`、`SetEventOnCompletion` | D3D11 运行时 | 读当前值与 CPU 等待 |

这些入口都在运行时里，D3D 用户态驱动没有对应的 DDI。

## 标志

| 名称 | 值 | 在哪一侧 |
|---|---|---|
| `D3D12_FENCE_FLAG_NONE` | 0 | API |
| `D3D12_FENCE_FLAG_SHARED` | 1 | API |
| `D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER` | 2 | API |
| `D3D12_FENCE_FLAG_NON_MONITORED` | 4 | API |
| `D3D12DDI_FENCE_FLAG_NONE` | 0 | DDI |
| `D3D12DDI_FENCE_FLAG_BOTTOM_OF_PIPE` | 1 | DDI |
| `D3D11_FENCE_FLAG_NONE` | 0 | D3D11 API |
| `D3D11_FENCE_FLAG_SHARED` | 1 | D3D11 API |
| `D3D11_FENCE_FLAG_SHARED_CROSS_ADAPTER` | 2 | D3D11 API |
| `D3D11_FENCE_FLAG_NON_MONITORED` | 4 | D3D11 API |

[SDK: um/d3d12.h]、[SDK: um/d3d12umddi.h:1580-1584]、[SDK: um/d3d11_4.h]

## 探针 `-sharefence`

`d3d12probe -sharefence` 不开窗口，四个子测试：

| 子测试 | 做法 | 判定 |
|---|---|---|
| `fence_child` | 父进程建共享栅栏（初值 0）与共享提交缓冲，起子进程；子进程打开栅栏后在自己的队列上等 1，排一个写缓冲的拷贝并发 2；父进程按 CPU 与队列各发 1 两轮，等 2 后读子进程写的缓冲 | 子进程退出码 0、`completed=2`、读回 `diff=0` |
| `fence_11_to_12` | D3D11 建共享栅栏，D3D12 打开；D3D12 队列等 1 后排拷贝；D3D11 发 1 | 发 1 前 300 ms 内拷贝不完成，之后完成 |
| `fence_12_to_11` | D3D12 建，D3D11 打开，方向相反 | 同上 |
| `fence_cross_adapter` | `CreateFence(SHARED \| SHARED_CROSS_ADAPTER)` 只打 `hr` | 只记录，计入 pass |

每项写 `hr`、等待的完成时刻与 `GetCompletedValue`；超时按看门狗退出（码 4）。WARP 上末行 `RESULT pass=4 fail=0 exit=0`。

## 日志行

| 触发 | 日志行关键内容 |
|---|---|
| 建栅栏的设备或私有内存为空 | `pfnCreateFence: invalid argument: hDevice is NULL, …` 或 `hFence.pDrvPrivate is NULL, …` |
| 描述为空 | `pfnCreateFence: invalid argument: pArgs is NULL, return E_INVALIDARG (0x80070057)` |
| `FenceCount` 不是 1 | `pfnCreateFence: invalid argument: FenceCount=<值> is not 1 (this driver has one node), return E_INVALIDARG (0x80070057)` |
| `Fences` 为空 | `pfnCreateFence: invalid argument: Fences is NULL while FenceCount is 1, return E_INVALIDARG (0x80070057)` |
| `Flags` 带未知位 | `pfnCreateFence: invalid argument: Flags=0x<值> has unknown bits, return E_INVALIDARG (0x80070057)` |
| 栅栏建成 | `pfnCreateFence: fence <地址> created: fence value 0x<值>, monitored value 0x<值>, flags 0x<值>, FenceValue=0x<值> MonitoredValue=0x<值>`；任一地址为 0 时同一行末尾加 `: the runtime did not map a GPU address for this fence`。第一次写关键行，之后只在详细日志开关下写 |
| 拆没有建出的栅栏 | `pfnDestroyFence: fence <地址> was not created (magic 0x<值>), the fence is not destroyed` |
| 栅栏销毁 | `pfnDestroyFence: fence <地址> destroyed: fence value 0x<值>, monitored value 0x<值>` |
| 信号或等待的队列句柄为空 | `pfnSignalFence: invalid argument: hQueue.pDrvPrivate is NULL, the operation is not recorded`（等待入口把前缀换成 `pfnWaitForFence`） |
| 信号或等待的队列没有建出 | `pfnSignalFence: queue <地址> was not created, the operation is not recorded` |
| 信号或等待的操作结构为空 | `pfnSignalFence: invalid argument: pOperation is NULL, the operation is not recorded` |
| 信号或等待的栅栏句柄为空 | `pfnSignalFence: invalid argument: Fence.pDrvPrivate is NULL, the operation is not recorded` |
| 信号或等待的栅栏没有建出 | `pfnSignalFence: fence <地址> was not created, the operation is not recorded` |
| 每台设备第一次信号 | `pfnSignalFence: queue <地址> fence <地址>: value <值>, physical adapter mask 0x<值>` |
| 每台设备第一次等待 | `pfnWaitForFence: queue <地址> fence <地址>: value <值>, physical adapter mask 0x<值>` |
