# CSF 条件与循环辅助的设计

本文件写命令流里的条件跳过：包装录什么、包住哪些发作业的位置与不包哪些、每处用哪两个暂存寄存器、预编译内核怎样包、Vulkan 的两个入口与次级命令缓冲怎样继承、D3D12 一侧的设谓词入口，以及按缓冲计数循环的现状。接口见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 条件跳过的包装

`panvk_cond_render_begin` 与 `panvk_cond_render_end`（`csf/panvk_cond_render.h`）只依赖命令流构造器。状态是 `struct panvk_cond_render_state`：是否开（`enabled`）、是否继承（`inherited`）、谓词缓冲的 GPU 地址（`addr`）与执行条件（`exec_cond`），以及间接执行的守卫（`guard`：计数与索引格式两项）。包装一次的动作：

| 情形 | 录进命令流的指令 |
|---|---|
| 不开也不继承，守卫都不开 | 一条也不录，被包住的作业仍然发出 |
| 自己设的谓词 | 把地址写进一个 64 位暂存寄存器（`cs_move64_to`）、从该地址读 32 位值进一个 32 位暂存寄存器（`cs_load32_to`）、按执行条件开一个条件块（`cs_if_start`），被包住的作业之后闭合 |
| 继承的谓词 | 从子队列上下文的 `cond_render_flag` 读 32 位值、按 `NEQUAL` 开条件块（非零即执行） |
| 计数的守卫 | 载入计数 `c`、算 `t = UMIN32(c, i+1)`、加 `-(i+1)`，`t` 为 0 时开条件块 |
| 索引格式的守卫 | 载入 `Format`、加 `-42`，`t` 为 0 时按"32 位那一遍"或"16 位那一遍"选相等或不等的条件 |

执行条件是命令执行的条件：`VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT` 时为零才执行（`EQUAL`），否则非零才执行（`NEQUAL`）。条件块闭合的位置使跳转落在被包住的最后一条指令之后。谓词在每段被包住的作业之前取一次，因此同一段里的多条作业读同一个值；这符合规范允许的"实现可以在每条命令之前重读"。

守卫在谓词之后依次嵌套：谓词、计数、格式，结束按相反次序关。计数与格式都用调用处提供的那一对暂存寄存器（值寄存器与地址寄存器），立即数 i+1 在载入之后写进地址寄存器的低半。三者都不开时包装不录任何指令，与只有谓词时逐字相同。守卫的判定与取值见[间接执行的状态参数的设计](../../cmd-12x/indirect-state/design.md)的"守卫"。

包装宏 `panvk_cond_render` 与 `panvk_cond_render_regs` 在 `csf/panvk_cmd_buffer.h` 里，后者给调用处指定两个暂存寄存器。缺省是一对 16 号（32 位值）与 14 号（64 位地址）。这两个寄存器只用在条件跳转之前，但必须在该处不承载别的内容：被包住的作业会写一批暂存寄存器，每一处按作业的占用另选。

## 包住哪些位置与哪两个寄存器

| 发作业的位置 | 包住什么 | 暂存寄存器（值/地址） | 为什么用这个号 |
|---|---|---|---|
| `emit_idvs` | 整段 `RUN_IDVS`：这条流上共五个 `RUN_IDVS` 点，含按 tiler 描述符的多层循环与发出之后把 `TILER_CTX` 拨回第一个描述符的循环 | 13 / 14 | 追踪暂存用调用方给的号（0～3 或间接绘制的 10～13），循环计数用 17 号，外层几何与细分的间接绘制循环把 16 号当循环计数 |
| `cmd_fb_barrier` 的四处全屏绘制 | 顶点段不写位置时补的那次 `RUN_FULLSCREEN`（含重新装 IDVS 与 rast 段的整段） | 16 / 14（间接细分路径的一处用 13 / 14） | 这一处没有别的内容占这两个号：追踪暂存取其余号，外层循环的计数在前一条流上 |
| 派发（`cmd_dispatch_job`） | 一次 `RUN_COMPUTE`（含拆片之后的一批） | 16 / 14 | 发作业之前计算状态刚写过这两个号，此后到同步之前不再使用 |
| 几何（`panvk_vX_cmd_gs.c`） | 唯一一处 `RUN_COMPUTE` | 13 / 14 | 追踪暂存用 0～3 号，外层几何与细分的间接绘制循环把 16 号当循环计数 |
| 预编译内核（`dispatch_precomp`） | 一次 `RUN_COMPUTE` | 13 / 14 | 追踪暂存用 0～3 号；仅当绘制或派发录制期间置了"包住预编译内核"的标志且谓词开着时包 |

