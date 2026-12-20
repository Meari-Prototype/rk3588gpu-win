# 同步的接口

- 文档号：`UMC-KMOD-SYNC`。

本文件列同步模块的对外接口。返回值的分类见 [design.md](design.md) 的"错误分类"。代码路径相对 `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/`。

## 监视栅栏原语

声明在 `pan_wddm_fence.h`，实现经传输层进内核。

| 接口 | 作用 |
|---|---|
| `pan_wddm_fence_read` | 直读 CPU 映射取当前值；映射页异常或空指针回 0 |
| `pan_wddm_fence_create` | 建监视栅栏（初值给定），出参三件套并分配已排队值的记账（`queued_max`）；记账分配失败回 -ENOMEM |
| `pan_wddm_fence_destroy` | 毁并释放记账；返回 NTSTATUS 原值。之后不再使用这个对象的任何副本 |
| `pan_wddm_fence_submitted_max` | 读对象记账的已排队最大值（本驱动经两个信号入口在进内核之前记的最大信号值）；不记账的快照回 0 |
| `pan_wddm_fence_signal_from_cpu` | CPU 信号单对象到指定值；当前值小于要发的值、且要发的值不大于已排队最大值时带 `AllowFenceRewind`，不带被拒时重试一次（重试前记账变大时同样登记），带标志时登记已排队最大值的等待、执行过又被倒回时补发，补发被拒时带标志再补发，规则见 [design.md](design.md) 的"CPU 信号" |
| `pan_wddm_fence_wait_from_cpu` | CPU 等一组点，全部或任一满足；超时为绝对 ns，`OS_TIMEOUT_INFINITE` 为无限 |
| `pan_wddm_fence_wait_from_gpu` | 一次等全部非 0 值对象；打开硬件调度且组有队列时排在组的硬件队列上，否则在上下文上 |
| `pan_wddm_fence_signal_from_gpu` | 信号单对象；排在哪个对象上同上一行。未打开时经 `D3DKMTSignalSynchronizationObjectFromGpu2`（上下文经广播数组携带），打开时经队列信号包；两条路都按"当前值小于要发的值且不大于已排队的最大值"带 `AllowFenceRewind`，不带被拒时重试一次，规则见 [design.md](design.md) 的"GPU 等待与信号" |
| `pan_wddm_fence_context_barrier` | 上下文时间线屏障；信号排在组的硬件队列上（打开时）或上下文上 |
| `pan_wddm_fence_points_behind` | 诊断：离目标点还差几个点 |

## 共享栅栏

声明与上表同文件。三个接口只在 KMT 传输下可用；回调传输下回 -1 并写一行原因，见 `pan_wddm_fence.h`。

| 接口 | 作用 |
|---|---|
| `pan_wddm_fence_create_shared` | 建可导出的监视栅栏，初值给定 |
| `pan_wddm_fence_open_shared` | 按 NT 句柄在本设备上打开，出参含 CPU 只读映射 |
| `pan_wddm_fence_export_nt_handle` | 导出 NT 句柄，句柄归调用方 |

三个接口发出的 D3DKMT 调用与参数：

| 接口 | 调用 | 参数 |
|---|---|---|
| `pan_wddm_fence_create_shared` | `D3DKMTCreateSynchronizationObject2` | `hDevice` 本设备；`Info.Type = D3DDDI_MONITORED_FENCE`（5）；`Info.Flags` = `Shared` + `NtSecuritySharing` + `NoGPUAccess`（0x83）；`Info.MonitoredFence.InitialFenceValue` 取初值 |
| `pan_wddm_fence_open_shared` | `D3DKMTOpenSyncObjectFromNtHandle2` | `hNtHandle` 给定句柄；`hDevice` 本设备；`Flags.NoGPUAccess = 1`（0x80），要与建侧一致；回 `STATUS_INVALID_PARAMETER`（0xC000000D）时按 `Flags = 0`（0x0）再开一次 |
| `pan_wddm_fence_export_nt_handle` | `D3DKMTShareObjects` | `cObjects = 1`；栅栏句柄；`pObjectAttributes` 指向只填 `Length` 的 `OBJECT_ATTRIBUTES`（不能为 NULL）；`dwDesiredAccess = GENERIC_ALL`（0x10000000） |

各标志组合与对象属性的系统规则见 [dxgkrnl 的监视栅栏规则](platform.md)。

失败一律在函数内写入日志：哪一次 D3DKMT 调用、传入的字段、返回码。四种失败的样子：

```
pan_wddm_fence_create_shared failed: nt=0xC000000D hDevice=0x4321 Type=5 Flags=0x83 InitialFenceValue=0 hSyncObject=0x0
D3DKMT_OpenSyncObjectFromNtHandle2 failed: handle=1111222233334444 nt=0xC0000034 hDevice=0x4321 Flags=0x80 hSyncObject=0 (NoGPUAccess must match the creator's flags)
D3DKMT_OpenSyncObjectFromNtHandle2 failed: handle=1111222233334444 nt_nogpu(Flags=0x80)=0xC000000D nt_gpuaccess(Flags=0x0)=0xC000000D hDevice=0x4321 hSyncObject=0 (NoGPUAccess must match the creator's flags)
D3DKMTShareObjects failed: hSyncObject=1911 nt=0xC000000D cObjects=1 ObjectAttributes.Length=48 Attributes=0x0 dwDesiredAccess=0x10000000 nt_handle=0000000000000000 (a fence created without Shared+NtSecuritySharing cannot be exported)
```

第二行是第一次打开就因别的状态码失败；第三行是两次都被拒，第一次被拒不算失败、不写行。

`hDevice` 由系统分配，这里是示意值。

## 失败行

