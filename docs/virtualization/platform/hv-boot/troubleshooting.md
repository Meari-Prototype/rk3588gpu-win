# 启动失败与 `FAIL` 的处理

本文说明只在 `rk-hv-probe` 启动项里开虚拟机监控程序的那次启动失败时怎么恢复，以及脚本打 `FAIL` 时怎么处理。

## 先看状态

启动结果按 `tools\board\reboot-wait.sh` 的退出码与 Linkr 画面判断，退出码的含义见该脚本开头的用法说明：

| 退出码 | 画面 | 含义 | 恢复 |
|---|---|---|---|
| 0 | 桌面 | Windows 起来了 | 按 [reference.md](reference.md) 的 `status` 与探针取结论 |
| 1 | 画面不变 | 超时，可能停止响应 | 按下文"启动停止响应" |
| 2 | 无 | 进了 Armbian，Windows 没起来 | 按下文"蓝屏"或"启动停止响应"查哪一种 |
| 3 | 无 | 重启前连不上 Windows | 开发板没有在 Windows 里，先按"启动停止响应"处理 |

> 警告：断电再上电要有人在开发板旁手动操作。能远程处理的（蓝屏后进 Armbian、自动修复画面、固件设置页切启动项）先按下文处理；只有停止响应时才需要断电再上电。

## 启动停止响应

1. 用 Linkr 截图，保存屏幕画面。
2. 等 10 分钟，确认画面没有变化。
3. 手动断开开发板电源，再上电。
4. 运行 `tools/board/reboot-wait.sh wait 600`。

   结果：退出码 2，开发板进了 Armbian。
5. 从 Armbian 重启开发板进入 Windows（在 Armbian 里设好固件的一次性启动项 `BootNext` 再重启）。

   结果：开发板进 Windows。
