# 影子页表的设计

本文件写影子页表的形状、首次填充、叶级与上级写入的同步、可见性、释放、并发规则，以及这些选择的理由和它做不到的事。

## 概述

视频单元的 IOMMU 用两级的页表：目录 1024 项，每个目录项指向一张页表页，页表页 1024 项，每项映射 4 KiB。地址 `[31:22]` 选目录项、`[21:12]` 选页表项、`[11:0]` 是页内偏移，因此一张目录覆盖 4 GiB `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:314-318]`。两种表格式的两级下标相同，差别在表项的编码（下一节）：vdec0 用瑞芯微第 2 版，AV1 用 VSI 1.2。一个进程最多两份影子页表，与它的视频上下文属于哪个单元对应：第 2 版给节点 1，VSI 给节点 2；两份都由同一条分页执行路径同步，各自独立分配与释放。

GPU 页表是四级的、每级 512 项：根表覆盖 512 GiB，叶表一项 4 KiB、一张叶表覆盖 2 MiB `[参考: driver/render.h 的 RKG_RESV_LEAF_SPAN]`。

两种页表的结构不同，映射的地址范围也不同，影子页表只覆盖 4 GiB 以下：

| 页表 | 级数 | 每级项数 | 覆盖范围 | 项的内容 |
|---|---|---|---|---|
| GPU 页表 | 4 | 512 | 512 GiB | LPAE 描述符，含分配句柄 |
| 影子页表 | 2 | 1024 | 4 GiB | 物理地址（第 2 版 40 位、VSI 的目录项 32 位）加属性位 |

## 表格式

`RKG_VID_SHAD` 的 `Fmt` 字段选定表格式（`RKG_VID_SHAD_FMT_V2` 或 `RKG_VID_SHAD_FMT_VSI`），首次填充与叶级、上级同步都按它编码：

| 格式 | 页表项 | 目录项 | 表页的位置 |
|---|---|---|---|
| 第 2 版（`RKG_VID_SHAD_FMT_V2`，vdec0） | 物理地址 `[31:12]` 放 `[31:12]`、`[35:32]` 放 `[11:8]`、`[39:36]` 放 `[7:4]`；bit0 有效、bit1 可读、bit2 可写 | 与页表项同一编码，能表示 40 位 | 表页缓存（`RkgTablePageAlloc`），可以在 4 GiB 以上 |
| VSI（`RKG_VID_SHAD_FMT_VSI`，AV1） | 物理地址 `[31:12]` 放 `[31:12]`、`[39:32]` 放 `[11:4]`；bit0 有效、bit2 可写，没有可读位 | 页表页物理地址 `& 0xFFFFFFC0` 加 bit0 有效，只存 32 位 | 必须 4 GiB 以下：`gem.c` 的 `RkgTablePageAllocBelow4G` |

- 编码不在这里重写：叶级与上级写入按格式调第 2 版的 `RkgVidMmuEnt` 或 `video_vsi_calc.h` 的 `RkgVidVsiPte`、`RkgVidVsiDte`，VSI 的编码见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)与[Verisilicon IOMMU 1.2 的设计](../../iommu/vsi-iommu/design.md)的"表项编码"。
- VSI 没有可读位：影子同步在第 2 版里把可读与可写两位都置 1，VSI 的编码只有有效与可写（理由同下面"叶级同步"的两位取舍）。
- VSI 的页表页 ≥ 4 GiB 时目录项编不出：这一页不写、还回表页缓存（不留在页表页表里），计 `RKG_VID_SHAD_RES.PageHigh`，并记下页表页物理地址与正在写的 GPU VA，调用者据此写一行 `E` 级日志。第 2 版没有这一条，它的目录项能表示 40 位。
- 目录页本身也按格式用：第 2 版把目录物理地址编码后写进 `DTE_ADDR`，VSI 写进 `PTA[0]`（VSI 影子的建立在本模块，`RkgVidShadCreateVsi`；作业开始时切换目录归[作业执行与完成](../../engine/jobs/design.md)）。
- 两份影子各自一张目录、各自一套页表页；它们覆盖同一个进程的同一份 GPU 页表，因此内容逐项对应，只是编码不同。第 2 版的目录与页表页走表页缓存（可以在 4 GiB 以上），VSI 的 PTA 页、目录与页表页都走 4 GiB 以下的入口：VSI 的目录项与 `PTA[0]` 只存 32 位。


## 读 GPU 页表

GPU 页表由 VidMm 分配，本驱动只有它的表页物理地址，没有它的 CPU 地址。读它的做法照现有的只读走表查询（`0xE02`）：

| 步 | 动作 |
|---|---|
| 1 | `MmGetPhysicalMemoryRanges` 取物理内存表，一次走表只取一次；读之前核对该地址属于物理内存且不越过 40 位 |
| 2 | 第 `Lvl` 级（`0` = 叶表，`1` = 2 MiB 一项，`2` = 1 GiB 一项，`3` = 根表）的项下标 = `(Va >> (12 + 9 × Lvl)) & 0x1FF`，要读的描述符在 `表页物理地址 + 下标 × 8` |
| 3 | `MmCopyMemory` 带 `MM_COPY_MEMORY_PHYSICAL` **按整张表读 4 KiB**（每级 512 个 8 字节描述符，一次读完，之后在本地按第 2 步的下标取项）；表页物理地址按 4 KiB 对齐、一次读 4 KiB 不跨页；地址不在物理内存表里时返回失败 |
| 4 | 该项低 2 位不是 3 时按不映射处理并停止这一支；是 3 且 `Lvl` 不为 0 时，取其 `[47:12]` 作为下一级的表页物理地址，`Lvl` 减一后回到第 2 步 |
| 5 | `Lvl` 为 0 时读到的是 4 KiB 页的物理地址：同一个低 2 位编码在上级表示下一级表、在叶表表示页 |

