# 硬件 MFT 的测试：枚举探针、测试 MFT 与开发板判据

本文件说明查证硬件 MFT 枚举与激活规则所用的两个工具、驱动上游 MFT 编码的端到端编码探针 `hmftenc`、电脑上的自测与对照读数，以及开发板上的判据与验证记录。规则与结论见 [platform.md](platform.md)。

- 文档号：`VID-ENC-HMFT`。

## 工具

三个工具都在 `mesa/tests/hmftprobe/`，x64、x86 与 ARM64 都编（`mesa/tests/build-tests.ps1` 的 x86 程序表含这三个），不开窗口，不绘制任何内容，输出全部是英文。

| 文件 | 产物 | 用途 |
|---|---|---|
| `hmftprobe.c` | `hmftprobe.exe` | 枚举硬件视频编码 MFT 并打印属性；在开发板上注册与注销测试 MFT；在电脑上自测 |
| `hmfttest.c`、`hmfttest.def` | `hmfttest.dll` | 最小测试 MFT：一个进程内 COM 类，只实现 `IMFTransform`，不编码，不使用 D3D |
| `hmftenc.c` | `hmftenc.exe` | 端到端编码探针：直接装 MFT 的 DLL、经系统枚举激活或经 Sink Writer 选编码器，编一段 H.264 或 HEVC，核对帧数、语法与 H.264 的 PSNR |

两个编码 MFT 的 CLSID、友好名与注册值取自同目录的 `hmftreg.h`。`hmftenc` 的源图样、PSNR 下限与语法核对取 `mesa/tests/vencprobe/` 的纯逻辑头。

### 构建

