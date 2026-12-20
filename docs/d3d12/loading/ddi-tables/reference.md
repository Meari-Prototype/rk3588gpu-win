# 函数表与未实现项的参考

上级：[函数表与未实现项](README.md)。表的版本与项数、桩的做法与设计选择见 [design.md](design.md)。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `d3d12_ddi_stubs_device_core` | `pfnFillDDITable` | 入：`D3D12DDI_DEVICE_FUNCS_CORE_0109 *`。无返回值 | 把设备核心表的 124 项填成桩；表为空时直接返回 |
| `d3d12_ddi_stubs_command_list` | `pfnFillDDITable` | 入：`D3D12DDI_COMMAND_LIST_FUNCS_3D_0108 *`。无返回值 | 把命令列表表的 75 项填成桩 |
| `d3d12_ddi_stubs_command_queue` | `pfnFillDDITable` | 入：`D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001 *`。无返回值 | 把命令队列表的 5 个函数指针填成桩，两个 `void*` 占位写空指针 |
| `d3d12_ddi_stubs_dxgi_1_4` | `pfnFillDDITable` | 入：`DXGI1_4_DDI_BASE_FUNCTIONS *`。无返回值 | 把 DXGI 1.4 表的 21 项填成桩 |
| `d3d12_ddi_stubs_dxgi_1_5` | 成员名单与桩的单测 | 入：`DXGI1_5_DDI_BASE_FUNCTIONS *`。无返回值 | 把 DXGI 1.5 表的 22 项填成桩；填表入口把 176 字节一律按 1.6.1 填，不调用它 |
| `d3d12_ddi_stubs_dxgi_1_6_1` | `pfnFillDDITable` | 入：`DXGI1_6_1_DDI_BASE_FUNCTIONS *`。无返回值 | 把 DXGI 1.6.1 表的 22 项填成桩 |
| `d3d12_ddi_stubs_extended_features_0096` | `pfnFillDDITable` | 入：`D3D12DDI_EXTENDED_FEATURES_FUNCS_0096 *`。无返回值 | 把扩展特性表（0096 版，表类型 27）的四项填成桩；填表入口随后经 `d3d12_ext_features_install` 把四项换成按登记表分派的真函数 |
| `d3d12_ddi_stubs_video_device` | `pfnFillDDITable` | 入：`D3D12DDI_DEVICE_FUNCS_VIDEO_0082_0 *`。无返回值 | 把设备视频表的 26 项填成桩 |
| `d3d12_ddi_stubs_video_decode_list`、`d3d12_ddi_stubs_video_process_list`、`d3d12_ddi_stubs_video_encode_list` | `pfnFillDDITable` | 入：各自 0094 版结构指针。无返回值 | 把三张视频命令列表表的 15、15、18 项填成桩 |
| `d3d12_ddi_stubs_video_queue` | `pfnFillDDITable` | 入：`D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020 *`。无返回值 | 把视频队列表的 5 项填成桩；解码、处理、编码三种表类型共用 |
| `struct d3d12_ddi_tables` | 各区函数 | 十三个表指针：`device_core`、`command_list`、`command_queue`、`dxgi_1_4`、`dxgi_1_5`、`dxgi_1_6_1`、`extended_features_0096`、`render_pass_0053`、`video_device`、`video_decode_list`、`video_process_list`、`video_encode_list`、`video_queue`，另有 `video_queue_type` | 表的指针；本次那张表非空，填好桩后交给各区。视频的五个指针按本次表类型设置，其余为空；`video_queue_type` 只在填视频队列表时有值。十一个区都不写 `extended_features_0096` 与 `render_pass_0053` |
| `d3d12_ddi_area_memory` 等十一个区函数 | `d3d12_ddi_tables_fill` | 入：`const struct d3d12_ddi_tables *`。无返回值 | 按 [design.md](design.md) 的"填表的次序与按区"覆盖本区的项；十一个区都有实现，各区装的项见该节的区表（textures 区装设备核心表的四项；pipelines 区装设备核心表的 46 项，含第 83 项 `pfnRetrieveShaderComment`、把下标 `114` 的 `pfnSetBackgroundProcessingMode` 装成 `d3d12_bgp_set_mode`，以及下标 `115`、`116` 的 `pfnCalcPrivateAddToStateObjectSize` 与 `pfnAddToStateObject`；present 区装设备核心表 1 项、命令列表表的 `pfnBlt` 与 `pfnPresent`、DXGI 表的十九项；video 区装五张视频表上的实现） |
| `d3d12_ddi_tables_fill` | 适配器入口的 `pfnFillDDITable` | 入：适配器对象内嵌的 `struct d3d12_ddi_tables_state *`、表类型、`VOID *pTable`、表大小、表号、`D3D12DDI_HRTTABLE`。返回 `S_OK`；表类型不认识时 `E_NOTIMPL`；`pTable` 为空、大小不符、命令列表表号越界时 `E_INVALIDARG` | 填表入口；`state` 不得为空 |
| `d3d12_ddi_tables_get_optional` | 适配器入口的 `pfnGetOptionalDDITables` | 入：`UINT32 *puEntries`、`D3D12DDI_TABLE_REQUEST *`。返回 `S_OK` 且 `*puEntries` 置 0；`puEntries` 为空时 `E_INVALIDARG` | 回 0 张可选表，与微软示例驱动相同 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:406-416] |
| `struct d3d12_ddi_tables_state` | 适配器对象 | 成员：`command_list[2]`、`video_decode_list`、`video_process_list`、`video_encode_list`（都是 `D3D12DDI_HRTTABLE`），`UINT build`，`UINT video_feature_version` | 命令列表表按表号、三张视频命令列表表各按表类型记录的运行时表句柄；`build` 是建设备时运行时选的 DDI 构建号（0 表示还没有建设备），填表按它取核心表与命令列表表的大小与结构；`video_feature_version` 是本适配器启用的 VIDEO 特性版本（0 表示还没有启用），填表按它取视频三张表的结构 |
| `d3d12_ext_features_install` | `d3d12_ddi_tables_fill` | 入：`D3D12DDI_EXTENDED_FEATURES_FUNCS_0096 *`。无返回值 | 把扩展特性表的四项装成按登记表分派的真函数 |
| `d3d12_asd_install` | `d3d12_ddi_tables_fill` | 入：`D3D12DDI_SHADERCACHE_FUNCS_0118 *`。无返回值 | 把着色器缓存函数表（表类型 30）的一个入口装成 `pfnShaderCacheGetCaps`；不看特性 4 的启用状态 |

