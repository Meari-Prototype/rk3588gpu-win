# 硬件 MJPEG 解码 MFT 的测试：探针 mjpgprobe、电脑自测与开发板判据

本文件说明硬件 MJPEG 解码 MFT 的探针 `mjpgprobe` 的用法与输出行、电脑上的自测与读数，以及开发板上的判据与验证记录。注册值、类型与属性见 [reference.md](reference.md)；分层、线程与锁见 [design.md](design.md)；Media Foundation 的规则与厂商做法见 [platform.md](platform.md)。

## 探针 mjpgprobe

探针在 `mesa/tests/mjpgprobe/mjpgprobe.c`，产物是 `mesa/tests/out/<架构>/mjpgprobe.exe`，三架构都编。三种用法：装本驱动的解码 MFT（直接载入 DLL 或经系统枚举激活）送入内置的 JPEG 图并与 WIC 在 CPU 上解出的结果比 PSNR；写一个 MJPEG 的 AVI 交给 Source Reader，看系统给这条流选了哪个解码器；枚举或读取摄像头。不开窗口、不绘制任何内容、不写注册表；输出全部是英文，注释是中文。

用到的东西都是现成的：

| 来源 | 用途 |
|---|---|
| `mesa/tests/vdecprobe/vdecprobe_jpeg.h`（定义 `VDECPROBE_JPEG_PURE` 与 `VDECPROBE_JPEG_WIC`） | 十张解码图与四张拒绝图的字节、JPEG 头解析（`VpjParse`）、WIC 的平面 Y/Cb/Cr 参照（`VpjWicDecode`）与 PSNR 的算术（`VpjSse`、`VpjPsnr`） |
| `mesa/tests/common/adapterpick.h` | 选本驱动的适配器（先看适配器类型，再看名字与厂商号） |
| `mft/mjpgdec/mjpgreg.h` | 本 MFT 的 CLSID、友好名与输入输出类型，与注册片段是同一份表 |
| SDK 的 `um/mfreadwrite.h`、`um/mfidl.h` | `IMFSourceReader`、`IMFSourceReaderEx`、`MFEnumDeviceSources`、`MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 与 `MF_SOURCE_READER_D3D_MANAGER` |
| SDK 的 `um/vfw.h`、`wingdi.h` | 写 AVI 用的 `MainAVIHeader`、`AVIStreamHeader`、`AVIINDEXENTRY`、`BITMAPINFOHEADER` 与 `AVIF_HASINDEX`、`AVIIF_KEYFRAME` |

一帧输出的 PSNR 判定照 `vdecprobe_jpeg.h` 的 `VpjJudgeNv12` 在探针里另写一份：那个函数在 `vdecprobe_jpeg.h` 的设备段（`#ifndef VDECPROBE_JPEG_PURE` 之内），定义纯逻辑段时取不到。

### 构建

在 `rk3588gpu-win` 仓库根目录运行。`-Src` 指向含 Vulkan 头的 mesa 源码树（探针不使用它，脚本用它核对头文件存在）。

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only mjpgprobe -Src <mesa 源码树>
```

末行 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64`。`-Arch arm64` 与 `-Arch x86` 同形（`machine=ARM64`、`machine=X86`），产物分别到 `mesa\tests\out\arm64\` 与 `mesa\tests\out\x86\`。

依赖的 DLL 只有系统 DLL：`KERNEL32`、`MFPlat`、`ole32`、`dxgi`、`d3d11`、`GDI32` 与 `api-ms-win-crt-*`。WIC 的解码器经 COM 按 CLSID 建，不链 `windowscodecs` 导入库；Source Reader 与设备枚举的入口（`MFReadWrite.dll`、`mf.dll`）在运行时按名字取，不进导入表。

### 用法

```
mjpgprobe.exe list [-activate]
mjpgprobe.exe (-dll <MFT 的 DLL 全路径> | -enum) [-manager d3d11|none] [-adapter <DXGI 序号>]
               [-out nv12|yuy2] [-image <名>|all] [-frames <n>] [-sizechange] [-tolerate-loss]
