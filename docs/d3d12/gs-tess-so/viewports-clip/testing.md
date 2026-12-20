# 多视口与裁剪距离的测试

上级：[多视口与裁剪距离](README.md)。步骤与理由见 [design.md](design.md)。

## 电脑上的检查

用例在 `d3d12` 套件的既有单测里，按被测对象分在下面几个可执行文件。

| 单测名 | 可执行文件 | 覆盖内容 |
|---|---|---|
| `D12-GTS-VPCLP`（上限） | `d3d12_draw_rules_test` 的 `case_viewport_limit` | 纯函数 `d3d12_draw_viewport_limit`：能力为空时 1；`max_viewports=16` 而 `multi_viewport` 为假时 1；启用时 16、8、32（`cap` 为 4）与 0 各返回 16、8、4 与 1 |
| `D12-GTS-VPCLP`（命令列表） | `d3d12_cmd_draw_test` 的 `case_dynamic_viewport_limit` | 设 16 个视口与 16 个裁剪框全部存下，刷新时后端各收到 16 个，第 16 项的换算值按状态核对；设 17 个时仅存前 16 个，两个入口各写一行 `Count=17 exceeds the limit 16`；把假后端的图形能力改成 `multi_viewport` 为假、`max_viewports=1` 后，设 2 个仅存 1 个并写一行含 `multiViewport is not enabled` 的原因 |
| `D12-GTS-VPCLP`（能力位） | `d3d12_caps_test` 的 `case_vp_rt_index` | 开发板实测的 GPU 号 `0xa8670005`（架构 10）与开关打开：字段为 1、摘要含 `=TRUE`、没有这一位的原因行；开关关闭：字段为 0、摘要含 `=FALSE`、原因行含 `RK_VK_GS=0` 且连查两次只写一行；架构 12 的 GPU 号 `0xcc800000` 与架构 13 的 `0xdd800000`：字段为 0、原因行写 `arch 12` 或 `arch 13`；`hw.valid=0`：字段为 0、原因行写 `hw.valid=0`；开关原文 `NULL`、`"0"`、`"1"`、`"off"` 的判定；纯函数的四种依据与 `arch` |
| `D12-GTS-VPCLP`（建设备核对） | `d3d12_device_test` 的 `case_vp_rt_index` | 设备两项与适配器回答相同时不写核对行；设备的 `shader_output_layer` 置假时写一行含 `shaderOutputViewportIndex=1 shaderOutputLayer=0` 与适配器回答 `=TRUE`；开关关闭时写一行含 `=FALSE` 与 `RK_VK_GS=0`；适配器没有硬件事实时写一行含 `hw.valid=0`；四种情形设备都建成 |

运行方式与 D3D12 档的全部单测相同：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>
```

通过条件：`d3d12` 套件的条数不减，上述用例为 `OK`，末行 `PASS (0 checks failed)`。

输入取自开发板实测与 SDK 头：GPU 号 `0xa8670005` 是开发板实测的适配器硬件事实；架构 12 与 13 的 GPU 号取本前端编出函数表的另两个架构；16 个视口的取值与 17 个的溢出用例按 SDK 头的上限构造；开关取 `RK_VK_GS` 原文的四种写法。图形能力由假后端的 `d3d12_fake_backend_set_gfx_caps` 换掉，缺省是启用多视口、`max_viewports` 为 16。

## 上板核对

`-gts` 组与其中的 `gts_gs`、`gts_vp`、`gts_vp_vs`、`gts_clip` 四个子测试由探针 `d12a-probe` 提供。限制：探针的当前版本不含这一组时，先按第 2、3 条核对。`-draw` 组与末行格式 `RESULT pass=<n> fail=<n> exit=<n>` 由现有探针提供。

1. `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -gts`：`gts_vp`（几何着色器写视口号，两个视口各画一半）与 `gts_vp_vs`（顶点段直接写视口号、没有几何段，两个视口各画一半）两行 `PASS`；`gts_gs` 与 `gts_clip` 见[几何着色器的测试](../geometry/testing.md)。末行 fail 为 0。无可见画面（离屏，读回比对）。`gts_vp_vs` 在设备的 1006 不报视口号一位时打 SKIP 并写 `reason=vp_rt_index_cap`，不计入；报真而建不成管线状态时判失败，软件适配器与硬件适配器相同。`gts_vp_vs` 的像素段输入结构与顶点段输出结构相同（`SV_Position` 在前、`SV_ViewportArrayIndex` 在后）：运行时建管线状态时要求同一语义在前后两段的签名里落在同一个寄存器，否则以 `E_INVALIDARG` 拒绝，调试层的原因是 `CREATEGRAPHICSPIPELINESTATE_SHADER_LINKAGE_REGISTERINDEX`。
2. 驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`：内部设备建成行的启用特性一段有 `geometryShader=1`、`multiViewport=1`、`shaderOutputViewportIndex=1`、`shaderOutputLayer=1`；`pfnCreatePipelineState` 的建成行带 `gs=` 一段且不是 `none`。
3. 回归（启用 `multiViewport` 改变了所有顶点与片元着色器的编译）：`$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -draw` 末行 fail 与本包之前的驱动包相同。

