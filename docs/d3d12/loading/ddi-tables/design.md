# 函数表与未实现项的设计

本文件写 D3D12 十四种表类型的版本与项数、成员名单的生成、桩的做法、返回值与日志、按区填表的框架、装表函数的调用约定与表大小。接口、生成脚本的用法与日志行的原文见 [reference.md](reference.md)。

## 概述

D3D12 运行时经 `pfnFillDDITable` 把十四种表类型交给驱动填写：设备核心表（`D3D12DDI_TABLE_TYPE_DEVICE_CORE`，0）、命令列表表（1）、命令队列表（2）、DXGI 表（3）、扩展特性表（`D3D12DDI_TABLE_TYPE_0096_EXTENDED_FEATURES`，27）、渲染通道表（`D3D12DDI_TABLE_TYPE_0043_RENDER_PASS`，20）、着色器缓存函数表（`D3D12DDI_TABLE_TYPE_0114_SHADERCACHE_FUNCS`，30）与视频的五张表（设备视频 4，视频解码队列 11、解码列表 12、处理队列 13、处理列表 14、编码列表 21、编码队列 22）[SDK: um/d3d12umddi.h:2488-2516]。每一项都是函数指针或 `void*` 占位，运行时按表类型与协商到的版本给出表结构的大小与表号。

十二个表结构（设备核心、命令列表、命令队列、扩展特性各一，DXGI 三版，视频五张）的每一项都装桩：运行时调用时写一行日志，返回该返回类型的"未实现"值。填表先由桩把本次那张表填满，再按固定次序调用十一个区的填表函数覆盖已实现的项。实现了某一区的模块只改自己的项，未实现的仍然是桩。渲染通道表与着色器缓存函数表没有桩，由填表入口直接装上真函数（见"填表的次序与按区"与"表大小"）。

填表入口在 `d3d12_ddi_tables.c`：`pfnFillDDITable` 每次收到运行时给的一张表，核对表类型与表大小后填桩并按区覆盖；`pfnGetOptionalDDITables` 回 0 张可选表。适配器入口（`d3d12_adapter.c`）的两个函数只转交这里。

## 表的版本与项数

| 表 | 结构 | 版本 | 项数 | 依据 |
|---|---|---|---|---|
| 设备核心 | `D3D12DDI_DEVICE_FUNCS_CORE_0116` | 0116 | 128 | [SDK: um/d3d12umddi.h:14752-14923] |
| 设备核心 | `D3D12DDI_DEVICE_FUNCS_CORE_0113` | 0113 | 128 | [SDK: um/d3d12umddi.h:14375-14546] |
| 设备核心 | `D3D12DDI_DEVICE_FUNCS_CORE_0112` | 0112 | 125 | [SDK: um/d3d12umddi.h:14125-14292] |
| 设备核心 | `D3D12DDI_DEVICE_FUNCS_CORE_0111` | 0111 | 125 | [SDK: um/d3d12umddi.h:13923-14048] |
| 设备核心 | `D3D12DDI_DEVICE_FUNCS_CORE_0109` | 0109 | 124 | [SDK: um/d3d12umddi.h:13606-13630] |
| 命令列表 | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0108` | 0108 | 75 | [SDK: um/d3d12umddi.h:13303-13388] |
| 命令列表 | `D3D12DDI_COMMAND_LIST_FUNCS_3D_0114` | 0114 | 75（39 项收应用对象句柄） | [SDK: um/d3d12umddi.h:14635-14720] |
| 命令队列 | `D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001` | 0001 | 7（5 个函数指针加 2 个 `void*` 占位） | [SDK: um/d3d12umddi.h:2729-2738] |
| DXGI | `DXGI1_4_DDI_BASE_FUNCTIONS` | 1.4 | 21 | [SDK: um/dxgiddi.h:737-760] |
| DXGI | `DXGI1_5_DDI_BASE_FUNCTIONS` | 1.5 | 22 | [SDK: um/dxgiddi.h:767-791] |
| DXGI | `DXGI1_6_1_DDI_BASE_FUNCTIONS` | 1.6.1 | 22 | [SDK: um/dxgiddi.h:798-822] |
| 扩展特性 | `D3D12DDI_EXTENDED_FEATURES_FUNCS_0096` | 0096 | 4 | [SDK: um/d3d12umddi.h:11878-11885] |
| 设备视频 | `D3D12DDI_DEVICE_FUNCS_VIDEO_0082_0` | 0082_0 | 26 | [SDK: um/d3d12umddi.h:16967-16995] |
| 视频解码命令列表 | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_DECODE_0094` | 0094 | 15 | [SDK: um/d3d12umddi.h:17260-17277] |
| 视频处理命令列表 | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0094` | 0094 | 15 | [SDK: um/d3d12umddi.h:17279-17296] |
| 视频编码命令列表 | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0094` | 0094 | 18 | [SDK: um/d3d12umddi.h:17238-17258] |
| 视频队列 | `D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020` | 0020 | 5（解码、处理、编码三种表类型共用） | [SDK: um/d3d12umddi.h:4713-4720] |
| 设备视频（VIDEO 启用 44 时） | `D3D12DDI_DEVICE_FUNCS_VIDEO_0110` | 0110 | 26 | [SDK: um/d3d12umddi.h:20604-20632] |
| 视频处理命令列表（VIDEO 启用 44 时） | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0106` | 0106 | 15 | [SDK: um/d3d12umddi.h:20284-20301] |
| 视频编码命令列表（VIDEO 启用 44 时） | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0103` | 0103 | 19 | [SDK: um/d3d12umddi.h:20043-20064] |

- 命令队列表的 `pfnUnused` 与 `pfnUnused2` 是厂商保留的占位，类型是 `void*`，不是函数指针。表结构共 7 个槽位；把"项数"只按函数指针数记成 5 会遗漏两个槽位，填表时这两个槽位必须写空指针，否则残留的值可能被运行时当作回调。
- 扩展特性表（表类型 27）的四项是"本驱动支持哪些扩展特性"的查询与开关，做法与取舍见下面的"扩展特性表（表类型 27）"。
- DXGI 表的 1.4、1.5、1.6.1 三版只在槽位数与大小上是前缀关系：1.4 是 21 项 168 字节 [SDK: um/dxgiddi.h:737-760]，1.5 是 22 项 176 字节 [SDK: um/dxgiddi.h:767-791]，1.6.1 也是 22 项 176 字节 [SDK: um/dxgiddi.h:798-822]。成员名与原型不是前缀：槽 9 在 1.4 是 `pfnOfferResources`、在 1.5 与 1.6.1 是 `pfnOfferResources1`；槽 16 在 1.6.1 的 `pfnPresent1` 收 `DXGI1_6_1_DDI_ARG_PRESENT`，1.4 与 1.5 收 `DXGI_DDI_ARG_PRESENT1`；槽 20 在 1.6.1 的 `pfnPresentMultiplaneOverlay1` 收 `DXGI1_6_1_DDI_ARG_PRESENTMULTIPLANEOVERLAY`，1.4 与 1.5 收 `DXGI_DDI_ARG_PRESENTMULTIPLANEOVERLAY1`。三版各生成一份名单与一份桩表；`d3d12_ddi_stubs.cpp` 为每版各写一条"项数乘以指针大小等于结构大小"的编译期断言。
- 设备核心表与命令列表表在头文件里还有更早的版本；本驱动报告的档由[版本协商](../versions/README.md)的版本档表给出，运行时按建设备时选中那一档给出表结构大小，本模块按版本档表里该档的核心表与命令列表表结构类型填写，再按档转换（见"填表的次序与按区"第 5 条）。
- 视频五张表只在视频扩展特性（VIDEO，特性 2）报出之后才由运行时要。三张视频命令列表表各记一个运行时表句柄，表号仅收 0；视频队列的三种表类型共用一个结构，运行时分别给三个表实例。视频表的永久桩名单有 21 项（运动估计、视频扩展命令与受保护会话），对应的能力一律报不支持：设备视频表上的 10 项保持桩；三张视频命令列表表上的 11 项由 video 区装成"置列表错误并写原因"的实现，运行时调用时不落到通用桩。名单见[视频接口的参考](../../../video/d3d12-video/ddi/reference.md)的"永久桩"。

## 成员名单的生成

`gen_ddi_members.py` 从 WDK 的 `d3d12umddi.h` 与 SDK 的 `dxgiddi.h` 读出十二个表结构（DXGI 三版、视频五张）共十二份名单的成员名，写出 `d3d12_ddi_members.h`。视频的永久桩名单另由同一脚本按成员名规则生成：

