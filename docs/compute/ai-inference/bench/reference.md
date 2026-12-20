# 板上基准与对照的参考

- 文档号：`CMP-AI-BENCH`。

## vkperf

用法：`vkperf [-d <设备序号>] [-m <缓冲 MiB>] [-T <毫秒>] [-t compute,bandwidth,dispatch,submit,probe,subgroup]`。`-m` 缺省 256，`-T` 缺省 200。`-t` 的列表用逗号或加号分隔都行：经 cmd 批处理传参时用加号，cmd 会把逗号当成参数分隔符。

| 测试（`-t` 的名字） | 测量什么 | `RESULT` 行 |
|---|---|---|
| `compute` | 每线程一长串互不依赖的 FP32 FMA、FP16 向量 FMA、8 位整数点积；工作组 256 线程，工作组数 1、2、4、8、16、64、256 | `RESULT compute type=fp32 wg=<n> ... gflops=<x>` |
| `bandwidth` | 设备报告的每种内存类型各分两块 256 MiB：着色器读一块求和、写一块，`vkCmdCopyBuffer` 拷贝一块 | `RESULT bandwidth mem_type=<i> flags=<f> test=read\|write\|copy ... gbs=<x>` |
| `dispatch` | 一个命令缓冲里 1000 次空派发，不含屏障与每次含计算到计算的屏障 | `RESULT dispatch empty barrier=0\|1 ... avg_us=<x>` |
| `submit` | 空命令缓冲与不含命令缓冲各提交 100 次，每次 CPU 等到栅栏 | `RESULT submit cmdbufs=1\|0 ... avg_us=<x>` |
| `probe` | 读带宽按"每线程每次读 16、4、2 字节"与"工作组 16、64、256 线程"分别量；另测量 8960 个空工作组 | `RESULT probe read width=<b> wg_size=<n> ... gbs=<x>`、`RESULT probe empty_wg ...` |
| `subgroup` | 核对 `subgroupAdd`、`subgroupShuffleXor` 1/2/4/8、8 车道分簇加的结果；测量一次 `subgroupAdd` 归约的耗时 | `RESULT subgroup check ... PASS`、`RESULT subgroup reduce ... ns_per_warp_reduction=<x>` |

退出码：0 全部测完；1 有测试失败（`VkResult` 不是 `VK_SUCCESS` 或超时）；2 加载 Vulkan 加载器失败；3 `vkCreateInstance` 失败；6 没有合适的设备；64 用法错误。最后一行是 `RESULT summary pass=<p> fail=<f> device="<名字>"`。首行输出构建名、缓冲大小、目标时间与测试列表。

`build-linux.sh` 的退出码：0 编译成功；1 编译失败；2 没有 `cc` 与 `gcc`；3 缺少 Vulkan 头文件或头文件早于 1.3。缺少头文件时输出 `build-linux.sh: <vulkan/vulkan.h> not found; install package libvulkan-dev`。环境变量 `CC` 指定编译器，`CFLAGS` 追加编译选项。

## 测速用的环境变量

| 环境变量 | 作用 |
|---|---|
| `BIFROST_MESA_DEBUG=shaderdb` | Mali 编译器每编译完一个着色器输出一行统计，不含名字 |
| `BIFROST_MESA_DEBUG=statsfull` | Mali 编译器每编译完一个着色器输出一段多行的统计，其中 `Spill detail:` 一行是寄存器溢出的细分，见下面"溢出的细分统计" |
| `BIFROST_MESA_DEBUG=spillcheck` | Mali 编译器在寄存器分配里核对溢出代码：每条指令读到的仍是它原来要读的值。不改变生成的代码；不通过时在标准错误上写 `bi_spill_check:` 开头的行并中止编译。规则见[计算性能修复的设计](../perf-fixes/design.md)的"溢出代码的自检" |
| `BIFROST_MESA_DEBUG=shaders` | 输出每个着色器的 NIR、Mali 中间表示与反汇编，一次只生成约 5 MB |
| `BIFROST_MESA_DEBUG=nolatsched` | 关闭读指令提前发出的试验调度；设它时编译统计与原来的调度逐行相同 |
| `PAN_NIR_DUMP_DIR=<目录>` | Mali 编译器每编译一个着色器，把编译所需的全部输入存成该目录下的一个文件，供在电脑上原样重编。格式见下面"着色器转储" |
| `VK_LOADER_DEBUG=driver` | 标准错误里输出加载器实际加载的驱动 DLL 路径，据此确认加载的是哪一份驱动 |
| `VK_DRIVER_FILES` | 指定 ICD 清单。Windows 下进程在 High 完整性时加载器忽略该变量 |

