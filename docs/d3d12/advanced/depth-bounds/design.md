# 深度范围测试的设计

本文件写深度范围测试的语义、界限的来路、片元序言、提前深度测试的取舍、Bundle 继承，以及为什么没有参考实现。接口与日志行见 [reference.md](reference.md)。

## 语义

深度范围测试按当前深度缓冲里已存的值判定，与本次像素着色器写出的深度无关 [参考: ext-src/DirectX-Specs/d3d/DepthBoundsTest.md:42-103]：

- 当前深度在 [Min, Max] 内（含端点）的样本通过，其余丢弃。
- `Min > Max` 时一律不通过。
- 运行时把 NaN 换成 0；缺省的界限是 0 与 1。
- 没有深度缓冲时一律通过。
- 不通过的样本不写颜色、深度与模板，也不计入遮挡查询与管线统计。
- 带 `ForceEarlyDepthStencil` 时，这项检查要在像素着色器之前完成。
- 界限在执行 Bundle 前后都保留。

## 能力与状态收下

能力 1006 的 `DepthBoundsTestSupported` 在各驱动等级都回答真。字段在 `D3D12DDI_D3D12_OPTIONS_DATA_0025`（32 字节）引入，回答函数按 `DataSize` 决定写不写；更早的 `_0003` 版没有这一项。

深度模板状态里的 `DepthBoundsTestEnable` 非 0 按真收下，不再拒绝。Vulkan 固定功能的 `depthBoundsTestEnable` 仍为假：PanVK 的物理设备报 `depthBounds = false`，打开它会被校验层拒绝。测试改由片元序言完成。

## 界限的来路

界限不在管线状态里，由 `pfnOMSetDepthBounds` 在命令上给出：

1. 入口把两个浮点存进命令列表内嵌的绘制状态，置界限脏位。不钳位、不换 NaN，`Min > Max` 也原样保留；运行时已经把 NaN 换成 0。
2. 复位把界限置回缺省 0 与 1，与置脏位。
3. 绘制之前按脏位刷新：管线状态打开深度范围测试、且界限脏时，经后端表的 `cmd_set_depth_bounds` 交进当前命令缓冲；成功后清脏位。
4. 没有绑定深度模板视图时交 −FLT_MAX 与 +FLT_MAX，让固定功能的测试恒通过；列表里存的原值不变。
5. 深度模板视图的绑定有无变化时也重发界限：从没有 DSV 变成有、或有变成没有，交出去的界限要跟着换。

后端把两个浮点写进 Vulkan 的动态状态（`vk_common_CmdSetDepthBounds`）。PanVK 的绘制准备在 `MESA_VK_DYNAMIC_DS_DEPTH_BOUNDS_TEST_BOUNDS` 变脏时，把两个界限填进图形系统值末尾的 `depth_bounds` 一项。

把两个界限放在 `panvk_graphics_sysvals` 的末尾而不是插在中间：前面字段的偏移改变会让序列化的旧着色器二进制按旧偏移读系统值，必须同时递增着色器二进制格式版本。Vulkan 驱动那一档没有着色器读这个偏移，导出与行为不变。

## 片元序言

序言在片元着色器 `main` 的第一条指令之前加入，做法如下：

1. 经一个不带 `InputAttachmentIndex` 的深度输入附件变量读当前深度。PanVK 把没有下标的输入附件映射到深度附件。
2. 单采样时读一次（`SUBPASS`）；多重采样的每个样本号各读一次（`SUBPASS_MS`）。
3. 判定 `pass = !(depth < min || depth > max)`，即只有落在闭区间内才通过。`Min > Max` 时任何一个值都至少满足一个比较，判定为不通过。
4. 单采样时不通过即 `demote`。多重采样时把通过的样本位拼成掩码：着色器自己写了 `SV_Coverage` 时与它相与，没有写时新建一个输出；全为 0 时 `demote`。像素着色器写出比一个 32 位字更宽的覆盖掩码时，序言无法合成，整份着色器拒绝并写原因。
5. 序言不改深度与模板的比较、写掩码。不通过的样本被丢弃之后自然不写颜色、深度与模板，也不计入查询。

### 序言读深度的路线

