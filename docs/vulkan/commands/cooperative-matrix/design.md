# 协作矩阵的设计

本文件写协作矩阵的 4×4 块里线程号与（行，列）的对应、v10 上为什么在 NIR 一级模拟、模拟的取法与精度。

## 概述

上游 PanVK 把 `VK_KHR_cooperative_matrix` 映射到 Mali 的 MMUL 指令，分两步：

1. `nir_lower_cooperative_matrix_flexible_dimensions`（`src/compiler/nir/nir_lower_cooperative_matrix.c`）把每个矩阵按 M = 4、N = 4 切开（8 位整数且各矩阵的 K 维都能被 16 整除时 K 取 16，否则取 4），并把矩阵类型换成分块后的类型。
2. `panvk_nir_lower_cooperative_matrix` 再把每个矩阵换成"每线程一个向量"的形式，把 `cmat_construct`、`cmat_load/store`、`cmat_muladd`、`cmat_unary_op` 一族内部指令降成对向量的读写与乘加；乘加换成 `cmat_muladd_pan`，即 MMUL 的内部形式 [参考: ext-src\mesa-main\src\panfrost\vulkan\panvk_nir_lower_cooperative_matrix.c:284]。

MMUL 只在第五代 Valhall（v11）起有；Mali-G610（v10）的指令表没有这一条。v10 上由 `panvk_nir_lower_cmat_emul` 把 `cmat_muladd_pan` 换成子组洗牌加标量乘加。两个降低都在 `panvk_lower_nir` 的最前面、描述符与显式 IO 降低之前运行：`cmat_load/store` 降成对存储缓冲的普通解引用，后两步才认得；顺序反过来时解引用留到后端，`bifrost_compile.c` 会断言。

文中的引用取自 `ext-src/mesa-main`：移植所据的上游提交与这个副本里两个文件的内容相同，引用的行号一致。

## 4×4 块里的线程号

MMUL 在 4×4 的线程网格上工作，"one element per lane" [参考: ext-src\mesa-main\src\panfrost\compiler\bifrost\valhall\ISA.xml:2577]。A、B 的 32 位操作数每线程打包：fp32 一个元素，fp16 两个半精度（A 沿 K、B 沿 N），8 位整数四个字节（沿 K）。每个线程算一个输出元素 D[r][c]，r 与 c 由本线程的 `load_subgroup_invocation` 给出：

```
r = lane / 4
c = lane % 4
```

累加器 C 与结果 D 的线程号相同：元素 (r, c) 在线程 4r + c。读写布局由上游的 `lower_cmat_load_store` 定：每元素的 4×4 分块，线程 4 × 行 + 列 持有元素 (行, 列)，行列主序只换缓冲地址，不换线程。逐类型的对应如下（k 是输出元素累加时的 K 下标，p 是打包内的字节或半字下标）：

| 类型 | A[r][k] 的线程 | A 的取出 | B[k][c] 的线程 | B 的取出 | 每次乘加的循环 |
|---|---|---|---|---|---|
| fp32 | 4r + k | 整个 32 位元素 | 4k + c | 整个 32 位元素 | k = 0～3，一次 `ffma` |
| fp16 | 4r + (k/2) | 半字 `k & 1` | 4k + (c/2) | 半字 `c & 1` | k = 0～3，两个半字各自换成 f32 后相乘累加 |
| int8、uint8 | 4r + s | 整个 32 位寄存器（四个字节） | 4s + c | 整个 32 位寄存器（四个字节） | s = 0～3，一次 `sdot_4x8_iadd` 或 `udot_4x8_uadd` |