## 着色器转储

设了环境变量 `PAN_NIR_DUMP_DIR` 时，Mali 编译器的入口 `pan_shader_compile` 每编译一个着色器写一个转储文件，并在同目录的 `index.txt` 末尾追加一行。Vulkan 驱动、D3D 用户态驱动与 OpenCL 都经过这个入口。

- 目录：变量的值。目录不存在时驱动建最后一层，上级目录须已存在。变量在进程内只读一次，进程启动后再改不起作用。
- 文件名：`<散列>.pnir`。散列是编出的二进制的 `XXH64(数据, 字节数, 0)`，写成 16 位小写十六进制，与长派发拆分日志 `dispatch split top` 行的 `bin` 是同一个值。
- 同名文件已存在时不再写文件，也不追加 `index.txt`：两个着色器编出相同的二进制时只留先编的一个。
- 设与不设该变量，编出的二进制相同：转储在编译之前取 NIR，编译之后写文件。不设时不写任何文件。

文件内容全部是小端的 32 位字，依次为：

| 顺序 | 字段 | 内容 |
|---|---|---|
| 1 | `magic` | `0x52494e50`，按字节读是 `PNIR` |
| 2 | `version` | 现为 4。头部的字段有增删时加一；重放工具只认版本 4，其余版本（含旧驱动写的版本 2、3）的文件按原因拒绝，要用当前的驱动或工具重新取 |
| 3 | `pointer_bytes` | 写转储的进程的指针字节数（`sizeof(void *)`）：开发板上的 ARM64 驱动与 x64 程序是 8，x86 程序是 4 |
| 4 | `nir_num_opcodes` | NIR 指令表指纹的第一个字：写转储的构建的 ALU 指令数 |
| 5 | `nir_num_intrinsics` | 指纹的第二个字：写转储的构建的内建指令数 |
| 6 | `table_hash` | 指纹的第三个字：按下标逐个对 ALU 指令的名字、操作数个数、结果与各操作数的分量数，内建指令的名字、源个数、有无结果、结果与各源的分量数、常量下标的个数、种类与先后求 `XXH32`，再并上 `sizeof(shader_info)` 与 `sizeof(nir_variable_data)`。三个字与重放工具的构建不同时按原因拒绝 |
| 7～19 | 编译输入 `struct pan_compile_inputs` 的标量字段，每个一个字 | 依次为 `gpu_id`、`gpu_variant`、`is_blend`、`is_blit`、`no_idvs`、`view_mask`、`widen_fs_coverage`、`robust2_modes`、`robust_descriptors`、`pushable_ubos`、`fixed_varying_mask`、`fau_consts.max_amount`、`fau_consts.offset` |
| 20 | `valhall.use_ld_var_buf` | 只有架构 9 及以上（`gpu_id >> 28` 不小于 9）才有这个字；本板的 `gpu_id` 是 `0xa8670005`（开发板实测），有这个字 |
| 下一个字 | `def_index_words` | 后面 SSA 编号表的字数 |
| 其后 | SSA 编号表 | 逐个函数实现依次是：`ssa_alloc`、SSA 值的个数、按块与指令的先后每个 SSA 值的编号（`nir_def::index`），每项一个字 |
| 下一个字 | `nir_size` | 后面 NIR 的字节数 |
| 其后 | NIR | `nir_serialize` 的输出，共 `nir_size` 字节，文件到此结束 |

`pointer_bytes` 不能省。`nir_serialize` 把 NIR 的 `shader_info` 按内存里的原样整块写出，其中有指针，32 位与 64 位进程写出的这一段长度不同，指针字节数不同的进程读回时位置错开，在 glsl 类型的断言里中止。重放的进程的指针字节数须与 `pointer_bytes` 相同，不同时按原因拒绝：开发板上取的转储在 x64 的重放工具上重放，x86 构建的重放工具按原因拒绝。

