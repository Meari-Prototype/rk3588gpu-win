# 根签名的参考

上级：[根签名](README.md)。布局的换算与校验规则见 [design.md](design.md)。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `pfnCalcPrivateRootSignatureSize` | D3D12 运行时 | 入：设备句柄、`D3D12DDIARG_CREATE_ROOT_SIGNATURE_0100 *`。返回私有内存的字节数；入参不合法时返回 0 | 设备句柄只作标识 |
| `pfnCreateRootSignature` | D3D12 运行时 | 入：设备句柄、`D3D12DDIARG_CREATE_ROOT_SIGNATURE_0100 *`、根签名句柄。返回 `S_OK`；校验失败返回 `E_INVALIDARG`；带静态采样器时设备没有按架构函数表或建集合的入口回 `E_FAIL`、内嵌 GPU 内存失败回 `E_OUTOFMEMORY`、集合建立失败回 `E_FAIL` | 对象就地构造在 `hRootSignature.pDrvPrivate`；带静态采样器时另建第 3 套集合与内嵌 GPU 内存 |
| `pfnDestroyRootSignature` | D3D12 运行时 | 入：设备句柄、根签名句柄。无返回值 | 带集合时先拆集合再销毁内嵌 GPU 内存，然后减存活计数；私有内存由运行时释放 |

- 三个表项在设备核心表 0109 版里的位置与原型见[函数表与未实现项的参考](../../loading/ddi-tables/reference.md)，签名取 0100 版 [SDK: um/d3d12umddi.h:13521]。
- 本驱动报告 0110 版 DDI。当运行时按 0110 版填设备核心表时，三项的原型是 0100 版。
- 求大小的函数返回 0 时运行时不分配私有内存，随后调用创建函数。创建函数用同一份规划拒绝，并在日志里写出同一处原因。

## 布局查询

| 函数 | 返回 | 用于 |
|---|---|---|
| `d3d12_root_signature_get_layout` | 版本、节点掩码、`Flags`、参数个数、静态采样器个数、推常量占用、私有内存字节数 | 一次性取布局的总量与计数 |
| `d3d12_root_signature_matches_pipeline` | 列表的根签名与管线状态记下的摘要（`struct d3d12_pipeline_root_signature`）是否相符：版本、参数个数、静态采样器个数、推常量双字数四项都相同；任一指针为空回假 | 派发、间接执行与绘制三处共用；第三个参数交出列表一侧的摘要，供原因行写取值 |
| `d3d12_root_signature_parameter` | 第 `index` 个参数的布局（类型、可见性、推常量起点与占用、类型专有字段） | 按位置绑定根参数 |
| `d3d12_root_signature_parameter_range` | 第 `param_index` 个参数的表里第 `range_index` 个范围（类型、个数、着色器寄存器、寄存器空间、`Flags`、表内起点） | 算描述符的堆内位置 |
| `d3d12_root_signature_static_sampler` | 第 `index` 个静态采样器（`D3D12DDI_STATIC_SAMPLER_0100` 的副本） | 建采样器时取过滤与寻址 |
| `d3d12_root_signature_static_sampler_set` | 第 3 套外部描述符集的不透明指针（后端 `heap_set_create` 交出的集合）。根签名没有静态采样器，或集合没有建立时返回空 | 命令列表与绑定一侧换根签名之后，把第 3 套设为这个结果重新绑定（[硬件资源表接入](../heap-tables/design.md)）；集合里的绑定 i 在集合内存的第 i × 32 字节，对应第 i 个静态采样器 |
| `d3d12_root_signature_root_descriptor_index` | 第 `index` 个参数是第几个根描述符（从 0 起）。不是根描述符时返回 false，不写序号 | 翻译库把返回值当作根描述符的 `root_constant_index` |
| `d3d12_root_signature_root_constant_word` | 第 `index` 个参数在根描述符之后的字序号。根常量取第一个字，描述符表取表偏移那个字。根描述符时返回 false，不写序号 | 翻译库把返回值直接当作描述符表的 `root_constant_index`，或根常量的 `offset_in_words` |
| `d3d12_root_signature_heap_indexing` | 两个 `D3D12_RSIG_HEAP_INDEXED_*` 位的组合；根签名为空时返回 0 | 资源映射与根参数上传据此判断着色器是否直接索引堆 |

