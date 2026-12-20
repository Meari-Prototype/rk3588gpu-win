# 硬件 MJPEG 解码 MFT 的代码

本目录是硬件 MJPEG 解码 MFT 的源码与构建脚本：用 MSVC 编出 `rk3588gpu_mjpgdec_<架构>.dll` 与单测工具 `mjpgtool.exe`，解码经 D3D11 视频接口交给本驱动的 D3D11 用户态驱动。

构建脚本的参数、产物目录与自测的用法见[硬件 MJPEG 解码 MFT](../docs/video/encode/mjpeg-mft/README.md)。
