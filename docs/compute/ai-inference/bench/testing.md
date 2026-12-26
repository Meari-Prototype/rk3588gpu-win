# 板上基准与对照的测试

- 文档号：`CMP-AI-BENCH`。

本文件写 vkperf 的运行步骤与结果、两个系统的对照、着色器转储与电脑上的重放、单测与验证记录。

## 在开发板上用指定的 Vulkan 驱动运行

- 应用缺省加载驱动库里的旧驱动。要用 `C:\rock5t\gpu\vulkan\` 里的驱动，同时需要两个条件：设 `VK_DRIVER_FILES=C:\rock5t\gpu\vulkan\panfrost_icd.aarch64.json`；进程以 Medium 完整性运行。（开发板实测）
- 当 SSH 会话是 High 完整性时，Vulkan 加载器忽略 `VK_DRIVER_FILES`。从 SSH 会话运行时，先复制当前令牌并降到 Medium 完整性，再用它启动程序并等待结束。
- 设 `VK_LOADER_DEBUG=driver` 时，标准错误里有 `Using "Mali-G610 MC4" with driver: "C:\rock5t\gpu\vulkan\vulkan_panfrost.dll"`，据此确认加载的是新驱动。
- 不安装也能试驱动：把 `vulkan_panfrost.dll` 放进任意目录，写一份 `library_path` 指向它的 ICD 清单，`VK_DRIVER_FILES` 指向这份清单即可。已安装的驱动不动，可以作为对照。

> 注意：cmd 把逗号当成参数分隔符。经批处理为 `vkperf -t` 传测试列表时用加号，例如 `-t probe+subgroup`。

## vkperf

`mesa/tests/vkperf/` 是测量 GPU 原始能力的 Vulkan 小程序。Windows 版由 `mesa/tests/build-tests.ps1` 与其他测试程序一起编译，ARM64 版在 `mesa/tests/out/arm64/vkperf.exe`。Linux 版用同目录的 `build-linux.sh` 在开发板的 Armbian 上编译。每个测量值输出一行 `RESULT`，各测试项的含义见 [reference.md](reference.md)。

开发板 Windows 上的步骤：

1. 编译测试程序：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch arm64
   ```

   结果：输出 `== vkperf (arm64)` 与 `AA64 machine (ARM64)`，退出码 0。

2. 复制 `vkperf.exe` 到开发板上任一目录。

3. 在开发板上运行，输出存到文件：

   ```
   vkperf.exe > vkperf.out.txt
   ```

   结果：`vkperf.out.txt` 末行是 `RESULT summary pass=47 fail=0 device="Mali-G610 MC4"`，全程约 20 秒。要用未安装的驱动时，按上一节设 `VK_DRIVER_FILES` 并以 Medium 完整性运行。

开发板 Armbian 上的步骤：

1. 复制源码目录到开发板：

   ```
   scp -r mesa/tests/vkperf <开发板 Armbian>:/root/
   ```

2. 在开发板上编译：

   ```
   ssh <开发板 Armbian> "sh /root/vkperf/build-linux.sh"
   ```

   结果：末行是 `build-linux.sh: built /root/vkperf/vkperf`，退出码 0。

3. 运行，输出存到电脑：

   ```
   ssh <开发板 Armbian> "/root/vkperf/vkperf" > vkperf.out.txt
   ```

   结果：首行含 `Linux ARM64 build`；末行是 `RESULT summary pass=<p> fail=0 device="<名字>"`，退出码 0。

- 编译只需要 C 编译器与 `libvulkan-dev` 的头文件，头文件要 Vulkan 1.3 或更新。程序不链接 `libvulkan`，运行时 `dlopen("libvulkan.so.1")`，这个库来自 `libvulkan1`。开发板上装有 `gcc` 15.2 与 `libvulkan-dev` 1.4.341。
- Armbian 上 vkperf 是 44 项，Windows 是 47 项：Linux 报两种内存类型，Windows 报三种，带宽测试每种内存类型 3 项。
- 加载器无法打开时，vkperf 输出 `ERROR: dlopen(libvulkan.so.1) failed: <dlerror 的原文>`，退出码 2。
- 不需要设 `VK_DRIVER_FILES`：不指定 `-d` 时，vkperf 选名字含 `Mali` 的第一个设备，即使安装了 lavapipe 也不会选到它。

> 注意：Windows 的结果在 GPU 594 MHz 下测得，Armbian 缺省按负载在 200～1000 MHz 之间调频。对照算力前，把 devfreq 节点 `/sys/class/devfreq/fb000000.gpu-panthor` 的 `max_freq` 与 `min_freq` 都写成 `600000000`，测完写回原值。

- 固定频率后，GPU 空闲时 `cur_freq` 仍读出 200 MHz，计算时是 600 MHz。程序退出后读到 200 MHz 不说明频率没固定住，以运行期间的采样为准（运行时每秒读一次 `cur_freq`）。

电脑上检查 Linux 版能否编译：WSL 的 Ubuntu 24.04 装有 `gcc-aarch64-linux-gnu`，没有 `libvulkan-dev`，头文件改用 mesa 源码树里的那份。在 PowerShell 里运行：

```
wsl -d Ubuntu-24.04 -- aarch64-linux-gnu-gcc -O2 -Wall -Wextra -Werror -I <仓库 WSL 路径>/mesa/src/mesa-26.0.8/include -o /tmp/vkperf <仓库 WSL 路径>/mesa/tests/vkperf/vkperf.c -ldl
```

结果：没有输出，退出码 0。

- `-I` 与目录之间要留空格：PowerShell 会把以 `-` 开头、含 `.` 的参数在点处拆成两个。
- 不要在 Git Bash 里运行：Git Bash 会把 `/tmp/vkperf` 这类参数改写成 Windows 路径。

## 逐着色器耗时与通用 shuffle 的取法

### 前 10 名着色器

驱动在程序退出时先写 1 行 `dispatch split totals`，再按 GPU 时间写最多 10 行前 10 名（字段与开关见 [性能修复的设计](../perf-fixes/design.md) 的"逐着色器耗时：按着色器散列的前 10 名"）：

```
MESA: info: panvk: dispatch split totals: dispatches=70294 split=47502 pieces=207670 cuts=206766 below_wave=13478 capped=24235 indirect=0 secondary=0 measured=230462 rates=230462 measure_skipped=0
MESA: info: panvk: dispatch split top: rank=1 bin=... dispatches=... inv=... gpu_us=...
```

