# 格式表与格式能力的测试

本文件写格式表与格式能力的单测用例、电脑上的检查、开发板上要看的日志行，以及开发板实测与验证记录。规则见 [design.md](design.md)，日志行的格式见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全过；`d3d12` 套件里的 `D12-TEX-FMT` 与 `D12-TEX-FMT (support)` 两行 `OK` |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |
| 改动的单元 | 从构建目录的 `ninja -t commands` 取原命令，附加 `/WX`，把 `/Fo`、`/Fd` 指到临时目录后另编 | 两个架构各编一份；驱动的三个文件（含 `d3d12_ddi_tables.c`）与三个测试文件都编，0 警告 |

- 单测直接调用纯函数，并用一张假后端建出设备对象调用两个入口：假后端交回固定的特性位与采样数掩码，记录查询的 pipe 格式与调用次序。不建真的设备。
- 测试文件也要过 `/WX`：测试里的指针类型与符号比较警告只在测试单元里出现，遗漏编译测试单元会遗漏这类问题。

## 单测的用例

`tests/d3d12_format_support_test.c` 按下面的分组核对。

| 分组 | 输入 | 核对的内容 |
|---|---|---|
| 纯函数 | 颜色组、深度组、无附件位组；采样数 0、1、2、4、8、16、32 | 单个格式的答案；族内交集对全 1、含 0、空数组的回答 |
| 位换算 | 格式 28 与只作采样视图的深度视图、`D24_UNORM_S8_UINT`、`A8_UNORM`、`BC1_UNORM`、`R10G10B10_XR_BIAS_A2_UNORM` | 格式 28 的整套位、不含两个多重采样位的整套位；`NOT_SUPPORTED` 只一位；深度视图只有采样位与 gather；A8 与压缩格式没有 UAV 两位；深度格式没有混合、缓冲与着色器位 |
| 规则表 | 无类型母格式（`R8G8B8A8_TYPELESS`、`R16G16B16A16_TYPELESS`、`R24G8_TYPELESS`、`BC1_TYPELESS`、`B8G8R8X8_TYPELESS`）；十个整数格式各按无线性过滤位与带线性过滤位两组特性；没有线性过滤位的 `R16G16B16A16_FLOAT`；有混合位无颜色附件位的 `R16G16B16A16_UNORM`；四个深度视图格式 | 无类型母格式只剩 `DISPLAY` 与 `MULTIPLANE_OVERLAY`；整数格式不报 `SHADER_SAMPLE` 与 `BLENDABLE`、报渲染目标、gather 与 `MULTISAMPLE_LOAD`；没有线性过滤位时只报 gather；没有颜色附件位时不报 `BLENDABLE`；读模板分量的两个视图只报 gather；`d3d12_format_typeless` 在 0～191 中恰有 22 个 |
| `B8G8R8X8_UNORM` 经入口 | 假后端对 `B8G8R8A8_UNORM` 与 `B8G8R8X8_UNORM` 交回同一组特性 | 查询的 pipe 格式是 `d3d12_format_resource_pipe` 的回答；两者的回答只差 `DISPLAY` |
| 视频位与平面视图并入 | 五组三类判定 × NV12、P010、YUY2、AYUV 与三个 RGB 处理格式；枚举原值 103、104、107、100；开发板实测 `0xE08` 版本 2 读数与节点映射下的 0～191 全表 | NV12 与 P010 在报告解码时置 `DECODER_OUTPUT`；YUY2 在报告解码且报出了收 YUY2 的解码 profile 时置该位，未报出该 profile 时不置；AYUV 仅在报告视频处理时置 `VIDEO_PROCESSOR_INPUT`、不置 `DECODER_OUTPUT`；0～191 全表四个视频位分别与解码输出计划及两平面判定、视频处理格式表、NV12 编码输入一致；经入口查询 NV12、P010 时并入各平面视图格式的图像特性 |
| 入口 | 格式 28、输出指针为空、设备句柄为空 | 回答值；格式 2 查两遍只写一行 `format caps` 关键行，详细开关关着时没有逐次答复行；两处原因中各带对象与字段；设备为空时回答 0 |
| 采样数 | 采样数 0～33、质量标志 0、1、2；架构表 v10、v12、空 | 1 采样回答 1；0、不是 2 的幂、大于 32 回答 0；`TILED_RESOURCE` 回答 0；v10 的 2 采样回答 0 并写原因；架构不是 v10 时 2 采样按掩码回答 |
| 族内查询 | `R16G16B16A16_TYPELESS`、`R16G16B16A16_UNORM`（每次换一台新设备） | 一行答复的查询次数：无类型母格式查 7 次（自己一次加族内六个成员，没有取数格式）；`R16G16B16A16_UNORM` 查 8 次（自己一次、族内六个成员、取数格式一次）；先查询多重采样质量时同样是 7 次；查询的 pipe 格式按族内成员顺序 |
| 全部取值 | `dxgiformat.h` 的 0～191 与表外数 | 每个取值都写出答案；只有 `R10G10B10_XR_BIAS_A2_UNORM` 报 `NOT_SUPPORTED`；没有资源格式的回答 0；读深度分量的两个视图只有采样位与 gather、读模板分量的两个只有 gather；无类型母格式只有 `DISPLAY` 与 `MULTIPLANE_OVERLAY`；整数格式没有 `SHADER_SAMPLE` 与 `BLENDABLE`；深度 DXGI 格式有渲染目标、没有着色器与 UAV 位；只有六种交换链缓冲格式报 `DISPLAY`、三族九个成员报 `MULTIPLANE_OVERLAY`；不报 TILED 与视频位 |
| 全部取值 × 采样档 | 0～191 与表外数 × 采样数 0～33 × 质量标志 0、1、2 | 名单内格式、深度视图、没有资源格式的回答 0；其余按族内交集与采样数掩码 |
| 开发板实测的六个格式 | 格式 28、87、24、10、29、91 | 回答 `0x22c71f`（28、87）、`0x22471f`（24、10）与 `0x22c61f`（29、91）：去掉 `DISPLAY` 与 `MULTIPLANE_OVERLAY` 是开发板实测的 `0x2471f` 与 `0x2461f`；同一格式第二次查询回答不变；每个格式一行 `format caps` 关键行 |
| 答复表与逐次计算等价 | 假后端按 pipe 格式交回不同的特性与采样数掩码；DXGI 格式号 0～191 与表外数 × 采样数 {0, 1, 2, 3, 4, 5, 8, 16, 31, 32, 33} × 标志 {0, `TILED_RESOURCE`}；v10 与 v12；先查询格式支持与先查询多重采样质量各一遍 | 第一次与第二次查询的答案都等于测试里按逐次计算规则写的参照（格式自身的两组特性、平面视图并入、按采样数逐次的族内交集、顶点缓冲判定、视频位） |
| 答复表的缓存与失败 | 格式 28、`R16G16B16A16_UNORM` 与 NV12；假后端让下一次格式能力查询失败，或让格式自身之后的第一次（族内成员）失败 | 同一格式第二次查询（两个入口任一）不再调用后端；后端失败那一次回答 0、不记进表，下一次查询重新调用后端并回答 1；族内成员失败那一次格式支持不报两个多重采样位、不记进表；格式自身查询失败时格式支持回答 0、不判视频位（三类判定的计数不增加），下一次查到后判一次；表外的格式号不进表，每次照逐次计算（没有资源格式，不查询后端，回答 0） |
| 开发板实测输入的日志 | 按开发板那一轮的次序查格式 1 的采样数 2～31（标志 `0x0`，v10），运行两轮；另查格式 28 的 2、4、8、16、31 采样与格式 45 的 4、8、16 采样 | 2 采样回答 0 并只写一次 `v10 (Mali-G610) has no 2-sample counts` 原因行，3 回答 0，4 回答 1；格式 28 回答 0、1、1、1、0，格式 45 回答 1、1、1（开发板实测）；详细开关关着时两轮只有格式 1 的一行 `format caps` 关键行与一行原因行，没有逐次答复行；详细开关开着时每次查询一行详细行 |
| 汇总 | 上一组两轮之后写一次汇总 | 汇总行里没有 `pfnCheckMultisampleQualityLevels:` 的逐次答复键；本模块的键只有 `format caps` 与原因键 |
| 顶点缓冲位 | 假后端缓冲特性含 `VERTEX_BUFFER`：0～191 逐个查入口；查 88 与 87 时读假后端的记录；缓冲特性不含 `VERTEX_BUFFER`：47 个允许取值逐个查入口 | `VERTEX_BUFFER` 位恰好在 47 个允许取值上为 1，65、67、29 为 0；查 88 的记录里是取数格式 `PIPE_FORMAT_B8G8R8_UNORM`、查 87 是 `B8G8R8A8_UNORM`；无特性时 47 个取值的位都为 0，其余位不变 |

