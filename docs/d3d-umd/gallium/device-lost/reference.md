# 设备丢失的取值、日志与开关

本文件写复位状态的取值、上报用的码、这一层会输出的日志行（含资源映射失败的原因行）与故障注入开关。

## 复位状态

枚举定义见 `src/gallium/include/pipe/p_defines.h`；置位逻辑见 `pan_csf.c` 的 `update_reset_status`、`get_device_reset_status`。

| 值 | 名称 | 什么时候写 |
|---|---|---|
| 0 | `PIPE_NO_RESET` | 组还能用；每次读取后清回这个值 |
| 1 | `PIPE_GUILTY_CONTEXT_RESET` | 组状态含致命故障或超时，且没有无罪标记 |
| 2 | `PIPE_INNOCENT_CONTEXT_RESET` | 同上，且组状态含无罪标记 |
| 3 | `PIPE_UNKNOWN_CONTEXT_RESET` | 查组状态失败；或等栅栏得到设备丢失，且当前是无复位 |

- 更高级别不被覆盖：有罪复位压过其它两种。

## 上报

| 项 | 值 | 依据 |
|---|---|---|
| 上报函数 | `pfnSetErrorCb`，参数是核心层设备与错误码 | [SDK: um/d3d10umddi.h:6786] |
| 错误码 | `D3DDDIERR_DEVICEREMOVED` | [SDK: um/d3dumddi.h:4723] |
| 上报次数 | 每设备一次，之后按丢失后路径处理 | `State.h` 的检查点 |

## 日志行

映射失败行的 `<内容>` 与 `<调用>` 取值如下（`pan_resource_map_fail.h`）：

| `<内容>` | `<调用>` | 返回码 |
|---|---|---|
| `transfer object allocation` | `rzalloc` | `NULL` |
| `AFBC/AFRC staging resource creation` | `resource_create` | `NULL`；`bytes` 是暂存资源按布局要分配的字节数，`pan_wddm_kmod` 那一行的 `size` 是它按 4 KiB 向上取整的结果 |
| `AFBC/AFRC staging BO CPU mapping` | `panfrost_bo_mmap` | `-1` |
| `resource BO CPU mapping` | `panfrost_bo_mmap` | `-1` |
| `tiled-layout CPU staging buffer allocation` | `ralloc_size` | `NULL` |

| 日志行（原文） | 含义 |
|---|---|
| `d3d10umd: device lost at <检查点> (reset status <n>), 设备丢失已上报 D3DDDIERR_DEVICEREMOVED` | 首次判到设备丢失，括号里是复位状态值 |
| `csf_wddm_group_get_state failed (ret=%d)` | 查组状态失败，按未知复位处理 |
| `VM became unusable, we can't reset the context` | 地址空间也不可用，上下文无法重建 |
| `Group became unusable, re-initializing context` | 组故障，开始重建上下文 |
| `panfrost_context_reinit failed (ret=%d), group %u, context point %llu; the context is lost` | 重建失败，上下文标成已丢失 |
| `csf_init_context: init batch fence wait failed (ret=%d device_removed=%d, group %u, point %llu, fence value %llu), context not created` | 建上下文时等 init 批失败，init 命令流的 BO 留到销毁上下文时放 |
| `csf_cleanup_context: ctx fence wait failed (ret=%d, group %u, point %llu, fence value %llu, submit_failed %d); tearing down anyway` | 拆上下文之前没等到最后一次成功提交的点（设备丢失，或记过失败后 5 秒仍未到点），仍然拆掉 |
| `panfrost_context_reinit: fail injected (PAN_WDDM_TEST_FAIL_REINIT=1)` | 故障注入生效，重建按失败处理 |
| `csf_submit_batch: simulating group loss (PAN_WDDM_TEST_FAIL_REINIT)` | 故障注入的触发点：按提交失败记账（原因 `injected group loss`）后重建 |
| `panfrost: batch <批号>: <对象> allocation failed (<字节数> bytes, <层数> layer(s)); the batch is dropped` | 批内存池分配失败（显存不足），对象是 OOM 上下文、增量渲染的表或备用描述符、tiler 描述符、帧缓冲描述符、TLS、CS 构建器之一。本批不提交，失败按提交失败记进上下文，之后的等待报错。同一批只写第一次 |
| `panfrost: map failed: <内容> (<调用> returned <返回码>), rsc=<指针> alloc=0x<分配句柄> owner=0x<D3D 资源句柄> format=<格式> modifier=0x<布局> level=<mip 级> box=<x>,<y>,<z> <宽>x<高>x<深> bytes=<字节数> device_removed=<0 或 1>; map returns NULL, …` | 资源映射失败，映射返回 NULL。每个原因在进程内仅写第一次。来自内核调用的失败（创建暂存资源、映射到 CPU）在行末注明 NTSTATUS 在前一行 `pan_wddm_kmod` 的日志中 |
| `panfrost: map refused: direct persistent write map of an index buffer with a min/max cache, …` | 拒绝映射，映射返回 NULL。每个进程仅写第一次 |

## 环境变量

| 名称 | 取值 | 缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `PAN_WDDM_TEST_FAIL_REINIT` | `1` = 进程内第一次成功提交后按提交失败记账并重建，重建按失败处理；`2` = 同样记账并重建，重建正常进行；其它值或未设 = 正常 | 未设 | 进程内只读一次，之后用缓存 | 只供开发板复现失败路径用，正常路径不设 |
