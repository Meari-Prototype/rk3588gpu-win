# 块映射的设计

本文件写 `UpdateTileMappings` 与 `CopyTileMappings` 怎样把调用解析成块级结果、怎样与调用前的映射表差分并排进队列、驻留表何时写入、失败时怎样恢复，以及堆被拆时映射表与页表怎样不再指向它。接口与日志行见 [reference.md](reference.md)，运行时与规范的外部规则见 [platform.md](platform.md)。

## 概述

映射表：每份保留资源一张，每块一项，记（堆，堆内块号）或 NULL。表在建立保留资源时分配、全为 NULL，存放在保留资源的状态里（[保留资源的设计](../reserved/design.md)）。

页表更新经后端表的 `sparse_bind` 交给 PanVK 的稀疏绑定。映到堆的块绑堆的 PanVK 内存对象加 64 KiB × 堆内块号；NULL 块绑本资源的零页。

一次入口调用分两段：

1. 入口自己的解析与校验，得到"调用后的目标表"。任一项不合格时写原因，不改任何状态，也不经 `pfnSetErrorCb` 报告。
2. 共用的应用过程 `d3d12_tile_map_apply`：打包段整体检查 → 与调用前的表逐块比较 → 只对变化的块生成绑定 → 在本队列的提交锁内交出 → 成功后写映射表 → 在本队列上写驻留表。

结构照本项目 D3D11 一侧的块映射（[D3D11 平铺映射的设计](../../../d3d11/optional/tile-mapping/design.md)）与 vkd3d-proton 的 `UpdateTileMappings`：区域与范围同步遍历、同一块多次写取最后一次、NULL 映射绑到空内存 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:23402-23595]。与 D3D11 不同处：

- D3D12 一份资源的块可以来自多个堆。
- D3D12 没有平铺池，块映射到普通堆的 64 KiB 偏移上，也没有"换池时整表清空"一条。
- NULL 块绑本资源的零页，不绑共用的黑洞内存。

## UpdateTileMappings 的解析

`d3d12_tile_map_update` 按下表次序处理。前五条不合格时写原因并返回，不改状态。

| 次序 | 条件 | 不合格时 |
|---|---|---|
| 1 | `hCommandQueue` 是建出的队列 | 写原因 |
| 2 | 设备未移除 | 写原因，按认领报告一次 `D3DDDIERR_DEVICEREMOVED` |
| 3 | `hResource` 是保留资源 | 写原因 |
| 4 | `Flags` 只含 `NO_HAZARD`（0x1） | 写原因 |
| 5 | 区域与范围能解析（`d3d12_tile_plan_update`） | 写原因与不合格的区域或范围下标 |
| 6 | 有映射到堆的块时：堆建出且有内存对象、堆的类别允许本资源、每块的堆内块号落在堆里 | 写原因 |
| 7 | 打包段整体、变化块的绑定（`d3d12_tile_map_apply`） | 见下面各节 |

### 区域

区域按 x、y、z 再按子资源次序取块。`UseBox` 为假时从起点线性取 `NumTiles` 块，可以跨 mip 与数组。区域越界、`UseBox` 跨 mip 或落到打包级时拒绝。

四个数组为空时按 API 的缺省规则解析（`d3d12_tile_resolve_region`）：

| 情形 | 解析为 |
|---|---|
| 单个区域，起点与大小都为空 | 整份资源的全部块 |
| 只有大小为空 | 每个区域 1 块 |
| 区域数大于 1 而起点为空 | 拒绝 |
| 范围块数为空，单个范围 | 这个范围的块数等于区域总块数 |
| 范围块数为空，多个范围 | 每个范围 1 块 |

运行时在 DDI 上交空指针还是交填好的值，两种都按上表收下。三个块入口在 DDI 上的入参没有在开发板上取得（[platform.md](platform.md)）。

### 范围

每个范围的标志取 `NONE`（0）、`NULL`（0x1）、`SKIP`（0x2）、`REUSE_SINGLE_TILE`（0x4）之一；未知位与两位以上同时置拒绝。

| 标志 | 每块的结果 |
|---|---|
| `NONE` | 映到堆块 起始块号 + 范围内序号 |
| `NULL` | 映为 NULL |
| `SKIP` | 不产生结果，这一块保持调用前的映射 |
| `REUSE_SINGLE_TILE` | 范围内每块都映到起始块号这一块 |

区域总块数与范围总块数不等时拒绝。`NONE` 与 `REUSE_SINGLE_TILE` 的范围块数不为 0 而起始块号数组为空时拒绝。

同一次调用里同一块被写多次时，取最后一次 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:23402-23595]。

### 堆的核对

只有 `NULL` 与 `SKIP` 的调用不看堆，`hHeap` 可以为空。有映射到堆的块时：

