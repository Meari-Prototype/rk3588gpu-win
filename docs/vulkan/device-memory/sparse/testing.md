# 稀疏绑定与驻留的测试

本文件写本模块的主机单测、探针与开发板判据、验证记录。做法见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 主机单测

| meson 测试 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `panvk_sparse_ops` | `src/panfrost/vulkan/tests/panvk_sparse_ops_test.exe` | 一个图像块换成一段 64 KiB（开发板实测的 BC1 2048×2048 12 级：第 0 级块 (3,7) 偏移 0x1f0000，第 2 级块 (0,1) 0x290000，同一块在第 1 层 0x5c0000，第 11 级块 (0,0) 0x320000；`R8G8B8A8_UNORM` 512×512 1 级：块 (0,0) 0、纹素 (256,128) 的块 (2,1) 0x60000、块 (3,3) 0xf0000；逐块核对偏移、长度与内存偏移）；块的拒绝（越过块网格的 BC1 第 0 级块 (4,0) 与第 2 级块 (0,2)、起点不在块边界上的 `x`、`y`、越过切片数的 `z`，交出字段与取值）；NULL 段的黑洞拆分（不超过黑洞、黑洞整数倍、余下部分、段长为 0，以及一块 64 KiB 在 2 MiB 与 64 KiB 两种黑洞下都是一段）；段的核对（合法的 64 KiB 段与末端正好等于段长的段通过；`end`、`size`、`alloc_size`、`mem_offset`、溢出的 `end` 五种拒绝）；图像区域切块（`cap` 不够时返回假并交出需要的块数，两块的坐标、内存偏移与换算出的段） |
| `panvk_sparse_mip_tail` | `src/panfrost/vulkan/tests/panvk_sparse_mip_tail_test.exe` | 稀疏驻留图像的修饰符选择、布局、mip 尾与块换算接起来测。修饰符规则：稀疏驻留只留 64K 交处理表判，其余修饰符拒绝并给原因；带 `BLOCK_TEXEL_VIEW_COMPATIBLE` 不挡 64K；可别名到 YUV 平面时拒绝 64K、选不到修饰符；只带稀疏绑定位时拒绝 AFBC；不带稀疏驻留位时拒绝 64K。非稀疏图像的选择不变（带传输用途的 BC1 选线性，`R8G8B8A8_UNORM` 选 AFBC 或 16×16 交错，只带稀疏绑定位的选 16×16 交错）。稀疏格式查询的 64K 判定（BC1 与 `R8G8B8A8_UNORM` 支持，4 倍采样与 YUV 拒绝）。每组先按建图的次序选修饰符（交真实处理表），再取 `pan_image_layout_init` 的真实布局（v10、64K、层距按 64 KiB），逐级核对起点、字节数、行距与层距，最后核对 mip 尾四项，共 16 组：开发板的图像 `R8G8B8A8_UNORM` 512×512 1 级（起点 1、mip 尾为空）；开发板的 BC1 2048×2048 12 级（`format=133 flags=0x3 usage=0x7`，起点 3、偏移 0x2a0000、大小 0x90000、步长 0x330000）；`R8G8B8A8_UNORM` 1024×1024 11 级（起点 4、偏移 0x550000、大小 0x70000）；512×512 3 级 2 层（没有尾、层距 0x150000）；200×200（起点 0、整幅进尾）；`R16G16B16A16_FLOAT` 512×256 10 级与 `R8_UNORM` 4096×4096 13 级；另有 10 级、2 层、8 字节、1 字节、16 字节、BC1 只采样与带传输用途、`D16_UNORM`、`D32_SFLOAT` 各组。最后把开发板两幅图像的真实布局交块换算：`R8G8B8A8_UNORM` 的块 (0,0) 与 (2,1)，BC1 第 0 级块 (3,7)、第 2 级块 (0,1)、第 11 级块 (0,0) 的偏移按期望并通过 4 KiB 与越界核对，BC1 第 0 级块 (4,0) 拒绝 |

`panvk_sparse_ops` 另有三组判定与一组排程的用例（`panvk_sparse_ops.h` 文件末尾的函数）：

