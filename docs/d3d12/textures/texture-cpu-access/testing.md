# CPU 访问纹理的测试

上级：[CPU 访问纹理](README.md)。规则与取值见 [design.md](design.md)，接口见 [reference.md](reference.md)，运行时的规则见 [platform.md](platform.md)。

## 电脑上的检查

三组用例都在 `meson test` 的 `d3d12` 套件里：

- 规则组（`D12-TEX-LAYT (rules)`，`src/panfrost/d3d12/tests/d3d12_layout_rules_test.c`）只调 `d3d12_layout_rules.h` 的纯函数，不建设备。
- 对象组（`D12-TEX-TRES (object)`，`src/panfrost/d3d12/tests/d3d12_texture_test.c`）经填表入口装好 memory 一区，用假后端与假运行时的核心层分配回调建设备，经 `pfnCreateHeapAndResource` 与 `pfnCheckResourceAllocationInfo` 调用。
- 能力组（`D12-LOAD-CAPS`，`src/panfrost/d3d12/tests/d3d12_caps_test.c`）直接调 `d3d12_caps_get`。

| 检查 | 内容 |
|---|---|
| 布局类别掩码 | 两种可映射堆属性（`WRITE_BACK`、`WRITE_COMBINE`）与行主序描述都只回线性；提交与放置一样 |
| 行距与片距的边界 | 64×32 的 `R8G8B8A8_UNORM`：行距取 0、252（小于最小值 256）、288（不是 64 的倍数）、320（收下）；片距取 4096、8000（小于最小值 8192）、8193（不是 64 的倍数）、8256（收下）；BC1 的最小行距 128 与 64 |
| 形状与标志 | 一维、三维、`MipLevels` 2 与 0（完整链 7 级）、`DepthOrArraySize` 6、4 采样、带 DS 标志、`Format` 为 `DXGI_FORMAT_UNKNOWN` 各拒绝一次；`Layout` 为 `UNDEFINED` 而指针非空时拒绝；指针为空时三维、4 级 mip 的描述也收下 |
| DS 与多重采样描述的掩码组 | 不先验排除：带 DS 标志的纹理回两个掩码（三类全允许、仅线性），不带时回三个；多重采样带 `0x11` 时两个、不带标志时三个，都含仅线性 |
| CPU 可见堆上的建立 | `WRITE_BACK` 与 `WRITE_COMBINE` 的提交纹理建出，查询与建立收到的掩码是仅线性，对象记线性，建成行写 `layout linear` |
| CPU 可见堆上的深度模板与多重采样 | `D24_UNORM_S8_UINT` 在 `WRITE_BACK` 堆上回 `E_NOTIMPL`，不调后端，原因行写出 `Flags`、`CPUPageProperty` 与 D3D12 的规则（运行时不在这类堆上建深度模板纹理）；4、8、16 采样的渲染目标在两种可映射堆上同样回 `E_NOTIMPL`（[多重采样的测试](../msaa/testing.md)）；提交路径的堆按相反次序拆掉，资源私有内存为零值 |
| 行主序描述的建立 | 64×32、行距 256、片距 8192：建图像后另调一次子资源入口（平面 0、mip 0、层 0），对象记线性、描述里不留 `pRowMajorLayout` 指针；行距 128 的描述不调后端就拒绝；行距 512、片距 16384 的描述建出图像后核对不符，拆掉图像并回 `E_NOTIMPL` |
| DS 描述的分配信息 | `D24_UNORM_S8_UINT` 带 DS 标志的分配信息查两次后端（三类全允许、仅线性），大小与对齐取 64 KiB 档，布局写 `UNDEFINED`（假后端对仅线性的查询也返回成功，建立入口仍在 CPU 可见堆上拒绝深度模板纹理） |
| 分配信息的布局 | 描述版：仅线性查询成功的颜色纹理写 `ROW_MAJOR`，二维单子资源、完整 mip 链、4 层数组与 32×32×32 三维都一样；仅线性查询失败、多重采样与深度模板写 `UNDEFINED`。已建资源版：默认堆上 AFBC 的纹理写 `UNDEFINED`；`WRITE_BACK` 堆上线性的 256×256 单子资源纹理与 2 级 mip 的线性纹理都写 `ROW_MAJOR` |
| 运行时填回的 `ROW_MAJOR` | 开发板实测的描述（64×64 与 256×256 的 `R8G8B8A8_UNORM`、`Flags=0x10` 与 `0x11`，`Layout=ROW_MAJOR`、不带布局表）：提交纹理三类全允许，放置且不带 RT、DS 的纹理去掉 AFBC，CPU 可见堆仅线性；同一描述带 `pRowMajorLayout` 时三种放置都只允许线性。布局枚举的"未定"取值（`UNDEFINED`、`64KB_TILE_UNDEFINED_SWIZZLE`、`DEVICE_DEPENDENT_SWIZZLE_0`）各输入一遍。对象组：同一描述在默认堆上建成 AFBC，计划的查询是三类全允许，建立入口不再取仅线性掩码（后端给的修饰符可共享时按计划记下的修饰符走显式修饰符路线，不可共享时按普通掩码建）；一维的同一 `Layout=1` 描述走重建类别，建立掩码是三类全允许，布局选择行写出 `Layout=1`、空布局表、掩码 `0x7` 与原因；单采样渲染目标（`Flags=0x11`，放在 RT、DS 纹理的堆上）同法：计划三类全允许、建成 AFBC；已建资源的 `Layout` 是 `UNDEFINED` |
| 多子资源纹理的读写 | `case_cpu_shapes`：探针 `tex_cpu_shapes` 的四种形状（二维 64×64 3 级 mip、二维 64×64 2 层、三维 32×32×8、一维 256，`R8G8B8A8_UNORM`、`Flags=0x10`）放在开发板 `tex_cpu` 的两种堆上（`MemoryPool=0`、`Flags=0x2e`，`CPUPageProperty` 为 2 与 1）；后端按 PanVK 线性图像的排法交回各子资源（行距按 64 字节取整、各级 mip 依次排列、层距是全部 mip 的总字节）。描述版与已建资源版的 `Layout` 都是 `ROW_MAJOR`、交错转换为 0；每个子资源的偏移、行距、片距与后端相同，交错前偏移为 0，偏移加大小不超过资源；照运行时的换算（映射指针 + 偏移 + 片 × 片距 + 行 × 行距 + 列）把全部子资源写完再逐个读回，逐字节一致；末个子资源的 `CPU view` 行写出 `Subresource=<下标> (plane=0, mip=<级>, layer=<层>)`、子资源偏移、行距与片距 |
| 开发板 `tex_cpu` 的描述 | `case_cpu_board`：后端按开发板上 PanVK 的回答交回三类全允许 327680（AFBC）、去 AFBC 与仅线性 262144，线性子资源偏移 0、行距 1024、片距 262144。分配信息 327680、64 KiB、`ROW_MAJOR`；`WRITE_BACK` 与 `WRITE_COMBINE` 两种堆（`MemoryPool=0`、`ByteSize=327680`、`Flags=0x2e`）上放置成线性、262144 字节；已建资源的 `Layout` 是 `ROW_MAJOR`，与查询相同；子资源信息偏移 0、行距 1024、片距 262144，三个交错前偏移为 0；映射堆后按偏移与行距写入探针的图样、按同一套参数读回，逐字节一致 |
| 诊断行 | 详细开关（`RK_D3D12_VERBOSE=1`）打开时，`pfnCheckSubresourceInfo` 另写 `CPU view` 一行：`Subresource=0 (plane=0, mip=0, layer=0)`、`+ texture offset 0 + subresource offset 0`、`row stride 1024, depth stride 262144, 262144 bytes scanned, 261120 nonzero`、第 0、1、255 行开头 8 字节都是 `00 01 02 03 04 05 06 07` |
| 能力 1000 | 12 字节的版本全为 0（没有行主序字段）；16 字节的版本同样全为 0（行主序为假），作为第一次查询时关键行的摘要是 `row_major=FALSE`；8 字节回 `E_INVALIDARG` |
| 能力 1060 | 20 字节的结构形式（开发板实测的查询大小）与 1000 的 `_0001` 版同一回答：全为 0，行主序与 `IndexableSwizzlePatterns` 为假，摘要是 `row_major=FALSE`；18 个交错图案的数组形式全为 0；24 字节回 `E_INVALIDARG` |
| 能力 1003 | 20 字节的两组 `SubCaps` 都是 `16/64/64/64`、`Flags=NONE`；`pInfo` 为空、布局不是行主序、功能单元为 3 时回答不变，另写一行取值；24 字节回 `E_INVALIDARG` |

