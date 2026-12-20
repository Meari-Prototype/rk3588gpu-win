# 提交的设计

本文件写一条 D3D12 命令队列上的提交：命令缓冲怎么交给队列、完成时间线怎么推进、失败时留下什么。入口的接口与日志行见 [reference.md](reference.md)。

## 概述

D3D12 的提交是"把一批命令列表交给一条命令队列"。在驱动里，一条命令队列对应内部逻辑设备上的一条 PanVK GPU 队列（一个固件组、一个内核上下文），另有一条完成时间线（见[命令队列](../command-queues/design.md)）。提交的入口收下这批命令缓冲，经设备分发表 `QueueSubmit2` 一次交给这条队列的内核上下文，并在完成时间线上信号下一个点。

`src/panfrost/vulkan/panvk_d3d12_queue.c` 的 `panvk_d3d12_internal_queue_submit` 是 PanVK 一侧的入口。D3D12 前端在 `pfnExecuteCommandLists` 里把命令列表对象换算成 PanVK 命令缓冲，再经设备后端表的 `queue_submit` 调它。可提交对象的定义在 `src/panfrost/d3d12/d3d12_queue.h`，错误经 `pfnSetErrorCb` 交给运行时。

## 入口在函数表里的位置

`pfnExecuteCommandLists` 是命令队列表 `D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001` 的第一项 [SDK: um/d3d12umddi.h:2729-2738]。这张表的表类型是 `D3D12DDI_TABLE_TYPE_COMMAND_QUEUE_3D`（2），共 7 项、56 字节：

| 下标 | 成员 | 本驱动填的函数 |
|---|---|---|
| 0 | `pfnExecuteCommandLists` | `d3d12_queue_execute_command_lists`（`d3d12_queue.c`） |
| 1、2 | `pfnUnused`、`pfnUnused2` | 空指针 |
| 3、4 | `pfnUpdateTileMappings`、`pfnCopyTileMappings` | `d3d12_queue_update_tile_mappings`、`d3d12_queue_copy_tile_mappings`（`d3d12_queue_area.c`，写入参行后交给[块映射](../../tiled/tile-mappings/README.md)的 `d3d12_tile_map.c`） |
| 5 | `pfnSignalFence` | `d3d12_fence_signal`（`d3d12_fence.c`） |
| 6 | `pfnWaitForFence` | `d3d12_fence_wait`（`d3d12_fence.c`） |

- 五个实现由 queues 区的 `d3d12_ddi_area_queues`（`d3d12_queue_area.c`）写进这张表。同一个函数还把命令队列与栅栏的六项写进设备核心表。
- 三类视频队列表（表类型 11、13、22）共用另一份结构与桩。解码与编码表装执行器 `d3d12_video_exec_execute`，处理表装同一份 `d3d12_queue_execute_command_lists`；见"视频队列的提交入口"。
- 运行时每次调用 `pfnFillDDITable` 只给一张表：填命令队列表时（开发板实测 `TableType=2 TableSize=56 TableNum=0`）设备核心表的指针为空，填设备核心表时命令队列表的指针为空。`d3d12_ddi_area_queues` 因此对两张表各判各的，任何一张都不以另一张非空为前提。
- 填表入口的单测把"每次只填一张表"与"三张表同时交给区函数"两种填法的结果逐字节比较，并核对下标 0、5、6 三项等于上表的函数（[testing.md](testing.md)）。

## 提交流程

前端与 PanVK 一侧各做一段。前端在 `src/panfrost/d3d12/d3d12_queue.c` 的 `d3d12_queue_execute_command_lists`（3D、计算、复制与处理队列；解码与编码视频队列见"视频队列的提交入口"）：

