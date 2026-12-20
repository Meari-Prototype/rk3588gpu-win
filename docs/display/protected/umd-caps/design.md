# 用户态内容保护能力的设计

本文件写三个版本为什么这样回答、设计选择与和参考实现不同之处。逐项回答与日志行原文见 [reference.md](reference.md)，职责与边界见 [README.md](README.md)。

## 为什么回答“没有”

本驱动没有硬件内容保护。安全内存、HDCP 与 PlayReady 三项不实施；GPU 的保护模式要先改固件启动 OP-TEE 并划安全内存，做了也没有能用它的已认证 DRM。理由与现状见[受保护内容](../README.md)的“不做的几项”一节与[安全内存与 GPU 保护模式](../secure-memory/README.md)，此处不复述。

因此，用户态查询到的每一处都如实回答“没有”：能力查询返回成功、能力字段全 0；建认证通道与加密会话失败；作用在这两类对象上的入口失败；带加密类型的解码能力回答不支持；带受保护内容位的建资源请求拒绝。

不报软件能力位（`D3DCPCAPS_SOFTWARE`、`D3D11_CONTENT_PROTECTION_CAPS_SOFTWARE`）：本驱动没有软件内容保护的实现。报告之后运行时会继续建会话与通道，后面的入口仍然全部失败 [推断]。微软的概述页写明，只有驱动支持全部必需的内容保护 DDI 入口时才报告内容保护能力 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/content-protection-ddi.md:45]。

## D3D9 的回答

### 类型 42 的出参结构分两档

`D3DCONTENTPROTECTIONCAPS` 的字段依次是 4 字节 `Caps`、16 字节 `KeyExchangeType`、4 字节 `BufferAlignmentStart`、4 字节 `BlockAlignmentSize`、8 字节 `ProtectedMemorySize` [SDK: shared/d3d9caps.h:93-100]。8 字节整数的对齐随编译档不同，结构大小与 `ProtectedMemorySize` 的偏移因此不同：

| 编译档 | 结构大小 | `ProtectedMemorySize` 偏移 |
|---|---|---|
| 64 位 | 40 字节 | 32 |
| 32 位 | 36 字节 | 28 |

- 32 位档是 MSVC 与 clang-cl 的 i686 布局，64 位档是 MSVC 的 x64 布局；两档都实测过。
- 运行时按它自己那一档的 `sizeof` 给出缓冲，驱动按本翻译单元的档位核对与清零。两个档位的常量按指针宽度选（`D3D9Crypto.h`），大小与偏移用 `static_assert` 对 SDK 头核对（`D3D9Crypto.cpp`）；x86 与 ARM64 的构建都通过。
- 入参 `DDICONTENTPROTECTIONCAPS` 是两个 GUID，两档都是 32 字节 [SDK: um/d3dumddi.h:2610-2614]。

“40 字节、偏移 32”只是 64 位档的取值，不能当作唯一取值。

### 类型 42 的判定次序

1. `pData` 为空时返回 `E_INVALIDARG`，写一行带 `DataSize`、期望大小与两个入参 GUID 的原因行。
2. `DataSize` 小于本档结构大小时返回 `E_INVALIDARG`，原因行写 `DataSize` 与期望大小。
3. 否则把前本档 `sizeof` 字节清零，返回 `S_OK`，第一次回答写一行全部字段为 0 的结论。

只清本档的 `sizeof` 字节：运行时给的缓冲可能比结构大，超出的部分不属于这个结构。入参 `pInfo` 只用于日志，为空时两个 GUID 记全 0，不拒绝。

参考实现 D3D9On12 在类型 42 只写 `Caps = 0`，其余四个字段保留运行时的原值 [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12Adapter.cpp:94-96]。这四个字段也是出参，不清零就把未初始化的值交给应用。因此本驱动清整个结构。

### 类型 43、44 的判定

- 类型 43（取证书大小）：`pData` 非空且 `DataSize` 不小于 4 时把 `*(UINT *)pData` 写 0，然后返回 `E_NOTIMPL`。没有证书可给，大小报 0。
- 类型 44（取证书）：不写出参，返回 `E_NOTIMPL`。
- 两类的第一次调用各写一行，带证书类型、通道类型与加密会话类型；`pInfo` 为空时三个字段都记 `none`。

参考实现 D3D9On12 把这两类落进 `default` 分支，先 `DebugBreak()` 再返回 `E_FAIL` [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12Adapter.cpp:112-114]。本驱动的 D3D9 前端对不支持的能力类型统一返回 `E_NOTIMPL`（`D3D9Adapter.cpp` 的 `D3D9GetCaps` 缺省分支），本模块沿用这个口径，不引入新的返回码。

### 十三个入口

