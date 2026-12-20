# 能力与配置核对的排障

本文件按现象列原因、怎么查与处理。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 设 `Mpo` = 2 后每次开机 dwm 起来约 2 秒就 `E tdr: ResetFromTimeout`，约 1 分钟蓝屏 `VIDEO_TDR_FAILURE (116)`；开关一直留在 2，之后每次开机都蓝屏，最后停在固件标志加 "Please wait" | 探查档报告了多平面叠加，完成上报没跟上（原因与修法见[多平面完成上报的排障](../plane-vsync/troubleshooting.md)）；开关没有人改回去，因此每次开机重演 | 内核日志有 `disp.mpo: Mpo 2 (registry)` 与 `qai: multi-plane overlay support 1`；蓝屏转储的 Arg4 是 `0xd`，栈是 `VidSchiCheckHwProgress → VidSchiReportHwHang → TdrIsRecoveryRequired → TdrBugcheckOnTimeout` | 驱动在第一次超时恢复之后把持久状态键里的 `Mpo` 改回 0 并刷盘（参数键里的 2 不动，读取时持久状态优先），日志写 `disp.mpo: probe mode exit (…)`。蓝屏之前没写成功时（日志是 `E` 或没有这一行），在 Armbian 下按 `tools/recover.sh` 挂载 Windows 分区改注册表，或装回不报能力的包 |
| `disp.mpo: probe mode exit (…)` 是 `E`，状态码非 0 | 打开持久状态键或写值、刷盘失败 | 看行里三个状态码：写值、打开持久状态键、刷盘（`0xc0000225` = 没走到刷盘） | 手工找到服务键下带 `Mpo` 的子键并改成 0 再重启（驱动写在持久状态键，参数键里的 2 不改） |
| 设 `Mpo` = 1 后 `d3d11probe -mpo` 的 `overlay` 一直是 0，日志里有 `W disp.mpo: check source <源> rejected (Mpo 1): plane <序号> layer <层号> window <窗口>, field <字段>, value <取值>` | 某一组平面确实不合格：整次调用按源分组逐组判，拒的是那一个平面。日志里的 `plane` 是整次调用里的序号、`source` 是它所属的源 | 看行里的源、平面序号、窗口与字段：`window` 是 `none` 表示层号在池里没有对应窗口（池不可用或层号越界），`pool plane count` 表示本组池放不下这么多平面，`scale factor (1/1000)` 是倍率超了本类窗口的上限 | 按字段码改请求或改布局。去重键是（源，字段码），同一个原因仅写第一次，后面仅计数 |
| 一次核对里带两个源的平面时，只要有一个平面属于别的源，整次就被拒（拒绝行的字段是 `VidPnSourceId`，尾部写平面的源与第 0 个平面不同） | 驱动拿第 0 个平面的源当整次调用的源 | 看拒绝行的 `source` 都是 0、`value` 是第二个平面的源号 | 换按源分组核对之后的包：每个平面按自己的源分组核对，两个源各判一遍 |
| 核对拒绝 `field SDRWhiteLevel, value 0 (0x00000000)`，而同一设置与取值在另一个包上核对通过 | 拒绝来自只许白点 1000 的判据。放行 0 的改动在分支上，而那个包是从主仓库 `main` 的树出的，`main` 里没有这条改动 | 两包对同一取值一拒一放；在包的 `out\<时间>\wddm\rk3588gpu.sys` 里搜分支独有的字符串（例如 `the layer index is beyond`），搜不到就是包里的驱动比分支旧；`logs\build\<时间>\build.txt` 第二行写的是生成驱动包的根目录 | 生成驱动包前把分支合进 `main`，或直接从含那条改动的树生成驱动包。看包里的 `rk3588gpu.sys` 有没有当次的字符串，比看提交号可靠 |
| 核对拒绝 `field Format, value 31`，行尾 `10-bit linear cannot be scanned` | 平面是线性 10 位主表面；VOP2 只在 Cluster 加 AFBC 上扫 10 位 | 看分配记录的布局与窗口：布局 0，或窗口不是 Cluster | 用户态缺省把主表面建成 AFBC：查用户态日志的 `afbc primary:` 一行，是 `off (env …)` 时删去该进程设的环境变量 `RK_UMD_AFBC_PRIMARY=0`（只对设了它的进程生效）；是 `off (kernel hw flags …)` 时内核报告某个口的桌面窗口不是 Cluster 窗口，按内核日志 `qai: afbc scanout` 一行的口号与窗口号查桌面窗口；`DeskCluster` 保持缺省 3；线性 10 位交给 dwm 合成 |
| 核对拒绝 `field Format, value 31`，行尾 `10-bit afbc needs a cluster window` | AFBC 10 位平面落在 Esmart 窗口 | 看行里的窗口与 `DeskCluster` | 设 `DeskCluster` = 3，或把平面放到 Cluster 窗口 |
| 核对拒绝带源矩形字段、行尾写源矩形越出分配 | AFBC 平面只取分配里的一块，越出分配时拒 | 看源矩形与分配宽高 | 把源矩形收进分配之内；可以裁一块，不要求整幅 |
| `mpo check` 里两个源各记一次拒绝，内核日志仅有失败那个源的一行原因 | 原因行按失败组写一行，整次拒绝让另一个源也记了拒绝，但它的平面没有被单独判过 | 拒绝行写的是 `source <失败源>`；另一个源的 `reject` 计数在 `mpo check` 里涨了、日志里没有它的 `check source` 行 | 换带归属行的包：另一个源有一行 `the call was rejected for source <失败源> (…); no plane of this source was judged`。这种行按源仅写第一次 |
| 核对拒绝 `field LayerIndex (used by two planes), value <层号>` | 同一次调用的平面表里有两个平面写了同一个层号，其中一个可能还关着 | 看拒绝行的 `layer` 与 `value`：两者相同，平面表里另有一项的层号也是它 | 每个平面按自己的层号提请求，一层仅提一次；同一层既开又关也算两次。归位规则与第 3 版翻页共用，核对放行的组合翻页不会再按层号拒 |
| 能力行写 `port unknown, pool by port <口>` | 那一刻 `CommitVidPn` 未记下这个源连哪个口（重启设备之后、第一次提交之前），端口仅能改用上一次提交留下的目标位图 | 能力行的 `call` 序号很小、紧跟在 `start device` 之后；同一台机器的核对行在系统提交完拓扑之后才报 `port 1` 一类 | 不用处理：这是如实报告。要按能力数判断口时，看系统提交之后的那些能力行；池按括号里的口算，两个口的池一样时数值不受影响 |
