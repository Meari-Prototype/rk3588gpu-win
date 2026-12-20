# D3D11.1 接口的测试

本文件写这个模块怎么测、判据是什么。取值见 [reference.md](reference.md)。

## 单元测试

单测在 `UmdPolicy_test.cpp`（测名 `d3d10umd_umd_policy`，随 `pwsh -File mesa\build.ps1 -Arch x64 -Test` 运行），各节各管一段：

| 节 | 覆盖什么 |
|---|---|
| 开关判定 | 都不设为缺省开；三处各自关闭与多处同关的次序；环境变量取 `1`（旧写法，等同缺省）、`0`（关）与其它值（按缺省开）；旧打开文件在场；回退开关开着时任何组合都判关。判定结果接版本表：缺省开（接口档缺省 26）报 12 项，旧写法与接口档关闭（`RK_UMD_DDI=111`）报 7 项（10.x 六项加 11.1 一项），三处关闭报 10.x 的 6 项逐项相同，回退报 3 项。`D3D10_2DDICAPS_TYPE` 的每个枚举值都输入一遍，未知类型按现有做法不回答；缺省开时 11.1 能力按"开关开"应答，关闭与回退时不应答 |
| 常量缓冲窗口 | 偏移 0 / 非 0 / 越界，常数个数 0 与上限；探针实测的 16 常数倍数与非倍数值 |
| DXGI 表版本 | 按 1.0～1.3 各档判点（含开发板上 dwm 的产品版本）；让出与收回未接时的回执与 `pDiscarded` 应答 |
| 强制采样数 | 光栅状态 `ForcedSampleCount` 的收与拒：panfrost 屏收 0、1、4、8、16，0～17 逐值输入并核其余取值与 32、`0xFFFFFFFF` 等极端值拒；软件屏上 0、1 收、大于 1 拒；开发板上 dwm 实际送的 1 |
| 直接翻转询问 | 两个资源的句柄与 KMT 分配、2D、单级、单层、单采样（0 与 1 都算单采样）、同宽高、同 B8G8R8A8 族（UNORM / SRGB / X8）、同行距、第一份可显示、第二份主表面、`IMMEDIATE` 回 `FALSE`，每项单独不满足与两份都错的次序；主表面位的置位规则与"加位不改交帧路线答案"；行距与格式族的取值；并原样输入开发板上应用的可显示缓冲（0x20002 / 0xa8、1920×1080、行距 7680）与 dwm 的交换链缓冲（0x0 / 0xa8、同样尺寸与行距），两份都判 `TRUE` |

开发板判据与两条显示路径的回归判据见[回归判据](../../../testing/board/regression/README.md)。

## 电脑上的实测

用 D3D11 运行时、`D3D_DRIVER_TYPE_SOFTWARE` 装 x64 版驱动，`RK_D3D10_FAKE_SCREEN=pan10`，运行 `d3d11probe -swdll`。六种设置都是 `TEST device_created PASS`。（下表「报几项」是当时的版本表；现行接口档缺省 26 报 12 项，接口档关闭报 7 项。）

| 设置 | 开关行（括号里的来源） | 报几项 | `CreateDevice: Interface=` | 接受设备的行 |
|---|---|---|---|---|
| 什么都不设 | `on … (default)` | 9 | `0x000b000f` | `d3d11: runtime accepted the D3D11.1 DDI device` |
| `RK_UMD_D3D11=1` | `on … (default; env RK_UMD_D3D11=1 is no longer needed)` | 9 | `0x000b000f` | 同上 |
| `RK_UMD_D3D11=0` | `off … (env RK_UMD_D3D11=0)` | 6 | `0x000a000a` | `fl101: runtime accepted the FL 10_1 device` |
| 文件 `C:\rock5t\rk_umd_d3d11_off.txt` | `off … (file C:\rock5t\rk_umd_d3d11_off.txt)` | 6 | `0x000a000a` | 同上 |
| DLL 同目录的 `rk_umd_d3d11_off.txt` | `off … (file <DLL 目录>\rk_umd_d3d11_off.txt)` | 6 | `0x000a000a` | 同上 |
| `RK_UMD_FL100=1` | `off … (D3D10.0 fallback wins: env RK_UMD_FL100=1)` | 3 | `0x000a0009`（FL 10_0） | — |

`ForcedSampleCount` 在 FL 10_1 设备上的回执：

| `ForcedSampleCount` | 开关开（11.1 接口） | 开关关（10.1 接口） |
|---|---|---|
| 0 | `S_OK` | `S_OK` |
| 1 | `S_OK` | `0x80070057`（运行时拒绝） |
| 4、8、16 | `0x80070057`（运行时拒绝） | 同左 |