取法：应用（例如 `benchncnn`、`llama-bench`）的标准错误就带这两行，不需要另设开关。要看某一个模型的时间花在哪里，就单独运行那一个模型。

判据：至少有 `rank=1` 一行；名次前几的 `gpu_us` 之和与这次运行的 GPU 时间同量级。`gpu_us` 是实测的累计值，不拆成"每次多少"：要看单次时间用同一着色器的 `dispatch rate learned` 行，或把 `gpu_us` 除以 `dispatches`。

### 通用 shuffle

下标逐车道不同的通用 `subgroupShuffle`（例如 ncnn 的 `gemm_sg`）在 Valhall 上编成 `CLPER` 加立即数车道号，不再降成"每轮只服务一个车道"的循环；编译器里没有对应的开关。按值核对用 `vkperf` 的 `subgroup` 三条 32 位用例，按 CPU 算的期望值逐车道比对。这三条是通用 shuffle 的唯一按值核对：`benchncnn` 一类的基准只报时间、不比对结果。

| 用例 | 下标 | 模式 |
|---|---|---|
| `shuffleReverse` | `subgroup_size - 1 - lane` | 反序 |
| `shuffleRotate` | `(lane + 5) % subgroup_size` | 循环移位 5 个车道 |
| `shuffleRepeat` | `lane / 2` | 相邻两车道取同一车道 |

运行 `vkperf -t subgroup`，每条用例一行：

```
RESULT subgroup shuffleReverse threads=1024 subgroup_size=<n> mismatches=0 PASS
RESULT subgroup shuffleRotate threads=1024 subgroup_size=<n> mismatches=0 PASS
RESULT subgroup shuffleRepeat threads=1024 subgroup_size=<n> mismatches=0 PASS
```

不符时先打最多 8 行明细，写出车道号、实际值与期望值；`mismatches` 是这条用例全部不符的车道数：

```
INFO: subgroup mismatch thread 0 (subgroup 0 lane 0) shuffleRepeat got 2 want 1
```

改编译器里与 shuffle 有关的部分后运行一次，三条都 `PASS` 才算结果无误。

## 着色器转储与电脑上的重放

把开发板上编译过的着色器存成文件，取回电脑后用 `pan_nir_replay` 原样重编：不上板就能看每个着色器的编译统计，改编译器前后也能在同一批着色器上逐个对照。文件格式、工具的全部输出与拒绝原因见 [reference.md](reference.md) 的"着色器转储"与"重放工具 pan_nir_replay"。

### 在开发板上取转储

1. 在开发板上建一个新的空目录，上级目录须已存在，运行测试的进程要能在里面写文件。每次运行用一个新目录。
2. 运行测试时加两个环境变量：`PAN_NIR_DUMP_DIR=<目录>` 与 `MESA_SHADER_CACHE_DISABLE=true`。磁盘着色器缓存命中时驱动不编译，也就不写转储。
3. 判据：目录里有 `index.txt` 与若干 `<散列>.pnir`，`index.txt` 的行数与 `.pnir` 文件数相同，与这次运行编译的管线数同量级。行数为 0 时先查是否命中了缓存；标准错误里有 `pan_nir_dump: write dump failed` 时按 [reference.md](reference.md) 的"着色器转储"查 `errno`。
4. 文件数可以少于管线数：两个着色器编出相同的二进制时只留先编的一个。
5. 把整个目录取回电脑，例如 `scp -r <开发板>:<目录> <本地目录>`，取回后删除板上的副本。

### 在电脑上从着色器源码造转储语料

不用开发板时，转储可以在电脑上造：从着色器源码生成 SPIR-V，为每个管线写一份旁注，再调 mesa 的 `panvk_spv_to_pnir`，用驱动建计算管线的同一条路径编译，由编译入口写出 `.pnir` 与 `index.txt`。工具的用法、旁注格式与拒绝原因见 [reference.md](reference.md) 的"转储工具 panvk_spv_to_pnir"。

本模块用 llama.cpp `v0.7.0` 与 ncnn `20261020` 的着色器源码造过四个集合，下文与[计算性能修复的设计](../perf-fixes/design.md)里"语料"的读数都取自这批转储。造完后用 `pan_nir_replay` 重放整个语料目录（见下面"在电脑上重放"），应全部 `match`。

四个集合：

| 集合 | 内容 | 转储数 | 管线数 | 跳过数 | 有溢出的转储数 |
|---|---|---|---|---|---|
| `llama` | 读提示词与生成用到的五类管线：`matmul_q4_0_q8_1`、`matmul_quant_f32_f16acc`（带与不带 `_aligned`）各三档，`flash_attn_f32_f16`（带与不带 `_aligned`）48 组常量，`mul_mat_vec_q4_0_q8_1_f32` 与 `mul_mat_vec_q4_0_f32_f32` 各 16 组常量。常量照 llama.cpp 在本板上的取值 | 89 | 89 | 0 | 55 |
| `llama-all` | llama.cpp 的着色器生成器产出的全部 1569 份 SPIR-V，specialization 常量取着色器里的缺省值 | 891 | 1126 | 443 | 80 |
| `ncnn-vit` | `vision_transformer` 里走 `gemm_sg.comp` 的 6 种矩阵乘，常量取自模型的 param 文件 | 6 | 6 | 0 | 6 |
| `ncnn-all` | ncnn 的 309 个 `.comp`，specialization 常量取缺省值 | 273 | 297 | 12 | 2 |

- 合计 1259 个转储，四个集合之间没有相同的二进制；有溢出的 143 个，没有溢出的 1116 个。转储数与管线数只由着色器源码与 PanVK 的降低函数决定；转储的文件名是编译出的二进制的散列，"有溢出的转储数"也随编译器变，表中取值是本仓库现在的编译器造出的语料。编译器改了寄存器分配或调度之后，旧语料重放会出现 `MISMATCH`，用同一批旁注重造即可恢复全部 `match`。
- 管线数多于转储数：几个管线编出相同的二进制时共用一个 `.pnir` 文件。
- 每个集合的目录里另有 `pipelines.txt`（散列、字节数、管线名，每个管线一行）与 `skipped.txt`（被跳过的着色器与原因）。
- 管线名：`llama` 集合里矩阵乘的后缀 `_0`、`_1`、`_2` 是小、中、大三档分块，与 llama.cpp 的管线名相同。一个名字下有多组常量的，名字后面加参数：`flash_attn_f32_f16_aligned.br8.bc32.rs4.flags2` 是分块 8 行 32 列、`row_split` 4、有掩码；`mul_mat_vec_q4_0_q8_1_f32.sg.c1` 是工作组一个子组宽、1 列，`.large` 是四个子组宽。
- `llama-all` 跳过的 443 个里 442 个是给本板没有的扩展准备的变体，llama.cpp 在本板上不会建这些管线：
  - 283 个被驱动拒绝（SPIR-V 用到本板不支持的能力）：混合精度点积 170 个（文件名带 `_dot2`）、协作矩阵 95 个（`_cm1`、`_cm2`）、4 位浮点类型 18 个（`_ocp`）。
  - 159 个协作矩阵的着色器让编译器断言中止：152 个 `should've been lowered`，6 个 `Cannot have this instruction type`（`nir_propagate_invariant.c`），1 个 `wrong vectorization`。
  - 余下 1 个是 `solve_tri_f32`：缺省常量下编译器栈溢出（退出码 `0xC00000FD`）。
