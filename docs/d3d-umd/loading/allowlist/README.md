---
id: D3D-LOAD-ALLOW
title: 拒绝名单
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdDeny.h
  - mesa:src/gallium/frontends/d3d10umd/common/X3Smoke.cpp
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - tools/build.ps1
  - tools/resident-recover.ps1
  - tools/board/set-allow.ps1
---
# 拒绝名单

D3D 用户态驱动缺省为所有进程工作。只有拒绝名单里的进程调 `OpenAdapter10` 或 `OpenAdapter10_2` 时被拒：驱动返回 `E_FAIL`，那个进程在本项目的适配器上无法创建 D3D 设备，由调用方决定是否改用 WARP。目录名仍叫 `allowlist`，名单文件的旧名 `rk_umd_allow.txt` 也仍能读。

## 职责

- 负责：判定哪些进程被拒；读名单与总开关；写放行与拒绝的日志。
- 不负责：名单文件装到哪里、谁生成，归[驱动包 › INF 与用户态驱动注册](../../../install/package/inf/README.md)；哪个架构的进程加载哪份 DLL，归[转发 DLL 与多架构](../forwarder/README.md)。

| 项 | 做什么 | 代码 |
|---|---|---|
| 拦住拒绝名单里的进程 | 两个 `OpenAdapter` 入口在接口版本检查之前先判名单，在名单里就返回 `E_FAIL` | `Adapter.cpp` 的 `OpenAdapter10`、`OpenAdapter10_2`；`X3Smoke.cpp` 的 `d3d10umd_process_allowed` |
| 判定写成纯函数 | 名单语法与判定次序在 `UmdPolicy.h`，不依赖 Windows 头文件，能在电脑上单测 | `UmdPolicy.h` 的 `ScanList`、`EvaluateDeny` |
| 每次打开适配器都重读 | 环境变量、两份名单文件、总开关在每次 `OpenAdapter` 各读一次，进程内不缓存 | `X3Smoke.cpp` 的 `d3d10umd_process_allowed` |
| 记一行日志说明结果 | 放行与拒绝各一行，拒绝带来源；每个进程的名单文件只报一次 | `X3Smoke.cpp` 的 `d3d10umd_process_allowed` |

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 名单语法与条目扫描 | `D3D-LOAD-ALLOW-SCAN` | 把环境变量与文件原文拆成条目，识别注释、分隔符、`!` 前缀与 `*`，规整编码，只比较文件名 | `UmdPolicy.h` 的 `ScanList`、`NameEq`、`NormalizeFileText` |
| 判定与放行门 | `D3D-LOAD-ALLOW-EVAL` | 按总开关、`*`、进程名的次序判定；读名单与总开关；写 ACCEPT 与 REFUSE 日志，安装中止钩子 | `UmdPolicy.h` 的 `EvaluateDeny`、`DenySourceName`；`X3Smoke.cpp` 的 `d3d10umd_process_allowed`、`x3_kill_switch`、`x3_read_dll_file` |

## 判定次序

从上到下第一个命中的决定结果。

| 次序 | 条件 | 结果 | 代码 |
|---|---|---|---|
| 1 | 总开关打开 | 拒绝所有进程 | `UmdPolicy.h` 的 `EvaluateDeny` |
| 2 | 拒绝名单里有 `*` | 拒绝所有进程，包括 dwm。这一条是恢复用的停用开关 | `UmdPolicy.h` 的 `EvaluateDeny` |
| 3 | 拒绝名单里有该进程名 | 拒绝 | `UmdPolicy.h` 的 `EvaluateDeny` |
| 4 | 都没命中 | 放行 | `UmdPolicy.h` 的 `EvaluateDeny` |

