# 纹理布局的测试

上级：[纹理布局](README.md)。规则与取值见 [design.md](design.md)，接口见 [reference.md](reference.md)。

## 电脑上的检查

三组用例都在 `meson test` 的 `d3d12` 套件里：

- 纯函数组（`D12-TEX-LAYT (rules)`，`src/panfrost/d3d12/tests/d3d12_layout_rules_test.c`）只 include 本模块的头，不建设备、不建纹理。
- 对象组（`D12-TEX-TRES (object)`，`src/panfrost/d3d12/tests/d3d12_texture_test.c`）经填表入口装好 memory 一区，用假后端与假运行时的核心层分配回调建出设备，用本模块的函数回答分配信息与子资源下标。
- PanVK 组（`D12-PVK-DEV`，`src/panfrost/d3d12/tests/d3d12_texture_panvk_cases.c`）在假 kmod 设备的内部逻辑设备上经真后端表查询与建图像，再按同一描述取分配信息。

| 检查 | 内容 |
|---|---|
| 用途位与建立标志位 | 各维度与标志组合的用途位；无类型格式的 `MUTABLE_FORMAT` 与视图格式表（族内每个有类型颜色成员都在其中，两个深度模板族与带 DS 标志时取族表）；已定型 `R8G8B8A8_UNORM` 的转换表一行 `{UINT, SINT, _SRGB}`、不含 `SNORM`；描述给的可转换格式表（含族外格式，无类型资源带表时同样按表）；`R32G32B32A32_FLOAT` 不带 `MUTABLE_FORMAT`；六个 32 位无类型资源带 UAV 时收 R32 三种格式；`BC1_UNORM` 转 `R32G32_UINT` 带 `BLOCK_TEXEL_VIEW_COMPATIBLE`、转 `_SRGB` 不带；12 项可转换格式照传不截断；立方兼容的边界（层数 5 不加，6、7、12、2046、2048 都加，宽高相等、单采样）；三维带 RT 或 UAV 的 2D 数组兼容 |
| 布局类别掩码 | 提交、放置、CPU 可见堆与应用显式要的行主序描述（带布局表）的组合；不带 RT、DS 的放置纹理去掉 AFBC；带 RT、DS 的放置纹理三类全允许；多重采样（2、4、8、16 采样，`Flags` 取 0x11 与 0）与深度模板照列仅线性掩码（不先验排除），`d3d12_layout_rules_cpu_visible_unsupported` 对两者各回原因 |
| 运行时填回的 `ROW_MAJOR` | 开发板实测的描述（64×64 与 256×256、`Flags=0x10` 与 `0x11`，`Layout=ROW_MAJOR`、不带布局表）：提交纹理回答三类全允许、放置且不带 RT、DS 回答去 AFBC、CPU 可见堆仅线性；带布局表的同一描述三种放置都只允许线性。布局枚举的"未定"取值（`UNDEFINED`、`64KB_TILE_UNDEFINED_SWIZZLE`、`DEVICE_DEPENDENT_SWIZZLE_0`）各输入一遍 |
| 对齐的五档 | `AlignmentRestriction` 0、1、4096、65536、4194304 与 mip 0 门槛两侧（64 KiB、4 MiB）；多重采样与非多重采样两分支 |
| 分配信息合成 | 大小按对齐向上取整；附加数据的两个大小与两组交错转换是 0，两个附加数据对齐是 1；布局按 `d3d12_layout_rules_alloc_layout(desc, cpu_linear_ok)`：单采样颜色纹理在仅线性查询成功时写 `ROW_MAJOR`、失败时写 `UNDEFINED`，形状取开发板 `tex_cpu` 的二维单子资源（`Flags=0x10`）、渲染目标、1×1 的完整链、开发板 `tex_create` 实收的 9 级 mip、4 层数组、32×32×32 三维、256 一维与探针 `tex_cpu_shapes` 的四种形状；4 采样（`0x11`）与深度模板写 `UNDEFINED`；行主序描述总写 `ROW_MAJOR`；对齐取 4 KiB、64 KiB、4 MiB 三档时，运行时照回答合成出的大小都等于 `ResourceDataSize`、对齐等于 `ResourceDataAlignment`，两个附加数据对齐改成 0 时合成出 `UINT64_MAX` |
| 子资源下标 | 下标 0、末个、每个 mip 与层；平面 1 是模板平面；三维的层数为 1；分解与合成往返 |
| 分配信息的查询 | 256×256 的二维颜色纹理查三次（掩码全允许、去 AFBC、仅线性），取最大者，`Layout` 是 `ROW_MAJOR`；小资源在 4096 档落到 4 KiB；4 采样渲染目标查两次（三类全允许、仅线性，后者失败跳过），在 65536 档落到 64 KiB、其余 4 MiB，`Layout` 是 `UNDEFINED`；深度模板查两次，`Layout` 是 `UNDEFINED`；只对仅线性回 `E_FAIL` 的后端下，单采样颜色纹理不写 `UINT64_MAX`、`Layout` 是 `UNDEFINED`、详细行写 `the backend query failed (HRESULT 0x80004005), the texture cannot be placed in a CPU-visible heap`，失败时输出里留的四倍大小不计入，行主序描述写 `UINT64_MAX`；仅线性掩码交回 4 MiB 对齐与四倍大小时按对齐不满足跳过，大小仍是其余掩码的 64 KiB，详细行写 `the image alignment=4194304 is larger than the placement alignment=65536`、不写 HRESULT；完整链、4 层数组与三维的 `Layout` 是 `UNDEFINED`；行主序描述只查一次 |
| 开发板描述的查询与放置 | `tex_msaa` 与 `tex_cpu` 的描述原样输入，用例与判据见 [多重采样的测试](../msaa/testing.md) 与 [CPU 访问纹理的测试](../texture-cpu-access/testing.md) |
| 分配信息无法给出 | 描述不合格、后端缺席、查询失败、交回的量不可用（布局 0）、对齐大于放置规则、取整后超过 32 位大小字段：写 `UINT64_MAX` 与原因行；两个附加数据对齐仍是 1，运行时合成出的大小也是 `UINT64_MAX` |
| 已建资源的分配信息 | 后端交回 70000 字节（不是对齐的倍数）时，建立后的分配大小是 131072；分配信息不小于后端交回的大小，对齐与建立时一致；默认堆上的 AFBC 纹理写 `UNDEFINED`（不按描述里运行时填回的 `ROW_MAJOR` 回答，也不等于描述版查询的回答），CPU 可见堆上的线性纹理写 `ROW_MAJOR` |
| 真后端表的对照 | 经真的后端表查询与建 256×256 的图像，分配信息的大小不小于查询交回的大小，对齐与建立时用的一致 |

