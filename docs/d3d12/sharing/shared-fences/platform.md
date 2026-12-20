# 共享栅栏的平台规则

本文件写栅栏受哪些系统组件约束：dxgkrnl 的监视栅栏、NT 句柄的语义、D3D11 的栅栏 API、跨适配器标志的位置，以及开发板实测值。驱动自己的做法见 [design.md](design.md)。

## 监视栅栏由 dxgkrnl 推进

- D3D12 与 D3D11 的栅栏都是监视栅栏。运行时建它，GPU 侧的信号与等待由运行时在队列上下文的命令里发出。
- 监视值由 dxgkrnl 推进，GPU 内核驱动不写栅栏值，也不建栅栏对象。内核驱动的完成上报按作业 seqno 经过另一条链路 [参考: docs/kmd/scheduling/fences/README.md]。
- 栅栏的当前值放在运行时映射的显存里；CPU 等待与事件通知由运行时自己做。驱动只保存运行时交下的两个地址。

## NT 句柄

- `CreateSharedHandle` 交出的句柄指向内核里的同步对象。句柄可继承时，子进程按同一个值打开；不可继承时，两个进程之间要另用 `DuplicateHandle` 复制。
- 打开方不获得所有权；句柄的关闭由持有方做。导入到其他 API（例如 OpenCL）时，实现关掉它时 `GetHandleInformation` 会失败，测试程序据此分辨实现有没有接管句柄。
- 两个进程、两种 API 打开同一个句柄时，内核里是同一个监视栅栏；各自的运行时在自己的上下文上发 GPU 信号与等待。

## D3D11 的栅栏

- `ID3D11Device5::CreateFence` 建栅栏；初值由调用方给。`D3D11_FENCE_FLAG_SHARED` 表示可以交出 NT 句柄。
- `ID3D11Fence::CreateSharedHandle` 取句柄；不带共享标志时返回 `E_INVALIDARG`。
- `ID3D11Device5::OpenSharedFence` 按 NT 句柄打开；它要求设备是 `ID3D11Device5`。
- `ID3D11DeviceContext4::Signal` 与 `Wait` 在上下文上发出 GPU 信号与等待；`GetCompletedValue` 读当前值。
- 开发板实测：`ID3D11Device5::CreateFence(D3D11_FENCE_FLAG_SHARED)` 与 `ID3D11Fence::CreateSharedHandle` 成功；OpenCL 按 NT 句柄导入后四遍互发互等通过（既有驱动包的记录见 [共享栅栏的测试](testing.md) 的"开发板验证记录"）。

## 跨适配器标志

- `D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER` 与 `D3D11_FENCE_FLAG_SHARED_CROSS_ADAPTER` 只在 API 一侧；DDI 的栅栏标志没有这一位，运行时不把它交给驱动。
- 开发板实测 `CreateFence(D3D12_FENCE_FLAG_SHARED | D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER)` 返回 `hr=0x00000000`，探针只记录。
- 跨适配器纹理的能力回答归共享资源：`CrossNodeSharingTier=0`、`CrossAdapterRowMajorTextureSupported=0`；栅栏没有单独的能力位。

## 开发板实测值

- D3D11 与 D3D12 互开栅栏：`fence_11_to_12` 与 `fence_12_to_11` 在两个架构、两个适配器上都 `PASS`，`open_hr=0x00000000`、`early_wait=258`、`completed12=1 completed11=1 diff=0`。
- `fence_child`：父进程与子进程的栅栏打开成功，子进程在自己的队列上等 1，在两个架构上都通过（`RESULT pass=8 fail=0 exit=0`，子进程 `PASS step=all completed=2`、`diff=0`）。早期包里的失败在子进程打开共享提交缓冲（`D12P-SHAREFENCECHILD fence_child FAIL step=open_buffer hr=0x887a0005`），与栅栏无关，已随共享缓冲实现而通过。
- `fence_cross_adapter`：`flags=0x3 hr=0x00000000`。
- 建成行：`pfnCreateFence: fence <地址> created: fence value 0x<值>, monitored value 0x<值>, flags 0x<值>, FenceValue=0x<地址> MonitoredValue=0x<地址>`；两个地址为 0 时同一行末尾加 `: the runtime did not map a GPU address for this fence`。
- D3D12 运行时建的共享栅栏，建成行原文（硬件调度关闭）：`pfnCreateFence: fence 0000019B4C1B1B90 created: fence value 0x0, monitored value 0x0, flags 0x1, FenceValue=0x0 MonitoredValue=0x0: the runtime did not map a GPU address for this fence`。两个地址都是 0：运行时没有为这个栅栏映射 GPU 地址；按 `NoGPUAccess=1` 能打开它，见[设备与显存的共享栅栏](../../../umd-common/kmod-win/sync/platform.md)。