1. `Count` 为 0 时什么都不做：不提交、不推进完成时间线。
2. 设备已移除时整批丢弃，不再校验列表：丢弃的批数加一，每台设备第一次丢弃写一行，再按认领报告一次 `D3DDDIERR_DEVICEREMOVED`。判定与报告的规则见[设备移除与恢复的设计](../../integration/device-removed/design.md)。
3. `Count` 非 0 而列表数组为空时整批不交，经 `pfnSetErrorCb` 报 `D3DDDIERR_DEVICEREMOVED`。逐张校验命令列表的可提交对象（见"可提交对象"）。任一张不合格时整批不交，写出第几张、字段与取值，经 `pfnSetErrorCb` 报 `D3DDDIERR_DEVICEREMOVED`。这两处同时把设备标成已移除。
4. 按列表次序把每张列表的 `cmdbufs` 拼成一个数组：总条数非 0 时用堆分配；各列表记下的时间戳查询堆（可提交对象的 `query_heaps`）个数之和非 0 时，另按这个和分配认领名单。分配失败经 `pfnSetErrorCb` 报 `E_OUTOFMEMORY`，不置位。
5. 在队列的锁内收集命令缓冲，按列表次序对每个记下的查询堆调 `d3d12_query_heap_claim_init`：原子交换换出 0 的堆进本批的初始化名单。同一个堆在一批的几张列表里、或在两条队列上同时提交时，都只进一次名单（[时间戳查询](../../commands/timestamp-queries/design.md)的"查询池的初始化"）。没有队列后端时不认领。
6. 仍在锁内，先执行保留资源待做的整份绑定并写待写的驻留表（见"保留资源的绑定、驻留表与零页清零"）；失败时撤回本批的查询堆认领，整批不交。随后把名单上的后端查询池与命令缓冲一次交给后端表的 `queue_submit`，取点并更新提交次数与最后一个信号点。名单非空而这一批失败时，一批写一行，列出前 4 个堆与下标数、堆的总数、返回码与认领是否撤回；后端回 `E_OUTOFMEMORY` 时撤回本批的认领（这一批没有交到 GPU），其余失败不撤回（[时间戳查询](../../commands/timestamp-queries/design.md)的"查询池的初始化"）。
7. 仍在锁内，这一批交出之后，层级 2 时清可写保留资源的零页。
8. 放锁之后按失败的来源回报：整份绑定失败、没有队列后端、提交失败、零页清零失败各写一行，口径见"失败时的行为"。

PanVK 一侧在 `panvk_d3d12_internal_queue_submit`：

1. 取完成时间线的下一个点：`point = queue->point + 1`。`queue->point` 是上一次成功提交的点，建队列时为 0。
2. 有要初始化的查询池时，先录一条队列自有的初始化命令缓冲（见"查询池初始化的命令缓冲"）。任一步失败时返回那一步的 `VkResult`，整批不交。
3. 按命令缓冲的条数（有初始化命令缓冲时加 1）建 `VkCommandBufferSubmitInfo` 数组；8 条以内用栈上的数组，超过时用堆。初始化命令缓冲放在第 0 项。
4. 合成一份 `VkSubmitInfo2`：命令缓冲数组，加一条信号，信号量是完成时间线、值是 `point`、阶段掩码是 `VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT`。
5. 经设备分发表 `QueueSubmit2` 提交。队列句柄取自这条 PanVK GPU 队列。
6. 成功时把 `queue->point` 改成 `point`，经 `out_point` 交出这个点；初始化命令缓冲记下这个点。失败时点不动，`out_point` 不写。

带标记的提交另有 `panvk_d3d12_internal_queue_submit_markers`，与原入口共用这份函数体（原入口以空的 `markers` 调它）：

- `markers` 为空时与上面 6 步相同。
- 队列的提交模式不是 `VK_QUEUE_SUBMIT_MODE_IMMEDIATE` 时丢弃标记、仍然提交，写一行原因（队列与提交模式的值，只写第一次）。
- 否则在调 `QueueSubmit2` 之前把 `markers` 记进 PanVK GPU 队列对象的一个字段，返回后不论成败都清空。PanVK 的 `panvk_queue_submit_ioctl` 分包时只把这份数据挂在这次提交的最后一个提交包上（`off + n` 到达提交流条数的那一个），其余包传空；用过即清空。这次提交一个提交包也没有时丢弃标记、写一行原因。

### 查询池初始化的命令缓冲

做法照 vkd3d-proton 的 `d3d12_command_queue_transition_pool_build` 与 `d3d12_command_queue_init_query_heap` [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:24990-25240]：

