# 外壳与域着色器的测试

上级：[外壳与域着色器](README.md)。步骤与理由见 [design.md](design.md)。

## 电脑上的检查

细分没有单独的可执行文件：用例在 `d3d12` 套件的既有单测与两个测试程序里。

| 单测名 | 可执行文件 | 覆盖内容 |
|---|---|---|
| 细分规则头 | `d3d12_tess_rules_test` | 补丁拓扑原值 33～64 换控制点数与表外值回 0；SPIR-V 读取的三份手写码流与执行模式组合（域、划分、绕向、点模式、OutputVertices），七个原因码逐一构造；两级判定的全部组合与返回码；`input_control_points` 由调用方填的契约 |
| 对象（外壳与域） | `d3d12_shader_test` 的 `case_tessellation_shaders` | `pfnCreateHullShader` 与 `pfnCreateDomainShader` 建成对象：种类 3 与 4、三组签名条目的副本、建成行写 `in= out= patch=`；`pfnCalcPrivateTessellationShaderSize` 的私有大小与三组条目相符；入口种类不符与越界条目拒绝；表里三个细分入口已换实现 |
| 翻译（DXIL） | `d3d12_shader_dxil_test` 的 `case_gfx_tess` | 六对外壳与域语料各译出一份 SPIR-V：外壳的执行模式与 OutputVertices、域段按交入的补丁位置偏移翻译、不交偏移拒绝、细分信息与语料的声明逐项相同；表外种类仍按阶段种类拒绝（网格与放大由同一入口接受，见[网格与放大着色器](../../advanced/mesh-shaders/testing.md)） |
| 翻译（运行时转出的 fxc 外壳） | `d3d12_shader_dxil_test` 的 `case_gfx_tess_fxc` | 语料 `gfx_hs_fxc_passthrough`（没有控制点阶段、入口名为空串的 1216 字节程序）翻译成功：入口名为空串，码流的入口名为 `main`、带 `InvocationId`，补丁位置偏移 1，四边形、整数、顺时针、4 进 4 出 |
| 翻译（DXBC） | `d3d12_shader_dxbc_test` 的 `case_gfx_tess` | fxc 语料经合成容器（含 `PSG1` 部件）翻译成功；DXBC 域段的输入控制点数按外壳段输出覆盖；DXBC 与 DXIL 语料的细分信息一致 |
| 阶段链接 | `d3d12_shader_link_test` 的 `case_tessellation_stages`、`case_tessellation_geometry`、`case_tessellation_unwritten`、`case_tessellation_plain_and_reject` | 五段分段对位：顶点→外壳控制点、外壳控制点→域、外壳补丁常量→域补丁常量、域→几何或像素；补丁常量用户量位置号等于寄存器加补丁位置偏移（与翻译库对同一语料互断一致）；细分键的两份表与补丁位置偏移；带细分段接几何段；未写输入的计数；无外壳与域段时与旧入口的结果逐项相同；种类不符与超上限拒绝 |
| 管线状态 | `d3d12_pipeline_gfx_test` 的 `case_tessellation` | 管线状态收外壳与域：对象校验、根签名一致、成对与拓扑类型的两级判定、能力拒绝、翻译次序（外壳偏移交域段）、五段一次编译、建成行 `hs=`/`ds=`/`tess=` 段、缓存跳过原因行（先按开发板上格式支持答复键的形状登记 3,000 个键，再建两条细分管线，原因行仍只写一行）、销毁五段交回；不成对与野句柄的拒绝 |
| 绘制 | `d3d12_cmd_draw_test` 的 `case_draw_tessellation` | 细分管线状态的绘制：刷新次序含 `cmd_set_patch_control_points`、拓扑 10（补丁列表）、图元重启假、控制点数 3 与绑定的外壳域句柄；同状态再画不重设；换拓扑后控制点数随改并写一次"the draw uses the topology"原因；三角列表配细分管线状态被跳过并写类型不符原因；Bundle 回放的记录与直接录制相同 |
| 拓扑分类 | `d3d12_draw_rules_test` | 补丁代表值 33、35、64 换补丁列表（10），表外界 32、65 与带邻接类不变 |
| 编译与链接（PanVK） | `d3d12_gfx_shader_compile_test` 的 `case_tessellation_stage`、`case_tessellation_without_feature` | 五段一次编译：五个对象非空、外壳与域成对、`next_stage_mask` 指向实际下一段；摘要字段；报告没有 `tessellationShader` 的设备上入口在译成 NIR 之前拒绝返回 `VK_ERROR_FEATURE_NOT_PRESENT`；外壳输出 0 个控制点按 1 编（编译产物 `tess_layout.output_patch_size == 1`） |
| 双队列 | `d3d12_panvk_device_test` 的 `case_queue_poly_heaps` | 两条 GPU 队列各持一块 poly heap：地址非零且互不相同，各提交一批之后地址不变 |
| C 与 C++ 符号 | `d3d12_panvk_api_test_c`、`d3d12_panvk_api_test_cpp` | 新入口（五段编译、设补丁控制点数）的符号解析 |

