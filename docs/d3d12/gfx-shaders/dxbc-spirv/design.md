# DXBC 翻译接入的设计

上级：[DXBC 翻译接入](README.md)。接口与日志行见 [reference.md](reference.md)。

## 翻译分两步取解析结果与共用部分

`translate_impl` 按字节码种类取解析结果，之后的一切两条字节码完全相同：

| 步骤 | DXIL | DXBC | 位置 |
|---|---|---|---|
| 前置校验 | 位码指针与长度 | 令牌流指针与长度、两组签名条目；计算入口要求种类为计算（5），图形入口要求种类为像素（0）或顶点（1） | `d3d12_shader_dxil.c` 的 `translate_impl` |
| 取解析结果 | `dxil_spv_parse_dxil`（位码直接解析） | `d3d12_shader_dxbc_build` 合成容器，再 `dxil_spv_parse_dxil_blob` | 前者在 `translate_impl`，后者在 `d3d12_shader_dxbc.c` |
| 系统值检查（图形阶段） | 按 DDI 签名条目的 `SystemValue` 与图形能力判 | 同左 | 图形管线状态在翻译之前调 `d3d12_shader_dxil_check_gfx_sysvals`，两种字节码同一张表 |
| 共用部分 | 建立转换器、通用选项、根签名设置、像素选项、四个重映射回调、顶点输入的位置号回调（回输入寄存器号）、转换、取 SPIR-V 与入口名、取工作组 | 同左 | `translate_impl` 的后半段 |

两次解析都在同一处打开翻译库的线程分配器上下文并挂日志回调，因为共用部分的每一个翻译库调用都要在这个上下文里。分界选在"解析结果已取到"这一点，是因为此后的调用只依赖 `dxil_spv_parsed_blob`，与字节码种类无关；把共用部分抽成一个函数而让两个入口各自解析，会要求新文件看得见翻译库的 blob 类型与日志上下文，把翻译库的头文件带进 `d3d12_shader_dxil.h` 的每个使用方。共用部分留在 `d3d12_shader_dxil.c` 里，DXBC 入口只转交（`d3d12_shader_dxil_translate_dxbc`），跨文件的接口因此只有容器合成一个。

## 为什么临时合成容器

翻译库的入口 `dxil_spv_parse_dxil_blob` 收的是整段 DXBC 容器 [参考: subprojects/dxil-spirv/dxil_spirv_c.cpp:440-481]：它先解析容器头与部件表，见到 `SHDR` 或 `SHEX` 部件就把代码交给 dxbc-spirv 的 SM 4/5 前端 [参考: subprojects/dxil-spirv/dxil_spirv_c.cpp:458]。驱动手上没有容器：着色器对象只复制令牌流（运行时可能直接交令牌流，也可能交容器，容器头不进对象）。因此翻译前合成一个容器，比让翻译库直接吃令牌流少改一处外部库。

容器不存进着色器对象，每次翻译临时合成，翻译结束即释放：

- 着色器对象要小而稳定：签名条目是 DDI 参数，令牌流是代码副本，两者都在对象里；容器是这两样的派生物，存进去要按"签名部件 + 令牌流 + 头"重算私有内存，而且签名部件的字节数取决于合成规则，改规则就改对象布局。
- 容器里的摘要取 DDI 的 `ShaderCodeHash`，翻译库解析时不核摘要（dxbc-spirv 的 `parseHeader` 只核 `DXBC` 标记、总大小与部件范围，`validateHash` 不在解析路径上）。
- 合成一次的成本是两次签名部件写出与一次拷贝，与一次翻译相比可以忽略。

## 容器里放什么

部件次序是 `ISG1`、`OSG1`、程序数据：签名条目先经 `d3d12_dxbc_signature_write` 写成部件字节（条目数为 0 时也写 16 字节的空部件），再由 `d3d12_dxbc_container_write` 与令牌流装在一起。程序数据的标签按令牌流主版本取：SM 5.x 写 `SHEX`，SM 4.x 写 `SHDR`；翻译库两种都认，查找次序是先 `SHEX` 后 `SHDR` [参考: subprojects/dxbc-spirv/dxbc/dxbc_container.cpp:141-148]。

