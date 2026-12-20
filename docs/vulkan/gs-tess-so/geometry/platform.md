# 几何着色器模拟的硬件事实

本文件写 Mali-G610 的 IDVS 与命令流暂存寄存器、计算与绘制共用 0～39 号寄存器的规则，以及 PanVK 用哪些脏位重写这些寄存器。本模块的设计见 [design.md](design.md)。

- 文档号：`VK-GTS-GEOM`。

## 1. IDVS 与寄存器

IDVS（index-driven vertex shading）是 Mali 的按索引顶点着色。一次绘制里，位置段先为每个顶点算位置，图元被裁掉就不再执行 varying 段。两段都在顶点/分块子队列的命令流里发 `RUN_IDVS`。

- IDVS 用命令流暂存寄存器 0～60（v10）[参考: src/panfrost/genxml/v10.xml:882-919]。
- 计算用 0～39 号：SRT_0～3 是资源表，FAU_0～3 是推常量，SPD_0～3 是程序描述符，TSD_0～3 是线程本地存储，32 号是全局属性偏移，33～39 号是工作组大小与作业偏移、尺寸 [参考: src/panfrost/genxml/v10.xml:855-880]。
- IDVS 在 0～31 号上是同样的四组，33～39 号换成绘制的参数：索引数、实例数、索引偏移、顶点偏移、实例偏移、DCD2、索引缓冲大小 [参考: src/panfrost/genxml/v10.xml:882-906]。
- 40 号以上是 IDVS 自己的：分块上下文、裁剪框、深度夹取、遮挡查询、varying 缓冲大小、混合描述符、深度模板、索引缓冲、`TILER_FLAGS`、DCD0/1、图元大小 [参考: src/panfrost/genxml/v10.xml:907-919]。计算不涉及这些。

两种作业用的是同一个寄存器文件。一条流上先发计算、再发 `RUN_IDVS`，计算写过的 0～39 号还在寄存器里，绘制会读到计算的值。PanVK 只在图形状态变脏时重写 IDVS 寄存器。因此每次在顶点/分块命令流上发完计算，`cmd_gs_compute_reset_idvs` 都要把对应的图形状态置脏，同一次绘制在发 IDVS 前由 `prepare_vs`、`prepare_fs`、`prepare_push_uniforms` 与 `prepare_dcd` 重写。

## 2. 哪个脏位管哪个寄存器

下表按 v10 的编号列出 PanVK 实际使用的 IDVS 寄存器、写它的函数和重写条件。计算改写的寄存器都在这 0～39 号里，置脏函数按这一列置位。

| 号 | 硬件名 | PanVK 在哪里写 | 重写条件 |
|---|---|---|---|
| 0～1 | `SRT_0` | `prepare_vs` | `VS`、`DESC_STATE` 或顶点驱动集变脏 |
| 2～3 | `SRT_1` | 不写 | — |
| 4～5 | `SRT_2` | `prepare_fs` | `FS` 或 `DESC_STATE` 变脏 |
| 6～7 | `SRT_3` | 不写 | — |
| 8～9 | `FAU_0` | `prepare_push_uniforms` | `VS_PUSH_UNIFORMS` 变脏 |
| 10～11 | `FAU_1` | 不写 | — |
| 12～13 | `FAU_2` | `prepare_push_uniforms` | `FS` 或 `FS_PUSH_UNIFORMS` 变脏 |
| 14～15 | `FAU_3` | 不写 | — |
| 16～17 | `SPD_0` | `prepare_vs` | `VS` 或 `IA_PRIMITIVE_TOPOLOGY` 变脏 |
| 18～19 | `SPD_1` | `prepare_vs` | `VS` 变脏 |
| 20～21 | `SPD_2` | `prepare_fs` | `FS` 变脏 |
| 22～23 | `SPD_3` | 不写 | — |
| 24～25 | `TSD_0` | `update_tls` | 命令缓冲里第一次绘制，或每次计算之后（`state.gfx.tsd` 为 0） |
| 26～31 | `TSD_1`～`3` | 不写 | — |
| 32 | `GLOBAL_ATTRIBUTE_OFFSET` | 每次绘制写 | 每次绘制 |
| 33 | `INDEX_COUNT` | 每次绘制写 | 每次绘制 |
| 34 | `INSTANCE_COUNT` | 每次绘制写 | 每次绘制 |
| 35 | `INDEX_OFFSET` | 每次绘制写 | 每次绘制 |
| 36 | `VERTEX_OFFSET` | 每次绘制写 | 每次绘制 |
| 37 | `INSTANCE_OFFSET` | 每次绘制写 | 每次绘制 |
| 38 | `DCD2` | `prepare_dcd` | `FS` 变脏（经 `fs_user_dirty`），或输入附件、颜色附件的映射变脏 |
| 39 | `INDEX_BUFFER_SIZE` | `prepare_index_buffer` | `IB` 变脏 |

