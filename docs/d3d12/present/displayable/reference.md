# 可显示资源的参考

上级：[可显示资源](README.md)。判定规则、建法计划与接线次序见 [design.md](design.md)。

## 纯函数

全部在 `src/panfrost/d3d12/d3d12_present_rules.h`（header-only，`static inline`），只依赖 D3D12 DDI 头与主仓库 `driver/` 的两个共享契约头，不依赖 PanVK 与 kmod，x64 档在电脑上单测。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_displayable_judge` | 堆描述、资源描述（都可为空） | `struct d3d12_displayable_verdict` | 按固定次序判定；第一个不合格的条件写进 `reason` 与 `error` |
| `d3d12_displayable_plan_with_afbc` | 堆描述、资源描述、档位、内核的 AFBC 输入（可为空） | `struct d3d12_displayable_plan` | 判定并得出布局类别、行距、最小分配大小、私有标志、分配的 `PRIMARY` 位与 `RKG_SURF_PRIV`；得出后按最小分配大小过一次 `RkgSurfValidate`。AFBC 输入不允许或为空时按线性建 |
| `d3d12_displayable_plan` | 堆描述、资源描述、档位 | 同上 | 按"内核允许 AFBC"（`d3d12_displayable_afbc_allowed`）调上一个函数；驱动的两个入口不用它 |
| `d3d12_displayable_afbc_from_qai` | 内核回答的打包值 | `struct d3d12_displayable_afbc_input` | 应答不可用时不允许并给原因串；应答可用时按两个前端共用的 `pan_wddm_afbc_app_kernel_allows` 判（下面"内核的 AFBC 回答"） |
| `d3d12_displayable_afbc_allowed` | 无 | `struct d3d12_displayable_afbc_input` | 允许，`hw_flags` 为 `AFBC_KNOWN`、`AFBC_SCANOUT`、`AFBC_OVL_KNOWN` 与 `AFBC_OVL_SCANOUT` 四位（0x3C） |
| `d3d12_displayable_mode_for` | 环境串（可为空） | `struct d3d12_displayable_mode_choice` | 四个档位名按区分大小写比较；空指针与 `primary` 同义；不认识的取值（含空串）按 `primary` 并令 `known` 为 0 |
| `d3d12_displayable_mode_name` | 档位 | `"seg2"`、`"plain"`、`"linear"`、`"primary"` | 日志行与计划的 `mode` 用它 |
| `d3d12_displayable_format_ok` | DXGI 格式数值 | 收下 1，拒绝 0 | 六个可显示格式 |
| `d3d12_displayable_format_afbc_ok` | DXGI 格式数值 | 能按 AFBC 建回 1 | 可显示格式且内核的 `RkgSurfAfbcFormatOk` 认（`surfdesc.h`）：六个格式中除 `R16G16B16A16_FLOAT` |
| `d3d12_displayable_scannable` | 格式与布局类别 | 能交给扫描回 1 | 五个 32 位格式线性即可；`R10G10B10A2_UNORM` 只有 AFBC 才算；`R16G16B16A16_FLOAT` 两种都不算 |
| `d3d12_displayable_linear_pitch` | 宽、每像素字节数 | 256 字节对齐的行距 | 每像素字节数取自 `RkgSurfDxgiToD3dddi` |
| `d3d12_displayable_priv_flags` | 格式、布局类别、档位 | `RKG_ALLOC_PRIV_F_*` 的位 | `plain` 档恒 0；不能扫描的格式与布局 0；其余 0x21 |
| `d3d12_displayable_bind_flags` | 资源标志 | D3D10 DDI 的绑定位 | 着色器资源位与 `PRESENT` 位恒置，`RENDER_TARGET` 加渲染目标位，`UNORDERED_ACCESS` 加 UAV 位 |

## 结构字段

### 判定与拒绝

`struct d3d12_displayable_verdict`：

| 字段 | 内容 |
|---|---|
| `displayable` | 收下 1，拒绝 0 |
| `reason` | `enum d3d12_displayable_reject` 的一个取值 |
| `error.field` | 第一个不合格的字段名（英文），收下时为空 |
| `error.value` | 该字段的原值 |
| `error.reason` | 原因短语（英文），收下时为空 |
| `error.hr` | 调用方返回的 HRESULT；判定一律 `E_INVALIDARG` |

### 计划

`struct d3d12_displayable_plan` 的字段：

| 字段 | 内容 |
|---|---|
| `displayable`、`reason`、`error` | 判定结果；判定不过时其余字段为 0 |
| `mode` | 开关档位 |
| `afbc_input` | 计算计划时的内核 AFBC 输入（`allowed`、`kernel_read`、`hw_flags`、`why`），日志行据此写布局的来源 |
| `layout` | `D3D12_DISPLAYABLE_LAYOUT_AFBC` 或 `D3D12_DISPLAYABLE_LAYOUT_LINEAR` |
| `width`、`height`、`format` | 资源描述的宽高与格式原值 |
| `pitch` | 行距：线性是 256 字节对齐的（宽 × 每像素字节），AFBC 是 ⌈宽 ÷ 16⌉ × 64 |
| `size` | 最小分配大小：线性是行距 × 高，AFBC 是 `RkgSurfAfbcSize` 的总长 |
| `priv_flags` | 叠加进 `RKG_ALLOC_PRIV2.Base.Flags` 的位 |
| `allocation_primary`、`vidpn_source_id` | 是否置分配的 `PRIMARY` 位，以及 `VidPnSourceId` 的取值 |
| `surface` | 资源级私有数据 `RKG_SURF_PRIV` 的全部字段（见 [design.md](design.md) 的"资源级私有数据"） |

### 内核的 AFBC 回答

适配器在 `OpenAdapter12` 里经 `pfnQueryAdapterInfoCb` 读一次适配器私有信息的 VERSION 应答（20 字节应答头加 168 字节载荷），把其中的 AFBC 报告打包成一个按进程记的值，`d3d12_adapter_afbc_qai`（`d3d12_adapter.h`）读出。打包格式与 D3D 用户态驱动的 `d3d10umd_adapter_afbc_qai` 相同：

| 位 | 内容 |
|---|---|
| 40 | 应答可用：回调成功且应答头魔数是 `QKGR`（0x514B4752） |
| 39..32 | 应答头的 `PayloadSize`（D3D12 按 168 字节载荷查询，内核回 168；旧内核回 152） |
| 31..0 | 硬件事实的 `hw.flags`（`PayloadSize` 不足 168 时为 0）：0x1 `VALID`、0x2 `LUID`、0x4 `AFBC_KNOWN`、0x8 `AFBC_SCANOUT`、0x10 `AFBC_OVL_KNOWN`、0x20 `AFBC_OVL_SCANOUT`；有 `AFBC_OVL_KNOWN` 没有 `AFBC_OVL_SCANOUT` 时 bit 7..6 是第一个不满足的口号、bit 11..8 是它的第一层叠加窗口编号（主仓库 `driver/rk3588gpu_uapi.h` 的 `RKGPU_ADAPTER_HW_F_*`） |

`struct d3d12_displayable_afbc_input`：

| 字段 | 内容 |
|---|---|
| `allowed` | 1：可显示资源可以按 AFBC 建；0：按线性建 |
| `kernel_read` | 打包值的位 40 |
| `hw_flags` | 打包值的位 31..0 |
| `why` | 不允许时的原因串（英文）；允许时为空 |

| 输入 | `allowed` | `why` |
|---|---|---|
| 位 40 为 0（没人打开过适配器、回调失败或魔数不对） | 0 | `the kernel AFBC report was not read (no usable 'QKGR' answer to the adapter private info query), displayable resources are created linear` |
| `PayloadSize` 小于 168，或 `hw.flags` 没有 `AFBC_KNOWN` | 1 | 空（旧内核没有报告这一项） |
| 有 `AFBC_KNOWN`、没有 `AFBC_SCANOUT` | 0 | `kernel: a port's desktop window is not a cluster window` |
| `AFBC_KNOWN` 与 `AFBC_SCANOUT` 都有，没有 `AFBC_OVL_KNOWN` | 1 | 空（旧内核没有报告叠加窗口一项） |
| 前两位都有，有 `AFBC_OVL_KNOWN`、没有 `AFBC_OVL_SCANOUT` | 0 | `kernel: port <n> overlay window <名字> is not a cluster window`（口号与窗口名取自 bit 7..6 与 bit 11..8；表外编号写 `unknown`） |
| 前两位与 `AFBC_OVL_KNOWN`、`AFBC_OVL_SCANOUT` 都有 | 1 | 空 |

