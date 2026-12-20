# 固件读取与解析的参考

本文件写注册表开关、装载结果结构、解析错误码和日志行。镜像格式见 [platform.md](platform.md)。

- 文档号：`KMD-FW-LOAD`。

## 注册表开关

开关在服务键 `Parameters` 下，`StartDevice` 读一次。

| 名称 | 类型 | 缺省值 | 生效时机 |
|---|---|---|---|
| `FirmwarePath` | REG_SZ | `INF` 不写；升级时由 `DelReg` 删除旧包留下的值 | 只在 `StartDevice` 读一次。值是别的路径时按覆盖读取；没有这个值，或值等于旧缺省路径时，驱动先读服务键 `ImagePath` 目录里的 `mali_csffw.bin`，读不出再退回旧路径 |

- 值是 NT 路径，不用盘符；驱动不展开环境变量。
- 路径缓冲上限 260 个 `WCHAR`。
- 固件文件随驱动包装进驱动库 `%13%`，与 `rk3588gpu.sys` 同目录。驱动取服务键 `ImagePath` 的目录再拼文件名，因此不依赖 `INF` 写死的路径。
- 旧包可能留下 `\SystemRoot\System32\drivers\rk3588gpu\mali_csffw.bin` 这个值。驱动把它当作"没有覆盖"，仍读驱动库那份；驱动库那份读不出时才读它。
- 未验证：驱动库那份读不出时的退回顺序与日志行，以及装包时 `DelReg` 是否真正删除旧值。
- 回到 D0 的冷路径不读这个开关，见 [固件重载](../reload/README.md)。

## 装载结果结构

旧的 FW_LOAD 接口已退役，诊断码 `FW_LOAD` 恒返回"不支持"。装载在 bringup 内部完成，结果结构 `RK3588GPU_FW_LOAD_OUT` 仍在使用。

| 字段 | 含义 |
|---|---|
| `Result.Status`、`Result.Step`、`Result.ElapsedUs` | 状态、停在哪一步、耗时 |
| `VersionMajor`、`VersionMinor`、`VersionHash` | 文件头里的版本与哈希 |
| `SectionCount` | 段表条目数，最多 16 |
| `PtRootPhys` | AS0 页表根物理地址 |
| `PoolUsed` | 装载后池中已用的字节数 |
| `BuildInfo[64]` | `git_sha: ` 之后的字符串，最长 63 字节加结尾 0 |
| `Section[i]` | 每段的 flags、MCU VA 范围、数据长度、首物理地址、是否装载 |

旧的输入结构是 16 字节头加镜像本身，长度必须正好等于 `16 + Size`；驱动不再读取它。

## 失败回码与步码

| 步码 | 值 | 含义 | 在什么情况出现 |
|---|---|---|---|
| `RK3588GPU_STEP_STATE` | 1 | 状态不对，什么都没做 | 硬件状态不是 `ON` |
| `RK3588GPU_STEP_FW_PARSE` | 8 | 固件镜像被拒绝 | 解析失败；读文件失败也用它（资源不足除外） |
| `RK3588GPU_STEP_FW_ALLOC` | 9 | 池或缓冲不可用 | 池分配失败、页分配失败、读文件时分配失败 |
| `RK3588GPU_STEP_FW_MAP` | 10 | 建不了 MCU 页表 | 页表初始化或映射失败（非资源不足） |
| `RK3588GPU_STEP_AS_ENABLE` | 11 | AS0 更新命令未完成 | 使能 AS0 超时 |

| 状态码 | 出现条件 |
|---|---|
| `STATUS_INVALID_DEVICE_STATE` | 硬件状态不是 `ON` |
| `STATUS_INVALID_IMAGE_FORMAT` | 解析失败 |
| `STATUS_INSUFFICIENT_RESOURCES` | 池、页或缓冲分配失败 |
| `STATUS_INVALID_BUFFER_SIZE` | 文件为空或超过 4 MiB |
| `STATUS_INVALID_PARAMETER` | 入口的路径为空，或 IRQL 不是 `PASSIVE_LEVEL` |
| `STATUS_IO_TIMEOUT` | AS0 使能超时 |

## 解析错误码

解析器返回 `CSF_OK`（0）或下列错误码。原因串放在 `Info->Error`，出错偏移放在 `Info->ErrorOffset`。

| 码 | 值 | 含义 |
|---|---|---|
| `CSF_E_TRUNCATED` | 1 | 文件比文件头或 entry 说的短 |
| `CSF_E_MAGIC` | 2 | 文件头魔数不对 |
| `CSF_E_VERSION` | 3 | 文件头主版本不是 0 |
| `CSF_E_ALIGN` | 4 | entry 偏移或长度不是 4 的倍数 |
| `CSF_E_ENTRY` | 5 | entry 越界、长度小于 4，或 build info 头太短 |
| `CSF_E_SECTION` | 6 | 段头字段不合理 |
| `CSF_E_FLAGS` | 7 | 段带了不支持的 flags |
| `CSF_E_SHARED` | 8 | 0x04000000 的段没带 SHARED，或找不到共享段 |
| `CSF_E_TOO_MANY` | 9 | IFACE entry 超过 16 个 |
| `CSF_E_OVERLAP` | 10 | 两个要装载的段 VA 重叠 |
| `CSF_E_UNKNOWN` | 11 | 不认识又不带 OPTIONAL 的 entry 类型 |

