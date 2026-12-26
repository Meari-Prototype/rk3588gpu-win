# 诊断类 Escape 的测试

本文件写主机自测、开发板测试的判据和验证记录。工具用法见 [reference.md](reference.md)。

## 单元测试

| 组 | 覆盖什么 | 命令 |
|---|---|---|
| `gpudiag selftest` | 脚本里的结构布局与 `C_ASSERT` 大小；给 `-Header` 时逐项对照头文件的常量、字段与码表 | `pwsh -NoProfile -File tools\gpudiag.ps1 selftest -Header driver\rk3588gpu_ioctl.h` |
| `check-abi` | 由 `selftest -EmitC` 生成的 C 文件（全是 `C_ASSERT`，含码表属性、入出参大小、信封与计数块布局）用 MSVC 编译 | `pwsh -NoProfile -File tools\check-abi.ps1` |
| `hosttest1` 的 H2 组 | 请求信封与嵌套数据助手的规则；本模块的渲染段码经它解析嵌套数据 | `pwsh -NoProfile -File test\run.ps1` |
| `hosttest_core` 的 `KMD-DIAG-DESC calc` 组 | `driver/escape_calc.h` 的三条规则：0xE03 追加块容得下一整块才写（缓冲 200、440、952、1000、1032、1096、1120 与各短一字节）；接口查询日志的去重表（同键、异键、表满）；0xE05 的端口号（0、1 合法，2、`0xFFFFFFFF` 拒绝） | `pwsh -NoProfile -File test\run-core.ps1` |
| `hosttest_core` 的 `KMD-DIAG-DESC escape-policy` 组 | `driver/escape_calc.h` 的两条规则：管理级码的放行判定 `RkgEscAdmit`（设备位 → 设备的管理员位 → 调用线程的有效令牌 → 虚拟机进程 → 开关；开发板实测的管理员设备与现场令牌、渲染级与公开级码不受后四项影响、0x811 与 0x812 的三种关状态）与开关的读回判定 `RkgEscPhysSwitch`（只有 `REG_DWORD` 1 才算开，缺值、类型不对、取值是别的分开） | `pwsh -NoProfile -File test\run-core.ps1` |
| `run-kshim` 的 `test_kmd_mem` | 0x80F 的整段读取持 `Eng->McuWinLock`：一条线程持这把锁时查询停在等锁上，放锁之后才返回，主机上没有页表时回 `STATUS_INVALID_PARAMETER` 且不写出参；锁序图核对 `Dev->CtlLock` → `Eng->McuWinLock`。0x80E 的走表要先过 `HwRundown`，主机上没有上电，这条路径在 kshim 里走不到，按代码核对 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_mem` |
| `test-tools` 的 DISPLINK 组（`tools/test/cases/tools/06-gpudiag-disp.ps1`；mock 单测，不随本仓库发布） | `gpudiag link` 的两种出参长度：按头文件偏移造的 272 B 第 1 版出参逐字段核对打印、392 B 第 2 版（段首 272、每段 40 B）多打三行诊断；出参短 1 字节、272 B 上写 `Version 2`、392 B 上写 `Version 1` 三条都回错且不出半截（mock，不碰板） | — |

内核侧的编译期核对在 `driver/escape.c` 里，编过就成立：共享头的用户态结构与内核第 0 段结构逐个比大小和偏移，码表里的渲染段大小与第 1 段结构比，DDI 计数下标与 `wddmif.h` 的枚举逐项比。

## 开发板测试

| 工具 | 命令 | 判据 |
|---|---|---|
| `kmtprobe` | `counters`、`escctx` | 0xE01 返回成功，且 `magic`、`abi`、`size` 与共享头一致（ABI 4 为 1048） |
| `kmtprobe` | `loopback <n>` | 载荷逐字节回读一致；1 MiB 档按 1 MiB 信封上限收成 1048540 字节 |
| `kmtprobe` | `irqtest` | 前后各读一次 0xE01，该路 `isr_claimed` 增量至少 1，且延迟不超过 50 ms；`Fired` 只作参考 |
| `kmtprobe` | `walk -Va <地址>` | 逐级表地址可读、叶描述符是有效页，`levels`、`flags` 与期望一致 |
| `kmtprobe` | `scanseg` 光圈段探针 | 0xE03 报出测试分配的段号与段内地址；段不可用时判 INFO |
| `gpudiag` | `loopback <n>...` | 每档载荷逐字节比对 |
| `gpudiag` | `irqtest` | 该路 `isr_claimed` 增量至少 1，延迟不超过 50 ms；适配器级 `NotOurs` 单列，超过 4 记警告 |
| `gpudiag` | `disp` | `size` = 200、`version` = 1 或 2；光圈基址/长度、已映射字节、MAP/UNMAP/故障计数与 0xE03 一致 |
| `kmtsmoke` | 各提交轮次 | 前后两次 0xE01 的差值符合该轮的预期（例如分配建成数等于释放数） |

调用前提：管理级码要以 elevated 管理员运行；Level 2 码由工具自动置 `Flags.HardwareAccess`；渲染级码要带设备。

### 0xE04 DISP_LINK 的两种出参长度

判定依据是共享头 `driver/rk3588gpu_wddm.h` 第 16b 节：出参容量 272～391 B 时驱动只写第 1 版（`rkgpu_disp_link`，块头 `Size = 272`、`Version = 1`，逐字节与加入第 2 版之前相同）；容量不小于 392 B 时写第 2 版（`rkgpu_disp_link2`，块头 `Size = 392`、`Version = 2`，前 272 B 之后接 `rkgpu_disp_diag_tgt Tgt[3]`，目标 0、1、2 各 40 B）。

| 步 | 命令 | 要看的行 | 判据 |
|---|---|---|---|
| 1 | `pwsh -NoProfile -File tools\gpudiag.ps1 link -OutLen 272` | 首行 `link: OK  size 272 version 1, gpu_display …`；两个 `port0:` / `port1:` 行；末行 `note: -OutLen 272 gives the version-1 capacity only, …` | 块头是 272 / 1；**没有** `target 0:`～`target 2:` 三行（第 2 版诊断段）；退出码 0 |
| 2 | `pwsh -NoProfile -File tools\gpudiag.ps1 link -OutLen 392` | 首行 `link: OK  size 392 version 2, …`；两个口行；`target 0:`、`target 1:`、`target 2:` 各一行 | 块头是 392 / 2；三个目标段齐全（每行 `connectivity … substatus 0x…`）；退出码 0 |
| 3 | 比对第 1、2 步的两个 `port:` 行 | 第 2 版的前 272 B 原样 | 两个口行逐字节相同（`reg_age_ms` / `err_age_ms` 除外，两次查询时刻不同） |
| 4 | `pwsh -NoProfile -File tools\gpudiag.ps1 link`（不给 `-OutLen`） | 同第 2 步 | 缺省 = 自动先要 392；旧驱动只回 272 时按第 1 版打印并多一行 `note: driver returned version 1 (no display diagnostics section)`，退出码仍为 0 |

判据不符时的输出：钉死长度（`-OutLen 272` 或 `392`）时，块头或回写长度与容量对不上就逐项打 `ERROR: link: obj=rkgpu_disp_link field=Size|Version want=… got=… (-OutLen …)`（`obj=rkgpu_esc_hdr field=args_size …` 是驱动实际写出的字节数），退出码 3；块头落在两版之外（例如 272 / 2）时打 `ERROR: link: block size … version …, want 272 / 1 or 392 / 2`，退出码 2。`-OutLen` 只认 0（自动）、272、392，其它值在发请求之前按用法错误拒绝，退出码 2。

同一组判据在编辑 `gpudiag` 之后先在本机 mock 上过一遍（上一节的 DISPLINK 组），再上板；两档都在开发板上跑，判读只看上表列出的行。

`kmtprobe` 一侧：`kmtprobe link [272] [392]` 走同一组判据（每档一行 `LINK PASS|FAIL`，块头 `Size` / `Version` 与回写的 `args_size` 对容量，392 时再打三行 `LINK target=`；不符时打 `obj=` / `field=` / `want=` / `got=`，用法见 [kmtprobe 的工具文档](../../../testing/board/kmt-tools/README.md)）。`escmatrix` 的 0xE04 行仍按码表最小出参（272）发一次、只记 `nt=` 与信封 `status=`，不作这一项的判据。

## 开发板切片

切片写在同一目录的 `board-checks.psd1`，运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module KMD-DIAG-DESC:log-acl`。本模块现有的切片：

