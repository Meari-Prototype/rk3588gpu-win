# 带索引、实例化与 DrawAuto 的外部规则

本文件写 D3D 运行时对这三种绘制形态的规则，以及 Mali-G610 一侧的实现事实。本项目的设计见 [design.md](design.md)。

## D3D 运行时

| 规则 | 内容 | 依据 |
|---|---|---|
| 索引宽度只有两种 | 16 位或 32 位，格式定义见 [D3D 运行时的绘制与流输出 DDI 约定](../../../external/d3d-runtime/draw-ddi.md)。驱动按它定索引宽度与切断值 | `[SDK: um/d3d10.h:5120-5126]`；`InputAssembly.cpp` 的 `IaSetIndexBuffer` |
| 起始索引按索引计 | `StartIndexLocation` 是索引个数，不是字节数 | `[SDK: um/d3d10.h:5082-5088]`；`Draw.cpp` 的 `DrawIndexed` |
| 基准顶点可为负 | `BaseVertexLocation` 是有符号数，加在每个索引上 | `[SDK: um/d3d10.h:5082-5088]`；`Draw.cpp` 的 `DrawIndexed` |
| 切断索引断开条带 | 切断索引的语义与"没有重启开关"的约定见 [D3D 运行时的绘制与流输出 DDI 约定](../../../external/d3d-runtime/draw-ddi.md)。驱动对带索引的绘制一律开图元重启 | `Draw.cpp` 的 `DrawIndexed` 与 `DrawIndexedInstanced` |
| 实例化带起始实例号 | `DrawInstanced` 与 `DrawIndexedInstanced` 都带 `StartInstanceLocation`，实例数与起点分开传入 | `[SDK: um/d3d10.h:5128-5138、:5140-5148]` |
| 每实例数据的步进 | 由输入元素的 `InstanceDataStepRate` 给出；为 0 时驱动记录不支持 | `InputAssembly.cpp` 的 `CreateElementLayout` |
| `SV_InstanceID` 不含起点 | 每个实例从 0 数起，起始实例号只影响取哪一份每实例数据 | `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:10085]` 伪代码的 `InstanceID` 从 0 起 |
| `SV_PrimitiveID` 每实例从 0 起 | 几何着色器看到的图元号每个实例重新从 0 数 | 探针 `d3d11probe.c` 的 `gs_instanced` |
| `DrawAuto` 没有参数 | 入参与 0 号槽的约定见 [D3D 运行时的绘制与流输出 DDI 约定](../../../external/d3d-runtime/draw-ddi.md)；顶点数由驱动按流输出目标的写入量计算 | `[SDK: um/d3d10.h:5234]`；`InputAssembly.cpp` 的 `IaSetVertexBuffers` |

- 本驱动只报告 D3D10.1 接口，索引宽度只可能是 16 位或 32 位。驱动里另有 8 位索引的分支，D3D 不会经过。代码在 `pan_gs.c` 的 `pan_gs_index_at`。

## Mali-G610 与 panfrost

| 事实 | 内容 | 依据 |
|---|---|---|
| 取属性要传入顶点号与元素号 | 计算程序取顶点属性没有硬件顶点号，两个号都要显式给出 | `pan_gs.c` 的 `panfrost_gs_vs_sw_nir` |
| 取属性按"实例操作数 / 除数"取元素 | 加在实例操作数上的起点会被一起相除，起点因此加在属性描述符的偏移上 | `pan_cmdstream.c` 的 `panfrost_pack_attribute`；PanVK 的 `emit_vs_attrib` |
