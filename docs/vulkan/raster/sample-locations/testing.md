# 采样位置的测试

本文件写两组测试：模块的离线单测（组名 `panvk_sample_locations`），以及自定义采样位置的四个用例（采样数 2、4、8、16 各一项）。模块的做法与限制见 [README.md](README.md)，表格式与换算见 [design.md](design.md)。

## 离线单测

组名 `panvk_sample_locations`，只在 x86_64 主机、开了单测时编。单测直接调换算函数与整表生成，不建设备、不运行命令流；固定表那一组把 `src/panfrost/lib/pan_samples.c` 的六种模式当输入。

运行方法：`pwsh -File mesa\build.ps1 -Arch x64 -Test -BuildDir mesa\build\x64` 会连同其他单测一起运行；单独运行用

```
mesa\build\x64\src\panfrost\vulkan\tests\panvk_sample_locations_test.exe
```

结果：末行 `RESULT pass (0 failure(s))`，退出码 0。

| 用例 | 覆盖什么 |
|---|---|
| `test_encode` | 8:8 换算的边界与舍入：0、1/256、0.25、0.5、0.9375（15/16）、254/256、255/256、0.99、0.9999 各编一遍；负数、负无穷、NaN 取 0；1.0、2.0、正无穷取 255；0.49 与 0.51 核对"加 0.5 截断"；解码核对 0、128、240 三个值 |
| `test_fill_each_count` | PanVK 支持的每个采样数（1、4、8、16）各生成一遍整表：前 n 项逐点换算、其余槽位清零、下标 32 是 (128, 128)、整表 256 字节；生成前把整块填 0xAA，核对清零是生成函数自己做的 |
| `test_real_inputs` | 真实输入整表核对：`vkgeom -raster` 的两列棋盘式 16 点表，以及 Vulkan 标准采样位置表的 1 倍与 8 倍两张（8 倍八个点全是 1/16 的整数倍，编码必须精确） |
| `test_coordinate_edges` | 坐标两端：四点表取 (0, 0)、(255/256, 255/256) 与两个混合端点，核对编码为 (0, 0) 与 (255, 255) |
| `test_count_clamp` | 采样点数超过 32 个槽位时只写前 32 项、不越界，原点项仍然写入 |
| `test_roundtrip_fixed_lut` | 与固定表逐字对表：六种模式的每一项解码再编码回到原值；每种模式的原点项都是 (128, 128)；固定表不使用 256 这个编码 |
| `test_switch_combinations` | 开关组合：架构 6、7、10、12、13 与 `RK_VK_GS`、`RK_VK_SAMPLE_LOCATIONS` 各开各关共 20 组，只有"v10 且两个都开"报 |
| `test_env_unset` | 不设环境变量时 `panvk_has_sample_locations` 对五个架构都返回假（单测进程不设 `RK_VK_SAMPLE_LOCATIONS`） |
| `test_table_constants` | 表常量：原点下标 32、采样点槽位 32 个、对齐 256 字节、整表 64 项 4 字节、原点值 128 |

判据：九组全过时末行是 `RESULT pass (0 failure(s))`；任何一组对不上就打印 `FAIL 文件:行号:` 与这一项的取值，末行变成 `RESULT fail (n failure(s))`，退出码 1。

真实输入的来源：`vkgeom -raster` 的采样位置表在 `vkgeom.c` 里按 `x = (k 偶 ? 4/16 : 12/16)`、`y = (2*(k/2)+1)/16` 生成，单测按原样抄一份；标准表取自 `src/vulkan/runtime/vk_standard_sample_locations.c` 的 1 倍与 8 倍两项。

## 用例

