# 解码直方图与解码时转换的测试

本文件写解码直方图与解码时转换的单测覆盖、探针、电脑上的检查与验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`，只在 x64 档编与运行。`d3d12_video_dec_post_rules_test` 与 `d3d12_video_dec_rules_test` 在 `d3d12-video` 套件，是纯函数用例，只 include 规则头，不建运行时与后端；`d3d12_video_caps_test` 与 `d3d12_video_dec_test` 在 `d3d12-video` 套件，用假运行时与假后端；`d3d12_internal_shader_test` 在 `d3d12-cmd` 套件。

| 程序 | 覆盖 |
|---|---|
| `d3d12_video_dec_post_rules_test` | 直方图能力三个取值与表外格式；NV12、P010 的 Y、U、V 几何（平面号、每行样本数、行数、样本字节数、步长、平面内起点、右移位数）；转换核对的次序与每个短词（`decode-format`、`output-format`、`color-space`、`output-size`、`upscale`）；1024 字节与 256 字节对齐两个常量 |
| `d3d12_video_caps_test` | 类 18 对 H.264 NV12、HEVC Main10 P010 的回答，profile 输出格式不含直方图支持的格式（MJPEG 的 YUY2）按 `format` 写原因、超大尺寸按 `size` 写原因；类 3 对同格式与跨格式颜色空间的回答、输出格式为 R8G8B8A8 按 `output-format`、输入的格式是 profile 的输出格式之一但不是解码原生输出（YUY2）按 `decode-format`、保留与 CUSTOM 颜色空间按 `color-space`、解码尺寸出界按 `size`；`DECODE_SUPPORT` 的 `ConfigurationFlags` 为 0x3 |
| `d3d12_internal_shader_test` | `dec_histogram` 的推常量 48 字节与十个成员偏移、着色器表项数；用同一算式的 C 参照对一份合成帧核 NV12 与 P010 的六个直方图 |
| `d3d12_video_dec_rules_test` | `d3d12_video_dec_check_args` 的直方图段与转换段：六项直方图短词与次序、转换的各项短词与次序、参考纹理的三项核对、输出资源的尺寸核对、通过时收下的各项取值 |
| `d3d12_video_dec_test` | `pfnDecodeFrame` 把转换参数与四个直方图缓冲拷进记录（参考为空时 `native_internal` 为 1）；工作线程上的后处理：NV12 与 P010 的派发序列与推常量、结局不是 OK 时不派发、提交失败与设备丢失的结局映射；转换的四趟与两份参数块（与直接调 `d3d12_video_vp_build_params` 的结果逐项相等）、后处理块的扩大与不缩小、参考为空时的堆内原生面只建一次、拆堆时两块都释放；旧格式与 JPEG 的次序（`case_legacy_post`）：MPEG-4 176×144 不开转换、开转换带参考纹理（层 3）、开转换参考为空、不开转换输出层 2 四组，原生缓冲拷贝两趟的目的地址、直方图累计的源地址与转换的输入都是同一份原生输出，拷贝排在直方图与转换之前；MJPEG 4:2:0 灰度图 227×149 开转换且参考为空，色度填充、直方图与转换都取堆内原生面；录制时编好着色器：开转换并给 Y 直方图的一帧录制之后编译记录多出四条（视频处理的背景、层、输出与 `dec_histogram`，码流与推常量字节数逐项核对），只给直方图的一帧多出 `dec_histogram` 一条，两帧在工作线程上执行时编译记录不再增加 |

真实输入：尺寸与格式取探针 `-vdec` 实际交的取值（H.264 段 320×240 NV12、HEVC Main10 段 320×256 P010，见 `mesa/tests/vdecprobe/vdecprobe_vectors.h` 与 `mesa/tests/vdecprobe/vdecprobe_hevc_vectors.h`），以及开发板实测的 `pfnGetCaps` 读数（见 [D3D12 视频接口的测试](../ddi/testing.md)）。1920×1080 不是探针交的输入尺寸，只用于能力查询一侧的核对：探针 `vhist_caps` 用它查询，单测用它核对直方图几何的组数与转换的缩放。尚未上板的枚举按头文件把"未定""未指定"一类的取值各输入一遍：`DecodeColorSpace` 取 `DXGI_COLOR_SPACE_RESERVED`（17）与 `CUSTOM`（0xFFFFFFFF），输出宽高取 961、8192×8192，直方图的分量取第 3 项。

## 命令

在仓库根目录构建并运行（`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录，驱动接口头取 `driver`）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -DriverDir driver -Target "d3d12_video_dec_post_rules_test d3d12_video_caps_test d3d12_internal_shader_test d3d12_video_dec_rules_test d3d12_video_dec_test"
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_video_dec_post_rules_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_caps_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_internal_shader_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_dec_rules_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_dec_test.exe
```

末行分别是 `<程序名>: PASS (0 checks failed)`。

ARM64 仅核驱动产物能否链接（`-Target rk3588gpu_umd12`），结果为 0 警告。

## 探针

探针 `-vhist` 共四项，全部离屏。四项都按 `d3d12probe_video.h` 的两层判定：本驱动不报该项即 `FAIL`；别家显卡不报直方图或转换时报 `SKIP reason=hist_not_reported` 或 `conv_not_reported`。

| 项 | 判据 |
|---|---|
| `vhist_caps` | 类 18 对 H.264 NV12 与 HEVC Main10 P010 1920×1080 回答 0x7、256、32；类 3 对 H.264 NV12 到 NV12 960×540 回答支持、范围 2×2～1920×1080、`Flags` 0x2；`DECODE_SUPPORT` 的 `ConfigurationFlags` 带 0x2 |
| `vhist_h264` | H.264 段每帧三个分量的直方图与 CPU 按读回的原生输出计算出的直方图逐箱相等。分箱取样值，色度按 `(宽 / 2) × (高 / 2)` |
| `vhist_hevc10` | HEVC 10 位段同上，分箱取 `存储值 >> 8` |
| `vhist_conv` | H.264 段每帧开转换，输出宽高各一半。输出亮度与 CPU 对原生输出做 2 × 2 平均（四舍五入）的结果比：最大差不超过 2、平均差不超过 0.5；色度平均差不超过 2。参考纹理每次都给（运行时拒绝参考为空，见 [design.md](design.md)"解码时转换"一节）；驱动对参考为空的处理由 `d3d12_video_dec_test` 核对。每批的栅栏等待上限 5000 ms；驱动日志里第一帧从 `decode post conv=1` 到 `DecodeFrame exec` 的间隔只含派发与 GPU 执行，不含着色器编译（编译在录制时） |

电脑上以别家的显卡运行 `-vhist`，各项按两层判定打 `SKIP` 或 `PASS`，不得有 `FAIL`；现有的 `-vdec`、`-vproc` 结论不变。开发板上 `-vhist` 四项全部 `PASS`，末行 `fail=0`。

## 电脑上的检查

- 单文件编译：改动的驱动源文件（`d3d12_video_dec_post.c`、`d3d12_video_dec_post_rules.h`、`d3d12_video_dec_core.cpp`、`d3d12_video_dec_record.c`、`d3d12_video_dec.c`、`d3d12_video_dec_exec.c`、`d3d12_video_dec_rules.h`、`d3d12_video_dec.h`、`d3d12_video_caps.c`、`d3d12_internal_shader.c`、`d3d12_internal_shader.h`）在 x64 与 ARM64 两个档各编一次，0 新增警告。
- 内部着色器码流头：按生成器重新生成到临时目录，与仓库中的 `d3d12_internal_spirv.h` 比较，结果一致。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 未上板 | — | 尚未上板；上板判据见上一节 |