| 切片 | 核什么 | 期望 |
|---|---|---|
| `escape-policy` | 管理级码在 Escape 现场的复核与 0x811、0x812 的开关 | 诊断类切片：先把 `Parameters\DiagPhysAccess` 设为 0（读回核对，组末运行器还原原值），不重启 GPU 设备（驱动在每一笔 0x811、0x812 判定之前重读这个值）。已提升的管理员经 `gpudiag rphys 0xFD7C0000 1` 被拒：`ERROR: rphys: driver status 0xC0000022 (STATUS_ACCESS_DENIED, EACCES)`、`hint: READ_PHYS and WRITE_PHYS are off: set Parameters\DiagPhysAccess = 1 …`，内核日志有 `escape READ_PHYS (0x811) refused at diag phys access: Parameters\DiagPhysAccess 0x0 (want REG_DWORD 1, read again for this escape)`；接着在运行中把开关改成 1（`reg add`，不重启），同一笔 `rphys` 打出 `rphys: OK` 与 `  0xFD7C0000 = 0x…`，内核日志有 `escape diag phys access: off (the value is not 1) -> on (0x0 -> 0x1); …`；同一个码由受限令牌的进程（`runas /trustlevel:0x20000`）发时同样被拒：`gpudiag` 开头的 0x800 先被拒，输出先是一行 `note: get_state: driver status 0xC0000022 (STATUS_ACCESS_DENIED, EACCES): this process is not an elevated administrator, …`，再是 `ERROR: rphys: driver status 0xC0000022 (STATUS_ACCESS_DENIED, EACCES)`，内核日志的拒绝行是 `… refused at admin rights: device FFFFDB8E0401F1A0 was not created by an elevated administrator`（设备按 `%p` 打，16 位大写十六进制、没有 `0x` 前缀）；经 ssh 的 `gpudiag state` 照常打出 `state: OK` |
| `log-acl` | `C:\rock5t\gpu\logs` 的访问控制表与两个安装时写下的驱动开关 | `ACL protected True`、`ACL owner S-1-5-32-544`；只有 `ACE S-1-5-18 FullControl Allow inherited False` 与 `ACE S-1-5-32-544 FullControl Allow inherited False` 两条；S-1-5-32-545、S-1-1-0、S-1-5-11 的任何 `Allow` 都判失败；`reg query …\Parameters /v LiveLog` 读到 `LiveLog REG_DWORD 0x1`；`reg query …\Parameters /v DiagPhysAccess` 读到 `DiagPhysAccess REG_DWORD 0x1`，且 `gpudiag rphys 0xFD7C0000 1`（CRU 窗口，常开域）打出 `rphys: OK` 与 `  0xFD7C0000 = 0x…` |

