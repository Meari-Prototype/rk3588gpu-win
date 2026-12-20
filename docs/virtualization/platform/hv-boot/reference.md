# 子命令、命令与核对

本文逐项说明 `hv-boot.ps1` 的五个子命令、每个子命令执行的 `bcdedit` 命令、写前与写后的核对，以及状态文件的字段。

`{current}` 在从 `rk-hv-probe` 启动项开机时指的就是探针启动项自己，原来的启动项变成 `{default}`（开发板实测）。因此本脚本记下原启动项的真实 GUID，之后读写原启动项都用那个 GUID，不用 `{current}`。

## 用法

1. 把 `tools\board\hv-boot.ps1` 拷到板上 `C:\rock5t\tmp\`。
2. 以管理员打开 pwsh 7，运行要用的子命令。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status
   ```

   结果：`status` 打出以 `HVBOOT` 开头的现状行，末行是 `RESULT`。

参数：

| 参数 | 取值 | 缺省 | 说明 |
|---|---|---|---|
| 第 1 个位置参数 | `status`、`prepare`、`arm`、`disarm`、`cleanup` | `status` | 子命令 |
| `-WhatIf` | 开关 | 关 | 只打印将执行的 `bcdedit` 命令，不读不写。见下文"-WhatIf" |
| `-StateFile` | 路径 | `C:\rock5t\virt\hv-boot-state.json` | 状态文件的位置 |
| `-BcdeditCommand` | 路径 | 空，即 `bcdedit.exe` | 换成假 `bcdedit` 替身路径（仅离线自测用） |
| `-FeatureState` | `enabled`、`disabled`、`absent`、`unknown` | 空 | 只有自测用：代替 `Win32_OptionalFeature` 的组件状态。空表示查系统 |

> 注意：`bcdedit` 读写启动项都要求管理员。不是管理员时读也失败，`status` 打 `unreadable exit=<退出码>`，其余子命令打 `FAIL` 并以退出码 1 停下。

## 输出行

| 前缀 | 什么时候打 | 例子 |
|---|---|---|
| `RUN` | 真正执行一条 `bcdedit` 命令之前 | `RUN bcdedit.exe /set {5a17c0de-6c21-11f0-9c33-000000000000} hypervisorlaunchtype Off` |
| `WHATIF` | `-WhatIf` 时代替 `RUN` | `WHATIF bcdedit.exe /bootsequence <probe-guid>` |
| `NOTE` | `-WhatIf` 需要说明时 | `NOTE whatif does not read the store, guids are placeholders` |
| `INFO` | 需要说明时 | `INFO state-file version=1 original-id={5a17c0de-6c21-11f0-9c33-000000000000} from=bootmgr-default` |
| `STATE` | `prepare` 写完状态文件 | `STATE original=Auto id={5a17c0de-6c21-11f0-9c33-000000000000} file=C:\rock5t\virt\hv-boot-state.json` |
| `CHECK` | 一次写后核对通过 | `CHECK bootsequence={1c3d5e70-…} ok` |
| `DONE` | 子命令做完 | `DONE arm probe={1c3d5e70-…} launchtype=Auto bootsequence={1c3d5e70-…}` |
| `FAIL` | 停下 | `FAIL arm-verify bootsequence=none expected={1c3d5e70-…}` |
| `HVBOOT` | `status` 的现状行 | `HVBOOT boot from=original current-id={5a17c0de-…} original-id={5a17c0de-…}` |
| `RESULT` | `status` 的末行 | `RESULT original=Off current=Off probe=1 bootsequence=set from=original` |

启动项状态的取值：

| 取值 | 含义 |
|---|---|
| `Off`、`Auto`、`Detect` | `hypervisorlaunchtype` 的取值 |
| `none` | 这个启动项里没有 `hypervisorlaunchtype` 值 |
| `no-entry` | 启动项存储里没有这个启动项 |
| `unreadable <原因>` | 读不到。原因写 `exit=<bcdedit 退出码>` |
| `set`、`none` | `RESULT` 行的 `bootsequence=`：有一次性启动项、没有 |