- 堆必须建出，并有 PanVK 内存对象。
- 堆的类别必须允许本资源：缓冲、渲染目标或深度模板纹理、其余纹理三类，规则与放置资源相同（`d3d12_resource_heap_allows_category`）。
- 堆内块号 + 1 不超过 堆大小 ÷ 65536。

## 应用过程

`d3d12_tile_map_apply` 收调用后的目标表，两个块映射入口共用。

### 打包段整体检查

按目标表检查：每切片的打包块要么全部映射，要么全部为 NULL。部分映射时拒绝，表不变 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:5166-5180]。

### 差分

调用前的表在 `reserved_lock` 内（共享锁）复制一份。目标表与它逐块比较，只对变化的块生成绑定：堆不同，或同一个堆而堆内块号不同。没有变化的块时不调后端，返回 `S_OK`。

每块按绑定目标表（[保留资源的设计](../reserved/design.md)的"每块的绑定目标"）填进一批：图像区域或不透明区间。图像区域与不透明区间放进同一批，按块号次序。

堆的反向计数需要的记录项在绑定之前按这一批涉及的不同堆数备好，锁内不分配。

### 队列次序

页表更新排在本队列此前全部提交之后、此后提交之前。在本队列的提交锁内：

1. 先执行设备上待做的整份绑定（`d3d12_queue_run_reserved_pending_locked`），本批排在它们之后。
2. 以本队列最后一个信号点为同步点交这一批。
3. 完成点写回队列：下一次提交的信号值从完成点加一。

页表更新只排队，入口不在 CPU 上等完成点。WDK 规定页表更新"executed on the GPU only after the associated rendering context signaled **FenceValue** … When the page table updates are finished, the paging context signals the monitored fence object to **FenceValue**+1, allowing the rendering context to do tight interlocking with the page table updates" [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:53]。后端排出页表更新之后，在本队列的内核上下文上发一次 GPU 等待，等完成时间线到达完成点；此后进入这个上下文的工作（驱动的提交与运行时发的 `Signal`、`Wait`）都排在页表更新之后。因此，本队列上排着一个等"以后由 CPU 发信号的栅栏"的 GPU 等待时，块映射入口仍然立即返回。

后端失败而交回的完成点不为 0 时，表示已排出一部分，分页上下文仍会把时间线信号到这个点。这时同样先把完成点写回队列，再决定是否绑回；绑回以写回之后的最后一个点为同步点。否则绑回与已排出部分的信号值会重复。

`NO_HAZARD`（0x1）不改变这一次序。本驱动的提交是同步的：`pfnExecuteCommandLists` 返回时这一批已交到内核上下文，队列上没有"已录制、未交出"的工作。因此，不带 `NO_HAZARD` 时也没有要先交出的工作，两种取值都以本队列最后一个信号点为同步点，不打乱队列次序。提交的同步性见[命令队列提交](../../queues/submission/README.md)。

视频上下文组的队列拒绝改映射：它的最后一个点是段号，不是后端队列时间线上的点，不能作同步点。原因行请应用在 3D、计算或复制队列上改映射。

### 成功

在 `reserved_lock` 内（独占锁）：

1. 逐块写表。
2. 新旧堆不同时，旧堆减一块、新堆加一块（`d3d12_heap_tiles_remove`、`d3d12_heap_tiles_add`）。旧值取表里此刻的值，不取调用前复制的那份：拆堆可能已在同一把锁内把它改成 NULL。
3. 记下（后端队列，完成点），销毁资源时等它。
4. 记下驻留表待写，由本队列写（`d3d12_reserved_residency_mark_locked`）。

锁外再取本队列的提交锁，写驻留表（`d3d12_reserved_residency_flush`）：页表更新已在前一段提交锁内排出，本队列的上下文上随后有一次 GPU 等待接住它的完成点，写表进入同一上下文，因此排在页表更新之后；本队列此后的提交排在写表之后，读表的着色器看到新表。两段提交锁之间别的队列进入入口时不代写这张表。驻留表的格式与写法见[保留资源的设计](../reserved/design.md)的"驻留表"。

写表失败时表保持待写，由本队列的下一个入口再写，并按提交入口的口径报告：内存不足报告 `E_OUTOFMEMORY`，其余置设备移除、报告一次。

完成点按后端队列分别记：同一队列只留最大的点，别的队列尚未完成的点不覆盖，销毁时逐项都等。当同一资源先后在两条队列上改映射时，两条队列上的页表更新与写表都会被等到。

### 失败与恢复

失败时映射表不变。按失败的阶段处理：

