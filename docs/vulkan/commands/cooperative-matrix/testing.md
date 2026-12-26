# 协作矩阵的测试

本文件写协作矩阵降低的主机单测与开发板探针：输入、期望值、运行命令与判据。

## 单元测试

单测是 `src/panfrost/vulkan/tests/panvk_cmat_lower_test.c`，登记在 `src/panfrost/vulkan/tests/meson.build`，套件 `['panfrost', 'panvk']`，只喂纯计算，只在 x64 host 运行。通过时末行：

```
panvk_cmat_lower: all checks passed
```

运行（构建目录按本机填）：

```
meson test -C <构建目录> --suite panvk panvk_cmat_lower
```

或直接运行 `<构建目录>\src\panfrost\vulkan\tests\panvk_cmat_lower_test.exe`。

六项检查：一、布局自洽；二、NIR 结构；三、端到端编译；四、开发板用例的执行；五、fp16 累加矩阵的位宽；六、32 位打包指针与 f16 累加矩阵（ncnn 的取法，跨距单位）。

### 一、布局自洽

用 16 个"线程"按 [design.md](design.md) 的线程号摆放 A、B、C，按 v10 模拟的取法（A 取 ℓ(r, k)、B 取 ℓ(k, c)，8 位整数按四个字节点积）算 D，与朴素三重循环的矩阵乘加逐项比。三组输入与期望值：

| 用例 | 输入 | D 的四行 |
|---|---|---|
| f32 4×4×4 | A[i][k] = 4i + k + 1、B[k][j] = 4k + j + 1、C[i][j] = 4i + j | [90, 101, 112, 123]、[206, 233, 260, 287]、[322, 365, 408, 451]、[438, 497, 556, 615] |
| s8 4×4×16 | A[i][k] = ((16i + k) mod 13) − 6、B[k][j] = ((4k + j) mod 11) − 5、C = 0 | [15, −22, −26, 69]、[46, −15, −43, −5]、[−27, 31, −21, −40]、[−61, −27, 40, −36] |
| u8 4×4×16 | A[i][k] = 7(16i + k) mod 256、B[k][j] = 5(4k + j) mod 256、C = 0 | [98336, 102536, 106736, 110936]、[281120, 294280, 307440, 320600]、[97312, 105352, 113392, 121432]、[228896, 239496, 250096, 260696] |

输入公式、打包与按线程摆放放在 `src/panfrost/vulkan/tests/panvk_cmat_test_common.h`，主机模型与第二项的 NIR 构造共用这一份，不各写一套。f32 与 s8 的乘积与和都在 f32 或 32 位整数里精确。

### 二、NIR 结构

各建一个只含一条 `cmat_muladd_pan` 的计算着色器（fp32、fp16、int8、uint8 各一），先按 v11 调模拟、再按 v10 调：

| 检查 | v11 | v10 |
|---|---|---|
| `cmat_muladd_pan` 条数 | 1（不动） | 0 |
| `shuffle` 条数 | 0 | 8 |
| fp32 的 `ffma` | — | 4 |
| fp16 的 `ffma` | — | 4 |
| int8 的 `sdot_4x8_iadd` | — | 4 |
| uint8 的 `udot_4x8_uadd` | — | 4 |

守卫力：把 fp32 那一路的 K 循环临时从 4 改成 3，单测应报 `v10 has 6 shuffles, want 8` 与 `v10 has 3 ffma, want 4`，退出码 1；改回后恢复通过。

### 三、端到端编译

六组上游属性形状的协作矩阵计算着色器编成 SPIR-V，走 `spirv_to_nir`、驱动同序的预处理与两个协作矩阵降低、显式 IO 与 `pan_shader_compile`，按 v10 编成机器码。断言：两个协作矩阵降低都返回有进展、降低后没有残留的 `cmat_*` 内部指令、编出的二进制非空。

六份样本在 `src/panfrost/vulkan/tests/cmat_shaders/`（`.comp` 源、`.spv` 与由 `mesa/tests/tools/spv2h.py` 生成的 `_spv.h`）：

