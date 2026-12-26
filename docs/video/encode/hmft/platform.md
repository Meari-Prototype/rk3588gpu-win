# 硬件 MFT 的系统规则：没有优先级证书时的枚举、激活与选择

本文件写 Media Foundation 怎样枚举、排序、激活硬件视频编码 MFT，以及系统与应用怎样从中选择；重点是没有优先级（merit）证书的硬件 MFT 会得到什么结果。

- 文档号：`VID-ENC-HMFT`。
- 依据来自四处：Win32 Media Foundation 文档（`ext-src\ms-win32-medfound\desktop-src\medfound\`）、Media Foundation 函数参考（`ext-src\ms-sdk-api-mf\sdk-api-src\content\`）、Windows SDK 10.0.26100.0 的头文件、硬件编解码器的认证页（`ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\`）。应用一侧的依据是 Chromium 的 `media_foundation_video_encode_accelerator_win.cc`（`ext-src\chromium-mf-encode\`，版本见同目录 `SOURCE.md`）与 mesa 上游 Media Foundation 前端的注册代码。
- Media Foundation 不开源。各节的"判定"列取四个词之一：`原文`（资料直接写明）、`推断`（由几处原文或电脑上的读数推出，同一格写推断链）、`查不到`（写明查过的文件与搜索词）、`实测`（开发板实测，做法与读数见 [testing.md](testing.md) 的开发板判据与验证记录）。
- 电脑上的读数由 `hmftprobe`（见 [testing.md](testing.md)）取得，机器是 Windows 11 26100、NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770。电脑上的读数不能代替开发板实测：开发板没有带证书的硬件编码器，本驱动的适配器厂商号也不同。
- 引用说明页时去掉了 Markdown 与 HTML 标记。

## 系统枚举

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 缺省排除硬件 MFT | `MFTEnumEx` 缺省不列硬件 MFT；调用者必须在标志里加 `MFT_ENUM_FLAG_HARDWARE`。 | "By default, some types of MFT are excluded from the enumeration, including asynchronous MFTs, hardware MFTs, and MFTs with field-of-use restrictions." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\registering-and-enumerating-mfts.md:82] | `原文` |
| 不排序时是否要求优先级 | 不加 `MFT_ENUM_FLAG_SORTANDFILTER` 时，函数返回不排序的列表；说明页没有写任何按优先级过滤的条件。因此没有优先级的硬件 MFT 应列出。 | "If you do not set the MFT_ENUM_FLAG_SORTANDFILTER flag, the MFTEnumEx function returns an unsorted list." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftenumex.md:219] | `推断` → `实测`：开发板上系统范围注册、没有优先级的测试 MFT 在 `0x4`（硬件）与 `0x44`（硬件加排序）两组枚举里都列出 |
| 三个 `Enable*` 键 | 键值为 0 时，对应类别的硬件 MFT 不出现在结果中。 | "Hardware codecs are excluded from the enumeration results if the following registry keys are set to zero" [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftenumex.md:237]；编码器一项是 `HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows Media Foundation\HardwareMFT\EnableEncoders`（同一文件第 243 行） | `原文` |
| 键不存在时的缺省 | 值不存在时等同于启用。开发板上 `HKLM\SOFTWARE\Microsoft\Windows Media Foundation\HardwareMFT` 存在但没有任何值，测试 MFT 仍然列出。电脑上该键存在，`EnableEncoders` 为 1，`EnableDecoders` 为 1，`EnableVideoProcessors` 不存在。 | 说明页查过 `nf-mfapi-mftenumex.md`、`nf-mfapi-mftenum2.md`、`installing-an-avstream-based-hardware-codec-driver.md`（搜索词 `EnableEncoders`、`HardwareMFT`）；开发板实测 | `查不到` → `实测` |
| `MFT_ENUM_FLAG_FIELDOFUSE` | 该标志不适用于硬件 MFT，与硬件 MFT 的枚举无关。 | "This flag does not apply to hardware transforms."（`MFT_ENUM_FLAG_FIELDOFUSE` 一项）[参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:88] | `原文` |
| 注册时的标志 | 注册时同步、异步、硬件三个标志互斥；异步标志不适用于硬件 MFT。硬件 MFT 注册时只应写 `MFT_ENUM_FLAG_HARDWARE`。 | "For registration, the MFT_ENUM_FLAG_SYNCMFT, MFT_ENUM_FLAG_ASYNCMFT, and MFT_ENUM_FLAG_HARDWARE flags are mutually exclusive." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:127]；"This flag does not apply to hardware transforms."（`MFT_ENUM_FLAG_ASYNCMFT` 一项）[参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftregister.md:88] | `原文` |
| 同时写异步与硬件两个标志的结果 | 查不到系统范围注册的结果。电脑上本进程注册（`MFTRegisterLocal`）的读数：以 `0x6`（异步加硬件）注册的 MFT 只在枚举标志含 `MFT_ENUM_FLAG_ASYNCMFT` 时出现，激活对象的 `MF_TRANSFORM_FLAGS_Attribute` 为 `0x6`；以 `0x4` 注册的 MFT 在任何标志组合下都不出现。电脑上全部 11 个带证书的硬件编码器的 `MF_TRANSFORM_FLAGS_Attribute` 都是 `0x4`。 | `MFT_ENUM_FLAG_LOCALMFT` 一项写 "This flag does not apply to hardware transforms." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:94]；本地注册的读数只说明本地注册的规则 | `推断` → `实测`：开发板上以 `0x6` 系统范围注册的测试 MFT 在只带 `MFT_ENUM_FLAG_HARDWARE` 的枚举里列出，`MF_TRANSFORM_FLAGS_Attribute` 为 `0x6`；本地注册的规则不适用于系统范围注册 |
| COM 注册 | `MFTRegister` 只写枚举信息，不注册 COM 类；激活要用同一 CLSID 另行注册的 COM 类。 | "The MFT must also be registered as a COM object using the same CLSID." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftregister.md:63]；"This function does not register the CLSID of the MFT for the CoCreateInstance or CoGetClassObject functions."（同一文件第 227 行） | `原文` |

对本项目的含义：

- 注册时必须写 `MFT_ENUM_FLAG_HARDWARE`，并注册同一 CLSID 的进程内 COM 类。
- 注册只写 `MFT_ENUM_FLAG_HARDWARE`（`0x4`），不另写 `MFT_ENUM_FLAG_ASYNCMFT`。理由：说明页规定注册时三个标志互斥；电脑上带证书的硬件编码器都以 `0x4` 注册。开发板上以 `0x6` 注册也能被枚举，但这不符合说明页的规定。
- 不写 `MFT_ENUM_FLAG_FIELDOFUSE`。
- 驱动包不修改 `EnableEncoders`：说明页写明这几个键供整机厂商使用，应用不应使用 [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftenumex.md:251]。

## 排序与策略过滤

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 排序次序 | 加 `MFT_ENUM_FLAG_SORTANDFILTER` 时，次序为：本进程注册的 MFT、有优先级的 MFT（按优先级从高到低）、插件控制首选列表里的 MFT、其余 MFT。其余 MFT 排在末尾，不排序。 | "Any other MFTs that match the search criteria appear at the end of the list, unsorted." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftenumex.md:210-218] | `原文` |
| 没有优先级时是否被过滤 | 不被过滤，排在有优先级的 MFT 之后。排序规则里唯一的过滤条件是阻止列表。 | "Codecs with any merit value are preferred over codecs without an assigned merit." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\codec-merit.md:12]；"If an MFT appears on the blocked list, it is excluded from the results." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftenumex.md:216] | `原文`；`实测` 一致：开发板上 `0x44` 列出测试 MFT |
| 三种本地策略的定义 | `MFT_ENUM_FLAG_SORTANDFILTER_APPROVED_ONLY`（`0xC0`）、`_WEB_ONLY`（`0x140`）、`_WEB_ONLY_EDGEMODE`（`0x240`）在排序之外分别套用 `MF_PLUGIN_CONTROL_POLICY_USE_APPROVED_PLUGINS`、`_USE_WEB_PLUGINS`、`_USE_WEB_PLUGINS_EDGEMODE` 三种本地策略。 | "Similar to MFT_ENUM_FLAG_SORTANDFILTER, but apply a local policy of: MF_PLUGIN_CONTROL_POLICY_USE_APPROVED_PLUGINS" [SDK: um/mfapi.h:2019-2021]；四种策略的取值 [SDK: um/mfobjects.h:6369-6372] | `原文` |
| 三种策略各过滤什么 | 批准的插件：第三方组件只有带有效优先级、或由应用在本进程内注册时才列出。网页插件：只列出供网页浏览器使用的组件。Edge 模式的网页插件：说明页没有说明文字。读数：开发板上 `0xC4` 不列出没有优先级的测试 MFT，电脑上它列出全部 11 个带证书的硬件编码器；`0x144`、`0x244` 在开发板与电脑上都一个不列。 | "Enumerate only approved sources and transforms. Third-party components are excluded unless the component is registered with a valid merit value, or the component was registered locally by the application." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfobjects\ne-mfobjects-mf_plugin_control_policy.md:63]；"Restrict enumeration to components intended for use in a web browser."（同一文件第 67 行）；第 69 行 `MF_PLUGIN_CONTROL_POLICY_USE_WEB_PLUGINS_EDGEMODE` 之下没有说明文字 | `原文`；`实测` 一致。"供网页浏览器使用"怎样标记查不到 |
| "批准的插件"由谁批准、怎样批准 | 不需要另行批准：带有效优先级，或由应用在本进程内注册（`MFTRegisterLocal`），就算批准。 | 同上一行第 63 行 | `原文` |
| 没有优先级的硬件 MFT 与软件 MFT 谁在前 | 说明页只写"其余 MFT 排在末尾，不排序"。开发板上加 `MFT_ENUM_FLAG_SORTANDFILTER` 的结果里，没有优先级的硬件 MFT 排在软件 MFT 之后：H.264 是系统的 `H264 Encoder MFT`（`tflags=0x1`）第一、本项目的 HMFT（`tflags=0x4`）第二，HEVC 是商店的 `HEVCVideoExtensionEncoder` 第一、本项目的第二，两边都没有优先级。电脑上 NVIDIA（优先级 8）、Intel（7）排在前面，软件编码器排第 4。只取第一项的使用者（见"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"）因此在开发板上总是选中软件编码器。 | 开发板实测（2026-12-24）的 `X-T536 INVENTORY t=1641 set=sorted flags=0x7F codec=h264 hr=0x00000000 count=2` 与其后 `i=0 name="H264 Encoder MFT" … tflags=0x1 … merit=absent ours=0`、`i=1 name="Microsoft AVC DX12 Encoder HMFT" … tflags=0x4 … merit=absent ours=1` 两行（以上是 H.264，HEVC 另有对应的一组）；电脑读数见下一节 | `实测` |

对本项目的含义：

- 注册时不需要写优先级属性，没有证书时也不能写（见"激活与优先级核验"一节）。没有优先级的 MFT 在排序后的列表里排在所有带证书的 MFT 之后。
- 开发板上原来没有任何硬件编码 MFT（开发板实测，五组枚举都是 0 个），本驱动的 MFT 是排序后唯一的硬件编码器。
- 应用若使用批准的插件策略，选不到本驱动的 MFT（开发板实测）。应用若使用两种网页策略之一，在电脑上连带证书的硬件编码器也选不到。这两点都不由注册写法决定。

## 按适配器枚举

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| `MFTEnum2` 的用途 | `MFTEnum2` 在 `MFTEnumEx` 之上增加按适配器查找硬件 MFT 的能力；给 `MFT_ENUM_ADAPTER_LUID` 时必须同时给 `MFT_ENUM_FLAG_HARDWARE`，否则返回 `E_INVALIDARG`。 | "This function extends the MFTEnumEx function to allow external applications and internal components to discover the hardware MFTs that correspond to a specific video adapter." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftenum2.md:53]；"If you do this, you must also specify the MFT_ENUM_FLAG_HARDWARE flag or E_INVALIDARG is returned."（同一文件第 79 行） | `原文` |
| 系统按什么把 MFT 归到适配器 | 说明页查不到。电脑上的读数：三个 NVIDIA 适配器（DXGI `VendorId` 都是 `0x10DE`）各得 3 个厂商号为 `VEN_10DE` 的 MFT；Intel 适配器（`0x8086`）得 8 个厂商号为 `VEN_8086` 的 MFT；Microsoft Basic Render Driver（`0x1414`）得 0 个。各 MFT 的 URL 不是设备符号链接（NVIDIA 是友好名，Intel 是一个 GUID 字符串）。 | 查过 `mft-enum-adapter-luid.md`、`nf-mfapi-mftenum2.md`、`mft-enum-hardware-vendor-id-attribute.md`；搜索词 `ADAPTER_LUID`、`adapter` | `推断`：系统按 `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute` 与适配器的 DXGI `VendorId` 匹配；URL 不是符号链接，排除按 URL 匹配。说明页称厂商号属性 "informational and optional" [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mft-enum-hardware-vendor-id-attribute.md:25]，与这一推断不一致 | `推断` → `实测`：开发板上以 `VEN_50434B52` 注册的测试 MFT，在两个本驱动适配器（`VendorId` `0x50434B52`）的 `MFTEnum2` 里列出，在 Microsoft Basic Render Driver（`0x1414`）的 `MFTEnum2` 里不列出 |
| 厂商号与适配器不同的 MFT 在按适配器枚举时是否出现 | 以 `VEN_1414` 注册时，测试 MFT 在全部三个适配器（两个本驱动适配器与 Microsoft Basic Render Driver）的 `MFTEnum2` 里都列出。`VEN_1414` 为什么对每个适配器都列出，查不到。 | 开发板实测；说明页同上一行 | `查不到` → `实测` |
| 本驱动适配器的厂商号写法 | 写 8 位十六进制的 `VEN_50434B52` 能匹配本驱动适配器。本驱动适配器的 DXGI `VendorId` 是 `0x50434B52`，有 8 位十六进制数字；PCI 厂商号是 4 位。 | 开发板实测；本驱动适配器的取值见[图形探针](../../../testing/board/graphics-probes/README.md)选适配器的规则 | `查不到` → `实测` |
| 激活对象上的 `MFT_ENUM_ADAPTER_LUID` | 说明页没有写何时设置。电脑上 67 个结果与开发板上全部结果（含 `MFTEnum2` 的结果）在激活前后都没有这个属性。 | 查过 `mft-enum-adapter-luid.md`、`nf-mfapi-mftenum2.md`；搜索词 `MFT_ENUM_ADAPTER_LUID`；开发板实测 | `查不到` → `实测`：激活前后都没有 |

对本项目的含义：

- 注册写 `VEN_50434B52`（本驱动适配器的 `VendorId`），不写上游前端的 `VEN_1414`。理由：两种写法都能让按本驱动适配器枚举的应用找到它；`VEN_1414` 还会让按 Microsoft Basic Render Driver 枚举的应用也找到它，而这个 MFT 只能用本驱动的编码核。电脑上带证书的编码器也都写本厂的厂商号。

## 激活与优先级核验

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 带优先级属性时的激活 | 激活时系统用 OPM 核验优先级；注册的优先级属性与核验得到的值不同时，`ActivateObject` 失败并返回 `MF_E_INVALID_CODEC_MERIT`。 | "When the MFT is created, the codec's merit is verified using the Output Protection Manager (OPM) API." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\codec-merit.md:23]；"If the value of the MFT_CODEC_MERIT_Attribute attribute does not match the merit value retrieved by MFGetMFTMerit, the IMFActivate::ActivateObject method fails and returns MF_E_INVALID_CODEC_MERIT." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mft-codec-merit-attribute.md:31] | `原文` |
| 不带优先级属性时的激活 | 说明页查不到。电脑上本进程注册的测试 MFT 激活成功；激活过程中系统只向对象查询 `IUnknown` 与 `IMFTransform`，没有查询 `IOPMVideoOutput`。 | 查过 `codec-merit.md`、`mft-codec-merit-attribute.md`、`nf-mfobjects-imfactivate-activateobject.md`；搜索词 `merit`、`ActivateObject` | `推断` → `实测`：开发板上系统范围注册、不带优先级属性的测试 MFT 在全部枚举结果上 `ActivateObject` 都返回 `S_OK` |
| `MFGetMFTMerit` 对没有证书的 MFT | 返回失败。电脑上对测试 MFT 返回 `0x8000FFFF`（`E_UNEXPECTED`）；调用过程中系统依次向对象查询 `IOPMVideoOutput` 与 `IKsControl`，两者都取不到。对照：带证书的 NVIDIA 与 Intel 编码器返回成功，读数分别为 8 与 7，与注册的优先级属性相同。 | "The function fails if the MFT does not represent a hardware device with a valid Output Protection Manager (OPM) certificate." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mfgetmftmerit.md:84] | `原文`；`实测` 与说明页不同：开发板上对系统范围注册的测试 MFT 返回 `S_OK`、读数 0。读数 0 即没有优先级 |

对本项目的含义：

- 注册时不写 `MFT_CODEC_MERIT_Attribute`。写了而没有证书时，`ActivateObject` 失败。
- MFT 不需要实现 `IOPMVideoOutput`。

## 证书与优先级的约束范围

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| "must supply an X.509 certificate chain" 的性质 | 这是取得优先级的条件，用于认证；不是枚举与激活的前提。 | 认证页原文："you must supply an X.509 certificate chain, specify a merit value in the driver INF file, and implement KSPROPSETID_OPMVideoOutput in the driver." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\validating-and-certifying-hardware-codecs.md:14]；"The codec vendor is also issued a digital certificate, which is used to verify the codec's merit value." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\codec-merit.md:14] | `推断`：证书只用于核验优先级（`codec-merit.md` 第 14 行）；排序规则把没有优先级的 MFT 列在末尾而不排除（`nf-mfapi-mftenumex.md` 第 217 行）。`实测`：开发板上没有证书的测试 MFT 能被枚举与激活 |
| INF 的 `MFTMerit` 与 `MFT_CODEC_MERIT_Attribute` | 两者是同一个优先级值在两种注册方式下的写法：AVStream 驱动在 INF 的 `AddReg` 节写 `HKR,,MFTMerit`；自写的代理 MFT 在 `MFTRegister` 的属性里写 `MFT_CODEC_MERIT_Attribute`。 | `HKR,,MFTMerit,0x00010001,7` [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\validating-and-certifying-hardware-codecs.md:22-28]；"Add the MFT_CODEC_MERIT_Attribute attribute to the registry" 与之后的 `MFTRegister` 步骤 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\codec-merit.md:35-39] | `推断`：认证页的 INF 例子是 AVStream 解码器的 `AddReg` 节；`codec-merit.md` 的"Custom Proxy MFT"一节给代理 MFT 的是属性写法 |
| `EnableEncoders` 键的两种写法 | 函数参考页写 `HKLM\SOFTWARE\Microsoft\Windows Media Foundation\HardwareMFT`（带空格）；AVStream 安装页写 `HKLM\Software\Microsoft\WindowsMediaFoundation\HardwareMFT`（不带空格）。以函数参考页为准。电脑上带空格的键存在，不带空格的键不存在。 | [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftenumex.md:243]；[参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\installing-an-avstream-based-hardware-codec-driver.md:31] | `推断`：函数参考页说明枚举函数自己的行为；电脑与开发板的读数都与之一致（开发板上带空格的键存在、没有值，不带空格的键不存在） |
| AVStream 安装页"should be set to 1"的范围 | 该页要求键值为 1，目的是让 Windows Media Player 与 Windows 7 外壳转码选中硬件编解码器。 | "To enable a decoder, encoder, or video processor to be selected by Windows Media Player (WMP) and Windows 7 transcode functionality in the shell, the following registry keys should be set to 1" [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\installing-an-avstream-based-hardware-codec-driver.md:27] | `原文` |
| 键不存在时的缺省 | 值不存在时等同于启用。 | 见"系统枚举"一节同名一行 | `查不到` → `实测` |

对本项目的含义：

- 本项目不参加 PVP-OPM 许可，没有证书，也不写优先级。
- 驱动包不写 `EnableEncoders`。开发板上该值不存在，硬件编码器仍然被枚举；值为 0 时，任何硬件编码器都不会被枚举。

## Chromium 与 Edge 的选择条件

Edge 的 WebRTC 编码与 Chromium 使用同一份编码代码 [推断]。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 没有硬件编码器时 | `EnumerateHardwareEncoders` 返回空表时，初始化失败，报 "Failed finding a hardware encoder MFT"。 | [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:499-506] | `原文` |
| 激活次序 | 按枚举结果的次序逐个激活，第一个激活成功的被选用。注释写 "Try to create the encoder with priority according to merit value."。 | [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:1457-1490] | `原文` |
| 按厂商跳过 | 约束基线档的 H.264 编码跳过 NVIDIA；所需时间层数超过该厂商上限时跳过该编码器。 | [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:1460-1475] | `原文` |
| 适配器不同时的处理 | 激活对象的 `MFT_ENUM_ADAPTER_LUID` 缺失或与 Chromium 的适配器不同时，Chromium 不把自己的 D3D 设备管理器交给编码器，改用 DXGI 资源映射的路径。 | [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:517-523]；"Only try to set the device manager for MFTs on the correct adapter."（同一文件第 703 行） | `原文` |
| `EnumerateHardwareEncoders` 用的枚举函数与标志 | 对 DXGI 的每个适配器各调用一次 `MFTEnum2`，带该适配器的 `MFT_ENUM_ADAPTER_LUID`；标志是 `MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER`（`0x44`），输入类型 NV12，输出类型是所编码的格式。取到的每个激活对象，Chromium 自己写上该适配器的 `MFT_ENUM_ADAPTER_LUID`。没有 `MFTEnum2` 时改用 `MFTEnumEx`，标志相同。 | `uint32_t flags = MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER;` [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:319]；按适配器枚举与写 LUID [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:306-390]；没有 `MFTEnum2` 时 [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:225-231] | `原文` |
| 查编码能力：设备管理器之前设输出类型 | GPU 进程启动时，Chromium 对每种编码激活枚举到的第一个编码器，不解锁、不给设备管理器，直接以 1920x1080、30 帧、9 Mbps、逐行、最高级别的输出类型调 `SetOutputType`，再读 `MF_VIDEO_MAX_MB_PER_SEC`；`SetOutputType` 失败时这一编码不报任何支持档，网页的 WebRTC 与 MediaRecorder 改用软件编码。建立编码器时同样先设码率与输出、输入类型，最后才发 `MFT_MESSAGE_SET_D3D_MANAGER`。 | 能力查询 [参考: ext-src\chromium-mf-encode\mf_video_encoder_shared_state.cc:172-193]、输出类型与失败即返回空表 [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:407-473]；建立次序 [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:530-541,659-710] | `原文`；电脑上 `hmftprobe chromium` 读数：NVIDIA 的 H.264 编码器这一步返回 `0x00000000`、`max_mb_per_sec=983040`；上游前端的 MFT 在设备管理器之前返回 `MF_E_DXGI_DEVICE_NOT_INITIALIZED`（`0x80041000`）[SDK: um/mfapi.h:578]，`hmftenc -order chromium` 在 `SetOutputType` 一步失败，缺省次序 PASS |
| `GetDriverVendor` 怎样识别厂商；是否要求优先级 | 读 `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute`，长度不是 8 个字符时归为"其它厂商"；8 个字符时按 `VEN_10DE`、`VEN_1002`、`VEN_8086`、`VEN_QCOM` 认 NVIDIA、AMD、Intel、高通。厂商只用来套各厂的规避规则，不要求优先级。 | `if (id_length != 8) {  // Normal vendor ids have length 8.` [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:99-121] | `原文`；"不要求优先级"是 `推断`：枚举、选择两处都没有读优先级 |

对本项目的含义：

- Chromium 用 `0x44`（硬件加排序）按适配器枚举，开发板实测这一组列出没有优先级的 MFT，因此本驱动的 MFT 会进入 Edge 的候选表。Edge 与 Chromium 用同一份代码这一点是推断 [推断]。
- 厂商号写 `VEN_50434B52` 时，本驱动的 MFT 只在本驱动适配器下列出，Chromium 给它写上本驱动适配器的 LUID，适配器与 Chromium 自己的设备相同时把 D3D 设备管理器交给编码器。写 `VEN_1414` 时，它还会在 Microsoft Basic Render Driver 下再列出一次，带上那个适配器的 LUID。
- `VEN_50434B52` 有 12 个字符，Chromium 把它归为"其它厂商"，不套任何厂商的规避规则。
- 应用验证要以 Edge 的 WebRTC 编码实测是否选中本驱动的 MFT。
- 本驱动的 MFT 要在没有设备管理器时接受输出、输入类型：只做不依赖设备的检查，级别、编码能力与编码器留到 `MFT_MESSAGE_SET_D3D_MANAGER` 时补做。上游前端要求先有设备管理器，本项目在 mesa 前端改了这一处；开发板判据见 `board-checks.psd1` 的 `chromium` 切片。

## 上游前端注册的结果

上游前端的注册函数 `RegisterMFT` 写：类别 `MFT_CATEGORY_VIDEO_ENCODER`；标志 `MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_HARDWARE`；属性 `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute` = `VEN_1414`、`MFT_ENUM_HARDWARE_URL_Attribute` = 友好名、`MF_SA_D3D11_AWARE` = 1、`MF_SA_D3D12_AWARE` = 1；不写优先级属性 [参考: mesa\src\mesa-26.0.8\src\gallium\targets\mediafoundation\dllmain.cpp:104-125]。H.264 一种的输入类型是 NV12、P010、AYUV，输出类型是 H.264 [参考: mesa\src\mesa-26.0.8\src\gallium\frontends\mediafoundation\hmft_entrypoints.cpp:57-66]。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 两个标志同时写 | 与"注册时三个标志互斥"的规定不符；系统范围注册后，只带 `MFT_ENUM_FLAG_HARDWARE` 的枚举仍列出它。 | 见"系统枚举"一节"注册时的标志"与"同时写异步与硬件两个标志的结果"两行 | `推断` → `实测` |
| 不写优先级 | 激活成功；排序后列出，排在带证书的 MFT 之后；批准的插件策略不列出它。 | 见"激活与优先级核验"一节与"排序与策略过滤"一节 | `推断` → `实测` |
| URL 取友好名 | 拓扑加载器只检查 URL 属性是否存在，不检查取值；说明页规定 URL 是设备符号链接，友好名不符合这一点。没有优先级时，URL 不参与核验。 | "Note that it does not examine the value of this attribute." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\hardware-mfts.md:79]；"The value of the attribute is the symbolic link for the device driver." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mft-enum-hardware-url-attribute.md:25] | `原文` |
| 厂商号 `VEN_1414` | `MFTEnum2` 对本驱动适配器（`0x50434B52`）也列出它，同时对 Microsoft Basic Render Driver 也列出它。 | 见"按适配器枚举"一节 | `推断` → `实测` |
| 两个 `AWARE` 属性 | 查不到它们对枚举的影响。说明页没有把它们列为过滤条件。 | 查过 `nf-mfapi-mftenumex.md`、`nf-mfapi-mftregister.md`；搜索词 `D3D11_AWARE`、`D3D12_AWARE` | `查不到` |
| `DllRegisterServer` 的路径取法 | 上游 `DllRegisterServer` 在 `GetModuleFileName` 成功时把 `HRESULT_FROM_WIN32(GetLastError())` 作为结果，失败时反而视为成功；取到的路径与结果都不可靠。 | `(0 == GetModuleFileName(hMod, szFilename, ARRAYSIZE(szFilename))) ? S_OK : HRESULT_FROM_WIN32(GetLastError());` [参考: mesa\src\mesa-26.0.8\src\gallium\targets\mediafoundation\dllmain.cpp:245-246] | `原文` |

