# 时间戳频率与校准的测试

本文件写时间戳频率与当前计数在电脑上的单测与上板时要核对的项。取值来源见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-QUE-QUEUE (object)`、`D12-QUE-QUEUE` 与 `D12-PVK-API` 两行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

## 单测的用例

| 文件 | 分组 | 覆盖的内容 |
|---|---|---|
| `tests/d3d12_queue_panvk_cases.c` | 时间戳 | 假 kmod 上频率为 24000000、当前计数为 1（假 kmod 的 DEV_QUERY 应答）；逻辑设备为空、`out_frequency` 为空、`out_counter` 为空各拒绝一次，拒绝时两个输出写 0 |
| `tests/d3d12_queue_test.c` | 建成行 | 三类队列的建成行都带 `timestamp frequency 24000000, counter 4242`，两项来自假后端；每次建队列读一次时间戳 |
| `tests/d3d12_queue_test.c` | 取不到 | 假后端的时间戳一项注入失败时队列仍然建成，建成行两项写 0，并写一行"时间戳频率与计数取不到"，原因行写出后端项返回假；拆队列后计数回到基线 |
| `tests/d3d12_panvk_api_test.c`、`.cpp` | 接口 | `panvk_d3d12_internal_timestamp_info` 按声明的签名装进函数指针，C 与 C++ 各解析一次 |

- 假 kmod 的频率与计数取开发板实测的 DEV_QUERY 应答（频率 24000000、计数 1）；假后端的取值与它区分开，用来确认前端建成行的两项确实经过后端表。
- 建成行由日志收集器核对；每个用例开头清空日志与计数，因此"只写一次再计数"不影响逐条核对原因行。

## 开发板上的检查

时间戳入口在设备建成之后可走：`d3d12probe -queue` 的 `que_ts` 子测试核对时间戳入口的回答与计数：

- 每个队列的 `GetTimestampFrequency` 大于 0，且与建成行的 `timestamp frequency` 相同。
- 同一队列隔 100 ms 两次 `GetClockCalibration`：GPU 计数差按频率折算的时长与 CPU 计数差按 QPC 频率折算的时长相差不超过 1%。
- 复制队列取不到时间戳时打 `SKIP` 与 `hr`，不判：复制队列的时间戳能力由 1069 报 `FALSE`，归 `D12-CMD-TSQ`。

判据见[测试与回归](../../testing/README.md)。每次 `pfnDestroyDevice` 的未释放行里 `contexts` 与 `sync objects` 应为 0。
