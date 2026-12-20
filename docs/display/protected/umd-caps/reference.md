# 用户态内容保护能力的参考

本文件写三个版本逐项的回答、返回码、出参处理与日志行原文。设计理由见 [design.md](design.md)，职责与边界见 [README.md](README.md)。

## D3D9 的能力类型

`GetCaps` 按 `D3DDDIARG_GETCAPS.Type` 分派，类型 42～44 的取值与结构见 [SDK: um/d3dumddi.h:2130-2132]。

| 类型 | 条件 | 出参 | 返回码 | 原因行（`WARNING: d3d9ddi: ` 之后的部分） |
|---|---|---|---|---|
| 42 `GETCONTENTPROTECTIONCAPS` | `pData` 非空且 `DataSize` 不小于本档结构大小 | 前本档 `sizeof` 字节清零 | `S_OK` | `GetCaps: type=42 (GETCONTENTPROTECTIONCAPS) answered no content protection: Caps=0 KeyExchangeType=GUID_NULL BufferAlignmentStart=0 BlockAlignmentSize=0 ProtectedMemorySize=0 crypto=<GUID> profile=<GUID> size=<DataSize>` |
| 42 | `pData` 为空 | 不写 | `E_INVALIDARG` | `GetCaps: type=42 (GETCONTENTPROTECTIONCAPS) REJECT pData is NULL size=<DataSize> want <本档大小> crypto=<GUID> profile=<GUID> -> E_INVALIDARG` |
| 42 | `DataSize` 小于本档结构大小 | 不写 | `E_INVALIDARG` | `GetCaps: type=42 (GETCONTENTPROTECTIONCAPS) REJECT DataSize=<DataSize> want <本档大小> crypto=<GUID> profile=<GUID> -> E_INVALIDARG` |
| 43 `GETCERTIFICATESIZE` | 任意 | `pData` 非空且 `DataSize` 不小于 4 时写 0 | `E_NOTIMPL` | `GetCaps: type=43 (GETCERTIFICATESIZE) REJECT no certificate: no content protection <证书字段> size=<DataSize> -> E_NOTIMPL` |
| 44 `GETCERTIFICATE` | 任意 | 不写 | `E_NOTIMPL` | `GetCaps: type=44 (GETCERTIFICATE) REJECT no certificate: no content protection <证书字段> size=<DataSize> -> E_NOTIMPL` |

- 类型 42 的入参是 `DDICONTENTPROTECTIONCAPS`（两个 GUID，两档都是 32 字节 [SDK: um/d3dumddi.h:2610-2614]）；`pInfo` 为空时两个 GUID 记全 0 的串，不拒绝。
- 类型 43、44 的入参是 `DDICERTIFICATEINFO`（证书类型、通道类型与加密会话类型 [SDK: um/d3dumddi.h:2625-2630]）；`pInfo` 为空时 `<证书字段>` 写 `cert-type=none channel=none crypto=none`，否则写 `cert-type=<名字>(<值>) channel=<名字>(<值>) crypto=<GUID>`。
- 类型 42 的回答、出参为空、出参太小三个分支各有一个计数，同一个分支只写第一次；类型 43、44 各一个计数，只写第一次。
- 代码位置：`D3D9Crypto.cpp` 的 `D3D9ContentProtectionCapsQuery`、`D3D9CertificateSizeQuery`、`D3D9CertificateQuery`；分派在 `D3D9Adapter.cpp` 的 `D3D9GetCaps`。

### 类型 42 的结构大小

| 编译档 | `sizeof(D3DCONTENTPROTECTIONCAPS)` | `ProtectedMemorySize` 偏移 |
|---|---|---|
| 64 位 | 40 | 32 |
| 32 位 | 36 | 28 |

字段依次是 `Caps`（4 字节）、`KeyExchangeType`（16 字节）、`BufferAlignmentStart`（4 字节）、`BlockAlignmentSize`（4 字节）、`ProtectedMemorySize`（8 字节） [SDK: shared/d3d9caps.h:93-100]。64 位档把 8 字节字段对齐到 8，32 位档对齐到 4。大小与偏移在 `D3D9Crypto.cpp` 用 `static_assert` 对 SDK 头核对，x64、ARM64 与 x86 的构建都通过。

