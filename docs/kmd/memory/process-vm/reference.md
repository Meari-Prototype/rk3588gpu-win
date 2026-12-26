# 进程地址空间的接口与日志

## 导出的函数

这些函数供其它内核模块调用。DDI 入口见 [GPU 页表与分页操作的 DDI 一节](../page-tables/reference.md#ddi)。

| 函数 | 作用 | 调用者 | 说明 |
|---|---|---|---|
| `RkgVmGet` / `RkgVmPut` | 加/放 VM 引用 | 组、内核 BO、Escape | 放最后一个引用会释放 VM |
| `RkgVmCreateForProcess` | 建本进程的 VM | `paging.c` 的 `CreateProcess` | 引用计数 1 归进程 |
| `RkgVmProcessDestroy` | 进程销毁时的 VM 收尾 | `ddi_misc.c` 的 `RkgDxgkDestroyProcess`（前半在 `paging.c` 的 `RkgPgDestroyBegin`） | 置已销毁位、放 AS、销毁堆池、放进程引用 |
| `RkgVmSetRoot` | 记根表物理地址与项数 | `paging.c` 的 DDI 与 Level 3 观察 | "来自 DDI"决定谁优先 |
| `RkgVmActive` | 绑槽时激活 AS | `group.c` 的绑槽路径 | 无空槽返回 `STATUS_DEVICE_BUSY`；根表未到返回 `STATUS_DEVICE_NOT_READY` |
| `RkgVmIdle` | 下槽时把 VM 放进 LRU | `group.c` 的解绑路径 | 不关 AS |
| `RkgVmAsAvailable` | 判断该 VM 现在能否取得 AS | `group.c` 腾槽前 | 只读簿记，不读写寄存器 |
| `RkgVmFlushRange` | 分页写 PTE 后刷新 AS | `paging.c` | 不占 AS 时 `Flushed = FALSE` |
| `RkgVmMapKernel` | 把内核 BO 映进预留区或 MCU 窗口 | `gem.c` 的内核 BO 创建 | 成功取一个 BO 引用 |
| `RkgVmUnmapKernel` | 解除内核映射 | `gem.c` 的内核 BO 销毁 | 清 PTE 后才放 BO 引用 |
| `RkgVmFaultHwOk`、`RkgVmFaultScanVms`、`RkgVmPfScanClaim`、`RkgVmFaultsTake`、`RkgVmFaultDiag` | 页错误的分段入口：门的判定、现场扫描取 VM 与登记、读现场并关 AS、归属行与扫描行 | `group.c` 的 `RkgSchedHandleMmuFaults`（调度线程） | 原型与锁的前提在 `driver/vmfault.h`；`RkgVmFaultsTake` 把用户 AS 的现场写进输出数组，AS0 只排复位 |
| `RkgVmReleaseAllAs` | 收回全部用户 AS | 引擎停止、TDR 复位 | `TouchHw` 决定是否关 AS 寄存器 |
| `RkgVmSuspendAllAs` | 引擎挂起时解绑全部用户 AS | 休眠进入 | 返回解绑的槽数 |
| `RkgVmResumeAllAs` | 恢复时清残余 AS 槽 | 休眠恢复 | 不重新启用任何 VM |
| `RkgVmEscGetState` | VM_GET_STATE 的实现 | `escape.c` | 不读 VM 状态位，直接返回 USABLE |

## Escape 0xC04：VM_GET_STATE

- 入口：渲染段 Escape `0xC04`，入参与出参都是 8 字节。
- 定位方式：`hDevice → 设备对象 → 进程 → VM`，调用期间持 VM 引用。
- 请求和应答共用一个结构。

| 字段 | 偏移 | 方向 | 含义 |
|---|---|---|---|
| `vm_id` | 0 | 入 | 保留字段，必须为 0；非 0 返回 `STATUS_INVALID_PARAMETER` |
| `state` | 4 | 出 | 0 = USABLE；1 = UNUSABLE 是接口定义，当前不会返回 |

- 设备句柄、进程或 VM 取不到时返回 `STATUS_INVALID_PARAMETER`。
- VM 没有变成不可用的条件，因此恒返回 USABLE：页表归 VidMm；用户 AS 页错误只关该 AS 并杀该 VM 的组，VM 下次激活时重新启用 AS。

## 计数器

### 设备信息（Escape 0xC80）

| 字段 | 含义 |
|---|---|
| `user_as_total` | `as_present` 里除 AS0 以外的位数，本板 7 |
| `user_as_used` | 当前分出去的用户 AS 数 |
| `vms` | 当前存活的 VM 数 |

### 诊断计数（Escape 0xE01）

| 字段 | 含义 |
|---|---|
| `paging_ext.kobj_map` | 内核对象成功映进预留区的次数 |
| `paging_ext.kobj_unmap` | 解除内核映射的次数 |
| `paging_ext.kobj_fail` | 内核对象映射失败的次数 |
| `paging_ext.as_flush` / `as_flush_fail` | 分页写 PTE 后 AS 刷新成功/失败的次数，由分页模块计 |
| `paging_ext.root_as_update` | 记根表时 VM 已占 AS 并发过 `UPDATE` 的次数 |

- `kobj_map` 与 `kobj_unmap` 的差值是仍活着的内核映射数。堆池的上下文页留到 VM 拆除，因此进程存活期间差值可以不为 0。

## 日志行

日志前缀是 `vm: `。

| 级别 | 文本 | 含义 |
|---|---|---|
| `E` | `vm: AS%u AS_ACTIVE bit stuck %s %s (AS_STATUS %08x after %u us; engine %ld, faulted %ld reason %u): the MMU is marked unresponsive and one reset is requested; later AS commands are skipped until the reset rebuilds the address spaces` | AS 命令 100 ms 内没完成；`before`/`after` 是超时发生在写命令之前还是之后，其后记 `UPDATE`/`LOCK`/`UNLOCK`。MMU 已标记为无响应，已请求一次复位 |
| `W` | `vm: AS%u %s skipped: the MMU has been unresponsive since AS%u got stuck %s %s (AS_STATUS %08x); nothing is written until the reset rebuilds the address spaces; later skipped AS commands are only counted` | MMU 无响应期间第一条被跳过的 AS 命令；之后只计数 |
| `W` | `vm: AS%u %s: AS_ACTIVE took %u us to clear (longest so far; limit %u us; slow-wait line %u of %u)` | 成功的等待不短于 10 ms、是新的最大值且诊断行未满 8 行 |
| `D` | `vm: AS%ld recycled from vm %u (seq %llu) for vm %u (seq %llu)` | 没有空 AS，回收了 LRU 上的一个 VM |
| `I` / `E` | `vm: %u root %llx (%u entries, from %s) -> AS%ld TRANSTAB + UPDATE: 0x%08x` | 根表已记录，且该 VM 占着 AS，已发 `UPDATE` |
| `I` | `vm: %u root %llx (%u entries) recorded from %s (no AS bound)` | 只记根表，没有 AS 可更新 |
| `I` | `vm: %u root %llx (%u entries) recorded from %s (AS%ld bound, the AS enable is left to the reset / engine stop)` | 占着 AS，但不能写硬件，只记根表 |
| `W` | `vm: %s (vm %u, AS%ld, va %llx size %llx) without hardware access: %s (Tdr.Active %u stage %u failed %u, HwGate %s, engine %u, hw on %u broken %u, AS enabled %u); %s; later occurrences of this reason are only counted` | 统一入口判定不是"可写硬件"：第一个 `%s` 是调用点（`drop AS`、`process destroy with groups on CSG slots`、`set root`、`flush range`、`map into the MCU window`、`map into the kernel reservation`、`unmap from the MCU window`、`unmap from the kernel reservation`），判定是 `gpu halted` 或 `gpu may still run`，最后的 `%s` 是做了什么。同一调用点、同一判定只写第一次 |
| `I` / `D` | `vm: kernel mapping va=%016llx size=%llx: TLB not invalidated, pages deferred until the reset / engine stop releases all address spaces (%lu deferred now)` | 解除映射时 TLB 没失效，映射挂延迟链；前 8 次 'I'，之后 'D' |
| `I` | `vm: %lu deferred kernel mapping(s) returned to the system after all address spaces were released (%s)` | 复位第 ⑤ 步或引擎停止收回全部 AS 之后放了延迟链；`%s` 是 `reset` 或 `engine stop` |
| `W` | `vm: %lu deferred kernel mapping(s) kept: the GPU is not known to be stopped (HwState %s, Tdr.Active %ld failed %u); they are returned at the next release of all address spaces%s` | 收回 AS 时硬件没有确认停下（TDR 第 ④ 步失败或硬件判死），延迟链留到下一次；硬件判死时 `%s` 是 `, never while the hardware is BROKEN` |
| `I` | `vm: %lu deferred MCU window mapping(s) kept at engine stop: AS0 is still enabled and the MCU may still translate through them; they are returned after a reset or when the engine object is freed` | 引擎停止时 MCU 窗口来源的项留在链上 |
| `I` | `vm: %lu deferred kernel mapping(s) returned to the system at engine cleanup` | 引擎对象释放前放了链上剩下的项 |
| `W` | `vm: %lu deferred kernel mapping(s) not returned at engine cleanup (HwState %s, HwOn %u, AS0 enabled %u): the GPU may still access them` | 引擎对象释放时硬件判死或 AS0 仍启用，链上的项不放 |
| `W` / `D` | `vm: activate vm %u refused: process %p already destroyed (AS%ld, active %ld) -> STATUS_INVALID_DEVICE_STATE (refusal %ld)` | 进程已销毁，拒绝绑定；第一次 'W'，之后 'D' |
| `W` / `D` | `vm: activate vm %u refused: engine %ld, hw on %u, HwState %s -> STATUS_INVALID_DEVICE_STATE (refusal %ld)` | 引擎不在 READY / RESETTING 或硬件不可用；第一次 'W'，之后 'D' |
| `D` | `vm: activate vm %u refused: engine suspended (no AS slot until resume)` | 引擎已挂起，恢复前不绑定 |
| `I` | `vm: MMU unresponsive mark cleared (%s): %lu AS command(s) were skipped while it was set` | 收回全部 AS 时清掉 MMU 无响应标记 |
| `W` | `vm: map %llx bytes into the MCU window [%llx, %llx) refused: %s (va rc %d, %llu mapping(s) in the window) -> STATUS_INSUFFICIENT_RESOURCES; later occurrences of this reason are only counted` | MCU 窗口 VA 不足或分配器没建 |
| `W` | `vm: map va=%08llx size=%llx into the MCU window refused: the AS0 page table is not built (HwState %s) -> STATUS_INVALID_DEVICE_STATE; later occurrences of this reason are only counted` | AS0 页表没建（固件没装载） |
| `W` / `D` | `vm: VM_GET_STATE on vm %u refused: vm_id %u must be 0 (one VM per process) -> STATUS_INVALID_PARAMETER (refusal %ld)` | VM_GET_STATE 的保留字段不为 0 |
| `W` | `vm: %u lvl-3 UPDATE root %llx differs from the SetRootPageTable root %llx (DDI value kept)` | 两种根表来源不一致，保留 DDI 值 |
| `E` | `vm: %u: process destroyed while groups are still on CSG slots (AS%ld, active %ld); %s (0x%08x), kept until the last reference` | 进程先销毁、组还在槽上；`%s` 是 `AS set UNMAPPED`、`GPU halted, AS registers already cleared`、`AS left to the reset / engine stop` 或 `AS already off` |
| `W` | `vm: %u: process %p destroyed with %llu kernel mappings still alive (their contexts not destroyed yet); KMD leaf tables are kept until they are unmapped` | 还有内核映射没拆，叶表推迟释放 |
| `E` | `vm: %u released with %llu kernel mappings left in the kernel reservation (kernel BO leak)` | VM 释放时仍有内核映射，簿记泄漏 |
| `D` | `vm: %u kernel object %llx bytes -> kernel va %llx flags %x%s` | 内核对象映射成功；末尾带 ` (AS flushed)` 表示发过 AS 命令 |
| `E` | `vm: %u map kernel object (%llx bytes) into the kernel reservation of process %p failed: 0x%08x (vm %s, leaves %u, va rc %d)` | 映射失败；叶表数为 0 表示没有叶表 |
| `E` | `vm: unmap kernel va=%016llx size=%llx: no such kernel mapping (vm %u)` | 解除映射时找不到记录 |
| `W` | `vm: unmap kernel va=%016llx: size %llx, mapped %llx` | 解除长度与记录不一致 |
| `E` | `vm: unhandled page fault in AS%u (vm %u) at va %016llx: status %08x (exception 0x%02x, access %u, %s, source 0x%04x)` | 用户 AS 或 AS0 的页错误现场 |
| `E` | `vm: MCU window map va=%08llx page %llu failed rc=%d` | AS0 页表写失败 |
| `E` | `vm: flush caches (GPU_CMD %08x) TIMEOUT after %u ms, rawstat %08x status %08x` | 引擎运行时的清缓存超时（`UNLOCK` 之前、组挂起之后），已请求复位 |
| `I` / `D` | `vm: AS%u -> UNMAPPED done (%s)` | 停用用户 AS 的第 2 步完成：已置 `UNMAPPED` 并 `UPDATE`。`%s` 是调用原因：`page fault`、`engine stop`、`engine suspend`、`process destroyed with groups on slots` 写 'I'；`slot recycle`、`address space released` 写 'D' |
| `E` | `vm: AS%u -> UNMAPPED FAILED (%s, status 0x%08x): cache flush skipped` | 第 2 步失败：AS 命令超时（前面有 `AS_ACTIVE bit stuck` 行）或 MMU 已标记无响应而跳过（`status` 为 `0xc0000185`），没有清缓存，AS 状态未知；已请求复位 |
| `I` / `D` | `vm: AS%u disable: flush caches (GPU_CMD %08x) done (%s)` | 停用的第 3 步完成：清缓存成功，同一 AS 的 `UNMAPPED done` 一行在它之前；级别与 `%s` 同上 |
| `E` | `vm: AS%u disable (%s): flush caches (GPU_CMD %08x) TIMEOUT after %u ms, rawstat %08x status %08x` | 停用的第 3 步超时：硬件 AS 已是 `UNMAPPED`，缓存没有确认写回；已请求复位 |
| `W` | `vm: AS%u disable on suspend failed 0x%08x; slot released anyway (vm %u kept)` | 挂起时 AS 关不掉，槽照样解绑 |
| `I` | `vm: AS%u -> UNMAPPED (engine suspend), vm %u (seq %llu) kept with its page tables` | 挂起时解的 AS 槽，AS 已确认停用（本次停用成功，或此前已因页错误、进程销毁关掉） |
| `W` | `vm: AS%u slot released without a completed AS disable (engine suspend: %s), vm %u (seq %llu) kept with its page tables` | 挂起时解的 AS 槽没有走完停用：`%s` 为 `the AS disable failed at UNMAPPED or at the cache flush`（紧随上一行 `disable on suspend failed`）或 `GPU registers not usable`（没有发停用）。停用失败时这一行不对 `UNMAPPED` 下结论：`RkgAsDisable` 的返回值分不出是哪一步失败；前面有 `UNMAPPED FAILED` 行的是第 2 步失败、AS 状态未知，前面有 `UNMAPPED done` 与清缓存 `TIMEOUT` 行的是第 3 步失败、硬件 AS 已是 `UNMAPPED` |
| `W` | `vm: resume cleared %u AS slot(s) still bound after suspend` | 恢复时发现残余槽 |

- 其它模块打的相邻日志：`pg set_root:`、`pg root:`（分页）、`sched: wddm group ... bound: ... AS...`（调度）、`pagefault: DMA_PAGE_FAULTED ...`（提交路径）。

## 注册表开关

本模块没有注册表开关。AS 命令码、2 MiB 对齐和 MCU 窗口都是编译期常量。

## `vamap` 接口

`vamap.h` 是纯逻辑头文件，不依赖 WDF，不访问硬件。

| 组 | 函数 | 说明 |
|---|---|---|
| 区间树 | `VaTreeInit`、`VaTreeInsert`、`VaTreeRemove`、`VaTreeFirst`、`VaTreeNext`、`VaTreeLookup` | 互不重叠的 `[Start, Start+Size)`，按起始地址排序的 AVL 树。节点由调用者提供 |
| 区间分配器 | `VaAllocInit`、`VaAllocTake`、`VaAllocRelease` | 最低地址首次适配，对齐必须是 2 的幂 |

错误码：`VA_OK`(0)、`VA_E_INVAL`(1)、`VA_E_BUSY`(2)、`VA_E_NOSPACE`(4)、`VA_E_NOMEM`(6)。

