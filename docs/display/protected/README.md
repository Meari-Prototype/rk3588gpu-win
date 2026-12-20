---
id: DSP-PROT
title: 受保护内容
paths: []
---
# 受保护内容

系统查询受保护内容的能力时，驱动按能做到的范围回答：做得到的报告实际读数，做不到的写明原因后拒绝，不伪造能力。GPU 内核驱动对 OPM、受保护会话与硬件保护的回答都是“不支持”或“能力为 0”。显示器的 HDCP 能力只在管理级诊断 Escape 里按需读取。D3D 用户态驱动对内容保护的能力查询与建对象入口回答“没有”。应用与浏览器实际得到什么，由五个探针在开发板上核对。本页写四处问答怎样配合、探针各看什么与整体不做的几项，细节见下级模块。

## 系统查询什么，驱动回答什么

| 系统查询什么 | 什么时候查询 | 驱动回答什么 | 归哪个小模块 |
|---|---|---|---|
| 接口查询：`DxgkDdiQueryInterface` 要一组接口 GUID，OPM 的四个版本在里面 | 每次添加 GPU 设备 | 一律返回 `STATUS_NOT_SUPPORTED`，日志写接口名与原因 | [OPM 如实回答](opm/README.md) |
| 能力位：视频保护区（VPR）与硬件保护相关的适配器与段描述字段 | 适配器与段的查询 | 全 0；受保护会话 DDI 不挂接；受保护系统上下文写明原因后拒绝 | [受保护会话与硬件保护分配](protected-session/README.md) |
| 显示器的 HDCP 能力 | 只在管理级诊断 Escape 按需查询 | 经 DDC 只读接收端的三个状态字节并解码 | [接收端 HDCP 能力探测](hdcp-sink-probe/README.md) |
| 用户态的内容保护能力：D3D9 的 `GetCaps` 类型 42～44 与十三个内容保护入口；D3D11 的视频内容保护能力、密钥交换类型、加密会话与认证通道、带加密类型的解码能力 | 应用经 D3D9Ex 或 D3D11 查询能力、建对象时 | 能力全 0 或回答“不支持”；建认证通道与加密会话失败；其余入口失败 | [用户态内容保护能力](umd-caps/README.md) |

- 开发板实测：一次添加设备的过程中，系统共查询 21 个 GUID、22 次，全部返回 `0xc00000bb`（`STATUS_NOT_SUPPORTED`）。
- 回答 OPM 第 1 版并返回 `STATUS_NOT_SUPPORTED` 后，驱动紧接一行能力汇总，把三处现状并成一句话：`protected content: OPM not provided (no OPM certificate), HDCP not implemented, protected session DDIs not provided, no VPR and no hardware-protected allocations`（行的含义见 [OPM 如实回答](opm/README.md)）。五个探针核对的是这些说法落到应用与浏览器里的实际结果。

## 五个探针各看什么

