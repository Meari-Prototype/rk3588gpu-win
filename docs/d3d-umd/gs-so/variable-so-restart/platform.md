# 可变输出数量的流输出与邻接条带重启的外部规则

本文件写 D3D 运行时对切断与统计的规则，以及 Mali-G610 一侧的实现事实。本项目的设计见 [design.md](design.md)。

## D3D 运行时

| 规则 | 内容 | 依据 |
|---|---|---|
| 输出图元数量运行时定 | 几何着色器每次调用发出 0 个或多个图元。条带用 `cut` 结束，字节码的 `cut` 翻成 TGSI 的 `END_PRIM` | `ShaderTGSI.c` 的几何着色器指令翻译 |
| 切断值随索引格式定 | 16 位索引的切断值是 `0xffff`，32 位是 `0xffffffff`。取值定义见 [D3D 运行时的绘制与流输出 DDI 约定](../../../external/d3d-runtime/draw-ddi.md)，D3D 用户态驱动只从索引格式得出这个值 | `[SDK: um/d3d10umddi.h:8099-8100]`；`InputAssembly.cpp` 的 `IaSetIndexBuffer` |
| 带索引的绘制都置切断标志 | D3D 的接口上没有图元重启开关，见 [D3D 运行时的绘制与流输出 DDI 约定](../../../external/d3d-runtime/draw-ddi.md)。驱动对带索引的绘制一律置切断标志，并带上按格式定的切断值 | `Draw.cpp` 的 `DrawIndexed` 与 `DrawIndexedInstanced` |
| 邻接条带可含切断索引 | 切断处断开成两条条带，每段自己重数奇偶。本模块的做法见 [design.md](design.md) 的 `D3D-GSSO-VSO-RST` 一节，规则见[邻接图元](../adjacency/platform.md)（`D3D-GSSO-ADJ`） | 探针 `d3d11probe.c` 的 `gs_adj_strip_restart` |
| 流输出统计按图元计 | 两个图元数与溢出谓词见 [D3D 运行时的绘制与流输出 DDI 约定](../../../external/d3d-runtime/draw-ddi.md) | `[SDK: um/d3d10umddi.h:1104-1108]` |

## Mali-G610 与 panfrost

| 事实 | 内容 | 依据 |
|---|---|---|
| 没有几何着色器阶段 | 硬件只在顶点着色器里按顶点执行程序 | `pan_gs.c` 的文件头说明 |
| 没有硬件前缀和 | 图元计数与前缀和都是计算程序，读改写同一块全局内存 | `[推断]`，依据 `panlib_gs_prefix_sum`（`src/panfrost/libpan/geometry.cl`）与 `csf_gs_prefix_sum` 都用计算作业执行 |
| GPU 内的写后读要显式屏障 | 计算程序写完全局内存后，下一级派发前要等它写完并失效缓存 | `pan_csf.c` 的 `csf_xfb_barrier` |
