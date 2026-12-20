---
id: D12-SHR-FENCE
title: 共享栅栏
paths:
  - mesa:src/panfrost/d3d12/d3d12_fence.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fence_test.c
  - mesa/tests/d3d12probe/d3d12probe_sharefence.h
---
# 共享栅栏

D3D12 运行时建的栅栏可以由另一个进程、或同一进程的 D3D11 设备按 NT 句柄打开，互发互等。驱动在 D3D12 一侧只保存运行时交下的两个 GPU 地址与标志；栅栏对象由运行时建、内核的监视栅栏由 dxgkrnl 推进。共享堆与资源见[共享堆与资源](../shared-resources/README.md)。

## 本目录的文件

- [design.md](design.md)：运行时与驱动的分工（D3D12 与 D3D11 两侧）、内核里的监视栅栏、跨适配器标志、与 kmod 共享栅栏的关系。
- [reference.md](reference.md)：D3D12 的五个入口、D3D11 的建与打开接口、日志行。
- [platform.md](platform.md)：dxgkrnl 的监视栅栏规则、NT 句柄的语义、开发板事实。
- [testing.md](testing.md)：单测、探针 `-sharefence` 的判定与开发板验证记录。

## 职责

- 负责：`pfnCreateFence`、`pfnDestroyFence`、`pfnSignalFence`、`pfnWaitForFence` 与 `pfnCalcPrivateFenceSize` 的校验、保存与计数。
- 负责：建成行写出 `FenceValue` 与 `MonitoredValue` 两个地址的原值，任一为 0 时写明"运行时没有为这个栅栏映射 GPU 地址"，供开发板上分辨按 `NoGPUAccess` 建的栅栏被打开的情形。
- 不负责：栅栏对象的创建与推进。D3D12 与 D3D11 的栅栏都由各自的运行时在监视栅栏上建出，GPU 信号与等待由运行时在队列的上下文上发出，监视栅栏由 dxgkrnl 推进。
- 不负责：kmod 的共享栅栏打开。kmod 先按 `NoGPUAccess=1` 打开，被拒再按 `=0`；开发板实测 D3D12 运行时建的栅栏不映射 GPU 地址，按 `=1` 打开。OpenCL 与 Vulkan 导入 D3D12 栅栏的规则与开发板结果见[设备与显存的共享栅栏](../../../umd-common/kmod-win/sync/design.md)的"共享栅栏"。
- 不负责：原生栅栏（硬件调度路径的栅栏），归队列的硬件调度部分。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_fence.c`、`.h` | 五个 D3D12 入口、对象字段与建成行 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fence_test.c` | 单测：两个地址为 0 与非 0、标志、信号与等待的校验 |
| 探针的 `mesa/tests/d3d12probe/d3d12probe_sharefence.h` | `-sharefence` 的四个子测试 |
| D3D11 一侧 | `ID3D11Device5::CreateFence`、`ID3D11Fence::CreateSharedHandle`、`ID3D11Device5::OpenSharedFence`，都在运行时 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[系统组件验证](../../system-layers/README.md)（`D12-LAYR`）
<!-- docs-tree:deps:end -->
