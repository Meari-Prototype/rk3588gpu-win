# 深度范围测试的参考

上级：[深度范围测试](README.md)。序言与提前测试的取舍见 [design.md](design.md)。

## DDI 入口

| 入口 | 用途 |
|---|---|
| 1006 `pfnGetCaps` | `DepthBoundsTestSupported` 回答真 |
| 深度模板状态描述 | `DepthBoundsTestEnable` 非 0 按真收下 |
| `pfnOMSetDepthBounds(hList, Min, Max)` | 存两个界限，置脏位；无返回值 |
| 后端项 `cmd_set_depth_bounds` | 绘制前把两个界限写进命令缓冲 |
| `panvk_d3d12_internal_cmd_set_depth_bounds` | PanVK 一侧经 `vk_common_CmdSetDepthBounds` 写动态状态 |

`pfnCreatePipelineState` 的编译参数多三项：是否打开深度范围测试、深度附件格式、深度写是否打开。它们是图形着色器变体键的一部分。

## 接受的取值

| 项 | 取值 |
|---|---|
| `DepthBoundsTestEnable` | 非 0 视为真，0 视为假 |
| `DepthBoundsTestSupported` | 恒为真（所有驱动等级） |
| `Min`、`Max` | 任意浮点；不钳位；`Min > Max` 也接受，测试一律不通过 |
| NaN | 运行时在调用驱动之前换成 0；驱动不另处理 |
| 没有绑定深度模板视图 | 交 −FLT_MAX 与 +FLT_MAX |

## 返回码

| 入口 | 结果 |
|---|---|
| `pfnOMSetDepthBounds` | 无返回值。命令列表不在录制态时按录制入口的公共规则处理：已建与已关闭写原因、不听；出错态静默忽略 |
| 后端项缺失 | 列表进入出错态，回 `E_FAIL`（0x80004005） |
| 后端项失败 | 列表进入出错态，回它的 HRESULT |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 能力报真 | `pfnGetCaps: Type=1006 DepthBoundsTestSupported=TRUE: the pixel shader checks the current depth against the two bounds and demotes the failing samples` |
| 没有像素着色器 | `pfnCreatePipelineState: graphics pipeline state …: DepthBoundsTestEnable=1 and DSVFormat=… with no pixel shader; a shader that checks the depth bounds is compiled for the pixel stage, the shader cache is not used (the pipeline library stores the synthetic pixel stage by entry)` |
| 提前测试被去掉 | `pfnCreatePipelineState: graphics pipeline state …: DepthBoundsTestEnable=1, DepthWriteMask=…: depth bounds reads the stored depth before this fragment's write; the pixel shader is compiled without early_fragment_tests, the depth test runs after the pixel shader` |
| 存界限 | 详细档 `pfnOMSetDepthBounds: command list …: depth bounds stored: …` |
| 设界限 | 详细档 `d3d12_cmd_draw_flush_dynamic: command list …: depth bounds set: min …, max … (dsv …)` |
| 没有后端项 | `d3d12_cmd_draw_flush_dynamic: command list …: this build has no depth bounds backend, the dynamic state cannot be set, report E_FAIL (0x80004005)` |
| 后端项失败 | `d3d12_cmd_draw_flush_dynamic: command list …: backend cmd_set_depth_bounds returned HRESULT 0x…(min …, max …)` |
| 覆盖掩码比一个字宽 | PanVK 在编译时写 `panvk_d3d12: depth bounds: the …-sample pixel shader writes a sample mask wider than one word; … the shader is rejected` |

## 开关

本模块没有开关，也不读环境变量。
