# 能力与格式表的设计

本文件写 `pfnGetCaps` 各微模块的工作原理、关键取值的来源与设计选择。

## 概述

`pfnGetCaps` 是适配器级 DDI，在建设备之前执行。应答分三层：`D3D9Adapter.cpp` 的 `D3D9GetCaps` 按类型路由并写出参；判定与表格收在 `D3D9Caps.h`（纯逻辑，不依赖 Windows 头与 gallium，单测覆盖）；panfrost 的支持位由调用方从 v10 表读出后传进纯函数。四个微模块共用同一张裁后的格式表：打开适配器时 `D3D9BuildFormatTable` 裁好，存进适配器对象（`D3D9Adapter` 的 `caps_formats`、`caps_format_count`、`ms_types`），`GETFORMATCOUNT`、`GETFORMATDATA`、`GETMULTISAMPLEQUALITYLEVELS` 都从这张表回答。

## D9-LOAD-CAPS-ROUTE 类型路由与应答

### 触发条件

当 D3D9 运行时在打开适配器之后调 `pfnGetCaps` 时，`D3D9GetCaps` 按 `D3DDDIARG_GETCAPS.Type` 路由。

### 流程

1. 校验出参：`D3D9ValidateData` 检查出参指针与 `DataSize`，放不下应答时返回 `E_INVALIDARG`。
2. 已知类型（15 个）：逐类型写出参。类型值与名字的对照用 `static_assert` 与 SDK 头对齐。其中类型 45、46、50、51 在 `default` 分支里先交 `D3D9Caps.h` 的 `WordCapsFill` 回答（见下一节），因为这四个类型名只在 `0x4002` 档的 SDK 枚举里有。
3. 多平面叠加的两类（47、49）转给 `D3D9Mpo.cpp` 的 `D3D9MpoCapsQuery`、`D3D9MpoGroupCapsQuery`；类型 48 是系统保留的类型，写一行原因后返回 `E_NOTIMPL`。判定次序见[直接翻转、叠加与呈现时长的设计](../../present/mpo/design.md)。
4. 视频类类型交给视频分流；其余 7 个未知类型记一次日志后返回 `E_NOTIMPL`（保留的类型 48 已在第 3 步单独处理）。

### 类型 45、46、50、51 的应答

四类的出参都是由 32 位字组成的定长结构 [SDK: um/d3dumddi.h:2635-2650, 2694-2704]。判定次序：

1. 出参指针为空或 `DataSize` 小于结构大小：返回 `E_INVALIDARG`，不写出参，每类只写第一次原因行 `GetCaps: type=<类型> (<名字>) rejected pData=<指针> size=<DataSize> required=<结构大小> -> E_INVALIDARG`。
2. 否则把 `DataSize` 整块清零，写入应答字段，返回 `S_OK`；每类只写第一次应答行 `GetCaps type=<类型> (<名字>) answered size=<DataSize> <字段>=<值>…`。