## 日志行

前缀 `fw:`，行首紧跟时间戳的字符是级别（`D` 调试、`I` 信息、`W` 警告、`E` 错误）。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `fw: reading <路径>` | I | 开始读固件文件 |
| `fw: <路径> is <N> bytes (allowed 1..4194304)` | E | 文件为空或超过 4 MiB |
| `fw: cannot read <路径>: status 0x…` | E | 打开、查询大小或读文件失败 |
| `fw: <路径> is not usable (status 0x…): falling back to <路径>` | W | 驱动库目录的副本读不出，改读 `FirmwarePath` |
| `fw: firmware not found: tried <路径> (status 0x…) and <路径> (status 0x…)` | E | 驱动库目录与 `FirmwarePath` 两处都读不出；只在先试过驱动库目录时写这一行，汇总两次的路径与状态码 |
| `fw: no FirmwarePath override and the service ImagePath is not readable (status 0x…): using <路径>` | W | 没有覆盖，但读不出服务键 `ImagePath`；不找驱动库目录，直接读旧缺省路径 |
| `fw: no FirmwarePath override and the service ImagePath "<路径>" gives no directory (empty, no separator, or the result is longer than <N> characters): using <路径>` | W | 没有覆盖，`ImagePath` 拼不出驱动库目录里的固件路径（为空、没有分隔符，或拼出的路径超过 `<N>` 个字符，`<N>` 是路径缓冲的上限）；直接读旧缺省路径 |
| `fw: replacing the previous host-side image copy (<N> bytes) with the file just read (<N> bytes)` | I | 设备已有主机侧镜像副本时，先释放旧副本，再改用这次读入的文件；前一个 `<N>` 是旧副本的长度，后一个是新文件的长度 |
| `fw: load refused: HwState <状态名>, image <地址> (<N> bytes)` | E | 装载被拒：硬件状态不是 `ON`，或没有镜像副本（`image` 为 0）；返回 `STATUS_INVALID_DEVICE_STATE`，步码 `RK3588GPU_STEP_STATE` |
| `fw: reloading from the host-side image copy (<N> bytes, no file I/O)` | I | 回到 D0 时从 `StartDevice` 读入的镜像副本重新装载，不读文件 |
| `fw: cannot reload from the host-side image copy: <原因> (image <地址>, <N> bytes, loaded <0\|1>); D0 does no file I/O, stop and start the device to read the file again` | E | 回到 D0 时不能从副本重装。`<原因>` 是 `no image copy`（没有副本）、`image copy is empty`（副本长度为 0）或 `sections still loaded`（段仍装着，要先经拆除收回）；返回 `STATUS_INVALID_DEVICE_STATE`，要停止再启动设备才会重新读文件 |
| `fw: all sections reloaded from the image copy` | I | MCU 运行过之后再次启动固件（慢复位）时，先清缓存，再把全部要装载的段重新清零并从镜像副本拷入初始数据 |
| `fw: entry @<偏移> IFACE flags <f> va <a>-<b> data <o>+<n> load/skip` | D | 每个 IFACE entry 一行，跳过时带 `(PROT)` 或 `(empty)` |
| `fw: entry @<偏移> type <t> size <n>[ optional]` | D | 每个非 IFACE entry 一行 |
| `fw: image <N> bytes, header <maj>.<min> version_hash <h>, <e> entries, <s> sections, load 0x<n> bytes, git_sha '<sha>': <原因> (offset 0x<o>)` | I 或 E | 解析结果汇总；`ok (offset 0x0)` 表示通过 |
| `fw: sec<k> gva=<va> size=<n> flags=<f> attr=<a> data=<o>+<n> pa=<pa>` | I | 一个段已分配并映射，给出 PTE 属性与物理地址 |
| `fw: <n> L3 pages mapped, <t> table pages, pool used 0x<u> of 0x<s> (WC\|NOCACHE)` | I | 页表页数、映射页数、池用量与池属性 |
| `fw: AS0 is UNMAPPED (disabled after an AS0 page fault or an MCU bus fault in a failed FW_START): tear the firmware down and load it again first` | E | 上一次启动失败时因 AS0 页错误或 MCU 地址空间上的 GPU 总线错误把 AS0 置成了 `UNMAPPED`，本次启动被拒；先拆除固件再重新装载 |
| `fw: BROKEN: host-side firmware image copy (<N> bytes) freed; pool and page tables still kept` | W | 拆除时只释放镜像副本，池与页表留给重启 |
| `fw: host-side firmware image copy (<N> bytes) freed (device released)` | I | 设备拆除时释放镜像副本 |

`StartDevice` 之后还有一行 bringup 汇总，给出固件版本、段数与 build info。池与页表分配失败时的日志前缀是 `mem:`，见 [固件地址空间](../address-space/README.md)。
