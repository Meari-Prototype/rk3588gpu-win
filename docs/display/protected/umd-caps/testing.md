# 用户态内容保护能力的测试

本文件写回答的单元测试、两项探针的判据、开发板步骤与验证记录。回答与原因行见 [reference.md](reference.md)，职责与边界见 [README.md](README.md)。

## 单元测试

五个主机单测，都在 x64 的 meson 构建目录（`-D3d12` 档，`build-tests=true`）里编译与直接运行，退出码非 0 即失败：

| 单测（可执行文件名） | 套件 | 覆盖什么 | 末行 |
|---|---|---|---|
| `d3d10umd_d3d9_crypto_test` | `panfrost`、`d3d10umd`、`d3d10umd-d3d9` | 类型 42 的 `DataSize` 核对（0、39 拒绝，40、48 通过）与清零（48 字节缓冲的后 8 字节保持输入值）、两档结构大小与偏移、类型 43 的写 0 判定、GUID 成串、通道与证书类型名字、十三个入口的原因串（名字唯一、不含 `deferred` 与 `not implemented`） | `D3D9Crypto_test: all passed (411 checks)` |
| `d3d10umd_d3d9_functable_test` | `panfrost`、`d3d10umd`、`d3d10umd-d3d9` | 十三个内容保护入口的处置为“有实现”，未实现桩的个数按改后的表核对 | `d3d9functable_test: PASS (140 table entries, 10 notimpl)` |
| `d3d10umd_d3d9_caps_test` | `panfrost`、`d3d10umd`、`d3d10umd-d3d9` | 视频类能力（类型 14～41）与其它类型的回答不变 | `D3D9Caps_test: all passed` |
| `d3d10umd_video_caps_test` | `rkvcore` | 解码能力按加密类型判定：没有加密类型与 `DXVA_NoEncrypt` 放行；`GUID_NULL`、`AES128_CTR`、`HW_PROTECTION` 与改了一个字节的 `DXVA_NoEncrypt` 拒绝；放行时 profile 的回答与改前相同 | `d3d10umd_video_caps: all checks passed` |
| `d3d10umd_uav_policy_test` | `panfrost`、`d3d10umd`、`d3d10umd-d3d11` | `ProtectedContentMiscFlags()` 等于 `0x00051800`，四位都在拒绝的位里 | `UavPolicy_test: all passed` |

