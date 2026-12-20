# 光圈段与 vop_mmu 映射的参考

## Escape 0xE03 `DISP_STATE`

公开级、只读，入参 0 字节、出参 200 字节。本模块的字段：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 24 | `ApertureBase` | 光圈 IOVA 基址 B；表未建或未就绪时为 0 |
| 32 | `ApertureSize` | 光圈长度（1 GiB）；表未建时为 0 |
| 40 | `MappedBytes` | 已映射字节数累计 =（MAP 页数 − UNMAP 页数）× 4096 |
| 48 | `MapCount` | `MAP_APERTURE_SEGMENT` 写表成功次数 |
| 56 | `UnmapCount` | `UNMAP_APERTURE_SEGMENT` 写表成功次数 |
| 64 | `FaultCount` | 累计页错误次数（两组分页的页错误计数之和） |
| 72 | `TestAllocAddr` | 最近一次 `F_SCANOUT_TEST` 分配的段内地址 |
| 80 | `TestAllocSeg` | 同一次的段号；0 = 没有测试分配 |
| 84 | `AddrForm` | 最近一次翻页的地址口径（`RKG_SEG_FORM_*`） |

- `MappedBytes` 只在光圈页写表成功时累加；重复通知不重复计。
- 0xE03 的显示侧字段（`ScanPa`、`VsyncCount`、`FlipCount` 等）见[扫描与翻页](../../../display/scanout/README.md)。

## 光圈段的映射与撤下

前缀 `pg map_aperture` 与 `pg unmap_aperture`：成功前 8 次 'I'，之后 'D'；拒绝每种原因第一次 'W' 写全对象、字段与取值，之后 'D' 只计数。

| 行 | 级别 | 含义 |
|---|---|---|
| `pg map_aperture #N: seg 1 off 0x… pages N mdl … mdloff N alloc … cc N -> iova 0x… ready N` | I / D | 一段上屏页写进 VOP 的页表；`iova` 是这一段第一页，`alloc` 为 `(null)` 表示主表面或 DMA 缓冲，`ready` 是写表时的就绪位（显示引擎复位期间为 0） |
| `pg unmap_aperture #N: seg 1 off 0x… pages N alloc … dummy 0x… -> iova 0x… ready N` | I / D | 一段撤下，表项改指 VidMm 给的哑页 |
| 上一行末尾的 `(both groups TLB cleared)` | I / D | 两组分页开着且就绪，当场清了两组整表 |
| 上一行末尾的 `(TLB clear deferred: done when paging opens)` | I / D | 两组分页未开或就绪为 0：表项已写，记"待清"，打开分页的步骤表里的清 TLB 会带过去 |
| `pg map_aperture #N rejected (原因): seg … off … pages … mdl … mdloff … mdln … alloc … cc … dummy … ready … table …; returned STATUS_SUCCESS (the paging DDI has no failure code for this), so VidMm counts the range as mapped while the vop_mmu entries are unchanged (n=…)` | E（每种原因第一次）/ D | 拒绝的原因：段号不是 1、页码越界、MDL 缺失或越界、哑页为 0 或非页对齐、`vop_mmu page table not built`。`mdln` 是 MDL 页数，`ready` 是就绪位，`table` 为 1 表示表已建。`unmap_aperture` 的同一行写 `counts the range as unmapped` |
| `vopmmu: aperture scanout ready: flips may scan the aperture (page table built)` | I | 接管或显示引擎复位之后置就绪 |
| `vopmmu: aperture scanout not ready: flips are refused; MAP/UNMAP still write the page table while it is built (page table built\|not built)` | I | 清就绪：翻页拒绝；表在时 MAP/UNMAP 仍然写表 |