容器里没有 `RDEF`、`STAT`、`HASH`、`PSV0`、`RTS0` 等部件，也不需要它们：dxil-spirv 解析容器时对这些部件的分支直接跳过 [参考: subprojects/dxil-spirv/dxil_parser.cpp:470-545]，dxbc-spirv 只按标签取输入签名、输出签名、patch 常量签名与代码四种部件 [参考: subprojects/dxbc-spirv/dxbc/dxbc_container.cpp:108-153]。签名部件缺失时该前端按空签名处理 [参考: subprojects/dxbc-spirv/dxbc/dxbc_io_map.cpp:2223]，驱动仍然写出空部件而不是省略：容器里有无签名部件这件事不影响翻译结果，写出空部件让容器形状固定，单测与落盘的结果可以逐字段核对。

计算着色器的两组签名都是 0 项，容器里那两份部件因此各 16 字节。SM 5.1 的资源空间不在容器里：它由令牌流中 `dcl_*` 指令的最后一个立即数给出（[参考: subprojects/dxbc-spirv/dxbc/dxbc_resources.cpp:577-592] 的 `regSpace`），翻译库从指令里读，驱动不需要为它新增部件。

外壳与域阶段的 `PSG1` 由合成一路产出：图形的 DXBC 翻译入口为外壳与域把第三组补丁常量签名条目合成 `PSG1` 部件（部件次序是 `ISG1`、`OSG1`、`PSG1`（有则加）、程序数据），容器合成函数按 `patch_signature` 是否为 NULL 决定部件数。DXBC 的外壳与域建着色器入口已实现（归[外壳与域着色器](../../gs-tess-so/tessellation/README.md)，翻译归[图形阶段编译](../stage-compile/README.md)，`D12-GSH-COMP`），签名的来源是着色器对象里的三组条目副本。

## 与 DXIL 共用一份实现，选项因此必然一致

解析结果之后的全部步骤都在 `translate_impl` 的后半段，两条字节码不各写一份：

- 通用选项、根签名设置（推常量、静态采样器）与像素阶段的三个选项只在一处设置，DXBC 不可能与 DXIL 用不同的选项。
- 四个重映射回调只在共用部分安装一次。dxbc-spirv 把 SM 5 的 `dcl_*` 声明转成与 DXIL 同形的资源声明表，回调收到的绑定结构相同（类别、种类、空间与寄存器），因此资源访问降低的映射规则（[资源访问降低（计算）](../../shaders/resource-lowering/README.md) 与 [图形资源访问降低](../gfx-lowering/README.md)）对两种字节码都适用，不需要第二套映射表。
- 结果的提取（SPIR-V、入口名、工作组）与失败行也只在一处。工作组对计算着色器来自令牌流的 `numthreads`，与 DXIL 的元数据是同一条翻译库接口；两条路径的工作组因此可以直接对照，单测正是这么核的。

为什么不做成"DXBC 一条独立路径"：两条路径的差别只有解析结果怎么来。独立路径要把选项、回调与结果提取复制一遍，两份实现迟早会分叉，而资源的绑定约定必须与 DXIL 完全一致（同一套根签名、同一套描述符集）。

## 图形阶段的两个入口

图形阶段与计算阶段一样有两个入口，DXBC 的一对与 DXIL 的一对同形：

| 阶段 | DXIL 入口 | DXBC 入口 | 多带的参数 |
|---|---|---|---|
| 计算 | `d3d12_shader_dxil_translate` | `d3d12_shader_dxbc_translate` | 着色器对象的内容（两组签名条目） |
| 顶点、像素 | `d3d12_shader_dxil_translate_gfx` | `d3d12_shader_dxbc_translate_gfx` | 着色器对象的内容、双源混合与光栅器采样数 |

