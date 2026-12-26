# 离线编译插件的参考

上级：[离线编译插件](README.md)。本文件列导出与函数表的成员、缓存回调表、返回值、插件对象与编译器对象的字段、日志文件与日志行、用户态驱动一侧的 `0118` 版原因行，以及产物依赖的 DLL。做法与理由见 [design.md](design.md)，外部规则见 [platform.md](platform.md)。

## 导出

| 项 | 值 |
|---|---|
| 导出名 | `D3D12OpenCompilerDDI` |
| 导出个数 | 1（x64 与 ARM64 实测都是 `1 number of functions`、`1 number of names`） |
| 模块定义 | `rk3588gpu_d3d12plugin.def.in` 只有这一条；文件保持 ASCII、注释为英文 |
| 版本资源 | `rk3588gpu_d3d12plugin.rc.in`，版本四段取 mesa 的 `VERSION`（末段固定 0），与用户态驱动同一写法；只在交叉构建设 Windows 目标时编译 |

原型：

```c
HRESULT APIENTRY D3D12OpenCompilerDDI(D3D12DDIARG_COMPILER_OPEN_DDI *pOpenDDIArg);
```

- 参数为空或 `pDDIFuncs` 为空时返回 `E_INVALIDARG` 并写原因；插件对象分配失败返回 `E_OUTOFMEMORY`。
- 成功时把插件对象地址写进 `pOpenDDIArg->hCompilerDDI.pDrvPrivate`，并填满五项函数表。

## 打开插件时交出的五项

| 槽 | 成员 | 作用 |
|---|---|---|
| 0 | `pfnDestroyCompilerDDI` | 拆插件对象：拆编译设备、写汇总、核魔数后释放 |
| 1 | `pfnGetSupportedVersions` | 两步查询；只报 `D3D12DDI_COMPILER_SUPPORTED_0002` |
| 2 | `pfnSetSelectedVersion` | 记下插件 DDI 版本与用户态 DDI 版本 |
| 3 | `pfnFillDDITable` | 表类型 0 填能力表，表类型 1 填编译表 |
| 4 | `pfnSetCallbackDDITable` | 回调表类型 0 收缓存回调表，按值存进插件对象 |

版本取值：`D3D12DDI_COMPILER_SUPPORTED_0002` = `0x000c000000020000`（接口版本 12.0、构建版本 2）[SDK: um/d3d12compilerddi.h:22-34]。

## 表类型与大小

| 表类型 | 结构 | 大小（64 位） | 未选定版本 | 大小不符 |
|---|---|---|---|---|
| 0，能力 | `D3D12DDI_COMPILER_CAPABILITIES_FUNCS` | 56 字节（7 项） | `E_FAIL` 并写原因 | `E_INVALIDARG` 并写原因 |
| 1，编译 | `D3D12DDI_COMPILER_FUNCS` | 72 字节（9 项） | `E_FAIL` 并写原因 | `E_INVALIDARG` 并写原因 |
| 其余 | — | — | `E_FAIL` | `E_INVALIDARG`，原因行写出表类型 |
| 回调表 0，缓存 | `D3D12DDI_COMPILER_CACHE_CALLBACKS` | 24 字节（3 项） | `E_FAIL` 并写原因 | `E_INVALIDARG` 并写原因 |

- 大小的对应关系在 `d3d12_plugin_ddi.h` 里由编译期断言钉住：能力表 7 项、编译表 9 项、回调表 3 项，以及 `pfnFillDDITable` 是第四项、`pfnSetCallbackDDITable` 是第五项、`pfnCompilePipelineState` 是第四项、`pfnDestroyStateObject` 是第九项等关键位置。表的布局与正式头不一致时编译失败。
- 回调表里的三个函数指针有一个为空时返回 `E_INVALIDARG`，并把已复制的表清空，插件之后仍按"回调表未设"处理。

## 头文件的 C 兼容处理