第二至六行是两个前端共用的 `pan_wddm_afbc_app_kernel_allows`（mesa 的 `src/panfrost/win32_umd_common/pan_wddm_display.h`），D3D 用户态驱动的 `AfbcDisplayableWanted`（应用的可显示缓冲与 dwm 的交换链缓冲）在环境变量开时调同一个函数；第二至四行同时是 dwm 主表面所用的 `pan_wddm_afbc_primary_kernel_allows`。第一行是 D3D12 自己的取法：D3D 用户态驱动在应答不可用时按 AFBC 建，D3D12 按线性建。

`d3d12_displayable_current_afbc`（`d3d12_displayable.h`）取打包值并计算这份输入；建立与分配信息两个入口各取一次。单测用 `d3d12_displayable_set_test_afbc_qai` 覆盖打包值。

### 分配附加项

建堆的第二步收 `struct d3d12_heap_alloc_extras`（定义在 `src/panfrost/d3d12/d3d12_heap_rules.h`），由计划填出：`resource_private_data` 指向 `plan.surface`、`resource_private_data_size` 是它的大小、`priv_flags` 取 `plan.priv_flags`、`allocation_primary` 取 `plan.allocation_primary`、`vidpn_source_id` 取 `plan.vidpn_source_id`、`min_size` 取后端查询大小与 `plan.size` 的大者。字段的作用与分配大小的算法见[堆的参考](../../memory/heaps/reference.md)的"分配附加项与两步建法"。