| 样本 | 形状（M×N×K） | A、B 类型 | 累加器 |
|---|---|---|---|
| `cmat_f32_4x4x4` | 4×4×4 | fp32 | fp32 |
| `cmat_f32_16x16x16` | 16×16×16 | fp32 | fp32 |
| `cmat_f16_4x8x8` | 4×8×8 | fp16 | fp32 |
| `cmat_f16_16x32x32` | 16×32×32 | fp16 | fp32 |
| `cmat_s8_4x16x16` | 4×16×16 | int8 | int32 |
| `cmat_u8_4x16x16` | 4×16×16 | uint8 | uint32 |

编 SPIR-V 的命令（Vulkan SDK 1.4.363.0 的 `glslangValidator`，每份都经 `spirv-val --target-env vulkan1.3` 通过）：

```
glslangValidator --target-env vulkan1.3 <样本>.comp -o <样本>.spv
python -I mesa\tests\tools\spv2h.py <样本>.spv <样本>_spv.h <样本>_spv
```

着色器的工作组大小 16、三个存储缓冲（A、B、C），做一次 `coopMatLoad` → `coopMatMulAdd` → `coopMatStore`。本项不建描述符（描述符换算不属于协作矩阵）：单测把 `vulkan_resource_index` 与 `load_vulkan_descriptor` 换成固定的 64 位基址，再按 `nir_address_format_64bit_global` 降显式 IO，`bifrost` 编 `load_global`/`store_global`。与驱动的 `panvk_lower_nir` 相比，本项省略了 `nir_opt_access`、ycbcr 纹理降低、描述符降低、非一致访问降低、`valhall_lower_get_ssbo_size` 与 `valhall_pack_buf_idx`、共享内存降低，以及 UBO、推常量、全局与常量模式的显式 IO 降低（只降 SSBO）。这些步骤对六份样本不适用：样本只读写存储缓冲，没有 ycbcr、非一致访问与共享内存；其余次序与驱动相同。

### 四、开发板用例的执行

第一项只核对布局的设想，第二、三项只数指令与编出机器码，三项都看不出降低后的 NIR 取错了哪个线程或哪个半字。本项在主机上执行降低后的 NIR，按开发板探针的用例逐元素核对结果，与开发板上 `vkcompute -cmat` 的前 12 行 `TEST cmat_*` 一一对应；ncnn 取法的 4 行在第六项。

- 着色器：探针的四份 SPIR-V 原样复制到 `src/panfrost/vulkan/tests/cmat_shaders/probe_cmat_{f32,f16,s8,u8}.spv`，头文件由 `spv2h.py` 生成，sha256 与 `mesa\tests\vkcompute\cmat_*_spv.h` 记的相同。探针的着色器改动后两边一起重新生成。
- 特化常量与输入：开发板实测的六组属性（见 [reference.md](reference.md)）各按行主序与列主序填 8 个特化常量，局部大小取开发板实测的 `subgroupSize=16`；行距、缓冲大小与 A、B、C 的输入配方都与探针的 `cmat_run`、`fill_cmat` 相同。三个缓冲的基址取开发板实测的进程 GPU 虚拟地址堆起点 0x102000000，各隔 64 KiB。
- 降低：与第三项相同的驱动次序，`pan_postprocess_nir` 之后再做一轮 `pan_optimize_nir`，执行的是代数化简改写过的形式（例如移位量 `x << 16` 被改写成 `insert_u16`）。
- 执行：`src/panfrost/vulkan/tests/panvk_nir_simt.c` 以 16 个线程同步执行入口函数，只认直线代码；ALU 指令按 `nir_eval_const_opcode` 求值，与常量折叠同一份语义；内部指令只认读线程号、子组大小、`shuffle` 与全局读写，地址落不进三个缓冲或遇到不认识的指令时报出指令名并判失败。
- 判据：每项打印一行与探针同格式的 `TEST cmat_<类型>_<M>x<N>x<K>_<row|col> PASS|FAIL`，结果与主机朴素三重循环逐元素按位比较，有一处不符即计入失败。

守卫力：把 `panvk_nir_lower_cmat_emul.c` 里 f16 的 B 取半字的移位量改回 `(col & 1) << 16`，本项的 12 行与开发板实测逐字相同：f32、s8、u8 八项 PASS，f16 四项 FAIL：

