# 渲染通道推断的排障

本文件写渲染通道推断在开发板上出过的问题：现象、原因与处理。原理见[设计](design.md)，测试项见[测试](testing.md)。

- 文档号：`D12-RT-PASS`。

| 现象 | 原因 | 处理 |
|---|---|---|
| 只绑 UAV、不绑渲染目标与深度模板的绘制之后设备移除（`removed=0x887a0006`）。用户态驱动日志 `rendering pass opened: color slots 0, depth stencil 0, area 16384x16384, layers 256, view mask 0x00000000`，内核日志 `heap: … not grown (chunk limit reached): 64 of 64 chunks` 之后 `unhandled page fault … at va 0000000000000000`（开发板实测） | 无附件通道按设备上限开成 256 层，平铺器为每层建分块列表，把平铺器堆用满；PanVK 的增量渲染随后读了地址 0。PanVK 改了增量渲染的四处之后页错误不再出现，同样的 256 层通道改为增量渲染反复进行、提交超时、设备移除，原因未定（细节见[图形命令的排障](../../../vulkan/commands/graphics/troubleshooting.md)第 1 节） | 没有附件、管线不写层号也不带视图实例化时通道层数取 1，写层号或带视图实例化时取 256（设计的"无附件通道的层数"）。日志里的 `layers` 应为 1。写层号的管线仍开 256 层，堆用满后走 PanVK 的增量渲染 |