- 只读成员名，不解析函数原型。表结构的成员一行一个，PFND 风格的行取分号前的最后一个标识符；DXGI 的行写成 `HRESULT ( __stdcall * pfnX ) (参数)`，取 `*` 与 `)` 之间的标识符。新版表的清单另取每行的第一个标识符作函数指针类型名，按同一下标与基表比较（见下一条）。
- 成员声明跨行、成员名不以 `pfn` 开头或同一张表内重名时，脚本报错并停止，不生成半份名单。
- 输出每份名单一个 X 宏，每项是"成员名, 表内序号"，另有每份名单的项数宏。视频永久桩名单 `D3D12_DDI_VIDEO_PERMANENT_STUBS` 每项是"表宏名, 成员名"，按表的次序与表内序号排，共 21 项；规则是成员名含 `MotionEstimator`、`MotionVector`、`EstimateMotion`、`ExtensionCommand` 或 `ProtectedResourceSession`。文件开头写生成命令与"由脚本生成，不要手改"。
- 新版表清单 `NEW_VERSION_TABLES` 的每项写表的宏名前缀、新版结构名、基表结构名与说明。清单不为空时，每张新版表另出 `<表宏>_SAME`、`<表宏>_CHANGED`、`<表宏>_NEW` 三个 X 宏，每项是"成员名, 表内序号"：同一下标上成员名与函数指针类型名都相同是同型；成员名相同而类型名不同是换型；基表没有这个下标是新增。清单为空时生成结果与不设这项逐行相同。清单有八行：核心表 0111 相对 0109 是 121 个同型、3 个换型（第 59、60、75 项）与 1 个新增（第 124 项 `pfnGetTextureLayouts`）；核心表 0112 是 119 个同型、5 个换型（第 39、40、59、60、75 项）与 1 个新增（第 124 项）；核心表 0113 是 119 个同型、5 个换型（同 0112 的下标）与 4 个新增（第 124～127 项，后三项是应用特定的驱动状态）；核心表 0116 是 119 个同型、5 个换型与 4 个新增（下标同 0113）；命令列表表 0114 相对 0108 是 36 个同型、39 个换型（第 2、3、4、24～29、31～48、52、53、57、63～65、67、70～74 项）与 0 个新增；设备视频表 0110 相对 0082_0 是 22 个同型、4 个换型（第 7、8、23、24 项）与 0 个新增；视频处理命令列表表 0106 相对 0094 是 14 个同型、1 个换型（第 9 项）与 0 个新增；视频编码命令列表表 0103 相对 0094 是 16 个同型、2 个换型（第 15、16 项）与 1 个新增（第 18 项）。一类名单为空时写成一个不带续行符的空 X 宏。
- 成员行末尾的 `//` 注释在取成员名之前去掉：0114 版命令列表表的 `pfnOmSetAlphaBlendFactor` 一行带 `// unused`，不去掉会被当成跨行声明而拒绝生成。
- `--check` 重新生成并与已提交的文件按行比对，不同时退出码 1；读不到已提交的文件或它不是 UTF-8 时退出码 2。按行比较是因为工作树里检出的文件是 CRLF 行尾、生成结果写 LF，内容逐行相同即通过。自测用这一项发现头文件更新后没有重新生成名单。

生成的名单头提交进仓库，不在构建期生成：构建不依赖 Python 与 WDK 的安装路径；名单变化在自测与提交评审里可见。

## 桩的做法

`d3d12_ddi_stubs.cpp` 用 C++ 模板给每项装桩：

- 模板 `ddi_stub_impl<Fn, 表号, 项号>` 对 `R (APIENTRY *)(A...)` 做偏特化。每个特化定义静态成员函数 `ddi_stub`（原型是编译器从成员的函数指针类型推出的）与一个 `static constexpr` 的 `value`，指向该函数。
- 填桩的宏展开成 `table->member = ddi_stub_impl<decltype(table->member), 表号, 项号>::value;`。整份实现里没有函数指针的强制转换：成员的类型就是桩的类型，写错一处即编译失败。
- 每份名单一条编译期断言：项数乘以指针大小等于结构大小；另有一条断言核对 X 宏展开出的成员名数组的长度。头文件改版后名单没跟上时，编译或自测失败。断言消息只陈述大小与槽位。
- DXGI 三版各一份桩表：三份名单分别展开成各自的 `decltype(table->member)`，类型与对应版本的头文件一致。
- 命令队列表的两个 `void*` 占位由 `ddi_stub_impl<void *, …>` 的特化处理：`value` 是 `nullptr`，没有函数可以调用，因而不写日志、不计数。微软示例驱动同样把这两个槽位写成 `nullptr` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandQueueDdi.cpp:60-70]。
- 模板只按返回值的类别特化（`SIZE_T` 一族的三种签名形状与命令队列表的 `void*` 占位，见"桩的返回值"），不为单个成员特化。本驱动不支持、但答复确定的查询写成真函数覆盖桩，见"有确定答复的查询"。
- `APIENTRY` 在 x86 档是 `__stdcall`，偏特化同样匹配；x64 档的调用约定被编译器忽略，对匹配没有影响。
- 各项的实参在桩里没有名字，桩不解引用任何实参，也不写输出参数。

## 应用句柄入口

运行时从 0114 档起可以不让调用经过自己：高频录制入口由应用直接调用驱动，函数的第一个参数换成应用对象的句柄。为了驱动能从应用对象找回自己的对象，运行时空让对象的首部是一个"表指针 + 驱动对象指针"的头 `D3D12DDI_RUNTIME_BYPASS_HEADER` [SDK: um/d3d12umddi.h:14555-14560]；新的句柄类型是 `D3D12DDI_API_HCOMMANDLIST`、`D3D12DDI_API_HPIPELINESTATE`、`D3D12DDI_API_HSTATEOBJECT` 与 `D3D12DDI_API_HROOTSIGNATURE`，四个换算函数把句柄里的头解成驱动句柄 [SDK: um/d3d12umddi.h:14562-14601]。规范的说明见 [参考: ext-src/DirectX-Specs/d3d/D3D12RuntimeBypass.md:98-207]，绕过期间运行时不做轻量校验，驱动不必为此增加防御（同文件第 275～277 行）。

0114 版命令列表表（`D3D12DDI_COMMAND_LIST_FUNCS_3D_0114`，表类型 1）与基表 0108 版同大小（75 项、600 字节），其中 39 项改了原型、36 项相同、0 项新增 [SDK: um/d3d12umddi.h:14635-14720]。做法：

- 39 个换型项由 C++ 模板 `ddi_bypass_entry<Fn, 槽位, 基表成员指针>` 生成（`d3d12_ddi_bypass.cpp`）：对 `VOID (APIENTRY *)(D3D12DDI_API_HCOMMANDLIST, A...)` 做偏特化，入口把命令列表句柄与参数里的三个对象句柄经 `ddi_bypass_arg` 的重载换成驱动句柄（其余参数原样），再调用基表同一槽位的函数。换算后的实参类型与基表原型不合时编译失败；模板不对函数指针做强制转换。
- 句柄换算直接用头文件的四个 `inline` 函数（`GetDriverCommandListHandle` 等）。它们在 C++ 下是外部链接的 COMDAT，多个翻译单元各包含一份不冲突；C 下不调用它们。根签名一族的换算法对空头交空句柄（头文件的算法）；管线状态与状态对象的换算遇到空头会解引用空指针，运行时不这样调用，入口不加防御。
- 基表同一槽位的函数从进程内的"命令列表基表快照"取：区函数装的函数在各自文件里是 `static`，按名调用不到。填 0114 及以后各档的命令列表表时，先调用 `d3d12_ddi_bypass_snapshot` 把本次填好的基表复制进快照，再经 `d3d12_ddi_bypass_fill_0114` 把表交给运行时；快照每次写入同一组值，运行时取得表之前入口不会被调用。
- `pfnOMSetDepthBounds` 单独特化：应用直接调用时运行时不把 NaN 换成 0，入口自己把 NaN 的 `Min`、`Max` 各自换成 0，其余取值原样 [参考: ext-src/DirectX-Specs/d3d/D3D12RuntimeBypass.md:187-189]。
- 36 个同型项逐项复制基表；新增项为 0。0114 档的核心表与 0113 档相同（头文件里没有 0114 版核心表）。
- 日志：每个入口第一次被调用时写一行 `runtime bypass entry first used: <成员名>`，之后只读一个原子标志，不再写行、不计数、不进汇总行。录制是热路径，入口不查"只写一次"登记表。
- `APIENTRY` 在 x86 档是 `__stdcall`，偏特化同样匹配；x86 档的构建与 `tests/d3d12_ddi_bypass_test.cpp` 的运行都核对过这一条。
- 光线追踪加速结构的三个成员（构建、构建后信息、拷贝，第 60～62 项）在 0114 版里原型没有改（仍是 `_0054` 版、收驱动句柄）。第一阶段已实现：入口在 `d3d12_cmd_rtas.c`，装表在 `d3d12_cmd_area.c`，拒绝与后端失败的处理见[光线追踪的参考](../../advanced/raytracing/reference.md)的"命令列表表的三个入口"。规范的可绕过清单把它们也列进去了 [参考: ext-src/DirectX-Specs/d3d/D3D12RuntimeBypass.md:162-164、:315-317]，以头文件为准。
- 单测 `tests/d3d12_ddi_bypass_test.cpp` 把六个记录函数装进基表快照后经 0114 表调用，核对换出来的句柄与参数、深度边界的三种 NaN 组合、36 与 39 两类项的归属与首次调用日志。

## 桩的返回值

十二个表结构共 354 个槽位：352 个函数指针与 2 个 `void*` 占位。按声明出来的返回类型分为下表几类。规则是"该类型能以最小代价表达未实现"的取值：

