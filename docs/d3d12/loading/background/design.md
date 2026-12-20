# 后台处理设计

本文件记录 `D12-LOAD-BGP` 模块的五项核心规则、工作项所有权与收尾路径、与着色器缓存协同的并发安全性以及设计选择。接口原型与日志全文见 [reference.md](reference.md)。

## 总体定位

后台处理模块并不在驱动内部自建工作线程，也不替代编译器生成或重编着色器，而是把运行时提供的后台工作回调 `pfnQueueBackgroundProcessingWorkCb` 与设备核心表第 `114` 项 `pfnSetBackgroundProcessingMode` 封装成轻量的设备级排队助手，供[着色器缓存回调](../../cache/shader-cache/README.md)（`D12-CACH-SHC`）等调用方把独立可序列化的后台写盘任务卸载到运行时线程池，避免管线创建末尾被同步缓存 I/O 阻塞。

```
应用 / 运行时                       驱动调用线程                         运行时后台线程
    │                                   │                                    │
    ├─ CheckFeatureSupport(OPTIONS6) ──▶ d3d12_caps_get: 答 TRUE              │
    │                                   │                                    │
    ├─ CreateCompute/GraphicsPipeline ─▶ d3d12_shader_cache_store            │
    │                                   │  ├─ 调用线程序列化与加 D2K1 头       │
    │                                   │  └─ d3d12_bgp_submit(ops, payload) │
    │                                   │       ├─ clone(payload) -> copy    │
    │                                   │       └─ pfnQueueBackgroundProcessingWorkCb ─┼─▶ bgp_run_cb / bgp_cancel_cb
    │                                   │          (不等待，直接继续返回)     │     └─ run -> store回调 -> drop
    ├─ SetBackgroundProcessingMode ────▶ d3d12_bgp_set_mode (写 mode/action, 固定答 *pbFurther=FALSE)
    │                                   │                                    │
    └─ DestroyDevice ──────────────────▶ d3d12_bgp_finish (记汇总、不等待) ──▶ d3d12_shader_cache_finish
```

## 五项核心规则

### 1. 工作项包装与两引用所有权

每次提交工作项前，调用方通过 `struct d3d12_bgp_ops` 提供三个函数指针：`clone`（在调用线程生成自包含副本）、`run`（工作线程执行主体）与 `drop`（释放副本）。`d3d12_bgp_submit` 分配堆上的工作项控制块 `d3d12_bgp_item` 并把 `clone` 得到的 `copy` 装入其中，设置原子引用计数 `refs = 2`、原子状态 `D3D12_BGP_ITEM_PENDING`、以及同线程即刻取消检测标记 `queuing = 1` 与 `submit_tid = GetCurrentThreadId()`。两枚引用一枚属于提交方（`d3d12_bgp_submit` 返回前释放），一枚交给运行时的两个回调 `bgp_run_cb` 与 `bgp_cancel_cb`：

- 运行时至多在两个回调中触发先抢到 `PENDING -> RAN` 或 `PENDING -> CANCELLED` 原子状态转换的那一个；抢到状态转换者调用 `ops.drop(copy)` 释放副本并更新 `ran` 或 `cancelled` 计数（执行分支先调 `ops.run(dev, copy)` 再调 `ops.drop(copy)`）。
- 先后释放完两枚引用的那一方将 `refs` 减至 `0` 时调用 `bgp_item_free(item)` 释放控制块并递减全局存活测试计数，避免与提交线程对 `queuing` 与 `cancelled_while_queuing` 字段的读取发生释放后访问竞态。

### 2. `d3d12_bgp_submit` 六分支判定次序

提交路径严格按以下顺序逐层判定，遇到任一阻断或回退条件即返回 `D3D12_BGP_RUN_INLINE`：

