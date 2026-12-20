# 可转换格式列表的测试

上级：[可转换格式列表](README.md)。规则与取值见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测 | 内容 |
|---|---|
| `D12-TEX-LAYT (rules)`（`d3d12_layout_rules_test.c`） | 表的核对逐项：族外格式收下；元素字节不同、非压缩资源带压缩格式、平面格式、表外的取值各拒绝一次并写出下标与原因；无类型格式收下但不加 `MUTABLE_FORMAT`；`R32_FLOAT` 转 `R32_UINT` 收下；`BC1_UNORM` 转 `R32G32_UINT` 带 `BLOCK_TEXEL_VIEW_COMPATIBLE`、转 `R32_UINT` 拒绝、转 `BC4_UNORM` 收下、转 `BC2_UNORM` 拒绝；`BC7_UNORM` 转 `R32G32B32A32_UINT` 收下；`R8G8B8A8_UNORM_SRGB` 带 UAV 转 `R8G8B8A8_UNORM` 收下并带 `EXTENDED_USAGE`、不带表时不带这一位；资源格式与表的用途并集不足（带 `DEPTH_STENCIL` 的颜色格式）拒绝；缓冲的表只收 `UNKNOWN`；表非空而指针为空拒绝。可转换格式表的用途位并集、拒绝对象与原因串逐字核对 |
| `D12-MEM-BUF`（`d3d12_resource_rules_test.c`） | 缓冲描述的可转换格式表：`{UNKNOWN}` 与两项都是 `UNKNOWN` 收下；指针为空、`R32_UINT`、`UNKNOWN` 后跟 `R32_UINT` 各拒绝一次，字段名带下标 |
| `D12-TEX-TRES (object)`（`d3d12_texture_test.c`） | 建立入口遇到不合格的表回 `E_INVALIDARG`、一个后端调用也没有、资源私有内存保持零值；分配信息入口写 `UINT64_MAX`、原因行带下标、不做后端查询 |
| `D12-TEX-TVIEW (rules)`（`d3d12_texture_view_rules_test.c`） | `BC1_UNORM` 256×256、9 级 mip、表 `{R32G32_UINT}`：SRV `R32G32_UINT` 一级一层收下；`MipLevels=2` 拒绝，原因串是 `a view of a compressed resource with an uncompressed format must have one mip level and one array slice`；`MostDetailedMip=3, MipLevels=1` 收下；4 层数组的 `ArraySize=2` 拒绝、1 收下；视图格式是资源格式本身（压缩）时多级多层收下 |
| `D12-LOAD-CAPS`（`d3d12_caps_test.c`） | 0090 缺省回答真、设置函数置假时回答假、大小不符拒绝（`E_INVALIDARG` 且不写 `pData`）；1079 与 1091 随 1077 的取值回答 |

## 测试的真实输入

- 探针 `-ebar` 在开发板上经 `CreateCommittedResource3` 交来的形状是 `NumCastableFormats=0` 与空指针（[增强屏障](../../cmd-12x/enhanced-barriers/testing.md)）：单测按这一形状核对，两个入口都收下，建图像参数与不带表的资源相同。
- 表的取值按 SDK 头文件的格式枚举输入：`R32_UINT`、`R16_UINT`、`R16G16_UINT`、`R8G8B8A8_UNORM`、`R8G8B8A8_UNORM_SRGB`、`R8G8B8A8_TYPELESS`、`BC1_UNORM`、`BC2_UNORM`、`BC4_UNORM`、`BC7_UNORM`、`R32G32_UINT`、`R32G32B32A32_UINT`、`NV12`、`UNKNOWN`，以及格式表之外的取值 192。
- 缓冲的表按头文件的 `DXGI_FORMAT_UNKNOWN` 与一个非零取值各输入一遍；`NumCastableFormats` 取 0、1、2。
- 视图用例取 9 级 mip 与 4 层：`MipLevels` 取 1、2，`MostDetailedMip` 取 0、3，`ArraySize` 取 1、2。

## 开发板上的检查

全部离屏，没有可见画面。四项由探针 `-tex` 执行，输出行的格式见[探针：图形](../../testing/probe-graphics/README.md)的"`-tex` 的步骤"：

1. `tex_cast_caps` 写一行 `D12P-TEX a<序号> test=tex_cast_caps opt12_hr=… relaxed=… opt3_hr=… fully_typed=…`：`relaxed` 为 1 时通过，同时记录运行时转出的 `CastingFullyTypedFormatSupported`。
2. `tex_cast_rtv` 对三张表各按表内格式清除并读回，共 7 行 `… list=<r32|uint|both> view=<格式> bytes=<4 字节> bad=<像素数>`。`bytes` 是 `40 33 22 11`、`01 02 03 04` 与 `ff 40 bf 00`（资源格式的那一次），`bad` 都为 0。`R32_UINT` 的清除值取 0x11223340 而非 0x11223344：`ClearRenderTargetView` 的颜色按浮点数值换算到整数格式，0x11223344 不能由单精度浮点精确表示（同[探针：图形](../../testing/probe-graphics/README.md)的说明）。驱动日志的建成行 `layout` 与[布局](../layouts/design.md)的"布局类别"相同：`list=uint` 与 `list=both` 的资源格式与 UINT 视图是同一个 AFBC 压缩模式，可以仍是 AFBC；`list=r32` 的 `R32_UINT` 没有压缩模式，不是 AFBC。
3. `tex_cast_bad`（`R8G8B8A8_UNORM` 带表 `{R16_UINT}`）的 `hr` 为 `0x80070057`。同时看驱动详细日志里有没有 `pCastableFormats[0]` 的拒绝行：有拒绝行说明运行时不核单元大小、由驱动拒绝；没有拒绝行而结果仍是 `0x80070057` 说明运行时先拒绝。两种情况的结论写入本文档的验证记录。
4. `tex_cast_bc` 建成 `BC1_UNORM` 资源与 `R32G32_UINT` 的 SRV，`GetDeviceRemovedReason` 为 `S_OK`。

运行时不报告 `RelaxedFormatCastingSupported` 时，后三项各写一行 `TEST <测试名> SKIP a<序号> reason=relaxed_casting_0`，不计入 `pass` 与 `fail`；能力查询失败时写 `reason=options12_hr=0x…`。

## 验证记录

开发板上的记录记入下表。

| 日期 | 驱动包 | 项目 | 结论 |
|---|---|---|---|
| 2026-11-27 | 未生成驱动包（电脑上的探针） | `-tex -warp`：系统运行时是 `D3D12Core.dll` 10.0.26100.9818，`relaxed=1`、`fully_typed=1` | `tex_cast_caps`、`tex_cast_rtv`、`tex_cast_bad`、`tex_cast_bc` 都 `PASS`；`tex_cast_rtv` 的 7 个清除行 `bad=0`；末行 `RESULT pass=14 fail=0 exit=0` |
