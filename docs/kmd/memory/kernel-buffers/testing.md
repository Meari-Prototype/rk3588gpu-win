# 内核缓冲与 tiler 堆的测试

本模块的纯逻辑有主机单元测试；内核 BO、表页缓存和 tiler 堆在开发板上用 `kmtprobe` 验证。

## 单元测试

命令：

```
pwsh -NoProfile -File test\run-core.ps1
```

结果应为 `SELFTEST-CORE: PASS`，全部用例 0 失败。

H6 组测 `jobseq.c` 的堆逻辑：

| 函数 | 覆盖什么 |
|---|---|
| `JsHeapChunkEncode` | 地址低位清零、大小写进低 12 位 |
| `JsHeapCtxStride` | L2 行大小 16/32/64/128 B 时的 context 步长 |
| `JsHeapCheckCreate` | 初始块数、上限、chunk 大小和对齐 |
| `JsHeapIdFromCtx` | context 地址反算 id、越界和池前地址 |
| `JsHeapOomEval` | 正在执行数与待处理数的算法（开发板实测 `vt_start 4 vt_end 3 frag_end 3` → 1、0）；游标不合理（`vt_end = vt_start`、`frag_end > vt_end`、`vt_end` 回绕）时照 kbase 取 1、1 并返回 INVAL |
| `JsHeapGrowAllowed` | 正在执行目标与块数上限 |
| `JsHeapGrowRefusal` / `JsHeapRefusalFirst` | 被拒的两种原因与两者同时成立；同一原因只报第一次，另加一种原因时再报 |

`gem.c`、`vm.c` 的内核代码没有主机单元测试，只能上板验证。增长被拒的日志按开发板实测的两个取值回放：`64/64` 块与 `in flight 1`、`target 65535`。

`heap.c` 的增长被拒一支与调度线程的回复（`group.c` 的 `RkgSchedTilerOom`）在内核状态机测试里整份链接运行：

```
pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched
```

结果 `SELFTEST-KSHIM: PASS`。用例 `oom-hold-*` 按开发板实测摆一个到了上限的堆（2048 KiB、`2 of 2`；256 KiB、`2 of 2` 与 `8 of 8`；堆上下文 `0x211000`），固件报 `vt_start 28 vt_end 27 frag_end 27`，核对被拒的 `I` 行原文、回 0 块（`-> reply chunk 0 (0xc000009a)`）、队列记下回复，以及挂起在途时不回复。逐条见[槽位调度的测试](../../scheduling/slot-scheduling/testing.md)。

用例 `oom-bad-stats` 把游标改成 `vt_start 27 vt_end 27 frag_end 27`：核对队列不被判出错、写出 `heap statistics out of order` 一行并按 1/1 申请，到上限的堆回 0 块。用例 `oom-not-pending` 核对事件已应答（`req 04000501 ack 04000001`）与 VM 有过页错误时都不处理：不写 `heap_start`、不敲门铃、不计被拒。

`heap.c` 的建堆、增长与退回在 `test_kmd_mem` 里整份链接运行（`gem.c` 不链接，内核 BO 由测试的桩按开发板实测的地址依次交出）：

```
pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_mem
```

用例 `heap-chain-board` 的输入是开发板实测的堆：context `0x200000`（128 × 64 B），2 × 2048 KiB、上限 64、target 65535，初始块 `0x400000`、`0x600000`，增长块 `0x800000`。核对首块是 `0x400000`、它的 `next` 是 `0x600200`、`0x600000` 与增长块的 `next` 是 0，块头其余 7 个字写零、块头之后不写，context 按 64 B 清零且带不共享属性；增长回复 `0x800200`，块挂在表尾；退回按编码后的地址找块，再退一次与退到不存在的堆都被拒；上限 2 的堆被拒时块头行按从旧到新写成 `a00>c00 c00>0`；拆池释放全部内核 BO。用例 `heap-ctx-share-inner` 核对 `HeapCtxShare = 1` 时 context 只带 `NOEXEC`。页表项的不共享属性（`McuPtAttrNonShareable`）在 H3 组核对：`RW|NX|WB` 的 `0x0060000000000F47` 变为 `0x0060000000000C47`。

## 开发板测试

工具：`kmtprobe.exe`，子命令 `heap`。

```
kmtprobe.exe heap -All
```

判据：

| 编号 | 判据 |
|---|---|
| H00 | 打印计划；`-DryRun` 时到此为止 |
| H01 | 创建成功；`handle < 128`；context 与首 chunk 都在本进程预留区 |
| H02 | 用 `0xE02` 走表，两个地址都落在预留区，KMD 叶描述符有效 |
| H03 | 第二个堆的 id 不同；销毁第一个成功；再销毁同一个 id 返回 EINVAL |
| H04 | `kernel_bo_bytes` 在创建后增加、销毁后回到基线；允许残留池 context 8 KiB |
| H05 | `kobj_map` 差值非 0，`kobj_unmap` 差值与之相等或恰少 1 |
| H06 | `max_chunks = 0`、chunk 未对齐、`vm_id != 0` 都返回 EINVAL |

结果应为 `RESULT PASS`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-11 | 0.0.1011.127 | PASS：H01～H06 全通过；H04 残留 8 KiB，H05 映射差 1，两项都在判据允许范围内 |
