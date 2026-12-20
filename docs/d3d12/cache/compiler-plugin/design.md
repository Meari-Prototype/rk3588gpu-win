# 离线编译插件的设计

上级：[离线编译插件](README.md)。本文件写插件提供什么、版本协商、两张函数表、键与值、编译设备与离线传输、构建与发布，以及设计选择与推断处。外部规则见 [platform.md](platform.md)，入口、字段与日志行见 [reference.md](reference.md)。

## 插件提供什么

一个 DLL、一个导出 `D3D12OpenCompilerDDI`、两张表。

- 打开插件时交出五项入口：销毁插件对象、查询支持的插件 DDI 版本、选定版本、取表、设回调表。这五项只用于协商与取表，不涉及 GPU。
- 取表按表类型分派：表类型 0 是能力表（七项），表类型 1 是编译表（九项）。两张表由插件按调用方给的内存填满，表的大小必须与正式头结构的大小精确相等。
- 回调表类型 0 是缓存回调表（三项），由调用方在建编译器对象之前交来。
- 插件对象里没有 GPU 设备。插件对象上的编译设备到第一次查能力、查格式或查多重采样时才建，插件对象销毁时拆；建编译器对象时另建一台由该对象独占的设备。

## 版本协商与取表

| 步骤 | 做法 |
|---|---|
| 查询版本 | 两步：容量为 0 时只写个数 1；给了数组时写 `D3D12DDI_COMPILER_SUPPORTED_0002`（`0x000c000000020000`）并置个数 1。数组更大时只写第一项，其余不动 |
| 选定版本 | 只收 `D3D12DDI_COMPILER_SUPPORTED_0002`，同时记下调用方给的用户态 DDI 版本。其余插件 DDI 版本返回 `E_INVALIDARG` 并写原因 |
| 取表 | 未选定版本时返回 `E_FAIL` 并写原因；表类型 0 与 1 按 `sizeof` 精确相等的 `TableSize` 收，其余表类型与大小不符返回 `E_INVALIDARG` |
| 设回调表 | 未选定版本时返回 `E_FAIL`；表类型不等于 0、表为空、大小不等于三项指针、三个函数指针有空的返回 `E_INVALIDARG`。收下时按值复制进插件对象 |

- 只报 `0002` 的理由：正式头的 `0001` 与 `0002` 只差两个状态对象入口的入参（`0002` 换了 `PFND3D12DDI_COMPILER_COMPILE_ADD_TO_STATE_OBJECT` 与求大小入口的结构）[SDK: um/d3d12compilerddi.h:28-34]；本插件不编状态对象，报较新的一版即可，报 `0001` 只会让调用方多一条分支。
- 选定版本之前拒绝取表的理由：表的成员按选定版本的插件 DDI 版本解释 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:579]。未选定就填表会把一份未经协商的表交给调用方。
- 用户态 DDI 版本只记入日志：正式头里插件 DDI 版本与用户态 DDI 版本的对应由调用方在 `pfnSetSelectedVersion` 里一并给出 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:316-324]，本插件的表结构与入参直接取正式头，不按这个版本换结构，因此不校验它。

## 插件对象与编译设备

- 插件对象用进程堆分配，魔数 `0x504c5547`（`PLUG`）。每个入口先从 `D3D12DDI_HCOMPILERDDI.pDrvPrivate` 取回对象并核魔数，不是本模块建的对象写原因并拒绝，不解引用来路不明的指针。
- 编译设备在第一次需要时建：查能力、查格式、查多重采样、建编译器对象四处。插件对象上的那一台建过一次之后交出同一个对象；建立失败时记下返回码，此后直接回答同一个失败，不再重试。云编译机没有 GPU 时，每次重试都重复付出一次建立与拆除的开销。建编译器对象时另建一台由该对象独占的设备，与插件对象上那一台分开。
- 一个编译器对象一台编译设备。`pfnCreateCompiler` 建一台，`pfnDestroyCompiler` 拆掉；对象只存插件指针与编译设备指针，私有内存由调用方按 `pfnCalcPrivateCompilerSize` 的回答给。
- 编译设备与插件对象是两台不同层次的对象：插件对象管协商与表，编译设备管 GPU 环境的建立与拆。调用方先拆编译器对象、后拆插件对象时，两个指针都有效。