## 测试的真实输入

开发板 `tex_cpu` 的描述与两种堆按原样输入（见上表，开发板实测）；多子资源形状另取开发板 `tex_create` 实收的描述（`format 28`、`Flags=0x10`：256×256 9 级 mip、256×256×4、32×32×32、256×1）。1000 没有实收参数；1060 在 11_0 等级建设备时被查询一次，`DataSize=20`；1003 只有建设备时的一次查询。其余用例按头文件与规则边界输入：

- 可映射堆的两种 `CPUPageProperty`（`WRITE_COMBINE`、`WRITE_BACK`）各一遍；不可映射的堆取 `NOT_AVAILABLE`。
- 行距与片距取 0、最小值、最小值减 4、最小值加 32、大于最小值且对齐、不对齐；尺寸取 64×32 与 BC1 的 64×32。
- 描述字段取一维、二维、三维；`MipLevels` 取 0、1、2；`DepthOrArraySize` 取 1、6；采样数取 1、4；`Flags` 取 0 与 DS；`Layout` 取 `UNDEFINED` 与 `ROW_MAJOR`。
- 1000、1060、1003 的 `DataSize` 取头文件里每一版的大小与一个表外值。
- 开发板实测值与推定值照用：1003 的 `DataSize=20` 为开发板实测，`pInfo` 的 {`D3D12DDI_TL_ROW_MAJOR`, 0} 按日志里没有非法取值行推定 [推断]；1006 的 `DataSize=124`；地址堆起点 `0x102000000`、分配句柄 `0x40000740`。