NIR 指令表的指纹不能省。`nir_serialize` 不带版本，每条指令只存它在 `nir_op_infos`、`nir_intrinsic_infos` 里的下标，读回时按重放工具这一构建的表解释；mesa 增删或改动指令后，旧文件的下标指到别的指令，`nir_deserialize` 在断言里中止。指纹与重放工具的构建不同时按原因拒绝，不交给 `nir_deserialize`。同一份 mesa 源码、同一种指针字节数的构建，指纹每次都相同。指纹不覆盖以下改动，发生时指纹不变，旧文件可能在 `nir_deserialize` 里读错或中止：`nir_serialize` 自身的编码写法（指令头的位域布局、压缩方式）；`shader_info`、`nir_variable_data` 的字段增删或换位而大小不变；不在上述指令表里的其它取值（例如 glsl 类型的编码）。

`fau_consts.values` 是编译器的输出缓冲，不存；重编时由调用者提供不少于 `fau_consts.max_amount` 个字的缓冲。`fau_consts.max_amount` 不超过 128（`PAN_MAX_PUSH`）。

SSA 编号表不能省。Mali 编译器直接拿 NIR 里每个 SSA 值的编号当自己的值编号，寄存器分配在候选相当时按编号取舍；`nir_serialize` 不存这个编号，读回的 NIR 按指令的先后重新编号。不填回原编号时，不溢出的着色器仍编出相同的二进制，溢出的着色器会编出不同的二进制：单测里循环内同时有 81 个 32 位值的着色器，原编号下是 7296 字节、181 次溢出与 230 次填充，重新编号后是 7552 字节、180 次溢出与 260 次填充。`nir_shader_clone` 得到的 NIR 同样是重新编号的。

`index.txt` 每行一个着色器，列用制表符分隔：

| 列 | 内容 |
|---|---|
| 1 | 散列，与文件名相同 |
| 2 | 着色器阶段，例如 `MESA_SHADER_COMPUTE` |
| 3 | 着色器的名字（`nir->info.name`），没有时是 `-`；名字里的制表符与控制字符写成 `_` |
| 4 | 二进制的字节数 |
| 5 | 编译统计，与 `BIFROST_MESA_DEBUG=shaderdb` 输出的是同一行。顶点着色器分成位置与变量两个变体时，只写第一个变体的统计 |

一行的例子：

```
340958a6c6d8c0a1	MESA_SHADER_COMPUTE	shuffle-clper	128	MESA_SHADER_COMPUTE shader: 10 instrs, 1.000000 cycles, 0.000000 fma, 0.093750 cvt, 0.187500 sfu, 0.000000 v, 0.000000 t, 1.000000 ls, 128 code size, 2 threads, 0 loops, 0:0 spills:fills, 0 spill cost, 5 registers used, 1 uniforms used
```

写失败时驱动仍然完成编译，编译结果不受影响，并在日志里写一行：

```
MESA: error: pan_nir_dump: write dump failed: path=<文件> stage=<阶段> errno=<errno> suppressed=<此前没写出的失败次数>
```

- `write dump failed` 是写转储文件失败，`append index failed` 是追加 `index.txt` 失败。
- 同一步骤、同一 `errno` 只写第一次，之后只计数；计数在下一条不同原因的日志的 `suppressed` 里写出。
- `errno=2` 通常是目录的上级不存在，`errno=13` 是没有写权限。

代码在 mesa 的 `src/panfrost/compiler/pan_nir_dump.c`：`pan_nir_dump_serialize` 与 `pan_nir_dump_save` 写入，`pan_nir_dump_read` 与 `pan_nir_dump_deserialize` 读入，`pan_nir_dump_replay` 读入后重编并算散列；写入与读入共用头文件里的一张字段表 `PAN_NIR_DUMP_FIELDS`。读入被拒绝的原因见下一节。

## 溢出的细分统计

寄存器不够时 Mali 编译器把值存进线程栈（存，编译统计里的"溢出"），用到时再读回（取，"填充"）。存与取有两个来源：寄存器分配之前在 SSA 形式上做的预溢出（`bi_spill_ssa`），与分配失败后一轮溢出一个值的逐次溢出（`bi_spill_register`）。编译器对架构 6 及以上的每个着色器记下面一组计数，另记走进逐次溢出的着色器按几种做法取优的三项（`passes`、`chosen_config`、`default_cost`）；架构 5 及以下不记。

读出的途径有两条，各项的名字与次序相同：

