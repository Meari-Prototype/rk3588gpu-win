# GPU 页表格式

本文件记 Mali-G610 的 GPU 页表格式、地址转换属性，以及 MCU 地址空间的范围。用户页表与 AS0 页表用同一套格式。

- 文档号：`EXT-MALI-PAGE`。

## 地址空间能力

这些值收在 `driver/mcupt.h`，AS0 页表构建代码在 `driver/mcupt.c`，用户地址空间的描述符由 `driver/paging.c` 按 VidMm 的页表更新写入。

| 项 | 值 |
|---|---|
| 格式 | ARM VMSAv8-64 stage 1 |
| 级数 | 4 |
| 每级索引位数 | 9 |
| 页大小 | 4 KiB |
| VA 位数 | 48 |
| PA 位数 | 40 |
| 每张表项数 | 512 |
| 每项字节数 | 8 |
| 大页与 64 KiB 页 | 不支持 |

## 描述符格式

- 描述符是 8 字节、8 字节对齐的 64 位值。
- 表描述符与页描述符的低两位都是 `0b11`，含义由所在层级决定。
- 输出地址位是 `[47:12]`；本平台要求 PA 小于 2^40。
- 索引取 VA 的位：L0 = `[47:39]`、L1 = `[38:30]`、L2 = `[29:21]`、L3 = `[20:12]`。
- 基属性恒置 `AF`、`nG`、`AP[1]` 和描述符类型位。
- 只读映射置 `AP[2]`；不可执行映射置 `UXN|PXN`。
- 缓存映射用 `AttrIdx1`（WB）和内部共享 `SH=IS`；非缓存映射用 `AttrIdx0`（NC）和外部共享 `SH=OS`。
- `driver/mcupt.h` 列出四个 PTE 模板：只读不可执行、只读可执行、可写不可执行、可写非缓存。

## AS_MEMATTR

- 值 `0x4C4C4C4C8C4C8F4C`，非 coherent 平台用。
- 按 MAIR 每 8 位一段计算：idx0 = `0x44`（Normal NC）→ `0x4C`，idx1 = `0xFF`（WB 读写分配）→ `0x8F`，idx2 = `0x04` → `0x4C`，idx3 = `0xF4` → `0x8C`，idx4～7 = 0 → `0x4C`。
- 非 coherent 时 WB 属性只能用 Mali 内部共享域，不能用 inner/outer shareable `[参考: linux/panthor/panthor_mmu.c:2176-2216]`。

## AS_TRANSCFG

- 值 `0x00000000420001C6`。
- 组成：页表遍历属性 WB（`2 << 24`）、读分配（bit30）、地址模式 AARCH64 4K（6）、`INA_BITS(55 − 48 = 7)`。
- coherent 平台才加 `PTW_SH_OS`；本板不是 coherent，不加。
- `OUTA_BITS`、`SL_CONCAT`、`DISABLE_HIER_AP`、`DISABLE_AF_FAULT`、`WXN`、`XREADABLE` 都不设 `[参考: linux/panthor/panthor_mmu.c:793-799]`。
- 停用时写 `AS_TRANSCFG` = `0x1`（UNMAPPED），这个 AS 不再解码任何地址。
- `AS_TRANSTAB` 只放根表物理地址，4 KiB 对齐，低位没有别的编码。

## AS 与 TLB

- GPU 有 8 个地址空间槽，AS0 固定分配给 MCU，其余分配给用户页表。
- 根表 PA 写入 `AS_TRANSTAB`，再发 `AS_COMMAND UPDATE`。
- 改活动 AS 的 PTE 后，用 `AS_LOCKADDR` 锁住范围，发 LOCK、刷新、UNLOCK。
- `AS_LOCKADDR` 的区间编码扩成自然对齐的 2 的幂块，最小 32 KiB。
- TLB 属于 AS；AS 不在槽上时不需要刷新。

## 缓存一致性

- 本板不 coherent：`GPU_COHERENCY_PROTOCOL` 写成 31（NONE）。
- 非 coherent 平台的页表遍历结果可能进 GPU L2，但不与 CPU 侦听 `[参考: linux/panthor/panthor_mmu.c:793-799]`。
- 因此页表要么由 CPU 清缓存后供 GPU 读取，要么 CPU 侧不缓存；写完页表与段数据、写 `AS_COMMAND` 之前要做一次 `dsb`。

## 非缓存内存的访问约束

- 这类内存只支持对齐的 4/8 字节 `volatile` 访问。
- 这类内存上不使用原子指令。

## MCU 地址空间

- MCU 只能寻址 4 GiB，VA 范围 `[0, 4 GiB)`；固件段落在固件自己指定的固定 VA `[参考: linux/panthor/panthor_fw.c:1519-1522]`。
- `[0x04000000, 0x04010000)` 是共享段，含全局接口；其后为内核自动分配区 `[参考: linux/panthor/panthor_fw.c:203-204]`、开发板实测。

## 术语

| 术语 | 定义 |
|---|---|
| AS | 地址空间槽。AS0 分配 MCU，AS1～AS7 分配用户进程 |
| MAIR | 内存属性间接寄存器，每 8 位描述一种内存类型 |
| PTE | 页表项 |
| WB / NC | write-back / non-cacheable |