可执行文件在构建目录的 `src\gallium\frontends\d3d10umd\hosttest\`（前三个、第五个，登记在 mesa 的 `src/gallium/frontends/d3d10umd/hosttest/meson.build`）与 `src\rockchip\vcore\`（第四个）。按套件运行用 `meson test -C <构建目录> --suite d3d10umd-d3d9` 与 `--suite rkvcore`。

单测的输入除自行设想的值外，还按 SDK 头把“未定”一类的取值各输入一遍：GUID 输入 `GUID_NULL`、`DXVA_NoEncrypt`、`D3D11_CRYPTO_TYPE_AES128_CTR`（与 `D3DCRYPTOTYPE_AES128_CTR` 同值）与 `D3D11_KEY_EXCHANGE_HW_PROTECTION`，另加“没有加密类型”（空指针）；通道类型输入 0、1、2、3、4；证书类型输入 0、1、2、3。

## 探针两项

两项都在 `vdecprobe` 里，只判读返回值，不建可见窗口、不绘制内容，符合[测试画面的防闪烁规则](../../../testing/display-safety.md)。完整的用法、项名与输出行见[解码探针的测试](../../../video/testing/vdecprobe/testing.md)。

### `-d3d11caps` 的 `caps_protect`

`-d3d11caps` 共十六项，`caps_protect` 排在 `caps_crypto` 之后。依次做五步：

1. `ID3D11VideoDevice::CheckCryptoKeyExchange(AES128_CTR, H.264, 0, &kx)`：期望失败。
2. `ID3D11VideoDevice::CreateAuthenticatedChannel(DRIVER_SOFTWARE)` 与 `DRIVER_HARDWARE` 各一次：期望失败且接口指针为空。
3. `CreateAuthenticatedChannel(D3D11)`：只记录。这一型由运行时自己实现，不进驱动 [SDK: um/d3d11.h:11046-11051]。
4. `ID3D11VideoDevice1::GetVideoDecoderCaps(H.264, 1920, 1080, 30/1, 0, &AES128_CTR, &caps)`：期望 `caps` 含 `D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED`；同一调用把加密类型换成空指针，期望不含这一位。取不到 `ID3D11VideoDevice1` 或设备没报 H.264 时这一步记一行 `INFO` 并跳过。
5. 建 64×64、`B8G8R8A8_UNORM`、`DEFAULT`、`BIND_SHADER_RESOURCE` 的纹理，带 `D3D11_RESOURCE_MISC_HW_PROTECTED` 时期望失败，不带时期望成功。

1、2、4、5 全符合为 `PASS`，不符时说明写第一个不符的步骤。`-anyadapter` 下不符记 `SKIP`，说明行尾写 `this expectation holds for this driver only`。

`INFO` 行的开头与读数：

```
INFO caps_protect: CheckCryptoKeyExchange crypto=AES128_CTR profile=H.264 index=0 hr=0x<…> key-exchange={…} (want failure)
INFO caps_protect: CreateAuthenticatedChannel DRIVER_SOFTWARE(2) hr=0x<…> channel=<指针> (want failure)
INFO caps_protect: CreateAuthenticatedChannel DRIVER_HARDWARE(3) hr=0x<…> channel=<指针> (want failure)
INFO caps_protect: CreateAuthenticatedChannel D3D11(1) hr=0x<…> channel=<指针> (recorded only: the runtime implements this type)
INFO caps_protect: GetVideoDecoderCaps H.264 1920x1080 30/1 bitrate=0 crypto=AES128_CTR hr=0x<…> caps=0x<…> UNSUPPORTED=1 (want 1)
INFO caps_protect: GetVideoDecoderCaps H.264 1920x1080 30/1 bitrate=0 crypto=NULL hr=0x<…> caps=0x<…> UNSUPPORTED=0 (want 0)
INFO caps_protect: CreateTexture2D 64x64 BGRA HW_PROTECTED hr=0x<…> texture=<指针> (want failure)
INFO caps_protect: CreateTexture2D 64x64 BGRA no misc flag hr=0x<…> texture=<指针> (want success)
```

### `-d3d9caps` 的 `d9_caps_protect`

`-d3d9caps` 共六项，`d9_caps_protect` 排最后。从 D3D9Ex 设备取 `IDirect3DDevice9Video`（`IID_IDirect3DDevice9Video` 是 `{26DC4561-A1EE-4AE7-96DA-118A36C0EC95}` [SDK: shared/d3d9.h:153]），取不到时判 `FAIL` 并写 `hr`，然后依次做四步：

1. `GetContentProtectionCaps(&D3DCRYPTOTYPE_AES128_CTR, &DXVA2_ModeH264_E, &caps)`：期望 `S_OK`，`Caps`、`BufferAlignmentStart`、`BlockAlignmentSize`、`ProtectedMemorySize` 全 0，`KeyExchangeType` 为 `GUID_NULL`。调用前把结构填成 `0xFF`，驱动不清结构时读得出来。
2. `CreateAuthenticatedChannel(DRIVER_SOFTWARE)` 与 `DRIVER_HARDWARE`：期望失败且接口指针为空。
3. `CreateAuthenticatedChannel(D3D9)`：只记录。这一型由运行时自己实现 [SDK: shared/d3d9types.h:2072-2077]。
4. `CreateCryptoSession(AES128_CTR, H.264, …)`：期望失败且接口指针为空。

四步全符合为 `PASS`，不符时说明写第一个不符的步骤；用 `-adapter` 选到别家显卡时记 `SKIP`，说明行尾写 `this expectation holds for this driver only`。

```
INFO d9_caps_protect: GetContentProtectionCaps crypto=AES128_CTR profile=H.264 hr=0x<…> Caps=0x0 KeyExchangeType={…} BufferAlignmentStart=0 BlockAlignmentSize=0 ProtectedMemorySize=0 (want all zero and GUID_NULL)
INFO d9_caps_protect: CreateAuthenticatedChannel DRIVER_SOFTWARE(2) hr=0x<…> channel=<指针> handle=<指针> (want failure)
INFO d9_caps_protect: CreateAuthenticatedChannel DRIVER_HARDWARE(3) hr=0x<…> channel=<指针> handle=<指针> (want failure)
INFO d9_caps_protect: CreateAuthenticatedChannel D3D9(1) hr=0x<…> channel=<指针> handle=<指针> (recorded only: the runtime implements this type)
INFO d9_caps_protect: CreateCryptoSession crypto=AES128_CTR profile=H.264 hr=0x<…> session=<指针> handle=<指针> (want failure)
```

## 开发板判据

1. 运行 ARM64 的 `vdecprobe.exe -d3d11caps`，不带 `-anyadapter`。结果：`TEST caps_crypto PASS` 与 `TEST caps_protect PASS`；`caps_protect` 的八行 `INFO`（五步，其中第 2、4、5 步各两行）原样记入下面的验证记录，包括每个 `hr` 与读数。其余各项与上一次板上结果相同时不另判。第 4 步要设备报出 H.264 解码 profile：适配器键的 `VideoDecodeH264` 没有设为 `1` 时，这一步只记一行 `INFO` 并跳过（开关见 [D3D11 视频能力的说明](../../../video/d3d11-video/caps/reference.md)），运行前先打开这个开关并重启 GPU 设备，测完复原。
2. 运行 ARM64 的 `vdecprobe.exe -d3d9caps`。结果：`TEST d9_caps_protect PASS`，五行 `INFO` 原样记入验证记录。这一步要在控制台用户的会话 1 里运行（与第 5 步的 Edge 一样经 `x8-run1.ps1` 启动）：从 ssh 登录的会话 0 直接运行时，`Direct3DCreate9Ex` 回 `0x8876086a`（`D3DERR_NOTAVAILABLE`），D3D9 各项记 `SKIP`。
3. 运行 x86 的 `vdecprobe.exe`，把第 1、2 步各运行一次。结果：`TEST caps_protect PASS` 与 `TEST d9_caps_protect PASS`，`INFO` 行照第 1、2 步记录。32 位进程加载 x86 的 D3D 用户态驱动。
4. 取第 1～3 步探针进程的 `d3d10umd-<pid>.log`。结果：有本模块的原因行：D3D9 一侧是 `GetCaps: type=42 (GETCONTENTPROTECTIONCAPS) answered no content protection: …`；D3D11 一侧是 `video: GetContentProtectionCaps report no content protection (no hardware content protection; …)`，设备报出 H.264 时另有 `video: QueryVideoCapabilities DECODER_CAPS … answer=UNSUPPORTED: no hardware content protection`。能力全 0 时，认证通道（软件、硬件两类）、加密会话、密钥交换与带 `HW_PROTECTED` 的纹理都由 D3D9 与 D3D11 运行时直接拒绝，调用不进驱动（开发板实测：D3D9 回 `0x8876086c`，D3D11 回 `0x80070057`，日志里没有这几类调用的行），所以 `CreateCryptoSession REJECT`、`CreateAuthenticatedChannel REJECT` 一类的行不出现，不作判据；没有 `GetCaps: unsupported type=42`、`unsupported type=43`、`unsupported type=44`；内容保护的原因行里没有 `deferred` 与 `not implemented`。
5. EME 页只运行 Edge 一遍（步骤见[回退行为验证的测试](../fallback-check/testing.md)）。结果：与上一次验证记录相比，`org.w3.clearkey` 仍 `access=ok`；`com.microsoft.playready.recommendation` 的 `3000` 与 `com.microsoft.playready.hardware` 仍不可用；`EME RESULT` 一行原样记录，与上一次不同的计数逐项写出。带加密类型的解码能力可能被浏览器的硬件 DRM 探测查询到，这一步看它对退回行为的影响。

## 验证记录

| 日期 | 驱动包 | 探针与 `INFO` 读数 | 结论 |
|---|---|---|---|
| 2026-12-03 | 30.0.1203.1536（D3D 用户态驱动与 30.0.1203.1332 相同） | ARM64 与 x86 各跑 `-d3d11caps`（打开 `VideoDecodeH264` 后）与 `-d3d9caps`（会话 1），读数见表下；两个架构除指针宽度外相同 | 第 1～5 步满足。D3D11 两个架构 `RESULT pass=17 fail=0`；D3D9 两个架构 `d9_caps_protect PASS`。原因行有 D3D9 的类型 42 一行与 D3D11 的两类行，没有 `unsupported type=42/43/44`，没有 `deferred`。EME：`org.w3.clearkey` 仍 `access=ok`，`playready.recommendation` 的 `3000` 与 `playready.hardware` 仍是 `NotSupportedError`，`EME RESULT configs=9 access_ok=6 keys_ok=6 usable=4 restricted=20 errors=3`，没有 GPU 进程崩溃 |

上表这一次的 ARM64 读数（`vdecprobe` 原样输出）：

```
INFO  caps_protect: CheckCryptoKeyExchange crypto=AES128_CTR profile=H.264 index=0 hr=0x80070057 key-exchange={0x00000000-0000-0000-...} (want failure)
INFO  caps_protect: CreateAuthenticatedChannel DRIVER_SOFTWARE(2) hr=0x80070057 channel=0000000000000000 (want failure)
INFO  caps_protect: CreateAuthenticatedChannel DRIVER_HARDWARE(3) hr=0x80070057 channel=0000000000000000 (want failure)
INFO  caps_protect: CreateAuthenticatedChannel D3D11(1) hr=0x00000000 channel=<指针> (recorded only: the runtime implements this type)
INFO  caps_protect: GetVideoDecoderCaps H.264 1920x1080 30/1 bitrate=0 crypto=AES128_CTR hr=0x00000000 caps=0x10 UNSUPPORTED=1 (want 1)
INFO  caps_protect: GetVideoDecoderCaps H.264 1920x1080 30/1 bitrate=0 crypto=NULL hr=0x00000000 caps=0x0 UNSUPPORTED=0 (want 0)
INFO  caps_protect: CreateTexture2D 64x64 BGRA HW_PROTECTED hr=0x80070057 texture=0000000000000000 (want failure)
INFO  caps_protect: CreateTexture2D 64x64 BGRA no misc flag hr=0x00000000 texture=<指针> (want success)
INFO  d9_caps_protect: GetContentProtectionCaps crypto=AES128_CTR profile=H.264 hr=0x00000000 Caps=0x0 KeyExchangeType={0x00000000-0000-0000-...} BufferAlignmentStart=0 BlockAlignmentSize=0 ProtectedMemorySize=0 (want all zero and GUID_NULL)
INFO  d9_caps_protect: CreateAuthenticatedChannel DRIVER_SOFTWARE(2) hr=0x8876086c channel=0000000000000000 handle=0000000000000000 (want failure)
INFO  d9_caps_protect: CreateAuthenticatedChannel DRIVER_HARDWARE(3) hr=0x8876086c channel=0000000000000000 handle=0000000000000000 (want failure)
INFO  d9_caps_protect: CreateAuthenticatedChannel D3D9(1) hr=0x00000000 channel=<指针> handle=0000000000000001 (recorded only: the runtime implements this type)
INFO  d9_caps_protect: CreateCryptoSession crypto=AES128_CTR profile=H.264 hr=0x8876086c session=0000000000000000 handle=0000000000000000 (want failure)
```

同次的原因行（用户态驱动日志原样）：

```
WARNING: d3d9ddi: GetCaps: type=42 (GETCONTENTPROTECTIONCAPS) answered no content protection: Caps=0 KeyExchangeType=GUID_NULL BufferAlignmentStart=0 BlockAlignmentSize=0 ProtectedMemorySize=0 crypto={9B6BD711-4F74-41C9-9E7B-0BE2D7D93B4F} profile={1B81BE68-…}
video: GetContentProtectionCaps report no content protection (no hardware content protection; caps=0 key-exchange-type-count=0 protected-memory-size=0) crypto={00000000-0000-0000-0000-000000000000} profile={1B81BE68-A0C7-11D3-B984-00C04F2E73C5}
video: QueryVideoCapabilities DECODER_CAPS profile={1B81BE68-A0C7-11D3-B984-00C04F2E73C5} crypto={9B6BD711-4F74-41C9-9E7B-0BE2D7D93B4F} answer=UNSUPPORTED: no hardware content protection
```
