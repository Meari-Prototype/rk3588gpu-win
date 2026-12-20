# 磁盘着色器缓存的接口与日志

本文件写本模块的开关、目录与文件布局、原因行与统计行。做法见 [design.md](design.md)。

## 环境变量

全部沿用上游的名称，不新增本项目自己的开关。开关在 `disk_cache_create` 与 `disk_cache_enabled` 里读，时机是建缓存对象时；进程运行期间改变环境变量不生效。

| 名称 | 取值 | 缺省 | 作用 |
|---|---|---|---|
| `MESA_SHADER_CACHE_DISABLE` | 布尔，`true` / `1` 为真 | 假 | 为真时不建缓存，缓存类型为 `DISK_CACHE_NONE` |
| `MESA_SHADER_CACHE_DIR` | 目录路径 | 不设，按[目录](design.md#目录)一节的次序取 | 缓存目录的根；其下仍建 `mesa_shader_cache_db` |
| `MESA_SHADER_CACHE_MAX_SIZE` | 数字加可选后缀 `K`、`M`、`G`（大小写都可）；无后缀按 `G` | 1 GiB | 全部缓存条目的总上限 |
| `MESA_SHADER_CACHE_SHOW_STATS` | 布尔 | 假 | 为真时拆缓存写一行命中与未命中数 |
| `MESA_DISK_CACHE_DATABASE_NUM_PARTS` | 数字 | 50 | 数据库类型的分片数；每片上限是总上限除以分片数 |

以下三个变量在 Windows 上不改变缓存类型，只各写一行原因：

| 名称 | Windows 上的结果 |
|---|---|
| `MESA_DISK_CACHE_SINGLE_FILE` | 为真时仍用数据库类型 |
| `MESA_DISK_CACHE_MULTI_FILE` | 显式设为真时仍用数据库类型；不设时数据库是缺省 |
| `MESA_DISK_CACHE_COMBINE_RW_WITH_RO_FOZ` | 为真时忽略，仍用数据库类型 |

## 目录与文件布局

```
<根>\mesa_shader_cache_db\
    index                2,097,160 字节，所有类型共用的键索引
    part0\mesa_cache.db  分片的缓存条目
    part0\mesa_cache.idx  分片的索引
    part1\...
```

| 文件 | 长度 | 内容 |
|---|---|---|
| `index` | 2,097,160 字节 | 前 8 字节是缓存条目总长度，其后 65,536 个 32 字节的键 |
| `mesa_cache.db` | 不超过每片上限 | 文件头与按 32 字节键索引的条目 |
| `mesa_cache.idx` | 随条目数 | 分片的索引：每个条目一项，含键的哈希、长度、最近访问时间与 `mesa_cache.db` 里的偏移 |

- 分片目录从 `part0` 起，最多 `part<分片数 − 1>`；分片在第一次用到时建。
- 缓存目录下没有 `mesa_shader_cache` 或 `mesa_shader_cache_sf` 两个目录：它们属于多文件与单文件类型，Windows 上不实现。

## 原因行

原因行由 `util/log.c` 加前缀；Windows 上输出到标准错误与调试器，前缀为 `MESA: warning: `。同一原因只写第一次，之后只计数。

| 对象 | 操作 | 原文 |
|---|---|---|
| 缓存目录 | 目录名 UTF-8 换 UTF-16 失败 | `shader cache: cannot convert the cache directory name "<目录名>" from UTF-8 to UTF-16, disk cache disabled: GetLastError = <码>, errno = <码>` |
| 缓存目录 | 取不到已知文件夹 | `shader cache: cannot get the per-user directory from the known folders: GetLastError = <码>, disk cache disabled` |
| 缓存目录 | 分配路径失败 | `shader cache: cannot allocate the cache directory path, disk cache disabled: errno = <码>` |
| 缓存目录 | 建目录或试开 `index` 失败 | `shader cache: <create directory \| open index file> failed for "<路径>": GetLastError = <码>, <trying the LocalAppDataLow directory \| disk cache disabled>` |
| 缓存目录 | 路径 UTF-16 换 UTF-8 失败 | `shader cache: cannot convert the cache directory "<路径>" from UTF-16 to UTF-8, disk cache disabled: GetLastError = <码>, errno = <码>` |
| `index` | 分配路径失败 | `shader cache: cannot allocate the index file path, disk cache disabled: errno = <码>` |
| `index` | 打开失败 | `shader cache: open index file failed for "<路径>": GetLastError = <码>, disk cache disabled` |
| `index` | 取长度失败 | `shader cache: get index file size failed for "<路径>": GetLastError = <码>, disk cache disabled` |
| `index` | 分配写零的缓冲失败 | `shader cache: cannot allocate <字节数> zero bytes for the index file, disk cache disabled: errno = <码>` |
| `index` | 写零或截短失败 | `shader cache: write <字节数> zero bytes to the index file failed for "<路径>": GetLastError = <码>, disk cache disabled` |
| `index` | 建映射对象失败 | `shader cache: map index file failed for "<路径>": GetLastError = <码>, disk cache disabled` |
| `index` | 映射视图失败 | `shader cache: view index file failed for "<路径>": GetLastError = <码>, disk cache disabled` |
| 缓存类型 | 显式选单文件类型 | `disk shader cache: MESA_DISK_CACHE_SINGLE_FILE is set, the single-file cache is not implemented on Windows, using the database cache` |
| 缓存类型 | 显式选多文件类型 | `disk shader cache: MESA_DISK_CACHE_MULTI_FILE is set, the multi-file cache is not implemented on Windows, using the database cache` |
| 缓存类型 | 设了只读 Fossilize 组合 | `disk shader cache: MESA_DISK_CACHE_COMBINE_RW_WITH_RO_FOZ is set, the read-only Fossilize cache is not implemented on Windows, ignoring it` |
| 数据库文件 | 打开、`_fdopen` 失败 | `shader cache database: <open \| _fdopen> failed for "<路径>": errno = <码>` |
| 数据库文件 | 路径换算失败 | `shader cache database: UTF-8 to UTF-16 path conversion failed for "<路径>": <GetLastError = <码> \| errno = <码>>` |
| 数据库文件 | 加锁、解锁失败 | `shader cache database: <LockFileEx \| UnlockFileEx> failed: GetLastError = <码>` |
| 数据库文件 | 取句柄失败 | `shader cache database: get file handle failed: errno = 9` |
| 数据库文件 | 截断失败 | `shader cache database: truncate failed: errno = <码>` |
| 数据库文件 | 建目录失败 | `shader cache database: create directory failed for "<路径>": errno = <码>` |
| 分片 | 上限下调 | `shader cache database: requested part size <请求值> bytes, using <采用值> bytes: Windows file offsets are 32-bit` |
| gallium panfrost | 取不到模块标识 | `panfrost: disk cache not opened for screen <屏>: the last write time of the module that contains panfrost_disk_cache_init is unavailable (GetLastError = <码>); shaders on this screen are not cached` |
| PanVK | 取不到模块标识 | `panvk: disk cache not opened for physical device <设备>: the last write time of the module that contains init_shader_caches is unavailable (GetLastError = <码>); shaders on this device are not cached` |
| zink | 取不到模块标识 | `zink: disk cache not opened for screen <屏>: the last write time of the module that contains disk_cache_init is unavailable (GetLastError = <码>); shaders on this screen are not cached` |

## 统计行

`MESA_SHADER_CACHE_SHOW_STATS` 为真时，拆缓存写一行命中与未命中数：

```
MESA: info: disk shader cache:  hits = <命中数>, misses = <未命中数>
```

- 每拆一个缓存对象写一行；一个进程建了多个设备、多个屏时各有一行。
- 命中数包含 `disk_cache_get` 成功取回值，未命中数包含取不到值与任何查失败；两类都不写原因行。