| 组 | 函数 | 用例与期望 |
|---|---|---|
| H | `panvk_sparse_ops_ctx_fail` | `ret=-1` 未移除 → 未知、缓存（开发板实测：D3D12 传输在命令队列区段外拒绝建上下文，`nt=0xC000000D` 经 kmod 折成 `-1`）；`-EACCES` → 未知、缓存；`-ENOMEM` → 显存不足、不缓存；`-ENODEV` → 设备丢失、缓存；`-1` 已移除 → 设备丢失、缓存（移除优先）；`-12345`（约定以外）→ 未知、缓存。共 6 例 |
| I | `panvk_sparse_ops_create_map` | `residency`、`force_blackhole`、`caller_orders` 的 8 种组合：前两项都为假 → 不映射；其一为真且 `caller_orders` 为假 → 映到黑洞；其一为真且 `caller_orders` 为真 → 留给调用方。另核开发板上的两种输入：D3D12 保留资源（1、0、1）→ 留给调用方；Vulkan 程序（1、0、0）→ 映到黑洞 |
| J | `panvk_sparse_ops_report` | `arch=9` → 不报（架构）；`env="0"` → 不报（开关）；没有预留入口 → 不报；`caller_orders` 为真 → 报（调用方排序）；为假 → 报（设备稀疏上下文）；`env` 为 `"1"`、`""`、`"00"` 与未设结果相同（只有恰为 `"0"` 时关闭）。共 10 例，每例同时核对报不报 |
| K | `panvk_sparse_queue_run` | 假回调按调用次序记事件。假页表更新按真实回调的约定记两件事：以 `after` 为 `FenceValue` 只排队（`DoNotWait` 为 0、不在 CPU 上等），再 GPU 等完成点（`after` 加块数，每 128 项一块）；回调表没有 CPU 等待的入口。用例：两个等待信号量（点 5、7）、一个缓冲绑定、一个信号信号量（点 9）与一个栅栏，当前点 4 → GPU 等（2 个对象，5、7）→ 信号稀疏栅栏到 5 → 页表更新（`FenceValue` 5）→ GPU 等 6 → 信号（2 个对象），当前点 6；没有等待信号量时省去前两步；没有信号对象时省去最后一步；两个 `VkBindSparseInfo` 两组依次，第二组的 N 接在第一组的完成点之后；二值信号量换算后的点（等待落在 `next_point` 3，信号落在加一后的 9；本例只核排程把收到的点照原样交给 GPU 等待与信号，换算本身由运行时 `vk_sync.c` 的 `vk_sync_wait_unwrap` 与 `vk_sync_signal_unwrap` 负责）；一次两个对象、第二个 130 项两块时第二个以第一个的完成点为同步点；有等待没有绑定时不信号稀疏栅栏；只有信号；GPU 等待、稀疏栅栏的信号（`-ENODEV`）、页表更新（一块都没排出、排出一块后回错）与信号对象的信号各自失败时，后面的步骤不做、当前点的去向；当前点到上限时返回 `-ERANGE`。共 15 组 |

- 两个测试都注册在 `src/panfrost/vulkan/tests/meson.build`，源码在 `src/panfrost/vulkan/tests/` 下同名的 `.c` 文件，只在 x64 主机档编译与运行。
- `panvk_sparse_ops` 的图像块输入是 64 KiB 交错布局下的实际取值（块网格、级起点、块行距与层距），期望值按"资源偏移 = 层号 × 层距 + 级起点 + 块行号 × 块行距 + 块列号 × 65536"用脚本计算。黑洞大小取 Windows 后端的实际值 2 MiB 与 Linux 常见的 64 KiB 各一组。
- `panvk_sparse_mip_tail` 含开发板 `vkcompute -sparse` 的图像参数（`R8G8B8A8_UNORM`、512×512、1 级、1 层、OPTIMAL）与 `d3d12probe -tile` 的 BC1 参数（2048×2048、12 级）。各组期望值按 64K 布局的规则用脚本计算：每级块网格 ⌈宽 ÷ 块像素宽⌉ × ⌈高 ÷ 块像素高⌉，行距是列数乘以 65536，级字节数是行数乘以行距，各级首尾相接，层距按 64 KiB 向上取整；mip 尾的起点是第一个宽或高不是块形状整数倍的级，偏移是该级的起点，大小是层距减去偏移，步长是层距。
- 运行：`meson test panvk_sparse_ops panvk_sparse_mip_tail`，或直接运行上面的可执行文件。末行分别是 `panvk_sparse_ops: all checks passed` 与 `panvk_sparse_mip_tail: all checks passed`；失败时逐项打印 `FAIL <文件>:<行>`。