正式头只有 C++ 能直接包含：值类型标志的 `enum` 标签叫 `D3D12DDI_COMPILER_VALUE_TYPE_FLAGS`，`typedef` 名却是 `D3D12DDI_COMPILER_CACHE_VALUE_TYPE_FLAGS`，而三个回调原型只写标签名。C 里标签名不能直接当类型名用，因此在含入之前用一个宏把标签名映射到 `typedef` 名，含完取消宏。插件自己的原型用 `typedef` 名。

同时关掉四段 `const` 全局量的守卫名（`_D3D10_CONSTANTS`、`_D3D10_1_CONSTANTS`、`_D3D12_CONSTANTS`、`_D3D12DDI_CONSTANTS`）：C 里 `const` 全局量是外部链接，多份定义会在链接时报重复符号，插件用不到那组值。

## 能力表七项

| 项 | 入参 | 回答 |
|---|---|---|
| `pfnGetCaps` | `hCompilerDDI`、`pTarget`、`pApplicationDesc`、`pCaps` | 类型在名单里时走编译设备的能力回答（与用户态驱动同一个函数）；名单外返回 `E_INVALIDARG`；`pCaps` 为空返回 `E_INVALIDARG`；目标不符返回 `E_INVALIDARG` |
| `pfnEnumerateAdapterFamilies` | `hCompilerDDI`、下标、`pAdapterFamily` | 下标 0 写 `Mali-G610`（128 个 `WCHAR`，名之后补 0）；其余返回 `DXGI_ERROR_NOT_FOUND`；输出为空返回 `E_INVALIDARG` |
| `pfnEnumerateAdapterFamilyABIVersions` | `hCompilerDDI`、下标、计数指针、数组 | 只有一个 ABI 版本（缓存值的头格式版本）；五条判定见 [design.md](design.md) |
| `pfnGetEnumerateAdapterFamilyCompilerVersion` | `hCompilerDDI`、下标、输出 | 编译器版本 = mesa 的 `VERSION` 四段（当前 `26.0.8.0`，即 `0x001a000000080000`）；下标 1 及以上返回 `DXGI_ERROR_NOT_FOUND` |
| `pfnGetApplicationProfileVersion` | `hCompilerDDI`、`pTarget`、`pApplicationDesc`、输出 | 恒写 0 |
| `pfnCheckFormatSupport` | `hCompilerDDI`、`pTarget`、格式、输出 | 走用户态驱动的格式回答；输出为空返回 `E_INVALIDARG` |
| `pfnCheckMultisampleQualityLevels` | `hCompilerDDI`、`pTarget`、格式、采样数、质量档 | 取质量档个数后回答"这一档在不在里面"（`TRUE`、`FALSE`） |

`pfnGetCaps` 接受的能力类型：`D3D12DDICAPS_TYPE_SHADER`、`D3D12DDICAPS_TYPE_D3D12_OPTIONS`、`D3D12DDICAPS_TYPE_OPTIONS_0090`、`_0091`、`_0093`、`_0098`、`_0101`、`_0102`、`_0109`、`_0110`、`_0118`、`D3D12DDICAPS_TYPE_SHADER_MODEL_6_8_OPTIONS_0110`、`D3D12DDICAPS_TYPE_0011_SHADER_MODELS`、`D3D12DDICAPS_TYPE_0081_3DPIPELINESUPPORT1`。名单逐项对应规范的六类（`OPTIONS_*` 一类在本驱动展开成九个具体类型）[参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:885-892]。

## 编译表九项