| 类型 | 出参结构（大小） | 应答 | 依据 |
|---|---|---|---|
| 45 `D3DDDICAPS_GET_ARCHITECTURE_INFO` | `D3DDDICAPS_ARCHITECTURE_INFO`（4 字节） | `TileBasedDeferredRenderer = TRUE` | DDI 页的定义是"batches rendering commands and performs multipass rendering into tiles or bins" [参考: ext-src\ms-ddi-d3d9-getcaps-win8\ns-d3dumddi-d3dddicaps_architecture_info.md]，Mali-G610 按分块渲染。D3D9On12 回 `FALSE` [参考: ext-src\ms-d3d9on12\D3D9On12\src\9on12Adapter.cpp:91-93]，因为它的下层是 D3D12 而不是分块硬件 |
| 46 `D3DDDICAPS_GET_SHADER_MIN_PRECISION_SUPPORT` | `D3DDDICAPS_SHADER_MIN_PRECISION_SUPPORT`（8 字节，先顶点后像素） | 两项都是 `D3DDDICAPS_SHADER_MIN_PRECISION_16_BIT`（2） | Mali-G610 有 FP16。上报最低精度只是允许运行时交来低精度的着色器，驱动按更高精度计算仍符合规范。着色器翻译（`D3D9NineShader.c`）读出目的修饰的部分精度位（`_pp`）后只用于转储，不拒绝，按 32 位计算 |
| 50 `D3DDDICAPS_GET_SIMPLE_INSTANCING_SUPPORT` | `D3DDDICAPS_SIMPLE_INSTANCING_SUPPORT`（4 字节） | `SimpleInstancingSupported = TRUE` | 简单实例化是"InstanceDataStepRate 只能是 1 的实例化"，供 9.1、9.2 功能等级的硬件报出 [参考: ext-src\ms-ddi-d3d9-getcaps-win8\ns-d3d11-d3d11_feature_data_d3d9_simple_instancing_support.md]。本驱动的流频率实例化不分着色器模型与功能等级：`SetStreamSourceFreq` 照存 `Divider`，翻译的顶点着色器与固定功能生成的顶点着色器都经 `D3D9Draw.cpp` 的 `D3D9FillTranslatedVsVertexElements` 写入元素的 `instance_divisor`，实例数取 stream 0 的 `INDEXEDDATA` 值，没有拒绝分支 |
| 51 `D3DDDICAPS_GET_MARKER_CAPS` | `D3DDDI_MARKERTYPE`（4 字节） | `D3DDDIMT_NONE`（0） | 函数表里 `pfnSetMarker` 与 `pfnSetMarkerMode` 有入口，不写时间戳标记（`D3D9State.cpp`）：`pfnSetMarker` 记一次原因后返回 `E_NOTIMPL`；`pfnSetMarkerMode` 收到 `D3DDDIMT_NONE` 且 `Flags` 为 0 时照办、返回 `S_OK`（与本类型的回答一致，"不要标记"本驱动本来做到），收到 `D3DDDIMT_PROFILE`、表外类型或 `Flags` 带 `D3DDDI_SETMARKERMODE_CUSTOMDRIVEREVENTS` 时记一次原因（`reason=type` 或 `flags`）后返回 `E_NOTIMPL`；判定是 `ArchCaps.h` 的 `MarkerModeVerdictOf`。依据：DDI 页 "Returns S_OK or an appropriate error result if the function does not complete successfully" [参考: ext-src/ms-ddi-markers-umdlog/d3dumddi/nc-d3dumddi-pfnd3dddi_setmarkermode.md:68]。实现时间戳标记之后改报 `D3DDDIMT_PROFILE` |

- 45、46、51 的取值与 D3D10/11 一侧的类型 132、134、137 是同一组硬件与驱动事实，收在 `ArchCaps.h` 一处，`D3D9Caps.h` 与 `UmdPolicy.h` 都从这里取值。两套 DDI 的枚举名不同、取值相同，`D3D9Adapter.cpp` 与 `Adapter.cpp` 分别用 `static_assert` 对各自的 SDK 枚举。
- D3D9 与 D3D11 的最低精度结构字段次序不同：D3D9 是先顶点后像素，D3D11 的 `D3D11_DDI_SHADER_MIN_PRECISION_SUPPORT_DATA` 是先像素后其余阶段。两项取值相同，次序不影响应答，`D3D9Adapter.cpp` 仍对 D3D9 结构的字段偏移做 `static_assert`。
- 47～49（多平面叠加）不经这一节的判定：47、49 由 `D3D9Mpo.cpp` 回答，48 返回 `E_NOTIMPL`，见上文流程第 3 步。
- 现状：开发板上运行时在哪些程序里查询这四类、传入的 `DataSize` 是多少，尚未取得；单测按 SDK 头的结构大小输入。

### 未知类型的记号位

记号位数组按进程共享，0 号位由越界值共用，类型值 1～51 各占一位（`TypeLogSlot`）。同一类型只输出一次 `GetCaps: unsupported type=… -> E_NOTIMPL`，之后只返回错误码。原因：未知类型在一次会话里会被运行时反复查询，逐次记录会写满日志文件。多平面叠加的两类不用这个记号位：它们按入口与原因各记一次拒绝行（`D3D9Mpo.cpp`）；类型 48 与未知类型共用这一组记号位。

