# 系统 MPEG-2 解码器的平台事实

本文件写 Windows 的 Media Foundation MPEG-2 视频解码器（系统组件）与本驱动旧格式接入有关的行为。探针的做法见 [testing.md](testing.md)（[`-d3d11mf` 与 `-d3d9mf` 组](../../testing/vdecprobe/testing.md) 的 MPEG-2 项），本模块的接入见 [design.md](design.md)。

## Windows 组件

| 事实 | 内容 | 依据 |
|---|---|---|
| 解码 MPEG-1 与 MPEG-2 | 系统 MF 的 MPEG-2 视频解码器是一个同步 MFT，输入子类型收 `MFVideoFormat_MPEG1` 与 `MFVideoFormat_MPEG2`，输入必须是基本流 | `[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mpeg-2-video-decoder.md:2、:20]` |
| 最大 1920 × 1088 | 超过的分辨率不接受 | `[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mpeg-2-video-decoder.md:52]` |
| DXVA 走 D3D9 与 D3D11 | 解码器支持经 Microsoft Direct3D 9 或 Direct3D 11 的 DXVA：D3D11 一侧经 `IMFDXGIDeviceManager`，D3D9 一侧经 `IDirect3DDeviceManager9`，都是解码器收 `MFT_MESSAGE_SET_D3D_MANAGER` 之后自己建解码表面 | `[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mpeg-2-video-decoder.md:56]` |
| DLL 与友好名 | `Msmpeg2vdec.dll`，Windows 8 起的桌面组件；`MFTEnumEx` 枚举出的友好名是 "Microsoft MPEG Video Decoder MFT"（本机实测） | `[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mpeg-2-video-decoder.md:97、:99]`；本机实测 |
| SDK 没有它的 MF 类号 | `wmcodecdsp.h` 只有 DirectShow 的 `CLSID_CMPEG2VidDecoderDS`，MF 一侧只能用 `MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, …, MPEG2 → NV12)` 枚举取第一个 | `[SDK: um/wmcodecdsp.h:5781]`；`vdecprobe_mf.h` 的 `MfMpeg2Item` |
| 硬件加速的开关 | `CODECAPI_AVDecVideoAcceleration_MPEG2` 开或关硬件加速解码，经解码器的 `ICodecAPI` 设，值的类型是 UINT32：`SetValue` 交 `VT_UI4`，0 是关。交 `VT_BOOL` 时解码器回 `E_INVALIDARG`（`0x80070057`，开发板 SD 卡上的 Windows 11 专业版 26300 实测，见下"开发板上的读数"）。探针的软件参照交 `VT_UI4` 的 0，写法照 `vdecvecgen.c` 的 `ApiSetU32` | `[SDK: um/codecapi.h:335、:555、:2261]`；`[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mpeg-2-video-decoder.md:72]`；`vdecprobe_mf.h` 的 `MfMpeg2ForceSoftware` |
| 同一激活对象只给一个实例 | 第一次 `IMFActivate::ActivateObject` 之后，再调回的是同一个实例，直到 `ShutdownObject` 或 `DetachObject`。探针每次激活之后马上 `DetachObject`，软件参照才是另一份实例；不这样做，第二次激活拿到的是已经收了设备管理器、解过一遍的硬件实例，比的是硬件对硬件 | `[参考: ext-src/ms-sdk-api-mf/sdk-api-src/content/mfobjects/nf-mfobjects-imfactivate-activateobject.md 的 Remarks]`；`vdecprobe_mf.h` 的 `MfMpeg2ActivateDec` |
| MFTEnumEx 的旗标 | `MFT_ENUM_FLAG_SYNCMFT` 枚举同步（V1）MFT，`MFT_ENUM_FLAG_SORTANDFILTER` 应用系统的排序与过滤；两个一起用是枚举系统自带的同步解码器 | `[SDK: um/mfapi.h:2012-2018]` |
| `MF_SA_D3D11_AWARE` 在激活对象的属性里 | MFT 是否支持 D3D11 设备管理器由这个属性给出；属性缺失时 `GetUINT32` 回 `MF_E_ATTRIBUTENOTFOUND`（`0xC00D36E6`），探针的判定行写 -1 | `[SDK: um/mftransform.h:1618]`；`[SDK: um/mferror.h:546-552]` |

## 授权与许可