- 拒绝名单有两处来源，环境变量先判：环境变量 `RK_UMD_DENY`，其次 DLL 同目录的 `rk_umd_deny.txt`。旧允许名单的两处（见[旧允许名单](#旧允许名单)）排在它们之后。
- 同一步多处命中时，日志的来源记先到的那处：`env` → `file` → `legacy-env` → `legacy-file`。
- 驱动没有内置名单，也没有按调用方身份放行的标记：判定只看两处拒绝名单、两处旧名单与总开关。

## 旧允许名单

`RK_UMD_ALLOW` 与 DLL 同目录的 `rk_umd_allow.txt` 仍会读，但只认其中的拒绝条目：`!进程名` 等同拒绝名单里的进程名，`!*` 等同 `*`（来源记 `legacy-env` / `legacy-file`）。放行条目（进程名、`*`）不再有作用，每个进程第一次读名单时记一行说明。

- 目的：开发板上旧的恢复操作（写 `!*`）和测试脚本里的 `RK_UMD_ALLOW=...` 不会因为换了驱动而失效或误拦。
- 拒绝名单里 `!name`、`!*` 也仍按原样解析，意思与不带 `!` 相同。

## 名单文件

- 文件名 `rk_umd_deny.txt`，位置是**加载的那份 DLL 自己的目录**。驱动用 `GetModuleFileNameA` 取自身路径再拼文件名。四份 DLL 同目录时读的是同一个文件。
- 缺省内容由 `tools\build.ps1` 每次生成驱动包时写入。现在只有注释头，不拦任何进程。详见下面的[缺省名单的内容](#缺省名单的内容)。
- 格式：条目以 `;` 或换行分隔。条目去掉首尾空格与制表符。`#` 开头（去掉空白后）的条目是注释，这一行余下的部分整行作废，含后面的 `;`。
- 条目后面要写原因时，先写 `;` 再写 `#`：`名字 ;# 原因`。名字后面直接跟 `#` 不是注释，整行都被当成名字，拦不住任何进程，日志里的条目数却照样计入这一项。
- 只比文件名：带路径的写法取最后一个 `\` 或 `/` 之后的部分；不区分大小写。
- 空条目、光杆 `!`、以分隔符结尾的路径都不算条目，也不报错。
- 读进来先规整：去掉 UTF-8 BOM；UTF-16LE 窄化成 ASCII，非 ASCII 字符换成 `?`。Windows PowerShell 5 的 `Out-File` 缺省写出的 UTF-16 文件也能用。
- 文件最多读 8191 字节。超出部分不解析，前面的条目仍然生效。环境变量达到 2048 字节时整条不算。

## 缺省名单的内容

现在缺省名单只有注释头，没有条目，所有进程都用本驱动。

- 只有注释的名单按没有条目处理：日志写 `denylist file …: 0 entries`，进程按 `ACCEPT process <名> (default)` 放行。开发板实测：缺省包的进程日志是这两行。
- 用本驱动出问题、未解决的进程，在 `tools\build.ps1` 的 `$denyText` 与 `tools\resident-recover.ps1` 的 `$DefaultDeny` 里同时加一行，写成 `名字 ;# 原因与出处`。解决后同时删掉这一行。
- 两份必须逐字节相同：`resident-recover.ps1 -Mode umd-on` 不带 `-PackageDir` 时写回 `$DefaultDeny`，`install-resident.ps1` 按哈希比较 DriverStore 里的文件与包里的文件；每个条目的原因都写在 `;#` 之后。
- 被拒的进程改用 WARP：速度较慢，画面正确。名单只影响点名的进程；关闭 D3D11.1 接口的开关文件是固定路径，对所有进程生效。

## `*` 与 `!*`

- `*` 单独一个条目时拒绝所有进程，包括 dwm。要停用本驱动就写这一行：恢复脚本的 `-Mode umd-off` 写的就是它。写在路径里的 `*` 不是通配：`dir\*`、`*.exe` 都不匹配任何进程。
- `!*` 是同一意思的旧写法，拒绝名单与旧允许名单里都有效。
- `*`（第 2 步）排在进程名（第 3 步）之前：两个都在时结果是拒绝所有。

## 名单外的进程

- 名单外的进程缺省放行：设置、记事本、Edge、Chrome 等桌面进程都在本 GPU 上创建 D3D 设备。缺省名单没有条目时，开始菜单、快速设置、表情面板、资源管理器也用本 GPU。
- 被拒的进程：驱动返回 `E_FAIL`，运行时这次 `OpenAdapter` 失败，该适配器上无法创建设备。适配器本身照样枚举得到，`D3D11CreateDevice` 对每个功能等级都返回 `0x887a0004`（`DXGI_ERROR_UNSUPPORTED`）。开发板实测：总开关生效时探针的三个功能等级都是这个值。
- 运行时不会替进程换用别的用户态驱动。是否改用 WARP 由调用方决定。
- 被拒的进程也留下日志。日志按进程号命名，第一次写时才创建文件。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 某个进程无法创建 D3D 设备，日志只有 `REFUSE process <名> (deny: …)` | 该进程名或 `*` 在拒绝名单里 | 该进程日志的 `denylist file …` 行看条目数；`REFUSE` 行的来源（env / file / legacy-env / legacy-file）指明哪一处 | 用 `set-allow.ps1` 重写名单；重启那个进程 |
| 桌面黑：dwm 被拒，没有合成器 | 拒绝名单里有 `*` 或 `dwm.exe`（停用后忘了撤销） | dwm 日志有 `REFUSE process dwm.exe (deny: …)`；`resident-recover.ps1 -Mode status` 的 denylist 行 | `-Mode umd-on` 写回缺省名单，重启 dwm |
| 名单里写了某进程却没拦住，日志里是 `ACCEPT process <名> (default)` | 名字后面直接跟了 `# 原因`，整行被当成名字 | 看名单文件那一行的 `#` 前面有没有 `;` | 改成 `名字 ;# 原因`，重启那个进程 |
| 想拦某进程没拦住 | 名单只在它下次打开适配器时读；已经在用适配器的进程不再读 | 那个进程的日志里 ACCEPT / REFUSE 行还是改前的结论；`denylist file …` 那行只报一次，不能当重读的证据 | 重启那个进程。dwm 要结束进程让 winlogon 重开 |
| 旧包升级后 `RK_UMD_ALLOW=某进程` 不再有放行效果 | 放行条目被忽略（缺省本来就放行）；只有它的 `!name`、`!*` 还能拦 | 该进程日志的 `legacy allowlist present: … allow entries ignored` 一行 | 不需要处理：缺省已放行；要拦就写进拒绝名单 |
| 直接改驱动库里的名单文件失败 | 驱动库目录缺省只读 | 报 `Access is denied` | 用 `set-allow.ps1`，它已做 `takeown` 与 `icacls` |
| 名单文件的第一条不生效，后面的正常 | 文件带 UTF-8 BOM 或写成 UTF-16，旧版本不规整 | 日志里的条目数比写的少一个 | 现在的版本会先规整；用 ASCII 重写最稳 |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 名单文件装到哪里、叫什么名字、谁生成 | [驱动包 › INF 与用户态驱动注册](../../../install/package/inf/README.md) |
| 哪个架构的进程加载哪一份 DLL | [转发 DLL 与多架构](../forwarder/README.md) |
| 报哪个接口版本与功能等级 | [设备创建与功能等级](../device-creation/README.md) |
| 停用与恢复整套常驻配置 | [恢复](../../../install/setup/recovery/README.md) |
| 日志文件的位置、大小上限、详细开关 | 不在这里写。口径在 `Debug.cpp` 的文件头与 `UmdPolicy.h` 第二节 |

## 代码位置

| 层 | 文件与函数 |
|---|---|
| 判定（纯逻辑） | `UmdPolicy.h` 的 `ScanList`、`EvaluateDeny`、`DenySourceName`、`NameEq`、`NormalizeFileText` |
| 系统侧 | `X3Smoke.cpp` 的 `x3_read_dll_file`、`x3_kill_switch`、`d3d10umd_process_allowed` |
| 调用点 | `Adapter.cpp` 的 `OpenAdapter10`、`OpenAdapter10_2` |
| 单元测试 | `UmdPolicy_test.cpp` |
| 生成驱动包时写入名单 | `tools/build.ps1` |
| 恢复脚本写回的缺省名单 | `tools/resident-recover.ps1` |
| 开发板上改名单 | `tools/board/set-allow.ps1` |
| 停用 | `tools/resident-recover.ps1` 的 `umd-off` |

以上路径除 `tools/` 四项外都在 `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/` 下：`UmdPolicy.h`、`UmdPolicy_test.cpp`、`X3Smoke.cpp` 在其中的 `common/`，`Adapter.cpp` 在目录本身。

## 依赖与被依赖

- 依赖：D3D 运行时对 `OpenAdapter` 失败的处理；系统给的是进程 exe 的全路径。
- 被依赖：所有用本 GPU 的 D3D10/11 进程，包括 dwm 与 `dxgiadaptercache.exe`。缺省放行后影响面是全部桌面进程；名单写 `*` 时整块桌面没有合成器。

## 本目录的文件

- [design.md](design.md)：名单为什么由驱动自己读、为什么写成纯函数、为什么每次重读、缺省放行的取舍。
- [reference.md](reference.md)：名单与开关一览、日志行的含义、改名单的步骤。
- [platform.md](platform.md)：D3D 运行时与 dwm 一侧的规则。
- [testing.md](testing.md)：电脑上的单测、开发板上的判据与验证记录。