级号的写法与分页记录一致（[GPU 页表与分页操作](../../../kmd/memory/page-tables/design.md)：叶 = 0、根 = 3），走表从根（`3`，首项覆盖 0）起往下减到叶（`0`）；LPAE 的级号是它的反序（叶 = 3）。各级的一项覆盖的 VA 分别是 4 KiB、2 MiB、1 GiB、512 GiB。这套读法在 `driver/escape.c` 已有实现（`RkgEscReadPhys64` 与 `RkgEscPtWalk`，按 LPAE 级号从根 0 往下走），本模块把同样的十余行写进 `driver/vmmu.c`，不调用 `escape.c` 的两个内部函数；区别是它们逐项读 8 字节，本模块按整张表一次读 4 KiB。限制：`MmCopyMemory` 按物理地址读要求 `PASSIVE_LEVEL`；分页记录的执行从提交入口进入，那个入口是 `PASSIVE`。

读的粒度与次数：一张表一次 `MmCopyMemory`，长度 4 KiB。4 GiB 全走一遍要读 2054 张表（1 张根表、1 张第 2 级表只用到其中 4 个项、4 张第 1 级表、2048 张叶表），约 2 千次读；物理内存表只取一次，之后每次读之前只在本地的范围表里查。按 8 字节逐项读时同样的范围要读约 100 万次，在 `PASSIVE` 的分页执行路径里会停住应用数秒，因此按表读。代价：每次多读了用不到的项，单次 4 KiB 的拷贝在 `PASSIVE` 下可以接受。

`MmGetPhysicalMemoryRanges` 要分配并释放一块内存，因此只在上级项写入与首次填充时走表，叶级同步不读 GPU 页表。

## 首次填充

第一个视频上下文建立时创建影子页表：一张目录（4 KiB）加按需分配的页表页。第 2 版在节点 1 的第一个视频上下文建立时创建（`RkgVidShadCreate`），VSI 在节点 2 的第一个视频上下文建立时创建并另加一张 PTA 页（`RkgVidShadCreateVsi`，第 0 项指向目录）。创建之后立刻从根表起走一遍 GPU 页表，把 4 GiB 以下的映射写成对应格式的表项。同一进程重复建同一份时什么都不做。

| 项 | 内容 |
|---|---|
| 根表物理地址 | 取进程 VM 的 `RootPa`（`RKG_VM.RootPa`，系统在 `SetRootPageTable` 时给的），为 0 时取 `RKG_PROCESS.RootPaSeen`（根级 `UPDATE_PAGE_TABLE` 观察到的目标表物理地址）；现成入口是 `RkgProcessQueryPt` 的 `RootPa` 出参，组合写法即 `(Vm->RootPa != 0) ? Vm->RootPa : P->RootPaSeen` |
| 走到的深度 | 四级，只保留 4 GiB 以下的部分 |
| 填写的范围 | 三个范围条件全满足的页 |
| 读失败的项 | 按不映射处理，计一次数并写一行 `E` 级日志，不判整次填充失败 |

限制：根表物理地址两个来源都没有时不填充。这种情形只出现在系统进程与从未见过根表写入的进程上；它们本来也没有 GPU 虚拟地址映射。此后由叶级同步逐步补齐。

取根表、填充与发布（写进程对象上的两个字段）三步在 `PagingLock` 内做完（`driver/vmmu.c` 的 `RkgVidShadCreateOne`）。原因：该进程的页表更新由系统的分页上下文提交、在 `PagingLock` 下执行，不经这个新建的视频上下文。不持锁时，填充读过某张叶表之后、发布之前到达的叶级 `UPDATE` 看到字段为 NULL 就跳过，影子缺这一项或留着旧项。持锁之后这条 `UPDATE` 要么在填充之前执行（填充读到新值），要么在发布之后执行（钩子同步它）。调用者持 `CtlLock`，锁序 `CtlLock` → `PagingLock`。目录与 PTA 页的分配在取锁之前做。

## 叶级同步

叶级写入是同步的主路径。`RkgPgExecUpdate` 写完 GPU 叶表之后调用钩子，参数是整张叶表的 CPU 地址、起始下标、起始 VA、项数、级（`0`）与两个地址（源表与目标表，只进日志）。这一级不需要读 GPU 页表：要同步的项就是刚写进去的原值，钩子按 `StartIndex + i` 从叶表里读——预留区被改写过的项读到的也是改写后的表描述符。

| 步 | 动作 |
|---|---|
| 1 | 用纯函数算这一段在影子页表里的位置：首项的目录下标、页表下标，以及这一段是否落在 4 GiB 以下、是否与预留区或保留区相交 |
| 2 | 相交的部分逐页跳过，其余逐页处理：有效项按表格式写（第 2 版写"物理地址 + 有效 + 可读 + 可写"，VSI 写"物理地址 + 有效 + 可写"），无效项写 0 |
| 3 | 新用到的页表页在这里分配；VSI 格式的页表页走 4 GiB 以下的取页入口。分配失败时这一页不写，计数并写一行 `E` 级日志；分配到的页 ≥ 4 GiB（VSI 的目录项编不出）时同样不写，计 `PageHigh` 并记下原因 |
| 4 | 全部写完执行一次 `dsb sy` |

