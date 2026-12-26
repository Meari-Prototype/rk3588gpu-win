---
id: KMD-SCH-CTX
title: 上下文与任务组
paths:
  - driver/ddi_ctx.c
  - driver/group.c
  - driver/render.h
  - driver/rk3588gpu_wddm.h
---
# 上下文与任务组

普通上下文对应一个任务组（`RKG_GROUP`），是固件调度的单位。系统上下文和空（GDI）上下文只建簿记，不建组。本模块把 dxgkrnl 的 `CreateContext` / `DestroyContext` 映射到这两类对象，并管理组的创建、终止和释放（`driver/ddi_ctx.c` 的 `RkgDxgkCreateContext`、`RkgDxgkDestroyContext`，`driver/group.c` 的 `RkgGroupCreateWddmEx`、`RkgGroupDestroyWddm`）。

## 职责

- 识别三类上下文：`Flags.SystemContext` 的系统上下文、无私有数据的 `Flags.GdiContext` 空上下文，其余为普通上下文（`RkgDxgkCreateContext`）。
- 普通上下文：校验 D3D 用户态驱动的私有数据 `RKG_CTX_PRIV`，在进程地址空间建组和内核缓冲，回填 `ContextInfo`（`RkgCreateUserContext`、`RkgGroupCreateWddmEx`）。
- 系统上下文：只建 `RKG_CONTEXT` 簿记，不占 CSG 槽，不建队列（`RkgDxgkCreateContext` 的系统上下文分支）。
- 空上下文：只建 `RKG_CONTEXT` 簿记，提交由[完成上报与栅栏](../fences/README.md)按序完成（`RkgCreateNullContext`）。
- 组的生命周期：建簿记、终止后处理、引用归零后释放内核缓冲；绑槽与换出见[槽位调度与优先级](../slot-scheduling/README.md)（`RkgGroupFree`、`RkgGroupKillLocked`）。
- 设备销毁时把仍挂在上下文链上的普通上下文和空上下文一并销毁（`RkgDxgkDestroyDevice`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 上下文与组的建立 | `KMD-SCH-CTX-LIFE` | 三类上下文的分流与校验，普通上下文建组与内核缓冲，`ContextInfo` 回填 | `driver/ddi_ctx.c` 的 `RkgDxgkCreateContext`、`RkgCreateUserContext`、`RkgCreateNullContext`；`driver/group.c` 的 `RkgGroupCheckParams`、`RkgGroupBuild`、`RkgGroupCreateWddmEx` |
| 销毁与故障收尾 | `KMD-SCH-CTX-FREE` | 上下文销毁、组终止后的作业带错完成、引用归零后的释放、页错误与复位时的杀组 | `driver/ddi_ctx.c` 的 `RkgDxgkDestroyContext`、`RkgDxgkDestroyDevice`、`RkgContextDestroy`；`driver/group.c` 的 `RkgGroupDestroyWddm`、`RkgGroupFree`、`RkgGroupKillLocked`、`RkgGroupKillVm`、页错误的处置入口 `RkgSchedHandleMmuFaults`（原型在 `driver/vmfault.h`）、`RkgSchedPreReset`、`RkgSchedTerminateVictimsLocked` |

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 命令环写入、作业指令和门铃寄存器 | [命令环与门铃](../rings/README.md) |
| fence 退役、`DMA_COMPLETED` 上报 | [完成上报与栅栏](../fences/README.md) |
| 8 个 CSG 槽的换入换出、时间片和 dwm 优先级 | [槽位调度与优先级](../slot-scheduling/README.md) |
| 抢占请求的挂起与恢复 | [抢占](../preemption/README.md) |
| 页错误的解码与 `DMA_PAGE_FAULTED` 上报 | [页错误处理](../../recovery/page-faults/README.md) |
| TDR 的复位与重启 DDI | [TDR 复位与重启](../../recovery/tdr/README.md) |
| 进程 GPU 地址空间和内核对象预留区 | [进程地址空间](../../memory/process-vm/README.md) |
| 组的命令环、同步对象、挂起缓冲的分配细节 | [内核缓冲与 tiler 堆](../../memory/kernel-buffers/README.md) |
| 上下文私有数据格式的对外说明 | [上下文与提交私有数据](../../uapi/submit-private-data/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi_ctx.c` | 设备簿记（`RKG_DEVICE`、管理员位、`CtxList`）；三类上下文 DDI；`ContextInfo` 常量；WDDM 组数护栏；映像名优先级映射 |
| `driver/group.c` | 组对象与引用、绑槽与解绑、START/TERMINATE、终止后处理、WDDM 组的建毁、调度线程的绑槽步、页错误的处置次序与杀组（`RkgSchedHandleMmuFaults`）、复位前杀组 |
| `driver/render.h` | `RKG_DEVICE`、`RKG_CONTEXT`、`RKG_GROUP` 与组状态 |
| `driver/rk3588gpu_wddm.h` | 上下文私有数据 `RKG_CTX_PRIV` 与优先级常量 |

## 依赖

- 依赖[进程地址空间](../../memory/process-vm/README.md)：上下文经 `hKmdProcess` 找到 `RKG_PROCESS` 和它的 `RKG_VM`。
- 组的命令环、同步对象、接口页、挂起缓冲由[内核缓冲与 tiler 堆](../../memory/kernel-buffers/README.md)分配。
- 依赖[固件与 MCU](../../firmware/README.md)：组绑槽时的 START、RESUME、TERMINATE 和 100 ms ack。
- 被[槽位调度与优先级](../slot-scheduling/README.md)调用：调度线程在新组有作业且绑槽条件成立时绑槽。
- 被[渲染类 Escape](../../uapi/render-escapes/README.md)调用：`hContext` 换到 `RKG_CONTEXT.Group` 后查组状态。

## 本目录的文件

- [design.md](design.md)：对象与所有权、三类上下文的建立、组状态与绑槽、销毁与故障、锁与设计选择。
- [reference.md](reference.md)：DDI 契约、`RKG_CTX_PRIV`、`ContextInfo` 回填、日志与计数。
- [platform.md](platform.md)：dxgkrnl 的上下文规则、本模块的组与队列限制；组接口的硬件规则见外部文档。
- [testing.md](testing.md)：主机自测、开发板测试的判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：常见失败返回与日志的处理。