表里的写点都在 `csf/panvk_vX_cmd_draw.c`，`update_tls` 的条件也在那里；寄存器号见 [参考: src/panfrost/genxml/v10.xml:882-906]。

同一个号上，33～39 号在计算一侧是 `WG_SIZE`、`JOB_OFFSET_*`、`JOB_SIZE_*`，在绘制一侧是上表的绘制参数。这就是"计算写坏了 IDVS 寄存器"的全部范围。

发完计算要置的位，集中在 `cmd_gs_compute_reset_idvs`：

| 状态 | 覆盖的寄存器 |
|---|---|
| `VS`、`DESC_STATE` | 0～1（顶点资源表）、16～19（顶点 SPD） |
| `FS`、`DESC_STATE` | 4～5（片元资源表）、20～21（片元 SPD）、38（DCD2，经 `fs_user_dirty`） |
| `VS_PUSH_UNIFORMS` | 8～9（顶点推常量） |
| `FS_PUSH_UNIFORMS` | 12～13（片元推常量） |
| `IB` | 39（索引缓冲大小） |
| 清 `state.gfx.tsd` | 24～25（TSD_0） |

32～37 号每次绘制都写，不需要脏位。2～3、6～7、10～11、14～15、22～23、26～31 号 PanVK 不使用，计算写坏它们不影响绘制。

## 3. 计算资源

顶点/分块子队列平时只申请 IDVS 与分块资源，提交时按命令流实际用到的资源补申请（`panvk_req_resource_mask`）。

- 报 `geometryShader` 的设备，建队列时为这条子队列录两条 `REQ_RESOURCE` 流：0 号只申请 IDVS 与分块，1 号再加 `CS_COMPUTE_RES`。两条相隔 64 字节，GPU 内核要求流的起点 64 字节对齐。
- 这条流上发过计算（几何各段、软件顶点着色器、预编译内核）时，提交前运行 1 号流。只改记账的掩码不够：没申请计算资源的流执行 `RUN_COMPUTE` 会一直等，见 [design.md 的计算资源](design.md#VK-GTS-GEOM-RES%20计算资源与屏障)。
- 只看这条命令流自己的 `req_resource_mask`，因此不用几何的程序运行的仍是 0 号流，申请的资源与起点相同。
- 提交时 `REQ_RESOURCE` 流排在用户流前面。
- gallium 在一条命令流里同时申请计算、分块、IDVS、片元四种资源，先计算后 IDVS，已在开发板上运行通过 [参考: src/gallium/drivers/panfrost/pan_csf.c:410-411]。

## 4. 计算写与后续读

计算结果的读有两种：后面的计算段，以及 rast 的 IDVS（把计算写的缓冲当顶点或索引缓冲读）。读之前要等计算写完并失效只读缓存（`cmd_gs_compute_barrier`）。

- 等：这条命令流的全部 iter 槽，掩码取 `dev->csf.sb.all_iters_mask`。不读当前槽号，v10 与 v11 用同一条写法。
- 缓存：L2 不动，LSC 清，其它只读 L1 失效。理由是 L2 统一、LS 缓存与 L2 一致，GPU 内部的写后读只需要失效纹理等只读缓存。
- 发的位置：每次计算派发之前、每次 `RUN_IDVS` 之前，直接绘制与间接绘制各补一次。没发过计算时不发任何指令。
- 为什么等全部槽：iter 槽是移动目标，每次切换渲染通道，`prepare_draw` 都把槽 +1。派发链在 `prepare_draw` 之前发出时，计算信号的是旧槽，只等新槽会等错。等全部槽不看槽号，因此不受槽号变化影响；提交路径的自等待也这样等。
- 代价：计算之前已在执行的 IDVS 都要等完。这一版不另开专属槽。

## 5. 线程本地存储

- 命令缓冲里的线程本地存储（栈）只有一块，`EndCommandBuffer` 按 `state.tls.info.tls.size` 分配。
- 每次派发计算前调 `cmd_dispatch_prepare_tls`，它把这个大小抬到本次程序的大小。因此块取发过的几何各段与软件顶点着色器里的最大值。
- 每段还有自己的 TSD，栈大小取这一段自己的。
- 有几何着色器时，硬件顶点阶段是 rast 段。`update_tls` 用 `get_vs_variant` 取 rast 变体，rast 的栈大小经 `update_tls` 计入共享栈的最大值。
- gallium 同样取各段（含软件变体与 count）里最大的 [参考: src/gallium/drivers/panfrost/pan_cmdstream.c:4044-4049]。

## 6. 只在 v10 验证

上面都是 v10 的编号。v12、v13 的 IDVS 暂存寄存器仍有顶点与片元的 SRT、FAU、SPD、TSD，号相同，但整张表与计算寄存器布局不同，没有上板验证 [参考: src/panfrost/genxml/v12.xml:1122-1129]。计算与 IDVS 在 v10 上的重叠目前只有源码依据，没有专门的开发板用例；几何、流输出与统计的绘制链已经接上，上板时一起判。