1. **参数无效**：`dev`、`ops` 或 `ops->clone` / `ops->run` / `ops->drop` 任一为空时，记录一次 `D3D12_LOG_ONCE` 后直接返回 `D3D12_BGP_RUN_INLINE`，不执行任何回调且不累加内联分类计数。
2. **环境开关关闭**：设备初始化读取到 `RK_D3D12_BGP=0`（`disabled_by_switch = true`）时，累加 `inline_total` 与 `inline_switch`，返回 `D3D12_BGP_RUN_INLINE`，不做堆分配与克隆。
3. **回调为空**：`dev->um_callbacks.pfnQueueBackgroundProcessingWorkCb == NULL` 时，累加 `inline_total` 与 `inline_no_callback`，返回 `D3D12_BGP_RUN_INLINE`。
4. **运行模式禁用**：当前原子模式为 `DISABLE_BACKGROUND_WORK`（`2`）或 `DISABLE_ALL_PROFILING`（`3`）时，累加 `inline_total` 与 `inline_disabled_mode`，返回 `D3D12_BGP_RUN_INLINE`。
5. **分配或克隆失败**：工作项控制块 `malloc`（或测试注入的分配失败钩子）失败，或者 `ops->clone(payload)` 返回 `NULL` 时，释放已分配控制块并累加 `inline_total` 与 `inline_no_memory`，返回 `D3D12_BGP_RUN_INLINE`。
6. **入队失败或排队期即刻取消**：先原子递增 `queued` 后调用 `pfnQueueBackgroundProcessingWorkCb`；若返回 `FAILED(hr)`，回退 `queued` 计数、累加 `inline_total` 与 `inline_queue_failed`、记录诊断、调用 `ops->drop(copy)` 与 `bgp_item_free` 后返回 `D3D12_BGP_RUN_INLINE`；若回调在同线程排队调用返回之前已同步触发 `bgp_cancel_cb`（置位 `cancelled_while_queuing`），累加 `inline_total` 与 `inline_cancelled_while_queuing`，调用 `bgp_item_release(item)` 释放提交方引用后返回 `D3D12_BGP_RUN_INLINE`。

当 `d3d12_bgp_submit` 返回 `D3D12_BGP_QUEUED` 与排队期同线程同步取消（`cancelled_while_queuing != 0`，返回 `D3D12_BGP_RUN_INLINE`）这两条路径时，提交方均调用 `bgp_item_release(item)` 释放自己持有的那份工作项引用；在所有返回 `D3D12_BGP_RUN_INLINE` 的路径（含 `cancelled_while_queuing != 0`）下，均由调用方在当前调用线程直接利用手头尚未释放的原始数据原地完成同步执行（如着色器缓存存盘以 `on_bgp_thread = false` 即 `inline` 路径同步执行），不产生悬空写盘，也不需要另走一次堆克隆。

### 3. 四条收尾路径

1. **后台正常执行完毕**：运行时后台工作线程回调 `bgp_run_cb`，原子将状态从 `PENDING` 转为 `RAN`，执行 `ops->run(dev, copy)` 与 `ops->drop(copy)`，递增 `ran`，最后归还运行时那份引用。
2. **入队后被运行时取消**：运行时决定放弃（如应用请求 `DISCARD_PREVIOUS`、关闭设备或工作队列缩减）而回调 `bgp_cancel_cb`，原子将状态从 `PENDING` 转为 `CANCELLED`，直接调用 `ops->drop(copy)` 释放副本、递增 `cancelled`，不执行 `ops->run`。
3. **排队期间同线程即刻取消**：运行时在 `pfnQueueBackgroundProcessingWorkCb` 尚未返回时于同一调用线程直接调用 `bgp_cancel_cb`（此时 `queuing == 1` 且线程 ID 与 `submit_tid` 匹配）；`bgp_cancel_cb` 置位 `cancelled_while_queuing` 并经原子状态转换清理副本，提交方收回后累加 `inline_cancelled_while_queuing` 并返回 `D3D12_BGP_RUN_INLINE`，让调用方本地同步执行，确保工作不丢失。
4. **设备销毁时仍有未完成工作项**：`d3d12_bgp_finish(dev)` 打印统计汇总行，随后计算未决差值 `diff = queued - ran - cancelled`。当 `diff != 0` 时，只额外记录一行警告诊断，绝不阻塞自旋等待后台线程、不主动发起取消也不强行释放仍可能被运行时引用的工作项（按 D3D12 运行时协议，运行时会在销毁流程前后自行触发剩余回调的 `work` 或 `cancel`）。在 `d3d12_device_destroy` 中，先调用 `d3d12_bgp_finish(dev)` 再调用 `d3d12_shader_cache_finish(dev)`。

### 4. 存入排队的代价与并发保障

将着色器缓存的 `pfnShaderCacheStoreValueCb` 回调挪入后台线程后，管线对象本身不延长生命周期——在调用线程返回前，先由调用方（建管线路径）计算根签名哈希与缓存键（`1884` 字节），再由 `d3d12_shader_cache_prepare` 完成与设备编译对象相关的全部操作：PanVK 序列化、写入 `D2K1` 条目头（`1904` 字节）与提取预置哈希，最后由 `clone` 生成堆上的自包含键与值字节块。后台线程仅读取这份自包含副本并调用运行时回调，额外开销为每次未命中存盘多一次键值堆复制与后台释放。