在 `rk3588gpu-win` 仓库根目录运行。`-Src` 只用于脚本核对 Vulkan 头是否存在，三个工具都不使用它。

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only hmftenc,hmftprobe,hmfttest -Src <mesa 源码树>
```

结果：末行为 `BUILD-TESTS PASS arch=arm64 programs=3 warnings=0 machine=ARM64`。x64 换成 `-Arch x64`，末行的 `machine` 为 `X64`。产物在 `mesa\tests\out\<架构>\`。

### 测试 MFT

- CLSID：`{6F4FCA6B-708A-4957-B07B-B3C4C3ED3070}`。
- 友好名：`gpu-win HMFT Test Encoder`。
- 导出 `DllGetClassObject` 与 `DllCanUnloadNow`，不导出 `DllRegisterServer`。注册只由 `hmftprobe register` 完成，这样注册只有一条路径，并且可以带 `-vendor` 参数。
- `GetAttributes` 返回的属性仓含"Hardware MFTs"说明页要求的三项：`MF_TRANSFORM_ASYNC` = 1、`MFT_ENUM_HARDWARE_URL_Attribute` = 友好名、`MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE` = 1。
- `GetStreamLimits` 与 `GetStreamCount` 按一个输入流、一个输出流回答；其余方法返回 `E_NOTIMPL`。

### 子命令

| 子命令 | 写注册表 | 输出 |
|---|---|---|
| `list [-activate]` | 否 | 每个结果一行，每次枚举之后一行 `SUMMARY`；末行 `RESULT: <n> enumeration(s), <m> MFT line(s)` |
| `chromium [-codec h264\|hevc]` | 否 | 照 Chromium 取编码器的两步（见下文“chromium 子命令”）；末行 `RESULT: chromium codec=<编码> encoders=<n> first=ours\|other\|none profiles=ok\|fail\|activate-fail\|- hr=<HRESULT>` |
| `register <hmfttest.dll 的完整路径> [-vendor <字符串>]` | 是，要管理员 | 每步一行 `step <步骤>: ok` 或 `step <步骤>: FAIL hr=<HRESULT>`；末行 `RESULT: registered` 或 `RESULT: register failed` |
| `unregister` | 是，要管理员 | 同上；末行 `RESULT: unregistered` 或 `RESULT: unregister failed` |
| `selftest <hmfttest.dll 的路径>` | 否 | 每项一行 `check <项>: ok` 或 `FAIL`；末行 `hmftprobe selftest: PASS (<n> checks)` 或 `hmftprobe selftest: FAIL (<第一处不符>)` |

`list` 的枚举次序：

1. `MFTEnumEx`，类别 `MFT_CATEGORY_VIDEO_ENCODER`，输入输出类型不限，依次用五组标志：`0x4`（硬件）、`0x44`（加排序）、`0xC4`（批准的插件）、`0x144`（网页插件）、`0x244`（Edge 模式的网页插件）。
2. 用 DXGI 列出全部适配器，每个适配器一行 `ADAPTER index=<序号> luid=<高位>:<低位> vendor=<VendorId> device=<DeviceId> flags=<标志> desc="<描述>"`。
3. 对每个适配器，用 `MFTEnum2` 带 `MFT_ENUM_ADAPTER_LUID` 以 `0x4`、`0x44` 各枚举一次。

结果行的字段：

| 字段 | 取值 |
|---|---|
| 第 1 个词 | 枚举函数：`MFTEnumEx` 或 `MFTEnum2` |
| `flags` | 枚举标志 |
| `adapter` | `MFTEnum2` 用的适配器 LUID；`MFTEnumEx` 写 `-` |
| `idx` | 在结果里的序号，从 0 开始 |
| `name` | `MFT_FRIENDLY_NAME_Attribute` |
| `clsid` | `MFT_TRANSFORM_CLSID_Attribute`；没有时写 `-` |
| `vendor` | `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute`；没有时写 `-` |
| `url` | `MFT_ENUM_HARDWARE_URL_Attribute` |
| `merit` | `MFT_CODEC_MERIT_Attribute`；没有时写 `absent` |
| `luid` | 激活对象上的 `MFT_ENUM_ADAPTER_LUID`；没有时写 `absent` |
| `tflags` | `MF_TRANSFORM_FLAGS_Attribute`，即注册时的标志 |
| 行尾 `TEST` | 该结果是测试 MFT |

带 `-activate` 时，每个结果下面多一行 `activate hr=<ActivateObject 的 HRESULT> merit_hr=<MFGetMFTMerit 的 HRESULT> merit=<读数> async=<MF_TRANSFORM_ASYNC> dynfmt=<MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE> luid_after=<激活之后的 MFT_ENUM_ADAPTER_LUID>`。激活之后探针调用 `ShutdownObject`。探针不设 `MF_TRANSFORM_ASYNC_UNLOCK`，也不调用其它 `IMFTransform` 方法，因此激活不会开始编码。

`chromium` 子命令照 Chromium 的 `MediaFoundationVideoEncodeAccelerator` 取硬件编码器，只读、不编码：

1. 枚举：DXGI 的每个适配器各调用一次 `MFTEnum2`（标志 `0x44`，输入 NV12，输出所编码的格式，带该适配器的 `MFT_ENUM_ADAPTER_LUID`），结果按适配器次序接起来，每个结果一行 `CHROMIUM enum adapter=<序号> luid=<LUID> idx=<序号> order=<总序号> name="<友好名>" clsid=<CLSID> vendor=<厂商号> merit=<优先级> tflags=<注册标志> ours=<0|1>`，第一个另写一行 `CHROMIUM first ...`，Chromium 选的就是它 [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:306-390]。
2. 查编码能力：激活第一个，不设 `MF_TRANSFORM_ASYNC_UNLOCK`、不给设备管理器，以 Chromium 的输出类型（1920x1080、30 帧、9 Mbps、逐行、H.264 级别 5.2）调 `SetOutputType`，再读 `MF_VIDEO_MAX_MB_PER_SEC` [参考: ext-src\chromium-mf-encode\mf_video_encoder_shared_state.cc:172-193]。这一步失败时 Chromium 不为这一编码报任何支持档，网页的 WebRTC 与 MediaRecorder 改用软件编码。

`register` 写入的内容：

| 项 | 取值 |
|---|---|
| COM 类 | `HKLM\SOFTWARE\Classes\CLSID\{6F4FCA6B-708A-4957-B07B-B3C4C3ED3070}\InprocServer32`：缺省值为 DLL 路径，`ThreadingModel` = `Both` |
| 类别 | `MFT_CATEGORY_VIDEO_ENCODER` |
| 标志 | `MFT_ENUM_FLAG_ASYNCMFT \| MFT_ENUM_FLAG_HARDWARE`（`0x6`） |
| 属性 | `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute` = `VEN_1414`（`-vendor` 替换这一项）；`MFT_ENUM_HARDWARE_URL_Attribute` = 友好名；`MF_SA_D3D11_AWARE` = 1；`MF_SA_D3D12_AWARE` = 1；不写优先级 |
| 输入类型 | NV12、P010、AYUV |
| 输出类型 | H.264 |

类别、标志、四个属性与输入输出类型与 mesa 上游 Media Foundation 前端的 H.264 注册逐项相同，只有 CLSID 与友好名不同。因此测试 MFT 的枚举与激活结果可以直接用于上游前端的 MFT。任一步失败时，`register` 撤回已写的两项。`unregister` 调用 `MFTUnregister`，再删除 COM 类的键与类别键 `HKLM\SOFTWARE\Classes\MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\6f4fca6b-708a-4957-b07b-b3c4c3ed3070`；键不存在时写 `ok (absent)`。开发板实测：`MFTUnregister` 删除变换键，但不删除类别键。

### 电脑上的自测

`selftest` 不写注册表，只在本进程内注册。

```
mesa\tests\out\x64\hmftprobe.exe selftest <工作树>\mesa\tests\out\x64\hmfttest.dll
```

结果：末行为 `hmftprobe selftest: PASS (16 checks)`。

核对项依次为：

1. 载入 DLL，取得两个导出与类工厂。
2. 用 `MFTRegisterLocal` 以 `0x6`（与 `register` 相同）在本进程内注册。
3. 以 `0x54`（本地、硬件、排序）枚举，测试 MFT 不在列。
4. 以 `0x56`（再加异步）枚举，测试 MFT 排在第一位。
5. 激活成功；属性仓里三项的取值正确。
6. `MFGetMFTMerit` 返回失败。
7. `MFTUnregisterLocal` 之后再枚举，测试 MFT 不在列；`DllCanUnloadNow` 返回 `S_OK`。

第 3、4 项对应的规则：本进程注册的硬件 MFT 只在枚举标志含 `MFT_ENUM_FLAG_ASYNCMFT` 时出现；以只有硬件标志（`0x4`）本地注册的 MFT 在任何标志组合下都不出现。本地注册的激活对象上没有友好名与 CLSID，只有 `MF_TRANSFORM_FLAGS_Attribute`（取值为注册时的标志），探针按"没有 CLSID 且标志等于注册标志"识别测试 MFT，激活之后再按 URL 属性确认。本地注册的激活对象对测试 MFT 的 `ShutdownObject` 返回 `E_NOTIMPL`，该返回值不来自测试 MFT 的任何方法；探针只打印这一项，不判定。

### 有优先级证书的硬件 MFT：电脑上的对照读数

电脑上 `list -activate` 的读数（NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770）：

| 项 | 读数 |
|---|---|
| `0x4`、`0x44`、`0xC4` | 各 11 个：NVIDIA 3 个（HEVC、AV1、H.264，`merit=8`），Intel 4 个（VP9、H265、AV1、H.264，`merit=7`）各列两次 |
| `0x144`、`0x244` | 0 个 |
| 厂商号 | NVIDIA `VEN_10DE`，Intel `VEN_8086` |
| URL | NVIDIA 是友好名；Intel 是 `AA243E5D-2F73-48c7-97F7-F6FA17651651` |
| `tflags` | 全部 `0x4` |
| `luid`、`luid_after` | 全部 `absent` |
| 激活 | 全部 `hr=0x00000000`；`MFGetMFTMerit` 成功，读数与 `merit` 属性相同；`async=1`、`dynfmt=1` |
| `MFTEnum2` | 三个 NVIDIA 适配器（`VendorId` `0x10DE`）各 3 个；Intel 适配器（`0x8086`）8 个；Microsoft Basic Render Driver（`0x1414`）0 个 |

## 端到端编码探针 hmftenc

`hmftenc.exe` 用上游 Media Foundation 前端编出的硬件编码 MFT 编一段 NV12 图样，核对码流，判定这个 MFT 能否在指定的适配器上编码。它不开窗口，不绘制，不写注册表；图样只写进内存。

### 用法

```
hmftenc.exe -codec h264|hevc (-dll <MFT 的 DLL 全路径> | -enum) [-adapter <DXGI 序号>] [-frames <n>] [-qp <q> | -cbr <kbps>] [-norate] [-width <w> -height <h>] [-save <文件>] [-order upstream|chromium] [-input mem|gpu|gpu-shared]
```

- 缺省值：`-frames 60 -qp 26 -width 320 -height 240`。宽高取 16～4096 的偶数。
- `-frames` 取 1～64。H.264 的核对用系统解码器整段解码，一段最多取出 64 帧，因此探针拒绝更大的值。
- 退出码：0 为 PASS，1 为 FAIL，2 为用法错误（末行同样是 `hmftenc: FAIL (...)`）。
- `-dll`：用 `LoadLibraryW` 装载全路径，取 `DllGetClassObject` 与类工厂，以 `IID_IMFTransform` 实例化。不经注册表，电脑上的自测用它。CLSID 取 `hmftreg.h` 里该编码的值：H.264 为 `{8994DB7C-288A-4C62-A136-A3C3C2A208A8}`，HEVC 为 `{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}`。
- `-enum`：在选定的适配器上调用 `MFTEnum2`（类别 `MFT_CATEGORY_VIDEO_ENCODER`，标志 `0x44`，输出类型为该编码，属性带 `MFT_ENUM_ADAPTER_LUID`），按 `MFT_TRANSFORM_CLSID_Attribute` 找到表里的 CLSID 再 `ActivateObject`。前提是驱动包已注册该 MFT，开发板判据用它。
- 适配器：给了 `-adapter` 就用它；否则按 `mesa/tests/common/adapterpick.h` 选出本驱动的适配器；都没有时取第一个非软件适配器中 D3D12 报告支持该编码（`D3D12_FEATURE_VIDEO_ENCODER_CODEC`）的一个。D3D12 设备依次试功能等级 `11_0`、`1_0_CORE`。
- 码率：缺省 CQP，先设 `CODECAPI_AVEncCommonRateControlMode` = `eAVEncCommonRateControlMode_Quality`，再设 `CODECAPI_AVEncVideoEncodeQP`；上游 MFT 只在 `Quality` 模式下接受 QP [参考: mesa 26.0.8/src/gallium/frontends/mediafoundation/codecapi.cpp:1041]。`-cbr` 设 CBR 与平均码率。
- `-norate`：输出类型不设 `MF_MT_AVG_BITRATE`（尺寸、帧率与 profile 照旧设），用来走 HMFT 在缺这个属性时按分辨率与帧率推缺省码率那一路，见 [design.md](design.md) 的"输出类型没有码率时按分辨率与帧率推缺省值"。只配 `-dll` 与 `-enum`；`-sinkwriter` 的输出类型必须带这个属性，给了是用法错误。运行开头多一行 `RATE no MF_MT_AVG_BITRATE ...`。
- 驱动次序照上游单测 [参考: mesa 26.0.8/src/gallium/frontends/mediafoundation/test/hmft_simple_encode_test.cpp:29]：解锁异步、`MFT_MESSAGE_SET_D3D_MANAGER`（D3D12 设备管理器）、码率、输出类型、输入类型（NV12）、`BEGIN_STREAMING` 与 `START_OF_STREAM`，再进入事件循环。输入是系统内存的样本，样本时间按 30 帧每秒。
- `-order chromium`：照 Chromium 的 `Initialize` 改次序：解锁异步、码率、输出类型、输入类型，最后才 `MFT_MESSAGE_SET_D3D_MANAGER` [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:530-541,659-710]。输出多一行 `ORDER chromium: ...`（缺省为 `ORDER upstream: ...`）。不适用于 `-sinkwriter`。
- 硬件 MFT 按异步模型工作。MFT 的属性仓里 `MF_TRANSFORM_ASYNC` 不为 1 时，探针判 FAIL，不按同步模型驱动它。
- `-input`：编码器拿到的输入，缺省 `mem`（系统内存的 NV12，MFT 自己拷进 D3D12 资源）。`gpu` 与 `gpu-shared` 在选定适配器上建 D3D11 设备（`D3D11_CREATE_DEVICE_VIDEO_SUPPORT`，打开多线程保护），设备管理器装这个 D3D11 设备，每帧新建一张 NV12 纹理、经 `MFCreateDXGISurfaceBuffer` 包成样本交出，走上游前端 `encode.cpp` 的 D3D11 输入路径：
  - `gpu`：纹理只带 `D3D11_BIND_RENDER_TARGET`、不可共享，与 Sink Writer 插入的视频处理器的输出相同。前端 `CreateSharedHandle` 失败，另建一张只带 `D3D11_BIND_SHADER_RESOURCE`、`SHARED | SHARED_NTHANDLE` 的 NV12 拷进去，在 D3D12 一侧打开那一张。
  - `gpu-shared`：纹理只带 `D3D11_BIND_SHADER_RESOURCE`、`SHARED | SHARED_NTHANDLE`，前端直接在 D3D12 一侧打开它。
  - 两种都经共享栅栏同步：前端在 D3D11 的立即上下文上 `Signal`，D3D12 编码队列 `Wait` 同一个值。探针每帧先从 `STAGING` 纹理拷一遍平灰的哨兵（Y=200、UV=128），再拷图样，`Flush` 之后交出。

### Sink Writer 模式

```
hmftenc.exe -codec h264|hevc -sinkwriter [-manager d3d12|d3d11|none] [-expect-ours] [-frames <n>] [-adapter <DXGI 序号>] [-save <文件>] [-input mem|gpu|gpu-shared]
```

探针不自己激活 MFT，由 Sink Writer 按系统的注册与排序选编码器，编一段写进 MP4，再用 Source Reader 读回核对。这一路与应用录屏、转码时系统选编码器的路径相同。

- `-sinkwriter` 与 `-dll`、`-enum` 互斥，也不接受 `-qp`、`-cbr`：码率控制用编码器的缺省设置，输出类型的平均码率为 2,000,000。`-manager` 缺省为 `d3d12`。
- Sink Writer 缺省不用硬件编码器，探针设 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` = 1 [参考: `ext-src\ms-win32-medfound\desktop-src\medfound\mf-readwrite-enable-hardware-transforms.md`:25]。
- 设备管理器经 `MF_SINK_WRITER_D3D_MANAGER` 交入，值是 `IMFDXGIDeviceManager` [参考: `ext-src\ms-win32-medfound\desktop-src\medfound\mf-sink-writer-d3d-manager.md`:15]：
  - `d3d12`：装选定适配器上的 D3D12 设备。开发板判据用这一种。
  - `d3d11`：在同一适配器上以 `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` 建 D3D11 设备，打开多线程保护后装入。开发板实测这一种下 Sink Writer 选中本项目 HMFT（D3D12 一种不选）；开发板判据 `VID-ENC-HMFT:d3d11-input` 用它加 `-input gpu`。