- 填表次序（一次调用只有一张表）：先按表类型核对大小，再调用本次那张表的 `d3d12_ddi_stubs_*`（扩展特性表随后经 `d3d12_ext_features_install` 换成真函数；着色器缓存函数表没有桩，经 `d3d12_asd_install` 装上），然后依次 `d3d12_ddi_area_memory`、`d3d12_ddi_area_textures`、`d3d12_ddi_area_descriptors`、`d3d12_ddi_area_root_signature`、`d3d12_ddi_area_pipelines`、`d3d12_ddi_area_command_lists`、`d3d12_ddi_area_queues`、`d3d12_ddi_area_queries`、`d3d12_ddi_area_indirect`、`d3d12_ddi_area_present`、`d3d12_ddi_area_video`，最后 `d3d12_ddi_fill_render_pass` 装渲染通道表的两项。设备核心表、命令列表表与视频三张表填在局部的基表里，再按档或按 VIDEO 启用版本写进运行时给的表，见 [design.md](design.md) 的"填表的次序与按区"。
- 桩不解引用任何实参；填桩函数在表为空时直接返回。
- 表的大小取精确相等（64 位）：设备核心表按版本档表取，0110 档 992、0111 与 0112 档 1000、0113～0118 档 1024 字节；命令列表 600、命令队列 56、扩展特性 32、渲染通道 16、着色器缓存的函数表 8、视频解码命令列表 120、视频队列 40 字节；设备视频、视频处理命令列表与视频编码命令列表在 VIDEO 启用 44 时是 208、120、152 字节，启用 30 或尚未启用时是 208、120、144 字节。还没有建设备时核心表与命令列表表按 0110 档。DXGI 168 字节按 1.4 填，176 字节按 1.6.1 填（本驱动报告的版本档最低是 0110）。命令列表表号取 0 与 1；三张视频命令列表表的表号仅收 0，其余拒绝。

## 生成脚本