序言的深度读不经描述符，只读瓦片缓冲。D3D12 的根签名里没有输入附件，序言变量也没有对应的描述符集与绑定；命令列表里不设任何描述符表时绘制同样要成立。路线如下：

1. 编译入口只在 `depth_bounds` 为真时给管线状态一份输入附件映射：颜色按恒等映射、颜色个数未知（`MESA_VK_COLOR_ATTACHMENT_COUNT_UNKNOWN`），深度与模板都不带下标（`MESA_VK_ATTACHMENT_NO_INDEX`）。序言变量不带 `InputAttachmentIndex`，读的下标是常量 0，按这份映射落到深度模板附件。
2. PanVK 的输入附件降低（`panvk_vX_nir_lower_input_attachment_loads.c`）在映射给出、下标是常量时，按 `panvk_shader.h` 的 `panvk_input_attachment_static_target` 在编译时定下目标，只生成会走到的那一支：目标是深度模板附件时只生成读瓦片缓冲的 `load_tile`，不保留经描述符取图像的读。sysval 降低对 `load_input_attachment_target_pan` 用的是同一个判定，两处的目标一致。
3. 描述符降低在输入附件降低之后、sysval 降低之前运行。它只看到读瓦片缓冲的一支，编出的片元变体用到的描述符集为空，与同一像素着色器不开深度范围时相同。
4. 绘制一侧按命令缓冲的动态输入附件映射与变体的 `input_attachment_read` 第 0 位告诉硬件着色器读深度（`panvk_cmd_draw.h` 的 `z_attachment_read`）。D3D12 前端不设输入附件映射，动态映射取 Vulkan 运行时的缺省值，与编译时给的映射逐项相同，判定结果一致。

前提：只有映射给出且下标是常量时才在编译时定目标。没有映射或下标不是常量时，降低保留两支（读瓦片缓冲与经描述符的读），由运行时的系统值选择，与上游 mesa 相同。Vulkan 驱动一档里，满足前提且映射到附件的输入附件读，编出的程序少一个不会走到的分支与对应的描述符引用；Vulkan 规范仍要求应用为输入附件绑定描述符，应用一侧没有可见的差别。

被否决的做法：

- 给序言变量配一个 D3D12 绑定布局里的集与绑定：根签名里没有输入附件，要另造私有描述符。
- 在描述符降低之前插一趟常量折叠与死代码消除：先要把目标定成常量，等于上面的第 2 条；单独插优化趟会改动全部片元着色器的编译次序。
- 在序言里另写一份瓦片读：瓦片读的写法（取样本位置、v7 的格式转换参数、`input_attachment_read` 的记账、绘制一侧的深度读标志）应只在输入附件降低一处维护。

没有像素着色器的管线状态（`DSVFormat` 不是 `UNKNOWN`、`DepthBoundsTestEnable` 为真）：补一份只有序言的空片元着色器。运行时着色器缓存不收这条管线状态；管线库把补出的像素段与顶点段一起按段存，像素段的键是码流字节数为 0 的合成键，建管线状态时按段组成 `0x10`、阶段表与各段的键比对，相符就换用、不编译（命中行 `pipeline library hit: stage composition 0x10, topology type <拓扑>, stages vertex+pixel`）。每条这样的管线状态写一行说明。

状态键：图形着色器变体键加一位 `depth_bounds`，只有 `DepthBoundsTestEnable` 为真且 `DSVFormat` 不是 `UNKNOWN` 时置真。缓存的键（着色器缓存、管线库与编译器插件共用）另在偏移 35 记两位：`0x40` 取 `depth_bounds` 且光栅化没有被流输出的 `RasterizedStream=0` 丢弃，`0x20` 再与深度写打开相与（只在 `0x40` 置位时出现）。`depth_bounds` 为假时编译路径与没有深度范围测试时逐条相同；开着深度范围测试编出的旧条目按缓存格式版本 6 拒绝。

## 提前深度测试的取舍与代价

像素着色器可以声明 `early_fragment_tests`（HLSL 的 `[earlydepthstencil]`），让深度测试在片元之前执行。序言读的是已存深度，而提前测试打开且深度写也打开时，本片元的深度写会在序言读之前发生，读到的是自己刚写的值，不是规范要求的写之前的值。