- 下标越界、参数不是描述符表、句柄为空时，范围与参数查询返回空指针。
- 两个序号查询在输出指针为空、句柄为空、下标越界或参数类型不符时返回 false，不写输出。
- 返回的结构在根签名对象的私有内存里，不拷贝。集合指针是后端对象，不在私有内存里。限制：根签名在 `pfnDestroyRootSignature` 之前保持有效，集合指针随之失效。

## 上限与取值

| 名称 | 取值 | 含义 |
|---|---|---|
| `D3D12_RSIG_MAX_DWORDS` | 64 | 根常量、根描述符与描述符表合计的推常量双字数（256 字节） [SDK: um/d3d12.h:1063] |
| `D3D12_RSIG_MAX_PARAMETERS` | 64 | 根参数个数，每个根参数至少占 1 个双字 [SDK: um/d3d12.h:1063] |
| `D3D12_RSIG_MAX_STATIC_SAMPLERS` | 2032 | 静态采样器个数 [SDK: um/d3d12.h:1056] |
| `D3D12_RSIG_VERSION_1_0` | 0x1 | 根签名 1.0 版 |
| `D3D12_RSIG_VERSION_1_1` | 0x2 | 根签名 1.1 版 |
| `D3D12_RSIG_VERSION_1_2` | 0x3 | 根签名 1.2 版 |
| `D3D12_RSIG_APPEND` | 0xFFFFFFFF | 范围的起点紧随前一个范围；用于个数时表示无界 |
| `D3D12_RSIG_HEAP_INDEXED_VIEWS` | 0x1 | 根签名带 `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED` |
| `D3D12_RSIG_HEAP_INDEXED_SAMPLERS` | 0x2 | 根签名带 `SAMPLER_HEAP_DIRECTLY_INDEXED` |

## 日志行