- `ncnn-all` 跳过的 12 个：11 个协作矩阵的着色器（文件名带 `_cm`），本板没有这个扩展，对应的代码段不生效，glslang 报变量未声明；`gemm_int8` 在这组前导宏下类型不符。

与板上转储的差别：

| 项 | 板上的转储 | 电脑上造的 |
|---|---|---|
| 写文件的代码 | 编译入口 `pan_shader_compile` | 同一段代码 |
| 从 SPIR-V 到编译入口的步骤 | 运行时与驱动 | 同一组函数，经离线设备调用；工具里没有另写的降低步骤 |
| GPU 参数 | 内核驱动报的 | `gpu_id` `0xa8670005`、`shader_present` `0x50005`（开发板实测），`gpu_variant` 0（型号表的取值） |
| 物理设备的特性与属性 | 驱动按 GPU 参数填 | 同一组函数填。线程数上限等不进编译的属性没有来源，保持 0 |
| 已启用的特性 | 应用建设备时给的 | 按应用源码：llama.cpp 与 ncnn 都把物理设备报的核心特性全部打开，其中只有 `robustBufferAccess` 进计算着色器的编译 |
| 管线的集合 | 运行到的管线，另有驱动内部的着色器 | 按源码枚举的常量组合，比一次运行用到的多；没有驱动内部的着色器 |
| `index.txt` 的名字 | `-`：应用不给着色器模块起名 `[推断]` | 旁注里的管线名。名字不进二进制，散列不受影响 |
| llama.cpp 的 SPIR-V | 构建 llama.cpp 时由它的生成器调 glslc 产出，建管线时再加 16 位浮点的两个执行模式 | 同一个生成器、同一个 glslc，造语料时照 `ggml_vk_create_pipeline_func` 做同样的改写 |
| ncnn 的 SPIR-V | ncnn 用自带的 glslang 在线编译，前导宏含几百个设备宏，工作组大小在编完后改 SPIR-V 的执行模式 | Vulkan SDK 的 glslangValidator；设备宏只定义着色器用到的那些；工作组大小在源码里声明。因此是近似样本 |
| `llama-all`、`ncnn-all` 的常量 | — | 着色器里的缺省值，不是哪一次运行用到的管线；只用作"没有溢出的着色器二进制不变"的样本 |

`llama` 集合与板上等价的依据：开发板上记过四个管线的编译统计（指令数、循环数、溢出与填充、寄存器数、线程数，见[计算性能修复的设计](../perf-fixes/design.md)的编译统计表）。把编译器撤回到取这些统计时的状态（撤掉其后的两处改动：通用 shuffle 与 16 位 shuffle 的 `CLPER` 编法、常量加宽与活跃标记的上游修复）后，电脑上造的转储给出的统计与开发板的逐项相同：

| 管线 | 开发板实测 | 电脑上，编译器撤回到当时 | 电脑上，现在的编译器 |
|---|---|---|---|
| `matmul_q4_0_q8_1_0` | 3594、4、401:482、64、1 | 3594、4、401:482、64、1 | 3579、4、407:460、64、1 |
| `matmul_quant_f32_f16acc_aligned_0` | 4814、—、522:991、64、1 | 4814、1、522:991、64、1 | 4975、1、599:1084、64、1 |
| `flash_attn_f32_f16_aligned`（`.br8.bc32.rs4.flags2`） | 4611、9、78:148、64、1 | 4611、9、78:148、64、1 | 4299、1、78:160、64、1 |
| `mul_mat_vec_q4_0_q8_1_f32`（`.sg.c1`） | 1783、37、0:0、27、2 | 1783、37、0:0、27、2 | 1950、13、0:0、27、2 |

- 这四个管线覆盖了五类里的四类，以及"带越界检查""显式关闭健壮性""指定子组大小"三种建管线的方式。`mul_mat_vec_q4_0_f32_f32` 没有开发板的统计可对。
- 溢出代价不在对照之内：开发板的读数是修复循环深度的统计之前算的，口径不同。
- `flash_attn` 对上的是 32 位累加的 SPIR-V（`flash_attn_f32_f16.spv`）：llama.cpp 给这个算子设了 32 位累加。
- `ncnn-vit` 没有开发板的统计可对。

### 在电脑上重放

工具与 mesa 的 x64 单测一起构建，在 `mesa\build\<构建目录>\src\panfrost\compiler\pan_nir_replay.exe`。输入可以是多个目录，目录逐层往下找：

```
pan_nir_replay.exe <目录 1> <目录 2> > replay.csv
```

标准错误的末行是汇总：

```
pan_nir_replay: total=20 match=20 mismatch=0 rejected=0 crashed=0
```

判读：

| 现象 | 含义 | 处理 |
|---|---|---|
| 退出码 0，`match` 等于 `total` | 每个着色器在电脑上重编出的二进制都与开发板上的逐字节相同，CSV 里的统计就是板上那次编译的统计 | 可以用这批文件作改编译器前后的对照 |
| 有 `MISMATCH` | 电脑上的编译器与取转储的驱动编出的代码不同 | 先核对两边是不是同一个提交、电脑上有没有设 `BIFROST_MESA_DEBUG`。提交相同时是编译器的结果依赖转储没有存的状态，查 CSV 该行的 `bin_size` 与 `index.txt` 第 4 列是否相同，再加 `--disasm` 看两边的反汇编 |
| 有 `rejected` | 文件不是这一版格式或已损坏 | 按标准错误里 `rejected: file=…` 一行的原因处理；`unsupported version` 要用同一版驱动重新取 |
| 有 `crashed`，退出码 3 | 编译器在这个文件上中止 | 标准错误里上一行是断言原文；其余文件的行仍然写出 |