- **可读与可写两位一律置 1**（只读的映射也置可写）：页表项的位 1 与位 2 之中哪一位是读、哪一位是写，主线的编码是位 1 可读、位 2 可写 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:277-295]`，但本板上没有验证过。两位都置 1 时两种解释都放行，解码器写输出帧需要写权限，只读映射被放宽为可写是可接受的代价：影子页表只含本进程自己的映射，放宽权限不会使它访问到别的进程的内存。
- 首项地址与起始下标不一致时不写影子，只写一行 `W` 级日志：这种记录按 `FirstPteVirtualAddress` 定位与按 `StartIndex` 定位会得到不同结果，写哪一个都可能写错，因此整条跳过。GPU 页表那边的执行路径对预留区已经做了同样的防御。
- 叶表的项数固定是 512，起始下标与项数都在记录里；两者相加超过 512 时按 512 截断并置 `Clipped`（分页记录的生成端已经拒绝这种记录，这一条是防御）。
- 写入只用对齐的 32 位 `volatile` 写：影子的表页来自表页缓存，是写合并映射，契约与 `RKG_PROCESS` 的预留区叶表相同（只用对齐的 4/8 字节 `volatile` 写），整片清零也不交给 `memset`。
- 同一条记录对进程存在的每一份影子各同步一次：第 2 版在前、VSI 在后（`RkgVidShadSetPlan` 给出份数与次序）。只有一份时行为与那一份单独存在时逐项相同。

## 上级同步

上级表项（`Level` 1、2 或 3）变化时，覆盖的 VA 范围可能很大：一个 `Level` 1 项覆盖 2 MiB 并指向一张叶表，一个 `Level` 2 项覆盖 1 GiB，一个 `Level` 3 项覆盖 512 GiB。三种级的处理相同，影子页表按下面的规则处理：

| 上级项的写入 | 影子页表的动作 |
|---|---|
| 置无效 | 把覆盖范围内落在 `0xFFE00000` 以下的影子表项整段清掉（上界截在窗口的起点），页表页保留供再次分配 |
| 置有效 | 按 GPU 页表重走覆盖范围（只走 `0xFFE00000` 以下的部分），逐页重写影子表项 |

重走的做法：

| 步 | 动作 |
|---|---|
| 1 | 子表物理地址取自本次写入的项（该项的表描述符 `MCUPT_DESC_TABLE | 表页物理地址`，`& MCUPT_PA_MASK` 得到表页物理地址）；写入的是多项时逐项处理。`Level` 1 的子表就是叶表，走表只剩一级 |
| 2 | 从子表起按"读 GPU 页表"逐级往下读到叶；中途遇到无效项或块描述符时，该子表覆盖的范围按不映射处理 |
| 3 | 读到的页按三个范围条件筛选，满足的写成"物理地址 + 有效 + 可读 + 可写"，不满足的清 0 |

- 子表物理地址的取法与 GPU 页表执行路径取预留区叶表相同：有效表描述符就是 `MCUPT_DESC_TABLE | 表页物理地址`，`& MCUPT_PA_MASK` 得到表页物理地址。钩子读的是刚写进上级表的原值，因此 `Level` 1 的预留区项被改写成 KMD 叶表描述符时，走表走的是那张 KMD 叶表（其中的 VA 落在预留区，按范围条件被筛掉）。
- 重走最多覆盖 4 GiB，即 2048 张叶表、约 100 万项。实际上级项写入只在 VidMm 驱逐或重建表页时发生，正常解码期间不出现。
- 影子页表不保存任何来自 VidMm 表页的 CPU 地址：影子内容只由 GPU 页表的当前内容得出。因此 VidMm 回收或替换上级表之后，影子不会留着旧表的内容，也不会把别的进程的描述符写进本进程的影子。
- 置无效时清、置有效时重走，两种情况都不留空窗：清掉的范围在同一个钩子里要么被重走填上，要么按不映射处理，不存在"清掉之后等下一次叶级写入"的状态。
- 两份影子在同一次钩子里重走：物理内存表只取一次、两份共用，各自按自己的表格式写表项。两份的页表页都按需分配，互不影响。

## 复制页表项

`COPY_PAGE_TABLE_ENTRIES` 把一张源表的若干项原样拷进目标表。这条记录里没有虚拟地址，也没有级：`CpuVirtual` 是目标表的地址、`FirstPteVirtualAddress` 复用为源表的地址、`Level` 为 0。因此无法确定被改写的映射落在影子的哪几个槽号上，"按目标表的内容同步"在这个钩子里写不成代码。

这条记录也不带进程：`DXGK_BUILDPAGINGBUFFER_COPY_RANGE` 没有 `hProcess` [SDK: shared/d3dkmddi.h:4676-4683]，目标表属于哪个进程同样定位不到。

做法：遇到这条记录就把本设备全部进程的影子在 `0xFFE00000` 以下整张清空（最上面 2 MiB 的 SRAM 行缓冲窗口留着，见[SRAM 行缓冲](../sram-rcb/design.md)）。全部影子挂在设备级的链 `GPU_VIDEO.VidShadAll` 上（发布时挂、还页或交给扣留项时摘，都在 `PagingLock` 下），钩子以进程为空调用时按这条链逐份清。每清一份计 `ShadClear` 与 `ShadCopyClear`，写一行日志（对象、项数、源表与目标表的地址），前 32 次 `W`、之后 `D`。

- 清空而不是不动：不动的代价是影子留着已经失效的映射，视频单元会按旧映射访问到已经改归别人的页，写坏别的进程的内存。清空的代价是这一段暂时没有映射，作业访问到就触发 IOMMU 页错误，由[视频页错误](../page-faults/design.md)处理并复位视频引擎。两害相权，选页错误。
- 代价的范围：每次复制都清空整个 `0xFFE00000` 以下的范围，因此一个正在执行的作业可能因为这条记录而失败。这条记录只在系统重建页表时出现，正常解码期间不出现。
- 之后由叶级写入补齐：清空只影响本模块的表，GPU 页表不变；下一次叶级写入按自己的 VA 精确回填。

## 三个范围条件

影子页表只同步同时满足三条的映射：

| 条件 | 阈值 | 理由 |
|---|---|---|
| 在 4 GiB 以下 | 小于 `0x1_0000_0000` | 影子的目录是 1024 项，覆盖 4 GiB |
| 不在内核预留区 | 不在 `[ResvStart, ResvStart + 256 MiB)` 之内 | 预留区由 VidMm 的地址与 KMD 叶表描述符组成，描述符的格式与瑞芯微表项不同，无法直接写成影子表项 |
| 在 `0xFFE00000` 以下 | 小于 `0xFFE00000` | 最上面 2 MiB 由[SRAM 行缓冲](../sram-rcb/design.md)的两个窗口占用：vdec0 的窗口在 `0xFFF00000`、vdec1 在 `0xFFE00000`，各 1 MiB；同步不写这一段 |

三个条件与[作业校验](../../engine/validation/design.md)核对地址字段的条件相同，并且由同一个纯函数判断：同一地址在提交时被判为合法、在执行时却没有映射，会让用户态无法理解失败的原因。地址来自提交的 32 位字段时，"4 GiB 以下"由字段宽度自动满足，校验只判后两条；影子这边输入是 64 位的 GPU VA，三条都判。

## 可见性

写完影子表项之后执行一次 `dsb sy`，不再做 DC 清理：影子的表页取自表页缓存，是写合并映射，写入不经过数据缓存，`dsb` 之后 IOMMU 读到的是写好的内容。这一点与预留区的 KMD 叶表相同，见[GPU 页表与分页操作的设计](../../../kmd/memory/page-tables/design.md)。

IOMMU 的 TLB 在两处清除：

- 作业开始时整表清除，见[作业执行与完成](../../engine/jobs/design.md)：清除与写目录地址都在停顿中进行，见[瑞芯微 IOMMU 第 2 版的设计](../rk-iommu/design.md)的"切换页目录"。
- 清掉一项已经映射的表项时，对正在用这份影子执行作业的单元按 IOVA 清那一行：组内偏移 `0x10` 写这个 IOVA，一组一笔；AV1 的 VSI 没有按 IOVA 的寄存器，整表刷一次。清的范围是这条分页记录动到的页，清在钩子返回之前（这条分页记录报完成之前）完成。原因：系统解除映射之后可以复用这些物理页，而参考把"释放之后不再访问"的义务放在用户态驱动上，没有一处说系统会等在途作业做完 [参考: ext-src/ms-ddi-gpuva-evict/nc-d3dumddi-pfnd3dddi_freegpuvirtualaddresscb.md:50-52] [参考: ext-src/ms-ddi-gpuva-evict/nc-d3dumddi-pfnd3dddi_evictcb.md:68]；写序照主线 `rk_iommu_zap_lines`，先按组、组内按 IOVA 先后 [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:366-371]。
  - 只在单元确实还在用这份影子时清：在引擎的 `VidJobLock` 内判"队首作业在执行的影子就是这一份、单元在运行、组窗口已映射"，任何一条不成立就一笔都不写。判定次序与五种结果见 [reference.md](reference.md) 第 1.3 节。没有在执行的作业时不清：下一次作业开始时整表清除。
  - 一次持锁最多写 64 个 IOVA，超过时分批，每批重新取锁、重新判定（两次判定之间队首可能已经换了作业）。锁内只做判定与寄存器写，不写日志、不分配。
  - 写有效项的同步不清 TLB：一次作业的写表可能落在数十次同步上，每次都清 TLB 会把解码核的读请求全部变慢，这些写由作业开始时的整表清除覆盖。
  - 清 TLB 之前先做一次 `dsb sy`：表页是写合并映射，写在屏障之前对 IOMMU 不可见，此时清 TLB 只会让单元按内存里的旧表项重新填一次。
  - 代价：清掉 N 页时，每台在用的引擎每一组写 N 笔。复制页表项那条记录清空整张影子，最坏情况按当时映射的页数写那么多笔。

叶级同步正常完成时不写日志，只累加计数（进程销毁时的释放行写出 `synced N pages`）；首项地址与起始下标不一致、读失败、页表页分配失败与截断才写行。清 TLB 的汇总行只写一次同一原因的第一次，见 [reference.md](reference.md) 第 5 节。

## 出错时的读回诊断

作业上报 IOMMU 页错误时，复位工作项在清队列之前（`PASSIVE`）写一行 `E`，指出寄存器、影子与 GPU 页表三处在故障地址上的样子。实现在 `driver/vid_reset.c` 的 `vidPfWalk`，解码与判定是 `driver/video_rst_calc.h` 的纯函数 `RkgVidPfWalkDecode` 与 `RkgVidPfWalkJudge`。

| 读什么 | 怎么读 | 何时 |
|---|---|---|
| 两组 `DTE_ADDR` | 寄存器读数，与本作业的写值按 `[31:4]` 比较（`RkgVidMmuDteSame`） | DPC 判出故障时，复位之前 |
| 影子目录项 | 目录物理地址 + 故障地址 `[31:22]` × 4，按物理地址读 4 字节 | 工作项里 |
| 影子页表项 | 目录项解出的页表页物理地址 + 故障地址 `[21:12]` × 4；目录项无效时不读 | 工作项里 |
| GPU 页表的叶描述符 | 从提交时记下的根表物理地址起逐级读（与 Escape `0xE02` 只读走表共用 `escape.c` 的 `RkgEscWalkGpuVa`） | 工作项里 |

- 按物理地址读用 `MmCopyMemory`，先核对地址整段落在 Windows 管的物理内存里，不在时按读不到处理。影子表页的 CPU 映射是写合并的，`MmCopyMemory` 另建一个临时映射来读；表项写入之后已经做过 `dsb sy`，读到的是内存里的值【推断：临时映射的缓存属性与写合并映射不同，读之前 CPU 缓存里没有这一行时读的是内存】。
- 影子页在读时还没有还：故障作业留在队首等复位，进程在这之前销毁时，清队列扣住这一份影子页表。
- 判定按下表的次序取第一条成立的：

| 次序 | 条件 | 行里的 `layer` |
|---|---|---|
| 1 | 单元实有的任一组的 `DTE_ADDR` 读回与写值不一致（只有一组的单元不计第二组，见表后） | `directory switch: DTE_ADDR does not hold this job's directory` |
| 2 | 影子或 GPU 页表有一处读不到，或根表物理地址不知道 | `incomplete: a table could not be read` |
| 3 | GPU 页表在这个地址没有有效的叶 | `GPU page table: no mapping at this address (residency)` |
| 4 | 影子目录项无效 | `shadow sync: directory entry invalid` |
| 5 | 影子页表项无效 | `shadow sync: page table entry invalid` |
| 6 | 影子与 GPU 页表的物理页不同 | `shadow sync: shadow and GPU page table point to different pages` |
| 7 | 影子页表项缺这次访问要的可读或可写位 | `shadow entry: the read or write bit for this access is clear` |
| 8 | 以上都不成立 | `registers and tables agree: TLB, switch order or table visibility` |

