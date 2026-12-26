# 函数表与未实现项的测试

本文件写十二个表结构的成员名单、桩、填表入口与模拟运行时在电脑上的检查，以及开发板上要看的日志行。表的版本与项数、桩的做法见 [design.md](design.md)，日志行的格式见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-LOAD-DDI`、`D12-LOAD-DDI (fill)`、`D12-LOAD-DDI (bypass)`、`D12-LOAD-DDI (ext features)`、`D12-LOAD-DDI (trace)` 与 `VID-D12V-DDI (caps)` 都 `OK`；本模块的五项同时在 `d3d12-load` 套件里，只运行它们时用 `meson test -C <构建目录> --suite d3d12-load` |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |
| 成员名单 | `python -I src\panfrost\d3d12\gen_ddi_members.py --check --wdk-um <WDK 的 um 目录> --sdk-um <SDK 的 um 目录>` | 退出码 0，即已提交的 `d3d12_ddi_members.h` 与头文件一致 |

- 单测直接调用填桩函数、桩与填表入口，不建适配器、不经过模拟的运行时；日志走输出钩子（`d3d12_log_set_sink`），不写日志文件。
- 成员名单的检查依赖 WDK 与 SDK 的头文件路径，按本机的安装位置传入。

## 单测的用例

`tests/d3d12_ddi_stubs_test.cpp` 按下面的分组核对。

| 分组 | 覆盖的项 | 核对的内容 |
|---|---|---|
| 项数 | 十二个表结构（DXGI 三版、视频五张） | 生成的头文件的项数：124、75、7、21、22、22、4、26、15、15、18、5；每份名单一条编译期断言核对项数乘以指针大小等于结构大小；视频永久桩名单 21 项 |
| 填充 | 十二个表结构 | 填完后每项非空；命令队列表的 `pfnUnused` 与 `pfnUnused2` 为空指针；视频永久桩仍是类型正确的桩；填表本身不写日志 |
| 返回值 | 354 个槽位 | 每项以零初始化的实参调用一次：`HRESULT` 回 `E_NOTIMPL`，`void` 无返回值，`CalcPrivate*Size` 一族回 64，其余回值初始化的零；`pfnCheckResourceVirtualAddress` 回 0 |
| 扩展特性表的返回值 | 4 项 | 两个查询是按登记表回答的真函数：上限取 3（低于恒报的特性 4）时回 `S_OK` 并把个数写成 0；个数指针为空时写一行原因并回 `E_INVALIDARG`，汇总行的调用点是两个函数名；只填桩的表里 `pfnEnableExtendedFeature` 与 `pfnSetExtendedFeatureCallbacks` 是桩，回 `E_NOTIMPL` |
| 桩表里没有按成员的例外 | 设备核心表的 `pfnQueryNodeMap`、`pfnCheckFormatSupport`、`pfnCheckDriverMatchingIdentifier`、`pfnEnumerateMetaCommands` | 只填桩的表里四项都是通用桩：不写输出、元命令枚举回 `E_NOTIMPL` 且不写个数，各写一行 `ddi stub: device core <成员名>, not implemented` |
| 日志 | 十二个表结构的 352 个函数指针项 | 每项第一次调用写 1 行、第二次不写；命令队列表的 5 项两次调用后汇总行是 `x2`；两个占位不写日志；扩展特性表的两个查询写的是自己的原因行 |
| 空表 | 十二个填桩函数 | 表为空时不崩溃 |
| DXGI 三版的类型 | 槽 9、16、20 | `std::is_same` 在编译期核对：1.4 与 1.5 的槽 9 不同；1.5 与 1.6.1 的槽 16、20 不同；1.4 与 1.5 的槽 16 相同；1.5 与 1.6.1 的槽 9 相同 |

- 桩的实参一律取零：桩不解引用任何实参，零值即可走到每一项。开发板实测的填表入参（`TableType=0 TableSize=992`、`TableType=1 TableSize=600`、`TableType=2 TableSize=56`）用在 `d3d12_ddi_tables_test.c` 的"一次只填一张表"一组。
- 日志的检查在每个成员名前后加分隔符匹配，避免 `pfnBlt` 与 `pfnBlt1` 一类前缀关系误计。

`tests/d3d12_ddi_tables_test.c`（`D12-LOAD-DDI (fill)`）按下面的分组核对填表入口：

| 分组 | 输入 | 核对的内容 |
|---|---|---|
| 五种必需表 | 设备核心、命令列表、命令队列、DXGI（取 168 与 176）与扩展特性各按结构大小填一次 | 回 `S_OK`；两个格式入口、`pfnGetPresentPrivateDriverDataSize`、命令列表表的 `pfnPresent`、`pfnBlt` 与 `pfnCopyTiles`、命令队列表的提交与两个平铺映射、DXGI 两版的呈现区各项等于实现；命令列表表号 0 与 1 的句柄分别记进状态，表号 2 回 `E_INVALIDARG` 且已记的句柄不变；扩展特性表的四项都非空；每张表第一次填时一行 `filled` 行 |
| 渲染通道表 | 表类型 20 按 `sizeof(D3D12DDI_RENDER_PASS_FUNCS_0053)` 填一次，再取减 8 | 两项等于 `d3d12_cmd_rpass.c` 的 `pfnBeginRenderPass` 与 `pfnEndRenderPass` 入口，写一行 `filled render pass 0053 table`；减 8 回 `E_INVALIDARG` 并写期望大小 |
| 表大小 | 设备核心、命令列表、命令队列、扩展特性与渲染通道各取结构大小、减 8、加 8、0；DXGI 取 168、176、160、184、0 | 等于时 `S_OK`，其余 `E_INVALIDARG`；每个表类型只写一行大小不符的行（共 6 行），行里写期望大小，DXGI 写 `Expected=168 or 176` |
| 表类型 | 0～27（含头文件没有的 5、6、18）与 100 | 0～4、11～14、20～22 与 27 回 `S_OK`（视频表按各自的结构大小，20 是渲染通道表，27 写一行 `filled extended features 0096 table`），其余 16 个（0～27 里的 15 个与 100）各回 `E_NOTIMPL` 并写一行 |
| 表号 | 命令列表表取 0、1、2 | 0 与 1 回 `S_OK`，2 回 `E_INVALIDARG` 且已记的句柄不变 |
| 空表 | `pTable` 为空，同一类型调用两次 | `E_INVALIDARG`，只写一行 |
| 重复 | 同一表类型 1,000 次 | 每次 `E_NOTIMPL`，只写 1 行，汇总行记 `x1000` |
| 可选表 | `*puEntries` 入值 5、7，再取空指针 | 前两次回 `S_OK` 且置 0，只写一行；空指针回 `E_INVALIDARG` |
| 一次只填一张表 | 照开发板实测的三次调用：`TableType=0 TableSize=992`、`TableType=1 TableSize=600`、`TableType=2 TableSize=56`，`TableNum` 都是 0，每次只给一张表 | 三张表单独填出的内容，与三张表先填桩、再同时交给十一个区函数填出的内容逐字节相同；命令队列表的五项等于实现、两个占位为空指针；命令列表表的 `pfnSetPredication`、`pfnPresent`、`pfnExecuteBundle`、`pfnResourceResolveSubresource`、`pfnExecuteIndirect`、`pfnCopyTiles`、下标 57 与 70～72 的四项、下标 67 的 `pfnDispatchMesh` 等于实现；只填桩的命令队列表里 `pfnExecuteCommandLists` 不等于实现 |
| 视频表 | 七种视频表类型（4、11、12、13、14、21、22）各按结构大小填一次；三张视频命令列表表的表号取 0、1；各表再取结构大小减 8 | 都回 `S_OK`，填完后五张表的每一项非空，每种第一次一行 `filled` 行；三张视频列表表的表号 0 各记下句柄，表号 1 回 `E_INVALIDARG` 且已记的句柄与 3D 命令列表表的两个句柄不变；减 8 时回 `E_INVALIDARG`，共 7 行大小不符的行；表类型 7、10 与 18 回 `E_NOTIMPL` |
| 视频表按 VIDEO 启用版本 | 适配器状态的 `video_feature_version` 取 0、30、44，各填设备视频、视频处理与视频编码命令列表表 | 0 时按 30 的基表版装并写一行 `video table requested before the video feature is enabled, using the 0099_0 (30) layout`；30 时与 0 时逐字节相同；44 时设备视频按 0110 版（同型 22 项与基表相同，第 7、8、23、24 项是本档入口）、视频处理按 0106 版、视频编码按 0103 版（64 位 152 字节）；编码列表的基表大小在 44 下被拒、新大小在 30 下被拒 |
| 有确定答复的查询 | 不打开适配器（进程内的光线追踪层级因此为 0，用例开头断言它是 0，不为 0 时写出实际取值与后果），填设备核心表后调用八个查询；入参按 SDK 枚举的全部取值：`D3D12DDI_SERIALIZED_DATA_TYPE` 的 0 与 1（另加表外的 2）、`D3D12DDI_META_COMMAND_PARAMETER_STAGE` 的 0～2、光线追踪结构类型 `TOP_LEVEL` 与 `BOTTOM_LEVEL`，另按开发板实测的预建入参（`Type=1`、`Flags=0x3`、`NumDescs=2`）输入一遍；节点映射取 1、3、0 个物理适配器与空数组；元命令枚举的个数入值 7、0 与空指针 | 八项都不等于只填桩的表里的同一项，`pfnCreateMetaCommand` 仍等于桩；第 115、116 项的两个追加入口也不等于桩，分别等于 `d3d12_rt_state_object_calc_private_add_size` 与 `d3d12_rt_state_object_add`；节点映射写满数组、3 个时其余两项 `0xffffffff`、数组之外不写，非法参数写一行原因只写一次；驱动匹配标识对类型 0 与表外的 2 回 `UNSUPPORTED_TYPE`，对类型 1 的全 0 标识回 `UNRECOGNIZED`（本驱动数据块的头回 `COMPATIBLE_WITH_DEVICE`，版本数据改为 2 回 `INCOMPATIBLE_VERSION`，标识为空回 `UNRECOGNIZED`），每种类型一行；元命令枚举写 0 回 `S_OK`，空指针回 `E_INVALIDARG`；参数枚举回 `E_INVALIDARG` 并写 0；四个 void 查询的输出（先填 `0xAA`）全为 0；日志里没有 `ddi stub:` 行 |
| 其余的区装表核对 | 填设备核心表或命令列表表一次 | 命令列表表下标 60～62 的三个加速结构入口、63 与 64 的光追入口、设备核心表第 83 项 `pfnRetrieveShaderComment`、第 118～120 项网格与放大着色器入口、第 85～90 项管线库六项都不等于桩；相邻的第 91 项 `pfnGetDebugAllocationInfo` 仍是桩 |
| 版本档 | 适配器状态的 `build` 取 0、0110～0118 各档 | `build` 为 0 时按 0110 档并写一行 `fill before device creation, using 0110 layout`；0111～0118 档核心表的同型项与基表逐项相同、换型与新增项装本档的入口；0114 档命令列表表同型 36 项与基表相同、换型 39 项是应用句柄入口；0115 档核心表按 0113 版装，0117 与 0118 档与 0116 档逐字节相同；相邻档的大小互相拒绝 |
| 着色器缓存函数表 | 表类型 30 按结构大小（64 位 8 字节）填一次，另取 24 字节与空表 | 装上 `pfnShaderCacheGetCaps` 并写一行 `filled` 行；24 字节回 `E_INVALIDARG`、表内不写，空表回 `E_INVALIDARG`，各写一行原因 |
| 平铺入口的入参行 | 三个平铺入口与 `pfnGetMipPacking` | 写入参行与前 8 个区域或范围；`pfnGetMipPacking` 写出资源描述，描述无效时写 `unknown` |
| 应用特定驱动状态的读取 | `pfnQueryAdapterInfoCb2` 的各种返回值与数据块 | 设备对象的 `app_state_status` 按返回值换成头文件的取值，不会是 `UNKNOWN`；回调表没有这一项时为 `NOT_SPECIFIED` 并写原因 |

`tests/d3d12_ext_features_test.c`（`D12-LOAD-DDI (ext features)`）按下面的分组核对扩展特性表的四个函数：

| 分组 | 输入 | 核对的内容 |
|---|---|---|
| 真实登记表的两个查询 | 假设备对象没有适配器（VIDEO 不报）；上限取 0～13，`pFeatures` 为空与非空；`Versions(2)`、`Versions(4)`、`Versions(10)` | 上限 0～3 回 `S_OK`、0 个；4～9 回 `S_OK`、1 个 `[4]`；10～13 回 `S_OK`、2 个 `[4, 10]`；`Versions(2)` 0 个，`Versions(4)` 2 个 `[1, 3]`，`Versions(10)` 1 个 `[2]` |
| 真实登记表的启用与收表 | `Enable(2, 30)`、`Enable(3, 1)`、`Enable(10, 1)`、`Enable(10, 2)`；`SetExtendedFeatureCallbacks(10, 空表, 64)` | `Enable(2, 30)` 与 `Enable(3, 1)` 回 `E_INVALIDARG`，原因分别是"本设备不报"与"没有登记"；`Enable(10, 1)` 回 `E_INVALIDARG`（版本不在版本表里），`Enable(10, 2)` 回 `S_OK` 并记进设备对象；收表交给着色器缓存一行，表为空回 `E_INVALIDARG` |
| 渲染通道开关 | `RK_D3D12_RPASS` 未设与 `"0"` 各一遍（单测钩子注入同一开关快照） | 特性 10 报不报与 1006 的 `RenderPassTier != 0` 相同；`"0"` 时 `Enable(10, 2)` 回 `E_INVALIDARG`，原因写"本设备不报" |
| 计数指针为空 | 两个查询的计数指针为空 | 都回 `E_INVALIDARG`，各写一行原因 |
| 着色器缓存一行 | 开发板实测的调用：上限不低于 4、`Enable(4, 1)`、表类型 10 带整张表；另取上限 2 与 3、特性号 0、1、2、版本 0 与 2、表类型 4、5、18、27、空表与少 1 字节的表 | 上限等于 4 时报 `[4]`，更高时报 `[4, 10]`，低于 4 时 0 个；版本 `[1, 3]`（由旧到新）；数组容量 0 回 `E_INVALIDARG`；`Enable(4, 1)` 回 `S_OK`，同一次调用置 `shader_cache_enabled` 并把 `ext_feature_version[4]` 记为 1；其余特性号与版本回 `E_INVALIDARG` 且标志不变；表类型 10 的表按值存进 `shader_cache_callbacks`，收表不置启用标志；其余表类型、空表与少 1 字节的表回 `E_INVALIDARG`，副本不变；另一设备 `Enable(4, 3)` 之后表类型 10 只收 24 字节的 0118 回调表，再交 16 字节的 0021 表按大小不符拒绝、已存的三项不变；同一原因只写一行 |
| 测试登记表 | 两行：特性 2（版本 `[44, 30]`，报）与特性 4（版本 `[1]`，不报） | 上限 1 报 0 个，2 与 13 报 `[2]`；容量不足回 `E_INVALIDARG`；`Versions(2)` 两段式先回 2 再写 `[44, 30]`；`Enable(2, 44)` 与 `Enable(2, 30)` 都回 `S_OK`、设备对象记下该版本、启用函数各调一次，`Enable(2, 37)` 与 `Enable(4, 1)` 回 `E_INVALIDARG`；没有行收表类型 10 时回 `E_INVALIDARG` |

`tests/d3d12_walk_test.c`（`D12-TEST-UNIT`）有两条全程用例，都按开发板实测的次序从取表走到 1082（取表之后的调用次序见[设备创建与销毁](../device/platform.md)）：

| 分组 | 输入 | 核对的内容 |
|---|---|---|
| 核心级走全程 | 三个实验开关取缺省；能力查询的类型与大小、建设备的入参、填表的表大小、物理适配器个数 1 都取开发板实测值 | 按开发板实测的次序走一遍：1074 → 版本协商 → 建设备 → 11 类能力查询（1006、1077～1081、1013、1087、1088、1004、1012 两次）→ 可选表 → 填设备核心、命令列表、命令队列与扩展特性四张表 → 扩展特性 0096 的查询 → 1005、1062、1067 → `pfnQueryNodeMap`（`pMap[0]` 写出节点 0）→ 1002、1003、1059、1082 → 销毁设备 → 关适配器；每一步都成功；1082 的回答是描述符堆的最低值；日志里没有 `Type=1007`，也没有 DXGI 表 |
| 通用级加只计算 | 两个实验开关取 `RK_D3D12_LEVEL=generic` 与 `RK_D3D12_COMPUTE_ONLY=1`（单测经 `d3d12_caps_set_test_switches` 注入）；其余同上 | 按开发板实测的次序走一遍：1074 → 版本协商 → 建设备 → 九次能力查询（到 1088 为止）→ 可选表 → 填四张表 → 扩展特性 0096 的查询 → 1005 → `pfnCheckFormatSupport`（格式 28 由实现回答，不是 0）→ 1062、1067 → `pfnQueryNodeMap` → 1002、1003、1059、1082 → 销毁设备 → 关适配器；每一步都成功；日志里没有 `Type=1007`、`Type=1004` 与 `Type=1012`，没有不认识的表类型 |

## 开发板上的检查

在开发板上设 `RK_D3D12=1` 与 `RK_D3D12_VERBOSE=1`，运行 `d3d12probe.exe -device`，从驱动日志读下面几处。通用级加只计算那条路另设 `RK_D3D12_LEVEL=generic` 与 `RK_D3D12_COMPUTE_ONLY=1`。

| 看什么 | 日志行 | 判据 |
|---|---|---|
| 建设备期间调用的桩 | `ddi stub: <表名> <成员名>, not implemented` | 只在首次建设备时出现；同名成员一行；`pfnQueryNodeMap` 与 `pfnCheckFormatSupport` 不再写这一行（见下两行） |
| 节点映射 | `pfnQueryNodeMap: device <设备> NumPhysicalAdapters=<个数>, one node: map[0]=0` | 填完四张表后被调用一次；从这一行读出运行时给的物理适配器个数；不应出现 `invalid argument:` 一行 |
| 格式支持 | `pfnCheckFormatSupport: format <格式号> -> 0x<位>` | 通用级路径被调用一次；从这一行读出运行时查询的格式号与实现回答的位 |
| 格式支持的桩行 | `ddi stub: device core pfnCheckFormatSupport, format <格式号> not supported, wrote 0` | 不应出现：设备核心表的这一项由 textures 区覆盖 |
| 扩展特性表两个查询 | `pfnGetSupportedExtendedFeatures: ... report 2 feature(s), first=4 (count only)` 与 `wrote 2 feature(s), first=4` | 缺省运行时查询过本驱动支持哪些扩展特性；VIDEO 不报，答复是着色器缓存与渲染通道两个特性 `[4, 10]`（`RK_D3D12_RPASS=0` 时只有 `[4]`） |
| 着色器缓存的启用与回调表 | `pfnEnableExtendedFeature: shader caching feature (4) version 1 enabled on device <设备>, ...` 与 `pfnSetExtendedFeatureCallbacks: device <设备> stored D3D12DDI_SHADERCACHE_CALLBACKS_0021: ...` | 在两个查询之后各一行；没有 `E_INVALIDARG` 的行 |
| 视频扩展特性报出 | `pfnGetSupportedExtendedFeatures: ... wrote 3 feature(s), first=2` 与 `pfnGetSupportedExtendedFeatureVersions: ... Feature=2: wrote 2 version(s), first=44` | 三类视频能力已实现、至少一类有能力时出现（不设实验开关也出现；`RK_D3D12_VIDEO_CAPS` 只顶替三个已实现常量，不改能力门槛）；特性次序 2、4、10，VIDEO 的版本是 `[44, 30]`；随后的 `pfnEnableExtendedFeature: video feature (2) version <版本> enabled ...` 一行写出运行时选的版本 |
| 视频表 | `pfnFillDDITable: filled video device table, TableType=4 TableSize=208 TableNum=0`，以及 `video decode list`（12/120）、`video process list`（14/120）、`video encode list`（21，启用 44 时 152、启用 30 时 144）、`video decode queue`（11/40）、`video process queue`（13/40）、`video encode queue`（22/40）的同形行 | VIDEO 报出之后出现；表大小与 [design.md](design.md) 的大小表一致；三张列表表的 `TableNum` 是 0；不应出现 `video table requested before the video feature is enabled` 一行 |
| 视频能力的回答 | `video: caps verdict device <设备>: ...` 与 `pfnGetCaps(video): Type=<类型> DataSize=<大小> answer=<摘要>` | 每台设备一行判定，每类首次一行回答；与探针 `-vcaps` 的打印一致 |
| 元命令枚举 | `pfnEnumerateMetaCommands: device <设备> *pNumMetaCommands in=<个数> pDescs=<NULL 或 non-NULL>: no meta command supported, *pNumMetaCommands=0, return S_OK` | 调用 `ID3D12Device5::EnumerateMetaCommands` 的程序得到 `S_OK`、个数 0；汇总行里没有 `ddi_stub_log:pfnEnumerateMetaCommands` |
| 桩的调用次数 | `summary CloseAdapter: ddi_stub_log:<成员名> x<次数>` | 次数与探针的建拆次数一起看：桩只在建设备期间被调用时，次数不随建拆 50 次增长 |
| 填表的表类型、大小与表号 | `pfnFillDDITable: filled <表名> table, TableType=<类型> TableSize=<字节数> TableNum=<表号>` | 运行时按表类型各填一次；TableSize 与 design.md 的大小表一致；扩展特性表是 `filled extended features 0096 table, TableType=27 TableSize=32 TableNum=0` |
| 表类型与表号被拒绝 | `pfnFillDDITable: invalid size:`、`invalid argument: pTable is NULL`、`command list table number out of range:`、`video command list table number out of range:` | 不应出现；出现时取日志里的取值 |
| 占位槽位 | `pfnUnused` 与 `pfnUnused2` | 日志里不应出现这两项 |
| 着色器与管线状态的参数行 | `ddi trace: device core <成员名>: call <N> ...` 与 ` (continued):` 续行（写这一行的是着色器的 14 个入口与管线状态的 3 个入口，见 [design.md](design.md) 的"pipelines 区"） | 建成设备后运行时调用 `pfnCalcPrivateShaderSize`、`pfnCreateComputeShader`、`pfnCalcPrivatePipelineStateSize`、`pfnCreatePipelineState`、`pfnDestroyShader`（`pfnDestroyPipelineState` 在拆设备时调用），每项前 8 次都有参数全文；着色器代码段是 `code=DXIL program`、`code=DXBC container` 或 `code=unknown` 之一；没有 `ddi stub` 与 `not implemented` 字样 |
| 着色器与管线状态的对象 | `pfnCreateComputeShader: shader <句柄> created: ...`、`pfnCreatePipelineState: pipeline state <句柄> created: ...` | 每建一个对象一行（开发板运行器给 `-umd12` 步骤开详细开关，管线状态的建成行第 9 个起是详细行、文字不变；缺省口径下第 9 个起只计数，见[日志](../logging/README.md)）；没有 `rejected:`、`translate failed`、`compile failed` 的行；参数行不再把代码落盘，需要取运行时给的程序时用 `RK_D3D12_DUMP_SHADERS`（[DXIL 转 NIR](../../shaders/dxil-to-nir/reference.md)） |
| 参数行入口的次数 | `summary CloseAdapter: ddi_trace:<成员名> x<次数>` | 次数不小于参数行里 `call <N>` 的最大值；第 9 次起只在这里计数 |

- `pfnFillDDITable` 与 `pfnGetOptionalDDITables` 已实现；填表的行见 [reference.md](reference.md) 的"日志行"。
- 通用级加只计算那条路上，运行时要求填第 27 号表（扩展特性 0096）。上板后看日志里是 `filled extended features 0096 table, TableType=27 TableSize=32` 还是 `unknown table type`；前者说明这张表填对了。
- 建设备期间与之后被调用的是设备核心表的哪些项，由上面的日志确定；取表之后的调用次序已写进[设备创建与销毁](../device/platform.md)。
- 填表与建设备的先后：开发板实测运行时先建设备再填表（日志里 `pfnCreateDevice` 的行在 `pfnFillDDITable` 之前）。
- 视频表的填写次序：VIDEO 报出后运行时按什么次序要七种视频表类型，见[视频接口的平台事实](../../../video/d3d12-video/ddi/platform.md)的"上板待读回"。
- 探针的 `D12P-LOOP` 与环境能力行见[探针：能力与计算](../../testing/probe-compute/reference.md)。

## 开发板切片

切片 `D12-LOAD-DDI:fill`（判据文件 `board-checks.psd1`）把上表里的填表、节点映射、格式支持、表类型被拒、占位槽位与桩的调用次数几行交给运行器：服务会话里运行 `d3d12probe -device` 两次，不开窗口，不需要有人在场。`device` 一步走缺省等级、建拆 50 次；`generic` 一步设 `RK_D3D12_LEVEL=generic` 与 `RK_D3D12_COMPUTE_ONLY=1`、建拆 1 次。运行器给两步设 `RK_D3D12_VERBOSE=1`，取各自进程的用户态驱动日志。

1. `device` 末行 `RESULT pass=<n> fail=0 exit=0`；日志里有 `pfnFillDDITable: filled … table, TableType=… TableSize=… TableNum=…`。
2. 两步都没有填表被拒的四种行、`pfnQueryNodeMap: invalid argument` 与设备核心表 `pfnCheckFormatSupport` 的桩行；`device` 一步没有 `pfnUnused` 与 `pfnUnused2`，内核日志没有 E 级行、页错误与超时恢复。
3. 运行时调不调某一项、交来的取值只记录，不判失败：`fill before device creation`（运行时先填表时才有）、`NumPhysicalAdapters` 的个数与个数大于 1 时的 `HIDE_NODE` 行、`pfnCheckFormatSupport` 的格式号与回答、通用级一路的第 27 号表、首次建设备期间调用的桩与 `CloseAdapter` 汇总行里桩的次数。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-LOAD-DDI:fill`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_ddi_tables.c`、`mesa:src/panfrost/d3d12/d3d12_ddi_tables.h`、`mesa:src/panfrost/d3d12/d3d12_ddi_stubs.cpp`、`mesa:src/panfrost/d3d12/d3d12_ddi_stubs.h`、`mesa:src/panfrost/d3d12/gen_ddi_members.py` | — |
| `fill` | 切片 | `D12-LOAD-DDI:fill` | — |

- `code` 取填表入口、桩与成员名单的生成三处。节点映射与格式支持的实现在查询区与纹理区的文件里，归各自的模块，不写进来。
- 本表暂不列 `L2` 行：单测在 mesa 的 D3D12 档构建目录里运行。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-08 | 30.0.1108.543 | `d3d12probe -device`：两个架构都有六个桩的参数行；运行时交给 `pfnCreateComputeShader` 的代码首双字是 `0x00050060`，是没有 DXBC 容器的 DXIL 程序头，这一包只认 DXBC，没有落盘。按 DXIL 程序头落盘的版本尚未上板。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