```
TEST cmat_f16_4x8x8_row FAIL  (16 mismatches; first: C[0][1] (row-major stride 12): 0xc28e0000 want 0xc1f80000 (float))
TEST cmat_f16_4x8x8_col FAIL  (16 mismatches; first: C[0][1] (column-major stride 8): 0xc28e0000 want 0xc1f80000 (float))
TEST cmat_f16_16x32x32_row FAIL  (255 mismatches; first: C[0][1] (row-major stride 36): 0xc3400000 want 0x43020000 (float))
TEST cmat_f16_16x32x32_col FAIL  (255 mismatches; first: C[0][1] (column-major stride 20): 0xc3400000 want 0x43020000 (float))
```

末行 `panvk_cmat_lower_test: 4 check(s) failed`，退出码 1；改回 `(col & 1) × 16` 后 12 行全部 PASS。

### 五、fp16 累加矩阵的位宽

`nir_builder` 各建一条 `cmat_muladd`：A、B 是 fp16、形状取 4×8×8，累加矩阵一次取 `float16_t`（ncnn 的路径，开发板上抓到的 NIR 转储里是 `function_temp float16_t`）、一次取 `float`（对照）。两级降低之后：`nir_validate_shader` 通过、显式数一遍 `store_deref` 的源与目标位宽为 0 处不符（发布构建里 `nir_validate_shader` 是空函数，这一条照跑）、`cmat_muladd_pan` 恰 4 条、fp16 累加的一例每条乘加各带一对 `f2f32`／`f2f16`、fp32 累加的一例一条转换也没有。

守卫力：把 `cmat_muladd` 里 fp16 累加矩阵的那对转换临时去掉，本项报 `NIR validation failed after panvk_nir_lower_cooperative_matrix`、4 errors，与板上 80 处同一形态。

### 六、32 位打包指针与 f16 累加矩阵

探针的第五份着色器（`mesa\tests\vkcompute\cmat_f16acc.spv`）原样复制到 `cmat_shaders/probe_cmat_f16acc.spv`：A、B 是 fp16、缓冲的指针目标是 `uvec2`，累加矩阵是 fp16、目标是 `uint`——ncnn 的 `*_cm.comp` 一族就这样取数（`tmp_a`／`tmp_b`／`tmp_o` 都是 `uvec2` 数组），跨距按指针目标给。按 ncnn 的两组形状 4×8×8 与 16×32×32（后者非方阵、沿 M 与 N 各多片 tile）、行主序与列主序各执行一次，与主机算的精确整数和逐元素比。

- 行距按半精度元素算（比紧排多 4 个），传进着色器时换算成目标里的个数：A、B 除以 4（`uvec2`）、C 除以 2（`uint`）。
- 输入取 [−4, 4] 的整数（`(5r+3c) mod 9 − 4` 等），K 片的每一步和都是 fp16 里精确的整数（最大 4 + 32 × 16 = 516 < 2048），所以"每片 K 收敛一次"与"整条和收敛一次"结果相同，期望值可以按精确整数和取位模式。
- 判据：四行 `TEST cmat_f16acc_<M>x<N>x<K>_<row|col> PASS`，逐位比较。
- 填充与期望与探针共用一份：各档的输入配方（`cmat_a_value` 一族）与 f16 的期望编码在 `mesa\tests\vkcompute\cmat_recipe.h`，本项与 `vkcompute -cmat` 都包含它；mesa 树里的 `src/panfrost/vulkan/tests/cmat_recipe.h` 是逐字节相同的副本，`mesa\tests\build-tests.ps1` 编 vkcompute 时按 LF 归一比对两份，不一致就停（源码树里还没有这个文件时只打一行跳过）。
- 板上那四行 FAIL 的成因（包 30.26.1214.2206，`RESULT pass=15 fail=4`）：两边此前各写一套，探针那套的"整数 → fp16"只是一张 9 项的表（只覆盖 |v| ≤ 8），而 f16 累加矩阵的和到 516，按和取表越界读到的是实现定义的值（板上那一版读到的就是 `0x0000`），它成了期望值——板上四行报 `C[0][0] (row-major stride 12): 0x4c80 want 0x0000`（`0x4c80` = 18.0，正是配方的精确整数和；16×32×32 一档 `0x5480` = 72.0），而本项用 `_mesa_float_to_half` 期望 18.0、通过。4×8×8 一档 32 个元素里 |和| > 8 的恰好 20 个、16×32×32 一档 512 个全超，与板上 `20 mismatches`／`512 mismatches` 逐个对上。
- 现在期望编码只有一份，本项再用 mesa 自己的 `_mesa_float_to_half` 逐值交叉核对（`packed_f16`），两份实现再分叉时本项当场红，不等板上发现；配方改了、和超出 fp16 的精确整数范围时 `cmat_recipe_f16_bits` 只给 ±inf，不再给出看着像数的位模式。