改编译器（寄存器分配、指令选择）前后的对照：

1. 改动之前重放一遍，CSV 存作基线，应全部 `match`。
2. 改动之后用同一批文件再重放一遍。没有受改动影响的着色器仍是 `match`；受影响的是 `MISMATCH`，这时比两份 CSV 里同一 `hash` 的 `instrs`、`spills`、`fills`、`spill_cost`、`registers`、`threads`。
3. 压测溢出代码：`BIFROST_MESA_DEBUG=spill` 下重放同一批文件。预溢出按 16 个寄存器做，用到的寄存器多于 16 个的着色器会是 `MISMATCH`，这是预期的；要看的是每个文件都编得完，汇总行的 `crashed=0`。
4. 要看指令：加 `--disasm <目录>`，每个着色器写一份 `<散列>.txt`。数一个循环每轮的线程栈访存：循环是偏移为负的 `BRANCHZ`（`offset:-N`，以指令为单位，从分支的下一条起算）到它的目标之间的指令，线程栈访存是操作数里有 `thread_local_pointer` 的 `LOAD` 与 `STORE`；更里层的循环另数。溢出代价是静态的口径，循环里的一条访存只计一次，这样数出的每轮条数才对应运行时的访存次数。
5. 核对溢出代码：`BIFROST_MESA_DEBUG=spillcheck` 下重放，可以与 `spill`、`nossara` 连用（`spillcheck,spill`）。编译器在寄存器分配里核对每条指令读到的仍是它原来要读的值，规则见[计算性能修复的设计](../perf-fixes/design.md)的"溢出代码的自检"。它另核对逐次溢出各轮的增量分配：每一轮另从头分配一遍，各块的活跃性、每个结点的约束与亲和寄存器、分配的结果都要相同。它不改变生成的代码，CSV 与不设它时逐行相同；核对不通过的着色器是 `CRASHED`，标准错误里有 `bi_spill_check:` 开头的行，写出阶段、块、指令、第几个源的第几个寄存器、要的值号与实际的值号，增量分配不同时写出第一处不同的块或结点（`bi_spill_check: incremental …`）。改了寄存器分配、出 SSA 或溢出的代码之后，三种模式各重放一遍，汇总行都应是 `crashed=0`。
6. 核对编译结果与 IR 验证无关：`BIFROST_MESA_DEBUG=novalidate` 下重放，可以与 `spill`、`nossara` 连用。调试构建（x64 与 ARM64 两个构建目录都是）在编译的各步之间运行 IR 验证，发布构建不运行；两种情况编出的代码相同，CSV 与不设 `novalidate` 时逐字节相同。不同时是编译器的结果依赖了活跃性分析留下的状态，规则见[计算性能修复的设计](../perf-fixes/design.md)的"编译结果与调试构建无关"。改了编译器在寄存器分配之前的几步之后，三种模式各核一遍。

溢出多的着色器，看 CSV 里 `file` 之后的细分列（各列的定义见 [reference.md](reference.md) 的"溢出的细分统计"）：

| 现象 | 含义 |
|---|---|
| `ra32_ok` 为 0 | 32 个寄存器分配不成，这个着色器的线程数减半 |
| `lcra_rounds` 为 0 | 溢出全部来自 SSA 预溢出，预溢出之后一次分配成功 |
| `lcra_rounds` 不为 0，`cost_lcra` 占 `spill_cost` 的多数 | 预溢出到 64 个寄存器之后仍分配不成，代价主要来自逐次溢出 |
| `spills_d1`、`fills_d1`、`spills_d2`、`fills_d2` 大 | 存与取落在循环里，运行时每一轮都做 |
| `lcra_refills` 接近 `lcra_fills` | 逐次溢出的取多数是同一个块里重复取同一个值 |
| `loop_entry_spilled` 不为 0 | 有值在循环里用到，在循环头却不在寄存器里：寄存器不够收，或收了也要在回边上再取一次而被排除 |
| `cost_phi` 大 | 被放进线程栈的 phi 在边上有拷贝。目的与源合用线程栈里的一段时没有拷贝；`phi_loads` 不为 0 是有 phi 的目的与源同时活着、不能合用 |
| `cost_tls` 不为 0 | 着色器自身用到线程栈，这部分代价不是溢出 |

对照两种溢出来源：同一批文件在缺省与 `BIFROST_MESA_DEBUG=nossara`（不做预溢出，溢出全部来自逐次溢出）下各重放一遍，比 `spill_cost` 与细分列。`nossara` 下有溢出的着色器是 `MISMATCH`，这是预期的。

### 单测

`pan_nir_replay`（mesa 的 `panfrost` 套件，源码 `src/panfrost/compiler/bifrost/test/test-nir-replay.c`）在电脑上核对转储的写入、读回与重放，`gpu_id` 用本板的 `0xa8670005`（开发板实测）：

