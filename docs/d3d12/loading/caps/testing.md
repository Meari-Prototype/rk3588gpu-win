# 能力回答的测试

本文件写能力回答在电脑上的单测、开发板上要看的日志行与验证记录。分派规则与回答表见 [design.md](design.md)，日志行的格式见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-LOAD-CAPS` 一行 `OK` |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |

单测直接调用 `d3d12_caps_get`，不建适配器；日志走输出钩子（`d3d12_log_set_sink`），不写日志文件。

## 单测的用例

`tests/d3d12_caps_test.c` 按下面的分组逐项核对。每一类都按头文件里它的每一版结构大小各输入一次，另输入一个不是任何一版的大小（回 `E_INVALIDARG`，行内写出可收的大小）。

| 分组 | 覆盖的类型 | 核对的内容 |
|---|---|---|
| 开关 | — | 等级上限的纯判定（`d3d12_caps_level_cap`）取 `RK_D3D12_LEVEL` 的未设、`core`、`generic`、`11_0`、`11_1`、`CORE`、空串 × 两处 `rk_d3d12_fl11_off.txt` 共 28 组，核等级、来源串与"不认识"标志；非法值写一行原因、按不设处理，上限仍是缺省 `11_0`；只计算开关与三个着色器模型诊断开关核 `0`～`6_5`、字段掩码、未知值与每次打开适配器的提示；单测钩子与真实环境变量两条来源 |
| 等级 | 1007、1074、1066 | 最终等级的两支：逐项判定的最高档、缺省上限 `11_0`、开关与两处关闭文件给出的上限；开关取未设、`core`、`generic`、`11_0` 与被忽略的 `11_1`、`12_0`；只计算开关为真时截到 `1_0_CORE`；1074 的输入取 1、2、10～14 与 0、3、99，输出不高于输入；开发板实测的 `DataSize=8`、`pInfo=NULL`（1074）与 `DataSize=4`、`pInfo=NULL`（1007）按原样输入；1066 的 `DataSize` 取 4、1、8；三行判定行与最终行的内容（含开发板现状快照的 `11_0 pass`、`11_1 pass`、`12_0 unmet item=tiled_tier2`） |
| 单值类 | 1002、1004、1005、1006、1009、1012、1013、1059、1062、1067、1069 | 内存架构的 UMA 与节点号，`IOCoherent` 按实体架构（arm64 假，与开发板实测一致；x86/amd64 真并写一行原因）；着色器能力的逐字段取值（含模板参考值报真）；分块渲染；十七版选项的两个层级（1006 的绑定层级在 `d3d12_caps_set_test_internal_flags` 给出的启用与未启用两态下分别核对 3 与 1（等级被开关截到 11_0 时核对 2，原因行写 `featureLevel 11_1`），未启用态另核原因行只写第一次）；1006 的可编程采样位置层级在含该项的十五版（36～124 字节，含开发板实测的 124）逐版核对偏移 32、取值 0、其余字段不变、摘要含 `ProgrammableSamplePositionsTier=0`（它不是最后一项，其后还有增强屏障、视口号与层号等项）与原因行只写一次，不含该项的 28、32 字节两版核对 `DataSize` 之外的字节不被改写、日志不提这一项；每资源 32 位（PanVK 缓冲上限与地址堆的取值）；着色器模型的个数与数组两路，按运行时的三条核对断言 1012 的回答（含 5.1、个数不为 0、正式版不跳档）；其余清零回答 |
| 立即写入的队列标志（1006） | 1006 | `case_d3d12_options_wbi_video`：开发板实测的 `DataSize=124`，经 `d3d12_video_caps_set_test_implemented` 覆盖三类视频的"已实现"常量：三类都未实现时回答 0x7（只有 3D、COMPUTE、COPY 三位，与开发板上视频三类都不报时实测的 `WriteBufferImmediateQueueFlags=0x7` 同值），每类一行 `lacks` 原因，连查两次仍每类一行；只开解码、处理或编码一类时回答 0x17、0x27、0x47，另两类各一行原因；三类都已实现与恢复常量时回答 0x77（含视频三位 0x70），没有原因行。其余 1006 用例按常量（三类都为 1）核对 0x77 |
| 逻辑运算（1006） | 1006 | `case_logic_op`：开发板实测的 GPU 号 `0xa8670005`（架构 10）时字段为 1、摘要含 `OutputMergerLogicOp=TRUE`、说明行一行且写出 GPU 号与架构号；架构 12 的 `0xcc800000`、架构 13 的 `0xdd800000` 与 `hw.valid=0` 时字段为 0、各写一行原因（后两者分别写 `arch 12`/`arch 13` 与 `hw.valid=0`）；几何着色器开关关闭时字段仍为 1（不受它影响）；28 与 124 字节两版都在偏移 20 写这一位，其余字节不变；判定输入的 `logic_op` 与格式计数同源（能力为真时 11/11） |
| 视口号与层号输出（1006） | 1006 | `case_vp_rt_index`：开发板实测的 GPU 号 `0xa8670005`（架构 10）与开关打开时字段为 1、摘要含 `=TRUE`、另一行以 `=TRUE: ` 开头的说明（GPU 号、架构号与 PanVK 报出的三项）只写一次；开关关闭时字段为 0、摘要含 `=FALSE`、原因行含 `RK_VK_GS=0`，两次查询只写一行；架构 12 的 GPU 号 `0xcc800000` 与架构 13 的 `0xdd800000` 时字段为 0、原因行写 `arch 12` 或 `arch 13`；`hw.valid=0` 时字段为 0、原因行写 `hw.valid=0`；开关原文 `NULL`、`"0"`、`"1"`、`"off"` 的判定；纯函数的四种依据与 `arch`。建设备之后的核对在 `d3d12_device_test` 的 `case_vp_rt_index`：两侧相同不写、设备一项为假与开关关闭各写一行、适配器没有硬件事实写一行，四态设备都建成 |
| 回答摘要与截断检测（1006） | 1006 | `case_summary_complete`：开发板实测的 `DataSize=124` 下摘要完整——11_0 级与核心级的摘要从开头到 `OutputMergerLogicOp=TRUE` 连续出现（中间依次是复制队列时间戳、立即写入、可编程采样位置、增强屏障、`…WithoutGSEmulation=TRUE`、两个层级与后台处理支持位），`BarycentricsSupported=TRUE` 另行核对；几何着色器开关关闭时视口号与层号一项为 `=FALSE`、视图实例化层级为 0、重心坐标为假；没有截断原因行。`case_summary_over_limit`：用 `d3d12_caps_set_test_summary_size` 把缓冲临时设成 192 字节，摘要写到 `EnhancedBarriersSupported` 一项中间为止，分派处写一行截断原因，连查两次只写一行，`pData` 的增强屏障位仍为真；恢复实际长度后摘要完整、不再写这一行。主函数末尾核对全部用例累计的截断原因行数为 0，这些用例覆盖回答表全部 45 类的每一版 `DataSize` |
| 纹理布局与交错 | 1000、1001、1003、1010、1060、1061 | 1000 的 12 字节版全 0（没有行主序字段）、16 字节版同样全 0（行主序为假）；1060 的 20 字节结构与 1000 的 16 字节版同一回答，18 个交错图案的数组形式仍全 0；1003 的 `pInfo` 二元组（为空、布局不对、功能单元越界与按日志里没有非法取值行推定的 {1, 0} [推断]）都回答 `MaxElementSize=16`、三个对齐 64、`Flags=NONE`；1001、1010、1061 全 0，收到下标时写一行 |
| 受保护资源会话 | 1057、1072、1073 | 结构里的 `NodeIndex` 0 收、1 拒；1073 的数组一个也不写，`Count` 与指针归 0 |
| 带输入的不支持类 | 1068、1075、1085 | 1068 的 GUID 写进关键行；1075 的输入数据类型 0～2 与维度 0～2 各一遍，回答 `Supported=FALSE`；1085 的格式、资源类型、内存池与节点掩码 |
| 清零回答 | 1071、1078、1084、1086 | 回答全 0，摘要与 `design.md` 的回答表逐项相同（1071 为 `SupportedBatchedMarkers=FALSE`，1078 为 `unsupported (zeros)`，1084 与 1086 为 `Supported=FALSE`）；1090 的层级字段是 0（NOT_SUPPORTED），与 1089 一起在"0111 的三类"一组核对 |
| 重建层级（1087） | 1087 | `case_recreate_at_tier`：回答 `RecreateAtTier=1`（`TIER_1`）；少 1 字节的大小回 `E_INVALIDARG`，`pData` 不被改写 |
| 采样器反馈层级（1070） | 1070、1006 | `case_sampler_feedback`：1070 的 `DataSize=4` 回答 0 并写可编程采样位置的原因行，3 与 8 字节拒绝；1006 的 100 字节与 124 字节两版在 96 字节处写 0 并写同一原因一次，32 字节版不写这一项；后端不报 `shaderInt64` 与最高档截到 6.4 两种情况回答 0，各写各自的原因 |
| 着色器模型选项（1077、1079、1091） | 1077、1079、1091 | `case_options_0090`：缺省 `RelaxedFormatCastingSupported=TRUE`，摘要为 `RelaxedFormatCastingSupported=TRUE`；单测设置函数置假时回答假，摘要为 `=FALSE`；大小 8 回 `E_INVALIDARG` 且不写 `pData`。`case_options_0093`：缺省 `AdvancedTextureOpsSupported=TRUE WriteableMSAATexturesSupported=TRUE`；把 1077 置假时两项都为假，前者与后者的原因行各写一行；最高档截到 6.6 时两项为假并各写一行原因；存储图像采样数只报 1 倍时只写可写多重采样纹理的一条原因。`case_shader_model_6_8_options`：缺省 `ExtendedCommandInfoSupported=TRUE SampleCmpGradientAndBiasSupported=TRUE`；1077 置假时后者为假并写一行原因；最高档截到 6.7 时两项为假并写一行原因。1079 与 1091 的这两项由 1077 的同一个判定得出，不另设条件 |
| GPU 上传堆的能力（1080） | 1080 | `DataSize=4`（开发板实测）在缺省、核心级、普通级与 `11_0` 四种驱动等级下都报 `L1MemoryFullyCpuAccessible=TRUE`，摘要为 `L1MemoryFullyCpuAccessible=TRUE`；超出 `DataSize` 的字节不动；大小 8 回 `E_INVALIDARG` 且不写 `pData` |
| 只计算设备的自定义堆（1081） | 1081 | `DataSize=4`（开发板实测）在核心级、普通级与 `11_0` 三种驱动等级下都报 `ComputeOnlyCustomHeapSupported=TRUE`；超出 `DataSize` 的字节不动；大小 8 回 `E_INVALIDARG` 且不写 `pData` |
| 描述符堆上限与无输出采样数（1082） | 1082 | `DataSize=16`（开发板实测）在核心级、11_0 与 11_1 三个等级上逐字段核对：采样器堆 4080、带静态采样器的采样器堆 2048、视图描述符堆 1000000、无输出渲染的采样数按架构（架构 10 为 `0x1d`，其它架构为 0 并写一行原因），回答通过运行时对该等级的判定且不写 `does not pass` 一行。运行时的判定另按原样输入开发板实测的旧回答（2048、2048、1000000、0）：核心级与普通级通过，11_0 判采样器堆过小。架构 10 的 `0x1d` 在 11_1 上通过、旧回答的 0 在 11_1 上判采样数不足；四条判定各取边界（视图 999999，采样器 3999 与 4000，带静态采样器 2047、4001 与 4000，11_1 的采样数掩码 0、`0x1c` 与 `0x1d`）；超出 `DataSize` 的字节不动；大小 12 回 `E_INVALIDARG` |
| 0112 的一类（1093） | 1093 | `case_caps_0112`：`NativeGpuFenceSupported=FALSE`；类只有一个输出的 `BOOL`，`DataSize` 少 1 字节回 `E_INVALIDARG`，`pData` 不被改写，行内写出可收的大小 |
| 0113 的一类（1094） | 1094 | `case_caps_0113`：`Supported=TRUE`；类同样只有一个输出的 `BOOL`，`DataSize` 少 1 字节回 `E_INVALIDARG`，`pData` 不被改写，行内写出可收的大小 |
| 0118 的一类（1095）与平铺资源层级 | 1095、1006 | `case_caps_0118`：1095 的 `ShaderExecutionReorderingActuallyReorders=FALSE`，`DataSize` 少 1 字节回 `E_INVALIDARG`，`pData` 不被改写；1006 的 `TiledResourcesTier` 在 0110、0117、0118 三档下（1006 的回答不读建设备时选中的档，三次查询同一份回答）都不是 4；本组在 `RK_D3D12_TILED_TIER=0` 下运行，回答是 `NOT_SUPPORTED`（0） |
| 0111 的三类（1089、1090、1092） | 1089、1090、1092 | `case_caps_0111`：1089 的 `DataSize=4` 报告 `SupportTier=1`（`TIER_1`），摘要含 `SupportTier=1 (TIER_1)`；1090 报 `GuidTextureLayoutTier=0`；1092 的入参取开发板实测形状的 0111 资源描述（`Width=65536`、行主序、`Layout=TL_GUID`）与 `AllowedAccess=COMMON`，回答写 `GuidSupported=FALSE`，两个入参原样保留（回 `S_OK` 后仍是原值）；三类各取少 1 字节的大小回 `E_INVALIDARG`，`pData` 不被改写，行内写出可收的大小 |
| 间接执行层级（1088） | 1088 | `DataSize=4`（开发板实测）报 `ExecuteIndirectTier=11`（1_1），不报 10（1_0）；回答行含 `ExecuteIndirectTier=11 (1_1)`；超出 `DataSize` 的字节不动；大小 0、8 回 `E_INVALIDARG` |
| 光线追踪层级（1006） | 1006 | `case_d3d12_options_raytracing_tier`：含这一项的 `_0054`（72 字节）与开发板实测的 `_0089`（124 字节）两版各查两态。架构 10 的开发板实测 GPU 号 `0xa8670005` 且 PanVK 光追开关未设或不为 `"0"` 时回答 12，摘要含 ` RaytracingTier=12 (1_2)`，没有回答 0 的原因行；`RK_VK_RT="0"` 时回答 0，第一次回答写一行原因（`RK_VK_RT=0 turns off VK_KHR_ray_tracing_pipeline in PanVK (arch 10, RK_VK_RT="0")`），连查两次仍只写一行；架构 9 的 `0x96000005` 回答 0，原因写 `PanVK reports the VK_KHR_ray_tracing_pipeline extension on arch 10 and above only (arch 9, RK_VK_RT=not "0")`；没有硬件事实（`hw.valid=0`）回答 0，原因含 `the adapter private info carries no GPU id (hw.valid=0)`。两种回答只有这一项不同，其余字节逐字节相同，`DataSize` 之后的字节不被改写。PanVK 光追开关的纯判定按未设、空串、`"0"`、`"1"` 与 `"on"` 五个原文核对（只有 `"0"` 关）；纯函数的四种依据（后端报管线、开关关闭、架构号小于 10、没有硬件事实）与合成的层级各核对一遍。环境里设已删去的测试开关为 `"0"`、`"1_1"`、`"on"` 三种取值时回答仍是 12，且不写关于它的行（层级不从环境变量取值） |
| 已移到视频能力 | 1058、1063、1064、1065 | 回 `E_NOTIMPL`，写一行原因，同一类型只写一次；不核对大小 |
| 全表 | 49 类 | 逐类按其结构与大小查询一次，返回值与关键行的摘要与 `design.md` 的回答表逐项相同（1074 的输入为 0；1002 的 `IOCoherent` 按实体架构取） |
| 开发板上查询序列 | 1074、1006、1077～1081、1013、1087、1088、1004、1012、1005、1062、1067、1002、1003、1059、1082 | 包 30.0.1106.2320 上 `d3d12probe -device` 的实际 Type 与 `DataSize` 序列（x64 实体到 1002 为止，arm64 实体续 1003、1059、1082）与入参（1074 的输入等级 14、1012 的两次调用、1002 与 1059 的节点 0、1003 的 {行主序, 功能单元 0}）按原样逐类输入，全部返回 `S_OK`；1002 的 UMA、CacheCoherent 与两个层级按开发板上实测核对 |
| 表外与分派 | 0、999、1008、1011、1014、1056、1076、1083、2000 | 回 `E_NOTIMPL` 且按类型只写一次；999 连续 1,000 次只写 1 行、汇总写 `x1000`；`pCaps` 为空 |
| 日志与原因键 | 全部 | 详细开关打开时每次写一行详细行；全表的 49 类各取 4 种后缀、带节点号的 6 类、带输入的 5 类、移到视频的 4 类与 29 种表类型各取一次，写进同一块栈上缓冲交给日志：每个键写一行，再交一遍不多写，汇总各计 x2。这 49 类里有 4 类已移到视频能力：`D3D12DDICAPS_TYPE_0030_CRYPTO_SESSION_SUPPORT`、`D3D12DDICAPS_TYPE_0030_CONTENT_PROTECTION_SYSTEM_COUNT`、`D3D12DDICAPS_TYPE_0030_CONTENT_PROTECTION_SYSTEM_SUPPORT`、`D3D12DDICAPS_TYPE_0030_CRYPTO_SESSION_TRANSFORM_SUPPORT`。 |

1004 的用例单独看：

- 六版结构（20、36、40、44、60、64 字节）各输入一次，逐字段核对：最低精度是 16 位、模板参考值为真、类型化 UAV 的附加格式为真；波宽下限、波宽上限与总通道数在有这三个字段的版本为 16、16、64；波操作与 64 位整数在有该字段的版本为真；原生 16 位（0042 起）为真；最高档判定到 6.9 时，类型化资源与组共享的 64 位原子（0082 起）、描述符堆资源的 64 位原子（0084 起）为真；网格导数在网格特性可用且最高档不低于 6.6 时为真、其余为假并写一行原因；波矩阵乘层级为 0；超出 `DataSize` 的字节不动。0082 版查询两次不写类型化资源一项的原因行，也不写描述符堆一项的原因行。最高档截到 6.5 时，三项 64 位原子为假，各写一行原因，查询两次仍各一行。逐字段的取值与原因见[着色器模型报告的测试](../../sm6/sm-caps/testing.md)。
- 模板参考值一项报真，摘要串带 `StencilRef=TRUE`。图形管线状态的用例另用 `d3d12_caps_set_test_internal_flags(-1, 0)` 覆盖报假态，核对写模板参考值的管线回 `E_NOTIMPL`，见[图形 PSO 组装的测试](../../gfx-pipelines/graphics-pso/testing.md)的"像素段的五项摘要与两个输出选项"。
- 同一名字段在六版里取同一值：0003 版的 20 字节逐字节相同，0012 起的五版的前 36 字节逐字节相同。
- 开发板实测的 `Type=1004`、`DataSize=64`、`pInfo=NULL` 按原样输入一次，逐字段核对回答内容。
- 一个不是任何一版的大小（8 字节）回 `E_INVALIDARG`，且不写 `pData`。
- 着色器模型诊断用例按开发板实测的 GPU 号 `0xa8670005`、核掩码 `0x50005` 与 `DataSize`（1004 为 64、1006 为 124、1079 为 8、1012 为 16）取实际回答。1006 用 `sizeof == 124` 的 `_0089` 版读字段。`SM_MAX` 取不截断与 `6_0`～`6_5`、`SM_FALSE` 取四种掩码的全部组合都通过运行时一致性核对；`SM_TRUE` 分别复现组共享原子与原生 16 位的拒绝，自检写对应校验串；同名时假优先。截到 6.2 时 1012 为四项，容量 2 只写两项而计数仍为 4；给到 6.5 不截断，1004 与缺省逐字段相同。

取表之后查询的六类（1002、1003、1059、1062、1067、1082）的用例在"单值类"与"描述符堆上限"两个分组里，开发板上完整的 Type 序列另在"开发板上查询序列"一组按原样输入；回答与 [design.md](design.md) 的"取表之后查询的六类逐字段核查"逐字段相同。1082 的三个堆上限、无输出采样数与 1003 的四个子能力是与全 0 回答不同的取值；1002 的 `IOCoherent` 在 x86/amd64 实体上与硬件相悖（运行时的要求，见 design.md 的 1002 一节）；上板若这六类仍有被拒的，逐组按变体 DLL 排除（见 [device/platform.md](../device/platform.md)）。

## 开发板上的检查

在开发板上设 `RK_D3D12=1` 与 `RK_D3D12_VERBOSE=1`，运行 `d3d12probe.exe -device`，从驱动日志与探针输出读下面几处。

| 看什么 | 日志或输出 | 判据 |
|---|---|---|
| 运行时最先查询的等级能力 | `pfnGetCaps: Type=1074 DataSize=8 answer=` | 建设备之前运行时只查这一类；1074 的回答是最终等级，不高于输入。不设开关时是 `11_0`；`core` 时是 `1_0_CORE`，`generic` 时是 `1_0_GENERIC`，`11_0` 时是 `11_0` |
| 判定行 | 适配器打开之后的四行 | `fl check: 11_0 pass`、`fl check: 11_1 pass`、`fl check: 12_0 unmet item=tiled_tier2 field=tiled_tier need=2 have=1`、`fl level: items=11_1 switch=<原文、file 或 unset> compute_only=0 answer=<最终等级>`；四行各一组，次序固定 |
| 逻辑运算 | `pfnGetCaps: Type=1006 DataSize=124 answer=` 摘要中的 `OutputMergerLogicOp=` 一项 | `OutputMergerLogicOp=TRUE`；说明行一行，以 `Type=1006 OutputMergerLogicOp=TRUE: ` 开头，写出 GPU 号与架构 10；没有 `OutputMergerLogicOp=FALSE` 行；探针 `-fl` 的 `fl_fmt_logicop` 汇总行是 `count=11/11` |
| 无输出渲染的采样数 | `pfnGetCaps: Type=1082 DataSize=16 answer=` 的 `samples_no_out=` 一项 | `29`（十进制，即掩码 `0x1d`）；没有 `SupportedSampleCountsWithNoOutputs=0` 行，也没有 `does not pass` 行 |
| 着色器能力 | `pfnGetCaps: Type=1004 DataSize=64 answer=` | 摘要是 `MinPrecision=16_BIT StencilRef=TRUE TypedUAVLoad=TRUE WaveOps=TRUE Int64Ops=TRUE wave_min=16 wave_max=16 lanes=64 Native16BitOps=TRUE AtomicInt64OnTypedResource=TRUE AtomicInt64OnGroupShared=TRUE AtomicInt64OnDescriptorHeapResource=TRUE`；`DataSize` 是 64 字节的 `_0084` 版 |
| 运行时查的其余类 | `pfnGetCaps: Type=<类型号> DataSize=<字节数> answer=<摘要>` | 摘要与 `design.md` 回答表的"回答"一列一致；`DataSize` 是回答表列出的某一版大小 |
| 视口号与层号输出 | `pfnGetCaps: Type=1006 DataSize=124 answer=` 摘要中的视口号与层号一项 | `VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation=TRUE`（架构 10 且 `RK_VK_GS` 未关），整行完整（不截断）；说明行写在 `answer=` 摘要行之前，以 `Type=1006 VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation=TRUE: ` 开头，写出 GPU 号、架构 10 与 PanVK 报出的三项，只出现一行；没有 `SupportedWithoutGSEmulation=FALSE:` 行，也没有 `the answer summary may be truncated` 行；建设备之后没有 `the device reports shaderOutputViewportIndex=` 一行 |
| 立即写入的队列标志 | `pfnGetCaps: Type=1006 DataSize=124 answer=` 的 `WriteBufferImmediateQueueFlags=` 一项 | `0x77`（3D、COMPUTE、COPY 与三类视频）；没有 `WriteBufferImmediateQueueFlags lacks` 行；探针 `-vaux` 的 `OPTIONS3 ... WriteBufferImmediateSupportFlags=0x7f`（运行时把 DDI 的队列位换成 API 的 `D3D12_COMMAND_LIST_SUPPORT_FLAGS`：3D 换成 DIRECT 加 BUNDLE，COMPUTE、COPY 各左移一位，视频三位同值；DDI 0x7 时应用读到 0xf） |
| 1003 的子能力 | `pfnGetCaps: Type=1003 DataSize=20 answer=MaxElementSize=16 BaseOffsetAlignment=64 PitchAlignment=64 DepthPitchAlignment=64 flags=0` | 两个架构都是这一行；`pInfo` 是按日志里没有非法取值行推定的 {1, 0} [推断]；行主序的两组子能力与 [CPU 访问纹理](../../textures/texture-cpu-access/design.md) 的"设备能力的 1000、1003 与 1060"一致 |
| 大小不符 | `pfnGetCaps: invalid argument: Type=<类型号> ... (accepted DataSize=<列表>)` | 这一行不应出现；出现时按列表核对运行时的头文件版本 |
| 表外与已移到视频 | `pfnGetCaps: unsupported Type=` 与 `... moved to the video caps ...` | 表外类型只出现在运行时确实不关心的取值上；1058、1063～1065 各一行 |
| 重复查询 | `CloseAdapter` 的汇总行 `d3d12_caps_get:<类型号><后缀> x<次数>` | 次数与探针里查询的项目对应，没有大量重复行 |
| 探针的能力输出 | `D12P-FEAT` 行 | 与 [reference.md](reference.md) 的回答一致：最高等级 `0xb000`、资源绑定层级 2、最高着色器模型 `0x65`、UMA 1、缓存一致 UMA 0、分块渲染 1、每资源地址位数 32；选项 1 的波操作 1、波宽下限与上限 16、总通道数 64、64 位整数 1。`architecture1` 反映 1002 的 `UMA` 与 `CacheCoherent`（WARP 的 `uma=1 cc_uma=1` 与它的三项全真相对照），x64 实体改的 `IOCoherent` 不进这一项，两个架构预期同为 `uma=1 cc_uma=0` |
| 1002 的 IOCoherent | `pfnGetCaps: Type=1002 DataSize=20 answer=` | arm64 实体摘要是 `UMA=TRUE IOCoherent=FALSE CacheCoherent=FALSE tiers=0`（与开发板实测相同）；x64 实体是 `UMA=TRUE IOCoherent=TRUE CacheCoherent=FALSE tiers=0`，且前面有一行 `IOCoherent=TRUE on the x86/amd64 entity` 的原因；x64 进程应越过 1002 继续查 1003、1059、1082 |
| 开关与光追层级 | 适配器打开的关键行 `caps level=<最终等级> source=<来源> compute_only=<0\|1> shader_asm=<0\|1> rt=<值>` | `caps level=` 与 `compute_only=` 与本次会话设的两个环境变量一致；`source=` 是 `default`、`env RK_D3D12_LEVEL=<原文>` 或关闭文件的固定写法；`RK_D3D12_LEVEL` 取值被忽略时另有一行 `caps switch: RK_D3D12_LEVEL="<原文>": unknown value, ignored …`；`rt=` 是 1006 回答的光线追踪层级，后端报光追管线时为 11、否则为 0，与两个开关无关，光线追踪层级没有开关 |
| 1012 | `pfnGetCaps: Type=1012 DataSize=16 answer=models=5_1,6_0,6_1,6_2,6_3,6_4,6_5,6_6,6_7,6_8,6_9 count=11` | 两个架构都是这一行（与单测按开发板实测的 GPU 号得到的回答相同），运行时越过 1012 继续查询；最高档被截断时行尾另有 `capped_by=<原因>` |

- `D12P-FEAT` 的各项由运行时把驱动的能力回答换算成 `CheckFeatureSupport` 的结果；不一致时先查本模块的回答行，再看对应模块。
- 已移到视频能力的 4 类不应出现在探针的查询里；出现时说明运行时仍在查旧取值，结论写进本模块的 `platform.md`。
- `fl level` 行的 `switch=` 有三类取值：开关原文、`file` 与 `unset`。`file` 表示只有等级关闭文件起作用（固定路径 `C:\rock5t\rk_d3d12_fl11_off.txt` 或 DLL 同目录的 `rk_d3d12_fl11_off.txt`），此时没有开关原文。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-08 | 30.0.1108.543 | `d3d12probe -device`：ARM64 与 x64 都建成设备，1012 的回答是 `models=5_1,6_0`。通过。 |
| 2026-11-12 | 30.0.1112.204 | `RK_D3D12_LEVEL=11_0` 的 `d3d12probe -device`：1060 回答 `row_major=FALSE`，运行时继续查到 1082（回答 `samplers=2048 static_samplers=2048 views=1000000 samples_no_out=0`）后销毁设备，两个架构、两个适配器、请求核心级与普通级的四个 `hr` 都是 `0x887a0020`，驱动日志没有拒绝行。原因是运行时在 11_0 及以上要求采样器堆上限不小于 4000（[platform.md](platform.md) 的"1082 回答的核对"）。不通过；采样器堆上限改报 4080 之后的开发板结果待补。核心级与普通级不受影响，建出设备。 |
| 2026-11-18 | 30.0.1118.1717 | `RK_D3D12_LEVEL=11_0` 的 `d3d12probe -gts`：1006 的摘要行完整，原文 `pfnGetCaps: Type=1006 DataSize=124 answer=ResourceBindingTier=2 ResourceHeapTier=2 CopyQueueTimestampQueriesSupported=TRUE WriteBufferImmediateQueueFlags=0x7 ProgrammableSamplePositionsTier=0 EnhancedBarriersSupported=1 VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation=TRUE`；视口号一位报真的说明行一行；没有 `the answer summary may be truncated`。通过。 |
