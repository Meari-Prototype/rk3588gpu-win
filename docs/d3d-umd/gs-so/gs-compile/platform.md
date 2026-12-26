# 几何着色器的外部规则

本文件写 D3D 运行时对几何着色器的要求，以及 Mali-G610 一侧的实现事实。本项目的设计见 [design.md](design.md)。

## D3D 运行时

| 规则 | 内容 | 依据 |
|---|---|---|
| 几何着色器是可选阶段 | 函数表里创建、绑定、删除几何着色器各有一个入口。驱动不填就是空指针，运行时按不支持处理 | `[SDK: um/d3d10umddi.h:1737-1741、:1672]` |
| 创建只传入字节码与签名 | `CreateGeometryShader` 传入字节码和输入输出签名。最大输出顶点数写在字节码里，不单独传 | `[SDK: um/d3d10umddi.h:1547-1554]` |
| 输入装配要与着色器一致 | 运行时保证输入装配的拓扑与几何着色器的输入图元一致。不一致时驱动按未定义处理 | `pan_gs.c` 的 `panfrost_gs_draw_supported`。输入是细分输出时 IA 拓扑是补丁列表、比的是细分输出的图元，同一判定在 `pan_gs.c` 的 `pan_gs_plan_init` |
| 单次调用有输出上限 | 一次调用最多 1024 个输出顶点、合计 1024 个标量分量。驱动按这个上限报告能力位 | `pan_screen.c` 的 `panfrost_init_shader_caps`；探针 `d3d11probe.c` 的 `-gs` 组核对读回值 |
| 只有一条流 | D3D10 的几何着色器只有流 0 | `pan_screen.c` 的 `panfrost_init_shader_caps`；`pan_gs.c` 的 `panfrost_gs_plan_upload` |
| 创建失败只能返回约定的错误码 | 运行时对建对象入口的返回值有约定，见 [D3D 运行时](../../../external/d3d-runtime/README.md)的"建对象入口的错误码"一节。本驱动翻译不出来时返回 `E_OUTOFMEMORY` | `Shader.cpp` 的 `CreateGeometryShader` |

- 本驱动只报告 D3D10.1 接口，使用 D3D10 的几何着色器入口。接口版本见[设备创建与功能等级](../../loading/device-creation/README.md)（`D3D-LOAD-DEV`）。

## Mali-G610 与 panfrost

| 事实 | 内容 | 依据 |
|---|---|---|
| 没有几何着色器阶段 | 硬件只在顶点着色器里按顶点执行程序，没有图元级的可编程阶段 | `pan_gs.c` 的文件头说明 |
| 计算与绘制的同步 | 计算作业与 IDVS 绘制都记在端点记分板槽 2。上一级写、下一级读取时，要等槽 2 并失效只读缓存 | `pan_csf.c` 的 `csf_xfb_barrier` |
| 工作组大小 | 计算派发按 64 线程一个工作组，允许合并工作组。多出来的线程由程序自己返回 | `pan_gs.h` 的工作组大小与 `panfrost_gs_guard_threads` |
| IDVS 会执行两段 | 位置段与 varying 段都执行同一份顶点着色器。含副作用的写只在位置段执行，见[几何着色器加流输出](../gs-with-so/README.md)的"流输出只在位置段写一次"一节 | `pan_gs.c` 的 `guard_rast_xfb_stage` |
| 越界地址的行为 | 驱动专用的越界地址读到 0、写入被丢弃。poly 的只读汇点使用这个地址 | `pan_gs.c` 的 `lower_ro_to_rw` |
| 线程本地存储 | 各段程序共用本批次的线程本地存储，取各段（含软件变体与 count）里最大的一个 | `pan_cmdstream_gs.c` 的 `panfrost_gs_single_draw` |