| 返回类型 | 项数 | 桩的返回值 | 说明 |
|---|---|---|---|
| `VOID` / `void` | 194 | 无返回值，不写输出 | D3D12 的无返回值 DDI 多数按约定不会失败；向运行时报告错误可能使设备被移除 [推断]。带 `_Out_` 的五个查询在设备上是真函数，见"有确定答复的查询" |
| `HRESULT` | 112 | `E_NOTIMPL` | 统一的"未实现"；元命令两个枚举与扩展特性两个查询在设备上是真函数，见"有确定答复的查询" |
| `SIZE_T` | 32 | 64 | `CalcPrivate*Size` 一族；让运行时能分配私有内存，随后配对的创建入口未实现时回 `E_NOTIMPL`。设备上 `pfnCalcPrivateAddToStateObjectSize` 与其余已实现的求大小入口一样由所属区覆盖，不再回 64 |
| `UINT` | 5 | 0 | `pfnGetDescriptorSizeInBytes` 等；0 表示没有可报的尺寸或个数 |
| `void*`（返回） | 1 | 空指针 | `pfnGetShaderIdentifier` |
| `void*` 占位（不是返回值） | 2 | 空指针 | 命令队列表的 `pfnUnused` 与 `pfnUnused2` |
| `D3D12DDI_HEAP_AND_RESOURCE_SIZES` | 2 | 值初始化的零 | 按值返回的结构 |
| `D3D12DDI_CPU_DESCRIPTOR_HANDLE`、`D3D12DDI_GPU_DESCRIPTOR_HANDLE` | 各 1 | 值初始化的零 | 句柄结构 |
| `D3D12DDI_GPU_VIRTUAL_ADDRESS` | 1 | 0 | `pfnCheckResourceVirtualAddress` |
| `D3DKMT_HANDLE` | 1 | 0 | `pfnCheckResourceAllocationHandle` |
| `D3D12DDI_DRIVER_MATCHING_IDENTIFIER_STATUS` | 1 | 0 | 枚举的 0 值；设备上是 queries 区的真函数，回 `UNSUPPORTED_TYPE` |
| `D3D12DDI_PROGRAM_IDENTIFIER_0108` | 1 | 值初始化的零 | 按值返回的结构 |

- 视频五张表另有 79 个函数指针：`VOID` 55、`HRESULT` 16、`SIZE_T` 8。视频队列的五个函数都是 `VOID`。
- `SIZE_T` 与 `D3D12DDI_GPU_VIRTUAL_ADDRESS` 在 Windows 上是同一个底层类型（`unsigned __int64` 的别名），按返回类型无法区分，因此按函数签名区分：`CalcPrivate*Size` 一族有三种签名形状，各写一条偏特化回 64；GPU 地址那一项的签名是 `(D3D12DDI_HDEVICE, D3D12DDI_HRESOURCE)`，落到通用形状回 0。
- 三种签名形状是 `(D3D12DDI_HDEVICE, const T *)`（30 项，含视频设备表的 8 个 `CalcPrivate*Size`）、`(D3D12DDI_HDEVICE, D3D12DDI_HPIPELINELIBRARY)`（`pfnCalcSerializedLibrarySize`）与 `(D3D12DDI_HDEVICE, GUID, UINT, const void *, SIZE_T)`（`pfnCalcPrivateMetaCommandSize`）。
- 没有"临时值"：每一项的返回值就是上表的值，所属模块实现该项时换成真实现。

## 日志

- 每个桩第一次被调用时写一行关键行，正文是 `ddi stub: <表名> <成员名>, not implemented`；原因键是成员名，计数上限由日志模块决定。同一成员之后仅计数，不写行。
- 计数汇总由 `CloseAdapter` 写出，条目的调用点写成 `ddi_stub_log:<成员名> x<次数>`；开发板上从汇总行看出建设备期间与之后运行时调用了哪些桩。
- 同名成员共用一条日志与一个计数：`pfnBlt` 与 `pfnPresent` 在命令列表表与 DXGI 三版各一次，`pfnReclaimResources` 在设备核心表与 DXGI 三版各一次；DXGI 三版的同名项（例如 `pfnPresent1`、`pfnPresentMultiplaneOverlay1`）也共用一个键。槽 9 的 `pfnOfferResources`（1.4）与 `pfnOfferResources1`（1.5、1.6.1）是两个键。日志行里的表名是第一次调用的那张表。
- 每个桩成员占"只写一次"登记表的一个键。登记表没有固定上限，按键数增长；登记时内存分配失败的键每次都写整行、不计数，见[日志的参考](../logging/reference.md)。
- 有确定答复的查询是真函数，行文以 DDI 名开头，计数汇总条目的调用点是实现它的函数名，原文见 [reference.md](reference.md)。
- 着色器对象的十四项与计算管线状态的三项写参数日志，见下一节。

## pipelines 区

pipelines 区在 `d3d12_pipeline_area.c` 装设备核心表的 46 项，都已实现：

- 着色器对象十四项，实现在 `d3d12_shader.c`：四个求大小入口（`pfnCalcPrivateShaderSize`、`pfnCalcPrivateTessellationShaderSize`、`pfnCalcPrivateMeshShaderSize`、`pfnCalcPrivateGeometryShaderWithStreamOutput`），顶点、像素、几何、外壳、域、计算、放大、网格与带流输出的几何九个建立入口，以及 `pfnDestroyShader`。计算着色器的做法见[计算管线](../../shaders/compute-pso/README.md)，图形阶段见[图形阶段编译](../../gfx-shaders/stage-compile/README.md)。
- 管线状态三项（`pfnCalcPrivatePipelineStateSize`、`pfnCreatePipelineState`、`pfnDestroyPipelineState`），实现在 `d3d12_pipeline.c`。
- 第 83 项 `pfnRetrieveShaderComment`，实现在 `d3d12_shader_comment.c`。
- 混合、深度模板与光栅化三组状态对象各三项（`d3d12_state_objects.c`）与输入布局三项（`d3d12_element_layout.c`）。
- 管线库六项（下标 85～90，`d3d12_pipeline_library.c`）。
- 光线追踪状态对象七项（下标 105～107 与 110～113，`d3d12_rt_state_object.c`）与追加的两项（下标 115、116，`pfnCalcPrivateAddToStateObjectSize`、`pfnAddToStateObject`，同一文件）。
- 第 114 项 `pfnSetBackgroundProcessingMode`，装 `d3d12_bgp_set_mode`，实现归[后台处理](../background/README.md)（`D12-LOAD-BGP`）。

参数日志的解析与格式化留在 `d3d12_pipeline_trace.c`，由着色器对象的十四项与管线状态的三项写行：

- 详细开关（`RK_D3D12_VERBOSE` 恰为 `1`，或日志目录有 `rk_d3d12_verbose.txt`）打开时，每项前 8 次调用写参数全文，之后仅计数，次数由 `CloseAdapter` 的汇总行写出。字段的次序与措辞与桩时期相同，开头是 `ddi trace: device core <成员名>: call <N>`：这几项已不是桩，因此没有 `ddi stub` 与 `not implemented` 字样。字段按段拼接，一行装不下时在段的边界换行，续行以同一开头加 ` (continued):` 起头，不截断。
- `pShaderCode` 指向的代码按两种头识别：DXBC 容器（前 4 字节 `DXBC`，写版本、总大小与部分表）与 DXIL 程序头（第 3 个双字是 `DXIL`，写程序类型与版本、以双字计的长度、DXIL 版本与位码的偏移与大小）。不是 DXBC 容器时另写前 64 字节的十六进制。
- 参数行不再把第一个计算着色器的代码落盘。需要取运行时给的程序时，打开 `RK_D3D12_DUMP_SHADERS`，见[DXIL 转 NIR](../../shaders/dxil-to-nir/reference.md)。

运行时交来的代码不一定是 DXBC 容器：开发板实测 D3D12 运行时交给 `pfnCreateComputeShader` 的是裸 DXIL 程序，首双字 `0x00050060`（计算着色器 6.0），没有 `DXBC` 容器头。按 DXIL 程序头也识别一遍。

读取运行时给的代码只信两处长度：WDK 头把 `pShaderCode` 标为 `_In_reads_(pShaderCode[1])`（第 2 个双字是以双字计的长度；`PFND3D12DDI_CREATE_COMPUTE_SHADER_0003` 等原型）[SDK: um/d3d12umddi.h:2217-2218]，DXBC 容器另有头里的总大小。读取之前先用 `VirtualQuery` 量出从 `pShaderCode` 起连续可读的字节数，读取范围不超出它。代码长度超过 64 MiB 时视为头不对，不读部分表。

## 填表的次序与按区

`d3d12_ddi_tables_fill` 是 `pfnFillDDITable` 的实现，`d3d12_ddi_tables_get_optional` 是 `pfnGetOptionalDDITables` 的实现。一次填表调用的次序是：

