# 同步对象的参考

本文件列时间线类型与共享栅栏类型的 ops、原语返回值到 `VkResult` 的映射，以及本模块写出的日志行与设备丢失信息。

## 时间线类型的 ops

| 项 | 值 | 说明 |
|---|---|---|
| 特征 | `TIMELINE`、`GPU_WAIT`、`CPU_WAIT`、`CPU_SIGNAL`、`WAIT_ANY`、`WAIT_BEFORE_SIGNAL` | `WAIT_BEFORE_SIGNAL` 使设备采用原生时间线模式与立即提交模式 |
| `init` | `vk_wddm_sync_init` | 记下 `pan_kmod_dev`，建监视栅栏 |
| `finish` | `vk_wddm_sync_finish` | 毁监视栅栏；失败写一行日志 |
| `signal` | `vk_wddm_sync_signal` | CPU 信号到指定点 |
| `signal_many` | `vk_wddm_sync_signal_many` | 循环逐个 CPU 信号 |
| `get_value` | `vk_wddm_sync_get_value` | 直读 CPU 映射；TDR 饱和值按设备丢失上报 |
| `move` | `vk_wddm_sync_move` | 源对象换一个初值 0 的新栅栏 |
| `wait_many` | `vk_wddm_sync_wait_many` | CPU 等一组点，可等任一或全部 |
| `reset` | 不挂 | 监视栅栏单调，没有复位语义；二值对象的复位经包装层 |
| `import_win32_handle` | `vk_wddm_sync_import_win32_handle` | 先拆旧载荷，再按名字或按句柄打开；读到 `UINT64_MAX` 时拒绝 |
| `export_win32_handle` | `vk_wddm_sync_export_win32_handle` | 创建时已导出时只 `DuplicateHandle` 一份副本；没有时按匿名、`GENERIC_ALL` 导出一次 |
| `set_win32_export_params` | `vk_wddm_sync_set_win32_export_params` | 创建时收下安全属性、访问位与名字，当场导出 NT 句柄 |
| fd 的 import、export | 全为空 | Windows 关闭 fd 方式的外部同步 |

二值类型的 ops 由上游 `vk_sync_binary_get_type` 生成，内层是上表的时间线类型；它的 `reset` 只把 `next_point` 加一，没有 Win32 回调。

## 共享栅栏类型的 ops

| 项 | 值 | 说明 |
|---|---|---|
| 特征 | `BINARY`、`CPU_WAIT`、`CPU_RESET` | 不带 `GPU_WAIT` 与 `TIMELINE`；排在二值包装之后，信号量不会选到它 |
| `init` | `vk_wddm_fence_init` | 按初始状态取 0 或 1，用 `pan_wddm_fence_create_shared` 建 |
| `finish` | `vk_wddm_sync_finish` | 关留存的导出句柄，毁监视栅栏 |
| `signal` | `vk_wddm_fence_signal` | 偶数时 CPU 信号到 `v + 1`；奇数时拒绝 |
| `get_value` | `vk_wddm_fence_get_value` | 直读计数值；`UINT64_MAX` 按设备丢失 |
| `reset` | `vk_wddm_fence_reset` | 奇数时 CPU 信号到 `v + 1`，偶数时不变 |
| `wait_many` | `vk_wddm_fence_wait_many` | 每个对象等到"不小于开始等时读到的值的最小奇数" |
| GPU 信号 | `vk_wddm_sync_gpu_signal` 分派 | 队列提交对栅栏发信号时按奇偶取目标点 |
| `import_win32_handle`、`export_win32_handle`、`set_win32_export_params` | 与时间线类型同一份实现 | 载荷结构相同，句柄来自同一个可共享的监视栅栏 |

GPU 信号在计数器为奇数时拒绝，返回 `VK_ERROR_UNKNOWN` 并写原因；读到 `UINT64_MAX` 时按设备丢失返回 `VK_ERROR_DEVICE_LOST`。

## 原语返回值与 `VkResult`

`fence_st_to_vkresult` 的对照：

| 原语返回 | `VkResult` | 含义 |
|---|---|---|
| 0 | `VK_SUCCESS` | 成功 |
| `-ENODEV` | `VK_ERROR_DEVICE_LOST` | 设备移除，或读到 TDR 饱和值 |
| `-ETIMEDOUT` | `VK_TIMEOUT` | 等待超时 |
| `-ENOMEM` | `VK_ERROR_OUT_OF_HOST_MEMORY` | 等待事件创建失败 |
| 其它 | `VK_ERROR_UNKNOWN` | 其它失败，原语已写过一行失败日志 |