跨线程状态共享有两项基础保证：

- **日志线程安全**：`d3d12_log.c` 全路径（文件写入、一次性去重表与详细级别开关检查）由单一 `SRWLOCK`（`d3d12_log_lock`）互斥保护，运行时后台线程调用 `d3d12_shader_cache_commit` 输出的 `"on the background thread"` 失败行与主线程日志交织时不会损坏行缓冲或去重状态。
- **缓存计数原子性**：`d3d12_shader_cache` 的全部计数改用 `util/u_atomic.h` 原子操作，设备状态表的查找、插入、驱逐快照与销毁收尾由自身 `SRWLOCK` 保护，后台线程晚于某次管线创建完成写盘统计时不会丢失计数更新。

### 5. 回退开关与模式组合语义

环境开关 `RK_D3D12_BGP=0` 在设备建立时的 `d3d12_bgp_init` 读取一次并固定存入 `dev->bgp.disabled_by_switch`：

- 打开回退开关后，`d3d12_bgp_submit` 在最靠前位置短路并返回 `D3D12_BGP_RUN_INLINE`（计入 `inline_switch`），所有原本应异步的存入工作立即回到调用线程同步执行，提供不依赖运行时后台队列的定位与退回手段。
- 回退开关**不改变**驱动对外暴露的接口或能力：驱动在 `1006` 能力查询中仍向运行时报告 `BackgroundProcessingSupported = TRUE`，设备核心表第 `114` 项 `pfnSetBackgroundProcessingMode` 仍正常接收模式与动作切换并置 `*pbFurtherMeasurementsDesired = FALSE`。同样，当应用通过 `ID3D12Device6::SetBackgroundProcessingMode` 下发 `DISABLE_BACKGROUND_WORK`（`2`）时，`d3d12_bgp_set_mode` 正常记录状态，`d3d12_bgp_submit` 据此走 `inline_disabled_mode` 在调用线程同步完成存入而不触犯禁用后台工作规定。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力位回答：`D3D12_FEATURE_D3D12_OPTIONS6`（`1006`）覆盖 `_0062` 结构体时 `BackgroundProcessingSupported` 固定回答 `TRUE` | 让运行时为设备开放 `pfnQueueBackgroundProcessingWorkCb` 与设备核心表第 `114` 项；虽不做按测量重编（`pbFurtherMeasurementsDesired` 回答 `FALSE`），仍可借助运行时线程池卸载缓存存盘 | 不报这一位，全部存盘留在调用线程 | Windows SDK `d3d12.h` `D3D12_FEATURE_DATA_D3D12_OPTIONS6`、WDK `D3D12DDI_D3D12_OPTIONS_DATA_0062`、`DirectX-Specs\d3d\BackgroundProcessing.md` 与 `d3d12_caps.c` |
| 序列化留在调用线程、存值回调排队：`d3d12_shader_cache_store` 在调用线程完成 PanVK 序列化与 `D2K1` 封装，经 `clone` 复制字节块再提交 `d3d12_bgp_submit` | 管线编译输出仅在创建期有效，纯内存序列化耗时低且不访问磁盘或外部缓存锁；真正阻塞的是运行时 `pfnShaderCacheStoreValueCb` 写盘；自包含副本彻底解耦管线与设备对象的销毁次序 | 把序列化与写盘一起移到后台线程 | `d3d12_shader_cache.c`（`d3d12_shader_cache_prepare` / `d3d12_shader_cache_commit`）与 `d3d12_background.c` |
| 禁用模式下不排队：模式为 `DISABLE_BACKGROUND_WORK`（或 `DISABLE_ALL_PROFILING`）时 `d3d12_bgp_submit` 返回 `D3D12_BGP_RUN_INLINE`，由调用线程同步写盘 | 符合运行期禁用后台线程语义，不向运行时后台线程池投递新任务，同时仍保留着色器缓存写入命中率；与 `RK_D3D12_BGP=0` 共同提供两层可诊断的同步回退路径 | 禁用模式下仍排队，依赖运行时不执行 | `BackgroundProcessing.md` 模式约束、`d3d12_background.c` 分支判定与 `d3d12_shader_cache.c` 双路径计数 |