> 注意：`FAIL` 与 `unreadable` 后面只写退出码与英文状态词，不写 `bcdedit` 的错误文字。理由：错误文字随系统语言变化，经 ssh 传回会乱码。

## 取数规则

- 三次枚举都带 `/v`：`bcdedit /enum {current} /v`、`/enum all /v`、`/enum {bootmgr} /v`，见 `Get-BootStore`（`tools/board/hv-boot.ps1`）。`/v` 让标识符打成真实 GUID：微软文档写 `/v` 时"Specifying /v as a command-line option displays all identifiers in full" `[网页: https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/bcdedit]`。不加 `/v` 时标识符是 `{current}`、`{default}` 这类别名，两个不同的项可能都叫 `{current}`，比不出是不是同一项。
- 没有带 `/v` 的 `bcdedit` 的开发板记录，这条按文档推断 `[推断]`。
- `{current}` 在从探针项开机时指探针项。要认原启动项，用 `{bootmgr}` 的 `default` 那一项，或者状态文件里记下的 GUID。
- 字段名会被本地化，因此标识符取每个 `-----` 分隔线后的第一行，其余只按值匹配。做法与 `ConvertFrom-BcdOutput`（`tools/board/virt-probe.ps1`）相同，本脚本的同名函数见 `tools/board/hv-boot.ps1`。
- 自己建的启动项只按描述值 `rk-hv-probe` 找，不按标题或字段名找：任何元素的取值等于 `rk-hv-probe` 就算，做法与 `tools\board\virt-probe.ps1` 的 `Test-BcdDescription` 相同。
- GUID 的取值不区分大小写：同一个启动项在两次查询里可能一版大写、一版小写，比较时按同一个处理。
- 元素名 `hypervisorlaunchtype`、`bootsequence`、`displayorder`、`default` 是 BCD 的元素标识，不随系统语言变化 `[推断]`。按元素名取不到 `hypervisorlaunchtype` 时，改为按取值匹配：`Off`、`Auto`、`Detect` 三个词也不随系统语言变化 `[推断]`。
- `bcdedit /copy` 成功的回显文字是本地化的，新建的 GUID 按 GUID 的形状从回显里取。
- 只有 `/enum all` 与 `/enum {bootmgr}` 失败才算整份存储读不到：原启动项、探针项、一次性启动项都靠这两份。`/enum {current}` 失败不算，它只用来判这次开机用的是哪一项；`cleanup` 删掉本次启动项之后它就解析不到了。删掉本次开机的项之后 `{current}` 能否解析没有开发板记录 `[推断]`。

## status

只读，不写任何东西，退出码总是 0。行的顺序固定：

| 行 | 取数方式 | 判据 |
|---|---|---|
| `HVBOOT boot from=<original\|probe\|other\|unknown> current-id=<GUID\|none> original-id=<GUID\|none>` | `{current}` 的标识符与探针项、`{bootmgr}` 的 `default` 那一项比 | 本次从哪一项开机。`probe` 表示这次就是从 `rk-hv-probe` 开的机。开发板实测：从探针项开机时 `status` 的当前项就是探针项 |
| `HVBOOT current id=<GUID> launchtype=<值>`；当前项读不到时 `HVBOOT current id=none launchtype=unreadable <原因>` | `/enum {current} /v` | 本次开机那一项的开关。从探针项开机时它是探针项的值 `Auto`，不是原启动项的值 |
| `HVBOOT original id=<GUID> launchtype=<值>` | `/enum all /v` 里 `{bootmgr}` 的 `default` 指向的那一项 | 原启动项的开关。下一次正常启动会不会开虚拟机监控程序，看这一行 |
| `HVBOOT probe id=<GUID> launchtype=<值>`；没有项时 `HVBOOT probe entries=0 id=none launchtype=none` | `/enum all /v` 里描述为 `rk-hv-probe` 的项。有项时打第一行，行里没有 `entries=`；没有项时打第二行 | 项数不超过 1。`disarm` 之后 `bootsequence` 是 `none`，项还在 |
| `HVBOOT bootmgr bootsequence=<GUID\|none>` | `/enum {bootmgr} /v` 的 `bootsequence` | `none` 表示没有一次性启动项 |
| `HVBOOT state-file original=<值\|none> id=<GUID\|none> version=<值> updated=<时间>`；文件不在时 `HVBOOT state-file missing`，读不出时 `state-file unreadable` | 状态文件 | `id` 是文件里记的原启动项 GUID，`version 1` 的文件没有这个字段，写 `none` |
| `HVBOOT warn next-boot=hypervisor original=<值> feature=enabled` | 只在三个条件同时成立时打：原启动项找得到、它的值不是 `Off`、Hyper-V 组件状态是 `enabled` | 下次开机会打开虚拟机监控程序。组件安装会把启动项改回 `Auto`，这一行用于这种情况（开发板实测：组件安装后启动项变为 `Auto`） |
| `RESULT original=<值> current=<值> probe=<项数> bootsequence=<set\|none> from=<original\|probe\|other\|unknown>` | 上面几行 | 读不到时 `RESULT original=unreadable current=unreadable probe=none bootsequence=unreadable from=unknown` |