| 项 | 内容 |
|---|---|
| 命令 | `python -I src/panfrost/d3d12/gen_ddi_members.py --wdk-um <WDK 的 um 目录> --sdk-um <SDK 的 um 目录>` |
| 校验 | 同一命令加 `--check`：重新生成并与 `d3d12_ddi_members.h` 按行比对（不计行尾的 CRLF 与 LF），不同时写出第一处不同的行号并以退出码 1 结束，相同时 0；读不到已提交的文件或它不是 UTF-8 时退出码 2 |
| 退出码 | 0 生成成功或文件一致；1 有不一致（`--check`）；2 `--check` 读不到已提交的文件或它不是 UTF-8，或写不出输出文件。读不到头文件或遇到下面的停止条件时，脚本以 `error:` 开头的一行结束，退出码是 1（`SystemExit` 带字符串） |
| 输出 | 缺省写在脚本同目录的 `d3d12_ddi_members.h`；`--output` 可改 |
| 读入 | `<WDK 的 um 目录>/d3d12umddi.h` 与 `<SDK 的 um 目录>/dxgiddi.h` |
| 读出的结构 | `D3D12DDI_DEVICE_FUNCS_CORE_0109`、`D3D12DDI_COMMAND_LIST_FUNCS_3D_0108`、`D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001`、`D3D12DDI_EXTENDED_FEATURES_FUNCS_0096`、`DXGI1_4_DDI_BASE_FUNCTIONS`、`DXGI1_5_DDI_BASE_FUNCTIONS`、`DXGI1_6_1_DDI_BASE_FUNCTIONS`、`D3D12DDI_DEVICE_FUNCS_VIDEO_0082_0`、`D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_DECODE_0094`、`D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0094`、`D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0094`、`D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020`；新版表清单另读八个结构：`D3D12DDI_DEVICE_FUNCS_CORE_0111`、`_0112`、`_0113`、`_0116`，`D3D12DDI_COMMAND_LIST_FUNCS_3D_0114`，`D3D12DDI_DEVICE_FUNCS_VIDEO_0110`，`D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0106`，`D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0103` |
| 停止条件 | 结构名找不到、成员声明跨行、成员名不以 `pfn` 开头、同一张表内重名 |

- 脚本只读成员名，不解析函数原型；改名或增删成员后重新生成并提交。
- 生成的名单头不参与行数统计，提交进仓库；构建不调用脚本。

## 生成的宏

| 宏 | 内容 |
|---|---|
| `D3D12_DDI_DEVICE_CORE_MEMBERS(X)` | 设备核心表的 X 宏名单，每项 `X(成员名, 序号)`，124 项 |
| `D3D12_DDI_COMMAND_LIST_MEMBERS(X)` | 命令列表表，75 项 |
| `D3D12_DDI_COMMAND_QUEUE_MEMBERS(X)` | 命令队列表，7 项（含两个 `void*` 占位） |
| `D3D12_DDI_DXGI_1_4_MEMBERS(X)` | DXGI 1.4 表，21 项 |
| `D3D12_DDI_DXGI_1_5_MEMBERS(X)` | DXGI 1.5 表，22 项 |
| `D3D12_DDI_DXGI_1_6_1_MEMBERS(X)` | DXGI 1.6.1 表，22 项 |
| `D3D12_DDI_EXTENDED_FEATURES_0096_MEMBERS(X)` | 扩展特性表（0096 版，表类型 27），4 项 |
| `D3D12_DDI_VIDEO_DEVICE_MEMBERS(X)` | 设备视频表（0082_0 版），26 项 |
| `D3D12_DDI_VIDEO_DECODE_LIST_MEMBERS(X)` | 视频解码命令列表表（0094 版），15 项 |
| `D3D12_DDI_VIDEO_PROCESS_LIST_MEMBERS(X)` | 视频处理命令列表表（0094 版），15 项 |
| `D3D12_DDI_VIDEO_ENCODE_LIST_MEMBERS(X)` | 视频编码命令列表表（0094 版），18 项 |
| `D3D12_DDI_VIDEO_QUEUE_MEMBERS(X)` | 视频队列表（0020 版），5 项 |
| `D3D12_DDI_VIDEO_PERMANENT_STUBS(X)` | 视频永久桩名单，每项 `X(表宏名, 成员名)`，21 项，规则见[视频接口的参考](../../../video/d3d12-video/ddi/reference.md)的"永久桩" |
| `D3D12_DDI_DEVICE_CORE_MEMBER_COUNT` 等十二个 | 每份名单的槽位数 |
| `D3D12_DDI_VIDEO_PERMANENT_STUB_COUNT` | 永久桩名单的项数，21 |
| `<新版表宏>_SAME(X)`、`<新版表宏>_CHANGED(X)`、`<新版表宏>_NEW(X)` | 八张新版表各三个，每项 `X(成员名, 序号)`：与基表同一下标上同型、换型与新增的项。新版表宏是 `D3D12_DDI_DEVICE_CORE_0111`、`D3D12_DDI_DEVICE_CORE_0112`、`D3D12_DDI_DEVICE_CORE_0113`、`D3D12_DDI_DEVICE_CORE_0116`、`D3D12_DDI_COMMAND_LIST_0114`、`D3D12_DDI_VIDEO_DEVICE_0110`、`D3D12_DDI_VIDEO_PROCESS_LIST_0106` 与 `D3D12_DDI_VIDEO_ENCODE_LIST_0103`；各表三类的项数见 [design.md](design.md) 的"成员名单的生成"。一类为空时是不带续行符的空宏 |

