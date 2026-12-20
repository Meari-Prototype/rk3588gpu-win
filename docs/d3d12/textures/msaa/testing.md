# 多重采样资源的测试

本文件写多重采样资源的单测用例、电脑上的检查，以及开发板上要看的日志行。规则见 [design.md](design.md)，日志行的格式见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全过；`d3d12` 套件里的 `D12-TEX-TRES (rules)`、`D12-TEX-TRES (object)`、`D12-TEX-LAYT (rules)` 与 `D12-PVK-DEV` 四行 `OK` |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |
| 改动的单元 | 从构建目录的 `ninja -t commands` 取原命令，附加 `/WX`，把 `/Fo`、`/Fd` 指到临时目录后另编 | 两个架构各编一份；`d3d12_texture.c` 与四个测试单元都编，0 警告 |

- 单测直接调用两个纯函数，并用假后端与真后端表各走一遍：假后端交回固定的采样数掩码，记录格式能力的查询；真后端表在假 kmod 设备上建 4 与 8 采样图像。
- 测试文件也要过 `/WX`：测试里的指针类型与符号比较警告只在测试单元里出现，遗漏编译测试单元会遗漏这类问题。

## 单测的用例

`tests/d3d12_texture_rules_test.c` 的 `case_sample_desc` 按下面的分组核对。

| 分组 | 输入 | 核对的内容 |
|---|---|---|
| 单采样 | 掩码 0、`0x1F`；质量 0、`0xFFFFFFFE`、`0xFFFFFFFF`、1 | 前三种质量档收下且 `err` 不被改动；质量 1 拒绝并写出字段、原值、原因与 `E_INVALIDARG` |
| 采样数 × 掩码 | 0、1、2、3、4、8、16、32、33 × 掩码 `0x1F`（v12 起）、`0x1D`（v10） | `0x1F` 收 1、2、4、8、16；`0x1D` 收 1、4、8、16，2 拒绝；0、3、32、33 两种掩码都拒绝；掩码 0 时 4 拒绝 |
| 质量档 × 采样数 | 质量 0、`0xFFFFFFFE`、`0xFFFFFFFF` × 4 采样 | 三个取值都收下；质量 1 在单采样与 4 采样下都拒绝 |
| 维度 | 二维层数 6；一维 4 采样；三维 4 采样 | 数组层收下；一维与三维拒绝，原因 `a multisampled texture is 2D` |
| mip | 64×64 的 2 级与完整链（7 级）；1×1 的完整链 | 2 级与完整链拒绝；1×1 的完整链是 1 级，收下 |
| 深度格式 | `D24_UNORM_S8_UINT`、深度模板标志、4 采样、掩码 `0x1D` | 收下 |
| 采样样式 | 三个质量档 | 0 与 `0xFFFFFFFF` 归标准，`0xFFFFFFFE` 归中心 |

`tests/d3d12_layout_rules_test.c` 的 `case_alignment` 另核多重采样的对齐：4 与 8 采样按 slice 大小分 64 KiB 与 4 MiB 两档，深度格式 4 采样同颜色格式同口径。

`tests/d3d12_texture_test.c` 的 `case_dimensions` 核建立入口的接线：4 采样建成并记标准样式；2 采样在缺省掩码下拒绝并写出字段；8 采样在掩码含 8 时建成，中心样式的质量档与样式记进纹理对象；质量 1 拒绝。

`tests/d3d12_texture_panvk_cases.c` 在假 kmod 设备上建 4 采样与 8 采样各一个，核查询与建立的大小、对齐、布局类别与平面数。

`tests/d3d12_texture_test.c` 的 `case_msaa_board` 按开发板上 `tex_msaa` 的描述原样输入（开发板实测）：256×256 的 `R8G8B8A8_UNORM`、`Flags=0x11`（`RENDER_TARGET` 与 `SHADER_RESOURCE`）、质量 0，采样数 2、4、8、16，格式能力的采样数掩码 `0x1D`。

| 输入 | 核对的内容 |
|---|---|
| 4、8、16 采样 × `AlignmentRestriction` 0、65536、4194304 | 分配信息不写 `UINT64_MAX`，也不写 `querying a texture with layout mask` 的拒绝行；查两次后端：第一次是三类全允许，采样数原样交给后端，第二次是仅线性（假后端回 `E_FAIL`，跳过）；对齐 65536 时 64 KiB，其余 4 MiB；`Layout` 为 `UNDEFINED` |
| 4、8、16 采样，照分配信息的大小建提交纹理（堆 `MemoryPool=0`、`CPUPageProperty=0`） | 建成；纹理对象记下采样数；建立收到的掩码是三类全允许 |
| 4、8、16 采样，堆 `CPUPageProperty` 为 2 与 1 | `E_NOTIMPL`，不调后端，拒绝行含 `is multisampled: a CPU-mappable heap holds linear textures only`；私有内存为零值，核心层分配配平 |
| 2 采样 | 分配信息写 `UINT64_MAX` 并写出 `SampleDesc.Count=2`；建立回 `E_INVALIDARG`，不调后端 |

假后端与 PanVK 一致：仅线性掩码、采样数大于 1 的查询回 `E_FAIL`。描述的 `Flags` 取开发板原值 `0x11`（`RENDER_TARGET` 与 `SHADER_RESOURCE`）。`tests/d3d12_layout_rules_test.c` 的 `case_alloc_masks` 另核同一描述的掩码组：带 `0x11` 时是三类全允许与仅线性两个，不带标志时另有去 AFBC；`d3d12_layout_rules_cpu_visible_unsupported` 对多重采样与深度模板各回原因，对单采样颜色纹理回空。