## 能力表的七项

| 项 | 做法 |
|---|---|
| `pfnGetCaps` | 按名单走编译设备的能力回答，与用户态驱动的 `pfnGetCaps` 是同一个函数。名单是 `SHADER`、`D3D12_OPTIONS`、`OPTIONS_0090`、`_0091`、`_0093`、`_0098`、`_0101`、`_0102`、`_0109`、`_0110`、`_0118`、`SHADER_MODEL_6_8_OPTIONS_0110`、`0011_SHADER_MODELS`、`0081_3DPIPELINESUPPORT1`；名单之外返回 `E_INVALIDARG` 并写原因 |
| `pfnEnumerateAdapterFamilies` | 只有下标 0：族名按离线传输的 GPU 号查用户态驱动的同一张表，本驱动只有 `Mali-G610`。其余下标返回 `DXGI_ERROR_NOT_FOUND` |
| `pfnEnumerateAdapterFamilyABIVersions` | 只有一个 ABI 版本，最新的在 `[0]`。五条判定见下 |
| `pfnGetEnumerateAdapterFamilyCompilerVersion` | 族的编译器版本，与用户态驱动的 `pfnShaderCacheGetCaps` 回答同一个值 |
| `pfnGetApplicationProfileVersion` | 恒为 0 |
| `pfnCheckFormatSupport` | 走用户态驱动的同名入口，设备是编译设备的前端设备对象 |
| `pfnCheckMultisampleQualityLevels` | 走用户态驱动的同名入口取质量档个数，回答"这一档在不在里面" |

ABI 版本枚举的五条判定，五条都来自规范，次序如下 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:974-986]：

1. 计数指针为空时返回 `E_INVALIDARG`。
2. 族下标不是 0 时计数写 0、返回 `DXGI_ERROR_NOT_FOUND`。
3. 数组为空时计数写 1、返回 `S_OK`。
4. 数组非空而容量为 0 时计数写 1、返回 `DXGI_ERROR_MORE_DATA`。
5. 容量足够时写一个版本、置计数 1、返回 `S_OK`；容量更大时只写一项。

- 四个按 `pTarget` 取值的入口（`pfnGetCaps`、`pfnGetApplicationProfileVersion`、`pfnCheckFormatSupport`、`pfnCheckMultisampleQualityLevels`）先核目标：族下标必须是 0，ABI 版本必须是本插件报告的那一个。不符时返回 `E_INVALIDARG` 并写原因，因为调用方只会交从枚举得到的值 [推断]。
- 族名为 `Mali-G610` 时写满 128 个 `WCHAR` 的定长区，名之后补 0。

## 编译表的九项

| 项 | 做法 |
|---|---|
| `pfnCalcPrivateCompilerSize` | 返回编译器对象结构的大小，与目标无关 |
| `pfnCreateCompiler` | 核对私有内存、目标与缓存回调表，建一台编译设备；缓存回调表未设时返回 `E_FAIL` 并写原因 |
| `pfnDestroyCompiler` | 拆编译设备、清字段与魔数 |
| `pfnCompilePipelineState` | 判定次序见下 |
| `pfnCalcPrivateStateObjectSize` | 返回 0 并写原因 |
| `pfnCompileCreateStateObject` | 返回 `E_NOTIMPL` 并写原因 |
| `pfnCalcPrivateAddToStateObjectSize` | 返回 0 并写原因 |
| `pfnCompileAddToStateObject` | 返回 `E_NOTIMPL` 并写原因 |
| `pfnDestroyStateObject` | 空操作，详细档写一行 |

`pfnCompilePipelineState` 的判定次序：

