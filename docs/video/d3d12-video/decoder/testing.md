# 视频解码的测试

本文件写视频解码的单测覆盖、电脑上的检查与验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`（公共层的部分在 `src/rockchip/vcore/`），套件为 `d3d12`，只在 x64 档编与运行，用假运行时与假后端。

| 程序 | 覆盖 |
|---|---|
| `d3d12_video_dec_rules_test` | 建参核对：通过的一对、输出格式、尺寸、profile、四个单字段与次序、DPB 个数；十八种格式的四份帧参数大小、子资源号的反算；一次录制的核对次序与原因短词（含开发板实测的两个格式号 103、104）；JPEG 的霍夫曼表份数与大小、片控制不收、非 JPEG 带种类 3；格式到两个角色的表；结局码到解码状态的映射（含 `native-copy`、`chroma-fill`）与按编码尺寸算的宏块数（含 MPEG-1/2、MPEG-4、VP8、JPEG） |
| `d3d12_video_dec_test` | 设备视频表的 6 项经视频区装表后逐个调用（建、拆、拒绝与原因行）；`pfnDecodeFrame` 的录制与参数副本（含霍夫曼表副本）；堆的绑定、换队列与解绑、建块失败重试；一帧的执行（拷码流、提交、参考改记、结果码、码流越过块、拷码流时设备丢失）；10 位的紧凑目标与两趟转换；AV1 的单元 2 提交与直写输出；旧格式的 `SHADOW_LEG` 提交、参考不改记、跨堆参考拒绝、计数补提、拆堆与 `keep_va`；JPEG 的 `SHADOW_JPG` 提交、YUY2 输出与 4:0:0 色度填充；旧格式原生缓冲的两趟拷贝与 MPEG-4 的 N-VOP；结果一层（VP9 跨堆参考、AV1 与其它格式的跨堆拒绝、提交时设备丢失、队列上的"最近一帧"） |
| `d3d12_format_support_test` | 配置 A 的节点映射下，全部报出的解码 profile 与其输出格式的 `DECODER_OUTPUT` 与其余视频位；`decode_yuy2_reported` 的三组取值下 YUY2 的该位；现装开关下 NV12、P010、YUY2 的回答与改动之前逐位相同 |
| `d3d12_video_caps_test` | profile 计划与格式能力回答用同一份三类判定；配置 A 的 profile 数与 `DECODE_FORMATS`；`decode_yuy2_reported` 的取值 |
| `rkvcore_decode_test` | 公共层的建块与拆、一帧的写表与库逐字节相同、提交失败、设备丢失、参考缺失的错误参考、AV1 的建块、表面号表的亮度地址改记，以及 VP9 的跨堆参考（导入与查询的六项、写表里参考的地址、行距、亮度平面大小与参考缩放） |
| `rkvcore_decode_legacy_test` | 旧格式的一组用例（从 `rkvcore_decode_test` 拆出，与它共用测试头 `vcore_decode_test.h`） |
| `vcore_c_test` | C 外壳的转发：能力、视频处理、布局与解码器一组 |

真实输入：帧参数与码流取 `src/rockchip/vcodec/` 的向量数据（`vcodec_h264_vectors_data.h` 的 pcm 段、`vcodec_hevc_vectors_data.h` 的 320×240 段、`vcodec_vp9_vectors_data.h` 的 352×240 段、`vcodec_av1_vectors_data.h` 的 66×66 段）；D3D12 一侧的入参按运行时与探针的写法组织（参考数组即纹理数组、表面号即层号），输出纹理的布局取视频资源的布局函数。尚未上板的 DDI 枚举按头文件把"未定""未指定"的取值各输入一遍（建参的 NodeMask、隔行类型、加密 GUID，录制的帧参数种类）。

## 命令

在仓库根目录构建并运行（`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -DriverDir driver -Target "d3d12_video_dec_rules_test d3d12_video_dec_test rkvcore_decode_test rkvcore_decode_legacy_test vcore_c_test"
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_video_dec_rules_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_dec_test.exe
<构建目录>\src\rockchip\vcore\rkvcore_decode_test.exe
<构建目录>\src\rockchip\vcore\rkvcore_decode_legacy_test.exe
<构建目录>\src\rockchip\vcore\vcore_c_test.exe
```

末行分别是 `d3d12_video_dec_rules_test: PASS (0 checks failed)`、`d3d12_video_dec_test: PASS (0 checks failed)`、`rkvcore_decode: all checks passed`、`rkvcore_decode_legacy: all checks passed`、`rkvcore_c: all checks passed`。

公共层的其余三个程序（`d3d10umd_video_decoder_state_test`、`d3d10umd_video_b10_state_test`、`d3d10umd_video_format_test`）不因本模块改变期望，末行不变。

ARM64 只核驱动产物能否链接（`-Target rk3588gpu_umd12`），结果为 0 警告。

## 电脑上的检查

- 单文件编译：改动的驱动源文件（`d3d12_video_dec.c`、`d3d12_video_dec_exec.c`、`d3d12_video_dec_core.cpp`、`d3d12_video_dec_record.c`、`vcore_decode.cpp`、`vcore_decode_endframe.cpp`、`vcore_decode_<格式>.cpp`、`vcore_c.cpp`）在 x64 与 ARM64 两个档各编一次，0 警告。

一致性码流（磁盘上的整段码流、逐帧 MD5）经本解码器的运行方式与判据见[一致性码流测试的测试](../../testing/conformance/testing.md)的「开发板短判据（D3D12 后端）」：同一个套件包以直通方式与 `d3d12probe -via d3d12` 各运行一遍、逐段对照。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