- 输入按"单测要求"逐个给出：采样数 0、1、2、3、4、8、16、32、33，质量 0、1、`0xFFFFFFFE`、`0xFFFFFFFF`，维度取二维、一维、三维与数组层，mip 取 1、2 与完整链。
- 掩码 `0x1D` 是 v10 的回答（1、4、8、16），`0x1F` 是 v12 起的回答（另含 2）；两个取值都输入，2 采样的收与拒各核一次。
- 假后端交回的缺省采样数掩码是 1 与 4；8 采样的用例先设成 `0x1F`。期望值按规则独立写，不照被测代码的中间结果。

## 开发板上的检查

在开发板上设 `RK_D3D12=1` 与 `RK_D3D12_VERBOSE=1`，按下面的次序看驱动日志。

| 看什么 | 日志行 | 判据 |
|---|---|---|
| 4、8、16 采样的分配信息 | `pfnCheckResourceAllocationInfo: texture format 28, 256x256x1, mips 1, samples 4, Flags=0x00000011, AlignmentRestriction=<值> -> size=<大小>, alignment=<对齐>, layout=0 (2 layout mask(s) queried)`；详细开关下另有 `layout mask 0x1 (CPU-visible heap): the backend query failed (HRESULT 0x80004005), the texture cannot be placed in a CPU-visible heap; …` | 不出现 `querying a texture with layout mask 0x1 failed` |
| 4、8、16 采样纹理建成 | `pfnCreateHeapAndResource: texture <对象> created in heap <堆>: … samples 4 … alignment=65536 …`、`… samples 8 …` 与 `… samples 16 …` | `samples` 的取值与探针描述一致；对齐是 64 KiB（mip 0 不超过 4 MiB）或 4 MiB；不出现 `rounding to 64 KiB overflows` |
| 2 采样被拒 | `pfnCreateHeapAndResource: texture desc rejected: ResourceType=3, SampleDesc.Count=2 (is not in the format's sample-count mask), return 0x80070057` | v10 上不出现建成的 2 采样纹理；探针的 `tex_msaa` 按质量查询的回答判建立失败 |
| 质量档被拒 | `… SampleDesc.Quality=<原值> (is not 0, 0xffffffff (standard) or 0xfffffffe (centered)) …` | 只有传了其他质量档时才出现 |
| 格式掩码取不到 | `… SampleDesc.Count=<采样数> (cannot be checked: …) …` | 不应出现：设备核心表由 textures 区与 memory 区装齐，后端表有 `format_features` |
| 拆设备 | `unreleased after teardown: allocations=…` | 五个计数都为 0 |

- 第二组（`RK_D3D12_LEVEL=11_0`）设备建成后运行 `d3d12probe -tex`：`tex_create`、`tex_msaa` 的 4、8、16 采样按 `MULTISAMPLE_QUALITY_LEVELS` 的回答判，2 采样在回答 0 时建立应失败。
- 采样位置的数值不在 D3D12 探针里核对：位置由 PanVK 的 `standardSampleLocations` 与同一 GPU 的 D3D 用户态驱动证据推定。

## 开发板实测

开发板上 4、8 采样纹理的建立结果与拒绝行，按日志原文记入下表。

| 项目 | 运行条件 | 结果 |
|---|---|---|
| 2、4、8、16 采样的质量查询与建立（分配信息照查仅线性掩码时） | 开发板实测，`RK_D3D12_LEVEL=11_0`、`d3d12probe -tex` | 2 采样回答 0 个质量档、建立回 `0x80070057`；4、8、16 采样各回答 1 个质量档，建立回 `0x8007000e`；驱动日志 `pfnCheckResourceAllocationInfo: querying a texture with layout mask 0x1 failed: format 28 (PIPE_FORMAT_R8G8B8A8_UNORM), 256x256x1, mips 1, samples 4, HRESULT 0x80004005` |
| 4 采样纹理的建立行 | `RK_D3D12_LEVEL=11_0`、`d3d12probe -tex` | 30.0.1114.1757：建立回 `0x00000000`；`pfnCreateHeapAndResource: texture … created in heap …: type 2D, 256x256x1, mips 1, samples 4, format 28 (PIPE_FORMAT_R8G8B8A8_UNORM), layout u-interleaved, planes 1, offset=0, size=1048576, alignment=65536, Flags=0x00000011` |
| 16 采样纹理的建立行 | 同上 | 30.0.1114.1757：建立回 `0x00000000`；`… samples 16, format 28 (PIPE_FORMAT_R8G8B8A8_UNORM), layout u-interleaved, planes 1, offset=0, size=4194304, alignment=65536, Flags=0x00000011` |
| 8 采样纹理的建立行 | 同上 | 30.0.1114.1757：建立回 `0x00000000`；`… samples 8, format 28 (PIPE_FORMAT_R8G8B8A8_UNORM), layout u-interleaved, planes 1, offset=0, size=2097152, alignment=65536, Flags=0x00000011` |
| 2 采样的拒绝行 | 同上 | 30.0.1114.1757：驱动对质量查询回答 0（`pfnCheckMultisampleQualityLevels: format 28 samples 2 flags 0x0 -> 0`），运行时据此拒绝建立、探针得 `create_hr=0x80070057`，建立请求没有到驱动，驱动日志没有拒绝行 |
| 多重采样纹理的对齐 | 同上 | 30.0.1114.1757：分配信息 `pfnCheckResourceAllocationInfo: texture format 28, 256x256x1, mips 1, samples 4, Flags=0x00000011, AlignmentRestriction=4194304 -> size=4194304, alignment=4194304, layout=0 (2 layout mask(s) queried)`（8、16 采样相同）；仅线性掩码一行 `layout mask 0x1 (CPU-visible heap): the backend query failed (HRESULT 0x80004005), the texture cannot be placed in a CPU-visible heap`；建在堆里的纹理 `alignment=65536` |