1. 核编译器对象的魔数，不是本模块建的对象返回 `E_INVALIDARG`。
2. 缓存会话句柄为空时返回 `E_INVALIDARG` 并写原因：没有地方存值。
3. `ValueTypeFlags` 里目标代码（`0x1`）与元数据（`0x2`）之外的位写一行原因后忽略：本驱动不产调试 PDB 与性能数据。
4. 管线状态参数为空时返回 `E_INVALIDARG`。
5. 经编译设备建出管线状态。失败时写原因、返回同一个失败码，不存值、不交键。
6. 编译设备判这条管线状态不能按段存取时（见"不存段条目的管线状态"），不查值、不存值，写一行原因（同一原因只写第一次），交 0 个键。
7. 其余管线状态每个阶段先按键查会话里是否已有值，已有值时不再存；否则按 `flags` 存目标代码、元数据或两者。两份都不要时（`flags` 为 0 或只有调试 PDB 一类位）不存值，仍交键。
8. 交一次 `SetObjectValueKeys`，键数等于阶段数（第 6 项为 0）、按阶段号升序。
9. 归还编译设备给出的缓冲并返回。

- 状态对象五项返回"不建"的理由：本驱动没有光线追踪与工作图，状态对象没有可编的内容。求大小返回 0 与编译返回 `E_NOTIMPL` 都把原因写进日志，调用方据此判这一版插件不支持状态对象。
- 查值、存值与交键的失败只写原因，不改变本次编译的结果：管线状态已经编出，值没进缓存只影响下一次的命中。用户态驱动存缓存失败也是这个口径。

## 键与值

- 键与用户态驱动相同：编译设备按与 `pfnCreatePipelineState` 同一组函数拼出 1884 字节的键，段与偏移见[着色器缓存](../shader-cache/reference.md)的"键"。
- 每个阶段一份值。目标代码是 PanVK 的序列化字节，不带条目头；元数据是条目头加编译器版本（`D3D12_CACHE_METADATA_BYTES`）。版本一类的信息放元数据，不放目标代码 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:360]。
- 顶点段元数据的条目头带配对记录。编译设备按与 `pfnCreatePipelineState` 同一条路径建管线状态，各段在同一次链接编译里编出：有像素着色器时先编片元段，片元段的 noperspective 掩码固化进顶点段。记录由 `d3d12_pipeline_gfx_get_vertex_pair_record` 取，与用户态驱动存缓存时同一个函数：有片元段时种类 2、掩码取片元段的，没有时种类 1、掩码 0。取不到记录（后端读不出两段的接口）时这次编译返回 `E_FAIL` 并写原因，不存值：没有记录的顶点段条目无从判断它能与哪个像素段配对。
- 计算管线状态一个阶段；图形管线状态取顶点段，有像素着色器时再取像素段，按阶段号升序（像素 0 在前、顶点 1 在后）。几何、外壳与域三段不单独出值：它们的二进制与顶点、像素段链接在一起编出，键也只在顶点与像素两段里。
- 每阶段的描述直接带 `pShaderCode`、`ShaderCodeHash` 与 IO 签名，编译设备用它们建出同一份键；根签名、混合、光栅器、深度模板与元素布局各是值结构。网格管线交 0 个阶段的键、`stages_cacheable` 为假：网格、放大与像素三段一起链接编出，缓存的条目只描述顶点与像素两段成对换用。
- `SetObjectValueKeys` 交全部阶段的键，次序按阶段号。一次编译只调一次，这是规范的要求 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:1663]。

## 不存段条目的管线状态