## 开发板上的检查

在开发板上按本模块的判据核对，探针离屏运行：

- 1003 的回答：默认等级下建设备时驱动日志里出现 `Type=1003 DataSize=20 answer=MaxElementSize=16 BaseOffsetAlignment=64 PitchAlignment=64 DepthPitchAlignment=64 flags=0`，`pInfo` 的取值为按日志里没有非法取值行推定的 {1, 0} [推断]；设备建成后不再变。
- 1000 与 1060：核心级与通用级建设备时没有被查询。`RK_D3D12_LEVEL=11_0` 建设备时运行时以 20 字节查 1060：日志里的摘要应是 `row_major=FALSE`，`D3D12CreateDevice` 不再因这一项回 `0x887a0020`。摘要是 `row_major=TRUE` 的驱动在这一步无法创建设备（开发板实测，原因见 [design.md](design.md) 的"设备能力的 1000、1003 与 1060"）。1000 被查询到时，16 字节的摘要同样是 `row_major=FALSE`，12 字节的第一版带"没有行主序字段"的字样。
- `tex_cpu`：UMA 设备上建 256×256 的二维纹理，`WriteToSubresource` 写递增图样、`ReadFromSubresource` 读回逐字节一致，两种页属性都是 `mismatch=0`。分配信息的详细行是 `pfnCheckResourceAllocationInfo: texture format 28, 256x256x1, mips 1, samples 1, Flags=0x00000010, AlignmentRestriction=65536 -> size=327680, alignment=65536, layout=1 (3 layout mask(s) queried)`（`layout=1` 即 `ROW_MAJOR`）。
- `tex_cpu_shapes`：同一种 UMA 设备与两种堆上建四种形状（二维 64×64 3 级 mip、二维 64×64 2 层、三维 32×32×8、一维 256），逐子资源写入再读回，两种页属性、四种形状共 8 行都是 `heap_hr`、`create_hr`、`write_hr`、`read_hr` 为 0，`mismatch` 为 `[0,0,0]`、`[0,0]`、`[0]`、`[0]`。分配信息的详细行都是 `layout=1`（例如 `texture format 28, 64x64x1, mips 3, … layout=1`），已建资源的详细行都是 `Layout=1`。每次读写之后的 `CPU view` 行写出这个子资源的 `(plane=0, mip=<级>, layer=<层>)`、子资源偏移、行距与片距；读回前那一行的三行开头 8 字节应是探针的图样 `(列 + 行 × 3 + 片 × 29 + 子资源号 × 91) & 0xff`（例如子资源 0 的第 0 行是 `[00 01 02 03 04 05 06 07]`、第 1 行是 `[03 04 05 06 07 08 09 0a]`）。某个子资源的 `mismatch` 不为 0 时，按开发板原文记入验证记录并提交问题，附上该子资源的两行 `CPU view` 与分配信息行。
- `tex_cpu` 的诊断行（详细开关打开时）：`pfnMapHeap: heap <堆> hAllocation=<句柄> -> CPU pointer <指针> (map count 1), size=327680, CPUPageProperty=<2 或 1>`；每次 `pfnCheckSubresourceInfo` 之后一行 `pfnCheckSubresourceInfo: CPU view of texture <对象> Subresource=0 (plane=0, mip=0, layer=0): heap CPU pointer <指针> + texture offset 0 + subresource offset 0 = <地址>, row stride 1024, depth stride 262144, 262144 bytes scanned, <n> nonzero; row 0: [..], row 1: [..], row 255: [..]`。读法：
  - 一遍里第一行在写入之前，看到的是旧内容（新堆是全 0，`0 nonzero`）。
  - 第二行在读回之前，看到的是运行时刚写进去的内容。写入落在驱动交代的地址上时是 `261120 nonzero`，三行都是 `[00 01 02 03 04 05 06 07]`。
  - 第二行仍是 `0 nonzero` 或三行不是这个图样：运行时没有按"映射指针 + 偏移 + 行距"写入，按开发板原文记入验证记录并提交问题，附上这两行与 `tex_cpu` 的 `mismatch`。
  - 第二行是这个图样而 `mismatch` 不为 0：写入正确、读回的换算不同，同样按原文记入验证记录并提交问题。