1. 按表类型取期望大小；设备核心表与命令列表表按适配器上记下的 DDI 构建号取版本档表（见[版本协商](../versions/design.md)）的 `core_size` 与 `command_list_size`，还没有建设备时按最低档 0110 并写一行说明；不认识的表类型（含头文件中没有的 5、6、18）写一次原因后回 `E_NOTIMPL`。
2. 核对表大小（下一节）；`pTable` 为空或大小不符时写原因后回 `E_INVALIDARG`。
3. 命令列表表另核对表号：`D3D12DDI_COMMAND_LIST_TYPE` 只有 DIRECT(0) 与 BUNDLE(1) [SDK: um/d3d12umddi.h:1425-1429]，微软示例驱动按 Compute(0)、Render(1) 记两个运行时句柄 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.h:51-52]；表号不小于 2 时写取值后回 `E_INVALIDARG`，已记的句柄不变；表号通过时立即把运行时表句柄 `hRTTable` 按表号记进适配器对象的 `struct d3d12_ddi_tables_state`。三张视频命令列表表（表类型 12、14、21）各记一个句柄，表号只收 0；视频队列表不记句柄。
4. 填本次那张表的桩，再按下面的固定次序调用十一个区函数。扩展特性表填桩之后先经 `d3d12_ext_features_install` 装上四个真函数；渲染通道表（20）与着色器缓存函数表（30）没有桩：表类型 30 经 `d3d12_asd_install` 装上唯一的入口，表类型 20 在十一个区之后经 `d3d12_ddi_fill_render_pass` 装上 `pfnBeginRenderPass` 与 `pfnEndRenderPass` 两个入口（不论扩展特性 10 是否报出都填满）。
5. 设备核心表与命令列表表最后按档从基表转换到运行时给的表：区函数与桩都填在局部变量里的基表（核心 0109、命令列表 0108），`d3d12_ddi_core_from_base` 与 `d3d12_ddi_command_list_from_base` 按记下的档写进 `pTable`（目标先清零）。0110 档的新版表就是基表，整表复制；0111 档的核心表经 `d3d12_ddi_core_ver_fill_0111`（`d3d12_ddi_core_ver.c`）写成 0111 版，0112 档经 `d3d12_ddi_core_ver_fill_0112` 写成 0112 版；0113、0114 与 0115 三档的核心表相同，共用一个转换 case，经 `d3d12_ddi_core_ver_fill_0113` 写成 0113 版；0116、0117 与 0118 三档共用一个转换 case，经 `d3d12_ddi_core_ver_fill_0116` 写成 0116 版。各转换都是同型项逐项赋值、换型项装本档的入口、新增项装新函数。命令列表表在 0114 及以后各档经 `d3d12_ddi_bypass_fill_0114`（`d3d12_ddi_bypass.cpp`）写成 0114 版，装表之前先调用 `d3d12_ddi_bypass_snapshot` 把本次填好的基表复制进进程内快照（见"应用句柄入口"）。其余档的命令列表表整表复制。以后各档在转换函数里加 case。区函数与各模块的现有入口因此一行不改。
6. 设备视频、视频处理命令列表与视频编码命令列表三张表同样先填在局部变量里的基表（0082_0、0094、0094），再按适配器上记下的 VIDEO 启用版本写进 `pTable`（目标先清零）：启用 44 时经 `d3d12_video_ddi_ver.c` 的转换函数写成 0110、0106、0103 版，启用 30 或尚未启用时整表复制。其余表类型（命令队列、DXGI、扩展特性、渲染通道、着色器缓存函数表、视频解码命令列表与视频队列）直接填运行时给的表。

`d3d12_ddi_areas.h` 用 `struct d3d12_ddi_tables` 的十三个表指针（十二个有桩的表结构与渲染通道表）把表交给各区：