## 测试的真实输入

开发板上 `tex_msaa` 与 `tex_cpu` 的描述按原样输入（见上表）。其余分配信息的用例按头文件的枚举边界输入：`AlignmentRestriction` 0、1、4096、65536、4194304；描述的类型取二维与三维，采样数取 1 与 4，布局取 `UNDEFINED`、`ROW_MAJOR`。子资源的用例取 4 级 mip × 3 层（12 个子资源，下标 0、11、12）与带模板深度格式的模板平面（下标 2）。已有的开发板实测值照用：地址堆起点 `0x102000000`、分配句柄 `0x40000740`。

## 开发板上的检查

等设备在某一等级建成、`d3d12probe -tex` 能运行时，在开发板上按本模块的判据核对：`tex_alloc` 打印的分配信息（大小与对齐）与驱动详细日志里 `pfnCheckResourceAllocationInfo` 的答案行相符；建成行的布局类别、大小与对齐与探针打印的分配信息相符。本模块自己没有开发板上运行的用例。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行。

- `源码` 行取本目录 [README.md](README.md) 的"代码位置"表里的三个文件。本模块是 header-only 的纯函数，代码只有 `d3d12_layout_rules.h`；两个单测文件在别的模块的代码位置表里也列出（`tests/d3d12_texture_test.c` 主要是[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）的对象组，本模块的分配信息用例也在其中），它们改动时本模块的读数按变旧处理。
- `L2` 一项运行 `d3d12-tex` 套件，本模块的用例落在 `D12-TEX-LAYT (rules)` 与 `D12-TEX-TRES (object)` 两项里。本模块没有开发板上运行的用例：布局类别与分配信息的读数由 `D12-TEX-TCPU` 的切片与 `D12-TEX-TRES` 的切片间接核对。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_layout_rules.h`、`mesa:src/panfrost/d3d12/tests/d3d12_layout_rules_test.c`、`mesa:src/panfrost/d3d12/tests/d3d12_texture_test.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-tex` | `^meson test 退出码 0（` |
