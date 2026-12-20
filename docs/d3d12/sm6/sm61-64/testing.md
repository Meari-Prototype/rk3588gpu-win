# SM 6.1～6.4 的测试

本文件写 6.1～6.4 三个翻译选项与 6.2 一级条件的单测、探针以及上板核对项。规则见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测组 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test.exe` | 缺省能力下翻译 `sm6_fp16` 时加反规格化保留（编号 26），`shader_denorm_preserve_float32` 置假时不加；`sm6_dot4add`（`cs_6_4`）在 `shader_integer_dot_product` 为真时加 8 位点积（编号 17），为假时不加；不接收能力的入口三个选项都不加；各种情况都能译出。重心坐标：`fragment_shader_barycentric` 为真时 `sm61_bary_ps` 译出 `SPV_KHR_fragment_shader_barycentric`、`FragmentBarycentricKHR`、`BaryCoordKHR`、`BaryCoordNoPerspKHR` 与 `PerVertexKHR`，没有 `SPV_AMD_shader_explicit_vertex_parameter`；为假时按系统值 23 拒绝，原因串与改动前相同 |
| `D12-DXIL-HOOK` | `d3d12_shader_compile_test.exe`、`d3d12_gfx_shader_compile_test.exe` | 真后端（假 kmod 设备）上 `sm6_dot4add` 按内部设备的能力译出并经 PanVK 编成非空的 Mali 二进制；`sm61_bary_*` 五份语料编成两段非空二进制并链接成功，片元段降低后没有剩下的 `load_barycentric_coord_*` 或按顶点读 |
| `D12-SM6-CAPS (rules)` | `d3d12_sm_rules_test.exe` | 架构 10 的表值分别去掉 `shaderDenormFlushToZeroFloat32` 与 `shaderDenormPreserveFloat32`，各停在 6.1 并写出对应的条件名 |
| `D12-LOAD-CAPS` | `d3d12_caps_test.exe` | 1006 的 `BarycentricsSupported`：架构 10 且几何开关打开、`DataSize=124` 时为真并写说明行；开关关闭、架构 9、`hw.valid=0` 与最高档 6.0 时各为假并写对应原因，同一原因只写一次；`DataSize=28` 的结构没有这一项，结构之后的字节不动 |
| `D12-PVK-DEV` | `d3d12_panvk_device_test.exe` | 假 kmod 设备（架构 10）且几何开关打开时 `supported_extensions.KHR_fragment_shader_barycentric` 与 `supported_features.fragmentShaderBarycentric` 为真，`triStripVertexOrderIndependentOfProvokingVertex` 为 `VK_TRUE`；`RK_VK_GS=0` 时两项为假。建成行含 `VK_KHR_fragment_shader_barycentric` 与 `fragmentShaderBarycentric=1` |

末行分别是 `d3d12_shader_dxil_test: PASS (0 checks failed)`、`RESULT PASS`、`d3d12_sm_rules_test: PASS (0 checks failed)`。

## 探针

`d3d12probe.exe -sm6` 与本模块有关的五项（写法与判定见[探针：12_x](../../testing/probe-12x/README.md)）：

- `sm6_denorm`（档位 6.2）：两份 `cs_6_2` 着色器的编译参数都包含 `-enable-16bit-types`，一份加 `-denorm ftz`，一份加 `-denorm preserve`。输入由探针在派发前写进同一个原始 UAV，避免编译期把乘法折叠掉：字 0 为 `0x00000001`（FP32 最小的反规格化数），字 1 为 `0x3F800000`（FP32 的 1.0），字 2 的低 16 位为 `0x0001`（FP16 最小的反规格化数），字 3 的低 16 位为 `0x3C00`（FP16 的 1.0）。着色器写回字 4（FP32 的积的位模式）与字 5（FP16 的积的位模式）：

  | 着色器 | 字 4 | 字 5 |
  |---|---|---|
  | `ftz` | `0x00000000` | `0x0001` |
  | `preserve` | `0x00000001` | `0x0001` |

  两份都对才 `PASS`；`FAIL` 行写出哪一份、哪个字与实测值。
- `sm6_dot4add`（档位 6.4）：`dot4add_u8packed`，第一项四个字节都是线程下标加 1，第二项四个字节是 2、3、4、5，累加值是 3 乘线程下标；期望在探针里逐字节相乘求和得到。
- `sm61_bary`（档位 6.1；`BarycentricsSupported` 为假时 `SKIP reason=cap`）：4x4、`R32G32B32A32_UINT` 目标，一个三角形，透视与线性两条管线各画一次。内部像素各分量的大小次序与期望相同，外部像素保持清除值 0，边上像素只记录；各像素的读数与期望之差写进明细，最大差写进 `PASS` 行，不设门槛。
- `sm61_attr_at_vertex`（档位 6.1，同上）：同一三角形，`nointerpolation uint4` 属性，像素着色器写 `GetAttributeAtVertex(a,0～2).x` 与平直插值的 `a.x`。另一个目标写重建值与普通插值之差的绝对值乘 20。期望内部像素的四个整数按位为 `0x100`、`0x101`、`0x102`、`0x100`；差值乘 20 写进 8 位 UNORM 后为 0。
- `sm61_bary_strip`（档位 6.1，同上）：4 个顶点的三角形带，按顶点属性取顶点号。第一个三角形的像素为 `0 1 2`，第二个为 `1 3 2`，边上像素只记录。
- 前三项的 `FAIL` 行写出第一个不符的像素、插值方式、实测值与期望值。

## 开发板上的检查

全部离屏，没有可见画面。

1. 运行 `d3d12probe.exe -sm6`：`sm6_denorm` 为 `PASS`。当这一项不通过时，6.2 一级不检查 `denormBehaviorIndependence` 的前提不成立，判定要改回 vkd3d-proton 的条件，本驱动将报告 6.1。
2. `sm6_dot4add` 为 `PASS`：8 位点积按启用的特性译成点积指令，结果与逐字节相乘一致。
3. 首行 `bary=1`；`sm61_bary`、`sm61_attr_at_vertex`、`sm61_bary_strip` 为 `PASS`。
4. 驱动日志有 1006 的 `BarycentricsSupported=TRUE` 说明行一行；建设备的建成行含 `VK_KHR_fragment_shader_barycentric` 与 `fragmentShaderBarycentric=1`，没有建设备失败，没有设备与适配器回答不同的原因行。以上三项的读数上板核对时确认。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| —（未上板） | — | 尚未上板；开发板上的检查见上一节。 |
