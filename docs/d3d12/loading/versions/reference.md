# 版本协商的参考

本文件列版本档表的值、接口与常量、日志行原文、开关的取值与生成脚本的 `--check`。做法与理由见 [design.md](design.md)。

## 版本档表

| 构建号 | 64 位版本值 | 核心表 | 命令列表表 | 核心层回调 |
|---|---|---|---|---|
| 118 | `0x000C005000760000`（`D3D12DDI_SUPPORTED_0118`） | `D3D12DDI_DEVICE_FUNCS_CORE_0116` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0114` | 116（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0116`） |
| 117 | `0x000C005000750000`（`D3D12DDI_SUPPORTED_0117`） | `D3D12DDI_DEVICE_FUNCS_CORE_0116` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0114` | 116（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0116`） |
| 116 | `0x000C005000740000`（`D3D12DDI_SUPPORTED_0116`） | `D3D12DDI_DEVICE_FUNCS_CORE_0116` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0114` | 116（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0116`） |
| 115 | `0x000C005000730000`（`D3D12DDI_SUPPORTED_0115`） | `D3D12DDI_DEVICE_FUNCS_CORE_0113` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0114` | 112（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0112`） |
| 114 | `0x000C005000720000`（`D3D12DDI_SUPPORTED_0114`） | `D3D12DDI_DEVICE_FUNCS_CORE_0113` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0114` | 112（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0112`） |
| 113 | `0x000C005000710000`（`D3D12DDI_SUPPORTED_0113`） | `D3D12DDI_DEVICE_FUNCS_CORE_0113` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0108` | 112（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0112`） |
| 112 | `0x000C005000700000`（`D3D12DDI_SUPPORTED_0112`） | `D3D12DDI_DEVICE_FUNCS_CORE_0112` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0108` | 112（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0112`） |
| 111 | `0x000C0050006F0000`（`D3D12DDI_SUPPORTED_0111`） | `D3D12DDI_DEVICE_FUNCS_CORE_0111` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0108` | 62（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0062`） |
| 110 | `0x000C0050006E0000`（`D3D12DDI_SUPPORTED_0110`） | `D3D12DDI_DEVICE_FUNCS_CORE_0109` | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0108` | 62（`D3D12DDI_CORELAYER_DEVICECALLBACKS_0062`） |

- 构建号左移 16 位是版本值的低 32 位；高 32 位是接口号 `D3D12DDI_INTERFACE_VERSION_R8` = `0xC0050` [SDK: um/d3d12umddi.h:10148-10149、:13656-13657、:13843-13845、:14096-14097、:14348-14349、:14553、:14728、:14735、:14984、:14992]。
- 表结构大小（64 位）：0116 版的核心表 1024 字节（128 项，0116～0118 档），0113 版的核心表 1024 字节（128 项，0113～0115 档），0111 与 0112 版核心表都是 1000 字节（125 项），0109 版核心表 992 字节（124 项），命令列表表 0108 与 0114 版都是 600 字节（75 项），核心层回调 0062 是 144 字节（18 项）、0112 是 152 字节（19 项）、0116 是 160 字节（20 项）。32 位实体上分别是 512、512、500、496、300、72、76、80 字节。
- 表按构建号从新到旧排，报告按表次序写出。

## 接口与常量

`d3d12_ddi_version.h` 的内容：

| 名字 | 形参 | 含义 |
|---|---|---|
| `struct d3d12_ddi_build_row` | — | 一档一行：`build`、`supported`、`core_size`、`command_list_size`、`callbacks` |
| `D3D12_DDI_BUILD_LOWEST` | — | 表里最低一档的构建号（当前 110） |
| `D3D12_DDI_BUILD_HIGHEST` | — | 表里最高一档的构建号（当前 118）；着色器模型 6.9 的判据用它 |
| `d3d12_ddi_version_find` | `(UINT interface_version, UINT version)` | 按版本值的两半查表，返回那一行或 `NULL` |
| `d3d12_ddi_version_row` | `(UINT build)` | 按构建号查表，返回那一行或 `NULL` |
| `d3d12_ddi_version_reported` | `(UINT max_build, UINT64 *out, unsigned capacity)` | 写出构建号不大于 `max_build` 的值，返回应报告个数；`out` 为空时只回个数 |
| `d3d12_ddi_version_max_from_env` | `(int *source_forced)` | 开关的生效上限；`source_forced` 写 1（开关生效）或 0（按不设处理） |
| `d3d12_ddi_version_set_test_env` | `(const char *value)` | 只供单测：固定开关取值，`NULL` 恢复读环境变量 |

`d3d12_ddi_tables.h` 的记录区带 `UINT build`：0 表示还没有建设备，填表按最低档并写一行说明；适配器入口在建设备时写它。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnGetSupportedVersions: invalid argument: puEntries is NULL, return E_INVALIDARG (0x80070057)` | `puEntries` 为空 | 只写第一次 |
| `pfnGetSupportedVersions: supported <个数> DDI versions (max <构建号>, source <default\|RK_D3D12_DDI_MAX>): 0x<16 位十六进制>[, 0x<16 位十六进制> …]` | 个数、生效上限、来源与全部版本值（小写十六进制） | 第一次成功调用只写一次 |
| `pfnGetSupportedVersions: switch RK_D3D12_DDI_MAX="<原文>": value is not a build in <最小>..<最大>, report all versions` | 开关取值非法，按不设处理 | 打开适配器时，每个非法取值只写一次 |
| `pfnGetSupportedVersions: switch RK_D3D12_DDI_MAX="<前 32 个字符>...": value is longer than 63 characters, not a build in <最小>..<最大>, report all versions` | 开关取值长于 63 个字符，按不设处理 | 打开适配器时只写第一次 |
| `pfnGetSupportedVersions: in *puEntries=<个数>, ret=0x<8 位十六进制>` | 每次调用的入参个数与返回值 | 详细开关打开时，`puEntries` 非空的每次调用 |
| `adapter <地址> DDI build: recorded <构建号> (previous <上一档>)` | 建设备时选中的档记进适配器对象 | 首次记档或换档时一行；同一档不写 |
| `pfnCalcPrivateDeviceSize: Interface=0x<8 位> Version=0x<8 位> is not in the reported version table, continuing, Flags=0x<8 位>` | 收到的版本不在版本档表里，不拒绝 | 只写第一次 |
| `pfnCreateDevice: invalid argument: Interface=0x<8 位> Version=0x<8 位> is not in the reported version table, return E_INVALIDARG (0x80070057)` | 收到的版本不在版本档表里，拒绝 | 只写第一次 |
| `pfnFillDDITable: fill before device creation, using 0110 layout` | 还没有建设备就填表，按最低档 | 只写第一次 |
| `pfnCalcPrivateHeapAndResourceSizes: resource desc Layout=4 (D3D12DDI_TL_GUID) with LayoutGuid {<GUID>} is not supported (GUID texture layout tier is NOT_SUPPORTED), the private sizes of the description are answered` | 0111 档的私有大小入口收到 GUID 布局的描述：照现有入口回答资源对象的大小（`Heap` 与 `Resource`） | 只写第一次 |
| `pfnCreateHeapAndResource: resource desc Layout=4 (D3D12DDI_TL_GUID) with LayoutGuid {<GUID>} is not supported (GUID texture layout tier is NOT_SUPPORTED), return E_INVALIDARG (0x80070057)` | 0111 档的建立入口收到 GUID 布局的描述：回 `E_INVALIDARG`，资源的私有内存清零 | 只写第一次 |
| `pfnCheckResourceAllocationInfo: resource desc Layout=4 (D3D12DDI_TL_GUID) with LayoutGuid {<GUID>} is not supported (GUID texture layout tier is NOT_SUPPORTED), ResourceDataSize is written as UINT64_MAX (0xffffffffffffffff)` | 0111 档的分配信息入口收到 GUID 布局的描述：回"无法给出" | 只写第一次 |
| `<成员名>: the 0111 device core table has not been filled (the base entries are not recorded): <结果>` | 0111 档的三个换型入口在填表之前被调用（运行时不出现）：私有大小回 `Heap=0 Resource=0`、建立回 `E_INVALIDARG`、分配信息回"无法给出" | 每个入口只写第一次 |
| `pfnGetTextureLayouts: resource desc <地址> Layout=<n> allowedAccess=<n> optimizedAccess=<n>: no GUID texture layout is supported (GUID texture layout tier is NOT_SUPPORTED), *pNumGuids=0` | 0111 档的 GUID 布局查询：一种布局也不报 | 只写第一次 |
| `pfnGetTextureLayouts: invalid argument: pNumGuids is NULL, nothing is written` | GUID 布局查询的个数指针为空 | 只写第一次 |
| `pfnCreateFence: FenceType=<n> (<类型名>) is not supported (NativeGpuFenceSupported is FALSE), return E_INVALIDARG (0x80070057)` | 0112、0116 档的建栅栏入口收到原生栅栏或表外取值：回 `E_INVALIDARG`，栅栏的私有内存清零 | 每个取值只写第一次；类型名取 MONITORED、NATIVE、OPENED_NATIVE，表外取值写 unknown |
| `pfnCalcPrivateFenceSize: FenceType=<n> (<类型名>) is not supported (NativeGpuFenceSupported is FALSE), the private size of a monitored fence is answered` | 0112、0116 档的私有大小入口收到原生栅栏或表外取值：回监视栅栏的大小 | 每个取值只写第一次 |
| `pfnGetApplicationSpecificDriver…` 一组 | 0113 档的应用特定驱动状态三项；行的原文见[抓帧与回放的驱动支持的参考](../../integration/capture-replay/reference.md)的"日志行" | 各写第一次 |
| `runtime bypass entry first used: <成员名>` | 0114 档的命令列表表装好之后，应用直接调用驱动时该入口第一次被调用；之后不再写、不计数、不进汇总行 | 每个入口只写第一次 |

