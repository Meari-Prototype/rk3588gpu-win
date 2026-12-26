---
id: D9-RES-LOCK
title: Lock 与上传
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Lock.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Lock_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoResource.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState_test.cpp
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/panfrost/lib/kmod/meson.build
---
# Lock 与上传

D3D9 的 `pfnLock`/`pfnUnlock` 在 `D3D9Resource.cpp`。锁标志到 gallium 映射位的规则与 D3D10/11 前端同一条，判定收在纯逻辑头 `D3D9Lock.h`；写锁的内容在绘制或拷贝前上传；销毁资源时前端发不发 `pfnDeallocateCb` 按本项目 kmod 的销毁归属规则定。

## 职责

- 负责：`pfnLock`、`pfnUnlock`、`pfnLockAsync`、`pfnUnlockAsync`、`pfnGetPitch`；锁标志映射、锁区校验、CPU 后备与读回两条映射路、写锁内容的上传；销毁时的分配收回判定。
- 不负责：资源的建毁与分配私有数据，归[资源与分配](../alloc/README.md)（`D9-RES-ALLOC`）；kmod 侧的 `Lock2`/`Unlock2` 与整 BO 映射缓存，归[用户态公共层 › kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）；绘制前的批量上传调用，归绘制路径。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 锁标志映射 | `D9-RES-LOCK-FLAG` | 10 个锁标志位到 `PIPE_MAP_*` 的映射、Discard 升整资源丢弃的条件、映射失败的返回码、拒绝的限频记账 | `D3D9Lock.h` 的 `PipeMapUsage`、`DiscardWholeResource`、`MapFailureStatus`、`RejectSlot`；`D3D9Resource.cpp` 的 `D3D9PipeMapUsage` |
| 锁请求的路径 | `D9-RES-LOCK-PATH` | 锁区校验与四条映射路的分流：NotifyOnly、CPU 后备、读回拷贝、直接映射；视频格式表面与压缩缓冲在子资源号校验之后、锁区校验之前转给视频一侧（锁区不参与前者的映射） | `D3D9Resource.cpp` 的 `D3D9Lock`、`D3D9ResolveNotifyLockSubResource`、`D3D9EnsureCpuBacking`；`D3D9VideoResource.cpp` 的 `D3D9VideoResourceLock` |
| 解锁与上传 | `D9-RES-LOCK-UNLK` | Unlock 的三态收尾、打包 mip 写锁的分发、autogen mip 的脏标记、异步锁的转换；解码目标的可写锁把暂存复制回去 | `D3D9Resource.cpp` 的 `D3D9Unlock`、`D3D9DistributePackedMipLock`、`D3D9LockAsync`；`D3D9VideoResource.cpp` 的 `D3D9VideoResourceUnlock` |
| 销毁时的分配收回 | `D9-RES-LOCK-DEST` | 对照 kmod 销毁归属规则判定前端发不发 `pfnDeallocateCb`，失败时保留资源 | `D3D9Lock.h` 的 `FrontendDealloc`；`D3D9Resource.cpp` 的 `D3D9DeallocateResource` |

## 锁标志到 PIPE_MAP 的映射

`D3DDDIARG_LOCK.Flags` 的 10 个位值取 SDK 头注释列 [SDK: um/d3dumddi.h:530-550]，到 `PIPE_MAP_*` 的映射与 D3D10/11 前端 `ResourceMap` 同一条规则：

| D3DDDI_LOCKFLAGS 位 | 加的 PIPE_MAP 位 | 说明 |
|---|---|---|
| `ReadOnly` | `PIPE_MAP_READ` | 与 `WriteOnly` 都置时按 `ReadOnly`（保持移植前的口径） |
| `WriteOnly` | `PIPE_MAP_WRITE` | 两个都不置时按读写映射（D3D9 的缺省锁） |
| `Discard` | `DISCARD_WHOLE_RESOURCE`（单 mip 单 array 且锁区盖满子资源）或 `DISCARD_RANGE`（其余） | 区域外的内容要保住时不升级 |
| `NoOverwrite` | `PIPE_MAP_UNSYNCHRONIZED` | 动态缓冲的不覆盖锁 |
| `DoNotWait` | `PIPE_MAP_DONTBLOCK` | 映射要等 GPU 就不等 |
| `RangeValid` / `AreaValid` / `BoxValid` / `NotifyOnly` / `MightDrawFromLocked` | 不进映射位 | 区域标志决定锁区，`NotifyOnly` 在 `D3D9Lock` 提前分流 |

- Discard 升级 `DISCARD_WHOLE_RESOURCE` 时 panfrost 可以换 BO 不等 GPU；换不成的（导入的 WDDM 分配携带 `PAN_BO_SHARED`）退化成 flush 加等待，内容与句柄都不受影响。
- 映射返回 NULL 时：携带 `DoNotWait` 返回 `D3DDDIERR_WASSTILLDRAWING`（与 `d3d9.h` 的 `D3DERR_WASSTILLDRAWING` 同值 0x8876021C，运行时原样交回应用） [SDK: um/d3dumddi.h:4716-4720][SDK: shared/d3d9.h:2006]；不携带返回 `E_FAIL`。读回路径（先 GPU 拷贝再映射）不经过 panfrost 的判忙，返回 NULL 就是真失败，照旧返回 `E_FAIL`。
- 全部 10 个标志位 1024 组合的不变量有 PC 单测（见"测试"）。

## Lock 的四条路

`D3D9Lock` 先按 `NotifyOnly` 与资源形态分流；锁区在映射前校验，越界返回 `E_INVALIDARG` 并按原因只记一次：

| 路 | 资源 | 行为 |
|---|---|---|
| NotifyOnly | managed 资源的驻留通知 | 不访问 GPU：能取到 CPU 后备就返回指针，取不到就只记账；Unlock 时置脏标记并上传 |
| CPU 后备 | 系内存、staging、不需读回的纹理与缓冲 | 直接返回后备指针；写后置 `cpu_dirty`，绘制前由 `D3D9UploadSubResource` 上传 |
| 读回拷贝 | 需读回池的读锁（渲染目标、深度模板）；CPU 映射不了的主表面的任何锁 | 先 `resource_copy_region` 拷到单采样暂存资源、flush，再映射暂存资源；Unlock 写回时反向拷回。主表面的两次拷贝都用 `blit`，暂存资源是线性暂存纹理 |
| 直接映射 | 其余携带 gallium 资源的资源 | `texture_map` / `buffer_map` 直接映射 panfrost 资源 |

- 活动映射未解锁时再次 `Lock`：缓冲的 Discard 锁先解除旧映射再重映射，其余返回 `E_INVALIDARG`。
- mip 链的系统内存纹理打包装进第 0 级后备缓冲；盖满整链的写锁按包尺寸扩后备，Unlock 时按包分发到各级（`D3D9DistributePackedMipLock`）。
- 用户内存资源（`CreateResource2` 带 `Flags2.UserMemory`，见[共享资源与显存让出](../shared-offer/README.md#CreateResource2)）走 CPU 后备一路，后备就是程序给出的内存：`Lock` 返回程序内存里的地址，行距是程序给的 `SysMemPitch`。这类资源不扩后备：扩了就换成驱动自己的内存，与程序的内存脱钩；它只有一层，也没有打包的 mip 链。
- 自建分配的交换链表面（见[资源与分配](../alloc/README.md)）经 WDDM 分配句柄导入，恒线性布局直接映射，没有暂存拷贝。主表面除外：它就绪后放光圈段 1，用户态不可映射处理不动；旧显示路径时的板上实测 `Lock2` 被拒（0xC000000D）。主表面的锁一律走读回拷贝，拷贝由 GPU `blit` 完成。判定与原因见[位块传输与填充](../blt/README.md)的"CPU 映射不了的主表面"。

## 视频格式表面与压缩缓冲的锁

视频格式表面（NV12、P010、YUY2、AYUV）与压缩缓冲不走上面四条路：`D3D9Lock` 在校验子资源号之后把请求成块转给 `D3D9VideoResource.cpp`，判据是 `D3D9VideoResourceHandlesLock`——资源带视频字段（`D3D9Resource::video`，见[资源与分配](../alloc/README.md)），或是九种压缩缓冲格式之一且设有 `DecodeCompressedBuffer` 位。`D3D9Unlock` 采用同一处分流。

| 对象 | 映射的路 | 返回的指针、行距与层距 |
|---|---|---|
| 按逻辑高度排的视频格式表面（离屏表面、纹理、视频处理的渲染目标） | 直接映射亮度平面的别名 | 该层的亮度起点；`Pitch` 是行距，`SlicePitch` 是层大小 |
| 解码目标（带 `DecodeRenderTarget` 位的 NV12、P010，按对齐高度排） | 先按平面把这一层复制进一份逻辑高度排的暂存（单层），再映射暂存 | 暂存的亮度起点；行距同上；色度平面在 行距 × Height |
| 压缩缓冲（九种格式之一、设有 `DecodeCompressedBuffer` 位，任何 Pool） | 只有 CPU 后备存储，宽度即字节数 | 后备存储里的指针；`Pitch` 与 `SlicePitch` 都回本次锁出的字节数（整块锁是后备的字节数，区间锁是区间长度，行距的规则与依据见[解码设备与帧](../../../video/dxva2/decode/design.md#压缩缓冲的锁)） |

- 解码目标为什么要复制：它的色度平面在 行距 × align(Height, 64)，而 D3D9 的 `Lock` 只返回一个指针与一个行距，程序按 行距 × Height 找色度平面。暂存按逻辑高度排，色度平面正好落在程序按 行距 × Height 计算的位置。布局仍只从 `VideoFormatLayout.h` 取：暂存的形态由 `D3D9VideoState.h` 的 `StagingShapeOf` 给出（同格式、同宽高、单层、不带解码绑定）。
- 解码目标的 `Unlock`：先 `texture_unmap`；可写锁（`WriteOnly` 与两位都不置的缺省锁）按平面把整层复制回解码目标的这一层，再放掉暂存；只读锁只放掉暂存。`NotifyOnly` 的锁不映射、不复制。
- 暂存的一次分配不带运行时资源句柄，放掉时只放平面别名；分配由 kmod 在 BO 最后一次放时按分配句柄收回，前端不发 `pfnDeallocateCb`。
- 暂存的映射要去掉 `Discard` 一类的丢弃位：内容是先复制进去的，丢掉了就没有可读的帧。其余位（读写、`NoOverwrite`、`DoNotWait`）照旧。
- 锁区（`Area`/`Box`）不改变返回的指针：视频格式表面返回整层的亮度起点，程序按自己的矩形加偏移；色度平面的位置只由行距与 Height 决定，与锁区无关。
- Lock 之前要在 CPU 上等这个表面最后一次解码的视频栅栏：栅栏由解码一侧在提交成功时按目标表面记下，等待与判定也在解码一侧（`D3D9VideoWaitBeforeLock`）。等到作业完成或设备丢失，不设上限；`DoNotWait` 的锁遇到未满足的点回 `D3DDDIERR_WASSTILLDRAWING`。
- 压缩缓冲的 `Lock` 按 `Range.Offset` / `Range.Size` 收区间，越过后备即回 `E_INVALIDARG`；解码一侧（`DecodeExecute`）经 `D3D9VideoCompressedBufferData` 取同一块后备，不另建存储。
- 两条路都在 `D3D9PipeLockGuard` 之内：平面复制用设备的 3D 上下文，与绘制、上传串行。

## 与 kmod 的 Lock2/Unlock2 的关系

kmod 的 CPU 映射是整 BO 的 `Lock2`，映射缓存保证同一 BO 反复映射返回同一指针，`Unlock2` 只在 BO 释放与让出时执行。因此：

- D3D9 的部分区域锁也映射整 BO，`Unlock` 经 gallium 去映射时不发 `Unlock2`（panvk 侧的 munmap 对 wddm 后端是空操作），不存在"运行时句柄失效后补 Unlock2"的问题。
- 写映射按 BO 等待所有访问它的批次，读映射只等写它的批次；`UNSYNCHRONIZED`（NoOverwrite）不等。

## 顶点缓冲写锁的上传快照

工作线程开关（`D3D10UMD_D3D9_ORDERED_CONTEXT_WORKER`，缺省开）打开时，顶点缓冲的写锁在 Unlock 里先收一份上传快照，绘制改用快照缓冲（`D3D9CaptureWorkerBufferUpload`）。快照用设备自己的上传管理器 `D3D9Device::worker_upload`：建设备时用 `u_upload_create_default` 建，拆设备时在 `pipe->destroy` 之前用 `u_upload_destroy` 收回。它不借绘制那条 `pipe->stream_uploader`。

分开的原因：运行时把一批设备入口交给自己的工作线程执行，绘制在那边进来；应用线程同时可以进 Unlock。两边共用 `pipe->stream_uploader` 时，一边重新分配上传缓冲、把旧缓冲交给 `releasebuf` 释放，另一边还会把同一个旧指针当成本次分配的结果。`u_upload_data_ref` 对已归零的引用计数加引用，`u_inlines.h` 的 `pipe_reference_described` 就在 `assert(count != 1)`（`src had to be referenced`）处结束进程。分开之后两条路径不再相遇；快照的两次分配之间再由 `worker_upload_lock` 串行，Unlock 若也从运行时的两个线程进来也一样。

## 销毁时的分配收回（pfnDeallocateCb）

销毁资源时前端发不发 `pfnDeallocateCb` 按 kmod 的销毁归属规则定（判定在 `D3D9Lock.h` 的 `FrontendDealloc`，对照 kmod `bo_free` 的三态）：

| 资源形态 | 谁发 Deallocate2 | 说明 |
|---|---|---|
| 自建分配（交换链表面） | kmod 的 `bo_free` 按 `hResource` 发，前端不发 | BO 最后一次释放落在运行时句柄有效期内：`DestroyResource` 先 `pipe->flush`；前端再发一次运行时返回失败 |
| 打开的分配（`RKG_SURF_PRIV` 还原、内核资源句柄导入） | 前端不发 | 借来的分配生命周期归运行时；导入时 `wddm_owned=0`，最后一次释放只 `Unlock2` |
| 屏建资源（panfrost `resource_create`） | 无 D3DKMT 分配句柄 | — |
| gallium 资源没建成还携带分配句柄的遗留形态 | 前端按运行时资源句柄发；没有运行时资源关联的按句柄表逐个发 | 兼容导入初期的老路 |
| 纯 CPU 资源 | 没有分配 | — |

- 收回失败时日志写资源、子资源、分配句柄与返回码，资源保留不下发（`action=retain-resource`）。

## 日志

拒绝与失败写对象、字段、取值与返回码，同一个原因只写第一次、之后只计数（判定在 `D3D9Lock.h` 的 `RejectSlot`）：

- `Lock rejected range offset|range span|buffer range`：缓冲锁的区间越界，写 `Range.Offset`、`Range.Size` 与后备大小。
- `Lock rejected box|notify box`：纹理锁的盒子越界，写盒子与子资源边界。
- `Lock unsupported … without pipe buffer_map|texture_map|buffer_unmap`：屏没有提供映射入口，返回 `E_NOTIMPL`。
- `Lock map failed` / `Lock would block`：映射失败，写 usage 与盒子；`would block` 是携带 `DoNotWait` 的正常返回码（`D3DDDIERR_WASSTILLDRAWING`）。
- `Unlock notify upload failed` / `Unlock worker upload failed`：Unlock 时的上传失败，写子资源与区间。
- `DeallocateCb …`：分配收回的调用与失败（对象、`hResource` 或分配句柄、返回码）。

## 测试

判定进 PC 单测 `D3D9Lock_test.cpp`（注册在 mesa `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）：

- LOCK 标志 10 个位全组合（1024 组）过 `PipeMapUsage` 的不变量；D3D9 运行时实际会发出的组合（整面读锁、丢弃锁、不覆盖锁、`DoNotWait` 锁、NotifyOnly 锁）逐组输入。
- Discard 升级的 16 组真值组合；两个映射失败返回码按 SDK 头注释值核对。
- 销毁归属的 16 组布尔组合对照 kmod 三态，加本项目 D3D9 资源的六种真实形态。
- `RejectSlot` 第一次写原因、之后只计数。

视频格式表面与压缩缓冲的判定另有单测 `D3D9VideoState_test.cpp`（同一注册表）：两条映射路与暂存形态、`LockCopiesBack` 的七组标志、NotifyOnly 的逐层配对、压缩缓冲的九种格式与七个 Pool 取值、锁区的整块与越界一字节。

## 排障

| 现象 | 原因 | 处理 |
|---|---|---|
| 应用 `Lock` 返回 0x8876021C | 携带 `DoNotWait` 的锁，资源还在被 GPU 使用 | 应用按 D3D9 的口径轮询到成功 |
| `Lock map failed … -> E_FAIL` | 映射失败且设备没有报告移除 | 看同一行的 usage 与盒子；配合[资源与分配](../alloc/README.md)的排障查格式与分配 |
| 销毁资源后日志有 `pfnDeallocateCb-failed` | 同一运行时资源被收了两次或句柄已失效 | 看资源形态是否命中"遗留形态"一支；自建分配不应出现此行 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp` | `D3D9Lock`、`D3D9Unlock` 及异步入口、CPU 后备与打包 mip 辅助、`D3D9DeallocateResource`；视频格式表面与压缩缓冲的分流 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Lock.h` | 标志映射、返回码、销毁归属、拒绝记账的纯判定 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Lock_test.cpp` | 上述判定的单测 |
| `src/gallium/frontends/d3d10umd/video/D3D9VideoResource.cpp` | 视频格式表面的两条映射路（直接映射与暂存复制）、NotifyOnly 锁的按层记账、压缩缓冲的 CPU 后备与锁 |
| `src/gallium/frontends/d3d10umd/video/D3D9VideoState.h` | 两条路的判据、暂存形态、复制回去的判据、NotifyOnly 的配对、压缩缓冲的字节数与锁区 |
| `src/gallium/frontends/d3d10umd/video/D3D9VideoState_test.cpp` | 上述视频判定的单测（含开发板实测的 320×240 三组取值） |
| `src/gallium/drivers/panfrost/pan_resource.c` | 丢弃锁换 BO 与共享 BO 的判忙行为（屏侧） |
| `src/panfrost/lib/kmod/meson.build` | 单测注册（x64 主机档） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）
被依赖：[呈现与全屏](../../present/README.md)（`D9-PRES`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：四条映射路的判定次序、Discard 升级的条件、销毁归属的对照，设计选择。

## 术语

| 术语 | 定义 |
|---|---|
| CPU 后备 | 子资源在 CPU 侧的系统内存副本；写锁先写入这里，绘制前上传 |
| 读回路径 | 先把 GPU 资源拷进暂存资源、flush 再映射的读锁路，用于渲染目标与深度模板 |
| NotifyOnly | 只通知驻留不要求 GPU 访问的锁；能映射 CPU 后备就返回指针 |
| 销毁归属 | 一块分配由谁发 `Deallocate2` 的规则：kmod 代发、归运行时、或前端发出 |