| 项 | 采样数 | 画什么 | 判据 |
|---|---|---|---|
| `raster-sloc-2` | `VK_SAMPLE_COUNT_2_BIT` | 2 倍多重采样的颜色附件 + 2 个点的自定义采样位置表；一个铺满画布的三角形，斜边正好是 `y = x` | 解析后每个像素的颜色等于"清屏色与图元颜色按覆盖数混合" |
| `raster-sloc-4` | `VK_SAMPLE_COUNT_4_BIT` | 4 倍多重采样的颜色附件 + 4 个点的自定义采样位置表；一个铺满画布的三角形，斜边正好是 `y = x` | 解析后每个像素的颜色等于"清屏色与图元颜色按覆盖数混合" |
| `raster-sloc-8` | `VK_SAMPLE_COUNT_8_BIT` | 8 倍多重采样的颜色附件 + 8 个点的自定义采样位置表；一个铺满画布的三角形，斜边正好是 `y = x` | 解析后每个像素的颜色等于"清屏色与图元颜色按覆盖数混合" |
| `raster-sloc-16` | `VK_SAMPLE_COUNT_16_BIT` | 16 倍多重采样的颜色附件 + 16 个点的自定义采样位置表；一个铺满画布的三角形，斜边正好是 `y = x` | 解析后每个像素的颜色等于"清屏色与图元颜色按覆盖数混合" |

四档采样数在 `ms_counts`，每一档的资源、渲染通道、帧缓冲与管线都现建，运行完就毁。

- 采样位置表：n 个点排成两列（x 取 `4/16` 与 `12/16`）× n/2 行（y 取 `1/16`、`3/16` … 到 `15/16`）。每个点的 `x − y` 都不是整数，斜边 `y = x` 上不会正好落采样点，判定不必考虑"落在边上"。
- 三角形顶点是像素坐标 `(0,0)`、`(64,0)`、`(64,64)`，图元覆盖斜边右下方的一半。
- 采样位置按管线状态给（`VkPipelineSampleLocationsStateCreateInfoEXT` 的 `sampleLocationsEnable` 与 `sampleLocationsInfo`），采样位置网格是 1×1，即每个像素都用同一张表。
- 设备不报 `variableSampleLocations` 时（Intel 就是这样），规范要求渲染通道开始时把同一份采样位置登记进 `pPostSubpassSampleLocations`，否则校验层在 `vkCmdBindPipeline` 处报 `VUID-vkCmdBindPipeline-variableSampleLocations-01525`。

## 判据怎么算

逐像素算覆盖数：像素 `(i,j)` 的第 k 个采样点在 `(i+x_k, j+y_k)`，落在三角形里的条件是 `j − i <= x_k − y_k`。期望颜色是清屏色与图元颜色按 `n/nloc` 加权平均（`n` 是落进去的采样点数），三个通道的容差各 2。

- 表的每个点的 `x − y` 都不是整数，不存在"采样点正好落在斜边上算不算覆盖"的歧义。
- 硬件按厂商自己的标准采样点光栅化（不认这张表）时，斜边附近每个像素的覆盖数对不上，中段那一圈像素会报错，判不通过。这一项判的是"硬件是否按表光栅化"。
- 采样数越高，同一圈像素里能落进的采样点越多，覆盖数的差别越小；16 档在只有 64 像素宽的画布上仍有判得出来的像素，但比 2、4 档少。判不通过时先看是哪一档报错：只有高档报错的实现，可能按自己的采样点表算。

## 怎么运行

```
mesa\tests\out\x64\vkgeom.exe -raster -d <设备号> --validate -t 10000
```

`-raster` 运行光栅化这一组 25 项，其中采样位置是 `raster-sloc-<采样数>` 四项。末行的格式是 `RESULT pass=<p> fail=<f> skip=<s> exit=<码> device="<名字>"`。`-d` 的序号按 `vkEnumeratePhysicalDevices` 的顺序，先运行 `vulkaninfo --summary` 确认。

## 电脑上的结果