mjpgprobe.exe -selftest
mjpgprobe.exe -sourcereader [-manager d3d11|none] [-adapter <DXGI 序号>] [-frames <n>] [-expect-ours]
mjpgprobe.exe -camera (-list | [-manager d3d11|none] [-adapter <DXGI 序号>] [-frames <n>] [-expect-ours])
```

缺省值：`-manager d3d11`、`-out nv12`、`-image jpeg-testorig`；`-sourcereader` 写 30 帧、`-camera` 读 120 帧。退出码 0 表示末行 `mjpgprobe: PASS`，1 表示 `mjpgprobe: FAIL`，2 表示命令行错误。

| 选项 | 作用 |
|---|---|
| `-dll` | `LoadLibraryW` 载入全路径，取 `DllGetClassObject` 与 `IClassFactory` 实例化，不经 COM 注册。用于电脑自测。 |
| `-enum` | 在选定的适配器上以 `MFTEnum2`（`0x44`，输入 {视频, MJPG}）枚举，按本 MFT 的 CLSID 找一项再 `ActivateObject`。用于开发板判据，前提是驱动包已注册该 MFT。 |
| `-sourcereader` | 在 `%TEMP%` 下写一个 MJPEG 的 AVI，经 Source Reader 读回、认出选中的解码器。见"Source Reader 模式"。 |
| `-camera` | 枚举视频采集设备；`-list` 只列设备，其余读帧。见"摄像头模式"。 |
| `-list` | 只与 `-camera` 连用：列出设备与原生类型里有没有 `MFVideoFormat_MJPG`，不读帧。 |
| `-expect-ours` | 只与 `-sourcereader`、`-camera` 连用：要求选中的解码器是本 MFT 的友好名，否则判 FAIL（判据第 7、8 步只按原样记录这一结果）。 |
| `-tolerate-loss` | 只在解码模式且带 `-frames` 时有效：把自己当作客户容忍设备丢失，丢掉的帧只记账，客户设备丢了就重建设备，第一次丢失之后取回 30 帧就停止送帧、转去排空，末尾写 `TEST tdr-recover` 一行。见"设备丢失的容忍"一节。别的组合按命令行错误处理（退出码 2）。 |
| `-selftest` | 不建设备、不激活 MFT，只核对设备丢失的容忍用到的三个纯函数，末行 `mjpgprobe: PASS (mode=selftest checks=<n>)`。不带其它选项。 |

- `-manager d3d11`：在选定的适配器上以 `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` 建设备，对 `ID3D10Multithread` 打开多线程保护，`MFCreateDXGIDeviceManager` 加 `ResetDevice`，再以 `MFT_MESSAGE_SET_D3D_MANAGER` 交给 MFT。`-sourcereader` 与 `-camera` 模式下这个设备管理器经 `MF_SOURCE_READER_D3D_MANAGER` 交给 Source Reader。
- `-manager none`：不建设备、不交设备管理器。此时用不用 D3D11 由 MFT 自己决定，探针只在读回输出时按样本走的路径取设备；`-sourcereader` 与 `-camera` 模式下 Source Reader 仍按 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 选 MFT。
- `-adapter <序号>`：用 DXGI 枚举到的序号；不给时按 `adapterpick.h` 选，没有本驱动的适配器（电脑上是别家显卡）时取第一个非软件适配器，并在那样的适配器上记 SKIP。
- `-image <名>|all`：一张内置图，或 `all`（十张解码图之后运行四张拒绝图）。图名是 `vdecprobe_jpeg_vectors.h` 里的名字（`jpeg-testorig`、`jpeg-ticket267` 等），也可以去掉 `jpeg-` 前缀。
- `-frames <n>`：在解码模式里把选定的图重复送 n 次，只核首尾两帧的 PSNR 与帧数；`-sourcereader` 里是写进 AVI 的帧数；`-camera` 里是读的帧数。解码模式下不能与 `-image all` 同用。
- `-sizechange`：依次送 `jpeg-ticket267`（1280×720）与 `jpeg-testorig`（227×149），核 `FORMATCHANGE` 一行。不能与 `-image all` 同用。

### 子命令 `list`

不写注册表，电脑与开发板都可运行。类别 `MFT_CATEGORY_VIDEO_DECODER`。

1. `MFTEnumEx` 以输入类型 {视频, `MFVideoFormat_MJPG`}、不限输出类型，依次用两组标志：`0x4`（硬件）与 `0x44`（加排序）。
2. 用 DXGI 列出全部适配器，每个一行 `ADAPTER index=<序号> vendor=<厂商号> luid=<高位>:<低位> desc="<说明>"`。
3. 对每个适配器用 `MFTEnum2` 带 `MFT_ENUM_ADAPTER_LUID` 运行下表五组。后三组用来在一次运行里分开三种原因：输入类型的匹配、"缺省排除"一类的标志、注册内容。

| `filter` | 标志 | 输入类型 | 输出类型 | 用途 |
|---|---|---|---|---|
| `in` | `0x4` | MJPG | 不限 | 应用的常见写法 |
| `in` | `0x44` | MJPG | 不限 | 同上加排序；`-enum` 用这一组 |
| `null` | `0x4` | 不限 | 不限 | 看输入类型的匹配是否排除本 MFT |
| `out` | `0x4` | 不限 | NV12 | 看按输出类型能否找到 |
| `in-all` | `0x3F`（`MFT_ENUM_FLAG_ALL`：同步、异步、硬件、需解锁、本进程注册、仅转码，不排序） | MJPG | 不限 | 放开全部"缺省排除"一类的标志 |

判读：五组都是 `count=0` 而 `MFTEnumEx` 列出本 MFT 时，原因在注册内容而不在探针的写法；只有 `null` 或 `out` 列出时，原因在输入类型的匹配；只有 `in-all` 列出时，原因在某个"缺省排除"标志。系统按适配器枚举解码器的条件见 [platform.md](platform.md) 的"按适配器枚举"一节。

每个结果一行，字段与 `hmftprobe list` 相同：

| 字段 | 取值 |
|---|---|
| 第 1 个词 | `MFTEnumEx` 或 `MFTEnum2` |
| `flags` | 枚举标志 |
| `adapter` | `MFTEnum2` 用的适配器 LUID；`MFTEnumEx` 写 `-` |
| `filter` | 这一组的名字：`in`、`null`、`out`、`in-all`（见上表） |
| `idx` | 在结果里的序号 |
| `name`、`clsid`、`vendor`、`url` | 友好名、`MFT_TRANSFORM_CLSID_Attribute`、`MFT_ENUM_HARDWARE_VENDOR_ID_Attribute`、`MFT_ENUM_HARDWARE_URL_Attribute` |
| `merit` | `MFT_CODEC_MERIT_Attribute`；没有时写 `absent` |
| `luid` | 激活对象上的 `MFT_ENUM_ADAPTER_LUID`；没有时写 `absent` |
| `tflags` | `MF_TRANSFORM_FLAGS_Attribute`，即注册时的标志 |
| 行尾 ` OURS` | 该结果是本 MFT（按 CLSID 或友好名认） |

每次枚举之后一行 `SUMMARY <函数> flags=<标志> adapter=<LUID|-> filter=<组名> count=<个数> hr=<HRESULT>`。`-activate` 对每个结果 `ActivateObject` 并写一行 `  activate hr=<HRESULT>`，最后 `ShutdownObject`；不设 `MF_TRANSFORM_ASYNC_UNLOCK`，不调用其它 `IMFTransform` 方法，因此不会开始解码。末行 `RESULT: <枚举次数> enumeration(s), <结果行数> MFT line(s)`，其后再一行 `mjpgprobe: PASS (mode=list enumerations=<次数> mfts=<行数>)`。

### 解码模式

驱动次序：

1. 读属性仓的 `MF_TRANSFORM_ASYNC`，置 `MF_TRANSFORM_ASYNC_UNLOCK`；不是异步 MFT 时判失败（探针只驱动异步硬件 MFT）。
2. `QueryInterface` 取 `IMFMediaEventGenerator`。
3. `-manager d3d11` 时发 `MFT_MESSAGE_SET_D3D_MANAGER`。
4. `SetInputType`：视频、MJPG、尺寸取图的 SOF（`VpjParse` 的宽高）、逐行、30 帧每秒。
5. `SetOutputType`：按 `-out` 取 4:2:0 与 4:2:2 两种可用类型里的那一项。`-out yuy2` 在 4:2:0 图或设备不报 4:2:2 输出时取不到 YUY2，此时改设第 0 项 NV12 并打印一行 `FORMATCHANGE`。
6. `NOTIFY_BEGIN_STREAMING`、`NOTIFY_START_OF_STREAM`。
7. 事件循环：收到 `METransformNeedInput` 送一帧（`ProcessInput`），收到 `METransformHaveOutput` 取一帧（`ProcessOutput`）。取输出时到达的 `METransformNeedInput` 先记下，留给下一帧，因为异步 MFT 的 `ProcessInput` 只对应未应答的计数。
8. `ProcessOutput` 返回 `MF_E_TRANSFORM_STREAM_CHANGE` 时按当前输入类型的尺寸只重设输出类型（输入类型不重设，MFT 已经把新尺寸记进它的输入类型），由 `SetOutput` 打印 `FORMATCHANGE`，再把这一帧取回来。
9. 全部工作项运行完发 `NOTIFY_END_OF_STREAM` 与 `COMMAND_DRAIN`，等 `METransformDrainComplete`。

换图时输入尺寸变了就先设新的输入类型（异步 MFT 的 `MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE` 必须是 TRUE，客户端可以在流化中改输入类型），再设输出类型；两处都成功之后打印一行 `FORMATCHANGE old=<子类型> <宽>x<高> new=<子类型> <宽>x<高>`，宽高用输入的（判据写的是图从 1280×720 改为 227×149）。输出子类型与请求的不同时（`-out yuy2` 回落 NV12）也写这一行。

### 设备丢失的容忍

不带 `-tolerate-loss` 时探针按"送一帧、取一帧"严格运行：等这一帧的输出时 5 秒没有事件就判失败。GPU 设备重启（TDR 与整卡重启）之后 MFT 必然丢掉正在解的那一帧，随后发的需要输入不会被用上，因此这一步只看得到 `the MFT sent no event within 5000 ms`。带 `-tolerate-loss` 时探针把自己当作客户处理这件事：丢掉的帧只记账，客户设备丢了就重建设备。自建设备还没有回来时本 MFT 停止要输入、由定时器每秒重试（[design.md](design.md) 的"设备丢失"一节），这段时间没有事件是正常的，因此单次等事件的上限放宽到 25 秒（`PRB_TDR_EVENT_MS`，比按进度计时的看门狗短 5 秒，超时仍由等事件的一步写出是哪一步没来）。

第一次丢失之后取回 30 帧（`PRB_TDR_AFTER_FRAMES`，等于样本时间的帧率，即一秒的码流）就不再送帧、转去排空，末尾判定看其中最后一帧；`-frames` 只是上限。这个数没有出处，只为看出恢复之后连续出帧，又不让一轮把 `-frames` 全部送完：开发板实测每帧约 0.33～0.45 秒，1200 帧要跑 400 秒以上。是否接着送帧由纯函数 `PrbTdrKeepSending` 判定，`-selftest` 核对。这一项结束时写 `INFO <项名>: <送出> of <上限> frame(s) sent, <n> taken after the first loss (the run stops at 30), <n> dropped by the loss tolerance, every taken frame was compared`。

判定是 `mjpgprobe.c` 的纯函数 `PrbTdrDecide`（输入当前状态与一个事件，输出要走哪个分支），表的每一行都有 `-selftest` 用例：

| 状态 | 事件 | 动作 |
|---|---|---|
| 等这一帧的输出 | 到达 `METransformNeedInput` | 这一帧计为丢弃，送下一帧。依据：本 MFT 一次只在途一帧，输出未取走时不发需要输入（[design.md](design.md) 的"异步处理"一节） |
| 等这一帧的输出 | 建暂存纹理或 `Map` 失败，HRESULT 是四个 DXGI 设备失效码之一，或客户设备的 `GetDeviceRemovedReason` 回失败码 | 这一帧计为丢弃；客户设备丢失，重建设备（`-manager none` 时没有可重建的设备，只丢这一帧等 MFT 自己重开） |
| 等这一帧的输出 | 上一行以外的失败（例如 `E_FAIL`） | 判失败，与不带 `-tolerate-loss` 时相同 |
| 任一 | `MEError`，状态是四个 DXGI 设备失效码之一 | 尚未重建时先重建设备（`-manager d3d11`），然后发 `MFT_MESSAGE_COMMAND_FLUSH` 与 `MFT_MESSAGE_NOTIFY_START_OF_STREAM`，继续送帧 |
| 任一 | `MEError`，状态是其他值（例如 `MF_E_UNSUPPORTED_D3D_TYPE`） | 判失败 |
| 已收到过一个 `MEError` | 又一个 `MEError` | 判失败 |

客户设备的重建只在 `-manager d3d11` 下发生：重新枚举适配器、按 `adapterpick.h` 选一个（重启之后本 GPU 的 LUID 会变，开发板实测由 `00000000:00CA069A` 变为 `00000000:00CCFCCA`）、照 `-manager d3d11` 的做法建带视频标志的设备并对 `ID3D10Multithread` 打开保护，以原来的 `token` 对同一份设备管理器 `ResetDevice`，再放掉旧设备。建设备失败（设备还没有回来），或枚举里还没有本驱动的适配器（这时不拿第一个非软件适配器凑数，那一台上建出来的设备解不了本驱动的码流）时，都按一次失败处理、每隔 1 秒再试，整段从开始重建起最多 30 秒（`PRB_LOOP_MS`）。读回输出按纹理自己的设备建暂存纹理，重建之后自然用新设备。

`-selftest` 不建设备、不激活 MFT，只核对 `PrbTdrDecide`、末尾判定的纯函数 `PrbTdrJudge` 与 `PrbTdrKeepSending`：上表的每一行、四个 DXGI 设备失效码各一例、开发板实测的 `0x887A0005`（重启之后建暂存纹理时收到）与 `0xC00D6D76`（开发板实测，`SetInputType` 被拒时的返回码）按原样输入；`PrbTdrKeepSending` 核对丢失之前、取回 29 帧与 30 帧、开发板实测的 454 帧（客户管理器那一轮恢复之后仍在送帧的读数）与不带 `-tolerate-loss` 五例。末行的 `checks=<n>` 是检查项数。

### Source Reader 模式

在 `%TEMP%` 下写一个 MJPEG 的 AVI，经系统的 AVI File Source 与 Source Reader 读回。没有摄像头时，这条路径检查的是系统给 MJPEG 流选了哪个解码器。AVI 的块结构：

| 块 | 内容 |
|---|---|
| `RIFF 'AVI '` | 形式类型 |
| `LIST hdrl`（数据长度 200） | `avih`（56 字节主头）、`LIST strl`（数据长度 124：`strh` 64 字节流头、`strf` 40 字节 `BITMAPINFOHEADER`） |
| `LIST movi` | `-frames` 个 `00dc` 块，每块是 8 字节块头加帧长的同一张 `jpeg-ticket267` 的字节 |
| `idx1` | 每帧一项 16 字节，`dwFlags` = `AVIIF_KEYFRAME`，偏移相对 `movi` 标识（第一项是 4） |

缺省 30 帧、30 帧每秒（`strh.dwScale` = 1、`dwRate` = 30）；每块对齐到偶数字节，码流为奇数时补一个 0。`strh.fccHandler` 与 `strf.biCompression` 都是 `MJPG`，`avih.dwFlags` 带 `AVIF_HASINDEX`。用完删除该文件。块结构与头常量取 SDK 的 `um/vfw.h` 与 `wingdi.h`。`strh` 是 64 字节：`vfw.h` 的 `AVIStreamHeader` 用 `RECT rcFrame`，比 AVI 参考的四个 `short` 多 8 字节，`strl` 与 `hdrl` 相应是 124 与 200；探针用 SDK 的结构，不自己拼 56 字节版本。`RIFF` 的大小字段是文件长度减 8：形式类型 4 字节加 `hdrl`、`movi`、`idx1` 三个块（各自带 8 字节块头）。

驱动次序：

1. `MFCreateSourceReaderFromURL` 打开该文件，属性 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` = 1；`-manager d3d11` 时另给 `MF_SOURCE_READER_D3D_MANAGER`。
2. 只选第一个视频流；`GetNativeMediaType(第一个视频流, 0)` 作为源的原生类型，打印 `INPUTTYPE` 一行。
3. 该流的输出类型设成 NV12，帧尺寸取原生类型；`IMFSourceReaderEx::GetTransformForStream(第一个视频流, 0)` 取链上的第 0 个变换，读它的 `MFT_ENUM_HARDWARE_URL_Attribute`（没有时写 `software`）。
4. 同步 `ReadSample` 读到流尾，打印 `SOURCEREADER decoder=… frames=…`。