- `BIFROST_MESA_DEBUG=statsfull`：每个着色器的统计段里，`Spills/fills:` 一行之后多一行 `Spill detail:`。`shaderdb` 的输出没有这一行。
- 重放工具 `pan_nir_replay` 的 CSV：`file` 之后的各列。

`statsfull` 的这一行与它前后的行，取自单测里迫使溢出的着色器：

```
Spills/fills:      156/120
Spill detail:      demand=83 ssa_spills=72 ssa_fills=56 remats=0 lcra_spills=84 lcra_fills=48 lcra_rounds=43 ra32_ok=0 spills_d0=85 spills_d1=71 spills_d2=0 fills_d0=31 fills_d1=73 fills_d2=0 dead_fills=16 phi_stores=26 phi_loads=26 cost_ssa=1870 cost_lcra=2170 cost_phi=1040 cost_tls=0 lcra_refills=4 loop_entry_spilled=26 passes=5 chosen_config=1 default_cost=5390
Stack size:        480 bytes
```

| 项 | 含义 |
|---|---|
| `demand` | 预溢出之前估出的寄存器需求。大于 64 时才做预溢出。设了 `BIFROST_MESA_DEBUG=nossara`（不做预溢出）时不估，为 0 |
| `ssa_spills`、`ssa_fills` | 预溢出插入、留在生成的代码里的存、取 |
| `remats` | 预溢出里不取回、改为到场重算的次数。重算不访问线程栈，不计入溢出与填充 |
| `lcra_spills`、`lcra_fills` | 逐次溢出插入的存、取 |
| `lcra_rounds` | 逐次溢出的轮数，每轮溢出一个值 |
| `ra32_ok` | 只用 32 个寄存器的那次试分配是否成功，1 或 0。为 0 时用 64 个寄存器，线程数减半 |
| `spills_d0`、`spills_d1`、`spills_d2` | 存按所在块的循环深度分三档：不在循环里、一层循环里、两层及以上 |
| `fills_d0`、`fills_d1`、`fills_d2` | 取按同样三档 |
| `dead_fills` | 预溢出插入的取里，取回的值没有人用、之后被当作死代码删掉的条数。它们计入填充次数，但不在生成的代码里，也不计入溢出代价 |
| `phi_stores`、`phi_loads` | 预溢出把 phi 放进线程栈后为它插入的存、取。它们不计入溢出与填充次数，但计入溢出代价 |
| `cost_ssa`、`cost_lcra`、`cost_phi` | 溢出代价里预溢出、逐次溢出、phi 的存取各占多少 |
| `cost_tls` | 溢出代价里着色器自身的线程栈访存占多少，这部分不是溢出 |
| `lcra_refills` | 逐次溢出的取里，同一个块中前面已经取过同一个值、其间没有再写它的次数 |
| `loop_entry_spilled` | 预溢出在循环头入口处，循环里用到却不在寄存器里的值的个数，各循环相加：寄存器不够收的，加上收了只多出访存、因而被排除的 |
| `passes` | 调度与寄存器分配按几种做法编了几遍。按缺省的做法编时没有走进逐次溢出为 1；走进了时是做法的种数（缺省的调试选项下 5 种），含排出的程序与前面一遍相同而不再分配的、溢出代价超过已有最好的一遍而中途放弃的。设了 `nossara`、`spill` 或 `nopsched` 时，与缺省的做法实际相同的几种不编，种数少于 5。做法的清单与取优的规则见[计算性能修复的设计](../perf-fixes/design.md)的"走进逐次溢出的着色器按几种做法各编一遍" |
| `chosen_config` | 留下的是第几种做法，0 是缺省。下标与 `bifrost_compile.c` 的 `bi_alloc_configs` 相同：1 预溢出压到 56 个寄存器，2 压力调度先比超出 64 的部分，3 循环计数调度只移计数，4 压力调度的读一律串成链 |
| `default_cost` | 按缺省的做法编的那一遍的溢出代价。只编一遍时等于溢出代价；编了几遍时，留下的一遍线程数更多，或线程数相同而溢出代价不高于它 |

溢出代价是每条线程栈访存计 `10 × (循环深度 + 1)` 的总和。各项之间恒有：

- `ssa_spills + lcra_spills` = `spills_d0 + spills_d1 + spills_d2` = 溢出次数。
- `ssa_fills + lcra_fills + dead_fills` = `fills_d0 + fills_d1 + fills_d2 + dead_fills` = 填充次数。
- `cost_ssa + cost_lcra + cost_phi + cost_tls` = 溢出代价。