- 第 1 条按单元实有的组数判（`rk_iommu_v2.h` 的 `RkgVidPfDteOk`）：vdec0、vdec1 与两个编码核有两组；VDPU121、rkjpegd、四个 JPEG 编码核、RGA3 两核与 IEP2 只有一组，快照把第二组的读数填成 `0xFFFFFFFF`，诊断行照样写出这个值，判定不计它。读回只比较硬件保存的 `[31:4]`。
- 故障地址在影子与 GPU 页表两边都没有映射时判第 3 条：地址落在本进程的所有映射之外，是单元自己计算的地址越界，不是影子同步的问题。

- 第 8 条表示寄存器与内存里的表都对，单元用的却不是这份表：TLB 没有清掉、切换页目录的顺序不对，或表写入对 IOMMU 不可见。
- 每次页错误一行，前 16 次写整行，之后只计数（`GPU_VIDEO` 的 `VidPfWalkCount`）。行文见 [reference.md](reference.md) 第 5 节。

## 释放

`driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess`（前半在 `driver/paging.c` 的 `RkgPgDestroyBegin`）在把进程标记为失效之后调用释放：

1. 取 `PagingLock`。
2. 清掉这个进程在两个视频引擎上的作业（`RkgVidJobPurge`）。清掉的若是某个引擎正在执行的队首，清队列按引擎登记一项扣留，见下一节。
3. 按 `RkgVidShadSetPlan` 逐份处理：第 2 版在前、VSI 在后，没有的那一份跳过。每份先清掉进程对象上自己的两个字段，再判断是否被扣留：在它的引擎上被扣留（第 2 版对 vdec0，VSI 对 AV1）就交给扣留项，不还页，写一行 `W`；没被扣留就还页。
4. 还页时先逐张把页表页还给表页缓存，再还目录页；VSI 最后还 PTA 页（`PTA[0]` 指向目录）。记一次计数并写一行 `I` 级日志（VSI 的行另写 PTA 页的物理地址）。
5. 放 `PagingLock`（放锁在 `driver/paging.c` 的调用点）。

