# 外壳与域着色器的平台事实

上级：[外壳与域着色器](README.md)。本文件写 D3D12 运行时交给驱动的外壳与域程序的字节码形式。本文件的事实全部来自运行时的行为，不来自本驱动的设计。

## 运行时交来的字节码形式

外壳与域程序和顶点、像素、几何程序走同一套 DDI 参数（`D3D12DDIARG_CREATE_SHADER_0026`）：程序数据按程序头识别，`DXIL` 程序与 `DXBC` 令牌流两种形式都收；签名取联合体的 `IOSignatures.Tessellation` 三组（输入、输出、补丁常量），条目是 `D3D12DDIARG_SIGNATURE_ENTRY_0012` [SDK: um/d3d12umddi.h:2127-2169、5538-5551]。

| 事实 | 取值与条件 | 来源 |
|---|---|---|
| dxc 编的外壳与域（SM 6.x） | 以 DXIL 程序交来：程序头种类外壳 3、域 4，驱动按程序头直接读 | 电脑实测（探针的细分项全程 dxc 编的管线在 WARP 上建成并翻译） |
| fxc 编的外壳与域（SM 5.0） | 以 DXBC 令牌流交来：控制点只原样传递时，外壳容器没有控制点阶段，只有补丁常量的分叉阶段、没有单独的合并阶段；驱动为外壳与域合成 `ISG1`、`OSG1`、`PSG1` 三份签名部件的临时容器交翻译库 | 电脑实测（fxc 10.0.26100.0，`/dumpbin` 复核七种编译写法） |
| 一份管线状态里混用 DXBC 与 DXIL | 运行时拒绝（`CreateGraphicsPipelineState` 返回 `E_INVALIDARG`）：四个阶段必须同为 DXBC 或同为 DXIL | 电脑实测（WARP，只把外壳与域两段换成 fxc 编的 DXBC 时复现） |
| 外壳到域的签名链接检查 | 运行时比其它阶段严格：域段的补丁常量输入与外壳段的补丁常量输出逐项不一致时以 `E_FAIL` 拒绝建管线状态 | 电脑实测（WARP） |
| 运行时是否把外壳与域的 DXBC 先转成 DXIL 再交驱动 | 转换。fxc 编的外壳（`hs_5_0`）与域（`ds_5_0`）交到驱动时都是 DXIL：`pfnCreateHullShader` 的建成行为 `hs_6_0 (0x00030060)`，`pfnCreateDomainShader` 的为 `ds_6_0 (0x00040060)`。这一份 DXIL 的翻译结果见 [testing.md](testing.md) 的验证记录 | 开发板实测（`d3d12probe -gts` 的 `gts_tess_fxc` 与详细驱动日志） |
| 运行时转出的外壳 DXIL 的形式 | 控制点只原样传递的 fxc 外壳转出后没有控制点函数：入口元数据为 `!{null, !"", <签名>, null, <外壳状态>}`，函数为空、入口名为空串，只有补丁常量函数 `pc_main`（按实例号循环写细分因子）；外壳状态里的最大细分因子为 0.0，签名的插值方式为 0。dxc 编的同形外壳的入口元数据是 `!{void ()* @main, !"main", ...}`，控制点函数逐分量读输入写输出。翻译库对函数为空的外壳按输入与输出签名生成直通的控制点阶段：按 `InvocationId` 把每个输入元素原样写到同一下标的输出 [参考: ext-src\dxil-spirv\dxil_converter.cpp:8057-8130、8150-8153]，这与规范对没有控制点阶段的外壳的规定一致："If the declared input control point count matches the declared output control point count, this is like passing through all of the control points" [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:11012-11013]。码流的入口名恒为 `main`，DXIL 一侧的空入口名只进日志 | 开发板实测 `gts_tess_fxc_hs` 交到驱动的程序为 1216 字节；电脑上用 `C:\Windows\System32\dxilconv.dll` 离线转换同一份 DXBC，长度与前 64 字节相同，`dxc -dumpbin` 读出上述元数据 |
| 开发板上细分管线的建成与绘制 | 建成行带 `hs=`、`ds=`、`tess=` 三段，内部设备启用 `tessellationShader=1`、`extendedDynamicState2PatchControlPoints=1`；四边形、点、等值线、绕向、几何段、视口、控制点数、间接与两条直接队列的细分绘制结果正确。不正确的几项见 [testing.md](testing.md) 的验证记录 | 开发板实测 |

运行时对计算、顶点、像素、外壳与域着色器都先把 DXBC 转成 DXIL 再交驱动，开发板上 DXBC 一路没有走到；驱动仍收两种形式，DXBC 一路的翻译与合成容器在电脑上的单测里覆盖。

WARP 软件适配器在细分上有四处与规范或其它适配器不同的行为（等值线细分不产出图元、等值线两因子互换读、剔除判定与规范相反、管线统计计数不实），现象、实测值与判法写在探针文档的平台缺陷条目里：[图形探针](../../testing/probe-graphics/README.md)。