## D3D9 的十三个入口

| 入口 | 条件 | 出参 | 返回码 | 原因行（`WARNING: d3d9ddi: ` 之后的部分） |
|---|---|---|---|---|
| `CreateAuthenticatedChannel` | 参数非空 | `hChannel = NULL` | `E_NOTIMPL` | `CreateAuthenticatedChannel REJECT channel=<名字>(<值>): no hardware content protection -> E_NOTIMPL` |
| `CreateCryptoSession` | 参数非空 | `hCryptoSession = NULL` | `D3DDDIERR_UNSUPPORTEDCRYPTO`（`0x8876087E`） | `CreateCryptoSession REJECT crypto=<GUID> profile=<GUID>: no hardware content protection -> 0x8876087e` |
| `AuthenticatedChannelKeyExchange` | 参数非空 | 不写 | `E_NOTIMPL` | `AuthenticatedChannelKeyExchange REJECT no crypto session or authenticated channel exists` |
| `QueryAuthenticatedChannel` | 参数非空 | `pOutputData` 与大小都有效时清零 | `E_NOTIMPL` | `QueryAuthenticatedChannel REJECT no crypto session or authenticated channel exists` |
| `ConfigureAuthenticatedChannel` | 参数非空 | 不写 | `E_NOTIMPL` | `ConfigureAuthenticatedChannel REJECT no crypto session or authenticated channel exists` |
| `DestroyAuthenticatedChannel` | 参数非空 | 不写 | `E_NOTIMPL` | `DestroyAuthenticatedChannel REJECT no crypto session or authenticated channel exists` |
| `CryptoSessionKeyExchange` | 参数非空 | 不写 | `E_NOTIMPL` | `CryptoSessionKeyExchange REJECT no crypto session or authenticated channel exists` |
| `DestroyCryptoSession` | 参数非空 | 不写 | `E_NOTIMPL` | `DestroyCryptoSession REJECT no crypto session or authenticated channel exists` |
| `EncryptionBlt` | 参数非空 | 不写 | `E_NOTIMPL` | `EncryptionBlt REJECT no crypto session or authenticated channel exists` |
| `StartSessionKeyRefresh` | 参数非空 | 随机数缓冲与大小都有效时清零 | `E_NOTIMPL` | `StartSessionKeyRefresh REJECT no crypto session or authenticated channel exists` |
| `FinishSessionKeyRefresh` | 参数非空 | 不写 | `E_NOTIMPL` | `FinishSessionKeyRefresh REJECT no crypto session or authenticated channel exists` |
| `GetEncryptionBltKey` | 参数非空 | 密钥缓冲与大小都有效时清零 | `E_NOTIMPL` | `GetEncryptionBltKey REJECT no crypto session or authenticated channel exists` |
| `DecryptionBlt` | 参数非空 | 不写 | `E_NOTIMPL` | `DecryptionBlt REJECT no crypto session or authenticated channel exists` |
| 十三个入口 | 参数为空 | 不写 | `E_INVALIDARG` | `<入口名> REJECT data is NULL -> E_INVALIDARG` |

- 通道类型的名字：2 写 `DRIVER_SOFTWARE`，3 写 `DRIVER_HARDWARE`，其余写 `unknown`（[SDK: um/d3dumddi.h:1885-1895]）。应用侧的 1（`D3DAUTHENTICATEDCHANNEL_D3D9`）由运行时自己实现，不进驱动 [SDK: shared/d3d9types.h:2072-2077]。
- 证书类型的名字：1 写 `AUTHENTICATED_CHANNEL`，2 写 `CRYPTOSESSION`，其余写 `unknown`（[SDK: um/d3dumddi.h:2619-2623]）。
- 十三个入口各有入参为空与主原因两个计数，同一原因只写第一次。
- 能力全 0 时，D3D9 运行时自己拒绝建 `DRIVER_SOFTWARE`、`DRIVER_HARDWARE` 两类认证通道与加密会话，调用不进驱动：应用侧得 `0x8876086c`（`D3DERR_INVALIDCALL`），驱动日志里没有这两个入口的行，只有类型 42 的一行（开发板实测，ARM64 与 x86 相同）。上表这些入口的原因行只在运行时把调用交给驱动时出现。
- 代码位置：`D3D9Crypto.cpp` 的 `D3D9CreateAuthenticatedChannel`、`D3D9CreateCryptoSession` 与其余入口；判定与名字在 `D3D9Crypto.h`；装表在 `D3D9State.cpp`，处置在 `D3D9FuncTable.h`。