- 条件：图形管线状态有几何段、有外壳与域段、有流输出表项、有视图实例化，或深度范围测试打开而应用没有像素着色器（后端补一份只有序言的片元段），五项任一为真。插件与运行时着色器缓存共用 `d3d12_cache_rules.h` 的 `d3d12_cache_pso_stages_cacheable`，两边的条件逐项相同（网格管线另由 `d3d12_pipeline_gfx_get_cache_key` 一律回假）；用户态驱动建管线状态时，管线库对全部段组成都查并按段换用（含视图实例化、补空片元段与网格），与本函数只管运行时缓存不同。
- 五项的取值：编译设备按与 `pfnCreatePipelineState` 同一条路径建出管线状态后，从它的摘要（`d3d12_pipeline_gfx_get_info`）读出，与用户态驱动建同一条管线状态时的判定同源。补空片元段一项按"应用没有给像素着色器、建成的管线状态却有像素段"判；这份片元段没有应用的着色器可作键，编译设备不取像素段，只交顶点段。
- 不存的原因：用户态驱动对这几类管线状态既不查也不存缓存，它们的段键从不被用户态驱动用到；顶点段的键不记后面接着几何段或细分段，插件存下的这类条目只会被同一顶点段的"顶点加像素"管线状态错误命中，取得与几何段或细分段一起编出的顶点段。
- 键：仍调一次 `SetObjectValueKeys`（规范要求返回前调一次 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:1663]），键数为 0。交出的键表是运行时在协作场景里交还给驱动的那组值 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:1504]，这组键下没有存值；规范与正式头都没有写键数为 0 是否合法 [SDK: um/d3d12compilerddi.h:252-256]，交 0 个键与"什么也不存"一致 [推断]。
- 日志：第一条这类管线状态写一行 `no value key is reported`，带五项取值（`geometry=`、`tessellation=`、`stream_output=`、`view_instancing=`、`depth_bounds_empty_pixel=`）；之后的只计数，详细档写一行带累计数。编译与返回值不变（返回 `S_OK`）。
- 缓存头格式版本因此由 4 加到 5（见[着色器缓存](../shader-cache/design.md)）：旧插件存下的这类条目可能已在系统缓存里，旧版本号的条目一律按版本拒绝。第 6 版在图形的两段键的偏移 35 加了深度范围测试与深度写两位，旧条目同样按版本拒绝。ABI 版本取缓存头格式版本，随之为 6。

## 离线传输与编译设备

- 离线传输不打开适配器。`DEV_QUERY` 四类按开发板实测值回答：GPU 号 `0xa8670005`、核心掩码 `0x50005` 与其余字段与单测的假 kmod 设备逐字段相同。
- 分配是主机内存，64 字节对齐；GPU 虚拟地址从一个固定区间按页递增发放，不复用；建拆上下文与硬件队列给递增的假句柄；提交只计数，监视栅栏在 GPU 信号时立即写成提交的值。
- 与适配器、显示、共享、视频相关的入口返回 `STATUS_NOT_SUPPORTED`，同一入口只在第一次写一行带入口名的原因。计数与句柄发放在锁里。
- 编译设备建在离线传输上：kmod 设备、PanVK 物理与逻辑设备、前端设备对象。内部设备启用的特性与开发板上的用户态驱动同一份，能力与格式回答走用户态驱动的同一组函数，因此同一输入编出的二进制与开发板上逐字节相同。
- 内部设备的两项特性由 PanVK 按进程的 `RK_VK_GS` 环境变量决定：几何着色器，以及细分与填充模式一组。变量缺省启用，取值为 `"0"` 时关闭。同一个进程里建出的编译设备与用户态设备取到同一份取值；跨机器使用时两台机器的取值必须相同，否则同一份输入可能编出不同的顶点段。能力回答另按建设备时读下的开关快照，两台机器的开关也必须一致。
- 编译设备没有运行时回调。前端建根签名要用的静态采样器集合是一块内嵌堆，正常路径要 VidMm 的分配；编译设备改在主机上分配，GPU 地址取固定假地址。编译只读描述符的编码与布局，不读这块内存的内容。
- 着色器缓存视为未启用：设备对象的启用标志为假，查缓存与存缓存都不调回调，编译仍然进行。其余需要运行时回调或内核往返的入口按失败处理并写原因。

## 构建与发布

