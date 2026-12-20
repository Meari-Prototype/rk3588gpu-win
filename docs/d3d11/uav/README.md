---
id: D11-UAV
title: 可读写资源
paths: []
---
# 可读写资源

可读写资源的六个小模块都已接通：资源侧的结构步长与原始缓冲、视图对象、计算侧与输出合并侧的绑定、清除、计数器与格式能力位。11.0 新增段里与可读写资源有关的入口已全部换成真实现；剩下的 13 个拒绝槽都是延迟上下文与命令列表一类（外壳与域、间接绘制与可读写资源的入口都已换成真实现），见 [D3D11.1 接口 › 11.0 新增段的拒绝桩](../../d3d-umd/loading/d3d11-1/design.md#D3D-LOAD-D111-STUB%2011.0%20新增段的拒绝桩)。本中模块收可读写资源的六个小模块：结构化与原始缓冲、视图对象、绑定、清除、计数器、格式能力位。这里写六者怎样配合、共用哪些事实、边界在哪里。

## 总体介绍

六个小模块按一个视图的生命周期配合：

1. [结构化与原始缓冲](buffers/README.md)（`D11-UAV-BUF`）：提供资源侧的结构步长与原始缓冲。
2. [视图对象](views/README.md)（`D11-UAV-VIEW`）：指向缓冲或纹理，并记上追加与计数标志。
3. [绑定](binding/README.md)（`D11-UAV-BIND`）：把视图放到计算侧或输出合并侧。
4. [清除](clear/README.md)（`D11-UAV-CLEAR`）与[计数器](counters/README.md)（`D11-UAV-CNT`）：处理视图上的内容。
5. [格式能力位](format-caps/README.md)（`D11-UAV-FMT`）：决定哪些格式能建视图。

### 共用的事实

| 事实 | 内容 | 依据 |
|---|---|---|
| 入口的位置 | 可读写资源视图的入口只在 D3D11.0 的函数表里；D3D10.1 的表里没有这些入口 | `[SDK: um/d3d10umddi.h:2386、:2545-2554]`、`[SDK: um/d3d10umddi.h:1855-1980]` |
| 当前报告的等级 | 缺省报告 11_1，`RK_UMD_FL11=0` 时退到 10_1；表与依据见[设备创建与功能等级](../../d3d-umd/loading/device-creation/README.md) | — |
| 等级位的编码 | 11_0 的级别值是 2，`Caps` 按 `1 << 级别` 编码 | `[SDK: um/d3d10umddi.h:7297、:7315]` |
| 硬件能力 | Mali-G610 有可读写资源与原子操作；panfrost 的 GLES 3.1 已完成 | `[参考: mesa/src/mesa-26.0.8/docs/features.txt:244]`；屏能力见[绑定](binding/README.md)的"已有支撑" |
| 64 位整数原子 | 只在 v9 及以上报告（`pan_screen.c` 的 `panfrost_init_screen_caps`） | — |
| 有类型 UAV 的格式 | 着色器只声明返回类型，元素格式由视图决定。着色器翻译的写入不带格式，浮点与归一化格式的有类型读不带格式，整数两种带 R32 格式，原子只收 `R32_UINT` 与 `R32_SINT`。规则、依据与三个使用方的核对见 [design.md](design.md) | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/store-uav-typed--sm5---asm-]` |
| `um/` 指哪里 | 依据里的 `um/` 指 `if_re/packages/Microsoft.Windows.WDK.ARM64.10.0.26100.6584/c/Include/10.0.26100.0/um/`；本机的 WDK 安装目录里没有这个头文件 | — |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 报告哪几档功能等级、建设备时收哪张表 | [设备创建与功能等级](../../d3d-umd/loading/device-creation/README.md) |
| 资源的创建、映射与上传 | [资源上传](../../d3d-umd/resources/resources-upload/README.md) |
| 格式查询的其余位 | [格式能力](../../d3d-umd/resources/formats/README.md) |
| 计算着色器与派发 | [计算着色器](../compute/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [结构化与原始缓冲](buffers/README.md)（`D11-UAV-BUF`）：资源侧的结构步长、结构化与原始缓冲、间接参数缓冲与可读写绑定。
- [视图对象](views/README.md)（`D11-UAV-VIEW`）：UAV 的建删：缓冲与各维纹理；追加与计数标志分配隐藏计数缓冲。
- [绑定](binding/README.md)（`D11-UAV-BIND`）：计算侧与输出合并侧的 UAV 绑定、槽位约定与内存屏障。
- [清除](clear/README.md)（`D11-UAV-CLEAR`）：按整数与浮点清除 UAV，按格式换算。
- [计数器](counters/README.md)（`D11-UAV-CNT`）：初始计数、CopyStructureCount 与追加、消费指令的对接。
- [格式能力位](format-caps/README.md)（`D11-UAV-FMT`）：11_x 设备逐格式报 UAV 写入与有类型读取。
<!-- docs-tree:end -->
