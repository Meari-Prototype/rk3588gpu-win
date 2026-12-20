# 时序提交新接口的接口参考

- 文档号：`DSP-TOP-STIM`。

本文件写新接口的入口、路径校验纯函数的接口、结构、结果码与字段码。

## DDI 入口

```
NTSTATUS APIENTRY RkgDispSetTimingsFromVidPn(IN_CONST_HANDLE hAdapter,
                                             IN_OUT_PDXGKARG_SETTIMINGSFROMVIDPN pSetTimings);
```

- 开关 `Parameters\SetTimings` 的取值非 0（缺省 1）时挂在 DDI 表的 `DxgkDdiSetTimingsFromVidPn`；注册表写 0 时槽位为 `NULL`。
- 输入是 `DXGKARG_SETTIMINGSFROMVIDPN`：功能 VidPn、`SetFlags`（保留，本驱动不读）、结果标志与 `PathCount` 条 `DXGK_SET_TIMING_PATH_INFO`。
- 行为：先按 `RkgDispTargetValid` 计算已报告的目标位图（`Reported`）。路径数超过 3（`RKG_DISP_TGT_COUNT`）或路径数组为空时不抄路径，以空输入调 `RkgDispCalcSetTimingPaths` 取结果码（`path-count` 或 `bad-arg`）后回参数错；否则按每条路径填 `RKG_DISP_SET_TIMING_IN` 并以同一个位图调 `RkgDispCalcSetTimingPaths`；纯函数通过之后，目标 2 的路径再按功能 VidPn 里钉住的目标模式核对线路格式（`RkgDispSetTimingDpWireOk`，内部调 `RkgDispCalcDpWireFormat`）；再以 `AffectedVidPnSourceId = D3DDDI_ID_ALL` 调 `RkgDispCommitVidPnBody`（旧入口的本体）；最后回填每条路径的输出并写一行 `disp.mode: set timings:`。
- 返回：全部合格（含色彩空间不支持）回 `STATUS_SUCCESS`；参数错回 `STATUS_INVALID_PARAMETER`；提交本体设不上请求的模式时也回 `STATUS_SUCCESS`，由该路径的 `ConnectionStatus` = `0xD` 说明（提交本体已回退到提交前的记录）。
- `pResultsFlags` 非空时把 `ConnectionStatusChanges` 清 0，接口挂着与没挂都一样：链路状态只体现在每条路径的 `TargetState` 里、不入队，这一位是 1 时系统反而会为单路径再调一次设置时序。指针为 `NULL` 时不写。
- 输出字段按 [design.md](design.md#输出回填) 的规则填：前四个输入字段不动，`OutputFlags` 为 0，`TargetState` 的 `ConnectionChangeId` 在接口没挂时是非零常量、挂着时按队列的编号规则取（同一目标状态相同抄编号、不同取新号，恒非零），`ConnectionStatus` 为 `0xE` 或 `0xD`，三个 Glitch 字段为 `NONE`（`0xFF`）、保留字节为 0。

## 内容类型入口

```
NTSTATUS APIENTRY RkgDispSetTargetContentType(IN_CONST_HANDLE hAdapter,
                                              IN_CONST_PDXGKARG_SETTARGETCONTENTTYPE pSetTargetContentTypeArg);
```

- 不新增开关：显示 DDI 已挂时挂在 DDI 表的 `DxgkDdiSetTargetContentType`（第 24 个显示 DDI）。显示 DDI 没挂或 `GpuDisplay` = 0 时槽位为 `NULL`。
- 输入是 `DXGKARG_SETTARGETCONTENTTYPE`：`TargetId` 与 `ContentType`（`D3DKMDT_VIDPN_PRESENT_PATH_CONTENT`：0 未初始化、1 图形、2 视频、255 未指定）`[SDK: d3dkmdt.h:1082-1095]`。这个枚举只有这四个取值，照片与游戏两档收不到。
- 映射：[design.md](design.md#内容类型)。图形 → `RKG_DISP_CONTENT_GRAPHICS`（ITC = 1、CN 字节 `0x00`），视频 → `RKG_DISP_CONTENT_CINEMA`（`0x20`），未初始化、未指定与其它值 → 图形。
- 行为：把内容类型记进 `Disp->Tgt[t]`，只在第二个口与 `FirstPortModeset` 非 0 的第一个口按本口最后一次写成的 AVI 参数重写 AVI（数据字节 3 的 ITC 与数据字节 5 的 CN 字节）。写不成时不改已生效的记录，下一次写 AVI 的路径重试。
- 返回：目标号不小于 3 或不是报告了的目标（`RkgDispTargetValid`）时回 `STATUS_INVALID_PARAMETER`；其余回 `STATUS_SUCCESS`（没有显示上下文时也返回成功，日志写原因）。目标 2（DP）收下并记录，不发 AVI。
- 每次调用写一行 `disp.vidpn: target content:`，见[日志行](#日志行)。

## 纯函数

```
uint32_t RkgDispCalcSetTimingPaths(const RKG_DISP_SET_TIMING_IN *In, uint32_t Count,
                                   RKG_DISP_SET_TIMING_OUT *Out, uint32_t Max, uint32_t Reported,
                                   const uint32_t *CurEncoding, const uint32_t *CurBits,
                                   RKG_DISP_SET_TIMING_REJECT *Reject);
```

- `In` 是 `Count` 条路径的数组，按原顺序处理。
- `Out` 有 `Max` 项容量，至少要有 `Count` 项；成功时按原顺序写 `Count` 项。失败时 `Out` 仅写入已通过校验的路径；路径级拒绝时有效项为前 `Path` 项，其余项未定义。整次调用的问题（`Path = 0xFFFFFFFF`）不写 `Out`。
- `Reported` 是已向系统报告的目标位图（bit n = 目标 n，只取 `RKG_DISP_TGT_MASK_ALL` 以内的位）：`Count` 超过其中置位的个数回 `path-count`，目标号不小于 3 或不在位图里回 `target`。
- `CurEncoding` 与 `CurBits` 是各目标当前的线路编码与位深（各 `RKG_DISP_TGT_COUNT` 项，下标是目标号，含目标 2；可为 `NULL`，按各目标都没有记录处理）。`WireFormat` 合计 0 位的路径按该目标的这两项沿用（编码不是 `RKG_DISP_WIRE_*` 四个取值或位深不是 8/10/12 时按 RGB 8 位）。
- `In[].CurColorSpace` 是该目标当前生效的输出色彩空间（没有生效的记录时为 0；不是 0 或 12 时按 0）。被移除的路径（`Update` = 3）上本驱动不接受的色彩空间、没有选线路格式的路径上的 `RESERVED`（4）沿用它，不返回 `color` 或 `color-unsupported`。被移除的路径上不合格的线路格式同样沿用 `CurEncoding` 与 `CurBits`，不返回 `wire`；`ColorSpace` = 12 在被移除的路径上不做拓扑判定。
- `Out[].Kept` 是位图：`RKG_DISP_SET_TIMING_KEPT_WIRE`（`0x1`）表示线路编码与位深沿用了当前的值，`RKG_DISP_SET_TIMING_KEPT_COLOR`（`0x2`）表示输出色彩空间沿用了当前的值。
- `In[].Copy` = 1（复制模式）或 `In[].Target` = 0 且 `In[].FirstPortModeset` = 0 时，`ColorSpace` = 12 返回 `RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED`（字段 `color`、原值 12）；其它色彩空间不受这两项影响。
- `Reject` 可为 `NULL`。每次调用先把它清成“没有拒绝”（`Path = 0xFFFFFFFF`、`Field = none`、`Value = 0`）；拒绝时写第一条不合格路径的序号、字段与原值。
- 返回 `RKG_DISP_SET_TIMING_OK`（0）表示全部合格，其它值见下文。不读写任何状态，可在任意 IRQL 调用。

## 输入与输出结构

| 结构 | 字段 | 含义 |
|---|---|---|
| `RKG_DISP_SET_TIMING_IN` | `Target` | `VidPnTargetId` |
| | `Update` | `Input.VidPnPathUpdates` |
| | `Active` | `Input.Active` |
| | `WireFormat` | `SelectedWireFormat.Value` |
| | `ColorSpace` | `OutputWireColorSpace` |
| | `Copy` | 1 = 本目标的源同时接两个以上目标（复制模式，含目标 2），由入口按功能 VidPn 的拓扑算 |
| | `FirstPortModeset` | 显示上下文的同名开关原值（0 = 第一个口归固件） |
| `RKG_DISP_SET_TIMING_OUT` | `Target`、`Update`、`Active` | 原值 |
| | `Encoding` | `RKG_DISP_WIRE_*` |
| | `Bits` | 8、10 或 12 |
| | `ColorSpace` | 原值 |
| `RKG_DISP_SET_TIMING_REJECT` | `Path` | 路径序号；`0xFFFFFFFF` 表示整次调用（路径数、指针与容量问题）；单条路径的拒绝写该路径的序号 |
| | `Field` | `RKG_DISP_SET_TIMING_FIELD_*` |
| | `Value` | 该字段的原值 |

## 目标号的范围

| 位置 | 上限 | 目标 2（DP）的结果 |
|---|---|---|
| 入口 `RkgDispSetTimingsFromVidPn` 的路径数 | `RKG_DISP_TGT_COUNT`（3） | 路径数 3 正常抄进来 |
| `RkgDispCalcSetTimingPaths` 的路径数与目标号 | 已报告的目标位图 `Reported`（入口按 `RkgDispTargetValid` 算） | `DpPort` = 1（`0x7`）：三条路径与目标 2 收下；`DpPort` = 0（`0x3`）：路径数 3 回 `path-count`，目标号 2 回 `target`（字段 `target`、原值 2），整次调用回 `STATUS_INVALID_PARAMETER` |
| `RkgDispCalcSetTimingKeepCurrent`（沿用当前编码） | `RKG_DISP_TGT_COUNT` | 目标 2 沿用自己的记录（`Tgt[2].SetTimingEncoding`、`SetTimingBits`） |
| `RkgDispCalcSetTimingRecord`（目标记录） | `RKG_DISP_TGT_COUNT` 与调用方给的容量 | 目标 2 写 `Rec[2]`，两个 HDMI 目标的记录不动 |
| 目标 2 的线路格式核对 `RkgDispSetTimingDpWireOk` | 纯函数通过之后执行 | 系统选的编码与位深不在这条模式报出的位里时回 `wire` |
| 路径的 `Active` 位交显示器电源（电源循环） | 只处理两个 HDMI 口（`RkgDispCalcTgtIsHdmiPort`） | 目标 2 跳过 |
| `RkgDispSetTargetContentType` | `RKG_DISP_TGT_COUNT` 且 `RkgDispTargetValid` | 收下并记录，不发 AVI |
| `RkgDispGetScanLine` | `RKG_DISP_TGT_COUNT` 且已报告（`RkgDispCalcScanTarget`） | 读 VP0；VP0 没有生效的模式时回 `STATUS_DEVICE_NOT_READY` |

- 系统按驱动报告的子设备号给 `VidPnTargetId`，路径数由功能 VidPn 定 `[SDK: shared/d3dkmddi.h:9156-9158、9221-9228]`。开关 `DpPort` = 1（缺省）时驱动报告三个子设备，系统会送来含目标 2 的路径；`DpPort` = 0 时不会。
- 开发板实测（`DpPort` = 1、`SetTimings` = 1，Pixio 经 USB-C 接上）系统送来三种含目标 2 的请求：`[0] target 1 update 0 active 1 rgb 8-bit cs 0` + `[1] target 2 update 1 active 1`；`[0] target 2 update 1 active 1` + `[1] target 1 update 1 active 1`；`[0] target 2 update 1 active 1`。目标号按已报告的位图判之后三种都收下（单元测试 `D100 set timing paths: target 2 (dp)`）。

## 系统给的取值

依据 WDK 10.0.26100.6584 与 SDK 10.0.26100.1 的 `shared` 头文件（`test/compile-kernel-one.ps1` 编译用的同一份）。

`DXGK_SET_TIMING_PATH_INFO` 的字段与本驱动的处理 `[SDK: shared/d3dkmddi.h:9156-9219]`：

| 字段 | 头文件行 | 本驱动 |
|---|---|---|
| `VidPnTargetId` | 9158 | 见[目标号的范围](#目标号的范围) |
| `OutputWireColorSpace`（与旧的 `OutputColorSpace` 同一联合） | 9160-9169 | 0、12 接受；4 与 30～33 回 `color-unsupported`；其余参数错；被移除的路径沿用 |
| `SelectedWireFormat` | 9171 | 五组合计恰一位时解码；见下表 |
| `Input.VidPnPathUpdates`（2 位） | 9177 | 0～3 |
| `Input.Active` | 9178 | 两个 HDMI 口交显示器电源；目标 2 不交 |
| `Input.IgnoreConnectivity` | 9179 | 任一路径为 1 时按 `D3DKMDT_MCC_IGNORE` 提交 |
| `Input.PreserveInherited` | 9180 | 不读 |
| `Input.SyncLockGroup`、`Input.SyncLockStyle` | 9183-9184 | 不读 |
| `Output.RecheckMPO` | 9200 | 写 0 |
| `TargetState`（`DXGK_CONNECTION_CHANGE`） | 9206；结构 9012-9033 | `ConnectionChangeId` 与 `ConnectionStatus` |
| `GlitchCause`、`GlitchEffect`、`GlitchDuration` | 9211-9216 | 都写 `0xFF`，保留字节 0 |

`D3DDDI_OUTPUT_WIRE_COLOR_SPACE_TYPE` 的全部取值 `[SDK: shared/d3dukmdt.h:974-999]`：

| 名称 | 值 | 本驱动 |
|---|---|---|
| `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G22_P709` | 0 | 接受 |
| `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_RESERVED` | 4 | `color-unsupported`（没有选线路格式或被移除时沿用） |
| `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G2084_P2020` | 12 | 接受，另过两条拓扑门槛 |
| `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G22_P709_WCG` | 30 | `color-unsupported` |
| `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G22_P2020` | 31 | `color-unsupported` |
| `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G2084_P2020_HDR10PLUS` | 32 | `color-unsupported` |
| `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G2084_P2020_DVLL` | 33 | `color-unsupported` |

- 头文件对 31～33 的注释："OS only intend to use … in future, for now graphics drivers should not expect it."
- 0 与 4 与 `D3DDDI_COLOR_SPACE_TYPE` 同值，是为 WDDM 2.2 驱动保留的；新值从 30 起，避免与它混淆（同一段注释）。

`D3DKMDT_WIRE_FORMAT_AND_PREFERENCE` 的位 `[SDK: shared/d3dkmdt.h:593-607]`：

| 字段 | 位 | 组内的位深位 |
|---|---|---|
| `Preference`（`D3DKMDT_MODE_PREFERENCE`：0 未初始化、1 首选、2 非首选 `[SDK: shared/d3dkmdt.h:501-507]`） | `[1:0]` | 无 |
| `Rgb` | `[7:2]` | 每组 6 位，取值相同：`D3DKMDT_BITS_PER_COMPONENT_06` `0x01`、`_08` `0x02`、`_10` `0x04`、`_12` `0x08`、`_14` `0x10`、`_16` `0x20` `[SDK: shared/d3dkmdt.h:570-575]` |
| `YCbCr444` | `[13:8]` | 同上 |
| `YCbCr422` | `[19:14]` | 同上 |
| `YCbCr420` | `[25:20]` | 同上 |
| `Intensity` | `[31:26]` | 同上 |

- 头文件对时序设置的约定 `[SDK: shared/d3dkmdt.h:586-591]`："In the DXGK_SET_TIMING_PATH_INFO structure the Preference field is unused so should be ignored by the driver and will be set to zero by the OS … only one bit across the five fields will be set."
- 纯函数的位深规则：RGB、4:4:4、4:2:0 收 8、10 位，4:2:2 收 8、10、12 位，`Intensity` 与 6、14、16 位回 `wire`。目标 2 向系统报告的位只有 8 位与 10 位（`RkgDispCalcDpWireFormat`），是纯函数规则的子集；系统选的位深不在目标 2 这条模式报出的位里时由 `RkgDispSetTimingDpWireOk` 拒绝。显示器在 EDID 1.4 里声明 6 位色深时目标 2 仍按 8 位报（位深上限不低于 8），所以那张表不会因此整表为空，系统选 8 位也被接受；6 位本身不在报告的位里。

`DXGK_PATH_UPDATE` `[SDK: shared/d3dkmddi.h:9102-9108]`：`UNMODIFIED` 0、`ADDED` 1、`MODIFIED` 2、`REMOVED` 3。

`DXGK_CONNECTION_STATUS` `[SDK: shared/d3dkmddi.h:8961-8976]`：`ConnectionStatusUninitialized` 0、`TargetStatusDisconnected` 4、`TargetStatusConnected` 5、`TargetStatusJoined` 6、`MonitorStatusDisconnected` 8、`MonitorStatusUnknown` 9、`MonitorStatusConnected` 10、`LinkConfigurationStarted` 12、`LinkConfigurationFailed` 13（`0xD`）、`LinkConfigurationSucceeded` 14（`0xE`）。

## 线路编码

| 常量 | 值 | 含义 |
|---|---|---|
| `RKG_DISP_WIRE_RGB` | 0 | RGB |
| `RKG_DISP_WIRE_YUV422` | 1 | YCbCr 4:2:2 |
| `RKG_DISP_WIRE_YUV444` | 2 | YCbCr 4:4:4 |
| `RKG_DISP_WIRE_YUV420` | 3 | YCbCr 4:2:0 |

取值与 HDMI 的 GRF 编码字段相同，写视频端口时直接使用。

## 结果码

| 码 | 值 | 含义 |
|---|---|---|
| `RKG_DISP_SET_TIMING_OK` | 0 | 全部合格 |
| `RKG_DISP_SET_TIMING_BAD_ARG` | 1 | 输入指针为空、输出指针为空、输出容量不够；字段码区分这三种原因 |
| `RKG_DISP_SET_TIMING_PATH_COUNT` | 2 | 路径数超过已报告的目标数（至多 3，见[目标号的范围](#目标号的范围)） |
| `RKG_DISP_SET_TIMING_TARGET` | 3 | 目标号不小于 3，或不是已报告的目标（`DpPort` = 0 时的目标 2） |
| `RKG_DISP_SET_TIMING_DUP_TARGET` | 4 | 同一目标两条路径 |
| `RKG_DISP_SET_TIMING_UPDATE` | 5 | 更新类型不是 0～3 |
| `RKG_DISP_SET_TIMING_ACTIVE` | 6 | 活动位不是 0/1 |
| `RKG_DISP_SET_TIMING_WIRE` | 7 | 线路格式不合格（合计两位以上，或编码是 `Intensity`、位深不是 8/10/12）；合计 0 位不是本码，按“没有选编码”沿用当前编码 |
| `RKG_DISP_SET_TIMING_COLOR` | 8 | 输出色彩空间未定义（参数错） |
| `RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED` | 9 | 输出色彩空间已定义但本驱动不支持；不是参数错 |

## 字段码

| 码 | 值 | 名称 |
|---|---|---|
| `RKG_DISP_SET_TIMING_FIELD_NONE` | 0 | `none` |
| `RKG_DISP_SET_TIMING_FIELD_COUNT` | 1 | `count` |
| `RKG_DISP_SET_TIMING_FIELD_TARGET` | 2 | `target` |
| `RKG_DISP_SET_TIMING_FIELD_UPDATE` | 3 | `update` |
| `RKG_DISP_SET_TIMING_FIELD_ACTIVE` | 4 | `active` |
| `RKG_DISP_SET_TIMING_FIELD_WIRE` | 5 | `wire` |
| `RKG_DISP_SET_TIMING_FIELD_COLOR` | 6 | `color` |
| `RKG_DISP_SET_TIMING_FIELD_INPUT` | 7 | `input` |
| `RKG_DISP_SET_TIMING_FIELD_OUTPUT` | 8 | `output` |
| `RKG_DISP_SET_TIMING_FIELD_CAPACITY` | 9 | `capacity` |

## 名称函数

- `RkgDispCalcSetTimingName`：结果码的固定英文名（`ok`、`bad-arg`、`path-count`、`target`、`dup-target`、`update`、`active`、`wire`、`color`、`color-unsupported`）。不认识的值返回 `unknown`。
- `RkgDispCalcSetTimingFieldName`：字段码的固定英文名（`none`、`count`、`target`、`update`、`active`、`wire`、`color`、`input`、`output`、`capacity`）。不认识的值返回 `unknown`。
- `RkgDispCalcSetTimingWireName`：线路编码的固定英文名（`rgb`、`yuv422`、`yuv444`、`yuv420`）。不认识的值返回 `unknown`。

## 回填与挂接的判定（纯函数）

| 函数 | 作用 |
|---|---|
| `RkgDispCalcSetTimingLinkStatus(Update, Unsupported, CommitOk)` | 一条路径的 `ConnectionStatus`：更新类型 3 恒回 `0xE`；否则不支持或提交失败回 `0xD`，成功回 `0xE` |
| `RkgDispCalcCchgLinkId(Q, Target, Status)` | 一条路径的 `ConnectionChangeId`（连接变化接口挂着时）：该目标"最后给出的链路状态"与 `Status` 相同回那一条的编号，不同就取队列的下一个编号并记进记录。队列或目标号无效、`Status` 不在 `0xC`～`0xE` 之内回 0。链路状态不入队，队列的待取条目与计数不变；调用方持 `CchgLock` |
| `RkgDispCalcCchgLinkSet(Q, Target, Status, Id)` | 输出回填之后状态又改成 `0xD` 时同步该目标的链路记录（状态与这条路径这次用的编号）。编号为 0 或目标号无效时不动记录；调用方持 `CchgLock` |
| `RkgDispCalcSetTimingValid(Update, Unsupported)` | 目标记录是否生效：更新类型 3 或色彩空间不支持回 0，其余回 1 |
| `RkgDispCalcSetTimingHook(Switch)` | 开关的取值非 0 时回 1（挂新接口），0 时回 0（槽位为 `NULL`）。`DriverEntry` 传入的是 `RkgDispCalcDisplaySwitch(RKG_DISP_DEF_SET_TIMINGS, …)` 归一后的值 |
| `RkgDispCalcTargetContent(DdiContentType)` | 系统的内容类型原值 → 内容类型编号：2（视频）→ 影院，其余按图形 |
| `RkgDispCalcDdiContentName(DdiContentType)` | 系统值的英文名：`uninitialized`、`graphics`、`video`、`not specified`；其它值回 `unknown` |
| `RkgDispCalcContentName(ContentType)` | 内容类型编号的英文名：`graphics`、`photo`、`cinema`、`game`、`not set`、`unknown` |
| `RkgDispCalcContentApplies(Port, FirstPortModeset)` | 第二个口回 1；第一个口在 `FirstPortModeset` 非 0 时回 1；端口号越界回 0 |

## 常量

| 常量 | 值 | 含义 |
|---|---|---|
| `RKG_DISP_SET_TIMING_CS_G22_P709` | 0 | 输出色彩空间 `G22_P709` |
| `RKG_DISP_SET_TIMING_CS_G2084_P2020` | 12 | 输出色彩空间 `G2084_P2020` |

`D3DDDI_OUTPUT_WIRE_COLOR_SPACE_TYPE` 的 `RESERVED`（4）与 30～33 已定义但本驱动不支持，返回 `color-unsupported`；其它未定义的值按参数错返回 `color`。例外：被移除的路径上这些值都沿用当前的色彩空间，没有选线路格式的路径上 `RESERVED` 沿用当前的色彩空间。

内容类型编号（`driver/dispout_hdmiqp.h` 的 `RKG_DISP_CONTENT_*`，也是 AVI 的 CN 取值）：

| 常量 | 值 | AVI 写入 | 含义 |
|---|---|---|---|
| `RKG_DISP_CONTENT_GRAPHICS` | 0 | ITC 1、CN 字节 `0x00` | 图形 |
| `RKG_DISP_CONTENT_PHOTO` | 1 | ITC 1、CN 字节 `0x10` | 照片 |
| `RKG_DISP_CONTENT_CINEMA` | 2 | ITC 1、CN 字节 `0x20` | 影院 |
| `RKG_DISP_CONTENT_GAME` | 3 | ITC 1、CN 字节 `0x30` | 游戏 |
| `RKG_DISP_CONTENT_NONE` | 255 | ITC 0、CN 字节 `0x00` | 没有收到过请求 |

ITC 在数据字节 3 的 bit7（与量化范围 Q 的 `[3:2]` 同一字节），CN 字节在数据字节 5 的 `[5:4]`。

## 寄存器与注册表开关

本函数不读寄存器。开关 `Parameters\SetTimings`（`REG_DWORD`，缺省 1，常量 `RKG_DISP_DEF_SET_TIMINGS`）在 `DriverEntry` 读一次，决定挂不挂新接口；改后要重载驱动。

| 注册表 | 取值 | 行为 |
|---|---|---|
| 没写 | 1（来源 `default`） | 挂新接口 |
| 0 | 0（来源 `registry`） | 不挂，时序提交走 `DxgkDdiCommitVidPn` |
| 非 0 值 | 1（来源 `registry`） | 挂新接口 |
| 键打不开、类型不是 `REG_DWORD` 等读取失败 | 1（来源 `default`） | 写一行 `W`，挂新接口 |

读取与取值的两个函数（`driver/dispout_core.c`）：

```
ULONG RkgDispSetTimingsWantedAtLoad(PCUNICODE_STRING RegistryPath, PULONG FromRegistry);
ULONG RkgDispSetTimingsAtLoad(VOID);
```

- `RkgDispSetTimingsWantedAtLoad`：`DriverEntry` 调一次。返回开关的取值（0 或 1）并记下；`*FromRegistry` = 1 表示值写在注册表里。
- `RkgDispSetTimingsAtLoad`：返回记下的值，不读注册表，任意 IRQL。模式表、目标模式集、类型 19 的应答与 0xE03 的 `wire` 块经 `RkgDispVidpnSetTimings` 取它。

## 日志行

| 行 | 含义 |
|---|---|
| `disp.mode: set timings: <n> path(s); [i] target … status 0x… [id <n>] … -> status 0x… (commit 0x…)` | 每次调用一行：路径数、每条路径的目标/更新类型/活动位/编码/位深/色彩空间/回填状态、连接变化编号（`id <n>`，只在连接变化接口挂着、走到输出回填时写；接口没挂时这一行与引入连接变化之前逐字相同）、新接口的返回码与提交本体的返回码；没解码的路径（参数错等）写 `[i] target <t> update <u> active <a> wire 0x<SelectedWireFormat 原值> cs <OutputWireColorSpace 原值> status -`；路径数组未抄进来时（坏参数）只写序号 |
| `disp.mode: set timings: path <i> target <t> update <u> active <a>: no wire format selected (unchanged request), keeping the current encoding <编码> <位深>-bit (<n> so far)` | `WireFormat` 的五个编码组合计 0 位的路径（`Preference` 忽略，仅置 `Preference` 位同样算；更新类型未变的请求，例如停设备）按当前编码收下后写这一行说明；同一目标只写第一次，之后只计数。计数与"已写过"的记录在显示上下文新建时（GPU 设备启动）清零，重启设备后每个目标再写一次 |
| `disp.mode: set timings: path <i> target <t> update 3 active <a>: wire format 0x<值> not read (removed path), keeping the current encoding <编码> <位深>-bit (<n> so far)` | 被移除的路径上留着不合格的线路格式，按当前编码收下；与上一行共用同一目标的“只写第一次” |
| `disp.mode: set timings: path <i> target <t> update <u> active <a>: output color space 0x<值> not selected (<removed path\|no wire format selected>), keeping the current color space <0\|12> (<n> so far)` | 系统没有填输出色彩空间的路径（被移除的路径上本驱动不接受的值；没有选线路格式的路径上的 `RESERVED`）沿用当前的色彩空间后写这一行；原值与沿用的值相同时不写；同一目标只写第一次，之后只计数 |
| `disp.mode: set timings: path <i> target <t> port <t> field <字段> value 0x<值> -> <结果码>: request rejected (<n> so far)` | 路径级拒绝；同一（结果码，字段）只写第一次，之后只计数。`color-unsupported` 且原值是 12 时在 `rejected` 之后另写原因（`the source feeds both targets (clone mode)` 或 `the first port is owned by firmware (FirstPortModeset 0)`）。结果码是 `target` 时原因写作 `the target is not one of the reported targets (reported target mask 0x<位图>)`。目标 2 的线路格式按模式表判不合格时原因写作 `the format is not one the dp target reports for this mode` |
| `disp.mode: set timings: path <i> target 2 port 2: wire <rgb\|yuv444\|yuv422\|yuv420> <位深>-bit is not among the formats reported for the mode at <像素时钟> khz (vic <VIC>): rgb 0x<nn> yuv444 0x<nn> yuv422 0x<nn> yuv420 0x<nn>` | 目标 2（DP）的线路格式不在 target 2 的模式表为这条模式报出的位里（报出的只有 8 位与 10 位，系统选 12 位时必然不在其中）；写出系统选的编码与位深、这条模式的像素时钟与 VIC，以及重算得到的四位。每拒绝一次写一行；随后是上面那行路径级拒绝与参数错的聚合行。沿用当前编码的路径、被移除的路径与色彩空间不支持的路径不判，不写这一行 |
| `disp.mode: set timings: call field <字段> value 0x<值> -> <结果码>: request rejected (<n> so far)` | 整次调用的拒绝，去重口径同上。结果码是 `path-count` 时 `rejected` 之后另写 `: more paths than reported targets (reported target mask 0x<位图>)` |
| `disp.vidpn: set timings: target <t> output color space <旧> -> <新> (<G2084_P2020\|G22_P709>): <switched\|deferred to the next lightup\|deferred to the wake-up (the display is off)\|NOT switched>; avi … (colorimetry <0\|1>), drm infoframe … (pkt_en <0\|1>, seq <n>), wire <编码> <位深>-bit` | 提交本体成功之后，某目标的输出色彩空间在 0 与 12 之间变了时一行；端口没点亮或显示器关着时不写硬件，记录留给点亮或唤醒；动作与读回见 [HDR10 信令](../../hdr/hdr10-signaling/README.md) 的日志行表 |
| `disp.mode: set timings: <n> path(s) -> <结果码>: parameter error, no commit` | 参数错，未调提交本体 |
| `disp.mode: set timings: <n> path(s), path array <NULL\|present> -> <path-count\|bad-arg>: parameter error, no commit` | 路径数超过 3（`path-count`）或路径数组为空（`bad-arg`），路径没有抄进来，未调提交本体；同一次调用另有上一行"整次调用的拒绝"与聚合行 |
| `disp: Parameters\SetTimings 1 (<default\|registry>): DxgkDdiSetTimingsFromVidPn is hooked (timing commits reuse the CommitVidPn topology check and mode changes)` | 启动日志：开关的取值为 1 且显示 DDI 已挂，新接口已挂；括号里是来源 |
| `disp: Parameters\SetTimings 0 (registry): DxgkDdiSetTimingsFromVidPn is not hooked, timing commits use DxgkDdiCommitVidPn` | 启动日志：注册表把开关写成 0，新接口没挂 |
| `disp: Parameters\SetTimings read failed (0x…): using the default 1` | 开关读不出来，按缺省 1 处理 |
| `disp.vidpn: target content: target <t> content <原值> (<系统值名> -> <内容类型名>), avi itc <0/1> cn <0..3> (cn byte 0x<字节>): <结果>` | 每次 `DxgkDdiSetTargetContentType` 一行；`cn byte` 是数据字节 5 的 CN 字节（`0x00`/`0x10`/`0x20`/`0x30`），结果为空闲的三档之一：`avi rewritten`、`not sent (…)`、`avi not rewritten, kept for the next avi write (…)` |
| `disp.vidpn: target content: target <t> content <原值> (<系统值名>) -> the target is not one of the reported targets (PortMask 0x<位图>): request rejected (<n> so far)` | 目标号不小于 3 或不是报告了的目标；同一原因只写第一次，之后只计数 |
| `disp.vidpn: target content: target <t> content <原值> (<系统值名>) -> the display context is absent (GpuDisplay <值>): request rejected (<n> so far)` | 没有显示上下文；去重口径同上 |

内容类型的入口不写寄存器；AVI 的五个字与 `PKT_AVI_CONTENTS0`～`4`、`PKT_EN` 由 `dispout_hdmiqp.c` 按控制器配置的同一套守卫写。已生效的每口编码、位深、色彩空间与内容类型另见 `gpudiag disp` 的 `wire` 行（0xE03 出参末尾追加的 `RKG_DISP_WIRE_STATE`）。

坏参数与参数错时，聚合行的级别为 `W`；其中没解码的路径写目标、更新类型、活动位与线路格式、色彩空间的原值，状态写 `status -`（坏参数时路径数组未抄进来，只写序号），逐路径状态为 `0x0`（未填）。