本模块另看两处日志：1006 的回答摘要末尾为 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation=TRUE`，且没有这一位的原因行；建设备之后没有 `the device reports shaderOutputViewportIndex=` 一行，说明适配器与设备两侧一致。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.1134 | `gts_clip` 两个适配器都 `PASS`；`gts_vp`（几何着色器写视口号）两个适配器都在建管线状态时被驱动拒绝，原因行写"内部设备没有启用 multiViewport 与 shaderOutputViewportIndex"，而探针输出里内部设备的这两项启用特性都是 1，待核对。建设备之后没有 `the device reports shaderOutputViewportIndex=` 一行。1006 的回答摘要在 `VPAndRTArrayI` 处被日志单行长度截断，这一位的取值从日志里读不到。 |
| 2026-11-18 | 电脑，WARP（`-gts -warp`） | `gts_vp` `PASS`；`gts_vp_vs` 记 `SKIP reason=vp_rt_index_warp hr=0x80070057 removed=0x00000000`——软件适配器（WARP）的 1006 报 `vp_rt_index=1`，却建不成顶点段写视口号的管线状态（运行时返回 `E_INVALIDARG`），失败在运行时而不在驱动，跳过不判。末行 `RESULT pass=3 fail=0 exit=0`。 |
| 2026-11-18 | 30.0.1118.1717 | `RK_D3D12_LEVEL=11_0` 的 `-gts`：`gts_vp`（几何着色器写视口号）与 `gts_clip` 两个适配器都 `PASS`，驱动日志没有拒绝着色器的行。`gts_vp_vs`（顶点着色器写视口号）两个适配器都 `FAIL reason=pso hr=0x80070057 removed=0x00000000`：运行时建了顶点着色器、像素着色器与光栅化状态之后不调用 `pfnCalcPrivatePipelineStateSize` 与 `pfnCreatePipelineState`，管线状态没有交给驱动；WARP 上同一项也回 `E_INVALIDARG`。运行时拒绝的条件未查明，这一项不通过。末行 `RESULT pass=6 fail=2 exit=1`。 |
| 2026-11-18 | 电脑，WARP、NVIDIA GeForce RTX 4070 SUPER（三个 LUID）、Intel UHD Graphics 770 | 运行时拒绝的原因是两段签名不能对接：像素段只声明视口号时它落在寄存器 0，顶点段输出里它在寄存器 1（`SV_Position` 占寄存器 0）。像素段的输入改为与顶点段输出相同的结构（`dxc -Fc` 核过两边都是寄存器 1），并让两个三角形各自盖住整张 NDC（原来的第二个三角形落在 NDC 之外，视口 1 一个像素也没有画到）之后：`gts_vp_vs` 在 WARP 与四个硬件适配器上都 `PASS`；`-gts -warp` 末行 `RESULT pass=4 fail=0 exit=0`，`-gts` 末行 `RESULT pass=16 fail=0 exit=0`。 |
| 2026-12-06 | 30.0.1206.843 | 开发板两个适配器 `gts_vp`、`gts_vp_vs`、`gts_clip` 都 `PASS`（切片 `D12-CACH-CPSO:gts-miss` 里的 `-gts` 一次）：顶点着色器写视口号的一项也通过 |
