# 计算根参数状态

上级：[根参数（计算）](README.md)。函数与日志行见 [reference.md](reference.md)。

根签名把每个根参数排进推常量的固定位置。位置的算法见[根签名的布局](../root-signature/design.md#布局)。本模块按那个位置写入，不重新排。

推常量最多 64 个双字。根描述符占块首，每个 2 个双字。根常量紧随其后。描述符表在最后，每张表 1 个双字。描述符表的那一个双字是堆内偏移。设置时不写这个字，上传成功后才写入。

## 两份状态

全零的内存就是初始状态。`d3d12_cmd_root_reset` 把它写回去。

`struct d3d12_root_heaps` 是命令列表级的，计算与图形共用：

| 字段 | 含义 |
|---|---|
| `cbv_srv_uav` | 当前的着色器可见 CBV/SRV/UAV 堆。没有设置时为空 |
| `sampler` | 当前的着色器可见采样器堆。没有设置时为空 |
| `generation` | 两块指针里有一块换成另一块堆时加一。初值是 0 |
| `push_owner` | 推常量区的最近一次推送归属：无、计算或图形。推送成功后写成推送的绑定点，作废写成无。见[图形根参数的推常量共用](../../gfx-pipelines/gfx-root-args/design.md#推常量共用) |

`struct d3d12_root_state` 是一个绑定点一份，计算与图形各一份，同一布局。本文件写计算这一份的语义，图形一侧的入口与上传见[图形根参数](../../gfx-pipelines/gfx-root-args/design.md)：

| 字段 | 含义 |
|---|---|
| `signature` | 当前根签名。空指针表示没有根签名 |
| `push` | 64 个推常量字。根常量与根描述符写在这里 |
| `table_handle` | 每个根参数一个槽，存描述符表的原始 GPU 句柄。下标是根参数序号 |
| `uploaded_generation` | 与成功上传时的堆代数相同。初值是 0。作废时写成全 1（`UINT64_MAX`）。上传成功后写成当时的 `generation` |
| `bound_static_set` | 最近一次成功绑定时交出的第 3 套指针（根签名的静态采样器集合）。初值是空。换根签名不改它，上传成功后写成这次的第 3 套 |
| `dirty` | `D3D12_ROOT_DIRTY_PUSH` 表示推常量字有改动或被清零。`D3D12_ROOT_DIRTY_TABLES` 表示表句柄有改动或被清零。上传成功后两个标记都清掉 |

上传失败时，`uploaded_generation`、`bound_static_set` 与 `dirty` 保持调用前的值。表偏移也不写入 `push`。

本模块不加锁。一份状态只由记录这条命令列表的线程使用。

## 设堆

入口是 `d3d12_cmd_set_descriptor_heaps`。它不改根参数状态里的推常量与表句柄。

个数为 0 时不读堆列表。两块指针与代数都保持原样 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12ComputeCommandListDdi.cpp:323-325]。

个数大于 0 时，列表指针不得为空。每一项都要是已经建成的堆，类型是 CBV/SRV/UAV 或采样器，并且带着色器可见标志。任一项不满足时，这次调用不改两块指针，也不增加代数。

驱动只更新列表里出现过的类型。没有出现的类型保持调用前的指针 [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:14445-14472]。同一类型出现多次时，留下最后一项，并写一行。这一行不是拒绝，调用仍然生效。

两块指针与调用前都相同时，代数不增加。有一块换成另一块堆时，代数加一。代数已经是全 1 时不再增加，避免绕回 0。

## 设根签名

入口是 `d3d12_cmd_set_compute_root_signature`。句柄的 `pDrvPrivate` 为空表示取消根签名。

与当前是同一个对象时，推常量、表句柄与脏标记都保持原样 [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:14504-14505]。

换成另一个对象时，推常量与表句柄清零，两个脏标记都置上。堆指针、堆代数与已上传的代数不变。从有根签名换成空句柄时同样清零并标脏。

## 设描述符表

入口是 `d3d12_cmd_set_compute_root_descriptor_table`。该参数必须是描述符表。

驱动把 GPU 句柄的原值写入 `table_handle[序号]`，并置上 `D3D12_ROOT_DIRTY_TABLES`。推常量里留给这张表的那个字保持原值。堆内偏移要等上传时用当时的堆起点来除。设表与设堆的先后不改变这里保存的句柄。

句柄为 0，或最高位为 1，也按原值保存。本入口不判断句柄落在哪一块堆里。

## 设根常量

单个入口是 `d3d12_cmd_set_compute_root_32bit_constant`，一次写 1 个双字。多个入口是 `d3d12_cmd_set_compute_root_32bit_constants`。参数必须是根常量。

`DestOffsetIn32BitValues` 与个数之和不得超过该参数的 `Num32BitValues`。写入位置是该参数的推常量起点加上这个偏移。多个入口在个数大于 0 时，源指针不得为空。

个数为 0 时不读源指针，不改推常量，也不改脏标记。偏移等于 `Num32BitValues` 且个数为 0 时，这次调用合法。

写入学之后置上 `D3D12_ROOT_DIRTY_PUSH`。本模块不按 `ShaderVisibility` 丢弃根常量。像素可见的根常量，计算入口也会写入。

## 设三种根描述符

三个入口共用 `PFND3D12DDI_SET_ROOT_BUFFER_VIEW` 的参数 [SDK: um/d3d12umddi.h:1956-1959]。

| 入口 | 要求的根参数类型 |
|---|---|
| `d3d12_cmd_set_compute_root_constant_buffer_view` | CBV |
| `d3d12_cmd_set_compute_root_shader_resource_view` | SRV |
| `d3d12_cmd_set_compute_root_unordered_access_view` | UAV |

64 位地址拆成低 32 位与高 32 位，写入该参数的两个推常量字，并置上 `D3D12_ROOT_DIRTY_PUSH`。地址为 0 时两个字都写成 0，脏标记仍然置上。

类型必须与入口一致。用 CBV 入口去写 SRV 参数时，这次调用被忽略，已有的字保持原样。

## 清除、重置与作废

`d3d12_cmd_clear_root_arguments` 把推常量与表句柄清零，两个脏标记都置上。根签名、两块堆、堆代数与已上传的代数不变。

示例里的这个入口是空函数 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12ComputeCommandListDdi.cpp:528-532]。开发板上还没有这个入口的调用记录。本模块仍然清零：不清零时，清除之后上传的仍是清除前的根参数 [推断]。