### 格式与位

| 名称 | 值 |
|---|---|
| `R16G16B16A16_FLOAT`、`R10G10B10A2_UNORM`、`R8G8B8A8_UNORM`、`R8G8B8A8_UNORM_SRGB`、`B8G8R8A8_UNORM`、`B8G8R8A8_UNORM_SRGB` | 10、24、28、29、87、91 |
| 线性行距对齐 `PAN_WDDM_DISPLAY_PITCH_ALIGN`（`src/panfrost/win32_umd_common/pan_wddm_display.h`，与 D3D 用户态驱动的共享资源同一个常量） | 256 |
| 绑定位 `SHADER_RESOURCE`、`RENDER_TARGET`、`PRESENT`、`UNORDERED_ACCESS` | 0x8、0x20、0x80、0x100 |
| 杂项位 `SHARED`、`DISPLAYABLE_SURFACE` | 0x2、0x20000 |
| 分配私有标志 `F_DISPLAYABLE`、`F_NO_CPU_VISIBLE` | 0x20、0x1 |
| AFBC 修饰符 `RKG_SURF_MOD_AFBC` | `0x0800000000000051` |

## 入口

实现在 `src/panfrost/d3d12/d3d12_displayable.c`，接线代码成块放这个文件，共享的纹理与资源文件只加一次调用。

| 函数 | 行为 |
|---|---|
| `d3d12_displayable_current_mode` | 读环境变量 `RK_D3D12_DISPLAYABLE`（最长 31 字节，更长的取值按未设置），按纯函数解析；取值不认识时写一行原因，第一次用到档位时写一行来源 |
| `d3d12_displayable_set_test_mode` | 单测用的档位覆盖，传入非空串按它解析、传 `NULL` 恢复读环境变量；驱动代码不使用 |
| `d3d12_displayable_create_committed` | `PRIMARY` 堆的提交资源入口：判定、查询、建分配、建图像、核对、记计划与写日志（[design.md](design.md) 的"接线"） |
| `d3d12_displayable_image_params` | 计划到建图像参数的换算：按布局类别取两个可显示掩码之一，`SampleDesc.Count` 为 0 时填 1，线性路线填 `row_pitch` |
| `d3d12_displayable_verify_image` | 建成后核对子资源 0 的行距与 AFBC 头部；不符回 `E_FAIL` |
| `d3d12_displayable_log_resource` | 写一行 `displayable resource:` |
| `d3d12_displayable_check_allocation_info` | `pfnCheckResourceAllocationInfo` 的可显示分支：优化标志带 `PRIMARY` 且描述可显示时按计划回答大小与对齐并回 1；这一位不在时回 0 不动作，在而描述不可显示、后端缺席或查询回答不可用时写原因并回 0（下一节"分配信息"） |