编译器在带断言的构建里核对这三条，单测 `pan_nir_replay` 也核对。各项用来判断什么，见[计算性能修复的设计](../perf-fixes/design.md)的"溢出的细分统计"。

顶点着色器分成位置与变量两个变体时，`statsfull` 每个变体各有一行；CSV 只写第一个变体的。用 nir_builder 造的着色器（单测的样本）被编译器当作内部着色器，`statsfull` 要另加 `internal` 才输出：`BIFROST_MESA_DEBUG=statsfull,internal`。

## 重放工具 pan_nir_replay

`pan_nir_replay` 在电脑上重编转储文件，核对重编出的二进制的散列与文件名相同，并输出每个着色器的编译统计。它与 mesa 的 x64 单测一起构建，产物是构建目录下的 `src\panfrost\compiler\pan_nir_replay.exe`。运行步骤与判读见 [testing.md](testing.md) 的"着色器转储与电脑上的重放"。

```
pan_nir_replay [--disasm <目录>] <文件或目录>...
```

- 输入：`.pnir` 文件或目录，个数不限。目录逐层往下找 `.pnir` 文件。全部输入按文件名排序，文件名相同时按路径排序，与命令行上的先后无关。
- `--disasm <目录>`：另把每个着色器重编出的二进制反汇编成 `<目录>\<文件名里的散列>.txt`。
- 环境变量 `BIFROST_MESA_DEBUG` 仍然生效：加 `spill`、`nossara` 等选项重编，与缺省的结果对照；加 `spillcheck` 时编译器另核对溢出代码，不通过的着色器记成 `CRASHED`。
- 标准输出是 CSV，第一行是表头，其后每个文件一行。按 IDVS 编成位置与 varying 两段的顶点着色器另有第二行，见下表的 `stage` 列。
- 标准错误：被拒绝的文件、让编译器或反汇编器中止的文件各一行，末尾一行汇总。
- 一个文件被拒绝或让编译器中止（断言、非法访存）时，其余文件仍然处理：中止之后工具另起一个进程接着处理后面的文件。中止满 64 次后不再继续。

CSV 的表头：

```
hash,stage,name,status,instrs,loops,spills,fills,spill_cost,registers,threads,bin_size,replay_hash,file,demand,ssa_spills,ssa_fills,remats,lcra_spills,lcra_fills,lcra_rounds,ra32_ok,spills_d0,spills_d1,spills_d2,fills_d0,fills_d1,fills_d2,dead_fills,phi_stores,phi_loads,cost_ssa,cost_lcra,cost_phi,cost_tls,lcra_refills,loop_entry_spilled,passes,chosen_config,default_cost
```

| 列 | 内容 |
|---|---|
| `hash` | 文件名里的散列，即取转储时驱动编出的二进制的散列 |
| `stage` | 着色器阶段，例如 `MESA_SHADER_COMPUTE`。按 IDVS 编成位置与 varying 两段的顶点着色器写两行：`MESA_SHADER_VERTEX` 一行的统计与细分是位置一段的，`vertex.varying` 一行是 varying 一段的；两行的 `hash`、`name`、`status`、`bin_size`、`replay_hash`、`file` 相同。位置与 varying 合在一段编的架构只写一行 |
| `name` | 着色器的名字，没有时是 `-` |
| `status` | `match`：重编的散列与文件名相同；`MISMATCH`：不同；`REJECTED`：文件被拒绝；`CRASHED`：编译器中止。后两种只有 `hash`、`status`、`file` 三列有值 |
| `instrs`、`loops`、`spills`、`fills`、`spill_cost`、`registers`、`threads` | 重编得到的指令数、循环数、溢出次数、填充次数、溢出代价、用到的寄存器数、线程数，与 `index.txt` 第 5 列的同名项含义相同。架构 5 及以下没有溢出代价，该列为空 |
| `bin_size`、`replay_hash` | 重编出的二进制的字节数与散列。`MISMATCH` 时 `replay_hash` 与 `hash` 不同 |
| `file` | 文件路径 |
| `demand` 及其后 25 列 | 溢出按来源与循环深度的细分，以及取优编了几遍、留下的是哪一种做法、缺省一遍的溢出代价（超过 4294967295 时记 4294967295），各列的含义见上面"溢出的细分统计"。架构 5 及以下、被拒绝与中止的文件，这些列为空 |

