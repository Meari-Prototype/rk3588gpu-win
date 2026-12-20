---
id: D12-LAYR
title: 系统组件验证
paths: []
---
# 系统组件验证

这些小模块验证系统与第三方组件在本项目适配器上的行为，多数不写驱动代码。DirectML 与 OpenCLOn12 用计算路径，D3D11On12 与 D3D9On12、WebGPU、GLOn12 与 Dozen、PIX 用图形路径。共用数据：都要求 D3D12 设备能建成；判读用同一次设备建立与同一套结果比对。边界：驱动侧应为这些组件提供什么归各功能模块；映射层与浏览器自身的实现归系统或第三方。每个小模块有一组探针、页面或脚本，能在电脑上自检，并在开发板上按固定结果行判定。

D3D12 用户态驱动缺省打开，这些组件直接使用本驱动；D3D11On12、D3D9On12、Dawn 与 Dozen 要 11_0 及以上的设备：功能等级的缺省上限就是 11_0，已满足；开发板脚本另设 `RK_D3D12_LEVEL=11_0`，开关只作上限，与缺省相同。

## 下级模块

<!-- docs-tree:begin -->
- [DirectML 与 Windows ML](directml/README.md)（`D12-LAYR-DML`）：DirectML 示例与 ONNX Runtime 的 DirectML 后端在本 GPU 上运行，结果与 CPU 一致。
- [OpenCLOn12](opencl-on12/README.md)（`D12-LAYR-CLON`）：兼容包列出本项目适配器，运行一个内核。
- [GLOn12 与 Dozen](gl-vk-on12/README.md)（`D12-LAYR-GLVK`）：装兼容包后原生 OpenGL、Vulkan 驱动不被盖过。
- [D3D11On12 与 D3D9On12](on12/README.md)（`D12-LAYR-ON12`）：D3D11On12 清屏；D3D9 探针经 D3D9On12 运行。
- [WebGPU](webgpu/README.md)（`D12-LAYR-WGPU`）：Edge 打开 WebGPU 画三角形，Linkr 截图判读。
- [PIX](pix/README.md)（`D12-LAYR-PIX`）：PIX 抓帧与回放。
<!-- docs-tree:end -->