| 阶段 | 返回码 | 处理 |
|---|---|---|
| 待做的整份绑定失败 | 内存不足 | 本批不交，经 `pfnSetErrorCb` 报告 `E_OUTOFMEMORY`，设备不移除 |
| 待做的整份绑定失败 | 其余 | 本批不交，置设备移除，按认领报告一次 `D3DDDIERR_DEVICEREMOVED` |
| 后端缺 `sparse_bind` 或后端队列 | `E_FAIL` | 置设备移除，报告一次 |
| 本批失败 | 内存不足 | 已排出部分的完成点先写回队列；把本批涉及的块按调用前的表绑回，同步点取写回之后的最后一个点；绑回无误时只报告 `E_OUTOFMEMORY`；绑回出错时置设备移除，报告一次 |
| 本批失败 | 其余 | 已排出部分的完成点写回队列；置设备移除，报告一次 |

已排出部分与绑回的完成点取较大的一个记进资源，销毁资源时等它。

内存不足时绑回的理由：本批可能已部分生效。按调用前的表绑回之后，页表与表一致。绑回用的内存都是调用前已映射的堆或零页，仍然有效。

两个块映射入口返回 `VOID`，与 `pfnExecuteCommandLists` 同属可能内存不足的一类，只报告 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED` 两种，口径见[设备移除](../../integration/device-removed/README.md)。

原因行写出资源、块数、第一块的块号与堆、队列、同步点、返回码与已排出部分的完成点（0 表示一块都没排出）。失败的阶段与结果的每种组合只写一次。

设备已移除后，两个块映射入口丢弃调用，不再改页表。

## CopyTileMappings

`d3d12_tile_map_copy` 把源资源一个区域的映射拷到目的资源的同一大小区域：

1. 校验：队列建出、设备未移除、源与目的都是保留资源、`Flags` 只含 `NO_HAZARD`、三个指针（目的起点、源起点、区域大小）都不为空。三个指针在 API 上都是必填的，没有缺省规则 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-copytilemappings.md:87]。
2. 源与目的各按自己的块号空间把同一个区域大小展开成块号（`d3d12_tile_expand_region`），两边块数相同。
3. 在 `reserved_lock` 内（共享锁）复制源区域的映射与整张目的表，锁外按块写进目的表的副本。
4. 拷来的映射里出现的每个堆都要允许目的资源的类别（源与目的的类别可以不同，例如源是缓冲、目的是纹理），每个堆核一次。
5. 交给 `d3d12_tile_map_apply`：差分、绑定、次序与失败处理同 `UpdateTileMappings`，打包段整体检查按目的表。源资源不改。

先读全部源、再写目的：源与目的是同一资源且区域重叠时，结果等同"源先存到临时位置再写到目的"，与 API 文档一致 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-copytilemappings.md:87]。

## 堆与映射的生命周期

### 反向计数

堆对象记两项，不记逐块的表：

- `mapped_tiles`：被多少块映射。
- 一张小表：每个映射到本堆的保留资源一项，记资源与它映到本堆的块数。

两项由块映射在映射表改写的同一段锁内加减。保留资源销毁时，在拆稀疏对象之后按映射表给每个堆减计数并摘下反向记录。

### 拆堆时仍有块映射到它

规范要求应用在拆堆之前不再访问映射到它的块（保留资源与放置资源同一规则）。

堆的内存在拆堆入口放掉，不留到以后：释放分配要用建堆时运行时交下的堆资源句柄（`hRTResource`），`pfnDestroyHeapAndResource` 返回之后这个句柄不再有效。

放掉内存之后，页表不会继续指向它。WDDM 销毁分配时自动收回它的 GPU 虚拟地址："All virtual addresses associated with an allocation are automatically freed when the allocation is destroyed" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/per-process-gpu-virtual-address-spaces.md:16]。本驱动保留资源的页表更新经 kmod 交给 VidMm，按分配句柄映射，页表由 VidMm 维护，这一条因此适用。

这一条不说明那些块此后指向哪里。块被系统收回后，层级 1 的访问会页错误，层级 2 的 NULL 块也读不到 0。本驱动的 NULL 块必须指向本资源的零页，因此拆堆时把这些块改成 NULL，并让页表指回零页。

代价：拆堆时多一次绑定。

`d3d12_heap_destroy` 在 `mapped_tiles` 不为 0 时调 `d3d12_tile_map_heap_destroy`：

1. 借一条 3D、计算或复制队列（`d3d12_queue_borrow_any`，持队列链表共享锁与该队列的提交锁）。借到时先执行待做的整份绑定。
2. 在 `reserved_lock` 内取下堆的反向记录，把每个资源映射表里指向本堆的块改成 NULL，计数随之清 0。
3. 按下表两种情况之一处理每个资源的页表。
4. 返回之后，`d3d12_heap_destroy` 仍放掉堆的内存与核心层分配，分配计数减一。

| 情况 | 条件 | 做法 | 驻留表 |
|---|---|---|---|
| 当场绑回 | 借到队列，且这个资源的绑回排出成功 | 在借来的队列上以它最后一个信号点为同步点，把这些块绑回各自的零页，完成点写回队列与资源；只排队，不等完成 | 由借来的队列在绑回之后写 |
| 挂回待做链表 | 没有这类队列，或这个资源绑回出错 | 资源重新挂上待做链表，由下一个队列入口按映射表整份重绑，这些块已是 NULL，指回零页。绑回出错而已排出一部分时，已排出部分的完成点同样写回队列与资源；整份重绑在同一队列上执行时以它之后的点为同步点，在别的队列上执行时两次绑定对这些块都写零页，结果与次序无关 | 不指定队列，由执行整份重绑的队列在重绑之后写 |

正在销毁的资源（已摘下待做链表、稀疏对象尚未拆）不挂回链表，计为跳过：它随后拆稀疏对象，段里的映射随之放掉。

挂回待做链表时，堆的内存在重绑之前已放掉。在这段时间里，这些块的地址处于系统收回后的状态；应用按规范在拆堆之后不再访问它们。

当场绑回只排队，不在 CPU 上等完成，随即放内存。依据与推断：

- 此前排队、仍指向本堆的页表更新执行之前，系统让本堆保持驻留："as long as there are queued page table updates referencing a particular tile pool, the video memory manager will keep that tile pool in the residency requirement for the application no matter what the user mode driver or application says" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tile-resources.md:49]。
- 分配销毁时指向它的地址随之释放（上文 per-process-gpu-virtual-address-spaces.md:16 的原文）。
- 绑回本身引用的是零页，不是本堆。由上面两点推出：排队之后随即放内存，页表最终指向零页，不会指向已释放的内存 [推断]。原文没有写分配销毁之后排队中的更新怎样处理。
- 等完成不可行：绑回排在借来的队列当前的点之后，这条队列上可能排着等"以后由 CPU 发信号的栅栏"的 GPU 等待，而内存必须在本入口放掉。

当场绑回之后，借来的队列在归还之前写驻留表。写表失败时表保持待写，由下一个队列入口再写；拆堆入口不经 `pfnSetErrorCb` 报告。

不需要排在设备上全部队列的当前提交点之后：应用在拆堆之前必须保证 GPU 不再使用它，页表只要在内存放掉之前不再指向它即可，借任意一条队列的当前点排序。视频上下文组的队列不借，理由同"队列次序"。

原因行按实际结果写，说明应用在映射仍存在时拆了堆：

- 每个改了块的资源都在借来的队列上绑回时，写一行"rebound"：堆、块数、资源数、队列、同步点与完成点。
- 否则写一行：借不到队列还是绑回出错，挂回待做链表的资源数、当场绑回的资源数、因正在销毁而跳过的资源数，并写明堆的内存当场放掉。

## 锁

锁次序：设备的队列链表锁（共享）→ 本队列的提交锁 → 设备的 `reserved_lock` → 堆的块映射锁 `tile_lock`。

- 块映射入口：映射表在 `reserved_lock` 内读（共享）与写（独占）；绑定在提交锁内、`reserved_lock` 外执行。绑定不读写映射表，放在 `reserved_lock` 外，别的队列的入口读表时不必等这一段。
- 拆堆：改表与绑回都在 `reserved_lock` 内。销毁保留资源在同一把锁内拆稀疏对象、摘反向记录。因此，这里取到的资源在绑回期间稀疏对象一直在。绑回只排队，锁内不等待。

同一资源在两条队列上同时改映射属于应用的竞争（规范要求应用自己同步），本模块只保证不越界读写。

## 已知限度

- 块映射入口与拆堆不在 CPU 上等页表更新。唯一可能阻塞的是系统的节流："When the number of queued update operations exceeds 128, the calling thread will be blocked until the previous operations are processed by the video memory manager" [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:82]。
- 视频上下文组的队列不能改映射。
- 应用违规、在块仍映射到某个堆时拆这个堆：绑回排在借来的队列 A 上。A 被应用的 GPU 等待挡住、而应用随后在队列 B 上把同一批块映到新堆时，A 上迟到的绑回可能把这批块改回零页，页表与映射表不再一致。合规的应用拆堆之前已解除指向它的映射，不会走到这一路。

## 术语

| 术语 | 说明 |
|---|---|
| 映射表 | 每份保留资源每块一项的（堆，堆内块号）或 NULL |
| 目标表 | 一次调用之后映射表应有的样子 |
| 反向计数 | 堆上记的"被多少块、被哪些资源映射" |
| 驻留表 | 每份保留资源每块一个字节（已映射为 1、NULL 为 0）的 GPU 可读缓冲，随映射变化由改页表的队列写入 |

其余术语见[保留资源的设计](../reserved/design.md)的"术语"。