运行方式与 D3D12 档的全部单测相同：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>
```

通过条件：`d3d12` 套件的条数不减，上述用例为 `OK`，末行 `PASS (0 checks failed)`（`d3d12_tess_rules_test` 与 `d3d12_draw_rules_test` 末行 `… PASS (0 checks failed)` 与 `…: ok`），驱动 DLL 的 ARM64 构建退出码 0、只导出 `OpenAdapter12`。

输入取自真实程序：外壳与域语料是 dxc 编的六对（`gfx_hs_*` 与 `gfx_ds_*`，四边形域、三角域、等值线、点模式、控制点 3 与 16、补丁常量各形）加对位的顶点与几何程序，另有 fxc 编的 SM 5.0 外壳与域各一份，以及运行时转出的 fxc 外壳一份（`d3d12probe` 的 `gts_tess_fxc_hs` 经 `dxilconv.dll` 离线转成，长度与前 64 字节同开发板驱动日志）；细分规则头的单测另有六份手写 SPIR-V 码流（按操作码数值构造）。签名条目按 dxc 与 fxc 的签名表构造。语料的期望值（域点数、段数、因子的钳制与剔除、像素值与控制点和）由仓库 `tmp/D12-GTS-TESS/` 的期望值脚本计算（`tess_expect.txt`）。

## 探针十四项

探针 `d3d12probe` 的 `-gts` 组在原有四项几何与视口子测试之外新增十四项细分子测试。各项的绘制内容、判据与明细行格式见[图形探针](../../testing/probe-graphics/README.md)"`-gts` 的步骤"；电脑上的运行命令与期望末行见[图形探针的测试](../../testing/probe-graphics/testing.md)。

| 子测试 | 判什么 |
|---|---|
| `gts_tess_quad` | 四边形域、整数因子全 4 的逐像素渐变 |
| `gts_tess_points` | 整数因子 2、点模式的 9 个域点 |
| `gts_tess_lines` | 等值线线密度 4 的四条线 |
| `gts_tess_winding` | 输出拓扑的绕向：顺时针半区画出、逆时针半区剔除 |
| `gts_tess_primid` | 细分之后像素段读 `SV_PrimitiveID` 是补丁号 |
| `gts_tess_gs` | 细分之后几何段读 `SV_PrimitiveID` 是补丁号 |
| `gts_tess_vp` | 域段输出 `SV_ViewportArrayIndex`，两个视口各画一个补丁 |
| `gts_tess_spacing` | 等值线四种划分的域点数、位置与 clean 要求（经域段根 UAV 读回） |
| `gts_tess_cull` | 边因子 0、−1、NaN 剔除补丁，内因子 NaN 不剔除（经根 UAV 读计数） |
| `gts_tess_cp` | 输入与输出控制点 1、3、4、16、32 五档，补丁常量经域段求和读回 |
| `gts_tess_stats` | 管线统计的 `HSInvocations`、`DSInvocations` 与细分之后的 `CInvocations`、`CPrimitives` |
| `gts_tess_fxc` | fxc 编的 SM 5.0 四阶段管线建成并画出同一渐变 |
| `gts_tess_indirect` | `ExecuteIndirect` 带细分画直通与带几何段两种形状 |
| `gts_tess_queues` | 两条直接队列同时画细分（渐变加线框）重复 20 遍结果稳定 |

电脑侧结果（已验证）：

- `-gts -warp`（连续两遍）末行 `RESULT pass=16 fail=0 exit=0`，判定行逐行一致。`gts_tess_lines` 与 `gts_tess_spacing` 打 `SKIP reason=warp_isoline`；这两项是 WARP 软件适配器的等值线缺陷（现象与实测值写在探针文档的平台缺陷条目），在其它适配器上保留完整判定。`gts_tess_cull` 与 `gts_tess_stats` 在 WARP 上同样完整判定。`-gts -core -warp` 时十八项打 `SKIP reason=core_level`。
- NVIDIA GeForce RTX 4070 SUPER 实测：细分前十一项（先行的七项光栅类与四项几何类子测试）全 `PASS`；Intel UHD Graphics 770 的 `gts_tess_lines` 只画出第一条线，照实判 `FAIL`。

## vkgeom 三项

测试程序 `vkgeom` 的细分组在原有用例之外新增三项，用例与判据见 Vulkan 驱动[细分模拟的测试](../../../vulkan/gs-tess-so/tessellation/testing.md)：

| 用例 | 判什么 |
|---|---|
| `tess-primid-fs` | 细分之后没有几何段时像素段读 `gl_PrimitiveID` 是补丁号（三个补丁按号取色，逐像素比对） |
| `tess-primid-gs` | 细分之后接几何段时几何段读到补丁号（同一场景接几何段逐像素比对） |
| `tess-indirect-line` | 多边形模式 LINE 的三角形域补丁，间接与直接绘制读回逐像素相同（间接细分接多边形模式几何链，不再按填充画或整笔丢弃） |

电脑侧结果（已验证）：`vkgeom.exe -tess --validate` 在电脑的两台 Vulkan 设备上末行 `RESULT pass=28 fail=0 skip=0 exit=0`，`VALIDATION errors=0`。

## 上板核对

全部离屏，没有可见画面。在 `RK_D3D12_LEVEL=11_0`、缺省配置（不设 `HwSch`）的本包总包上执行：

1. `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -gts`：原有四项与十四项细分都是 `PASS`（`gts_tess_lines` 按完整判定，应 `PASS`；WARP 上的 SKIP 不适用）；`gts_tess_indirect` 在间接绘制并入之前允许 `SKIP reason=indirect_draw`；末行 fail 为 0。内核日志没有页错误与超时恢复。
2. 驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`：带细分的 `pfnCreatePipelineState` 建成行带 `hs=`、`ds=` 与 `tess=` 三段；每种原因的"不进缓存"一行只写一次；没有 `rejected: graphics shader`、没有 `removed=0x887a0020`。探针输出（PanVK 写到标准错误）里内部设备建成行的启用特性一段有 `tessellationShader=1`、`extendedDynamicState2PatchControlPoints=1`，设备扩展含 `VK_EXT_extended_dynamic_state2`。
3. `gts_tess_fxc` 的明细行：运行时交来的外壳程序版本（DXIL 或 DXBC），与程序块读出的版本对照，结果写进 [platform.md](platform.md) 的待回填行。
4. Vulkan：驱动包根目录的 `vkgeom.exe -tess`（ARM64 与 x64）末行 `RESULT pass=28 fail=0 skip=0 exit=0`；`tess-indirect-line` 不再写"按填充画"的日志行。
5. 回归（第十项动态状态与启用特性改变了所有管线状态的设状态；细分三处改了几何链）：`-draw`、`-gsh`、`-qry` 三组的末行 fail 与本包之前的驱动包相同；`vkgeom` 的几何、变换反馈两组与上一包相同。
6. 仅记录、不判定：设 `HwSch` = 2、重启 GPU 设备，运行一次 `-gts` 与 `fl11probe -tess`，再把 `HwSch` 写回。用途：打开硬件调度时 `-gts` 的失败项与 `fl11probe -tess` 的失败项同因时，归 GPU 内核驱动的硬件调度模块，不在本模块处理。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-23 | 30.0.1123.729 | `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0` 的 `-gts`：`RESULT pass=26 fail=8 exit=1`，两个适配器相同。通过 13 项：原有四项、`gts_tess_quad`、`gts_tess_points`、`gts_tess_lines`、`gts_tess_winding`、`gts_tess_gs`、`gts_tess_vp`、`gts_tess_cp`、`gts_tess_indirect`、`gts_tess_queues`。失败 4 项：`gts_tess_primid`（`got=128,0,0,255 want=64,0,0,255`，1024 个像素不符）、`gts_tess_spacing`（十次绘制的域点数都多于不同坐标数，`draw=0` 为 6 个点、4 个坐标）、`gts_tess_cull`（`patch2=72 want 0`）、`gts_tess_stats`（`DSInvocations=6`、`CInvocations=2`、`CPrimitives=2`，都是细分之前的数）。`gts_tess_fxc`：运行时交来 DXIL `hs_6_0`，翻译库返回 `dxil_spv_result=-7`（`compiled entry point is empty`），建管线返回 `E_INVALIDARG` 后运行时移除设备，记 `SKIP`。驱动日志：建成行带 `hs=`、`ds=`、`tess=`，没有 `rejected: graphics shader`；不进缓存的原因行每建一条管线写一次（带细分 64 行），没有做到同一原因只写一次。`-draw` 38/0、`-gsh` 24/0、`-qry` 8/0，与上一包相同。`HwSch` = 2 时 `-gts` 的失败项相同，`fl11probe -tess` 14/0。 |
| 2026-11-23 | 30.0.1123.1710 | `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0` 的 `-gts`（详细日志）：细分与几何的十八项在两个适配器上都 `PASS`，含 `gts_tess_primid`、`gts_tess_spacing`、`gts_tess_cull`、`gts_tess_stats` 与 `gts_tess_fxc`（外壳与域程序版本 5.0）；建成行有 `hs=… ds=… tess=`，没有 `rejected: graphics shader`。vkgeom `-tess` 在 ARM64 与 x64 上都是 `RESULT pass=28 fail=0 skip=0`；vkgeom 全组 `RESULT pass=85 fail=0 skip=4`，比此前的 82 项多出的 `tess-primid-fs`、`tess-primid-gs`、`tess-indirect-gs` 都 `PASS`，几何与流输出组与此前逐项相同。`fl11probe -tess` ARM64 与 x64 都是 `RESULT pass=14 fail=0`。x86 `d3d12probe -draw` 能加载运行，失败的 4 项与 ARM64 相同，来自资源创建（不属本模块）。内核 E 行 0 |