`d3d12_cmd_root_reset` 把两份状态都写成全零。命令列表 `Reset` 时调用。

`d3d12_cmd_root_invalidate` 保留推常量、表句柄、根签名与两块堆。两个脏标记都置上，已上传的堆代数写成全 1，推常量归属写成无：作废之后两个绑定点的下一次上传都重新推送。换一条 PanVK 命令缓冲与内部计算着色器派发成功之后调用。正常的堆代数从 0 往上加，不取全 1。

## 上传

入口是 `d3d12_root_apply_compute`。参数是设备、两份状态，以及一条不透明的命令缓冲。派发计算前调用。阶段固定为计算（`VkShaderStageFlags` 的 `0x20`）。图形绑定点的上传入口是 `d3d12_root_apply_graphics`，阶段是全部图形阶段（`0x1F`），其余规则与本节相同，见[图形根参数的上传](../../gfx-pipelines/gfx-root-args/design.md#图形上传)。两个入口共用同一份实现；本模块不读 PanVK 的字段，绑定与推常量都走设备后端的 `cmd_bind_heap_sets` 与 `cmd_push_root`。

没有根签名时写原因，返回 `E_INVALIDARG`。设备、堆状态或根状态为空时同样返回 `E_INVALIDARG`。已有的字与脏标记保持原样。

推常量字数超过 64 时写原因，返回 `E_INVALIDARG`；需要绑定或推常量而设备后端为空，或所需的 `cmd_bind_heap_sets`、`cmd_push_root` 入口为空时写原因，返回 `E_FAIL`。字数超限的原因行写根状态地址、`push_constant_dwords` 的取值与上限 `D3D12_RSIG_MAX_DWORDS`；后端入口缺失的原因行写设备地址与 `backend` 指针。

堆代数与 `uploaded_generation` 不同，或当前根签名的静态采样器集合（`d3d12_root_signature_static_sampler_set` 的结果）与 `bound_static_set` 不是同一个指针时，一次绑定四套外部描述符集。第 0 套与第 2 套取当前的 CBV/SRV/UAV 堆，第 1 套取当前的采样器堆，第 3 套取当前根签名的静态采样器集合。没有设置的堆，以及没有静态采样器的根签名，对应的套传空指针。

`bound_static_set` 是本绑定点最近一次成功绑定时交出的第 3 套指针。换根签名不改它，因此堆不变、换成另一个带静态采样器的根签名之后，下一次上传仍会重新绑定四套。这与 vkd3d-proton 的做法一致：设根签名后，根签名带静态采样器布局时置静态采样器集合的脏位，下一次绘制或派发重绑 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6238-6241]。比较只比指针，不读集合的内容；D3D12 要求应用在命令列表执行完之前保持根签名存活，旧根签名销毁之后指针相同的情形不会出现在同一条命令列表里。着色器用到空套时，PanVK 现有的资源表检查写原因并让命令缓冲出错。这里不为缺席的堆另建空集合。