页表更新只排队的模式本身（`no_cpu_wait`：`Flags.DoNotWait` 为 0、入口不在 CPU 上等）由 kmod 的主机单测 `pan_wddm_kmod_update_va` 核对。逻辑设备的入口（段预留、设备稀疏上下文与建对象上下文、页表更新、两个绑定入口、绑定队列的回调）不在主机上单测：它们要一个真的适配器，电脑上没有本驱动的适配器。其中包括建对象上下文在页表更新失败后标成不可用、此后不带同步点的调用直接返回同一错误码的行为：`panvk_sparse_ops_test` 只编译 `panvk_sparse_ops.h` 的函数，假回调接不到 `panvk_sparse_update` 里的 `pan_kmod_vm_update_va`，无法注入 kmod 失败。换算、mip 尾与三个判定由上面的单测覆盖，其余在开发板上验证。D3D12 前端的主机测试 `d3d12_panvk_device_test` 用假传输建预设设备，假传输按 `OTHER` 归类，不属于"由调用方排序"，因此在电脑上走自己建上下文的一侧（建立时映到黑洞、不带队列的绑定成功，两者都排在建对象上下文上）；"由调用方排序"一侧只在开发板上验证。

## 探针 `vkcompute -sparse`

`vkcompute -sparse` 在计算队列之外建一条稀疏绑定队列，经 `vkQueueBindSparse` 绑定一个稀疏缓冲与一张稀疏二维图像，全部离屏，不建窗口、不在屏幕上绘制任何内容。

判据：

| 项 | 判据 |
|---|---|
| 稀疏缓冲 | `TEST sparse-buffer PASS  (4 blocks of <块大小> bytes)`。4 块各按内存需求的 alignment 取块大小；块 0 与块 2 绑到两块内存，各填一种值并读回；块 0 改绑到另一块内存、填新值并读回；再绑回原内存，读回仍是第一次填的值 |
| 稀疏图像 | `TEST sparse-image PASS  (<宽>x<高> sparse block <块宽>x<块高>, two binds and one rebind)`。块形状取 `vkGetImageSparseMemoryRequirements2`；两块绑到内存的第 0、1 块，写入两种按纹素坐标计算出的图案并读回；块 (0,0) 先改绑到 `VK_NULL_HANDLE`（映到黑洞），再绑到内存第 2 块，写入第三种图案并核对 |
| 绑定不阻塞 | `TEST sparse_bind_async PASS  (vkQueueBindSparse returned in <毫秒> ms, signal value before the gate <值>)`。另建 4 块的稀疏缓冲；`vkQueueBindSparse` 等一个尚未信号的时间线信号量（值 1），入口须在 100 ms 内返回（只证明入口不等 GPU；100 ms 远小于本组等 GPU 完成时用的 `-t` 上限，缺省 10 s），返回时绑定的信号信号量还没有到这次的值；主机再信号该信号量，计算队列等绑定的信号，填块 0 读回核对。入口在 CPU 上等时，看门狗线程到 `-t` 上限后在主机上信号它，入口随之返回，本项记失败而进程不挂住。没有时间线信号量时打印 `TEST sparse_bind_async SKIP reason=no timeline semaphore` |
| 绑定等待时建对象不阻塞 | `TEST sparse_create_during_bind PASS  (vkCreateBuffer on another thread returned in <毫秒> ms, bind signal value before the gate <值>)`。另建 4 块的稀疏缓冲；`vkQueueBindSparse` 等 gate（上一项的时间线信号量）的下一个值并返回之后，另一线程建一个 4 块的稀疏驻留缓冲（建立时整段映到黑洞），`vkCreateBuffer` 须在 100 ms 内返回（上限的出处与上一项相同：入口不等 GPU 的量级），返回时绑定的信号信号量还没有到这次的值（说明绑定仍在等 gate）；主机再信号 gate，计算队列等绑定的信号，填块 0 读回核对。建对象的线程到 `-t` 上限仍未返回时，主线程在主机上信号 gate 让它返回，本项记失败而进程不挂住。没有时间线信号量时打印 `TEST sparse_create_during_bind SKIP reason=no timeline semaphore` |
| 汇总 | 末行 `RESULT pass=<通过项数> fail=0 exit=0`，缺省三项加稀疏四项共 7 项 |

缺 `sparseBinding`、`sparseResidencyBuffer`、`sparseResidencyImage2D` 或稀疏绑定队列族时，程序打印 `TEST sparse SKIP reason=<缺的项>`，计为跳过，不计失败，退出码不变。取该族的队列失败时，程序打印 `FAILED` 与 `ERROR`，按 `EXIT_VK_ERROR` 退出，不打印 SKIP。缺项在设备摘要行 `sparse: binding=... residencyBuffer=... residencyImage2D=...` 末尾以 `(the test will be skipped)` 标出。