- 次序固定为第 2 版在前、VSI 在后，同一进程里两份互不引用对方的页：先还哪一份都不影响另一份，固定次序只为日志可读与用例可核对。VSI 的 PTA 页最后还，因为它指向目录，先还 PTA 则目录项在表页缓存里短暂指向一张已归还的页。
- 上下文是否都销毁了不作为释放的前提：第 2 步按进程的归属键（进程 VM 的 `RKG_VM.Seq`）清作业，不看上下文。清掉的作业若正在执行，单元可能还在按那一份影子访存，这一份走扣留，不当场还。
- 释放与影子同步在记录路径上靠 `PagingLock` 串行：记录路径（提交入口执行 `RkgPagingExecute`）在 `PagingLock` 之下调钩子，已经进了钩子的记录因此先执行完；不串行时，已取到影子对象的钩子会继续往页表页里写，而那些页已经还给表页缓存、可能接着分给别的进程的 KMD 叶表，写进去就是写坏别的进程的页表。锁序按分页执行路径的既定次序（`PagingLock` → `HwGate` → `AsLock`），本处只取最外层，反序的持有者不存在：驱逐钩子在 `PagingLock` 之下杀组，不回头等进程销毁。
- 立即路径不持 `PagingLock`，本模块不覆盖它与释放的并发：`pDmaBuffer == NULL`（分页进程自己的页表初始化）或私有数据区长度为 0（配置错）时，`RkgDxgkBuildPagingBuffer` 当场执行 `RkgPgExecUpdate`／`RkgPgExecCopy`，全程无锁，因此释放可能与它交错。这条路径出现在分页进程自己的页表初始化上，那个进程没有视频上下文，`RKG_PROCESS.VidShad` 为 NULL，钩子直接返回，不访问影子页表；另一处是私有数据区长度为 0 的配置错：这一档没有地方放记录，`RkgPgExecUpdate`／`RkgPgExecCopy` 当场执行，分页仍然工作，视频作业也仍然可以提交，因此那个进程上的钩子是无锁运行的。本模块不覆盖这一档的并发，结论不变（它只在 `PagingBufferPrivateDataSize` 被填 0 时出现，本身是配置错）：影子字段的累加是普通加法，与释放或其他同步交错时会丢一次计数更新。除这两种情形外，本模块的影子同步都在记录路径上。
- 影子页表之外没有别的每进程结构，因此释放在一处完成。

## 扣留与归还

