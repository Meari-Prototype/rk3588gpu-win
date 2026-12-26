# 视频前端公共层的测试

上级：[视频前端公共层](README.md)。设计见 [design.md](design.md)，接口见 [reference.md](reference.md)。

本文件写公共层的电脑单测、可执行文件的目录与验证记录。

## 单元测试

本模块的十一个 `rkvcore` 单测登记在 mesa 源码树的 `src/rockchip/vcore/meson.build`，
`pan_wddm_kmod_video_core` 登记在 `src/panfrost/lib/kmod/meson.build`；两者都仅在 x64 主机上运行，
不需要安装本驱动。套件 `rkvcore` 共十七个单测，下表只列本模块的十一个；其余六个登记在同一份
`meson.build`、被测的部分在别的模块：`d3d10umd_video_native_state`、`d3d10umd_video_legacy_state`
见[旧格式解码的测试](../legacy/testing.md)，`d3d10umd_video_jpeg_state` 见
[JPEG 解码的测试](../jpeg/testing.md)，`rkvcore_rga3_route`、`d3d10umd_video_rga3_route` 与
`rkvcore_iep2_runner` 归 [RGA 与 IEP 视频处理的测试](../rga-iep/testing.md)。在 `rk3588gpu-win` 目录下运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <x64 构建目录>
```

结果在构建目录的 `meson-logs\testlog.txt`，末尾的汇总行 `Fail: 0`。下表十三项属于套件 `rkvcore`
（构建目录里记为 `mesa:rkvcore`），一项属于套件 `panfrost`，测试名与可执行文件名不变。只跑两个
视频库的套件时加 `-Tests -Suites 'rkvenc,rkvcore'`（`-Tests` 是 x64 主机单测档）。

| 套件 | 测试名 | 被测的部分 | 末行 |
|---|---|---|---|
| `rkvcore` | `d3d10umd_video_caps` | `VideoCaps.h`：profile 表与每行报不报的判定、专利开关、节点映射、解码配置、缓冲信息、尺寸核对与解码能力答复；IEP2 可用判定与视频处理表面映射用的单元（`VpHwMapUnit`，开发板实测的"VDPU381 与 IEP2、没有 RGA3"一组在没有解码器时选 IEP2） | `d3d10umd_video_caps: all checks passed` |
| `rkvcore` | `d3d10umd_video_format` | `VideoFormat.h`：平面构成、视图格式兼容表、映射起点、拷贝框拆分与格式支持位；`VideoFormatLayout.h`：布局公式 | `VideoFormat: pass=<用例数> fail=0` |
| `rkvcore` | `d3d10umd_video_b10_state` | `VideoB10State.h`：紧凑区地址与行距、每层两次绘制的规划、CPU 参照拆包 | `VideoB10State: pass=<用例数> fail=0` |
| `rkvcore` | `d3d10umd_video_decoder_state` | `VideoDecoderState.h`：表面号表、库表面表、作业槽环、缓冲集合与提交描述；真实输入取寄存器库的向量数据头 | `d3d10umd_video_decoder_state: all checks passed` |
| `rkvcore` | `d3d10umd_video_vp9_state` | `VideoVp9State.h`：缓冲集合与取帧、表面号表、块大小、等关键帧与组库输入 | `d3d10umd_video_vp9_state: all checks passed` |
| `rkvcore` | `d3d10umd_video_av1_state` | `VideoAv1State.h`：缓冲集合、位深与纹理号、等关键帧、CDF 的源纹理号、在途作业与输出布局 | `d3d10umd_video_av1_state: all <用例数> checks passed` |
| `rkvcore` | `d3d10umd_video_hevc_state` | `VideoHevcState.h`：缓冲集合、片的复制计划、表面号表、块大小、等 IRAP 帧与组库输入 | `d3d10umd_video_hevc_state: all checks passed` |
| `rkvcore` | `d3d10umd_video_processor_state` | `VideoProcessorState.h`：格式表、能力、滤镜范围、颜色空间对照、矩形与旋转镜像换算、alpha 填充 | `VideoProcessorState: pass=<用例数> fail=0` |
| `rkvcore` | `rkvcore_decode` | `vcore_decode.cpp` 与 `vcore_decode_h264.cpp`：建块与放块的次序与字节数、H.264 一帧的写表与库逐字节相同、提交失败与设备丢失的结果、AV1 建块 | `rkvcore_decode: all checks passed` |
| `rkvcore` | `rkvcore_decode_legacy` | `vcore_decode.cpp` 的旧格式建块与 `vcore_decode_legacy.cpp` 的结束帧：建与拆、堆大小、按号懒建的原生缓冲、一帧的写表、N-VOP、提交失败与库拒绝、复位窗口的补提 | `rkvcore_decode_legacy: all checks passed` |
| `rkvcore` | `rkvcore_decode_jpeg` | `vcore_decode.cpp` 的 JPEG 建块与 `vcore_decode_jpeg.cpp` 的结束帧：建与拆、尺寸界、堆大小、一帧 testorig.jpg 的次序与写表、补 EOI、灰度图的色度填充、YUY2、库拒绝与回调表缺项 | `rkvcore_decode_jpeg: all checks passed` |
| `rkvcore` | `rkvcore_c` | `vcore_c.h`：以 C 文件编译，核 profile 计划、GUID 的 16 字节、开关、`0xE08` 读数、视频处理支持位与 NV12 1920×1080 的布局 | `rkvcore_c: all checks passed` |
| `rkvcore` | `rkvcore_encode` | `vcore_encode.h`：以 C 文件编译，九组用例与直接调编码库逐字节比较：配置（首次 init、换配置 reinit 保留 `NextIRatio`、被拒整份不动）、没配置就帧开始、CBR 60 帧（4 Mbit/s、30/1、GOP 60、1080p）逐帧 QP 与目标位数相同、开发板实测的超标重编（H.264 帧 QP 24 → 33、HEVC 24 → 32，再判回 `LIMIT`）、重编被拒（`REJ_BITS`）、帧结束（`extra_bits`、被拒也结束本帧）、丢帧、进度读回、POC 类型 2 改写的三种工作区情形与原地改写（向量取自编码库的 `venc_ext_test.c`）；另核指针入参为空 | `rkvcore_encode: all <用例数> checks passed` |
| `panfrost` | `pan_wddm_kmod_video_core` | `pan_wddm_kmod_video_core.h`：建上下文三步各自的失败回退、映射失败、接力、提交的栅栏值与 NT 码分类、CPU 等待的限频；单步入口整组换成测试里的假入口 | `RESULT PASS` |

计数随用例增减，末行的形状不变。两个公共层自身的单测输入取真实值：`rkvcore_c` 的 `0xE08`
用开发板实测的四组读数（版本 1 两组、版本 2 两组），`rkvcore_decode` 的 H.264 帧取寄存器库
向量数据头 `h264-main` 段的第一帧。

`pan_wddm_kmod_video_core`、`d3d10umd_video_b10_nir` 与 `d3d10umd_video_resource_slot` 三项
登记在 `src/panfrost/lib/kmod/meson.build`、属套件 `panfrost`，被测的部分不在本模块。

## 可执行文件的目录

在 x64 构建目录下：

| 可执行文件 | 目录 |
|---|---|
| 上表十三个 `rkvcore` 单测（`d3d10umd_video_*_test`、`rkvcore_decode_test`、`rkvcore_decode_legacy_test`、`rkvcore_decode_jpeg_test`、`vcore_c_test`、`vcore_encode_test`） | `src\rockchip\vcore\` |
| `pan_wddm_kmod_video_core_test` | `src\panfrost\lib\kmod\` |
| `d3d10umd_video_b10_nir_test`、`d3d10umd_video_resource_slot_test`、`pan_wddm_kmod_video_test` | `src\panfrost\lib\kmod\` |
| `d3d10umd_video_core_test`、`d3d10umd_d3d9_video_caps_test`、`d3d10umd_d3d9_video_state_test` | `src\gallium\frontends\d3d10umd\` |

## 开发板验证

公共层没有自己的入口，验证经三侧的视频路径执行：解码探针的 `-d3d11caps`、`-d3d11dec`、
`-d3d11mf`、`-d3d11vp`、`-d3d11e2e`、`-d3d9caps`、`-d3d9dec`、`-d3d9mf`、`-d3d9vp` 各组。
各项的含义、步骤与判据见[解码探针的测试](../../testing/vdecprobe/testing.md)与各小模块的
`testing.md`。结论按日期逐行记入下表，仅记结论。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.6 | 与公共层移入共享库之前的 30.0.1117.2205 在同一组开关下（视频总开关、AV1、编码、H.264 与 HEVC 两个格式开关都开，硬件调度关）用同一个探针程序逐项对照：ARM64 一次运行九组，`RESULT pass=110 fail=0`；x64 与 x86 的 `-d3d11caps -expect-h264 on -d3d11dec` 各 `pass=40 fail=0`。三个架构各项的 PASS、SKIP 与 CRC32、MD5 行（ARM64 311 行，x64、x86 各 202 行）与对照包相同。`video_jobs` 增量 339、`video_jobs_av1` 增量 97，两包相同，失败与超时都是 0。ARM64 那一次用户态驱动日志中以 `video:` 开头的 415 行，去掉指针、GPU 地址、LUID 与耗时之后逐行相同 |
| 2026-11-18 | 30.0.1118.1717 | 内核视频状态升到第 6 版（392 字节）之后，C 外壳的 0xE08 请求缓冲为 424 字节：D3D12 一侧 `video: caps summary … e08=read backfill=392 size=392 ver=6`，D3D11 一侧（`vdecprobe -d3d11vp`，`RESULT pass=18 fail=0 exit=0`）`video: caps summary … e08=read size=392 ver=6`；`gpudiag state` 的四行视频计数都有，没有 `not reported` |
