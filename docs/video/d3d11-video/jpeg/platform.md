# JPEG 解码的平台事实

本文件写本模块报出的六个 MJPEG/JPEG profile 与 Windows 系统组件之间的事实：哪些系统组件可能经这些 profile 解码、电脑上查明的系统解码器行为，以及开发板上怎样读出系统组件是否用了 rkjpegd。rkjpegd 的寄存器与硬件行为见 [JPEG 解码寄存器库](../../decode-regs/jpeg/README.md)；profile 的报出规则见 [design.md](design.md)。

## 可能使用这些 profile 的系统组件

- 相机管线：UVC 摄像头的 MJPEG 由系统在管线里解码。源端自动解码在 UVC 驱动之后、DMFT 链之前插入一个 MJPEG 解码 DMFT，输出不压缩的 NV12 或 YUY2："This feature resolves these issues by handling decoding of MJPEG samples in the OS pipeline." [参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\mjpeg-at-source-autodecode-for-uvc.md:10]，两种输出子类型见同一文件第 20、21 行。该页没有写这个解码器是否经 D3D11 的 MJPEG profile。
- DXVA 的三个 MJPEG 结构（`DXVA_PicParams_MJPEG` 等）的说明页写最低系统为 Windows 11 24H2 [参考: ext-src\ms-learn-dxva-legacy\ns-dxva-dxva_picparams_mjpeg.md:18]。开发板是 Windows 11 IoT 企业版 LTSC 2024（版本号 26100，与 24H2 同一基线）。
- 浏览器与常见应用不经这些 profile：Chromium 的 D3D11 解码器只接 VP9、H.264、AV1 与 HEVC [参考: ext-src\chromium-media-apps\d3d_video_decoder.cc:184-199]；ffmpeg 的 MJPEG 硬件加速只有 NVDEC 与 VAAPI [参考: ext-src\ffmpeg-libavcodec\libavcodec\mjpegdec.c:755-760]。
- 依据上面三条，系统里最可能经 MJPEG profile 解码的是 Media Foundation 的 MJPEG 解码器（相机管线）[推断]。照片与缩略图（WIC 的 JPEG 解码器）是否用 `JPEG_VLD_*`：没有原文。

## 电脑上查明的系统解码器行为

电脑实测，系统版本 26100（与开发板同一基线），显卡为 NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770，两块都不报 MJPEG/JPEG 解码 profile。读数来自 `vdecprobe -d3d11mfjpeg -anyadapter`（[解码探针的输出格式](../../testing/vdecprobe/reference.md) 第 25 节）与同一台电脑上的临时程序。

| 事实 | 读数 |
|---|---|
| 按输入 `MFVideoFormat_MJPG` 枚举解码 MFT（`MFTEnumEx`，`MFT_ENUM_FLAG_ALL`） | 四个：系统自带的 `MJPEG Decoder MFT`（类号 `{CB17E772-E1CC-4633-8450-5617AF577905}`，`MF_TRANSFORM_FLAGS_Attribute` = 1，同步、非硬件），两个 `Intel® Hardware M-JPEG Decoder MFT`（标志 6，异步硬件）与一个 `NVIDIA MJPEG Video Decoder MFT`（标志 4，硬件）。硬件 MFT 由显卡厂商安装 |
| `MJPEG Decoder MFT` 的 `MF_SA_D3D11_AWARE` | 1 |
| `MJPEG Decoder MFT` 收设备管理器（`MFT_MESSAGE_SET_D3D_MANAGER`，`IMFDXGIDeviceManager`） | 两块显卡上都回 `E_NOTIMPL`（`0x80004001`），随后在系统内存里解码。两块显卡都不报 MJPEG profile，拒收是否因为设备不报这些 profile，电脑上无法区分 |
| `MJPEG Decoder MFT` 的输入类型 | 输入可用类型只有主类型与子类型（`MFVideoFormat_MJPG`）两项；奇数宽被拒：227×149、227×150 回 `MF_E_INVALIDMEDIATYPE`（`0xC00D36B4`），228×149、228×150、1280×720 收下 |
| `MJPEG Decoder MFT` 不带设备管理器的输出 | 给 NV12 输出类型；200×300 的 4:2:0 图解出的系统内存 NV12 与 WIC 平面 YCbCr 相比，亮度 51.21 dB、色度 51.64 dB |
| WIC 的 JPEG 解码器（`CLSID_WICJpegDecoder`） | 解 4096×4096、每个 MCU 行一个重启间隔的图，原生像素格式 24bppBGR |

## 开发板上的读法

本模块报出六个 profile 时（`VideoJpeg` = 1，节点元数据里有 `RKJPEGD` 节点），运行 `vdecprobe-arm64.exe -d3d11mfjpeg`：

- `mf_mjpeg_d3d11` 一行的 `manager=` 回答 `MJPEG Decoder MFT` 在报出 MJPEG profile 的设备上是否收下设备管理器；`dxgi-buffer=` 回答输出是否在本设备的纹理上。
- 组末汇总行的 `mf JpgDone delta` 回答系统 MJPEG 解码器是否用了 rkjpegd，`wic JpgDone delta` 回答 WIC 的 JPEG 解码器是否用了。用了时，用户态驱动日志里这个进程的 `CreateVideoDecoder jpeg` 一行写出所用的尺寸与采样。
- 开发板上尚未运行这一组，系统组件是否用 rkjpegd 还没有实测结论。