| 槽 | 成员 | 入参 | 回答 |
|---|---|---|---|
| 0 | `pfnCalcPrivateCompilerSize` | `hCompilerDDI`、`pTarget`、`pApplicationDesc` | 编译器对象结构的大小；插件对象无效时返回 0 |
| 1 | `pfnCreateCompiler` | 加 `hCompiler`、`hRTCompiler` | 核目标与缓存回调表，建一台编译设备；回调表未设返回 `E_FAIL` |
| 2 | `pfnDestroyCompiler` | `hCompilerDDI`、`hCompiler` | 拆编译设备、清字段 |
| 3 | `pfnCompilePipelineState` | `hCompiler`、缓存会话、`ValueTypeFlags`、管线状态参数 | 判定次序见 [design.md](design.md)；成功返回 `S_OK` 并交出值 |
| 4 | `pfnCalcPrivateStateObjectSize` | `hCompiler`、状态对象参数 | 0，并写原因 |
| 5 | `pfnCompileCreateStateObject` | 加缓存会话、`ValueTypeFlags`、状态对象句柄 | `E_NOTIMPL`，并写原因 |
| 6 | `pfnCalcPrivateAddToStateObjectSize` | `hCompiler`、加入参数 | 0，并写原因 |
| 7 | `pfnCompileAddToStateObject` | 加缓存会话、`ValueTypeFlags`、状态对象句柄 | `E_NOTIMPL`，并写原因 |
| 8 | `pfnDestroyStateObject` | `hCompiler`、状态对象句柄 | 空操作，详细档写一行 |

`pfnCompilePipelineState` 交给缓存会话的东西：

| 项 | 取值 |
|---|---|
| 键 | 1884 字节，与用户态驱动同一个拼键函数计算；每阶段一份 |
| 目标代码值 | 该阶段的 PanVK 序列化字节，不带条目头 |
| 元数据值 | 条目头（1904 字节）加编译器版本（8 字节）；条目头的配对记录与用户态驱动写的相同（`d3d12_cache_metadata_write_pair`）：顶点段有片元段时种类 2、掩码取片元段的 noperspective 掩码，没有时种类 1、掩码 0，取自 `d3d12_pipeline_gfx_get_vertex_pair_record`；像素段与计算着色器种类 0、掩码 0。用户态驱动两段都命中时按它判两段能否配对，见[着色器缓存回调](../shader-cache/design.md)的"两段的配对" |
| 键的次序 | 按阶段号升序：像素 0 在前、顶点 1 在后 |
| `SetObjectValueKeys` 调用次数 | 一次，键数等于阶段数；不能按段存取的图形管线状态（见 [design.md](design.md) 的"不存段条目的管线状态"）键数为 0，也不存值 |
| 值类型标志 | `OBJECT_CODE`（`0x1`）、`METADATA`（`0x2`）；其余位写原因后忽略 |

## 缓存回调表（回调表类型 0）

三项 [SDK: um/d3d12compilerddi.h:236-263]：

| 成员 | 用途 | 插件怎样用 |
|---|---|---|
| `pfnCompilerCacheFindValue` | 按键与值类型取长度或取值 | 先按 `flags` 要的每份值查询长度，全部有值时不再存 |
| `pfnCompilerCacheStoreValue` | 按键存一到多份值 | 每阶段一次，存 `flags` 要的那几份 |
| `pfnCompilerCacheSetObjectValueKeys` | 记下这个对象对应的全部键 | 每次编译一次，键按阶段号升序 |

- 查值返回 `DXGI_ERROR_NOT_FOUND` 表示没有这个键，按"值不在缓存里"处理，不写原因行；其余失败写一行原因并按不在缓存里处理。
- 存值与交键的失败只写原因，不改变本次编译的结果。

## 插件对象与编译器对象

| 对象 | 字段 | 内容 |
|---|---|---|
| 插件对象 | `magic` | `0x504c5547`（`PLUG`） |
| | `plugin_ddi_version`、`usermode_ddi_version` | 版本协商的结果；`plugin_ddi_version` 为 0 表示尚未选定 |
| | `cache_callbacks`、`cache_callbacks_set` | 缓存回调表的副本与"已设"标志 |
| | `compile_device_tried`、`compile_device_error`、`compile_device` | 编译设备的建立状态、失败码与对象 |
| | `hRTCompilerDDI` | 打开插件时收到的运行时句柄，只进日志与回调参数 |
| 编译器对象 | `magic` | `0x4c504d43`（`CMPL`） |
| | `plugin`、`compile_device` | 插件对象与这台对象独占的编译设备 |

