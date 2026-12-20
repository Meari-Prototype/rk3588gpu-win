# 计算阶段与组内共享内存的设计

本文件写计算着色器（cs_5_0，以及翻译相同的 cs_4_0、cs_4_1）的线程组、线程编号、屏障与组内共享内存的流程、约束与设计选择。

## 概述

计算阶段的翻译状态是 `ShaderTGSI_cs.c` 的 `struct cs_xlate`，挂在 `Shader_xlate.cs` 上，每次翻译建好 `ureg` 之后由 `Shader_tgsi_cs_begin` 分配并清零。共享内存的累计字节数经 `Shader_tgsi_cs_shared_bytes` 随翻译元数据（`Shader_tgsi_info.tgsm_bytes`）交出。状态分四类：程序类型与线程组的三个维度、四个线程编号的寄存器、每个 `g#` 槽的字节偏移与步长、共享内存的累计字节数与声明状态。

各微模块的配合顺序：`D11-SM5-CS-THRD` 建线程组与编号并发出屏障；`D11-SM5-CS-TGSMD` 分配槽与基址；`D11-SM5-CS-TGSMR` 与 `D11-SM5-CS-TGSMA` 按槽的基址与步长算地址，再发共享内存指令。`g#` 的读写与原子和 `u#`、`t#` 的原始、结构化访问共用 `ShaderTGSI_uav.c` 的一份实现（`Shader_tgsi_mem_ld`、`Shader_tgsi_mem_store`、`Shader_tgsi_mem_atomic`），本文件的 `Shader_tgsi_cs_tgsm_target` 只给出 `g#` 的共享内存寄存器、声明起点与步长。

依赖的原因：

