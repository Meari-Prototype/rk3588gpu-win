# 时序提交新接口的设计

- 文档号：`DSP-TOP-STIM`。

本文件写 `RkgDispCalcSetTimingPaths` 的路径校验与提交计划输入，以及 `DxgkDdiSetTimingsFromVidPn` 的挂接与输出回填。

## 路径信息换成提交计划的输入

系统送来的每条路径是 `DXGK_SET_TIMING_PATH_INFO` `[SDK: d3dkmddi.h:9156-9219]`。本驱动的提交计划仅关心目标、活动、更新类型、线路编码与位深、输出色彩空间五项。`RkgDispCalcSetTimingPaths` 把它们逐条取出并校验，输出同形状的 `RKG_DISP_SET_TIMING_OUT`。

源与目标的配对不在这份输入里，同一目标至多一条路径。因此，在本函数的输入里，扩展与复制都表现为“目标 0 与目标 1 各一条”；是复制还是扩展由 VidPn 的源路径决定，不属于本函数的输入。

| 输入字段 | 来源 | 输出 |
|---|---|---|
| 目标 | `VidPnTargetId` | `Target` |
| 更新类型 | `Input.VidPnPathUpdates`（0 未变、1 新增、2 修改、3 移除）`[SDK: d3dkmddi.h:9102-9107]` | `Update` |
| 活动 | `Input.Active` | `Active` |
| 线路格式 | `SelectedWireFormat` `[SDK: d3dkmdt.h:593-607]` | `Encoding`、`Bits` |
| 输出色彩空间 | `OutputWireColorSpace` `[SDK: d3dukmdt.h:974-999]` | `ColorSpace` |
| 复制 | 功能 VidPn 的拓扑（一个源接两个以上目标时这几个目标都置 1） | `Copy` |
| 已报告的目标 | 显示上下文的 `PortMask` 经 `RkgDispTargetValid` 换成目标位图（`DpPort` = 1 时 `0x7`，`DpPort` = 0 时 `0x3`） | `Reported`（参数） |
| 第一个口归固件 | 显示上下文的 `FirstPortModeset` | `FirstPortModeset` |

## 线路格式的解码

`SelectedWireFormat` 是 32 位联合体：`Preference` 占 `[1:0]`，`Rgb`、`YCbCr444`、`YCbCr422`、`YCbCr420`、`Intensity` 各占 6 位，从低到高排在 `[7:2]`、`[13:8]`、`[19:14]`、`[25:20]`、`[31:26]` `[SDK: d3dkmdt.h:593-607]`。系统对选了编码的路径仅置其中一位，`Preference` 由系统置 0、驱动忽略 `[SDK: d3dkmdt.h:588-591]`。

| 置位的字段 | 线路编码 |
|---|---|
| `Rgb` | `RKG_DISP_WIRE_RGB`（0） |
| `YCbCr444` | `RKG_DISP_WIRE_YUV444`（2） |
| `YCbCr422` | `RKG_DISP_WIRE_YUV422`（1） |
| `YCbCr420` | `RKG_DISP_WIRE_YUV420`（3） |
| `Intensity` | 不接受 |

位深取置位那一位的值：8 位 = `0x02`、10 位 = `0x04`、12 位 = `0x08` `[SDK: d3dkmdt.h:570-576]`。6、14、16 位本驱动不报告；选择了这些位深按参数错拒绝。

五个编码字段合计 0 位的路径（`Preference` 占的 `[1:0]` 忽略，仅置 `Preference` 位同样算）是系统这次没有为这条路径选编码。`VidPnPathUpdates` 只概括 VidPn 元素的变化，更新类型未变的请求只有标志位可能变，系统可以不带 `SelectedWireFormat`：这个字段标的是“这一次要设置的线路格式”，元素没变就没有要设置的编码 `[SDK: d3dkmdt.h:588-591]`、`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_set_timing_path_info]`。开发板实测：停设备时系统的请求里有这样一条路径（`SelectedWireFormat.Value` = `0x0`）。这类路径沿用该目标当前的编码与位深（`Tgt[].SetTimingEncoding` 与 `SetTimingBits`；没有生效的记录按 RGB 8 位），不判参数错；收下时另写一行说明，见 [reference](reference.md) 的日志行表。

## 校验规则

按路径顺序检查，遇到第一条不合格的路径即停止并返回该条的理由。路径数、指针与容量问题写 `Path = 0xFFFFFFFF`；单条路径的拒绝写该路径的序号。拒绝明细写字段与原值，供调用方写日志。判定次序：路径数与指针 → 目标号是否已报告 → 同一目标 → 更新类型与活动位 → 线路格式 → 输出色彩空间（以上在纯函数里）→ 目标 2 的线路格式按 DP 的模式表核对（入口，见本节末条）。目标 2 与两个 HDMI 目标在纯函数里是同一套规则。

