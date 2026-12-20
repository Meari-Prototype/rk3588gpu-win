# SM 6.1～6.4 的参考

上级：[SM 6.1～6.4 其它](README.md)。规则见 [design.md](design.md)，测试见 [testing.md](testing.md)。

## 翻译选项

| 选项 | 取值 | 打开条件 |
|---|---|---|
| `DXIL_SPV_OPTION_DENORM_PRESERVE_SUPPORT`（编号 26） | `supports_float16_denorm_preserve` 与 `supports_float64_denorm_preserve` 都为真 | 设备能力结构的 `shader_denorm_preserve_float32` 为真 |
| `DXIL_SPV_OPTION_SHADER_I8_DOT`（编号 17） | `supported` 为真 | 设备能力结构的 `shader_integer_dot_product` 为真 |
| `DXIL_SPV_OPTION_BARYCENTRIC_KHR` | `supported` 为真 | 设备能力结构的 `fragment_shader_barycentric` 为真 |

三个选项由 `add_common_options`（`d3d12_shader_dxil.c`）传入转换器，计算与图形两条路径共用。能力结构为空或能力不足时不加，也不写原因。

重心坐标一项不设时，翻译库发 AMD 的 `SPV_AMD_shader_explicit_vertex_parameter`；内部设备没有这个扩展，因此只在能力为真时加 KHR 选项。系统值 23（`SV_Barycentrics`）在能力为假时按原串拒绝，原因串为 `graphics shader: <阶段> shader <段> signature entry <n> (register <r>, mask 0x<m>) has SystemValue=23 (SV_Barycentrics); barycentrics are not reported by this driver`；能力为真时不拒绝。

## 1006 的字段

| 字段 | 取值 | 结构版本 |
|---|---|---|
| `ViewInstancingTier` | 由[视图实例化](../../cmd-12x/view-instancing/README.md)模块回答 | `D3D12DDI_D3D12_OPTIONS_DATA_0033` 起 [SDK: um/d3d12umddi.h:6393] |
| `BarycentricsSupported` | 架构 10、12、13、`RK_VK_GS` 不为 `"0"` 且报出的最高着色器模型不低于 6.1 时为真；否则为假并写一行原因 | `_0033` 起，是该版的末项 [SDK: um/d3d12umddi.h:6394] |
| `RaytracingTier` | 0（不支持） | `_0054` 起 [SDK: um/d3d12umddi.h:7710] |
| `VariableShadingRateTier` | 0（不支持） | `_0062` 起 [SDK: um/d3d12umddi.h:8484] |

除 `ViewInstancingTier` 与 `BarycentricsSupported` 外，其余两项由回答函数清零得到，没有单独的原因行。`BarycentricsSupported` 为真时写一行说明；为假时按不满足的条件写一行原因，原文见下。

## 日志行

| 触发 | 日志行原文 |
|---|---|
| 1006 重心坐标回答真 | `pfnGetCaps: Type=1006 BarycentricsSupported=TRUE: GPU id 0x<GPU 号> is arch <架构号>, RK_VK_GS is not "0" and the reported shader model is at least 6.1, PanVK reports VK_KHR_fragment_shader_barycentric and the internal device enables fragmentShaderBarycentric; barycentrics are computed through the geometry chain` |
| 没有硬件事实 | `pfnGetCaps: Type=1006 BarycentricsSupported=FALSE: the adapter private info carries no GPU id (hw.valid=0), the GPU architecture is unknown, PanVK reports barycentrics on arch 10, 12 and 13 with geometry shaders on` |
| 架构不在三档 | `pfnGetCaps: Type=1006 BarycentricsSupported=FALSE: GPU id 0x<GPU 号> is arch <架构号>, PanVK reports barycentrics on arch 10, 12 and 13 only` |
| 几何开关关闭 | `pfnGetCaps: Type=1006 BarycentricsSupported=FALSE: RK_VK_GS=0 turns off geometry shaders and with them the barycentric emulation in PanVK` |
| 着色器模型低于 6.1 | `pfnGetCaps: Type=1006 BarycentricsSupported=FALSE: the reported shader model <x.y> is below 6.1, barycentrics need shader model 6.1` |
| 建设备后两侧不同 | `pfnCreateDevice: the device reports fragmentShaderBarycentric=<0 或 1>, the adapter answered BarycentricsSupported=<0 或 1> (arch <架构号>, <来历>); the runtime already uses the adapter answer` |
| 后端不交图形能力 | `pfnCreateDevice: the backend did not report the graphics capabilities of the internal device (is not set 或 returned false), the barycentrics capability of the device (dev <地址>) cannot be checked against the adapter` |
| 适配器的表值缺 FP32 冲零 | `pfnGetCaps: shader model capped at 6.1: shaderDenormFlushToZeroFloat32 is false` |
| 适配器的表值缺 FP32 保留 | `pfnGetCaps: shader model capped at 6.1: shaderDenormPreserveFloat32 is false` |
| 设备上缺 FP32 冲零 | `pfnCreateDevice: shader model 6.1 (capped by shaderDenormFlushToZeroFloat32)` |
| 设备上缺 FP32 保留 | `pfnCreateDevice: shader model 6.1 (capped by shaderDenormPreserveFloat32)` |

- 重心坐标的说明行与四类原因行同一原因仅写第一次；建设备之后的两行同一进程仅写第一次。
- 本驱动三个架构的表值与 PanVK 的属性里两项都为真，反规格化四行在本驱动上不出现；单测用改过的输入核对条件名。前两行同一进程仅写一次，后两行每建一台设备写一次。

## 电脑上的检查

单测 `D12-DXIL-NIR` 核三个翻译选项的打开条件与系统值 23 的拒绝，`D12-DXIL-HOOK` 核 `sm6_dot4add` 与 `sm61_bary_*` 在真后端上的编译，`D12-SM6-CAPS (rules)` 核 6.2 一级的两个条件。覆盖范围见 [testing.md](testing.md)。