纹理一侧的查询是 `d3d12_texture_displayable_plan`（`src/panfrost/d3d12/d3d12_texture.h`）：这张纹理是可显示资源时回计划，其余情况回 `NULL`。

## 分配信息

两个分配信息入口都按计划回答，回答与建成资源时相同。运行时在建堆之前用它们算堆的 `ByteSize`，因此回答的大小必须放得下建立入口实际建的分配。

| 入口 | 条件 | 回答 |
|---|---|---|
| `pfnCheckResourceAllocationInfo` | `D3D12DDI_RESOURCE_OPTIMIZATION_FLAG_PRIMARY` 位置位且描述可显示 | 按计划的布局类别查询一次可显示掩码的图像；`ResourceDataSize` 取查询大小与 `plan.size` 的大者按对齐向上取整，`ResourceDataAlignment` 是按 `AlignmentRestriction` 计算的放置对齐，`Layout` 线性写 `ROW_MAJOR`、AFBC 写描述的布局 |
| `pfnCheckResourceAllocationInfo` | 没有这一位 | 按布局规则回答，与加入可显示资源之前逐字节相同 |
| `pfnCheckResourceAllocationInfo` | 这一位在而描述不可显示、后端缺席、查询回答不可用、后端交回的对齐更大或大小越过 32 位字段 | 写一行原因，回答按布局规则给出（同上一条） |
| `pfnCheckExistingResourceAllocationInfo` | 资源是可显示资源 | 按建立时记下的值：对齐是 `resource->texture.allocation_alignment`，大小是资源大小与 `plan.size` 的大者按这个对齐向上取整 |

- 分配信息入口的入参里没有堆描述：`PRIMARY` 优化标志说明这条分配为交换链缓冲而建，与建堆时的 `D3D12DDI_HEAP_FLAG_PRIMARY` 是同一件事，判定因此按带这一位的堆描述做，与 `pfnCreateHeapAndResource` 逐条相同（包括"缓冲不能作交换链缓冲""多 mip"这些拒绝）。
- 对齐与建立入口同一套规则（`d3d12_layout_rules_alignment`）：带渲染目标或深度模板的纹理取 64 KiB，不带的小资源可以取 4 KiB。后端交回的对齐更大时不按计划回答，建立入口也会按同一条原因拒绝。
- 计划的最小分配大小可能大于后端查询大小（内核按 `RkgSurfAfbcSize` 要求的总长，加头长按 128 字节对齐的偏移），因此两边都取大者：开发板实测的 256×256 `B8G8R8A8_UNORM` 描述查询回答 `size=327680`、`alignment=65536`，计划的最小分配大小是 266240，回答仍是 327680。
- 描述不可显示时写的原因与建立入口同一条：对象是资源描述的字段与取值，句末说明分配信息按布局规则给出、资源无法创建。同一原因只写第一次。

## 拒绝的字段与原因

判定按固定次序，一条描述只有第一个不合格的条件被写出。

| 次序 | `field` | 原因短语（`reason`） | 返回码 |
|---|---|---|---|
| 1 | `pHeapDesc` | `the heap description is NULL` | `E_INVALIDARG` |
| 2 | `Flags` | `has no D3D12DDI_HEAP_FLAG_PRIMARY` | `E_INVALIDARG` |
| 3 | `pResourceDesc` | `a PRIMARY heap is created without a resource description` | `E_INVALIDARG` |
| 4 | `ResourceType` | `is D3D12DDI_RT_BUFFER, a buffer cannot be a swap chain buffer` | `E_INVALIDARG` |
| 5 | `ResourceType` | `is not D3D12DDI_RT_TEXTURE2D` | `E_INVALIDARG` |
| 6 | `Width`、`Height` | `is zero or above 16384` | `E_INVALIDARG` |
| 7 | `MipLevels` | `is not 1` | `E_INVALIDARG` |
| 8 | `DepthOrArraySize` | `is not 1` | `E_INVALIDARG` |
| 9 | `SampleDesc.Count` | `is not 1` | `E_INVALIDARG` |
| 10 | `Layout` | `is not D3D12DDI_TL_UNDEFINED or D3D12DDI_TL_ROW_MAJOR` | `E_INVALIDARG` |
| 11 | `Format` | `is not one of the four flip model swap chain formats or an _SRGB view of them` | `E_INVALIDARG` |
| 12 | `surface` | `the surface description does not pass RkgSurfValidate`，后面接它的原因串 | `E_INVALIDARG` |

