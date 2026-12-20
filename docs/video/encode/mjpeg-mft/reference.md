# 硬件 MJPEG 解码 MFT 的注册值与工具

本文件逐项列出注册片段里的键与值、类型数组与属性仓的字节，以及生成与核对片段用的两个子命令。Media Foundation 对硬件解码 MFT 的规则、厂商做法与开发板读数见 [platform.md](platform.md)。

- 注册值由 `mjpgreg.h`（`mft/mjpgdec/mjpgreg.h`）的常量与函数给出，片段文本也由同一个文件拼装：`mjpgtool inf` 与 `mjpgtool infcheck` 取同一份表，入库的片段与核对用的期望值不会不一致。

## 常数

| 项 | 值 | 来源 |
|---|---|---|
| 类 CLSID | `{830A10CD-3452-5E08-8D94-ECE6B4B9323C}` | `uuid5(NAMESPACE_URL, "gpu-win:rk3588:mjpeg-decoder-mft")`，固定可复现；`StringFromGUID2` 的结果转成小写与大写两种文本 |
| 友好名，也是 `MFT_ENUM_HARDWARE_URL_Attribute` 的值 | `RK3588 Hardware MJPEG Decoder MFT` | URL 取友好名，与两个编码 MFT 同一口径（[MFT 注册](../registration/reference.md)的"注册值逐项"一节） |
| 注册厂商号 | `VEN_50434B52` | 开发板上 GPU 适配器的 DXGI `VendorId` 是 0x50434B52；与编码 MFT 同一取值，理由见[硬件 MFT](../hmft/platform.md)的"按适配器枚举"一节 |
| 类别 | `MFT_CATEGORY_VIDEO_DECODER` = `d6c02d4b-6833-45b4-971a-05a4b04bab91` | [SDK: um/mfapi.h:1867] |
| 注册标志（`MFTFlags`） | `0x00000004`（`MFT_ENUM_FLAG_HARDWARE`） | 注册时同步、异步、硬件三个标志互斥，硬件 MFT 只写硬件标志 [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:127] |
| 注册名（64 位视图，ARM64X 垫片） | `rk3588gpu_mjpgdec.dll` | 与同目录的两个实体 `rk3588gpu_mjpgdec_arm64.dll`、`rk3588gpu_mjpgdec_x64.dll` 同在一个驱动库目录 |
| 注册名（32 位视图） | `rk3588gpu_mjpgdec_x86.dll` | 纯 x86 实体，不经垫片：32 位进程装不进 ARM64X 映像 |
| 线程模型 | `Both` | 与 Intel 显卡 INF 的 MJPEG 解码 MFT 相同 [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1906] |

## 注册值逐项

`HKR` 指 GPU 适配器的软件键，`HKCR` 指全局的类注册。表里的标志是 `AddReg` 行的第 4 个字段。

| 子键 | 值名 | 标志 | 取值 |
|---|---|---|---|
| `Classes\CLSID\{<CLSID 大写>}\InprocServer32` | 缺省值 | `0x00000000` | `%13%\rk3588gpu_mjpgdec.dll`（`REG_SZ`，安装时换成驱动库目录里的全路径） |
| 同上 | `ThreadingModel` | `0x00000000` | `Both` |
| `MediaFoundation\Transforms\<CLSID 小写>` | 缺省值 | `0x00000000` | 友好名 |
| 同上 | `InputTypes` | `0x00000001` | 32 字节（一个 `MFT_REGISTER_TYPE_INFO`） |
| 同上 | `OutputTypes` | `0x00000001` | 64 字节（两个 `MFT_REGISTER_TYPE_INFO`） |
| 同上 | `Attributes` | `0x00000001` | 注册值属性仓的序列化，294 字节 |
| 同上 | `MFTFlags` | `0x00010001` | `0x00000004` |
| `MediaFoundation\Transforms\Categories\d6c02d4b-6833-45b4-971a-05a4b04bab91\<CLSID 小写>` | 无 | `0x00000010` | 只建键 |

片段有三节 `AddReg`。`[Mjpgdec_Device_AddReg]` 与 `[Mjpgdec_Global_AddReg]` 各 8 行（变换键、类别键与 COM 类）；`[Mjpgdec_WowDevice_AddReg]` 只有 2 行（32 位 COM 类）：

