# build.ps1：电脑上编 rk3588gpu（render-only 双变体 wddm/mcdm，接口级别由 -DdiLevel 选，缺省 3.0，
#   ARM64 Release，/W4 /WX），测试签名 .sys → inf2cat
#   → 签 .cat，打包到 out\<时间>\{wddm,mcdm}\ 并写 SHA256SUMS。
#   盖章后的 INF 各过一次 infverif：本项目的 INF 用 /w（通用驱动的要求），社区驱动的 INF 用缺省模式，不过就停。
#   旧显示路径已退役：不编、不出 disp\；idd\ 缺省编并放进（-NoIdd 才不带）。
#   带采集驱动：hdmirx\rk3588hdmirx.vcxproj（AVStream 小端口，WDM + ks.lib）编进 hdmirx\（sys + 盖章
#   INF + cat），与两个 GPU 变体同一版本号、同一证书、同一份 infverif 模式表；板上由 install-resident.ps1 安装。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-PKG-BUILD
<#
.SYNOPSIS
  驱动包构建（WDDM 双变体 wddm/mcdm；不带 disp\）。不碰板子、不下载、不安装。

.DESCRIPTION
  1. 先跑主机自测，不过就停（-SkipTest 跳过）。缺省运行 test\run-changed.ps1 -Skip tool,check：按相对 main 的改动
     选出编译检查与主机自测，工具自测与文档检查不运行（合入前由主机测试 tools\ci\host-ci.py 运行），没有选中的项时结果行写 nothing to run；
     -FullTest 或工作树里没有 run-changed.ps1 时运行整套 test\run.ps1。
     -TestSincePass、-CachedSelfTest 改写第 1 步的起点与是否复用结果缓存，见各自的 .PARAMETER 说明。
  2. 64 位 MSBuild 编两遍：都编 driver\rk3588gpu.vcxproj /t:Build /p:Configuration=Release /p:Platform=ARM64
     /p:SignMode=Off /p:SpectreMitigation=false /p:Rk3588GpuVersion=<版本> /p:RkgDdiLevel=<-DdiLevel，缺省 30>，
     外加 /p:RkgMcdm=0（→ wddm\）与
     /p:RkgMcdm=1（→ mcdm\，RKG_MCDM=1、OutDir Release-Mcdm\）；日志 logs\build\<时间>\build-arm64{,-mcdm}.log；
     两个变体都要求 0 错误 0 警告。缺省 /t:Build 增量编译，-Clean 改用 /t:Rebuild 全量。
     采集驱动 hdmirx\rk3588hdmirx.vcxproj 与输入音频驱动 hdmirxaud\rk3588hdmirxaud.vcxproj 同样用 /t:Build（-Clean 时
     /t:Rebuild）。版本号只经 MSBuild 属性（/p:Rk3588GpuVersion、/p:Rk3588HdmiRxVersion、/p:Rk3588HdmiRxAudVersion）
     传入，不进 C 的编译命令行：工程用它编 .rc 的版本资源，并在编译之前写中间目录里的生成版本头（GPU 驱动与采集驱动；
     内容不变时不写），只有报告版本的源文件包含生成头，版本号变化只重编这几个源文件与 .rc。
     每个工程编完核对版本：.sys 的 FileVersion 等于本次版本号；GPU 驱动两个变体与采集驱动的 .sys 里以 NUL 结尾的
     ASCII 版本串只有本次版本号一个（Test-DriverVersion）。不符就停。
  构建名额：第 1 步之前取全机构建名额（tools\lib\build-queue.ps1），脚本结束（含失败、Ctrl+C）时释放。
     本脚本调用的 idd\build.ps1、umdfwd\build-umdfwd.ps1 等子构建见到 RK_BUILD_QUEUE_HELD=1 就不再取名额。
  3. INF 盖章（两份）：DriverVer = <前一天的日期 MM/dd/yyyy>,<版本>（inf2cat 按 UTC 比较，日本时间 0–9 点用
     当天会报"在未来"，所以写前一天）。<版本> 的第一段是 WDDM 版本号，见 -Version。
  4. 每个变体目录：拷 .sys + 盖章 INF + 固件 firmware\mali_csffw.bin（INF CopyFiles 装
     %12%\rk3588gpu\）+（wddm 带 ICD 三件：vulkan_panfrost.dll、
     libgallium_wgl.dll、panfrost_icd.aarch64.json——DriverStore 版，library_path 改写为 .\vulkan_panfrost.dll；
     整套多架构件：两个注册名是 ARM64X DLL（带代码的垫片——第一次调用时按视图
     装同目录实体：原生视图装 *_arm64、ARM64EC 视图装 *_x64；系统加载器标志 0 下纯转发解析不到），
     另收 ARM64 / x64 / x86 三份实体与 x86 ICD 清单 panfrost_icd.i686.json（library_path 改写为
     .\vulkan_panfrost_x86.dll，32 位进程按 INF 的四个 *Wow 值直接装 x86 实体）；
     wddm 的 INF 把它们装进 %13%，inf2cat 之前放好，根 SHA256SUMS 自然含它们）
     wddm 另带 Linux 来宾的 ICD 载荷 libvulkan_panfrost.so 与 panfrost_icd.linux.aarch64.json
     （取自 out\linux-aarch64\，清单原样用构建时的绝对路径 /usr/lib/libvulkan_panfrost.so；INF 只当普通文件
     拷进 %13%，不登记任何值；缺件或 ELF 机器类型不是 AArch64 就停）；out\linux-aarch64\gl\ 在时另带来宾的
     GL 载荷（gl\ 下的 libEGL.so.1、libGLESv2.so.2、libgallium-<mesa 版本>.so 与 tests\glprobe-linux，同样只当
     普通文件；INF 里注释带 "Linux guest GL payload" 的文件名须与产物逐个相同，否则停；gl\ 不在时盖章去掉这些行，
     出包与不带 GL 时相同）
     → infverif（本项目的 INF 用 /w；社区驱动的 INF 用缺省模式，它把 .sys 装进 DIRID 12）→ signtool 签 .sys
     → inf2cat /os:Server10_arm64 → 签 .cat → 导出 rock5t-driver-test.cer（共享，放包根）。
  5. SSDT：调 B2 的 tools\build-ssdt.ps1（iasl，WSL Ubuntu-24.04）编 acpi\gpu0-ssdt.asl，把带音频节点的表作为
     ACPITABL.DAT、不带音频节点的表作为 ACPITABL-no-audio.DAT，连同源文件、反汇编、构建日志放进包根
     （-SkipSsdt 跳过；脚本或源文件不存在时只警告）。只在输入变化时调脚本：输入是 acpi\gpu0-ssdt.asl 与
     tools\build-ssdt.ps1 的 SHA256 和 WSL 发行版名，连同生成时两份表的 SHA256 记在产物目录 driver\build\ssdt\inputs.txt；
     输入与本次相同、两份表都在且哈希与记下的相同、且没给 -Clean 时复用上次的产物，结果行写 ok (inputs unchanged, reused)。
  6. 先直接调 tools\build-kmtprobe.ps1（arm64 + x64，/W4 /WX 0 警告；退出码非 0 就停，日志 build-kmtprobe.txt；
     由脚本保证先编探针，包里不会混进旧 ABI 的探针），再调 tools\build-kmtsmoke.ps1
     （同样双架构 0 警告、失败即停，日志 build-kmtsmoke.txt；提交链冒烟/压力工具进包），然后把板上脚本 tools\install-gpu.ps1、
     uninstall-gpu.ps1、gpudiag.ps1、hrxdiag.ps1、run-stage0.ps1、recover.sh、recover-disable-mcdm.sh、run-stage2-t4a.ps1、run-stage2-t4b-mem.ps1、
     out\kmtprobe\kmtprobe-arm64.exe 与 out\kmtsmoke\kmtsmoke-arm64.exe 放进包（缺任何一件即停，见 Get-MissingBoardFilesStop）。
     HDMI 输入的开发板判据脚本 tools\board\hrx-check.ps1 与它的 Edge 测试页 tools\board\hrx-capture.html 进包根；
     out\wasrec\wasrec-arm64.exe（tools\board\build-wasrec.ps1 编出，出包不编）在时进包根，不在时出包停。
     另把 mesa\tests\out\<arch>\d3d9probe.exe 三架构进包：ARM64 放包根，x64 / x86 放 probe-x64\ /
     probe-x86\（各核 PE 机器类型；缺了出包停）。
     硬件视频的回归另把 vdecprobe.exe 三架构（同上：ARM64 包根，x64 / x86 在 probe-x64\ / probe-x86\）、
     vencprobe.exe（ARM64，包根）与 tools\board\vid-regress.ps1（包根）放进包；探针缺了出包停，
     build-info.txt 另记 probe vdec、probe venc 两行哈希。
     另把 mesa\tests\out\arm64\opmprobe.exe 放进包根（回退验证的板上步骤用它；缺了整次失败，
     失败行写期望路径，不静默跳过）。
     -Probes、-ProbesX86 给出的探针名单里其余的程序也进包（ARM64 包根、x64 / x86 在 probe-x64\ / probe-x86\），
     缺产物整次失败，见这两个参数的说明。
     拷完之后逐份核对包里每一份 .sh 没有 CR 字节（含子目录）：有 CR 时整次生成驱动包失败，失败行写文件名与第一处 CR 的行号，
     不在生成驱动包时转换换行。工作区的 core.autocrlf 为 true 时，仓库里标 eol=lf 的 .sh 在工作区是 CRLF，git 按换行规则
     比对不报改动，脚本照原样进包，板上 sh 读到行尾的 CR 就报 set: Illegal option。
  7. 包根放 LICENSE、THIRD-PARTY-NOTICES.md 与英文版 THIRD-PARTY-NOTICES.en.md、LICENSES\（中英两份清单各自与许可正文一一对应，否则停）；
     build-info.txt（首行写包描述，第 2 行写回退包目录；version 行之后每个组件一行 component <名> <内容标识> <说明>，
     install-resident.ps1 按它判断哪些组件不用再装，组件与源码路径的对应见脚本里的组件表；组件行之后一行
     commit gpu-win <头> 与每个不同的 mesa 头一行 commit mesa <头> <架构,…>（D3D10/11 用户态驱动那一份），再按用户态
     组件各写 commit mesa-of <组件> <头> <架构,…>，对应的树有未提交的改动时行末写 dirty，板上读数按这些行判断是否
     出自当前代码；另记 kmtprobe / kmtsmoke 两组 exe 的 sha256）、
     SHA256SUMS（"<小写哈希>  <相对路径>"，含 wddm\ mcdm\ 子目录），复制一份到 logs\build\<时间>\。
  8. mesa\package.ps1 的 PanVK ICD 包打进包根的 vulkan\ 子目录。包定位在步骤 2b，缺包或
     带 -NoVulkan 一律 Fail（只有 wddm 的 INF 把 ICD 件装进 %13%）。拷 install-vulkan.ps1、ICD JSON、
     build-info.txt 与该包自己的 SHA256SUMS（滤掉没拷的 pdb 行，install-vulkan.ps1 在板上核它；
     pdb 缺省不带，-VulkanPdb 才带）。两个注册名收 ARM64 实体（源为包内 *_arm64.dll，改名落地，
     过可解析性自检：machine AA64、导出不转发、依赖仅系统 DLL——install-vulkan.ps1 只拷六件，目录要自包含；
     多架构转发组只进 wddm\），再加 mesa\tests\out\arm64\ 的 vkmini.exe/vkcompute.exe/vkgfx.exe（缺了
     出包停）。build-info 记来源目录与其 build-info
     第 8 行（mesa HEAD；-Release 时换成公开来源的 mesa source 一行），vulkan 行列出实际拷进 vulkan\ 的 exe（run-vulkan-board.ps1 旧流程已退役，不打包，
     板上 Vulkan 验收 = run-stage2-t4b.ps1 的 Vulkan 轮）。
  9. 常驻配置：
     - wddm\ 另带 D3D UMD 与拒绝名单文件 rk_umd_deny.txt（缺省放行，本脚本生成；缺省只有注释头，
       不拦任何进程）；rk3588gpu.inf 把它们
       装进 %13% 并把 UserModeDriverName 写成 %13%\rk3588gpu_umd.dll 的全路径。
     - UMD 是三件：rk3588gpu_umd.dll = ARM64X 垫片 DLL（带代码的垫片；umdfwd\build-umdfwd.ps1
       每次现编，版本资源由 -FileVersion 盖成包版本，与 INF 的 DriverVer 相同），原生 ARM64 进程（dwm 等）按全路径装 rk3588gpu_umd_arm64.dll，x64 仿真进程装
       rk3588gpu_umd_x64.dll。两份真 UMD 是 mesa 编好的件（不在这里编）：-UmdDll = ARM64 那份（缺省 mesa\out 下最新的
       yyyyMMdd-HHmmss-x4umd\arm64\rk3588gpu_umd.dll），-UmdX64Dll = x64 那份（缺省最新的 *-x4umd\x64\rk3588gpu_umd_x64.dll，
       mesa\x4-panfrost.ps1 -D3d10umd -Arch x64 出）。build-umdfwd 核两份导出逐条相同、垫片两个视图各 49 个导出全在本模块、
       PC 上演一遍同目录实体装载与"实体缺失时回失败值"的负例，不过就停；两份的 source.txt（mesa 提交）不同只警告。
       包根另放 umdfwd\（fwdcheck-arm64.exe、fwdcheck-x64.exe、shimcheck-arm64.exe、shimcheck-x64.exe、peview.ps1、
       umd-mods.ps1：板上只读核对用）。build-info 记三件的 SHA256 与来源。
     - wddm\ 另带 32 位 x86 UMD rk3588gpu_umd_x86.dll（INF 把 UserModeDriverNameWow 指向 %13% 里的它，WoW64 下的
       32 位进程直接装它，不经转发 DLL）：-UmdX86Dll 给（缺省 mesa\out 下最新的 *-x4umd\x86\rk3588gpu_umd_x86.dll，
       mesa\x4-panfrost.ps1 -D3d10umd -Arch x86 出；找不到就停，不出不带 x86 的包——INF 的 CopyFiles 写死了它）。
       本脚本核它是 x86 PE（0x14C）、dumpbin /exports 的导出名与 ARM64 UMD 逐条相同，source.txt 的提交与 ARM64 那份不同只警告；
       build-info 记它的 SHA256 与来源。另调 mesa\tests\d3d11probe\build-x86.ps1 现编 x86 版 d3d11probe（失败即停），
       放进包根 probe-x86\d3d11probe.exe（exe 名不改：UMD 内置放行只认 d3d11probe.exe）；ARM64 版从
       mesa\tests\out\arm64\ 取，放进包根 d3d11probe.exe（板上切片与判据文件按驱动目录取 {probe}\d3d11probe.exe），
       缺了出包停。
     - 调 idd\build.ps1 -Version <同一版本>（给了 -Clean 时一并传下去）编 IDD，把它的整包（idd\{dll,inf,cat}、install-idd.ps1 等、
       自己的 SHA256SUMS）原样拷进本包的 idd\ 子目录（板上 install-idd.ps1 -PackageDir <包>\idd 直接用）。
       缺省就编（虚拟显示器随包装上、新建的设备缺省启用，install-resident.ps1 装）；-NoIdd 不带。
     - 包根另放 install-resident.ps1（常驻配置的安装 / 覆盖升级入口）与 resident-recover.ps1（不卸载的恢复手段）。
  10. OpenCL（rusticl）：mesa\package-opencl.ps1 的包（*-clpkg）带 ARM64X 垫片 RusticlOpenCL.dll、三份实体与三个
      clprobe。垫片与三份实体拷进 wddm\（rk3588gpu.inf 的 CopyFiles 把它们装进 %13%，OpenCLDriverName /
      OpenCLDriverNameWow 写在同一个软件键段），inf2cat 之前放好；三个 clprobe 放包根 opencl\。INF 写死了这些文件，
      包缺一件、或有一件与 OpenCL 包自己的 SHA256SUMS 不符就停（-OpenClPkg 另指一个包）。驱动包不带 Khronos ICD 加载器：系统自带（System32 是 ARM64X，
      SysWOW64 是 x86），INF 不往这两个目录复制文件。包内核对：垫片两个视图（Test-ShimDll）、实体机器类型、
      x86 实体的导出与 ARM64 实体逐条相同、wddm\ 里没有 OpenCL.dll；打进 wddm\ 的四件与三个探针各记大小。
  11. 档位（-Profile）：release 是完整的包，即上面各步。dev 是日常上板用的瘦身包，档位表（脚本里的 $ProfileParts）
      各部分缺省不带，-PkgInclude 点名该部分或它的带入组件时才带：
      - opencl：不定位 OpenCL 包，wddm\ 不带四件、包根没有 opencl\；盖章的 INF 去掉四件在两节里的行与两个 OpenCL
        注册值，另加一节 DelReg 删除旧包写下的这两个值（覆盖安装保留旧的 AddReg 值，留下的值指向旧包的目录）。
      - linux：wddm\ 不带 Linux 来宾的 ICD 与 GL 载荷，INF 去掉它们的行；包根不带 vkcompute-linux。
      - mcdm：不编、不出 mcdm\ 变体。
      dev 另把 vulkan\ 里两个注册名的 DLL 建成 wddm\ 同一份实体的 NTFS 硬链接，不再各存一份；文件内容与 release 相同。
      build-info.txt 的 profile 一行写档位、带上的部分与不带的部分。
  12. 硬件 MJPEG 解码 MFT 随包，两档都带，不设开关（模块文档 docs\video\encode\mjpeg-mft\）：mft\build-mft.ps1
      现编三架构实体、文件版本盖成包版本，umdfwd\build-umdfwd.ps1 -Kind mft 出 ARM64X 垫片，四个文件拷进
      wddm\；driver\rk3588gpu.inf 的 [SourceDisksFiles]、[Gpu_CopyFiles] 与 [Gpu_Device.NT] 已写死它们与两节
      注册，本脚本不改写 INF。包根与 probe-x64\、probe-x86\ 各放一份 mjpgprobe.exe（缺一份即停）。本 MFT 只经
      D3D11 视频接口工作，与本包的 D3D12 驱动无关。硬件编码 MFT 仍由 -WithHmft 选。

.PARAMETER Version
  a.b.c.d，各段 ≤ 65535 且无前导 0；缺省 <DdiLevel>.<yy>.<MMdd>.<HHmm>（例如 30.26.1215.1830），第二段是两位年份，
  后两段是月日与时分（跨年单调递增）。第一段是 -DdiLevel 给出的 WDDM 版本号（接口级别 30 为 30）；显式给出
  -Version 时四段各不超过 65535、无前导 0 且第一段与 -DdiLevel 一致（第二段允许非 0 或 0，兼容旧格式）。
  INF 注册的用户态驱动 DLL 的文件版本同步盖成同一版本号。第一段与 -DdiLevel 不一致时在脚本开头就停。
  驱动在 GET_STATE 和第一行日志里报告它。
.PARAMETER SkipSsdt
  不编 SSDT。
.PARAMETER SkipTest
  不跑主机自测（test\run-changed.ps1 与 test\run.ps1 都不跑）。
.PARAMETER FullTest
  第 1 步运行整套 test\run.ps1，不按改动选测。与 -SkipTest 同给时 -SkipTest 优先。
.PARAMETER TestSincePass
  第 1 步的 test\run-changed.ps1 改以"上一次自测通过的提交"为起点选测，不以 main 为起点。
  起点取自通过记录 test\out\selftest-pass.txt 的 head 一行。该记录只由本脚本写：run-changed.ps1 通过、
  且当时工作区没有改动与未跟踪的文件（driver\gpuversion.h 除外）时，记下当时的 HEAD 与跳过的类（skip 一行）。
  通过记录不存在、跳过的类与本次不同（含没有 skip 一行的旧记录）、记的提交不在仓库里、或不是当前 HEAD 的祖先时，
  起点退回 main，标题行写明原因。
  依据：run-changed.ps1 按改动的文件选测；一项测试的输入自上次通过后没有改动时，重跑的结果与上次相同。
  打包工作树长期不合入 main 时，相对 main 的改动覆盖全部测试项，每一包都整套重跑；本开关只重跑
  上一次通过之后的提交涉及的项。编译器、SDK 等工具有变动时不要给本开关，按相对 main 整套运行一次。
  与 -FullTest 或 -SkipTest 同给时不起作用。
.PARAMETER CachedSelfTest
  第 1 步先查主机测试的结果缓存（tools\ci\host-ci.py 的 tmp\ci-host\cache.json）：这次选中的项（build 与 host 两类）
  都在上一次主机测试里以逐字节相同的输入 PASS 过时不重跑，标题行与 build-info 的 self-test 一行写出处（哪个运行
  目录）。缓存不存在、有一项对不上或探不到工具版本行时照跑。只在按改动选测时查：-FullTest 跑整套，范围与主机测试的
  选测不同。与 -SkipTest 不同，命中不写 UNVERIFIED.txt：同样的输入已经在主机测试里跑过了。
  指纹的组成见 tools/ci/host-ci.py 的文件头"结果缓存"；tools\pkg\build-total.sh 的 pkg 段总是带上本开关。
.PARAMETER VulkanPkg
  mesa ICD 包目录（mesa\package.ps1 的输出，含 SHA256SUMS + install-vulkan.ps1）；缺省 = mesa\out 下最新的
  yyyyMMdd-HHmmss 目录。给了但不存在 / 没有 SHA256SUMS → 停。还必须是多架构包
  （-WithGl -WithX64 -WithX86 出的）：rk3588gpu.inf 的 CopyFiles 写死了三架构实体、i686 清单与转发 DLL，
  缺一件就停，不出老式纯 ARM64 ICD 的包。
.PARAMETER NoVulkan
  不支持：wddm 的 INF 携带 ICD 三件（%13%），不带 vulkan 出不了包，给了即 Fail。
.PARAMETER VulkanPdb
  连 vulkan_panfrost.pdb（约 31 MB）一起拷进 vulkan\（缺省不带）。
.PARAMETER OpenClPkg
  mesa\package-opencl.ps1 的 OpenCL 包目录（含 RusticlOpenCL.dll、三份实体、三个 clprobe 与 SHA256SUMS）；
  缺省 = mesa\out 下名字形如 yyyyMMdd-HHmmss-clpkg 的最新目录。给了的或取到的包没有 SHA256SUMS / 缺件 / 收的七件
  有一件与 SHA256SUMS 不符 → 停：
  rk3588gpu.inf 的 CopyFiles 写死了垫片与三份实体，OpenCLDriverName / OpenCLDriverNameWow 名字也是固定的。
.PARAMETER UmdDll
  wddm\ 带的 ARM64 D3D UMD（打包成 wddm\rk3588gpu_umd_arm64.dll）。可给 dll 文件（rk3588gpu_umd.dll 或
  rk3588gpu_umd_arm64.dll）、含它的目录，或 mesa\out\<时间>-x4umd 目录（取其 arm64\rk3588gpu_umd.dll）；
  缺省 = mesa\out 下名字形如 yyyyMMdd-HHmmss-x4umd、含 arm64\rk3588gpu_umd.dll 的最新目录。找不到 / 不是 ARM64 PE → 停。
.PARAMETER UmdX64Dll
  x64 D3D UMD（打包成 wddm\rk3588gpu_umd_x64.dll，ARM64X 垫片的 x64 视图按全路径装它）。可给 dll 文件
  （rk3588gpu_umd_x64.dll）、含它的目录，或 mesa\out\<时间>-x4umd 目录（取其 x64\rk3588gpu_umd_x64.dll）；
  缺省 = mesa\out 下名字形如 yyyyMMdd-HHmmss-x4umd、含 x64\rk3588gpu_umd_x64.dll 的最新目录。找不到 / 不是 x64 PE → 停。
.PARAMETER UmdX86Dll
  32 位 x86 D3D UMD（打包成 wddm\rk3588gpu_umd_x86.dll，INF 的 UserModeDriverNameWow 指向它）。可给 dll 文件
  （rk3588gpu_umd_x86.dll）、含它的目录，或 mesa\out\<时间>-x4umd 目录（取其 x86\rk3588gpu_umd_x86.dll）；
  缺省 = mesa\out 下名字形如 yyyyMMdd-HHmmss-x4umd、含 x86\rk3588gpu_umd_x86.dll 的最新目录。找不到 / 不是 x86 PE /
  导出名与 ARM64 UMD 不同 → 停（不出不带 x86 UMD 的包）。
.PARAMETER Pl330Dir
  补丁版 `pl330dma`（维护者 fork Meari-Prototype/Rockchip-Windows-Drivers 的 rock5t 分支编出的）随包。给目录
  `build\ARM64\Release\Output\pl330dma`（`.sys`、`.inf`；缺一件或缺 LICENSE.txt → 停）；打包进包的
  `pl330dma\`：INF 按本包版本重新盖章、第 4 步重新 inf2cat 并用本项目的测试证书签名，并带上源码树
  的 LICENSE.txt（Apache-2.0）。不给时不打包，写一行说明，不算失败（板上保留已装的社区 pl330dma）。
.PARAMETER RkI2cDir
  补丁版 `rk3xi2c` 随包。给目录 `build\ARM64\Release\Output\rk3xi2c`（`.sys`、`.inf`，缺一件即停）。
  打包进 `rk3xi2c\`：INF 按本包版本盖章，重新生成目录文件并签名，附带 LICENSE.txt（缺失即停）。
  不给时不打包，板上保留已装的社区 rk3xi2c。
  -Pl330Dir、-RkI2cDir 给了哪个，build-info.txt 就记哪个驱动的一行：包内签名后 .sys 的 SHA256、补丁所在分支、
  补丁的说明与来源目录；没给的驱动没有这一行。
.PARAMETER NoIdd
  不给时编 IDD 并放进 idd\；给 -NoIdd 才不带（设备随包装上、缺省停用，由 install-resident.ps1 装）。
.PARAMETER ApiValidate
  生成驱动包之后对包内的全部用户态 DLL 运行 ApiValidator（tools\check-apivalidator.ps1）：按 PE 头的机器类型
  分架构各调用一次，按例外表判定，日志写包目录的 logs\，末行 APIVALIDATOR PASS / FAIL，失败即停。
  不给时不运行，包与 build-info.txt 与没有本开关时逐字节相同；给了时 build-info.txt 增加一行 apivalidator。
  代价：整包一次约 5～8 分钟。
.PARAMETER WithD3d12
  已不再需要：驱动包总是带 D3D12 用户态驱动（模块文档 docs\d3d12\loading\build-load\）。wddm\ 带四件：
  rk3588gpu_umd12.dll（ARM64X 垫片，本次运行由 umdfwd\build-umdfwd.ps1 -Kind d3d12 从 umdfwd\d3d12shim.c 现编）
  与 mesa -D3d12 档的三份实体 rk3588gpu_umd12_arm64.dll / _x64.dll / _x86.dll。driver\rk3588gpu.inf 把它们列进
  [SourceDisksFiles] 与 [Gpu_CopyFiles]，并把 %13%\rk3588gpu_umd12.dll 注册为 UserModeDriverName 第 4 项、
  %13%\rk3588gpu_umd12_x86.dll 注册为 UserModeDriverNameWow 第 4 项（32 位进程直接装载 x86 实体，不经垫片）。
  三个架构的 d3d12probe.exe 进包（ARM64 在包根、x64 与 x86 在 probe-x64\ 与 probe-x86\；缺了出包停），
  同一处另放 d3d12probe-agility.exe 与 D3D12\D3D12Core.dll（Agility SDK 运行时，取自外部源码根下 ms-agility-sdk\
  的 nupkg，见 docs\d3d12\loading\versions\design.md；外部源码根优先读环境变量 RK3588GPU_EXT_SRC，不设时取仓库
  相邻目录 ..\ext-src）。给了本开关只写一行说明它已不再需要，不改别的内容。
.PARAMETER D3d12Dll
  ARM64 实体（mesa\build.ps1 -Arch arm64 -D3d12 的产物 rk3588gpu_umd12.dll）。可给文件、含它的目录，或
  mesa\out\<时间>-d3d12 目录（取其 arm64\rk3588gpu_umd12.dll）；缺省 = mesa\out 下名字形如
  yyyyMMdd-HHmmss-d3d12 的最新目录。找不到 / 不是 ARM64 PE → 停。
.PARAMETER D3d12X64Dll
  x64 实体（mesa\build.ps1 -Arch x64 -D3d12 的产物）。可给文件、含它的目录，或
  mesa\out\<时间>-d3d12 目录（取其 x64\rk3588gpu_umd12.dll）；缺省同 -D3d12Dll 的口径。找不到 /
  不是 x64 PE → 停。三份实体的 source.txt 提交不同只警告（同 D3D UMD 的口径）。
.PARAMETER D3d12X86Dll
  x86 实体（mesa\build.ps1 -Arch x86 -D3d12 的产物，包内名 rk3588gpu_umd12_x86.dll，注册为
  UserModeDriverNameWow 的第 4 项）。可给文件、含它的目录，或 mesa\out\<时间>-d3d12 目录（取其
  x86\rk3588gpu_umd12.dll）；缺省同 -D3d12Dll 的口径。找不到 / 不是 x86 PE / 导出与 ARM64 实体不同 → 停。
.PARAMETER WithHmft
  硬件编码 MFT 随包（模块文档 docs\video\encode\registration\）：wddm\ 另带八个文件——每种编码（h264、hevc）
  一个 ARM64X 垫片 rk3588gpu_hmft_<codec>.dll（本次运行由 build-umdfwd.ps1 -Kind mft 从 umdfwd\mftshim.c 构建）、
  上游 MFT 的两份实体 rk3588gpu_hmft_<codec>_arm64.dll / _x64.dll 与 32 位实体 rk3588gpu_hmft_<codec>_x86.dll
  （不经垫片，32 位进程装不进 ARM64X 映像），并把盖章的 INF 改写五处：
  [SourceDisksFiles] 与 [Gpu_CopyFiles] 各加八行、[Gpu_Device.NT] 加一行 AddReg 引用 $hmftRegSections 选定的
  两节（64 位与 32 位视图用同一份变换键，32 位一节只写 32 位 COM 类）并删去缺省包删除 MFT 注册用的 DelReg 一行、
  文件末尾追加这两节（取自 driver\rk3588gpu-hmft-addreg.inf）。同时把 hmftprobe.exe、hmftenc.exe
  放进包（ARM64 版在包根、x64 版在 probe-x64\、x86 版在 probe-x86\，缺一份即停止）。MFT 经 D3D12 用户态驱动
  使用编码核，本包总是带该驱动。不给本开关时以上都不发生；仓库里的 driver\rk3588gpu.inf 不改。
.PARAMETER HmftDir
  -WithHmft 的实体目录（mesa\build.ps1 -Hmft 的产物，arm64\、x64\ 与 x86\ 下各有 msh264enchmft.dll 与
  msh265enchmft.dll）；缺省 = mesa\out 下名字形如 yyyyMMdd-HHmmss-hmft 的最新目录。六份缺一份、机器类型不对、
  导出不是 5 个名字或同编码的各架构不同 → 停。各架构 source.txt 的提交不同只警告。
.PARAMETER DdiLevel
  接口级别，27、29、30、31、32 五档（2.8 不提供），缺省取包档位表里 base 档的级别（30，与板上出包用的级别一致）。
  透传成 /p:RkgDdiLevel；
  driver\rk3588gpu.vcxproj 据它定 DXGKDDI_INTERFACE_VERSION 与 RKG_DDI_LEVEL（driver\ddilevel.h 取后者）。
  上板二分用：同一组输入按级别各出一次包，看哪一级引入问题。
.PARAMETER Clean
  全量构建：两个驱动变体、采集驱动与输入音频驱动用 /t:Rebuild，并把 -Clean 传给 idd\build.ps1（它也用
  /t:Rebuild），SSDT 不论输入是否变化都重新生成。不给时增量。
.PARAMETER ComponentTableOnly
  只打印组件表：读 -ComponentPackage 给出的已出的包（out\<时间>），按本工作树的 HEAD 与工作区算出每个组件的内容标识，
  打印与 build-info.txt 相同的 component 行，再打印同样的 commit 行（本仓库取 -ComponentRef 或 HEAD，mesa 抄包里
  已有的 commit mesa 与 commit mesa-of 行，没有时不打印），末行 COMPONENTS: <n> component(s) ...，退出码 0。不构建、不取构建名额、
  不建目录、不写文件。包带社区驱动时另给 -Pl330Dir、-RkI2cDir，否则这两个组件的标识为 unknown。
.PARAMETER ComponentPackage
  -ComponentTableOnly 读的包目录。
.PARAMETER ComponentRef
  -ComponentTableOnly 的源码路径改取这个提交（分支名或提交号）的对象哈希，不看工作区：核对由别的提交出的包，
  例如按出包时的提交重算旧包的组件行，与它 build-info.txt 里记的逐行比较。不给时取 HEAD 与工作区。只能与
  -ComponentTableOnly 同给。
.PARAMETER Profile
  release（缺省）或 dev，见第 11 步。tools\pkg\build-total.sh 缺省传 dev。组件行的 Profile 选项与 build-info.txt
  的 profile 一行写 "<档位>:<带上的部分>" 与 "profile <档位>  parts <带上的部分>"。
.PARAMETER PkgInclude
  dev 档另带的部分：写部分名（opencl、linux、mcdm）或组件名（组件表里的名字，命中某部分的带入组件时带上该部分），
  逗号分隔。名字不在两张表里时停。release 档带全部部分，本参数只做名字核对。tools\pkg\build-total.sh 由环境变量
  PKG_INCLUDE 传入（不用 INCLUDE：那是 MSVC 的头文件搜索路径）。
.PARAMETER TablesJson
  只打印组件表与两张档位表的 JSON（tools\pkg\build-batch.py 读取：组件名、改动后要重编该组件的路径、包里的标志文件；
  各部分的带入组件与按 -Profile、-PkgInclude 是否带上；包档位表的档位名、接口级别与说明），退出码 0。不构建、不取
  构建名额、不建目录、不写文件。
.PARAMETER ListParts
  只打印按 -Profile、-PkgInclude 带上的部分名，每行一个，退出码 0（tools\pkg\build-total.sh 据此决定是否编 OpenCL、
  是否复制 Linux 来宾的产物）。不构建、不建目录、不写文件。
.PARAMETER Probes
  探针名单：逗号分隔的测试程序名（mesa\tests\build-tests.ps1 程序表里的名字），tools\pkg\build-total.sh 把 build 段
  交给 build-tests.ps1 的 PROBES 名单原样传入。名单里每个程序的 ARM64 版放包根、x64 版放 probe-x64\，与板上切片的
  {probe}（arm64 是包目录，其余架构是包目录下的 probe-<架构>）一致；本脚本固定放进包的探针（第 6 步列出的）已在
  包里时不重复复制。名单里的程序在 mesa\tests\out\<架构>\ 下没有产物（<程序>.exe，DLL 形式的程序是 <程序>.dll）时
  停止，失败行写程序、架构与目录：切片按 {probe}\<程序> 运行它，缺件的包上板后这些切片一次也运行不了。
  不给时只放固定的那些探针。
.PARAMETER ProbesX86
  x86 的探针名单（build-total.sh 的 PROBES_X86），放 probe-x86\；缺产物时同样停止。
.PARAMETER Release
  生成发布版驱动包（要求 -Profile release）：包里不放只给开发流程用的件（QUEUE-ONLY.txt、UNVERIFIED.txt、
  STALE-ARCHES.txt、MEASURE-ONLY.txt、build-ssdt.log、probe-x86\d3d11probe-build-info.txt），并把
  build-info.txt（含 vulkan\build-info.txt 与 idd\build-info.txt）与包内 logs\ 下的日志（-ApiValidate 的
  ApiValidator 日志）里的本机绝对路径改写成相对仓库的路径。PE 的调试目录只嵌 PDB 文件名：各构建入口（三个驱动
  与 IDD 的 vcxproj、mft\build-mft.ps1、mesa\tests\build-tests.ps1、d3d11probe\build-x86.ps1、
  tools\d12apps\build-d12-samples.ps1）链接时都加 /PDBALTPATH:%_PDB%，两档相同。
  mesa 的来源写公开提交：vulkan\build-info.txt 的 [source] 段不列开发分支的提交标题、补丁文件名与本机源码树和
  分支名，改写 mesa\mesa-source.txt 的公开仓库地址、分支、提交号、根树号与"由 mesa\fetch-mesa.ps1 取得对应
  源码"一行；包根 build-info.txt 的 mesa HEAD 一行换成 mesa source 一行（同样内容），umd12 一行不写内部工作项名。
  改写之前过 mesa 来源关卡（Get-MesaSourceGateVerdict）：包里各 mesa 组件构建时记下的提交（source.txt 与 mesa
  包 build-info 的 git 一行）都读得到；开发仓库（有 tools\release\mesa-sync.py）还要求它们彼此相同、构建时没有
  未提交的已跟踪改动，且等于清单的 commit（源码树就是 fetch-mesa 拉的公开树），或等于 mesa 仓库的
  refs/rk3588/public-synced 并且公开分支的头等于清单的 commit；公开仓库只要求每个提交等于清单的 commit 或是
  它的后代（是后代时来源说明另写一行本地提交）。不满足时在包根写 NOT-RELEASABLE.txt（原因与补救命令
  python -I tools/release/mesa-sync.py --mesa mesa/src/<dir> --source mesa/mesa-source.txt）并失败退出。
  出包的最后一步是隐私关卡：对包目录运行 tools\release\privacy-scan.py（--repo 为本仓库），报告写
  logs\build\<时间>\privacy-scan.txt。RESULT: PASS 时把结果行作为 privacy-scan 一行追加到 build-info.txt
  并重写 SHA256SUMS；有阻断项、脚本出错或没有结果行时在包根写 NOT-RELEASABLE.txt（结果行与报告位置）并失败
  退出。tools\release\ 不随公开仓库导出：工作树里没有该脚本时打印一行跳过说明，不失败。
  不给本开关时包的内容与行为不变。

.EXAMPLE
  pwsh -NoProfile -File tools\build.ps1
#>
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Version,
  [switch]$SkipSsdt,
  [switch]$SkipTest,
  [switch]$FullTest,
  [switch]$TestSincePass,   # run-changed.ps1 以上一次自测通过的提交为起点（test\out\selftest-pass.txt），不以 main 为起点
  [switch]$CachedSelfTest,  # 第 1 步先查主机测试的结果缓存（tmp\ci-host\cache.json），同一输入的项 PASS 过就不重跑
  [string]$VulkanPkg,
  [switch]$NoVulkan,
  [switch]$VulkanPdb,
  [string]$OpenClPkg,
  [string]$Pl330Dir,
  [string]$RkI2cDir,
  [string]$UmdDll,
  [string]$UmdX64Dll,
  [string]$UmdX86Dll,
  [switch]$WithD3d12,
  [string]$D3d12Dll,
  [string]$D3d12X64Dll,
  [string]$D3d12X86Dll,
  [switch]$WithHmft,
  [string]$HmftDir,
  [switch]$NoIdd,
  [switch]$ApiValidate,   # 生成驱动包之后对包内全部用户态 DLL 运行 ApiValidator，失败即停
  [string]$DdiLevel,   # 接口级别；不给时取 $DdiLevelDefault（即包档位表里 base 档的级别，3.0）
  [switch]$Clean,
  [switch]$ComponentTableOnly,   # 只打印组件表（build-info.txt 的 component 行）：读 -ComponentPackage 给出的包，不构建、不建目录
  [string]$ComponentPackage,
  # 参数名避开自动变量 $PROFILE，命令行仍写 -Profile
  [Alias('Profile')][ValidateSet('dev', 'release')][string]$PkgProfile = 'release',
  [string[]]$PkgInclude = @(),
  [switch]$TablesJson,   # 只打印组件表与档位表的 JSON，不构建
  [switch]$ListParts,    # 只打印本档位带上的部分名，不构建
  [string]$ComponentRef, # -ComponentTableOnly 的源码路径取这个提交的对象哈希（核对由别的提交出的包）
  # 探针名单（逗号分隔的 mesa\tests\build-tests.ps1 程序名，与 tools\pkg\build-total.sh 的 PROBES、PROBES_X86 同一份）：
  # 名单里的程序按板上 {probe} 的布局进包，没有产物时停，见 Add-ProbeList
  [string]$Probes = '',
  [string]$ProbesX86 = '',
  [string[]]$Only = @(),   # 只构建/打包列出的组件（组件表名，逗号分隔）；配合 -Overlay 走单组件叠加出包
  [switch]$Overlay,        # 叠加件快速出包（快-5）：只编/签 -Only 指定的组件，不变组件硬链接沿用，写 overlay-manifest.json
  [string]$BasePkg = '',   # -Overlay 可选基线包目录：未变文件从此目录硬链接沿用，不重编不重盖版本号
  [switch]$Release   # 发布版驱动包：排除开发流程用件并把 build-info.txt 里的本机绝对路径改写成相对仓库路径
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
. (Join-Path $PSScriptRoot 'env-dedup.ps1')
Merge-DuplicateEnvironment

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
# NuGet 包根优先读环境变量 RK3588GPU_NUGET_ROOT；不设时沿用仓库相邻目录 ..\if_re\packages。
$pkgs = if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath((Join-Path $root '..\if_re\packages')) }
$msbuild = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe'  # 必须 64 位
$signtool = "$pkgs\Microsoft.Windows.SDK.CPP.10.0.26100.1\c\bin\10.0.26100.0\x64\signtool.exe"
$inf2cat = "$pkgs\Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\bin\10.0.26100.0\x86\inf2cat.exe"
# 测试签名证书：日常开发包与 -Release 发布包分开用两张（12-20 维护者定）。发布包用专门的
# CN=rk3588gpu-win release test（tools\new-test-cert.ps1 -Subject 创建），两处都用 Cert:\CurrentUser\My 里的
# 代码签名证书，导出到包根的公钥证书文件名不变（安装脚本按包根的 .cer 临时信任）。
$certSubject = if ($Release) { 'CN=rk3588gpu-win release test' } else { 'CN=ROCK5T local driver test' }
$utf8 = [Text.UTF8Encoding]::new($false)
$script:PkgShaCache = @{}
function Get-FastSha256([string]$Path) {
  $fi = [IO.FileInfo]::new($Path)
  $ck = "$($fi.FullName)|$($fi.Length)|$($fi.LastWriteTimeUtc.Ticks)"
  if ($script:PkgShaCache.ContainsKey($ck)) { return $script:PkgShaCache[$ck] }
  $fs = [IO.File]::OpenRead($fi.FullName)
  try {
    $hex = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($fs)).ToLowerInvariant()
  } finally {
    $fs.Dispose()
  }
  $script:PkgShaCache[$ck] = $hex
  return $hex
}
function Copy-PkgFile([string]$Src, [string]$Dst) {
  $dstPath = if (Test-Path -LiteralPath $Dst -PathType Container) { Join-Path $Dst ([IO.Path]::GetFileName($Src)) } else { $Dst }
  # 只对只读大二进制建硬链接；.json/.inf/.txt/.sys/.cat 等可能被原地改写或签名的文件始终独立拷贝，防止经硬链接污染源目录。
  $ext = [IO.Path]::GetExtension($Src).ToLowerInvariant()
  if ($PkgProfile -eq 'dev' -and $env:GPUWIN_NO_HARDLINK -ne '1' -and $ext -in '.dll', '.pdb', '.so', '.exe') {
    if (Test-Path -LiteralPath $dstPath -PathType Leaf) { Remove-Item -LiteralPath $dstPath -Force }
    try {
      [void](New-Item -ItemType HardLink -Path $dstPath -Target $Src -ErrorAction Stop)
      return
    } catch { }
  }
  Copy-Item -LiteralPath $Src -Destination $dstPath -Force
}
# 只读/已签名未变件的硬链接复用（aux-cache 与 -Overlay 沿用基线包未变文件，不重盖版本号、不重签名）：
# 同一卷优先建 NTFS 硬链接（含 .sys/.cat/.inf/.dll），跨卷或禁硬链接时退回复制。
function Copy-PkgHardLink([string]$Src, [string]$Dst) {
  $dstPath = if (Test-Path -LiteralPath $Dst -PathType Container) { Join-Path $Dst ([IO.Path]::GetFileName($Src)) } else { $Dst }
  $dstParent = Split-Path -Parent $dstPath
  if ($dstParent -and -not (Test-Path -LiteralPath $dstParent -PathType Container)) { New-Item -ItemType Directory -Force $dstParent | Out-Null }
  if ($env:GPUWIN_NO_HARDLINK -ne '1') {
    if (Test-Path -LiteralPath $dstPath -PathType Leaf) { Remove-Item -LiteralPath $dstPath -Force }
    try {
      [void](New-Item -ItemType HardLink -Path $dstPath -Target $Src -ErrorAction Stop)
      return $true
    } catch { }
  }
  Copy-Item -LiteralPath $Src -Destination $dstPath -Force
  return $false
}
# 按接口级别隔离 GPU 驱动输出目录（Release-ddi30、Release-ddi32 及其 -Mcdm 变体，纯函数）：
# 与 driver\rk3588gpu.vcxproj 的 OutDir/IntDir 一致，base(30) 与 wddm32(32) 交替构建互不覆盖。
function Get-DriverSysPath([string]$RepoRoot, [string]$Level, [bool]$Mcdm = $false) {
  $sub = if ($Mcdm) { "Release-ddi${Level}-Mcdm" } else { "Release-ddi${Level}" }
  return (Join-Path $RepoRoot "driver\build\ARM64\$sub\rk3588gpu.sys")
}
# 校验并展开 -Only 组件清单（纯函数）：按逗号拆分去重并按组件表核对名字，未知组件即抛出。
function Resolve-BuildOnlyComponents([string[]]$OnlyNames, [object[]]$Table) {
  $flat = @($OnlyNames | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim().ToLowerInvariant() } | Where-Object { $_ })
  if (-not $flat.Count) { return @() }
  $known = @($Table | ForEach-Object { "$($_.Name)".ToLowerInvariant() })
  $bad = @($flat | Where-Object { $_ -notin $known })
  if ($bad.Count) {
    throw "-Only: unknown component(s) $($bad -join ', ') (known: $($known -join ', '))"
  }
  $uniq = [Collections.Generic.List[string]]::new()
  foreach ($c in $flat) { if (-not $uniq.Contains($c)) { $uniq.Add($c) } }
  return $uniq.ToArray()
}
# INF 去 DriverVer 规范化内容哈希（纯函数）：只在 INF 结构/条目或 infverif 模式变化时改变，
# 仅版本号/日期盖章变化时不重跑 infverif。
function Get-InfNormalizedHash([string]$InfText, [string[]]$ModeArgs) {
  $norm = ("$InfText" -replace "`r`n", "`n")
  $norm = [regex]::Replace($norm, '(?m)^[ \t]*DriverVer[ \t]*=.*$', 'DriverVer = <stamped>')
  $payload = "schema=1`nmode=" + (@($ModeArgs) -join ' ') + "`n" + $norm
  return [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($payload))).ToLowerInvariant()
}
function Test-InfVerifCache([string]$RepoRoot, [string]$InfName, [string]$Hash) {
  $cfile = Join-Path $RepoRoot "out\infverif-cache\$($InfName.ToLowerInvariant()).json"
  if (-not (Test-Path -LiteralPath $cfile -PathType Leaf)) { return $null }
  try {
    $obj = [IO.File]::ReadAllText($cfile, [Text.UTF8Encoding]::new($false)) | ConvertFrom-Json
    if ($obj -and "$($obj.schema)" -eq '1' -and "$($obj.hash)" -ceq $Hash -and "$($obj.result)") { return $obj }
  } catch { }
  return $null
}
function Save-InfVerifCache([string]$RepoRoot, [string]$InfName, [string]$Hash, [string]$ResultLine) {
  try {
    $cdir = Join-Path $RepoRoot 'out\infverif-cache'
    New-Item -ItemType Directory -Force $cdir | Out-Null
    $cfile = Join-Path $cdir "$($InfName.ToLowerInvariant()).json"
    $tmp = "$cfile.tmp.$PID"
    $obj = [ordered]@{ schema = 1; inf = $InfName; hash = $Hash; result = $ResultLine; time = (Get-Date).ToString('o') }
    [IO.File]::WriteAllText($tmp, ($obj | ConvertTo-Json -Depth 3), [Text.UTF8Encoding]::new($false))
    [IO.File]::Move($tmp, $cfile, $true)
  } catch { }
}
# 构造叠加件清单 overlay-manifest.json 的对象（纯函数）：供 sync-pkg -Mode overlay 与 board-run -Fast 读取。
function New-OverlayManifest {
  param(
    [string]$Version,
    [string]$BaseVersion,
    [string]$BasePkgPath,
    [string[]]$OnlyList,
    [string]$DdiLevel,
    [bool]$FormalConfig,
    [Collections.IDictionary]$Components,
    [Collections.IDictionary]$Commits,
    [string]$KmdSysSha = '',
    [string]$KmdBuildId = '',
    [string]$VkIcdJson = '',
    [object[]]$Files = @()
  )
  $m = [ordered]@{
    schema        = 1
    overlay       = $true
    version       = $Version
    base_version  = $BaseVersion
    base_pkg      = $BasePkgPath
    only          = @($OnlyList)
    ddi_level     = $DdiLevel
    formal_config = $FormalConfig
    components    = $Components
    commits       = $Commits
    files         = @($Files)
  }
  if ($KmdSysSha) { $m['kmd_sys_sha256'] = $KmdSysSha }
  if ($KmdBuildId) { $m['kmd_build_id'] = $KmdBuildId }
  if ($VkIcdJson) { $m['vk_icd_json'] = $VkIcdJson }
  return $m
}
function Get-AuxDriverCacheKey([string]$Name, [string[]]$RelPaths, [string]$CertThumb) {
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add("schema=1")
  $lines.Add("name=$Name")
  $lines.Add("cert=$CertThumb")
  foreach ($rp in @($RelPaths | Sort-Object)) {
    $full = Join-Path $root ($rp.Replace('/', '\'))
    if (Test-Path -LiteralPath $full -PathType Leaf) {
      $lines.Add("file $rp $(Get-FastSha256 $full)")
    } elseif (Test-Path -LiteralPath $full -PathType Container) {
      $files = @(Get-ChildItem -LiteralPath $full -File -Recurse | Where-Object {
        $relSub = $_.FullName.Substring($full.Length + 1).Replace('\', '/')
        $relSub -notmatch '(^|/)(build|out|obj|\.vs|x64|ARM64)/' -and $_.Extension -notin '.log', '.tlog', '.obj', '.pdb', '.idb', '.lastbuildstate'
      } | Sort-Object FullName)
      foreach ($f in $files) {
        $rel = $f.FullName.Substring($root.Length + 1).Replace('\', '/')
        $lines.Add("file $rel $(Get-FastSha256 $f.FullName)")
      }
    }
  }
  $raw = ($lines -join "`n") + "`n"
  return [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($utf8.GetBytes($raw))).ToLowerInvariant()
}
function Restore-AuxDriverCache([string]$Name, [string]$Key, [string]$DstDir) {
  $cdir = Join-Path $root "out\aux-cache\$Name"
  $sig = Join-Path $cdir 'sig.txt'
  $meta = Join-Path $cdir 'meta.json'
  $pay = Join-Path $cdir 'files'
  if (-not ((Test-Path -LiteralPath $sig -PathType Leaf) -and (Test-Path -LiteralPath $meta -PathType Leaf) -and (Test-Path -LiteralPath $pay -PathType Container))) { return $null }
  if (([IO.File]::ReadAllText($sig, $utf8)).Trim() -ne $Key) { return $null }
  $m = try { [IO.File]::ReadAllText($meta, $utf8) | ConvertFrom-Json } catch { return $null }
  $relFiles = @($m.files)
  if (-not $relFiles.Count) { return $null }
  foreach ($rf in $relFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $pay $rf) -PathType Leaf)) { return $null }
  }
  New-Item -ItemType Directory -Force $DstDir | Out-Null
  foreach ($rf in $relFiles) {
    $srcF = Join-Path $pay $rf
    $dstF = Join-Path $DstDir $rf
    $dstP = Split-Path -Parent $dstF
    if (-not (Test-Path -LiteralPath $dstP -PathType Container)) { New-Item -ItemType Directory -Force $dstP | Out-Null }
    [void](Copy-PkgHardLink $srcF $dstF)
  }
  return $m
}
function Save-AuxDriverCache([string]$Name, [string]$Key, [string]$SrcDir, [string]$Ver, [string[]]$IvLines, [string]$SrcDesc) {
  try {
    $cdir = Join-Path $root "out\aux-cache\$Name"
    $tmp = "$cdir.tmp.$PID.$([Guid]::NewGuid().ToString('N').Substring(0, 8))"
    $pay = Join-Path $tmp 'files'
    New-Item -ItemType Directory -Force $pay | Out-Null
    $base = [IO.Path]::GetFullPath($SrcDir).TrimEnd('\')
    $rels = [Collections.Generic.List[string]]::new()
    foreach ($f in @(Get-ChildItem -LiteralPath $base -File -Recurse | Sort-Object FullName)) {
      $rf = $f.FullName.Substring($base.Length + 1)
      $dstF = Join-Path $pay $rf
      $dstP = Split-Path -Parent $dstF
      if (-not (Test-Path -LiteralPath $dstP -PathType Container)) { New-Item -ItemType Directory -Force $dstP | Out-Null }
      Copy-Item -LiteralPath $f.FullName -Destination $dstF -Force
      $rels.Add($rf)
    }
    $metaObj = [ordered]@{ version = $Ver; infverif = @($IvLines); src = $SrcDesc; files = @($rels) }
    [IO.File]::WriteAllText((Join-Path $tmp 'meta.json'), ($metaObj | ConvertTo-Json -Depth 4), $utf8)
    [IO.File]::WriteAllText((Join-Path $tmp 'sig.txt'), "$Key`n", $utf8)
    if (Test-Path -LiteralPath $cdir) { Remove-Item -LiteralPath $cdir -Recurse -Force }
    Move-Item -LiteralPath $tmp -Destination $cdir -Force
  } catch {
    Say "WARNING: failed to save aux driver cache for ${Name}: $($_.Exception.Message)"
  }
}

$now = Get-Date
$stamp = $now.ToString('yyyyMMdd-HHmmss')
# 接口级别的缺省值只有这一处：包档位表 $PackageVariants 的 base 档取它，不给 -DdiLevel 时也取它。
# 板上出包一律用 3.0；缺省 2.9 时漏写参数的包以 WDDM 2.9 载入、回归失败。
$DdiLevelDefault = '30'
if (-not $DdiLevel) { $DdiLevel = $DdiLevelDefault }
# 级别只认五档。编不过比悄悄退回 27 好：上板二分时按错的级别出包会得出错结论。
if ($DdiLevel -notin @('27', '29', '30', '31', '32')) { throw "bad -DdiLevel '$DdiLevel' (27, 29, 30, 31 or 32; 2.8 is not provided)" }
# 版本号的第一段是 WDDM 版本号（接口级别 30 是 WDDM 3.0），第二段是两位年份，后两段是月日与时分，跨年单调递增。
# 显式传入 -Version 时核对四段各 ≤ 65535、无前导 0 且第一段等于 -DdiLevel，不再限定第二段为 0（兼容旧格式）。
if (-not $Version) { $Version = '{0}.{1}.{2}.{3}' -f $DdiLevel, [int]$now.ToString('yy'), [int]$now.ToString('MMdd'), [int]$now.ToString('HHmm') }
$parts = $Version.Split('.')
# 各段不带前导 0：.rc 的预处理与采集驱动的版本头把段当作 C 整数字面量，以 0 开头的按八进制读，FileVersion 与
# 驱动报告的版本会与 INF 的 DriverVer 不同。
if ($parts.Count -ne 4 -or ($parts | Where-Object { $_ -notmatch '^(0|[1-9]\d*)$' -or [int64]$_ -gt 65535 })) { throw "bad -Version '$Version' (a.b.c.d, each <= 65535, no leading zeros)" }
if ($parts[0] -ne $DdiLevel) {
  throw "bad -Version '$Version': the first part must be the WDDM version number of -DdiLevel $DdiLevel"
}
if ($HmftDir -and -not $WithHmft) { throw "-HmftDir '$HmftDir' is given without -WithHmft (it only selects the MFT entities for -WithHmft)" }
if ($Release -and $PkgProfile -eq 'dev') { throw '-Release requires -Profile release (a release package cannot use -Profile dev)' }
if ($Release -and ($Overlay -or @($Only).Count)) { throw '-Release cannot be combined with -Overlay or -Only (a release package must be a complete build)' }
if ($BasePkg -and -not $Overlay) { throw "-BasePkg '$BasePkg' only applies with -Overlay" }

# -Release 排除的只给开发流程用的件（不加 -Release 时以下各件照旧，包的内容不变）：
#   1. 包根开发流程标记文件：QUEUE-ONLY.txt（只供上板调度服务用的包）、UNVERIFIED.txt（跳过自测应急包）、
#      STALE-ARCHES.txt（dev 档沿用旧架构产物）、MEASURE-ONLY.txt（仅量耗时包）；
#   2. build-ssdt.log：SSDT 编译日志，含本机 Windows 与 WSL 绝对路径，非安装或运行所需；
#   3. probe-x86\d3d11probe-build-info.txt：x86 探针构建信息，含本机 WDK 与源码绝对路径，非安装或运行所需。
# 另外，-Release 把 build-info.txt（含 vulkan\build-info.txt 与 idd\build-info.txt）与包内 logs\ 的日志里的本机绝对
# 路径改写成相对仓库的路径，并同步更新子目录的 SHA256SUMS；mesa 的来源改写成公开提交（先过 mesa 来源关卡
# Get-MesaSourceGateVerdict）；出包末尾过隐私关卡（Get-PrivacyGateVerdict）。
$ReleaseExcludedMarkers = @('QUEUE-ONLY.txt', 'UNVERIFIED.txt', 'STALE-ARCHES.txt', 'MEASURE-ONLY.txt')

# -Release 的隐私关卡（纯函数）：按 tools\release\privacy-scan.py 的输出与退出码判定。退出码 0 且最后一行
# RESULT 是 PASS 时通过；退出码 1 且 RESULT 是 FAIL 是有阻断项；其余（2 = 目标或参数错、python 异常、没有 RESULT
# 行、退出码与 RESULT 对不上）都按不通过处理，不当作通过。返回 Ok、Line（RESULT 行原文，没有时为空）与 Why。
function Get-PrivacyGateVerdict([string[]]$Output, [int]$ExitCode) {
  $last = @($Output | Where-Object { "$_" -match '^RESULT: (PASS|FAIL) ' } | Select-Object -Last 1)
  $line = if ($last.Count) { "$($last[0])".Trim() } else { '' }
  if ($ExitCode -eq 0 -and $line -match '^RESULT: PASS ') {
    return [pscustomobject]@{ Ok = $true; Line = $line; Why = '' }
  }
  $why = if ($ExitCode -eq 1 -and $line -match '^RESULT: FAIL ') { "blocking findings ($line)" }
         elseif (-not $line) { "privacy-scan.py printed no RESULT line (exit $ExitCode)" }
         else { "privacy-scan.py exit $ExitCode does not match '$line'" }
  return [pscustomobject]@{ Ok = $false; Line = $line; Why = $why }
}

# -Release：把 build-info.txt 里的本机绝对路径改写成相对仓库的路径（兼容 \ 与 / 分隔符）。
function ConvertTo-ReleaseBuildInfo([string[]]$Lines, [string]$RepoRoot, [string]$PkgsRoot, [string[]]$ExtraRoots = @(), [object[]]$EnvRoots = @()) {
  $repoNorm = [IO.Path]::GetFullPath($RepoRoot).TrimEnd('\', '/')
  $parentNorm = Split-Path -Parent $repoNorm
  $pkgsNorm = if ($PkgsRoot) { [IO.Path]::GetFullPath($PkgsRoot).TrimEnd('\', '/') } else { '' }
  $pairs = [Collections.Generic.List[object]]::new()
  $addPair = {
    param([string]$Abs, [string]$Rel)
    if (-not $Abs) { return }
    $aWin = $Abs.Replace('/', '\').TrimEnd('\')
    $aPosix = $aWin.Replace('\', '/')
    $rWin = $Rel.Replace('/', '\')
    $rPosix = $Rel.Replace('\', '/')
    $pairs.Add([pscustomobject]@{ Abs = $aWin; Sep = '\'; Rel = $rWin; Len = $aWin.Length })
    if ($aPosix -cne $aWin) {
      $pairs.Add([pscustomobject]@{ Abs = $aPosix; Sep = '/'; Rel = $rPosix; Len = $aPosix.Length })
    }
  }
  & $addPair $repoNorm ''
  if ($parentNorm) { & $addPair $parentNorm '..' }
  if ($pkgsNorm -and -not $pkgsNorm.StartsWith($repoNorm, [StringComparison]::OrdinalIgnoreCase) -and
      (-not $parentNorm -or -not $pkgsNorm.StartsWith($parentNorm, [StringComparison]::OrdinalIgnoreCase))) {
    $relPkgs = [IO.Path]::GetRelativePath($repoNorm, $pkgsNorm)
    if ([IO.Path]::IsPathRooted($relPkgs)) { $relPkgs = '<RK3588GPU_NUGET_ROOT>' }
    & $addPair $pkgsNorm $relPkgs
  }
  foreach ($er in @($ExtraRoots | Where-Object { $_ })) {
    $eNorm = [IO.Path]::GetFullPath($er).TrimEnd('\', '/')
    if ($eNorm.StartsWith($repoNorm, [StringComparison]::OrdinalIgnoreCase)) { continue }
    if ($parentNorm -and $eNorm.StartsWith($parentNorm, [StringComparison]::OrdinalIgnoreCase)) { continue }
    $relEr = [IO.Path]::GetRelativePath($repoNorm, $eNorm)
    if ([IO.Path]::IsPathRooted($relEr)) { $relEr = Split-Path -Leaf $eNorm }
    & $addPair $eNorm $relEr
  }
  # 本机用户目录（临时目录、LOCALAPPDATA、用户目录）：测试的末行会带出这些路径，写成 %名%，不暴露用户名
  foreach ($ev in @($EnvRoots | Where-Object { $_ -and "$($_.Path)" })) {
    & $addPair ([IO.Path]::GetFullPath("$($ev.Path)").TrimEnd('\', '/')) "%$($ev.Name)%"
  }
  $sorted = @($pairs | Sort-Object Len -Descending)
  return @(foreach ($line in $Lines) {
    $s = "$line"
    foreach ($p in $sorted) {
      $esc = [regex]::Escape($p.Abs)
      $sepEsc = [regex]::Escape($p.Sep)
      $withSep = if ($p.Rel -eq '') { '' } else { $p.Rel + $p.Sep }
      $bare = if ($p.Rel -eq '') { '.' } else { $p.Rel }
      $s = [regex]::Replace($s, "(?i)$esc$sepEsc", { param($m) $withSep })
      $s = [regex]::Replace($s, "(?i)$esc(?![A-Za-z0-9_\\/-])", { param($m) $bare })
    }
    $s
  })
}

# -Release 的 mesa 来源清单（纯函数）：mesa\mesa-source.txt 的各行，每行 键=值，# 开头为注释（读法同 mesa\fetch-mesa.ps1）。
# 返回 Url、Branch、Commit、Tree、Dir 与 Why：url、branch、commit、tree、dir 缺项，提交号或根树号不是 40 位小写十六进制，
# 提交号仍是全零占位，或 dir 不是单层目录名时 Why 写原因（英文），否则为空串。
function Read-MesaSourceManifest([string[]]$Lines) {
  $kv = @{}
  foreach ($line in @($Lines)) {
    $t = "$line".Trim()
    if ($t -eq '' -or $t.StartsWith('#')) { continue }
    $i = $t.IndexOf('=')
    if ($i -lt 1) { continue }
    $kv[$t.Substring(0, $i).Trim()] = $t.Substring($i + 1).Trim()
  }
  $m = [pscustomobject]@{ Url = "$($kv['url'])"; Branch = "$($kv['branch'])"; Commit = "$($kv['commit'])"; Tree = "$($kv['tree'])"; Dir = "$($kv['dir'])"; Why = '' }
  $missing = @(foreach ($k in 'url', 'branch', 'commit', 'tree', 'dir') { if (-not $kv[$k]) { $k } })
  if ($missing.Count) { $m.Why = "mesa\mesa-source.txt has no $($missing -join ', ')" }
  elseif ($m.Commit -cnotmatch '^[0-9a-f]{40}$' -or $m.Commit -match '^0{40}$') { $m.Why = "mesa\mesa-source.txt commit '$($m.Commit)' is not a pinned 40-digit commit" }
  elseif ($m.Tree -cnotmatch '^[0-9a-f]{40}$') { $m.Why = "mesa\mesa-source.txt tree '$($m.Tree)' is not a 40-digit tree id" }
  elseif ($m.Dir -match '[\\/]|^\.\.?$') { $m.Why = "mesa\mesa-source.txt dir '$($m.Dir)' is not a plain directory name" }
  return $m
}

# -Release 的 mesa 来源关卡（纯函数）：包里的 mesa 产物必须对应 mesa\mesa-source.txt 记的公开提交，来源说明才成立。
#   Manifest    Read-MesaSourceManifest 的结果
#   Recorded    包里各 mesa 组件构建时记下的源码提交，每项 @{ Component; Arch; Head; Dirty; Why }（同 Get-ComponentMesaLines）
#   Private     本工作树有 tools\release\mesa-sync.py（开发仓库；公开仓库不导出 tools\release\，也没有 public-synced）
#   Synced      mesa 仓库的 refs/rk3588/public-synced（mesa-sync.py 记的"公开分支已同步到的开发提交"），没有时为空串
#   PublicHead  mesa 仓库里清单 branch（公开分支）的头，没有时为空串
#   Descends    公开仓库用：@{ <记下的提交> = 它是否等于清单的 commit 或是其后代 }
# 判定：清单有效，每项都读得到 40 位提交。开发仓库另要求构建时没有未提交的已跟踪改动、各项提交相同（记为 H），且 H
# 等于清单的 commit（源码树就是 fetch-mesa 拉的公开树），或 H 等于 Synced 并且 PublicHead 等于清单的 commit。公开仓库
# 只要求每个提交等于清单的 commit 或是其后代。返回 Ok、Heads（记下的不同提交）、Local（公开仓库里不等于清单 commit 的
# 提交，来源说明另写一行）与 Why（不通过的原因，英文）。
function Get-MesaSourceGateVerdict($Manifest, $Recorded, [bool]$Private, [string]$Synced, [string]$PublicHead, $Descends) {
  $rec = @($Recorded | Where-Object { $null -ne $_ })
  $heads = @($rec | ForEach-Object { "$($_.Head)" } | Where-Object { $_ -cmatch '^[0-9a-f]{40}$' } | Select-Object -Unique)
  $c = "$($Manifest.Commit)"
  $local = @()
  $why = ''
  if ("$($Manifest.Why)") { $why = "$($Manifest.Why)" }
  elseif (-not $rec.Count) { $why = 'no mesa component in the package recorded its source commit' }
  else {
    $unread = @($rec | Where-Object { "$($_.Head)" -cnotmatch '^[0-9a-f]{40}$' })
    $dirty = @($rec | Where-Object { "$($_.Dirty)" -match '^\d+$' -and [int]"$($_.Dirty)" -gt 0 })
    if ($unread.Count) {
      $u = $unread[0]
      $why = "the mesa commit of $($u.Component) $($u.Arch) is not recorded ($(if ("$($u.Why)") { "$($u.Why)" } else { 'no mesa source' }))"
    } elseif (-not $Private) {
      $bad = @($heads | Where-Object { -not ($Descends -and $Descends[$_]) })
      if ($bad.Count) { $why = "mesa commit $($bad[0]) is neither $c (mesa\mesa-source.txt) nor a descendant of it" }
      else { $local = @($heads | Where-Object { $_ -cne $c }) }
    } elseif ($dirty.Count) {
      $d = $dirty[0]
      $why = "$($d.Component) $($d.Arch) was built from a mesa tree with uncommitted tracked changes (mesa commit $($d.Head))"
    } elseif ($heads.Count -gt 1) {
      $why = "the package mixes mesa commits ($($heads -join ', ')); one public commit cannot stand for all of them"
    } elseif ($heads[0] -ceq $c) {
      # 源码树就是 mesa\fetch-mesa.ps1 拉的公开树
    } elseif (-not $Synced) {
      $why = "mesa commit $($heads[0]) is not $c and the mesa repository has no refs/rk3588/public-synced (the public branch was never synced)"
    } elseif ($heads[0] -cne $Synced) {
      $why = "mesa commit $($heads[0]) is not refs/rk3588/public-synced ($Synced): the public branch is not synced to this build"
    } elseif ($PublicHead -cne $c) {
      $why = "mesa\mesa-source.txt commit $c is not the head of $($Manifest.Branch) ($(if ($PublicHead) { $PublicHead } else { 'branch not found' }))"
    }
  }
  return [pscustomobject]@{ Ok = (-not $why); Heads = $heads; Local = $local; Why = $why }
}

# -Release 的 mesa 来源说明（纯函数）：Vulkan 是 vulkan\build-info.txt [source] 段里取代 git、commits、patches 三项的几行，
# Top 是包根 build-info.txt 取代 mesa HEAD 的一行。Local 是公开仓库里构建所用、在公开提交之上另有本地提交的 mesa 提交。
function Get-MesaReleaseSourceLines($Manifest, [string[]]$Local = @()) {
  $loc = @($Local | Where-Object { $_ })
  $vk = @(
    "public repo     $($Manifest.Url)"
    "public branch   $($Manifest.Branch)"
    "public commit   $($Manifest.Commit)"
    "public tree     $($Manifest.Tree)（根树号）"
    "get source      本包 mesa 产物对应的源码由 mesa\fetch-mesa.ps1 取得（读 mesa\mesa-source.txt，检出上面的提交并核对根树号）"
  )
  if ($loc.Count) { $vk += "local commits   构建所用的 mesa 提交 $($loc -join '、') 在上面的公开提交之上另有本地提交（不在公开仓库）" }
  $top = "mesa source    public repo $($Manifest.Url) branch $($Manifest.Branch) commit $($Manifest.Commit) tree $($Manifest.Tree) (mesa\fetch-mesa.ps1 fetches the source of the mesa user-mode drivers in this package)" +
    $(if ($loc.Count) { "; built from $($loc -join ', '), which adds local commits on top of it" } else { '' })
  return [pscustomobject]@{ Vulkan = $vk; Top = $top }
}

# -Release：vulkan\build-info.txt（mesa\package.ps1 写）的 [source] 段不列 mesa 开发分支的提交标题与补丁文件名（mesa\patches\
# 不随公开仓库导出），也不写本机源码树与开发分支名（纯函数）。git 一行、commits 段与 patches 段（各连同行首空白的续行）换成
# SourceLines，放在原 git 一行的位置；段里没有这三项时放在 [source] 之后，没有 [source] 段时在末尾补一段。其余行不动。
function ConvertTo-ReleaseMesaBuildInfo([string[]]$Lines, [string[]]$SourceLines) {
  $res = [Collections.Generic.List[string]]::new()
  $inSource = $false; $skip = $false; $placed = $false; $sourceAt = -1
  foreach ($line in @($Lines)) {
    $s = "$line"
    if ($s.StartsWith('[')) {
      $inSource = ($s -ceq '[source]'); $skip = $false
      $res.Add($s)
      if ($inSource -and $sourceAt -lt 0) { $sourceAt = $res.Count }
      continue
    }
    if ($inSource -and $s -cmatch '^(git|commits|patches)\s') {
      $skip = $true
      if (-not $placed) { $res.AddRange([string[]]@($SourceLines)); $placed = $true }
      continue
    }
    if ($skip -and $s -match '^\s+\S') { continue }
    $skip = $false
    $res.Add($s)
  }
  if (-not $placed) {
    if ($sourceAt -ge 0) { $res.InsertRange($sourceAt, [string[]]@($SourceLines)) }
    else { $res.Add(''); $res.Add('[source]'); $res.AddRange([string[]]@($SourceLines)) }
  }
  return $res.ToArray()
}

# -Release 的 mesa 来源关卡要问 git 的部分：在 mesa 仓库 MesaRepo（mesa\src\<清单的 dir>；各 worktree 共用引用与对象）里读
# refs/rk3588/public-synced 与清单 branch 的头，并判断 Heads 里每个提交是不是清单 commit 的后代（含相等）。目录不是 git
# 仓库或引用不存在时对应项为空串 / false。
function Get-MesaSourceGitState([string]$MesaRepo, $Manifest, [string[]]$Heads) {
  $synced = ''; $pub = ''; $desc = @{}
  if (Test-Path -LiteralPath $MesaRepo -PathType Container) {
    $o = @(& git -C $MesaRepo rev-parse --verify -q 'refs/rk3588/public-synced^{commit}' 2>$null)
    if ($LASTEXITCODE -eq 0 -and $o.Count) { $synced = "$($o[0])".Trim() }
    if ("$($Manifest.Branch)") {
      $o = @(& git -C $MesaRepo rev-parse --verify -q "refs/heads/$($Manifest.Branch)^{commit}" 2>$null)
      if ($LASTEXITCODE -eq 0 -and $o.Count) { $pub = "$($o[0])".Trim() }
    }
  }
  foreach ($h in @($Heads | Where-Object { $_ })) {
    $ok = $false
    if ((Test-Path -LiteralPath $MesaRepo -PathType Container) -and "$($Manifest.Commit)") {
      & git -C $MesaRepo merge-base --is-ancestor "$($Manifest.Commit)" $h 2>$null | Out-Null
      $ok = ($LASTEXITCODE -eq 0)
    }
    $desc[$h] = $ok
  }
  return [pscustomobject]@{ Synced = $synced; PublicHead = $pub; Descends = $desc }
}

# -Release 的 mesa 来源关卡在哪个目录问 git：先取本工作树的 mesa\src\<Dir>；没有时（例如打包用的副工作树，mesa 源码树
# 只检出在主工作树下）退回本仓库主工作树（git 公共目录的上一级）的 mesa\src\<Dir>，各 mesa worktree 共用引用与对象。
# 两处都没有时返回本工作树的路径，由 Get-MesaSourceGitState 按"不是 git 仓库"处理。
function Resolve-MesaRepoDir([string]$Root, [string]$Dir) {
  $own = Join-Path $Root "mesa\src\$Dir"
  if (Test-Path -LiteralPath $own -PathType Container) { return $own }
  $common = @(& git -C $Root rev-parse --path-format=absolute --git-common-dir 2>$null)
  if ($LASTEXITCODE -eq 0 -and $common.Count -and "$($common[0])".Trim()) {
    $main = Split-Path -Parent ("$($common[0])".Trim() -replace '/', '\')
    $alt = Join-Path $main "mesa\src\$Dir"
    if (Test-Path -LiteralPath $alt -PathType Container) { return $alt }
  }
  return $own
}

# ---- 组件表 ----------------------------------------------------------------------------------------------------------
# install-resident.ps1 按组件装包：组件的内容标识与板上设备在用的那个包相同时不装。每包都给全部组件打新版本号，
# 版本号相同不能说明内容相同，所以标识只取决定组件内容的输入：
#   Trees     本仓库里该组件的源码路径（目录或文件），取 HEAD 的 git 对象哈希。工作区里这些路径有改动（含未跟踪的
#             文件）时标识写 dirty：编进包的不是 HEAD 的内容，不能与别的包比较。
#   PkgDirs、PkgFiles  包里属于该组件、不由本仓库源码按包版本编出的文件（mesa 的产物、固件、ACPI 表），逐个取 SHA256。
#             .inf、.cat 与文件版本等于包版本的 PE 不计：内容不变时它们也随版本号变，它们的内容由 Trees 与 Options 决定。
#             Exclude 是不装到板上的文件（测试程序、符号文件）。
#   Options   影响该组件的构建选项。从包的内容读出（见 Get-PackageBuildOptions），构建与 -ComponentTableOnly 两条路径相同。
#             Profile 是档位与带上的部分（见档位表），写成 <档位>:<部分,…>。
#   Only      PkgDirs 里只取相对路径（用 /）匹配这些通配的文件；不写时取全部。
#   Artifact  社区驱动不在本仓库编，取产物目录（-Pl330Dir、-RkI2cDir）里的原件。
#   Marker    包里有这个文件才算带这个组件；不带时写 not-in-package。
# 以下两项只用于按改动选组件（-TablesJson 输出，tools\pkg\build-batch.py 读取），不计入内容标识：
#   Paths       Trees 之外、改动后该组件要重编的路径（前缀匹配）。
#   AbiHeaders  为真时 tools\pkg\abi-headers.txt 列出的 driver\ 文件也算该组件的路径（mesa 的构建读取它们）。
# 工具链（MSVC、WDK）的版本不计入标识：换工具链之后出的第一个包用 install-resident.ps1 -Force 全装。
# 前 7 行的名字与输入不改：板上已装的旧包按它们比较。vmon 即虚拟显示器（idd\）。其后各行是供按组件同步与按改动选编
# 的细分组件，内容同样在 kmd 一行里（wddm\ 的全部文件由同一份 INF 安装）。细分组件的输入宁多勿少：
#   - 本脚本现编并盖上包版本的文件（垫片、MJPEG 解码 MFT 的实体）不计文件哈希，由 Trees 里的源码代表，因此 Trees
#     写全它们的源码；另加本脚本与 driver\rk3588gpu.inf（INF 注册这些文件，本脚本决定拷哪些、怎样改写 INF）。
#   - 档位改变包里的文件组成与盖章的 INF，本脚本打进包的细分组件（除另行出包的 usbc、regpeek）都计入 Profile。
# mesa 侧组件（用户态各件与编码 MFT）共用的输入路径：mesa 的补丁、交叉文件、头替身与工具，以及驱动这些构建的
# 出包脚本：build-total.sh、它调用的 x4-queued.ps1 与决定输入指纹的 ABI 头清单。tools\pkg\ 下的其余文件（如
# build-batch.py）只换算出包参数，不是构建的输入，改它们不选组件。
$mesaSidePaths = @('mesa/patches', 'mesa/winshim', 'mesa/cross', 'mesa/pregen', 'mesa/tools', 'tools/pkg/build-total.sh',
  'tools/pkg/x4-queued.ps1', 'tools/pkg/abi-headers.txt')
# 细分组件共同的源码路径与选项（说明见上）
$wddmSubTrees = @('tools/build.ps1', 'driver/rk3588gpu.inf')
$ComponentTable = @(
  # 包根脚本挂在用它们的组件的 Paths 上（只选编、不计入标识）：判据从 {pkg} 调用它们，改了要出新包才上得了板；
  # 不挂时队列判"不出包"、沿用实装包里的旧脚本（开发板实测：hrx-check.ps1 加了 -StopFile，队列在旧包上运行，
  # 一启动就报参数不存在）。内容标识不变，装包时这些组件判 same，不重装驱动。
  @{ Name = 'kmd'; Trees = @('driver', 'usbc/usbc_dpif.h', 'common/ratapprox.h', 'firmware', 'umdfwd', 'mft', 'tools/build.ps1', 'tools/install-gpu.ps1')
     PkgDirs = @('wddm', 'vulkan'); Exclude = @('vulkan/*.exe', 'vulkan/*.pdb'); Options = @('DdiLevel', 'WithHmft', 'WithMjpegMft')
     Paths = @('tools/uninstall-gpu.ps1'); Marker = 'wddm\rk3588gpu.inf' }
  @{ Name = 'acpi'; Trees = @('acpi', 'tools/build-ssdt.ps1'); PkgFiles = @('ACPITABL.DAT', 'ACPITABL-no-audio.DAT'); Marker = 'ACPITABL.DAT' }
  @{ Name = 'vmon'; Trees = @('idd'); Marker = 'idd\idd\rk3588idd.inf' }
  @{ Name = 'hdmirx'; Trees = @('hdmirx', 'common/ratapprox.h'); Paths = @('tools/board/hrx-check.ps1', 'tools/board/hrx-capture.html', 'tools/hrxdiag.ps1')
     Marker = 'hdmirx\rk3588hdmirx.inf' }
  @{ Name = 'hdmirxaud'; Trees = @('hdmirxaud', 'hdmirx/hrx_audio_if.h'); Marker = 'hdmirxaud\rk3588hdmirxaud.inf' }
  @{ Name = 'pl330dma'; Artifact = 'Pl330Dir'; ArtifactFiles = @('pl330dma.sys', 'pl330dma.inf'); Marker = 'pl330dma\pl330dma.inf' }
  @{ Name = 'rk3xi2c'; Artifact = 'RkI2cDir'; ArtifactFiles = @('rk3xi2c.sys', 'rk3xi2c.inf'); Marker = 'rk3xi2c\rk3xi2c.inf' }
  # D3D10/11 用户态驱动：垫片 rk3588gpu_umd.dll 由 umdfwd\ 现编（盖包版本），三份实体与拒绝名单按文件
  @{ Name = 'umd-d3d'; Trees = @('umdfwd') + $wddmSubTrees; PkgFiles = @('wddm\rk3588gpu_umd_arm64.dll', 'wddm\rk3588gpu_umd_x64.dll', 'wddm\rk3588gpu_umd_x86.dll', 'wddm\rk_umd_deny.txt')
     Options = @('Profile'); Paths = $mesaSidePaths + 'mesa/x4-panfrost.ps1'; AbiHeaders = $true; Marker = 'wddm\rk3588gpu_umd.dll' }
  # D3D12 用户态驱动：垫片由 umdfwd\d3d12shim.c 现编，三份实体按文件
  @{ Name = 'umd-d3d12'; Trees = @('umdfwd') + $wddmSubTrees; PkgFiles = @('wddm\rk3588gpu_umd12_arm64.dll', 'wddm\rk3588gpu_umd12_x64.dll', 'wddm\rk3588gpu_umd12_x86.dll')
     Options = @('Profile'); Paths = $mesaSidePaths + 'mesa/build.ps1'; AbiHeaders = $true; Marker = 'wddm\rk3588gpu_umd12.dll' }
  # Vulkan 与 GL：wddm\ 的多架构组与清单、Linux 来宾的载荷，vulkan\ 的六件（测试程序与符号文件除外）。
  # x86 的 Vulkan 实体由 D3D10/11 用户态驱动的 x86 档编出（mesa\x4-panfrost.ps1），所以它也在 Paths 里
  @{ Name = 'umd-vk-gl'; Trees = $wddmSubTrees; PkgDirs = @('wddm', 'vulkan'); Exclude = @('vulkan/*.exe', 'vulkan/*.pdb')
     Only = @('wddm/vulkan_panfrost*', 'wddm/libgallium_wgl*', 'wddm/panfrost_icd.*', 'wddm/libvulkan_panfrost.so', 'wddm/libEGL.so.*', 'wddm/libGLESv2.so.*', 'wddm/libgallium-*.so', 'wddm/glprobe-linux', 'vulkan/*')
     Options = @('Profile'); Paths = $mesaSidePaths + 'mesa/build.ps1', 'mesa/package.ps1', 'mesa/x4-panfrost.ps1'; AbiHeaders = $true; Marker = 'wddm\vulkan_panfrost.dll' }
  # OpenCL：wddm\ 的垫片与三份实体（mesa\package-opencl.ps1 的包，按文件），包根 opencl\ 的三个 clprobe
  @{ Name = 'umd-cl'; Trees = $wddmSubTrees; PkgDirs = @('opencl'); PkgFiles = @('wddm\RusticlOpenCL.dll', 'wddm\RusticlOpenCL_arm64.dll', 'wddm\RusticlOpenCL_x64.dll', 'wddm\RusticlOpenCL_x86.dll')
     Options = @('Profile'); Paths = $mesaSidePaths + 'mesa/build-opencl.ps1', 'mesa/package-opencl.ps1'; AbiHeaders = $true; Marker = 'wddm\RusticlOpenCL.dll' }
  # 硬件编码 MFT：垫片由 umdfwd\mftshim.c 现编，实体按文件；INF 的注册节取自 driver\rk3588gpu-hmft-addreg.inf
  @{ Name = 'hmft'; Trees = @('umdfwd', 'driver/rk3588gpu-hmft-addreg.inf') + $wddmSubTrees; PkgDirs = @('wddm'); Only = @('wddm/rk3588gpu_hmft_*')
     Options = @('Profile'); Paths = $mesaSidePaths + 'mesa/build.ps1'; AbiHeaders = $true; Marker = 'wddm\rk3588gpu_hmft_h264.dll' }
  # MJPEG 解码 MFT：垫片与三份实体都由本脚本现编并盖包版本，内容全由 Trees 代表
  @{ Name = 'mjmft'; Trees = @('mft', 'umdfwd', 'driver/rk3588gpu-mjpgdec-addreg.inf') + $wddmSubTrees; PkgDirs = @('wddm'); Only = @('wddm/rk3588gpu_mjpgdec*')
     Options = @('Profile'); Marker = 'wddm\rk3588gpu_mjpgdec.dll' }
  # USB-C 与寄存器读取驱动另行出包（usbc\build.ps1、regpeek\），本包里没有时写 not-in-package
  @{ Name = 'usbc'; Trees = @('usbc'); Marker = 'usbc\rk3588usbc.inf' }
  @{ Name = 'regpeek'; Trees = @('regpeek'); Marker = 'regpeek\rk3588regpeek.inf' }
  # 测试程序：包里全部 .exe（包根、probe-x64\、probe-x86\、vulkan\、opencl\、umdfwd\ 等处）按文件；Trees 写全本脚本
  # 现编或取用的测试程序源码（mesa\tests\、umdfwd\ 的核对程序、kmtprobe 与 kmtsmoke）
  @{ Name = 'probes'; Trees = @('mesa/tests', 'umdfwd', 'tools/kmtprobe.c', 'tools/kmtprobe_abi.h', 'tools/kmtsmoke.c', 'tools/build-kmtprobe.ps1', 'tools/build-kmtsmoke.ps1', 'tools/build.ps1')
     PkgDirs = @('.'); Only = @('*.exe'); Options = @('Profile'); AbiHeaders = $true; Marker = 'kmtprobe-arm64.exe' }
)
# ---- 档位表（-Profile） --------------------------------------------------------------------------------------------
# release 带下表全部部分。dev 缺省都不带：-PkgInclude 写出部分名，或写出"带入组件"里的任一组件时带上。
# dev 档的选编规则只写在这里：tools\pkg\build-total.sh 用 -ListParts 取带上的部分（不带 opencl 时不编 OpenCL、
# 不带 linux 时不复制 Linux 来宾的产物），tools\pkg\build-batch.py 用 -TablesJson 读这张表。
#   Name        部分名
#   Components  带入组件：改动命中其中任一组件时带上该部分
#   What        不带时包里少的内容（build-info.txt 的 profile 一行引用部分名）
$ProfileParts = @(
  @{ Name = 'opencl'; Components = @('umd-cl'); What = 'wddm\RusticlOpenCL*.dll and opencl\ (the sealed INF drops the four files and deletes OpenCLDriverName and OpenCLDriverNameWow)' }
  @{ Name = 'linux'; Components = @(); What = 'the Linux guest ICD and GL payload in wddm\ and vkcompute-linux' }
  @{ Name = 'mcdm'; Components = @(); What = 'the mcdm\ variant (compute-only fallback for install-gpu.ps1 -Variant mcdm)' }
)
# ---- 包档位表（变体） ------------------------------------------------------------------------------------------------
# 同一次出包的用户态产物相同，两档只差 GPU 内核驱动的接口级别（-DdiLevel 透传成 /p:RkgDdiLevel），因此版本号的第一段
# 就是级别：板上按版本号的第一段认出装的是哪一档，不必另加板上事实。base 是缺省档，级别取 $DdiLevelDefault（与
# -DdiLevel 的缺省值是同一个变量）；wddm32 是变体档，只有判据要接口级别 3.2 的切片（例如硬件翻转队列）在它上面跑。
# 档位名只由小写字母与数字组成：判据文件写 Package = '<档位名>'，上板计划与出包环境按它分批与出包。
# 与 -Profile 的 dev、release 无关：那一项选包里带哪些部分，这一项选接口级别。
#   Name       档位名
#   DdiLevel   接口级别，作为 -DdiLevel 传给本脚本
#   What       这一档的包是什么（-TablesJson 的 variants 一项引用）
$PackageVariants = @(
  @{ Name = 'base'; DdiLevel = $DdiLevelDefault; What = 'the default package: interface level 30, version 30.*; every slice runs on it' }
  @{ Name = 'wddm32'; DdiLevel = '32'; What = 'the WDDM 3.2 variant: interface level 32, version 32.*; only for the slices whose criteria need level 32 (e.g. the hardware flip queue); the user-mode artifacts and the parts are the same as in the base package' }
)
# 档位名或级别写错时判据文件与上板计划就对不上，等出包才发现代价大，因此在脚本开头核对。
foreach ($v in $PackageVariants) {
  if ("$($v.Name)" -notmatch '^[a-z][a-z0-9]*$') { throw "bad package variant name '$($v.Name)' (lowercase letters and digits only: the criteria files write Package = '<name>')" }
  if ("$($v.DdiLevel)" -notin @('27', '29', '30', '31', '32')) { throw "bad -DdiLevel '$($v.DdiLevel)' for package variant '$($v.Name)' (27, 29, 30, 31 or 32)" }
}
$variantNames = @($PackageVariants | ForEach-Object { $_.Name })
if (@($variantNames | Select-Object -Unique).Count -ne $variantNames.Count) { throw "duplicate package variant name(s) in `$PackageVariants: $($variantNames -join ', ')" }
# 按档位与 -PkgInclude 选部分（纯函数）。名字既不是部分名也不是组件名时抛出，写明可用的名字。
# 返回每个部分一项 @{ Name; Included（是否带上）; Why（带上的原因，不带时为空）; What; Components }。
function Get-ProfileParts([string]$ProfileName, [string[]]$IncludeNames) {
  $inc = @($IncludeNames | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
  $known = @($ProfileParts | ForEach-Object { $_.Name }) + @($ComponentTable | ForEach-Object { $_.Name })
  $bad = @($inc | Where-Object { $_ -notin $known })
  if ($bad.Count) { throw "-PkgInclude: unknown name(s) $($bad -join ', ') (parts: $(@($ProfileParts | ForEach-Object { $_.Name }) -join ', '); components: $(@($ComponentTable | ForEach-Object { $_.Name }) -join ', '))" }
  return @(foreach ($p in $ProfileParts) {
    $hit = @($p.Components | Where-Object { $_ -in $inc })
    $why = if ($ProfileName -eq 'release') { 'release' } elseif ($p.Name -in $inc) { "-PkgInclude $($p.Name)" } elseif ($hit.Count) { "component $($hit -join ',')" } else { '' }
    [pscustomobject]@{ Name = $p.Name; Included = [bool]$why; Why = $why; What = $p.What; Components = @($p.Components) }
  })
}
# 组件选项 Profile 的取值 "<档位>:<带上的部分,…|none>"（纯函数）。build-info.txt 的 profile 一行以
# "profile <档位>  parts <同一列表>" 开头，-ComponentTableOnly 从那里读回同一个值。
function Format-ProfileOption([string]$ProfileName, $Parts) {
  $in = @($Parts | Where-Object { $_.Included } | ForEach-Object { $_.Name })
  return "${ProfileName}:$(if ($in.Count) { $in -join ',' } else { 'none' })"
}
# 已出的包的 Profile 取值：读包里 build-info.txt 的 profile 一行。没有这一行的包早于档位，是带全部部分的完整包。
function Get-PackageProfileOption([string]$PkgDir) {
  $bi = Join-Path $PkgDir 'build-info.txt'
  foreach ($l in @(if (Test-Path -LiteralPath $bi) { Get-Content -LiteralPath $bi })) {
    if ($l -match '^profile\s+(dev|release)\s+parts\s+([a-z,]+)(;|\s|$)') { return "$($Matches[1]):$($Matches[2])" }
  }
  return Format-ProfileOption 'release' @(Get-ProfileParts 'release' @())
}
# tools\pkg\abi-headers.txt 列出的文件（相对仓库根，用 /）：跳过 # 开头的行与空行，去掉行尾的 CR。
function Get-AbiHeaderList([string]$RepoRoot) {
  $p = Join-Path $RepoRoot 'tools\pkg\abi-headers.txt'
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { throw "ABI header list not found: $p" }
  return @([IO.File]::ReadAllLines($p) | ForEach-Object { $_.Trim() } | Where-Object { $_ -and -not $_.StartsWith('#') })
}
# 源码路径在 HEAD 的 git 对象哈希。返回 @{ State = ok | dirty | unknown; Line = "tree <路径> <哈希>"; Why }
# -ComponentRef 给出提交时取该提交的对象哈希、不看工作区（核对由那个提交出的旧包）。
function Get-SourceTreeId([string]$RepoRoot, [string]$Path) {
  if ($ComponentRef) {
    $h = @(& git -C $RepoRoot rev-parse "${ComponentRef}:$Path" 2>$null)
    if ($LASTEXITCODE -ne 0 -or $h.Count -ne 1) { return [pscustomobject]@{ State = 'unknown'; Line = ''; Why = "$Path is not in $ComponentRef" } }
    return [pscustomobject]@{ State = 'ok'; Line = "tree $Path $($h[0])"; Why = '' }
  }
  $h = @(& git -C $RepoRoot rev-parse "HEAD:$Path" 2>$null)
  if ($LASTEXITCODE -ne 0 -or $h.Count -ne 1) { return [pscustomobject]@{ State = 'unknown'; Line = ''; Why = "$Path is not in HEAD" } }
  $st = @(& git -C $RepoRoot status --porcelain --untracked-files=all -- $Path 2>$null)
  if ($LASTEXITCODE -ne 0) { return [pscustomobject]@{ State = 'unknown'; Line = ''; Why = "git status failed for $Path" } }
  if ($st.Count) { return [pscustomobject]@{ State = 'dirty'; Line = ''; Why = "$Path has $($st.Count) uncommitted change(s)" } }
  return [pscustomobject]@{ State = 'ok'; Line = "tree $Path $($h[0])"; Why = '' }
}
# 包里属于组件的文件，每个一行 "file <相对路径> <sha256>"（相对路径用 /）。按包版本盖章的文件不计，见组件表的说明。
# $Only 非空时只取相对路径匹配其中任一通配的文件（组件表的 Only 一项）。
function Get-ComponentPackageFiles([string]$PkgDir, [string[]]$Dirs, [string[]]$Files, [string[]]$Exclude, [string]$PkgVersion, [string[]]$Only = @()) {
  $onlyPat = @($Only | Where-Object { $_ })
  $items = [Collections.Generic.List[IO.FileInfo]]::new()
  foreach ($d in @($Dirs | Where-Object { $_ })) {
    $p = Join-Path $PkgDir $d
    if (Test-Path -LiteralPath $p -PathType Container) { foreach ($f in @(Get-ChildItem -LiteralPath $p -File -Recurse)) { $items.Add($f) } }
  }
  foreach ($f in @($Files | Where-Object { $_ })) {
    $p = Join-Path $PkgDir $f
    if (Test-Path -LiteralPath $p -PathType Leaf) { $items.Add((Get-Item -LiteralPath $p)) }
  }
  $base = [IO.Path]::GetFullPath($PkgDir).TrimEnd('\')
  $shaMemo = (Get-Variable -Name PkgShaCache -Scope Script -ErrorAction SilentlyContinue)
  $shaTable = if ($shaMemo -and $shaMemo.Value -is [hashtable]) { $shaMemo.Value } else { $null }
  return @(foreach ($f in $items) {
    $rel = $f.FullName.Substring($base.Length + 1).Replace('\', '/')
    if (@($Exclude | Where-Object { $_ -and $rel -like $_ }).Count) { continue }
    if ($onlyPat.Count -and -not @($onlyPat | Where-Object { $rel -like $_ }).Count) { continue }
    if ($f.Extension -in '.inf', '.cat') { continue }
    if ($f.Extension -in '.sys', '.dll', '.exe' -and "$([Diagnostics.FileVersionInfo]::GetVersionInfo($f.FullName).FileVersion)" -eq $PkgVersion) { continue }
    $ck = "$($f.FullName)|$($f.Length)|$($f.LastWriteTimeUtc.Ticks)"
    $hex = if ($shaTable -and $shaTable.ContainsKey($ck)) { $shaTable[$ck] } else {
      $fs = [IO.File]::OpenRead($f.FullName)
      try { [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($fs)).ToLowerInvariant() } finally { $fs.Dispose() }
    }
    if ($shaTable) { $shaTable[$ck] = $hex }
    "file $rel $hex"
  })
}
# 包的内容反映的构建选项（纯函数的输入取自包）：接口级别是版本号的第一段；两个开关看包里有没有各自的垫片；
# Profile 由调用者给出（构建时按 -Profile 与 -PkgInclude 算，-ComponentTableOnly 读包里的 profile 一行，两者同值）。
# D3D12 驱动总是随包，不再是一个选项，因此没有对应的键。
function Get-PackageBuildOptions([string]$PkgDir, [string]$PkgVersion, [string]$ProfileOption) {
  $has = { param($n) [int](Test-Path -LiteralPath (Join-Path $PkgDir "wddm\$n")) }
  return [ordered]@{
    DdiLevel = ($PkgVersion -split '\.')[0]
    WithHmft = & $has 'rk3588gpu_hmft_h264.dll'
    WithMjpegMft = & $has 'rk3588gpu_mjpgdec.dll'
    Profile = $ProfileOption
  }
}
# 内容标识（纯函数）：规范行按序数排序、以换行连接，取 UTF-8 字节的 SHA256 前 16 位小写十六进制。
# 输入里有改动的源码（dirty）或读不出的输入（unknown）时返回该状态，不算标识；没有任何输入时返回 unknown。
function Get-ComponentContentId([string[]]$Lines, [string]$State = 'ok') {
  if ($State -ne 'ok') { return $State }
  $l = [string[]]@($Lines | Where-Object { $_ })
  if (-not $l.Count) { return 'unknown' }
  [Array]::Sort($l, [StringComparer]::Ordinal)
  $sha = [Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes(($l -join "`n")))
  return ([Convert]::ToHexString($sha).ToLower()).Substring(0, 16)
}
# build-info.txt 的组件行："component      <名>  <标识>  <说明>"。install-resident.ps1 按 ^component\s+(\S+)\s+(\S+) 读
function Format-ComponentLine([string]$Name, [string]$Id, [string]$Note) { ('component      {0,-10} {1,-16}  {2}' -f $Name, $Id, $Note).TrimEnd() }
# 包的组件表：每个组件一个 @{ Name; Id; Line }
function Get-ComponentRows([string]$PkgDir, [string]$PkgVersion, [hashtable]$ArtifactDirs, [string]$ProfileOption) {
  $opts = Get-PackageBuildOptions $PkgDir $PkgVersion $ProfileOption
  return @(foreach ($c in $ComponentTable) {
    if ($c.Marker -and -not (Test-Path -LiteralPath (Join-Path $PkgDir $c.Marker))) {
      [pscustomobject]@{ Name = $c.Name; Id = 'not-in-package'; Line = (Format-ComponentLine $c.Name 'not-in-package' "(no $($c.Marker) in the package)") }
      continue
    }
    $lines = [Collections.Generic.List[string]]::new()
    $state = 'ok'; $why = @()
    foreach ($t in @($c['Trees'] | Where-Object { $_ })) {
      $s = Get-SourceTreeId $root $t
      if ($s.State -eq 'ok') { $lines.Add($s.Line) } else { if ($state -ne 'unknown') { $state = $s.State }; $why += $s.Why }
    }
    $files = @(Get-ComponentPackageFiles $PkgDir @($c['PkgDirs']) @($c['PkgFiles']) @($c['Exclude']) $PkgVersion @($c['Only']))
    foreach ($f in $files) { $lines.Add($f) }
    foreach ($o in @($c['Options'] | Where-Object { $_ })) { $lines.Add("option $o=$($opts[$o])") }
    $artN = 0
    if ($c['Artifact']) {
      $ad = $ArtifactDirs[$c.Artifact]
      if (-not $ad) { $state = 'unknown'; $why += "the artifact directory (-$($c.Artifact)) is not given" }
      else {
        foreach ($n in $c.ArtifactFiles) {
          $p = Join-Path $ad $n
          if (Test-Path -LiteralPath $p -PathType Leaf) { $lines.Add("artifact $n $((Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower())"); $artN++ }
          else { $state = 'unknown'; $why += "$p not found" }
        }
      }
    }
    $id = Get-ComponentContentId $lines.ToArray() $state
    $optText = @(@($c['Options'] | Where-Object { $_ }) | ForEach-Object { "$_=$($opts[$_])" }) -join ' '
    $note = if ($state -ne 'ok') { $why -join '; ' }
      else { "$(@($c['Trees'] | Where-Object { $_ }).Count) source path(s), $($files.Count) package file(s)$(if ($artN) { ", $artN artifact file(s)" })$(if ($optText) { "; $optText" })" }
    [pscustomobject]@{ Name = $c.Name; Id = $id; Line = (Format-ComponentLine $c.Name $id $note) }
  })
}
# 板上脚本与探针缺件时的停止原因（纯函数）：$Missing 每项是包内相对名，括号里写 tools\build.ps1 找它的源目录。
# 没有缺件时返回空串；有缺件时返回一行英文，列出缺件与补法，调用方 Fail。原因：缺件的包装上板后，用到它的切片
# 才报找不到，整批白跑；出包时停下，补齐后重出。
function Get-MissingBoardFilesStop([string[]]$Missing) {
  $m = @($Missing | Where-Object { $_ })
  if (-not $m.Count) { return '' }
  return ("board scripts not packaged (missing): $($m -join ', '). " +
    'The directory in parentheses is where tools\build.ps1 looks for each file: build test programs under mesa\tests\out\<arch>\ with ' +
    "'pwsh -File mesa\tests\build-tests.ps1 -Arch <arch> -Only <name>', build wasrec with tools\board\build-wasrec.ps1, " +
    'restore a missing script from git, then run tools\build.ps1 again')
}
# 本仓库的工作区有没有未提交的改动或未跟踪的文件。出包时本脚本改写 driver\gpuversion.h（包版本头），那一件不算改动，
# 否则每个包都会被记成 dirty。
function Test-WorkTreeDirty([string]$RepoRoot) {
  $st = @(& git -C $RepoRoot status --porcelain --untracked-files=all 2>$null | ForEach-Object { "$_" } |
    Where-Object { $_ -and $_ -notmatch '^.. driver/gpuversion\.h$' })
  return [bool]$st.Count
}
# mesa 产物旁 source.txt 的提交与 dirty（mesa\x4-panfrost.ps1 与 mesa\build.ps1 写在产物旁，五行；口径同 build-umdfwd）。
# 返回 @{ Head（读不到时为空串）; Dirty（记下的改动文件数，读不到时 0）; Why（读不到 head 时的原因）}。
function Get-MesaSourceCommit([string]$Artifact) {
  $st = Join-Path (Split-Path -Parent $Artifact) 'source.txt'
  if (-not (Test-Path -LiteralPath $st)) { return @{ Head = ''; Dirty = 0; Why = "no source.txt beside $Artifact" } }
  $h = @(Get-Content -LiteralPath $st | Where-Object { $_ -match '^head\s+[0-9a-f]{40}\s*$' } | ForEach-Object { ($_ -replace '^head\s+', '').Trim() })
  $d = @(Get-Content -LiteralPath $st | Where-Object { $_ -match '^dirty\s+\d+' } | ForEach-Object { [int]($_ -replace '^dirty\s+(\d+).*$', '$1') })
  if (-not $h.Count) { return @{ Head = ''; Dirty = 0; Why = "$st has no 'head <40 hex digits>' line" } }
  return @{ Head = $h[0]; Dirty = $(if ($d.Count) { $d[0] } else { 0 }); Why = '' }
}
# build-info.txt 与 -ComponentTableOnly 的 commit 行（纯函数）：记下读数所在的两个提交，读数的"新鲜度"按它们比较。
# 输入：本仓库的头与工作区是否有改动；各架构的 mesa 来源，每项 @{ Arch; Head; Dirty; Why }，读不到头的项 Head 为空串。
# 输出 @{ Lines（行数组）; Note（读不到时的英文说明，调用方写进出包日志）}。架构按 arm64、x64、x86 的次序；head 相同的
# 架构并成一行、用逗号连接；对应的树有未提交的改动时行末另写 " dirty"。
function Get-PackageCommitLines([string]$GpuWinHead, [bool]$GpuWinDirty, $Sources) {
  $lines = [Collections.Generic.List[string]]::new()
  $note = [Collections.Generic.List[string]]::new()
  if ("$GpuWinHead" -notmatch '^[0-9a-f]{40}$') { $note.Add("commit gpu-win not recorded: '$GpuWinHead' is not a 40-digit lowercase commit") }
  else { $lines.Add("commit gpu-win $GpuWinHead" + $(if ($GpuWinDirty) { ' dirty' } else { '' })) }
  $byHead = [ordered]@{}
  foreach ($arch in 'arm64', 'x64', 'x86') {
    $s = @($Sources | Where-Object { $null -ne $_ -and "$($_.Arch)" -eq $arch }) | Select-Object -First 1
    if (-not $s) { continue }
    if ("$($s.Head)" -notmatch '^[0-9a-f]{40}$') {
      $why = if ("$($s.Why)") { "$($s.Why)" } else { 'no mesa source' }
      $note.Add("commit mesa not recorded for ${arch}: $why")
      continue
    }
    if (-not $byHead.Contains($s.Head)) { $byHead[$s.Head] = [pscustomobject]@{ Archs = [Collections.Generic.List[string]]::new(); Dirty = $false } }
    $byHead[$s.Head].Archs.Add($arch)
    $dirty = "$($s.Dirty)"
    if ($dirty -match '^\d+$' -and [int]$dirty -gt 0) { $byHead[$s.Head].Dirty = $true }
  }
  foreach ($h in @($byHead.Keys)) { $lines.Add("commit mesa $h $($byHead[$h].Archs -join ',')" + $(if ($byHead[$h].Dirty) { ' dirty' } else { '' })) }
  return [pscustomobject]@{ Lines = $lines.ToArray(); Note = $note.ToArray() }
}
# mesa\package.ps1 的 ICD 包（Vulkan 与 GL）旁没有 source.txt，包的 build-info.txt 里有一行
# "git <树> 本地仓库，分支 <名>，HEAD <40 位>，基线 <号>；工作区干净"（有改动时是"；工作区有未提交改动：…"）。
# 返回值同 Get-MesaSourceCommit；工作区有改动时 Dirty 记 1（这一行不给改动文件数）。
function Get-MesaPackageCommit([string]$Dir) {
  $bi = Join-Path $Dir 'build-info.txt'
  if (-not (Test-Path -LiteralPath $bi)) { return @{ Head = ''; Dirty = 0; Why = "no build-info.txt in $Dir" } }
  $g = @(Get-Content -LiteralPath $bi -Encoding utf8 | Where-Object { $_ -cmatch '^git\s.*\bHEAD\s+[0-9a-f]{40}\b' }) | Select-Object -First 1
  if (-not $g) { return @{ Head = ''; Dirty = 0; Why = "$bi has no 'git ... HEAD <40 hex digits>' line" } }
  $h = ([regex]::Match($g, '\bHEAD\s+([0-9a-f]{40})\b')).Groups[1].Value
  return @{ Head = $h; Dirty = $(if ($g -match '工作区干净') { 0 } else { 1 }); Why = '' }
}
# mesa\package-opencl.ps1 的 OpenCL 包：build-info.txt 里每个架构一节 "[source.txt <架构>]"，节内是实体旁 source.txt 的
# 原文（行首两个空格）。返回值同 Get-MesaSourceCommit。
function Get-OpenClPackageCommit([string]$Dir, [string]$Arch) {
  $bi = Join-Path $Dir 'build-info.txt'
  if (-not (Test-Path -LiteralPath $bi)) { return @{ Head = ''; Dirty = 0; Why = "no build-info.txt in $Dir" } }
  $in = $false; $h = ''; $d = 0
  foreach ($l in @(Get-Content -LiteralPath $bi -Encoding utf8)) {
    if ($l -match '^\[source\.txt\s+(\S+)\]') { $in = ($Matches[1] -ceq $Arch); continue }
    if ($l -match '^\S') { $in = $false; continue }
    if (-not $in) { continue }
    if ($l -cmatch '^\s+head\s+([0-9a-f]{40})\s*$') { $h = $Matches[1] }
    elseif ($l -match '^\s+dirty\s+(\d+)') { $d = [int]$Matches[1] }
  }
  if (-not $h) { return @{ Head = ''; Dirty = 0; Why = "$bi has no head line in a [source.txt $Arch] section" } }
  return @{ Head = $h; Dirty = $d; Why = '' }
}
# 按组件的 mesa 提交（纯函数）。同一包里的用户态组件可以编自不同的 mesa 提交：上板调度服务只编本批切片用得到的组件，
# 其余沿用 mesa\out 里更早的产物；commit mesa 一行只说 D3D10/11 用户态驱动那一份。输入每项
# @{ Component; Arch; Head; Dirty; Why }，组件按在输入中首次出现的次序；同一组件内 head 相同的架构并成一行
# commit mesa-of <组件> <头> <架构,…>，架构按 arm64、x64、x86 的次序，有未提交的改动时行末写 " dirty"。
# 读不到头的项不进任何一行，Note 写组件、架构与原因。输出 @{ Lines; Note }。
function Get-ComponentMesaLines($Sources) {
  $lines = [Collections.Generic.List[string]]::new()
  $note = [Collections.Generic.List[string]]::new()
  $order = [Collections.Generic.List[string]]::new()
  foreach ($s in @($Sources)) { if ($null -ne $s -and -not $order.Contains("$($s.Component)")) { $order.Add("$($s.Component)") } }
  foreach ($c in $order) {
    $byHead = [ordered]@{}
    foreach ($arch in 'arm64', 'x64', 'x86') {
      $s = @($Sources | Where-Object { $null -ne $_ -and "$($_.Component)" -ceq $c -and "$($_.Arch)" -ceq $arch }) | Select-Object -First 1
      if (-not $s) { continue }
      if ("$($s.Head)" -cnotmatch '^[0-9a-f]{40}$') {
        $why = if ("$($s.Why)") { "$($s.Why)" } else { 'no mesa source' }
        $note.Add("commit mesa-of $c not recorded for ${arch}: $why")
        continue
      }
      if (-not $byHead.Contains($s.Head)) { $byHead[$s.Head] = [pscustomobject]@{ Archs = [Collections.Generic.List[string]]::new(); Dirty = $false } }
      $byHead[$s.Head].Archs.Add($arch)
      if ("$($s.Dirty)" -match '^\d+$' -and [int]"$($s.Dirty)" -gt 0) { $byHead[$s.Head].Dirty = $true }
    }
    foreach ($h in @($byHead.Keys)) { $lines.Add("commit mesa-of $c $h $($byHead[$h].Archs -join ',')" + $(if ($byHead[$h].Dirty) { ' dirty' } else { '' })) }
  }
  return [pscustomobject]@{ Lines = $lines.ToArray(); Note = $note.ToArray() }
}
# -ComponentTableOnly：读已出的包，按本工作树的 HEAD 与工作区算组件表并打印。不取构建名额、不建目录、不写文件。
# 包应由本工作树的 HEAD 出（否则源码路径的哈希说的是 HEAD，不是那个包）；由别的提交出的包另给 -ComponentRef。
if ($ComponentRef -and -not $ComponentTableOnly) { throw "-ComponentRef '$ComponentRef' only applies to -ComponentTableOnly (a build always uses HEAD and the working tree)" }
if ($ComponentTableOnly) {
  if (-not $ComponentPackage) { throw '-ComponentTableOnly needs -ComponentPackage <package directory> (an out\<time> package built from this tree)' }
  $cpDir = [IO.Path]::GetFullPath($ComponentPackage)
  $cpInfo = Join-Path $cpDir 'build-info.txt'
  if (-not (Test-Path -LiteralPath $cpInfo)) { throw "no build-info.txt in $cpDir" }
  $cpVer = @(Get-Content -LiteralPath $cpInfo | ForEach-Object { if ($_ -match '^version\s+(\S+)') { $Matches[1] } }) | Select-Object -First 1
  if (-not $cpVer) { throw "no version line in $cpInfo" }
  $cpSrc = 'HEAD'
  if ($ComponentRef) {
    $cpSrc = @(& git -C $root rev-parse --verify --quiet "${ComponentRef}^{commit}" 2>$null) | Select-Object -First 1
    if ($LASTEXITCODE -ne 0 -or -not $cpSrc) { throw "-ComponentRef '$ComponentRef' is not a commit in $root" }
  }
  $cpRows = @(Get-ComponentRows $cpDir $cpVer @{ Pl330Dir = $Pl330Dir; RkI2cDir = $RkI2cDir } (Get-PackageProfileOption $cpDir))
  foreach ($r in $cpRows) { [Console]::WriteLine($r.Line) }
  # 包的提交：与 build-info.txt 相同的行。gpu-win 取 -ComponentRef 或 HEAD（给 -ComponentRef 时源码取自那个提交，不读
  # 工作区，因此不写 dirty）；mesa 的头只抄包里已有的 commit mesa 与 commit mesa-of 行，本脚本不看 mesa 树。没有这些行
  # 的旧包不打印。
  $cpHead = if ($ComponentRef) { $cpSrc } else { "$(& git -C $root rev-parse HEAD)".Trim() }
  $cpCommits = Get-PackageCommitLines $cpHead ((-not $ComponentRef) -and (Test-WorkTreeDirty $root)) @()
  foreach ($l in $cpCommits.Lines) { [Console]::WriteLine($l) }
  foreach ($l in $cpCommits.Note) { [Console]::WriteLine("NOTE $l") }
  foreach ($l in @(Get-Content -LiteralPath $cpInfo | Where-Object { $_ -match '^commit mesa(-of\s+\S+)?\s+[0-9a-f]{40}\s+[a-z0-9,]+' })) { [Console]::WriteLine("$l".TrimEnd()) }
  [Console]::WriteLine("COMPONENTS: $($cpRows.Count) component(s) for $cpDir (version $cpVer, sources at $(if ($ComponentRef) { "$ComponentRef = $($cpSrc.Substring(0, 9))" } else { "HEAD $(& git -C $root rev-parse --short HEAD)" }))")
  exit 0
}
# 档位与 -PkgInclude 在构建之前核对：名字写错时立即停止，不等构建到一半。
$profileParts = @(Get-ProfileParts $PkgProfile $PkgInclude)
# -ListParts：带上的部分名，每行一个。-TablesJson：两张表的 JSON。都不构建、不取构建名额、不建目录、不写文件。
if ($ListParts) {
  foreach ($p in $profileParts) { if ($p.Included) { [Console]::WriteLine($p.Name) } }
  exit 0
}
if ($TablesJson) {
  $abiList = @(Get-AbiHeaderList $root)
  $tables = [ordered]@{
    schema = 1
    profile = $PkgProfile
    pkg_include = @($PkgInclude | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    # paths 是按改动选组件用的路径（Trees、Paths 与按 AbiHeaders 带上的 ABI 头），trees 与 options 是计入内容标识的输入
    components = @(foreach ($c in $ComponentTable) {
      $paths = @($c['Trees']) + @($c['Paths']) + @(if ($c['AbiHeaders']) { $abiList })
      [ordered]@{ name = $c.Name; paths = @($paths | Where-Object { $_ } | Select-Object -Unique); trees = @($c['Trees'] | Where-Object { $_ })
                  options = @($c['Options'] | Where-Object { $_ }); marker = $c.Marker }
    })
    parts = @(foreach ($p in $profileParts) { [ordered]@{ name = $p.Name; components = @($p.Components); included = $p.Included; why = $p.Why; what = $p.What } })
    # 包档位表（接口级别）：判据文件写的 Package 换成这里的档位名，出包时换成 DDI_LEVEL
    variants = @(foreach ($v in $PackageVariants) { [ordered]@{ name = $v.Name; ddi_level = $v.DdiLevel; what = $v.What } })
  }
  [Console]::WriteLine(($tables | ConvertTo-Json -Depth 5 -Compress))
  exit 0
}
$onlyList = @(Resolve-BuildOnlyComponents $Only $ComponentTable)
if ($Overlay -and -not $onlyList.Count) {
  throw '-Overlay requires -Only <component[,component...]> (e.g. -Overlay -Only kmd)'
}
$headShort = "$(& git -C $root rev-parse --short=9 HEAD 2>$null)".Trim()
if ($headShort -notmatch '^[0-9a-f]+$') { $headShort = 'nogit' }
# 构建标识不含点分四段数字，既供 ddi.c loaded 行写出、供 board-run -Fast 核对，又不触发 Test-DriverVersion 的版本串校验。
$driverBuildId = "$stamp-$headShort"
$withOpenCl = [bool](@($profileParts | Where-Object { $_.Name -eq 'opencl' -and $_.Included }).Count)
$withLinux = [bool](@($profileParts | Where-Object { $_.Name -eq 'linux' -and $_.Included }).Count)
$withMcdm = [bool](@($profileParts | Where-Object { $_.Name -eq 'mcdm' -and $_.Included }).Count)
# dev 档：vulkan\ 里两个注册名的 DLL 建成 wddm\ 同名实体的硬链接（同一份字节，不各存一份）
$linkVkDup = $PkgProfile -eq 'dev'
# 组件选项 Profile 的取值；build-info.txt 的 profile 一行以同一列表开头（Get-PackageProfileOption 按它读回）
$profileOption = Format-ProfileOption $PkgProfile $profileParts
$partsIn = @($profileParts | Where-Object Included)
$partsOut = @($profileParts | Where-Object { -not $_.Included })
$profileLine = "profile        $PkgProfile  parts $($profileOption.Split(':')[1]); why: $(if ($partsIn.Count) { @($partsIn | ForEach-Object { "$($_.Name) = $($_.Why)" }) -join ', ' } else { 'none' }); left out: $(if ($partsOut.Count) { @($partsOut | ForEach-Object { "$($_.Name) = $($_.What)" }) -join '; ' } else { 'none' })$(if ($linkVkDup) { '; vulkan\vulkan_panfrost.dll and vulkan\libgallium_wgl.dll are NTFS hard links to the wddm\ *_arm64.dll entities' })"

$logDir = Join-Path $root "logs\build\$stamp"
$out = Join-Path $root "out\$stamp"
New-Item -ItemType Directory -Force $logDir | Out-Null
$console = [Collections.Generic.List[string]]::new()
function Say([string]$s) { $console.Add($s); [Console]::WriteLine($s) }
function Save-Console { [IO.File]::WriteAllLines((Join-Path $logDir 'build.txt'), [string[]]$console, $utf8) }
function Fail([string]$s) { Say "FAILED: $s"; Save-Console; throw $s }
# 内核驱动的版本核对。版本号经 MSBuild 属性进两处：.rc 的版本资源（FileVersion）与 C 代码的版本串（工程在编译
# 之前按同一个属性写生成的版本头，驱动在日志与诊断出参里报告它）。FileVersion 相同只证明 .rc 重编了；包含版本头的
# 源文件是否也按本次版本号重编，要在 .sys 的字节里找版本串：以 NUL 结尾的 ASCII 串 a.b.c.d 至少有一个，且全部等于
# 本次版本号（旧版本号或缺省的 0.0.0.0 留在映像里时停止）。$WithString 为假的工程（输入音频驱动）C 代码不用版本号。
function Test-DriverVersion([string]$what, [string]$sys, [bool]$WithString) {
  $fv = [Diagnostics.FileVersionInfo]::GetVersionInfo($sys).FileVersion
  if ($fv -ne $Version) { Fail "$what sys FileVersion is $fv, want $Version (the .rc version resource is not from this build): $sys" }
  if (-not $WithString) { Say "  $what version: FileVersion $fv"; return }
  $text = [Text.Encoding]::Latin1.GetString([IO.File]::ReadAllBytes($sys))
  $found = @([regex]::Matches($text, '(?<![\d.])\d{1,5}\.\d{1,5}\.\d{1,5}\.\d{1,5}(?=\x00)') | ForEach-Object { $_.Value } | Sort-Object -Unique)
  if ($found.Count -eq 0) { Fail "$what sys carries no ASCII version string, want $Version (the generated version header did not reach the code): $sys" }
  if ($found.Count -ne 1 -or $found[0] -ne $Version) { Fail "$what sys carries the ASCII version string(s) $($found -join ', '), want only $Version (a source file that includes the generated version header was not rebuilt): $sys" }
  Say "  $what version: FileVersion $fv, embedded string $($found[0])"
}
$infverif = "$pkgs\Microsoft.Windows.WDK.x64.10.0.26100.6584\c\tools\10.0.26100.0\x64\infverif.exe"   # x64 主机版（ARM64 WDK 包里只有 ARM64 版）
# infverif 的模式表（纯函数；tools\build.ps1 与 idd\build.ps1 各有一份逐字相同的副本，改一处要同时改另一处）。
# 开发侧的 INF 校验（inf-verif）按文本读本文件这张表：每行保持 '<名>.inf' { return @{ Args = ... 的写法。
# 本项目的 INF 一律按通用驱动的要求核对（声明式与驱动包隔离）；社区驱动的 INF 归上游，它们把 .sys 装进
# DIRID 12，/w 报 1322，改用缺省模式。表外的名字直接报错，新加的 INF 不会悄悄按缺省模式核对。
function Get-InfVerifMode([string]$InfName) {
  $project = @('/w', '/v')
  $why = 'Windows Driver requirements (declarative and driver package isolation)'
  switch ([IO.Path]::GetFileName($InfName).ToLowerInvariant()) {
    'rk3588gpu.inf'       { return @{ Args = $project; Reason = $why } }
    'rk3588gpu-mcdm.inf'  { return @{ Args = $project; Reason = $why } }
    'rk3588hdmirx.inf'    { return @{ Args = $project; Reason = $why } }
    'rk3588hdmirxaud.inf' { return @{ Args = $project; Reason = $why } }
    'rk3588idd.inf'       { return @{ Args = $project; Reason = $why } }
    'rk3588idd-ext.inf'   { return @{ Args = $project; Reason = $why } }
    'rk3588usbc.inf'      { return @{ Args = $project; Reason = $why } }
    'rk3588regpeek.inf'   { return @{ Args = $project; Reason = $why } }
    'pl330dma.inf'        { return @{ Args = @('/v'); Reason = 'third-party community driver: its INF copies pl330dma.sys to DIRID 12 (1322 under /w)' } }
    'rk3xi2c.inf'         { return @{ Args = @('/v'); Reason = 'third-party community driver: its INF copies rk3xi2c.sys to DIRID 12 (1322 under /w)' } }
    default { throw "no infverif mode for '$InfName' (add it to Get-InfVerifMode)" }
  }
}
# 按模式表核对一份盖章 INF：日志第一行写模式与理由，屏幕只打印 ERROR、WARNING、INF is 三类行；退出码非 0
# 即停。本项目的 INF（模式表里带 /w 的一类）有任何 WARNING 行即停：出包要求本项目的全部 INF 通过
# infverif /w /v（警告不改就进包，装机时才暴露），而 infverif 遇到 WARNING 仍以 0 退出、打印 INF is VALID。社区驱动的 INF（缺省模式）归上游，
# WARNING 只计数。核完一份写一行结论 "infverif ok (<INF 名>, <模式>, <n> warning(s))"（与 idd\build.ps1 同一格式），
# 同时记进 $ivResults，build-info.txt 的 infverif 一行逐份列出。
$ivResults = [Collections.Generic.List[string]]::new()
function Invoke-InfVerifCheck([string]$InfPath, [string]$LogName) {
  $mode = Get-InfVerifMode $InfPath
  $ivArgs = $mode.Args
  $infName = Split-Path -Leaf $InfPath
  $modeText = $ivArgs -join ' '
  $log = Join-Path $logDir $LogName
  $infNormHash = Get-InfNormalizedHash ([IO.File]::ReadAllText($InfPath, [Text.Encoding]::ASCII)) $ivArgs
  if (-not $Clean -and $env:GPUWIN_NO_INFVERIF_CACHE -ne '1') {
    $cached = Test-InfVerifCache $root $infName $infNormHash
    if ($cached) {
      [IO.File]::WriteAllLines($log, [string[]]@("mode: $modeText ($($mode.Reason))", "cached: INF unchanged (hash $infNormHash)", "result: $($cached.result)"), $utf8)
      Say "  infverif ok ($infName, $modeText, cached: INF unchanged)"
      $script:ivResults.Add("$($cached.result)")
      return
    }
  }
  $iv = @("mode: $modeText ($($mode.Reason))") + @(& $infverif @ivArgs $InfPath 2>&1 | ForEach-Object { "$_" })
  $ivExit = $LASTEXITCODE
  [IO.File]::WriteAllLines($log, [string[]]$iv, $utf8)
  $iv | Where-Object { $_ -match 'ERROR|WARNING|INF is' } | ForEach-Object { Say "  $_" }
  if ($ivExit -ne 0) { Fail "infverif ($infName) exit $ivExit, see $log" }
  $warn = @($iv | Where-Object { $_ -match 'WARNING' }).Count
  if ($warn -ne 0 -and $ivArgs -contains '/w') { Fail "infverif ($infName, $modeText): $warn warning(s), want 0 for a project INF (the WARNING lines are above), see $log" }
  $resText = "$infName $modeText $warn warning(s)$(if ($ivArgs -notcontains '/w') { ' (third-party)' })"
  if ($env:GPUWIN_NO_INFVERIF_CACHE -ne '1') { Save-InfVerifCache $root $infName $infNormHash $resText }
  Say "  infverif ok ($infName, $modeText, $warn warning(s))"
  $script:ivResults.Add($resText)
}
# 核 x86 UMD 的导出名（peview.ps1 只解析 PE32+）；路径同 umdfwd\build-umdfwd.ps1
$dumpbin = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\dumpbin.exe'
foreach ($t in $msbuild, $signtool, $inf2cat, $infverif, $dumpbin) { if (-not (Test-Path -LiteralPath $t)) { Fail "tool not found: $t" } }
$firmware = Join-Path $root 'firmware\mali_csffw.bin'
if (-not (Test-Path -LiteralPath $firmware)) { Fail "firmware not found: $firmware (both INFs put it in the package)" }
# 只取 Get-PeViews（不带 -Path 点源不输出），核对 ICD 转发 DLL 的两个视图
. (Join-Path $root 'umdfwd\peview.ps1')

Say "rk3588gpu build $Version ($stamp, wddm(+umd: arm64x shim + arm64 + x64, + x86 for Wow)(+umd12: d3d12 shim + arm64 + x64 + x86)$(if ($WithHmft) { '(+hmft: h264/hevc shims + arm64 + x64 + x86)' })(+mjpgdec: arm64x shim + arm64 + x64 + x86)(+icd: arm64x forwarders + arm64 + x64 + x86)$(if ($withOpenCl) { '(+opencl)' })$(if ($withLinux) { '(+linux guest)' })$(if ($withMcdm) { '+mcdm' })+hdmirx$(if (-not $NoIdd) { '+idd' }), ddi level $DdiLevel)"
# -WithD3d12 已不起作用：包总是带 D3D12 驱动。给出时只写一行说明，现有命令与回归脚本不必修改。
if ($WithD3d12) { Say '-WithD3d12 is no longer needed: the package always carries the D3D12 driver' }
Say $profileLine
Say "root    $root"
Say "logs    $logDir"

# ---- 主机自测的通过记录 test\out\selftest-pass.txt（纯函数，tools\test\test-components.ps1 取出来单测） -------------------
# 记录的含义是"在 head 提交、干净的工作区上，run-changed.ps1 按 skip 一行跳过这些类之后选中的项全部通过"。
function Format-SelfTestPassRecord([string]$Head, [string]$Base, [string]$Skip, [string]$Result, [string]$Time, [string]$Log) {
  @("head     $Head", "base     $Base", "skip     $Skip", "result   $Result", "time     $Time", "log      $Log")
}
# 类名清单（逗号分隔）-> 去空白、小写、去重并排序后以逗号连接：次序不同的同一组类比较时相等。
function Get-SkipKindKey([string]$Skip) {
  @("$Skip" -split ',' | ForEach-Object { $_.Trim().ToLowerInvariant() } | Where-Object { $_ } | Sort-Object -Unique) -join ','
}
# -TestSincePass 能否以记录的提交为起点。$Text 是记录全文（没有记录时为空串），$Skip 是本次跳过的类。
# 返回 Head（能作起点时为记录的提交，否则 $null）与 Why（不能时的原因，写进标题行）。记录跳过的类与本次不同时不能
# 作起点：记录只说明它那一范围的项通过过。没有 skip 一行的记录写于自测不跳过任何类时，范围同样与本次不同。
# 记录的提交是否为 HEAD 的祖先由调用方另查（要运行 git）。
function Get-SelfTestPassBase([string]$Text, [string]$Skip) {
  $h = [regex]::Match("$Text", '(?m)^head\s+([0-9a-f]{40})\s*$')
  if (-not $h.Success) { return [pscustomobject]@{ Head = $null; Why = 'no pass record' } }
  $k = [regex]::Match("$Text", '(?m)^skip[ \t]+(\S*)\s*$')
  if (-not $k.Success) { return [pscustomobject]@{ Head = $null; Why = "pass record has no skip line, this run skips $Skip" } }
  if ((Get-SkipKindKey $k.Groups[1].Value) -ne (Get-SkipKindKey $Skip)) {
    return [pscustomobject]@{ Head = $null; Why = "pass record skips $($k.Groups[1].Value), this run skips $Skip" }
  }
  [pscustomobject]@{ Head = $h.Groups[1].Value; Why = '' }
}

# ---- 构建名额 ---------------------------------------------------------------------------------------------------------
# 第 1 步的主机自测就调 cl，名额从这里持有到脚本末尾。下面的 try 包住本脚本其余全部步骤（正文不缩进），
# 对应的 finally 在文件末尾：正常结束、Fail 抛出、Ctrl+C 中断时都释放名额。
# tools\lib\build-queue.ps1 不存在时用空实现代替排队锁，在场时行为不变。
$cpuHelper = Join-Path $root 'tools\lib\cpu-affinity.ps1'
if (Test-Path -LiteralPath $cpuHelper -PathType Leaf) { . $cpuHelper; $null = Set-GpuWinCpuPolicy 'all' }
$buildQueueHelper = Join-Path $root 'tools\lib\build-queue.ps1'
if (Test-Path -LiteralPath $buildQueueHelper -PathType Leaf) {
  . $buildQueueHelper
} else {
  function Enter-BuildQueue { param([Parameter(Mandatory)][string]$Name) $null }
  function Exit-BuildQueue { param($Queue) }
}
$queue = Enter-BuildQueue 'tools\build.ps1'
try {

# ---- 1. 主机自测 -----------------------------------------------------------------------------------------------------
# 缺省运行 test\run-changed.ps1：它按相对 main 的改动（含未提交与未跟踪的文件）选出编译检查与主机自测。打包工作树
# 相对 main 的改动就是这一包新并入的分支，这些分支的主机自测在提交钩子与验收时已经整套运行过。-FullTest 改为运行
# 整套 test\run.ps1。主机测试的结果缓存目录（主工作树的 tmp\ci-host\）不存在、或工作树里没有 test\run-changed.ps1
# 时直接运行整套 test\run.ps1，不依赖 tmp\ci-host\；缓存在场时照旧。
# run-changed.ps1 跳过 $selfTestSkip 两类（工具自测与文档检查）：它们测的是脚本与文档本身，合入前已由主机测试（tools\ci\host-ci.py）、合流时
# 由合流后的增量复测按同一份选测规则运行过；出包时要挡的是编进包的驱动源文件，由主机自测与编译检查覆盖。
# 要在出包的工作树上运行工具自测时，在该工作树里运行 tools\ci\host-ci.py。
function Get-SharedRepoRoot([string]$RepoRoot) {
  try {
    $commonDir = @(& git -C $RepoRoot rev-parse --path-format=absolute --git-common-dir 2>$null) | Select-Object -First 1
    if ($LASTEXITCODE -eq 0 -and $commonDir) {
      $cd = [IO.Path]::GetFullPath($commonDir.Trim())
      if ([IO.Path]::GetFileName($cd) -eq '.git') { return (Split-Path -Parent $cd) }
    }
  } catch { }
  return $RepoRoot
}
$selfTestSkip = 'tool,check'
$testResult = 'skipped (-SkipTest)'
if (-not $SkipTest) {
  $sharedRoot = Get-SharedRepoRoot $root
  $hasCiHostCache = Test-Path -LiteralPath (Join-Path $sharedRoot 'tmp\ci-host') -PathType Container
  $cacheBatchScript = Join-Path $root 'tools\pkg\build-batch.py'
  $testScript = 'test\run-changed.ps1'
  $testWhy = ''
  if ($FullTest) { $testScript = 'test\run.ps1'; $testWhy = ', -FullTest' }
  elseif (-not $hasCiHostCache) { $testScript = 'test\run.ps1'; $testWhy = ', host-ci cache (tmp/ci-host/) not found' }
  elseif (-not (Test-Path -LiteralPath (Join-Path $root $testScript))) { $testScript = 'test\run.ps1'; $testWhy = ', test\run-changed.ps1 not found' }
  # 选测的起点：缺省 main；-TestSincePass 时取通过记录里的提交，条件不满足时退回 main 并写明原因。
  # 通过记录的含义是"在该提交、干净的工作区上，run-changed.ps1 选中的项全部通过"；写下它的那一次，起点又是 main
  # 或更早的通过记录，因此从 main 起每一段提交涉及的项都通过过一次。起点必须是 HEAD 的祖先：否则两者之间的
  # 改动不是"上次通过之后新增的提交"，记录不能说明当前源码。
  $passFile = Join-Path $root 'test\out\selftest-pass.txt'
  $testBase = 'main'
  $testArgs = @()
  if ($testScript -eq 'test\run-changed.ps1') {
    $testArgs = @('-Skip', $selfTestSkip)
    $testWhy += ", -Skip ${selfTestSkip}: tool and doc-lint left to the host test before merge"
  }
  if ($testScript -eq 'test\run-changed.ps1' -and $TestSincePass) {
    $passText = if (Test-Path -LiteralPath $passFile) { [IO.File]::ReadAllText($passFile) } else { '' }
    $pass = Get-SelfTestPassBase $passText $selfTestSkip
    if (-not $pass.Head) {
      $testWhy += ", -TestSincePass: $($pass.Why), base main"
    } else {
      & git -C $root merge-base --is-ancestor $pass.Head HEAD 2>$null
      if ($LASTEXITCODE -eq 0) {
        $testBase = $pass.Head
        $testArgs += @('-Base', $pass.Head)
        $testWhy += ", -TestSincePass: base $($pass.Head)"
      } else {
        $testWhy += ", -TestSincePass: recorded commit $($pass.Head) is not an ancestor of HEAD, base main"
      }
    }
  }
  # 结果缓存（tools\ci\host-ci.py 的 tmp\ci-host\cache.json）：本次选中的项在上一次主机测试里以相同的输入 PASS 过
  # 时不重跑，标题行与 build-info 的 self-test 一行写出处。只在按改动选测时查：-FullTest 跑整套，范围与主机测试的选测
  # 不同。查不出、有一项对不上或 python 不在 PATH 时照跑——缓存只用来省掉重跑，不用来改变结论。
  $cacheHit = ''
  if ($CachedSelfTest -and $testScript -eq 'test\run-changed.ps1') {
    if (-not (Test-Path -LiteralPath $cacheBatchScript -PathType Leaf)) {
      Say '  host-ci result cache not asked: tools\pkg\build-batch.py not found'
    } else {
      $cachePy = Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
      if (-not $cachePy) {
        Say '  host-ci result cache not asked: python not found on PATH'
      } else {
        $cacheLines = @(& $cachePy.Source -I $cacheBatchScript --selftest-cache `
          --base $testBase --root $root 2>&1 | ForEach-Object { "$_" })
        $cacheExit = $LASTEXITCODE
        [IO.File]::WriteAllLines((Join-Path $logDir 'selftest-cache.txt'), [string[]]$cacheLines, $utf8)
        $cacheLines | Where-Object { $_ -match '^SELFTEST-CACHE ' } | ForEach-Object { Say "  $_" }
        if ($cacheExit -eq 0) { $cacheHit = (@($cacheLines | Where-Object { $_ -match '^SELFTEST-CACHE HIT ' }))[-1] }
      }
    }
  }
  if ($cacheHit) {
    Say "=== host self-test (test\run-changed.ps1$testWhy, cached: not run again)"
    # 出处进包的 build-info：哪个运行目录（主机测试的 tmp/ci-host/<运行>/）的 PASS、覆盖了哪几项
    $testResult = 'cached: ' + ($cacheHit -replace '^SELFTEST-CACHE HIT ', '')
  } else {
    Say "=== host self-test ($testScript$testWhy)"
    $testStart = Get-Date
    $t = & pwsh -NoProfile -File (Join-Path $root $testScript) @testArgs 2>&1 | ForEach-Object { "$_" }
    $testExit = $LASTEXITCODE
    [IO.File]::WriteAllLines((Join-Path $logDir 'selftest.txt'), [string[]]$t, $utf8)
    # 各测试组的原始输出只复制本次自测写过的：run-changed.ps1 没有选中某一组时，test\out\ 里的同名文件是以前某次
    # 运行留下的，复制进日志目录会被当作本包的结果。
    foreach ($n in 'compare.txt', 'hosttest.txt', 'fwparse-py.txt', 'hosttest-fwparse.txt', 'hosttest-pt.txt') {
      $p = Join-Path $root "test\out\$n"
      if ((Test-Path -LiteralPath $p) -and (Get-Item -LiteralPath $p).LastWriteTime -ge $testStart) { Copy-Item -LiteralPath $p (Join-Path $logDir "selftest-$n") }
    }
    $t | Select-Object -Last 4 | ForEach-Object { Say "  $_" }
    if ($testExit -ne 0) { Fail "host self-test failed ($testScript exit $testExit), see $logDir\selftest.txt" }
    if ($testScript -eq 'test\run.ps1') {
      $testResult = ($t | Where-Object { $_ -match '^fwparse.py vs hosttest|^SELFTEST|^RESULT' }) -join '; '
    } elseif ($t -contains 'run-changed: nothing to run') {
      $testResult = "nothing to run (no host-test input changed since $testBase)"
    } else {
      $testResult = ($t | Where-Object { $_ -match '^RUN-CHANGED: ' }) -join '; '
      if (-not $testResult) { Fail "host self-test: test\run-changed.ps1 exit 0 without a RUN-CHANGED line, see $logDir\selftest.txt" }
      if ($testBase -ne 'main') { $testResult += " (base $testBase)" }
    }
    # 通过记录：只在 run-changed.ps1 通过、且工作区除 driver\gpuversion.h（出包时改写的版本头）之外没有改动与
    # 未跟踪的文件时写。工作区有别的改动时，通过的是"提交加上这些改动"，不能当作该提交的记录。
    if ($testScript -eq 'test\run-changed.ps1') {
      $dirty = @(& git -C $root status --porcelain 2>&1 | ForEach-Object { "$_" } | Where-Object { $_ -and $_ -notmatch '^.. driver/gpuversion\.h$' })
      $headNow = "$(& git -C $root rev-parse HEAD 2>&1)".Trim()
      if ($headNow -match '^[0-9a-f]{40}$' -and -not $dirty.Count) {
        New-Item -ItemType Directory -Force (Split-Path $passFile -Parent) | Out-Null
        $passLines = Format-SelfTestPassRecord $headNow $testBase $selfTestSkip $testResult ((Get-Date).ToString('yyyy-MM-dd HH:mm:ss zzz')) "$logDir\selftest.txt"
        [IO.File]::WriteAllLines($passFile, [string[]]$passLines, $utf8)
        Say "  self-test pass record: $passFile (head $headNow, base $testBase, skip $selfTestSkip)"
      } else {
        Say "  self-test pass record not written: the work tree has $($dirty.Count) modified or untracked path(s) besides driver\gpuversion.h"
      }
    }
  }
}

# ---- 1c. 叠加件快速出包路径（-Overlay -Only <组件,…>）：只编/签变动组件，未变组件硬链接沿用、不重盖版本号 ----
$env:VSLANG = '1033'
$msTarget = if ($Clean) { 'Rebuild' } else { 'Build' }   # 缺省增量；-Clean 全量
$msNugetArgs = @(if ($env:RK3588GPU_NUGET_ROOT) { "/p:R5tPkg=$($pkgs.TrimEnd('\', '/'))/" })
if ($Overlay) {
  Say "=== overlay build (-Only $($onlyList -join ','), DdiLevel $DdiLevel, build $driverBuildId)"
  New-Item -ItemType Directory -Force $out | Out-Null
  $ovFormalConfig = ($env:GPUWIN_OVERLAY_FASTLINK -ne '1')
  $ovBaseDir = ''
  $ovBaseVer = ''
  $ovBaseComps = [ordered]@{}
  if ($BasePkg) {
    $ovBaseDir = [IO.Path]::GetFullPath($BasePkg)
    $ovBaseInfo = Join-Path $ovBaseDir 'build-info.txt'
    if (-not (Test-Path -LiteralPath $ovBaseInfo -PathType Leaf)) { Fail "-BasePkg has no build-info.txt: $ovBaseDir" }
    foreach ($bl in [IO.File]::ReadAllLines($ovBaseInfo, $utf8)) {
      if (-not $ovBaseVer -and $bl -match '^version\s+(\S+)') { $ovBaseVer = $Matches[1] }
      elseif ($bl -match '^component\s+(\S+)\s+(\S+)') { $ovBaseComps[$Matches[1]] = $Matches[2] }
    }
    Say "  overlay base: $ovBaseDir (version $ovBaseVer)"
  }
  $ovDate = $now.AddDays(-1).ToString('MM/dd/yyyy', [Globalization.CultureInfo]::InvariantCulture)
  $ovCert = Get-ChildItem Cert:\CurrentUser\My -ErrorAction SilentlyContinue | Where-Object Subject -eq $certSubject | Select-Object -First 1
  $ovKmdSysSha = ''
  $ovVkIcdJson = ''
  $ovNeedSign = [bool](@($onlyList | Where-Object { $_ -in @('kmd', 'hdmirx', 'hdmirxaud', 'umd-d3d', 'umd-d3d12') }).Count)
  if ($ovNeedSign -and -not $ovCert) { Fail "test certificate '$certSubject' not found in Cert:\CurrentUser\My" }

  if ($onlyList -contains 'kmd') {
    $ovSys = Get-DriverSysPath $root $DdiLevel $false
    $ovLog = Join-Path $logDir 'build-arm64-overlay.log'
    Say "=== overlay msbuild (kmd wddm, ARM64 Release-ddi$DdiLevel, $msTarget, formal=$ovFormalConfig)"
    $ovArgs = @((Join-Path $root 'driver\rk3588gpu.vcxproj'), "/t:$msTarget", '/m', '/p:Configuration=Release', '/p:Platform=ARM64',
      '/p:SignMode=Off', '/p:SpectreMitigation=false', "/p:Rk3588GpuVersion=$Version", "/p:Rk3588GpuBuildId=$driverBuildId",
      "/p:RkgDdiLevel=$DdiLevel", '/p:RkgMcdm=0') + $msNugetArgs
    if (-not $ovFormalConfig) { $ovArgs += '/p:RkgFastLink=1' }
    $ovArgs += @('/nologo', '/v:minimal', "/flp:LogFile=$ovLog;Verbosity=normal;Encoding=UTF-8")
    & $msbuild @ovArgs | ForEach-Object { Say "  $_" }
    $ovExit = $LASTEXITCODE
    $ovDiag = @(Select-String -LiteralPath $ovLog -Pattern '\b(warning|error) [A-Z]+\d+' | ForEach-Object { $_.Line.Trim() })
    if ($ovExit -ne 0 -or $ovDiag.Count -ne 0) {
      $ovDiag | ForEach-Object { Say "  $_" }
      Fail "overlay msbuild (kmd) exit $ovExit, $($ovDiag.Count) warning/error lines (see $ovLog)"
    }
    if (-not (Test-Path -LiteralPath $ovSys -PathType Leaf)) { Fail "overlay msbuild ok but sys not found: $ovSys" }
    Test-DriverVersion 'wddm' $ovSys $true
    $ovWddm = Join-Path $out 'wddm'
    New-Item -ItemType Directory -Force $ovWddm | Out-Null
    # 未变的 wddm\ 伴随件（固件、UMD/D3D12/ICD/MFT 垫片与实体）从基线包硬链接沿用，不重编、不重盖版本号。
    if ($ovBaseDir -and (Test-Path -LiteralPath (Join-Path $ovBaseDir 'wddm') -PathType Container)) {
      foreach ($bf in @(Get-ChildItem -LiteralPath (Join-Path $ovBaseDir 'wddm') -File)) {
        if ($bf.Name -iin @('rk3588gpu.sys', 'rk3588gpu.inf', 'rk3588gpu.cat')) { continue }
        [void](Copy-PkgHardLink $bf.FullName (Join-Path $ovWddm $bf.Name))
      }
      $baseInfPath = Join-Path $ovBaseDir 'wddm\rk3588gpu.inf'
      $srcInfText = if (Test-Path -LiteralPath $baseInfPath -PathType Leaf) { [IO.File]::ReadAllText($baseInfPath, [Text.Encoding]::ASCII) } else { [IO.File]::ReadAllText((Join-Path $root 'driver\rk3588gpu.inf'), [Text.Encoding]::ASCII) }
    } else {
      Copy-Item -LiteralPath $firmware $ovWddm -Force
      $srcInfText = [IO.File]::ReadAllText((Join-Path $root 'driver\rk3588gpu.inf'), [Text.Encoding]::ASCII)
    }
    Copy-Item -LiteralPath $ovSys (Join-Path $ovWddm 'rk3588gpu.sys') -Force
    $stampedInf = [regex]::Replace($srcInfText, '(?m)^DriverVer\s*=.*$', "DriverVer   = $ovDate,$Version")
    [IO.File]::WriteAllText((Join-Path $ovWddm 'rk3588gpu.inf'), $stampedInf, [Text.Encoding]::ASCII)
    Invoke-InfVerifCheck (Join-Path $ovWddm 'rk3588gpu.inf') 'infverif-wddm-overlay.txt'
    & $signtool sign /fd sha256 /sha1 $ovCert.Thumbprint /s My (Join-Path $ovWddm 'rk3588gpu.sys') 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail "overlay signtool (kmd sys) failed ($LASTEXITCODE)" }
    & $inf2cat /os:Server10_arm64 "/driver:$ovWddm" 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail "overlay inf2cat (kmd) failed ($LASTEXITCODE)" }
    & $signtool sign /fd sha256 /sha1 $ovCert.Thumbprint /s My (Join-Path $ovWddm 'rk3588gpu.cat') 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail "overlay signtool (kmd cat) failed ($LASTEXITCODE)" }
    $ovKmdSysSha = Get-FastSha256 (Join-Path $ovWddm 'rk3588gpu.sys')
  }

  if ($onlyList -contains 'hdmirx') {
    $ovHrxSys = Join-Path $root 'hdmirx\build\ARM64\Release\rk3588hdmirx.sys'
    $ovHrxLog = Join-Path $logDir 'build-hdmirx-overlay.log'
    & $msbuild (Join-Path $root 'hdmirx\rk3588hdmirx.vcxproj') "/t:$msTarget" '/m' '/p:MultiProcessorCompilation=true' '/p:Configuration=Release' '/p:Platform=ARM64' '/p:SignMode=Off' '/p:SpectreMitigation=false' "/p:Rk3588HdmiRxVersion=$Version" @msNugetArgs '/nologo' '/v:minimal' "/flp:LogFile=$ovHrxLog;Verbosity=normal;Encoding=UTF-8" | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE -ne 0) { Fail "overlay msbuild (hdmirx) exit $LASTEXITCODE" }
    Test-DriverVersion 'hdmirx' $ovHrxSys $true
    $ovHrxDir = Join-Path $out 'hdmirx'
    New-Item -ItemType Directory -Force $ovHrxDir | Out-Null
    Copy-Item -LiteralPath $ovHrxSys $ovHrxDir -Force
    $hrxText = [regex]::Replace([IO.File]::ReadAllText((Join-Path $root 'hdmirx\rk3588hdmirx.inf'), [Text.Encoding]::ASCII), '(?m)^DriverVer\s*=.*$', "DriverVer   = $ovDate,$Version")
    [IO.File]::WriteAllText((Join-Path $ovHrxDir 'rk3588hdmirx.inf'), $hrxText, [Text.Encoding]::ASCII)
    Invoke-InfVerifCheck (Join-Path $ovHrxDir 'rk3588hdmirx.inf') 'infverif-hdmirx-overlay.txt'
    & $signtool sign /fd sha256 /sha1 $ovCert.Thumbprint /s My (Join-Path $ovHrxDir 'rk3588hdmirx.sys') 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail 'overlay signtool (hdmirx sys) failed' }
    & $inf2cat /os:Server10_arm64 "/driver:$ovHrxDir" 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail 'overlay inf2cat (hdmirx) failed' }
    & $signtool sign /fd sha256 /sha1 $ovCert.Thumbprint /s My (Join-Path $ovHrxDir 'rk3588hdmirx.cat') 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail 'overlay signtool (hdmirx cat) failed' }
  }

  if ($onlyList -contains 'hdmirxaud') {
    $ovAudSys = Join-Path $root 'hdmirxaud\build\ARM64\Release\rk3588hdmirxaud.sys'
    $ovAudLog = Join-Path $logDir 'build-hdmirxaud-overlay.log'
    & $msbuild (Join-Path $root 'hdmirxaud\rk3588hdmirxaud.vcxproj') "/t:$msTarget" '/m' '/p:MultiProcessorCompilation=true' '/p:Configuration=Release' '/p:Platform=ARM64' '/p:SignMode=Off' '/p:SpectreMitigation=false' "/p:Rk3588HdmiRxAudVersion=$Version" @msNugetArgs '/nologo' '/v:minimal' "/flp:LogFile=$ovAudLog;Verbosity=normal;Encoding=UTF-8" | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE -ne 0) { Fail "overlay msbuild (hdmirxaud) exit $LASTEXITCODE" }
    Test-DriverVersion 'hdmirxaud' $ovAudSys $false
    $ovAudDir = Join-Path $out 'hdmirxaud'
    New-Item -ItemType Directory -Force $ovAudDir | Out-Null
    Copy-Item -LiteralPath $ovAudSys $ovAudDir -Force
    $audText = [regex]::Replace([IO.File]::ReadAllText((Join-Path $root 'hdmirxaud\rk3588hdmirxaud.inf'), [Text.Encoding]::ASCII), '(?m)^DriverVer\s*=.*$', "DriverVer   = $ovDate,$Version")
    [IO.File]::WriteAllText((Join-Path $ovAudDir 'rk3588hdmirxaud.inf'), $audText, [Text.Encoding]::ASCII)
    Invoke-InfVerifCheck (Join-Path $ovAudDir 'rk3588hdmirxaud.inf') 'infverif-hdmirxaud-overlay.txt'
    & $signtool sign /fd sha256 /sha1 $ovCert.Thumbprint /s My (Join-Path $ovAudDir 'rk3588hdmirxaud.sys') 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail 'overlay signtool (hdmirxaud sys) failed' }
    & $inf2cat /os:Server10_arm64 "/driver:$ovAudDir" 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail 'overlay inf2cat (hdmirxaud) failed' }
    & $signtool sign /fd sha256 /sha1 $ovCert.Thumbprint /s My (Join-Path $ovAudDir 'rk3588hdmirxaud.cat') 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail 'overlay signtool (hdmirxaud cat) failed' }
  }

  if ($onlyList -contains 'vmon') {
    $ovIddArgs = @('-Version', $Version, '-CertSubject', $certSubject) + @(if ($Clean) { '-Clean' })
    $ovIb = @(& pwsh -NoProfile -File (Join-Path $root 'idd\build.ps1') @ovIddArgs 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Fail "overlay idd\build.ps1 failed (exit $LASTEXITCODE)" }
    $ovIddOut = @($ovIb | Where-Object { $_ -match '^output: (.+)$' } | Select-Object -Last 1)
    if (-not $ovIddOut.Count) { Fail 'overlay idd\build.ps1 printed no output: line' }
    $ovIddSrc = ($ovIddOut[0] -replace '^output: ', '').Trim()
    $ovIddDst = Join-Path $out 'idd'
    New-Item -ItemType Directory -Force $ovIddDst | Out-Null
    Copy-Item -Path (Join-Path $ovIddSrc '*') -Destination $ovIddDst -Recurse -Force
  }

  if ($onlyList -contains 'umd-vk-gl') {
    # Vulkan 叠加件：不跑 MSBuild、不签名，只取 PanVK ICD 文件并写出 VK_DRIVER_FILES 可直接指向的 vulkan\panfrost_icd.aarch64.json。
    $ovVkSrc = if ($VulkanPkg) { [IO.Path]::GetFullPath($VulkanPkg) } else {
      $mo = Join-Path $root 'mesa\out'
      $mc = if (Test-Path -LiteralPath $mo) { Get-ChildItem -LiteralPath $mo -Directory | Where-Object Name -match '^\d{8}-\d{6}$' | Sort-Object Name -Descending | Select-Object -First 1 } else { $null }
      if ($mc) { $mc.FullName } else { '' }
    }
    if (-not $ovVkSrc -or -not (Test-Path -LiteralPath (Join-Path $ovVkSrc 'vulkan_panfrost_arm64.dll') -PathType Leaf)) {
      Fail "overlay umd-vk-gl: PanVK ICD package not found (give -VulkanPkg)"
    }
    $ovVkDir = Join-Path $out 'vulkan'
    New-Item -ItemType Directory -Force $ovVkDir | Out-Null
    [void](Copy-PkgHardLink (Join-Path $ovVkSrc 'vulkan_panfrost_arm64.dll') (Join-Path $ovVkDir 'vulkan_panfrost.dll'))
    if (Test-Path -LiteralPath (Join-Path $ovVkSrc 'libgallium_wgl_arm64.dll') -PathType Leaf) {
      [void](Copy-PkgHardLink (Join-Path $ovVkSrc 'libgallium_wgl_arm64.dll') (Join-Path $ovVkDir 'libgallium_wgl.dll'))
    }
    foreach ($fn in 'install-vulkan.ps1', 'build-info.txt', 'opengl32.dll') {
      $fp = Join-Path $ovVkSrc $fn
      if (Test-Path -LiteralPath $fp -PathType Leaf) { [void](Copy-PkgHardLink $fp (Join-Path $ovVkDir $fn)) }
    }
    $vkJi = Get-Content -LiteralPath (Join-Path $ovVkSrc 'panfrost_icd.aarch64.json') -Raw | ConvertFrom-Json
    $vkJsonText = (@"
{
    "ICD": {
        "api_version": "$($vkJi.ICD.api_version)",
        "library_arch": "$($vkJi.ICD.library_arch)",
        "library_path": ".\\vulkan_panfrost.dll"
    },
    "file_format_version": "$($vkJi.file_format_version)"
}
"@ -replace "`r`n", "`n") + "`n"
    [IO.File]::WriteAllText((Join-Path $ovVkDir 'panfrost_icd.aarch64.json'), $vkJsonText, $utf8)
    $ovVkIcdJson = 'vulkan\panfrost_icd.aarch64.json'
  }

  if (($onlyList -contains 'umd-d3d' -or $onlyList -contains 'umd-d3d12') -and ($onlyList -notcontains 'kmd')) {
    # D3D10/11 或 D3D12 用户态叠加件：未变的 rk3588gpu.sys 与其余伴随件从 -BasePkg 硬链接沿用，不重编 KMD；
    # 垫片由 umdfwd\build-umdfwd.ps1（输入哈希缓存）生成并同步重签 wddm\.cat。
    $ovWddm = Join-Path $out 'wddm'
    New-Item -ItemType Directory -Force $ovWddm | Out-Null
    if ($ovBaseDir -and (Test-Path -LiteralPath (Join-Path $ovBaseDir 'wddm') -PathType Container)) {
      foreach ($bf in @(Get-ChildItem -LiteralPath (Join-Path $ovBaseDir 'wddm') -File)) {
        if ($bf.Name -iin @('rk3588gpu.inf', 'rk3588gpu.cat')) { continue }
        [void](Copy-PkgHardLink $bf.FullName (Join-Path $ovWddm $bf.Name))
      }
      $srcInfText = [IO.File]::ReadAllText((Join-Path $ovBaseDir 'wddm\rk3588gpu.inf'), [Text.Encoding]::ASCII)
    } else {
      $srcInfText = [IO.File]::ReadAllText((Join-Path $root 'driver\rk3588gpu.inf'), [Text.Encoding]::ASCII)
    }
    if ($onlyList -contains 'umd-d3d') {
      if ($UmdDll -and $UmdX64Dll) {
        $ovFwd = Join-Path $root "out\umdfwd\$stamp-ov-d3d"
        & pwsh -NoProfile -File (Join-Path $root 'umdfwd\build-umdfwd.ps1') -Arm64Umd $UmdDll -X64Umd $UmdX64Dll -FileVersion $Version -OutDir $ovWddm -WorkDir $ovFwd -NoCache:$Clean 2>&1 | ForEach-Object { Say "  $_" }
        if ($LASTEXITCODE -ne 0) { Fail "overlay build-umdfwd (umd-d3d) exit $LASTEXITCODE" }
      }
      if ($UmdX86Dll -and (Test-Path -LiteralPath $UmdX86Dll -PathType Leaf)) {
        [void](Copy-PkgHardLink $UmdX86Dll (Join-Path $ovWddm 'rk3588gpu_umd_x86.dll'))
      }
    }
    if ($onlyList -contains 'umd-d3d12') {
      if ($D3d12Dll -and $D3d12X64Dll) {
        $ovFwd12 = Join-Path $root "out\umdfwd\$stamp-ov-d3d12"
        & pwsh -NoProfile -File (Join-Path $root 'umdfwd\build-umdfwd.ps1') -Arm64Dll $D3d12Dll -X64Dll $D3d12X64Dll -OutputName 'rk3588gpu_umd12.dll' -Arm64Target 'rk3588gpu_umd12_arm64.dll' -X64Target 'rk3588gpu_umd12_x64.dll' -ShimSource 'd3d12shim.c' -Kind 'd3d12' -RequiredExport 'OpenAdapter12' -FileVersion $Version -OutDir $ovWddm -WorkDir $ovFwd12 -NoCache:$Clean 2>&1 | ForEach-Object { Say "  $_" }
        if ($LASTEXITCODE -ne 0) { Fail "overlay build-umdfwd (umd-d3d12) exit $LASTEXITCODE" }
      }
      if ($D3d12X86Dll -and (Test-Path -LiteralPath $D3d12X86Dll -PathType Leaf)) {
        [void](Copy-PkgHardLink $D3d12X86Dll (Join-Path $ovWddm 'rk3588gpu_umd12_x86.dll'))
      }
    }
    $stampedInf = [regex]::Replace($srcInfText, '(?m)^DriverVer\s*=.*$', "DriverVer   = $ovDate,$Version")
    [IO.File]::WriteAllText((Join-Path $ovWddm 'rk3588gpu.inf'), $stampedInf, [Text.Encoding]::ASCII)
    Invoke-InfVerifCheck (Join-Path $ovWddm 'rk3588gpu.inf') 'infverif-wddm-umd-overlay.txt'
    if (Test-Path -LiteralPath (Join-Path $ovWddm 'rk3588gpu.sys') -PathType Leaf) {
      $ovKmdSysSha = Get-FastSha256 (Join-Path $ovWddm 'rk3588gpu.sys')
      & $inf2cat /os:Server10_arm64 "/driver:$ovWddm" 2>&1 | ForEach-Object { Say "  $_" }
      if ($LASTEXITCODE) { Fail "overlay inf2cat (umd) failed ($LASTEXITCODE)" }
      & $signtool sign /fd sha256 /sha1 $ovCert.Thumbprint /s My (Join-Path $ovWddm 'rk3588gpu.cat') 2>&1 | ForEach-Object { Say "  $_" }
      if ($LASTEXITCODE) { Fail "overlay signtool (umd cat) failed ($LASTEXITCODE)" }
    }
  }

  if ($onlyList -contains 'probes' -and ($Probes -or $ProbesX86)) {
    foreach ($spec in @(@{ Names = $Probes; Arch = 'arm64'; Dir = '' }, @{ Names = $Probes; Arch = 'x64'; Dir = 'probe-x64' }, @{ Names = $ProbesX86; Arch = 'x86'; Dir = 'probe-x86' })) {
      $sd = Join-Path $root "mesa\tests\out\$($spec.Arch)"
      foreach ($pn in @("$($spec.Names)" -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })) {
        $pf = @("$pn.exe", "$pn.dll" | Where-Object { Test-Path -LiteralPath (Join-Path $sd $_) -PathType Leaf }) | Select-Object -First 1
        if (-not $pf) { Fail "overlay probes: $pn missing under $sd" }
        $dst = if ($spec.Dir) { Join-Path $out "$($spec.Dir)\$pf" } else { Join-Path $out $pf }
        [void](Copy-PkgHardLink (Join-Path $sd $pf) $dst)
      }
    }
  }

  if ($ovCert -and $ovNeedSign) {
    Export-Certificate -Cert $ovCert -FilePath (Join-Path $out 'rock5t-driver-test.cer') | Out-Null
  }
  $ovCompRows = @(Get-ComponentRows $out $Version @{ Pl330Dir = $Pl330Dir; RkI2cDir = $RkI2cDir } $profileOption)
  $ovCompMap = [ordered]@{}
  $ovCompLines = [Collections.Generic.List[string]]::new()
  foreach ($r in $ovCompRows) {
    if ($r.Name -in $onlyList) {
      $ovCompMap[$r.Name] = $r.Id
      $ovCompLines.Add($r.Line)
    } elseif ($ovBaseComps.Contains($r.Name)) {
      $ovCompMap[$r.Name] = $ovBaseComps[$r.Name]
      $ovCompLines.Add((Format-ComponentLine $r.Name $ovBaseComps[$r.Name] "(inherited from base $ovBaseVer)"))
    } else {
      $ovCompMap[$r.Name] = $r.Id
      $ovCompLines.Add($r.Line)
    }
  }
  $ovHeadFull = "$(& git -C $root rev-parse HEAD 2>$null)".Trim()
  $ovCommitLines = Get-PackageCommitLines $ovHeadFull (Test-WorkTreeDirty $root) @()
  $ovCommitsObj = [ordered]@{}
  if ($ovHeadFull -match '^[0-9a-f]{40}$') { $ovCommitsObj['gpu-win'] = $ovHeadFull }
  $ovInfo = @(
    "rk3588gpu overlay package (-Only $($onlyList -join ','); base $(if ($ovBaseVer) { $ovBaseVer } else { 'board-installed' }))"
    "version        $Version"
    "overlay        only=$($onlyList -join ',') base=$(if ($ovBaseVer) { $ovBaseVer } else { 'none' }) formal=$(if ($ovFormalConfig) { '1' } else { '0' }) build=$driverBuildId"
    @($ovCompLines)
    @($ovCommitLines.Lines)
    $profileLine
    "built (local)  $($now.ToString('yyyy-MM-dd HH:mm:ss zzz'))"
    "DriverVer      $ovDate,$Version  (date = yesterday)"
    "kmd_build_id   $driverBuildId"
    $(if ($ovKmdSysSha) { "kmd_sys_sha256 $ovKmdSysSha" })
    $(if ($ovVkIcdJson) { "vk_icd_json    $ovVkIcdJson" })
    $(if ($ivResults.Count) { "infverif       $($ivResults -join '; ')" })
    "logs           $logDir"
  )
  [IO.File]::WriteAllLines((Join-Path $out 'build-info.txt'), [string[]]$ovInfo, $utf8)
  $ovFileEntries = @(Get-ChildItem -LiteralPath $out -File -Recurse | Where-Object { $_.Name -notin @('SHA256SUMS', 'overlay-manifest.json') } | Sort-Object FullName | ForEach-Object {
    [ordered]@{ rel = $_.FullName.Substring($out.Length + 1); sha256 = (Get-FastSha256 $_.FullName) }
  })
  $ovManifestObj = New-OverlayManifest -Version $Version -BaseVersion $ovBaseVer -BasePkgPath $ovBaseDir -OnlyList $onlyList `
    -DdiLevel $DdiLevel -FormalConfig $ovFormalConfig -Components $ovCompMap -Commits $ovCommitsObj `
    -KmdSysSha $ovKmdSysSha -KmdBuildId $driverBuildId -VkIcdJson $ovVkIcdJson -Files $ovFileEntries
  [IO.File]::WriteAllText((Join-Path $out 'overlay-manifest.json'), ($ovManifestObj | ConvertTo-Json -Depth 6) + "`n", $utf8)
  $ovSums = @(Get-ChildItem -LiteralPath $out -File -Recurse | Where-Object Name -ne 'SHA256SUMS' | Sort-Object FullName |
    ForEach-Object { '{0}  {1}' -f (Get-FastSha256 $_.FullName), $_.FullName.Substring($out.Length + 1) })
  [IO.File]::WriteAllLines((Join-Path $out 'SHA256SUMS'), [string[]]$ovSums, $utf8)
  Copy-Item -LiteralPath (Join-Path $out 'SHA256SUMS'), (Join-Path $out 'build-info.txt'), (Join-Path $out 'overlay-manifest.json') $logDir
  Say "output: $out"
  Save-Console
  exit 0
}

# ---- 2. MSBuild（两变体：wddm/mcdm = driver\rk3588gpu.vcxproj + /p:RkgMcdm=0|1） -----------------------------------------
$variants = @(
  @{ Name = 'wddm'; Vcxproj = 'driver\rk3588gpu.vcxproj';  RkgMcdm = '0'; Fw = $true;  Sys = (Get-DriverSysPath $root $DdiLevel $false); Log = (Join-Path $logDir 'build-arm64.log') },
  @{ Name = 'mcdm'; Vcxproj = 'driver\rk3588gpu.vcxproj';  RkgMcdm = '1'; Fw = $true;  Sys = (Get-DriverSysPath $root $DdiLevel $true);  Log = (Join-Path $logDir 'build-arm64-mcdm.log') }
)
# dev 档不带 mcdm 部分时只编、只打包 wddm 变体（后面各步都按 $variants 循环）
if (-not $withMcdm) { $variants = @($variants | Where-Object { $_.Name -ne 'mcdm' }) }
foreach ($v in $variants) {
  Say "=== msbuild ($($v.Name)$(if ($v.RkgMcdm) { " = /p:RkgMcdm=$($v.RkgMcdm)" }), ARM64 Release-ddi$DdiLevel, $msTarget)"
  $msArgs = @((Join-Path $root $v.Vcxproj), "/t:$msTarget", '/m', '/p:Configuration=Release', '/p:Platform=ARM64', '/p:SignMode=Off',
    '/p:SpectreMitigation=false', "/p:Rk3588GpuVersion=$Version", "/p:Rk3588GpuBuildId=$driverBuildId", "/p:RkgDdiLevel=$DdiLevel") + $msNugetArgs
  if ($SkipTest -and $PkgProfile -eq 'dev') { $msArgs += '/p:RkgFastLink=1' }
  if ($v.RkgMcdm) { $msArgs += "/p:RkgMcdm=$($v.RkgMcdm)" }
  $msArgs += @('/nologo', '/v:minimal', "/flp:LogFile=$($v.Log);Verbosity=normal;Encoding=UTF-8")
  & $msbuild @msArgs |
    ForEach-Object { Say "  $_" }
  $msExit = $LASTEXITCODE
  $diag = @(Select-String -LiteralPath $v.Log -Pattern '\b(warning|error) [A-Z]+\d+' | ForEach-Object { $_.Line.Trim() })
  if ($msExit -ne 0 -or $diag.Count -ne 0) {
    $diag | ForEach-Object { Say "  $_" }
    Fail "msbuild ($($v.Name)) exit $msExit, $($diag.Count) warning/error lines (see $($v.Log))"
  }
  if (-not (Test-Path -LiteralPath $v.Sys)) { Fail "msbuild ($($v.Name)) ok but sys not found: $($v.Sys)" }
  Say "  msbuild ($($v.Name)) ok: 0 errors, 0 warnings -> $($v.Sys)"
  Test-DriverVersion $v.Name $v.Sys $true
}
$clVer = (Select-String -LiteralPath $variants[0].Log -Pattern 'MSVC\\(\d+\.\d+\.\d+)\\bin' | Select-Object -First 1)

# ---- 2h. 采集驱动（HRX-CAP：hdmirx\rk3588hdmirx.vcxproj，AVStream 小端口，WDM + ks.lib/ksguid.lib；ARM64 Release 一档） ----
# 与两个 GPU 变体同一版本号（.rc 的版本资源与 INF DriverVer 都用它）、同一套 0 错误 0 警告要求。
# dev 队列包（-SkipTest -Profile dev 且非 -Clean）下若源码与签名证书未变且未在 -PkgInclude 点名，复用上次已签名产物。
$pkgIncludeFlat = @($PkgInclude | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$auxReuseAllowed = $SkipTest -and ($PkgProfile -eq 'dev') -and (-not $Clean) -and ($env:GPUWIN_NO_AUX_CACHE -ne '1')
$auxCert = Get-ChildItem Cert:\CurrentUser\My -ErrorAction SilentlyContinue | Where-Object Subject -eq $certSubject | Select-Object -First 1
$auxCertThumb = if ($auxCert) { $auxCert.Thumbprint } else { '' }
$hdmirxInf = Join-Path $root 'hdmirx\rk3588hdmirx.inf'
$hdmirxSys = Join-Path $root 'hdmirx\build\ARM64\Release\rk3588hdmirx.sys'
$hdmirxLog = Join-Path $logDir 'build-hdmirx.log'
if (-not (Test-Path -LiteralPath (Join-Path $root 'hdmirx\rk3588hdmirx.vcxproj')) -or -not (Test-Path -LiteralPath $hdmirxInf)) {
  Fail 'hdmirx capture driver project not found (hdmirx\rk3588hdmirx.vcxproj + rk3588hdmirx.inf)'
}
$hdmirxCacheKey = if ($auxCertThumb) { Get-AuxDriverCacheKey 'hdmirx' @('hdmirx', 'common/ratapprox.h') $auxCertThumb } else { '' }
$hdmirxReused = $null
$hdmirxVer = $Version
if ($auxReuseAllowed -and $hdmirxCacheKey -and ('hdmirx' -notin $pkgIncludeFlat)) {
  $hdmirxProbeMeta = Join-Path $root 'out\aux-cache\hdmirx\sig.txt'
  if ((Test-Path -LiteralPath $hdmirxProbeMeta -PathType Leaf) -and (([IO.File]::ReadAllText($hdmirxProbeMeta, $utf8)).Trim() -eq $hdmirxCacheKey)) {
    $hdmirxReused = 'pending'
    Say '=== msbuild (hdmirx): skipped (unchanged dev queue cache hit)'
  }
}
if (-not $hdmirxReused) {
  Say "=== msbuild (hdmirx capture driver, ARM64 Release, $msTarget)"
  $msArgsH = @((Join-Path $root 'hdmirx\rk3588hdmirx.vcxproj'), "/t:$msTarget", '/m', '/p:MultiProcessorCompilation=true', '/p:Configuration=Release', '/p:Platform=ARM64', '/p:SignMode=Off',
    '/p:SpectreMitigation=false', "/p:Rk3588HdmiRxVersion=$Version") + $msNugetArgs + @('/nologo', '/v:minimal',
    "/flp:LogFile=$hdmirxLog;Verbosity=normal;Encoding=UTF-8")
  & $msbuild @msArgsH |
    ForEach-Object { Say "  $_" }
  $msExit = $LASTEXITCODE
  $hdmirxDiag = @(Select-String -LiteralPath $hdmirxLog -Pattern '\b(warning|error) [A-Z]+\d+' | ForEach-Object { $_.Line.Trim() })
  if ($msExit -ne 0 -or $hdmirxDiag.Count -ne 0) {
    $hdmirxDiag | ForEach-Object { Say "  $_" }
    Fail "msbuild (hdmirx) exit $msExit, $($hdmirxDiag.Count) warning/error lines (see $hdmirxLog)"
  }
  if (-not (Test-Path -LiteralPath $hdmirxSys)) { Fail "msbuild (hdmirx) ok but sys not found: $hdmirxSys" }
  Say "  msbuild (hdmirx) ok: 0 errors, 0 warnings -> $hdmirxSys"
  Test-DriverVersion 'hdmirx' $hdmirxSys $true
}

# ---- 2i. 输入音频驱动（HRX-CAP：hdmirxaud\rk3588hdmirxaud.vcxproj，KMDF + ACX；ARM64 Release 一档） ----
# 与两个 GPU 变体与采集驱动同一版本号（.rc 的版本资源与 INF DriverVer 都用它）、同一套 0 错误 0 警告要求。
$hdmirxaudInf = Join-Path $root 'hdmirxaud\rk3588hdmirxaud.inf'
$hdmirxaudSys = Join-Path $root 'hdmirxaud\build\ARM64\Release\rk3588hdmirxaud.sys'
$hdmirxaudLog = Join-Path $logDir 'build-hdmirxaud.log'
if (-not (Test-Path -LiteralPath (Join-Path $root 'hdmirxaud\rk3588hdmirxaud.vcxproj')) -or -not (Test-Path -LiteralPath $hdmirxaudInf)) {
  Fail 'hdmirxaud input audio driver project not found (hdmirxaud\rk3588hdmirxaud.vcxproj + rk3588hdmirxaud.inf)'
}
$hdmirxaudCacheKey = if ($auxCertThumb) { Get-AuxDriverCacheKey 'hdmirxaud' @('hdmirxaud', 'hdmirx/hrx_audio_if.h') $auxCertThumb } else { '' }
$hdmirxaudReused = $null
$hdmirxaudVer = $Version
if ($auxReuseAllowed -and $hdmirxaudCacheKey -and ('hdmirxaud' -notin $pkgIncludeFlat)) {
  $hdmirxaudProbeMeta = Join-Path $root 'out\aux-cache\hdmirxaud\sig.txt'
  if ((Test-Path -LiteralPath $hdmirxaudProbeMeta -PathType Leaf) -and (([IO.File]::ReadAllText($hdmirxaudProbeMeta, $utf8)).Trim() -eq $hdmirxaudCacheKey)) {
    $hdmirxaudReused = 'pending'
    Say '=== msbuild (hdmirxaud): skipped (unchanged dev queue cache hit)'
  }
}
if (-not $hdmirxaudReused) {
  Say "=== msbuild (hdmirxaud input audio driver, ARM64 Release, $msTarget)"
  $msArgsA = @((Join-Path $root 'hdmirxaud\rk3588hdmirxaud.vcxproj'), "/t:$msTarget", '/m', '/p:MultiProcessorCompilation=true', '/p:Configuration=Release', '/p:Platform=ARM64', '/p:SignMode=Off',
    '/p:SpectreMitigation=false', "/p:Rk3588HdmiRxAudVersion=$Version") + $msNugetArgs + @('/nologo', '/v:minimal',
    "/flp:LogFile=$hdmirxaudLog;Verbosity=normal;Encoding=UTF-8")
  & $msbuild @msArgsA |
    ForEach-Object { Say "  $_" }
  $msExit = $LASTEXITCODE
  $hdmirxaudDiag = @(Select-String -LiteralPath $hdmirxaudLog -Pattern '\b(warning|error) [A-Z]+\d+' | ForEach-Object { $_.Line.Trim() })
  if ($msExit -ne 0 -or $hdmirxaudDiag.Count -ne 0) {
    $hdmirxaudDiag | ForEach-Object { Say "  $_" }
    Fail "msbuild (hdmirxaud) exit $msExit, $($hdmirxaudDiag.Count) warning/error lines (see $hdmirxaudLog)"
  }
  if (-not (Test-Path -LiteralPath $hdmirxaudSys)) { Fail "msbuild (hdmirxaud) ok but sys not found: $hdmirxaudSys" }
  Say "  msbuild (hdmirxaud) ok: 0 errors, 0 warnings -> $hdmirxaudSys"
  Test-DriverVersion 'hdmirxaud' $hdmirxaudSys $false
}

# ---- 2b. Vulkan ICD 包定位（提前到打包之前——wddm\ 的三件要在 inf2cat 之前放好；缺包 / -NoVulkan 一律 Fail） ----
# wddm 的 rk3588gpu.inf 把 Vulkan/OpenGL ICD 注册进 %13%，包里必须带 ICD 三件
if ($NoVulkan) { Fail '-NoVulkan: wddm needs the ICD package (rk3588gpu.inf installs the three ICD files into %13%); this script no longer builds a package without vulkan' }
$vulkanSrc = $null
if ($VulkanPkg) {
  $vulkanSrc = [IO.Path]::GetFullPath($VulkanPkg)
  if (-not (Test-Path -LiteralPath (Join-Path $vulkanSrc 'SHA256SUMS'))) { Fail "-VulkanPkg has no SHA256SUMS: $vulkanSrc" }
} else {
  $mesaOut = Join-Path $root 'mesa\out'
  # 名字形如 yyyyMMdd-HHmmss 的才算 ICD 包（-tests / -nir 等带后缀的目录排除），按名取最新
  $cand = $null
  if (Test-Path -LiteralPath $mesaOut) {
    $cand = Get-ChildItem -LiteralPath $mesaOut -Directory | Where-Object Name -match '^\d{8}-\d{6}$' | Sort-Object Name -Descending | Select-Object -First 1
  }
  if ($cand -and -not (Test-Path -LiteralPath (Join-Path $cand.FullName 'SHA256SUMS'))) {
    Fail "newest mesa\out package $($cand.Name) has no SHA256SUMS: wddm needs the ICD package (give another one with -VulkanPkg)"
  }
  $vulkanSrc = if ($cand) { $cand.FullName } else { $null }
  if (-not $vulkanSrc) { Fail "no mesa ICD package in $mesaOut (mesa\package.ps1 makes one): wddm needs the ICD package" }
}
Say "=== vulkan (PanVK ICD package located: $vulkanSrc)"
# INF 的 CopyFiles 写死整套 ICD 件（两个注册名 = ARM64X 垫片 DLL、三架构实体、两份 JSON），缺一件就停。
$icdPkgFiles = @('vulkan_panfrost.dll', 'panfrost_icd.aarch64.json', 'libgallium_wgl.dll',
  'vulkan_panfrost_arm64.dll', 'vulkan_panfrost_x64.dll', 'vulkan_panfrost_x86.dll', 'panfrost_icd.i686.json',
  'libgallium_wgl_arm64.dll', 'libgallium_wgl_x64.dll', 'libgallium_wgl_x86.dll')
foreach ($n in $icdPkgFiles) {
  if (-not (Test-Path -LiteralPath (Join-Path $vulkanSrc $n))) { Fail "mesa package $vulkanSrc lacks $n (rk3588gpu.inf installs the multi-arch ICD set into %13%; build the package with mesa\package.ps1 -WithGl -WithX64 -WithX86)" }
}

# ---- 2c. D3D UMD 定位（wddm\ 带它；mesa 编好的件，本脚本不编）：两份真 UMD（arm64 + x64）+ 现编的垫片 DLL ----
$umdName = 'rk3588gpu_umd.dll'            # 注册名 = ARM64X 垫片 DLL（带代码）
$umdArmName = 'rk3588gpu_umd_arm64.dll'   # 包内 ARM64 UMD
$umdX64Name = 'rk3588gpu_umd_x64.dll'     # 包内 x64 UMD
# 给了参数：文件本身（名字在 $names 里）/ 目录里的同名文件 / 目录的 <sub>\ 下；没给：mesa\out 下含 <sub>\<首名> 的最新 *-x4umd
function Find-Umd([string]$given, [string[]]$names, [string]$sub, [string]$param) {
  if ($given) {
    $u = [IO.Path]::GetFullPath($given)
    $cands = @($u) + @($names | ForEach-Object { Join-Path $u $_ }) + @($names | ForEach-Object { Join-Path $u "$sub\$_" })
    foreach ($c in $cands) {
      if ((Test-Path -LiteralPath $c -PathType Leaf) -and ((Split-Path -Leaf $c) -in $names)) { return $c }
    }
    Fail "${param}: no $($names -join ' / ') at $u (or its $sub\)"
  }
  $mesaOut = Join-Path $root 'mesa\out'
  $ucand = @(if (Test-Path -LiteralPath $mesaOut) {
    Get-ChildItem -LiteralPath $mesaOut -Directory | Where-Object Name -match '^\d{8}-\d{6}-x4umd$' | Sort-Object Name -Descending |
      Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName "$sub\$($names[0])") }
  })
  if (-not $ucand.Count) { Fail "no mesa\out\<yyyyMMdd-HHmmss>-x4umd\$sub\$($names[0]) (give $param)" }
  return (Join-Path $ucand[0].FullName "$sub\$($names[0])")
}
function Test-PeMachine([string]$path, [int]$machine, [string]$what) {
  $ub = [IO.File]::ReadAllBytes($path)
  $upe = [BitConverter]::ToInt32($ub, 0x3C)
  if ([BitConverter]::ToUInt32($ub, $upe) -ne 0x00004550 -or [BitConverter]::ToUInt16($ub, $upe + 4) -ne $machine) { Fail "$path is not $what" }
}
# 探针名单（-Probes、-ProbesX86）里的程序进包：-Probes 的 ARM64 版放包根、x64 版放 probe-x64\，-ProbesX86 放
# probe-x86\，与板上 {probe} 的取法相同（tools\ci\lib\board-exec.ps1：arm64 是包目录，其余是包目录下的
# probe-<架构>）。上板计划把切片按 {probe}\<程序> 运行的程序记进名单，名单只经 build-tests.ps1 编出、不进包时，
# 包里缺件，切片在板上报找不到程序，一次也运行不了；因此名单里的程序没有产物即停，写明程序、架构与目录。
# 产物是 <程序>.exe，DLL 形式的程序（程序表 Kind = 'dll'）是 <程序>.dll。包里已有同名文件（本脚本固定放的探针）
# 时不再复制。返回新放进包的相对路径。
function Add-ProbeList([string]$Root, [string]$Out, [string]$Probes, [string]$ProbesX86) {
  $added = @()
  $lists = @(
    @{ Names = $Probes;    Var = '-Probes';    Arch = 'arm64'; Dir = '';          Machine = 0xAA64 },
    @{ Names = $Probes;    Var = '-Probes';    Arch = 'x64';   Dir = 'probe-x64'; Machine = 0x8664 },
    @{ Names = $ProbesX86; Var = '-ProbesX86'; Arch = 'x86';   Dir = 'probe-x86'; Machine = 0x014C }
  )
  foreach ($l in $lists) {
    $srcDir = Join-Path $Root "mesa\tests\out\$($l.Arch)"
    foreach ($n in @("$($l.Names)" -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })) {
      $file = @("$n.exe", "$n.dll" | Where-Object { Test-Path -LiteralPath (Join-Path $srcDir $_) -PathType Leaf }) | Select-Object -First 1
      if (-not $file) { Fail "test program $n is on the probe list ($($l.Var)) for $($l.Arch), but $srcDir has neither $n.exe nor $n.dll (mesa\tests\build-tests.ps1 -Arch $($l.Arch) -Only $n builds it; the board slices run it as {probe}\$n.exe)" }
      $rel = if ($l.Dir) { "$($l.Dir)\$file" } else { $file }
      $dst = Join-Path $Out $rel
      if (Test-Path -LiteralPath $dst) { continue }
      Test-PeMachine (Join-Path $srcDir $file) $l.Machine "an $($l.Arch) PE (test program $n on the probe list)"
      New-Item -ItemType Directory -Force (Split-Path -Parent $dst) | Out-Null
      Copy-Item -LiteralPath (Join-Path $srcDir $file) $dst
      $added += $rel
    }
  }
  $added
}
# 核 ICD 注册名是 ARM64X 垫片 DLL：两个视图的机器类型对、导出名与同目录实体逐个相同、
# 导出全部本模块实现（纯转发在系统加载器标志 0 下取不到——Vulkan 加载器 1.3.300 与系统 opengl32 都这样装，
# 板上实测会报 err 127）、两个视图的导入只有系统 DLL
# （EC 视图的导入目录 peview 经 ARM64X 重定位换出来；dumpbin /imports 只读原生视图）。
# 占了注册名的纯 ARM64 或纯 x64 文件会让另一侧进程报 193（找不到驱动），所以必须核视图，不能只看 machine。
# D3D 的注册名 wddm\rk3588gpu_umd.dll 是同一套核对（Test-UmdShim），实体名同样是 *_arm64 / *_x64。
function Test-ShimDll([string]$path, [string]$armTarget, [string]$x64Target, [string]$label) {
  try { $pv = Get-PeViews $path } catch { Fail "$path is not a readable PE: $($_.Exception.Message)" }
  if (-not $pv.Arm64X -or $pv.Views.Count -ne 2) { Fail "$path is not an ARM64X image (arm64x=$($pv.Arm64X), views $($pv.Views.Count)); ${label}: it must be the code shim" }
  $dir = Split-Path -Parent $path
  foreach ($pair in @(@('native', 'arm64', $armTarget), @('ec', 'x64', $x64Target))) {
    $v = @($pv.Views | Where-Object View -eq $pair[0])[0]
    if ($v.Machine -ne $pair[1]) { Fail "$path view $($pair[0]) machine is $($v.Machine), want $($pair[1])" }
    $entPath = Join-Path $dir $pair[2]
    if (-not (Test-Path -LiteralPath $entPath)) { Fail "$path view $($pair[0]): entity $($pair[2]) is missing next to the shim (the shim loads it from its own directory on first call)" }
    $entNames = @((Get-PeViews $entPath).Views[0].Exports | ForEach-Object { $_.Name })
    $names = @($v.Exports | ForEach-Object { $_.Name })
    if (($names -join ',') -ne ($entNames -join ',')) { Fail "$path view $($pair[0]): export names differ from the entity $pair[2] ($($names.Count) vs $($entNames.Count))" }
    $fw = @($v.Exports | Where-Object Forward)
    if ($fw.Count) { Fail "$path view $($pair[0]) has $($fw.Count) forwarded exports (first: $($fw[0].Name) -> $($fw[0].Forward)); $label must be the code shim, not a pure forwarder" }
    $badImp = @($v.Imports | Where-Object { $_.ToLower() -ne 'kernel32.dll' -and $_.ToLower() -notlike 'api-ms-win-*' })
    if ($badImp.Count) { Fail "$path view $($pair[0]) imports non-system DLL(s): $($badImp -join ', ')" }
  }
  Say "  ${label}: $(Split-Path -Leaf $path) = ARM64X (native -> $armTarget, ec -> $x64Target; $($pv.Views[0].Exports.Count) exports per view, implemented in the shim, imports are system DLLs)"
}
function Test-IcdShim([string]$path, [string]$armTarget, [string]$x64Target) {
  Test-ShimDll $path $armTarget $x64Target 'icd shim'
}
# D3D 用户态驱动的注册名。整包之前 build-umdfwd.ps1 已核过一次；打包后再按包内文件核一次，
# 防止改名或拷贝把纯转发 DLL 或纯 ARM64 实体放到注册名上。
function Test-UmdShim([string]$path, [string]$armTarget, [string]$x64Target) {
  Test-ShimDll $path $armTarget $x64Target 'wddm umd shim'
}
# HLK 的 "Verify run from driver store support and file versioning" 逐个核对 INF 注册的文件：内核驱动的映像与
# UserModeDriverName 列出的每个用户态驱动 DLL，文件版本都要等于 INF 的 DriverVer。版本资源取自包版本，
# 不是实体自带的版本（实体的版本由 mesa 定）。
function Test-FileVersion([string]$path, [string]$want) {
  $fv = [Diagnostics.FileVersionInfo]::GetVersionInfo($path)
  if ($fv.FileVersion -ne $want) {
    Fail "$path FileVersion is '$($fv.FileVersion)', want $want (= the INF DriverVer; HLK checks every file registered by UserModeDriverName against it)"
  }
  Say "  $(Split-Path -Leaf $path) FileVersion $($fv.FileVersion) = the package version"
}
# 核 vulkan\ 的注册名是自包含 ARM64 实体（可解析）：machine AA64（install-vulkan.ps1 的同口径）、
# 每个导出本模块实现（不转发——转发目标不随 vulkan\ 走，wgltri 的 app-local 链与 vkmini --load-icd 必断）、
# 依赖仅系统 DLL（vulkan\ 与 C:\rock5t\gpu\vulkan\ 都单目录自包含）。api-ms-* / ext-ms-* 是 API 集，
# 不在 System32 里当文件存在，按前缀放行；清单里多出的系统 DLL 查过后再补。
function Test-IcdEntity([string]$path) {
  Test-PeMachine $path 0xAA64 'an ARM64 PE (vulkan\ entity)'
  try { $pv = Get-PeViews $path } catch { Fail "$path is not a readable PE: $($_.Exception.Message)" }
  $fw = @($pv.Views[0].Exports | Where-Object Forward)
  if ($pv.Arm64X -or $fw.Count) { Fail "$path is a forwarder image (arm64x=$($pv.Arm64X), forwarded exports $($fw.Count)); vulkan\ needs the self-contained ARM64 entity under the registered name (the multi-arch forwarder set goes to wddm\ only)" }
  $dep = @(& $dumpbin /nologo /dependents $path 2>&1 | ForEach-Object { "$_" })
  if ($LASTEXITCODE -ne 0) { Fail "dumpbin /dependents $path failed ($LASTEXITCODE)" }
  # version.dll 是 System32 下的系统组件（不随包）：PanVK 读 D3D12Core.dll 的文件版本时，
  # 用其中的 VerQueryValueW 从版本资源块取 VS_FIXEDFILEINFO（pan_wddm_rt_version.c）。
  # 名单与下面的依赖名都按小写比较；mesa\package.ps1 的 $SystemDlls 同样列有它。
  $sys = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'version.dll')
  $bad = @()
  foreach ($l in $dep) {
    if ($l.Trim() -match '^(\S+\.dll)$') {
      $d = $Matches[1].ToLower()
      if ($d -notlike 'api-ms-*' -and $d -notlike 'ext-ms-*' -and $d -notin $sys) { $bad += $Matches[1] }
    }
  }
  if ($bad.Count) { Fail "$path depends on non-system DLL(s): $($bad -join ', ') (vulkan\ must resolve without the package)" }
  Say "  icd entity: $(Split-Path -Leaf $path) = ARM64, $($pv.Views[0].Exports.Count) exports (none forwarded), dependencies are system DLLs only"
}
$umdSrc = Find-Umd $UmdDll @($umdName, $umdArmName) 'arm64' '-UmdDll'
Test-PeMachine $umdSrc 0xAA64 'an ARM64 PE (UMD arm64)'
$umdX64Src = Find-Umd $UmdX64Dll @($umdX64Name) 'x64' '-UmdX64Dll'
Test-PeMachine $umdX64Src 0x8664 'an x64 PE (UMD x64)'
$umdX86Name = 'rk3588gpu_umd_x86.dll'     # 包内 x86 UMD（UserModeDriverNameWow）
$umdX86Src = Find-Umd $UmdX86Dll @($umdX86Name) 'x86' '-UmdX86Dll'
Test-PeMachine $umdX86Src 0x014C 'an x86 PE (UMD x86)'
$umdSha = (Get-FileHash -LiteralPath $umdSrc -Algorithm SHA256).Hash.ToLower()
$umdX64Sha = (Get-FileHash -LiteralPath $umdX64Src -Algorithm SHA256).Hash.ToLower()
$umdX86Sha = (Get-FileHash -LiteralPath $umdX86Src -Algorithm SHA256).Hash.ToLower()
Say "=== umd arm64 (wddm\$umdArmName): $umdSrc sha256 $umdSha"
Say "=== umd x64   (wddm\$umdX64Name): $umdX64Src sha256 $umdX64Sha"
Say "=== umd x86   (wddm\$umdX86Name, UserModeDriverNameWow): $umdX86Src sha256 $umdX86Sha"
# x86 UMD 的导出名必须与 ARM64 UMD 逐条相同（运行时 GetProcAddress 取 OpenAdapter10 / OpenAdapter10_2；x86 的 stdcall
# 名修饰由 mesa 的 .def 去掉）。dumpbin /exports 两份对比；peview.ps1 只解析 PE32+，这里不用它。
function Get-ExportNames([string]$dll) {
  $o = @(& $dumpbin /nologo /exports $dll 2>&1 | ForEach-Object { "$_" })
  if ($LASTEXITCODE -ne 0) { Fail "dumpbin /exports $dll failed ($LASTEXITCODE)" }
  $on = $false
  foreach ($l in $o) {
    if ($l -match '^\s+ordinal\s+hint\s+RVA\s+name') { $on = $true; continue }
    if ($on -and $l -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]{8}\s+(\S+)') { $Matches[1] }
    if ($l -match '^\s+Summary') { $on = $false }
  }
}
$exArm = @(Get-ExportNames $umdSrc)
$exX86 = @(Get-ExportNames $umdX86Src)
if (-not $exX86.Count -or ($exX86 -join ',') -ne ($exArm -join ',')) { Fail "x86 UMD exports differ from the ARM64 UMD: x86 $($exX86.Count) [$($exX86 -join ',')] vs arm64 $($exArm.Count) (build both from the same mesa commit)" }
foreach ($must in 'OpenAdapter10', 'OpenAdapter10_2') { if ($exX86 -notcontains $must) { Fail "$umdX86Src does not export $must" } }
# source.txt（mesa\x4-panfrost.ps1 写在产物旁）：x86 与 ARM64 是否同一提交（不同只警告，同 build-umdfwd 对 x64 的口径）
function Get-UmdSource([string]$dll) {
  $st = Join-Path (Split-Path -Parent $dll) 'source.txt'
  if (-not (Test-Path -LiteralPath $st)) { return 'unknown (no source.txt beside it)' }
  $h = @(Get-Content -LiteralPath $st | Where-Object { $_ -match '^head\s+' } | ForEach-Object { ($_ -replace '^head\s+', '').Trim() })
  $d = @(Get-Content -LiteralPath $st | Where-Object { $_ -match '^dirty\s+' } | ForEach-Object { ($_ -replace '^dirty\s+', '').Trim() })
  if (-not $h.Count) { return 'unknown (source.txt has no head line)' }
  return "$($h[0])$(if ($d.Count) { " ($($d[0]))" })"
}
$umdX86SrcInfo = Get-UmdSource $umdX86Src
$umdArmSrcHead = Get-UmdSource $umdSrc
Say "  x86 UMD: $($exX86.Count) exports, same names and order as the ARM64 UMD; FileVersion $([Diagnostics.FileVersionInfo]::GetVersionInfo($umdX86Src).FileVersion); source $umdX86SrcInfo"
$umdX86Warn = @()
if ($umdX86SrcInfo -notlike 'unknown*' -and $umdArmSrcHead -notlike 'unknown*' -and ($umdX86SrcInfo -split ' ')[0] -ne ($umdArmSrcHead -split ' ')[0]) {
  $umdX86Warn += "the x86 UMD comes from another mesa commit than the ARM64 one (x86 $umdX86SrcInfo, arm64 $umdArmSrcHead)"
  Say "WARNING: $($umdX86Warn[-1])"
}

# ---- 2d. OpenCL 包定位（wddm\ 的垫片与三份实体、包根 opencl\ 的三个探针都在 inf2cat 之前放好；缺包 / 缺件一律 Fail） ----
# rk3588gpu.inf 的 CopyFiles 与两个注册值写死了这四件的名字：带 OpenCL 的包缺一件即停；dev 档不带时改写盖章的 INF（第 11 步）。
$openclShim = 'RusticlOpenCL.dll'                                  # 注册名 = ARM64X 垫片（clshim.c，package-opencl.ps1 现编）
$openclEntities = @('RusticlOpenCL_arm64.dll', 'RusticlOpenCL_x64.dll', 'RusticlOpenCL_x86.dll')
$openclProbes = @('clprobe-arm64.exe', 'clprobe-x64.exe', 'clprobe-x86.exe')
$openclPkgFiles = @($openclShim) + $openclEntities
if ($withOpenCl) {
  if ($OpenClPkg) {
    $openclSrc = [IO.Path]::GetFullPath($OpenClPkg)
  } else {
    $clOut = Join-Path $root 'mesa\out'
    $clCand = $null
    if (Test-Path -LiteralPath $clOut) {
      $clCand = Get-ChildItem -LiteralPath $clOut -Directory | Where-Object Name -match '^\d{8}-\d{6}-clpkg$' | Sort-Object Name -Descending | Select-Object -First 1
    }
    if (-not $clCand) { Fail "no OpenCL package (...-clpkg) in $clOut (mesa\package-opencl.ps1 makes one): rk3588gpu.inf installs the shim and the three entities into %13% (use -OpenClPkg to point at one)" }
    $openclSrc = $clCand.FullName
  }
  foreach ($n in @($openclPkgFiles) + @($openclProbes)) {
    if (-not (Test-Path -LiteralPath (Join-Path $openclSrc $n))) { Fail "OpenCL package $openclSrc lacks $n (rk3588gpu.inf installs the shim + the three entities into %13%; the three clprobe go into opencl\)" }
  }
  # 按 OpenCL 包自己的 SHA256SUMS（package-opencl.ps1 写，"<小写哈希>  <文件名>"）逐件核对收进来的七件。
  # 打包后包目录里的件被替换时，驱动包不能照收、再把替换后的哈希写进自己的 SHA256SUMS。
  # 显式给 -OpenClPkg 与自动取最新包两条路都核。
  $openclSumsPath = Join-Path $openclSrc 'SHA256SUMS'
  if (-not (Test-Path -LiteralPath $openclSumsPath)) { Fail "OpenCL package has no SHA256SUMS: $openclSrc" }
  $openclSums = @{}
  foreach ($l in (Get-Content -LiteralPath $openclSumsPath)) {
    if ($l -match '^([0-9a-f]{64})  (\S+)$') { $openclSums[$Matches[2]] = $Matches[1] }
  }
  foreach ($n in @($openclPkgFiles) + @($openclProbes)) {
    if (-not $openclSums.ContainsKey($n)) { Fail "OpenCL package $openclSrc`: SHA256SUMS has no line for $n" }
    $h = (Get-FileHash -LiteralPath (Join-Path $openclSrc $n) -Algorithm SHA256).Hash.ToLower()
    if ($h -ne $openclSums[$n]) { Fail "OpenCL package $openclSrc`: $n sha256 $h differs from its SHA256SUMS ($($openclSums[$n])); the file was changed after mesa\package-opencl.ps1 made the package" }
  }
  Say "=== opencl (rusticl ICD package located: $openclSrc)"
} else {
  # dev 档不带 opencl 部分：不定位 OpenCL 包，包里没有这四件与 opencl\，盖章的 INF 在第 3 步去掉它们（Convert-DevProfileInf）
  Say "=== opencl: not in the package (-Profile $PkgProfile without the opencl part)$(if ($OpenClPkg) { "; -OpenClPkg $OpenClPkg is not used" })"
}

# ---- 2e. D3D12 用户态驱动定位（D12-LOAD-BUILD；驱动包总是带这四件，缺件即停） ----
# 四件由 mesa -D3d12 档出（垫片本次现编），来源按参数或 mesa\out 下最新的 <时间>-d3d12 目录定位。仓库里的
# driver\rk3588gpu.inf 已写入四件与两个注册值的第 4 项，盖章的 INF 只改 DriverVer，不再改写 INF。
$d3d12ShimName = 'rk3588gpu_umd12.dll'          # 注册名 = ARM64X 垫片（d3d12shim.c，现编），UserModeDriverName 第 4 项
$d3d12ArmName = 'rk3588gpu_umd12_arm64.dll'     # 包内 ARM64 实体（mesa -D3d12 档 ARM64 产物改名）
$d3d12X64Name = 'rk3588gpu_umd12_x64.dll'       # 包内 x64 实体（垫片 EC 视图按全路径装它）
$d3d12X86Name = 'rk3588gpu_umd12_x86.dll'       # 包内 x86 实体（32 位进程按 UserModeDriverNameWow 第 4 项直接装载，不经垫片）
$d3d12Files = @($d3d12ShimName, $d3d12ArmName, $d3d12X64Name, $d3d12X86Name)
$d3d12Warn = @()
# 实体定位：给了参数按文件 / 目录 / 目录的 <sub>\ 找；没给取 mesa\out 下 <时间>-d3d12 目录中最新的（同 Find-Umd 的口径，模式不同）。
function Find-D3d12([string]$given, [string]$name, [string]$sub, [string]$param) {
  if ($given) {
    $u = [IO.Path]::GetFullPath($given)
    $cands = @($u, (Join-Path $u $name), (Join-Path $u "$sub\$name"))
    foreach ($c in $cands) { if ((Test-Path -LiteralPath $c -PathType Leaf) -and ((Split-Path -Leaf $c) -eq $name)) { return $c } }
    Fail "${param}: no $name at $u (or its $sub\)"
  }
  $mesaOut = Join-Path $root 'mesa\out'
  $cand = @(if (Test-Path -LiteralPath $mesaOut) {
    Get-ChildItem -LiteralPath $mesaOut -Directory | Where-Object Name -match '^\d{8}-\d{6}-d3d12$' | Sort-Object Name -Descending |
      Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName "$sub\$name") }
  })
  if (-not $cand.Count) { Fail "no mesa\out\<yyyyMMdd-HHmmss>-d3d12\$sub\$name (build it with mesa\build.ps1 -Arch <arch> -D3d12, or give $param)" }
  return (Join-Path $cand[0].FullName "$sub\$name")
}
# 四件缺一即停：Find-D3d12 的 Fail 写出缺的文件与来源参数。
$d3d12Src = Find-D3d12 $D3d12Dll $d3d12ShimName 'arm64' '-D3d12Dll'
Test-PeMachine $d3d12Src 0xAA64 'an ARM64 PE (D3D12 entity)'
$d3d12X64Src = Find-D3d12 $D3d12X64Dll $d3d12ShimName 'x64' '-D3d12X64Dll'
Test-PeMachine $d3d12X64Src 0x8664 'an x64 PE (D3D12 entity)'
$d3d12X86Src = Find-D3d12 $D3d12X86Dll $d3d12ShimName 'x86' '-D3d12X86Dll'
Test-PeMachine $d3d12X86Src 0x014C 'an x86 PE (D3D12 entity)'
$ex12Arm = @(Get-ExportNames $d3d12Src)
$ex12X64 = @(Get-ExportNames $d3d12X64Src)
$ex12X86 = @(Get-ExportNames $d3d12X86Src)
# ARM64 与 x64 两份实体的导出面必须都是 OpenAdapter12 一项：垫片的导出表按实体生成（d3d12umd.def.in 只列它），
# 实体多导出或少导出都会让垫片与运行时对不上。x86 实体由 32 位进程直接装载，导出同样要与 ARM64 实体逐条相同。
if (($ex12Arm -join ',') -ne 'OpenAdapter12' -or ($ex12X64 -join ',') -ne 'OpenAdapter12') {
  Fail "the D3D12 ARM64 and x64 entities must export exactly OpenAdapter12: arm64 [$($ex12Arm -join ',')] vs x64 [$($ex12X64 -join ',')] (build both with mesa\build.ps1 -D3d12)"
}
if (($ex12X86 -join ',') -ne ($ex12Arm -join ',')) {
  Fail "the D3D12 x86 entity exports differ from the ARM64 entity: x86 [$($ex12X86 -join ',')] vs arm64 [$($ex12Arm -join ',')] (32-bit processes load it directly through UserModeDriverNameWow item 4)"
}
# source.txt（mesa\build.ps1 写在产物旁）：三份实体是否同一提交。不同只警告，口径同 D3D UMD（build-umdfwd 对 x64 同口径）。
$d3d12ArmSrcInfo = Get-UmdSource $d3d12Src
$d3d12X64SrcInfo = Get-UmdSource $d3d12X64Src
$d3d12X86SrcInfo = Get-UmdSource $d3d12X86Src
if ($d3d12ArmSrcInfo -notlike 'unknown*' -and $d3d12X64SrcInfo -notlike 'unknown*' -and ($d3d12ArmSrcInfo -split ' ')[0] -ne ($d3d12X64SrcInfo -split ' ')[0]) {
  $d3d12Warn += "the D3D12 x64 entity comes from another mesa commit than the ARM64 one (x64 $d3d12X64SrcInfo, arm64 $d3d12ArmSrcInfo)"
  Say "WARNING: $($d3d12Warn[-1])"
}
if ($d3d12ArmSrcInfo -notlike 'unknown*' -and $d3d12X86SrcInfo -notlike 'unknown*' -and ($d3d12ArmSrcInfo -split ' ')[0] -ne ($d3d12X86SrcInfo -split ' ')[0]) {
  $d3d12Warn += "the D3D12 x86 entity comes from another mesa commit than the ARM64 one (x86 $d3d12X86SrcInfo, arm64 $d3d12ArmSrcInfo)"
  Say "WARNING: $($d3d12Warn[-1])"
}
Say "=== d3d12 umd entity (arm64): $d3d12ArmName from $d3d12Src (sha256 $((Get-FileHash -LiteralPath $d3d12Src -Algorithm SHA256).Hash.ToLower()))"
Say "=== d3d12 umd entity (x64): $d3d12X64Name from $d3d12X64Src (sha256 $((Get-FileHash -LiteralPath $d3d12X64Src -Algorithm SHA256).Hash.ToLower())); the ARM64 and x64 entities export OpenAdapter12 only"
Say "=== d3d12 umd entity (x86): $d3d12X86Name from $d3d12X86Src (sha256 $((Get-FileHash -LiteralPath $d3d12X86Src -Algorithm SHA256).Hash.ToLower())); exports match the ARM64 entity, registered as UserModeDriverNameWow item 4 (32-bit processes load it directly)"

# ---- 2f. 硬件编码 MFT 定位与 INF 改写函数（仅 -WithHmft 时定位，缺省包不带这八个文件） ----
# 不给 -WithHmft 时本段仅定义常量与函数：实体定位、垫片构建、INF 改写、探针进包、build-info 记录都不发生。
# 选用的注册节：写 GPU 适配器软件键（HKR）的两节。开发板实测：64 位与 32 位进程枚举的是不分位数的
# <A>\MediaFoundation\Transforms，激活时 32 位进程在 <A>\Classes\WOW6432Node\CLSID 找 COM 类。因此变换键与
# 类别键只写一份（Hmft_Device_AddReg），32 位一节（Hmft_WowDevice_AddReg）只写 32 位 COM 类。全局 HKCR 一节
# （Hmft_Global_AddReg）会使每个 MFT 在枚举结果里出现两次、卸载后留下全局键、无法通过 infverif /w，不引用。
$hmftRegSections = @('Hmft_Device_AddReg', 'Hmft_WowDevice_AddReg')
# 两种编码：H.264 在前；上游产物名出自 mesa targets\mediafoundation\meson.build（'ms' + codec + 'hmft'）。
$hmftCodecs = @(
  @{ Codec = 'h264'; Upstream = 'msh264enchmft.dll' },
  @{ Codec = 'hevc'; Upstream = 'msh265enchmft.dll' }
)
# 包内文件次序：每种编码依次是垫片（64 位视图的注册名）、ARM64 实体、x64 实体、x86 实体（32 位视图的注册名，
# 不经垫片：32 位进程装不进 ARM64X 映像）。
$hmftFiles = @(foreach ($c in $hmftCodecs) { "rk3588gpu_hmft_$($c.Codec).dll"; "rk3588gpu_hmft_$($c.Codec)_arm64.dll"; "rk3588gpu_hmft_$($c.Codec)_x64.dll"; "rk3588gpu_hmft_$($c.Codec)_x86.dll" })
$hmftFragment = Join-Path $root 'driver\rk3588gpu-hmft-addreg.inf'
$hmftWarn = @()
# INF 改写（纯函数：输入盖章的 INF 原文、注册片段原文与选用的节名，输出改写后的原文；不读文件，单测直接传入原文）。
# 五处改写：
#   1. [SourceDisksFiles] 一节末尾加八行 "<名> = 1"；
#   2. [Gpu_CopyFiles] 一节末尾加八行 "<名>"；
#   3. "AddReg       = Gpu_Software_AddReg" 一行之后加 "AddReg       = <节名，逗号分隔>"；
#   4. 删去 [Gpu_Device.NT] 的 "DelReg       = Hmft_Device_DelReg" 一行：缺省包用它删去旧包留下的 MFT 注册，
#      带 MFT 的包不引用它，因此不依赖同一安装节里 DelReg 与 AddReg 的先后（说明页没有写这一次序）；
#      连同 [Hmft_Device_DelReg] 整节（节头到下一个节头之前）一起删去：没有引用的节不执行，留着只让
#      infverif 报 2083（Section not referenced or used），而本项目的 INF 有警告即出包失败；
#   5. 文件末尾追加选用的每一节（节头与条目，按片段原样，行尾换成 INF 的换行符），节前空一行。
# 锚点缺失、DelReg 一行或 [Hmft_Device_DelReg] 节头不是恰好一处、INF 已含 rk3588gpu_hmft_（重复改写）、片段缺选用的节时抛出异常并写明
# 缺少哪一处，不返回改写一半的文本。
# 文件名在函数内列出，不引用脚本的 $hmftFiles：单测仅取出本函数的源码运行。
function Convert-HmftInf([string]$InfText, [string]$SectionsText, [string[]]$Sections) {
  $names = @('rk3588gpu_hmft_h264.dll', 'rk3588gpu_hmft_h264_arm64.dll', 'rk3588gpu_hmft_h264_x64.dll',
    'rk3588gpu_hmft_h264_x86.dll', 'rk3588gpu_hmft_hevc.dll', 'rk3588gpu_hmft_hevc_arm64.dll',
    'rk3588gpu_hmft_hevc_x64.dll', 'rk3588gpu_hmft_hevc_x86.dll')
  $anchor = 'AddReg       = Gpu_Software_AddReg'
  $delReg = 'DelReg       = Hmft_Device_DelReg'
  if (-not $Sections -or -not @($Sections).Count) { throw 'INF rewrite (hmft): no registration section selected' }
  if ($InfText -match 'rk3588gpu_hmft_') { throw 'INF rewrite (hmft): the INF already names rk3588gpu_hmft_ (already rewritten; the rewrite runs once per stamped INF)' }
  $nl = if ($InfText.Contains("`r`n")) { "`r`n" } else { "`n" }
  $lines = [Collections.Generic.List[string]]::new()
  foreach ($l in ($InfText -split "\r?\n")) { [void]$lines.Add($l) }
  $frag = @($SectionsText -split "\r?\n")
  # 一节的范围：返回 @(节头行号, 最后一个非空行的行号)。节尾是下一个节头（行首 '['）之前。
  # 找不到节头时节头行号为 -1；节内没有条目时最后一行的行号为 -1。INF 与片段共用本函数。
  function Get-HmftSection([string[]]$ls, [string]$section) {
    $head = -1
    for ($i = 0; $i -lt $ls.Count; $i++) { if ($ls[$i].TrimEnd() -eq "[$section]") { $head = $i; break } }
    if ($head -lt 0) { return @(-1, -1) }
    $last = -1
    for ($i = $head + 1; $i -lt $ls.Count -and $ls[$i] -notmatch '^\['; $i++) { if ($ls[$i].Trim()) { $last = $i } }
    return @($head, $last)
  }
  $srcAt = (Get-HmftSection $lines 'SourceDisksFiles')[1]
  if ($srcAt -lt 0) { throw 'INF rewrite (hmft): the [SourceDisksFiles] section (with at least one entry) was not found' }
  $cpyAt = (Get-HmftSection $lines 'Gpu_CopyFiles')[1]
  if ($cpyAt -lt 0) { throw 'INF rewrite (hmft): the [Gpu_CopyFiles] section (with at least one entry) was not found' }
  $anchorAt = @(for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i].TrimEnd() -ceq $anchor) { $i } })
  if ($anchorAt.Count -ne 1) { throw "INF rewrite (hmft): the line '$anchor' was found $($anchorAt.Count) time(s), want exactly 1 (the AddReg line of [Gpu_Device.NT])" }
  $delAt = @(for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i].TrimEnd() -ceq $delReg) { $i } })
  if ($delAt.Count -ne 1) { throw "INF rewrite (hmft): the line '$delReg' was found $($delAt.Count) time(s), want exactly 1 (the DelReg line of [Gpu_Device.NT] that the package with the MFTs drops)" }
  # 只被这一行 DelReg 引用的删除节：节头到下一个节头（行首 '['）之前、或到文件末尾，整段删去。
  $delSec = 'Hmft_Device_DelReg'
  $secAt = @(for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i].TrimEnd() -ceq "[$delSec]") { $i } })
  if ($secAt.Count -ne 1) { throw "INF rewrite (hmft): the section header '[$delSec]' was found $($secAt.Count) time(s), want exactly 1 (the delete section that only the dropped DelReg line references)" }
  $secEnd = $secAt[0] + 1
  while ($secEnd -lt $lines.Count -and $lines[$secEnd] -notmatch '^\[') { $secEnd++ }
  # 片段里选用的各节：节头到最后一个条目，去掉末尾的空行。
  $appendText = ''
  foreach ($s in $Sections) {
    $r = Get-HmftSection $frag $s
    if ($r[0] -lt 0) { throw "INF rewrite (hmft): the registration fragment has no [$s] section" }
    if ($r[1] -lt 0) { throw "INF rewrite (hmft): the [$s] section of the registration fragment has no entry" }
    $appendText += $nl + ($frag[$r[0]..$r[1]] -join $nl) + $nl
  }
  # 先删 DelReg 一行与删除节，三处插入点各减去排在它前面的删除行数；再做三处行内插入，从后往前做（按行号由大到小），
  # 前面的插入不影响后面的行号。三处插入点都不在删去的行里（各在 [SourceDisksFiles]、[Gpu_CopyFiles]、[Gpu_Device.NT]）。
  $drop = @($delAt[0]) + @($secAt[0]..($secEnd - 1))
  $srcAt -= @($drop | Where-Object { $_ -lt $srcAt }).Count
  $cpyAt -= @($drop | Where-Object { $_ -lt $cpyAt }).Count
  $anchorAt[0] -= @($drop | Where-Object { $_ -lt $anchorAt[0] }).Count
  foreach ($i in @($drop | Sort-Object -Descending)) { $lines.RemoveAt($i) }
  $ops = @(
    @{ At = $srcAt; Lines = @($names | ForEach-Object { "$_ = 1" }) },
    @{ At = $cpyAt; Lines = $names },
    @{ At = $anchorAt[0]; Lines = @('AddReg       = ' + ($Sections -join ',')) }
  ) | Sort-Object { $_.At } -Descending
  foreach ($op in $ops) {
    $at = $op.At
    foreach ($n in $op.Lines) { $at++; $lines.Insert($at, $n) }
  }
  $out = $lines -join $nl
  if (-not $out.EndsWith($nl)) { $out += $nl }
  return $out + $appendText
}
if ($WithHmft) {
  if ($HmftDir) {
    $hmftSrc = [IO.Path]::GetFullPath($HmftDir)
    if (-not (Test-Path -LiteralPath $hmftSrc -PathType Container)) { Fail "-HmftDir: $hmftSrc is not a directory (give the mesa\build.ps1 -Hmft output directory with arm64\ and x64\)" }
  } else {
    $hOut = Join-Path $root 'mesa\out'
    $hCand = @(if (Test-Path -LiteralPath $hOut) { Get-ChildItem -LiteralPath $hOut -Directory | Where-Object Name -match '^\d{8}-\d{6}-hmft$' | Sort-Object Name -Descending })
    if (-not $hCand.Count) { Fail "no mesa\out\<yyyyMMdd-HHmmss>-hmft directory (build it with mesa\build.ps1 -Hmft -Arch arm64 and -Arch x64, or give -HmftDir)" }
    $hmftSrc = $hCand[0].FullName
  }
  if (-not (Test-Path -LiteralPath $hmftFragment -PathType Leaf)) { Fail "registration fragment not found: $hmftFragment (hmftprobe inf generates it)" }
  $hmftEnt = @{}
  foreach ($c in $hmftCodecs) {
    $pa = Join-Path $hmftSrc "arm64\$($c.Upstream)"
    $px = Join-Path $hmftSrc "x64\$($c.Upstream)"
    $p86 = Join-Path $hmftSrc "x86\$($c.Upstream)"
    foreach ($p in $pa, $px, $p86) { if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { Fail "-WithHmft: $p missing (the six entities arm64\, x64\ and x86\ x msh264enchmft.dll and msh265enchmft.dll must all be in $hmftSrc)" } }
    Test-PeMachine $pa 0xAA64 "an ARM64 PE (MFT entity $($c.Codec))"
    Test-PeMachine $px 0x8664 "an x64 PE (MFT entity $($c.Codec))"
    Test-PeMachine $p86 0x014C "an x86 PE (MFT entity $($c.Codec))"
    # 上游导出表 dx12enchmft.def 有 5 个名字；三个架构逐条相同，垫片的导出表按实体生成。
    $exA = @(Get-ExportNames $pa)
    $exX = @(Get-ExportNames $px)
    $ex86 = @(Get-ExportNames $p86)
    if ($exA.Count -ne 5 -or ($exA -join ',') -ne ($exX -join ',') -or ($exA -join ',') -ne ($ex86 -join ',')) {
      Fail "MFT entity exports for $($c.Codec): arm64 $($exA.Count) [$($exA -join ',')] vs x64 $($exX.Count) [$($exX -join ',')] vs x86 $($ex86.Count) [$($ex86 -join ',')], want the same 5 names (dx12enchmft.def)"
    }
    foreach ($must in 'DllGetClassObject', 'DllCanUnloadNow') { if ($exA -notcontains $must) { Fail "$pa does not export $must (COM in-process server)" } }
    $sa = Get-UmdSource $pa
    $sx = Get-UmdSource $px
    $s86 = Get-UmdSource $p86
    foreach ($other in @(@('x64', $sx, $sa), @('x86', $s86, $sa))) {
      if ($sa -notlike 'unknown*' -and $other[1] -notlike 'unknown*' -and ($sa -split ' ')[0] -ne ($other[1] -split ' ')[0]) {
        $hmftWarn += "the $($c.Codec) MFT $($other[0]) entity comes from another mesa commit than the ARM64 one ($($other[0]) $($other[1]), arm64 $sa)"
        Say "WARNING: $($hmftWarn[-1])"
      }
    }
    $hmftEnt[$c.Codec] = @{ Arm = $pa; X64 = $px; X86 = $p86; ArmSrc = $sa; X64Src = $sx; X86Src = $s86 }
    Say "=== hmft entities (only with -WithHmft) $($c.Codec): $pa (sha256 $((Get-FileHash -LiteralPath $pa -Algorithm SHA256).Hash.ToLower()), source $sa) + $px (sha256 $((Get-FileHash -LiteralPath $px -Algorithm SHA256).Hash.ToLower()), source $sx) + $p86 (sha256 $((Get-FileHash -LiteralPath $p86 -Algorithm SHA256).Hash.ToLower()), source $s86); $($exA.Count) exports each, same names"
  }
  Say "=== hmft registration: section(s) $($hmftRegSections -join ', ') from $hmftFragment"
}

# ---- 2g. 硬件 MJPEG 解码 MFT 定位与现编（随基础包，两档都带，不设开关） ----
# 三个架构的实体由 mft\build-mft.ps1 现编并盖成包版本，垫片在 3. 步由 umdfwd\build-umdfwd.ps1 构建。注册节与
# 四个文件已写进 driver\rk3588gpu.inf（[Mjpgdec_Device_AddReg]、[Mjpgdec_WowDevice_AddReg]），本脚本不改写 INF。
# 选用的注册节与 -WithHmft 同一口径：变换键、类别键与 64 位 COM 类写在 [Mjpgdec_Device_AddReg]（HKR，GPU 适配器
# 软件键下）；开发板实测 64 位与 32 位进程枚举的是不分位数的 <A>\MediaFoundation\Transforms，激活时 32 位进程在
# <A>\Classes\WOW6432Node\CLSID 找 COM 类，所以 [Mjpgdec_WowDevice_AddReg] 只写 32 位 COM 类。全局 HKCR 一节
# （[Mjpgdec_Global_AddReg]）过不了 infverif /w，不引用。
$mjdRegSections = @('Mjpgdec_Device_AddReg', 'Mjpgdec_WowDevice_AddReg')
# 包内文件次序：垫片（64 位视图的注册名）、ARM64 实体、x64 实体、x86 实体（32 位视图的注册名，不经垫片：
# 32 位进程装不进 ARM64X 映像）。
$mjdFiles = @('rk3588gpu_mjpgdec.dll', 'rk3588gpu_mjpgdec_arm64.dll', 'rk3588gpu_mjpgdec_x64.dll', 'rk3588gpu_mjpgdec_x86.dll')
$mjdFragment = Join-Path $root 'driver\rk3588gpu-mjpgdec-addreg.inf'
if (-not (Test-Path -LiteralPath $mjdFragment -PathType Leaf)) { Fail "registration fragment not found: $mjdFragment (mjpgtool inf generates it; the base INF copies its two AddReg sections)" }
# 现编三个架构：与 D3D12 现编垫片同一做法。x86 实体由 INF 直接注册、不经垫片，文件版本只能在编译时盖成
# 包版本，所以三份都带 -FileVersion $Version。build-mft.ps1 把 -OutDir 再拼上 <arch>，这里传不含架构的目录。
# 中间文件在 out\mft\obj\<arch>\（全局共用），同一时间只能有一个 MFT 构建；本段在一次出包里只做一遍。
$mjdBuild = Join-Path $root "out\mft\$stamp-pkg"
$mjdEnt = @{}
$mjdExports = ''
# 三个架构各自的 obj\<arch> 目录互不共享，并行调用后按固定次序汇总日志与核对导出。
$mjdSpecs = @(@{ Arch = 'arm64'; Machine = 0xAA64; What = 'ARM64' }, @{ Arch = 'x64'; Machine = 0x8664; What = 'x64' }, @{ Arch = 'x86'; Machine = 0x014C; What = 'x86' })
$mjdRaw = @($mjdSpecs | ForEach-Object -Parallel {
  $spec = $_
  $Version = $using:Version
  $noCacheFlag = [bool]$using:Clean
  $outLines = @(& pwsh -NoProfile -File (Join-Path $using:root 'mft\build-mft.ps1') -Arch $spec.Arch -FileVersion $Version -OutDir $using:mjdBuild -NoCache:$noCacheFlag 2>&1 | ForEach-Object { "$_" })
  [pscustomobject]@{ Arch = $spec.Arch; Exit = $LASTEXITCODE; Lines = $outLines }
} -ThrottleLimit 3)
$mjdByArch = @{}
foreach ($r in $mjdRaw) { $mjdByArch[$r.Arch] = $r }
foreach ($a in $mjdSpecs) {
  $ba = @($mjdByArch[$a.Arch].Lines)
  $baExit = $mjdByArch[$a.Arch].Exit
  [IO.File]::WriteAllLines((Join-Path $logDir "build-mft-$($a.Arch).txt"), [string[]]$ba, $utf8)
  $ba | Where-Object { $_ -match '^MFT-BUILD|WARNING|verified:|^=== build' } | ForEach-Object { Say "  $_" }
  if ($baExit -ne 0) { Fail "mft\build-mft.ps1 -Arch $($a.Arch) failed (exit $baExit), see $logDir\build-mft-$($a.Arch).txt" }
  $mjdPass = @($ba | Where-Object { $_ -match '^MFT-BUILD PASS ' } | Select-Object -Last 1)
  if (-not $mjdPass.Count) { Fail "mft\build-mft.ps1 -Arch $($a.Arch) exit 0 but no 'MFT-BUILD PASS' line (see $logDir\build-mft-$($a.Arch).txt)" }
  if ($mjdPass[0] -notmatch 'warnings=0') { Fail "mft\build-mft.ps1 -Arch $($a.Arch) is not 0 warnings: $($mjdPass[0])" }
  $md = Join-Path $mjdBuild "$($a.Arch)\rk3588gpu_mjpgdec_$($a.Arch).dll"
  if (-not (Test-Path -LiteralPath $md -PathType Leaf)) { Fail "mft\build-mft.ps1 -Arch $($a.Arch) exit 0 but $md not found" }
  Test-PeMachine $md $a.Machine "an $($a.What) PE (MJPEG decoder MFT entity)"
  $ex = @(Get-ExportNames $md)
  if ($mjdExports -and ($ex -join ',') -ne $mjdExports) {
    Fail "MJPEG decoder MFT exports for $($a.Arch) differ from the ARM64 entity: $($ex.Count) [$($ex -join ',')] vs [$mjdExports] (mjpgdec.def lists the same five names for all three architectures)"
  }
  if ($ex.Count -ne 5) { Fail "MJPEG decoder MFT entity $md exports $($ex.Count) names [$($ex -join ',')], want the five of mjpgdec.def" }
  foreach ($must in 'DllGetClassObject', 'DllCanUnloadNow') { if ($ex -notcontains $must) { Fail "$md does not export $must (COM in-process server)" } }
  if (-not $mjdExports) { $mjdExports = $ex -join ',' }
  $ms = Get-UmdSource $md
  $mjdEnt[$a.Arch] = @{ Dll = $md; Src = $ms }
  Say "=== mjpgdec entity $($a.Arch): $md (sha256 $(Get-FastSha256 $md), source $ms); $($ex.Count) exports, same names"
}
Say "=== mjpgdec registration: section(s) $($mjdRegSections -join ', ') written by driver\rk3588gpu.inf"

# ---- 3. 打包目录、INF 盖章（两变体各一套：sys + 盖章 INF + 固件） ------------------------------------------------------------
New-Item -ItemType Directory $out | Out-Null
$driverVerDate = $now.AddDays(-1).ToString('MM/dd/yyyy', [Globalization.CultureInfo]::InvariantCulture)
$driverVerLine = "DriverVer   = $driverVerDate,$Version"
# Linux 来宾的 GL 载荷（zink 的 GL 库与 GL 探针）：INF 里这几行的注释都带 $glInfMarker。
# out\linux-aarch64\gl\ 不在时（没跑合一档构建）盖章时去掉这些行，出包与不带 GL 时相同；
# 在时由下面 wddm 一段核对 INF 列的文件名与产物目录逐个相同。
$glInfMarker = 'Linux guest GL payload'
$glLinuxSrc = Join-Path $root 'out\linux-aarch64\gl'
# dev 档不带 linux 部分时同样按"没有 GL 载荷"盖章
$hasGl = $withLinux -and (Test-Path -LiteralPath $glLinuxSrc -PathType Container)
$glInfoLine = ''   # build-info 的 GL 一行；没有 GL 载荷时不加行（build-info 与不带 GL 时相同）
# Linux 来宾的 ICD 载荷在 wddm\ 里的两个文件名（dev 档不带 linux 部分时 INF 去掉它们的行）
$panvkLinuxFiles = @('libvulkan_panfrost.so', 'panfrost_icd.linux.aarch64.json')
function Stamp-Inf ([string]$InfPath, [string]$DestDir, [string]$DropMarker = '') {
  $infText = [IO.File]::ReadAllText($InfPath, [Text.Encoding]::ASCII)
  $infStamped = [regex]::Replace($infText, '(?m)^DriverVer\s*=.*$', "DriverVer   = $driverVerDate,$Version")
  if ($infStamped -eq $infText -and $infText -notmatch [regex]::Escape("DriverVer   = $driverVerDate,$Version")) { Fail "DriverVer line not found in $InfPath" }
  if ($DropMarker) {
    # 只去掉不以 ';' 开头、行尾注释含标记的行（文件清单行），整行注释不动。
    $infStamped = [regex]::Replace($infStamped, "(?m)^[^;\r\n][^\r\n]*;[^\r\n]*$([regex]::Escape($DropMarker))[^\r\n]*\r?\n", '')
  }
  if ($infStamped -match '[^\x00-\x7F]') { Fail "$InfPath must stay ASCII" }
  [IO.File]::WriteAllText((Join-Path $DestDir (Split-Path -Leaf $InfPath)), $infStamped, [Text.Encoding]::ASCII)
}
# 社区驱动的 INF 由 WDK 工具链从 .inx 生成，带 UTF-8 BOM；Stamp-Inf 按 ASCII 读会把
# BOM 读成三个问号写回。本函数按 UTF-8 读（BOM 自动剥掉）、同一个 DriverVer 盖章、核 ASCII 后按 ASCII 写出。
function Stamp-InfBom ([string]$InfPath, [string]$DestDir) {
  $infText = [IO.File]::ReadAllText($InfPath, [Text.UTF8Encoding]::new($false))
  $infStamped = [regex]::Replace($infText, '(?m)^DriverVer\s*=.*$', "DriverVer   = $driverVerDate,$Version")
  if ($infStamped -eq $infText -and $infText -notmatch [regex]::Escape("DriverVer   = $driverVerDate,$Version")) { Fail "DriverVer line not found in $InfPath" }
  if ($infStamped -match '[^\x00-\x7F]') { Fail "$InfPath must stay ASCII after stamping" }
  [IO.File]::WriteAllText((Join-Path $DestDir (Split-Path -Leaf $InfPath)), $infStamped, [Text.Encoding]::ASCII)
}
# dev 档改写盖章的 wddm\rk3588gpu.inf（纯函数）：
#   1. $DropFiles 的每个文件名在 [SourceDisksFiles] 的 "<名> = 1" 行与 [Gpu_CopyFiles] 的文件名行各去掉一行；
#   2. $DropOpenClReg 为真时去掉 OpenCLDriverName、OpenCLDriverNameWow 两个 AddReg 行，在 [Gpu_Device.NT] 一节末尾加
#      "DelReg       = OpenCl_Device_DelReg"，文件末尾追加该节，删除旧包写下的这两个值。原因：覆盖安装保留旧的 AddReg
#      值（见 INF 里 [Hmft_Device_DelReg] 的说明），留下的值指向旧包 DriverStore 目录里的 RusticlOpenCL.dll。
# 每个文件名在两处各恰好一行、两个注册行各恰好一行，否则抛出写明哪一处，不返回半改写的文本。追加的注释是英文：INF 保持 ASCII。
function Convert-DevProfileInf([string]$InfText, [string[]]$DropFiles, [bool]$DropOpenClReg) {
  $nl = if ($InfText.Contains("`r`n")) { "`r`n" } else { "`n" }
  $lines = @($InfText -split "\r?\n")
  $drop = [Collections.Generic.HashSet[int]]::new()
  foreach ($n in @($DropFiles | Where-Object { $_ })) {
    $e = [regex]::Escape($n)
    $src = @(for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match "^\s*$e\s*=\s*1\s*(;.*)?$") { $i } })
    $cpy = @(for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match "^\s*$e\s*(;.*)?$") { $i } })
    if ($src.Count -ne 1 -or $cpy.Count -ne 1) { throw "INF rewrite (-Profile dev): $n appears $($src.Count) time(s) as '$n = 1' and $($cpy.Count) time(s) as a bare file line, want exactly 1 each" }
    [void]$drop.Add($src[0]); [void]$drop.Add($cpy[0])
  }
  $devAt = -1
  if ($DropOpenClReg) {
    foreach ($name in 'OpenCLDriverName', 'OpenCLDriverNameWow') {
      $at = @(for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match "^HKR,,$name,") { $i } })
      if ($at.Count -ne 1) { throw "INF rewrite (-Profile dev): the AddReg line of $name appears $($at.Count) time(s), want exactly 1" }
      [void]$drop.Add($at[0])
    }
    $head = -1
    for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match '^\[Gpu_Device\.NT\]\s*$') { $head = $i; break } }
    if ($head -lt 0) { throw 'INF rewrite (-Profile dev): the [Gpu_Device.NT] section was not found' }
    $devAt = $head
    for ($i = $head + 1; $i -lt $lines.Count -and $lines[$i] -notmatch '^\['; $i++) { if ($lines[$i].Trim()) { $devAt = $i } }
  }
  $res = [Collections.Generic.List[string]]::new()
  for ($i = 0; $i -lt $lines.Count; $i++) {
    if (-not $drop.Contains($i)) { $res.Add($lines[$i]) }
    if ($i -eq $devAt) { $res.Add('DelReg       = OpenCl_Device_DelReg') }
  }
  if ($DropOpenClReg) {
    # 原文以换行结尾时拆出的最后一项是空串：节加在它之前，输出同样以换行结尾
    $tail = $res.Count -and $res[$res.Count - 1] -eq ''
    if ($tail) { $res.RemoveAt($res.Count - 1) }
    foreach ($l in @('', '[OpenCl_Device_DelReg]',
        '; tools\build.ps1 -Profile dev without OpenCL: this package carries no OpenCL files, so delete the two values an',
        '; earlier package wrote (an overwrite install keeps old AddReg values, which name RusticlOpenCL.dll in the old',
        '; package folder).',
        'HKR,,OpenCLDriverName', 'HKR,,OpenCLDriverNameWow')) { $res.Add($l) }
    if ($tail) { $res.Add('') }
  }
  return ($res -join $nl)
}
$infPaths = @{ wddm = (Join-Path $root 'driver\rk3588gpu.inf'); mcdm = (Join-Path $root 'driver\rk3588gpu-mcdm.inf') }
foreach ($v in $variants) {
  $dir = Join-Path $out $v.Name
  New-Item -ItemType Directory $dir | Out-Null
  Copy-Item -LiteralPath $v.Sys $dir
  $drop = if ($v.Name -eq 'wddm' -and -not $hasGl) { $glInfMarker } else { '' }
  Stamp-Inf $infPaths[$v.Name] $dir $drop
  if ($v.Name -eq 'wddm' -and -not ($withOpenCl -and $withLinux)) {
    # dev 档不带的部分：盖章之后、其余改写与 infverif 之前去掉它们在 INF 里的行（GL 载荷的行已按标记去掉）
    $devDrop = @(if (-not $withLinux) { $panvkLinuxFiles }) + @(if (-not $withOpenCl) { $openclPkgFiles })
    $devInf = Join-Path $dir (Split-Path -Leaf $infPaths[$v.Name])
    $devText = [IO.File]::ReadAllText($devInf, [Text.Encoding]::ASCII)
    $devNew = try { Convert-DevProfileInf $devText $devDrop (-not $withOpenCl) } catch { Fail "-Profile dev INF rewrite failed: $($_.Exception.Message)" }
    if ($devNew -match '[^\x00-\x7F]') { Fail "the -Profile dev rewrite of $devInf is not ASCII" }
    [IO.File]::WriteAllText($devInf, $devNew, [Text.Encoding]::ASCII)
    Say "  wddm inf (-Profile dev): dropped $($devDrop -join ', ') from [SourceDisksFiles] and [Gpu_CopyFiles]$(if (-not $withOpenCl) { '; OpenCLDriverName and OpenCLDriverNameWow replaced by [OpenCl_Device_DelReg]' })"
  }
  Test-FileVersion (Join-Path $dir (Split-Path -Leaf $v.Sys)) $Version
  if ($v.Fw) { Copy-Item -LiteralPath $firmware $dir }
  if ($v.Name -eq 'wddm') {
    # UMD + 名单文件进 wddm\（INF CopyFiles → %13%；UMD 在 DLL 旁找 rk_umd_deny.txt，mesa X3Smoke.cpp x3_read_dll_file）。
    # 缺省放行，名单是拒绝名单，只列"用本驱动会出问题、还没修好"的进程（Godot 兼容模式
    # 10-27 已修；Blender 走 OpenGL/Vulkan，不经本驱动）。在 $denyText 里一行一项，原因与出处写在同一行的
    # ';#' 之后。ASCII、CRLF。
    # UMD 三件由 umdfwd\build-umdfwd.ps1 放进来（现编 ARM64X 垫片 + 两份真 UMD 改固定名），不过就停。
    # 注册名是带代码的垫片（按自己目录的全路径装实体），不再是纯转发。
    # 两份真 UMD 都用 GetModuleFileName(自身) 找同目录的 rk_umd_deny.txt / rk_umd_off.txt，三件同在 %13% 即可。
    $fwdWork = Join-Path $root "out\umdfwd\$stamp"
    Say "=== umdfwd (umdfwd\build-umdfwd.ps1 -> wddm\$umdName + $umdArmName + $umdX64Name; work $fwdWork)"
    $fb = & pwsh -NoProfile -File (Join-Path $root 'umdfwd\build-umdfwd.ps1') -Arm64Umd $umdSrc -X64Umd $umdX64Src -FileVersion $Version -OutDir $dir -WorkDir $fwdWork -NoCache:$Clean -DevRedirect:($PkgProfile -eq 'dev' -and $SkipTest) 2>&1 | ForEach-Object { "$_" }
    $fbExit = $LASTEXITCODE
    [IO.File]::WriteAllLines((Join-Path $logDir 'build-umdfwd.txt'), [string[]]$fb, $utf8)
    # 垫片的导出面那一行是 "  fwdcheck: FWDCHECK-SHIM ..."（umdfwd 给它加前缀），要单独列进摘要。
    $fb | Where-Object { $_ -match '^UMDFWD |WARNING|dumpbin /|peview |FileVersion|^  SHIMCHECK-|^  FWDCHECK-|fwdcheck: FWDCHECK-SHIM|^  RESULT' } | ForEach-Object { Say "  $_" }
    if ($fbExit -ne 0) { Fail "umdfwd\build-umdfwd.ps1 failed (exit $fbExit), see $logDir\build-umdfwd.txt" }
    $fwdLine = @($fb | Where-Object { $_ -match '^UMDFWD shim \S+ sha256 ([0-9a-f]{64}) version (\S+)' } | Select-Object -Last 1)
    if (-not $fwdLine.Count) { Fail "build-umdfwd.ps1 exit 0 but no 'UMDFWD shim' line (see $logDir\build-umdfwd.txt)" }
    [void]($fwdLine[0] -match '^UMDFWD shim \S+ sha256 ([0-9a-f]{64}) version (\S+)')
    $umdFwdSha = $Matches[1]; $umdFwdVer = $Matches[2]
    $umdSrcInfo = @{
      arm64 = (@($fb | Where-Object { $_ -match '^UMDFWD arm64 ' }) | ForEach-Object { $_ -replace '^.*\(source ', '' -replace '\)$', '' } | Select-Object -Last 1)
      x64   = (@($fb | Where-Object { $_ -match '^UMDFWD x64 ' }) | ForEach-Object { $_ -replace '^.*\(source ', '' -replace '\)$', '' } | Select-Object -Last 1)
    }
    $umdWarn = @($fb | Where-Object { $_ -match '^WARNING' })
    foreach ($n in 'fwdcheck-arm64.exe', 'fwdcheck-x64.exe', 'shimcheck-arm64.exe', 'shimcheck-x64.exe') { if (-not (Test-Path -LiteralPath (Join-Path $fwdWork $n))) { Fail "build-umdfwd.ps1 exit 0 but $fwdWork\$n not found" } }
    # 拒绝名单缺省内容：注释头 + 已知问题进程。现在没有已知要拦的进程：2026-10-27 收进的四个系统
    # 壳层进程已撤出名单。以后再有用本驱动出问题、还没修好的
    # 进程，按"名字 ;# 原因与出处"加一行。名字比较不分大小写。原因写在 ';#' 之后：UMD 只把条目开头的 '#'
    # 当注释，名字后直接跟 '#' 会整串当成名字，什么进程都拦不住（UmdPolicy.h 的 ScanList）。
    # resident-recover.ps1 的 $DefaultDeny 必须与这里逐字节相同（install-resident 按哈希核），test-tools 核对。
    $denyText = "# rk_umd_deny.txt: processes refused by the D3D UMD (rk3588gpu_umd*.dll).`r`n" +
      "# Every process is accepted by default. One name per line refuses it; a`r`n" +
      "# single * line refuses every process (the recovery stop switch, as umd-off writes).`r`n" +
      "# No process is known to need refusing now. The four shell processes listed on`r`n" +
      "# 2026-10-27 were removed the same day after the driver fix.`r`n" +
      "# Add each process found to break with this driver and not yet fixed as one`r`n" +
      "# line, with the reason and the record after ';#' on the same line. Without the`r`n" +
      "# ';' the # and the reason become part of the name and the entry matches nothing.`r`n" +
      "# Generated by tools\build.ps1 on every package build.`r`n"
    [IO.File]::WriteAllText((Join-Path $dir 'rk_umd_deny.txt'), $denyText, [Text.Encoding]::ASCII)
    # x86 UMD 原样拷进 wddm\（INF CopyFiles → %13%，UserModeDriverNameWow 写它的全路径）；它同样用
    # GetModuleFileName(自身) 找同目录的 rk_umd_deny.txt / rk_umd_off.txt（DriverStore 不受 WoW64 文件重定向影响）
    Copy-PkgFile $umdX86Src (Join-Path $dir $umdX86Name)
    Say "  wddm umd: $umdName (ARM64X shim $umdFwdVer) + $umdArmName (from $umdSrc) + $umdX64Name (from $umdX64Src) + $umdX86Name (from $umdX86Src) + rk_umd_deny.txt (default is allow; comment header only, no process denied)"
    # 按包内的文件再核一次注册名（build-umdfwd 已核过一次）：两个视图的 machine 对、导出名与同目录实体
    # 逐个相同、导出全在本模块（不转发）、导入只有系统 DLL。
    Test-UmdShim (Join-Path $dir $umdName) $umdArmName $umdX64Name
    # HLK 按 UserModeDriverName 的三项核对同一个文件三遍，文件版本必须等于 INF 的 DriverVer。
    Test-FileVersion (Join-Path $dir $umdName) $Version
  }
  if ($v.Name -eq 'wddm') {
    # ICD 件进 wddm\（rk3588gpu.inf 把它们装进 %13%，Vulkan 与系统 opengl32 都读 GPU 适配器软件键）。
    # 不出 disp\，只有这一条显示路径。整套多架构件：注册名 vulkan_panfrost.dll /
    # libgallium_wgl.dll 是 ARM64X 垫片 DLL（第一次调用时装同目录实体，原生视图 *_arm64、EC 视图
    # *_x64），三份实体与两份 JSON 同目录；32 位进程装不进 ARM64X，INF 的四个 *Wow 值直接指 *_x86 实体与 i686 清单。
    foreach ($n in $icdPkgFiles) { Copy-PkgFile (Join-Path $vulkanSrc $n) $dir }
    # 机器类型核对：实体逐个对 machine；注册名必须是 ARM64X 垫片（占了注册名的纯 ARM64 文件会让
    # x64 模拟进程报 193，纯 x64 又会让原生进程找不到驱动），导出名与实体的对应由 Test-IcdShim 核。
    Test-PeMachine (Join-Path $dir 'vulkan_panfrost_arm64.dll') 0xAA64 'an ARM64 PE (Vulkan entity)'
    Test-PeMachine (Join-Path $dir 'vulkan_panfrost_x64.dll') 0x8664 'an x64 PE (Vulkan entity)'
    Test-PeMachine (Join-Path $dir 'vulkan_panfrost_x86.dll') 0x014C 'an x86 PE (Vulkan entity)'
    Test-PeMachine (Join-Path $dir 'libgallium_wgl_arm64.dll') 0xAA64 'an ARM64 PE (WGL entity)'
    Test-PeMachine (Join-Path $dir 'libgallium_wgl_x64.dll') 0x8664 'an x64 PE (WGL entity)'
    Test-PeMachine (Join-Path $dir 'libgallium_wgl_x86.dll') 0x014C 'an x86 PE (WGL entity)'
    Test-IcdShim (Join-Path $dir 'vulkan_panfrost.dll') 'vulkan_panfrost_arm64.dll' 'vulkan_panfrost_x64.dll'
    Test-IcdShim (Join-Path $dir 'libgallium_wgl.dll') 'libgallium_wgl_arm64.dll' 'libgallium_wgl_x64.dll'
    # 两份 ICD JSON 的 DriverStore 版：内容同 mesa 包，只把 library_path 换成同目录相对（loader v1.3.301
    # combine_manifest_directory_and_library_path：裸文件名走系统 DLL 搜索路径，带分隔符才相对 JSON 所在目录
    # = FileRepository\<inf>.inf_*）。aarch64 清单指转发 DLL（64 位进程），i686 清单指 x86 实体（32 位进程）。
    # 下面只重写已知的四个字段；ICD 包的 JSON 将来多出字段（如 is_portability_driver）时不许静默丢掉
    foreach ($icdJsonSpec in @(@('panfrost_icd.aarch64.json', '.\vulkan_panfrost.dll'), @('panfrost_icd.i686.json', '.\vulkan_panfrost_x86.dll'))) {
      $ji = Get-Content -LiteralPath (Join-Path $vulkanSrc $icdJsonSpec[0]) -Raw | ConvertFrom-Json
      $jiExtra = @($ji.PSObject.Properties.Name | Where-Object { $_ -notin 'ICD', 'file_format_version' }) + @($ji.ICD.PSObject.Properties.Name | Where-Object { $_ -notin 'api_version', 'library_arch', 'library_path' })
      if ($jiExtra.Count) { Fail "ICD JSON $($icdJsonSpec[0]) in $vulkanSrc has field(s) the DriverStore rewrite does not carry: $($jiExtra -join ', ') (extend tools\build.ps1 step 3)" }
      $dsJson = (@"
{
    "ICD": {
        "api_version": "$($ji.ICD.api_version)",
        "library_arch": "$($ji.ICD.library_arch)",
        "library_path": "$($icdJsonSpec[1].Replace('\', '\\'))"
    },
    "file_format_version": "$($ji.file_format_version)"
}
"@ -replace "`r`n", "`n")
      $jc = $dsJson | ConvertFrom-Json
      if ($jc.ICD.library_path -ne $icdJsonSpec[1]) { Fail "DriverStore variant of $($icdJsonSpec[0]) is wrong (library_path)" }
      $icdDst = Join-Path $dir $icdJsonSpec[0]
      if (Test-Path -LiteralPath $icdDst -PathType Leaf) { Remove-Item -LiteralPath $icdDst -Force }
      [IO.File]::WriteAllText($icdDst, $dsJson + "`n", $utf8)
    }
    Say "  $($v.Name) ICD: vulkan_panfrost.dll + libgallium_wgl.dll (ARM64X shims) + 6 entities (arm64/x64/x86) + panfrost_icd.aarch64.json (library_path=.\vulkan_panfrost.dll) + panfrost_icd.i686.json (library_path=.\vulkan_panfrost_x86.dll)"
  }
  if ($v.Name -eq 'wddm' -and -not $withLinux) {
    Say "  wddm linux-guest ICD and GL: not in the package (-Profile $PkgProfile without the linux part)"
  }
  if ($v.Name -eq 'wddm' -and $withLinux) {
    # Linux 来宾用的 ICD 载荷进 wddm\。INF 只把它们当普通文件拷进 %13%，不在 [Gpu_Software_AddReg]
    # 登记任何值——Windows 不加载它们；板上安装脚本再把两件拷进来宾的 /usr/lib 与 /usr/share/vulkan/icd.d。
    # 来源是 aarch64 交叉构建的产物目录，清单保持构建时的绝对路径 /usr/lib/libvulkan_panfrost.so（来宾里按
    # 这个路径加载），因此原样拷、只改包内文件名。缺件即停：缺文件的包要等装到板上才发现。
    $panvkLinuxSrc = Join-Path $root 'out\linux-aarch64'
    $panvkSoName = $panvkLinuxFiles[0]
    $panvkJsonName = $panvkLinuxFiles[1]
    $panvkSoSrc = Join-Path $panvkLinuxSrc $panvkSoName
    $panvkJsonSrc = Join-Path $panvkLinuxSrc 'panfrost_icd.aarch64.json'
    foreach ($p in @($panvkSoSrc, $panvkJsonSrc)) {
      if (-not (Test-Path -LiteralPath $p -PathType Leaf)) {
        Fail "Linux guest ICD: path=$panvkLinuxSrc field=$(Split-Path -Leaf $p) value=missing (run tools\wsl\build-panvk-linux.ps1 first)"
      }
    }
    # ELF 头：0x7F 'E' 'L' 'F'、64 位、小端、e_type=ET_DYN(3)、e_machine=EM_AARCH64(183)。机器类型不对时
    # 不可能是板上要加载的那份，停。大小另记：截断或空文件在这里就露出来。
    $soBytes = [IO.File]::ReadAllBytes($panvkSoSrc)
    $soMagic = if ($soBytes.Length -ge 4) { [BitConverter]::ToString($soBytes, 0, 4) } else { 'short' }
    $soClassData = if ($soBytes.Length -ge 6) { "$($soBytes[4])/$($soBytes[5])" } else { 'short' }
    $soType = if ($soBytes.Length -ge 18) { [BitConverter]::ToUInt16($soBytes, 16) } else { -1 }
    $soMachine = if ($soBytes.Length -ge 20) { [BitConverter]::ToUInt16($soBytes, 18) } else { -1 }
    if ($soMagic -ne '7F-45-4C-46' -or $soClassData -ne '2/1' -or $soType -ne 3 -or $soMachine -ne 0xB7 -or $soBytes.Length -lt 1MB) {
      Fail "Linux guest ICD: path=$panvkSoSrc field=ELF value=magic=$soMagic class/data=$soClassData type=$soType machine=0x$('{0:X4}' -f $soMachine) size=$($soBytes.Length) (expected a little-endian ELF64 ET_DYN for EM_AARCH64, at least 1 MiB)"
    }
    # 清单的 library_path 必须是构建时的绝对路径；与文档约定不符时停，不改写（改写入库路径会让来宾找不到库）。
    $lj = Get-Content -LiteralPath $panvkJsonSrc -Raw | ConvertFrom-Json
    if ($lj.ICD.library_path -ne '/usr/lib/libvulkan_panfrost.so') {
      Fail "Linux guest ICD: path=$panvkJsonSrc field=ICD.library_path value=$($lj.ICD.library_path) (expected /usr/lib/libvulkan_panfrost.so)"
    }
    Copy-Item -LiteralPath $panvkSoSrc (Join-Path $dir $panvkSoName)
    Copy-Item -LiteralPath $panvkJsonSrc (Join-Path $dir $panvkJsonName)
    Say "  wddm linux-guest ICD: $panvkSoName (ELF AArch64, $($soBytes.Length) bytes) + $panvkJsonName (library_path=/usr/lib/libvulkan_panfrost.so, api_version=$($lj.ICD.api_version)) from $panvkLinuxSrc"
    # Linux 来宾的 GL 载荷：gl\ 下的 .so 与 tests\glprobe-linux 原样拷进 wddm\，INF 同样只当普通文件
    # 拷进 %13%；板上 install-panvk-linux.ps1 -WithGl 再装进来宾的 /usr/lib/rk3588gpu-gl 与 /usr/local/bin。
    # 文件名按 SONAME，libgallium 的文件名带 mesa 版本：INF 列的名字（注释带 $glInfMarker 的
    # SourceDisksFiles 行）与产物逐个相同才出包，换 mesa 版本没改 INF 时在这里停。
    if ($hasGl) {
      $glFiles = @(Get-ChildItem -LiteralPath $glLinuxSrc -File | ForEach-Object { $_.FullName })
      $glProbeSrc = Join-Path $root 'out\linux-aarch64\tests\glprobe-linux'
      if (-not (Test-Path -LiteralPath $glProbeSrc -PathType Leaf)) {
        Fail "Linux guest GL: path=$glProbeSrc field=glprobe-linux value=missing (run tools\wsl\build-panvk-linux.ps1 first)"
      }
      $glFiles += $glProbeSrc
      $glHave = @($glFiles | ForEach-Object { Split-Path -Leaf $_ } | Sort-Object)
      $stampedInf = [IO.File]::ReadAllText((Join-Path $dir 'rk3588gpu.inf'), [Text.Encoding]::ASCII)
      $glListed = @([regex]::Matches($stampedInf, "(?m)^(\S+)\s*=\s*1\s*;[^\r\n]*$([regex]::Escape($glInfMarker))") | ForEach-Object { $_.Groups[1].Value } | Sort-Object)
      if (($glHave -join ',') -ne ($glListed -join ',')) {
        Fail "Linux guest GL: path=$glLinuxSrc field=file-names value=have=$($glHave -join ',') inf=$($glListed -join ',') (rk3588gpu.inf SourceDisksFiles lines marked '$glInfMarker' must name exactly these files; libgallium-<mesa version>.so changes with mesa)"
      }
      $glSay = @()
      foreach ($f in $glFiles) {
        # ELF 头：64 位、小端、EM_AARCH64(183)；库是 ET_DYN(3)，探针是 PIE（ET_DYN）或 ET_EXEC(2)。
        $b = [IO.File]::ReadAllBytes($f)
        $magic = if ($b.Length -ge 4) { [BitConverter]::ToString($b, 0, 4) } else { 'short' }
        $classData = if ($b.Length -ge 6) { "$($b[4])/$($b[5])" } else { 'short' }
        $type = if ($b.Length -ge 18) { [BitConverter]::ToUInt16($b, 16) } else { -1 }
        $machine = if ($b.Length -ge 20) { [BitConverter]::ToUInt16($b, 18) } else { -1 }
        if ($magic -ne '7F-45-4C-46' -or $classData -ne '2/1' -or ($type -ne 3 -and $type -ne 2) -or $machine -ne 0xB7) {
          Fail "Linux guest GL: path=$f field=ELF value=magic=$magic class/data=$classData type=$type machine=0x$('{0:X4}' -f $machine) size=$($b.Length) (expected a little-endian ELF64 ET_DYN or ET_EXEC for EM_AARCH64)"
        }
        Copy-Item -LiteralPath $f $dir
        $glSay += "$(Split-Path -Leaf $f) ($($b.Length) bytes)"
      }
      Say "  wddm linux-guest GL: $($glSay -join ', ') (ELF AArch64) from $glLinuxSrc and tests\glprobe-linux"
      $glInfoLine = "linux guest gl wddm\ = $($glSay -join ', ') (zink over PanVK for the WSL guest, AArch64 ELF; from $glLinuxSrc and out\linux-aarch64\tests\glprobe-linux; INF copies them into %13% as plain files; install-panvk-linux.ps1 -WithGl puts the libraries into /usr/lib/rk3588gpu-gl and the probe into /usr/local/bin)"
    } else {
      Say "  wddm linux-guest GL: none ($glLinuxSrc not found; INF lines marked '$glInfMarker' dropped)"
    }
  }
  if ($v.Name -eq 'wddm' -and $withOpenCl) {
    # OpenCL：垫片与三份实体进 wddm\（rk3588gpu.inf 的 CopyFiles 装进 %13%，OpenCLDriverName /
    # OpenCLDriverNameWow 在同一个软件键段）。机器类型逐个对；垫片的两个视图与同目录实体逐个同名（Test-ShimDll，
    # 与 ICD、UMD 的注册名同一套核对）；x86 实体的导出与 ARM64 实体逐条相同（32 位进程直接装它，不经垫片）。
    # 包里不带 ICD 加载器：系统自带（System32 是 ARM64X，SysWOW64 是 x86），驱动文件只落 DriverStore。
    foreach ($n in $openclPkgFiles) { Copy-PkgFile (Join-Path $openclSrc $n) $dir }
    Test-PeMachine (Join-Path $dir 'RusticlOpenCL_arm64.dll') 0xAA64 'an ARM64 PE (OpenCL entity)'
    Test-PeMachine (Join-Path $dir 'RusticlOpenCL_x64.dll') 0x8664 'an x64 PE (OpenCL entity)'
    Test-PeMachine (Join-Path $dir 'RusticlOpenCL_x86.dll') 0x014C 'an x86 PE (OpenCL entity)'
    Test-ShimDll (Join-Path $dir $openclShim) 'RusticlOpenCL_arm64.dll' 'RusticlOpenCL_x64.dll' 'opencl shim'
    $exClArm = @(Get-ExportNames (Join-Path $dir 'RusticlOpenCL_arm64.dll'))
    $exClX86 = @(Get-ExportNames (Join-Path $dir 'RusticlOpenCL_x86.dll'))
    if (-not $exClX86.Count -or ($exClX86 -join ',') -ne ($exClArm -join ',')) { Fail "RusticlOpenCL_x86.dll exports differ from the ARM64 entity: x86 $($exClX86.Count) [$($exClX86 -join ',')] vs arm64 $($exClArm.Count) (build both from the same mesa commit)" }
    if (Test-Path -LiteralPath (Join-Path $dir 'OpenCL.dll')) { Fail "wddm\ carries OpenCL.dll: the package must not ship an ICD loader (System32 and SysWOW64 hold the system one)" }
    Say "  wddm opencl: $openclShim (ARM64X shim) + $($openclEntities -join ' + ') + no loader (the system one is used); $($exClArm.Count) exports each"
  }
  if ($v.Name -eq 'wddm') {
    # D3D12 四件进 wddm\（仓库的 driver\rk3588gpu.inf 已列出它们并注册两个第 4 项；D12-LOAD-BUILD）。盖章只改
    # DriverVer，不再改写 INF。
    # 垫片由 umdfwd\build-umdfwd.ps1 的通用路径现编（-Kind d3d12）：核两个视图、导出面与实体逐条相同、
    # 电脑上演练装载与"实体挪走"的负例，不过就停。工作目录与 D3D UMD 的那次分开（脚本按固定名写中间件）。
    # 三份实体各带 mesa 版本的版本资源（x64 原生档同样编）；垫片的版本资源由 -FileVersion 盖成包版本。
    $fwd12Work = Join-Path $root "out\umdfwd\$stamp-d3d12"
    Say "=== d3d12 umd (umdfwd\build-umdfwd.ps1 -Kind d3d12 -> wddm\$($d3d12Files -join ' + '); work $fwd12Work)"
    $fb12 = & pwsh -NoProfile -File (Join-Path $root 'umdfwd\build-umdfwd.ps1') -Arm64Dll $d3d12Src -X64Dll $d3d12X64Src -OutputName $d3d12ShimName -Arm64Target $d3d12ArmName -X64Target $d3d12X64Name -ShimSource d3d12shim.c -Kind d3d12 -RequiredExport OpenAdapter12 -FileVersion $Version -OutDir $dir -WorkDir $fwd12Work -NoCache:$Clean -DevRedirect:($PkgProfile -eq 'dev' -and $SkipTest) 2>&1 | ForEach-Object { "$_" }
    $fb12Exit = $LASTEXITCODE
    [IO.File]::WriteAllLines((Join-Path $logDir 'build-umdfwd-d3d12.txt'), [string[]]$fb12, $utf8)
    $fb12 | Where-Object { $_ -match '^UMDFWD |WARNING|dumpbin /|peview |FileVersion|^  SHIMCHECK-|^  RESULT' } | ForEach-Object { Say "  $_" }
    if ($fb12Exit -ne 0) { Fail "umdfwd\build-umdfwd.ps1 -Kind d3d12 failed (exit $fb12Exit), see $logDir\build-umdfwd-d3d12.txt" }
    $fwd12Line = @($fb12 | Where-Object { $_ -match '^UMDFWD shim \S+ sha256 ([0-9a-f]{64}) version (\S+)' } | Select-Object -Last 1)
    if (-not $fwd12Line.Count) { Fail "build-umdfwd.ps1 -Kind d3d12 exit 0 but no 'UMDFWD shim' line (see $logDir\build-umdfwd-d3d12.txt)" }
    [void]($fwd12Line[0] -match '^UMDFWD shim \S+ sha256 ([0-9a-f]{64}) version (\S+)')
    $d3d12ShimSha = $Matches[1]; $d3d12ShimVer = $Matches[2]
    # x86 实体不经垫片：32 位进程按 UserModeDriverNameWow 的第 4 项直接装载同目录的这一份。
    Copy-PkgFile $d3d12X86Src (Join-Path $dir $d3d12X86Name)
    # HLK 按 UserModeDriverName 的第 4 项核对这个文件，文件版本必须等于 INF 的 DriverVer。
    Test-FileVersion (Join-Path $dir $d3d12ShimName) $Version
    $d3d12SrcInfo = @{
      arm64 = (@($fb12 | Where-Object { $_ -match '^UMDFWD arm64 ' }) | ForEach-Object { $_ -replace '^.*\(source ', '' -replace '\)$', '' } | Select-Object -Last 1)
      x64   = (@($fb12 | Where-Object { $_ -match '^UMDFWD x64 ' }) | ForEach-Object { $_ -replace '^.*\(source ', '' -replace '\)$', '' } | Select-Object -Last 1)
    }
    Say "  wddm inf: UserModeDriverName item 4 = %13%\rk3588gpu_umd12.dll, UserModeDriverNameWow item 4 = %13%\rk3588gpu_umd12_x86.dll (from driver\rk3588gpu.inf; the sealed INF only changes DriverVer)"
  }
  if ($v.Name -eq 'wddm' -and $WithHmft) {
    # 硬件编码 MFT 的八个文件进 wddm\（改写后的 INF 把它们装进 %13%，注册节把 COM 类与 MFT 写在 GPU 适配器软件键下）。
    # 每种编码一个垫片，由 umdfwd\build-umdfwd.ps1 的通用路径构建（-Kind mft）：核对两个视图、导出与实体逐条
    # 相同，在电脑上演练装载与"实体缺失"的负例，任一项不通过即停止。build-umdfwd.ps1 在工作目录里按固定
    # 文件名写中间文件，因此两种编码各用一个工作目录。x86 实体不经垫片，按包内名直接拷入。
    $hmftShim = @{}
    foreach ($c in $hmftCodecs) {
      $hShim = "rk3588gpu_hmft_$($c.Codec).dll"
      $hArm = "rk3588gpu_hmft_$($c.Codec)_arm64.dll"
      $hX64 = "rk3588gpu_hmft_$($c.Codec)_x64.dll"
      $hX86 = "rk3588gpu_hmft_$($c.Codec)_x86.dll"
      $hWork = Join-Path $root "out\umdfwd\$stamp-hmft-$($c.Codec)"
      Say "=== hmft $($c.Codec) (umdfwd\build-umdfwd.ps1 -Kind mft -> wddm\$hShim + $hArm + $hX64, + $hX86 copied; work $hWork)"
      $fbH = & pwsh -NoProfile -File (Join-Path $root 'umdfwd\build-umdfwd.ps1') -Arm64Dll $hmftEnt[$c.Codec].Arm -X64Dll $hmftEnt[$c.Codec].X64 -OutputName $hShim -Arm64Target $hArm -X64Target $hX64 -ShimSource mftshim.c -Kind mft -RequiredExport 'DllGetClassObject,DllCanUnloadNow' -FileVersion $Version -OutDir $dir -WorkDir $hWork -NoCache:$Clean -DevRedirect:($PkgProfile -eq 'dev' -and $SkipTest) 2>&1 | ForEach-Object { "$_" }
      $fbHExit = $LASTEXITCODE
      $hLog = Join-Path $logDir "build-umdfwd-hmft-$($c.Codec).txt"
      [IO.File]::WriteAllLines($hLog, [string[]]$fbH, $utf8)
      $fbH | Where-Object { $_ -match '^UMDFWD |WARNING|dumpbin /|peview |FileVersion|^  SHIMCHECK-|^  -noentity: SHIMCHECK-|^  RESULT' } | ForEach-Object { Say "  $_" }
      if ($fbHExit -ne 0) { Fail "umdfwd\build-umdfwd.ps1 -Kind mft ($($c.Codec)) failed (exit $fbHExit), see $hLog" }
      $hLine = @($fbH | Where-Object { $_ -match '^UMDFWD shim \S+ sha256 ([0-9a-f]{64}) version (\S+)' } | Select-Object -Last 1)
      if (-not $hLine.Count) { Fail "build-umdfwd.ps1 -Kind mft ($($c.Codec)) exit 0 but no 'UMDFWD shim' line (see $hLog)" }
      [void]($hLine[0] -match '^UMDFWD shim \S+ sha256 ([0-9a-f]{64}) version (\S+)')
      $hmftShim[$c.Codec] = @{ Sha = $Matches[1]; Ver = $Matches[2]; Work = "out\umdfwd\$stamp-hmft-$($c.Codec)" }
      # 垫片的文件版本等于包版本，与 D3D、D3D12 垫片相同（由文件版本即可判断属于哪个驱动包）。
      Test-FileVersion (Join-Path $dir $hShim) $Version
      # x86 实体不经垫片：32 位进程按 32 位 COM 类的 InprocServer32 直接装载同目录的这一份。它的文件版本是
      # mesa 的版本，打包不能改写（没有垫片），只读出写进 build-info。
      Copy-PkgFile $hmftEnt[$c.Codec].X86 (Join-Path $dir $hX86)
      $hmftShim[$c.Codec].X86Ver = [Diagnostics.FileVersionInfo]::GetVersionInfo((Join-Path $dir $hX86)).FileVersion
    }
    # 盖章的 INF 再改写五处（Convert-HmftInf，纯函数），在 D3D12 的四处改写之后、本变体的 infverif 之前：
    # 失败即停止，不写改写一半的文本；随后的 infverif 同时核对改写后的 INF。mcdm\ 的 INF 不改。
    $infHPath = Join-Path $dir (Split-Path -Leaf $infPaths[$v.Name])
    $infHText = [IO.File]::ReadAllText($infHPath, [Text.Encoding]::ASCII)
    $fragHText = [IO.File]::ReadAllText($hmftFragment, [Text.Encoding]::ASCII)
    $infHNew = try { Convert-HmftInf $infHText $fragHText $hmftRegSections } catch { Fail "MFT INF rewrite failed: $($_.Exception.Message)" }
    if ($infHNew -eq $infHText) { Fail "MFT INF rewrite left $infHPath unchanged" }
    if ($infHNew -match '[^\x00-\x7F]') { Fail "the MFT-rewritten $infHPath is not ASCII" }
    [IO.File]::WriteAllText($infHPath, $infHNew, [Text.Encoding]::ASCII)
    Say "  wddm inf: + 8 [SourceDisksFiles] lines + 8 [Gpu_CopyFiles] lines + 'AddReg       = $($hmftRegSections -join ',')' in [Gpu_Device.NT] + section(s) $($hmftRegSections -join ', ') appended from driver\rk3588gpu-hmft-addreg.inf; 'DelReg       = Hmft_Device_DelReg' removed from [Gpu_Device.NT] (driver\rk3588gpu.inf in the repo unchanged)"
  }
  if ($v.Name -eq 'wddm') {
    # 硬件 MJPEG 解码 MFT 的四个文件进 wddm\（driver\rk3588gpu.inf 把它们装进 %13%，注册节把 COM 类与 MFT 写在
    # GPU 适配器软件键下）。垫片由 umdfwd\build-umdfwd.ps1 的通用路径构建（-Kind mft）：核对两个视图、导出与实体
    # 逐条相同，在电脑上演练装载与"实体缺失"的负例，任一项不通过即停止。build-umdfwd.ps1 在工作目录里按固定文件名
    # 写中间文件，因此本 MFT 用自己的一份工作目录。x86 实体不经垫片，按包内名直接拷入；三份实体的文件版本已在 2g 步
    # 由 build-mft.ps1 -FileVersion 盖成包版本（与 -WithHmft 的 x86 实体不同：那两份由 mesa 出，本驱动不能改写）。
    $mjdShim = $mjdFiles[0]
    $mjdArm = $mjdFiles[1]
    $mjdX64 = $mjdFiles[2]
    $mjdX86 = $mjdFiles[3]
    $mjdWork = Join-Path $root "out\umdfwd\$stamp-mjpgdec"
    Say "=== mjpgdec (umdfwd\build-umdfwd.ps1 -Kind mft -> wddm\$mjdShim + $mjdArm + $mjdX64, + $mjdX86 copied; work $mjdWork)"
    $fbM = & pwsh -NoProfile -File (Join-Path $root 'umdfwd\build-umdfwd.ps1') -Arm64Dll $mjdEnt['arm64'].Dll -X64Dll $mjdEnt['x64'].Dll -OutputName $mjdShim -Arm64Target $mjdArm -X64Target $mjdX64 -ShimSource mftshim.c -Kind mft -RequiredExport 'DllGetClassObject,DllCanUnloadNow' -FileVersion $Version -OutDir $dir -WorkDir $mjdWork -NoCache:$Clean -DevRedirect:($PkgProfile -eq 'dev' -and $SkipTest) 2>&1 | ForEach-Object { "$_" }
    $fbMExit = $LASTEXITCODE
    $mLog = Join-Path $logDir 'build-umdfwd-mjpgdec.txt'
    [IO.File]::WriteAllLines($mLog, [string[]]$fbM, $utf8)
    $fbM | Where-Object { $_ -match '^UMDFWD |WARNING|dumpbin /|peview |FileVersion|^  SHIMCHECK-|^  -noentity: SHIMCHECK-|^  RESULT' } | ForEach-Object { Say "  $_" }
    if ($fbMExit -ne 0) { Fail "umdfwd\build-umdfwd.ps1 -Kind mft (mjpgdec) failed (exit $fbMExit), see $mLog" }
    $mLine = @($fbM | Where-Object { $_ -match '^UMDFWD shim \S+ sha256 ([0-9a-f]{64}) version (\S+)' } | Select-Object -Last 1)
    if (-not $mLine.Count) { Fail "build-umdfwd.ps1 -Kind mft (mjpgdec) exit 0 but no 'UMDFWD shim' line (see $mLog)" }
    [void]($mLine[0] -match '^UMDFWD shim \S+ sha256 ([0-9a-f]{64}) version (\S+)')
    $mjdShimSha = $Matches[1]; $mjdShimVer = $Matches[2]
    $mjdShimWork = "out\umdfwd\$stamp-mjpgdec"
    # 垫片的文件版本等于包版本，与 D3D、D3D12 与编码 MFT 的垫片相同。
    Test-FileVersion (Join-Path $dir $mjdShim) $Version
    # x86 实体不经垫片：32 位进程按 32 位 COM 类的 InprocServer32 直接装载同目录的这一份。三份实体的文件版本由
    # mft\build-mft.ps1 -FileVersion 盖过，同样要等于包版本（HLK 按 INF 注册的 DLL 逐个核对）。
    Copy-PkgFile $mjdEnt['x86'].Dll (Join-Path $dir $mjdX86)
    foreach ($n in $mjdArm, $mjdX64, $mjdX86) { Test-FileVersion (Join-Path $dir $n) $Version }
    # driver\rk3588gpu.inf 已经写着四个文件与两节 AddReg；本变体只需按包内容核对，不改写 INF。
    Say "  wddm inf: lists the 4 mjpgdec files in [SourceDisksFiles] and [Gpu_CopyFiles], 'AddReg       = $($mjdRegSections -join ',')' in [Gpu_Device.NT] and both registration sections (driver\rk3588gpu.inf, not rewritten)"
  }
  Say "=== inf ($($v.Name)): $driverVerLine"
  Invoke-InfVerifCheck (Join-Path $dir (Split-Path -Leaf $infPaths[$v.Name])) "infverif-$($v.Name).txt"
}

# ---- 3h. 采集驱动打包：hdmirx\（sys + 盖章 INF），infverif 与 GPU 两份 INF 同口径 --------------------------------------------
# 采集驱动不带固件、不带 UMD：hdmirx\ 里只有 sys、INF、cat（rk3588hdmirx.inf 装进 %13% 驱动库）。
$hdmirxDir = Join-Path $out 'hdmirx'
$hdmirxIvStart = $ivResults.Count
if ($hdmirxReused) {
  $hdmirxMeta = Restore-AuxDriverCache 'hdmirx' $hdmirxCacheKey $hdmirxDir
  if ($hdmirxMeta) {
    $hdmirxVer = "$($hdmirxMeta.version)"
    foreach ($ivLine in @($hdmirxMeta.infverif)) { $ivResults.Add("$ivLine") }
    Say "=== hdmirx reused from aux cache (version $hdmirxVer, unchanged sources)"
  } else {
    $hdmirxReused = $null
    Fail 'hdmirx aux cache vanished mid-build; rerun with GPUWIN_NO_AUX_CACHE=1'
  }
} else {
  New-Item -ItemType Directory $hdmirxDir | Out-Null
  Copy-Item -LiteralPath $hdmirxSys $hdmirxDir
  Stamp-Inf $hdmirxInf $hdmirxDir
  Say "=== inf (hdmirx): $driverVerLine"
  Invoke-InfVerifCheck (Join-Path $hdmirxDir 'rk3588hdmirx.inf') 'infverif-hdmirx.txt'
}
$hdmirxIvLines = @()
if (-not $hdmirxReused -and $ivResults.Count -gt $hdmirxIvStart) {
  $hdmirxIvLines = @($ivResults[$hdmirxIvStart..($ivResults.Count - 1)])
}

# ---- 3i. 输入音频驱动打包：hdmirxaud\（sys + 盖章 INF），infverif 与采集驱动同口径 --------------------------------------------
# 与采集驱动一样不带固件、不带 UMD：hdmirxaud\ 里只有 sys、INF、cat（装进 %13% 驱动库）。
$hdmirxaudDir = Join-Path $out 'hdmirxaud'
$hdmirxaudIvStart = $ivResults.Count
if ($hdmirxaudReused) {
  $hdmirxaudMeta = Restore-AuxDriverCache 'hdmirxaud' $hdmirxaudCacheKey $hdmirxaudDir
  if ($hdmirxaudMeta) {
    $hdmirxaudVer = "$($hdmirxaudMeta.version)"
    foreach ($ivLine in @($hdmirxaudMeta.infverif)) { $ivResults.Add("$ivLine") }
    Say "=== hdmirxaud reused from aux cache (version $hdmirxaudVer, unchanged sources)"
  } else {
    $hdmirxaudReused = $null
    Fail 'hdmirxaud aux cache vanished mid-build; rerun with GPUWIN_NO_AUX_CACHE=1'
  }
} else {
  New-Item -ItemType Directory $hdmirxaudDir | Out-Null
  Copy-Item -LiteralPath $hdmirxaudSys $hdmirxaudDir
  Stamp-Inf $hdmirxaudInf $hdmirxaudDir
  Say "=== inf (hdmirxaud): $driverVerLine"
  Invoke-InfVerifCheck (Join-Path $hdmirxaudDir 'rk3588hdmirxaud.inf') 'infverif-hdmirxaud.txt'
}
$hdmirxaudIvLines = @()
if (-not $hdmirxaudReused -and $ivResults.Count -gt $hdmirxaudIvStart) {
  $hdmirxaudIvLines = @($ivResults[$hdmirxaudIvStart..($ivResults.Count - 1)])
}

# ---- 3j. 补丁版社区驱动打包 ------------------------------------------------------------------------------
# 每个补丁版社区驱动一项；打包（3j）、签名（4j）与 build-info.txt 的一行（7）都按这张表调用同一个函数。
# InfoNote 是 build-info.txt 那一行括号里的说明：驱动、补丁所在的分支、补丁改了什么。
$communityDrivers = @(
  @{ Name = 'pl330dma'; ArtifactDir = $Pl330Dir; DirOption = 'Pl330Dir'
     LicensePath = 'drivers\dma\pl330dma\LICENSE.txt'; BuildHint = 'build <RWD>\drivers\dma\pl330dma\pl330.vcxproj, self-test 6'
     InfoNote = 'PL330 DMA driver, maintainer fork branch rock5t (PR branch pl330dma-request-numbers), GetHandle takes a free channel for request lines at or above the channel count' }
  @{ Name = 'rk3xi2c'; ArtifactDir = $RkI2cDir; DirOption = 'RkI2cDir'
     LicensePath = 'drivers\i2c\rk3xi2c\LICENSE.txt'; BuildHint = 'build <RWD>\drivers\i2c\rk3xi2c\rk3xi2c.vcxproj'
     InfoNote = 'I2C controller driver, maintainer fork branch rock5t (PR branch rk3xi2c-dpc), the ISR only reads and masks the interrupt status and queues a DPC, the DPC maps the transfer buffers, moves the data and completes the transfer' }
)
# 不带开关：3j 打包；-Sign：4j 签名；-InfoLine：返回 build-info.txt 的一行（哈希取包内签名后的 .sys）。
# 没给产物目录时，打包写一行 not in the package；签名与 -InfoLine 什么都不做，build-info.txt 不出这一行。
function Publish-CommunityDriver {
  param([string]$Name, [string]$ArtifactDir, [string]$DirOption, [string]$LicensePath, [string]$BuildHint, [string]$InfoNote,
        [switch]$Sign, [switch]$InfoLine)
  if (-not $ArtifactDir) {
    if (-not $Sign -and -not $InfoLine) { Say "  ${Name}: not in the package (-$DirOption not given; the board keeps its installed community $Name)" }
    return
  }
  $pkgDir = Join-Path $out $Name
  if ($InfoLine) {
    $sha = (Get-FileHash -LiteralPath (Join-Path $pkgDir "$Name.sys") -Algorithm SHA256).Hash.ToLower()
    return ('{0,-15}sha256 {1}  {0}\{0}.sys (patched community {2}; INF re-stamped with this package version and re-signed with the test certificate, LICENSE.txt kept; from -{3} {4})' -f
            $Name, $sha, $InfoNote, $DirOption, [IO.Path]::GetFullPath($ArtifactDir))
  }
  if ($Sign) {
    & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My (Join-Path $pkgDir "$Name.sys") 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail "signtool (sys $Name) failed" }
    & $inf2cat /os:Server10_arm64 "/driver:$pkgDir" 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail "inf2cat ($Name) failed" }
    & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My (Join-Path $pkgDir "$Name.cat") 2>&1 | ForEach-Object { Say "  $_" }
    if ($LASTEXITCODE) { Fail "signtool (cat $Name) failed" }
    foreach ($n in "$Name.sys", "$Name.cat") {
      $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $pkgDir $n)
      if ($null -eq $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint) { Fail "$Name\$n is not signed by $certSubject" }
      Say "  $Name\$n signed by $($sig.SignerCertificate.Subject) (local status: $($sig.Status))"
    }
    return
  }

  $sourceDir = [IO.Path]::GetFullPath($ArtifactDir)
  $sys = Join-Path $sourceDir "$Name.sys"
  $inf = Join-Path $sourceDir "$Name.inf"
  # 保留 pl330dma 的产物路径检查行为。
  $pathType = if ($Name -eq 'pl330dma') { 'Any' } else { 'Leaf' }
  $missing = @($sys, $inf | Where-Object { -not (Test-Path -LiteralPath $_ -PathType $pathType) } | Split-Path -Leaf)
  if ($missing.Count) {
    $files = if ($Name -eq 'pl330dma') { "$Name.sys / $Name.inf" } else { $missing -join ' / ' }
    Fail "-$DirOption has no ${files}: $sourceDir ($BuildHint)"
  }
  # 产物目录没有许可证时，从 build\ARM64\Release\Output\<驱动> 向上五级回到同一棵源码树。
  $license = Join-Path $sourceDir 'LICENSE.txt'
  if (-not (Test-Path -LiteralPath $license -PathType $pathType)) {
    $license = [IO.Path]::GetFullPath((Join-Path $sourceDir "..\..\..\..\..\$LicensePath"))
  }
  if (-not (Test-Path -LiteralPath $license -PathType $pathType)) { Fail "-${DirOption}: LICENSE.txt not found (looked in $sourceDir and the tree's $LicensePath)" }
  New-Item -ItemType Directory $pkgDir | Out-Null
  Copy-Item -LiteralPath $sys $pkgDir
  Copy-Item -LiteralPath $license $pkgDir
  Stamp-InfBom $inf $pkgDir
  Say "=== inf (${Name}): $driverVerLine"
  Invoke-InfVerifCheck (Join-Path $pkgDir "$Name.inf") "infverif-$Name.txt"
  Say "  ${Name}: sys + stamped INF + LICENSE.txt from $sourceDir (catalog and signature in step 4)"
}
foreach ($communityDriver in $communityDrivers) { Publish-CommunityDriver @communityDriver }

# ---- 3b. OpenCL 探针（包根 opencl\：板上三个架构各跑一次 clprobe -loader，回归的 OpenCL 轮取这里的三件） ---------------
if ($withOpenCl) {
  $openclDir = Join-Path $out 'opencl'
  New-Item -ItemType Directory $openclDir | Out-Null
  foreach ($n in $openclProbes) { Copy-Item -LiteralPath (Join-Path $openclSrc $n) $openclDir }
  Test-PeMachine (Join-Path $openclDir 'clprobe-arm64.exe') 0xAA64 'an ARM64 PE (clprobe)'
  Test-PeMachine (Join-Path $openclDir 'clprobe-x64.exe') 0x8664 'an x64 PE (clprobe)'
  Test-PeMachine (Join-Path $openclDir 'clprobe-x86.exe') 0x014C 'an x86 PE (clprobe)'
  Say '=== opencl probes -> opencl\ (3 clprobe, one per architecture)'
  Say '  opencl check: wddm\ carries RusticlOpenCL.dll (ARM64X shim) + 3 entities, no loader (the system one is used); opencl\ carries 3 clprobe'
}

# ---- 4. 签名、inf2cat（每个变体目录一遍） ---------------------------------------------------------------------------------
$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object Subject -eq $certSubject | Select-Object -First 1
if (-not $cert) { Fail "test certificate '$certSubject' not found in Cert:\CurrentUser\My" }
Say "=== sign (cert $($cert.Thumbprint))"
foreach ($v in $variants) {
  $dir = Join-Path $out $v.Name
  $sys = Join-Path $dir (Split-Path -Leaf $v.Sys)
  $cat = Join-Path $dir ((Split-Path -Leaf $infPaths[$v.Name]) -replace '\.inf$', '.cat')
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My $sys 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail "signtool (sys $($v.Name)) failed ($LASTEXITCODE)" }
  & $inf2cat /os:Server10_arm64 "/driver:$dir" 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail "inf2cat ($($v.Name)) failed ($LASTEXITCODE)" }
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My $cat 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail "signtool (cat $($v.Name)) failed ($LASTEXITCODE)" }
  foreach ($n in (Split-Path -Leaf $v.Sys), (Split-Path -Leaf $cat)) {
    $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $dir $n)
    if ($null -eq $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint) { Fail "$($v.Name)\$n is not signed by $certSubject" }
    Say "  $($v.Name)\$n signed by $($sig.SignerCertificate.Subject) (local status: $($sig.Status))"
  }
}
# ---- 4h. 采集驱动签名（hdmirx\：sys + cat，与 GPU 变体同一证书与 inf2cat 口径） -----------------------------------------------
$hdmirxCat = Join-Path $hdmirxDir 'rk3588hdmirx.cat'
if (-not $hdmirxReused) {
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My (Join-Path $hdmirxDir 'rk3588hdmirx.sys') 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail 'signtool (sys hdmirx) failed' }
  & $inf2cat /os:Server10_arm64 "/driver:$hdmirxDir" 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail 'inf2cat (hdmirx) failed' }
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My $hdmirxCat 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail 'signtool (cat hdmirx) failed' }
  foreach ($n in 'rk3588hdmirx.sys', 'rk3588hdmirx.cat') {
    $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $hdmirxDir $n)
    if ($null -eq $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint) { Fail "hdmirx\$n is not signed by $certSubject" }
    Say "  hdmirx\$n signed by $($sig.SignerCertificate.Subject) (local status: $($sig.Status))"
  }
  if ($hdmirxCacheKey -and $env:GPUWIN_NO_AUX_CACHE -ne '1') {
    Save-AuxDriverCache 'hdmirx' $hdmirxCacheKey $hdmirxDir $Version $hdmirxIvLines $hdmirxSys
  }
} else {
  Say "  hdmirx\rk3588hdmirx.{sys,cat} reused signed copy (version $hdmirxVer)"
}

# ---- 4i. 输入音频驱动签名（hdmirxaud\：sys + cat，与采集驱动同一证书与 inf2cat 口径） ----
$hdmirxaudCat = Join-Path $hdmirxaudDir 'rk3588hdmirxaud.cat'
if (-not $hdmirxaudReused) {
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My (Join-Path $hdmirxaudDir 'rk3588hdmirxaud.sys') 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail 'signtool (sys hdmirxaud) failed' }
  & $inf2cat /os:Server10_arm64 "/driver:$hdmirxaudDir" 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail 'inf2cat (hdmirxaud) failed' }
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My $hdmirxaudCat 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail 'signtool (cat hdmirxaud) failed' }
  foreach ($n in 'rk3588hdmirxaud.sys', 'rk3588hdmirxaud.cat') {
    $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $hdmirxaudDir $n)
    if ($null -eq $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint) { Fail "hdmirxaud\$n is not signed by $certSubject" }
    Say "  hdmirxaud\$n signed by $($sig.SignerCertificate.Subject) (local status: $($sig.Status))"
  }
  if ($hdmirxaudCacheKey -and $env:GPUWIN_NO_AUX_CACHE -ne '1') {
    Save-AuxDriverCache 'hdmirxaud' $hdmirxaudCacheKey $hdmirxaudDir $Version $hdmirxaudIvLines $hdmirxaudSys
  }
} else {
  Say "  hdmirxaud\rk3588hdmirxaud.{sys,cat} reused signed copy (version $hdmirxaudVer)"
}

# ---- 4j. 补丁版社区驱动签名 ------------------------------------------------------------------------------
foreach ($communityDriver in $communityDrivers) { Publish-CommunityDriver @communityDriver -Sign }

Export-Certificate -Cert $cert -FilePath (Join-Path $out 'rock5t-driver-test.cer') | Out-Null

# ---- 5. SSDT（B2：tools\build-ssdt.ps1） --------------------------------------------------------------------------------
$ssdtResult = 'skipped (-SkipSsdt)'
if (-not $SkipSsdt) {
  $ssdtScript = Join-Path $root 'tools\build-ssdt.ps1'
  $asl = Join-Path $root 'acpi\gpu0-ssdt.asl'
  if (-not (Test-Path -LiteralPath $ssdtScript) -or -not (Test-Path -LiteralPath $asl)) {
    $ssdtResult = 'skipped: tools\build-ssdt.ps1 or acpi\gpu0-ssdt.asl missing'
    Say "WARNING: $ssdtResult"
  } else {
    Say '=== ssdt (tools\build-ssdt.ps1)'
    $ssdtOut = Join-Path $root 'driver\build\ssdt'
    # 表只由这几项决定：源文件、编译与核对脚本、iasl 所在的 WSL 发行版。源文件没有 Include 其它文件（脚本把它单独
    # 复制到临时目录再编，有 Include 时也编不过）。三项与上次成功时 inputs.txt 记下的相同、两份表都在时不调脚本：
    # 调一次要在 WSL 里编、反汇编并回编两份表，而 build-ssdt.ps1 开头先删掉上次的产物。按内容的哈希比较，
    # 只改时间戳不算变化。iasl 本身的版本不在输入里：脚本每次都把它写进 build-ssdt.log，版本不是 20230628 时警告。
    $ssdtDistro = 'Ubuntu-24.04'
    $ssdtInputsFile = Join-Path $ssdtOut 'inputs.txt'
    $ssdtInputs = @(
      'source ' + (Get-FileHash -LiteralPath $asl -Algorithm SHA256).Hash.ToLower() + '  acpi\gpu0-ssdt.asl',
      'script ' + (Get-FileHash -LiteralPath $ssdtScript -Algorithm SHA256).Hash.ToLower() + '  tools\build-ssdt.ps1',
      "distro $ssdtDistro"
    )
    # inputs.txt 另记两份表在生成时的 SHA256，复用前按现有文件重算一次：表被改写或换成别的文件时（例如手工复制、
    # 另一次失败的生成留下半份）不复用。
    # 返回两行（每份表一行）；缺任一份时返回空数组。
    function Get-SsdtTableLines {
      $paths = @('ACPITABL.DAT', 'ACPITABL-audio.DAT' | ForEach-Object { Join-Path $ssdtOut $_ })
      if (@($paths | Where-Object { -not (Test-Path -LiteralPath $_) }).Count) { return @() }
      foreach ($p in $paths) { 'table ' + (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower() + '  ' + (Split-Path -Leaf $p) }
    }
    $ssdtTables = @(Get-SsdtTableLines)
    $ssdtReuse = (-not $Clean) -and (Test-Path -LiteralPath $ssdtInputsFile) -and ($ssdtTables.Count -eq 2) -and
      ((@(Get-Content -LiteralPath $ssdtInputsFile) -join "`n") -ceq (($ssdtInputs + $ssdtTables) -join "`n"))
    if ($ssdtReuse) {
      $s = @("build-ssdt.ps1 not run: inputs and tables unchanged since the last successful run ($ssdtInputsFile)") + $ssdtInputs + $ssdtTables
      [IO.File]::WriteAllLines((Join-Path $logDir 'build-ssdt.txt'), [string[]]$s, $utf8)
      $s | ForEach-Object { Say "  $_" }
    } else {
      # 先删掉旧的 inputs.txt：脚本中途失败时产物不全，下一次必须重新生成。
      if (Test-Path -LiteralPath $ssdtInputsFile) { Remove-Item -LiteralPath $ssdtInputsFile -Force }
      $s = & pwsh -NoProfile -File $ssdtScript -Source $asl -OutDir $ssdtOut -Distro $ssdtDistro 2>&1 | ForEach-Object { "$_" }
      $ssdtExit = $LASTEXITCODE
      [IO.File]::WriteAllLines((Join-Path $logDir 'build-ssdt.txt'), [string[]]$s, $utf8)
      $s | Select-Object -Last 3 | ForEach-Object { Say "  $_" }
      if ($ssdtExit -ne 0) { Fail "build-ssdt.ps1 failed (exit $ssdtExit), see $logDir\build-ssdt.txt (or rerun with -SkipSsdt)" }
      $ssdtTables = @(Get-SsdtTableLines)
      if ($ssdtTables.Count -ne 2) { Fail "build-ssdt.ps1 exit 0 but ACPITABL.DAT or ACPITABL-audio.DAT is missing in $ssdtOut" }
      [IO.File]::WriteAllLines($ssdtInputsFile, [string[]]($ssdtInputs + $ssdtTables), $utf8)
    }
    # 包根的 ACPITABL.DAT 缺省包含两个 HDMI 音频节点；另一张表供 -NoAudioNodes 回退。
    Copy-Item -LiteralPath (Join-Path $ssdtOut 'ACPITABL-audio.DAT') (Join-Path $out 'ACPITABL.DAT')
    Copy-Item -LiteralPath (Join-Path $ssdtOut 'ACPITABL.DAT') (Join-Path $out 'ACPITABL-no-audio.DAT')
    Copy-Item -LiteralPath $asl $out
    # -Release 不放 build-ssdt.log（含本机 Windows 与 WSL 绝对路径，非安装或运行所需）。
    $ssdtExtras = @(if ($Release) { 'gpu0-ssdt.dsl' } else { 'gpu0-ssdt.dsl', 'build-ssdt.log' })
    foreach ($n in $ssdtExtras) {
      $p = Join-Path $ssdtOut $n
      if (Test-Path -LiteralPath $p) { Copy-Item -LiteralPath $p $out }
    }
    $ssdtResult = $(if ($ssdtReuse) { 'ok (inputs unchanged, reused): ' } else { 'ok: ' }) + 'ACPITABL.DAT (audio nodes) ' + (Get-FileHash -LiteralPath (Join-Path $out 'ACPITABL.DAT')).Hash.ToLower() +
      '; ACPITABL-no-audio.DAT ' + (Get-FileHash -LiteralPath (Join-Path $out 'ACPITABL-no-audio.DAT')).Hash.ToLower()
  }
}

# ---- 6. 板上脚本与工具（run-stage0.ps1、run-stage2-t4a.ps1 + kmtprobe-arm64.exe 等进包） ----
# 拷 kmtprobe 之前直接重编（双架构），失败即停；不再只看 out\kmtprobe\ 里有没有 exe（可能是旧 ABI 的残留）
Say '=== kmtprobe (tools\build-kmtprobe.ps1, arm64 + x64)'
$kbArgs = @(); if ($Clean) { $kbArgs += '-Force' }
$kb = & pwsh -NoProfile -File (Join-Path $root 'tools\build-kmtprobe.ps1') @kbArgs 2>&1 | ForEach-Object { "$_" }
$kbExit = $LASTEXITCODE
[IO.File]::WriteAllLines((Join-Path $logDir 'build-kmtprobe.txt'), [string[]]$kb, $utf8)
$kb | ForEach-Object { Say "  $_" }
if ($kbExit -ne 0) { Fail "build-kmtprobe.ps1 failed (exit $kbExit), see $logDir\build-kmtprobe.txt" }
$kmtprobeHashes = foreach ($a in 'arm64', 'x64') {
  $p = Join-Path $root "out\kmtprobe\kmtprobe-$a.exe"
  if (-not (Test-Path -LiteralPath $p)) { Fail "build-kmtprobe.ps1 exit 0 but $p not found" }
  '{0} sha256 {1}' -f "kmtprobe-$a.exe", (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower()
}
$scripts = @()
$missing = @()
# hrxdiag.ps1 是 HDMI 输入采集驱动的诊断工具，hrx-check.ps1（下一条）从包根调用它读驱动的就绪结论。
foreach ($n in 'install-gpu.ps1', 'uninstall-gpu.ps1', 'gpudiag.ps1', 'hrxdiag.ps1', 'run-stage0.ps1', 'run-stage2-t4a.ps1', 'run-stage2-t4b.ps1', 'run-stage2-t4b-mem.ps1', 'recover.sh', 'recover-disable-mcdm.sh',
             'install-resident.ps1', 'resident-recover.ps1') {   # 常驻配置入口与恢复脚本
  $p = Join-Path $root "tools\$n"
  if (Test-Path -LiteralPath $p) { Copy-Item -LiteralPath $p $out; $scripts += $n } else { $missing += $n }
}
# tools\board\ 下的板脚本也进包根。display-path.ps1 已归档，不进包。
# 画屏脚本从 idd\ 移到 tools\board\，改从这里进包。
# 源目录与上一条不同（不是 tools\<名字>），进包后的文件名仍是原名，与上一条共用 $scripts / $missing。
# advcolor.ps1 读写高级颜色（HDR / WCG）状态，开发板脚本从包根取用；它不依赖其它文件。
# screen-grab.ps1 是 d12-apps.ps1 缺省的截屏脚本（不给 -GrabScript 时取 <脚本目录>\screen-grab.ps1），与它一起进包根。
# hrx-check.ps1 是 HDMI 输入的开发板判据脚本，从包根取 hrxdiag.ps1、hrx-capture.html（Edge 测试页）与 wasrec-arm64.exe。
# capture-check.ps1 是截屏与录屏的开发板判据脚本（该模块的截屏切片从包根调用它），缺省按自身所在目录取
# d3d11probe.exe、capprobe.exe 与 probe-x64\capprobe.exe，按 lib\kernel-faults.ps1 判内核日志，这几样都在包根。
# hiber-diag.ps1 是休眠诊断脚本（只读），休眠模块的切片从包根调用它；它不依赖其它文件。
# display-route.ps1 读出两个 HDMI 目标各接哪台显示器与对应的源、口、窗口和寄存器地址（只读），显示模块的切片从包根
# 调用它认接法；它以子进程运行包根的 advcolor.ps1、display-mode.ps1 与 gpudiag.ps1。
# startfail.ps1 是启动失败注入的板上脚本，启停模块的 broken-recover 切片从包根调用它（-Smoke 给包根的 kmtsmoke）。
# compat-pack.ps1 判读兼容包 Microsoft.D3DMappingLayers 的三项，gl-vk-on12 与 opencl-on12 两片的切片从包根运行它；
# 它按 -ProbeDir 取 clprobe.exe、按 <ProbeDir>\vulkan\ 取 vkmini.exe 与 wgltri.exe，这几样都在包里（opencl\ 与 vulkan\）。
# d9-apps.ps1 是 D3D9 实际程序的板上运行器，D9-DEV-CREAT:trackmania 切片从包根调用它；它与
# d11/d12-apps.ps1 共用包根的 lib\kernel-faults.ps1 与 lib\kernel-log-segment.ps1（下面按那两个库拷）。
# audio-listen.ps1 是 HDMI 音频听测的板上脚本，DSP-AUD-PKT:listen 切片从包根调用它选两个时序并放 1 kHz 测试音；
# 它按自身所在目录取 display-topo.ps1 与 display-mode.ps1（都在包根），播放走 Windows PowerShell 的 SoundPlayer。
foreach ($n in 'display-topo.ps1', 'display-mode.ps1', 'monitor-power.ps1', 'paint-screen.ps1', 'hot-update-check.ps1', 'vid-regress.ps1', 'd12-regress.ps1', 'd12-regress-groups.psd1', 'd12-regress-files.psd1', 'd12-apps.ps1', 'd9-apps.ps1', 'screen-grab.ps1', 'advcolor.ps1',
             'hrx-check.ps1', 'hrx-capture.html', 'capture-check.ps1', 'hiber-diag.ps1', 'display-route.ps1', 'startfail.ps1', 'compat-pack.ps1', 'audio-listen.ps1') {
  $p = Join-Path $root "tools\board\$n"
  if (Test-Path -LiteralPath $p) { Copy-Item -LiteralPath $p $out; $scripts += $n } else { $missing += "$n (tools\board\)" }
}
# wasrec-arm64.exe（WASAPI 录音工具，tools\board\build-wasrec.ps1 编出）供 hrx-check.ps1 -Mode audio 录 HDMI 输入的音频端点。
# 在 out\wasrec\ 时拷进包根，不在时出包停；若旧产物早于 tools\board\wasrec.c 或 build-wasrec.ps1，先自动重编再进包，避免静默沿用过期二进制。
$wasrec = Join-Path $root 'out\wasrec\wasrec-arm64.exe'
$wasrecSrc = Join-Path $root 'tools\board\wasrec.c'
$wasrecBuild = Join-Path $root 'tools\board\build-wasrec.ps1'
if (Test-Path -LiteralPath $wasrec) {
  $wasrecTime = (Get-Item -LiteralPath $wasrec).LastWriteTimeUtc
  $wasrecStale = ((Test-Path -LiteralPath $wasrecSrc) -and (Get-Item -LiteralPath $wasrecSrc).LastWriteTimeUtc -gt $wasrecTime) -or
    ((Test-Path -LiteralPath $wasrecBuild) -and (Get-Item -LiteralPath $wasrecBuild).LastWriteTimeUtc -gt $wasrecTime)
  if ($wasrecStale) {
    Write-Host 'wasrec-arm64.exe is older than tools\board\wasrec.c / build-wasrec.ps1; rebuilding...'
    & $wasrecBuild -Arch arm64
    if ($LASTEXITCODE -ne 0) { Fail "tools\board\build-wasrec.ps1 -Arch arm64 failed (exit $LASTEXITCODE)" }
  }
  Copy-Item -LiteralPath $wasrec $out; $scripts += 'wasrec-arm64.exe'
} else { $missing += 'wasrec-arm64.exe (out\wasrec\, tools\board\build-wasrec.ps1)' }
# d12-apps.ps1 运行时按 <脚本目录>\lib\kernel-faults.ps1 载入内核日志的页错误与超时恢复判法（tools\lib\ 下的公共库），
# 拷成 <包根>\lib\kernel-faults.ps1；从包根复制 capture-check.ps1 等板上脚本时一并复制这个 lib\。
$kfSrc = Join-Path $root 'tools\lib\kernel-faults.ps1'
if (Test-Path -LiteralPath $kfSrc) {
  New-Item -ItemType Directory -Force (Join-Path $out 'lib') | Out-Null
  Copy-Item -LiteralPath $kfSrc (Join-Path $out 'lib\kernel-faults.ps1')
  $scripts += 'lib\kernel-faults.ps1'
} else { $missing += 'lib\kernel-faults.ps1 (tools\lib\)' }
# 同一目录的 kernel-log-segment.ps1（日志轮转记号与分段的纯函数）：d9/d11/d12-apps.ps1 的 run 一支按
# <脚本目录>\lib\kernel-log-segment.ps1 载入它，缺了在做任何准备之前就停，与缺 kernel-faults.ps1 同一失败形态。
$klSrc = Join-Path $root 'tools\lib\kernel-log-segment.ps1'
if (Test-Path -LiteralPath $klSrc) {
  New-Item -ItemType Directory -Force (Join-Path $out 'lib') | Out-Null
  Copy-Item -LiteralPath $klSrc (Join-Path $out 'lib\kernel-log-segment.ps1')
  $scripts += 'lib\kernel-log-segment.ps1'
} else { $missing += 'lib\kernel-log-segment.ps1 (tools\lib\)' }
# 板上工具内嵌 C# 预编译程序集（AnyCPU IL，带内容版本号），随包放 <包根>\lib\<tool>.native.dll，板上免去每次 Add-Type 编译；
# 找不到或版本不符时各脚本退回内联 Add-Type 并在 stderr 写 ENV 行。
$btOut = Join-Path $root 'out\board-tools'
$btArgs = @('-OutDir', $btOut)
if ($Clean) { $btArgs += '-Force' }
$btLines = @(& pwsh -NoProfile -File (Join-Path $root 'tools\build-board-tools.ps1') @btArgs 2>&1 | ForEach-Object { "$_" })
$btExit = $LASTEXITCODE
[IO.File]::WriteAllLines((Join-Path $logDir 'build-board-tools.txt'), [string[]]$btLines, $utf8)
$btLines | ForEach-Object { Say "  $_" }
if ($btExit -ne 0) { Fail "build-board-tools.ps1 failed (exit $btExit), see $logDir\build-board-tools.txt" }
New-Item -ItemType Directory -Force (Join-Path $out 'lib') | Out-Null
foreach ($n in 'gpudiag.native.dll', 'display-mode.native.dll', 'display-topo.native.dll', 'advcolor.native.dll', 'hrxdiag.native.dll', 'usbcdiag.native.dll') {
  $p = Join-Path $btOut $n
  if (Test-Path -LiteralPath $p -PathType Leaf) { Copy-Item -LiteralPath $p (Join-Path $out "lib\$n"); $scripts += "lib\$n" } else { $missing += "lib\$n (out\board-tools\)" }
}
# 应用运行器 d12-apps.ps1 的 prepare 要读包根的 d12-godot\（Godot 静态场景），整个目录按原目录名拷。
# $out 下已有同名目录时先删再拷：只覆盖同名文件会留下上一次包里的旧文件。
$godotSrc = Join-Path $root 'tools\board\d12-godot'
$godotDst = Join-Path $out 'd12-godot'
$godotFiles = 'project.godot', 'main.tscn', 'main.gd'
if (Test-Path -LiteralPath $godotSrc) {
  if (Test-Path -LiteralPath $godotDst) { Remove-Item -LiteralPath $godotDst -Recurse -Force }
  Copy-Item -LiteralPath $godotSrc $godotDst -Recurse
  foreach ($n in $godotFiles) {
    if (Test-Path -LiteralPath (Join-Path $godotDst $n)) { $scripts += "d12-godot\$n" } else { $missing += "d12-godot\$n (tools\board\d12-godot\)" }
  }
} else {
  foreach ($n in $godotFiles) { $missing += "d12-godot\$n (tools\board\d12-godot\)" }
}
# 两个光追样例随包进 <包根>\d12-samples\：切片 D12-TEST-APPS:dxr 的 prepare 从这里取（-PkgDir），开发板上另放的
# 产物目录不随出包更新。拷法与核对见 tools\d12apps\pack-d12-samples.ps1；样例产物不在时出包停。
$d12s = @(& pwsh -NoProfile -File (Join-Path $root 'tools\d12apps\pack-d12-samples.ps1') -Out (Join-Path $out 'd12-samples') 2>&1 | ForEach-Object { "$_" })
$d12sExit = $LASTEXITCODE
[IO.File]::WriteAllLines((Join-Path $logDir 'pack-d12-samples.txt'), [string[]]$d12s, $utf8)
$d12s | ForEach-Object { Say "  $_" }
if ($d12sExit -eq 0) { $scripts += 'd12-samples\' } else { $missing += "d12-samples\ ($(@($d12s) | Select-Object -Last 1))" }
# Linux 来宾的安装脚本与计算程序进包根。驱动包是板上唯一的文件来源，安装脚本必须随包上板；
# 计算程序供板上核对来宾里的 Vulkan，不再从构建机另拷。两者都不进 wddm\、不进 INF，只是包根文件。
# 源目录与前面不同（tools\wsl\ 与 out\linux-aarch64\tests\），进包后文件名仍是原名。
$panvkInstall = Join-Path $root 'tools\wsl\install-panvk-linux.ps1'
if (Test-Path -LiteralPath $panvkInstall) { Copy-Item -LiteralPath $panvkInstall $out; $scripts += 'install-panvk-linux.ps1' } else { $missing += 'install-panvk-linux.ps1 (tools\wsl\)' }
$vkcompute = Join-Path $root 'out\linux-aarch64\tests\vkcompute-linux'
if (-not $withLinux) { }   # dev 档不带 linux 部分：来宾的计算程序同样不进包，不记 missing
elseif (Test-Path -LiteralPath $vkcompute) { Copy-Item -LiteralPath $vkcompute $out; $scripts += 'vkcompute-linux' } else { $missing += 'vkcompute-linux (out\linux-aarch64\tests\)' }
$kmtprobe = Join-Path $root 'out\kmtprobe\kmtprobe-arm64.exe'
if (Test-Path -LiteralPath $kmtprobe) { Copy-Item -LiteralPath $kmtprobe $out; $scripts += 'kmtprobe-arm64.exe' } else { $missing += 'kmtprobe-arm64.exe (out\kmtprobe\)' }

# kmtsmoke（提交链冒烟 + -Submits/-Contexts 压力）同款进包——先重编（双架构，失败即停），arm64 放包根、进 SHA256SUMS
Say '=== kmtsmoke (tools\build-kmtsmoke.ps1, arm64 + x64)'
$ksArgs = @(); if ($Clean) { $ksArgs += '-Force' }
$ks = & pwsh -NoProfile -File (Join-Path $root 'tools\build-kmtsmoke.ps1') @ksArgs 2>&1 | ForEach-Object { "$_" }
$ksExit = $LASTEXITCODE
[IO.File]::WriteAllLines((Join-Path $logDir 'build-kmtsmoke.txt'), [string[]]$ks, $utf8)
$ks | ForEach-Object { Say "  $_" }
if ($ksExit -ne 0) { Fail "build-kmtsmoke.ps1 failed (exit $ksExit), see $logDir\build-kmtsmoke.txt" }
$kmtsmokeHashes = foreach ($a in 'arm64', 'x64') {
  $p = Join-Path $root "out\kmtsmoke\kmtsmoke-$a.exe"
  if (-not (Test-Path -LiteralPath $p)) { Fail "build-kmtsmoke.ps1 exit 0 but $p not found" }
  '{0} sha256 {1}' -f "kmtsmoke-$a.exe", (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower()
}
$kmtsmoke = Join-Path $root 'out\kmtsmoke\kmtsmoke-arm64.exe'
if (Test-Path -LiteralPath $kmtsmoke) { Copy-Item -LiteralPath $kmtsmoke $out; $scripts += 'kmtsmoke-arm64.exe' } else { $missing += 'kmtsmoke-arm64.exe (out\kmtsmoke\)' }

# 板上只读核对 UMD 的工具进包根 umdfwd\（不进 wddm\：INF 不装它们）。fwdcheck-<arch>.exe 照运行时的标志装
# 注册名、逐名解析（arm64 版核原生视图，x64 版在仿真里核 EC 视图）；shimcheck-<arch>.exe用标志 0 装
# 注册名、调一个导出，核对同目录实体已被垫片装进进程；peview.ps1 静态列两个视图的导出；
# umd-mods.ps1 列哪些进程装了哪几件 UMD。
$umdTools = Join-Path $out 'umdfwd'
New-Item -ItemType Directory $umdTools | Out-Null
foreach ($n in 'fwdcheck-arm64.exe', 'fwdcheck-x64.exe', 'shimcheck-arm64.exe', 'shimcheck-x64.exe') { Copy-Item -LiteralPath (Join-Path $fwdWork $n) $umdTools }
foreach ($n in 'peview.ps1', 'umd-mods.ps1') { Copy-Item -LiteralPath (Join-Path $root "umdfwd\$n") $umdTools }   # umd-mods：哪些进程装了哪几件 UMD
$scripts += 'umdfwd\fwdcheck-arm64.exe', 'umdfwd\fwdcheck-x64.exe', 'umdfwd\shimcheck-arm64.exe', 'umdfwd\shimcheck-x64.exe', 'umdfwd\peview.ps1', 'umdfwd\umd-mods.ps1'

# x86 版 d3d11probe（板上 WoW64 下验 32 位进程经 UserModeDriverNameWow 装 x86 UMD）——同 kmtprobe 先现编（失败即停），
# 放包根 probe-x86\d3d11probe.exe（名字不改：UMD 内置放行只认 d3d11probe.exe）+ 它的 build-info
$probeX86 = Join-Path $root 'mesa\tests\out\x86\d3d11probe.exe'
$probeX86Info = Join-Path $root 'mesa\tests\out\x86\build-info.txt'
$probeX86Fresh = $false
if (-not $Clean -and (Test-Path -LiteralPath $probeX86 -PathType Leaf) -and (Test-Path -LiteralPath $probeX86Info -PathType Leaf)) {
  $outTick = [IO.File]::GetLastWriteTimeUtc($probeX86)
  $inDirs = @((Join-Path $root 'mesa\tests\d3d11probe'), (Join-Path $root 'mesa\tests\common'))
  $latest = [DateTime]::MinValue
  foreach ($id in $inDirs) {
    if (Test-Path -LiteralPath $id) {
      foreach ($fi in @(Get-ChildItem -LiteralPath $id -File -Recurse -ErrorAction SilentlyContinue)) {
        if ($fi.LastWriteTimeUtc -gt $latest) { $latest = $fi.LastWriteTimeUtc }
      }
    }
  }
  foreach ($hf in @(Get-ChildItem -LiteralPath (Join-Path $root 'driver') -Filter 'rk3588gpu_*.h' -File -ErrorAction SilentlyContinue)) {
    if ($hf.LastWriteTimeUtc -gt $latest) { $latest = $hf.LastWriteTimeUtc }
  }
  if ($latest -gt [DateTime]::MinValue -and $outTick -ge $latest) { $probeX86Fresh = $true }
}
if ($probeX86Fresh) {
  Say '=== d3d11probe x86 (up to date, skipped build-x86.ps1) -> probe-x86\'
  [IO.File]::WriteAllLines((Join-Path $logDir 'build-probe-x86.txt'), @("up to date: $probeX86"), $utf8)
} else {
  Say '=== d3d11probe x86 (mesa\tests\d3d11probe\build-x86.ps1) -> probe-x86\'
  $pb = & pwsh -NoProfile -File (Join-Path $root 'mesa\tests\d3d11probe\build-x86.ps1') 2>&1 | ForEach-Object { "$_" }
  $pbExit = $LASTEXITCODE
  [IO.File]::WriteAllLines((Join-Path $logDir 'build-probe-x86.txt'), [string[]]$pb, $utf8)
  $pb | ForEach-Object { Say "  $_" }
  if ($pbExit -ne 0) { Fail "mesa\tests\d3d11probe\build-x86.ps1 failed (exit $pbExit), see $logDir\build-probe-x86.txt" }
  if (-not (Test-Path -LiteralPath $probeX86)) { Fail "build-x86.ps1 exit 0 but $probeX86 not found" }
}
Test-PeMachine $probeX86 0x014C 'an x86 PE (d3d11probe)'
$probeDir = Join-Path $out 'probe-x86'
New-Item -ItemType Directory $probeDir | Out-Null
Copy-Item -LiteralPath $probeX86 $probeDir
# -Release 不放 probe-x86\d3d11probe-build-info.txt（含本机 WDK 与源码绝对路径，非安装或运行所需）。
if (-not $Release) {
  Copy-Item -LiteralPath (Join-Path $root 'mesa\tests\out\x86\build-info.txt') (Join-Path $probeDir 'd3d11probe-build-info.txt')
}
$probeX86Sha = (Get-FileHash -LiteralPath $probeX86 -Algorithm SHA256).Hash.ToLower()
# 探针的版本号取自源文件：两个架构由同一份 d3d11probe.c 编出
$d3d11Ver = ([regex]::Match((Get-Content -LiteralPath (Join-Path $root 'mesa\tests\d3d11probe\d3d11probe.c') -Raw), '#define PROBE_VERSION "([^"]+)"')).Groups[1].Value
$scripts += 'probe-x86\d3d11probe.exe'

# ARM64 版 d3d11probe 进包根：板上切片与判据文件按驱动目录取 {probe}\d3d11probe.exe（DSP-MPO-FLIP 的功能等级一步、
# fix-kmod 的 offer 段、capture-check.ps1 与 d11-opt-regress.ps1 的 ARM64 探针都从包根取它），驱动目录里装的正是
# 包根这一份。由 mesa\tests\build-tests.ps1 -Arch arm64 出；缺了出包停（x86 版由上面现编，同样缺了即停）。
$d3d11Hashes = @()
$d3d11Arm = Join-Path $root 'mesa\tests\out\arm64\d3d11probe.exe'
if (-not (Test-Path -LiteralPath $d3d11Arm)) { $missing += 'd3d11probe.exe (mesa\tests\out\arm64\)' }
else {
  Test-PeMachine $d3d11Arm 0xAA64 'an ARM64 PE (D11 d3d11probe)'
  Copy-Item -LiteralPath $d3d11Arm (Join-Path $out 'd3d11probe.exe')
  $scripts += 'd3d11probe.exe'
  $d3d11Hashes += 'd3d11probe.exe sha256 {0}' -f (Get-FileHash -LiteralPath $d3d11Arm -Algorithm SHA256).Hash.ToLower()
  Say '  d3d11probe: d3d11probe.exe (ARM64, package root)'
}

# 截屏探针 capprobe 两架构进包：ARM64 版放包根 capprobe.exe，x64 版放 probe-x64\capprobe.exe，与包根的 capture-check.ps1
# 按 -ProbeDir 缺省（脚本所在目录）的布局对上（-Arch arm64 | x64）。两份都由 mesa\tests\build-tests.ps1 出；缺了出包停。
$capArch = @(
  @{ Arch = 'arm64'; Dir = '';          Machine = 0xAA64; What = 'ARM64' },
  @{ Arch = 'x64';   Dir = 'probe-x64'; Machine = 0x8664; What = 'x64' }
)
$capHashes = @()
foreach ($a in $capArch) {
  $src = Join-Path $root "mesa\tests\out\$($a.Arch)\capprobe.exe"
  $rel = if ($a.Dir) { "$($a.Dir)\capprobe.exe" } else { 'capprobe.exe' }
  if (-not (Test-Path -LiteralPath $src)) { $missing += "$rel (mesa\tests\out\$($a.Arch)\)"; continue }
  Test-PeMachine $src $a.Machine "an $($a.What) PE (capprobe)"
  $dst = if ($a.Dir) { Join-Path $out $a.Dir } else { $out }
  New-Item -ItemType Directory -Force $dst | Out-Null
  Copy-Item -LiteralPath $src (Join-Path $dst 'capprobe.exe')
  $scripts += $rel
  $capHashes += '{0} sha256 {1}' -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower()
}
if ($capHashes.Count) { Say ('  capprobe: ' + (($capHashes | ForEach-Object { ($_ -split ' ')[0] }) -join ', ')) }

# D3D11 回归：功能等级 11 探针三架构进包。ARM64 版放包根 fl11probe.exe（回归的功能等级一步用它），
# x64 / x86 版放 probe-x64\ / probe-x86\（上板手工各跑一次）。三份都由 mesa\tests\build-tests.ps1 出；
# 缺了出包停。
$fl11Arch = @(
  @{ Arch = 'arm64'; Dir = '';         Machine = 0xAA64; What = 'ARM64' },
  @{ Arch = 'x64';   Dir = 'probe-x64'; Machine = 0x8664; What = 'x64' },
  @{ Arch = 'x86';   Dir = 'probe-x86'; Machine = 0x014C; What = 'x86' }
)
$fl11Hashes = @()
foreach ($a in $fl11Arch) {
  $src = Join-Path $root "mesa\tests\out\$($a.Arch)\fl11probe.exe"
  $rel = if ($a.Dir) { "$($a.Dir)\fl11probe.exe" } else { 'fl11probe.exe' }
  if (-not (Test-Path -LiteralPath $src)) { $missing += "$rel (mesa\tests\out\$($a.Arch)\)"; continue }
  Test-PeMachine $src $a.Machine "an $($a.What) PE (D11 fl11probe)"
  $dst = if ($a.Dir) { Join-Path $out $a.Dir } else { $out }
  New-Item -ItemType Directory -Force $dst | Out-Null
  Copy-Item -LiteralPath $src (Join-Path $dst 'fl11probe.exe')
  $scripts += $rel
  $fl11Hashes += '{0} sha256 {1}' -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower()
}
if ($fl11Hashes.Count) { Say ('  fl11probe: ' + (($fl11Hashes | ForEach-Object { ($_ -split ' ')[0] }) -join ', ')) }

# D9：D3D9 探针三架构进包。ARM64 版放包根 d3d9probe.exe（回归 V16～V18 用它），x64 / x86 版放
# probe-x64\ / probe-x86\（上板手工各跑一次）。三份都由 mesa\tests\build-tests.ps1 出；缺了出包停。
$d9Arch = @(
  @{ Arch = 'arm64'; Dir = '';         Machine = 0xAA64; What = 'ARM64' },
  @{ Arch = 'x64';   Dir = 'probe-x64'; Machine = 0x8664; What = 'x64' },
  @{ Arch = 'x86';   Dir = 'probe-x86'; Machine = 0x014C; What = 'x86' }
)
$d9Hashes = @()
foreach ($a in $d9Arch) {
  $src = Join-Path $root "mesa\tests\out\$($a.Arch)\d3d9probe.exe"
  $rel = if ($a.Dir) { "$($a.Dir)\d3d9probe.exe" } else { 'd3d9probe.exe' }
  if (-not (Test-Path -LiteralPath $src)) { $missing += "$rel (mesa\tests\out\$($a.Arch)\)"; continue }
  Test-PeMachine $src $a.Machine "an $($a.What) PE (D9 d3d9probe)"
  $dst = if ($a.Dir) { Join-Path $out $a.Dir } else { $out }
  New-Item -ItemType Directory -Force $dst | Out-Null
  Copy-Item -LiteralPath $src (Join-Path $dst 'd3d9probe.exe')
  $scripts += $rel
  $d9Hashes += '{0} sha256 {1}' -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower()
}
if ($d9Hashes.Count) { Say ('  d3d9probe: ' + (($d9Hashes | ForEach-Object { ($_ -split ' ')[0] }) -join ', ')) }

# 视频探针进包，供包根的 vid-regress.ps1（硬件视频的回归）使用：vdecprobe 三架构（ARM64 放包根，x64 / x86 放
# probe-x64\ / probe-x86\，与 fl11probe、d3d9probe 同一处），vencprobe 只要 ARM64（放包根）。文件名与
# vid-regress.ps1 查找的相对路径一致。都由 mesa\tests\build-tests.ps1 出；缺了出包停。
$vidProbes = @(
  @{ Name = 'vdecprobe.exe'; Arch = 'arm64'; Dir = '';          Machine = 0xAA64; What = 'ARM64' },
  @{ Name = 'vdecprobe.exe'; Arch = 'x64';   Dir = 'probe-x64'; Machine = 0x8664; What = 'x64' },
  @{ Name = 'vdecprobe.exe'; Arch = 'x86';   Dir = 'probe-x86'; Machine = 0x014C; What = 'x86' },
  @{ Name = 'vencprobe.exe'; Arch = 'arm64'; Dir = '';          Machine = 0xAA64; What = 'ARM64' }
)
$vdecHashes = @()
$vencHashes = @()
foreach ($a in $vidProbes) {
  $src = Join-Path $root "mesa\tests\out\$($a.Arch)\$($a.Name)"
  $rel = if ($a.Dir) { "$($a.Dir)\$($a.Name)" } else { $a.Name }
  if (-not (Test-Path -LiteralPath $src)) { $missing += "$rel (mesa\tests\out\$($a.Arch)\)"; continue }
  Test-PeMachine $src $a.Machine "an $($a.What) PE (video probe $($a.Name))"
  $dst = if ($a.Dir) { Join-Path $out $a.Dir } else { $out }
  New-Item -ItemType Directory -Force $dst | Out-Null
  Copy-Item -LiteralPath $src (Join-Path $dst $a.Name)
  $scripts += $rel
  $h = '{0} sha256 {1}' -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower()
  if ($a.Name -eq 'vdecprobe.exe') { $vdecHashes += $h } else { $vencHashes += $h }
}
if ($vdecHashes.Count -or $vencHashes.Count) { Say ('  video probes: ' + ((@($vdecHashes) + @($vencHashes) | ForEach-Object { ($_ -split ' ')[0] }) -join ', ')) }

# OPM 探针进包根，与 kmtprobe-arm64.exe 同样处理（ARM64 版；x64 版只给电脑用）。回退验证
# （docs\display\protected\fallback-check\testing.md）的前提写明包里带 opmprobe.exe，漏带会让那一节的板上步骤
# 没有探针可用，因此缺件 Fail 整次失败（与上面记进 $missing 的探针一样停，只是停得更早）。来源是 mesa\tests\build-tests.ps1 的产物，本脚本不编 mesa。
$opmprobe = Join-Path $root 'mesa\tests\out\arm64\opmprobe.exe'
if (-not (Test-Path -LiteralPath $opmprobe)) { Fail "opmprobe not found: $opmprobe (mesa\tests\build-tests.ps1 builds it)" }
Test-PeMachine $opmprobe 0xAA64 'an ARM64 PE (opmprobe)'
Copy-Item -LiteralPath $opmprobe $out
$scripts += 'opmprobe.exe'
Say ('  opmprobe: sha256 ' + (Get-FileHash -LiteralPath $opmprobe -Algorithm SHA256).Hash.ToLower())

# d3d12probe 三架构进包（ARM64 版包根、x64 / x86 版在 probe-x64\ / probe-x86\，与 fl11probe、d3d9probe、
# vdecprobe 同一处）。三份都由 mesa\tests\build-tests.ps1 出；缺了出包停（与 d3d9probe 同口径）。
$d12Arch = @(
  @{ Arch = 'arm64'; Dir = '';          Machine = 0xAA64; What = 'ARM64' },
  @{ Arch = 'x64';   Dir = 'probe-x64'; Machine = 0x8664; What = 'x64' },
  @{ Arch = 'x86';   Dir = 'probe-x86'; Machine = 0x014C; What = 'x86' }
)
$d3d12Hashes = @()
foreach ($a in $d12Arch) {
  $src = Join-Path $root "mesa\tests\out\$($a.Arch)\d3d12probe.exe"
  $rel = if ($a.Dir) { "$($a.Dir)\d3d12probe.exe" } else { 'd3d12probe.exe' }
  if (-not (Test-Path -LiteralPath $src)) { $missing += "$rel (mesa\tests\out\$($a.Arch)\)"; continue }
  Test-PeMachine $src $a.Machine "an $($a.What) PE (D12 d3d12probe)"
  $dst = if ($a.Dir) { Join-Path $out $a.Dir } else { $out }
  New-Item -ItemType Directory -Force $dst | Out-Null
  Copy-Item -LiteralPath $src (Join-Path $dst 'd3d12probe.exe')
  $scripts += $rel
  $d3d12Hashes += '{0} sha256 {1}' -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower()
}
if ($d3d12Hashes.Count) { Say ('  d3d12probe: ' + (($d3d12Hashes | ForEach-Object { ($_ -split ' ')[0] }) -join ', ')) }

# d3d12probe-agility.exe 与 Agility SDK 运行时：探针导出 D3D12SDKVersion = $agilitySdk、D3D12SDKPath = ".\D3D12\"，
# 系统的 d3d12.dll 从 exe 目录的 D3D12\ 装载 D3D12Core.dll。运行时取自本机的 nupkg（不联网），解到 tmp\ 下新建的
# 空目录，只复制 DLL，不运行包里的任何东西。nupkg 内 d3d12.h 的 D3D12_SDK_VERSION 必须等于 $agilitySdk（与
# mesa\tests\build-tests.ps1 给探针的 D12P_AGILITY 同一个数），版本不符时运行时拒绝建设备。缺 exe 出包停；
# 缺 nupkg 或版本不符同样即停：没有运行时的 agility 探针在板上必然建设备失败。
$agilitySdk = 620
# 外部源码根优先读环境变量 RK3588GPU_EXT_SRC；不设时沿用仓库相邻目录 ..\ext-src（与 NuGet 包根 $pkgs 同一写法）。
$extSrc = if ($env:RK3588GPU_EXT_SRC) { [IO.Path]::GetFullPath($env:RK3588GPU_EXT_SRC) } else { [IO.Path]::GetFullPath((Join-Path $root '..\ext-src')) }
$agilityNupkg = Join-Path $extSrc 'ms-agility-sdk\microsoft.direct3d.d3d12.1.620.2.nupkg'
$agilityArch = @{ arm64 = 'arm64'; x64 = 'x64'; x86 = 'win32' }   # nupkg 的 build\native\bin\<目录>；x86 叫 win32
if (-not (Test-Path -LiteralPath $agilityNupkg -PathType Leaf)) { Fail "Agility SDK runtime package not found: $agilityNupkg (d3d12probe-agility.exe needs D3D12\D3D12Core.dll next to it)" }
$agilityDir = Join-Path $root "tmp\agility-$stamp"
if (Test-Path -LiteralPath $agilityDir) { Fail "$agilityDir already exists (the Agility SDK package is unpacked into a new empty directory)" }
New-Item -ItemType Directory $agilityDir | Out-Null
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [IO.Compression.ZipFile]::OpenRead($agilityNupkg)
try {
  foreach ($e in $zip.Entries) {
    if ($e.FullName -match '^build/native/bin/(arm64|x64|win32)/D3D12Core\.dll$' -or $e.FullName -ceq 'build/native/include/d3d12.h' -or $e.FullName -ceq 'LICENSE.txt') {
      $t = Join-Path $agilityDir ($e.FullName -replace '/', '\')
      New-Item -ItemType Directory -Force (Split-Path $t -Parent) | Out-Null
      [IO.Compression.ZipFileExtensions]::ExtractToFile($e, $t)
    }
  }
} finally { $zip.Dispose() }
$agilityHdr = Join-Path $agilityDir 'build\native\include\d3d12.h'
$agilityHdrVer = if (Test-Path -LiteralPath $agilityHdr) { [regex]::Match([IO.File]::ReadAllText($agilityHdr), '(?m)^#define\s+D3D12_SDK_VERSION\s+\(\s*(\d+)\s*\)').Groups[1].Value } else { '' }
if ($agilityHdrVer -ne "$agilitySdk") { Fail "Agility SDK package $agilityNupkg has D3D12_SDK_VERSION '$agilityHdrVer' in build\native\include\d3d12.h, want $agilitySdk (the D12P_AGILITY value d3d12probe-agility.exe exports)" }
# nupkg 里的微软许可条款随 D3D12Core.dll 放在同一个 D3D12\ 目录（再分发须附带）；缺了即停。
$agilityLicense = Join-Path $agilityDir 'LICENSE.txt'
if (-not (Test-Path -LiteralPath $agilityLicense -PathType Leaf)) { Fail "Agility SDK package $agilityNupkg has no LICENSE.txt (it must ship beside D3D12Core.dll)" }
$agilityHashes = @()
foreach ($a in $d12Arch) {
  $src = Join-Path $root "mesa\tests\out\$($a.Arch)\d3d12probe-agility.exe"
  $rel = if ($a.Dir) { "$($a.Dir)\d3d12probe-agility.exe" } else { 'd3d12probe-agility.exe' }
  if (-not (Test-Path -LiteralPath $src)) { $missing += "$rel (mesa\tests\out\$($a.Arch)\)"; continue }
  Test-PeMachine $src $a.Machine "an $($a.What) PE (d3d12probe-agility)"
  $core = Join-Path $agilityDir "build\native\bin\$($agilityArch[$a.Arch])\D3D12Core.dll"
  if (-not (Test-Path -LiteralPath $core)) { Fail "Agility SDK package $agilityNupkg has no build\native\bin\$($agilityArch[$a.Arch])\D3D12Core.dll" }
  Test-PeMachine $core $a.Machine "an $($a.What) PE (Agility SDK D3D12Core.dll)"
  $coreVer = [Diagnostics.FileVersionInfo]::GetVersionInfo($core).FileVersion
  if ($coreVer -notlike "1.$agilitySdk.*") { Fail "Agility SDK $($a.Arch) D3D12Core.dll FileVersion is '$coreVer', want 1.$agilitySdk.* ($core)" }
  $dst = if ($a.Dir) { Join-Path $out $a.Dir } else { $out }
  New-Item -ItemType Directory -Force (Join-Path $dst 'D3D12') | Out-Null
  Copy-Item -LiteralPath $src (Join-Path $dst 'd3d12probe-agility.exe')
  Copy-Item -LiteralPath $core (Join-Path $dst 'D3D12\D3D12Core.dll')
  Copy-Item -LiteralPath $agilityLicense (Join-Path $dst 'D3D12\LICENSE.txt')
  $coreRel = if ($a.Dir) { "$($a.Dir)\D3D12\D3D12Core.dll" } else { 'D3D12\D3D12Core.dll' }
  $scripts += $rel
  $scripts += $coreRel
  $d3d12Hashes += '{0} sha256 {1}' -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower()
  $agilityHashes += '{0} {1} sha256 {2}' -f $coreRel, $coreVer, (Get-FileHash -LiteralPath $core -Algorithm SHA256).Hash.ToLower()
}
$agilityLine = "agility       microsoft.direct3d.d3d12 1.620.2 (D3D12SDKVersion $agilitySdk; nupkg sha256 $((Get-FileHash -LiteralPath $agilityNupkg -Algorithm SHA256).Hash.ToLower()), $agilityNupkg): $(if ($agilityHashes.Count) { $agilityHashes -join '; ' } else { 'no d3d12probe-agility.exe found, no D3D12Core.dll packaged' })"
Say "  d3d12probe-agility: $(@($agilityHashes | ForEach-Object { ($_ -split ' ')[0] }) -join ', ')"

# 硬件编码 MFT 的两个探针进包（仅 -WithHmft；ARM64 版在包根、x64 版在 probe-x64\、x86 版在 probe-x86\）：
# 开发板判据用 hmftprobe 列出与激活本驱动的 MFT、用 hmftenc 编码，x64 版经过垫片的 ARM64EC 视图，x86 版
# 直接从 x86 实体激活。缺探针时开发板判据无法执行，因此缺一份即停止，不记为 missing。探针由
# mesa\tests\build-tests.ps1 构建，本脚本不构建。
$hmftProbeHashes = @()
if ($WithHmft) {
  foreach ($a in @(@{ Arch = 'arm64'; Dir = ''; Machine = 0xAA64; What = 'ARM64' }, @{ Arch = 'x64'; Dir = 'probe-x64'; Machine = 0x8664; What = 'x64' }, @{ Arch = 'x86'; Dir = 'probe-x86'; Machine = 0x014C; What = 'x86' })) {
    foreach ($exe in 'hmftprobe.exe', 'hmftenc.exe') {
      $src = Join-Path $root "mesa\tests\out\$($a.Arch)\$exe"
      $rel = if ($a.Dir) { "$($a.Dir)\$exe" } else { $exe }
      if (-not (Test-Path -LiteralPath $src -PathType Leaf)) { Fail "-WithHmft: $src missing (mesa\tests\build-tests.ps1 -Arch $($a.Arch) builds it; the MFT board steps run $rel)" }
      Test-PeMachine $src $a.Machine "an $($a.What) PE (MFT probe $exe)"
      $dst = if ($a.Dir) { Join-Path $out $a.Dir } else { $out }
      New-Item -ItemType Directory -Force $dst | Out-Null
      Copy-Item -LiteralPath $src (Join-Path $dst $exe)
      $scripts += $rel
      $hmftProbeHashes += '{0} sha256 {1}' -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower()
    }
  }
  Say ('  hmft probes: ' + (($hmftProbeHashes | ForEach-Object { ($_ -split ' ')[0] }) -join ', '))
}

# 硬件 MJPEG 解码 MFT 的探针 mjpgprobe 进包（随基础包；ARM64 版在包根、x64 版在 probe-x64\、x86 版在
# probe-x86\）：开发板判据用它在三种进程里列出、激活、解码并与 WIC 比 PSNR，另跑 Source Reader 与摄像头模式。
# 缺探针时判据无法执行，因此缺一份即停止，不记为 missing。探针由 mesa\tests\build-tests.ps1 构建，本脚本不构建。
$mjdProbeHashes = @()
foreach ($a in @(@{ Arch = 'arm64'; Dir = ''; Machine = 0xAA64; What = 'ARM64' }, @{ Arch = 'x64'; Dir = 'probe-x64'; Machine = 0x8664; What = 'x64' }, @{ Arch = 'x86'; Dir = 'probe-x86'; Machine = 0x014C; What = 'x86' })) {
  $src = Join-Path $root "mesa\tests\out\$($a.Arch)\mjpgprobe.exe"
  $rel = if ($a.Dir) { "$($a.Dir)\mjpgprobe.exe" } else { 'mjpgprobe.exe' }
  if (-not (Test-Path -LiteralPath $src -PathType Leaf)) { Fail "$src missing (mesa\tests\build-tests.ps1 -Arch $($a.Arch) builds it; the MJPEG MFT ships in every package, so the probe must be there; the MFT board steps run $rel)" }
  Test-PeMachine $src $a.Machine "an $($a.What) PE (MFT probe mjpgprobe.exe)"
  $dst = if ($a.Dir) { Join-Path $out $a.Dir } else { $out }
  New-Item -ItemType Directory -Force $dst | Out-Null
  Copy-Item -LiteralPath $src (Join-Path $dst 'mjpgprobe.exe')
  $scripts += $rel
  $mjdProbeHashes += '{0} sha256 {1}' -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower()
}
Say ('  mjpgdec probe: ' + (($mjdProbeHashes | ForEach-Object { ($_ -split ' ')[0] }) -join ', '))

# 探针名单（-Probes、-ProbesX86）里其余的程序进包；放在固定的各探针之后，已放好的不重复复制，缺产物即停
if ($Probes -or $ProbesX86) {
  $probeListAdded = @(Add-ProbeList $root $out $Probes $ProbesX86)
  $scripts += $probeListAdded
  Say "  probe list (-Probes '$Probes', -ProbesX86 '$ProbesX86'): added $(if ($probeListAdded.Count) { $probeListAdded -join ', ' } else { 'none, all were already in the package' })"
}

# ---- 6b. Vulkan ICD（mesa\package.ps1 的 PanVK 包打进 vulkan\；包定位在 2b 步完成，缺包 / -NoVulkan 已 Fail） -----------------
$vkExes = @()
if ($vulkanSrc) {
  Say "=== vulkan (PanVK ICD from $vulkanSrc$(if (-not $VulkanPdb) { ', without the .pdb (-VulkanPdb adds it)' })) -> vulkan\"
  $vkDir = Join-Path $out 'vulkan'
  New-Item -ItemType Directory $vkDir | Out-Null
  $vkFiles = @('install-vulkan.ps1', 'panfrost_icd.aarch64.json', 'build-info.txt',
    'opengl32.dll')   # zink GL dll（mesa\package.ps1 -WithGl 起）进 vulkan\，与 exe 同目录 app-local
  if ($VulkanPdb) { $vkFiles += 'vulkan_panfrost.pdb' }
  foreach ($n in $vkFiles) {
    $p = Join-Path $vulkanSrc $n
    if (-not (Test-Path -LiteralPath $p)) { Fail "mesa package $vulkanSrc lacks $n" }
    Copy-Item -LiteralPath $p $vkDir
  }
  # 两个注册名收 ARM64 实体（源为包内 *_arm64.dll，改名落地），多架构转发组只进 wddm\——
  # install-vulkan.ps1 只拷六件到 C:\rock5t\gpu\vulkan\（转发目标不随行），注册名若是转发 DLL：wgltri 的
  # app-local 链（opengl32.dll 静态导入同目录 libgallium_wgl.dll，转发目标缺件）、vkmini --load-icd 的 vk_icd*、
  # install-gpu.ps1 缺省 4b 装到 C:\rock5t\gpu\vulkan\ 的 Khronos 注册，三条路都解析不出导出。源件缺不缺
  # 2b 步的 $icdPkgFiles 已核过，这里不再核。
  # dev 档：wddm\ 里已有同一份字节的实体（第 3 步从同一个 mesa 包拷入，之后只读），建 NTFS 硬链接，不再各存一份。
  # 链接前逐件核对 wddm\ 那份与 mesa 包里的源件哈希相同：不同即停，vulkan\ 的内容必须与 release 档拷贝的相同。
  foreach ($e in @(@('vulkan_panfrost_arm64.dll', 'vulkan_panfrost.dll'), @('libgallium_wgl_arm64.dll', 'libgallium_wgl.dll'))) {
    if ($linkVkDup) {
      $linkTarget = Join-Path $out "wddm\$($e[0])"
      $hSrc = (Get-FileHash -LiteralPath (Join-Path $vulkanSrc $e[0]) -Algorithm SHA256).Hash
      $hWddm = if (Test-Path -LiteralPath $linkTarget) { (Get-FileHash -LiteralPath $linkTarget -Algorithm SHA256).Hash } else { 'missing' }
      if ($hWddm -ne $hSrc) { Fail "-Profile dev: vulkan\$($e[1]) would be a hard link to wddm\$($e[0]), but that file (sha256 $hWddm) differs from $vulkanSrc\$($e[0]) (sha256 $hSrc)" }
      New-Item -ItemType HardLink -Path (Join-Path $vkDir $e[1]) -Target $linkTarget | Out-Null
    }
    else { Copy-Item -LiteralPath (Join-Path $vulkanSrc $e[0]) (Join-Path $vkDir $e[1]) }
  }
  # 可解析性自检：machine AA64、导出不转发、依赖仅系统 DLL——与 install-vulkan.ps1 在板上核的口径一致
  foreach ($n in 'vulkan_panfrost.dll', 'libgallium_wgl.dll') { Test-IcdEntity (Join-Path $vkDir $n) }
  # SHA256SUMS：mesa 包自己的（install-vulkan.ps1 在板上核它）；没拷 pdb 就把那一行滤掉，清单与目录内容保持一致
  # GL dll 不进 vulkan\SHA256SUMS——install-vulkan.ps1 只装 PanVK 六件到 C:\rock5t\gpu\vulkan\，而它的
  # -VerifyOnly（回归 Vulkan 轮的 V1）按包内 SHA256SUMS 逐条核已装目录，列了 GL dll 就会报 MISSING；GL dll 是 app-local 留在
  # vulkan\（同 exe），哈希由包根 SHA256SUMS（递归）覆盖。注册名 vulkan_panfrost.dll 的行取实体那条改写文件名：
  # 哈希就是改名落地那份的字节
  $vkNames = @($vkFiles | Where-Object { $_ -notin 'opengl32.dll' } | ForEach-Object { $_.ToLower() }) + 'vulkan_panfrost_arm64.dll'
  $vkSums = @(foreach ($l in (Get-Content -LiteralPath (Join-Path $vulkanSrc 'SHA256SUMS'))) {
    if ($l.Trim() -match '^\S+\s+\*?(\S+)$' -and ($Matches[1].ToLower() -in $vkNames)) {
      if ($Matches[1].ToLower() -eq 'vulkan_panfrost_arm64.dll') { $l -replace '\S+\s*$', 'vulkan_panfrost.dll' } else { $l }
    }
  })
  [IO.File]::WriteAllLines((Join-Path $vkDir 'SHA256SUMS'), [string[]]$vkSums, $utf8)
  foreach ($n in 'vkmini.exe', 'vkcompute.exe', 'vkgfx.exe', 'wgltri.exe', 'vkswap.exe') {   # wgltri：WGL/GL 冒烟，与 GL dll 同目录 app-local 跑；vkswap：WSI 探针
    $p = Join-Path $root "mesa\tests\out\arm64\$n"
    if (Test-Path -LiteralPath $p) { Copy-Item -LiteralPath $p $vkDir } else { $missing += "vulkan\$n (mesa\tests\out\arm64\)" }
  }
  # glprobe：GL-ZINK-EXP:glexport 从 {pkg}\vulkan\glprobe.exe 运行（与 GL dll 同目录 app-local，同 wgltri）。它只在
  # 探针名单（-Probes）带它时由 Add-ProbeList 放进包根；这里从包根再拷一份进 vulkan\，名单不带时不拷、不算缺件。
  $glProbeRoot = Join-Path $out 'glprobe.exe'
  if (Test-Path -LiteralPath $glProbeRoot -PathType Leaf) { Copy-Item -LiteralPath $glProbeRoot $vkDir }
  # run-vulkan-board.ps1 旧流程退役，不再拷进包；板上 Vulkan 验收 = run-stage2-t4b.ps1 的 Vulkan 轮
  Say ('  vulkan\: ' + ((Get-ChildItem -LiteralPath $vkDir -File | ForEach-Object { $_.Name }) -join ', '))
  $vkExes = @(Get-ChildItem -LiteralPath $vkDir -File -Filter '*.exe' | ForEach-Object { $_.Name } | Sort-Object)   # build-info 的 vulkan 行用实际拷进的 exe
}
$missingStop = Get-MissingBoardFilesStop $missing
if ($missingStop) { Fail $missingStop }

# ---- 6c. IDD 并进整包（缺省编；-NoIdd 不带。idd\build.ps1 同一版本号；它的整包原样拷进 idd\，自带 SHA256SUMS 给 install-idd.ps1 核） ----
$iddResult = 'not included (-NoIdd given)'
$iddDllSha = ''
if (-not $NoIdd) {
  $iddDst = Join-Path $out 'idd'
  $iddCacheKey = if ($auxCertThumb) { Get-AuxDriverCacheKey 'idd' @('idd') $auxCertThumb } else { '' }
  $iddMeta = $null
  if ($auxReuseAllowed -and $iddCacheKey -and ('vmon' -notin $pkgIncludeFlat)) {
    $iddMeta = Restore-AuxDriverCache 'idd' $iddCacheKey $iddDst
  }
  if ($iddMeta) {
    foreach ($ivLine in @($iddMeta.infverif)) { $ivResults.Add("$ivLine") }
    $iddVer = "$($iddMeta.version)"
    $iddDllSha = Get-FastSha256 (Join-Path $iddDst 'idd\rk3588idd.dll')
    $iddResult = "from $($iddMeta.src) (version $iddVer, reused unchanged aux cache, idd\idd\rk3588idd.dll sha256 $iddDllSha; its own SHA256SUMS kept in idd\)"
    Say "=== idd reused from aux cache (version $iddVer, unchanged sources) -> $iddDst"
  } else {
    Say "=== idd (idd\build.ps1 -Version $Version -> idd\)"
    $iddArgs = @('-Version', $Version, '-CertSubject', $certSubject)
    if ($Clean) { $iddArgs += '-Clean' }
    $ib = & pwsh -NoProfile -File (Join-Path $root 'idd\build.ps1') @iddArgs 2>&1 | ForEach-Object { "$_" }
    $ibExit = $LASTEXITCODE
    [IO.File]::WriteAllLines((Join-Path $logDir 'build-idd.txt'), [string[]]$ib, $utf8)
    $ib | Where-Object { $_ -match 'msbuild ok|INF is|infverif|output:|FAILED' } | ForEach-Object { Say "  $_" }
    if ($ibExit -ne 0) { Fail "idd\build.ps1 failed (exit $ibExit), see $logDir\build-idd.txt" }
    # 虚拟显示器的两份 INF 由 idd\build.ps1 核对（同一张模式表、同一判据），它的结论行并进 build-info.txt 的 infverif 一行。
    $iddIv = @($ib | ForEach-Object { if ($_ -match '^\s*infverif ok \((\S+), ([^,]+), (\d+) warning\(s\)\)\s*$') { "$($Matches[1]) $($Matches[2]) $($Matches[3]) warning(s)" } })
    if ($iddIv.Count -ne 2) { Fail "idd\build.ps1 exit 0 but $($iddIv.Count) 'infverif ok (...)' line(s), want 2 (rk3588idd.inf, rk3588idd-ext.inf; see $logDir\build-idd.txt)" }
    foreach ($ivLine in $iddIv) { $ivResults.Add($ivLine) }
    $iddOutLine = @($ib | Where-Object { $_ -match '^output: (.+)$' } | Select-Object -Last 1)
    if (-not $iddOutLine.Count) { Fail "idd\build.ps1 exit 0 but no 'output:' line (see $logDir\build-idd.txt)" }
    $iddSrc = ($iddOutLine[0] -replace '^output: ', '').Trim()
    if (-not (Test-Path -LiteralPath (Join-Path $iddSrc 'idd\rk3588idd.inf'))) { Fail "idd package $iddSrc has no idd\rk3588idd.inf" }
    New-Item -ItemType Directory $iddDst | Out-Null
    Copy-Item -Path (Join-Path $iddSrc '*') -Destination $iddDst -Recurse
    if ($iddCacheKey -and $env:GPUWIN_NO_AUX_CACHE -ne '1') {
      Save-AuxDriverCache 'idd' $iddCacheKey $iddDst $Version $iddIv $iddSrc
    }
    $iddDllSha = Get-FastSha256 (Join-Path $iddDst 'idd\rk3588idd.dll')
    $iddResult = "from $iddSrc (version $Version, idd\idd\rk3588idd.dll sha256 $iddDllSha; its own SHA256SUMS kept in idd\)"
    Say "  idd package copied: $iddSrc -> $iddDst"
  }
}

# ---- 6d. 包内 .sh 的换行 -----------------------------------------------------------------------------------------------
# 拷进包的 .sh 在板上由 sh 直接执行。工作区的 core.autocrlf 为 true 时，仓库里标 eol=lf 的 .sh 检出到工作区是 CRLF，
# git 按换行规则比对不报改动，脚本照原样进包；行尾的 CR 会让 set 一类的命令行报 Illegal option，救援脚本因此在最需要
# 它的时候用不了。这里只在拷完之后核对，不在生成驱动包时转换：转换会把工作区与仓库不一致这件事掩盖过去。
# Get-FirstCrLine 返回第一处 CR 字节所在的行号（从 1 数）。按字节找，不看编码：CR 也可能出现在不是 CRLF 的地方。
function Get-FirstCrLine([byte[]]$Bytes) {
  $idx = [Array]::IndexOf($Bytes, [byte]13)
  if ($idx -lt 0) { return 0 }
  $line = 1
  for ($i = 0; $i -lt $idx; $i++) { if ($Bytes[$i] -eq 10) { $line++ } }
  return $line
}
# 核对包目录下所有 .sh（含子目录），返回通过核对的相对路径清单。有 CR 时抛出：写文件名、第一处 CR 的行号与原因。
function Confirm-PackageShLf([string]$OutDir) {
  $OutDir = $OutDir.TrimEnd('\', '/')
  $ok = @()
  $bad = @()
  foreach ($f in (Get-ChildItem -LiteralPath $OutDir -File -Recurse -Filter '*.sh' | Sort-Object FullName)) {
    $rel = $f.FullName.Substring($OutDir.Length + 1)
    $crLine = Get-FirstCrLine ([IO.File]::ReadAllBytes($f.FullName))
    if ($crLine -gt 0) { $bad += "$rel (CR byte at line $crLine)" } else { $ok += $rel }
  }
  if ($bad.Count) {
    throw "package script has a CR byte: $($bad -join '; '). CRLF line endings break sh on the board ('set: Illegal option -'); convert the file to LF in the repository, this build does not convert"
  }
  return $ok
}
Say '=== packaged .sh scripts (must be LF; this build does not convert line endings)'
try { $shScripts = @(Confirm-PackageShLf $out) } catch { Fail $_.Exception.Message }
$shScriptsText = if ($shScripts.Count) { "$($shScripts.Count) script(s), no CR byte: $($shScripts -join ', ')" } else { 'no .sh in the package' }
Say "  sh check: $shScriptsText"

# ---- 6e. 许可文件（LICENSE、THIRD-PARTY-NOTICES.md 与 .en.md、LICENSES\） ---------------------------------------------------------
# MIT 要求副本里带版权与许可声明；第三方的许可（BSD 的二进制条款、Apache-2.0、MS-PL、Arm 固件许可）要求随包附许可正文。
# 三项放进包根，在 build-info.txt 与 SHA256SUMS 之前，根清单自然登记它们。第三方清单与许可正文要一一对得上：
# 中文清单与英文版各自核对：清单里写到的 LICENSES/<文件> 都要在，LICENSES\ 里的每个文件也都要被清单写到，任一不符即停。
# Get-PackageLicenseFiles 返回要拷的 @{ Src; Rel } 清单（Rel 相对包根），不符时抛出，写明缺什么。
function Get-PackageLicenseFiles([string]$RepoRoot) {
  $items = @()
  $problems = @()
  $noticeNames = @('THIRD-PARTY-NOTICES.md', 'THIRD-PARTY-NOTICES.en.md')
  foreach ($n in @('LICENSE') + $noticeNames) {
    $p = Join-Path $RepoRoot $n
    if (Test-Path -LiteralPath $p -PathType Leaf) { $items += @{ Src = $p; Rel = $n } } else { $problems += "$n is missing" }
  }
  $dir = Join-Path $RepoRoot 'LICENSES'
  $texts = @(if (Test-Path -LiteralPath $dir -PathType Container) { Get-ChildItem -LiteralPath $dir -File | Sort-Object Name })
  if (-not $texts.Count) { $problems += 'LICENSES\ is missing or empty' }
  foreach ($x in $texts) { $items += @{ Src = $x.FullName; Rel = "LICENSES\$($x.Name)" } }
  $have = @($texts | ForEach-Object { $_.Name })
  foreach ($nn in $noticeNames) {
    $notices = Join-Path $RepoRoot $nn
    if (-not (Test-Path -LiteralPath $notices -PathType Leaf)) { continue }
    $cited = @([regex]::Matches([IO.File]::ReadAllText($notices), 'LICENSES/([A-Za-z0-9.+-]+\.txt)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    foreach ($c in $cited) { if ($c -notin $have) { $problems += "$nn cites LICENSES/$c, which does not exist" } }
    foreach ($h in $have) { if ($h -notin $cited) { $problems += "LICENSES\$h is not cited by $nn" } }
  }
  if ($problems.Count) { throw "license files: $($problems -join '; ')" }
  return $items
}
Say '=== license files (LICENSE, THIRD-PARTY-NOTICES.md and .en.md, LICENSES\)'
try { $licenseFiles = @(Get-PackageLicenseFiles $root) } catch { Fail $_.Exception.Message }
New-Item -ItemType Directory -Force (Join-Path $out 'LICENSES') | Out-Null
foreach ($l in $licenseFiles) { Copy-Item -LiteralPath $l.Src (Join-Path $out $l.Rel) }
Say "  license files: $($licenseFiles.Count) ($(@($licenseFiles | ForEach-Object { $_.Rel }) -join ', '))"

# ---- 7. build-info.txt、SHA256SUMS -------------------------------------------------------------------------------------
# 逐行记进 build-info.txt 的这一段：外面用 @(…) 兜住，否则只编一个变体（base 档只有 wddm）时 foreach 的结果是
# 一个字符串而不是数组，后面每一条 += 都拼进同一行——整段（umd、umd12、hmft addreg、mjpgdec、探针、idd、hdmirx）
# 挤成一行 14 KB，判据按行首读 'hmft addreg ' 之类的前缀就永远读不到（VID-TEST-APPS:regress-hmft 因此把带 HMFT 的
# 包读成 addreg=absent）。
$variantHashes = @(foreach ($v in $variants) {
  '{0}             {1}  sha256 {2}' -f $v.Name, $Version, (Get-FileHash -LiteralPath (Join-Path $out "$($v.Name)\$(Split-Path -Leaf $v.Sys)") -Algorithm SHA256).Hash.ToLower()
})
# UMD 来源与哈希（包内与来源同字节，这里再核一次）：三件——垫片 DLL（现编）+ 两份真 UMD
foreach ($p in @(@($umdName, $umdFwdSha, "out\umdfwd\$stamp"), @($umdArmName, $umdSha, $umdSrc), @($umdX64Name, $umdX64Sha, $umdX64Src), @($umdX86Name, $umdX86Sha, $umdX86Src))) {
  if ((Get-FileHash -LiteralPath (Join-Path $out "wddm\$($p[0])") -Algorithm SHA256).Hash.ToLower() -ne $p[1]) { Fail "wddm\$($p[0]) differs from $($p[2]) after packaging" }
}
# ICD 件自检（整套多架构件）：wddm\ 的 ICD 件齐全，两份 JSON 的 library_path 是驱动库版——
# rk3588gpu.inf 把它们装进 %13%，缺件或 library_path 不对时 Vulkan 与系统 opengl32 都找不到驱动
foreach ($n in $icdPkgFiles) {
  if (-not (Test-Path -LiteralPath (Join-Path $out "wddm\$n"))) { Fail "wddm\$n missing (the INF installs the multi-arch ICD set into %13%)" }
}
$icdJson = (Get-Content -LiteralPath (Join-Path $out 'wddm\panfrost_icd.aarch64.json') -Raw) | ConvertFrom-Json
if ($icdJson.ICD.library_path -ne '.\vulkan_panfrost.dll') { Fail "wddm\panfrost_icd.aarch64.json library_path is '$($icdJson.ICD.library_path)', expected '.\vulkan_panfrost.dll'" }
$icdJson86 = (Get-Content -LiteralPath (Join-Path $out 'wddm\panfrost_icd.i686.json') -Raw) | ConvertFrom-Json
if ($icdJson86.ICD.library_path -ne '.\vulkan_panfrost_x86.dll') { Fail "wddm\panfrost_icd.i686.json library_path is '$($icdJson86.ICD.library_path)', expected '.\vulkan_panfrost_x86.dll'" }
Say '  icd check: wddm\ carries vulkan_panfrost.dll + libgallium_wgl.dll (ARM64X shims) + 6 entities + panfrost_icd.aarch64.json (library_path=.\vulkan_panfrost.dll) + panfrost_icd.i686.json (library_path=.\vulkan_panfrost_x86.dll)'
# OpenCL：wddm\ 的四件与包根 opencl\ 的三件齐全（rk3588gpu.inf 装四件进 %13%），逐件记大小。包内加载器的
# 缺席在 3 步已核过一次，这里再核一次：拷贝之后被别的东西覆盖也拦得住。
if ($withOpenCl) {
  foreach ($n in $openclPkgFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $out "wddm\$n"))) { Fail "wddm\$n missing (rk3588gpu.inf installs the OpenCL shim and the three entities into %13%)" }
  }
  foreach ($n in $openclProbes) {
    if (-not (Test-Path -LiteralPath (Join-Path $out "opencl\$n"))) { Fail "opencl\$n missing (the board runs one clprobe per architecture)" }
  }
  $openclList = @(foreach ($n in $openclPkgFiles) { "wddm\$n $((Get-Item -LiteralPath (Join-Path $out "wddm\$n")).Length)" }) +
    @(foreach ($n in $openclProbes) { "opencl\$n $((Get-Item -LiteralPath (Join-Path $out "opencl\$n")).Length)" })
} else {
  # dev 档不带 opencl 部分：包里不许出现这四件与 opencl\（改写后的 INF 不列它们）
  foreach ($n in $openclPkgFiles) { if (Test-Path -LiteralPath (Join-Path $out "wddm\$n")) { Fail "wddm\$n must not be in the package without the opencl part (the sealed INF does not list it)" } }
  if (Test-Path -LiteralPath (Join-Path $out 'opencl')) { Fail 'opencl\ must not be in the package without the opencl part' }
  $openclList = @()
}
if (Test-Path -LiteralPath (Join-Path $out 'wddm\OpenCL.dll')) { Fail 'wddm\OpenCL.dll must not be in the package (the ICD loader is a system component)' }
# 总是核对包内的四件与盖章 INF 的 D3D12 各行（垫片在 build-umdfwd 出厂与拷贝时已各核过一次，
# 这里按包内容再核：两个视图、导出面、同目录实体；四件在 [SourceDisksFiles] 与 [Gpu_CopyFiles] 各恰一次、
# 两个注册行各 4 项、仍是 ASCII）。
foreach ($n in $d3d12Files) {
  if (-not (Test-Path -LiteralPath (Join-Path $out "wddm\$n"))) { Fail "wddm\$n missing (the INF installs the D3D12 shim and the three entities into %13%, UserModeDriverName item 4 and UserModeDriverNameWow item 4)" }
}
Test-ShimDll (Join-Path $out "wddm\$d3d12ShimName") $d3d12ArmName $d3d12X64Name 'd3d12 shim'
$inf12Pkg = [IO.File]::ReadAllText((Join-Path $out 'wddm\rk3588gpu.inf'), [Text.Encoding]::ASCII)
if ($inf12Pkg -match '[^\x00-\x7F]') { Fail 'wddm\rk3588gpu.inf is not ASCII' }
foreach ($n in $d3d12Files) {
  $inSrc = @([regex]::Matches($inf12Pkg, '(?m)^\s*' + [regex]::Escape($n) + '\s*=\s*1\s*(;.*)?$')).Count
  $inCpy = @([regex]::Matches($inf12Pkg, '(?m)^\s*' + [regex]::Escape($n) + '\s*(;.*)?$')).Count
  if ($inSrc -ne 1 -or $inCpy -ne 1) { Fail "wddm\rk3588gpu.inf: $n appears $inSrc time(s) in [SourceDisksFiles] and $inCpy time(s) elsewhere as a copy line, want exactly 1 each (driver\rk3588gpu.inf lists each once in both sections)" }
}
$inf12Lines = @($inf12Pkg -split "\r?\n" | Where-Object { $_ -match '^HKR,,UserModeDriverName,' })
if ($inf12Lines.Count -ne 1 -or $inf12Lines[0] -notmatch '^HKR,,UserModeDriverName,0x00010000,"%13%\\rk3588gpu_umd\.dll","%13%\\rk3588gpu_umd\.dll","%13%\\rk3588gpu_umd\.dll","%13%\\rk3588gpu_umd12\.dll"\s*$') {
  Fail "wddm\rk3588gpu.inf: UserModeDriverName is not the expected 4-item line: $($inf12Lines -join ' | ')"
}
$inf12WowLines = @($inf12Pkg -split "\r?\n" | Where-Object { $_ -match '^HKR,,UserModeDriverNameWow,' })
if ($inf12WowLines.Count -ne 1 -or $inf12WowLines[0] -notmatch '^HKR,,UserModeDriverNameWow,0x00010000,"%13%\\rk3588gpu_umd_x86\.dll","%13%\\rk3588gpu_umd_x86\.dll","%13%\\rk3588gpu_umd_x86\.dll","%13%\\rk3588gpu_umd12_x86\.dll"\s*$') {
  Fail "wddm\rk3588gpu.inf: UserModeDriverNameWow is not the expected 4-item line: $($inf12WowLines -join ' | ')"
}
Say "  d3d12 check: wddm\ carries $d3d12ShimName (ARM64X shim, native -> $d3d12ArmName, ec -> $d3d12X64Name) + 3 entities (x86 -> UserModeDriverNameWow item 4); INF registers %13%\rk3588gpu_umd12.dll as UserModeDriverName item 4 and %13%\rk3588gpu_umd12_x86.dll as UserModeDriverNameWow item 4, the four files appear once each in [SourceDisksFiles] and [Gpu_CopyFiles]"
# 仅 -WithHmft 时按包内容再核对八个文件与改写后的 INF：两个垫片的视图、导出与同目录实体；八个文件名各有
# 恰好一行 "<名> = 1" 与恰好一行只有文件名、AddReg 一行恰好一次、DelReg 一行 0 次、选用的节头各恰好一次、仍是 ASCII。
# 不带开关时包内不允许出现这八个文件。
if ($WithHmft) {
  foreach ($n in $hmftFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $out "wddm\$n"))) { Fail "wddm\$n missing (-WithHmft: the INF installs the two MFT shims, their four 64-bit entities and the two x86 entities into %13%)" }
  }
  foreach ($c in $hmftCodecs) {
    Test-ShimDll (Join-Path $out "wddm\rk3588gpu_hmft_$($c.Codec).dll") "rk3588gpu_hmft_$($c.Codec)_arm64.dll" "rk3588gpu_hmft_$($c.Codec)_x64.dll" 'hmft shim'
  }
  $infHPkg = [IO.File]::ReadAllText((Join-Path $out 'wddm\rk3588gpu.inf'), [Text.Encoding]::ASCII)
  if ($infHPkg -match '[^\x00-\x7F]') { Fail 'wddm\rk3588gpu.inf is not ASCII after the MFT rewrite' }
  foreach ($n in $hmftFiles) {
    $inSrc = @([regex]::Matches($infHPkg, '(?m)^\s*' + [regex]::Escape($n) + '\s*=\s*1\s*(;.*)?$')).Count
    $inCpy = @([regex]::Matches($infHPkg, '(?m)^\s*' + [regex]::Escape($n) + '\s*(;.*)?$')).Count
    if ($inSrc -ne 1 -or $inCpy -ne 1) { Fail "wddm\rk3588gpu.inf: $n appears $inSrc time(s) as '$n = 1' and $inCpy time(s) as a bare file line, want exactly 1 each (-WithHmft adds it once to [SourceDisksFiles] and once to [Gpu_CopyFiles])" }
  }
  $infHLines = @($infHPkg -split "\r?\n")
  $hAddReg = 'AddReg       = ' + ($hmftRegSections -join ',')
  $hAddRegCount = @($infHLines | Where-Object { $_.TrimEnd() -ceq $hAddReg }).Count
  if ($hAddRegCount -ne 1) { Fail "wddm\rk3588gpu.inf: '$hAddReg' appears $hAddRegCount time(s), want exactly 1" }
  $hDelReg = 'DelReg       = Hmft_Device_DelReg'
  $hDelRegCount = @($infHLines | Where-Object { $_.TrimEnd() -ceq $hDelReg }).Count
  if ($hDelRegCount -ne 0) { Fail "wddm\rk3588gpu.inf: '$hDelReg' appears $hDelRegCount time(s), want 0 (-WithHmft drops it so the package does not delete the keys it adds)" }
  $hDelSecCount = @($infHLines | Where-Object { $_.TrimEnd() -ceq '[Hmft_Device_DelReg]' }).Count
  if ($hDelSecCount -ne 0) { Fail "wddm\rk3588gpu.inf: section header [Hmft_Device_DelReg] appears $hDelSecCount time(s), want 0 (-WithHmft removes the section together with the DelReg line that alone references it; infverif /w reports an unreferenced section as WARNING 2083)" }
  foreach ($s in $hmftRegSections) {
    $hHead = @($infHLines | Where-Object { $_.TrimEnd() -ceq "[$s]" }).Count
    if ($hHead -ne 1) { Fail "wddm\rk3588gpu.inf: section header [$s] appears $hHead time(s), want exactly 1" }
  }
  Say "  hmft check: wddm\ carries 2 ARM64X shims + 4 64-bit entities + 2 x86 entities; INF adds 8 files, 1 AddReg line and section(s) $($hmftRegSections -join ', '), removes the DelReg line and the whole [Hmft_Device_DelReg] section; still ASCII"
} else {
  foreach ($n in $hmftFiles) {
    if (Test-Path -LiteralPath (Join-Path $out "wddm\$n")) { Fail "wddm\$n must not be in the package without -WithHmft (the sealed INF does not list it, install would fail)" }
  }
}
# 按包内容再核对 MFT 的四个文件与盖章的 INF：垫片的视图、导出与同目录实体；四个文件名各有恰好一行
# "<名> = 1" 与恰好一行只有文件名、AddReg 一行恰好一次、DelReg 一行 0 次、两节头各恰好一次、仍是 ASCII；
# 四个专利开关一行都不写（H.264 与 HEVC 受专利授权约束，包装好后缺省关，由管理员自行打开）。MFT 随基础包，两档都带，不设开关。
foreach ($n in $mjdFiles) {
  if (-not (Test-Path -LiteralPath (Join-Path $out "wddm\$n"))) { Fail "wddm\$n missing (the INF installs the MFT shim, its two 64-bit entities and the x86 entity into %13%; the MFT ships in every package)" }
}
Test-ShimDll (Join-Path $out "wddm\$($mjdFiles[0])") $mjdFiles[1] $mjdFiles[2] 'mjpgdec shim'
$infMPkg = [IO.File]::ReadAllText((Join-Path $out 'wddm\rk3588gpu.inf'), [Text.Encoding]::ASCII)
if ($infMPkg -match '[^\x00-\x7F]') { Fail 'wddm\rk3588gpu.inf is not ASCII' }
foreach ($n in $mjdFiles) {
  $inSrc = @([regex]::Matches($infMPkg, '(?m)^\s*' + [regex]::Escape($n) + '\s*=\s*1\s*(;.*)?$')).Count
  $inCpy = @([regex]::Matches($infMPkg, '(?m)^\s*' + [regex]::Escape($n) + '\s*(;.*)?$')).Count
  if ($inSrc -ne 1 -or $inCpy -ne 1) { Fail "wddm\rk3588gpu.inf: $n appears $inSrc time(s) as '$n = 1' and $inCpy time(s) as a bare file line, want exactly 1 each (the base INF lists it once in [SourceDisksFiles] and once in [Gpu_CopyFiles])" }
}
$infMLines = @($infMPkg -split "\r?\n")
$mAddReg = 'AddReg       = ' + ($mjdRegSections -join ',')
$mAddRegCount = @($infMLines | Where-Object { $_.TrimEnd() -ceq $mAddReg }).Count
if ($mAddRegCount -ne 1) { Fail "wddm\rk3588gpu.inf: '$mAddReg' appears $mAddRegCount time(s), want exactly 1" }
$mDelReg = 'DelReg       = Mjpgdec_Device_DelReg'
$mDelRegCount = @($infMLines | Where-Object { $_.TrimEnd() -ceq $mDelReg }).Count
if ($mDelRegCount -ne 0) { Fail "wddm\rk3588gpu.inf: '$mDelReg' appears $mDelRegCount time(s), want 0 (the package must not delete the keys it adds)" }
$mDelSecCount = @($infMLines | Where-Object { $_.TrimEnd() -ceq '[Mjpgdec_Device_DelReg]' }).Count
if ($mDelSecCount -ne 0) { Fail "wddm\rk3588gpu.inf: section header [Mjpgdec_Device_DelReg] appears $mDelSecCount time(s), want 0 (there is no DelReg line referencing it; infverif /w reports an unreferenced section as WARNING 2083)" }
foreach ($s in $mjdRegSections) {
  $mHead = @($infMLines | Where-Object { $_.TrimEnd() -ceq "[$s]" }).Count
  if ($mHead -ne 1) { Fail "wddm\rk3588gpu.inf: section header [$s] appears $mHead time(s), want exactly 1" }
}
foreach ($sw in 'VideoDecodeH264', 'VideoDecodeHevc', 'VideoEncodeH264', 'VideoEncodeHevc') {
  $swCount = @($infMLines | Where-Object { $_ -match ('^\s*HKR,,' + $sw + ',') }).Count
  if ($swCount -ne 0) { Fail "wddm\rk3588gpu.inf: $sw is written $swCount time(s), want 0 (the package leaves the four video patent switches off; an administrator turns H.264 and HEVC on)" }
}
Say "  mjpgdec check: wddm\ carries 1 ARM64X shim + 2 64-bit entities + 1 x86 entity; INF lists 4 files, 1 AddReg line and section(s) $($mjdRegSections -join ', '), has no DelReg line and no [Mjpgdec_Device_DelReg] section, and writes none of the four patent switches; still ASCII"
$variantHashes += "umd            sha256 $umdFwdSha  wddm\$umdName = ARM64X code shim $umdFwdVer (umdfwd\build-umdfwd.ps1, work out\umdfwd\$stamp): native view loads $umdArmName from its own directory, EC view loads $umdX64Name; INF registers %13%\$umdName; + rk_umd_deny.txt [default is allow; comment header only, no process denied]"
$variantHashes += "umd arm64      sha256 $umdSha  wddm\$umdArmName from $umdSrc (mesa source $($umdSrcInfo['arm64']))"
$variantHashes += "umd x64        sha256 $umdX64Sha  wddm\$umdX64Name from $umdX64Src (mesa source $($umdSrcInfo['x64']))"
$variantHashes += "umd x86        sha256 $umdX86Sha  wddm\$umdX86Name from $umdX86Src (mesa source $umdX86SrcInfo; INF registers %13%\$umdX86Name as UserModeDriverNameWow, 32-bit processes load it directly)"
$umdWarn = @($umdWarn) + @($umdX86Warn)
if ($umdWarn.Count) { $variantHashes += "umd warnings   $($umdWarn -join ' | ')" }
$variantHashes += "umd tools      umdfwd\fwdcheck-arm64.exe, umdfwd\fwdcheck-x64.exe, umdfwd\shimcheck-arm64.exe, umdfwd\shimcheck-x64.exe, umdfwd\peview.ps1, umdfwd\umd-mods.ps1 (board-side read-only checks of the UMD shim)"
# D3D12 四件、探针与 Agility SDK 运行时总是随包：build-info 逐件记下来源与哈希。-Release 不写内部工作项名 D12-LOAD-BUILD。
$variantHashes += "umd12         sha256 $d3d12ShimSha  wddm\$d3d12ShimName = ARM64X code shim $d3d12ShimVer ($(if (-not $Release) { 'D12-LOAD-BUILD; ' })umdfwd\build-umdfwd.ps1 -Kind d3d12 from umdfwd\d3d12shim.c, work out\umdfwd\$stamp-d3d12): native view loads $d3d12ArmName from its own directory, EC view loads $d3d12X64Name; driver\rk3588gpu.inf registers %13%\rk3588gpu_umd12.dll as UserModeDriverName item 4 (the sealed INF only changes DriverVer)"
$variantHashes += "umd12 arm64   sha256 $((Get-FileHash -LiteralPath (Join-Path $out "wddm\$d3d12ArmName") -Algorithm SHA256).Hash.ToLower())  wddm\$d3d12ArmName from $d3d12Src (mesa source $($d3d12SrcInfo['arm64']))"
$variantHashes += "umd12 x64     sha256 $((Get-FileHash -LiteralPath (Join-Path $out "wddm\$d3d12X64Name") -Algorithm SHA256).Hash.ToLower())  wddm\$d3d12X64Name from $d3d12X64Src (mesa source $($d3d12SrcInfo['x64']))"
$variantHashes += "umd12 x86     sha256 $((Get-FileHash -LiteralPath (Join-Path $out "wddm\$d3d12X86Name") -Algorithm SHA256).Hash.ToLower())  wddm\$d3d12X86Name from $d3d12X86Src (mesa source $d3d12X86SrcInfo; driver\rk3588gpu.inf registers it as UserModeDriverNameWow item 4, 32-bit processes load it directly without the shim)"
if ($d3d12Warn.Count) { $variantHashes += "umd12 warnings $($d3d12Warn -join ' | ')" }
if ($d3d12Hashes.Count) { $variantHashes += "probe d3d12   $($d3d12Hashes -join '; ') (D12: ARM64 in the package root, x64 / x86 under probe-x64\ / probe-x86\; built by mesa\tests\build-tests.ps1)" }
else { $variantHashes += 'probe d3d12   not packaged (mesa\tests\out\<arch>\d3d12probe.exe missing; the D12 board steps record it as missing)' }
# Agility SDK 运行时：包名、SDK 版本、nupkg 的哈希与每份 D3D12Core.dll 的位置、文件版本与 SHA256
$variantHashes += $agilityLine
if ($WithHmft) {
  # 仅 -WithHmft 时 build-info 另记八个文件、选用的注册节与三个架构的探针；不带开关时不加行。
  foreach ($c in $hmftCodecs) {
    $k = $c.Codec
    $variantHashes += "hmft $k     sha256 $($hmftShim[$k].Sha)  wddm\rk3588gpu_hmft_$k.dll = ARM64X code shim $($hmftShim[$k].Ver) (only with -WithHmft; umdfwd\build-umdfwd.ps1 -Kind mft from umdfwd\mftshim.c, work $($hmftShim[$k].Work)): native view loads rk3588gpu_hmft_${k}_arm64.dll from its own directory, EC view loads rk3588gpu_hmft_${k}_x64.dll; the INF registers %13%\rk3588gpu_hmft_$k.dll as InprocServer32"
    $variantHashes += "hmft $k arm64 sha256 $((Get-FileHash -LiteralPath (Join-Path $out "wddm\rk3588gpu_hmft_${k}_arm64.dll") -Algorithm SHA256).Hash.ToLower())  wddm\rk3588gpu_hmft_${k}_arm64.dll from $($hmftEnt[$k].Arm) (mesa source $($hmftEnt[$k].ArmSrc))"
    $variantHashes += "hmft $k x64   sha256 $((Get-FileHash -LiteralPath (Join-Path $out "wddm\rk3588gpu_hmft_${k}_x64.dll") -Algorithm SHA256).Hash.ToLower())  wddm\rk3588gpu_hmft_${k}_x64.dll from $($hmftEnt[$k].X64) (mesa source $($hmftEnt[$k].X64Src))"
    $variantHashes += "hmft $k x86   sha256 $((Get-FileHash -LiteralPath (Join-Path $out "wddm\rk3588gpu_hmft_${k}_x86.dll") -Algorithm SHA256).Hash.ToLower())  wddm\rk3588gpu_hmft_${k}_x86.dll from $($hmftEnt[$k].X86) (mesa source $($hmftEnt[$k].X86Src); FileVersion $($hmftShim[$k].X86Ver), the mesa version: no shim, the package cannot restamp it; the INF registers %13%\rk3588gpu_hmft_${k}_x86.dll as the 32-bit InprocServer32)"
  }
  $variantHashes += "hmft addreg    section(s) $($hmftRegSections -join ', ') from driver\rk3588gpu-hmft-addreg.inf appended to the sealed wddm\rk3588gpu.inf; 'AddReg       = $($hmftRegSections -join ',')' added after 'AddReg       = Gpu_Software_AddReg' in [Gpu_Device.NT]; 'DelReg       = Hmft_Device_DelReg' removed from [Gpu_Device.NT]; entities from $hmftSrc"
  if ($hmftWarn.Count) { $variantHashes += "hmft warnings  $($hmftWarn -join ' | ')" }
  $variantHashes += "probe hmft     $($hmftProbeHashes -join '; ') (ARM64 in the package root, x64 / x86 under probe-x64\ / probe-x86\; built by mesa\tests\build-tests.ps1; only with -WithHmft)"
}
# MFT 随基础包：build-info 记四个文件、两节注册与三个架构的探针，两档都记。
$variantHashes += "mjpgdec        sha256 $mjdShimSha  wddm\$($mjdFiles[0]) = ARM64X code shim $mjdShimVer (umdfwd\build-umdfwd.ps1 -Kind mft from umdfwd\mftshim.c, work $mjdShimWork): native view loads $($mjdFiles[1]) from its own directory, EC view loads $($mjdFiles[2]); the INF registers %13%\$($mjdFiles[0]) as InprocServer32"
foreach ($k in 'arm64', 'x64', 'x86') {
  $mjdRel = @{ arm64 = $mjdFiles[1]; x64 = $mjdFiles[2]; x86 = $mjdFiles[3] }[$k]
  $variantHashes += "mjpgdec $k   sha256 $((Get-FileHash -LiteralPath (Join-Path $out "wddm\$mjdRel") -Algorithm SHA256).Hash.ToLower())  wddm\$mjdRel from $($mjdEnt[$k].Dll) (source $($mjdEnt[$k].Src); FileVersion $Version, stamped by mft\build-mft.ps1 -FileVersion at package build time)"
}
$variantHashes += "mjpgdec addreg section(s) $($mjdRegSections -join ', ') written by driver\rk3588gpu.inf (not rewritten); four files in [SourceDisksFiles] / [Gpu_CopyFiles]; no DelReg; entities from $mjdBuild"
$variantHashes += "probe mjpgdec  $($mjdProbeHashes -join '; ') (ARM64 in the package root, x64 / x86 under probe-x64\ / probe-x86\; built by mesa\tests\build-tests.ps1; the MFT ships in every package)"
if ($d3d11Hashes.Count) { $variantHashes += "probe d3d11    $($d3d11Hashes -join '; ') = d3d11probe $d3d11Ver, ARM64 (in the package root; built by mesa\tests\build-tests.ps1; the board slices and the offer step run {probe}\d3d11probe.exe)" }
else { $variantHashes += 'probe d3d11    not packaged (mesa\tests\out\arm64\d3d11probe.exe missing; the board slices and the offer step record it as missing)' }
$variantHashes += "probe x86      sha256 $probeX86Sha  probe-x86\d3d11probe.exe = d3d11probe $d3d11Ver, x86 (rebuilt by mesa\tests\d3d11probe\build-x86.ps1 in this run; runs under WoW64 on the board)"
if ($fl11Hashes.Count) { $variantHashes += "probe fl11     $($fl11Hashes -join '; ') (D11: ARM64 in the package root, x64 / x86 under probe-x64\ / probe-x86\; built by mesa\tests\build-tests.ps1)" }
else { $variantHashes += 'probe fl11     not packaged (mesa\tests\out\<arch>\fl11probe.exe missing; the D11 regression step records INFO skipped)' }
if ($d9Hashes.Count) { $variantHashes += "probe d3d9     $($d9Hashes -join '; ') (D9: ARM64 in the package root, x64 / x86 under probe-x64\ / probe-x86\; built by mesa\tests\build-tests.ps1)" }
else { $variantHashes += 'probe d3d9     not packaged (mesa\tests\out\<arch>\d3d9probe.exe missing; the D9 regression steps record INFO skipped)' }
if ($capHashes.Count) { $variantHashes += "probe cap      $($capHashes -join '; ') (screen capture: ARM64 in the package root, x64 under probe-x64\; built by mesa\tests\build-tests.ps1; run by capture-check.ps1)" }
else { $variantHashes += 'probe cap      not packaged (mesa\tests\out\<arch>\capprobe.exe missing; capture-check.ps1 stops with capprobe not found)' }
if ($vdecHashes.Count) { $variantHashes += "probe vdec     $($vdecHashes -join '; ') (video: ARM64 in the package root, x64 / x86 under probe-x64\ / probe-x86\; built by mesa\tests\build-tests.ps1; used by vid-regress.ps1)" }
else { $variantHashes += 'probe vdec     not packaged (mesa\tests\out\<arch>\vdecprobe.exe missing; vid-regress.ps1 stops at its precheck)' }
if ($vencHashes.Count) { $variantHashes += "probe venc     $($vencHashes -join '; ') (video: ARM64 in the package root; built by mesa\tests\build-tests.ps1; used by vid-regress.ps1)" }
else { $variantHashes += 'probe venc     not packaged (mesa\tests\out\arm64\vencprobe.exe missing; the vid-regress.ps1 encode steps fail with program not found)' }
$variantHashes += "idd            $iddResult"
# HRX-CAP：采集驱动（hdmirx\）；install-resident.ps1 在包里有 hdmirx\ 时安装它
$hdmirxSha = Get-FastSha256 (Join-Path $out 'hdmirx\rk3588hdmirx.sys')
$variantHashes += "hdmirx         sha256 $hdmirxSha  hdmirx\rk3588hdmirx.sys $hdmirxVer (AVStream capture driver, Camera class, ACPI\RKCP3008; hdmirx\ = sys + stamped INF + cat; installed by install-resident.ps1, device without the new ACPI table only goes to the driver store)"
# HRX-CAP：输入音频驱动（hdmirxaud\）；install-resident.ps1 在包里有 hdmirxaud\ 时安装它
$hdmirxaudSha = Get-FastSha256 (Join-Path $out 'hdmirxaud\rk3588hdmirxaud.sys')
$variantHashes += "hdmirxaud      sha256 $hdmirxaudSha  hdmirxaud\rk3588hdmirxaud.sys $hdmirxaudVer (ACX input audio driver, MEDIA class, ACPI\RKCP3009; hdmirxaud\ = sys + stamped INF + cat; installed by install-resident.ps1, device without the new ACPI table only goes to the driver store)"
# 补丁版社区驱动（pl330dma\、rk3xi2c\）：产物目录给出的才在包里，各记一行
foreach ($communityDriver in $communityDrivers) { $variantHashes += @(Publish-CommunityDriver @communityDriver -InfoLine) }
# mesa 包的 build-info 第 8 行 = 其 [source] 段的 git 行（分支 + HEAD），抄进本包 build-info（-Release 时换成 mesa source 一行，见 Get-MesaReleaseSourceLines）
$mesaHead = ''
if ($vulkanSrc) {
  $mbi = Join-Path $vulkanSrc 'build-info.txt'
  if (Test-Path -LiteralPath $mbi) {
    $mbl = @(Get-Content -LiteralPath $mbi)
    if ($mbl.Count -ge 8) { $mesaHead = $mbl[7].Trim() }
  }
}
# ---- 7a. ApiValidator（-ApiValidate 时） -------------------------------------------------------------------------------
# 包内文件已全部写完、build-info.txt 与 SHA256SUMS 生成之前运行：结论要写进 build-info.txt，而 build-info.txt
# 由随后生成的 SHA256SUMS 登记，运行晚了会让清单里的哈希对不上。不给 -ApiValidate 时这一段不发生，
# 包与 build-info.txt 与没有本开关时逐字节相同。
$apivalLine = ''
if ($ApiValidate) {
  $apivalScript = Join-Path $PSScriptRoot 'check-apivalidator.ps1'
  Say '=== apivalidator'
  $apivalOut = @(& pwsh -NoProfile -File $apivalScript -Package $out -LogDir (Join-Path $out 'logs') 2>&1 | ForEach-Object { "$_" })
  $apivalCode = $LASTEXITCODE
  $apivalOut | ForEach-Object { Say "  $_" }
  $apivalLine = @($apivalOut | Where-Object { $_ -match '^APIVALIDATOR ' } | Select-Object -Last 1)
  if (-not $apivalLine) { Fail "apivalidator printed no APIVALIDATOR line (exit $apivalCode); its logs are in $out\logs" }
  if ($apivalCode -ne 0) { Fail "apivalidator failed (exit $apivalCode): $apivalLine" }
}
# build-info.txt 的 infverif 一行：按核对的次序逐份列出 INF 名、模式与 WARNING 条数，分号分隔；社区驱动的 INF
# 用缺省模式（.sys 装进 DIRID 12，/w 报 1322），后面标 (third-party)。本项目的 INF 到这里都是 0 条（有警告已停）。
$infverifLine = "infverif       $($ivResults -join '; ')"
# 按组件的 mesa 提交（说明见 Get-ComponentMesaLines）：D3D10/11、D3D12 与编码 MFT 取三个架构实体旁的 source.txt；Vulkan
# 与 GL 的 ICD 包只有出包时的一个 HEAD（包里 build-info.txt 的 git 一行），三个架构同记；OpenCL 取包里 build-info.txt
# 各架构的 source.txt 一节。包里不带的组件（没有 -WithHmft 时的编码 MFT、档位不带 opencl 时的 OpenCL）不写。
# 只读产物旁的记录、不看包内文件，放在 -Release 一段之前：mesa 来源关卡用的是同一份记录。
$mesaOfSources = [Collections.Generic.List[object]]::new()
$mesaOfArtifacts = @(
  @{ Component = 'umd-d3d'; Arm64 = $umdSrc; X64 = $umdX64Src; X86 = $umdX86Src }
  @{ Component = 'umd-d3d12'; Arm64 = $d3d12Src; X64 = $d3d12X64Src; X86 = $d3d12X86Src }
  if ($WithHmft) { @{ Component = 'hmft'; Arm64 = (Join-Path $hmftSrc "arm64\$($hmftCodecs[0].Upstream)"); X64 = (Join-Path $hmftSrc "x64\$($hmftCodecs[0].Upstream)"); X86 = (Join-Path $hmftSrc "x86\$($hmftCodecs[0].Upstream)") } }
)
foreach ($m in $mesaOfArtifacts) {
  foreach ($a in @(@('arm64', $m.Arm64), @('x64', $m.X64), @('x86', $m.X86))) {
    $s = Get-MesaSourceCommit $a[1]
    $mesaOfSources.Add(@{ Component = $m.Component; Arch = $a[0]; Head = $s.Head; Dirty = $s.Dirty; Why = $s.Why })
  }
}
$vkCommit = Get-MesaPackageCommit $vulkanSrc
foreach ($a in 'arm64', 'x64', 'x86') { $mesaOfSources.Add(@{ Component = 'umd-vk-gl'; Arch = $a; Head = $vkCommit.Head; Dirty = $vkCommit.Dirty; Why = $vkCommit.Why }) }
if ($withOpenCl) {
  foreach ($a in 'arm64', 'x64', 'x86') {
    $s = Get-OpenClPackageCommit $openclSrc $a
    $mesaOfSources.Add(@{ Component = 'umd-cl'; Arch = $a; Head = $s.Head; Dirty = $s.Dirty; Why = $s.Why })
  }
}
$mesaOfLines = Get-ComponentMesaLines $mesaOfSources
# -Release：在算组件表与包根 SHA256SUMS 之前排除开发流程标记文件，并改写子目录 build-info.txt 里的本机绝对路径
# （同步更新子目录 SHA256SUMS 里的 build-info.txt 哈希，使子目录安装脚本的核包一致）。不加 -Release 时不动。
# $extSrc：RK3588GPU_EXT_SRC 指到仓库父目录以外时，agility 一行的 nupkg 路径同样改写，不留本机绝对路径。
$releaseExtraRoots = @($Pl330Dir, $RkI2cDir, $VulkanPkg, $OpenClPkg, $HmftDir, $extSrc)
$releaseEnvRoots = @(@{ Name = 'TEMP'; Path = [IO.Path]::GetTempPath() }, @{ Name = 'TEMP'; Path = $env:TEMP },
  @{ Name = 'LOCALAPPDATA'; Path = $env:LOCALAPPDATA }, @{ Name = 'USERPROFILE'; Path = $env:USERPROFILE })
$mesaRelease = $null   # -Release 的 mesa 来源说明（Get-MesaReleaseSourceLines）；不加 -Release 时不用
if ($Release) {
  # mesa 来源关卡（判定见 Get-MesaSourceGateVerdict，行为见参数 -Release 的说明）：包里 mesa 产物构建时记下的提交要对应
  # mesa\mesa-source.txt 的公开提交，来源说明才成立；不满足时在包根写 NOT-RELEASABLE.txt 并失败退出。通过后才改写
  # vulkan\build-info.txt 的 [source] 段。git 在 mesa\src\<清单的 dir> 里问（mesa-sync.py 的 --mesa 同一仓库，各 worktree
  # 共用引用）；开发仓库以 tools\release\mesa-sync.py 在不在区分，公开仓库不导出它。
  Say '=== mesa source (release: the package names the public mesa commit of mesa\mesa-source.txt)'
  $mesaManifestPath = Join-Path $root 'mesa\mesa-source.txt'
  $mesaManifestFound = Test-Path -LiteralPath $mesaManifestPath -PathType Leaf
  $mesaManifest = Read-MesaSourceManifest @(if ($mesaManifestFound) { [IO.File]::ReadAllLines($mesaManifestPath, $utf8) })
  if (-not $mesaManifestFound) { $mesaManifest.Why = 'mesa\mesa-source.txt not found' }
  $mesaPrivate = Test-Path -LiteralPath (Join-Path $root 'tools\release\mesa-sync.py') -PathType Leaf
  $mesaHeadsRec = @($mesaOfSources | ForEach-Object { "$($_.Head)" } | Where-Object { $_ -cmatch '^[0-9a-f]{40}$' } | Select-Object -Unique)
  $mesaGit = Get-MesaSourceGitState (Resolve-MesaRepoDir $root "$($mesaManifest.Dir)") $mesaManifest $(if ($mesaPrivate) { @() } else { $mesaHeadsRec })
  $mesaGate = Get-MesaSourceGateVerdict $mesaManifest $mesaOfSources $mesaPrivate $mesaGit.Synced $mesaGit.PublicHead $mesaGit.Descends
  if (-not $mesaGate.Ok) {
    $mesaFix = if ($mesaPrivate) {
      "run python -I tools/release/mesa-sync.py --mesa mesa/src/$($mesaManifest.Dir) --source mesa/mesa-source.txt, commit mesa/mesa-source.txt by path, then build the package again"
    } else {
      'fetch the source with pwsh -NoProfile -File mesa\fetch-mesa.ps1, rebuild the mesa user-mode drivers from that tree, then build the package again'
    }
    [IO.File]::WriteAllLines((Join-Path $out 'NOT-RELEASABLE.txt'), [string[]]@(
      'The mesa user-mode drivers in this package do not match the public mesa source named by mesa\mesa-source.txt; the package must not be published.'
      "reason  $($mesaGate.Why)"
      "fix     $mesaFix"
    ), $utf8)
    Fail "mesa source: $($mesaGate.Why); wrote $out\NOT-RELEASABLE.txt; $mesaFix"
  }
  $mesaRelease = Get-MesaReleaseSourceLines $mesaManifest $mesaGate.Local
  Say "  public commit $($mesaManifest.Commit) of $($mesaManifest.Branch) (tree $($mesaManifest.Tree)); mesa commit(s) of the package: $($mesaGate.Heads -join ', ')"
  foreach ($m in $ReleaseExcludedMarkers) {
    $mp = Join-Path $out $m
    if (Test-Path -LiteralPath $mp -PathType Leaf) { Remove-Item -LiteralPath $mp -Force }
  }
  foreach ($sub in 'vulkan', 'idd') {
    $subDir = Join-Path $out $sub
    $subInfo = Join-Path $subDir 'build-info.txt'
    if (-not (Test-Path -LiteralPath $subInfo -PathType Leaf)) { continue }
    $origLines = [IO.File]::ReadAllLines($subInfo, $utf8)
    $cleanLines = @(ConvertTo-ReleaseBuildInfo $origLines $root $pkgs $releaseExtraRoots $releaseEnvRoots)
    # vulkan\：[source] 段的 mesa 开发提交标题、补丁文件名与本机源码树换成公开来源（ConvertTo-ReleaseMesaBuildInfo）
    if ($sub -eq 'vulkan') { $cleanLines = @(ConvertTo-ReleaseMesaBuildInfo $cleanLines $mesaRelease.Vulkan) }
    [IO.File]::WriteAllLines($subInfo, [string[]]$cleanLines, $utf8)
    $subSumsPath = Join-Path $subDir 'SHA256SUMS'
    if (Test-Path -LiteralPath $subSumsPath -PathType Leaf) {
      $newHash = (Get-FileHash -LiteralPath $subInfo -Algorithm SHA256).Hash.ToLower()
      $updated = @(foreach ($l in [IO.File]::ReadAllLines($subSumsPath, $utf8)) {
        if ($l -match '^[0-9a-f]{64}(\s+\*?build-info\.txt)\s*$') { "$newHash$($Matches[1])" } else { $l }
      })
      [IO.File]::WriteAllLines($subSumsPath, [string[]]$updated, $utf8)
    }
  }
  # 包内 logs\（-ApiValidate 的 apivalidator.txt 与 apivalidator-<架构>.txt）：命令行与工具输出里的包目录、WDK 路径
  # 照 build-info.txt 的口径改写成相对仓库的路径（包目录写成 out\<时间>\...），日志的其余内容不动。
  $pkgLogDir = Join-Path $out 'logs'
  if (Test-Path -LiteralPath $pkgLogDir -PathType Container) {
    foreach ($lf in @(Get-ChildItem -LiteralPath $pkgLogDir -File -Recurse | Where-Object { $_.Extension -in '.txt', '.log' })) {
      $logLines = [IO.File]::ReadAllLines($lf.FullName, $utf8)
      [IO.File]::WriteAllLines($lf.FullName, [string[]]@(ConvertTo-ReleaseBuildInfo $logLines $root $pkgs $releaseExtraRoots $releaseEnvRoots), $utf8)
    }
  }
}
# 一次性并行预热包内全部文件的 SHA-256，供 Get-ComponentRows 与 SHA256SUMS 复用（避免整包重复读盘）。
$pkgFilesPre = @(Get-ChildItem -LiteralPath $out -File -Recurse | Where-Object Name -ne 'SHA256SUMS')
$preHashed = @($pkgFilesPre | ForEach-Object -Parallel {
  $fi = $_
  $fs = [IO.File]::OpenRead($fi.FullName)
  try {
    $hex = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($fs)).ToLowerInvariant()
  } finally {
    $fs.Dispose()
  }
  [pscustomobject]@{ Key = "$($fi.FullName)|$($fi.Length)|$($fi.LastWriteTimeUtc.Ticks)"; Hex = $hex }
} -ThrottleLimit 8)
foreach ($ph in $preHashed) { $script:PkgShaCache[$ph.Key] = $ph.Hex }
# 组件表（说明见参数核对之后的组件表一段）：每个组件一行，install-resident.ps1 据此判断哪些组件不用再装
$componentRows = @(Get-ComponentRows $out $Version @{ Pl330Dir = $Pl330Dir; RkI2cDir = $RkI2cDir } $profileOption)
Say '=== components (content ids for install-resident.ps1)'
foreach ($r in $componentRows) { Say "  $($r.Line)" }
# 包的提交（说明见 Get-PackageCommitLines）：本仓库的头与工作区状态；mesa 的头取三个架构用户态产物旁的 source.txt。
# 沿用旧提交的架构与其余架构的头不同，各写一行；某一架构读不到头时不出现在任何一行，原因写进日志。
$commitSources = @(foreach ($a in @(@{ Arch = 'arm64'; Artifact = $umdSrc }, @{ Arch = 'x64'; Artifact = $umdX64Src }, @{ Arch = 'x86'; Artifact = $umdX86Src })) {
  $s = Get-MesaSourceCommit $a.Artifact
  @{ Arch = $a.Arch; Head = $s.Head; Dirty = $s.Dirty; Why = $(if ("$($s.Why)") { "$($s.Why)" } else { "$($a.Artifact) has no mesa source.txt" }) }
})
$commitLines = Get-PackageCommitLines ("$(& git -C $root rev-parse HEAD)").Trim() (Test-WorkTreeDirty $root) $commitSources
Say '=== commits (a reading counts only for the code at these commits)'
foreach ($l in @($commitLines.Lines) + @($mesaOfLines.Lines)) { Say "  $l" }
foreach ($l in @($commitLines.Note) + @($mesaOfLines.Note)) { Say "  NOTE $l" }
$info = @(
  "rk3588gpu stage 2 WDDM driver package (no disp\; idd\ included by default, -NoIdd omits it; wddm carries the UMD, install-resident.ps1 = resident install / in-place upgrade; the UMD is an ARM64X code shim + arm64 + x64 UMDs; + x86 UMD for 32-bit processes (UserModeDriverNameWow); the ICD set is multi-arch; the two registered ICD names are ARM64X code shims that load the same-dir entity on first call; the registered UMD name is such a shim too, loading <name>_arm64 / <name>_x64 from its own directory by full path; wddm also carries the D3D12 UMD (rk3588gpu_umd12.dll ARM64X shim + arm64 + x64 + x86 entities) and driver\rk3588gpu.inf registers UserModeDriverName item 4, %13%\rk3588gpu_umd12.dll, and UserModeDriverNameWow item 4, %13%\rk3588gpu_umd12_x86.dll$(if ($WithHmft) { '; -WithHmft: wddm also carries the H.264 and HEVC encoder MFTs (rk3588gpu_hmft_<codec>.dll ARM64X shims + arm64 + x64 + x86 entities) and the sealed INF registers them under the adapter software key (the 32-bit COM class under Classes\WOW6432Node\CLSID)' }); wddm also carries the hardware MJPEG decoder MFT (rk3588gpu_mjpgdec.dll ARM64X shim + arm64 + x64 + x86 entities built in this run by mft\build-mft.ps1) and the sealed INF registers it under the adapter software key (the 32-bit COM class under Classes\WOW6432Node\CLSID))"
  "rollback        (no built-in rollback package; use the archived KMDF stage-1 package with its rk3588gpu.inf)"
  "version        $Version"
  @($componentRows | ForEach-Object { $_.Line })
  @($commitLines.Lines)
  @($mesaOfLines.Lines)
  $profileLine
  "built (local)  $($now.ToString('yyyy-MM-dd HH:mm:ss zzz'))"
  "built (utc)    $($now.ToUniversalTime().ToString('yyyy-MM-dd HH:mm:ss'))"
  "DriverVer      $driverVerDate,$Version  (date = yesterday)"
  "kmd_build_id   $driverBuildId"
  "msbuild        $msbuild (each variant exit 0, 0 warnings, 0 errors; /W4 /WX /utf-8; WDDM driver interface level $DdiLevel (RkgDdiLevel -> driver\ddilevel.h); SpectreMitigation=false; /p:RkgMcdm=$(@($variants | ForEach-Object { $_.RkgMcdm }) -join '|'))"
  "msvc           $(if ($clVer) { $clVer.Matches[0].Groups[1].Value } else { '?' }) (ARM64 kernel mode)"
  "wdk/sdk        $pkgs (WDK 10.0.26100.6584, SDK 10.0.26100.1)"
  "certificate    $certSubject $($cert.Thumbprint)"
  "inf2cat        /os:Server10_arm64 ($(@($variants | ForEach-Object { "$($_.Name)\" }) -join ' and ') separately)"
  $infverifLine
  $(if ($apivalLine) { "apivalidator    $apivalLine" })
  $variantHashes
  "kmtprobe       $($kmtprobeHashes -join '; ') (rebuilt by tools\build-kmtprobe.ps1 in this run; arm64 goes into the package)"
  "kmtsmoke       $($kmtsmokeHashes -join '; ') (rebuilt by tools\build-kmtsmoke.ps1 in this run; arm64 goes into the package)"
  "self-test      $testResult"
  "ssdt           $ssdtResult"
  "vulkan         $(if ($NoVulkan) { 'skipped (-NoVulkan)' } elseif ($vulkanSrc) { "from $vulkanSrc (vulkan\ = install-vulkan.ps1, ICD json, dll, build-info, SHA256SUMS, $($vkExes -join ', ')$(if (-not $VulkanPdb) { '; without the .pdb' }))" } else { 'skipped: no mesa ICD package found in mesa\out (mesa\package.ps1 makes one)' })"
  "wddm icd       from $vulkanSrc (wddm\ = the multi-arch set: vulkan_panfrost.dll + libgallium_wgl.dll as ARM64X code shims (load the same-dir entity on first call; native -> _arm64, EC -> _x64), 6 entities _arm64/_x64/_x86, panfrost_icd.aarch64.json + panfrost_icd.i686.json with DriverStore library_path; rk3588gpu.inf installs it into %13%; the only display path in the package)"
  $(if ($withOpenCl) { "opencl         from $openclSrc (wddm\ = RusticlOpenCL.dll ARM64X code shim (clshim.c: native view -> RusticlOpenCL_arm64.dll, ARM64EC view -> RusticlOpenCL_x64.dll, both from %13%) + RusticlOpenCL_arm64.dll / _x64 / _x86 entities; no ICD loader in the package, the system one is used (System32 is ARM64X, SysWOW64 is x86); rk3588gpu.inf installs the four into %13% and registers %13%\RusticlOpenCL.dll as OpenCLDriverName and %13%\RusticlOpenCL_x86.dll as OpenCLDriverNameWow, both REG_MULTI_SZ; opencl\ = 3 clprobe; sizes: $($openclList -join ', '))" } else { "opencl         not in the package (-Profile $PkgProfile without the opencl part; the sealed wddm\rk3588gpu.inf lists no OpenCL file and deletes OpenCLDriverName and OpenCLDriverNameWow in [OpenCl_Device_DelReg])" })
  $(if ($glInfoLine) { $glInfoLine })
  $(if ($mesaRelease) { $mesaRelease.Top } elseif ($mesaHead) { "mesa HEAD      $mesaHead" })   # -Release：公开来源一行代替开发分支的 git 行
  "scripts        $(if ($scripts.Count) { $scripts -join ', ' } else { '(none)' })$(if ($missing.Count) { '; missing: ' + ($missing -join ', ') } else { '' })"
  "sh scripts     $shScriptsText (each .sh in the package checked after copying; a CR byte fails the build at the first line with CR)"
  "logs           $logDir"
)
if ($Release) {
  $info = @(ConvertTo-ReleaseBuildInfo ([string[]]$info) $root $pkgs $releaseExtraRoots $releaseEnvRoots)
}
[IO.File]::WriteAllLines((Join-Path $out 'build-info.txt'), [string[]]$info, $utf8)
$sums = @(Get-ChildItem -LiteralPath $out -File -Recurse | Where-Object Name -ne 'SHA256SUMS' | Sort-Object FullName |
  ForEach-Object { '{0}  {1}' -f (Get-FastSha256 $_.FullName), $_.FullName.Substring($out.Length + 1) })
[IO.File]::WriteAllLines((Join-Path $out 'SHA256SUMS'), [string[]]$sums, $utf8)
# -Release 的隐私关卡（行为见参数 -Release 的说明，判定见 Get-PrivacyGateVerdict）：扫写完 build-info.txt 与 SHA256SUMS
# 的整个包。通过时结果行追加进 build-info.txt（它不含路径），再重写 SHA256SUMS；不通过时在包根留 NOT-RELEASABLE.txt
# 并失败退出，包不能发布。tools\release\ 不随公开仓库导出，没有脚本时只打印一行跳过说明。
if ($Release) {
  $privacyScript = Join-Path $root 'tools\release\privacy-scan.py'
  if (-not (Test-Path -LiteralPath $privacyScript -PathType Leaf)) {
    Say '=== privacy scan: skipped (tools\release\privacy-scan.py is not in this tree; tools\release\ is not exported to the public repository)'
  } else {
    Say '=== privacy scan (tools\release\privacy-scan.py)'
    $privacyReport = Join-Path $logDir 'privacy-scan.txt'
    $privacyRel = [IO.Path]::GetRelativePath($root, $privacyReport)
    $privacyPy = Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($privacyPy) {
      $privacyOut = @(& $privacyPy.Source -I $privacyScript $out --repo $root --max-samples 20 2>&1 | ForEach-Object { "$_" })
      $privacyExit = $LASTEXITCODE
    } else {
      $privacyOut = @('python not found on PATH, the privacy scan cannot run')
      $privacyExit = 127
    }
    [IO.File]::WriteAllLines($privacyReport, [string[]]$privacyOut, $utf8)
    $privacyGate = Get-PrivacyGateVerdict $privacyOut $privacyExit
    if (-not $privacyGate.Ok) {
      $privacyOut | ForEach-Object { Say "  $_" }
      [IO.File]::WriteAllLines((Join-Path $out 'NOT-RELEASABLE.txt'), [string[]]@(
        'This package failed the release privacy scan (tools\release\privacy-scan.py) and must not be published.'
        "reason  $($privacyGate.Why)"
        "report  $privacyRel"
      ), $utf8)
      Fail "privacy scan: $($privacyGate.Why); wrote $out\NOT-RELEASABLE.txt, report in $privacyReport"
    }
    # 通过：打印有命中的类（提示类 local_abs_path 不阻断）与结果行
    $privacyOut | Where-Object { $_ -match '^\s+[a-z_]+\s*:\s*[1-9]\d*\s*$' } | ForEach-Object { Say "  $_" }
    Say "  $($privacyGate.Line)"
    $info = @($info) + "privacy-scan   $($privacyGate.Line) (tools\release\privacy-scan.py; report $privacyRel)"
    [IO.File]::WriteAllLines((Join-Path $out 'build-info.txt'), [string[]]$info, $utf8)
    $sums = @(Get-ChildItem -LiteralPath $out -File -Recurse | Where-Object Name -ne 'SHA256SUMS' | Sort-Object FullName |
      ForEach-Object { '{0}  {1}' -f (Get-FastSha256 $_.FullName), $_.FullName.Substring($out.Length + 1) })
    [IO.File]::WriteAllLines((Join-Path $out 'SHA256SUMS'), [string[]]$sums, $utf8)
  }
}
Copy-Item -LiteralPath (Join-Path $out 'SHA256SUMS'), (Join-Path $out 'build-info.txt') $logDir

Say '=== package'
$sums | ForEach-Object { Say "  $_" }
Say "output: $out"
Save-Console

} finally {
  # 与"构建名额"一段的 try 对应
  Exit-BuildQueue $queue
}
