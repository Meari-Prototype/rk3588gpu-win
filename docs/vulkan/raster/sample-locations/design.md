# 采样位置的设计

本文件写采样位置表的格式与坐标换算、帧缓冲描述符里的指针怎样填、沿用固定表的三种情形、开关与能力属性，以及这些做法的选择。

术语见 [采样位置](README.md)（`VK-RAST-SLOC`）的术语表。以下文件都指 `mesa/src/mesa-26.0.8/` 下：`src/panfrost/vulkan/panvk_sample_locations.c`、`src/panfrost/vulkan/panvk_sample_locations.h`、`src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c`、`src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c`、`src/panfrost/vulkan/panvk_vX_physical_device.c`、`src/panfrost/lib/pan_samples.c`、`src/panfrost/lib/pan_desc.c`、`src/panfrost/compiler/pan_nir_lower_sample_position.c`、`src/vulkan/runtime/vk_graphics_state.c`。

## 概述

Mali 的帧缓冲描述符里有一个 64 位的采样位置表地址。硬件按采样号从这张表取点，片元着色器的 `gl_SamplePosition` 也读同一张表。驱动只换描述符里的一个地址，光栅化取点与 `gl_SamplePosition` 因此同时改变，不需要改着色器。

本模块的工作分两段：

- 编译期之外的纯函数：8:8 换算、整表生成、开关判定（`panvk_sample_locations.h`）。
- 绘制期：渲染通道第一次建帧缓冲描述符时生成表并填指针（`csf/panvk_vX_cmd_draw.c` 的 `get_fb_descs`）。

应用没有给自定义采样位置、或给的状态表达不了硬件表格式时，地址仍指向设备建时上传的固定表（`pan_samples.c` 的六种模式）。

## 表格式

表与 `pan_samples.c` 的固定表同布局：

| 项 | 取值 |
|---|---|
| 每点 | x、y 各一个 16 位整数，8:8 定点，单位 1/256 像素；x 在前，共 4 字节 |
| 采样点槽位 | 32 个，下标 0～31 对应采样号 |
| 原点项 | 下标 32，写 (128, 128)，即 (0.5, 0.5)；硬件按 32 取中心值 |
| 填充 | 下标 33～63，清零 |
| 整表 | 64 项 256 字节，与固定表的一种模式同大 |
| 对齐 | 256 字节（固定表每模式 256 字节，基址按此对齐） |

常量在 `panvk_sample_locations.h`：`PANVK_SAMPLE_LOCATION_ENTRY_SIZE`（4）、`_TABLE_ENTRIES`（32）、`_ORIGIN_INDEX`（32）、`_TABLE_SIZE`（256）、`_TABLE_ALIGN`（256）、`_ORIGIN_RAW`（128）。

### 坐标换算

`panvk_sample_location_encode` 把浮点坐标换成 16 位编码：

1. 乘 256，加 0.5 后截断，取最近的 1/256。
2. 坐标小于等于 0、以及 NaN，取 0。
3. 坐标大于等于 255/256 时，取 255。先判上界再转整数，无穷大不会越界。

报出的坐标范围是 `[0, 255/256]`，与这个换算一一对应。8:8 编码最大是 255，256（即 1.0）不出现。

`panvk_sample_locations_fill` 生成整表：前 n 项逐点编码，下标 32 写原点，其余槽位清零，生成前先把整块 256 字节清零。n 超过 32 时只写前 32 项，不越界。

### gl_SamplePosition 读同一张表

片元着色器读采样位置走 FAU（固定地址单元）的 SAMPLE 项（`bifrost_compile.c`、`valhall/va_pack.c`）。这一项是硬件特殊页里的槽位，指向帧缓冲描述符给出的那张表 `[推断]`。读表的算法是：`采样号 × 4` 得到表内偏移，读 16 位、按有符号整数转浮点再乘 1/256（`pan_nir_lower_sample_position.c`）。表里的值不超过 255，按有符号或无符号解码结果相同。