| 项 | 规则 | 结果码 |
|---|---|---|
| 路径数 | 不超过已报告的目标数：`DpPort` = 1（缺省，位图 `0x7`）时 0～3 条，`DpPort` = 0（位图 `0x3`）时 0～2 条 | `path-count` |
| 目标号 | 小于目标数 3（`RKG_DISP_TGT_COUNT`），且是已报告的目标（位图由入口按 `RkgDispTargetValid` 算，与 `QueryChildRelations` 同源）；`DpPort` = 0 时目标 2 拒绝 | `target` |
| 同一目标 | 至多一条路径，第二条拒绝 | `dup-target` |
| 更新类型 | 0～3 | `update` |
| 活动位 | 0 或 1 | `active` |
| 线路格式 | 合计恰好一位：编码不是 `Intensity`、位深是 8、10 或 12 位（`Preference` 忽略）；合计 0 位接受，沿用该目标当前的编码（见“线路格式的解码”）；两位以上拒绝。被移除的路径上不合格的值不拒绝，沿用当前的编码 | `wire` |
| 输出色彩空间 | 0 与 12 通过；4 与 30～33 返回 `color-unsupported`；其它值按参数错返回 `color`；12 另按拓扑判：`Copy` = 1 或目标 0 且 `FirstPortModeset` = 0 时返回 `color-unsupported`。系统没有填的两种路径不判，沿用当前的色彩空间（见“系统没有填的字段”） | `color`、`color-unsupported` |

- 输出色彩空间：早期系统仅传入 `G22_P709`（0）与 `G2084_P2020`（12）；`RESERVED`（4）与 30～33 在 `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_TYPE` 里已定义，本驱动不支持 `[SDK: d3dukmdt.h:974-999]`。`G2084_P2020` 另按拓扑判：复制模式（`In[].Copy` = 1）或目标 0 且 `In[].FirstPortModeset` = 0 时同样返回 `color-unsupported`——系统要求 HDR 目标独占一个源，第一个口归固件时驱动不访问它的控制器。
- `color-unsupported` 不是参数错。函数对该路径返回该码，调用方把这条路径报告为不支持，不使整次提交失败；`color` 是参数错，整次提交失败。
- 其余取值未在该枚举里定义，按参数错返回 `color`；`0xFFFFFFFF` 超出该枚举范围，也按参数错处理。
- 更新类型为 3（移除）的路径仍然输出，活动位原样保留；怎么处置移除的路径由提交计划决定，这一步不解释。它的线路格式与输出色彩空间按下一节处理。
- 路径数为 0 视为空拓扑，返回成功，不写输出。
- 目标 2（DP）另有一条按显示器模式表的校验（`RkgDispSetTimingDpWireOk`）：这条路径 pin 住的目标模式在目标 2 的 EDID 模式表里时，按 `RkgDispCalcDpWireFormat` 重算这条模式上报给系统的线路格式位（与目标模式集同一份规则），系统选的编码与位深必须在报出的位里。不在时按线路格式参数错（`wire`）拒绝，日志写出路径、字段与 `SelectedWireFormat` 原值，另写这条模式的像素时钟、VIC 与实际报出的四位。沿用了当前编码的路径、被移除的路径与输出色彩空间不支持的路径不判：它们这次没有选编码。pin 住的目标模式不在 EDID 模式表里（不是这块显示器报出的模式）时也不判，交给 DP 控制器自己的时序判据。

## 系统没有填的字段

有两种路径，系统不为它选线路格式或输出色彩空间，字段里留的值对输出没有意义。这些值不判参数错，也不判不支持；路径沿用该目标当前的值，输出的 `Kept` 标出沿用了哪几项（`RKG_DISP_SET_TIMING_KEPT_WIRE`、`RKG_DISP_SET_TIMING_KEPT_COLOR`）。

| 路径 | 线路格式 | 输出色彩空间 |
|---|---|---|
| 被移除的路径（更新类型 3） | 合格的值原样解码；合计 0 位或不合格的值沿用当前的编码与位深 | 0 与 12 原样解码，12 不做拓扑判定；其余取值（`RESERVED`、30～33 与未定义的值）沿用当前的色彩空间 |
| 没有选线路格式的路径（合计 0 位），更新类型 0～2 | 沿用当前的编码与位深 | `RESERVED`（4）沿用当前的色彩空间；其余取值按“校验规则”判 |
| 选了线路格式的路径，更新类型 0～2 | 按“校验规则”判 | 按“校验规则”判，`RESERVED` 返回 `color-unsupported` |

