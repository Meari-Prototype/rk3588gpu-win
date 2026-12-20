# 视频处理器的测试

本文件写视频处理器的单测覆盖、电脑上的检查与验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`，套件为 `d3d12`，在 x64 档编与运行，用假运行时与假后端。

| 程序 | 覆盖 |
|---|---|
| `d3d12_video_vp_rules_test` | 建参核对：一路与八路、九路、格式对与尺寸、去隔行、滤镜位、亮度键、参考帧、自动处理、`SOURCE_STREAM` 的流号；格式对判定与 `PROCESS_SUPPORT` 的回答一一对应；每帧核对的次序与原因短词；格式码表与组数；打包与拆包的参照值（R10G10B10A2、半精度、P010、AYUV 的 V/U/Y/A 字节拆包） |
| `d3d12_video_vp_test` | 设备视频表的三项经视频区装表后调用（建、拆、拒绝与原因行）；描述与每帧参数换成两份参数块（颜色矩阵、朝向、矩形、色度偏移、bob、平面 alpha、alpha 填充、滤镜）；`pfnProcessFrame` 的调用序列、组数、参数块与关键行：一路与两路、非线性输入与输出、NV12 输出的亮度与色度、目标矩形整块在外、五种每帧拒绝、同一列表录两帧、`DESTINATION`、`SOURCE_STREAM`、背景 alpha、bob 的场号、滤镜裁剪；探针 `-vproc` 十六项各配置的端到端录制；AYUV 黑色有限范围像素、开发板实测 `vproc_ayuv_in` 64×64 行距 256 图样的拷贝与 `(4,4)` 等块中心读数、BT.601 与 BT.709 非对称彩色像素 |
| `d3d12_internal_shader_test` | 三份着色器的表项与码流；推常量的偏移与码流读出的一致；参数块的成员偏移与静态断言；命令缓冲级派发助手的一次绑定、一次推常量、一次派发；现有着色器的用例不变 |
| `d3d12_video_caps_test` | 处理一类的能力回答；抽出共用判定之后期望不变 |
| `d3d12_texture_rules_test`、`d3d12_tcopy_rules_test` | 单平面打包视频格式（AYUV、YUY2）的块几何（1×1×4 字节）与平面拷贝计划（AYUV 64×64 全宽、YUY2 64×64 半宽别名 32×64 的 `buffer_row_length = 64`） |

真实输入：探针 `-vproc` 十六项交的描述与每帧参数（`mesa/tests/d3d12probe/d3d12probe_vproc.h`）：格式九种、2.0 版色彩空间（`RGB_FULL_G22_NONE_P709`、`YCBCR_STUDIO_G22_LEFT_P601`、`YCBCR_STUDIO_G22_LEFT_P709`、`YCBCR_FULL_G22_LEFT_P601`、`YCBCR_FULL_G22_LEFT_P709`）、尺寸 64×64 至 1920×1080、源与目标矩形、朝向 1、2、4、5、6、背景色 (128,0,128)、平面 alpha 0.5、亮度级别 32、对比度级别 160、以及 `CUSTOM` 去隔行加过去/将来各一帧的参考帧集合（128×64 NV12 顶场优先）；颜色矩阵与矩形换算的期望取 `VideoProcessorState_test.cpp` 的同名用例。尚未上板的 DDI 枚举按头文件把"未定""未指定"的取值各输入一遍：`FieldType` 取 3、`ColorSpace` 取 `DXGI_COLOR_SPACE_RESERVED`、`NodeMask` 取 2、`AlphaFillMode` 取 4。

## 命令

在仓库根目录构建并运行（`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录，驱动接口头取 `driver`）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -DriverDir driver -Target "d3d12_video_vp_rules_test d3d12_video_vp_test d3d12_internal_shader_test d3d12_video_caps_test"
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_video_vp_rules_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_vp_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_internal_shader_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_caps_test.exe
```

末行分别是 `d3d12_video_vp_rules_test: PASS (0 checks failed)`、`d3d12_video_vp_test: PASS (0 checks failed)`、`d3d12_internal_shader_test: PASS (0 checks failed)`、`d3d12_video_caps_test: PASS (0 checks failed)`。

ARM64 仅核驱动产物能否链接（`-Target rk3588gpu_umd12`），结果为 0 警告。

## 电脑上的检查

- 单文件编译：改动的驱动源文件（`d3d12_video_vp.c`、`d3d12_video_vp_state.cpp`、`d3d12_video_vp_record.c`、`d3d12_video_vp_route.c`、`d3d12_internal_shader.c`、`d3d12_video_area.c`、`d3d12_video_caps.c`）在 x64 与 ARM64 两个档各编一次，0 新增警告。
- 内部着色器码流头：按生成器重新生成到临时目录，与仓库中的 `d3d12_internal_spirv.h` 比较，结果一致。

## 开发板硬件对照（离屏）

在开发板上分别在关闭视频处理硬件路由（`VideoVpHw = 0`，或同时不设 `VideoRga`、`VideoIep`）与缺省（`RGA3`、`IEP2` 均可用）两档下运行离屏探针与驱动日志对照：

- **`VideoVpHw = 0`**：`d3d12probe -vproc` 前十四项结论与上一包相同；两项自定义去隔行（`vproc_deint_custom`、`vproc_deint_custom_order`）因 `PROCESS_SUPPORT` 不报 `CUSTOM` 而判 `SKIP`；用户态驱动日志中无 `d3d12: video-hw ` 开头的行；视频处理队列的建成行与上一包相同（不出现视频队列组的角色行）。
- **缺省（RGA3 与 IEP2 可用）**：
  - 队列建成行列出 `COMPANION`、`HW_RGA3`、`HW_IEP2` 三个角色且三条接力围栏初值为 0，队列拆除写出 `worker_queue=0` 与 `d3d12: video-hw totals queue=... rga3-segs=... iep2-runs=... iep2-reuse=... fallback=...`；
  - `d3d12probe -vproc` 前十四项结论不变（交 RGA3 的项仍按同一 CPU 参照与容差判），`fallback` 预期为 0，并记录交 RGA3 的项名（预期与 `-d3d11vp` 分流结果一致）；`vproc_deint_custom` 与 `vproc_deint_custom_order` 均判 `PASS`；
  - `gpudiag state` 中 `RGA3`、`IEP2` 节点的提交与完成计数在运行前后的增量与日志合计行一致，且无页错误与复位计数；
  - 其余视频组（`d3d12probe -vaux`、`-vdec`、`-venc`）结论与上一包相同。

`VideoVpHw = 0` 与缺省（RGA3 + IEP2）两档的读数尚未上板；判据见本节上文第 50～52 条。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-21 | 30.0.1121.1700 | 开发板 `d3d12probe -vproc` 两个适配器上其余十三项（含 `vproc_yuy2_in`）全部 `PASS`，仅 `vproc_ayuv_in` 失败（`beyond_tolerance=56/64`，首点 `(4,4)` 期望 `0,0,0` 实测 `0,191,190 alpha 255`）：`d3d12_texture_rules_block_geometry` 对 `AYUV` 取到占位描述的 1 字节块宽，上传时 `buffer_row_length` 被算成 256 个 4 字节纹素（每行跨 4 行，`y=4` 读到第 16 行青色块） |