对本项目的含义：

- 注册不使用上游 DLL 的 `DllRegisterServer`（`regsvr32`），由安装程序写 COM 类与 `MFTRegister` 的两项。
- 与上游不同的两项：标志只写 `MFT_ENUM_FLAG_HARDWARE`（理由见"系统枚举"一节），厂商号写 `VEN_50434B52`（理由见"按适配器枚举"一节）。不写优先级；输入输出类型、URL 与两个 `AWARE` 属性照上游。

## 其它系统使用者

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| Sink Writer 与 Source Reader | 缺省不用硬件编解码器；应用设 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 为 1 后才用。另设 `MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS` 时，只用与传入的 D3D 设备管理器匹配的硬件 MFT。 | "By default, the source reader and sink writer do not use hardware decoders or encoders." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mf-readwrite-enable-hardware-transforms.md:25]；[参考: ext-src\ms-win32-medfound\desktop-src\medfound\mf-readwrite-use-only-hardware-transforms.md:25] | `原文`；`实测` 与说明页不同：开发板 Windows 26300.10251 的 `mfreadwrite.dll` 里没有 `MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS` 的 GUID（`BIN` 行 `use_only_hw=0`），Sink Writer 不认这个属性，设了无效（设成 1、交 D3D12 设备管理器时 `SetInputMediaType` 照样成功，选中的仍是软件编码器）。读数见下一节 |
| 采集引擎（相机） | 缺省使用硬件编解码器。 | "By default, the capture engine uses hardware decoders or encoders." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mf-capture-engine-disable-hardware-transforms.md:19] | `原文` |
| 拓扑加载器与转码 | 拓扑的硬件模式与转码拓扑模式缺省都只用软件。 | "The default value is MFTOPOLOGY_HWMODE_SOFTWARE_ONLY" [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mf-topology-hardware-mode.md:42]；"The default value is MF_TRANSCODE_TOPOLOGYMODE_SOFTWARE_ONLY." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\mf-transcode-topologymode.md:40] | `原文` |
| 系统 H.264 编码器页 | 有经过认证的硬件编码器时，Media Foundation 的场景一般用它代替系统自带的编码器。该页没有写未认证的硬件编码器会不会被使用。 | "If a certified hardware encoder is present, it will generally be used instead of the inbox system encoder for Media Foundation related scenarios." [参考: ext-src\ms-win32-medfound\desktop-src\medfound\h-264-video-encoder.md:158] | `原文` |
| 以上组件内部用的枚举函数与标志 | 查不到。Windows Media Player、相机、录屏（Xbox Game Bar）与投屏（Miracast）的选择逻辑都不开源，本机没有这些组件的说明或跟踪记录。 | 查过上面各页与 `codec-merit.md`、`hardware-mfts.md`；搜索词 `MFTEnumEx`、`hardware encoder`、`Miracast` | `查不到` |