## 日志

| 项 | 值 |
|---|---|
| 文件 | `%TEMP%\d3d12plugin-<进程号>.log`；插件没有 D3D12 运行时的日志通道。文件已在时第一行是本进程的 open 行（进程号与 `start=` 都相同，同一进程里插件 DLL 重新装载）才追加，否则（进程号复用）截断重写，口径同 `d3d12umd-<进程号>.log` |
| 打不开时 | 关键行与错误行退回 `OutputDebugStringA`，详细行丢弃 |
| 行格式 | `时时:分分:秒秒.毫秒 t线程号 级别 正文`，级别取 `K`（关键）、`E`（错误）、`V`（详细） |
| 详细开关 | 环境变量 `RK_D3D12_VERBOSE` 恰为 `"1"`，或 `C:\rock5t\tmp\rk_d3d12_verbose.txt` 存在且不是目录；每 5 s 复核一次，变化时写一行 |
| 大小上限 | 详细关 1 MiB、详细开 64 MiB；关键行、详细行与汇总行写到上限为止，放不下时写一行说明，其后同一上限下的这三类行丢弃。每行按当前上限重新判定：运行中打开或关闭详细开关时按新上限判定，上限抬高后恢复写入。口径与 `d3d12umd-<进程号>.log` 相同（规则在 `d3d12_log_rules.h`） |
| 余量 | open 行、详细开关变化行与原因行（`E`）在上限之外另有 256 KiB，余量用尽时再写一行说明，其后这几类行也丢弃 |
| 单行长度 | 1024 字节（正文 992 字节），超出时截断并在行末写 `...` |
| 原因行 | 同一原因只写第一次（带对象、字段与取值），之后只计数；插件对象销毁时写一行汇总 |

日志行：

| 行 | 何时写 |
|---|---|
| `d3d12plugin log open pid=<进程号> start=<进程创建时刻> verbose=<0 或 1> (source <env、file 或 none>) cap=<字节数>` | 第一次写日志；`start=` 是 `GetProcessTimes` 的创建时刻（FILETIME 的十进制值） |
| `verbose switch <on 或 off> (source <来源>), cap=<字节数>` | 详细开关变化 |
| `log cap reached (<字节数> bytes), further key and verbose lines dropped` | 关键行、详细行或汇总行写入会超过当前上限；每个上限值写一次（打开详细开关后上限抬高、恢复写入，新上限也写满时再写一次） |
| `log reserve reached (<字节数> bytes), further lines dropped` | 走余量的行写入会超过"上限 + 256 KiB"；每个上限值写一次 |
| `D3D12OpenCompilerDDI: plugin object <地址> opened for runtime handle <句柄>, reports 1 plugin DDI version 0x<版本>, compiler version 0x<版本>, adapter family ABI version <数>` | 打开插件 |
| `pfnSetSelectedVersion: plugin object <地址>: selected plugin DDI version 0x<版本>, usermode DDI version 0x<版本>` | 选定版本；版本变化时另写 `the selected version changed from …` |
| `pfnFillDDITable: plugin object <地址>: capability table filled (<字节数> bytes, 7 functions)` 与 `… compiler table filled (<字节数> bytes, 9 functions)` | 填好一张表 |
| `pfnSetCallbackDDITable: plugin object <地址>: cache callback table stored (<字节数> bytes): find <指针>, store <指针>, set object value keys <指针>` | 收下缓存回调表 |
| `plugin object <地址>: compile device <地址> built on the offline transport (no adapter present)` | 第一次建编译设备 |
| `pfnCreateCompiler: plugin object <地址>, compiler <地址>: compile device <地址> built on the offline transport (adapter family 0, ABI version 0x<版本>, runtime compiler <句柄>)` | 建编译器对象 |
| `pfnCompilePipelineState: compiler <地址>: <compute 或 graphics> pipeline state compiled on the offline transport, <阶段数> stage(s), value type flags 0x<标志> (stored bits 0x<标志>), <键数> key(s) reported to the cache session <句柄>` | 一次编译成功且交键成功 |
| `pfnCompilePipelineState: compiler <地址>, cache session <句柄>: graphics pipeline state with geometry=<0 或 1> tessellation=<0 或 1> stream_output=<0 或 1> view_instancing=<0 或 1> depth_bounds_empty_pixel=<0 或 1>: … no value is stored for its <阶段数> stage(s) and no value key is reported (later ones are only counted)` | 第一条不能按段存取的图形管线状态；之后的写详细行 `pipeline state <累计数> that cannot be stored per stage (…), nothing is stored` |
| `pfnDestroyCompiler: compiler <地址> tearing down its compile device <地址>` 与 `pfnDestroyCompilerDDI: plugin object <地址> closing (…)` | 拆对象 |
| `summary plugin: reason <原因名>: <次数> occurrence(s)` | 插件对象销毁，只列次数大于 1 的原因 |