- 队列自有一个命令池（GPU 族，带 `VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT`）与 16 条轮流使用的主级命令缓冲。命令池在这条队列第一次初始化查询池时建，命令缓冲在第一次轮到时分配；没有用到时间戳查询的队列不建。参考在提交线程启动时一次建好全部。
- 轮到的一条上一次所在的提交没有完成时，先在完成时间线上 CPU 等它上一次的点（上限 10 s，与拆队列相同），再复位、以 `ONE_TIME_SUBMIT` 开始录制，对每个池调 `panvk_d3d12_internal_cmd_init_query_pool`，结束录制。
- 参考另建一条时间线，把初始化命令缓冲放在单独的 `VkSubmitInfo2` 里。本驱动把它与应用的命令缓冲放在同一个 `VkSubmitInfo2` 的最前面，完成时间线到达这次的点即表示它已执行完。参考的等待不限时；本驱动的调用方在前端的队列锁内，超时按失败返回。
- 轮转序号只在提交成功后前进；录制或提交失败时这条命令缓冲没有在执行中的提交，下一次仍用它。
- 拆队列时先等最后一个点，再销毁命令池（连带它的命令缓冲），然后拆 GPU 队列与完成时间线；参考的 `d3d12_command_queue_transition_pool_deinit` 同样先等再销毁。命令池不在设备的队列链表上，不经建拆锁。

`count` 为 0 时仍然提交：没有命令缓冲，只有一条信号，因此这次提交只推进完成时间线。这样调用方不必为"空批"另写一条路径，提交点的编号也与调用次数一一对应。

## 保留资源的绑定、驻留表与零页清零

保留资源的页表更新必须携带某条 D3D12 队列的同步点，而建立保留资源的入口没有队列。因此，建立入口把整份绑定挂上设备的待做链表，由下一个进入队列入口的队列执行（[保留资源的设计](../../tiled/reserved/design.md)的"建立后的整份绑定"）。`pfnExecuteCommandLists` 是这样的入口之一，在提交锁内依次做三件事：

1. 执行待做的整份绑定（`d3d12_queue_run_reserved_pending_locked` 调 `d3d12_reserved_run_pending`）：同步点是本队列最后一个信号点（还没有提交过时为 0），完成点写回本队列，这一批的信号值从完成点加一。别的队列此前执行的初始化绑定尚未完成时，先 CPU 等到它完成（跨队列等待，每毫秒查一次，上限 10 s）：后端表的提交项不带等待列表，前端没有跨队列的 GPU 等待可用。
2. 绑定成功后写待写的驻留表（`d3d12_reserved_residency_flush`）：只写该由本队列写或不指定队列的表，排在页表更新之后，以一段驱动自录的命令单独交出。
3. 交出应用的批；成功后，层级 2 时对可写、已绑过且有 NULL 块的保留资源在本队列上把零页填回 0（`d3d12_reserved_zero_pages_clear`，[层级 2 语义的设计](../../tiled/tier2/design.md)的"零页与每次提交后的清零"）。

- 驱动自录的命令缓冲取自每条队列自己的命令池（`d3d12_queue_internal_begin_locked`、`_submit_locked`、`_cancel_locked`），与应用的批走同一个后端 `queue_submit`。
- 没有待做的绑定、待写的表与可写的保留资源时，三处各读一个计数，不取保留资源的锁。
- 视频上下文组的队列（解码、编码与带硬件单元的视频处理）不执行绑定，也不在提交之后清零页。解码与编码队列的最后一个点是段号，作同步点会使监视栅栏倒退；带硬件单元的视频处理队列的最后一个点只来自伴随队列上的主线片段，组里 RGA3、IEP2 上下文的硬件段不在这条时间线上。这类队列都没有驱动自录命令的通道（`d3d12_queue_internal_begin_locked` 拒绝视频上下文组的队列），驻留表与零页清零交不出。
- 这类队列提交前在组里对应角色的上下文上 GPU 等 PanVK 队列的完成时间线到达各条未完成的初始化点记录，CPU 不等：解码与编码由视频执行器在开段之前在主上下文上等，有伴随段时另在伴随队列上等；带硬件单元的视频处理队列由提交入口在交任何工作之前在伴随队列上等（[保留资源的设计](../../tiled/reserved/design.md)的"其它队列的次序"，[视频队列的设计](../../../video/d3d12-video/queue/design.md)的"开段之前等保留资源的初始化点"）。链表仍有资源时写一行原因，留给下一条 3D、计算或复制队列。
- 解码与编码列表的立即写入命中保留缓冲时，层级 2 下清零录在写入的同一张伴随段命令缓冲里（`d3d12_reserved_record_zero_page_clear`）。
- 锁的次序：本队列的提交锁 → 设备的保留资源锁 `reserved_lock`，没有反序的路径。