两条设计上的要求：

- 警告按**原启动项**判，不按 `{current}` 判。从探针项开机时 `{current}` 是探针项，值是 `Auto`，按它判会误报"下次开机会开虚拟机监控程序"（开发板实测）。原启动项找不到时不判，组件状态是 `unknown` 时也不判：说不出下次开机会怎样，就不要给警告。
- `RESULT` 把原启动项与当前项分开写两个字段。只写一个 `current` 会有两种含义：平时它是原启动项，从探针项开机时它是探针项。两个值分开写，读的人不必猜。`from=` 说明当前项是哪一项。

整份存储读不到时只打四行再加末行：`HVBOOT current id=none launchtype=unreadable <原因>`、`HVBOOT probe entries=unreadable id=none launchtype=unreadable`、`HVBOOT bootmgr bootsequence=unreadable`、状态文件那一行，最后是 `RESULT original=unreadable current=unreadable probe=none bootsequence=unreadable from=unknown`。没有 `HVBOOT boot` 与 `HVBOOT original` 两行：这两行都要读存储才给得出。

版本 1 的状态文件读到时多打一行 `INFO state-file version=1 original-id=<GUID> from=bootmgr-default`，说明原启动项是从 `{bootmgr}` 的 `default` 取的。每次运行只打一次。

## prepare

记下原启动项的标识符与 `hypervisorlaunchtype` 原值，写进状态文件，再把它设成 `Off`。开 Hyper-V 组件时系统会把当前启动项设成 `Auto`（开发板实测），因此要设回 `Off`，让虚拟机监控程序只在 `rk-hv-probe` 里开。

| 顺序 | 动作 | 核对 |
|---|---|---|
| 1 | 检查状态文件不在 | 在时打 `FAIL prepare-state state-file exists <路径>, run cleanup first`，一个字节都不写。理由：覆盖状态文件会丢掉真正的原值 |
| 2 | 读存储 | 读不到打 `FAIL prepare-read store unreadable <原因>`；存储里没有当前项时打 `FAIL prepare-read no current entry in the store`；当前项读不到时打 `FAIL prepare-read current-id=none reason=unreadable exit=<码>` |
| 3 | 核对当前项的标识符是真实 GUID | 还是 `{current}` 这类别名时打 `FAIL prepare-read current-id=<取值> expected=guid`。`/v` 没生效时就会这样，记别名没有意义 |
| 4 | 核对这次不是从探针项开机 | 是的话打 `FAIL prepare-read boot-from=probe current-id=<GUID>, run cleanup first`。这时 `{current}` 是探针项，记下来会把原值记在探针项上 |
| 5 | 写状态文件：`originalId` 记当前项的 GUID，`originalLaunchType` 记它的原值 | 写不出打 `FAIL prepare-state write failed <路径> type=<异常类型> inner=<内层异常类型>`，写完文件不在时打 `FAIL prepare-state write failed <路径>`。`[IO.File]` 的异常被包成 `MethodInvocationException`，真正的原因写在内层，例如 `inner=DirectoryNotFoundException`。理由：建目录与写文件都会抛异常，不接住时进程直接终止，末行是 PowerShell 的异常文字而不是 `FAIL` |
| 6 | 原值不是 `Off` 时 `bcdedit /set <原启动项 GUID> hypervisorlaunchtype Off` | 执行失败打 `FAIL prepare-set bcdedit exit=<码>` |
| 7 | 再读一次存储，核对原启动项 | 不是 `Off` 时打 `FAIL prepare-verify original-launchtype=<值> expected=Off` |