详细行（`V`）示例：`pfnGetSupportedVersions: … count query, 1 version (first 0x…)`、`pfnGetCaps: caps type <号>, DataSize <字节数>, … -> hr 0x<返回码>`、`pfnEnumerateAdapterFamilies: index 0 -> "Mali-G610"`、`pfnCompilePipelineState: stored <份数> value(s) for stage 0x<阶段>, key <前 4 字节>…, object code <字节数> bytes`、`pfnDestroyStateObject: … nothing to destroy (state objects are not created)`。

## 原因的种类

插件的 41 种原因。同一原因只写第一次，汇总行用这张表的英文名。

| 名称 | 何时写 |
|---|---|
| `open arguments` | 打开参数为空或函数表指针为空 |
| `open memory` | 插件对象分配失败 |
| `handle` | 句柄不指向本模块建的插件对象 |
| `unknown DDI version` | 选定的插件 DDI 版本不是 `0002` |
| `version not selected` | 未选定版本就取表或设回调表 |
| `table null` | 取表时表指针为空 |
| `table type` | 取表的表类型不是 0 或 1 |
| `table size` | 能力表或编译表的大小不等于结构大小 |
| `callback table null` | 回调表指针为空 |
| `callback table type` | 回调表类型不是 0 |
| `callback table size` | 回调表大小不等于三项指针 |
| `callback functions` | 回调表里有空的函数指针 |
| `compile device` | 建编译设备失败 |
| `target null` | `pTarget` 为空 |
| `target family` | 族下标不是 0 |
| `target ABI` | ABI 版本不是本插件报出的那一个 |
| `caps null` | `pCaps` 为空 |
| `caps type` | 能力类型不在名单里 |
| `family output null` | 族枚举的输出为空 |
| `family index` | 族下标越界 |
| `ABI count null` | ABI 枚举的计数指针为空 |
| `ABI buffer too small` | 数组非空而容量为 0 |
| `version output null` | 编译器版本或应用配置版本的输出为空 |
| `format output null` | 格式支持的输出为空 |
| `compiler arguments` | 建编译器对象时私有内存为空或目标为空 |
| `compiler handle` | 句柄不指向本模块建的编译器对象 |
| `compiler target` | 建编译器对象时目标与本插件不符 |
| `cache callbacks not set` | 建编译器对象时缓存回调表未设 |
| `compiler compile device` | 建编译器对象时建编译设备失败 |
| `pipeline state arguments` | 管线状态参数为空 |
| `pipeline state route` | 编译设备给出的阶段数不在 1～2 |
| `pipeline state build` | 编译设备建管线状态失败 |
| `cache session` | 缓存会话句柄为空 |
| `value type flags` | 值类型标志里有目标代码与元数据之外的位 |
| `cache find value` | 查值回调返回失败（不是没有这个键） |
| `cache store value` | 写元数据失败或存值回调返回失败 |
| `cache set object keys` | 交键回调返回失败 |
| `state object size` | 状态对象求大小 |
| `state object create` | 状态对象编译 |
| `state object add size` | 加入状态对象求大小 |
| `state object add` | 加入状态对象编译 |