| 项 | 判据 |
|---|---|
| 简单的计算着色器（`build_simple_shader`） | 存成转储后读回重编，散列与文件名相同，二进制与七项统计与第一次编译相同；溢出为 0 |
| 循环里同时有 80 个以上 32 位值的计算着色器（`build_spill_loop_shader`） | 同上；溢出与填充都不为 0。现在的读数：764 条指令、1 个循环、156 次溢出、120 次填充、溢出代价 5080、64 个寄存器、线程数 1 |
| 溢出的细分统计（`check_spill_detail`），对第二个着色器 | 按来源分的存与取之和、按循环深度分的存与取之和都等于溢出与填充次数（取加上 `dead_fills`）；按来源分的代价之和等于溢出代价；深度 2 及以上一档为 0；`demand` 大于 64；`ra32_ok` 为 0；读回重放得到的细分与第一次编译相同。取优（`passes`、`chosen_config`、`default_cost`）：这个着色器按缺省的做法走进逐次溢出，5 种做法都编过（`passes` 是 5，即 `bifrost_alloc_pass_count()`），留下的一遍溢出代价不高于缺省一遍（现在留下的是预溢出压到 56 的一遍，5390 → 5080）。简单的着色器除 `demand` 与 `ra32_ok` 外各项为 0，`passes` 是 1。现在的读数见[计算性能修复的设计](../perf-fixes/design.md)的"溢出的细分统计" |
| 选溢出对象的规则（`check_spill_choice`），第三个着色器 `replay-spill-cold`（`build_spill_loop_shader` 的第三个参数不为 0）：循环外有 50 个只写一次、读一次的值，循环里有 20 个累加器，累加器的冲突比循环外的值多 | 逐次溢出的轮数不为 0；逐次溢出的溢出代价等于存与取条数的 10 倍，即存与取全在循环外；逐次溢出的存与取各不多于 50；5 种做法都编过。只按冲突多少选溢出对象时选中的是累加器，这一项不通过（19 存 53 取，其中循环里 17 存 35 取）。现在的读数：8 次溢出、8 次填充、溢出代价 170，其中逐次溢出 5 轮、5 存 5 取，留下的是缺省一遍 |
| 编译入口加的转储不改生成的代码 | 同一个构造函数再造一份 NIR，绕过编译入口直接调编译器，二进制与经过入口的逐字节相同 |
| 改坏的转储 12 种：魔数、版本、指针字节数、NIR 指令表指纹的指令数、NIR 指令表指纹的散列、截断一半、多余字节、只剩 4 字节、不认识的架构、常量缓冲超限、SSA 编号表的字数、SSA 编号表的个数 | 各项都被拒绝，原因里有字段名与取值；指纹两项的原因行是 `NIR table mismatch: file has opcodes=… intrinsics=… table_hash=0x…, this build has opcodes=… intrinsics=… table_hash=0x…`，散列一项另核原因里有文件里改过的散列与本构建的三个值 |
| 版本 3 的转储（头部没有 NIR 指令表指纹，旧驱动写的文件），由第一个着色器的转储去掉指纹三个字、版本改成 3 得到 | 32 位与 64 位构建里都被拒绝，原因是 `unsupported version: version=3, this build has 4`，不交给 `nir_deserialize` |
| `pan_nir_replay` 程序 | 对样本目录退出码 0，两行都是 `match`，按文件名排序；表头与第二个着色器的一行以细分的各列结尾，取值与单测自己编译的相同；对坏样本目录退出码 1，12 个文件都是 `REJECTED`，标准错误里每个文件一行原因；另编一个写位置与一个 varying 的顶点着色器（按 IDVS 分成位置与 varying 两段）存进 `<样本目录>-idvs`，工具对它写 `MESA_SHADER_VERTEX` 与 `vertex.varying` 两行，两行的七项统计分别与位置、varying 一段相同，varying 一行以 varying 一段的细分结尾 |
| IR 验证开与关（`check_validate_independent`）：真实样本，与源码树里同目录的 `818285f6ef8a606c.pnir`（`timestep_embedding_f32`，不溢出，2068 字节）、`bc0106038c478877.pnir`（`flash_attn_f32_f16.br4.bc32.rs4.flags0`，有溢出，36620 字节），都由电脑上的 `panvk_spv_to_pnir` 写出，重写的步骤见下面"源码树里的三份转储" | 每一份在本进程里编一遍（缺省的调试选项，`bi_validate` 运行），再由 `pan_nir_replay` 程序在 `BIFROST_MESA_DEBUG` 另加 `novalidate` 时编一遍，两边的散列相同。编译器使活跃性分析的结果不影响编译之前，后两份不通过（散列不同）。发布构建里两边都不运行 `bi_validate`，本项必然通过 |
| 真实样本（`check_real_sample`）：源码树里的 `src/panfrost/compiler/bifrost/test/57df1c268176fb3f.pnir`，37816 字节 | 读得进、编得完；`gpu_id` 是 `0xa8670005`（开发板实测），名字是 `matmul_q4_0_q8_1_1`；至少 2 个循环，溢出与填充都不为 0；细分的恒等式成立；5 种做法都编过；同一份转储编两次的二进制与统计相同。重编的散列、字节数与七项统计等于 `real_sample_expect`：散列 `57df1c268176fb3f`（文件名是造转储时的散列；其后寄存器分配的改动使重编的散列变化时，文件名不随之改）、14976 字节、1861 条指令、4 个循环、58 次溢出、78 次填充、溢出代价 3340、64 个寄存器、线程数 1 |

真实样本是 llama.cpp 读提示词用的矩阵乘管线 `matmul_q4_0_q8_1` 的中档分块，取自电脑上造的 `llama` 集合：由驱动建计算管线的路径编译、编译入口写出，与板上转储的差别见上面"在电脑上从着色器源码造转储语料"。它有两层嵌套的循环，预溢出与逐次溢出都有。按缺省的做法编时需求 125、溢出代价 3720；取优留下的是循环计数调度只移计数的一遍：需求 99，预溢出 38 存 56 取，逐次溢出 14 轮 20 存 22 取，两层循环里 37 存 41 取。改寄存器分配规则、指令选择等使它的二进制变化时，单测的输出里有一行 `real sample`，把其中的取值填进源码的 `real_sample_expect` 一处；文件不改名。

源码树里的三份转储：

- 转储头部记着写它的构建的 NIR 指令表指纹（ALU 指令数、内建指令数与指令表内容的散列，散列里并上 `shader_info` 与 `nir_variable_data` 的大小；覆盖什么、不覆盖什么见 [reference.md](reference.md) 的"着色器转储"）。mesa 增删或改动 NIR 指令、或改变这两个结构的大小之后，这三份按 `NIR table mismatch` 被拒绝，单测报失败并写出文件路径、文件里的指纹与本构建的指纹；头部格式版本不是当前版本的（旧驱动写的文件）按 `unsupported version` 被拒绝。两种情况都不交给 `nir_deserialize`，不在断言里中止。
- 被拒绝后用当前构建从同一份 SPIR-V 与旁注重新写出。旁注是造语料时为这三个管线写的，放在 `<旁注目录>` 下 `llama` 与 `llama-all` 两个集合的子目录里。在仓库根目录运行：

  ```
  mesa\build\<构建目录>\src\panfrost\vulkan\panvk_spv_to_pnir.exe --out <输出目录> <旁注目录>\llama\matmul_q4_0_q8_1_1.note <旁注目录>\llama-all\timestep_embedding_f32.note <旁注目录>\llama\flash_attn_f32_f16.br4.bc32.rs4.flags0.note
  ```