失败：

- 整份绑定失败：撤回本批的查询堆认领，整批不交。内存不足报 `E_OUTOFMEMORY`、资源留在链表上由下一批重试；其余失败置设备移除并报 `D3DDDIERR_DEVICEREMOVED`。
- 写驻留表失败：表保持待写，由下一个可写它的队列入口再写。
- 零页清零失败：应用的批已经交出，按提交失败的同一口径报告。

已知的阻塞限度：kmod 的页表更新在返回前 CPU 等它的完成点，而完成点排在本队列当前提交点之后。当本队列上排着一个等"以后由 CPU 发信号的栅栏"的 GPU 等待时，执行整份绑定的这次 `pfnExecuteCommandLists` 会一直阻塞，直到那个栅栏被信号。去掉这个等待要改 kmod（[保留资源的设计](../../tiled/reserved/design.md)的"已知限度"）。

## 可提交对象

`src/panfrost/d3d12/d3d12_queue.h` 定义 `struct d3d12_queue_submittable`：

| 字段 | 用途 |
|---|---|
| `magic` | `D3D12_QUEUE_SUBMITTABLE_MAGIC`（`0x5355424D`，"SUBM"）；对不上时拒绝 |
| `closed` | 命令列表一侧在录制结束后置上；为假时拒绝 |
| `type` | 列表类型，须为 `D3D12DDI_COMMAND_LIST_TYPE_DIRECT` |
| `queue_flags` | 列表的 `QueueFlags`；它的类型须与队列的类型相同（见[命令队列的设计](../command-queues/design.md)的"命令列表与队列的配对"） |
| `cmdbuf_count` | 命令缓冲条数 |
| `cmdbufs` | 这块内部逻辑设备上录好的 `VkCommandBuffer` 数组；条数非 0 时不能为空 |
| `query_heap_count` | 录制时用到、当时还没有初始化的时间戳查询堆个数 |
| `query_heaps` | 这些查询堆的指针数组（命令列表的 EndQuery 与 ResolveQueryData 记下，同一个堆只记一次）；个数非 0 时不能为空 |

- 结构定义在 `d3d12_queue.h`，命令列表对象以它为首成员。命令列表对象按这个约定布局（[命令列表](../../commands/command-lists/design.md)的"列表对象的生命周期"），前端把 `D3D12DDI_HCOMMANDLIST` 的 `pDrvPrivate` 直接当作本结构的指针。
- `cmdbufs` 按不透明指针存放，本模块只转交、不解引用，因此 `d3d12_queue.h` 不引入 Vulkan 头。
- 校验次序固定：句柄、`magic`、`closed`、列表类型、`queue_flags`、命令缓冲数组与条数是否一致、查询堆数组与个数是否一致。

## 后端表的提交入口

设备后端表的 `queue_submit(dev, queue, init_query_pools, init_query_pool_count, cmdbufs, count, out_point)` 是前端调 PanVK 一侧的入口，实现在 `src/panfrost/d3d12/d3d12_queue_panvk.c`。`init_query_pools` 是本批要初始化的时间戳查询池（`query_pool_create` 交出的句柄），个数为 0 时可以为空。

- 它只做参数判空、把 `cmdbufs` 转成 `const VkCommandBuffer *` 后连同要初始化的查询池调 `panvk_d3d12_internal_queue_submit`，再按设备后端表的规则折算返回码：内存不足折算成 `E_OUTOFMEMORY`，`VK_ERROR_DEVICE_LOST` 折算成 `DXGI_ERROR_DEVICE_REMOVED`，`VK_TIMEOUT` 折算成 `DXGI_ERROR_WAIT_TIMEOUT`，其余失败折算成 `E_FAIL`。
- 它不加锁。同一条队列的提交由前端的队列对象串行化：从收集命令缓冲到取点、提交都在那把锁内。不同的队列之间没有共享状态。
- 失败原因由 PanVK 一侧写出，本入口只写条数与折算后的返回码。前端把返回码再折算成 `pfnSetErrorCb` 要报的码：`E_OUTOFMEMORY` 照报，其余都报 `D3DDDIERR_DEVICEREMOVED` 并置设备的移除标志（纯函数 `d3d12_removed_submit_report`，见"失败时的行为"）。

