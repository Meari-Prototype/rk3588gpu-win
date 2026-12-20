# 设计

运行时着色器缓存怎么接：为什么只用运行时缓存、钩子放在哪里、键与值的内容、`pPrecomputedHash` 的要求，以及回调失败时的处理。

## 为什么只用运行时缓存

D3D10/11 有系统给的缓存接口：WDDM 2.2 起运行时提供缓存会话，驱动通过 `pfnShaderCacheGetValueCb`、`pfnShaderCacheStoreValueCb` 读写，系统管目录、上限、清理与按驱动版本分开存放。驱动再建一份自己的盘上缓存，会出现两份缓存与两套失效规则，见[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/design.md)的设计选择表。

mesa 的盘上缓存已在本构建里打开（`-Dshader-cache=enabled`），`pan_disk_cache.c` 在 Windows 上用模块文件的最后写入时间作为驱动标识。它不给 D3D10/11 打开：`pan_screen.c` 在 Windows 上不在建屏时打开，D3D9 的 `CreateDevice` 才在屏建好之后调 `panfrost_screen_open_disk_cache`。

因此把键与值的序列化抽成与存储无关的一层：同一份键与值既给运行时的缓存会话，也给盘上缓存，后者的存放、上限与失效见[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/README.md)（`UMC-CC-DISK`）。

## 钩子

前端把运行时的取值、存值回调包成三个参数填进 panfrost 的屏：

| 参数 | 内容 |
|---|---|
| 不透明指针 | 设备指针。回调里用它取当前会话与运行时回调 |
| 取值 | `bool (*)(void *context, const uint8_t *key, size_t key_len, void **data, size_t *size)`。命中时用 `malloc` 分配值，调用方 `free` |
| 存值 | `bool (*)(void *context, const uint8_t *key, size_t key_len, const void *data, size_t size)` |

- 钩子每个屏一项。D3D10/11 用户态驱动每个设备建一个屏（`d3d10_create_device_screen`），同一进程可以有多个设备、多个屏。`pan_disk_cache.c` 按屏指针登记钩子（单链表，查找、挂上与摘下是 `pan_shader_cache.h` 的纯函数 `panfrost_shader_cache_slot_*`）：设一个屏的钩子不影响别的屏，清除只摘下本屏的项。屏销毁时 `panfrost_destroy_screen` 清本屏的钩子，项随之释放，下一个屏复用同一地址时不会沿用旧钩子。
- 加锁：一把表锁保护登记表，每项另有一把锁。取值与存值回调在持本项的锁期间执行，钩子的设置也持这把锁。清除时先在表锁下摘下本项，再等本项的锁，正在进行的回调结束后才释放；此后不会再有回调取得这个设备指针。锁序固定为先表后项。代价：同一个屏上的取值与存值串行，不同屏互不等待。
- 前端在 `SetShaderCacheSession`、`DestroyShaderCacheSession` 与设备销毁时，先清本设备的屏的钩子（等正在进行的回调结束），再改当前会话与它的引用，最后按"当前会话非空、取值与存值回调都在"重新填钩子。这样别的线程上正在编译的着色器不会拿着已放掉的会话调运行时回调。2.2 的早期构建号没有这两项回调，为空时不填钩子。
- 钩子为空时 `panfrost_shader_cache_retrieve` / `_store` 走盘上缓存那一支。D3D10/11 的屏在 Windows 上不在建屏时打开盘上缓存，`screen->disk_cache` 为空，等于不缓存：编译结果只在本次进程内使用，与接上运行时缓存之前的行为相同。

## 键

键是 20 字节的 SHA1，内容依次是：

1. 编译器版本串：`panfrost-shader-cache-1/<mesa 版本> build=<构建标识> gpu=<GPU 号> flags=<调试位>`。构建标识取构建时的提交号 `MESA_GIT_SHA1`（形如 ` (git-5b61685e85)`）；构建时取不到提交号（空串）时取驱动 UUID 的 32 位十六进制，与 OpenCL 报的驱动 UUID 是同一份。格式版本变化、mesa 版本变化、换了提交、换 GPU、影响编译的调试位变化，旧值都不再命中；同一 mesa 版本号下换了编译器的驱动包因此不会读到旧编译结果。盘上缓存的驱动标识串含版本号与模块文件的最后写入时间，运行时缓存没有模块标识，改用这个串。
2. 着色器的 NIR 哈希：`panfrost_uncompiled_shader::nir_sha1`，序列化 NIR 后算的 SHA1。
3. 变体键：`struct panfrost_shader_key` 的全部字节。

后两项与盘上缓存 `panfrost_disk_cache_compute_key` 的两段相同；区别只在第一段：盘上缓存把它换成 `disk_cache` 的驱动键（驱动标识串、驱动标志、渲染器名）。

