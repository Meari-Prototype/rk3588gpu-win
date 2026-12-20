# 拒绝名单的开关与日志

上级：[拒绝名单](README.md)。语法与判定次序见该文件，设计理由见 [design.md](design.md)。

## 名单与开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 | 代码 |
|---|---|---|---|---|---|
| `rk_umd_deny.txt` | 加载的那份 DLL 同目录 | 拒绝名单原文 | 包里的缺省内容：只有注释头，不拦任何进程（`tools\build.ps1` 生成） | 每次 `OpenAdapter` | `X3Smoke.cpp` 的 `x3_read_dll_file`、`d3d10umd_process_allowed` |
| `RK_UMD_DENY` | 进程的环境变量 | 名单原文，写法同文件 | 不设 | 每次 `OpenAdapter` | 同上 |
| `RK_UMD_ALLOW`（旧） | 进程的环境变量 | 只认 `!进程名` 与 `!*`；放行条目被忽略 | 不设 | 每次 `OpenAdapter` | `UmdPolicy.h` 的 `EvaluateDeny` |
| `rk_umd_allow.txt`（旧） | 加载的那份 DLL 同目录 | 同上 | 新包没有 | 每次 `OpenAdapter` | 同上 |
| `RK_UMD_OFF` | 进程的环境变量 | `1` 为开，其它值不算 | 不设 | 每次 `OpenAdapter` | `X3Smoke.cpp` 的 `x3_kill_switch` |
| `C:\rock5t\rk_umd_off.txt` | 固定路径 | 文件存在即开 | 不存在 | 每次 `OpenAdapter` | 同上 |
| `rk_umd_off.txt` | DLL 同目录 | 文件存在即开 | 不存在 | 每次 `OpenAdapter` | 同上 |

- 开关文件"存在且不是目录"才算开，建一个同名目录不生效（`UmdPolicy.h` 的 `SwitchAttrsEnabled`）。
- 总开关的三处来源都只挡"新打开适配器"的进程。已经在用本驱动的进程要重启才生效。
- 环境变量适合临时拦一个要手动启动的程序。dwm 由 winlogon 启动，设不了它的环境变量，只能靠文件。
- 常驻配置下的停用与恢复用 `resident-recover.ps1`，见[恢复](../../../install/setup/recovery/README.md)。

## 日志行

日志文件是 `C:\rock5t\tmp\d3d10umd-<进程号>.log`，第一次写时创建。各行同时写到 `OutputDebugStringA`。文件打不开时（目录不存在，或进程没有写这个目录的权限，例如浏览器 GPU 沙箱里的进程），每个进程经 `OutputDebugStringA` 写一行 `d3d10umd: cannot open the log file <路径> (CreateFileA failed, GetLastError=<n>); all lines go to OutputDebugStringA only`，之后只写 `OutputDebugStringA`（`Debug.cpp` 的 `x1log_open`；文本与 D3D12 用户态驱动共用 `UmdLogOpen.h`）。`GetLastError` 为 3 表示目录不存在，5 表示没有权限。

| 行 | 何时写 | 含义 | 代码 |
|---|---|---|---|
| `denylist file <路径>: N entries` | 每个进程第一次判名单 | 读到的拒绝名单文件路径与有效条目数。注释、空条目不计 | `X3Smoke.cpp` 的 `d3d10umd_process_allowed` |
| `denylist file <路径>: not found (gle=<错误码>)` | 同上，文件打不开 | 错误码来自 `GetLastError`，2 是找不到文件 | 同上 |
| `legacy allowlist present: …` | 旧名单（`RK_UMD_ALLOW` 或 `rk_umd_allow.txt`）在场时，每个进程第一次判名单 | 两处旧名单各自的条目数，与被忽略的放行条目数；`!name` 与 `!*` 照拦 | 同上 |
| `<入口>: ACCEPT process <名> (default) #n` | 放行 | 名单没拦它——缺省放行 | 同上 |
| `<入口>: REFUSE process <名> (deny: <来源>) #n` | 被拒绝名单或旧名单的拒绝条目拦 | 来源见下表 | 同上 |
| `<入口>: REFUSE process <名> (deny: switch, <哪一处>) #n` | 总开关拦 | 行里带触发总开关的那一项（`env RK_UMD_OFF=1` 或文件名） | 同上 |