第 12 条在计划得出之后核：原值是计划的最小分配大小，原因串取自 `RkgSurfValidate`。

## 日志行

每个拒绝写出对象、字段与取值；同一原因只写第一次，之后只计数。

| 触发 | 日志行的关键内容 |
|---|---|
| 档位来源 | `displayable switch: RK_D3D12_DISPLAYABLE is <取值或 unset (primary)>, the mode <档位> is used for the build of swap chain buffers and changes how they are built only` |
| 档位取值不认识 | `displayable switch: RK_D3D12_DISPLAYABLE="<取值>": unknown value, use primary (accepted: primary, seg2, plain, linear)` |
| 内核允许 AFBC（答案变化时写） | `displayable afbc: allowed (kernel <answered 或 not read>, hw flags 0x<x>): eligible swap chain buffers are created as AFBC` |
| 内核不允许 AFBC 或读不到回答（答案变化时写） | `displayable afbc: not allowed (packed kernel answer 0x<打包值>, hw flags 0x<x>: <原因>): swap chain buffers are created linear, R10G10B10A2_UNORM buffers are not scannable` |
| 判定拒绝 | `pfnCreateHeapAndResource: displayable resource rejected: <字段>=<原值> (<原因短语>); heap=<对象>, ResourceType=<n>, <宽>x<高>, format <n>, MipLevels=<n>, DepthOrArraySize=<n>, SampleDesc.Count=<n>, Layout=<n>, resource flags=0x<x>, mode=<档位>, return 0x80070057` |
| 入参为空 | `pfnCreateHeapAndResource: displayable resource invalid argument: device=<指针>, heap=<指针>, resource desc=<指针>, resource=<指针>, return E_INVALIDARG (0x80070057)` |
| 后端缺席 | `pfnCreateHeapAndResource: displayable resource this build has no image query, create, subresource or destroy backend, heap=<对象>, format <n>, <宽>x<高> is not created, return E_FAIL (0x80004005)` |
| 后端查询失败 | `pfnCreateHeapAndResource: displayable resource querying the backend failed before the allocation was made: heap=<对象>, format <n>, <宽>x<高>, layout <afbc 或 linear>, pitch=<n>, HRESULT 0x<x>, return 0x<x>` |
| 查询回答不可用 | `pfnCreateHeapAndResource: displayable resource the backend returned size=<llu>, planes=<n>, layout=0x<x> for format <n>, <宽>x<高>, the plan asks the layout 0x<x> and a non-zero size, no allocation was made, return E_FAIL (0x80004005)` |
| 子资源查询失败 | `pfnCreateHeapAndResource: displayable resource querying the layout of image <图像> failed (HRESULT 0x<x>), the image is destroyed and the resource is not created, return 0x<x>` |
| 线性路线有 AFBC 头部 | `pfnCreateHeapAndResource: displayable resource the image <图像> of format <n>, <宽>x<高> has an AFBC header (offset=<llu>, size=<llu>) but the plan asks the linear layout: the image is destroyed and the resource is not created, return E_FAIL (0x80004005)` |
| AFBC 头部不小于子资源 | `pfnCreateHeapAndResource: displayable resource the image <图像> of format <n>, <宽>x<高> has an AFBC header of <llu> bytes in a subresource of <llu> bytes: the image is destroyed and the resource is not created, return E_FAIL (0x80004005)` |
| 行距不符 | `pfnCreateHeapAndResource: displayable resource the image <图像> of format <n>, <宽>x<高> has row pitch <llu>, the plan asks <n> for the <afbc 或 linear> layout: the image is destroyed and the resource is not created, return E_FAIL (0x80004005)` |
| 建成 | `displayable resource: <资源> <宽>x<高> format <n>, layout <afbc 或 linear> (afbc source: mode <档位>, kernel <allows AFBC、forbids AFBC 或 not read>, hw flags 0x<x>[: <原因>])[ (UNORDERED_ACCESS: a storage image has no AFBC)], pitch=<n>, size=<llu>, priv flags=0x<x>, allocation PRIMARY=<yes 或 no> VidPnSourceId=<n>, hAllocation=0x<x>, mode=<档位>, direct flip=<类别>`，写在纹理建成行之后；`direct flip` 是[直接翻转](../direct-flip/design.md)的候选结论，不合格时括号里写出第一项不合格的条件 |
| 分配信息按计划回答 | `pfnCheckResourceAllocationInfo: displayable texture format <n>, <宽>x<高>, layout <afbc 或 linear>, pitch=<n>, optimization flags=0x<x>, AlignmentRestriction=<n> -> size=<llu>, alignment=<n>, layout=<n>, mode=<档位>`，详细开关下写 |
| 分配信息拒绝 | `pfnCheckResourceAllocationInfo: displayable resource rejected: <字段>=<原值> (<原因短语>); ResourceType=<n>, <宽>x<高>, format <n>, MipLevels=<n>, DepthOrArraySize=<n>, SampleDesc.Count=<n>, Layout=<n>, resource flags=0x<x>, optimization flags=0x<x>, mode=<档位>: the allocation info is answered by the placement rules, the resource is not created (return 0x80070057)` |
| 分配信息不能按计划回答 | 以 `the allocation info is answered by the placement rules` 结尾的四行：后端缺席（`displayable resource this build has no image query backend: format <n>, <宽>x<高>, optimization flags=0x<x>`）、查询失败或回答不可用（`the backend answered HRESULT 0x<x>, size=<llu>, planes=<n>, layout=0x<x> for format <n>, <宽>x<高>, the plan asks the layout 0x<x> and a non-zero size`）、后端对齐更大（`format <n>, <宽>x<高>: image alignment=<llu> is larger than the placement alignment=<n>`）、大小越过 32 位字段（`<字段>=<原值> (<原因短语>), format <n>, <宽>x<高>, alignment=<n>`） |

