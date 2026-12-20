# 压力循环与启动注入的参考

本文件写 `stress.ps1` 与 `startfail.ps1` 的参数、步骤、判据、输出行与输出文件。

- 文档号：`TST-BRD-STRES`。

## stress.ps1 的参数

| 参数 | 取值 | 说明 |
|---|---|---|
| `-Package` | 驱动包目录，必填 | 从中取 `kmtsmoke-arm64.exe`、`vulkan\vkgfx.exe` 与 `vulkan\vkcompute.exe` |
| `-Minutes` | 分钟，缺省 30 | 到时间后不再开始新的步骤 |
| `-Log` | 文件，缺省 `C:\rock5t\tmp\stress.txt` | 汇总日志，每次运行覆盖 |

- 程序路径都从 `-Package` 推出来（`tools/board/stress.ps1`）。
- 日志在开始时用新内容覆盖。

## 一轮的五个步骤

一轮五步，按表内顺序运行。每步开始前查一次时间。

| 步骤 | 命令 | 内容 |
|---|---|---|
| `smoke-c8` | `kmtsmoke-arm64.exe -Timeout 5000 -Contexts 8 -Submits 16` | 8 个上下文各提交 16 次 |
| `vkgfx-2048` | `vulkan\vkgfx.exe -s 2048 -t 20000` | 2048 边长的离屏目标，8 项图形测试 |
| `vkcompute` | `vulkan\vkcompute.exe -t 10000` | 计算测试 |
| `smoke-long` | `kmtsmoke-arm64.exe -LongMs 3000` | 长任务中途抢占，长包目标 3 秒 |
| `smoke-busy` | `kmtsmoke-arm64.exe -Contexts 12 -BusyMs 200 -Duration 20` | 12 个上下文忙等 200 ms，约 20 秒 |

- `-LongMs` 取 500～60000 ms。测试内容见[长任务中途抢占的测试](../../../kmd/scheduling/preemption/testing.md)（`tools/kmtsmoke.c` 的参数解析）。
- `-BusyMs` 让每次提交先等一个放行字，主机 N ms 后放行；`-Duration` 按秒继续运行。
- `vkgfx` 的 `-s` 是边长，取 16～2048 且为 8 的倍数；`-t` 是超时毫秒（`vkgfx.c` 的参数解析）。

## stress.ps1 怎样算通过

- 一步通过要同时满足三条：退出码 0、输出没有 `RESULT FAIL`、输出没有 `fail=<非 0>`。
- 脚本不要求 `RESULT PASS`。末行 `RESULT INFO` 且退出码 0 也算这一步通过。
- 一步失败时，日志追加一行 `FAIL <时刻> <步骤> exit <退出码> -> <文件>`。
- 失败步骤的全文写到 `<日志名去掉 .txt>-fail<累计失败数>-<步骤名>.txt`，与日志同目录。
- 日志另追加输出里含 `FAIL`、`long_summary`、`long_counters` 的行。
- 一次运行通过看日志末行 `stress done <时刻> runs <次数> fails 0`。
- `runs` 数的是步骤执行次数，不是圈数：一轮五步。
- 失败不停止运行，运行到时长结束才停止。
- 脚本不给测试程序设超时，程序停止响应时脚本一直等待。
- 控制台最后一行是 `RESULT runs=<次数> fails=<次数>`。这一行不写进日志。

## stress.ps1 的日志行

- 第一行写开始时刻、时长与包路径，例如 `stress start <时刻> minutes 30 package <包目录>`。
- 失败行写时刻、步骤名、退出码与失败输出文件，例如 `FAIL <时刻> smoke-long exit 1 -> C:\rock5t\tmp\stress-fail1-smoke-long.txt`。
- 失败行下面是失败输出里的判据行，例如 `RESULT FAIL mode=longpreempt fails=1`（开发板实测）。
- 末行写结束时刻、步骤次数与失败次数，例如 `stress done <时刻> runs 280 fails 0`。

## startfail.ps1 的参数