## 值

值是四段，与盘上缓存原来的 blob 相同：

| 段 | 内容 |
|---|---|
| 1 | 程序二进制的长度（`uint32`） |
| 2 | 程序二进制 |
| 3 | `struct pan_shader_info` 的全部字节 |
| 4 | `struct panfrost_sysvals` 的全部字节 |

反序列化先按长度核对三段（二进制、信息、系统值）都在值的范围内，全部通过才分配与拷贝；长度不够或长度字段越界时回 false，调用方的编译结果不动。长度字段是 `uint32`，越界时按剩余长度判，不会按它分配。

## `pPrecomputedHash` 的要求

`D3DWDDM2_2DDI_SHADERCACHE_HASH` 只有一个 16 字节的 `Hash` 字段。微软文档说它是编译时按着色器代码等数据计算出的哈希，用作在缓存里存取的键；两个回调的 `pPrecomputedHash` 是"用于查找 / 插入的哈希值"，`pKey` 唯一标识数据 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d12umddi/ns-d3d12umddi-d3d12ddi_shadercache_hash；https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/nc-d3d10umddi-pfnd3dwddm2_2ddi_shadercache_store_value_cb]`。

- 头文件把 `pPrecomputedHash` 标为 `_In_`，不能给 NULL `[SDK: um/d3d10umddi.h:6969-6982]`。
- 驱动侧的键是 20 字节的 SHA1，取前 16 字节填 `pPrecomputedHash`，完整 20 字节作 `pKey`。微软文档没有规定哈希的算法，只要求它是查找用的哈希值；唯一性由 `pKey` 承担。
- 取值协议：`pValueLen` 是输入输出。`pValue` 为 NULL 且 `*pValueLen` 为 0 时，回调回所需字节数；缓冲区太小时返回失败 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_shadercachegetvalue_cb_0021]`。D3D11 2.2 的签名与 D3D12 同名回调相同，驱动按两段式调用。

## 回调失败的处理

| 情况 | 处理 | 日志 |
|---|---|---|
| 取值回调回错、回 0 字节 | 按不命中，重新编译 | `ShaderCacheGet`，写会话、键长、`hr` 与长度 |
| 取值第二次调用回错 | 按不命中，释放缓冲区，重新编译 | 同上 |
| 值的长度不够、长度字段越界 | 按不命中，重新编译 | 不写：运行时给的值坏了，属于运行时一侧 |
| 分配值缓冲区失败 | 按不命中，重新编译 | `ShaderCacheGet`，写需要的字节数 |
| 存值回调回错 | 编译结果仍然使用，只是不缓存 | `ShaderCachePut`，写会话、键长、值长与 `hr` |

缓存是尽力而为：任何失败都不影响编译与绘制，也不向运行时返回错误码。日志限频：前 3 次全打，之后每 1024 次一行。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| D3D10/11 用运行时的缓存会话，不打开盘上缓存 | 系统提供的接口管目录、上限、清理与按驱动版本分开存放；驱动再建一份自己的缓存会出现两份缓存与两套失效规则。D3D9、Vulkan 与 OpenGL 没有系统接口，用盘上缓存 | 每个驱动都打开盘上缓存，D3D10/11 保留两份 | `ShaderCache.cpp`；`pan_screen.c` 的建屏路径；[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/design.md) |
| 键与值的逻辑放纯头 `pan_shader_cache.h` | 主机单测只链 `mesa_util`，不链整个驱动；盘上缓存与运行时缓存共用同一份序列化 | 把逻辑留在 `pan_disk_cache.c`，单测链驱动 | 本目录的[测试](testing.md) |
| 钩子按屏登记在 `pan_disk_cache.c` 的表里，键是屏指针，每项一把锁 | 每个设备一个屏，同进程多个设备各设各的钩子；`struct panfrost_screen` 定义在 `pan_screen.h`，由屏模块维护，登记表放在本模块的文件里，查找与摘下是纯函数，主机单测直接覆盖 | 进程级的单一钩子（多设备互相覆盖、任一设备清除会清掉别的设备的钩子）；在 `struct panfrost_screen` 里加字段 | `pan_disk_cache.c` 的 `rt_cache_slots`、`rt_cache_acquire` |
| 键取前 16 字节作 `pPrecomputedHash` | 头文件要求非空；唯一性由 `pKey` 承担 | 单独算一个 16 字节的哈希 | 上一节 |
| 回调失败按不命中处理 | 缓存不影响正确性；重新编译总能得到结果 | 返回错误码或跳过绘制 | 仅驱动向系统返回拒绝结果时记录原因 |