不包的位置与原因：

| 不包 | 原因 |
|---|---|
| `RUN_FRAGMENT` | 片元作业由渲染通道的收尾发；跳过它会使通道状态与子队列计数对不上 |
| 同步对象的加与等（`cs_next_iter_sb`、子系统计数、`FINISH_*`） | 这些指令推进各子队列的计数；跳过后别的子队列按录制时算好的值等待，会一直等下去 |
| 缓存冲洗与迭代计分板的记账 | 同上，且这些记账决定下一次等待的位置 |
| 查询的复制与复位 | 不在被预测的名单里，作业仍然执行；`dispatch_precomp` 的包装只对绘制与派发录制期间置的标志生效 |

被跳过的作业留下的延后同步仍然执行：它等的计分板槽里没有作业，立即完成。

## 预编译内核

绘制、几何与细分、派发在录制期间会把 `cover_precomp` 置上（`panvk_cond_render_cover_precomp_begin` 保存原值），退出时恢复。`dispatch_precomp` 是预编译内核的唯一出口：标志与条件渲染都开时它包自己的 `RUN_COMPUTE`，其余情况仍然发出。查询的复制与复位不置这个标志，它们的预编译内核不受谓词控制。

## Vulkan 的两个入口与次级命令缓冲

`panvk_per_arch(CmdBeginConditionalRenderingEXT)` 只改状态：`addr = panvk_buffer_gpu_ptr(buffer, offset)`，`enabled` 置真，执行条件按反转位取 `EQUAL` 或 `NEQUAL`。`CmdEndConditionalRenderingEXT` 只把 `enabled` 清掉。两个入口都不录指令。开始已经开着、结束没有开着都是应用的错误用法，用 `assert` 固定下来（Vulkan 的合法使用规则要求应用不这样调）。

次级命令缓冲继承调用方的谓词：`CmdExecuteCommands` 在次级命令缓冲的每条子队列流上把子队列上下文的 `cond_render_flag` 写成调用方的可执行值（没有谓词时写 1，反转的谓词翻成非零）；调用方自己也继承时不重写，由更外层写。次级命令缓冲里的包装按"继承"分支读这个标志。命令缓冲开始时清掉条件渲染状态；复位时同样清。

三条子队列的阶段映射都含 `VK_PIPELINE_STAGE_2_CONDITIONAL_RENDERING_BIT_EXT`：顶点分块子队列在 `panvk_vertex_tiler_stages` 里，片元与计算子队列在 `panvk_get_subqueue_stages` 里。谓词缓冲的读取与作业在同一子队列上，屏障按这个阶段等待。

## D3D12 一侧的设谓词入口

`panvk_d3d12_internal_cmd_set_predicate` 设与清同一份条件渲染状态，不调 Vulkan 的两个入口。D3D12 的命令缓冲因此可以按每个被预测的命令开、关谓词，区间常跨过渲染通道的开与关；而 Vulkan 的两个入口要求区间完整地在子通道里或通道外。

- `buffer` 为空：清掉 `enabled`、`inherited` 与 `cover_meta`。
- 非空：要求内部逻辑设备启用了 `conditionalRendering`、偏移按 4 字节对齐、缓冲的 GPU 地址非 0；设 `enabled`、地址与执行条件 `NEQUAL`，以及 `cover_meta`。
- 入口只读 v10 架构的命令缓冲状态；运行中的设备不是 v10 时写原因并拒绝。
- 只读查询 `panvk_d3d12_internal_cmd_predicate_for_test` 交出是否开着（含继承）、地址与 `cover_meta`，只供单测。