电脑上的结果：NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 两台设备各运行一次，两项通过，校验层 0 错误：

```
TEST sparse-buffer PASS  (4 blocks of 65536 bytes)
TEST sparse-image  PASS  (512x512 sparse block 128x128, two binds and one rebind)
VALIDATION errors=0 warnings=1 perf=0
RESULT pass=5 fail=0 exit=0 device="NVIDIA GeForce RTX 4070 SUPER"
```

```
TEST sparse-buffer PASS  (4 blocks of 65536 bytes)
TEST sparse-image  PASS  (512x512 sparse block 128x128, two binds and one rebind)
VALIDATION errors=0 warnings=1 perf=0
RESULT pass=5 fail=0 exit=0 device="Intel(R) UHD Graphics 770"
```

- 实测块形状 128×128 纹素、一块 65536 字节，内存对齐 65536。
- 两台设备的时间线信号量都可用。NVIDIA 的稀疏绑定族至少两条队列，探针用自己的第二条队列；Intel 的族只有一条队列，探针与计算队列共用。
- 电脑上运行的是电脑 GPU 的驱动，不经过 panvk；这两次结果验证的是探针本身。

加入 `sparse_bind_async` 之后在 NVIDIA GeForce RTX 4070 SUPER 上运行 `vkcompute -sparse -q` 一次（没有开校验层）：

```
TEST sparse-buffer PASS  (4 blocks of 65536 bytes)
TEST sparse-image  PASS  (512x512 sparse block 128x128, two binds and one rebind)
TEST sparse_bind_async PASS  (vkQueueBindSparse returned in 0.1 ms, signal value before the gate 6)
RESULT pass=6 fail=0 exit=0 device="NVIDIA GeForce RTX 4070 SUPER"
```

加入 `sparse_create_during_bind` 之后在同一台设备上运行 `vkcompute -sparse -q` 一次（没有开校验层）：

```
TEST sparse-buffer PASS  (4 blocks of 65536 bytes)
TEST sparse-image  PASS  (512x512 sparse block 128x128, two binds and one rebind)
TEST sparse_bind_async PASS  (vkQueueBindSparse returned in 0.0 ms, signal value before the gate 6)
TEST sparse_create_during_bind PASS  (vkCreateBuffer on another thread returned in 0.2 ms, bind signal value before the gate 7)
RESULT pass=7 fail=0 exit=0 device="NVIDIA GeForce RTX 4070 SUPER"
```

## 开发板测试