对本项目的含义：

- 采集引擎缺省用硬件编码器，Sink Writer 要应用显式打开；两者在开发板上能否选中本驱动的 MFT，由应用验证实测。Sink Writer 一项已实测：交 D3D11 设备管理器时选中本驱动的 MFT，交 D3D12 设备管理器时选不到（下一节）。
- 投屏、相机与录屏的选择规则只能在开发板上取 Media Foundation 的 ETW 跟踪查明。

## Sink Writer 加 D3D12 设备管理器：不选硬件 MFT

应用设 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 为 1、经 `MF_SINK_WRITER_D3D_MANAGER` 交一个装着 D3D12 设备的 DXGI 设备管理器时，Windows 的 Sink Writer 不配硬件 MFT：开发板上选中的是系统的软件 H.264 编码器 `C:\Windows\System32\mfh264enc.dll` 与商店 HEVC 扩展的 `mfH265Enc.dll`，本项目的 HMFT 一次都没有被激活。驱动与注册都改不了这一点。出处是 2026-12-24 的开发板实测（一次性诊断切片；开发板 Windows 26300.10251 ARM64，驱动包 30.26.1224.2035），下表的开发板读数都出自那一次。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 选中的是谁 | D3D12 设备管理器下，H.264 选中 `mfh264enc.dll`，HEVC 选中商店扩展 `Microsoft.HEVCVideoExtension_…\arm64\mfH265Enc.dll`，两者都没有友好名（所以以前的 `SINKWRITER` 行写 `encoder="-"`）；30 帧由软件编码器编完（`SWSTATS received=30 encoded=30`），读回全对。 | 开发板实测 | `实测` |
| Sink Writer 怎样取适配器 | Sink Writer 先调一次 `MFTEnumEx`，再向设备管理器 `OpenDeviceHandle`，然后 `GetVideoService(IID_IDXGIDevice)` 取设备所在的适配器。D3D11 设备实现 `IDXGIDevice`，这一步成功，Sink Writer 接着按这块适配器的 LUID 调 `MFTEnum2`，列出的只有本项目的 HMFT，激活它、交 `MFT_MESSAGE_SET_D3D_MANAGER`。D3D12 设备不实现 `IDXGIDevice`，这一步返回 `E_NOINTERFACE`（`0x80004002`），Sink Writer 不再调 `MFTEnum2`，退回 `MFTEnumEx` 排好序的第一项激活，与不交设备管理器（`-manager none`）是同一条路。 | D3D12：`X-T536 ENUMCALL t=4735 seq=12 fn=MFTEnumEx caller=MFReadWrite.dll+0x8BC84 category=MFT_CATEGORY_VIDEO_ENCODER flags=0x77 in=- out=Video/H264 luid=- attrs=0 hr=0x00000000 count=2`、`X-T536 MGR t=4735 seq=15 caller=MFReadWrite.dll+0x8C958 kind=system this=probe call=GetVideoService riid=IID_IDXGIDevice handle=0000000000000001 hr=0x80004002`，之后只激活 `MFTEnumEx` 的第 0 项。D3D11：同一调用点 `call=GetVideoService riid=IID_IDXGIDevice handle=0000000000000001 hr=0x00000000`，接着 `X-T536 ENUMCALL t=2047 seq=17 fn=MFTEnum2 caller=MFReadWrite.dll+0x8C1E4 category=MFT_CATEGORY_VIDEO_ENCODER flags=0x77 in=- out=Video/H264 luid=00000000:0183EC96 attrs=1 hr=0x00000000 count=1`。HEVC 与 x64 仿真进程相同 | `实测` |
| 为什么第一项是软件编码器 | 本项目没有优先级，排序后排在软件编码器之后（"排序与策略过滤"一节"没有优先级的硬件 MFT 与软件 MFT 谁在前"一行）。优先级由微软分配、要证书，激活时经 OPM 核对，注册里不能自己写（"激活与优先级核验"一节）。电脑上 D3D12 管理器也选中 NVIDIA，是因为 NVIDIA 带 `MFT_CODEC_MERIT_Attribute` = 8 排在第一，不是 Sink Writer 认 D3D12 设备。 | 开发板实测；电脑读数：同一个一次性诊断在电脑上（没有注册本项目的 HMFT）读到 D3D12 管理器下同样 `GetVideoService(IID_IDXGIDevice)` 失败、激活 `MFTEnumEx` 的第一项，第一项是带优先级 8 的 NVIDIA（Intel 为 7，软件编码器没有优先级、排第 4） | `实测` |
| 驱动侧能不能补 | 不能。`ID3D12Device` 是 `D3D12Core.dll` 的运行时对象，不是本项目用户态驱动的 COM 对象，驱动加不上 `IDXGIDevice`。改注册属性也无效：激活前 Sink Writer 读到的属性在两种管理器下逐字相同，厂商号是注册的 `VEN_50434B52`；把激活前的 `MF_SA_D3D12_AWARE`、`MF_SA_D3D11_AWARE` 改成 0，或改激活后的厂商号，选中的仍是软件编码器。 | 开发板实测。属性：D3D12 与 D3D11 两种管理器下激活前读到的属性行去掉 `t=`、`seq=` 后相同，厂商号为 `VEN_50434B52`；A/B：`MF_SA_D3D12_AWARE` 改成 0、`MF_SA_D3D11_AWARE` 改成 0、改厂商号各跑一次，选中的都是软件编码器 | `实测` |
| Sink Writer 所在模块认哪些属性 | `mfreadwrite.dll` 里有 D3D11 的 GUID，没有任何 D3D12 专用 GUID，也没有 `MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS`；`mfcore.dll` 没有 D3D12 GUID；`mfplat.dll` 只有 `IID_ID3D12Device`。设 `MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS` 为 1 无效。 | `X-T536 BIN t=110 file="mfreadwrite.dll" bytes=1566824 pe_time=0x1A22FB87 d3d12_aware=0 d3d11_aware=1 iid_d3d12device=0 iid_d3d11device=1 sink_writer_d3d_manager=1 use_only_hw=0 enum_adapter_luid=1 enable_hw_transforms=1 iid_dxgi_device_manager=1 …`；`mfcore.dll`、`mfplat.dll` 见紧接着的两行 `X-T536 BIN`；设 `MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS` 为 1 另跑一次的开发板读数 | `实测` |
| 本项目的 HMFT 本身接不接 D3D12 设备管理器 | 接。照 Sink Writer 的次序手工把 HMFT 交给同一个 D3D12 管理器：`SET_D3D_MANAGER` 返回 0（`d3d12=1`），`BEGIN_STREAMING`、`START_OF_STREAM` 都返回 0，编码通过。不是 HMFT 的缺陷。 | 开发板实测 | `实测` |

对本项目与应用的含义：

- 想让 Sink Writer 用本项目的 HMFT，应用要交一个建在本驱动适配器上的 D3D11 设备的管理器（`hmftenc -sinkwriter -manager d3d11 -expect-ours` 两种编码在开发板上都选中本项目的 HMFT）。交 D3D12 设备管理器时选中的总是系统或商店的软件编码器，这是平台行为。
- 回归一步只要求 D3D11 管理器那两项选中本项目的 HMFT；D3D12 管理器那两项照跑、只记 INFO，`hmftenc` 的 `SINKWRITER transform=` 行写出选中的模块（[testing.md](testing.md) 的输出表与开发板判据第 4 步），平台行为变了一眼能看出。
- 不追优先级（要微软证书），不统一运行时与注册的厂商号（不是成因）。

## 术语

- 优先级（merit）：微软分配给硬件编解码器的数值，由 OPM 证书核验，用于枚举时排序。
- 硬件 MFT：注册时带 `MFT_ENUM_FLAG_HARDWARE` 的 Media Foundation 变换，按异步模型处理数据。
- 其余术语见术语表（`PRJ-GLO`）。