守卫力：把 `lower_cmat_load_store` 的跨距换算改回"目标的向量分量数"（`glsl_get_vector_elements`），本项四行全 FAIL，首处 `C[0][0] (row-major half stride 12): 0x5040 want 0x4c80`；改回按目标字节数换算后四行全 PASS。这就是开发板上 ncnn GPU 结果错位的那一处。

## 开发板测试

探针是 `vkcompute -cmat`（`mesa\tests\vkcompute\vkcompute.c`），在开发板上离屏运行，不出画面：

```
vkcompute -cmat
```

### 做什么

1. 用 `vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR` 枚举设备报的属性表，逐组打印；组数、各类型的组数与 `subgroupSize` 在 `cmat: ...` 一行里写出。
2. 对子组范围、类型组合为 f32×f32→f32、f16×f16→f32、s8×s8→s32、u8×u8→u32 的每一条属性，用对应的着色器各跑一次行主序与一次列主序。工作组大小取设备的 `subgroupSize`，一次派发一个工作组；A（M×K）、B（K×N）、C（M×N）的行距比紧排多 4 个元素，行主序与列主序各按自己的行距计算。
3. 每次运行打印一行 `TEST cmat_<类型>_<M>x<N>x<K>_<row|col> PASS|FAIL`。其余类型组合打印 `TEST cmat_<类型>_<M>x<N>x<K> SKIP reason=no-shader`，计入 `skip=`。扩展或主特性不支持时只打印一行 `TEST cmat SKIP reason=no-extension`。
4. 输入取整数，结果在 f32 与 32 位整数里精确：f32 与 f16 的 A、B 在 [−8, 8]（配方 `(5r+3c) mod 17 − 8` 与 `(7k+2c) mod 17 − 8`），C 在 [−64, 64]（`(3r+5c) mod 129 − 64`）；s8 的 A、B 取全范围（`(31r+17c) mod 256 − 128` 与 `(13k+29c) mod 256 − 128`），u8 取 [0, 255]（同式不减 128），整数类型的 C 为 0。期望值由主机按朴素三重循环算，不取自着色器内的常量。
5. 属性表之外固定再跑一组 ncnn 的取法（第五份着色器 `cmat_f16acc.spv`，手写汇编）：A、B 是 f16、缓冲的指针目标是 `uvec2`，累加矩阵也是 f16、目标是 `uint`（ncnn 的 `*_cm.comp` 一族这样取数，跨距按指针目标给、不是按元素），按 ncnn 的两组形状 4×8×8 与 16×32×32（后者非方阵、沿 M 与 N 各多片 tile）各跑行主序与列主序，共四行 `TEST cmat_f16acc_<M>x<N>x<K>_<row|col>`。输入取 [−4, 4]（配方 `(5r+3c) mod 9 − 4` 等），整条和在 f16 里精确（最大 516）。设备缺 f16 或 16 位存储时记一行 `TEST cmat_f16acc SKIP reason=...`。

