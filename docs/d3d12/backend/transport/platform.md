# D3D12 回调传输的平台事实

本文件写 D3D12 运行时给的两张回调表的实测内容、运行时句柄从哪里来，以及只能在开发板上查清的几项。本模块怎么做见 [design.md](design.md)，电脑上的检查见 [testing.md](testing.md)。

## 运行时给哪一套回调

- `CreateDevice` 同时给两张表：设备回调表 `pKTCallbacks` 与核心层回调表的联合体 `p12UMCallbacks` `[SDK: um/d3d12umddi.h:2655-2668]`。两套都给出时运行时要求驱动用哪一套，未查到依据。
- 本模块每个入口走哪张表是固定的，没有开关（路由表见 [design.md](design.md)）。

开发板上实测（包 30.0.1107.1908；两个架构、当时的环境变量 `RK_D3D12_KTCB` 设与不设、`RK_D3D12_SHADER_MODELS_6_0_ONLY=1`，六次结果相同；原文 `31-d3d12-*.txt`、`32-ktcb-*.txt`、`33-sm60-*.txt`）：

| 配置 | 日志里的版本与项数 | 两张表的分页队列两项 | 结果 |
|---|---|---|---|
| `RK_D3D12_KTCB` 未设 | `0x0062`（`0062`）；核心层回调表里的入口均非 NULL（当时的实现用 7 项，驻留与分页队列两项不用）；同表的分页队列两项为 NULL | 核心层两项 NULL；设备回调表的两项非 NULL（上一张单实测其余 17 项非 NULL） | 当时的实现拒绝建设备（下面两行）；建拆页队列改走设备回调表之后的结果见 [testing.md](testing.md) 的验证记录 |
| `RK_D3D12_KTCB=1` | 同上 | 同上 | 同上 |

```
MESA: error: pan_wddm_xport_d3d12: core-layer callbacks version 0x0062 (0062) has NULL pfnCreatePagingQueueCb, cannot create the device
MESA: error: pan_wddm_xport_d3d12: core-layer callbacks version 0x0062 (0062) has NULL pfnDestroyPagingQueueCb, cannot create the device
D12P-CREATE a1 via=dxgi fl=1_0_core hr=0x80004005 loaded=sechost.dll,advapi32.dll,D3D12Core.dll,rk3588gpu_umd12.dll,rk3588gpu_umd12_arm64.dll unloaded=rk3588gpu_umd12.dll
```

- 结论：D3D12 运行时不把分页队列交给核心层回调。`0062` 表的这两项为 NULL（开发板实测，六次相同），同一张表的其余项非 NULL；设备回调表的 `pfnCreatePagingQueueCb` 与 `pfnDestroyPagingQueueCb` 非 NULL（上一张单实测另外两项分配入口为 NULL、其余 17 项非 NULL）。运行时不建分页队列，也不经建设备参数交给驱动（`D3D12DDIARG_CREATEDEVICE_0003` 没有该字段）。实现因此把这两项固定走设备回调表，首参用运行时设备句柄。
- 由于旧实现拒绝建设备，进程走不到 `pfnCreateDevice` 的第 2 步，也走不到 `Type=1002`。`-devloop 50`：`ok=0 first_fail=0:0x80004005 handles=143->143`；建设备失败之后每次重试都在第 1 步退出，句柄数不增长，也没有私有字节增长。

## 运行时句柄从哪里来

建上下文、拆上下文与建硬件队列的首参是运行时命令队列句柄 `[SDK: um/d3d12umddi.h:2562-2570、7172-7175]`。驻留、让出与收回走设备回调表，分页队列在调用方的结构里，是 kmod 的内核分页队列 `[SDK: um/d3dumddi.h:4371]`；分页队列的建与销同样走设备回调表，只收运行时设备句柄。

| 句柄 | 运行时在哪一步交给驱动 |
|---|---|
| 运行时命令队列句柄 `D3D12DDI_HRTCOMMANDQUEUE` | D3D12 命令队列建成时，作为 `PFND3D12DDI_CREATECOMMANDQUEUE_0023` 的第四个参数 `[SDK: um/d3d12umddi.h:5160]` |
| 运行时分页队列句柄 `D3D12DDI_HRTPAGINGQUEUE` | D3D12 API 的驻留与收回调用：`D3D12DDIARG_MAKERESIDENT_0001.pRTPagingQueue`、`D3D12DDIARG_RECLAIMRESOURCES_0001.pRTPagingQueue` `[SDK: um/d3d12umddi.h:494-508、545-554]` |

- 微软示例的驱动在应用级驻留里把运行时分页队列句柄原样转给核心层回调 `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:878]`；本驱动由 D3D12 前端做这件事，不经本传输。示例自己建分页队列时走设备回调表，首参给的是运行时设备句柄 `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Device.cpp:46]`。
- 运行时命令队列句柄按队列登记：建队列时，建队列的一方在建设之前调 `pan_wddm_xport_d3d12_queue_begin` 登记该队列的句柄，建完调 `pan_wddm_xport_d3d12_queue_end`；只有登记线程在区段内建的上下文取得它，区段外建上下文被拒绝。每个上下文按组 id 记下建成时用的句柄，建硬件队列与拆上下文用记下的那个。
- kmod 的分页队列由设备回调表建，得到的是内核分页队列句柄，与运行时分页队列句柄不是同一个对象；kmod 的驻留、让出与收回因此都带内核分页队列走设备回调表。

开发板上要查清：

| 项 | 查法 | 结果 |
|---|---|---|
| 建硬件队列走核心层之后栅栏与提交的次序 | 驱动参数 `HwSch`=2 并重启 GPU 设备，`RK_D3D12=1` 运行 `d3d12probe -cmd` 与 `d3d12probe -queue`（跨队列次序子测试）；看 `cmd_copy` 读回是否正确、栅栏等待是否先于结果到值，以及用户态日志里 `hw queue <句柄> created on context <id>, runtime command queue <句柄>` 一行的命令队列句柄非 NULL | 待填 |
| 运行时是否给出 `pfnCreateHwQueueCb` | 同上，看建设备一行的 `hw queue create uses …` | 待填 |
| 区段外建上下文的拒绝是否出现 | 任意 D3D12 探针，日志里不应有 `create context refused` | 待填 |

## 已确认与未确认

| 事实 | 状态 |
|---|---|
| `CreateDevice` 给的核心层回调表版本是四个之一 | 已确认：开发板实测为 `0x0062`（`0062`），两个架构、开关设与不设、`SHADER_MODELS_6_0_ONLY=1` 六次相同 |
| 设备回调表缺 `pfnAllocateCb` 与 `pfnDeallocate2Cb` | 已确认：开发板实测，两个架构、开关设与不设四次的拒绝行都只有这两项，其余 17 项非 NULL |
| 核心层回调表 `0062` 缺 `pfnCreatePagingQueueCb` 与 `pfnDestroyPagingQueueCb` | 已确认：开发板实测，六次的拒绝行只有这两项，同表的其余项非 NULL |
| 两张表都非空 | 已确认：设备回调表非空；核心层回调表非空，其中分页队列两项为 NULL |
| 核心层回调负责的项的返回码折算 | 按回调传输的既有规则，`D3DDDIERR_DEVICEREMOVED` 由 D3D10 用户态驱动在开发板上验过；D3D12 的同一返回码未观测 |