- 判据：退出码 0，标准输出三行 `<散列> <二进制字节数> <管线名>`；`pan_nir_replay.exe <输出目录>` 三行都是 `match`。
- 把 `<输出目录>` 里的三个 `.pnir` 换进 mesa 的 `src/panfrost/compiler/bifrost/test/`，删去旧的三个，`src/panfrost/compiler/meson.build` 里测试 `pan_nir_replay` 的三个 `files(...)` 参数改成新文件名（顺序是矩阵乘、`timestep_embedding_f32`、`flash_attn`），再按上表更新文件名与字节数。编译器没有改动这三个着色器时，矩阵乘的散列与 `real_sample_expect.hash` 相同。

另一条测试 `pan_nir_replay_nossara` 是同一个程序在环境变量 `BIFROST_MESA_DEBUG=nossara` 下运行：编译器在一个进程里只读一次这个变量，两种情况分成两条测试运行。它只编第二个与第三个着色器，不存样本：

- 第二个着色器核对细分统计：上面的恒等式同样成立，SSA 预溢出的各项（`demand`、`ssa_spills`、`ssa_fills`、`dead_fills`、`remats`、`phi_stores`、`phi_loads`、`cost_ssa`、`cost_phi`、`loop_entry_spilled`）都是 0，溢出与填充全部来自逐次溢出。预溢出的目标在 `nossara` 下不起作用，那一种做法与缺省的相同，不编：`passes` 是 4。
- 第三个着色器核对选溢出对象的规则：溢出对象全部由逐次溢出选出，除上表的判据外，整个着色器在循环里没有线程栈访存（7 存 7 取，溢出代价 140）。只按冲突多少选时是 22 存 60 取，其中循环里 19 存 38 取。

