# 主表面与切换显示模式的日志与开关

本文件只列本模块的日志行与返回码。

## 日志行

| 行 | 字段 | 何时打 |
|---|---|---|
| `_SetDisplayMode` | 无 | 详细模式下每次进入 |
| `SetDisplayMode ok #n:` | `hAllocation`、`hRTDevice`、`sub` | 回调回了成功 |
| `SetDisplayMode FAILED #n: <原因> -> hr=0x…` | 原因、`hr`、`hResource`、`sub` | 调回调之前就判失败 |
| `SetDisplayMode FAILED #n: pfnSetDisplayModeCb hr=0x…` | `hr`、`hAllocation`、`hRTDevice`、`sub` | 回调回了失败 |

- 三个计数器各自独立：成功、调回调前的失败、回调失败。序号不连续是正常的，不要按序号推调用次数。
- 三个都走统一采样：前 3 条全打，之后详细模式每 60 条一条、缺省每 1024 条一条。
- 建主表面时的 `CreateSharedResource #n: scanout primary src N WxH hAllocation=0x…` 由[跨进程共享资源 › reference.md](../../resources/shared-resources/reference.md#日志行)记，本模块不重复。

## 返回码

| 条件 | 返回 |
|---|---|
| 设备已判丢失 | `D3DDDIERR_DEVICEREMOVED` |
| 资源句柄为空 | `E_INVALIDARG`（`0x80070057`） |
| 子资源号不是 0 | `DXGI_DDI_ERR_UNSUPPORTED`（`0x887b0002`） |
| 资源没有分配句柄 | 同上 |
| 没有 `pfnSetDisplayModeCb` | 同上 |
| 回调失败 | 回调的 `hr` 原样 |

## 开关

本模块没有开关。主表面的判定只看运行时给的主表面描述，不看环境变量与开关文件。