汇总行与退出码：

```
pan_nir_replay: total=20 match=20 mismatch=0 rejected=0 crashed=0
```

| 退出码 | 含义 |
|---|---|
| 0 | 全部 `match` |
| 1 | 有 `MISMATCH` 或被拒绝的文件，或有目录列不出来 |
| 2 | 命令行有误，或输入里没有 `.pnir` 文件 |
| 3 | 编译器或反汇编器中止过 |

被拒绝的文件在标准错误各有一行，写出文件、字段与取值：

```
pan_nir_replay: rejected: file=<文件> <原因>
```

| 原因（原文） | 含义 |
|---|---|
| `bad file name: name=<文件名>, expected 16 hex digits and .pnir` | 文件名不是 16 位十六进制散列加 `.pnir`，没有可比对的散列 |
| `cannot read: errno=<errno>` | 文件读不出来 |
| `truncated: size=<字节数>, header needs at least 8` | 文件不足 8 字节（魔数与版本两个字；其后还有 `pointer_bytes` 与指纹三个字，文件够 8 字节而不够读完头部时报下面的 `truncated or trailing bytes`） |
| `bad magic: magic=0x<值>, expected 0x52494e50` | 魔数不符，不是转储文件 |
| `unsupported version: version=<值>, this build has 4 (dump it again with a matching driver or tool)` | 版本不符，文件是另一版驱动写的（例如没有指纹的版本 3），要用当前的驱动或工具重新取 |
| `pointer size mismatch: pointer_bytes=<值>, this build has <字节数> (...)` | 写转储的进程与重放工具的指针字节数不同，例如在 x86 构建的重放工具上重放开发板上取的转储；改用 x64 构建的重放工具 |
| `NIR table mismatch: file has opcodes=<值> intrinsics=<值> table_hash=0x<值>, this build has opcodes=<值> intrinsics=<值> table_hash=0x<值> (dump it again with a build of the same mesa source)` | 写转储的构建与重放工具的 NIR 指令表指纹不同，NIR 一段按本构建读不回来；用与重放工具同一份 mesa 源码的构建重新取 |
| `unknown arch: gpu_id=0x<值>, arch=<架构>` | `gpu_id` 对应的架构没有编译器 |
| `fau_consts.max_amount out of range: max_amount=<值>, limit 128` | 常量缓冲的字数超过上限 |
| `truncated: def_index_words=<值>, bytes left=<字节数>, file size=<字节数>` | SSA 编号表的字数超过文件剩余的长度 |
| `truncated or trailing bytes: nir_size=<值>, bytes left=<字节数>, file size=<字节数>` | 文件被截断，或末尾有多余的字节 |
| `SSA index table does not fit the NIR: table count=<值>, defs in NIR=<个数>, table words=<字数>` | SSA 编号表与 NIR 里 SSA 值的个数不符 |
| `SSA index out of range: index=<值>, ssa_alloc=<值>` | SSA 编号表里的编号不小于 `ssa_alloc` |

中止的文件在标准错误各有一行，前一行是编译器自己的断言原文：

```
pan_nir_replay: compiler crashed: file=<文件> signal=<信号>
pan_nir_replay: disassembler crashed: file=<文件> signal=<信号>
```

- `compiler crashed`：这个文件在 CSV 里是 `CRASHED`。NIR 一段的内容损坏时也是这一行：`nir_deserialize` 不核对内容。
- `disassembler crashed`：这个文件已经编完，CSV 行仍然写出，只是没有反汇编。架构 6、7 的反汇编器遇到带循环的着色器会断言；本板是架构 10，不受影响。

## 转储工具 panvk_spv_to_pnir

`panvk_spv_to_pnir` 在电脑上把计算着色器的 SPIR-V 编成着色器转储，不需要开发板与 GPU。它与 mesa 的 x64 单测一起构建，产物是构建目录下的 `src\panfrost\vulkan\panvk_spv_to_pnir.exe`。电脑上造的转储语料见 [testing.md](testing.md) 的"在电脑上从着色器源码造转储语料"。

