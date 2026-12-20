# 资源与上传的对外接口

本文件写资源与上传的 DDI 入口、映射的入参、日志行与开关。路线与设计见 [design.md](design.md)。

## 入口

十个入口都登记在 `Device.cpp` 的设备函数表里。

| DDI | 做什么 | 失败时怎么报 |
|---|---|---|
| `pfnCalcPrivateResourceSize` | 返回 `sizeof(Resource)` | — |
| `pfnCreateResource` | 建缓冲或纹理，写入初始数据。2.0 起的表用 `CreateResource11Wddm2_0`，多读一项 `TextureLayout` | `pfnSetErrorCb` 报 `E_OUTOFMEMORY` |
| `pfnDestroyResource` | 去映射、摘视图、放资源；销毁时写一行拷贝原因总数 | — |
| `pfnResourceMap` | 映射一个子资源，返回指针与行距 | `pfnSetErrorCb` 报设备移除、`E_FAIL` 或"还在画" |
| `pfnResourceUnmap` | 去映射 | — |
| `pfnResourceIsStagingBusy` | 返回资源是否还被 GPU 用 | — |
| `pfnResourceCopy` | 整资源拷贝：满足条件经 GPU blit，否则经 CPU | — |
| `pfnResourceCopyRegion` | 子资源区域拷贝：路线同上 | — |
| `pfnResourceResolveSubresource` | 多重采样解析 | 不报错，跳过并记一行 |
| `pfnResourceUpdateSubresourceUP` | 从系统内存写入子资源 | 不报错，只记日志，内容不更新 |

`pfnResourceReadAfterWriteHazard` 是空函数。

## 映射的入参

| 参数 | 用法 |
|---|---|
| `SubResource` | 按 `SubResource % MipLevels` 拆成级，`SubResource / MipLevels` 拆成层 |
| `DDIMap` | 决定 `PIPE_MAP_*`，见 [design.md 的 D3D-RES-UPLD-MAP](design.md#D3D-RES-UPLD-MAP%20映射与去映射) |
| `Flags` | 只有 `D3D10_DDI_MAP_FLAG_DONOTWAIT` 一位有用 `[SDK: um/d3d10umddi.h:418-421]` |
| 出参 `pData` | 映射到的指针，按子资源起点算 |
| 出参 `RowPitch`、`DepthPitch` | 取自 `pipe_transfer` 的 `stride` 与 `layer_stride` |

## 日志行

都是英文，行首就是函数名，不带前缀（`Debug.cpp`）。同一个原因只写第一次，之后只计数。

| 日志行（原文） | 含义 | 限频 |
|---|---|---|
| `CreateResource present/primary #%u: %s %ux%ux%d MiscFlags=0x%x BindFlags=0x%x MipLevels=%u ArraySize=%u samples=%u pPrimaryDesc=%p` | 建的是带 `pPrimaryDesc` 或 `BIND_PRESENT` 的资源 | 前 3 条，之后每 1024 条 |
| `CreateResource #%u: unmapped format %s (%u), rejected: hResource=%p dim=%u bind=0x%x usage=%u` | 格式翻不成 pipe 格式（含四种视频格式没有经视频分流时），建资源被拒 | 前 8 条，之后每 256 条 |
| `CreateResource #%u: screen->is_format_supported rejected hResource=%p target=%u format=%s (DXGI %u) samples=%u bind=0x%x (DDI BindFlags=0x%x) usage=%u` | 屏答这个格式在该目标、采样数与绑定下不能建纹理 | 同上 |
| `CreateResource #%u: initial data for subresource %u of %u could not be written, resource rejected: hResource=%p format=%s target=%u shared=%d cpu_invisible=%d` | 初始数据映射失败，建资源失败并回滚 | 同上 |
| `CreateResource #%u: out of memory for %u mapping records, rejected: hResource=%p` | 映射记录分配失败，建资源失败并回滚 | 同上 |
| `CreateResource #%u: multisampled %s %ux%u array=%u samples=%u quality=0x%x BindFlags=0x%x` | 建多重采样资源；要中心样式时行尾加说明 | 同上 |
| `CreateResource #%u: shared/primary falls back to device alloc: hResource=%p dim=%u mip=%u array=%u samples=%u MiscFlags=0x%x BindFlags=0x%x sw=%d alloc=%d free=%d` | 本该采用共享路线但条件不满足，退回设备分配 | 同上 |
| `CreateResource #%u: resource_create failed, rejected: hResource=%p target=%u format=%s %ux%ux%u mips=%u array=%u samples=%u bind=0x%x usage=%u linear=%d` | 屏拒绝建资源 | 同上 |
| `CopyEntry #%u: %s dst=%p alloc=0x%x sub=%u at=(%d,%d,%d) … \| src=%p alloc=0x%x sub=%u box=%s …` | 拷贝入口：两边的句柄、分配、子资源与区域 | 同上 |
| `OpenResource #%u: opened %ux%u pitch %u hAllocation=0x%x hRTResource=%p cpu_invisible=%d` | 打开共享资源成功；`cpu_invisible=1` 表示创建方的私有标志带 `F_NO_CPU_VISIBLE` | 前 8 条，之后每 256 条 |
| `ResourceMap #%u: DONOTWAIT and the resource is still in use (%s), reporting DXGI_DDI_ERR_WASSTILLDRAWING` | 不阻塞映射遇到还在用的资源。括号里是拒绝发生的层 | 前 3 条，之后每 1024 条 |
| `%s #%u: map failed; device %s; reporting %s` | 映射失败。`%s` 是调用点：`CreateResource initial data`、`ResourceMap`、`ResourceUpdateSubResourceUP` | 每次，DONOTWAIT 且设备没丢时除外 |
| `%s #%u: unsupported ResolveFormat %s, skipped` | 解析的格式翻不出 pipe 格式，跳过 | 前 8 条，之后每 256 条 |
| `%s #%u: resource without a pipe resource, skipped: hDst=%p (pipe %p) hSrc=%p (pipe %p) DstSubResource=%u SrcSubResource=%u ResolveFormat=%u` | 解析的一边没有 pipe 资源，跳过 | 同上 |

- 限频有两种口径。`d3d10umd_log_slot`：前 3 条全打，之后详细模式每 60 条、缺省每 1024 条。`SharedLogSlot`（`Resource.cpp`）：前 8 条，之后每 256 条，不分详细模式。
- 详细模式（`RK_UMD_VERBOSE=1` 或开关文件）下，建共享资源与主表面时另有一段逐字段的诊断行。

## 开关

本模块没有开关：CopyResource 与 CopySubresourceRegion 只调驱动的 `resource_copy_region`，前端不选路。

日志文件的位置、大小上限与详细开关不在这里写，口径在 `src/gallium/frontends/d3d10umd/Debug.cpp` 的文件头。