判据：读回的帧数等于写入的帧数；第一帧与 WIC 比 PSNR（亮度与色度都不低于 40 dB）；`-expect-ours` 时解码器是本 MFT 的友好名。测试项是 `sourcereader-frames`、`sourcereader-psnr` 与（只加 `-expect-ours` 时）`sourcereader-decoder`。

`MFReadWrite.dll` 的两个建读者入口与 `mf.dll` 的 `MFEnumDeviceSources` 在运行时按名字取，不链 `mfreadwrite.lib` 与 `mf.lib`；程序的导入表因此只多系统 DLL。

### 摄像头模式

`MFEnumDeviceSources` 按 `MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE` = `MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID` 枚举视频采集设备，每个设备 `ActivateObject` 取 `IMFMediaSource`，再建 Source Reader 读原生类型。

- `-list`：每个设备一行 `CAMERA device="…" mjpg=<0|1> types=<n>`；一个设备都没有时一行 `CAMERA none`，测试项 `camera-list` 记 SKIP，退出码 0。
- 不带 `-list`：取第一个原生类型里有 `MFVideoFormat_MJPG` 的设备，`SetNativeMediaType` 设成尺寸最大的那一项 MJPG，再打印 `INPUTTYPE`、输出类型设 NV12、认解码器，读 `-frames` 帧（缺省 120，按摄像头自己的帧率到达，每读到一帧续一次看门狗的期限），打印 `CAMERA decoder=… frames=… size=…`。没有这样的设备时测试项 `camera-frames` 记 SKIP。画面只读进内存，不显示。

判据：读回的帧数等于请求的帧数；`-expect-ours` 同 Source Reader 模式（测试项 `camera-decoder`）。摄像头画面没有参照图，不比 PSNR。

### 输出行

| 行 | 内容 |
|---|---|
| `ADAPTER` | 适配器表与选法结论（理由与 `adapterpick.h` 的短语相同） |
| `MANAGER` | `kind=d3d11 feature_level=<等级>` 或 `kind=none`；解码模式交了设备管理器时另写一行 MFT 是否收下 |
| `ACTIVATE` | `mode=dll|enum clsid=<CLSID> hr=<HRESULT>` |
| `SETUP` | 激活成功而 `SetInputType` 被拒时写 `SETUP setinput hr=<HRESULT>`；激活失败不写这一行（原因在 `ACTIVATE` 行与末行） |
| `INPUTTYPE` | 源交给解码 MFT 的原生类型：`subtype=<子类型> size=<宽>x<高> interlace=<MF_MT_INTERLACE_MODE 或 absent> rate=<分子>/<分母 或 absent>`，只在 Source Reader 与摄像头两种模式打印 |
| `SOURCEREADER` | `decoder=<选中的解码器的 MFT_ENUM_HARDWARE_URL_Attribute，没有时 software> frames=<读回的帧数>` |
| `CAMERA` | 列表时每个设备一行 `device="<友好名>" mjpg=<0|1> types=<原生类型数>`（没有设备时一行 `CAMERA none`）；读帧时 `decoder=<同 SOURCEREADER> frames=<读回的帧数> size=<宽>x<高>` |
| `FORMATCHANGE` | 输入尺寸或输出子类型变化，见"解码模式"一节 |
| `LOSS` | 带 `-tolerate-loss` 时一次设备丢失：`LOSS frame=<帧号> kind=<dropped\|client-device\|meerror> hr=0x<HRESULT>`。每一类第一次出现时写一行，之后只计数（计数在 `INFO tdr` 行里）。`frame` 是这一次丢失的那一帧的序号（已送出的帧数，从 1 起），`hr` 是触发它的 HRESULT |
| `RECOVER` | 带 `-tolerate-loss` 时的恢复：`RECOVER client device rebuilt on adapter <序号> luid=<高>:<低> after <毫秒> ms (<次数> attempt(s)), ResetDevice hr=0x<HRESULT>`；发过清空与开始流时另写一行 `RECOVER flush and start of stream sent after MEError` |
| `INFO tdr` | 带 `-tolerate-loss` 时的汇总：`INFO tdr: first_loss_frame=<帧号> first_kind=<…> dropped=<n> meerror=<n> client_rebuilt=<0\|1> outputs_after_loss=<n> gap_ms=<毫秒>`。`gap_ms` 是第一次丢失到丢失之后的第一个输出的毫秒数，没有取回输出时是 0 |
| `INFO` | 适配器选法、输出类型的实际取值与请求值、每帧输出的几何与 PSNR、被跳过的工作项、排空后的帧数 |
| `TEST <名>: PASS|FAIL|SKIP (<原因>)` | 一项的结论；PASS 行没有原因 |

测试项的名字：解码图写 `decode-<图名>`（如 `decode-jpeg-testorig`）；拒绝图写 `reject-<图名去掉 jpeg-reject- 的部分>`（如 `reject-arith`；`-image all` 的四项是 `reject-arith`、`reject-12bit`、`reject-progressive`、`reject-truncated`）；`-sizechange` 写 `sizechange-jpeg-ticket267` 与 `sizechange-jpeg-testorig`；另有 `drain`（排空完成）、`counts`（送入与取出的帧数，只在全部工作项运行完时写）与 `tdr-recover`（带 `-tolerate-loss` 时的丢失与恢复判定）。`-sourcereader` 写 `sourcereader-frames`、`sourcereader-psnr`、`sourcereader-decoder`；`-camera` 写 `camera-list`（只 `-list` 时）、`camera-frames`、`camera-decoder`。

末行 `mjpgprobe: PASS (tests=<项数> fail=0 skip=<跳过数>)` 或 `mjpgprobe: FAIL (<第一处原因>)`。

### 核对项

| 项 | 内容 |
|---|---|
| 输出读回 | 样本的缓冲带 `IMFDXGIBuffer` 时取 `ID3D11Texture2D`，用纹理自己的设备建暂存纹理、`CopySubresourceRegion`、`Map` 读整块；否则按 `IMFMediaBuffer::Lock` 读系统内存，行距取输出类型的 `MF_MT_DEFAULT_STRIDE` |
| PSNR | 亮度与色度都不低于 40 dB 判通过。色度取相邻两行平均与左上取样两种算法中较高的一个，两个读数都写进 `INFO`，因为硬件转 4:2:0 用哪种没有资料 |
| 灰度图 | `jpeg-gray` 只比亮度，另要求色度字节全为 0x80（`T.81` 的色度填充） |
| YUY2 输出 | 先换成 NV12 的排法（亮度取偶数字节，色度取相邻两行平均）再比 |
| 拒绝图 | 先送拒绝图，再送一张 `jpeg-testorig` 正常图；这一对只许有一次输出，且与正常图比 PSNR。多一次或少一次由 `counts` 一项露出来 |
| `counts` | 送入帧数、取出帧数与各工作项期望的输出数之和相等，拒绝图那一帧不计入期望。带 `-tolerate-loss` 时改为按"取回数加丢弃数等于送入数"判，原因行写 `dropped=` |
| `tdr-recover` | 带 `-tolerate-loss` 时的判定，纯函数 `PrbTdrJudge` 按下列次序取第一条成立的：没有出现任何丢失（失败，原因 `no device loss was seen (the GPU restart did not land within the run)`）；丢失之后没有取回任何输出（失败）；`MEError` 多于 1 个（失败）；最后一帧的 PSNR 不过（失败，门槛沿用 40 dB）；其余通过。丢失只有在 MFT 丢掉一帧或报 `MEError` 时才算：重启没有落在解码中途时这一项判失败 |
| 帧数 | `-frames n` 只核首帧与末帧的 PSNR 和总帧数；中间帧只计数 |

### 失败、超时与 SKIP

- 每次等事件的上限 5 秒（`MF_EVENT_FLAG_NO_WAIT` 轮询，带 `-tolerate-loss` 时 25 秒，见"设备丢失的容忍"一节）；整个解码循环的上限 30 秒，由看门狗线程按阶段限时，超时写 `mjpgprobe: FAIL (<阶段> did not finish within the time limit: frames_in=<n> frames_out=<n>)` 并结束进程。看门狗同时是 `GetEvent`、`ProcessOutput`、`Release` 这类没有超时参数的调用停止响应时的最后一道处理。
- 带 `-tolerate-loss` 时看门狗按进度计时：每送出或取回一帧就把当前工作项的期限从这一刻起重新算 30 秒。原因：判据的两步要等重启落在解码中途、再等设备回来并取回 30 帧，按开发板实测每帧约 0.33～0.45 秒的速度各要跑约 30 秒以上，超过"整项 30 秒"的上限。客户设备的重建另有一段自己的 30 秒上限（见"设备丢失的容忍"一节）。
- 每一处失败写一行原因（方法名、字段与取值或 HRESULT）：`SetInputType` 写尺寸与 HRESULT，`ProcessInput` 写图名、字节数与帧号，`ProcessOutput` 写 HRESULT、`pdwStatus` 与缓冲的 `dwStatus`（`status=0x…`、`buffer_status=0x…`）与送入取出的帧数，读回写纹理格式的正值与期望值、暂存纹理的子资源与 HRESULT，MFT 报 `MEError` 时写事件的 status。
- 别家显卡上不判失败：选中的适配器不是本驱动的（厂商号不是 `0x50434B52` 或说明里没有 `RK3588`）时，`SetInputType` 被拒、等不到事件、读不回输出与 PSNR 偏低都记 SKIP，原因行仍写具体的 HRESULT 或读数。判据只在本驱动的适配器上判。Source Reader 与摄像头两种模式同样按这一条：读不到帧、帧数不符与 PSNR 偏低在别家适配器上记 SKIP；`-expect-ours` 的判定不按这一条，选中的解码器不是本 MFT 时总是判 FAIL（判据第 7、8 步只按原样记录这一行）。
- `-sourcereader -manager none` 时本机仍按 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 选硬件 MFT。别家显卡的硬件解码 MFT 通常要设备管理器才能分配输出，因此电脑上这一模式在读到第一帧时报 `ReadSample` 失败并记 SKIP；开发板上本 MFT 自建设备（见 [design.md](design.md) 的"系统内存输出"一节），这一模式仍然读出帧。
- 一项记 SKIP 之后剩下的工作项一并记 SKIP 并不再运行；排空与 `counts` 也不做（MFT 没有被启动）。
- `ProcessOutput returned no sample (hr=0x80004003, …)` 是 `E_POINTER`：调用方的 `pdwStatus` 或 `pOutputSamples` 为空，MFT 日志有 `ProcessOutput null-pointer` 一行。探针两处取输出都传状态变量；其它客户见到这一行时按 [design.md](design.md) 的"`ProcessOutput`"一节改调用。这一次取输出失败之后排空会等到超时（`drain: FAIL (the MFT sent no event within 5000 ms)`），因为待取的输出没有被取走，见同文件"排空、清空与标记"一节。