`vk_wddm_sync_get_value` 不经过这张表：读到 `UINT64_MAX` 时返回 `VK_ERROR_DEVICE_LOST`，同时把该值传给调用方。

## 日志行

`mesa_loge` 的输出含 `MESA: error:` 前缀，`mesa_logi` 含 `MESA: info:`。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `D3DKMTDestroySynchronizationObject failed: nt=0x…` | 拆同步对象失败 | `vk_wddm_sync_finish`，监视栅栏销毁返回非 0 |
| `vk_wddm_sync finish: CloseHandle of the retained export handle failed: handle=… gle=…` | 关留存的导出句柄失败 | `vk_wddm_sync_finish`，对象带导出的 NT 句柄 |
| `D3DKMTDestroySynchronizationObject in move failed` | 移动时销毁旧对象失败 | `vk_wddm_sync_move`，只记不阻止移动 |
| `vk_wddm_sync: set_win32_export_params on a sync created without VK_SYNC_IS_SHAREABLE: fence=0x…` | 导出参数用在不可共享的对象上 | 建对象时没有带可共享标志 |
| `vk_wddm_sync: export_win32_handle on a sync created without VK_SYNC_IS_SHAREABLE: fence=0x…` | 导出入口用在不可共享的对象上 | 同上 |
| `vk_wddm_sync: export_win32_handle: no handle, the export done at creation failed: …` | 创建时那次导出失败，导出入口拒绝 | 名字的原文由创建时那次失败行写出 |
| `vk_wddm_sync: export_win32_handle: the default export failed: …` | 没有创建参数时按匿名导出失败 | — |
| `vk_wddm_sync: DuplicateHandle of the export handle failed: handle=… gle=…` | 复制导出句柄失败 | 返回 `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `vk_wddm_sync: import gives both handle=… and name=… (only one may be given)` | 导入同时给句柄与名字 | — |
| `vk_wddm_sync: import gives neither a handle nor a name` | 导入两者都不给 | — |
| `vk_wddm_sync: import rejected: the opened fence reads UINT64_MAX (TDR saturation = device lost), hSyncObject=0x…` | 导入读到饱和值 | 拒绝并销毁刚打开的对象 |
| `vk_wddm_fence: signal rejected: hSyncObject=0x… current=… result=-…` | 共享栅栏的信号、复位或等待被拒 | `signal`、`reset`、`wait` 同格式 |
| `vk_wddm_sync: vk_sync_binary wraps a foreign timeline type` | 二值包装的内层不是本类型 | `vk_wddm_sync_resolve` |
| `vk_wddm_sync: sync is neither vk_wddm_sync nor vk_sync_binary over it` | 传入的对象不是本模块的类型 | `vk_wddm_sync_resolve` |

## 设备丢失信息

队列侧的失败把队列标成设备丢失，返回 `VK_ERROR_DEVICE_LOST` 并携带下面一条信息。信息文本出现在调试器的 `vk_queue_set_lost` 输出与应用收到的错误信息里。

| 信息（原文） | 出现条件 |
|---|---|
| `WaitFromGpu failed: %d` | 提交的 GPU 等待失败 |
| `WaitFromGpu(paging) failed: %d` | 提交前等分页点失败 |
| `GROUP_SUBMIT failed: %d` | `SubmitCommand` 失败 |
| `SignalFromGpu failed: %d` | 提交后的用户信号失败 |
| `SignalFromGpu(utrace) failed: %d` | utrace 时间戳点信号失败 |
| `force_sync signal failed: %d` | 调试模式下内部时间线发点失败 |
| `force_sync wait failed: %d` | 调试模式下 CPU 等内部时间线失败 |
| `BIND_QUEUE_SUBMIT failed` | 绑定队列的绑定批失败（已反向解映射） |
| `BIND_QUEUE_SUBMIT paging fence wait failed: %d` | 绑定队列发信号前等分页点失败 |

建队列时失败不标设备丢失，直接返回 `VK_ERROR_DEVICE_LOST` 或 `VK_ERROR_INITIALIZATION_FAILED`，信息是 `Failed to initialized subqueue (group_submit: %d)`、`Failed to signal the init CS fence (%d)`、`Failed to wait for the init CS fence (%d)`。