认证通道的五个入口（建、密钥交换、查询、配置、销毁）与加密会话的八个入口（建、密钥交换、销毁、加密回读、开始与结束会话密钥刷新、取加密回读密钥、解密写入）各有专门实现，判定与文本在 `D3D9Crypto.h`，系统一侧在 `D3D9Crypto.cpp`：

- 建认证通道：`hChannel` 清为 `NULL`，返回 `E_NOTIMPL`，原因行带通道类型。
- 建加密会话：`hCryptoSession` 清为 `NULL`，返回 `D3DDDIERR_UNSUPPORTEDCRYPTO`，原因行带加密类型与解码 profile。
- 其余十一项：不读入参里的句柄内容，返回 `E_NOTIMPL`，原因行写入口名与 `no crypto session or authenticated channel exists`；原型带出参缓冲的三个入口（通道查询、开始密钥刷新、取回读密钥）在指针与大小都有效时把缓冲清零。
- 十三个入口的入参结构为空时一律返回 `E_INVALIDARG`，原因行写入口名与 `data is NULL`。

通用桩只写函数名，无法从日志看出被拒的通道类型或加密类型。拒绝要写出对象、字段与取值，因此这十三个入口各有专门实现。

## D3D11 的回答

### 能力与建对象

- `GetContentProtectionCaps`：四个字段全 0，返回 `S_OK`，第一次写一行带加密类型、解码 profile 与结论的原因行。
- `GetCryptoKeyExchangeType`：密钥交换类型数量报 0，任何下标都越界，返回 `E_INVALIDARG`，不写出 `pKeyExchangeType`。
- `CalcPrivateCryptoSessionSize`、`CalcPrivateAuthenticatedChannelSize`：返回一个指针宽的最小大小。建对象永不成功，这块私有区不会被用到。
- `CreateCryptoSession`：返回 `D3DDDIERR_UNSUPPORTEDCRYPTO`，原因行带加密类型。
- `CreateAuthenticatedChannel`：返回 `E_NOTIMPL`，原因行带通道类型。
- 作用在无法创建的对象上的其余二十个入口：`HRESULT` 入口返回 `E_NOTIMPL`，`VOID` 入口只写原因；带出参的在指针有效时把出参清零（会话取句柄的清 `NULL`，证书大小写 0，状态写 OK，私有数据大小与捕获句柄数据写 0）。

### 带加密类型的解码能力

`QueryVideoCapabilities` 的 `QUERY_DECODER_CAPS` 先核 `DataSize`，再判加密类型，最后才按 profile 与尺寸算：

- `pCryptoType` 为空或 16 字节等于 `DXVA_NoEncrypt` 时，回答与不加密路径逐字节相同。
- 其余取值（包括 `GUID_NULL`）一律把 `Caps` 置为 `D3DWDDM2_0DDI_VIDEO_DECODER_CAP_UNSUPPORTED`（DDI 侧 `0x08` [SDK: um/d3d10umddi.h:4129-4132]），不再查 profile 表，第一次按加密类型写一行原因。应用侧读到的是 `D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED`（`0x10` [SDK: um/d3d11_1.h:2734]），这一位由运行时从 DDI 的位转来 [推断]。

`GUID_NULL` 按加密类型处理，不当作“没有加密类型”：参考实现只放行空指针与 `DXVA_NoEncrypt` 两种，其余取值都回答不支持 [参考: ext-src/D3D11On12/src/VideoDevice.cpp:251-259]。判定是不依赖 WDK 头的纯函数 `DecoderCapsCryptoAllowed`（`src/rockchip/vcore/VideoCaps.h`），输入 16 字节的小端 GUID 与“有没有加密类型”。

### 原因行写最终结论

内容保护各入口的拒绝原因一律写 `no hardware content protection`，不写“暂缓”（`deferred`）与“未实现”（`not implemented`）。安全内存、HDCP 与 PlayReady 三项不实施，能力为零是最终回答，不是等待接入的状态，理由见[受保护内容](../README.md)的“不做的几项”一节。`SetHardwareProtection`、`SetHardwareProtectionState` 的原因行同样写这个结论（`DeviceFuncsWddm.cpp`）。

同一条原因第一次写全文，之后按调用点计数，日志不被重复行占满。

### 带受保护内容位的建资源

`CreateResource11` 拒绝 `RESTRICTED_CONTENT`、`RESTRICT_SHARED_RESOURCE_DRIVER`、`HW_PROTECTED`、`CONTAINS_HW_PROTECTED` 四位（DDI 侧的位值 `0x00000800`、`0x00001000`、`0x00010000`、`0x00040000`，见 `UavPolicy.h` 的 `ProtectedContentMiscFlags`），返回 `E_OUTOFMEMORY`。结论与返回码不变，只在被拒的位与这四位有交集时于原因行末尾加 `reason=no hardware content protection`。