每张描述符表在这时才换算偏移。表的第一个范围是 `SAMPLER` 时用采样器堆，否则用 CBV/SRV/UAV 堆。偏移等于（GPU 句柄 − 该堆的 GPU 起点）/ 64。没有这类堆、句柄不在该堆的区间内，或句柄与起点的差不是 64 的整数倍时，偏移写成 0，上传继续。这三种情况共用一个原因，只在第一次写出整行。行里有根状态地址、参数序号、句柄、堆指针、GPU 起点与描述符个数。

当前根签名带 `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED` 而 CBV/SRV/UAV 堆没有设置时，上传写一行原因；带 `SAMPLER_HEAP_DIRECTLY_INDEXED` 而采样器堆没有设置时另写一行。对象是根状态地址、根签名地址与 `Flags` 的取值，上传继续，返回值不变，同一原因只写第一次。理由：规范只规定 `SetDescriptorHeaps` 须在设根签名之前调用，没有规定缺少堆时驱动返回错误；空套由 PanVK 现有的资源表检查让命令缓冲出错，这一行让日志能看出是哪一个根签名带标志而没有对应的堆。带标志且对应的堆已设置、以及不带标志时都不写。原因行原文见 [reference.md](reference.md)。

推常量有脏、任一表偏移与 `push` 里已有的字不同，或推常量归属不是本绑定点时，上传 `[0, push_constant_dwords)`。这一段包含根常量、根描述符与全部表偏移。推常量为 0 个双字时不调用推常量入口，绑定仍按堆代数进行，归属也不写。

成功后清掉两个脏标记，把 `uploaded_generation` 写成当前堆代数、`bound_static_set` 写成这次的第 3 套，并把推常量归属写成本绑定点。后端任一次调用失败时，返回它的 `HRESULT`。脏标记、归属、已上传的代数、`bound_static_set` 和 `push` 里的表偏移都保持调用前的值。下一次上传会重新绑定并重新推送。

代数相同、第 3 套没变、推常量不脏、表偏移也没变时，这次调用不接触后端。

## 不合法

两个状态指针有一个为空时，写原因并返回。其余不合法的情况也写原因，然后忽略这次调用，已写入的字与堆指针保持原样。

对象是根状态的地址与根参数序号。设堆时对象是堆状态的地址与列表里的下标。字段与取值写在同一行。同一原因只写第一次，之后由日志计数。

没有根签名时，设表、设根常量与设根描述符都忽略。根参数序号不小于参数个数时同样忽略。空根签名的参数个数是 0，序号 0 也越界。

这些入口都没有返回值，也不调用 `pfnSetErrorCb`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 描述符表只存原始句柄 | 堆内偏移依赖当时的堆起点。先设表或先设堆，保存的句柄相同 | 设表时立刻换算成偏移 | [推断] |
| 同一根签名再设时不改状态 | 应用会重复设置当前根签名。清零会丢掉已经写入的根常量 | 每次设置都清零推常量 | [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:14504-14505] |
| 个数为 0 的设堆不读列表 | 运行时用个数 0 表示不更换当前的堆 | 个数为 0 时清空两块堆 | [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12ComputeCommandListDdi.cpp:323-325] |
| 列表里没有的堆类型保持原指针 | 调用方可以只更换其中一类 | 每次设堆都把另一类清成空 | [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:14445-14472] |
| 清除时清零并标脏 | 示例是空函数。不清零时，清除之后上传的仍是旧值 | 与示例一样什么也不写 | [推断] |
| 不按着色器可见性过滤 | 计算入口的原型里没有可见性参数。根签名创建时已经核对过取值 | 像素可见的根常量在计算入口被忽略 | [SDK: um/d3d12umddi.h:1943-1959] |
| 坏句柄与缺堆的表偏移写成 0，上传继续 | 着色器不用这张表时，其余根参数仍然生效。三种失败是同一原因 | 整次上传返回失败 | [推断]。vkd3d-proton 对越界句柄仍继续设置偏移 [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:7752-7773] |
| 带直接索引标志而缺堆时只写原因、不拒绝 | 规范只规定置堆与设根签名的次序，没有规定驱动的返回；空套由 PanVK 的资源表检查让命令缓冲出错 | 上传返回 `E_INVALIDARG`，或静默继续 | [参考: ext-src\DirectX-Specs\d3d\HLSL_SM_6_6_DynamicResources.md:146-151] |
| 后端失败不改已上传的代数 | 命令缓冲上的绑定没有完成。下次上传按代数重新绑定 | 绑定成功后先记下代数，推常量失败时不再绑定 | [推断] |