- `-input gpu|gpu-shared` 与直接驱动模式同一做法，纹理建在 `d3d11` 的设备上；不给 `-manager` 时取 `d3d11`，给了别的时是用法错误。
  - `none`：不设设备管理器。
- 选定的适配器不报告 D3D12 编码能力时，`d3d12` 判 FAIL；`d3d11` 与 `none` 不把 D3D12 设备交给编码器，只写一行 `INFO`，继续运行。
- 选中的编码器：`BeginWriting` 之后、写入第一帧之前，用 `IMFSinkWriterEx::GetTransformForStream` 逐个序号取变换，取到类别为 `MFT_CATEGORY_VIDEO_ENCODER` 的一个，读它属性仓里的 `MFT_FRIENDLY_NAME_Attribute` 与 `MFT_ENUM_HARDWARE_URL_Attribute` [SDK: `um/mfreadwrite.h`:1525]。`Finalize` 之后变换链已拆除，因此在写入之前取。
- `-expect-ours`：选中的编码器友好名必须等于 `hmftreg.h` 里该编码的友好名（`Microsoft AVC DX12 Encoder HMFT` 或 `Microsoft HEVC DX12 Encoder HMFT`），否则 FAIL，原因写出选中的编码器名。
- 逐帧 `WriteSample` 系统内存的 NV12（`-input gpu`、`gpu-shared` 时是 D3D11 纹理；图样与直接驱动模式相同），之后 `Finalize`。看门狗把写入与 `Finalize` 合为一个阶段，上限 30 秒；读回另一个阶段，上限 30 秒。
- 读回：`MFCreateSourceReaderFromURL` 打开 MP4，只选第一个视频流，不设解码输出类型，读到的是压缩样本。核对原生子类型是该编码、样本数等于 `-frames`、第一个样本带 `MFSampleExtension_CleanPoint`。H.264 另开一次 Source Reader，输出类型设 NV12（系统的 H.264 解码器），逐帧判读（见下文"核对项"第 4 条）；设不上 NV12 时写 `FRAMES input=<…> decode=skip (…)`，不判。
- MP4 写到 `-save` 给的文件；不给时写到 `%TEMP%\hmftenc-<codec>-<进程号>.mp4`，结束时删除。

### 输出行

| 行 | 内容 |
|---|---|
| `ADAPTER index=<n> vendor=<VendorId> luid=<高>:<低> desc="<说明>" <结论>` | 每个 DXGI 适配器一行，行尾写 `adapterpick.h` 选法的结论；同一结论再次出现时写 `(same as index <n>)` |
| `ADAPTER index=<n> vendor=<VendorId> luid=<高>:<低> desc="<说明>"` | 行尾没有结论的最后一行 `ADAPTER`：选中的适配器 |
| `d3d12 encoder codec <codec> supported=<0\|1> hr=<HRESULT>` | 选中的适配器是否支持该编码；不支持时 FAIL |
| `INFO the RK3588 driver reports the D3D12 <codec> encoder only when Parameters\VideoEnable is 1, Parameters\VideoEnc is 1 or 2, HwSch is absent or 0 and the adapter key value <VideoEncodeH264\|VideoEncodeHevc> is 1 (see the D3D12 video module)` | 只在选中的是本驱动的适配器、能力查询成功而 `supported=0` 时出现，紧接在上一行之后，末行不变。本驱动的 D3D12 视频编码缺省关，要同时满足四项才报支持：服务的 `Parameters` 子键下 `VideoEnable` 为 1（视频单元上电，`0xE08` 报视频开且正在运行；取 2 时只对这一次启动生效，驱动读后写回 0）、`VideoEnc` 为 1 或 2（编码核 0 上电，VEPU580 才有节点；2 同样只对这一次启动生效）、`HwSch` 不存在或为 0（硬件调度生效时编码核不上电）、适配器键下该标准的专利开关为 1。判定见 [D3D12 视频接口的设计](../../d3d12-video/ddi/design.md)的"三类判定的门槛与报出"一节 |
| `ENUM mode=enum count=<n> hr=<HRESULT>` 与各项 `item=<i> clsid=<CLSID> name="<友好名>"` | 只在 `-enum` 时出现：`MFTEnum2` 的结果 |
| `ACTIVATE mode=<dll\|enum> clsid=<CLSID> hr=<HRESULT>` | 激活结果；`-enum` 找不到表里的 CLSID 时 `hr` 为 `MF_E_NOT_FOUND`（`0xC00D36D5`） |
| `SETUP step=<n> call=<调用> begin` 与 `SETUP step=<n> call=<调用> hr=<HRESULT> ms=<毫秒>` | 建立阶段每一步调用前后各一行，序号从 1 起。`call=` 按出现次序取：<br>两种模式共有：`D3D12CreateDevice`、`CheckFeatureSupport(VIDEO_ENCODER_CODEC)`（没有给 `-adapter`、又没有本驱动的适配器时，先在逐个试过的适配器上各一对，选中的适配器上再查一次 `CheckFeatureSupport`）、`MFCreateDXGIDeviceManager`、`IMFDXGIDeviceManager::ResetDevice`（Sink Writer 模式在 `-manager none` 时没有这两步，`-manager d3d11` 时之前另有 `D3D11CreateDevice`）。<br>直接驱动模式：`-dll` 时 `DllGetClassObject`、`IClassFactory::CreateInstance`；`-enum` 时 `MFTEnum2`，之后每个列出的激活对象各有 `IMFActivate::GetGUID(MFT_TRANSFORM_CLSID_Attribute)` 与 `IMFActivate::GetAllocatedString(MFT_FRIENDLY_NAME_Attribute)`，CLSID 相符的一个再有 `IMFActivate::ActivateObject`；然后 `ProcessMessage(SET_D3D_MANAGER)`、`CODECAPI_AVEncCommonRateControlMode`、`CODECAPI_AVEncVideoEncodeQP`（`-cbr` 时为 `CODECAPI_AVEncCommonMeanBitRate`）、`IMFTransform::SetOutputType`、`IMFTransform::SetInputType`、`ProcessMessage(NOTIFY_BEGIN_STREAMING)`、`ProcessMessage(NOTIFY_START_OF_STREAM)`。<br>Sink Writer 模式：`MFCreateSinkWriterFromURL`、`IMFSinkWriter::AddStream`、`IMFSinkWriter::SetInputMediaType`（Sink Writer 在这一步里选编码器，上游 MFT 的建立与能力查询发生在这里）、`IMFSinkWriter::BeginWriting`。<br>只有 `begin` 行、没有结束行的一步就是停住的一步 |
| `step <步骤>: FAIL hr=<HRESULT>` | 被拒的一步：解锁异步、设置设备管理器、码率、类型、开始流，或 Sink Writer 模式的建设备、建 Sink Writer、加流、设类型、开始写入 |
| `ENCODE codec=<codec> frames_in=<n> frames_out=<n> bytes=<n> first_clean_point=<0\|1>` | 编码循环的结果 |
| `VERIFY nal=ok decode=<ok\|skip> psnr_min=<y>/<u>/<v> floor=<f>` | 语法核对通过之后的解码与 PSNR |
| `INPUT kind=<gpu\|gpu-shared> format=nv12 bind=0x<绑定位> misc=0x<杂项位> sentinel=200/128` | 只在 `-input gpu`、`gpu-shared` 时出现：每帧纹理的标志（`gpu` 是 `bind=0x20 misc=0x0`，`gpu-shared` 是 `bind=0x8 misc=0x802`）与哨兵值 |
| `RATE no MF_MT_AVG_BITRATE on the output type (-norate): <宽> x <高> at <帧率> fps, the MFT derives the target bitrate` | 只在 `-norate` 时出现：输出类型不带码率属性，码率由 MFT 自己按分辨率与帧率推（MFT 侧另有一行 `MFE_INFO`，见"开发板判据：驱动包中的 MFT"的读数表） |
| `FRAME index=<n> verdict=<match\|previous\|sentinel\|zero\|other> psnr=<y>/<u>/<v> mean=<y>/<u>/<v> want=<y>/<u>/<v>` | 逐帧判读：首帧、末帧与每类不符第一次出现的一帧各一行；`psnr` 是与本帧图样比的三个平面，`mean`、`want` 是解码帧与本帧图样三个平面的均值 |
| `FRAMES input=<mem\|gpu\|gpu-shared> judged=<n> match=<n> previous=<n> sentinel=<n> zero=<n> other=<n> first_bad=<序号:类\|-> last_bad=<…>` | 逐帧判读的计数 |
| `MANAGER kind=<d3d12\|d3d11\|none> ...` | 只在 Sink Writer 模式出现：交给 Sink Writer 的设备管理器；`d3d11` 另写 D3D11 设备的功能等级 |
| `SINKWRITER transform=<i> category=<类别> module=<模块文件名> name="<友好名>"` | 只在 Sink Writer 模式出现，写在 `SINKWRITER manager=` 一行之前：Sink Writer 为该流装上的变换链，每个变换一行，序号从 0 起。类别名同 capprobe 的 `REC transform[<i>]` 行（`video-encoder`、`video-processor`、`video-effect`、`video-decoder`、`multiplexer`，其余写 `unknown`）；`module=` 是实现这个变换的模块（虚表首项所在的已装载 DLL）的文件名，不在任何模块里时写 `-`；`name=` 是友好名，没有时写 `-`。选错编码器时先看 `video-encoder` 那一行：开发板上系统的软件 H.264 编码器是 `mfh264enc.dll`，商店 HEVC 扩展的是 `mfH265Enc.dll`，两者都没有友好名；本项目的是 `rk3588gpu_hmft_h264_arm64.dll` 一类（ARM64 进程的读数）。成因与读数见 [platform.md](platform.md) 的"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT" |
| `SINKWRITER manager=<名> encoder="<友好名>" url="<URL>"` | 只在 Sink Writer 模式出现：Sink Writer 选中的编码器；属性仓里没有该项时写 `-` |
| `READBACK samples=<n> first_clean_point=<0\|1>` | 只在 Sink Writer 模式出现：Source Reader 读回的视频样本数与第一个样本的清洁点 |
| `SAVE file="<文件>" ...` | 给了 `-save` 时写出的文件 |
| `INFO ...` | 不影响判定的说明，例如别家显卡上 PSNR 低于下限 |
| `hmftenc: PASS (codec=<codec> frames=<n> activation=<dll\|enum> adapter=<VendorId>)` | 末行：直接驱动模式通过 |
| `hmftenc: PASS (codec=<codec> frames=<n> activation=sinkwriter manager=<名> encoder="<友好名>")` | 末行：Sink Writer 模式通过 |
| `hmftenc: FAIL (<第一处原因>)` | 末行：失败，括号里写对象、调用与返回值 |