- 当前的色彩空间由调用方在 `In[].CurColorSpace` 给：该目标生效的记录（`Tgt[].SetTimingColorSpace`），没有生效的记录时为 0。取值不是 0 或 12 时函数按 0。
- 沿用的色彩空间不做 `G2084_P2020` 的拓扑判定：这个值在它生效的那一次提交里已经判过。
- 开发板实测：重启 GPU 设备、旧实例停设备时，系统送来一条目标 0、更新类型 3、活动位 0、线路格式 `0x0`、输出色彩空间 4 的路径。这条路径按上表第一行收下，整次提交成功，该路径报 `0xE`。
- 被移除的路径的记录不生效（`RkgDispCalcSetTimingValid` 返回 0），也不向显示器电源提请求（见“路径的 Active 位与显示器电源”）；沿用的值只进聚合日志行。
- 入口对沿用的字段各写一行 `I` 说明（原值与沿用的值），同一目标只写第一次，见 [reference](reference.md) 的日志行表。字段的原值与沿用的值相同时不写色彩空间那一行。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 校验先做成纯函数，再由新入口调用 | 校验口径可脱离开发板测试；新入口只做接线与输出回填 | 直接在 DDI 里写校验：无法脱离开发板测试 | 输入仅含 `DXGK_SET_TIMING_PATH_INFO` 的字段 `[SDK: d3dkmddi.h:9156-9219]`，不依赖硬件状态 |
| 编码取值与 GRF 编码字段同值 | 后续写视频端口时无需再换一次编号 | 另立一套 0～4 的枚举，写寄存器时再映射 | GRF 编码字段：RGB 0、YUV422 1、YUV444 2、YUV420 3；见 `driver/dispout_calc.h` 的 `RKG_DISP_WIRE_*` |
| 位深在纯函数里解出 | 调用方仅需读 `Bits`，无需再访问 SDK 的位标志 | 把位标志原样传给调用方 | `[SDK: d3dkmdt.h:570-576]`；三个位深标志为 `0x02`、`0x04`、`0x08` |
| 拒绝写字段与原值 | 日志按“对象、字段、取值”写原因，开发板测试时能定位 | 仅返回一个失败码 | 本项目诊断日志约定（拒绝须写明对象、字段与取值） |
| 更新类型原样保留 | 移除、新增、修改的处置属于提交计划，不在这一步解释 | 在这里把移除的路径丢掉 | `[SDK: d3dkmddi.h:9102-9107]`；取值 3 表示移除 |
| 整次调用仅返回第一条拒绝 | 一次提交的路径不超过三条，逐条报告完没有更多信息 | 收集全部拒绝再返回 | 本驱动至多报告三个目标（`RKG_DISP_TGT_COUNT`） |
| 目标号的范围取已报告的目标位图，不取固定的目标数 | 系统只会对驱动报告的子设备送路径；位图与 `QueryChildRelations` 同源，`DpPort` = 0 时位图 `0x3`，目标 2 与三条路径的结论与没有第三个目标时逐项相同，两个 HDMI 口不受影响 | 固定按两个目标判：缺省配置下系统对目标 2 的时序设置一律被拒（开发板实测 `field target value 0x2 -> target`）；固定按三个目标判：`DpPort` = 0 时会收下一个没有报告的目标 | `[SDK: d3dkmddi.h:9156-9158]`、开发板实测 |
| 路径数超过 3 与路径数组为空也由纯函数给结果码 | 这两种情形下入口无法把路径抄进输入数组，但结果码与拒绝字段仍取自 `RkgDispCalcSetTimingPaths`（以空输入调用，路径数先于数组判），日志里的 `path-count` 与 `bad-arg` 因此与逐条校验是同一组 | 入口自己另判一次并写固定的结果码：两处判定会出现差异 | `RKG_DISP_SET_TIMING_PATH_COUNT`、`RKG_DISP_SET_TIMING_BAD_ARG` |
| 线路格式合计 0 位的路径沿用该目标当前的编码，不判参数错 | 更新类型未变的请求（停设备、开关显示器电源）系统可以不带 `SelectedWireFormat`；开发板实测停设备时的请求带一条整值 0 的路径，把它判成参数错会使整次提交失败 | 把 0 位视为参数错 | `[SDK: d3dkmdt.h:588-591]`、`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_set_timing_path_info]`、开发板实测 |
| 被移除的路径上不合格的线路格式与不接受的色彩空间沿用当前的值；没有选线路格式的路径上 `RESERVED` 的色彩空间同样沿用 | 目标正在离开拓扑时这两个字段没有要设置的值；开发板实测停设备时被移除的路径带色彩空间 `RESERVED`，判成不支持会写一行实际没有发生的拒绝。未定义的值在被移除的路径上若判参数错，会使停设备或换拓扑的整次提交失败 | 只放行 `RESERVED` 一个取值：被移除的路径上其余没有意义的值仍会使提交失败 | `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_RESERVED` = 4 `[SDK: d3dukmdt.h:980]`、开发板实测；系统对被移除的路径不填这两个字段是 [推断] |

