# MFT 注册的系统规则：键的位置、值的形式与厂商做法

本文件写硬件视频编码 MFT 在注册表里的位置与取值：一个 MFT 的注册由哪几块组成、键写在哪里、写入的值是什么形式，以及 Intel 与 NVIDIA 的显卡驱动怎么写。本项目的取值见 [design.md](design.md)，逐项值见 [reference.md](reference.md)。

- 文档号：`VID-ENC-REG`。
- 依据：Windows 驱动文档的 Install 与 Stream 两部分（`ext-src\windows-driver-docs-stream\windows-driver-docs-pr\`）、驱动包隔离与运行位置的文档（`ext-src\windows-driver-docs-develop\`）、Media Foundation 的函数参考（`ext-src\ms-sdk-api-mf\sdk-api-src\content\`）、Windows SDK 10.0.26100.0 的头文件、本机驱动库里的两份显卡 INF（`ext-src\vendor-gpu-inf\`，来源与校验值见同目录 `SOURCE.md`）、上游前端的注册代码。
- 各节的"判定"列取四个词之一：`原文`（资料直接写明）、`推断`（由几处原文或电脑上的读数推出）、`查不到`（写明查过的文件与搜索词）、`实测`（探针在电脑或开发板上的读数）。
- 引用说明页时去掉了 Markdown 与 HTML 标记。

## 一个 MFT 的注册由哪几块组成

`MFTRegister` 把枚举信息写到注册表：类别、友好名、注册标志、输入类型与输出类型，以及一个属性仓。说明页写明属性仓"以字节数组写入注册表"。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 变换键 | 类别 `MFT_CATEGORY_VIDEO_ENCODER` 的键下按 CLSID 建子键；键的缺省值是友好名；值 `InputTypes`、`OutputTypes`、`Attributes` 是二进制，`MFTFlags` 是 DWORD。 | "the attributes are written to the registry as a byte array." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftregister.md:171]；Intel 显卡 INF 的 `[Mfx_mft_h264ve_64_AddReg]` 一节 [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1823-1841] | `原文` |
| 类型数组 | `InputTypes` 与 `OutputTypes` 是 `MFT_REGISTER_TYPE_INFO` 结构（主类型 GUID、子类型 GUID）的数组，按内存次序写成 32 字节一组。 | `MFT_REGISTER_TYPE_INFO` 的两个 GUID 字段 [SDK: um/mfobjects.h:2973-2975]；Intel 的 `InputTypes` 每 32 字节一组 [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1828] | `推断` |
| 类别键 | 类别 GUID 下按同一个 CLSID 建一个子键，它的存在把该变换归入类别。Intel 只建键、不写值（标志 `0x00000010`）；NVIDIA 写空字符串。 | Intel 与 NVIDIA 的两处写法见下面"Intel 与 NVIDIA 的写法"一节 | `原文` |
| COM 类 | 说明页要求同一个 CLSID 另注册进程内 COM 类；`MFTRegister` 不注册它。 | "The MFT must also be registered as a COM object using the same CLSID." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftregister.md:63]；"This function does not register the CLSID of the MFT"（同一文件第 227 行附近） | `原文` |
| 注册标志 | 同步、异步、硬件三个标志在注册时互斥；硬件编码器只写 `MFT_ENUM_FLAG_HARDWARE`（`0x4`）。 | "For registration, the MFT_ENUM_FLAG_SYNCMFT, MFT_ENUM_FLAG_ASYNCMFT, and MFT_ENUM_FLAG_HARDWARE flags are mutually exclusive." [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:127] | `原文` |
| `AddReg` 的标志与取值 | `0x00000001` 二进制；`0x00000010` 只建键；`0x00000000` 字符串（`REG_SZ`）；`0x00020000` 可展开字符串（`REG_EXPAND_SZ`）；`0x00010001` DWORD。二进制值写成逗号分隔的两位十六进制。 | [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-addreg-directive.md:110-150] | `原文` |
| 字段长度 | 一个 INF 字段（含结尾零，替换前）最长 4096 个字符。 | [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\general-syntax-rules-for-inf-files.md:144] | `原文` |
| 值里的 `%13%` | 展开成驱动库目录（DIRID 13）里文件的全路径；标志为空或 `0x00000000` 时是 `REG_SZ`，`0x00020000` 时是 `REG_EXPAND_SZ` 并保留环境变量。 | [参考: ext-src\windows-driver-docs-develop\run-from-driver-store.md:61-88] | `原文` |

## 写在哪个位置

相机 Device MFT 的说明页规定 MFT 与 COM 类都注册在设备的软件键下，并给出改前与改后的对照；驱动包隔离的文档规定 INF 只用 `HKR` 与系统给出的位置，不写全局注册表。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| Device MFT 的注册位置 | 不在全局注册 COM 对象，改在设备键下；MFT 出于同样的理由也注册在设备键下。 | "Rather than registering the driver COM object globally, the driver COM object is registered under the device key. ... MFTs are registered under the device key as well for similar reasons." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\dmft-design.md:391] | `原文` |
| 对照表 | 改前是 `HKCR, MediaFoundation\Transforms\{clsid}` 与 `HKCR,CLSID\{clsid}`；改后是 `HKR, MediaFoundation\Transforms\{clsid}` 与 `HKR,Classes\CLSID\{clsid}`。 | 同一文件的 MFT 与 COM 两张对照表 [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\dmft-design.md:399-427] | `原文` |
| 适用版本 | Windows 11 25300 起按新位置；更早的版本用旧位置，INF 按操作系统版本分支。 | "Starting in Window 11 25300, the INF must conform to these new registry keys." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\dmft-design.md:429] | `原文` |
| 通用 INF 的 `AddReg` 限制 | `AddReg` 的 `reg-root` 只许 `HKR`；例外是 COM 注册可写 `HKCR` 与 `HKLM\SOFTWARE\Classes`，硬件 MFT 可写 `HKLM\SOFTWARE\Microsoft\Windows Media Foundation`（与两个 `WOW6432Node` 变体）。 | [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\using-a-universal-inf-file.md:55-62] | `原文` |
| Windows 驱动要过的检查 | Windows 驱动必须过 `infverif /w`，它同时检查通用 INF 与驱动包隔离两项。 | "A Windows Driver must pass infverif /w, which tests /u as well as Driver Package Isolation." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\using-a-universal-inf-file.md:16] | `原文` |
| 驱动包隔离的要求 | 隔离的驱动包"Uses HKR and system-supplied functions for relative location of registry and file state"，不写全局注册表位置。 | [参考: ext-src\windows-driver-docs-develop\driver-isolation.md:21] | `原文` |
| `AddComServer` 与 `AddComClass` | Windows 11 24H2 起提供两个指令：`AddComServer` 在 `DDInstall.COM` 节里注册 COM 服务器，`AddComClass` 在服务器安装节里注册类。 | [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\driver-changes-for-windows-11-version-24h2.md:130-136] | `原文` |
| 用 `AddComServer` 的前提 | 每个进程在调用 `CoCreateInstance` 之前必须先调用 `CoRegisterDeviceCatalog`，否则 COM 运行时看不到这些注册。 | "CoRegisterDeviceCatalog must be called in every process before calling CoCreateInstance on the COM class." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-addcomserver-directive.md:38]；[参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-ddinstall-com-section.md:43] | `原文` |
| Media Foundation 是否调用 `CoRegisterDeviceCatalog` | 查不到。Media Foundation 不开源，说明页没有写它激活普通编码 MFT 时是否登记设备目录；Intel 的显卡 INF 也没有用 `AddComServer`。 | 查过 `stream\dmft-design.md`、`install\inf-addcomserver-directive.md`、`install\inf-ddinstall-com-section.md`；搜索词 `CoRegisterDeviceCatalog`、`AddComServer`、`activation` | `查不到` |
| 设备软件键的位置 | 开发板实测：`HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}` 下 `DriverDesc` 为 `RK3588 Mali-G610 GPU (WDDM render-only)` 的实例是 `0001`；本文件以 `<A>` 指 `...\{4d36e968-e325-11ce-bfc1-08002be10318}\0001`。复制之前 `<A>` 下没有 `MediaFoundation` 与 `Classes` 两个父键。 | 开发板实测 | `实测` |
| 只写在 `<A>` 下能否枚举 | 开发板实测：变换键、类别键与 COM 类只复制到 `<A>` 下时，`MFTEnumEx` 在 `flags=0x4` 与 `0x44` 各列出测试 MFT 一行（`name="gpu-win HMFT Test Encoder" clsid={6F4FCA6B-708A-4957-B07B-B3C4C3ED3070} vendor=VEN_50434B52 merit=absent luid=absent tflags=0x6`）；`flags=0xC4`、`0x144`、`0x244` 三组的 `count=0`。读数之前已删除测试 MFT 的全局注册，只剩下 `<A>` 下的键。 | 开发板实测 | `实测` |
| 只写在 `<A>` 下能否按适配器枚举 | 开发板实测：`MFTEnum2` 在本驱动的两个 GPU 适配器（`luid=00000000:000146D6`、`00000000:0000A38E`，描述都是 `RK3588 Mali-G610 GPU (WDDM render-only)`）的 `0x4`、`0x44` 各列出一行；Microsoft Basic Render Driver（`00000000:0000A4DB`）的 `count=0`。虚拟显示器不是 DXGI 适配器，`MFTEnum2` 没有它的一组。 | 开发板实测 | `实测` |
| 只写在 `<A>` 下能否激活 | 开发板实测：上面六次枚举的 `ActivateObject` 都是 `activate hr=0x00000000`，读到的 `merit_hr=0x00000000 merit=0 async=1 dynfmt=1 luid_after=absent`。 | 开发板实测 | `实测` |
| 解码器类别按适配器枚举的附加条件 | 上面的测试 MFT 是编码器类别。解码器类别（`MFT_CATEGORY_VIDEO_DECODER`）带 `MFT_ENUM_ADAPTER_LUID` 枚举时，注册值的 `Attributes` 里还必须有 `MFT_CODEC_MERIT_Attribute`，否则不列出；没有优先级证书的 MFT 取 0。 | 开发板实测：同一个 `<A>` 下不带优先级的编码 MFT 按 LUID 列出，不带优先级的 MJPEG 解码 MFT 不列出；电脑上的离线实验与优先级 0 的激活读数见 [MJPEG 解码 MFT](../mjpeg-mft/platform.md)的"按适配器枚举"一节 | `实测` |
| 删除这些键之后 | 开发板实测：删除 `<A>` 下复制的三个键与复制前不存在的两个父键之后，`hmftprobe.exe list` 里不再出现测试 MFT，说明上面的列出来自 `<A>` 下的注册。 | 开发板实测 | `实测` |

对本项目的含义：

- 本项目的 MFT 注册写在 GPU 适配器的软件键下（`HKR`），随设备卸载一起删除，不在全局留下指向驱动库目录的键。
- 不用 `AddComServer`：它的前提是客户进程先登记设备目录，而 Media Foundation 是否这样做查不到；Intel 也没有用它。
- 片段里同时给出 `HKCR` 一节，只在"设备软件键下不被枚举"时改用；这时放弃 `infverif /w` 的隔离一项。

## Intel 与 NVIDIA 的写法

两份显卡 INF 都只在驱动包安装时写注册表，不调用 DLL 的 `DllRegisterServer`。两家的写法不同：Intel 写两遍（设备软件键与 `HKCR`），NVIDIA 只写 `HKCR`。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| Intel：变换键与类别键 | `HKR` 与 `HKCR` 各写一遍：`MediaFoundation\Transforms\<小写无括号的 CLSID>` 下写缺省值（友好名）、`InputTypes`、`OutputTypes`、`Attributes`（二进制）与 `MFTFlags`（DWORD `0x4`）；类别键 `MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\<同一 CLSID>` 只建键（`%FLG_ADDREG_KEYONLY%` = `0x00000010`）。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1823-1841] | `原文` |
| Intel：COM 类 | `HKR` 节写 `Classes\CLSID\{大写带括号的 CLSID}\InprocServer32`，`HKCR` 节写 `CLSID\{...}\InprocServer32`；两处都给 CLSID 键写友好名，`InprocServer32` 的缺省值分别是 `%13%\<dll>`（`HKR` 用 `%REG_SZ%`，`HKCR` 用 `%REG_EXPAND_SZ%`），`ThreadingModel` = `Both`。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1824-1826,1833-1835] | `原文` |
| Intel：字符串与标志的记号 | INF 的 `[Strings]` 里定义 `REG_SZ = 0x00000000`、`REG_EXPAND_SZ = 0x00020000`、`REG_BINARY = 0x00000001`、`REG_DWORD = 0x00010001`、`FLG_ADDREG_KEYONLY = 0x00000010`，正文用这些记号代替数字。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:2782-2790] | `原文` |
| Intel：32 位一套 | 32 位的 MFT 另写一套 `WOW6432Node` 的键。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1803-1821] | `原文` |
| Intel：`EnableEncoders` | 另写 `HKLM\Software\Microsoft\Windows Media Foundation\HardwareMFT` 的 `EnableEncoders` = 1（含 `WOW6432Node` 一份）。 | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:2004,2006] | `原文` |
| NVIDIA：只有 `HKCR` | 变换键、类别键与 COM 类都只写 `HKCR`（另有一套 `Wow6432Node`）；键名加引号；类别键写空字符串而不只建键。 | [参考: ext-src\vendor-gpu-inf\nv_dispig.inf:10117-10143,10146-10170] | `原文` |
| NVIDIA：`InprocServer32` | 缺省值用 `%REG_EXPAND_SZ%`（`0x00020000`）写 `%13%\<dll>`，`ThreadingModel` 用 `%REG_SZ%` 写 `Both`。 | [参考: ext-src\vendor-gpu-inf\nv_dispig.inf:10118-10119] | `原文` |
| NVIDIA：`EnableEncoders` | 同样写 `EnableEncoders` = 1。 | [参考: ext-src\vendor-gpu-inf\nv_dispig.inf:10174,10176] | `原文` |
| 两家都写 `MFTFlags` = `0x4` | 两家共 11 个硬件编码 MFT 的 `MFTFlags` 都是 `0x00000004`；没有带 `MFT_ENUM_FLAG_ASYNCMFT` 的一项。 | 两份 INF 的 `MFTFlags` 行；电脑上 11 个结果的 `MF_TRANSFORM_FLAGS_Attribute` 都是 `0x4`（探针 `list` 的读数，见 [../hmft/testing.md](../hmft/testing.md)） | `原文` |
| 电脑上 Intel 的编码器各列两次 | `MFTEnumEx` 的 11 个结果里 Intel 的 4 个编码器各出现两次（第 0、2、5、6 项与第 7 至 10 项），NVIDIA 的 3 个各一次。推断：Intel 的两处都写，枚举把两处各列一次。 | 电脑读数；上面的 Intel 与 NVIDIA 写法 | `推断` |
| 说明页是否写明按设备软件键枚举 | 查不到。`stream\dmft-design.md` 只写注册位置，没写 Media Foundation 枚举时读不读设备软件键。 | 搜过 `ms-win32-medfound`、`ms-sdk-api-mf`、`windows-driver-docs-stream`；搜索词 `software key`、`MediaFoundation\Transforms`、`25300`、`package isolation` | `查不到` |

对本项目的含义：

- 只写 `HKR`，不写 Intel 那样的两遍：注册一份就够，且不写全局的 Microsoft CLSID。
- 类键只写 `InprocServer32` 的缺省值与 `ThreadingModel`，不像 Intel、NVIDIA 那样给 CLSID 键写友好名：上游的 `WriteClassToRegistry` 只写这两项。
- 不写 `EnableEncoders`：它是整机厂商使用的开关，见 [../hmft/platform.md](../hmft/platform.md)的"证书与优先级的约束范围"一节。

## 属性仓的格式

属性仓由 `MFGetAttributesAsBlob` 序列化成字节，`MFInitAttributesFromBlob` 读回；注册表里的 `Attributes` 值就是这段字节。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 开头 | 4 字节 `41 46 4D 49`（"AFMI"），4 字节项数。 | Intel 与 NVIDIA 的 `Attributes` 值 [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1830]；[参考: ext-src\vendor-gpu-inf\nv_dispig.inf:10345] | `推断` |
| 每一项 | 32 字节：属性 GUID（16 字节，按内存次序）、4 字节类型、4 字节填充、8 字节值；字符串项的值是 4 字节长度加 4 字节偏移。 | 同上两份 INF 的字节；Intel 的字符串区在项数组之后 | `推断` |
| 字符串区 | 项数组之后依次存放字符串（UTF-16），偏移从字节流的开头算起。 | Intel 的 `Attributes` 值：5 项，`8 + 5 × 32 = 168` 是第一个字符串的偏移 | `推断` |
| 本项目的属性仓 | 四项：厂商号、URL、`MF_SA_D3D11_AWARE`、`MF_SA_D3D12_AWARE`。H.264 一种 226 字节，HEVC 一种 228 字节（友好名多一个字符）。 | 探针 `infcheck` 对生成值的读数；与上面的格式推算一致 | `实测` |
| 真实属性仓能否读回 | 电脑上 Intel H.264 编码器的 `Attributes` 值经 `MFInitAttributesFromBlob` 读回，再序列化与原字节相同。 | 探针 `infcheck` 的 `check reference-blob` 行（见 [testing.md](testing.md)） | `实测` |

## 驱动更新与卸载之后

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 驱动更新到不写这些值的 INF 时旧值是否保留 | 保留。开发板实测：带 MFT 的包装上之后，用同一棵树不带 MFT 的包覆盖安装，`<A>\MediaFoundation\Transforms` 下的两个变换键（缺省值、`InputTypes`、`OutputTypes`、`Attributes`、`MFTFlags` = `0x4`）与 `Categories\f79eac7d-e545-4387-bdee-d647d7bde42a` 下的两项都还在，值不变；`hmftprobe list -activate` 仍列出两个 MFT，每次激活返回 `0x80070002`。说明页同样没有写"新 INF 不再写某个 `AddReg` 值时旧值是否自动删除"。 | 开发板实测；搜过 `install\opening-a-device-s-software-key.md`、`install\deleting-the-registry-keys-of-a-device.md`、`install\inf-delreg-directive.md`，搜索词 `leftover`、`stale`、`upgrade`、`previous INF` | `实测` |
| 同一次覆盖安装之后的 `Classes\CLSID` | 开发板实测：`<A>\Classes\CLSID` 已不存在（`reg query` 返回 `ERROR: The system was unable to find the specified registry key or value.`）。原因没有原文；推断系统在更新驱动时处理软件键下的 `Classes` 子键。 | 开发板实测；[推断] | `实测` |
| 覆盖安装之后的 `<A>\Classes\CLSID` | 与上一条相反：包 `30.26.1214.1717` 覆盖安装之后读到 `REGDEL parent Classes\CLSID=present`，这一把父键仍在——删除节本来就不删它（别的组件也可能在里面有条目）。上一条「已不存在」的读数与它矛盾，两条都留着，等 `reg query` 的原文再定。 | 开发板实测：`切片 VID-ENC-REG:delreg-default 的 reg 一步读数` 的 `REGDEL parent` 四行 | `实测` |
| `DelReg` 的用途 | 用同一提供者的新 INF 清除上一次安装留下的注册信息。 | "The purpose of a *del-registry-section* is to clean stale registry information from a previous installation by using a new INF file supplied by the same provider." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-delreg-directive.md:115] | `原文` |
| `DelReg` 删一个仍有子键的键 | 开发板实测：只写父键一行时，它下面的 `InprocServer32` 一并删去（32 位视图的两个 `Classes\WOW6432Node\CLSID\{…}` 就是这么删掉的）；先写子键一行、再写父键一行时，父键留了下来。 | 包 `30.26.1214.1717`、切片 `VID-ENC-REG:delreg-default`：`REGDEL h264 transform=absent category=absent clsid64=present clsid86=absent`（hevc 同），`切片 VID-ENC-REG:delreg-default 的 reg 一步读数` | `实测` |
| `DelReg` 删除整个键的写法 | 一行只写 `前缀,子键`：不写值名与标志时删除该子键。标志 `0x00002000`（`FLG_DELREG_KEYONLY_COMMON`）同样删除整个子键。说明页没有写删除一个仍有子键的键时是否连子键一起删除。 | "If *flags* is not specified, the *value-entry-name* (if specified) or *subkey* will be deleted."；"This value and its preceding comma should be omitted if the subkey itself is being removed from the registry." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-delreg-directive.md:86,89]；"Delete the entire subkey."（同一文件第 93～94 行） | `原文` |
| `DelReg` 可写的节 | 可写在 `[DDInstall]` 节里。 | [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-delreg-directive.md:23-33]；[参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-ddinstall-section.md:40,146] | `原文` |
| 通用 INF 与 `DelReg` | 通用 INF 把 `DelReg` 列为不可用的指令。本项目的驱动包按 `infverif /w /v` 核对，不带 `/u`；缺省 INF 的设备安装节与服务安装节各有 `DelReg`，在这一模式下 `INF is VALID`、0 条 `WARNING`（电脑实测，WDK 10.0.26100.6584 的 x64 `infverif`）。NVIDIA 的显卡 INF 在设备安装节里同样写 `DelReg`。约束：驱动包改为要求 `infverif /u` 时，这些 `DelReg` 要另找做法。 | [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\using-a-universal-inf-file.md:38-49]；[参考: ext-src\vendor-gpu-inf\nv_dispig.inf:1041,9878] | `原文` |
| 同一安装节里 `DelReg` 与 `AddReg` 的先后 | 没有依据。说明页没有写同一节里两条指令哪一条先执行。 | 搜过 `install\inf-delreg-directive.md`、`install\inf-addreg-directive.md`、`install\inf-ddinstall-section.md`、`install\summary-of-inf-directives.md`、`install\updating-driver-files.md`；搜索词 `order`、`before`、`after`、`processed`、`first` 与 `DelReg` 的组合 | `查不到` |
| 设备卸载时的设备软件键 | 设备软件键属于设备实例，删除设备时随之删除。本项目没有找到说明原文；开发板上的判据只核对"换回不写注册的包之后这些键还在不在"。 | [参考: ext-src\windows-driver-docs-develop\driver-isolation.md:55-72]（设备软件键的用法） | `推断` |
| 键留在系统上时的后果 | 变换键指向驱动库目录里的 DLL；驱动库目录里的文件被删除后，激活返回"找不到类"（`0x80040154`）。 | 探针 `list -activate` 对缺失 DLL 的结果；见 [../hmft/testing.md](../hmft/testing.md)的激活读数 | `推断` |

对本项目的含义：

- 覆盖安装不会删去旧包 `AddReg` 写下的变换键，残留的变换键使 MFT 仍被列出而激活失败。因此缺省的 INF 用 `DelReg` 删去 MFT 注册的全部键，做法见 [design.md](design.md)的"覆盖安装时删去 MFT 注册"一节。
- `DelReg` 列出 `Classes\CLSID` 一组键，不依赖"系统处理 `Classes` 子键"这一推断：键不存在时删除没有影响。
- 带 MFT 的 INF 不引用 `DelReg`，因此不依赖同一节里两条指令的先后。

## 术语

- 设备软件键（software key）：设备的驱动程序键，`HKR` 指它。Win32 上是 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<实例序号>`。
- 属性仓：`IMFAttributes` 的对象，序列化后写进注册表的 `Attributes` 值。
- 其余术语见术语表（`PRJ-GLO`）。
