# 视频处理查找表的测试

本文件写查找表的单测覆盖、探针、命令、电脑上的检查、开发板判据与验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`，只在 x64 档编与运行。`d3d12_video_lut_rules_test` 在 `d3d12-video` 套件，是纯函数用例，只 include 规则头，不建运行时与后端；`d3d12_video_caps_test`、`d3d12_video_vp_test`、`d3d12_video_ddi_ver_test`、`d3d12_video_dec_test` 在 `d3d12-video` 套件，用假运行时与假后端；`d3d12_internal_shader_test` 在 `d3d12-cmd` 套件；`d3d12_texture_rules_test` 在 `d3d12-tex` 套件。

| 程序 | 覆盖 |
|---|---|
| `d3d12_video_lut_rules_test` | 十组：五种表格式与格式码、配置核对的判定次序与五个短词（含表外取值）、参数块 112 字节与每个偏移、CSC 的转置与两处钳位、输入与输出映射、一维表的均匀间隔、一维表的间隔曲线（含非单调表值与首末点）、三维表的坐标与两种插值、输出一侧线性光上的混合（见下）、暂存的行距、层距与总字节数 |
| `d3d12_video_vp_test` | 建处理器 `_0106` 存下每路配置与各项拒绝；`ProcessFrame` `_0106` 的两次与三次表拷入（区域、行距、层高）、暂存屏障、层参数块的 `lut_params`、查找表参数块的字段、关键行；NV12 `CUSTOM` 的 `in_map` 与 `out_yuv` 以及解码半与普通一路相同；NV12 `CUSTOM` 配 RGB 全范围的 `ColorSpace3DLUTOutput` 与 `R8G8B8A8_UNORM` 三维表时解码半是单位阵、与 `R8G8B8A8` 配 RGB 全范围的普通一路相同，不写类型不符的一行（取值同探针 `vlut_yuv`）；`R8G8B8A8` `CUSTOM` 配 BT.709 有限范围 YCbCr 的 `ColorSpace3DLUTOutput` 时解码半与 AYUV 配同一空间的普通一路相同；六项每帧拒绝（`lut-config`、`lut-3d`、`lut-1d`、`lut-1d-width`、`lut-spacing`、`lut-subresource`）；只写 alpha 一趟的 `lut_params` 为 0；`_0043` 入口的行为不变 |
| `d3d12_video_caps_test` | 类 52：输入不是 `CUSTOM` 时四个出参为 0、三个入参不改；`CUSTOM` 输入回答 0x7/1024/0x3/0xF；3DLUT 输出空间取 YCbCr 时仍回答支持，两张表的格式不合、输出空间取 `CUSTOM` 与保留值 4 时按短词拒绝；类 53：与类 9 的回答相同，每路 `lut-flags`、`lut-dimension`、`lut-format-1d` 的拒绝；类 5 对 `CUSTOM` 仍不支持 |
| `d3d12_video_ddi_ver_test` | 设备视频表 0110 的第 7、8 项转调 `_0106` 入口，处理列表第 9 项转调 `ProcessFrame` `_0106`；两版结构的前缀关系与表大小；缺省配置（全 0）与非缺省的配置、`LUTMode` 各一遍 |
| `d3d12_texture_rules_test` | 已知位 0x17FFF；`1DLUT_ONLY` 要 `TEXTURE1D`；`3DLUT_ONLY` 要三边相等的 `TEXTURE3D`、边长取 17、33、45、65；维度不成立时的原因串 |
| `d3d12_internal_shader_test` | 层参数块的 41 个成员偏移由 SPIR-V 的 `buffer_reference` 块抄出逐个对照，其中含 `lut_params`；推常量与格式码的常量 |

混合一组四条，期望按规范的"混合总在线性伽马上做"逐值算出 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:26]：
两路半透明叠加（先画的一路三个通道都是 0.2、后画的一路 0.8、平面 alpha 0.5）在 BT709 一档按 2.4 次幂解到线性再加权，得 (0.5·0.2^2.4 + 0.5·0.8^2.4)^(1/2.4) = 0.608（8 位 155），与在读数上加权得的 0.5（128）相差 0.108；同两组值按 gamma 2.2 再核一遍；线性输出一侧就是加权本身；k 为 1 时直接覆盖、k 为 0 时目的不变，两者都逐个相等（8 位 51 与 204 各一遍）；PQ 的两条曲线往返互逆，0.4 与 0.6 各一遍。单路与 alpha 全 1 的一路因此在 L2 上就有"结果不变"的证据。

真实输入：表格式与维度取探针 `-vlut` 要用的组合（一维表与三维表同为 `R8G8B8A8_UNORM`，一维表 `R10G10B10A2_UNORM` 配 17³ `R16G16B16A16_FLOAT` 三维表，三线性与四面体各一次），能力回答的尺寸取 1920×1080，以及开发板实测的 `pfnGetCaps` 读数（见 [D3D12 视频接口的测试](../ddi/testing.md)）。尚未上板的枚举按头文件把"未定""未指定"一类的取值各输入一遍：`ConfigFlags` 取 0x2、`Interpolation3DLUT` 取 2、`Dimension3DLUT` 取 4，`Format1DLUT` 与 `Format3DLUT` 取 NV12，`ColorSpace3DLUTOutput` 取 `CUSTOM` 与保留值 4。

## 命令

在仓库根目录构建并运行（`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录，驱动接口头取 `driver`）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -DriverDir driver -Target "d3d12_video_lut_rules_test d3d12_video_vp_test d3d12_video_caps_test d3d12_video_ddi_ver_test d3d12_texture_rules_test d3d12_internal_shader_test"
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_video_lut_rules_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_vp_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_caps_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_video_ddi_ver_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_texture_rules_test.exe
<构建目录>\src\panfrost\d3d12\d3d12_internal_shader_test.exe
```

末行分别是 `<程序名>: PASS (0 checks failed)`。

ARM64 仅核驱动产物能否链接（`-Target rk3588gpu_umd12`），结果为 0 警告。

## 探针

探针 `-vlut` 共四项，全部离屏。四项按 `d3d12probe_video.h` 的两层判定：本驱动不报该项即 `FAIL`；别家显卡不报查找表时打 `SKIP reason=lut_not_reported`。

| 项 | 判据 |
|---|---|
| `vlut_runtime` | `QueryInterface` 取到 `ID3D12VideoDevice5` 与 `ID3D12VideoProcessCommandList5`，行末写所用运行时 `core=<D3D12Core.dll 的全路径> sdk=<导出值或 none>`。程序要求应用本地的运行时（`d3d12probe-agility.exe`，或给了 `-agility`）而实际装载的是系统目录的 `D3D12Core.dll`：本驱动上 `FAIL reason=agility_core_not_loaded`，别家显卡上 `SKIP` 同一原因。装上了要求的运行时而两个接口取不到：`SKIP reason=runtime_no_lut`。两种情况其余三项都不运行，`SKIP` 同一原因 |
| `vlut_caps` | 类 52 对 `CUSTOM` 输入回答 `Flags` 0x7、`Native1DLUTSize` 1024、`Interpolation3DLUTFlags` 0x3、`Dimension3DLUTFlags` 0xF |
| `vlut_rgb` | 64×64 `R8G8B8A8_UNORM` 输入，CSC 单位阵、一维表 `(i/1023)^2.2`、17³ 三维表，三线性与四面体各一次；输出与探针内的同式 CPU 参照比，每通道差不超过 2（8 位） |
| `vlut_yuv` | 64×64 `NV12` 常值 Y 128、U 64、V 192，输入颜色空间 `CUSTOM`，两张表单位映射，`ColorSpace3DLUTOutput` 取输出颜色空间；输出 `R8G8B8A8_UNORM` 每像素 (192, 64, 128)，每通道差不超过 1。期望值依据：NV12 上采样后按 V→R、U→G、Y→B 进复合级，复合级不做颜色空间换算 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:18、367]；复合级之后的值已是 `ColorSpace3DLUTOutput`（RGB 全范围），解码半是单位阵。解码半若按 NV12 的缺省（BT.601 有限范围 YCbCr）构造，读数是 (205, 229, 76) |

电脑上以别家显卡运行 `-vlut`，各项按两层判定打 `SKIP` 或 `PASS`，不得有 `FAIL`；现有的 `-vdec`、`-vproc` 结论不变。

`-vproc` 的 `vproc_alpha_blend` 与本模块的混合同一处：混合改到输出一侧的线性光上之后，它读到的半透明那一路与探针的 CPU 参照（仍按伽马上加权）相差 0.108，8 位 27 个码值（见 [design.md](design.md) 的"限制"）。多路里不透明的一半（`vproc_alpha_blend.multi_stream`）与单路各项都不受影响。

## 电脑上的检查

- 单测：上面六个程序在 x64 档编与运行，构建 0 警告，末行都是 `PASS`。
- 驱动产物：ARM64 档 `-Target rk3588gpu_umd12` 链接通过，0 警告。
- 内部着色器码流头：按 `gen_internal_spirv.py` 重新生成到临时目录，与仓库中的 `d3d12_internal_spirv.h` 逐字节相同（忽略行尾）。

## 开发板判据

查找表要在 Agility SDK 正式版 1.620.2 的运行时下验收。开发板的系统运行时（10.0.26100.9457）只接受视频特性版本 43 以下，本驱动报 `[44, 30]` 时它启用 30，没有查找表的入口。1.620.2 接受 44（开发板实测：驱动日志 `pfnEnableExtendedFeature: video feature (2) version 44 enabled`）。驱动包的测试程序目录带 `d3d12probe-agility.exe`（ARM64，导出 `D3D12SDKVersion` 620、`D3D12SDKPath` `.\D3D12\`）与 `D3D12\D3D12Core.dll`（1.620.2），在该目录里运行。全部离屏，几秒钟。

1. 运行 `.\d3d12probe-agility.exe -vlut`：`D12P loader` 一行是测试程序目录下的 `D3D12\D3D12Core.dll`、`sdk=620`；`vlut_runtime` 行末的 `core=`、`sdk=` 与之相同；四项全 `PASS`。
2. 驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`：`video feature (2) version 44 enabled`；每种组合各有一行 `video: ProcessFrame lut …`；没有 `reject` 行，也没有 `not-applied field=color-space` 行。
3. 运行 `.\d3d12probe-agility.exe -vproc`：十四项结论与系统运行时下的上一次相同。
4. 把 `D3D12\` 目录暂时改名后再运行一次 `.\d3d12probe-agility.exe -vlut`：建设备失败（`d3d12.dll` 在应用导出的目录里找不到版本相符的 `D3D12Core.dll`，电脑上实测 `hr=0x887E0003`，`D3D12_ERROR_INVALID_REDIST`），本驱动的适配器上四项 `FAIL … step=create_device hr=0x887e0003`；或建出设备而装载的是系统运行时，`vlut_runtime FAIL reason=agility_core_not_loaded`。不得出现 `SKIP reason=runtime_no_lut`。之后改回。

本目录的 `board-checks.psd1` 另有一片 `alpha-blend`，片段名写 `VID-D12V-LUT:alpha-blend`：包根的 `d3d12probe.exe -vproc` 跑一次，判 `vproc_alpha_blend.multi_stream` 仍 `result=matches`、`vproc_nv12_bgra_601` 仍 `PASS`，记录 `vproc_alpha_blend.plane_0.5` 的读数与末行 `RESULT`。半透明那一路的像素判据要等探针的参照改到线性，改过之后把那一行收紧为 `PASS`。

预览版 1.722.1 接受的视频特性版本与 1.620.2 相同，但要求开发者模式（`Preview releases of D3D12Core require Developer Mode.`），开发板不用它。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 未上板 | — | 尚未上板；上板判据见上一节的第 1～4 条 |
