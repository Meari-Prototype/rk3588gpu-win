# 派发的设计

本文件写派发命令列表表项（`pfnDispatch`，下标 4）的判定与录制规则：管线状态与根签名的核对、维数的界限、根参数的上传与着色器的重绑，以及拒绝与回报；另写内部计算着色器微模块（`D12-CMD-DISP-ISH`，见"内部计算着色器"一节）。`pfnDispatch` 的实现收在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_dispatch.c`。原型 `PFND3D12DDI_DISPATCH` 是 0000 版：列表句柄加三个 `UINT` 组数 [SDK: um/d3d12umddi.h:1776-1778]。每维线程组数的上限是 65535 [SDK: um/d3d12.h:748]。

录制态的核对、命令缓冲的归属与错误回报的口径见[命令列表的设计](../command-lists/design.md)。根参数的两份状态与上传的规则（堆代数、脏标记、表偏移的换算）见[计算根参数状态](../../binding/root-arguments/design.md)；编译结果与根签名摘要的只读查询见[计算管线状态的参考](../../shaders/compute-pso/reference.md)。

## 入口与公共次序

`pfnDispatch` 只在录制态起作用。派发与拷贝、屏障等录制入口共用命令列表一方的核对，但取的是列表对象本身：根参数的上传要写两份状态，重绑的记账也在列表对象里。公共次序固定：

1. 经 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_dispatch_target` 按转换表核对录制态并取设备、当前命令缓冲与列表对象（[命令列表的设计](../command-lists/design.md)"状态转换"）。已建与已关闭写一行原因、拒绝；出错态按"忽略"接受：不写行、状态与已存的指针都不动。
2. 计算准备的核对 `d3d12_cmd_compute_check`：列表的计算根参数状态与着色器可见堆状态取得到，管线状态核对与根签名摘要核对（下两节）。
3. 维数核对（下一节）。
4. 计算准备的录制 `d3d12_cmd_compute_apply`：经 `d3d12_root_apply_compute` 上传根参数、按重绑记账经后端表的 `cmd_bind_compute_shader` 绑定（"根参数的上传与重绑"）。
5. 经后端表的 `cmd_dispatch` 录派发（同一节）。