清队列（`driver/vid_reset.c` 的 `vidJobPurgeRun`）清掉某个引擎正在执行的队首、而单元仍在运行时，单元可能还在按那一份影子访存（四个第 2 版的引擎 vdec0、编码核 0、vdec1 与编码核 1 按 `DTE_ADDR`，AV1 按 PTA）。这一份不能当场还回表页缓存：表页缓存同时供 KMD 叶表使用，还掉的页可能马上分给别的进程，单元再按它走表就会写到任意物理页。次序与厂商驱动相同：先停引擎、再复位、最后释放映射 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2025-2031][参考: 同文件:2061-2071]`；主线驱动同样只在主设备挂起之后才关分页 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1168][参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1331-1338]`。系统不保证 `DestroyProcess` 到达时节点已经空闲（[dxgkrnl 的其他行为](../../../external/dxgkrnl/other.md)的"进程、上下文与销毁"一节），因此五个引擎都要扣留。

| 引擎 | 访存用的影子 | 扣留项的格式 |
|---|---|---|
| 0（vdec0） | 每进程那一份第 2 版 | `RKG_VID_HELD_FMT_V2` |
| 1（AV1） | 每进程那一份 VSI | `RKG_VID_HELD_FMT_VSI` |
| 2（编码核 0） | 每进程那一份第 2 版（与 vdec0、vdec1、编码核 1 共用） | `RKG_VID_HELD_FMT_V2` |
| 3（vdec1） | 每进程那一份第 2 版（与 vdec0、编码核 0、编码核 1 共用） | `RKG_VID_HELD_FMT_V2` |
| 4（编码核 1） | 每进程那一份第 2 版（与 vdec0、编码核 0、vdec1 共用） | `RKG_VID_HELD_FMT_V2` |

- 登记：扣留项在取本引擎 `VidJobLock` 之前分配（`RkgVidShadHoldAlloc`），在摘下队首的同一段临界区里挂上设备级的扣留链（`RkgVidShadHoldPut`；`GPU_VIDEO.VidShadHeldList`，叶子自旋锁 `VidShadHeldLock`），内容是 {引擎、格式、归属键、进程号、栅栏号}，格式取引擎描述的 `ShadFmt`。放锁之后才登记的话，并发的 `DestroyProcess` 会在这一段里清完本进程的队列、交还影子，找不到扣留项就把单元仍在访存的那一份还掉。归属键是被清作业所属进程 VM 的 `RKG_VM.Seq`，进程销毁时按它交出；进程号只进日志（虚拟机的全部进程在宿主上共用 `vmmem` 的进程号）。五个引擎一样登记；链不设上限，两个进程先后被清各占一项。放锁之后写一行 `W`。
- 交出：进程销毁时每一份影子各自判断（见上一节第 3 步）：凡是 {这一份的格式、本进程的归属键、未交出} 的项都取得它。第 2 版那一份可能同时交给引擎 0、2、3、4 的四项；同一进程的两份分别在 vdec0 与 AV1 上被扣留时，各自交给自己的那一项。
- 归还：某个引擎的单元停下之后，`RkgVidShadReleaseHeldEng` 只摘这个引擎的项：复位成功之后（复位动作的"还影子页表"一步，五个引擎相同），或该单元的下电链在关闭分页之后（清掉了已经启动的队首时，下电链先复位单元再关分页）。摘下的项拿着的那一份，链上没有别的项再拿着它时才还页：用它自己的 `Ops` 还（含 VSI 的 PTA 页），写一行 `I`（`held shadow table is returned`）；别的引擎的项还拿着它时只撤掉这一项，写一行 `D`（`another engine sharing that table still holds it`），由最后停下的引擎还。第 2 版的四个引擎共用同一份时，按 `RkgVidLifeDown` 的下电次序（编码核 1、编码核 0、vdec1、vdec0）由最后停下的 vdec0 还页。进程尚未交出的只撤掉登记，进程销毁时正常归还，写一行 `D`。清队列本身从不还页：单元不在运行可能是关闭分页失败之后，那时单元仍可能在访存。
- 登记时分配不到内存（项约 48 字节）：写一行 `E` 并计 `VidShadHoldFail`，这一份没有登记，进程销毁时正常归还。
- 纯逻辑（登记、按引擎查询、按格式交出、摘下与"最后一项才还"）在 `driver/vidshadhold.h`，主机单测与内核同一份；锁与还页在 `driver/vmmu.c`。

## 并发与加锁

| 位置 | IRQL | 规则 |
|---|---|---|
| 叶级同步（执行路径） | 与分页执行相同 | 在 `RkgPgExecUpdate` 之内调用，不另加锁；同一条路径同一时刻只由一处执行 |
| 上级同步与重走 | 同上 | 同上；物理读要求 `PASSIVE`，分页记录的执行满足 |
| 首次填充 | `PASSIVE` | 建视频上下文时，持 `CtlLock`；取根表、填充与发布在 `PagingLock` 内 |
| 复制页表项的清空 | 与分页执行相同 | 同叶级同步：在 `RkgPgExecCopy` 之内调用 |
| 释放 | `PASSIVE` | 进程销毁时，持 `PagingLock`（与记录路径串行；立即路径不持锁，见上一节） |
| 扣留链 | 任意（≤ `DISPATCH_LEVEL`） | `VidShadHeldLock` 是叶子自旋锁，持有时不拿别的锁；登记与还页在 `PASSIVE`、锁外 |

