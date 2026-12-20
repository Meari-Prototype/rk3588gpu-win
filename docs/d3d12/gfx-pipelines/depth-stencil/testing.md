# 深度模板的测试

上级：[深度模板](README.md)。步骤与理由见 [design.md](design.md)。

一个用例，套件是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-PSO-DS` | `d3d12_depth_stencil_vk_test` | `d3d12_depth_stencil_vk.c` 的纯函数 |

用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时末行是：

```
d3d12_depth_stencil_vk_test: PASS (0 checks failed)
```

退出码非 0 表示失败。

## 输入

开发板实测的描述有一份：运行时在 `11_0` 等级建设备时建内部图形管线，它的深度模板描述是 `DepthEnable=0`、`DepthWriteMask=1`、`DepthFunc=2`、`StencilEnable=0`、`FrontEnable=0`、`BackEnable=0`、四个掩码 0x00、两面的四项是 `1/1/1/8`、`DepthBoundsTestEnable=0`。这一份逐字段原样写进"运行时的内部图形管线"用例。

缺省描述按 `d3dx12.h` 的 `CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT)` 构造取值写进用例（[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/cd3dx12-depth-stencil-desc]），属按公开构造设想的值，开发板上待记：`DepthEnable=1`、`DepthWriteMask=1`、`DepthFunc=2`、`StencilEnable=0`、四个掩码 0xff、两面的四项是 `1/1/1/8`、`DepthBoundsTestEnable=0`。D3D12 的公开描述没有 `FrontEnable` 与 `BackEnable`，用例按设想值取 1 与 1（`D3D12_DEFAULT` 的 `StencilEnable=FALSE` 时两面不参与；状态对象模块的缺省描述用例取 0 与 0 只因模板关闭），开发板上待记。

表外取值按 DDI 的枚举输入 0 与上限加一：写掩码 2 与 255，比较函数 0 与 9，模板运算 0 与 9；这些取值不拒绝，被使用时按缺省值翻译并记 `note`。BOOL 字段另输入 1 与 2，核对非 0 即真。

## 用例

| 用例 | 输入 | 核对 |
|---|---|---|
| 缺省描述 | 上面的缺省值 | 返回 NULL；深度测试与写入都真、比较 LESS、范围测试假、两个界限 0 与 1、模板测试假、动态标志假；正面与背面全零；描述为空与输出为空各返回对应的原因 |
| 关深度 | `DepthEnable=0`、`DepthWriteMask=0`；再取 `DepthEnable=2`、`DepthWriteMask=1`；再在关闭时取 `DepthFunc=3` | 前一次深度测试与写入都假、比较 `NEVER`；第二次两者都真、比较 `LESS`；第三次比较仍为 `NEVER` |
| 只读深度 | `DepthEnable=1`、`DepthWriteMask=0`，`DepthFunc` 取 2 与 7 | 两次深度测试都真、写入都假；比较依次 LESS 与 `GREATER_OR_EQUAL` |
| 关闭深度而写掩码非零 | `DepthEnable=0`、`DepthWriteMask=1`；`DepthEnable=1` 时写掩码取 2、255；`DepthEnable=0` 时写掩码取 2、`DepthFunc=0` | 都返回 NULL；第一次与最后一次深度测试与写入都假、比较 `NEVER`、`note` 为空；写掩码 2 不写、255 写，`note` 写出原值 |
| 运行时的内部图形管线 | 开发板实测的描述，逐字段原样（见"输入"） | 返回 NULL；深度测试与写入都假、比较 `NEVER`、范围测试假、两个界限 0 与 1、模板测试假、动态标志假；正面与背面全零 |
| 模板两面不同 | `StencilEnable=1`，两面都开；正面 `ZERO/REPLACE/INCR_SAT/EQUAL`、掩码 0x0f/0x80；背面 `DECR_SAT/INVERT/INCR/LESS`、掩码 0x00/0xff | 返回 NULL；模板测试与动态标志都真；正面映射为 `ZERO/REPLACE/INCREMENT_AND_CLAMP/EQUAL` 与两个掩码；背面映射为 `DECREMENT_AND_CLAMP/INVERT/INCREMENT_AND_WRAP/LESS` 与两个掩码；两面参考值都是 0 |
| 两面的关闭开关 | `FrontEnable` 与 `BackEnable` 取 (1,1)、(0,1)、(1,0)、(0,0)，再取 `FrontEnable=2` | 开的一面按原值映射；关的一面三个运算都取 `KEEP`、比较是 `ALWAYS`，两个掩码按输入保留，参考值 0；两面都关时模板测试仍为真；`FrontEnable=2` 当作开；任一面关时 `face_flag_off` 为真 |
| 比较函数 | `DepthFunc`、`FrontFace.StencilFunc`、`BackFace.StencilFunc` 逐个取 1～8 | 八次都返回 NULL；三处都按下面的表映射；再取 0 与 9 时深度、正面、背面各返回 NULL、按 `NEVER` 翻译，`note` 写出字段与原值 |
| 模板运算 | 两面的三个位置逐个同时取 1～8 | 八次都返回 NULL；六处都按下面的表映射；每个位置取 0 与 9（两面共 12 次）时各返回 NULL、按 `KEEP` 翻译，`note` 写出面、字段与原值 |
| 深度范围测试 | `DepthBoundsTestEnable` 取 0、1、2 | 0 返回 NULL，范围测试假、界限 0 与 1；1 与 2 返回 NULL，范围测试真，两个界限按描述交出 |
| 掩码 | 两面四个掩码同时取 0x00、0x0f、0x80、0xff；再让两面取不同值 | 每次四个字段原样交出；正面与背面的掩码互不串用 |
| 模板关闭时不读两面 | `StencilEnable=0`，两面全 0 且背面 `StencilDepthFailOp=9` | 返回 NULL，`note` 为空，正反面结构全零，`face_flag_off` 为假 |

## 期望映射表

期望值照 vkd3d-proton 的同名映射：比较函数 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3900-3924]，模板运算 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3874-3898]。

### 比较函数

| D3D12 | 1 `NEVER` | 2 `LESS` | 3 `EQUAL` | 4 `LESS_EQUAL` |
|---|---|---|---|---|
| Vulkan | 0 | 1 | 2 | 3 |

| D3D12 | 5 `GREATER` | 6 `NOT_EQUAL` | 7 `GREATER_EQUAL` | 8 `ALWAYS` |
|---|---|---|---|---|
| Vulkan | 4 | 5 | 6 | 7 |

### 模板运算

| D3D12 | 1 `KEEP` | 2 `ZERO` | 3 `REPLACE` | 4 `INCR_SAT` |
|---|---|---|---|---|
| Vulkan | 0 | 1 | 2 | 3 |

| D3D12 | 5 `DECR_SAT` | 6 `INVERT` | 7 `INCR` | 8 `DECR` |
|---|---|---|---|---|
| Vulkan | 4 | 5 | 6 | 7 |

## 开发板判据

以 `RK_D3D12_LEVEL=11_0` 在开发板上建设备，两个架构各核下面三项：

| 项 | 通过的条件 |
|---|---|
| 建设备 | `D3D12CreateDevice` 回 `hr=0x00000000` |
| 用户态驱动日志的深度模板建成行 | `pfnCreateDepthStencilState: depth stencil state … created: DepthEnable=0, DepthWriteMask=1, …` 之后没有 `depth stencil state translate failed` 的拒绝行 |
| 探针 `d3d12probe -gfx` | 末行 `RESULT … fail=0`（判定表见[图形探针](../../testing/probe-graphics/README.md)） |

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编改动的单元：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_depth_stencil_vk.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_depth_stencil_vk_test.c` | x64 | 退出码 0、`warning:` 0 行 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。ARM64 的命令另把 `vcvarsall` 的架构换成 `x64_arm64`。命令与输出对象留在自测的临时目录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-12 | —（未上板） | 深度模板描述翻 Vulkan 深度模板状态的纯函数接入：缺省、关深度、只读深度、关闭深度而写掩码非零的拒绝、模板两面不同、两面的关闭开关四种组合、比较函数八种、模板运算八种、深度范围测试的拒绝与四档掩码各有用例。x64 单测 208 OK、0 fail、1 skip，`d3d12` 套件 59 条（此前 58 条），新增 `D12-PSO-DS` 一条，`d3d12_depth_stencil_vk_test: PASS (0 checks failed)`。ARM64 的 `-D3d12` 档退出码 0，`rk3588gpu_umd12.dll` 19,653,120 字节（与混合、光栅化模块时相同：本模块的函数还没有调用方，链接器没有把目标文件拉进 DLL），仍只导出 `OpenAdapter12`。`-device`、`-pso`、`-compute` 三组 WARP 探针的 `RESULT` 与改动前相同（`pass=1`、`pass=8`、`pass=8`，`fail=0`），逐行比较除 pid、耗时、句柄数、私有内存与 GPU 地址外无差异。改动的编译单元按原命令加 `/WX` 另编，x64 与 ARM64 各退出码 0、`warning:` 0 行。子项目检查末行 `subprojects ok`，退出码 0。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
