# DirectML 探针的故障排查

上级：[DirectML 与 Windows ML](README.md)。本文件按"现象 → 原因 → 怎么查 → 处理"记录 DirectML 探针在本驱动上出过的问题。各步的依据见 [design.md](design.md) 的"算子编译失败时设备被移除"。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `dmlprobe` 的 `DMLP-RUN name=dml_add_f16 step=compile hr=0x887a0005`，`DMLP-REMOVED d3d12=0x887a0020 dml=0x887a0020`，`TEST dml_add_f16 FAIL step=compile hr=0x887a0005`；只在核心级设备上出现，11_0 设备上通过 | 翻译库拒绝偏移数组绑定的取值（驱动日志 `convert failed: … reason=SSBO offset buffer must be a bindless buffer.`），驱动建管线状态回 `E_INVALIDARG`，运行时随后以 `DXGI_ERROR_DRIVER_INTERNAL_ERROR` 移除设备。核心级设备没有类型化缓冲。推断核心级设备上 DirectML 交来的半精度着色器用步长 2 的结构化缓冲，翻译库只对这种缓冲读偏移数组；说明见 [design.md](design.md) 的"为什么只在核心级设备上出现" `[推断]` | 驱动日志里 `compile` 那一步的 `d3d12_shader_dxil_translate` 与 `pfnCreatePipelineState` 两行；其后的 `first seen at pfnDestroyCommandQueue` 只是驱动发现移除的地方，不是原因。驱动不设 `RK_D3D12_LEVEL` 时设备是 11_1，要复现核心级设备设 `RK_D3D12_LEVEL=core` | 见[资源访问降低](../../shaders/resource-lowering/troubleshooting.md)（`D12-DXIL-LOWER`）的故障表：偏移数组绑定不按堆填 |