### 核对项

任一项不符即 FAIL：

1. 输出帧数等于输入帧数，第一帧带 `MFSampleExtension_CleanPoint`。
2. 按 Annex B 切 NAL，解析参数集与片头（H.264 用 `vencprobe_core.h` 的 `VpcCheckSyntax`，HEVC 用 `VpcCheckH265Syntax`）。只判四项：编码尺寸与裁剪等于 `-width`、`-height`；第一帧是 IDR；每帧恰好一个片；帧数相等。profile、level、QP 等由 MFT 与码率控制决定，不判。
   - 不判的项在期望结构里明确写成"不核"：HEVC 的参数集期望（`VPC_H265_EXPECT`）与逐帧片头期望（`VPC_H265_FRAME_WANT`，片类型、POC 低位、片 QP、NAL 类型、参考集项数）都先整体写 `VPC_H265_NOCARE`，参数集一侧再写裁剪后的宽高、色度格式 1 与两个位深 0；第一帧是否为 IDR 另按 NAL 类型 19 或 20 判。H.264 的期望结构整体清零，核对器报出的字段不符不判，只取解析出的尺寸、片数与 IDR 标志判上面几项。
   - 期望结构的任何字段留成未初始化时，核对器会把栈上的残值当期望值比较，结果随架构与编译器而变（例如 x86 上报 `slice.nal_unit_type is 19, expected <残值>`，ARM64 同一码流通过）。
3. H.264 另用系统的软件 H.264 解码器整段解码，帧数相等时逐帧算三个平面的 PSNR。CQP 时取最小值与 `VpcPsnrFloor` 比：本驱动的适配器上低于下限 FAIL，别家显卡上只写 `INFO psnr below floor ...`。HEVC 不解码，因为系统可能没有 HEVC 解码器。
4. H.264 逐帧判读（直接驱动模式用第 3 条的解码结果，Sink Writer 模式用 Source Reader 的 NV12 输出；CQP 与 CBR 都判）：每帧与四个候选比三个平面均方误差之和，归到最近的一个——本帧图样（`match`）、上一帧图样（`previous`，编码器读到的是旧内容）、哨兵（`sentinel`，编码器读在 D3D11 的拷贝完成之前）、全 0（`zero`，编码器按行距 0 或空资源读）；最近的一个亮度 PSNR 仍低于 15 dB 时归 `other`。有一帧不是 `match` 即 FAIL，各家适配器一样。

### 失败、超时与崩溃

- MFT 在编码中出错时排队 `MEError` 事件，探针取事件的状态写进末行：`hmftenc: FAIL (MEError from MFT hr=<状态> frames_in=<n> frames_out=<n>)`。上游 MFT 在六处排队 `MEError`，状态都是 `E_FAIL`（`0x80004005`），因此状态值不区分原因；`frames_in` 与 `frames_out` 说明出错时的进度 [参考: mesa 26.0.8/src/gallium/frontends/mediafoundation/mftransform.cpp:1521]。
- 上游在这六处排队 `MEError` 之前都有 `assert( false )`。断言打开时，MFT 静态链接的 CRT 弹出断言框，探针无法抑制它。构建档以 `b_ndebug=true` 关闭断言（见 [design.md](design.md)）。
- 看门狗：`IMFMediaEventGenerator::GetEvent`、`WriteSample` 与 `Finalize` 没有超时参数，探针另起一个线程按阶段限时，每个阶段 30 秒。阶段依次为 `setup`（`SETUP` 行的每一步各算一个阶段，名为 `setup step <n> (<调用>)`；一步返回之后、后一个步骤开始之前的代码另算一个阶段，名为 `setup after step <n> (<调用>)`，超时时说明停在第 n 步之后没有包成步骤的调用里）、`the encode loop` 或 `the sink writer encode`、`verification` 或 `the source reader readback`、`cleanup`。到点仍未完成时写 `hmftenc: FAIL (<阶段> did not finish within 30 s: frames_in=<n> frames_out=<n>)`，不做清理，以退出码 1 结束进程。
- 建立阶段的耗时：上游 MFT 在 `ProcessMessage(SET_D3D_MANAGER)` 里读一遍编码能力，在 `SetOutputType` 里读两遍（`CheckMediaType` 与 `OnOutputTypeChanged` 各一遍）[参考: mesa 26.0.8/src/gallium/frontends/mediafoundation/mftransform.cpp:321、528、2459]。一遍是 `encoder_capabilities::initialize` 的 36 次 `get_video_param`，其中 33 次让 gallium d3d12 重新做一整轮能力查询，每轮不缓存 [参考: mesa 26.0.8/src/gallium/frontends/mediafoundation/encoder_capabilities.cpp:29；mesa 26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:2420、2531]。一轮向驱动发出 83 次查询：视频处理支持（第 5 类）按 23 种尺寸各一次，每次之前两次格式支持查询（`pfnCheckFormatSupport`），共 69 次 [参考: mesa 26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:906-976 的 `d3d12_has_video_process_support`]；再加编码一侧 10 类 14 次：第 31、32、34、35、40、42、43、45 类各一次，第 33 类两次，第 38 类四次。每轮中第 38 类四次与第 45 类一次另各有一行原因，一轮共写 88 行日志。三遍合计 99 轮（33 × 3）、8217 次查询（99 × 83），回答每轮相同。
- 开发板实测（x64 版 `hmftenc` 在 ARM64 上模拟运行，每个查询都写一行立即写盘的日志）：一轮约 0.24 s，即约 2.7 ms 一行（0.24 s ÷ 88 行）；99 轮约 24 s（99 × 0.24 s）。30 秒限时到点时，日志里第 5 类每种尺寸 89～90 次（共 2050 次，即 89 轮整轮加第 90 轮的前 3 种尺寸），停在第三遍（第 67～99 轮）。用户态驱动的"只写一次"日志对重复的查询行只计数、不写盘，一轮的耗时随之降到查询本身的耗时。
- 探针调用 `SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX)`，崩溃不弹系统错误框。
- MFT 调用 `abort` 时：发布版 CRT 不显示消息，经 `__fastfail(FAST_FAIL_FATAL_APP_EXIT)` 结束进程 [SDK: `C:\Program Files (x86)\Windows Kits\10\Source\10.0.26100.0\ucrt\startup\abort.cpp`:46]。这时进程直接结束，没有 PASS 或 FAIL 末行，退出码不为 0。

### 录制列表关闭失败与清理

视频架构与 CPU 的 IO 不一致时（例如本驱动在开发板上把 `D3D12_FEATURE_VIDEO_ARCHITECTURE` 回答为不一致），运行时在 `EncodeFrame` 的参数校验里拒绝 READBACK 的码流，关闭录制列表的 `Close` 返回错误。这一路径在电脑上（IO 一致）不能制造，按开发板上的读数核对：

1. 第一次 `ProcessInput` 返回运行时的原始错误（当前证据下为 `E_INVALIDARG` `0x80070057`），不再先回 `S_OK`、到第二次输入才回 `MF_E_UNEXPECTED`（`0xC00D36BB`）。探针末行 `hmftenc: FAIL (...)` 写出该值。
2. 清理在看门狗的 30 秒内结束：`EncRelease`、`MFShutdown` 与卸载 DLL 都完成，不出现 `cleanup did not finish within 30 s`。
3. 日志：关闭失败时驱动写 `d3d12_video_encoder_flush - Can't close command list with HR <值>`；`ProcessInput` 写 `command list close failed, hr=<值>`；工作线程首次丢弃写 `Dropping frame <n> without completion fence: flushing=<0|1> pAsyncFence=NULL`，退出时写这一原因的丢弃总数。
4. 正常路径不变：电脑上 H.264 与 HEVC 仍各 60 帧 `PASS`，`ENCODE` 行的 `bytes` 与改动前相同（14765、17256）。

### 码流的读回