| 参数 | 取值 | 说明 |
|---|---|---|
| `-Smoke` | `kmtsmoke-arm64.exe` 路径，必填 | 恢复后运行一次，判设备能正常提交 |
| `-Points` | 注入点列表，缺省 1～10 | 逗号或空白分隔；非法值退出 2 |
| `-Cycles` | 每个点运行几轮，缺省 1 | 大于 1 时另记泄漏指标 |
| `-Out` | 输出目录，缺省 `C:\rock5t\tmp\startfail` | 不存在时新建 |
| `-Broken` | 开关 | 注入值再加 `0x100`，让撤销进 `BROKEN` |
| `-InstanceId` | 设备实例，缺省 `ACPI\RKCP3005\0` | 设备操作的对象 |
| `-Service` | 服务名，缺省空 | 空时取设备属性，取不到用 `rk3588gpu` |
| `-LogFile` | 内核日志，缺省 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` | 按字节偏移取新增段 |
| `-TimeoutSec` | 等设备状态的秒数，缺省 60 | 等失败用；恢复先等 20 秒重启，改停用/启用后再用它 |

- 必须在管理员身份的 pwsh 7 里运行，否则退出 2。
- `-Points` 按字符串数组接收，脚本再按逗号与空白拆开转数。`pwsh -File` 会把 `2,5,8` 当一个字符串传入。
- 开始前如果 `StartFailAt` 已在，脚本先删掉并记一行 `WARN`。
- 开始前设备不是 OK 时，脚本先恢复设备；恢复不了则输出 `RESULT points=0 …`，退出 1。

## 一个注入点的一轮

1. 记下内核日志文件的当前长度。
2. 在 `current.txt` 写当前阶段与注入值。
3. 写注册表 `StartFailAt`。
4. 重启 GPU 设备，等设备进入失败状态并保持 2 秒。
5. 删掉 `StartFailAt`，等 2 秒让日志落盘。
6. 取日志新增段与持久状态键里的 `SavedLog`（服务键下与 `Parameters` 并列的子键），分别存 `inject.log` 与 `savedlog.txt`。
7. 从日志里取注入行、`unwind done` 行、`ddi: StartDevice` 行、`remove device: done` 行与 `BROKEN` 行。
8. 统计撤销错误，写 `unwind-errors.txt`。
9. 恢复设备：先 `/restart-device`，20 秒内不 OK 时改用 `/disable-device` 加 `/enable-device`。
10. 等 3 秒，运行一次 `kmtsmoke`，存 `smoke.txt`。
11. 取恢复段日志，存 `recover.log`。
12. 写 `result.txt`，把该轮的结果加到 `summary.txt`。

- 一个点恢复不了时，后面的点跳过并记为失败。
- 脚本正常退出与 Ctrl+C 时都会删 `StartFailAt`，必要时再恢复设备。

## startfail.ps1 怎样算通过

一轮要同时满足下表五条。

| 字段 | 条件 |
|---|---|
| `failed_as_expected` | 日志有注入行、设备非 OK、`unwind done` 的状态码等于该点预期、`HwState` 为 `OFF`（`-Broken` 时为 `BROKEN`） |
| `unwind_errors=0` | 注入行之后没有多余的 `E` 行、`TIMEOUT` 行与 `BROKEN` 行 |
| BROKEN 行 | 有 `BROKEN: start device failed` 行当且仅当 `-Broken` 且该点能走成 BROKEN |
| `recovered=1` | 设备 OK、恢复段有 `start device: OK (`、恢复段没有再次注入 |
| `smoke=PASS` | `kmtsmoke` 退出 0 且输出有 `RESULT PASS` |

- 撤销错误只数注入行之后的行。注入本身的失败行不计：`bringup (start device): FAILED`、`prepare hardware failed:`。
- `-Broken` 时，`BROKEN`、`reported as TIMEOUT` 与 `unwind done` 也算预期行。
- 匹配区分大小写。驱动的超时与 BROKEN 结果是大写；小写 `job timeout` 与 `+ simulated teardown timeout` 不算错误。
- 一个点的 `RESULT` 行带 `failed_as_expected`、`problem`、`unwind_errors`、`recovered`、`smoke`、`cycles` 与 `pass`。
- 全部结束时末行是 `RESULT points=<点数> pass=<数> fail=<数>`。
- 正常结束时退出码 0，不按失败点数改。结论看 `RESULT` 行。

## startfail.ps1 的输出与输出文件

`-Out` 目录里的文件：

| 文件 | 内容 |
|---|---|
| `summary.txt` | 开始头、每个点的 `CYCLE` 行与 `RESULT` 行、清理行、末行 |
| `current.txt` | 当前阶段与注入值，运行中用来查停在哪里；结束时删除 |
| `pNN-cNN\inject.log` | 注入期间新增的内核日志 |
| `pNN-cNN\savedlog.txt` | 持久状态键里 `SavedLog` 的环尾 16 KB，UTF-8 文本 |
| `pNN-cNN\unwind-errors.txt` | 撤销期间多余的 `E` 行与超时行；空文件表示没有 |
| `pNN-cNN\smoke.txt` | 恢复后 `kmtsmoke` 的完整输出 |
| `pNN-cNN\recover.log` | 恢复期间新增的内核日志 |
| `pNN-cNN\result.txt` | 该轮的状态码、HwState、PNP 状态、恢复方式与结论 |

- `SavedLog` 是驱动日志环的尾部，驱动在失败出口写入（`driver/log.c`）。
- 新增日志按字节偏移取，不读整个文件。文件轮转时先读 `.1` 的尾部。
- 一次最多取 64 MiB。
- `-Cycles` 大于 1 时，每个点另写 `METRICS point=… begin` 与 `METRICS point=… end` 两行，带池与线程数及其差值。
- 指标字段：`pool_np` 系统非分页池字节，`threads` 系统线程数，`system_handles` 系统进程句柄数，`rGPU` 与 `rRKG` 是本驱动两个池标记的字节数与未释放分配数。
- 池标记读不到时字段写 `n/a`，不影响判定。

## 注入点与预期

- 注入点 1、2、3、5 返回 `STATUS_IO_TIMEOUT`，4 返回 `STATUS_INVALID_IMAGE_FORMAT`，6、7、8 返回 `STATUS_DEVICE_HARDWARE_ERROR`，9 返回 `STATUS_DEVICE_CONFIGURATION_ERROR`，10 返回 `STATUS_INSUFFICIENT_RESOURCES`（[启动、停止与撤销的参考](../../../kmd/lifecycle/start-stop/reference.md)）。
- 脚本按同一组状态码判 `unwind done` 行，注入点的名称按驱动日志的写法。
- 点 9、10 在资源阶段，不走硬件撤销。
- `-Broken` 只对 2～8 有效。1、9、10 的撤销里没有 L2 下电，驱动记一行 `bit 8 not used`。
- `-Broken` 每个点永久占用 4 MB 连续内存到重启，不与 Driver Verifier 同用。

## 退出码

| 脚本 | 码 | 含义 |
|---|---|---|
| `stress.ps1` | 0 | 正常结束；结论看日志末行 |
| `startfail.ps1` | 0 | 正常结束，不表示所有点通过 |
| `startfail.ps1` | 1 | 开始前设备恢复不到 OK |
| `startfail.ps1` | 2 | 不是管理员；`-Points` 或 `-Cycles` 非法；`-Smoke` 不存在；注册表键不存在 |
