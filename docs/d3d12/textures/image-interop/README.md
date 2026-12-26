---
id: D12-TEX-INTOP
title: 图像互通
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_image.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_texture.h
  - mesa:src/panfrost/vulkan/panvk_image.c
  - mesa:src/panfrost/d3d12/d3d12_texture_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/tests/d3d12_texture_panvk_cases.c
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_api_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_api_test.cpp
---
# 图像互通

把 D3D12 的纹理建成 PanVK 的图像：修饰符（线性、u-interleaved、AFBC）、平面、大小与子资源布局都由 PanVK 的 `panvk_image_init` 决定，图像按偏移绑在堆的内存对象上。

## 职责

- 负责：在给定的 `VkImageCreateInfo` 与布局类别掩码下，回答图像的大小、内存要求的对齐、PanVK 选出的布局类别与平面数，不建 Vulkan 对象。
- 负责：建图像并把它绑到内存对象的偏移上，交出图像的 GPU 地址（内存对象的地址加偏移）；销毁图像，不改变内存对象。
- 负责：读图像的一个子资源的偏移、大小、行距、片距、层距；PanVK 选出 AFBC 时另交该子资源头部区间的起点与字节数。
- 负责：建之前先判可建（经 PanVK 的物理设备图像格式查询），判不可建时写原因、返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`；`panvk_image_init` 的返回值每次都检查。
- 负责：前端适配。把前端的建图像参数换成 `VkImageCreateInfo`，把 `VkResult` 折算成 `HRESULT`，经后端表"纹理"的四个图像入口交给前端；格式能力一项也在这张表里，规则见 [reference.md](reference.md)。
- 不负责：纹理描述的校验、维度与标志的取值范围，归[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）。
- 不负责：描述到建图像参数与布局类别掩码的换算、对齐与分配信息的合成，归[纹理布局](../layouts/README.md)（`D12-TEX-LAYT`）。
- 不负责：堆的 CPU 属性与放置方式的判定（掩码由此而来），归[堆](../../memory/heaps/README.md)（`D12-MEM-HEAP`）。
- 不负责：内存对象的导入、释放与映射，归[内存对象互通](../../memory/memory-interop/README.md)（`D12-MEM-INTOP`）；图像绑在那一节导入的内存对象上。
- 不负责：纹理对象与查询、AFBC 与放置方式的组合规则，归[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）与[放置与别名](../placed-aliasing/README.md)（`D12-TEX-ALIAS`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_image.c` | 本模块的实现：查询、建立、销毁与子资源四个图像入口，以及格式能力一项 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_texture.h`） | 内部接口的纹理一节：调用规则、所有权与五个入口的声明 |
| mesa 的 `src/panfrost/vulkan/panvk_image.c` | PanVK 的图像建立与修饰符选择（只调用，不改行为） |
| mesa 的 `src/panfrost/d3d12/d3d12_texture_panvk.c` | 前端适配：后端表五项的实现、参数换成 `VkImageCreateInfo`、返回码折算与常量相等的编译期核对 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.h` | 后端表纹理五项用到的三个信息结构（五项本身在主表，见 `d3d12_device_backend.h` 一行） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_texture_panvk_cases.c` | 内部逻辑设备上的用例，编进 `D12-PVK-DEV` |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_panvk_api_test.c`、`d3d12_panvk_api_test.cpp` | 头文件单独包含与五个入口的符号解析（C 与 C++ 各一份） |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `format_features`、`image_create`、`image_destroy`、`image_query`、`image_subresource` |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-INTOP` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：修饰符的路线、可建判定、查询与建立的流程、子资源的口径、AFBC 头部区间、失败收尾，以及设计选择。
- [reference.md](reference.md)：后端表五项的调用条件与返回值、建图像参数的换算、可转换格式表与格式列表、布局类别掩码的取值、复用的 PanVK 入口与日志行。
- [testing.md](testing.md)：电脑上的检查、`D12-PVK-DEV` 的纹理用例覆盖什么、开发板上的检查与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