## D3D11 的能力与建对象

| 入口 | 条件 | 回答或出参 | 返回码 | 原因行 |
|---|---|---|---|---|
| `GetContentProtectionCaps` | `pCaps` 非空 | 四个字段全 0 | `S_OK` | `video: GetContentProtectionCaps report no content protection (no hardware content protection; caps=0 key-exchange-type-count=0 protected-memory-size=0) crypto=<GUID> profile=<GUID>` |
| `GetContentProtectionCaps` | `pCaps` 为空 | 不写 | `E_INVALIDARG` | `video: GetContentProtectionCaps REJECT field=pCaps value=NULL` |
| `GetCryptoKeyExchangeType` | `pKeyExchangeType` 为空 | 不写 | `E_INVALIDARG` | `video: GetCryptoKeyExchangeType REJECT field=pKeyExchangeType value=NULL` |
| `GetCryptoKeyExchangeType` | `pKeyExchangeType` 非空 | 不写 | `E_INVALIDARG` | `video: GetCryptoKeyExchangeType REJECT index=<n> out-of-range (KeyExchangeTypeCount=0) crypto=<GUID> profile=<GUID>` |
| `CalcPrivateCryptoSessionSize` | 任意 | 回一个指针宽 | 返回值即大小 | `video: CalcPrivateCryptoSessionSize minimum <指针宽> (CreateCryptoSession never succeeds)` |
| `CreateCryptoSession` | 任意 | 不建会话 | `D3DDDIERR_UNSUPPORTEDCRYPTO`（`0x8876087E`） | `video: CreateCryptoSession REJECT D3DDDIERR_UNSUPPORTEDCRYPTO crypto-type=<GUID>: no hardware content protection` |
| `CalcPrivateAuthenticatedChannelSize` | 任意 | 回一个指针宽 | 返回值即大小 | `video: CalcPrivateAuthenticatedChannelSize minimum <指针宽> (CreateAuthenticatedChannel never succeeds)` |
| `CreateAuthenticatedChannel` | 任意 | 不建通道 | `E_NOTIMPL` | `video: CreateAuthenticatedChannel REJECT channel-type=<n>: no hardware content protection` |

- 能力结构是 `D3D11_1DDI_VIDEO_CONTENT_PROTECTION_CAPS`，四个字段为 `Caps`、`KeyExchangeTypeCount`、`BlockAlignmentSize`、`ProtectedMemorySize` [SDK: um/d3d10umddi.h:3345-3373]。本驱动四个都为 0，不报软件能力位。
- 通道类型是 DDI 枚举，只有 2（`DRIVER_SOFTWARE`）与 3（`DRIVER_HARDWARE`）两个值 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/ne-d3d10umddi-d3d11_1ddi_authenticated_channel_type.md:52-58]。应用侧的 1（`D3D11_AUTHENTICATED_CHANNEL_D3D11`）由运行时自己实现 [SDK: um/d3d11.h:11046-11051]。
- 能力全 0 时，D3D11 运行时自己拒绝 `CheckCryptoKeyExchange`、`DRIVER_SOFTWARE` 与 `DRIVER_HARDWARE` 两类认证通道，以及带 `D3D11_RESOURCE_MISC_HW_PROTECTED` 的纹理，调用不进驱动：应用侧得 `0x80070057`（`E_INVALIDARG`），驱动日志里没有 `CreateAuthenticatedChannel`、`CreateResource11` 的 `REJECT` 行，只有 `GetContentProtectionCaps` 与解码能力查询的行（开发板实测，ARM64 与 x86 相同）。
- 代码位置：`VideoCrypto.cpp` 的 `VideoCryptoGetContentProtectionCaps`、`VideoCryptoGetCryptoKeyExchangeType`、`VideoCryptoCreateCryptoSession`、`VideoCryptoCreateAuthenticatedChannel` 与两个 `CalcPrivate*Size`。

