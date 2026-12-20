# 固件地址空间的排障

本文件按日志行与状态码定位池与 AS0 的问题。现象一列按日志原文写。装载失败时，步骤 9 是池，10 是建表，11 是 AS0 启用。

- 文档号：`KMD-FW-AS`。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `E mem: no contiguous pool below 4 GiB (tried 4 MB and 2 MB, WC and NOCACHE)` | 启动早期没有 2 MiB 以上的连续物理内存落在 4 GiB 以下 | 看它前面四条 `W mem: MmAllocateContiguousNodeMemory(...) returned NULL`，确认是大小还是属性这一档失败 | 少装占用低端内存的驱动后重启；bringup 里装载（`GpuOpFwLoad`）会再试一次 |
| `E mem: pool pa=... violates the 4 KiB / < 4 GiB contract; freed` | 系统给的连续内存不满足对齐或地址上界 | 看日志里的 `pa` 与 `size` | 驱动会继续试下一档；四档都违约时按上一条处理 |
| `W mem: the previous pool was leaked after a failed teardown; not allocating another one (reboot)` | 更早的拆除失败，池被故意保留 | 看同一台机器更早的 `BROKEN` 行与 `W mem: pool ... deliberately NOT freed` | 重启；这一条之后装载（`GpuOpFwLoad`）一律返回 `STATUS_INSUFFICIENT_RESOURCES` |
| `E mem: pt: no room for 1 pages (pool used 0x... of 0x...)` | 池被段用完，表页分不到 | 对比 `fw: ... pool used 0x%x of 0x%x` 的早期值 | 固件变大后池的 4 MiB 档不够；换回 2 MiB 档只会更差，要改编译期常量并重新生成驱动包 |
| `E mmu: map va=... failed rc=4` | 同一页被映射两次，段区间重叠 | 看 `fw: sec<N> gva=... size=...` 各行有没有交叠 | 固件镜像的段表有问题；换镜像，不要改驱动 |
| `E mmu: map va=... failed rc=3` | 表页分配失败 | 看上一条 `E mem: pt: no room` | 同上 |
| `E vm: AS0 AS_ACTIVE bit stuck before UPDATE (AS_STATUS 00000001 after … us; …): the MMU is marked unresponsive …` | 发命令前 100 ms 内 `AS_ACTIVE` 一直为 1，上一次 AS 操作没有完成 | 读 `AS_STATUS`、`GPU_STATUS`，看 GPU 是否停止响应；看日志里上一条 `mmu:` 行 | 先做一次软复位；仍不落就按 `BROKEN` 处理，重启 |
| `E vm: AS0 AS_ACTIVE bit stuck after UPDATE (AS_STATUS 00000001 after … us; …): the MMU is marked unresponsive …` | 命令后 100 ms 内 `AS_ACTIVE` 没归零 | 同上；再看 `AS_TRANSTAB` 是否指向池里的有效物理地址 | MMU 已标记为无响应，装载（`GpuOpFwLoad`）随后试的 `AS0 -> UNMAPPED` 被跳过（`W vm: AS0 UPDATE skipped: …`，`E mmu: AS0 -> UNMAPPED FAILED (status 0xc0000185)`），装载进入 `BROKEN`，池不释放，重启 |
| `E mmu: AS0 -> UNMAPPED FAILED (status 0x...)` | 停用的第一步同样等不到 `AS_ACTIVE` 归零，AS0 处于未知状态；这时不再清缓存 | 看前后 `E vm: AS0 ...` 与 `E mmu: AS0 ...` 行 | 拆除路径进入 `BROKEN`，池不释放，重启 |
| `E mmu: AS0 disable: flush caches (GPU_CMD 00003304) TIMEOUT after 100 ms, ...`，前一行是 `I mmu: AS0 -> UNMAPPED done` | AS0 已停用，但随后的清缓存没有完成，L2 的脏行没有确认写回 | 看这一行的 `rawstat` 与 `status`：`status` 是 `GPU_STATUS`，bit0（`GPU_STATUS_ACTIVE`）为 1 表示 GPU 仍在工作 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gpu_regs.h:52] | 池不释放；固件装载、启动与拆除路径进入 `BROKEN`，重启 |
| `BROKEN: AS0 not confirmed off (UPDATE to UNMAPPED failed, AS0 state unknown)...`，后接场景说明与 `Pool kept ...` | AS0 停用的第一步失败：`UPDATE(UNMAPPED)` 没有完成，AS0 处于未知状态，MMU 可能还在遍历这块池 | 看它前面的 `E mmu: AS0 -> UNMAPPED FAILED (status 0x...)` 一行与更前面的 `E vm: AS0 AS_ACTIVE bit stuck ...` 行 | 设备进入 `BROKEN`，内存故意保留；重启 |
| `BROKEN: AS0 disable not completed (AS0 is UNMAPPED, the cache flush after it failed)...`，后接场景说明与 `Pool kept ...` | AS0 停用的第二步失败：AS0 已置为 UNMAPPED，随后的清缓存没有完成，L2 可能还会把脏行写回这块池 | 看它前面的 `I mmu: AS0 -> UNMAPPED done` 与 `E mmu: AS0 disable: flush caches (GPU_CMD ...) TIMEOUT ...` 两行，按上面清缓存超时一行判读 `rawstat` 与 `status` | 设备进入 `BROKEN`，内存故意保留；重启 |
| 装载结果 `step 10`，状态是 `STATUS_INVALID_PARAMETER` | 描述符参数不合法：模板带了地址位，或 VA/PA 越界 | 看 `mmu: map ... attr=...` 里的 `attr` 低两位是不是 `0b11`、有没有地址位 | 段属性来自固件标志，先核对镜像；驱动侧检查 `McuPtAttr` 的调用参数 |
| `MCU_READ` 返回 `STATUS_INVALID_ADDRESS` | 范围内有没映射的页，或物理地址反查失败 | 用 `gpudiag as0 <va>` 走表看是哪一级断了 | 换成已映射的范围；段之间物理不连续，跨段读要拆开 |
| `MCU_READ` 返回 `STATUS_INVALID_PARAMETER` | `McuVa` 没按 4 字节对齐，或 `Length` 不是 4 的倍数 / 超出 4～65536 | 看请求参数 | 按约束重发；`McuVa + Length` 不能越过 4 GiB |
| `AS_DUMP` 返回 `STATUS_DEVICE_NOT_READY` | GPU 没由驱动上电，或被标成 `BROKEN` | `gpudiag state` 看 HwState 与 Flags | 先 `power on`；`BROKEN` 时只能重启 |
| `AS_DUMP` 的 `WalkPhys` 为 0，但段日志说映射成功 | 查的 VA 落在段间空洞，或 `As` 不是 0 却想看用户 AS 的表 | 核对 `fw: sec<N> gva=...` 的区间 | 走表只走 AS0 的表；用户 AS 的页表用 `0xE02` 的 `PT_WALK` |