- 用法：用不同的 `X` 展开同一份名单，生成填桩语句、成员名数组或核对语句。名单里命令队列表的两个占位仍然列出。
- 序号从 0 起、按表内顺序；桩的模板用序号取成员名。

## 返回值

| 返回类型 | 返回值 |
|---|---|
| `HRESULT` | `E_NOTIMPL`（0x80004001）；扩展特性表的四项按登记表回答（缺省两个查询报着色器缓存与渲染通道两个特性 `[4, 10]`；特性、版本或回调表类型不在登记表里时启用与回调表登记回 `E_INVALIDARG`），见 [design.md](design.md) 的"扩展特性表（表类型 27）" |
| `VOID` / `void` | 无返回值；不写输出，不调用运行时的错误回调 |
| `SIZE_T` | 64（`CalcPrivate*Size` 一族） |
| `void*` | 空指针（含命令队列表的两个占位槽位） |
| 其余类型（`UINT`、`BOOL`、GPU 地址、按值返回的结构与枚举） | 值初始化的零 |

- 十二个表结构的 354 个槽位中，视频五张表有 79 个函数指针：`VOID` 55、`HRESULT` 16、`SIZE_T` 8。
- `SIZE_T` 与 `D3D12DDI_GPU_VIRTUAL_ADDRESS` 是同一个底层类型，按函数签名区分；`pfnCheckResourceVirtualAddress` 回 0。三种 `SIZE_T` 签名见 [design.md](design.md) 的"桩的返回值"。
- 本驱动不支持、但答复确定的查询（节点映射、工作图内存需求、元命令三项、扩展特性两个查询、设备视频表的 `pfnGetCaps`）是真函数，答复见 [design.md](design.md) 的"有确定答复的查询"与[视频接口的参考](../../../video/d3d12-video/ddi/reference.md)。光线追踪的两项查询已改为实现（`pfnCheckDriverMatchingIdentifier` 与 `pfnGetRaytracingAccelerationStructurePrebuildInfo`），判据是适配器回答的层级不低于 1.0，见[光线追踪的参考](../../advanced/raytracing/reference.md)。两个格式入口的完整日志行在[格式表与格式能力](../../textures/formats/reference.md)的"日志行"。
- 光线追踪的十一项已不再是桩：设备核心表的下标 105～107 与 110～113 七项（求大小、建立、销毁、取标识、取着色器栈大小、读与写管线栈大小）、下标 115、116 两项（`pfnCalcPrivateAddToStateObjectSize`、`pfnAddToStateObject`）与命令列表表的下标 63、64 两项（`pfnSetPipelineState1`、`pfnDispatchRays`）。前九项由 `d3d12_pipeline_area.c` 的 pipelines 区装成 `d3d12_rt_state_object.c` 的函数，后两项由 `d3d12_cmd_area.c` 的 command_lists 区装成 `d3d12_cmd_rays.c` 的函数。它们的入口、返回码与日志行见[光线追踪的参考](../../advanced/raytracing/reference.md)的"设备核心表的七个状态对象入口"、"设备核心表的两个追加入口"与"命令列表表的五个入口"。
- 各项的返回值是"未实现"的最小取值，所属模块实现该项后换成真实现。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `ddi stub: <表名> <成员名>, not implemented` | 桩第一次被调用 | 每个成员名一行；表名取 `d3d12_ddi_stubs.cpp` 的 `ddi_table_names` 十二项之一：`device core`、`command list`、`command queue`、`DXGI 1.4`、`DXGI 1.5`、`DXGI 1.6.1`、`extended features 0096`、`video device`、`video decode list`、`video process list`、`video encode list`、`video queue` |
| `pfnGetSupportedExtendedFeatures: device <设备> HighestAllowedFeatureNumber=<号> *puFeatures in=<个数>: no extended feature supported, *puFeatures=0` 与 `pfnGetSupportedExtendedFeatureVersions: device <设备> Feature=<号>: no extended feature supported, *puFeatureVersions=0` | 登记表里没有可报的行（上限低于 4，或查询的特性不报） | 仅写第一次 |
| `pfnGetSupportedExtendedFeatures: device <设备> HighestAllowedFeatureNumber=<号> *puFeatures in=<个数>: report <个数> feature(s), first=<特性号> (count only)` | 两段式查询的第一段，仅写个数 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatures: device <设备> HighestAllowedFeatureNumber=<号> *puFeatures in=<个数>: wrote <个数> feature(s), first=<特性号>` | 两段式查询的第二段，写满数组 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatures: device <设备> HighestAllowedFeatureNumber=<号> *puFeatures=<个数> is smaller than the <个数> supported feature(s), return E_INVALIDARG (0x80070057)` | 数组容量不足 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatureVersions: device <设备> Feature=<号>: <个数> version(s), first=<版本> (count only)` 与同形的 `wrote <个数> version(s), first=<版本>` | 版本查询的两段 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatureVersions: device <设备> Feature=<号> *puFeatureVersions=<个数> is smaller than the <个数> version(s), return E_INVALIDARG (0x80070057)` | 版本数组容量不足 | 仅写第一次 |
| `pfnEnableExtendedFeature: device <设备> Feature=<号> Version=<版本>: enabled` 与 `pfnEnableExtendedFeature: video feature (2) version <版本> enabled on device <设备>, the video function tables answer from now on` | 启用成功，VIDEO 行另写一行 | 仅写第一次 |
| `pfnEnableExtendedFeature: render pass feature (10) version <版本> enabled on device <设备>, pfnBeginRenderPass and pfnEndRenderPass answer from now on` | 渲染通道一行启用成功 | 仅写第一次 |
| `pfnEnableExtendedFeature: shader caching feature (4) version <版本> enabled on device <设备>, the shader cache callbacks come next` | 着色器缓存一行启用成功，已置 `shader_cache_enabled` | 仅写第一次 |
| `pfnEnableExtendedFeature: invalid argument: device <设备> Feature=4 FeatureVersion=<版本>, return E_INVALIDARG (0x80070057)` | 着色器缓存一行的设备句柄为空 | 仅写第一次 |
| `pfnSetExtendedFeatureCallbacks: device <设备> Table=<表类型> TableSize=<字节数>: passed to feature <特性号>` | 回调表交给登记行 | 仅写第一次 |
| `pfnSetExtendedFeatureCallbacks: device <设备> stored D3D12DDI_SHADERCACHE_CALLBACKS_0021: pfnShaderCacheGetValueCb=<set 或 NULL> pfnShaderCacheStoreValueCb=<set 或 NULL>, Table=10 TableSize=<字节数>` | 着色器缓存一行把版本 1 的回调表按值存进设备对象 | 仅写第一次 |
| `pfnSetExtendedFeatureCallbacks: device <设备> stored D3D12DDI_SHADERCACHE_CALLBACKS_0118: pfnShaderCacheGetValueCb=<set 或 NULL> pfnShaderCacheStoreValueCb=<set 或 NULL> pfnShaderCacheUnusedValueCb=<set 或 NULL>, Table=10 TableSize=24` | 启用版本 3 时把 24 字节的回调表按值存进设备对象 | 仅写第一次 |
| `pfnSetExtendedFeatureCallbacks: invalid argument: device <设备> Table=10 pTable=<指针> TableSize=<字节数> Expected=(24) (D3D12DDI_SHADERCACHE_CALLBACKS_0118, exact), return E_INVALIDARG (0x80070057)` | 启用版本 3 而回调表为空或大小不等于 24 字节 | 仅写第一次 |
| `pfnSetExtendedFeatureCallbacks: invalid argument: device <设备> Table=10 pTable=<指针> TableSize=<字节数> Expected>=(<字节数>) (D3D12DDI_SHADERCACHE_CALLBACKS_0021), return E_INVALIDARG (0x80070057)` | 表类型 10 但表为空或大小装不下整张表；设备句柄为空时另有一行同形不带 `Expected` | 仅写第一次 |
| `pfnEnableExtendedFeature: device <设备> Feature=<号> Version=<版本>: feature is not registered, return E_INVALIDARG (0x80070057)`（另有 `feature is not reported by this device` 与 `version is not one of the supported versions` 两种） | 启用的三种拒绝原因 | 同一原因仅写第一次 |
| `pfnSetExtendedFeatureCallbacks: device <设备> Table=<表类型> TableSize=<字节数> pTable=<指针>: no feature registers this callback table type, return E_INVALIDARG (0x80070057)` | 回调表类型没有对应的登记行 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatures: invalid argument: device <设备> puFeatures is NULL, return E_INVALIDARG (0x80070057)`（`pfnGetSupportedExtendedFeatureVersions` 同形，另写 `Feature=<号>`） | 计数指针为空 | 仅写第一次 |
| `pfnCheckDriverMatchingIdentifier: device <设备> SerializedDataType=<类型> pIdentifier=<NULL 或 non-NULL> DriverOpaqueGUID=<GUID> DriverOpaqueVersioningData=<十六进制>: ... return D3D12DDI_DRIVER_MATCHING_IDENTIFIER_<状态> (<值>)` | 驱动匹配标识的答复。层级低于 1.0（适配器回答 `RaytracingTier` 0）时是 `raytracing tier is 0 (the adapter answers RaytracingTier 0, see the pfnGetCaps Type=1006 line for the reason), this driver has no serialized data (raytracing is not supported), return ... UNSUPPORTED_TYPE (1)`；层级不低于 1.0 时是四种状态之一，见[光线追踪的参考](../../advanced/raytracing/reference.md) | 每种数据类型仅写第一次 |
| `pfnEnumerateMetaCommands: device <设备> *pNumMetaCommands in=<个数> pDescs=<NULL 或 non-NULL>: no meta command supported, *pNumMetaCommands=0, return S_OK` | 元命令枚举报 0 个 | 仅写第一次 |
| `pfnEnumerateMetaCommands: invalid argument: device <设备> pNumMetaCommands is NULL, return E_INVALIDARG (0x80070057)` | 计数指针为空 | 仅写第一次 |
| `pfnEnumerateMetaCommandParameters: device <设备> CommandId={<GUID>} Stage=<阶段>: no meta command supported, return E_INVALIDARG (0x80070057)` | 没有元命令与 `CommandId` 对应 | 仅写第一次 |
| `pfnGetMetaCommandRequiredParameterInfo: meta command <句柄> Stage=<阶段> ParameterIndex=<下标> pInfo=<NULL 或 non-NULL>: no meta command supported, wrote ResourceSize=0` | 必需参数信息写 0 | 仅写第一次 |
| `pfnGetMipPacking: resource <资源>: reserved resource, NumPackedMips=<级数> NumTilesForPackedMips=<块数> (per slice)` | 保留资源的打包 mip 级数与每切片块数，取自 `d3d12_reserved.c` 建出的块号空间；保留缓冲没有打包级，两项为 0 | 第一次写关键行；之后详细开关打开时每次写详细行，关闭时只计数 |
| `pfnGetMipPacking: device <设备> resource <资源> (Width=<宽> Height=<高> MipLevels=<级数> Layout=<布局>): tiled resources are not supported, wrote NumPackedMips=0 NumTilesForPackedMips=0; this resource is not a reserved resource` | 资源不是保留资源，打包 mip 的两个输出写 0；资源描述取不到时括号内写 `unknown` | 同上 |
| `pfnGetRaytracingAccelerationStructurePrebuildInfo: device <设备> Type=<类型> Flags=0x<标志> NumDescs=<个数> pInfo=<NULL 或 non-NULL>: ...` | 预建信息的答复。层级低于 1.0（适配器回答 `RaytracingTier` 0）时是 `raytracing is not supported, wrote zero sizes (raytracing tier is 0: the adapter answers RaytracingTier 0, see the pfnGetCaps Type=1006 line for the reason)`；层级不低于 1.0 时是 `sizes result=<字节> (rounded up to <字节> for the 256-byte alignment) build_scratch=<字节> update_scratch=<字节>`，见[光线追踪的参考](../../advanced/raytracing/reference.md) | 仅写第一次 |
| `pfnGetWorkGraphMemoryRequirements: state object <句柄> pProgramName=<NULL 或 non-NULL> pRequirements=<NULL 或 non-NULL>: work graphs are not supported, wrote zero requirements` | 工作图内存需求写 0 | 仅写第一次 |
| `pfnCheckFormatSupport: format <号> -> 0x<位>` 与 `pfnCheckMultisampleQualityLevels: format <号> samples <个数> flags 0x<标志> -> <档数>` | 两个格式入口的回答 | 见[格式表与格式能力](../../textures/formats/reference.md)的"日志行" |
| `pfnQueryNodeMap: device <设备> NumPhysicalAdapters=<个数>, one node: map[0]=0` | 节点映射真函数把数组写满 | 仅写第一次 |
| `pfnQueryNodeMap: invalid argument: device <设备> NumPhysicalAdapters=<个数> pMap=<NULL 或 non-NULL>, nothing written` | 节点映射的参数不合法（个数为 0 或数组为空） | 同一原因仅写第一次 |
| `pfnQueryNodeMap: NumPhysicalAdapters=<个数> exceeds the one node of this adapter, map entries 1..<末项> set to HIDE_NODE (0xffffffff)` | 运行时给的物理适配器个数超过本驱动的 1 个节点 | 仅写第一次 |
| `summary CloseAdapter: ddi_stub_log:<成员名> x<次数>` | 计数汇总里的桩条目 | 成员被调用两次以上时由 `CloseAdapter` 写出 |
| `summary CloseAdapter: <函数名>:<原因键> x<次数>` | 计数汇总里有确定答复的查询的条目，函数名是实现它的函数（例如 `d3d12_query_node_map:one node`、`d3d12_indirect_enumerate_meta_commands:none`） | 同上 |
| `ddi trace: device core <成员名>: call <N> <句柄与参数字段>` | 着色器的 14 个入口（四个求大小、九个建立与 `pfnDestroyShader`）与管线状态的 3 个入口（求大小、建立与销毁）之一的参数全文，成员与做法见 [design.md](design.md) 的"pipelines 区" | 详细开关打开时，每项每进程的前 8 次 |
| `ddi trace: device core <成员名>: call <N> (continued): <字段>` | 上一行装不下时的续行，在字段的边界换行 | 同上 |
| `… code=DXBC container version=<主>.<次> size=<字节数> parts=<个数> <FourCC>:<大小>,…` | 参数行里的着色器代码段：DXBC 容器 | `pShaderCode` 以 `DXBC` 开头 |
| `… code=DXIL program program=<类型>_<主>_<次> (0x<8 位>) size=<字节数> (<双字数> dwords) dxil_version=0x<值> bitcode_offset=<字节> bitcode_size=<字节> bitcode_magic=<BC C0DE\|not BC C0DE> first<字节数>=<十六进制>`（字节数通常是 64，可读范围更短时取可读的字节数） | 参数行里的着色器代码段：DXIL 程序头。开发板实测运行时交来的计算着色器是这一种，`program=cs_6_0 (0x00050060)` | 第 3 个双字是 `DXIL` |
| `… code=unknown first<字节数>=<十六进制>` | 参数行里的着色器代码段：两种头都不是 | 其余情形；头里的长度不合法时段末另写括号里的原因，例如 `(program size is smaller than the 24-byte header)` |
| `summary CloseAdapter: ddi_trace:<成员名> x<次数>` | 计数汇总里上面 17 个入口的条目 | 成员被调用至少两次时 |
| `pfnFillDDITable: filled <表名> table, TableType=<类型> TableSize=<字节数> TableNum=<表号>` | 一张表已填满桩并按区覆盖 | 每张表第一次填时一行；表名取 `d3d12_ddi_tables.c` 的 `d3d12_ddi_table_name` 十四项之一：`device core`、`command list`、`command queue`、`DXGI`、`extended features 0096`、`render pass 0053`、`shader cache funcs 0118`、`video device`、`video decode list`、`video process list`、`video encode list`、`video decode queue`、`video process queue`、`video encode queue` |
| `pfnFillDDITable: fill before device creation, using 0110 layout` | 还没有建设备（适配器上没有记下 DDI 构建号）时要任何一张表；设备核心表与命令列表表按最低档 0110 取大小与结构 | 仅写第一次 |
| `pfnFillDDITable: video table requested before the video feature is enabled, using the 0099_0 (30) layout` | 适配器上没有 VIDEO 的启用记录时要七种视频表类型之一；设备视频表与视频处理、视频编码命令列表表按版本 30 的结构取大小与结构 | 仅写第一次 |
| `pfnFillDDITable: invalid size: TableType=<类型> TableSize=<字节数> Expected=<期望> TableNum=<表号>, return E_INVALIDARG (0x80070057)` | 表大小不是该类型的大小；DXGI 的期望写成两个大小 | 同一表类型仅写第一次 |
| `pfnFillDDITable: invalid argument: pTable is NULL, TableType=<类型> TableSize=<字节数> TableNum=<表号>, return E_INVALIDARG (0x80070057)` | 表指针为空 | 同一表类型仅写第一次 |
| `pfnFillDDITable: command list table number out of range: TableType=<类型> TableSize=<字节数> TableNum=<表号> (range 0..1), return E_INVALIDARG (0x80070057)` | 命令列表表的表号不是 0 或 1 | 同一表类型仅写第一次 |
| `pfnFillDDITable: video command list table number out of range: TableType=<类型> TableSize=<字节数> TableNum=<表号> (range 0..0), return E_INVALIDARG (0x80070057)` | 视频命令列表表的表号不是 0 | 同一表类型仅写第一次 |
| `pfnFillDDITable: unknown table type: TableType=<类型> TableSize=<字节数> TableNum=<表号>, return E_NOTIMPL (0x80004001)` | 表类型不在本模块处理的范围 | 每一类型仅写第一次 |
| `pfnGetOptionalDDITables: return 0 tables, *puEntries in=<个数>` | 回 0 张可选表 | 仅写第一次 |
| `pfnGetOptionalDDITables: invalid argument: puEntries is NULL, return E_INVALIDARG (0x80070057)` | 可选表的个数指针为空 | 仅写第一次 |
| `summary CloseAdapter: d3d12_ddi_tables_fill:<表类型> x<次数>` | 计数汇总里的填表条目 | 同一表类型的同一原因被调用两次以上时由 `CloseAdapter` 写出 |

- 表名有两套，按日志的用途分开，不合并。桩的行取 `ddi_table_names` 的十二项：`device core`、`command list`、`command queue`、`DXGI 1.4`、`DXGI 1.5`、`DXGI 1.6.1`、`extended features 0096`、`video device`、`video decode list`、`video process list`、`video encode list`、`video queue`；DXGI 三版各一个名字，视频队列的解码、处理、编码三种表类型共用一个结构，因此共用一个 `video queue`。填表的行取 `d3d12_ddi_table_name` 的十四项：DXGI 三版合并为一个 `DXGI`，视频队列按表类型分成 `video decode queue`、`video process queue`、`video encode queue`，另有 `render pass 0053` 与 `shader cache funcs 0118` 两张只有填表、没有桩的表。
- 填表的原因键是表类型加用途后缀：成功 `:filled`、大小不符 `:size`、表为空 `:null`、表号越界 `:num`、不认识的类型用空串。调用点写成 `d3d12_ddi_tables_fill`。
- 原因键是成员名，调用点写成 `ddi_stub_log`：同一成员之后仅计数，不写行。有确定答复的查询的调用点是实现它的函数名，原因键写在各自的源文件里。
- `pfnBlt` 与 `pfnPresent` 在命令列表表与 DXGI 三版各一项，`pfnReclaimResources` 在设备核心表与 DXGI 三版各一项；DXGI 三版的同名项也共用一个键。它们共用一条日志与一个计数，行里的表名是第一次调用的那张表。槽 9 的 `pfnOfferResources`（1.4）与 `pfnOfferResources1`（1.5、1.6.1）是两个键。
- 命令队列表的 `pfnUnused` 与 `pfnUnused2` 不写日志、不计数。
- 详细开关不改变桩的日志；桩仅写关键行。
- 设备核心表第 83 项 `pfnRetrieveShaderComment` 的日志行不在这里，见[抓帧与回放的参考](../../integration/capture-replay/reference.md)的"日志行"。