## 开关 RK_D3D12_DDI_MAX

- 环境变量，十进制构建号，例如 `0110`、`110`。
- 接受范围：`D3D12_DDI_BUILD_LOWEST` 到 `D3D12_DDI_BUILD_HIGHEST`（当前 110..118）。
- 不是数（含 `abc`）、空串、低于最低档（`0109`）、高于最高档（`0119`）与长于 63 个字符的取值都按不设处理并写一行原因。
- 打开适配器时读一次，此后适配器存活期间不变。

## 生成脚本

`gen_ddi_members.py` 的 `--check` 按行比较：工作树里已提交的 `d3d12_ddi_members.h` 是检出的 CRLF 行尾，生成结果写 LF，内容逐行相同即通过（退出码 0）。`--output` 仍写 LF。

- 用法：`python -I src/panfrost/d3d12/gen_ddi_members.py --wdk-um <WDK 的 um 目录> --sdk-um <SDK 的 um 目录>`。
- 新版表的清单 `NEW_VERSION_TABLES` 目前八行：`D3D12_DDI_DEVICE_CORE_0111`、`_0112`、`_0113`、`_0116`（基表 `D3D12DDI_DEVICE_FUNCS_CORE_0109`），`D3D12_DDI_COMMAND_LIST_0114`（基表 `D3D12DDI_COMMAND_LIST_FUNCS_3D_0108`），以及启用 VIDEO 44 时的三张视频表 `D3D12_DDI_VIDEO_DEVICE_0110`（基表 `D3D12DDI_DEVICE_FUNCS_VIDEO_0082_0`）、`D3D12_DDI_VIDEO_PROCESS_LIST_0106` 与 `D3D12_DDI_VIDEO_ENCODE_LIST_0103`（基表都是对应列表表的 0094 版）。脚本对每张新版表输出 `<表宏>_SAME`、`<表宏>_CHANGED`、`<表宏>_NEW` 三个 X 宏（按同一下标比较成员名与函数指针类型名）：0111 版是 121 个同型项、3 个换型项（第 59、60、75 项）与 1 个新增项（第 124 项）；0112 版是 119 个同型项、5 个换型项（第 39、40、59、60、75 项）与 1 个新增项（第 124 项）；0113 版是 119 个同型项、5 个换型项（同 0112 的下标）与 4 个新增项（第 124～127 项）；0116 版的同型、换型与新增项与 0113 版相同（119 个同型项，换型项是第 39、40、59、60、75 项，新增项是第 124～127 项，第 39、40 项的类型名换成 `_0116` 版）；命令列表表 0114 版是 36 个同型项、39 个换型项（第 2、3、4、24～29、31～48、52、53、57、63～65、67、70～74 项）与 0 个新增项；设备视频表 0110 版是 22 个同型项、4 个换型项（第 7、8、23、24 项）与 0 个新增项；视频处理列表表 0106 版是 14 个同型项、1 个换型项（第 9 项 `pfnProcessFrame`）与 0 个新增项；视频编码列表表 0103 版是 16 个同型项、2 个换型项（第 15、16 项）与 1 个新增项（第 18 项 `pfnResolveInputParamLayout`）。加新版表时在清单里加自己那一版；一类名单为空时写成不带续行符的空 X 宏。脚本另去掉成员行的 `//` 行尾注释（0114 版命令列表表的 `pfnOmSetAlphaBlendFactor` 一行带 `// unused`）。
