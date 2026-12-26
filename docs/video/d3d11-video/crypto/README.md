---
id: VID-D11V-CRYPT
title: 加密会话与认证通道
paths:
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCrypto.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp
---
# 加密会话与认证通道

视频接口报告这个设备不保护内容：能力查询回零，建加密会话与认证通道失败，作用在这两类对象上的入口也失败。本驱动没有硬件内容保护，这里给出的是最终回答，运行时据此走不保护的解码与播放路径。

- 文档状态：现状。实现见前端 `VideoCrypto.cpp`，五个版本的函数表里加密与认证通道的槽位都接到这份实现（11.1 的加密段、2.0 新增的三项、2.4 换了签名的密钥交换与其后追加的 MT 项）。

## 现在报什么

- `GetContentProtectionCaps`：返回 `S_OK`，能力结构四个字段全 0——`Caps`、`KeyExchangeTypeCount`、`BlockAlignmentSize`、`ProtectedMemorySize`，即不声明任何受保护能力。原因行写 `no hardware content protection`。
- `GetCryptoKeyExchangeType`：密钥交换类型数量报 0，任何下标都越界，返回 `E_INVALIDARG`，不写出 `pKeyExchangeType`；原因行写下标越界与 `KeyExchangeTypeCount=0`。
- `CreateCryptoSession`：返回 `D3DDDIERR_UNSUPPORTEDCRYPTO`（`0x8876087E`），日志写加密类型与原因。D3D11 的 DDI 页把这个码写成“指定的加密类型不被解码 profile 支持”。
- `CreateAuthenticatedChannel`：返回 `E_NOTIMPL`，日志写通道类型与原因。DDI 页没有“不支持”一类的码。
- `CalcPrivateCryptoSessionSize`、`CalcPrivateAuthenticatedChannelSize`：回一个指针宽的最小大小。创建入口永不成功，这块私有区不会被用到。
- 作用在无法创建的对象上的其余入口（协商与刷新会话密钥、加解密拷贝、取证书、会话取句柄、取捕获句柄、认证通道的协商与查询与配置、以及 2.0 的新硬件密钥数据、会话状态、私有数据大小）：只写原因、不调运行时的错误回调（错误回调为空也能运行），`HRESULT` 入口返回 `E_NOTIMPL`，带出参的把出参清零后返回，不向运行时交它不认的错误码。
- 带加密类型的解码能力查询：`QueryVideoCapabilities` 的 `QUERY_DECODER_CAPS` 在 `pCryptoType` 不为空且不等于 `DXVA_NoEncrypt` 时回答 `D3DWDDM2_0DDI_VIDEO_DECODER_CAP_UNSUPPORTED`；`pCryptoType` 为空或等于 `DXVA_NoEncrypt` 时与不加密路径相同。
- 带受保护内容杂项位（`RESTRICTED_CONTENT`、`RESTRICT_SHARED_RESOURCE_DRIVER`、`HW_PROTECTED`、`CONTAINS_HW_PROTECTED`）的建资源请求：`CreateResource11` 拒绝，返回 `E_OUTOFMEMORY`，原因行末尾写 `reason=no hardware content protection`。

每个拒绝按入口名写原因，同一原因第一次全写、之后按调用点采样计数。

完整的回答表、返回码与原因行原文，以及 D3D9 一侧的同类回答，见[用户态内容保护能力](../../../display/protected/umd-caps/reference.md)。两个硬件保护开关的原因行见 `DeviceFuncsWddm.cpp`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->
