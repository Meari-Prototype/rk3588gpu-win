# 绘制与流输出的 DDI 约定

本文件记 D3D10 运行时对绘制与流输出调用的约定。依据里 `um/` 指[显存让出与收回](README.md#显存让出与收回)一节列出的编译电脑上的 NuGet 包。

- 文档号：`EXT-D3RT-DRAW`。

## 带索引的绘制

| 规则 | 内容 | 依据 |
|---|---|---|
| 索引缓冲的格式只有两种 | `DXGI_FORMAT_R16_UINT` 或 `DXGI_FORMAT_R32_UINT` | `[SDK: um/d3d10.h:5119-5126]` |
| 切断值随索引格式定 | D3D 常量：16 位是 `0xffff`（`D3D10_16BIT_INDEX_STRIP_CUT_VALUE`），32 位是 `0xffffffff`（`D3D10_32BIT_INDEX_STRIP_CUT_VALUE`） | `[SDK: um/d3d10umddi.h:8099-8100]` |
| 图元重启没有开关 | 带索引的条带总以切断索引分段，前后各成一条条带；接口上没有单独的重启开关 | `[SDK: um/d3d10.h:5119-5126]` |
| 邻接条带可带切断索引 | 切断处断开成两条条带，每段自己重数奇偶。`d3d11probe` 实测如此（`mesa/tests/d3d11probe/d3d11probe.c`） | — |

## DrawAuto

| 规则 | 内容 | 依据 |
|---|---|---|
| 入口不带参数 | `DrawAuto` 没有顶点数参数，DDI 入口只收设备句柄 | `[SDK: um/d3d10.h:5234；um/d3d10umddi.h:1417-1418]` |
| 只看 0 号顶点缓冲槽 | 流输出写过的缓冲重新绑到输入装配 0 号槽后，`DrawAuto` 按它画；只支持这一个输入槽，不支持带索引与实例化 | `[网页: learn ID3D10Device::DrawAuto][SDK: um/d3d10umddi.h:1418-1419]` |
| 顶点数 | （0 号槽已写到的字节 − 顶点缓冲偏移）/ 顶点缓冲步长。`d3d11probe` 实测：WARP 与 NVIDIA 减偏移，Intel UHD 770 不减（`mesa/tests/d3d11probe/d3d11probe.c`） | — |

## 流输出统计

| 规则 | 内容 | 依据 |
|---|---|---|
| 统计按图元计 | `D3D10_DDI_QUERY_DATA_SO_STATISTICS` 提供 `NumPrimitivesWritten` 与 `PrimitivesStorageNeeded` 两个图元数 | `[SDK: um/d3d10umddi.h:1104-1108]` |
| 溢出谓词 | 任一流输出缓冲溢出即为真；溢出被系统阻止，不写坏内存。与统计一起使用，统计表明还差多少 | `[网页: learn D3D10_QUERY][SDK: um/d3d10umddi.h:1029-1030]` |

## 不写在这里

- 本项目 d3d10umd 的绘制入口与 panfrost 的实现：见[管线](../../d3d-umd/pipeline/README.md)与[几何着色器与流输出](../../d3d-umd/gs-so/README.md)。
