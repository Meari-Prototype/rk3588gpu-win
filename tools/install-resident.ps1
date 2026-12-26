# install-resident.ps1：板上（管理员 pwsh 7）把常驻配置装上 / 覆盖升级上去。
#   常驻配置 = 长期 GPU 显示：wddm 变体 KMD（含 DriverStore 里的 UMD 与放行文件）；开机即由 dwm 在 Mali 上
#   合成主桌面。只有这一种装法：不再带 HDMI 显示驱动与虚拟显示器，`-Display` 只认 gpu。
#   每个组件都是同 HWID 覆盖升级、不先卸；设备上已是本包的同一份文件（版本 + 关键文件哈希）就跳过。
#   旧路径只能经存档的回退包回去（0.0.1025.218），步骤见 docs/install/setup/display-fallback/。
#   不自己重启：pnputil 的 3010 如实汇总成退出码 3010 并打印重启命令。
#   按组件判断：包的 build-info.txt 给每个组件记一个内容标识（tools\build.ps1 的组件表）。依据是 <GpuRoot>\installed-state.json
#   里该组件装完的记录；设备在用版本的包目录（与本包同一上级目录下的 <设备的驱动版本>\build-info.txt）在场时另须与记录一致。
#   标识相同且设备正常时不装，汇总写 same（沿用设备上的旧版本）或 skipped；没有记录、标识不同或读不到、设备不在场或状态不对时
#   照装。每个组件开始装与装完都改写一次 installed-state.json：装包中途蓝屏后重新运行，已装好的组件判 same 或 skipped，
#   记为 installing 的与其余的组件补装。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-SET-RES
<#
.SYNOPSIS
  长期 GPU 显示的安装 / 覆盖升级入口（在包目录里跑，或 -PackageDir 指包）。-DryRun 只打印每一步的计划。
  -Display 只接受 gpu（缺省）。给其它值时报错，并打印经回退包回旧路径的两步命令。
  包带 idd\ 时（缺省带）同时装或升级虚拟显示器，新建的设备缺省启用；给 -VirtualMonitor off 时停用。
.DESCRIPTION
  1. 核包：先拒 tools\board\sync-pkg.ps1 留下的不完整目录（带 PARTIAL-SYNC.txt，或没有 SHA256SUMS），写明用 -Mode package
     补全；子目录缺自己的 SHA256SUMS 时同样先拒，写明缺哪一份（idd\SHA256SUMS：包带 idd\ 时；
     vulkan\SHA256SUMS：包带 vulkan\install-vulkan.ps1 且没给 -NoVulkan 时）；
     再 install-gpu.ps1 -VerifyOnly -Variant wddm（整包 SHA256SUMS，含 wddm\ 的 UMD 各件与拒绝名单文件）+
     必需文件（install-gpu.ps1、resident-recover.ps1、wddm\rk3588gpu.inf、UMD 各件、wddm\rk_umd_deny.txt、
     ACPITABL.DAT，给 -NoAudioNodes 时改为 ACPITABL-no-audio.DAT）；读 wddm INF 的 DriverVer。新包没有 disp\。
     idd\ 缺省在；不在时第 6b 步只报告。
  2. 现状（只读）：DisableAutoAcpiPostDeivce、Parameters\GpuDisplay、GPU 设备、ACPITABL.DAT 是否同选中的包内表；
     旧路径留下的对象照实报告：rk3588disp 服务的 Start、ACPI\RKCP3006\1 设备、所有 RK3588IDD 节点。
  3. KMD：Display 类、OK、版本 == 包、FileRepository 里 rk3588gpu.inf / .sys / UMD 各件与包同哈希、UMD 注册对
     → 跳过；否则 install-gpu.ps1 -Variant wddm -DriverOnly -NoRollback -NoRestart（-NoVulkan 透传；第 1 步整包核过时另给
     -PackageVerified，它只再核要装的文件；第 1b 步装好日志目录的表时另给 -LogAclDone，它不再装一遍）。0 = 好；
     3010 = 要重启（继续后面的步骤）；其它 = 失败即停。装完把 Parameters\GpuDisplay 写成 1、
     DisableAutoAcpiPostDeivce 写成 0 并刷盘（长期 GPU 显示的两个值，在设备启动 / DriverEntry 读）。
      add-driver /install 自己会把匹配的设备重新起一次，所以本脚本不一律 pnputil /restart-device。装前
      记下驱动日志长度与 NTFS File ID，装后只数该位置以后的 "start device: OK" 行；单次轮转读取 .log.1 与新日志。
      版本已是本包且新行增加 = 已载入，不再重启；GpuDisplay 改过时重启设备（重启设备就会重读它，不必重启系统）。
      只有换 ACPI 表、pnputil 回 3010，或旧版 install-gpu 没在 add-driver 之前把 DisableAutoAcpiPostDeivce
      核到 0 时才要求重启系统。新版 install-gpu 在 add-driver 之前就按 GpuDisplay 把值核到目标，
      add-driver 自己那次设备启动读到 0 并撤销基本显示回退。
     install-gpu 的 wddm 分支按 Parameters\GpuDisplay 判这个全局开关的目标值（显示配置 0、render-only 1），
     不再一律写 1；本脚本仍按长期 GPU 显示在装包之后写回 0 并刷盘（旧版本脚本或中途中断留下的 1 由此清掉），
     任何一步抛错时 catch 里再写一次。
     UMD 件数随包识别——三件式（rk3588gpu_umd.dll = ARM64X 转发 + rk3588gpu_umd_arm64.dll +
     rk3588gpu_umd_x64.dll）三件都核；旧的单件式只核 rk3588gpu_umd.dll。旧包照认。
     wddm\ 另有 rk3588gpu_umd_x86.dll = 四件式，四件都核；没有它的包照三件式 / 单件式核。
  4. ACPI 表：System32\ACPITABL.DAT 与选中的包内表同哈希时不动。缺省选含两个 HDMI 音频节点的
     ACPITABL.DAT；-NoAudioNodes 改选 ACPITABL-no-audio.DAT。不同时，只有 GPU 驱动已在本包上核对通过
     才调 install-gpu.ps1 -SsdtOnly -SsdtReplace（并透传 -NoAudioNodes；先备份旧表到 <GpuRoot>\backup\<时间>\，
     再换选中的表），然后以 3010 结束并打印 `ACPI table replaced: reboot to apply`；驱动还没核对通过时不动表，只要求先重启再跑一次。
     换表必须在驱动之后：旧驱动遇到新表的 6 块显示内存资源会启动失败；新驱动在旧表上照常工作。
  5. UMD：软件键 UserModeDriverName = 3 × <FileRepository>\rk3588gpu_umd.dll；包的 wddm\ 另带 rk3588gpu_umd12.dll
     时要 4 项，第 4 项 = <FileRepository>\rk3588gpu_umd12.dll（D3D12 垫片，docs\d3d12\loading\build-load\）。
     UserModeDriverNameWow 缺省 3 项（三件式另要两份真 UMD 在同目录；四件式的 Wow = 3 ×
     <FileRepository>\rk3588gpu_umd_x86.dll）；包的 wddm\ 另带 rk3588gpu_umd12_x86.dll 时要 4 项，第 4 项 =
     <FileRepository>\rk3588gpu_umd12_x86.dll（D3D12 的 x86 实体，32 位进程直接装载）。拒绝名单文件与包内同字节——
     不同（例如 resident-recover umd-off 改过）就用 resident-recover.ps1 -Mode umd-on -PackageDir <包> 写回。
     进程里本包目录的 rk3588gpu_umd_arm64.dll 已在时，umd 行说明旧件钉在进程里，不打警告；只有旧件时才打。
  6. 旧显示路径留下的对象：只停用，不装、不卸载、不删除。rk3588disp 的 ACPI\RKCP3006\1
     （问题码 22，或 32 + Start 4 算已停用；停不掉时把服务的 Start 写成 4）与每个在场的 RK3588IDD 节点
     （问题码 22 算已停用）各调一次 pnputil /disable-device；已是停用状态的不动。新 ACPI 表没有
     ACPI\RKCP3006\1，这一项报 absent；只剩不在场记录（Present = False、问题码 45 = CM_PROB_PHANTOM）的同样报
     absent：第 2 步、第 6 步和汇总都写 absent，不调 pnputil。包带 idd\ 时 RK3588IDD 不在这一步停，
     归第 6b 步管（免得装完又被停掉、或停用后又被装起来）。
  6b. 虚拟显示器：包带 idd\ 时调 idd\install-idd.ps1 装或升级虚拟显示器驱动。组件设备不在时由扩展 INF
      在 GPU 设备上建（软件组件，硬件 ID SWC\RKCP3005_RK3588IDD，实例路径 SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...；
      GPU 设备不是 OK 时 install-idd 拒绝安装；扩展 INF 装上后等不到组件设备时 install-idd 回 3010，汇总写 REBOOT PENDING）；
      组件设备在场且停用（问题码 22）时用 -DriverOnly 换驱动（保持停用）；在场且启用时原地升级（保持启用）。
      旧路径留下的 ROOT\ / SWD\ 根设备由 install-idd 在组件设备装好后用 pnputil /remove-device 删掉，
      汇总行写出 migrated from。终态由 -VirtualMonitor 决定：on 启用；off 停用；不给时新建的启用、
      已在场的保持原状（旧根设备停用的，组件设备也停用）。包不带 idd\ 时只报告；给了 -VirtualMonitor
      而包不带 idd\ 时开头就拒。
  6c. 采集驱动：包内含 hdmirx\ 时在隔离作用域中校验并点源复用 install-gpu.ps1 的 Install-DriverPackage 安装 HDMI 输入采集驱动
      rk3588hdmirx（ACPI\RKCP3008，设备随测试 ACPI 表出现）。安装期间仅将装包前不在存储中的测试证书临时导入
      LocalMachine\Root 与 TrustedPublisher，返回时移除；在场设备未绑定到本包或版本不符时强制绑定，随后核对
      设备的驱动版本与 INF。设备不存在时驱动包仅进入驱动库，不判失败；驱动安装要求重启且设备尚未完成切换时记为
      REBOOT PENDING 并以 3010 退出；包内不含 hdmirx\ 时仅报告。
  6d. 输入音频驱动：包内含 hdmirxaud\ 时按同一套函数安装并核对 rk3588hdmirxaud（ACPI\RKCP3009）；设备不存在时
      驱动包仅进入驱动库，不判失败；包内不含 hdmirxaud\ 时仅报告。
  6e. 补丁版 pl330dma：包内含 pl330dma\ 时按同一套函数安装并核对三个 DMA 设备（ACPI\ARMH0330\*），在场设备仍用
      其他包或版本不符时强制绑定并逐个核对版本与 INF；正在使用的 DMA 设备要求重启（3010 / rebootRequired）且
      尚未完成绑定切换时记为 REBOOT PENDING 并计入重启原因，不判硬失败。包内不含 pl330dma\ 时仅报告。
  6f. 补丁版 rk3xi2c：包内含 rk3xi2c\ 时按 Windows 驱动排名安装，逐个核对在场的 I2C 控制器（ACPI\RKCP3001\*）
      所用驱动的版本与 INF。设备用的版本高于包内版本时（装比板上旧的包）Windows 不替换，判通过，汇总写
      kept <实际版本>，不记重启原因。设备要求重启时计入重启原因。包内不含 rk3xi2c\ 时仅报告。
  7. 把 install-gpu.ps1 / install-resident.ps1 / resident-recover.ps1 与包根的 hot-update-check.ps1 复制到 <GpuRoot>\tools\。
  8. UMD 日志清理：<UmdLogDir>\d3d10umd-*.log（每进程一个、跨启动累积）里最后写入早于
     -UmdLogDays（缺省 7）天的删除，输出删除数量；独占打不开的（进程仍运行）跳过。仅警告不判失败。
  汇总：kmd / acpi / umd / displays / vmon / hdmirx / hdmirxaud / pl330dma / rk3xi2c / hotupdate / umd-logs 每项一行（skipped / installed / kept / same / replaced /
  no-reboot / reboot / REBOOT PENDING / FAILED；没走到的写 not reached）；退出码 0 / 3010 / 1。日志 <GpuRoot>\logs\resident-<时间>.log。
  hotupdate 行写这次要不要重启系统：`no-reboot (<设备有没有被重启>)` 或 `reboot (<原因，几条用分号隔开>)`。
  （输出行避开 "upgraded" 一词——板上取输出的 grep -v "post-quantum\|upgraded\|store now" 会吞掉含它的行。）
  按组件判断（第 3、6b～6f 步）：本包 build-info.txt 的 component 行与该组件的依据比较内容标识。依据是实装状态里该组件
  装完的记录（见下文）；设备在用的驱动版本 <V> 的包目录 <包目录的上一级>\<V>\build-info.txt 在场时另须与记录一致。
  给 -CompareWith 时只按那一份文件比较，不看设备。
  - 标识相同：不装。依据的版本等于本包版本时汇总写 skipped (already <V>, content <标识>)；不同时写
    same (content <标识> as installed-state.json, confirmed by package <V> on the device; keeps <V>)，结果块之后另写一行
    same content, previous version kept: <组件> <V>, …。沿用的组件在装后核对中按内容相同算通过，不按版本号判失败。
  - 照装：-Force；没有该组件可用的记录（installed-state.json 不在、读不出、没有这一项、记为 installing、记的版本不是设备
    在用的版本）；本包没有该组件的行，或本包、记录里的标识是 dirty、unknown、not-in-package；包目录里的标识与记录不同；
    设备不在场、问题码不是 0 或 22、各实例的版本不一致；只按排名安装的组件（rk3xi2c）在设备在用版本的包目录不在、依据只有
    记录时，本包 INF 的版本高于设备在用的版本或两者比较不了（规则见 Get-RankedKeepVerdict；包目录在场并与记录一致时按内容判，
    本包版本更高也不装；不装的一行另写出两个版本）；KMD 另要 GPU 设备是 Display 类、OK、问题码 0，UMD 注册正确，
    且 OpenCL 注册与本包相符（规则见 Get-OpenClRegVerdict）；
    虚拟显示器另要没有旧根设备。每一步写一行 content <组件>: …，说明比较的结果或照装的原因；不装时行末写判定所依据的
    设备状态，例如 (devices: 3 device(s) on <V>, problem 0/0/0)，各在场实例的问题码按实例顺序用 / 分隔。
  - 第 3 步"同一个包已在运行"（版本、驱动库文件、UMD 与 OpenCL 注册都对上）另要实装状态记着本包版本的 KMD 已装完（installed 或
    skipped）。记为 installing 或没有记录时照装：装到一半蓝屏时设备可能已换上新驱动，版本一致不说明其余步骤做完了。
  - 虚拟显示器沿用时不运行 install-idd.ps1，仍按 -VirtualMonitor 的终态停用或启用。ACPI 表照旧按文件哈希比较。
  实装状态 <GpuRoot>\installed-state.json（-DryRun 只读不写）：schema 为 1；run 记最近一次运行（package 包版本、dir、
  state 为 in-progress、ok、reboot-pending 或 failed、started、finished）；components.<组件> 记 state（installing、
  installed、same、skipped）、id（内容标识）、package（写这一项的包版本）、installed_version（设备在用的驱动版本）、
  time 与 row（汇总行）。附属驱动只按排名安装（rk3xi2c）、全部在场实例保留了更高版本时，installed_version 记设备在用的
  那个版本，不记包内版本（Get-RecordVersion）。组件开始装之前写 installing，装完并核对通过后写 installed，不装的写
  same 或 skipped；每次先写同目录的临时文件并刷盘，再改名替换。键名以 version 结尾的值只放设备上在用的驱动版本：tools\gc.py 与开发板回收脚本
  把这类值当作实装版本保护，包版本只写在 package 键里。文件读不出时改名为 .bad-<时间> 留作排查，本次按没有记录处理
  （各组件照装）。同一时间只许一个运行改设备与这份文件（系统命名互斥体 Global\rock5t-install-resident，干跑不取）。
  记录的用法（Resolve-ComponentBasis）：
  - 记录可用 = state 为 installed、same 或 skipped，标识能比较，且记的 installed_version 等于设备在用的版本。版本不同
    说明驱动经别的途径换过（install-gpu.ps1、回退包、手工 pnputil），记录已过时，照装。记为 installing 说明上一次运行
    开始装它而没有记下结束（中途蓝屏或中断），照装。
  - 设备在用版本的包目录在场时，其中的标识须与记录相同，不同就照装：其中一份不可信又分不出是哪一份，多装一次只费时间，
    漏装会把旧驱动留在设备上。包目录不在（已被回收）时只按记录，只按排名安装的组件这时另比较版本（见上文）。
  - KMD 另核随它装进驱动库的细分组件行（umd-*、hmft、mjmft）：本包、记录与包目录里出现的每一行都要判相同，任一行不能
    判相同（包括本包缺这一行）时 KMD 照装。细分行在本包、记录与包目录里都写 not-in-package（例如都不带 OpenCL）
    算相同；只一处写 not-in-package、或包目录缺这一行时照装，由本包的 INF 写入或删去对应的注册值。
.PARAMETER PackageDir
  包目录；不给时用本脚本所在目录。
.PARAMETER Display
  显示路径，只认 gpu（缺省）：本入口只装长期 GPU 显示；给其它值时报错，并打印经回退包回旧路径的两步命令。
.PARAMETER VirtualMonitor
  虚拟显示器的终态：on 启用、off 停用；不给时新建的设备启用、已在场的保持原状。包不带 idd\ 时给这个参数在开头就拒。
.PARAMETER DryRun
  只打印每一步的计划：不取运行锁、不写日志与实装状态、不改设备与文件。
.PARAMETER Force
  GPU 内核驱动、虚拟显示器与四个附属驱动都装：不按"同一个包已在运行"跳过 KMD，也不按内容标识跳过；ACPI 表仍按文件哈希
  比较，与系统的表相同时不换。-ForceAll 是它的别名。
.PARAMETER CompareWith
  只与 -DryRun 一起用，不读设备。给 build-info.txt 时各组件的内容标识只与这一份比较，用于在电脑上预演两个包之间哪些
  组件的内容没变。给 .json 文件时按其中的实装状态记录比较（例如 tools\board\sync-pkg.ps1 取回的开发板
  installed-state.json），规则与板上相同（没有记录、记为 installing 的组件照装），用于预演板上的决定与中断后的重跑。
  只按排名安装的 rk3xi2c：给 build-info.txt 时依据是那份参照包的组件表，按内容判；给 .json 时不读板上的包目录，依据只有记录，
  本包 INF 的版本高于记录的 installed_version 就预演为照装（板上该版本的包目录在场时，真装按内容判）。
.PARAMETER ReadComponents
  只读，给 tools\board\crit-install.sh 的"一次读回"用：不核包、不取运行锁、不写日志与实装状态，取一回板上各组件的情况
  （实装状态记录、GPU / 虚拟显示器 / 采集 / 输入音频 / DMA / I2C 设备的版本与问题码、设备在用版本的包目录的组件表；
  ACPI 表按文件哈希），按 Get-ComponentInstallPlan 排出计划。输出每个组件一行
  "COMPONENT <名> <same|install> <标识> <版本> <原因>"，再一行 "PLAN install=<要装的,用逗号分隔> unchanged=<未变的>"，
  末行 "RESULT: OK (read only)"。读不出时按全部安装（照装多费一点时间，漏装会拿旧驱动判）。包里的组件行超出它能比较的范围时同样按全部安装。
.PARAMETER RecordUnchanged
  给 tools\board\crit-install.sh 的零安装用（一次读回全部组件未变、不进轮次）：不装任何组件，只把本包记为实装状态的
  最近一次装包（run 的 package、dir、state ok），各组件的记录不动。运行前的探测按这条记录认板上的包，判据的 {probe}、{pkg}
  也取它的目录；不记时仍是上一个包，运行判 INVALID run.setup，探针也是上一个包里的旧文件。写之前按 -ReadComponents 的同一套
  比较再判一遍全部组件：有要装的组件时不写，打印 "RECORD: not recorded: …" 与 "RESULT: FAILED (not recorded)"，exit 1；
  全部未变时写入，打印 "RECORD: package <版本> …" 与 "RESULT: OK (recorded only)"。不核包（不装文件；包目录不全时第 1 步照旧先拒），
  取运行锁，要管理员权限；不与 -DryRun、-ReadComponents、-Only、-Force、-CompareWith 同用。
.PARAMETER Only
  只安装列出的组件：crit-install.sh 按 ReadComponents 的计划给出，计划已比较过全部组件。列表里没有 kmd 时第 1b 步（日志目录
  的访问控制表与 LiveLog / DiagPhysAccess 两个开关）不做——它们只作用于 KMD 写的内核日志；UMD 日志清理也不做。此外
  ACPI 表与列出的组件相比又要换表时直接失败：那说明读回的结论错了，不悄悄换系统表。列表漏了要装的组件会漏装，读不出时不要给。
.PARAMETER NoVulkan
  不核对也不装 Vulkan ICD：核包时跳过 vulkan\SHA256SUMS，调 install-gpu.ps1 时透传 -NoVulkan。
.PARAMETER NoAudioNodes
  选择包根 ACPITABL-no-audio.DAT，安装后不声明两个 HDMI 音频 I2S 节点；缺省选择含这两个节点的 ACPITABL.DAT。
.PARAMETER RepairLogAcl
  日志目录的访问控制表已收紧时也逐个文件重写：缺省只补缺的，给这个开关时对目录内所有历史日志重新写。
.PARAMETER GpuRoot
  实装状态、日志、备份与工具副本的根，缺省 C:\rock5t\gpu。
.PARAMETER UmdLogDir
  UMD 日志清理的目录，缺省 C:\rock5t\tmp；清理其中的 d3d10umd-*.log。
.PARAMETER UmdLogDays
  UMD 日志保留天数：最后写入早于这么多天的删除，缺省 7。
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1 -NoAudioNodes
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1 -DryRun -GpuRoot F:\tmp\gpuroot
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1 -VirtualMonitor on   # 装完虚拟显示器保持启用
  pwsh -NoProfile -File out\<时间>\install-resident.ps1 -DryRun -CompareWith out\<上一个包>\build-info.txt   # 电脑上预演哪些组件判 same
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1 -Display legacy   # refused: use the fallback package
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$PackageDir = '',
  [string]$Display = 'gpu',
  # 虚拟显示器的终态。on = 启用；off = 停用；不给 = 新建的启用、已在场的保持原状。
  [ValidateSet('on', 'off')][string]$VirtualMonitor = '',
  [switch]$DryRun,
  # 按内容标识判断的组件都装（也不按"同一个包已在运行"跳过 KMD）；ACPI 表仍按文件哈希比较
  [Alias('ForceAll')][switch]$Force,
  # 与 -DryRun 一起用：各组件的内容标识一律与这份 build-info.txt（或 installed-state.json）比较，不看设备（在电脑上预演哪些组件判 same）
  [string]$CompareWith = '',
  # 只读：一次取回板上各组件的情况（实装状态、设备在用的版本与其包目录的组件表），打印 COMPONENT 行与一行
  # "PLAN install=<要装的> unchanged=<未变的>"，不改任何东西、不核包；crit-install.sh 用它决定装不装、装哪些组件
  [switch]$ReadComponents,
  # 零安装时只把本包记为最近一次装包（全部组件未变才写，组件记录不动）；crit-install.sh 不进轮次时用它，见 .PARAMETER
  [switch]$RecordUnchanged,
  # 只安装列出的组件（crit-install.sh 按一次读回的结论给出，覆盖了全部组件）。它们之外的组件仍按内容标识比较、不装；
  # 列出的组件里没有 kmd 时不写日志目录的 ACL 与两个驱动开关（这两件只作用于内核日志），也不清理 UMD 日志。
  # 列表漏了要装的组件会漏装，所以调用方必须按全部组件的比对给出；任何一步读不出时不要给这个参数（照装全部）
  [string[]]$Only = @(),
  # 快速通道已信包开关（与 -Only kmd 等协同）：跳过全包重复哈希、已收紧日志目录的 ACL 扫描与非目标组件查检，步骤行写时刻并清理上一个叠加包的 oem*.inf
  [switch]$Trusted,
  [switch]$NoVulkan,
  [switch]$NoAudioNodes,
  # 强制对日志目录内所有历史日志文件重新写入 ACL（缺省目录 ACL 已收紧时跳过逐文件 Set-Acl）
  [switch]$RepairLogAcl,
  [string]$GpuRoot = 'C:\rock5t\gpu',
  [string]$UmdLogDir = 'C:\rock5t\tmp',
  [int]$UmdLogDays = 7
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$dir = if ($PackageDir) { [IO.Path]::GetFullPath($PackageDir) } else { $PSScriptRoot }
$ssdtName = if ($NoAudioNodes) { 'ACPITABL-no-audio.DAT' } else { 'ACPITABL.DAT' }
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'
$GpuId = 'ACPI\RKCP3005\0'
$DispId = 'ACPI\RKCP3006\1'
# HRX-CAP：HDMI 输入采集设备（rk3588hdmirx），设备随测试 ACPI 表的 HRX0 节点出现
$HrxId = 'ACPI\RKCP3008\0'
# HDMI 输入音频设备（rk3588hdmirxaud，设备随测试 ACPI 表的 HRXA 节点出现）与
# 补丁版 pl330dma 的设备（固件 DSDT 自带的三个 DMA 节点，通配三个实例）
$AudId = 'ACPI\RKCP3009\0'
$Pl330Id = 'ACPI\ARMH0330\*'
# 固件中的 I2C 控制器，通配所有实例。
$RkI2cId = 'ACPI\RKCP3001\*'
# 虚拟显示器的设备节点：旧根设备（实例路径以 ROOT\ 或 SWD\ 开头、含 RK3588IDD），与扩展 INF 建出的组件设备
# SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&<实例>（开发板实测的形状）。
$IddRe = '^(ROOT|SWD)\\.*RK3588IDD'
# 组件设备按硬件 ID 认（SWC\RKCP3005_RK3588IDD 是硬件 ID，不是实例路径前缀）；读不出硬件 ID 时退回看
# 实例路径是否 SWD\DRIVERENUM\{...}#RK3588IDD&。与 idd\install-idd.ps1 的 Test-IddComponentDevice 同一规则。
# 第 3、4 步调 install-gpu.ps1 时另给的参数（纯函数，单测直接调）：本次运行已整包核过时给 -PackageVerified（它只再核要装的
# 文件），第 1b 步已装好日志目录的表时给 -LogAclDone（它不再装一遍）。两件都没做成时不给，install-gpu 照旧自己做。
function Get-InstallGpuDoneArgs([bool]$PackageVerified, [bool]$LogAclDone) {
  @(if ($PackageVerified) { '-PackageVerified' }) + @(if ($LogAclDone) { '-LogAclDone' })
}
# -Trusted 快速路径下若 Step 1b 确认日志目录与开关已就绪而跳过了整目录 ACL 扫描，向 install-gpu.ps1 补传 -LogAclDone。
function Get-TrustedInstallGpuExtraArgs([bool]$TrustedMode, [bool]$LogAclDone) {
  @(if ($TrustedMode -and -not $LogAclDone) { '-LogAclDone' })
}
# 展开 -Only 组件清单（支持逗号分隔与数组，小写去重；纯函数）。
function Get-NormalizedOnlyList([AllowNull()][string[]]$OnlyArgs) {
  $list = [Collections.Generic.List[string]]::new()
  foreach ($raw in @($OnlyArgs)) {
    foreach ($part in ("$raw" -split ',')) {
      $c = $part.Trim().ToLowerInvariant()
      if ($c -and -not $list.Contains($c)) { $list.Add($c) }
    }
  }
  return $list.ToArray()
}

