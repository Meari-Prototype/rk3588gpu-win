# 开关与放行的参考

上级：[开关与放行](README.md)。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `RK_D3D12` | 进程的环境变量 | `0` 为关闭开关；其它取值（含 `1`、`00`、空串）都不改变结果 | 不设（打开） | 每次 `OpenAdapter12` |
| `rk_d3d12_off.txt` | `C:\rock5t\` | 文件存在且不是目录即关闭 | 不存在 | 每次 `OpenAdapter12` |
| `rk_d3d12_off.txt` | DLL 同目录 | 文件存在且不是目录即关闭 | 不存在 | 每次 `OpenAdapter12` |
| `rk_d3d12_on.txt` | `C:\rock5t\` | 不再改变结论，只在存在时写一行说明 | 不存在 | 每次 `OpenAdapter12` |
| 驱动内名单表 `d3d12_policy_deny_table` | `d3d12_policy.cpp` 的源码 | 一行一项，`*` 或本进程名即拒绝，`;#` 之后写原因；初始为空 | 空表 | 每次 `OpenAdapter12` |
| `RK_UMD_OFF`、`C:\rock5t\rk_umd_off.txt`、DLL 同目录的 `rk_umd_off.txt` | 同 D3D 用户态驱动 | 同 D3D 用户态驱动 | 同 D3D 用户态驱动 | 每次 `OpenAdapter12` |
| `RK_UMD_DENY`、DLL 同目录的 `rk_umd_deny.txt`，旧名单 `RK_UMD_ALLOW`、`rk_umd_allow.txt` | 同 D3D 用户态驱动 | 同 D3D 用户态驱动 | 同 D3D 用户态驱动 | 每次 `OpenAdapter12` |

- D3D12 缺省打开。三处关闭开关的次序是环境变量 → 固定路径 → DLL 同目录，前面的赢，日志写第一个命中的那一处；几处都不在场即打开。
- "DLL 同目录"指实体 `rk3588gpu_umd12_arm64.dll`、`rk3588gpu_umd12_x64.dll` 或 `rk3588gpu_umd12_x86.dll` 所在的目录，与 D3D 用户态驱动是同一个 `%13%` 目录，读到的是同一份名单。
- 驱动内名单表排在关闭开关之后、共享拒绝名单之前；命中时来源串写 `deny: table`。改表要重编驱动。
- 最后两行的取值与语法见[拒绝名单的开关与日志](../../../d3d-umd/loading/allowlist/reference.md)。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `OpenAdapter12: ACCEPT process <进程名> (d3d12 on: default)` | 放行（D3D12 缺省打开） | 放行；每个进程只写第一次 |
| `OpenAdapter12: REFUSE process <进程名> (d3d12 off: env RK_D3D12=0)` | 环境变量 `RK_D3D12` 恰好 `0` | 同一进程同一原因只写第一次，之后计数 |
| `OpenAdapter12: REFUSE process <进程名> (d3d12 off: file C:\rock5t\rk_d3d12_off.txt)` | 固定路径的关闭文件存在 | 同上 |
| `OpenAdapter12: REFUSE process <进程名> (d3d12 off: file <dll dir>\rk_d3d12_off.txt)` | DLL 同目录的关闭文件存在（原因串用这个固定写法） | 同上 |
| `OpenAdapter12: REFUSE process <进程名> (deny: table)` | 驱动内名单表拦下 | 同上 |
| `OpenAdapter12: REFUSE process <进程名> (deny: <来源>)` | 共享拒绝名单拦下，来源串同 D3D 用户态驱动 | 同上；四种来源各写自己的第一行 |
| `policy: C:\rock5t\rk_d3d12_on.txt is no longer needed: D3D12 is on by default` | 旧打开文件存在，结论不受影响 | 每个进程只写第一次 |
| `OpenAdapter12: REFUSE process <进程名> (deny: switch, <哪一处>)` | 总开关拦下，写出触发的那一项（`env RK_UMD_OFF=1` 或文件路径） | 同上 |
| `OpenAdapter12: REFUSE process <GetModuleFileName failed gle=<错误码>> (cannot read the process name: refuse)` | 取不到本进程的 exe 路径，按拒绝处理 | 取不到进程名时（罕见），每个进程只写第一次 |
| `denylist file <路径>: <N> entries` | 读到的拒绝名单文件与有效条目数 | 每个进程第一次读名单 |
| `denylist file <路径>: not found (gle=<错误码>)` | 名单文件打不开 | 同上；两种结果只报第一次读到的那个 |

- 拒绝行与放行行都是关键行，写完即写盘。计数以日志模块的"调用点 + 原因"为键（见[日志](../logging/reference.md)的 `D3D12_LOG_ONCE`）。
- `denylist file` 的两种结果共用一行名额：进程内只报第一次读到的那个，之后名单文件变了不再报，重新打开适配器要看结果时以判定行为准。
