# 设备移除与恢复的参考

本文件写五个移除码与名字、判定与折算的纯函数、设备上的字段与函数、后端表两项的签名与返回值、三行日志的原文，以及只供单测的入口。流程与取舍见 [design.md](design.md)。

## 移除码

判定只认下面五个码，按 32 位值整值比较，不拆 `HRESULT` 的字段：

| 名字 | 值 | 出处 |
|---|---|---|
| `D3DDDIERR_DEVICEREMOVED` | `0x88760870` | `[SDK: um/d3dumddi.h:4716、4723]`：`MAKE_D3DDDIHRESULT(2160)` 展开为 `MAKE_HRESULT(1, _FACD3DDDI, 2160)`，`_FACD3DDDI` 是 `0x876` |
| `DXGI_ERROR_DEVICE_REMOVED` | `0x887A0005` | `[SDK: shared/winerror.h:59387]` |
| `DXGI_ERROR_DEVICE_HUNG` | `0x887A0006` | `[SDK: shared/winerror.h:59396]` |
| `DXGI_ERROR_DEVICE_RESET` | `0x887A0007` | `[SDK: shared/winerror.h:59406]` |
| `DXGI_ERROR_DRIVER_INTERNAL_ERROR` | `0x887A0020` | `[SDK: shared/winerror.h:59444]` |

- 后四个的说明都写 GPU 或驱动无法继续，例如 `DXGI_ERROR_DEVICE_HUNG` 的说明是 "The GPU will not respond to more commands"。
- `_FACD3DDDI` 是 `0x876`，占满 facility 的第 11 位；`MAKE_HRESULT` 不截断 facility。按 11 位截断会得到错值 `0x80760870`，不是 `D3DDDIERR_DEVICEREMOVED`。
- 不认 `DXGI_ERROR_WAIT_TIMEOUT`（`0x887A0027`）。它只表示一次等待在时限内没有完成，命令流仍可能前进；只有拆队列的结果单独判它，见下面"拆队列的结果"。
- 不认 `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`（`0x887A0022`）与任何 `NTSTATUS`。把 `STATUS_DEVICE_REMOVED`（`0xC00002B6`）当 `HRESULT` 传入时不会被识别为移除码。

## 判定与折算的纯函数

全部在 `src/panfrost/d3d12/d3d12_removed_rules.h`（header-only，`static inline`）。只依赖 D3D12 DDI 头，不引 PanVK 与 Vulkan 的头，不做系统调用、不读模块状态。

| 函数 | 入参 | 返回值 | 用途 |
|---|---|---|---|
| `d3d12_removed_hr_means_removed` | `HRESULT` | 五个移除码之一时为真，其余为假 | 回调与后端结果是否说明设备已移除 |
| `d3d12_removed_hr_name` | `HRESULT` | 五个码的宏名；其余（含 `S_OK`、`E_FAIL` 与 `NTSTATUS` 值）为 `NULL` | 置位行与汇总行括号里的名字；不在表里时调用方写 `other` |
| `d3d12_removed_submit_report` | 后端提交的 `HRESULT`，可选的 `bool *out_mark` | 成功 `S_OK`；`E_OUTOFMEMORY` 返它自己；其余失败返 `D3DDDIERR_DEVICEREMOVED`。`*out_mark` 在成功与内存不足时为假，其余失败为真 | 提交失败时要经 `pfnSetErrorCb` 报告的码，以及要不要置位 |
| `d3d12_removed_destroy_marks` | 后端拆队列的 `HRESULT` | `DXGI_ERROR_DEVICE_REMOVED` 与 `DXGI_ERROR_WAIT_TIMEOUT` 时为真，其余为假 | 拆队列的结果是否说明设备已移除 |
| `d3d12_removed_claim` | `volatile LONG *` | 第一次为真，之后为假；指针为空时为假 | 只做一次的动作（置位、报告、写第一次丢弃行）的认领 |