# 目标包里的 install-gpu.ps1 没有声明某个开关时（回退到不认 -PackageVerified、-LogAclDone 的旧包）不传它，
# 免得 install-gpu 因未知参数失败、整步白跑；声明了就照传。按语法树读参数表，不运行脚本；读不到时一个都不传，
# install-gpu 照旧自己整包核哈希、装日志目录的表。
function Select-InstallGpuDoneArgs([string]$PackageDir, [string[]]$DoneArgs) {
  $declared = @{}
  $ig = Join-Path $PackageDir 'install-gpu.ps1'
  if (Test-Path -LiteralPath $ig -PathType Leaf) {
    try {
      $tok = $null; $perr = $null
      $ast = [Management.Automation.Language.Parser]::ParseFile($ig, [ref]$tok, [ref]$perr)
      if ($ast -and $ast.ParamBlock) { foreach ($pr in $ast.ParamBlock.Parameters) { $declared[$pr.Name.VariablePath.UserPath] = $true } }
    } catch { }
  }
  @($DoneArgs | Where-Object { $declared.ContainsKey($_.TrimStart('-')) })
}
# 读取包内子目录 SHA256SUMS 的哈希表（idd\、vulkan\，受 -NoVulkan 约束）。
function Get-PackageSubSumsMap([string]$PackageDir, [switch]$NoVulkan) {
  $map = [ordered]@{}
  foreach ($rel in @('idd\SHA256SUMS', 'vulkan\SHA256SUMS')) {
    if ($NoVulkan -and $rel -eq 'vulkan\SHA256SUMS') { continue }
    $full = Join-Path $PackageDir $rel
    if (Test-Path -LiteralPath $full -PathType Leaf) {
      $map[$rel] = (Get-FileHash -LiteralPath $full -Algorithm SHA256).Hash.ToLowerInvariant()
    }
  }
  return $map
}
# 校验包根目录的已核戳（.pkg-verified，纯函数）：戳存在、非重解析点、schema=1、sha256sums 与包根 SHA256SUMS 实测哈希相符，
# 且覆盖包内现存的子目录 SHA256SUMS（-NoVulkan 跳过 vulkan\）时返回 Valid=$true，调用方跳过整包 install-gpu.ps1 -VerifyOnly；
# 给 -Force、存在 PARTIAL-SYNC.txt 或任一校验不符时返回 Valid=$false 并写明原因。
function Test-PackageVerifiedStamp {
  param([string]$PackageDir, [switch]$Force, [switch]$NoVulkan, [switch]$Trusted)
  $stampPath = Join-Path $PackageDir '.pkg-verified'
  if ($Force) { return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = '-Force' } }
  if (Test-Path -LiteralPath (Join-Path $PackageDir 'PARTIAL-SYNC.txt') -PathType Leaf) {
    return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = 'PARTIAL-SYNC.txt is present' }
  }
  $sumsPath = Join-Path $PackageDir 'SHA256SUMS'
  if (-not (Test-Path -LiteralPath $sumsPath -PathType Leaf)) {
    return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = 'SHA256SUMS is missing' }
  }
  if ($Trusted) {
    $gotH = (Get-FileHash -LiteralPath $sumsPath -Algorithm SHA256).Hash.ToLowerInvariant()
    return [pscustomobject]@{ Valid = $true; Path = $stampPath; Source = 'trusted'; Summary = "source=trusted, sha256sums=$($gotH.Substring(0, 12))"; Why = '' }
  }
  if (-not (Test-Path -LiteralPath $stampPath -PathType Leaf)) {
    return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = '' }
  }
  try {
    $item = Get-Item -LiteralPath $stampPath -Force -ErrorAction Stop
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
      return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = 'verified stamp is a reparse point' }
    }
    $kv = @{}
    foreach ($raw in @([IO.File]::ReadAllLines($stampPath))) {
      $line = "$raw".Trim()
      if (-not $line -or $line.StartsWith('#')) { continue }
      $eq = $line.IndexOf('=')
      if ($eq -gt 0) { $kv[$line.Substring(0, $eq).Trim().ToLowerInvariant()] = $line.Substring($eq + 1).Trim() }
    }
    if (-not $kv.ContainsKey('schema') -or $kv['schema'] -ne '1') {
      return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = 'unsupported or missing schema in verified stamp' }
    }
    $wantHash = if ($kv.ContainsKey('sha256sums')) { $kv['sha256sums'].ToLowerInvariant() } else { '' }
    if ($wantHash -notmatch '^[0-9a-f]{64}$') {
      return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = 'missing or malformed sha256sums in verified stamp' }
    }
    $gotHash = (Get-FileHash -LiteralPath $sumsPath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($gotHash -cne $wantHash) {
      return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = "SHA256SUMS hash differs from verified stamp (stamp $($wantHash.Substring(0, 12)), file $($gotHash.Substring(0, 12)))" }
    }
    $actualSubs = Get-PackageSubSumsMap $PackageDir -NoVulkan:$NoVulkan
    $stampSubs = @{}
    if ($kv.ContainsKey('subsums') -and $kv['subsums']) {
      foreach ($pair in @($kv['subsums'] -split ',')) {
        $p = "$pair".Trim()
        if (-not $p) { continue }
        $sep = $p.IndexOf(':')
        if ($sep -le 0) {
          return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = "malformed subsums entry '$p' in verified stamp" }
        }
        $stampSubs[$p.Substring(0, $sep).Trim().Replace('/', '\').ToLowerInvariant()] = $p.Substring($sep + 1).Trim().ToLowerInvariant()
      }
    }
    foreach ($rel in @($actualSubs.Keys)) {
      $rk = $rel.ToLowerInvariant()
      if (-not $stampSubs.ContainsKey($rk)) {
        return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = "verified stamp does not cover $rel" }
      }
      if ($stampSubs[$rk] -cne $actualSubs[$rel]) {
        return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = "$rel hash differs from verified stamp" }
      }
    }
    $src = if ($kv.ContainsKey('source') -and $kv['source']) { $kv['source'] } else { 'unknown' }
    $summary = "source=$src, sha256sums=$($gotHash.Substring(0, 12))$(if ($actualSubs.Count) { ", subsums=$($actualSubs.Count)" })"
    return [pscustomobject]@{ Valid = $true; Path = $stampPath; Source = $src; Summary = $summary; Why = '' }
  } catch {
    return [pscustomobject]@{ Valid = $false; Path = $stampPath; Source = ''; Summary = ''; Why = "unreadable verified stamp ($($_.Exception.Message))" }
  }
}
# 写入包根目录的已核戳（先写临时文件再改名替换），供同一包的后续轮次或复装跳过整包哈希。
function Write-PackageVerifiedStamp {
  param([string]$PackageDir, [string]$Source = 'verify-only', [switch]$NoVulkan)
  $sumsPath = Join-Path $PackageDir 'SHA256SUMS'
  if (-not (Test-Path -LiteralPath $sumsPath -PathType Leaf)) { return $false }
  $h = (Get-FileHash -LiteralPath $sumsPath -Algorithm SHA256).Hash.ToLowerInvariant()
  $subs = Get-PackageSubSumsMap $PackageDir -NoVulkan:$NoVulkan
  $subText = (@($subs.Keys | ForEach-Object { "${_}:$($subs[$_])" }) -join ',')
  $lines = @(
    'schema=1'
    "sha256sums=$h"
    "subsums=$subText"
    "source=$Source"
    "time=$((Get-Date).ToString('o'))"
  )
  $stampPath = Join-Path $PackageDir '.pkg-verified'
  $tmp = "$stampPath.tmp-$PID"
  [IO.File]::WriteAllLines($tmp, [string[]]$lines, [Text.UTF8Encoding]::new($false))
  [IO.File]::Move($tmp, $stampPath, $true)
  return $true
}
function Test-IddComponent($Device) {
  if (-not $Device) { return $false }
  $hw = @(if ($Device.PSObject.Properties['HardwareID']) { $Device.HardwareID | Where-Object { $_ } })
  if ($hw.Count) { return [bool](@($hw | Where-Object { "$_" -ieq 'SWC\RKCP3005_RK3588IDD' }).Count) }
  $id = if ($Device.PSObject.Properties['InstanceId']) { "$($Device.InstanceId)" } else { '' }
  return [bool]($id -match '^SWD\\DRIVERENUM\\\{[0-9A-Fa-f-]+\}#RK3588IDD&')
}
$ClassRoot = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class'
$PostName = 'DisableAutoAcpiPostDeivce'
$GdKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
$Pwsh = (Get-Process -Id $PID).Path
$FallbackVersion = '0.0.1025.218'
$FallbackDir = "C:\rock5t\drivers\rk3588gpu\$FallbackVersion"
# UMD 件数随包识别（口径同 install-gpu.ps1）：wddm\ 有任一伴随件 = 三件式（ARM64X 转发 + arm64 + x64），三件都要；
# 都没有 = 旧的单件式。本脚本拷进 <GpuRoot>\tools\ 后拿旧包跑（回退）照样认。
$UmdFiles = @('rk3588gpu_umd.dll')
if ((Test-Path -LiteralPath (Join-Path $dir 'wddm\rk3588gpu_umd_arm64.dll')) -or (Test-Path -LiteralPath (Join-Path $dir 'wddm\rk3588gpu_umd_x64.dll')) -or
    (Test-Path -LiteralPath (Join-Path $dir 'wddm\rk3588gpu_umd_x86.dll'))) {
  $UmdFiles = @('rk3588gpu_umd.dll', 'rk3588gpu_umd_arm64.dll', 'rk3588gpu_umd_x64.dll')
}
# wddm\ 另有 rk3588gpu_umd_x86.dll = 四件式，UserModeDriverNameWow 要指向它；没有它的包（旧包，含回退旧包）
# Wow 仍是转发 DLL rk3588gpu_umd.dll（32 位程序装不进，走 WARP）。口径同 install-gpu.ps1。
if (Test-Path -LiteralPath (Join-Path $dir 'wddm\rk3588gpu_umd_x86.dll')) { $UmdFiles += 'rk3588gpu_umd_x86.dll' }
$UmdWowName = if ($UmdFiles -contains 'rk3588gpu_umd_x86.dll') { 'rk3588gpu_umd_x86.dll' } else { 'rk3588gpu_umd.dll' }
$UmdKindText = switch ($UmdFiles.Count) {
  4 { 'four-piece: ARM64X forwarder + arm64 + x64, + x86 for UserModeDriverNameWow' }
  3 { 'three-piece: ARM64X forwarder + arm64 + x64' }
  default { 'single-piece package (old layout)' }
}
# D3D12 的文件按包的 wddm\ 判，不按注册值反推（注册值恰是第 5 步要核对的对象）：带垫片 rk3588gpu_umd12.dll 的包，
# UserModeDriverName 要 4 项；带 x86 实体 rk3588gpu_umd12_x86.dll 的包，UserModeDriverNameWow 要 4 项。口径同
# install-gpu.ps1 的装后核对。
$Umd12InPkg = Test-Path -LiteralPath (Join-Path $dir 'wddm\rk3588gpu_umd12.dll')
$Umd12X86InPkg = Test-Path -LiteralPath (Join-Path $dir 'wddm\rk3588gpu_umd12_x86.dll')

# 驱动包缺省带 idd\（tools\build.ps1 -NoIdd 才不带）。带 idd\ 时第 6b 步装 / 升级虚拟显示器，
# RK3588IDD 设备归它管；第 3 / 6 步的 Stop-OldDisplays 用 -SkipIdd 跳过它们，不再"装完又被停掉"。
$vmonInPkg = (Test-Path -LiteralPath (Join-Path $dir 'idd\install-idd.ps1')) -and (Test-Path -LiteralPath (Join-Path $dir 'idd\idd\rk3588idd.inf'))

# 按组件装包：本包 build-info.txt 的组件表（版本行与 component 行，见 Read-ComponentTable）。旧包没有组件行时
# 每个组件都照装。沿用设备上旧版本的组件记在 $KeptComponents，汇总里写一行。
$PkgInfoPath = Join-Path $dir 'build-info.txt'
$PkgComponents = $null
$KeptComponents = [Collections.Generic.List[string]]::new()
# 实装状态（格式与用法见文件头的说明）。$InstalledState 是读进来的记录，第 1 步之后读；$CompareState 是 -CompareWith
# 给的 .json 读出的记录（只用于预演）。
$StatePath = Join-Path $GpuRoot 'installed-state.json'
$InstalledState = $null
$StateUnreadable = ''
# 照装原因里指称实装状态的写法；运行前文件不在或读不出时第 1 步另注明，说明为什么没有记录
$StateLabel = 'installed-state.json'
$CompareState = $null