两个入口都只装顶点输入的位置号回调，回输入寄存器号，与 vkd3d-proton 的 `dxil_input_remap` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d-shader/dxil.c:1600-1630]；阶段之间的输入输出不装回调，翻译库按签名里的寄存器与起始分量定位置号与分量号。DXBC 的签名条目来自合成的 `ISG1`、`OSG1`，寄存器与分量就是 DDI 条目的原值，因此与 D3D 的寄存器直连规则一致；名字（用户语义一律是 `RKS`，规则见 [DXBC 容器与签名](../dxbc-container/design.md)）只用于翻译库内部的查找，不参与两段对位。

## DXBC 的系统值检查

DXBC 与 DXIL 用同一个检查：图形管线状态在翻译之前对两组 DDI 签名条目调 `d3d12_shader_dxil_check_gfx_sysvals`，只看条目的 `SystemValue` 与内部设备的四项图形能力。`SV_Barycentrics`、`SV_ShadingRate`、`SV_CullPrimitive` 三项无条件拒绝；`SV_RenderTargetArrayIndex` 与 `SV_ViewportArrayIndex` 按翻译库要声明的 SPIR-V 能力判定，任一为所需的能力不在内部设备上时为拒绝，四项都为真时放行；其余放行（[像素着色器的系统值](../ps-sysvals/design.md)）。DDI 条目在两种字节码里相同，检查不读令牌流。不进签名的系统值与像素输入的裁剪、剔除距离由 PanVK 编译入口按 SPIR-V 能力核对。

## 拒绝

DXBC 的两个入口在共用部分的前置校验里拒绝，原因写进 `out->reason`；图形入口收到非像素与顶点的程序时把 `out->unsupported` 置真，图形管线状态据此回 `E_NOTIMPL`：

| 条件 | 入口 | 原因串 | `unsupported` |
|---|---|---|---|
| 程序为空 | 两者 | `program=NULL` | 假 |
| 程序已被拒绝 | 两者 | `shader code already rejected: <原原因>` | 假 |
| 字节码是 DXBC 而缺少签名条目 | 两者 | `shader signatures are not available for the DXBC token stream` | 假 |
| 字节码是 DXIL（交给 DXBC 入口） | 两者 | `the shader object holds a DXIL program, the DXBC entry takes DXBC token streams` | 假 |
| 计算入口收到非计算阶段 | 计算 | `compute shader: stage kind=<种类> is not compute (5)` | 假 |
| 图形入口收到非像素与顶点 | 图形 | `graphics shader: stage kind=<种类> is not built by this segment` | 真 |
| 推常量超过 64 个双字 | 两者 | `root signature push_constant_dwords=<个数> exceeds 64` | 假 |
| 容器合成失败 | 两者 | `d3d12_shader_dxbc_build` 的原因（签名部件的合成规则也在这里拒绝） | 假 |
| 翻译库解析或转换失败 | 两者 | 翻译库的第一条错误；没有时报驱动补写的原因 | 假 |

系统值检查不在这两个入口里，由图形管线状态在翻译之前做（上一节）。合成规则不接受的系统值（`D3D10_SB_NAME` 表外）在容器合成这一步拒绝。

## 失败行与落盘

DXBC 的失败行与 DXIL 同格式（阶段、`dxil_spv_result`、哈希、原因串），另写三项：

| 项 | 取值 |
|---|---|
| `bytecode=DXBC` | 字节码种类。DXIL 的行没有这一项 |
| `sm=<主>_<次>` | 令牌流版本令牌的位 7:4 与位 3:0，例如 `sm=5_0`、`sm=5_1` |
| `translator=<第一条错误>` | 失败原因所在的日志缓冲：翻译库报错时是它的第一条 ERROR 级日志；翻译库没有报错而由驱动补写原因（容器合成失败、SPIR-V 为空、内存不足一类）时是那段原因，因此可能与 `reason` 相同；缓冲为空时写 `(none)` |