| 次序 | 区函数 | 负责的项 | 以后实现的模块 |
|---|---|---|---|
| 1 | `d3d12_ddi_area_memory` | 设备核心表的十六项：堆的映射与解除映射，堆与资源的求大小、建立与销毁，驻留与逐出，两个打开入口，五个核对入口（资源虚拟地址、资源分配信息、子资源信息、已有资源的分配信息与分配句柄），`pfnOfferResources` 与 `pfnReclaimResources` | [内存与缓冲资源](../../memory/README.md)（`D12-MEM`）、[共享堆与资源](../../sharing/shared-resources/README.md)（`D12-SHR-RES`） |
| 2 | `d3d12_ddi_area_textures` | 格式支持、多重采样质量、`pfnGetMipPacking` 与 `pfnCreateSamplerFeedbackUnorderedAccessView` 四项 | [格式表与格式能力](../../textures/formats/README.md)（`D12-TEX-FMT`） |
| 3 | `d3d12_ddi_area_descriptors` | 描述符堆六项、两个拷贝与 CBV、SRV、UAV、采样器、RTV、DSV 已实现 | [描述符与根签名](../../binding/README.md)（`D12-BIND`） |
| 4 | `d3d12_ddi_area_root_signature` | 根签名 | [描述符与根签名](../../binding/README.md)（`D12-BIND`） |
| 5 | `d3d12_ddi_area_pipelines` | 设备核心表的 46 项：着色器、管线状态、着色器注释、三组状态对象、输入布局、管线库、光线追踪状态对象（含下标 `115`、`116` 的两个追加入口）与第 `114` 项 `pfnSetBackgroundProcessingMode`（见"pipelines 区"） | [DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）、[后台处理](../background/README.md)（`D12-LOAD-BGP`） |
| 6 | `d3d12_ddi_area_command_lists` | 命令池四项、命令录制器四项、命令列表三项（设备核心表），命令列表表的六十一项（下标 0～15、17、23～52、54～57、60～64、67、68、70～72；其中丢弃 `pfnDiscardResource` 是 9，`pfnCopyTiles` 是 12，两个解析入口 `pfnResourceResolveSubresource` 与 `pfnResourceResolveSubresourceRegion` 是 14 与 54，`pfnSOSetTargets` 是 47，加速结构三项是 60～62，`pfnSetPipelineState1` 与 `pfnDispatchRays` 是 63 与 64，`pfnDispatchMesh` 是 67，`pfnBarrier` 是 68）已实现；命令列表表里没有任何区装的八项（下标 53、58、59、65、66、69、73、74）保持桩 | [命令分配器](../../commands/allocators/README.md)与[命令列表](../../commands/command-lists/README.md)（`D12-CMD`） |
| 7 | `d3d12_ddi_area_queues` | 设备核心表的命令队列三项与栅栏三项；命令队列表的提交、两个平铺映射、信号与等待五项（两个 `void*` 占位置空，见"表的版本与项数"）。时间戳没有设备核心表项 | [队列与同步](../../queues/README.md)（`D12-QUE`） |
| 8 | `d3d12_ddi_area_queries` | 查询堆三项（设备核心表下标 68～70，收时间戳、遮挡、管线统计、流输出统计与视频解码统计各类堆）与命令列表表的查询三项（下标 20～22）已实现 | [时间戳查询](../../commands/timestamp-queries/README.md)（`D12-CMD-TSQ`）与 [查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`） |
| 9 | `d3d12_ddi_area_indirect` | 命令签名三项（设备核心表下标 71～73，只收恰好一个派发参数的签名）与命令列表表的间接执行一项（下标 16）已实现；命令列表表的元命令归查询一侧 | [间接派发](../../commands/dispatch-indirect/README.md)（`D12-CMD-DINDR`）与 [查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`，元命令） |
| 10 | `d3d12_ddi_area_present` | 设备核心表的 `pfnGetPresentPrivateDriverDataSize`、命令列表表的 `pfnPresent` 与 DXGI 表的十九项（1.6.1 表另多 `pfnReclaimResources1`）已实现；命令列表表的 `pfnBlt`（下标 18）也由本区装上，实现在 `d3d12_present.c` | [呈现与 DXGI](../../present/dxgi-ddi/README.md)（`D12-PRES-DXGI`） |
| 11 | `d3d12_ddi_area_video` | 设备视频表的十六项（`pfnGetCaps`，解码器、解码器堆、视频处理器、编码器与编码器堆的求大小、建立与销毁）；三张视频命令列表表的全部项，其中永久桩名单上的 11 项是"置列表错误并写原因"的实现；视频队列表的提交、信号与等待三项，两个平铺映射项保持桩 | [D3D12 视频接口](../../../video/d3d12-video/ddi/README.md)（`VID-D12V-DDI`） |

- 填表的固定次序：先调用 `d3d12_ddi_stubs_*` 把本次那张表填满桩，再按上表的次序调用十一个区函数。各区只覆盖自己负责的项，没覆盖的保持桩。一次调用只有一张表，容器里其余指针为空。
- 区函数不得以另一张表非空为前提：一个区写两张表时（queues 区写设备核心表与命令队列表，command_lists、queries 与 indirect 三个区写设备核心表与命令列表表），对每张表各自判空后再写。在函数开头因为设备核心表为空就返回的写法，会使这个区在另一张表里的项保持桩；只写设备核心表的区才可以这样提前返回。填表入口的单测有一组专门核对这一条（[testing.md](testing.md)的"一次只填一张表"）。
- 现在 memory、textures、descriptors、root_signature、pipelines、queues、command_lists、queries、indirect、present 与 video 十一个区都有实现：memory 区在 `d3d12_memory_area.c`（设备核心表的十六项，见上表），textures 区在 `d3d12_texture_area.c`（设备核心表的 `pfnCheckFormatSupport`、`pfnCheckMultisampleQualityLevels`、`pfnGetMipPacking` 与 `pfnCreateSamplerFeedbackUnorderedAccessView`），descriptors 区在 `d3d12_descriptor_area.c`（描述符堆六项、两个拷贝与 CBV、SRV、UAV、RTV、DSV、采样器），root_signature 区在 `d3d12_root_signature.c`，pipelines 区在 `d3d12_pipeline_area.c`（设备核心表的 46 项，见"pipelines 区"），queues 区在 `d3d12_queue_area.c`（设备核心表的命令队列三项与栅栏三项，命令队列表的提交、两个平铺映射、信号与等待五项），command_lists 区有命令池四项、命令录制器四项与命令列表三项（设备核心表）以及命令列表表的六十一项（下标见上表）、在 `d3d12_cmd_area.c`（索引 60～62 的三项加速结构入口在 `d3d12_cmd_rtas.c`），queries 区有查询堆三项（设备核心表下标 68～70，收时间戳、遮挡、管线统计、流输出统计与视频解码统计各类堆）与设备核心表的四个查询（节点映射、驱动匹配标识、预建信息与工作图内存需求）、在 `d3d12_query_area.c`（命令列表表的查询三项已实现；光线追踪的两项已改为实现，见"有确定答复的查询"），indirect 区有命令签名三项（设备核心表下标 71～73）、元命令的三个查询与命令列表表的间接执行一项（下标 16）、在 `d3d12_indirect_area.c`，present 区有设备核心表的 `pfnGetPresentPrivateDriverDataSize`、命令列表表的 `pfnBlt` 与 `pfnPresent`、DXGI 表的十九项（1.6.1 表另多一项 `pfnReclaimResources1`）、在 `d3d12_present_area.c`，video 区在 `d3d12_video_area.c`（五张视频表上装的项见上表）。实现了某一区的一部分时，就在这个区自己的文件里加一行；各个区的实现因此不改同一处，也没有单独的空实现文件。
- 平铺资源的四个入口分属三个区，实现都在[平铺与保留资源](../../tiled/README.md)：
  - 设备核心表的 `pfnGetMipPacking`：textures 区（`d3d12_texture_area.c`），回答取自[保留资源](../../tiled/reserved/README.md)的块号空间。
  - 命令队列表下标 3、4 的 `pfnUpdateTileMappings`、`pfnCopyTileMappings`：queues 区（`d3d12_queue_area.c`），写入参行之后交给[块映射](../../tiled/tile-mappings/README.md)的 `d3d12_tile_map.c`。
  - 命令列表表下标 12 的 `pfnCopyTiles`：command_lists 区（`d3d12_cmd_area.c`），实现在[块拷贝](../../tiled/copy-tiles/README.md)的 `d3d12_cmd_tile_copy.c`。
  - 四项的声明与定义都写 `APIENTRY`，装表处不强制转换。能力回答按"四项都已装表"判定平铺资源层级 1 的第一条（[层级 2 语义的设计](../../tiled/tier2/design.md)的"层级判定"）。
- 区函数收到的是 `const struct d3d12_ddi_tables *`：容器本身只读，十三个指针指向的表可写；本次那张表的指针非空，其余为空。
- 扩展特性表也在容器里（`extended_features_0096` 指针），但十一个区都不覆盖它：它的四项按登记表分派，四个真函数在 `d3d12_ext_features.c`，填桩之后由填表入口经 `d3d12_ext_features_install` 装上。登记表现有三行：VIDEO（特性 2，版本 0113_0 与 0099_0，即 44 与 30）、着色器缓存（特性 4，版本 0021_0 与 0118_0）与渲染通道（特性 10，版本 2）。缺省两个查询答复 `[4, 10]`，VIDEO 报出时答复 `[2, 4, 10]`；启用把版本记进设备对象，VIDEO 的启用版本另记进适配器对象，填视频表时按它取结构。渲染通道表也在容器里（`render_pass_0053` 指针），十一个区同样不覆盖它。行的组成与答复见下面的"扩展特性表（表类型 27）"。

### 装进表的函数的调用约定

十一张 DDI 表、扩展特性表与适配器函数表的每个函数指针类型都含 `APIENTRY`：x86 上是 `__stdcall`，x64 与 ARM64 上调用约定被编译器忽略 [SDK: shared/minwindef.h:126-130]。因此：

- 装进这些表的每个函数在声明与定义处都写 `APIENTRY`，写在返回类型之后、函数名之前（`HRESULT APIENTRY`）；文件内只装表、不对外声明的静态入口仅在定义处写。
- 装表处直接赋值，不写强制转换：编译器按函数指针类型核对原型与调用约定。
- 漏写时 x86 档无法编译——直接装表的那一行报 `incompatible-function-pointer-types`。经强制转换装表能编过，但在 32 位进程里第一次调用就破坏栈，因此不用强制转换。
- 核对手段是 x86 档的编译（`mesa\build.ps1 -D3d12 -Arch x86`）：x64 与 ARM64 上调用约定被忽略，这两个档查不出漏写。规则、原因与另一种做法见[x64 与 x86 的设计](../../integration/multi-arch/design.md#调用约定)。

## 表大小

`pfnFillDDITable` 收到 `tableType`、`pTable`、`tableSize` 与表号 `uTableNum`。必需表的 `tableSize` 必须等于协商版本对应结构的大小（精确相等，不是"不小于"）：

| 表 | 结构大小 | 依据 |
|---|---|---|
| 设备核心 0116 | 1024 字节（128 × 8），按版本档表取 | [SDK: um/d3d12umddi.h:14752-14923] |
| 设备核心 0113 | 1024 字节（128 × 8），按版本档表取 | [SDK: um/d3d12umddi.h:14375-14546] |
| 设备核心 0112 | 1000 字节（125 × 8），按版本档表取 | [SDK: um/d3d12umddi.h:14125-14292] |
| 设备核心 0111 | 1000 字节（125 × 8），按版本档表取 | [SDK: um/d3d12umddi.h:13923-14048] |
| 设备核心 0109 | 992 字节（124 × 8），按版本档表取 | [SDK: um/d3d12umddi.h:13606-13630] |
| 命令列表 0108 | 600 字节（75 × 8），按版本档表取 | [SDK: um/d3d12umddi.h:13303-13388] |
| 命令列表 0114 | 600 字节（75 × 8），按版本档表取（与 0108 版大小相同） | [SDK: um/d3d12umddi.h:14635-14720] |
| 命令队列 0001 | 7 × 8 = 56 字节 | [SDK: um/d3d12umddi.h:2729-2738] |
| 扩展特性 0096 | 4 × 8 = 32 字节 | [SDK: um/d3d12umddi.h:11878-11885] |
| 渲染通道 0053 | 2 × 8 = 16 字节 | [SDK: um/d3d12umddi.h:18256-18259] |
| 着色器缓存函数表 0118（表类型 30） | 1 × 8 = 8 字节 | [SDK: um/d3d12umddi.h:21471-21475]、表类型号 [SDK: um/d3d12umddi.h:2525] |
| 设备视频 0082_0 | 26 × 8 = 208 字节 | [SDK: um/d3d12umddi.h:16967-16995] |
| 视频解码命令列表 0094 | 15 × 8 = 120 字节 | [SDK: um/d3d12umddi.h:17260-17277] |
| 视频处理命令列表 0094 | 15 × 8 = 120 字节 | [SDK: um/d3d12umddi.h:17279-17296] |
| 视频编码命令列表 0094 | 18 × 8 = 144 字节 | [SDK: um/d3d12umddi.h:17238-17258] |
| 视频队列 0020 | 5 × 8 = 40 字节 | [SDK: um/d3d12umddi.h:4713-4720] |
| 设备视频 0110（VIDEO 启用 44 时） | 26 × 8 = 208 字节 | [SDK: um/d3d12umddi.h:20604-20632] |
| 视频处理命令列表 0106（VIDEO 启用 44 时） | 15 × 8 = 120 字节 | [SDK: um/d3d12umddi.h:20284-20301] |
| 视频编码命令列表 0103（VIDEO 启用 44 时） | 19 × 8 = 152 字节 | [SDK: um/d3d12umddi.h:20043-20064] |

设备视频、视频处理命令列表与视频编码命令列表三张表按适配器上记下的 VIDEO 启用版本取结构：启用 44 时取上表最后三行，启用 30 或尚未启用时取 0082_0 与 0094 版；视频解码命令列表与视频队列两版相同。七种视频表类型在尚未启用时被要，都写一行 `pfnFillDDITable: video table requested before the video feature is enabled, using the 0099_0 (30) layout`（只写第一次）。

上表的大小是 64 位下的值。32 位下每个槽位 4 字节：0116、0113、0112、0111 与 0109 五版核心表是 512、512、500、500 与 496 字节，命令列表表 300、命令队列表 28、扩展特性表 16、渲染通道表 8、着色器缓存函数表 4、设备视频表 104、三张视频命令列表表 60、60、72 与视频队列表 20 字节，VIDEO 启用 44 时的设备视频 0110、视频处理 0106 与视频编码 0103 三张表是 104、60 与 76 字节；DXGI 表的 1.4 是 84 字节、1.5 与 1.6.1 是 88 字节。视频队列的三种表类型取同一个 40 字节的结构。

扩展特性表的 32 字节与开发板实测一致：开发板实测运行时给这张表的 `tableSize` 是 32；4 个函数指针在 x64 与 arm64 上都是 8 字节，结构大小与运行时给的大小相等，因此按精确相等核对通过。

大小不符时写表类型、实际大小、期望大小与表号，返回 `E_INVALIDARG`；同一表类型仅写第一次，之后仅计数。`pTable` 为空时写类型、大小与表号后返回 `E_INVALIDARG`。

设备核心表与命令列表表的期望大小按建设备时选的档取（版本档表的 `core_size`、`command_list_size`），不按 `tableSize` 认版本：0110 档是 992、0111 与 0112 档是 1000、0113～0118 档是 1024 字节（64 位；0113～0115 档取 0113 版，0116～0118 档取 0116 版），命令列表表各档都是 600 字节（0110～0113 档取 0108 版，0114～0118 档取 0114 版）；想用 `tableSize` 区分 0108 版与 0114 版的命令列表表同样不行（两版都是 600 字节），按档装表才能分辨。还没有建设备时按最低档 0110，并写一行 `pfnFillDDITable: fill before device creation, using 0110 layout`。"填表按档"的完整做法见[版本协商的设计](../versions/design.md)的"填表按档取大小"。

DXGI 表按运行时给的大小认版本：168 字节对应 1.4；176 字节对应 1.5 或 1.6.1。1.5 与 1.6.1 大小相同而原型不同（槽 16、20 的参数结构不同），单看 `tableSize` 分不出这两版；本驱动报告的版本档最低是 0110，176 字节一律按 1.6.1。1.4 是 21 项，1.5 与 1.6.1 各 22 项；三版各用自己那份名单与桩表，不共用。表类型不认识时返回 `E_NOTIMPL`，按类型只写一次。

着色器缓存的函数表（表类型 30）只有一个入口 `pfnShaderCacheGetCaps`，期望大小是 `sizeof(D3D12DDI_SHADERCACHE_FUNCS_0118)`（64 位 8 字节）。填表不看特性 4 的启用状态：运行时先要表还是先启用特性，两种次序都工作，填的时候不读设备状态。桩表为空，填表入口直接经 `d3d12_asd_install` 装上真函数；ABI 能力的两版结构与答复见[着色器缓存的参考](../../cache/shader-cache/reference.md)的"ABI 能力查询（表类型 30）"。

命令列表表的表号（`uTableNum`）取值 0 与 1；三张视频命令列表表的表号只收 0。越界时写取值与范围后返回 `E_INVALIDARG`，不写表内容。三张视频命令列表表通过时各把 `hRTTable` 记进 `struct d3d12_ddi_tables_state` 的对应成员。其它表的表号只写进日志，不校验。

填好一张表后写一行关键行（表名、表类型、表大小、表号），每张表第一次填时写；建拆循环里重复填同一张表只计数。

## 扩展特性表（表类型 27）

`D3D12DDI_TABLE_TYPE_0096_EXTENDED_FEATURES`（27）是运行时在开发板上直接要求填的一张表 [SDK: um/d3d12umddi.h:2514]。它的结构是 `D3D12DDI_EXTENDED_FEATURES_FUNCS_0096`，共四项 [SDK: um/d3d12umddi.h:11878-11885]：

| 槽 | 成员 | 原型 | 回答 |
|---|---|---|---|
| 0 | `pfnGetSupportedExtendedFeatures` | `(D3D12DDI_HDEVICE, D3D12DDI_FEATURE_0020, UINT32 *, D3D12DDI_FEATURE_0020 *)` [SDK: um/d3d12umddi.h:11875-11876] | 按登记表列出"报出且特性号不大于 `HighestAllowedFeatureNumber`"的行；两段式查询。缺省报 `[4, 10]`；上限低于 4 时 `S_OK`、0 个 |
| 1 | `pfnGetSupportedExtendedFeatureVersions` | `(D3D12DDI_HDEVICE, D3D12DDI_FEATURE_0020, UINT32 *, UINT32 *)` [SDK: um/d3d12umddi.h:4079-4080] | 特性在登记表里且本设备报出时回它的版本表；否则 `S_OK`、0 个 |
| 2 | `pfnEnableExtendedFeature` | `(D3D12DDI_HDEVICE, D3D12DDI_FEATURE_0020, UINT32)` [SDK: um/d3d12umddi.h:4082-4083] | 特性在登记表里、本设备报出、版本在版本表里时把版本记进设备对象并回 `S_OK`；否则 `E_INVALIDARG` |
| 3 | `pfnSetExtendedFeatureCallbacks` | `(D3D12DDI_HDEVICE, D3D12DDI_TABLE_TYPE, const void *, SIZE_T)` [SDK: um/d3d12umddi.h:4100-4101] | 按回调表类型找登记行；找到时把回调表交给该行并交回该行的返回值，找不到回 `E_INVALIDARG`。现有的只有表类型 10（着色器缓存） |

### 表大小

四项都是函数指针，表大小是 4 × 8 = 32 字节（x64 与 arm64 上指针都是 8 字节）。开发板实测运行时给的 `tableSize` 正是 32，与结构大小相等，按精确相等核对通过。大小不符时与其它必需表同一口径：写表类型、实际大小、期望大小与表号，返回 `E_INVALIDARG`。

### 是否由 `pfnGetOptionalDDITables` 报告

不由它报告；`pfnGetOptionalDDITables` 维持回 0 张。依据有三条：

- 头文件把 27 号表与设备核心、命令列表、命令队列、DXGI 并列在同一个枚举里，是运行时经 `pfnFillDDITable` 要求填的表 [SDK: um/d3d12umddi.h:2488-2516]。
- 微软示例驱动把扩展特性表当必需表填：`GetOptionalDdiTables` 回 0 张 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:406-416]，`FillDdiTable` 按表类型填扩展特性表 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:476-488]。示例填的是 0020 版（表类型 8），本驱动遇到的是 0096 版（表类型 27）；两者的前三项同名同原型，0096 版多一项 `pfnSetExtendedFeatureCallbacks`。
- 开发板实测：运行时先调 `pfnGetOptionalDDITables`（回 0 张），随后直接调 `pfnFillDDITable` 要第 27 号表。运行时是要求填，不是查询要不要。

### 四个函数的回答

四个函数按一张登记表分派，不按特性写分支。行按特性号升序，每行有特性号、版本表、"本设备报不报"的判定函数（为空即恒报）、启用函数、回调表类型与收回调表的函数（返回 `HRESULT`）。登记表现有三行：

| 特性号 | 版本表 | 报不报 | 启用函数 | 回调表 |
|---|---|---|---|---|
| 2，`D3D12DDI_FEATURE_0020_VIDEO` | `[44, 30]`（`D3D12DDI_FEATURE_VERSION_VIDEO_0113_0` 与 `_0099_0`，新的在前） | 设备的三类判定（视频解码、处理、编码有一类报出时报），缺省不报 | 经 `d3d12_adapter_record_video_feature_version` 把版本记进适配器对象，写一行；填视频表时按适配器上的记录取结构（见"表大小"） | 没有 |
| 4，`D3D12DDI_FEATURE_0021_SHADERCACHING` | `[1, 3]`（`D3D12DDI_FEATURE_VERSION_SHADERCACHE_0021_0` 与 `_0118_0`，由旧到新） | 恒报，不看设备状态或开关 | 把版本记进设备对象的 `ext_feature_version[4]`，置 `shader_cache_enabled` | 表类型 10：启用 3 时只收 `D3D12DDI_SHADERCACHE_CALLBACKS_0118`（24 字节，大小精确相等），否则收不小于 16 字节的 `D3D12DDI_SHADERCACHE_CALLBACKS_0021`；表为空或大小不符回 `E_INVALIDARG`，否则按值复制进设备 |
| 10，`D3D12DDI_FEATURE_0043_RENDER_PASS` | `[2]`（`D3D12DDI_FEATURE_VERSION_RENDER_PASS_0053_0`） | 与 1006 的 `RenderPassTier` 取同一个判定（`d3d12_caps_render_pass_supported`）：`RK_D3D12_RPASS` 为 `"0"` 时不报 | 写一行；表类型 20 从此刻起被运行时要求填 | 没有 |

着色器缓存一行的用途与查缓存、存缓存的做法见[着色器缓存](../../cache/shader-cache/README.md)；渲染通道一行与表类型 20 的填表见[渲染通道接口的参考](../../cmd-12x/render-pass-ddi/reference.md)。答复规则：

- `pfnGetSupportedExtendedFeatures` 只列"报出且特性号不大于 `HighestAllowedFeatureNumber`"的行。该入参的含义查不到原文，按名字推断为运行时不打算启用高于它的特性 [推断]；开发板读回见[视频接口的平台事实](../../../video/d3d12-video/ddi/platform.md)。
- 两段式查询：`pFeatures` 为空时仅写个数；数组不足时回 `E_INVALIDARG`；数组够时写满并置个数。
- `pfnGetSupportedExtendedFeatureVersions` 对不在登记表里或本设备不报的特性回 `S_OK`、0 个；对特性 4 回 `[1, 3]`、对特性 10 回 `[2]`，VIDEO 报出时对特性 2 回 `[44, 30]`，两段式同上。
- `pfnEnableExtendedFeature` 在特性不在登记表里、本设备不报或版本不在版本表里时回 `E_INVALIDARG`；通过时把版本记进设备对象的 `ext_feature_version`，调该行的启用函数并把它的返回值交回。
- `pfnSetExtendedFeatureCallbacks` 按回调表类型找行，找到时交回该行收表函数的返回值。只有着色器缓存一行收回调表（表类型 10）；其余表类型回 `E_INVALIDARG`。

开发板实测的调用次序：运行时填完表类型 27 立即调 `pfnGetSupportedExtendedFeatures`，再查特性 4 的版本、启用特性 4 版本 1、交表类型 10 的回调表。运行时只启用驱动报出的特性、只交表类型 10，因此启用与收表的 `E_INVALIDARG` 分支在开发板上走不到；驱动没有报出的特性号、版本或表类型按参数无效回答。

没有可报的行（上限低于 4）时两个查询回 `S_OK`、0 个。理由是运行时先查询"支持哪些扩展特性"再决定要不要启用；两个查询回 `E_NOTIMPL` 是"这次调用失败了"，不是"一个扩展特性都不支持"，可能让设备无法创建 [推断]。个数指针为空时无处写个数，回 `E_INVALIDARG`；给了数组时写 0 并回 `S_OK`，与个数查询一致。微软示例驱动的同名函数在空登记表下也是这个答复 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12ExtendedFeaturesDdi.cpp:3-36]。

