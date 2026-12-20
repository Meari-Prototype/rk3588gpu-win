# 共享栅栏的设计

本文件写 D3D12 与 D3D11 的栅栏在运行时、驱动与内核之间怎样分工，共享的 NT 句柄怎样变成两个进程、两种 API 都能等的对象，跨适配器标志在哪里回答，以及 kmod 的共享栅栏现状。入口与日志行见 [reference.md](reference.md)，dxgkrnl 与开发板的规则见 [platform.md](platform.md)。

## 运行时与驱动的分工

### D3D12 一侧

D3D12 的栅栏是监视栅栏。运行时经 `D3D12DDIARG_CREATE_FENCE` 交给驱动一个 `D3D12DDI_FENCE`，里面是两个 GPU 地址与标志 [SDK: um/d3d12umddi.h:1594-1598]。运行时自己建栅栏、自己用：

- GPU 侧的 `Signal` 与 `Wait` 由运行时在队列的上下文上发出。
- CPU 等待由运行时自己做，时钟校准也由运行时经内核取。
- 栅栏的当前值放在运行时映射的两个地址里，由 GPU 写 `FenceValue`、由 dxgkrnl 推进 `FenceMonitoredValue`。

驱动因此只做三件事：

1. 保存运行时给的两个 GPU 地址与标志，供开发板上核对。
2. 在 `pfnSignalFence` 与 `pfnWaitForFence` 上校验队列与栅栏句柄，不改 `PhysicalAdapterMask`。
3. 把每个栅栏记进同步对象的未释放计数，拆栅栏时减回。

驱动不建内核对象，也不读写两个地址指向的内存。

### D3D11 一侧

`ID3D11Device5::CreateFence` 由 D3D11 运行时建同样的监视栅栏；`ID3D11Fence::CreateSharedHandle` 把栅栏交出 NT 句柄；`ID3D11Device5::OpenSharedFence` 按句柄打开另一个进程或另一个 API 建的栅栏。GPU 信号与等待由 D3D11 运行时经 `ID3D11DeviceContext4::Signal` 与 `Wait` 排在上下文上；CPU 等待与当前值由 `ID3D11Fence::GetCompletedValue` 与 `SetEventOnCompletion` 提供。

两条 API 的栅栏落到内核里是同一个监视栅栏对象。两个进程、两种 API 打开同一个 NT 句柄时，等的是同一个计数值；各自运行时在自己的上下文上发出 GPU 信号与等待，由 dxgkrnl 推进监视栅栏。

## 内核里的监视栅栏

监视栅栏由 dxgkrnl 推进，GPU 内核驱动不写栅栏值，也不建栅栏对象 [参考: docs/kmd/scheduling/fences/README.md]。GPU 侧写入的是显示或 3D 引擎的时间戳，dxgkrnl 按页表与分页队列的进度更新监视值；队列提交里的 `Signal` 与 `Wait` 由运行时的上下文命令完成。内核驱动只按作业的 seqno 上报完成，与监视栅栏是两条独立的链路 [参考: docs/kmd/scheduling/fences/design.md]。

因此 D3D12 驱动保存的两个地址可能是 0：运行时按 `NoGPUAccess` 建一个不需要 GPU 地址的栅栏，或打开一个由 dxgkrnl 完全接管的共享栅栏时，映射可能不给地址。建成行把两个地址都写出，任一为 0 时写明原因，开发板上据此分辨。开发板实测：D3D12 运行时建的共享栅栏（硬件调度关闭）两个地址都是 0，`pfnCreateFence` 收到 `FenceValue=0x0 MonitoredValue=0x0`。

## 跨适配器的标志

`D3D12_FENCE_FLAG_SHARED`（0x1）、`D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER`（0x2）与 `D3D12_FENCE_FLAG_NON_MONITORED`（0x4）只在 API 一侧 [SDK: um/d3d12.h]。DDI 的 `D3D12DDI_FENCE_FLAGS` 只有 `NONE` 与 `BOTTOM_OF_PIPE` 两位 [SDK: um/d3d12umddi.h:1580-1584]，运行时不把 API 的共享位与跨适配器位交给驱动。

