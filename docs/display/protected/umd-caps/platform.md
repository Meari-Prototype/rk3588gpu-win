# 限制共享访问的标志由谁执行

本文件记"共享资源只许特定进程打开"一组标志在各层的名称、原文与执行方。

## 结论

本驱动不报告内容保护能力，也不允许建认证通道。对这样的驱动，限制跨进程打开由系统执行：D3D 运行时决定把 `D3DKMT_CREATEALLOCATIONFLAGS.RestrictSharedAccess` 交给 dxgkrnl，内核驱动收不到这一位；用户态驱动不必在 `OpenResource` 里核对打开方的进程。

- 由驱动执行的那一种限制，只适用于在用户态驱动里实现了内容保护的驱动：允许打开的进程名单经驱动的认证通道配置，本驱动没有这份名单。
- 微软自己的 D3D9 用户态驱动 D3D9On12 同样不建认证通道，也不读这一位（见"参考实现"）。

## 各层的标志

| 层 | 标志 | 原文 | 执行方 |
|---|---|---|---|
| D3D11 API | `D3D11_RESOURCE_MISC_RESTRICT_SHARED_RESOURCE`（`0x2000`） | "Set this flag to indicate that the operating system restricts access to the shared surface. … The process that creates the shared resource can always open the shared resource." `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ne-d3d11-d3d11_resource_misc_flag]` | 系统。D3D10/11 DDI 的杂项标志里没有对应位（DDI 的 `0x2000` 是 `D3DWDDM1_3DDI_RESOURCE_MISC_CROSS_ADAPTER`）`[SDK: um/d3d10umddi.h:388-392]` |
| D3D11 API | `D3D11_RESOURCE_MISC_RESTRICT_SHARED_RESOURCE_DRIVER`（`0x4000`） | "Set this flag to indicate that the driver restricts access to the shared surface." `[网页: 同上]` | 实现内容保护的驱动 |
| D3D10/11 DDI | `D3D11_1DDI_RESOURCE_MISC_RESTRICT_SHARED_RESOURCE_DRIVER`（`0x1000`） | "The driver should restrict access to the shared surface. This value should be used only when a shared surface is created. The process that is creating the surface is always allowed to open the shared resource." `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ne-d3d10umddi-d3d10_ddi_resource_misc_flag]` | 同上。本驱动的 D3D10/11 前端在建资源时与其他受保护内容位一起拒绝，见[共享资源](../../../d3d-umd/resources/shared-resources/README.md) |
| D3D9 DDI | `D3DDDI_RESOURCEFLAGS.RestrictSharedAccess`（`0x80000000`）`[SDK: shared/d3dukmdt.h:1260]` | "A UINT value that specifies whether the runtime allows only specific processes access to the shared resource." `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dddi_resourceflags]` | 运行时。本驱动的 D3D9 前端不读这一位 |
| D3D9 内容保护 DDI 概述 | 同上一行的位 | "The driver should restrict shared access to this resource. The runtime can only call the driver's OpenResource function to open this resource with display devices (hDevice) within the process that created the resource or by those devices that were explicitly granted access via the authenticated channel." 该页的适用前提："If content protection is implemented in the user-mode display driver, the driver must support the following Content Protection DDI functions" `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/content-protection-ddi]` | 实现内容保护的驱动核对授权名单；本驱动不在适用范围内 |
| D3DKMT | `D3DKMT_CREATEALLOCATIONFLAGS.RestrictSharedAccess`（`0x10`）`[SDK: shared/d3dkmthk.h:1558]` | "Specifies whether to create a resource shared across all devices but with some restrictions." `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/ns-d3dkmthk-_d3dkmt_createallocationflags]` | dxgkrnl。由运行时填写：用户态驱动建分配的回调参数 `D3DDDICB_ALLOCATE` 没有标志字段 `[SDK: um/d3dumddi.h:3433-3448]` |
| 内核驱动 DDI | 无 | `DXGK_ALLOCATIONINFOFLAGS`、`DXGK_ALLOCATIONINFOFLAGS2`、`DXGK_OPENALLOCATIONFLAGS` 都没有这一位 `[SDK: shared/d3dkmddi.h:1237-1249]` `[SDK: shared/d3dkmddi.h:3750-3796]` | 内核驱动收不到 |
| D3D12 | 无 | "`RESTRICT_SHARED_RESOURCE`, and `RESTRICT_SHARED_RESOURCE_DRIVER` are all currently deprecated externally." `[参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:377]` | D3D12 DDI 没有这一位 |

## 授权名单在驱动的认证通道里

- 应用经认证通道的配置命令 `D3DAUTHENTICATEDCONFIGURE_SHAREDRESOURCE`（D3D11 为 `D3D11_AUTHENTICATED_CONFIGURE_SHARED_RESOURCE`）授予或撤销某个进程打开受限共享资源的权限："If TRUE, the specified process has access to restricted shared resources." `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ns-d3d10umddi-d3d11_1ddi_authenticated_configure_shared_resource]`
- D3D9 只有驱动实现的两种通道支持这条命令：`D3DAUTHENTICATEDCHANNEL_DRIVER_D3D9` 与 `D3DAUTHENTICATEDCHANNEL_DRIVER_SOFTWARE` `[参考: ext-src/ms-win32-medfound/desktop-src/medfound/d3dauthenticatedconfigure-sharedresource.md:33-38]`。
- 本驱动建认证通道一律失败（D3D9 与 D3D11 都是），应用无法给任何进程授权。

## 参考实现

| 实现 | 做法 | 出处 |
|---|---|---|
| D3D9On12（微软的 D3D9 用户态驱动） | `CreateAuthenticatedChannel` 返回 `E_NOTIMPL`；建资源与打开资源都不读 `RestrictSharedAccess`、`RestrictedContent` | `[参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12DDIStub.cpp:337-347]`；`src/9on12Resource.cpp` 只读 `SharedResource` 等位 |
| D3D11On12（微软的 D3D11 用户态驱动） | 不读两个限制位 | `[参考: ext-src/D3D11On12/src/resource.cpp]` |
| D3D12TranslationLayer | 把 D3D12 资源按 D3D11 打开时，`RESTRICT_SHARED_RESOURCE` 属于"可以假定"的杂项位，由 D3D11 核心层校验 | `[参考: ext-src/D3D12TranslationLayer/src/SharedResourceHelpers.cpp:310-327]` |
| DXVK 的 D3D9 | 只核对这两位必须与共享句柄同用，不做进程限制 | `[参考: ext-src/dxvk/src/d3d9/d3d9_common_texture.h:210-216]` |
| mesa 上游 d3d10umd | 不读这两位 | `[参考: ext-src/mesa-main/src/gallium/frontends/d3d10umd]` |

## 没有原文的部分

- D3D9 的 DDI 位 `RestrictSharedAccess` 对应 API 的哪一个用法（`D3DUSAGE_RESTRICT_SHARED_RESOURCE` 还是 `D3DUSAGE_RESTRICT_SHARED_RESOURCE_DRIVER`，`[SDK: shared/d3d9types.h:1656-1657]`），文档没有写 `[推断]`。
- D3D9 资源带这一位时，运行时是否转成 D3DKMT 的同名位、dxgkrnl 是否拒绝别的进程打开，文档没有写，开发板没有验证 `[推断]`。推断的依据：两层的位同名；D3D9 DDI 页写的是"runtime allows only specific processes"；D3D9On12 不处理这一位。
