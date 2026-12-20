# 紧密放置对齐的测试

上级：[紧密放置对齐](README.md)。规则与取值见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

规则组（`src/panfrost/d3d12/tests/d3d12_resource_rules_test.c`、`d3d12_layout_rules_test.c`）只调纯函数，不建设备；对象组（`d3d12_resource_test.c`、`d3d12_texture_test.c`、`d3d12_caps_test.c`、`d3d12_texture_rules_test.c`）经填表入口装好 memory 一区，用假后端与假运行时建出设备。

| 检查 | 内容 |
|---|---|
| 是否收紧 | 带标志、不带标志、带跨适配器位、两种 64 KiB 平铺布局各判一次；跨适配器与 64 KiB 布局不收紧 |
| 缓冲的分配信息 | `Width` 1、100、256、257、4096、65536、65537 配限制 8：数据大小等于 `Width`、对齐 256，运行时合成出 256、256、256、512、4096、65536、65792；`Width` 100、5000 配限制 4096：对齐 4096，合成出 4096、8192；限制 0、3、4095、65537 回答 `UINT64_MAX` |
| 缓冲的放置量 | `Width` 1、100、256、257、65537 的分配大小是 256、256、256、512、65792，偏移对齐 256；跨适配器与不收紧的描述仍是 64 KiB |
| 放置偏移 | 64 KiB 的缓冲堆上，偏移 0、256、65280 各放一块 `Width=100` 的紧密缓冲都建成；偏移 128 拒绝并写原因；`Width=257`（占 512 字节）在偏移 65280 越过堆尾拒绝；不带标志的同宽缓冲在偏移 256 仍按 64 KiB 拒绝 |
| 接入（0111 入口） | 上面的缓冲表经 `pfnCheckResourceAllocationInfo` 的 0111 入口各查一次，取值与表相同；同一描述连查两次逐字节相同；限制 3 时回 `UINT64_MAX`，原因行写 `AlignmentRestriction=3`、`Width` 与 `Flags`，同一原因只写一次 |
| 缓冲的已建资源回答 | 放置缓冲（限制 8）的已建资源分配信息与建立时逐字节相同（对齐 256）；提交缓冲 `Width=100` 的隐含堆描述是 4096 字节，建出后已建资源回答对齐 4096、runtime SizeInBytes 4096，与建立时相同 |
| 纹理的分配信息 | 二维 64×64、`R8G8B8A8_UNORM`、不带 RT 与 DS、限制 8：对齐 4096，大小按 4096 取整；经 0111 入口查询 |
| 纹理的放置与已建资源回答 | 同一描述放在偏移 4096 上建成，`texture.allocation_alignment` 是 4096；已建资源的分配信息与建立时逐字节相同 |
| 纹理的标志位 | 0x8000 alone、与 RT 位组合、与三维表位组合都收下；0x20000 以上仍是未知位，拒绝并写整份标志值 |
| 能力 1089 | 回 `SupportTier=1`（`D3D12DDI_TIGHT_ALIGNMENT_TIER_1`），`DataSize` 少 1 字节回 `E_INVALIDARG` 且 `pData` 不被改写 |
| 不收紧时的回答 | 不带标志的描述在分配信息、放置大小与偏移上与加入紧密对齐之前逐字节相同（有起点值对照的用例） |

## 测试的真实输入

- 运行时给出的 `AlignmentRestriction`：放置缓冲取 8、提交缓冲取 4096。两个值来自规范给出的放置与提交缓冲对齐表 [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69]、[参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:71-85]；带紧密标志的资源尚未在开发板上出现，没有板上实测的取值。
- 宽度取探针 `-mem` 的紧密对齐各项所用的 1、100、256、257、65537，以及小资源纹理的 64×64。
- 开发板实测值照用：地址堆起点 `0x102000000`、分配句柄 `0x40000740`；假后端交回的图像大小 64 KiB、对齐 4096。
- 枚举按头文件的取值输入：`D3D12DDI_TIGHT_ALIGNMENT_TIER` 的两个值由能力用例覆盖；资源标志的已知位与 0x8000 的组合由纹理用例覆盖。

## 开发板上的检查

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。

开发板现装的运行时是否认得 0111 与紧密对齐尚未确认。认出特性 54 时由探针 `-mem` 的四个紧密对齐项核对。四项都先查一次特性 54：

- 运行时不认得这个特性（`CheckFeatureSupport` 失败）时，四项各打一行 `TEST <项> SKIP a<序号> reason=runtime_no_feature_54 hr=0x<返回值>`。
- 运行时认得而 `SupportTier` 为 0（运行时不会把紧密标志交给驱动）时，四项各打一行 `TEST <项> SKIP a<序号> reason=runtime_tight_alignment_tier_0 tier=0`。

两种情况都不计入 `pass` 与 `fail`，后三项也不再建资源；旧项的结果与前一包相同即可。每个适配器总有一行明细 `D12P-MEM a<序号> test=mem_tight_caps runtime_hr=0x<CheckFeatureSupport 的返回值> driver_tier=<等级，查询失败时为 none> sdk=<探针导出的 D3D12SDKVersion，没有导出时为 none>`，把运行时的返回值与驱动经运行时回答的等级分成两个字段。

上板时两种"不支持"分开判（切片 `D12-TEX-TALN:mem-tight`，不设任何环境变量）：

- `runtime_hr` 失败：运行时不认得特性 54，是缺前提，判不出驱动。整片只出一行 `SKIP`，切片判 `INVALID`；同一份输出的 `mem_tight_caps` 明细行写出 `runtime_hr` 与 `sdk`，`D12P loader` 一行写出装载的运行时。
- `runtime_hr` 成功而 `driver_tier=0`：运行时认得，驱动回答等级 0，是驱动不支持，判 `FAIL`。

