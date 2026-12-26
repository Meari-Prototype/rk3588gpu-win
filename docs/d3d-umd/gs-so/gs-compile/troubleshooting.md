# 几何着色器编译与直接绘制的排障

本文件写几何着色器路径常见现象的原因、检查方法与处理。

先运行探针 `d3d11probe -gs`，看 `gs_*` 行；再看 D3D 用户态驱动日志里的 `geometry shader #N compiled` 与 `GS draw #N` 两行。

## 现象与处理

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `RK_GS=1` 时 `-gs` 各项全部读回清屏色，日志里没有 `GS draw`，`geometry shader #N compiled` 正常 | 丢弃判定使用了带顶点描述符的函数。新批次里顶点描述符要到后面才发出，取批次时值是 0，整条链在第一步返回 | 日志有建成行、没有派发行；`-gs` 的结果与"几何着色器完全没执行"一致 | 只判光栅化丢弃与裁剪全部命中；不写流输出时整条链不执行。代码在 `pan_cmdstream_gs.c` 的 `panfrost_gs_single_draw`。 |
| 非索引绘制触发 GPU 页错误，故障地址 0（`AS3`），有索引的绘制正常 | 软件变体在"读索引"与"用线程号"之间用选择指令取值时两边都会求值，非索引绘制的索引缓冲地址是 0，读 0 的请求照样发出 | 故障地址为 0；日志里这次绘制是 `Draw` 而不是 `DrawIndexed` | 读索引放在"索引宽度非 0"的分支里（poly 的 `poly_nir_load_vertex_id`，`panfrost_gs_vs_sw_nir` 经 `poly_nir_lower_sw_vs` 调用） |
| 几何着色器收到的输入全是 0，输出都落在原点，日志有 `vertex shader #N: software variant … empty (VS has no outputs)` | 这次绘制绑定的顶点着色器一个输出也不写（设备初始化时创建的空着色器），软件变体的编译结果是空二进制，不派发。几何着色器读到安全页上的 0 | 日志里的 `empty (VS has no outputs)`；确认这次绘制绑定的顶点着色器有没有输出 | 这是正常行为。若应用本应有输出，检查它的顶点着色器是否创建失败。代码在 `pan_gs.c` 的 `panfrost_gs_compile_vs_sw` |
| 日志 `vertex shader #N: software variant for a following geometry shader NOT compiled`，有几何着色器的绘制整次跳过 | 软件变体编译失败，链上没有第一级 | 同一次运行的 `shader create failed …` 行给出的原因 | 按顶点着色器的失败原因处理；原因无法解决时这次绘制不支持 |
| 日志 `draw with a geometry shader skipped (<原因>; …)`，这次什么都没画 | 形态不支持 | 原因串：间接绘制、拓扑与输入图元不符、没有绑定着色器、缓冲太大、分配失败 | 按 [README.md](README.md) 的形态表改变绘制方式。拓扑不符是 D3D 运行时应拦下的情况 |
| 32 位 x86 版 `d3d11probe -gs` 偶发 `CRASH: exception 0xc0000005 during step 'gs kit'`（也见于 `gs_so_dynamic`），位置 `rk3588gpu_umd_x86.dll+0x138540` 或 `+0x13855a`；x64、ARM64 版不出现 | 原因不在几何着色器路径。bifrost 编完一个着色器释放 `ctx->allocated_vec`（一张 `hash_table_u64`）时，mesa `src/util/hash_table.c` 的 32 位专用析构回调读写已经释放的条目数组；堆恰好收回那一页时才崩，板上约十次一次。几何着色器组编的着色器多，所以常在这里出现 | 用同一提交的 `libgallium_d3d10.pdb` 解转储：栈顶 `_mesa_hash_table_u64_delete_keys`，往下 `ralloc_free` ← `bi_compile_variant` ← `panfrost_shader_compile` | 用修好这一处的 mesa 重编 x86 驱动：32 位表的条目数组挂在比析构回调先建的子 context 下，释放时回调先运行。原理见[转发 DLL 与多架构的设计](../../loading/forwarder/design.md)。 |
| 有几何着色器的 `DrawAuto` 什么都不画，日志 `DrawAuto with a geometry shader: 0 vertices` | 0 号槽的流输出目标没写过，或顶点缓冲 0 的步长为 0 | 日志括号里的三个数：已写到第几字节、顶点缓冲 0 的偏移、步长 | 先执行流输出再调用 `DrawAuto`；步长要与流输出声明一致。代码在 `pan_cmdstream.c` 的 `panfrost_draw_auto_count` |
| 声明了流输出、某个槽没绑目标的绘制，那个目标里什么也没有，`SO_STATISTICS` 的 `NumPrimitivesWritten` 比 `PrimitiveStorageNeeded` 少、溢出谓词为真 | 正常行为：没绑目标的槽按已满的缓冲处理（D3D11 功能规范 14.6 节），绘制与光栅化照常，这条流不写 | `GS draw` 行的 `stream output slots 0x… (bound 0x…)`：声明用到的槽与绑着目标的槽 | 为声明用到的每个槽绑流输出目标。代码在 `pan_gs.c` 的 `panfrost_gs_plan_upload` |
| 日志有 `the internal passthrough geometry shader was not created` | 直通几何着色器创建失败 | 前面一行的 `geometry shader #N NOT created (failure K): <原因>` 给出原因 | 按几何着色器的创建失败原因处理，见[reference.md](reference.md) 的"创建失败的原因" |

## 读 `GS draw` 行

- `K compute dispatches + 1 draw` 给出这次派发了几级计算。静态拓扑是两级（软件变体加 pre-GS）；动态拓扑增加主 GS；输出数量可变且写流输出时再增加 count 与前缀和。
- 行尾给出顶点输出缓冲、rast 的索引缓冲、两个参数缓冲与 heap 的地址和已用量；带索引时括号里另给应用索引缓冲的地址与可用项数。GPU 故障时按地址对出是哪一级用的缓冲。
- 带图元重启的绘制多两级计算（展开内核与 setup 内核），rast 的绘制数量写成 `at most N`：实际数量在 GPU 上。
- 写流输出的绘制单独计数，行里是 `SO draw #N`，不受普通绘制的限次影响。
- 设置 `RK_GS_DEBUG=4` 时每次绘制输出一行。