视频架构与 CPU 的 IO 不一致时，`EncodeFrame` 的码流资源不能落在 READBACK 映成的 WRITE_BACK 自定义堆。核对项：

1. 码流目标为 DEFAULT：`m_spBitstreamShadowBuffers` 每个池槽位、每一片各一份，`EncodeFrame` 与 `EncodeFrame1` 的 `CompressedBitstream` 只指向它；前端交来的 READBACK 缓冲只作复制目标。
2. 复制在新增的复制队列上、位于帧完成栅栏之前：驱动日志有 `Copying <n> bytes of bitstream from internal DEFAULT buffer <指针> to host buffer <指针> for fenceValue: <值>`。
3. `pAsyncFence` 覆盖读回：帧完成栅栏由复制队列在全部复制之后发出；`get_feedback` 与前端对 READBACK 缓冲的映射都在这个栅栏之后，池槽位复用、复制分配器复位与内部目标销毁也不早于这一点。
4. 正常路径不变：电脑上 H.264 与 HEVC 各 60 帧 `PASS`、`ENCODE` 行的 `bytes` 与改动前相同；本机 NVIDIA 上复制路径会间歇设备移除，属平台限制，待开发板验证。

### 解析元数据的读回

视频架构与 CPU 的 IO 不一致时，解析输出同样不能直接写进 READBACK 缓冲（`ResolvedLayoutMetadata.pBuffer` 要处于 `VIDEO_ENCODE_WRITE`，READBACK 堆不允许这个状态）。核对项：

1. 解析目标为 DEFAULT：`d3d12_video_encoder_prepare_output_buffers` 建的解析目标使用 `D3D12_HEAP_TYPE_DEFAULT`、初始 `D3D12_RESOURCE_STATE_COMMON`；`ResolveEncoderOutputMetadata` 与 `ResolveEncoderOutputMetadata1` 的输出参数指向它，原来的 READBACK 缓冲只作复制目标。
2. 解析结果整份复制：驱动日志有 `Copying <n> bytes of resolved metadata from DEFAULT target <指针> to host READBACK buffer <指针> for fenceValue: <值>`，一帧一片时 `<n>` 为 96。
3. `get_feedback` 晚于读回完成：复制与码流读回记录在同一条复制列表上，复制队列在列表执行之后发出帧完成栅栏；`get_feedback` 对同一栅栏的等待与随后对 READBACK 缓冲的映射都在这之后，解析目标的复用与销毁也不早于这一点。

### 切片、后置头部与统计输出的读回

后置头部的码流、切片的大小与偏移报告、帧 PSNR 也都是编码或解析的输出，在非 IO 一致的视频架构上不能直接写 READBACK 资源。核对项：

1. heap 与状态：后置头部目标（`spStagingBitstreamTargets`）、切片的大小与偏移目标（`pspSubregionSizesTargets`、`pspSubregionOffsetsTargets`）、帧 PSNR 目标（`m_spFramePsnrTarget`）都是 `D3D12_HEAP_TYPE_DEFAULT`、初始 `D3D12_RESOURCE_STATE_COMMON`。`EncodeFrame` 与 `ResolveEncoderOutputMetadata1` 的输出参数只指向这些目标；主机侧的暂存码流缓冲、大小与偏移的两族资源、PSNR 缓冲只作复制目标。
2. 复制次序：整帧模式的码流、帧 PSNR 与解析元数据复制记录在同一条复制列表上，复制队列等解析完成栅栏之后执行。切片模式的每片码流与大小、偏移记录在该片自己的复制列表上，复制队列先等该片的编码通知栅栏、执行该片的列表、再发出该片的读回完成栅栏；自动切片布局改为等最后一片的编码栅栏。`flush` 在复制队列上的最后一笔 `Signal` 是帧完成栅栏，全部复制都在它之前。
3. 前端的取用点：`get_slice_bitstream_data` 等该片的读回完成栅栏之后才映射大小与偏移缓冲，交给前端的 `slice_fences[i]` 就是这条读回完成栅栏；`get_feedback` 与 `pAsyncFence` 仍在帧完成栅栏上。
4. 每片复制列表的分配器在池槽位的完成栅栏之后复位，资源复用与销毁都不早于读回完成点。
5. 没有关闭的分支：QP、SATD 与比特分配三种统计由前端 `stats_buffer_manager::CreateSample` 建成 DEFAULT 堆纹理，GPU 直接写，应用按 D3D12 资源取用，不经主机读回，因此没有改动；帧 PSNR 的前端缓冲仍是 `PIPE_USAGE_STAGING`（应用要映射它），读回在驱动侧的复制列表上完成。没有经能力回答报告不支持的统计或切片分支。
6. 只做代码核对的路径：本驱动只报一帧一片，`encode_bitstream_sliced` 与 `D3D12_VIDEO_ENCODER_COMPRESSED_BITSTREAM_NOTIFICATION_MODE_SUBREGIONS` 不走到；H.264 与 HEVC 的 `d3d12_video_encoder_build_post_encode_codec_bitstream` 直接返回 0（后置头部只用于 AV1），后置头部路径也不走到。这两条按代码核对上面的 heap、状态、复制次序与栅栏点。
7. 电脑上：同一复制路径在本机 NVIDIA 上会间歇设备移除，MFT 侧表现为 `DXGI_ERROR_DEVICE_REMOVED`（`0x887A0005`）或设备移除后再建资源失败回 `E_OUTOFMEMORY`（`0x8007000E`），属平台限制，读数见下一节的运行记录。

### 电脑上的自测

在 `rk3588gpu-win` 仓库根目录运行。`<HMFTOUT>` 是 `mesa\build.ps1 -Hmft` 的产物目录 `mesa\out\<时间>-hmft`。每次运行在 120 秒的外部超时内结束。

```
mesa\tests\out\x64\hmftenc.exe -codec h264 -dll <HMFTOUT>\x64\msh264enchmft.dll -frames 60 -qp 26
```

```
mesa\tests\out\x64\hmftenc.exe -codec hevc -dll <HMFTOUT>\x64\msh265enchmft.dll -frames 60 -qp 26
```

结果：两次末行都是 `hmftenc: PASS (...)`。再加 `-adapter <序号>` 在另一块显卡上各运行一次，读数按原样记下。负例 `mesa\tests\out\x64\hmftenc.exe -codec h264 -enum`：电脑上没有注册上游 MFT，退出码 1，末行以 `hmftenc: FAIL (MFTEnum2 listed` 开头，写出 `MFTEnum2` 列出的个数与各项 CLSID。

电脑上的读数（MSVC 发布版的 x64 MFT，`b_ndebug=true`；NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770）：

| 运行 | 适配器 | 末行 |
|---|---|---|
| H.264，自动选 | NVIDIA（`0x10DE`，DXGI 序号 0） | `hmftenc: PASS (codec=h264 frames=60 activation=dll adapter=0x10DE)`；`ENCODE ... bytes=14765 first_clean_point=1`；`VERIFY nal=ok decode=ok psnr_min=51.86/31.48/31.38 floor=33.00`，色度低于下限，写 `INFO` 行 |
| HEVC，自动选 | NVIDIA | `hmftenc: PASS (codec=hevc frames=60 activation=dll adapter=0x10DE)`；`bytes=17256` |
| H.264，`-adapter 1` | Intel（`0x8086`） | `hmftenc: FAIL (MEError from MFT hr=0x80004005 frames_in=8 frames_out=0)` |
| HEVC，`-adapter 1` | Intel | `hmftenc: FAIL (MEError from MFT hr=0x80004005 frames_in=8 frames_out=0)` |
| H.264，`-enum` | NVIDIA | `hmftenc: FAIL (MFTEnum2 listed 1 MFT(s) on this adapter [{60F44560-5A20-4857-BFEF-D29773CB8040}], none is the h264 CLSID {8994DB7C-288A-4C62-A136-A3C3C2A208A8}; ...)` |

Intel 上两种编码都在送入 8 帧、取出 0 帧时收到 `MEError`。Intel 的 D3D12 报告支持该编码（`supported=1`），MFT 激活与设置各步都成功。这一结果由上游 MFT 与 Intel 的 D3D12 视频编码决定，与本驱动无关，原因未查明。

Sink Writer 模式，三种设备管理器、两种编码各一次（自动选适配器）：

```
mesa\tests\out\x64\hmftenc.exe -codec h264 -sinkwriter -manager d3d12 -frames 60
```

结果：至少一种设备管理器的两种编码末行都是 `hmftenc: PASS (...)`。电脑上没有注册上游 MFT，Sink Writer 选中的是别家显卡的编码器。负例：在通过的那一种上加 `-expect-ours`，退出码 1，末行写出选中的编码器名。

电脑上的读数（自动选到 NVIDIA，DXGI 序号 0）：