- 拒绝也回 `STATUS_SUCCESS`：分页 DDI 只接受两个返回码，见[分页包](../../../external/dxgkrnl/paging-segments.md#分页包)。

## 撤下映射时的在扫核对与整卡复位的关窗

| 行 | 级别 | 含义 |
|---|---|---|
| `pg unmap_aperture #N overlaps active scanout on window W: win_en 1 (ctrl 0x…), yrgb\|cbcr mst 0x…, unmap iova 0x… pages P (end 0x…) alloc …` | W | 撤下区间与一个使能窗口的扫描起点相交，且该窗口归属的视频端口在出帧。只写日志，分页 DDI 仍然回 `STATUS_SUCCESS` |
| `disp.tdr: scanout stop (tdr reset): N window(s) closed, M write(s); open windows: <窗口> vp<V> 0x<地址> closed\|kept[ (vp not scanning)], …; aperture 0x… + 0x…; cfg_done sent on vp mask 0x…, waited on vp mask 0x…: P poll(s) T ms, cfg_done 0x…, latched\|NOT latched\|no wait needed` | I | 整卡复位返回之前的关窗，每次复位一行。列出每个开着的窗口：归属的视频端口、核中的扫描地址（不关的窗口写 `YRGB_MST`）、处置；关后使能位读回仍为 1 时写 `closed (win_en still 1)`。`latched` 表示出帧端口的 `CFG_DONE` 已自清 |
| `disp.tdr: scanout stop (tdr reset): cfg_done did not self clear on vp mask 0x… within T ms (P poll(s), cfg_done 0x…); the closed windows on those ports may still read the aperture after ResetFromTimeout returns` | W | 出帧端口在 100 ms 内没有锁存关窗。`ResetFromTimeout` 仍然返回成功 |
| `disp.tdr: scanout stop (tdr reset): nothing written: vop_mmu paging is not ready (windows read physical addresses)` | I | 显示 IOMMU 没有就绪：窗口按物理地址读，撤下光圈映射不影响扫描，一笔不写 |
| `disp.tdr: scanout stop (tdr reset): nothing written: the cluster power domains are off (every window was closed before power off)` | I | Cluster 电源域关着：窗口块不能读写，关域之前已核使能位为 0 |

## 工具

### `gpudiag disp`

读 0xE03，打印光圈基址与长度、已映射字节、MAP/UNMAP 次数、页错误次数与测试分配。

```
gpudiag disp
```

### 光圈探针

`kmtprobe scanseg` 是光圈探针：建 `F_SCANOUT_TEST`（驻留即映射）→ `MakeResident` → 核对 0xE03 的 MAP 次数加 1、测试分配段号 1、地址在光圈内 → `Lock2` 写读 → `Evict` 再 `MakeResident` → UNMAP、MAP 各加 1、读回一致。

## 计数器

| 计数器 | 何时增加 | 谁读 |
|---|---|---|
| `MapCount` / `MapPages` | `MAP` 写表成功 | `RkgVopMmuApStats`、0xE03 |
| `UnmapCount` / `UnmapPages` | `UNMAP` 写表成功 | `RkgVopMmuApStats`、0xE03 |
| `FaultCount` | 两组分页各记一次页错误 | 0xE03、`gpudiag disp` |
| `Zaps` | 写表之后清了两组整表 | `RkgVopMmuApStats` |
| `ZapPending` | 分页没开时写过表项（打开分页的步骤表会清 TLB） | `RkgVopMmuApStats` |

光圈映射的计数是 64 位，在 `vop_mmu` 互斥体之内累加；0xE03 按 64 位导出，读取是普通读。`TestAllocSeg`、`TestAllocAddr` 与显示侧字段才用原子读。

## 不拿锁的读者的进入与离开

翻页的地址核对与渲染页表项的换算不拿 `vop_mmu` 互斥体：它们读页表页之前调 `RkgVopMmuReadEnter` 把读者计数加一、读完调 `RkgVopMmuReadLeave` 减一（声明在 `driver/vopmmu.h`，实现在 `driver/vopmmu.c`）。两个函数在任何 `IRQL` 都可调：只有全屏障的原子加减与一次原子读，不取锁、不等待、不分配、不写日志。

| 函数 | 返回 | 含义 |
|---|---|---|
| `RkgVopMmuReadEnter` | 1 | 读者计数已加一，表已建好：可以读页表页 |
| | 0 | 没有表：计数已减回去，调用者不得读页表页（地址核对回 `RKG_VOPMMU_SCAN_NOTREADY`、页表项换算回 `RKG_VOPMMU_APTE_NOTREADY`） |
| `RkgVopMmuReadLeave` | — | 读者计数减一；每一条返回路径都要调一次 |

拆表先清"已建好"、再等计数归零才还页（上限 1000 ms，每 1 ms 看一次），所以进入成功的读者读表期间页表页不会被释放；"已建好"清掉之后新来的读者一律进不来。

## vop_mmu 的生命周期日志

前缀 `vopmmu:`。打开与关闭分页的每一笔写之前写一行 `D` 并落盘（`vopmmu: step <n> 0x… <= 0x…`，偏移含组基址，`0x000` 起是组 0、`0x100` 起是组 1）；下面三类各写一行。

| 行 | 级别 | 含义 |
|---|---|---|
| `vopmmu: takeover: grp0 dte … status … int_mask … int_status … auto_gating …, grp1 …, vop2 axi_lut_ctrl …` | I | 接管时两组寄存器与 VOP2 `SYS_CTRL_AXI_LUT_CTRL_IMD` 的只读读数（固件交来的值） |
| `vopmmu: takeover: paging on (force reset N, directory 0x…), both groups int_mask 3, aperture 0x…..0x…; firmware window 0x… + 0x… is identity mapped\|cannot be identity mapped, desktop window keeps scanning the firmware buffer\|was closed before paging was opened` | I | 接管成功：两组的强制复位结论、目录地址、光圈范围、固件窗口与桌面窗口的去向 |
| `vopmmu: takeover: no page table for the firmware window …`、`vopmmu: takeover: the firmware window … could not be closed (…)`、`vopmmu: takeover: paging on failed (…)` | E | 接管降级：分页关着，画面仍是固件画面；行里写出停在哪一步 |
| `vopmmu: step …`、`vopmmu: paging on (force reset N): grp0 dte … status …, grp1 …`、`vopmmu: paging off: …` | D / I | 打开与关闭分页的逐笔写（`D`）与两组的收尾读数（`I`） |
| `vopmmu: both groups int_mask = 0x… (grp0 …, grp1 …)` | I | 生命周期路径写两组 `INT_MASK`（接管置 3、交回置 0） |
| `vopmmu: handback: layer window N is enabled with scan address 0x… + 0x…, which is not inside the firmware identity window …: paging is NOT closed …` | W | 交回核对不通过：不关分页、表与缓冲都不放（`Dev->Leaked` 置起，就绪清 0），行里写出是哪个窗口、读回地址与恒等窗口范围 |
| `vopmmu: handback: paging off failed at grpN step S …` | E | 关闭分页失败：表与缓冲保留，需重启 |
| `vopmmu: handback drain: grpN drained\|still in the page fault state after R round(s) and W table write(s), last status 0x…, last iova 0x… (stuck on the same iova yes\|no)` | I / W | 停机交回的排空结果（`I` = 收工，页错误位为 0 且重放缓冲为空；`W` = 仍在页错误态，随后按强制复位清掉）。行里是轮数、写了几笔表项、最后的 `STATUS` 与出错 IOVA，以及是不是同一笔读再出错 |
| `vopmmu: handback drain: grpN page fault cleared but the replay buffer is still not empty after R round(s) and W table write(s), last status 0x…, last iova 0x… (stuck on the same iova yes\|no); paging is closed as if there were no page fault, no force reset` | W | 排空的第三种结局：页错误位已为 0、重放缓冲仍不为空（`RKG_VOPMMU_DRAIN_RUN.ReplayPending`）。这一组不带页错误，随后按分页已开、无页错误的常规路径关分页，**不**强制复位 |
| `vopmmu: grpN active fault (status 0x…) cleared by force reset during handback after stall timed out (drain: R round(s), W table write(s), last status 0x…, last iova 0x…)` | W | 排空没成的组在核对已通过的前提下由强制复位清零；行里的四项是排空的最后读数。强制复位只在排空之后做 |
| `vopmmu: grpN fault: … last iova 0x… (… access), …; the directory entry of that iova was pointed at the dummy page table N time(s); STATUS 0x… (page_fault_bus_id 0x…) (logged in full once per group, later ones are only counted)` | W | 每组第一行页错误：IOVA、是读还是写、落在哪个区间，运行期排空把该 IOVA 的目录项指到哑页表的次数（光圈、自管区与恒等窗口里的地址不写表，次数为 0），以及最近一次页错误时 `STATUS` 的原值与其中 bit10～bit6 的 `page_fault_bus_id`（发出那一笔的主设备号）。同一组之后的页错误只累计，不再写这一行；累计数（`RKG_VOPMMU_IRQ.Total`）由写回的追踪行按步读出 |
| `vopmmu: handback: paging off, both groups int_mask 0, … released; vop2 scans the firmware window by physical address again` | I | 交回完成：分页关、光标与蓝屏缓冲、页表页与驱动哑页都已释放 |
| `vopmmu: resume: grp0 status … dte … -> keep\|open\|switch the table, grp1 …, port 0 scan 0x… + 0x… -> already in the identity window\|add an identity window\|close the port 0 desktop window first (directory 0x…)` | I | 休眠恢复的分类结果与第一个口那个窗口的处置 |
| `vopmmu: resume: grpN failed at step S …`、`vopmmu: resume: the identity window step failed (see the line above), no group was opened …` | E | 恢复途中某一组（或补恒等窗口那一步）失败：它之前的组保持新状态，下一次适配器 D0 重做同一套判定 |
| `vopmmu: page table teardown: %ld lock-free reader(s) still inside after %u ms (field RkgVopMmuReaders); %u table page(s) are left allocated, not returned` | E | 拆表等不拿锁的读者到上限时仍有读者在表里：对象与两个 VidMm 哑页照旧清掉，表页、哑页与目录页不还（还在读的读者读到的仍是映射着的内存），这些页泄漏到重启。行里写出还有几个读者、留了几页 |
| `vopmmu: page table not rebuilt: an earlier window could not be closed or a group could not be stopped …` | E | 上一次把表故意留下了，接管拒绝重建（重建会释放还可能有组在读的页）；需重启 |

- `int_mask` 的两个取值：接管过程中间是 0（打开表写 0），认领标志置起之后写 3；交回时先写 0，再经中断同步清认领标志。
- 开发板实测（Windows，1080p）：接管与交回各一行 `takeover: grp0 dte 0x00000000 status 0x00000018 int_mask 0x00000000 int_status 0x00000000 auto_gating 0x00000003, grp1 …, vop2 axi_lut_ctrl 0xe0000010`（`int_mask` 0 是接管之前的读数）。

## 交回记录的存储布局

停机交回收尾把记录写进设备硬件键下的易失子键（`RkgVopMmuHandback` 的 `Last`），固件启动失败那一行读回它。版本 2 共 64 字节（版本 1 是前 40 字节，升级之前写的版本 1 照样读回、断电读数当作没有），按代码次序逐字节小端（`RkgVopMmuCalcHandbackPack`，与结构体的对齐和填充无关）：

| 偏移 | 字段 | 说明 |
|---|---|---|
| +0 | 标识 | `0x5642484B`（'V' 'B' 'H' 'K'） |
| +4 | 版本 | 2（读回时 1 也认） |
| +8 | 长度 | 64（版本 1 为 40），记录自己的字节数 |
| +12 | `Have` | 1 = 有一条记录 |
| +16 | 强制复位掩码 | bit0 组 0、bit1 组 1 |
| +20 | 组 0 的 `STATUS` | 交回时（强制复位的组取复位前） |
| +24 | 组 1 的 `STATUS` | 同上 |
| +28 | 出错组号 | 后面那个 IOVA 属于哪一组 |
| +32 | 出错 IOVA 的低 32 位 | 交回前最后一次页错误的 IOVA，没有页错误为 0 |
| +36 | 出错 IOVA 的高 32 位 | 同上 |
| +40 | 断电记录 `Have` | 1 = 交回之前驱动断了 GPU 电源域、交回时未再上电（版本 2 起） |
| +44 | 断电记录 `Mapped` | 1 = 断电那一刻读了两组（窗口已映射且接管探测读过）；0 = 没有读 |
| +48 | 断电那一刻组 0 的 `STATUS` | `GpuPowerSeqOff` 断电写之前读 |
| +52 | 断电那一刻组 1 的 `STATUS` | 同上 |
| +56 | 断电那一刻组 0 的出错 IOVA | 组 0 的页错误位为 1 时读 `PAGE_FAULT_ADDR`，否则 0 |
| +60 | 断电那一刻组 1 的出错 IOVA | 同上 |

解不开时按原因分开报（`RkgVopMmuCalcHandbackWhy`）：记录为空、字节数不够一条（不到 40 字节，或版本 2 的头而不到 64 字节）、标识不是本驱动的、版本不认识（不是 1 或 2）、长度项与版本不符（版本 1 不是 40、版本 2 不是 64）；类型不是 `REG_BINARY`、`ZwQueryValueKey` 失败与子键打不开（状态码不是"找不到"）另算，子键不存在按"本次开机还没有交还过"处理、不写日志。每种原因只写第一次，行里带子键与值名、标识、版本、长度、类型、字节数与状态码的实际取值（打不开子键那一行没有值，只有状态码）。