```
panvk_spv_to_pnir --out <目录> [--gpu-id <十六进制>] [--gpu-variant <十六进制>] [--shader-present <十六进制>] <旁注>...
panvk_spv_to_pnir --device-info [--gpu-id <十六进制>] [--gpu-variant <十六进制>] [--shader-present <十六进制>]
```

- 三个 GPU 参数的缺省值是本板的取值：`gpu_id` `0xa8670005`、`shader_present` `0x50005`（开发板实测），`gpu_variant` 0（型号表里 Mali-G610 一行的取值 `[参考: src/panfrost/model/pan_model.c]`）。`shader_present` 要与板上相同：预处理按它的最高位把核号上限写成常数。
- 每份旁注描述一个计算管线，个数不限。一个进程里依次编，某一份被拒绝时其余的仍然编。
- `<目录>` 须已存在。

编译走驱动建计算管线的同一条路径，工具里没有另写的降低步骤：

1. 建一组离线设备对象（`panvk_offline.c`）：物理设备支持的扩展、特性与属性由驱动建物理设备时用的同一组函数按 GPU 参数填，逻辑设备已启用的特性按旁注打开。
2. 运行时的 `vk_pipeline_shader_stage_to_nir`：SPIR-V 转成 NIR，折入 specialization 常量，定子组大小。
3. 驱动的预处理 `panvk_preprocess_nir`，之后 NIR 序列化再读回。运行时把预处理过的 NIR 存进管线缓存对象，编译时取出的是读回的一份。
4. 驱动的 `CreateDescriptorSetLayout` 按旁注的绑定建描述符集布局。
5. 驱动的 `panvk_per_arch(compile_shader_variants)`：描述符降低、推常量重排，直到编译入口 `pan_shader_compile`。驱动自己编译着色器时调的也是这个函数，之后再把二进制上传到设备内存；工具不上传。
6. 转储由编译入口写出：工具启动时把环境变量 `PAN_NIR_DUMP_DIR` 设成 `<目录>`，与板上写转储的是同一段代码。

输出：

- `<目录>\<散列>.pnir` 与 `<目录>\index.txt`，格式见上面的"着色器转储"。`index.txt` 的名字一列是旁注里的管线名。
- `<目录>\pipelines.txt`：每个编成的管线追加一行 `<散列> <二进制字节数> <管线名>`。几个管线编出相同的二进制时共用一个 `.pnir` 文件，`index.txt` 只有先编的一行，`pipelines.txt` 各有一行。
- 标准输出：与 `pipelines.txt` 相同的行。
- 标准错误：被拒绝的旁注各一行；另有驱动的信息行（以 `MESA:` 开头）与 SPIR-V 的告警。

旁注是文本文件，每行一项，`#` 开头的行是注释：

| 行 | 含义 | 缺省 |
|---|---|---|
| `name <管线名>` | 管线名，不含空白。写进 `index.txt`、`pipelines.txt` 与转储里的 NIR | 必须有 |
| `spv <文件>` | SPIR-V 文件，相对路径按旁注所在的目录解析 | 必须有 |
| `entry <入口点>` | 入口点的名字 | `main` |
| `spec <常量号> <值>` | 一个 specialization 常量，值是 32 位无符号数；浮点常量写它的位模式。可以有多行，至多 64 行 | 着色器里的缺省值 |
| `subgroup <个数>` | `requiredSubgroupSize`，2 的幂，至多 128；0 表示不指定 | 不指定 |
| `full_subgroups <0\|1>` | 阶段标志 `REQUIRE_FULL_SUBGROUPS` | 0 |
| `varying_subgroups <0\|1>` | 阶段标志 `ALLOW_VARYING_SUBGROUP_SIZE` | 0 |
| `buffers <集号> <个数>` | 这个集里绑定号 0 到 `个数 - 1` 各是一个存储缓冲 | 见表下 |
| `binding <集号> <绑定号> <类型> <个数>` | 一个绑定。类型是 `ssbo`、`ubo`、`sampler`、`texture`、`combined`、`image` 之一。集号至多 3，绑定合计至多 64 个 | 见表下 |
| `robust <storage\|uniform> <取值>` | 管线级的健壮性（`VkPipelineRobustnessCreateInfoEXT`）。取值是 `default`、`disabled`、`robust`、`robust2` 之一 | 不带这个结构 |
| `feature <特性名> <0\|1>` | 逻辑设备已启用的特性。只收影响计算着色器编译的五个：`nullDescriptor`、`robustBufferAccess`、`robustBufferAccess2`、`robustImageAccess`、`robustImageAccess2` | 全部为 0 |