## 有确定答复的查询

桩只给真正没有实现的项（创建、销毁、命令一类）。有一类 DDI 是查询：本驱动不支持对应的功能，但运行时要的答复是确定的，桩的通用返回值（`E_NOTIMPL`、不写输出、值初始化的 0）给出的是错误的回答。这些查询写成真函数，在所属区的文件里，填表时覆盖桩；扩展特性表的两个查询没有对应的区，写在 `d3d12_ext_features.c`。桩模板不再按签名形状为它们特化。

| 表 | 成员 | 所在文件 | 答复 | 依据 |
|---|---|---|---|---|
| 设备核心 | `pfnQueryNodeMap` | `d3d12_query_area.c` | 物理适配器 0 映射到节点 0，其余项写 `D3D12DDI_NODE_MAP_HIDE_NODE`（0xffffffff），数组写满；个数为 0 或数组为空时写一行原因、不写数组 | [SDK: um/d3d12umddi.h:2722-2724]；微软示例按 `pMap[i] = i` 写满 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1235-1244] |
| 设备核心 | `pfnGetWorkGraphMemoryRequirements` | `d3d12_query_area.c` | 最小、最大字节数与粒度写 0（能力回答报 `WorkGraphsTier=0`） | void 带 `_Out_` [SDK: um/d3d12umddi.h:13131-13132] |
| 设备核心 | `pfnEnumerateMetaCommands` | `d3d12_indirect_area.c` | `*pNumMetaCommands` 写 0，回 `S_OK`；计数指针为空回 `E_INVALIDARG` | `_Inout_` 计数 [SDK: um/d3d12umddi.h:7396]；微软示例写个数、回 `S_OK` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1422-1436] |
| 设备核心 | `pfnEnumerateMetaCommandParameters` | `d3d12_indirect_area.c` | 没有元命令与 `CommandId` 对应：回 `E_INVALIDARG`，个数写 0 | 微软示例对不认识的 `CommandId` 回 `E_INVALIDARG` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1438-1500] |
| 设备核心 | `pfnGetMetaCommandRequiredParameterInfo` | `d3d12_indirect_area.c` | 输出的 `ResourceSize` 写 0；本驱动无法创建元命令，运行时不应调用它 | void 带 `_Out_` [SDK: um/d3d12umddi.h:7402] |
| 设备核心 | `pfnGetMipPacking` | `d3d12_texture_area.c` | 保留资源：每切片的打包级数与打包块数，取自建出的块号空间；不是保留资源：两个输出写 0，写一行原因 | void 带 `_Out_` [SDK: um/d3d12umddi.h:2947-2952] |
| 扩展特性 | `pfnGetSupportedExtendedFeatures`、`pfnGetSupportedExtendedFeatureVersions` | `d3d12_ext_features.c` | 按登记表回答（缺省报着色器缓存与渲染通道两个特性），见"扩展特性表（表类型 27）" | 同节 |