| 运行 | `SINKWRITER` 行的编码器 | 末行 |
|---|---|---|
| H.264，`-manager d3d12` | `NVIDIA H.264 Encoder MFT` | `hmftenc: PASS (codec=h264 frames=60 activation=sinkwriter manager=d3d12 encoder="NVIDIA H.264 Encoder MFT")` |
| HEVC，`-manager d3d12` | `NVIDIA HEVC Encoder MFT` | `hmftenc: PASS (codec=hevc frames=60 activation=sinkwriter manager=d3d12 encoder="NVIDIA HEVC Encoder MFT")` |
| H.264，`-manager d3d11` | `NVIDIA H.264 Encoder MFT` | `hmftenc: PASS (codec=h264 frames=60 activation=sinkwriter manager=d3d11 encoder="NVIDIA H.264 Encoder MFT")` |
| HEVC，`-manager d3d11` | `NVIDIA HEVC Encoder MFT` | `hmftenc: PASS (codec=hevc frames=60 activation=sinkwriter manager=d3d11 encoder="NVIDIA HEVC Encoder MFT")` |
| H.264，`-manager none` | `NVIDIA H.264 Encoder MFT` | `hmftenc: PASS (codec=h264 frames=60 activation=sinkwriter manager=none encoder="NVIDIA H.264 Encoder MFT")` |
| HEVC，`-manager none` | `NVIDIA HEVC Encoder MFT` | `hmftenc: PASS (codec=hevc frames=60 activation=sinkwriter manager=none encoder="NVIDIA HEVC Encoder MFT")` |
| H.264，`-manager d3d12 -expect-ours` | `NVIDIA H.264 Encoder MFT` | `hmftenc: FAIL (the sink writer chose the encoder "NVIDIA H.264 Encoder MFT", not "Microsoft AVC DX12 Encoder HMFT" (-expect-ours))` |

六次 PASS 的 `READBACK` 行都是 `samples=60 first_clean_point=1`；NVIDIA 编码器的 URL 属性与友好名相同。加了 `SINKWRITER transform=` 行之后（2026-12-24），`SINKWRITER manager=` 之前多一行，例如 H.264 `-manager d3d12` 一次是 `SINKWRITER transform=0 category=video-encoder module=nvEncMFTH264x.dll name="NVIDIA H.264 Encoder MFT"`，HEVC `-manager d3d11` 一次是 `module=nvEncMFThevcx.dll name="NVIDIA HEVC Encoder MFT"`；链上只有编码器一个变换。电脑上 D3D12 管理器也选中 NVIDIA，是因为 NVIDIA 的 H.264 编码器带 `MFT_CODEC_MERIT_Attribute`、在 `MFTEnumEx` 的排序结果里排第一，不是 Sink Writer 认 D3D12 设备（[platform.md](platform.md) 的"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"）。

D3D11 输入（`-input`），H.264：

```
mesa\tests\out\x64\hmftenc.exe -codec h264 -dll <HMFTOUT>\x64\msh264enchmft.dll -frames 60 -qp 26 -input gpu
mesa\tests\out\x64\hmftenc.exe -codec h264 -dll <HMFTOUT>\x64\msh264enchmft.dll -frames 60 -qp 26 -input gpu-shared
mesa\tests\out\x64\hmftenc.exe -codec h264 -sinkwriter -manager d3d11 -input gpu -frames 60
```

电脑上的读数（NVIDIA，320×240）：两种直接驱动各 `INPUT kind=gpu … bind=0x20 misc=0x0` 与 `kind=gpu-shared … bind=0x8 misc=0x802`，`FRAMES … judged=60 match=60 previous=0 sentinel=0 zero=0 other=0`，末行 `hmftenc: PASS (codec=h264 frames=60 activation=dll adapter=0x10DE)`；`-frames 64` 各两次同样全 `match`。Sink Writer 选 `NVIDIA H.264 Encoder MFT`，`mem`、`gpu`、`gpu-shared` 三种输入都 `judged=60 match=60`。640×480 及以上时 NVIDIA 上多数运行在第 3～6 帧 `ProcessInput` 回 `0x887A0005`（设备移除）或 `MEError`，`-input mem` 同样出现，与上文复制路径的间歇设备移除是同一类平台限制；640×480 的一次 `gpu` 运行 64 帧里 6 帧判 `previous`（`first_bad=18:previous last_bad=58:previous`），同尺寸其余运行都先设备移除，读数只记录，以开发板为准。

## 开发板判据

