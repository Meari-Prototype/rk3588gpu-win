# 混合与逻辑运算的测试

上级：[混合与逻辑运算](README.md)。步骤与理由见 [design.md](design.md)。

一个用例，套件是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-PSO-BLEND` | `d3d12_blend_vk_test` | `d3d12_blend_vk.c` 的纯函数 |

用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时末行是：

```
d3d12_blend_vk_test: PASS (0 checks failed)
```

退出码非 0 表示失败。

## 输入

开发板实测的一份独立混合描述（探针 `gfx_states` 的 `blend` 一项，运行时交给 `pfnCreateBlendState` 的原值）：`IndependentBlendEnable=1`；`RT[0]` 开混合，`SrcBlend=5`、`DestBlend=6`、`BlendOp=1`、`SrcBlendAlpha=2`、`DestBlendAlpha=1`、`BlendOpAlpha=1`；`RT[1]` 开混合，2、2、1、2、2、5；`RT[2]` 开混合，11、2、4、6、5、1；`RT[3..7]` 关混合、取缺省值；`LogicOp` 都是 4，写掩码都是 0x0f。缺省描述按 SDK 头 `d3d12.h` 的 `D3D12_DEFAULT` 取值原样写进用例，属按 SDK 头设想的值：`AlphaToCoverageEnable=0`、`IndependentBlendEnable=0`，八个渲染目标都是 `BlendEnable=0`、`LogicOpEnable=0`、`SrcBlend=2`、`DestBlend=1`、`BlendOp=1`、`SrcBlendAlpha=2`、`DestBlendAlpha=1`、`BlendOpAlpha=1`、`LogicOp=4`、`RenderTargetWriteMask=0xf`。

表外取值按 DDI 的枚举输入：因子的 0、12、13、22，运算的 0、6，逻辑运算的 16，写掩码的 0x10 与 0xff。按 vkd3d-proton 这些取值不拒绝，按缺省值翻译。BOOL 字段另输入 1 与 2，核对非 0 即真。

| 用例 | 输入 | 核对 |
|---|---|---|
| 缺省描述 | 上面的缺省值 | 返回 NULL，原因串为空；`logic_op_enable` 假、`logic_op` 是 `NO_OP`、`attachment_count=8`（用例按八个渲染目标）、两个布尔都假、`dual_source` 与 `uses_blend_factor` 都假；八项都是 `blendEnable` 假、因子 ONE/ZERO、运算 ADD、掩码 0xf；描述为空与输出为空各返回对应的原因 |
| 独立混合 | `IndependentBlendEnable=1`；第一项 `SrcBlend=5`、`DestBlend=6`、`BlendOp=1`、掩码 0xf；第二项 `SrcBlend=9`、`DestBlend=10`、`BlendOp=3`、`BlendOpAlpha=2`、掩码 0x7；其余缺省 | 返回 NULL；`independent_blend_enable` 真；第一项映射为 6/7/ADD/1/0/ADD/0xf，第二项为 4/5/REVERSE_SUBTRACT/1/0/SUBTRACT/0x7；第三项与第八项仍是缺省 |
| 共用混合 | `IndependentBlendEnable=0`；第一项缺省；第二项放进表外与不合法的取值（双源因子、表外因子 12、表外运算 0、逻辑运算 16、写掩码 0x10、两个开关同开） | 返回 NULL；第二项的取值不被读取；八项都等于第一项的翻译结果 |
| 双源 | 第一项 `BlendEnable=1`，四个因子依次 16、17、18、19，运算 ADD | 返回 NULL；`dual_source` 真、`uses_blend_factor` 假；附件 0 映射为 SRC1_COLOR、ONE_MINUS_SRC1_COLOR、SRC1_ALPHA、ONE_MINUS_SRC1_ALPHA，附件 1～7 不混合、写掩码 0；写掩码 0 时不识别为双源 |
| 双源与关闭混合 | 同上但 `BlendEnable=0`；`IndependentBlendEnable=1`，第二项开混合 | 返回 NULL；`dual_source` 假，不限制第二项；第一项交出 `ONE`/`ZERO`/`ADD` |
| SRC1 因子在第二个渲染目标 | `IndependentBlendEnable=1`，第二项 `BlendEnable=1`，四个因子依次 16、17、18、19 | 返回 NULL；`dual_source` 假；第二项照样映射为 SRC1 系列 |
| 双源因子在关混合的第二个渲染目标 | `IndependentBlendEnable=1`，第二项 `BlendEnable=0`，四个因子依次 16、17、18、19，颜色运算 `MIN`、alpha 运算 `MAX`，写掩码 0x5；另一次第二项 `DestBlendAlpha=12` | 两次都返回 NULL，第二项交出 `ONE`/`ZERO`/`ADD`、写掩码 0x5；第二次 `note` 为空（不读关混合的因子） |
| 双源时第二个渲染目标开混合 | 第一项双源，第二项 `BlendEnable=1` | 返回 NULL；第二项不混合、写掩码 0 |
| 逻辑运算 | 第一项 `BlendEnable=0`、`LogicOpEnable=1`，`LogicOp` 取 0～15 | 16 次都返回 NULL；`logic_op_enable` 真；`logic_op` 按下面的表映射；附件 `blendEnable` 假 |
| 混合加逻辑运算 | 第一项两个开关都是 1 | 返回原因串；`unsupported` 为假 |
| 独立混合加逻辑运算 | `IndependentBlendEnable=1`，第一项或第二项开逻辑运算 | 返回原因串，写出渲染目标序号与原值 |
| alpha 转覆盖 | `AlphaToCoverageEnable=1` 与 2 | 返回 NULL；`alpha_to_coverage_enable` 真；其余字段与缺省相同 |
| 写掩码为 0 | 第一项开混合，掩码 0 | 返回 NULL；附件不混合、因子 ONE/ZERO/ADD、`color_write_mask` 0 |
| MIN/MAX 同类 | 颜色与 alpha 都取 MIN，再都取 MAX | 返回 NULL；两个运算都映射为 MIN/MAX |
| MIN/MAX 与别的运算交叉 | 颜色 MIN、alpha ADD；颜色 ADD、alpha MAX；颜色 MAX、alpha MIN；颜色 MAX、alpha SUBTRACT | 四次都返回 NULL；两个运算按原样映射 |
| 交叉时运算越出枚举 | 颜色 MIN、alpha 6；颜色 0、alpha MAX | 两次都返回 NULL，越出枚举的一路按 ADD，`note` 写出字段与原值 |
| 开发板实测描述 | 上面的独立混合描述 | 返回 NULL；`RT[0]` 映射为 6/7/ADD/1/0/ADD，`RT[1]` 为 1/1/ADD/1/1/MAX，`RT[2]` 为 14/1/MIN/7/6/ADD，`RT[3]` 关混合取缺省 |
| 因子表 | 19 个因子逐个设进颜色与 alpha 的四个因子位置，开混合 | 每次都返回 NULL；四个位置都等于下表的映射；`uses_blend_factor` 只在 14、15、20、21 时为真 |
| 运算表 | 5 个运算逐个设进颜色与 alpha 的运算 | 每次都返回 NULL；两个位置都等于下表的映射 |
| 动态因子 | 四个动态因子依次设进四个位置 | 返回 NULL；映射为 CONSTANT 系列；`uses_blend_factor` 真；关混合时为假，交出 `ONE`/`ZERO`/`ADD` |
| 表外取值 | 上面的表外值逐个输入（开着混合） | 每次都返回 NULL，因子按 ZERO、运算按 ADD，`note` 写出字段名与原值；写掩码 0x10 只取低 4 位得 0（附件不混合），0xff 得 0xf |
| 被使用的附件个数 | 独立混合、`render_target_count=2`、RT2～7 全 0 且两个开关同开；双源加个数 2；个数 0；个数 9 | 前三次返回 NULL、`note` 为空、附件 2 起为零；个数 0 时逻辑运算开关仍取 RT0；个数 9 返回原因串 |
| 空附件与能力 | 空附件掩码 0x1；缺 `logicOp`、`dualSrcBlend`、`independentBlend` 各一次；能力为空 | 空附件不混合、写掩码 0；三种缺能力各返回原因串且 `unsupported` 真；附件都相同时缺 `independentBlend` 照建 |

## 期望映射表

期望值照 vkd3d-proton 的同名映射：因子 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4014-4060]，运算 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4062-4080]，逻辑运算 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4148-4188]。

### 因子

| D3D12 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
|---|---|---|---|---|---|---|---|---|---|---|
| Vulkan | 0 | 1 | 2 | 3 | 6 | 7 | 8 | 9 | 4 | 5 |

| D3D12 | 11 | 14 | 15 | 16 | 17 | 18 | 19 | 20 | 21 |
|---|---|---|---|---|---|---|---|---|---|
| Vulkan | 14 | 10 | 11 | 15 | 16 | 17 | 18 | 12 | 13 |

### 运算

| D3D12 | 1 `ADD` | 2 `SUBTRACT` | 3 `REV_SUBTRACT` | 4 `MIN` | 5 `MAX` |
|---|---|---|---|---|---|
| Vulkan | 0 `ADD` | 1 `SUBTRACT` | 2 `REVERSE_SUBTRACT` | 3 `MIN` | 4 `MAX` |

### 逻辑运算

| D3D12 | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| Vulkan | 0 | 15 | 3 | 12 | 5 | 10 | 1 | 14 |

| D3D12 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 |
|---|---|---|---|---|---|---|---|---|
| Vulkan | 7 | 8 | 6 | 9 | 2 | 4 | 11 | 13 |

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编改动的单元：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_blend_vk.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_blend_vk_test.c` | x64 | 退出码 0、`warning:` 0 行 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。ARM64 的命令另把 `vcvarsall` 的架构换成 `x64_arm64`。命令与输出对象留在自测的临时目录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-12 | —（未上板） | 混合描述翻 Vulkan 颜色混合状态的纯函数接入：缺省、独立混合、共用混合、双源、逻辑运算、alpha 转覆盖、写掩码为 0 与各类拒绝各有用例；19 个因子、5 个运算与 16 个逻辑运算逐项核对。x64 单测 206 OK、0 fail、1 skip，`d3d12` 套件 57 条（此前 56 条），新增 `D12-PSO-BLEND` 一条，`d3d12_blend_vk_test: PASS (0 checks failed)`。ARM64 的 `-D3d12` 档退出码 0，`rk3588gpu_umd12.dll` 19,653,120 字节（此前 19,642,880，增大 10,240），仍只导出 `OpenAdapter12`。`-device`、`-pso`、`-compute` 三组 WARP 探针的 `RESULT` 与改动前相同（`pass=1`、`pass=8`、`pass=8`，`fail=0`），逐行比较除 pid、耗时、句柄数、私有内存与 GPU 地址外无差异。改动的编译单元按原命令加 `/WX` 另编，x64 与 ARM64 各退出码 0、`warning:` 0 行。子项目检查末行 `subprojects ok`，退出码 0。 |
| 2026-11-14 | —（未上板） | 颜色与 alpha 运算互不约束：颜色 MIN/MAX 配别的 alpha 运算不再拒绝；关混合的渲染目标 1～7 带 SRC1 因子不再拒绝。新用例在改动前的源文件上失败（`d3d12_blend_vk_test: FAIL (14 checks failed)`），改后通过。x64 单测 239 OK、0 fail、1 skip，`d3d12` 套件 70 条。开发板上待核：两个架构 `RK_D3D12_LEVEL=11_0 d3d12probe -gfx` 的 `gfx_states` 三项都建成、设备未移除；ARM64 详细日志的 `blend attachments` 一行写出 `RT[2] blend=1 color=14/1/op3 alpha=7/6/op0`（开发板此前以 `blend: RenderTarget[2].BlendOp=4 and BlendOpAlpha=1 mix MIN/MAX with another operation` 拒绝，返回 `0x80070057`） |
| 2026-11-14 | —（未上板） | 关混合的附件交出 `ONE`/`ZERO`/`ADD`，不交 D3D12 填的因子与运算，写掩码照原样：Vulkan 在设备没开 `dualSrcBlend` 时不看 `blendEnable`，一律不许出现 SRC1 系列因子。新用例在改动前的源文件上失败（`d3d12_blend_vk_test: FAIL (14 checks failed)`），改后通过（`PASS (0 checks failed)`）。`d3d12_blend_vk.c` 加 `/WX` 另编，x64 与 ARM64 各退出码 0；单测单元 x64 加 `/WX` 退出码 0 |
| 2026-11-14 | 30.0.1114.1757 | 开发板（ARM64，`RK_D3D12_LEVEL=11_0`、`RK_D3D12_VERBOSE=1`，`d3d12probe -gfx` 的 `gfx_states` 混合一项）：管线状态建成、设备未移除；详细行 `blend attachments (Vulkan values, independent): RT[0] blend=1 color=6/7/op0 alpha=1/0/op0 mask=0xf, RT[1] blend=1 color=1/1/op0 alpha=1/1/op4 mask=0xf, RT[2] blend=1 color=14/1/op3 alpha=7/6/op0 mask=0xf, RT[3] blend=0 color=1/0/op0 alpha=1/0/op0 mask=0xf …`：颜色与透明度各用一种 `MIN`/`MAX` 的组合按原样交出，关混合的附件为 `ONE`/`ZERO`/`ADD`。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