## 用户态驱动一侧的 `0118` 版原因行

插件背后的编译设备与能力回答共用用户态驱动的前端代码，这部分代码的原因行写 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。着色器缓存 `0118` 版的原因行以 `shader cache 0118:` 开头，查与存两侧的原文见[着色器缓存的参考](../shader-cache/reference.md)的"日志行"：

| 行首 | 何时写 |
|---|---|
| `shader cache 0118: incomplete callbacks` | 启用 3 但三项回调不齐，按缓存不可用处理 |
| `shader cache 0118: no value` | 取值回调报没有这个键，同时调未用回调 |
| `shader cache 0118: get value failed` | 第一次取值回调返回其余失败码 |
| `shader cache 0118: value sizes` | 两份值的长度与期望不符 |
| `shader cache 0118: value buffer` | 分配两份值的缓冲失败 |
| `shader cache 0118: second get value failed` | 第二次取值回调失败 |
| `shader cache 0118: value length changed` | 两次取值的长度不同 |
| `shader cache 0118: metadata check failed` | 元数据的头、键或编译器版本不符 |
| `shader cache 0118: deserialize failed` | 目标代码反序列化失败 |
| `shader cache 0118: no PanVK backend` | 这一档没有 PanVK 一侧 |
| `shader cache 0118: unused callback failed` | 未用回调返回失败 |
| `shader cache 0118: store value buffer`、`shader cache 0118: metadata write`、`shader cache 0118: store value failed`、`shader cache 0118: no metadata value` | 存值准备、写元数据、存值回调失败与取不到元数据 |

`pfnShaderCacheGetCaps` 与扩展特性的原因行由同一份代码写，行首是 `pfnShaderCacheGetCaps:`、`pfnEnableExtendedFeature: shader caching feature (4)` 与 `pfnSetExtendedFeatureCallbacks: … stored D3D12DDI_SHADERCACHE_CALLBACKS_0118`，见同一份参考。

## 产物依赖的 DLL

| 架构 | 依赖 |
|---|---|
| x64 | `GDI32.dll`、`KERNEL32.dll`、`USER32.dll`、`api-ms-win-core-synch-l1-2-0.dll`、`ADVAPI32.dll` |
| ARM64 | 同上五项，另加 UCRT 的转发 DLL（`api-ms-win-crt-*`：stdio、time、runtime、heap、math、utility、string、convert、filesystem、environment、locale） |

`GDI32.dll` 的来路：插件按设计链接与用户态驱动同一组静态库，其中设备后端（`d3d12_device_panvk.c` 的 `d3d12_device_backend_panvk`）引用 `pan_wddm_kmod_dev_create_from_d3d12`，后者把 `libpankmod` 的 KMT 传输链接进来，`D3DKMTOpenAdapterFromLuid`、`D3DKMTCreateDevice` 一类入口由 `GDI32.dll` 导出。链接因此带上 `GDI32.dll`；离线路径一次也不调这些入口，运行时不需要适配器或显示栈。

`USER32.dll`、`ADVAPI32.dll` 与 `api-ms-win-core-synch-l1-2-0.dll` 来自共用的静态库：窗口状态查询（`GetWindowRect`、`MonitorFromWindow` 一类）在 `USER32.dll`，ETW（`EventRegister`、`EventWrite`）在 `ADVAPI32.dll`，地址等待的 `WaitOnAddress` 在 `api-ms-win-core-synch-l1-2-0.dll`。`GDI32.dll` 同时提供 D3DKMT 一类内核调用与画图入口（`CreateCompatibleDC`、`StretchBlt` 一类），后者来自共用的呈现代码。