固定表也是按这个约定写的：同一张表既按采样号索引，也要在按 32 索引时读回原点（`pan_samples.c`）。

## 帧缓冲描述符里的表

渲染通道第一次建帧缓冲描述符时，`get_fb_descs` 按当前动态状态生成表：

1. 扩展已报出、应用已启用扩展、且这次绘制的管线打开了自定义采样位置，才走应用的表。
2. 从命令缓冲的描述符内存池取 256 字节、256 字节对齐的一块。
3. 按应用的坐标生成整表，写进这块内存。
4. 把帧缓冲参数的 `sample_positions` 指向它。

帧缓冲参数打包时写进描述符的第 4 个字（`Sample Locations`）（`genxml/v10.xml`、`lib/pan_desc.c`）。一次渲染通道实例只建一张表：所有层、所有绘制共用一个地址。表在 `get_fb_descs` 里生成一次，之后这个渲染通道的描述符已存在，不再重建。

渲染通道结束时若只有清屏、没有绘制，`vkCmdEndRendering` 也会走 `get_fb_descs`；那时用的仍是当前动态状态，清屏不看采样位置，结果不受影响（`csf/panvk_vX_cmd_draw.c`）。

## 沿用固定表的三种情形与日志

应用打开自定义采样位置、但状态表达不了硬件表格式时，本模块沿用设备建时上传的固定表：

| 情形 | 判据 | 日志里的原因文本 |
|---|---|---|
| 没有位置表 | 打开了自定义采样位置，但动态状态里没有位置表 | `no sample locations were set` |
| 每像素点数不符 | 每像素点数与帧缓冲的采样数不同 | `sampleLocationsPerPixel differs from the framebuffer sample count` |
| 网格过大 | 采样位置网格不是 1×1 | `the sample location grid is larger than 1x1` |

日志形如：

```
panvk: custom sample locations on command buffer 000001F2A3B4C5D0 ignored, using the fixed sample position table: the sample location grid is larger than 1x1 (per_pixel 4, framebuffer samples 4, grid 2x2; #1 of this kind)
```

一行写对象（命令缓冲地址）、原因、每像素点数、帧缓冲采样数、网格大小与这一类原因的累计次数。每种原因前 4 次各写一行，之后每 1024 次写一行，避免刷屏。固定表按帧缓冲的采样数选模式，行为与不报扩展时相同。

## 开关与能力属性

开关在第一次建物理设备时读一次，进程内复用，写一行日志（`panvk_sample_locations.c` 的 `panvk_sample_locations_env_init`）：

| 环境变量 | 取值 | 作用 |
|---|---|---|
| `RK_VK_SAMPLE_LOCATIONS` | `1` 打开，其余（含不设）关闭 | 采样位置的总开关，缺省关 |
| `RK_VK_GS` | `0` 关闭，其余（含不设）打开 | 几何着色器与光栅化补齐各项能力的总开关，采样位置跟随它 |

日志形如：

```
panvk: sample locations off (RK_VK_SAMPLE_LOCATIONS=unset, RK_VK_GS=unset); VK_EXT_sample_locations is advertised on v10 only and follows both switches, the hardware rasterizer honoring the table is unconfirmed
```

`RK_VK_GS` 有两个文件各读一次：`panvk_sample_locations.c` 的 `panvk_sample_locations_env_init`，与 `panvk_vX_physical_device.c` 的 `panvk_gs_enabled_init`。两处的取值规则必须一致：只有 `0` 关闭，其余取值与不设都打开。改一处要同时改另一处，否则采样位置的开关与其余能力的开关会对不上。

扩展与属性只在 v10、两个开关都打开时给值（`panvk_has_sample_locations`、`panvk_vX_physical_device.c`）：