监视栅栏原语的 D3DKMT 调用失败时，各调用点写一行调用名、状态码与传入结构的全部字段，缺省就写。同一调用点、同一状态码只写第一次，之后只计数。行格式见 [Vulkan 同步的排障手册](../../../vulkan/device-memory/sync/troubleshooting.md) 的"失败行"一节。按开发板上主机线程那一次 CPU 信号的取值（不带 `AllowFenceRewind` 时），失败行如下；`hDevice` 由系统分配，这里是示意值。不带标志被拒后按重试规则带标志重发的，失败行写最后一次的 `Flags`：第一次被拒不写行：

```
D3DKMTSignalSynchronizationObjectFromCpu failed: nt=0xC000000D hDevice=0x40000140 ObjectCount=1 ObjectHandleArray=[0x40004A80] FenceValueArray=[228] current=[141] Flags=0x0
```

GPU 信号的失败行（上下文路，二版调用；`hContext` 是组句柄，`Flags` 是本次带的信号标志）：

```
D3DKMTSignalSynchronizationObjectFromGpu2 failed: nt=0xC000000D hContext=0x40002E00 BroadcastContextCount=1 ObjectCount=1 ObjectHandleArray=[0x40004A80] MonitoredFenceValueArray=[228] current=[141] Flags=0x4
```

队列上的等与信号排在组的硬件队列上（见 [design.md](design.md) 的"GPU 等待与信号"），失败行带组句柄、队列句柄、对象与取值，同一原因只写第一次，之后只计数：

```
pan_wddm_fence: wait on hw queue failed (nt=0xC000000D, hcontext=0x1001, queue=0xFFFF910200000051, objects=2, values=[5,9,0,0])
pan_wddm_fence: signal on hw queue failed (nt=0xC000000D, hcontext=0x1001, queue=0xFFFF910200000051, object=0x777, value=3, Flags=0x4)
```

CPU 信号带标志时的三行（见 [design.md](design.md) 的"CPU 信号"第 3、4 条；同一原因只写第一次，之后累计次数到 2 的幂时写一行计数）：已排队最大值在这次信号生效之前执行过又被倒回、已补发；登记"栅栏到已排队最大值"的等待失败；不带标志的补发被拒、已带标志再补发：

```
pan_wddm_fence: host signal 228 on fence 0x777 rewound an executed value: current before=141 after=228, the queued value 274 executed before the signal took effect; signaled 274 again (nt=0x00000000 Flags=0x0); count follows
pan_wddm_fence: host signal on fence 0x777: cannot watch the queued value 700 (event=ok, nt=0xC0000017); a queued value that executes before the signal takes effect is not detected; count follows
pan_wddm_fence: repair signal 274 on fence 0x777 was refused without AllowFenceRewind (nt=0xC000000D): a larger value was queued after it and may wait for 274; current=228, signaled it again with AllowFenceRewind (nt=0x00000000 Flags=0x4) (1 times)
```

| 接口 | 作用 |
|---|---|
| `pan_wddm_fence_fail_first` | 失败行去重：每个调用点一份静态的 `struct pan_wddm_fence_fail_site`；该调用点第一次遇到这个状态码时回 true，调用方据此写完整的行；之后计数，次数到 2 的幂时由它写一行累计次数 |

gallium 一侧的四个回调（`struct pipe_screen` 与 `struct pipe_context` 的成员）：

| 回调 | 作用 |
|---|---|
| `semaphore_create` | 建可导出的监视栅栏当信号量，见 `pan_fence.c` 的 `panfrost_semaphore_create` |
| `create_fence_win32` | 按 NT 句柄导入共享栅栏（读到 TDR 饱和值即拒绝），见 `pan_fence.c` 的 `panfrost_create_fence_win32` |
| `fence_get_win32_handle` | 导出 NT 句柄，同时给出"下一次信号推到的点"，见 `pan_fence.c` 的 `panfrost_fence_get_win32_handle` |
| `fence_server_sync` / `fence_server_signal` | GPU 等 / GPU 信号；等用 `wait_from_gpu`，信号用 `signal_from_gpu`，见 `pan_context.c` 的 `panfrost_fence_server_sync`、`panfrost_fence_server_signal` |

`fence_signal` 能力只在 Windows 置真，因为它同时被 `fence_server_signal` 的实现限住，见 `pan_screen.c` 的 `panfrost_init_screen_caps`。

## kmod 层导出

声明在 `pan_wddm_kmod.h`，实现在 `pan_wddm_kmod.c`。

| 接口 | 作用 |
|---|---|
| `panthor_kmod_vm_sync_handle` | 取 VM 时间线栅栏句柄（懒建） |
| `pan_wddm_kmod_vm_sync_snapshot` | 取完整三件套快照；gallium pipe_fence 与 GPU 等/信号用 |
| `panthor_kmod_vm_sync_lock` / `panthor_kmod_vm_sync_unlock` | 上锁取当前点 / 记回新点 |
| `pan_wddm_kmod_vm_paging_point` | 查当前待同步的分页点 |

约束：快照拿 VM 锁，不得在 `panthor_kmod_vm_sync_lock` 到 `panthor_kmod_vm_sync_unlock` 之间调用，见 `pan_wddm_kmod_vm_sync_snapshot`。

## 消费方

- Vulkan 驱动的 vk_sync 面在 `mesa/src/mesa-26.0.8/src/panfrost/vulkan/vk_wddm_sync.c`，接口见 [Vulkan 同步对象](../../../vulkan/device-memory/sync/README.md)。
- gallium 侧的前端同步口 `panfrost_wddm_context_sync` 声明在 `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_wddm_sync.h`，归 D3D 用户态驱动文档。