- meson 目标 `rk3588gpu_d3d12plugin`，源文件三个 `.c`，链接的是与用户态驱动同一组静态库：前端、各架构静态库与 PanVK 两侧的库。
- 导出表只有 `D3D12OpenCompilerDDI`；x64 与 ARM64 各一份导出。版本资源与用户态驱动同一写法，只在交叉构建设 Windows 目标时编译。
- x64 与 ARM64 都编。x86 不编：调用插件的是 64 位编译运行时。
- 构建脚本在 `-D3d12` 档把 DLL 与 `.pdb` 复制进 `mesa\out\<时间>-d3d12\<架构>\`，与 `rk3588gpu_umd12.dll` 同一目录，并写一份 `source.txt`。只编插件目标时目录里只有插件。
- 不进 INF、不安装到开发板。

## 设计选择

| 选择 | 理由 | 依据 |
|---|---|---|
| 族名按 GPU 号的产品号查表，表里只有 `0xa867` | 同一产品号的芯片共用一份编译结果，族名不带驱动、板子与架构修订号；别的产品号没有编出的产物可比对，回答 `E_FAIL` 并写出产品号，不做猜测 | `d3d12_asd.c` 的族名表与 `d3d12_asd_adapter_family` |
| ABI 版本绑缓存值的头格式版本 | 缓存值的头里有格式版本，格式一变旧值就不能读；把 ABI 版本取成同一个数，驱动报的 ABI 范围与插件报的 ABI 版本自然对应。最小与最大相等，0 保留的约定由编译期断言挡住 | `d3d12_asd_abi_version` 与 `d3d12_cache_rules.h` 的 `D3D12_CACHE_FORMAT_VERSION`；[参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:982] |
| 编译器版本取构建时 meson 的 `project_version()` 四段 | 插件与用户态驱动从同一棵树编出，同一个 `d3d12_version.h` 交到两边，两边回答因此一致。这个值不随每次生成驱动包变化 | `d3d12_asd_compiler_version` 与生成的 `d3d12_version.h`。限制：改动代码生成时必须同步递增 `VERSION` 的相应段；`VERSION` 不变时编译器版本不变，旧缓存值仍按命中使用。这一条由发布流程保证，代码不检查 |
| 不报 `0114` 版，只报 `0021` 与 `0118` | `0118` 的回调表与函数表取代了 `0114` 的两张，`0114` 的另外两个回调本驱动不用；调用方在两版都认识时取报出的最高版 | `d3d12_ext_features.c` 的版本表与[着色器缓存](../shader-cache/design.md) |
| 插件不进驱动包 | 插件的调用方是编译运行时与命令行工具，不是 D3D12 运行时；装进驱动包没有调用方，还会让驱动包多一份与内核无关的 DLL | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:285-288] |
| 离线传输照 mesa panfrost 的 drm-shim 与单测的假 kmod 写 | 上游在没有内核的机器上编译时用同一套办法：设备查询按真实设备的参数回答，分配落主机内存，提交不执行。照它写，PanVK 与前端不需要为编译机加分支 | 上游 `src/panfrost/drm-shim/panfrost_noop.c`；本项目的 `pan_wddm_offline.c` 与 `tests/d3d12_fake_kmod.c` |

## 推断处

- 一个插件对象一台编译设备、同一对象不并发使用：插件 DDI 没有写线程约束，编译器对象由调用方按编译任务分配，本模块按不并发使用写。代价：同一对象被两个线程同时编译时，两台编译设备会争同一份 PanVK 逻辑设备。
- 调用方先拆编译器对象、后拆插件对象：编译器对象里存着插件指针，反过来的次序会让指针失效。规范写"取回的函数据此表有效到销毁" [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:511-519]，没有写这一条，按调用方先拆下层写。
- 调用方只交从枚举得到的族下标与 ABI 版本：规范写"运行时只交从枚举得到的 ABI 版本"，族下标同理 [推断]。不符时按参数无效拒绝，不做回退。
- 调试 PDB 与性能数据两类值类型只写原因后忽略：本驱动的编译不产这两类数据，规范允许一次编译存多类值 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:1659]。
- 编译器版本不同的元数据按未命中处理：规范只写"版本信息放元数据"，没有写读的一侧怎样比较；本模块按"头、键、编译器版本三者都相同才算命中"写，与用户态驱动 `0118` 路径同一条规则。