先写状态文件再改启动项：中途掉电时还能按记录恢复。记的是当前项解析出来的 GUID 而不是 `{current}`：下一次从探针项开机时 `{current}` 会变成探针项，只有 GUID 不变。

末行 `DONE prepare original=<原值> id=<GUID> original-launchtype=Off`。原值是 `Off` 时第 6 步不做，末行照打。

## arm

只在 `rk-hv-probe` 启动项里开虚拟机监控程序，并把这一次启动指向它。复制与后面每一步都用状态文件里的 `originalId`。

先核对五个前提，任一不满足就停下，什么都不写：

| 前提 | 不满足时的 `FAIL` |
|---|---|
| 状态文件在（`prepare` 运行过） | `FAIL arm-state state-file missing <路径>, run prepare first` |
| 这次不是从探针项开机 | `FAIL arm-read boot-from=probe, already booted from the probe entry`。已经在探针项里了，再 arm 一次没有意义，先 `cleanup` |
| 原启动项是 `Off` | `FAIL arm-read original-launchtype=<值> expected=Off, run prepare`。不是 `Off` 时复制出来的项不只是这一次开机用；组件安装把它改回 `Auto` 时会遇到这一条 |
| 描述为 `rk-hv-probe` 的启动项不超过一个 | `FAIL arm-read probe-entries=<n> expected=1` |
| `{bootmgr}` 的一次性启动项为空，或已经指向 `rk-hv-probe` | `FAIL arm-read bootsequence=<GUID> is not the rk-hv-probe entry`。不改别人设的一次性启动项 |

然后按顺序执行、每条之后都读一次存储：

| 顺序 | 命令 | 什么时候做 | 核对 |
|---|---|---|---|
| 1 | `bcdedit /copy <originalId> /d rk-hv-probe` | 没有 `rk-hv-probe` 时。有就复用，不重复建 | `probe-entries=1`，且新项的标识符等于回显里的 GUID |
| 2 | `bcdedit /set <GUID> hypervisorlaunchtype Auto` | 该项不是 `Auto` 时 | `probe-launchtype=Auto` |
| 3 | `bcdedit /displayorder <GUID> /remove` | 该项在显示顺序里时。复制出来的项通常不在，这一步就不做 `[推断]`，否则 `bcdedit` 返回错误退出码 | 显示顺序里不再有它（`CHECK displayorder-no-probe ok`） |
| 4 | `bcdedit /bootsequence <GUID>` | 一次性启动项不是它时 | `bootsequence=<GUID>` |

最后两行核对写完之后的状态：`bootsequence` 是 `rk-hv-probe`，原启动项仍是 `Off`。末行 `DONE arm probe=<GUID> launchtype=Auto bootsequence=<GUID>`。

再运行一次 `arm` 不会新建启动项，`probe-entries` 仍是 1，GUID 不变，输出里没有 `/copy` 行。

## disarm

去掉一次性启动项，`rk-hv-probe` 启动项留着，便于再 `arm` 一次。