依据：DDI 页对 `RESTRICTED_CONTENT` 写明“只在驱动与硬件支持内容保护时使用” [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/ne-d3d10umddi-d3d10_ddi_resource_misc_flag.md:95-97]。这四位只有支持内容保护的驱动才该收到，本驱动收到就说明调用方要求了做不到的事，原因行写出结论。

`SetHardwareProtection`、`SetHardwareProtectionState` 也只在支持硬件保护时有意义，两个入口不改变资源标志，只写一行原因（`DeviceFuncsWddm.cpp`）。

## D3D9 的资源标志与 D3D11 不同

D3D9 的两个受保护内容资源标志 `RestrictedContent` 与 `RestrictSharedAccess` 在 `D3DDDI_RESOURCEFLAGS` 里。概述页要求驱动允许建这类资源，只在内容保护启用时拒绝 `Lock` [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/content-protection-ddi.md:90-96]。本驱动不看这两位，建资源按普通资源处理，也不拒绝 `Lock`：本驱动从不启用内容保护，没有“保护启用时”这一状态。D3D11 的 `HW_PROTECTED` 等四位是“请在硬件里保护这块资源”，做不到就不能收，两个版本的语义不同。

## D3D12

D3D12 的受保护资源会话三项能力与视频内容保护四类、三类受保护资源已在 [D3D12 的受保护内容](../../../d3d12/advanced/protected/README.md)（`D12-ADV-PROT`）与 [D3D12 视频接口](../../../video/d3d12-video/ddi/README.md)（`VID-D12V-DDI`）回答“没有”；这三处不属于本模块，问答与理由分别在上述两处文档中。

## 与其他厂商的回答对比

电脑实测（NVIDIA GeForce RTX 4070 SUPER）：`GetContentProtectionCaps` 对空加密类型与 H.264 返回 `S_OK`，`Caps = 0`、`KeyExchangeTypeCount = 0`，但 `ProtectedMemorySize` 报 `12878086144`（约 12 GiB）；`CreateCryptoSession` 对 `AES128_CTR`、H.264 与硬件密钥交换返回 `0x80070057`（`E_INVALIDARG`）。

- 与它相同的是能力位与密钥交换类型个数都为 0，说明这块显卡也不声明软件能力位。
- 与它不同的是 `ProtectedMemorySize`：它报告了可保护的内存大小，本驱动报 0，因为没有可保护的显存。
- 它用 `E_INVALIDARG` 拒绝建会话，本驱动用 `D3DDDIERR_UNSUPPORTEDCRYPTO`；两者都是失败，后者把原因限定在加密类型上。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力查询返回成功、能力全 0，建对象失败 | 本驱动没有硬件内容保护；报告软件能力位会让运行时继续建会话，而会话仍然无法创建 | 报 `SOFTWARE` 位并让会话建成 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/content-protection-ddi.md:45] |
| D3D9 类型 42 清整个出参结构 | 五个字段都是出参，只写 `Caps` 会把运行时的原值交给应用 | 照 D3D9On12 只写 `Caps` | [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12Adapter.cpp:94-96] |
| D3D9 类型 43、44 返回 `E_NOTIMPL` | 本前端对不支持的能力类型统一返回这个码，且不触发调试中断 | 照 D3D9On12 返回 `E_FAIL` 并 `DebugBreak()` | [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12Adapter.cpp:112-114] |
| 十三个入口各有专门实现 | 拒绝要写出对象、字段与取值，日志才能说明被拒的是什么；通用桩只写函数名 | 保留通用未实现桩 | [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12DDIStub.cpp:337-500] |
| `CreateCryptoSession` 返回 `D3DDDIERR_UNSUPPORTEDCRYPTO` | 这一返回码表示“指定的加密类型不被解码 profile 支持”，两侧 DDI 页都列出 | 全部返回 `E_NOTIMPL`（D3D9On12 的做法） | [参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_createcryptosession.md:71]、[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d11_1ddi_createcryptosession.md:76] |
| 其余入口返回 `E_NOTIMPL` | 几个 DDI 页列出 `D3DDDIERR_NOTAVAILABLE`，意思是“驱动不支持这个功能或通道类型”；本驱动整项内容保护都不实施，不是“支持该 DDI 但这一类型不可用”，`E_NOTIMPL` 与现状一致。代价：它不在这些页列出的返回码里 | 返回 `D3DDDIERR_NOTAVAILABLE` 或 `E_FAIL`（D3D9On12 的桩返回 `E_NOTIMPL`） | [参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_encryptionblt.md:70]、[参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12DDIStub.cpp:337-500] |
| 带加密类型的解码能力在查 profile 之前判 | 没有硬件内容保护时，任何加密类型都解不了，不必再查 profile 与尺寸 | 先查 profile，再按查到的结果判 | [参考: ext-src/D3D11On12/src/VideoDevice.cpp:251-259] |
| `GUID_NULL` 视为加密类型 | 参考实现只放行空指针与 `DXVA_NoEncrypt`；`GUID_NULL` 是一个具体的加密类型取值，不是“没有” | 把 `GUID_NULL` 当作不加密 | [参考: ext-src/D3D11On12/src/VideoDevice.cpp:258-259] |
| 建资源的结论与返回码不变，只补原因 | DDI 页只允许 `RESTRICTED_CONTENT` 在驱动与硬件支持内容保护时使用；不支持时不能让资源建起来，返回码沿用建资源的 `E_OUTOFMEMORY`，应用的错误处理不变 | 改为 `E_INVALIDARG` 或 `D3DDDIERR_UNSUPPORTED` | [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/ne-d3d10umddi-d3d10_ddi_resource_misc_flag.md:95-97] |

