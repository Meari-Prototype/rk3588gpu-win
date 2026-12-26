# run-stage2-t4b.ps1：板上一键跑整套回归：前置 → 装包 → kmtprobe → kmtsmoke →
# FAULT_INJECT → counters 对账 → Vulkan 轮（含 V8 wgltri，-NoKhronos / V4w 按注册分支，
# 判 GPU 软件键）→ 驱动日志窗口（细化判据）→ 显示设备与 ICD 轮（S2～S7 + V9；没有 HDMI
# 显示驱动的安装）→ 汇总。样板 = run-stage2-t4b-mem.ps1（骨架与函数照抄；不带它的 Verifier 两段式、M 判据、
# Record-Alloc / Record-WalkVsLog / Record-StopCounters / Complete-VerifierRound）。
# 判据见 docs/testing/board/regression/testing.md。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-CONF-VRF
<#
.SYNOPSIS
  在板上（管理员 pwsh 7）：第 0 步基线（只读）→ 第 1 步装包（install-gpu.ps1，3010 即停）→ 第 2 步 kmtprobe
  enum/open/escctx/counters/alloc/alloc -Evict/walk -Va 0x200000/heap/state（MCDM 一律 -All）→ 第 3 步 kmtsmoke
  12 项 → 第 4 步 FAULT_INJECT（gpudiag engine fault 1 → kmtsmoke 预期 FAIL → resets+1 且 reason 1 → 恢复）→
  第 5 步 counters A/B 差值对账 → Vulkan ICD 轮（
  -NoVulkan 跳过；含 V8 wgltri，按 -GlExpect 判；-NoKhronos 跳 V1/V2、含 V9 系统 opengl32 轮）
  → 第 6 步 pnputil /restart-device 逼日志落盘 + 驱动日志窗口
  （细化判据，见 .DESCRIPTION）→ 接口级别一步：WDDM 级别与特性读数（日志级别对 -ExpectWddm，再存 kmtprobe wddmcaps /
  features）→ 显示设备与 ICD 轮（S2 设备状态、S4 enum、S5～S7 ICD 注册、V9；-NoDisp 跳过）→ 第 7 步汇总。每步 PASS/FAIL/INFO 写 <LogDir>\t4b-<时间>.txt，每条外部命令的完整输出存
  <LogDir>\t4b-<时间>-base\。退出码 = 失败步数。

.DESCRIPTION
  驱动日志文件不是实时的（样板 .DESCRIPTION"驱动日志文件"一段，run-stage2-t4b-mem.ps1:59-65）：GpuLog 只写内存环，
  调度轮末（≥ 1 s 限速）/ 看门狗 12 s / StopDevice 才落盘。第 6 步先 pnputil /restart-device（其 StopDevice 把环写进
  文件）再读窗口（Get-LogWindow：到第一块完整的 stop-device 计数为止，否则等下一次落盘，最多 -LogWaitSec）。
  kmtprobe 一律带 -All（MCDM compute-only 不在 D3DKMTEnumAdapters2 缺省枚举里），-Variant wddm 时不带；
  kmtsmoke / gpudiag.ps1 自己走 EnumAdapters3 能看到 compute-only，不加 -All（kmtsmoke 没有这个开关），gpudiag
  现版自动认出 MCDM，不要 -AdapterLuid。
  每次外部调用有超时（-KmtTimeoutSec，缺省 120 s；板上实测最长 -Kill 6 ≈ 20 s）：到时间结束它并记 FAIL"挂住"，
  脚本不跟着挂（样板 Invoke-Kmtprobe 的做法，泛化成 Invoke-Kmt）。整卡 TDR 把复位前打开的所有 hDevice 判
  DEVICE_REMOVED：3g / 3i / 4c 的 -Hang 之后 Start-Sleep 3 再跑下一条；4c→4d 之间的 sleep 用
  -FaultSettleSec（缺省 3）调（板上 TDR 更慢时调大）。本脚本不写注册表。
    Vulkan ICD 轮（计数对账之后、第 6 步之前；-NoVulkan 跳过记 INFO；包没有 vulkan\ 记 INFO skipped）。
           V1 install-vulkan.ps1 -VerifyOnly -Pkg <Package>\vulkan（第 1 步的 install-gpu 4b 已把 ICD 装到
           C:\rock5t\gpu\vulkan\，装后核对必须 exit 0）→ V2 注册表 64 位视图 HKLM\SOFTWARE\Khronos\Vulkan\Drivers 里
           C:\rock5t\gpu\vulkan\panfrost_icd.aarch64.json = REG_DWORD 0 → V3 vkmini --load-icd
           C:\rock5t\gpu\vulkan\vulkan_panfrost.dll（exit 0 且 RESULT load-icd=ok）→ V4 vkmini（过 loader；exit 0 且
           输出含 mali=<1..>）→ V5 PANVK_DEBUG=startup vkmini（exit 0）→ V6 vkcompute -t 10000，判据按 -VulkanExpect：
           enum = 只存档记 INFO（旧 mesa 包的状态：panvk_priv_bo abort，exit 10）；device = 输出的 in/during step '…' 不是
           vkCreateDevice 且 exit ≠ 10；compute = exit 0 且 RESULT 行 fail=0（gfx 档下 V6 也按 compute 判）→
           V7 vkgfx -t 10000（缺省 <Package>\vulkan\vkgfx.exe，-Vkgfx 覆盖；不存在 → INFO skipped——旧 mesa 包
           没有它）：-VulkanExpect gfx 时 exit 0 且 RESULT 行 fail=0 才 PASS，其它档只 INFO 存档。
           V8（zink GL 冒烟）wgltri.exe -t 20000（缺省 <Package>\vulkan\wgltri.exe；不存在 → INFO
           skipped）：-GlExpect pass 时 exit 0 且 RESULT 行 fail=0 且 renderer 含 'zink' 才 PASS，none（缺省）只存档记
           INFO（板上能不能建交换链未知，先用 none 档看结果）。
           V9（跑在显示设备与 ICD 轮的 ICD 子步之后）：wgltri 单独拷到一个干净目录（无 GL dll，不会 app-local），
           GL 只能走系统 opengl32。不再期望 GDI Generic（那是 HDC 归 display-only（KMDOD）适配器、
           UMOPENGLINFO 回空名）；现在 HDC 归 GPU 适配器，值写在它的软件键上。
           会话 0 的 V9 只存档记 INFO（呈现要会话 1），-Session1 的 V9 判渲染器含 zink（判定在
           Get-SystemGlVerdict），两者都不跟 -GlExpect。
           V9d / V10 / -Session1：-Session1 时 V9（判 renderer 含 zink）/ V9d（-diag 探针，
           INFO；note 记 hdc 适配器类型与 umopengl 原文）/ V10（
           <Package>\vulkan\wgltri.exe 全路径 app-local 双缓冲 -t 20000，同目录 Mesa opengl32.dll = V8 路线，工作目录
           vulkan\；-GlExpect pass 要 exit 0 + RESULT fail=0 + renderer 含 zink + 'present: SwapBuffers -> TRUE'，其它档
           INFO；会话 0 同款 SwapBuffers 失败，这才是有意义的呈现回归项）经一次性交互计划任务在会话 1 跑（Principal
           = 当前控制台用户、Interactive 不存密码、动作 cmd /d /v:on /c 重定向到 -base、finally 必 Unregister；没有控制台
           用户 / 注册失败 → INFO 不判）。判定在 Get-Session1Verdict。
           V11 / V11b：-Session1 再加两步，跑 <Package>\vulkan\vkswap.exe -show -frames 300 -size
           1920x1080。V11 判退出码 0、RESULT pass、设备级选路为 d3d11、没有链级退回行与每帧失败行、fps 不低于
           55，note 记 cpu_per_frame_ms / d3d11= / dcomp=；V11b 在命令前加 set MESA_VK_WSI_DEBUG=sw 再跑一次，
           判退出码 0、RESULT pass、选路行写 forces the software path。判定在 Get-VkswapPresentVerdict（纯函数）。
           WSI 的选路日志写在标准错误，与 vkswap 自己的行可能拼在同一行，所以按行内含 wsi: 匹配。V10 的 note
           另摘 zink 那次的 WSI 选路行。
           V12：-Session1 再一步，跑 <Package>\probe-x86\d3d11probe.exe -window 60 2（mcdm 变体或不带
           探针时记 INFO skipped）。判退出码 0、RESULT fail=0、探针自己的 UMD 日志有 path=gpu_copy_present_cb
           且没有 path=gdi_readback。探针日志取 C:\rock5t\tmp\d3d10umd-<pid>.log 里属于本次运行的段落
           （段落头 `=== log start:` 的 tick 不小于启动任务前取的 TickCount64，段头 process 是探针），
           只取本次任务开始之后最新的那份。选段在 Get-UmdLogSection、判定在 Get-WindowPresentVerdict（纯函数）。
           V16：-Session1 再一步，跑 d3d9probe -clear（可见窗口要交互桌面，所以在会话 1；探针取
           <Package>\d3d9probe.exe 或 <GpuRoot>\tools\d3d9probe.exe，没有探针或 mcdm 变体时记 INFO skipped——D3D9 的
           HAL 设备要 Display 类适配器）。cmd 行设 RK_UMD_ALLOW=d3d9probe.exe 放行探针进程（D3D9 照 D3D10/11 的
           同一份允许列表判）。判退出码 0、RESULT fail=0、TEST clear_red PASS（GetRenderTargetData 读回
           逐像素全红，读回判据本身）。判定在 Get-D3d9ClearVerdict（纯函数）。
           会话 0 的 V9 清环境照 V8；会话 1 的各步继承控制台用户的环境（计划任务不经 Invoke-Kmt，不清 VK_*），
           V17 / V18：-Session1 再两步，跑同一份探针的 -states（十七相状态读回）与 -query（六项查询），
           判退出码 0 与末行 RESULT fail=0；探针自己在每相读回比对，回归只判它自己的结论。判定在
           Get-D3d9FailZeroVerdict（纯函数）。
           V16～V18 的 RK_UMD_ALLOW 设在计划任务的 cmd 行上（与 V11b 的 MESA_VK_WSI_DEBUG 同法）。
           -NoKhronos：V1 / V2 记 INFO skipped；第 1 步的 install-gpu 带 -NoKhronos；
           V3 的 --load-icd 改用 <Package>\vulkan\vulkan_panfrost.dll（C:\rock5t\gpu\vulkan\ 已被清掉）。
           V4w（三级判，不按包判）：GPU 软件键有 VulkanDriverName（新包）→ 路径行含
           DriverStore\FileRepository\rk3588gpu.inf_ 且 mali == 1，Khronos 在时另要求 dup >= 1；GPU 键没有而 disp 键
           有（旧包）→ 按 disp 键同判并在结果行写明，不判失败；两边都没有 → Khronos Located >= 1 且 mali >= 1
           （dup 只进 note：渲染 INF 没有 C:\rock5t 行，新包恒 0，老包回跑 >= 1，不判以免
           误报）。opening device 行只进 note。每条走
           Invoke-Kmt（120 s 超时），存档
           install-vulkan-V1.txt / registry-V2.txt / vkmini-V3..V5.txt / vkcompute-V6.txt / vkgfx-V7.txt / wgltri-V8.txt；子进程环境清掉
           VK_DRIVER_FILES / VK_ICD_FILENAMES / VK_ADD_DRIVER_FILES / VK_LOADER_DRIVERS_SELECT|DISABLE /
           VK_INSTANCE_LAYERS / VK_LOADER_DEBUG / PANVK_DEBUG / MESA_LOG*（照 run-vulkan-board.ps1 00 步），V5 另设
           PANVK_DEBUG=startup。第 6 步判据不随 Vulkan 轮变：Vulkan 轮若带来新 E/W 行，按板上样本人工补白名单。
    OpenCL 轮（CMP-REG-ICD / CMP-CTS-PROBE / CMP-REG-ARCH；Vulkan 轮之后、第 6 步之前；-NoOpenCl 跳过记 INFO；
           包没有 opencl\ 记 INFO skipped）。步骤按被测模块的文档号记，同一个号可以记几行：
           CMP-REG-ICD：GPU 适配器软件键的两个 OpenCL 值（OpenCLDriverName / OpenCLDriverNameWow，类型
           REG_MULTI_SZ，路径在 %13% 的 rk3588gpu.inf_ 目录下且文件存在），外加 System32 与 SysWOW64 的
           OpenCL.dll 在不在（系统自带的加载器，只核在不在并记版本，不核内容）。
           CMP-CTS-PROBE：<Package>\opencl\clprobe-arm64.exe -icd <软件键里那个 RusticlOpenCL.dll>，判末行
           RESULT 的 fail=0。
           CMP-REG-ICD：clprobe-arm64 -loader，判 fail=0 且平台恰好一个、名字是 rusticl。
           CMP-REG-ARCH：clprobe-x64 -loader 判 fail=0 且模块行有 RusticlOpenCL_x64.dll；clprobe-x86 -loader 判
           fail=0 且模块行有 RusticlOpenCL_x86.dll。
           每步的原始输出存 -base；子进程环境清掉 OCL_ICD_FILENAMES 与所有 RUSTICL_*。判读只看 stdout 的
           TEST / RESULT / module 行：rusticl 的 BO cache 行写在标准错误，不影响结论（Invoke-Kmt 分开收）。
    显示设备与 ICD 轮（第 6 步之后、汇总之前；-NoDisp 跳过记 INFO；不再要求包里带 disp\）。
           显示设备：不存在（新 ACPI 表）→ PASS；存在且已停用（问题码 22，或 32 且 rk3588disp 的 Start = 4）→
           PASS；存在且启用 → FAIL。设备不存在不是错误。S4 kmtprobe enum -All → 存档 kmtprobe-S4.txt（display=1
           适配器出不出现只进 note，不判）。S5（按三级键判）：带着 ICD 注册的软件键上核
           四个值 + DriverStore 三件在位 + 路径含 rk3588gpu.inf_（回退包按 disp 键核 rk3588disp.inf_，结果行写明）→
           gpu-key-S5.txt（回退包 disp-key-S5.txt）；两把键都没有：只计算变体记 INFO（它按设计不注册），Display 类
           记 FAIL。S6：vkmini（VK_LOADER_DEBUG=driver）确认 ICD 来自 DriverStore（两把键都没有时改按
           Khronos 判）→ vkmini-S6.txt。S7：去 Khronos——板上
           install-vulkan -Uninstall → vkmini（有注册时 mali == 1 且 dup == 0；没有时只存档记 INFO）/ vkcompute /
           vkgfx（判据同 V6/V7 按
           -VulkanExpect）→ 缺省重装恢复；-NoKhronos 时不恢复。V9 紧随其后。
    显示路径。开头判本次开机走哪条路径并打一行（不占步骤号）：本次开机的 SystemStartOptions 按词含
           RKGPUDISPLAY，或 Parameters\GpuDisplay 非 0 → GPU 显示（GPU 内核驱动自己出显示），否则显示路径不对。
           判据写进 Get-DisplayPath（纯函数，单测直接喂板上原文）。回归只在 GPU 显示上跑：第 1 步的
           install-resident 只有 -Display gpu 一种装法；R1 / R9 按长期 GPU 显示判 GpuDisplay 非 0、
           DisableAutoAcpiPostDeivce = 0、HDMI 显示设备不存在或停用、虚拟显示器不存在、全停用或启用而未报屏；
           不调 resident-recover.ps1 启停虚拟显示器，也不重启 dwm；源数跑一次 kmtprobe enum 只记 INFO。
           开头取一次 S8 用的四项（GpuDisplay / DisableAutoAcpiPostDeivce / GPU 显示设备状态 / HDMI 显示设备在不
           在），结尾再取一次，前后必须相同（不同即 FAIL，记 S8）。不调 display-path.ps1，四项直接
           从注册表与设备状态读。旧路径只能经存档的回退包回去，回归不再切显示路径。
    视频轮（步骤号按被测模块的文档号记为 VID-TEST-APPS；显示设备轮之后、汇总之前；只在给 -Video 时运行，
           不给时记一行 INFO "video round not requested (-Video not given)"）。以子进程运行
           pwsh -NoProfile -File <Package>\vid-regress.ps1 -Package <Package> -GpuRoot <GpuRoot>
           -LogDir <-base 目录>\vid-regress（-VideoD3d12 加 -D3d12Video，-VideoHmft 加 -Hmft），超时 1800 s，
           到时结束整个进程树。只记一行：退出码 0 且标准输出最后一个非空行是 "RESULT: PASS" 判 PASS，否则 FAIL；
           说明写退出码、最后一行与 vid-regress 各 [FAIL] 行的步名。各步的明细在 vid-regress 自己的日志目录里，
           不搬进本汇总表。包里没有 vid-regress.ps1 时记 INFO skipped。放在第 6 步的日志窗口之外：它的故障一步
           会在内核日志里写 E 行与复位行，放在窗口里会改变第 6 步的判据。
     D3D12 轮（步骤号按被测模块的文档号记为 D12-TEST-REG；视频轮之后、汇总之前；只在给 -D3d12 时运行，
            不给时记一行 INFO "d3d12 round not requested (-D3d12 not given)"）。以子进程运行
            pwsh -NoProfile -File <Package>\d12-regress.ps1 -Package <Package> -GpuRoot <GpuRoot>
            -LogDir <-base 目录>\d12-regress -All（给了 -D3d12Modules 时改给 -Modules <号,…>，给了 -D3d12Suite 时
            另给 -Suite <目录>），超时 3600 s，到时结束整个进程树。只记一行：退出码 0 且标准输出最后一个非空行
            以 "RESULT: PASS" 开头判 PASS，否则 FAIL；说明写退出码、最后一行与 d12-regress 各 [FAIL] 行的组名。
            各组明细在 d12-regress 自己的日志目录里，不搬进本汇总表。包里没有 d12-regress.ps1 时记 INFO skipped。
            放在第 6 步的日志窗口之外：hang 组与测试集一步的复位会在内核日志里写 E 行与复位行，放在窗口里会
            改变第 6 步的判据。

  步骤与判据（一步 FAIL 不停继续往下；3010 即停；未预期异常 → ABORTED + 一条 FAIL）。前置 =
  管理员 + <Package>\<variant>\*.inf + install-gpu.ps1 + 三件工具 + 设备 ACPI\RKCP3005\0 在（PC 上误跑在任何改动
  之前就停；日志目录在前置通过后才建）。
    第 0 步  基线（只读）：Save-State -> state-before.txt；verifier /query 是否在核 rk3588gpu.sys（INFO）；
           DisableAutoAcpiPostDeivce 当前值；驱动日志长度。
    第 1 步  装包 install-gpu.ps1 -Variant <v> -PackageDir <Package> -GpuRoot <GpuRoot>（子进程 pwsh -File）；3010 =
           reboot pending → 即停；装后 Wait-DevOk：设备 OK 且类 = ComputeAccelerator（mcdm）/ Display（wddm）且
           DriverVersion == 包 INF 的 DriverVer；失败 → 记 FAIL、跳过第 2～6 步直接汇总；-SkipInstall 只核版本；
           装后记 Get-LogOffset（第 6 步从这里摘）。-Resident 时改跑 install-resident.ps1 -Display gpu：原地升级
           （GPU 驱动更新并重启设备），装后核设备 OK、类与版本，版本不符记 FAIL；-SkipInstall 仍优先，只核版本。
           没有旧路径的 -Display legacy 分支（那个值直接报错并指向回退包）。
    第 2 步  kmtprobe：2a enum、2b open、2c escctx、2d counters（= counters-A，对账基线）、2e alloc、2f alloc
           -Evict、2g walk -Va 0x200000（内核预留区起点；只记 INFO 存档，人工看 lvl 2 idx 0 是否落
           KMD L1）、2h heap、2i state、2j alloc -Flags nocpu（防止无 CPU 访问的分配被误判，M10 skipped=nocpu）、
           2k alloc -Protection write（防止 Protection.Execute 不生效，M20 xn_bit 期望 xn=3；对照 2e 缺省 xn=0）。
           判据：退出码 0 且末行 RESULT 判为 PASS（计数写法 pass ≥ 1、fail = 0、exit = 0；pass = 0 是一项都没判，
           如没认出我们的适配器 → FAIL；口径见 Get-KmtResultVerdict）；Note 摘 FAIL 行（≤ 3 条）。
           2a / 2b 的形态只看 render / display / soft / 版本：源数只打 INFO
           （系统在两条路径的所有适配器上都报 0）。
    2m  d3d11probe + UMD 日志（mcdm 变体跳过记 INFO——D3D11 要 Display 类
           适配器）。缺省套两条路径、开关两态都跑，判末行 RESULT fail=0 且 fl=<缺省档>：两个功能等级关闭文件都不在是
           11_1，C:\rock5t\rk_umd_fl11_off.txt 在是 10_1，C:\rock5t\rk_umd_fl111_off.txt 在是 11_0（两个都在时 fl11
           那个先起作用）。D3D11.1 接口
           缺省开：板上有 C:\rock5t\rk_umd_d3d11_off.txt 才按关判，否则按开判。UMD 日志（探针自己那份 +
           dwm 那份在场时）按这个状态判：开 = reporting 7 versions 与 Interface=0x000b000f（接口档 111），或
           reporting 12 versions 与 Interface=0x000b0027（缺省接口档 26；11.0 的两个接口不报）、
           'd3d11: runtime accepted the D3D11.1 DDI device'，没有 'd3d11 switch: off' 行；关 = 'd3d11 switch: off'
           行在场、其余 D3D11.1 行一种都不出现、reporting 6 versions、Interface=0x000a000a、"runtime accepted
           the FL 10_1 device"（除开关行外与 10.1 包逐行相同的自动核对，逐行 diff 另拿两包存档人工做）。另跑
           -d3d111：开时判四项 TEST 各 1 次 PASS（判定接在明细行尾，按行尾匹配，不用行首锚——RESULT 行独占一行）
           + 同样的 RESULT 判据；关时只存档记 INFO（10.1 接口上的表现是上板基线）。判据在
           Get-D3d11UmdVerdict / Get-D3d11ProbeVerdict，纯函数；d3d11probe 缺了整步记 INFO（mcdm 包不带它）。
    2n  拒绝名单三判据（mcdm 变体与缺探针时跳过记 INFO，同 2m）。缺省放行后 D3D 用户态驱动只拦
           RK_UMD_DENY 拒绝名单里的进程。三个判据：① 缺省进程放行——2m 缺省套那轮探针自己的 UMD 日志有
           'ACCEPT process d3d11probe.exe (default)'；② 点名拒——设 RK_UMD_DENY=d3d11probe.exe 再跑一次探针，
           判设备建不出（RESULT fl=none、exit=1，板上原样：0x887a0004 三个功能等级全拒）且 UMD 日志有
           'REFUSE process d3d11probe.exe (deny: env)'、没有 ACCEPT 行；③ `*` 拦全部——设 RK_UMD_DENY=* 同判
           （deny: env）。三判据都只读探针进程自己、本次运行的段落：同一 pid 的文件里可能有别的进程（例如系统的
           DXGI 适配器缓存程序 dxgiadaptercache.exe，它按缺省放行）或上一次开机的段落，都不计入。判定在
           Get-DenylistVerdict，纯函数。
    2p  功能等级四轮（D3D11 回归；mcdm 变体与缺探针时跳过记 INFO）。每轮只设探针进程的环境变量：
           缺省（RK_UMD_FL11 与 RK_UMD_FL111 都不设）：缺省套请求 11_0，判末行 RESULT fail=0 与 fl=11_0，
           用户态日志的"运行时认下"等级行（CreateDevice: device pipeline level …）不低于 11_0；再跑
           -rep -fmt -f111 -fl 11_1，判 fail=0 与 fl=11_1，日志的等级行不低于 11_1；SKIP 只许两个 16 位格式项（fmt_16bpp_rt5551、fmt_16bpp_rt4444；白名单只在参照侧
           缺支持位时用到，探针那时才记 SKIP，WARP 报全位、两项 PASS）；日志的等级行（CreateDevice）来源须是
           default；-tess 也在这一轮跑，判 fail=0、skip=0（六项细分失败在 30.0.1108.649 起全过，见
           docs/d3d11/tessellation/tess-gs-so/testing.md；整组 SKIP 说明两个阶段没有建成，不能当通过）。
           退到 10_1（RK_UMD_FL11=0）：缺省套在 10_1 驱动上建不出 11_0 设备，设备项不计；判日志的档位行
           （GetCaps）最高档 10_1、来源 env RK_UMD_FL11=0。退到 11_0（RK_UMD_FL111=0）：缺省套判 fail=0、
           fl=11_0 与认下的等级行不低于 11_0，档位行最高档 11_0、来源 env RK_UMD_FL111=0。测试开关（RK_UMD_FL11=1）：
           -cs、-uav 与 -pipe 判 fail=0、fl=11_0 与认下的等级行不低于 11_0；-rep -fmt -f111 -fl 11_1 判 fail=0、fl=11_1
           与认下的等级行不低于 11_1；-opt -fl 11_1 判 fail=0、fl=11_1 与认下的等级行不低于 11_1，不许
           SKIP（opt_vprt_ds 的例外已删，见 docs/d3d11/optional/vp-rt-index/board-checks.psd1 的 opt 切片
           pass=26 fail=0 skip=0）；-tess 同缺省轮。平铺组（-tile）由中模块的完整回归脚本
           tools\board\d11-opt-regress.ps1 跑，不在这条回归里。放行靠 RK_UMD_ALLOW=fl11probe.exe（不改内置名单）。
           探针不在包里时整步记 INFO，不判失败。
           判定在 Get-Fl11LevelRowFacts / Get-Fl11LevelSourceVerdict / Get-Fl11ProbeVerdict /
           Get-Fl11TessVerdict，纯函数。
    第 3 步  kmtsmoke：3a -DryRun；3b/3f/3h/3j/3l 正常（-Timeout 5000）；3c -Submits 16；3d -Contexts 8 -Submits 16；
           3e -Fault -GroupState（不给 -Timeout）；3g -Hang -HoldMs <HoldMs>（-Timeout 10000）；3i -Hang -Contexts 4
           -HoldMs <HoldMs> -GroupState（-Timeout 10000）；3k -Kill 6 -Contexts 8 -Submits 16。判据：全部 = 退出码 0
           且 RESULT PASS；3e 另要 SMOKE-18 PASS + SMOKE-32 PASS；3g 另要 SMOKE-18/19 PASS（19 带 verdict=alive）
           + ≥ 1 行 SMOKE-30；3i 再要 SMOKE-17 PASS；3k 要 SMOKE-29 PASS 且 kill_balance 按数值判过（新路径带
           -KillSharedCounters：dwm 在 GPU 上合成，建删差值只记 INFO，destroyed == freed 仍判；判据在
           Get-KillBalanceVerdict，纯函数）；3g/3i 之后 Start-Sleep 3；Note 摘 18/19/17/29 行与
           wait_from_cpu 的毫秒数。
    第 4 步  FAULT_INJECT（-SkipFaultInject 跳过记 INFO）：4a engine info 解析 'resets <N0>'；4b engine fault 1（判
           'engine fault: OK' 且 reason 行含 '1 ('）；4c kmtsmoke -Timeout 10000 只记 INFO（预期 RESULT FAIL：fence
           不推进 → VidSch TDR ≈ 2.2 s 原因 1）；Start-Sleep 3；4d engine info 判 resets == N0+1 且 last reason 1，
           EngineReset=1 时另记 'engine resets' 的次数（INFO，期望比第 0 步的基线多 2：3g/3i 各一次）；
           4e kmtsmoke 正常链判 PASS。gpudiag 走 Invoke-Tool 子进程（pwsh -NoProfile -File）。
    第 5 步  counters 对账：counters-B vs counters-A 的差值判 alloc created == destroyed == freed、kobj_map ==
           kobj_unmap（paging_ext）、ddi CREATECONTEXT/CREATEDEVICE/CREATEPROCESS 各自 == DESTROY*；不平衡 → FAIL
           列出哪个键差多少；全部差值行打进 t4b 日志。新路径：dwm 在 GPU 上合成，回归中途的超时恢复会让
           它重建设备与分配，created/destroyed、kobj、上下文、设备四对只记 INFO（打出差值），已销毁 == 已释放与
           CREATEPROCESS == DESTROYPROCESS 仍判（判据在 Get-CounterVerdict，纯函数）。
    第 6 步  pnputil /restart-device + Wait-DevOk（逼 StopDevice 落盘）→ Get-LogWindow（第 1 步记的偏移）→ 全文
           kernel-log-window.txt + 按 $ReKeys 筛 kernel-log-keys.txt（≤ 200 行进 t4b 日志）→ Get-LogJudge 细化判据
           （见下）。窗口不完整 → 判据项退 INFO；之后 kmtsmoke 正常链记 alive 一行（判 PASS）；
           state-after.txt 在这里存。判据（期望值不写死：FAULT_INJECT 跳过时 reason 1 / ping timeout / 4c 的 TDR
           不期望；Display 轮真跑过 -Fault / -Hang 时对应计数 +1）：① pre-reset (reason 8) 恰 2（+D）条、groups
           lost 1+4（+1）（新路径上改判"不少于"：dwm 的组也在这几次复位里）、逐组行 culprit == 2（+D）且
           innocent == 3（新路径上"不少于 3"）；挂死组可能在复位前已被挂起扣下，记不在槽的 held-mid-packet 行，
           所以判 culprit + held-mid-packet == 2（+D）；held-unstarted 不期望；
           ② pre-reset (reason 1) 恰（未跳 4 时）1 条且含
           'no terminate: FW unresponsive'；③ E 行白名单按次数判：'E mmu: AS. fault status=' 与 'E vm: unhandled
           page fault' 各 1（+D）、'E tdr: ResetFromTimeout' 2+（4c）+（D hang）、'E reset: ping timeout'（4b）；
           白名单外任何 E 行 → FAIL 整行打印；④ TDR 对账：'E tdr: ResetFromTimeout' 行数 == 同上期望；⑤ 'W ddi:
           create context …QueueCount' 拒绝行（3k 子进程被拒的签名，02 8498 那类失衡的日志面）== 0，否则 FAIL；
           ⑥ W 行只数记 INFO，白名单外（QAI 0xc00000bb type 24/25/26/47、BuildPagingBuffer 0xc01e0001、预留项行、
           tdr:/sched:/pagefault:/retire:/fw:/mcu:/engine_ctl:、ResetEngine 之外）的 W 打印不判；
           ⑦ 'hard reset <n>' 值、按 VM 杀组（'sched: group <n> on faulting VM <n>: FATAL_FAULT'，只在真页错误后出现）行数、预留项重链接（relink l2）行数记 INFO。
           EngineReset=1 时 3g/3i 不整卡复位，判据换成：① 里 reason 8 必须 0 条，改判
           'ResetEngine node 0: done' 与 'engine-reset group … culprit' 各 == 2（+D）、'aborted' 行 0 条；③④ 的
           'E tdr: ResetFromTimeout' 只剩 4c；另判 'ResetEngine' 的状态 W 行只在 4c 出现且含 'engine faulted (reason 1)'——
           按超时恢复的次数判：只数 W 级行，D 级的 'same condition, occurrence #2' 与两条 W ddi 不另计
           （关时不另判这两项，仍只计入 W 行总数，步骤数与改动前相同）。
    3m     kmtsmoke -Timeout 10000 -Hang -Bystanders 3：在第 6 步取完日志窗口之后跑，它的复位不落进
           第 6 步的窗口（否则开关关时 reason 8 会多一条，判据就不再逐字相同）。K 个旁观者各用自己的设备，挂死前后
           各提交一次正常流。判据按 EngineReset 开关选：开 = bystanders_alive=3/3、RESULT PASS、无
           alive=0 行；关（对照）= 0/3、每个旁观者 alive=0 且 reason=device_removed、RESULT INFO（工具此时按设计
           退出 1，判据不看退出码）。开关取 Parameters\EngineReset 与日志里 'start device: engine reset <0|1>'
           核对，两者不一致 → 这一步 FAIL。判据在 Get-BystanderVerdict（纯函数）；之后 Start-Sleep 3。
    接口级别一步：WDDM 级别与特性读数（在第 6 步的窗口之后、3m 之前）：另取设备重启之后那一段日志（同一个起点、
           Get-LogWindow 的 Nth = 2，所以不停在 stop 计数块），判 `loaded` 行与 `start device:` 行的级别 == -ExpectWddm
           （缺省 3.0；两行都没有时只记 INFO 并写出等待上限，两行不一致或有一行不等判 FAIL，判定在 Get-WddmLevelVerdict，
           纯函数）。再跑两条只读 kmtprobe 并存档：`wddmcaps` → kmtprobe-wddmcaps.txt
           （2.7 / 2.9 / 3.0 / 3.1 四代能力结构逐位打印）、`features` → kmtprobe-features.txt（D3DKMTIsFeatureEnabled
           查驱动类特性 0～5、31～37）。两条都判退出码 0 且末行 `RESULT` 不是 FAIL（探针自己的查询失败已记 FAIL 行）。
    第 7 步  汇总表 + RESULT: PASS (0 failed step(s)) | FAIL (n failed step(s)) | STOPPED (停的原因：装包回 3010）；退出码 =
           失败步数，STOPPED 为 1（判定在 Get-RunVerdict，纯函数）。
    -Resident（常驻配置：wddm + DriverStore UMD，dwm 在 GPU 上合成）：隐含 -Variant wddm；
           第 1 步改跑包根 install-resident.ps1 -Display gpu（同包已装的组件自动跳过，3010 即停；只有这
           一种装法）。第 1 步之后 R1 按长期 GPU 显示判一次：GpuDisplay 非 0、DisableAutoAcpiPostDeivce = 0、
           HDMI 显示设备不存在或停用、虚拟显示器不存在、全停用或启用而未报屏；按当前在场的 PnP Monitor 的固定
           ContainerId 认 RK3588IDD 报出的显示器，未知状态不判通过。不动设备、不结束 dwm（dwm 在 GPU 上合成，
           持有 rk3588gpu_umd.dll 是正常状态）。载入进程按拒绝名单制判：dwm 不要求是唯一
           载入者（缺省放行，Explorer / 搜索等都会载入），载入清单只记 INFO；拒绝名单
           <包>\wddm\rk_umd_deny.txt 里的进程载入 rk3588gpu_umd.dll 才算失败（它们应走 WARP）；源数跑一次
           kmtprobe enum 只记 INFO（板上两条路径都是 0）。第 6 步的日志偏移在 R1 之后重取。跑完（finally 里，失败 /
           中止也跑）R9 用同一组判据再判一次，另核 GPU 设备 OK、类 Display、版本 == 包；不启用虚拟显示器、不
           重启任何设备。常驻状态下跑不了的项：dwm 在 Mali 上合成时的 TDR / 计数对账，由 IDD 上板专项（Linkr）覆盖。
  -DryRun / -WhatIf：只做前置检查（不通过也只打印）并打印每一步要跑的命令行（含 -All 与否、超时值），不装包、
  不跑任何工具、不建目录、不写文件，退出码 0。板上访问约定（见 tools/README.md）：在包目录里跑：
    pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本>
.PARAMETER Package          驱动包目录（tools\build.ps1 的输出：wddm\、mcdm\ 两套变体 + install-gpu.ps1 + gpudiag.ps1 +
                            kmtprobe-arm64.exe + kmtsmoke-arm64.exe；没有 disp\，idd\ 只在 -WithIdd 时出）。
.PARAMETER Variant          mcdm（缺省，主变体）或 wddm（Display 类）。
.PARAMETER SkipInstall      包已装过：跳过 install-gpu.ps1，只核设备 DriverVersion == 包版本。
.PARAMETER SkipFaultInject  跳过第 4 步（FAULT_INJECT），记 INFO。
.PARAMETER NoVulkan         跳过 Vulkan ICD 轮，记 INFO；缺省跑（包没有 vulkan\ 时该轮记 INFO skipped）。
.PARAMETER NoKhronos        整轮不带 Khronos——第 1 步的 install-gpu 透传 -NoKhronos（4b 跳过 + 清掉板上
                            已有的 Khronos 注册），V1 / V2 记 INFO skipped，显示设备与 ICD 轮的去 Khronos 子步跑完不重装。
.PARAMETER NoDisp           跳过显示设备与 ICD 轮，记 INFO；缺省跑（S2 / S4～S7 / V9）。
.PARAMETER NoOpenCl         跳过 OpenCL 轮（CMP-REG-ICD / CMP-CTS-PROBE / CMP-REG-ARCH），记 INFO；缺省跑
                            （包没有 opencl\ 时该轮记 INFO skipped）。
.PARAMETER Session1         V9 / V9d / V10 改在会话 1（交互）跑——一次性计划任务（Principal = 当前控制台登录
                            用户、LogonType Interactive、不存密码，动作 cmd /c 重定向到 -base 里的输出文件，Start 后
                            轮询到结束或超时，finally 必 Unregister，任务名 rock5t-t4b-<时间戳>）。V9 = 干净目录单拷
                            wgltri -t 20000（系统 opengl32；判渲染器含 zink，不看 -GlExpect——不再期望
                            GDI Generic 已作废）；
                            V9d = wgltri -diag（INFO 存档，note 记 hdc 适配器类型与 umopengl 原文，判读表见
                            见 V9d 一段）；V10 = <Package>\vulkan\
                            wgltri.exe -t 20000（app-local 双缓冲，SwapBuffers 呈现；-GlExpect pass 要 exit 0 +
                            RESULT fail=0 + renderer 含 zink + present: SwapBuffers -> TRUE，其它档 INFO；note 摘 present:
                            行、RESULT 与 WSI 选路行）。另有 V11 / V11b：<Package>\vulkan\vkswap.exe -show
                            -frames 300 -size 1920x1080（V11 要 exit 0 + RESULT pass + 设备级选路 d3d11 + 没有链级
                            退回行与每帧失败行 + fps >= 55；V11b 加 MESA_VK_WSI_DEBUG=sw，要 exit 0 + RESULT pass +
                            选路行写 forces the software path）。另有 V12：<Package>\probe-x86\d3d11probe.exe
                            -window 60 2（要 exit 0 + RESULT fail=0 + 探针 UMD 日志有 path=gpu_copy_present_cb、
                            没有 path=gdi_readback）。另有 V16：d3d9probe -clear（要 exit 0 + RESULT fail=0 +
                            TEST clear_red PASS，读回全红；RK_UMD_ALLOW=d3d9probe.exe 在 cmd 行放行）。另加
                            V17 / V18：同一份探针的 -states 与 -query（都要 exit 0 + RESULT fail=0）。缺省（关）：
                            V9 照旧在会话 0 跑只存档记 INFO（不判），V9d / V10 / V11 / V11b / V12 / V16～V18 不跑。
                            没有控制台用户 / 注册失败 / 超时 → 各步记 INFO 写明原因，不判 FAIL。
.PARAMETER VulkanExpect     V6 vkcompute 的判据：enum（缺省，只存档记 INFO）/ device（failed step 不是
                            vkCreateDevice 且 exit ≠ 10）/ compute（exit 0 且 RESULT fail=0）/ gfx（= compute 档
                            判 V6，另要 V7 vkgfx exit 0 且 RESULT fail=0；V7 在其它档只 INFO 存档）。
.PARAMETER GlExpect         V8 / V10 wgltri 的判据：none（缺省，只存档记 INFO）/ pass（exit 0 且 RESULT
                            fail=0 且 renderer 含 zink 才 PASS；-Session1 的 V10 另要 present: SwapBuffers -> TRUE）。
                            V8 / V10 都是 app-local GL dll；V9（系统 opengl32）不跟本开关：-Session1 时恒判渲染器含
                            zink，会话 0 只存档记 INFO。
.PARAMETER Vkmini / Vkcompute / Vkgfx   Vulkan 轮用的测试程序；缺省 <Package>\vulkan\vkmini.exe / vkcompute.exe /
                            vkgfx.exe。
.PARAMETER HoldMs           -Hang 系列的 -HoldMs（0..60000，缺省 3000）：TDR 之后组在槽上多留一会。
.PARAMETER FaultSettleSec   4c（fault 后的 kmtsmoke）与 4d（resets 核对）之间的等待秒数（0..120，缺省 3）：等
                            VidSch TDR 落定；板上 TDR 更慢时调大。
.PARAMETER Kmtprobe / Kmtsmoke / Gpudiag / GpuRoot / LogDir
                            工具路径缺省 <Package>\kmtprobe-arm64.exe / kmtsmoke-arm64.exe / gpudiag.ps1，再
                            <GpuRoot>\tools\；GpuRoot = 板上工作目录（缺省 C:\rock5t\gpu）；LogDir = 日志目录。
.PARAMETER Resident         在常驻配置上跑（见 .DESCRIPTION 的 -Resident 段）；包里要有 install-resident.ps1（resident-recover.ps1 不再调用，留着只是包内容兼容）。
.PARAMETER KmtTimeoutSec / LogWaitSec / DryRun
                            每次工具调用的超时（秒，缺省 120）/ 等日志落盘的上限（秒，缺省 20）/ 只打印步骤不执行。
.PARAMETER ExpectWddm        内核日志里 `loaded` 行与 `start device:` 行应报的接口级别（2.7、2.9、3.0、3.1、3.2，
                            缺省 3.0，与出包脚本和工程文件的缺省一致）。两行都没有时那一步只记 INFO。
.PARAMETER Video            在显示设备轮之后运行视频轮（包根的 vid-regress.ps1，见 .DESCRIPTION 的视频轮一段）。
                            缺省不运行，记一行 INFO。
.PARAMETER VideoD3d12       视频轮另带 -D3d12Video（D3D12 视频各组）。要同时给 -Video。
.PARAMETER VideoHmft        视频轮另带 -Hmft（驱动包里的硬件编码 MFT）。要同时给 -Video。
.PARAMETER D3d12            在视频轮之后运行 D3D12 一轮（包根的 d12-regress.ps1，见 .DESCRIPTION 的 D3D12 轮一段）。
                            缺省不运行，记一行 INFO。
.PARAMETER D3d12Modules     D3D12 轮的 -Modules（大、中、小模块号都收，小模块号取前两段；逗号分隔）。不给时用 -All。
                            要同时给 -D3d12。
.PARAMETER D3d12Suite       D3D12 轮另带 -Suite <测试集目录>（再按组运行 vkd3d-proton 的测试集）。要同时给 -D3d12。
#>
#Requires -Version 7.0
[CmdletBinding(SupportsShouldProcess = $true, PositionalBinding = $false)]
param(
  [Parameter(Mandatory)][string]$Package,
  [ValidateSet('mcdm', 'wddm')][string]$Variant = 'mcdm',
  [switch]$SkipInstall,
  [switch]$SkipFaultInject,
  [switch]$NoVulkan,
  [switch]$NoKhronos,
  [switch]$NoDisp,
  [switch]$NoOpenCl,
  [switch]$Session1,
  [switch]$HwSch,
  [ValidateSet('enum', 'device', 'compute', 'gfx')][string]$VulkanExpect = 'enum',
  [ValidateSet('none', 'pass')][string]$GlExpect = 'none',
  [ValidateSet('2.7', '2.9', '3.0', '3.1', '3.2')][string]$ExpectWddm = '3.0',   # 与出包脚本、工程文件的缺省一致
  [ValidateRange(0, 60000)][int]$HoldMs = 3000,
  [ValidateRange(0, 120)][int]$FaultSettleSec = 3,
  [string]$Kmtprobe = '',
  [string]$Kmtsmoke = '',
  [string]$D3d11probe = '',
  [string]$D3d9probe = '',
  [string]$Fl11probe = '',
  [string]$Gpudiag = '',
  [string]$Vkmini = '',
  [string]$Vkcompute = '',
  [string]$Vkgfx = '',
  [string]$GpuRoot = 'C:\rock5t\gpu',
  [string]$LogDir = '',
  [ValidateRange(10, 3600)][int]$KmtTimeoutSec = 120,
  [ValidateRange(0, 300)][int]$LogWaitSec = 20,
  [switch]$Resident,
  [switch]$Video,
  [switch]$VideoD3d12,
  [switch]$VideoHmft,
  [switch]$D3d12,
  [string]$D3d12Modules = '',
  [string]$D3d12Suite = '',
  [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$DryRun = [bool]$DryRun -or [bool]$WhatIfPreference
# -Resident = 常驻配置（wddm 变体）；显式给 -Variant mcdm 是自相矛盾
if ($Resident) {
  if ($PSBoundParameters.ContainsKey('Variant') -and $Variant -ne 'wddm') { throw '-Resident runs on the resident config = the wddm variant: drop -Variant mcdm' }
  $Variant = 'wddm'
}
# 视频轮的两个附加开关只修饰视频轮；单独给出而没有 -Video 时什么都不会运行，按参数错误停下。
if (($VideoD3d12 -or $VideoHmft) -and -not $Video) { throw '-VideoD3d12 / -VideoHmft only add steps to the video round: give -Video as well' }
# D3D12 轮的两个选择参数只修饰 D3D12 轮；单独给出而没有 -D3d12 时什么都不会运行，按参数错误停下。
if (($D3d12Modules -or $D3d12Suite) -and -not $D3d12) { throw '-D3d12Modules / -D3d12Suite only select what the d3d12 round runs: give -D3d12 as well' }
$VidRegressScript = Join-Path $Package 'vid-regress.ps1'          # 视频轮：tools\build.ps1 把 tools\board\vid-regress.ps1 放进包根
$VidTimeoutSec = 1800                                            # 全程预计 6～8 分钟，两个可选步各约 1 分钟；留足余量
$D12RegressScript = Join-Path $Package 'd12-regress.ps1'          # D3D12 轮：tools\build.ps1 把 tools\board\d12-regress.ps1 连同两张表放进包根
$D12TimeoutSec = 3600                                            # 26 个探针组加测试集，hang 组要等整卡复位；留足余量
$ResidentScript = Join-Path $Package 'install-resident.ps1'
# R1 / R9 不再调用 resident-recover.ps1；包里有它只算内容兼容，不作为前置条件。
$script:ResidentQuiesced = $false
$InstanceId = 'ACPI\RKCP3005\0'
$GdKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
$PostSwitch = 'DisableAutoAcpiPostDeivce'                   # 拼写照 dxgkrnl 二进制
$VariantInfo = @{
  mcdm = @{ Inf = 'mcdm\rk3588gpu-mcdm.inf'; Class = 'ComputeAccelerator'; All = $true }
  wddm = @{ Inf = 'wddm\rk3588gpu.inf';      Class = 'Display';            All = $false }
}
$ReKeys = 'tdr:|reset:|FromTimeout|sched: pre-reset|sched: post-reset|engine_ctl|faulted|fault flag|cru:|FATAL_FAULT|\] E |\] W |relink l2'   # log.c line format "[sssss.uuuuuu] L message"
# Vulkan ICD 轮的常量；C:\rock5t\gpu\vulkan\ 与注册表值名 = install-vulkan.ps1 的板上约定
$VkRegSub = 'SOFTWARE\Khronos\Vulkan\Drivers'
$VkIcdJson = 'C:\rock5t\gpu\vulkan\panfrost_icd.aarch64.json'   # = install-vulkan.ps1 写的注册表值名（64 位视图）
$VkIcdDll = 'C:\rock5t\gpu\vulkan\vulkan_panfrost.dll'          # = ICD JSON 的 library_path
$VkStripVars = @('VK_DRIVER_FILES', 'VK_ICD_FILENAMES', 'VK_ADD_DRIVER_FILES', 'VK_LOADER_DRIVERS_SELECT', 'VK_LOADER_DRIVERS_DISABLE',
  'VK_INSTANCE_LAYERS', 'VK_LOADER_DEBUG', 'PANVK_DEBUG', 'MESA_LOG', 'MESA_LOG_LEVEL', 'MESA_LOG_FILE')   # run-vulkan-board.ps1 00 步同款
$VkPkgDir = Join-Path $Package 'vulkan'
$VkInstScript = Join-Path $VkPkgDir 'install-vulkan.ps1'
# -NoKhronos 时第 1 步的 install-gpu 已用 install-vulkan -Uninstall 删掉 C:\rock5t\gpu\vulkan\，
# V3 的 --load-icd（直接加载 dll、不过 loader）改从包里 vulkan\ 的同一个 dll 加载，否则必 FAIL
if ($NoKhronos) { $VkIcdDll = Join-Path $VkPkgDir 'vulkan_panfrost.dll' }
$VkminiExe =if ($Vkmini) { $Vkmini } else { Join-Path $VkPkgDir 'vkmini.exe' }
$VkcomputeExe = if ($Vkcompute) { $Vkcompute } else { Join-Path $VkPkgDir 'vkcompute.exe' }
$VkgfxExe = if ($Vkgfx) { $Vkgfx } else { Join-Path $VkPkgDir 'vkgfx.exe' }
$WgltriExe = Join-Path $VkPkgDir 'wgltri.exe'                       # V8 zink GL 冒烟（app-local opengl32.dll）
$VkswapExe = Join-Path $VkPkgDir 'vkswap.exe'                       # V11/V11b Vulkan 呈现（WSI 选路日志在标准错误）
# OpenCL 轮（CMP-REG-ICD / CMP-CTS-PROBE / CMP-REG-ARCH）：探针在包根 opencl\（tools\build.ps1 的 3b 段拷进去）。
# 加载器用 Windows 自带的那两份，驱动包不带：只核在不在并记版本，不核内容。
$ClPkgDir = Join-Path $Package 'opencl'
$ClArmProbe = Join-Path $ClPkgDir 'clprobe-arm64.exe'
$ClX64Probe = Join-Path $ClPkgDir 'clprobe-x64.exe'
$ClX86Probe = Join-Path $ClPkgDir 'clprobe-x86.exe'
$ClSysLoader = 'C:\Windows\System32\OpenCL.dll'                     # ARM64X：原生与 x64 模拟进程都用它
$ClWowLoader = 'C:\Windows\SysWOW64\OpenCL.dll'                     # x86 加载器
$ClRegValues = @('OpenCLDriverName', 'OpenCLDriverNameWow')         # Gpu_Software_AddReg 的两个值，REG_MULTI_SZ
$DispInstanceId = 'ACPI\RKCP3006\1'                                 # S2 / R1：HDMI 显示设备（Display 类 display-only 骨架）
# 判显示路径的三处材料（与驱动同源）
$BootMarker = 'RKGPUDISPLAY'                                        # = driver\dispout.h 的 RKG_DISP_BOOT_MARKER
$CtlKey = 'HKLM:\SYSTEM\CurrentControlSet\Control'                  # 本次开机的 SystemStartOptions 在这里
$GpuParamsKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'
$DispSvcKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588disp'
$PwshExe = (Get-Process -Id $PID).Path
if (-not $LogDir) { $LogDir = Join-Path $GpuRoot 'logs' }
$KernelLog = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
# 日志文件与 -base 目录都等前置（设备守卫）通过之后才建；在那之前 Say 只写控制台并攒着
$summaryPath = $null
$baseDir = $null
$script:EarlyLines = [Collections.Generic.List[string]]::new()

function Say([string]$s = '') {
  [Console]::Out.WriteLine($s); [Console]::Out.Flush()
  if ($summaryPath) { try { [IO.File]::AppendAllText($summaryPath, $s + "`n", $Utf8) } catch { } }
  else { $script:EarlyLines.Add($s) }
}
# 一步的登记与判定：$Ok 为 $null → INFO；true/false → PASS/FAIL。$Tag 是汇总表里的步骤号
$script:Results = [Collections.Generic.List[object]]::new()
$script:StepNo = 0
$script:Fails = 0
function Record([string]$Tag, [string]$Name, $Ok, [string]$Note = '') {
  $script:StepNo++
  $v = if ($null -eq $Ok) { 'INFO' } elseif ($Ok) { 'PASS' } else { 'FAIL' }
  if ($Ok -eq $false) { $script:Fails++ }
  $script:Results.Add([pscustomobject]@{ No = $script:StepNo; Tag = $Tag; Name = $Name; Result = $v; Note = $Note })
  Say ("  [{0}] {1,-6} {2} — {3}" -f $v, $Tag, $Name, $Note)
}
function Show-Table {
  Say ''
  Say ('  {0,3}  {1,-6} {2,-58} {3,-5}  {4}' -f '#', 'step', 'name', 'res', 'notes')
  foreach ($x in $script:Results) {
    Say ('  {0,3}  {1,-6} {2,-58} {3,-5}  {4}' -f $x.No, $x.Tag, $x.Name, $x.Result, $x.Note)
  }
}
function Short([string]$s, [int]$n = 200) { if ($s.Length -le $n) { $s } else { $s.Substring(0, $n) + '…' } }
# 原生命令（pnputil/verifier）：输出收进来同时落日志，返回退出码
function Invoke-Native([string]$Exe, [string[]]$ArgList, [string]$SaveTo = '') {
  $out = @(& $Exe @ArgList 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  foreach ($l in $out) { Say "    | $l" }
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, [string[]]$out, $Utf8) }
  return $code
}
# 探针的一行 RESULT 折成 PASS / FAIL / INFO；两种写法都不是时返回空串。
#   计数写法 RESULT pass=<n> fail=<n> skip=<n>[ exit=<e>][ 说明…]（kmtprobe，契约见 mesa/tests/common/probe_result.h）：
#     fail 或 exit 不为 0 是 FAIL；否则 pass 不少于 1 是 PASS，pass 为 0（只记录、跳过、干跑、没认到我们的适配器）是 INFO。
#     与上板判据 probe-result（tools/ci/lib/board-checks.ps1 的 Test-BoardProbeResult）同一口径：PASS 即不写
#     AllowZeroPass 也通过，INFO 即只在写了 AllowZeroPass 时通过。以 pass= 一类计数起头却不合契约（缺 skip 等）的行
#     判 FAIL，上板判据同样判它失败。
#   旧写法 RESULT PASS|FAIL|INFO …（kmtsmoke 与旧版 kmtprobe）：照原样取这个词。
function Get-KmtResultVerdict([string]$Line) {
  $m = [regex]::Match($Line, '^RESULT pass=(?<pass>\d+) fail=(?<fail>\d+) skip=(?<skip>\d+)(?: exit=(?<exit>-?\d+))?(?=\s|$)')
  if ($m.Success) {
    # 计数按数字串判是否为 0，不转整数：超长的数字串不会让整轮抛异常
    if ($m.Groups['fail'].Value -match '[1-9]') { return 'FAIL' }
    if ($m.Groups['exit'].Success -and $m.Groups['exit'].Value -match '[1-9]') { return 'FAIL' }
    if ($m.Groups['pass'].Value -match '[1-9]') { return 'PASS' }
    return 'INFO'
  }
  if ($Line -match '^RESULT (?:pass|fail|info)=') { return 'FAIL' }
  if ($Line -match '^RESULT (PASS|FAIL|INFO)\b') { return $Matches[1].ToUpperInvariant() }
  return ''
}
# kmtprobe / kmtsmoke 子进程：逐行打屏 + 存档；有超时（挂住 = 结束它 + Kill 树、TimedOut = true，18 M2"卡死本身是
# 结果"）。参数照调用方给的来（kmtprobe 的 -All 由 Get-ProbeArgs 按 -Variant 决定；kmtsmoke 不加）。
# 返回 { Code; Lines; Result（末行 RESULT 折成的 PASS/FAIL/INFO，见 Get-KmtResultVerdict；没有这一行为空串）; TimedOut;
# TimeoutSec }（样板 Invoke-Kmtprobe，泛化 $Exe）。
# ClearEnv / SetEnv（Vulkan 轮用）：子进程环境先删后设——Vulkan 程序要清掉 VK_*/PANVK_DEBUG/MESA_LOG*（run-vulkan-board.ps1
# 00 步同款），再按步骤设 VK_LOADER_DEBUG / PANVK_DEBUG；不给这两个参数时不改子进程环境。
function Invoke-Kmt([string]$Exe, [string[]]$Sub, [string]$SaveTo, [int]$TimeoutSec = $KmtTimeoutSec, [string[]]$ClearEnv = @(), [hashtable]$SetEnv = @{}) {
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $Sub) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $Utf8
  foreach ($k in $ClearEnv) { [void]$psi.Environment.Remove($k) }
  foreach ($k in $SetEnv.Keys) { $psi.Environment[$k] = [string]$SetEnv[$k] }
  $out = [Collections.Generic.List[string]]::new()
  # 用户态驱动按进程号写日志，段落头的 tick 是写这段时的 GetTickCount64。启动前取一次，读日志时用它
  # 把本次运行写的段落挑出来（同一 pid 复用时旧进程的段落留在文件上面，Debug.cpp:120-133）。
  $startTick = [Environment]::TickCount64
  $startTime = [DateTime]::Now
  $p = [Diagnostics.Process]::Start($psi)
  $errTask = $p.StandardError.ReadToEndAsync()
  $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSec)
  $timedOut = $false
  $exitedAt = $null
  $pending = $p.StandardOutput.ReadLineAsync()
  while ($true) {
    if ($pending.Wait(500)) {
      $l = $pending.Result
      if ($null -eq $l) { break }                               # EOF：所有写端（含 -Kill 的子进程）都关了
      $out.Add($l); Say "    | $l"
      $pending = $p.StandardOutput.ReadLineAsync()
      continue
    }
    if ($p.HasExited) {
      # 父进程退了但管道还被（挂住的）子进程占着：再等 5 s 就不等了
      if ($null -eq $exitedAt) { $exitedAt = [DateTime]::UtcNow } elseif (([DateTime]::UtcNow - $exitedAt).TotalSeconds -ge 5) { break }
    }
    if ([DateTime]::UtcNow -ge $deadline) { $timedOut = $true; break }
  }
  if ($timedOut) {
    Say "    ! $(Split-Path -Leaf $Exe) $($Sub -join ' ') still running after $TimeoutSec s (hung?): terminating it"
    try { $p.Kill($true) } catch { Say "    ! kill failed: $($_.Exception.Message)" }
  }
  [void]$p.WaitForExit(10000)
  $code = if ($p.HasExited) { $p.ExitCode } else { -1 }
  # 标准错误在这之后并进 $out；先把标准输出的行数记下来，返回的 Stdout 只含标准输出（OpenCL 轮只判 stdout 的
  # TEST / RESULT / module 行：rusticl 的 BO cache 行写在标准错误，不能参与判读）。
  $stdoutCount = $out.Count
  if ($errTask.Wait(1000) -and $errTask.Result) { foreach ($l in ($errTask.Result -split "`r?`n")) { if ($l) { $out.Add($l); Say "    ! $l" } } }
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, [string[]]$out, $Utf8) }
  $res = ''
  # 选行照旧：不分大小写取最后一行 RESULT PASS|FAIL|INFO，计数写法的 RESULT pass= 也在其中（-Procs 时是父进程那行）
  $last = @($out | Where-Object { $_ -match '^RESULT (PASS|FAIL|INFO)\b' } | Select-Object -Last 1)
  if ($last.Count) { $res = Get-KmtResultVerdict $last[0] }
  return [pscustomobject]@{ Code = $code; Lines = $out.ToArray(); Stdout = $out.GetRange(0, $stdoutCount).ToArray(); Result = $res; TimedOut = $timedOut; TimeoutSec = $TimeoutSec; Pid = $p.Id; StartTick = $startTick; StartTime = $startTime }
}
# 调另一个 .ps1（install-gpu / gpudiag）：子进程 pwsh -File（t4a 首跑实测：点调用 + 数组展开会把 '-Variant' 当参数名绑）；
# 输出存 $script:ToolOut（gpudiag 的 resets 解析用），SaveTo 给了就存档；true = 退出码 0
$script:ToolExit = 0
$script:ToolOut = @()
function Invoke-Tool([string]$Path, [string[]]$ArgList, [string]$SaveTo = '') {
  $global:LASTEXITCODE = 0
  $script:ToolExit = -1
  $out = [Collections.Generic.List[string]]::new()
  try {
    & pwsh -NoProfile -File $Path @ArgList 2>&1 | ForEach-Object { $s = "$_"; $out.Add($s); Say "    | $s" }
  } catch {
    Say ("    ! {0} threw: {1}" -f $Path, $_.Exception.Message)
    $script:ToolOut = $out.ToArray()
    return $false
  }
  $script:ToolExit = $LASTEXITCODE
  $script:ToolOut = $out.ToArray()
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, [string[]]$script:ToolOut, $Utf8) }
  return ($LASTEXITCODE -eq 0)
}
# install-gpu.ps1 退出码 3010 = reboot pending：该步 INFO，整个序列即停
$script:StopReason = $null
function Stop-IfRebootPending([string]$What) {
  if ($script:ToolExit -ne 3010) { return }
  $script:StopReason = "$What`: install-gpu.ps1 exit 3010 (reboot pending)"
  Record 'T4b-1' "$What (reboot pending)" $null 'install-gpu.ps1 exit 3010: no post-install checks; reboot (C:\rock5t\tools\rock5t-boot.ps1 -Target windows), then run this script again'
  throw $script:StopReason
}
# 汇总的 RESULT 行与退出码（纯函数）。没有失败步但回归没跑完（装包回 3010、要重启）记 STOPPED，括号里写停
# 的原因。退出码不能是 0：调用方按退出码 0 当作回归通过。有失败步时退出码仍 = 失败步数。
# 新路径上真正装包之后没有"设备不是包的版本就停"这条路——版本对不上由第 1 步的 $installed 记 FAIL。
function Get-RunVerdict([int]$Fails, [string]$StopReason) {
  if ($Fails -gt 0) {
    $l = @("RESULT: FAIL ($Fails failed step(s))")
    if ($StopReason) { $l += "  stopped: $StopReason" }
    return [pscustomobject]@{ Verdict = 'FAIL'; Lines = $l; Exit = $Fails }
  }
  if ($StopReason) { return [pscustomobject]@{ Verdict = 'STOPPED'; Lines = @("RESULT: STOPPED ($StopReason)"); Exit = 1 } }
  [pscustomobject]@{ Verdict = 'PASS'; Lines = @('RESULT: PASS (0 failed step(s))'); Exit = 0 }
}
# 设备与驱动状态（t4a-state 式，只读）
# 属性不存在时 Get-PnpDeviceProperty 返回 Type=Empty 的对象（无 Data 成员），StrictMode 3 下 .Data 会抛——先判成员
function Get-DevProp([string]$Key) { $x = Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName $Key -ErrorAction SilentlyContinue; if ($x -and $x.PSObject.Properties['Data']) { $x.Data } else { $null } }
function Get-DevState {
  $d = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
  [pscustomobject]@{
    Present = [bool]$d
    Status  = if ($d) { $d.Status } else { 'absent' }
    Class   = if ($d) { $d.Class } else { '-' }
    Problem = Get-DevProp 'DEVPKEY_Device_ProblemCode'
    Inf     = Get-DevProp 'DEVPKEY_Device_DriverInfPath'
    Version = Get-DevProp 'DEVPKEY_Device_DriverVersion'
  }
}
function Format-DevState($s) { "status $($s.Status), class $($s.Class), problem $($s.Problem), INF $($s.Inf), version $($s.Version)" }
# -Resident：装着我们 UMD 的进程（"名字(pid)"）；受保护进程读不了模块表的跳过
function Get-UmdHolders {
  foreach ($p in Get-Process -ErrorAction SilentlyContinue) {
    try { if (@($p.Modules | Where-Object { $_.ModuleName -ieq 'rk3588gpu_umd.dll' }).Count) { "$($p.ProcessName)($($p.Id))" } } catch { }
  }
}
# R1 / R9 的载入进程判据：读驱动包 wddm\rk_umd_deny.txt 的进程名（拒绝名单制：名单里的进程
# 必须走 WARP，载入 rk3588gpu_umd.dll 算失败；不在名单里的进程载入是缺省放行的正常状态，只记 INFO）。
# 拆条目与注释的规则与 UMD 的 UmdPolicy.h ScanList 相同：逐行处理，行内按 ';' 拆条目；去空白后以 '#' 开头的
# 条目是注释，这一行余下的部分（含后面的 ';'）一并丢掉。若整篇按 ';' 拆，注释句子里
# ';' 之后的半句被当成进程名，只有注释的名单读出 3 个假名字，UMD 却报 0 entries。条目比 basename、不分大小写；
# '*' 表示拒绝所有；'!' 前缀不认（缺省名单不用）。文件缺失 = 没有名单（不因载入判失败），note 写明来源。
function Get-DenylistNames {
  param([string]$PackageDir)
  $path = Join-Path $PackageDir 'wddm\rk_umd_deny.txt'
  if (-not (Test-Path -LiteralPath $path)) { return @{ Names = @(); DenyAll = $false; Note = "denylist file missing: $path" } }
  $names = [Collections.Generic.List[string]]::new(); $denyAll = $false
  foreach ($line in ([IO.File]::ReadAllText($path) -split '[\r\n]')) {
    foreach ($seg in ($line -split ';')) {
      $e = $seg.Trim()
      if ($e -eq '') { continue }
      if ($e.StartsWith('#')) { break }
      if ($e -eq '*') { $denyAll = $true; continue }
      $names.Add($e)
    }
  }
  return @{ Names = @($names); DenyAll = $denyAll; Note = "denylist: $path" }
}
# 名单里的进程名与 holders（'proc(id)' 形态）匹配；$DenyAll 时任何载入都算命中。
# ProcessName 不带扩展名，名单条目是 exe basename（可带路径）；按 UMD 的 NameEq 规则
# 取 basename 后不分大小写比较，避免 Explorer.EXE 对不上 explorer。
function Get-DeniedHolders {
  param([string[]]$Holders, [hashtable]$Deny)
  @($Holders | Where-Object {
    $exe = ($_ -split '\(')[0] + '.exe'
    $Deny.DenyAll -or @($Deny.Names | Where-Object { [IO.Path]::GetFileName($_) -ieq $exe }).Count
  })
}
function Save-State([string]$Path) {
  $s = Get-DevState
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add("device ${InstanceId}: $(Format-DevState $s)")
  $drv = @(& pnputil.exe /enum-drivers 2>&1 | ForEach-Object { "$_" })
  $blk = [Collections.Generic.List[string]]::new()
  foreach ($l in ($drv + '')) {
    if ($l -match '^\s*$') { if (($blk -join "`n") -match 'rk3588gpu') { $lines.Add('package: ' + (($blk | ForEach-Object { $_.Trim() }) -join ' | ')) }; $blk.Clear(); continue }
    $blk.Add($l)
  }
  try {
    foreach ($e in @(Get-WinEvent -LogName 'Microsoft-Windows-DxgKrnl-Admin' -MaxEvents 200 -ErrorAction Stop | Where-Object Id -eq 549 | Select-Object -First 2)) {
      $lines.Add(('dxgkrnl 549: {0:yyyy-MM-ddTHH:mm:ss} {1}' -f $e.TimeCreated, (Short (($e.Message -split "`r?`n") -join ' ') 160)))
    }
  } catch { $lines.Add("dxgkrnl 549: (event log not readable: $($_.Exception.Message))") }
  $vq = @(& verifier.exe /query 2>&1 | ForEach-Object { "$_" })
  $vRun = Get-VerifierRuntime $vq
  $script:VerifierRuntimeAtStart = $vRun
  $lines.Add("verifier active for rk3588gpu.sys (running kernel, verifier /query): $([bool]$vRun)$(if ($vRun) { " — $vRun" })")
  foreach ($l in $lines) { Say "    $l" }
  [IO.File]::WriteAllLines($Path, [string[]]$lines, $Utf8)
  return $s
}
# verifier /query = 运行态（本次启动的内核正在核哪些驱动；/reset 也要到下次重启才清运行态）。输出按板上的英文原文解析。
$script:VerifierRuntimeAtStart = ''
function Get-VerifierRuntime([string[]]$Lines) {
  $m = @($Lines | Where-Object { $_ -match 'MODULE:\s*rk3588gpu\.sys\b' })
  if ($m.Count) { return $m[0].Trim() }
  return ''
}
# 驱动日志文件：当前长度（字节）与行数；从某个偏移读到结尾（install-gpu 轮转过或文件变短 → 从 0 读，记一笔）。
# 这个文件只在驱动 GpuLogPersist 时追加（见 .DESCRIPTION"驱动日志文件"），按 4 KiB 一块写——读到正在写的那块时
# 末行可能只有半行：Get-LogSince 只返回整行（Partial = 末尾有半行被丢掉）。
function Get-LogOffset {
  if (-not (Test-Path -LiteralPath $KernelLog)) { return [pscustomobject]@{ Bytes = 0L; Lines = 0 } }
  $fs = [IO.FileStream]::new($KernelLog, 'Open', 'Read', 'ReadWrite')
  try {
    $len = $fs.Length
    $sr = [IO.StreamReader]::new($fs, [Text.Encoding]::ASCII)
    $n = 0; while ($null -ne $sr.ReadLine()) { $n++ }
  } finally { $fs.Dispose() }
  return [pscustomobject]@{ Bytes = [long]$len; Lines = $n }
}
function Get-LogLength {
  if (-not (Test-Path -LiteralPath $KernelLog)) { return -1L }
  $fs = [IO.FileStream]::new($KernelLog, 'Open', 'Read', 'ReadWrite')
  try { return [long]$fs.Length } finally { $fs.Dispose() }
}
function Get-LogSince([long]$Offset) {
  if (-not (Test-Path -LiteralPath $KernelLog)) { return [pscustomobject]@{ Lines = @(); Note = "$KernelLog not found"; Partial = $false; Missing = $true } }
  $fs = [IO.FileStream]::new($KernelLog, 'Open', 'Read', 'ReadWrite')
  $prefix = ''
  try {
    $note = ''
    if ($fs.Length -lt $Offset) {
      # 驱动自己按大小轮转（driver/log.c：到 64 MiB 改名 .log.1、只在整行边界）。.1 够长就先接上它从偏移起的尾段
      $old = "$KernelLog.1"
      if ((Test-Path -LiteralPath $old) -and (Get-Item -LiteralPath $old).Length -ge $Offset) {
        $fo = [IO.FileStream]::new($old, 'Open', 'Read', 'ReadWrite')
        try { [void]$fo.Seek($Offset, 'Begin'); $prefix = [IO.StreamReader]::new($fo, [Text.Encoding]::ASCII).ReadToEnd() } finally { $fo.Dispose() }
        $note = "log rotated after offset ${Offset}: tail of $(Split-Path -Leaf $old) from the offset + the new file from 0"
      } else { $note = "log shorter than the recorded offset $Offset (rotated / recreated): read from 0" }
      $Offset = 0
    }
    [void]$fs.Seek($Offset, 'Begin')
    $txt = $prefix + [IO.StreamReader]::new($fs, [Text.Encoding]::ASCII).ReadToEnd()
  } finally { $fs.Dispose() }
  $partial = $false
  if ($txt.Length -and -not $txt.EndsWith("`n")) { $partial = $true; $txt = $txt.Substring(0, $txt.LastIndexOf("`n") + 1) }
  return [pscustomobject]@{ Lines = @($txt -split "`r?`n" | Where-Object { $_ -ne '' }); Note = $note; Partial = $partial; Missing = $false }
}
# 第 $Nth 块 StopDevice 计数（'diag: stop device: ddi counts:' 起，各组可带 '(cont.)' 续行）的末行下标；块是文件里最后
# 的内容 → 可能还没落完 → -1；下一块的块头也算结束。第 6 步之前没有别的换变体步骤，所以 Nth = 1。
# V15 的窗口从探针前那次重启之前起，里面有探针前与收尾两次重启的停设备块，终点要第二块，所以传 2。
function Find-StopBlockEnd([string[]]$Lines, [int]$Nth = 1) {
  $seen = 0; $start = -1; $last = -1; $alloc = $false
  for ($i = 0; $i -lt $Lines.Count; $i++) {
    $l = $Lines[$i]
    if ($l -match 'diag: stop device: ddi counts:') {
      $seen++
      if ($seen -lt $Nth) { continue }
      if ($seen -gt $Nth) { return $last }
      $start = $i; $last = $i; continue
    }
    if ($start -lt 0) { continue }
    if ($l -match 'diag: stop device: ([a-z][a-z ]*?)(?: \(cont\.\))?:') { $last = $i; if ($Matches[1] -eq 'alloc counts') { $alloc = $true }; continue }
    if ($alloc -or ($i - $last) -gt 8) { return $last }
  }
  return -1
}
# 从 Offset 起取一段"已落盘完整"的驱动日志：① 偏移之后已有一块写完的 StopDevice 计数 → 到这块末行为止，完整
# （End = stop）；② 否则等驱动下一次落盘（文件变长且 1 s 不再变，或变长后已过 5 s）→ 到文件末，完整（End = flush）；
# ③ 等 $WaitSec 秒没变长 → 不完整（End = timeout）；文件不在 → 不完整（End = missing）。窗口里有 'log bytes
# overwritten' 标记（落盘前环已被覆盖）→ Complete = $false；V15 的判定函数不按 Complete 退 INFO，它自己看这一行
# 判失败（溢出时缺哪几轮说不准，按行数不足报会把人引到判法上）。
function Get-LogWindow([long]$Offset, [int]$WaitSec = $LogWaitSec, [int]$Nth = 1) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $len0 = Get-LogLength
  $lastLen = $len0; $lastChange = 0.0; $grownAt = $null
  $end = 'timeout'
  $lg = $null
  while ($true) {
    $now = $sw.Elapsed.TotalSeconds
    $len = Get-LogLength
    if ($len -ne $lastLen) { $lastLen = $len; $lastChange = $now; if ($null -eq $grownAt -and $len -gt $len0) { $grownAt = $now } }
    $lg = Get-LogSince $Offset
    if ($lg.Missing) { $end = 'missing'; break }
    $cut = Find-StopBlockEnd $lg.Lines $Nth
    if ($cut -ge 0) { $lg.Lines = @($lg.Lines[0..$cut]); $end = 'stop'; break }
    if ($null -ne $grownAt -and -not $lg.Partial -and ((($now - $lastChange) -ge 1.0) -or (($now - $grownAt) -ge 5.0))) { $end = 'flush'; break }
    if ($now -ge $WaitSec) { break }
    Start-Sleep -Milliseconds 250
  }
  $waited = $sw.Elapsed.TotalSeconds
  $notes = @()
  if ($lg.Note) { $notes += $lg.Note }
  $complete = $end -in 'stop', 'flush'
  if ($end -eq 'timeout') { $notes += ("INCOMPLETE: the driver did not write its log file within {0} s (it writes rk3588gpu-kernel.log only at GpuLogPersist points: load, start/stop device, the scheduler thread at most 1/s and its 12 s watchdog ping); the newest lines may be missing" -f $WaitSec) }
  if ($end -eq 'missing') { $notes += 'INCOMPLETE: no kernel log file' }
  $lost = @($lg.Lines | Where-Object { $_ -match 'log bytes overwritten' })
  if ($lost.Count) { $complete = $false; $notes += "INCOMPLETE: $($lost.Count) 'log bytes overwritten' marker(s) in the window (ring overwritten before it reached the file): $(Short $lost[0] 100)" }
  return [pscustomobject]@{ Lines = $lg.Lines; Note = ($notes -join '; '); Complete = $complete; End = $end; Waited = $waited }
}
# 偏移之前驱动日志里的最后一条匹配值。偏移之前那段是当前文件的 [0, Offset)；偏移之后文件轮转过，就读 .1 的
# [0, Offset)；当前文件里查不到再读 .1 全文。返回
# { Value（$null = 没有这一行）; Source }。用于 'start device: engine reset <0|1>'（驱动在 StartDevice 打）。
function Get-LogLastStartValue([long]$Offset, [string]$Pattern) {
  $val = $null
  $src = ''
  $parts = @(if ((Get-LogLength) -ge $Offset) { @{ F = $KernelLog; N = $Offset }; @{ F = "$KernelLog.1"; N = -1L } } else { @{ F = "$KernelLog.1"; N = $Offset } })
  foreach ($p in $parts) {
    if (-not (Test-Path -LiteralPath $p.F)) { continue }
    $fs = [IO.FileStream]::new($p.F, 'Open', 'Read', 'ReadWrite')
    try {
      $n = [int]$(if ($p.N -lt 0) { $fs.Length } else { [Math]::Min([long]$p.N, $fs.Length) })
      $buf = [byte[]]::new($n); $got = 0
      while ($got -lt $n) { $r = $fs.Read($buf, $got, $n - $got); if ($r -le 0) { break }; $got += $r }
    } finally { $fs.Dispose() }
    $ms = [regex]::Matches([Text.Encoding]::ASCII.GetString($buf, 0, $got), $Pattern)
    if ($ms.Count) { $val = [int]$ms[$ms.Count - 1].Groups[1].Value; $src = "last line before the window ($(Split-Path -Leaf $p.F)): $val"; break }
  }
  return [pscustomobject]@{ Value = $val; Source = $(if ($src) { $src } else { 'no matching line before the window' }) }
}
# ---- 单引擎复位开关与旁观者轮的判据（随开关变化的回归判据） ----
# 开关 Parameters\EngineReset：没有或非 0 = 开（缺省开），写 0 = 关 （driver/device.c 读这个值）。
# 返回 'unset'（值不存在）、'unknown'（读失败，判据改用日志启动行）或原值字符串。
function Read-EngineResetRegistry {
  try { $p = Get-ItemProperty -LiteralPath $GpuParamsKey -ErrorAction Stop } catch { return 'unknown' }
  if ($p -and $p.PSObject.Properties['EngineReset']) { return [string]$p.EngineReset }
  return 'unset'
}
# 开关判定（纯函数，单测直接喂注册表值与启动行）：判据按注册表选；日志里 'start device: engine reset <0|1>' 与它不一致时
# Mismatch（调用方记 FAIL——判据选错比判错一步难查，两者都要打出来）。注册表读失败时只按日志；两边都认不出 → -1
# （调用方按关判）。没有这个值（'unset'）= 开：缺省开，板上不设这个值时回归按开判。
# 驱动在 StartDevice 已经把开关归到 0/1（driver/device.c:341），所以两边都先归一，再比。
# 返回 { Switch（0 关 / 1 开 / -1 认不出，按关判）; Registry; LogValues; Mismatch; Note }。
function Get-EngineResetState([string]$Registry, [int[]]$LogValues = @()) {
  $reg = $null
  if ($Registry -eq 'unset') { $reg = 1 }                      # 没有这个值 = 开（缺省）（driver/device.c）
  elseif ($Registry -eq 'unknown') { $reg = $null }            # 读失败：交给启动行，不当 0
  elseif ($Registry -match '^\s*-?(?:0[xX])?([0-9a-fA-F]+)\s*$') { $reg = $(if (($Matches[1] -replace '^0+', '') -ne '') { 1 } else { 0 }) }   # 只分 0 / 非 0；0xFFFFFFFF 按 Int32 转会溢出，这里不转数字
  $vals = @($LogValues | Where-Object { $null -ne $_ } | ForEach-Object { $(if ($_ -ne 0) { 1 } else { 0 }) })
  $sw = if ($null -ne $reg) { $reg } elseif ($vals.Count) { $vals[$vals.Count - 1] } else { -1 }
  $log = if ($vals.Count) { ($vals | Sort-Object -Unique) -join '/' } else { 'none' }
  $mismatch = ($null -ne $reg) -and [bool]$vals.Count -and [bool](@($vals | Where-Object { $_ -ne $reg }).Count)
  $note = "registry EngineReset $Registry, start-device line engine reset $log"
  if ($mismatch) { $note += ' — MISMATCH (the driver runs what its StartDevice read; the registry says otherwise)' }
  elseif ($null -eq $reg -and -not $vals.Count) { $note += ' — the switch cannot be read: the criteria are not picked' }
  return [pscustomobject]@{ Switch = $sw; Registry = $Registry; LogValues = $vals; Mismatch = $mismatch; Note = $note }
}
# 旁观者轮（3m）的判据（纯函数，单测直接喂 kmtsmoke 的 SMOKE-42 / SMOKE-43 / RESULT 原文）。
# 开关开：全体保住设备（bystanders_alive=K/K、RESULT PASS、退出码 0）。开关关（对照）：全体丢设备（每个 step=bystander
# 的 alive=0 且 reason=device_removed、汇总 0/K、RESULT INFO）——工具在开关关时按设计退出 1，所以判据不看退出码。
# 没有 SMOKE-43 汇总行（旧版工具）→ $null（不判）。开关认不出（-1）按关判，与 Get-LogJudge 一致。
function Get-BystanderVerdict([int]$EngineReset, [string[]]$Lines) {
  if ($EngineReset -lt 0) { $EngineReset = 0 }                 # 认不出按关判
  $sum = @($Lines | Where-Object { $_ -match 'step=bystanders_summary ' })
  if (-not $sum.Count) { return $null }
  if (-not ($sum[$sum.Count - 1] -match 'bystanders_alive=(\d+)/(\d+)')) { return $null }
  $alive = [int]$Matches[1]; $total = [int]$Matches[2]
  # 父进程的每个旁观者一行（'step=bystander ' 带空格：避开 step=bystander_check / bystanders_spawn / bystanders_summary）
  $rows = @($Lines | Where-Object { $_ -match 'step=bystander index=(\d+)' })
  $lost = @($rows | Where-Object { $_ -match 'alive=0' })
  $removed = @($lost | Where-Object { $_ -match 'reason=device_removed' })
  $res = @($Lines | Where-Object { $_ -match '^RESULT \w+ mode=bystanders bystanders_alive=(\d+)/(\d+)' })
  $wantAlive = if ($EngineReset -eq 1) { $total } else { 0 }
  $base = "bystanders_alive=$alive/$total (want $wantAlive/$total), per-bystander rows x$($rows.Count) (want $total), alive=0 x$($lost.Count), device_removed x$($removed.Count) $(if ($res.Count) { 'RESULT ' + (Short $res[$res.Count - 1] 90) } else { 'no RESULT line' })"
  $shape = ($rows.Count -eq $total) -and ($alive -eq $wantAlive)
  $why = if ($EngineReset -eq 1) {
    ($lost.Count -eq 0) -and [bool]$res.Count -and ($res[$res.Count - 1] -match '^RESULT PASS ')
  } else {
    ($lost.Count -eq $total) -and ($removed.Count -eq $total) -and [bool]$res.Count -and ($res[$res.Count - 1] -match '^RESULT INFO ')
  }
  return [pscustomobject]@{ Ok = ($shape -and $why); Alive = $alive; Total = $total; Note = "EngineReset=${EngineReset}: $base" }
}
# kmtprobe counters 输出 → { Op[n]; Ddi[NAME]; P[字段]（paging + paging_ext）; A[字段]（alloc_counts）; UnknownTotal; Unknown[] }
function Parse-Counters([string[]]$Lines) {
  $c = @{ Op = @{}; Ddi = @{}; P = @{}; A = @{}; UnknownTotal = 0; Unknown = @() }
  foreach ($l in $Lines) {
    if ($l -match '^\s+paging\.op\[(\d+)\]=(\d+)') { $c.Op[[int]$Matches[1]] = [long]$Matches[2] }
    elseif ($l -match '^\s+ddi\[\d+\]=(\d+) (\S+)') { $c.Ddi[$Matches[2]] = [long]$Matches[1] }
    elseif ($l -match '^T4A-08 INFO paging_ext (.*)$') { foreach ($kv in ($Matches[1] -split ' ')) { if ($kv -match '^(\w+)=(\d+)$') { $c.P[$Matches[1]] = [long]$Matches[2] } } }
    elseif ($l -match '^T4A-08 INFO alloc_counts (.*)$') { foreach ($kv in ($Matches[1] -split ' ')) { if ($kv -match '^(\w+)=(\d+)$') { $c.A[$Matches[1]] = [long]$Matches[2] } } }
    elseif ($l -match '^T4A-08 INFO paging (.*)$') { foreach ($kv in ($Matches[1] -split ' ')) { if ($kv -match '^(\w+)=(\d+)$') { $c.P[$Matches[1]] = [long]$Matches[2] } } }
    elseif ($l -match '^T4A-08 INFO unknown_qai total=(\d+)') { $c.UnknownTotal = [long]$Matches[1] }
    elseif ($l -match '^\s+unknown_qai type=(\d+) count=(\d+)') { $c.Unknown += "$($Matches[1])x$($Matches[2])" }
  }
  return $c
}
function DOp($A, $B, [int]$i) { $(if ($A.Op.ContainsKey($i)) { $A.Op[$i] } else { 0 }) - $(if ($B.Op.ContainsKey($i)) { $B.Op[$i] } else { 0 }) }
function DDdi($A, $B, [string]$n) { $(if ($A.Ddi.ContainsKey($n)) { $A.Ddi[$n] } else { 0 }) - $(if ($B.Ddi.ContainsKey($n)) { $B.Ddi[$n] } else { 0 }) }
function DP($A, $B, [string]$n) { $(if ($A.P.ContainsKey($n)) { $A.P[$n] } else { 0 }) - $(if ($B.P.ContainsKey($n)) { $B.P[$n] } else { 0 }) }
function DA($A, $B, [string]$n) { $(if ($A.A.ContainsKey($n)) { $A.A[$n] } else { 0 }) - $(if ($B.A.ContainsKey($n)) { $B.A[$n] } else { 0 }) }
# 第 5 步的判据（纯函数，单测直接喂板上原文的差值）。入参 D：AllocC / AllocD / AllocF、Kmap / Kunmap、
# CtxC / CtxD、DevC / DevD、PrcC / PrcD。旧路径判五个收支对全部相等。
# 新路径：dwm 在 GPU 上合成，回归中途的几次超时恢复会让 dwm 重建设备与分配，两次运行差值的方向相反
# 开发板实测：新路径上 created/destroyed、kobj、上下文、
# 设备这四对只记 INFO（原样打出差值，写明原因）；已销毁 == 已释放、CREATEPROCESS == DESTROYPROCESS 仍要相等。
# 返回 { Bad = 判失败的对；Info = 新路径上只记 INFO 的对 }。
function Get-CounterVerdict([bool]$NewPath, $D) {
  $bad = [Collections.Generic.List[string]]::new()
  $info = [Collections.Generic.List[string]]::new()
  $why = 'INFO only: dwm composes on the GPU and rebuilds its device and allocations mid-run'
  if ($D.AllocD -ne $D.AllocF) { $bad.Add("alloc destroyed=$($D.AllocD) != freed=$($D.AllocF)") }
  if ($D.PrcC -ne $D.PrcD) { $bad.Add("CREATEPROCESS=$($D.PrcC) != DESTROYPROCESS=$($D.PrcD)") }
  $four = @(
    @{ Ok = ($D.AllocC -eq $D.AllocD); Bad = "alloc created=$($D.AllocC) destroyed=$($D.AllocD) freed=$($D.AllocF)"; Info = "alloc created=$($D.AllocC) != destroyed=$($D.AllocD)" },
    @{ Ok = ($D.Kmap -eq $D.Kunmap);    Bad = "kobj_map=$($D.Kmap) != kobj_unmap=$($D.Kunmap)";                      Info = "kobj_map=$($D.Kmap) != kobj_unmap=$($D.Kunmap)" },
    @{ Ok = ($D.CtxC -eq $D.CtxD);      Bad = "CREATECONTEXT=$($D.CtxC) != DESTROYCONTEXT=$($D.CtxD)";                Info = "CREATECONTEXT=$($D.CtxC) != DESTROYCONTEXT=$($D.CtxD)" },
    @{ Ok = ($D.DevC -eq $D.DevD);      Bad = "CREATEDEVICE=$($D.DevC) != DESTROYDEVICE=$($D.DevD)";                  Info = "CREATEDEVICE=$($D.DevC) != DESTROYDEVICE=$($D.DevD)" }
  )
  foreach ($p in $four) {
    if ($p.Ok) { continue }
    if ($NewPath) { $info.Add("$($p.Info) ($why)") } else { $bad.Add($p.Bad) }
  }
  return [pscustomobject]@{ Bad = $bad.ToArray(); Info = $info.ToArray() }
}
# 3k 的 kill_balance 判据（纯函数，单测直接喂板上原文）。入参 Lines = kmtsmoke 的输出行。
# 不带开关（旧路径）：context 建删、kobj 映射与解除、alloc 建与销毁三对差值都相等，且 destroyed == freed。
# 带开关（新路径）：dwm 在 GPU 上合成，0xE01 是设备全局计数，三对建删差值只记 INFO（逐个打出差值并写明原因）；
# destroyed == freed 仍要相等——被杀的子进程销毁不了比自己创建还多的分配。没有 kill_balance 行 → $null（不判）。
function Get-KillBalanceVerdict([bool]$SharedCounters, [string[]]$Lines) {
  $ln = @($Lines | Where-Object { $_ -match '^SMOKE-29 (PASS|FAIL|INFO) step=kill_balance ' })
  if (-not $ln.Count) { return $null }
  $m = [regex]::Match($ln[-1], 'context\{create=(\d+) destroy=(\d+)(?: diff=-?\d+)?\} kobj\{map=(\d+) unmap=(\d+)(?: diff=-?\d+)?\} alloc\{created=(\d+) destroyed=(\d+)(?: diff=-?\d+)? freed=(\d+)')
  if (-not $m.Success) { return $null }
  $cc = [int]$m.Groups[1].Value; $cd = [int]$m.Groups[2].Value
  $km = [int]$m.Groups[3].Value; $ku = [int]$m.Groups[4].Value
  $cr = [int]$m.Groups[5].Value; $de = [int]$m.Groups[6].Value; $fr = [int]$m.Groups[7].Value
  $bad = [Collections.Generic.List[string]]::new()
  $info = [Collections.Generic.List[string]]::new()
  $why = 'dwm composes on the GPU; the 0xE01 counters are device-global and include its device/allocation rebuilds'
  if ($de -ne $fr) { $bad.Add("alloc destroyed=$de != freed=$fr") }
  $pairs = @(
    @{ Ok = ($cc -eq $cd); Bad = "context create=$cc != destroy=$cd"; Info = "context create=$cc != destroy=$cd" },
    @{ Ok = ($km -eq $ku); Bad = "kobj_map=$km != kobj_unmap=$ku";      Info = "kobj_map=$km != kobj_unmap=$ku" },
    @{ Ok = ($cr -eq $de); Bad = "alloc created=$cr != destroyed=$de";  Info = "alloc created=$cr != destroyed=$de" }
  )
  foreach ($p in $pairs) {
    if ($p.Ok) { continue }
    if ($SharedCounters) { $info.Add("$($p.Info) ($why)") } else { $bad.Add($p.Bad) }
  }
  return [pscustomobject]@{ Ok = ($bad.Count -eq 0); Bad = $bad.ToArray(); Info = $info.ToArray() }
}
# ---- D3D11.1 接口的回归判据 ----
# D3D11.1 接口缺省开：状态按板上有没有关闭文件判（调用方传 $SwitchOff），不从日志读——日志里的
# 'd3d11 switch:' 行反过来要与它一致，才说明关闭开关真的起了作用。
# 开：报 7 项且 CreateDevice 收 0x000b000f（接口档 111），或报 12 项且收 0x000b0027（缺省接口档 26）；"运行时认下"
# 一行，没有 'd3d11 switch: off' 行。11.0 的两个接口不报，所以不会是 9 或 14 项。
# 关：'d3d11 switch: off' 行在场；11.x 接口收不到，其余 D3D11.1 行一种都不该出现（除开关行外与 10.1 包
# 逐行相同的自动核对；那份日志不在这台板上，逐行 diff 另拿两包的存档人工做）。
# d3d11probe 的 TEST 判定接在明细行尾，按行尾匹配，不用行首锚；RESULT 行独占一行，按行首判。
function Get-D3d11LogFacts([string[]]$Lines) {
  $sw = @(foreach ($l in $Lines) { if ($l -match 'd3d11 switch: (on|off)') { $Matches[1] } })
  # 括号里是缺省开或起作用的那一处（UMD 的格式串：'… (<来源>)' 或 '… (<来源>) [changed]'）
  $src = @(foreach ($l in $Lines) { if ($l -match 'd3d11 switch: (?:on|off) -> [^(]*\((.*)\)') { $Matches[1] } })
  $ver = @(foreach ($l in $Lines) { if ($l -match 'GetSupportedVersions: reporting (\d+) versions') { [int]$Matches[1] } })
  $if = @(foreach ($l in $Lines) { if ($l -match 'CreateDevice: Interface=(0x[0-9a-fA-F]{8})') { $Matches[1].ToLowerInvariant() } })
  $acc11 = @($Lines | Where-Object { $_ -match 'runtime accepted the D3D11\.1 DDI device' }).Count
  $acc101 = @($Lines | Where-Object { $_ -match 'runtime accepted the FL 10_1 device' }).Count
  return [pscustomobject]@{ Sw = @($sw | Sort-Object -Unique); Src = @($src | Sort-Object -Unique); Ver = @($ver | Sort-Object -Unique); If = @($if | Sort-Object -Unique); Acc11 = $acc11; Acc101 = $acc101 }
}
# 开关关时一种都不许有的行：11.x 接口下才会打的行。开关关时 11.x 接口在 CreateDevice 就被拒，
# 这些行一条都到不了。'd3d11 switch: off' 行是关时本该有的，不在表里；'d3d11 switch: on' 在表里。
# （写成函数：test-tools 的 AST 抽取只取函数体）。
function Get-D3d11OffLineMarkers {
  return 'd3d11 switch: on|GetCaps: D3D11\.1 caps|D3D11\.[01] DDI device|runtime accepted the D3D11|using the D3D11\.1 DDI device funcs|CreateResource11 #|CreateShaderResourceView11 #|CreateDepthStencilView11 #|SetRenderTargets11 #|SetConstantBuffers11_1 #|window beyond buffer|ResourceCopyRegion11_1|Blt1 #|OfferResources #|ReclaimResources #|MultiplaneOverlay|Present1 #|CheckPresentDurationSupport|Discard11_1 #|AssignDebugBinary11_1 #|CheckDirectFlipSupport11_1 #|ClearView11_1 #'
}
# 一份日志按期望的开关状态判，回 Ok 与 Note 片段。探针与 dwm 共用：dwm 在关闭文件放下之前起的，会沿用打开时的
# 答案，按关判失败——要先结束 dwm 再跑（Note 里写明日志自己的开关行，便于看出是这种情况）。
function Get-D3d11LogVerdict([string[]]$Lines, [bool]$SwitchOff) {
  $f = Get-D3d11LogFacts $Lines
  $logSw = if ($f.Sw.Count) { ($f.Sw -join '/') + $(if ($f.Src.Count) { " ($(Short ($f.Src -join ' | ') 90))" } else { '' }) } else { 'none' }
  if (-not $SwitchOff) {
    $verIf = (($f.Ver -contains 7) -and ($f.If -contains '0x000b000f')) -or (($f.Ver -contains 12) -and ($f.If -contains '0x000b0027'))
    $ok = ($f.Sw -notcontains 'off') -and $verIf -and ($f.Acc11 -ge 1)
    $note = "log switch line: $logSw; versions: $($f.Ver -join '/'); CreateDevice Interface: $($f.If -join '/'); runtime-accepted-11.1 x$($f.Acc11)"
  } else {
    $new = @($Lines | Where-Object { $_ -match (Get-D3d11OffLineMarkers) })
    $ok = ($f.Sw -contains 'off') -and ($f.Ver -contains 6) -and ($f.If -contains '0x000a000a') -and ($f.Acc101 -ge 1) -and ($new.Count -eq 0)
    $note = "log switch line: $logSw (want off); versions: $($f.Ver -join '/'); CreateDevice Interface: $($f.If -join '/'); runtime-accepted-10.1 x$($f.Acc101); D3D11.1-only lines x$($new.Count) (want 0: apart from the switch line the UMD log matches a 10.1 package)"
    if ($new.Count) { $note += '; first: ' + (Short $new[0] 110) }
  }
  return [pscustomobject]@{ Ok = $ok; Note = $note }
}
# $ProbeLines = 探针进程的 UMD 日志（缺席判失败——探针开了适配器就必有日志，缺席时核对会被静默跳过）；$DwmLines = dwm
# 那份，在场时一并核（缺席只写进 Note，旧路径 R1 停用 IDD 后 dwm 重开、不再持有 UMD，属正常）。
# $SwitchOff = 板上有 C:\rock5t\rk_umd_d3d11_off.txt（调用方 Test-Path；纯函数不碰文件系统）。
function Get-D3d11UmdVerdict([string[]]$ProbeLines, [string[]]$DwmLines, [bool]$SwitchOff) {
  $want = if ($SwitchOff) { 'switch off (rk_umd_d3d11_off.txt present)' } else { 'switch on (default, no rk_umd_d3d11_off.txt)' }
  if (-not $ProbeLines -or -not $ProbeLines.Count) { return [pscustomobject]@{ Ok = $false; Note = "want ${want}; no UMD log lines from the probe (it never opened our adapter?)" } }
  $vp = Get-D3d11LogVerdict $ProbeLines $SwitchOff
  $ok = $vp.Ok
  $note = "want ${want}; probe: $($vp.Note)"
  if ($DwmLines -and $DwmLines.Count) {
    $vd = Get-D3d11LogVerdict $DwmLines $SwitchOff
    $ok = $ok -and $vd.Ok
    $note += "; dwm$(if (-not $vd.Ok) { ' (FAIL; if the switch file changed after dwm started, end dwm and rerun)' }): $($vd.Note)"
  } else {
    $note += '; dwm log absent (dwm does not hold the UMD right now — normal after the R1 quiesce on the legacy path)'
  }
  return [pscustomobject]@{ Ok = $ok; Note = $note }
}
# 缺省套：RESULT fail=0 且 fl=<缺省档>。缺省档由调用方按板上的关闭开关算：两个文件都不在是 11_1，
# rk_umd_fl11_off.txt 在是 10_1，rk_umd_fl111_off.txt 在是 11_0（两个都在时 fl11 那个先起作用）。
# -d3d111（接口开关开时）：四项 TEST 各 1 次 PASS（行尾匹配，名字与 PASS 之间允许一个或多个空白）+ 同样的
# RESULT 判据；接口开关关时调用方只存档记 INFO（10.1 驱动上的表现是上板基线）。
function Get-D3d11ProbeVerdict([string[]]$Lines, [bool]$D3d111, [string]$ExpectLevel = '11_1') {
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  if (-not $res.Count) { return [pscustomobject]@{ Ok = $false; Note = 'no RESULT line' } }
  $fail0 = $res[0] -match 'fail=0'
  $fl = $res[0] -match ('fl=' + [regex]::Escape($ExpectLevel) + '\b')
  if (-not $D3d111) {
    return [pscustomobject]@{ Ok = ($fail0 -and $fl); Note = "last RESULT: $(Short $res[0] 110)" }
  }
  $tags = 'd3d111_ifaces', 'd3d111_clearview', 'd3d111_discard', 'd3d111_vs_cb1'
  $got = @{}
  foreach ($t in $tags) { $got[$t] = @($Lines | Where-Object { $_ -match "TEST $t\s+PASS\s*$" }).Count }
  $missing = @($tags | Where-Object { $got[$_] -eq 0 })
  $ok = $fail0 -and $fl -and ($missing.Count -eq 0)
  $note = "last RESULT: $(Short $res[0] 110); TEST (line-end match): " + (($tags | ForEach-Object { "$_ x$($got[$_])" }) -join ', ')
  if ($missing.Count) { $note += "; missing PASS: $($missing -join ', ')" }
  return [pscustomobject]@{ Ok = $ok; Note = $note }
}

# D11（D11-VAL-REG）：功能等级回归判据。开关只认探针进程的环境变量 RK_UMD_FL11=1；缺省（不设）报 11_1，
# 两个关闭开关（RK_UMD_FL11=0 → 10_1、RK_UMD_FL111=0 → 11_0）把它压下去。每轮从用户态驱动日志的
# 档位行/等级行看档位与来源（见 Get-Fl11LevelSourceVerdict），探针末行 RESULT 判 fail=0 与等级。
# 探针缺席由调用方记 INFO 跳过，不判失败。（写成函数：test-tools 的 AST 抽取只取函数体）。
# D11 第二段：功能等级的档位行（GetCaps，写最高档与起作用的那一处）与等级行（CreateDevice，
# 写运行时选中的档、数值、Flags 与来源）。两行都写等级名与来源；来源串来自 UmdPolicy.h 的
# FlLevelCapSourceName（default / env … / file …），测试开关另有 env RK_UMD_FL11=1。
# 行首是 DebugPrintf 的函数名。$Lines = 探针这一次运行的用户态日志段落（调用方已用
# Get-UmdLogSection 按段落头 tick 挑过）。返回 Rows（全部这样的行）、GetCaps、CreateDevice。
function Get-Fl11LevelRowFacts([string[]]$Lines) {
  $srcNames = @(
    'env RK_UMD_FL11=0', 'env RK_UMD_FL111=0', 'env RK_UMD_FL11=1',
    'file C:\rock5t\rk_umd_fl11_off.txt', 'file C:\rock5t\rk_umd_fl111_off.txt',
    'file rk_umd_fl11_off.txt next to the dll', 'file rk_umd_fl111_off.txt next to the dll',
    'default'
  )
  $rows = [Collections.Generic.List[object]]::new()
  foreach ($l in $Lines) {
    # 行首与小节名取 reporting/README.md 的原文：GetCaps 的档位行是 `GetCaps: fl level: …`，
    # CreateDevice 的等级行是 `CreateDevice: device pipeline level …`。别的含等级名的行
    #（例如旧的 `GetCaps: d3d11 switch: … FL stays 10_1 (default)`）不算，免得把开关行当档位行。
    $entry = if ($l -match '^GetCaps: fl level: ') { 'GetCaps' } elseif ($l -match '^CreateDevice: device pipeline level ') { 'CreateDevice' } else { continue }
    $m = [regex]::Match($l, '\b(9_[123]|10_[01]|11_[01])\b')
    if (-not $m.Success) { continue }
    $hit = @($srcNames | Where-Object { $l.Contains($_) })
    if (-not $hit.Count) { continue }
    $source = if ($hit -contains 'default') { 'default' } else { $hit[0] }
    $rows.Add([pscustomobject]@{ Entry = $entry; Level = $m.Groups[1].Value; Source = $source; Line = $l })
  }
  return [pscustomobject]@{
    Rows         = [object[]]$rows.ToArray()
    GetCaps      = [object[]]@($rows | Where-Object { $_.Entry -eq 'GetCaps' })
    CreateDevice = [object[]]@($rows | Where-Object { $_.Entry -eq 'CreateDevice' })
  }
}
# $Entry = GetCaps（最高档）或 CreateDevice（选中的档）；$ExpectLevel 是档名（10_1 / 11_0 /
# 11_1），空串表示只判来源不判等级（CreateDevice 的等级是运行时建 DDI 设备时给的那一档，
# 与探针请求的应用可见等级不一定相同，见 Get-Fl11ProbeVerdict 的注释）；$ExpectSource 是
# FlLevelCapSourceName 的原文或测试开关的 env RK_UMD_FL11=1。
# 一行都没有时判失败并写出见到的行：没有档位行就看不出这次为什么报这一档。
function Get-Fl11LevelSourceVerdict([string[]]$Lines, [string]$Entry, [string]$ExpectLevel, [string]$ExpectSource) {
  if (-not $Lines -or -not $Lines.Count) {
    return [pscustomobject]@{ Ok = $false; Note = 'no UMD log lines from this run (cannot judge the level line source: was the probe log path right?)' }
  }
  $f = Get-Fl11LevelRowFacts $Lines
  $rows = @(if ($Entry -eq 'GetCaps') { $f.GetCaps } elseif ($Entry -eq 'CreateDevice') { $f.CreateDevice } else { $f.Rows })
  if (-not $rows.Count) {
    $seen = @($f.Rows | ForEach-Object { "$($_.Entry):$($_.Level)/$($_.Source)" }) -join ', '
    return [pscustomobject]@{ Ok = $false; Note = "no $Entry level line with a known source (level lines seen: $(if ($seen) { $seen } else { 'none' }))" }
  }
  $bad = @($rows | Where-Object { ($ExpectLevel -and $_.Level -ne $ExpectLevel) -or $_.Source -ne $ExpectSource })
  $want = if ($ExpectLevel) { $ExpectLevel } else { 'any level' }
  $note = "$Entry level line x$($rows.Count) (want $want, source '$ExpectSource'): " + (($rows | ForEach-Object { "$($_.Level)/$($_.Source)" }) -join ', ')
  if ($bad.Count) { $note += '; first: ' + (Short $bad[0].Line 120) }
  return [pscustomobject]@{ Ok = ($bad.Count -eq 0); Note = $note }
}
# 开关开那轮：RESULT 行独占一行，判 fail=0 与期望等级（缺省 11_0；探针打印的是运行时给到的等级）。
# $AllowSkip 点名允许记 SKIP 的项：SKIP 不算对也不算错，但板上判据只许探针还没做到的那几项，
# 其余项 SKIP 判失败：没有验证到的项不能算通过。
# $UmdLines 给出时另要一行"运行时认下"的等级行（reporting/README.md 的原文：
# `CreateDevice: device pipeline level <档> (…)`）。等级行写的是运行时建 DDI 设备时给的那一档：
# 运行时按 GetCaps 报的最高档建设备，探针请求 11_0 时这一行仍是 11_1（电脑实测，见
# docs/d3d11/validation/regression/README.md）。因此只要求它不低于期望等级，具体档位与来源由
# 调用方另用 Get-Fl11LevelSourceVerdict 判。传 $null 表示调用方不判这一项（旧调用照旧）。
function Get-Fl11ProbeVerdict([string[]]$Lines, [string]$ExpectLevel = '11_0', [string[]]$AllowSkip = @(), [string[]]$UmdLines = $null) {
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  if (-not $res.Count) { return [pscustomobject]@{ Ok = $false; Note = 'no RESULT line' } }
  $fail0 = $res[0] -match 'fail=0'
  $fl = $res[0] -match ('fl=' + [regex]::Escape($ExpectLevel) + '\b')
  $skipped = @($Lines | Where-Object { $_ -match '^TEST\s+(\S+)\s+SKIP\b' } | ForEach-Object { [regex]::Match($_, '^TEST\s+(\S+)\s+SKIP\b').Groups[1].Value })
  $unwanted = @($skipped | Where-Object { $AllowSkip -notcontains $_ })
  $note = "last RESULT: $(Short $res[0] 110)"
  if ($skipped.Count) { $note += "; SKIP: $($skipped -join ', ')" }
  if ($unwanted.Count) { $note += "; SKIP not allowed: $($unwanted -join ', ')" }
  $accOk = $true
  if ($null -ne $UmdLines) {
    $rank = @{ '9_1' = 1; '9_2' = 2; '9_3' = 3; '10_0' = 4; '10_1' = 5; '11_0' = 6; '11_1' = 7 }
    $want = if ($rank.ContainsKey($ExpectLevel)) { $rank[$ExpectLevel] } else { 0 }
    $dev = @((Get-Fl11LevelRowFacts $UmdLines).CreateDevice | Where-Object { $rank[$_.Level] -ge $want })
    $accOk = ($dev.Count -ge 1)
    if (-not $UmdLines.Count) {
      $note += '; no UMD log lines from this run (cannot judge the runtime-accepted level line)'
    } elseif (-not $dev.Count) {
      $other = @($UmdLines | Where-Object { $_ -match '^CreateDevice: device pipeline level ' } | Select-Object -Last 1)
      $note += "; no runtime-accepted level line at or above $ExpectLevel (CreateDevice: device pipeline level …)" + $(if ($other.Count) { '; last: ' + (Short $other[0] 110) } else { '' })
    }
  }
  return [pscustomobject]@{ Ok = ($fail0 -and $fl -and ($unwanted.Count -eq 0) -and $accOk); Note = $note }
}
# -tess 那一轮：判 fail=0、skip=0，没有白名单。曲面细分的六项曾有的已知失败（流输出 0 条记录、
# 条数不符、光栅像素不符）在 30.0.1108.649 起全部通过：docs/d3d11/tessellation/tess-gs-so/testing.md
# 的验证记录里 ARM64 与 x64 都是 pass=14 fail=0，30.0.1205.251 三个架构是 RESULT pass=14 fail=0 skip=0。
# 因此任何 FAIL 都判失败并写出项名，不能再当成已知失败放行。细分组在被测侧建不成外壳或域、
# 编不出字节码、建不成流输出对象时整组或其中几项没跑过，记 SKIP；SKIP 一律判失败，没验证到的项不能算通过。
function Get-Fl11TessVerdict([string[]]$Lines) {
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  if (-not $res.Count) { return [pscustomobject]@{ Ok = $false; Note = 'no RESULT line' } }
  $skip0 = $res[0] -match 'skip=0\b'
  $failed = @($Lines | Where-Object { $_ -match '^TEST\s+(\S+)\s+FAIL\b' } | ForEach-Object { [regex]::Match($_, '^TEST\s+(\S+)\s+FAIL\b').Groups[1].Value })
  $failCount = if ($res[0] -match 'fail=(\d+)') { [int]$Matches[1] } else { -1 }
  $note = "last RESULT: $(Short $res[0] 110)"
  if ($failed.Count) { $note += "; FAIL: $($failed -join ', ')" }
  $countOk = ($failCount -eq $failed.Count)
  if (-not $countOk) { $note += "; RESULT fail=$failCount but $($failed.Count) FAIL line(s)" }
  return [pscustomobject]@{ Ok = ($skip0 -and $countOk -and ($failed.Count -eq 0)); Note = $note }
}

# 拒绝名单三判据的判定（纯函数）。$Lines 是探针输出，$UmdLines 是探针自己那份用户态日志
# （C:\rock5t\tmp\d3d10umd-<探针 pid>.log），$WantDeny：$true = 这轮该被拒（RK_UMD_DENY 点名或 `*`），
# $false = 缺省放行。被拒的板上原样：每个功能等级 hr=0x887a0004、RESULT 带 fl=none 且 exit=1、UMD 日志
# 只有 REFUSE 行（deny: env；旧包的 `!*` 是 REJECT 形态）。
# 只判探针进程自己、本次运行的段落。同一 pid 的日志文件里可能有别的进程写的段落，例如系统的 DXGI 适配器
# 缓存程序 dxgiadaptercache.exe：它不带探针的环境变量，按缺省放行，它的 ACCEPT 不能算进拒绝判定。也可能
# 留着上一次开机的探针段落：段落头的 tick 是 32 位值，上一次开机跑得更久时它比本次起点还大，单看 tick 认
# 不出来。因此段落的 process 字段要是探针程序名，log start 的本地时间也不早于启动探针的时刻（$StartTime；
# 不给时只按进程名判）。缺省放行那一轮另按 $ExpectLevel 判 RESULT 的 fl（第二段起缺省 11_1；板上有
# 功能等级关闭文件时由调用方传 10_1 / 11_0）。
function Get-DenylistVerdict([string[]]$Lines, [string[]]$UmdLines, [bool]$WantDeny, [string]$ProbeProcess = 'd3d11probe.exe', [datetime]$StartTime = [datetime]::MinValue, [string]$ExpectLevel = '11_1') {
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $own = [Collections.Generic.List[string]]::new()
  $sec = $null
  foreach ($l in $UmdLines) {
    if ($l -match '^=== d3d10umd \S+ log, pid \d+, process (.+)$') {
      $sec = @{ Process = $Matches[1]; Time = $null; Own = $false }
      continue
    }
    if ($null -ne $sec -and $null -eq $sec.Time -and $l -match '^=== log start: (\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}) local') {
      $sec.Time = [datetime]::ParseExact($Matches[1], 'yyyy-MM-dd HH:mm:ss', [Globalization.CultureInfo]::InvariantCulture)
      $byName = ((Split-Path -Leaf $sec.Process) -ieq $ProbeProcess)
      $byTime = ($StartTime -eq [datetime]::MinValue) -or ($sec.Time.AddSeconds(1) -ge $StartTime)
      $sec.Own = ($byName -and $byTime)
      continue
    }
    if ($null -eq $sec -or $sec.Own) { $own.Add($l) }
  }
  $probe = [regex]::Escape($ProbeProcess)
  $accept = @($own | Where-Object { $_ -match ('ACCEPT process ' + $probe + ' \(default\)') })
  $refuse = @($own | Where-Object { $_ -match ('REFUSE process ' + $probe + ' \(deny: env\)') })
  $bad = @()
  if (-not $res.Count) {
    $bad += 'probe output has no RESULT line'
  } else {
    if ($WantDeny -and $res[0] -notmatch 'fl=none') { $bad += "expected fl=none in the refused run, got: $(Short $res[0] 90)" }
    if ($WantDeny -and $res[0] -notmatch 'exit=1') { $bad += "expected exit=1 in the RESULT line, got: $(Short $res[0] 90)" }
    if (-not $WantDeny -and $res[0] -notmatch ('fl=' + [regex]::Escape($ExpectLevel) + '\b')) { $bad += "expected fl=$ExpectLevel in the default run, got: $(Short $res[0] 90)" }
  }
  if ($WantDeny) {
    if (-not $refuse.Count) { $bad += "UMD log has no 'REFUSE process d3d11probe.exe (deny: env)'" }
    if ($accept.Count) { $bad += 'UMD log has an ACCEPT line in the refused run' }
  } else {
    if (-not $accept.Count) { $bad += "UMD log has no 'ACCEPT process d3d11probe.exe (default)'" }
  }
  $note = "last RESULT: $(if ($res.Count) { Short $res[0] 90 } else { 'none' }); UMD log: ACCEPT(default) x$($accept.Count), REFUSE(deny: env) x$($refuse.Count)"
  if ($bad.Count) { $note += '; ' + ($bad -join '; ') }
  return [pscustomobject]@{ Ok = ($bad.Count -eq 0); Note = $note }
}
# 等设备回到 OK（restart-device 之后；最多 $Sec 秒）
function Wait-DevOk([int]$Sec = 60) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  do { $st = Get-DevState; if ($st.Status -eq 'OK') { return $st }; Start-Sleep -Milliseconds 500 } while ($sw.Elapsed.TotalSeconds -lt $Sec)
  return (Get-DevState)
}
# 包版本：变体 INF 的 DriverVer 第 2 段（tools\build.ps1 改写它；格式为"DriverVer   = <月>/<日>/<年>,<版本>"）
function Get-PackageVersion([string]$V = $Variant) {
  $infs = @((Join-Path $Package $VariantInfo[$V].Inf)) + @(Get-ChildItem -LiteralPath (Join-Path $Package $V) -Filter '*.inf' -File -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
  foreach ($c in $infs) {
    if (-not (Test-Path -LiteralPath $c)) { continue }
    foreach ($l in (Get-Content -LiteralPath $c)) { if ($l -match '^\s*DriverVer\s*=\s*[^,]+,\s*([0-9][^\s,]*)') { return $Matches[1] } }
  }
  return ''
}
# 版本段比较：设备 DriverVersion 与 INF DriverVer 的段数可能不同（三位与四位，Windows 把缺省段补 0 展示），
# 按点分段数值比较、短的补 0；任一段非纯数字 → 不等。
function Test-VersionEq([string]$A, [string]$B) {
  if (-not $A -or -not $B) { return $false }
  $pa = @($A -split '\.' | Where-Object { $_ -ne '' }); $pb = @($B -split '\.' | Where-Object { $_ -ne '' })
  $n = [Math]::Max($pa.Count, $pb.Count)
  while ($pa.Count -lt $n) { $pa += '0' }
  while ($pb.Count -lt $n) { $pb += '0' }
  for ($i = 0; $i -lt $n; $i++) {
    if (($pa[$i] -notmatch '^\d+$') -or ($pb[$i] -notmatch '^\d+$')) { return $false }
    if ([int]$pa[$i] -ne [int]$pb[$i]) { return $false }
  }
  return $true
}
# 报表级。内核日志里两行写接口级别：DriverEntry 的 `loaded (WDDM <名> interface 0x<版本>` 与 StartDevice 的
# `start device: rk3588gpu <版本> (WDDM <名>, driver interface version 0x<版本>)`。两行都要等于 -ExpectWddm；两行都没有
# （窗口不完整）只记 INFO，两行不一致或有一行不等判失败。纯函数：喂 Get-LogWindow 的全文与期望值。
# $Source / $WaitSec 只改"两行都没有"那条说明——接口级别一步喂的是设备重启之后那一段，来源与等待上限写进值里。
function Get-WddmLevelVerdict([string[]]$Lines, [string]$Expect, [string]$Source = 'the window', [int]$WaitSec = 0) {
  $lv = ''; $li = ''; $sv = ''; $si = ''
  $loaded = @($Lines | Where-Object { $_ -match '\bloaded \(WDDM ([0-9.]+) interface 0x([0-9a-fA-F]+)' } | Select-Object -Last 1)
  $start = @($Lines | Where-Object { $_ -match 'start device: rk3588gpu \S+ \(WDDM ([0-9.]+), driver interface version 0x([0-9a-fA-F]+)' } | Select-Object -Last 1)
  if ($loaded.Count) { if ($loaded[0] -match '\bloaded \(WDDM ([0-9.]+) interface 0x([0-9a-fA-F]+)') { $lv = $Matches[1]; $li = '0x' + $Matches[2].ToLowerInvariant() } }
  if ($start.Count) { if ($start[0] -match 'start device: rk3588gpu \S+ \(WDDM ([0-9.]+), driver interface version 0x([0-9a-fA-F]+)') { $sv = $Matches[1]; $si = '0x' + $Matches[2].ToLowerInvariant() } }
  $note = "loaded line: $(if ($lv) { "WDDM $lv interface $li" } else { 'absent' }); start-device line: $(if ($sv) { "WDDM $sv interface $si" } else { 'absent' }); want WDDM $Expect"
  if (-not $lv -and -not $sv) {
    $why = if ($WaitSec -gt 0) { "$Source has neither line: the driver did not write the start-device line within $WaitSec s" } else { "neither line is in $Source; -LogWaitSec may be too short" }
    return [pscustomobject]@{ Ok = $null; Note = "$note - not judged ($why)" }
  }
  $bad = @()
  if ($lv -and ($lv -ne $Expect)) { $bad += "the loaded line says WDDM $lv" }
  if ($sv -and ($sv -ne $Expect)) { $bad += "the start-device line says WDDM $sv" }
  if ($lv -and $sv -and ($lv -ne $sv)) { $bad += "the two lines disagree ($lv vs $sv)" }
  if ($bad.Count) { return [pscustomobject]@{ Ok = $false; Note = "$note; $($bad -join '; ')" } }
  [pscustomobject]@{ Ok = $true; Note = $note }
}
# -HwSch 的三项判据。能力步只要求读到三个位；Enabled=0 由 kmtsmoke 的 exit 2 转 INFO 跳过。
# 能力步的末行：旧写法 RESULT FAIL 照原样判失败，计数写法 fail 或 exit 不为 0 判失败（Get-KmtResultVerdict）。
function Get-HwSchCapsVerdict([string[]]$Lines, [int]$ExitCode, [bool]$TimedOut) {
  $cap = @($Lines | Where-Object { $_ -match '^WDDM27 adapter=.*\bHwSchSupported=\d+\b.*\bHwSchEnabled=\d+\b.*\bHwSchEnabledByDefault=\d+\b' } | Select-Object -Last 1)
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $note = "exit $ExitCode$(if ($TimedOut) { ', HUNG' }); $(if ($cap.Count) { $cap[0] } else { 'no WDDM27 caps line with all three HwSch bits' })"
  $resFail = $res.Count -and ($res[0] -match '^RESULT FAIL' -or (Get-KmtResultVerdict $res[0]) -eq 'FAIL')
  if ($TimedOut -or $ExitCode -ne 0 -or -not $cap.Count -or $resFail) {
    return [pscustomobject]@{ Ok = $false; Enabled = $false; Note = $note }
  }
  $enabled = $false
  if ($cap[0] -match '\bHwSchEnabled=(\d+)\b') { $enabled = ([int]$Matches[1] -ne 0) }
  [pscustomobject]@{ Ok = $true; Enabled = $enabled; Note = $note }
}
function Get-HwSchSmokeVerdict([string[]]$Lines, [int]$ExitCode, [bool]$TimedOut) {
  $skip = @($Lines | Where-Object { $_ -match 'step=hwqueue_skip\b' } | Select-Object -Last 1)
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $last = if ($res.Count) { $res[0] } else { 'no RESULT line' }
  if (-not $TimedOut -and $ExitCode -eq 2 -and $skip.Count -and $last -match '^RESULT INFO mode=hwqueue(?:_prio)?\b') {
    return [pscustomobject]@{ Ok = $null; Ran = $false; Note = "skipped (exit 2): $($skip[0])" }
  }
  if (-not $TimedOut -and $ExitCode -eq 0 -and $last -match '^RESULT PASS mode=hwqueue\b') {
    return [pscustomobject]@{ Ok = $true; Ran = $true; Note = "exit 0; $last" }
  }
  [pscustomobject]@{ Ok = $false; Ran = $false; Note = "exit $ExitCode$(if ($TimedOut) { ', HUNG' }); $last; want exit 0 + RESULT PASS, or exit 2 + hwqueue_skip + RESULT INFO" }
}
function Get-HwSchLogVerdict([string[]]$Lines, [bool]$Complete, [bool]$Ran) {
  if (-not $Ran) { return [pscustomobject]@{ Ok = $null; Note = 'not judged: kmtsmoke -hwqueue did not pass (skipped or failed)' } }
  # 硬件队列三项计数由 HwDdi 循环接在 ddi 计数块最末（driver/ddi.c 的计数日志），384 字节行缓冲满会续行
  # 'ddi counts (cont.):'（driver/ddi.c:2342-2344；板上 20261029-t4b6 该块 3 行）→ 计数不在块头行，单行正则必落空。
  # 按块聚合再匹配：块头行起、'(cont.)' 续行接上、其余行封块（续行口径同 Find-StopBlockEnd），再取含
  # CreateHwQueue 的最后一块（Where-Object + Select-Object -Last 1 沿用原口径）。
  # 按 CreateHwQueue 找块、只判 CreateHwQueue 与 SubmitCommandToHwQueue：本系统的 D3DKMTCreateHwContext 到不了
  # 驱动，系统是在带 HwQueueSupported 的上下文上建队列（docs/kmd/hw-scheduling/hw-queues/design.md），计数块又不写
  # 取值为 0 的项，所以块里没有 CreateHwContext 是正常的。CreateHwContext 只写进说明，缺失按 0 记，不判失败。
  $blocks = @(); $cur = $null
  foreach ($l in $Lines) {
    if ($l -match 'diag: stop device: ddi counts:') { if ($null -ne $cur) { $blocks += $cur }; $cur = $l; continue }
    if ($null -ne $cur -and $l -match 'diag: stop device: ddi counts \(cont\.\):') { $cur = "$cur $l"; continue }
    if ($null -ne $cur) { $blocks += $cur; $cur = $null }
  }
  if ($null -ne $cur) { $blocks += $cur }
  $stop = @($blocks | Where-Object { $_ -match '\bCreateHwQueue=\d+\b' } | Select-Object -Last 1)
  if (-not $stop.Count) {
    if (-not $Complete) { return [pscustomobject]@{ Ok = $null; Note = 'not judged: no complete stop-device DDI counter block in the kernel log window' } }
    return [pscustomobject]@{ Ok = $false; Note = 'the complete kernel log window has no stop-device DDI counter block with CreateHwQueue' }
  }
  $names = @('CreateHwContext', 'CreateHwQueue', 'SubmitCommandToHwQueue')
  $values = @{}
  $bad = @()
  foreach ($name in $names) {
    if ($stop[0] -match ("\b" + $name + '=(\d+)\b')) { $values[$name] = [uint64]$Matches[1] } else { $values[$name] = [uint64]0 }
  }
  foreach ($name in @('CreateHwQueue', 'SubmitCommandToHwQueue')) {
    if ($values[$name] -eq 0) { $bad += "$name is missing or 0" }
  }
  $note = "CreateHwContext=$($values.CreateHwContext), CreateHwQueue=$($values.CreateHwQueue), SubmitCommandToHwQueue=$($values.SubmitCommandToHwQueue); CreateHwQueue and SubmitCommandToHwQueue must be > 0 (CreateHwContext is informational: this system builds queues on contexts that carry HwQueueSupported and never calls CreateHwContext)"
  if ($bad.Count) { return [pscustomobject]@{ Ok = $false; Note = "$note; $($bad -join '; ')" } }
  [pscustomobject]@{ Ok = $true; Note = $note }
}
# -HwSch 时第 3 步的路径判据（纯函数，输入是 kmtsmoke 的输出行）：系统对这块适配器打开硬件调度时，缺省各模式必须
# 走硬件队列链——上下文带 HwQueueSupported、每个上下文一条硬件队列、提交走 SubmitCommandToHwQueue、等待走进度栅栏。
# kmtsmoke 在每轮开头打一行 `step=chain_path`，写明本次的 path= 与读到的 HwSchEnabled=；两者要一致：
#   path=hwqueue  ⟺ HwSchEnabled=1
#   path=software ⟺ HwSchEnabled=0（系统没打开，这一轮压不到新路径，照旧判过）
# 没有这一行、或能力查询本身失败（caps_ok=0）时判不通过：证明不了这一轮走的是哪条路。
function Get-ChainPathVerdict([string[]]$Lines) {
  $cp = @($Lines | Where-Object { $_ -match 'step=chain_path\b' } | Select-Object -Last 1)
  if (-not $cp.Count) {
    return [pscustomobject]@{ Ok = $false; Path = ''; Note = 'no step=chain_path line: the run does not say which chain it took' }
  }
  $line = $cp[0]
  if ($line -match '\bcaps_ok=0\b') {
    return [pscustomobject]@{ Ok = $false; Path = 'software'; Note = "$line; the caps query failed, so HwSchEnabled=1 cannot be proven" }
  }
  $path = ''
  if ($line -match '\bpath=(\w+)\b') { $path = $Matches[1] }
  $enabled = $null
  if ($line -match '\bHwSchEnabled=(\d+)\b') { $enabled = ([int]$Matches[1] -ne 0) }
  if (-not $path -or $null -eq $enabled) {
    return [pscustomobject]@{ Ok = $false; Path = $path; Note = "$line; want path= and HwSchEnabled= on the same line" }
  }
  $want = if ($enabled) { 'hwqueue' } else { 'software' }
  if ($path -ne $want) {
    return [pscustomobject]@{ Ok = $false; Path = $path; Note = "$line; HwSchEnabled=$(if ($enabled) { 1 } else { 0 }) needs path=$want" }
  }
  if ($enabled) {
    return [pscustomobject]@{ Ok = $true; Path = $path; Note = "$line; the OS opened hardware scheduling, so this run went through hardware queues" }
  }
  [pscustomobject]@{ Ok = $true; Path = $path; Note = "$line; the OS has hardware scheduling off, so this run exercised the software chain" }
}
# 新路径上装包不许改动显示状态：第 1 步用 install-resident.ps1 -Display gpu 原地升级，
# R1 / R9 判 GpuDisplay 非 0、DisableAutoAcpiPostDeivce = 0、HDMI 不存在或停用、虚拟显示器未报屏；源数只记 INFO。
# kmtprobe 一律 -All（MCDM compute-only 不在 EnumAdapters2 缺省枚举）；-Variant wddm 时不带
function Get-ProbeArgs([string[]]$Sub) {
  $a = [Collections.Generic.List[string]]::new()
  foreach ($x in $Sub) { $a.Add($x) }
  if ($VariantInfo[$Variant].All) { $a.Add('-All') }
  return $a.ToArray()
}
# ---- 本次开机的显示路径（新路径 = GPU 内核驱动自己出显示） ----
# 按词判断启动选项里有没有标记：空白分词、词首去掉一个 '/'、不分大小写，标记只是别的词的一部分不算
# （与驱动同口径：见 driver/dispout_calc.c 的词匹配函数）。
function Test-BootMarker([string]$Options) {
  if (-not $Options) { return $false }
  foreach ($w in ($Options -split '[\s\x00]+')) { if (($w -replace '^/', '') -ieq $BootMarker) { return $true } }
  return $false
}
# 路径判定（纯函数，单测直接喂板上的 SystemStartOptions 与 GpuDisplay）：本次开机的启动选项带标记，或
# Parameters\GpuDisplay 非 0 → 新路径；否则旧路径。返回 Path（gpu / legacy）、New、Basis（判据原文）。
function Get-DisplayPath([string]$StartOptions, [string]$GpuDisplay) {
  $marked = Test-BootMarker $StartOptions
  $regOn = ($GpuDisplay -match '^\d+$') -and ([int]$GpuDisplay -ne 0)
  $basis = if ($marked -and $regOn) { "boot option $BootMarker and Parameters\GpuDisplay $GpuDisplay" }
  elseif ($marked) { "boot option $BootMarker in this boot's SystemStartOptions" }
  elseif ($regOn) { "Parameters\GpuDisplay $GpuDisplay (persistent switch)" }
  else { "no $BootMarker boot option, Parameters\GpuDisplay $(if ($GpuDisplay) { $GpuDisplay } else { 'unset' })" }
  return [pscustomobject]@{ Path = $(if ($marked -or $regOn) { 'gpu' } else { 'legacy' }); New = ($marked -or $regOn); Basis = $basis; BootMarked = $marked; GpuDisplay = $GpuDisplay }
}
# 读本机现状判路径。SystemStartOptions 是内核按本次开机的启动项 loadoptions 写的，驱动读的也是它
# （driver/dispout_core.c 的显示路径判定）；GpuDisplay 在服务键 Parameters 下。
function Read-DisplayPath {
  $opt = ''
  $ctl = Get-ItemProperty -LiteralPath $CtlKey -ErrorAction SilentlyContinue
  if ($ctl -and $ctl.PSObject.Properties['SystemStartOptions']) { $opt = [string]$ctl.SystemStartOptions }
  $gd = 'unset'
  $par = Get-ItemProperty -LiteralPath $GpuParamsKey -ErrorAction SilentlyContinue
  if ($par -and $par.PSObject.Properties['GpuDisplay']) { $gd = [string]$par.GpuDisplay }
  return (Get-DisplayPath $opt $gd)
}
# 现状行（每次回归只多这一行，不占步骤号）。回归只在 GPU 显示上跑，旧路径只能经存档的回退包回去。
function Format-DisplayPath($p) {
  if ($p.New) { return "  display path: gpu ($($p.Basis)); the GPU kernel driver owns port 0, the HDMI display device stays off and the virtual display may be enabled without reported monitors" }
  return "  display path: not the GPU display ($($p.Basis)); the regression runs on the long-term GPU display only"
}
# rk3588disp 服务的 Start：3 = 按设备启动（旧路径），4 = 停用（新路径上设备停不掉时的替代做法）
function Get-DispServiceStart {
  $p = Get-ItemProperty -LiteralPath $DispSvcKey -ErrorAction SilentlyContinue
  if ($p -and $p.PSObject.Properties['Start']) { return [int]$p.Start }
  return $null
}
# ConfigManagerErrorCode 是 PnpDevice.Problem 枚举，字符串是 CM_PROB_* 名，不是数字。归一为码值，日志照旧写
# problem 22/32；读不出或名字不认识时返回 $null（单测直接喂板上读到的值或枚举名）。
function ConvertTo-ProblemCode($Code) {
  if ($null -eq $Code) { return $null }
  $s = "$Code"
  if ($s -match '^\d+$') { return [int]$s }
  if ($s -eq 'CM_PROB_DISABLED') { return 22 }
  if ($s -eq 'CM_PROB_DISABLED_SERVICE') { return 32 }
  if ($s -eq 'CM_PROB_NONE') { return 0 }
  return $null
}
# 显示设备是否已停用（纯函数，单测直接喂板上读到的值）。22 = CM_PROB_DISABLED（手动停用；虚拟显示器未连接时
# 只有这个码）；HDMI 显示设备另认 32 = CM_PROB_DISABLED_SERVICE 且 rk3588disp 的 Start = 4（它是系统关键设备，
# 停不掉时用服务代替）。与 install-resident.ps1 的 Get-DisplayOffState 同一判据，改这里时那边一起改。
function Test-DisplayOff($Code, [string]$ServiceStart = '') {
  $c = ConvertTo-ProblemCode $Code
  if ($null -eq $c) { return $false }
  if ($c -eq 22) { return $true }
  if ($c -eq 32 -and "$ServiceStart" -eq '4') { return $true }
  return $false
}
# S2 的判据（纯函数，单测直接喂板上读到的值）：新 ACPI 表没有 HDMI 显示设备 → 通过（设备不存在不是错误）；
# 旧表有它且已停用（问题码 22，或 32 且 rk3588disp Start = 4）→ 通过；有且启用 → 失败。
function Get-HdmiDisplayVerdict([bool]$Present, [string]$Class, [string]$Status, $Code, [string]$ServiceStart) {
  if (-not $Present) { return [pscustomobject]@{ Ok = $true; Note = 'absent (the new ACPI table has no HDMI display device): nothing to disable' } }
  $t = "present, status $(if ($Status) { $Status } else { 'unreadable' }), class $(if ($Class) { $Class } else { 'unreadable' }), problem $(if ($null -ne $Code -and "$Code" -ne '') { $Code } else { 'unreadable' }), rk3588disp Start $(if ($ServiceStart) { $ServiceStart } else { 'absent' })"
  if ($Class -ne 'Display') { return [pscustomobject]@{ Ok = $false; Note = "$t; want class Display" } }
  if (Test-DisplayOff $Code $ServiceStart) { return [pscustomobject]@{ Ok = $true; Note = "$t (disabled)" } }
  return [pscustomobject]@{ Ok = $false; Note = "$t; want problem 22, or 32 with rk3588disp Start 4: the device is still enabled" }
}
# R1 / R9 只查当前在场的 PnP 设备。Monitor 即使不在活动 CCD 路径上，也仍是驱动报出的显示器。
# 固定 ContainerId 来自 idd/rk3588idd.cpp 的 kMonitorContainerIds；不按总屏数、名称或旧日志推断。
function Read-IddDisplayState {
  $s = [pscustomobject]@{ IddCodes = @(); IddEnumerated = $false; IddMonitorIds = @(); IddMonitorError = '' }
  try {
    # 一次枚举所有在场设备，避免无 Monitor 时按类查询抛“没有匹配项”，与真正的枚举失败混淆。
    $present = @(Get-PnpDevice -PresentOnly -ErrorAction Stop)
    $idd = @($present | Where-Object { $_.InstanceId -match '^(ROOT|SWD)\\.*RK3588IDD' })
    $monitors = @($present | Where-Object { $_.Class -eq 'Monitor' })
    $s.IddCodes = @($idd | ForEach-Object {
      if ($_.PSObject.Properties['ConfigManagerErrorCode']) {
        $code = ConvertTo-ProblemCode $_.ConfigManagerErrorCode
        if ($null -ne $code) { $code } else { $_.ConfigManagerErrorCode }
      } else { $null }
    })
    $s.IddEnumerated = $true
  } catch {
    $s.IddMonitorError = "Get-PnpDevice -PresentOnly failed: $($_.Exception.Message)"
    return $s
  }
  # 不存在或全部停用时无需读 Monitor 属性；未知问题码由判据拒绝，不能当成停用。
  if (-not @($s.IddCodes | Where-Object { $null -ne $_ -and $_ -eq 0 }).Count) { return $s }
  $containers = @(
    [guid]'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a50',
    [guid]'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a51',
    [guid]'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a52',
    [guid]'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a53'
  )
  $ids = [Collections.Generic.List[string]]::new()
  $errors = [Collections.Generic.List[string]]::new()
  foreach ($monitor in $monitors) {
    try {
      $prop = Get-PnpDeviceProperty -InstanceId $monitor.InstanceId -KeyName 'DEVPKEY_Device_ContainerId' -ErrorAction Stop
      $container = if ($prop -and $prop.PSObject.Properties['Data'] -and $prop.Data) { [guid]$prop.Data } else { throw 'ContainerId is unreadable' }
      if ($container -eq [guid]::Empty) { throw 'ContainerId is empty' }
      if ($containers -contains $container) { $ids.Add([string]$monitor.InstanceId) }
    } catch {
      # 物理屏属性读失败也不能当作“非 IDD”：这时无法证明报出的 IDD 显示器为零。
      $errors.Add("Monitor $($monitor.InstanceId) DEVPKEY_Device_ContainerId: $($_.Exception.Message)")
    }
  }
  $s.IddMonitorIds = @($ids | Select-Object -Unique)
  $s.IddMonitorError = $errors -join '; '
  return $s
}
# 纯判据保留 IddCodes；只有明确的 0/22 才算启用/停用。缺采集字段或枚举失败不能假通过。
function Get-IddDisplayVerdict($s) {
  $errorText = if ($s -and $s.PSObject.Properties['IddMonitorError']) { [string]$s.IddMonitorError } else { 'Monitor snapshot not read' }
  if (-not $s -or -not $s.PSObject.Properties['IddEnumerated'] -or $s.IddEnumerated -ne $true -or -not $s.PSObject.Properties['IddCodes']) {
    return [pscustomobject]@{ Ok = $false; Note = "state unknown: PnP enumeration not complete; $errorText" }
  }
  $codes = @($s.IddCodes)
  if (-not $codes.Count) { return [pscustomobject]@{ Ok = $true; Note = 'absent' } }
  $text = (@($codes | ForEach-Object { if ($null -ne $_ -and "$_" -ne '') { "$_" } else { 'unreadable' } }) -join '/')
  $normalized = @($codes | ForEach-Object { ConvertTo-ProblemCode $_ })
  if (@($normalized | Where-Object { $null -eq $_ -or ($_ -ne 0 -and $_ -ne 22) }).Count) {
    return [pscustomobject]@{ Ok = $false; Note = "present problem $text; state unknown: want problem 0 or 22 for every RK3588IDD device" }
  }
  if (-not ($normalized -contains 0)) { return [pscustomobject]@{ Ok = $true; Note = "present problem $text (all disabled)" } }
  if (-not $s.PSObject.Properties['IddMonitorIds'] -or $null -eq $s.IddMonitorIds -or -not $s.PSObject.Properties['IddMonitorError']) {
    return [pscustomobject]@{ Ok = $false; Note = "present problem $text; reported monitors unknown: Monitor snapshot not read" }
  }
  $ids = @($s.IddMonitorIds)
  if ($ids.Count) {
    return [pscustomobject]@{ Ok = $false; Note = "present and enabled (problem $text), reported monitors=$($ids.Count) [$($ids -join ', ')]; want no reported RK3588IDD Monitor devices$(if ($errorText) { "; $errorText" })" }
  }
  if ($errorText) { return [pscustomobject]@{ Ok = $false; Note = "present problem $text; reported monitors unknown: $errorText" } }
  return [pscustomobject]@{ Ok = $true; Note = "present problem $text, reported monitors=0 (enabled without reported RK3588IDD Monitor devices)" }
}
# 回归前后的显示状态。S8 仍只比较 GpuDisplay、AutoAcpiPost、Gpu、Hdmi 四项。
# R1 / R9 另判 HDMI 停用，以及虚拟显示器不存在、全停用或启用而未报屏；保留采集错误供结果行说明。
function Read-DisplayStateSnapshot([string]$SaveTo = '') {
  $gd = 'unset'
  $par = Get-ItemProperty -LiteralPath $GpuParamsKey -ErrorAction SilentlyContinue
  if ($par -and $par.PSObject.Properties['GpuDisplay']) { $gd = [string]$par.GpuDisplay }
  $post = 'unset'
  $gdi = Get-Item -LiteralPath $GdKey -ErrorAction SilentlyContinue
  if ($gdi -and ($gdi.GetValueNames() -contains $PostSwitch)) { $post = [string]$gdi.GetValue($PostSwitch) }
  $gpu = Get-DevState
  $disp = Get-PnpDevice -InstanceId $DispInstanceId -ErrorAction SilentlyContinue
  $dispOn = [bool]($disp -and $disp.Present)
  $idd = Read-IddDisplayState
  $s = [pscustomobject]@{
    GpuDisplay   = $gd
    AutoAcpiPost = $post
    Gpu          = if ($gpu.Present) { "$($gpu.Status)/$($gpu.Class)" } else { 'absent' }
    Hdmi         = if ($dispOn) { 'present' } else { 'absent' }
    HdmiCode     = if ($dispOn) { ConvertTo-ProblemCode $disp.ConfigManagerErrorCode } else { $null }
    DispStart    = Get-DispServiceStart
    IddCodes     = $idd.IddCodes
    IddEnumerated = $idd.IddEnumerated
    IddMonitorIds = $idd.IddMonitorIds
    IddMonitorError = $idd.IddMonitorError
  }
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, [string[]]@(Format-DisplayState $s), $Utf8) }
  return $s
}
# 一行日志（纯函数）：GpuDisplay=1 autoacpi_post=0 gpu=OK/Display hdmi=absent rk3588disp Start 4 idd=absent
function Format-DisplayState($s) {
  if ($null -eq $s) { return 'not read' }
  $h = if ($s.Hdmi -eq 'present') { "present problem $(if ($null -ne $s.HdmiCode -and "$($s.HdmiCode)" -ne '') { $s.HdmiCode } else { 'unreadable' })" } else { 'absent' }
  $i = (Get-IddDisplayVerdict $s).Note
  return "GpuDisplay=$($s.GpuDisplay) autoacpi_post=$($s.AutoAcpiPost) gpu=$($s.Gpu) hdmi=$h rk3588disp Start $(if ($null -ne $s.DispStart) { $s.DispStart } else { 'absent' }) idd=$i"
}
# 四项比较（纯函数）：返回不同项的清单，空 = 相同；任一侧取不到 → $null（不判）。用 ,$diff 返回，空数组才不会被
# 管道展开成 $null（调用方按 .Count 判）。四项：GpuDisplay、AutoAcpiPost、Gpu、Hdmi。
function Compare-DisplayState($Before, $After) {
  if ($null -eq $Before -or $null -eq $After) { return $null }
  $diff = @()
  foreach ($k in 'GpuDisplay', 'AutoAcpiPost', 'Gpu', 'Hdmi') { if ($Before.$k -ne $After.$k) { $diff += "$k $($Before.$k) -> $($After.$k)" } }
  return ,$diff
}
# R1 / R9 的判据（纯函数，单测直接喂板上读到的值）：GpuDisplay 非 0、DisableAutoAcpiPostDeivce = 0、GPU 显示设备
# OK/Display；HDMI 显示设备不存在或已停用；虚拟显示器不存在、全停用或启用而未报屏。
# 返回 Ok（$null = 整份状态没读到，不判；虚拟显示器状态未知则失败）、Note（逐条写出不符的原因）。
function Get-NewPathStateVerdict($State) {
  if ($null -eq $State) { return [pscustomobject]@{ Ok = $null; Note = 'display state not read (the registry and the device states could not be read)' } }
  $bad = [Collections.Generic.List[string]]::new()
  if (-not (($State.GpuDisplay -match '^\d+$') -and ([int]$State.GpuDisplay -ne 0))) { $bad.Add("GpuDisplay $($State.GpuDisplay), want non-zero") }
  if ("$($State.AutoAcpiPost)" -ne '0') { $bad.Add("DisableAutoAcpiPostDeivce $($State.AutoAcpiPost), want 0") }
  if ("$($State.Gpu)" -ne 'OK/Display') { $bad.Add("GPU display device $($State.Gpu), want OK/Display") }
  if ("$($State.Hdmi)" -eq 'present' -and -not (Test-DisplayOff $State.HdmiCode "$($State.DispStart)")) {
    $bad.Add("HDMI display device present and enabled (problem $(if ($null -ne $State.HdmiCode -and "$($State.HdmiCode)" -ne '') { $State.HdmiCode } else { 'unreadable' }), rk3588disp Start $(if ($null -ne $State.DispStart) { $State.DispStart } else { 'absent' })), want absent or disabled")
  }
  $idd = Get-IddDisplayVerdict $State
  if (-not $idd.Ok) { $bad.Add("virtual display $($idd.Note)") }
  $vals = Format-DisplayState $State
  if ($bad.Count) { return [pscustomobject]@{ Ok = $false; Note = "$vals; $($bad -join '; ')" } }
  return [pscustomobject]@{ Ok = $true; Note = "$vals (the persistent GPU display is in place)" }
}
# 源数（纯函数，INFO only）：kmtprobe enum 的类型行 `adapter=N luid=L sources=S type=…` 后面跟一行 `priv_nt=… ours=1`，
# 取 ours=1 那几个适配器的源数。开发板上两条路径、DisableAutoAcpiPostDeivce 0 和 1 下所有适配器都报 0
# 开发板实测如此，所以只记不判。
function Get-AdapterSources([string[]]$Lines) {
  $ads = [Collections.Generic.List[object]]::new()
  $cur = $null
  foreach ($l in @($Lines)) {
    $s = "$l"
    if ($s -match '\badapter=(\d+) luid=(\S+) sources=(\d+) type=\S+ render=(\d+) display=(\d+)') {
      $cur = [pscustomobject]@{ Index = $Matches[1]; Sources = [int]$Matches[3]; Render = [int]$Matches[4]; Display = [int]$Matches[5]; Ours = $null }
      $ads.Add($cur)
    } elseif ($s -match '\bpriv_nt=\S+\s+ours=(\d+)\b' -and $cur -and $null -eq $cur.Ours) { $cur.Ours = [int]$Matches[1] }
  }
  $mine = @($ads | Where-Object { $_.Ours -eq 1 })
  if (-not $mine.Count) { return 'no adapter with ours=1 in kmtprobe enum' }
  return (@($mine | ForEach-Object { "adapter $($_.Index) sources=$($_.Sources) display=$($_.Display)" }) -join ', ')
}
# ---- ICD 注册判据辅助（四个 ICD 值挂在 GPU 适配器的软件键上） ----
# disp 设备的软件键路径（旧包把四个 ICD 值留在这把键上；开发板实测：卸了 disp（设备回到无驱动态）时属性对象没有
# Data 成员，StrictMode 3 下 .Data 会抛 → 先判成员）
function Get-DispDriverKeyPath {
  $dp = Get-PnpDeviceProperty -InstanceId $DispInstanceId -KeyName 'DEVPKEY_Device_Driver' -ErrorAction SilentlyContinue
  if ($dp -and $dp.PSObject.Properties['Data'] -and $dp.Data) { return [string]$dp.Data }
  return ''
}
# GPU 适配器（$InstanceId）的软件键路径：四个 ICD 值在这把键上，V4w / S5~S7 先查它
function Get-GpuDriverKeyPath {
  $dp = Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName 'DEVPKEY_Device_Driver' -ErrorAction SilentlyContinue
  if ($dp -and $dp.PSObject.Properties['Data'] -and $dp.Data) { return [string]$dp.Data }
  return ''
}
# 一把软件键里有没有非空 VulkanDriverName（纯函数；$Sw = Get-ItemProperty 的键对象，单测直接喂板上注册表快照）
function Test-VkValueOnKey($Sw) {
  if (-not ($Sw -and $Sw.PSObject.Properties['VulkanDriverName'])) { return $false }
  return [bool]@($Sw.VulkanDriverName | Where-Object { $_ }).Count
}
function Test-GpuVkKey {
  $dk = Get-GpuDriverKeyPath
  if (-not $dk) { return $false }
  $sw = Get-ItemProperty -LiteralPath ("HKLM:\SYSTEM\CurrentControlSet\Control\Class\" + $dk) -ErrorAction SilentlyContinue
  return Test-VkValueOnKey $sw
}
function Test-DispVkKey {
  $dk = Get-DispDriverKeyPath
  if (-not $dk) { return $false }
  $sw = Get-ItemProperty -LiteralPath ("HKLM:\SYSTEM\CurrentControlSet\Control\Class\" + $dk) -ErrorAction SilentlyContinue
  return Test-VkValueOnKey $sw
}
# 现在哪把软件键带着 ICD 注册（纯函数，单测喂三种快照组合）：gpu = GPU 适配器键（新包，两条显示路径都判它）；
# disp = 旧包还把四个值留在 disp 键上（按它判并在结果行写明，不判失败）；none = 两把键都没有（只计算变体不注册，
# Vulkan 只剩 Khronos 键，同一机制）
function Get-IcdKeyMode([bool]$GpuHasVk, [bool]$DispHasVk) {
  if ($GpuHasVk) { return 'gpu' }
  if ($DispHasVk) { return 'disp' }
  return 'none'
}
# Khronos 注册在不在（HKLM\SOFTWARE\Khronos\Vulkan\Drivers 的值名 = $VkIcdJson）
function Test-KhronosIcd {
  $rk = $null
  try { $rk = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry64).OpenSubKey($VkRegSub, $false) } catch { return $false }
  if (-not $rk) { return $false }
  try { return [bool]($rk.GetValueNames() -contains $VkIcdJson) } finally { $rk.Dispose() }
}
# ---- OpenCL 轮：注册值与探针输出的判读（纯函数，test-tools.ps1 用 AST 取出来喂板上原文） ----
# 一个 OpenCL 注册值的判定。T7 在 Gpu_Software_AddReg 里写 REG_MULTI_SZ（0x00010000）、一条 %13% 全路径
# （driver/rk3588gpu.inf:152-153）。返回空串 = 这个值没问题；否则返回一句原因，写明值名与是哪一项不对：
#   $Kind = 注册表值类型（值不在时传 $null）；$Data = 数据（REG_MULTI_SZ 是数组）；
#   $Missing = 调用方用 Test-Path 判为不存在的那些路径（文件系统不在这里查，单测直接给结论）。
function Get-OpenClRegProblem([string]$Name, $Kind, $Data, [string[]]$Missing = @(), [string]$InfTag = 'rk3588gpu.inf_') {
  if ($null -eq $Kind) { return "${Name}: the value is absent" }
  if ($Kind -ne [Microsoft.Win32.RegistryValueKind]::MultiString) { return "${Name}: the value type is $Kind, not REG_MULTI_SZ" }
  $paths = @($Data | Where-Object { "$_" })
  if (-not $paths.Count) { return "${Name}: the value data is empty" }
  $re = "DriverStore\\FileRepository\\" + [regex]::Escape($InfTag)
  foreach ($p in $paths) {
    if ("$p" -notmatch $re) { return "${Name}: the path is not in the DriverStore folder %13% ($p)" }
    if ($Missing -contains "$p") { return "${Name}: the file is missing ($p)" }
  }
  return ''
}
# clprobe 的 RESULT 行：末行 RESULT pass=<n> fail=<n> exit=<n>。没有这一行时 Parsed = $false（进程崩了或挂住）。
function Get-OpenClProbeResult([string[]]$Lines) {
  $res = @($Lines | Where-Object { $_ -match '^RESULT pass=(\d+) fail=(\d+) exit=(-?\d+)\s*$' } | Select-Object -Last 1)
  if (-not $res.Count) { return [pscustomobject]@{ Parsed = $false; Pass = 0; Fail = 0; Exit = 1; Text = '' } }
  [void]($res[0] -match '^RESULT pass=(\d+) fail=(\d+) exit=(-?\d+)')
  return [pscustomobject]@{ Parsed = $true; Pass = [int]$Matches[1]; Fail = [int]$Matches[2]; Exit = [int]$Matches[3]; Text = $res[0] }
}
# clprobe 的平台名：每个平台一行 "platform[<n>] name=<名字>"。
function Get-OpenClPlatformNames([string[]]$Lines) {
  return @(foreach ($l in $Lines) { if ($l -match '^platform\[\d+\] name=(.+?)\s*$') { $Matches[1] } })
}
# clprobe 的模块行：platforms 之后每个文件名以 RusticlOpenCL 开头的模块一行 "   module <全路径>"。
function Get-OpenClModules([string[]]$Lines) {
  return @(foreach ($l in $Lines) { if ($l -match '^   module (\S.*?)\s*$') { $Matches[1] } })
}
# 一次 clprobe 运行的结论（纯函数）。$Mode：
#   icd    —— 直连 ICD（-icd）：只要末行 RESULT 的 fail=0。
#   loader —— 走系统加载器（-loader）：fail=0，且平台恰好一个、名字是 $WantPlatform（rusticl）。
#   module —— 走加载器，另要模块行里有 $WantModule（_x64 / _x86 实体）：垫片装的实体名与进程位数对得上。
# 只读 $Lines 里以 platform[ / module / RESULT 开头的行：rusticl 的 BO cache 行在标准错误，调用方传 Stdout。
function Get-OpenClVerdict([string[]]$Lines, [string]$Mode, [string]$WantPlatform = 'rusticl', [string]$WantModule = '') {
  $r = Get-OpenClProbeResult $Lines
  $plats = @(Get-OpenClPlatformNames $Lines)
  $mods = @(Get-OpenClModules $Lines)
  $miss = [Collections.Generic.List[string]]::new()
  if (-not $r.Parsed) { $miss.Add('no RESULT line') }
  elseif ($r.Fail -ne 0) { $miss.Add("fail=$($r.Fail), want 0") }
  if ($Mode -ne 'icd') {
    if ($plats.Count -ne 1) { $miss.Add("$($plats.Count) platform(s), want exactly 1") }
    elseif ($plats[0] -ne $WantPlatform) { $miss.Add("platform '$($plats[0])', want $WantPlatform") }
  }
  if ($Mode -eq 'module') {
    if (-not @($mods | Where-Object { $_ -match [regex]::Escape($WantModule) }).Count) {
      $miss.Add("no module line with $WantModule (modules: $(if ($mods.Count) { $mods -join ', ' } else { 'none' }))")
    }
  }
  $note = if ($r.Parsed) { $r.Text } else { 'no RESULT line' }
  if ($Mode -ne 'icd') { $note += "; platform(s): $(if ($plats.Count) { $plats -join ',' } else { 'none' })" }
  if ($Mode -eq 'module') { $note += "; module(s): $(if ($mods.Count) { $mods -join ',' } else { 'none' })" }
  if ($miss.Count) { $note += '; missing: ' + ($miss -join '; ') }
  return [pscustomobject]@{ Ok = ($miss.Count -eq 0); Note = $note }
}
# OpenCL 轮子进程要清掉的环境：RUSTICL_* 的开关会换掉实现，OCL_ICD_FILENAMES 会让加载器去读一个没注册的 DLL；
# 留着任何一个，判的就不再是"注册之后走系统加载器"那条路。
function Get-OpenClStripEnv {
  $names = [Collections.Generic.List[string]]::new()
  $names.Add('OCL_ICD_FILENAMES')
  foreach ($k in @([Environment]::GetEnvironmentVariables().Keys)) { if ("$k" -like 'RUSTICL_*') { $names.Add([string]$k) } }
  return $names.ToArray()
}
# 一次 vkmini（VK_LOADER_DEBUG=driver）输出的 loader 来源统计（V4w / S6 / S7 共用；stderr 已被 Invoke-Kmt 并进 .Lines）
# manifest 计数同时认 rk3588gpu.inf_ 与 rk3588disp.inf_ 两个 DriverStore 目录（新包的 JSON 在 gpu
# 目录，旧包在 disp 目录），DsGpu / DsDisp 分开计数进 note，看得出 ICD 实际来自哪边。
function Get-VkLoaderStats([object]$R) {
  $dup = @($R.Lines | Where-Object { $_ -match 'Skipping adding of json file' -and $_ -match 'due to duplication' -and $_ -match 'panfrost_icd\.aarch64\.json' })
  $khr = @($R.Lines | Where-Object { $_ -match 'Located json file' -and $_ -match 'Khronos' -and $_ -match [regex]::Escape($VkIcdJson) })
  $dsM = @($R.Lines | Where-Object { $_ -match 'Found ICD manifest file' -and $_ -match 'DriverStore\\FileRepository\\rk3588(gpu|disp)\.inf_' })
  $dsGpu = @($R.Lines | Where-Object { $_ -match 'Found ICD manifest file' -and $_ -match 'DriverStore\\FileRepository\\rk3588gpu\.inf_' }).Count
  $dsDisp = @($R.Lines | Where-Object { $_ -match 'Found ICD manifest file' -and $_ -match 'DriverStore\\FileRepository\\rk3588disp\.inf_' }).Count
  # DsSearch 改数"紧跟在 DriverStore manifest（gpu 或 disp 目录都算）的 Found 行之后的 Searching 行"。
  # 旧判据要 Searching 行自带
  # DriverStore 路径，但 loader 打印的是 JSON 里的 library_path（DriverStore 包是相对的 .\vulkan_panfrost.dll，板上
  # 20261011-205036 S6/S7 实测恒 0）；Found→Searching 相邻成对是 loader 的固定顺序（V4w 的 Khronos 行是
  # C:\rock5t\... 绝对路径、且前面没有 DriverStore manifest 行，配不上对，仍为 0，语义不变）。
  $dsS = 0
  $dsPending = $false
  foreach ($l in $R.Lines) {
    if ($l -match 'Found ICD manifest file') { $dsPending = [bool]($l -match 'DriverStore\\FileRepository\\rk3588(gpu|disp)\.inf_'); continue }
    if ($dsPending -and $l -match 'Searching for ICD drivers named') { $dsS++; $dsPending = $false }
  }
  $pnp = @($R.Lines | Where-Object { $_ -match 'Located json file' -and $_ -match 'from PnP registry' })
  $open = @($R.Lines | ForEach-Object { if ($_ -match 'windows_get_device_registry_files: opening device (\S+)') { $Matches[1] } } | Select-Object -Unique)
  $novd = @($R.Lines | Where-Object { $_ -match 'Does not contain a value for "VulkanDriverName"' })
  $mali = 0
  foreach ($l in @($R.Lines | Where-Object { $_ -match '^RESULT devices=\d+ mali=\d+' } | Select-Object -Last 1)) { if ($l -match 'mali=(\d+)') { $mali = [int]$Matches[1] } }
  return [pscustomobject]@{ Dup = $dup.Count; Khr = $khr.Count; DsManifest = $dsM.Count; DsSearch = $dsS; DsGpu = $dsGpu; DsDisp = $dsDisp; Pnp = $pnp.Count; Open = ($open -join ','); NoVd = $novd.Count; Mali = $mali }
}
# -Session1 计划任务动作 cmd.exe 的参数（原写法 %ERRORLEVEL% 在 cmd /c 一行里解析期就展开，恒记 0——
# 本机实测 'cmd /c exit 3' 记成 WGLTRI_EXIT_0；改 /v:on + !ERRORLEVEL! 延迟展开，/d 不跑用户的 AutoRun）
# $EnvSet 给 V11b 设 MESA_VK_WSI_DEBUG=sw。set 与 exe 在同一个 cmd 行里，退出码仍是 exe 的（set 恒成功）。
function Get-Session1CmdArgs([string]$Exe, [string]$ExeArgs, [string]$Out, [string]$EnvSet = '') {
  $pre = if ($EnvSet) { "set $EnvSet & " } else { '' }
  # 整串只包一层外层引号：cmd /c 去掉首尾那一对，里面原样执行（$pre 为空时与改前逐字相同）
  $inner = "$pre`"$Exe`" $ExeArgs > `"$Out`" 2>&1 & echo WGLTRI_EXIT_!ERRORLEVEL! >> `"$Out`""
  return "/d /v:on /c `"$inner`""
}
# -Session1 的干净目录（纯函数：时间戳 → 目录）。会话 1 的计划任务以控制台用户的不提升令牌运行，它与跑本脚本的
# 账号不一定是同一个：$env:TEMP 是 C:\Users\<跑脚本的账号>\AppData\Local\Temp，那份 ACL 只给该账号、SYSTEM 与
# Administrators（第三个在不提升的令牌里不生效）。控制台用户是另一个账号时读不进去，cmd 起不来程序，输出文件里
# 只有一行 'Access is denied.' 与退出码 5（开发板实测：V9 与 V9d 都是 exit 5、没有 RESULT 行；同一轮
# V10 用包里同一个 wgltri.exe 通过，差别只在目录）。所以建在 C:\ProgramData 下：它对 BUILTIN\Users 授
# (OI)(CI)RX，任何交互用户都能穿行、读取与执行，子目录与拷入的文件继承这一条。目录里仍只有 wgltri.exe 一个文件，
# 没有 Mesa 的 opengl32.dll，GL 只能走系统 opengl32。会话 0 的 V9 不用它：那一步在跑脚本的账号自己的会话里跑，
# 没有换用户。
function Get-Session1CleanDir([string]$Stamp) {
  $root = if ($env:ProgramData) { $env:ProgramData } elseif ($env:PUBLIC) { $env:PUBLIC } else { [IO.Path]::GetTempPath() }
  return (Join-Path $root "rk3588gpu-t4b-v9-s1-$Stamp")
}
# 计划任务的动作是 cmd.exe：程序起不来时，输出文件里只有 cmd 自己写的一行原因，探针一行都没有（启动失败的
# 退出码是 cmd 的，不是探针的）。没有 RESULT 行时把这一行原文带进判据行，否则只看得到退出码，查不出是启动失败。
function Get-Session1FirstLine([string[]]$Lines) {
  $keep = @($Lines | Where-Object { $_.Trim() -and $_ -notmatch '^WGLTRI_EXIT_' })
  if (-not $keep.Count) { return 'no line at all (cmd wrote nothing: can the console user write the output file?)' }
  return (Short $keep[0].Trim() 160)
}
# -Session1 的 V9 判定（纯函数：程序输出全文 + 退出码）。V9 把 wgltri 单独拷进临时目录，目录里没有 Mesa 的
# opengl32.dll，GL 只能走系统 opengl32；渲染器含 zink 说明系统 opengl32 经 GPU 软件键里的 OpenGLDriverName 用上了
# 我们的 ICD。V9 是系统 opengl32 的判据，与 -GlExpect 无关：那个开关只管 app-local 的
# V8 / V10（V8 要同目录的 Mesa opengl32.dll）。渲染器不是 zink 时 note 写出判不过的那一项与原文片段。
function Get-SystemGlVerdict([string[]]$Lines, [string]$ExitCode) {
  $resL = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $rend = ''
  if ($resL.Count -and $resL[0] -match 'renderer="([^"]*)"') { $rend = $Matches[1] }
  $resTxt = if ($resL.Count) { Short $resL[0] 110 } else { '(none)' }
  $ok = [bool]($rend -match 'zink')
  $note = "exit $ExitCode, renderer: '$rend', last RESULT: $resTxt"
  if (-not $ok) {
    $got = if ($rend) { "renderer '$rend'" } elseif ($resL.Count) { $resTxt } else { 'no RESULT line' }
    $note += "; missing: renderer zink; got: $got"
  }
  return [pscustomobject]@{
    Name = 'V9 wgltri -t 20000 via the system opengl32 in session 1 (clean temp dir without the Mesa opengl32.dll; want: renderer contains zink)'
    Ok   = $ok
    Note = $note
  }
}
# -Session1 三步各自的判定（从主循环抽出，test-tools 用 AST 提取后拿板上原文离线回放）。$Lines = 计划任务
# 输出文件的行（末行 WGLTRI_EXIT_<n> 由 Get-Session1CmdArgs 追加）；返回 Record 要的 Name / Ok（$null = INFO）/ Note。
#   V9：判渲染器含 zink（判定在 Get-SystemGlVerdict）。不期望 GDI Generic：那是 HDC 归
#       display-only（KMDOD）适配器 rk3588disp、UMOPENGLINFO 回空名；现在 HDC 归 GPU 适配器，值写在它的软件键上。
#       会话 0 的 V9 仍只存档记 INFO（会话 0 的呈现不通）。
#   V9d：-diag 探针，INFO；note 记 hdc 适配器类型与 umopengl 原文。
#   V10：<Package>\vulkan\wgltri.exe app-local 双缓冲（同目录 Mesa opengl32.dll + libgallium_wgl.dll = V8 路线）；
#       -GlExpect pass 时 exit 0 + RESULT fail=0 + renderer 含 zink + 'present: SwapBuffers -> TRUE' 才 PASS，其它档 INFO。
#       会话 0 同样的双缓冲 SwapBuffers 失败（swapchain killed），会话 1 这一步才是有意义的呈现回归项。
function Get-Session1Verdict([string]$Tag, [string[]]$Lines, [string]$GlExpect, [string]$Why = '', [string]$Save = '') {
  $exitCode = ''
  foreach ($l in $Lines) { if ($l -match '^WGLTRI_EXIT_(\S+)') { $exitCode = $Matches[1] } }
  $resL = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $rend = ''
  if ($resL.Count -and $resL[0] -match 'renderer="([^"]*)"') { $rend = $Matches[1] }
  $resTxt = if ($resL.Count) { Short $resL[0] 110 } else { '(none)' }
  # 没有 RESULT 行时把输出文件的第一行原文带进 Note：程序起不来时那一行是 cmd 的原因（开发板实测的 V9 是
  # 'Access is denied.'），只看得到退出码查不出是启动失败
  $rawTail = if ($resL.Count) { '' } else { "; first output line: '$(Get-Session1FirstLine $Lines)'" }
  if ($Tag -eq 'T4b-V9') {
    # 判定接 Get-SystemGlVerdict 的结论，这里不另加条件
    $glv = Get-SystemGlVerdict $Lines $exitCode
    return [pscustomobject]@{ Name = $glv.Name; Ok = $glv.Ok; Note = "$($glv.Note)$rawTail$Why -> $Save" }
  }
  if ($Tag -eq 'T4b-V9d') {
    $diagL = @($Lines | Where-Object { $_ -match '^RESULT diag ' } | Select-Object -Last 1)
    # -diag 记 HDC 适配器类型（hdc=match 那行的 type 与四个能力位）与 umopengl 原文，上板按下面的规则
    # 判读：umopengl 行应是 DriverStore 里的 libgallium_wgl.dll、ver=2 flags=1
    $hdcL = @($Lines | Where-Object { $_ -match '^DIAG adapter=\d+ .*\bhdc=match\b' } | Select-Object -First 1)
    $hdcTxt = if ($hdcL.Count) { Short (($hdcL[0].Trim() -replace '^DIAG adapter=', 'adapter ')) 150 } else { 'no hdc=match adapter line' }
    # umopengl 取 hdc=match 那行的 adapter=N 同 N 的那一条。枚举里有只显示与只计算适配器，
    # 第一条 umopengl 常常不是 HDC 的适配器（旧板上 adapter=0 回空名）；取不到同 N 的行时退回第一条并保留 (+N more)
    $hdcN = ''
    if ($hdcL.Count -and $hdcL[0] -match '^DIAG adapter=(\d+) ') { $hdcN = $Matches[1] }
    $oglAll = @($Lines | Where-Object { $_ -match '^DIAG adapter=\d+ umopengl: ' })
    $oglL = @()
    if ($hdcN) { $oglL = @($oglAll | Where-Object { $_ -match ('^DIAG adapter=' + $hdcN + ' umopengl: ') }) }
    if (-not $oglL.Count) { $oglL = $oglAll }
    # 上限 200：带 DriverStore 全路径的 umopengl 行约 172 个字符，150 会切掉行尾的 ver= 与 flags=（上板要读这两项）
    $oglTxt = if ($oglL.Count) { (Short ($oglL[0].Trim()) 200) + $(if ($oglL.Count -gt 1) { " (+$($oglL.Count - 1) more)" } else { '' }) } else { 'no umopengl line' }
    return [pscustomobject]@{
      Name = 'V9d wgltri -diag in session 1 (INFO: hdc adapter type + umopengl text)'
      Ok   = $null
      Note = "exit $exitCode, $(if ($diagL.Count) { (Short $diagL[0] 150) } else { 'no RESULT diag line' }); hdc $hdcTxt; umopengl $oglTxt$rawTail$Why -> $Save"
    }
  }
  # V10
  $presL = @($Lines | Where-Object { $_ -match '^\s*present:' } | Select-Object -Last 1)
  $swapOk = [bool](@($Lines | Where-Object { $_ -match '^\s*present:\s*SwapBuffers -> TRUE\b' }).Count)
  $failOk = [bool](@($Lines | Where-Object { $_ -match '^RESULT .*\bfail=0\b' }).Count)
  # V10 只记录 zink 那次的 WSI 选路行，不判（判据是 V11 的设备级选路）
  $wsiL = @($Lines | Where-Object { $_ -match 'wsi: (device|swapchain): present path ' })
  $wsiTxt = if ($wsiL.Count) { (Short ($wsiL[0].Trim()) 120) + $(if ($wsiL.Count -gt 1) { " (+$($wsiL.Count - 1) more)" } else { '' }) } else { 'no wsi: line (the WSI log goes to stderr; the cmd line redirects 2>&1)' }
  $note = "exit $exitCode, renderer: '$rend', $(if ($presL.Count) { (Short ($presL[0].Trim()) 90) } else { 'no present: line' }); WSI route: $wsiTxt; last RESULT: $resTxt$rawTail"
  $name = 'V10 wgltri -t 20000 app-local, double-buffered, SwapBuffers in session 1'
  if ($GlExpect -ne 'pass') {
    return [pscustomobject]@{ Name = "$name (INFO only: judged only under -GlExpect pass)"; Ok = $null; Note = "$note$Why -> $Save" }
  }
  $miss = @()
  if ($exitCode -ne '0') { $miss += 'exit 0' }
  if (-not $failOk) { $miss += 'RESULT fail=0' }
  if ($rend -notmatch 'zink') { $miss += 'renderer zink' }
  if (-not $swapOk) { $miss += 'present: SwapBuffers -> TRUE' }
  return [pscustomobject]@{
    Name = "$name (want: exit 0 + RESULT fail=0 + renderer contains zink + present: SwapBuffers -> TRUE)"
    Ok   = ($miss.Count -eq 0)
    Note = "$note$(if ($miss.Count) { '; missing: ' + ($miss -join ', ') })$Why -> $Save"
  }
}
# V11 / V11b 的判定（纯函数：程序输出全文 + 退出码 + 路径 'hw'|'sw'）。WSI 的选路日志写在标准错误，可能与
# vkswap 自己的行拼在同一行（板上原文 'vkCreateSwapchainKHR   wsi: device: …'），所以按"行内含 wsi: "匹配，不锚行首。
#   hw（V11）：退出码 0、RESULT pass、设备级选路 d3d11、没有链级退回行、没有每帧失败行、fps >= 55；
#   sw（V11b）：退出码 0、RESULT pass、设备级选路 software 且原因写 MESA_VK_WSI_DEBUG=sw forces the software path。
# d3d11= / dcomp= 只记录不判：它们只说明进程里加载了这两个 DLL，WSI 走软件路径时也是 yes（开发板实测）。
# 不通过时 note 写出判不过的那一项与原文片段（拒绝要写原因）。
function Get-VkswapPresentVerdict([string[]]$Lines, [string]$ExitCode, [string]$Path = 'hw') {
  $devL = @($Lines | Where-Object { $_ -match 'wsi: device: present path (d3d11|software)\b' } | Select-Object -Last 1)
  $route = ''
  if ($devL.Count -and $devL[0] -match 'wsi: device: present path (d3d11|software)\b') { $route = $Matches[1] }
  $forced = [bool]($devL.Count -and $devL[0] -match 'MESA_VK_WSI_DEBUG=sw forces the software path')
  $chainL = @($Lines | Where-Object { $_ -match 'wsi: swapchain: ' } | Select-Object -First 1)
  $presL = @($Lines | Where-Object { $_ -match 'wsi: present: ' } | Select-Object -First 1)
  $resL = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $statsL = @($Lines | Where-Object { $_ -match 'STATS frames=\d+' } | Select-Object -Last 1)
  $fps = ''; $cpu = ''; $d11 = ''; $dc = ''
  if ($statsL.Count) {
    if ($statsL[0] -match 'fps=([0-9.]+)') { $fps = $Matches[1] }
    if ($statsL[0] -match 'cpu_per_frame_ms=([0-9.]+)') { $cpu = $Matches[1] }
    if ($statsL[0] -match 'd3d11=(\S+)') { $d11 = $Matches[1] }
    if ($statsL[0] -match 'dcomp=(\S+)') { $dc = $Matches[1] }
  }
  $resOk = [bool]($resL.Count -and $resL[0] -match '^RESULT pass\b')
  $miss = @()
  $raw = @()
  if ($ExitCode -ne '0') { $miss += 'exit 0'; $raw += "exit $ExitCode" }
  if (-not $resOk) { $miss += 'RESULT pass'; $raw += $(if ($resL.Count) { Short $resL[0] 110 } else { 'no RESULT line' }) }
  if ($Path -eq 'sw') {
    if (-not ($route -eq 'software' -and $forced)) {
      $miss += 'wsi device route software forced by MESA_VK_WSI_DEBUG=sw'
      $raw += $(if ($devL.Count) { Short ($devL[0].Trim()) 120 } else { 'no wsi: device line' })
    }
    $name = 'V11b vkswap with MESA_VK_WSI_DEBUG=sw in session 1 (want: exit 0 + RESULT pass + wsi device route software forced by MESA_VK_WSI_DEBUG)'
    $rec = "fps $(if ($fps) { $fps } else { 'none' }), cpu_per_frame_ms $(if ($cpu) { $cpu } else { 'none' }), d3d11 $(if ($d11) { $d11 } else { 'none' }), dcomp $(if ($dc) { $dc } else { 'none' }) (recorded only)"
  } else {
    $fpsOk = [bool]($fps -and ([double]$fps -ge 55))
    if ($route -ne 'd3d11') { $miss += 'wsi device route d3d11'; $raw += $(if ($devL.Count) { Short ($devL[0].Trim()) 120 } else { 'no wsi: device line' }) }
    if (-not $fpsOk) { $miss += 'fps >= 55'; $raw += $(if ($statsL.Count) { Short $statsL[0] 130 } else { 'no STATS line' }) }
    $name = 'V11 vkswap -show -frames 300 -size 1920x1080 in session 1 (want: exit 0 + RESULT pass + wsi device route d3d11 + no swapchain fallback / present failure + fps >= 55)'
    $rec = "fps $(if ($fps) { $fps } else { 'none' }) (want >= 55), cpu_per_frame_ms $(if ($cpu) { $cpu } else { 'none' }), d3d11 $(if ($d11) { $d11 } else { 'none' }), dcomp $(if ($dc) { $dc } else { 'none' }) (recorded only)"
  }
  # 链级退回行与每帧失败行两种路径都算失败：前者说明硬件路径建链失败后退回，后者说明这一帧没交出去
  if ($chainL.Count) { $miss += 'no wsi: swapchain fallback'; $raw += (Short ($chainL[0].Trim()) 120) }
  if ($presL.Count) { $miss += 'no wsi: present failure'; $raw += (Short ($presL[0].Trim()) 120) }
  $note = "exit $ExitCode, wsi device route '$(if ($route) { $route } else { 'none' })'$(if ($forced) { ' (MESA_VK_WSI_DEBUG=sw)' }), $rec; last RESULT: $(if ($resL.Count) { Short $resL[0] 110 } else { '(none)' })"
  if ($miss.Count) { $note += "; missing: $($miss -join ', '); got: $($raw -join ' || ')" }
  return [pscustomobject]@{ Name = $name; Ok = ($miss.Count -eq 0); Note = $note }
}
# 用户态驱动按进程号写日志（C:\rock5t\tmp\d3d10umd-<pid>.log），同一 pid 复用时旧进程的段落留在文件上面
# （Debug.cpp:120-133）。每段以 `=== d3d10umd … log, pid …, process …` 开头，紧随的
# `=== log start: … local, tick <n> (uptime … s)` 写的是写这段时的 GetTickCount64（日志里是 32 位值）。
# 只取 tick 不小于启动程序前取的 [Environment]::TickCount64 的段落：同一进程这一次运行写了几段都算，
# 上一次运行、上一次开机的段落不算。段落头没有 tick 的旧格式日志，按 log start 的本地时间与 $StartTime 比
#（日志时间只到秒，允许 1 秒误差）。
# 返回 Lines（入选段落的全部行，按文件顺序）、Count（入选段落数）、Sections（文件中的段落数）、
# LastTick（最后一个段落的 tick，没有 tick 时 $null）。$ProcessPattern 给出时只认段头 process 字段匹配的
# 段落（计划任务那一步不按 pid 拼路径，用它排除同一时段里别的进程写的日志）。
function Get-UmdLogSection([string[]]$Lines, [long]$StartTick, [datetime]$StartTime = [datetime]::MinValue, [string]$ProcessPattern = '') {
  $secs = [Collections.Generic.List[object]]::new()
  $cur = $null
  foreach ($l in $Lines) {
    if ($l -match '^=== d3d10umd \S+ log, pid \d+, process ') {
      $cur = @{ Header = $l; Tick = $null; Time = $null; Lines = [Collections.Generic.List[string]]::new() }
      $secs.Add($cur)
    }
    if ($null -eq $cur) { continue }
    $cur.Lines.Add($l)
    if ($null -ne $cur.Tick -or $null -ne $cur.Time) { continue }
    if ($l -match '^=== log start: (\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}) local, tick (\d+)') {
      $cur.Time = [datetime]::ParseExact($Matches[1], 'yyyy-MM-dd HH:mm:ss', [Globalization.CultureInfo]::InvariantCulture)
      $cur.Tick = [long]$Matches[2]
    } elseif ($l -match '^=== log start: (\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}) local') {
      $cur.Time = [datetime]::ParseExact($Matches[1], 'yyyy-MM-dd HH:mm:ss', [Globalization.CultureInfo]::InvariantCulture)
    }
  }
  $sel = [Collections.Generic.List[string]]::new()
  $count = 0
  foreach ($s in $secs) {
    if ($ProcessPattern -and $s.Header -notmatch $ProcessPattern) { continue }
    $ok = $false
    if ($null -ne $s.Tick) {
      # tick 在日志里截成了 32 位值，按回绕比较；差超过半个回绕周期视为在起点之前。
      $d = ($s.Tick -band 0xFFFFFFFFL) - ($StartTick -band 0xFFFFFFFFL)
      if ($d -lt -2147483648L) { $d += 4294967296L }
      $ok = ($d -ge 0 -and $d -le 2147483647L)
    } elseif ($null -ne $s.Time -and $StartTime -ne [datetime]::MinValue) {
      $ok = ($s.Time.AddSeconds(1) -ge $StartTime)
    }
    if ($ok) { $count++; foreach ($l in $s.Lines) { $sel.Add($l) } }
  }
  return [pscustomobject]@{
    Lines    = [string[]]$sel.ToArray()
    Count    = $count
    Sections = $secs.Count
    LastTick = $(if ($secs.Count) { $secs[$secs.Count - 1].Tick } else { $null })
  }
}
# 没有入选段落时写进 Note 的原因：文件名、文件中的段落数与最后一个段落的 tick（拒绝要写原因）。
function Get-UmdLogMissNote([string]$Path, $Section) {
  $lt = if ($null -ne $Section.LastTick) { $Section.LastTick } else { 'none (no tick)' }
  return "no UMD log section from this run in $Path (sections in file: $($Section.Sections); last section tick: $lt)"
}
# 取一次 Invoke-Kmt 运行的用户态日志段落（探针按进程号写日志）。返回 Path / Lines / Section；
# 日志文件不在或没有本次运行的段落时 Lines 为空，调用方在 Note 里加 Get-UmdLogMissNote 的原因。
function Get-UmdRunSection($Run) {
  $path = "C:\rock5t\tmp\d3d10umd-$($Run.Pid).log"
  $all = @()
  if (Test-Path -LiteralPath $path) { $all = @(Get-Content -LiteralPath $path -ErrorAction SilentlyContinue | ForEach-Object { "$_" }) }
  $sec = Get-UmdLogSection $all $Run.StartTick $Run.StartTime
  return [pscustomobject]@{ Path = $path; Lines = [string[]]@($sec.Lines); Section = $sec }
}
# -Session1 的 V12（会话 1 跑 d3d11probe -window），判 RESULT 与用户态日志里的路线名。纯函数：输入探针
# 输出全文、探针自己的 UMD 日志全文与退出码（从 WGLTRI_EXIT_ 行取）。
#   * 退出码 0；RESULT fail=0（window_frames 已含屏上取点判据）；
#   * UMD 日志至少一条 path=gpu_copy_present_cb（UMD 的路线名）；
#   * 没有 path=gdi_readback：有一条就说明 BitBlt 模型的帧还在读回 CPU，新路线没有全程生效。
# 不通过时 note 写出缺的那一项与原文片段（拒绝要写原因）。
function Get-WindowPresentVerdict([string[]]$Lines, [string[]]$UmdLines, [string]$ExitCode) {
  $resL = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $pxL = @($Lines | Where-Object { $_ -match 'screen px tri\(' } | Select-Object -Last 1)
  $gpuL = @($UmdLines | Where-Object { $_ -match 'path=gpu_copy_present_cb\b' })
  $gdiL = @($UmdLines | Where-Object { $_ -match 'path=gdi_readback\b' })
  $resOk = [bool]($resL.Count -and $resL[0] -match '\bfail=0\b')
  $miss = @()
  $raw = @()
  if ($ExitCode -ne '0') { $miss += 'exit 0'; $raw += "exit $ExitCode" }
  if (-not $resOk) { $miss += 'RESULT fail=0'; $raw += $(if ($resL.Count) { Short $resL[0] 110 } else { 'no RESULT line' }) }
  if ($gpuL.Count -lt 1) {
    $miss += 'UMD path=gpu_copy_present_cb'
    $routes = @($UmdLines | ForEach-Object { if ($_ -match 'path=(flip_present_cb|gdi_readback|gpu_copy_present_cb|compose_present_cb|gpu_blt|sw_flush_frontbuffer)\b') { $Matches[1] } } | Sort-Object -Unique)
    $raw += $(if ($UmdLines.Count) { "UMD routes: $(if ($routes.Count) { $routes -join '/' } else { 'none' }); first: $(Short (($UmdLines | Select-Object -First 1).Trim()) 90)" } else { 'no UMD log lines' })
  }
  if ($gdiL.Count) {
    $miss += 'no UMD path=gdi_readback'
    $raw += $(if ($gdiL[0] -match 'path=\S+') { $Matches[0] } else { Short $gdiL[0].Trim() 120 })
  }
  $note = "exit $ExitCode, UMD gpu_copy_present_cb x$($gpuL.Count), gdi_readback x$($gdiL.Count), last RESULT: $(if ($resL.Count) { Short $resL[0] 110 } else { '(none)' }), screen px: $(if ($pxL.Count) { Short ($pxL[0].Trim()) 200 } else { 'none' })"
  if ($miss.Count) { $note += "; missing: $($miss -join ', '); got: $($raw -join ' || ')" }
  return [pscustomobject]@{
    Name = 'V12 d3d11probe -window in session 1 (want: exit 0 + RESULT fail=0 + UMD path=gpu_copy_present_cb, no path=gdi_readback)'
    Ok   = ($miss.Count -eq 0)
    Note = $note
  }
}
# -Session1 的 V16（会话 1 跑 d3d9probe -clear），判退出码与读回。纯函数：输入探针输出全文与退出码
#（从 WGLTRI_EXIT_ 行取）。判据只看三项：
#   * 退出码 0；
#   * 末行 RESULT fail=0（clear_window / clear_present 在内：探针自己的各项判据全过）；
#   * TEST clear_red PASS——GetRenderTargetData 拷到系统内存表面逐像素比对的读回判据本身；失败时探针在
#     clear_red: 行打首个坏像素坐标与取值，note 原文摘出。
# mode= 与 session= 只记录不判（板上跑缺省模式，会话 1 由这一步在计划任务里保证）。不通过时 note 写出缺的
# 那一项与原文片段（拒绝要写原因）。
function Get-D3d9ClearVerdict([string[]]$Lines, [string]$ExitCode) {
  $miss = @()
  $raw = @()
  if ($ExitCode -ne '0') { $miss += 'exit 0'; $raw += "exit $ExitCode" }
  $resL = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $resOk = [bool]($resL.Count -and $resL[0] -match '\bfail=0\b')
  if (-not $resOk) { $miss += 'RESULT fail=0'; $raw += $(if ($resL.Count) { Short $resL[0] 110 } else { 'no RESULT line' }) }
  $redL = @($Lines | Where-Object { $_ -match '^TEST clear_red\s+PASS\s*$' } | Select-Object -Last 1)
  if (-not $redL.Count) {
    $miss += 'TEST clear_red PASS'
    $redBad = @($Lines | Where-Object { $_ -match '^TEST clear_red\s' } | Select-Object -Last 1)
    $raw += if ($redBad.Count) { Short ($redBad[0].Trim()) 110 } else { 'no clear_red TEST line' }
  }
  $pxL = @($Lines | Where-Object { $_ -match '\sclear_red: \d+x\d+ ' } | Select-Object -Last 1)
  $presL = @($Lines | Where-Object { $_ -match '\sclear: BeginScene/Clear/EndScene/Present hr=' } | Select-Object -Last 1)
  $sessL = @($Lines | Where-Object { $_ -match '^session=\d+' } | Select-Object -Last 1)
  $mode = if ($resL.Count -and $resL[0] -match 'mode=(\S+)') { $Matches[1] } else { 'none' }
  $note = "exit $ExitCode, $(if ($sessL.Count) { $sessL[0] } else { 'session=?' }), mode=$mode, clear_red $(if ($redL.Count) { 'PASS' } else { 'not PASS' }), last RESULT: $(if ($resL.Count) { Short $resL[0] 110 } else { '(none)' }), present: $(if ($presL.Count) { Short ($presL[0].Trim()) 110 } else { 'none' }), readback: $(if ($pxL.Count) { Short ($pxL[0].Trim()) 130 } else { 'none' })"
  if ($miss.Count) { $note += "; missing: $($miss -join ', '); got: $($raw -join ' || ')" }
  return [pscustomobject]@{
    Name = 'V16 d3d9probe -clear in session 1 (want: exit 0 + RESULT fail=0 + TEST clear_red PASS: the visible window cleared red, Presented, the readback matches pixel by pixel)'
    Ok   = ($miss.Count -eq 0)
    Note = $note
  }
}
# -Session1 的 V17 / V18（会话 1 跑 d3d9probe -states 与 -query），判退出码与末行 RESULT。探针自己在
# 每相读回比对（-states 十七相、-query 六项查询），回归只判它自己的结论：
#   * 退出码 0；
#   * 末行 RESULT fail=0。
# pass= 与 mode= 只记录不判（-states 在 D24S8 建不出时某相 SKIP，pass 数会少；mode 由计划任务保证是缺省的
# 板上路径）。不通过时 note 写出缺的那一项、第一个 FAIL 的 TEST 行与原文片段（拒绝要写原因）。
# "拒绝要写原因"）。$Tag 是 V17 / V18，$ArgList 是 -states / -query。
function Get-D3d9FailZeroVerdict([string[]]$Lines, [string]$ExitCode, [string]$Tag, [string]$ArgList) {
  $miss = @()
  $raw = @()
  if ($ExitCode -ne '0') { $miss += 'exit 0'; $raw += "exit $ExitCode" }
  $resL = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $resOk = [bool]($resL.Count -and $resL[0] -match '\bfail=0\b')
  if (-not $resOk) {
    $miss += 'RESULT fail=0'
    $raw += $(if ($resL.Count) { Short $resL[0] 110 } else { 'no RESULT line' })
    $failL = @($Lines | Where-Object { $_ -match '^TEST \S+\s+FAIL' } | Select-Object -First 1)
    if ($failL.Count) { $raw += (Short ($failL[0].Trim()) 110) }
  }
  $pass = if ($resL.Count -and $resL[0] -match '\bpass=(\d+)') { $Matches[1] } else { '?' }
  $fail = if ($resL.Count -and $resL[0] -match '\bfail=(\d+)') { $Matches[1] } else { '?' }
  $mode = if ($resL.Count -and $resL[0] -match 'mode=(\S+)') { $Matches[1] } else { 'none' }
  $lastTest = @($Lines | Where-Object { $_ -match '^TEST \S+\s' } | Select-Object -Last 1)
  $note = "exit $ExitCode, mode=$mode, RESULT pass=$pass fail=$fail, last TEST: $(if ($lastTest.Count) { Short ($lastTest[0].Trim()) 90 } else { 'none' })"
  if ($miss.Count) { $note += "; missing: $($miss -join ', '); got: $($raw -join ' || ')" }
  return [pscustomobject]@{
    Name = "$Tag d3d9probe $ArgList in session 1 (want: exit 0 + RESULT fail=0: the probe's own per-phase readbacks all pass)"
    Ok   = ($miss.Count -eq 0)
    Note = $note
  }
}
# -Session1 的 V13（应用让出与收回）。判据只看顺序表的四项：退出码 0、offer2_basic 与 offer1_basic 都
# offer/reclaim 为 S_OK 且 readback=match、用户态日志有让出汇总行。纯函数：输入探针输出全文、退出码
# 与探针自己的 UMD 日志全文。不通过时 note 写出缺的那一项与原文片段（拒绝要写原因）。
# 让出行原文是 DxgiFns.cpp 的 DebugPrintf：OfferResources #<n>: Priority=<p> offered=<n> refused=<n>
# unresolved=<n> bos=<n> Resources=<n> hDevice=<p>。
function Get-D3d11OfferVerdict([string[]]$Lines, [string]$ExitCode, [string[]]$UmdLines) {
  $miss = @()
  $raw = @()
  if ($ExitCode -ne '0') { $miss += 'exit 0'; $raw += "exit $ExitCode" }
  $basic = @()
  foreach ($n in 'offer2_basic', 'offer1_basic') {
    $l = @($Lines | Where-Object { $_ -match ("^\s*" + $n + "\s") } | Select-Object -Last 1)
    if (-not $l.Count) { $miss += "$n line"; $raw += "no $n line"; continue }
    $offer = if ($l[0] -match 'offer=(0x[0-9a-fA-F]+)') { $Matches[1] } else { 'none' }
    $reclaim = if ($l[0] -match 'reclaim=(0x[0-9a-fA-F]+)') { $Matches[1] } else { 'none' }
    $readback = if ($l[0] -match 'readback=(\S+)') { $Matches[1] } else { 'none' }
    $basic += "$n offer=$offer reclaim=$reclaim readback=$readback"
    if ($offer -ne '0x00000000') { $miss += "$n offer=0x00000000"; $raw += Short ($l[0].Trim()) 110 }
    if ($reclaim -ne '0x00000000') { $miss += "$n reclaim=0x00000000"; $raw += Short ($l[0].Trim()) 110 }
    if ($readback -ne 'match') { $miss += "$n readback=match"; $raw += Short ($l[0].Trim()) 110 }
  }
  # 让出行由 d3d10umd 打印（它的 DebugPrintf），不是探针自己的输出；offered/refused/bos 是这一次请求的数
  $ol = @($UmdLines | Where-Object { $_ -match 'OfferResources #\d+: Priority=\d+ offered=\d+ refused=\d+ unresolved=\d+ bos=\d+ Resources=\d+' } | Select-Object -Last 1)
  if (-not $ol.Count) {
    $miss += 'UMD OfferResources line (offered/refused/bos)'
    $raw += $(if ($UmdLines.Count) { 'no OfferResources line' } else { 'no UMD log lines' })
  }
  $note = "exit $ExitCode, $($basic -join ', '), UMD: $(if ($ol.Count) { ($ol[0].Trim() -replace '^MESA: [a-z]+:\s*', '') } else { '(none)' })"
  if ($miss.Count) { $note += "; missing: $($miss -join ', '); got: $($raw -join ' || ')" }
  return [pscustomobject]@{
    Name = 'V13 d3d11probe -offer (want: exit 0, offer2_basic and offer1_basic S_OK + readback=match, UMD OfferResources line with the resource and BO counts)'
    Ok   = ($miss.Count -eq 0)
    Note = $note
  }
}
# -Session1 的 V14（复现模式 kmtsmoke -FatalPreempt）。判的是"CS 致命错误碰上 VidSch 的挂起请求时，
# 驱动只终止出错的组、不整卡复位"：退出码 0；末行 RESULT PASS mode=fatalpreempt；fatal_defer 证明测试钩子设成
#（提交肇事流之前 ENGINE_CTL op 5 设 300 ms 推迟，不推迟的话两者从没在同一轮相遇）；fatal_summary 的
# device_alive=1、drained == blockers（竞争组的每个包都完成）、post_ok=1——这三项看的是竞争上下文所在的设备；
# culprit_removed=1：肇事上下文单独一个设备，杀组上报之后系统把它置错（驱动按原因上报杀组以来的行为；两个上下文
# 共用设备时竞争组跟着被置错），没有这一项的旧工具输出判失败；fatal_ddi 的 reset_engine /
# reset_from_timeout / restart_from_timeout 都是 +0（引擎没判死、没有单引擎复位、没有整卡复位），preempt 增量 > 0
#（这一轮 VidSch 真的发过抢占请求；为 0 = 没碰上，按"重跑"判失败）。KMD 窗口完整时另判：有
# 'sched: CS_FATAL group n CSG n deferred by the test hook'（钩子真的压住了致命错误）与驱动挂起检查的
# 'sched: CSG n suspend ended … with a pending fatal error on CS c' 行（证明挂起等待结束时走的是致命错误收尾），
# 没有 'E reset: CSG ack timeout'、'W sched: pre-reset (reason …)' 与 'E tdr: ResetFromTimeout'。窗口不完整时这几条
# 只记 INFO（与第 6 步的口径一致），判据仍按工具输出。纯函数：输入工具输出全文、退出码、KMD 窗口全文与是否完整。
function Get-FatalPreemptVerdict([string[]]$Lines, [string]$ExitCode, [string[]]$KmdLines, [bool]$KmdComplete) {
  $miss = @()
  $raw = @()
  if ($ExitCode -ne '0') { $miss += 'exit 0'; $raw += "exit $ExitCode" }
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  if (-not $res.Count) { $miss += 'RESULT line'; $raw += 'no RESULT line' }
  elseif ($res[0] -notmatch '^RESULT PASS mode=fatalpreempt\b') { $miss += 'RESULT PASS mode=fatalpreempt'; $raw += (Short $res[0] 110) }
  # 测试钩子：提交肇事流之前 ENGINE_CTL op 5 设推迟，设失败工具记 FAIL 退出 1；这里再核事实行本身
  $defer = @($Lines | Where-Object { $_ -match 'step=fatal_defer\b' } | Select-Object -Last 1)
  if (-not $defer.Count) { $miss += 'fatal_defer line'; $raw += 'no fatal_defer line (the tool arms ENGINE_CTL op 5 before the fatal submit)' }
  elseif ($defer[0] -notmatch 'step=fatal_defer armed_ms=\d+ nt=0x00000000') { $miss += 'fatal_defer armed (nt=0x00000000)'; $raw += (Short $defer[0].Trim() 110) }
  # 汇总行：竞争上下文的设备与组都还在，竞争组的包全部收完，之后还能再交一条流；肇事上下文的设备被系统置错
  $sum = @($Lines | Where-Object { $_ -match 'step=fatal_summary\b' } | Select-Object -Last 1)
  $sumTxt = 'no fatal_summary line'
  if (-not $sum.Count) { $miss += 'fatal_summary line'; $raw += $sumTxt }
  else {
    $f = @{}
    foreach ($kv in ($sum[0] -split ' ')) { if ($kv -match '^(\w+)=(-?\d+)$') { $f[$Matches[1]] = [int]$Matches[2] } }
    $sumTxt = "device_alive=$($f['device_alive']) blockers=$($f['blockers']) drained=$($f['drained']) post_ok=$($f['post_ok']) culprit_removed=$($f['culprit_removed']) verdict=$($f['verdict'])"
    if ($f['device_alive'] -ne 1) { $miss += 'fatal_summary device_alive=1'; $raw += (Short $sum[0].Trim() 110) }
    if (-not ($f['blockers'] -ge 1) -or $f['drained'] -ne $f['blockers']) { $miss += 'fatal_summary drained == blockers (>= 1)'; $raw += (Short $sum[0].Trim() 110) }
    if ($f['post_ok'] -ne 1) { $miss += 'fatal_summary post_ok=1'; $raw += (Short $sum[0].Trim() 110) }
    if (-not $f.ContainsKey('culprit_removed')) { $miss += 'fatal_summary culprit_removed=1 (old tool: the two contexts share one device)'; $raw += (Short $sum[0].Trim() 110) }
    elseif ($f['culprit_removed'] -ne 1) { $miss += 'fatal_summary culprit_removed=1 (the kill of the CS-fatal group was not reported: the culprit device is still active)'; $raw += (Short $sum[0].Trim() 110) }
  }
  # 计数：没有单引擎复位、没有整卡复位；本轮确实发过抢占请求（否则现场没造出来）
  $ddi = @($Lines | Where-Object { $_ -match 'step=fatal_ddi\b' } | Select-Object -Last 1)
  $ddiTxt = 'no fatal_ddi line'
  if (-not $ddi.Count) { $miss += 'fatal_ddi line'; $raw += $ddiTxt }
  else {
    $blk = if ($ddi[0] -match 'ddi\{([^}]*)\}') { $Matches[1] } else { '' }
    $d = @{}
    foreach ($kv in ($blk -split ' ')) { if ($kv -match '^(\w+)=\+(\d+)$') { $d[$Matches[1]] = [int]$Matches[2] } }
    $ddiTxt = "preempt=+$($d['preempt']) reset_engine=+$($d['reset_engine']) reset_from_timeout=+$($d['reset_from_timeout']) restart_from_timeout=+$($d['restart_from_timeout'])"
    foreach ($n in 'reset_engine', 'reset_from_timeout', 'restart_from_timeout') {
      if ($d[$n] -ne 0) { $miss += "fatal_ddi ${n}=+0"; $raw += (Short $ddi[0].Trim() 110) }
    }
    if (-not ($d['preempt'] -ge 1)) { $miss += 'fatal_ddi preempt=+N, N >= 1 (no preemption request in this run: rerun)'; $raw += (Short $ddi[0].Trim() 110) }
  }
  # KMD 窗口：钩子真压住了致命错误、真碰上（挂起等待结束时按致命错误收尾），且没有整卡复位
  $kmdTxt = 'KMD window incomplete: the log criteria are not judged'
  if ($KmdComplete) {
    $dfm = @($KmdLines | Where-Object { $_ -match 'sched: CS_FATAL group \d+ CSG \d+ deferred by the test hook' })
    $met = @($KmdLines | Where-Object { $_ -match 'sched: CSG \d+ suspend ended .*with a pending fatal error on CS \d+' })
    $ack = @($KmdLines | Where-Object { $_ -match 'E reset: CSG ack timeout' })
    $pre = @($KmdLines | Where-Object { $_ -match 'W sched: pre-reset \(reason \d+' })
    $tdr = @($KmdLines | Where-Object { $_ -match 'E tdr: ResetFromTimeout' })
    $kmdTxt = "deferred-by-hook x$($dfm.Count) (want >= 1), suspend-met-fatal x$($met.Count) (want >= 1), E reset: CSG ack timeout x$($ack.Count) (want 0), pre-reset x$($pre.Count) (want 0), E tdr: ResetFromTimeout x$($tdr.Count) (want 0)"
    if (-not $dfm.Count) { $miss += 'KMD deferred by the test hook (the hook never held the fatal: old driver or old tool, rerun)'; $raw += "KMD window: $(Short (($KmdLines | Select-Object -Last 1)) 110)" }
    if (-not $met.Count) { $miss += 'KMD suspend ended with a pending fatal error on CS (the request did not meet the fatal: rerun)'; $raw += "KMD window: $(Short (($KmdLines | Select-Object -Last 1)) 110)" }
    if ($ack.Count -or $pre.Count -or $tdr.Count) { $miss += 'KMD no whole-adapter reset (E reset: CSG ack timeout / pre-reset / E tdr: ResetFromTimeout)'; $bad1 = @($ack + $pre + $tdr); $raw += "KMD window: $(Short $bad1[0] 110)" }
  }
  $note = "exit $ExitCode, $sumTxt, $ddiTxt, KMD: $kmdTxt"
  if ($miss.Count) { $note += "; missing: $($miss -join ', '); got: $($raw -join ' || ')" }
  return [pscustomobject]@{
    Name = 'V14 kmtsmoke -FatalPreempt (want: exit 0 + RESULT PASS + the defer hook armed + the competing group drained and still submits on its own device + the culprit device put in error + no ResetEngine or whole-adapter reset + the suspend request met the deferred CS fatal)'
    Ok   = ($miss.Count -eq 0)
    Note = $note
  }
}
# -Session1 的 V15（Escape 0x813 电源循环，温模式）。判据：
#   ① 工具退出码 0，末行 `RESULT pass=<N> fail=0 exit=0`，每轮一行 `TEST powercycle <i> PASS`（轮号 1..N，没有 FAIL）；
#   ② KMD 窗口恰有 N 行 `escape POWER_CYCLE done: mode warm`，每行两处 `status 0x00000000` 且一处 `0 terminated`；
#   ③ 窗口恰有 N 行 `power cycle: warm resume: GPU up`（温重启真的走完）；
#   ④ 窗口里没有 E 行，也没有退回冷路径的行（`escape POWER_CYCLE done: mode cold` / `warm suspend FAILED`（温断电失败、退回冷拆除）/
#      `D3: warm path not taken`（选路没选中温断电，直接冷拆除）/ `reclaiming the kept memory before the cold bringup`（温重启失败或走不了温重启）/ `kept memory released`（收回保留的内存））；
#      `D3: cold teardown` 不算：冷模式与 WarmPower 为 0 的正常 D3 每次都写这一行，温断电失败时已有 `warm suspend FAILED`；
#   ⑤ 窗口里出现 `log bytes overwritten` → 直接判失败，原因写 `kernel log ring overflowed`：溢出时哪一轮的行丢了
#      说不准，按"行数不足"报会把人引到判法上。
# ⑥ 窗口完整时另记 `start device: power cycle test 1` 有没有出现（只记 INFO：它证明开关被 StartDevice 读到）。
# 窗口因别的原因不完整（驱动没落盘、文件不在）时 ②③④ 只记 INFO，判据仍按工具输出（与第 6 步 / V14 同口径）。
# 温路径的原文见 docs/kmd/hibernate/power-cycle-test/reference.md 的日志行表：Escape 与 D3/D0 共用
# GpuPowerSuspendLocked 与 GpuWarmResumeLocked，前缀来自调用者传的 Why（这里是 `power cycle`），所以没有
# `power D3: step`，也没有 `power D0: warm resume OK`（后者是 D0 路径自己打的）（driver/device.c 的电源路径）。
# 纯函数：输入工具输出全文、退出码、轮数、KMD 窗口全文、窗口是否完整。$Switch 不是 1 时判不出（INFO）。
function Get-PowerCycleVerdict([string[]]$Lines, [string]$ExitCode, [int]$Rounds, [string[]]$KmdLines, [bool]$KmdComplete, [int]$Switch = 1) {
  $miss = @()
  $raw = @()
  if ($Switch -ne 1) {
    return [pscustomobject]@{
      Name = 'V15 kmtsmoke -powercycle (not judged: PowerCycleTest is not 1, so escape 0x813 refuses every round)'
      Ok   = $null
      Note = "PowerCycleTest=$Switch; the tool's RESULT pass=0 fail=0 and '-powercycle' rounds are refusals, not a power cycle"
    }
  }
  if ($ExitCode -ne '0') { $miss += 'exit 0'; $raw += "exit $ExitCode" }
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $resTxt = 'no RESULT line'
  if (-not $res.Count) { $miss += 'RESULT line'; $raw += $resTxt }
  else {
    $resTxt = Short $res[0] 110
    if ($res[0] -match 'pass=(\d+) fail=(\d+) exit=(\d+)') {
      if ([int]$Matches[1] -ne $Rounds -or [int]$Matches[2] -ne 0 -or [int]$Matches[3] -ne 0) {
        $miss += "RESULT pass=$Rounds fail=0 exit=0"; $raw += $resTxt
      }
    } else {
      $miss += "RESULT pass=<n> fail=<n> exit=<n>"; $raw += $resTxt
    }
  }
  $pass = @($Lines | Where-Object { $_ -match '^TEST powercycle \d+ PASS\b' })
  $fail = @($Lines | Where-Object { $_ -match '^TEST powercycle \d+ FAIL\b' })
  $wantNos = @(1..$Rounds)
  $gotNos = @($pass | ForEach-Object { if ($_ -match '^TEST powercycle (\d+) PASS\b') { [int]$Matches[1] } })
  if ($pass.Count -ne $Rounds -or $fail.Count -ne 0 -or (Compare-Object $wantNos $gotNos)) {
    $miss += "TEST powercycle 1..$Rounds PASS x$Rounds (no FAIL)"
    $raw += "PASS x$($pass.Count) ($($gotNos -join '/')), FAIL x$($fail.Count)$(if ($fail.Count) { ': ' + (Short $fail[0] 110) })"
  }
  # 溢出行自己看，不看 $KmdComplete。Get-LogWindow 遇到 `log bytes overwritten` 会把 Complete 置 false，
  # 按"不完整"退 INFO 时本单要的"溢出即失败"永远判不出来 （见本文件的 Get-LogWindow）。
  $lost = @($KmdLines | Where-Object { $_ -match 'log bytes overwritten' })
  $done = @($KmdLines | Where-Object { $_ -match 'escape POWER_CYCLE done: mode warm\b' })
  $up = @($KmdLines | Where-Object { $_ -match 'power cycle: warm resume: GPU up\b' })
  $badDone = @($done | Where-Object { [regex]::Matches($_, 'status 0x00000000').Count -ne 2 -or $_ -notmatch '\b0 terminated\b' })
  $reE = '^\[\s*\d+\.\d+\] E '
  $eL = @($KmdLines | Where-Object { $_ -match $reE })
  # 退回冷路径的标志行（driver/device.c 的 GpuAdapterPowerDownLocked / GpuAdapterPowerUpLocked 与 POWER_CYCLE 结束行）：
  # mode cold 的结束行、温断电失败、选路没选中温断电（开关开着但引擎或硬件状态不满足）、温重启失败或走不了温重启、
  # 收回保留的内存
  $coldPat = @('escape POWER_CYCLE done: mode cold', 'warm suspend FAILED', 'D3: warm path not taken', 'reclaiming the kept memory before the cold bringup', 'kept memory released')
  $coldL = @($KmdLines | Where-Object { $x = $_; [bool](@($coldPat | Where-Object { $x -match $_ }).Count) })
  $start = @($KmdLines | Where-Object { $_ -match 'start device: power cycle test 1' })
  $kmdTxt = "done warm x$($done.Count) (want $Rounds, bad status x$($badDone.Count)), 'warm resume: GPU up' x$($up.Count) (want $Rounds), E lines x$($eL.Count) (want 0), cold-path lines x$($coldL.Count) (want 0), overflow markers x$($lost.Count) (want 0), start-device switch line x$($start.Count) (INFO)"
  if ($lost.Count) {
    # 溢出只报这一条：三轮的行都可能是残缺的，再报"缺几行"会把判法引偏
    $miss += 'kernel log ring overflowed'
    $raw += "KMD: $(Short $lost[0] 110)"
  } elseif ($KmdComplete) {
    # 缺行时补一句窗口末行作旁证；done 与 up 两项都缺时只补一次，免得 Note 里同一句出现两遍
    $tailTxt = "KMD window: $(Short (($KmdLines | Select-Object -Last 1)) 110)"
    if ($done.Count -ne $Rounds) { $miss += "KMD 'escape POWER_CYCLE done: mode warm' x$Rounds"; if ($raw -notcontains $tailTxt) { $raw += $tailTxt } }
    if ($badDone.Count) { $miss += 'KMD every done line: status 0x00000000 twice and 0 terminated'; $raw += "KMD: $(Short $badDone[0] 110)" }
    if ($up.Count -ne $Rounds) { $miss += "KMD 'warm resume: GPU up' x$Rounds"; if ($raw -notcontains $tailTxt) { $raw += $tailTxt } }
    if ($eL.Count) { $miss += 'KMD no E line outside the (empty) whitelist'; $raw += "KMD: $(Short $eL[0] 110)" }
    if ($coldL.Count) { $miss += 'KMD no cold-path line'; $raw += "KMD: $(Short $coldL[0] 110)" }
  }
  $note = "exit $ExitCode, RESULT: $resTxt, TEST PASS x$($pass.Count) FAIL x$($fail.Count), KMD: $kmdTxt"
  if ($miss.Count) { $note += "; missing: $($miss -join ', '); got: $($raw -join ' || ')" }
  return [pscustomobject]@{
    Name = 'V15 kmtsmoke -powercycle 3 (warm power cycle: every round PASS, 3 x ''escape POWER_CYCLE done: mode warm'' with two status 0x00000000 and 0 terminated, 3 x ''warm resume: GPU up'', no E line, no cold-path line, no log ring overflow in the KMD window)'
    Ok   = ($miss.Count -eq 0)
    Note = $note
  }
}
# vkcompute -t 10000 按 -VulkanExpect 判（V6 与去 Khronos 子步 S7 共用）
function Invoke-VkcomputeRound([string]$Tag, [string]$SavePath, [string]$Ctx) {
  Say "--- ${Ctx}: vkcompute -t 10000 (-VulkanExpect $VulkanExpect)"
  $r = Invoke-Kmt $VkcomputeExe @('-t', '10000') $SavePath -ClearEnv $VkStripVars
  $step = $null
  foreach ($l in $r.Lines) { if ($l -match "(?:in step|during step) '([^']+)'") { $step = $Matches[1] } }
  $res = @($r.Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $note = "exit $($r.Code), failed step: '$step', last RESULT: $(if ($res.Count) { (Short $res[0] 90) } else { '(none)' })$(if ($r.TimedOut) { ", HUNG: killed after $($r.TimeoutSec) s" })"
  if ($VulkanExpect -eq 'enum') {
    Record $Tag 'vkcompute -t 10000 (INFO only: transitional state, panvk_priv_bo abort expected)' $null $note
  } elseif ($VulkanExpect -eq 'device') {
    Record $Tag 'vkcompute -t 10000 (want: progressed past vkCreateDevice)' (($r.Code -ne 10) -and ($step -ne 'vkCreateDevice')) $note
  } else {   # compute | gfx：exit 0 且 RESULT fail=0（gfx 档下另在 V7 加判）
    $ok = ($r.Code -eq 0) -and [bool](@($r.Lines | Where-Object { $_ -match '^RESULT .*fail=0' }).Count)
    Record $Tag 'vkcompute -t 10000 (want: all tests pass)' $ok $note
  }
}
# vkgfx -t 10000 按 -VulkanExpect 判（V7 与去 Khronos 子步 S7 共用；只有 gfx 档判 PASS/FAIL）
function Invoke-VkgfxRound([string]$Tag, [string]$SavePath, [string]$Ctx) {
  Say "--- ${Ctx}: vkgfx -t 10000 (-VulkanExpect $VulkanExpect)"
  $r = Invoke-Kmt $VkgfxExe @('-t', '10000') $SavePath -ClearEnv $VkStripVars
  $res = @($r.Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $note = "exit $($r.Code), last RESULT: $(if ($res.Count) { (Short $res[0] 90) } else { '(none)' })$(if ($r.TimedOut) { ", HUNG: killed after $($r.TimeoutSec) s" })"
  if ($VulkanExpect -eq 'gfx') {
    $ok = ($r.Code -eq 0) -and [bool](@($r.Lines | Where-Object { $_ -match '^RESULT .*fail=0' }).Count)
    Record $Tag 'vkgfx -t 10000 (want: exit 0 + RESULT fail=0)' $ok $note
  } else {
    Record $Tag 'vkgfx -t 10000 (INFO only: judged only under -VulkanExpect gfx)' $null $note
  }
}
# 一次 kmtprobe / kmtsmoke 调用的 Note：退出码 / RESULT / 挂住 / 前 3 条 FAIL 行
function Get-KmtNote($R) {
  $n = "exit $($R.Code), RESULT $(if ($R.Result) { $R.Result } else { '(none)' })"
  if ($R.TimedOut) { $n += ", HUNG: killed after $($R.TimeoutSec) s" }
  $fl = @($R.Lines | Where-Object { $_ -match '^(SMOKE|T4A|T4B)-\S* FAIL ' } | Select-Object -First 3)
  if ($fl.Count) { $n += '; ' + (($fl | ForEach-Object { (Short $_ 90) }) -join ' | ') }
  return $n
}
# 第 3 步的附加判据：Want 里 '18'/'17'/'32'/'29' = 有 ^SMOKE-<n> PASS 行；'19v' = SMOKE-19 PASS 且 verdict=alive；
# '30' = ≥ 1 行 SMOKE-30（hold 轮询，任何结果都算出现）
function Test-SmokeWant($R, [string[]]$Want) {
  foreach ($w in $Want) {
    $pat = if ($w -eq '19v') { '^SMOKE-19 PASS .*verdict=alive' } elseif ($w -eq '30') { '^SMOKE-30 ' } else { '^SMOKE-' + $w + ' PASS\b' }
    if (-not @($R.Lines | Where-Object { $_ -match $pat }).Count) { return $false }
  }
  return $true
}
# 挂死轮是否是"作业超时收尾"（驱动按自己的 5 s 作业超时杀了组，没有 TDR）。kmtsmoke 的 SMOKE-18 报
# job_timeout_observed 且 0xE01 的 reset_from_timeout / restart_from_timeout 没增加。旧路径不认这一条。
function Test-JobTimeoutRound($R) {
  return [bool](@($R.Lines | Where-Object { $_ -match '^SMOKE-18 PASS step=job_timeout_observed\b' }).Count)
}
# 第 3 步的 Note：在 Get-KmtNote 之上摘 Want 的行（'30' 只给行数）与 wait_from_cpu 的毫秒数（innocent 的 ms= / hang 的
# submit_to_wait_ms = 测到的 TDR 延迟）
function Get-SmokeNote($R, [string[]]$Want, [bool]$IsHang) {
  $n = Get-KmtNote $R
  foreach ($w in $Want) {
    if ($w -eq '30') { $n += "; 30 x$(@($R.Lines | Where-Object { $_ -match '^SMOKE-30 ' }).Count)"; continue }
    $pat = if ($w -eq '19v') { '^SMOKE-19 PASS .*verdict=alive' } else { '^SMOKE-' + $w + ' ' }
    $ln = @($R.Lines | Where-Object { $_ -match $pat } | Select-Object -First 1)
    if ($ln.Count) { $n += "; $w`: " + (Short $ln[0] 110) } else { $n += "; $w`: no line" }
  }
  if ($IsHang) {
    $ms = @(foreach ($l in ($R.Lines | Where-Object { $_ -match 'step=wait_from_cpu' })) { if ($l -match 'submit_to_wait_ms=(\d+)') { $Matches[1] } elseif ($l -match '[^\w]ms=(\d+)') { $Matches[1] } })
    if ($ms.Count) { $n += '; wait_from_cpu ms=' + ($ms -join '/') }
  }
  return $n
}
# 第 6 步细化判据：对窗口全文逐项判，返回 { Checks = @{Name;Ok;Note}[]（Ok = $null → INFO）；EOutside /
# WOutside = 白名单外的行（调用方整行打印；E 外 → FAIL，W 外只打印不判）}。期望值不写死：$FaultInject 为假时
# reason 1 / ping timeout / 4c 的 TDR 不期望；另一边没有 -Fault / -Hang 的复位。
# 窗口不完整（$Complete 为假）→ 判据项一律退 INFO（计数值照给）。判据形状全部取自板上真样本
# （开发板实测样本）。
# 挂死组：VidSch 判超时先发抢占，驱动把挂死组挂起扣下再复位时，挂死组在复位时不在槽，记 'off slot (was …): held-mid-packet'
# 并计入 groups lost；所以每次复位的挂死组按 culprit + held-mid-packet 计。
# $NewPath = 新显示路径。dwm 在 GPU 上合成，它的组也落在这几次复位里，所以丢掉的组数（每条复位记录按日志顺序
# 逐个比）与无辜的组数只判"不少于旧路径的预期"；其余各项照旧路径判。
# $EngineReset = 单引擎复位开关（Get-EngineResetState：1 开 / 0 关）。开着时 3g/3i 不再走整卡：没有
# 'pre-reset (reason 8)' 行，改判 'tdr: ResetEngine node 0: done' 与 'engine-reset group … culprit/aborted' 行数，
# 'E tdr: ResetFromTimeout' 只剩 4c，'ddi: ResetEngine -> 0xc0000001' 只在 4c 出现且带原因。
# 'ResetEngine 状态行' 按超时恢复的次数判——只数 W 级行，'D … same condition, occurrence #2' 不再算一次。
function Get-LogJudge([string[]]$Lines, [bool]$FaultInject, [bool]$Complete, [bool]$NewPath = $false, [int]$EngineReset = 0, [string]$JobTimeoutRounds = '') {
  $checks = [Collections.Generic.List[object]]::new()
  # OkWanted 可空：$null 记 INFO（交回判据在系统没调交回入口时用它；取自 ins-hu-proc.t1）。
  function AddCheck([string]$Name, [Nullable[bool]]$OkWanted, [string]$Note) {
    $checks.Add([pscustomobject]@{ Name = $Name; Ok = $(if ($Complete) { $OkWanted } else { $null }); Note = $(if ($Complete) { $Note } else { "window incomplete — not judged; $Note" }) })
  }
  $reE = '^\[\s*\d+\.\d+\] E '
  $reW = '^\[\s*\d+\.\d+\] W '
  $fi = [int]$FaultInject
  # ① reason 8（3g 1 条 lost 1、3i 1 条 lost 4）；逐组行每次恰 1 个 culprit，innocent 只在 3i（3 个）。
  #   每次复位的挂死组是在槽 culprit 或不在槽 held-mid-packet 之一 → 两者合计 == 复位次数。
  #   held-unstarted（只扣着没开始的提交）不期望。
  $r8 = @($Lines | Where-Object { $_ -match 'sched: pre-reset \(reason 8\): \d+ groups lost' })
  $lost = @(foreach ($l in $r8) { if ($l -match '\(reason 8\): (\d+) groups lost') { [int]$Matches[1] } })
  $culprit = @($Lines | Where-Object { $_ -match 'sched: pre-reset group \d+ CSG \d+: culprit' }).Count
  $innocent = @($Lines | Where-Object { $_ -match 'sched: pre-reset group \d+ CSG \d+: innocent' }).Count
  $heldMid = @($Lines | Where-Object { $_ -match 'sched: pre-reset group \d+ off slot \(was \w+\): held-mid-packet ' }).Count
  $heldOther = @($Lines | Where-Object { $_ -match 'sched: pre-reset group \d+ off slot \(was \w+\): held-(?!mid-packet )' }).Count
  $expR8 = 2
  $expLost = @(1, 4)
  # 新路径上由驱动作业超时收尾的挂死轮（kmtsmoke 的 job_timeout_observed）不产生超时恢复，按实际少算：
  # 3g 少一条 lost 1，3i 少一条 lost 4；reason 8 / 单引擎 done+culprit / E tdr 同理。
  $jtRounds = @($JobTimeoutRounds -split ',' | Where-Object { $_ })
  $jtN = $jtRounds.Count
  $jtKill = @($Lines | Where-Object { $_ -match 'sched: job timeout: group \d+ (?:CSG \d+ |off slot )?queue \d+ .*waited \d+ ms, (?:suspends \d+, )?deadline \d+' }).Count
  if ($jtN -gt 0) {
    $expR8 -= $jtN
    $expLostL = [Collections.Generic.List[int]]::new()
    foreach ($e in $expLost) { $expLostL.Add([int]$e) }
    foreach ($t in $jtRounds) {
      if ($t -eq '3i') { [void]$expLostL.Remove(4) } else { [void]$expLostL.Remove(1) }
    }
    $expLost = $expLostL.ToArray()
  }
  $lostGot = ($lost | Sort-Object) -join '+'; $lostWant = ($expLost | Sort-Object) -join '+'
  $erOn = ($EngineReset -eq 1)
  # 开关开时 3g/3i 由单引擎复位收尾，整卡的 reason 8 行应当消失，改数单引擎复位的逐组行：
  # 'tdr: ResetEngine node 0: done' == 复位次数、'engine-reset group … culprit' == 复位次数、'aborted' 行不允许
  # （只有有未完成包的组被终止，无辜组不下发 TERMINATE）。窗口里的启动行一并打出来对账。
  # 驱动的逐组行有两种写法——在槽 'CSG <n>'，不在槽 'off slot (was suspended|created)'
  # （driver/group.c 的复位日志，板上 3g/3i 的受害组都是不在槽）；紧凑写法 'off slot:' 也一并认。
  $erDone = @($Lines | Where-Object { $_ -match 'ResetEngine node 0: done' }).Count
  $erCulprit = @($Lines | Where-Object { $_ -match 'engine-reset group \d+ (?:CSG \d+|off slot(?: \(was \w+\))?): culprit' }).Count
  $erAbort = @($Lines | Where-Object { $_ -match 'engine-reset group \d+ (?:CSG \d+|off slot(?: \(was \w+\))?): aborted' }).Count
  $erWin = @(foreach ($l in $Lines) { if ($l -match 'start device: engine reset (\d+)') { [int]$Matches[1] } })
  $erNote = "EngineReset=$EngineReset; start-device line(s) in the window: $(if ($erWin.Count) { ($erWin | Sort-Object -Unique) -join '/' } else { 'none' })"
  if ($erOn) {
    $okR8 = ($r8.Count -eq 0) -and ($erDone -eq $expR8) -and ($erCulprit -eq $expR8) -and ($erAbort -eq 0)
    $noteR8 = "x$($r8.Count) (want 0: no whole-adapter pre-reset with EngineReset=1); $erNote; engine-reset done x$erDone (want $expR8), per-group culprit x$erCulprit (want $expR8), aborted x$erAbort (want 0: only groups with outstanding work are terminated)"
  } elseif ($NewPath) {
    # 新路径上 dwm 在 GPU 上合成，它的组也落在这几次复位里，所以丢掉的组数与无辜的组数只判"不少于旧路径的
    # 预期"（两边都按从小到大配对逐条比，与 note 里打出来的 3+6 一致；两次上板运行是 3+6 / 2+6 与 9 / 8
    # 开发板实测两次都是这个形态）。其余各项照旧路径判：复位次数、肇事组数、held-unstarted 为 0。
    # 3i 若由作业超时收尾就没有这次复位，它的 3 个无辜组也不在窗口里。
    $lostAsc = @($lost | Sort-Object); $expAsc = @($expLost | Sort-Object)
    $lostOk = $lostAsc.Count -eq $expAsc.Count
    if ($lostOk) { for ($k = 0; $k -lt $lostAsc.Count; $k++) { if ($lostAsc[$k] -lt $expAsc[$k]) { $lostOk = $false } } }
    $expInn = if ($jtRounds -contains '3i') { 0 } else { 3 }
    $okBase = ($r8.Count -eq $expR8) -and $lostOk -and ($innocent -ge $expInn) -and ($heldOther -eq 0)
  } else {
    $okBase = ($r8.Count -eq $expR8) -and ($lostGot -eq $lostWant) -and ($innocent -eq 3) -and ($heldOther -eq 0)
  }
  if (-not $erOn) {
    $okR8 = $okBase -and (($culprit + $heldMid) -eq $expR8)
    $perGroup = "per-group culprit x$culprit + held-mid-packet x$heldMid = $($culprit + $heldMid) (want $expR8)"
    $lostNote = "groups lost $lostGot (want $lostWant$(if ($NewPath) { ' or more' }))"
    $innNote = "innocent x$innocent (want $(if ($NewPath) { '>=3' } else { '3' }), all from 3i)"
    $noteR8 = "x$($r8.Count) (want $expR8, from 3g/3i); $lostNote; $perGroup, $innNote, held-unstarted x$heldOther (want 0)"
  }
  AddCheck 'log: pre-reset (reason 8) count / groups lost / per-group culprit+innocent' $okR8 $noteR8
  # 单引擎复位的汇总行。只在开关开时判——开关关时不加步骤，输出与改动前逐字相同。
  if ($erOn) {
    AddCheck 'log: single-engine resets (ResetEngine node 0: done)' ($erDone -eq $expR8) "x$erDone (want $($expR8): one per 3g/3i with EngineReset=1); $erNote"
  }

  # ② reason 1（4b）：恰（未跳 4 时）1 条且含 'no terminate: FW unresponsive'
  $r1 = @($Lines | Where-Object { $_ -match 'sched: pre-reset \(reason 1\)' })
  $noTerm = [bool](@($Lines | Where-Object { $_ -match 'no terminate: FW unresponsive' }).Count)
  $expR1 = $fi
  AddCheck 'log: pre-reset (reason 1) count + no-terminate (FW unresponsive) note' (($r1.Count -eq $expR1) -and (($expR1 -eq 0) -or $noTerm)) "x$($r1.Count) (want $expR1; 4b FAULT_INJECT), 'no terminate: FW unresponsive' seen: $noTerm"
  # ③ E 行白名单：按次数判；白名单外任何 E 行 → FAIL（调用方整行打印）
  #   开关开时 3g/3i 不再整卡复位，'E tdr: ResetFromTimeout' 只剩 4c。
  $eL = @($Lines | Where-Object { $_ -match $reE })
  $ePat = @(
    @{ N = 'E mmu: AS. fault status=';  Re = 'E mmu: AS\S* fault status=';  W = 1 },
    @{ N = 'E vm: unhandled page fault'; Re = 'E vm: unhandled page fault'; W = 1 },
    @{ N = 'E tdr: ResetFromTimeout';    Re = 'E tdr: ResetFromTimeout';    W = $(if ($erOn) { $fi } else { 2 + $fi - $jtN }) },
    @{ N = 'E reset: ping timeout';      Re = 'E reset: ping timeout';      W = $fi }
  )
  $eExtra = @($eL | Where-Object { $x = $_; -not (@($ePat | Where-Object { $x -match $_.Re }).Count) })
  $eCnt = @{}; foreach ($p in $ePat) { $eCnt[$p.N] = @($eL | Where-Object { $_ -match $p.Re }).Count }
  $okC = ($eExtra.Count -eq 0) -and (-not (@($ePat | Where-Object { $eCnt[$_.N] -ne $_.W }).Count))
  $noteC = ($ePat | ForEach-Object { '{0} x{1} (want {2})' -f $_.N, $eCnt[$_.N], $_.W }) -join '; '
  if ($eExtra.Count) { $noteC += '; OUTSIDE WHITELIST: ' + (Short $eExtra[0] 140) + $(if ($eExtra.Count -gt 1) { " (+$($eExtra.Count - 1) more)" } else { '' }) }
  AddCheck "log: '] E ' whitelist counts (any other E line fails)" $okC "$($eL.Count) E line(s); $noteC"
  # ④ TDR 次数对账（== ③ 的 E tdr 项，单列一条对账）
  $tdrN = @($Lines | Where-Object { $_ -match 'E tdr: ResetFromTimeout' }).Count
  $tdrWant = if ($erOn) { $fi } else { 2 + $fi - $jtN }
  AddCheck 'log: TDR reconciliation (E tdr: ResetFromTimeout == 3g+3i(+4c))' ($tdrN -eq $tdrWant) "x$tdrN (want $tdrWant$(if ($erOn) { ': only the escalation from 4c is a whole-adapter reset with EngineReset=1' } else { '' }); job-timeout rounds: $(if ($jtRounds.Count) { $jtRounds -join '/' } else { 'none' }))"
  # ④c 新路径上 kmtsmoke 报 job_timeout_observed 的轮次必须在驱动日志里有对应的杀组行（组号、队列、阻塞原因、
  #     已等多久、离槽次数、截止时间；设计写的这一行在 waited 与 deadline 之间有 suspends 一栏）。只有 kmtsmoke 报、日志没有 → FAIL；旧路径不加这一步。
  if ($NewPath) {
    AddCheck 'log: job-timeout group kills (blocked group, no runnable queue)' (($jtN -eq 0) -or ($jtKill -ge $jtN)) "x$jtKill (want >= ${jtN}: one 'sched: job timeout: group … waited … ms, suspends …, deadline …' per job-timeout round; kmtsmoke rounds: $(if ($jtRounds.Count) { $jtRounds -join '/' } else { 'none' }))"
  }
  # ④b W 行：开关关时不另判——每次挂死两条 'W ddi: ResetEngine -> 0xc0000001' 仍只计入 W 行总数，
  #    与改动前相同。开关开时只剩 4c 的升级一行，且必须写出原因 'engine faulted (reason 1)'。
  #    按超时恢复的次数判，不按 DDI 调用的次数。系统每次 TDR 连调两次 ResetEngine，第二次是同一条件的
  #    'D tdr: ... same condition, occurrence #2' 行（板上 4c：7817 W + 7820 D + 7818/7821 两条 W ddi）。
  #    只数 W 级 'tdr: ResetEngine … STATUS_UNSUCCESSFUL' = 每次升级一行；D 级重复行与 W ddi 行不另计。
  if ($erOn) {
    $rf = @($Lines | Where-Object { $_ -match '^\[\s*\d+\.\d+\] W tdr: ResetEngine.*STATUS_UNSUCCESSFUL' })
    $rfWhy = ($fi -eq 0) -or [bool](@($rf | Where-Object { $_ -match 'engine faulted \(reason 1\)' }).Count)
    AddCheck 'log: ResetEngine status W lines (with EngineReset=1 one W per escalation: the 4c one only, with its reason)' (($rf.Count -eq $fi) -and $rfWhy) ("x$($rf.Count) (want $($fi): one W per timeout recovery escalation, the 4c escalation only, the 'D … same condition' repeat is not another one; reason 'engine faulted (reason 1)' seen: $rfWhy)$(if ($rf.Count) { '; first: ' + (Short $rf[0] 120) })")
  }
  # ⑤ create context 被拒（3k 子进程 QueueCount 0 的签名；032827 那次 12 对行 + counters 差 12 就是它）== 0
  $qL = @($Lines | Where-Object { $_ -match 'W ddi: (create context .*QueueCount.*STATUS_INVALID_PARAMETER|CreateContext -> 0xc000000d)' })
  AddCheck 'log: create-context rejections (W ddi: create context …QueueCount) == 0' ($qL.Count -eq 0) $(if ($qL.Count) { "x$($qL.Count) rejection line(s): the 3k-style QueueCount 0 signature (create/destroy cannot balance); first: $(Short $qL[0] 140)" } else { 'none' })
  # ⑤b 热更新的交回判据。按先后取第一条成立的结论：
  #     1. 拒绝行 → FAIL。旧版驱动写 'is not the POST display'；现在写 'keep port none (<规则>)'（driver/dispout_post.c:357、
  #        :366），系统改调 StopDevice，升级期间一直黑屏。两个口都亮的那条规则不算拒绝行，见第 3 条。
  #     2. 交回行 'stop+release: target <in> -> keep port <n> (<rule>)'（driver/dispout_post.c:488）→ PASS。
  #     3. 两个口都亮的设计拒绝 → PASS。交回只保留一个口，另一个口没人收尾，驱动按设计回 NOT_SUPPORTED，系统改调
  #        StopDevice 收尾两个口（RkgDispCalcPostKeep 只按两个口的 connected 判，driver/dispout_calc.c:6373）。
  #        行里报的 port 0 / port 1 connected 必须都是 1，否则规则与状态对不上，算拒绝行判 FAIL。
  #        第二个口的 mode 之后旧版驱动还写 ', clone <n>'，现在的行没有这一段；两种行都认（clone 可有可无）。
  #        开发板常态是两个口都亮。
  #     4. 系统调了交回入口（停设备的 ddi 计数里有 StopDeviceAndReleasePostDisplayOwnership，或窗口里有 stop+release 行），
  #        却既没有交回行也没有拒绝行 → FAIL：驱动走了别的失败分支。
  #     5. 窗口里没有 stop+release 行，计数里也没有这个入口 → INFO：系统这次重启设备没调交回入口，没有可判的
  #        （这是回归判据的问题，不是驱动的；调不调由系统决定）。
  #     只亮一个口时不放宽：系统调了入口就必须有交回行。泄漏、待机这几行由 tools/board/hot-update-check.ps1 判。
  $srL = @($Lines | Where-Object { $_ -match 'disp\.post: stop\+release:' })
  $hb = @($srL | Where-Object { $_ -match 'disp\.post: stop\+release: target \d+ -> keep port \d+ \(' })
  $nd = [Collections.Generic.List[string]]::new()      # 两个口都亮且两口 connected 都是 1：设计拒绝
  $ndState = [Collections.Generic.List[string]]::new()
  $np = [Collections.Generic.List[string]]::new()      # 其余拒绝行
  foreach ($l in $Lines) {
    if ($l -notmatch 'is not the POST display|-> keep port none \(') { continue }
    if ($l -match 'stop\+release: target (\d+) -> keep port none \(both ports are lit;[^)]*\); (port 0 connected (\d+) active \d+ mode [^,;]+, port 1 connected (\d+) active \d+ mode [^,;]+(?:, clone \d+)?)' -and $Matches[3] -eq '1' -and $Matches[4] -eq '1') {
      $nd.Add($l); $ndState.Add("target $($Matches[1]), $($Matches[2])")
    } else { $np.Add($l) }
  }
  $sdrN = 0; $ddiSeen = $false
  foreach ($l in $Lines) {
    if ($l -notmatch 'diag: stop device: ddi counts') { continue }
    $ddiSeen = $true
    if ($l -match '\bStopDeviceAndReleasePostDisplayOwnership=(\d+)') { $sdrN += [int]$Matches[1] }
  }
  $hbNote = "hand-back x$($hb.Count) (want >= 1: one 'disp.post: stop+release: target <in> -> keep port <n> (<rule>)' per device stop); designed refusal x$($nd.Count) ('keep port none (both ports are lit; ...)' with port 0 and port 1 connected 1: the system calls StopDevice, which cleans up both ports); refusal lines x$($np.Count) (want 0: 'is not the POST display' / any other 'keep port none' mean the system falls back to StopDevice and the screen stays black during an upgrade); StopDeviceAndReleasePostDisplayOwnership x$sdrN in the stop-device ddi counts$(if (-not $ddiSeen) { ' (no ddi counts line in the window)' })"
  if ($np.Count) {
    $hbOk = $false
    $hbNote += "; first refusal: $(Short $np[0] 260)"
  } elseif ($hb.Count) {
    $hbOk = $true
    $hbNote += "; first: $(Short $hb[0] 120)"
  } elseif ($nd.Count) {
    $hbOk = $true
    $hbNote += "; refused by design, both ports are lit ($($ndState[0])); the hand back itself is only exercised with one port lit"
  } elseif ($srL.Count -or $sdrN) {
    $hbOk = $false
    $hbNote += "; the system called the hand-back entry but the driver wrote neither a hand-back line nor a refusal line$(if ($srL.Count) { '; first stop+release line: ' + (Short $srL[0] 160) })"
  } else {
    $hbOk = $null
    $hbNote += '; no stop+release line and no hand-back call in the counts: the system did not call the hand-back entry on this restart-device, nothing to judge (INFO)'
  }
  AddCheck 'log: stop+release hand-back line present, no refusal line (is not the POST display / keep port none other than both ports lit)' $hbOk $hbNote
  # ⑥ W 行只数；白名单外的由调用方打印（不判）
  $wL = @($Lines | Where-Object { $_ -match $reW })
  $reWWhite = "^\[\s*\d+\.\d+\] W (ddi: (QueryAdapterInfo -> 0xc00000bb \(type (24|25|26|47) |BuildPagingBuffer -> 0xc01e0001|ResetEngine$(if ($erOn) { '' } else { ' -> 0xc0000001' })|QueryInterface -> )|irq (gpu|job|mmu): translated vector|pg resv |tdr: |sched: |pagefault: |retire: |fw: |mcu: |engine_ctl: )"   # QueryInterface / irq translated：StartDevice 常规行（Display 轮两次起停各一组，开发板实测 32+6 条）；开关开时 ResetEngine 的升级行也在这里，开关关时仍只认 ' -> 0xc0000001'（原因见 ④b）
  $wOut = @($wL | Where-Object { $_ -notmatch $reWWhite })
  $checks.Add([pscustomobject]@{ Name = "log: '] W ' count (outside-whitelist ones printed, not judged)"; Ok = $null; Note = "$($wL.Count) W line(s), $($wOut.Count) outside the whitelist" })
  # ⑦ hard reset 值（每次 TDR 的 done/restart 行各带一个）记 INFO
  $hrVals = @(foreach ($l in $Lines) { if ($l -match 'hard reset (\d+)') { [int]$Matches[1] } })
  $hrNon = @($hrVals | Where-Object { $_ -ne 0 })
  $hrNote = if (-not $hrVals.Count) { 'no hard reset line' } elseif (-not $hrNon.Count) { "hard reset 0 in all $($hrVals.Count) TDR done/restart line(s)" } else { "hard reset values $(($hrVals | Select-Object -Unique) -join '/'): non-zero present" }
  $checks.Add([pscustomobject]@{ Name = 'log: hard reset value (INFO)'; Ok = $null; Note = $hrNote })
  # ⑧⑨ 按 VM 杀组与 relink l2 行数记 INFO。杀组行是 driver/group.c RkgGroupKillVm 每杀一组写的一行，只在 MMU 真报页错误时出现；
  # 预留区脱链（进程退出）由换出钩子挂起空闲组、不杀组，所以 3k 的强杀轮不一定有这一行
  $killVm = @($Lines | Where-Object { $_ -match 'sched: group \d+ on faulting VM \d+: FATAL_FAULT' }).Count
  $checks.Add([pscustomobject]@{ Name = 'log: groups killed on a faulting VM (INFO)'; Ok = $null; Note = "x$killVm 'sched: group <n> on faulting VM <n>: FATAL_FAULT' line(s) (one per group killed after an MMU page fault)" })
  $rl = @($Lines | Where-Object { $_ -match 'pg resv relink l2' }).Count
  $checks.Add([pscustomobject]@{ Name = 'log: pg resv relink l2 lines (INFO)'; Ok = $null; Note = "x$rl line(s) (I-level; only in kernel-log-window.txt, not in keys unless 'relink l2' matched ReKeys)" })
  return [pscustomobject]@{ Checks = $checks; EOutside = $eExtra; WOutside = $wOut }
}
# kmtprobe 子命令表（Save = -base 里的存档名）
$ProbeSets = @(
  @{ Tag = '2a'; Sub = @('enum');                    Save = 'kmtprobe-2a.txt'; What = 'enumerate adapters' },
  @{ Tag = '2b'; Sub = @('open');                    Save = 'kmtprobe-2b.txt'; What = 'open adapter + QAI' },
  @{ Tag = '2c'; Sub = @('escctx');                  Save = 'kmtprobe-2c.txt'; What = 'escape context (0xE01)' },
  @{ Tag = '2d'; Sub = @('counters');                Save = 'counters-A.txt';  What = 'counters snapshot A (baseline for T4b-5)' },
  @{ Tag = '2e'; Sub = @('alloc');                   Save = 'kmtprobe-2e.txt'; What = 'allocations, default sizes (M20 xn_bit expect_xn=0: default protection = write,execute)' },
  @{ Tag = '2f'; Sub = @('alloc', '-Evict');         Save = 'kmtprobe-2f.txt'; What = 'alloc + leaf-table reservation evict round' },
  @{ Tag = '2g'; Sub = @('walk', '-Va', '0x200000'); Save = 'kmtprobe-2g.txt'; What = 'walk the KMD leaf-table reservation start (archived, INFO only)' },
  @{ Tag = '2h'; Sub = @('heap');                    Save = 'kmtprobe-2h.txt'; What = 'tiler heap create/destroy' },
  @{ Tag = '2i'; Sub = @('state');                   Save = 'kmtprobe-2i.txt'; What = 'vm/group state' },
  @{ Tag = '2j'; Sub = @('alloc', '-Sizes', '4096,524288', '-Flags', 'nocpu', '-Rounds', '1');
                                                     Save = 'kmtprobe-2j.txt'; What = 'F_NO_CPU_VISIBLE allocations — M09 two sizes SUCCESS, M10 skipped=nocpu' },
  @{ Tag = '2k'; Sub = @('alloc', '-Sizes', '4096', '-Protection', 'write');
                                                     Save = 'kmtprobe-2k.txt'; What = 'Protection.Execute off — M20 xn_bit expect_xn=3 (2e default: xn=0)' }
)
# kmtsmoke 表（Hang = 跑完 Start-Sleep 3：整卡 TDR 把复位前打开的所有 hDevice 判 DEVICE_REMOVED；
# Want = RESULT PASS 之外的附加判据，见 Test-SmokeWant）
$SmokeSets = @(
  @{ Tag = '3a'; Sub = @('-DryRun');                                                Want = @();             Hang = $false },
  @{ Tag = '3b'; Sub = @('-Timeout', '5000');                                       Want = @();             Hang = $false },
  @{ Tag = '3c'; Sub = @('-Timeout', '5000', '-Submits', '16');                     Want = @();             Hang = $false },
  @{ Tag = '3d'; Sub = @('-Timeout', '5000', '-Contexts', '8', '-Submits', '16');   Want = @();             Hang = $false },
  @{ Tag = '3e'; Sub = @('-Fault', '-GroupState');                                  Want = @('18', '32');   Hang = $false },
  @{ Tag = '3f'; Sub = @('-Timeout', '5000');                                       Want = @();             Hang = $false },
  @{ Tag = '3g'; Sub = @('-Timeout', '10000', '-Hang', '-HoldMs', "$HoldMs");       Want = @('18', '19v', '30'); Hang = $true },
  @{ Tag = '3h'; Sub = @('-Timeout', '5000');                                       Want = @();             Hang = $false },
  @{ Tag = '3i'; Sub = @('-Timeout', '10000', '-Hang', '-Contexts', '4', '-HoldMs', "$HoldMs", '-GroupState'); Want = @('17', '18', '19v', '30'); Hang = $true },
  @{ Tag = '3j'; Sub = @('-Timeout', '5000');                                       Want = @();             Hang = $false },
  @{ Tag = '3k'; Sub = @('-Timeout', '5000', '-Kill', '6', '-Contexts', '8', '-Submits', '16'); Want = @('29'); Hang = $false },
  @{ Tag = '3l'; Sub = @('-Timeout', '5000');                                       Want = @();             Hang = $false }
)
# 3k 的 -Kill 走全局 0xE01 计数判平衡；新路径上 dwm 在 GPU 上合成，超时恢复后它会重建设备与分配，
# 建删差值因此被带偏。新路径上 3k 带 -KillSharedCounters（三对建删差值转 INFO，destroyed == freed 仍判），旧路径不带。
function Get-SmokeArgs([bool]$NewPath, $S) {
  $a = @($S.Sub)
  if ($NewPath -and $S.Tag -eq '3k') { $a += '-KillSharedCounters' }
  return $a
}
# D3D11.1 接口缺省开，这个文件在才按关判（2m；与 UMD 的 D3D10UMD_D3D11_OFF_SWITCH_PATH 同一路径）
$D3d11OffFile = 'C:\rock5t\rk_umd_d3d11_off.txt'
# D11 第二段：功能等级缺省 11_1，两个关闭开关的文件路径（与 UMD 的 D3D10UMD_FL11_OFF_SWITCH_PATH /
# D3D10UMD_FL111_OFF_SWITCH_PATH 同一路径）。2m 的缺省套与拒绝名单按它们算期望的缺省档：
# fl11 的文件在 → 10_1，fl111 的文件在 → 11_0，都不在 → 11_1（两个都在时 fl11 那个先起作用）。
$Fl11OffFile = 'C:\rock5t\rk_umd_fl11_off.txt'
$Fl111OffFile = 'C:\rock5t\rk_umd_fl111_off.txt'
# 新路径上 kmtsmoke 报 job_timeout_observed 的挂死轮 Tag（3g/3i）。4d 与第 6 步的超时恢复计数按它少算。
$script:JobTimeoutRounds = [Collections.Generic.List[string]]::new()
# 表键核对（命令表漏 Save 时，StrictMode 下到正式运行才 ABORTED，而 -DryRun 的 Show-Plan 不经
# Save 抓不到）：前置阶段把所有表驱动的命令表按"各自消费处用到的键"逐条核一遍。返回 "table <名> entry <序号> (<Tag>)
# lacks key <键>" 清单（空表 → 空数组）；消费处：VariantInfo[Inf/Class/All]（Get-ProbeArgs、前置、第 1 步、Show-Plan）、
# ProbeSets[Tag/Sub/Save/What]（第 2 步循环）、SmokeSets[Tag/Sub/Want/Hang]。
function Get-PlanTableGaps {
  $spec = @(
    @{ Name = 'VariantInfo';   Keys = @('Inf', 'Class', 'All');          Rows = @($VariantInfo.Keys | ForEach-Object { @{ Id = [string]$_; Row = $VariantInfo[$_] } }) },
    @{ Name = 'ProbeSets';     Keys = @('Tag', 'Sub', 'Save', 'What');   Rows = @($ProbeSets | ForEach-Object { @{ Id = [string]$_.Tag; Row = $_ } }) },
    @{ Name = 'SmokeSets';     Keys = @('Tag', 'Sub', 'Want', 'Hang');   Rows = @($SmokeSets | ForEach-Object { @{ Id = [string]$_.Tag; Row = $_ } }) }
  )
  $gaps = [Collections.Generic.List[string]]::new()
  foreach ($t in $spec) {
    $i = 0
    foreach ($r in $t.Rows) {
      $i++
      foreach ($k in $t.Keys) {
        if (-not $r.Row.ContainsKey($k)) { $gaps.Add("table $($t.Name) entry $i $(if ($r.Id) { "($($r.Id)) " })lacks key $k") }
      }
    }
  }
  return $gaps.ToArray()
}
# ---- 视频轮：命令行与判定（纯函数） ----
# vid-regress.ps1 的参数。计划行与正式运行用同一份，计划打印的就是实际运行的命令。
function Get-VideoRoundArgs([string]$Script, [string]$Package, [string]$GpuRoot, [string]$LogDir, [bool]$D3d12, [bool]$Hmft) {
  $a = @('-NoProfile', '-File', $Script, '-Package', $Package, '-GpuRoot', $GpuRoot, '-LogDir', $LogDir)
  if ($D3d12) { $a += '-D3d12Video' }
  if ($Hmft) { $a += '-Hmft' }
  return $a
}
# 视频轮的判定：退出码 0、没有超时、标准输出最后一个非空行以 "RESULT: PASS" 开头。vid-regress 的退出码是失败步数，
# 末行另写 FAIL / STOPPED 的原因，两者都要看：只看退出码会把被结束的子进程或不完整的输出当成通过。
# 说明写退出码、最后一行与各 "[FAIL] <步名> - <说明>" 行的步名（步名本身可能带空格，截到第一个 " - " 为止；
# 以前的包写破折号 " — "，两种都认。步名里的参数是 " -reject" 一类，减号后面不是空格，不会截错）。
function Get-VideoRoundVerdict([int]$ExitCode, [string[]]$Lines, [bool]$TimedOut, [int]$TimeoutSec) {
  $last = ''
  foreach ($l in $Lines) { if ("$l".Trim()) { $last = "$l".Trim() } }
  $steps = [Collections.Generic.List[string]]::new()
  foreach ($l in $Lines) {
    if ("$l" -match '^\s*\[FAIL\]\s+(.*)$') {
      $n = $Matches[1]
      $sep = [regex]::Match($n, ' (?:-|—) ')
      if ($sep.Success) { $n = $n.Substring(0, $sep.Index) }
      $n = $n.Trim()
      if ($n -and -not $steps.Contains($n)) { $steps.Add($n) }
    }
  }
  $ok = (-not $TimedOut) -and ($ExitCode -eq 0) -and ($last -match '^RESULT: PASS\b')
  $note = "exit $ExitCode, last line: $(if ($last) { $last } else { '(none)' })"
  if ($steps.Count) { $note += "; [FAIL] steps: $($steps -join ', ')" }
  if ($TimedOut) { $note += "; HUNG: killed after $TimeoutSec s" }
  return [pscustomobject]@{ Ok = $ok; Last = $last; FailSteps = $steps.ToArray(); Note = $note }
}
# ---- D3D12 轮：命令行与判定（纯函数） ----
# d12-regress.ps1 的参数。计划行与正式运行用同一份，计划打印的就是实际运行的命令。
function Get-D3d12RoundArgs([string]$Script, [string]$Package, [string]$GpuRoot, [string]$LogDir, [string]$Modules, [string]$Suite) {
  $a = @('-NoProfile', '-File', $Script, '-Package', $Package, '-GpuRoot', $GpuRoot, '-LogDir', $LogDir)
  if ($Modules) { $a += @('-Modules', $Modules) } else { $a += '-All' }
  if ($Suite) { $a += @('-Suite', $Suite) }
  return $a
}
# D3D12 轮的判定：退出码 0、没有超时、标准输出最后一个非空行以 "RESULT: PASS" 开头。d12-regress.ps1 的退出码
# 是失败组数，末行另写 FAIL / STOPPED 的原因，两者都要看：只看退出码会把被结束的子进程或不完整的输出当成通过。
# 说明写退出码、最后一行与各 "[FAIL] <组名> — <说明>" 行的组名（组名本身可能带空格，截到 " — " 为止）。
function Get-D3d12RoundVerdict([int]$ExitCode, [string[]]$Lines, [bool]$TimedOut, [int]$TimeoutSec) {
  $last = ''
  foreach ($l in $Lines) { if ("$l".Trim()) { $last = "$l".Trim() } }
  $groups = [Collections.Generic.List[string]]::new()
  foreach ($l in $Lines) {
    if ("$l" -match '^\s*\[FAIL\]\s+(.*)$') {
      $n = $Matches[1]
      $i = $n.IndexOf(' — ')
      if ($i -ge 0) { $n = $n.Substring(0, $i) }
      $n = $n.Trim()
      if ($n -and -not $groups.Contains($n)) { $groups.Add($n) }
    }
  }
  $ok = (-not $TimedOut) -and ($ExitCode -eq 0) -and ($last -match '^RESULT: PASS\b')
  $note = "exit $ExitCode, last line: $(if ($last) { $last } else { '(none)' })"
  if ($groups.Count) { $note += "; [FAIL] groups: $($groups -join ', ')" }
  if ($TimedOut) { $note += "; HUNG: killed after $TimeoutSec s" }
  return [pscustomobject]@{ Ok = $ok; Last = $last; FailGroups = $groups.ToArray(); Note = $note }
}
# 计划（-DryRun 打印；正式运行开头也打印一遍）
function Show-Plan {
  $kp = if ($KmtprobeExe) { $KmtprobeExe } else { '<kmtprobe>' }
  $ks = if ($KmtsmokeExe) { $KmtsmokeExe } else { '<kmtsmoke>' }
  $gd = if ($GpudiagScript) { $GpudiagScript } else { '<gpudiag>' }
  $allTxt = if ($VariantInfo[$Variant].All) { '-All' } else { '(no -All: wddm)' }
  Say ''
  Say ("  plan (steps T4b-0..7 plus the vulkan / opencl / display-device rounds; variant $Variant; kmtprobe $allTxt; kmt timeout ${KmtTimeoutSec} s; hold ${HoldMs} ms; log wait ${LogWaitSec} s):")
  Say "    0  baseline (read-only): device / verifier /query (running kernel) / $PostSwitch / kernel log length -> state-before.txt; the four display-state items for T4b-S8 (GpuDisplay / $PostSwitch / GPU display device / HDMI display device present)"
  if ($SkipInstall) { Say '    1  install skipped (-SkipInstall): device DriverVersion must equal the package INF DriverVer' }
  elseif ($Resident) { Say "    1  pwsh -NoProfile -File $ResidentScript -PackageDir $Package -GpuRoot $GpuRoot -Display gpu$(if ($NoVulkan) { ' -NoVulkan' })   (the only install form — in-place upgrade: the GPU driver is updated and install-resident restarts the device, the HDMI display device stays off and the virtual display may be enabled without reported monitors; 3010 = stop; FAIL = skip 2..6)" }
  elseif ($script:DispPath.New) { Say "    1  pwsh -NoProfile -File $(Join-Path $Package 'install-gpu.ps1') -Variant $Variant -PackageDir $Package -GpuRoot $GpuRoot   (3010 = stop; FAIL = skip 2..6; NOTE: on the GPU display without -Resident install-gpu's post-install checks want sources >= 1, which the board reports as 0: use -Resident)" }
  else { Say "    1  pwsh -NoProfile -File $(Join-Path $Package 'install-gpu.ps1') -Variant $Variant -PackageDir $Package -GpuRoot $GpuRoot   (3010 = stop; FAIL = skip 2..6)" }
  Say "       then: device OK + class $($VariantInfo[$Variant].Class); DriverVersion == <DriverVer from $($VariantInfo[$Variant].Inf)>; kernel log offset"
  if ($Resident) {
    Say "    R1 display state (registry + device states): GpuDisplay non-zero, $PostSwitch = 0, GPU display device OK/Display, HDMI display device absent or disabled, virtual display absent, all disabled, or enabled without reported RK3588IDD Monitor devices (current PnP ContainerId; unknown fails); kmtprobe enum sources = INFO only (0 on the board); no device is enabled or restarted and dwm is not restarted; processes holding rk3588gpu_umd.dll must be dwm only; kernel log offset re-taken"
    Say "    R9 (finally, also after a failure) the same display state + GPU Display OK + version == package; sources INFO only"
  }
  foreach ($s in $ProbeSets) { Say ("    {0}  {1} {2}   (timeout {3} s)" -f $s.Tag, $kp, ((Get-ProbeArgs $s.Sub) -join ' '), $KmtTimeoutSec) }
  # 2m（D3D11.1 接口）的计划行；探针缺了写明跳过
  if ($D3d11probeExe) {
    Say "    2m $D3d11probeExe (default suite; then -d3d111 — the D3D11.1 switch is on by default and judged off only when $D3d11OffFile is present; on = 7 versions + Interface=0x000b000f (RK_UMD_DDI=111) or 12 versions + Interface=0x000b0027 (default) + runtime accepted in the UMD log, -d3d111 four TEST PASS; off = 'd3d11 switch: off' + 6 versions + no D3D11.1-only lines, -d3d111 archived)   (timeout $KmtTimeoutSec s; skipped on the mcdm variant: D3D11 needs a Display adapter)"
    # 2n（拒绝名单）的计划行；与 2m 同一探针，mcdm 同样跳过
    Say "    2n denylist (default is allow): 2m default run's UMD log must have 'ACCEPT process d3d11probe.exe (default)'; then RK_UMD_DENY=d3d11probe.exe and RK_UMD_DENY=* runs of the same probe must be refused (RESULT fl=none exit=1 + UMD 'REFUSE ... (deny: env)', no ACCEPT)   (timeout $KmtTimeoutSec s)"
  } else {
    Say '    2m d3d11probe not found (<Package>\probe-x86\d3d11probe.exe or <GpuRoot>\tools\d3d11probe.exe) — step recorded as INFO skipped'
    Say '    2n denylist skipped with it (needs the same d3d11probe)'
  }
  # D3D11 回归：2p（FL11 测试开关）的计划行；探针缺了写明跳过。
  if ($Fl11probeExe) {
    Say "    2p $Fl11probeExe (FL11 feature level, D11: four rounds, probe env RK_UMD_ALLOW=fl11probe.exe unchanged in every round - default (RK_UMD_FL11 / RK_UMD_FL111 unset): default suite -> RESULT fail=0, fl=11_0 and a UMD log runtime-accepted level line at or above 11_0, then -rep -fmt -f111 -fl 11_1 -> RESULT fail=0, fl=11_1 with SKIP limited to the two 16-bpp items and a runtime-accepted level line at or above 11_1, the UMD log CreateDevice level line must say source default (its level is the DDI device level the runtime builds, i.e. the highest reported tier, so it may be higher than the requested level), and -tess -> RESULT fail=0, skip=0; RK_UMD_FL11=0 -> the UMD log tier line says highest 10_1, source env RK_UMD_FL11=0; RK_UMD_FL111=0 -> default suite RESULT fail=0, fl=11_0 and the tier line says highest 11_0, source env RK_UMD_FL111=0; RK_UMD_FL11=1 test switch -> -cs, -uav and -pipe with RK_UMD_FL11=1 -> RESULT fail=0, fl=11_0, then -rep -fmt -f111 -fl 11_1 -> RESULT fail=0, fl=11_1, then -opt -fl 11_1 -> RESULT fail=0, fl=11_1 with no SKIP and a runtime-accepted level line at or above 11_1, then -tess -> RESULT fail=0, skip=0; the -tile group runs in tools\board\d11-opt-regress.ps1, not here)   (timeout $KmtTimeoutSec s; skipped on the mcdm variant: the probe needs a Display adapter)"
  } else {
    Say '    2p fl11probe not found (<Package>\fl11probe.exe or <GpuRoot>\tools\fl11probe.exe) — step recorded as INFO skipped'
  }
  foreach ($s in $SmokeSets) { Say ("    {0}  {1} {2}   (timeout {3} s{4})" -f $s.Tag, $ks, ((Get-SmokeArgs $script:DispPath.New $s) -join ' '), $KmtTimeoutSec, $(if ($s.Hang) { '; then Start-Sleep 3' } else { '' })) }
  if ($SkipFaultInject) { Say '    4  FAULT_INJECT skipped (-SkipFaultInject)' }
  else {
    Say "    4a pwsh -NoProfile -File $gd engine info   (parse 'resets <N0>' and 'engine resets <n>');  4b engine fault 1   (judge 'engine fault: OK' + 'reason 1 (')"
    Say "    4c $ks -Timeout 10000   (INFO only: RESULT FAIL expected, fence does not advance -> VidSch TDR ~2.2 s, reason 1); then Start-Sleep 3"
    Say "    4d pwsh -NoProfile -File $gd engine info   (judge resets == N0+1, last reason 1; single-engine resets +2 INFO with EngineReset=1, minus the job-timeout rounds);  4e $ks -Timeout 5000   (normal chain: PASS)"
  }
  Say "    5  $kp counters $(if ($VariantInfo[$Variant].All) { '-All' })   -> counters-B.txt; deltas vs counters-A: alloc created==destroyed==freed, kobj_map==kobj_unmap, ddi CREATE/DESTROY CONTEXT|DEVICE|PROCESS$(if ($script:DispPath.New) { '   (GPU display: the four create/destroy deltas are INFO only — dwm composes on the GPU; destroyed==freed and CREATEPROCESS==DESTROYPROCESS still judged)' })"
  if ($NoVulkan) { Say '    V  vulkan round skipped (-NoVulkan)' }
  else {
    $vkNote = if (Test-Path -LiteralPath $VkInstScript) { '' } else { '   (NOTE: no vulkan\ in the package -> INFO skipped)' }
    Say "    V  vulkan round (T4b-V1..V8; V9 runs in the S round; -VulkanExpect $VulkanExpect, -GlExpect $GlExpect)$vkNote"
    if ($NoKhronos) { Say "       (-NoKhronos: V1 / V2 skipped; install-gpu gets -NoKhronos at step 1; V3 --load-icd uses the package dll $VkIcdDll)" }
    Say "       V1 pwsh -NoProfile -File $VkInstScript -VerifyOnly -Pkg $VkPkgDir   (T4b-1's install-gpu 4b already installed the ICD);  V2 registry 64-bit: HKLM\$VkRegSub '$VkIcdJson' = REG_DWORD 0"
    Say "       V3 $VkminiExe --load-icd $VkIcdDll;  V4 $VkminiExe (loader);  V4w VK_LOADER_DEBUG=driver $VkminiExe (loader source: gpu software key -> legacy disp key -> Khronos);  V5 PANVK_DEBUG=startup $VkminiExe;  V6 $VkcomputeExe -t 10000   (env stripped: VK_* / PANVK_DEBUG / MESA_LOG*; timeout $KmtTimeoutSec s)"
    Say "       V7 $VkgfxExe -t 10000   (VulkanExpect $VulkanExpect$(if ($VulkanExpect -eq 'gfx') { ': want exit 0 + RESULT fail=0' } else { ': INFO only, judged only under -VulkanExpect gfx' }))"
    Say "       V8 $WgltriExe -t 20000   (GlExpect $GlExpect$(if ($GlExpect -eq 'pass') { ': want exit 0 + RESULT fail=0 + renderer contains zink' } else { ': INFO only, judged only under -GlExpect pass' }))"
  }
  if ($NoOpenCl) { Say '    CL opencl round skipped (-NoOpenCl)' }
  else {
    $clNote = if (Test-Path -LiteralPath $ClArmProbe) { '' } else { '   (NOTE: no opencl\ in the package -> INFO skipped)' }
    Say "    CL opencl round (steps CMP-REG-ICD / CMP-CTS-PROBE / CMP-REG-ARCH; after the vulkan round and before 6)$clNote"
    Say "       CMP-REG-ICD gpu software key: OpenCLDriverName + OpenCLDriverNameWow (REG_MULTI_SZ, both paths exist in the DriverStore %13%); $ClSysLoader + $ClWowLoader present (the system loader - only presence and version, the package carries none)"
    Say "       CMP-CTS-PROBE $ClArmProbe -icd <the RusticlOpenCL.dll named by OpenCLDriverName>   (want RESULT ... fail=0)"
    Say "       CMP-REG-ICD $ClArmProbe -loader   (want fail=0 + exactly one platform, rusticl)"
    Say "       CMP-REG-ARCH $ClX64Probe -loader (module line with RusticlOpenCL_x64.dll) and $ClX86Probe -loader (module line with RusticlOpenCL_x86.dll); both want fail=0   (env stripped: OCL_ICD_FILENAMES / RUSTICL_*; only stdout TEST / RESULT / module lines are judged)"
  }
  if ($HwSch) {
    Say "    H1 $kp $(if ($VariantInfo[$Variant].All) { 'wddm27caps -All' } else { 'wddm27caps' }) -> kmtprobe-hwsch-caps.txt (read HwSchSupported / HwSchEnabled / HwSchEnabledByDefault; query failure = FAIL, Enabled=0 itself is not a query failure)"
    Say "    H2 $ks -hwqueue -> kmtsmoke-hwqueue.txt (two queues, command series, progress fences and offscreen results; exit 0 + RESULT PASS = PASS; exit 2 + hwqueue_skip + RESULT INFO = INFO skip when the OS has not enabled hardware scheduling)"
    Say '    H3 after the T4b-6 restart, the same kernel log window must have stop-device DDI counts CreateHwQueue > 0 and SubmitCommandToHwQueue > 0; CreateHwContext is only reported (this system builds queues on contexts that carry HwQueueSupported and never calls CreateHwContext); an incomplete window or a skipped/failed H2 = INFO not judged'
  }
  Say "    6  pnputil /restart-device $InstanceId -> kernel-log-window.txt / kernel-log-keys.txt -> judged (reason 8 == 2, groups lost 1+4, culprit+held-mid-packet/innocent, reason 1 no-terminate, E-line whitelist counts, TDR reconciliation, QueueCount rejections == 0, stop+release hand-back line present and no refusal line ('is not the POST display' / 'keep port none'); the both-ports-lit refusal whose line says port 0 and port 1 connected 1 = PASS (designed: the system calls StopDevice), no stop+release line and no hand-back call in the stop-device ddi counts = INFO (the system did not call the hand-back entry); hard reset / evict-hook kill / relink / W count = INFO); then $ks -Timeout 5000 (alive)$(if ($script:DispPath.New) { '   (GPU display: groups lost and innocent are judged as "not fewer than the legacy expectation" — dwm adds its own groups)' })$(if ($script:ErRegAtPlan -eq 'unset' -or ($script:ErRegAtPlan -match '^\s*-?\d+$' -and [long]$script:ErRegAtPlan -ne 0)) { '   (EngineReset is on: reason 8 must be 0, single-engine "ResetEngine node 0: done" and "engine-reset group ... culprit" take its place, E tdr: ResetFromTimeout only 4c, the ResetEngine status line only 4c with its reason)' } else { '   (EngineReset written 0, or unknown judged as off: the whole-adapter criteria above apply unchanged, no extra judged step)' })"
  Say "    W  WDDM level + capability/feature readback (after the T4b-6 window and before 3m): the 'loaded' line and 'start device:' line must both say WDDM $ExpectWddm (-ExpectWddm; neither line = INFO, a line that differs or two lines that disagree = FAIL); the lines are read from the log segment after the restart (a second Get-LogWindow with Nth = 2, because the T4b-6 window stops at the stop-device counter block); then $kp $(if ($VariantInfo[$Variant].All) { 'wddmcaps -All' } else { 'wddmcaps' }) -> kmtprobe-wddmcaps.txt (2.7 / 2.9 / 3.0 / 3.1 caps, every bit) and $kp $(if ($VariantInfo[$Variant].All) { 'features -All' } else { 'features' }) -> kmtprobe-features.txt (D3DKMTIsFeatureEnabled, driver features 0-5 and 31-37: version / enabled / known / drv / cfg); both want exit 0 + RESULT PASS or INFO"
  Say ("    3m $ks -Timeout 10000 -Hang -Bystanders 3   (runs after 6, outside the T4b-6 log window; EngineReset $(if ($script:ErRegAtPlan -match '^\s*-?\d+\s*$') { $script:ErRegAtPlan } else { 'unset (= on)' }) from the registry: on = 3/3 keep their device, off = 0/3 lose it (DEVICE_REMOVED), the verdict is picked by the switch; then Start-Sleep 3)")
  # S 轮实际跑在第 6 步之后、汇总之前，计划行按执行顺序列在 6 之后。不装 disp 变体，
  # S2 判设备状态、S4～S7 判 ICD 注册与呈现；S8 在 S 轮之后另比一次开头那四项，不占计划行。
  if ($NoDisp) { Say '    S  display-device round skipped (-NoDisp)' }
  else {
    Say '    S  display-device / ICD round (T4b-S2, S4..S7 + V9; runs after 6, no disp package needed)'
    Say "       S2 ${DispInstanceId}: absent (new ACPI table) = PASS; present and disabled (problem 22, or 32 with rk3588disp Start 4) = PASS; present and enabled = FAIL;  S4 $kp enum -All -> kmtprobe-S4.txt (display=1 / ours_display=1 adapter counts: note only)"
    Say "       S5 software key: four ICD values + DriverStore trio, gpu key first (paths under rk3588gpu.inf_) else the fallback package disp key (rk3588disp.inf_, noted) -> gpu-key-S5.txt / disp-key-S5.txt"
    Say "       S6 $VkminiExe (VK_LOADER_DEBUG=driver: the ICD comes from DriverStore, Khronos when neither key registers) -> vkmini-S6.txt"
    Say "       S7 Khronos off: C:\rock5t\gpu\vulkan\install-vulkan.ps1 -Uninstall -> $VkminiExe / vkcompute / vkgfx (judged as V6/V7 per -VulkanExpect) -> reinstall unless -NoKhronos"
    if ($Session1) {
      Say "       V9/V9d/V10 (wgltri), V11/V11b (vkswap), V12 (d3d11probe -window)$(if ($D3d9probeExe -and $VariantInfo[$Variant].Class -eq 'Display') { ' and V16 (d3d9probe -clear)' }) run in session 1 via a one-shot interactive scheduled task (rock5t-t4b-$stamp-N, principal = console user, LogonType Interactive, no password)$(if ($D3d9probeExe -and $VariantInfo[$Variant].Class -eq 'Display') { '; V17 (-states) and V18 (-query) run in the same loop after V16' })"
      Say "       V9  wgltri.exe -t 20000 from a clean temp dir (system opengl32, no Mesa opengl32.dll beside the exe; judged whatever -GlExpect: want renderer contains zink, exit code and renderer recorded) -> wgltri-V9-s1.txt"
      Say "       V9d wgltri.exe -diag -t 20000 from the same clean temp dir (probe, INFO: the note records the hdc adapter type and the umopengl text) -> wgltri-V9d-s1.txt"
      Say "       V10 $WgltriExe -t 20000 (app-local, double-buffered, SwapBuffers in session 1; Mesa opengl32.dll beside the exe, working dir $VkPkgDir; GlExpect $GlExpect$(if ($GlExpect -eq 'pass') { ': want exit 0 + RESULT fail=0 + renderer contains zink + present: SwapBuffers -> TRUE' } else { ': INFO only, judged only under -GlExpect pass' }); the note records the WSI route line) -> wgltri-V10-s1.txt"
      Say "       V11 $VkswapExe -show -frames 300 -size 1920x1080 (working dir $VkPkgDir; want exit 0 + RESULT pass + 'wsi: device: present path d3d11' + no 'wsi: swapchain:' line + no 'wsi: present:' line + fps >= 55; cpu_per_frame_ms / d3d11= / dcomp= recorded only) -> vkswap-V11-s1.txt"
      Say "       V11b same command with MESA_VK_WSI_DEBUG=sw (want exit 0 + RESULT pass + the route line says 'forces the software path') -> vkswap-V11b-s1.txt"
      if ($D3d11probeExe -and $VariantInfo[$Variant].Class -eq 'Display') {
        Say "       V12 $D3d11probeExe -window 60 2 (working dir the probe's; want exit 0 + RESULT fail=0 + UMD path=gpu_copy_present_cb, no path=gdi_readback; the probe's UMD log is C:\rock5t\tmp\d3d10umd-<pid>.log, sections whose === log start: tick is not older than the tick taken before the task start, process ...\d3d11probe.exe) -> d3d11probe-window-V12-s1.txt"
      } else {
        Say "       V12 d3d11probe -window skipped (no d3d11probe, or the variant is not Display: D3D11 needs a Display adapter)"
      }
      # D3D9 清屏读回。可见窗口要交互桌面，所以在会话 1 跑；RK_UMD_ALLOW 放行探针进程。
      if ($D3d9probeExe -and $VariantInfo[$Variant].Class -eq 'Display') {
        Say "       V16 $D3d9probeExe -clear (session 1; RK_UMD_ALLOW=d3d9probe.exe set on the task's cmd line; want exit 0 + RESULT fail=0 + TEST clear_red PASS: the visible window cleared red, Presented and the GetRenderTargetData readback matches pixel by pixel) -> d3d9probe-clear-V16-s1.txt"
        # V17 / V18 只判探针自己的结论（fail=0）；-states 十七相约 20 s，留在计划任务的 90 s 上限内
        Say "       V17 $D3d9probeExe -states (session 1; RK_UMD_ALLOW=d3d9probe.exe on the cmd line; want exit 0 + RESULT fail=0: the seventeen state readback phases all pass) -> d3d9probe-states-V17-s1.txt"
        Say "       V18 $D3d9probeExe -query (session 1; RK_UMD_ALLOW=d3d9probe.exe on the cmd line; want exit 0 + RESULT fail=0: the six query checks all pass, the frequency check may SKIP under -warp only) -> d3d9probe-query-V18-s1.txt"
      } else {
        Say "       V16 d3d9probe -clear skipped (no d3d9probe, or the variant is not Display: the D3D9 HAL device needs a Display adapter)"
        Say "       V17 d3d9probe -states skipped (no d3d9probe, or the variant is not Display: the D3D9 HAL device needs a Display adapter)"
        Say "       V18 d3d9probe -query skipped (no d3d9probe, or the variant is not Display: the D3D9 HAL device needs a Display adapter)"
      }
      # 应用让出与收回。无压力的一次 -offer 不需要交互桌面，在会话 0 跑；按探针 pid 找它的 UMD 日志。
      # D3D11.1 开关关时运行时不给 DXGI 1.2 表，这一步只存档（与 2m 的 -d3d111 同口径），不判失败。
      if ($D3d11probeExe -and $VariantInfo[$Variant].Class -eq 'Display') {
        Say "       V13 $D3d11probeExe -offer (no pressure, in session 0; want exit 0 + offer2_basic / offer1_basic offer=0x00000000 reclaim=0x00000000 readback=match + the probe's UMD log OfferResources #<n>: Priority=<p> offered=<n> refused=<n> unresolved=<n> bos=<n> Resources=<n>; $D3d11OffFile present = archived INFO) -> d3d11probe-offer-V13.txt"
      } else {
        Say "       V13 d3d11probe -offer skipped (no d3d11probe, or the variant is not Display: D3D11 needs a Display adapter)"
      }
      # -FatalPreempt 复现模式。CS 致命错误碰上 VidSch 的挂起请求时只终止出错的组；kmtsmoke 不需要交互桌面。
      Say "       V14 $ks -FatalPreempt (CS fatal error during a preemption request + the defer test hook, in session 0; want exit 0 + RESULT PASS mode=fatalpreempt + fatal_defer armed (ENGINE_CTL op 5) + fatal_summary drained=blockers, post_ok=1 and culprit_removed=1 (the CS-fatal context runs on a device of its own) + fatal_ddi preempt=+N (N >= 1) with reset_engine / reset_from_timeout / restart_from_timeout all +0 + KMD window: 'CS_FATAL ... deferred by the test hook' and 'sched: CSG n suspend ended ... with a pending fatal error on CS c' and no 'E reset: CSG ack timeout' / 'pre-reset (reason ...)' / 'E tdr: ResetFromTimeout') -> kmtsmoke-FatalPreempt-V14.txt / fatalpreempt-kernel-window-V14.txt"
      Say "       V15 $ks -powercycle 3 (registry Parameters\PowerCycleTest = 1, restart-device, then the warm power cycle; want exit 0 + RESULT pass=3 fail=0 exit=0 + 'TEST powercycle 1..3 PASS' + 3 x 'escape POWER_CYCLE done: mode warm' (each with two status 0x00000000 and 0 terminated) + 3 x 'warm resume: GPU up' in the KMD window, no E line, no cold-path line, no 'log bytes overwritten'; the switch is deleted afterwards and the device is restarted once more so its stop-device block ends the window) -> kmtsmoke-powercycle-V15.txt / powercycle-kernel-window-V15.txt"
    } else {
      Say "       V9 wgltri.exe -t 20000 from a clean temp dir (session 0: archived, INFO only - the presentation needs session 1; the renderer is recorded here and judged under -Session1, where it must contain zink; -Session1 adds V9d and the V10 app-local SwapBuffers check in session 1)"
    }
  }
  # 视频轮：在 S 轮之后、汇总之前。不给 -Video 时只打印一行，其余计划行不变。
  if ($Video) {
    $vidNote = if (Test-Path -LiteralPath $VidRegressScript) { '' } else { '   (NOTE: no vid-regress.ps1 in the package -> INFO skipped)' }
    $vidArgs = Get-VideoRoundArgs $VidRegressScript $Package $GpuRoot (Join-Path $LogDir "t4b-$stamp-base\vid-regress") ([bool]$VideoD3d12) ([bool]$VideoHmft)
    Say "    VID video round (step VID-TEST-APPS; runs after S, outside the T4b-6 log window): pwsh $($vidArgs -join ' ')   (timeout $VidTimeoutSec s; want exit 0 + last line RESULT: PASS; one line here, the per-step detail stays in vid-regress\)$vidNote"
  } else {
    Say '    VID video round not requested (-Video not given)'
  }
  # D3D12 轮：在视频轮之后、汇总之前。不给 -D3d12 时只打印一行，其余计划行不变。
  if ($D3d12) {
    $d12Note = if (Test-Path -LiteralPath $D12RegressScript) { '' } else { '   (NOTE: no d12-regress.ps1 in the package -> INFO skipped)' }
    $d12Args = Get-D3d12RoundArgs $D12RegressScript $Package $GpuRoot (Join-Path $LogDir "t4b-$stamp-base\d12-regress") $D3d12Modules $D3d12Suite
    Say "    D12 D3D12 round (step D12-TEST-REG; runs after VID, outside the T4b-6 log window): pwsh $($d12Args -join ' ')   (timeout $D12TimeoutSec s; want exit 0 + last line RESULT: PASS; one line here, the per-group detail stays in d12-regress\)$d12Note"
  } else {
    Say '    D12 D3D12 round not requested (-D3d12 not given)'
  }
  Say "    7  summary table + RESULT -> $LogDir\t4b-$stamp.txt; exit code = failed steps (RESULT: STOPPED with no failed step: 1)"
}

Say ("run-stage2-t4b {0}  host {1}  pid {2}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz'), [Environment]::MachineName, $PID)
Say ("options: Package {0}, Variant {1}, SkipInstall {2}, SkipFaultInject {3}, NoVulkan {4}, NoKhronos {5}, VulkanExpect {6}, GlExpect {7}, ExpectWddm {8}, NoDisp {9}, Session1 {10}, HoldMs {11}, FaultSettleSec {12}, KmtTimeoutSec {13}, LogWaitSec {14}, DryRun {15}, NoOpenCl {16}" -f $Package, $Variant, [bool]$SkipInstall, [bool]$SkipFaultInject, [bool]$NoVulkan, [bool]$NoKhronos, $VulkanExpect, $GlExpect, $ExpectWddm, [bool]$NoDisp, [bool]$Session1, $HoldMs, $FaultSettleSec, $KmtTimeoutSec, $LogWaitSec, $DryRun, [bool]$NoOpenCl)
if ($Resident) { Say 'options: -Resident (resident config, variant wddm, T4b-1 = install-resident.ps1, R1 / R9 around the run)' }
if ($Video) { Say "options: -Video (video round after the S round: vid-regress.ps1$(if ($VideoD3d12) { ' -D3d12Video' })$(if ($VideoHmft) { ' -Hmft' }), timeout $VidTimeoutSec s)" }
if ($D3d12) { Say "options: -D3d12 (d3d12 round after the video round: d12-regress.ps1$(if ($D3d12Modules) { " -Modules $D3d12Modules" } else { ' -All' })$(if ($D3d12Suite) { " -Suite $D3d12Suite" }), timeout $D12TimeoutSec s)" }
if ($HwSch) { Say 'options: -HwSch (T4b-H1/H2 before the T4b-6 restart, T4b-H3 in its kernel log window; T4b-3 additionally checks that each kmtsmoke run reports the chain path the HwSchEnabled bit calls for; OS-disabled hardware scheduling is INFO skipped, not a failure)' }
# ---- 前置（PC 上误跑时在这里就停：不建目录、不写日志文件；-DryRun 只报告） ----
$pre = @()
if ($Resident) {
  foreach ($f in $ResidentScript) { if (-not (Test-Path -LiteralPath $f)) { $pre += "package has no $(Split-Path -Leaf $f) (-Resident needs a package with this script): $Package" } }
}
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { $pre += 'not running as administrator (install-gpu / pnputil / gpudiag management escapes need it)' }
if (-not (Test-Path -LiteralPath (Join-Path $Package $VariantInfo[$Variant].Inf))) { $pre += "package has no $($VariantInfo[$Variant].Inf): $Package" }
$InstallGpu = Join-Path $Package 'install-gpu.ps1'
if (-not (Test-Path -LiteralPath $InstallGpu)) { $pre += "package has no install-gpu.ps1: $Package" }
function Resolve-Tool([string]$Given, [string]$PkgName, [string[]]$AltNames) {
  if ($Given) { return $Given }
  foreach ($c in (@((Join-Path $Package $PkgName)) + @($AltNames | ForEach-Object { Join-Path (Join-Path $GpuRoot 'tools') $_ }))) {
    if (Test-Path -LiteralPath $c) { return $c }
  }
  return ''
}
$KmtprobeExe = Resolve-Tool $Kmtprobe 'kmtprobe-arm64.exe' @('kmtprobe-arm64.exe', 'kmtprobe.exe')
if (-not $KmtprobeExe -or -not (Test-Path -LiteralPath $KmtprobeExe)) { $pre += "kmtprobe not found (looked for $Package\kmtprobe-arm64.exe, $GpuRoot\tools\kmtprobe-arm64.exe, $GpuRoot\tools\kmtprobe.exe)"; $KmtprobeExe = '' }
$KmtsmokeExe = Resolve-Tool $Kmtsmoke 'kmtsmoke-arm64.exe' @('kmtsmoke-arm64.exe', 'kmtsmoke.exe')
if (-not $KmtsmokeExe -or -not (Test-Path -LiteralPath $KmtsmokeExe)) { $pre += "kmtsmoke not found (looked for $Package\kmtsmoke-arm64.exe, $GpuRoot\tools\kmtsmoke-arm64.exe, $GpuRoot\tools\kmtsmoke.exe)"; $KmtsmokeExe = '' }
# d3d11probe（图形 API 探针，2m 用）缺了不拦前置——mcdm 包不带它，那一步自己记 INFO 跳过
$D3d11probeExe = Resolve-Tool $D3d11probe (Join-Path 'probe-x86' 'd3d11probe.exe') @('d3d11probe.exe')
# d3d9probe（D3D9 探针，V16 用）同样缺了不拦前置，那一步自己记 INFO 跳过。三架构进包
# （ARM64 放包根、x64 / x86 放 probe-x64\ / probe-x86\）；旧包没带时板上放 <GpuRoot>\tools\，或给包根
$D3d9probeExe = Resolve-Tool $D3d9probe 'd3d9probe.exe' @('d3d9probe.exe')
# D11（D11-VAL-REG）：fl11probe（功能等级 11 探针）缺了不拦前置——旧包不带它，那一步自己记 INFO 跳过；
# ARM64 版在包根（build.ps1 放），x64 / x86 版另放 probe-x64\ / probe-x86\，回归只用 ARM64 那份。
$Fl11probeExe = Resolve-Tool $Fl11probe 'fl11probe.exe' @('fl11probe.exe')
$GpudiagScript = Resolve-Tool $Gpudiag 'gpudiag.ps1' @('gpudiag.ps1')
if (-not $GpudiagScript -or -not (Test-Path -LiteralPath $GpudiagScript)) { $pre += "gpudiag.ps1 not found (looked for $Package\gpudiag.ps1, $GpuRoot\tools\gpudiag.ps1)"; $GpudiagScript = '' }
$gpuDev = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
if (-not $gpuDev) { $pre += "device $InstanceId not present: this is the board guard (a PC must not go past here)" }
# 表键前置核对：-DryRun 也走这步；缺键在两种模式下都是直接退出 1（漏键不该等到正式运行才炸）
$tableGaps = @(Get-PlanTableGaps)
if ($tableGaps.Count) {
  foreach ($g in $tableGaps) { Say "PRECHECK FAILED: $g" }
  Say 'RESULT: FAIL (precheck)'
  exit 1
}
$script:DispPath = Read-DisplayPath
# 回归只在长期 GPU 显示上跑（旧路径只能经存档的回退包回去）。不在 GPU 显示上就停：判据都按 GPU 显示
# 上 dwm 在 GPU 上合成写的。电脑上没有 GPU 设备时上面已经拦下，这里不重复报。
if ($gpuDev -and -not $script:DispPath.New) {
  $pre += "this board is not on the long-term GPU display ($($script:DispPath.Basis)): install the package with install-resident.ps1 -Display gpu, then reboot; the old display path needs the archived fallback package (docs/install/setup/display-fallback/README.md)"
}
# 计划行先按注册表说开关（只读）；正式运行在装包后与日志里 'start device: engine reset' 行核对一次
$script:ErRegAtPlan = Read-EngineResetRegistry
if ($DryRun) {
  foreach ($p in $pre) { Say "precheck (dry run, not stopping): $p" }
  if (-not $pre) { Say 'precheck (dry run): ok' }
  Say (Format-DisplayPath $script:DispPath)
  Show-Plan
  Say ''
  Say 'RESULT: DRYRUN (nothing was run, nothing was written)'
  exit 0
}
if ($pre) {
  foreach ($p in $pre) { Say "PRECHECK FAILED: $p" }
  Say 'RESULT: FAIL (precheck)'
  exit 1
}
New-Item -ItemType Directory -Force $LogDir | Out-Null
$summaryPath = Join-Path $LogDir "t4b-$stamp.txt"
[IO.File]::WriteAllLines($summaryPath, [string[]]$script:EarlyLines, $Utf8)
$baseDir = Join-Path $LogDir "t4b-$stamp-base"
New-Item -ItemType Directory -Force $baseDir | Out-Null
Say "summary file: $summaryPath"
Say "baseline directory: $baseDir"
Say "precheck: ok (admin, package $Variant, install-gpu $InstallGpu, kmtprobe $KmtprobeExe, kmtsmoke $KmtsmokeExe, gpudiag $GpudiagScript, device present)"
Say (Format-DisplayPath $script:DispPath)
Show-Plan
$installed = $false
$logOff = 0L
$script:DispBefore = $null
try {
  Say ''; Say '=== T4b-0. baseline (read-only)'
  $st0 = Save-State (Join-Path $baseDir 'state-before.txt')
  $gdItem = Get-Item -LiteralPath $GdKey -ErrorAction SilentlyContinue
  $postNow = $null
  if ($gdItem -and ($gdItem.GetValueNames() -contains $PostSwitch)) { $postNow = $gdItem.GetValue($PostSwitch) }
  $lo0 = Get-LogOffset
  $vRun = if ($script:VerifierRuntimeAtStart) { "yes ($($script:VerifierRuntimeAtStart))" } else { 'no (verifier /query does not list rk3588gpu.sys)' }
  # 单引擎复位次数的基线（4d 的 INFO 用）。gpudiag engine info 只读；旧驱动没有这一行 = n/a。
  # 只在开关开时取：开关关时不加工具调用，第 0 步的行不变。
  $script:ErBase = -1L
  if ($script:ErRegAtPlan -eq 'unset' -or ($script:ErRegAtPlan -match '^\s*-?\d+$' -and [long]$script:ErRegAtPlan -ne 0)) {
    [void](Invoke-Tool $GpudiagScript (@('engine', 'info')) (Join-Path $baseDir 'gpudiag-0.txt'))
    foreach ($l in $script:ToolOut) { if ($l -match '^\s*engine resets\s+(\d+)') { $script:ErBase = [long]$Matches[1] } }
  }
  Record 'T4b-0' 'baseline: device / verifier runtime / DisableAutoAcpiPostDeivce / kernel log' $null ("{0}; verifier running kernel: {1}; {2} = {3}; kernel log {4} lines / {5} B{6} -> state-before.txt" -f (Format-DevState $st0), $vRun, $PostSwitch, $(if ($null -ne $postNow) { $postNow } else { 'absent' }), $lo0.Lines, $lo0.Bytes, $(if ($script:ErBase -ge 0) { "; engine resets $($script:ErBase)" } else { '' }))
  # 回归不许改开发板的显示状态，先取一次 S8 用的四项（直接读注册表与设备状态）
  $script:DispBefore = Read-DisplayStateSnapshot (Join-Path $baseDir 'display-state-before.txt')
  Say ("    display state before: {0} -> display-state-before.txt" -f (Format-DisplayState $script:DispBefore))
  Say ''; Say "=== T4b-1. install ($Variant)"
  $pkgVersion = Get-PackageVersion
  if ($SkipInstall) {
    $st1 = Get-DevState
    $verOk = Test-VersionEq $st1.Version $pkgVersion
    $installed = $st1.Present -and ($st1.Status -eq 'OK') -and ($st1.Class -eq $VariantInfo[$Variant].Class) -and $verOk
    Record 'T4b-1' 'skip install (-SkipInstall): device DriverVersion == package version' $installed ("package INF DriverVer: '$pkgVersion'; $(Format-DevState $st1)")
  } elseif ($Resident) {
    # 常驻配置的安装入口只有一种——install-resident.ps1 -Display gpu 原地升级（同包已装的
    # 组件跳过；GPU 驱动更新并重启设备；HDMI 显示设备与虚拟显示器保持停用；3010 即停）。装完核设备 OK、类 Display、
    # 版本 == 包；版本不符由 $installed 记 FAIL。
    $instArgs = @('-PackageDir', $Package, '-GpuRoot', $GpuRoot, '-Display', 'gpu')
    if ($NoVulkan) { $instArgs += '-NoVulkan' }
    $instOk = Invoke-Tool $ResidentScript $instArgs (Join-Path $baseDir 'install-t4b-1-resident.txt')
    Stop-IfRebootPending 'install-resident'
    $st1 = Wait-DevOk 120
    $verOk = Test-VersionEq $st1.Version $pkgVersion
    $installed = $instOk -and $st1.Present -and ($st1.Status -eq 'OK') -and ($st1.Class -eq $VariantInfo[$Variant].Class) -and $verOk
    Record 'T4b-1' 'install-resident -Display gpu (in-place upgrade; device OK, class Display, DriverVersion == package; the HDMI display device stays off and the virtual display may be enabled without reported monitors)' $installed ("install-resident exit $($script:ToolExit); package INF DriverVer: '$pkgVersion'; $(Format-DevState $st1)")
  } else {
    # -NoKhronos 透传给 install-gpu（4b 跳过 + 清掉板上已有的 Khronos 注册）
    $instArgs = @('-Variant', $Variant, '-PackageDir', $Package, '-GpuRoot', $GpuRoot)
    if ($NoKhronos) { $instArgs += '-NoKhronos' }
    $instOk = Invoke-Tool $InstallGpu $instArgs (Join-Path $baseDir 'install-t4b-1.txt')
    Stop-IfRebootPending "install $Variant"
    $st1 = Wait-DevOk 120
    $verOk = Test-VersionEq $st1.Version $pkgVersion
    $installed = $instOk -and $st1.Present -and ($st1.Status -eq 'OK') -and ($st1.Class -eq $VariantInfo[$Variant].Class) -and $verOk
    Record 'T4b-1' "install $Variant (device OK, class $($VariantInfo[$Variant].Class), DriverVersion == package)" $installed ("install-gpu exit $($script:ToolExit); package INF DriverVer: '$pkgVersion'; $(Format-DevState $st1)")
  }
  if (-not $installed) {
    Say '    ! install failed: steps T4b-2..6 are skipped (install-gpu rolls back to the KMDF archive by itself when the device is present); going to the summary'
    foreach ($t in @('T4b-2', 'T4b-2m', 'T4b-2n', 'T4b-2p', 'T4b-3', 'T4b-3m', 'T4b-4', 'T4b-5', 'T4b-V', 'T4b-6', 'T4b-W', 'T4b-S')) { Record $t 'skipped (install failed)' $null '-' }
    Record 'VID-TEST-APPS' $(if ($Video) { 'video round skipped (install failed)' } else { 'video round not requested (-Video not given)' }) $null '-'
    Record 'D12-TEST-REG' $(if ($D3d12) { 'd3d12 round skipped (install failed)' } else { 'd3d12 round not requested (-D3d12 not given)' }) $null '-'
  } else {
    $logOff = (Get-LogOffset).Bytes
    Say "    kernel log offset for T4b-6: $logOff B"
  }
  # 常驻配置不动设备、不结束 dwm（dwm 在 GPU 上合成，持有 rk3588gpu_umd.dll 是正常状态），
  # 按长期 GPU 显示判一次显示状态；源数只记 INFO。R9 在 finally 里用同一组判据再判一次。
  if ($Resident -and $installed) {
    Say ''; Say '=== T4b-R1. resident config: the GPU owns the display, the HDMI display device stays off and the virtual display may be enabled without reported monitors'
    $script:ResidentQuiesced = $true
    $stateR1 = Read-DisplayStateSnapshot (Join-Path $baseDir 'resident-R1-display-state.txt')
    $vR1 = Get-NewPathStateVerdict $stateR1
    Say ("    display state: {0} -> resident-R1-display-state.txt" -f $vR1.Note)
    $enumR1 = Invoke-Kmt $KmtprobeExe (Get-ProbeArgs @('enum')) (Join-Path $baseDir 'resident-R1-enum.txt')
    $srcR1 = Get-AdapterSources $enumR1.Lines
    # 黑名单制下载入进程判据——dwm 不再要求是唯一载入者（缺省放行后 Explorer / 搜索等都会载入），
    # 清单只记 INFO；拒绝名单（wddm\rk_umd_deny.txt）里的进程载入 rk3588gpu_umd.dll 才算失败（它们应走 WARP）。
    $holders = @(Get-UmdHolders)
    $denyR1 = Get-DenylistNames $Package
    $deniedR1 = @(Get-DeniedHolders $holders $denyR1)
    $okR1 = if ($null -eq $vR1.Ok) { $null } else { $vR1.Ok -and $deniedR1.Count -eq 0 }
    Record 'T4b-R1' 'resident config: GpuDisplay non-zero, DisableAutoAcpiPostDeivce = 0, GPU display device OK/Display, HDMI display device absent or disabled, virtual display absent or disabled, no denylisted process holds rk3588gpu_umd.dll' $okR1 ("$($vR1.Note); no device is enabled or restarted and dwm is not restarted (the GPU owns the display); holders (INFO, the denylist decides): $(if ($holders.Count) { $holders -join ', ' } else { 'none' }); denylisted holders (FAIL if any): $(if ($deniedR1.Count) { $deniedR1 -join ', ' } else { 'none' }); $($denyR1.Note) ($(if ($denyR1.DenyAll) { 'denies all' } else { "$($denyR1.Names.Count) name(s)" })); sources (INFO only, 0 on the board): $srcR1 -> resident-R1-display-state.txt / resident-R1-enum.txt")
    $logOff = (Get-LogOffset).Bytes
    Say "    kernel log offset for T4b-6 (re-taken after R1): $logOff B"
  }
  if ($installed) {
    # EngineReset 开关在这里定一次（3m / 4d / 第 6 步都用它）：注册表 Parameters\EngineReset 与
    # 偏移之前日志里最后一条 'start device: engine reset <0|1>'（驱动在 StartDevice 打）核对，不一致记 FAIL。
    $erLog = Get-LogLastStartValue $logOff 'start device: engine reset (\d+)'
    $erVals = @(); if ($null -ne $erLog.Value) { $erVals = @([int]$erLog.Value) }
    $script:ErState = Get-EngineResetState (Read-EngineResetRegistry) $erVals
    Say ("  engine reset: {0} ({1}; {2})" -f $(if ($script:ErState.Switch -eq 1) { 'on (single-engine timeout recovery)' } elseif ($script:ErState.Switch -eq 0) { 'off (whole-adapter timeout recovery)' } else { 'unknown (criteria picked as off)' }), $script:ErState.Note, $erLog.Source)
    Say ''; Say '=== T4b-2. kmtprobe (11 subcommands; kmtprobe -All per variant)'
    $cA = $null
    foreach ($s in $ProbeSets) {
      Say ("--- kmtprobe {0}   ({1})" -f ((Get-ProbeArgs $s.Sub) -join ' '), $s.What)
      $r = Invoke-Kmt $KmtprobeExe (Get-ProbeArgs $s.Sub) (Join-Path $baseDir $s.Save)
      $ok = ($r.Code -eq 0) -and ($r.Result -eq 'PASS') -and (-not $r.TimedOut)
      if ($s.Tag -eq '2g') {
        Record 'T4b-2g' 'kmtprobe walk -Va 0x200000 (KMD leaf-table reservation start; archived)' $null ("{0}; INFO only: the orchestrator checks lvl 2 idx 0 against the KMD L1" -f (Get-KmtNote $r))
      } else {
        Record "T4b-$($s.Tag)" ("kmtprobe $($s.Sub -join ' ')") $ok (Get-KmtNote $r)
      }
      if ($s.Tag -eq '2d') { $cA = Parse-Counters $r.Lines }
    }
    Say ''; Say '=== T4b-2m. D3D11.1 interface: d3d11probe + the UMD log'
    if (-not $D3d11probeExe) {
      Record 'T4b-2m' 'skipped (d3d11probe not found: <Package>\probe-x86\d3d11probe.exe or <GpuRoot>\tools\d3d11probe.exe)' $null 'the S14-flow1 step needs the packaged probe (wddm packages carry probe-x86\d3d11probe.exe)'
      Record 'T4b-2n' 'skipped (d3d11probe not found: the denylist steps run the same probe)' $null 'the denylist steps need probe-x86\d3d11probe.exe'
    } elseif ($VariantInfo[$Variant].Class -ne 'Display') {
      Record 'T4b-2m' "skipped (variant ${Variant}: D3D11 needs a Display adapter; the step runs under -Variant wddm)" $null "GPU class: $($VariantInfo[$Variant].Class)"
      Record 'T4b-2n' "skipped (variant ${Variant}: the denylist steps need a Display adapter)" $null "GPU class: $($VariantInfo[$Variant].Class)"
    } else {
      # 缺省档按两个关闭开关的文件算（第二段起缺省报 11_1）：文件都不在是 11_1。
      $fl11Off = Test-Path -LiteralPath $Fl11OffFile -PathType Leaf
      $fl111Off = Test-Path -LiteralPath $Fl111OffFile -PathType Leaf
      $defaultFl = if ($fl11Off) { '10_1' } elseif ($fl111Off) { '11_0' } else { '11_1' }
      $defaultFlSrc = if ($fl11Off) { "$Fl11OffFile present" } elseif ($fl111Off) { "$Fl111OffFile present" } else { 'no off file: default level 11_1' }
      # 缺省套：两条显示路径、开关两态都跑。判 RESULT fail=0 与缺省档。
      $rDef = Invoke-Kmt $D3d11probeExe @() (Join-Path $baseDir 'd3d11probe-default.txt')
      $vDef = Get-D3d11ProbeVerdict $rDef.Lines $false $defaultFl
      $dDef = if ($rDef.TimedOut) { "HUNG: killed after $($rDef.TimeoutSec) s" } else { $vDef.Note }
      Record 'T4b-2m' "d3d11probe default suite (want: RESULT fail=0, fl=$defaultFl — the default level with the D3D11.1 DDI reported; $defaultFlSrc)" $(if ($rDef.TimedOut) { $false } else { $vDef.Ok }) $dDef
      # UMD 日志：探针自己那份（进程号 = 探针 pid，Invoke-Kmt 回传）；dwm 那份在场时一并核（缺席写进 Note，不判）。
      # 两份都只取本次运行的段落：探针用启动前取的 StartTick；dwm 是常驻进程，取它进程启动时刻对应的 tick。
      $probeLog = "C:\rock5t\tmp\d3d10umd-$($rDef.Pid).log"
      $probeAll = @()
      if (Test-Path -LiteralPath $probeLog) { $probeAll = @(Get-Content -LiteralPath $probeLog -ErrorAction SilentlyContinue | ForEach-Object { "$_" }) }
      $probeSec = Get-UmdLogSection $probeAll $rDef.StartTick $rDef.StartTime
      $probeLines = @($probeSec.Lines)
      $dwmLines = @()
      $dwmProc = Get-Process -Name dwm -ErrorAction SilentlyContinue | Select-Object -First 1
      $dwmLog = ''
      $dwmSec = $null
      if ($dwmProc) {
        $dwmLog = "C:\rock5t\tmp\d3d10umd-$($dwmProc.Id).log"
        $dwmAll = @()
        if (Test-Path -LiteralPath $dwmLog) { $dwmAll = @(Get-Content -LiteralPath $dwmLog -ErrorAction SilentlyContinue | ForEach-Object { "$_" }) }
        # dwm 从上一次开机关机以来一直在跑：它进程启动之后的段落才是这一次的，更早的是别的进程复用同一文件留下的。
        $dwmStartTick = [Environment]::TickCount64 - [long][Math]::Max(0, ([DateTime]::Now - $dwmProc.StartTime).TotalMilliseconds)
        $dwmSec = Get-UmdLogSection $dwmAll $dwmStartTick $dwmProc.StartTime
        $dwmLines = @($dwmSec.Lines)
      }
      # D3D11.1 接口缺省开，板上有关闭文件才按关判（UMD 读的三处里，回归能控制的只有这一处固定路径）。
      $d3d11Off = Test-Path -LiteralPath $D3d11OffFile -PathType Leaf
      $vUmd = Get-D3d11UmdVerdict $probeLines $dwmLines $d3d11Off
      $umdNote = $vUmd.Note
      if (-not $probeLines.Count) { $umdNote += '; ' + (Get-UmdLogMissNote $probeLog $probeSec) }
      if ($dwmProc -and -not $dwmLines.Count -and (Test-Path -LiteralPath $dwmLog)) { $umdNote += '; dwm ' + (Get-UmdLogMissNote $dwmLog $dwmSec) }
      Record 'T4b-2m' ("UMD log vs the D3D11.1 switch ({0}; on: 7 versions + Interface=0x000b000f or 12 versions + Interface=0x000b0027, runtime accepted; off: 'd3d11 switch: off', 6 versions, no D3D11.1-only lines)" -f $(if ($d3d11Off) { "off: $D3d11OffFile present" } else { "on by default: no $D3d11OffFile" })) $vUmd.Ok $umdNote
      # -d3d111：开关开才判（四项 TEST 在明细行尾，Get-D3d11ProbeVerdict 按行尾匹配）；开关关只存档——10.1 接口上的
      # 表现是上板基线，自动判 PASS/FAIL 都没有依据。
      $r111 = Invoke-Kmt $D3d11probeExe @('-d3d111') (Join-Path $baseDir 'd3d11probe-d3d111.txt')
      if (-not $d3d11Off) {
        $v111 = Get-D3d11ProbeVerdict $r111.Lines $true $defaultFl
        $d111 = if ($r111.TimedOut) { "HUNG: killed after $($r111.TimeoutSec) s" } else { $v111.Note }
        Record 'T4b-2m' "d3d11probe -d3d111 (switch on by default; want: four TEST PASS at line end, RESULT fail=0, fl=$defaultFl)" $(if ($r111.TimedOut) { $false } else { $v111.Ok }) $d111
      } else {
        $res111 = @($r111.Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
        Record 'T4b-2m' "d3d11probe -d3d111 archived (switch off: $D3d11OffFile present; the 10.1 baseline is judged by hand)" $null ("last RESULT: $(if ($res111.Count) { Short $res111[0] 110 } else { 'none' }); output -> d3d11probe-d3d111.txt")
      }

      # 2n：拒绝名单三判据。2m 缺省套那轮探针自己的日志（$probeLines）判缺省放行；
      # 点名拒与 `*` 各再跑一次（环境变量只影响那个子进程），判设备建不出 + UMD REFUSE 行。
      Say '--- denylist: default accept, deny by name, deny all'
      $v2na = Get-DenylistVerdict $rDef.Lines $probeLines $false -StartTime $rDef.StartTime -ExpectLevel $defaultFl
      Record 'T4b-2n' "d3d11probe default run (want: UMD log has 'ACCEPT process d3d11probe.exe (default)' — every process is accepted unless denied)" $v2na.Ok $v2na.Note
      $r2n = Invoke-Kmt $D3d11probeExe @() (Join-Path $baseDir 'd3d11probe-deny-name.txt') -SetEnv @{ RK_UMD_DENY = 'd3d11probe.exe' }
      $d2nLog = "C:\rock5t\tmp\d3d10umd-$($r2n.Pid).log"
      $d2nAll = @()
      if (Test-Path -LiteralPath $d2nLog) { $d2nAll = @(Get-Content -LiteralPath $d2nLog -ErrorAction SilentlyContinue | ForEach-Object { "$_" }) }
      $d2nSec = Get-UmdLogSection $d2nAll $r2n.StartTick $r2n.StartTime
      $d2nLines = @($d2nSec.Lines)
      $v2n = Get-DenylistVerdict $r2n.Lines $d2nLines $true -StartTime $r2n.StartTime
      $v2nNote = $v2n.Note
      if (-not $d2nLines.Count) { $v2nNote += '; ' + (Get-UmdLogMissNote $d2nLog $d2nSec) }
      Record 'T4b-2n' "d3d11probe with RK_UMD_DENY=d3d11probe.exe (want: refused — RESULT fl=none exit=1 + UMD 'REFUSE process d3d11probe.exe (deny: env)', no ACCEPT)" $(if ($r2n.TimedOut) { $false } else { $v2n.Ok }) $v2nNote
      $r2s = Invoke-Kmt $D3d11probeExe @() (Join-Path $baseDir 'd3d11probe-deny-star.txt') -SetEnv @{ RK_UMD_DENY = '*' }
      $d2sLog = "C:\rock5t\tmp\d3d10umd-$($r2s.Pid).log"
      $d2sAll = @()
      if (Test-Path -LiteralPath $d2sLog) { $d2sAll = @(Get-Content -LiteralPath $d2sLog -ErrorAction SilentlyContinue | ForEach-Object { "$_" }) }
      $d2sSec = Get-UmdLogSection $d2sAll $r2s.StartTick $r2s.StartTime
      $d2sLines = @($d2sSec.Lines)
      $v2s = Get-DenylistVerdict $r2s.Lines $d2sLines $true -StartTime $r2s.StartTime
      $v2sNote = $v2s.Note
      if (-not $d2sLines.Count) { $v2sNote += '; ' + (Get-UmdLogMissNote $d2sLog $d2sSec) }
      Record 'T4b-2n' "d3d11probe with RK_UMD_DENY=* (want: every process refused — same REFUSE verdict as the named deny)" $(if ($r2s.TimedOut) { $false } else { $v2s.Ok }) $v2sNote
    }
    # D3D11 回归：2p，功能等级四轮：缺省、退到 10_1、退到 11_0、测试开关。开关只给探针进程设，
    # dwm 与其它进程照旧。缺省轮（两处环境变量都清掉）跑缺省套（请求 11_0，判 fl=11_0 与"运行时认下"的等级行）
    # 与 11_1 全组（判 fl=11_1 与认下的等级行），并判日志的等级行来源是 default；-tess 也在这一轮跑。
    # 等级行写的是运行时建 DDI 设备时给的那一档：运行时按 GetCaps 报的最高档建，探针请求 11_0 时这一行仍是
    # 11_1（电脑实测），所以 Get-Fl11ProbeVerdict 只要求它不低于请求的等级，档位与来源另判。
    # 退到 10_1（RK_UMD_FL11=0）与退到 11_0（RK_UMD_FL111=0）各跑一次缺省套：10_1 上探针建不出 11_0 设备，
    # 设备项不计，判日志的档位行/等级行来源与最高档。测试开关轮（RK_UMD_FL11=1）照旧：-cs / -uav / -pipe
    # 判 fl=11_0，-rep -fmt -f111 -fl 11_1 判 fl=11_1，-opt -fl 11_1 判 fl=11_1（不许 SKIP：opt_vprt_ds 的例外已删，
    # 见 docs/d3d11/optional/vp-rt-index/board-checks.psd1 的 opt 切片 pass=26 fail=0 skip=0），-tess 判
    # fail=0、skip=0。探针缺席整步记 INFO 跳过（旧包不带它）。
    Say ''; Say '=== T4b-2p. FL11 feature level: default 11_1, RK_UMD_FL11=0 -> 10_1, RK_UMD_FL111=0 -> 11_0, RK_UMD_FL11=1 test switch (D11; D11-VAL-REG)'
    if (-not $Fl11probeExe -or -not (Test-Path -LiteralPath $Fl11probeExe)) {
      Record 'T4b-2p' 'skipped (fl11probe not found: <Package>\fl11probe.exe or <GpuRoot>\tools\fl11probe.exe)' $null 'the D11 regression step needs the packaged probe (wddm packages carry fl11probe.exe; x64 / x86 versions live in probe-x64\ / probe-x86\)'
    } elseif ($VariantInfo[$Variant].Class -ne 'Display') {
      Record 'T4b-2p' "skipped (variant ${Variant}: the FL11 probe needs a Display adapter; the step runs under -Variant wddm)" $null "GPU class: $($VariantInfo[$Variant].Class)"
    } else {
      # 缺省档的等级行来源：两处功能等级关闭文件都不在是 default，固定路径的 fl11 文件在是 file <路径>。
      # （DLL 同目录的文件由调用方看不到，来源会写成 file …next to the dll，这时本轮的来源判定不成立，Note 写出实际值）。
      $defFlOff = Test-Path -LiteralPath $Fl11OffFile -PathType Leaf
      $defFl111Off = Test-Path -LiteralPath $Fl111OffFile -PathType Leaf
      $defSrc = if ($defFlOff) { "file $Fl11OffFile" } elseif ($defFl111Off) { "file $Fl111OffFile" } else { 'default' }
      $defEnv = @{ RK_UMD_ALLOW = 'fl11probe.exe' }
      $defClear = @('RK_UMD_FL11', 'RK_UMD_FL111')
      # 缺省轮 1/3：缺省套（请求 11_0）——判 fail=0、fl=11_0、日志有"运行时认下"的等级行（不低于 11_0），
      # 并判等级行的来源是 default。
      $rDef = Invoke-Kmt $Fl11probeExe @() (Join-Path $baseDir 'fl11probe-default.txt') -ClearEnv $defClear -SetEnv $defEnv
      $sDef = Get-UmdRunSection $rDef
      $vDef = Get-Fl11ProbeVerdict $rDef.Lines '11_0' @() $sDef.Lines
      $dDef = if ($rDef.TimedOut) { "HUNG: killed after $($rDef.TimeoutSec) s" } else { $vDef.Note }
      if (-not $sDef.Lines.Count) { $dDef += '; ' + (Get-UmdLogMissNote $sDef.Path $sDef.Section) }
      Record 'T4b-2p' 'fl11probe default suite in the default state (want: RESULT fail=0, fl=11_0; UMD log has a runtime-accepted level line at or above 11_0)' $(if ($rDef.TimedOut) { $false } else { $vDef.Ok }) $dDef
      $vSrc = Get-Fl11LevelSourceVerdict $sDef.Lines 'CreateDevice' '' $defSrc
      $dSrc = if ($rDef.TimedOut) { "HUNG: killed after $($rDef.TimeoutSec) s" } else { $vSrc.Note }
      if (-not $sDef.Lines.Count) { $dSrc += '; ' + (Get-UmdLogMissNote $sDef.Path $sDef.Section) }
      Record 'T4b-2p' "level line source in the default state (want: CreateDevice level line, source '$defSrc')" $(if ($rDef.TimedOut) { $false } else { $vSrc.Ok }) $dSrc
      # 缺省轮 2/3：11_1 全组（同一进程一次建 11_1 设备），-fl 11_1 请求最高档。SKIP 只许两个 16 位格式项
      # （fmt_16bpp_rt5551、fmt_16bpp_rt4444；白名单只在参照侧缺支持位时用到，WARP 报全位、两项 PASS）。
      # 其余项 SKIP 判失败：没有验证到的项不能算通过。
      $rDef11 = Invoke-Kmt $Fl11probeExe @('-rep', '-fmt', '-f111', '-fl', '11_1') (Join-Path $baseDir 'fl11probe-default-11_1.txt') -ClearEnv $defClear -SetEnv $defEnv
      $sDef11 = Get-UmdRunSection $rDef11
      $vDef11 = Get-Fl11ProbeVerdict $rDef11.Lines '11_1' @('fmt_16bpp_rt5551', 'fmt_16bpp_rt4444') $sDef11.Lines
      $dDef11 = if ($rDef11.TimedOut) { "HUNG: killed after $($rDef11.TimeoutSec) s" } else { $vDef11.Note }
      if (-not $sDef11.Lines.Count) { $dDef11 += '; ' + (Get-UmdLogMissNote $sDef11.Path $sDef11.Section) }
      Record 'T4b-2p' 'fl11probe -rep -fmt -f111 -fl 11_1 in the default state (want: RESULT fail=0, fl=11_1, a runtime-accepted level line at or above 11_1; SKIP only the two fmt_16bpp items)' $(if ($rDef11.TimedOut) { $false } else { $vDef11.Ok }) $dDef11
      $vSrc11 = Get-Fl11LevelSourceVerdict $sDef11.Lines 'CreateDevice' '' $defSrc
      $dSrc11 = if ($rDef11.TimedOut) { "HUNG: killed after $($rDef11.TimeoutSec) s" } else { $vSrc11.Note }
      if (-not $sDef11.Lines.Count) { $dSrc11 += '; ' + (Get-UmdLogMissNote $sDef11.Path $sDef11.Section) }
      Record 'T4b-2p' "level line source in the default state, 11_1 group (want: CreateDevice level line, source '$defSrc')" $(if ($rDef11.TimedOut) { $false } else { $vSrc11.Ok }) $dSrc11
      # 缺省轮 3/3：-tess 判 fail=0、skip=0（六项细分失败在 30.0.1108.649 起全过，见
      # docs/d3d11/tessellation/tess-gs-so/testing.md 的验证记录）。
      $rTessDef = Invoke-Kmt $Fl11probeExe @('-tess') (Join-Path $baseDir 'fl11probe-default-tess.txt') -ClearEnv $defClear -SetEnv $defEnv
      $vTessDef = Get-Fl11TessVerdict $rTessDef.Lines
      $dTessDef = if ($rTessDef.TimedOut) { "HUNG: killed after $($rTessDef.TimeoutSec) s" } else { $vTessDef.Note }
      Record 'T4b-2p' 'fl11probe -tess in the default state (want: RESULT fail=0, skip=0)' $(if ($rTessDef.TimedOut) { $false } else { $vTessDef.Ok }) $dTessDef
      # 退到 10_1：RK_UMD_FL11=0。缺省套请求 11_0，10_1 驱动上建不出设备（设备项 FAIL），设备项不计；
      # 判日志的档位行最高档 10_1、来源 env RK_UMD_FL11=0。
      $r101 = Invoke-Kmt $Fl11probeExe @() (Join-Path $baseDir 'fl11probe-fl11-off.txt') -ClearEnv @('RK_UMD_FL111') -SetEnv @{ RK_UMD_FL11 = '0'; RK_UMD_ALLOW = 'fl11probe.exe' }
      $s101 = Get-UmdRunSection $r101
      $v101 = Get-Fl11LevelSourceVerdict $s101.Lines 'GetCaps' '10_1' 'env RK_UMD_FL11=0'
      $d101 = if ($r101.TimedOut) { "HUNG: killed after $($r101.TimeoutSec) s" } else { $v101.Note }
      $last101 = @($r101.Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
      $d101 += "; probe RESULT (device creation on a 10_1 driver is expected to fail, not judged): $(if ($last101.Count) { Short $last101[0] 80 } else { 'none' })"
      if (-not $s101.Lines.Count) { $d101 += '; ' + (Get-UmdLogMissNote $s101.Path $s101.Section) }
      Record 'T4b-2p' 'fl11probe default suite with RK_UMD_FL11=0 (want: UMD log tier line highest 10_1, source env RK_UMD_FL11=0)' $(if ($r101.TimedOut) { $false } else { $v101.Ok }) $d101
      # 退到 11_0：RK_UMD_FL111=0。缺省套请求 11_0，设备建成；判 fail=0、fl=11_0、认下的等级行不低于 11_0，档位行最高 11_0、
      # 来源 env RK_UMD_FL111=0。
      $r110 = Invoke-Kmt $Fl11probeExe @() (Join-Path $baseDir 'fl11probe-fl111-off.txt') -ClearEnv @('RK_UMD_FL11') -SetEnv @{ RK_UMD_FL111 = '0'; RK_UMD_ALLOW = 'fl11probe.exe' }
      $s110 = Get-UmdRunSection $r110
      $v110 = Get-Fl11ProbeVerdict $r110.Lines '11_0' @() $s110.Lines
      $d110 = if ($r110.TimedOut) { "HUNG: killed after $($r110.TimeoutSec) s" } else { $v110.Note }
      if (-not $s110.Lines.Count) { $d110 += '; ' + (Get-UmdLogMissNote $s110.Path $s110.Section) }
      Record 'T4b-2p' 'fl11probe default suite with RK_UMD_FL111=0 (want: RESULT fail=0, fl=11_0, a runtime-accepted level line at or above 11_0)' $(if ($r110.TimedOut) { $false } else { $v110.Ok }) $d110
      $v110Src = Get-Fl11LevelSourceVerdict $s110.Lines 'GetCaps' '11_0' 'env RK_UMD_FL111=0'
      $d110Src = if ($r110.TimedOut) { "HUNG: killed after $($r110.TimeoutSec) s" } else { $v110Src.Note }
      if (-not $s110.Lines.Count) { $d110Src += '; ' + (Get-UmdLogMissNote $s110.Path $s110.Section) }
      Record 'T4b-2p' 'level line source with RK_UMD_FL111=0 (want: tier line highest 11_0, source env RK_UMD_FL111=0)' $(if ($r110.TimedOut) { $false } else { $v110Src.Ok }) $d110Src
      # 测试开关：RK_UMD_FL11=1。-cs、-uav 与 -pipe 各一次，判 fail=0、fl=11_0 与认下的等级行（不低于 11_0）。
      foreach ($m in '-cs', '-uav', '-pipe') {
        $rOn = Invoke-Kmt $Fl11probeExe @($m) (Join-Path $baseDir "fl11probe-on$m.txt") -ClearEnv @('RK_UMD_FL111') -SetEnv @{ RK_UMD_FL11 = '1'; RK_UMD_ALLOW = 'fl11probe.exe' }
        $sOn = Get-UmdRunSection $rOn
        $vOn = Get-Fl11ProbeVerdict $rOn.Lines '11_0' @() $sOn.Lines
        $dOn = if ($rOn.TimedOut) { "HUNG: killed after $($rOn.TimeoutSec) s" } else { $vOn.Note }
        if (-not $sOn.Lines.Count) { $dOn += '; ' + (Get-UmdLogMissNote $sOn.Path $sOn.Section) }
        Record 'T4b-2p' "fl11probe $m (RK_UMD_FL11=1; want: RESULT fail=0, fl=11_0, a runtime-accepted level line at or above 11_0)" $(if ($rOn.TimedOut) { $false } else { $vOn.Ok }) $dOn
      }
      # 测试开关轮的 11_1 全组：判 fail=0、fl=11_1、认下的等级行不低于 11_1；SKIP 只许两个 16 位格式项。
      $rFl11 = Invoke-Kmt $Fl11probeExe @('-rep', '-fmt', '-f111', '-fl', '11_1') (Join-Path $baseDir 'fl11probe-on-11_1.txt') -ClearEnv @('RK_UMD_FL111') -SetEnv @{ RK_UMD_FL11 = '1'; RK_UMD_ALLOW = 'fl11probe.exe' }
      $sFl11 = Get-UmdRunSection $rFl11
      $vFl11 = Get-Fl11ProbeVerdict $rFl11.Lines '11_1' @('fmt_16bpp_rt5551', 'fmt_16bpp_rt4444') $sFl11.Lines
      $dFl11 = if ($rFl11.TimedOut) { "HUNG: killed after $($rFl11.TimeoutSec) s" } else { $vFl11.Note }
      if (-not $sFl11.Lines.Count) { $dFl11 += '; ' + (Get-UmdLogMissNote $sFl11.Path $sFl11.Section) }
      Record 'T4b-2p' 'fl11probe -rep -fmt -f111 -fl 11_1 (RK_UMD_FL11=1; want: RESULT fail=0, fl=11_1, runtime-accepted level line 11_1; SKIP only the two fmt_16bpp items)' $(if ($rFl11.TimedOut) { $false } else { $vFl11.Ok }) $dFl11
      # 11_1 的可选能力一轮：-opt 十一项，判 fail=0、fl=11_1、认下的等级行不低于 11_1。平铺组（-tile）由中模块的
      # 完整回归脚本 tools\board\d11-opt-regress.ps1 跑，不在这条回归里。不许 SKIP：opt_vprt_ds 的例外已删，
      # 依据 docs/d3d11/optional/vp-rt-index/board-checks.psd1 的 opt 切片（三个架构 pass=26 fail=0 skip=0）。
      $rOpt = Invoke-Kmt $Fl11probeExe @('-opt', '-fl', '11_1') (Join-Path $baseDir 'fl11probe-on-opt-11_1.txt') -ClearEnv @('RK_UMD_FL111') -SetEnv @{ RK_UMD_FL11 = '1'; RK_UMD_ALLOW = 'fl11probe.exe' }
      $sOpt = Get-UmdRunSection $rOpt
      $vOpt = Get-Fl11ProbeVerdict $rOpt.Lines '11_1' @() $sOpt.Lines
      $dOpt = if ($rOpt.TimedOut) { "HUNG: killed after $($rOpt.TimeoutSec) s" } else { $vOpt.Note }
      if (-not $sOpt.Lines.Count) { $dOpt += '; ' + (Get-UmdLogMissNote $sOpt.Path $sOpt.Section) }
      Record 'T4b-2p' 'fl11probe -opt -fl 11_1 (RK_UMD_FL11=1; want: RESULT fail=0, fl=11_1, runtime-accepted level line 11_1; no SKIP)' $(if ($rOpt.TimedOut) { $false } else { $vOpt.Ok }) $dOpt
      # 同一轮再跑 -tess：判 fail=0、skip=0。SKIP 一律判失败。
      $rTess = Invoke-Kmt $Fl11probeExe @('-tess') (Join-Path $baseDir 'fl11probe-on-tess.txt') -ClearEnv @('RK_UMD_FL111') -SetEnv @{ RK_UMD_FL11 = '1'; RK_UMD_ALLOW = 'fl11probe.exe' }
      $vTess = Get-Fl11TessVerdict $rTess.Lines
      $dTess = if ($rTess.TimedOut) { "HUNG: killed after $($rTess.TimeoutSec) s" } else { $vTess.Note }
      Record 'T4b-2p' 'fl11probe -tess (RK_UMD_FL11=1; want: RESULT fail=0, skip=0)' $(if ($rTess.TimedOut) { $false } else { $vTess.Ok }) $dTess
    }
    Say ''; Say '=== T4b-3. kmtsmoke (12 runs)'
    foreach ($s in $SmokeSets) {
      $sa = Get-SmokeArgs $script:DispPath.New $s
      Say ("--- kmtsmoke {0}" -f ($sa -join ' '))
      $r = Invoke-Kmt $KmtsmokeExe $sa (Join-Path $baseDir "kmtsmoke-$($s.Tag).txt")
      $ok = ($r.Code -eq 0) -and ($r.Result -eq 'PASS') -and (-not $r.TimedOut) -and (Test-SmokeWant $r $s.Want)
      # 新路径的挂死轮可能由驱动的作业超时收尾（没有 TDR）。记下轮次给 4d / 第 6 步少算超时恢复。
      $jt = ($s.Hang -and $script:DispPath.New -and (Test-JobTimeoutRound $r))
      if ($jt) { $script:JobTimeoutRounds.Add($s.Tag) }
      # 3k 另按 kill_balance 的数值判一次（新路径按带开关的规则：建删差值只记 INFO，destroyed == freed 仍判）
      $kv = if ($s.Tag -eq '3k') { Get-KillBalanceVerdict $script:DispPath.New $r.Lines } else { $null }
      if ($s.Tag -eq '3k' -and $null -ne $kv -and -not $kv.Ok) { $ok = $false }
      # -HwSch：每一项还要核对本次走的是哪条路（系统打开硬件调度时必须走硬件队列链，见 Get-ChainPathVerdict）
      $cpv = if ($HwSch) { Get-ChainPathVerdict @($r.Lines) } else { $null }
      if ($null -ne $cpv -and -not $cpv.Ok) { $ok = $false }
      $note = Get-SmokeNote $r $s.Want $s.Hang
      if ($jt) { $note += '; 作业超时收尾' }
      if ($null -ne $cpv) { $note += "; chain_path=$($cpv.Path)$(if (-not $cpv.Ok) { ' (mismatch: ' + $cpv.Note + ')' })" }
      if ($null -ne $kv -and $kv.Bad.Count) { $note += '; kill_balance BAD: ' + ($kv.Bad -join '; ') }
      if ($null -ne $kv -and $kv.Info.Count) { $note += '; kill_balance INFO: ' + ($kv.Info -join '; ') }
      Record "T4b-$($s.Tag)" ("kmtsmoke $($sa -join ' ')") $ok $note
      if ($s.Hang) { Start-Sleep -Seconds 3 }               # 整卡 TDR 判 DEVICE_REMOVED：等它收尾
    }
    Say ''; Say '=== T4b-4. FAULT_INJECT (gpudiag engine fault 1)'
    if ($SkipFaultInject) {
      Record 'T4b-4' 'FAULT_INJECT skipped (-SkipFaultInject)' $null 'no engine fault, no resets check'
    } else {
      [void](Invoke-Tool $GpudiagScript (@('engine', 'info')) (Join-Path $baseDir 'gpudiag-4a.txt'))
      $n0 = -1L; $r0 = -1L
      foreach ($l in $script:ToolOut) { if ($l -match '^\s*resets\s+(\d+),\s*last reason (\d+)') { $n0 = [long]$Matches[1]; $r0 = [long]$Matches[2] } }
      Record 'T4b-4a' 'gpudiag engine info (before)' ($n0 -ge 0) ("exit $($script:ToolExit); resets $n0, last reason $r0")
      [void](Invoke-Tool $GpudiagScript (@('engine', 'fault', '1')) (Join-Path $baseDir 'gpudiag-4b.txt'))
      $hasOk = [bool](@($script:ToolOut | Where-Object { $_ -match 'engine fault: OK' }).Count)
      $hasR1 = [bool](@($script:ToolOut | Where-Object { $_ -match 'reason\s+1 \(' }).Count)
      Record 'T4b-4b' 'gpudiag engine fault 1' ($hasOk -and $hasR1) ("exit $($script:ToolExit); 'engine fault: OK' seen: $hasOk; 'reason 1 (' seen: $hasR1")
      $sw = [Diagnostics.Stopwatch]::StartNew()
      $r4c = Invoke-Kmt $KmtsmokeExe (@('-Timeout', '10000')) (Join-Path $baseDir 'kmtsmoke-4c.txt')
      $ms4 = [int]$sw.Elapsed.TotalMilliseconds
      Record 'T4b-4c' 'kmtsmoke with the engine faulted (INFO only: RESULT FAIL expected — fence does not advance -> VidSch TDR, reason 1)' $null ("exit $($r4c.Code), RESULT $(if ($r4c.Result) { $r4c.Result } else { '(none)' }), elapsed $ms4 ms$(if ($r4c.TimedOut) { ", HUNG: killed after $($r4c.TimeoutSec) s" })")
      Start-Sleep -Seconds $FaultSettleSec
      [void](Invoke-Tool $GpudiagScript (@('engine', 'info')) (Join-Path $baseDir 'gpudiag-4d.txt'))
      $n1 = -1L; $r1 = -1L; $er1 = -1L
      foreach ($l in $script:ToolOut) {
        if ($l -match '^\s*resets\s+(\d+),\s*last reason (\d+)') { $n1 = [long]$Matches[1]; $r1 = [long]$Matches[2] }
        if ($l -match '^\s*engine resets\s+(\d+)') { $er1 = [long]$Matches[1] }
      }
      $wantN = if ($n0 -ge 0) { $n0 + 1 } else { -1 }
      $okD = ($r1 -eq 1) -and ((($n0 -lt 0) -and ($n1 -ge 0)) -or ($n1 -eq $wantN))
      Record 'T4b-4d' 'gpudiag engine info (after: resets == N0+1, last reason 1)' $okD ("resets $n0 -> $n1 (want $(if ($n0 -ge 0) { $n0 + 1 } else { 'n/a: 4a not parsed' })), last reason $r0 -> $r1 (want 1)")
      # 4d：整卡计数判据不变；单引擎复位次数只记 INFO。4a 在 3g/3i 之后，所以期望是
      # "相对第 0 步的基线多 2"（4c 升级成整卡，不增这一项）。
      if ($script:ErState.Switch -eq 1) {
        # 3g/3i 里由作业超时收尾的轮次没有单引擎复位，期望按实际少算。
        $jt3 = @($script:JobTimeoutRounds | Where-Object { $_ -in @('3g', '3i') })
        $wantEr = 2 - $jt3.Count
        Record 'T4b-4d' 'gpudiag engine info: single-engine resets (INFO only with EngineReset=1; the whole-adapter count above is still the criterion)' $null ("engine resets $(if ($script:ErBase -ge 0) { "base $($script:ErBase) -> " } else { '' })$er1 (want +$wantEr from 3g/3i$(if ($jt3.Count) { '; job-timeout rounds: ' + ($jt3 -join '/') }); 4c escalates to the adapter reset and adds none; the display-round -Hang counts after this step)")
      }
      $r4e = Invoke-Kmt $KmtsmokeExe (@('-Timeout', '5000')) (Join-Path $baseDir 'kmtsmoke-4e.txt')
      Record 'T4b-4e' 'kmtsmoke normal chain after the TDR (engine recovered by RestartFromTimeout)' (($r4e.Code -eq 0) -and ($r4e.Result -eq 'PASS') -and (-not $r4e.TimedOut)) (Get-KmtNote $r4e)
    }
    Say ''; Say '=== T4b-5. counters deltas (counters-A from 2d vs counters-B now)'
    $r5 = Invoke-Kmt $KmtprobeExe (Get-ProbeArgs @('counters')) (Join-Path $baseDir 'counters-B.txt')
    Record 'T4b-5' 'kmtprobe counters (snapshot B)' (($r5.Code -eq 0) -and ($r5.Result -eq 'PASS') -and (-not $r5.TimedOut)) (Get-KmtNote $r5)
    $cB = Parse-Counters $r5.Lines
    $dAllocC = DA $cB $cA 'created'; $dAllocD = DA $cB $cA 'destroyed'; $dAllocF = DA $cB $cA 'freed'
    $dKmap = DP $cB $cA 'kobj_map'; $dKunmap = DP $cB $cA 'kobj_unmap'
    $dCtxC = DDdi $cB $cA 'CREATECONTEXT'; $dCtxD = DDdi $cB $cA 'DESTROYCONTEXT'
    $dDevC = DDdi $cB $cA 'CREATEDEVICE'; $dDevD = DDdi $cB $cA 'DESTROYDEVICE'
    $dPrcC = DDdi $cB $cA 'CREATEPROCESS'; $dPrcD = DDdi $cB $cA 'DESTROYPROCESS'
    Say ("    delta alloc_counts: created {0}, destroyed {1}, freed {2}" -f $dAllocC, $dAllocD, $dAllocF)
    Say ("    delta paging_ext:   kobj_map {0}, kobj_unmap {1}" -f $dKmap, $dKunmap)
    Say ("    delta ddi: CREATECONTEXT {0}, DESTROYCONTEXT {1}, CREATEDEVICE {2}, DESTROYDEVICE {3}, CREATEPROCESS {4}, DESTROYPROCESS {5}" -f $dCtxC, $dCtxD, $dDevC, $dDevD, $dPrcC, $dPrcD)
    $have5 = ($null -ne $cA) -and ($cB.A.Count -gt 0)
    # 判据在 Get-CounterVerdict（纯函数）。新路径上四对建删差值只记 INFO，其余照旧。
    $vd = if ($have5) { Get-CounterVerdict $script:DispPath.New ([pscustomobject]@{ AllocC = $dAllocC; AllocD = $dAllocD; AllocF = $dAllocF; Kmap = $dKmap; Kunmap = $dKunmap; CtxC = $dCtxC; CtxD = $dCtxD; DevC = $dDevC; DevD = $dDevD; PrcC = $dPrcC; PrcD = $dPrcD }) } else { $null }
    if ($have5 -and $script:DispPath.New -and $vd.Info.Count) {
      Record 'T4b-5' 'counter deltas the dwm teardown moves (INFO only: dwm composes on the GPU)' $null ($vd.Info -join '; ')
    }
    Record 'T4b-5' 'counters deltas A->B balance (alloc / kobj / ddi create-destroy)' $(if ($have5) { $vd.Bad.Count -eq 0 } else { $null }) ($(
      if (-not $have5) { 'no alloc_counts line (ABI 2 kmtprobe/driver?) or snapshot A missing' }
      elseif ($vd.Bad.Count) { 'UNBALANCED: ' + ($vd.Bad -join '; ') }
      elseif ($script:DispPath.New) { "balance holds where it must (destroyed == freed, CREATEPROCESS == DESTROYPROCESS); the four create/destroy deltas are INFO only (dwm composes on the GPU)$(if ($vd.Info.Count) { ': ' + ($vd.Info -join '; ') } else { ': they balance too' })" }
      else { 'all five deltas balance' }))
    Say ''; Say "=== T4b-V. Vulkan ICD round (PanVK; -VulkanExpect $VulkanExpect)"
    if ($NoVulkan) {
      Record 'T4b-V' 'vulkan round skipped (-NoVulkan)' $null 'no ICD package/registry/program checks'
    } elseif (-not (Test-Path -LiteralPath $VkInstScript)) {
      Record 'T4b-V' 'vulkan round skipped (no vulkan\ in the package)' $null "looked for $VkInstScript"
    } else {
      # -NoKhronos 时 V1 / V2 记 INFO skipped——第 1 步的 install-gpu 4b 已把 Khronos 值与 C:\rock5t\gpu\vulkan\ 清掉，
      # Khronos 侧没有可核的东西（Vulkan 只剩 disp INF 的 %13% 注册，S 轮的 S5~S7 判它）
      if ($NoKhronos) {
        Record 'T4b-V1' 'install-vulkan.ps1 -VerifyOnly skipped (-NoKhronos)' $null 'the Khronos path is not in use'
        Record 'T4b-V2' 'Khronos registry check skipped (-NoKhronos)' $null 'the Khronos path is not in use'
      } else {
      # V1：装后核对（第 1 步的 install-gpu 4b 已装 C:\rock5t\gpu\vulkan\；install-vulkan -VerifyOnly 核包 + 已装文件 + 注册表）
      Say "--- V1 install-vulkan.ps1 -VerifyOnly -Pkg $VkPkgDir"
      $r1 = Invoke-Kmt $PwshExe @('-NoProfile', '-File', $VkInstScript, '-VerifyOnly', '-Pkg', $VkPkgDir) (Join-Path $baseDir 'install-vulkan-V1.txt')
      $bad1 = @($r1.Lines | Where-Object { $_ -match 'MISSING|MISMATCH|problem\(' } | Select-Object -First 2)
      $note1 = "exit $($r1.Code)$(if ($bad1.Count) { '; ' + (($bad1 | ForEach-Object { (Short $_ 90) }) -join ' | ') })"
      Record 'T4b-V1' 'install-vulkan.ps1 -VerifyOnly (package + installed + registry)' (($r1.Code -eq 0) -and (-not $r1.TimedOut)) $note1
      # V2：注册表（64 位视图；run-vulkan-board.ps1 03 步同判据）
      Say "--- V2 registry (64-bit view)"
      $regLines = [Collections.Generic.List[string]]::new()
      $regOk = $false
      $rbase = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry64)
      $rk = $rbase.OpenSubKey($VkRegSub, $false)
      if ($rk) {
        try {
          foreach ($n in $rk.GetValueNames()) {
            $regLines.Add(("HKLM\{0}: '{1}' = {2} ({3})" -f $VkRegSub, $n, $rk.GetValue($n), $rk.GetValueKind($n)))
            if ($n -ieq $VkIcdJson -and $rk.GetValueKind($n) -eq [Microsoft.Win32.RegistryValueKind]::DWord -and $rk.GetValue($n) -eq 0) { $regOk = $true }
          }
        } finally { $rk.Dispose() }
      } else { $regLines.Add("HKLM\$VkRegSub does not exist") }
      [IO.File]::WriteAllLines((Join-Path $baseDir 'registry-V2.txt'), [string[]]$regLines, $Utf8)
      foreach ($l in $regLines) { Say "    | $l" }
      Record 'T4b-V2' "registry 64-bit: '$VkIcdJson' = REG_DWORD 0" $regOk "$($regLines.Count) value(s) under HKLM\$VkRegSub -> registry-V2.txt"
      }   # end -NoKhronos V1/V2 else
      if (-not (Test-Path -LiteralPath $VkminiExe) -or -not (Test-Path -LiteralPath $VkcomputeExe)) {
        Record 'T4b-V3' 'vkmini/vkcompute steps skipped (test programs missing in vulkan\)' $null "looked for $VkminiExe and $VkcomputeExe"
      } else {
        Say "--- V3 vkmini --load-icd (direct DLL load, no loader)"
        $r3 = Invoke-Kmt $VkminiExe @('--load-icd', $VkIcdDll) (Join-Path $baseDir 'vkmini-V3.txt') -ClearEnv $VkStripVars
        $loadOk3 = [bool](@($r3.Lines | Where-Object { $_ -match 'RESULT load-icd=ok' }).Count)
        $ok3 = ($r3.Code -eq 0) -and $loadOk3
        Record 'T4b-V3' "vkmini --load-icd $VkIcdDll" $ok3 "exit $($r3.Code), 'RESULT load-icd=ok' seen: $loadOk3; env stripped: $($VkStripVars.Count) VK/MESA vars"
        Say "--- V4 vkmini (through the loader)"
        $r4 = Invoke-Kmt $VkminiExe @() (Join-Path $baseDir 'vkmini-V4.txt') -ClearEnv $VkStripVars
        $res4 = @($r4.Lines | Where-Object { $_ -match '^RESULT devices=\d+ mali=\d+' } | Select-Object -Last 1)
        $mali4 = if ($res4.Count -and $res4[0] -match 'mali=(\d+)') { [int]$Matches[1] } else { 0 }
        $note4 = "exit $($r4.Code), $(if ($res4.Count) { (Short $res4[0] 90) } else { 'no RESULT devices=/mali= line' })$(if ($r4.TimedOut) { ", HUNG: killed after $($r4.TimeoutSec) s" })"
        Record 'T4b-V4' 'vkmini (loader enumeration sees Mali)' (($r4.Code -eq 0) -and ($mali4 -ge 1) -and (-not $r4.TimedOut)) $note4
        # V4w（三级判：GPU 软件键 → 回退包的 disp 键 → Khronos，不按包判）。
        Say "--- V4w vkmini (VK_LOADER_DEBUG=driver; mcdm variant)"
        $r4w = Invoke-Kmt $VkminiExe @() (Join-Path $baseDir 'vkmini-V4w.txt') -ClearEnv $VkStripVars -SetEnv @{ VK_LOADER_DEBUG = 'driver' }
        $s4w = Get-VkLoaderStats $r4w
        $icd4w = Get-IcdKeyMode (Test-GpuVkKey) (Test-DispVkKey)
        if ($icd4w -ne 'none') {
          # 有注册（gpu = 新包；disp = 回退包，按 disp 键判并写明）。MCDM 不在 D3DKMT 缺省枚举 → 回退包下
          # loader PnP 回退读 disp 的键；新包下 wddm 适配器键带值，GPU 显示都按 GPU 键判
          $khr4wNow = Test-KhronosIcd
          $ok4w = ($r4w.Code -eq 0) -and ($s4w.DsManifest -ge 1) -and ($s4w.DsSearch -ge 1) -and ($s4w.Mali -eq 1) -and (-not $r4w.TimedOut) -and ((-not $khr4wNow) -or ($s4w.Dup -ge 1))
          Record 'T4b-V4w' "$(if ($icd4w -eq 'gpu') { 'vkmini with VK_LOADER_DEBUG=driver under mcdm (gpu INF %13% key: ICD from DriverStore)' } else { 'vkmini with VK_LOADER_DEBUG=driver under mcdm (legacy package: values still on the disp key via the PnP fallback, judged by it - ICD from DriverStore)' })" $ok4w ("exit $($r4w.Code), ds-manifest $($s4w.DsManifest) (gpu.inf_ $($s4w.DsGpu) / disp.inf_ $($s4w.DsDisp)), ds-search $($s4w.DsSearch), mali $($s4w.Mali) (want 1), dup $($s4w.Dup) (Khronos present: $khr4wNow$(if ($khr4wNow) { ', want >= 1' } else { '' })); INFO: PnP-registry $($s4w.Pnp), opening-device [$($s4w.Open)], no-VulkanDriverName $($s4w.NoVd)$(if ($r4w.TimedOut) { ", HUNG: killed after $($r4w.TimeoutSec) s" })")
        } else {
          # 两把键都没有（回退包 + Khronos 拆掉的等价形状）：Khronos 是唯一来源；dup 只进 note（两种包不判 dup）
          $ok4w = ($r4w.Code -eq 0) -and ($s4w.Khr -ge 1) -and ($s4w.Mali -ge 1) -and (-not $r4w.TimedOut)
          Record 'T4b-V4w' 'vkmini with VK_LOADER_DEBUG=driver under mcdm (no VulkanDriverName on the gpu or disp key: the Khronos key is the source)' $ok4w ("exit $($r4w.Code), Khronos $($s4w.Khr), mali $($s4w.Mali) (want >= 1), dup $($s4w.Dup) (INFO only: 0 with the current INFs, >= 1 with a legacy render INF)$(if ($r4w.TimedOut) { ", HUNG: killed after $($r4w.TimeoutSec) s" })")
        }
        Say "--- V5 vkmini (PANVK_DEBUG=startup)"
        $r5 = Invoke-Kmt $VkminiExe @() (Join-Path $baseDir 'vkmini-V5.txt') -ClearEnv $VkStripVars -SetEnv @{ PANVK_DEBUG = 'startup' }
        $note5 = "exit $($r5.Code)$(if ($r5.TimedOut) { ", HUNG: killed after $($r5.TimeoutSec) s" })"
        Record 'T4b-V5' 'vkmini with PANVK_DEBUG=startup (PanVK instance + compatible device)' (($r5.Code -eq 0) -and (-not $r5.TimedOut)) $note5
        # V6：vkcompute 判据按 -VulkanExpect 三档（与去 Khronos 子步 S7 共用 Invoke-VkcomputeRound）
        Invoke-VkcomputeRound 'T4b-V6' (Join-Path $baseDir 'vkcompute-V6.txt') 'V6'
        # V7：vkgfx 图形冒烟。缺它是常态 → INFO skipped；只有 -VulkanExpect gfx 档判 PASS/FAIL（与 S7 共用）
        if (-not (Test-Path -LiteralPath $VkgfxExe)) {
          Record 'T4b-V7' 'vkgfx skipped (no vkgfx.exe in vulkan\)' $null "looked for $VkgfxExe"
        } else {
          Invoke-VkgfxRound 'T4b-V7' (Join-Path $baseDir 'vkgfx-V7.txt') 'V7'
        }
      }
      # V8：wgltri GL 冒烟（zink over PanVK，app-local opengl32.dll/libgallium_wgl.dll 与 exe 同目录）。
      # 缺 wgltri.exe → INFO skipped；只有 -GlExpect pass 档判 PASS/FAIL（exit 0 且 RESULT 行 fail=0 且 renderer 含
      # zink），none 档只存档记 INFO。环境清理与 V7 同款（$VkStripVars 照抄）。
      Say "--- V8 wgltri -t 20000 (-GlExpect $GlExpect)"
      if (-not (Test-Path -LiteralPath $WgltriExe)) {
        Record 'T4b-V8' 'wgltri skipped (no wgltri.exe in vulkan\)' $null "looked for $WgltriExe"
      } else {
        $r8 = Invoke-Kmt $WgltriExe @('-t', '20000') (Join-Path $baseDir 'wgltri-V8.txt') -ClearEnv $VkStripVars
        $res8 = @($r8.Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
        $rend8 = ''
        if ($res8.Count -and $res8[0] -match 'renderer="([^"]*)"') { $rend8 = $Matches[1] }
        $note8 = "exit $($r8.Code), last RESULT: $(if ($res8.Count) { (Short $res8[0] 110) } else { '(none)' })$(if ($r8.TimedOut) { ", HUNG: killed after $($r8.TimeoutSec) s" })"
        if ($GlExpect -eq 'pass') {
          $ok8 = ($r8.Code -eq 0) -and [bool](@($r8.Lines | Where-Object { $_ -match '^RESULT .*fail=0' }).Count) -and ($rend8 -match 'zink') -and (-not $r8.TimedOut)
          Record 'T4b-V8' 'wgltri -t 20000 (want: exit 0 + RESULT fail=0 + renderer contains zink)' $ok8 $note8
        } else {
          Record 'T4b-V8' 'wgltri -t 20000 (INFO only: judged only under -GlExpect pass)' $null $note8
        }
      }
    }
    Say ''; Say '=== CL. OpenCL round (CMP-REG-ICD / CMP-CTS-PROBE / CMP-REG-ARCH)'
    # 一轮 OpenCL，跑在 Vulkan 轮之后：判注册值、系统自带的加载器、三个架构的探针。
    # 本轮的进程退出拆除会在内核日志里留 W sched: … FATAL_FAULT 与预留项驱逐钩子（evict hook）的 W 行两类，两者都在
    # 第 6 步的 W 白名单里，第 6 步的判据不因此变化。
    if ($NoOpenCl) {
      Record 'CMP-REG-ICD' 'opencl round skipped (-NoOpenCl)' $null 'no registration / loader / probe checks'
    } elseif (-not (Test-Path -LiteralPath $ClArmProbe)) {
      Record 'CMP-REG-ICD' 'opencl round skipped (no opencl\ in the package)' $null "looked for $ClArmProbe"
    } else {
      # ---- CMP-REG-ICD：GPU 适配器软件键的两个注册值 + 系统自带的加载器 ----
      Say '--- CMP-REG-ICD gpu software key (OpenCLDriverName / OpenCLDriverNameWow) + the system loader'
      $clLines = [Collections.Generic.List[string]]::new()
      $clBad = @()
      # 只计算变体（mcdm）的软件键本来就没有这两个值：rk3588gpu-mcdm.inf 不写它们，OpenCL 由 install-gpu 的
      # Khronos 全局键注册（T8）。与 S5/S6/S7 对 Vulkan 的同类情形一样，注册值这一项只记 INFO 并写原因。
      $clComputeOnly = ($VariantInfo[$Variant].Class -ne 'Display')
      $clRegInfo = @()
      $clDk = Get-GpuDriverKeyPath
      $clSw = $null
      $clIcd = ''
      if ($clDk) { $clSw = Get-Item -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$clDk" -ErrorAction SilentlyContinue }
      $clLines.Add("gpu software key: $(if ($clDk) { $clDk } else { '(unreadable: no DEVPKEY_Device_Driver data)' })")
      foreach ($vn in $ClRegValues) {
        $kind = $null
        $data = @()
        if ($clSw -and ($clSw.GetValueNames() -contains $vn)) {
          $kind = $clSw.GetValueKind($vn)
          $data = @($clSw.GetValue($vn) | Where-Object { "$_" })
          $clLines.Add(('{0} = {1} ({2})' -f $vn, ($data -join ' | '), $kind))
        } else { $clLines.Add("$vn absent") }
        $missing = @(foreach ($p in $data) { if (-not (Test-Path -LiteralPath "$p")) { "$p" } })
        $clProb = Get-OpenClRegProblem $vn $kind $data $missing
        if ($clProb) { if ($clComputeOnly) { $clRegInfo += $clProb } else { $clBad += $clProb } }
        if ($vn -eq 'OpenCLDriverName' -and $data.Count) { $clIcd = "$($data[0])" }
      }
      # 系统自带的加载器只核在不在，版本与大小记下来：驱动包不带加载器，INF 也不往这两个目录复制文件。
      foreach ($ld in @(@{ Dir = 'System32'; Path = $ClSysLoader }, @{ Dir = 'SysWOW64'; Path = $ClWowLoader })) {
        if (Test-Path -LiteralPath $ld.Path) {
          $li = Get-Item -LiteralPath $ld.Path
          $clLines.Add(('{0}\OpenCL.dll present, file version {1}, product version {2}, {3} bytes' -f $ld.Dir, $li.VersionInfo.FileVersion, $li.VersionInfo.ProductVersion, $li.Length))
        } else {
          $clLines.Add("$($ld.Dir)\OpenCL.dll absent ($($ld.Path))")
          $clBad += "$($ld.Dir)\OpenCL.dll: the system loader is missing ($($ld.Path))"
        }
      }
      [IO.File]::WriteAllLines((Join-Path $baseDir 'opencl-reg.txt'), [string[]]$clLines, $Utf8)
      foreach ($l in $clLines) { Say "    | $l" }
      $clLabel = if ($clComputeOnly) {
        'gpu software key: no OpenCLDriverName / OpenCLDriverNameWow (the compute-only variant registers the Khronos global keys instead)'
      } else {
        'gpu software key: OpenCLDriverName + OpenCLDriverNameWow (REG_MULTI_SZ, both files exist under %13%)'
      }
      $clLabel += '; System32 / SysWOW64 OpenCL.dll present (the system loader, versions recorded)'
      $clOk = if ($clBad.Count) { $false } elseif ($clRegInfo.Count) { $null } else { $true }
      $clNote = if ($clBad.Count) { $clBad -join '; ' }
        elseif ($clRegInfo.Count) { "$($clRegInfo -join '; ') (variant ${Variant}: rk3588gpu-mcdm.inf writes neither value, OpenCL comes from the Khronos global key that install-gpu writes)" }
        else { 'both values present, both loaders present' }
      Record 'CMP-REG-ICD' $clLabel $clOk ($clNote + ' -> opencl-reg.txt')
      $clStrip = @(Get-OpenClStripEnv)
      # ---- CMP-CTS-PROBE：直连驱动包装进 %13% 的 RusticlOpenCL.dll（垫片）----
      if (-not $clIcd) {
        Record 'CMP-CTS-PROBE' 'clprobe-arm64 -icd skipped (no OpenCLDriverName path to load)' $null 'the gpu software key has no usable OpenCLDriverName value'
      } else {
        Say "--- CMP-CTS-PROBE clprobe-arm64 -icd $clIcd"
        $rIcd = Invoke-Kmt $ClArmProbe @('-icd', $clIcd) (Join-Path $baseDir 'clprobe-arm64-icd.txt') -ClearEnv $clStrip
        $vIcd = Get-OpenClVerdict $rIcd.Stdout 'icd'
        Record 'CMP-CTS-PROBE' 'clprobe-arm64 -icd <the RusticlOpenCL.dll named by OpenCLDriverName> (want: RESULT ... fail=0)' ($vIcd.Ok -and (-not $rIcd.TimedOut)) ("$($vIcd.Note); exit $($rIcd.Code); env stripped: $($clStrip.Count) var(s)$(if ($rIcd.TimedOut) { ", HUNG: killed after $($rIcd.TimeoutSec) s" }) -> clprobe-arm64-icd.txt")
      }
      # ---- CMP-REG-ICD：原生 ARM64 进程走系统加载器，只看到一个 rusticl 平台 ----
      Say '--- CMP-REG-ICD clprobe-arm64 -loader (through the system loader)'
      $rLa = Invoke-Kmt $ClArmProbe @('-loader') (Join-Path $baseDir 'clprobe-arm64-loader.txt') -ClearEnv $clStrip
      $vLa = Get-OpenClVerdict $rLa.Stdout 'loader'
      Record 'CMP-REG-ICD' 'clprobe-arm64 -loader (want: fail=0 + exactly one platform, rusticl)' ($vLa.Ok -and (-not $rLa.TimedOut)) ("$($vLa.Note); exit $($rLa.Code); env stripped: $($clStrip.Count) var(s)$(if ($rLa.TimedOut) { ", HUNG: killed after $($rLa.TimeoutSec) s" }) -> clprobe-arm64-loader.txt")
      # ---- CMP-REG-ARCH：x64 模拟与 32 位进程各装自己那份实体，模块行写出实体名 ----
      foreach ($m in @(
        @{ Arch = 'x64'; Probe = $ClX64Probe; Want = 'RusticlOpenCL_x64.dll'; Save = 'clprobe-x64-loader.txt' },
        @{ Arch = 'x86'; Probe = $ClX86Probe; Want = 'RusticlOpenCL_x86.dll'; Save = 'clprobe-x86-loader.txt' })) {
        if (-not (Test-Path -LiteralPath $m.Probe)) {
          Record 'CMP-REG-ARCH' "clprobe-$($m.Arch) -loader skipped (no $(Split-Path -Leaf $m.Probe) in opencl\)" $null "looked for $($m.Probe)"
          continue
        }
        Say "--- CMP-REG-ARCH clprobe-$($m.Arch) -loader"
        $rAr = Invoke-Kmt $m.Probe @('-loader') (Join-Path $baseDir $m.Save) -ClearEnv $clStrip
        $vAr = Get-OpenClVerdict $rAr.Stdout 'module' 'rusticl' $m.Want
        Record 'CMP-REG-ARCH' "clprobe-$($m.Arch) -loader (want: fail=0 + a module line with $($m.Want))" ($vAr.Ok -and (-not $rAr.TimedOut)) ("$($vAr.Note); exit $($rAr.Code); env stripped: $($clStrip.Count) var(s)$(if ($rAr.TimedOut) { ", HUNG: killed after $($rAr.TimeoutSec) s" }) -> $($m.Save)")
      }
    }
    $script:HwSchRan = $false
    if ($HwSch) {
      Say ''; Say '=== T4b-H. hardware scheduling (caps -> two hardware queues -> stop-device DDI counts)'
      $rHc = Invoke-Kmt $KmtprobeExe (Get-ProbeArgs @('wddm27caps')) (Join-Path $baseDir 'kmtprobe-hwsch-caps.txt')
      $hc = Get-HwSchCapsVerdict $rHc.Lines $rHc.Code $rHc.TimedOut
      Record 'T4b-H1' 'kmtprobe wddm27caps reads HwSchSupported / HwSchEnabled / HwSchEnabledByDefault' $hc.Ok ("$($hc.Note) -> kmtprobe-hwsch-caps.txt")
      $rHs = Invoke-Kmt $KmtsmokeExe @('-hwqueue') (Join-Path $baseDir 'kmtsmoke-hwqueue.txt')
      $hs = Get-HwSchSmokeVerdict $rHs.Lines $rHs.Code $rHs.TimedOut
      $script:HwSchRan = [bool]$hs.Ran
      Record 'T4b-H2' 'kmtsmoke -hwqueue (OS-disabled hardware scheduling = INFO skipped)' $hs.Ok ("$($hs.Note) -> kmtsmoke-hwqueue.txt")
    }
    Say ''; Say '=== T4b-6. restart-device (force the driver log to file) + kernel log window'
    $rcm = Invoke-Native 'pnputil.exe' (@('/restart-device', $InstanceId))
    $stR = Wait-DevOk 60
    Record 'T4b-6' 'restart-device (its StopDevice flushes the in-memory log ring)' (($rcm -eq 0) -and ($stR.Status -eq 'OK')) ("pnputil exit $rcm; $(Format-DevState $stR)")
    $stAfter = Save-State (Join-Path $baseDir 'state-after.txt')
    Say "    state-after: $(Format-DevState $stAfter)"
    $lg = Get-LogWindow $logOff $LogWaitSec
    [IO.File]::WriteAllLines((Join-Path $baseDir 'kernel-log-window.txt'), [string[]]$lg.Lines, $Utf8)
    if ($lg.Note) { Say "    ! $($lg.Note)" }
    $keys = @($lg.Lines | Where-Object { $_ -match $ReKeys })
    [IO.File]::WriteAllLines((Join-Path $baseDir 'kernel-log-keys.txt'), [string[]]$keys, $Utf8)
    foreach ($l in ($keys | Select-Object -First 200)) { Say "    > $l" }
    $how = switch ($lg.End) {
      'stop'  { 'up to the stop-device counter block of this restart-device' }
      'flush' { 'up to the driver''s next log write ({0:N1} s wait)' -f $lg.Waited }
      default { 'INCOMPLETE ({0:N1} s wait)' -f $lg.Waited }
    }
    Record 'T4b-6' 'kernel log window captured (Get-LogJudge runs on the full window below)' $null ("{0} lines since offset {1} ({2}) -> kernel-log-window.txt / kernel-log-keys.txt" -f $lg.Lines.Count, $logOff, $how)
    if ($HwSch) {
      $hl = Get-HwSchLogVerdict $lg.Lines $lg.Complete $script:HwSchRan
      Record 'T4b-H3' 'stop-device DDI counts prove hardware queues and submissions (both > 0)' $hl.Ok "$($hl.Note) -> kernel-log-window.txt"
    }
    # 判据按 EngineReset 开关选；开关认不出（-1）按关判；与日志启动行不一致时 3m 会记 FAIL。
    $erSw = if ($script:ErState.Switch -lt 0) { 0 } else { $script:ErState.Switch }
    $judge = Get-LogJudge $lg.Lines (-not $SkipFaultInject) $lg.Complete $script:DispPath.New $erSw ($script:JobTimeoutRounds -join ',')
    foreach ($j in $judge.Checks) { Record 'T4b-6' $j.Name $j.Ok $j.Note }
    foreach ($e in $judge.EOutside) { Say "    E! $e" }
    foreach ($w in ($judge.WOutside | Select-Object -First 10)) { Say "    W? $w" }
    if ($judge.WOutside.Count -gt 10) { Say "    W? … (+$($judge.WOutside.Count - 10) more outside-whitelist W line(s), not judged)" }
    $r6a = Invoke-Kmt $KmtsmokeExe (@('-Timeout', '5000')) (Join-Path $baseDir 'kmtsmoke-6-alive.txt')
    Record 'T4b-6' 'alive after restart-device: kmtsmoke normal chain' (($r6a.Code -eq 0) -and ($r6a.Result -eq 'PASS') -and (-not $r6a.TimedOut)) (Get-KmtNote $r6a)
    # 接口级别与特性读数。级别由纯函数判；两条 kmtprobe 只读、各存一份档。
    # 判据按任务单：日志级别 == -ExpectWddm（缺省 3.0）；两条工具退出码 0 且末行 RESULT 不是 FAIL。
    # 第 6 步的窗口停在 stop 计数块，loaded / start device: 在块后（设备重启之后才写），所以另取一段：
    # 同一个起点，Nth = 2 不会停在第一块 （开发板实测：两行都不在第 6 步的窗口里）。
    Say ''; Say "=== T4b-W. WDDM level (want $ExpectWddm) + kmtprobe wddmcaps / features"
    $lgw = Get-LogWindow $logOff $LogWaitSec 2
    [IO.File]::WriteAllLines((Join-Path $baseDir 'kernel-log-window-after-restart.txt'), [string[]]$lgw.Lines, $Utf8)
    if ($lgw.Note) { Say "    ! $($lgw.Note)" }
    $wv = Get-WddmLevelVerdict $lgw.Lines $ExpectWddm 'the post-restart segment' $LogWaitSec
    Record 'T4b-W' "kernel log reports WDDM $ExpectWddm (the loaded line and the start-device line)" $wv.Ok $wv.Note
    Say '--- kmtprobe wddmcaps (2.7 / 2.9 / 3.0 / 3.1 capability structures)'
    $rWc = Invoke-Kmt $KmtprobeExe (Get-ProbeArgs @('wddmcaps')) (Join-Path $baseDir 'kmtprobe-wddmcaps.txt')
    Record 'T4b-W' 'kmtprobe wddmcaps (every bit of the 2.7 / 2.9 / 3.0 / 3.1 caps)' ((-not $rWc.TimedOut) -and ($rWc.Code -eq 0) -and ($rWc.Result -ne 'FAIL')) ("$(Get-KmtNote $rWc) -> kmtprobe-wddmcaps.txt")
    Say '--- kmtprobe features (D3DKMTIsFeatureEnabled; driver features 0-5 and 31-37)'
    $rWf = Invoke-Kmt $KmtprobeExe (Get-ProbeArgs @('features')) (Join-Path $baseDir 'kmtprobe-features.txt')
    Record 'T4b-W' 'kmtprobe features (version / enabled / known / drv / cfg of driver features 0-5 and 31-37)' ((-not $rWf.TimedOut) -and ($rWf.Code -eq 0) -and ($rWf.Result -ne 'FAIL')) ("$(Get-KmtNote $rWf) -> kmtprobe-features.txt")
    # 旁观者轮。放在日志窗口取完之后：它自己会挂死一次并触发一次超时恢复，若落在窗口里，
    # 开关关时 reason 8 会多一条、开关开时单引擎复位会多一次，第 6 步的判据就会变。K 个子进程各用自己的设备，
    # 挂死前后各提交一次；开关开时全体应保住设备，开关关时全体 DEVICE_REMOVED（工具此时按设计退出 1，判据不看退出码）。
    # 开关与启动行不一致也在这里记 FAIL。
    Say ''; Say '=== T4b-3m. kmtsmoke -Hang -Bystanders 3 (after the T4b-6 window; verdict picked by the EngineReset switch)'
    $sa3m = @('-Timeout', '10000', '-Hang', '-Bystanders', '3')
    Say ("--- kmtsmoke {0}" -f ($sa3m -join ' '))
    $r3m = Invoke-Kmt $KmtsmokeExe $sa3m (Join-Path $baseDir 'kmtsmoke-3m.txt')
    $bv = Get-BystanderVerdict $erSw $r3m.Lines
    $ok3m = if ($bv) { $bv.Ok -and (-not $script:ErState.Mismatch) } elseif ($script:ErState.Mismatch) { $false } else { $null }
    $note3m = "exit $($r3m.Code)$(if ($r3m.TimedOut) { ", HUNG: killed after $($r3m.TimeoutSec) s" }); $($script:ErState.Note); $(if ($script:ErState.Switch -lt 0) { 'switch unknown: judged as off; ' })$(if ($bv) { $bv.Note } else { 'no SMOKE-43 summary line (kmtsmoke too old to print it?): not judged' })"
    Record 'T4b-3m' 'kmtsmoke -Hang -Bystanders 3 (bystander round; verdict picked by the EngineReset switch)' $ok3m $note3m
    Start-Sleep -Seconds 3
    Say ''; Say '=== T4b-S. display-device / ICD round (S2, S4..S7 + V9; runs after 6, no disp package needed)'
    if ($NoDisp) {
      Record 'T4b-S' 'display-device round skipped (-NoDisp)' $null 'no device state / enum / ICD / V9 checks'
    } else {
      # S2：新 ACPI 表没有 HDMI 显示设备 → PASS；旧表有它且已停用（问题码 22，或 32 且 rk3588disp
      # Start = 4）→ PASS；有且启用 → FAIL。设备不存在不是错误。停用状态按 ConfigManagerErrorCode 读。
      $dDev = Get-PnpDevice -InstanceId $DispInstanceId -ErrorAction SilentlyContinue
      $dOn = [bool]($dDev -and $dDev.Present)
      $dCode = if ($dOn) { ConvertTo-ProblemCode $dDev.ConfigManagerErrorCode } else { $null }
      $dSvc = Get-DispServiceStart
      $vS2 = Get-HdmiDisplayVerdict $dOn "$(if ($dOn) { $dDev.Class } else { '' })" "$(if ($dOn) { $dDev.Status } else { '' })" $dCode "$(if ($null -ne $dSvc) { $dSvc } else { '' })"
      Record 'T4b-S2' "HDMI display device $DispInstanceId absent (new ACPI table) or disabled (problem 22, or 32 with rk3588disp Start 4)" $vS2.Ok $vS2.Note
      # S4：kmtprobe enum -All 存档；display=1 适配器出不出现只进 note（S5-3b 放行 StartDevice 之后才判）
      $rS4 = Invoke-Kmt $KmtprobeExe @('enum', '-All') (Join-Path $baseDir 'kmtprobe-S4.txt')
      $dispAd = @($rS4.Lines | Where-Object { $_ -match '\bdisplay=1\b' }).Count
      # display=1 也数到 BasicDisplay；f017460 起 kmtprobe enum 对每个 display-only RK3588 适配器（rk3588disp）
      # 另打一行 "adapter=<n> ours_display=1 note=display-only …"，按它数才是"disp 适配器在不在 dxgkrnl 里"
      $oursDispAd = @($rS4.Lines | Where-Object { $_ -match '\badapter=\d+ ours_display=1\b' }).Count
      Record 'T4b-S4' 'kmtprobe enum -All (archived; display=1 / ours_display=1 adapter counts are notes)' $null ("$(Get-KmtNote $rS4); adapter lines with display=1: $dispAd, ours_display=1 adapters: $oursDispAd -> kmtprobe-S4.txt")
      # S5（三级判）：带着 ICD 注册的软件键上核四个值 + DriverStore 三件在位。GPU 适配器键优先
      # （四个值在这把键上，GPU 显示都判它）；回退包（值还在 disp 键上）按 disp 键判并在结果行写明，不判失败。
      # 两把键都没有时按 GPU 设备类分：只计算变体的键本来就不写值（rk3588gpu-mcdm.inf），记 INFO；Display 类缺值是
      # 注册丢了，判失败。出处行写查的是哪把键、缺哪个值。
      $s5lines = [Collections.Generic.List[string]]::new()
      $s5bad = @()
      $gpuDkS = Get-GpuDriverKeyPath
      $dispDkS = Get-DispDriverKeyPath
      $icdS5 = Get-IcdKeyMode (Test-GpuVkKey) (Test-DispVkKey)
      $dkS = if ($icdS5 -eq 'gpu') { $gpuDkS } elseif ($icdS5 -eq 'disp') { $dispDkS } else { '' }
      $swS = $null
      if ($dkS) { $swS = Get-Item -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$dkS" -ErrorAction SilentlyContinue }
      $infTagS = if ($icdS5 -eq 'disp') { 'rk3588disp.inf_' } else { 'rk3588gpu.inf_' }
      if ($icdS5 -eq 'none') { $s5lines.Add("gpu software key: $gpuDkS"); $s5lines.Add("disp software key: $dispDkS") }
      else { $s5lines.Add("$(if ($icdS5 -eq 'disp') { 'disp software key (legacy package, judged by it)' } else { 'gpu software key' }): $dkS") }
      $vkVal = @(); $glVal = ''; $glVer = $null; $glFlags = $null
      if ($swS) {
        foreach ($vn in 'VulkanDriverName', 'OpenGLDriverName', 'OpenGLVersion', 'OpenGLFlags') {
          if ($swS.GetValueNames() -contains $vn) {
            $vl = $swS.GetValue($vn)
            $s5lines.Add(('{0} = {1} ({2})' -f $vn, $(if ($vl -is [array]) { $vl -join ' | ' } else { "$vl" }), $swS.GetValueKind($vn)))
          } else { $s5lines.Add("$vn absent"); $s5bad += "$vn absent" }
        }
        $vkVal = @(if ($swS.GetValueNames() -contains 'VulkanDriverName') { @($swS.GetValue('VulkanDriverName') | Where-Object { $_ }) } else { @() })
        if ($swS.GetValueNames() -contains 'OpenGLDriverName') { $glVal = "$($swS.GetValue('OpenGLDriverName'))" }
        if ($swS.GetValueNames() -contains 'OpenGLVersion') { $glVer = $swS.GetValue('OpenGLVersion') }
        if ($swS.GetValueNames() -contains 'OpenGLFlags') { $glFlags = $swS.GetValue('OpenGLFlags') }
      } elseif ($icdS5 -ne 'none') { $s5bad += "$(if ($icdS5 -eq 'disp') { 'disp' } else { 'gpu' }) software key not readable" }
      if (-not $vkVal.Count) { if ($icdS5 -ne 'none') { $s5bad += 'VulkanDriverName empty' } }
      foreach ($vp in $vkVal) {
        if ($vp -notlike "*DriverStore\FileRepository\${infTagS}*\panfrost_icd.aarch64.json") { $s5bad += "VulkanDriverName path mismatch: $vp" }
        elseif (-not (Test-Path -LiteralPath $vp)) { $s5bad += "JSON missing: $vp" }
        else {
          # 三件同目录核对——vulkan_panfrost.dll 由 JSON 的 library_path 装载，libgallium_wgl.dll 由 OpenGLDriverName 装
          $icdDirS = Split-Path $vp -Parent
          foreach ($sib in 'vulkan_panfrost.dll', 'libgallium_wgl.dll') {
            if (-not (Test-Path -LiteralPath (Join-Path $icdDirS $sib))) { $s5bad += "missing beside the JSON: $sib" }
          }
        }
      }
      if ($glVal -notlike "*DriverStore\FileRepository\${infTagS}*\libgallium_wgl.dll") { if ($icdS5 -ne 'none') { $s5bad += "OpenGLDriverName path mismatch: '$glVal'" } }
      elseif (-not (Test-Path -LiteralPath $glVal)) { $s5bad += "GL dll missing: $glVal" }
      if ("$glVer" -ne '2') { if ($icdS5 -ne 'none') { $s5bad += "OpenGLVersion $glVer, want 2" } }
      if ("$glFlags" -ne '1') { if ($icdS5 -ne 'none') { $s5bad += "OpenGLFlags $glFlags, want 1" } }
      $s5ev = if ($icdS5 -eq 'disp') { 'disp-key-S5.txt' } else { 'gpu-key-S5.txt' }
      if ($icdS5 -eq 'none') {
        # 两把键都没有：只计算变体（ComputeAccelerator）按设计不注册（rk3588gpu-mcdm.inf 的软件键段没有这四行）；
        # Display 类适配器缺值 = 注册丢了
        $gdDev = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
        $gdClass = if ($gdDev) { "$($gdDev.Class)" } else { '' }
        $s5lines.Add("no ICD registration on the gpu or disp software key (gpu device class: $(if ($gdClass) { $gdClass } else { 'unreadable' }))")
        [IO.File]::WriteAllLines((Join-Path $baseDir $s5ev), [string[]]$s5lines, $Utf8)
        if ($gdClass -eq 'ComputeAccelerator') {
          Record 'T4b-S5' 'no ICD registration on the gpu or disp software key (INFO: the compute-only variant does not register, rk3588gpu-mcdm.inf)' $null ("gpu device class ComputeAccelerator, both keys without VulkanDriverName -> $s5ev")
        } else {
          Record 'T4b-S5' 'no ICD registration on the gpu or disp software key (FAIL: the Display-class adapter must carry the four values)' $false ("gpu device class '$(if ($gdClass) { $gdClass } else { 'unreadable' })', both keys without VulkanDriverName -> $s5ev")
        }
      } else {
        [IO.File]::WriteAllLines((Join-Path $baseDir $s5ev), [string[]]$s5lines, $Utf8)
        Record 'T4b-S5' "$(if ($icdS5 -eq 'gpu') { 'gpu software key: the four ICD values + DriverStore trio exist + paths under rk3588gpu.inf_' } else { 'disp software key: legacy package, values still there - four ICD values + trio + paths under rk3588disp.inf_' })" ($s5bad.Count -eq 0) ($(if ($s5bad.Count) { $s5bad -join '; ' } else { 'all four values present, three files exist' }) + " -> $s5ev")
      }
      # S6（三级判同 V4w）：vkmini（VK_LOADER_DEBUG=driver）确认 ICD 来自 DriverStore；
      # 两把键都没有（只计算变体）时 Khronos 是唯一来源，改按 Khronos 判
      if (-not (Test-Path -LiteralPath $VkminiExe)) {
        Record 'T4b-S6' 'vkmini loader-source check skipped (vkmini.exe missing in vulkan\)' $null "looked for $VkminiExe"
      } else {
        Say '--- S6 vkmini (VK_LOADER_DEBUG=driver; the ICD registration on the INF %13% key)'
        $rS6 = Invoke-Kmt $VkminiExe @() (Join-Path $baseDir 'vkmini-S6.txt') -ClearEnv $VkStripVars -SetEnv @{ VK_LOADER_DEBUG = 'driver' }
        $sS6 = Get-VkLoaderStats $rS6
        $icdS6 = Get-IcdKeyMode (Test-GpuVkKey) (Test-DispVkKey)
        if ($icdS6 -eq 'none') {
          $okS6 = ($rS6.Code -eq 0) -and ($sS6.Khr -ge 1) -and ($sS6.Mali -ge 1) -and (-not $rS6.TimedOut)
          Record 'T4b-S6' 'vkmini with VK_LOADER_DEBUG=driver (no VulkanDriverName on the gpu or disp key: the Khronos key is the source)' $okS6 ("exit $($rS6.Code), Khronos $($sS6.Khr), mali $($sS6.Mali) (want >= 1), dup $($sS6.Dup) (INFO only)$(if ($rS6.TimedOut) { ", HUNG: killed after $($rS6.TimeoutSec) s" })")
        } else {
          $khrS6 = Test-KhronosIcd
          $okS6 = ($rS6.Code -eq 0) -and ($sS6.DsManifest -ge 1) -and ($sS6.DsSearch -ge 1) -and ($sS6.Mali -eq 1) -and (-not $rS6.TimedOut) -and ((-not $khrS6) -or ($sS6.Dup -ge 1))
          Record 'T4b-S6' "vkmini with VK_LOADER_DEBUG=driver: the ICD comes from DriverStore ($(if ($icdS6 -eq 'gpu') { 'rk3588gpu.inf_' } else { 'rk3588disp.inf_, legacy package judged by the disp key' }))" $okS6 ("exit $($rS6.Code), ds-manifest $($sS6.DsManifest) (gpu.inf_ $($sS6.DsGpu) / disp.inf_ $($sS6.DsDisp)), ds-search $($sS6.DsSearch), mali $($sS6.Mali) (want 1), dup $($sS6.Dup) (Khronos present: $khrS6); INFO: PnP-registry $($sS6.Pnp), opening-device [$($sS6.Open)], no-VulkanDriverName $($sS6.NoVd)$(if ($rS6.TimedOut) { ", HUNG: killed after $($rS6.TimeoutSec) s" })")
        }
      }
      # S7：去 Khronos 验证——install-vulkan -Uninstall → vkmini / vkcompute / vkgfx（判据同 V6/V7）
      # → 缺省跑完重装恢复；带 -NoKhronos 时不恢复
      $khrBefore = Test-KhronosIcd
      $vkUnInst = Join-Path $GpuRoot 'vulkan\install-vulkan.ps1'
      if (-not $khrBefore) {
        Record 'T4b-S7' 'Khronos removal: not registered (nothing to uninstall; a -NoKhronos install leaves it this way)' $null 'Khronos value absent - Vulkan runs on the INF %13% registration (gpu software key) only'
      } elseif (-not (Test-Path -LiteralPath $vkUnInst)) {
        Record 'T4b-S7' 'Khronos removal skipped (no install-vulkan.ps1 on the board)' $null "looked for $vkUnInst"
      } else {
        Say '--- S7 install-vulkan -Uninstall (Khronos off; the INF %13% registration stays)'
        $rU7 = Invoke-Kmt $PwshExe @('-NoProfile', '-File', $vkUnInst, '-Uninstall') (Join-Path $baseDir 'install-vulkan-S7-uninstall.txt')
        Record 'T4b-S7' 'install-vulkan -Uninstall (remove the Khronos value + C:\rock5t\gpu\vulkan\)' (($rU7.Code -eq 0) -and (-not $rU7.TimedOut)) "exit $($rU7.Code)$(if ($rU7.TimedOut) { ', HUNG: killed after ' + $rU7.TimeoutSec + ' s' })"
      }
      if (-not (Test-Path -LiteralPath $VkminiExe)) {
        Record 'T4b-S7' 'vkmini without the Khronos key skipped (vkmini.exe missing)' $null "looked for $VkminiExe"
      } else {
        Say '--- S7 vkmini (no Khronos: the INF %13% registration is the only ICD source)'
        $r7m = Invoke-Kmt $VkminiExe @() (Join-Path $baseDir 'vkmini-S7.txt') -ClearEnv $VkStripVars -SetEnv @{ VK_LOADER_DEBUG = 'driver' }
        $s7m = Get-VkLoaderStats $r7m
        $icdS7 = Get-IcdKeyMode (Test-GpuVkKey) (Test-DispVkKey)
        if ($icdS7 -eq 'none') {
          # 两把键都没有（只计算变体）：Khronos 拆掉后 loader 没有任何 ICD 来源，空结果是设计内的形状，只存档不判
          Record 'T4b-S7' 'vkmini without the Khronos key (INFO: no ICD registration on the gpu or disp key, the loader has no source left)' $null ("exit $($r7m.Code), mali $($s7m.Mali) (archived, not judged: the compute-only variant registers nothing, so an empty enumeration is the expected shape)$(if ($r7m.TimedOut) { ", HUNG: killed after $($r7m.TimeoutSec) s" })")
        } else {
          Record 'T4b-S7' 'vkmini without the Khronos key (ICD from DriverStore only, mali == 1)' (($r7m.Code -eq 0) -and ($s7m.DsManifest -ge 1) -and ($s7m.DsSearch -ge 1) -and ($s7m.Mali -eq 1) -and ($s7m.Dup -eq 0) -and (-not $r7m.TimedOut)) ("exit $($r7m.Code), ds-manifest $($s7m.DsManifest) (gpu.inf_ $($s7m.DsGpu) / disp.inf_ $($s7m.DsDisp)), ds-search $($s7m.DsSearch), mali $($s7m.Mali) (want 1), dup $($s7m.Dup) (want 0: no Khronos entry left to dedup)$(if ($r7m.TimedOut) { ", HUNG: killed after $($r7m.TimeoutSec) s" })")
        }
      }
      if (Test-Path -LiteralPath $VkcomputeExe) { Invoke-VkcomputeRound 'T4b-S7' (Join-Path $baseDir 'vkcompute-S7.txt') 'S7 (no Khronos)' }
      else { Record 'T4b-S7' 'vkcompute without Khronos skipped (vkcompute.exe missing)' $null "looked for $VkcomputeExe" }
      if (Test-Path -LiteralPath $VkgfxExe) { Invoke-VkgfxRound 'T4b-S7' (Join-Path $baseDir 'vkgfx-S7.txt') 'S7 (no Khronos)' }
      else { Record 'T4b-S7' 'vkgfx without Khronos skipped (vkgfx.exe missing)' $null "looked for $VkgfxExe" }
      if ($khrBefore -and $NoKhronos) {
        Record 'T4b-S7' 'Khronos not reinstalled (-NoKhronos)' $null 'the board stays on the INF %13% registration (gpu software key)'
      } elseif ($khrBefore) {
        if (-not (Test-Path -LiteralPath $VkInstScript)) { Record 'T4b-S7' 'Khronos reinstall skipped (no install-vulkan.ps1 in the package)' $null "looked for $VkInstScript" }
        else {
          Say '--- S7 reinstall the Khronos ICD (restore; skipped with -NoKhronos)'
          $rR7 = Invoke-Kmt $PwshExe @('-NoProfile', '-File', $VkInstScript, '-Pkg', $VkPkgDir) (Join-Path $baseDir 'install-vulkan-S7-reinstall.txt')
          Record 'T4b-S7' 'install-vulkan reinstall (restore the Khronos path after the check)' (($rR7.Code -eq 0) -and (-not $rR7.TimedOut)) "exit $($rR7.Code)$(if ($rR7.TimedOut) { ', HUNG: killed after ' + $rR7.TimeoutSec + ' s' })"
        }
      }
      # V9：系统 opengl32 的 GL 冒烟——wgltri 单独拷到一个干净目录（无 GL dll，
      # 不会 app-local），GL 只能走系统 opengl32。会话 1 的目录在 C:\ProgramData 下（Get-Session1CleanDir：
      # 计划任务以控制台用户的令牌跑，读不了跑脚本那个账号的 %TEMP%），会话 0 的仍在 %TEMP% 下（同一账号）。
      # "系统 opengl32 恒为 GDI Generic"不成立
      # （HDC 归 GPU 适配器，值写在它的软件键上，板上会话 0 的 renderer 已是 zink），所以 -Session1 的 V9 改判渲染器
      # 含 zink；会话 0 仍只存档记 INFO（呈现要会话 1，判据放会话 1）。
      # -Session1 时 V9 / V9d（-diag 探针，INFO + hdc 适配器类型与 umopengl 原文）/ V10（包里 vulkan\wgltri.exe
      # app-local 双缓冲，SwapBuffers 呈现，按 -GlExpect 判）经一次性交互计划任务在会话 1 跑（Principal = 当前控制台
      # 用户、Interactive 不存密码；动作 cmd /c 把输出与退出码一起重定向进 -base 的输出文件；Start 后轮询到结束或
      # 90 s；finally 必 Unregister）。判定见 Get-Session1Verdict。会话 0 的 V9 清环境照 V8（V8 原样不动）。
      # -Session1 的会话 1 步骤 = wgltri 三步（V9 / V9d / V10）+ vkswap 两步（V11 / V11b，判定见
      # Get-VkswapPresentVerdict）。缺哪个 exe 就只把那几步记 INFO skipped。
      if (-not (Test-Path -LiteralPath $WgltriExe) -and -not $Session1) {
        Record 'T4b-V9' 'wgltri via the system opengl32 skipped (no wgltri.exe in vulkan\)' $null "looked for $WgltriExe"
      } elseif (-not $Session1) {
        $v9dir = Join-Path ([IO.Path]::GetTempPath()) "rk3588gpu-v9-$stamp"
        New-Item -ItemType Directory -Force $v9dir | Out-Null
        Copy-Item -LiteralPath $WgltriExe (Join-Path $v9dir 'wgltri.exe') -Force
        Say "--- V9 wgltri from $v9dir (session 0: archived, renderer recorded only; the judgement is under -Session1)"
        $r9 = Invoke-Kmt (Join-Path $v9dir 'wgltri.exe') @('-t', '20000') (Join-Path $baseDir 'wgltri-V9.txt') -ClearEnv $VkStripVars
        $res9 = @($r9.Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
        $rend9 = ''
        if ($res9.Count -and $res9[0] -match 'renderer="([^"]*)"') { $rend9 = $Matches[1] }
        Record 'T4b-V9' 'wgltri -t 20000 via the system opengl32 (INFO only: session 0, the presentation check needs session 1; the renderer is judged under -Session1, where it must contain zink)' $null ("exit $($r9.Code), renderer: '$rend9', last RESULT: $(if ($res9.Count) { (Short $res9[0] 110) } else { '(none)' })$(if ($r9.TimedOut) { ", HUNG: killed after $($r9.TimeoutSec) s" })")
      } else {
        $haveW = Test-Path -LiteralPath $WgltriExe
        $haveV = Test-Path -LiteralPath $VkswapExe
        # V12 要探针程序；mcdm 变体上 D3D11 建不出设备，按 2m 的口径记 INFO skipped
        $haveP = [bool]($D3d11probeExe -and (Test-Path -LiteralPath $D3d11probeExe) -and $VariantInfo[$Variant].Class -eq 'Display')
        # V16 要 d3d9probe；D3D9 的 HAL 设备同样要 Display 类适配器（mcdm 变体跳过，同 V12 口径）
        $haveD9 = [bool]($D3d9probeExe -and (Test-Path -LiteralPath $D3d9probeExe) -and $VariantInfo[$Variant].Class -eq 'Display')
        $v9exe = ''
        $v10exe = ''
        $v11exe = ''
        $v12exe = ''
        $v16exe = ''
        if ($haveW) {
          # 干净目录见 Get-Session1CleanDir：会话 1 的计划任务以控制台用户的不提升令牌跑，$env:TEMP 归跑脚本的
          # 账号，换一个控制台用户就读不了（开发板实测的 'Access is denied.' + 退出码 5）
          $v9dir = Get-Session1CleanDir $stamp
          New-Item -ItemType Directory -Force $v9dir | Out-Null
          Copy-Item -LiteralPath $WgltriExe (Join-Path $v9dir 'wgltri.exe') -Force
          $v9exe = Join-Path $v9dir 'wgltri.exe'
          # -Package 给的是相对路径时计划任务里的 cmd 不认（它的当前目录不是本脚本的），这里先解析成绝对路径
          $v10exe = (Resolve-Path -LiteralPath $WgltriExe).ProviderPath
        }
        if ($haveV) { $v11exe = (Resolve-Path -LiteralPath $VkswapExe).ProviderPath }
        if ($haveP) { $v12exe = (Resolve-Path -LiteralPath $D3d11probeExe).ProviderPath }
        if ($haveD9) { $v16exe = (Resolve-Path -LiteralPath $D3d9probeExe).ProviderPath }
        # 缺 exe 的那几步在跑完之后记 INFO skipped（顺序与其它步一致：先跑能跑的）
        $missExe = @()
        if (-not $haveW) { $missExe += @{ Tags = @('T4b-V9', 'T4b-V9d', 'T4b-V10'); Exe = $WgltriExe } }
        if (-not $haveV) { $missExe += @{ Tags = @('T4b-V11', 'T4b-V11b'); Exe = $VkswapExe } }
        # 控制台登录用户（quser 表头本地化不可靠，用 Win32_ComputerSystem 的 UserName；空 = 没有交互登录）
        $consoleUser = $null
        try { $consoleUser = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { }
        if (-not $consoleUser) {
          $haveTags = @('T4b-V9', 'T4b-V9d', 'T4b-V10', 'T4b-V11', 'T4b-V11b', 'T4b-V12', 'T4b-V16', 'T4b-V17', 'T4b-V18')
          foreach ($m in $missExe) { foreach ($t in $m.Tags) { $haveTags = @($haveTags | Where-Object { $_ -ne $t }) } }
          # $haveP 为假时 V12 由下面缺探针那一处记一次，这里不再记（否则汇总表两行 V12）
          if (-not $haveP) { $haveTags = @($haveTags | Where-Object { $_ -ne 'T4b-V12' }) }
          # $haveD9 为假时 V16 同理，由下面缺探针那一处记一次；V17 / V18 同一处
          if (-not $haveD9) { $haveTags = @($haveTags | Where-Object { $_ -notin @('T4b-V16', 'T4b-V17', 'T4b-V18') }) }
          foreach ($t in $haveTags) {
            Record $t "$($t -replace '^T4b-', '') skipped" $null 'no console user (Win32_ComputerSystem.UserName empty): -Session1 needs a user logged on at the board console (an RDP-only session does not count)'
          }
        } else {
          Say "--- session 1 steps (V9/V9d/V10 wgltri$(if ($haveV) { ', V11/V11b vkswap' })$(if ($haveP) { ', V12 d3d11probe -window' })$(if ($haveD9) { ', V16 d3d9probe -clear, V17 -states, V18 -query' })) via one-shot scheduled task rock5t-t4b-$stamp-N (principal $consoleUser, LogonType Interactive)"
          # V10 改 app-local 双缓冲——用包里 vulkan\wgltri.exe 的全路径（exe 所在目录在 DLL 搜索序第一位，opengl32
          # 不在 KnownDLLs，同目录的 Mesa opengl32.dll / libgallium_wgl.dll 先于 System32；V8 同一 exe 已证），工作目录也设成
          # vulkan\（与手工复现一致）。V9 / V9d 仍是干净目录里的单拷、不设工作目录。
          # V11 / V11b 用包里 vulkan\vkswap.exe，工作目录同 V10；V11b 在 cmd 行前加 set MESA_VK_WSI_DEBUG=sw。
          $vkswapArgs = '-show -frames 300 -size 1920x1080'
          $s1runs = @()
          if ($haveW) {
            $s1runs += @{ Tag = 'T4b-V9';  Exe = $v9exe;  Dir = '';                          Args = '-t 20000';       Save = 'wgltri-V9-s1.txt';  Env = '' }
            $s1runs += @{ Tag = 'T4b-V9d'; Exe = $v9exe;  Dir = '';                          Args = '-diag -t 20000'; Save = 'wgltri-V9d-s1.txt'; Env = '' }
            $s1runs += @{ Tag = 'T4b-V10'; Exe = $v10exe; Dir = (Split-Path $v10exe -Parent); Args = '-t 20000';       Save = 'wgltri-V10-s1.txt'; Env = '' }
          }
          if ($haveV) {
            $s1runs += @{ Tag = 'T4b-V11';  Exe = $v11exe; Dir = (Split-Path $v11exe -Parent); Args = $vkswapArgs; Save = 'vkswap-V11-s1.txt';  Env = '' }
            $s1runs += @{ Tag = 'T4b-V11b'; Exe = $v11exe; Dir = (Split-Path $v11exe -Parent); Args = $vkswapArgs; Save = 'vkswap-V11b-s1.txt'; Env = 'MESA_VK_WSI_DEBUG=sw' }
          }
          # V12 的屏上取点判据要交互桌面，所以在会话 1 跑；60 帧 2 s 保持远低于计划任务的 90 s 上限。
          if ($haveP) {
            $s1runs += @{ Tag = 'T4b-V12'; Exe = $v12exe; Dir = (Split-Path $v12exe -Parent); Args = '-window 60 2'; Save = 'd3d11probe-window-V12-s1.txt'; Env = '' }
          }
          # V16 的可见窗口要交互桌面，所以在会话 1 跑。RK_UMD_ALLOW 放行探针进程（D3D9 照 D3D10/11 的
          # 同一份允许列表判）；清屏后保持约 2 s 加读回，远低于计划任务的 90 s 上限。
          # V17（-states 十七相，约 20 s）与 V18（-query）同法，只判探针自己的 RESULT fail=0。
          if ($haveD9) {
            $s1runs += @{ Tag = 'T4b-V16'; Exe = $v16exe; Dir = (Split-Path $v16exe -Parent); Args = '-clear'; Save = 'd3d9probe-clear-V16-s1.txt'; Env = 'RK_UMD_ALLOW=d3d9probe.exe' }
            $s1runs += @{ Tag = 'T4b-V17'; Exe = $v16exe; Dir = (Split-Path $v16exe -Parent); Args = '-states'; Save = 'd3d9probe-states-V17-s1.txt'; Env = 'RK_UMD_ALLOW=d3d9probe.exe' }
            $s1runs += @{ Tag = 'T4b-V18'; Exe = $v16exe; Dir = (Split-Path $v16exe -Parent); Args = '-query'; Save = 'd3d9probe-query-V18-s1.txt'; Env = 'RK_UMD_ALLOW=d3d9probe.exe' }
          }
          $taskNo = 0
          foreach ($s in $s1runs) {
            $taskNo++
            $taskName = "rock5t-t4b-$stamp-$taskNo"
            $out = Join-Path $baseDir $s.Save
            $registered = $false
            $s1err = ''
            $unregErr = ''
            $lastRes = $null
            $runStart = $null
            $runTick = 0
            $lines = @()
            try {
              # 退出码一并进文件：cmd /d /v:on /c ""exe" args > "out" 2>&1 & echo WGLTRI_EXIT_!ERRORLEVEL! >> "out""
              $actArgs = @{ Execute = 'cmd.exe'; Argument = (Get-Session1CmdArgs $s.Exe $s.Args $out $s.Env) }
              if ($s.Dir) { $actArgs.WorkingDirectory = $s.Dir }
              $action = New-ScheduledTaskAction @actArgs
              $principal = New-ScheduledTaskPrincipal -UserId $consoleUser -LogonType Interactive
              $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds 90)
              Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
              $registered = $true
              # 记下这次任务的开始时刻，V12 用它找探针刚写出的 UMD 日志
              $runStart = Get-Date
              $runTick = [Environment]::TickCount64
              Start-ScheduledTask -TaskName $taskName
              $sw = [Diagnostics.Stopwatch]::StartNew()
              $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
              while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) { Start-Sleep -Milliseconds 200; $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State }
              while ($st -eq 'Running' -and $sw.Elapsed.TotalSeconds -lt 90) { Start-Sleep -Milliseconds 500; $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State }
              $tries = 0
              while ($st -ne 'Running' -and -not (Test-Path -LiteralPath $out) -and $tries -lt 6) { Start-Sleep -Milliseconds 500; $tries++ }
              if (Test-Path -LiteralPath $out) { $lines = @(Get-Content -LiteralPath $out) }
              if ($st -eq 'Running') { $s1err = "still running after 90 s (killed; $(if ($s.Tag -eq 'T4b-V11' -or $s.Tag -eq 'T4b-V11b') { 'vkswap' } elseif ($s.Tag -eq 'T4b-V12') { 'd3d11probe' } elseif ($s.Tag -in @('T4b-V16', 'T4b-V17', 'T4b-V18')) { 'd3d9probe' } else { 'wgltri' })'s own -t watchdog did not fire?)" }
              # 验收：没输出时靠它判原因（0x800710E0 = 用户没登录 / 拒绝、0x41303 = 没跑过）
              try { $lastRes = (Get-ScheduledTaskInfo -TaskName $taskName -ErrorAction Stop).LastTaskResult } catch { }
            } catch {
              $s1err = $_.Exception.Message
            } finally {
              if ($registered) {
                try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
                try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { $unregErr = $_.Exception.Message }
              }
            }
            # 验收：注册 / 启动失败的原因（$s1err）与任务结果码要进 note（原写法丢了原因）
            $why = "$(if ($s1err) { "; $s1err" })$(if ($null -ne $lastRes) { '; task last result 0x{0:X8}' -f [uint32]$lastRes })"
            if ($s.Tag -eq 'T4b-V10' -and -not (Test-Path -LiteralPath (Join-Path $s.Dir 'opengl32.dll'))) { $why += "; no opengl32.dll beside $($s.Exe): not app-local" }
            # V9 / V9d 的 exe 在磁盘上的位置：起不来时这里就是第一个怀疑点（目录的权限、文件还在不在）
            if ($s.Tag -eq 'T4b-V9' -or $s.Tag -eq 'T4b-V9d') { $why += "; clean dir: $v9dir" }
            $where = "console user: $consoleUser, output: $out$why$(if ($unregErr) { "; unregister failed: $unregErr" })"
            if ($lines.Count -eq 0 -and $s1err) {
              Record $s.Tag "$($s.Tag -replace '^T4b-', '') skipped (scheduled-task run did not produce output)" $null $where
            } elseif (-not $lines.Count) {
              Record $s.Tag "$($s.Tag -replace '^T4b-', '') skipped (no output file: can the console user write $baseDir?)" $null $where
            } else {
              # V9 / V9d / V10 的判定见 Get-Session1Verdict（V9 判 renderer 含 zink，V9d INFO 并记 hdc 与
              # umopengl 原文；V10 app-local 双缓冲按 -GlExpect 判，要 present: SwapBuffers -> TRUE）
              # V11 / V11b 走 Get-VkswapPresentVerdict（退出码从 WGLTRI_EXIT_ 行取，与 Get-Session1Verdict 同法）
              if ($s.Tag -eq 'T4b-V11' -or $s.Tag -eq 'T4b-V11b') {
                $exv = ''
                foreach ($l in $lines) { if ($l -match '^WGLTRI_EXIT_(\S+)') { $exv = $Matches[1] } }
                $vks = Get-VkswapPresentVerdict $lines $exv $(if ($s.Tag -eq 'T4b-V11b') { 'sw' } else { 'hw' })
                Record $s.Tag $vks.Name $vks.Ok "$($vks.Note); $where -> $($s.Save)"
              } elseif ($s.Tag -eq 'T4b-V12') {
                # 探针的 UMD 日志是 C:\rock5t\tmp\d3d10umd-<pid>.log（同 2m 的路径）。计划任务不给
                # 进程号，所以取本次任务开始之后最新的一份。日志按 pid 追加，同 pid 复用时旧进程的段落留在上面：
                # 只取段落头 tick 不小于任务开始前取的 TickCount64、且段头 process 是 d3d11probe.exe 的段落。
                $exv = ''
                foreach ($l in $lines) { if ($l -match '^WGLTRI_EXIT_(\S+)') { $exv = $Matches[1] } }
                $umdLog = ''
                $umdLines = @()
                $umdMiss = ''
                $cand = @(Get-ChildItem -LiteralPath 'C:\rock5t\tmp' -Filter 'd3d10umd-*.log' -File -ErrorAction SilentlyContinue |
                          Where-Object { $runStart -and $_.LastWriteTime -ge $runStart.AddSeconds(-5) } |
                          Sort-Object LastWriteTime -Descending)
                foreach ($c in $cand) {
                  $all = @(Get-Content -LiteralPath $c.FullName -ErrorAction SilentlyContinue | ForEach-Object { "$_" })
                  $sec = Get-UmdLogSection $all $runTick $runStart 'd3d11probe\.exe'
                  if ($sec.Count) {
                    $umdLog = $c.FullName
                    $umdLines = @($sec.Lines)
                    break
                  }
                  if (-not $umdMiss) { $umdMiss = Get-UmdLogMissNote $c.FullName $sec }
                }
                if (-not $umdLog -and -not $umdMiss) { $umdMiss = 'no d3d10umd-*.log written after the task start under C:\rock5t\tmp' }
                $v12 = Get-WindowPresentVerdict $lines $umdLines $exv
                Record $s.Tag $v12.Name $v12.Ok "$($v12.Note); probe UMD log: $(if ($umdLog) { $umdLog } else { $umdMiss }); $where -> $($s.Save)"
              } elseif ($s.Tag -eq 'T4b-V16') {
                # V16 判退出码与读回（clear_red），判定在 Get-D3d9ClearVerdict（纯函数）
                $exv = ''
                foreach ($l in $lines) { if ($l -match '^WGLTRI_EXIT_(\S+)') { $exv = $Matches[1] } }
                $v16 = Get-D3d9ClearVerdict $lines $exv
                Record $s.Tag $v16.Name $v16.Ok "$($v16.Note); $where -> $($s.Save)"
              } elseif ($s.Tag -in @('T4b-V17', 'T4b-V18')) {
                # V17 / V18 判退出码与 RESULT fail=0，判定在 Get-D3d9FailZeroVerdict（纯函数）
                $exv = ''
                foreach ($l in $lines) { if ($l -match '^WGLTRI_EXIT_(\S+)') { $exv = $Matches[1] } }
                $v18 = Get-D3d9FailZeroVerdict $lines $exv ($s.Tag -replace '^T4b-', '') $(if ($s.Tag -eq 'T4b-V17') { '-states' } else { '-query' })
                Record $s.Tag $v18.Name $v18.Ok "$($v18.Note); $where -> $($s.Save)"
              } else {
                $s1v = Get-Session1Verdict $s.Tag $lines $GlExpect $why $s.Save
                Record $s.Tag $s1v.Name $s1v.Ok $s1v.Note
              }
            }
          }
        }
        # 缺 exe 的那几步：INFO skipped，写明找过哪个文件
        foreach ($m in $missExe) {
          foreach ($t in $m.Tags) {
            Record $t "$($t -replace '^T4b-', '') skipped (no $(Split-Path -Leaf $m.Exe) in vulkan\)" $null "looked for $($m.Exe)"
          }
        }
        # V12 缺探针或变体不是 Display 时记 INFO skipped，写明找过哪个文件 / 哪个变体
        if (-not $haveP) {
          $whyP = if (-not $D3d11probeExe) { 'd3d11probe not found (looked for <Package>\probe-x86\d3d11probe.exe and <GpuRoot>\tools\d3d11probe.exe)' }
                  elseif (-not (Test-Path -LiteralPath $D3d11probeExe)) { "d3d11probe not found at $D3d11probeExe (looked for <Package>\probe-x86\d3d11probe.exe and <GpuRoot>\tools\d3d11probe.exe)" }
                  else { "variant ${Variant}: D3D11 needs a Display adapter (class $($VariantInfo[$Variant].Class))" }
          Record 'T4b-V12' 'V12 d3d11probe -window in session 1 skipped' $null $whyP
        }
        # V16 缺探针或变体不是 Display 时记 INFO skipped，写明找过哪个文件 / 哪个变体
        # V17 / V18 同一条件、同一原因
        if (-not $haveD9) {
          $whyD9 = if (-not $D3d9probeExe) { 'd3d9probe not found (looked for <Package>\d3d9probe.exe and <GpuRoot>\tools\d3d9probe.exe)' }
                   elseif (-not (Test-Path -LiteralPath $D3d9probeExe)) { "d3d9probe not found at $D3d9probeExe (looked for <Package>\d3d9probe.exe and <GpuRoot>\tools\d3d9probe.exe)" }
                   else { "variant ${Variant}: the D3D9 HAL device needs a Display adapter (class $($VariantInfo[$Variant].Class))" }
          Record 'T4b-V16' 'V16 d3d9probe -clear in session 1 skipped' $null $whyD9
          Record 'T4b-V17' 'V17 d3d9probe -states in session 1 skipped' $null $whyD9
          Record 'T4b-V18' 'V18 d3d9probe -query in session 1 skipped' $null $whyD9
        }
        # -Session1 时再跑一步 d3d11probe -offer（无压力），判应用的让出与收回。D3D11 只要 Display 适配器，
        # 不需要交互桌面，所以在会话 0 跑；探针的 pid 由 Invoke-Kmt 回传，按它取探针自己的用户态日志（同 2m）。
        # 放 D3D11.1 关闭文件时运行时不给 DXGI 1.2 表，这一步只存档、不判失败（与 2m 的 -d3d111 同口径）。
        if ($Session1) {
          $v13ready = [bool]($D3d11probeExe -and (Test-Path -LiteralPath $D3d11probeExe) -and $VariantInfo[$Variant].Class -eq 'Display')
          if (-not $v13ready) {
            $why13 = if (-not $D3d11probeExe) { 'd3d11probe not found (looked for <Package>\probe-x86\d3d11probe.exe and <GpuRoot>\tools\d3d11probe.exe)' }
                     elseif (-not (Test-Path -LiteralPath $D3d11probeExe)) { "d3d11probe not found at $D3d11probeExe (looked for <Package>\probe-x86\d3d11probe.exe and <GpuRoot>\tools\d3d11probe.exe)" }
                     else { "variant ${Variant}: D3D11 needs a Display adapter (class $($VariantInfo[$Variant].Class))" }
            Record 'T4b-V13' 'V13 d3d11probe -offer skipped (no pressure; needs the probe and a Display variant)' $null $why13
          } else {
            Say "--- V13 $D3d11probeExe -offer (no pressure)"
            $r13 = Invoke-Kmt $D3d11probeExe @('-offer') (Join-Path $baseDir 'd3d11probe-offer-V13.txt')
            $log13 = "C:\rock5t\tmp\d3d10umd-$($r13.Pid).log"
            $l13 = @()
            $l13Note = "not found: $log13"
            if (Test-Path -LiteralPath $log13) {
              # 同 pid 复用会往同一份日志追加。只取本次运行写的段落，免得把上一次的让出行当这一次的。
              $all13 = @(Get-Content -LiteralPath $log13 -ErrorAction SilentlyContinue | ForEach-Object { "$_" })
              $sec13 = Get-UmdLogSection $all13 $r13.StartTick $r13.StartTime
              $l13 = @($sec13.Lines)
              if (-not $l13.Count) { $l13Note = Get-UmdLogMissNote $log13 $sec13 }
            }
            $v13 = Get-D3d11OfferVerdict $r13.Lines "$($r13.Code)" $l13
            $off13 = Test-Path -LiteralPath $D3d11OffFile -PathType Leaf
            Record 'T4b-V13' $v13.Name $(if ($r13.TimedOut) { $false } elseif ($off13) { $null } else { $v13.Ok }) "$($v13.Note)$(if ($r13.TimedOut) { "; HUNG: killed after $($r13.TimeoutSec) s" })$(if ($off13) { "; INFO only: $D3d11OffFile present, the runtime gives no DXGI 1.2 table" }); probe UMD log: $(if ($l13.Count) { $log13 } else { $l13Note }) -> d3d11probe-offer-V13.txt"
          }
        }
        # -Session1 时再跑一步 kmtsmoke -FatalPreempt（复现模式）。CS 致命错误碰上 VidSch 的挂起
        # 请求时，驱动只终止出错的组、竞争组继续跑，没有单引擎复位也没有整卡复位。这个模式不需要交互桌面，所以在
        # 会话 0 跑；KMD 窗口从这一轮之前取长度、跑完再取（驱动挂起检查的收尾行与整卡复位行都在这一段里）。
        if ($Session1) {
          $logOff14 = Get-LogLength
          Say "--- V14 $KmtsmokeExe -FatalPreempt (a CS fatal meets a suspend request)"
          $r14 = Invoke-Kmt $KmtsmokeExe @('-FatalPreempt') (Join-Path $baseDir 'kmtsmoke-FatalPreempt-V14.txt')
          if ($r14.TimedOut) {
            Record 'T4b-V14' 'V14 kmtsmoke -FatalPreempt (want the CS fatal to terminate only its own group, the competing group still running, no whole-adapter reset)' $false "HUNG: killed after $($r14.TimeoutSec) s -> kmtsmoke-FatalPreempt-V14.txt"
          } else {
            $lg14 = Get-LogWindow $logOff14 8
            [IO.File]::WriteAllLines((Join-Path $baseDir 'fatalpreempt-kernel-window-V14.txt'), [string[]]$lg14.Lines, $Utf8)
            $v14 = Get-FatalPreemptVerdict $r14.Lines "$($r14.Code)" @($lg14.Lines) ([bool]$lg14.Complete)
            Record 'T4b-V14' $v14.Name $v14.Ok ("$($v14.Note); KMD window: $($lg14.End), $(@($lg14.Lines).Count) line(s)$(if ($lg14.Note) { " ($(Short $lg14.Note 160))" }) -> kmtsmoke-FatalPreempt-V14.txt / fatalpreempt-kernel-window-V14.txt")
          }
        }
        # -Session1 时再跑一步 kmtsmoke -powercycle 3（Escape 0x813 电源循环，温模式）。开关
        # PowerCycleTest 只在 StartDevice 读一次，所以先写 1、重启 GPU 设备、再跑；这一步不改显示路径，重启只让
        # 驱动重新读一次开关。开关在任何结局（含失败、中止）都删掉：它只给这一步用。
        # 窗口的终点取"探针跑完、删掉开关之后再一次重启设备"的停设备计数块。若在探针一跑完就取窗口，
        # 只截到探针前那次重启的停设备段（板上 964.55～964.86 s，三轮循环在 969.9～974.1 s），所以 KMD 一项永远判不出来。
        if ($Session1) {
          $logOff15 = Get-LogLength
          $sw15 = 0
          $sw15Del = $false
          $set15 = ''
          try {
            New-ItemProperty -LiteralPath $GpuParamsKey -Name 'PowerCycleTest' -PropertyType DWord -Value 1 -Force -ErrorAction Stop | Out-Null
            $sw15 = 1
            Say "--- V15 $KmtsmokeExe -powercycle 3 (Parameters\PowerCycleTest = 1; the GPU device is restarted so StartDevice reads it)"
            $rcm15 = Invoke-Native 'pnputil.exe' (@('/restart-device', $InstanceId))
            $st15 = Wait-DevOk 60
            $set15 = "PowerCycleTest=1; pnputil exit $rcm15; $(Format-DevState $st15)"
            $r15 = Invoke-Kmt $KmtsmokeExe @('-powercycle', '3') (Join-Path $baseDir 'kmtsmoke-powercycle-V15.txt')
            # 先删开关再重启：收尾这次重启的 StartDevice 读到的是"没有这个值"，之后 0x813 回到拒绝，不影响其余步骤。
            Remove-ItemProperty -LiteralPath $GpuParamsKey -Name 'PowerCycleTest' -ErrorAction SilentlyContinue
            $sw15Del = $true
            Say '    removed Parameters\PowerCycleTest (it is only for V15; the closing restart-device reads it as absent)'
            $rcm15b = Invoke-Native 'pnputil.exe' (@('/restart-device', $InstanceId))
            $st15b = Wait-DevOk 60
            $set15 += "; closing restart: pnputil exit $rcm15b; $(Format-DevState $st15b)"
            # Nth = 2：窗口从探针前的偏移起，里面有探针前那次重启的停设备块（第一块）与收尾这次的（第二块），
            # 终点要的是第二块。取 1 会取早（开发板实测）
            $lg15 = Get-LogWindow $logOff15 $LogWaitSec 2
            [IO.File]::WriteAllLines((Join-Path $baseDir 'powercycle-kernel-window-V15.txt'), [string[]]$lg15.Lines, $Utf8)
            if ($lg15.Note) { Say "    ! $($lg15.Note)" }
            $v15 = Get-PowerCycleVerdict $r15.Lines "$($r15.Code)" 3 @($lg15.Lines) ([bool]$lg15.Complete) $sw15
            $how15 = switch ($lg15.End) {
              'stop'  { 'up to the stop-device counter block of the closing restart-device' }
              'flush' { 'up to the driver''s next log write ({0:N1} s wait)' -f $lg15.Waited }
              default { 'INCOMPLETE ({0:N1} s wait)' -f $lg15.Waited }
            }
            Record 'T4b-V15' $v15.Name $(if ($r15.TimedOut) { $false } else { $v15.Ok }) ("$($v15.Note)$(if ($r15.TimedOut) { "; HUNG: killed after $($r15.TimeoutSec) s" }); $set15; KMD window: $($lg15.End), $(@($lg15.Lines).Count) line(s) since offset $logOff15 ($how15), complete $([bool]$lg15.Complete)$(if ($lg15.Note) { " ($(Short $lg15.Note 160))" }) -> kmtsmoke-powercycle-V15.txt / powercycle-kernel-window-V15.txt")
          } catch {
            Record 'T4b-V15' 'V15 kmtsmoke -powercycle 3 (warm power cycle behind escape 0x813)' $false "$($_.Exception.Message); PowerCycleTest=$sw15"
          } finally {
            if (-not $sw15Del) { Remove-ItemProperty -LiteralPath $GpuParamsKey -Name 'PowerCycleTest' -ErrorAction SilentlyContinue }
            if ($sw15) {
              $left15 = (Get-ItemProperty -LiteralPath $GpuParamsKey -ErrorAction SilentlyContinue).PSObject.Properties['PowerCycleTest']
              if ($null -ne $left15) { Say '    ! Parameters\PowerCycleTest is still there after the delete (remove it by hand)' }
              elseif (-not $sw15Del) { Say '    removed Parameters\PowerCycleTest (it is only for V15)' }
            }
          }
        }
      }
    }
    # 回归装包、但显示状态不许变——结尾再取一次四项（GpuDisplay / DisableAutoAcpiPostDeivce /
    # GPU 显示设备状态 / HDMI 显示设备在不在），前后必须相同。直接读注册表与设备状态，不再调 display-path.ps1。
    $dispAfter = Read-DisplayStateSnapshot (Join-Path $baseDir 'display-state-after.txt')
    $diffS8 = Compare-DisplayState $script:DispBefore $dispAfter
    $noteS8 = if ($null -eq $diffS8) { 'not judged: the display state could not be read before and after' }
    elseif ($diffS8.Count) { "CHANGED: $($diffS8 -join '; ') -> display-state-before.txt / display-state-after.txt" }
    else { "$(Format-DisplayState $dispAfter), same as before -> display-state-before.txt / display-state-after.txt" }
    Record 'T4b-S8' 'display state after the run == before (GpuDisplay / DisableAutoAcpiPostDeivce / GPU display device / HDMI display device present)' $(if ($null -eq $diffS8) { $null } else { $diffS8.Count -eq 0 }) $noteS8
    # 视频轮：vid-regress.ps1 在子进程里跑完整个视频回归，这里只记一行；明细在 -base\vid-regress\。
    # 用 Invoke-Kmt 而不用 Invoke-Tool：后者没有超时，视频轮要 1800 s 的上限并在到时结束整个进程树（含探针）。
    Say ''; Say '=== VID. video round (VID-TEST-APPS: vid-regress.ps1 in a child pwsh; after the S round)'
    if (-not $Video) {
      Record 'VID-TEST-APPS' 'video round not requested (-Video not given)' $null 'run-stage2-t4b -Video [-VideoD3d12] [-VideoHmft] adds it'
    } elseif (-not (Test-Path -LiteralPath $VidRegressScript)) {
      Record 'VID-TEST-APPS' 'video round skipped (no vid-regress.ps1 in the package)' $null "looked for $VidRegressScript"
    } else {
      $vidLog = Join-Path $baseDir 'vid-regress'
      $vidArgs = Get-VideoRoundArgs $VidRegressScript $Package $GpuRoot $vidLog ([bool]$VideoD3d12) ([bool]$VideoHmft)
      Say "--- pwsh $($vidArgs -join ' ')"
      $rVid = Invoke-Kmt $PwshExe $vidArgs (Join-Path $baseDir 'vid-regress-run.txt') -TimeoutSec $VidTimeoutSec
      $vVid = Get-VideoRoundVerdict $rVid.Code $rVid.Stdout $rVid.TimedOut $VidTimeoutSec
      $vidFlags = "$(if ($VideoD3d12) { ' -D3d12Video' })$(if ($VideoHmft) { ' -Hmft' })"
      Record 'VID-TEST-APPS' "vid-regress.ps1$vidFlags (want: exit 0 + last line RESULT: PASS)" $vVid.Ok ("$($vVid.Note) -> vid-regress-run.txt, vid-regress\")
    }
    # D3D12 轮：d12-regress.ps1 在子进程里跑完整个 D3D12 回归，这里只记一行；各组明细在 -base\d12-regress\。
    # 与视频轮同样用 Invoke-Kmt 给它 3600 s 的上限并在到时结束整个进程树（hang 组与测试集一步会整卡复位）。
    Say ''; Say '=== D12. D3D12 round (D12-TEST-REG: d12-regress.ps1 in a child pwsh; after VID)'
    if (-not $D3d12) {
      Record 'D12-TEST-REG' 'd3d12 round not requested (-D3d12 not given)' $null 'run-stage2-t4b -D3d12 [-D3d12Modules <ids>] [-D3d12Suite <dir>] adds it'
    } elseif (-not (Test-Path -LiteralPath $D12RegressScript)) {
      Record 'D12-TEST-REG' 'd3d12 round skipped (no d12-regress.ps1 in the package)' $null "looked for $D12RegressScript"
    } else {
      $d12Log = Join-Path $baseDir 'd12-regress'
      $d12Args = Get-D3d12RoundArgs $D12RegressScript $Package $GpuRoot $d12Log $D3d12Modules $D3d12Suite
      Say "--- pwsh $($d12Args -join ' ')"
      $rD12 = Invoke-Kmt $PwshExe $d12Args (Join-Path $baseDir 'd12-regress-run.txt') -TimeoutSec $D12TimeoutSec
      $vD12 = Get-D3d12RoundVerdict $rD12.Code $rD12.Stdout $rD12.TimedOut $D12TimeoutSec
      $d12Flags = if ($D3d12Modules) { " -Modules $D3d12Modules" } else { ' -All' }
      if ($D3d12Suite) { $d12Flags += " -Suite $D3d12Suite" }
      Record 'D12-TEST-REG' "d12-regress.ps1$d12Flags (want: exit 0 + last line RESULT: PASS)" $vD12.Ok ("$($vD12.Note) -> d12-regress-run.txt, d12-regress\")
    }
  }
} catch {
  if ($script:StopReason) {
    Say ("STOPPED at step {0}: {1}" -f $script:StepNo, $script:StopReason)
  } else {
    Say ("ABORTED at step {0}: {1}" -f $script:StepNo, $_.Exception.Message)
    Record '-' 'script aborted' $false (($_.ScriptStackTrace -split '\r?\n') -join ' <- ')
  }
} finally {
  # -Resident 的 R9——R1 跑过就用同一组判据再判一次（失败 / 中止也跑）。不启用虚拟显示器、
  # 不重启任何设备、不结束 dwm；另核 GPU 设备 OK、版本 == 包；源数只记 INFO。
  if ($script:ResidentQuiesced) {
    try {
      Say ''; Say '=== T4b-R9. resident config: the display state must still be the persistent GPU display, the GPU device is checked'
      $stateR9 = Read-DisplayStateSnapshot (Join-Path $baseDir 'resident-R9-display-state.txt')
      $vR9 = Get-NewPathStateVerdict $stateR9
      $stR9 = Get-DevState
      $okGpu = $stR9.Present -and ($stR9.Status -eq 'OK') -and ($stR9.Class -eq 'Display') -and (Test-VersionEq $stR9.Version (Get-PackageVersion))
      $enumR9 = Invoke-Kmt $KmtprobeExe (Get-ProbeArgs @('enum')) (Join-Path $baseDir 'resident-R9-enum.txt')
      $srcR9 = Get-AdapterSources $enumR9.Lines
      # R9 同 R1 的黑名单制载入判据（清单 INFO，拒绝名单里的进程载入才算失败）。
      $holdersR9 = @(Get-UmdHolders)
      $denyR9 = Get-DenylistNames $Package
      $deniedR9 = @(Get-DeniedHolders $holdersR9 $denyR9)
      $okR9 = if ($null -eq $vR9.Ok) { $null } else { $vR9.Ok -and $okGpu -and $deniedR9.Count -eq 0 }
      Record 'T4b-R9' 'resident restore: still the persistent GPU display, GPU Display OK, DriverVersion == package, no denylisted process holds rk3588gpu_umd.dll' $okR9 ("$($vR9.Note); no device is enabled or restarted and dwm is not restarted; $(Format-DevState $stR9); sources (INFO only, 0 on the board): $srcR9; holders (INFO, the denylist decides): $(if ($holdersR9.Count) { $holdersR9 -join ', ' } else { 'none' }); denylisted holders (FAIL if any): $(if ($deniedR9.Count) { $deniedR9 -join ', ' } else { 'none' }); $($denyR9.Note) -> resident-R9-display-state.txt / resident-R9-enum.txt")
    } catch {
      Record 'T4b-R9' 'resident restore threw' $false $_.Exception.Message
    }
  }
  Record '-' 'summary' $null ("files in $baseDir")
  Show-Table
  Say ''
  $rv = Get-RunVerdict $script:Fails $script:StopReason
  foreach ($l in $rv.Lines) { Say $l }
  Say "summary: $summaryPath"
  exit $rv.Exit
}