- fp16 的 A 沿 K 打包，两个半字是 K 的两个相邻值，所以线程号折半、半字由 k 的奇偶选；B 沿 N 打包（`lower_cmat_load_store` 对 B 用 `g1 & (cols/2 − 1)` 取相邻两列），两个半字是 N 的两个相邻列，所以线程号按 c 折半、半字由 c 的奇偶选，而 c 在线程里是运行时的值，模拟时先把打包值右移 `(c & 1) × 16` 位再取低半。移位量只能是 0 或 16：NIR 的 `ushr` 只取移位量的低 5 位 [参考: ext-src\mesa-main\src\compiler\nir\nir_opcodes.py:987]，后端的 `RSHIFT_OR` 只取它的最低字节（`bifrost_compile.c` 的 `nir_op_ushr` 一条），写成 `(c & 1) << 16` 时奇数列的移位量 0x10000 在两处都变成 0，奇数列读到同一线程里偶数列的半字。开发板实测：这样写时 f16 四项的奇数列全部取到 B 的偶数列，`vkcompute -cmat` 的 `cmat_f16_4x8x8_row` 首个不符为 `C[0][1]` 读到 −71（0xc28e0000），应为 −31（0xc1f80000）。
- 8 位整数的四个字节沿 K，第 p 个字节是 K = s + 4p。一次 `sdot_4x8_iadd` / `udot_4x8_uadd` 把四个字节的乘积求和，四个线程列（s = 0～3）合起来覆盖 K = 16。K = 4 的分块由上游把操作数补零到四个字节，同一条循环只算到有值的那个字节，结果仍等于矩阵乘加。本树的 bifrost 从 v9 起支持这两条点积（`bifrost_compile.h` 的 `has_sdot_4x8`、`has_udot_4x8`，`bifrost_compile.c` 的两条 case），不需要 NIR 的代数降低再展开。
- fp32 的分块宽于 4×4 时（例如 16×16×16 的 M、K），上游已先把 K 切成 4 的整数片，每条 `cmat_muladd_pan` 只处理一片，所以模拟只需处理上面这一种形状。

正确的判据只有一条：读、乘加、写三步合起来等于矩阵乘加。模拟保留上游的读写布局，所以读写不必另写一套；上表就是主机单测里用来摆放每线程值、按洗牌取数的依据（见 [testing.md](testing.md)）。

## 跨距的单位

`cmat_load`/`cmat_store` 的跨距（`intr->src[2]`，SPIR-V 的 `Stride`）以**指针目标**为单位，不是以矩阵元素为单位。降低把它换算成寻址的元素时按目标的字节数除以元素的字节数：

| 指针目标 | 元素 | 一个跨距单位 | 换算 |
|---|---|---|---|
| `float16_t`、`float`、`int8_t`（标量） | 与目标同类型 | 1 个元素 | 1 |
| `uvec2`（fp16 的协作矩阵，两个半精度打在一个字里） | `float16_t` | 8 字节 = 4 个半精度 | 4 |
| `uint`（同上，单字） | `float16_t` | 4 字节 = 2 个半精度 | 2 |

取"目标的向量分量数"在第二、三行上差一倍：`uvec2` 的分量数是 2，而一个 `uvec2` 放得下 4 个 `float16_t`。两条路径（每线程一个元素的累加矩阵、每线程打包两个半精度的 A/B）过去对单位取了两种算法，标量目标上恰好相同，32 位整数目标上一个差一倍——开发板上 ncnn 的 GPU 结果错在最后一处：`tmp_a`／`tmp_b`／`tmp_o` 都是 `uvec2` 数组，跨距按 `uvec2` 给的 1 被当成 2 个半精度（应为 4），A 的列与 B 的行整体错开一半。现在两条路径共用同一个换算（`lower_cmat_load_store` 里按 `ptr_size_B / elem_size_B`，目标比元素还窄时按 1）。

为什么单位是目标而不是元素：GLSL 的 `cooperativeMatrixLoad` / `cooperativeMatrixStore` 里跨距与指针同量纲，ncnn 给 `uvec2` 缓冲传的行距就是"每行几个 `uvec2`"；ncnn 只为 Adreno（vendor 0x5143）乘 2 绕开它的偏差，Mali 一侧按目标单位直接用，说明目标单位是这些应用依赖的那一种。主机单测第 6 项按 `uvec2`／`uint` 目标执行降低后的 NIR、与精确整数和逐元素比，把这一条固定下来。

## 为什么在 NIR 一级模拟