关键行与错误行立即写盘；同一调用点、同一原因只写第一次，此后只计数，见[日志的参考](../../loading/logging/reference.md)。静态采样器的表外取值由编码函数写行（[采样器的参考](../../textures/samplers/reference.md)的日志行），根签名仍然建成。下面把调用点写作 `<调用点>`，取值是 `pfnCalcPrivateRootSignatureSize` 或 `pfnCreateRootSignature`。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreateRootSignature: root signature <地址> created, Version=<版本> (0x<取值>) NumParameters=<个数> NumStaticSamplers=<个数> Flags=0x<8 位> NodeMask=<掩码>, push-constant dwords=<占用>/64, private size=<字节数> bytes, heap_indexing=<none|views|samplers|views+samplers>, live=<存活数>` | 根签名已建出，写出运行时的版本号、参数数与推常量占用，以及两个直接索引标志的组合 | 本进程前 8 个写关键行，之后详细开关下写详细行（级别 `V`，文字不变），关闭时只计数；计数行 `pfnCreateRootSignature:root signature x<次数> so far, …` 与汇总给次数（`d3d12_log_first_n`，见[日志的参考](../../loading/logging/reference.md)） |
| `<调用点>: invalid argument: Flags=0x<8 位> combines LOCAL_ROOT_SIGNATURE with <标志名>, which the shader model 6.6 dynamic resources forbid on local root signatures, reject with E_INVALIDARG (0x80070057)` | 本地根签名与直接索引标志同用，拒绝 | 只写第一次，之后计数 |
| `pfnCreateRootSignature: root signature <地址> static sampler set created: set 3, <个数> samplers, <字节数> bytes, gpu 0x<地址>, cpu <指针>, set <指针>` | 静态采样器集合已建出：第 3 套，N 个采样器、N × 32 字节的内嵌 GPU 内存、GPU 地址与映射、集合句柄 | 有静态采样器时：本进程前 8 个写关键行，之后详细开关下每次都写详细行（绑定一侧换根签名时从详细日志对出根签名与集合），关闭时只计数；计数行 `pfnCreateRootSignature:static sampler set x<次数> so far, …` 与汇总给次数 |
| `pfnDestroyRootSignature: root signature <地址> static sampler set destroyed: set 3, <个数> samplers, set <指针>` | 静态采样器集合已拆（先于销毁关键行） | 有集合时，每次销毁 |
| `pfnDestroyRootSignature: root signature <地址> destroyed, Version=<版本> (0x<取值>) NumParameters=<个数>, live=<存活数>` | 根签名已销毁 | 每次销毁 |
| `pfnCalcPrivateRootSignatureSize: Version=<版本> (0x<取值>) NumParameters=<个数> NumStaticSamplers=<个数> Flags=0x<8 位>, push-constant dwords=<占用>/64, private size=<字节数> bytes` | 求大小的结论 | 详细开关打开时，每次求大小 |
| `pfnCreateRootSignature: parameter[<序号>] type=DESCRIPTOR_TABLE visibility=<可见性> push-constant offset=<起点> dwords=1 ranges=<个数> descriptors=<个数或 unbounded>` | 描述符表的布局 | 详细开关打开时，每个参数 |
| `pfnCreateRootSignature: parameter[<序号>] type=32BIT_CONSTANTS visibility=<可见性> push-constant offset=<起点> dwords=<个数> shader register=<寄存器> space=<空间> values=<个数>` | 根常量的布局 | 同上 |
| `pfnCreateRootSignature: parameter[<序号>] type=<CBV、SRV、UAV> visibility=<可见性> push-constant offset=<起点> dwords=2 shader register=<寄存器> space=<空间> flags=0x<8 位>` | 根描述符的布局 | 同上 |

## 拒绝的原因

下面每条都写出对象、字段与取值。返回 `E_INVALIDARG` 的拒绝在行末写 `reject with E_INVALIDARG (0x80070057)`，与调用点无关。例外是静态采样器集合的建立失败各行（回 `E_OUTOFMEMORY` 或 `E_FAIL`，行末写各自的返回码）与最后三行。`pfnDestroyRootSignature` 没有返回值。`pfnCalcPrivateRootSignatureSize` 的答复行写明返回 0，拒绝结果归于随后的 `pfnCreateRootSignature`。

| 日志行（原文，`<调用点>` 与取值按实际替换） | 条件 |
|---|---|
| `<调用点>: invalid argument: pArgs is NULL, reject with E_INVALIDARG (0x80070057)` | 入参为空 |
| `<调用点>: invalid argument: pArgs->Version=0x<8 位> is not 1_0 (0x1), 1_1 (0x2) or 1_2 (0x3), reject with E_INVALIDARG (0x80070057)` | 版本不是三版之一 |
| `<调用点>: invalid argument: pArgs->pRootSignature_1_2 is NULL, reject with E_INVALIDARG (0x80070057)` | 根签名指针为空 |
| `<调用点>: invalid argument: NumParameters=<个数> exceeds 64, reject with E_INVALIDARG (0x80070057)` | 根参数超过 64 个 |
| `<调用点>: invalid argument: pRootParameters is NULL but NumParameters=<个数>, reject with E_INVALIDARG (0x80070057)` | 参数个数大于 0 而数组为空 |
| `<调用点>: invalid argument: NumStaticSamplers=<个数> exceeds 2032, reject with E_INVALIDARG (0x80070057)` | 静态采样器超过 2032 个 |
| `<调用点>: invalid argument: pStaticSamplers is NULL but NumStaticSamplers=<个数>, reject with E_INVALIDARG (0x80070057)` | 采样器个数大于 0 而数组为空 |
| `<调用点>: invalid argument: parameter[<序号>] ParameterType=<取值> is not one of DESCRIPTOR_TABLE (0) .. UAV (4), reject with E_INVALIDARG (0x80070057)` | 参数类型越界 |
| `<调用点>: invalid argument: parameter[<序号>] ShaderVisibility=<取值> is not one of ALL (0) .. MESH (7), reject with E_INVALIDARG (0x80070057)` | 参数的可见性越界 |
| `<调用点>: parameter[<序号>] NumDescriptorRanges=<个数> brings the descriptor ranges to <累计>, which does not fit in UINT, return E_OUTOFMEMORY (0x8007000e)` | 累计的范围个数放不进 `UINT` |
| `<调用点>: NumParameters=<个数> with <累计> descriptor ranges in total and NumStaticSamplers=<个数>: the private memory does not fit in SIZE_T, return E_OUTOFMEMORY (0x8007000e)` | 私有内存的总字节数放不进 `SIZE_T` |
| `<调用点>: invalid argument: parameter[<序号>] pDescriptorRanges is NULL but NumDescriptorRanges=<个数>, reject with E_INVALIDARG (0x80070057)` | 范围个数大于 0 而数组为空 |
| `<调用点>: invalid argument: parameter[<序号>] range[<序号>] RangeType=<取值> is not one of SRV (0) .. SAMPLER (3), reject with E_INVALIDARG (0x80070057)` | 范围类型越界 |
| `<调用点>: invalid argument: parameter[<序号>] Num32BitValues=<取值> is not in 1..64, reject with E_INVALIDARG (0x80070057)` | 根常量的双字数越界 |
| `<调用点>: invalid argument: parameter[<序号>] type=<类型> takes <个数> dwords, the root signature reaches <合计> dwords and exceeds 64, reject with E_INVALIDARG (0x80070057)` | 推常量合计超过 64 个双字 |
| `<调用点>: invalid argument: static sampler[<序号>] ShaderVisibility=<取值> is not one of ALL (0) .. MESH (7), reject with E_INVALIDARG (0x80070057)` | 静态采样器的可见性越界 |
| `pfnCreateRootSignature: root signature <地址> cannot build the static sampler set: arch table <指针>, backend <指针>, heap_set_create <指针>, return E_FAIL (0x80004005)` | 设备没有按架构的函数表，或后端表与 `heap_set_create` 入口缺失；在建内存之前回 `E_FAIL` |
| `pfnCreateRootSignature: root signature <地址> embedded heap create failed (HRESULT 0x<8 位>), <字节数> bytes` | 内嵌 GPU 内存建立失败（核心层分配或后端导入没成），由堆模块写出 |
| `pfnCreateRootSignature: root signature <地址> embedded heap <地址> map failed (HRESULT 0x<8 位>), the embedded heap is released` | 内嵌 GPU 内存映射失败，内嵌堆已销毁，由堆模块写出 |
| `pfnCreateRootSignature: root signature <地址> embedded heap <地址> mapped <字节数> bytes (pointer <指针>), which does not fit in SIZE_T, the embedded heap is released, return E_OUTOFMEMORY (0x8007000e)` | 映射交回的指针为空或大小放不下 `SIZE_T`，由堆模块写出 |
| `pfnCreateRootSignature: root signature <地址> embedded GPU memory for <个数> static samplers is not created (HRESULT 0x<8 位>), return E_OUTOFMEMORY (0x8007000e)` | 上面三行之后由根签名写出，回 `E_OUTOFMEMORY` |
| `pfnCreateRootSignature: root signature <地址> static sampler set create failed (HRESULT 0x<8 位>): set 3, <个数> samplers, gpu 0x<地址>, cpu <指针>, the embedded GPU memory is released, return E_FAIL (0x80004005)` | 后端 `heap_set_create` 失败或没有交回集合（原始 HRESULT 在行中），回 `E_FAIL` |
| `pfnCreateRootSignature: invalid argument: hDevice is NULL, reject with E_INVALIDARG (0x80070057)` | 设备句柄为空 |
| `pfnCreateRootSignature: invalid argument: hRootSignature.pDrvPrivate is NULL, reject with E_INVALIDARG (0x80070057)` | 私有内存为空 |
| `pfnDestroyRootSignature: invalid argument: hRootSignature is NULL` | 销毁时的句柄为空 |
| `pfnDestroyRootSignature: root signature <地址> has no heap_set_destroy on device <指针>, the static sampler set <指针> is not released` | 拆集合时后端表没有 `heap_set_destroy`，集合没有释放 |
| `pfnDestroyRootSignature: root signature <地址> still holds a static sampler set or an embedded GPU memory but hDevice is NULL, they are not released` | 销毁时设备句柄为空，集合与内嵌 GPU 内存没有释放 |
| `pfnCalcPrivateRootSignatureSize: invalid arguments, return 0 as the private size; pfnCreateRootSignature rejects the same arguments with E_INVALIDARG (0x80070057)` | 求大小时入参不合法，紧随上一行的原因 |

## 只写一行、不拒绝的情形

| 日志行（原文） | 含义 |
|---|---|
| `<调用点>: unknown Flags 0x<8 位> (known 0x00000fff), continuing` | 根签名的 `Flags` 有头文件之外的位 |
| `<调用点>: parameter[<序号>] range[<序号>] has unknown Flags 0x<8 位> (known 0x0001000f), continuing` | 范围的 `Flags` 有头文件之外的位（1.1 版起核对） |
| `<调用点>: parameter[<序号>] has unknown Flags 0x<8 位> (known 0x0000000e), continuing` | 根描述符的 `Flags` 有头文件之外的位（1.1 版起核对） |
| `<调用点>: parameter[<序号>] range[<序号>] NumDescriptors=0xffffffff is an unbounded range: the descriptor count is decided by the heap offset, continuing` | 表里有范围的个数无界 |
