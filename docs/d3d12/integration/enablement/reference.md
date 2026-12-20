# 缺省开放与等级上限的参考

上级：[缺省开放与等级上限](README.md)。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `RK_D3D12` | 进程的环境变量 | `0` 关闭 D3D12；其它取值（含 `1`、`00`、` 0`、`true`）都不改变结果 | 不设（打开） | 每次 `OpenAdapter12` |
| `rk_d3d12_off.txt` | `C:\rock5t\` 或 DLL 同目录 | 文件存在且不是目录即关闭 | 不存在 | 每次 `OpenAdapter12` |
| `rk_d3d12_on.txt` | `C:\rock5t\` | 不再改变结论；存在时写一行说明 | 不存在 | 每次 `OpenAdapter12` |
| `RK_D3D12_LEVEL` | 进程的环境变量 | `core`、`generic`、`11_0`；其它取值按不设处理并写一行原因 | 不设（上限 `11_0`） | 每次 `OpenAdapter12` 读一次，最终等级在硬件事实填好后算一次 |
| `rk_d3d12_fl11_off.txt` | `C:\rock5t\` 或 DLL 同目录 | 文件存在且不是目录即把上限压到 `1_0_CORE`；两处都在场时固定路径优先 | 不存在 | 同上 |
| 驱动内名单表 | `d3d12_policy.cpp` 的 `d3d12_policy_deny_table` | 一行一项，`*` 或本进程名即拒绝；`;#` 之后写原因 | 空表 | 每次 `OpenAdapter12`；改表要重编驱动 |

- 关闭开关的次序是环境变量 → 固定路径 → DLL 同目录，第一个命中的决定原因串。等级上限几处同时在场取最低。
- 关闭开关与名单的详细语法、来源串与共享名单见[开关与放行](../../loading/policy/reference.md)；等级取值与 1007、1074 的回答见[能力回答](../../loading/caps/reference.md)。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `OpenAdapter12: ACCEPT process <进程名> (d3d12 on: default)` | 缺省打开，放行 | 放行；每个进程只写第一次 |
| `OpenAdapter12: REFUSE process <进程名> (d3d12 off: env RK_D3D12=0)` | 环境变量关闭 | 同一进程同一原因只写第一次 |
| `OpenAdapter12: REFUSE process <进程名> (d3d12 off: file C:\rock5t\rk_d3d12_off.txt)` | 固定路径的关闭文件 | 同上 |
| `OpenAdapter12: REFUSE process <进程名> (d3d12 off: file <dll dir>\rk_d3d12_off.txt)` | DLL 同目录的关闭文件 | 同上 |
| `policy: C:\rock5t\rk_d3d12_on.txt is no longer needed: D3D12 is on by default` | 旧打开文件存在 | 每个进程只写第一次 |
| `OpenAdapter12: adapter … caps level=<等级> source=<来源> …` | 适配器打开的关键行，含最终等级与上限来源 | 每次打开适配器一行 |
| `caps switch: RK_D3D12_LEVEL="<原文>": unknown value, ignored (accepted: core, generic, 11_0; the level stays <档>)` | 等级开关取值不被接受，按不设处理 | 只写第一次，之后计数 |

## 回退步骤

1. 只让某一个进程不用 D3D12：设该进程的 `RK_D3D12=0`。系统启动、设不了环境变量的进程用关闭文件。
2. 整个机器回退到不带 D3D12 的行为：建 `C:\rock5t\rk_d3d12_off.txt`。恢复时删掉它。
3. 只把等级降回核心级：建 `C:\rock5t\rk_d3d12_fl11_off.txt`，或设 `RK_D3D12_LEVEL=core`。恢复时删掉文件或去掉环境变量。
4. 每次改动都要重启要生效的进程（`OpenAdapter12` 每次重新读开关）。
5. 回退后核对日志：`d3d12umd-<进程号>.log` 里的 `OpenAdapter12` 行应出现 `d3d12 off: <哪一处>` 或 `caps level=... source=file ...`。
