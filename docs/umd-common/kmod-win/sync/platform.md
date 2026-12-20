# dxgkrnl 的监视栅栏规则

- 文档号：`UMC-KMOD-SYNC`。

本文件写系统显示内核（dxgkrnl、VidSch）对监视栅栏（monitored fence）的行为。属于几个模块共用的外部事实。

| 条件 | 系统行为 | 依据 |
|---|---|---|
| 上下文被 TDR | dxgkrnl 对被 TDR 上下文监视栅栏的饱和规则见[调度、提交与完成](../../../external/dxgkrnl/scheduling.md#monitored%20fence%20对象) | `pan_wddm_fence.h` 的饱和值说明 |
| 等待期间 TDR | 被饱和的栅栏会把已挂的 CPU 等待立即"满足"，事件触发不代表真信号 | `pan_wddm_fence.h` 的饱和值说明 |
| 上下文顺序 | VidSch 按上下文顺序处理：先排进的等待满足之前，后续包与软件信号包不执行 | `pan_wddm_fence.h` 的屏障说明；提交排序的背景见[任务调度](../../../external/dxgkrnl/scheduling.md) |
| 信号值小于已排队的信号值 | 系统把已排队的 GPU 信号值计入栅栏的当前值。同一根栅栏上排着更大的信号值时，CPU 信号或另一个上下文的 GPU 信号发更小的值，即使大于已执行的值，也回 0xC000000D（STATUS_INVALID_PARAMETER），栅栏不动。CPU 信号带 `AllowFenceRewind` 时接受，排队的信号随后正常执行 | 电脑实测（Intel UHD Graphics 770 与 Microsoft Basic Render Driver，硬件调度关闭）；开发板实测：已执行到 141、排着 274 时主机发 228，回 0xC000000D；`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dddicb_signalflags]` |
| CPU 信号的值小于已执行的值 | 不带 `AllowFenceRewind` 回 0xC000000D，栅栏不动；带时栅栏退回到这个值 | 电脑实测：栅栏在 300 时发 228；栅栏已执行到 274 时发 228（Intel UHD Graphics 770；不带回 0xC000000D、仍为 274，带后读到 228） |
| 带 `AllowFenceRewind` 的 CPU 信号与未执行的排队值 | 接受，栅栏到要发的值；排队的值随后仍然执行（例如等另一根栅栏的"发 274"在闸门打开后落下，栅栏到 274） | 电脑实测（Intel UHD Graphics 770）：栅栏在 141，排着"等闸门、发 274"时发 228 读到 228，打开闸门后读到 274；排着"等 228、发 274"时发 228，最终 274 |
| 带 `AllowFenceRewind` 的 GPU 信号在执行时栅栏已超过要发的值 | 执行时栅栏被置成要发的值（倒回）；不带标志时系统保留较大的值 | 电脑实测（Intel UHD Graphics 770）：上下文 A 先排"等闸门、发 10"，上下文 B 的"发 11"先执行完，再打开闸门：A 的 10 不带标志时最终 11，带标志时最终 10 |
| D3D12 运行时的 CPU 信号 | `ID3D12Fence::Signal` 经 `D3DKMTSignalSynchronizationObjectFromCpu` 发信号，`Flags` 恒为 0x4（`AllowFenceRewind`），不读当前值；`ID3D12CommandQueue::Signal` 不自己调 D3DKMT，经 DDI 的 `pfnSignalFence` 交给用户态驱动 | 反汇编开发板的 `D3D12Core.dll`（ARM64X 10.0.26100.9457 与 x86 版）：`CFence::Signal` 在调用前把结构偏移 0x18（x86 为 0x10）的 `Flags` 写成 4；`CCommandQueue<N>::Signal` 调 `VersionedSignalFence`，后者经函数指针调用 [参考: ext-src/ms-d3d12core-board/] |
| CPU 信号的值等于已执行的值 | 没有更大的排队值时接受，栅栏不变；排着更大的信号值时回 0xC000000D | 电脑实测：栅栏在 300 时发 300；栅栏在 141、排着 274 时发 141 |
| CPU 信号的 `hDevice` | 不是建这根栅栏的设备时回 0xC000000D | 电脑实测：同一适配器上另建一个设备发信号 |
| 建可共享的监视栅栏：`Flags` 的组合 | `NtSecuritySharing` 只在 `Shared` 置位时有效。`0x82`（`NtSecuritySharing` + `NoGPUAccess`）、`0x02`（只有 `NtSecuritySharing`）、`0x81`（`Shared` + `NoGPUAccess`，不带 `NtSecuritySharing`）都回 0xC000000D；`0x83`、`0x03` 与不共享的 `0x80` 建成。`SharedHandle` 在 NT 句柄共享下为 0 | 电脑实测：`D3DKMTCreateSynchronizationObject2` 直调，电脑上枚举到的五个适配器（含 NVIDIA 与 Intel）结果相同，规则在图形内核里；开发板实测：`0x82` 回 0xC000000D；分配一侧同一对标志的说明 `[SDK: shared/d3dkmthk.h:1612]` |
| `D3DKMTShareObjects` 的对象属性 | 第三参必填：传 NULL 回 0xC000000D；传只填 `Length` 的 `OBJECT_ATTRIBUTES`（匿名对象）导出成功。不可共享的栅栏（`0x80`）导出回 0xC000000D | `[SDK: shared/d3dkmthk.h:5890-5896]`（第三参标 `_In_`）；电脑实测，同上 |
| 按 NT 句柄打开时的 `NoGPUAccess` | 打开一侧的 `Flags.NoGPUAccess` 要与建侧一致：`0x83` 建的栅栏按 `NoGPUAccess=1` 打开成功、按 `Flags=0` 打开回 0xC000000D；`0x03` 建的栅栏反之 | 电脑实测：`D3DKMTOpenSyncObjectFromNtHandle2` 直调，同上 |
| D3D12 运行时在本适配器上建的共享栅栏 | 不映射 GPU 地址，建成行写 `the runtime did not map a GPU address for this fence`；按 `NoGPUAccess=1` 打开成功（回 0，`hSyncObject=0xc0002180`），按 `Flags=0` 回 0xC000000D | 开发板实测（硬件调度关闭，`vkinterop -ext d3d12`）：`NoGPUAccess=1 open_nt=0x00000000 hSyncObject=0xc0002180`；`NoGPUAccess=0 open_nt=0xc000000d hSyncObject=0x0`；用户态驱动的建成行 `pfnCreateFence: fence 0000019B4C1B1B90 created: fence value 0x0, monitored value 0x0, flags 0x1, FenceValue=0x0 MonitoredValue=0x0: the runtime did not map a GPU address for this fence` |
| 分页栅栏的语义 | 分页栅栏是"提交使用这些资源的命令之前"要同步的点，不要求映射时 CPU 等 | `[SDK: shared/d3dukmdt.h:1484-1486]`；VidMm 的分页规则见[分页、段与 GPU 地址](../../../external/dxgkrnl/paging-segments.md) |
