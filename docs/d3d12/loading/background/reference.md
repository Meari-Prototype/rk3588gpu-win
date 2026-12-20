# 后台处理参考

本文件列出 `D12-LOAD-BGP` 对外与模块间接口、DDI 表及能力接线位置、诊断与汇总日志行、探针 `-bgp` 新组取值行，以及环境变量开关。

## 内部与 DDI 接口

头文件为 mesa 的 `src/panfrost/d3d12/d3d12_background.h`：

```c
enum d3d12_bgp_submit_result {
   D3D12_BGP_QUEUED = 0,
   D3D12_BGP_RUN_INLINE = 1,
};

struct d3d12_bgp_ops {
   void *(*clone)(void *payload);
   void (*run)(struct d3d12_device *dev, void *copy);
   void (*drop)(void *copy);
};

struct d3d12_bgp_state {
   int32_t mode;
   int32_t action;
   bool disabled_by_switch;
   int32_t queued;
   int32_t ran;
   int32_t cancelled;
   int32_t inline_total;
   int32_t inline_switch;
   int32_t inline_no_callback;
   int32_t inline_disabled_mode;
   int32_t inline_no_memory;
   int32_t inline_queue_failed;
   int32_t inline_cancelled_while_queuing;
};
```

| 入口 | 原型与调用点 | 说明 |
|---|---|---|
| `d3d12_bgp_init` | `void d3d12_bgp_init(struct d3d12_device *dev)` | 在 `d3d12_device.c` 设备建立末尾调用；初始化 `mode=ALLOWED`、`action=KEEP_ALL`，读取 `RK_D3D12_BGP` 并记录 `pfnQueueBackgroundProcessingWorkCb` 指针 |
| `d3d12_bgp_finish` | `void d3d12_bgp_finish(struct d3d12_device *dev)` | 在 `d3d12_device.c` 设备销毁阶段调用（先于 `d3d12_shader_cache_finish`）；输出汇总行并在 `queued - ran - cancelled != 0` 时记录差值警告，不等待也不释放未决工作项 |
| `d3d12_bgp_submit` | `enum d3d12_bgp_submit_result d3d12_bgp_submit(struct d3d12_device *dev, const struct d3d12_bgp_ops *ops, void *payload)` | 依次按六项条件判定：成功克隆并交由 `pfnQueueBackgroundProcessingWorkCb` 后返回 `D3D12_BGP_QUEUED`，需调用线程立即执行或参数无效时返回 `D3D12_BGP_RUN_INLINE` |
| `d3d12_bgp_set_mode` | `void APIENTRY d3d12_bgp_set_mode(D3D12DDI_HDEVICE hDevice, D3D12DDI_BACKGROUND_PROCESSING_MODE_0062 Mode, D3D12DDI_MEASUREMENTS_ACTION_0062 MeasurementsAction, BOOL *pbFurtherMeasurementsDesired)` | 在 `d3d12_pipeline_area.c` 填入设备核心函数表下标 `114`（`pfnSetBackgroundProcessingMode`）；`hDevice` 为空时写一次原因后直接返回，不写出参；`pbFurtherMeasurementsDesired != NULL` 时置 `*pbFurtherMeasurementsDesired = FALSE`，校验 `Mode`（`0..3`）与 `MeasurementsAction`（`0..3`）后原子写入 `dev->bgp` |
| 单测辅助入口 | `d3d12_bgp_live_items_for_test()`、`d3d12_bgp_set_test_alloc_fail(int fail)` | 返回存活工作项控制块数量；按非零/零注入工作项控制块分配失败 |

### 能力位与模式枚举取值