| 顺序 | 动作 | 核对 |
|---|---|---|
| 1 | 读存储 | 读不到打 `FAIL disarm-read store unreadable <原因>` |
| 2 | 一次性启动项是 `none` 时直接结束 | 末行 `DONE disarm bootsequence=none`，不算失败 |
| 3 | 一次性启动项不是 `rk-hv-probe` 时停下 | `FAIL disarm-read bootsequence=<GUID> is not the rk-hv-probe entry` |
| 4 | `bcdedit /deletevalue {bootmgr} bootsequence` | 再读一次，`bootsequence` 必须是 `none`，否则 `FAIL disarm-verify` |

## cleanup

收尾：清一次性启动项、删 `rk-hv-probe`、把原启动项写回原值、删状态文件。写回、删值、核对都针对状态文件里的 `originalId`。

| 顺序 | 动作 | 核对 |
|---|---|---|
| 1 | 读状态文件 | 不在时打 `FAIL cleanup-state state-file missing <路径>, current value unknown`，什么都不写。理由：不知道原值，写回什么都会改掉别人设的值。处理办法见 [troubleshooting.md](troubleshooting.md) |
| 2 | 读存储 | 读不到打 `FAIL cleanup-read store unreadable <原因>`；`rk-hv-probe` 不止一个时打 `FAIL cleanup-read probe-entries=<n> expected=1` |
| 3 | `bcdedit /deletevalue {bootmgr} bootsequence` | 只在有一次性启动项时做，并且它必须指向 `rk-hv-probe`，否则 `FAIL cleanup-read bootsequence=<GUID> is not the rk-hv-probe entry`。做完核对是 `none` |
| 4 | `bcdedit /displayorder <GUID> /remove` | 只在 `rk-hv-probe` 在显示顺序里时做，做完核对显示顺序里不再有它（`CHECK displayorder-no-probe ok`）。理由：先删启动项会在显示顺序里留下指向已删项的 GUID，启动菜单就指向不存在的项 |
| 5 | `bcdedit /delete <GUID> /f` | 只在 `rk-hv-probe` 在时做。做完核对 `probe-entries=0` |
| 6 | 原值不是 `none` 时 `bcdedit /set <originalId> hypervisorlaunchtype <原值>` | 做完核对原启动项的 `launchtype=<原值>` |
| 7 | 原值是 `none` 时 `bcdedit /deletevalue <originalId> hypervisorlaunchtype` | 做完核对原启动项是 `none`。原值不存在时删掉这个值，不写 `Off`：写 `Off` 会把"组件启用时系统设的 `Auto`"改掉 |
| 8 | 删状态文件 | 文件还在时打 `FAIL cleanup-state state-file still exists <路径>`。删不掉时打 `FAIL cleanup-state delete failed <路径> type=<异常类型>`，例如 `type=IOException`。理由：删文件会抛异常，不接住时进程直接终止，末行是 PowerShell 的异常文字而不是 `FAIL` |

为什么都针对 `originalId`：从探针项开机时 `{current}` 是探针项，按 `{current}` 写回会把原值写到探针项上，原启动项不变（开发板实测）。收尾如果就在那次开机里做，按 `{current}` 写就是错的。

先清一次性启动项、再把 `rk-hv-probe` 从显示顺序里去掉、最后删启动项，免得 `bootsequence` 或显示顺序指向已删的项。末行 `DONE cleanup current=<原值> probe=none`。

## 状态文件

路径 `C:\rock5t\virt\hv-boot-state.json`，UTF-8 无 BOM。`prepare` 写，`cleanup` 删。`arm` 与 `cleanup` 要求它在，`status` 只打印它。

| 字段 | 取值 | 含义 |
|---|---|---|
| `version` | `2` | 文件格式版本 |
| `updated` | UTC 时间，形如 `YYYY-MM-DDThh:mm:ssZ` | 写入时刻 |
| `originalId` | 真实 GUID，形如 `{5a17c0de-6c21-11f0-9c33-000000000000}` | 原启动项的标识符。`prepare`、`arm`、`status`、`cleanup` 读写原启动项都用它 |
| `originalLaunchType` | `Off`、`Auto`、`Detect`、`none` | 原启动项的 `hypervisorlaunchtype`。`none` 表示原来就没有这个值 |
| `probeDescription` | `rk-hv-probe` | 本模块建的启动项的描述 |

