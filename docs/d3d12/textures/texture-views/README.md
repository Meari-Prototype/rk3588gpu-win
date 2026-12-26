---
id: D12-TEX-TVIEW
title: 纹理视图
paths:
  - mesa:src/panfrost/d3d12/d3d12_texture_view_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture_view.c
  - mesa:src/panfrost/d3d12/d3d12_buffer_view.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_view.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_texture.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 纹理视图

纹理的 SRV、UAV 与 RTV、DSV 的 CPU 侧描述。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_texture_view_rules.h` | 本模块的规则：SRV、UAV、RTV、DSV 描述到视图参数的换算与校验，视图参数的比较与最小 LOD 的定点换算 |
| mesa 的 `src/panfrost/d3d12/d3d12_texture_view.c`、`.h` | 本模块的视图缓存：纹理对象内嵌的视图表，按视图参数查表，没有时经后端建出并插入，销毁纹理时在拆图像之前拆全部视图；视图参数与资源到建视图参数的换算（`d3d12_texture_view_image_params`，四种视图共用）；`pfnCreateRenderTargetView` 与 `pfnCreateDepthStencilView` 两个设备核心表入口，把 56 字节的目标视图载荷写进 RTV、DSV 堆的记录 |
| mesa 的 `src/panfrost/d3d12/d3d12_buffer_view.c` | SRV 与 UAV 入口的纹理维度：先换算视图参数，经视图缓存取视图，把描述与辅助字节（全 0）写进记录，另写 16 字节视图参数 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_view.c` | 本模块 PanVK 一侧的实现：经设备分发表建拆 `VkImageView`，交出两份 32 字节硬件描述 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_texture.h`） | 内部接口的纹理一节：视图参数与描述的结构、两项入口的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `image_view_create`、`image_view_destroy` |

- 表中路径相对 mesa 源码树的根目录。

## 本目录的文件

- [design.md](design.md)：规则——视图参数的字段与缓存键、校验次序、四种描述的换算、分量映射、最小 LOD 与 UAV 计数器的位置；编码——一条建视图的路、两份 32 字节描述、最小 LOD 与 z 片、只编一个架构的依据、深度模板图像的视图格式口径、维度与范围的核对、所有权与次序；视图缓存——键、锁、插入与失败、销毁次序与资源生命周期、给四种视图的接口、视图维度、aspect、分量与用途的换算表；RTV、DSV 的 56 字节载荷与入口；设计选择。
- [reference.md](reference.md)：后端表的两项、视图参数与两份描述的字段、RTV 与 DSV 两项入口与载荷布局、失败与日志行、次序与所有权。
- [testing.md](testing.md)：电脑上的检查——视图缓存的用例、视图参数换算的用例、着色器可见堆与 CPU 侧堆的记录写入、RTV 与 DSV 的载荷用例、拒绝的取值与自测命令。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