- 每个查询第一次被调用时写一行（对象、入参与写出的答复），之后仅计数，原文见 [reference.md](reference.md) 的"日志行"。
- 光线追踪的两项查询（`pfnCheckDriverMatchingIdentifier` 与 `pfnGetRaytracingAccelerationStructurePrebuildInfo`）已改为实现，也在 `d3d12_query_area.c`：入口读适配器回答的光线追踪层级（`d3d12_adapter_rt_tier`，与 1006 的 `RaytracingTier` 同一判定），判据是层级不低于 1.0；层级为 0 时保持不支持的回答（三个大小写 0 并写原因，匹配标识返回 `UNSUPPORTED_TYPE`），层级不低于 1.0 时核对入参并经后端表取答复。开发板实测，层级为 0 时运行时也把这两项交给驱动。答复与日志行见[光线追踪的参考](../../advanced/raytracing/reference.md)的"设备核心表的两个查询"与"日志行"。
- 光追状态对象的两个追加入口（设备核心表的下标 115、116）不属查询一类：它们在 pipelines 区装成 `d3d12_rt_state_object.c` 的真函数，求大小不再回 64、追加不再回 `E_NOTIMPL`。`tests/d3d12_ddi_tables_test.c` 把这两项与只填桩的表逐项比较，见 [testing.md](testing.md) 的"其余的区装表核对"。
- 扩展特性表没有对应的区，四个函数由填表入口在 `d3d12_ddi_stubs_extended_features_0096` 填桩之后经 `d3d12_ext_features_install` 装上。
- 元命令的建立、初始化与执行（设备核心表的 `pfnCalcPrivateMetaCommandSize`、`pfnCreateMetaCommand`、`pfnDestroyMetaCommand` 与命令列表表的 `pfnInitializeMetaCommand`、`pfnExecuteMetaCommand`）仍是桩。
- 运行时在本驱动报的能力下会转发 `CheckDriverMatchingIdentifier`（开发板实测：层级为 0 时也转发，见[光线追踪的平台事实](../../advanced/raytracing/platform.md)的"开发板实测：层级为 0"）；`EnumerateMetaCommands` 的转发没有实测，答复按 SDK 与微软示例。

### pfnCheckFormatSupport 与 pfnCheckMultisampleQualityLevels：textures 区装实现

两个入口的原型在 WDK 头 [SDK: um/d3d12umddi.h:2936-2945]。textures 区（`d3d12_texture_area.c`）把它们换成 `d3d12_format_support.c` 的实现：

- `pfnCheckFormatSupport` 把 PanVK 交回的格式特性换算成格式支持位；输出指针为空时写原因、不写输出。通用级建设备时运行时查询的格式 28 由实现回答，不再写"不支持、写出 0"。
- `pfnCheckMultisampleQualityLevels` 按采样数在格式族内取交集回答质量档。v10 没有 2 采样，回答 0 并写一次原因。