| 位置 | 名称 | 取值与含义 |
|---|---|---|
| 能力查询 `1006` | `D3D12DDI_D3D12_OPTIONS_DATA_0062::BackgroundProcessingSupported` | `DataSize` 覆盖 `_0062` 及以上（`>= 92` 字节）时置 `TRUE` |
| 设备核心表 `[114]` | `pfnSetBackgroundProcessingMode` | 由 `d3d12_ddi_area_pipelines` 安装为 `d3d12_bgp_set_mode` |
| `Mode`（`0..3`） | `ALLOWED`（`0`）、`ALLOW_INTRUSIVE_MEASUREMENTS`（`1`）、`DISABLE_BACKGROUND_WORK`（`2`）、`DISABLE_ALL_PROFILING`（`3`） | 取 `2` 或 `3` 时 `d3d12_bgp_submit` 计入 `inline_disabled_mode` 并返回 `D3D12_BGP_RUN_INLINE`；超出 `0..3` 保留原值并写一次性原因行 |
| `MeasurementsAction`（`0..3`） | `KEEP_ALL`（`0`）、`COMMIT_RESULTS`（`1`）、`COMMIT_RESULTS_HIGH_PRIORITY`（`2`）、`DISCARD_PREVIOUS`（`3`） | 合法值原子写入 `dev->bgp.action`；超出 `0..3` 保留原值并写一次性原因行 |

## 日志行

### 初始化、模式设置与原因行

| 类别 | 日志格式 | 触发条件 |
|---|---|---|
| 开关关闭 | `background processing disabled by RK_D3D12_BGP=0` | `RK_D3D12_BGP=0` 且设备建立（进程内写一次） |
| 初始化（回调有效） | `d3d12_bgp_init: device <地址> pfnQueueBackgroundProcessingWorkCb=<指针>` | 每次设备建立且 `pfnQueueBackgroundProcessingWorkCb != NULL` |
| 初始化（回调空） | `d3d12_bgp_init: device <地址> pfnQueueBackgroundProcessingWorkCb is NULL (background work will run inline)` | 每次设备建立且 `pfnQueueBackgroundProcessingWorkCb == NULL` |
| 模式切换记录 | `pfnSetBackgroundProcessingMode: device <地址> mode <名>(<n>) action <名>(<n>), further measurements desired = FALSE` | 由 `d3d12_log_first` 写出：正常档下每个合法 `(Mode, MeasurementsAction)` 组合仅首次出现时写关键行，详细档（`RK_D3D12_VERBOSE=1`）下此后每次同组调用均另写详细行 |
| 设备句柄为空 | `pfnSetBackgroundProcessingMode: invalid argument: device NULL, ignored` | `hDevice.pDrvPrivate == NULL`（`D3D12_LOG_ONCE`） |
| 布尔出参为空 | `pfnSetBackgroundProcessingMode: invalid argument: device <地址> pbFurtherMeasurementsDesired=NULL, continuing` | `pbFurtherMeasurementsDesired == NULL`，写后继续处理参数（`D3D12_LOG_ONCE`） |
| 非法模式值 | `pfnSetBackgroundProcessingMode: invalid argument: device <地址> Mode=<n> (expected 0..3), mode unchanged` | `(unsigned)Mode > 3`，按新值去重记录 |
| 非法动作值 | `pfnSetBackgroundProcessingMode: invalid argument: device <地址> MeasurementsAction=<n> (expected 0..3), action unchanged` | `(unsigned)MeasurementsAction > 3`，按新值去重记录 |
| 提交参数无效 | `d3d12_bgp_submit: invalid argument (dev=<地址> ops=<地址>)` | `dev`、`ops` 或三个函数指针之一为空（`D3D12_LOG_ONCE`） |
| 排队失败原因 | `d3d12_bgp_submit: pfnQueueBackgroundProcessingWorkCb failed (hr=0x<8 位>), device <地址>, running work inline` | `pfnQueueBackgroundProcessingWorkCb` 返回失败（`d3d12_log_once`） |
| 着色器缓存原因后缀 | `... inline ...` 与 `... on the background thread ...` | 着色器缓存存值失败时标明错误发生在调用线程还是运行时后台线程（详见 `shader-cache/reference.md`） |