- 依赖[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）：框架没有提供分派入口时，程序不会进入本组的 `case`；程序类型放行也在框架里。
- 依赖[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/sm4/README.md)（`D3D-SHD-SM4`）：本组用它的操作数翻译与输出声明。这些不可用时 `g#` 的地址与数据源都取不到。
- 依赖[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）：`MEMBAR`、共享内存读写与原子在 `tgsi_to_nir` 一侧的落法由它维护。没有这些落法，本组发的指令过不了 `tgsi_to_nir`。
- 依赖[可读写资源的写入与原子](../uav-store-atomic/README.md)（`D11-SM5-UATOM`）：`cs_groupshared`、`cs_tgsm_32k`、`cs_tgsm_atomics` 三条语料同时写 `u0`。`u#` 的写入不可用时这几条语料整链失败，本模块的读写无法核到。
- 依赖[Mali 编译器](../../../umd-common/shader-compiler/compiler/README.md)（`UMC-CC-COMP`）：语料要求 panfrost 编出非空二进制。

## D11-SM5-CS-THRD 线程组、线程编号与同步

### 触发条件

翻译计算程序时，分派入口读到 `dcl_thread_group`、`sync`，或读到四个线程编号的操作数时进入本节。

### 线程编号

| D3D 输入 | TGSI | NIR |
|---|---|---|
| `vThreadIDInGroup`（`SV_GroupThreadID`） | `TGSI_SEMANTIC_THREAD_ID` 系统值 | `load_local_invocation_id` |
| `vThreadGroupID`（`SV_GroupID`） | `TGSI_SEMANTIC_BLOCK_ID` 系统值 | `load_workgroup_id` |
| `vThreadID`（`SV_DispatchThreadID`） | `vThreadGroupID * 线程组大小 + vThreadIDInGroup`，`.w` 置 0 | `imul`、`iadd` 与两条载入 |
| `vThreadIDInGroupFlattened`（`SV_GroupIndex`） | `x + y * 宽 + z * 宽 * 高` | 同上两条载入加 `ishl`、`iadd` |

### 流程

1. `dcl_thread_group` 先核阶段是计算阶段，再核三个维度在 1..1024 之内、总数不超过 1024。超限时回错，原因写三个维度，例如 `DCL_THREAD_GROUP (155) with thread group size 2048 x 1 x 1: each dimension is 1..1024 and the total must not exceed 1024`。
2. 三个维度存进 `cs_xlate`，并发 `TGSI_PROPERTY_CS_FIXED_BLOCK_WIDTH`、`TGSI_PROPERTY_CS_FIXED_BLOCK_HEIGHT`、`TGSI_PROPERTY_CS_FIXED_BLOCK_DEPTH` 三条属性。
3. `Shader_tgsi_cs_dcl_input` 核操作数类型与下标维数，并登记声明了 `vThreadID`、`vThreadIDInGroupFlattened` 中的哪几个。`dcl_input` 在计算阶段不发指令，两个系统值按第一次使用声明。
4. 主翻译循环每条指令进翻译之前调 `Shader_tgsi_cs_before_opcode`。读到第一条非声明指令时，它在程序顶层发出已登记的两个编号的算式，结果存进 `cs_xlate`。此时 `dcl_thread_group` 已读到：fxc 把它排在 `dcl_input` 之后，所以算式不能在 `dcl_input` 处发。
5. `Shader_tgsi_cs_input` 按操作数类型取寄存器：两个编号是系统值，两个编号读第 4 步的临时寄存器。临时寄存器不交还，后续指令不会把它当空闲寄存器复用。读没有 `dcl_input` 的这两个编号时回错，原因是 `vThreadID (operand type 32) read without dcl_input vThreadID` 一类。
6. `sync` 的四个标志位按位或进一条 `MEMBAR` 的立即数。

### 屏障

四个标志位在操作码记号里 `[SDK: um/d3d11TokenizedProgramFormat.hpp:496-501]`：

| D3D 标志 | 值 | 含义 | TGSI 位 |
|---|---|---|---|
| `D3D11_SB_SYNC_THREADS_IN_GROUP` | 0x0800 | 线程组屏障（t） | `TGSI_MEMBAR_THREAD_GROUP` |
| `D3D11_SB_SYNC_THREAD_GROUP_SHARED_MEMORY` | 0x1000 | 组内共享内存屏障（g） | `TGSI_MEMBAR_SHARED` |
| `D3D11_SB_SYNC_UNORDERED_ACCESS_VIEW_MEMORY_GROUP` | 0x2000 | UAV 的组内范围（u） | `TGSI_MEMBAR_SHADER_BUFFER`、`TGSI_MEMBAR_ATOMIC_BUFFER`、`TGSI_MEMBAR_SHADER_IMAGE` |
| `D3D11_SB_SYNC_UNORDERED_ACCESS_VIEW_MEMORY_GLOBAL` | 0x4000 | UAV 的设备范围（s） | 同 u |

规范定义四个位的含义 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 22.17.7 节 sync]`：只有 t 是线程组同步（执行屏障），且只有 t 不得放在动态流控制里；g 只是 `g#` 的内存栅栏，不同步线程；u、s 是 UAV 的内存栅栏。前端照此只对 t 发 `TGSI_MEMBAR_THREAD_GROUP`，g 只发 `TGSI_MEMBAR_SHARED`。`tgsi_to_nir` 的 `ttn_membar` 只在 `TGSI_MEMBAR_THREAD_GROUP` 置位时给 `SCOPE_WORKGROUP` 执行范围；含 g 时内存范围加 `nir_var_mem_shared`；含 u 或 s 时加 `nir_var_mem_global` 与 `nir_var_image`，内存范围取 `SCOPE_DEVICE`。

### 约束

- `vThreadIDInGroupFlattened` 的 x 变化最快，与 D3D 的线性编号一致。
- 两个计算得到的编号依赖线程组大小。没有 `dcl_thread_group` 就读它们时回错 `read before dcl_thread_group`，原因里写是哪个编号。
- 线程组大小写成 1 的维度在 NIR 里会被折成 0：`nir_lower_compute_system_values` 把已知为 1 的维度折成常量，例如 `1024,1,1` 的 `vThreadIDInGroup.y` 与 `.z` 是常量 0。
- panfrost 的屏障只按执行范围分支：`SCOPE_NONE`、`SCOPE_SUBGROUP` 只挡指令重排，`SCOPE_WORKGROUP` 发 `bi_barrier`。因此本模块从不发执行范围是设备或子组的屏障。
- 一条 `sync` 只发一条 `MEMBAR`。TGSI 的 `MEMBAR` 带五个 `TGSI_MEMBAR_*` 位，`ureg_MEMBAR` 带一个立即数源。四个位全为 0 时不发指令：D3D 规定这条指令不起作用。
- 程序里只剩声明时 panfrost 编出 0 字节，单测与普查工具都记 `pan=empty`，不算编译失败。
- g 不带执行范围：只挡调度即满足组内共享内存的可见性（panfrost 的 `bi_barrier` 只在执行范围为工作组时发，内存范围不看），分支内的 `GroupMemoryBarrier()` 不会成为执行屏障。
- `u` 按设备范围发：TGSI 的 `MEMBAR` 没有作用域位，组内范围发不出来。这是保守的过度同步，功能正确。
- `g` 与 `t` 同时出现（`GroupMemoryBarrierWithGroupSync`）时仍只发一条 `MEMBAR`。
- 图形阶段只允许 `sync_uglobal`（规范 22.17.7："In graphics shader stages, only sync_uglobal is allowed"）：只含 s 位的 `sync` 照常翻成设备范围、没有执行范围的内存屏障；含 t、g 或 u 位时回错，原因写阶段与标志值，例如 `SYNC (190) with flags 0x2000 in a pixel shader (type 0): graphics stages allow only sync_uglobal (0x4000); _t, _g and _ugroup belong to the compute stage`。
- 图形阶段出现 `dcl_thread_group` 时回错：线程组只属于计算阶段。
- 每维上限与总数上限按 D3D 的值核对，不再按硬件缩小。开发板实测 Mali-G610 报的每组线程上限是 1024，与 D3D 的上限一致。

## D11-SM5-CS-TGSMD 共享内存的声明与布局

### 触发条件

分派入口读到 `dcl_tgsm_raw` 或 `dcl_tgsm_structured` 时进入本节。

### 布局

| 声明 | 占多少字节 | 地址算法 |
|---|---|---|
| `dcl_tgsm_raw g#, bytes` | 声明里的字节数 | 读写指令的地址就是字节偏移 |
| `dcl_tgsm_structured g#, stride, count` | 步长乘个数 | 元素下标乘步长，加元素内字节偏移 |

### 流程

1. `cs_tgsm_slot` 核目标操作数是 `g#`、下标是 32 位立即数、槽号小于 32。
2. 核这个槽没有声明过，核步长与个数、字节数都不为 0。
3. 把当前累计字节数向上取整到 4 字节，记成该槽的基址，再把字节数加进累计值。访问按 32 位字进行，基址对齐后各声明的字不会跨在两个声明之间。
4. 累计值超过 32768 时回错。D3D 每组共享内存的上限是 8192 个 32 位字，即 32768 字节 `[SDK: um/d3d11.h:518]`。原因写本声明的字节数、总量与上限，例如 `DCL_TGSM_RAW (159) declares g1 with 8 bytes, total shared memory 32776 bytes exceeds the 32768-byte limit`。
5. 第一次声明时经 `ureg_DECL_memory` 声明一条共享内存，内存类型是 `TGSI_MEMORY_TYPE_SHARED`。

### 约束

- 各槽按声明出现的顺序在共享内存里排开。第 N 个声明的基址是前面所有声明的字节数之和。
- 结构化声明的字节数由解析层按步长乘个数计算，并已核过 32 位溢出。溢出时在翻译前回错，原因是 `opcode D3D11_SB_OPCODE_DCL_THREAD_GROUP_SHARED_MEMORY_STRUCTURED (160) in cs_5_0: structured shared memory size overflows`。
- 结构化声明的步长记进槽里。读写与原子据此区分原始与结构化两种地址算法。
- 翻译表留 32 个槽。声明或访问 `g32` 及以上时回错：`DCL_TGSM_RAW (159) uses g32: the translation table holds g0..g31`。
- 另外回错的边界：非计算阶段出现声明、同一槽重复声明、步长或个数为 0。
- 声明总长是累计值向上取整到 4 字节，经 `Shader_tgsi_cs_shared_bytes` 随翻译元数据（`Shader_tgsi_info.tgsm_bytes`）交出。
- TGSI 的共享内存声明只有内存类型，没有长度，`tgsi_to_nir` 按上限写 `shared_size`（32768）。建计算着色器时（`Compute.cpp` 的 `CreateComputeShader`，`ComputeState.h` 的 `ComputeNirState`）把 `nir->info.shared_size` 与 `static_shared_mem` 都改成声明总长，panfrost 按它申请每组的工作组本地存储；软件屏的 `static_shared_mem` 取同一个值。panfrost 要求 `static_shared_mem` 不小于 `wls_size`，两者取同一个值即满足。
- 申请按声明总长，所以 `g#` 的地址必须限在总长之内，见下一节。

## D11-SM5-CS-TGSMR 共享内存的读写

### 触发条件

分派入口读到 `ld_raw`、`ld_structured`、`store_raw` 或 `store_structured`，且目标操作数是 `g#` 时进入本节。

### 流程

读写与 `u#`、`t#` 共用 `ShaderTGSI_uav.c` 的一份地址换算与逐字读写（`mem_resolve`、`mem_base_address`、`mem_dword_address`），存储类别只决定寻址单位与指令。

1. 先核操作数类型、阶段、槽号与是否已声明，再核声明的形状（原始或结构化）与指令相同，不同时回错，例如 `g# was declared as raw, this instruction needs structured`。
2. 原始读取把源 0 的 `.x` 当字节偏移；结构化读取先算 `下标 * 步长 + 元素内偏移`。
3. 把该槽的基址加到字节地址上。
4. 按目的写掩码逐个分量发 `LOAD`。`g#` 的 swizzle 选的是 16 字节组里的第几个 32 位字，每选一个分量地址加 4 字节。
5. 写入核写掩码无空隙（`.x`、`.xy`、`.xyz`、`.xyzw`，与 `u#` 相同），再按写掩码逐个分量发 `STORE`，第 i 个分量的地址是基址加 `i * 4`。
6. 每个字的字节地址夹到最后一个字（声明总长 - 4）：动态地址发一条 `UMIN`，立即数地址在翻译时算出并夹取。
7. 内存操作数是 `TGSI_FILE_MEMORY`，纹理目标是 `TGSI_TEXTURE_BUFFER`，格式是 `PIPE_FORMAT_R32_UINT`。`tgsi_to_nir` 把读落成 `load_shared`，把写落成 `store_shared`，偏移按字节。

### 约束

- `g#` 上的读写按 32 位字进行，一次一个分量。
- 例：`dcl_tgsm_structured g0, 8, 4` 占 32 字节。`store_structured g0.y, l(1), l(0), v` 落在 1×8 + 0 + 4 = 12，`ld_structured r, l(1), l(0), g0.yyyy` 读同一字节。
- 未声明的槽不能按偏移 0 处理，遇到就回错。
- 夹取的依据：规范规定 `g#` 越界只使本线程组的全部共享内存内容变成未定义 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:27525-27529]`，不允许写到别的线程组。工作组本地存储按声明总长申请后，没有夹取的越界写会落进相邻线程组的存储；夹到最后一个字之后，越界访问只落在本组的共享内存里。
- `t#` 与 `u#` 的原始、结构化访问走同一份实现，按 32 位字下标寻址，见[可读写资源的读取](../uav-load/README.md)与[可读写资源的写入与原子](../uav-store-atomic/README.md)。