## 新入口的挂接

`DxgkDdiSetTimingsFromVidPn` 在开关 `Parameters\SetTimings` 的取值非 0 时挂；注册表没写时取缺省 1。开关与 `GpuDisplay` 同处读：`DriverEntry` 在 `DxgkInitialize` 之前读注册表，DDI 表在这里定，`StartDevice` 不再改表。改开关后要重载驱动。

- 取值只定一次：`RkgDispSetTimingsWantedAtLoad` 把读到的值归一成 0 或 1 并记下，挂接、模式表、目标模式集与类型 19 的应答都经 `RkgDispSetTimingsAtLoad`（`RkgDispVidpnSetTimings` 是它在显示上下文一侧的入口）取同一个值，不再读注册表。原因：DDI 表在 `DriverEntry` 定下，注册表在驱动加载之后改了，模式表报的 4:2:0 位与挂没挂新接口也不会不一致。
- 开关写 0：槽位保持 `NULL`，时序提交走 `DxgkDdiCommitVidPn`；目标模式集不报 4:2:0 的位，只支持 4:2:0 的模式不进模式表。
- 开关没写或非 0：显示 DDI 已挂时追加这一项。系统判定 `DriverSupportSetTimingsFromVidPn` 成立且显示对象的旧接口标志为 0 后，同一次提交只调新接口，不再调 `DxgkDdiCommitVidPn`；两者都挂是允许的。
- 不要求同时挂 `DxgkDdiQueryConnectionChange`。本驱动按开关 `ConnChange` 挂不挂它（与 `SetTimings` 联动，见[连接变化](../../monitors/connector-change/README.md)）：没挂时（`ConnChange` 为 0，或本开关为 0）`TargetState.ConnectionChangeId` 由驱动给一个非零常量 `RKG_DISP_SET_TIMING_CONN_ID`，在同一会话里保持不变；挂着时按连接变化队列的编号规则给，见下面的[输出回填](#输出回填)。
- DDI 表里的旧入口 `DxgkDdiCommitVidPn` 保留；只有系统判定新接口不可用时才走它。

## 提交的复用

入口把 `DXGKARG_SETTIMINGSFROMVIDPN` 换成一次旧的提交：

| 旧入口的字段 | 新入口的取值 | 原因 |
|---|---|---|
| `hFunctionalVidPn` | `pSetTimings->hFunctionalVidPn` | 拓扑与模式仍由功能 VidPn 给出 |
| `AffectedVidPnSourceId` | `D3DDDI_ID_ALL` | 新接口一次给整张 VidPn，没有单源参数 |
| `MonitorConnectivityChecks` | 有路径要求 `IgnoreConnectivity` 时 `D3DKMDT_MCC_IGNORE`，否则 `D3DKMDT_MCC_ENFORCE` | 与旧接口的同名字段口径一致 |
| `hPrimaryAllocation`、`Flags` | 0 | 新接口不提供，按旧接口的"没有"处理 |

调用的是 `RkgDispCommitVidPnBody`：`RkgDispCommitVidPn` 与 `RkgDispSetTimingsFromVidPn` 共用的本体。拓扑校验（`RkgDispCommitPlanSource`）、换模式（`RkgDispCommitPort0Mode`、`RkgDispCommitPort1Mode`）、复制模式、失败回退与恢复全部只有这一份代码。

- 新入口不调 `RkgDispCommitVidPn` 的包装层，因此 `RKG_DDI_COMMITVIDPN` 计数只反映系统真的调了旧接口；板上据此判断系统走的是哪条路。
- 提交本体设不上请求的模式时它自己按提交前的记录回退，新入口仍返回成功：结果按路径写在输出里，由系统读输出而不是返回码。这符合新接口"参数错以外一律返回成功"的约定。本体失败时不是每条路径都报 `0xD`：请求的模式没有生效的路径报 `0xD`，没有变化（更新类型 0）且目标不在失败的口里的路径与被移除的路径报 `0xE`。原因是系统把报告了 `0xD` 的每条路径的源置为不活动并删掉路径，没有变化的路径仍在出图，报 `0xD` 时它的显示器也没有画面。每条路径报什么由纯函数 `RkgDispCalcSetTimingPathOk` 定，判定次序见[模式设置的设计](../mode-set/design.md#提交失败)的"提交失败"一节。
- 显示器关着的口只记录模式、不写寄存器。日志写出原因是哪一种：系统关了显示器（`the display is off`），或恢复接管重做这个口失败后等重试（`the port is held off after a failed resume redo and waits for the retry at the next child D0`）；两种都写出 `PortPowerOff` 与 `PortResumeRetry` 的取值。原因由纯函数 `RkgDispCalcCommitRecordWhy` 判。

### 两处提交路径上系统一侧的行为

下面两处按代码与头文件能确定驱动一侧的现状；系统一侧的后续行为，第一处没有开发板证据，第二处已由开发板实测。

| 项 | 现状 | 依据 | 上板时看的日志 |
|---|---|---|---|
| 路径的 `Active` 位接到显示器电源 | 提交本体不看 `Active`：`Active` 为 0 的路径与为 1 的路径同样提交。本体与输出回填做完之后，入口按路径把 `Active` 接到显示器电源的共用入口：未移除的路径 `Active` 为 0 而口开着时关口，为 1 而口记着关时唤醒；被移除的路径与没被收下的路径不动电源。规则见下面的[路径的 Active 位与显示器电源](#路径的%20Active%20位与显示器电源) | 输入有开发板实测：关显示器是两条路径、更新类型 0、`Active` 0，开显示器是同样两条、`Active` 1，这两次调用前后都没有子设备电源请求；目标 0 离开拓扑是更新类型 3、`Active` 0。头文件的字段注释是“主机应向目标输出信号（时序或链路训练）” `[SDK: d3dkmddi.h:9178]`。接上之后的关口与唤醒没有在开发板上运行过。单路径、活动的路径被驱动报 `0xD` 后，系统把它改成 `VidPnPathUpdates` = 1、`Active` = 0、`IgnoreConnectivity` = 1 再调一次（[VidPN 与模式校验](../../../external/dxgkrnl/vidpn-modes.md)的“TargetState 与 ConnectionChangeId”）；这次调用被收下时本驱动按 `Active` 0 关口，系统此后是否再送 `Active` 1 没有实测 | 关：聚合行之后是 `disp.power: port <n> off step …` 与 `disp.mode: set timings: power: target <n> active 1 -> 0 stopped: …`。开：`disp.power: port <n> on step …` 与 `… active 0 -> 1 woken: …`。两种都不应再出现“聚合行之后没有 `disp.power:` 行”。提交失败之后出现 `active 0` 的第二次调用时，看有没有 `… not applied: …` 或关口的几行，以及此后有没有 `active 1` 的调用 |
| 提交本体失败之后的恢复 | 本体失败时排恢复（`commit: recovery armed …`）：约定的时间之后目标仍然没有源，热插拔线程把这个口按拔掉读一段时间再接回。这个设计依据的是旧入口返回失败码之后系统的行为：系统先撤掉这个源的路径提交一次，再提交同一个模式，再失败就让这个源留在没有路径的状态。开发板实测（新入口，Pixio 接第一个口、Linkr 接第二个口）：没有 `active 0` 的第二次调用，系统把拓扑换成另一张允许的拓扑重试。一轮 8 次提交：复制（2 条路径）、扩展（2 条路径，两条都 `update 1`）、只用目标 0（1 条）、只用目标 1（1 条），前三次本体失败、每条路径报 `status 0xd`，第四次成功、报 `status 0xe`；成功那一次的拓扑里没有目标 0，目标 0 没有源，1.1 s 后恢复按拔掉读 5 s 开始，接回之后系统再按保存的配置提交，又从复制开始重复 | 代码：`RkgDispCommitHwCheck`、`RkgDispCommitArmRecover`（`driver/dispout_vidpn.c`）、`RkgDispHpdRecoverPort`（`driver/dispout_hpd.c`）。系统一侧：`VIDPN_MGR::SetTimingsFromVidPn` 的调用者里有 `DmmDisableAllFailurePathsOnAdapter`（失败后清掉所有失败路径），它在这条路上是否被调没有查到；实测见本行 | 测试开关 `DispTestCommitFail` 的 bit0（第一个口）与 bit1（第二个口）：失败那一次的聚合行（`status 0xd`、`commit 0xc01e…`）之后没有 `active 0` 的第二次调用，而是路径数与目标不同的下一次 `set timings:`；失败的口仍被请求时，每轮都以一条不含它的成功提交结束，随后是 `disp.hpd: port <n>: target <n> still has no source … reads as unplugged`，或者 `has source <s> again … no recovery`；画面最后是否回到提交前的模式 |

## 路径的 Active 位与显示器电源

系统挂上 `DxgkDdiSetTimingsFromVidPn` 之后，关闭与打开显示器不再送子设备电源请求（`DxgkDdiSetPowerState`），改为送一次时序提交，每条路径的 `Input.Active` 为 0 或 1。开发板实测：

- 关显示器：`set timings: 2 path(s); [0] target 1 update 0 active 0 …; [1] target 0 update 0 active 0 …`，随后系统把两个源设为不可见并关掉垂直同步中断。
- 开显示器：同样两条路径，`active 1`，随后系统打开垂直同步中断。
- 两次调用前后都没有子设备电源请求。开关 `SetTimings` 写 0（系统走 `DxgkDdiCommitVidPn`）时，同一操作送的是子设备 D3 与 D0。

`Active` 的含义是“主机应向目标输出信号” `[SDK: d3dkmddi.h:9178]`。入口在提交本体与输出回填做完之后，对每条路径调用纯函数 `RkgDispCalcSetTimingPower`，决定要不要提显示器电源请求：两个 HDMI 目标走[显示器电源](../../monitors/monitor-power/README.md)（`DSP-MON-MPWR`）的共用入口 `RkgDispPortPowerRequest`，目标 2 走 `RkgDispDpPowerRequest`：

| 路径 | 口的状态（`PortPowerOff`） | 处置 |
|---|---|---|
| 提交失败，或色彩空间不支持 | 任意 | 不提请求。记录已退回提交前，电源状态不动 |
| 更新类型 3（移除） | 任意 | 不提请求。这是拓扑变化，目标离开拓扑由提交本体处置 |
| `Active` 0 | 开着 | 提“关” |
| `Active` 0 | 记着关 | 不提请求 |
| `Active` 1 | 记着关 | 提“开” |
| `Active` 1 | 开着 | 不提请求 |

- 按口的状态对账，不只按 `Active` 的变化判：同一个请求重复到达时口的状态已经相符，不再走一遍序列；上一次没做成，或子设备电源请求在这中间改过口的状态时，下一次提交把它对回来。日志里这种情形标 `(active unchanged, the port state did not match)`。
- 被移除的路径不关口。开发板实测停设备与目标 0 离开拓扑送的是 `update 3 active 0`；把它当成关显示器，这两条路上会多出一遍关口序列，停设备随后的写回还要先重新锁定 PHY0。口在关着的时候路径被移除，口留在关着，直到这个目标再有一条 `Active` 为 1 的路径。
- 第一个口的门槛为 0（`Port0PowerOff` 或 `FirstPortModeset` 写 0）时口的状态不会变，只在 `Active` 变化时提一次请求，共用入口写一行只记录的日志。恢复接管留下待重试时，`Active` 为 1 的提交仍然提“开”，由共用入口放行重做。
- 放在提交本体之后的原因。关：本体在口还开着时处理这次提交，记录与硬件一致之后再关。开：本体在口关着时只记录（模式没变时一笔不写，日志是 `… both unchanged …: no register written`；模式变了时记下新模式），随后的唤醒步骤按记录重做点亮、窗口与扫描地址，不受“模式没变就不写寄存器”的影响。第一个口的唤醒经换模式六步，结尾是 `disp.mode: port 0 commit: … applied (…)`。
- 输出里的 `ConnectionStatus` 只在第一个口唤醒失败时改：两次尝试都失败并已关输出时改报 `0xD`，并把该目标的"最后给出的链路状态"记录同步成 `0xD` 与本路径这次用的编号（见[输出回填](#输出回填)）。第二个口唤醒失败时保持回填的值不变、按断开上报，与子设备电源请求唤醒失败时相同。
- `Tgt[].SetTimingActive` 仍是聚合日志行用的记录，提交失败时随其余记录退回。判 `Active` 有没有变化用另一份 `PowerTimingActive[]`：只在路径被收下且未移除时更新，三个目标启动时都为 1。它记的是请求电平，不是硬件是否已点亮；目标 2 开机未点亮由 `DpAppliedValid` = 0 对账，`Active` 1 的第一次时序提交仍会按电平提"开"。目标 2 在 `PowerTimingActive[2]` 为 0 或 UID 2 在 D1/D2/D3 时的 commit 只记录待恢复模式，不重新点亮，见[显示目标接入](../../../usbc-dp/output/target/design.md#DPA-OUT-TGT-CHILD%20子设备与连接状态)。
- 本入口在 PASSIVE `[SDK: d3dkmddi.h:9236]`，调用共用入口时不持 `Disp->Lock`。关口与唤醒的步骤、并发规则与日志行见[显示器电源的设计](../../monitors/monitor-power/design.md)的“调用方的流程”。

## 输出回填

每条路径的输入字段原样保留，只写输出字段。规则来自对 dxgkrnl 的反汇编，见[时序提交的两个 DDI](../../../external/dxgkrnl/vidpn-modes.md#时序提交的两个%20DDI)。

| 输出 | 取值 |
|---|---|
| `VidPnTargetId`、`OutputWireColorSpace`、`SelectedWireFormat`、`InputFlags` | 与输入逐字相同（入口不写这四个） |
| `OutputFlags` | 0（只允许 `RecheckMPO`，本驱动不要求重查 MPO） |
| `TargetState.TargetId` | 该路径的目标号 |
| `TargetState.ConnectionChangeId` | 没挂连接变化接口：非零常量 `1`，同一会话不变。挂着：该目标"最后给出的链路状态"与本次相同就抄那一条的编号，否则用队列的同一个计数器取一个新编号并记进记录 |
| `TargetState.ConnectionStatus` | 正常成功与路径移除（`VidPnPathUpdates` = 3）报 `0xE`；色彩空间不支持报 `0xD`；提交本体失败时，请求的模式没有生效的路径报 `0xD`，没有变化（更新类型 0）且目标不在失败的口里的路径仍报 `0xE`，本体没有给出失败的口时未移除的路径都报 `0xD`（纯函数 `RkgDispCalcSetTimingPathOk`） |
| `TargetState` 保留位、`DiagnosticInfo` 的保留字节 | 0 |
| `GlitchCause`、`GlitchEffect`、`GlitchDuration` | 都填 `NONE`（`0xFF`），即 `DiagnosticInfo` = `0x00FFFFFF` |

- 正常成功必须报 `0xE`：单路径、活动时报 `0xD` 会让系统把这条路径改成不活动后再调一次新接口。路径被移除时只能报 `0xE`。
- 编号：链路配置类的状态**不入队**，只借用队列的编号（同一个 64 位计数器，与显示器类共用；取新号时不改动队列的条目）。规则与理由见[连接变化的设计](../../monitors/connector-change/design.md#设置时序的目标状态)：系统读到整体结果的 `ConnectionStatusChanges` 为 1 也不会来取队列，置 1 只会在驱动同时报 `0xD` 时多一次链路动作，因此这一位恒 0、链路状态不放进队列。接口没挂时编号回到常量 `1`，这一整段与引入连接变化之前逐项相同。
- 编号只在一条路径的输出状态定下来之后取：先按纯函数逐条定出全部路径的 `ConnectionStatus`，再进一次 `CchgLock` 批量取号与记记录（锁内只调纯函数，不写日志、不调系统回调、不取 `Disp->Lock`），最后逐条写 `TargetState`。
- 输出回填之后还有两处会把某条路径的 `ConnectionStatus` 改成 `0xD`：第一个口唤醒两次都失败，与第一个口仍未点亮。这两处改完之后把该目标的"最后给出的链路状态"记录同步成实际给出的值与本路径这次用的编号，否则记录与系统看到的不一致，下一次同一路径抄到的号也会错。
- `RecheckMPO` 与三个 Glitch 字段不改变本映像的处理；后者只进诊断事件；没有异常时如实填 `NONE`。
- 参数错回 `STATUS_INVALID_PARAMETER`，不写输出（系统自己处理失败）。参数错指路径数组为空、路径数超过已报告的目标数、目标号不是已报告的目标、同一目标两条路径、更新类型/活动位越界、线路格式不合格与未定义的输出色彩空间。
- 已定义但本驱动不支持的输出色彩空间（`RESERVED` 与 30～33）不是参数错：该路径报 `0xD` 并写日志，整次调用仍返回成功；其余路径仍然提交。被移除的路径与没有选线路格式的路径上系统没有填的色彩空间不在此列，按“系统没有填的字段”沿用当前的值。

## 按目标记录

提交成功后，入口把每条路径的线路格式与输出色彩空间写进该目标的记录（`Disp->Tgt[t].SetTiming*`）：更新类型、活动位、线路编码（`RKG_DISP_WIRE_*`）、位深（8/10/12）与输出色彩空间。

- `SetTimingValid` = 1 表示这条路径被收下并已生效；路径被移除或色彩空间不支持时为 0，但保留原请求的其余字段。
- 提交失败时不写：提交本体已把记录退回提交前，保留旧值。
- 这些记录供后续按目标设置 YCbCr 输出与内容类型时读取；本步不写硬件的线路格式。

## 输出色彩空间的切换

提交本体成功之后，入口对每条未移除、未被判为色彩空间不支持的路径比较提交前记录的 `Tgt[].SetTimingColorSpace` 与本次的 `Out[].ColorSpace`：

- 开（新的是 12，旧记录不是生效的 12）：在 `Disp->Lock` 下调 `RkgDispModeHdrSwitch`，按目标记录重写 AVI（带 BT.2020 色度）并用该源待写槽里的元数据（序号 0 时用缺省帧）开信息帧。
- 关（旧记录是生效的 12，新的回到 0）：同一个入口重写 AVI（C 与 EC 回到 0）并停信息帧。
- 端口没点亮时记录已生效、硬件留给下一次点亮（点亮路径按同一份记录带色度并发帧）；日志写 `deferred to the next lightup`。
- 显示器关着时（`PortPowerOff` 非 0）同样只记录：第一个口的 PHY0 在复位里、没有像素时钟，第二个口已撤回。唤醒的换模式或点亮按记录带色度并发帧；日志写 `deferred to the wake-up (the display is off)`。判定见 [HDR10 信令的设计](../../hdr/hdr10-signaling/design.md)的"输出色彩空间的切换与重发"。
- 旧记录是 12 但 `SetTimingValid` = 0（被拓扑拒绝或路径被移除）时不算"开着"，下一次 12 仍按开处理。

`Copy` 的来源：入口按功能 VidPn 的拓扑算（一个源接两个以上目标时这几个目标都置 1，含目标 2，`RkgDispSetTimingCopyMask`）；取不到拓扑时按提交前记录的目标位图（`Src[].TargetMask` 在已报告的目标里有两位以上就是复制）。`FirstPortModeset` 取显示上下文的开关值。两条门槛只拦 12，`G22_P709` 不受影响。

## 内容类型

系统经 `DxgkDdiSetTargetContentType` 给出目标与内容类型，本驱动把它写进 AVI 信息帧的 IT 内容位与 CN 字节。

- 系统值的取值与映射：`D3DKMDT_VPPC_GRAPHICS`（1）→ 图形，`D3DKMDT_VPPC_VIDEO`（2）→ 影院；`UNINITIALIZED`（0）、`NOTSPECIFIED`（255）与其它值按图形。SDK 的这个枚举只有 `UNINITIALIZED`、`GRAPHICS`、`VIDEO`、`NOTSPECIFIED` 四个取值 `[SDK: d3dkmdt.h:1082-1095]`，照片与游戏两档在本接口下收不到，但 AVI 的映射与单测覆盖四档。
- AVI 分两处写：ITC 在数据字节 3（缓冲下标 6）的 bit7，与量化范围 Q 的 `[3:2]` 同一字节；CN 是 2 位，在数据字节 5（缓冲下标 8）的 `[5:4]`，字节为 `0x00`、`0x10`、`0x20`、`0x30`（图形 00、照片 01、影院 10、游戏 11）`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/hdmi.c:156-167]`。没有收到过请求时两处都写 0，帧与改动前逐字节相同。
- 只在第二个口与 `FirstPortModeset` 非 0 的第一个口发：第一个口缺省由固件写 AVI，驱动不访问。复制模式不禁内容类型（复制只影响线路编码，AVI 仍由本驱动写）。
- 请求先记进 `Disp->Tgt[t].ContentType`，本口由驱动写 AVI 时另置 `ContentValid`；再按本口最后一次写成的 AVI 参数（`Disp->InfoFrame.AviLast[Port]`）只重写五个字与 `AVI_TX_EN`。本口未写成过 AVI、控制器时钟没全开或访问被拒时不改已生效的记录（`Disp->Output.Wire.Port[Port].ContentItc`/`ContentCn` 保持旧值），下一次写 AVI 的路径（换模式、线路格式切换、EDID 读后的补写）按请求重试。
- 入口一律回 `STATUS_SUCCESS`（目标号越界回 `STATUS_INVALID_PARAMETER` 并写原因），因为这项请求只改变 AVI 的声明，不影响出图。

## 拒绝理由的计数与结果码分工

`RkgDispCalcSetTimingPaths` 每次调用仅返回一条拒绝理由。调用方以“结果码 + 字段”为键，用一个位图记录已写过的键，并为每个键计数；同一原因仅在第一次写出完整原因，其后仅累加计数。

- `color-unsupported`（9）不是参数错：调用方把该路径报告为不支持，不使整次提交失败。
- 其余失败结果码是参数错：调用方使整次提交失败，由 DDI 返回失败。
- 纯函数只返回第一条拒绝。遇到 `color-unsupported` 时入口把其余路径（最多一条）逐条再校验一遍，并核对是否与这条路径同目标；两条路径的色彩空间都不支持时两条都报，整次调用仍成功。
- 计数存在 `Disp->SetTiming.SetTimingRejectCount`，已写位图存在 `Disp->SetTiming.SetTimingRejectSeen`；`Disp->SetTiming.SetTimingCalls` 是调用次数。这三项只用于日志去重与诊断。
