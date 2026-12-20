# 接口

能力类型 155 的应答、四个缓存会话入口、panfrost 的私有钩子、键与值的格式，以及日志行。

## 能力类型 155

`D3DWDDM2_2DDICAPS_SHADERCACHE` 的应答结构是 `D3DWDDM2_2DDI_SHADERCACHE_DATA`，本驱动回：

| 字段 | 值 |
|---|---|
| `RequestRuntimeShaderCache` | `TRUE`（1） |

- 运行时只在接口 2.2 起查询：序号大于 9，或序号为 9 且构建号不小于 2。序号与构建号的判据见 [WDDM 2.x 接口表](../ddi-2-x/reference.md)的"能力类型"与[设计](../ddi-2-x/design.md)的"运行时判据"。
- 应答按 `DataSize` 写回能放下的 DWORD 数；`DataSize` 小于 4 字节时一个都不写，不越界。

## 四个缓存会话入口

签名见 `[SDK: um/d3d10umddi.h:6299-6302]`。

| 入口 | 行为 |
|---|---|
| `pfnCalcPrivateShaderCacheSessionSize` | 回私有区大小：一个运行时会话句柄 |
| `pfnCreateShaderCacheSession` | 把运行时给的会话句柄存进私有区；私有区为空时写一行原因，不记录 |
| `pfnSetShaderCacheSession` | 把会话设为当前会话：换掉的旧会话 Release、新的 AddRef，同一个会话重复设置不再加引用；句柄为空时清空当前会话。私有区在但没有运行时会话句柄时写一行原因，当前会话不变。之后按当前会话填或清 panfrost 的钩子 |
| `pfnDestroyShaderCacheSession` | 销毁的会话正是当前会话时 Release 并清空；之后同样对齐钩子 |

- 增减引用调 2.2 核心层回调的 `pfnShaderCacheAddRefCb`、`pfnShaderCacheReleaseCb`。2.2 的早期构建号给空时只改记录。
- 设备销毁时 `DestroyDevice` 调 `ShaderCacheReleaseForDevice`，放掉当前会话的引用并清钩子。

## panfrost 的私有钩子

前端与 panfrost 之间只有一处接口，声明在 `pan_context.h`：

```c
void panfrost_screen_set_shader_cache_hooks(
   struct pipe_screen *pscreen, void *context,
   bool (*get)(void *context, const uint8_t *key, size_t key_len, void **data,
               size_t *size),
   bool (*put)(void *context, const uint8_t *key, size_t key_len,
               const void *data, size_t size));
```

- 三个参数都为空时清掉钩子。`get` 命中时用 `malloc` 分配值，panfrost 用 `free` 释放。
- 钩子每个屏一项：设在哪个屏上，只有那个屏用；清除（三个参数为空）只摘下传入的屏的那一项，同进程别的屏不受影响。屏销毁时清本屏的钩子。
- 取值与存值回调在持本屏的锁期间调用；清除要等本屏正在进行的回调结束才返回。回调里不能再调本入口设或清同一个屏的钩子。
- `panfrost_screen_get_shader_cache_hooks`（同一个头）回本屏钩子的一份拷贝，只供诊断；拷贝里的设备指针在本屏的钩子被清除之后失效。
- 钩子为空时 panfrost 走盘上缓存那一支。D3D10/11 的屏在 Windows 上不在建屏时打开盘上缓存，`screen->disk_cache` 为空，等于不缓存：编译结果只在本次进程内使用，与接上运行时缓存之前的行为相同。

## 键与值

| 项 | 内容 |
|---|---|
| 键 | 20 字节的 SHA1：编译器版本串、着色器的 NIR 哈希、变体键 |
| 编译器版本串 | `panfrost-shader-cache-1/<mesa 版本> build=<构建标识> gpu=<GPU 号> flags=<调试位>`；构建标识是 `MESA_GIT_SHA1`，空串时为驱动 UUID 的十六进制 |
| 值 | 二进制长度（`uint32`）、程序二进制、`struct pan_shader_info`、`struct panfrost_sysvals` |
| `pPrecomputedHash` | 键的前 16 字节；完整 20 字节作 `pKey` |

算法与取舍见[设计](design.md)的"键"与"`pPrecomputedHash` 的要求"。

## 日志

行样（`#n` 是限频计数）：

```
SetShaderCacheSession #1: session=0000000000000000 rtSession=000001F4A2B3C4D0 current 0000000000000000 -> 000001F4A2B3C4D0 (changed; addRef=available release=available; panfrost cache hooks=set)
ShaderCacheGet #1: object=runtime cache session=000001F4A2B3C4D0 key=20 bytes: no value (hr=0x80004005, len=0); the shader is compiled again
ShaderCachePut #1: object=runtime cache session=000001F4A2B3C4D0 key=20 bytes value=4128 bytes: the store callback failed (hr=0x8007000E); the compiled shader is still used
```

| 行 | 什么时候出现 |
|---|---|
| `CreateShaderCacheSession #n: session=… rtSession=… recorded` | 建会话 |
| `CreateShaderCacheSession #n: REJECT session=… has no private area …` | 私有区为空（不该出现），写原因后不记录 |
| `SetShaderCacheSession #n: … current … -> … (changed/unchanged; addRef=… release=…; panfrost cache hooks=set/cleared)` | 设置当前会话 |
| `SetShaderCacheSession #n: REJECT session=… has a private area … but no runtime session handle: the current session … is kept` | 会话建的时候没记录成功，写原因后不改当前会话 |
| `DestroyShaderCacheSession #n: … (was the current session, released / not the current session, nothing to release; release=…)` | 销毁会话 |
| `ShaderCacheGet #n: … no value (hr=…, len=…)` | 运行时缓存里没有这个键或回调回错 |
| `ShaderCacheGet #n: … the second call failed (hr=…, len=…)` | 第一段取到长度，第二段取值失败 |
| `ShaderCacheGet #n: object=value buffer=… bytes: out of memory …` | 分配值缓冲区失败 |
| `ShaderCachePut #n: … the store callback failed (hr=…)` | 存值回调回错 |

- 限频：前 3 次全打，之后每 1024 次一行。
- 缓存未命中不写日志之外的副作用：编译仍然进行。

## 开关

本模块没有自己的开关。是否询问类型 155、是否建 2.2 设备由 `RK_UMD_DDI` 的接口上限决定（见 [WDDM 2.x 接口表](../ddi-2-x/reference.md)的"开关"）；运行时只在接口 2.2 起询问缓存能力。