## D11-SM5-CS-TGSMA 共享内存的原子

### 触发条件

分派入口读到 `atomic_*` 或 `imm_atomic_*`，且目标操作数是 `g#` 时进入本节。

### 指令

| D3D 原子 | TGSI | NIR |
|---|---|---|
| `atomic_and`、`atomic_or`、`atomic_xor` | `ATOMAND`、`ATOMOR`、`ATOMXOR` | `shared_atomic` |
| `atomic_iadd` | `ATOMUADD`，数据按有符号整数解释 | `shared_atomic` |
| `atomic_imax`、`atomic_imin` | `ATOMIMAX`、`ATOMIMIN` | `shared_atomic` |
| `atomic_umax`、`atomic_umin` | `ATOMUMAX`、`ATOMUMIN` | `shared_atomic` |
| `atomic_cmp_store`、`imm_atomic_cmp_exch` | `ATOMCAS`，先比较值再写入值 | `shared_atomic_swap` |
| `imm_atomic_exch` | `ATOMXCHG` | `shared_atomic_swap` |
| `imm_atomic_*` 的其余项 | 同上面各项 | 同上面各项 |

### 流程

1. 带返回值的原子有两个目的，`g#` 在第二个。按目的个数判断是不是 `imm_` 形式。
2. 结构化槽的地址是 `元素下标 * 步长 + 元素内偏移`（地址源的 `.x`、`.y`）；原始槽的地址就是字节偏移（`.x`）。地址同样夹在声明总长之内。
3. 不带返回值的原子把结果写进一个临时寄存器后交还；带返回值的原子写到 D3D 的第一个目的操作数。
4. 比较值与写入值都取各自源的 `.x`，与 `u#` 相同。`atomic_cmp_store` 与 `imm_atomic_cmp_exch` 发四源 `ATOMCAS`，顺序是比较值、写入值。
5. 操作码到 TGSI 的映射与 `u#` 共用 `ShaderTGSI_uav.c` 的 `uav_atomic_tgsi_op` 一份，回错原因里的操作码名取 `Shader_tgsi_sm5_opcode_name`。

