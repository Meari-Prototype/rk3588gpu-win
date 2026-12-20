# 内核缓冲与 tiler 堆的排障

现象一列是日志原文或日志格式。抓 `kmtprobe` 的输出用 `-Log <路径>`；驱动日志从内核日志文件读。

## 排查顺序

1. 查设备信息的 `engine_state` 和 `hw_state`，确认引擎在 READY。
2. 查 `0xE01` 的 `kobj_map`、`kobj_unmap`、`kobj_fail`，看内核对象映射是否平衡。
3. 查驱动日志里的 `heap:`、`vm:`、`gem:` 行，按下面的表定位。
4. 查进程是否建过堆：没有 `heap: ... pool created` 就没有池。
5. 设备刚复位过时先看 `last_reset_reason`，再判断后面的 ENODEV。

## 常见现象

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `H05 FAIL step=kobj_balance d_kobj_map=5 d_kobj_unmap=4 note=want both non-zero and equal` | 销毁全部堆后，池的 context BO 仍占一个映射，映射数差 1 | 同一轮 H04 的 `d_after_destroy`；设备信息的 `kernel_bo_bytes` 是否只多 8192 | 属预期。池随 VM 或进程销毁；判据允许差 1 或差 8192 B |
| `gem: BO quota exceeded (%llu + %llu > %llu bytes)` | 全部 BO 的字节数超过 `BoQuotaMB`，含内核 BO | 设备信息的 `bo_bytes`、`kernel_bo_bytes`；注册表 `BoQuotaMB`；是否有未销毁的堆或上下文 | 改大 `BoQuotaMB` 后重启；有泄漏时查堆销毁路径。建堆此时返回 ENOSPC，增长返回 ENOMEM |
| `vm: %u map kernel object (%llx bytes) into the kernel reservation of process %p failed: 0x%08x (vm %s, leaves %u, va rc %d)` | 进程没有预留区或叶表；进程已销毁；预留区里 VA 不够；映射时清缓存失败 | 日志里的叶表数是否为 128；`pg create_process` 日志的预留状态；`0xE01` 的 `resv_fail`、`leaf_fail`；`kmtprobe walk` | 预留或叶表失败时进程照建，但不能建内核对象。释放内存后重启进程；持续失败查创建进程的日志 |
| `gem: table page cache: MmAllocatePagesForMdlEx(64 KiB, WC) failed` | 系统内存不足，表页缓存无法取得 64 KiB | 同轮是否有 `pg create_process ...: KMD leaf table allocation failed`；系统可用内存 | 释放内存后重启进程。创建进程的叶表失败时该进程没有内核对象 |
| `sched: failed to extend the tiler heap (group %u CS %u heap %016llx, 0x%08x)` | 增长返回了 ENOMEM 以外的错误：池不存在、context 地址不属于本池或堆 id 越界 | 堆地址是否来自本进程的池；`heap: vm ... pool created` 是否存在；同一进程是否建过堆 | 该队列被判死，组被终止。程序要重建设备；先确认创建过堆且 `vm_id` 传 0 |
| `heap: vm %u heap %u not grown (%s): ... replying with no chunk ...` | 块数到上限，或正在执行的 render pass 超过目标，增长回复 0 | 看原因一项是 `chunk limit reached` 还是 `render passes in flight above target`；看其后是否紧跟页错误或设备移除；看销毁时的被拒总次数 | 回复 0 是规定做法：固件会等片元作业，或调用户态的 tiler OOM 异常处理程序（增量渲染）。紧跟页错误说明用户态的增量渲染路径出错，按页错误查。同一个堆反复被拒、最后因超时设备移除时，看各条 `heap: ... refusal #<n>` 行相隔的毫秒数与 heap context 的取值，并按[图形命令的排障](../../../vulkan/commands/graphics/troubleshooting.md)第 1 节取用户态的增量渲染记录 |
| 同一组反复 `heap: … refusal #<n>` 之后紧跟 `preempt fence …`、`group G suspended` 与 `resumed`，此后这个组再没有 `TILER_OOM` 行、作业不完成，`sched: stall kick` 之后 `tdr: ResetEngine` | 组在回 0 块之后很短的时间内被 CSG SUSPEND（开发板实测 116 µs 与 379 µs），恢复后固件不再推进 | 用挂起确认行的时刻减确认时长得到 SUSPEND 的发出时刻，与它之前最后一条 `TILER_OOM … -> reply chunk 0` 比；看有没有 `SUSPEND (origin …) held` 与 `held SUSPEND … sent after` 行 | 没有暂缓行时，挂起发出时这条队列不满足暂缓条件，按[槽位调度的设计](../../scheduling/slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓"核对三项输入（门铃、再报 TILER_OOM、环的取出点）；有暂缓行仍出现时运行[视口号与渲染目标层号的测试](../../../d3d11/optional/vp-rt-index/testing.md)的 `ir-susp` 切片复现，读数与那一节的四种做法对照。设计见[槽位调度的设计](../../scheduling/slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓" |
| `MESA: error: Escape(TILER_HEAP_DESTROY) failed: device removed (TDR)` | 设备已因 TDR 或停止而不在 READY，Escape 拒绝销毁 | 设备信息的 `engine_state`；`last_reset_reason`；系统事件日志的 TDR 记录 | 预期行为。堆和池随 VM 或进程销毁，不泄漏；程序重建设备后重新建堆 |
| 建堆返回 EINVAL，日志里 `vm_id` 非 0 | 调用方仍按旧接口填 `vm_id` | Escape 入参的 `vm_id` | 填 0。堆已按 `hDevice` 定位到进程，`vm_id` 不再使用 |
| 建堆返回 EBUSY | 同一个 VM 已经有 128 个堆 | `heap: ... heap ... created` 的条数；进程是否只销毁了部分堆 | 销毁不用的堆，或让程序减少同时存在的堆 |
| `gem: table page free mismatch cpu=%p pa=%016llx` | 释放的 CPU 地址与物理地址不配对，或同一页释放了两次 | 前后是否有 `kobj_unmap` 异常；表页缓存是否在设备删除时被保留 | 驱动内部记账错误，保留日志并检查表页的分配与释放调用点 `[推断]` |
| `gem: table page cpu=%p pa=%016llx is not from the cache` | 释放的页不属于本设备的缓存 | 同上 | 驱动内部记账错误，保留日志并检查释放调用点 `[推断]` |
| `vm: unmap kernel va=%016llx size=%llx: no such kernel mapping (vm %u)` | 销毁时找不到对应的内核映射，重复销毁或映射记录丢失 | `0xE01` 的 `kobj_map` 与 `kobj_unmap` 是否相等 | 驱动内部记账错误，保留日志并检查创建与销毁是否成对 `[推断]` |