### 汇总行与差值行

| 类别 | 日志格式 | 触发条件 |
|---|---|---|
| 后台处理汇总行 | `d3d12_bgp_finish: device <地址> background work: queued <n>, ran <n>, cancelled <n>, inline <n> (switch <n>, no callback <n>, disabled mode <n>, no memory <n>, queue failed <n>, cancelled while queuing <n>)` | 每次 `d3d12_bgp_finish`（即每次设备销毁）固定输出一行 |
| 销毁未完成差值行 | `d3d12_bgp_finish: device <地址> incomplete background work items at destroy (queued=<n>, ran=<n>, cancelled=<n>, diff=<n>): not waiting or freeing pending items` | `diff = (int64_t)queued - ran - cancelled != 0` 时紧接汇总行后输出；驱动不等待也不释放未决工作项 |
| 着色器缓存汇总新项 | `shader cache summary: device <地址> lookups=<n> hits=<n> misses=<n> stores=<n> lookup failures=<n> store failures=<n> disabled=<n> deferred stores=<n> pair mismatches=<n>` | 任一活动字段或 `deferred_stores` 非零时在设备销毁输出 |
| 能力汇总补充字段 | `pfnGetCaps: Type=1006 DataSize=<字节数> answer=... BackgroundProcessingSupported=TRUE` | `1006` 查询结构体大小覆盖 `_0062`（`>= 92` 字节）时在 `answer=` 摘要中追加该字段（位于层级字段之后） |

### 新组取值行（`d3d12probe -bgp`）

探针 `-bgp` 按每个适配器的四个子测试依次写出明细取值行与结果行：

| 子测试 | 明细行格式（`D12P-BGP`） | 结果行（`TEST`） |
|---|---|---|
| `bgp_caps` | `D12P-BGP a<n> test=bgp_caps hr=0x<8 位> BackgroundProcessingSupported=<0|1>` | `TEST bgp_caps     PASS\|FAIL\|SKIP ...` |
| `bgp_mode` | `D12P-BGP a<n> test=bgp_mode hr=0x<8 位> further=<0|1>` | `TEST bgp_mode     PASS\|FAIL\|SKIP ...` |
| `bgp_commit` | `D12P-BGP a<n> test=bgp_commit shader=cs_root_uav_raw pso_hr=0x<8 位> pso_us=<微秒> pso_ms=<毫秒> hr=0x<8 位> further=<0|1> wait=0x<8 位> wait_ms=<毫秒> wait_us=<微秒>` | `TEST bgp_commit   PASS\|FAIL\|SKIP ...` |
| `bgp_disable` | `D12P-BGP a<n> test=bgp_disable disable_hr=0x<8 位> shader=cs_root_constants pso_stage=<阶段> pso_hr=0x<8 位> pso_us=<微秒> pso_ms=<毫秒> restore_hr=0x<8 位> further=<0|1>` | `TEST bgp_disable  PASS\|SKIP ...` |

`QueryInterface` 获取 `ID3D12Device6` 失败时，输出 `D12P-BGP a<n> test=bgp_mode stage=qi_device6 hr=0x<8 位> reason=no_device6`，随后对 `bgp_mode`、`bgp_commit`、`bgp_disable` 依次写出 `TEST <名> SKIP a<n> hr=0x<8 位> reason=no_device6`。

## 开关

| 环境变量 | 读取时机与位置 | 合法取值与行为 |
|---|---|---|
| `RK_D3D12_BGP` | `d3d12_bgp_init`（每次设备建立通过 `GetEnvironmentVariableA` 读取） | 精确等于 `"0"`（长度 `1`）时置 `disabled_by_switch = true`，`d3d12_bgp_submit` 全部走 `inline_switch` 同步内联回退；未设置或为其它字符串时开启后台排队提交。关闭后仍回答 `BackgroundProcessingSupported = TRUE` 且正常处理 `pfnSetBackgroundProcessingMode` |
