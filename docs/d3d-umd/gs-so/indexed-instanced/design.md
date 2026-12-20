# 带索引、实例化与 DrawAuto 的设计

本文件写这三种绘制形态接入几何着色器路径的做法与理由。做法见 [README.md](README.md)。

## 概述

几何着色器路径的输入装配在软件里：顶点着色器的软件变体按派发线程号取顶点，主 GS 按图元号取顶点行。有索引、实例化与 `DrawAuto` 时要改的是"每个线程该取哪个顶点、取几个"这三件事，四段程序本身不变。参考：Asahi 的 gallium 直接绘制（`agx_state.c` 的 `agx_batch_geometry_params`、`agx_draw_without_restart`）与 PanVK（`csf/panvk_vX_cmd_gs.c`）都把应用的索引缓冲地址交给 poly，在 GPU 上取索引与展开图元重启。

## D3D-GSSO-INST-IXRD GPU 取索引与图元重启展开

### 流程

1. 计划（`pan_gs.c` 的 `pan_gs_plan_init`）按 `pan_sidefx.h` 的 `pan_gs_input_assembly` 定输入拓扑与派发数：不认重启时是原拓扑、派发数 = 索引数；认重启时是分解后的列表拓扑、派发数取上界。
2. 参数上传（`panfrost_gs_plan_upload`）取索引缓冲在起始索引处的 GPU 地址与可用项数（`pan_gs_index_buffer`）。不认重启时直接填进 `poly_vertex_params` 的三项；认重启时在每批 heap 上为本笔切一段、建这一段的 `poly_heap` 描述符，并写展开内核的输入绘制命令（索引数、实例数、0、基准顶点、0）。
3. 认重启时，派发链的第一步是 `csf_gs_unroll_restart`：展开内核写展开后的索引与输出绘制命令，setup 内核按它改写两个参数缓冲（网格、索引缓冲、顶点输出缓冲、count 缓冲、输出索引缓冲与 rast 的绘制参数）。
4. 软件变体按线程号取索引（`poly_load_index_buffer`）、加 `load_first_vertex`；各级按参数缓冲里的网格丢掉多出来的线程（`pan_nir_guard_poly_threads`）；rast 的数量从参数缓冲读。

### 基准顶点为什么在 GPU 上加

属性偏移（`GLOBAL_ATTRIBUTE_OFFSET`）是无符号字段，放不进负的基准顶点，所以派发时给 0，基准顶点由软件变体加在顶点号上（`load_first_vertex` 取驱动填的 `first_vertex`），按 32 位回绕。这样 `SV_VertexID` 与属性取数用的都是"索引 + 基准顶点"，与没有几何着色器时一致。

### 图元重启为什么在 GPU 上展开

poly 的条带取窗不认识切断值，切断处段间不能连出图元，所以带切断值的条带要先切段展开成列表。展开后的数量只有 GPU 知道：派发按 CPU 的上界（不带切断时的数量）取，实际数量由 setup 内核写进参数缓冲，程序按参数缓冲里的网格丢掉多出来的线程，rast 从参数缓冲读绘制数量。CPU 不读索引，因此不需要等写索引缓冲的 GPU 工作完成，也不受索引缓冲大小限制。两个内核的分配限在本笔那一段 heap 里（段的大小按上界），不与 CPU 在同一批里切的其他块重叠。

## D3D-GSSO-INST-GRID 实例化与实例号

### 流程

1. D3D 用户态驱动把实例数与起始实例号一起交给驱动，两者分开传入。
2. `lower_gs_instancing` 把实例号与图元号接进各段的输入装配。
3. 软件变体网格是（位置数，实例数）；主 GS 网格是（图元数，实例数）；rast 的数量与实例数按形状公式给出。
4. 每实例属性的元素号等于起始实例号加"实例号除以步进率"。起始实例号乘步长加在属性描述符的偏移上，程序只把实例号交给取属性的指令，由硬件按步进率相除。
5. `SV_InstanceID` 与输出行号取派发线程的实例号，从 0 开始，不含起始实例号。
6. `SV_PrimitiveID` 取实例内的图元号，每个实例从 0 重新数。

### 起始实例号为什么加在属性描述符的偏移上