### 约束

- `imm_atomic_alloc`、`imm_atomic_consume` 只对 UAV 计数器有效。指向 `g#` 时回错，原因说明计数器属于 UAV。
- 目标不是 `g#` 时不由本节处理：分派处把 `u#` 的原子转给可读写资源模块。
- 非计算阶段的原子回错。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `sync` 用一条 `MEMBAR` 表达四个位 | 当照参考实现一律发 `BARRIER` 时，`tgsi_to_nir` 把它写死成工作组执行屏障加共享内存，16 种组合落成同一条 NIR，范围无从核对。因此按标志位拼 `MEMBAR` 的位掩码。 | 一律发 `BARRIER` | `Shader_tgsi_cs_sync`、`ttn_membar`（`tgsi_to_nir.c`） |
| u 也按设备内存范围发 | 当要表达组内范围时，TGSI 的 `MEMBAR` 没有作用域位，位掩码里发不出更小的范围。因此按设备范围发，功能正确，代价是过度同步。 | 给 `p_shader_tokens.h` 加作用域位 | `Shader_tgsi_cs_sync` |
| g 只给内存范围 | 规范规定 g 只是 `g#` 的内存栅栏、只有 t 同步线程；按执行屏障发时，分支内的 `GroupMemoryBarrier()` 成为非一致分支里的 `bi_barrier`，可能挂起。panvk 对工作组范围的内存屏障同样只挡调度。 | g 同时给工作组执行范围 | 规范 22.17.7；`ttn_membar`（`tgsi_to_nir.c`） |
| 线程编号按需声明系统值 | 当在 `dcl_thread_group` 时全部声明时，NIR 里会多出没用到的系统值。因此第一次用到才声明，NIR 的系统值数量与 D3D 输入一致。 | 声明时全声明 | `cs_block_id`、`cs_thread_id` |
| 计算得到的两个编号在程序顶层算一次 | TGSI 的临时寄存器不是 SSA：第一次读取时才算的话，读取落在 if 的一支里时，另一支与块外读到的是没写过的寄存器。因此在第一条非声明指令之前算一次，临时寄存器不交还。 | 第一次读取时算 | `Shader_tgsi_cs_before_opcode`、`cs_dispatch_id`、`cs_group_index` |
| 共享内存按声明总长申请，地址夹在总长之内 | 按 32 KiB 上限申请时，每组都占满工作组本地存储；只把申请改小而不约束地址，越界写会写进相邻线程组。因此申请按声明总长，`g#` 的地址夹到最后一个字。 | 按上限申请；只改申请大小 | `Compute.cpp`、`ComputeState.h`、`mem_dword_address` |
| TGSM 槽位只留 32 个 | 当按 D3D 的 8192 个寄存器开表时，每次翻译的状态多约 128 KiB，而常见着色器用不到。因此留 32 个，超出的声明回错，不静默丢弃。 | 开 8192 项的表 | `CS_MAX_TGSM`、`cs_tgsm_slot` |