| 项 | 取值 | 说明 |
|---|---|---|
| 扩展 | `VK_EXT_sample_locations` | 只随开关报 |
| `sampleLocationSampleCounts` | 设备支持的采样数 ∩ {1、4、8、16} | v10 没有 2 倍采样的固定模式（`lib/pan_desc.h`） |
| `maxSampleLocationGridSize` | 1×1 | 表只有一套坐标，每个像素用同一张表 |
| `sampleLocationCoordinateRange` | `[0, 255/256]` | 与 8:8 定点的换算范围一致 |
| `sampleLocationSubPixelBits` | 8 | 1/256 像素 |
| `variableSampleLocations` | `false` | 渲染通道实例内不变 |

`vkGetPhysicalDeviceMultisamplePropertiesEXT` 按 `sampleLocationSampleCounts` 回答网格上限：采样数在报出的集合里回 1×1，否则回 0×0（`panvk_sample_locations.c`）。

## 能力没打开时

- 扩展位是假，属性成员保持 0（物理设备属性表在填充前已清零）。
- `get_fb_descs` 里扩展判断先短路，只执行原来那两行：按帧缓冲采样数选固定表的模式，把地址计算来。命令流与改动前逐条相同。
- 开关关闭时只多一次开关查询与一次短路判断，不发命令、不分配内存。

## 并发与加锁

- 表的生成与指针填写在命令缓冲录制线程内进行，由应用按 Vulkan 的外部同步保证串行；没有本模块自己的锁。
- 开关在第一次建物理设备时读一次，之后只读。
- 描述符内存池的分配由命令缓冲自己的分配路径负责，失败时在命令缓冲上记错误。

## 依赖的原因

- 依赖 `src/panfrost/lib/pan_samples.c` 的固定表：表格式、原点项、六种模式的步长都以它为准，单测拿它逐项对表。
- 依赖片元着色器的采样位置降低：它按同一张表解码，驱动只换指针。
- 依赖命令缓冲的描述符内存池：表从那里分配，写完后由命令缓冲的提交路径刷到显存。
- 验证上的被依赖：`vkgeom -raster` 的四个采样位置用例（采样数 2、4、8、16）按本模块的做法判。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每个渲染通道实例在命令缓冲内存里生成一张 256 字节的表 | 自定义采样位置的坐标每个渲染通道可能不同，固定表只有六种标准布局；一个实例一张表与 `variableSampleLocations = false` 一致 | 在设备级生成所有可能的表；每个子通道一张表 | `get_fb_descs`；`panvk_sample_locations_fill` |
| 坐标按 8:8 定点编码，0 与 255/256 两端夹住 | 硬件表项是 16 位 8:8 定点，1.0 装不进 8 位整数部分；夹到 255 后与报出的 `[0, 255/256]` 范围一致 | 允许编码 256；四舍五入到最近的端点 | `panvk_sample_location_encode` |
| 原点写在下标 32 | 固定表按采样号索引时下标 0～31，按中心值索引时读下标 32；硬件与片元着色器共用同一张表 | 另建一张原点表 | `pan_samples.c`；`PANVK_SAMPLE_LOCATION_ORIGIN_INDEX` |
| 状态表达不了表格式时沿用固定表并写限次日志 | 应用的状态超出硬件表能力时，按固定表画至少不崩溃；日志写出原因与取值，便于判断是应用用法还是驱动限制 | 拒绝绘制；按应用坐标强行填入 | `csf/panvk_vX_cmd_draw.c` 的三种原因 |
| 扩展缺省不报，另需 `RK_VK_SAMPLE_LOCATIONS=1` | 硬件是否按这张表光栅化未确认；未确认前缺省报扩展会让应用得到错误结果 | 只要 v10 就报扩展 | 维护者决定；`panvk_has_sample_locations` |
| 采样位置网格只支持 1×1 | 描述符只有一个表地址，没有逐像素网格的存放位置 | 支持更大的网格并按像素选表 | `panvk_sample_locations_fill`；`get_fb_descs` |
| `RK_VK_GS` 在两个文件各读一次，规则必须一致 | 采样位置跟随几何着色器总开关，两处取值规则不同会让扩展报出与其余能力对不上 | 只在一处读，另一处引用结果 | `panvk_sample_locations_env_init`；`panvk_gs_enabled_init` |