设备后端表另有 `queue_submit_markers(dev, queue, init_query_pools, init_query_pool_count, cmdbufs, count, markers, out_point)`，入参与 `queue_submit` 相同，另带这次提交的标记数据（`lib/kmod/pan_wddm_markers.h` 的 `struct pan_wddm_submit_markers`）。它转给 `panvk_d3d12_internal_queue_submit_markers`，再经 PanVK 的分包挂在这次提交的最后一个提交包上；`markers` 为空时与 `queue_submit` 逐字节相同。标记不影响返回码：队列不是立即提交模式、或这次提交一个提交包也没有时丢弃标记、仍然提交。

## 视频队列的提交入口

解码与编码视频队列不经过上面的提交路径：它们的命令列表不是 PanVK 命令缓冲，录制结果在命令分配器的 CPU 内存区里（[视频命令列表](../../commands/command-lists/design.md)的"视频命令列表"）。这两张视频队列表的 `pfnExecuteCommandLists` 装执行器 `d3d12_video_exec_execute`（`d3d12_video_exec.c`），处理队列仍装 `d3d12_queue_execute_command_lists`。

- 执行器先逐张校验列表：句柄非空、对象的魔数是 `VLST`、可提交对象已关闭、列表的队列类型与队列相同（两边都取那一个视频位）。任一张不合格时整批不交，写出第几张、字段与取值，并把设备置为已移除。校验通过后在队列的提交锁内按列表次序、记录次序执行记录。
- 一条记录失败时停在这一条，后面的记录不再执行；已交给内核的作业不撤回。
- 每开一段取下一个段号，三条组栅栏的值取段号。主上下文信号段起点 P；从属上下文与伴随队列先等 P；伴随段在伴随队列上执行后信号 Q，主上下文再等 Q；延后段由主上下文等 X，工作线程在影子上下文上执行并 CPU 信号 X。
- 锁内只做提交、GPU 等与信号、入队与取段号，不调运行时的回调，也不做 CPU 等待。整批结束后在锁外按 3D 的规则回报：执行器失败置设备移除，每台设备至多报一次 `D3DDDIERR_DEVICEREMOVED`；内存不足只报 `E_OUTOFMEMORY`，不置位。
- 设备已移除时整批丢弃并计数，不再校验列表，与 3D 队列同一规则。`Count` 为 0 时什么都不做，不推进段号。
- 失败原因由执行器写出，前端只写队列类型、张数、返回码与回报是否认领。

完整的上下文组、执行器表与延后段的次序见[视频队列与执行的设计](../../../video/d3d12-video/queue/design.md)。

## 同步性与次序

提交是同步的：内部逻辑设备的提交模式是 `IMMEDIATE`（PanVK 不打开线程化提交），`QueueSubmit2` 返回时这批命令已经交到队列的内核上下文。WDDM 的同步类型是原生时间线并带 `WAIT_BEFORE_SIGNAL`，因此：

- 提交内部的次序是等待、提交、信号。等待与信号是上下文级的排序点，不占命令流。
- 运行时在 `pfnExecuteCommandLists` 返回之后，在同一上下文上发的 GPU 信号排在这批命令之后 [推断]。这是"返回前已交到内核"这条验收要求的依据。

完成时间线的点只增不减：每次成功提交加 1。拆队列时 CPU 等到最后一个点，再拆 PanVK 队列与完成时间线（见[命令队列](../command-queues/design.md)）。

## 并发

PanVK 一侧的入口不加锁。同一条队列的提交由前端串行化：D3D12 前端的队列对象有一把锁，从收集命令缓冲、认领查询堆到取点、提交都在锁内。队列自有的初始化命令池与命令缓冲只在这把锁内使用。

不同的队列之间唯一共享的是查询堆的"已认领初始化"标志，读写是一次原子交换，不加锁，不同的队列可以并行提交。提交路径上的锁与锁次序（传输区段锁、队列建拆锁、传输记录表锁）不因此改变。

## 失败时的行为

提交失败时 PanVK 一侧返回 `QueueSubmit2` 的 `VkResult`，完成时间线的点不前进，也不发信号。PanVK 的提交路径把提交失败记为设备丢失：队列的 `driver_submit` 返回 `VK_ERROR_DEVICE_LOST`，此后这块设备上的提交都直接失败。因此单测把提交失败放在最后一项，测完就拆设备。

