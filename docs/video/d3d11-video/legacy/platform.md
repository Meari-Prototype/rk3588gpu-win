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
| 硬件加速的开关 | `CODECAPI_AVDecVideoAcceleration_MPEG2` 开或关硬件加速解码，经解码器的 `ICodecAPI` 设；探针的软件参照把它设为 `VT_BOOL` 的 `FALSE` | `[SDK: um/codecapi.h:335、:2261]`；`[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mpeg-2-video-decoder.md:72]` |
| MFTEnumEx 的旗标 | `MFT_ENUM_FLAG_SYNCMFT` 枚举同步（V1）MFT，`MFT_ENUM_FLAG_SORTANDFILTER` 应用系统的排序与过滤；两个一起用是枚举系统自带的同步解码器 | `[SDK: um/mfapi.h:2012-2018]` |
| `MF_SA_D3D11_AWARE` 在激活对象的属性里 | MFT 是否支持 D3D11 设备管理器由这个属性给出；属性缺失时 `GetUINT32` 回 `MF_E_ATTRIBUTENOTFOUND`（`0xC00D36E6`），探针的判定行写 -1 | `[SDK: um/mftransform.h:1618]`；`[SDK: um/mferror.h:546-552]` |

## 授权与许可

| 事实 | 内容 | 依据 |
|---|---|---|
| 激活要有 MPEG-2 解码许可 | 解码器不能激活时 `IMFActivate::ActivateObject` 失败。一台没有装 MPEG-2 解码许可的 Windows 11 x64 上实测，枚举得到激活对象、`ActivateObject` 回 `0xC004F011`（`SL_E_LICENSE_FILE_NOT_INSTALLED`，软件授权组件的错误码）；枚举出的激活对象上也没有 `MF_SA_D3D11_AWARE`（`GetUINT32` 回 `0xC00D36E6`）。本驱动的探针在这类机器上把 MPEG-2 项写 `SKIP` 并带 `hr`，属预期 | 本机实测（`vdecprobe.exe -d3d11mf -anyadapter`，NVIDIA GeForce RTX 4070 SUPER）；`[SDK: um/slerror.h:1647]` |
| 开发板有没有这个解码器未核实 | 探针写 `SKIP` 时把 `MFTEnumEx` 的返回值与失败的一步写进说明，上板判读时把结论（有没有 `Msmpeg2vdec.dll`、激活成不成、用的 GUID 是哪个）写进本文档与 [testing.md](../../testing/vdecprobe/testing.md) | `vdecprobe_mf.h` 的 `MfMpeg2Item` |

## 与本驱动的接线

| 事实 | 内容 | 依据 |
|---|---|---|
| 探针的判据 | 硬件解的每帧输出样本带本设备一侧的对象（`IMFDXGIBuffer` 或 `IDirect3DSurface9`）且属于交进管理器的设备，与同一解码器软件解的输出逐帧 PSNR（亮度、色度分算）不低于 40 dB，`0xE08` 的 `LegDone` 增加不少于帧数、`LegFail` 不变。PSNR 下限取 40 的理由：MPEG-2 的反变换不是逐位规定的，硬件与软件只在个别像素的最低位差开 | `vdecprobe_mf.h` 的 `MfMpeg2Item`；`vdecprobe_mpeg2es.h` 的 `Mpeg2Psnr` |
| 解码器选哪个 DXVA profile 未知 | 系统 MFT 在 DXVA 下选 `MPEG2_VLD` 还是 `MPEG2and1_VLD` 没有公开资料，`wBadSliceChopping` 一类字段的填法同样没有公开源码：UMD 日志里 `CreateVideoDecoder` 的 GUID 行由开发板判读记下，探针只写 MFT 友好名与是否用了硬件，不做日志解析 | 推断：`[参考: ext-src/ms-win32-medfound/desktop-src/medfound/mpeg-2-video-decoder.md]` 全文没有 profile 选择的内容 |
| 浏览器不对这两个 profile 用硬件解码 | Chromium 的 D3D11 加速解码只接 VP9、H.264、AV1 与 HEVC 四种 codec，MPEG-2 在浏览器里走软件 | `[参考: ext-src/chromium-media-apps/d3d_video_decoder.cc:184-199]` |
| 输出的对齐按描述读，不假定 | 系统 MF 解码器的输出带对齐高度：电脑实测（NVIDIA GeForce RTX 4070 SUPER）同一系统 H.264 解码器经 D3D11 给 320×240 的帧一块 320×256 的纹理、经 D3D9 给 320×240 的表面。MPEG-2 项照同一原则，色度起始行按纹理或表面的描述宽高取，不假定对齐量 | 电脑实测：`docs/video/testing/vdecprobe/testing.md` 验证记录里 `-d3d11mf` 与 `-d3d9mf` 两组第一次电脑核对的两行 |