## 与参考不同之处

| 参考的做法 | 本驱动的做法 | 理由 |
|---|---|---|
| D3D9On12 在类型 42 只写 `Caps` [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12Adapter.cpp:94-96] | 清整个结构 | 其余四个字段也是出参，不清零会把运行时的原值交给应用 |
| D3D9On12 对类型 43、44 返回 `E_FAIL` 并 `DebugBreak()` [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12Adapter.cpp:112-114] | 返回 `E_NOTIMPL` | 与 D3D9 前端对不支持能力类型的现行口径一致；`DebugBreak()` 会让调试器下的进程停下 |
| D3D9On12 的十三个入口全部返回 `E_NOTIMPL` [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12DDIStub.cpp:337-500] | 建加密会话返回 `D3DDDIERR_UNSUPPORTEDCRYPTO`，其余十二项返回 `E_NOTIMPL` | 建会话的 DDI 页把加密类型不受支持单列一个码 [参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_createcryptosession.md:71]；加密类型与解码 profile 是两个入参，这个码比 `E_NOTIMPL` 说得更具体 |
| D3D9 的 `CreateAuthenticatedChannel`、`EncryptionBlt`、`DecryptionBlt`、`StartSessionKeyRefresh`、`FinishSessionKeyRefresh`、`GetEncryptionBltKey` 六页列出 `D3DDDIERR_NOTAVAILABLE` [参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_createauthenticatedchannel.md:70]、[参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_encryptionblt.md:70]、[参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_decryptionblt.md:70]、[参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_startsessionkeyrefresh.md:69]、[参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_finishsessionkeyrefresh.md:69]、[参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_getencryptionbltkey.md:69] | 这六页对应的入口返回 `E_NOTIMPL` | 本驱动整项内容保护都不实施，不是“支持该 DDI 但这一通道类型或功能不可用”；`E_NOTIMPL` 表示整项未实现，与现状一致。代价：`E_NOTIMPL` 不在这些页列出的返回码里 |
| D3D9 的 `CreateCryptoSession` 页也列 `D3DDDIERR_NOTAVAILABLE`（加密类型 GUID 不受支持或给了 `GUID_NULL`）[参考: ext-src/ms-ddi-d3dumddi-content-protection/nc-d3dumddi-pfnd3dddi_createcryptosession.md:70] | 回同一页也列的 `D3DDDIERR_UNSUPPORTEDCRYPTO` | 本驱动没有任何可用的加密类型，两个码都能用；后者把原因限定在“这个加密类型不受这个解码 profile 支持”，与入参对应 |
| D3D11On12 的 `CreateCryptoSession` 等入口留空，由运行时回答 [参考: ext-src/D3D11On12/src/VideoDevice.cpp:95-105] | 入口保留，返回 `E_NOTIMPL` 或 `D3DDDIERR_UNSUPPORTEDCRYPTO` | 驱动要写拒绝原因；入口留空时日志里没有驱动一侧的原因行 |
| D3D11On12 的 `GetContentProtectionCaps` 在受保护资源会话可用时会置 `HARDWARE_PROTECT_UNCOMPRESSED` [参考: ext-src/D3D11On12/src/VideoDevice.cpp:513-540] | 四个字段恒为 0 | 本驱动不提供受保护资源会话（见[受保护会话与硬件保护分配](../protected-session/README.md)），没有可报告的受保护内存 |
| D3D11 的 `CreateAuthenticatedChannel` DDI 页只列 `S_OK`、`D3DDDIERR_DEVICEREMOVED`、`E_OUTOFMEMORY` [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d11_1ddi_createauthenticatedchannel.md:74] | 返回 `E_NOTIMPL` | 页上没有“不支持”或“不可用”一类的码；功能不实施时用 Win32 的未实现码，与 D3D11On12 把入口留空的效果相同（对象无法创建），同时驱动能写原因 |
