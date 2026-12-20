# 日志的参考

上级：[日志](README.md)。

## 接口

| 接口 | 调用方 | 说明 |
|---|---|---|
| `d3d12_log(fmt, ...)` | 全部模块 | 写一行关键行；打开日志文件后的第一行或距前一次写盘满 250 ms 时写盘（`d3d12_log_rules.h` 的 `d3d12_log_flush_due`） |
| `d3d12_log_error(fmt, ...)` | 全部模块 | 写一行错误行，立即写盘 |
| `d3d12_log_verbose(fmt, ...)` | 全部模块 | 详细开关打开时写一行详细行 |
| `D3D12_LOG_ONCE(key, fmt, ...)` | 全部模块 | 同一调用点（展开处的函数名）、同一 `key` 只写第一次，之后计数；`key` 按内容比较，登记时复制，可以是运行时拼出的串 |
| `d3d12_log_once(func, key, fmt, ...)` | 全部模块 | 与 `D3D12_LOG_ONCE` 相同，调用点名由调用方给出（例如运行时的入口名）；`func` 同样按内容比较、登记时复制 |
| `d3d12_log_first_wanted(func, key, &key_line)` | 组织参数代价大的行（堆与资源两个入口的入参行把整份描述写成文本） | `d3d12_log_first` 的"先判、再格式化"形式：登记一次，回这次要不要写；要写时 `key_line` 为真写关键行（`d3d12_log`）、为假写详细行（`d3d12_log_verbose`）。回 0 时调用方不组织参数 |
| `d3d12_log_first(func, key, fmt, ...)` | 建立行、销毁行与答复行一类反复出现的行（命令列表、命令池、录制器、查询堆、命令签名、栅栏、屏障、资源的两种答复） | 与 `d3d12_log_once` 共用登记表：第一次（或登记失败）写关键行，之后详细开关打开时写详细行、关闭时只计数，汇总行仍列出次数。应用会建大量同类对象，这类行只在第一次写成关键行 |
| `d3d12_process_basename(out, size, err)` | 日志模块、开关与放行 | 本进程 exe 的文件名：`GetModuleFileNameW` 换成 ANSI 代码页，`\` 与 `/` 都算分隔符。成功返回 1；取不到、超过 `MAX_PATH` 或换不成 ANSI 时写 `unknown`、返回 0，`err` 不为空时写出错误码 |
| `d3d12_log_verbose_enabled()` | 全部模块 | 返回详细开关的当前值，供调用方决定是否组织详细行的参数 |
| `d3d12_log_summary(where)` | 适配器入口 | 写计数汇总，`where` 写触发汇总的位置，例如 `CloseAdapter`；一行装不下时拆成续行（见日志行一节） |
| `d3d12_log_count(func, key)` | 全部模块 | 只登记、不写行（键的比较与复制同上）：同一调用点与同一原因的次数加一，返回含本次在内的累计次数，汇总中仍然列出；登记失败（内存分配失败）时返回 0，调用方按"未计数"处理并仍然写出全文。用于"前 N 次写全文，之后只计数"一类的调用方 |
| `d3d12_log_side_path(out, size, suffix)` | 全部模块 | 生成与日志文件同目录的旁路文件路径 `C:\rock5t\tmp\d3d12umd-<进程号>-<suffix>`，只生成路径字符串，不建文件；装不下时返回 0 并置空串 |

- 格式串按 `printf` 的规则。单行超过 1024 字节时截断，并在行末写 `...`。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `RK_D3D12_VERBOSE` | 进程的环境变量 | `1` 为开，其它值不算 | 不设 | 第一次写日志时读，之后每 5 s 复核 |
| `rk_d3d12_verbose.txt` | `C:\rock5t\tmp\` | 文件存在且不是目录即开 | 不存在 | 同上 |

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `d3d12umd log open pid=<进程号> start=<进程创建时刻> exe=<进程名> verbose=<0\|1> cap=<字节数>` | 日志文件的第一行。`start` 是 `GetProcessTimes` 的创建时刻（`FILETIME`，100 ns 为单位，十进制），与进程号一起认出文件是不是本进程写的 | 本进程第一次写日志；驱动 DLL 重新装载后再写一行（接在末尾） |
| `verbose switch <on\|off> (source <env\|file\|none>), cap=<字节数>` | 详细开关变化 | 每 5 s 复核时发现开关变化 |
| `log cap reached (<字节数> bytes), further lines dropped` | 达到大小上限 | 写入会超过上限时，仅写一次 |
| `log once registry: out of memory registering <函数名>:<key> with <n> keys registered; lines with keys that are not registered are written every time and not counted` | "只写一次再计数"的登记表分配内存失败，这个键没有登记；`<n>` 是已登记的键数 | 同一进程只写一次 |
| `summary <where>: <调用点> x<次数>; ...` | 计数汇总的第一行 | `d3d12_log_summary` 被调用且有计数大于 1 的调用点 |
| `summary <where> (continued): <调用点> x<次数>; ...` | 计数汇总的续行 | 一行的正文预算装不下下一条时，先写出本行，再开续行接着列；每条只出现在一行里，不截断 |

- `<调用点>` 写成 `<函数名>:<key>`，例如 `d3d12_get_caps:unknown type`。
