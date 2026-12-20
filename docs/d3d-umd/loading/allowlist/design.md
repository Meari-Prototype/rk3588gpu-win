# 拒绝名单的设计

本文件写名单为什么由驱动自己读、语法与判定怎样分层、为什么每次重读。名单的语法、判定次序与用法见 [README.md](README.md)。

## 概述

名单分两层：`UmdPolicy.h` 里的纯函数负责语法与判定，`X3Smoke.cpp` 的放行门负责读文件、读环境变量、调判定、写日志。两层之间的输入是四段原文（`RK_UMD_DENY`、`rk_umd_deny.txt`、`RK_UMD_ALLOW`、`rk_umd_allow.txt`）与总开关的结果，输出是一个 `DenyResult`：是否放行、命中的来源。判定结果用完即弃，不存。

## D3D-LOAD-ALLOW-SCAN 名单语法与条目扫描

### 流程

1. `ScanList` 按 `;` 与换行拆条目，去掉首尾空格与制表符。
2. 条目以 `#` 开头时，丢弃这一行余下的部分，含后面的 `;`。
3. 条目以 `!` 开头时记下前缀，余下部分按同样的规则解析；空条目与光杆 `!` 跳过。
4. 条目是单独一个 `*` 时置通配标志，放在路径里的 `*` 不算通配。
5. 其余条目按文件名比较：取最后一个 `\` 或 `/` 之后的部分，不区分大小写。

`NormalizeFileText` 在读文件后规整编码：去掉 UTF-8 BOM；UTF-16LE 窄化成 ASCII，非 ASCII 字符换成 `?`。`X3Smoke.cpp` 的 `x3_read_dll_file` 最多读 8191 字节，环境变量达到 2048 字节时整条不算。

### 并发与加锁

- 不持锁：输入是不可变的字符串副本，输出写在调用方的栈上。
- 两个 `OpenAdapter` 可能在不同线程上同时进入，各读各的副本（`[推断]`）。

## D3D-LOAD-ALLOW-EVAL 判定与放行门

### 触发条件

当运行时调 `OpenAdapter10` 或 `OpenAdapter10_2` 时，放行门在接口版本检查之前运行。

### 流程

1. `GetModuleFileNameA` 取进程自己的路径，取文件名部分作为进程名。取不到时拒绝，日志写 `REFUSE process <GetModuleFileName failed gle=…>`。
2. 读 `RK_UMD_DENY`、`RK_UMD_ALLOW`（环境变量）与两份 DLL 同目录的名单文件。
3. 每个进程第一次读名单时报一次 `denylist file …`（条目数或 `not found`），旧名单在场时另报一行 `legacy allowlist present: …`。
4. `x3_kill_switch` 判总开关，返回结果与起作用的那一处。
5. `EvaluateDeny` 按总开关、`*`、进程名、来源次序判定。
6. 放行时写 `ACCEPT process <名> (default)`，并安装中止钩子；拒绝时写 `REFUSE process <名> (deny: <来源>)`，总开关那一类另写起作用的一处。

### 并发与加锁

- 进程内只有三个限频计数与一个"名单文件已报过"的标志，都不参与判定。
- 判定不持锁，也不调用除取自身路径、读文件、查环境变量、查文件属性以外的系统服务。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 名单由驱动自己读文件 | 不改系统环境变量与注册表；换包或卸载即失效；ssh 上去改一个文件就能改行为 | 系统环境变量；注册表值 | `X3Smoke.cpp` 的 `x3_read_dll_file` |
| 判定写成不依赖 Windows 头文件的纯函数 | 能在电脑上单测，语法问题不用上开发板才发现 | 直接写在放行门里 | `UmdPolicy.h` 的 `EvaluateDeny`；`UmdPolicy_test.cpp` |
| 缺省放行，按拒绝名单拦 | 所有进程缺省使用 GPU，只拦已知出问题的进程；桌面常用程序不再需要逐个加名单 | 缺省拒绝，按允许名单放行 | 缺省可用的取舍：只拦已知出问题的进程 |
| 旧允许名单仍会读，只认拒绝条目 | 开发板上旧的恢复操作（写 `!*`）与测试脚本里的 `RK_UMD_ALLOW=...` 不因换驱动失效或误拦；放行条目反正不再有作用 | 停读旧名单（旧恢复操作失效）；按旧语义读（缺省拒绝，违背现行做法） | 旧恢复操作与测试脚本的兼容要求 |
| 每次打开适配器都重读文件 | 改完名单对下一次打开适配器生效，不用重装、不用重启 | 进程内缓存第一次的结果 | `X3Smoke.cpp` 的 `d3d10umd_process_allowed`；`tools/board/set-allow.ps1` |
| 只比文件名，不区分大小写 | 系统给的是 exe 全路径；写名单的人可能带路径；Windows 文件名不区分大小写 | 比全路径 | `UmdPolicy.h` 的 `NameEq` |
| `*` 与总开关排最前，能拒 dwm | 恢复开关要能停用整个驱动：GPU 是唯一显示适配器时 dwm 被拒就没有合成器，停用必须拦得住它 | 名单点名的进程才拦 | `UmdPolicy.h` 的 `EvaluateDeny`；`tools/resident-recover.ps1` |
| 文件原文先规整编码 | Windows PowerShell 5 的 `Out-File` 缺省写 UTF-16，带 BOM 的第一条对不上 | 要求写文件的人自己保证 ASCII | `UmdPolicy.h` 的 `NormalizeFileText` |
| 拒绝时返回 `E_FAIL` | 与既有的接口版本拒绝同型，运行时按一次失败的 `OpenAdapter` 处理 | 返回成功、在建设备时再失败 | `Adapter.cpp` 的 `OpenAdapter10` |
| 放行的进程都装中止钩子，按有无 stderr 决定重定向 | 中止钩子要能记下断言文字；没有 stderr 的进程里 `_wassert` 写进无效句柄，日志只剩栈。有 stderr 的进程不动它的 stderr | 一律重定向；一律不重定向 | `X3Smoke.cpp` 的 `d3d10umd_process_allowed`、`Debug.cpp` 的中止钩子 |

## 缺省名单里放哪些进程

缺省拒绝名单只列"记录里确认用本驱动会出问题、未解决"的进程。被拒的进程改用 WARP：速度较慢，画面正确。解决一项就删一项，名单不留已解决的进程。

现在没有条目，缺省名单只有注释头。加条目的做法与两份名单必须一致的要求见 [README.md](README.md#缺省名单的内容)。

## 边界情况

| 情况 | 行为 | 代码 |
|---|---|---|
| 取不到进程自己的路径 | 拒绝，日志写 `REFUSE process <GetModuleFileName failed gle=…>` | `X3Smoke.cpp` 的 `d3d10umd_process_allowed` |
| 环境变量超长（达到 2048 字节） | 当作没有环境变量条目 | 同上 |
| 拒绝名单文件打不开 | 只按环境变量、旧名单与总开关判 | 同上 |
| 拒绝名单与旧名单同时命中 | 都拦；来源记先到那处（env → file → legacy-env → legacy-file） | `UmdPolicy.h` 的 `EvaluateDeny` |
| 旧名单里只有放行条目 | 全部忽略，缺省放行不受影响；每个进程第一次读名单记一行说明 | `UmdPolicy.h` 的 `DenySourceName`；`X3Smoke.cpp` 的 `d3d10umd_process_allowed` |
| 条目里带 `#` 但不在开头 | 整串当进程名，不匹配任何进程 | `UmdPolicy.h` 的 `ScanList` |
| 同一条目在环境变量与文件里都写 | 结果相同；来源记环境变量 | `UmdPolicy.h` 的 `EvaluateDeny` |