命令是 `mesa\tests\out\x64\vkgeom.exe -raster -d <n> --validate -t 10000`；驱动包一列填"电脑上的显卡驱动"，不是本项目的驱动包。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | —（电脑上的 NVIDIA 显卡驱动，api 1.4.325） | `-d 0`（`NVIDIA GeForce RTX 4070 SUPER`）：`raster-sloc-2`、`raster-sloc-4`、`raster-sloc-8` 三项 `PASS`；`raster-sloc-16` `SKIP`，原因 `VkPhysicalDeviceLimits.framebufferColorSampleCounts=0xf does not include VK_SAMPLE_COUNT_16_BIT`；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-29 | —（电脑上的 Intel 显卡驱动，api 1.4.323） | `-d 1`（`Intel(R) UHD Graphics 770`）：同样是 2、4、8 三档 `PASS`、16 档 `SKIP`（原因与 NVIDIA 相同：`framebufferColorSampleCounts` 不含 16 倍）；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0`；这台设备的 `variableSampleLocations` 是 `no`，加上渲染通道开始的登记之后才从 1 条校验错误变成 0 |

两台设备都报 `sample locations`，`sampleLocationSampleCounts` 分别是 NVIDIA `0x1f`、Intel `0xe`，`sampleLocationSubPixelBits 4`，`sampleLocationCoordinateRange [0, 0.9375]`，因此 2、4、8 档都不跳过。16 档被 `framebufferColorSampleCounts`（`0xf`）挡住：两台设备的颜色附件都不支持 16 倍多重采样。

## 开发板上要看的项

| 看什么 | 判据 |
|---|---|
| 能力行 `sample locations: sampleLocationSampleCounts 0x…, sampleLocationSubPixelBits …, sampleLocationCoordinateRange […], variableSampleLocations …` | 这一行给出四档逐档判要用的取值 |
| `TEST raster-sloc-<2\|4\|8\|16>` 的 `SKIP` 原因 | 逐档判：扩展缺失、颜色附件不支持该采样数、`sampleLocationSampleCounts` 不含该采样数、`sampleLocationSubPixelBits` 小于 4、坐标上限不到 0.9375，任一不满足就跳过那一档，原因写在同一行并带取值 |
| 不设开关时 | 驱动缺省不报扩展，四档都记 `SKIP`，原因是 `VK_EXT_sample_locations is missing: no VkPhysicalDeviceSampleLocationsPropertiesEXT to query ...` |
| 设 `RK_VK_SAMPLE_LOCATIONS=1` 后 | 某一档 `PASS` 表示硬件按这张表光栅化；`FAIL` 表示覆盖不随表变化，按这条判据把模块总表改为"不支持"并写明原因。逐档记录哪几档过、哪几档不过 |

## 开发板上的结果

命令是 `vkgeom.exe -raster -t 10000 -v`，ARM64 版，先不设开关运行一次，再设 `RK_VK_SAMPLE_LOCATIONS=1` 运行一次。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-06 | 0.0.1105.2337 | 不设开关：扩展不报，四档都 `SKIP`。设开关：能力行 `sampleLocationSampleCounts 0x1d, sampleLocationSubPixelBits 8, sampleLocationCoordinateRange [0, 0.996094], variableSampleLocations no, maxSampleLocationGridSize 1x1`；`raster-sloc-2` `SKIP`（`framebufferColorSampleCounts=0x1d` 不含 2 倍）；`raster-sloc-4`、`-8`、`-16` 都 `FAIL`，各 64 个像素错，全在斜边上，例如 4 倍 `px(0,0) 4 of 4 samples covered: got 30,110,50 want 40.0,200.0,70.0`。覆盖不随表变化，硬件光栅化不按这张表取点，按本页判据定为不支持：扩展缺省不报，开关保留供诊断 |

## 已知限制

- 只测 1×1 的采样位置网格，每个像素都用同一张表。网格大于 1×1 没有用例。
- 只测一张位置表（两列的棋盘式分布），不测通过 `vkCmdSetSampleLocationsEXT` 动态改表的那条路径。
- 只测颜色附件的解析结果，不测深度附件、也不测 `gl_SamplePosition` 的读数。
- 判据假定解析等于各采样值的算术平均。规范允许实现用别的取整方式，因此容差取 2。2 档时覆盖数相差 1 的三个通道差是 10、90、20，超出容差；8、16 档时相差 1 的差只有 2.5、22.5、5，2 档以外的高档在覆盖数只差 1 的像素上分辨不出。
- 画布只有 64×64，高档采样数的像素样本更密，能判出"表没生效"的像素比低档少。
