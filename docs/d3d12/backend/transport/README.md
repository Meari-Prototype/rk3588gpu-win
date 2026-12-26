---
id: D12-PVK-XPORT
title: D3D12 回调传输
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3d12.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3d12_test.c
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# D3D12 回调传输

D3D12 运行时另给一套核心层回调。上下文、硬件队列与分配经这一套建，其余沿用设备回调表。

## 职责

- 负责：实现 D3D12 用的那份传输 `struct pan_wddm_xport`，它叠在回调传输之上。D3D12 运行时在建设备时给驱动两套回调：设备回调表 `D3DDDI_DEVICECALLBACKS`，与 D3D10/11 相同；核心层回调表 `D3D12DDI_CORELAYER_DEVICECALLBACKS_XXXX`，只有 D3D12 有。
- 负责：按协商到的版本读核心层回调表，确认必备的四项（建拆上下文、建拆分配）都在；缺项、版本不在四个版本里或是 `0003`、指针为 NULL 时拒绝建设备并写出原因。
- 负责：每个入口走哪张回调表按对象归属固定（路由表见 [design.md](design.md)）：建拆上下文与建硬件队列走核心层、首参是运行时命令队列句柄；建拆分配走核心层；拆硬件队列对核心层建出的队列直接成功、不转发 `pfnDestroyHwQueueCb`，只有旧式回落队列真拆；其余入口转给回调传输，两份传输的行为在这些入口上逐字节相同。
- 负责：设备建立的入口 `pan_wddm_kmod_dev_create_from_d3d12` 与传输上下文的释放，次序与回调传输一致。
- 不负责：设备回调表本身的实现（19 个入口怎样调运行时），归[任务提交](../../../umd-common/kmod-win/submission/README.md)（`UMC-KMOD-SUB`）。
- 不负责：由运行时句柄建内部的 PanVK 实例与设备，归[内部设备](../device-mode/README.md)（`D12-PVK-DEV`）。
- 不负责：D3D12 的 `CreateDevice` 什么时候调本模块的入口、失败时写哪个步骤，归[设备创建与销毁](../../loading/device/README.md)（`D12-LOAD-DEV`）。
- 不负责：分配、驻留、让出与收回的上层语义（哪些堆要驻留、何时让出），归[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）。
- 不负责：运行时命令队列句柄从哪来，归[队列与同步](../../queues/README.md)（`D12-QUE`）；本模块只收下并转发。应用级驻留用的运行时分页队列句柄由[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）直接交给核心层回调，不经本模块。

## 两套回调各管哪些项

| 回调表 | 供哪些入口 | 依据 |
|---|---|---|
| 核心层回调表 `D3D12DDI_CORELAYER_DEVICECALLBACKS_XXXX` | 建上下文、拆上下文、建硬件队列（`0050` 版起）、建分配、拆分配；核心层建出的硬件队列由运行时销毁，拆入口不转发设备回调表 | 首参是运行时命令队列句柄的对象经它建 `[SDK: um/d3d12umddi.h:2562-2570、7172-7175]`；D3D12 运行时的设备回调表里建拆分配两项为 NULL（开发板实测） |
| 设备回调表 `D3DDDI_DEVICECALLBACKS` | 其余全部：分页队列、驻留、让出、收回、经硬件队列提交、查询适配器信息、CPU 映射、GPU 地址映射、同步对象、Escape、提交；拆硬件队列只在旧式回落队列上转发 | 与 D3D10/11 是同一张表 `[SDK: um/d3d12umddi.h:2660]`；驱动自有的分页队列与驻留经这一张 `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Device.cpp:46]` |

每个入口的首参与理由见 [design.md](design.md) 的"路由表"。

- 核心层建的硬件队列生命周期归运行时：拆入口直接返回成功、不转发 `pfnDestroyHwQueueCb`（该回调对这些句柄只回 `E_INVALIDARG`），每设备首拆写一行说明；`destroy=` 只数真被传输拒绝的拆请求。

## 运行时命令队列句柄

- 建拆上下文与建硬件队列的首参是运行时命令队列句柄，不是设备句柄 `[SDK: um/d3d12umddi.h:2562-2570]`。
- 句柄按队列经 `pan_wddm_xport_d3d12_queue_begin` 与 `pan_wddm_xport_d3d12_queue_end` 登记；区段外建上下文被拒绝并写原因。每个上下文按组 id 记下所用的句柄，建硬件队列与拆上下文取记下的那个。
- 句柄从哪里来见 [platform.md](platform.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| D3D12 的传输：核心层回调表的四个版本、路由表、核心层一侧的五项、区段与上下文记录、其余入口的转发、建立入口与上下文的释放 | mesa 的 `src/panfrost/lib/kmod/pan_wddm_xport_d3d12.c` |
| 设备回调表的实现（19 个入口）与建设备的三段（判据、建上下文、建完之后的硬件队列处置），另开放组句柄映射的登记与注销 | mesa 的 `src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c` |
| 传输的函数表 `struct pan_wddm_xport`、四张实例与区段的两个入口 | mesa 的 `src/panfrost/lib/kmod/pan_wddm_xport.h` |
| 建立入口 `pan_wddm_kmod_dev_create_from_d3d12` 与核心层回调的版本枚举 | mesa 的 `src/panfrost/lib/kmod/pan_wddm_kmod.h` |
| 本模块的单测 | mesa 的 `src/panfrost/lib/kmod/pan_wddm_xport_d3d12_test.c` |
| 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含） | mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` |

- 表中路径相对 mesa 源码树的根目录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）、[Vulkan 设备与内存](../../../vulkan/device-memory/README.md)（`VK-DEV`）
被依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）、[队列与同步](../../queues/README.md)（`D12-QUE`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：路由表、核心层回调的四个版本、核心层一侧各项调哪一个回调、运行时命令队列句柄、锁、建设备与拆除的次序、返回码折算、限制。
- [platform.md](platform.md)：运行时给的两张表的实测内容、运行时句柄从哪里来，以及待开发板填写的几项。
- [testing.md](testing.md)：电脑上的检查与验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| 传输 | `struct pan_wddm_xport`：kmod 后端用到的全部内核调用的函数表。消费代码只经它调用，不直接调内核接口。四张实例是 KMT 传输、dxcore 传输、回调传输与 D3D12 的回调传输。 |
| 回调传输 | 经 D3D 运行时给的 `D3DDDI_DEVICECALLBACKS` 实现传输的入口，D3D 用户态驱动用。 |
| 核心层回调 | `D3D12DDI_CORELAYER_DEVICECALLBACKS_XXXX`：D3D12 运行时留在用户态的另一些回调。本模块用其中的建拆上下文、建硬件队列与建拆分配。 |
| 设备回调表 | `D3DDDI_DEVICECALLBACKS` 的入口：运行时在用户态替驱动调内核。 |
| 协商版本 | 核心层回调表的版本号，取 `0003`、`0022`、`0050`、`0062` 之一。四个结构前缀相同，只在尾部追加成员。 |
