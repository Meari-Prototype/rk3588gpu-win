---
id: D9-LOAD-CAPS
title: 能力与格式表
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Caps.h
  - mesa:src/gallium/frontends/d3d10umd/common/ArchCaps.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9CapsR1.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Caps_test.cpp
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 能力与格式表

适配器级 DDI `pfnGetCaps` 按编进 DLL 的 panfrost v10（Mali-G610）静态能力数据回答 D3D9 运行时的能力查询：DDraw 能力、格式表、多重采样档、查询类型、`D3DCAPS9` 与 D3D3 旧式能力、Gamma。

## 职责

- 负责：`pfnGetCaps` 的全部应答。`D3DDDICAPS_TYPE` 的 51 个取值里，本项目回答 17 个（本文件的 15 个常量表类型，加多平面叠加的 47、49 两类），26 个视频类类型交给视频分流（见[视频类类型与视频格式](#视频类类型与视频格式)），其余 8 个类型未实现：7 个未知类型按类型记一次日志后返回 `E_NOTIMPL`，保留的类型 48 另写原因后返回 `E_NOTIMPL`。格式表按 panfrost v10 的支持裁剪；多重采样与各向异性按 panfrost 屏能力的公式与参数回答。
- 负责：格式表的运行时整表校验自查（违反时写原因），以及退回开关 `RK_UMD_D3D9_CAPS_R1`（逐组换回一份已在开发板上建成设备的旧应答）。
- 不负责：建设备，归[设备创建与函数表](../../../d3d9/device/create/README.md)（`D9-DEV-CREAT`）。能力查询发生在建设备之前。
- 不负责：纹理创建时的逐格式支持问答，归资源与分配（`D9-RES-ALLOC`）。
- 不负责：视频解码与视频处理的能力表内容与函数表的视频成员。视频类的类型分流、适配器层的视频状态读数与四种视频格式的格式表行在本文件（见[视频类类型与视频格式](#视频类类型与视频格式)），各组答案表由其余视频模块补；函数表的视频成员见[设备函数表](../../device/create/README.md)（解码 7 项、视频处理 6 项、DXVA-HD 7 项已有实现，扩展设备 3 项是桩）。D3D9 视频归[视频](../../../video/dxva2/README.md)（`VID-D9V`）。

## 查询发生在建设备之前

`pfnGetCaps` 在建设备之前执行，本项目每个设备才建一块屏，此时没有屏对象可查询。应答用的是编进 DLL 的 panfrost v10 静态能力数据：`pan_format.c` 按 `PAN_ARCH=10` 实例化的格式支持表，加上 panfrost 屏会报告的参数。开发板上 v10 屏的 `is_format_supported` 与 caps 报告的正是同一批表与同一批公式计算出的值。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 类型路由与应答 | `D9-LOAD-CAPS-ROUTE` | 51 个 `D3DDDICAPS_TYPE` 的路由：15 个常量表类型与多平面叠加的两类（47、49）分发到各应答，26 个视频类类型交给视频分流，其余 8 个未实现的类型（7 个未知类型按类型只记一次日志，保留的类型 48 另写原因）返回 `E_NOTIMPL`；出参大小校验；查询类型与 Gamma 的应答值；类型 45、46、50、51 的定长应答；退回开关按组换应答 | `D3D9Adapter.cpp` 的 `D3D9GetCaps`、`D3D9ValidateData`、`D3D9WordCapsQuery`、`D3D9CapsR1SwitchRead`、`D3D9VideoCapsQuery`、`D3D9VideoCapsAcquire`；`D3D9Caps.h` 的 `TypeInRange`、`TypeKnown`、`TypeLogSlot`、`QUERY_TYPES`、`GAMMA_CAPS`、`WordCapsAnswerOf`、`WordCapsFill`；`ArchCaps.h`；`D3D9Mpo.cpp` 的 `D3D9MpoCapsQuery`、`D3D9MpoGroupCapsQuery`；`D3D9VideoCaps.h`、`D3D9Video.h`；`D3D9CapsR1.h` |
| D3DCAPS9 与 D3D3、D3D7 旧式能力 | `D9-LOAD-CAPS-D3DC` | `GETD3D9CAPS` 的 `D3DCAPS9` 各字段；`GETD3D3CAPS` 的旧式全局能力与 `GETD3D7CAPS` 的扩展能力，都从 `D3DCAPS9` 投影 | `D3D9Adapter.cpp` 的 `D3D9FillCaps`、`D3D9FillLegacyCaps`；`D3D9Caps.h` 的 `MakeD3D7ExtendedCaps` |
| 格式表与裁剪 | `D9-LOAD-CAPS-FTAB` | WARP 口径的 46 行满配 `FORMATOP` 表与 `pipe_format` 映射；打开适配器时按 panfrost v10 支持裁剪，再在表尾接四种视频格式；按运行时的整表规则自查 | `D3D9Caps.h` 的 `Formats`、`TrimOperations`、`MakePanSupport`、`RuntimeFormatRule`；`D3D9VideoCaps.h` 的 `VideoFormats`、`VideoFormatOperations`；`D3D9Adapter.cpp` 的 `D3D9BuildFormatTable`、`D3D9PanSupport`；`D3D9Resource.cpp` 的 `D3D9FormatToPipe` |
| 多重采样与各向异性 | `D9-LOAD-CAPS-MSAA` | 每格式的采样数按 tile buffer 占用换算，与 WARP 信封取交集；`MaxAnisotropy` 与各向异性过滤位联动 | `D3D9Caps.h` 的 `PanTibSize`、`Pan10MaxMsaa`、`TrimMsTypes`、`Pan10AdapterMsTypes`、`ClampMaxAnisotropy`；`D3D9Adapter.cpp` 的 `D3D9FormatSupportsMultisample` |

## 回答哪些类型

`D3DDDICAPS_TYPE` 取值 1～51 [SDK: um/d3dumddi.h:2087-2145]。本文件常量表里的 15 个类型与类型值的对照在 `D3D9Caps.h`（纯逻辑，单测把 1～51 每个取值都输入一遍）；多平面叠加的两类由 `D3D9Mpo.cpp` 的单独分支回答，见[直接翻转、叠加与呈现时长](../../present/mpo/README.md)。回答的类型与应答内容：

| 类型值 | 类型 | 应答内容 |
|---|---|---|
| 1 | `D3DDDICAPS_DDRAW` | `DDRAW_CAPS`：`ZBLTS`、`BLTDEPTHFILL`，`Caps2` 的 `DYNAMICTEXTURES`；不报 `FLIPINTERVAL` 与 `FLIPNOVSYNC`（理由见[显示模式格式与 DDRAW 的应答](#显示模式格式与%20DDRAW%20的应答)） |
| 2 | `D3DDDICAPS_DDRAW_MODE_SPECIFIC` | `Head`（入参）原样回，其余全 0（没有叠加平面与颜色键） |
| 3/4 | `GETFORMATCOUNT` / `GETFORMATDATA` | 格式表，见[格式表按 panfrost 裁剪](#格式表按%20panfrost%20裁剪) |
| 5 | `GETMULTISAMPLEQUALITYLEVELS` | 每格式 1 档（在表里且采样位含该档时），见[多重采样与各向异性](#多重采样与各向异性) |
| 6/7 | `GETD3DQUERYCOUNT` / `GETD3DQUERYDATA` | `EVENT`、`OCCLUSION`、`TIMESTAMP`、`TIMESTAMPDISJOINT`、`TIMESTAMPFREQ` 五种，每项 4 字节的 `D3DDDIQUERYTYPE`（8～12） [SDK: um/d3dumddi.h:825-829] |
| 8 | `GETD3D3CAPS` | D3D3 旧式全局能力，从 `D3DCAPS9` 投影 |
| 11 | `GETD3D7CAPS` | D3D7 扩展能力 `D3DHAL_D3DEXTENDEDCAPS`（116 字节），从 `D3DCAPS9` 投影，见[类型 11 的应答](#类型%2011%20的应答) |
| 13 | `GETD3D9CAPS` | `D3DCAPS9`，见[多重采样与各向异性](#多重采样与各向异性) |
| 34 | `GETGAMMARAMPCAPS` | `GAMMA_CAP_RGB256x3x16` |
| 45 | `GET_ARCHITECTURE_INFO` | `TileBasedDeferredRenderer = TRUE` |
| 46 | `GET_SHADER_MIN_PRECISION_SUPPORT` | 顶点与像素都是 `D3DDDICAPS_SHADER_MIN_PRECISION_16_BIT` |
| 47 | `D3DDDICAPS_GET_MULTIPLANE_OVERLAY_CAPS` | `D3DDDI_MULTIPLANE_OVERLAY_CAPS`：`MaxPlanes` 与 `NumCapabilityGroups`，按内核 `D3DKMTGetMultiPlaneOverlayCaps` 的答案折算；开关关、内核查询失败或内核报 0 个平面时返回 `E_NOTIMPL` |
| 49 | `D3DDDICAPS_GET_MULTIPLANE_OVERLAY_GROUP_CAPS` | `D3DDDI_MULTIPLANE_OVERLAY_GROUP_CAPS`：组 0 与组 1 的平面数、两个拉伸倍率与 `OverlayCaps`；组号越界返回 `E_INVALIDARG` |
| 50 | `GET_SIMPLE_INSTANCING_SUPPORT` | `SimpleInstancingSupported = TRUE` |
| 51 | `GET_MARKER_CAPS` | `D3DDDIMT_NONE`（不写时间戳标记） |

类型 45、46、50、51 的判定次序、依据与日志行见[类型 45、46、50、51 的应答](design.md#类型%2045、46、50、51%20的应答)。

- 视频类类型（14～33、36～41，共 26 个）走视频分流，见[视频类类型与视频格式](#视频类类型与视频格式)；解码组（14～21）按 profile 表回答，视频处理组（22～30）按驱动级常量回答，扩展设备组（31～33）的 GUID 数为 0、列表与能力按原因拒绝，DXVA-HD 组（36～41）按驱动级常量回答（设备能力、输入与输出格式、两个处理器、0 项自定帧率、四个 ProcAmp 滤镜的范围）。
- 未实现的类型共 8 个，其中未知类型 7 个、保留的类型 48 一个。未知类型：`GETD3D5/6/8CAPS`（9、10、12）、叠加支持（35）、保护内容与证书（42～44），按类型只记一次 `GetCaps: unsupported type=… -> E_NOTIMPL`，之后同一类型不再记。类型 48 不属于未知类型，单独写原因：`GetCaps: type=48 (D3DDDICAPS_GET_MULTIPLANE_OVERLAY_FILTER_RANGE) is reserved for system use … -> E_NOTIMPL`，每进程一次。两类都返回 `E_NOTIMPL`，记号位见[类型路由与应答](design.md#D9-LOAD-CAPS-ROUTE%20类型路由与应答)。
- 出参放不下应答时返回 `E_INVALIDARG`，不写出参内容。

### 类型 11 的应答

有些程序先按 `Interface=7`（D3D7）建一台探测设备，运行时随即查询类型 11。开发板实测（TrackMania）：`GetCaps type=11 size=116`；回 `E_NOTIMPL` 时那台探测设备随即被销毁。应答结构是 DX7 版的 `D3DHAL_D3DEXTENDEDCAPS`：`d3dumddi.h` 只列类型名、不写出参结构 [SDK: um/d3dumddi.h:2282]，结构在 `d3dhal.h` [SDK: um/d3dhal.h:278-316]。`d3dhal.h` 与 D3D9 的头一起包含时冲突，布局按字段写死在 `D3D9Caps.h`（`D3D7ExtendedCaps`，`static_assert` 锁 116 字节）。

- 来源与类型 13 相同：缺省取 `D3D9FillCaps` 的结果；退回开关打开 `d3d9` 组时取退回表，两类应答一起退回。
- 投影规则（`D3D9Caps.h` 的 `MakeD3D7ExtendedCaps`）：同名字段照搬；纹理最小边长写 1；点画（stipple）记 0；DX7 的 WORD 字段超过 0xffff 时截断为 0xffff。
- D3D9 才有的位按 DX7 的定义去掉 [SDK: um/d3dcaps.h]：模板能力只留 `KEEP`～`DECR`（0x01～0x80，去掉 `TWOSIDED`）；纹理操作只到 `DOTPRODUCT3`（去掉 `MULTIPLYADD` 与 `LERP`）；FVF 能力去掉 `PSIZE`；顶点处理只留 `TEXGEN`～`LOCALVIEWER`（0x01～0x20）。
- 顶点处理另报 DX7 的 `D3DVTXPCAPS_VERTEXFOG`（0x04）：D3D9 去掉了这一位（顶点雾恒可用），本驱动经运行时的固定功能转换支持顶点雾。
- 每个进程第一次应答写一行：`d3d9ddi: GetCaps D3D7 extended caps answered size=… max_texture=…x… stencil=0x… fvf=0x… texop=0x… vtxp=0x… lights=… clip_planes=…`，退回开关打开时行尾加 ` (round-1)`。

### 视频类类型与视频格式

视频能力经适配器级的 `pfnGetCaps` 查询：入参是 `D3DDDICAPS_GETDECODEGUIDCOUNT`（14）起的 26 个类型 [SDK: um/d3dumddi.h:2102-2129]，不带设备，查询也发生在建设备之前。适配器的回调表没有 Escape（`pfnEscapeCb` 在设备回调表里），读数由适配器层自己做（`D3D9Adapter.cpp` 的 `D3D9VideoCapsAcquire`，声明在 `D3D9Video.h`）：

- 枚举出本 GPU 的 D3DKMT 适配器句柄：`D3DKMTEnumAdapters2` 列出全部适配器，逐条查询 `KMTQAITYPE_ADAPTERTYPE` 与 `UMDRIVERPRIVATE` 的 `QKGR` 应答头，认法与 D3D11 前端的半虚拟化识别同一处（`UmdPolicy.h` 的 `ClassifyPvAdapterEntry`：本驱动回 `QKGR` 且 `RenderSupported` 置位的才是渲染侧）。有多台本驱动的渲染侧时按 LUID 取运行时打开的那一台：D3D9 的适配器回调给不出 LUID [SDK: um/d3dumddi.h:3399-3419]，`OpenAdapter` 经 `pfnQueryAdapterInfoCb` 发 `UMDRIVERPRIVATE` 的 `VERSION` 子类型（缓冲 196 字节），应答的 `PayloadSize` 不小于 176 且硬件事实的 `flags` 带 `RKGPU_ADAPTER_HW_F_LUID` 时，从偏移 188、192 取 `luid_low`、`luid_high` 存进适配器对象（`D3D9AdapterReadLuid`，解析在 `UmdPolicy.h` 的 `ParsePvQaiLuid`，应答布局见[适配器私有信息的参考](../../../kmd/uapi/adapter-private-info/reference.md)）。读到时写一行 `OpenAdapter: adapter LUID <高>:<低> (UMDRIVERPRIVATE VERSION payload=… flags=…)`；读不到时按原因写一次 `OpenAdapter: adapter LUID not read: … field=<原因> …`（原因有 `no-callback`、`call-failed`、`not-qkgr`、`no-luid-in-payload`、`luid-flag-clear`），按枚举次序取第一台本驱动的渲染侧。四个 gdi32 导出按名字取（本库的 `D3DKMT.cpp` 把同名导出做成桩），缺哪个都把名字写进原因。
- 两个专利开关：适配器键的 `VideoDecodeH264` 与 `VideoDecodeHevc`（`REG_DWORD`），与 D3D11 一侧同一个键、同一个值名、同一个解析（`UmdPolicy.h` 的 `ParseAdapterRegistrySwitch`）。D3D9 在 WDDM1_3 档编，回调表里没有 `pfnQueryAdapterInfoCb2`，经内核的 `KMTQAITYPE_QUERYREGISTRY` 查同一个键。
- `0xE08` `VIDEO_STATE`：公开级、只读的转义，`hDevice` 传 0、不置 `HardwareAccess`，出参从偏移 32 起 [参考: driver/rk3588gpu_wddm.h:225-230]。读缓冲按契约头当前的出参大小给（`sizeof(rkgpu_video_state)`，版本 4 为 168 字节；版本 2 的内核回填 104 字节），本层只取五项（大小、版本、节点数、开关生效值、是否在运行），版本 3、4 追加在末尾的字段不读；其余计数字段留给日志与诊断。
- 读数按适配器记一份（进程级四个槽位，按运行时的适配器句柄认，关适配器时释放），第一次查询解码组（14～21）的类型时读一次；视频处理组、扩展设备组与 DXVA-HD 组不读这份读数（两组视频处理的绘制都走设备的 3D pipe，回答不随视频单元的状态变）。报不报某个解码 profile 由公共层 `VideoCaps.h` 的 `VideoStateFromE08` 与 `CodecNodeAvailable` 判，与 D3D11 一侧同一函数、同一门槛。
- 读一次写一行汇总，前缀 `d3d9ddi: `，正文与 D3D11 一侧的 `video: caps summary …` 逐字同形（两侧都用视频公共层 `VideoCore.h` 的 `VideoCoreCapsLists` 与 `VideoCoreCapsSummaryLine` 拼行）：两个开关的短词与取值、`e08` 的成败与 NT/status 原值、五个读数、两个视频节点的判定、报出与没报出的 profile。

本模块的应答（各组的答案表在各自的视频模块）。下表两行是 DXVA-HD 组（36～41）的行；解码组与视频处理组的行见各自的参考文档：

| 结果 | 条件 | 日志行 |
|---|---|---|
| `E_INVALIDARG`，原因 `bad-args` | `pData` 为空，或 `DataSize` 不足该类型的出参长度（一个 `UINT` 起，36 是 44、37 是 8、38 是 24、39 是 72、41 是 16 字节） | 下限检查（不足 4 字节）：`GetCaps video type=… (名字) group=dxvahd size=… pData=… -> hr=0x80070057 reason=bad-args (needed-at-least=4)`；按类型的检查：同一行加 `count=…`（41 带 `filter=… (名字)`、不带 `pData=`），后缀 `(needed=…)` |
| `E_INVALIDARG`，原因 `no-guid`、`unknown-guid`、`no-info`、`filter-index`、`filter-unsupported` | 40 的处理器 GUID 为空或不是两个之一；41 的 `pInfo` 为空、序号在 0～6 以外、或序号是 4～6（降噪、边缘增强、变形缩放不报） | 同一行，带 `guid=…` 或 `filter=… (名字)` |

- 回答的内容（设备能力、输入与输出格式、两个处理器、滤镜范围）见[视频处理能力与格式](../../../video/dxva2/video-process/reference.md)第 11 节。
- `Caps3` 置 `D3DCAPS3_DXVAHD`（`0x400`）：置位之后运行时才调 `CreateVideoProcessor` 起的七个入口。`D3D9FillCaps` 的 `Caps3` 是 `0x720`（`0x3a0` 去掉 `LINEAR_TO_SRGB` 的 `0x80`，再加这一位），与置位之前只差这一位。

- 按（类型，原因）只写第一次：每个视频类类型一个原因位图，成功与每种拒绝原因各占一位，与未知类型的记号位分开（见[解码能力与格式](../../../video/dxva2/decode/reference.md)第 7 节）。
- 读不到时另写一行原因，写明断在哪一步：`GetCaps video state: object=video state luid=<高>:<低> field=read value=<原因> nt=0x… status=0x… backfill=… -> decode GUID types (14, 15) report 0 GUIDs, the other six decode types (16-21) answer E_INVALIDARG reason=not-reported`；槽位满时写 `object=adapter handle=… field=slot value=0 of 4`。
- 26 个类型分四组（解码 8 个、视频处理 9 个、扩展设备 3 个、DXVA-HD 6 个），分组表与"一组一张答案表"的接法在 `D3D9VideoCaps.h` 的 `VIDEO_TYPES`，单测逐个类型核对。34（Gamma）由 `D3D9Caps.h` 回答，35（叠加支持）不是视频类。

四种视频格式的格式表行（NV12、P010、YUY2、AYUV）接在裁剪好的格式表尾，位依据逐位写在 `D3D9VideoCaps.h` 的 `VIDEO_FORMAT_BITS`：

| 格式 | FOURCC 值 | `FORMATOP` 位 | 依据 |
|---|---|---|---|
| NV12 | `'NV12'` | 像素尺寸、离屏表面（`0x00005000`） | 离屏表面：`DXVA2` 的解码目标、视频处理输入与输出都按离屏表面建，程序 Lock 它们；NV12 是 8 位解码目标，解码单元直接写这两个平面 |
| P010 | `'P010'` | 同上 | 同 NV12，10 位解码目标（HEVC Main10、VP9 profile 2、AV1 10 位输出） |
| YUY2 | `'YUY2'` | 同上 | 同 NV12，视频处理的输入与输出格式 |
| AYUV | `'AYUV'` | 同上 | 同上 |

- 四种都不报纹理、离屏渲染目标、同格式渲染目标、显示模式、3D 加速、平面与 alpha 组位：这四种格式只按离屏表面用（解码目标、视频处理的输入与输出），程序只 Lock 它们，不走 D3D9 的纹理与渲染路径；也不作扫描输出，D3D9 的固定功能与着色器路径不做 YUV 到 RGB 的换算（换算在视频处理入口）。
- 解码目标不靠渲染目标位：NV12、P010 的解码目标经 `SetDecodeRenderTarget` 入口按解码目标的资源标志建。
- 这四行直接来自 `VIDEO_FORMAT_BITS`，不走 `Formats` 的裁剪。行的 `pipe_format` 取第 0 个平面的别名（NV12 是 `R8_UNORM`、P010 是 `R16_UNORM`、YUY2 与 AYUV 是 `R8G8B8A8_UNORM`），与 D3D11 一侧同一套；`D3D9FormatToPipe` 也按它映射。
- 退回开关打开 `format` 组时整表换成退回表（43 行），四种视频格式不追加：退回表是给已上板那一版留的后路，视频格式随视频能力一起上线，不跟退回表走。
- 加上这四行，缺省格式表从 43 行变 47 行，`FORMATDATA` 从 860 字节变 940 字节。上一轮的板上读数是 43 行，下一次上板应看到 47 行；未核对之前按"表结构已按上面的位报告"理解。

## 运行时查询能力的次序与停用 HAL

开发板实测（打开 `D3D10UMD_D3D9_TRACE=1`）：每次打开适配器后，运行时依次查询类型 13、3、6、34，再查询一遍这四个，然后查询 4、7。各类型实收的取值：`D3D9 caps=0x00020000 caps2=0xe0020000 dev=0x061bbff0 dev2=0x00000041 vs=0xfffe0300 ps=0xffff0300`、`FORMATCOUNT count=43`、`QUERYCOUNT count=5`、`GAMMA caps=0x00000001`、`FORMATDATA bytes=860`（43 行 × 20 字节）、`QUERYDATA bytes=20`（5 项 × 4 字节）。

运行时取完这些应答后校验整张格式表与 `D3DCAPS9`。任一条不过，运行时停用这个驱动的 HAL：`GetDeviceCaps(HAL)` 与 `CreateDeviceEx(HAL)` 都回 `D3DERR_NOTAVAILABLE`（`0x8876086a`），之后不再调驱动的任何入口，也不关适配器、不告诉驱动原因。WPF 随之降到渲染层级 0。同一进程的 D3D10/11 不受影响。

因为运行时不说原因，本驱动在打开适配器时按同一套规则自查格式表，违反时写一次原因行（见下面的"运行时的整表校验"）。

## 运行时的整表校验

反汇编电脑上的 x64 `d3d9.dll`（10.0.26100.9549）查明的格式表规则，每条对应运行时里一个调试串 `***Driver disabled because …`。开发板上的 ARM64X 版没有逐条核对，按同一版本号、同一份源码处理 [推断]。

| 规则（`D3D9Caps.h` 的 `FormatRule`） | 运行时停用 HAL 的条件 | 本驱动的应答 |
|---|---|---|
| `3daccel-without-displaymode` | 某行 `Operations` 有 `FORMATOP_3DACCELERATION`（0x800）、没有 `FORMATOP_DISPLAYMODE`（0x400） [SDK: um/d3dumddi.h:2244-2245] | 两位按满配表成对报 |
| `alpha-format-with-3daccel` | `A8R8G8B8`（21）或 `A1R5G5B5`（25）带 3DACCELERATION | 两种格式都不报 3DACCELERATION |
| `r5g6b5-and-x1r5g5b5-displaymode` | `R5G6B5` 与 `X1R5G5B5` 都带 DISPLAYMODE | 只有 `R5G6B5` 带 |
| `memberofgroup-argb-on-invalid-format` | `FORMATOP_MEMBEROFGROUP_ARGB` 报在名单以外的格式上。名单：20～25、31、32、33、35、36、113、116 | 带这一位的 11 行都在名单内 |
| `depth-format-and-reversed-order` | 同时报 D15S1 与 S1D15、D24S8 与 S8D24、D24X8 与 X8D24、D24X4S4 与 X4S4D24 [SDK: shared/d3dukmdt.h:846-861] | 表里没有反次序的深度格式 |

`D3DCAPS9` 的规则：DX9 驱动必须报 `D3DDEVCAPS2_STREAMOFFSET` [SDK: shared/d3d9caps.h:546]；顶点着色器 2.0 以上的驱动不报 `VertexProcessingCaps` 的 0x80 位，`MaxStreams` 不小于 8。本驱动报 `DevCaps2=0x41`（含 0x1）、`VertexProcessingCaps=0x17b`、`MaxStreams=16`，三条都过。

自查失败时的日志行（每进程一次，带 `WARNING: d3d9ddi:` 前缀）：

```
OpenAdapter: format table breaks a D3D9 runtime rule rule=<规则> row=<行号> format=<格式值> ops=0x<Operations> table=<default|round-1> -> the runtime disables the HAL (GetDeviceCaps and CreateDevice return D3DERR_NOTAVAILABLE without calling the driver)
```

板上看到 `GetDeviceCaps(HAL) hr=0x8876086a` 而用户态日志里只有 `OpenAdapter: ACCEPT` 与 `GetCaps` 时，先找这一行。没有这一行时，原因在 `D3DCAPS9` 或本表没有覆盖的规则里，用退回开关逐组对照。

全屏建设备（`CreateDeviceEx`，`Windowed=FALSE`）在调驱动的建设备入口之前，运行时的参数校验也会取一次 `D3DCAPS9`（304 字节，核对 `PresentationInterval` 的能力位）。因此"日志只有 `OpenAdapter` 与 `GetCaps`、没有建设备"还有另一类原因：参数校验拒绝（例如全屏没交 `D3DDISPLAYMODEEX`，运行时直接回 `D3DERR_INVALIDCALL`），能力应答本身没有问题；校验的规则与排障见[全屏独占与换模式](../../present/fullscreen/README.md)的"建设备参数的运行时校验"（开发板实测的 `-fs` 一轮）。

## 显示模式格式与 DDRAW 的应答

| 项 | 口径 | 依据 |
|---|---|---|
| `FORMATOP_DISPLAYMODE` 与 `FORMATOP_3DACCELERATION` | 两位成对按满配表报：`X8R8G8B8`（22）与 `R5G6B5`（23）两位都有，其余格式两位都没有；不能混色时 `TrimOperations` 两位一起清。`A8R8G8B8`（21）两位都不报 | 电脑实测 WARP（x64 `d3d10warp.dll` 10.0.26100.9711）的格式表：`X8R8G8B8` 0x009aec1f、`R5G6B5` 0x008a6c1f 带这一对，`A8R8G8B8` 0x00dae01f 不带；运行时的整表规则见上一节 |
| `DDRAW_CAPS` | `Caps` 报 `ZBLTS`、`BLTDEPTHFILL`；`Caps2` 只报 `DYNAMICTEXTURES`；`CKeyCaps`、`FxCaps`、`MaxVideoPorts` 为 0 | `[SDK: um/d3dumddi.h:2154-2181]` |
| `DDRAW_MODE_SPECIFIC_CAPS` | `Head` 原样回，其余全 0。SDK 说这些能力可随显示头与显示模式变化；本驱动没有叠加平面与颜色键，各头与各模式都回同一组 0 | `[SDK: um/d3dumddi.h:2184-2203]`、`[网页: learn.microsoft.com/windows-hardware/drivers/ddi/d3dumddi/ns-d3dumddi-_ddraw_mode_specific_caps]` |

- `DDRAW_CAPS2_FLIPINTERVAL` 与 `FLIPNOVSYNC` 是 DirectDraw 时代的翻页标志，含义分别是"驱动响应 Flip 位"与"驱动响应 FlipWithNoWait 位"。D3D9 用 `D3DCAPS9.PresentationIntervals`（`0x8000000f`：`DEFAULT`、`ONE` 到 `FOUR`、`IMMEDIATE`）报翻页间隔，本前端两个呈现入口的 `FlipInterval` 都原值收下交运行时送内核。运行时是否还看这两位，未上板核对；板上若看到全屏帧按 Blt 而不是 Flip 到达，先查这两位。
- 显示模式列表不经过 UMD：D3D9 DDI 没有模式枚举入口，运行时从显示输出（GDI 与 VidPn）取模式。UMD 只回答哪个格式能当显示模式，见上表的 `FORMATOP_DISPLAYMODE`。
- 显示模式的两位不能拆开改：只清 `R5G6B5` 的 `DISPLAYMODE`、留下 `3DACCELERATION` 时，运行时按 `3daccel-without-displaymode` 停用整个 HAL；给 `A8R8G8B8` 加 `3DACCELERATION` 时按 `alpha-format-with-3daccel` 停用。带 alpha 的格式不能是有 3D 加速的显示模式，32 位桌面上 HAL 用的显示格式是 `X8R8G8B8`，由这条规则得出 [推断]。
- 内核的换模式与直接翻转只接受 32 位 RGB 两档（`A8R8G8B8`、`X8R8G8B8`）。`R5G6B5` 照 WARP 报显示模式；运行时真按 16 位模式建主表面并换模式时，换模式入口判为不可扫描，照交并写一次原因，内核按格式不符降级（[全屏独占与换模式](../../present/fullscreen/README.md)）。运行时会不会给本驱动列出 16 位模式，没有上板核对。

## 格式表按 panfrost 裁剪

满配表是 WARP 口径的 46 行 `FORMATOP`（WARP 是 D3D9 运行时适配器校验的对照物），每行携带 `pipe_format` 映射，收在 `D3D9Caps.h` 的 `Formats` 表。打开适配器时按 panfrost v10 的支持裁一遍（`D3D9Adapter.cpp` 的 `D3D9BuildFormatTable`），`GETFORMATCOUNT` / `GETFORMATDATA` 与 `GETMULTISAMPLEQUALITYLEVELS` 都回答裁后的表。裁后 43 行：`X4R4G4B4` 在 v10 表没有硬件格式，`AYUV`、`YUY2` 没有 gallium 格式，三行整行去掉。`AYUV` 与 `YUY2` 改由表尾的视频格式行报出（见[视频类类型与视频格式](#视频类类型与视频格式)），最终 47 行。

| 裁剪规则 | 依据 |
|---|---|
| gallium 没有对应格式的整行去掉（`AYUV`、`YUY2`） | `D3D9Caps.h` 的 `Formats` 表 |
| v10 表里没有硬件格式（`pan_pipe_format_v10[f].hw` 的索引位为 0）的行裁成 0，整行去掉 | `D3D9Caps.h` 的 `MaliExtractIndex`、`TrimOperations` |
| 不能采样（bind 无 `PAN_BIND_SAMPLER_VIEW`）清纹理类位；不能当渲染目标（bind 无 `PAN_BIND_RENDER_TARGET`）清渲染目标类位；不能当深度模板清 Z 类位 | `D3D9Caps.h` 的 `TrimOperations` |
| 采样位按格式的 tile buffer 占用收窄，再与 WARP 信封（NONMASKABLE+2x+4x+8x）取交集 | `D3D9Caps.h` 的 `TrimMsTypes` |

- "报告了的位必须真能用"的口径与 D3D10/11 前端一致：报告能力后，运行时会按能力创建资源与交换链，报告了不能用的位会把失败推迟到创建路径。
- 渲染目标类位跟 `PAN_BIND_RENDER_TARGET` 走，不跟"能固定功能混色"走。两者不是同一件事：Mali 能画到 `R32_FLOAT`、`R16G16_UNORM` 一类格式，混合单元不做它们的固定功能混色（`pan_blendable_formats_v10` 里只有 `R16F`、`RG16F`、`RGBA16F`、`R11G11B10F` 四个浮点格式，[参考: src/panfrost/lib/pan_format.c:114-117]），panfrost 对这类格式改用混色着色器（`panfrost_get_blend` 在 `internal` 为 0 时取着色器路径，[参考: src/gallium/drivers/panfrost/pan_context.c:205-216]）。按"能固定功能混色"收窄会把它们的渲染目标位一起清掉，程序的 `CheckDeviceFormat` 归为失败：`ShadowMap` 示例要求 `D3DFMT_R32F` 立方体纹理能当渲染目标，裁掉后不建任何设备、以退出码 3 退出（`DXUTERR_NOCOMPATIBLEDEVICES`）。
- BC1～3（DXT1～5）与 BC4（ATI1）的行保留纹理位：v10 表里这些格式有硬件格式与纹理特性位。板上能否正常使用 BC 纹理未验证。
- 裁剪判定是纯逻辑（`TrimOperations` / `TrimMsTypes`），单测把满配表逐行输入到与 DLL 同源的 v10 表（`pan_format.c` 按 `PAN_ARCH=10` 编进测试）对照。

## 多重采样与各向异性

panfrost v10（G610）的能力参数，`D3D9Caps.h` 写死并在单测里与 panfrost 源码对照：

| 项 | 值 | 依据 |
|---|---|---|
| 每格式最大采样数 | `tib / (8 × 格式占用 × 16)`，上限 16；本表的格式占用不超过 16 字节，可混色的非浮点格式占 4 字节，都顶格 16 | `[参考: src/panfrost/lib/pan_props.h:117-130]` |
| 2x MSAA | 不报告（panfrost 到 v12 才收 2x） | `[参考: src/gallium/drivers/panfrost/pan_screen.c:172-173]` |
| 适配器级采样位 | NONMASKABLE+4x+8x+16x 与 WARP 信封取交集（= NONMASKABLE+4x+8x） | `D3D9Caps.h` 的 `Pan10AdapterMsTypes` |
| tile buffer | 32 KiB（G610，色） | `[参考: src/panfrost/model/pan_model.c:88]` |
| `MaxAnisotropy` | 16（panfrost 屏报告的 `max_texture_anisotropy`） | `[参考: src/gallium/drivers/panfrost/pan_screen.c:941]`（`panfrost_init_screen_caps`） |

- `MaxAnisotropy` 报告 16 时各向异性过滤位（`D3DPRASTERCAPS_ANISOTROPY`、`MINFANISOTROPIC`、`MAGFANISOTROPIC`）保持；值不超过 1 时这些位清掉（`D3D9Adapter.cpp` 的 `D3D9FillCaps`）。
- `GETMULTISAMPLEQUALITYLEVELS` 逐格式逐档查裁后的表：格式不在表里、档不在采样位里都返回 0 档，在表内且档在采样位里返回 1 档。

## 退回开关 RK_UMD_D3D9_CAPS_R1

运行时停用 HAL 时不说原因，能力应答哪一组出了错只能在板上逐组换回旧值对照。退回表（`D3D9CapsR1.h`）是一份逐值保留的旧应答，那一版在开发板上三个架构都建成了设备、清屏与画三角形都通过。开关的值是逗号分隔的组名，列出的组按退回表应答，没列的组按缺省应答。

| 名称 | 取值 | 缺省 | 作用 | 什么时候读 |
|---|---|---|---|---|
| 环境变量 `RK_UMD_D3D9_CAPS_R1` | 逗号分隔的组名：`d3d9`、`format`、`query`、`gamma`，例如 `query,format` | 不设（四组都按缺省应答） | 列出的组按退回表应答 | 每次 `OpenAdapter` 现读，只认进程环境变量（读法同 `RK_UMD_D3D9_WIN7`） |

| 组 | 类型 | 退回表的内容 | 与缺省的差别 |
|---|---|---|---|
| `d3d9` | 13 `GETD3D9CAPS`；11 `GETD3D7CAPS` 从同一份 `D3DCAPS9` 投影，随之退回 | `D3DCAPS9` 的 76 个 32 位字 | 差 1 个字：`Caps3` 的 `D3DCAPS3_DXVAHD`（`0x400`）位。退回表是置位之前的那一版（`0x320`），缺省应答是 `0x720`；退回后运行时不调 DXVA-HD 的七个入口 |
| `format` | 3、4、5 | 43 行格式表，采样位 0x89 | 差 10 行：能当渲染目标但不能固定功能混色的格式（`R16G16_UNORM`、`R32F` 一类）在退回表里没有渲染目标位，缺省应答有（见[格式表按 panfrost 裁剪](#格式表按%20panfrost%20裁剪)）。`GETMULTISAMPLEQUALITYLEVELS` 跟着同一张表回答 |
| `query` | 6、7 | `EVENT`、`OCCLUSION` 两种 | 缺省多报 `TIMESTAMP`、`TIMESTAMPDISJOINT`、`TIMESTAMPFREQ`；退回后程序建这三种查询会被运行时拒绝 |
| `gamma` | 34 | `GAMMA_CAP_RGB256x3x16` | 无 |

- 组名大小写与前后空格都算不同；无法识别的段计数写进开关行，不影响认出的组。值超过 63 个字符时整个忽略，写一行原因。
- `GETD3D3CAPS`（类型 8）与 DDRAW 两类不在分组里：开发板上运行时没有查询过这三类。
- 退回表只换应答，不改绘制、状态与查询对象的实现。

开着时每次打开适配器写一行（四组的差别都写，没列的组也写）：

```
OpenAdapter: d3d9 caps r1 switch: groups=<组列表|none> unknown=<无法识别的段数> (env RK_UMD_D3D9_CAPS_R1=<原值>) -> listed GetCaps groups answer the round-1 tables; round-1 vs default: d3d9 <n>/76 dwords differ, format <n> rows differ (round-1 43, default <行数>), query 2 vs 5 types, gamma 0x1 vs 0x1
```

打开 `D3D10UMD_D3D9_TRACE=1` 时，按退回表应答的类型在 `GetCaps` 的 Trace 行尾带 ` (round-1)`。

板上用法：设 `RK_UMD_D3D9_CAPS_R1` 后运行 `d3d9probe -clear`，看 `GetDeviceCaps(HAL)` 的返回码，对照开关行确认哪几组换了值。逐组各运行一次（`query`、`format`、`d3d9`），再四组一起运行一次，记下哪一组退回后能建设备。

## 测试

单测 `D3D9Caps_test.cpp`（注册在 `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）十一组输入：

| 组 | 输入 | 对照物 |
|---|---|---|
| 类型路由 | `D3DDDICAPS_TYPE` 的 1～51 每个取值 | `TypeKnown` 的 15 个常量表类型逐个点名，其余 36 个不在常量表里（类型 9、10、12 的 D3D5、D3D6、D3D8 旧式能力仍不回答）；多平面叠加的 47、49 由单独分支回答，单测在 `D3D9Mpo_test.cpp`；51 个记号位两两不同，越界值共用 0 号位 |
| 定长应答 | 类型 45、46、50、51，`DataSize` 取 SDK 头的结构大小（4、8、4、4）、少 1、多 8 字节，以及空出参指针；类型 0、47～49、52 与全 1 | 等于与大于时 `S_OK`，字段值按上表，多出的字节为 0，`DataSize` 之外不写；少 1 与空指针时拒绝、出参不动；46 的字段次序先顶点后像素；其余类型不归这一路、出参不动。开发板上运行时传入的 `DataSize` 尚未取得 |
| 标记模式的受理 | `MarkerModeVerdictOf`：类型 0（NONE）、1（PROFILE）、2 与全 1，`Flags` 0 与 0x1（`D3DDDI_SETMARKERMODE_CUSTOMDRIVEREVENTS`） | 只有 NONE 且 `Flags` 为 0 照办；其余按类型或 `Flags` 拒绝 |
| D3D7 扩展能力 | `D3D9FillCaps` 的现值（最大纹理 0x4000、模板 0x1ff、FVF 0x00100008、纹理操作 0x03ffffff、顶点处理 0x17b、8 盏灯、8 个裁剪面、4 个混合矩阵、8 级纹理阶段）；WORD 字段超界的输入 | 116 字节与各字段偏移按 `d3dhal.h` 的次序；D3D9 才有的位被去掉、`VERTEXFOG` 补上；超界截断为 0xffff |
| 格式表映射 | 满配表逐行 | 行内值与 SDK 的格式值对齐（`static_assert` 在 `D3D9Adapter.cpp`）；除 `AYUV`、`YUY2` 外每行映射非 `NONE` |
| 真表裁剪 | 每行按 `D3D9PanSupport` 同一套支持位计算 | `pan_format.c` 按 `PAN_ARCH=10` 编进测试的 v10 真表；tile buffer 占用与 `pan_format_tib_size` 逐行互核 |
| 采样与各向异性 | 公式端点、信封交集、上下限 | v10 收 4x/8x/16x、不收 2x |
| 显示模式两位 | 格式表逐行（在"真表裁剪"一组里核对） | 裁完的行 `DISPLAYMODE` 与 `3DACCELERATION` 要么成对、要么都没有；`A8R8G8B8` 两位都不报，`R5G6B5` 成对保留，不能当渲染目标时两位一起清 |
| 退回表与当前缺省应答 | 开发板实收的各类型取值（类型 13 的六个字段、格式 43 行 860 字节、采样位 0x89、查询 5 项 20 字节、Gamma 1）；退回表；退回表与实收值的差异表 | 实收值逐个对上；差异表的每一项带 SDK 依据与处置（三种时间戳查询保留，`R5G6B5`、`A8R8G8B8` 两行的显示模式位按退回表处理），并断言差异表列全；缺省格式表与退回表的差别只在渲染目标三位上、方向是缺省表多报（退回表是改成按 `PAN_BIND_RENDER_TARGET` 裁剪之前的应答），并打印差了几行；实收值被整表规则在 `R5G6B5` 行拦下，退回表与缺省应答都过 |
| 整表规则 | 五条规则各一个触发与一个不触发的输入；WARP 的 42 行整表（电脑实测） | 触发的回对应规则，不触发的与 WARP 整表回 `ok` |
| 退回开关取值 | 没设、空串、四个组名各自与组合、空段、重复、大小写与空格、无法识别的段 | 认出的组位与无法识别的段数；日志列表的次序与截断 |

`D3D9PanSupport` 与本单测都经同目录的 C 桥 `PanFormatBridge.c`（`d3d10umd_pan10_format_row`，与 D3D10/11 一侧的仿真屏共用）取 v10 表的一行：桥文件直接包含 `pan_format.h`，按真结构读表，布局由编译器保证；`pan_format.h` 里 `pan_blendable_formats_v*` 的声明不在 `extern "C"` 里，C++ 单元不能直接引用。没有 panfrost 的档编 `PanFormatBridgeNone.c`（恒返回 false）。桥函数的输出由单测 `d3d10umd_pan_format_bridge`（`PanFormatBridge_test.c`）逐格式与真结构对照；tile buffer 公式与 `MALI_EXTRACT_INDEX` 仍直接取 `pan_format.h`。

开发板实测的查询能力次序与取值见"运行时查询能力的次序与停用 HAL"。

## 代码位置

| 内容 | 位置 |
|---|---|
| 判定（类型路由、查询类型与 Gamma 的应答值、类型 45、46、50、51 的定长应答、格式表、裁剪、运行时整表规则、采样换算） | `src/gallium/frontends/d3d10umd/d3d9/D3D9Caps.h`（纯逻辑） |
| 与 D3D10/11 一侧共用的架构信息、最低精度与标记取值 | 同目录 `ArchCaps.h`（纯逻辑） |
| 退回开关的取值解析与退回表 | 同目录 `D3D9CapsR1.h`（纯逻辑） |
| 表的裁剪、自查、开关读取与 `GetCaps` 应答 | 同目录 `D3D9Adapter.cpp` 的 `D3D9BuildFormatTable`、`D3D9CapsR1SwitchRead`、`D3D9GetCaps`、`OpenAdapter` |
| 单测与读表的桥 | 同目录 `D3D9Caps_test.cpp`；桥 `PanFormatBridge.h`、`PanFormatBridge.c`（无 panfrost 档 `PanFormatBridgeNone.c`），桥的单测 `PanFormatBridge_test.c`；单测注册在 `src/panfrost/lib/kmod/meson.build`（x64 主机档运行） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[设备与状态](../../device/README.md)（`D9-DEV`）、[D3D9 测试与验证](../../testing/README.md)（`D9-TEST`）、[D3D9 视频](../../../video/dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：各微模块的工作原理与设计选择。
- [testing.md](testing.md)：开发板判据与验证记录。
- [board-checks.psd1](board-checks.psd1)：开发板切片 `caps`。

## 术语

| 术语 | 定义 |
|---|---|
| tib（tile buffer） | Mali 的片上颜色缓冲，每格式按占用计算最大采样档 |
| FORMATOP | D3D9 格式能力行：格式、Operations 位、Flip/Blt 两个采样掩码 |
| WARP 信封 | 以 WARP（微软软件驱动）的回答为口径的能力集合 |
| 退回表 | `D3D9CapsR1.h` 里逐值保留的一份旧能力应答（日志里叫 round-1），退回开关按组换用 |
| 停用 HAL | D3D9 运行时校验驱动的能力应答不过时，把这个适配器的 HAL 设备类型标成不可用，之后不再调驱动入口 |
| v10 | Valhall 第 10 代架构，Mali-G610 是这一代 |

其余术语见[加载与适配器](../README.md#术语)。