样本写在构建目录的 `src\panfrost\compiler\pan_nir_replay_samples\`，每次运行先删掉上一次的。单独运行并把样本写到别处：`pan_nir_replay_test.exe <样本目录> <pan_nir_replay.exe 的路径> <真实样本的路径> [<核 IR 验证开与关的转储>...]`，第二个参数起都可以不给，不给时不做对应的一项。

`panvk_spv_to_pnir`（同一个套件，源码 `src/panfrost/vulkan/tests/panvk_spv_to_pnir_test.c`）对内嵌的一份计算着色器运行转储工具。着色器有三个存储缓冲、一组推常量、一个 specialization 常量与一个循环：

| 项 | 判据 |
|---|---|
| 三份旁注：显式给绑定；改 specialization 常量并指定子组大小、绑定按 SPIR-V 取；打开 `robustBufferAccess` | 退出码 0，标准输出与 `pipelines.txt` 各三行。第一份与第三份的二进制相同，`index.txt` 两行 |
| 二进制散列 | 等于 `954be2f3585285ac`（缺省常量）与 `a05e178885ae7ccd`（常量改成 8）。这两个值是把驱动的编译函数拆成"编译"与"上传"两步之前，用原来的代码对同一份 SPIR-V 取的：散列不变即拆分没有改变驱动编出的二进制。编译器或降低步骤有意改动、使这份着色器的二进制变化时，更新这两个值 |
| 转储读回重编 | 两个转储的散列与文件名相同，`gpu_id` 是 `0xa8670005`（开发板实测），各 1 个循环 |
| 有问题的旁注三份：SPIR-V 文件不存在、不影响计算着色器编译的特性名、没有 `name` 行 | 退出码 1，标准错误各有一行原因，`pipelines.txt` 仍是三行 |
| `--device-info` | 退出码 0，输出里有 `gpu_id 0xa8670005`、`property subgroupSize 16` 与 `VK_KHR_shader_float16_int8` 一行 |

样本写在构建目录的 `src\panfrost\vulkan\tests\panvk_spv_to_pnir_samples\`，每次运行先删掉上一次的转储。

寄存器分配之前几步的单测在同一个套件里，用 C 编写，用 `bi_builder` 直接造中间表示，不经过 NIR。各步的规则见[计算性能修复的设计](../perf-fixes/design.md)的"出 SSA 时 phi 的块内替换""预溢出之后的衔接""出 SSA 时目的在线程栈里的 phi""出 SSA 时 phi 只占一个寄存器""压力调度的访存依赖""循环计数调度与只移计数的做法""走进逐次溢出的着色器按几种做法各编一遍"与"编译结果与调试构建无关"：

| 测试 | 源码 | 判据 |
|---|---|---|
| `bifrost_out_of_ssa` | `src/panfrost/compiler/bifrost/test/test-out-of-ssa.c` | 调 `bi_out_of_ssa` 之后逐条指令核对操作数。块内替换 4 例：循环头的 phi 目的值在块里先存进线程栈、再取回，取回之前的读与那条存换成 phi 的寄存器，取回之后的两条读保持读目的值；没有重新定义时全部替换；重新定义的指令自己的源换成 phi 的寄存器；单块循环里块尾拷贝之后的分支保持读目的值。目的在线程栈里的 phi 8 例，逐条核线程栈存取的次序、字节偏移与操作数，把边上的指令在测试里的小模拟器中执行一遍核每个目的得到的是进入这条边之前的源，再用溢出自检核一遍：两个 phi 互为源；三个成环外加一个读环上的字的 phi；源是同块后一个 phi 的目的；源是常量；源在寄存器；目的在寄存器、源在线程栈且同时是另一个 phi 的目的；目的与源是同一处；同一个前驱有两个后继。另 1 例手工把互为源的两个 phi 降成先后两次拷贝，核溢出自检报错（这一例在标准错误上写出 `bi_spill_check:` 的几行，是预期的） |
| `bifrost_spill_ssa` | `src/panfrost/compiler/bifrost/test/test-spill-ssa.c` | 调 `bi_spill_ssa` 与 `bi_repair_ssa` 之后逐条指令核对，并用溢出自检核一遍。占 4 个寄存器的值被溢出时按 128 位存、按 128 位取，偏移落在 16 字节的边界上，取回是新名字；循环前后压力高于上限的着色器预溢出之后与再经过出 SSA 之后自检都通过。直接造"取回沿用原名"的中间表示核 `bi_repair_ssa`：两个分支各取回一次、汇合之后不再读时，原定义与两次取回是三个值；汇合之后又读时两次取回共用一个名字，汇合处不留 phi；循环里取回时与循环之前的定义共用一个名字，循环里没有重新定义的值不受影响。预溢出的选值 4 例，上限是 4 个寄存器：累加器的 phi 被放进线程栈时目的与两个源在线程栈的同一个偏移上，出 SSA 之后边上没有拷贝；循环体在得到下一轮的值之后还读累加器时两者不合用一段；循环体里先被挤出去、读之前取回、其后再被挤出去的值，循环体里每轮只取一次、没有存；循环之前已被挤出去、循环里不读的值，进入循环的边上不取，到循环之后才取。另 1 例核被放进线程栈的 phi 只占一个字：预溢出不给 phi 记宽度（`table` 为 0），出 SSA 在回边上的拷贝都是 32 位的取与存 |
| `bifrost_iterator_schedule` | `src/panfrost/compiler/bifrost/test/test-iterator-schedule.c` | 调 `bi_iterator_schedule` 之后按指令在块里的位置核对，缺省的判据与只移计数（`counters_only`）各运行一遍。整数计数的自增（加立即数、加 uniform）紧跟在读计数的比较之后、分支之前；下一轮的值由读内存得到时，这条读留在其后的写内存之前；累加器的乘加按缺省的判据移到分支之前，只移计数时留在原位；只移计数时加数是另一个寄存器值的整数累加也留在原位 |
| `bifrost_pressure_schedule` | `src/panfrost/compiler/bifrost/test/test-pressure-schedule.c` | 用 `bi_pressure_schedule_deps` 取出一个块的依赖图，按"沿边可达"核对：全局、共享内存、线程栈与图像的读两两之间没有先后；写对上一个写之后的每一条读都有边，并排在之前全部的读之后，其后的读排在它之后；原子操作、工作组屏障、调度屏障与丢弃各一例，排在之前的读与写之后、之后的读与写之前；两条原子读保持先后，普通的读与它们没有先后。另一例调 `bi_pressure_schedule`：一组读的值要等另一组读算完才用，核对调度把前一组读挪到后一组之后、两次写仍在全部读之后；按读一律串成链（`pressure_chain_reads`）调度同一个块时，8 条读保持程序次序。用改动之前（读串成链）的调度编这个程序时，读之间没有先后、写对每一条读都有边、调度挪动了读三类共 11 处不通过 |
| `bifrost_liveness_state` | `src/panfrost/compiler/bifrost/test/test-liveness-state.c` | 调试构建里 `bi_validate` 会多做几次活跃性分析，其结果不能影响其后的各步。4 例，后三例先调一次 `bi_compute_liveness_ssa` 并核对它把两条指令的 `kill_ssa` 写成了不同：8 个值同时活着的块删到只剩 2 条指令之后再分析一次，`ssa_max_live` 由 8 以上降到 1 以下；两条相同的加法只在 `kill_ssa` 上不同，`bi_opt_cse` 把后一条的读者换成前一条的结果；两条坐标相同的 `TEXS_2D_F32` 只在坐标的 `kill_ssa` 上不同，`bi_opt_fuse_dual_texture` 并成一条 `TEXC_DUAL`；程序与它在分析之前的副本只在 `kill_ssa` 上不同，`bi_ir_state_same_instrs` 判为相同。编译器使活跃性分析的结果不影响编译之前，四例都不通过 |

五个程序都不带参数。全部通过时输出 `all checks passed`，退出码 0；不通过时每处一行 `FAIL <文件>:<行>: <用例名>: <原因>`，并打出那个用例的中间表示。

## GPU 原始能力的结果

GPU 频率 594 MHz，Vulkan 驱动包 `mesa/out/20261024-141701`。（开发板实测）

| 项 | 实测 | 理论值 | 比例 |
|---|---|---|---|
| FP32 | 255.7 GFLOPS（16 个工作组） | 304.1 GFLOPS | 84% |
| FP16 | 520.8 GFLOPS | 608.3 GFLOPS | 86% |
| 8 位整数点积 | 1073.8 GOPS | 1216.5 GOPS | 88% |
| 读带宽 | 21.95 GB/s | 38.4 GB/s | 57% |
| 写带宽 | 22.73 GB/s | 38.4 GB/s | 59% |
| 拷贝 | 15.54 GB/s（DRAM 读写合计 31.1 GB/s） | 38.4 GB/s | 81%（按读写合计） |
| 空派发 | 不含屏障约 0.3 µs 以内；含屏障 3.69 µs | — | — |
| 空提交 | 空命令缓冲 168 µs；不含命令缓冲 27 µs | — | — |

- 理论值的算法：FP32 为每核每时钟 64 次 FMA × 2 × 4 核 × 594 MHz，出处是 Mali 编译器的核型号速率表 `pan_model.c` 的 `MODEL_RATES(4, 8, 64)`。FP16 是 FP32 的两倍，因为 Valhall 的 FMA 单元有 `FMA.v2f16`；8 位点积按 `IDPADD.v4s8` 在 FMA 单元、每车道每时钟 4 次乘加计算。这两条为推断。`[参考: src/panfrost/compiler/bifrost/valhall/ISA.xml]`
- 带宽的理论值 38.4 GB/s 来自 LPDDR5 64 位、4800 MT/s，见[计算接口 › 算力与带宽](../../README.md#算力与带宽)。
- 三种内存类型（`0x1`、`0xf`、`0x7`）的读、写、拷贝带宽相差不到 1%。
- FP32 随工作组数增长：1 个 28.2、2 个 56.4、4 个 112.8、8 个 213～225、16 个 255.7 GFLOPS。一个核的峰值是 76 GFLOPS，8 个工作组已超过它，说明多个核同时在计算。
- 不含屏障时 1000 次空派发的 GPU 时间只有 0.011 ms，CPU 时间 0.30 ms。空着色器的派发可能没有真正下发，这一项只作上限参考。
- probe：每线程每次读 16 字节 24.3 GB/s，4 字节 21.0 GB/s，2 字节 12.5 GB/s；工作组 16、64、256 线程的结果相差不到 1%。
- 旧驱动包 `mesa/out/20261024-123236` 下除 `subgroup` 外各项相同。（开发板实测）
- subgroup 的结果核对 1024 个线程 0 处不符。一次 16 车道的 `subgroupAdd` 在改动前的驱动上 297.8 ns，改动后的驱动上 2.95 ns（按全 GPU 平均），见计算性能修复（`CMP-AI-PERF`）。

## 两个系统的对照

Linux 一侧是 Armbian 自带的 Mesa 26.0.3，即没有本项目修改的上游 PanVK，GPU 固定 600 MHz。Windows 一侧 594 MHz。"改动前"指子组归约改用跨车道指令之前的 Windows Vulkan 驱动（`mesa/out/20261024-123236`），"改动后"指之后的驱动。Linux 测了两次，两次结果相同。

### GPU 原始能力

| vkperf 项 | Windows 594 MHz | Linux 600 MHz |
|---|---|---|
| FP32（16 个工作组） | 255.74 GFLOPS | 258.54 / 258.94 |
| FP16 | 520.78 GFLOPS | 526.17 / 526.30 |
| 8 位整数点积 | 1073.80 GOPS | 1083.60 / 1085.64 |
| 读、写、拷贝带宽 | 21.95、22.73、15.54 GB/s | 21.47、22.41、15.14 / 21.29、22.18、15.06 |
| 含屏障的空派发 | 3.70 µs | 11.08 / 11.08 |
| 提交一个空命令缓冲 | 166.6 µs | 224.5 / 250.0 |
| 不含命令缓冲的提交 | 25.3 µs | 36.3 / 53.1 |
| 一次 16 车道 `subgroupAdd` | 改动前 297.8 ns，改动后 2.954 ns | 220.1 / 218.5 |

- 算力与带宽两个系统相同，Windows 移植没有带来损失。
- Linux 1000 MHz 下 FP32 449.91 GFLOPS，读写拷贝带宽与 600 MHz 相同，约 22 GB/s 是这块板内存的实际上限。
- 提交与派发的开销 Windows 比 Linux 低。
- 子组归约在上游 Linux 上同样慢，与改动前的 Windows 是同一量级。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.1143，Vulkan 包 `mesa/out/20261024-141701` | vkperf 47 项全过；`vkcompute`、`vkgfx`、`vkmini` 全过 |
| 2026-10-24 | Armbian，`mesa-vulkan-drivers 26.0.3-1ubuntu1`（上游 PanVK） | 600 与 1000 MHz 下 vkperf 44 项全过，算力与带宽同 Windows |
| 2026-11-07 | 30.0.1107.1147 | `BIFROST_MESA_DEBUG=genshuffle`：`vkperf` 三条逐车道下标的 shuffle 用例错配 960、960、896 个车道，不设时三条都通过 |
| 2026-11-13 | 未生成驱动包，电脑上的 x64 构建 | 着色器转储与重放：单测 `pan_nir_replay` 通过；单测的 2 个着色器与 `bifrost_shuffle` 的 18 个着色器（架构 7、9、10）共 20 个转储，`pan_nir_replay` 重编全部 `match`；`BIFROST_MESA_DEBUG=spill` 下 20 个都编得完，19 个 `match`、溢出的 1 个 `MISMATCH`；开发板上的转储未取 |
| 2026-11-13 | 未生成驱动包，电脑上的 x64 构建 | 溢出的细分统计：单测 `pan_nir_replay` 与 `pan_nir_replay_nossara` 通过；同一批 20 个转储重编全部 `match`，CSV 的前 14 列与加细分统计之前逐行相同；`BIFROST_MESA_DEBUG=spill` 与 `nossara` 下 20 个都编得完，各 19 个 `match`、溢出的 1 个 `MISMATCH`；开发板上的转储未取 |
| 2026-11-13 | 未生成驱动包，电脑上的 x64 构建 | 在电脑上造转储语料：四个集合共 1259 个转储，`pan_nir_replay` 重编全部 `match`；`BIFROST_MESA_DEBUG=spill` 下 1259 个都编得完，595 个 `match`、664 个 `MISMATCH`。`llama` 集合里四个管线的编译统计与开发板的逐项相同。370 个着色器（`llama` 89、`ncnn-vit` 6、`ncnn-all` 273、单测 2）的转储逐字节相同。单测 `panvk_spv_to_pnir` 通过。开发板上的转储未取，上板时的核对未做 |
| 2026-11-13 | 未生成驱动包，电脑上的 x64 构建 | 预溢出之后的衔接、线程栈里的 phi 与溢出自检：`panfrost` 套件 135 条通过（新增 `bifrost_spill_ssa`）；语料 1259 个着色器的溢出代价合计 1291820 → 1033380，读提示词与注意力的 57 个 557930 → 443120，不溢出的 1106 个二进制不变；缺省、`spill`、`nossara` 三种模式下带 `spillcheck` 重放，1259 个都编得完、自检全部通过；ARM64 的 Vulkan 驱动与 D3D 用户态驱动构建通过。开发板上没有量 |
| 2026-11-13 | 未生成驱动包，电脑上的 x64 构建 | 预溢出时线程栈里的段的合用与循环头的入口集合：`panfrost` 套件 135 条通过；语料 1259 个着色器的溢出代价合计 1033380 → 987510，读提示词与注意力的 57 个 443120 → 412040，不溢出的 1108 个二进制不变，有溢出的 151 个里 7 个升 10～150；缺省、`spill`、`nossara` 三种模式下带 `spillcheck` 重放，1259 个都编得完、自检全部通过；ARM64 的 Vulkan 驱动与 D3D 用户态驱动构建通过。开发板上没有量 |
| 2026-11-13 | 未生成驱动包，电脑上的 x64 构建 | 压力调度的访存依赖：`panfrost` 套件 136 条通过（新增 `bifrost_pressure_schedule`）；语料 1259 个着色器的溢出代价合计 987510 → 905440，读提示词与注意力的 57 个 412040 → 368230，有溢出的 151 个里 53 个变好、8 个变差（都不是主力档）；不溢出的 1108 个里 247 个二进制变了，线程数没有下降的、11 个升到满线程，12 个寄存器数升 1～2；缺省、`spill`、`nossara` 三种模式下带 `spillcheck` 重放，1259 个都编得完、自检全部通过；ARM64 的 Vulkan 驱动与 D3D 用户态驱动构建通过。访存次序的正确性要在开发板上按值核对（`llama-completion` 文本、`ncnn-check`、`vkperf`），没有量 |
| 2026-11-13 | 未生成驱动包，电脑上的 x64 构建 | 走进逐次溢出的着色器按五种做法各编一遍取优：`panfrost` 套件 136 条通过；语料 1259 个着色器的溢出代价合计 905440 → 782070，读提示词与注意力的 57 个 368230 → 289870，有溢出的 151 个里 71 个变好、没有变差、8 个不再溢出，不溢出的 1108 个二进制不变；`nossara` 下 1117490 → 1029100；缺省、`spill`、`nossara` 三种模式下带 `spillcheck` 重放，1259 个都编得完、自检全部通过；全语料重放 329 s → 507 s；ARM64 的 Vulkan 驱动与 D3D 用户态驱动构建通过。开发板上没有量 |