三项都由程序里已有的字段得出（`d3d12_dxil_program` 的 `bytecode`、`model_major`、`model_minor` 与日志上下文），翻译入口因此不新增参数。同一阶段只写第一次失败行，其后只计数，与 DXIL 相同。

落盘开关 `RK_D3D12_DUMP_SHADERS` 恰为 `1` 时，DXIL 写整段程序（`<哈希>.dxil`），DXBC 写这次合成的容器（`<哈希>.dxbc`）：容器不存进对象，落盘是它唯一的留存处，开发板上核对运行时交来的字节与合成结果时要用。两条路径都另写 SPIR-V（`<哈希>.spv`）。容器合成失败时没有字节可写，落盘写一行原因。程序或容器在交翻译库之前写，SPIR-V 在翻译结束之后写；目录与 `RK_D3D12_DUMP_DIR` 见 [DXIL 转 NIR 的设计](../../shaders/dxil-to-nir/design.md)的"落盘"。

## 两个入口的边界

`d3d12_shader_dxbc_translate` 只接计算阶段，`d3d12_shader_dxbc_translate_gfx` 只接像素与顶点，拒绝的条件写在共用部分：

- 字节码不是 DXBC：DXBC 入口收到 DXIL 程序说明调用方分路错了，原因写出"DXBC 入口收令牌流"。
- 程序种类与入口不符：计算入口要求 5，图形入口要求 0 或 1；原因写出种类（图形入口另写出接哪两种）。
- 缺少两组签名条目（`info` 为空）：合成容器需要它们，原因写出令牌流字节数。

调用方分路在图形管线状态（[图形 PSO 组装](../../gfx-pipelines/graphics-pso/design.md)）：两段各按着色器对象的字节码种类选入口，两段的种类可以不同。

资源个数由翻译时的四个回调累计，DXBC 与 DXIL 走同一份回调，不另起一次解析。

## 设计选择

| 选择 | 理由 | 被否决的做法 |
|---|---|---|
| 翻译前临时合成容器 | 翻译库的 DXBC 入口收容器；驱动只有令牌流 | 让外部库直接吃令牌流（要改外部库） |
| 容器不进着色器对象 | 容器是令牌流与签名的派生物，存进去要按合成规则重算对象布局 | 建着色器时合成容器并存进对象 |
| 共用部分留在 `d3d12_shader_dxil.c`，DXBC 入口只转交 | 共用部分要用翻译库的 blob 类型与日志上下文，抽到新文件会把翻译库的头带进每个使用方 | 把 `translate_parsed` 暴露在头文件里 |
| 签名部件为 0 项时也写空部件 | 容器形状固定，单测与落盘可以逐字段核对；翻译库对空部件与缺部件的处理相同 | 0 项时省略部件 |
| 三项失败行的信息取自程序已有的字段 | 翻译入口不新增参数，DXIL 的入口签名不变 | 给入口加字节码种类与模型版本参数 |
| 每段程序只合成一次容器 | 资源个数由翻译时的回调累计，不另起一次解析 | 另起一次解析做反射，两处各合成一次容器 | 每段程序只解析一次的规则 |
| 图形入口与 DXIL 的图形入口同形 | 顶点输入的位置号回调、选项与结果提取都共用；管线状态只按字节码种类换一个函数指针 | 给图形入口单写一套 DXBC 选项与回调 |
| 系统值按 DDI 条目的 `SystemValue` 判，两种字节码同一张表 | DDI 条目在两种字节码里相同，不必读代码；拒绝的三项与按能力判定的两项都在签名里 | 按字节码种类各取名字（DXIL 扫反汇编文本、DXBC 扫令牌流的声明）再套白名单 | [像素着色器的系统值](../ps-sysvals/design.md) |