`inheritedConditionalRendering` 不启用：继承只给 Vulkan 的次级命令缓冲用，而 D3D12 的谓词只设在主命令缓冲上，Bundle 里的命令随调用方列表的谓词。

## meta 的关与恢复

`meta_compute_start` 与 `meta_gfx_start` 在进入时保存条件渲染状态。`cover_meta` 为假时它们关掉 `enabled` 与 `inherited`，让 meta 的作业仍然执行；结束时恢复。`cover_meta` 为真时不关，meta 的作业同样按谓词跳过。

`CmdClearAttachments` 在运行时恢复一次条件渲染状态，`panvk_vX_cmd_meta.c` 在相应入口调它。图形 meta 开通道时把 `LOAD_OP_DONT_CARE` 提为 `LOAD` 的理由与代价见[预测的设计](../predication/design.md)的"meta 覆盖"。

## 按缓冲计数循环

两种"按缓冲里的计数决定执行条数"的写法并存：

| 用途 | 写法 | 理由 |
|---|---|---|
| PanVK 的四种间接绘制 | 在 GPU 上取计数与条数上限的较小值（`cs_umin32`），用 `cs_while` 在 GPU 上循环；几何与细分的间接路径各自有循环 | `vkCmdDraw[Indexed]IndirectCount` 的语义就是取较小值；条数与循环留在 GPU 上，命令流长度与条数无关 |
| 带计数缓冲的 D3D12 间接派发 | 前端按 `MaxCommandCount` 展开条数，先经内部计算着色器 `indirect_count` 把计数之内的参数改写进命令池临时缓冲（其余条写 0,0,0），再从临时缓冲逐条录 `cmd_dispatch_indirect` | 与 vkd3d-proton 相同；PanVK 没有现成的"命令流里循环派发"写法，每次循环要重算 TLS 与工作组的系统值，还要与拆片、调用统计配合，没有参考 |
| 改列表状态的间接执行（D3D12） | 前端按 `MaxCommandCount` 逐条录一次只含一条命令的间接绘制或派发；计数与索引格式的守卫并进本模块的包装，每条命令的块由打包处补上本条命令的取值 | 状态值所在的推常量块、驱动集与寄存器由 CPU 打包，CPU 之外的循环改不了；守卫并进包装之后，全部发作业的位置与预编译内核一并受控，同步与等待留在包装之外 |

代价：派发签名的执行长度与 `MaxCommandCount` 成正比，计数很小时仍录满了条数。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 开始与结束不录指令，每次发作业之前包一段 | 区间可以跨渲染通道，也不必在每次状态变化处录指令；Vulkan 允许实现每条命令之前重读谓词 | 在开始处录一次载入、结束处录一次清 | [参考: ext-src/vulkan-docs/chapters/drawing.adoc:2091-2160]、[参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_cond_render.c] |
| 包装只住发作业的指令，同步与计数留在外面 | 跳过计数会让别的子队列一直等到不存在的作业；被跳过作业的延后同步在空计分板上立即完成 | 整段函数一起跳过 | [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_cmd_buffer.h:578-629] |
| 暂存寄存器逐处选 | 被包住的作业写一批暂存寄存器，取值必须放在该处不被覆盖的号 | 固定一对号 | 本文"包住哪些位置与哪两个寄存器" |
| 预编译内核只在绘制与派发录制期间包 | 查询的复制与复位不在被预测的名单里；它们的预编译内核仍然执行 | 一律包住预编译内核 | 本文"预编译内核" |
| 计数与索引格式的守卫并进同一个包装，排在谓词之后 | 所有发作业的位置与预编译内核自动受控，不必逐处插入；三者都不开时零指令，不改其余路径的命令流 | 每个读取处各自开条件块 | 本文"条件跳过的包装" |
| D3D12 的谓词经 PanVK 内部入口设，不走 Vulkan 的两个入口 | 区间跨通道，Vulkan 的入口要求区间完整地在子通道里或通道外 | 每个命令外围再开一个 Vulkan 条件渲染区间 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:2118-2146] |
| 带计数的派发仍由前端展开 | 没有现成的命令流循环派发写法；与 vkd3d-proton 相同 | 在 PanVK 里写命令流循环派发 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:18590-18760] |