`<入口>` 是 `OpenAdapter10` 或 `OpenAdapter10_2`。REFUSE 行的来源串与名单来源对应（`UmdPolicy.h` 的 `DenySourceName`）：

| 来源串 | 命中的条目在哪 |
|---|---|
| `env` | 环境变量 `RK_UMD_DENY` |
| `file` | DLL 同目录的 `rk_umd_deny.txt` |
| `legacy-env` | 旧环境变量 `RK_UMD_ALLOW` 里的 `!name` / `!*` |
| `legacy-file` | 旧文件 `rk_umd_allow.txt` 里的 `!name` / `!*` |
| `switch` | 总开关 |

- 同一步多处命中时来源记先到的那处：`env` → `file` → `legacy-env` → `legacy-file`（`UmdPolicy.h` 的 `EvaluateDeny`）。
- 每个进程的名单文件路径只报一次，之后不再报。
- 放行与拒绝行都限频：前 3 次全写，之后按 `d3d10umd_log_slot` 的采样，缺省每 1024 次一行，详细开关打开时每 60 次一行。日志里只看到 `#1`～`#3` 是正常的。
- 这两行是关键行。进程被杀时已经写出；整机蓝屏时是否已落盘按关键行的落盘口径，见[建设备的日志行](../device-creation/reference.md#日志行)。

## 改名单

`tools/board/set-allow.ps1` 在开发板上改驱动库里的拒绝名单文件。它从 GPU 软件键取 `UserModeDriverName`，取其目录下的 `rk_umd_deny.txt`，备份后按 ASCII、CRLF 写回。脚本名仍是 `set-allow.ps1`，开发板上的旧副本与文档命令不变。

1. 把 `tools/board/set-allow.ps1` 拷到开发板。板上副本按惯例放 `C:\rock5t\tmp\`。
2. 用管理员权限的 PowerShell 7 运行脚本，`-List` 给分号分隔的条目。每个条目写成文件里的一行。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\set-allow.ps1 -List 'explorer.exe;SearchHost.exe'
   ```

3. 看打印的行。结果：`denylist file: <路径>`、`before: '…'`、`backup: <备份路径>`、`after: '…'`。
4. 重启要拦的那个进程。dwm 结束进程后由 winlogon 重开。

> 注意：整个列表用一个字符串传，不要用数组。经 ssh 的 `pwsh -File` 传数组时会变成一整串，写坏过一次。

- 脚本整份重写文件，只留 `-List` 给的条目，缺省名单的注释头不保留。缺省名单现在没有条目，不需要把它们写进 `-List`。
- `-List` 按 `;` 拆条目，写不进 `;#` 原因；写回的文件里没有原因，只有条目。
- `*` 单独一项就是拒绝所有进程（停用本驱动的 D3D 侧）；恢复用 `resident-recover.ps1 -Mode umd-on`，不带 `-PackageDir` 时写回缺省内容（只有注释头）。
- 写回的文件第一行是脚本自己加的注释（`# set-allow.ps1 <时间> …`），解析时被跳过。这一行的原文由脚本固定生成，改名时同时改脚本与这一句。
- 备份在 `C:\rock5t\gpu\backup\umd-deny-<时间>.txt`。
- 驱动库目录缺省只读，脚本先 `takeown /A` 再 `icacls` 给 Administrators 完全控制。
- 覆盖升级会换一个 `FileRepository` 目录，名单文件回到包里的缺省内容，手工改动随之消失。