| 探针 | 看什么 | 用法与判读 |
|---|---|---|
| `opmprobe` | 应用做 OPM 初始化得到哪个错误码 | [opmprobe 的测试](opm/testing.md) |
| `kmtprobe protsess` | 应用建受保护会话得到哪个状态码 | [受保护会话与硬件保护分配的测试](protected-session/testing.md) |
| `vdecprobe` | 应用经 D3D 运行时获得的内容保护返回码：`-d3d11caps` 的 `caps_protect` 判带加密类型的解码能力、两种驱动侧认证通道与带保护位的纹理；`-d3d9caps` 的 `d9_caps_protect` 判能力查询、两种驱动侧认证通道与加密会话 | [解码探针的测试](../../video/testing/vdecprobe/testing.md)、[本模块的测试](umd-caps/testing.md) |
| `eme-caps.html` | 浏览器对每个 key system 报告什么能力 | [EME 能力页](fallback-check/testing.md#EME%20能力页) |
| `gpudiag.ps1 hdcp` | 显示器的 HDCP 接收端报告什么 | [接收端 HDCP 能力探测的测试](hdcp-sink-probe/testing.md) |

`opmprobe` 与 `kmtprobe protsess` 的预期结果都是失败，判据是失败发生且原因可查；EME 页里只有对照项 `org.w3.clearkey` 必须成功，硬件级各项预期不可用。开发板的完整步骤与预期结果见 [回退行为验证](fallback-check/README.md)。

## 用户态的部分在哪里

内容保护在用户态有四处查询：

- D3D9 的 `GetCaps` 类型 42～44（能力、证书大小、证书）与设备函数表里的十三个入口：能力查询返回成功、能力全 0；证书入口失败；建认证通道返回 `E_NOTIMPL`，建加密会话返回 `D3DDDIERR_UNSUPPORTEDCRYPTO`；其余入口失败。
- D3D11 视频接口的内容保护能力、密钥交换类型、建加密会话与认证通道，以及作用在这两类对象上的其余入口：能力全 0，密钥交换类型越界，建对象失败。
- D3D11 带加密类型的解码能力查询：回答 `D3DWDDM2_0DDI_VIDEO_DECODER_CAP_UNSUPPORTED`；不带加密类型或带 `DXVA_NoEncrypt` 时回答不变。
- D3D11 带受保护内容杂项位的建资源请求：`CreateResource11` 拒绝，返回 `E_OUTOFMEMORY`，原因行写 `reason=no hardware content protection`。

这四处归 [用户态内容保护能力](umd-caps/README.md)（`DSP-PROT-UCAPS`），问答表与原因行见该模块的 [reference.md](umd-caps/reference.md)。D3D12 的受保护资源会话与视频内容保护已在 [D3D12 的受保护内容](../../d3d12/advanced/protected/README.md)（`D12-ADV-PROT`）与 [D3D12 视频接口](../../video/d3d12-video/ddi/README.md)（`VID-D12V-DDI`）回答，不在用户态这部分。

硬件保护是内核交给显存管理器的输出标志，内核收不到“带硬件保护建分配”这类请求（道理见 [受保护会话与硬件保护分配](protected-session/README.md)）。带保护标志的建资源请求因此由用户态驱动拒绝。

D3D9 的资源标志 `RestrictedContent` 与 `RestrictSharedAccess` 不同：概述页要求驱动允许建这类资源 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/content-protection-ddi.md:90-96]`，本驱动不看这两位，建资源按普通资源处理，也不拒绝 `Lock`：本驱动从不启用内容保护，没有“保护启用时”这一状态。

## 不做的几项

| 做不到 | 结论 | 归哪个小模块 |
|---|---|---|
| OPM 接口与证书 | 要厂商签 OPM 许可并内置驱动证书，受许可所限 | [OPM 如实回答](opm/README.md) |
| HDCP 链路加密 | 要 DCP 许可费与设备密钥，保密条款与开源冲突 | [HDCP 加密](hdcp-encryption/README.md) |
| PlayReady 硬件 DRM（SL3000） | 要 PlayReady 许可、可信执行环境与生产证书 | [PlayReady 硬件 DRM](playready-hw/README.md) |
| 安全内存与 GPU 保护模式 | 要先改固件启动 OP-TEE 并划安全内存；做了也没有能用它的已认证 DRM | [安全内存与 GPU 保护模式](secure-memory/README.md) |

以上四项不实施，因此“系统查询什么，驱动回答什么”一表的回答就是最终回答；各小模块只写自己那一处的道理。

## 下级模块

<!-- docs-tree:begin -->
- [OPM 如实回答](opm/README.md)（`DSP-PROT-OPM`）：按微软规定对 OPM 接口返回不支持，日志写明接口名与原因；探针核对应用与浏览器看到的结果。
- [受保护会话与硬件保护分配](protected-session/README.md)（`DSP-PROT-PSESS`）：不报视频保护区与硬件保护能力，不提供受保护会话 DDI；启动时写一行能力汇总，受保护系统上下文写明原因后拒绝；探针核对应用看到的结果。
- [用户态内容保护能力](umd-caps/README.md)（`DSP-PROT-UCAPS`）：D3D9 与 D3D11 报无保护能力，带加密类型的解码能力回答不支持；建加密会话与认证通道返回失败并写原因；D3D11 用户态驱动在 `CreateResource11` 中拒绝带受保护内容杂项位的资源。
- [接收端 HDCP 能力探测](hdcp-sink-probe/README.md)（`DSP-PROT-SINK`）：按需经 DDC 只读显示器 HDCP 端口的 Bksv、Bcaps 与 HDCP2Version，诊断工具显示；不写、不触发认证。
- [回退行为验证](fallback-check/README.md)（`DSP-PROT-FBACK`）：记录 Edge、Chrome 与 HLK 的 OPM 测试在不支持保护时的结果。
- [安全内存与 GPU 保护模式](secure-memory/README.md)（`DSP-PROT-SECM`）：要先改固件启动 OP-TEE 并划安全内存；做了也没有能用它的已认证 DRM。
- [HDCP 加密](hdcp-encryption/README.md)（`DSP-PROT-HDCP`）：HDMI 与 DP 的 HDCP：要 DCP 许可费与设备密钥，保密条款与开源冲突。
- [PlayReady 硬件 DRM](playready-hw/README.md)（`DSP-PROT-PLAYR`）：SL3000 要 PlayReady 许可、可信执行环境与生产证书。
- [模拟输出复制保护](analog/README.md)（`DSP-PROT-ANLG`）：SetTargetAnalogCopyProtection：没有模拟视频输出。
<!-- docs-tree:end -->