## D3D11 作用在无法创建的对象上的入口

这些入口不读句柄内容，只写一行原因并失败。`HRESULT` 入口返回 `E_NOTIMPL`，`VOID` 的入口只写原因；带出参的在指针有效时清零。

| 入口 | 返回 | 出参 |
|---|---|---|
| `DestroyCryptoSession` | `VOID` | — |
| `CryptoSessionGetHandle` | `E_NOTIMPL` | `pHandle = NULL` |
| `NegotiateCryptoSessionKeyExchange` | `E_NOTIMPL` | — |
| `NegotiateCryptoSessionKeyExchange`（2.4 签名） | `E_NOTIMPL` | — |
| `NegotiateCryptoSessionKeyExchangeMT` | `E_NOTIMPL` | — |
| `EncryptionBlt` | `VOID` | — |
| `DecryptionBlt` | `VOID` | — |
| `StartSessionKeyRefresh` | `VOID` | — |
| `FinishSessionKeyRefresh` | `VOID` | — |
| `GetEncryptionBltKey` | `VOID` | — |
| `GetCertificateSize` | `VOID` | `pCertificateSize = 0` |
| `GetCertificate` | `VOID` | — |
| `GetDataForNewHardwareKey` | `E_NOTIMPL` | `pPrivateOutputData = 0` |
| `CheckCryptoSessionStatus` | `VOID` | `pStatus = D3DWDDM2_0DDI_CRYPTO_SESSION_STATUS_OK` |
| `GetCryptoSessionPrivateDataSize` | `VOID` | 两个大小都写 0 |
| `GetCaptureHandle` | `VOID` | 分配句柄、偏移与大小都写 0 |
| `DestroyAuthenticatedChannel` | `VOID` | — |
| `NegotiateAuthenticatedChannelKeyExchange` | `E_NOTIMPL` | — |
| `QueryAuthenticatedChannel` | `E_NOTIMPL` | — |
| `ConfigureAuthenticatedChannel` | `E_NOTIMPL` | — |

- 原因行：`video: <入口名> REJECT no crypto session or authenticated channel exists (no hardware content protection)`。入口名是 DDI 名，2.4 签名那一项写作 `NegotiateCryptoSessionKeyExchange (2.4)`。
- 两个能力入口的出参指针为空时另写一行 `video: <入口名> REJECT field=<字段名> value=NULL` 并返回 `E_INVALIDARG`；其余入口的出参为空时只跳过写，仍按上表返回。
- 每个入口一个计数，只写第一次。
- 代码位置：`VideoCrypto.cpp` 内与上表同名的各函数（`VideoCryptoDestroyCryptoSession` 一类）。

## D3D11 的带加密类型解码能力与建资源

| 查询 | 条件 | 回答 | 返回码或失败方式 | 原因行 |
|---|---|---|---|---|
| `QueryVideoCapabilities` 的 `D3DWDDM2_0DDI_VIDEO_CAPABILITY_QUERY_DECODER_CAPS` | `pCryptoType` 不为空且 16 字节不等于 `DXVA_NoEncrypt` | `Caps` 只置 `D3DWDDM2_0DDI_VIDEO_DECODER_CAP_UNSUPPORTED`（DDI 侧 `0x08`），不再按 profile 与尺寸算 | 该 DDI 返回 `VOID`，结果写在 `Caps` | `video: QueryVideoCapabilities DECODER_CAPS profile=<GUID> crypto=<GUID> answer=UNSUPPORTED: no hardware content protection` |
| 同上 | `pCryptoType` 为空或等于 `DXVA_NoEncrypt` | 与不加密路径相同 | — | 不写这条原因行 |
| `CreateResource11` | 被拒的杂项位与受保护内容四位有交集 | 不建资源 | `E_OUTOFMEMORY`（`0x8007000E`） | `CreateResource11 #<n>: REJECT MiscFlags=0x<值> (unsupported bits 0x<值>) ByteStride=<n> dim=<n> bind=0x<值> hResource=<指针> reason=no hardware content protection` |
| `SetHardwareProtection` | 任意 | 不改变资源标志 | `VOID` | `SetHardwareProtection #<n>: REJECT object=<指针> field=Protected value=<0\|1>: no hardware content protection` |
| `SetHardwareProtectionState` | 任意 | 不改变资源标志 | `VOID` | `SetHardwareProtectionState #<n>: REJECT object=<指针> field=HwProtectionEnable value=<0\|1>: no hardware content protection` |