在开发板上执行，全部没有可见画面。开发板运行 Windows，GPU 驱动按常规安装。把 `mesa\tests\out\arm64\hmftprobe.exe` 与 `hmfttest.dll` 复制到开发板的一个新目录（例如 `C:\rock5t\tmp\hmft\`），以管理员运行。

1. 读基线：

   ```
   reg query "HKLM\SOFTWARE\Microsoft\Windows Media Foundation\HardwareMFT"
   ```

   ```
   reg query "HKLM\SOFTWARE\Microsoft\WindowsMediaFoundation\HardwareMFT"
   ```

   ```
   hmftprobe.exe list -activate
   ```

   结果：记下哪个键存在与三个值；记下开发板上原有的硬件编码 MFT（可能为 0 个）与 DXGI 适配器表（本驱动适配器的 LUID 与 `VendorId`）。
2. 注册测试 MFT 并枚举：

   ```
   hmftprobe.exe register C:\rock5t\tmp\hmft\hmfttest.dll
   ```

   ```
   hmftprobe.exe list -activate
   ```

   结果：`register` 末行为 `RESULT: registered`。记下测试 MFT 在五组 `MFTEnumEx` 与每个适配器的两次 `MFTEnum2` 里是否出现、排第几、`ActivateObject` 与 `MFGetMFTMerit` 的 HRESULT、`luid` 与 `luid_after`。说明页的期望：前两组都列出，第二组排在带优先级的 MFT 之后；`MFGetMFTMerit` 失败。读数与期望不符时按原样记下，不判为失败。
3. （可选）厂商号对照：

   ```
   hmftprobe.exe unregister
   ```

   ```
   hmftprobe.exe register C:\rock5t\tmp\hmft\hmfttest.dll -vendor VEN_50434B52
   ```

   ```
   hmftprobe.exe list -activate
   ```

   结果：记下 `MFTEnum2` 对本驱动适配器的结果与第 2 步是否不同。`VEN_50434B52` 是本驱动适配器的 `VendorId`（`0x50434B52`，8 位十六进制）；第 1 步读到的取值不同时，用读到的值。
4. 注销：

   ```
   hmftprobe.exe unregister
   ```

   ```
   hmftprobe.exe list
   ```

   ```
   reg query "HKLM\SOFTWARE\Classes\CLSID\{6F4FCA6B-708A-4957-B07B-B3C4C3ED3070}"
   ```

   结果：`unregister` 末行为 `RESULT: unregistered`；测试 MFT 在任何一次枚举里都不再出现；`reg query` 报告找不到该键。
5. 把读数写进本文件的验证记录，实测结论写进 [platform.md](platform.md) 对应的行。

读数异常时先查：

| 现象 | 先查 |
|---|---|
| `register` 在 `MFTRegister` 一步失败 | 是否以管理员运行；HRESULT 原值 |
| 第 2 步五组都不列出测试 MFT | 第 1 步 `EnableEncoders` 是否为 0；`SUMMARY` 行的 HRESULT；标志 `0x6` 是否被系统归为异步软件 MFT（与只写硬件标志的注册对照） |
| 第一组列出、第二组不列出 | 与函数参考页的排序规则不符；按原样记下，写进 platform.md "排序与策略过滤"一节 |
| `ActivateObject` 失败 | HRESULT 是否为 `MF_E_INVALID_CODEC_MERIT`；`InprocServer32` 的路径与 `ThreadingModel`；DLL 的依赖（`dumpbin /dependents`） |
| 第 4 步之后仍列出 | `unregister` 每步的输出；`HKLM\SOFTWARE\Microsoft\Windows Media Foundation\Transforms` 下是否还有测试 CLSID |

## 开发板判据：驱动包中的 MFT

在开发板上执行，全部没有可见画面。驱动包带上游 MFT 与它的注册（`tools\build.ps1 -WithD3d12 -WithHmft`）。注册表的核对与换包后的对比见 [MFT 注册的测试](../registration/testing.md)；本节是枚举、激活与编码。ARM64 程序取自 `mesa\tests\out\arm64\`，x64 程序取自驱动包的 `probe-x64\` 目录。

1. 枚举与激活（ARM64）：

   ```
   hmftprobe.exe list -activate
   ```

   结果：`0x4`、`0x44` 两组各列出两行 `name="Microsoft AVC DX12 Encoder HMFT"`、`name="Microsoft HEVC DX12 Encoder HMFT"`，`vendor=VEN_50434B52`、`merit=absent`、`tflags=0x4`；`0xC4` 不列出（[platform.md](platform.md)"排序与策略过滤"一节）；GPU 适配器的 `MFTEnum2` 列出两个，Microsoft Basic Render Driver 的不列出；每个结果 `activate hr=0x00000000`。虚拟显示器适配器的 `MFTEnum2` 是否列出，按原样记下。
2. 激活（x64 模拟）：`probe-x64\hmftprobe.exe list -activate`。结果同第 1 步（ARM64X 垫片的 ARM64EC 视图装 `_x64` 实体）。
3. 经系统枚举驱动编码。前提：D3D12 用户态驱动的视频编码已实现并报告编码能力，栅栏的 NT 句柄共享可用，编码核的编码作业通过。驱动的综合查询不以 `MaxReferenceFramesInDPB` 判支持（上游每一次综合查询填 16，见 [design.md](design.md) 的"上游前端与本驱动的编码能力"）。

   ```
   hmftenc.exe -codec h264 -enum -frames 60 -qp 26
   ```

   ```
   hmftenc.exe -codec hevc -enum -frames 60 -qp 26
   ```

   再用 `probe-x64\hmftenc.exe` 各运行一次。结果：H.264 与 HEVC 的四次末行都是 `hmftenc: PASS (...)`，`VERIFY` 行 PSNR 不低于下限（本驱动的适配器上判定）。HEVC 要靠本项目在 HEVC 配置探测里补的第七组，见 [design.md](design.md) 的"上游前端与本驱动的编码能力"。
4. 经 Sink Writer 编码，交 D3D11 设备管理器（回归一步 mft 的两项，`VID-TEST-APPS:regress-hmft`）。前提同第 3 步。

   ```
   hmftenc.exe -codec h264 -sinkwriter -manager d3d11 -expect-ours -frames 60
   ```

   ```
   hmftenc.exe -codec hevc -sinkwriter -manager d3d11 -expect-ours -frames 60
   ```

   结果：两次末行都是 `hmftenc: PASS (...)`；`SINKWRITER transform=0 category=video-encoder` 一行的 `module=` 是本项目的 HMFT（`rk3588gpu_hmft_<h264|hevc>_arm64.dll`），`SINKWRITER manager=d3d11` 一行的 `encoder=` 是 `Microsoft AVC DX12 Encoder HMFT`、`Microsoft HEVC DX12 Encoder HMFT`；`READBACK` 行 `samples=60 first_clean_point=1`。

   同样两条换成 `-manager d3d12`、不带 `-expect-ours`，只记录选中的是谁，不判：Windows 的 Sink Writer 拿到 D3D12 设备管理器时不配硬件 MFT，选中的是系统的 `mfh264enc.dll` 与商店的 `mfH265Enc.dll`（`name="-"`），驱动与注册都改不了（[platform.md](platform.md) 的"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"）。回归脚本把这两项记 INFO，说明里带 `SINKWRITER` 行。想让 Sink Writer 用本项目的 HMFT，应用要交一个建在本驱动适配器上的 D3D11 设备的管理器。
5. HMFT 的 D3D11 输入路径（切片 `VID-ENC-HMFT:d3d11-input`，缺省状态，不写开关、不重启；Preflight 核对 HMFT 已注册）：

   ```
   hmftenc.exe -codec h264 -enum -input gpu -frames 60 -qp 26
   hmftenc.exe -codec h264 -enum -input gpu -frames 30 -qp 26 -width 1920 -height 1080
   hmftenc.exe -codec h264 -enum -input gpu-shared -frames 60 -qp 26
   hmftenc.exe -codec h264 -sinkwriter -manager d3d11 -input gpu -expect-ours -frames 60
   ```

   结果：四次末行都是 `hmftenc: PASS (...)`；各有一行 `FRAMES … judged=<帧数> match=<帧数> previous=0 sentinel=0 zero=0 other=0`；Sink Writer 一次的 `SINKWRITER` 行 `encoder="Microsoft AVC DX12 Encoder HMFT"`；四步的内核日志干净。1920×1080 一步与录屏时前端另建的拷贝面同一形状（行距 2048、3317760 字节）。读错时 `FRAMES` 的类分开原因：`zero` 是 D3D12 一侧打开 D3D11 建的 NV12 时没有视频布局、编码输入按行距 0 读（`D12-SHR-RES`、`VID-D12V-ENC`）；`sentinel` 与 `previous` 是 D3D11 拷贝与 D3D12 编码之间的次序没有排好（共享栅栏的等待，`VID-ENC-HMFT` 前端或 D3D12 用户态驱动的执行器）；只有 `gpu` 错而 `gpu-shared` 对时差在前端的拷贝一步。本切片通过而 `D3D-PRES-CAPT:record-hwenc` 的画面不对时，差在视频处理器或 Sink Writer 接上的变换链。

6. 输出类型没有码率属性时推缺省码率（`-norate`）：

   ```
   hmftenc.exe -codec h264 -enum -norate -frames 60 -qp 26
   hmftenc.exe -codec h264 -enum -norate -frames 30 -qp 26 -width 1920 -height 1080
   ```

   结果：两次末行都是 `hmftenc: PASS (...)`；各有 `RATE no MF_MT_AVG_BITRATE …` 一行；MFT 侧的 WPP 跟踪（提供者见上游 `wpptrace.h` 的 `DEFINE_MFE_WPP_GUID`）里各有 `MFE_INFO … the output type has no MF_MT_AVG_BITRATE: deriving the target bitrate …`，`derived` 按宽 × 高 × 30 / 8 算：320×240 一次为 230400 bit/s，1920×1080 一次为 7776000 bit/s；D3D12 用户态驱动的日志里没有 `target_bps=0` 的拒收行。这两次走的都是 `Quality` 模式（探针缺省 CQP），推出的值只用来建类型，不判 PSNR 之外的东西。

7. x86（32 位进程）的 HEVC 逐帧期望（切片 `VID-ENC-HMFT:hevc-x86`）：`hmftenc` 的 HEVC 逐帧片头期望在 x86 上曾把栈上的残值当期望值；现在整个数组按字节写 `0xFF`、每个字段都是 `VPC_H265_NOCARE`，修好之后的这次重跑由本步补上。两个探针都从电脑上传（`mesa\tests\out\<架构>\`），不取包里的旧版本。

   ```
   x86\hmftenc.exe -codec hevc -enum -frames 60 -qp 26
   x86\hmftenc.exe -codec h264 -enum -frames 60 -qp 26
   arm64\hmftenc.exe -codec hevc -enum -frames 60 -qp 26
   ```

   结果：三次末行都是 `hmftenc: PASS (...)`，`adapter=0x50434B52`；x86 的 HEVC 一次另有 `ENCODE codec=hevc frames_in=60 frames_out=60 bytes=<非 0> first_clean_point=1`，三次的内核日志干净。第 3 步的开关表同样适用于这一步（四项同时满足才报编码），切片把它们写进 `Switches` 并在组末还原：服务键的 `VideoEnable`、`VideoEnc` 与 `HwSch` = 0，适配器键的 `VideoEncodeH264`、`VideoEncodeHevc`。H.264 一次是对照：同一个 32 位进程与 `_x86` 实体，编码本身坏了就不是 HEVC 逐帧期望的错；ARM64 一次是跨架构对照（验证记录里两种架构的 HEVC 都 PASS）。修之前 x86 的读数是 `hmftenc: FAIL (HEVC frames 0..19: slice.nal_unit_type is 19, expected <残值>)`，见 [../mft-x86/testing.md](../mft-x86/testing.md) 的“验证记录”。

判读：

| 现象 | 先查 |
|---|---|
| 第 1 步不列出 | 适配器软件键下变换键的键名大小写与括号是否与注册片段一致（[MFT 注册的测试](../registration/testing.md)） |
| 第 1 步列出而激活失败 | `activate hr=` 原值（`0x80040154` 是找不到类）；`InprocServer32` 的路径是否存在；垫片的两个视图 |
| 第 2 步失败而第 1 步通过 | x64 实体的依赖（`dumpbin /dependents`）；垫片 ARM64EC 视图的 `RKSHIM` 诊断行 |
| 第 3 步在 `step output type` 失败 | FAIL 行的 HRESULT。为 `0x80004005` 时查 D3D12 用户态驱动日志里第 45 类的行：两条 `video_encode` 队列建成之后的第一条拒绝行就是原因。上游前端在设输出类型时取参数集，经上游 d3d12 驱动发出综合查询；驱动拒绝这次查询时，前端统一返回 `E_FAIL`。摘要行 `answer=support1 … dpb=` 写出收到的 `MaxReferenceFramesInDPB` |
| 第 3 步的驱动日志里有编码能力的拒绝行 | 三种拒绝行与一种说明行不表示失败，见下面的表 |
| 第 3 步在编码循环失败 | FAIL 行的 `frames_in` 与 `frames_out`；D3D12 用户态驱动日志里 `pfnEncodeFrame` 的拒绝行（字段与取值） |
| 第 3 步在激活之后失败 | `hmftenc` 的 `d3d12 encoder codec` 行与 FAIL 行的 HRESULT 与帧数；上游 MFT 的 WPP 跟踪（提供者见上游 `wpptrace.h` 的 `DEFINE_MFE_WPP_GUID`）；D3D12 用户态驱动的日志 |
| 第 3 步超时 | FAIL 行写出的阶段与帧数；建立阶段超时时看最后一行 `SETUP ... begin` 与此前各步的 `ms=`；D3D12 用户态驱动的日志里同一条 `pfnGetCaps(video)` 关键行是否重复出现（重复说明"只写一次"没有生效，每行都在写盘），以及最后一次提交与栅栏信号 |
| 第 4 步（`-manager d3d11`）选中的不是本驱动的 MFT | `SINKWRITER transform=` 行的 `module=` 与 `name=`；`SINKWRITER manager=` 行的 `encoder=`；第 1 步 `0x44` 一组的次序；D3D11 设备是否建在本驱动的适配器上（`MANAGER kind=d3d11` 行与 `ADAPTER` 行）。`-manager d3d12` 时选中系统或商店的软件编码器是平台行为，不是这一行要查的现象 |
| 第 4 步在 `step input type` 失败 | 没有编码器接受 NV12 与该输出类型；第 3 步是否通过 |
| 第 7 步 x86 报语法不符 | x86 探针是否在 HEVC 逐帧期望改成整体写 `VPC_H265_NOCARE` 之后重编（`mesa\tests\build-tests.ps1 -Arch x86 -Only hmftenc`）；FAIL 行括号里写第一个不符的字段与帧号，`slice.nal_unit_type is … expected …` 是逐帧期望没整体写 `VPC_H265_NOCARE` 的旧探针 |
| 第 7 步 `d3d12 encoder codec hevc supported=0` | 第 3 步开关表里的四项；32 位的 `rk3588gpu_umd12_x86.dll` 是否随包安装（[../mft-x86/testing.md](../mft-x86/testing.md) 第 3 步的判读表）；探针紧随其后那行 `INFO` 写的就是这四项 |

建立阶段驱动日志里可以出现的编码能力行（上游 d3d12 驱动的枚举与固定探测值，详见 [design.md](design.md) 的"上游前端与本驱动的编码能力"）：

| 驱动日志行（节选） | 来源 | 是否影响建立 |
|---|---|---|
| `Type=45 … encode query not supported (rate-control-config) RateControl mode=1 flags=0xc0 bytes=16` | 每帧第一次综合查询；日志只写第一次 | 否 |
| `Type=38 … encode query not supported (subregion) Codec=0 SubregionMode=4` | 子区域方式的枚举；每轮四次（模式 4、3、2、1） | 否 |
| `Type=36 … encode query not supported (rate-control-mode) Codec=0 RateControlMode=4` | `QVBR` 的枚举；每遍能力查询一次 | 否 |
| `Type=45: MaxReferenceFramesInDPB=16 is above MaxDPBCapacity=1 reported by Type 42 …` | 建编码器之后的综合查询；说明行 | 否 |

前端在设输出类型时另有一类自己写的行：输出类型没有 `MF_MT_AVG_BITRATE` 时按分辨率与帧率补一个缺省码率，WPP 跟踪里是 `MFE_INFO` 的 `the output type has no MF_MT_AVG_BITRATE: deriving the target bitrate … width …, height …, frame rate …/…, derived … bit/s (1/8 bit per pixel per frame, floor VENC_RC_BPS_MIN 1000)`，推法见 [design.md](design.md) 的"输出类型没有码率时按分辨率与帧率推缺省值"。同一前缀的 `MFE_ERROR` 表示宽高或帧率超出码率配置的取值范围、推不出，此时驱动会按 `target_bps=0` 拒收。Sink Writer 与 Chromium 都设这个属性，`hmftenc` 的缺省也一样，所以只有加 `-norate`（第 6 步）才看得到这两行。

`rate-control-config` 行在码率参数被码率控制库拒收时行尾多一段：`, rate control <原因码名> at <字段名>=<取值> (width <宽>, height <高>, floor VENC_RC_BPS_MIN 1000)`。原因码名是库的短词（`BITRATE`、`PEAK`、`FPS`、`QP`、`QP_DELTA`、`BUFFER` 等），字段名是库里的字段（`target_bps`、`peak_bps`、`fps_num`、`qp_init` 等），取值是这一次核对的字段值，宽高是逐分辨率核对时用的那一项，下限是 `VENC_RC_BPS_MIN` 的取值。读这一行就能看出哪一项超范围、超多少，不必再自己按分辨率反算；例如码率低于下限时为 `rate control BITRATE at target_bps=500 (width 1920, height 1080, floor VENC_RC_BPS_MIN 1000)`。缺参数结构、QP 图版本不够等在那之前就拒的情形没有这一段，仍是原来的 `RateControl mode=… flags=… bytes=…`。


## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-17 | 电脑（不涉及驱动包） | x64 与 ARM64 构建通过；`selftest` 16 项通过；`list -activate` 15 次枚举、67 行，读数见上文对照表 |
| 2026-11-17 | 开发板，总包 30.0.1116.540（本判据不涉及驱动） | 第 1 步：带空格的 `HardwareMFT` 键存在、没有值，不带空格的键不存在；原有硬件编码 MFT 0 个；DXGI 适配器 3 个（两个本驱动适配器，`VendorId` `0x50434B52`；Microsoft Basic Render Driver，`0x1414`）。第 2 步（`0x6`、`VEN_1414`）：`0x4`、`0x44` 列出测试 MFT，`0xC4`、`0x144`、`0x244` 不列出；三个适配器的 `MFTEnum2` 都列出；`ActivateObject` 为 `S_OK`；`MFGetMFTMerit` 为 `S_OK`、读数 0；激活前后都没有 `MFT_ENUM_ADAPTER_LUID`。第 3 步（`VEN_50434B52`）：两个本驱动适配器的 `MFTEnum2` 列出，Microsoft Basic Render Driver 不列出；其余同第 2 步。第 4 步：注销后不再列出，CLSID 键已删除 |
| 2026-11-18 | 电脑（不涉及驱动包；MSVC 发布版的 x64 MFT） | `hmftenc` x64 与 ARM64 构建 0 警告；NVIDIA 上 H.264、HEVC 各 60 帧 PASS；Intel 上两种编码 `MEError`（`0x80004005`，送入 8 帧、取出 0 帧）；`-enum` 负例 FAIL 并列出 `MFTEnum2` 的 1 个结果；读数见"端到端编码探针 hmftenc"一节 |
| 2026-11-18 | 电脑（不涉及驱动包） | Sink Writer 模式 x64 与 ARM64 构建 0 警告；三种设备管理器、两种编码共 6 次都 PASS，选中 NVIDIA 的编码器；`-expect-ours` 负例 FAIL 并写出编码器名；直接驱动模式两种编码仍 PASS |
| 2026-11-18 | 电脑（不涉及驱动包） | 复核后的 `hmftenc`、`hmftprobe` x64 与 ARM64 构建 0 警告；`-dll` 两种编码 PASS；`-enum` 负例 FAIL 并列出 CLSID；`-sinkwriter -manager d3d12` 两种编码 PASS；`-expect-ours` 负例 FAIL；`-frames 65` 以用法错误拒绝；`selftest` 16 项、`infcheck` 15 项通过 |
| 2026-11-23 | 电脑（不涉及驱动包） | 加 `SETUP` 逐步行后 `hmftenc` x64 与 ARM64 构建 0 警告；`-enum` 负例写出第 1～6 步的 `SETUP` 行（`MFTEnum2` 156 ms）后 FAIL 并列出 CLSID |
| 2026-11-25 | 30.0.1125.1200 | 原生 ARM64 与 x64 仿真两种进程：H.264 `hmftenc: PASS (codec=h264 frames=60 activation=enum adapter=0x50434B52)`，满足。HEVC 不满足：`hmftenc: FAIL (the MFT rejected the hevc output type (320 x 240, cqp) (hr=0xC00D36B4))`，详细档为驱动综合查询的 GOP 一项被拒（`GOPLength=1 PPicturePeriod=0`，`validation=0x800`）。Sink Writer 两种进程都没有选中本驱动的编码器（`the sink writer chose the encoder "-", not "Microsoft AVC DX12 Encoder HMFT"`），只记录 |
| 2026-11-28 | 30.0.1128.908 | 开发板，两个架构：HEVC `hmftenc` 60 帧 PASS，满足 |
| 2026-12-07 | 电脑（不涉及驱动包） | `hmftprobe chromium`、`hmftenc -order` 的 x64、ARM64、x86 构建 0 警告。`hmftprobe chromium`：5 个适配器、5 个 H.264 编码器，第一个是 NVIDIA（`ours=0`），`setoutputtype hr=0x00000000`、`max_mb_per_sec=983040`。用改动之前的 x64 上游 MFT（`-dll`，NVIDIA 适配器）：`-order upstream` PASS；`-order chromium` 为 `hmftenc: FAIL (the MFT rejected the h264 output type (320 x 240, cqp) (hr=0x80041000))` |
| 2026-12-22 | 30.26.1222.1355 | 开发板，Windows 26300.10251（`dxgkrnl.sys`、`D3D12Core.dll` 10.0.26100.10248）。缺省开关下 D3D12 不返回视频设备（见 [D3D12 视频接口的验证记录](../../d3d12-video/ddi/testing.md#验证记录)），编码 MFT 依赖它，未在缺省的 `VideoLegacy` 下单独测试；以下在 `Parameters\VideoLegacy = 0`、四个专利开关为 1 时测试。`-enum -frames 60 -qp 26`：H.264 与 HEVC、ARM64 与 x64 共 4 次 PASS。`-sinkwriter -manager d3d11 -expect-ours`：两种编码、`-input mem` 与 `gpu` 共 4 次 PASS，选中本项目的编码器。`-sinkwriter -manager d3d12 -expect-ours`：两种编码都 FAIL，选中的编码器没有友好名（`-`），与 2026-11-25 的结果相同 |
| 2026-12-24 | 30.26.1224.2035 | 开发板，Windows 26300.10251 ARM64，一次性诊断切片（查 `-sinkwriter -manager d3d12` 选中的编码器为什么没有名字）。定因：`-manager d3d12` 时 Sink Writer 选中系统的 `mfh264enc.dll`（H.264）与商店的 `mfH265Enc.dll`（HEVC），30 帧由软件编码器编完、读回全对，本项目的 HMFT 一次都没有被激活；系统 `mfreadwrite` 向 D3D12 设备管理器取 `IDXGIDevice` 得到 `0x80004002`，就不按适配器调 `MFTEnum2`，激活 `MFTEnumEx` 排序后的第一项，本项目没有 merit，第一项总是软件编码器。`-manager d3d11` 两种编码选中本项目的 HMFT、PASS。属平台行为，驱动与注册都改不了，详见 [platform.md](platform.md) 的"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"。随后第 4 步改成 `-manager d3d11 -expect-ours`，`-manager d3d12` 两项只记录；`hmftenc` 加 `SINKWRITER transform=` 行（电脑上写出 `module=nvEncMFTH264x.dll name="NVIDIA H.264 Encoder MFT"`，其余输出与之前逐字相同），x64、ARM64、x86 构建 0 警告 |
