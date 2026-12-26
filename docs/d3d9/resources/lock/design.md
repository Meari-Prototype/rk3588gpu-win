# Lock 与上传的设计

本文件写 Lock/Unlock 的映射规则、四条锁路的判定次序与销毁归属的对照，以及设计选择。

## 概述

`D3D9Lock` 的输入是一份携带标志与锁区的锁请求，输出是一个 CPU 指针加行距。流程分两层：`D3D9Lock.h`（纯逻辑，不依赖 Windows 头与 gallium）把标志翻译成 `PIPE_MAP_*` 的 usage 并确定映射失败的返回码；`D3D9Resource.cpp` 的 `D3D9Lock` 校验锁区后按资源形态四选一，把指针交回运行时。`D3D9Unlock` 按锁定方式三选一收尾，写访问统一置脏标记并触发上传。四个微模块共享子资源上的状态字段（`D3D9SubResource` 的 `transfer`、`cpu_locked`、`notify_only_*`）与 kmod 的整 BO 映射。

依赖：[资源与分配](../alloc/README.md)（`D9-RES-ALLOC`）。锁的对象（资源、内核分配与私有数据）由分配模块建出，锁标志映射的校验样例也取自分配模块的形态；资源没有建出时本模块无法上板验证。销毁归属判定对照的 kmod 销毁规则归[用户态公共层 › kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）。

## D9-RES-LOCK-FLAG 锁标志映射

### 触发条件

每次 `pfnLock` 都先经过本微模块；usage 在锁区确定后计算，因为 Discard 升级要先知道锁区盖没盖满子资源。

### 流程

1. `DiscardWholeResource` 判定 Discard 是否升级：资源单 mip 单 array 且锁区盖满子资源。区域外内容要保住时不升级。
2. `PipeMapUsage` 汇总 usage：读写在 `ReadOnly`/`WriteOnly`/缺省三态里选，Discard 按升级结论加 `DISCARD_WHOLE_RESOURCE` 或 `DISCARD_RANGE`，`NoOverwrite` 加 `UNSYNCHRONIZED`，`DoNotWait` 加 `DONTBLOCK`。
3. 映射返回 NULL 时由 `MapFailureStatus` 决定返回码：携带 `DoNotWait` 是 `D3DDDIERR_WASSTILLDRAWING`（应用按 D3D9 的口径轮询），不携带是 `E_FAIL`。

### 并发

D3D9 的 DDI 有三个来源：应用线程（Lock/Unlock、Present）、运行时工作线程执行的批处理入口（绘制与状态更新多从这里进来），以及多处理器机器上从工作线程来的 `Rename`。本模块的 `RejectSlot` 计数竞争最多丢计数，与日志限频口同一口径；顶点缓冲快照的上传管理器只给 Unlock 用，并且分配之间持有 `worker_upload_lock`（见"设计选择"与[README](README.md)）。

## D9-RES-LOCK-PATH 锁请求的路径

### 流程

1. `D3D9ResolveNotifyLockSubResource` 解析 NotifyOnly 锁的子资源游标（mip 链整链通知按游标推进）。收下这次锁时由 `D3D9NotifyLockAccept` 把子资源排进待完成队列 `D3D9Resource::notify_locks`，并记下这一层的写标志与是否盖满整链；锁区校验失败的请求不入队。
2. 锁区校验：缓冲比较区间、纹理比较盒子，越界返回 `E_INVALIDARG` 并按原因只记一次（`Lock rejected range/box`）。
3. 按资源形态四选一：

   | 路 | 条件 | 指针来源 |
   |---|---|---|
   | NotifyOnly | 标志置位；能取到 CPU 后备就返回指针，取不到返回 NULL 只记账 | CPU 后备或 NULL |
   | CPU 后备 | 不需读回的池（系统内存、staging）或 CPU 缓冲 | `D3D9EnsureCpuBacking` 扩出的后备缓冲 |
   | 读回拷贝 | 需读回的池加读锁；CPU 映射不了的主表面（`D3D9Resource::cpu_invisible`）的任何锁 | 暂存资源的 `texture_map`（`D3D9ReadbackTextureLock`：拷贝、flush、映射）；主表面由 `blit` 拷进线性暂存纹理 |
   | 直接映射 | 其余携带 gallium 资源的资源 | `buffer_map` / `texture_map` |

4. 盖满第 0 级的系统内存写锁按整链尺寸扩后备，`cpu_lock_packed_mips` 记下待 Unlock 分发。
5. 视频格式表面与压缩缓冲在子资源号校验之后、锁区校验之前分流（判据 `D3D9VideoResourceHandlesLock`），成块转给 `D3D9VideoResource.cpp`：锁区不参与视频格式表面的映射（见下方"视频格式表面的锁"第 5 条），压缩缓冲的 `Range` 在那一侧自己核。

### 视频格式表面的锁

一块视频格式表面有两个高度（见[视频格式](../../../video/d3d11-video/formats/design.md)的"逻辑高度与对齐高度"）：逻辑高度是应用给的 `Height`，对齐高度只在带解码绑定时是 `align(Height, 64)`。布局里色度平面跟着对齐高度走，而 D3D9 的 `Lock` 只能交回一个指针与一个行距——程序按 行距 × Height 找色度平面。两条路因此分开：

| 路 | 判据 | 映射对象 | 返回 |
|---|---|---|---|
| 直接 | 用途不是解码目标 | 亮度平面的别名 | 该层亮度起点、行距、层大小 |
| 暂存复制 | 用途是解码目标（`DecodeRenderTarget` 位的 NV12、P010） | 按逻辑高度排的单层暂存 | 暂存亮度起点、行距、层大小 |

1. 暂存按建资源同一条建法（一次分配、按平面导入别名），形态由 `StagingShapeOf` 给出：同格式、同宽高、单层、不带解码绑定。布局仍只从 `VideoFormatLayout.h` 取，暂存的色度平面因此落在 行距 × Height。
2. 复制按平面做：`resource_copy_region` 从解码目标的这一层的别名拷到暂存的第 0 层，平面尺寸取 `vfmtPlaneExtent` 的逻辑尺寸。对齐出来的行不在程序的口径里，两边都不管。
3. 映射整层的亮度平面；暂存的 usage 去掉 `Discard` 一类的丢弃位，因为内容是先复制进去的。
4. Unlock：先 `texture_unmap`，可写锁按平面复制回解码目标的这一层，再放掉暂存；只读锁只放暂存。暂存是自建分配且不带运行时资源句柄，放掉时只放别名，分配由 kmod 在 BO 最后一次放时按分配句柄收回。
5. 锁区（`Area`/`Box`）不改变起点：返回整层的亮度起点，程序按自己的矩形加偏移。色度平面的位置只由行距与 Height 决定，与锁区无关；按锁区裁指针会让色度平面的位置随矩形漂移。
6. 解码目标在 Lock 之前要在 CPU 上等它最后一次解码的视频栅栏：解码在视频上下文上写这一层，CPU 读之前要知道它已经写完。栅栏由解码一侧在提交成功时按目标表面记下，等待与判定在解码一侧（`D3D9VideoWaitBeforeLock`，判定在 `D3D9VideoState.h` 的 `VideoSyncBeforeCpuLock`）；本文件在复制进暂存之前调它。等到作业完成或设备丢失，不设上限（公共层 `VideoCoreCpuWait`：到点照旧访问会读到没写完的数据）；`DoNotWait` 的锁遇到未满足的点不等，回 `D3DDDIERR_WASSTILLDRAWING`。
7. NotifyOnly 锁不映射也不复制：每个子资源各计一个 `notify_count`，每收一次加一，Unlock 按同一子资源的计数逐次配对，没有可配的次数时回 `E_INVALIDARG`（`Unlock` 记一行 `video surface unlock without mapping`）。计数与配对的判定是纯函数 `NotifyLockTaken`、`NotifyUnlockTaken`。
8. 锁状态按子资源记（暂存与 notify-only 次数各子资源一份，`D3D9VideoLayerLock`）：同一资源的两个子资源可以同时锁；本子资源已有映射或已被通用路径锁着时，再锁按 `reason=active-lock` 回 `E_INVALIDARG`。判定是纯函数 `VideoLayerLockVerdictOf`（映射、只记次数、忙三种）。

压缩缓冲（九种 `D3DDDIFMT` 150～158 的格式之一、设有 `DecodeCompressedBuffer` 位）另算一类：任何 Pool 都只建 CPU 后备存储，宽度即字节数；`Lock` 返回后备存储里的指针、`Pitch` 与 `SlicePitch` 都是 0。锁区由 `CompressedLockSpanOf` 判：`Range` 不给是整块，给了从 `Offset` 起、长 `Size`（`Size` 为 0 到后备末尾），越过后备即回 `E_INVALIDARG`；先核偏移再定长度，越过后备时长度不按 后备 − 偏移 计（否则下溢成巨大长度）。带 `Flags2.UserMemory` 的资源按 `reason=user-memory` 拒绝，不换成驱动的后备。解码一侧经 `D3D9VideoCompressedBufferData` 取同一块后备，不另建存储、不经 GPU。

### 活动 map 的处理

同一子资源上还有未解锁的映射时：缓冲的 Discard 锁先 `buffer_unmap` 旧的再重映射，其余直接拒绝——D3D9 允许 Discard 重锁动态缓冲，不允许双重映射。

## D9-RES-LOCK-UNLK 解锁与上传

### 流程

1. NotifyOnly 锁：先从待完成队列取一层（入参直指一个仍被 notify-only 锁着的子资源时按入参、并摘掉队列里同值的一项），取到的那一层只配对。同一子资源还有层没收到时（队列里同值项仍非 0）只记一行 `Unlock notify-only nested layer` 并回 `S_OK`；收到最后一层才按写标志与整链标志置脏标记并立即上传（`D3D9UploadDirtyTextureSubResources` 或 `D3D9UploadSubResource`），上传失败返回 `E_NOTIMPL` 并写子资源。直接入口带 `NotifyOnly` 但队列里没有对应的层时写一行 `Unlock notify-only without a queued lock` 并回 `E_INVALIDARG`（UnlockAsync 组装的解锁不带这个标志，越界多解走"找不到活动映射"那条）。
2. CPU 后备锁：写访问置脏标记，打包 mip 的先按包分发到各级；标记即清，上传推迟到绘制或拷贝前。
3. 传输映射：读回路先 `texture_unmap` 暂存资源，写访问再反向拷回原资源：一般用 `resource_copy_region`，主表面用 `blit`；`blit` 不支持这一对资源时返回 `E_NOTIMPL`，原因已写进日志。缓冲与纹理分别经 `buffer_unmap` 与 `texture_unmap`。顶点缓冲写锁在工作线程开启时先收一份上传快照。
4. 写访问统一调 `D3D9MarkAutogenMipmapsDirty`，autogen mip 在下一次 `GenerateMipSubLevels` 重算。
5. 视频格式表面与压缩缓冲在子资源号校验之后成块转给 `D3D9VideoResourceUnlock`：视频格式表面先解映射，解码目标的可写锁再按平面把暂存复制回这一层并放掉暂存（见"视频格式表面的锁"的第 4 条）；压缩缓冲只清锁状态。
6. `pfnLockAsync`/`pfnUnlockAsync` 组装同步锁的参数后转调 `D3D9Lock`/`D3D9Unlock`，cookie 恒为空。

### 待完成的 NotifyOnly 子资源

运行时就 managed 纹理的 mip 级锁一律报子资源 0，前端按 `notify_lock_mip_cursor` 轮转成具体的级。几次锁可以先发出、各自的解锁在后：开发板上 7 级 `A32B32G32R32F` 纹理的子资源 1、2 连着锁，随后两次 `UnlockAsync`（都报子资源 0）。待完成的子资源按先进先出排队（`D3D9Lock.h` 的 `NotifyLockQueue`，容量 16，满时丢最旧的一项并计数）。

队列是"已收下的 notify-only 锁"的唯一记录，不再另存一个"已锁"布尔。同一子资源可以嵌套锁：每次 `LockAsync` 入队一项，每次 `UnlockAsync` 取走一项，队列里同值项的个数就是剩余的嵌套层数（`NotifyLockQueueDepth`）。开发板实测两块顶点缓冲各连续锁两次、锁与解锁交错（`C5F5C0` 锁、`C5E0F0` 锁、`C5F5C0` 锁、`C5E0F0` 锁，随后 `C5F5C0` 解、`C5E0F0` 解、`C5E0F0` 解、`C5F5C0` 解）；只记一层时第二次解锁找不到活动映射，回 `E_INVALIDARG`（0x80070057），运行时把它记进设备错误字段、在之后的入口交回应用。

- 缓冲的 notify-only 锁总报子资源 0，也入队；嵌套、先进先出与越界多解都只由这一份记录回答。
- 属性（写标志、是否盖满整条 mip 链）按所有层合并：任一层是写锁就在最后一层上传，任一层盖满整链就按整链上传。
- 非最后一层只记一行 `Unlock notify-only nested layer` 并回 `S_OK`，不置脏、不上传、不清属性；最后一层收完才置脏与上传。
- 队列空时再解一次（越界多解）：UnlockAsync 组装的解锁不带 `NotifyOnly` 标志，走"Unlock without active transfer"回 `E_INVALIDARG`；直接入口带 `NotifyOnly` 的写一行 `Unlock notify-only without a queued lock` 回 `E_INVALIDARG`。两种都写对象、子资源与剩余层数。

上板判据：`HDRPipeline` 启动时与 `HDRLighting` 运行中没有 `UnlockAsync returned` 行。

## D9-RES-LOCK-DEST 销毁时的分配收回

### 触发条件

`D3D9DestroyResource` 销毁携带分配的资源；`D3D9CreateOwnAllocResource` 的失败清理按同一条判定处理。

### 流程

1. 自建分配的资源先 `pipe->flush`，保证 BO 最后一次释放发生在运行时句柄有效期内。
2. `FrontendDealloc` 按四个布尔（自建、有 gallium 资源、有运行时句柄、有分配）判出三态之一：不发、按资源句柄发、按句柄表发。对照 kmod `bo_free` 的三态：自建分配由 kmod 代发；打开的分配与屏建资源不发；遗留形态才由前端发。
3. 收回失败日志写对象与返回码，资源保留不下发（`action=retain-resource`），避免对已失效的句柄再发一次。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 锁标志映射收进纯逻辑头 | 与 D3D10/11 前端 `ResourceMap` 同一条规则；1024 组标志组合可在 PC 上全组合单测 | 判定散在 Lock 函数里 | `D3D9Lock_test.cpp` 的全组合用例 |
| Discard 升级加"锁区盖满"条件 | D3D10 的 WRITE_DISCARD 本来是整资源语义；D3D9 的 Discard 允许携带区域标志，区域外内容要保住 | 只要 Discard 就升整资源 | 与 D3D10/11 前端 `ResourceMap` 的口径对照 |
| 不需读回的资源映射 CPU 后备而不是 GPU 资源 | 系统内存资源经 gallium 建的是 STAGING 拷贝，直接映射要多一次同步；后备即真相，上传一次即可 | 全部锁直接映射 gallium 资源 | 移植代码的现状（`D3D9Lock` 的分支） |
| 需读回的读锁先拷贝再映射 | 渲染目标在 GPU 侧可能还在被写；直接映射取得的是旧内容 | 直接映射渲染目标 | `D3D9ReadbackTextureLock` 的拷贝加 flush 次序 |
| 主表面的锁一律经线性暂存纹理，两次拷贝都用 `blit` | 主表面的分配不报 `CpuVisible`，`Lock2` 被拒；`resource_copy_region` 与 `texture_map` 都要映射它，失败时不回错，读出全 0 | 直接映射主表面；用 `resource_copy_region` 填暂存资源 | 开发板实测：主表面两块分配 `segment 2 only, not cpu visible`，`D3DKMTLock2` 返回 0xC000000D；`driver/ddilevel.h` 的 `RkgDdiLevelAllocCpuVisible` |
| 携带 `DoNotWait` 的映射失败返回"还在画" | 与 `d3d9.h` 的 `D3DERR_WASSTILLDRAWING` 同值，运行时原样交回应用轮询；读回路不经 panfrost 判忙，NULL 是真失败返回 `E_FAIL` | 统一返回 `E_FAIL` | `[SDK: um/d3dumddi.h:4716-4720]`、`[SDK: shared/d3d9.h:2006]` |
| 销毁归属对照 kmod 规则判定 | 自建分配 kmod 会代发，前端再发运行时返回失败；打开的分配生命周期归运行时。判定集中在一处纯函数，与 kmod 三态逐项互核 | 按"有没有 gallium 资源"分流 | `D3D9Lock.h` 的 `FrontendDealloc` 与 kmod `bo_free` 的对照 |
| Unlock 不发 `Unlock2` | kmod 的映射缓存让整 BO 映射常驻，`Unlock2` 只在释放与让出时执行；部分区域锁去映射不发内核调用 | 每次 Unlock 同步发 `Unlock2` | kmod 后端的映射缓存设计（`pan_wddm_kmod.c`） |
| 顶点缓冲快照用设备自己的上传管理器 | 运行时的工作线程运行绘制、应用线程运行 Unlock，两边共用 `pipe->stream_uploader` 会在重分配与引用之间把旧缓冲释放掉；分开后每条路径只由一个线程用 | 加一把设备锁把所有绘制与 Unlock 串起来 | 开发板实测的四项断言栈（`docs/d3d9/testing/apps/testing.md`）；`u_upload_mgr.c` 的 `u_upload_alloc` 与 `u_inlines.h` 的引用计数 |
| 解码目标的锁经逻辑高度排的暂存复制 | D3D9 的 `Lock` 只交回一个指针与一个行距，程序按 行距 × Height 找色度平面；解码目标的色度平面在对齐高度处，直接映射会让程序读错色度平面 | 直接映射解码目标；按锁区裁指针 | `VideoFormatLayout.h` 的 `vfmtComputeLayout`（对齐高度 64）与 `VideoFormat.h` 的 `vfmtGetMapInfo`；开发板实测 320×240 解码目标的色度偏移 131,072 而 512 × 240 = 122,880 |
| 只读锁不复制回去，可写锁复制回去 | 只读锁的暂存只是给程序看的一份拷贝，复制回去等于把同一份内容再写一遍，白等一次 GPU | 两种锁都复制回去 | `D3D9VideoState.h` 的 `LockCopiesBack` 与 `D3D9Lock.h` 的 `PipeMapUsage` 三态 |
| 暂存的映射去掉丢弃位 | 暂存的内容是先复制进去的，`Discard` 一类的位会把这份拷贝丢掉 | 原样把锁标志的 usage 交给暂存 | `D3D9VideoState.h` 的 `LockUsageKeepContents` |
| 压缩缓冲任何 Pool 都只建 CPU 后备 | 压缩参数与帧数据是程序 Lock 写入、解码时读出的字节块，不经过 GPU，也不按像素排 | 按格式建纹理或按 Pool 分流 | `SDK: shared/d3dukmdt.h` 的九种 `D3DDDIFMT` 150～158 与 `DecodeCompressedBuffer` 位 |
| NotifyOnly 的子资源按先进先出排队，同一子资源按层数记 | 运行时把几级 mip 的锁都报成子资源 0，几次锁可以先攒起来、解锁在后；同一子资源还能嵌套锁（两块顶点缓冲各锁两次，锁与解锁交错）。队列是唯一记录：每次锁入队一项、每次解锁取走一项，同值项个数即剩余层数，最后一层才上传 | 只记最后一次解析的子资源；另存一个"已锁"布尔 | 开发板实测 `h5` 逐调用日志第 831～850 行（子资源 1、2 连着锁，第二次解锁回 0x80070057）与 `h1` 第 1129～1157 行（两块缓冲各嵌套两层，多出的两次解锁回 0x80070057） |