堆一侧另有四行与可显示资源有关：`PRIMARY` 堆等资源描述的详细行、第二步的两个拒绝行与只建堆的 `PRIMARY` 堆拆除行（[堆的参考](../../memory/heaps/reference.md) 的"日志行"）。

## 四个档位

档位只改建法，不改判定与格式表。环境变量 `RK_D3D12_DISPLAYABLE` 取四个值之一，未设置与取值不认识都按 `primary`。表中"AFBC"一格在内核不允许 AFBC 主表面时同样按线性建（上面"内核的 AFBC 回答"）。

| 档位 | 布局类别 | 五个 32 位格式的私有标志 | 分配的 `PRIMARY` 位 | 用途 |
|---|---|---|---|---|
| `primary`（缺省） | AFBC，`R16G16B16A16_FLOAT` 线性 | 0x21（`R16G16B16A16_FLOAT` 为 0x1） | 置位，`VidPnSourceId` 写 0 | 缺省建法：分配放光圈段、由显示控制器扫描，dwm 能固定它作直接翻转与叠加平面 |
| `seg2` | 同 `primary` | 同 `primary` | 不置 | 对照：只差分配的 `PRIMARY` 位 |
| `plain` | 同 `primary` | 0（`Base.Flags` 只剩按 CPU 页属性写的 `NO_CPU_VISIBLE`） | 不置 | 对照：分配按普通共享建，内核不把它当可显示候选 |
| `linear` | 一律线性 | 0x21；`R10G10B10A2_UNORM` 按线性建时与 `R16G16B16A16_FLOAT` 都为 0x1（只剩按 CPU 页属性写的 `NO_CPU_VISIBLE`） | 不置 | 对照：AFBC 与线性的画面对照 |