前三步的拒绝写一行原因、忽略这一次调用，不进入出错态；第 4 步起的失败按录制中的失败处理（进入出错态，并经 `pfnSetCommandListErrorCb` 每张列表每次录制报一次）。计算准备的两步（声明在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_dispatch.h`）由派发与[间接执行](../dispatch-indirect/design.md)共用，原因行的行首与计数键是各自的入口名，行尾写 `the dispatch is skipped` 或 `the indirect execution is skipped`。

## 管线状态核对

`pfnSetPipelineState` 存下的句柄在派发时才核对是不是建成的计算管线状态：管线状态的两个只读查询核对象头里的建成标记（[计算管线状态的参考](../../shaders/compute-pso/reference.md)）。列表没有设置管线状态与存下的不是建成对象是两个原因，各写第一次、跳过这一次派发。

## 根签名摘要核对

派发核对列表当前的根签名与管线状态的根签名是不是同一布局。核对的是摘要四项（版本、参数个数、静态采样器个数、推常量双字数），不是根签名对象的指针：同一序列化内容可以建出两个根签名对象，按指针核对会错拒 [推断]。四项的比较只写在根签名模块的 `d3d12_root_signature_matches_pipeline` 里，派发、间接执行与绘制三处都调它（[根签名的参考](../../binding/root-signature/reference.md)）。列表没有设根签名（设根签名之前派发）与四项有一项不符是两个原因，各写第一次、跳过。

## 维数

任一维为 0 时什么也不做：D3D12 里空派发不是错误，绑定也不发生 [推断]。任一维超过 65535 写一行原因、跳过（三个组数是 32 位无符号，与上限比较不会溢出）。其余照录。

## 根参数的上传与重绑

`d3d12_root_apply_compute` 把两份根参数状态上传进当前命令缓冲：堆代数与已上传的不同时一次绑定三套外部描述符集，推常量有脏或表偏移变了时上传全部推常量字（[计算根参数状态](../../binding/root-arguments/design.md)"上传"）。上传失败时列表进入出错态并经 `pfnSetCommandListErrorCb` 报一次，这一次不派发；两份状态保持调用前的取值，下一次派发重新上传。

着色器的绑定按"当前命令缓冲里绑着的是哪份管线状态"记账（记账在命令列表一方）：绑定成功后记下管线状态；复位取用新命令缓冲时清空（新命令缓冲里没有绑定）；内部计算着色器的派发助手（见下面的"内部计算着色器"一节）绑了内部着色器之后清空。记账与当前管线状态不同时——第一次派发、换了管线状态，或内部计算着色器刚派过——经后端表的 `cmd_bind_compute_shader` 绑这份管线状态的编译结果（[计算管线状态的参考](../../shaders/compute-pso/reference.md)的只读查询交出），成功后记下；再经后端表的 `cmd_dispatch` 录一次派发。绑定或派发的后端缺失与失败同样进入出错态并报一次，记账只在绑定成功后更新。

## D12-CMD-DISP-ISH 内部计算着色器

微模块 `D12-CMD-DISP-ISH` 是随后六处命令共用的写入路径：缓冲 UAV 清除（`D12-CMD-UCLR`）把图案写进缓冲，带计数缓冲的间接执行（`D12-CMD-DINDR`）按计数改写参数，遮挡查询与流输出统计的汇集及二值遮挡的解析（`D12-QRY`）把各段的结果按字段求和写进堆缓冲、把堆缓冲的值归一成 0 或 1（规则见[遮挡查询的设计](../../queries-indirect/occlusion/design.md)与[查询解析的设计](../../queries-indirect/query-resolve/design.md)），预测的解析（`D12-QRY-PRED`）：`SetPredication` 把应用的 64 位值按操作解析成 32 位，写进命令池的临时缓冲（规则见[预测的设计](../../queries-indirect/predication/design.md)），以及采样器反馈的转码（`D12-RT-RSLV` 的方式 4、5，规则见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)）。这些命令都不经应用的管线状态，而是往命令缓冲里插一次内部计算着色器的派发；十八份着色器与它们的编译、销毁与派发助手收在 mesa 的 `src/panfrost/d3d12/d3d12_internal_shader.c`。

### 十八份着色器与生成

十八份 GLSL 在 `src/panfrost/d3d12/internal_shaders/`：

- `clear_buffer.comp` 把一个重复字图案写进目的缓冲自首字起的若干个 32 位字：每个线程写一个字；首尾不满一个字的字用 32 位原子与、或只写清掉的字节。元素 1、2 字节的图案由调用方先拼成 4 字节字，图案按字重复（第 i 个触碰字的图案值是 `word_unit[(phase0 + i) % pattern_words]`）。
- `indirect_count.comp` 读计数，把参数缓冲里前 `min(计数, max_commands)` 条按步长复制成目的缓冲里连续的 12 字节参数，其余条写 0,0,0：展开成固定条数的间接派发时，0,0,0 的条什么也不执行。
- `query_gather.comp` 按一张汇集表把各段的结果求和，覆盖写进堆缓冲的目的下标：每个表项一个线程；表项是目的下标、首个结果号与结果个数；一项结果的字段数由推常量给出（遮挡 1、流输出统计 2），线程对每个字段各求一次和。
- `query_binary.comp` 把遮挡堆缓冲里的一项按"非 0 即 1"归一后写进目的缓冲的一项：每个结果一个线程，读写都是 64 位。
- `predicate_resolve.comp` 一个线程：读源地址处的两个 32 位字，全为零与"取反"两者真值不同时写 0（不执行）、相同时写 1（执行），结果写进目的地址。按两个 32 位字比较，本份不声明 `Int64` 能力。
- `sfb_encode_min_mip.comp` 把 `R8_UINT` 纹理里的最小 mip 编码进 MinMip 图：按解码区域坐标取纹素，写第 60～63 位。
- `sfb_encode_min_mip_buffer.comp` 同上，源是一维字节缓冲，按字节寻址。
- `sfb_encode_mip_used.comp` 把 `R8_UINT` 纹理的每一级编码进 MipRegionUsed 图，写第 4L～4L+3 位。
- `sfb_decode_min_mip.comp` 把 MinMip 图解码到 `R8_UINT` 纹理：0 级看四邻，再逐级扫描。
- `sfb_decode_min_mip_buffer.comp` 同上，目的是字节缓冲。
- `sfb_decode_mip_used.comp` 把 MipRegionUsed 图的每一级解码到 `R8_UINT` 纹理的对应级。

六份转码着色器共用 `sfb_common.glsl` 的位定义与推常量布局，第 0 套 0 号绑定是 2 张存储图像的数组（源与目的），工作组 8×8×1。其余七份着色器（10 位紧凑面转 P010、视频处理的背景、一层与输出、视频列表的按整字拷贝、解码直方图、视频解码的按行拷贝）见各自的模块文档。

地址与参数都经推常量传入（`GL_EXT_buffer_reference` 的缓冲引用指针）。编译不在构建里做：由本机 Vulkan SDK 的 glslangValidator 离线编成 SPIR-V（Vulkan 语义、目标环境 vulkan1.3、入口名 main），码流存进 `src/panfrost/d3d12/d3d12_internal_spirv.h`（生成文件，随源入库），按小端拼成 `uint32_t` 字数组：`vk_spirv_to_nir` 按 32 位字读码流，字数组保证 4 字节对齐，字节数组不保证；大小宏仍按字节。重新生成的命令（在 mesa 源码树根执行；glslang 的路径按本机的 Vulkan SDK 写）：

```
python -I src/panfrost/d3d12/internal_shaders/gen_internal_spirv.py \
    --glslang C:\VulkanSDK\1.4.363.0\Bin\glslangValidator.exe \
    --out src/panfrost/d3d12/d3d12_internal_spirv.h