D3D11 的取址规则是：每实例数据的起点是"缓冲偏移 + 步长 × 起始实例号 + 元素偏移"，之后每过"步进率"个实例前进一个元素 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:10072]。硬件取属性时按"实例操作数 / 除数"取元素。把起始实例号加进实例操作数，加法就落在除法之前，步进率大于 1 时元素号会偏。

起始实例号因此乘步长加在每实例属性描述符的偏移上，实例操作数只给实例号。PanVK 用同一做法（`panvk_vX_cmd_draw.c` 的 `emit_vs_attrib`）。软件变体与硬件顶点处理读同一份属性描述符表，表由 `pan_cmdstream.c` 的 `panfrost_emit_vertex_data` 按绘制发出。

## D3D-GSSO-INST-AUTO DrawAuto

### 流程

1. `DrawAuto` 的 DDI 入口没有顶点数参数，D3D 用户态驱动只把 0 号槽的流输出目标交给驱动。
2. `panfrost_gs_draw_vbo` 先由 `panfrost_streamout_sync_offset` 把 GPU 偏移槽读回 CPU。
3. `panfrost_draw_auto_count` 计算出顶点数：`(目标已写到的字节 − 顶点缓冲 0 的偏移) / 步长`。
4. 顶点数为 0 时直接返回；否则按一次非索引直接绘制经过同一条几何着色器链。

### 为什么改成直接绘制

顶点数按流输出目标已写到的位置计算得出，CPU 计算完直接当作一次非索引绘制发出去，省掉 GPU 写绘制参数。带几何着色器的流输出把偏移推进在 GPU 上，计算之前要读回，这一步会等 GPU。D3D 用户态驱动没有间接绘制的入口，这条路本来也不会经过。

## 依赖的原因

- 依赖 `src/poly` 的输入装配（无文档号）：软件变体与主 GS 取顶点的公式在 poly 里，本模块只把索引缓冲交给 poly。
- 依赖 libpan 的预编译内核（`src/panfrost/libpan/geometry.cl`）：图元重启的展开与参数缓冲的改写。
- 依赖[流输出](../stream-output/README.md)（`D3D-GSSO-SO`）的写出量与偏移槽：`DrawAuto` 的顶点数取流输出目标已写到的字节；没有这套计数，`DrawAuto` 在开发板上无法验证。
- 依赖 panfrost 的批内存池（`D3D-GAL-PANF`）：参数缓冲、用户索引与展开内核的绘制命令放在这里。
- 被[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）依赖：派发链的各级网格与索引由本模块给出。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| GPU 取索引，基准顶点由软件变体加 | 照 Asahi 与 PanVK；CPU 不读索引缓冲，同批写过的索引缓冲照常画；属性偏移放不进负的基准顶点 | CPU 映射索引段拆顶点号表（要等写者、受表大小限制、条带拆列表让写外部内存的顶点着色器多执行） | `pan_gs.c` 的 `panfrost_gs_vs_sw_nir`；PanVK 的 `csf/panvk_vX_cmd_gs.c` |
| 图元重启在 GPU 上展开，派发按上界 | 展开后的数量只有 GPU 知道；setup 内核改写参数缓冲，程序按参数缓冲的网格丢掉多出来的线程 | CPU 读索引后展开（要等写者） | libpan 的 `panlib_gs_unroll_restart`、`panlib_gs_setup_indirect`；PanVK 的 `cmd_gs_launch_chain` |
| 起始实例号乘步长加在属性描述符的偏移上 | 步进率大于 1 时元素号仍是"起点 + 实例号 / 步进率"；软件变体与硬件顶点处理同一份表 | 起始实例号加在程序的实例操作数上（加法落在除法之前） | D3D11 功能规范 8.4.1 节；PanVK 的 `emit_vs_attrib`；`pan_cmdstream.c` 的 `panfrost_emit_vertex_data` |
| 每实例属性显式取 | 软件变体由计算作业执行，取属性要显式给出顶点号与元素号 | 靠隐式顶点属性 | `pan_gs.c` 的 `panfrost_gs_vs_sw_nir` |
| `DrawAuto` 转直接绘制 | 顶点数在 CPU 上计算得出，不必等 GPU，也不用间接绘制 | 交给 GPU 写绘制参数 | `pan_cmdstream.c` 的 `panfrost_draw_auto_count` |