```
{
  "version": 2,
  "updated": "2026-10-28T02:38:43Z",
  "originalId": "{5a17c0de-6c21-11f0-9c33-000000000000}",
  "originalLaunchType": "Auto",
  "probeDescription": "rk-hv-probe"
}
```

`version 1` 的文件仍能读取，开发板实测板上现有的那份就是它：它记 `currentId` 为 `{current}`，没有 `originalId`。读到它时，原启动项改按 `{bootmgr}` 的 `default` 那一项认，并打一行 `INFO state-file version=1 original-id=<GUID> from=bootmgr-default`，见 `Get-OriginalIdForState`（`tools/board/hv-boot.ps1`）。这样 `cleanup` 不必先人工删文件。

读状态文件时的三种拒绝：

| 情况 | `FAIL` |
|---|---|
| `version` 不是 `1` 或 `2` | `FAIL state-file version=<值> expected=1 or 2` |
| `version 2` 的 `originalId` 不是 GUID 形状（例如写成了 `{current}`） | `FAIL state-file originalId=<值> in <路径>` |
| `version 1` 而 `{bootmgr}` 没有 `default`，或它不是 GUID | `FAIL state-file version=1 original-id=none` |

`originalLaunchType` 不在那四个取值里时打 `FAIL state-file originalLaunchType=<值> in <路径>`。

## -WhatIf

- 只打 `WHATIF` 行，注明将执行的 `bcdedit` 命令与状态文件的写入或删除。不执行命令，不读启动项存储，不写文件。
- 需要 GUID 的位置打占位符：原启动项写 `<original-guid>`，探针项写 `<probe-guid>`。`prepare` 与 `arm` 的复制都用前者，`arm` 的另外三条与 `cleanup` 的启动项用后者。
- `cleanup` 先读状态文件再决定写回哪个值，因此那条命令里的值具体写出来：原值是 `none` 时打 `/deletevalue <original-guid> hypervisorlaunchtype`，否则打 `/set <original-guid> hypervisorlaunchtype <原值>`。状态文件不在时打 `NOTE state-file missing, current value is not restored`。
- 理由：读启动项存储要管理员。`-WhatIf` 要能在电脑上直接运行通过，才能核对命令对不对。
- 要看现状用 `status`。它只读，不受 `-WhatIf` 影响。

## 退出码

| 退出码 | 含义 |
|---|---|
| 0 | 子命令完成。`status` 读不到启动项时也是 0，读不到写在输出里 |
| 1 | 停下。最后一行是 `FAIL <步骤> <原因>`，`<步骤>` 形如 `arm-verify` |

## 已知不确定项

- `/v` 让 `{current}` 打成真实 GUID：按微软文档的 `/v` 说明推断 `[网页: https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/bcdedit]`，没有带 `/v` 的 `bcdedit` 的开发板记录 `[推断]`。没生效时 `prepare` 打 `FAIL prepare-read current-id=<取值> expected=guid`，按那一行查。
- 删掉本次开机的启动项之后 `{current}` 还能不能解析：没有开发板记录 `[推断]`。脚本对此容忍：`/enum {current}` 失败只影响 `current` 那几行，`status` 与 `cleanup` 仍然按 `{bootmgr}` 的 `default` 与状态文件确定原启动项。
- `{bootmgr}` 的 `bootsequence` 是 Windows 启动管理器的一次性启动项。开发板实测：`arm` 之后的那次重启从探针启动项开机，开机后 `bootsequence=none`；再次普通重启回到原来的启动项。
- 固件的一次性启动项与 Windows 启动管理器的一次性启动项能同时设：开发板实测设固件的 `BootNext` 重启后，`{bootmgr}` 的 `bootsequence` 仍然生效 `[推断]`。
- `bcdedit /copy` 建出来的启动项不进显示顺序：按用途推断，没有开发板记录。
- 元素名本身会不会被本地化：没有文档。脚本另按取值匹配，元素名对不上时仍能取到 `hypervisorlaunchtype`。
