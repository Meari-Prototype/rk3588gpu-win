# 资源访问降低的故障排查

上级：[资源访问降低](README.md)。本文件按"现象 → 原因 → 怎么查 → 处理"记录资源绑定映射导致的翻译失败。映射规则见 [design.md](design.md) 的"映射表"。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 驱动日志 `d3d12_shader_dxil_translate: convert failed: dxil_spv_result=-2, … reason=SSBO offset buffer must be a bindless buffer.`，随后 `pfnCreatePipelineState: translate failed: … E_INVALIDARG (0x80070057) returned to the runtime`。典型来源是 DirectML 的半精度计算着色器（`cs_6_2`，缓冲是元素为 `half` 的结构化缓冲） | 结构化缓冲的步长不是 4 的倍数时，翻译库为它读偏移数组，并要求 `offset_binding.bindless.use_heap` 为假；偏移绑定按堆填（`use_heap` 为真）时翻译库中止 | 看着色器的缓冲种类与步长（`dxc -dumpbin` 的 Resource Bindings 一表与 `rawBufferLoad` 的 alignment）；单测 `d3d12_dxil_bindings_test` 核对 `offset_binding` 的四项取值，`d3d12_shader_dxil_test` 的第 21 项按开发板实测的根签名形状翻译同类着色器 | 偏移绑定只填 `set = 2`、`binding = 0`、类型 SSBO，`use_heap` 为假，堆内偏移与根常量字为 0（`d3d12_dxil_bindings.h` 的 `d3d12_dxil_bindings_fill_offset`）；计数器绑定仍在堆里。依据见 [design.md](design.md) 的"翻译库在堆模式下怎样读辅助数组" |