## 电脑上的自测

`mjpgtool.exe selftest` 用内置的 `jpeg-ticket267` 和 `jpeg-testorig` 驱动真实的事件队列。下列用例的解码设备为模拟设备。

| 用例 | 调用与期望 |
|---|---|
| `async.eos-format-*` | 格式变化后结束流、排空并重设输入。排空完成一次，应答已取消的输出得到 `E_UNEXPECTED`。重设输出并重新启动后收到需要输入事件，第一帧有样本。 |
| `async.suspended-*` | 排空时先取格式变化通知，再重设输出。槽全忙时没有新事件，归还一个样本后，先取回原时间戳的挂起帧，再收到排空完成。 |
| `async.device-change-*`、`async.device-reopen-*` | 模拟设备在帧前或解码内部重开失败，接收 `MEError` 并核对状态。通过输入、输出类型重协商恢复。另模拟新设备能力不足，随后再次更换为支持当前输出的设备，重新启动并交付样本。 |
| `parse.rst-fill`、`parse.sos-*`、`sys.copy-short-destination` | 在内置重启间隔图的第一个 RST0 前插入填充字节，解析后帧长度多一字节。无效的扫描头被拒，目标行距不足时返回失败且输出为空。 |
| `dev.removed`、`dev.hung`、`dev.reset`、`dev.driver-internal`、`dev.e-fail-with-removed-reason`、`dev.invalid-call-reason` 等 | `MjdLostKind` 的码表：四个 DXGI 设备失效码各配 `S_OK` 判丢失，`E_FAIL` 配 `0x887A0005` 判丢失（设备已被移除）；`E_INVALIDARG`、`E_OUTOFMEMORY`、`MF_E_INVALIDMEDIATYPE`、`MF_E_NOTACCEPTING` 与 `S_OK` 不判丢失。 |
| `async.own-lost-*` | 自建设备：模拟的提交从第 10 帧起回 `DXGI_ERROR_DEVICE_REMOVED`，第一次重开失败（在 `Open` 上，失败码是开发板实测的 `0x887A0005`）。第 10 帧丢弃，之后不发需要输入，客户硬送的帧回 `MF_E_NOTACCEPTING` 且不触发重开；定时器在 1 秒之后再试一次并成功（距第一次失败不少于 900 ms），随后发需要输入，池按原份数重建、之后的帧全部解出。日志没有 `drop: the decoder returned` 行，设备丢失整行恰一行（写出 `hr=0x887A0005` 与 `removed reason 0x`）、成功重开一行（写出 ` ms and 2 attempt(s)`）、失败原因一行（`step=open`），没有 `MEError`；关流时的汇总行只丢 1 帧。 |
| `async.own-lost-real-*` | 重开走真实路径（`MjdSetTestRealReopen`）：逐个适配器建设备、读能力、按类型选。重开失败之后"没有事件、由定时器再试"与"恰好一个 `MEError`"二者恰有其一，引擎处于一致状态（`Open` 为 0、`OwnDevice` 为 1、池参数与池的回收通知都在、`ReopenTick` 记着最近一次尝试），日志有选适配器的原因行与设备丢失整行，原因行写出失败的一步是 `step=select`。本机的硬件适配器都建得出设备、都不报 MJPEG 4:2:0，因此本机走"设备回来了"一类（一个 `MEError`、之后没有需要输入）；走"设备还没有回来"一类时另核对不报 `MEError`、4 秒之内定时器再试了一次（`ReopenTick` 变了）。 |
| `async.own-lost-select-*` | 重开走到选适配器一步失败的两条"设备还没有回来"的路，重开整段走真实路径、选适配器的读数表由行级注入给出（`MjdSetTestAdapters`，与开发板实测的两个类型值相同）：`nocand` 只有虚拟显示器的适配器（`type=0x342`，按类型排除，本 GPU 不在枚举里），`nobuild` 是本 GPU 在枚举里而建设备回 `0x887A0005`。两条都：这一帧丢弃、不发需要输入、没有 `MEError`，`Open` 为 0、`OwnDevice` 仍为 1、池的回收通知还在；原因行恰一行且写出真正失败的一步（`step=select`，`hr=0xC00D36B4`）；客户硬送的帧被拒、不触发重开，2.5 秒之内定时器再试一次（注入的读数表被用两次）。关流时设备还没有回来：`Shutdown` 写一行 `the own device was not back after … ms and <n> reopen attempt(s)`，汇总行 `count: MjdReopenOwnDevice reopen-failed x<n>` 的次数与之相同；关流之后 1.3 秒内读数表不再被用。 |
| `async.own-lost-output-*` | 自建设备回来了而不再给出当前输出：报不出 MJPEG 4:2:0、不再收 NV12 两条路各一例。恰好一个 `MEError`（状态 `0xC00D6D76`）、之后没有需要输入、原因行写出 `step=caps` 与读数；客户重设输入与输出类型并重新开始流化之后恢复要输入，样本照常交出。 |
| `sys.pick-*`、`sys.kind-*`、`sys.adapter-text-*` | 选适配器与重开失败分类的纯函数：开发板实测的两个类型值（虚拟显示器 `0x342`、本 GPU `0x10b`）决定选择，间接显示设备与不能渲染的适配器跳过并写一行 `not-render`；类型查询失败仍是候选、打开行写 `type unknown`；客户写了 `MFT_ENUM_ADAPTER_LUID` 时按原样使用、类型不符只写一行；`MjsReopenKind` 的每一行一例（选适配器按那一轮的读数、读能力按 `MjdLostKind`、建设备与建池是设备还没有回来）。 |
| `async.own-lost-caps-*` | 重开失败的一条路：重开的设备开得起来，读能力时又遇到开发板实测的设备失效码 `0x887A0005`。失败之后 `Open` 为 0、`Slots` 为 0、`OwnDevice` 仍为 1、池的回收通知仍在，不发需要输入、没有 `MEError`，原因行写出 `step=caps`；读能力恢复之后定时器的下一次重开成功、发需要输入，下一帧照常解出并再要输入。 |
| `async.own-lost-pool-*` | 重开失败的另一条路：设备与能力都没问题，测试池按注入的 HRESULT 建不回来。状态与上一条相同之外，池的回收通知必须还在（否则下一次重建成功的池收不到客户归还样本的通知）；池恢复之后定时器的下一次重开成功、发需要输入，池按原份数重建、样本交出之后仍要输入。 |
| `async.own-lost-retry-*` | 设备迟迟不回来：当场一次、之后定时器每隔 1 秒一次都在 `Open` 上失败（`step=open`），3.5 秒之内一共试 3 次，期间没有事件、没有 `MEError`，客户硬送的帧被拒且不触发重开；设备回来之后定时器的第 4 次成功并要输入，连续三帧都解出；失败原因只写一行，成功重开的一行写出 ` ms and 4 attempt(s)`。 |
| `async.own-comeback-*` | 开发板实测的一轮原样输入：第 10 帧的提交回 `0x887A0005`，当场的重开选不到适配器——DXGI 一个硬件适配器都列不出来（`no hardware DXGI adapter is enumerated`，`step=select, hr=0xC00D36B4`）；约 0.7 秒之后注入表换成本 GPU 带着新的 LUID 回来（重启前序号 1、`luid=0:02C1F16C`，重启后序号 0、`luid=0:02C3EA1C`，取开发板实测的同一轮适配器表）。期望：等待期间没有事件；定时器在 1 秒之后重开成功（读数表用了 2 次），引擎改用序号 0 与新的 LUID，重开行写 `own device reopened on adapter 0 (luid=0-46393884, render) after … ms and 2 attempt(s)`；随后要输入、下一帧解出，没有 `MEError`，汇总行 `frames_in=2 decoded=1 dropped=1`。 |
| `async.own-wait-restart-*` | 等自建设备回来期间客户 `COMMAND_FLUSH` 并重新 `NOTIFY_START_OF_STREAM`：两条消息都成功、不当场重开、不发需要输入；设备回来之后定时器重开成功，恰好发一个需要输入，下一帧解出。 |
| `async.own-lost-pool-*` 的日志 | 池建不回来属于"设备还没有回来"：原因行写 `step=pool`，没有 `MEError`。 |
| `async.client-lost-*` | 客户的设备管理器：同样一帧失败之后只发一个 `MEError`（状态 `0x887A0005`）、之后没有需要输入、日志没有 `drop: the decoder returned` 行；重新协商输入与输出类型并重新开始流化之后恢复要输入并交出样本。 |
| `async.client-lost-efail-*` | 开发板实测的客户一步原样输入：提交回 `E_FAIL`（0x80004005），模拟设备的 `GetDeviceRemovedReason` 回 0x887A0005。只发一个 `MEError`、状态是 0x887A0005（不是 `E_FAIL`）、之后没有需要输入，原因行写出两个码；随后照探针恢复（同一份管理器 `ResetDevice`、只发 `COMMAND_FLUSH` 与 `NOTIFY_START_OF_STREAM`、不重设类型）：恢复要输入，下一帧按新设备重建（`the DXGI device changed` 一行）并交出样本，全程一个 `MEError`。 |
| `async.client-new-manager-*` | 客户换设备：`MEError` 之后客户在流化中交来另一份设备管理器（同一份照旧被拒，`MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING`），日志一行 `the client brought another device manager after a lost device`；设备与池随旧管理器作废，重设输出类型、池按新设备建好之后恢复要输入（不必再发 `START_OF_STREAM`），样本照常交出，整个过程 `MEError` 只有一次。 |
| `async.shutdown-status-*`、`async.shutdown-twice`、`async.shutdown-summary-once*` | 关闭之前 `GetShutdownStatus` 回 `MF_E_INVALIDREQUEST` 且不写 `*status`；连续两次 `Shutdown` 都成功、汇总行只有一行（第三次的 `Shutdown` 同样不写）；关闭之后回 `S_OK` 与 `MFSHUTDOWN_COMPLETED`。 |