前端把后端交回的 `HRESULT` 折算成经 `pfnSetErrorCb` 上报运行时的值：内存不足报 `E_OUTOFMEMORY` 且不置位，其余失败折算成 `D3DDDIERR_DEVICEREMOVED` 并置设备的移除标志。设备后端表没有提交项时同样置位并报 `D3DDDIERR_DEVICEREMOVED`。提交次数与最后一个信号点只在后端成功时更新，失败的那批没有交出去。

设备移除的处置集中在"只报一次"这一点上：置位之后每台设备至多报一次 `D3DDDIERR_DEVICEREMOVED`，之后到来的批整批丢弃并计数，不再校验列表、不再报告。因此同一台设备上连续失败时，日志里只有一行置位行、一行第一次丢弃行与汇总行，其余的失败只记数（规则见[设备移除与恢复的设计](../../integration/device-removed/design.md)）。

`pfnExecuteCommandLists` 返回 VOID，错误只能经 `pfnSetErrorCb` 交给运行时，而且只能报这个 DDI 允许的类别。它属于可能内存不足的一类（AllowOutOfMemory），允许的只有 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`；报其余错误码时，运行时把它判为驱动的关键错误，先写 Dr. Watson 记录，再有意移除设备 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:15-17、44-45]。参数不合格与缺后端都是驱动内部状态的错误，因此报 `D3DDDIERR_DEVICEREMOVED`，原因由日志行写出。

## 尚未实现的部分

- 提交失败后运行时的恢复路径。本模块只按上面的规则回报，设备丢失之后如何重建由运行时与设备模块决定。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 一次 `QueueSubmit2` 交一整批 | 运行时一次 `ExecuteCommandLists` 就是一批；分批提交会让完成时间线多出中间点 | 每张命令列表提交一次 | [SDK: um/d3d12umddi.h:1735-1738] |
| 空批也提交、也信号 | 提交点与调用次数一一对应，调用方不用为 0 张列表另写一条路径 | 0 张时直接返回、不信号 | [推断] |
| 信号阶段掩码取 `ALL_COMMANDS` | 这批命令全部完成后才信号，与运行时的完成语义一致 | 取 `TOP_OF_PIPE`（提前信号） | [推断] |
| 入口不加锁 | 锁属于队列对象，前端从收集到提交都在锁内；PanVK 一侧再加一把锁会多一层且次序难定 | 在 PanVK 一侧加锁 | 见"并发" |
| 提交失败时不推进点 | 点只表示已经交到内核的提交；失败的那批没有交出去 | 先推进点再提交 | 见"失败时的行为" |
| 任一张列表不合格时整批不交 | 运行时一次 `ExecuteCommandLists` 是一批；交一半会让完成时间线的点与运行时的预期错位 | 跳过不合格的列表、交其余的 | [SDK: um/d3d12umddi.h:1735-1739] |
| 0 张列表不提交 | 没有要交的命令，也没有要推进的点；与 PanVK 一侧的"空批也信号"分工不同 | 0 张时也提交一次、推进一个点 | [推断] |
| 收集命令缓冲用堆 | 条数由运行时决定，栈上放不下；拼接后的数组只在提交期间有效 | 固定大小的栈数组 | [推断] |
| 经 `pfnSetErrorCb` 只报 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED` | 这个 DDI 只允许这两种，其余错误码被运行时当作驱动的关键错误 | 校验失败报 `E_INVALIDARG`、缺后端报 `E_FAIL` | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:44-45]、[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandList.cpp:84、296] |
| 移除之后每台设备只报一次，其余批丢弃并计数 | 说明页写明设备已移除时驱动不必报移除码，报告一次已经让运行时知道状态；重复报告只会把日志填满。丢弃的批不再交给后端：队列在移除之后不再完成 | 每次提交都报告；丢弃但不计数 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:41]、`d3d12_queue_execute_command_lists` 的丢弃分支 |
| 后端失败的折算除内存不足外都算移除 | 提交入口只允许报两个码，内存不足与设备无关，其余失败无法再细分，运行时也按移除处理 | 其余失败报 `E_FAIL` | `d3d12_removed_submit_report` |
| 错误回报放在队列锁外 | `pfnSetErrorCb` 是运行时的回调，持有队列锁时回调可能重入 | 在锁内回报 | [推断] |