`tests/d3d12_format_test.c` 核对格式表：0～191 与表外数逐个比对视图格式、字节数、资源格式与平面数的期望表，有视图格式的取值是 73 个（含 88、93、191，BC1 两个取值是 `DXT1_RGBA` 与 `DXT1_SRGBA`）；`d3d12_format_rtv_pipe` 与 `d3d12_format_dsv` 对四个深度格式、深度模板四族、`R32_FLOAT`、`R16_UNORM`、无类型颜色格式、`UNKNOWN` 与表外数的回答，包括两个面与深度偏移的单位。顶点取数格式：0～191 与表外数（含 `0xffffffff`）逐个调 `d3d12_format_vertex_pipe`，回答非 `NONE` 的恰是 47 个允许取值，88 回答 `PIPE_FORMAT_B8G8R8_UNORM`，其余 46 个等于 `d3d12_format_to_pipe` 的回答；29、65、67 与 0 回答 `NONE`。`tests/d3d12_draw_panvk_cases.c` 把渲染目标与深度模板的换算结果与 vkd3d-proton 的 `vkd3d_formats`、`vkd3d_depth_stencil_formats` 两张表逐项对照。

`tests/d3d12_texture_panvk_cases.c`（由 `d3d12_panvk_device_test` 在内部逻辑设备上运行）另核 Vulkan 格式的换算：`B8G8R8X8_TYPELESS`（87）、`B8G8R8X8_UNORM`（88）、`B8G8R8X8_UNORM_SRGB`（93）按资源格式表换成 pipe 格式，再经 `d3d12_panvk_vk_format` 得 `VK_FORMAT_B8G8R8A8_UNORM` 或 `_SRGB`；后端表的格式能力与同族 `B8G8R8A8` 的四组量相同、最优平铺非 0 且含颜色附件位；按渲染目标加采样的用途经后端表建一张 64×64 的图像。