两个入口只在建设备之后使用设备对象，因此填表时只换函数指针，不查询后端。回答规则、位表与日志行在[格式表与格式能力](../../textures/formats/design.md)与[参考](../../textures/formats/reference.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 脚本只读成员名，类型由编译器从表结构推出 | 函数原型带 SAL 注解与数组形参，脚本解析易错；成员类型就是桩的类型，写错一处即编译失败 | 脚本解析原型生成每项的 C 函数 | [SDK: um/d3d12umddi.h:13451-13616] |
| 桩文件用 C++ 模板，对外只给 C 接口 | 350 余项的原型不需要逐项抄写；x86 档的 `__stdcall` 由同一条偏特化匹配 | 手写 354 个槽位的函数；运行期按表项数循环填同一个万能函数 | [SDK: um/d3d12umddi.h:13451-13616] |
| 生成的名单头提交进仓库，不在构建期生成 | 构建不依赖 Python 与 WDK 的安装路径；名单变化在自测与评审里可见 | meson 在构建期调用脚本 | — |
| 命令队列表的 7 个槽位里两个 `void*` 占位置空，不写日志、不计数 | 两个槽位不是函数指针，生成不出有类型的桩；置空与微软示例一致，残留的值可能被运行时当作回调 | 把 `void*` 强制转换成函数指针；给占位装一个签名不符的空函数 | [SDK: um/d3d12umddi.h:2729-2738]；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandQueueDdi.cpp:60-70] |
| 表结构的项数按槽位记（命令队列 7 项） | 表大小按槽位算，两个占位也占指针宽度；只列函数指针项会遗漏占位 | 只列函数指针项 | [SDK: um/d3d12umddi.h:2729-2738] |
| 桩的返回值按声明类型给出"未实现"值 | 每项第一次被调用时的行为可预期；调用方不必先判断某项是否实现 | 全部返回 0；全部返回失败 | — |
| `SIZE_T` 一族回 64 | 运行时按返回值分配设备私有内存，随后的创建桩回 `E_NOTIMPL`，设备创建以失败结束而不是访问空指针 | 回 0 | — |
| `SIZE_T` 与 GPU 地址按签名区分 | 两者在 Windows 上是同一个底层类型，按返回类型无法区分；GPU 地址回 64 会被当作有效地址 | 给 `SIZE_T` 写一条类型特化 | [推断] |
| 原因键取成员名 | 日志模块按"调用点 + 原因"计数；成员名是调用方最容易对应的标识 | 每项的序号；表名加序号 | [日志](../logging/reference.md) |
| 按区填表的空实现集中在一个文件 | 各区并行实现时各自删去自己那一区的函数，不改同一处 | 各区各建一个空文件 | — |
| DXGI 三版各生成一份名单与一份桩表 | 三版只在槽位数与大小上是前缀关系；槽 9 的成员名不同，槽 16、20 的原型不同，共用一份名单会把 1.5/1.6.1 的项写成 1.4 的类型 | 用 1.6.1 一份名单填三版 | [SDK: um/dxgiddi.h:737-822] |
| 必需表的大小取精确相等 | 结构以函数指针数组的形式按协商版本给出；小于是旧版结构，大于是新版，两种都不能按本模块的结构写 | 取"不小于结构大小即接受"（微软示例的写法） | [SDK: um/d3d12umddi.h:2488-2528] |
| DXGI 的 176 字节固定取 1.6.1 | 1.5 与 1.6.1 大小相同，单看大小分不出；本驱动报告的版本档最低是 0110，运行时只会给 1.6.1 的槽 16、20 原型 | 按 1.5 填，或两个版本都填一遍 | [SDK: um/dxgiddi.h:767-822] |
| 命令列表表号按 0..1 校验 | 头文件的命令列表类型只有 DIRECT(0) 与 BUNDLE(1)，示例驱动也记两个句柄 | 不校验、直接按下标写 | [SDK: um/d3d12umddi.h:1425-1429]；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.h:51-52] |
| 扩展特性表（27）不由 `pfnGetOptionalDDITables` 报告 | 运行时在开发板上是直接要求填这张表；示例驱动也把它当必需表填，可选表回 0 张 | 把它当可选表报告给运行时 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:406-416]；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:476-488] |
| 扩展特性表的两个查询没有可报的行时回 `S_OK` 并报 0 个 | 运行时先查询支持哪些扩展特性；`E_NOTIMPL` 是失败而不是"一个都不支持"，可能让设备无法创建；示例驱动也是这个答复 | 按通用规则回 `E_NOTIMPL` | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12ExtendedFeaturesDdi.cpp:3-36]；[推断] |
| 扩展特性表的查询没有可报的行时，给了数组也回 `S_OK` 并写 0 | 这是与个数查询一致的答复；回 `E_INVALIDARG` 会让运行时把一次成功的询问当成失败 | 照示例驱动在数组路径上回 `E_INVALIDARG` | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12ExtendedFeaturesDdi.cpp:3-36]；[推断] |
| 扩展特性表的表大小取精确相等（32 字节） | 运行时给的 `tableSize` 是 32，与 4 个函数指针的结构大小相等；与其它必需表同一口径 | 取"不小于结构大小即接受" | [SDK: um/d3d12umddi.h:11878-11885] |
| 扩展特性表的两个查询写自己的行 | 这两项有答复而不是未实现，混在 `not implemented` 里看不出区别 | 沿用 `not implemented` 的措辞 | — |
| 有确定答复的查询写成所属区的真函数，桩模板不按签名形状为单个成员特化 | 按形状特化只能在发现一项回答错误后逐项补，`pfnCheckDriverMatchingIdentifier` 的 0、元命令枚举的 `E_NOTIMPL` 与 void 查询不写输出都落在通用规则里；写在所属区，回答与该区的实现放在一处 | 在模板里继续加按签名的偏特化 | [SDK: um/d3d12umddi.h:7396、8116-8123]；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1422-1436] |
| `pfnQueryNodeMap` 实现成真函数，把映射数组写满 | 开发板实测运行时在填表之后立即调用它；桩不写输出时运行时读到未初始化的内存，两条路径（ARM64 与 x64）在此之后的行为分岔 | 保留不写输出的桩；按 `pMap[i] = i` 填（本驱动只有一个节点，那是 2 个以上节点的答案） | [SDK: um/d3d12umddi.h:2722-2724]；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1235-1244]；开发板实测 |
| `pfnQueryNodeMap` 的多余项写 `HIDE_NODE` 而不是节点号 | 本驱动只报 1 个节点，第 1 个之后的物理适配器没有对应节点；头文件的 `D3D12DDI_NODE_MAP_HIDE_NODE` 就是"不作为节点出现"的取值 | 全部写 0（多个适配器映射到同一节点）；直接不写（残留未初始化的内存） | [SDK: um/d3d12umddi.h:2722]；[推断] |
| `pfnQueryNodeMap` 参数不合法只写日志、不写数组 | 返回类型是 `VOID`，没有报错误的通道；写出原因满足"拒绝要写原因" | 静默返回；写满整个数组（个数不可信时是越界写） | — |
| `pfnCheckFormatSupport` 的桩写出 0，设备核心表由 textures 区换成格式能力入口 | 输出参数带 `_Out_`，桩被直接调用时必须写出确定值，0 是"各支持位全空"；设备上的表改用实现，通用级建设备时运行时查询的格式 28 因此由 PanVK 的能力回答 | 设备上保留写 0 的桩；编一份格式支持表（归 textures 区） | [SDK: um/d3d12umddi.h:2936-2945]；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:3-40] |
| 0114 档的 39 个应用句柄入口由函数模板生成 | 原型只差第一个参数的类型，换算与转调是同一套代码；成员类型就是入口的类型，写错一处即编译失败，39 项不用逐项手抄 | 逐项手写 39 个入口；按槽位用整数索引取基表函数（要强制转换函数指针） | [SDK: um/d3d12umddi.h:14635-14720]；[参考: ext-src/DirectX-Specs/d3d/D3D12RuntimeBypass.md:118-207] |
| 基表同一槽位的函数从进程内的快照取 | 区函数装的函数在各自文件里是 `static`，按名调用不到；快照由填表入口在交表之前写入，入口只在其后被调用 | 为每个入口另存一份函数指针；把区函数改成非 static 并对每个入口声明 | [SDK: um/d3d12umddi.h:14635-14720]；[参考: ext-src/DirectX-Specs/d3d/D3D12RuntimeBypass.md:102] |
| 着色器缓存的函数表（30）不看特性 4 的启用状态就填 | 运行时先要表还是先启用特性由它自己决定，资料没有写次序；填表只装一个入口，不看设备状态就没有次序依赖 | 未启用特性时拒绝填表或留空 | [SDK: um/d3d12umddi.h:21471-21475]；[推断] |
| 按特性 4 的启用版本收两张回调表之一 | 版本 3 的表是 24 字节、三个回调，版本 1 的表是 16 字节、两个；版本 3 按精确相等收，多出的字节说明两边的结构不一致，按参数无效拒绝 | 一律按 24 字节收（版本 1 的运行时会交 16 字节）；按启用版本裁剪函数指针的副本 | [SDK: um/d3d12umddi.h:21455-21469] |
| 入口只写第一次调用的一行日志，不计数 | 录制是热路径，每次调用查"只写一次"登记表会拖慢；开发板只需要知道哪个入口被直接调用过 | 每个入口用 `D3D12_LOG_ONCE` 计数 | [参考: ext-src/DirectX-Specs/d3d/D3D12RuntimeBypass.md:98-106] |

## 待开发板确认

- `pfnFillDDITable` 在 `pfnCreateDevice` 之前还是之后被调用尚未查明。设备如何取得命令列表表的运行时表句柄（`hRTTable`）取决于这个次序：填表时记在适配器对象里，还是建设备时从运行时句柄取。结论写进设备创建与销毁模块的 `platform.md`（[设备创建与销毁](../device/README.md)，`D12-LOAD-DEV`）。已查明的是：开发板实测运行时先建设备再取表（[设备创建与销毁](../device/platform.md)）。
- 运行时给 `pfnQueryNodeMap` 的 `NumPhysicalAdapters` 实际取值：开发板实测过它被调用，但桩当时不写输出也没有记参数个数；真函数把个数写进日志，上板从这一行读出。个数大于 1 时核对 `HIDE_NODE` 的各项是否被运行时接受。
- 运行时给 `pfnCheckFormatSupport` 的格式号：通用级路径开发板实测被调用一次；实现写出的 `pfnCheckFormatSupport: format <格式号> -> 0x<位>` 一行记下格式号与回答。
- 运行时在建设备期间与之后调用设备核心表的哪些桩，从 `CloseAdapter` 的汇总行读出；`D12P-LOOP` 建拆循环里桩的计数应当只随第一次建设备增长。
