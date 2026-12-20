---
id: D12-PVK
title: PanVK 后端接口
paths: []
---
# PanVK 后端接口

本模块把 PanVK 变成 D3D12 前端可以直接调用的后端。静态链接把 PanVK 编进同一份 DLL，回调传输决定内存与队列操作走哪套回调。内部设备决定不经 Vulkan 加载器如何创建 PanVK 设备。内部接口规定前端可以调用哪些函数、哪些对象只读。共用数据是 D3D12 运行时给的句柄、核心层回调与内核回调，以及 PanVK 的设备、队列与内存对象。边界：本模块不实现 D3D12 的 DDI，也不改 PanVK 的算法与命令流；Vulkan 驱动自己的加载与呈现路径归 Vulkan 驱动。D3D12 前端经上述四部分做到建 D3D12 设备这一步：适配器枚举、能力回答、版本协商、五张函数表的填写、根签名布局，以及设备的创建与销毁都可用。命令列表的录制、作业提交与呈现已经可用，图形与计算绘制能出图。

## 下级模块

<!-- docs-tree:begin -->
- [静态链接](static-link/README.md)（`D12-PVK-LINK`）：PanVK 编成静态库，供 Vulkan 驱动与 D3D12 驱动共用。
- [D3D12 回调传输](transport/README.md)（`D12-PVK-XPORT`）：分配、上下文、分页队列、驻留与让出改走 D3D12 核心层回调，其余沿用内核回调。
- [内部设备](device-mode/README.md)（`D12-PVK-DEV`）：由 D3D12 运行时句柄建 kmod 设备与内部的 PanVK 设备，不经 Vulkan 加载器。
- [内部接口](internal-api/README.md)（`D12-PVK-API`）：D3D12 前端可调用的 PanVK 函数与只读规则。
<!-- docs-tree:end -->