- 提交失败时报告什么只有一个入口：`pfnExecuteCommandLists` 只允许 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`，其余码会被运行时判为驱动的关键错误。因此除内存不足外的失败都折算成移除码。
- 拆队列的折算与提交不同：这里的 `DXGI_ERROR_WAIT_TIMEOUT` 来自后端表，不是 `pfnSetErrorCb` 的报码；拆队列等的是最后一个提交点、上限 10 秒，等不到说明队列已不再完成。

## 设备上的字段与函数

字段在 `struct d3d12_device` 的末尾（`src/panfrost/d3d12/d3d12_device.h`），随对象建立时清零：

| 字段 | 类型 | 含义 |
|---|---|---|
| `removed` | `volatile LONG` | 已移除，只置不清 |
| `removed_reported` | `volatile LONG` | 已经报告过一次移除码 |
| `removed_dropped` | `volatile LONG` | 因已移除而丢弃的批数 |
| `removed_suppressed` | `volatile LONG` | 没再报告的次数（认领报告失败时加一） |
| `removed_drop_logged` | `volatile LONG` | 已经写过第一次丢弃的那一行 |
| `removed_where` | `const char *` | 第一次置位的地方，静态串 |
| `removed_hr` | `HRESULT` | 第一次置位的返回码 |

函数在 `d3d12_device.h` 中声明、在 `d3d12_device.c` 中实现：

| 函数 | 返回 | 说明 |
|---|---|---|
| `d3d12_device_mark_removed(dev, where, hr)` | 第一次置位为真 | 经 `InterlockedCompareExchange` 认领；认领成功的线程写 `removed_where`、`removed_hr` 并写置位行。`where` 须是静态串（入口名或原因种类） |
| `d3d12_device_is_removed(dev)` | 是否已移除 | 先读 `removed`；为 0 时若后端表有 `device_lost` 且返回真，按 `backend device_lost` 与 `DXGI_ERROR_DEVICE_REMOVED` 置位后返回真。只读 kmod 设备上的标志，不进内核、不发 Escape |
| `d3d12_device_claim_removed_report(dev)` | 是否由本次调用报告 | 第一次为真；之后为假并把 `removed_suppressed` 加一 |
| `d3d12_device_note_removed_drop(dev)` | 无 | 丢弃的批数加一 |
| `d3d12_device_claim_removed_drop_log(dev)` | 是否由本次调用写行 | 第一次为真 |
| `d3d12_device_note_callback_hr(dev, callback, hr)` | 无 | 回调失败后调用；`hr` 是五个移除码之一时按 `callback` 置位，其余返回码不置位 |
| `d3d12_device_clear_removed_for_test(dev)` | 无 | 七个字段清零，只供单测。驱动代码不调用 |

## 后端表两项

设备后端表末尾的队列一项与新增的一项（`struct d3d12_device_backend`）：

| 成员 | 签名 | 返回值 |
|---|---|---|
| `queue_destroy` | `HRESULT (*)(struct d3d12_device *dev, void *queue, bool skip_wait)` | `skip_wait` 为真时 `S_OK`；`skip_wait` 为假而 kmod 设备已移除时 `DXGI_ERROR_DEVICE_REMOVED`；其余返回等待那一步的结果：`S_OK`、`DXGI_ERROR_WAIT_TIMEOUT`（时限内没有完成）或等待本身的失败码 |
| `device_lost` | `bool (*)(struct d3d12_device *dev)` | kmod 设备的某次内核调用回过 `STATUS_DEVICE_REMOVED` 或 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE` 之后为真；设备或逻辑设备为空时为假。不调 `vk_device_set_lost`，也不改设备状态 |

- `queue_destroy` 的折算：`VK_ERROR_DEVICE_LOST` 折成 `DXGI_ERROR_DEVICE_REMOVED`，`VK_TIMEOUT` 折成 `DXGI_ERROR_WAIT_TIMEOUT`，内存不足折成 `E_OUTOFMEMORY`，其余失败折成 `E_FAIL`。
- `device_lost` 只读标志：不调 PanVK 的 `vk_device_is_lost`，那条路径遍历设备的队列链表，不经 D3D12 的建拆锁。

## 日志行

程序输出的字符串用英文，返回码写成 `0x%08lx`。

| 日志行（原文） | 含义 | 频次 |
|---|---|---|
| `device %p removed: first seen at %s, HRESULT 0x%08lx (%s); later submissions are dropped and reported at most once` | 第一次置位。括号里是 `d3d12_removed_hr_name` 的结果，不在表里时写 `other` | 每台设备一次 |
| `pfnExecuteCommandLists: queue %p: device %p is removed, %u command list(s) dropped` | 设备已移除时第一次丢弃一批 | 每台设备一次 |
| `pfnDestroyDevice: device %p was removed (first at %s, HRESULT 0x%08lx): %ld batch(es) dropped, %ld error report(s) suppressed` | 拆已移除设备时的汇总，写在关闭行之前 | 每台设备一次，只在置位过时写 |

## 只供单测的入口

`d3d12_device_clear_removed_for_test(dev)` 把七个字段清零，让同一块私有内存上的下一台设备或下一个用例从 0 开始。单测用它隔开用例；驱动代码不调用。

## 符号名

| 名称 | 值或类型 | 用途 |
|---|---|---|
| `PANVK_D3D12_QUEUE_DESTROY_TIMEOUT_NS` | 10 秒 | 拆队列与查询池初始化等待最后一个提交点的上限 |