- 建设备的接口行：`CreateDevice: Interface=0x000b000f Version=0x0000000a Flags=0x00000002`。
- 选项读数：开关开时 `om_logic_op=1 uav_fsc=0 ms_rtv_fsc1=1`；开关关时三项全 0。
- 开关开时日志没有 `CreateRasterizerState11_1 … REJECT` 行（dwm 送的 1 收下，不写日志）。
- 11.1 格式能力位：`RK_UMD_D3D11=1` 加 `RK_D3D10_FAKE_SCREEN=pan10`，`d3d11probe -swdll` 缺省套的 `TEST device_created PASS`、用户态驱动日志有 `d3d11: runtime accepted the D3D11.1 DDI device (FL 10_1) …`——运行时的族内核对带着新位通过。开关关时同一探针的格式问答日志与 10.x 设备逐行相同。
- D2D 文字链：`d3d11probe -d2dtext -swdll` 的五个文字条带（灰度 / ClearType / 图标 / 粗体 / 斜体）与 WARP 逐像素零差异（`d2d_warpdiff bad px=0`）。这只证明 11.1 前端的 D2D 文字链在软件屏下正确。

## 开发板测试

1. 开关开（接口档缺省 26）：新 dwm 的日志报 12 项，`CreateDevice: Interface=0x000b0027`；接口档关闭时报 7 项、`CreateDevice: Interface=0x000b000f`。有 `d3d11: runtime accepted the D3D11.1 DDI device` 一行，没有 `REJECT`；Linkr 截图是完整桌面，任务栏正常。
2. 探针：`-d3d111` 在 ARM64、x64、x86 三种架构下都是 `RESULT pass=6 fail=0 exit=0 fl=10_1`；缺省套件 `pass=8 fail=0`。
3. 应用：Edge 的 GPU 进程用 11.1 接口建设备，被运行时接受，没有 `REJECT`；`edge://gpu` 里画布、合成、WebGL 都是硬件加速，原文 `WebGPU: Hardware accelerated`。
4. 开关关：新路径回归 75 步 0 失败。
5. 开关开：新路径回归的两步失败都是判据问题——`-d3d111` 的判据不认名字后的对齐空格；`kmtprobe alloc -Evict` 的对象核对用整块适配器的计数，dwm 在 11.1 接口下遇到显存压力会成批释放和重建资源，落进了核对窗口。

## 限制

- 彩色表情在电脑软件屏上无法验证：彩色字形着色器用 temp 数组间接寻址，softpipe 的 TGSI 解释器断言中止进程。表情判据只在开发板的真 GPU 上验证。
- 直接翻转询问回 `TRUE` 之后是否真的进直接翻转，取决于内核侧的翻页核对（[直接翻转](../../../display/present/independent-flip/README.md#职责)）。
- 11.0 接口（`0x000b000a`、`0x000b000b`）不报；运行时选了时 `CreateDevice` 写原因回 `E_FAIL`，这条路径只在没有 11.1 支持的旧运行时上出现，未在开发板上验证。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.2000 | 开关开、dwm 用 11.1 接口建设备，运行时接受后随即崩溃：异常码 `0xc00001ad`，dwm 约每 8 秒重启一次，第一个口的任务栏全黑。日志末行为 `CreateRasterizerState11_1: REJECT ForcedSampleCount=1`。删掉开关文件后，下一个 dwm 回到 10.1 接口，桌面恢复 |
| 2026-10-24 | 0.0.1024.2103、0.0.1024.2118 | 开关开：dwm 报 9 项，有 "runtime accepted" 与 `ForcedSampleCount=1 accepted, built as 0` 两行，没有 `REJECT`；2 分钟内没有 dwm 崩溃；Linkr 截图是完整桌面，任务栏正常。探针 `-d3d111` 三种架构都 `RESULT pass=6 fail=0 exit=0 fl=10_1`，缺省套件 `pass=8 fail=0`。Edge 硬件加速，`WebGPU: Hardware accelerated` |
| 2026-10-24 | 0.0.1024.2118 | 开关关：新路径回归 75 步 0 失败。开关开：75 步 2 步失败，两步都是判据问题（对齐空格、对象核对窗口） |
| 2026-10-25 | —（电脑实测） | 六种设置都是 `TEST device_created PASS`；`ForcedSampleCount` 0 / 1 / 4 / 8 / 16 的回执与上表一致 |
| 2026-11-05 | 0.0.1105.405 | 开关不设：dwm `CreateDevice: D3D11.1 DDI device (FL 10_1)`，日志有 `ForcedSampleCount=1 accepted, rasterized at the pixel center with the single-sample variant`；探针 `-d3d111` `pass=6 fail=0 fl=10_1`，缺省套件 `pass=8 fail=0`；Linkr 截图是桌面。功能等级开关开：ARM64、x64、x86 的 `clearview` PASS，只含深度的一项没有运行，因为运行时报 `ClearViewAlsoSupportsDepthOnlyFormats=0` |