- 与分页执行同一把锁：影子同步发生在 GPU 页表的写入路径里，GPU 页表的执行路径不占用额外的锁（叶表物理地址在进程建立之后只读）。影子表的页表页指针只在同步路径与首次填充里改，二者靠 `PagingLock` 串行。
- 两份影子各自独立分配与同步，钩子按 `RkgVidShadSetPlan` 依次处理；两份的页表页指针只在各自的首次填充与同步里改，同一进程的构建与同步按上面的时机与锁规则串行。
- 首次填充与叶级同步不会互相覆盖：两者都在 `PagingLock` 内，填充期间到达的叶级写入排在发布之后执行。
- 重走期间可能有作业正在执行，本模块不试图与它互斥：`PagingLock` 只挡住提交入口，DPC 启动下一个作业不持有它，已经在执行的作业也不受影响。因此重写过程中正在执行的作业可能读到改了一半的表项，结果是 IOMMU 页错误，由[视频页错误](../page-faults/design.md)按故障处理并复位视频引擎。取舍：为这一段加互斥要把 DPC 的启动路径也锁上，代价是每次启动都等分页执行，而这个窗口只在 VidMm 重建表页时出现。

## 同步引擎的接口

同步引擎全部在 `driver/video_shad_calc.h`（经伞头 `driver/video_calc.h` 包含；静态内联，主机单测直接包含）。循环、分配与读表都经调用者给的回调，因此这一层只算：不写日志、不分配内存。签名见 [reference.md](reference.md) 第 1 节。

| 函数 | 做什么 |
|---|---|
| `RkgVidShadInit` | 绑定目录页与三个回调，清空页表页指针表 |
| `RkgVidShadFill` | 首次填充：从根表（`Level` 3）起走一遍，只写符合三个范围条件的映射；根表物理地址为 0 时置 `NoRoot` 并跳过 |
| `RkgVidShadLeaf` | 叶级同步：按 `StartIndex + i` 读刚写进去的项，逐页写或清；先核对首项地址与起始下标 |
| `RkgVidShadUpper` | 上级同步（`Level` 1～3）：置无效的项清覆盖范围，置有效的项起 `RkgVidShadWalk` |
| `RkgVidShadWalk` | 从一张 GPU 页表往下走到叶，逐页写影子；读失败的表按不映射处理（清范围、计数） |
| `RkgVidShadPut` | 一个 VA 写一项：页表页按需分配，分配失败计数并带出返回码 |
| `RkgVidShadClearSpan` | 把一个 VA 范围落在 `0xFFE00000` 以下的影子项清 0，页表页保留 |
| `RkgVidShadClearAll` | 清空整张影子（复制页表项那一路），只清 `0xFFE00000` 以下的项 |
| `RkgVidShadSetPlan` | 有哪几份影子（两份各自的标志），给出份数与固定的处理次序 |
| `RkgVidShadRelPlan` | 有哪几份影子（两份各自的标志），给出固定次序的释放步骤（每一份先还页表页、再还目录，VSI 最后还 PTA 页） |
| `RkgVidShadFreeStep` | 执行释放步骤的一步：还页表页、目录页或 PTA 页 |