因此：管线状态打开深度范围测试、像素着色器声明提前测试、且深度写打开时，变体去掉提前测试一位。每条这样的管线状态写一行原因（管线状态句柄、`DepthWriteMask` 与"序言读的是写之前的已存深度"）。深度写关闭时保留提前测试：写不发生，序言读到的仍是已存值。

代价：这类管线状态失去提前深度剔除，深度测试在像素着色器之后执行，被遮挡的片元仍要执行像素着色器。画面正确，性能下降。取舍的依据：规范要求测试看到写之前的深度，画面正确优先于提前剔除；去掉提前测试只影响打开了深度范围测试的管线状态。

## Bundle 继承

深度范围测试的界限是命令列表状态的一部分，Bundle 内外都保留 [参考: ext-src/DirectX-Specs/d3d/DepthBoundsTest.md:67-72]：

- 直接列表的界限是 Bundle 的起始界限，Bundle 内不设界限时按它执行。
- Bundle 里设的界限在执行完 Bundle 之后留在直接列表上。
- `OMSetDepthBounds` 在 Bundle 的允许清单里，录成命令包；重放时调直接列表的同名入口，把两个浮点写回直接列表的状态。
- Bundle 开始执行时不复位界限。

## 无参考的依据

vkd3d-proton 与 DXVK 都直接使用 Vulkan 的 `depthBounds`，而 PanVK 不报这一特性，因此没有可以照的模拟实现。本驱动的做法依据以下几项：

- 规范的语义：当前深度、含端点、`Min > Max` 一律不通过、没有深度缓冲一律通过 [参考: ext-src/DirectX-Specs/d3d/DepthBoundsTest.md:42-103]。
- Mali 能在片元着色器里读瓦片缓冲中的深度：bifrost 的 `LD_TILE` 有 `z_stencil` 一种，`ARM_shader_framebuffer_fetch_depth_stencil` 与 PanVK 的深度输入附件读是同一件事。
- PanVK 报 `dynamicRenderingLocalReadDepthStencilAttachments`，本地读取深度附件可用。

序言用 `demote` 丢弃样本、多重采样用覆盖掩码：这两条也是按规范的"不通过的样本不写任何目标、不计入查询"推出来的。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用片元序言模拟，不开固定功能 | PanVK 报 `depthBounds = false`，Vulkan 没有可用的固定功能 | 报告能力为假（运行时会自己把 `OMSetDepthBounds` 换成空实现，画面失去深度范围测试） | PanVK 的物理设备特性 |
| 界限存在命令列表状态，绘制前刷新 | 界限是命令上的动态状态，不在管线状态里；只有脏时才交进命令缓冲 | 每次绘制都交（每帧多两次动态状态调用） | [参考: ext-src/DirectX-Specs/d3d/DepthBoundsTest.md:770-799] |
| 没有 DSV 时交 ±FLT_MAX | 规范要求没有深度缓冲时一律通过；保留列表原值，绑定 DSV 后重发 | 交原值（没有深度时比较结果不确定） | [参考: ext-src/DirectX-Specs/d3d/DepthBoundsTest.md:42-103] |
| 两个界限放系统值末尾 | 不改前面字段的偏移，不递增着色器二进制格式版本；Vulkan 档不读这一项 | 插在 `fs` 之后（要升版本、动更多 libpanvk 文件） | 本驱动的系统值布局 |
| 打开了深度写时去掉提前测试 | 序言必须读到本片元写之前的深度 | 保持提前测试（读到刚写的值，语义错） | [参考: ext-src/DirectX-Specs/d3d/DepthBoundsTest.md:42-103] |
| 多重采样逐样本读、合成覆盖掩码 | 每个样本的当前深度可以不同，通过的样本才写 | 只按样本 0 判整片元（部分通过的样本被错误丢弃） | [参考: ext-src/DirectX-Specs/d3d/DepthBoundsTest.md:42-103] |
| 界限在 Bundle 内外继承 | 规范把界限列为保留的状态 | Bundle 开始复位（Bundle 内不设界限时全图通过） | [参考: ext-src/DirectX-Specs/d3d/DepthBoundsTest.md:67-72] |