以下各项待开发板验证。开发板是 ARM64，命令在开发板上运行，驱动包里的 Vulkan 探针在 `vulkan\` 目录。第 6、7 步的 D3D12 探针设 `RK_D3D12_LEVEL=11_0`。

1. 运行 `vkcompute -sparse`（ARM64 与 x64 各一次）。

   结果：`TEST sparse-buffer PASS`、`TEST sparse-image PASS`、`TEST sparse_bind_async PASS`、`TEST sparse_create_during_bind PASS` 四行，`RESULT pass=7 fail=0 exit=0`；`sparse_bind_async` 一行的入口耗时与 `sparse_create_during_bind` 一行的 `vkCreateBuffer` 耗时都小于 100 ms；标准错误没有 `sparse bind queue submit refused` 与 `sparse bind queue submit failed`；稀疏图像一行之前的 `image:` 行写块 128×128、内存对齐 65536、第二块在 (256,128)。kmod 日志没有 `page table update refused` 与 `page table update failed`；内核日志没有页错误、没有超时恢复。

2. 运行 `vkcompute`（缺省三项）与 `vkcompute -split`。

   结果：分别为 `RESULT pass=3` 与 `RESULT pass=4`，与上一包相同。

3. 设 `RK_VK_SPARSE=0` 后运行 `vkcompute -sparse`。

   结果：打印 `TEST sparse SKIP reason=sparseBinding`，不计失败；标准错误有一行 `sparse binding not advertised: RK_VK_SPARSE=0`。

4. 运行 `vkgfx` 与 `vkmini -v`。

   结果：`vkgfx` 与上一包相同；`vkmini -v` 的设备扩展与上一包相比，只多出与稀疏有关的变化，队列族多一个仅置稀疏绑定位的族。

5. 用 `tools/cts/run-deqp-vk.ps1` 运行稀疏资源的用例（离屏，不进屏幕）：开发板上 `vk-default\sparse-resources.txt` 里的 `dEQP-VK.sparse_resources.buffer.`、`queue_bind.`、`transfer_queue.` 三组，以及 `image_sparse_binding.2d.`、`image_sparse_residency.2d.`、`mipmap_sparse_residency.2d.`、`image_rebind.2d.` 四组。

   结果：记录通过率与失败清单。出现 `DeviceLost` 时按 [reference.md](reference.md) 的日志行定位。

6. D3D12 内部设备上建保留资源：设 `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`、`RK_D3D12_TILED_TIER=1`，运行 `d3d12probe.exe -tile`（离屏），打开 D3D12 详细日志。

   结果：探针输出里没有 `create context refused`、没有 `pan_wddm_kmod_group_create failed`；有 `the creation-time blackhole mapping is left to the caller`（缓冲与图像各一次）；`advertised (v10)` 一行的原因是 `page table updates are ordered by the caller with its sync points; ...`。D3D12 日志里没有 `sparse buffer create: ... failed (VkResult -2` 与 `sparse image create: ... failed (VkResult -2`。内核日志没有页错误与超时恢复。D3D12 前端的零页绑定带队列的同步点，没有 `field=after value=NULL` 与 `HRESULT 0x80004005` 的拒绝行。同一驱动包上运行 `vkcompute -sparse` 时，`advertised (v10)` 一行的原因是 `page table updates are ordered on the device sparse context, built on first use`。

   BC1 一项（64 KiB 交错布局使带传输用途的块压缩格式能报稀疏驻留）：`TEST tile_create_tex_c PASS`，该项的输出行块形状 `512x256x1`，前 3 级 `4x8@0`、`2x4@32`、`1x2@40`；探针输出没有 `sparse residency not reported (object=image format query format=133` 行，驱动日志没有 `reserved texture … rejected: Format=71` 行；末行 `RESULT pass=26 fail=0 exit=0`（项数按同一探针在 WARP 上的读数核对）。判读按 [保留资源的测试](../../../d3d12/tiled/reserved/testing.md)。

7. 非稀疏的块压缩纹理不受 64 KiB 交错布局影响：运行 `d3d12probe -tex`（ARM64 与 x64 各一次）。

   结果：末行与改用 64 KiB 交错布局之前最近一次的读数相同。

`vkcompute` 与一致性测试都不开窗口，屏幕上没有输出。

## 验证记录

| 日期 | 驱动包 | 运行 | 结论 |
|---|---|---|---|
| 2026-11-27 | 30.0.1127.640 | 第 1 步，ARM64 与 x64 | `TEST sparse-buffer PASS (4 blocks of 4096 bytes)`；`TEST sparse-image FAIL`，原文 `ERROR: the sparse image reports 1 requirement entries, mip tail first lod 0, block 128x128x1: region binds are not possible`；`RESULT pass=4 fail=1`。kmod 与内核日志没有 `page table update refused`、`page table update failed`，没有页错误与超时恢复。稀疏缓冲通过（不提交命令的内核上下文能作为页表更新的上下文）；稀疏图像不通过：块形状正确，第 0 级被报在 mip 尾 |
| 2026-11-27 | 30.0.1127.640 | 第 2、4 步，ARM64 与 x64 | `vkcompute` `RESULT pass=3 fail=0`、`-split` `RESULT pass=4 fail=0`、`vkgfx` `RESULT pass=8 fail=0`，与上一包相同；`vkmini -v` 与 `RK_VK_SPARSE=0` 相比只有 `queue families: 2` → `3`。通过 |
| 2026-11-27 | 30.0.1127.640 | 第 3 步，ARM64 与 x64 | `TEST sparse SKIP reason=sparseBinding`；`panvk: Mali-G610 MC4: sparse binding not advertised: RK_VK_SPARSE=0`。通过 |
| 2026-11-29 | 30.0.1129.2247 | 第 1 步，ARM64 与 x64 | 稀疏驻留图像改用 64 KiB 交错布局、mip 尾按这一布局计算之后：`vkcompute -sparse` `RESULT pass=5 fail=0 exit=0`，稀疏图像一项通过，块 128×128，第二块在 (256,128)，内核日志没有 `page table update refused` 与 `page table update failed`；同包 `d3d12probe -tile` 十五项两个适配器都通过。通过 |
| — | — | 第 5 步 | 没有运行（一致性测试按项目规则在 D3D9、D3D11、D3D12、硬件视频的功能都并入之后运行） |
