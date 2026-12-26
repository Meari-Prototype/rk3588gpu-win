---
id: UMC-KMOD-SUB
title: 任务提交
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3d12.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_offline.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_offline.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue_wddm.c
  - mesa:src/panfrost/vulkan/csf/panvk_gpu_queue_wddm.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.h
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_video.h
  - driver/rk3588gpu_uapi.h
  - mesa:src/gallium/drivers/panfrost/pan_wddm_video.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video_paging.h
---
# 任务提交

上级：[kmod Windows 后端](../README.md)。

本模块把渲染命令流提交给 GPU 内核驱动：建组（WDDM 上下文）、组装提交包、发一次提交、查组状态、管 tiler heap。内核调用的通道由传输层提供。Windows 档有三份实现：KMT 传输、回调传输与 D3D12 回调传输，见[三种传输层](#三种传输层)；Linux 来宾档另有一份 dxcore 传输，四张实例的完整列表见 [D3D12 后端 › 回调传输](../../../d3d12/backend/transport/README.md)。代码约 600 行，分成两个微模块。

## 职责

- 建组与拆组：一次 `D3DKMTCreateContextVirtual` / `D3DKMTDestroyContext`；系统打开硬件调度时，建上下文带 `HwQueueSupported`（`Flags.Value = 0x10`），上下文建成后紧接着建一个硬件队列（`D3DKMTCreateHwQueue`），拆组时先拆队列再拆上下文（`D3DKMTDestroyHwQueue`）。组参数整块放在私有数据 `RKG_CTX_PRIV` 里，见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_create`、`pan_wddm_kmod_group_destroy`。
- 提交：系统未打开硬件调度时一次 `D3DKMTSubmitCommand`，提交包整块放在私有数据 `RKG_SUB_PRIV` 里，携带一到八条命令流；打开时改为每条流一次 `D3DKMTSubmitCommandToHwQueue`，私有数据只带一条子队列，进度栅栏值在取号的同一个临界区里填进 `HwQueueProgressFenceId`。见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit`、`group_submit_hwq`、`pan_wddm_kmod_hwq_progress_submit` 与[硬件队列](../hwq-native/design.md#UMC-KMOD-HWQ-SUBMIT%20经硬件队列提交)。
- 组状态：Escape `GROUP_GET_STATE`，出参为组状态与致命队列号，设备丢失的判定经它，见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_get_state`。
- tiler heap：Escape `TILER_HEAP_CREATE` / `TILER_HEAP_DESTROY`，出参为 heap 句柄与两个 GPU 地址，见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_tiler_heap_create`、`pan_wddm_kmod_tiler_heap_destroy`。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 组与提交 | `UMC-KMOD-SUB-GROUP` | 建组、拆组、一次提交、组句柄换回运行时句柄、提交包与等待/信号顺序 | `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_create`、`pan_wddm_kmod_group_destroy`、`pan_wddm_kmod_group_submit`、`pan_wddm_kmod_group_runtime_handle` |
| 组状态与失败处理 | `UMC-KMOD-SUB-STATE` | 组状态 Escape、tiler heap、内核返回码折算与上层消费 | `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_get_state`、`pan_wddm_kmod_group_get_state_nt`、`pan_wddm_kmod_tiler_heap_create`、`pan_wddm_kmod_tiler_heap_destroy`、`submit_nt_ret` |

## 一次提交的路径

Vulkan 驱动（PanVK）一次 `vkQueueSubmit` 到 GPU 内核驱动的调用序列见 `panvk_vX_gpu_queue.c` 的 `panvk_per_arch(gpu_queue_submit)`：

1. 冲洗 BO 映射的待同步项（`pan_kmod_flush_bo_map_syncs`）。
2. GPU 侧等待：本批的全部等待对象一次 `WaitForSynchronizationObjectFromGpu` 交给同步模块；分页点也并进这次等待（见[设备与显存](../device-memory/README.md)）。
3. 提交：`pan_wddm_kmod_group_submit`，一次至多八条流，超过八条按顺序拆成多次调用。未打开硬件调度时多条流进同一个提交包；打开时同一次调用按流拆成多条队列提交，组内多流在同一个硬件队列上依次执行，进度栅栏值逐条加一。切过段的命令缓冲每段单独一个包：段边界上的流之后不再与下一段同包，使这一段完成时系统的进展与超时按段计。

4. GPU 侧信号：提交之后逐个 `SignalSynchronizationObjectFromGpu`。

D3D 用户态驱动的提交由 Gallium 的批次提交路径驱动：先把 `drm_panthor_queue_submit` 数组搬成流数组，再调同一个提交入口，见 `pan_csf.c` 的 `csf_submit_gsubmit`；提交之后发 GPU 信号、记录 VM 时间线新点，提交失败时解锁回原点、栅栏不变，已提交的不回滚。

命令流本身由上游 mesa 的 CSF 指令生成器产出，本项目不改；提交时给出的是进程 GPU 地址空间里 64 字节对齐的流地址与字节数，见 `pan_wddm_kmod.h` 的 `pan_wddm_queue_stream`。流按 `queue_index` 进组内的子队列（0 = 顶点/曲面细分，1 = 片元，2 = 计算，见 `panvk_queue.h` 的 `enum panvk_queue_index`）；GPU 内核驱动按子队列建作业、写命令环、写门铃寄存器，见[命令环与门铃](../../../kmd/scheduling/rings/README.md)与[调度与提交](../../../kmd/scheduling/README.md)。

## 三种传输层

传输层是内核调用的通道：函数表 `struct pan_wddm_xport` 列出后端用到的全部内核调用。Windows 档的三份实现，内核调用来源不同：

| 项 | KMT 传输 | 回调传输 | D3D12 回调传输 |
|---|---|---|---|
| 使用者 | Vulkan 驱动 | D3D 用户态驱动 | D3D12 用户态驱动 |
| 内核调用的来源 | 直调 `D3DKMT*` | 运行时给的设备回调表 `D3DDDI_DEVICECALLBACKS` 与适配器回调表 `D3DDDI_ADAPTERCALLBACKS` | 回调传输，另加核心层回调表 `D3D12DDI_CORELAYER_DEVICECALLBACKS_XXXX` |
| 设备建立 | 自己枚举适配器、`D3DKMTOpenAdapterFromLuid`、`D3DKMTCreateDevice` | D3D 运行时代办；驱动用运行时给的句柄与回调表建 kmod 设备，见 `d3d10_panfrost.c` 与 `pan_wddm_xport.h` | 与回调传输相同，另传入核心层回调表与协商到的版本，见 `pan_wddm_kmod.h` 的 `pan_wddm_kmod_dev_create_from_d3d12` |
| 组句柄 | `D3DKMT_HANDLE` 32 位内核句柄，直接对外 | 运行时上下文句柄是指针宽 `HANDLE`，传输内用 64 槽映射换成 32 位序号（序号 = 槽下标加 1），见 `pan_wddm_xport_d3dddi.c` 的 `rt_ctx_insert`、`rt_ctx_lookup` | 同回调传输 |
| 提交调用 | 未打开：`D3DKMTSubmitCommand`，传输填 `BroadcastContextCount=1` 与广播句柄；打开：每条流一次 `D3DKMTSubmitCommandToHwQueue`，传输填 `hHwQueue` | 未打开：`pfnSubmitCommandCb`，传输反查 `HANDLE` 填广播数组，逐位复制 `NullRendering`，见 `pan_wddm_xport_d3dddi.c` 的 `rt_submit_command`；打开：`pfnSubmitCommandToHwQueueCb`，传输填指针宽的 `hHwQueue` 与进度栅栏值，见同一文件的 `rt_submit_command_to_hw_queue` | 同回调传输 |
| Escape | `D3DKMTEscape`，`hContext` 截断到 32 位 | `pfnEscapeCb`，首参为运行时适配器句柄，`D3DDDICB_ESCAPE.hDevice` 必须填运行时设备句柄，内核按它定位，见 `pan_wddm_xport_d3dddi.c` 的 `rt_escape` | 同回调传输 |
| 返回码 | `NTSTATUS` 原样 | 回调回 `HRESULT`，传输折算成 `NTSTATUS`（见 [design.md](design.md) 的失败处理） | 同回调传输 |
| 适配器与设备建拆五入口 | 有 | 无，置 NULL；运行时不给这些回调，见 `pan_wddm_xport_d3dddi.c` 的 `pan_wddm_kmod_dev_create_from_rt` | 无，置 NULL |
| 核心层回调的十项 | 无 | 无 | 有：建上下文、拆上下文、建分页队列、拆分页队列、驻留、逐出、让出、收回、建分配、拆分配 |

Windows 档的三份实现同一个函数表 `struct pan_wddm_xport`（`pan_wddm_xport.h`），消费代码（提交层、栅栏原语）仅经函数表调用，不直接调内核接口。

D3D12 运行时在建设备时给驱动两套回调。设备回调表与 D3D10/11 是同一张；核心层回调表只有 D3D12 有。D3D12 回调传输因此叠在回调传输之上：

- 十项调核心层回调：建上下文、拆上下文、建分页队列、拆分页队列、驻留、逐出、让出、收回、建分配、拆分配。这十项在两张表里都有，D3D12 的核心层回调是 D3D12 的分配、上下文与驻留语义专用的那一套。
- 十项之外的 18 个入口转发给回调传输，仅把上下文换成回调传输的上下文，参数与返回值原样传。因此这些入口的返回码折算、32 位组句柄与运行时上下文句柄的映射、硬件队列缺项的处置与回调传输相同。

核心层回调表按 `CreateDevice` 协商到的版本读，版本取 `0003`、`0022`、`0050`、`0062` 之一，其余版本拒绝建设备并写出取值。四个版本各有哪些成员、建设备与拆除的次序，见 [D3D12 回调传输](../../../d3d12/backend/transport/README.md)。

限制：核心层回调的参数结构（`D3D12DDICB_*` 与几个 `D3DDDICB_*`）尚未誊写，十项的指针仅用于判断运行时给了哪几项，这十项的入口当前调回调传输的实现，行为与回调传输相同。逐出（`pfnEvictCb`）在函数表里没有对应入口，它的指针仅存在传输上下文里，让出与收回只经 `offer_allocations` 与 `reclaim_allocations`。

D3D12 用户态驱动还没有代码，本传输尚无调用方：应用在本项目的适配器上建 D3D12 设备时，`D3D12CreateDevice` 返回 `0x887a0004`（`DXGI_ERROR_UNSUPPORTED`），见 [D3D12 驱动 › 现状](../../../d3d12/README.md#现状)。

## 不连适配器的离线传输

编译器插件必须能在没有适配器、没有显示栈的机器上编译着色器 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:298-301]。为此另有一张实现同一函数表的离线传输（`pan_wddm_offline.c`、`pan_wddm_offline.h`）：它不打开适配器，把后端用到的内核调用换成主机内存与假句柄。

| 项 | 离线传输的做法 |
|---|---|
| 设备查询 | `DEV_QUERY` 四类按开发板实测值回答：GPU 号 `0xa8670005`、核心掩码 `0x50005` 与其余字段与单测的假 kmod 设备逐字段相同 |
| 适配器与设备 | 不打开适配器；枚举适配器返回 `-1`，同时把数组写空指针、个数写 0；打开适配器、建设备、拆设备、关适配器、查适配器信息、查显存信息、查资源信息、打开资源与按名字打开 NT 句柄的入口返回 `STATUS_NOT_SUPPORTED`。每个入口仅在第一次写一行带入口名的原因，枚举适配器那一行的入口名是 `enum_adapters` |
| 分配 | 主机内存，64 字节对齐；`Lock2` 交出它的地址 |
| GPU 虚拟地址 | 从 `0x0000010000000000`～`0x0000020000000000` 的区间按 4 KiB 页递增发放，不复用；显式地址原样返回 |
| 上下文与硬件队列 | 建拆给递增的假句柄 |
| 提交与同步 | 提交只计数，不执行；监视栅栏在 GPU 信号时立即写成提交的值；驻留、让出、收回与页表更新一律成功 |
| 共享与视频 | 相关入口返回 `STATUS_NOT_SUPPORTED`，同一入口只写一次原因 |
| 线程 | 插件由编译运行时从多个线程调用，句柄发放与计数都在锁里 |

- 用法：`pan_wddm_offline_xport_create` 建一张表，把返回的指针原样作为 `xctx` 交给 `pan_wddm_kmod_dev_create_with_xport`；设备销毁之后调 `pan_wddm_offline_xport_destroy` 放掉表。
- 两个公开入口 `pan_wddm_offline_xport_destroy` 与 `pan_wddm_offline_counts` 先核传输类型：表的 `enum_adapters` 不是离线传输自己的 `offline_enum_adapters` 时，写一行原因（入口名、表的地址、字段 `enum_adapters`）、什么都不做，`pan_wddm_offline_counts` 不写出参；同一原因只写第一次，此后只计数。别的传输表（例如 KMT 传输的常量表）没有离线传输的私有状态，按离线传输加锁或释放会写进只读数据或越界。
- 局限：提交不执行，GPU 读回的内容不可信；VM 与组状态的查询按"没有故障、队列空闲"回答。这份传输只供编译使用，不能当作 GPU 执行过的结果。
- 与开发板上的三份传输的区别：它不是内核调用的通道，没有 `D3DKMT*` 或运行时回调的调用；同一份函数表让后端的提交层与栅栏原语不改一行即可工作。

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 适配器打开、分配、GPU 地址映射 | [设备与显存](../device-memory/README.md) |
| 栅栏原语、CPU/GPU 等待与信号的语义 | [同步](../sync/README.md) |
| `RKG_CTX_PRIV`、`RKG_SUB_PRIV` 的字段定义与内核侧校验 | [上下文与提交私有数据](../../../kmd/uapi/submit-private-data/README.md) |
| 作业生成、命令环写入、完成上报 | [调度与提交](../../../kmd/scheduling/README.md) |
| VidSch 提交顺序、正在执行的深度、fence 号分配 | [dxgkrnl 的提交规则](../../../external/dxgkrnl/scheduling.md) |
| CS 指令流的生成 | 上游 mesa 的 `cs_builder`（PanVK 与 Gallium 各自的命令缓冲编码，本项目没改） |

## 代码位置

| 内容 | 位置 |
|---|---|
| 组、提交、组状态、tiler heap 的实现 | mesa 源码 `src/panfrost/lib/kmod/pan_wddm_kmod_submit.c` |
| 传输层函数表与三份实现 | `src/panfrost/lib/kmod/pan_wddm_xport.h`、`pan_wddm_xport_kmt.c`、`pan_wddm_xport_d3dddi.c`、`pan_wddm_xport_d3d12.c` |
| 不连适配器的离线传输 | `src/panfrost/lib/kmod/pan_wddm_offline.c`、`pan_wddm_offline.h` |
| 回调表与 `D3DDDICB_*` 参数结构的誊写 | `src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c` 头部（WDK `d3dumddi.h` 按成员誊写） |
| 组与提交的调用方 | `src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c`（Vulkan）、`src/gallium/drivers/panfrost/pan_csf.c`（D3D 用户态驱动的 Gallium 侧） |
| 共享契约头（结构与常量原型） | 主仓库 `driver/rk3588gpu_wddm.h`、`driver/rk3588gpu_uapi.h`，GPU 内核驱动与本文件共用 |

## 依赖

- 依赖[设备与显存](../device-memory/README.md)（BO 与映射）、[同步](../sync/README.md)（等待与信号原语）。
- 被 Vulkan 驱动与 D3D 用户态驱动的 Gallium 侧依赖；两者都只经 `pan_wddm_kmod_group_*` 接口提交。
- GPU 内核侧的对接方是 GPU 内核驱动的上下文 DDI 与提交 DDI，见 [GPU 内核驱动](../../../kmd/README.md)。

## 测试

- 单元测试 `pan_wddm_xport_d3dddi`（仅在 x64 主机运行）：假回调驱动，覆盖返回码折算表、回调出参是 64 位 `HANDLE` 而对外是 32 位序号、提交的广播句柄不截断、`DEVICEREMOVED`/`ACCESSDENIED`/`INVALIDARG`/`E_PENDING` 四码经真实提交路径折算成约定返回值，见 `pan_wddm_xport_d3dddi_test.c`；注册见 `src/panfrost/lib/kmod/meson.build`。
- 单元测试 `pan_wddm_kmod_paging`：覆盖提交入口在让出状态下的拒绝分支，见 `pan_wddm_kmod_paging_test.c`。
- 单元测试 `pan_wddm_offline`：把 KMT 传输的常量表 `pan_wddm_xport_kmt` 交给离线传输的两个公开入口，各调两次：`pan_wddm_offline_counts` 不写出参（哨兵字节不变），`pan_wddm_offline_xport_destroy` 不释放这张表，原因行只写一次；不核传输类型时前者对只读数据加锁，进程崩溃。离线传输自己的表回建表之后的初值并正常释放；空指针时两个入口什么都不做。见 `pan_wddm_offline_test.c`。
- 开发板：`vkcompute` 经完整提交路径（建组、提交计算流、fence 等待、读回），`dispatch` 与 `fill+copy` 均 PASS。