五个结构：`RKG_VID_SHAD` 是每进程的引擎状态（目录页与物理地址、页表页指针表、每级一张 4 KiB 走表缓冲、回调、已分配的页表页数）；`RKG_VID_SHAD_OPS` 是三个回调（分配表页并带出返回码、还表页、按物理地址读一张 GPU 页表）；`RKG_VID_SHAD_RES` 带回一次同步的数字（写了几页、清了几项、走表几页、读失败与分配失败的次数与位置、整条跳过与截断的标记）；`RKG_VID_SHAD_SET_PLAN` 带回这次要处理哪几份影子与次序；`RKG_VID_SHAD_REL_PLAN` 带回一份影子的释放步骤与次序。累计计数不在这里，在 `GPU_VIDEO`（见 reference.md 第 4 节）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每份影子一张目录、只覆盖 4 GiB | 视频的缓冲在 4 GiB 以下；一张目录 4 GiB 够用，页表页按需分配 | 覆盖全部 512 GiB 的 GPU 地址空间 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:314-318]` |
| 页表项的可读与可写两位都置 1 | 这两位在板上没有验证过，都置 1 时两种解释都放行 | 按主线的编码只置可读或只置可写 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:277-295]` |
| 预留区的范围取自进程对象 | 预留区的起点每进程不同，由系统给的提示地址决定 | 用固定常量 `0x200000` | `driver/render.h` 的 `RKG_RESV_SIZE` |
| 按 GPU 页表重走，不缓存 VidMm 表页的 CPU 地址 | VidMm 可以回收或替换上级表，缓存的 CPU 地址随后指向别的表；只从 GPU 页表的当前内容取映射，就没有陈旧项 | 每进程存一张"2 MiB 区间 → 叶表 CPU 地址"的数组，用它重填 | `driver/render.h` 的"VidMm 的表，读它要走物理地址" |
| 用 `MmCopyMemory` 按物理地址读表 | VidMm 的表只有物理地址；同一套读法在只读走表查询里已经用过 | 新增一个表页缓存的物理地址查表接口 | `driver/escape.c` 的 `RkgEscReadPhys64`、`RkgEscPtWalk` |
| 只在上级项写入与首次填充时读物理内存表 | 读一次要分配并释放一块内存；叶级写入不需要读 GPU 页表 | 每次叶级写入都读 | — |
| 首项地址与起始下标不一致时整条跳过 | 两种定位方式得到不同的表项，写任何一个都可能写错 | 按 `FirstPteVirtualAddress` 强行定位 | `driver/paging.c` 对预留区的同款防御 |
| 写表之后只做 `dsb`，不做 DC 清理 | 表页是写合并映射，写入不经过数据缓存 | 每次同步后对整页做 `RkgDcCleanRange` | [GPU 页表与分页操作的设计](../../../kmd/memory/page-tables/design.md) |
| TLB 在作业开始时整表清除，清掉已映射的表项时按 IOVA 逐行清 | 一次作业的写表分散在数十次同步上，每次写表之后清 TLB 会把读请求全部变慢；而系统在解除映射之后可以复用物理页，不清那一行就会让单元经旧 TLB 写到已回收的页 | 每次写表之后都清 TLB；或解除映射之后不清、只靠下一次作业开始时的整表清除 | [作业执行与完成](../../engine/jobs/design.md)、[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:366-371] |
| 清 TLB 的判定与下电链共用 `VidJobLock` | 判定与写寄存器都在引擎锁内，下电链清队列的那一段取同一把锁、排在关闭分页与下电表之前：判为要清的那一次写一定在下电之前完成，下电之后 `VidJobBusy` 与"在运行"都已为假，不会再写 | 只靠"在运行"一位（它是无锁写的，赶不上断电窗口）；或每次清 TLB 都去问运行时电源引用（本驱动没有主线那一套 `pm_runtime_get_if_in_use`） | `driver/vmmu.c` 的 `RkgVidShadZapEng`、`driver/vid_reset.c` 的 `RkgVidEngPowerDownStop` 与 `vidJobPurgeSel`、`driver/video_hw.c` 的 `vidVdec0Down` 的次序 |
| 范围判定与作业校验共用同一个纯函数 | 同一地址在两处得出不同结论时，用户态无法理解失败的原因 | 两处各写一份判定 | [作业校验的设计](../../engine/validation/design.md) |
| 页错误时按物理地址读回影子与 GPU 页表并判定层次 | 一次上板就能分清寄存器、影子同步、驻留与 TLB 四层；影子引擎状态私有在 `vmmu.c`，按物理地址读不需要新的接口 | 只写故障地址，层次留到下一轮上板加日志再查 | `driver/escape.c` 的 `RkgEscWalkGpuVa` |
| 同步引擎带表格式字段，两种格式共用一份同步代码 | 两级下标与范围条件相同，只有表项编码不同；每进程第二份影子表（AV1 的 VSI）与 vdec0 的表现在走同一套首次填充、叶级与上级同步，第 2 版的结果逐项不变 | 为 VSI 另写一份同步引擎 | [Verisilicon IOMMU 1.2 的设计](../../iommu/vsi-iommu/design.md)的"表项编码" |
| VSI 的页表页走 4 GiB 以下的取页入口 | 目录项只存 32 位物理地址；普通表页（开发板实测的目录在 4 GiB 以上）编不进目录项 | 复用第 2 版的表页缓存，遇到 4 GiB 以上时把整次同步判失败 | `driver/gem.c` 的 `RkgTablePageAllocBelow4G` |
| 两份影子按同一份计划同步与释放 | 同一条分页记录改写的是两份表；次序固定（第 2 版在前）便于日志与用例核对，VSI 的 PTA 页最后还 | 两份各写一套钩子与释放路径 | — |
| 页表页 ≥ 4 GiB 时跳过这一项而不是整次判失败 | 一次同步里通常只有少数页表页，其余映射仍然有效；跳过一项只让那一页不可见，作业访问到就是 IOMMU 页错误 | 整条记录判失败、一个都不写 | [视频页错误](../page-faults/design.md) |

## 限制

- 逐行清 TLB 与厂商树的差别：厂商给 rkvdec、rkvenc 的 IOMMU 节点加了 `rockchip,shootdown-entire` [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4939-4950]，厂商驱动对这类节点不逐行写 `0x10`，直接返回（整表由别处清）[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:843-845]。本模块照主线逐行清，代价是清掉的页数多时写得多；好处是只作废这几页，同一次同步里没有动到的映射仍然有效。
- 与主线判断"IOMMU 是否在用"的依据不同：主线只在 IOMMU 有运行时电源引用时写（`pm_runtime_get_if_in_use`）[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:704-710]；本驱动没有同样的引用，改用"单元在运行、组窗口已映射、在执行的作业用的就是这份影子"，三条都在引擎的 `VidJobLock` 内判（`driver/vmmu.c` 的 `RkgVidShadZapEng` 取锁之后才调 `RkgVidShadZapPick`，写寄存器也在锁内）。
- 下电与清 TLB 之间没有窗口，靠的是同一把锁，不是"在运行"这一位：下电链在清"在运行"之后、关闭分页与下电表之前调 `RkgVidEngPowerDownStop`（`driver/video_hw.c` 的 `vidVdec0Down`，vdec1、AV1、两个编码核、VDPU121、rkjpegd、VEPU121、RGA3 与 IEP2 的链同一份次序），那一段经 `vidJobPurgeSel` 取**同一把** `VidJobLock` 清本引擎的整队并把 `VidJobBusy` 归 0（`driver/vid_reset.c`）。于是：
  - 判为 `YES` 的那一次写一定在整段持锁之内完成；停单元那一段只能在那之后拿到锁，而关闭分页与下电表又排在它之后，写不会落到已经断电的单元上。
  - 停单元之后 `VidJobBusy` 为 0、"在运行"为假，之后的判定只会是 `IDLE` 或 `OFF`，不会再写一次。
  - "屏蔽写 0 失败"那一支把"在运行"留到关闭分页之后才清（那一步的第 3 子步补写屏蔽），这一支单元仍带电、分页在关掉之前仍然有效，判定照样写不进断电窗口。
  - 由 `test\kshim\test_kmd_video.c` 的 `mmu zap after the unit went down` 用例核对（持锁做一次 ZAP 的写、再走停单元那一段，见 [testing.md](testing.md)）。
- `DXGK_OPERATION_FLUSH_TLB` 的时机、是否覆盖视频引擎，本机没有参考，本模块不依赖它。
- AV1 的 VSI IOMMU 没有按 IOVA 的寄存器，清一次是整表刷新：同一次同步里其他仍然有效的映射也会被作废，单元下一次访问要重新走表。