M、N、K、局部大小、矩阵布局与三个行距都是 SPIR-V 特化常量（SpecId 0～7）。着色器在 `mesa\tests\vkcompute\`：`cmat_f32.comp`、`cmat_f16.comp`、`cmat_u8.comp` 用 `glslangValidator` 编，`cmat_s8.spvasm` 与 `cmat_f16acc.spvasm` 是手写汇编（s8 的乘加要带 `MatrixASignedComponentsKHR|...` 掩码，`spirv_instruction` 给不出这个立即数；f16acc 的累加矩阵是 f16、操作数都是浮点，汇编里直接写 `OpCooperativeMatrixMulAddKHR` 不带掩码）。五份都带三个存储缓冲，按 `coopMatLoad` → `OpCooperativeMatrixMulAddKHR` → `coopMatStore` 做一次乘加。生成命令写在各自文件头，`mesa\tests\build-tests.ps1` 编译前核对 `.spv` 与 `_spv.h` 的 sha256。

### 通过判据

开发板上 v10 缺省不报这个扩展，所以判据的两步都显式写开关：打开带 `RK_VK_CMAT=1`，关掉带 `RK_VK_CMAT=0`。打开时属性表是上游 PanVK 的六组形状，跑完 19 项：

- 16 行 `TEST cmat_.* PASS`：前 12 行依次是 f32 4×4×4、f32 16×16×16、f16 4×8×8、f16 16×32×32、s8 4×16×16、u8 4×16×16 各 `_row` 与 `_col` 两行；后 4 行是 ncnn 取法的 `cmat_f16acc_{4x8x8,16x32x32}_{row,col}`（f16 的 A、B 与累加矩阵，A、B 的缓冲是 `uvec2` 数组）；
- 缺省三项 `dispatch`、`fill+copy`、`resubmit` 照旧通过；
- 末行 `RESULT pass=19 fail=0 skip=0 exit=0 device="..."`；
- 没有 `TEST cmat_.* FAIL` 与 `TEST cmat_.* SKIP`。

同一命令带 `RK_VK_CMAT=0`（v10 上不写这个变量时缺省也是不报）时驱动不报出扩展，输出：

- 一行 `TEST cmat SKIP reason=no-extension`；
- 缺省三项照旧通过；
- 末行 `RESULT pass=3 fail=0 skip=1 exit=0 device="..."`。

两步的内核日志都不出现 E 级行、页错误与超时恢复事件。切片名是 `VK-CMD-CMAT:cmat`，判据文件是 [board-checks.psd1](board-checks.psd1)，用 `tools\ci\board-run.ps1` 运行。

### 电脑上的运行记录

在电脑上选 NVIDIA GeForce RTX 4070 SUPER（`subgroupSize=32`）运行 `vkcompute -cmat`：

- 报出 15 组属性：f16 6 组（其中 3 组的类型组合不在四份着色器里）、s8 2 组、u8 2 组、其余 5 组（bf16 1 组、类型名不在探针类型表里的 4 组）。f32×f32→f32 一组也没有，所以本机没有 f32 的行。
- 7 组 × 2 种布局共 14 行 PASS，其余 8 组各一行 `SKIP reason=no-shader`；
- 末行 `RESULT pass=17 fail=0 skip=8 exit=0 device="NVIDIA GeForce RTX 4070 SUPER"`（3 项缺省 + 14 项协作矩阵）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-06 | 电脑 | `vkcompute -cmat` 在 NVIDIA GeForce RTX 4070 SUPER 上 `RESULT pass=17 fail=0 skip=8 exit=0`；开发板未运行 |
| 2026-12-15 | `30.26.1215.1150` | `VK-CMD-CMAT:cmat` PASS：arm64 与 x64 都 `RESULT pass=19 fail=0 skip=0 exit=0`，`noext` 档 `RESULT pass=3 fail=0 skip=1 exit=0` |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-CMD-CMAT:cmat`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/panvk_nir_lower_cooperative_matrix.c`、`mesa:src/panfrost/vulkan/panvk_nir_lower_cmat_emul.c`、`mesa:src/panfrost/vulkan/panvk_nir.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` | `^meson test 退出码 0（` |
| `cmat` | 切片 | `VK-CMD-CMAT:cmat` | — |

- `code` 取 [README.md](README.md)"代码位置"表里只属于本模块的三个文件（不含单测）：两个降低与声明它们的 `panvk_nir.h`。`panvk_vX_shader.c` 里调用这两个降低的一处与别的模块的代码在同一个文件里，`nir_lower_cooperative_matrix.c`、`ISA.xml` 与 `vtn_cmat.c` 是上游文件，都不写进 `code`：写进去之后，别的模块改动它们也会让本模块的读数变旧。`RK_VK_CMAT` 的开关（`panvk_cmat_switch.h`）与属性表归[设备档案](../../device-memory/profiles/README.md)（`VK-DEV-PROF`），探针 `vkcompute` 归图形测试程序（`TST-BRD-PROBE`），同样不写进来。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panvk` 套件，`panvk_cmat_lower` 是其中一项；套件里别的单测失败时这一项同样不通过。经 `mesa/build.ps1` 运行，测试程序先按当前源码重编；上面"单元测试"一节直接运行的测试程序可能是旧的。
- `cmat` 是判据文件里唯一的切片，覆盖"开发板测试"一节的两条命令（`RK_VK_CMAT=1` 打开与 `RK_VK_CMAT=0` 关掉），arm64 与 x64 两个架构的探针各运行一遍。