- 开发板上格式能力的两个入口没有实收参数。输入按"单测要求"逐个给出：`dxgiformat.h` 的全部取值、每个名单内格式、采样数 0～33 与质量标志 0、1、2。
- 入口用例按原样输入格式 28（`DXGI_FORMAT_R8G8B8A8_UNORM`）；建交换链缓冲时运行时查的另外五个格式号 87、24、10、29、91 与当时的回答写在"开发板实测的六个格式"一行。
- 开发板上通用级建设备时运行时查询的是格式 50（`DXGI_FORMAT_R8G8_UINT` [SDK: shared/dxgiformat.h:63]），回答 `0x2471a`；这个取值由"全部取值"一组逐个核对。
- 假后端交回的特性位含采样图像、线性过滤、存储图像、颜色附件、颜色混合、深度模板附件、顶点缓冲与有类型缓冲位，采样数掩码是 1、2、4、8、16。期望值按 D3D 用户态驱动的能力规则独立写，不照被测代码的中间结果。

## 开发板上的检查

在开发板上设 `RK_D3D12=1` 与 `RK_D3D12_VERBOSE=1`，按下面的次序看驱动日志。

| 看什么 | 日志行 | 判据 |
|---|---|---|
| 每个格式的答复 | `K format caps: format <号>: support 0x<位> (without video bits), quality levels 2:<档> 4:<档> 8:<档> 16:<档> 32:<档> …` | 不开详细开关也写；本进程每个格式一行；第一轮查询之后建设备不再多出这类关键行 |
| 格式支持的回答 | `V pfnCheckFormatSupport: format <号> -> 0x<位>` | 只在详细开关下出现，每次查询一行；`-tex` 的 `tex_fmt` 打印的格式与这里的值一致 |
| 多重采样质量的回答 | `V pfnCheckMultisampleQualityLevels: format <号> samples <个数> flags 0x<标志> -> <档数>` | 只在详细开关下出现；1 采样回答 1；4 采样对渲染目标与深度模板格式回答 1；v10 没有 2 采样 |
| 建设备的耗时 | `d3d12probe -devloop 2` 的 `wall_ms`，不开详细开关 | 没有逐次答复的关键行；第一轮查询不再有逐行写盘的约 10.8 秒 |
| 通用级建设备时的格式 50 | `K format caps: format 50: support 0x<位> (without video bits), …`；开详细开关时另有 `V pfnCheckFormatSupport: format 50 -> 0x<位>` | `RK_D3D12_LEVEL=generic` 的 `-device` 在 1005 之后查一次；支持位不是 0 |
| v10 的 2 采样原因 | `… samples 2 … v10 (Mali-G610) has no 2-sample counts …` | 每个进程只写第一次 |
| 格式支持的桩行 | `ddi stub: device core pfnCheckFormatSupport, format <号> not supported, wrote 0` | 不应出现：设备核心表的这一项由 textures 区换成实现 |
| 输出与设备为空的原因 | `invalid argument: pFormatSupport is NULL`、`answer 0` | 不应出现；出现时取日志里的格式号 |
| 拆设备 | `unreleased after teardown: allocations=…` | 五个计数都为 0 |
| `B8G8R8X8_UNORM` 作渲染目标与采样视图 | 建管线状态与绘制的日志 | 渲染目标格式是 88，管线状态建成，没有 `null attachment` 一行；读回的颜色与 `B8G8R8A8_UNORM` 相同 |
| BC1 的 alpha | 采样一张带透明块的 `BC1_UNORM` 纹理并读回 | 透明块的 alpha 读回 0，不透明块读回 1 |

