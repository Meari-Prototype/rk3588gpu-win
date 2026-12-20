---
id: VID-ENC-MJMFT
title: 硬件 MJPEG 解码 MFT
paths:
  - mft/build-mft.ps1
  - mft/mjpgdec/mjpgdec.c
  - mft/mjpgdec/mjpgdec.def
  - mft/mjpgdec/mjpgdec.rc
  - mft/mjpgdec/mjpglog.h
  - mft/mjpgdec/mjpglog.c
  - mft/mjpgdec/mjpgtool.c
  - mft/mjpgdec/mjpgtest_log.h
  - driver/rk3588gpu-mjpgdec-addreg.inf
  - tools/build.ps1
  - mesa/tests/mjpgprobe/mjpgprobe.c
---
# 硬件 MJPEG 解码 MFT

本模块把 rkjpegd 的 MJPEG 解码能力接进 Media Foundation：进程内的 COM 服务器收 `MFVideoFormat_MJPG`，输出 NV12 或 YUY2，解码经 D3D11 视频接口交给本驱动的 D3D11 用户态驱动。

- 文档状态：现状。本目录六份：本文件、[platform.md](platform.md)（系统规则与厂商做法）、[design.md](design.md)（分层、线程与样本池）、[reference.md](reference.md)（注册值、类型与属性、日志行、打包）、[testing.md](testing.md)（探针、电脑自测与开发板判据）、[troubleshooting.md](troubleshooting.md)（现象、原因与处理）。

## 职责

- 负责：解码 MFT 的源码与构建、驱动包 INF 的注册片段、`mjpgprobe` 探针与单测。
- 不负责：D3D11 视频接口的 MJPEG 解码本身，归[JPEG 解码](../../d3d11-video/jpeg/README.md)（`VID-D11V-JPEG`）；注册值与 COM DLL 的通用做法见[MFT 注册](../registration/README.md)（`VID-ENC-REG`）。本 MFT 随基础包注册，release 与 dev 两档都带，不需要生成驱动包开关。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mft/build-mft.ps1` | 用 MSVC 编三个架构的 `rk3588gpu_mjpgdec_<架构>.dll` 与单测工具 `mjpgtool.exe`；核对 PE，写 `source.txt` |
| `mft/mjpgdec/mjpgdec.c`、`mjpgdec.def`、`mjpgdec.rc` | DLL 入口、五个导出与版本资源 |
| `mft/mjpgdec/mjpglog.h`、`mjpglog.c` | 每进程日志：详细开关、大小上限、同一原因只写一次再计数 |
| `mft/mjpgdec/mjpgtool.c`、`mjpgtest_log.h` | 单测工具与日志用例 |
| `driver/rk3588gpu-mjpgdec-addreg.inf` | 注册片段（`mjpgtool inf` 生成）：设备节、32 位 COM 类节与删除节 |
| `tools/build.ps1` | 生成驱动包时现编三架构、编 ARM64X 垫片、把四个文件装进 `wddm\`（基础 INF 已写死注册）、把三个 `mjpgprobe.exe` 进包 |
| `mesa/tests/mjpgprobe/mjpgprobe.c` | 探针：`list`、`-dll`／`-enum` 激活、解码与 WIC 比 PSNR、Source Reader 与摄像头模式 |

## 本目录的文件

- [README.md](README.md)：本模块的职责、代码位置与文件表。
- [platform.md](platform.md)：Media Foundation 对硬件解码 MFT 的系统规则、相机管线、其他厂商的做法与开发板读数。
- [design.md](design.md)：分层、线程与锁、样本池、格式变化与设计选择。
- [reference.md](reference.md)：注册值、类型与属性、日志行、丢帧原因、工具用法与打包。
- [testing.md](testing.md)：探针 `mjpgprobe`、电脑自测、生成驱动包核对与开发板判据。
- [troubleshooting.md](troubleshooting.md)：出过的问题：现象、原因、怎么查与处理。