电脑上的读数（x64，两块显卡：NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770，另有 Microsoft Basic Render Driver；都不报 MJPEG 解码 profile）：

| 命令 | 末行 | 读数 |
|---|---|---|
| `mjpgprobe.exe -dll <DLL>\rk3588gpu_mjpgdec_x64.dll -manager d3d11 -image jpeg-testorig` | `mjpgprobe: PASS (tests=1 fail=0 skip=1)` | `SetInputType` 回 `hr=0xC00D6D76`（`MF_E_UNSUPPORTED_D3D_TYPE`），`TEST decode-jpeg-testorig: SKIP` |
| 同上加 `-adapter 0` | 同上 | 同上，厂商号 `0x10DE` |
| 同上加 `-adapter 1` | 同上 | 同上，厂商号 `0x8086` |
| `-dll <DLL> -manager none -image jpeg-testorig` | `mjpgprobe: PASS (tests=1 fail=0 skip=1)` | 没有设备管理器时 MFT 自建设备，本机没有适配器报 MJPEG 解码 profile，`SetInputType` 回 `hr=0xC00D36B4`（`MF_E_INVALIDMEDIATYPE`，见 [design.md](design.md) 的"系统内存输出"一节），`TEST decode-jpeg-testorig: SKIP` |
| `-dll <不存在的路径> -manager d3d11 -image jpeg-testorig` | `mjpgprobe: FAIL (setup: LoadLibraryW(<路径>) failed (hr=0x8007007E); -dll needs the full path of the MFT DLL)`，退出码 1 | `ACTIVATE mode=dll clsid=<CLSID> hr=0x8007007E` |
| `-enum -manager d3d11 -image jpeg-testorig` | `mjpgprobe: FAIL (setup: MFTEnum2 listed 1 MFT(s) on adapter luid=00000000:000126C9 [{70F36578-2741-454F-B494-E8563DDD1CB4}], none is CLSID {830A10CD-3452-5E08-8D94-ECE6B4B9323C}; ...)`（一个也没有列出时方括号里写 `none`），退出码 1 | 适配器 0 上枚举到 NVIDIA 的 `MJPEG Video Decoder MFT`；本 MFT 未注册 |
| `list` | `mjpgprobe: PASS (mode=list enumerations=27 mfts=31)` | 见下 |
| `-dll <DLL> -manager d3d11 -image all` | `mjpgprobe: PASS (tests=14 fail=0 skip=14)` | 十张解码图与四张拒绝图各一行 `SKIP`，原因都是 `SetInputType` 的 `0xC00D6D76` |
| x86 版：`out\x86\mjpgprobe.exe -dll <x86 实体的全路径> -manager d3d11 -image jpeg-testorig` | `mjpgprobe: PASS (tests=1 fail=0 skip=1)` | 与 x64 版相同：`SetInputType hr=0xC00D6D76`，记 SKIP |
| `-sourcereader -manager d3d11` | `mjpgprobe: PASS (tests=2 fail=0 skip=0)` | `INPUTTYPE sourcereader subtype=MJPG size=1280x720 interlace=7 rate=30/1`；`SOURCEREADER decoder=NVIDIA MJPEG Video Decoder MFT frames=30`；PSNR `y 66.10 dB, chroma 54.66 dB`；第一帧是 D3D11 纹理（`texture 1280x720 subresource 0 pitch 1280`） |
| `-sourcereader -manager none` | `mjpgprobe: PASS (tests=1 fail=0 skip=1)` | Source Reader 仍选 NVIDIA 的硬件 MFT，没有设备管理器时它分不到输出：`SOURCEREADER decoder=NVIDIA MJPEG Video Decoder MFT frames=0`、`TEST sourcereader-frames: SKIP (ReadSample failed after 0 frame(s) (hr=0x80004005))` |
| `-sourcereader -expect-ours` | `mjpgprobe: FAIL (sourcereader-decoder: the source reader chose the decoder "NVIDIA MJPEG Video Decoder MFT", not "RK3588 Hardware MJPEG Decoder MFT" (-expect-ours))`，退出码 1 | 前两项 `sourcereader-frames`、`sourcereader-psnr` 都是 PASS |
| `-sourcereader -frames 5` | `mjpgprobe: PASS (tests=2 fail=0 skip=0)` | `SOURCEREADER … frames=5`，AVI 只写 5 帧 |
| `-camera -list` | `mjpgprobe: PASS (tests=1 fail=0 skip=1)` | `CAMERA none`、`TEST camera-list: SKIP (no video capture device)` |
| `-camera`（不带 `-list`） | `mjpgprobe: PASS (tests=1 fail=0 skip=1)` | `INFO no video capture device offers an MFVideoFormat_MJPG native type`、`TEST camera-frames: SKIP (…)` |
| `-selftest` | `mjpgprobe: PASS (mode=selftest checks=31)` | 不建设备、不激活 MFT：31 项纯函数检查全通过。四个 DXGI 设备失效码各一例、开发板实测的 `0x887A0005` 与 `0xC00D6D76` 按原样输入，每一例同时核对这一帧是否计为丢弃；`MEError` 状态是 `E_FAIL` 而客户设备的移除原因是 0x887A0005（开发板实测的改动前读数）仍判失败，事件状态本身必须是设备失效码；`tdr-keep-*` 五项核对丢失之后取回 30 帧即停止送帧 |
| `-dll <DLL> -manager d3d11 -image jpeg-ticket267 -frames 5 -tolerate-loss` | `mjpgprobe: PASS (tests=2 fail=0 skip=2)` | 本机 `SetInputType` 被拒（`hr=0xC00D6D76`），解码项与 `tdr-recover` 都记 SKIP，原因相同；末行仍是 `PASS`。别家显卡上丢失判定不判 |

`list` 的读数：`MFTEnumEx` 两组标志各 3 个结果——两个 `Intel® Hardware M-JPEG Decoder MFT`（`{00C69F81-0524-48C0-A353-4DD9D54F9A6E}`，`VEN_8086`，`merit=7`，`tflags=0x6`）与一个 `NVIDIA MJPEG Video Decoder MFT`（`{70F36578-2741-454F-B494-E8563DDD1CB4}`，`VEN_10DE`，`merit=8`，`tflags=0x4`）；`MFTEnum2` 在三个 NVIDIA 适配器上各组都只列出 NVIDIA 一个，在 Intel 适配器上各组都列出 Intel 两个（适配器软件键与 `HKCR` 各一份），Microsoft Basic Render Driver 上各组都是零个；五组的个数在同一适配器上相同。系统自带的同步软件解码器 `MJPEG Decoder MFT` 不在 `MFTEnumEx` 两组里，因为它没有硬件标志（`MFTEnumFlag` 枚举加 `MFT_ENUM_FLAG_ALL` 时才会列出，见 `docs/video/d3d11-video/jpeg/platform.md`）；按适配器的 `in-all` 一组（`0x3F`）也不列出它：带 LUID 时只列出归该适配器的硬件 MFT。本 MFT 不在列：电脑上没有注册。

电脑上的解码项全部记 SKIP 的原因：本机的两块显卡都不报 MJPEG 解码 profile，本 MFT 因此拒收输入类型（`MF_E_UNSUPPORTED_D3D_TYPE`，见 [reference.md](reference.md) 的"类型与属性"一节）。`-manager none` 一项拒收的 HRESULT 不同：没有设备管理器时本 MFT 自建设备，选不到适配器时回 `MF_E_INVALIDMEDIATYPE`；这一模式要 MFT 自建设备解出系统内存样本，只有在开发板上才能读出结果。取输出、排空与样本池的归还在电脑上由 `mjpgtool selftest` 的异步用例（模拟解码调用面、真实的跟踪样本与事件队列）与 `dev.real-pool-*` 各项（本机硬件 D3D11 设备上的真实纹理池）核对；`async.fresh-*` 核对同一个槽的第二帧不带上一帧的时间、时长与属性，`dev.change-slot-*` 核对设备更换、池重建时这一帧改用新池的槽；`dev.real-pool-removed-*`、`dev.real-pool-foreign-*`、`dev.real-pool-layer-*`、`dev.real-pool-texture-*` 核对下游在放掉样本之前 `RemoveAllBuffers`，或再 `AddBuffer` 一块内存缓冲、池纹理另一层（`(槽号+1)%层数`）的 DXGI 缓冲、另建的同规格纹理的 DXGI 缓冲时，回调 2000 ms 内到达、槽空闲且没有缓冲（后三种写 `MjdSampleGone foreign-buffer`，不符的一项依次是 `QueryInterface(IMFDXGIBuffer) hr`、`subresource index`、`resource`），下一帧取到同一个槽、交出的缓冲 `GetResource` 是池的纹理、`GetSubresourceIndex` 等于槽号；`dev.test-removed-*`、`dev.test-foreign-back` 在测试池上核对取下全部缓冲与换上内存缓冲两种情形（`MjdPoolAcquire no-buffer` 一行与槽回到空闲）；其中 `dev.test-removed-other-slot` 核对一个空闲槽没有缓冲、另一个空闲槽有缓冲时取槽成功、取到有缓冲的槽，`dev.test-removed-no-buffer` 核对只剩没有缓冲的空闲槽时取槽失败、该槽仍空闲。本机无法创建带视频支持的硬件 D3D11 设备时，`dev.real-pool` 一项打印 `check dev.real-pool: skip (no hardware D3D11 device with video support, hr=0x…)`，不计入检查数；设备建成而 `MjdOpen` 失败时记 `dev.real-pool-open` 失败。