6. 运行 `pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status`。
7. `bootsequence` 不是 `none` 时，运行同一脚本的 `disarm` 子命令。
8. 把 `C:\Windows\Minidump\` 与事件日志拷到证据目录。

## 蓝屏

1. 用 Linkr 截图，记下蓝屏码与参数。
2. 手动断开电源，再上电。蓝屏后开发板不会自己重启进 Windows。
3. 运行 `tools/board/reboot-wait.sh wait 600`。

   结果：退出码 2，开发板进了 Armbian。
4. 从 Armbian 重启开发板进入 Windows。
5. 运行 `pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status`。
6. `bootsequence` 不是 `none` 时，运行同一脚本的 `disarm` 子命令。
7. 把 `C:\Windows\Minidump\` 与 `C:\Windows\MEMORY.DMP` 拷到证据目录。
8. 运行 `pwsh -NoProfile -File C:\rock5t\tmp\virt-probe.ps1 > C:\rock5t\tmp\after-bsod.txt`，取回这个文件。

## 自动修复画面

1. 用 Linkr 选"高级选项"。
2. 选"疑难解答"。
3. 选"命令提示符"。
4. 运行下面的命令。

   ```
   bcdedit /deletevalue {bootmgr} bootsequence
   ```

   结果：一次性启动项去掉，下一行没有报错。
5. 关闭命令提示符窗口。
6. 选"继续"。

   结果：开发板重启，这次进原来的启动项。
7. 运行 `pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status`。
8. `bootsequence` 不是 `none` 时，运行同一脚本的 `disarm` 子命令。
9. `probe` 行不是 `entries=0` 时，运行同一脚本的 `cleanup` 子命令。

## 脚本打 FAIL 时

脚本在每一步写之前读一次、写之后再读一次。对不上就停下，最后一行是 `FAIL <步骤> <原因>`。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `HVBOOT boot from=probe`，`RESULT … current=Auto … from=probe` | 这一次就是从 `rk-hv-probe` 启动项开的机。这次开机里 `{current}` 是探针项自己，原来的启动项变成 `{default}`（开发板实测） | 看 `HVBOOT original` 那一行的值与 `HVBOOT bootmgr bootsequence` | 什么都不用改：`current=Auto` 是探针项的值，不代表下一次会开虚拟机监控程序。不要在这时运行 `prepare`（它按 `{current}` 记原启动项，会记错，脚本也会打 `FAIL prepare-read boot-from=probe …` 停下），也不要按 `{current}` 判断下次开机会怎样。收尾直接运行 `cleanup`，它按状态文件里的 GUID 改原启动项 |
| `FAIL arm-read boot-from=probe, already booted from the probe entry` | 这一次就是从探针项开的机，再 `arm` 一次没有意义 | `HVBOOT boot from=probe` | 先 `cleanup` 收尾，等下次正常开机再 `arm` |
| `FAIL prepare-read current-id={current} expected=guid` | `/v` 没生效，`bcdedit` 打出来的标识符还是 `{current}` 这类别名 | 手工运行一次 `bcdedit /enum {current} /v`，看第一行标识符是不是 `{GUID}` 的形状 | 换成支持 `/v` 的 `bcdedit`（Windows 的系统目录里那份都支持），或确认调的不是旧的包装脚本。记下别名没有意义，因此脚本停下 |
| `FAIL arm-read original-launchtype=Auto expected=Off, run prepare` | 组件安装（或别的程序）又把原启动项改回了 `Auto`，状态文件里记的是 `Off` | `status` 的 `HVBOOT original` 行；`bcdedit /enum all` 里原启动项那一项 | 先 `cleanup` 把状态文件与启动项清掉，再重新运行 `prepare` 与 `arm`。不要在 `Auto` 上直接 `arm`：复制出来的项会一直开着虚拟机监控程序，不是一次性的 |
| `FAIL state-file version=<值> expected=1 or 2` | 状态文件的 `version` 不是 `1` 也不是 `2` | 打开 `C:\rock5t\virt\hv-boot-state.json` 看 `version` | 这个文件不是本脚本写的，或写坏了。原值不记得时按本表 `FAIL cleanup-state state-file missing` 那一行手工处理，然后删掉这个文件 |
| `FAIL state-file originalId=<值> in <路径>` | `version 2` 的 `originalId` 不是 GUID 形状，例如写成了 `{current}` | 打开状态文件看 `originalId` | 改成原启动项的真实 GUID（`bcdedit /enum all /v` 里那一项），或删掉文件按 `version 1` 的路径手工恢复原值 |
| `FAIL state-file version=1 original-id=none` | 状态文件是 `version 1`，没有 `originalId`，而 `{bootmgr}` 又没有 `default`，无法识别原启动项 | `bcdedit /enum {bootmgr} /v` 看有没有 `default` | 手工把原值写回原启动项：`bcdedit /set <原启动项 GUID> hypervisorlaunchtype <原值>`，再删掉状态文件。原启动项是哪一项按 `bcdedit /enum all /v` 里的描述判断 |
| `FAIL prepare-state state-file exists …` | 此前的 `prepare` 之后没有运行 `cleanup` | `status` 的 `state-file` 行 | 运行 `cleanup`，再运行 `prepare` |
| `FAIL prepare-state write failed <路径> type=<异常类型>` | 状态文件写不进去：路径的上级是文件、目录不可写、磁盘满 | 看 `C:\rock5t\virt\` 在不在、是不是目录，磁盘有没有空间 | 去掉挡路的那份文件，或换一个可写的 `-StateFile` 路径，再运行 `prepare` |
| `FAIL cleanup-state state-file missing …` | 状态文件被删，或换了一块盘 | 看 `C:\rock5t\virt\hv-boot-state.json` 在不在 | 手工写回原值：原值记得时运行 `bcdedit /set <原启动项 GUID> hypervisorlaunchtype <原值>`；不记得时运行 `bcdedit /deletevalue <原启动项 GUID> hypervisorlaunchtype`。再运行 `bcdedit /delete <rk-hv-probe 的 GUID> /f`。原启动项的 GUID 见 `bcdedit /enum all /v` |
| `FAIL cleanup-state delete failed <路径> type=<异常类型>` | 状态文件删不掉：被别的程序占着，或者只读 | 看 `C:\rock5t\virt\hv-boot-state.json` 有没有被打开 | 关掉占用它的程序，手工删掉这个文件。原启动项的原值与启动项这时已经写回、删掉，不用重新运行 `cleanup` |
| `FAIL cleanup-order bcdedit exit=<码>` | 从显示顺序里去掉 `rk-hv-probe` 失败 | `status` 的 `probe` 行，以及 `bcdedit /enum {bootmgr}` 的 `displayorder` | 手工运行 `bcdedit /displayorder <rk-hv-probe 的 GUID> /remove`，再运行 `cleanup` |
| `FAIL arm-state state-file missing …` | 没运行过 `prepare` | `status` 的 `state-file` 行 | 运行 `prepare`，再运行 `arm` |
| `FAIL arm-read bootsequence=<GUID> is not the rk-hv-probe entry` | 有一个不是本模块设的一次性启动项 | `status` 的 `bootmgr` 行 | 确认那一项没有别人在用，运行 `bcdedit /deletevalue {bootmgr} bootsequence`，再运行 `arm` |
| `FAIL arm-read probe-entries=2 expected=1` | 手工建过描述同为 `rk-hv-probe` 的启动项 | 运行 `bcdedit /enum all`，找描述为 `rk-hv-probe` 的两条 | 运行 `bcdedit /delete <多余的 GUID> /f`，再运行 `arm` |
| `FAIL *-verify <元素>=<值> expected=<值>` | 写进去了但没生效，或存储被别的程序改了 | `status` 的对应行 | 再运行一次同一子命令。仍失败时按 `bcdedit /enum all` 的原文查 |
| `FAIL *-read store unreadable exit=<码>` | 不是管理员，`bcdedit` 拒绝执行 | 看 pwsh 窗口有没有"管理员"字样 | 以管理员重开 pwsh，再运行 |
| `FAIL disarm-read bootsequence=<GUID> is not the rk-hv-probe entry` | 一次性启动项是别人设的 | `status` 的 `bootmgr` 行 | 按本表 `FAIL arm-read bootsequence=<GUID> is not the rk-hv-probe entry` 那一行处理，或先查明那一项的来源 |

> 注意：手工改启动项之后要再运行一次 `status` 核对。原启动项的 `hypervisorlaunchtype` 停在 `Off` 时系统不会开虚拟机监控程序，桌面正常，只是 Hyper-V 的虚拟机无法启动。
