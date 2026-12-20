# Mali 编译器的测试

- 文档号：`UMC-CC-COMP`。

本文件列出本模块的单测与重放工具：组名、源码、覆盖什么、怎样运行。各项改动的做法见 [README.md](README.md) 的"本项目改了什么"。

## 运行

单测都在 mesa 的 `panfrost` 套件里，用 C 编写，Windows（x64 测试档）与 Linux 上都编。随 x64 测试档一起构建并运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -BuildDir mesa\build\<构建目录>
```

结果看 meson 的测试汇总：本模块各组都是 `OK`。单独运行时可执行文件在 `mesa\build\<构建目录>\src\panfrost\compiler\`，各程序末行写 `all checks passed`（或 `RESULT pass`），失败时写 `FAIL <文件>:<行>:` 开头的行，退出码非 0。

上游的两组 C++ 测试（`bifrost/test`、`bifrost/valhall/test`）在 Windows 上不编，原因见 [design.md](design.md) 的"Windows 上不编的测试"。

## 单测

| 组名 | 源码（相对 `src/panfrost/compiler/`） | 覆盖什么 |
|---|---|---|
| `bifrost_shuffle` | `bifrost/test/test-shuffle-clper.c` | Valhall 上 shuffle 编成 `CLPER`：常数、`lane ^ c`、簇内取数与其他下标四种形态，16 位与 32 位、标量与向量，子组 16 与子组 8（照旧降级）；另核 `shuffle_xor(x, c)` 与 `shuffle(x, lane ^ c)` 编出的二进制逐字节相同（v10、v9，c 取 3 与 19） |
| `bifrost_16bit_tex_image` | `bifrost/test/test-16bit-tex-image.c` | 纹理与图像结果的 16 位折叠；另核 Valhall 的采样器偏置（见下文） |
| `bifrost_iterator_schedule` | `bifrost/test/test-iterator-schedule.c` | 循环计数调度：只移纯运算，访存与有副作用的指令不移；"只移计数"的做法下累加器的乘加留在原位 |
| `bifrost_pressure_schedule` | `bifrost/test/test-pressure-schedule.c` | 压力调度的访存依赖：写依赖它之前的每一条读，读与读可交换，原子读与易变读保持次序 |
| `bifrost_out_of_ssa` | `bifrost/test/test-out-of-ssa.c` | 出 SSA：phi 的块内替换停在取回处与 phi 寄存器被改写处；目的在线程栈里的 phi 在边上取后即存（互为源、成环、同块链、常量源、寄存器源、同一处、前驱有两个后继）；溢出自检能查出错误的拷贝次序 |
| `bifrost_liveness_state` | `bifrost/test/test-liveness-state.c` | 编译结果与活跃性标注无关：IR 验证留下的 `kill_ssa`、`ssa_max_live` 不影响其后的各步 |
| `bifrost_spill_ssa` | `bifrost/test/test-spill-ssa.c` | SSA 预溢出：宽值整体存取、`bi_repair_ssa` 的起名与汇合、线程栈段合用、循环头的入口集合；被放进线程栈的 phi 只占一个字（不记宽度，出 SSA 的拷贝都是 32 位） |
| `bifrost_lower_split_64bit` | `bifrost/test/test-lower-split-64bit.c` | SSA 预溢出之后再跑一遍的 `va_lower_split_64bit`：写出指令表只记 SSA 值，目的在线程栈里的 phi 不进表。三例：没有这种 phi 时两半来自同一条 `SPLIT` 不降级、来自两条加法降级；phi 的字节偏移等于地址一半的 SSA 编号时不把那一半的 `SPLIT` 盖掉，`LOAD` 不多降级；表长与字节偏移取开发板上出错的 `vkray` 片元段（`rq.frag`）在电脑上离线编译时的值，表长 1213，偏移 1252、1256、1260、1264，外加一个 2^28 的偏移，phi 原样留下、`LOAD` 照常降级。把这种 phi 记进表的写法在第三例越界写入、进程访问违例 |
| `pan_nir_replay`、`pan_nir_replay_nossara` | `bifrost/test/test-nir-replay.c` | 着色器转储的写入、读回与重放；溢出的细分统计的恒等式、选溢出对象的规则、取优；改坏的转储被拒绝（含指针字节数不符、NIR 指令表指纹与本构建不符）；版本 3 的转储（没有 NIR 指令表指纹）按版本被拒绝；`pan_nir_replay` 工具的输出与退出码，含 IDVS 顶点着色器的 `vertex.varying` 一行；IR 验证开与关编出的二进制相同。源码树里的三份转储由电脑上 x64 构建的 `panvk_spv_to_pnir` 写出（NIR 指令表变了之后的重写步骤见[板上基准与对照](../../../compute/ai-inference/bench/testing.md)的"单测"一节），x86 构建里按"指针字节数不同"被拒绝，重编的各项跳过并各写一行原因。`nossara` 一组在关掉 SSA 预溢出时运行同一程序 |

多视口一组 pass（`pan_nir_lower_viewport_index.c`）的单测在 Vulkan 驱动的 `panvk_viewport_array` 一组（`src/panfrost/vulkan/tests/panvk_viewport_array_test.c`），用例见 Vulkan [视口与裁剪的测试](../../../vulkan/raster/viewports/testing.md)：视口号写在位置之后、来自 `load_ssbo` 或分支时两条视口读都换成按号取，NIR 通过校验。

梯度采样的采样器偏置（做法见 [design.md](design.md) 的"梯度采样的采样器偏置"）由 `bifrost_16bit_tex_image` 一组在电脑上核对。用例用 `nir_builder` 建计算程序，编译后以详细模式反汇编，从每条 `TEX_GRADIENT` 前打出的指令字取位 13（`lod_bias_disable`）。反汇编文本把位 13 与位 14 都打成 `.lod_mode`，两者无法区分，因此不按文本判定。

| 用例 | 输入 | 期望 |
|---|---|---|
| `v10 txd`、`v9 txd` | 2D `txd`，梯度 `ddx = (1/64, 0)`、`ddy = (0, 1/64)`（开发板上 `sm68_cmp_sampler_bias` 一项的梯度） | 一条 `TEX_SINGLE`（32 位结果）与一条 `TEX_GRADIENT`，`TEX_GRADIENT` 的位 13 为 0 |
| `v10 lod query` | 2D `nir_texop_lod`，两个分量都写出 | 两条 `TEX_GRADIENT`，位 13 都为 0 |

`v10 txd` 与 `v9 txd` 曾在旧编译器上各报一行 `FAIL ...: 1 TEX_GRADIENT with lod_bias_disable, want 0`，`v10 lod query` 通过。板上的核对是 D3D12 探针 `-sm6` 的 `sm68_cmp_sampler_bias` 与 `sm66_calc_lod`，见 [SM 6.6～6.8 的测试](../../../d3d12/sm6/sm66-68/testing.md)。

各组用例的逐条说明与读数见[板上基准与对照的测试](../../../compute/ai-inference/bench/testing.md)。

## 重放工具 pan_nir_replay

`src\panfrost\compiler\pan_nir_replay.exe <文件或目录>...` 重编驱动用 `PAN_NIR_DUMP_DIR` 写出的 `.pnir` 转储，核对散列，并把编译统计写成 CSV。用法、CSV 各列与拒绝原因见[板上基准与对照](../../../compute/ai-inference/bench/reference.md)的"重放工具 pan_nir_replay"。

改编译器之后在语料上重放两遍：缺省一遍与 `BIFROST_MESA_DEBUG=spill` 一遍。判据：每行 `match`（编译器有意改变生成的代码时，变化的散列逐个说明），`spill` 一遍全部编得完。改寄存器分配与溢出的代码时另加 `spillcheck` 重放，不应有 `CRASHED`。