$logPath = $null
function Say([string]$s = '') { [Console]::Out.WriteLine($s); [Console]::Out.Flush(); if ($logPath) { [IO.File]::AppendAllText($logPath, $s + "`n", $Utf8) } }
# 步骤行带当前时刻（[HH:mm:ss.fff]），保留原前缀 '=== <步骤>' 兼容既有日志解析与单测。
function Say-Step([string]$Header) { Say ("$Header [{0:HH:mm:ss.fff}]" -f (Get-Date)) }
$OnlySet = @(Get-NormalizedOnlyList $Only)
$IsOverlayPkg = [bool]($Trusted -or (Test-Path -LiteralPath (Join-Path $dir 'overlay-manifest.json') -PathType Leaf) -or (Test-Path -LiteralPath (Join-Path $dir 'OVERLAY-BASE.txt') -PathType Leaf))
# -Display 只剩 gpu。给别的值时直接写出回退包的用法，不用 ValidateSet 的通用报错。
if ($Display -ne 'gpu') {
  Say "ERROR: -Display $Display is not supported: this install entry only installs the long-term GPU display (-Display gpu)."
  Say "  The old display path needs the fallback package $FallbackVersion in $FallbackDir, in this order:"
  Say "    1. pwsh -NoProfile -File $FallbackDir\uninstall-gpu.ps1 -SsdtOnly"
  Say "    2. pwsh -NoProfile -File $FallbackDir\install-gpu.ps1 -SsdtOnly"
  Say "    3. reboot the board (C:\rock5t\tools\rock5t-boot.ps1 -Target windows); the old ACPI table with DSP0 is back"
  Say "    4. pwsh -NoProfile -File $FallbackDir\install-resident.ps1 -Display legacy"
  Say "    5. reboot the board again: the old display path is back"
  Say '  See docs/install/setup/display-fallback/README.md.'
  exit 1
}
# -VirtualMonitor 只对带 idd\ 的包有意义；不带 idd\ 的包装不了虚拟显示器，开头就拒（-DryRun 也拒）。
if ($VirtualMonitor -and -not $vmonInPkg) {
  Say "ERROR: -VirtualMonitor ${VirtualMonitor}: this package does not carry the virtual monitor (built with -NoIdd); nothing to enable or disable."
  exit 1
}
# -CompareWith 只用于预演：真装时的参照一律是设备在用的那个包，不能拿别的文件顶替。
if ($CompareWith -and -not $DryRun) {
  Say "ERROR: -CompareWith is for -DryRun only: a real install compares each component with the package the device runs."
  exit 1
}
if ($CompareWith -and -not (Test-Path -LiteralPath $CompareWith -PathType Leaf)) {
  Say "ERROR: -CompareWith ${CompareWith}: file not found."
  exit 1
}
# -RecordUnchanged 只写一条装包记录：与预演、只读、指定组件与强装都不相容（各自的含义会让这条记录说错话）。
if ($RecordUnchanged) {
  $clash = @(@(@('DryRun', $DryRun), @('ReadComponents', $ReadComponents), @('Only', [bool]@($Only).Count), @('Trusted', [bool]$Trusted), @('Force', $Force), @('CompareWith', [bool]$CompareWith)) |
    Where-Object { $_[1] } | ForEach-Object { "-$($_[0])" })
  if ($clash.Count) {
    Say "ERROR: -RecordUnchanged does not go with $($clash -join ', '): it installs nothing and only records this package as the last install when every component is unchanged."
    exit 1
  }
}

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $DryRun -and -not $ReadComponents -and -not $admin) { throw 'run as administrator (or -DryRun)' }
# 同一时间只许一个运行改设备与实装状态：两次运行交错写 installed-state.json 会记错哪些组件装完了。用系统命名互斥体而
# 不用锁文件：进程以任何方式结束（含蓝屏、被结束）时由系统释放，不会留下要手工清除的锁。干跑与 -ReadComponents 不改任何东西，不取。
$RunLockName = 'Global\rock5t-install-resident'
$RunLock = $null
if (-not $DryRun -and -not $ReadComponents) {
  $RunLock = [Threading.Mutex]::new($false, $RunLockName)
  $locked = $false
  try { $locked = $RunLock.WaitOne(0) }
  catch {
    # 上一次运行没释放就结束了（中途蓝屏或被结束）：互斥体已归本进程
    if ($_.Exception.GetBaseException() -isnot [Threading.AbandonedMutexException]) { throw }
    $locked = $true
    [Console]::Out.WriteLine("note: the previous holder of $RunLockName ended without releasing it (interrupted run)")
  }
  if (-not $locked) {
    [Console]::Out.WriteLine("ERROR: another install-resident.ps1 is running (mutex $RunLockName is held); nothing was changed.")
    exit 1
  }
}
# 释放运行锁。进程结束时系统也会释放，这里在各出口显式释放，便于看清锁的范围。
function Unlock-Run {
  if (-not $script:RunLock) { return }
  try { $script:RunLock.ReleaseMutex() } catch { }
  $script:RunLock.Dispose()
  $script:RunLock = $null
}
$logPath = $null
if (-not $DryRun -and -not $ReadComponents) {
  New-Item -ItemType Directory -Force (Join-Path $GpuRoot 'logs'), (Join-Path $GpuRoot 'tools') | Out-Null
  $logPath = Join-Path $GpuRoot "logs\resident-$ts.log"
}
# 子脚本：pwsh -File，输出边读边转发：子脚本每出一行就带缩进 Say 出去（进日志），同时收进列表；返回 @{ Code; Lines }。
#   不等子进程退出再一起打印：crit-install.sh 的装包轮次按输出行增长判挂起，攒到退出时才打印，"多久没有新行"就成了
#   "子脚本整体多长"。SD 卡上 install-gpu.ps1 一次就要 111 秒（2026-12-24 开发板实测），攒着打印时离 120 秒门槛只差 9 秒
function Invoke-Script([string]$script, [string[]]$a) {
  Say ("> pwsh -NoProfile -File $script " + ($a -join ' '))
  $o = [Collections.Generic.List[string]]::new()
  & $Pwsh -NoProfile -File $script @a 2>&1 | ForEach-Object { $s = "$_"; $o.Add($s); Say ("  | " + $s.TrimEnd()) }
  $code = $LASTEXITCODE
  Say "  (exit $code)"
  return [pscustomobject]@{ Code = $code; Lines = @($o) }
}
function Invoke-Native([string]$exe, [string[]]$a) {
  Say ("> $exe " + ($a -join ' '))
  $o = & $exe @a 2>&1
  $code = $LASTEXITCODE
  foreach ($l in $o) { Say ("  " + "$l".TrimEnd()) }
  Say "  (exit $code)"
  return $code
}
function Get-Prop([string]$id, [string]$key) {
  $p = Get-PnpDeviceProperty -InstanceId $id -KeyName $key -ErrorAction SilentlyContinue
  if ($p -and $p.PSObject.Properties['Data']) { $p.Data } else { $null }
}
# 停用状态按 Get-PnpDevice 的 ConfigManagerErrorCode 读（属性是枚举，[int] 是码值）。设备不在场或读不出时
# 返回 $null。它比 DEVPKEY_Device_ProblemCode 可靠：虚拟显示器停用又未连接时那个属性为空，只看它会当成启用
# （板上 2e-t4b-gpu.txt 的 "problem none"）。
function Get-DevProblemCode([string]$Id) {
  $d = Get-PnpDevice -InstanceId $Id -ErrorAction SilentlyContinue
  if (-not $d -or $null -eq $d.ConfigManagerErrorCode) { return $null }
  return [int]$d.ConfigManagerErrorCode
}
# 两个旧显示设备是否已停用（纯函数，单测直接喂板上读到的值）。22 = CM_PROB_DISABLED，包括虚拟显示器未连接、
# DEVPKEY 为空的情形；HDMI 显示设备另认 32 = CM_PROB_DISABLED_SERVICE 且 rk3588disp 的 Start = 4（它是系统
# 关键设备，停不掉时用服务代替）。Text 写进各处日志，例如 problem 22 (disabled, disconnected)。
function Get-DisplayOffState($Code, [string]$Status, [string]$ServiceStart = $null) {
  if ($null -eq $Code -or "$Code" -eq '') { return [pscustomobject]@{ Disabled = $false; Code = $null; Text = 'problem unreadable' } }
  $s = "$Code"
  $c = if ($s -match '^\d+$') { [int]$s } elseif ($s -eq 'CM_PROB_DISABLED') { 22 } elseif ($s -eq 'CM_PROB_DISABLED_SERVICE') { 32 } elseif ($s -eq 'CM_PROB_NONE') { 0 } else { $null }
  if ($null -eq $c) { return [pscustomobject]@{ Disabled = $false; Code = $null; Text = "problem $s (not a known code)" } }
  if ($c -eq 22) { return [pscustomobject]@{ Disabled = $true; Code = $c; Text = 'problem 22 (disabled, disconnected)' } }
  if ($c -eq 32 -and "$ServiceStart" -eq '4') { return [pscustomobject]@{ Disabled = $true; Code = $c; Text = 'problem 32 (CM_PROB_DISABLED_SERVICE, rk3588disp Start 4)' } }
  return [pscustomobject]@{ Disabled = $false; Code = $c; Text = "problem $c (not disabled, status $(if ("$Status") { $Status } else { 'absent' }))" }
}
# 旧显示设备的三种状态 absent / disabled / enabled（纯函数，单测直接喂板上读到的值）。新 ACPI 表删掉了 HDMI 显示
# 设备节点，PnP 里却还留着一条不在场记录：Get-PnpDevice 照样返回对象，但 Present = False、Status Unknown、问题码
# 45 = CM_PROB_PHANTOM。对它 disable-device 只会回 1167（"The device is not connected"），所以 Present = False 或
# 问题码 45 都按不存在处理，不调 pnputil。在场的再按 Get-DisplayOffState 分已停用与启用。Off = 不是启用。
function Get-DisplayDeviceState($Present, $Code, [string]$Status, [string]$ServiceStart = $null) {
  $c = if ("$Code" -eq 'CM_PROB_PHANTOM') { 45 } elseif ("$Code" -match '^\d+$') { [int]"$Code" } else { $Code }
  if ("$Present" -eq 'False' -or $c -eq 45) {
    $t = "not-present PnP record: Present $(if ("$Present") { $Present } else { 'unreadable' }), status $(if ($Status) { $Status } else { 'unreadable' }), problem $(if ($c -eq 45) { '45 = CM_PROB_PHANTOM' } elseif ("$c") { $c } else { 'unreadable' })"
    return [pscustomobject]@{ State = 'absent'; Off = $true; Code = $c; Text = $t }
  }
  $st = Get-DisplayOffState $c $Status $ServiceStart
  return [pscustomobject]@{ State = $(if ($st.Disabled) { 'disabled' } else { 'enabled' }); Off = $st.Disabled; Code = $st.Code; Text = $st.Text }
}
# 等设备回到 OK（restart-device 之后；最多 $Sec 秒），返回设备的 PnP 对象（不在场 = $null）
function Wait-GpuDevice([int]$Sec = 60) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  do {
    $d = Get-PnpDevice -InstanceId $GpuId -ErrorAction SilentlyContinue
    if ($d -and $d.Status -eq 'OK') { return $d }
    Start-Sleep -Milliseconds 500
  } while ($sw.Elapsed.TotalSeconds -lt $Sec)
  return (Get-PnpDevice -InstanceId $GpuId -ErrorAction SilentlyContinue)
}
# 统计 UTF-8 文本中起始字节之后的 start device 行。偏移按字节计，与 FileStream.Length 一致。
function Get-StartOkCount([string]$Text, [long]$StartByte = 0) {
  if ($StartByte -lt 0) { return -1 }
  if ($StartByte -eq 0) {
    if (-not $Text) { return 0 }
  }
  $bytes = [Text.Encoding]::UTF8.GetBytes($Text)
  if ($StartByte -gt $bytes.LongLength -or $StartByte -gt [int]::MaxValue) { return -1 }
  if ($StartByte -gt 0) { $Text = [Text.Encoding]::UTF8.GetString($bytes, [int]$StartByte, $bytes.Length - [int]$StartByte) }
  return ([regex]::Matches($Text, 'start device: OK \(')).Count
}
# 用 NTFS 文件 ID 区分未轮转、轮转一次与多次轮转。
function Get-StartOkReadPlan([string]$MarkFileId, [long]$MarkLength, [string]$CurrentFileId, [string]$OldFileId) {
  if (-not $MarkFileId -or $MarkLength -lt 0 -or -not $CurrentFileId) {
    return [pscustomobject]@{ Valid = $false; Rotation = 'unknown'; CurrentOffset = 0L; OldOffset = $null; Reason = 'file identity or mark is unreadable' }
  }
  if ($CurrentFileId -ieq $MarkFileId) {
    return [pscustomobject]@{ Valid = $true; Rotation = 'none'; CurrentOffset = $MarkLength; OldOffset = $null; Reason = '' }
  }
  if ($OldFileId -and $OldFileId -ieq $MarkFileId) {
    return [pscustomobject]@{ Valid = $true; Rotation = 'once'; CurrentOffset = 0L; OldOffset = $MarkLength; Reason = '' }
  }
  return [pscustomobject]@{ Valid = $false; Rotation = 'multiple-or-unknown'; CurrentOffset = 0L; OldOffset = $null; Reason = 'the mark file is neither the current log nor .log.1' }
}
# fsutil 返回的 NTFS File ID 在改名后不变；创建时间不能代替文件身份。
function Get-KernelLogFileId([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { return '' }
  try {
    $out = @(& fsutil.exe file queryfileid $Path 2>$null | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { return '' }
    foreach ($line in $out) {
      if ($line -match '(?i)File ID is (0x[0-9a-f]+)') { return $Matches[1].ToLowerInvariant() }
    }
  } catch { }
  return ''
}
# 在同一文件 ID 下读取长度；两次 ID 不同表示捕获期间发生了轮转，按日志不可读处理。
function Get-KernelStartOkMark {
  $f = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log'
  try {
    $before = Get-KernelLogFileId $f
    if (-not $before) { return [pscustomobject]@{ Valid = $false; FileId = ''; Length = -1L; Reason = 'kernel log file ID is unreadable' } }
    $length = (Get-Item -LiteralPath $f -ErrorAction Stop).Length
    $after = Get-KernelLogFileId $f
    if (-not $after -or $before -ine $after) { return [pscustomobject]@{ Valid = $false; FileId = ''; Length = -1L; Reason = 'kernel log rotated while the mark was captured' } }
    return [pscustomobject]@{ Valid = $true; FileId = $after; Length = [long]$length; Reason = '' }
  } catch {
    return [pscustomobject]@{ Valid = $false; FileId = ''; Length = -1L; Reason = 'kernel log mark is unreadable' }
  }
}
# 从给定字节偏移按行计数，文件共享允许驱动继续追加或改名。
function Get-StartOkFileCount([string]$Path, [long]$StartByte) {
  if (-not (Test-Path -LiteralPath $Path)) { return -1 }
  $fs = $null; $sr = $null
  try {
    $fs = [IO.FileStream]::new($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
    if ($StartByte -lt 0 -or $StartByte -gt $fs.Length) { return -1 }
    if ($StartByte -gt 0) {
      [void]$fs.Seek($StartByte - 1, [IO.SeekOrigin]::Begin)
      if ($fs.ReadByte() -ne 10) { while (($b = $fs.ReadByte()) -ge 0 -and $b -ne 10) { } }
    }
    $sr = [IO.StreamReader]::new($fs, [Text.Encoding]::UTF8, $true, 65536, $true)
    $n = 0
    while ($null -ne ($line = $sr.ReadLine())) { if ($line -match 'start device: OK \(') { $n++ } }
    return $n
  } catch { return -1 }
  finally { if ($sr) { $sr.Dispose() }; if ($fs) { $fs.Dispose() } }
}
# add-driver 之后只数标记位置后的新行。读失败或轮转超过一次时回 -1，调用方按没有新行处理。
function Get-KernelStartOkCount($Mark) {
  if (-not $Mark -or -not $Mark.Valid) { return -1 }
  $f = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log'
  $old = "$f.1"
  $currentId = Get-KernelLogFileId $f
  $oldId = Get-KernelLogFileId $old
  $plan = Get-StartOkReadPlan $Mark.FileId $Mark.Length $currentId $oldId
  if (-not $plan.Valid) { return -1 }
  if ($plan.Rotation -eq 'none') {
    $count = Get-StartOkFileCount $f $plan.CurrentOffset
    if ($count -lt 0) { return -1 }
    $finalPlan = Get-StartOkReadPlan $Mark.FileId $Mark.Length (Get-KernelLogFileId $f) (Get-KernelLogFileId $old)
    if (-not $finalPlan.Valid -or $finalPlan.Rotation -ne $plan.Rotation) { return -1 }
    return $count
  }
  $oldCount = Get-StartOkFileCount $old $plan.OldOffset
  if ($oldCount -lt 0) { return -1 }
  $currentCount = Get-StartOkFileCount $f $plan.CurrentOffset
  if ($currentCount -lt 0) { return -1 }
  $finalPlan = Get-StartOkReadPlan $Mark.FileId $Mark.Length (Get-KernelLogFileId $f) (Get-KernelLogFileId $old)
  if (-not $finalPlan.Valid -or $finalPlan.Rotation -ne $plan.Rotation) { return -1 }
  return ($oldCount + $currentCount)
}
# 从计算变体切回普通形态时 kmd 行的判定纯函数（单测输入开发板原文）。install-gpu.ps1 遇到形态互换会回 3010；
# 装前设备类是 ComputeAccelerator、装后已是 Display 类、版本等于本包时，kmd 行写"device class ComputeAccelerator -> Display"，
# 不用通用的 3010 文案；装前已是 Display（同形态覆盖升级）时不接管，交回通用分支。
# 开发板实测：装前 ComputeAccelerator；装后 Display、status Error、问题码 43、版本与本包相同。
function Get-ResidentSwitchNote {
  param([AllowNull()][string]$PrevClass, [AllowNull()][string]$PostClass,
        [AllowNull()][string]$PostVersion, [AllowNull()][string]$WantVersion, [bool]$InstallReboot)
  if ($InstallReboot -and "$PrevClass" -eq 'ComputeAccelerator' -and "$PostClass" -eq 'Display' -and "$PostVersion" -eq "$WantVersion") {
    return [pscustomobject]@{ Switch = $true; Reason = 'device class ComputeAccelerator -> Display' }
  }
  return [pscustomobject]@{ Switch = $false; Reason = '' }
}
# 装完包这一趟"系统有没有把基本显示适配器（dxgkrnl 的 MSBDD fallback）留在桌面上"的两个信号。
# 判定写成纯函数（输入是板上原文，不碰文件系统、不调 pnputil），采集动作在调用点一侧。
# 板上原文（开发板实测：同一份日志里的 `acquire fallback:`
# 那行不是这里取的对象：正则只认 `acquire: status`）。窗口里有多行时取最后一行 = 最近一次开机。
function Get-PostAcquireInfo([AllowNull()][string]$Text) {
  $line = ''
  foreach ($l in ("$Text" -split "\r?\n")) { if ($l -match 'disp\.post: acquire: status (?<status>0x[0-9a-fA-F]+) w (?<w>-?\d+)') { $line = $l } }
  if (-not $line) { return [pscustomobject]@{ Found = $false; Width = -1; TargetId = ''; Line = '' } }
  $g = [regex]::Match($line, 'disp\.post: acquire: status (?<status>0x[0-9a-fA-F]+) w (?<w>-?\d+) h (?<h>-?\d+) pitch (?<pitch>-?\d+) fmt (?<fmt>-?\d+) pa (?<pa>0x[0-9a-fA-F]+) target (?<target>-?\d+) acpi (?<acpi>-?\d+)').Groups
  return [pscustomobject]@{
    Found = $true; Width = [int]$g['w'].Value; Height = [int]$g['h'].Value
    Pitch = [int]$g['pitch'].Value; Format = [int]$g['fmt'].Value
    Pa = $g['pa'].Value; TargetId = $g['target'].Value; Status = $g['status'].Value
    Line = $line.Trim()
  }
}
# 拓扑查询的输出原文（开发板实测的 `display-topo.ps1 -Mode query` 那套文本）里的基本显示适配器。
# 找到时把证据行、devnode、适配器号与桌面位置都带回去，好让 hotupdate 行能自洽地写明对象与取值。
function Get-BasicDisplayTopoInfo([AllowNull()][string]$Text) {
  $r = [pscustomobject]@{ Queried = (-not [string]::IsNullOrWhiteSpace("$Text")); Found = $false; Evidence = ''; DevNode = ''; Adapter = ''; Position = '' }
  if (-not $r.Queried) { return $r }
  foreach ($line in ("$Text" -split "\r?\n")) {
    if ($line -match '(?i)ROOT#BasicDisplay|ROOT\\BASICDISPLAY|Microsoft Basic Display') {
      $r.Found = $true
      if (-not $r.Evidence) { $r.Evidence = $line.Trim() }
      if (-not $r.DevNode -and $line -match '(?i)ROOT[#\\]BASICDISPLAY[#\\](?<n>\d+)') { $r.DevNode = 'ROOT\BASICDISPLAY\' + $Matches['n'] }
      if (-not $r.Adapter -and $line -match '(?i)adapter[ =](?<l>[0-9a-fA-F]{8}:[0-9a-fA-F]{8})') { $r.Adapter = $Matches['l'] }
    }
  }
  if ($r.Adapter) {
    foreach ($line in ("$Text" -split "\r?\n")) {
      if ($line -match ('(?i)adapter=' + [regex]::Escape($r.Adapter) + '.*?position=\((?<x>-?\d+),\s*(?<y>-?\d+)\)')) { $r.Position = '(' + $Matches['x'] + ',' + $Matches['y'] + ')'; break }
    }
  }
  return $r
}
# 两个信号 -> 要不要重启设备一次，以及写进 hotupdate 行的原因（原因带对象与取值）。
# 读不到的输入不算信号，只写进 Unreadable：拓扑查不到不等于没有，宽度读不到不等于 0。
function Get-MsbddFallbackReason($Topo, $Acquire) {
  $reasons = @(); $unreadable = @()
  if ($Topo.Found) {
    $reasons += ('the topology after add-driver /install still lists the basic display adapter (devnode {0}, adapter {1}, desktop position {2}, board line: {3}): dxgkrnl kept its MSBDD fallback on the firmware framebuffer, one restart of the GPU device withdraws it' -f `
      $(if ($Topo.DevNode) { $Topo.DevNode } else { 'not in the line' }), $(if ($Topo.Adapter) { $Topo.Adapter } else { 'not in the line' }), $(if ($Topo.Position) { $Topo.Position } else { 'not in the line' }), $Topo.Evidence)
  }
  if ($Acquire.Found -and $Acquire.Width -eq 0) {
    $reasons += ('the new image got no post geometry from the system (kernel log line "{0}": width 0, target {1}): the device was not recorded as the POST device this boot, one restart of the GPU device re-adds it and the system hands the firmware framebuffer back' -f $Acquire.Line, $Acquire.TargetId)
  }
  if (-not $Topo.Queried) { $unreadable += 'the display topology query gave no output: the basic display adapter was not checked (an empty topology is not counted as "absent")' }
  if (-not $Acquire.Found) { $unreadable += 'no "disp.post: acquire:" line in the kernel log window after the install mark: the post width is unknown (not counted as 0)' }
  return [pscustomobject]@{ Restart = (@($reasons).Count -gt 0); Reasons = $reasons; Unreadable = $unreadable }
}
# 采集 1：拓扑查询命令。读的是包里的 display-topo.ps1 -Mode query（会话 0 里它自己经一次性计划任务进会话 1，
# 输出原样打印，见 tools/board/display-topo.ps1 头部说明）；板上证据 1b-topo.txt / 1f-topo-after-restart.txt 就是它。
# 读不到时返回空串并写明原因，调用方把它记进 Unreadable。
function Get-BasicDisplayTopoText([string]$PackageDir) {
  $topo = Join-Path $PackageDir 'display-topo.ps1'
  if (-not (Test-Path -LiteralPath $topo)) { Say "  topology query skipped: $topo is not in the package (the basic display adapter is not checked)"; return '' }
  try {
    $r = Invoke-Script $topo @('-Mode', 'query')
    if ($r.Code -ne 0) { Say "  topology query exit $($r.Code): the output is parsed anyway, an empty result is reported as unchecked" }
    return ($r.Lines -join "`n")
  } catch { Say "  topology query threw ($($_.Exception.Message)): the basic display adapter is not checked"; return '' }
}
# 从给定字节偏移按行流式筛选 disp.post: acquire 行，避免把整段数万行内核日志全部载入内存再切分。
function Select-KernelAcquireLines([string]$Path, [long]$StartByte = 0) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return '' }
  $fs = $null; $sr = $null
  try {
    $fs = [IO.FileStream]::new($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
    if ($StartByte -lt 0 -or $StartByte -ge $fs.Length) { return '' }
    [void]$fs.Seek($StartByte, [IO.SeekOrigin]::Begin)
    $sr = [IO.StreamReader]::new($fs, [Text.Encoding]::UTF8, $true, 65536, $true)
    $sb = [Text.StringBuilder]::new()
    while ($null -ne ($line = $sr.ReadLine())) {
      if ($line -match 'disp\.post: acquire: status ') { [void]$sb.AppendLine($line) }
    }
    return $sb.ToString()
  } catch { return '' }
  finally { if ($sr) { $sr.Dispose() }; if ($fs) { $fs.Dispose() } }
}
# 采集 2：内核日志里新映像那几行的原文，窗口与 start device: OK 计数用的同一个标记。日志在装包期间轮转过
# （文件 ID 变了）时按读不到处理，不回头猜旧窗口。
function Get-KernelAcquireText($Mark) {
  if (-not $Mark -or -not $Mark.Valid) { return '' }
  $f = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log'
  if (-not (Test-Path -LiteralPath $f)) { return '' }
  if ((Get-KernelLogFileId $f) -ine $Mark.FileId) { return '' }
  return (Select-KernelAcquireLines $f $Mark.Length)
}
# 装完包要不要再重启一次设备、要不要重启系统（纯函数，单测喂板上原文）。判断依据：设备报告的驱动版本
# （开发板实测：DEVPKEY_Device_DriverVersion 在 add-driver 之后就变成新版本，
# 不能单独作数）、驱动日志里 start device: OK 的次数
# （新镜像真的载入了才会多一行）、GpuDisplay 是否改过（驱动只在 DriverEntry 读一次），以及后面几步要不要重启。
# 另有一条并列的：装完包系统还把基本显示适配器留在桌面上（$FallbackReason，由
# Get-MsbddFallbackReason 从拓扑与 disp.post: acquire 行原文算出来）。它与 start device: OK 计数互不影响：
# 新映像确实起来了（计数 +1）也可能留着 fallback，那一次 start device 走的不是撤销回退的那条路。
function Get-HotUpdatePlan {
  param([string]$VerBefore, [string]$VerAfter, [string]$Want,
        [int]$StartOkBefore, [int]$StartOkAfter,
        [bool]$GpuDisplayChanged, [bool]$PostSwitchWasZeroAtDeviceStart,
        [bool]$InstallAskedReboot, [bool]$AcpiReplaced,
        [AllowNull()][string[]]$FallbackReason)
  $restart = @()
  foreach ($fr in @($FallbackReason)) { if ($fr) { $restart += "$fr" } }
  if ($GpuDisplayChanged) { $restart += 'GpuDisplay was not 1 and the driver reads it in DriverEntry' }
  if ("$VerAfter" -ne "$Want") {
    $restart += "the device reports version $(if ("$VerAfter") { $VerAfter } else { 'unreadable' }) after add-driver /install (was $(if ("$VerBefore") { $VerBefore } else { 'unreadable' })), the package is $Want"
  } elseif ($StartOkBefore -lt 0 -or $StartOkAfter -lt 0 -or $StartOkAfter -le $StartOkBefore) {
    $restart += "the kernel log gained no 'start device: OK' during add-driver /install ($StartOkBefore -> $StartOkAfter): the new image is not loaded"
  }
  $reboot = @()
  if ($InstallAskedReboot) { $reboot += 'install-gpu asked for a reboot (3010)' }
  # 系统在 add-driver 那次 DpiAddDevice 里读这个开关。新脚本在 add-driver 之前把它核到目标值（显示配置 0），
  # 那次设备启动读到 0；只有旧脚本让它保持 1 时，才要等重启系统或重启设备让 0 生效。
  if (-not $PostSwitchWasZeroAtDeviceStart) {
    $reboot += 'DisableAutoAcpiPostDeivce was not 0 when add-driver started the device and the system reads it at the device start'
  }
  if ($AcpiReplaced) { $reboot += 'the ACPI table was replaced and the system reads it at boot' }
  return [pscustomobject]@{
    Restart = ($restart.Count -gt 0); RestartWhy = $restart
    Reboot = ($reboot.Count -gt 0); RebootWhy = $reboot
  }
}
# 结果行 hotupdate 的文本（纯函数，单测直接喂两种情形）。为什么要重启系统写在括号里。
function Format-HotUpdateRow([bool]$Reboot, $RebootWhy, [string]$Note) {
  $why = (@($RebootWhy) | Where-Object { $_ }) -join '; '
  if ($Reboot) { return "reboot ($(if ($why) { $why } else { 'a component asked for it' }))" }
  return "no-reboot ($Note)"
}
# 要重启系统时把原因记进结果行（同一原因只记一次）。
function Set-Reboot([string]$Why) {
  $script:reboot = $true
  if ($Why -and -not $script:RebootWhys.Contains($Why)) { $script:RebootWhys.Add($Why) }
}
function Set-HotUpdateRow([string]$Note) {
  # $huNote 为空时（没走到第 3 步的失败、-DryRun 同包跳过）给一句非空的说明，免得打成 `no-reboot ()`。
  if (-not $Note) { $Note = 'the device was not restarted' }
  if ($DryRun) { $results['hotupdate'] = "would judge ($Note)"; return }
  $results['hotupdate'] = Format-HotUpdateRow ([bool]$reboot) $script:RebootWhys $Note
}
# 消费 Get-HotUpdatePlan 的 Reboot/RebootWhy，算出脚本最后写出的两行（单测直接断言行，不是只看判定函数的返回值）：
#   * Reboot 为真：原因逐个记进脚本级重启标记（Set-Reboot，同一原因只记一次），最后 Set-HotUpdateRow 写的 hotupdate
#     行就是 reboot (<原因>)；KmdRow 还没有 REBOOT PENDING 时补上 ' REBOOT PENDING (<原因>)'。
#   * Reboot 为假：KmdRow 与 hotupdate 行都保持原样（no-reboot (<Note>)）。
# 旧版 install-gpu 在 add-driver 的设备启动时仍把 DisableAutoAcpiPostDeivce 留成 1 时，Plan.Reboot 为真，这一路就是
# "hotupdate 写 reboot 带原因、kmd 写 REBOOT PENDING 带原因"。
function Use-HotUpdatePlan {
  param([AllowNull()]$Plan, [string]$Note, [AllowNull()][string]$KmdRow)
  $why = @()
  if ($Plan -and $Plan.Reboot) {
    $why = @(@($Plan.RebootWhy) | Where-Object { $_ })
    foreach ($w in $why) { Set-Reboot $w }
    if ($KmdRow -and ($KmdRow -notmatch 'REBOOT PENDING')) {
      $KmdRow = "$KmdRow, REBOOT PENDING ($(if ($why.Count) { $why -join '; ' } else { 'Get-HotUpdatePlan asked for it' }))"
    }
  }
  return [pscustomobject]@{
    HotUpdate = Format-HotUpdateRow ([bool]($Plan -and $Plan.Reboot)) $why $Note
    Kmd       = $KmdRow
  }
}
# 重启 GPU 设备并等它回到 OK（重启会卸载再装载驱动，DriverEntry 重读两个开关，所以 GpuDisplay 改了
# 也能靠它生效，不必重启系统）。返回设备的实际状态，调用方按要的类与版本核对。
function Restart-GpuDevice {
  $code = Invoke-Native 'pnputil.exe' @('/restart-device', $GpuId)
  $d = if ($code -eq 0) { Wait-GpuDevice 60 } else { $null }
  return [pscustomobject]@{
    Code = $code
    Status = $(if ($d) { $d.Status } else { 'absent' })
    Class = $(if ($d) { $d.Class } else { '-' })
    Problem = $(if ($code -eq 0) { Get-Prop $GpuId 'DEVPKEY_Device_ProblemCode' } else { $null })
    Version = $(if ($code -eq 0) { Get-Prop $GpuId 'DEVPKEY_Device_DriverVersion' } else { $null })
  }
}
# rk3588disp 的 Start：3 = 按设备启动，4 = 已停用。键或值不在时返回 $null。
function Get-ServiceStart([string]$SvcName) {
  if (-not $SvcName) { return $null }
  $p = Get-ItemProperty -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Services\$SvcName" -ErrorAction SilentlyContinue
  if ($p -and $p.PSObject.Properties['Start']) { return [int]$p.Start }
  return $null
}
# 旧显示路径的设备停用（不装、不卸、不删）。已停用（ConfigManagerErrorCode 22；HDMI 显示设备另有 32 且
# rk3588disp Start = 4）就原样保留：不调 pnputil、不改服务的 Start。只剩不在场记录（新 ACPI 表）的按不存在报，
# 同样不调 pnputil。设备停不掉（系统关键设备）时把服务的 Start 设成 4，效果与停用相同：下次开机不启动那个驱动。
function Set-DisplayOff([string]$Who, [string]$Id, [string]$SvcName) {
  $d = Get-PnpDevice -InstanceId $Id -ErrorAction SilentlyContinue
  if (-not $d) { Say "  ${Who} ${Id}: absent, nothing to disable"; return $true }
  $st = Get-DisplayDeviceState $d.Present (Get-DevProblemCode $Id) "$($d.Status)" (Get-ServiceStart $SvcName)
  if ($st.State -eq 'absent') { Say "  ${Who} ${Id}: absent ($($st.Text)), nothing to disable"; return $true }
  if ($st.Off) { Say "  ${Who} ${Id}: already disabled ($($st.Text)), not touched"; return $true }
  if ($DryRun) { Say "  would: pnputil.exe /disable-device $Id (${Who} must stay off; $($st.Text))"; return $true }
  $rc = Invoke-Native 'pnputil.exe' @('/disable-device', $Id)
  $d = Get-PnpDevice -InstanceId $Id -ErrorAction SilentlyContinue
  if (-not $d) { Say "  ${Who} ${Id}: gone after disable-device (exit $rc): nothing is left enabled"; return $true }
  $st = Get-DisplayDeviceState $d.Present (Get-DevProblemCode $Id) "$($d.Status)" (Get-ServiceStart $SvcName)
  if ($st.State -eq 'absent') { Say "  ${Who} ${Id}: gone after disable-device (exit $rc, $($st.Text)): nothing is left enabled"; return $true }
  if ($st.Off) { Say "  ${Who} ${Id}: disabled ($($st.Text)), not restarted"; return $true }
  $svcKey = if ($SvcName) { "HKLM:\SYSTEM\CurrentControlSet\Services\$SvcName" } else { '' }
  $svc = if ($svcKey) { Get-ItemProperty -LiteralPath $svcKey -ErrorAction SilentlyContinue } else { $null }
  if ($svc -and $svc.PSObject.Properties['Start']) {
    Set-ItemProperty -LiteralPath $svcKey -Name Start -Value 4 -Type DWord
    Say "  ${Who} ${Id}: disable-device exit $rc, $($st.Text); $SvcName Start = 4 instead (the old driver does not start at the next boot)"
    return $true
  }
  Say "  WARNING: ${Who} ${Id} is still enabled: disable-device exit $rc, $($st.Text), no service key to fall back on"
  return $false
}
# 旧显示路径的设备停用（不装、不卸、不删）。第 3 步装驱动成功（或待重启）后、重启 GPU 设备之前调它：
# 旧路径的板上 rk3588disp 还在管第一个口，先停掉再让新驱动接管，免得两个驱动同时管一个口。
# 已停用（ConfigManagerErrorCode 22；HDMI 显示设备另有 32 且 rk3588disp 的 Start = 4）就原样保留：
# 不调 pnputil、不改服务的 Start。设备停不掉（系统关键设备）时把服务的 Start 设成 4，效果与停用相同。
# -SkipIdd（包带 idd\ 时）不停 RK3588IDD——它们归第 6b 步装驱动并定终态，这里停会跟它打架。
function Stop-OldDisplays([switch]$SkipIdd) {
  $old = @()
  $start1 = Get-ServiceStart 'rk3588disp'
  # $dispPresent0 取自第 2 步：只剩不在场记录（新 ACPI 表）算不存在。
  if ($dispPresent0 -or $null -ne $start1) {
    $ok = Set-DisplayOff 'disp' $DispId 'rk3588disp'
    $old += "rk3588disp Start $(if ($null -ne $start1) { $start1 } else { 'absent' }), ACPI\RKCP3006\1 $(if ($dispPresent0) { 'present' } else { 'absent' })"
    if (-not $ok) { $old += 'WARNING: the HDMI display device is still enabled' }
  } else { Say '  rk3588disp: no service and no ACPI\RKCP3006\1 device (new ACPI table), nothing to stop' }
  foreach ($d in @($iddAll | Where-Object { -not $_.Present })) { Say "  not-present node $($d.InstanceId): left alone" }
  $iddPresent = @($iddAll | Where-Object { $_.Present })
  if ($SkipIdd) {
    if ($iddPresent.Count) {
      foreach ($d in $iddPresent) { Say "  IDD $($d.InstanceId): left to step 6b (the virtual monitor step installs it and sets its state)" }
    } else { Say '  RK3588IDD: no present device; step 6b creates it from the package' }
  } elseif ($iddPresent.Count) {
    foreach ($d in $iddPresent) { if (-not (Set-DisplayOff 'IDD' $d.InstanceId '')) { $old += "WARNING: $($d.InstanceId) is still enabled" } }
  } else { Say '  RK3588IDD: no present device, nothing to stop' }
  if ($DryRun) { return 'would stop whatever is still enabled' }
  if ($old.Count) { return 'left off (' + ($old -join '; ') + ')' }
  return 'none present (nothing to stop)'
}
# install-gpu 的 wddm 分支按 Parameters\GpuDisplay 判 DisableAutoAcpiPostDeivce 的目标值（显示配置 0、render-only 1）。
# 长期 GPU 显示要 0，所以它一返回就把值写回 0 并刷盘（旧版本脚本或中断留下的 1 由此清掉）；任何一步抛错时 catch 里
# 再写一次。写不回去也照样把失败原因报出去，返回值写进日志。
# 以可写方式打开键再写值（RegistryKey.SetValue），写完 Flush。只读打开的键上写值在板上回
# "Attempted to perform an unauthorized operation."（4a-inplace-2214.txt）。KeyPath 缺省是开机显示开关所在的键；
# 单测用 HKCU 下的临时键。
function Restore-PostSwitch([int]$Want = 0, [string]$KeyPath = 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers') {
  $hive = [Microsoft.Win32.Registry]::LocalMachine
  $sub = $KeyPath
  if ($KeyPath -match '^(?i)(HKLM|HKEY_LOCAL_MACHINE)[:\\]+(.*)$') { $hive = [Microsoft.Win32.Registry]::LocalMachine; $sub = $Matches[2] }
  elseif ($KeyPath -match '^(?i)(HKCU|HKEY_CURRENT_USER)[:\\]+(.*)$') { $hive = [Microsoft.Win32.Registry]::CurrentUser; $sub = $Matches[2] }
  $k = $hive.OpenSubKey($sub, $false)
  $cur = if ($k -and (@($k.GetValueNames()) -contains $PostName)) { "$($k.GetValue($PostName))" } else { 'absent' }
  if ($k) { $k.Close() }
  if ($cur -eq "$Want") { Say "  ${PostName} is already $Want (nothing to write back)"; return $true }
  try {
    $k = $hive.CreateSubKey($sub)
    if (-not $k) { throw "could not open $KeyPath for writing" }
    $k.SetValue($PostName, $Want, [Microsoft.Win32.RegistryValueKind]::DWord)
    $k.Flush()
    $k.Close()
  } catch {
    Say "  WARNING: could not write ${PostName} back to $Want ($($_.Exception.Message)); it is $cur and takes effect at the next boot"
    return $false
  }
  $k = $hive.OpenSubKey($sub, $false)
  $back = if ($k -and (@($k.GetValueNames()) -contains $PostName)) { "$($k.GetValue($PostName))" } else { 'absent' }
  if ($k) { $k.Close() }
  if ($back -eq "$Want") { Say "  ${PostName}: $cur -> $Want (registry flushed)"; return $true }
  Say "  WARNING: ${PostName} is $back after the write-back, want $Want"
  return $false
}
# 长期 GPU 显示的开关 Parameters\GpuDisplay（驱动缺省 1；注册表里写 0 仍能关，排查用）。旧路径装过一次的板
# 上没有这个值，缺省即 1；这里写成 1，免得排查时留下的 0 让装完还停在只渲染。写完刷盘，下次 DriverEntry 读到。
function Set-GpuDisplayOn {
  $sub = 'SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'
  $k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($sub, $false)
  $cur = if ($k -and (@($k.GetValueNames()) -contains 'GpuDisplay')) { "$($k.GetValue('GpuDisplay'))" } else { 'unset' }
  if ($k) { $k.Close() }
  if ($cur -eq '1') { Say '  GpuDisplay is already 1 (nothing to write)'; return [pscustomobject]@{ Ok = $true; Changed = $false } }
  if ($DryRun) { Say "  would write HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\GpuDisplay = 1 (was $cur)"; return [pscustomobject]@{ Ok = $true; Changed = $true } }
  try {
    $k = [Microsoft.Win32.Registry]::LocalMachine.CreateSubKey($sub)
    if (-not $k) { throw "could not open HKLM\$sub for writing" }
    $k.SetValue('GpuDisplay', 1, [Microsoft.Win32.RegistryValueKind]::DWord)
    $k.Flush()
    $k.Close()
  } catch {
    Say "  WARNING: could not write GpuDisplay = 1 ($($_.Exception.Message)); it stays $cur and the driver may stay render-only"
    return [pscustomobject]@{ Ok = $false; Changed = $false }
  }
  $k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($sub, $false)
  $back = if ($k -and (@($k.GetValueNames()) -contains 'GpuDisplay')) { "$($k.GetValue('GpuDisplay'))" } else { 'absent' }
  if ($k) { $k.Close() }
  if ($back -eq '1') { Say "  GpuDisplay: $cur -> 1 (registry flushed)"; return [pscustomobject]@{ Ok = $true; Changed = $true } }
  Say "  WARNING: GpuDisplay is $back after the write, want 1"
  return [pscustomobject]@{ Ok = $false; Changed = $false }
}
function Get-InfVersion([string]$inf) {
  $m = Select-String -LiteralPath $inf -Pattern '^\s*DriverVer\s*=\s*[^,]+,\s*([0-9.]+)' | Select-Object -First 1
  if (-not $m) { throw "no DriverVer in $inf" }
  $m.Matches[0].Groups[1].Value
}
# 驱动库（Get-WindowsDriver 要管理员；DryRun 非管理员时不查，返回空）
$script:Store = $null
function Get-Store([switch]$Refresh) {
  if (-not $admin) { return @() }
  if ($Refresh -or $null -eq $script:Store) { $script:Store = @(Get-WindowsDriver -Online) }
  return $script:Store
}
# 设备当前用的包在 FileRepository 里的目录（DEVPKEY_Device_DriverInfPath = oemNN.inf → OriginalFileName 的目录）
function Get-StoreDir([string]$id) {
  $oem = Get-Prop $id 'DEVPKEY_Device_DriverInfPath'
  if (-not $oem) { return $null }
  $p = @(Get-Store | Where-Object Driver -eq $oem) | Select-Object -First 1
  if ($p) { Split-Path -Parent $p.OriginalFileName } else { $null }
}
function Test-SameFiles([string]$pkgSub, [string]$storeDir, [string[]]$names) {
  if (-not $storeDir) { return $false }
  foreach ($n in $names) {
    $a = Join-Path $pkgSub $n; $b = Join-Path $storeDir $n
    if (-not (Test-Path -LiteralPath $b)) { return $false }
    if ((Get-FileHash -LiteralPath $a).Hash -ne (Get-FileHash -LiteralPath $b).Hash) { return $false }
  }
  return $true
}
# 设备是否已是本包：在场、OK、类对、版本对、FileRepository 里关键文件同哈希。返回 @{ Same; Why }
function Get-Current([string]$id, [string]$class, [string]$ver, [string]$pkgSub, [string[]]$names) {
  $d = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object InstanceId -eq $id
  if (-not $d) { return [pscustomobject]@{ Same = $false; Why = 'device not present' } }
  $v = Get-Prop $id 'DEVPKEY_Device_DriverVersion'
  $p = Get-DevProblemCode $id
  $desc = "status $($d.Status), class $($d.Class), problem $(if ($null -ne $p) { $p } else { 'unreadable' }), INF $(Get-Prop $id 'DEVPKEY_Device_DriverInfPath'), version $v"
  if ($d.Status -ne 'OK' -or $d.Class -ne $class) { return [pscustomobject]@{ Same = $false; Why = $desc } }
  if ($v -ne $ver) { return [pscustomobject]@{ Same = $false; Why = "$desc (package $ver)" } }
  if (-not $admin) { return [pscustomobject]@{ Same = $false; Why = "$desc; driver store not readable without admin (dry run)" } }
  $sd = Get-StoreDir $id
  if (-not (Test-SameFiles $pkgSub $sd $names)) { return [pscustomobject]@{ Same = $false; Why = "$desc; files in $sd differ from the package" } }
  return [pscustomobject]@{ Same = $true; Why = "$desc; $sd = package files" }
}
# UMD 注册值的期望值与判定（纯函数，单测直接喂板上读到的值）。两个注册值用同一规则：3 项都是本包在 FileRepository
# 目录的同一个文件；包的 wddm\ 另带这项的第 4 个文件时是 4 项，前 3 项不变、第 4 项是同目录的那个文件；不带时仍 3 项。
# 调用方给第 4 项的期望文件：UserModeDriverName 是 D3D12 垫片 rk3588gpu_umd12.dll，UserModeDriverNameWow 是
# D3D12 的 x86 实体 rk3588gpu_umd12_x86.dll（docs\d3d12\loading\build-load\）。项数或任一项的取值不对都判不正确，
# Why 写出实际值与期望值（开发板实测：带 D3D12 的包按 3 项核对时，正确的 4 项注册值被当成 WRONG，第 4 项其实正是
# %13%\rk3588gpu_umd12.dll）。路径比较不分大小写（注册值与 Join-Path 拼出的串仅大小写不同也算对）。
# install-gpu.ps1 的装后核对里有同一个函数，两处要一起改。
function Get-UmdRegVerdict([bool]$WithItem4, $Values, [string]$Want, [string]$WantItem4) {
  $v = @($Values)
  $wantText = if ($WithItem4) { "3 x $Want + $WantItem4" } else { "3 x $Want" }
  $ok = if ($WithItem4) {
    ($v.Count -eq 4) -and (-not @($v | Select-Object -First 3 | Where-Object { "$_" -ine $Want }).Count) -and ("$($v[3])" -ieq $WantItem4)
  } else {
    ($v.Count -eq 3) -and (-not @($v | Where-Object { "$_" -ine $Want }).Count)
  }
  $why = if ($ok) { $wantText } else { "'$($v -join ' | ')', want $wantText" }
  return [pscustomobject]@{ Ok = $ok; WantText = $wantText; Why = $why }
}
# UMD 注册：两个注册值都按 Get-UmdRegVerdict 判（都是本包目录的全路径）。UserModeDriverName 的 3 项是
# rk3588gpu_umd.dll，包带 rk3588gpu_umd12.dll 时加第 4 项它（D3D12 垫片）。三件式包另要两份真 UMD 在同目录
# （转发目标由加载器在转发 DLL 同目录找）。四件式：UserModeDriverNameWow 的 3 项是同目录的
# rk3588gpu_umd_x86.dll（32 位进程直接装它）；包带 rk3588gpu_umd12_x86.dll 时加第 4 项它（D3D12 的 x86 实体）。
# 返回 @{ Ok; Dir; Why }
function Test-UmdReg {
  $k = Get-Prop $GpuId 'DEVPKEY_Device_Driver'
  $sd = Get-StoreDir $GpuId
  if (-not $k -or -not $sd) { return [pscustomobject]@{ Ok = $false; Dir = $sd; Why = 'no software key / store folder' } }
  $it = Get-Item -LiteralPath "$ClassRoot\$k" -ErrorAction SilentlyContinue
  $want = Join-Path $sd 'rk3588gpu_umd.dll'
  $wantWow = Join-Path $sd $UmdWowName
  $wantUmd12 = Join-Path $sd 'rk3588gpu_umd12.dll'
  $wantWowUmd12 = Join-Path $sd 'rk3588gpu_umd12_x86.dll'
  # 件式（$Umd12InPkg、$Umd12X86InPkg）按包的 wddm\ 判，不按注册值反推：注册值恰是本步要核对的对象。
  $wantTexts = [Collections.Generic.List[string]]::new()
  foreach ($nw in @(@('UserModeDriverName', $want, $Umd12InPkg, $wantUmd12), @('UserModeDriverNameWow', $wantWow, $Umd12X86InPkg, $wantWowUmd12))) {
    $n = $nw[0]; $w = $nw[1]
    # 外面套 @()（if 表达式里的 @() 展开后是 $null，StrictMode 3 下 .Count 抛；test-tools 的"if 赋值不包数组"检查管这一类）
    $v = @(if ($it -and ($it.GetValueNames() -contains $n)) { $it.GetValue($n) })
    $jd = Get-UmdRegVerdict $nw[2] $v $w $nw[3]
    if (-not $jd.Ok) { return [pscustomobject]@{ Ok = $false; Dir = $sd; Why = "$n = $($jd.Why)" } }
    $wantTexts.Add($jd.WantText)
  }
  $miss = @($UmdFiles | Where-Object { -not (Test-Path -LiteralPath (Join-Path $sd $_)) })
  if ($miss.Count) { return [pscustomobject]@{ Ok = $false; Dir = $sd; Why = "missing in ${sd}: $($miss -join ', ')" } }
  $regText = if ($wantTexts[0] -ieq $wantTexts[1]) { "$($wantTexts[0]) (UserModeDriverName and Wow)" } else { "$($wantTexts[0]) (UserModeDriverName), $($wantTexts[1]) (UserModeDriverNameWow)" }
  return [pscustomobject]@{ Ok = $true; Dir = $sd; Why = "$regText$(if ($UmdFiles.Count -gt 1) { ' + ' + (@($UmdFiles | Select-Object -Skip 1 | Where-Object { (Join-Path $sd $_) -ine $wantWow }) -join ' + ') })" }
}
# OpenCL 注册与本包是否相符（纯函数），在 KMD 不装（沿用设备上的驱动）之前核对。$PkgClId 是本包 umd-cl 行的标识；
# $Values 是 GPU 软件键里现有的 OpenCLDriverName、OpenCLDriverNameWow（值名 → 字符串数组，没有的值不在表里）；
# $StoreDir 是设备在用的驱动库目录；$Exists 判文件在不在。不带 OpenCL 的包（not-in-package）的 INF 删这两个值，
# 带的包写这两个值并指向驱动库目录里的文件。KMD 不装时注册值保持上次真正运行的 INF 留下的样子，与本包不符时照装，
# 由本包的 INF 写对：宁可多装一次，也不留下指向旧 OpenCL DLL 的注册值。本包这一行缺或不能比较时这里不判
# （细分行的比较已让 KMD 照装）。返回 @{ Ok; Why }。
function Get-OpenClRegVerdict {
  param([AllowNull()][string]$PkgClId, [AllowNull()][Collections.IDictionary]$Values, [string]$StoreDir,
        [scriptblock]$Exists = { param($p) Test-Path -LiteralPath $p -PathType Leaf })
  $names = @('OpenCLDriverName', 'OpenCLDriverNameWow')
  $have = @($names | Where-Object { $null -ne $Values -and $Values.Contains($_) })
  if ($PkgClId -ceq 'not-in-package') {
    if ($have.Count) { return [pscustomobject]@{ Ok = $false; Why = "the GPU software key has $($have -join ', ') but the package carries no OpenCL (its INF deletes them)" } }
    return [pscustomobject]@{ Ok = $true; Why = 'no OpenCLDriverName or OpenCLDriverNameWow (the package carries no OpenCL)' }
  }
  if (-not (Test-ComponentId $PkgClId)) { return [pscustomobject]@{ Ok = $true; Why = '' } }
  foreach ($n in $names) {
    $v = @(if ($n -in $have) { @($Values[$n]) | Where-Object { "$_" } })
    if (-not $v.Count) { return [pscustomobject]@{ Ok = $false; Why = "the GPU software key lacks $n but the package carries OpenCL (its INF writes it)" } }
    foreach ($p in $v) {
      if ((Split-Path -Parent "$p") -ine $StoreDir -or -not (& $Exists "$p")) { return [pscustomobject]@{ Ok = $false; Why = "$n = $p, not a file in $StoreDir" } }
    }
  }
  return [pscustomobject]@{ Ok = $true; Why = "OpenCLDriverName and OpenCLDriverNameWow point into $StoreDir" }
}
# 读 GPU 软件键的两个 OpenCL 值，按 Get-OpenClRegVerdict 判（与 Test-UmdReg 一样读驱动库，要管理员）
function Test-OpenClReg {
  $clId = if ($PkgComponents -and $PkgComponents.Components.Contains('umd-cl')) { "$($PkgComponents.Components['umd-cl'])" } else { '' }
  $k = Get-Prop $GpuId 'DEVPKEY_Device_Driver'
  $sd = Get-StoreDir $GpuId
  if (-not $k -or -not $sd) { return [pscustomobject]@{ Ok = $false; Why = 'no software key / store folder' } }
  $it = Get-Item -LiteralPath "$ClassRoot\$k" -ErrorAction SilentlyContinue
  $vals = [ordered]@{}
  foreach ($n in 'OpenCLDriverName', 'OpenCLDriverNameWow') { if ($it -and ($it.GetValueNames() -contains $n)) { $vals[$n] = @($it.GetValue($n)) } }
  return Get-OpenClRegVerdict $clId $vals $sd
}
# 按提供者名、本项目 INF 名与当前实装版本筛出驱动库中可删的旧包（纯函数）。
# 仅选中全部满足以下条件的包：
#   1. INF 文件名在 $ProjectInfs 内（只删本项目 INF，不碰社区或系统驱动）；
#   2. ProviderName 在 $ProjectProviders 内；
#   3. $ActiveByInf 中存在该 INF 的当前实装版本，且不是当前在用的 published oem*.inf；
#   4. 包版本严格旧于当前实装版本（Compare-DriverVersion 返回 -1）。
function Select-OldProjectDrivers {
  param(
    [AllowNull()][object[]]$Store,
    [AllowNull()][Collections.IDictionary]$ActiveByInf,
    [string[]]$ProjectInfs = @('rk3588gpu.inf', 'rk3588idd.inf', 'rk3588idd-ext.inf', 'rk3588hdmirx.inf', 'rk3588hdmirxaud.inf'),
    [string[]]$ProjectProviders = @('ROCK5T local')
  )
  if ($null -eq $Store -or $null -eq $ActiveByInf -or $ActiveByInf.Count -eq 0) { return @() }
  $infSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($n in @($ProjectInfs)) { if ("$n".Trim()) { [void]$infSet.Add("$n".Trim()) } }
  $provSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($pr in @($ProjectProviders)) { if ("$pr".Trim()) { [void]$provSet.Add("$pr".Trim()) } }
  $activeNorm = @{}
  foreach ($k in @($ActiveByInf.Keys)) { $activeNorm["$k".Trim().ToLowerInvariant()] = $ActiveByInf[$k] }
  $out = [Collections.Generic.List[object]]::new()
  foreach ($p in @($Store)) {
    if ($null -eq $p) { continue }
    $drv = if ($p.PSObject.Properties['Driver']) { "$($p.Driver)".Trim() } else { '' }
    $orig = if ($p.PSObject.Properties['OriginalFileName']) { "$($p.OriginalFileName)".Trim() } else { '' }
    $prov = if ($p.PSObject.Properties['ProviderName']) { "$($p.ProviderName)".Trim() } else { '' }
    $ver = if ($p.PSObject.Properties['Version']) { "$($p.Version)".Trim() } else { '' }
    if (-not $drv -or -not $orig -or -not $prov -or -not $ver) { continue }
    $leaf = Split-Path -Leaf $orig
    if (-not $infSet.Contains($leaf)) { continue }
    if (-not $provSet.Contains($prov)) { continue }
    $lk = $leaf.ToLowerInvariant()
    if (-not $activeNorm.ContainsKey($lk)) { continue }
    $act = $activeNorm[$lk]
    if ($null -eq $act) { continue }
    $actVer = if ($act -is [Collections.IDictionary]) { if ($act.Contains('Version')) { "$($act['Version'])".Trim() } else { '' } }
      elseif ($act.PSObject.Properties['Version']) { "$($act.Version)".Trim() } else { '' }
    $actDrv = if ($act -is [Collections.IDictionary]) { if ($act.Contains('Driver')) { "$($act['Driver'])".Trim() } else { '' } }
      elseif ($act.PSObject.Properties['Driver']) { "$($act.Driver)".Trim() } else { '' }
    if (-not $actVer) { continue }
    if ($actDrv -and $drv -ieq $actDrv) { continue }
    if ((Compare-DriverVersion $ver $actVer) -ne -1) { continue }
    $out.Add([pscustomobject]@{
      Driver = $drv; InfLeaf = $leaf; Provider = $prov; Version = $ver
      ActiveVersion = $actVer; ActiveDriver = $actDrv; OriginalFileName = $orig
    })
  }
  return @($out | Sort-Object InfLeaf, Version, Driver)
}
# 删前列出候选旧驱动库包的日志行（纯函数）。
function Format-OldProjectDriverLines([AllowNull()][object[]]$Candidates) {
  $items = @($Candidates | Where-Object { $null -ne $_ })
  if (-not $items.Count) { return @('old project driver-store packages: none older than the installed version(s)') }
  $lines = [Collections.Generic.List[string]]::new()
  $brief = @($items | ForEach-Object { "$($_.Driver) ($($_.InfLeaf) $($_.Version) < $($_.ActiveVersion))" }) -join ', '
  $lines.Add("old project driver-store packages to delete ($($items.Count)): $brief")
  foreach ($c in $items) {
    $lines.Add("  delete candidate: $($c.Driver) $($c.InfLeaf) version $($c.Version) (active $($c.ActiveVersion)$(if ($c.ActiveDriver) { " $($c.ActiveDriver)" }), provider $($c.Provider))")
  }
  return $lines.ToArray()
}
# 汇总当前设备上各本项目 INF 的在用包名与版本，供 Select-OldProjectDrivers 核对。
function Get-ActiveProjectDrivers([AllowNull()][object[]]$Store) {
  $active = [ordered]@{}
  $gpuInf = Get-Prop $GpuId 'DEVPKEY_Device_DriverInfPath'
  $gpuVer = Get-Prop $GpuId 'DEVPKEY_Device_DriverVersion'
  if ($gpuInf -and $gpuVer) { $active['rk3588gpu.inf'] = @{ Driver = $gpuInf; Version = $gpuVer } }
  $extProp = Get-PnpDeviceProperty -InstanceId $GpuId -KeyName 'DEVPKEY_Device_DriverExtendedInfs' -ErrorAction SilentlyContinue
  $extList = @(if ($extProp -and $extProp.Data) { @($extProp.Data) })
  if ($extList.Count -and $Store) {
    foreach ($rawExt in $extList) {
      $oem = ("$rawExt" -split ':')[0].Trim()
      if (-not $oem) { continue }
      $hit = @($Store | Where-Object { $_.PSObject.Properties['Driver'] -and "$($_.Driver)" -ieq $oem -and $_.PSObject.Properties['OriginalFileName'] -and (Split-Path -Leaf "$($_.OriginalFileName)") -ieq 'rk3588idd-ext.inf' }) | Select-Object -First 1
      if ($hit -and $hit.PSObject.Properties['Version'] -and "$($hit.Version)") {
        $active['rk3588idd-ext.inf'] = @{ Driver = "$($hit.Driver)"; Version = "$($hit.Version)" }
        break
      }
    }
  }
  $iddDevs = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { ($_.InstanceId -match $IddRe -or (Test-IddComponent $_)) -and (Test-IddComponent $_) })
  if ($iddDevs.Count) {
    $iddInfs = @($iddDevs | ForEach-Object { Get-Prop $_.InstanceId 'DEVPKEY_Device_DriverInfPath' } | Where-Object { $_ } | Select-Object -Unique)
    $iddVers = @($iddDevs | ForEach-Object { Get-Prop $_.InstanceId 'DEVPKEY_Device_DriverVersion' } | Where-Object { $_ } | Select-Object -Unique)
    if ($iddInfs.Count -eq 1 -and $iddVers.Count -eq 1) { $active['rk3588idd.inf'] = @{ Driver = $iddInfs[0]; Version = $iddVers[0] } }
  }
  foreach ($pair in @(@('rk3588hdmirx.inf', $HrxId), @('rk3588hdmirxaud.inf', $AudId))) {
    $d = Get-PnpDevice -InstanceId $pair[1] -PresentOnly -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($d) {
      $inf = Get-Prop $d.InstanceId 'DEVPKEY_Device_DriverInfPath'
      $ver = Get-Prop $d.InstanceId 'DEVPKEY_Device_DriverVersion'
      if ($inf -and $ver) { $active[$pair[0]] = @{ Driver = $inf; Version = $ver } }
    }
  }
  return $active
}
# 叠加安装清理上一个叠加包的 oem*.inf（纯函数，避免驱动库堆积，即便上一个叠加包版本号高于当前包也照清）：
# 仅选中全部满足以下条件的包：
#   1. Published Driver 名在 $PrevOverlayOems 内（上一次叠加安装留下的 oem*.inf）；
#   2. 属于本项目 INF（$ProjectInfs）与本项目提供者（$ProjectProviders）；
#   3. 不是当前设备在用的 published oem*.inf（$ActiveByInf）；
#   4. 不在基线豁免名单（$BaselineOems）内。
function Select-OverlayCleanupDrivers {
  param(
    [AllowNull()][object[]]$Store,
    [AllowNull()][string[]]$PrevOverlayOems,
    [AllowNull()][Collections.IDictionary]$ActiveByInf,
    [AllowNull()][string[]]$BaselineOems = @(),
    [string[]]$ProjectInfs = @('rk3588gpu.inf', 'rk3588idd.inf', 'rk3588idd-ext.inf', 'rk3588hdmirx.inf', 'rk3588hdmirxaud.inf'),
    [string[]]$ProjectProviders = @('ROCK5T local')
  )
  $prevSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($o in @($PrevOverlayOems)) { if ("$o".Trim()) { [void]$prevSet.Add("$o".Trim()) } }
  if ($null -eq $Store -or $prevSet.Count -eq 0) { return @() }
  $infSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($n in @($ProjectInfs)) { if ("$n".Trim()) { [void]$infSet.Add("$n".Trim()) } }
  $provSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($pr in @($ProjectProviders)) { if ("$pr".Trim()) { [void]$provSet.Add("$pr".Trim()) } }
  $activeDrivers = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  $activeVerByInf = @{}
  if ($ActiveByInf) {
    foreach ($k in @($ActiveByInf.Keys)) {
      $act = $ActiveByInf[$k]
      if ($null -eq $act) { continue }
      $ad = if ($act -is [Collections.IDictionary]) { if ($act.Contains('Driver')) { "$($act['Driver'])".Trim() } else { '' } }
        elseif ($act.PSObject.Properties['Driver']) { "$($act.Driver)".Trim() } else { '' }
      $av = if ($act -is [Collections.IDictionary]) { if ($act.Contains('Version')) { "$($act['Version'])".Trim() } else { '' } }
        elseif ($act.PSObject.Properties['Version']) { "$($act.Version)".Trim() } else { '' }
      if ($ad) { [void]$activeDrivers.Add($ad) }
      if ($av) { $activeVerByInf["$k".Trim().ToLowerInvariant()] = $av }
    }
  }
  $baseSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($b in @($BaselineOems)) { if ("$b".Trim()) { [void]$baseSet.Add("$b".Trim()) } }
  $out = [Collections.Generic.List[object]]::new()
  foreach ($p in @($Store)) {
    if ($null -eq $p) { continue }
    $drv = if ($p.PSObject.Properties['Driver']) { "$($p.Driver)".Trim() } else { '' }
    $orig = if ($p.PSObject.Properties['OriginalFileName']) { "$($p.OriginalFileName)".Trim() } else { '' }
    $prov = if ($p.PSObject.Properties['ProviderName']) { "$($p.ProviderName)".Trim() } else { '' }
    $ver = if ($p.PSObject.Properties['Version']) { "$($p.Version)".Trim() } else { '' }
    if (-not $drv -or -not $orig -or -not $prov) { continue }
    if (-not $prevSet.Contains($drv)) { continue }
    if ($activeDrivers.Contains($drv)) { continue }
    if ($baseSet.Contains($drv)) { continue }
    $leaf = Split-Path -Leaf $orig
    if (-not $infSet.Contains($leaf)) { continue }
    if (-not $provSet.Contains($prov)) { continue }
    $lk = $leaf.ToLowerInvariant()
    $actVer = if ($activeVerByInf.ContainsKey($lk)) { $activeVerByInf[$lk] } else { 'active' }
    $out.Add([pscustomobject]@{
      Driver = $drv; InfLeaf = $leaf; Provider = $prov; Version = $(if ($ver) { $ver } else { 'unknown' })
      ActiveVersion = $actVer; ActiveDriver = ''; OriginalFileName = $orig; Overlay = $true
    })
  }
  return @($out | Sort-Object InfLeaf, Version, Driver)
}
# 删驱动库里本项目被取代的旧包（含上一个叠加包的 oem*.inf，不带 /uninstall、/force）；删前先列出完整名单写进日志。
function Remove-OldProjectDrivers([switch]$DryRunOnly) {
  if (-not $admin) { Say '  old project driver-store packages: skipped (requires administrator)'; return 'skipped (no admin)' }
  $store = @(Get-Store -Refresh)
  $active = Get-ActiveProjectDrivers $store
  if ($active.Count -eq 0) { Say '  old project driver-store packages: no active project driver version found, nothing deleted'; return 'none (no active version)' }
  $prevOems = @(if ($script:InstalledState -is [Collections.IDictionary] -and $script:InstalledState.Contains('overlay_oems')) { @($script:InstalledState['overlay_oems']) })
  $baseOems = @(if ($script:InstalledState -is [Collections.IDictionary] -and $script:InstalledState.Contains('baseline_oems')) { @($script:InstalledState['baseline_oems']) })
  $oldCands = @(Select-OldProjectDrivers -Store $store -ActiveByInf $active)
  $ovCands = @(Select-OverlayCleanupDrivers -Store $store -PrevOverlayOems $prevOems -ActiveByInf $active -BaselineOems $baseOems)
  $seenDrv = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  $cands = [Collections.Generic.List[object]]::new()
  foreach ($c in ($ovCands + $oldCands)) {
    if ($null -ne $c -and $seenDrv.Add("$($c.Driver)")) { $cands.Add($c) }
  }
  foreach ($l in @(Format-OldProjectDriverLines $cands.ToArray())) { Say "  $l" }
  $del = 0; $kept = 0
  $keptOverlay = [Collections.Generic.List[string]]::new()
  if ($cands.Count -gt 0 -and -not ($DryRunOnly -or $DryRun)) {
    foreach ($c in $cands) {
      $code = Invoke-Native 'pnputil.exe' @('/delete-driver', $c.Driver)
      if ($code -eq 0) { $del++ } else {
        $kept++
        if ($c.PSObject.Properties['Overlay'] -and $c.Overlay) { $keptOverlay.Add("$($c.Driver)") }
        Say "  kept $($c.Driver) $($c.InfLeaf) $($c.Version) (pnputil $code)"
      }
    }
    Say "  old project driver-store packages: deleted $del of $($cands.Count) (kept $kept)"
  }
  if (-not ($DryRunOnly -or $DryRun) -and $script:InstalledState -is [Collections.IDictionary]) {
    if ($IsOverlayPkg) {
      $newOems = [Collections.Generic.List[string]]::new()
      foreach ($ko in $keptOverlay) { if (-not $newOems.Contains($ko)) { $newOems.Add($ko) } }
      foreach ($k in $active.Keys) {
        $ad = "$($active[$k]['Driver'])".Trim()
        if ($ad -and ($ad -notin $baseOems) -and -not $newOems.Contains($ad)) { $newOems.Add($ad) }
      }
      $script:InstalledState['overlay_oems'] = @($newOems)
    } else {
      $script:InstalledState['overlay_oems'] = @($keptOverlay)
      $script:InstalledState['baseline_oems'] = @($active.Values | ForEach-Object { "$($_['Driver'])".Trim() } | Where-Object { $_ } | Select-Object -Unique)
    }
  }
  if (-not $cands.Count) { return 'none' }
  if ($DryRunOnly -or $DryRun) { return "would delete $($cands.Count)" }
  return "deleted $del of $($cands.Count) (kept $kept)"
}
# 单个设备确认在用当前包后，按同样的提供者与更旧版本规则删驱动库中该 INF 的旧包，删前列名单。
function Remove-OldPackages([string]$infLeaf, [string]$id) {
  $cur = Get-Prop $id 'DEVPKEY_Device_DriverInfPath'
  $curVer = Get-Prop $id 'DEVPKEY_Device_DriverVersion'
  if (-not $cur -or -not $curVer) { Say "  ($id has no driver INF or version: old $infLeaf packages kept)"; return }
  $store = @(Get-Store -Refresh)
  $active = @{ $infLeaf = @{ Driver = $cur; Version = $curVer } }
  $cands = @(Select-OldProjectDrivers -Store $store -ActiveByInf $active -ProjectInfs @($infLeaf))
  foreach ($l in @(Format-OldProjectDriverLines $cands)) { Say "  $l" }
  foreach ($c in $cands) {
    $code = Invoke-Native 'pnputil.exe' @('/delete-driver', $c.Driver)
    if ($code) { Say "  kept $($c.Driver) $($c.InfLeaf) $($c.Version) (pnputil $code)" }
  }
}
# 进程里还钉着的旧 ARM64 实体。入参是本包在 FileRepository 的目录（注册目标目录 $u.Dir）与各进程的
# 模块行原文（'<进程> pid <号>: <模块全路径>'）。本包目录的实体已在 → NewLoaded 真，调用方不打警告，只在 umd 行
# 说明旧件留到进程结束；只有别的目录的实体 → 每行一条警告。
function Get-StaleUmdNote([string]$PkgDir, [string[]]$Lines) {
  $ent = [Collections.Generic.List[object]]::new()
  foreach ($l in $Lines) {
    if ($l -match '([A-Za-z]:\\[^:*?"<>|\r\n]*?)\\rk3588gpu_umd_arm64\.[Dd][Ll][Ll]') {
      $ent.Add([pscustomobject]@{ Line = $l; Dir = $Matches[1] })
    }
  }
  $pkg = $PkgDir.TrimEnd('\')
  $new = [bool](@($ent | Where-Object { $_.Dir -ieq $pkg }).Count)
  $pinned = @($ent | Where-Object { $_.Dir -ine $pkg } | ForEach-Object { $_.Line })
  return [pscustomobject]@{ NewLoaded = $new; Pinned = $pinned }
}
# UMD 日志清理。<UmdLogDir>\d3d10umd-<pid>.log 每进程一个、跨启动累积；最后写入早于 $UmdLogDays 天的删掉。
# UMD 以 FILE_SHARE_DELETE 打开日志（mesa d3d10umd Debug.cpp），直接删也会成功——先独占打开试一下，打不开 = 还有进程开着 → 跳过。
function Clear-UmdLogs {
  if (-not (Test-Path -LiteralPath $UmdLogDir)) { Say "  $UmdLogDir does not exist: nothing to clean"; return 'none (no folder)' }
  $cut = (Get-Date).AddDays(-$UmdLogDays)
  $all = @(Get-ChildItem -LiteralPath $UmdLogDir -Filter 'd3d10umd-*.log' -File -ErrorAction SilentlyContinue)
  $old = @($all | Where-Object { $_.LastWriteTime -lt $cut })
  Say ("  {0}\d3d10umd-*.log: {1} file(s), {2} last written before {3:yyyy-MM-dd HH:mm} ({4} days)" -f $UmdLogDir, $all.Count, $old.Count, $cut, $UmdLogDays)
  if ($DryRun) { foreach ($f in $old) { Say "  would delete $($f.Name) ($($f.LastWriteTime.ToString('yyyy-MM-dd HH:mm')), $($f.Length) bytes)" }; return "would delete $($old.Count) of $($all.Count)" }
  $del = 0; $busy = 0
  foreach ($f in $old) {
    try { $h = [IO.File]::Open($f.FullName, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None); $h.Dispose() }
    catch { $busy++; Say "  in use, kept: $($f.Name)"; continue }
    try { Remove-Item -LiteralPath $f.FullName -Force; $del++ } catch { $busy++; Say "  not deleted: $($f.Name) ($($_.Exception.Message))" }
  }
  Say "  deleted $del old UMD log(s); kept $busy in use; $($all.Count - $old.Count) newer than $UmdLogDays days left alone"
  return "deleted $del of $($all.Count) (older than $UmdLogDays days; $busy in use kept)"
}
# 用 AST 校验候选的 install-gpu.ps1 是否包含点源早退守卫（且守卫前不含会产生副作用的顶层语句），
# 防止回退旧包时误点源旧版脚本导致直接执行整套 GPU 安装主流程。
function Test-GpuDriverLibGuard {
  param([string]$Path, [switch]$RequireRankedOnly)
  if (-not $Path -or -not (Test-Path -LiteralPath $Path -PathType Leaf)) {
    return [pscustomobject]@{ Ok = $false; Path = "$Path"; ExportedFunctions = @(); Reason = 'file not found' }
  }
  $tok = $null; $err = $null
  try {
    $ast = [System.Management.Automation.Language.Parser]::ParseFile($Path, [ref]$tok, [ref]$err)
  } catch {
    return [pscustomobject]@{ Ok = $false; Path = $Path; ExportedFunctions = @(); Reason = "parse failed: $($_.Exception.Message)" }
  }
  if ($err -and $err.Count -gt 0) {
    return [pscustomobject]@{ Ok = $false; Path = $Path; ExportedFunctions = @(); Reason = "syntax error(s): $($err.Count)" }
  }
  if (-not $ast -or -not $ast.EndBlock -or -not $ast.EndBlock.Statements) {
    return [pscustomobject]@{ Ok = $false; Path = $Path; ExportedFunctions = @(); Reason = 'empty script body' }
  }
  $fns = [Collections.Generic.List[string]]::new()
  $guardFound = $false
  foreach ($st in $ast.EndBlock.Statements) {
    if ($st -is [System.Management.Automation.Language.FunctionDefinitionAst]) {
      if ($RequireRankedOnly -and $st.Name -eq 'Install-DriverPackage') {
        $params = if ($st.Parameters) { $st.Parameters } elseif ($st.Body.ParamBlock) { $st.Body.ParamBlock.Parameters }
        $paramNames = @($params | Where-Object { $_ } | ForEach-Object { $_.Name.VariablePath.UserPath })
        if ('RankedOnly' -notin $paramNames) {
          return [pscustomobject]@{ Ok = $false; Path = $Path; ExportedFunctions = @(); Reason = 'Install-DriverPackage lacks -RankedOnly' }
        }
      }
      $fns.Add($st.Name)
      continue
    }
    if ($st -is [System.Management.Automation.Language.AssignmentStatementAst] -and
        $st.Left.Extent.Text -ieq '$ErrorActionPreference') {
      continue
    }
    if ($st -is [System.Management.Automation.Language.PipelineAst] -and
        $st.PipelineElements.Count -eq 1 -and
        $st.PipelineElements[0] -is [System.Management.Automation.Language.CommandAst] -and
        $st.PipelineElements[0].GetCommandName() -ieq 'Set-StrictMode') {
      continue
    }
    if ($st -is [System.Management.Automation.Language.IfStatementAst] -and
        $st.Clauses.Count -eq 1 -and $null -eq $st.ElseClause) {
      $cond = $st.Clauses[0].Item1.Extent.Text.Trim()
      $bodyStmts = @($st.Clauses[0].Item2.Statements)
      if ($cond -match '(?i)^\$MyInvocation\.InvocationName\s+-eq\s+[''"]\.[''"]$' -and
          $bodyStmts.Count -eq 1 -and
          $bodyStmts[0] -is [System.Management.Automation.Language.ReturnStatementAst]) {
        $guardFound = $true
        break
      }
    }
    return [pscustomobject]@{
      Ok                = $false
      Path              = $Path
      ExportedFunctions = @()
      Reason            = "unexpected top-level statement before dot-source guard at line $($st.Extent.StartLineNumber): $($st.GetType().Name)"
    }
  }
  if (-not $guardFound) {
    return [pscustomobject]@{ Ok = $false; Path = $Path; ExportedFunctions = @(); Reason = 'missing dot-source early-return guard before main body' }
  }
  $missing = @('Install-DriverPackage', 'Get-GpuPackages' | Where-Object { $_ -notin $fns })
  if ($missing.Count -gt 0) {
    return [pscustomobject]@{ Ok = $false; Path = $Path; ExportedFunctions = @(); Reason = "missing required exported function(s) before guard: $($missing -join ', ')" }
  }
  return [pscustomobject]@{ Ok = $true; Path = $Path; ExportedFunctions = $fns.ToArray(); Reason = '' }
}
# 按优先级检查候选路径列表（先脚本所在目录，再驱动包目录），返回第一个通过点源守卫校验的脚本路径；
# 若全部未通过则返回逐路径失败原因，绝不回退执行无守卫的旧脚本。
function Resolve-GpuDriverLib {
  param([string[]]$CandidatePaths, [switch]$RequireRankedOnly)
  $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  $checked = [Collections.Generic.List[string]]::new()
  foreach ($raw in @($CandidatePaths)) {
    if (-not $raw) { continue }
    $full = try { [IO.Path]::GetFullPath($raw) } catch { $raw }
    if (-not $seen.Add($full)) { continue }
    $chk = Test-GpuDriverLibGuard -Path $full -RequireRankedOnly:$RequireRankedOnly
    if ($chk.Ok) {
      return [pscustomobject]@{
        Ok                = $true
        Path              = $full
        ExportedFunctions = $chk.ExportedFunctions
        Reason            = ''
      }
    }
    $checked.Add("${full}: $($chk.Reason)")
  }
  $why = if ($checked.Count -gt 0) { $checked -join '; ' } else { 'no candidate install-gpu.ps1 path given' }
  return [pscustomobject]@{ Ok = $false; Path = ''; ExportedFunctions = @(); Reason = $why }
}
# 校验并在隔离脚本块作用域中点源 install-gpu.ps1，仅将守卫之前导出的辅助函数写入当前脚本作用域，
# 防止旧版无守卫脚本误执行主流程，也避免 install-gpu.ps1 的 param 变量遮蔽调用方变量。
function Import-GpuDriverLib {
  param([string[]]$CandidatePaths, [switch]$RequireRankedOnly)
  $resolved = Resolve-GpuDriverLib -CandidatePaths $CandidatePaths -RequireRankedOnly:$RequireRankedOnly
  if (-not $resolved.Ok) {
    throw "refused to dot-source install-gpu.ps1 ($($resolved.Reason))"
  }
  $exported = & {
    param([string]$LibPath, [string[]]$Names)
    . $LibPath
    $map = [ordered]@{}
    foreach ($fn in $Names) {
      $item = Get-Item -LiteralPath "Function:\$fn" -ErrorAction SilentlyContinue
      if (-not $item) { throw "driver library $LibPath did not export function $fn" }
      $map[$fn] = $item.ScriptBlock
    }
    return $map
  } $resolved.Path $resolved.ExportedFunctions
  foreach ($fn in $exported.Keys) {
    Set-Item -LiteralPath "Function:\script:$fn" -Value $exported[$fn]
  }
  return $resolved.Path
}
# 两个驱动版本串的大小（纯函数，单测直接喂板上读到的版本）。版本串是 INF 的 DriverVer 版本段，四段都按数值比较：
# 例如 30.0.1123.729 低于 30.0.1123.1741，按字符串比较会判成更高。任一方不是四段非负整数（空串、读不到、段数不同、
# 含字母或符号、超出 64 位）时返回 $null，调用方按比较不了处理，不猜大小。
# 先验证两侧全部四段再比较：前面的段已分出大小时，后面的坏段同样使结果不可信
# （31.0.x.0 对 30.0.1123.1741 第一段就已分出大小，但版本串不合法，不能当作 31 高于 30）。
function Compare-DriverVersion([AllowNull()][string]$Left, [AllowNull()][string]$Right) {
  $l = "$Left" -split '\.'
  $r = "$Right" -split '\.'
  if ($l.Count -ne 4 -or $r.Count -ne 4) { return $null }
  $lv = [long[]]::new(4)
  $rv = [long[]]::new(4)
  for ($i = 0; $i -lt 4; $i++) {
    $a = 0L; $b = 0L
    if ($l[$i] -notmatch '^[0-9]+$' -or $r[$i] -notmatch '^[0-9]+$' -or -not [long]::TryParse($l[$i], [ref]$a) -or -not [long]::TryParse($r[$i], [ref]$b)) { return $null }
    $lv[$i] = $a; $rv[$i] = $b
  }
  for ($i = 0; $i -lt 4; $i++) {
    if ($lv[$i] -lt $rv[$i]) { return -1 }
    if ($lv[$i] -gt $rv[$i]) { return 1 }
  }
  return 0
}
# 采集、输入音频与补丁版社区驱动的装后核对使用同一判据。
# 设备不在场（空列表、Present 为 False 或问题码 45）时驱动包仅进入驱动库，判定通过并置 StoreOnly；
# 设备在场时逐个核对 DEVPKEY_Device_DriverVersion 与 DEVPKEY_Device_DriverInfPath：
#   - 全部在场设备已绑定目标版本与目标 INF：判定通过（若 $RebootAsked 为真则仍由调用方保留重启标记）；
#   - 存在版本或 INF 尚未切换的设备且 $RebootAsked 为真（例如忙设备返回 3010 或 rebootRequired）：
#     判定为 REBOOT PENDING，记录当前与目标版本/INF，不中断后续步骤，脚本最终以 3010 退出；
#   - 存在版本或 INF 不符且 $RebootAsked 为假（例如 259 未成功降级）：判定为硬失败并写出两侧版本与 INF。
# $RankedOnly（只按排名安装的驱动，目前是 rk3xi2c）另认一种通过：设备用的版本高于包内版本时，Windows 不把排名更低的
# 包内的驱动装到设备上（pnputil 回 259），这一台照实保留，不算不符。汇总行以 kept 开头，写出设备的实际版本与包内版本。
# 被保留的实例没有要重启才完成的切换：全部在场实例都保留时不记重启原因，即使安装步骤要求了重启；只有一部分实例保留、
# 其余已在包内版本上而安装步骤要求重启时，才有切换等重启完成，汇总行写出 REBOOT PENDING 并计入重启原因。
# 版本相同而 INF 不是本次发布的包、版本低于包内版本（例如仍是社区版 1.0.0.0）仍按上面三条判。
# 设备的状态与问题码不参与判定，只照实写出（例如停用的实例，问题码 22）。
function Get-ResidentDriverVerdict {
  param(
    [AllowNull()][object[]]$Devices,
    [string]$WantVersion,
    [string]$WantInf,
    [switch]$MultiInstance,
    [switch]$RebootAsked,
    [switch]$RankedOnly
  )
  function Read-SnapProp($Obj, [string]$Name, [string]$Fallback = '') {
    if ($null -eq $Obj) { return $Fallback }
    $prop = $Obj.PSObject.Properties[$Name]
    if ($null -eq $prop -or $null -eq $prop.Value -or "$($prop.Value)" -eq '') { return $Fallback }
    return "$($prop.Value)"
  }
  $present = @(foreach ($d in @($Devices)) {
    if ($null -eq $d) { continue }
    $pFlag = Read-SnapProp $d 'Present' ''
    $pCode = Read-SnapProp $d 'Problem' ''
    if ($pFlag -ine 'False' -and $pCode -ne '45' -and $pCode -ine 'CM_PROB_PHANTOM') { $d }
  })
  if ($present.Count -eq 0) {
    return [pscustomobject]@{
      Ok            = $true
      StoreOnly     = $true
      RebootPending = $false
      Row           = "installed $WantVersion, driver store only (device not present)"
      Detail        = "not present; the driver package ($WantInf, version $WantVersion) stays in the driver store until the device appears"
      Why           = ''
    }
  }
  $bad = [Collections.Generic.List[string]]::new()
  # 保留下来的在场实例：只按排名安装的驱动，设备用的版本高于包内版本。Version 是设备的实际版本，Text 写进 Detail。
  $kept = [Collections.Generic.List[object]]::new()
  foreach ($d in $present) {
    $id = Read-SnapProp $d 'InstanceId' '(unknown)'
    $rawVer = Read-SnapProp $d 'Version' ''
    $rawInf = Read-SnapProp $d 'Inf' ''
    $st = Read-SnapProp $d 'Status' 'unknown'
    $pb = Read-SnapProp $d 'Problem' 'unreadable'
    $dv = if ($rawVer) { $rawVer } else { '(none)' }
    $di = if ($rawInf) { $rawInf } else { '(none)' }
    $wi = if ($WantInf) { $WantInf } else { '(unspecified)' }
    $verMatch = ($rawVer -ne '' -and $rawVer -eq "$WantVersion")
    $infMatch = ((-not $WantInf) -or ($rawInf -ieq "$WantInf"))
    if ($verMatch -and $infMatch) { continue }
    $order = if ($RankedOnly) { Compare-DriverVersion $rawVer $WantVersion } else { $null }
    if ($null -ne $order -and $order -gt 0) { $kept.Add([pscustomobject]@{ Version = $rawVer; Text = "version $dv (INF $di)" }); continue }
    $bad.Add("${id}: device has version $dv (INF $di) [status $st, problem $pb], want package version $WantVersion (store INF $wi)")
  }
  if ($bad.Count -gt 0) {
    $why = $bad -join '; '
    if ($RebootAsked) {
      return [pscustomobject]@{
        Ok            = $true
        StoreOnly     = $false
        RebootPending = $true
        Row           = "installed $WantVersion, REBOOT PENDING ($why)"
        Detail        = "reboot pending before binding completes: $why"
        Why           = $why
      }
    }
    return [pscustomobject]@{
      Ok            = $false
      StoreOnly     = $false
      RebootPending = $false
      Row           = "FAILED ($why)"
      Detail        = "post-install version check failed: $why"
      Why           = $why
    }
  }
  # 保留下来的实例的写法：汇总行写出实际版本（有几个不同的版本都写出），并说明它们比包内版本新、因为按排名安装而不替换；
  # 只有一部分实例被保留时另写台数。Detail 另写出设备实际用的 INF 与包在驱动库里的 INF，仍在包内版本上的实例写台数。
  $keptRow = ''
  $keptDetail = ''
  if ($kept.Count) {
    $keptRow = "kept $(@($kept | ForEach-Object { $_.Version } | Select-Object -Unique) -join ', ')"
    if ($kept.Count -lt $present.Count) { $keptRow += " on $($kept.Count) device(s)" }
    $keptRow += " (newer than the package $WantVersion, ranked install)"
    $keptDetail = "$(@($kept | ForEach-Object { $_.Text } | Select-Object -Unique) -join ', ') kept (newer than the package $WantVersion, store INF $WantInf; ranked install, not replaced)"
    if ($kept.Count -lt $present.Count) { $keptDetail += "; $($present.Count - $kept.Count) device(s) on the package $WantVersion (INF $WantInf)" }
  }
  # 被保留的实例不算待重启：设备上没有要重启才完成的切换。只有一部分实例被保留时，其余实例在本步换到了包内版本，
  # 安装步骤要求重启时这些切换等重启完成，这时记待重启（与汇总行里的 REBOOT PENDING 一致）。
  $pending = ([bool]$RebootAsked -and $kept.Count -lt $present.Count)
  if ($MultiInstance) {
    $okDevs = @($present | Where-Object { (Read-SnapProp $_ 'Status' '') -eq 'OK' })
    $notOk = @($present | Where-Object { (Read-SnapProp $_ 'Status' '') -ne 'OK' } | ForEach-Object { "$(Read-SnapProp $_ 'InstanceId' '(unknown)')=$(Read-SnapProp $_ 'Status' 'unknown')" })
    $suffix = if ($notOk.Count) { " ($($notOk -join ', '))" } else { '' }
    $text = "$($okDevs.Count) of $($present.Count) device(s) OK$suffix"
    # 只有一部分实例被保留且待重启时，汇总行写出待重启、等重启完成的台数与版本：读者从这一行看出重启原因，
    # 不必与 hotupdate 行对照。全部实例被保留时 $pending 为假，这一行不带 REBOOT PENDING。
    $segments = [Collections.Generic.List[string]]::new()
    $segments.Add($(if ($keptRow) { $keptRow } else { "installed $WantVersion" }))
    if ($pending -and $kept.Count -gt 0) {
      $segments.Add("REBOOT PENDING ($($present.Count - $kept.Count) of $($present.Count) device(s) on the package $WantVersion (INF $WantInf) take effect after the board reboots)")
    }
    $segments.Add($text)
    $row = $segments -join ', '
    $detail = if ($keptDetail) { "$keptDetail; $text" } else { "INF $WantInf, version $WantVersion; $text" }
    return [pscustomobject]@{
      Ok            = $true
      StoreOnly     = $false
      RebootPending = $pending
      Row           = $row
      Detail        = $detail
      Why           = ''
    }
  }
  $d0 = $present[0]
  $st0 = Read-SnapProp $d0 'Status' 'unknown'
  $cls0 = Read-SnapProp $d0 'Class' '(none)'
  $inf0 = Read-SnapProp $d0 'Inf' '(none)'
  $ver0 = Read-SnapProp $d0 'Version' '(none)'
  $prob0 = Read-SnapProp $d0 'Problem' 'unreadable'
  $row0 = if ($keptRow) { $keptRow } else { "installed $WantVersion" }
  $verText = if ($keptDetail) { $keptDetail } else { "INF $inf0, version $ver0" }
  if ($st0 -eq 'OK') {
    return [pscustomobject]@{
      Ok            = $true
      StoreOnly     = $false
      RebootPending = $pending
      Row           = "$row0, device started"
      Detail        = "status OK, class $cls0, $verText"
      Why           = ''
    }
  }
  $pendingHint = if ($RebootAsked) { 'reboot pending: the new driver takes effect after the board reboots' } else { 'the device starts after the new ACPI table is applied and the board reboots' }
  return [pscustomobject]@{
    Ok            = $true
    StoreOnly     = $false
    RebootPending = $pending
    Row           = "$row0, device present (status $st0, problem $prob0)"
    Detail        = "present, status $st0, problem $prob0, $verText ($pendingHint)"
    Why           = ''
  }
}
# ---- 按组件装包 ----
# tools\build.ps1 在 build-info.txt 里给每个组件写一行 "component <名> <内容标识> <说明>"。标识由该组件的源码（git 树哈希）、
# 不按包版本盖章的包内文件与构建选项算出：两个包的标识相同，说明这个组件除版本号以外完全相同，设备在用的旧版本可以沿用。
# 读 build-info.txt 的版本行与组件表（纯函数，入参是文件的各行）
function Read-ComponentTable([AllowNull()][string[]]$Lines) {
  $t = [ordered]@{}
  $ver = ''
  foreach ($l in @($Lines)) {
    if ("$l" -match '^component\s+(\S+)\s+(\S+)') { $t[$Matches[1]] = $Matches[2] }
    elseif (-not $ver -and "$l" -match '^version\s+(\S+)') { $ver = $Matches[1] }
  }
  return [pscustomobject]@{ Version = $ver; Components = $t }
}
# 能比较的内容标识：16 位小写十六进制。dirty（出包时源码有改动）、unknown、not-in-package 都不能比较。
function Test-ComponentId([AllowNull()][string]$Id) { return [bool]("$Id" -cmatch '^[0-9a-f]{16}$') }
# 组件设备能否作为沿用的依据（纯函数）。入参是设备快照（InstanceId、Present、Status、Class、Problem、Version）。
# 在场的实例（Present 不为 False、问题码不是 45）都要问题码 0 或 22（22 = 停用），且驱动版本相同。没有在场的实例时
# 不能沿用：驱动包只在驱动库里，装没装、装的哪一版都无从核对。给了 $WantClass（GPU 设备）时另要类相同、状态 OK、问题码 0。
# 能沿用时 Why 写出判定依据：实例数、版本与各在场实例的问题码（按实例顺序用 / 分隔），GPU 设备另写类与状态；
# 不装的组件在 content 一行的末尾写出它，日志里看得到当时设备的样子。
function Get-ComponentDeviceState([AllowNull()][object[]]$Devices, [string]$WantClass = '') {
  function Read-Snap($Obj, [string]$Name) {
    $p = if ($null -ne $Obj) { $Obj.PSObject.Properties[$Name] } else { $null }
    if ($null -eq $p -or $null -eq $p.Value) { return '' }
    return "$($p.Value)"
  }
  $present = @(@($Devices) | Where-Object { $null -ne $_ -and (Read-Snap $_ 'Present') -ine 'False' -and (Read-Snap $_ 'Problem') -ne '45' })
  if (-not $present.Count) { return [pscustomobject]@{ Ok = $false; Version = ''; Why = 'device not present' } }
  $codes = [Collections.Generic.List[string]]::new()
  foreach ($d in $present) {
    $id = Read-Snap $d 'InstanceId'
    $pc = Read-Snap $d 'Problem'
    if (-not $pc) { $pc = 'unreadable' }
    if ($WantClass) {
      if ((Read-Snap $d 'Class') -ne $WantClass -or (Read-Snap $d 'Status') -ne 'OK' -or $pc -ne '0') {
        return [pscustomobject]@{ Ok = $false; Version = ''; Why = "${id}: class $(Read-Snap $d 'Class'), status $(Read-Snap $d 'Status'), problem $pc (want $WantClass, OK, 0)" }
      }
    } elseif ($pc -notin '0', '22') {
      return [pscustomobject]@{ Ok = $false; Version = ''; Why = "${id}: problem $pc (want 0, or 22 for a disabled device)" }
    }
    $codes.Add($pc)
  }
  $vers = @($present | ForEach-Object { Read-Snap $_ 'Version' } | Select-Object -Unique)
  if ($vers.Count -ne 1 -or -not $vers[0]) { return [pscustomobject]@{ Ok = $false; Version = ''; Why = "the devices report version(s) '$($vers -join "', '")', want one" } }
  $cls = if ($WantClass) { ", class $WantClass, status OK" } else { '' }
  return [pscustomobject]@{ Ok = $true; Version = $vers[0]; Why = "$($present.Count) device(s) on $($vers[0]), problem $($codes -join '/')$cls" }
}
# 内容相同时沿用的判定（纯函数）。返回 @{ Same; Kept; Row; Why }：
#   -Force、本包的标识不能比较、设备不能作为依据、参照里没有或不能比较、标识不同：Same 为假，Why 写原因，照装；
#   标识相同：Same 为真。参照的版本等于本包版本时 Row 写 skipped；不同时写 same 并置 Kept（沿用参照的版本，装后不按版本判失败）。
function Get-ComponentSameVerdict {
  param(
    [AllowNull()][string]$NewId,
    [AllowNull()][string]$OldId,
    [string]$NewVersion,
    [string]$OldVersion,
    [string]$OldSource,
    [bool]$Force,
    [bool]$DeviceOk = $true,
    [string]$DeviceWhy = '',
    # Resolve-ComponentBasis 给出的照装原因（记录为 installing、两个参照不一致）
    [string]$BasisWhy = '',
    # 随 KMD 装的细分行用：not-in-package（包不带这一部分）也能比较，两边都写它才算相同，只一边写时照装。
    # 独立组件不用：它们的 not-in-package 表示包里没有可装的东西，照装再由安装步骤报缺。
    [switch]$AbsentComparable
  )
  $newOk = (Test-ComponentId $NewId) -or ($AbsentComparable -and $NewId -ceq 'not-in-package')
  $oldOk = (Test-ComponentId $OldId) -or ($AbsentComparable -and $OldId -ceq 'not-in-package')
  # 本包没有该组件的行时 $NewId 为空，同样照装（原因写作 content id is ''）
  $why = if ($Force) { '-Force: installed whatever the content' }
    elseif (-not $newOk) { "the package content id is '$NewId', not comparable" }
    elseif (-not $DeviceOk) { $DeviceWhy }
    elseif ($BasisWhy) { $BasisWhy }
    elseif (-not $OldId) { "no content id for it in $OldSource" }
    elseif (-not $oldOk) { "the content id in $OldSource is '$OldId', not comparable" }
    elseif ($OldId -cne $NewId) { "content differs: $OldId in $OldSource, $NewId in this package" }
    else { '' }
  # KeptVersion：不装时设备上留用的驱动版本（写进实装状态的 installed_version）
  if ($why) { return [pscustomobject]@{ Same = $false; Kept = $false; Row = ''; Why = $why; KeptVersion = '' } }
  if ($OldVersion -and $OldVersion -eq $NewVersion) { return [pscustomobject]@{ Same = $true; Kept = $false; Row = "skipped (already $NewVersion, content $NewId)"; Why = ''; KeptVersion = $NewVersion } }
  return [pscustomobject]@{ Same = $true; Kept = $true; Row = "same (content $NewId as $OldSource; keeps $OldVersion)"; Why = ''; KeptVersion = $OldVersion }
}
# 只按排名安装的组件（rk3xi2c）按内容标识判相同之后，能否不装、沿用设备在用的版本（纯函数）。$PackageVersion 是本包 INF 的版本，
# $DeviceVersion 是设备在用的版本（-CompareWith 不读设备时取记录或参照里的版本，$Where 写出出处）。按排名安装时，包内版本高于
# 设备在用的版本就会把设备换到包内驱动上，不高于时不换（开发板实测：装比板上旧的包时，I2C 控制器留在板上更高的版本）。
# $ConfirmedBy 是判相同时核对过的包组件表的出处（Resolve-ComponentBasis 的 ConfirmedBy）：设备在用版本的包目录，或 -CompareWith
# 给的 build-info.txt。它非空时，标识说明的就是该版本那个包里的驱动，内容相同即不装，版本高低只写进说明：tools\build.ps1 按包版本
# 给 INF 盖章，每个新包的 INF 版本都高于设备上的，按版本照装会让内容未变的组件在每次升级时都重装。
# 它为空串时依据只有记录：设备保留更高版本时，记录的版本是设备的、标识却是当时那个包的（Get-RecordVersion），设备上那一份的内容
# 只有该版本的包目录能说明，包目录不在（已回收，或那个版本是手工 pnputil 装的）时无从核对。这时包内版本更高就照装，两个版本
# 比较不了时同样照装；不高于时照装也不会换掉设备上的驱动，按内容标识不装与照装对设备的结果相同。
# 返回 @{ Keep; Why }：Keep 为假时照装，Why 是原因；为真时 Why 写出两个版本，写在不装的那一行。
function Get-RankedKeepVerdict([AllowNull()][string]$PackageVersion, [AllowNull()][string]$DeviceVersion, [string]$Where = 'on the devices', [string]$ConfirmedBy = '') {
  $order = if (-not $PackageVersion -or -not $DeviceVersion) { $null } elseif ($PackageVersion -ceq $DeviceVersion) { 0 } else { Compare-DriverVersion $PackageVersion $DeviceVersion }
  $kept = "the content id matches $ConfirmedBy, so the devices keep their driver"
  if ($null -eq $order) {
    if ($ConfirmedBy) { return [pscustomobject]@{ Keep = $true; Why = "ranked install: the package driver version '$PackageVersion' and '$DeviceVersion' $Where cannot be compared; $kept" } }
    return [pscustomobject]@{ Keep = $false; Why = "ranked install: the package driver version '$PackageVersion' and '$DeviceVersion' $Where cannot be compared, so installing may move the devices to the package" }
  }
  if ($order -gt 0) {
    if ($ConfirmedBy) { return [pscustomobject]@{ Keep = $true; Why = "ranked install: the package driver $PackageVersion is newer than $DeviceVersion $Where; $kept" } }
    return [pscustomobject]@{ Keep = $false; Why = "ranked install: the package driver $PackageVersion is newer than $DeviceVersion $Where, so installing moves the devices to it" }
  }
  if ($order -eq 0) { return [pscustomobject]@{ Keep = $true; Why = "ranked install: the package driver $PackageVersion is the version $Where" } }
  return [pscustomobject]@{ Keep = $true; Why = "ranked install: the package driver $PackageVersion is older than $DeviceVersion $Where, which installing does not replace" }
}
# ---- 实装状态 installed-state.json（格式见文件头） ----
# 读实装状态（纯函数，入参是文件全文）。返回 @{ Ok; Data; Why }：Data 是可改写的字典；读不出或不是 schema 1 时 Ok 为假。
function Read-InstalledState([AllowNull()][string]$Text) {
  if ([string]::IsNullOrWhiteSpace($Text)) { return [pscustomobject]@{ Ok = $false; Data = $null; Why = 'empty file' } }
  try { $d = $Text | ConvertFrom-Json -AsHashtable -ErrorAction Stop } catch { return [pscustomobject]@{ Ok = $false; Data = $null; Why = "not JSON: $($_.Exception.Message)" } }
  if ($d -isnot [Collections.IDictionary] -or "$($d['schema'])" -ne '1' -or $d['components'] -isnot [Collections.IDictionary]) {
    return [pscustomobject]@{ Ok = $false; Data = $null; Why = 'not schema 1 with a components object' }
  }
  if ($d['run'] -isnot [Collections.IDictionary]) { $d['run'] = [ordered]@{} }
  return [pscustomobject]@{ Ok = $true; Data = $d; Why = '' }
}
function New-InstalledState { return [ordered]@{ schema = 1; updated = ''; run = [ordered]@{}; components = [ordered]@{} } }
# 组件 $Name 的记录（字典），没有时返回 $null
function Get-StateEntry($State, [string]$Name) {
  if ($State -isnot [Collections.IDictionary] -or $State['components'] -isnot [Collections.IDictionary]) { return $null }
  $e = $State['components'][$Name]
  if ($e -is [Collections.IDictionary]) { return $e }
  return $null
}
# 写实装状态：先写同目录的 .tmp 并刷到磁盘，再改名替换。装包中途蓝屏时文件是完整的旧一份或新一份，不会只写了一半。
function Save-InstalledState([string]$Path, $State) {
  $State['updated'] = (Get-Date).ToString('o')
  $bytes = [Text.UTF8Encoding]::new($false).GetBytes(($State | ConvertTo-Json -Depth 8))
  $dirOf = Split-Path -Parent $Path
  if (-not (Test-Path -LiteralPath $dirOf)) { New-Item -ItemType Directory -Force $dirOf | Out-Null }
  $tmp = "$Path.tmp"
  $fs = [IO.File]::Open($tmp, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::None)
  try { $fs.Write($bytes, 0, $bytes.Length); $fs.Flush($true) } finally { $fs.Dispose() }
  [IO.File]::Move($tmp, $Path, $true)
}
# 比较的依据（纯函数）。$Entry 是实装状态里该组件的记录（出处 $StateSource）；$RefTable 是设备在用版本的包目录的组件表
# （出处 $RefSource，包目录不在时为 $null），在场时须与记录一致。规则见文件头"记录的用法"：没有可用的记录就照装。
# -NoDevice（-CompareWith .json）不比较记录的版本与设备的版本，留用版本取记录的版本。-RefOnly（-CompareWith build-info.txt）
# 不看记录，只与 $RefTable 比较。-AbsentComparable（随 KMD 装的细分行）时记录的 not-in-package 也能比较，
# $RefTable 在场时同样要写 not-in-package。返回 @{ OldId; OldVersion; Source; Why; ConfirmedBy }：Why 非空时照装。
# ConfirmedBy：旧标识取自或核对过 $RefTable（那个包自己的组件表）时为 $RefSource，只有记录时为空串；只按排名安装的组件据此
# 决定是否另按版本判断（Get-RankedKeepVerdict）。
function Resolve-ComponentBasis {
  param([string]$Name, [AllowNull()]$Entry, [string]$StateSource, [AllowNull()]$RefTable, [string]$RefSource,
        [string]$DeviceVersion = '', [switch]$NoDevice, [switch]$RefOnly, [switch]$AbsentComparable)
  $refId = if ($RefTable -and $RefTable.Components.Contains($Name)) { "$($RefTable.Components[$Name])" } else { '' }
  if ($RefOnly) { return [pscustomobject]@{ OldId = $refId; OldVersion = $(if ($RefTable) { "$($RefTable.Version)" } else { '' }); Source = $RefSource; Why = ''; ConfirmedBy = $(if ($RefTable) { $RefSource } else { '' }) } }
  $why = ''
  if (-not $Entry) { $why = "no record for $Name in $StateSource" }
  else {
    $st = "$($Entry['state'])"; $eId = "$($Entry['id'])"; $eVer = "$($Entry['installed_version'])"
    $why = if ($st -eq 'installing') { "$StateSource says package $($Entry['package']) started installing $Name and recorded no end (the run was interrupted)" }
      elseif ($st -notin 'installed', 'same', 'skipped') { "the record for $Name in $StateSource has state '$st' (want installed, same or skipped)" }
      elseif (-not (Test-ComponentId $eId) -and -not ($AbsentComparable -and $eId -ceq 'not-in-package')) { "the record for $Name in $StateSource has content id '$eId', not comparable" }
      elseif (-not $NoDevice -and $eVer -ne $DeviceVersion) { "$StateSource records $Name on version '$eVer' but the device runs $DeviceVersion (the record is stale)" }
      else { '' }
  }
  if ($why) { return [pscustomobject]@{ OldId = ''; OldVersion = ''; Source = $StateSource; Why = $why; ConfirmedBy = '' } }
  $keep = if ($NoDevice) { $eVer } else { $DeviceVersion }
  if ($RefTable) {
    if ($refId -cne $eId) { return [pscustomobject]@{ OldId = ''; OldVersion = ''; Source = $RefSource; Why = "the references disagree: content '$refId' in $RefSource, $eId in $StateSource"; ConfirmedBy = '' } }
    return [pscustomobject]@{ OldId = $eId; OldVersion = $keep; Source = "$StateSource, confirmed by $RefSource"; Why = ''; ConfirmedBy = $RefSource }
  }
  return [pscustomobject]@{ OldId = $eId; OldVersion = $keep; Source = $StateSource; Why = ''; ConfirmedBy = '' }
}
# 随 KMD 一起装进驱动库的细分组件行（tools\build.ps1 组件表里的 umd-*、hmft、mjmft；KMD 的 INF 把它们一起装）。
# 入参是组件名的集合，返回其中的细分行，按序数排序（调用方用 @() 收集）。
function Get-KmdCarriedRows([AllowNull()][object[]]$Names) {
  $rows = [string[]]@(@($Names) | Where-Object { "$_" -cmatch '^(umd-[a-z0-9-]+|hmft|mjmft)$' } | ForEach-Object { "$_" } | Select-Object -Unique)
  [Array]::Sort($rows, [StringComparer]::Ordinal)
  return $rows
}
# 一个组件装不装（纯函数）。$PkgTable 是本包的组件表；$Device 是 Get-ComponentDeviceState 的结果，$null 表示不看设备
# （-CompareWith）；$State 是实装状态；$RefTable 是设备在用版本的包目录（或 -CompareWith 的 build-info.txt）的组件表。
# KMD 另核细分行：本包、记录与 $RefTable 里出现的每一行都要判相同，任一行不能判相同（包括本包缺这一行）时 KMD 照装。
# 细分行在本包、记录（与在场的 $RefTable）里都写 not-in-package 时算相同：不带 OpenCL 的 dev 包不必每次重装 KMD；
# 只一处写 not-in-package（例如 OpenCL 从有到无）时照装，由本包的 INF 写入或删去对应的注册值。
# 给 $RankedVersion（只按排名安装的组件，本包 INF 的版本）时，按内容判相同之后另调用 Get-RankedKeepVerdict：设备在用版本的包目录
# （或 -CompareWith 的 build-info.txt）核对过标识时内容相同即沿用；依据只有记录时与设备在用的版本比较（不读设备时与沿用的版本
# 比较），不能沿用就照装。能沿用时结果另带 RankedWhy，写在不装的那一行。
# 返回 Get-ComponentSameVerdict 的结果。
function Get-ComponentDecision {
  param($PkgTable, [string]$Name, $Device, $State, [string]$StateSource, $RefTable, [string]$RefSource, [bool]$Force, [switch]$RefOnly, [string]$RankedVersion = '')
  $names = @($Name)
  if ($Name -eq 'kmd') {
    $seen = @()
    if ($PkgTable) { $seen += @($PkgTable.Components.Keys) }
    if ($RefTable) { $seen += @($RefTable.Components.Keys) }
    if (-not $RefOnly -and $State -is [Collections.IDictionary] -and $State['components'] -is [Collections.IDictionary]) { $seen += @($State['components'].Keys) }
    $names += @(Get-KmdCarriedRows $seen)
  }
  $main = $null
  foreach ($n in $names) {
    $newId = if ($PkgTable -and $PkgTable.Components.Contains($n)) { "$($PkgTable.Components[$n])" } else { '' }
    $newVer = if ($PkgTable) { "$($PkgTable.Version)" } else { '' }
    $devOk = $true; $devWhy = ''
    $b = [pscustomobject]@{ OldId = ''; OldVersion = ''; Source = $RefSource; Why = ''; ConfirmedBy = '' }
    $carried = $n -ne $Name
    if ($null -eq $Device) { $b = Resolve-ComponentBasis -Name $n -Entry (Get-StateEntry $State $n) -StateSource $StateSource -RefTable $RefTable -RefSource $RefSource -NoDevice -RefOnly:$RefOnly -AbsentComparable:$carried }
    elseif ($Device.Ok) { $b = Resolve-ComponentBasis -Name $n -Entry (Get-StateEntry $State $n) -StateSource $StateSource -RefTable $RefTable -RefSource $RefSource -DeviceVersion $Device.Version -AbsentComparable:$carried }
    else { $devOk = $false; $devWhy = $Device.Why }
    $v = Get-ComponentSameVerdict -NewId $newId -OldId $b.OldId -NewVersion $newVer -OldVersion $b.OldVersion -OldSource $b.Source -Force $Force -DeviceOk $devOk -DeviceWhy $devWhy -BasisWhy $b.Why -AbsentComparable:$carried
    if ($n -eq $Name -and $v.Same -and $RankedVersion) {
      $rk = if ($null -eq $Device) { Get-RankedKeepVerdict $RankedVersion $v.KeptVersion "per $($b.Source)" $b.ConfirmedBy } else { Get-RankedKeepVerdict $RankedVersion $Device.Version 'on the devices' $b.ConfirmedBy }
      if (-not $rk.Keep) { return [pscustomobject]@{ Same = $false; Kept = $false; Row = ''; Why = $rk.Why; KeptVersion = '' } }
      $v | Add-Member -NotePropertyName RankedWhy -NotePropertyValue $rk.Why
    }
    if ($n -eq $Name) { $main = $v; if (-not $v.Same) { return $v }; continue }
    if (-not $v.Same) { return [pscustomobject]@{ Same = $false; Kept = $false; Row = ''; Why = "$n (installed with ${Name}): $($v.Why)"; KeptVersion = '' } }
  }
  return $main
}
# 装包计划（纯函数）：把一次读回的结论（每个组件 Get-ComponentDecision 的结果）排成"装哪些、哪些未变"。
# $Names 是要判的组件，按 build-info.txt 的次序给出；kmd 已包含随它装的细分行（umd-*、hmft、mjmft 的标识不同时
# Get-ComponentDecision 判 kmd 照装），所以这里不再单列细分行。$Decisions 是 名 -> Get-ComponentDecision 的结果；
# $ReadWhy 非空表示这一回读不了（实装状态读不出、设备读不出、有读回不能比较的组件行）：这时每个能装的组件都算要装，
# 原因写 $ReadWhy——漏装一个没变的组件会拿旧驱动判，多装一次只费时间。包里写 not-in-package 的组件不装（没有可装的
# 东西），单列在 NotInPackage；没有决策的组件同样算要装（保守）。
# 返回 @{ Install=@(名); Unchanged=@(名); NotInPackage=@(名); Lines=@(日志行); Why=[ordered] 名 -> 照装原因 }：
#   Lines 里未变的组件各一行 "component <名> unchanged (<标识>)"（装包日志按这个写法记），not-in-package 的另写一行。
function Get-ComponentInstallPlan {
  param($PkgTable, [string[]]$Names, [AllowNull()][Collections.IDictionary]$Decisions, [string]$ReadWhy = '')
  $install = [Collections.Generic.List[string]]::new()
  $unchanged = [Collections.Generic.List[string]]::new()
  $absent = [Collections.Generic.List[string]]::new()
  $lines = [Collections.Generic.List[string]]::new()
  $why = [ordered]@{}
  foreach ($n in @($Names)) {
    $id = if ($PkgTable -and $PkgTable.Components -and $PkgTable.Components.Contains($n)) { "$($PkgTable.Components[$n])" } else { '' }
    if ($id -ceq 'not-in-package') {
      $absent.Add($n)
      $lines.Add("component $n not-in-package (nothing for it in this package)")
      continue
    }
    $d = if ($Decisions -and $Decisions.Contains($n)) { $Decisions[$n] } else { $null }
    if (-not $ReadWhy -and $d -and $d.Same) {
      $unchanged.Add($n)
      $lines.Add("component $n unchanged ($id)")
      continue
    }
    $install.Add($n)
    $why[$n] = if ($ReadWhy) { $ReadWhy }
      elseif ($d -and "$($d.Why)") { "$($d.Why)" }
      elseif (-not $id) { "no component line for $n in build-info.txt" }
      else { "no readback for $n (the board state could not be read)" }
  }
  return [pscustomobject]@{ Install = $install.ToArray(); Unchanged = $unchanged.ToArray(); NotInPackage = $absent.ToArray(); Lines = $lines.ToArray(); Why = $why }
}
# 参照的组件表：-CompareWith 给出的那一份；否则设备在用的版本 <V> 的包目录（与本包同一个上级目录）里的 build-info.txt。
# 板上的包目录是 C:\rock5t\drivers\rk3588gpu\<版本>\，读过的按路径缓存。
$script:ComponentRefs = @{}
function Get-ComponentReference([string]$DeviceVersion) {
  $path = if ($CompareWith) { $CompareWith } elseif ($DeviceVersion) { Join-Path (Join-Path (Split-Path -Parent $dir) $DeviceVersion) 'build-info.txt' } else { '' }
  if (-not $path) { return [pscustomobject]@{ Table = $null; Source = 'the device (it reports no driver version)' } }
  if (-not $script:ComponentRefs.ContainsKey($path)) {
    $t = $null
    if (Test-Path -LiteralPath $path -PathType Leaf) { try { $t = Read-ComponentTable @([IO.File]::ReadAllLines($path)) } catch { $t = $null } }
    $src = if (-not $t) { "$path (not readable)" } elseif ($CompareWith) { $path } else { "package $DeviceVersion on the device" }
    $script:ComponentRefs[$path] = [pscustomobject]@{ Table = $t; Source = $src }
  }
  return $script:ComponentRefs[$path]
}
# 设备快照：按实例 ID（可带通配）取设备（在场与不在场的都取，Get-ComponentDeviceState 再筛）
function Get-DeviceSnaps([string]$InstancePattern) {
  return @(foreach ($d in @(Get-PnpDevice -InstanceId $InstancePattern -ErrorAction SilentlyContinue)) {
    [pscustomobject]@{
      InstanceId = $d.InstanceId; Present = $d.Present; Status = "$($d.Status)"; Class = "$($d.Class)"
      Problem = (Get-DevProblemCode $d.InstanceId); Version = (Get-Prop $d.InstanceId 'DEVPKEY_Device_DriverVersion')
    }
  })
}
# 组件 <名> 能否不装。能时返回 Get-ComponentSameVerdict 的结果（Same 为真），沿用旧版本的记进 $KeptComponents；
# 不能时返回 $null。步骤里写一行 content <名>: …，说明比较的结果或照装的原因；不装时行末另写判定所依据的
# 设备状态（Get-ComponentDeviceState 的 Why），-CompareWith 不读设备时写明没有读。
# $Device 是 Get-ComponentDeviceState 的结果；给 -InstancePattern 时按它取设备。-CompareWith 时不看设备。
# -RankedVersion：只按排名安装的组件给本包 INF 的版本，规则见 Get-RankedKeepVerdict；不装时那一行在设备状态之后写出两个版本。
function Test-ComponentSame([string]$Name, $Device = $null, [string]$InstancePattern = '', [string]$RankedVersion = '') {
  $ref = $null
  $refOnly = $false
  if ($CompareWith) {
    # 预演：不看设备，也不读板上的包目录。给 .json 时依据只有其中的实装状态记录，只按排名安装的组件因此还要比较本包 INF 的版本
    # 与记录的 installed_version（板上该版本的包目录在场时，真装按内容判，结果可能是 same）；给 build-info.txt 时只与那一份
    # 参照包的组件表比较，相当于设备在用版本的包目录在场，只按排名安装的组件同样按内容判
    $Device = $null
    if (-not $CompareState) { $ref = Get-ComponentReference ''; $refOnly = $true }
  } else {
    if (-not $Device -and $InstancePattern) { $Device = Get-ComponentDeviceState (Get-DeviceSnaps $InstancePattern) }
    if (-not $Device) { $Device = [pscustomobject]@{ Ok = $false; Version = ''; Why = 'device state not read' } }
    if ($Device.Ok) { $ref = Get-ComponentReference $Device.Version }
  }
  $stateSrc = if ($CompareWith) { $CompareWith } else { $StateLabel }
  $v = Get-ComponentDecision -PkgTable $PkgComponents -Name $Name -Device $Device -State $(if ($CompareWith) { $CompareState } else { $InstalledState }) `
    -StateSource $stateSrc -RefTable $(if ($ref) { $ref.Table } else { $null }) -RefSource $(if ($ref) { $ref.Source } else { 'the device' }) -Force ([bool]$Force) -RefOnly:$refOnly -RankedVersion $RankedVersion
  if (-not $v.Same) { Say "  content ${Name}: to install ($($v.Why))"; return $null }
  $rankedNote = if ($v.PSObject.Properties['RankedWhy']) { "; $($v.RankedWhy)" } else { '' }
  Say "  content ${Name}: $($v.Row): not installed ($(if ($Device) { "devices: $($Device.Why)" } else { 'devices not read: -CompareWith' })$rankedNote)"
  if ($v.Kept) { $KeptComponents.Add("$Name $($v.KeptVersion)") }
  return $v
}
# 记下组件 $Name 的结果并立即写盘（-DryRun 不写）。KMD 连同随它装的细分行一起记，记录里本包没有的细分行删掉：
# 那是旧包留下的，留着会让以后每次都因"本包缺这一行"照装 KMD。installing 时保留上一条记录的 installed_version：
# 旧驱动可能仍在设备上，回收旧包时要保护它。记不下来时只警告、不中断安装：下次运行对没有记录的组件照装。
function Set-ComponentRecord([string]$Name, [string]$State, [string]$InstalledVersion = '', [string]$Row = '') {
  if ($DryRun) { return }
  try {
    $comps = $script:InstalledState['components']
    $pkgRows = if ($PkgComponents) { $PkgComponents.Components } else { [ordered]@{} }
    $names = @($Name)
    if ($Name -eq 'kmd') {
      $carried = @(Get-KmdCarriedRows @($pkgRows.Keys))
      $names += $carried
      foreach ($k in @(Get-KmdCarriedRows @($comps.Keys))) { if ($k -cnotin $carried) { $comps.Remove($k) } }
    }
    foreach ($n in $names) {
      $old = Get-StateEntry $script:InstalledState $n
      $ver = if ($State -eq 'installing') { if ($old) { "$($old['installed_version'])" } else { '' } } else { $InstalledVersion }
      $e = [ordered]@{ state = $State; id = $(if ($pkgRows.Contains($n)) { "$($pkgRows[$n])" } else { '' }); package = $PkgVersion }
      if ($ver) { $e['installed_version'] = $ver }
      $e['time'] = (Get-Date).ToString('o')
      if ($Row) { $e['row'] = $Row }
      $comps[$n] = $e
    }
  } catch { Say "  WARNING: ${Name} not recorded as $State in ${StatePath} ($($_.Exception.Message)); the next run installs it again"; return }
  Save-StateFile
}
# 记下这次运行的状态（in-progress、ok、reboot-pending、failed）
#   -ReadComponents 不写实装状态；-RecordUnchanged 只经自己的一步写（见那一段），中途抛错时异常收尾的 Set-RunRecord 'failed'
#   不能把上一次装包的记录记为 failed
function Set-RunRecord([string]$State) {
  if ($DryRun -or $ReadComponents -or $RecordUnchanged -or $null -eq $script:InstalledState) { return }
  $r = $script:InstalledState['run']
  if ($State -eq 'in-progress') { $r.Clear(); $r['package'] = $PkgVersion; $r['dir'] = $dir; $r['started'] = (Get-Date).ToString('o') }
  $r['state'] = $State
  $r['finished'] = if ($State -eq 'in-progress') { '' } else { (Get-Date).ToString('o') }
  Save-StateFile
}
function Save-StateFile {
  try {
    # 读不出的旧文件先改名留作排查，再写新的一份
    if ($script:StateUnreadable -and (Test-Path -LiteralPath $StatePath)) { Move-Item -LiteralPath $StatePath "$StatePath.bad-$ts" -Force; $script:StateUnreadable = '' }
    Save-InstalledState $StatePath $script:InstalledState
  } catch { Say "  WARNING: could not write ${StatePath} ($($_.Exception.Message)); the next run installs every component it has no record for" }
}
# 零安装的记录（-RecordUnchanged）。$Plan 是 Get-ComponentInstallPlan 的结论：全部未变（Install 为空）时把 $State 的 run 换成
# 本包（package、dir、state ok，started 与 finished 同一时刻）写到 $StatePath，组件的记录不动；有要装的组件或写不成时不写，
# 上一条记录原样留着（写不成时内存里也换回去）。返回 @{ Ok; Text }，Text 是 "RECORD: " 之后的原文。
function Write-UnchangedRecord {
  param([Collections.IDictionary]$State, $Plan, [string]$PkgVersion, [string]$Dir, [string]$StatePath)
  $prev = $State['run']
  $prevText = if ($prev -and "$($prev['package'])") { "package $($prev['package'])$(if ("$($prev['state'])") { " ($($prev['state']))" })" } else { 'no package' }
  $inst = @($Plan.Install)
  if ($inst.Count) {
    $why = @($inst | ForEach-Object { "${_}: $($Plan.Why[$_])" }) -join '; '
    return [pscustomobject]@{ Ok = $false; Text = "not recorded: component(s) $($inst -join ', ') would be installed ($why); the last install stays $prevText" }
  }
  $now = (Get-Date).ToString('o')
  $State['run'] = [ordered]@{ package = $PkgVersion; dir = $Dir; started = $now; state = 'ok'; finished = $now }
  try { Save-InstalledState $StatePath $State }
  catch {
    $State['run'] = $prev
    return [pscustomobject]@{ Ok = $false; Text = "not recorded: could not write $StatePath ($($_.Exception.Message)); the last install stays $prevText" }
  }
  [pscustomobject]@{ Ok = $true; Text = "package $PkgVersion ($Dir) recorded as the last install (was $prevText): every component unchanged ($(@($Plan.Unchanged) -join ','))" }
}
# 第 3 步"同一个包已在运行"能否整步跳过 KMD（纯函数）。$KmdNow 是 Get-Current 的结果（版本、类、状态与驱动库文件），
# $UmdOk 是 UMD 与 OpenCL 注册是否都正确，$Entry 是实装状态里 kmd 的记录。版本与文件对上不说明 install-gpu.ps1 的其余步骤做完了
# （装到一半蓝屏时设备可能已换上新驱动），所以另要记录写明本包版本的 KMD 已装完（installed 或 skipped）；
# 没有记录、记为 installing 或记的是别的版本时不跳过，交给按组件的判断（同样会照装）。返回 @{ Skip; Why }。
function Get-KmdRunSkip($KmdNow, [bool]$UmdOk, [AllowNull()]$Entry, [string]$KmdVersion, [bool]$Force, [string]$StateSource) {
  $why = if ($Force) { '-Force' }
    elseif (-not $KmdNow -or -not $KmdNow.Same) { "the device is not on this package ($(if ($KmdNow) { $KmdNow.Why } else { 'not read' }))" }
    elseif (-not $UmdOk) { 'the UMD or OpenCL registration is not right' }
    elseif (-not $Entry) { "no KMD record in $StateSource" }
    elseif ("$($Entry['state'])" -eq 'installing') { "$StateSource says package $($Entry['package']) started installing kmd and recorded no end (the run was interrupted)" }
    elseif ("$($Entry['state'])" -notin 'installed', 'skipped') { "the KMD record in $StateSource has state '$($Entry['state'])' (want installed or skipped)" }
    elseif ("$($Entry['installed_version'])" -ne $KmdVersion) { "the KMD record in $StateSource is for version '$($Entry['installed_version'])', this package is $KmdVersion" }
    else { '' }
  if ($why) { return [pscustomobject]@{ Skip = $false; Why = $why } }
  return [pscustomobject]@{ Skip = $true; Why = "the device runs $KmdVersion with the package files and $StateSource records it $($Entry['state'])" }
}
# GPU 设备能否作为 KMD 沿用的依据：Display 类、OK、问题码 0，且 UMD 注册正确（Test-UmdReg 读驱动库，要管理员）
function Get-KmdDeviceState {
  $s = Get-ComponentDeviceState (Get-DeviceSnaps $GpuId) 'Display'
  if (-not $s.Ok) { return $s }
  if (-not $admin) { return [pscustomobject]@{ Ok = $false; Version = ''; Why = 'the UMD registration is not readable without admin (dry run)' } }
  $u = Test-UmdReg
  if (-not $u.Ok) { return [pscustomobject]@{ Ok = $false; Version = ''; Why = "UMD registration: $($u.Why)" } }
  $c = Test-OpenClReg
  if (-not $c.Ok) { return [pscustomobject]@{ Ok = $false; Version = ''; Why = "OpenCL registration: $($c.Why)" } }
  return [pscustomobject]@{ Ok = $true; Version = $s.Version; Why = "$($s.Why); UMD and OpenCL registration match the package" }
}
# 虚拟显示器能否沿用：组件设备在场，没有旧根设备（迁移由 install-idd.ps1 做），问题码 0 或 22。$Present 是在场的 RK3588IDD 节点
function Get-VmonDeviceState($Present) {
  $old = @(@($Present) | Where-Object { $_ -and -not (Test-IddComponent $_) })
  if ($old.Count) { return [pscustomobject]@{ Ok = $false; Version = ''; Why = "older root device present ($($old[0].InstanceId)): install-idd.ps1 migrates it" } }
  $comp = @(@($Present) | Where-Object { $_ -and (Test-IddComponent $_) })
  return Get-ComponentDeviceState @(foreach ($d in $comp) { Get-DeviceSnaps $d.InstanceId })
}
# -Only 里没有 kmd 时，跳过第 1b 步（日志目录的 ACL 与两个开关）之前再核一次 KMD 确实不装：读回之后设备或实装状态可能
# 已被别人改过，真装 KMD 时 ACL 不能跳过（内核日志里有内核地址）。返回 $true 表示 KMD 不装（按内容标识判 same）。
# 只做判断，不写状态、不改日志；与第 3 步用同一组函数与输入。
function Test-KmdSameNow {
  $dev = Get-KmdDeviceState
  $ref = if ($dev.Ok) { Get-ComponentReference $dev.Version } else { $null }
  $v = Get-ComponentDecision -PkgTable $PkgComponents -Name 'kmd' -Device $dev -State $(if ($CompareWith) { $CompareState } else { $InstalledState }) `
    -StateSource $(if ($CompareWith) { $CompareWith } else { $StateLabel }) -RefTable $(if ($ref) { $ref.Table } else { $null }) `
    -RefSource $(if ($ref) { $ref.Source } else { 'the device' }) -Force ([bool]$Force) -RefOnly:([bool]$CompareWith)
  return [bool]($v -and $v.Same)
}
# 设备在用旧版本时，汇总的结果块之后另写一行，列出沿用旧版本的组件（不缩进，不会被当成某个组件的结果行）
function Write-KeptComponents { if ($KeptComponents.Count) { Say "same content, previous version kept: $($KeptComponents -join ', ')" } }
# 采集、输入音频与补丁版社区驱动共用安装与核对流程。
# Install-DriverPackage 临时信任证书并安装驱动包。rk3xi2c 由 PnP 按排名选择驱动。
function Install-ResidentDriverStep {
  param(
    [string]$StepKey,
    [string]$Label,
    [string]$RelInf,
    [string]$InstancePattern,
    [string]$HardwareId,
    [string]$MissingNote,
    [string]$DryAbsentNote = '',
    [switch]$CreateHrxLogDir,
    [switch]$MultiInstance,
    [switch]$RankedOnly
  )
  $infPath = Join-Path $dir $RelInf
  if ($Trusted -and $OnlySet.Count -and ($StepKey.ToLowerInvariant() -notin $OnlySet)) {
    Say "  skipped (-Only $($OnlySet -join ',') -Trusted): $StepKey is not in the target component list"
    $results[$StepKey] = "skipped (-Only $($OnlySet -join ',') -Trusted)"
    return
  }
  if (-not (Test-Path -LiteralPath $infPath)) {
    Say "  not in the package (no $(Split-Path -Parent $RelInf)\): $MissingNote"
    $results[$StepKey] = 'not in the package'
    return
  }
  $wantVer = Get-InfVersion $infPath
  # 实装状态的记录经 Set-ComponentRecord 写。tools\test\test-tools.ps1 的整步演练只取出本函数与几个依赖、没有它，
  # 那里不记；本脚本里它总在（定义在本函数之前）。
  $canRecord = [bool](Get-Command Set-ComponentRecord -CommandType Function -ErrorAction SilentlyContinue)
  # 内容标识与设备在用的包相同：不装（-DryRun 同样按它预演）。只按排名安装时，设备在用版本的包目录不在、依据只有记录的，
  # 另要本包 INF 的版本不高于设备在用的版本（Get-RankedKeepVerdict）
  $same = Test-ComponentSame $StepKey -InstancePattern $InstancePattern -RankedVersion $(if ($RankedOnly) { $wantVer } else { '' })
  if ($same) { $results[$StepKey] = $same.Row; if ($canRecord) { Set-ComponentRecord $StepKey $(if ($same.Kept) { 'same' } else { 'skipped' }) $same.KeptVersion $same.Row }; return }
  if ($DryRun) {
    if ($RankedOnly) {
      Say "  would: pnputil.exe /add-driver $infPath /install (driver $wantVer, devices $InstancePattern)"
      Say "  would then: verify on present $InstancePattern that every device uses version $wantVer with the published oemNN.inf (installed), or a newer version (kept: a ranked install does not replace a newer driver)"
    } else {
      $abs = if ($DryAbsentNote) { "; $DryAbsentNote" } else { '' }
      Say "  would: Install-DriverPackage $infPath (pnputil /add-driver /install; if $InstancePattern still uses another package or version, bind $HardwareId by force via UpdateDriverForPlugAndPlayDevicesW; expected version $wantVer$abs)"
      Say "  would then: verify DEVPKEY_Device_DriverVersion == $wantVer and DEVPKEY_Device_DriverInfPath == published oemNN.inf on present $InstancePattern"
    }
    $results[$StepKey] = "would install $wantVer"
    return
  }
  if ($CreateHrxLogDir) {
    # 采集与输入音频驱动不在内核创建目录，日志统一写入此处。
    New-Item -ItemType Directory -Force 'C:\rock5t\hdmirx\logs' | Out-Null
  }
  $loadedLib = Get-Variable -Name GpuDriverLibPath -Scope Script -ValueOnly -ErrorAction SilentlyContinue
  if (-not $loadedLib) {
    $script:GpuDriverLibPath = Import-GpuDriverLib -CandidatePaths @((Join-Path $PSScriptRoot 'install-gpu.ps1'), (Join-Path $dir 'install-gpu.ps1')) -RequireRankedOnly:$RankedOnly
  }
  $infLeaf = Split-Path -Leaf $infPath
  $cerPath = Join-Path $dir 'rock5t-driver-test.cer'
  $installArgs = @{
    inf = $infPath; cerPath = $cerPath; InfLike = "*\$infLeaf"
    TargetInstanceId = $InstancePattern; TargetHardwareId = $HardwareId; PreserveExistingCert = $true
  }
  # 旧包的辅助函数可以继续安装原有组件。
  if ($RankedOnly) { $installArgs.RankedOnly = $true }
  if ($canRecord) { Set-ComponentRecord $StepKey 'installing' }
  $pkgRes = Install-DriverPackage @installArgs
  $storeInf = "$($pkgRes.Pkg.Driver)"
  $rawDevs = @(Get-PnpDevice -InstanceId $InstancePattern -ErrorAction SilentlyContinue)
  $snaps = @(foreach ($d in $rawDevs) {
    [pscustomobject]@{
      InstanceId = $d.InstanceId
      Present    = $d.Present
      Status     = "$($d.Status)"
      Class      = "$($d.Class)"
      Problem    = (Get-DevProblemCode $d.InstanceId)
      Version    = (Get-Prop $d.InstanceId 'DEVPKEY_Device_DriverVersion')
      Inf        = (Get-Prop $d.InstanceId 'DEVPKEY_Device_DriverInfPath')
    }
  })
  $verdict = Get-ResidentDriverVerdict -Devices $snaps -WantVersion $wantVer -WantInf $storeInf -MultiInstance:$MultiInstance -RebootAsked:$pkgRes.Reboot -RankedOnly:$RankedOnly
  Say "  ${InstancePattern}: $($verdict.Detail)"
  $results[$StepKey] = $verdict.Row
  # 重启原因以核对结论为准，写在判定之后：有待重启的切换时记。全部在场实例都已按排名保留更高版本的驱动时
  # （RebootPending 为假）不记，即使安装助手返回了 3010，因为这一步没有要完成的切换，记了会与汇总行和退出码矛盾。
  # 设备不在场（仅进驱动库）时没有设备可核对，照安装助手的答复记。
  if ($verdict.RebootPending -or ($verdict.StoreOnly -and $pkgRes.Reboot)) {
    Set-Reboot "$StepKey driver install asked for a reboot (3010)"
  }
  if (-not $verdict.Ok) {
    throw "$Label driver install failed ($($verdict.Why))"
  }
  # 记设备实际在用的版本（规则见 Get-RecordVersion）：按排名保留了更高版本时记那个版本，下次运行记录与设备相符
  if ($canRecord) { Set-ComponentRecord $StepKey 'installed' (Get-RecordVersion $snaps $wantVer -RankedOnly:$RankedOnly) $verdict.Row }
}
# 附属驱动装完写进实装状态的 installed_version（纯函数）。入参是装后读到的设备快照（同 Get-ResidentDriverVerdict）。
# 只按排名安装（-RankedOnly）、全部在场实例都保留了比包内版本高的同一个版本时，返回该版本：那是设备实际在用的版本，
# 记包内版本会让下次运行判"记录过时"，每次都重装。其余情况返回包内版本：已换上本包的设备就在用它；待重启的设备
# 重启后才换上它，记装前的旧版本反而会在重启后判记录过时；各实例版本不一时下次运行本来就照装。
# 保留更高版本时记录里的内容标识仍是本包的，不是设备上那一份驱动的：该版本的包目录在场时另与其中的标识核对，不在时下一个包的
# INF 版本更高就照装，见 Get-RankedKeepVerdict。
function Get-RecordVersion([AllowNull()][object[]]$Devices, [string]$WantVersion, [switch]$RankedOnly) {
  if (-not $RankedOnly) { return $WantVersion }
  $vers = @(foreach ($d in @($Devices)) {
    if ($null -eq $d) { continue }
    $pf = $d.PSObject.Properties['Present']; $pb = $d.PSObject.Properties['Problem']; $pv = $d.PSObject.Properties['Version']
    if (($pf -and "$($pf.Value)" -ieq 'False') -or ($pb -and "$($pb.Value)" -in '45', 'CM_PROB_PHANTOM')) { continue }
    if ($pv) { "$($pv.Value)" } else { '' }
  })
  $uniq = @($vers | Select-Object -Unique)
  if ($uniq.Count -eq 1 -and (Compare-DriverVersion $uniq[0] $WantVersion) -eq 1) { return $uniq[0] }
  return $WantVersion
}
$results = [ordered]@{}
# 每项有一行，没走到的写 not reached。hotupdate 行记录是否需要重启及原因。
$Order = 'kmd', 'acpi', 'umd', 'displays', 'vmon', 'hdmirx', 'hdmirxaud', 'pl330dma', 'rk3xi2c', 'hotupdate', 'umd-logs'
$step = ''
function Write-Results { foreach ($k in $Order) { Say ("  {0,-9} {1}" -f $k, $(if ($results.Contains($k)) { $results[$k] } else { 'not reached' })) }; Write-KeptComponents }
$PkgComponents = Read-ComponentTable $(if (Test-Path -LiteralPath $PkgInfoPath -PathType Leaf) { @([IO.File]::ReadAllLines($PkgInfoPath)) } else { @() })
# -CompareWith 给 .json：按其中的实装状态记录预演。读不出时拒绝，预演的结论要以它为依据。
if ($CompareWith -like '*.json') {
  $cs = Read-InstalledState ([IO.File]::ReadAllText($CompareWith))
  if (-not $cs.Ok) { Say "ERROR: -CompareWith ${CompareWith}: not a usable installed-state.json ($($cs.Why))."; exit 1 }
  $CompareState = $cs.Data
}
$reboot = $false
# 要重启系统的原因（结果行 hotupdate 用）与这次设备有没有被重启。
$RebootWhys = [Collections.Generic.List[string]]::new()
$huNote = ''
# catch 里要用（第 2 步才读到，之前抛错时保持空值；StrictMode 3 下不能引用未赋值的变量）。
$postWas = ''
# 第 3 步或第 6 步已经动过旧显示设备时，catch 里再把它们停一次；驱动装失败时不动，旧路径原样保留。
$displaysTouched = $false
# 只有 GPU 驱动已在本包上核对通过（同包跳过，或装完重启设备核对 OK）才允许换 ACPI 表。
$kmdVerified = $false
# 已隔离加载的驱动安装辅助库路径；预先在步骤 3 前载入，避免回退旧包时旧脚本覆盖工具目录导致后续步骤读到无守卫旧文件。
$script:GpuDriverLibPath = ''

Say "install-resident $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz') on $([Environment]::MachineName), package $dir, -Display $Display$(if ($DryRun) { ' (DRY RUN: nothing is changed)' })$(if ($Trusted) { ' (-Trusted: fast overlay install)' })$(if ($OnlySet.Count) { " (-Only $($OnlySet -join ','))" })$(if ($Force) { ' (-Force: the GPU driver, the virtual monitor and the four companion drivers are installed whatever their version or content; the ACPI table is still compared by its file hash)' })$(if ($CompareWith) { " (-CompareWith ${CompareWith}: content ids compared with this file, devices not read)" })$(if ($NoAudioNodes) { ' (-NoAudioNodes: install ACPITABL-no-audio.DAT)' })$(if ($RecordUnchanged) { ' (-RecordUnchanged: nothing is installed; this package is recorded as the last install when every component is unchanged)' })"
try {
  # ---- 1. 核包 ----
  Say-Step '=== 1. verify the package'
  # tools\board\sync-pkg.ps1 留下的不完整目录先拒，原因写明怎么补全（不等到缺哪个文件才报）：
  #   PARTIAL-SYNC.txt：-Mode probes 或 icd 新建的目录只有选中的文件；-Mode package 补全时最后才删它，补全中途断开也还在；
  #   没有 SHA256SUMS：补全或替换时 SHA256SUMS 最后放，中途断开的目录可能缺它，整包核对无从做起。
  $partialNote = Join-Path $dir 'PARTIAL-SYNC.txt'
  if (Test-Path -LiteralPath $partialNote -PathType Leaf) {
    $first = "$(@([IO.File]::ReadAllLines($partialNote)) | Where-Object { "$_".Trim() } | Select-Object -First 1)".Trim()
    throw "PARTIAL-SYNC.txt in $dir ('$first'): this directory holds only part of the package (tools\board\sync-pkg.ps1 -Mode probes or icd, or a -Mode package sync that did not finish); sync it with -Mode package, then run this again"
  }
  if (-not (Test-Path -LiteralPath (Join-Path $dir 'SHA256SUMS') -PathType Leaf)) {
    throw "no SHA256SUMS in ${dir}: the package cannot be verified (tools\board\sync-pkg.ps1 puts SHA256SUMS last, so a sync cut off midway leaves it out); sync it with -Mode package, then run this again"
  }
  # 子目录的安装脚本按子目录自己的 SHA256SUMS 核包（包根的 SHA256SUMS 不登记这两份）。缺了要到装那个组件时才失败，
  # 前面的组件已经装上；这里先查，缺哪份写哪份。包带 idd\ 时查 idd\ 的；vulkan\ 给 -NoVulkan 时不装，不查。
  $ownSums = [ordered]@{}
  if ($vmonInPkg) { $ownSums['idd\SHA256SUMS'] = 'idd\install-idd.ps1 checks the virtual monitor files against it' }
  if (-not $NoVulkan -and (Test-Path -LiteralPath (Join-Path $dir 'vulkan\install-vulkan.ps1'))) { $ownSums['vulkan\SHA256SUMS'] = 'vulkan\install-vulkan.ps1 checks the Vulkan ICD files against it' }
  $ownMissing = @($ownSums.Keys | Where-Object { -not (Test-Path -LiteralPath (Join-Path $dir $_) -PathType Leaf) })
  if ($ownMissing.Count) {
    throw "subdirectory SHA256SUMS missing in ${dir}: $(@($ownMissing | ForEach-Object { "$_ ($($ownSums[$_]))" }) -join '; '); the install would stop when it reaches that component (a sync-pkg.ps1 that does not send the subdirectory SHA256SUMS leaves them out); sync it with -Mode package, then run this again"
  }
  foreach ($n in @('install-gpu.ps1', 'resident-recover.ps1', 'wddm\rk3588gpu.inf', 'wddm\rk_umd_deny.txt', $ssdtName) + @($UmdFiles | ForEach-Object { "wddm\$_" })) {
    if (-not (Test-Path -LiteralPath (Join-Path $dir $n))) { throw "$n missing in $dir (package from tools\build.ps1: wddm\, the UMD and $ssdtName; no disp\ or idd\ is needed)" }
  }
  Say ("  UMD files: {0} ({1})" -f ($UmdFiles -join ', '), $UmdKindText)
  $kmdVer = Get-InfVersion (Join-Path $dir 'wddm\rk3588gpu.inf')
  # 整包核过（下面的 -VerifyOnly 通过）之后，第 3、4 步调 install-gpu.ps1 时给 -PackageVerified：它只再核要装的那几个文件
  $pkgVerified = $false
  if ($ReadComponents) {
    # 只读：一次读回不核包（哈希一遍 ~150 个文件要好几秒），也不改任何东西；装包件的完整性由真正的安装那一次核
    Say '  not verified: -ReadComponents only reads the board (no file is checked, nothing is changed)'
  } else {
    $stampCheck = Test-PackageVerifiedStamp -PackageDir $dir -Force:([bool]$Force) -NoVulkan:([bool]$NoVulkan) -Trusted:([bool]$Trusted)
    if ($stampCheck.Valid) {
      # 已核戳与 SHA256SUMS（及子目录清单）哈希一致：跳过全包 ~150 个文件的重复哈希；第 3、4 步仍带 -PackageVerified 核本次要装的文件
      Say "  verified stamp valid ($($stampCheck.Summary)): skipped full install-gpu.ps1 -VerifyOnly"
      $pkgVerified = $true
    } else {
      if ($stampCheck.Why) { Say "  verified stamp not used ($($stampCheck.Why)): running install-gpu.ps1 -VerifyOnly" }
      # -DriverOnly：常驻入口不碰 ACPITABL.DAT（第 2 步只比对）；vulkan\ 照 install-gpu 的口径一起核（-NoVulkan 透传）
      $va = @('-VerifyOnly', '-Variant', 'wddm', '-PackageDir', $dir, '-DriverOnly')
      if ($NoVulkan) { $va += '-NoVulkan' }
      $r = Invoke-Script (Join-Path $dir 'install-gpu.ps1') $va
      if ($r.Code -ne 0) { throw "install-gpu.ps1 -VerifyOnly failed (exit $($r.Code))" }
      $pkgVerified = $true
      if (-not $DryRun) {
        try { [void](Write-PackageVerifiedStamp -PackageDir $dir -Source 'verify-only' -NoVulkan:([bool]$NoVulkan)) }
        catch { Say "  WARNING: could not write verified stamp ($($_.Exception.Message))" }
      }
    }
  }
  Say "  package version: KMD (wddm) $kmdVer"
  Say "  content ids: $(if ($PkgComponents.Components.Count) { @($PkgComponents.Components.Keys | ForEach-Object { "$_ $($PkgComponents.Components[$_])" }) -join ', ' } else { 'none in build-info.txt (every component is installed)' })"
  # 实装状态里写的包版本：build-info.txt 的 version 行；没有组件表的旧包用 KMD 的 INF 版本
  $PkgVersion = if ($PkgComponents.Version) { $PkgComponents.Version } else { $kmdVer }
  if (-not $CompareWith -and (Test-Path -LiteralPath $StatePath -PathType Leaf)) {
    $st = try { Read-InstalledState ([IO.File]::ReadAllText($StatePath)) } catch { [pscustomobject]@{ Ok = $false; Data = $null; Why = $_.Exception.Message } }
    if ($st.Ok) { $InstalledState = $st.Data } else { $StateUnreadable = $st.Why }
  }
  # 没有可用的实装状态时，没有一个组件能证明已装好：各组件照装（宁可多装一次，不把旧驱动留在设备上）
  if ($CompareWith) { Say "  installed state ${StatePath}: not read (-CompareWith decides)" }
  elseif ($StateUnreadable) {
    $StateLabel = 'installed-state.json (not usable before this run)'
    Say "  installed state ${StatePath}: not usable ($StateUnreadable): no component is skipped by its content this run$(if (-not $DryRun) { "; renamed to .bad-$ts before the new record is written" })"
  } elseif ($InstalledState) {
    $lr = $InstalledState['run']
    Say "  installed state ${StatePath}: $(@($InstalledState['components'].Keys).Count) component(s) recorded; last run: package $($lr['package']), $(if ($lr['state']) { $lr['state'] } else { 'no state' })$(if ($lr['state'] -eq 'in-progress') { ' (it did not finish: components recorded as installing are installed again)' })"
  } else {
    $StateLabel = 'installed-state.json (none before this run)'
    Say "  installed state ${StatePath}: none yet: no component is skipped by its content this run (written as each component finishes)"
  }
  if (-not $InstalledState) { $InstalledState = New-InstalledState }
  if ($CompareState) { Say "  -CompareWith ${CompareWith}: $(@($CompareState['components'].Keys).Count) component record(s) compared instead of the devices" }
  if ($ReadComponents -or $RecordUnchanged) {
    # ---- 一次读回（只读）：全部组件的版本与内容标识一回取齐，crit-install.sh 据此决定装不装、装哪些 ----
    #      -RecordUnchanged 用同一套比较，之后只写一条装包记录（见本段末）
    Say '=== components: one readback (installed state, device versions, the package each device runs)'
    $knownNames = @('kmd', 'acpi', 'vmon', 'hdmirx', 'hdmirxaud', 'pl330dma', 'rk3xi2c')
    $readWhy = ''
    if (-not $PkgComponents.Components.Count) {
      $readWhy = 'build-info.txt has no component lines: every component is installed again'
    } else {
      # 读回不能比较的组件行（tool 表新增的组件）：按全部安装，不漏装
      $comparable = @('kmd', 'acpi', 'vmon', 'hdmirx', 'hdmirxaud', 'pl330dma', 'rk3xi2c',
        'umd-d3d', 'umd-d3d12', 'umd-vk-gl', 'umd-cl', 'hmft', 'mjmft', 'probes', 'usbc', 'regpeek')
      $unknown = @($PkgComponents.Components.Keys | Where-Object { $_ -notin $comparable })
      if ($unknown.Count) { $readWhy = "component(s) $($unknown -join ', ') in build-info.txt are not compared by this readback" }
    }
    $decisions = [ordered]@{}
    if ($readWhy) {
      Say "  not compared: $readWhy; every component is installed (a component left unchanged by mistake would be judged on the old driver)"
    } else {
      $present = @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { ($_.InstanceId -match $IddRe -or (Test-IddComponent $_)) -and $_.Present })
      $devs = [ordered]@{
        kmd = Get-KmdDeviceState
        vmon = Get-VmonDeviceState $present
        hdmirx = Get-ComponentDeviceState (Get-DeviceSnaps $HrxId)
        hdmirxaud = Get-ComponentDeviceState (Get-DeviceSnaps $AudId)
        pl330dma = Get-ComponentDeviceState (Get-DeviceSnaps $Pl330Id)
        rk3xi2c = Get-ComponentDeviceState (Get-DeviceSnaps $RkI2cId)
      }
      # ACPI 表按文件哈希（与第 4 步同一判法）：有一边不在时不能判为相同
      $acpiNow = Join-Path $env:windir 'System32\ACPITABL.DAT'
      $acpiPkg = Join-Path $dir $ssdtName
      $acpiSame = [bool]((Test-Path -LiteralPath $acpiNow -PathType Leaf) -and (Test-Path -LiteralPath $acpiPkg -PathType Leaf) -and
        ((Get-FileHash -LiteralPath $acpiNow).Hash -eq (Get-FileHash -LiteralPath $acpiPkg).Hash))
      $acpiWhy = if ($acpiSame) { '' } elseif (-not (Test-Path -LiteralPath $acpiNow)) { "no ${acpiNow}: the GPU device needs the table" } else { 'System32\ACPITABL.DAT is not the package table' }
      $decisions['acpi'] = [pscustomobject]@{ Same = $acpiSame; Kept = $false; Row = $(if ($acpiSame) { 'same (already the package table)' } else { '' }); Why = $acpiWhy; KeptVersion = '' }
      foreach ($cn in 'kmd', 'vmon', 'hdmirx', 'hdmirxaud', 'pl330dma', 'rk3xi2c') {
        $dv = $devs[$cn]
        $ref = if ($dv.Ok) { Get-ComponentReference $dv.Version } else { $null }
        $ranked = ''
        if ($cn -eq 'rk3xi2c') {
          $infRk = Join-Path $dir 'rk3xi2c\rk3xi2c.inf'
          if (Test-Path -LiteralPath $infRk -PathType Leaf) { $ranked = Get-InfVersion $infRk }
        }
        $decisions[$cn] = Get-ComponentDecision -PkgTable $PkgComponents -Name $cn -Device $dv -State $InstalledState -StateSource $StateLabel `
          -RefTable $(if ($ref) { $ref.Table } else { $null }) -RefSource $(if ($ref) { $ref.Source } else { 'the device' }) -Force ([bool]$Force) -RankedVersion $ranked
      }
    }
    $plan = Get-ComponentInstallPlan -PkgTable $PkgComponents -Names $knownNames -Decisions $decisions -ReadWhy $readWhy
    foreach ($cn in $knownNames) {
      $id = if ($PkgComponents.Components.Contains($cn)) { "$($PkgComponents.Components[$cn])" } else { '' }
      if ($plan.Why.Contains($cn)) { Say "COMPONENT $cn install $(if ($id) { $id } else { '-' }) - $($plan.Why[$cn])" }
      elseif ($plan.NotInPackage -contains $cn) { Say "COMPONENT $cn not-in-package - -" }
      else {
        $ver = if ($decisions.Contains($cn) -and "$($decisions[$cn].KeptVersion)") { "$($decisions[$cn].KeptVersion)" } else { '-' }
        Say "COMPONENT $cn same $id $ver"
      }
    }
    Say ("PLAN install={0} unchanged={1}" -f ($plan.Install -join ','), ($plan.Unchanged -join ','))
    if ($RecordUnchanged) {
      # ---- 零安装的记录（Write-UnchangedRecord）：上面的比较全部未变才写，组件的记录不动；不写时上一条记录原样留着 ----
      $rec = Write-UnchangedRecord -State $InstalledState -Plan $plan -PkgVersion $PkgVersion -Dir $dir -StatePath $StatePath
      if ($logPath) { Say "log: $logPath" }
      Unlock-Run
      Say "RECORD: $($rec.Text)"
      if (-not $rec.Ok) { Say 'RESULT: FAILED (not recorded)'; exit 1 }
      Say 'RESULT: OK (recorded only)'
      exit 0
    }
    Say 'RESULT: OK (read only)'
    exit 0
  }
  Set-RunRecord 'in-progress'
  $rkI2cInPkg = Test-Path -LiteralPath (Join-Path $dir 'rk3xi2c\rk3xi2c.inf')
  if (-not $DryRun -and ($rkI2cInPkg -or (Test-Path -LiteralPath (Join-Path $dir 'hdmirx\rk3588hdmirx.inf')) -or
      (Test-Path -LiteralPath (Join-Path $dir 'hdmirxaud\rk3588hdmirxaud.inf')) -or
      (Test-Path -LiteralPath (Join-Path $dir 'pl330dma\pl330dma.inf')))) {
    # 在调用包内 install-gpu.ps1 修改磁盘工具目录之前预先校验并隔离加载辅助函数，
    # 确保回退旧包时即使旧版 install-gpu.ps1 覆盖了 <GpuRoot>\tools\install-gpu.ps1，后续附属驱动步骤仍使用内存中的新版函数。
    $script:GpuDriverLibPath = Import-GpuDriverLib -CandidatePaths @((Join-Path $PSScriptRoot 'install-gpu.ps1'), (Join-Path $dir 'install-gpu.ps1')) -RequireRankedOnly:$rkI2cInPkg
    Say "  driver helper library loaded: $script:GpuDriverLibPath"
  }

  # ---- 1b. 日志目录的表与两个驱动开关 ----
  # 三件都在第 3 步装驱动之前做：add-driver /install 自己就会把设备起一次，驱动在 DriverEntry 读 LiveLog、在
  # StartDevice 读 DiagPhysAccess，这时值还没有写就要等下一轮。
  #   1. <GpuRoot>\logs 的访问控制表只给 SYSTEM 与 Administrators：内核日志里有内核地址（0xE1x 的拒绝行写
  #      process %p），读它的都是管理员会话。与 install-gpu.ps1 共用同一份实现（点源它取函数）。
  #   2. Parameters\LiveLog = 1：发行缺省是 0（两份 INF 与驱动的缺省都是 0，装出来的机器不在 C:\ 下的固定路径
  #      写文件）。开发板的测试要读 <GpuRoot>\logs\rk3588gpu-kernel.log，这一步漏了那一轮就没有内核日志。
  #   3. Parameters\DiagPhysAccess = 1：发行缺省是 0（两份 INF 都不写这个值），为 0 时 Escape 0x811、0x812
  #      一律回 STATUS_ACCESS_DENIED。gpudiag 的 pmu、rphys、peek、vop2 与 tools\board\startfail.ps1 都经
  #      0x811 读寄存器，漏了这一步它们全部读不到。
  # 回退到没有这几个函数的旧包时写一行说没有做：那时日志目录与两个开关保持原样，不假装成功。
  # 目录里读不出访问控制的已损坏文件（winerror.h 的 ERROR_FILE_CORRUPT 1392、ERROR_DISK_CORRUPT 1393）每个写一行
  # WARN 后跳过，不挡后面的驱动安装：这样的文件谁都打不开，只能靠修盘处理。-DryRun 用 Get-GpuLogDirUnreadable 只读列出
  # 真装时会跳过的文件。
  Say-Step '=== 1b. log directory ACL and the driver switches (LiveLog, DiagPhysAccess)'
  $logDir = Join-Path $GpuRoot 'logs'
  # 本步装好并读回了表时，第 3、4 步调 install-gpu.ps1 给 -LogAclDone：同一个目录不再逐个文件换一遍表
  $logAclDone = $false
  if (-not $script:GpuDriverLibPath) {
    try {
      $script:GpuDriverLibPath = Import-GpuDriverLib -CandidatePaths @((Join-Path $PSScriptRoot 'install-gpu.ps1'), (Join-Path $dir 'install-gpu.ps1')) -RequireRankedOnly:$rkI2cInPkg
    } catch {
      Say "  driver helper library not loaded ($($_.Exception.Message)): the ACL and LiveLog steps below are skipped"
    }
  }
  $hasAclFn = [bool](Get-Command Set-GpuLogDirAcl -CommandType Function -ErrorAction SilentlyContinue)
  $hasLiveFn = [bool](Get-Command Set-GpuLiveLogOn -CommandType Function -ErrorAction SilentlyContinue)
  $hasPhysFn = [bool](Get-Command Set-GpuDiagPhysAccessOn -CommandType Function -ErrorAction SilentlyContinue)
  $trustedAclReady = $false
  if ($Trusted -and -not $RepairLogAcl -and (Test-Path -LiteralPath $logDir -PathType Container)) {
    try {
      $ldItem = Get-Item -LiteralPath $logDir -Force -ErrorAction Stop
      $gpuP = Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters' -ErrorAction SilentlyContinue
      if (-not ($ldItem.Attributes -band [IO.FileAttributes]::ReparsePoint) -and $gpuP -and
          "$($gpuP.LiveLog)" -eq '1' -and "$($gpuP.DiagPhysAccess)" -eq '1') {
        $trustedAclReady = $true
      }
    } catch { }
  }
  if ($DryRun) {
    Say "  would set the ACL of ${logDir}: owner S-1-5-32-544, SYSTEM and Administrators full control, inheritance off, a reparse point in the path refused"
    if (Get-Command Get-GpuLogDirUnreadable -CommandType Function -ErrorAction SilentlyContinue) {
      $unreadable = Get-GpuLogDirUnreadable $logDir
      foreach ($s in $unreadable.Skip) { Say "  would skip the unreadable log file $s" }
      if ($unreadable.Other.Count) {
        Say "  could not read the ACL of $($unreadable.Other.Count) other log file(s) in this session (the real run stops on one it cannot set): first $($unreadable.Other[0])"
      }
    }
    Say '  would write HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\LiveLog = 1 (REG_DWORD) before the driver is installed'
    Say '  would write HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\DiagPhysAccess = 1 (REG_DWORD) before the driver is installed'
  } elseif ($trustedAclReady) {
    Say "  trusted fast path: $logDir (non-reparse) and LiveLog=1, DiagPhysAccess=1 already in place; skipped ACL scan"
  } elseif ($OnlySet.Count -and ($OnlySet -notcontains 'kmd') -and (Test-KmdSameNow)) {
    # 日志目录的表与两个开关只作用于 KMD 写的内核日志：这一轮 KMD 不装（-Only 里没有它，再核一次确实判 same）时不做，
    # 省掉几千个文件的 Set-Acl。核出来要装时照下面走，不跳过。
    Say "  not done: -Only $($OnlySet -join ', ') and the KMD is unchanged (checked again): the log directory and the two switches belong to the KMD"
  } elseif (-not $hasAclFn -or -not $hasLiveFn -or -not $hasPhysFn) {
    $missing = @(@('Set-GpuLogDirAcl', 'Set-GpuLiveLogOn', 'Set-GpuDiagPhysAccessOn') | Where-Object { -not (Get-Command $_ -CommandType Function -ErrorAction SilentlyContinue) }) -join ' and '
    Say "  not done: the driver helper library ($script:GpuDriverLibPath) has no ${missing}: an old package, so ${logDir} keeps its ACL, the KMD keeps LiveLog = 0 and escapes 0x811 and 0x812 stay refused"
  } else {
    $aclCmd = Get-Command Set-GpuLogDirAcl -CommandType Function -ErrorAction SilentlyContinue
    $hasFastAcl = $aclCmd -and $aclCmd.Parameters.ContainsKey('SkipExistingIfOk')
    $logsAcl = if ($hasFastAcl -and -not $RepairLogAcl) { Set-GpuLogDirAcl $logDir -SkipExistingIfOk } else { Set-GpuLogDirAcl $logDir }
    # 取不到 Skipped 的是没有跳过规则的旧库：它遇到读不出的文件已经返回失败，这里没有可写的警告
    foreach ($s in @(if ($logsAcl.PSObject.Properties['Skipped']) { $logsAcl.Skipped })) { Say "  WARN: log directory ACL: $s" }
    Say "  log directory ACL: $($logsAcl.Text)"
    if (-not $logsAcl.Ok) { throw "log directory ACL: $($logsAcl.Text)" }
    $logAclDone = $true
    $liveLog = Set-GpuLiveLogOn 'rk3588gpu'
    Say "  kernel log switch: $($liveLog.Text)"
    if (-not $liveLog.Ok) { throw "kernel log switch: $($liveLog.Text)" }
    $physAccess = Set-GpuDiagPhysAccessOn 'rk3588gpu'
    Say "  diag phys access switch: $($physAccess.Text)"
    if (-not $physAccess.Ok) { throw "diag phys access switch: $($physAccess.Text)" }
  }

  # ---- 2. 现状 ----
  Say-Step '=== 2. current state'
  $gdItem = Get-Item -LiteralPath $GdKey -ErrorAction SilentlyContinue
  $postKind = $null; $postVal = $null
  if ($gdItem -and ($gdItem.GetValueNames() -contains $PostName)) { $postKind = "$($gdItem.GetValueKind($PostName))"; $postVal = $gdItem.GetValue($PostName) }
  Say "  ${PostName}: $(if ($null -eq $postKind) { 'absent' } else { "$postKind $postVal" })"
  # 装前的值。install-gpu 会写 1，失败时要写回 0（见 catch）。
  $postWas = if ($null -eq $postKind) { 'absent' } else { "$postVal" }
  $gpuPar = Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters' -ErrorAction SilentlyContinue
  Say "  Parameters\GpuDisplay: $(if ($gpuPar -and $gpuPar.PSObject.Properties['GpuDisplay']) { $gpuPar.GpuDisplay } else { 'unset (driver default 1)' })"
  $gpuDev = Get-PnpDevice -InstanceId $GpuId -ErrorAction SilentlyContinue
  $gpuClassBefore = if ($gpuDev) { "$($gpuDev.Class)" } else { $null }
  Say "  GPU ${GpuId}: $(if ($gpuDev) { "status $($gpuDev.Status), class $($gpuDev.Class), problem $(Get-DevProblemCode $GpuId), INF $(Get-Prop $GpuId 'DEVPKEY_Device_DriverInfPath'), version $(Get-Prop $GpuId 'DEVPKEY_Device_DriverVersion')" } else { 'absent' })"
  # 旧显示路径留下的对象：只报告，第 6 步才动它们。
  $dispDev0 = Get-PnpDevice -InstanceId $DispId -ErrorAction SilentlyContinue
  $dispStart0 = Get-ServiceStart 'rk3588disp'
  # 新 ACPI 表上 Get-PnpDevice 仍可能返回一条不在场记录（Present = False、问题码 45），它也算不存在。
  $dispState0 = if ($dispDev0) { Get-DisplayDeviceState $dispDev0.Present (Get-DevProblemCode $DispId) "$($dispDev0.Status)" $dispStart0 } else { $null }
  $dispPresent0 = [bool]($dispState0 -and $dispState0.State -ne 'absent')
  $dispNote0 = if ($dispPresent0) { "status $($dispDev0.Status), problem $(Get-DevProblemCode $DispId)" }
    elseif ($dispState0) { "absent (normal on the new ACPI table: no DSP0 / RKCP3006 node; $($dispState0.Text))" }
    else { 'absent (normal on the new ACPI table: no DSP0 / RKCP3006 node)' }
  Say "  old display path: rk3588disp service Start $(if ($null -ne $dispStart0) { $dispStart0 } else { 'absent' }); ${DispId} $dispNote0"
  $iddAll = @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match $IddRe })
  foreach ($d in $iddAll) {
    # 问题码读 ConfigManagerErrorCode（虚拟显示器停用又未连接时 DEVPKEY 为空）。
    $pc = Get-DevProblemCode $d.InstanceId
    Say ("  IDD  {0}: present {1}, status {2}, problem {3}, version {4}" -f $d.InstanceId, $d.Present, $d.Status,
      $(if ($null -ne $pc) { $pc } else { 'unreadable' }), (Get-Prop $d.InstanceId 'DEVPKEY_Device_DriverVersion'))
  }
  if (-not $iddAll.Count) { Say '  IDD: no RK3588IDD device node' }
  $kmdNow = Get-Current $GpuId 'Display' $kmdVer (Join-Path $dir 'wddm') (@('rk3588gpu.inf', 'rk3588gpu.sys') + $UmdFiles)
  Say "  KMD  ${GpuId}: $($kmdNow.Why)"
  $acpi = Join-Path $env:windir 'System32\ACPITABL.DAT'
  $pkgAcpi = Join-Path $dir $ssdtName
  if ((Test-Path -LiteralPath $pkgAcpi) -and (Test-Path -LiteralPath $acpi)) {
    if ((Get-FileHash -LiteralPath $acpi).Hash -eq (Get-FileHash -LiteralPath $pkgAcpi).Hash) { Say '  ACPITABL.DAT: same as the package (untouched)' }
    else { Say '  ACPITABL.DAT: differs from the package one; step 4 replaces it after the GPU driver is verified (old table backed up)' }
  } elseif (Test-Path -LiteralPath $pkgAcpi) { Say "  WARNING: no ${acpi}: the GPU device does not exist without it (install-gpu.ps1 -Variant wddm without -DriverOnly puts it, then reboot)" }

  # ---- 3. KMD（wddm 变体，含 UMD） ----
  Say-Step "=== 3. KMD wddm $kmdVer (with the UMD); this script restarts the device only when the install did not"
  $step = 'kmd'
  $umd0 = if ($admin -and $kmdNow.Same) { Test-UmdReg } else { $null }
  # OpenCL 注册与本包不符（例如本包不带 OpenCL 而软件键仍指向旧的 OpenCL DLL）时同样不跳过，让本包的 INF 写对
  $cl0 = if ($umd0 -and $umd0.Ok) { Test-OpenClReg } else { $null }
  if ($cl0 -and -not $cl0.Ok) { Say "  OpenCL registration: $($cl0.Why)" }
  # "同一个包已在运行"另要实装状态记着本包版本的 KMD 已装完（规则见 Get-KmdRunSkip），不因版本一致整步跳过
  $kmdRun = Get-KmdRunSkip $kmdNow ([bool]($umd0 -and $umd0.Ok -and $cl0 -and $cl0.Ok)) (Get-StateEntry $(if ($CompareWith) { $CompareState } else { $InstalledState }) 'kmd') `
    $kmdVer ([bool]$Force) $(if ($CompareWith) { $CompareWith } else { $StateLabel })
  if ($kmdNow.Same -and -not $kmdRun.Skip) { Say "  the device runs this package, not skipped: $($kmdRun.Why)" }
  $kmdSkip = $kmdRun.Skip
  # 不是同一个包时再按内容标识比较：内容相同就沿用设备上的驱动，同样算已核对（第 4 步可以换 ACPI 表）
  $kmdSame = if ($kmdSkip) { $null } else { Test-ComponentSame 'kmd' $(if ($CompareWith) { $null } else { Get-KmdDeviceState }) }
  # 跳过行末写出判定所依据的设备状态（Get-Current 读到的状态、类、问题码、INF、版本与驱动库目录），与按内容不装的一行一致
  if ($kmdSkip) { Say "  same package already running, UMD registered: skipped ($($kmdRun.Why)) (device: $($kmdNow.Why))"; $results['kmd'] = "skipped (already $kmdVer)"; $kmdVerified = $true; Set-ComponentRecord 'kmd' 'skipped' $kmdVer $results['kmd']; if (-not $DryRun) { Remove-OldPackages 'rk3588gpu.inf' $GpuId } }
  elseif ($kmdSame) { Say '  same content as the package on the device, UMD registered: not installed'; $results['kmd'] = $kmdSame.Row; $kmdVerified = $true; Set-ComponentRecord 'kmd' $(if ($kmdSame.Kept) { 'same' } else { 'skipped' }) $kmdSame.KeptVersion $kmdSame.Row; if (-not $DryRun) { Remove-OldPackages 'rk3588gpu.inf' $GpuId } }
  else {
    $a = @('-Variant', 'wddm', '-PackageDir', $dir, '-DriverOnly', '-NoRollback', '-NoRestart', '-GpuRoot', $GpuRoot) + @(Select-InstallGpuDoneArgs $dir (Get-InstallGpuDoneArgs $pkgVerified $logAclDone))
    if ($trustedAclReady) { $a += @(Select-InstallGpuDoneArgs $dir (Get-TrustedInstallGpuExtraArgs ([bool]$Trusted) $logAclDone)) }
    if ($NoVulkan) { $a += '-NoVulkan' }
    if ($DryRun) {
      Say ("  would: pwsh -NoProfile -File {0} {1}" -f (Join-Path $dir 'install-gpu.ps1'), ($a -join ' '))
      Say "  would then: write Parameters\GpuDisplay = 1 and ${PostName} = 0, flush"
      Say "  would then: compare the device version and the 'start device: OK' count in the kernel log"
      Say "  would then: query the display topology (display-topo.ps1 -Mode query) and read the new image's 'disp.post: acquire' line: a basic display adapter left in the topology or a width of 0 restarts the GPU device once"
      Say "  would then: restart the device only if the new image is not loaded or GpuDisplay changed, then check class Display and version $kmdVer"
      $results['kmd'] = "would install $kmdVer"
      $huNote = 'the device version and the kernel log decide after the install'
    } else {
      # 装前的版本与日志位置：装完只数位置之后的新行，判别 add-driver /install 有没有把设备重新起过。
      $verBefore = Get-Prop $GpuId 'DEVPKEY_Device_DriverVersion'
      $klogMark = Get-KernelStartOkMark
      $startOk0 = Get-KernelStartOkCount $klogMark
      if ($klogMark.Valid) { Say "  klog mark $($klogMark.Length) $($klogMark.FileId)" }
      else { Say "  klog mark unavailable ($($klogMark.Reason))" }
      Set-ComponentRecord 'kmd' 'installing'
      $r = Invoke-Script (Join-Path $dir 'install-gpu.ps1') $a
      if ($r.Code -notin 0, 3010) {
        $results['kmd'] = "FAILED (install-gpu exit $($r.Code))"
        throw "KMD install failed (install-gpu.ps1 exit $($r.Code)); the old display devices are not touched. Recovery: tools\README.md (resident-recover / install-gpu -Variant mcdm)"
      }
      # add-driver /install 自己会把设备起一次；系统在那次 DpiAddDevice 里读 DisableAutoAcpiPostDeivce。
      # 记下它返回时的值：新脚本在 add-driver 之前已按 GpuDisplay 核到目标（显示配置 0），旧脚本可能还是 1。
      $postAfterInstall = 'absent'
      $postNow = Get-Item -LiteralPath $GdKey -ErrorAction SilentlyContinue
      if ($postNow -and (@($postNow.GetValueNames()) -contains $PostName)) { $postAfterInstall = "$($postNow.GetValue($PostName))" }
      # 装成了（或待重启）才动旧路径的对象：先停它们，再写两个长期显示的开关。旧路径的板上 rk3588disp 还在管
      # 第一个口，先停掉再让新驱动接管；驱动装失败时旧路径原样保留。
      $results['displays'] = Stop-OldDisplays -SkipIdd:$vmonInPkg
      $displaysTouched = $true
      Say "  writing the long-term GPU display values (GpuDisplay = 1, ${PostName} = 0)"
      $gd = Set-GpuDisplayOn
      [void](Restore-PostSwitch 0)
      # add-driver /install 自己就会把匹配的设备重新起一次。版本已是本包、标记后日志又多了 start device: OK，
      # 说明新镜像已载入，不再 pnputil /restart-device（那多半是多余的第二次设备重启，画面多黑一次）。
      # 同一趟还要看系统有没有把基本显示适配器留下（拓扑 + 新映像的 disp.post: acquire 行）；
      # 留下时新镜像虽然起来了，dxgkrnl 那次却没有撤销 MSBDD 回退（装包期间 DisableAutoAcpiPostDeivce = 1，
      # 新适配器没被记成 POST 设备），必须再重启设备一次（开发板实测：拓扑与 disp.post 行）。
      $startOk1 = Get-KernelStartOkCount $klogMark
      $huTopo = Get-BasicDisplayTopoInfo (Get-BasicDisplayTopoText $dir)
      $huAcq = Get-PostAcquireInfo (Get-KernelAcquireText $klogMark)
      $huSig = Get-MsbddFallbackReason $huTopo $huAcq
      foreach ($u in @($huSig.Unreadable)) { Say "  one signal could not be checked: $u" }
      $plan = Get-HotUpdatePlan -VerBefore $verBefore -VerAfter (Get-Prop $GpuId 'DEVPKEY_Device_DriverVersion') -Want $kmdVer `
        -StartOkBefore $startOk0 -StartOkAfter $startOk1 -GpuDisplayChanged $gd.Changed `
        -PostSwitchWasZeroAtDeviceStart (($postAfterInstall -eq '0') -or $gd.Changed) `
        -InstallAskedReboot ($r.Code -eq 3010) -AcpiReplaced $false `
        -FallbackReason $huSig.Reasons
      if ($r.Code -eq 3010) {
        Set-Reboot 'install-gpu asked for a reboot (3010)'
        # 从计算变体切回普通形态：install-gpu 判形态互换回 3010，装后设备已是 Display 类、版本对，写类切换的 kmd 行；
        # 其余 3010（驱动这一步要求重启等）仍是通用文案。装前已是 Display 类不接管（同形态覆盖升级走 r.Code 0 的分支）。
        $nv0 = Get-PnpDevice -InstanceId $GpuId -ErrorAction SilentlyContinue
        $swNote = Get-ResidentSwitchNote $gpuClassBefore $(if ($nv0) { "$($nv0.Class)" } else { $null }) (Get-Prop $GpuId 'DEVPKEY_Device_DriverVersion') $kmdVer $true
        if ($swNote.Switch) {
          $results['kmd'] = "installed $kmdVer, REBOOT PENDING ($($swNote.Reason))"
          $huNote = "no device restart ($($swNote.Reason))"
        } else {
          $results['kmd'] = "installed $kmdVer, REBOOT PENDING (install-gpu 3010)"
          $huNote = 'no device restart (install-gpu asked for a reboot)'
        }
      } else {
        $results['kmd'] = "installed $kmdVer"
        # 旧显示设备还有一台停不住时，现在重启 GPU 设备会让两个驱动同时管第一个口；等重启开发板
        # （Set-DisplayOff 已把 rk3588disp 的 Start 写成 4，下次开机不启动它）。
        $dd = Get-PnpDevice -InstanceId $DispId -ErrorAction SilentlyContinue
        $ddOff = if ($dd) { (Get-DisplayDeviceState $dd.Present (Get-DevProblemCode $DispId) "$($dd.Status)" (Get-ServiceStart 'rk3588disp')).Off } else { $true }
        if (-not $ddOff) {
          Set-Reboot 'the HDMI display device is still enabled'
          $results['kmd'] += ', REBOOT PENDING (the HDMI display device is still enabled)'
          Say '  the HDMI display device is still enabled: the GPU device is NOT restarted; the reboot applies both changes'
          $huNote = 'no device restart (the HDMI display device is still enabled)'
        } elseif (-not $plan.Restart) {
          Say "  no extra device restart: the kernel log gained a 'start device: OK' during add-driver /install ($startOk0 -> $startOk1), version $kmdVer"
          # 不重启也要核一次设备。add-driver 可能把设备留在问题码非 0，只看日志条数会误报成功。
          $nv = Get-PnpDevice -InstanceId $GpuId -ErrorAction SilentlyContinue
          $nvStatus = if ($nv) { $nv.Status } else { 'absent' }
          $nvClass = if ($nv) { $nv.Class } else { '-' }
          $nvProblem = Get-Prop $GpuId 'DEVPKEY_Device_ProblemCode'
          $nvVersion = Get-Prop $GpuId 'DEVPKEY_Device_DriverVersion'
          Say "  after add-driver /install: status $nvStatus, class $nvClass, problem $nvProblem, version $nvVersion (want OK, Display, 0, $kmdVer)"
          if ($nvStatus -ne 'OK' -or $nvClass -ne 'Display' -or "$nvVersion" -ne "$kmdVer" -or ("$nvProblem" -and [int]$nvProblem -ne 0)) {
            $results['kmd'] = "FAILED (no extra restart: status $nvStatus, class $nvClass, problem $nvProblem, version $nvVersion)"
            throw "GPU device is not on this package after add-driver /install: $GpuId status $nvStatus, class $nvClass, problem $nvProblem, version $nvVersion, want OK / Display / 0 / $kmdVer; the old display devices are not touched"
          }
          $results['kmd'] = "installed $kmdVer, no extra restart"
          $kmdVerified = $true
          $huNote = "version $kmdVer and start device: OK $startOk0 -> $startOk1"
          if (@($huSig.Unreadable).Count) { $huNote += "; unchecked: $(@($huSig.Unreadable) -join '; ')" }
        } else {
          # 新镜像还没载入、或 GpuDisplay 改过：重启设备（画面黑约 2 s 后回来）。
          Say "  restarting the GPU device: $($plan.RestartWhy -join '; ')"
          $rs = Restart-GpuDevice
          if ($rs.Code -eq 3010) {
            Set-Reboot 'restart-device asked for a reboot (3010)'
            $results['kmd'] = "installed $kmdVer, REBOOT PENDING (restart-device 3010)"
            $huNote = 'no device restart (restart-device asked for a reboot)'
          } elseif ($rs.Code -ne 0) {
            $results['kmd'] = "FAILED (restart-device exit $($rs.Code))"
            throw "GPU device restart failed (pnputil /restart-device $GpuId exit $($rs.Code)): the new image is not loaded"
          } else {
            Say "  after the restart: status $($rs.Status), class $($rs.Class), problem $($rs.Problem), version $($rs.Version) (want OK, Display, 0, $kmdVer)"
            if ($rs.Status -ne 'OK' -or $rs.Class -ne 'Display' -or "$($rs.Version)" -ne "$kmdVer" -or ("$($rs.Problem)" -and [int]$rs.Problem -ne 0)) {
              $results['kmd'] = "FAILED (after restart: status $($rs.Status), class $($rs.Class), problem $($rs.Problem), version $($rs.Version))"
              throw "GPU device is not on this package after the restart: $GpuId status $($rs.Status), class $($rs.Class), problem $($rs.Problem), version $($rs.Version), want OK / Display / 0 / $kmdVer; the old display devices are not touched"
            }
            $results['kmd'] = "installed $kmdVer, device restarted"
            $kmdVerified = $true
            $huNote = "one device restart ($($plan.RestartWhy -join '; '))"
          }
        }
      # DisableAutoAcpiPostDeivce 由 Get-HotUpdatePlan 按 add-driver 返回时的值判：新脚本在 add-driver 之前已核到 0，
      # 旧脚本可能仍留 1；只有后者要等重启让 0 生效。GpuDisplay 改过时本脚本随后重启设备（Restore-PostSwitch 已写 0），
      # 那次启动读到 0，所以这一项按已满足处理。
      }
      # 消费上面算出的重启计划：旧版 install-gpu 在 add-driver 的设备启动时仍留 DisableAutoAcpiPostDeivce = 1 时，
      # hotupdate 行写 reboot 并带原因，kmd 行补 REBOOT PENDING 与同一原因（Set-Reboot 同一原因只记一次，
      # 与 3010 等分支已记的原因不重复）。
      $planRows = Use-HotUpdatePlan -Plan $plan -Note $huNote -KmdRow $(if ($results.Contains('kmd')) { $results['kmd'] } else { $null })
      if ($planRows.Kmd) { $results['kmd'] = $planRows.Kmd }
      # 装成了（含待重启）；失败的分支在上面已抛出，记录停在 installing
      Set-ComponentRecord 'kmd' 'installed' $kmdVer $results['kmd']
      [void](Get-Store -Refresh)
    }
  }
  if (-not $DryRun -and -not $results.Contains('displays')) {
    # 同包跳过时 install-gpu 没跑，两个开关与旧显示设备也要落到长期 GPU 显示。GpuDisplay 只在 DriverEntry 读：
    # 这次开机改了就重启设备（重启设备就会重读，不必重启系统）。旧显示设备在第 6 步停用。
    $gd = Set-GpuDisplayOn
    [void](Restore-PostSwitch 0)
    $huNote = 'the same package was already running: the device was not touched'
    $restarted = $false
    if ($gd.Changed) {
      Say '  restarting the GPU device: GpuDisplay was not 1 and the driver reads it in DriverEntry'
      $rs = Restart-GpuDevice
      if ($rs.Code -eq 3010) { Set-Reboot 'restart-device asked for a reboot (3010)'; $results['kmd'] += ', REBOOT PENDING (restart-device 3010)' }
      elseif ($rs.Code -ne 0) { $results['kmd'] += ", WARNING: restart-device exit $($rs.Code): GpuDisplay = 1 takes effect at the next start of the device" }
      else { Say "  after the restart: status $($rs.Status), class $($rs.Class), problem $($rs.Problem), version $($rs.Version) (GpuDisplay = 1 is in effect)"; $huNote = 'one device restart (GpuDisplay was not 1 and the driver reads it in DriverEntry)'; $restarted = $true }
    }
    # 同包跳过时 install-gpu 没跑，装前的值只在这次开机开始时被系统读过。Restore-PostSwitch 把 0 写下去之后没有
    # 设备重启（GpuDisplay 没改或重启失败）时，0 要下次开机才生效；有设备重启的那一次已经按 0 起来。
    if (($postWas -ne '0') -and -not $restarted) {
      Set-Reboot 'DisableAutoAcpiPostDeivce was not 0 at this boot and no device restart followed the write back'
      $results['kmd'] += ', REBOOT PENDING (DisableAutoAcpiPostDeivce was not 0 at this boot and no device restart followed the write back)'
    }
  }

  # ---- 4. ACPI 表 ----
  # 换表必须在 GPU 驱动装好并核对通过之后：旧驱动遇到新表的 6 块显示内存资源会启动失败；新驱动在旧表上照常工作。
  Say-Step '=== 4. ACPI table (System32\ACPITABL.DAT)'
  $step = 'acpi'
  $acpi = Join-Path $env:windir 'System32\ACPITABL.DAT'
  $pkgAcpi = Join-Path $dir $ssdtName
  $ssdtArgs = @('-PackageDir', $dir, '-SsdtOnly', '-SsdtReplace', '-GpuRoot', $GpuRoot) + @(Select-InstallGpuDoneArgs $dir (Get-InstallGpuDoneArgs $pkgVerified $logAclDone))
  if ($trustedAclReady) { $ssdtArgs += @(Select-InstallGpuDoneArgs $dir (Get-TrustedInstallGpuExtraArgs ([bool]$Trusted) $logAclDone)) }
  if ($NoAudioNodes) { $ssdtArgs += '-NoAudioNodes' }
  if ($Trusted -and $OnlySet.Count -and ($OnlySet -notcontains 'acpi')) {
    Say "  skipped (-Only $($OnlySet -join ',') -Trusted): ACPI table is not in the target component list"
    $results['acpi'] = "skipped (-Only $($OnlySet -join ',') -Trusted)"
  } elseif (-not (Test-Path -LiteralPath $acpi)) {
    Say "  no ${acpi}: the GPU device does not exist without it; the first install puts it (install-gpu.ps1 -Variant wddm without -DriverOnly), then reboot"
    $results['acpi'] = 'absent (the GPU device does not exist without it)'
  } elseif ((Get-FileHash -LiteralPath $acpi).Hash -eq (Get-FileHash -LiteralPath $pkgAcpi).Hash) {
    Say '  System32\ACPITABL.DAT already is this table (identical): unchanged'
    $results['acpi'] = 'same (already the package table)'
    # ACPI 表按文件哈希判断，记录只供查阅；表没有驱动版本，不写 installed_version
    Set-ComponentRecord 'acpi' 'same' '' $results['acpi']
  } elseif ($OnlySet.Count -and ($OnlySet -notcontains 'acpi')) {
    # -Only 由一次读回给出，读回说 acpi 未变；这里却要换表：说明比对错了，不悄悄换系统表
    throw "System32\ACPITABL.DAT is not the package table but acpi is not in -Only ($($OnlySet -join ',')): the readback said it is unchanged; not replacing the system table unasked"
  } elseif ($DryRun) {
    Say ("  would: pwsh -NoProfile -File {0} {1}" -f (Join-Path $dir 'install-gpu.ps1'), ($ssdtArgs -join ' '))
    Say '  would then: back up the old table under <GpuRoot>\backup\<time>\, copy the package table over System32\ACPITABL.DAT, exit 3010'
    Say '  would then: reboot to apply; the old table with DSP0 stays until then'
    $results['acpi'] = 'would replace (reboot to apply)'
  } elseif (-not $kmdVerified) {
    # 驱动还没在本包上核对通过（例如 install-gpu 回 3010）：这次不换表，免得下次开机是旧驱动 + 新表。
    Say '  System32\ACPITABL.DAT differs from the package one: NOT replaced this run (the GPU driver is not verified on this package yet)'
    Say '  after the reboot run this command again: it replaces the table and asks for one more reboot (the old driver does not start with the new table)'
    $results['acpi'] = 'differs, not replaced (run this command again after the reboot)'
    Set-Reboot 'the ACPI table differs and was not replaced this run'
  } else {
    $r = Invoke-Script (Join-Path $dir 'install-gpu.ps1') $ssdtArgs
    if ($r.Code -notin 0, 3010) {
      $results['acpi'] = "FAILED (install-gpu -SsdtReplace exit $($r.Code))"
      throw "ACPI table replace failed (install-gpu.ps1 -SsdtOnly -SsdtReplace exit $($r.Code): the ACPI table step failed at the backup, the copy, or the hash check after the copy); the system table is $(if ((Get-FileHash -LiteralPath $acpi).Hash -eq (Get-FileHash -LiteralPath $pkgAcpi).Hash) { 'the package table now' } else { 'NOT the package table' }); the old table, if it was backed up, is under $GpuRoot\backup"
    }
    if ((Get-FileHash -LiteralPath $acpi).Hash -ne (Get-FileHash -LiteralPath $pkgAcpi).Hash) {
      $results['acpi'] = 'FAILED (the table after the copy is not the package table)'
      throw "System32\ACPITABL.DAT after the replace is not the package table; the old table is under $GpuRoot\backup"
    }
    Say 'ACPI table replaced: reboot to apply'
    Set-Reboot 'the ACPI table was replaced and the system reads it at boot'
    $results['acpi'] = 'replaced (reboot to apply)'
    Set-ComponentRecord 'acpi' 'installed' '' $results['acpi']
  }

  # ---- 5. UMD 注册与拒绝名单 ----
  Say-Step '=== 5. UMD registration and allowlist'
  $step = 'umd'
  if ($DryRun) {
    # 带 D3D12 的包把第 4 项的期望也写进计划行，与第 5 步实际核对的口径一致。
    $umd12Dry = if ($Umd12InPkg) { ' + item 4 <FileRepository>\rk3588gpu_umd12.dll (D3D12)' } else { '' }
    $umd12x86Dry = if ($Umd12X86InPkg) { ' + item 4 <FileRepository>\rk3588gpu_umd12_x86.dll (D3D12 x86)' } else { '' }
    Say "  would check: UserModeDriverName = 3 x <FileRepository>\rk3588gpu_umd.dll$umd12Dry, UserModeDriverNameWow = 3 x <FileRepository>\$UmdWowName$umd12x86Dry; $($UmdFiles -join ' + ') in that folder; rk_umd_deny.txt == package wddm\rk_umd_deny.txt (else resident-recover -Mode umd-on -PackageDir <pkg>)"
    $results['umd'] = 'would check'
  }
  else {
    $u = Test-UmdReg
    Say "  registration: $(if ($u.Ok) { 'ok' } else { 'WRONG' }): $($u.Why)"
    if (-not $u.Ok -and -not $reboot) { $results['umd'] = "FAILED ($($u.Why))"; throw "UMD registration wrong after the KMD step: $($u.Why)" }
    $deny = if ($u.Dir) { Join-Path $u.Dir 'rk_umd_deny.txt' } else { $null }
    $pkgDeny = Join-Path $dir 'wddm\rk_umd_deny.txt'
    if ($deny -and (Test-Path -LiteralPath $deny) -and (Get-FileHash -LiteralPath $deny).Hash -eq (Get-FileHash -LiteralPath $pkgDeny).Hash) {
      Say "  denylist: $deny = package ('$((Get-Content -LiteralPath $deny) -join ' | ')')"
      $results['umd'] = 'ok'
    } elseif ($deny) {
      Say "  denylist: $deny differs from the package (umd-off earlier?): writing it back"
      $r = Invoke-Script (Join-Path $dir 'resident-recover.ps1') @('-Mode', 'umd-on', '-PackageDir', $dir, '-GpuRoot', $GpuRoot)
      if ($r.Code -notin 0, 3010) { $results['umd'] = 'FAILED (denylist restore)'; throw "resident-recover -Mode umd-on failed ($($r.Code))" }
      if ($r.Code -eq 3010) { Set-Reboot 'resident-recover asked for a reboot (3010)' }
      $results['umd'] = 'denylist restored'
    } else { $results['umd'] = "not checked ($($u.Why))" }
    # 转发目标按全路径解析（垫片用自己目录的实体）。放行进程里 UMD 装 abort 钩子时把自己
    # 钉到进程结束（mesa Debug.cpp GET_MODULE_HANDLE_EX_FLAG_PIN），所以三件式换三件式后，没重开的 dwm / WUDFHost
    # 里旧目录的实体一直留到进程结束。本包目录的实体已在时新件已载入，旧件不再是问题，不打警告；只有旧件时才提示。
    if ($UmdFiles.Count -ge 3 -and $u.Dir) {   # 四件式同样查（x86 UMD 按全路径装、不经转发，没有这个问题）
      $staleLines = @(foreach ($p in @(Get-Process -Name dwm, WUDFHost -ErrorAction SilentlyContinue)) {
        $mods = @(try { $p.Modules } catch { })
        foreach ($m in $mods) { if ($m.ModuleName -ieq 'rk3588gpu_umd_arm64.dll') { "$($p.ProcessName) pid $($p.Id): $($m.FileName)" } }
      })
      $su = Get-StaleUmdNote $u.Dir $staleLines
      if (-not $su.NewLoaded) {
        foreach ($s in $su.Pinned) { Say "  WARNING: still running the previous ARM64 UMD (pinned; the new forwarder resolves rk3588gpu_umd_arm64 by module name): $s" }
        if ($su.Pinned.Count) { $results['umd'] += "; $($su.Pinned.Count) process(es) still on the previous ARM64 UMD until restart (reboot: C:\rock5t\tools\rock5t-boot.ps1 -Target windows)" }
      } elseif ($su.Pinned.Count) {
        Say "  umd: the new package directory is loaded ($($u.Dir)); the copy in the old directory stays pinned in the process until it restarts ($($su.Pinned.Count) process line(s))"
        $results['umd'] += "; the new directory is loaded, the old copy stays pinned until the process restarts"
      }
    }
  }

  # ---- 6. 旧显示路径留下的对象：只停用 ----
  Say-Step '=== 6. old display path devices (stopped only: not installed, not removed)'
  $step = 'displays'
  if ($results.Contains('displays')) {
    # 第 3 步装完驱动后已经停过（在重启 GPU 设备之前），这里只报告。
    Say "  already stopped before the GPU device restart: $($results['displays'])"
  } else {
    $results['displays'] = Stop-OldDisplays -SkipIdd:$vmonInPkg
    if (-not $DryRun) { $displaysTouched = $true }
  }

  # ---- 6b. 虚拟显示器（包带 idd\ 时装 / 升级；组件设备缺省启用，旧根设备在迁移中删掉） ----
  Say-Step '=== 6b. virtual monitor'
  $step = 'vmon'
  if ($Trusted -and $OnlySet.Count -and ($OnlySet -notcontains 'vmon')) {
    Say "  skipped (-Only $($OnlySet -join ',') -Trusted): virtual monitor is not in the target component list"
    $results['vmon'] = "skipped (-Only $($OnlySet -join ',') -Trusted)"
  } elseif (-not $vmonInPkg) {
    Say '  not in the package (built with -NoIdd): this script does not install the virtual monitor'
    $results['vmon'] = 'not in the package'
  } else {
    $iddScript = Join-Path $dir 'idd\install-idd.ps1'
    $iddVer = Get-InfVersion (Join-Path $dir 'idd\idd\rk3588idd.inf')
    # 组件设备与旧根设备同时在场时，起点按组件设备算（旧根设备在迁移中删掉）。
    $startAll = @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { ($_.InstanceId -match $IddRe -or (Test-IddComponent $_)) -and $_.Present })
    $startComp = @($startAll | Where-Object { Test-IddComponent $_ }) | Select-Object -First 1
    $startDev = if ($startComp) { $startComp } else { $startAll | Select-Object -First 1 }
    $startProb = if ($startDev) { Get-DevProblemCode $startDev.InstanceId } else { $null }
    $startText = if (-not $startDev) { 'not present' }
      elseif ($startComp) { "component present, $(if ("$startProb" -eq '22') { 'disabled (problem 22)' } else { "enabled (problem $(if ($null -ne $startProb) { $startProb } else { 'unreadable' }))" })" }
      else { "older root device present, $(if ("$startProb" -eq '22') { 'disabled (problem 22)' } else { "enabled (problem $(if ($null -ne $startProb) { $startProb } else { 'unreadable' }))" })" }
    # 终态：on 启用、off 停用；不给时新建的启用（组件设备缺省启用）、已在场的保持原状（已启用的不停）。
    $vmFinal = if ($VirtualMonitor -eq 'on') { 'enabled' }
      elseif ($VirtualMonitor -eq 'off') { 'disabled' }
      elseif (-not $startDev) { 'enabled' }
      else { $(if ("$startProb" -eq '22') { 'disabled' } else { 'enabled' }) }
    # 各起点怎么处理都写出来（-DryRun 的步骤清单按它核对），再写本机这一次的实际计划。
    Say "  plan by starting state, -VirtualMonitor $(if ($VirtualMonitor) { $VirtualMonitor } else { 'not given' }):"
    Say '    no device          -> install-idd.ps1 puts the extension INF on the GPU device (the component device, hardware ID SWC\RKCP3005_RK3588IDD, starts enabled); on / not given keeps it enabled, off disables it'
    Say '    component disabled -> install-idd.ps1 -DriverOnly updates the driver (stays disabled); on enables it, off / not given keeps it disabled'
    Say '    component enabled  -> install-idd.ps1 updates it in place (stays enabled); off disables it, on / not given keeps it enabled'
    Say '    older root device  -> install-idd.ps1 creates the component, then pnputil /remove-device removes the old node; its state carries over'
    Say "  this machine: $startText -> target $vmFinal (driver $iddVer)"
    # 停用的组件设备上的升级走 -DriverOnly（保持停用、不等 Status OK）；不在（新建）或已启用的走普通安装。
    $iddArgs = @('-PackageDir', (Join-Path $dir 'idd'))
    if ($VirtualMonitor) { $iddArgs += @('-VirtualMonitor', $VirtualMonitor) }
    if ($startComp -and "$startProb" -eq '22') { $iddArgs += '-DriverOnly' }
    # 内容标识与设备在用的包相同：不运行 install-idd.ps1，只按终态停用或启用（汇总行以 skipped 或 same 开头）
    $vmSame = Test-ComponentSame 'vmon' $(if ($CompareWith) { $null } else { Get-VmonDeviceState $startAll })
    $vmHead = if ($vmSame) { $vmSame.Row } elseif ($startComp) { "driver $iddVer" } else { "installed $iddVer" }
    if ($DryRun) {
      if (-not $vmSame) {
        Say ("  would: pwsh -NoProfile -File $iddScript " + ($iddArgs -join ' '))
        $oldDevs = @($startAll | Where-Object { -not (Test-IddComponent $_) })
        foreach ($d in $oldDevs) { Say "  would then: pnputil.exe /remove-device $($d.InstanceId) (migration: the older root device is removed inside install-idd.ps1)" }
      }
      if ($vmFinal -eq 'disabled' -and -not ($startDev -and "$startProb" -eq '22')) { Say '  would then: pnputil.exe /disable-device <instance> (off)' }
      if ($vmFinal -eq 'enabled' -and $startDev -and "$startProb" -eq '22') { Say '  would then: pnputil.exe /enable-device <instance>' }
      $results['vmon'] = if ($vmSame) { "$vmHead, $vmFinal" } else { "would: driver $iddVer, $vmFinal" }
    } else {
      if (-not $vmSame) { Set-ComponentRecord 'vmon' 'installing' }
      $r = if ($vmSame) { [pscustomobject]@{ Code = 0; Lines = @() } } else { Invoke-Script $iddScript $iddArgs }
      if ($r.Code -notin 0, 3010) { $results['vmon'] = "FAILED (install-idd exit $($r.Code))"; throw "virtual monitor install failed (install-idd.ps1 exit $($r.Code)); the device is left as it was" }
      if ($r.Code -eq 3010) { Set-Reboot 'install-idd asked for a reboot (3010)' }
      $migrated = @($r.Lines | Where-Object { $_ -match '^\s*migrated from ' } | ForEach-Object { $_.Trim() })
      $migratedText = if ($migrated.Count) { ', ' + ($migrated -join '; ') } else { '' }
      $vmAll = @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { ($_.InstanceId -match $IddRe -or (Test-IddComponent $_)) -and $_.Present })
      # 状态核对只认组件设备（按硬件 ID）。install-idd 等不到组件设备时回 3010、旧根设备留着：
      # 不拿旧根设备充当装好的设备，汇总写 REBOOT PENDING。
      $dev = @($vmAll | Where-Object { Test-IddComponent $_ } | Select-Object -First 1)
      $mainId = if ($dev.Count) { $dev[0].InstanceId } else { '' }
      foreach ($d in @($vmAll | Where-Object { $_.InstanceId -ne $mainId })) { Say "  WARNING: one more RK3588IDD device is present: $($d.InstanceId) (left as is)" }
      if (-not $dev.Count -or -not $dev[0]) {
        if ($r.Code -eq 3010) { Say '  no component device (hardware ID SWC\RKCP3005_RK3588IDD) yet: install-idd asked for a reboot; run this command again after it'; $results['vmon'] = "REBOOT PENDING (install-idd exit 3010: the component device is not created yet)$migratedText" }
        else { $results['vmon'] = 'FAILED (no component device after the install)'; throw 'no component device (hardware ID SWC\RKCP3005_RK3588IDD) is present after install-idd.ps1' }
      } else {
        $inst = $dev[0].InstanceId
        $probNow = Get-DevProblemCode $inst
        if ($vmFinal -eq 'disabled') {
          if ("$probNow" -ne '22') {
            $code = Invoke-Native 'pnputil.exe' @('/disable-device', $inst)
            $probNow = Get-DevProblemCode $inst
            if ("$probNow" -ne '22') {
              $results['vmon'] = "FAILED (problem $(if ($null -ne $probNow) { $probNow } else { 'unreadable' }) after disable-device (exit $code), want 22)"
              throw "the virtual monitor device does not stay disabled: $inst problem $(if ($null -ne $probNow) { $probNow } else { 'unreadable' }), want 22 (disable-device exit $code)"
            }
            Say "  ${inst}: disabled (problem 22)"
          } else { Say "  ${inst}: already disabled (problem 22)" }
          $results['vmon'] = "$vmHead, disabled$migratedText"
        } else {
          if ("$probNow" -eq '22') {
            $code = Invoke-Native 'pnputil.exe' @('/enable-device', $inst)
            $probNow = Get-DevProblemCode $inst
            if ("$probNow" -eq '22') {
              $results['vmon'] = "FAILED (still problem 22 after enable-device, exit $code)"
              throw "the virtual monitor device did not enable: $inst still problem 22 (enable-device exit $code)"
            }
            Say "  ${inst}: enabled (problem $(if ($null -ne $probNow) { $probNow } else { 'unreadable' }))"
          } else { Say "  ${inst}: already enabled (problem $(if ($null -ne $probNow) { $probNow } else { 'unreadable' }))" }
          $results['vmon'] = "$vmHead, enabled$migratedText"
        }
      }
      # 走到这里即装成（含 install-idd 要求重启）；失败的分支在上面已抛出，装的记录停在 installing
      if ($vmSame) { Set-ComponentRecord 'vmon' $(if ($vmSame.Kept) { 'same' } else { 'skipped' }) $vmSame.KeptVersion $results['vmon'] }
      else { Set-ComponentRecord 'vmon' 'installed' $iddVer $results['vmon'] }
    }
  }

  # ---- 6c. 采集驱动（包内含 hdmirx\ 时安装并核对版本；设备不存在时仅进入驱动库） ----
  Say-Step '=== 6c. HDMI input capture driver (hdmirx)'
  $step = 'hdmirx'
  Install-ResidentDriverStep -StepKey 'hdmirx' -Label 'capture' -RelInf 'hdmirx\rk3588hdmirx.inf' `
    -InstancePattern $HrxId -HardwareId 'ACPI\RKCP3008' `
    -MissingNote 'the HDMI input capture driver is not installed' `
    -DryAbsentNote 'without the new ACPI table the package only goes into the driver store' `
    -CreateHrxLogDir

  # ---- 6d. 输入音频驱动（包内含 hdmirxaud\ 时安装并核对版本；设备不存在时仅进入驱动库） ----
  Say-Step '=== 6d. HDMI input audio driver (hdmirxaud)'
  $step = 'hdmirxaud'
  Install-ResidentDriverStep -StepKey 'hdmirxaud' -Label 'input audio' -RelInf 'hdmirxaud\rk3588hdmirxaud.inf' `
    -InstancePattern $AudId -HardwareId 'ACPI\RKCP3009' `
    -MissingNote 'the HDMI input audio driver is not installed' `
    -DryAbsentNote 'without the new ACPI table the package only goes into the driver store' `
    -CreateHrxLogDir

  # ---- 6e、6f. 依次安装补丁版社区驱动并核对在场设备的版本 ----
  $communityDrivers = @(
    @{ Number = '6e'; Name = 'pl330dma'; InstancePattern = $Pl330Id; HardwareId = 'ACPI\ARMH0330'; RankedOnly = $false }
    @{ Number = '6f'; Name = 'rk3xi2c'; InstancePattern = $RkI2cId; HardwareId = 'ACPI\RKCP3001'; RankedOnly = $true }
  )
  foreach ($communityDriver in $communityDrivers) {
    $step = $communityDriver.Name
    Say-Step "=== $($communityDriver.Number). patched $step driver"
    Install-ResidentDriverStep -StepKey $step -Label $step -RelInf "$step\$step.inf" `
      -InstancePattern $communityDriver.InstancePattern -HardwareId $communityDriver.HardwareId `
      -MissingNote "the board keeps its installed community $step" -MultiInstance -RankedOnly:$communityDriver.RankedOnly
  }

  # ---- 7. 工具 ----
  Say-Step '=== 7. tools'
  $step = 'tools'
  # hot-update-check.ps1 的源在 tools\board\，tools\build.ps1 把它放在包根（文件名不变），所以这里也按包根取。
  # 一并复制 install-gpu.ps1，确保第 3 步同包跳过时工具目录内仍与本脚本配套（供后续点源调用）；缺可选脚本时跳过。
  $toolsDir = Join-Path $GpuRoot 'tools'
  foreach ($n in 'install-gpu.ps1', 'install-resident.ps1', 'resident-recover.ps1', 'hot-update-check.ps1') {
    $f = Join-Path $dir $n
    $dst = Join-Path $toolsDir $n
    if ($DryRun) { Say "  would copy $n -> $GpuRoot\tools\" }
    elseif (Test-Path -LiteralPath $f -PathType Leaf) {
      if ([IO.Path]::GetFullPath($f) -ieq [IO.Path]::GetFullPath($dst)) { Say "  $n already in $GpuRoot\tools\" }
      else { Copy-Item -LiteralPath $f $toolsDir -Force; Say "  $n -> $GpuRoot\tools\" }
    }
  }

  # ---- 7b. 清理本项目被取代的旧驱动库包（含上一个叠加包的 oem*.inf；只警告，不影响结果） ----
  Say-Step '=== 7b. old project driver-store packages'
  if ($reboot) {
    Say '  skipped (reboot pending: old driver-store packages are cleaned after the reboot completes)'
  } else {
    try { [void](Remove-OldProjectDrivers -DryRunOnly:([bool]$DryRun)) }
    catch { Say "  WARNING: old project driver-store cleanup: $($_.Exception.Message)" }
  }

  # ---- 8. UMD 日志清理（只警告，不影响结果） ----
  Say-Step "=== 8. old UMD logs ($UmdLogDir\d3d10umd-*.log, older than $UmdLogDays days)"
  $step = 'umd-logs'
  if ($Trusted) {
    Say '  not done: -Trusted fast overlay install skips old UMD log scan'
    $results['umd-logs'] = 'skipped (-Trusted)'
  } elseif ($OnlySet.Count -and ($OnlySet -notcontains 'kmd')) {
    # 几百个文件的扫一遍只为清理日志：这一轮 KMD 不装时留着，下一次装 KMD 时顺手做
    Say "  not done: -Only $($OnlySet -join ', '): the UMD log cleanup runs with the KMD step"
    $results['umd-logs'] = 'not done (KMD not selected)'
  } else {
    try { $results['umd-logs'] = Clear-UmdLogs } catch { Say "  WARNING: UMD log cleanup: $($_.Exception.Message)"; $results['umd-logs'] = "WARNING ($($_.Exception.Message))" }
  }
} catch {
  Say "FAILED: $($_.Exception.Message)"
  # install-gpu 的 wddm 分支按 Parameters\GpuDisplay 判 DisableAutoAcpiPostDeivce 的目标值（显示配置 0）；
  # 长期 GPU 显示要 0。任何一步抛错就停在那里，旧版本脚本或中断留下的 1 会留到下次开机（多出一台"微软基本显示"）。
  # 这里尽力写回 0，结果进日志。装前是 absent 也一样。
  if ($postWas -in @('0', 'absent', '1')) {
    if ($postWas -eq 'absent') { Say "  ${PostName} was absent before the install (the long-term GPU display wants 0): writing 0 back" }
    try { [void](Restore-PostSwitch 0) } catch { Say "  WARNING: write-back of ${PostName} threw: $($_.Exception.Message)" }
  }
  # 旧路径留下的设备已经动过（第 3 步装完驱动后停过）时，中间抛错可能让它们停在启用状态；按第 6 步的做法
  # 再停一次。驱动装失败时没动它们，旧路径原样保留。尽力而为，失败只记 WARNING，不改退出码。
  if ($displaysTouched -and -not $DryRun) {
    Say '  the old display path stays off: stopping its devices again'
    try { [void](Stop-OldDisplays -SkipIdd:$vmonInPkg) } catch { Say "  WARNING: could not stop the old display devices: $($_.Exception.Message)" }
  }
  if ($Order -contains $step -and -not $results.Contains($step)) { $results[$step] = "FAILED ($($_.Exception.Message))" }
  # 失败的组件的记录停在 installing，再运行时照装
  try { Set-RunRecord 'failed' } catch { Say "  WARNING: installed state not updated: $($_.Exception.Message)" }
  Set-HotUpdateRow $huNote
  Say-Step '=== result'
  Write-Results
  Say '  recovery without uninstalling: C:\rock5t\gpu\tools\resident-recover.ps1 -Mode status | umd-off | idd-disable (tools/README.md)'
  if ($logPath) { Say "log: $logPath" }
  if (-not $DryRun -and $InstalledState) { Say "installed state: $StatePath" }
  Unlock-Run
  Say 'RESULT: FAILED'
  exit 1
}
Set-RunRecord $(if ($reboot) { 'reboot-pending' } else { 'ok' })
Unlock-Run
Set-HotUpdateRow $huNote
Say-Step '=== result'
Write-Results
if ($logPath) { Say "log: $logPath" }
if (-not $DryRun) { Say "installed state: $StatePath" }
if ($DryRun) { Say 'RESULT: DRYRUN (nothing was changed)'; exit 0 }
if ($reboot) {
  Say "REBOOT REQUIRED (pnputil asked for it; not rebooting): $(if (Test-Path -LiteralPath 'C:\rock5t\tools\rock5t-boot.ps1') { 'C:\rock5t\tools\rock5t-boot.ps1 -Target windows   (a plain restart boots Armbian)' } else { 'restart Windows (if the board starts another system by default, choose Windows)' })"
  Say 'after the reboot run this command again with the same package: finished components are skipped, the rest is checked'
  Say 'RESULT: REBOOT PENDING (exit 3010)'
  exit 3010
}
Say 'RESULT: OK'
exit 0
