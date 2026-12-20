# SM 6.6～6.8 其它的排障

本文件按现象列出本模块在开发板上出现过的故障、原因与处理。探针各项的输入与期望见 [testing.md](testing.md)。

| 现象 | 原因 | 处理 |
|---|---|---|
| `sm68_cmp_sampler_bias` 为 `FAIL`，两项梯度采样（`SampleCmpGrad`、`SampleGrad`）的读数为不含偏置的 `0x00000000`、`0x3dcccccd`，显式 LOD 的 `SampleCmpLevel` 读数含偏置（`0x3f800000`） | Valhall 求梯度描述的 `TEX_GRADIENT` 置了 `lod_bias_disable`，梯度描述不含采样器偏置；`GRDESC` 模式的 `TEX_SINGLE` 不再加偏置，梯度采样因此完全不含采样器偏置。显式 LOD 一支由 `TEX_SINGLE` 加偏置，不受影响 | 求梯度描述的 `TEX_GRADIENT` 不置 `lod_bias_disable`，见 [Mali 编译器的设计](../../../umd-common/shader-compiler/compiler/design.md)的"梯度采样的采样器偏置"；电脑上由编译器单测 `bifrost_16bit_tex_image` 的 `txd` 用例核对指令字的位 13 |
