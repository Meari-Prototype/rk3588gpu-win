# panfrost Windows 后端的排障

| 现象（原文） | 先看什么 | 结论 |
|---|---|---|
| 表情面板首开/再开十几秒才画出内容；`System` 进程 CPU 一直很高；内核日志里成串的 `alloc ... size 10000/8000/1000` 与 `pg update` / `pg flush_tlb` | 用户态日志的 `panfrost: BO cache stats (device destroy)` 一行：`new_bo` 与 `batch_submits` 的比值；`miss_busy`、`wait_hit`、`wait_timeout`；`new_4k`/`new_32k`/`new_64k`/`new_0x22000` 的分布；逐次行里的 `BO cache fetch miss ... reason=busy` 与 `BO cache wait timed out` | 每批都在新建（`new_bo` 接近 `batch_submits` 的 2～3 倍、`wait_hit` 很小）时，看是否 `PAN_BO_CACHE_WAIT_MS=0` 把等待关了，或等待上限太小；`wait_timeout` 大说明 GPU 没在上限内完成（读数判读见下面"等待超时行怎样读"一节） |

## 每批新建的原因

表情面板首开的 35 秒窗口里，全窗口新建 13,591 块、销毁 13,450 块（`0x1000` 4,392、`0x10000` 4,364、`0x8000` 4,360、`0x22000` 385），提交 5,576 批，约 160～190 批/秒，命中率约 20%（开发板实测）。原因链：

1. `panfrost_batch_submit`（`pan_job.c`）提交后立刻 `panfrost_batch_cleanup`，批池 BO 的引用归零，立刻被放进缓存——此时 GPU 还在用。
2. 同一个提交后约 0.5 ms，下一批就来建同尺寸的块；GPU 约 1.6 ms 后才完成（板上 `submit fence 10393` 在 200.033125、`retire: DMA_COMPLETED fence 10393` 在 200.034780）。
3. 修改前 `panfrost_bo_create`（`pan_bo.c`）只有分配失败才做阻塞取缓存。WDDM 上的分配几乎总成功，取缓存这条路很少走到。因此每批都新建块。非阻塞取在第一个"合适但忙"的条目上就停，取不中。
4. 放进缓存约 2 秒后过期淘汰直接释放，不看 GPU 是否还在用。当被释放的块还在 GPU 上用时，缓存里留不下可复用的块。因此新建数与销毁数接近。

修改后：非阻塞取不中且原因是 `busy` 时，先判候选块的完成点是否已经提交给内核（`point` 不大于 `submitted` 才等），再在 Windows 上最多等 `PAN_BO_CACHE_WAIT_MS`（缺省 50 ms），等到就复用；稳态每批只从缓存取，不再新建。单测 `pan_bo_cache_test.c` 按板上大小模拟"提交后放入、下一批取出"，修好前每批 4 块新建，修好后第一批 4 块、之后每批 0 新建。

## 等待超时行怎样读

`BO cache wait timed out` 行尾带三个读数，按它们判断这次超时的原因：

- `point=68 fence_now=67 submitted=68`：点已提交、栅栏还差一个点没到——GPU 只是在忙，正常的超时；频繁出现说明等待上限内做不完（GPU 过载或被别的等待阻塞），上调 `PAN_BO_CACHE_WAIT_MS` 只是把阻塞的时间拉长，查 `fence_now` 长期不前进的那个时间线被什么阻塞更有效。
- `point` 大于 `submitted`：这个点的信号包没有排进内核，等到上限也等不到。等待前的判定按同一条规则跳过这种块（行 `skips waiting for a busy BO whose point is not submitted`，计数 `wait_skipped_unsubmitted`）；仍看到这种读数说明该时间线上有提交之后迟迟没有刷新的批次，查那条时间线上正在建的批。