- 受保护内容的四个 DDI 杂项位是 `RESTRICTED_CONTENT`（`0x00000800`）、`RESTRICT_SHARED_RESOURCE_DRIVER`（`0x00001000`）、`HW_PROTECTED`（`0x00010000`）、`CONTAINS_HW_PROTECTED`（`0x00040000`），见 `UavPolicy.h` 的 `ProtectedContentMiscFlags`。应用侧的 `D3D11_RESOURCE_MISC_HW_PROTECTED` 是 `0x80000` [SDK: um/d3d11.h:1266]；运行时把它转成 DDI 的位值，两者不是同一个数 [推断]。
- 解码能力的判定是纯函数 `DecoderCapsCryptoAllowed`（`src/rockchip/vcore/VideoCaps.h`）。`DXVA_NoEncrypt` 的 16 字节取自 [SDK: um/dxva.h:129]。
- DDI 的“不支持”位是 `0x08`（[SDK: um/d3d10umddi.h:4129-4132]），应用侧的 `D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED` 是 `0x10`（[SDK: um/d3d11_1.h:2734]）；探针在应用侧读到的这一位由运行时从 DDI 的位转来 [推断]。
- 代码位置：解码能力在 `VideoCaps.cpp` 的 `VideoCapsQueryVideoCapabilities`，纯判定在 `VideoCaps.h` 的 `DecoderCapsCryptoAllowed`；建资源在 `Resource.cpp` 的 `CreateResource11`，四位在 `UavPolicy.h` 的 `ProtectedContentMiscFlags`；两个开关在 `DeviceFuncsWddm.cpp` 的 `SetHardwareProtectionWddm2_0`、`SetHardwareProtectionStateWddm2_0`。
- 解码能力的原因行按加密类型每个取值第一次写，其余合并计数；建资源与两个硬件保护开关各一个计数。建资源的前 8 次全写、之后每 256 次一行；两个开关按 `d3d10umd_log_slot` 的 3/1024/60 口径。

## D3D12

D3D12 的受保护资源会话三项能力、视频内容保护四类与三类受保护资源都回答“没有”，这些回答不属于本模块；问答与返回码见 [D3D12 的受保护内容](../../../d3d12/advanced/protected/README.md)（`D12-ADV-PROT`）与 [D3D12 视频接口](../../../video/d3d12-video/ddi/README.md)（`VID-D12V-DDI`）。

## 日志行

| 版本 | 前缀与级别 | 限频 |
|---|---|---|
| D3D9 | 关键行 `WARNING: d3d9ddi: <行>`；详细开关打开时另写一行 `d3d9ddi: <行>` | 每个原因一个计数，只写第一次 |
| D3D11 视频接口 | 行首 `video: `，`DebugPrintf` 的关键行，缺省就写 | `d3d10umd_log_slot`：前 3 次全写，之后缺省每 1024 次一行，详细开关打开时每 60 次一行 |
| D3D11 硬件保护开关 | 入口名开头加 `#<n>:`，`<n>` 是计数 | `d3d10umd_log_slot`：前 3 次全写，之后缺省每 1024 次一行，详细开关打开时每 60 次一行 |
| D3D11 建资源 | `CreateResource11 #<n>:`，`<n>` 是计数 | `SharedLogSlot`：前 8 次全写，之后每 256 次一行 |

GUID 一律写成 `{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}`；入参为空时写 `{00000000-0000-0000-0000-000000000000}`。`crypto`、`profile`、`crypto-type` 三个字段用的都是这个写法。