- 比在后端发指令序列简单。后端看到的是已分块、已打包的 NIR，模拟只需按线程号取数与乘加；要发硬件序列则要自己管寄存器、打包与 K 的循环。
- 可以在电脑上检查。模拟后的 NIR 能在主机单测里数洗牌与乘加的条数，按 v10 编一遍机器码；后端实现只能在开发板上验证。
- 保留上游的块布局。以后上游的降低改动（新的形状、新的打包规则）可以直接合入，模拟只跟着改线程号公式。

对照：lavapipe 的通用写法（`src/gallium/frontends/lavapipe/nir/lvp_nir_lower_cooperative_matrix.c`）让每个线程持有整行，用 `read_invocation` 读别的线程的值。那与上游 PanVK 的布局不同，要另写一套读写与打包，所以不采用。

每次乘加 8 次洗牌（A、B 各 4 次）。Valhall 上 `nir_shuffle` 编成 `CLPER`（`src/panfrost/compiler/bifrost/test/test-shuffle-clper.c`）。

## 精度

- fp16：两个半精度相乘的乘积在 f32 里精确（最多 22 位有效位），所以先换成 f32 再乘，累加按 f32 舍入。MMUL 的 v2f16 变体如何在内部累加没有公开说明，模拟与硬件的舍入次序可能不同；规范只要求乘积的类型与精度，逐位相同不作要求。
- fp32：每条乘加一次 `ffma`，与 MMUL 的 f32 变体同为"乘加一次舍入"，但两者的累加次序（K 的切片顺序）相同，结果一致。
- 8 位整数：`sdot_4x8_iadd` / `udot_4x8_uadd` 的整数结果精确，与 v4s8/v4u8 的 MMUL 相同；累加器是 32 位整数。
- 累加器的溢出行为按 NIR 的整数运算，不依赖硬件的饱和设置。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| v10 在 NIR 一级把 `cmat_muladd_pan` 换成子组洗牌加标量乘加 | 后端只见到已分块、已打包的 NIR，模拟只需按线程号取数与乘加；可在电脑上数洗牌与乘加条数，并按 v10 编一遍机器码 | 在后端发 MMUL 指令序列：要自己管寄存器、打包与 K 的循环，只能在开发板上验证 | `panvk_nir_lower_cmat_emul.c`；`bifrost_compile.c` |
| 保留上游 PanVK 的 4×4 块与读写布局 | 读写不必另写一套；上游降低改动（新形状、新打包规则）可直接合入 | lavapipe 的整行持有与 `read_invocation`：布局不同，要另写读写与打包 | `panvk_nir_lower_cooperative_matrix.c` 的 `lower_cmat_load_store` |
| v11 及以后保留 `cmat_muladd_pan` 由后端发 MMUL，v10 上遇到这条指令断言 | 两代指令不同，不能静默把 v10 编成错误的机器码 | 所有架构都走模拟：v11 丢掉 MMUL | `bifrost_compile.c` |
| v10 缺省不报 `VK_KHR_cooperative_matrix`，`RK_VK_CMAT=1` 才报 | 模拟的一条 4×4×4 fp16 乘加要二十条左右的指令（8 次 CLPER、半字拆包、4 次 ffma）才顶一条 MMUL，应用换到这条路上比它们自己的向量内核慢一到两个量级；v11 有 MMUL，仍缺省报出 | 缺省报出：ncnn 与 llama.cpp 的协作矩阵后端起用时反而更慢，正确性问题的暴露面也变大 | `panvk_cmat_switch.h`；开发板上 ncnn 实测慢一到两个量级 |

## 前提与边界

- 子组大小 16。线程号公式按 4×4 网格写死；v9 起 `pan_subgroup_size` 恒为 16，函数里对它加断言，防止以后改开时静默算错。
- 协作矩阵指令按规范只在子组一致的控制流里执行；工作组大小不是 16 的倍数时末尾子组不满，结果未定义。规范与一致性测试都用满子组。
- 只在计算阶段；其它阶段的着色器不进入本降低。
- v11 及以后保留 `cmat_muladd_pan`，由 `bifrost_compile.c` 直接发 MMUL；v10 上 `bifrost_compile.c` 遇到这条指令按内部错误断言，不静默编成错误的机器码。