```

同一命令加 `--check` 与已提交的文件比对：退出码 0 一致、1 不一致、2 输入有错或编译失败。生成脚本从码流里读出推常量块各成员的字节偏移写进头里；单测据此与 `d3d12_internal_shader.h` 的推常量结构体逐项对照（改推常量布局要同时改 GLSL、重新生成并改结构体）。

### 编译与销毁

每台设备第一次用到时编译。查已编译的着色器只取设备级的共享锁；编译在锁外做（一次编译要数秒，持锁会拖住同一设备上取别的已编译着色器的线程），编完取独占锁登记；两个线程同时第一次用到同一份时各编一份，登记先到的一份，后到的一份销毁。经后端表的 `shader_compile` 在内部逻辑设备上编出，编译入口的推常量字节数取 `d3d12_internal_shader.h` 对应结构体的大小。编译结果记在按设备指针查的登记表里（与内部绑定布局的登记同一写法，单链表加读写锁）；编译失败不缓存，下一次用到时再试。拆设备时 `pfnDestroyDevice` 在拆 PanVK 一侧之前、也在写五类未释放计数行之前调 `d3d12_internal_shaders_destroy`：次序是先销毁内部着色器，再拆 PanVK 一侧，最后写未释放计数行；着色器对象建在内部逻辑设备上，必须早于逻辑设备拆除，内部着色器不计入五类未释放计数。

### 推常量与派发助手

推常量块与 GLSL 逐字段一致，字段的含义见 `d3d12_internal_shader.h`：clear 的图案、相位、字数与首尾保留字节数；indirect 的三个地址、步长与条数；gather 的各段结果地址、汇集表地址、堆缓冲地址、表项数与字段数；binary 的源地址、目的地址与项数；predicate_resolve 的源地址、目的地址与取反位；转码的源与目的偏移、宽高、源与目的 mip 与缓冲地址（编码 40 字节、解码 72 字节）。派发助手（`d3d12_internal_shader_dispatch_clear`、`d3d12_internal_shader_dispatch_indirect_count`、`d3d12_internal_shader_dispatch_query_gather`、`d3d12_internal_shader_dispatch_query_binary`、`d3d12_internal_shader_dispatch_predicate_resolve` 与 `d3d12_internal_shader_dispatch_sfb`）按固定次序走后端表：`cmd_bind_compute_shader` 绑内部着色器、`cmd_push_root` 推常量（计算阶段）、`cmd_dispatch` 派发（线程数 = 触碰的字数、展开的条数、汇集的表项数、归一的项数、解析的一个线程，或转码的解码宽高除以 8 向上取整，x 维排满再进 y 维，每组 64 线程，组数由 `d3d12_internal_shader_groups` 计算；转码的层号作 z）。整串成功之后把列表的重绑记账清空并调根参数状态的作废：内部派发的推常量与应用的根参数同在偏移 0，应用已写的推常量字不能再信，下一次应用的派发重新上传（"根参数的上传与重绑"一节的记账与作废）。

编译失败、后端缺失与后端失败报列表错误（进入出错态并经 `pfnSetCommandListErrorCb` 报一次），每一类的原因按"只写第一次再计数"登记。调用方的编程错误（参数为空、组数为 0）只写一行原因、回 `E_INVALIDARG`，不动列表状态。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 根签名按摘要四项核对 | 同一序列化内容可以建出两个根签名对象 | 按根签名对象的指针核对 | [推断] |
| 维数为 0 什么也不做 | D3D12 的空派发不是错误，运行时也放行 | 写原因拒绝 | [推断] |
| 重绑的记账放列表对象 | 绑定跟着命令缓冲走：复位取用新命令缓冲后要重绑，换管线状态与内部计算着色器之后也要重绑 | 每次派发都重新绑定 | [推断] |
| 不是建成的管线状态在派发时核对 | 设管线状态的入口只存指针，句柄的核对在唯一消费它的派发处做 | 设管线状态时核对建成标记 | [推断] |
| 内部着色器用 GLSL 经 glslangValidator 离线编成 SPIR-V，码流随源入库 | 运行时每台设备只编一次；HLSL 经 DXC 还要先建内部的根签名与描述符堆；PanVK 一侧用 nir_builder 要新的编译入口 | HLSL 经 DXC 编成 DXIL 再翻译；nir_builder | [推断] |