特性 54 回答 1 及以上时四项按下面各条执行：

- `mem_tight_caps`：`SupportTier` 为 1 及以上通过。
- `mem_tight_info`：`Width` 1、100、256、257、65537 的紧密缓冲各查一次分配信息，每行 `D12P-MEM a<序号> test=mem_tight_info width=<宽> size=<字节> align=<对齐>`。`Alignment` 是 256，`SizeInBytes` 是 256、256、256、512、65792；同一描述再查一次，两次相同。不带标志的 `Width=100` 另有一行 `… width=100 size=65536 align=65536 tight=0`，作对照。
- `mem_tight_placed`：64 KiB 的默认堆缓冲堆上偏移 0、256、65280 各放一块 `Width=100` 的紧密缓冲。默认堆不能由 CPU 映射，三段经上传缓冲写各自的图样、用复制队列拷进放置缓冲、再拷进回读缓冲比对相同；三个 GPU 地址之差是 256 与 65024。明细行 `D12P-MEM a<序号> test=mem_tight_placed heap_size=65536 … addr0=… addr1=… addr2=… delta01=256 delta12=65024 … mismatch0=0 mismatch1=0 mismatch2=0`。
- `mem_tight_tex`：二维 64×64 `R8G8B8A8_UNORM`、单采样、一级 mip、布局 `D3D12_TEXTURE_LAYOUT_UNKNOWN` 的四份描述各查一次分配信息。布局取 `UNKNOWN`，因为规范的小资源规则只对 `UNKNOWN` 布局的纹理成立 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_resource_desc.md:173-175]。四项依次为：
  - `tight`：带紧密标志，`Alignment = 0`，对齐 4096 [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69]。
  - `tight_rt`：带紧密标志与 `ALLOW_RENDER_TARGET`，`Alignment = 0`，对齐 65536：渲染目标不适用 4 KiB 的小资源特例。
  - `plain`：不带标志，`Alignment = 0`，对齐 65536。规范规定 `Alignment` 为 0 时运行时对非多重采样纹理取 64 KiB [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_resource_desc.md:172]。
  - `small`：不带标志，应用显式填 `Alignment = 4096`（`D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT`），对齐 4096：`UNKNOWN` 布局、非多重采样、不带渲染目标与深度模板的小纹理可以按 4 KiB 放置 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_resource_desc.md:172-178]。这一项是 `tight` 的对照：紧密规范的 HLK 要求带紧密标志时的对齐不比不带标志时差，比较对象含小资源特例 [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:220]。

  每项一行 `D12P-MEM a<序号> test=mem_tight_tex item=<tight|tight_rt|plain|small> w=64 h=64 fmt=R8G8B8A8_UNORM size=<字节> align=<对齐>`。每项除对齐外另判 `size` 不是 `18446744073709551615`（`UINT64_MAX`，查询失败）。不通过时原因写首个不符的一项：`item=<名> size=<值> align=<值> want align=<期望>`。
- 驱动详细日志：建成行的 `tight=1`，分配信息的答复行 `ResourceDataAlignment` 是 256 或 4096；1064 与 1065 号事件的页错误、超时复位为 0。

整组离屏运行，只建堆与放置缓冲、上传、拷贝与读回，不开窗口。指定另一份运行时核对时用 `-mem -agility <目录> -agilityver <n>`（两个选项见[探针：图形](../../testing/probe-graphics/README.md)的选项说明）：四项的期望与上面相同，`agility` 一行的三个 `hr` 都是 `0x00000000` 表示指定目录里的运行时装上了。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-27 | 未生成驱动包（电脑上的单测） | `d3d12_resource_test`、`d3d12_texture_test`、`d3d12_caps_test`、`d3d12_texture_rules_test`、`d3d12_heap_test`：全部 `PASS (0 checks failed)` |
| 2026-11-27 | 未生成驱动包（电脑上的探针） | `-mem -warp`：系统运行时是 `D3D12Core.dll` 10.0.26100.9818，特性 54 查询成功、`tier=0`（WARP 不支持紧密对齐），`agility` 一项未给：四个紧密对齐项各 `SKIP reason=runtime_tight_alignment_tier_0 tier=0`；其余八项 `PASS`；末行 `RESULT pass=8 fail=0 exit=0` |
| 2026-11-29 | 未生成驱动包（电脑上的探针） | `-mem -warp`（`mem_tight_tex` 四项、布局 `UNKNOWN`、另判查询失败）：四个紧密对齐项各 `SKIP reason=runtime_tight_alignment_tier_0 tier=0`；末行 `RESULT pass=15 fail=0 exit=0` |
| 2026-11-29 | 未生成驱动包（电脑上的 WARP 对照） | 临时程序在 WARP 设备上按 `plain`、`small`、`tight_rt` 三份描述各调一次 `GetResourceAllocationInfo`（`tight_rt` 的紧密标志在 `tier=0` 时不交给 WARP，只作参考）：`plain`：`size=65536 align=65536`；`small`：`size=16384 align=4096`；`tight_rt`：`size=65536 align=65536` |
| 2026-12-06 | 未生成驱动包（电脑上的探针） | `-mem -warp`（明细行两个字段）：`D12P-MEM a1 test=mem_tight_caps runtime_hr=0x00000000 driver_tier=0 sdk=none`；四个紧密对齐项各 `SKIP reason=runtime_tight_alignment_tier_0 tier=0`；末行 `RESULT pass=15 fail=0 exit=0 skip=4` |
| — | — | 开发板上的四项探针与详细日志：未上板 |