### 并发

D3D9 的 DDI 在运行时的应用线程进来，两个线程同时命中同一未知类型时最多多输出一行日志，判定不受影响（与 D3D10/11 前端的限频记录同一口径）。

## D9-LOAD-CAPS-D3DC D3DCAPS9 与 D3D3 旧式能力

### D3DCAPS9

`D3D9FillCaps` 按字段写死能力值：主体是 WARP 的回答口径，叠加旧虚拟 WDDM 驱动见过的兼容位。三处与口径不同的例外，各有原因：

- `CLIPTLVERTS` 与 `CLIPPLANESCALEDPOINTS` 清零：POSITIONT 顶点的深度按收缩处理而不是裁剪，报告裁剪位会让运行时按裁剪语义送顶点。
- `TextureAddressCaps` 保留 `BORDER` 与 `MIRRORONCE`：当这两个位被单独或同时去掉时，Windows 10 的 D3D9 运行时在调用驱动入口之前就拒绝 `CreateDevice`。因此能力位保留；采样状态按 D3D9 的真语义换算（BORDER 用边框色、MIRRORONCE 用镜像截取）。
- `SrcBlendCaps` 报全部 16 位，`DestBlendCaps` 去掉 `BOTHSRCALPHA` 与 `BOTHINVSRCALPHA`。D3D9Ex 的双源混合两位 `D3DPBLENDCAPS_SRCCOLOR2`（0x00004000）与 `D3DPBLENDCAPS_INVSRCCOLOR2`（0x00008000） [SDK: shared/d3d9caps.h:405-406] 在两项里都报：四个混合因子状态都收这两个取值，实现见[渲染与采样状态](../../device/state/README.md#双源混合)。`BOTHSRCALPHA` 族同时决定源与目的两个因子，只对 `SRCBLEND` 有效，目的一项不报。`RasterCaps` 不报 `D3DPRASTERCAPS_WBUFFER`：`ZENABLE=D3DZB_USEW` 按 Z 缓冲工作。
- `MaxNpatchTessellationLevel` 写 1.0：补丁能力位没有时报告 0 会被运行时判为非法，Windows 按不小于 1.0 校验。

### D3D3 旧式能力

`GETD3D3CAPS` 的应答结构是 `D3DHAL_GLOBALDRIVERDATA` 布局。`d3dhal.h` 与 D3D9 头在同一工具链下冲突，布局定义私有收在 `D3D9Adapter.cpp`（`D3D9LegacyGlobalDriverData` 一族），用 `static_assert` 锁住各结构与偏移。`D3D9FillLegacyCaps` 从 `D3DCAPS9` 投影：过时标志按旧运行时的必填值写（浮点顶点、系统内存执行等），显存执行与显存变换顶点位清零。

### D3D7 扩展能力

`GETD3D7CAPS`（类型 11）的应答是 DX7 版 `D3DHAL_D3DEXTENDEDCAPS`（116 字节），布局按字段写死在 `D3D9Caps.h`（`D3D7ExtendedCaps`），原因同上。`MakeD3D7ExtendedCaps` 从 `D3DCAPS9` 投影：同名字段照搬，D3D9 才有的位按 DX7 的定义去掉，另报 DX7 的顶点雾位。当运行时为 D3D7 探测设备查询这一类型、驱动返回 `E_NOTIMPL` 时，运行时随即销毁那台探测设备（开发板实测）。投影规则的逐项说明见 [README](README.md#类型%2011%20的应答)。

## D9-LOAD-CAPS-FTAB 格式表与裁剪

### 满配表

`D3D9Caps.h` 的 `Formats` 表收 46 行满配 `FORMATOP`，Operations 与 Flip/Blt 采样掩码按 WARP 的回答口径，另加每行的 `pipe_format` 映射与 `PrivateFormatBitCount`。`AYUV`、`YUY2` 映射为 `PIPE_FORMAT_NONE`：gallium 没有这两种打包 YUV 格式，`Formats` 里的这两行整行裁掉；视频格式（NV12、P010、YUY2、AYUV）由 `D3D9VideoCaps.h` 的 `VideoFormats` 在裁剪后的表尾追加。

### 打开适配器时的裁剪

`D3D9Adapter.cpp` 的 `D3D9BuildFormatTable` 逐行处理：

1. 映射为 `PIPE_FORMAT_NONE` 的行整行去掉。
2. `D3D9PanSupport` 经 C 桥 `d3d10umd_pan10_format_row`（`PanFormatBridge.c`，直接包含 `pan_format.h`）从 v10 表读支持位：`pan_pipe_format_v10[f].hw` 的索引位（硬件能表示）、bind 位（采样、深度模板）、`pan_blendable_formats_v10[f].internal`（可混色），另取块大小（用于计算 tile buffer 占用）。编入 panfrost 以外的档（前端宏 `D3D10UMD_HAVE_PANFROST` 未定义）时没有 v10 表，全部按支持回答，退回满配口径。
3. `TrimOperations` 按绑定收窄 Operations：不能采样清纹理类位，不能混色清渲染目标类位，不能当深度模板清 Z 类位，硬件不能表示的行裁成 0；裁成 0 的整行去掉。
4. `TrimMsTypes` 计算该格式的采样位，与 WARP 信封取交集。

裁剪后 43 行。原因：报告了的位必须真能用。当驱动报告不能用的格式或操作位时，运行时会按能力创建资源与交换链，失败推迟到创建路径才暴露，程序看到的错误与能力表矛盾。

### 显示模式的两位成对

`FORMATOP_DISPLAYMODE` 与 `FORMATOP_3DACCELERATION` 只按满配表成对报，不按内核能扫的格式单独改写。D3D9 运行时的整表校验对"有 3DACCELERATION、没有 DISPLAYMODE"与"带 alpha 的格式有 3DACCELERATION"都停用整个 HAL，而且不调驱动、不说原因，失败表现为 `GetDeviceCaps(HAL)` 回 `D3DERR_NOTAVAILABLE`。只改一位的写法（清掉 `R5G6B5` 的 DISPLAYMODE、给 `A8R8G8B8` 加 DISPLAYMODE）在开发板上实测三个架构都建不成设备；两位按满配表成对报后，格式表与 WARP 的这两位逐格式相同。

### 打开适配器时自查

`D3D9BuildFormatTable` 建好表后用 `RuntimeFormatRule` 按运行时的五条规则查一遍，违反时写一次规则名、行号、格式与 `Operations`。规则取自反汇编电脑上的 x64 `d3d9.dll` 10.0.26100.9549 的校验循环；运行时的规则变了而本表没跟上时，自查未报告，退回开关仍能逐组对照。

### 退回开关

`RK_UMD_D3D9_CAPS_R1` 列出的组按 `D3D9CapsR1.h` 的退回表应答。退回表写成逐值的常量，而不是调用旧版函数：缺省应答以后再改，退回表的值也不跟着变。格式表在打开适配器时整张换成退回表；`D3DCAPS9`、查询类型与 Gamma 在 `D3D9GetCaps` 里按适配器记下的组位选。开关行同时写出四组的退回表与缺省应答差几项，板上不用另查哪一组真的换了值。

### BC 压缩纹理

BC1～3（DXT1～5）与 BC4（ATI1）的行保留纹理位：v10 表里这些格式有硬件格式与纹理特性位。板上能否正常使用 BC 纹理未验证；实际创建由资源路径的逐格式支持问答判定。

## D9-LOAD-CAPS-MSAA 多重采样与各向异性

### 每格式最大采样数

`PanTibSize` 按 panfrost 的 tile buffer 占用公式：可混色的非浮点格式恒占 4 字节（UNORM/sRGB 补位到 32 位），其余按块大小向上取 2 的幂。`Pan10MaxMsaa` 套 Mali-G610（v10）的参数：tile buffer 32 KiB（色） [参考: src/panfrost/model/pan_model.c:88]、颜色缓冲 8 个、最小 tile 16，公式为 `32768 / (8 × 占用 × 16)`，上限 16 [参考: src/panfrost/lib/pan_props.h:117-130]。

### 采样位

`TrimMsTypes` 从 4x 起收集：v10 不收 2x（panfrost 的 `panfrost_is_format_supported` 对 v12 之前的架构拒绝 2x [参考: src/gallium/drivers/panfrost/pan_screen.c:172-173]），有任意采样时置 NONMASKABLE 位。适配器级采样位 `Pan10AdapterMsTypes` 按颜色路径（可混色 UNORM 占 4 字节、最大采样数顶格 16）计算，与 WARP 信封取交集后为 NONMASKABLE+4x+8x。

### 各向异性

`ClampMaxAnisotropy` 把 panfrost 屏会报告的 `max_texture_anisotropy`（16，`panfrost_init_screen_caps` [参考: src/gallium/drivers/panfrost/pan_screen.c:941]）截到 1～16。能力表报告 16 时各向异性过滤位保持；上限不超过 1 时，`D3D9FillCaps` 清掉 `D3DPRASTERCAPS_ANISOTROPY` 与两组过滤位。

## 测试

单测八组输入的对照物见 [README](README.md#测试)。真表对照的实现：`pan_format.c` 按 `PAN_ARCH=10` 编进测试可执行档，与 DLL 里链的是同一份 v10 表；表声明按包含语言链接，C++ 测试单元经 `D3D9CapsPanBridge.c` 的桥函数取真表地址与 `pan_format_tib_size`。开发板实测的查询能力次序与各类型取值进了单测的比对一组。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力数据用编进 DLL 的静态表 | 能力查询在建设备之前，本项目每个设备才建一块屏，此时没有屏对象可查询；静态表与板上 v10 屏的能力同源（`pan_format.c` 按 `PAN_ARCH=10` 是同一份） | 建临时屏查询：打开适配器的路径上建屏开销大，且适配器可能根本没有设备 | `D3D9Caps.h` 文件头 |
| 满配表以 WARP 为口径 | D3D9 运行时按适配器校验驱动回答，WARP 是微软自己的软件适配器，作对照物最稳；从 WARP 的回答出发再按硬件收窄 | 自行拼能力集：缺失的位会让运行时按错误假设建设备 | `D3D9Adapter.cpp` 文件头注释 |
| 格式表按 panfrost 支持裁剪 | 报告了不能用的位时，运行时按能力创建资源与交换链，失败推迟到创建路径，错误与能力表矛盾 | 报告满配表 | `D3D9Adapter.cpp` 的 `D3D9BuildFormatTable` |
| 未知类型按类型只记一次日志 | 未知类型在一次会话里被反复查询，逐次记录会写满日志文件 | 逐次记录 | `D3D9Adapter.cpp` 的 `D3D9GetCaps` |
| 显示模式两位按满配表成对报 | 运行时对只有 3DACCELERATION 的行、带 alpha 又有 3DACCELERATION 的行都停用 HAL；成对报与 WARP 逐格式相同 | 按内核能扫的格式（21、22）单独改写 DISPLAYMODE：`R5G6B5` 留下孤立的 3DACCELERATION，开发板实测三个架构都建不成设备 | `D3D9Caps.h` 的 `RuntimeFormatRule`；反汇编 x64 `d3d9.dll` 10.0.26100.9549 |
| 打开适配器时按运行时规则自查格式表 | 运行时停用 HAL 时不调驱动、不说原因，自查行是板上唯一能看到的原因 | 不自查：每次停用都要上板逐组对照 | `D3D9Adapter.cpp` 的 `D3D9BuildFormatTable` |
| 退回开关按组换成逐值保留的旧应答 | 运行时不说哪一组出错，板上一次运行即可逐组对照；常量表不随缺省应答的修改漂移 | 整包回退：一次只能对照全部改动；按开关调旧版函数：旧函数一改，退回值跟着变 | `D3D9CapsR1.h` |