`log-acl` 的前置：装的是带本改动的包，且安装脚本跑过（`Set-GpuLogDirAcl` 装表、`Set-GpuLiveLogOn` 写 `LiveLog` = 1、`Set-GpuDiagPhysAccessOn` 写 `DiagPhysAccess` = 1）。同包回归：内核日志文件照常增长；`gpudiag state` 的 flags 含 `LIVELOG`；宿主上 `gpudiag state` 的视频作业计数照常非 0。0xE08 对来宾只交头五项要起一个 `GpuPv` 来宾才能上板，按主机单测（`test/core/test_vid_diag.c` 的 `VID-PLAT-DIAG state` 一节）闭环。

`escape-policy` 的前置与判读：装的是带本改动的包，且安装脚本跑过（它把 `DiagPhysAccess` 写成 1，切片的组首再写成 0，组末还原成 1）。受限令牌那一步用 `runas /trustlevel:0x20000` 起一个受限令牌的 `pwsh` 7 跑同一个 `gpudiag rphys`：`runas` 不等子进程结束，步骤脚本先把命令写进 `%TEMP%` 下的 `.cmd` 并等它的输出文件出现 `ERROR: rphys` 再打印，所以输出里有 gpudiag 的行就说明启动成功。0x800 是管理级码，受限令牌发的 `GET_STATE` 同样被拒（内核日志 `escape GET_STATE (0x800) refused at admin rights`）；`gpudiag` 遇到开头这一笔因权限被拒时只打 `note` 行，照常发 0x811，所以这一步核的是 0x811 自己的拒绝行。输出里只有 `ERROR: get_state` 而没有 `ERROR: rphys` 时，0x811 没有发出，这一步判 FAIL，先核对运行的 `gpudiag.ps1` 是否与驱动同包。各拒绝行按（步骤，码）在一次驱动装载内只写第一次，所以这一步与 `phys` 一步的内核日志判据要在装上驱动后第一次运行本切片时取；同一次装载里重跑本切片，这两行只计数，不再写出。从 ssh 会话（会话 0）起不来时输出里只有 `no output from the standard-user call: runas exit <码>` 或 `runas` 自己的错误文字，这一项判 FAIL：改为手动在一个非提升的命令行窗口运行同一条 `rphys` 命令，拒绝对照内核日志仍有 `refused at admin rights`。开关为 0 与为 1 两组都在本切片里核：驱动在每一笔 0x811、0x812 判定之前重读，运行中改值不必重启 GPU 设备，所以同一切片里先关后开即可，不必中途重启。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module KMD-DIAG-DESC[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/escape.c`、`gpu-win:driver/escape_calc.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_diag` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `check-abi` | L2 | `pwsh -NoProfile -File tools\check-abi.ps1` | `^RESULT: OK  \(gpudiag\.ps1 matches ` |
| `escape-policy` | 切片 | `KMD-DIAG-DESC:escape-policy` | — |
| `log-acl` | 切片 | `KMD-DIAG-DESC:log-acl` | — |

- `源码` 只写 `driver/escape.c`（信封、码表查找、权限与各码的分发）与 `driver/escape_calc.h`（文件头写明归本模块：放行判定 `RkgEscAdmit`、开关读回 `RkgEscPhysSwitch` 与 0xE03 追加块等规则，只有本模块的提交改过它）。码表与结构所在的 `driver/rk3588gpu_wddm.h`、令牌判法 `RkgCallerThreadIsElevatedAdmin` 所在的 `driver/ddi_ctx.c`、每笔重读开关的 `driver/device.c` 与诊断工具 `tools/gpudiag.ps1` 都是各模块共用的文件，写进这一行之后别的模块一改就让本模块的读数变旧；码表与工具的一致由 `check-abi` 判，放行与开关读回的纯函数由 `unit` 判。
- `unit` 运行整份核心主机自测，本模块的是 `KMD-DIAG-DESC calc` 与 `KMD-DIAG-DESC escape-policy` 两组（判定表 23 组输入、开关读回 6 组与拒绝次序）；别的组失败时这一项同样不通过。
- `kshim` 把整份驱动编进 kshim 运行 `test_kmd_diag`，走 `escape.c` 的真实分发：开关缺省时 0x811 按 `diag phys access` 拒绝，0xE10 缺 `hDevice` 拒绝，0x811 的两个 HDMI 只读窗口按许可表与时钟守卫判。同一份用例另有注册表开关与画面回读的组，它们失败时这一项同样不通过。
- `check-abi` 判 `gpudiag.ps1` 的码表、结构与 `C_ASSERT` 与共享头逐项一致（含 0x811、0x812 的管理级属性）：工具与驱动不同步时，两个切片的拒绝行与放行行都无从判读。
- `escape-policy` 判管理级码的现场复核与 0x811、0x812 的开关：已提升的管理员在开关为 0 时被拒、拒绝行写出值名与取值，运行中改成 1 后同一笔放行，受限令牌的进程被拒在 `admin rights`，经 ssh 的 `gpudiag state` 照常通过。全部读 `gpudiag` 的输出行、`reg query` 与内核日志；受限令牌那一步由切片自己经 `runas /trustlevel:0x20000` 起进程，不要人在场（上一节“起不来时手动运行”是排查办法，不是判据）。两条内核日志拒绝行每次驱动装载只写第一次，要在装包后第一次运行本切片时取。
- `log-acl` 判日志目录的访问控制表、安装脚本写下的 `LiveLog` 与 `DiagPhysAccess`，以及开关为 1 时 0x811 读 CRU 窗口成功，同样只读结构化输出。
- 0xE00～0xE05 各码的板上读数只有“验证记录”里的手工结果，没有切片，本表不判；0xE01 的计数由 `KMD-LC-CAPS:caps-base` 读，那一片判的是能力查询计数且要整板重启，不收进本表。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.737 | 0xE04 第 2 版通过：`gpudiag link` 返回 `size 392 version 2`；两个口的行与 30.0.1126.430 上第 1 版的基线逐行相同（`reg_age_ms`、`err_age_ms` 除外）；三个目标的诊断行为目标 1 `connected`、`modeset yes`、`monitor ready`、`scanout active`、`error none`、`substatus 0x0`，目标 0、2 `not_connected`、`substatus 0x4` |
| 2026-11-26 | 30.0.1126.737 | 0xE04 只给 272 字节出参时回第 1 版一项未做：`gpudiag` 与 `kmtprobe` 都没有指定出参长度的参数 |
| 2026-12-12 | 本机 mock（未上板） | 0xE04 出参长度两档接上：`gpudiag link -OutLen 272` 打 `link: OK  size 272 version 1, …` 与两个口行、无三行诊断；`-OutLen 392` 打 `link: OK  size 392 version 2, …` 加 `target 0`～`target 2`；给 272 而块头写 `Version 2` 时打 `ERROR: link: obj=rkgpu_disp_link field=Version want=1 got=2 (-OutLen 272)`、退出码 3；不给 `-OutLen` 时行为与改前相同（先要 392、旧驱动回 272 打 note）。上板两档待跑 |
| 2026-12-12 | 本机（未上板） | `kmtprobe link` 接上同一组判据：`link 272` / `link 392` 两档的块头、回写 `args_size` 与三行 `LINK target=` 各自判 PASS，不符打 `LINK FAIL out_len=… obj=… field=… want=… got=…`；x64 编译 0 警告（`BUILD-KMTPROBE: OK`）。上板两档待跑 |
| 2026-11-26 | 30.0.1126.430 | 0xE04 第 1 版基线：`link: OK size 272 version 1, gpu_display 1, port_mask 0x07`，口 1 `pixel_khz 148500` |
| 2026-10-22 | 0.0.1022.1122 | 0xE01 两次快照通过：`nt=0`、`esc_status=0`、`magic=0x44474B52`、`abi=4`、`size=1048` |
| 2026-10-22 | 0.0.1022.1122 | 0xE02 走表通过：4 级、`flags=0xC9`（有根表、根表地址是观察值、已链接、已映射）、叶描述符有效；同一份输出的属性位与期望一致 |
| 2026-10-21 | 0.0.1021.2124 | 0xE03 读出 `disp: OK`：`size` 200、`version` 1、段 128 MiB、扫描地址与计数都有值 |
| 2026-11-22 | 30.0.1122.648 | 0xE0B `VIDEO_DEC_RESULT` 按用户序号读回解码作业的判定：未运行，等 D3D12 视频解码统计接上 |
