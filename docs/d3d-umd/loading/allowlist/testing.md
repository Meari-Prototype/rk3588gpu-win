# 拒绝名单的测试

上级：[拒绝名单](README.md)。名单的语法与判定次序见该文件。

## 单元测试

名单语法与判定次序是不依赖 Windows 头文件的纯逻辑，在电脑上单测（`UmdPolicy_test.cpp`）。

- 测试目标 `d3d10umd_umd_policy` 注册在 `src/gallium/frontends/d3d10umd/hosttest/meson.build`，suite `d3d10umd`。注册在这里是因为只有 x64 主档运行得了 `meson test`。
- 命令：`pwsh -File mesa\build.ps1 -Arch x64 -Test`。明细在 x64 构建目录的 `testlog.txt`（meson 的测试日志）。

下表各组测本模块，原样输入开发板上的真实值：旧包的四项允许名单、恢复脚本写的 `!*`、Godot 兼容模式设的 `RK_UMD_ALLOW=Godot_v4.7.2-stable_windows_arm64.exe`、回归脚本要用的 `RK_UMD_DENY=d3d11probe.exe`。

| 组 | 覆盖什么 |
|---|---|
| 开关文件属性 | 存在且不是目录才算开 |
| 缺省放行 | 没有任何名单时一切进程放行；旧包四项名单只剩被忽略的放行条目 |
| 分隔符与空白 | 分隔符、首尾空白；带路径的条目只比文件名 |
| 注释 | 开头的 `#` 吞到行尾，条目中间的 `#` 不是注释 |
| 通配 | `*` 拒绝所有（含 dwm）；路径里的 `*` 不是通配；`!*` 旧写法同效 |
| 进程名条目 | 带不带 `!` 同效；只拦点名的进程；大小写与整名比较 |
| 来源的先后 | env → file → legacy-env → legacy-file；`*` 一步先于进程名一步 |
| 总开关 | 压过一切，关掉后按名单判 |
| 缺省放行与 dwm | 没有名单就放行、点名即拦；dwm 能被 `*` 拒（恢复开关靠这一条） |
| 旧允许名单 | `!name` / `!*` 照拦（来源 legacy-env / legacy-file）；放行条目被忽略（含 Godot 那次的真实取值） |
| 条目计数 | 条目数与放行条目数（忽略说明行用） |
| 文件规整 | UTF-8 BOM、UTF-16LE、非 ASCII 换 `?`、空文件与奇数字节 |
| 日志采样 | 前 3 次全写，之后每 60 / 1024 次一条 |
| 日志上限 | 1 MiB / 64 MiB，到顶写一次说明，上限抬高后恢复 |

同一文件的其余组测呈现路线、映射失败上报、主表面、拷贝路线、D3D11.1 上报等，不属本模块。

缺省名单的一致性与格式校验从 `tools\build.ps1` 的 `$denyText` 与 `tools\resident-recover.ps1` 的 `$DefaultDeny` 的语法树取出右值后查三项：

- 两份逐字节相同。
- 只有 ASCII 字符，行尾都是 CRLF；每个条目都有名字，原因写在 `;#` 之后。
- 反例 `StartMenuExperienceHost.exe # reason` 必须被查出来。UMD 把这一整行当成名字，拦不住任何进程。

回归脚本 `tools\run-stage2-t4b.ps1` 的拒绝名单判据用 `Get-DenylistNames` 读包里的名单，读法要与 UMD 相同。离线校验抽出它与 `Get-DeniedHolders`，输入下面四种名单：

- 只有注释的原文：0 个名字，没有持有者算被拦。开发板实测：UMD 的日志是 `denylist file …: 0 entries`。
- 带四个条目的缺省名单：正好四个名字。开发板实测：四个壳层进程都算被拦，外壳报的小写 `explorer` 也算；dwm 不算。
- 现在的 `$denyText`：0 个名字。
- 行中间的 `;#` 之后，这一行余下的条目都不算；单独一行 `*` 拦全部。