## 生成驱动包核对

本 MFT 随基础包，release 与 dev 两档都带，不需要生成驱动包开关；开发板判据用的是包里的 `mjpgprobe.exe` 与仓库的 INF。生成一次驱动包（`-WithD3d12`、`-WithHmft` 按需叠加），核对包内文件：

| 项 | 期望 |
|---|---|
| `wddm\` | `rk3588gpu_mjpgdec.dll`、`rk3588gpu_mjpgdec_arm64.dll`、`rk3588gpu_mjpgdec_x64.dll`、`rk3588gpu_mjpgdec_x86.dll` |
| 包根与 `probe-x64\`、`probe-x86\` | 各一份 `mjpgprobe.exe` |
| 盖章的 `wddm\rk3588gpu.inf` | 四个文件在 `[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 各一行；一行 `AddReg       = Mjpgdec_Device_AddReg,Mjpgdec_WowDevice_AddReg` 与两节；没有 `DelReg       = Mjpgdec_Device_DelReg` 与 `[Mjpgdec_Device_DelReg]`；四个专利开关各一行 `HKR,,<名>,0x00010003,1` |
| 再加 `-WithHmft -HmftDir <编码 MFT 的产物目录>` | 编码 MFT 的八个文件与四个探针照常进包；MJPEG 与编码 MFT 的 `AddReg` 各一行，`DelReg       = Hmft_Device_DelReg` 不在带编码 MFT 的包里 |

每次另核四项：

- `pwsh -NoProfile -File umdfwd\peview.ps1 -Path <包>\wddm\rk3588gpu_mjpgdec.dll`：ARM64X 两个视图，原生视图 `arm64`、ARM64EC 视图 `x64`。
- `dumpbin /headers <包>\wddm\rk3588gpu_mjpgdec_x86.dll`：`14C machine (x86)`。
- 四个文件的 `FileVersion` 等于包的版本（`build-info.txt` 的 `version` 行）：垫片由 `build-umdfwd.ps1 -FileVersion` 盖，三份实体由 `build-mft.ps1 -FileVersion` 在编译时盖。
- 盖章的 `wddm\rk3588gpu.inf` 过 `infverif /w /v`，0 条 `WARNING`，日志一行 `infverif ok (rk3588gpu.inf, /w /v, 0 warning(s))`。基础 INF 不含 MJPEG 的 `DelReg` 与删除节；`-WithHmft` 时它的改写删去 `DelReg       = Hmft_Device_DelReg` 一行与 `[Hmft_Device_DelReg]` 整节，因此没有未引用节的 `WARNING(2083)`。

## 开发板判据

设备丢失的两项是本模块判据的切片 `VID-ENC-MJMFT:tdr-rebuild`，走判据文件里的那两步：探针取回第一帧之后（输出里出现第一行 `: psnr y ` 比对行，这时解码已在进行），用 `pnputil /restart-device "ACPI\RKCP3005\0"` 把 GPU 设备重启（整卡重启，屏幕黑一次；旧设备句柄上的调用此后一律回 `DXGI_ERROR_DEVICE_REMOVED`），看之后的帧是否照常解出。两步都带 `-tolerate-loss`，都由探针的 `TEST tdr-recover` 判定：判据第 1 条要求这次运行出现过丢失，因此重启没有落在解码中途时这一项判失败，不会误判通过。

- 重启的时机：每 0.2 秒读一次探针的输出（探针的标准输出不缓冲），至多 30 秒，探针先退出时不再等；`RESTART after <毫秒> ms, <等到的是什么>: <pnputil 的输出>` 一行写出等了多久、等到的是第一帧、探针已退出还是 30 秒到了。不用固定等待：开发板实测固定等 10 秒时，设备停下之前解码已经进行了约 6.5 秒（自建设备，第 19 帧丢失）与 7.8 秒（客户设备，第 21 帧丢失），这段等待不产生判据要的读数。
- 时长预算 `Seconds` = 100。开发板实测固定等 10 秒的写法整片 99.7 秒：自建设备一步 40.7 秒、它的内核日志 10.4 秒，客户设备一步 36.8 秒、它的内核日志 10.6 秒，判定约 1 秒（取自证据文件的写入时间）。一步之内是起探针、重启之前的解码、自建设备的重开（开发板实测 2422 ms）或客户设备的重建（开发板实测 3062 ms）、丢失之后取回的 30 帧（每帧 0.33～0.45 秒）、排空与打印 MFT 日志。改为等第一帧之后，每步约少 6 秒（`30.0.1209.1931` 实测 39.7 秒）。rkjpegd 已按驱动缺省按需上电（`Parameters\VideoJpeg` 缺省 1），本切片不再写开关或为开关额外重启 GPU 设备，前提由模块顶层的 `Preflight` 核对 `Parameters\VideoJpeg`（没写或 1）与 `Parameters\HwSch`（没写或 0）。
- `MEError` 有两种读法，互不误中。判定库按不分大小写匹配判据的正则，汇总行 `INFO tdr: … meerror=0 …` 里的小写 `meerror` 因此会被 `/MEError/` 认到（开发板实测出现过一次，那一行本身说明没有 `MEError`）。
  - 事件行（`own.meerror`，要求没有；`client.meerror` 只记录）：正则以 `(?-i)` 起头、按大小写认 `MEError`，另认 `LOSS frame=<n> kind=meerror` 一行。探针与 MFT 只在真有 `MEError` 事件时写出大小写为 `MEError` 的字样：探针收到事件之后的 `RECOVER flush and start of stream sent after MEError`、判失败的原因（`MEError from the MFT`、`a second MEError arrived`、`MEError with a status that is not a lost DXGI device`、`the MFT sent <n> MEError event(s)`），MFT 发事件时日志的 `MEError … sent once` 与 `after device replacement: MEError hr=…`。
  - 汇总行（`own.meerror-count`）：探针末尾一行 `INFO tdr: … meerror=<n> …`，要求 `meerror=0` 恰有一行；以 `^INFO tdr: ` 起头，不认上面的事件行。

注册、开关缺省值与缺省硬件解码是切片 `VID-ENC-MJMFT:default-reg`（时长预算 `Seconds` = 60）：不写任何开关、不重启，先由模块顶层 `Preflight` 核对 GPU 设备状态与 `Parameters\VideoJpeg`（没写或 1），不符判 `INVALID`；随后读 GPU 适配器软件键下的四个专利开关（`VideoDecodeH264`、`VideoDecodeHevc`、`VideoEncodeH264`、`VideoEncodeHevc`，缺省各为 1）、变换键与两处 `InprocServer32`，再用三个进程宽度各跑一次 `mjpgprobe list -activate`（核对列出本 MFT 且每次 `activate hr=0x00000000`），最后用三个进程宽度各跑一次 `mjpgprobe -enum`（缺省 `-manager d3d11 -out nv12 -image jpeg-testorig`，按 CLSID 激活并经按需上电的 rkjpegd 硬件解码内置图 `jpeg-testorig`）：核对 `ACTIVATE mode=enum clsid={830A10CD-3452-5E08-8D94-ECE6B4B9323C} hr=0x00000000`、`TEST decode-jpeg-testorig: PASS`、末行 `mjpgprobe: PASS (tests=<N> fail=0 skip=0)`（不得记 SKIP）、退出码 0，以及内核日志干净（`klog-clean`）。

- 自建设备：`mjpgprobe.exe -enum -manager none -image jpeg-ticket267 -frames 3000 -tolerate-loss`。3000 帧只是上限，保证重启落在解码中途；探针在第一次丢失之后取回 30 帧就停止送帧（开发板实测每帧约 0.33～0.45 秒）。应出现：探针一行 `TEST tdr-recover: PASS`；MFT 日志一行 `the own device was lost (... hr=…, removed reason 0x…): closing and reopening`，一行 `own device opened on adapter <序号> (luid=<高>-<低>, render)` 与一行 `own device reopened on adapter <序号> (luid=<高>-<低>, render) after <毫秒> ms and <次数> attempt(s): pool <代号> with <n> slot(s)`，`<序号>` 是探针 `ADAPTER` 行里标 `render supported and RK3588` 的那一项（重启之后序号与 LUID 都可能变）；另有 `is skipped: KMTQAITYPE_ADAPTERTYPE type=0x342` 一行，说明虚拟显示器的适配器按类型被排除。不应出现：`drop: the decoder returned` 行，也不报 `MEError`（两种读法见上）。
- 客户的设备管理器：`mjpgprobe.exe -enum -manager d3d11 -image jpeg-ticket267 -frames 1200 -tolerate-loss`。1200 帧同样只是上限，探针在第一次丢失之后取回 30 帧就停止送帧。应出现：探针一行 `TEST tdr-recover: PASS`，MFT 日志一行 `the DXGI device changed (luid=<高>-<低>): closing and reopening`——探针先发现丢失与 MFT 先报，两种次序都算。不应出现：之后逐帧的 `drop: the decoder returned` 行。
- 两步的探针都要自己退出：到 150 秒仍在运行时这一步结束它并打印 `PROBE-KILLED`，判据 `own.exited`、`client.exited` 要求没有这一行。
- 客户一步的 `MEError` 只记录（`client.meerror` 记事件行；探针数到的个数写在客户一步输出的 `INFO tdr` 一行，`meerror=<n>`）：本 MFT 在客户设备丢失时发一次（探针随后自己重建设备），探针先发现丢失时 MFT 经 `TestDevice` 重建、不发；多于一个时探针的 `tdr-recover` 已判失败。
- 只记录、取到之后写进验证记录的读数：两步的 `LOSS` 与 `INFO tdr` 行（丢弃帧数、`gap_ms`、`client_rebuilt`），第一次丢失的 HRESULT 与 `removed reason`（下一轮作为开发板实测值补进 `MjdLostKind` 的单测），自建设备从丢失到重开成功的毫秒数与尝试次数（重开那一行的 `after <毫秒> ms and <次数> attempt(s)`；没有出处，不设门槛），以及客户一步是先由探针发现丢失还是先收到 `MEError`。

以下逐项判据在开发板上执行，全部没有可见画面。用驱动包里的 `mjpgprobe.exe`（包根，ARM64）与 `probe-x64\`、`probe-x86\` 下同名的程序；`<A>` 是 GPU 适配器的软件键。

前提：基础包缺省状态下即可直接运行（基础 INF 把 `Parameters\VideoJpeg` 写为 1、缺项时驱动同样按缺省开，rkjpegd 在第一次使用时按需上电；`Parameters\HwSch` 缺省为 1，硬件调度下视频节点照报）。若板上有人把 `Parameters\VideoJpeg` 设为 0，内核驱动不报 `RKJPEGD` 节点，D3D11 用户态驱动不报三个 MJPEG 解码 profile，本 MFT 收到设备管理器后按规则拒收输入类型（`MF_E_UNSUPPORTED_D3D_TYPE`）。核对方法：D3D11 用户态驱动日志 `video: caps summary` 一行的 `node-map` 一段有 `RKJPEGD=<非 0>`，`not-reported=` 里没有 `MJPEG 4:2:0:node-unavailable`。第 1 步（只枚举与激活）不依赖 `RKJPEGD` 节点。

1. 枚举与激活：

   ```
   mjpgprobe.exe list -activate
   probe-x64\mjpgprobe.exe list -activate
   probe-x86\mjpgprobe.exe list -activate
   ```

   结果：三次都在 `MFTEnumEx` 的 `0x4` 与 `0x44` 里列出 `name="RK3588 Hardware MJPEG Decoder MFT" clsid={830A10CD-3452-5E08-8D94-ECE6B4B9323C} vendor=VEN_50434B52 merit=0 ... OURS`；本驱动两个 GPU 适配器的 `MFTEnum2` 五组（`filter=in` 两组、`null`、`out`、`in-all`）都列出它，Microsoft Basic Render Driver 上各组都不列出；每个 `activate hr=0x00000000`；每一行都是 `luid=absent`（`MFTEnum2` 不往返回的激活对象上写 `MFT_ENUM_ADAPTER_LUID`，见 [platform.md](platform.md) 的"按适配器枚举"一节）。
   另按原样记下 `MFTEnumEx` `0x44`（加排序）一组里各项的 `idx` 与 `merit`：本 MFT 的优先级是 0，排序后应在带证书的 MFT（优先级 7、8）之后、不带优先级的 MFT 之前。这一条与第 5、6 步一起核对 [platform.md](platform.md)"按适配器枚举"一节列的两项待确认风险（优先级 0 不走 OPM 核验；排序把本 MFT 排在不带优先级的解码器之前）。
2. 解码，三种进程各两次：

   ```
   mjpgprobe.exe -enum -manager d3d11 -image all
   mjpgprobe.exe -enum -manager none -image all
   ```

   `probe-x64\` 与 `probe-x86\` 的同名程序各运行同样两次。结果：六次末行都是 `mjpgprobe: PASS`；十张解码图每张一行 `TEST decode-<图名>: PASS`，`INFO` 行的亮度与色度 PSNR 都不低于 40 dB；四张拒绝图每张一行 `TEST reject-<名>: PASS`；末行 `tests=16`（十张解码图、四张拒绝图、`drain`、`counts`）。MFT 日志的 `summary` 行 `decoded` 等于解码图与拒绝图张数之和（每张拒绝图之后跟的那张正常图也解出）、`dropped` 等于拒绝图数（开发板实测 `frames_in=18 decoded=14 dropped=4`）。
3. YUY2 与格式变化：

   ```
   mjpgprobe.exe -enum -manager d3d11 -out yuy2 -image jpeg-ticket267
   mjpgprobe.exe -enum -manager d3d11 -out yuy2 -image jpeg-testorig
   mjpgprobe.exe -enum -manager d3d11 -sizechange
   ```

   结果：第一条 `TEST decode-jpeg-ticket267: PASS` 且 `INFO output type YUY2 1280x720`；第二条 `PASS`，有一行 `FORMATCHANGE old=YUY2 227x149 new=NV12 227x149`（4:2:0 图取不到 YUY2）；第三条 `TEST sizechange-jpeg-ticket267: PASS`、`TEST sizechange-jpeg-testorig: PASS`，有一行 `FORMATCHANGE old=NV12 1280x720 new=NV12 227x149`。
4. 长一点的流：

   ```
   mjpgprobe.exe -enum -manager d3d11 -image jpeg-ticket267 -frames 600
   ```

   结果（约 20 秒）：末行 `mjpgprobe: PASS (tests=3 fail=0 skip=0)`；`INFO` 行写出首尾两帧的 PSNR，另有 `INFO decode-jpeg-ticket267: 600 frame(s) sent and taken, the first and the last were compared`；`TEST decode-jpeg-ticket267: PASS`、`TEST drain: PASS`、`TEST counts: PASS`；排空一行 `INFO the MFT drained after 600 frame(s) in and 600 out`；进程退出后 MFT 日志有 `summary: frames_in=600 decoded=600 dropped=0 …` 一行。
   - 帧数按排空那一行判。`frames_in=… frames_out=… expected_out=…` 只在 `counts` 判失败时写在 `TEST counts: FAIL (…)` 的括号里，通过时不出现，不能拿来判通过。
5. Source Reader：

   ```
   mjpgprobe.exe -sourcereader -manager d3d11
   mjpgprobe.exe -sourcereader -manager none
   mjpgprobe.exe -sourcereader -manager d3d11 -expect-ours
   ```

   结果：前两次末行 `mjpgprobe: PASS`，各读回 30 帧且首帧 PSNR 不低于 40 dB；`INPUTTYPE sourcereader subtype=MJPG size=1280x720 …` 一行按原样记下（这一行就是系统交给解码 MFT 的输入类型）。第三次把 `SOURCEREADER decoder=` 按原样记下：不是本 MFT 时不判本步失败，写进 [platform.md](platform.md) 的"开发板读数"一节。前两次（不带 `-expect-ours`）的 `SOURCEREADER decoder=` 同样记下：带优先级之后系统按排序可能默认选到本 MFT，这一读数说明不加要求时选的是哪一个。
6. 摄像头（只在开发板上接着 MJPEG 摄像头时运行）：

   ```
   mjpgprobe.exe -camera -list
   mjpgprobe.exe -camera -frames 120
   ```

   结果：第一条按原样记下 `CAMERA device=… mjpg=<0|1> types=<n>` 各行；第二条末行 `mjpgprobe: PASS`、`CAMERA decoder=… frames=120 size=…`。`CAMERA decoder=` 按原样记下：相机管线在源处解码 MJPEG 时是否默认选到本 MFT 由这一项确认。没有 MJPEG 设备时第一条一行 `CAMERA none`，第二条记 SKIP，本步记"未运行（开发板上没有 MJPEG 摄像头）"。
7. 把读数写进本文件的验证记录。

第 2～5 步是两个切片（同目录 `board-checks.psd1`），都从缺省状态运行、不写开关、不重启 GPU 设备，前提同上文两片（模块顶层的 `Preflight`）：

- `VID-ENC-MJMFT:decode-all`（第 2 步）：三个进程宽度各以 `-enum -image all` 跑两次（`-manager d3d11` 与 `-manager none`）。判末行 `mjpgprobe: PASS` 且 `fail=0 skip=0`、没有一项 `FAIL` 或 `SKIP`、`TEST drain` 与 `TEST counts` 通过、探针退出码 0；探针退出之后按它的进程号读 MFT 日志的 `summary` 一行，`decoded` 等于这一次 `TEST decode-*` 与 `TEST reject-*` 的行数之和（每张拒绝图之后还送一张正常图，见上面测试项一表）、`dropped` 等于 `TEST reject-*` 的行数（一行 `MJCOUNT` 写出两边的读数），图的张数不写死。
- `VID-ENC-MJMFT:stream`（第 3～5 步，包根的 ARM64 探针）：两条 YUY2 与 `-sizechange` 照第 3 步判，`FORMATCHANGE` 一行的尺寸取读数（换回 NV12 时前后相同，换图时前后不同）；600 帧一条照第 4 步判，另核 MFT 日志的 `summary: frames_in=600 decoded=600 dropped=0`；Source Reader 的前两次各读回 30 帧（`-sourcereader` 的缺省帧数）、各项 `PASS` 且 `skip=0`，`INPUTTYPE` 与 `SOURCEREADER decoder=` 只记录；带 `-expect-ours` 的第三次只记录它的 `SOURCEREADER` 一行。

第 1 步由 `VID-ENC-MJMFT:default-reg` 判（三个进程宽度都列出本 MFT、每次激活成功）；第 6 步要接 MJPEG 摄像头，不在切片里。

读数异常时先查：

| 现象 | 先查 |
|---|---|
| 第 1 步不列出本 MFT | 驱动包里有没有本 MFT 的四个文件（基础包都带）；`<A>` 下的变换键与类别键（`reference.md` 的"注册"一节）；`InprocServer32` 指向的文件与 `ThreadingMode` |
| 列出而 `activate hr` 非 0 | `InprocServer32` 的路径；DLL 的依赖（`dumpbin /dependents`）；垫片的两个视图 |
| 第 2 步的 `SETUP setinput hr=` 写 `0xC00D6D76` | 先查前提：D3D11 用户态驱动日志 `video: caps summary` 一行的 `node-map` 里 `RKJPEGD=0`、`not-reported=` 里 MJPEG 三项写 `node-unavailable` 时，是 `Parameters\VideoJpeg` 被显式写成 0，或 rkjpegd 已标为失效（`gpudiag video units` 查 `6 RKJPEGD` 的状态与结论行），MFT 日志的 `MjdCaps` 一行相应写 `reason: no-mjpeg-profile`；节点在而仍拒收时，再查 MFT 日志里 `SetInputType` 的原因行与 `MjdCaps` 的读数行、D3D11 用户态驱动日志里 `CreateVideoDecoder jpeg` 一行 |
| PSNR 不到 40 dB | `INFO` 行里两种色度取法的读数；与 `vdecprobe -d3d11jpeg` 同一张图的读数比较；输出格式是否与被请求的一致 |
| 等不到事件或停止响应 | MFT 日志的 `need_input`、`have_output`、`sample released` 计数；探针超时行写出的送入与取出帧数 |
| `counts` 不等于期望 | 拒绝图那一帧是否被当成正常图解出来；`INFO` 行里 `frames_in` 与 `frames_out` |
| 第 5 步等不到帧或帧数不符 | `SOURCEREADER decoder=` 是哪一个解码器；`-manager none` 时选中的是不是要设备管理器的别家硬件 MFT；MFT 日志的 `need_input`、`have_output` 计数 |
| 第 5 步 `INPUTTYPE` 的 `interlace` 不是 0、2 或 7 | 源的原生类型里 `MF_MT_INTERLACE_MODE` 的取值；本 MFT 只收逐行、`Unknown` 与 `MixedInterlaceOrProgressive`（见 [reference.md](reference.md) 的"类型与属性"一节） |
| 第 6 步 `mjpg=0` 或没有设备 | 摄像头驱动给出的原生类型里有没有 `MFVideoFormat_MJPG`；`pnputil /enum-devices /class Camera` 的读数 |
| `-expect-ours` 判 FAIL | `SOURCEREADER`/`CAMERA` 行的 `decoder=`；第 1 步的枚举结果（本 MFT 有没有注册） |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 电脑（不涉及驱动包；用 `mft` 构建出的 `rk3588gpu_mjpgdec_x64.dll`） | 三架构构建 0 警告；`list` 列出 Intel 两个与 NVIDIA 一个，本 MFT 不在列；`-manager d3d11` 在适配器 0、1 上都是 `SetInputType hr=0xC00D6D76` 并记 SKIP，末行 `PASS (tests=1 fail=0 skip=1)`；`-manager none` 记 SKIP（MFT 不发 `METransformNeedInput`）；`-image all` 十四项全 SKIP；`-enum` 与不存在的 DLL 负例都退出码 1 并写出原因 |
| 2026-11-26 | 电脑（同上） | `-sourcereader -manager d3d11` 末行 `PASS (tests=2 fail=0 skip=0)`：写了 30 帧的 AVI，AVI File Source 给出 `MJPG 1280x720`、`interlace=7`、`rate=30/1`，解码器是 `NVIDIA MJPEG Video Decoder MFT`，首帧 PSNR `y 66.10 dB / chroma 54.66 dB`；`-manager none` 同一解码器在读第一帧时报 `hr=0x80004005`，记 SKIP；`-expect-ours` 判 FAIL 并写选中的解码器，退出码 1；`-camera -list` 一行 `CAMERA none`、记 SKIP |
| 2026-11-27 | 30.0.1127.640，开发板（驱动代码的缺省是 `VideoEnable` = 0，见 `video_life_calc.h` 的 `RKG_VID_SW_REG_OFF`；测试时把 `Parameters` 下的 `VideoEnable` 设为 1） | 第 1 步：三个架构 `list -activate` 各 17 行 `SUMMARY`，三份相同；`MFTEnumEx` `0x4`、`0x44` 各列出本 MFT（排序一组 `idx=0 ... merit=0`，没有别家 MFT）；本驱动两个适配器（`00000000:00014781`、`00000000:00009761`）的 `MFTEnum2` 五组都 `count=1`，Microsoft Basic Render Driver 五组 `count=0`；`activate hr=0x00000000`；激活对象的读数 `luid=absent`。第 1 步通过 |
| 2026-11-27 | 同上 | 第 2 步只运行了 `-enum -manager d3d11 -image all`（三个架构）：`ENUM mode=enum count=1`、`ACTIVATE ... hr=0x00000000`、`MANAGER the MFT accepted the d3d11 device manager` 之后 `SETUP setinput hr=0xC00D6D76`，`TEST setup: FAIL (IMFTransform::SetInputType(MJPG 227x149) failed (hr=0xC00D6D76))`，末行 `mjpgprobe: FAIL`。MFT 日志与 D3D11 用户态驱动日志没有取。第 2 步不通过，原因待按"读数异常时先查"一表取日志 |
| 2026-11-27 | 同上 | 第 5 步只运行了 `-sourcereader -manager d3d11`：`SOURCEREADER decoder=software frames=30`，`mjpgprobe: PASS (tests=2 fail=0 skip=0)`。第 6 步：`TEST camera-frames: SKIP (no video capture device offers an MFVideoFormat_MJPG native type)`，未运行（开发板上没有 MJPEG 摄像头）。第 3、4 步没有运行 |
| 2026-11-27 | 30.0.1127.1549，开发板（没有为本判据改开关） | 第 2 步 `-enum -manager d3d11 -image all` 三个架构仍是 `SETUP setinput hr=0xC00D6D76`。MFT 日志：`MjdCaps: luid=0-1455802 mjpeg=0x0 nv12=0x0 yuy2=0 configs=0 size=227x149`、`none of the three MJPEG decoder profiles is reported among 2 profile(s) ... (reason: no-mjpeg-profile)`、`SetInputType: ... (reason: d3d-caps)`。D3D11 用户态驱动日志：`video: caps summary ... nodes=2 ... node-map VDPU381=1 VDPU981=0 VEPU580=0 VDPU121=0 RKJPEGD=0 ... reported=[VP9 Profile 0;VP9 Profile 2]`，MJPEG 三项都是 `node-unavailable`。结论：没有满足"前提"一条，原因是开关没有打开，不是上电链失败；拒收与设计一致。依据有两条：一是同一段取回的 `Parameters` 值只有 `LiveLog`、`SavedLog`、`GpuDisplay`、`VideoEnable` = 1，没有 `VideoJpeg`，读不到这个值时 rkjpegd 的开关按 0 处理；二是开关为 1 而上电链没有完成时，启动设备时会写一行 `W vdec: RKJPEGD not reported: the jpegd power-on chain did not finish (Parameters\VideoJpeg -> …)`，同一驱动包其他段取回的启动设备日志里只有 `I video: switch 1 from Parameters\VideoEnable`、`I vdec: nodes 2 (node 1 VDPU381)`，没有这一行，也没有读 `VideoJpeg` 的开关行（本段的内核日志不含启动设备一段）；第 2 至 4 步要在 `VideoJpeg` = 1 下重新运行。第 1 步 `list -activate`：本 MFT 12 行都是 `luid=absent`，与判据一致 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENC-MJMFT[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mft/mjpgdec/`、`!gpu-win:mft/mjpgdec/mjpgtest_*`、`!gpu-win:mft/mjpgdec/mjpgtool.c`、`gpu-win:mft/build-mft.ps1`、`gpu-win:driver/rk3588gpu-mjpgdec-addreg.inf`、`gpu-win:mesa/tests/mjpgprobe/` | — |
| `unit` | L2 | `pwsh -NoProfile -File mft/build-mft.ps1 -Arch x64 -OutDir tmp/green/mft && tmp\green\mft\x64\mjpgtool.exe selftest` | `^mjpgtool selftest: PASS \([1-9][0-9]* checks\)$` |
| `infcheck` | L2 | `pwsh -NoProfile -File mft/build-mft.ps1 -Arch x64 -OutDir tmp/green/mft && tmp\green\mft\x64\mjpgtool.exe infcheck driver\rk3588gpu-mjpgdec-addreg.inf` | `^mjpgtool infcheck: PASS \([1-9][0-9]* checks\)$` |
| `unit-probe` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only mjpgprobe -Src {mesa-src} && mesa\tests\out\x64\mjpgprobe.exe -selftest` | `^mjpgprobe: PASS \(mode=selftest checks=[1-9][0-9]*\)$` |
| `tdr-rebuild` | 切片 | `VID-ENC-MJMFT:tdr-rebuild` | — |
| `default-reg` | 切片 | `VID-ENC-MJMFT:default-reg` | — |
| `decode-all` | 切片 | `VID-ENC-MJMFT:decode-all` | — |
| `stream` | 切片 | `VID-ENC-MJMFT:stream` | — |

- `code` 取 [README.md](README.md)"代码位置"表里本模块的文件：MFT 的源码目录（不含单测工具 `mjpgtool.c` 与 `mjpgtest_*.h` 各组用例）、构建脚本、入库的注册片段与探针 `mjpgprobe`。`tools/build.ps1` 是各组件共用的打包脚本；ARM64X 垫片的源码 `umdfwd/mftshim.c` 写在 [MFT 注册](../registration/README.md)（`VID-ENC-REG`）的表里；两者都不写进来。
- `unit` 与 `infcheck` 先用 `mft/build-mft.ps1` 编 x64 的 DLL 与 `mjpgtool.exe`（产物进 `tmp\green\mft\x64\`，源文件没变时不重编），再分别运行"电脑上的自测"一节的 `selftest` 与 [reference.md](reference.md) 的 `infcheck`。两者的项数随本机是否有硬件 D3D11 设备、是否注册了别家的硬件解码 MFT 而变（缺的项写 `skip`、不计数），通过一格不写死项数。
- `unit-probe` 编 x64 的 `mjpgprobe` 并运行 `-selftest`：设备丢失的容忍判定 `PrbTdrDecide` 等纯函数，不建设备、不激活 MFT。
- `tdr-rebuild` 判"开发板判据"开头的设备丢失两项（自建设备与客户的设备管理器）：不写视频开关、不为开关额外重启（两步里的 `pnputil /restart-device` 是被测的设备丢失故障注入）。`default-reg` 从缺省状态验证（不写开关、不重启）：判注册值、四个专利开关的缺省值、下面逐项判据的第 1 步（三种进程的枚举与激活）以及三种进程经 `-enum` 硬件解码内置图 `jpeg-testorig` 与内核日志干净。两片共用模块顶层 `Preflight` 核对 `Parameters\VideoJpeg`（没写或 1）与 `Parameters\HwSch`（没写或 0），都没有可见画面、不需要有人在场。
- 逐项判据的第 2 步全图组（`-image all` 与 `-manager none`）及第 3～6 步（YUY2 与格式变化、长一点的流、Source Reader、摄像头）在判据文件里没有切片，本表不判。