| 事实 | 内容 | 依据 |
|---|---|---|
| 激活要有 MPEG-2 解码许可 | 解码器不能激活时 `IMFActivate::ActivateObject` 失败。一台没有装 MPEG-2 解码许可的 Windows 11 x64 上实测，枚举得到激活对象、`ActivateObject` 回 `0xC004F011`（`SL_E_LICENSE_FILE_NOT_INSTALLED`，软件授权组件的错误码）；枚举出的激活对象上也没有 `MF_SA_D3D11_AWARE`（`GetUINT32` 回 `0xC00D36E6`）。本驱动的探针在这类机器上把 MPEG-2 项写 `SKIP` 并带 `hr`，属预期 | 本机实测（`vdecprobe.exe -d3d11mf -anyadapter`，NVIDIA GeForce RTX 4070 SUPER）；`[SDK: um/slerror.h:1647]` |
| 开发板上取决于系统版本 | NVMe 上的 Windows 11 IoT 企业版 LTSC 26100 没有 MPEG-2 解码许可，两项在激活处回 `0xC004F011`。SD 卡上的 Windows 11 专业版 26300 有许可：枚举得到 "Microsoft MPEG Video Decoder MFT" 并激活成功，见下"开发板上的读数"。用的是哪个 DXVA GUID 仍由 UMD 日志判读 | 12-17 的上板（NVMe，`dec-d3d9` 一步两项 `SKIP`，带 `hr=0xc004f011`）与 12-24 的上板（SD 卡）的同一步 |

## 开发板上的读数

2026-12-24 的开发板读数（SD 卡上的 Windows 11 专业版 26300，中文界面，ACP 936），`VID-TEST-APPS:regress` 一片的 `dec-d3d9` 一步（`vdecprobe -d3d11mf -d3d9caps -d3d9dec -d3d9mf -d3d9vp -dxvahd`，会话 1，同一进程先跑 `-d3d11mf` 再跑 `-d3d9mf`）。这是两项第一次在有许可的系统上走过激活。

| 事实 | 内容 | 依据 |
|---|---|---|
| D3D11 一侧硬件解出 10 帧 | `mf_mpeg2` 交 `IMFDXGIDeviceManager` 被收下，10 帧输出样本都带 `IMFDXGIBuffer`、纹理属本设备，纹理 720×240（712×232 按 16 对齐） | 开发板实测（`VID-TEST-APPS:regress` 的 `dec-d3d9` 一步） |
| 软件参照的开关被拒 | 随后设 `CODECAPI_AVDecVideoAcceleration_MPEG2` = 0 回 `0x80070057`：当时交的是 `VT_BOOL`，属探针的错，已改成 `VT_UI4`（见上"硬件加速的开关"），重上板核对 | 同上；`[SDK: um/codecapi.h:555]` |
| D3D9 一侧拒收设备管理器：系统先找到的是商店的 MPEG-2 扩展 | `d9_mf_mpeg2` 交 `IDirect3DDeviceManager9`，`MFT_MESSAGE_SET_D3D_MANAGER` 回 `0x80004002`（`E_NOINTERFACE`）；同一进程里系统 H.264 解码器收下了同样建法的管理器（`d9_mf_main`、`d9_mf_high`、`d9_mf_counters` 通过），D3D9 解码服务报出了 `MPEG2_VLD` 与 `MPEG2and1_VLD`。按公开资料，不支持这条消息的 MFT 应回 `E_NOTIMPL`，所以 `E_NOINTERFACE` 不像是"不支持 D3D9"的常规回法。12-24 另一次上板的一次性诊断（代码已删）读出：`MFTEnumEx` 排第一的是商店的 MPEG-2 视频扩展（`msmpeg2vdec_store.dll`，arm64），激活对象自报 `MF_SA_D3D_AWARE` = 1、加速开关可读可写，收 D3D9 管理器仍回 `0x80004002`；对同一个管理器自己调一遍，本驱动一侧全通（`OpenDeviceHandle`、`LockDevice`、三种 `GetVideoService`、12 个解码 GUID 含 `MPEG2_VLD`、NV12 输出、712×232 与 1920×1088 的 `CreateSurface` 与 `CreateVideoDecoder` 都回 0）。拒收在系统 MFT 一侧（这个扩展只走 D3D11），不是驱动的错：回归的 `dec-d3d9` 一步只对 `d9_mf_mpeg2`、只认这个返回值且原因点名 `SET_D3D_MANAGER` 时按缺前提放过，之后（12-24）一次上板的 `regress` 一片通过 | 同上；12-24 那次一次性诊断的开发板读数；`tools/board/vid-regress.ps1` 的 `$mpeg2Missing`；`[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mft-message-set-d3d-manager.md 的 Implementation]` |