## 开发板实测

| 项目 | 运行条件 | 回答 |
|---|---|---|
| 通用级建设备时查询的格式 | 两个架构，`RK_D3D12=1 RK_D3D12_LEVEL=generic d3d12probe -device` | 运行时在 1005 之后查格式 50 一次：`pfnCheckFormatSupport: format 50 -> 0x2471a` |
| 常用格式的采样档 | ARM64，`RK_D3D12=1 RK_D3D12_LEVEL=11_0 RK_D3D12_VERBOSE=1 d3d12probe -tex` 的 `tex_fmt` | 格式 28、29、87、24、26、10、2、54 各查 1、2、4、8、16 采样，八个格式的回答相同：1 采样回答 1，2 采样回答 0，4、8、16 采样回答 1。运行时只把 2、4、8、16 采样转给驱动（例如 `pfnCheckMultisampleQualityLevels: format 28 samples 2 flags 0x0 -> 0`），1 采样不转给驱动 |
| 核心级设备上的格式查询 | 两个架构，`RK_D3D12=1 d3d12probe -tex`（设 `RK_D3D12_LEVEL=core` 时） | 未运行：核心级设备上纹理各组整组跳过（`TEST tex_fmt      SKIP a1 max_fl=0x1000`），看不出运行时是否把查询转给驱动 |
| `11_0` 下 `tex_fmt` 的格式查询 | 两个架构，`RK_D3D12=1 RK_D3D12_LEVEL=11_0 d3d12probe -tex` | 设备仍是核心级建成，`tex_fmt` 通过。探针查的 42 个格式里，23 个按探针的次序各转给驱动一次，包括建设备期间没有查过的格式 26、65、67、85、86（例如 `pfnCheckFormatSupport: format 26 -> 0x2471f`）；格式 0、11 个无类型格式（1、15、19、23、27、33、39、44、53、60、70）与 7 个 BC 格式（71、74、77、80、83、96、98）不转给驱动。两个格式入口没有桩行 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-17 | 30.0.1117.130 | 通用级建设备时运行时查格式 50，回答 `0x2471a`；`11_0` 下 `-tex` 两个架构都是 `RESULT pass=20 fail=0 exit=0`，`tex_fmt` 的格式与采样档查询转给驱动，八个常用格式的采样档回答为 1 采样 1、2 采样 0、4/8/16 采样 1；核心级设备上 `tex_fmt` 整组跳过，未运行；两个格式入口没有桩行 |
| 2026-11-25 | 30.0.1125.1350 | 满足。`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0` 下 `d3d12probe -devloop 2` 两个架构 `RESULT pass=1 fail=0`；进程墙钟只记录：ARM64 2351 ms（开机后第一次）、1814 ms（再运行一次），x64 3158 ms；ARM64 另测 `-devloop 1` 1511 ms、`-devloop 8` 4262 ms、`-devloop 2 -warp` 148 ms。详细档 `pfnCheckMultisampleQualityLevels` 的 K 行 1 行，`CloseAdapter` 汇总行 41 行；`format 28 -> 0x22c7df`、`format 28 samples 4 … -> 1` 与上一次记录相同。两个架构 `-tex` 20/0、`-draw` 38/0、`-caps` 4/0、`-mem` 16/0，与 30.0.1125.1200 相同 |