| 节 | 前缀 | COM 类键 | 变换键与类别键 | `InprocServer32` 的缺省值 | 注册名 |
|---|---|---|---|---|---|
| `[Mjpgdec_Device_AddReg]` | `HKR` | `Classes\CLSID\` | `MediaFoundation\Transforms\` | `0x00000000`（`REG_SZ`） | `rk3588gpu_mjpgdec.dll` |
| `[Mjpgdec_WowDevice_AddReg]` | `HKR` | `Classes\WOW6432Node\CLSID\` | 不写 | `0x00000000`（`REG_SZ`） | `rk3588gpu_mjpgdec_x86.dll` |
| `[Mjpgdec_Global_AddReg]` | `HKCR` | `CLSID\` | `MediaFoundation\Transforms\` | `0x00020000`（`REG_EXPAND_SZ`） | `rk3588gpu_mjpgdec.dll` |

- 两个 `HKR` 节写 GPU 适配器的软件键，驱动包只用这两节：设备相对的键能通过 `infverif /w`。`HKCR` 一节生成出来作对照，不写进任何 INF。
- 32 位视图只写 COM 类：两种位数的进程枚举的是不分位数的 `<A>\MediaFoundation\Transforms`，共用 `[Mjpgdec_Device_AddReg]` 那一份变换键与类别键；32 位进程激活时在 `<A>\Classes\WOW6432Node\CLSID` 找 COM 类。理由与开发板读数见 [../mft-x86/design.md](../mft-x86/design.md)的"32 位注册的位置与文件名"一节。
- 键名与取值照 Intel 显卡 INF 的 `[Mfx_mft_mjpgvd_64_AddReg]` 一节 [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1883-1921]；32 位一节不同：Intel 另写 `WOW6432Node\MediaFoundation` 一套（本机实测 32 位进程不读），本驱动只写 32 位 COM 类。与 Intel 不同的三处：`MFTFlags` 写 `0x00000004` 而不是 `0x00000006`（注册时三个标志互斥）；输出类型是 NV12、YUY2 两种，不写私有变体；只在 `MediaFoundation`、`Classes\CLSID` 与 `Classes\WOW6432Node\CLSID` 三处写，Intel 的 `HKR` 与 `HKCR` 两套都写。

## 类型数组的字节

每组是"主类型 GUID + 子类型 GUID"，各 32 字节，GUID 按内存次序：

| 数组 | 组数 | 内容 |
|---|---|---|
| `InputTypes` | 1 | 视频主类型加 MJPG，32 字节 |
| `OutputTypes` | 2 | 视频主类型加 NV12、视频主类型加 YUY2，64 字节，NV12 在前 |

- 视频主类型是 `{73646976-0000-0010-8000-00AA00389B71}`，字节 `76 69 64 73 00 00 10 00 80 00 00 AA 00 38 9B 71`。输入类型的 32 字节与 Intel 显卡 INF 的 `InputTypes` 逐字节相同 [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1908]。
- 子类型按 FOURCC 编码：MJPG 为 `47504A4D`、NV12 为 `3231564E`、YUY2 为 `32595559`。
- NV12 在前：NV12 对 4:2:0、4:2:2、4:4:4 与灰度四种采样都能由硬件直接输出；YUY2 只有 4:2:2 图能直接输出。分辨率与采样见 [JPEG 解码](../../d3d11-video/jpeg/reference.md)的"六个 profile 的采样与输出"一节。

## 属性仓的内容

注册值的属性仓有六项；MFT 运行时的属性仓（`GetAttributes`）是前五项，不带优先级：

| 属性 | GUID | 类型 | 取值 |
|---|---|---|---|
| `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute` | `{3AECB0CC-035B-4BCC-8185-2B8D551EF3AF}` | 字符串 | `VEN_50434B52` |
| `MFT_ENUM_HARDWARE_URL_Attribute` | `{2FB866AC-B078-4942-AB6C-003D05CDA674}` | 字符串 | `RK3588 Hardware MJPEG Decoder MFT` |
| `MF_SA_D3D11_AWARE` | `{206B4FC8-FCF9-4C51-AFE3-9764369E33A0}` | UINT32 | 1 |
| `MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE` | `{53476A11-3F13-49FB-AC42-EE2733C96741}` | UINT32 | 1 |
| `MF_TRANSFORM_ASYNC` | `{F81A699A-649A-497D-8C73-29F8FED6AD7A}` | UINT32 | 1 |
| `MFT_CODEC_MERIT_Attribute`（只在注册值里） | `{88A7CB15-7B07-4A34-9128-E64C6703C4D3}` | UINT32 | 0 |

GUID 见 SDK 的头文件：[SDK: um/mftransform.h:1618]、[SDK: um/mftransform.h:1633]、[SDK: um/mftransform.h:1640]、[SDK: um/mftransform.h:1647]、[SDK: um/mfapi.h:2182]、[SDK: um/mftransform.h:1656]。

优先级写 0 的理由：带 `MFT_ENUM_ADAPTER_LUID` 枚举解码器类别时，系统不列出没有优先级属性的硬件 MFT；写 0 以外的值时，没有 OPM 证书的 MFT 激活失败。读数见 [platform.md](platform.md) 的"按适配器枚举"一节。

序列化之后的字节：

- 8 字节头：`41 46 4D 49`（"AFMI"）加 4 字节项数（6）。
- 每项 32 字节：属性 GUID（16 字节，按内存次序）、4 字节类型（`0x13` 为 UINT32，`0x1F` 为字符串）、4 字节填充、8 字节值。UINT32 项的值在前 4 字节；字符串项是 4 字节字节数与 4 字节偏移，偏移从字节流的开头算。
- 项数组之后是字符串区：友好名 68 字节，厂商号 26 字节，因此共 8 + 6 × 32 + 68 + 26 = 294 字节。
- 项的次序是 Media Foundation 自己的次序，不是 `SetString`、`SetUINT32` 的调用次序：生成的字节里 `MF_SA_D3D11_AWARE` 在前、URL 与厂商号随后 [推断]。读回时按 GUID 查找，次序不影响取值。
- 字节一律取 `MFGetAttributesAsBlob` 的输出，不手写；`infcheck` 用 `MFInitAttributesFromBlob` 读回后再序列化，与注册值逐字节比较。
- 格式的依据是 Intel 显卡 INF 的 `Attributes` 值字节 [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1910] 与三个函数 [SDK: um/mfapi.h:1836]。

## 类型与属性

媒体类型的规则分两处：`mft/mjpgdec/mjpgtypes.h` 是纯逻辑（由输入宽高与输出子类型算几何、按输出流属性算样本池份数），`mft/mjpgdec/mjpgdec.c` 的 `SetInputType`、`SetOutputType`、`GetInputAvailableType`、`GetOutputAvailableType` 按这些规则判定与填属性。对象实现三个接口：`IMFTransform`、`IMFMediaEventGenerator`（转给 `MFCreateEventQueue` 建的队列）、`IMFShutdown`；`QueryInterface` 只认这三个与 `IUnknown`。

### 解锁

- 创建时在自身属性仓写五项（见本文件的"属性仓的内容"一节，不含只在注册值里的优先级）。
- 客户端在 `GetAttributes` 给出的属性仓上置 `MF_TRANSFORM_ASYNC_UNLOCK` = 1 解锁。解锁之前，除 `GetAttributes`、`GetInputAvailableType`、`GetStreamCount`、`GetStreamIDs` 外的 `IMFTransform` 方法返回 `MF_E_TRANSFORM_ASYNC_LOCKED`（`0xC00D6D77`）；解码器不享有编码器的 `GetOutputCurrentType`、`SetOutputType` 两项例外 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\asynchronous-mfts.md:180-187]。
- `Shutdown` 之后除 `GetShutdownStatus` 外的方法返回 `MF_E_SHUTDOWN`（`0xC00D3E85`）。`GetShutdownStatus` 在 `Shutdown` 之前回 `MF_E_INVALIDREQUEST`（`0xC00D36B2`）且不写 `*status`，之后回 `S_OK` 与 `MFSHUTDOWN_COMPLETED`：说明页规定关闭之前回这个码，而 `MFSHUTDOWN_STATUS` 只有 `INITIATED` 与 `COMPLETED` 两个取值，回 `INITIATED` 会被客户读成"正在关闭" [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfidl\nf-mfidl-imfshutdown-getshutdownstatus.md:88-105] [SDK: um/mfidl.h:7397-7401]。连续两次 `Shutdown` 不再写第二行汇总。

### 流

| 项 | 取值 |
|---|---|
| 流数 | 一个输入、一个输出，流号固定为 0 |
| `GetStreamIDs` | `E_NOTIMPL`（客户端用固定的 0） |
| `AddInputStreams`、`DeleteInputStream`、`SetOutputBounds`、`ProcessEvent` | `E_NOTIMPL` |
| 输入流信息 | `MFT_INPUT_STREAM_WHOLE_SAMPLES \| MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER`（`0x3`），`cbSize` = 0 |
| 输出流信息 | `MFT_OUTPUT_STREAM_WHOLE_SAMPLES \| MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER \| MFT_OUTPUT_STREAM_FIXED_SAMPLE_SIZE \| MFT_OUTPUT_STREAM_PROVIDES_SAMPLES`（`0x107`），`cbSize` = 当前输出类型的样本字节（未设输出类型时为 0） |

### 输入类型

可用类型一项：主类型视频、子类型 `MFVideoFormat_MJPG`。`SetInputType` 第一处不符即拒绝，返回 `MF_E_INVALIDMEDIATYPE`（`0xC00D36B4`），日志写字段与取值：

| 次序 | 条件 | 日志的字段 / 返回值 |
|---|---|---|
| 1 | `MF_MT_MAJOR_TYPE` 缺失或不是视频，`MF_MT_SUBTYPE` 缺失或不是 MJPG | `no-major-type`、`bad-major-type`、`no-subtype`、`bad-subtype` |
| 2 | `MF_MT_FRAME_SIZE` 缺失 | `no-frame-size` |
| 3 | 宽或高不在 16～4096（本驱动 D3D11 一侧的受理范围） | `bad-size`，写宽高 |
| 4 | `MF_MT_INTERLACE_MODE` 是 `FieldInterleavedUpperFirst`（3）、`FieldInterleavedLowerFirst`（4）、`FieldSingleUpper`（5）、`FieldSingleLower`（6） | `interlaced`，写取值 |
| 5 | 正在流化（`NOTIFY_BEGIN_STREAMING` 之后、`NOTIFY_END_STREAMING` 之前）且还有未取出的输出 | `busy`，返回 `MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING`（`0xC00D6D74`） |

- 不设 `MF_MT_INTERLACE_MODE`、`Unknown`（0）、`Progressive`（2）、`MixedInterlaceOrProgressive`（7）都收下 [SDK: um/mfobjects.h:2986]：每个样本按一张逐行图解，样本里的第二张图由解析的 `SecondImage` 认出。
- 拒收按场的四种：两场一个样本的 MJPEG 要按隔行把两张图交错写进一帧，D3D11 的输出视图不能表达加倍的行距。拒收后拓扑选系统自带的解码器。
- `MFT_SET_TYPE_TEST_ONLY`（`0x1`）时只判定、不改状态 [SDK: um/mftransform.h:147]。
- D3D11 能力的判定（找解码 profile 与配置）在 `SetInputType` 末尾由解码引擎接手；本 MFT 的类文件留一个返回"可用"的调用点。

### 输出类型

输入类型设好之后才有可用类型（之前返回 `MF_E_TRANSFORM_TYPE_NOT_SET`，`0xC00D6D60`）。第 0 项 NV12，第 1 项 YUY2（设备不报 4:2:2 输出时不给这一项），第 2 项起返回 `MF_E_NO_MORE_TYPES`（`0xC00D36B9`）。`SetOutputType` 只收与可用类型的子类型、尺寸相同的类型。

每种输出类型的属性：

| 属性 | 取值 |
|---|---|
| `MF_MT_MAJOR_TYPE`、`MF_MT_SUBTYPE` | 视频、NV12 或 YUY2 |
| `MF_MT_FRAME_SIZE` | `w2` × `h2`：输入的宽高按 2 向上取整，NV12 与 YUY2 的纹理要求偶数尺寸 |
| `MF_MT_FRAME_RATE` | 取输入类型的；输入没有时不设 |
| `MF_MT_PIXEL_ASPECT_RATIO` | 取输入类型的；输入没有时 1:1 |
| `MF_MT_INTERLACE_MODE` | `MFVideoInterlace_Progressive` |
| `MF_MT_ALL_SAMPLES_INDEPENDENT`、`MF_MT_FIXED_SIZE_SAMPLES` | 1 |
| `MF_MT_DEFAULT_STRIDE`、`MF_MT_SAMPLE_SIZE` | 下表：NV12 行距 `w2`、样本 `w2*h2*3/2`；YUY2 行距 `2*w2`、样本 `2*w2*h2` |
| `MF_MT_MINIMUM_DISPLAY_APERTURE` | 宽或高为奇数时设，为输入的宽 × 高；属性是 BLOB，内容为 16 字节的 `MFVideoArea`（`OffsetX`、`OffsetY` 为 0，`Area.cx`、`Area.cy` 为输入的宽高）[SDK: um/mfapi.h:3227][SDK: um/mfobjects.h:3148-3159] |
| `MF_MT_VIDEO_NOMINAL_RANGE` | `MFNominalRange_0_255` |
| `MF_MT_YUV_MATRIX` | `MFVideoTransferMatrix_BT601` |

- 全范围 BT.601：JFIF 的 YCbCr 是全范围 BT.601（ITU-T T.871），硬件原样输出解出的样值，不做范围转换。
- NV12 在前：NV12 对 4:2:0、4:2:2、4:4:4 与灰度四种采样都能由硬件直接输出；YUY2 只有 4:2:2 图能直接输出。

几何的取值（单测的期望值由 `typesizes.py` 计算）：

| 宽×高 | 受理 | w2×h2 | 显示孔径 | NV12 行距 | NV12 样本字节 | YUY2 行距 | YUY2 样本字节 |
|---|---|---|---|---|---|---|---|
| 16×16 | 是 | 16×16 | 不设 | 16 | 384 | 32 | 512 |
| 227×149 | 是 | 228×150 | 227×149 | 228 | 51300 | 456 | 68400 |
| 200×300 | 是 | 200×300 | 不设 | 200 | 90000 | 400 | 120000 |
| 468×156 | 是 | 468×156 | 不设 | 468 | 109512 | 936 | 146016 |
| 807×538 | 是 | 808×538 | 807×538 | 808 | 652056 | 1616 | 869408 |
| 1280×720 | 是 | 1280×720 | 不设 | 1280 | 1382400 | 2560 | 1843200 |
| 1920×1080 | 是 | 1920×1080 | 不设 | 1920 | 3110400 | 3840 | 4147200 |
| 4096×4096 | 是 | 4096×4096 | 不设 | 4096 | 25165824 | 8192 | 33554432 |
| 15×16、16×4097、4097×4096 | 否（`MF_E_INVALIDMEDIATYPE`） | — | — | — | — | — | — |

### 样本池份数

输出纹理池的份数 `N = clamp(m, 3, 32) + 2`：`m` 取输出流属性仓里的 `MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT_PROGRESSIVE`，没有时取 `MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT`，都没有时 `m` = 4。多出的 2 份是本 MFT 自己的：一份正在解码，一份已解完等待取走。

| `..._PROGRESSIVE` | `MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT` | `m` | `N` |
|---|---|---|---|
| 不设 | 不设 | 4 | 6 |
| 不设 | 1 | 1 | 5 |
| 不设 | 3 | 3 | 5 |
| 不设 | 10 | 10 | 12 |
| 不设 | 40 | 40 | 34 |
| 2 | 10 | 2 | 5 |
| 8 | 不设 | 8 | 10 |
| 0 | 不设 | 0 | 5 |

- 份数的上下限取说明页给的 3～32 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\supporting-direct3d-11-video-decoding-in-media-foundation.md:88-106]。

### `ProcessMessage` 的状态

| 消息 | 状态与返回值 |
|---|---|
| `MFT_MESSAGE_SET_D3D_MANAGER` | 存下设备管理器（`ulParam` 为空时释放）；正在流化时返回 `MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING`（唯一的例外是设备丢失、已发 `MEError`、已停止要输入之后客户交来**另一份**管理器：放行，清掉已报过 `MEError` 的标记，客户重新设输入与输出类型（`SetInputType` 按新管理器重开设备，`SetOutputType` 这时才建得出池）、池按新设备重建之后恢复要输入；同一份管理器在流化中重交照旧被拒）；换管理器时丢掉待取输出与挂起帧、关掉设备 |
| `NOTIFY_BEGIN_STREAMING`、`NOTIFY_END_STREAMING`、`NOTIFY_END_OF_STREAM`、`COMMAND_FLUSH`、`COMMAND_DRAIN`、`COMMAND_MARKER` | 改状态并按下面的表中"异步处理"的规则发事件（开始流之后发需要输入，排空完发 `METransformDrainComplete`，标记发 `METransformMarker`） |
| `NOTIFY_START_OF_STREAM` | 输入或输出类型未设时返回 `MF_E_TRANSFORM_TYPE_NOT_SET`；成功后置"可要输入"并发一个需要输入，同时清掉"设备丢失已报过 `MEError`"的标记（此后再次丢失时再报一次）；客户换设备之后恢复要输入的第二个触发就是这条消息 |
| `COMMAND_TICK`、`NOTIFY_RELEASE_RESOURCES`、`NOTIFY_REACQUIRE_RESOURCES` | `S_OK`，不改状态 |

## 日志行

文件与详细开关见[本模块的 README](README.md)。

- 每行格式 `mjpgdec[<进程号>:<线程号>] <入口>: <内容>`。拒绝与丢帧另在行尾写 ` (reason: <原因>)`：同一"入口 + 原因"只写第一行，其后只计数，汇总时以 `count: <入口> <原因> x<次数>` 列出（登记表 256 项）。
- 内容用英文；HRESULT 一律写 `0x%08lX`（例如 `0x80004005`；`MF_E_UNSUPPORTED_D3D_TYPE` 写成 `0xC00D6D76`）。丢帧的原因行写对象（子类型与宽高）与字段、取值。
- 汇总行在 `Shutdown` 与 DLL 卸载时写一次：`summary: frames_in=<n> decoded=<n> dropped=<n> format_changes=<n> device_changes=<n>`。
- 详细行（`RK_MJPGDEC_VERBOSE` = 1 或 `C:\rock5t\tmp\rk_mjpgdec_verbose.txt` 存在时写）不写盘；关键行与原因行写盘。

| 入口 | 行 | 何时写 | 内容与字段 |
|---|---|---|---|
| `SetInputType` | `d3d-open`、`d3d-caps` | 有设备管理器而打不开设备，或设备不收这一帧 | HRESULT；能力行的读数（`luid`、`mjpeg`、`nv12`、`yuy2`、`configs`、`size`） |
| `SetInputType` | `no-major-type`、`bad-major-type`、`no-subtype`、`bad-subtype`、`no-frame-size`、`bad-size`、`interlaced`、`busy` | 输入类型的第一处不符 | 主类型或子类型的 GUID 文本、帧的宽高与受理范围、隔行方式取值、待取的输出个数 |
| `SetInputType` | 关键行 `input type set: MJPG <宽>x<高> interlace=<取值>` | 接受输入类型之后 | 宽高与隔行方式 |
| `SetOutputType` | `no-yuy2`、`no-nv12`、`usage`、`pool`、`bad-frame-size` 等 | 输出类型的第一处不符或建池失败 | 子类型、帧宽高、`MF_SA_D3D11_USAGE` 的取值、池的宽高与 HRESULT |
| `SetOutputType` | 关键行 `output type set: <子类型> <宽>x<高> stride=<字节> sample=<字节>` | 接受输出类型之后 | 子类型、纹理宽高、行距与样本字节 |
| `SetOutputType` | `suspended-decode`、`suspended-no-slot`、`suspended-slot-buffer`、`suspended-no-sample` | 解挂起的那一帧失败（`suspended-slot-buffer`：空闲槽全都备不好媒体缓冲，这一帧没有解、丢掉） | 挂起帧的宽高、池的槽数、HRESULT |
| `ProcessMessage` | 关键行 `D3D manager set` / `cleared`、`start of stream`、`end of stream: no need input until the next start of stream`、`drain: ...`、`flush: ...` | 每条改变状态的消息 | 排空与清空时的待取输出个数 |
| `ProcessMessage` | `no-media-type`、`d3d-manager-while-streaming`、`bad-d3d-manager` | 消息被拒 | 输入与输出类型是否已设、HRESULT |
| `ProcessInput` | 详细行 `need input sent: <空闲槽> of <总槽> slot(s) free` | 发 `METransformNeedInput` 时 | 池的空闲槽与总槽数 |
| `ProcessInput` | 关键行 `formatchange old=<子类型> <宽>x<高> new=<子类型> <宽>x<高>` | 尺寸或采样变化挂起一帧时 | 旧的输出子类型与输入宽高、新输入宽高按 2 取整后的宽高；`format_changes` 加 1 |
| `ProcessInput` | `drop-parse` | JPEG 头被拒 | `drop: the JPEG header is rejected at <字段>=<取值>`，字段与取值见"JPEG 头解析与丢帧原因"一节 |
| `ProcessInput` | `drop-buffer`、`drop-lock`、`drop-no-slot`、`drop-slot-buffer`、`drop-decode`、`drop-no-sample` | 这一帧被丢掉（`drop-slot-buffer`：空闲槽全都备不好媒体缓冲，这一帧不解） | HRESULT、池的槽数；`dropped` 加 1，下一个输出设不连续 |
| `ProcessInput` | `second-image` | 样本的 EOI 之后还有一张图 | 只解第一张，不按丢帧算 |
| `ProcessInput` | `device-changed` | 更换设备后重开、能力检查或建池失败 | `the <子类型> output is unavailable after device replacement: MEError hr=0x...`；`device_changes` 由引擎计数 |
| `ProcessInput` | 详细行 `<子类型> <宽>x<高> decoded into slot <槽> (pending output <个数>)` | 一帧解码成功 | 子类型、宽高、槽号与待取个数 |
| `ProcessOutput` | 关键行 `format change: the <子类型> output of <宽>x<高> is no longer available, ...` | 把 `MF_E_TRANSFORM_STREAM_CHANGE` 交给客户 | 新的输入宽高 |
| `ProcessOutput` | 关键行 `drain complete: the waiting outputs are gone` | 排空时最后一个输出交出 | 下一个输出设不连续 |
| `ProcessOutput` | `no-output`、`client-sample`、`no-buffer` | 取出被拒 | 返回 `E_UNEXPECTED` 或 `E_INVALIDARG` 的原因 |
| `ProcessOutput` | `null-pointer` | `pOutputSamples` 或 `pdwStatus` 为空 | 返回 `E_POINTER`；写出两个参数各是 `NULL` 还是 `set`，状态不变 |
| `MjdTestDevice` | 关键行 `the DXGI device changed (luid=<高>-<低>): closing and reopening`、`device rebuilt: ...`、`reopen-failed`、`caps-changed`、`output-type-changed`、`pool-failed` | 每帧之前 `TestDevice` | 适配器 LUID、新旧能力读数、当前输出格式与尺寸、HRESULT |
| `MjdDecode` | `begin-frame`、`get-buffer`、`buffer-too-small`、`release-buffer`、`submit-failed`、`end-frame`、`create-view`、`no-output-view`、`no-allocator`、`no-buffer`、`create-sample`、`add-buffer`、`set-allocator` | 一帧的某一步失败（后五个是交出新样本的各步；`no-buffer` 是交出时槽里没有缓冲，取槽时已备好，正常不出现） | 步骤名、缓冲名与大小、profile 与宽高、槽号与池代号、HRESULT |
| `MjdDecode` | `device-change-no-slot`；关键行 `the device changed: the frame moves from slot <旧> of pool <旧代号> to slot <新> of pool <新代号>` | 解码时设备换过、池已重建 | 旧槽与旧池代号、新池代号与槽数；新池没有空槽时这一帧丢掉 |
| `MjdPoolCreate`、`MjdPoolAcquire` | 关键行 `pool ...`、`pool-full` | 建池与取槽 | 池代号、份数、宽高、格式与绑定标志；没有空闲槽时的总槽数 |
| `MjdPoolAcquire` | `create-surface-buffer`、`no-buffer` | 取到的空闲槽里没有缓冲（上一个样本归还时没带回本层的缓冲），按该层重建失败；`no-buffer` 只在单测的测试池（没有纹理）出现 | 层号与池代号、`MFCreateDXGISurfaceBuffer` 的 HRESULT 与缓冲是否为空；该槽保持空闲，取槽接着试下一个空闲槽，全都失败时这一帧丢掉 |
| `MjdSampleGone` | `foreign-buffer` | 归还的样本装着的不是该槽那一层的缓冲（下游换过缓冲） | 槽号、池代号、不符的一项（`QueryInterface(IMFDXGIBuffer) hr`、`GetResource` 的 HRESULT、`resource`、`GetSubresourceIndex` 的 HRESULT、`subresource index`；测试池是缓冲地址）与读到的值、应有的值；那块缓冲放掉，下次取槽重建本层缓冲 |
| `Shutdown` | 关键行 `event queue shut down`、`summary: ...` | 第一次关闭 | 汇总计数；汇总行只在第一次 `Shutdown` 时写 |
| `Shutdown` | 关键行 `the own device was not back after <毫秒> ms and <次数> reopen attempt(s): the wait ends with the shutdown` | 关闭时自建设备还没有回来 | 从丢失起等了多少毫秒、一共试了几次重开；关闭之后定时器不再重试 |
| `GetShutdownStatus` | `not-shutdown` | 关闭之前调用 | 返回 `MF_E_INVALIDREQUEST`，`*status` 不写；同一进程只写一行 |
| `MjdReopenOwnDevice` | 关键行 `the own device was lost (adapter <序号>, luid=<高>-<低>, hr=0x<HRESULT>, removed reason 0x<HRESULT>): closing and reopening`（原因 `lost`：同一进程只写第一次，之后只计数，汇总行 `count: MjdReopenOwnDevice lost x<次数>`）；`reopen-failed`：`the own device could not be reopened (step=<select\|open\|caps\|pool>, hr=0x<HRESULT>): the next attempt waits 1000 ms`；`own device reopened on adapter <序号> (luid=<高>-<低>, render 或 type unknown) after <毫秒> ms and <次数> attempt(s): pool <代号> with <份数> slot(s)`；`client-device` | 设备丢失之后重开自建设备：丢失的那一帧当场试一次，之后由定时器每隔 1000 ms 试一次（见 design.md 的"设备丢失"一节） | `hr` 是触发这次重开的那个失败的 HRESULT，`removed reason` 是 `GetDeviceRemovedReason` 的返回值（设备已经关着时写 `0x00000000`）；失败的一步是 `select`（选适配器）、`open`（建设备）、`caps`（读能力）、`pool`（建池）；重开成功的一行写出新的序号与 LUID、从丢失起等了多少毫秒、一共试了几次（含成功的这一次）；`lost` 与 `reopen-failed` 只第一次写整行、其后计数，汇总行的 `count: MjdReopenOwnDevice reopen-failed x<次数>` 即失败的尝试数；`client-device` 是用客户的设备管理器时被拒（`E_INVALIDARG`） |
| `MjsOpenOwnDevice`、`MjsPickAdapter` | `not-render`：`adapter <序号> (luid=<高>-<低>) is skipped: KMTQAITYPE_ADAPTERTYPE type=0x<类型位> RenderSupported=<0\|1> IndirectDisplayDevice=<0\|1>`；`type-unknown`：`adapter <序号> (luid=<高>-<低>): KMTQAITYPE_ADAPTERTYPE could not be read (status=0x<NTSTATUS>); it stays a candidate`；关键行 `own device opened on adapter <序号> (luid=<高>-<低>, render 或 type unknown) for MJPEG <宽>x<高>` | 自建设备选适配器时（见 design.md 的"设备"一节） | 被排除的适配器不建设备：`type` 是 `D3DKMT_ADAPTERTYPE` 的值，两位各写出取值；类型查询失败时写出 NTSTATUS，该适配器仍是候选；`not-render` 与 `type-unknown` 各只写第一次、其后计数 |
| `MjdReopenOwnDevice` | `output-changed`：`the own device came back without the current output (step=<select\|open\|caps\|pool>, hr=0x<HRESULT>, mjpeg=<位> nv12=<位> yuy2=<0\|1> on luid=<高>-<低>): MEError hr=0xC00D6D76 sent once, no more need input until the client negotiates again` | 重开失败属于"设备回来了，不再给出当前输出"一类时（见 design.md 的"设备丢失"一节） | 失败的一步与 HRESULT、这一次的 MJPEG 能力读数与 LUID；客户面发一次 `MEError`（`MF_E_UNSUPPORTED_D3D_TYPE`）并停止要输入，这一行只写第一次 |
| `MjsReopenOwnDevice` | `luid-gone` | 重开时客户写的 `MFT_ENUM_ADAPTER_LUID` 已经不在（设备重启之后 LUID 会变） | 旧的 LUID 与探测的适配器数；退回按 DXGI 次序选第一个满足的 |
| `ProcessInput` | `device-lost`、`drop-device-closed` | 用客户的设备管理器时遇到设备丢失；自建设备关着而这一帧的当场重开没有成功 | 输出子类型、这一步的 HRESULT 与 `MEError` 的状态（`MEError hr=<设备失效码>`，见 [design.md](design.md) 的"设备丢失"一节；一次 `MEError` 之后停止要输入）；`drop-device-closed` 写重开的 HRESULT 与 `no need input until the retry brings it back`（之后停止要输入，等定时器重开成功）；两者都只第一次写整行、其后计数 |

## `mjpgtool inf`

```
out\mft\<时间>\x64\mjpgtool.exe inf
```

- 把片段写到标准输出，退出码 0。输出只有片段本身：英文注释头 10 行、空行、`[Mjpgdec_Device_AddReg]` 节 8 行、空行、`[Mjpgdec_WowDevice_AddReg]` 节 2 行、空行、`[Mjpgdec_Global_AddReg]` 节 8 行、空行、删除节 5 行。行尾只有 `\n`（程序把标准输出切到二进制模式）。
- 入库的片段用本命令生成，重定向到 `driver\rk3588gpu-mjpgdec-addreg.inf`：

  ```
  out\mft\<时间>\x64\mjpgtool.exe inf > driver\rk3588gpu-mjpgdec-addreg.inf
  ```

- 片段只含可打印 ASCII，最长的一行是 `Attributes` 行，未超过 4096 个字符。
- 不写注册表，不需要管理员。

## `mjpgtool infcheck`

```
out\mft\<时间>\x64\mjpgtool.exe infcheck driver\rk3588gpu-mjpgdec-addreg.inf
```

退出码 0 表示全部核对通过，1 表示失败。每项一行 `check <项>: ok` 或 `check <项>: FAIL <第一处不符>`；文本不一致时另打印第一处不同处的行号与两边的整行。末行 `mjpgtool infcheck: PASS (<n> checks)` 或 `mjpgtool infcheck: FAIL (<第一处不符>)`。

| 项 | 内容 |
|---|---|
| `text-matches-file` | 重新生成的文本与文件逐字节相同（两边都去掉 `\r`）；逐行比较之外另断言两段的总字节数相同、末尾都是 `\n`，不同时写出第一处不同处的行号，字节数或末尾换行不符时写 `byte length` |
| `sections` | 注释头在前，四个节头各出现一次，顺序是 `[Mjpgdec_Device_AddReg]`、`[Mjpgdec_WowDevice_AddReg]`、`[Mjpgdec_Global_AddReg]`、`[Mjpgdec_Device_DelReg]` |
| `ascii` | 文件只含可打印 ASCII 与 `\n` |
| `line-length` | 每行不超过 4096 个字符 |
| `blob-size` | 注册值属性仓 294 字节 |
| `blob-header` | 开头 8 字节是 `41 46 4D 49 06 00 00 00` |
| `blob-roundtrip` | 读回后 6 项齐全、厂商号与 URL 正确、三个 UINT32 都是 1、优先级是 0，再序列化与原字节相同 |
| `runtime-attributes` | MFT 运行时的属性仓 5 项，没有优先级属性 |
| `input-types` | 32 字节，与视频主类型加 MJPG 的字节相同 |
| `output-types` | 64 字节，与视频主类型加 NV12、YUY2 的字节相同 |
| `mftflags-lines` | `[Mjpgdec_Device_AddReg]` 与 `[Mjpgdec_Global_AddReg]` 各 1 行，共 2 行，都是 `0x00010001,0x00000004`；32 位节 0 行 |
| `inprocserver32-lines` | 3 行：`HKR` 两节用 `REG_SZ`、`HKCR` 一节用 `REG_EXPAND_SZ`，32 位一节指向 `rk3588gpu_mjpgdec_x86.dll` |
| `transform-name-lines` | `[Mjpgdec_Device_AddReg]` 与 `[Mjpgdec_Global_AddReg]` 各 1 行变换键的缺省值，取值是友好名 |
| `delreg-keys` | 删除节 5 行：64 位设备节的每个子键（含 `InprocServer32` 的父键）各一次，32 位节只有它的父键（`Classes\WOW6432Node\CLSID\{...}`），叶子键在父键之前 |
| `reference-blob` | 从本机注册取一个真实的硬件解码变换，`MFInitAttributesFromBlob` 读回后再序列化与原字节相同；本机没有这样的变换时打印 `skip` |

`reference-blob` 只读 `HKCR\MediaFoundation\Transforms\Categories\d6c02d4b-6833-45b4-971a-05a4b04bab91` 下的键（`RegOpenKeyExW` 带 `KEY_READ`），不写注册表。它取第一个 `MFTFlags` 含 `0x00000004` 且写了 `Attributes` 的变换。电脑上的读数是 Intel 的 MJPEG 解码 MFT：

```
check reference-blob: ok (00c69f81-0524-48c0-a353-4dd9d54f9a6e)
```

`skip` 行不计入 `checks` 的数目，也不算失败。

## 缺省 INF 删去的键

片段最后一节 `[Mjpgdec_Device_DelReg]` 有 5 行，每行只写前缀与子键（不写值名与标志，删除整个子键），COM 类键先列它的 `\InprocServer32`、再列父键。这一节不被任何驱动包引用（基础 INF 从来不引用它，`tools\build.ps1` 的 mjpgdec 核对还要求装出的 INF 里 `DelReg       = Mjpgdec_Device_DelReg` 一行与 `[Mjpgdec_Device_DelReg]` 一节都是 0），所以它是备用的死文本；编码 MFT 那边真正生效的删除节两个视图都只列父键一行，不要把这一节的次序照搬过去。

```
HKR,MediaFoundation\Transforms\Categories\d6c02d4b-6833-45b4-971a-05a4b04bab91\830a10cd-3452-5e08-8d94-ece6b4b9323c
HKR,MediaFoundation\Transforms\830a10cd-3452-5e08-8d94-ece6b4b9323c
HKR,Classes\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}\InprocServer32
HKR,Classes\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}
HKR,Classes\WOW6432Node\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}
```

- 前 4 个键是 64 位设备节各行子键的去重集合（3 个）加上 `InprocServer32` 键的父键 `Classes\CLSID\{<CLSID 大写>}`。
- 第 5 个键是 32 位视图的 COM 类：删除它的父键即连 `InprocServer32` 一起删去。32 位节不再写变换键与类别键，没有别的 32 位键。
- 不删空的父键 `MediaFoundation`、`MediaFoundation\Transforms`、`Categories\d6c02d4b-…`、`Classes\CLSID`：其他组件可能在这些键下有条目，空键不列出 MFT。理由与编码 MFT 的删除节相同，见 `driver\rk3588gpu.inf` 的 `[Hmft_Device_DelReg]` 一节前的注释。
- 删除节只在注册片段里保留，供需要删去旧包注册的场合；基础 INF 不使用它：本 MFT 随基础包，`[Gpu_Device.NT]` 引用两节注册，不引用删除节。删除键与注册键只在生成器里定义一处。

## 打包

本 MFT 随基础包，release 与 dev 两档都带，不需要生成驱动包开关，也不另出包。`tools/build.ps1` 每出一包依次做五件事：

1. 现编三个架构：`mft/build-mft.ps1 -Arch arm64|x64|x86 -FileVersion <包版本> -OutDir out/mft/<时间>-pkg`。该脚本在 `-OutDir` 之后再拼 `<arch>`，三份产物落在 `out/mft/<时间>-pkg/{arm64,x64,x86}/`。`-FileVersion` 把版本资源盖成包版本：x86 实体由 INF 直接注册、不经垫片，版本只能在编译时盖（编码 MFT 的 x86 实体由 mesa 出，打包时改不了）。三份的机器类型对、五个导出逐条相同、0 警告，任一不符即停止。
2. `wddm/` 四个文件：`rk3588gpu_mjpgdec.dll`（ARM64X 垫片，`umdfwd/build-umdfwd.ps1 -Kind mft` 从 `umdfwd/mftshim.c` 现编；原生视图装 `rk3588gpu_mjpgdec_arm64.dll`，ARM64EC 视图装 `rk3588gpu_mjpgdec_x64.dll`）、三份实体。x86 实体按包内名直接拷入，不经垫片。
3. 注册写在仓库的 `driver/rk3588gpu.inf` 里：`[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 各四行，`[Gpu_Device.NT]` 有 `AddReg       = Mjpgdec_Device_AddReg,Mjpgdec_WowDevice_AddReg` 一行，`[Gpu_Software_AddReg]` 有四个专利开关 `HKR,,<名>,0x00010003,1`，文件里有两节 AddReg（节头与条目按 `driver/rk3588gpu-mjpgdec-addreg.inf` 原样）。本脚本不改写 INF，也不写任何 DelReg 或删除节。
4. 探针 `mjpgprobe.exe` 三架构进包：ARM64 在包根、x64 在 `probe-x64/`、x86 在 `probe-x86/`；缺一份即停止。
5. `build-info.txt` 记四个文件的 SHA256 与来源（三份实体另记 `source.txt` 的提交与 `FileVersion`）、两节注册与三个探针。

`-WithHmft` 同给时，编码 MFT 的改写（`Convert-HmftInf`）只动编码 MFT 自己的行与节，MJPEG 的行与节原样保留；次序是 D3D12 → 编码 MFT。

生成驱动包核对：`wddm\` 的四个文件名在 `[SourceDisksFiles]` 里各一行 `<名> = 1`、在 `[Gpu_CopyFiles]` 里各一行文件名；垫片的两个视图与同目录实体逐个相同；`AddReg` 一行恰好一次、`DelReg = Mjpgdec_Device_DelReg` 0 次、两个节头各恰好一次、四个专利开关各一行值为 1；盖章的 INF 仍是 ASCII。硬件编码 MFT 仍由 `-WithHmft` 选，它的 DelReg 与 `[Hmft_Device_DelReg]` 等到基础包也带 D3D12 用户态驱动之后再改为注册。

## JPEG 头解析与丢帧原因

`mft/mjpgdec/mjpgparse.h` 走一遍码流的标记，填 DXVA 的三个 MJPEG 结构，并判定这张图硬件收不收。纯逻辑：只依赖 C 标准头、`<windows.h>` 与 `<dxva.h>`，不分配内存、不写日志、不访问设备。两个函数：

| 函数 | 用途 |
|---|---|
| `int MjpParse(const uint8_t *buf, uint32_t len, MJP_FRAME *f, MJP_REJECT *why)` | 解析一张图。通过回 1；拒绝回 0，`why` 的 `Field` 与 `Value` 是原因 |
| `const GUID *MjpProfile(uint32_t sampling)` | 采样（`MJP_SAMP_*`）到 `D3D11_DECODER_PROFILE_MJPEG_VLD_*` 的映射 |

`MJP_FRAME` 给出 `Pp`（`DXVA_PicParams_MJPEG`）、`Qm`（`DXVA_QMatrix_MJPEG`）、`Huff`（`DXVA_HuffmanTable_MJPEG`）、`HaveQm`、`HaveHuff`、`Width`、`Height`、`Components`、`Sampling`、`Bytes` 与 `SecondImage`。三个结构在 `dxva.h` 的 `#pragma pack(1)` 区内，字节数是 64、512、2,176，32 位与 64 位相同（单测按 `sizeof` 锁定）[SDK: um/dxva.h:1824]。

### 走读规则

与 `mesa/tests/vdecprobe/vdecprobe_jpeg.h` 的 `VpjParse` 相同：

- DQT 按表号 `Tq` 原样（Z 字形次序）写进 `Qm.quantvals[Tq]`：8 位表按字节、16 位表按大端两字节。
- DHT 按类别 `Tc` 与表号 `Th` 写 `Huff.bits_dc/table_dc[Th]` 或 `bits_ac/table_ac[Th]`。码流里没有 DHT 时 `HaveHuff` 为 0，不交这一份：加速器按 T.81 附录 K 的缺省表解 [参考: ext-src\ms-learn-dxva-legacy\ns-dxva-dxva_huffmantable_mjpeg.md]。
- SOF 取尺寸、精度、分量号、采样因子与量化表号；DRI 取 `restartInterval`。分量号必须唯一，采样因子各为 1～4，量化表号为 0～3。扫描中的重启标记前允许连续的填充字节 `FF`。
- 单扫描的 SOS 段长（含长度字段）必须是 `6 + 2 × 分量数`。扫描必须逐个列出帧中的全部分量，各一次。SOF0 的 DC、AC 表号各为 0～1，SOF1 各为 0～3。顺序 DCT 的 `Ss/Se/AhAl` 为 `0/63/0`。拒绝时记录 `componentId`、`sosLength`、`sosComponents`、`sosId`、`sosTables` 或 `sosSpectral` 与对应值，采样和量化表号沿用 `sampling` 和 `table`。[参考: ext-src\itu-t81-w3c\itu-t81.pdf，附录 B 表 B.2、B.3]
- `Pp.scanOffset[k]` 是第 k 个 SOS 标记（`FF DA`）在码流里的偏移；`Pp.scanSize[k]` 到这一扫描的熵编码段之后的下一个标记为止。最多记 4 个扫描，再多的只计入第 10 步的扫描数。
- `Pp.statusReportFeedbackNumber` 由解码引擎按帧填写，本函数填 0。

### 交给解码器的码流

与 `VpjParse` 的两处不同之一：`Bytes` 截到第一个 EOI（`FF D9` 两字节含在内），最后一个扫描的 `scanSize` 也按这一段算。

- 摄像头的样本常在 EOI 之后补零或再跟一张图，交给解码器的码流不带这些字节。`jpeg-20242` 从 EOI 起共 8 字节（标记之后 6 字节），`Bytes` 因此是 34972，`scanSize[0]` 是 34379。
- EOI 之后紧接着又是 `FF D8` 时 `SecondImage` 为 1，只解第一张。
- 没有 EOI 时 `Bytes` 等于输入长度；D3D11 一侧在码流块的余量里补 `FF D9`，补不进去按 `STREAM_TAIL` 拒绝（[JPEG 解码](../../d3d11-video/jpeg/design.md)的"落点容量"一节）。

### 采样到解码 profile

| 采样 | 条件 | `MjpProfile` | 说明 |
|---|---|---|---|
| `MJP_SAMP_420` | 三分量，Cb、Cr 为 1x1，Y 为 2x2 | `D3D11_DECODER_PROFILE_MJPEG_VLD_420` | |
| `MJP_SAMP_422` | 三分量，Cb、Cr 为 1x1，Y 为 2x1 | `_MJPEG_VLD_422` | 只有它能输出 YUY2（[JPEG 解码](../../d3d11-video/jpeg/reference.md)的"六个 profile 的采样与输出"一节） |
| `MJP_SAMP_444` | 三分量，Cb、Cr 为 1x1，Y 为 1x1 | `_MJPEG_VLD_444` | |
| `MJP_SAMP_GRAY` | 一分量 | `_MJPEG_VLD_420` | 色度由 D3D11 一侧填 `0x80` |

三个 profile 的 GUID 值照 SDK `um/d3d11.h` 的 `D3D11_DECODER_PROFILE_MJPEG_VLD_*` 本地固化 [SDK: um/d3d11.h:10078]：解析与解码引擎都不必链 d3d11 的 GUID 数据。`_4444` 不用，硬件没有四分量输出。

### 判定次序

第一处不符即拒绝；表里是 `MJP_REJECT` 的 `Field` 与 `Value`。调用方（异步处理）把它们写进日志的拒绝行，同一字段与取值只写第一次、其后计数。

| 次序 | 条件 | `Field` | `Value` |
|---|---|---|---|
| 1 | 开头不是 `FF D8` | `soi` | 前两字节（大端；长度不足两字节时缺的字节按 0 计） |
| 2 | 段长小于 2 或超出缓冲；标记缺长度字节；等标记的位置不是 `FF`；DQT/DHT 的表数据放不下；DHT 的类别不是 0 或 1 | `segment` | 标记的第二字节（不是标记时取该处的字节） |
| 3 | 没有 SOF，或 SOF 不是 `0xC0`、`0xC1` | `sof` | SOF 标记的第二字节；没有 SOF 为 0 |
| 4 | 精度不是 8 | `bitDepth` | 精度 |
| 5 | 分量数不是 1 或 3 | `components` | 分量数 |
| 6 | 三分量时 Cb、Cr 不是 1x1，或 Y 不是 2x2、2x1、1x1 | `sampling` | `(H<<4)\|V`：先取 Cb，再取 Cr，最后取 Y |
| 7 | 宽或高不在 16～4096 | `size` | 越界的那一个 |
| 8 | DQT 的 `Tq` 大于 3，或 DHT 的 `Th` 大于 3 | `table` | 表号 |
| 9 | 没有 SOS | `sos` | 0 |
| 10 | 扫描数大于 1 | `scans` | 扫描数 |

- SOF 类型最先判：算术编码（`0xC9`）与渐进（`0xC2`）的其余字段没有意义，不必再走。
- 尺寸在采样之后判：日志先写更根本的原因，尺寸问题留给下一轮。
- 这几条判定的受理范围与 D3D11 一侧相同：尺寸两个方向各 16～4096、基线 8 位、一个扫描（[JPEG 解码](../../d3d11-video/jpeg/reference.md)的第 2 节与"库的原因码"一节）。`VpjParse` 把这些留给寄存器库判，本函数在交给解码器之前拒。
- `table` 与结构问题在走读时产生，按上面的次序排到第 8 步与第 2 步：表号越界不影响其余字段的解析，因此先记下来，等前面各步都通过再报。

单测对这些图的核对：十张解码图与 `VpjParse` 逐字节对照，四张拒绝图核字段与取值。