## 系统 H.264 解码器收 D3D9 管理器时的调用（电脑实测）

定因用的一次性诊断（代码已删）在 `SET_D3D_MANAGER` 里给解码器一个只转发、逐次记录的 `IDirect3DDeviceManager9` 代理，电脑上（NVIDIA GeForce RTX 4070 SUPER，Windows 11 IoT 企业版 LTSC 26100）对系统 H.264 解码器读出这一串：先两次 `QueryInterface(IMFDXGIDeviceManager)`（回 `E_NOINTERFACE`），再 `QueryInterface(IDirect3DDeviceManager9)`、`OpenDeviceHandle`、`LockDevice`/`UnlockDevice`、`GetVideoService(IDirectXVideoDecoderService)`、`CloseDeviceHandle`，接着在同一条消息里就 `GetDecoderDeviceGuids`、`GetDecoderRenderTargets(H264_VLD_NoFGT)` 与 `GetDecoderConfigurations(H264_VLD_NoFGT, 1920×1088 NV12)`，之后才返回 `S_OK`。公开资料把找解码配置放在 `SetInputType` 里；这个解码器在收管理器时就问完了，所以解码 GUID、渲染目标或配置的回答不合它的要求时，失败可能出在 `SET_D3D_MANAGER` 这一步。同一台电脑上 NVIDIA 对 `MPEG2_VLD`、`MPEG2and1_VLD`、`MPEG1_VLD` 各报一个配置：`ConfigBitstreamRaw` = 1、`ConfigMinRenderTargetBuffCount` = 3、其余为 0；本驱动 D3D9 一侧对这三个 GUID 报的也是一个配置，`ConfigBitstreamRaw` = 1，其余（含 `ConfigMinRenderTargetBuffCount`）为 0。

依据：电脑实测（在探针里临时把这一段接到激活失败处跑 `vdecprobe -d3d9mf -adapter 0`，这段诊断代码已删）；`[参考: ext-src/ms-win32-medfound/desktop-src/medfound/supporting-dxva-2-0-in-media-foundation.md 的 Finding a Decoder Configuration]`；`mesa:src/rockchip/vcore/VideoCaps.h` 的 `ConfigBitstreamRawForCodec` 与 `mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoCaps.h` 的 `DecodeConfigOf`。

## 与本驱动的接线

| 事实 | 内容 | 依据 |
|---|---|---|
| 探针的判据 | 硬件解的每帧输出样本带本设备一侧的对象（`IMFDXGIBuffer` 或 `IDirect3DSurface9`）且属于交进管理器的设备，与同一解码器软件解的输出逐帧 PSNR（亮度、色度分算）不低于 40 dB，`0xE08` 的 `LegDone` 增加不少于帧数、`LegFail` 不变。PSNR 下限取 40 的理由：MPEG-2 的反变换不是逐位规定的，硬件与软件只在个别像素的最低位差开 | `vdecprobe_mf.h` 的 `MfMpeg2Item`；`vdecprobe_mpeg2es.h` 的 `Mpeg2Psnr` |
| 解码器选哪个 DXVA profile 未知 | 系统 MFT 在 DXVA 下选 `MPEG2_VLD` 还是 `MPEG2and1_VLD` 没有公开资料，`wBadSliceChopping` 一类字段的填法同样没有公开源码：UMD 日志里 `CreateVideoDecoder` 的 GUID 行由开发板判读记下，探针只写 MFT 友好名与是否用了硬件，不做日志解析 | 推断：`[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mpeg-2-video-decoder.md]` 全文没有 profile 选择的内容 |
| 浏览器不对这两个 profile 用硬件解码 | Chromium 的 D3D11 加速解码只接 VP9、H.264、AV1 与 HEVC 四种 codec，MPEG-2 在浏览器里走软件 | `[参考: ext-src/chromium-media-apps/d3d_video_decoder.cc:184-199]` |
| 输出的对齐按描述读，不假定 | 系统 MF 解码器的输出带对齐高度：电脑实测（NVIDIA GeForce RTX 4070 SUPER）同一系统 H.264 解码器经 D3D11 给 320×240 的帧一块 320×256 的纹理、经 D3D9 给 320×240 的表面。MPEG-2 项照同一原则，色度起始行按纹理或表面的描述宽高取，不假定对齐量 | 电脑实测：`docs/video/testing/vdecprobe/testing.md` 验证记录里 `-d3d11mf` 与 `-d3d9mf` 两组第一次电脑核对的两行 |