旁注里没有 `buffers` 与 `binding` 行时，绑定按 SPIR-V 声明的资源变量取（存储缓冲、uniform 缓冲、存储图像、采样器与纹理），与应用按着色器反射建布局时得到的相同。应用的布局比着色器声明的多时（例如全设备共用一个布局），旁注要写出全部绑定：未用到的绑定也占描述符表的位置，位置进二进制。

| 退出码 | 含义 |
|---|---|
| 0 | 全部旁注都编成了 |
| 1 | 有旁注被拒绝，或启动时参数被拒绝 |
| 2 | 命令行有误 |
| 其他 | 编译器在某个着色器上中止（断言、非法访存）。标准错误的末行是断言原文；这个进程里排在它后面的旁注没有处理 |

被拒绝的旁注在标准错误各有一行，写出旁注、字段与取值：

```
panvk_spv_to_pnir: rejected: note=<旁注> <原因>
```

| 原因（原文） | 含义 |
|---|---|
| `cannot open note: errno=<errno>` | 旁注读不出来 |
| `line=<行号> cannot parse "<该行>"` | 这一行不是上表里的任何一项，或缺参数 |
| `line=<行号> subgroup=<值>, expected 0 or a power of two up to 128` | 子组大小不合规 |
| `line=<行号> binding type=<类型> count=<个数> not accepted` | 绑定的类型不认识，或个数为 0 |
| `line=<行号> set=<集号>, limit is 3` | 集号超过上限 |
| `line=<行号> set=<集号> binding=<绑定号> given twice` | 同一个绑定写了两次 |
| `line=<行号> more than 64 bindings`、`line=<行号> more than 64 spec lines` | 绑定或常量的个数超过上限 |
| `line=<行号> robust behavior=<取值> unknown`、`line=<行号> robust target=<对象> unknown` | 健壮性一行的取值或对象不认识 |
| `line=<行号> feature=<特性名> does not affect compute shader compilation or is unknown` | 特性名不在上表的五个之内 |
| `line=0 no name line`、`line=0 no spv line` | 缺必须有的一行 |
| `cannot open spv=<路径> errno=<errno>` | SPIR-V 文件读不出来 |
| `line=<行号> spv path too long` | 旁注的目录加 SPIR-V 的文件名超过 1023 个字符 |
| `spv=<路径> size=<字节数>, expected a multiple of 4 and at least 20` | SPIR-V 文件的长度不对 |
| `short read on spv=<路径>` | SPIR-V 文件没有读全 |
| `spv=<路径> magic=0x<值>, expected 0x07230203` | 不是 SPIR-V 文件 |
| `spirv to nir failed: spv=<路径> VkResult=<值>` | 驱动不接受这份 SPIR-V，多数是用到了本板不支持的能力；前面有 SPIR-V 解析器写的原因 |
| `bindings declared by spv=<路径>: <原因>` | 按 SPIR-V 取绑定时超过了集号或个数的上限 |
| `descriptor set layout failed: VkResult=<值>` | 驱动不接受这组绑定 |
| `compile failed: VkResult=<值>` | 驱动的编译函数返回了错误 |

启动时被拒绝的写 `panvk_spv_to_pnir: rejected: <原因>`：`gpu_id=0x<值> is arch <架构>, this build is arch 10`（工具只编了架构 10 一份）、`no model for gpu_id=0x<值> gpu_variant=0x<值> in the model table`、`shader_present=0`、`cannot append to <路径>: errno=<errno>`（`<目录>` 不存在或不可写）。

`--device-info` 不编译，只在标准输出写驱动对这个 GPU 上报的内容，每行"类别 名字 值"：

```
gpu_id 0xa8670005
feature robustBufferAccess 1
property subgroupSize 16
extension VK_KHR_shader_float16_int8 1
```

- `feature`：物理设备支持的特性，17 项，表在工具源码的 `DEVICE_INFO_FEATURES`。
- `property`：物理设备的属性，13 项，表在 `DEVICE_INFO_PROPERTIES`，取值按无符号十进制数写。
- `extension`：支持的设备扩展与它的版本号，全部列出。

应用按这些值选着色器变体、定常量、拼着色器的前导宏；造语料时读这份输出，不另记一份驱动的取值。