- 详细日志：CPU 可见堆上的纹理建成行的布局类别是 `linear`；行主序描述建出后不再出现"cannot be produced"的行；CPU 可见堆上的深度模板与多重采样纹理按 `E_NOTIMPL` 拒绝并写出原因。
- 默认堆纹理的布局（切片 `D12-TEX-TCPU:default-heap-layout`，判据文件 `board-checks.psd1`）：`d3d12probe -tex` 在每个探针架构上运行，`TEST tex_create`、`TEST tex_cpu` 与 `TEST tex_cpu_shapes` 都是 PASS。用户态日志有两行读数：布局选择行 `descriptor Layout=1 … layout mask 0x7: the descriptor is row-major without pRowMajorLayout …`（运行时填回的值不当作应用显式要的行主序；一维与三维的这类提交纹理按普通描述的三类全允许掩码建，二维的按共享计划记下的修饰符经显式修饰符路线建），建成行里 256×256 的单采样颜色纹理是 `layout afbc` 或 `layout u-interleaved`。（[design.md](design.md) 的"分配信息的布局"）。同一切片还有三条判定，与判据文件的判据逐条对应：
  - 探针的末行是 `RESULT pass=<N> fail=0 exit=0`：`fail` 为 0、`exit` 为 0、`pass` 不少于 1，每个探针架构各一行。
  - 用户态日志里没有 `querying a texture with layout mask 0x7 failed: format 28 … 256x256x1, mips 1, samples 1` 这类行：默认堆上那张 256×256 的单采样颜色纹理查三类全允许的掩码成功。不判 `texture desc rejected`：探针故意建 2、16 采样的纹理与三个 `judged=0` 的大纹理，驱动会为此写这一行，健康的构建也会命中（[design.md](design.md) 的"分配信息的布局"）。
  - 这次运行期间的内核日志没有 E 级行，也没有页错误与超时恢复事件。
  - 判读：只有 x86 的 `TEST tex_minlod` 失败、四个视图读回 `0x00000000`，而 x86 的用户态日志有 `d3d12_root_apply_compute: … table handle 0x0 heap … gpu start 0x0 descriptors 12, offset written as 0` 时，不是纹理布局或 CPU 写入的问题：两种架构的建成行、子资源偏移与行距相同，是 32 位构建里描述符堆交出的 GPU 起点被截掉了序号，四轮的表偏移都写成 0。原因与回归单测见[描述符堆的测试](../../binding/descriptor-heaps/testing.md)的"x86 进程里的 GPU 起点"。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-TEX-TCPU:default-heap-layout`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

- `源码` 行取本目录 [README.md](README.md) 的"代码位置"表里属于本模块的四个文件。`d3d12_caps.c` 与 `tests/d3d12_caps_test.c` 归[能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`），不写进这一行。
- `d3d12_texture.c`、`tests/d3d12_texture_test.c` 与 `d3d12_layout_rules.h`、`tests/d3d12_layout_rules_test.c` 也列在[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）与[纹理布局](../layouts/README.md)（`D12-TEX-LAYT`）的代码位置表里：CPU 读写的拒绝、分配信息的布局回答与行主序的行距片距就在这些文件里，它们改动时本模块的读数按变旧处理，重测一遍。
- `L2` 一项运行 `d3d12-tex` 套件，本模块的用例落在 `D12-TEX-LAYT (rules)` 与 `D12-TEX-TRES (object)` 两项里；`D12-LOAD-CAPS` 的能力用例不在这里运行。
- 切片只有 `default-heap-layout`，判定写在上文"开发板上的检查"的"默认堆纹理的布局"一条与判据文件的同一切片里。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_layout_rules.h`、`mesa:src/panfrost/d3d12/d3d12_texture.c`、`mesa:src/panfrost/d3d12/tests/d3d12_layout_rules_test.c`、`mesa:src/panfrost/d3d12/tests/d3d12_texture_test.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-tex` | `^meson test 退出码 0` |
| `default-heap-layout` | 切片 | `D12-TEX-TCPU:default-heap-layout` | — |