本驱动对跨适配器标志的回答是：

- 建栅栏时 `Flags` 只收 0 与 1；API 的共享位与跨适配器位不进 DDI。
- `d3d12probe -sharefence` 的 `fence_cross_adapter` 用 `D3D12_FENCE_FLAG_SHARED | D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER` 建栅栏，开发板实测 `flags=0x3 hr=0x00000000`，只记录、不判。这说明运行时接受在单适配器上建带跨适配器共享标志的栅栏；真正的跨适配器等值使用不在本模块验证。
- 跨适配器纹理的形状与能力回答归共享资源：`CrossNodeSharingTier=0`、`CrossAdapterRowMajorTextureSupported=0`，跨适配器纹理拒绝。栅栏没有单独的能力位。

## kmod 的共享栅栏

D3D 运行时建的栅栏不经过 kmod，kmod 自己那一套共享栅栏也与它们不是同一个建法：

- 共享栅栏的内核对象由 dxgkrnl 管理，NT 句柄指向这个对象；D3D12 与 D3D11 的运行时按句柄打开它，GPU 信号与等待由运行时发出。
- kmod 建栅栏固定用 `D3DDDI_MONITORED_FENCE` 加 `NoGPUAccess=1`，不要 GPU 虚拟地址；打开共享栅栏时也先用同一位，必须与建侧的 `Flags.NoGPUAccess` 一致。位不一致时打开会回 `0xC000000D`，kmod 这时按 `Flags=0` 再开一次。
- 开发板实测：D3D12 运行时在本适配器上建的共享栅栏不映射 GPU 地址（硬件调度关闭），kmod 按 `NoGPUAccess=1` 一次打开成功，按 `=0` 回 `0xC000000D`。两种建法都能打开，kmod 按 `=1` 被拒时按 `=0` 再开；第一次被拒不算失败，不写行。D3D11 一侧 `ID3D11Device5::CreateFence` 建的栅栏带哪些标志、按哪种标志打开成功，开发板上没有读数。OpenCL 与 Vulkan 导入 D3D12 栅栏的规则与开发板结果见[设备与显存的共享栅栏](../../../umd-common/kmod-win/sync/design.md)的"共享栅栏"。
- 本模块的 `pfnCreateFence` 只收运行时交下的两个地址与标志，不经过 kmod。原生栅栏（硬件调度路径的栅栏）归队列的硬件调度部分，与共享栅栏不是同一个对象。

规则与失败码见 `pan_wddm_fence.c` 的 `pan_wddm_fence_create`、`pan_wddm_fence_open_shared` 与[设备与显存的共享栅栏](../../../umd-common/kmod-win/sync/design.md)的"共享栅栏"。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只保存两个地址与标志，不建内核对象 | 运行时自己做 GPU 信号、GPU 等待与 CPU 等待，驱动没有要交内核的动作 | 为每个栅栏建一个同步对象 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandQueueDdi.cpp:43-58] |
| `FenceCount` 只收 1 | 本驱动只有一个节点；运行时的多节点数组不会出现 | 收下多个再取第一项 | [推断] |
| `Flags` 只收 `NONE` 与 `BOTTOM_OF_PIPE` | DDI 头只有这两位；API 的共享位与跨适配器位不到驱动 | 收下未知位再忽略 | [SDK: um/d3d12umddi.h:1580-1584] |
| 建成行写出两个地址与为 0 的原因 | 打开的共享栅栏可能是另一个进程的内核对象，运行时交下的地址可能为 0；没有地址时开发板上无法判断是共享栅栏还是桩 | 只写栅栏对象、值与标志 | [推断] |
| 不改 `PhysicalAdapterMask` | 它是输出；本驱动只有一个节点 | 写 0 或写 1 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandQueueDdi.cpp:43-58] |
| D3D11 与 D3D12 的栅栏互开用 NT 句柄 | 两边运行时都能按句柄打开同一个监视栅栏；驱动不需要参与 | 驱动自建一个跨 API 的同步对象 | [SDK: um/d3d11_4.h]、[SDK: um/d3d12.h] |
