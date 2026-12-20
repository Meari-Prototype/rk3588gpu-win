# 几何着色器模拟的参考

本文件写几何各段程序从驱动取值的接口：图形 sysval 的字段、`*_poly` 内部指令的对应、统计地址的算式、推常量打包；另写开关、能力值与日志行。四段怎么分工见 [design.md](design.md)。

- 文档号：`VK-GTS-GEOM`。

## 1. 图形 sysval 的字段

几何各段（主 GS、count、pre-GS、rast）与软件顶点着色器都从图形 sysval 取值，即使主 GS、count、pre-GS 编成计算阶段。新增字段在 v10 下位于 `struct panvk_graphics_sysvals` 的末尾。

| 字段 | 大小 | 用途 | 谁填 |
|---|---|---|---|
| `poly.vertex_params` | 8 字节 | `poly_vertex_params` 的 GPU 地址：网格、顶点输出缓冲、索引缓冲 | 绘制准备。直接绘制由 CPU 写进命令缓冲的参数缓冲，间接绘制与图元重启由 libpan 内核在 GPU 上填 |
| `poly.geometry_params` | 8 字节 | `poly_geometry_params` 的 GPU 地址：图元网格、计数缓冲、输出索引缓冲、流输出偏移与统计 | 同上 |
| `stat_query.base` | 8 字节 | 管线统计结果缓冲的基址；没有活动的统计查询时是 0 | 绘制准备按命令缓冲的 `pipeline_stats.base` 填 |
| `stat_query.flags` | 4 字节 | 查询池创建时启用的 `VkQueryPipelineStatisticFlags` 位 | 同上，按 `pipeline_stats.flags` 填 |
| `stat_query.api_gs` | 4 字节 | 绑的是应用自己的几何着色器时 1，否则 0（含内部直通几何着色器） | 绘制准备按 `gfx.gs.shader` 与 `is_passthrough` 填 |
| `rast.provoking_last` | 4 字节 | 1 表示 `VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT`，0 表示首个顶点 | 绘制准备按 `VkPipelineRasterizationProvokingVertexStateCreateInfoEXT` 填 |
| `rast.rasterization_stream` | 4 字节 | 送光栅化的几何流号 | 绘制准备按 `VkPipelineRasterizationStreamCreateInfoEXT` 填 |
| `vs.instance_attribs` | 4 字节 | 第 i 位为 1 表示第 i 个顶点属性取自按实例前进的绑定。只有软件顶点着色器读：这类属性的 `LD_ATTR` 顶点号操作数换成实例号（[design.md 的软件顶点着色器](design.md#VK-GTS-GEOM-SWVS%20软件顶点着色器)）。占 `vs` 一组原有的补齐位，后面字段的偏移不变；v9 起才有 | 绘制准备按顶点输入状态的 `input_rate` 填 |

字段定义见 `panvk_shader.h` 的 `struct panvk_graphics_sysvals`。每绘制由 `cmd_prepare_draw_sysvals` 从命令缓冲状态抄进 sysval，三个统计字段与两个光栅化字段的写法在 `csf/panvk_vX_cmd_draw.c`。两个参数缓冲的地址在绘制准备时写进命令缓冲的 sysval：直接绘制在 `panvk_cmd_draw` 的上传之后写，间接绘制在 `panvk_cmd_draw_gs_indirect` 里写。

## 2. `*_poly` 内部指令的对应

| 内部指令 | 降低成 |
|---|---|
| `load_vertex_param_buffer_poly` | `poly.vertex_params` |
| `load_geometry_param_buffer_poly` | `poly.geometry_params` |
| `load_provoking_last` | `rast.provoking_last`（32 位，0 或 1） |
| `load_rasterization_stream` | `rast.rasterization_stream` |
| `load_stat_query_address_poly` | 按第 3 节计算出的地址；几何调用与几何图元两项还看 `stat_query.api_gs` |
| `load_ro_sink_address_poly` | 常数 `PAN_SHADER_OOB_ADDRESS`，即 `0x8000000000000000` |
| `ro_to_rw_poly` | 原样返回源地址 |

前五条在驱动的 sysval 降低里换掉（`panvk_vX_shader.c` 的 sysval 降低）；后两条在通用降低里处理（`panvk_nir_lower_poly_intrinsics`）。降完之后四段程序里没有 `*_poly` 内部指令，离线单测对四段逐条核对。

## 3. 统计地址的算式

第 i 个计数器的地址按启用的计数器压缩排列：

- 启用（`flags & (1 << i)` 非 0）：地址 = `base` + 8 × `popcount(flags & ((1 << i) - 1))`。
- 没启用：`PAN_SHADER_OOB_ADDRESS`，硬件读得 0、写被丢弃。
- 几何调用与几何图元两项还要 `api_gs` 非 0；为 0（内部直通几何着色器）时同样取只读汇点。裁剪两项不看 `api_gs`。

`i` 是 `src/poly` 的 `PIPE_STAT_QUERY_*` 下标。前 11 个的次序与 `VkQueryPipelineStatisticFlagBits` 的位序一致，因此第 i 个对应 `1 << i` [参考: src/gallium/include/pipe/p_defines.h:578-594] [SDK: include/vulkan/vulkan_core.h:2868-2878]。

关闭的计数器指只读汇点。可写汇点是设备级的一页 `poly_sink`，启动时清零，谁也不读它的内容：直接绘制的两个参数缓冲把统计与流输出的可写字段都指向它。算式在 `panvk_nir_stat_query_address`，驱动与离线单测共用。Asahi 的 Vulkan 驱动用同一套压缩寻址，关闭时指一张 scratch 页 [参考: src/asahi/vulkan/hk_nir_lower_descriptors.c:491-533]。

## 4. 推常量打包

- 四段用应用给几何阶段的用户推常量，取自 `cmdbuf->state.push_constants.data`。
- 每段按自己的 FAU 布局打包一份，地址存 `cmdbuf->state.gfx.gs.push_uniforms[段]`。段号用变体序号：rast 是 0、主 GS 是 1、count 是 2、pre-GS 是 3。
- 每绘制重打包。参数缓冲与统计地址每绘制都变，缓存地址没有意义。
- 主 GS、count、pre-GS 的 `info.stage` 是计算，rast 是顶点。打包按变体上的 `is_poly_gs` 选图形 sysval 与几何着色器的槽，不按 `info.stage` 选，也不与顶点着色器共用推常量。

一段程序实际用到的 sysval 加用户推常量不超过 64 个 FAU（`FAU_WORD_COUNT`），超过时构建里的断言报错。

## 5. 开关与能力值

| 开关 | 取值 | 缺省 | 生效时机 | 行为 |
|---|---|---|---|---|
| `RK_VK_GS` | `0` 关闭，其余打开 | 打开 | 建物理设备时读一次 | 关闭时 v10 不报 `geometryShader`、`shaderTessellationAndGeometryPointSize`、`VK_EXT_transform_feedback` 与 `pipelineStatisticsQuery` |

v12、v13 本来就不报这些项，`RK_VK_GS` 对它们没有作用。读法照 D3D 一侧的 `RK_GS`：`os_get_option` 取环境变量，只有值恰好是字符串 `0` 时关闭。读一次后缓存在文件里的静态变量，同一进程的后续 `get_physical_device_extensions`、`get_physical_device_features` 与 `get_physical_device_properties` 都用这一次的结果。

能力值（都在 `panvk_vX_physical_device.c`）：

- `geometryShader`、`shaderTessellationAndGeometryPointSize`：等于开关。
- `VK_EXT_transform_feedback`：扩展表项等于开关；`transformFeedback` 与 `geometryStreams` 两项特性等于开关。
- `transformFeedbackDraw` 与 `transformFeedbackQueries`：等于开关。查询的两个计数器由 pre-GS 写，按字节数绘制由 libpan 内核在 GPU 上算顶点数。其余变换反馈限制照 hk 填，能力关掉时为 0。
- `pipelineStatisticsQuery`：等于开关。9 个计数器都已接上，几何两项与有几何着色器时的裁剪两项由 pre-GS 写，片元调用由片元着色器原子加。
- 几何限制值：`maxGeometryShaderInvocations` 32、输入与输出分量各 128、输出顶点与总输出分量各 1024，能力关掉时为 0。
- `multiviewGeometryShader`：`false`，原因见 [README 的能力与限制](README.md#能力、限制与开关)。

## 6. 日志行

| 日志 | 层 | 含义 |
|---|---|---|
| `panvk: geometry shader support enabled (v10, RK_VK_GS=unset); <能力名单> follow this switch; …` | `mesa_logi` | v10 且开关打开：名单里的能力都报 `true`，扩展报存在 |
| 同一行，`support disabled (v10, RK_VK_GS=0)` | `mesa_logi` | `RK_VK_GS=0`：名单里的能力都不报 |
| 同一行，`support not supported (v12, RK_VK_GS=unset)` 或 `v13` | `mesa_logi` | v12、v13 不报这些项，与开关无关 |
| `panvk: geometry shader '<名字>': panvk_nir_lower_gs (poly_nir_lower_gs) failed` | `mesa_loge` | poly 拆四段失败，建着色器回 `VK_ERROR_UNKNOWN`；着色器没有名字时写 `unnamed` |

绘制被丢弃时的日志都以 `panvk: geometry draw on command buffer <地址> skipped:` 开头，写原因字符串与字段取值，同一原因前 4 次、之后每 1024 次写一行，行末 `#N of this kind` 是这种原因的第几次。原因有 11 种：8 种是直接绘制的 32 位溢出（`vertices`、`instances`、`value`），3 种是 heap 无法创建、CPU 计算出的 heap 用量上界超过 64 MiB、动态形状的主 GS 没有二进制。字段、取值与查法见[排障](troubleshooting.md)。

内部直通几何着色器编不出来时另写一行 `panvk: draw on command buffer <地址> skipped: the internal passthrough geometry shader could not be created`，字段是输入图元、顶点着色器输出个数、流输出个数、裁剪与剔除距离个数。
