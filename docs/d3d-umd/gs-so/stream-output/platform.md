# 流输出的外部规则

本文件写 D3D 运行时对流输出与 `DrawAuto` 的要求，以及 Mali-G610 一侧的实现事实。本项目的设计见 [design.md](design.md)。

## D3D 运行时

| 规则 | 内容 | 依据 |
|---|---|---|
| 声明的字段 | 条目只有输出槽、寄存器号、寄存器掩码三项。掩码的低 4 位依次是 xyzw | `[SDK: um/d3d10umddi.h:732-737]` |
| D3D10 只有一份步长 | 整个声明只有一个 `StreamOutputStrideInBytes`，所有缓冲共用 | `[SDK: um/d3d10umddi.h:739-745]` |
| D3D11 才有每缓冲步长 | D3D11 的声明改成每缓冲步长，并多一个 `RasterizedStream` | `[SDK: um/d3d10umddi.h:1986-2002]` |
| 声明里可以有空洞 | `RegisterIndex` 为 `0xffffffff` 的条目不占输出。驱动跳过它，后面的条目依次前移 | `Shader.cpp` 的 `CreateGeometryShaderWithStreamOutput` |
| 目标的参数 | `SoSetTargets` 传入缓冲数、要清的槽数、资源与每槽偏移 | `[SDK: um/d3d10umddi.h:1436-1437]` |
| 偏移按字节 | 偏移相对缓冲起点按字节记；`-1` 表示从该缓冲已写入的末尾继续写 | `pan_context.c` 的 `panfrost_set_stream_output_targets` |
| `DrawAuto` 只看 0 号槽，顶点数按写入量计算 | 入参、0 号槽与顶点数公式见 [D3D 运行时的绘制与流输出 DDI 约定](../../../external/d3d-runtime/draw-ddi.md) | `[SDK: um/d3d10umddi.h:1418-1419]`；`InputAssembly.cpp` 的 `IaSetVertexBuffers`；`pan_cmdstream.c` 的 `panfrost_draw_auto_count` |
| 只写完整图元 | 缓冲放不下一个整图元时，这个图元一个顶点也不写；需要数照涨 | 探针 `d3d11probe.c` 的 `-so` 组核对 |
| 统计按图元计两项 | 两个图元数与溢出谓词的定义见 [D3D 运行时的绘制与流输出 DDI 约定](../../../external/d3d-runtime/draw-ddi.md)。本驱动把 CPU 与 GPU 两侧相加 | `[SDK: um/d3d10umddi.h:1104-1108]`；`pan_context.c` 的 `panfrost_get_query_result` |
| 清屏不影响流输出目标 | 应用可以在 `SoSetTargets` 与绘制之间清渲染目标，流输出目标仍然有效 | 探针 `d3d11probe.c` 的 `-so` 组；`pan_blit.c` 的流输出存取 |

- 本驱动的 10.x 接口只实现 D3D10 的声明结构（单步长、全流 0）；接口为 11.x（缺省）时另接 11.0 的入口，收每条声明的流号、每缓冲步长与 `RasterizedStream`，见[几何着色器实例化与多流](../../../d3d11/pipeline/gs-instancing-streams/design.md)（`D11-PIPE-GSIS`）。多流只在功能等级 11_0 及以上出现（缺省 11_1）。接口版本见[设备创建与功能等级](../../loading/device-creation/README.md)（`D3D-LOAD-DEV`）。
- D3D 用户态驱动把步长换算成 dwords 交给 gallium。10.x 路径全部条目都在 0 号槽时用运行时给的值，否则按各槽的分量数之和计算；11.0 路径按 `BufferStridesInBytes` 逐缓冲收。代码在 `Shader.cpp` 的 `ShaderCreateGeometryShaderWithStreamOutputCommon`。

## Mali-G610 与 panfrost

| 事实 | 内容 | 依据 |
|---|---|---|
| 没有变换反馈单元 | 顶点着色器不能直接写显存。写缓冲由一份改写为全局写的顶点着色器完成 | `pan_shader.c` 的 `panfrost_nir_clone_for_xfb` |
| 派发形态 | 这份程序由计算作业执行，网格是（顶点数，实例数），工作组 1×1×1，允许合并工作组 | `pan_csf.c` 的 `csf_launch_xfb` |
| 写入下标 | `实例号 × 顶点数 + 线程号`。线程数由 CPU 按截短后的顶点数给出 | `pan_cmdstream.c` 的 `panfrost_launch_xfb` |
| 位置的值 | 流输出写的是裁剪空间原值，不是屏幕坐标 | `pan_shader.c` 的 `panfrost_nir_clone_for_xfb` |
| 计算与 IDVS 的同步 | 两类作业都记在端点记分板槽 2；写后读要等槽 2 并失效只读缓存 | `pan_csf.c` 的 `csf_xfb_barrier` |