读法要逐行处理：`#` 开头的条目丢掉这一行余下的部分，与 `UmdPolicy.h` 的 `ScanList` 相同。按整篇拆 `;` 时，注释句子里 `;` 之后的半句会被当成进程名，只有注释的名单会读出假名字。

## 板上测试

工具：

| 工具 | 用途 |
|---|---|
| `d3d11probe.exe` | 判据程序。用法见[图形测试程序](../../../testing/board/graphics-probes/README.md) |
| `tools/board/set-allow.ps1` | 改拒绝名单文件，见 [reference.md](reference.md#改名单) |
| `tools/resident-recover.ps1 -Mode umd-off` | 写一行 `*` 并停用虚拟显示器，见[恢复](../../../install/setup/recovery/README.md) |
| `tools/run-stage2-t4b.ps1` | 拒绝名单三判据（缺省放行、`RK_UMD_DENY=d3d11probe.exe` 拦探针、`RK_UMD_DENY=*` 拦全部），判定在 `Get-DenylistVerdict` |

判据：

回归脚本读进程日志时只取本次运行的段落。用户态驱动按进程号写日志，同一 pid 复用时旧进程的段落留在文件上面；段落头 `=== log start:` 的 `tick` 不小于启动该程序之前取的 `[Environment]::TickCount64` 才算。同一进程这一次运行写了几段都算。一个符合条件的段落都没有时判失败，原因写出文件名、文件中的段落数与最后一个段落的 `tick`。dwm 是常驻进程，起点用它自己进程启动时刻对应的 `tick`。段落头没有 `tick` 的旧格式日志，按 `=== log start:` 的本地时间比。取段在 `Get-UmdLogSection`。

1. 缺省放行：本次运行的段落里有 `ACCEPT process <名> (default)`，其后有 `CreateDevice`。
2. 拒绝：本次运行的段落里只有 `REFUSE process <名> (deny: …)`，没有 `CreateDevice`；探针返回 `RESULT … fl=none` 且 `exit=1`，三个功能等级都返回 `0x887a0004`。
3. 名单文件：日志里的 `denylist file <路径>: N entries` 行，条目数与写进去的一致；旧名单在场时另有 `legacy allowlist present: …` 一行。
4. `*`：探针三个功能等级都返回 `0x887a0004`；新 dwm 的日志里没有 `ACCEPT process dwm.exe`。
5. 常用桌面程序：装好重启后用 Linkr 看桌面、开始菜单、设置、文件资源管理器、记事本、Edge、Chrome，画面正常、文字完整；从用户态驱动日志列出放行的进程。

验证记录：

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-21 | 0.0.1021.954 | `!*` 拒掉探针，三个功能等级都返回 `0x887a0004`；拒绝行带 `deny: switch` |
| 2026-10-27 | 0.0.1027.0233 | 缺省放行下壳层进程的日志为 `denylist file …: 3 entries` 与 `REFUSE process <名> (deny: file)`；三项改用 WARP 后文字完整。资源管理器在本驱动里中止，关掉 D3D11.1 接口后正常 |
| 2026-10-27 | 0.0.1027.1746 | 四个壳层进程撤出名单后恢复使用本驱动：开始菜单名称与标题完整，快速设置磁贴有名称，表情面板显示彩色表情，资源管理器地址栏、工具栏、内容区正常。表情面板与资源管理器第一次打开要十几秒才画出。四个进程与 dwm 的日志里 `stays offered`、`submit refused`、`panfrost_batch_submit failed` 都是 0，没有事件 1000 |
| 2026-10-27 | 0.0.1027.1746 | 只有注释的名单：日志为 `denylist file …: 0 entries`，进程按 `ACCEPT process … (default)` 放行 |
| 2026-11-03 | 0.0.1103.36 | 回归的 `RK_UMD_DENY=*` 一步判失败而探针确实被拒（`fl=none exit=1`，本次的 4 个段落都是 `REFUSE`）：用户态驱动按进程号写日志，同号文件里还留着前一天另一次开机的同名探针段落，其中有一条 `ACCEPT … (default)`，回归读了整个文件。判法要改为只取本次运行的段落 |
