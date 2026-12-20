# 视频资源的测试

本文件写视频资源的单测覆盖、探针 `-vres` 的用法与判据、开发板步骤与验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`（公共层的部分在 `src/rockchip/vcore/`），套件为 `d3d12`，在 x64 与 x86 档编译与运行，使用假运行时与假后端。

| 程序 | 覆盖 |
|---|---|
| `d3d10umd_video_format_test` | 布局公式：NV12、P010 在七种尺寸、单层与三层下的行距、对齐高度、平面偏移、层大小、层距与总大小（含期望布局表的全部取值） |
| `d3d12_texture_rules_test` | 描述限制的七项次序与原因短语；视频格式的布局收 `UNDEFINED` 与 `ROW_MAJOR`、两种 64 KiB 平铺与设备自选布局按原值拒绝；两个只供参考标志的格式界与三个不收的标志位 |
| `d3d12_layout_rules_test` | 建图像参数：掩码、显式平面布局三项、建立标志与可转换格式表（逐项与公共层 `vfmtFindView` 核对；YUY2、AYUV 的图像是平面 0 的取样别名——pipe 格式与半宽/全宽）；对齐与分配信息的视频分支（四种格式一律 64 KiB）；重建帧字节数按编码库的两个布局函数求期望 |
| `d3d12_texture_test` | 建立入口：分配大小取大者、建成后按平面核对（注入不符拆图像）、布局记进纹理对象、布局行、行主序布局的五种描述收下且布局与 `UNDEFINED` 布局的同一尺寸逐项相同、编码只供参考的层距放大与库界外的拒绝。视频用例表含 YUY2 与 AYUV 的 64×64 单层（探针 `-vproc` 输入纹理的形状） |
| `d3d12_format_test` | 格式表：两个两平面格式的资源格式与 VkFormat 数值、平面数；视频格式判定（四种为真、其余为假） |
| `d3d12_format_support_test` | 视频位五组三类判定（覆盖 NV12、P010、YUY2、AYUV、非视频 RGB 格式及枚举原值 103、104、107、100，核对 YUY2 的解码输出位按"报出了收 YUY2 的解码 profile"一位、AYUV 在报告解码时不置 `DECODER_OUTPUT`）；0～191 全表四个视频位与各单一来源（六个解码 profile 的输出格式及两平面格式判定、视频处理格式表、NV12 编码输入）逐项一致；平面视图格式的特性并入与查询次序 |
| `d3d12_video_caps_test` | 三类判定的对外入口与 `FEATURE_AREA` 两种节点表一致 |
| `d3d12_resource_test` | 纹理对象的私有内存上限（视频布局只存派生量） |
| `d3d12_tcopy_rules_test` | 平面拷贝：平面的尺寸（色度半宽半高）、aspect 的平面位、拷贝足迹格式的族核对、整资源拷贝逐平面 |
| `d3d12_texture_view_rules_test` | 平面视图：视图格式按视图兼容表的 `srv`、`rtv`、`uav` 列受理、`PlaneSlice` 与视图格式一致、视图宽高按平面尺寸 |
| `d3d12_heap_test` | 32 位映射：第一次被要时映射一次并缓存、几个线程同时要串行化、失败不缓存重试、拆堆在释放内存对象之前解映射、没有被要过 32 位地址的堆拆除时不调内核 |

真实输入：尺寸取探针与 mesa 实际用的 320×240 与 1920×1080，布局的七种尺寸各有一例（64×64 到 4096×2304）；格式号取开发板上运行时查格式支持的 NV12 103 与 P010 104。布局的取值取开发板实测：运行时给视频平面纹理交 `Layout=1`（`D3D12DDI_TL_ROW_MAJOR`），标志给 `SHADER_RESOURCE`（0x10，应用给 `D3D12_RESOURCE_FLAG_NONE` 时运行时置这一位），探针 `-vres` 的第一张纹理是 NV12 64×64 单层；单测按这三个取值原样输入。

### 命令

构建并运行（在仓库根目录，`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -D3d12 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Target "d3d10umd_video_format_test d3d12_texture_rules_test d3d12_layout_rules_test d3d12_texture_test d3d12_format_test d3d12_format_support_test d3d12_video_caps_test d3d12_resource_test d3d12_tcopy_rules_test d3d12_texture_view_rules_test d3d12_heap_test"
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_texture_test.exe
```

各程序逐一运行，末行都是 `: PASS (0 checks failed)`；公共层的 `d3d10umd_video_format_test.exe` 在 `src\rockchip\vcore\` 下，末行 `VideoFormat: pass=... fail=0`。

ARM64 只核驱动产物能否链接（`-Target rk3588gpu_umd12`），结果为 0 警告。

## 探针 `-vres`

用法与判据见[D3D12 视频探针](../../testing/d3d12probe-video/README.md)：

```powershell
d3d12probe.exe -vres [-Luid <高>:<低>]
```

五项：`vres_create`（建纹理、分配信息与全部子资源的足迹）、`vres_copy`（按运行时足迹填图样后往返拷贝、逐字节比）、`vres_cpu`（自定义堆上 `WriteToSubresource` 与 `ReadFromSubresource` 读写两个平面）、`vres_views`（平面 SRV 与一份计算着色器读八个固定坐标）、`vres_refonly`（解码与编码参考专用的纹理建立）。判据（本驱动的适配器上）：

- 五项全 `PASS`，末行 `RESULT pass=5 fail=0 exit=0`；不给 `-Luid` 时每个硬件适配器一组。
- 运行时交不出视频设备时（视频开关关，或适配器不报视频能力），每个适配器的五项都记 `SKIP a<n> reason=no_video_device hr=0x...`，本驱动的适配器上也一样，`RESULT` 不计入失败。
- 驱动日志里每张视频纹理的布局行与[期望布局表](reference.md)逐项相同；三层的配置层距等于层大小。
- 编码只供参考的 NV12 1920×1080 的 `recon_slice` 与单测里按编码库布局函数计算的值相同。
- 自定义堆与参考专用的资源在本驱动上不支持时打 `SKIP`，不算失败。
- 探针的明细行与驱动日志的布局行是两个口径：探针读运行时算的足迹（行距对齐 256、平面起点对齐 512），驱动日志是本模块的内部布局；`vres_create` 的读数供与别家显卡对照，`TEST` 判据只核平面数、行数与往返字节。

## 开发板步骤

驱动包与探针 `d3d12probe.exe` 从同一份源码编出。驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。内核开关 `VideoEnable` = 1、`VideoAv1` = 1、`VideoEnc` = 1、`HwSch` = 0 写在服务键 `Parameters`（见[注册表与诊断](../../../kmd/diagnostics/registry/reference.md)）。

1. 缺省（不设实验开关）：设 `RK_D3D12_LEVEL=11_0`，运行 `d3d12probe.exe -tex` 与 `-vcaps`，末行与上一个包相同（格式表改动不影响现有纹理；视频按能力报出，有能力的类报、没有能力的不报，见 [ddi 的设计](../ddi/design.md)）。驱动日志里 `pfnCheckFormatSupport` 对 NV12、P010 的回答没有视频位。
2. 实验开关与解码开关（`RK_D3D12_VIDEO_CAPS=1`、`VideoDecodeH264` = 1、`VideoDecodeHevc` = 1，两个编码开关不设）：运行 `-vcaps -expect-h264 on -expect-hevc on -expect-av1 on -expect-h264e off -expect-hevce off`。判据：取得 `ID3D12VideoDevice`（运行时交出视频设备；`ID3D12VideoDevice4` 与 `ID3D12VideoEncodeCommandList4` 的 `QueryInterface` 结果读回并写进视频接口模块的 `platform.md`）；驱动日志里 NV12 的回答含 `0x20 | 0x40 | 0x80`、P010 含 `0x20 | 0x80`；能力答复与视频接口模块的回答表一致，连查 35 次结果相同。
3. 再加 `VideoEncodeH264` = 1：运行 `-vcaps -expect-h264e on -expect-hevce off`，编码各类按回答表回答；NV12 的格式支持另含 `0x1000`。做完删去编码开关的值。
4. `-vres`（缺省与实验开关下各一次）：按上一节的判据；驱动日志里的布局行与[期望布局表](reference.md)逐项相同。缺省下运行时交不出视频设备，两个适配器的五项都应是 `SKIP reason=no_video_device`，`RESULT` 不计入失败。
5. 32 位映射的调用方是解码与编码的模块，上板验证归那些模块；本模块由单测覆盖。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-19 | 30.0.1119.424 | `-vres` 在实验开关下两个适配器 10 项全部 `FAIL  device removed during the subtest reason=0x887a0020`。驱动日志里每个适配器都在第一张视频纹理处拒绝：`texture desc rejected: ResourceType=3, Layout=1 (a video planar texture has an UNDEFINED layout (its layout is fixed by the driver)), return 0x80070057`。缺省下为 `RESULT pass=0 fail=5 exit=1`，第一个适配器五项 `FAIL a1 step=no_video_device hr=0x80004002`。同一探针在电脑上四个硬件适配器 `RESULT pass=20 fail=0 exit=0` |
| 2026-11-19 | —（电脑） | 收下 `Layout=ROW_MAJOR`（开发板实测 `Layout=1`）与探针缺省下记 `SKIP`：单测 `d3d12_texture_rules_test: PASS (0 checks failed)`、`d3d12_texture_test: PASS (0 checks failed)`、`d3d10umd_video_format_test: VideoFormat: pass=812 fail=0`；电脑上 `d3d12probe.exe -vres` 为 `RESULT pass=20 fail=0 exit=0`。开发板上的读数按"开发板步骤"第 4 步取回后补入本表 |
