# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  gpu-win Mesa 26.0.8（PanVK，头替身在 winshim/）构建：vcvarsall → meson setup → meson compile →（可选）meson test，一条命令。

.DESCRIPTION
  -Arch x64   ：电脑上的 x64 构建（clang-cl --target=x86_64-pc-windows-msvc），用于 Mesa 单元测试和正式驱动包，
                产物由 package.ps1 -WithX64 与 ARM64 版一起打包。native file = cross/win-x64-clangcl.ini。
  -Arch x86   ：32 位 x86 交叉构建：build/x86，cross file = cross/i686-clangcl.txt，
                使用 x64_x86 工具链与混合 CRT；产物供 WoW64 进程直接加载，不经过 ARM64X 转发 DLL。
  -Arch arm64 ：ARM64 交叉构建：build/arm64，cross file = cross/aarch64-clangcl.txt，
                build 机 native file = cross/build-x64-clangcl.txt；产物 vulkan_panfrost.dll（ARM64）+ panfrost_icd.aarch64.json。
                打包用 mesa/package.ps1。
  -Gl         ：GL 单独一档：build 目录 build\gl-<arch>，meson 参数改为
                -Dvulkan-drivers= -Dpanthor-win=disabled -Dgallium-drivers=zink -Dopengl=true（HAVE_LIBDRM 不定义，
                zink 走上游 Windows 口径——主档 -Dpanthor-win=enabled 会让 HAVE_LIBDRM 全局定义，zink 走 libdrm 分支
                编不过），不传 pan-precomp-dir / panthor-win-shim-dir，其余沿用主档；唯一连带偏离：
                -Dmesa-clc 用缺省 auto（system 在没有 pan-precomp-dir 时强求系统 mesa_clc/vtn_bindgen2，GL 档用不到）。
                产物 src\gallium\targets\libgl-gdi\opengl32.dll + src\gallium\targets\wgl\libgallium_wgl.dll。
                需要 win_flex / win_bison（C:\winflexbison；脚本里显式补 PATH）。
                打包用 mesa\package.ps1 -WithGl。
  -D3d10umd   ：d3d10umd 软件版（softpipe）单独一档：build 目录 build\d3d10umd-<arch>，
                meson 参数 -Dvulkan-drivers= -Dpanthor-win=disabled -Dgallium-drivers=softpipe -Dgallium-d3d10umd=true
                -Dopengl=false（meson 要求 d3d10umd 配 swrast；softpipe 触发 with_gallium → 需要
                win_flex / win_bison，同 GL 档补 PATH）。WDK 头（d3d10umddi.h / d3dumddi.h / d3dkmddi.h，SDK 没有）
                从 NuGet 包根（环境变量 RK3588GPU_NUGET_ROOT，不设时 ..\if_re\packages）的 WDK 10.0.26100.6584
                NuGet 包取：把包的 um\ 与 shared\ 前插进 INCLUDE
                （不拷进 mesa 树——只许改 d3d10umd 两个目录；两个包的头逐字节相同，x64 包两架构共用）。
                产物 src\gallium\targets\d3d10umd\libgallium_d3d10.dll；另拷一份改名 rk3588gpu_umd.dll，两份都放
                mesa\out\<ts>-d3d10umd\<arch>\。不影响主档与 -Gl 档。
  -D3d12      ：主档（PanVK 档）的变体：其余 meson 参数与主档逐字相同，只加 -Dpanfrost-d3d12=true（编
                src\panfrost\d3d12\ 的 D3D12 用户态驱动 rk3588gpu_umd12.dll，模块文档 docs\d3d12\loading\
                build-load\；独立 DLL，不依赖 PanVK，vulkan_panfrost.dll 照编），并把 WDK 10.0.28000.2526
                与 Windows SDK 10.0.28000.2526 的头按"SDK 28000 的 um、shared，再 WDK 28000 的 um、shared"
                四段前插进 INCLUDE（比 -D3d10umd 档多两段 SDK 28000：WDK 28000 的 shared\d3dkmddi.h 依赖
                SDK 28000 的 shared\d3dukmdt.h 里的两个定义，SDK 26100 没有）。头路径存进构建目录
                rk-wdk-include.txt，与本次不同时自动 meson setup --reconfigure。缺省 build 目录
                build\d3d12-<arch>。同一构建目录在带与不带 -D3d12 之间切换时按目录里存的选项值自动
                --reconfigure。产物 mesa\out\<ts>-d3d12\<arch>\rk3588gpu_umd12.dll（有 .pdb 时一并）+
                source.txt（格式同 x4-panfrost.ps1）。与 -Gl、-D3d10umd 不能同时给；不给本开关时构建
                参数与产物与之前相同（目录里的 panfrost-d3d12 被上次翻成 true 时，显式传 false 翻回去）。
  -Hmft       ：上游 Media Foundation 编码前端单独一档：缺省构建目录 build\hmft-<arch>。
                上游前端仅要求 d3d12 的视频（根 meson.build），因此仅编 d3d12 驱动，
                -Dgallium-d3d12-video=enabled、-Dgallium-d3d12-graphics=disabled：关闭图形后不链接 DXIL
                编译器（drivers\d3d12\meson.build），运行时也不创建 DXIL 校验器；VEPU580
                不支持 AV1，仅编 h264enc、h265enc。meson 参数以 -Gl 档为底，另外换 -Dopengl=false、
                -Dbuild-tests=false（本档没有要运行的 mesa 单测）。-Dgallium-drivers=d3d12 使
                with_gallium=true，同 GL 档补 win_flex / win_bison 的 PATH；上游前端在编译期运行 WDK 的
                tracewpp（vcvarsall 把它放进 PATH；PATH 里没有时停止）。
                工具链：本档用 MSVC（cl、link、lib、rc），不用其余各档的 clang-cl。上游前端
                frontends\mediafoundation\context.h 的 DX12EncodeContext 把三种编码的图片描述放在联合体
                encoderPicInfo 里、写作 = {}，依赖 MSVC 把整个联合体清零的行为；clang-cl 只清零第一个成员，
                HEVC 写 SPS 时读到其余成员的不定值，d3d12 码流写入器的 assert 失败、进程中止。上游 CI 用
                MSVC 编这个前端（.gitlab-ci\windows\mesa_build.ps1），本档照它取 --buildtype=release
                -Db_vscrt=mt（静态 CRT，产物不依赖 VCRUNTIME140.dll）。与上游 CI 不同，本档取
                -Db_ndebug=true（关闭 assert）：MFT 由 Edge、OBS 一类应用进程装载；上游的错误路径（例如
                d3d12_video_encoder_get_feedback 发现 GPU 报编码错误）先把结果置为失败再返回，打开 assert
                时同一处 assert(false) 会在应用进程里弹出模态消息框，随后中止进程。关闭 assert 后只在
                assert 里用到的变量触发上游对 MSVC 加的 /we4189，本档用 -Dc_args/-Dcpp_args=['/wd4189'] 覆盖。
                x64 用 native file cross\win-x64-msvc.ini；arm64 用 cross\aarch64-msvc.txt 与 build 机的
                cross\build-x64-msvc.txt（全路径取 Hostx64\x64 的 cl）；x86 用 cross\i686-msvc.txt 与
                cross\build-x64-msvc.txt（vcvarsall x64_x86 把 Hostx64\x86 的 cl、link、lib 放进 PATH，
                32 位产物由 32 位进程直接装载，模块文档 docs\video\encode\mft-x86\）。三架构的 meson 参数
                相同。其余各档的工具链与参数不变。产物
                src\gallium\targets\mediafoundation\msh264enchmft.dll 与 msh265enchmft.dll（有 .pdb 时一并）
                进 mesa\out\<ts>-hmft\<arch>\，另写 source.txt（格式同 -D3d12 档）。与 -Gl、-D3d10umd、
                -D3d12 互斥；-Test 与 -DriverDir 拒绝并写出原因（本档不编 mesa 单测，也不读共享契约头）。
  -Tests      ：x64 主机单测档：只在这一个档里编 gallium panfrost 的单测（pan_resource_access、pan_server_wait 等，需
                -Dgallium-drivers 含 panfrost）与 d3d10umd 前端的单测（d3d10umd_video_core 等，需 -Dgallium-d3d10umd=true）；
                -D3d12 目录里这两处都没登记（前者的 gallium-drivers 为空、后者前端关着），所以另设这一档。参数以主档为底，
                只换 gallium-drivers=panfrost,softpipe 并打开 gallium-d3d10umd（软屏是 d3d10umd 的登记要求）；缺省构建目录
                build\tests-<arch>；WDK 10.0.26100.6584 的头按 -D3d10umd 档前插 INCLUDE。只用于 x64（单测程序在电脑上
                跑），与 -Gl、-D3d10umd、-D3d12、-Hmft 互斥。给本开关时按 -Test 处理：编完（-Suites 时只编选中测试的
                依赖）之后运行 meson test。
  -Clean      ：meson setup --wipe（只清 build/<arch> 里 meson 生成的东西），之后全量编译。不给时是增量构建：
                构建目录已配置（有 build.ninja）就不再 setup，meson compile 只重编改过的源文件。
  -Release    ：出包档的用户态驱动（正式驱动包里的 Vulkan/GL/OpenCL 件）：meson 改用 --buildtype=release 与
                -Db_ndebug=true，编译时定义 NDEBUG。NDEBUG 同时关掉 assert 与 NIR 每个 pass 之后的校验
                （nir.h 把 nir_validate_shader 等编成空函数），着色器编译明显快些，出错路径也不再弹断言。
                开发档（不给本开关）仍用 --buildtype=debugoptimized：断言与逐 pass 校验都开着，便于定位。
                已配置的目录按 meson-info\intro-buildoptions.json 里存的 buildtype 与 b_ndebug 判断，与本次不同时
                先运行一次 meson configure 只改这两项（不必 -Clean，整目录会因编译命令行变化重编）。
                -Hmft 档本来就是 release + b_ndebug=true，不看本开关。
  构建名额：meson setup 之前取全机构建名额（tools\lib\build-queue.ps1），meson compile 结束后释放；
  名额被占满时等待，每 30 秒打印一行 build-queue: waiting。
  -Test       ：编完后跑 meson test（x64 与 x86 能跑，x86 的交叉配置在电脑上直接运行 32 位程序；
                ARM64 交叉档不能跑；结果在 build/<arch>/meson-logs/testlog.txt）。8 个进程并行，
                超时倍数 3；只有超时、没有失败时，超时的几项按 1 个进程单独重跑一次，以重跑的结果为准
                （理由见第 5 步的注释）。
  -NoTests    ：生成驱动包的构建用：-Dbuild-tests=false，不编上游与本项目的 mesa 单测程序（nir_tests 等），省掉它们的
                编译时间（约占主档与 GL 档构建目录编译时间的五分之一到三分之一）；驱动产物不变。不给时各档的 build-tests
                与之前相同（主档与 GL 档 true，-D3d10umd 与 -Hmft 档 false）。已配置的构建目录里存的 build-tests 与本次
                不同时，先运行一次 meson configure 只改这一项，不要求 -Clean；之后不给本开关的那次构建再改回 true。
                与 -Test 同给时停止。
  RK_SCCACHE  ：环境变量，值为 sccache.exe 的完整路径；设了才优先用它经 sccache 编译 C/C++。
                缓存目录优先读环境变量 SCCACHE_DIR，不设时用 %LOCALAPPDATA%\rk3588gpu\sccache（工作区自带
                tools-ext\sccache 与 cache\sccache 时沿用工作区目录），上限 50 GB（脚本设 SCCACHE_DIR、SCCACHE_CACHE_SIZE）。
  GPUWIN_SCCACHE：环境变量，设为 0 时禁用 sccache；未设 RK_SCCACHE 且未禁用时，先在工作区（本仓库的上两级目录）
                tools-ext\sccache\0.20.1\ 查找，再按 PATH 查找 sccache；都找不到时打印一行 INFO，不经 sccache 构建。
                两种方式的接入方式：把本次用到的机器文件复制一份到构建目录的 meson-private\sccache-<原名>.ini，[binaries] 的
                c、cpp 两项的编译器命令最前插入 sccache.exe 的完整路径；mesa\cross\ 下各工作树共用的机器文件不改。meson 只在第一次配置时登记机器文件与编译器，因此已配置的目录在开与不开
                sccache 之间切换要加 -Clean。meson 对 clang-cl 与 cl 在带调试信息时给 /Z7（调试信息写进 .obj），
                sccache 可以缓存，不需要改调试信息格式。
  -Suites     ：只跑这些 suite（逗号分隔，例如 d3d12-pres,kmod）；空 = 全部。与 -Test 同给、不给 -Target 时
                不编整个构建目录，只编选中测试依赖的目标（取名额期间），也不更新驱动产物与 source.txt。
  -Target     ：只编这些目标（空格分隔，传给 meson compile；调试用）。
  -Src        ：源码目录，缺省 src\mesa-26.0.8。分支在独立工作树里做时指向那个工作树。
  -BuildDir   ：构建目录，缺省 build\<档>-<arch>；相对路径按当前目录解析。
  -DriverDir  ：共享契约头（rk3588gpu_wddm.h、rk3588gpu_uapi.h）所在的 driver\ 目录，传给 mesa 的
                -Drk3588gpu-driver-dir；用于按另一棵工作树的内核头编译。不给时不传，构建目录沿用已存的值
                （新建目录取 mesa 的缺省：源码树根的上三级的 driver\）。构建目录已配置且存的值与本次不同时，
                先运行一次 meson configure 只改这一项（meson configure 重读选项表，构建目录早于本选项时也认得它；
                meson setup --reconfigure 不认没存过的选项）；值存进构建目录，之后不给本参数也沿用。

  libpan 用 pregen/ 的预编译着色器。mesa\w1（含 w1.c）已退役，头替身只剩 winshim/。
  不下载：--wrap-mode=nodownload（DirectX-Headers 已在 src/mesa-26.0.8/subprojects/）。

.EXAMPLE
  pwsh -File mesa\build.ps1 -Arch x64 -Test
  pwsh -File mesa\build.ps1 -Gl -Arch x64
  pwsh -File mesa\build.ps1 -D3d10umd -Arch arm64
  pwsh -File mesa\build.ps1 -D3d12 -Arch arm64 -Src mesa\src\mesa-d12-load.t1-t6 -BuildDir mesa\build\d12-load-arm64
  pwsh -File mesa\build.ps1 -Hmft -Arch arm64 -Src mesa\src\mesa-c -BuildDir mesa\build\hmft-arm64
#>
# 文档：VK
param(
  [ValidateSet('x64', 'x86', 'arm64')] [string] $Arch = 'x64',
  [switch] $Gl,
  [switch] $D3d10umd,
  [switch] $D3d12,
  [switch] $Hmft,
  [switch] $Tests,
  [switch] $Clean,
  # 出包档：release + b_ndebug=true（关断言与 NIR 逐 pass 校验）；缺省关，开发档保持 debugoptimized。
  [switch] $Release,
  [switch] $Test,
  [switch] $NoTests,
  [string] $Suites = '',
  [string] $Target = '',
  # 分支在独立工作树里做时，用 -Src / -BuildDir 指过去，
  # 免得切换主工作树 mesa\src\mesa-26.0.8 的分支。缺省仍是主工作树与原构建目录。
  [string] $Src = '',
  [string] $BuildDir = '',
  [string] $DriverDir = '',
  # 仅限 -D3d12：只编译链接 rk3588gpu_umd12.dll，跳过重复链接 vulkan_panfrost.dll 与离线插件。
  [switch] $UmdOnly,
  # 仅编译 Mali Valhall v10（需源码树 meson.options 支持 panfrost-v10-only）；-NoTests 下缺省开启，可用 GPUWIN_V10_ONLY=0 关闭。
  [switch] $V10Only
)

$ErrorActionPreference = 'Stop'
$MesaRoot = $PSScriptRoot
# 相对路径按当前目录解析；.NET 的基目录重载也能正确处理 Windows 绝对路径。
$Src      = if ($Src -ne '') { [System.IO.Path]::GetFullPath($Src, (Get-Location).Path) } else { Join-Path $MesaRoot 'src\mesa-26.0.8' }
$BuildDir = if ($BuildDir -ne '') { [System.IO.Path]::GetFullPath($BuildDir, (Get-Location).Path) } else { Join-Path $MesaRoot $(if ($Hmft) { "build\hmft-$Arch" } elseif ($D3d10umd) { "build\d3d10umd-$Arch" } elseif ($Gl) { "build\gl-$Arch" } elseif ($Tests) { "build\tests-$Arch" } elseif ($D3d12) { "build\d3d12-$Arch" } else { "build\$Arch" }) }
$Pregen   = Join-Path $MesaRoot 'pregen'
$WinshimDir = Join-Path $MesaRoot 'winshim'   # mesa\w1（含 w1.c）已退役，头替身放在 winshim/
$VsRoot   = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars   = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'

function Fail([string] $Msg) {
  Write-Host "build.ps1: $Msg" -ForegroundColor Red
  exit 1
}

# -D3d12 在主档（PanVK 档）上加 panfrost-d3d12 一项（D12-LOAD-BUILD），是主档的
# 变体而不是独立档，与另外两个单独档互斥。
if ($D3d12 -and ($Gl -or $D3d10umd)) {
  Fail '-D3d12 与 -Gl / -D3d10umd 不能同时给'
}

# -Hmft 是上游 Media Foundation 编码前端的单独档：meson 参数换成 d3d12 视频（不编 PanVK），
# 与其余三档的参数组没有共同项，互斥。
if ($Hmft -and ($Gl -or $D3d10umd -or $D3d12)) {
  Fail '-Hmft 与 -Gl / -D3d10umd / -D3d12 不能同时给'
}

# -Tests 是 x64 主机单测档（gallium panfrost 与 d3d10umd 两处的单测），与三个产品档互斥，只用于 x64 主机：单测程序
# 在电脑上直接运行，cross 档的 x64→x86 目录里也没有这两处的登记。
if ($Tests -and ($Gl -or $D3d10umd -or $D3d12 -or $Hmft)) { Fail '-Tests 与 -Gl / -D3d10umd / -D3d12 / -Hmft 不能同时给' }
if ($Tests -and $Arch -ne 'x64') { Fail '-Tests 只用于 x64 主机（单测程序在 x64 主机上运行）' }
if ($Tests) { $Test = $true }   # 测试档编完就跑：-Suites 给出时只编选中测试的依赖
# 本档 -Dbuild-tests=false，没有可运行的 mesa 单测；本档编的上游前端与 d3d12 驱动也不读共享契约头。
# 因此 -Test 与 -DriverDir 在本档没有作用对象，给出时停止。
if ($Hmft -and $Test) {
  Fail '-Hmft 档不编 mesa 单测（-Dbuild-tests=false），不能与 -Test 同给'
}
if ($Hmft -and $DriverDir -ne '') {
  Fail '-Hmft 档不编读共享契约头的代码，不能与 -DriverDir 同给'
}
# -NoTests 不编 mesa 单测，-Test 要运行它们，两者没有共同的结果，给出时停止。
if ($NoTests -and $Test) {
  Fail '-NoTests does not build the mesa unit tests (-Dbuild-tests=false); it cannot be combined with -Test'
}
if ($UmdOnly -and -not $D3d12) {
  Fail '-UmdOnly can only be used together with -D3d12'
}
if ($UmdOnly -and $Test) {
  Fail '-UmdOnly skips tests and plugin targets; it cannot be combined with -Test'
}
if ($UmdOnly -and $Target -eq '') {
  $Target = 'rk3588gpu_umd12'
}
# ---- 1b. 档位核对 ------------------------------------------------------------------------------------------------
# 每一档有自己的缺省构建目录；-BuildDir 指到别的档（或 x4-panfrost.ps1 -D3d10umd 的产品目录）配置过的目录时，之后
# 任何一项触发 --reconfigure 都会按本档的整组 -D 改写它：-D3d10umd 一名两用，本脚本的是 softpipe 档，x4-panfrost.ps1
# 的是产品用户态驱动，产品目录按 softpipe 档重配之后出包与快验都在错的配置上编。按三项认档（$ProfileArgs，第 2 步的
# setup 参数照用这一份）：gallium-drivers、vulkan-drivers、gallium-d3d10umd；目录 meson-info\intro-buildoptions.json
# 里存过、与本档不同时停止。放在写构建目录的任何一步（2e 段的 sccache 机器文件）之前；-Clean 同样停（--wipe 一样
# 抹掉别的档的目录）。
$ProfileArgs = if ($Hmft) { @('-Dvulkan-drivers=', '-Dgallium-drivers=d3d12') }
  elseif ($Tests) { @('-Dvulkan-drivers=panfrost', '-Dgallium-drivers=panfrost,softpipe', '-Dgallium-d3d10umd=true') }
  elseif ($D3d10umd) { @('-Dvulkan-drivers=', '-Dgallium-drivers=softpipe', '-Dgallium-d3d10umd=true') }
  elseif ($Gl) { @('-Dvulkan-drivers=', '-Dgallium-drivers=zink') }
  else { @('-Dvulkan-drivers=panfrost', '-Dgallium-drivers=') }
# ---- 1c. 出包档（-Release）与开发档的 buildtype/b_ndebug -------------------------------------------------------------
# 出包档取 --buildtype=release 与 -Db_ndebug=true：mesa 根 meson.build 由 b_ndebug 定义 NDEBUG，nir.h 把
# nir_validate_shader 等编成空函数，于是断言与 NIR 每个 pass 之后的校验一起关掉（开发档照旧 debugoptimized，
# b_ndebug 取工程缺省 if-release，两者都开）。-Hmft 档本来就是 release + b_ndebug=true，与 -Release 无关。
$BuildTypeWanted = if ($Release -or $Hmft) { 'release' } else { 'debugoptimized' }
$NdebugWanted    = if ($Release -or $Hmft) { 'true' } else { 'if-release' }
$BuildTypeArgs   = @("--buildtype=$BuildTypeWanted")
if ($NdebugWanted -eq 'true') { $BuildTypeArgs += '-Db_ndebug=true' }
$BuildTypeArgs  += '--wrap-mode=nodownload'
function ConvertTo-ProfileText($Value) {
  if ($Value -is [bool]) { return $Value.ToString().ToLowerInvariant() }
  $parts = @(@($Value) | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim().ToLowerInvariant() } |
             Where-Object { $_ -ne '' } | Sort-Object -Unique)
  return ($parts -join ',')
}
# 返回不符的项（每项一句"<选项> 存 '<值>'，本次 '<值>'"）；没有不符时为空表。
function Get-ProfileMismatch([object[]] $Args0, [hashtable] $Have) {
  $diff = @()
  foreach ($k in @('gallium-drivers', 'vulkan-drivers', 'gallium-d3d10umd')) {
    $arg = @($Args0 | Where-Object { $_ -is [string] -and $_.StartsWith("-D$k=") }) | Select-Object -Last 1
    if ($null -eq $arg -or -not $Have.ContainsKey($k)) { continue }
    $want = ConvertTo-ProfileText $arg.Substring($k.Length + 3)
    $got = ConvertTo-ProfileText $Have[$k]
    if ($want -ne $got) { $diff += "$k 存 '$got'，本次 '$want'" }
  }
  return ,$diff
}
$ProfileStored = @{}
$ProfileIntro = Join-Path $BuildDir 'meson-info\intro-buildoptions.json'
if (Test-Path $ProfileIntro) {
  try {
    foreach ($o in (Get-Content -LiteralPath $ProfileIntro -Raw | ConvertFrom-Json)) { $ProfileStored[$o.name] = $o.value }
  } catch { $ProfileStored = @{} }
}
$ProfileDiff = Get-ProfileMismatch $ProfileArgs $ProfileStored
if ($ProfileDiff.Count -gt 0) {
  Fail ("构建目录 $BuildDir 是别的档配置的（$($ProfileDiff -join '；')），本次的 -D 会把它改写成本档：去掉 -BuildDir " +
        '用本档的缺省目录，或另给一个目录；产品用户态驱动用 mesa\x4-panfrost.ps1 -D3d10umd 编。确要把这个目录改成本档时' +
        '先手工删掉它')
}

# ---- 1. 架构相关 --------------------------------------------------------------------------------------------------
switch ($Arch) {
  'x64' {
    $VcVarsArg   = 'x64'
    $MachineArgs = @('--native-file', (Join-Path $MesaRoot 'cross\win-x64-clangcl.ini'))
    if ($Hmft) {
      # hmft 档用 MSVC（理由见 .DESCRIPTION 的 -Hmft 段）：cl、link、lib、rc 取 vcvarsall x64 的 PATH。
      $HmftNative = Join-Path $MesaRoot 'cross\win-x64-msvc.ini'
      if (-not (Test-Path $HmftNative)) { Fail "缺 $HmftNative" }
      $MachineArgs = @('--native-file', $HmftNative)
    }
  }
  'x86' {
    # hmft 档用 MSVC（理由见 .DESCRIPTION 的 -Hmft 段）：vcvarsall x64_x86 把 Hostx64\x86 的 cl、link、lib
    # 放进 PATH，cross\i686-msvc.txt 按名字取到它们；32 位的 MFT 由 32 位进程直接装载（不经 ARM64X 垫片）。
    # 交叉文件 needs_exe_wrapper = false，32 位程序在 x64 电脑上直接运行（-Hmft 档不编 mesa 单测）。
    $VcVarsArg   = 'x64_x86'
    $CrossFile   = Join-Path $MesaRoot $(if ($Hmft) { 'cross\i686-msvc.txt' } else { 'cross\i686-clangcl.txt' })
    $BuildNative = Join-Path $MesaRoot $(if ($Hmft) { 'cross\build-x64-msvc.txt' } else { 'cross\build-x64-clangcl.txt' })
    $MachineArgs = @('--cross-file', $CrossFile, '--native-file', $BuildNative)
    foreach ($f in @($CrossFile, $BuildNative)) { if (-not (Test-Path $f)) { Fail "Missing build configuration: $f" } }
    # x86 的交叉配置 needs_exe_wrapper = false，32 位程序在 x64 电脑上直接运行，-Test 可用
    # （d3d12 套件在 x86 档登记；其它套件按各自的架构条件登记）。
  }
  'arm64' {
    # x64 主机 → ARM64 交叉：
    #   * vcvarsall 'x64_arm64'：INCLUDE 与架构无关，LIB 指向 MSVC/SDK 的 arm64 库；
    #   * 交叉文件 cross/aarch64-clangcl.txt：clang-cl --target=aarch64-pc-windows-msvc、lld-link、llvm-lib、llvm-rc，
    #     编译参数与 x64 native file 相同，CRT 用"混合 CRT"（/MT + ucrt.lib：只依赖系统的 UCRT，不依赖 VCRUNTIME140）；
    #   * native file cross/build-x64-clangcl.txt：build 机（x64）编译器 + x64 /LIBPATH，只为过 meson 的探测；
    #   * -Test 在 ARM64 上不能跑（needs_exe_wrapper），单元测试留到板上。
    #   * hmft 档改用 MSVC（理由见 .DESCRIPTION 的 -Hmft 段）：cross\aarch64-msvc.txt 取 PATH 上 Hostx64\arm64 的
    #     cl / link / lib，cross\build-x64-msvc.txt 用全路径取 Hostx64\x64 的 cl / link 与 x64 /LIBPATH。
    $VcVarsArg   = 'x64_arm64'
    $CrossFile   = Join-Path $MesaRoot $(if ($Hmft) { 'cross\aarch64-msvc.txt' } else { 'cross\aarch64-clangcl.txt' })
    $BuildNative = Join-Path $MesaRoot $(if ($Hmft) { 'cross\build-x64-msvc.txt' } else { 'cross\build-x64-clangcl.txt' })
    $MachineArgs = @('--cross-file', $CrossFile, '--native-file', $BuildNative)
    foreach ($f in @($CrossFile, $BuildNative)) { if (-not (Test-Path $f)) { Fail "缺 $f" } }
    if ($Test) {
      Fail 'ARM64 产物不能在 x64 主机上跑测试（-Test 只用于 -Arch x64）'
    }
  }
}

# ---- 2. 环境：VS 开发者环境 + Python 用户 Scripts（meson/ninja 在那里，不在 PATH） ----------------------------------
if (-not (Test-Path $VcVars)) { Fail "找不到 $VcVars" }
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
Merge-DuplicateEnvironment
$envLines = & cmd.exe /d /c "`"$VcVars`" $VcVarsArg >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Fail "vcvarsall $VcVarsArg 失败" }
foreach ($line in $envLines) {
  if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
}
$PyScripts = (& python -c "import sysconfig; print(sysconfig.get_path('scripts', 'nt_user'))").Trim()
if (-not (Test-Path (Join-Path $PyScripts 'meson.exe'))) { Fail "在 $PyScripts 找不到 meson.exe（pip install --user meson）" }
$env:PATH = "$PyScripts;$env:PATH"

# ---- 2b. GL / d3d10umd / hmft 档：win_flex / win_bison ------------------------------------------------------------
# 开 OpenGL / gallium 后 needs_flex_bison（mesa meson.build 的 with_any_opengl or ... or with_gallium），
# mesa 在 Windows 上优先找 win_flex / win_bison（meson.build 的查找顺序）。winflexbison 已获用户批准装在
# C:\winflexbison（用户 PATH 有；这里显式补一遍，覆盖从脚本/任务计划等不加载用户 PATH 的起跑方式）。
# setup 与 compile 都要它在 PATH（scanner 生成发生在编译期）。d3d10umd 档 -Dgallium-drivers=softpipe、
# hmft 档 -Dgallium-drivers=d3d12 都使 with_gallium = true，同样触发。
if ($Gl -or $D3d10umd -or $Hmft -or $Tests) {
  if (-not (Test-Path 'C:\winflexbison\win_flex.exe')) { Fail 'GL / d3d10umd / hmft 档需要 win_flex / win_bison（C:\winflexbison），未找到' }
  $env:Path += ';C:\winflexbison'
}

# ---- 2b'. hmft 档：tracewpp 必须在 PATH（WDK 10.0.26100 的 x64 工具目录） -------------------------------------------
# 上游前端用 WDK 的 tracewpp 预处理 WPP 跟踪宏（frontends\mediafoundation\meson.build，
# custom_target 直接以 'tracewpp' 作命令），meson compile 在本进程环境下运行它。vcvarsall 把
# Windows Kits 的 bin\10.0.26100.0\x64 放进 PATH，因此这里仅核对一次：找不到时停止，并写出期望的路径。
if ($Hmft) {
  $TraceWpp = Get-Command tracewpp -ErrorAction SilentlyContinue
  if (-not $TraceWpp) {
    Fail 'hmft 档需要 WDK 的 tracewpp，PATH 里没有；期望在 C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\tracewpp.exe（vcvarsall 应把它放进 PATH）'
  }
  Write-Host "== tracewpp：$($TraceWpp.Source)"
}

# ---- 2d. d3d10umd / d3d12 档：WDK 头进 INCLUDE（D12-LOAD-BUILD） ----------------------------------------------
# d3d10umd 前端要 <d3d10umddi.h>（连带 d3dumddi.h、d3dkmddi.h、d3d1xTokenizedProgramFormat.hpp），D3D12 前端要
# <d3d12umddi.h>（连带 d3d10umddi.h），普通 SDK 没有，WDK 才有（targets/d3d10umd/README.md）。
# 不拷进 mesa 树（只许改 d3d10umd 两个目录）：把 NuGet 包根（环境变量 RK3588GPU_NUGET_ROOT，不设时仓库相邻的
# ..\if_re\packages，见本段末的 $NugetRoot）的 WDK NuGet 包 Include 的 um\
# 与 shared\ 前插进 INCLUDE（tools\build.ps1 的同一包引用方式）。两个架构的包里头逐字节相同（已 diff），x64
# 包两架构共用。clang-cl 按 INCLUDE 搜索（与 /I 等价路径，且在 -I 之后）；WDK 这几个头 SDK 里不存在，不会遮
# 蔽 SDK 同名头。setup 与 compile 都在本进程环境下跑，都能看到。
#
# 两档取的版本不同：
#   -D3d10umd：WDK 10.0.26100.6584 的 um\、shared\（两段）。
#   -D3d12   ：WDK 10.0.28000.2526 的 um\、shared\，另加 Windows SDK 10.0.28000.2526 的 um\、shared\，四段
#              顺序是"SDK 28000 的 um、shared，再 WDK 28000 的 um、shared"。要 SDK 28000 的原因：WDK 28000 的
#              shared\d3dkmddi.h 用 D3DDDI_CREATEHWQUEUEFORUSERMODESUBMISSION_FLAGS 与 D3DDDI_UMS_PDD_SIZE
#              这两个定义在 WDK 28000 包里没有（WDK 包不带 d3dukmdt.h），
#              SDK 26100 里也没有；SDK 28000 的 shared\d3dukmdt.h 才有。SDK 段的四个头与
#              WDK 段同版本，避免 WDK 头按旧 SDK 的类型与常量展开。SDK 28000 的 shared 里没有 d3dkmddi.h，
#              不遮蔽 WDK 的。
#
# 头路径另写进构建目录的 rk-wdk-include.txt：INCLUDE 不在 meson 的构建选项里，已配置的目录不会因换头而重新
# 生成 build.ninja，ninja 仍按旧头编译。因此第 3 步 setup 那一处读到标记与本次不同时运行一次 --reconfigure。
$NugetRoot = if ($env:RK3588GPU_NUGET_ROOT) { [System.IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { Join-Path (Split-Path (Split-Path $MesaRoot -Parent) -Parent) 'if_re\packages' }
$WdkInc = $null
$WdkSdkInc = $null
$WdkDirs = @()
if ($D3d10umd -or $Tests) {
  $WdkInc = Join-Path $NugetRoot 'Microsoft.Windows.WDK.x64.10.0.26100.6584\c\Include\10.0.26100.0'
} elseif ($D3d12) {
  $WdkSdkInc = Join-Path $NugetRoot 'Microsoft.Windows.SDK.CPP.10.0.28000.2526\c\Include\10.0.28000.0'
  $WdkInc    = Join-Path $NugetRoot 'Microsoft.Windows.WDK.ARM64.10.0.28000.2526\c\Include\10.0.28000.0'
}
if ($WdkInc) {
  if ($WdkSdkInc) {
    foreach ($d in @((Join-Path $WdkSdkInc 'um'), (Join-Path $WdkSdkInc 'shared'))) {
      if (-not (Test-Path $d)) {
        Fail "缺 Windows SDK 头目录 $d（-D3d12 档要 Windows SDK 10.0.28000.2526：WDK 28000 的 shared\d3dkmddi.h 依赖它的 shared\d3dukmdt.h）"
      }
      $WdkDirs += $d
    }
  }
  foreach ($d in @((Join-Path $WdkInc 'um'), (Join-Path $WdkInc 'shared'))) {
    if (-not (Test-Path $d)) { Fail "缺 WDK 头目录 $d" }
    $WdkDirs += $d
  }
  $env:INCLUDE = "$($WdkDirs -join ';');$env:INCLUDE"
  if ($WdkSdkInc) {
    Write-Host "== WDK 头（-D3d12）：WDK 10.0.28000.2526 + Windows SDK 10.0.28000.2526"
  } else {
    Write-Host "== WDK 头（-D3d10umd / -Tests）：WDK 10.0.26100.6584"
  }
  Write-Host "== INCLUDE 前插 WDK 头：$($WdkDirs -join ' ; ')"
  # 标记文件的内容就是这次前插的目录表（分号分隔、顺序有意义）。目录里存的值与本次不同（或目录早于本标记）
  # 时，第 3 步 setup 那一处要重新配置一次。
  $WdkMarkerFile = Join-Path $BuildDir 'rk-wdk-include.txt'
  $WdkMarkerValue = $WdkDirs -join ';'
  $WdkStored = $null
  if (Test-Path $WdkMarkerFile) {
    $WdkStored = (Get-Content -LiteralPath $WdkMarkerFile -Raw).Trim()
  }
  $WdkFlip = ($WdkStored -ne $WdkMarkerValue)
} else {
  $WdkMarkerFile = $null
  $WdkFlip = $false
}

# ---- 2e. 可选的 sccache 编译缓存（环境变量 RK_SCCACHE 或 GPUWIN_SCCACHE=1） -----------------------------------------
# 用环境变量而不用开关：生成驱动包的脚本与各工作树的调用命令不必改，在外层设一次即对 build.ps1 与 build-opencl.ps1 两份
# 脚本都生效；不设时本段不做任何事。
# 接入方式：把 sccache.exe 的完整路径作为编译器命令的第一个元素写进机器文件，meson 把整条命令当作编译器，探测
# 编译器时 sccache 把非编译调用原样转给 clang-cl 或 cl，探测结果不变，之后每条编译命令都以 sccache.exe 开头。
# 不用 meson 的编译器缓存写法（第一个元素写名字 'sccache'）：meson 1.12 识别出 clang-cl 后构造编译器对象时不传
# 编译器缓存，'sccache' 被去掉而不生效（mesonbuild\compilers\detect.py 的 _detect_c_or_cpp_compiler 中
# 'CL.EXE COMPATIBILITY' 一支）。CC、CXX 环境变量不能用：机器文件写了 c、cpp 时 meson 不读它们。
# mesa\cross\ 下的机器文件由各工作树共用，因此不改原文件，而是复制一份到构建目录的 meson-private\，只改
# [binaries] 的 c、cpp 两项。放在 meson-private\ 且以 .ini 结尾，
# 是因为 meson setup --wipe（-Clean）删除构建目录里的全部内容，只保留并恢复 meson-private\*.ini
# （mesonbuild\msetup.py 的 MesonApp.__init__）。
# 调试信息：meson 对 clang-cl 与 cl 在带调试信息时给 /Z7（mesonbuild\compilers\mixins\visualstudio.py 的
# get_debug_args），调试信息写进 .obj，sccache 可以缓存；/Zi 写共用的 .pdb，sccache 不缓存。编译命令里另有 /Fd，
# 没有 /Zi 时 sccache 不理会它（sccache 源码 src\compiler\msvc.rs）。因此不改调试信息格式。
# 限制：meson 只在第一次配置时登记机器文件与编译器命令（含 sccache 的完整路径），已配置的目录在开与不开之间切换、
# 或换用另一个 sccache.exe 时要加 -Clean。
# GPUWIN_SCCACHE=1 是各槽位共用的写法：不必写出 sccache.exe 的路径，按工作区的固定位置查找，上限与 test\hostcl.ps1
# 相同（20 GB）；找不到时只打印一行 INFO 并照常构建，不因缺少缓存工具而停。RK_SCCACHE 已设时以它为准。
# 优先取 RK_SCCACHE；否则未显式禁用（GPUWIN_SCCACHE=0）时自动探测工作区自带的编译缓存：
# GPUWIN_CCACHE=1 选用 tools-ext\ccache\ 下的 ccache.exe，否则选用 tools-ext\sccache\ 下的 sccache.exe（上限 50 GB）。
# 仅对新建或 -Clean 的构建目录自动开启；已配置且未用缓存的旧目录在未显式设环境变量时保持原状并打印提示，避免破坏现有增量目录。
$SccacheExplicit = [bool]($env:RK_SCCACHE -or $env:GPUWIN_SCCACHE -eq '1' -or $env:GPUWIN_CCACHE -eq '1')
$SccacheTag = '\meson-private\sccache-'
$ExistingCmdLine = Join-Path $BuildDir 'meson-private\cmd_line.txt'
$ExistingCmdNorm = if (Test-Path -LiteralPath $ExistingCmdLine) {
  [System.IO.File]::ReadAllText($ExistingCmdLine).Replace('/', '\').Replace('\\', '\')
} else { '' }
$ExistingNoCache = (-not $Clean) -and ($ExistingCmdNorm.Length -gt 0) -and (-not $ExistingCmdNorm.Contains($SccacheTag))
$wsRoot = [System.IO.Path]::GetFullPath((Join-Path $MesaRoot '..\..'))
$SccacheExe = $env:RK_SCCACHE
$SccacheSize = '50G'
if (-not $SccacheExe -and $env:GPUWIN_CCACHE -eq '1') {
  $ccHome = Join-Path $wsRoot 'tools-ext\ccache'
  $found = Get-ChildItem -LiteralPath $ccHome -Filter 'ccache.exe' -File -Recurse -Depth 3 -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($found) {
    $SccacheExe = $found.FullName
    if (-not $env:CCACHE_DIR) { $env:CCACHE_DIR = Join-Path $wsRoot 'cache\ccache' }
    if (-not $env:CCACHE_MAXSIZE) { $env:CCACHE_MAXSIZE = '50G' }
  } else {
    Write-Host "INFO: GPUWIN_CCACHE=1 but no ccache.exe under $ccHome; falling back to sccache"
  }
}
if (-not $SccacheExe -and $env:GPUWIN_SCCACHE -ne '0') {
  if (-not $SccacheExplicit -and $ExistingNoCache) {
    Write-Host "INFO: existing build dir configured without sccache; run once with -Clean (or set GPUWIN_SCCACHE=1 -Clean) to enable shared cache"
  } else {
    $SccacheHome = Join-Path $wsRoot 'tools-ext\sccache\0.20.1'
    $found = Get-ChildItem -LiteralPath $SccacheHome -Filter 'sccache.exe' -File -Recurse -Depth 2 -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($found) {
      $SccacheExe = $found.FullName
    } else {
      $pathCmd = Get-Command sccache -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
      if ($pathCmd) {
        $SccacheExe = $pathCmd.Source
      } else {
        Write-Host "INFO: sccache not found (not in PATH or $SccacheHome); building without sccache"
      }
    }
  }
}
$wsCacheDir = Join-Path $wsRoot 'cache\sccache'
$wsSccacheRoot = Join-Path $wsRoot 'tools-ext\sccache'
$SccacheDir = if ($env:SCCACHE_DIR) {
  [System.IO.Path]::GetFullPath($env:SCCACHE_DIR)
} elseif ($SccacheExe -and $SccacheExe.StartsWith($wsSccacheRoot, [System.StringComparison]::OrdinalIgnoreCase) -and (Test-Path -LiteralPath $wsCacheDir -PathType Container)) {
  $wsCacheDir
} elseif ($env:LOCALAPPDATA) {
  Join-Path $env:LOCALAPPDATA 'rk3588gpu\sccache'
} else {
  Join-Path ([System.IO.Path]::GetTempPath()) 'rk3588gpu\sccache'
}
# 把一份机器文件复制到 $Dir，[binaries] 里 c、cpp 两项的命令最前插入 $Exe，返回副本路径；没有这两项的文件原样
# 返回。机器文件的值要求写在一行里，带行尾注释或数组跨行的写法无法可靠改写，遇到时停止。
function Get-SccacheMachineFile([string] $Source, [string] $Dir, [string] $Exe) {
  $exeLit = "'" + $Exe.Replace('\', '/') + "'"
  $lines = [System.IO.File]::ReadAllText($Source) -split "`r?`n"
  $section = ''
  $wrapped = 0
  for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match '^\s*\[([^\]]+)\]\s*$') { $section = $Matches[1].Trim(); continue }
    if ($section -ne 'binaries' -or $lines[$i] -notmatch '^(\s*(?:c|cpp)\s*=\s*)(\S.*?)\s*$') { continue }
    $head = $Matches[1]
    $value = $Matches[2]
    if ($value.Contains('#') -or ($value.StartsWith('[') -and -not $value.EndsWith(']'))) {
      Fail "sccache: cannot rewrite line $($i + 1) of $Source (value must be on one line without a trailing comment): $($lines[$i])"
    }
    $value = if ($value.StartsWith('[')) { "[$exeLit, " + $value.Substring(1) } else { "[$exeLit, $value]" }
    $lines[$i] = $head + $value
    $wrapped++
  }
  if ($wrapped -eq 0) { return $Source }
  $out = Join-Path $Dir ('sccache-' + (Split-Path $Source -Leaf) + '.ini')
  $text = ($lines -join "`n")
  # 内容不变时不重写：机器文件是 build.ninja 的重新生成依赖，改写时间会使 ninja 重新运行 meson。
  if (-not (Test-Path -LiteralPath $out) -or [System.IO.File]::ReadAllText($out) -cne $text) {
    [System.IO.File]::WriteAllText($out, $text, (New-Object System.Text.UTF8Encoding($false)))
  }
  return $out
}
if ($SccacheExe) {
  $cacheLeaf = (Split-Path $SccacheExe -Leaf).ToLowerInvariant()
  if (-not (Test-Path -LiteralPath $SccacheExe -PathType Leaf) -or ($cacheLeaf -notin @('sccache.exe', 'ccache.exe'))) {
    Fail "RK_SCCACHE must be the full path of an existing sccache.exe or ccache.exe (got '$SccacheExe')"
  }
  $SccacheExe = [System.IO.Path]::GetFullPath($SccacheExe)
  # 路径写进机器文件的单引号字符串，含单引号时无法表示。
  if ($SccacheExe.Contains("'")) { Fail "RK_SCCACHE path must not contain a single quote: $SccacheExe" }
  $DerivedDir = Join-Path $BuildDir 'meson-private'
  New-Item -ItemType Directory -Force $DerivedDir | Out-Null
  for ($i = 1; $i -lt $MachineArgs.Count; $i += 2) { $MachineArgs[$i] = Get-SccacheMachineFile $MachineArgs[$i] $DerivedDir $SccacheExe }
  if ($cacheLeaf -eq 'ccache.exe') {
    if ($env:CCACHE_DIR) { New-Item -ItemType Directory -Force $env:CCACHE_DIR | Out-Null }
    Write-Host "ccache: on ($SccacheExe, dir $($env:CCACHE_DIR))"
  } else {
    # sccache 服务进程在第一次编译时启动，从启动它的进程继承这两个变量；之后的编译沿用同一服务进程。
    $env:SCCACHE_DIR = $SccacheDir
    $env:SCCACHE_CACHE_SIZE = $SccacheSize
    New-Item -ItemType Directory -Force $SccacheDir | Out-Null
    # 已经运行的服务进程（例如别的构建先启动的）用它自己的缓存目录；不是本目录时停止，免得缓存写到别处。
    $stats = & $SccacheExe --show-stats 2>&1
    if ($LASTEXITCODE -ne 0) { Fail "sccache --show-stats failed: $($stats -join ' ')" }
    $loc = @($stats | Where-Object { "$_" -match '^Cache location' }) | Select-Object -First 1
    if ("$loc".Replace('\\', '\') -notlike "*$SccacheDir*") {
      Fail "sccache server is already running with '$loc', expected $SccacheDir; stop it with '$SccacheExe --stop-server' and rerun"
    }
    Write-Host "sccache: on ($SccacheExe, dir $SccacheDir)"
  }
}

# ---- 3. meson setup -----------------------------------------------------------------------------------------------
$SetupArgs = @(
  'setup', $BuildDir, $Src
  $MachineArgs
  $BuildTypeArgs
  '-Dplatforms=windows'
  $ProfileArgs
  '-Dopengl=false', '-Dgles1=disabled', '-Dgles2=disabled', '-Degl=disabled', '-Dgbm=disabled', '-Dglx=disabled'
  '-Dllvm=disabled', '-Dmesa-clc=system', '-Dprecomp-compiler=system'
  '-Dshader-cache=enabled', '-Dzlib=enabled', '-Dzstd=disabled', '-Dexpat=disabled', '-Dxmlconfig=disabled'
  '-Dvalgrind=disabled', '-Dlibunwind=disabled', '-Dperfetto=false', '-Dbuild-tests=true'
  '-Dvulkan-layers=', '-Dtools=', '-Dvideo-codecs=', '-Dgallium-va=disabled'
  '-Dmicrosoft-clc=disabled', '-Dspirv-to-dxil=false', '-Dspirv-tools=disabled'
  '-Dpanthor-win=enabled', "-Dpan-precomp-dir=$Pregen", "-Dpanthor-win-shim-dir=$WinshimDir"
)
if ($Gl) {
  # GL 档：vulkan-drivers= 空 + panthor-win=disabled → HAVE_LIBDRM 不定义，zink 走上游
  # Windows 口径；gallium-drivers=zink + opengl=true 出 libgallium_wgl.dll（gallium-wgl-dll-name 缺省名）+ 薄壳
  # opengl32.dll。不传 pan-precomp-dir / panthor-win-shim-dir（这两个选项只服务 panfrost/PanVK）；mesa-clc 用
  # 缺省 auto（见 .DESCRIPTION -Gl 段）；其余沿用主档。
  $SetupArgs = @(
    'setup', $BuildDir, $Src
    $MachineArgs
    $BuildTypeArgs
    '-Dplatforms=windows'
    $ProfileArgs
    '-Dopengl=true'
    '-Dgles1=disabled', '-Dgles2=disabled', '-Degl=disabled', '-Dgbm=disabled', '-Dglx=disabled'
    '-Dllvm=disabled', '-Dmesa-clc=auto', '-Dprecomp-compiler=system'
    '-Dshader-cache=enabled', '-Dzlib=enabled', '-Dzstd=disabled', '-Dexpat=disabled', '-Dxmlconfig=disabled'
    '-Dvalgrind=disabled', '-Dlibunwind=disabled', '-Dperfetto=false', '-Dbuild-tests=true'
    '-Dvulkan-layers=', '-Dtools=', '-Dvideo-codecs=', '-Dgallium-va=disabled'
    '-Dmicrosoft-clc=disabled', '-Dspirv-to-dxil=false', '-Dspirv-tools=disabled'
    '-Dpanthor-win=disabled'
  )
}
if ($D3d10umd) {
  # d3d10umd 档：GL 档的口径（vulkan 空、panthor-win=disabled、mesa-clc=auto）换成
  # -Dgallium-drivers=softpipe -Dgallium-d3d10umd=true -Dopengl=false——meson 要求 d3d10umd 配 swrast（根
  # meson.build），softpipe 就够（llvmpipe 要 LLVM）；targets/d3d10umd 的 d3d10_gdi.c 缺省就回落
  # softpipe。build-tests=false：不需要 mesa 单元测试，压构建时间。WDK 头已在 2d 段进 INCLUDE。
  $SetupArgs = @(
    'setup', $BuildDir, $Src
    $MachineArgs
    $BuildTypeArgs
    '-Dplatforms=windows'
    $ProfileArgs
    '-Dopengl=false'
    '-Dgles1=disabled', '-Dgles2=disabled', '-Degl=disabled', '-Dgbm=disabled', '-Dglx=disabled'
    '-Dllvm=disabled', '-Dmesa-clc=auto', '-Dprecomp-compiler=system'
    '-Dshader-cache=disabled', '-Dzlib=disabled', '-Dzstd=disabled', '-Dexpat=disabled', '-Dxmlconfig=disabled'
    '-Dvalgrind=disabled', '-Dlibunwind=disabled', '-Dperfetto=false', '-Dbuild-tests=false'
    '-Dvulkan-layers=', '-Dtools=', '-Dvideo-codecs=', '-Dgallium-va=disabled'
    '-Dmicrosoft-clc=disabled', '-Dspirv-to-dxil=false', '-Dspirv-tools=disabled'
    '-Dpanthor-win=disabled'
  )
}
if ($Hmft) {
  # hmft 档：以 GL 档那一组为底（vulkan 空、panthor-win=disabled、mesa-clc=auto、不传 pan-precomp-dir
  # 与 panthor-win-shim-dir），gallium 换成 d3d12 的视频编码。mediafoundation-codecs 列出的编码必须同时在
  # video-codecs 里（frontends\mediafoundation\meson.build）。图形关闭、build-tests=false、
  # --buildtype=release、b_vscrt=mt 与 b_ndebug=true 的理由见 .DESCRIPTION 的 -Hmft 段。
  $SetupArgs = @(
    'setup', $BuildDir, $Src
    $MachineArgs
    '--buildtype=release', '-Db_ndebug=true', '-Db_vscrt=mt', '--wrap-mode=nodownload'
    '-Dplatforms=windows'
    $ProfileArgs
    '-Dopengl=false'
    '-Dgles1=disabled', '-Dgles2=disabled', '-Degl=disabled', '-Dgbm=disabled', '-Dglx=disabled'
    '-Dllvm=disabled', '-Dmesa-clc=auto', '-Dprecomp-compiler=system'
    '-Dshader-cache=disabled', '-Dzlib=disabled', '-Dzstd=disabled', '-Dexpat=disabled', '-Dxmlconfig=disabled'
    '-Dvalgrind=disabled', '-Dlibunwind=disabled', '-Dperfetto=false', '-Dbuild-tests=false'
    '-Dvulkan-layers=', '-Dtools=', '-Dvideo-codecs=h264enc,h265enc', '-Dgallium-va=disabled'
    '-Dmicrosoft-clc=disabled', '-Dspirv-to-dxil=false', '-Dspirv-tools=disabled'
    '-Dpanthor-win=disabled'
    '-Dgallium-d3d12-video=enabled', '-Dgallium-d3d12-graphics=disabled'
    '-Dgallium-mediafoundation=enabled', '-Dmediafoundation-codecs=h264enc,h265enc'
    '-Dmediafoundation-store-dll=false', '-Dgallium-mediafoundation-test=false'
    # c_args、cpp_args 只给 /wd4189：上游根 meson.build 对 MSVC 无条件加 /we4189（局部变量已初始化但不引用
    # 视为错误），关闭 assert 后只在 assert 里用到的变量即触发；上游对 gcc 一类编译器在 b_ndebug 时加
    # -Wno-unused-variable 与 /wd4189，对 MSVC 没有加，这里补上同一项。用户的 c_args 排在项目参数之后，
    # /wd4189 覆盖 /we4189。显式给出还使 meson setup --wipe 不再沿用构建目录 meson-private\cmd_line.txt
    # 里以前存过的 c_args。
    "-Dc_args=['/wd4189']", "-Dcpp_args=['/wd4189']"
  )
}
# -NoTests：主档与 GL 档的参数组里 build-tests 是 true，换成 false；-D3d10umd 与 -Hmft 两档本来就是 false。
# $TestsWanted 是本次要求的值，下面拿它与构建目录里存的值比较。
if ($NoTests) {
  $i = [array]::IndexOf($SetupArgs, '-Dbuild-tests=true')
  if ($i -ge 0) { $SetupArgs[$i] = '-Dbuild-tests=false' }
}
$TestsWanted = if ($SetupArgs -contains '-Dbuild-tests=false') { 'false' } else { 'true' }
# ---- 2c. GL 档 arm64：arm_neon.h 替身，压掉 ir.h 的 float16_t 冲突（实际编译时遇到的问题） ----------------
# clang 19 的 arm_neon.h 定义全局 typedef __fp16 float16_t（arm_vector_types.h），而 UCRT wchar.h（10.0.26100）
# 在 __clang__ && _M_ARM64 时无条件 include 它，还自带 15 个 NEON 内建（wmemchr/wcscmp 的内联实现）→ 与 mesa
# ir.h 的 `using float16_t = mesa::float16_t;`（half_float.h 的 struct）冲突：GLSL 编译器的 C++ 全编不过
# （x64 无 arm_neon.h，没这问题；上游 25.3 的 "namespace over float16_t" 只修了 half_float.h，ir.h 的全局
# using 在 26.0.8 仍把名字放回全局）。不改源码的解法：给 C++ 编译造一份 arm_neon.h 替身（本文件生成到
# build\gl-<arch>\shim\，属构建产物不进 git），用 -I 抢在 clang 资源目录之前：只定义 wchar.h 用到的
# 7 个向量类型 + 15 个内建（纯标量实现，结果同），**不定义全局 float16_t**，让 ir.h 的别名成为唯一定义。
# -D__ARM_NEON_H（整份跳过）不行：wchar.h 自己就要用那些内建。C 编译不受影响（blake3_neon.c、
# u_format_unpack_neon.c 等照用真 arm_neon.h）。
# 另一个 C++ 侧 NEON 消费者是 xxhash（zink_program_state.hpp 带进 zink_draw.cpp 等，aarch64 上选 NEON 路，
# 含 64×64→128 乘加这类不可标量手写的语义）：-DXXH_VECTOR=0 强制它走上游自带的标量回退（C 文件照走 NEON）。
# 已知边界：将来若 C++ 头直接用别的 NEON 内建（换 SDK、新驱动代码），要么扩替身要么另议；GL 档是测试/打包档。
$GlNeonShim = @'
#ifndef __ARM_NEON_H
#define __ARM_NEON_H

/*
 * Mesa 的 GL 档在 ARM64 clang-cl 上、C++ 对象用的 arm_neon.h 替身。
 * 由 mesa\build.ps1 生成到 build\gl-<arch>\shim\，经 -I 排在 clang 资源目录之前。
 * UCRT wchar.h 会 include <arm_neon.h>，并在内联的 wmemchr/wcscmp 里用到下面 15 个内建；
 * 真的 arm_neon.h 定义全局 typedef __fp16 float16_t，与 mesa ir.h 的
 * using float16_t = mesa::float16_t; 冲突。本替身提供同样的类型与内建（纯标量实现，结果相同），
 * 但不定义全局 float16_t。C 编译不经过它（只给 cpp_args），仍用真的 arm_neon.h。
 */

#include <stdint.h>
#include <string.h>

typedef struct { uint8_t  v[16]; } uint8x16_t;
typedef struct { uint8_t  v[8];  } uint8x8_t;
typedef struct { uint16_t v[8];  } uint16x8_t;
typedef struct { uint16_t v[4];  } uint16x4_t;
typedef struct { uint32_t v[2];  } uint32x2_t;
typedef struct { uint64_t v[1];  } uint64x1_t;
typedef struct { uint64_t v[2];  } uint64x2_t;

static inline uint16x8_t vdupq_n_u16(uint16_t a) { uint16x8_t r; for (int i = 0; i < 8; i++) r.v[i] = a; return r; }
static inline uint8x16_t vld1q_u8(const unsigned char *p) { uint8x16_t r; memcpy(r.v, p, 16); return r; }
static inline uint8x8_t  vld1_u8(const unsigned char *p)  { uint8x8_t  r; memcpy(r.v, p, 8);  return r; }
static inline uint16x8_t vreinterpretq_u16_u8(uint8x16_t a)  { uint16x8_t r; memcpy(&r, &a, 16); return r; }
static inline uint16x4_t vreinterpret_u16_u8(uint8x8_t a)    { uint16x4_t r; memcpy(&r, &a, 8);  return r; }
static inline uint64x1_t vreinterpret_u64_u8(uint8x8_t a)    { uint64x1_t r; memcpy(&r, &a, 8);  return r; }
static inline uint64x1_t vreinterpret_u64_u16(uint16x4_t a)  { uint64x1_t r; memcpy(&r, &a, 8);  return r; }
static inline uint32x2_t vreinterpret_u32_u8(uint8x8_t a)    { uint32x2_t r; memcpy(&r, &a, 8);  return r; }
static inline uint64x2_t vdupq_lane_u64(uint64x1_t a, int l) { uint64x2_t r; r.v[0] = r.v[1] = a.v[l]; return r; }
static inline uint16x8_t vreinterpretq_u16_u64(uint64x2_t a) { uint16x8_t r; memcpy(&r, &a, 16); return r; }
static inline uint16x8_t vceqq_u16(uint16x8_t a, uint16x8_t b) { uint16x8_t r; for (int i = 0; i < 8; i++) r.v[i] = a.v[i] == b.v[i] ? 0xFFFFu : 0u; return r; }
static inline uint8x8_t  vshrn_n_u16(uint16x8_t a, int n) { uint8x8_t r; for (int i = 0; i < 8; i++) r.v[i] = (uint8_t)(a.v[i] >> n); return r; }
static inline uint64_t   vget_lane_u64(uint64x1_t a, int l) { return a.v[l]; }
static inline uint32_t   vget_lane_u32(uint32x2_t a, int l) { return a.v[l]; }
static inline uint16x4_t veor_u16(uint16x4_t a, uint16x4_t b) { uint16x4_t r; for (int i = 0; i < 4; i++) r.v[i] = a.v[i] ^ b.v[i]; return r; }

#endif /* __ARM_NEON_H */
'@
if ($Gl -and $Arch -eq 'arm64') {
  # -Dcpp_args 命令行覆盖（优先级高于 cross file 的 [built-in options]；env CXXFLAGS 也会被 cross file 盖掉，
  # 不能用）。值要带上 cross\aarch64-clangcl.txt 的原值 /volatile:ms；-I 指向替身目录（build 输出，--wipe 会删，
  # 文件在 3b 段 setup 之后再写）；-DXXH_VECTOR=0 见 2c 头注（xxhash 的 C++ 侧走标量回退）。
  $GlShimDir = Join-Path $BuildDir 'shim'
  $SetupArgs += "-Dcpp_args=['/volatile:ms','-I$($GlShimDir.Replace('\', '/'))','-DXXH_VECTOR=0']"
}
# ---- 3a. 构建目录里存的选项值 ------------------------------------------------------------------------------------
# 已配置的目录（有 build.ninja）不再运行 meson setup，ninja 的 regenerate 只用目录里存的选项值，本次命令行上的
# -D 不会生效。3a-1 到 3a-5 因此先读目录 meson-info\intro-buildoptions.json 里存的值，与本次要求的值比较，不同
# （或目录早于该选项、没存过）时在取得构建名额之后改写。这里只读一次文件；目录没有配置或文件读不了时为空表。
$Stored = @{}
$StoredIntro = Join-Path $BuildDir 'meson-info\intro-buildoptions.json'
if (Test-Path $StoredIntro) {
  try {
    foreach ($o in (Get-Content -LiteralPath $StoredIntro -Raw | ConvertFrom-Json)) { $Stored[$o.name] = $o.value }
  } catch { $Stored = @{} }
}
function Format-Stored([string] $Name) {
  if ($Stored.ContainsKey($Name)) { "'$($Stored[$Name])'" } else { '<没存过>' }
}
# ---- 3a-0. 出包档与开发档的 buildtype / b_ndebug ---------------------------------------------------------------
# 已配置的目录只认目录里存的选项：本次 -Release（或 -Hmft）与目录里存的 buildtype/b_ndebug 不同时要显式改写，
# 否则增量编译继续按旧口径（开发档开着断言与 NIR 逐 pass 校验）。-Hmft 档的缺省就是 release + b_ndebug=true。
$ModeFlip = (($Stored.Count -gt 0) -and
  ((([string]$Stored['buildtype']).ToLowerInvariant() -ne $BuildTypeWanted) -or
   (([string]$Stored['b_ndebug']).ToLowerInvariant() -ne $NdebugWanted)))
# 两个路径按 Windows 的规则比较：取完整路径、去掉末尾的分隔符，再不分大小写比较。任一为空时视为不同。
function Test-SamePath($A, $B) {
  if ([string]::IsNullOrEmpty($A) -or [string]::IsNullOrEmpty($B)) { return $false }
  $na = [System.IO.Path]::GetFullPath([string]$A).TrimEnd('\', '/')
  $nb = [System.IO.Path]::GetFullPath([string]$B).TrimEnd('\', '/')
  return [string]::Equals($na, $nb, [System.StringComparison]::OrdinalIgnoreCase)
}
# 需要 meson setup --reconfigure 的原因，每项一行（选项、存的值、本次的值），在 --reconfigure 之前逐行打印。
$Reconfigure = @()

# ---- 3a-1. -D3d12 档：panfrost-d3d12 ------------------------------------------------------------------------------
# 主档参数只加选项一项，其余不变。本次要 true 就带上参数；目录里已是 true 而本次不带开关，就显式传 false（构建
# 结果与从没给过 -D3d12 的目录相同）。只对主档生效：其余三档没有 panfrost 驱动，目录里也不会存过这个选项。
if (-not $Gl -and -not $D3d10umd -and -not $Hmft) {
  $D3d12Stored = $Stored['panfrost-d3d12']
  if ($D3d12) {
    $SetupArgs += '-Dpanfrost-d3d12=true'
    if ($D3d12Stored -ne $true) { $Reconfigure += "panfrost-d3d12 存 $(Format-Stored 'panfrost-d3d12')，本次要求 true" }
  } elseif ($D3d12Stored -eq $true) {
    $SetupArgs += '-Dpanfrost-d3d12=false'
    $Reconfigure += "panfrost-d3d12 存 'True'，本次要求 false"
  }
}
# ---- 3a-2. 按工作树取的路径：pan-precomp-dir、panthor-win-shim-dir ------------------------------------------------
# 这两项指向运行本脚本的工作树的 mesa\pregen 与 mesa\winshim。同一构建目录先后由不同工作树的 build.ps1 构建时，
# 目录里存的是先配置它的那棵工作树的路径；不改写就会用另一棵树的预编译产物与头替身编译，表现为本树新加的预编译
# 符号找不到。主档总是传这两项，已配置的目录里一定存过，因此用 --reconfigure 改写。其余三档不传这两项。
if (-not $Gl -and -not $D3d10umd -and -not $Hmft -and $Stored.Count -gt 0) {
  foreach ($p in @(@('pan-precomp-dir', $Pregen), @('panthor-win-shim-dir', $WinshimDir))) {
    if (-not (Test-SamePath $Stored[$p[0]] $p[1])) {
      $Reconfigure += "$($p[0]) 存 $(Format-Stored $p[0])，本次要求 '$($p[1])'"
    }
  }
}
# ---- 3a-2b. WDK 头的前插目录（第 2d 步算出的 WdkFlip） ---------------------------------------------------------
# INCLUDE 不在 meson 的构建选项里，换头不会使已配置的目录重新生成 build.ninja，因此标记与本次不同时也要 --reconfigure。
if ($WdkFlip) {
  $Reconfigure += "WDK 头存 $(if ($null -eq $WdkStored) { '<没存过>' } else { "'$WdkStored'" })，本次要求 '$WdkMarkerValue'"
}
# ---- 3a-3. 机器文件（--cross-file、--native-file） -------------------------------------------------------------
# 机器文件同样按工作树取（mesa\cross\），登记在构建目录 meson-private\cmd_line.txt 的 [properties] 一节。meson
# 只在第一次 setup 时登记机器文件，--reconfigure 与 meson configure 都不改登记的路径，只有 --wipe（-Clean）重新
# 登记。登记的路径与本次不同时：两份内容相同则沿用并打印一行；内容不同或登记的文件已不存在时停止，要求 -Clean。
# 比较内容时忽略行尾：两份按文本读入，CRLF 与 CR 统一成 LF 后再比，只差行尾的视为相同。原因：仓库设置
# core.autocrlf=true 时，同一提交检出到不同工作树，机器文件的行尾可能一份是 LF、一份是 CRLF，meson 解析时
# 两者等价。
function Test-SameTextIgnoringEol([string] $A, [string] $B) {
  $ta = [System.IO.File]::ReadAllText($A) -replace "`r`n?", "`n"
  $tb = [System.IO.File]::ReadAllText($B) -replace "`r`n?", "`n"
  return $ta -ceq $tb
}
$CmdLineFile = Join-Path $BuildDir 'meson-private\cmd_line.txt'
if (-not $Clean -and (Test-Path $CmdLineFile)) {
  $want = @{ cross_file = @(); native_file = @() }
  for ($i = 0; $i -lt $MachineArgs.Count; $i += 2) {
    $want[$MachineArgs[$i].TrimStart('-').Replace('-', '_')] += $MachineArgs[$i + 1]
  }
  $have = @{ cross_file = @(); native_file = @() }
  foreach ($line in (Get-Content -LiteralPath $CmdLineFile)) {
    if ($line -match '^(cross_file|native_file)\s*=\s*(.*)$') {
      # 值是 Python 的字符串列表写法，例如 ['F:\\a\\b.txt']。
      $kind = $Matches[1]
      $have[$kind] = @([regex]::Matches($Matches[2], "'((?:[^'\\]|\\.)*)'") | ForEach-Object { $_.Groups[1].Value.Replace('\\', '\') })
    }
  }
  # 开不开 sccache 由登记的机器文件决定（见 2e 段）。与本次不一致时，下面的逐份比较也会停止，这里先写出具体原因。
  $haveSccache = @($have.cross_file + $have.native_file | Where-Object { $_ -like "*$SccacheTag*" }).Count -gt 0
  $wantSccache = @($want.cross_file + $want.native_file | Where-Object { $_ -like "*$SccacheTag*" }).Count -gt 0
  if ($haveSccache -ne $wantSccache) {
    Fail "build directory was configured with sccache $(if ($haveSccache) { 'on' } else { 'off' }) but sccache is $(if ($wantSccache) { 'on' } else { 'off' }) now (RK_SCCACHE or GPUWIN_SCCACHE=1); meson keeps the compiler command from the first setup, add -Clean to switch"
  }
  foreach ($kind in @('cross_file', 'native_file')) {
    for ($i = 0; $i -lt [Math]::Max($want[$kind].Count, $have[$kind].Count); $i++) {
      $w = $want[$kind][$i]
      $h = $have[$kind][$i]
      if (Test-SamePath $w $h) { continue }
      if ($w -and $h -and (Test-Path -LiteralPath $h) -and
          (Test-SameTextIgnoringEol $w $h)) {
        Write-Host "== 构建目录登记的 $kind 是 $h，与本次的 $w 内容相同，沿用"
        continue
      }
      Fail "构建目录登记的 $kind 是 '$h'，本次是 '$w'：两份内容不同或登记的文件已不存在，meson 不在 --reconfigure 时换机器文件，请加 -Clean 重新配置"
    }
  }
}
# ---- 3a-4. -DriverDir：共享契约头目录（rk3588gpu-driver-dir） ------------------------------------------------
# 新建目录时随 SetupArgs 传入。存的值不同（或目录早于本选项、没存过）时在下面用 meson configure 只改这一项，
# 其余存的选项不动。用 meson configure 而不用 meson setup --reconfigure：后者先按目录里存的选项表核命令行的
# -D，没存过的选项报 Unknown option；前者先重读 meson.options。改完之后的编译由 ninja 在本进程的环境里重新生成。
$DrvArgs = @()
$DrvFlip = $false
if ($DriverDir -ne '') {
  $DriverDir = [System.IO.Path]::GetFullPath($DriverDir, (Get-Location).Path)
  if (-not (Test-Path (Join-Path $DriverDir 'rk3588gpu_wddm.h'))) { Fail "-DriverDir $DriverDir 里没有 rk3588gpu_wddm.h" }
  $DrvArgs = @("-Drk3588gpu-driver-dir=$DriverDir")
  $SetupArgs += $DrvArgs
  $DrvFlip = -not (Test-SamePath $Stored['rk3588gpu-driver-dir'] $DriverDir)
}
# ---- 3a-5. shader-cache 与 zlib ----------------------------------------------------------------------------------
# Windows 上的磁盘着色器缓存要求开启 shader-cache 并带一个压缩库，主档与 GL 档因此把这两项写成 enabled。
# 任一存的不是 enabled（或目录早于这两项、没存过）时，在下面运行一次 meson configure 只改这两项，其余存的选项
# 不动，理由同 3a-4。-D3d10umd 与 -Hmft 两档不开盘上缓存，setup 参数仍是 disabled，不参与这一段。
$CompressionFlip = $false
if (-not $D3d10umd -and -not $Hmft) {
  $CompressionFlip = ($Stored['shader-cache'] -ne 'enabled' -or $Stored['zlib'] -ne 'enabled')
  $CompressionArgs = @('-Dshader-cache=enabled', '-Dzlib=enabled')
}
# ---- 3a-6. build-tests（-NoTests） -------------------------------------------------------------------------------
# 存的值与本次要求的不同时，在下面运行一次 meson configure 只改这一项，理由同 3a-4。不给 -NoTests 时本次要求
# true（-D3d10umd 与 -Hmft 两档为 false），因此存 true 的旧目录不改，用过 -NoTests 的目录改回 true。
# intro-buildoptions.json 里这一项是 JSON 布尔值，转成小写字符串再比较。
$TestsFlip = ($Stored.Count -gt 0 -and ([string]$Stored['build-tests']).ToLowerInvariant() -ne $TestsWanted)
# ---- 3a-7. panfrost-v10-only（RK3588 仅为 Valhall v10，裁掉 v6/v7/v12/v13） ----------------------------------------
$V10Flip = $false
$V10Wanted = $null
$mesonOptsPath = Join-Path $Src 'meson.options'
$srcHasV10Opt = (Test-Path -LiteralPath $mesonOptsPath -PathType Leaf) -and ([IO.File]::ReadAllText($mesonOptsPath).Contains("'panfrost-v10-only'"))
if ($srcHasV10Opt -and -not $Gl -and -not $Hmft) {
  if ($V10Only -or $env:GPUWIN_V10_ONLY -eq '1' -or ($NoTests -and $env:GPUWIN_V10_ONLY -ne '0')) {
    $V10Wanted = 'true'
  } elseif ($env:GPUWIN_V10_ONLY -eq '0') {
    $V10Wanted = 'false'
  }
  if ($null -ne $V10Wanted) {
    $SetupArgs += "-Dpanfrost-v10-only=$V10Wanted"
    $V10Flip = ($Stored.Count -gt 0 -and ([string]$Stored['panfrost-v10-only']).ToLowerInvariant() -ne $V10Wanted)
  }
}
# 全机构建名额：setup 与 compile 期间持有，Fail 退出、Ctrl+C 中断时由 finally 释放；build-queue.ps1 不在时用空实现代替。
$cpuHelper = Join-Path $PSScriptRoot '..\tools\lib\cpu-affinity.ps1'
if (Test-Path -LiteralPath $cpuHelper -PathType Leaf) { . $cpuHelper }
$buildQueueHelper = Join-Path $PSScriptRoot '..\tools\lib\build-queue.ps1'
if (Test-Path -LiteralPath $buildQueueHelper -PathType Leaf) {
  . $buildQueueHelper
} else {
  function Enter-BuildQueue { param([Parameter(Mandatory)][string]$Name) $null }
  function Exit-BuildQueue { param($Queue) }
}
$queue = Enter-BuildQueue "mesa\build.ps1 -Arch $Arch"
try {
  # meson setup / configure 以单线程 Python 探测为主，集中到大核 HighQoS 跑。
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'pcore' }
  # zlib 源码包要在 meson setup 之前就放进源码树的 subprojects\packagecache：构建用 --wrap-mode=nodownload，
  # 磁盘缓存的 zlib 依赖由 wrap 与这两个文件解出。两份构建脚本共用同一个核对脚本，-Check 只核对不复制。
  # -D3d10umd 与 -Hmft 两档不开盘上缓存（-Dzlib=disabled），不需要源码包。
  if (-not $D3d10umd -and -not $Hmft) {
    & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'tools\zlib-packagecache.ps1') -Src $Src
    if ($LASTEXITCODE -ne 0) { Fail "zlib 源码包核对失败（见上一行起，目录 $Src\subprojects\packagecache）" }
  }
  $configured = Test-Path (Join-Path $BuildDir 'build.ninja')
  if ($Clean -and $configured) {
    $SetupArgs += '--wipe'
  }
  if ($configured -and -not $Clean -and $DrvFlip) {
    Write-Host "== meson configure ($Arch)：目录里 rk3588gpu-driver-dir 存 $(Format-Stored 'rk3588gpu-driver-dir')，本次要求 '$DriverDir'"
    & meson configure $BuildDir @DrvArgs
    if ($LASTEXITCODE -ne 0) { Fail 'meson configure 失败（见构建目录 meson-logs\meson-log.txt）' }
  }
  if ($configured -and -not $Clean -and $CompressionFlip) {
    Write-Host "== meson configure ($Arch)：目录里 shader-cache 存 $(Format-Stored 'shader-cache')、zlib 存 $(Format-Stored 'zlib')，本次要求 enabled"
    & meson configure $BuildDir @CompressionArgs
    if ($LASTEXITCODE -ne 0) { Fail 'meson configure 失败（见构建目录 meson-logs\meson-log.txt）' }
  }
  if ($configured -and -not $Clean -and $TestsFlip) {
    Write-Host "== meson configure ($Arch): build-tests stored $(Format-Stored 'build-tests'), requested '$TestsWanted'"
    & meson configure $BuildDir "-Dbuild-tests=$TestsWanted"
    if ($LASTEXITCODE -ne 0) { Fail "meson configure failed (see $BuildDir\meson-logs\meson-log.txt)" }
  }
  if ($configured -and -not $Clean -and $V10Flip) {
    Write-Host "== meson configure ($Arch): panfrost-v10-only stored $(Format-Stored 'panfrost-v10-only'), requested '$V10Wanted'"
    & meson configure $BuildDir "-Dpanfrost-v10-only=$V10Wanted"
    if ($LASTEXITCODE -ne 0) { Fail "meson configure failed (see $BuildDir\meson-logs\meson-log.txt)" }
  }
  if ($configured -and -not $Clean -and $ModeFlip) {
    Write-Host ("== meson configure ({0}): buildtype stored {1}, b_ndebug stored {2}, requested '{3}' / '{4}'" -f
      $Arch, (Format-Stored 'buildtype'), (Format-Stored 'b_ndebug'), $BuildTypeWanted, $NdebugWanted)
    & meson configure $BuildDir "-Dbuildtype=$BuildTypeWanted" "-Db_ndebug=$NdebugWanted"
    if ($LASTEXITCODE -ne 0) { Fail "meson configure failed (see $BuildDir\meson-logs\meson-log.txt)" }
  }
  if ($Clean -or -not $configured) {
    Write-Host "== meson setup ($Arch)"
    & meson @SetupArgs
    if ($LASTEXITCODE -ne 0) { Fail 'meson setup 失败（见 build\<arch>\meson-logs\meson-log.txt）' }
  } elseif ($Reconfigure.Count -gt 0) {
    foreach ($why in $Reconfigure) { Write-Host "== meson setup --reconfigure ($Arch)：目录里 $why" }
    # 本机的 meson（1.12.x）的 --reconfigure 要构建目录与源码目录两个位置参数都给（只给
    # 构建目录时报 Neither directory ... nor directory None）。SetupArgs 的第一个元素
    # 'setup' 跳过，其余（构建目录、源码目录、架构参数、档参数）原样跟上。
    & meson setup --reconfigure @($SetupArgs | Select-Object -Skip 1)
    if ($LASTEXITCODE -ne 0) { Fail 'meson setup --reconfigure 失败（见构建目录 meson-logs\meson-log.txt）' }
  }
  # WDK 头的标记：setup 或 --reconfigure 成功之后才写，失败时目录里留下的仍是上次生效的路径。
  if ($WdkMarkerFile) {
    [System.IO.File]::WriteAllText($WdkMarkerFile, $WdkMarkerValue, (New-Object System.Text.UTF8Encoding($false)))
  }

  # ---- 3b. GL 档 arm64：写 arm_neon.h 替身（2c 的 -I 指到这里；必须在 setup 之后写，--wipe 会清掉 build 目录） -----
  if ($Gl -and $Arch -eq 'arm64') {
    New-Item -ItemType Directory -Force $GlShimDir | Out-Null
    # 内容不变时不重写：改写文件时间会使包含它的 C++ 目标每次都重编，libgallium_wgl.dll 随之每次重新链接。
    $GlNeonFile = Join-Path $GlShimDir 'arm_neon.h'
    $GlNeonOld = if (Test-Path -LiteralPath $GlNeonFile) { [System.IO.File]::ReadAllText($GlNeonFile) } else { $null }
    if ($GlNeonOld -cne ($GlNeonShim + [Environment]::NewLine)) {
      Set-Content -LiteralPath $GlNeonFile -Value $GlNeonShim -Encoding ascii
    }
  }

  # ---- 4. meson compile -------------------------------------------------------------------------------------------
  # -Test -Suites 且不给 -Target 时只编选中测试依赖的目标：改了公共库时整编会重新链接全部单测程序，抵消按套件
  # 选测的好处。选测与取依赖照 meson test 自身的做法（mesonbuild\mtest.py 的 load_metadata、test_in_suites 与
  # rebuild_deps）：先让 ninja 按需重新生成 build.ninja（同时刷新 meson-info\ 的内省文件），再从 intro-tests.json
  # 选出套件匹配的测试，把它们 depends 里的目标经 intro-targets.json 换成 ninja 的输出路径交给 ninja。编译放在
  # 构建名额里做，测试在第 5 步释放名额之后以 --no-rebuild 运行，测试运行期间不占名额。
  $ninjaJobs = @()
  if ($env:GPUWIN_NINJA_JOBS -match '^\d+$' -and [int]$env:GPUWIN_NINJA_JOBS -ge 1) {
    $ninjaJobs = @('-j', $env:GPUWIN_NINJA_JOBS)
  }
  # 真正进入并行编译阶段时切到全核 HighQoS，吃满 P+E 核吞吐。
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'all' }
  $SuitesOnly = ($Test -and $Suites -ne '' -and $Target -eq '')
  if ($SuitesOnly) {
    Write-Host '== meson compile skipped: -Suites selects the tests, meson test builds what they need'
    & ninja -C $BuildDir build.ninja
    if ($LASTEXITCODE -ne 0) { Fail "ninja 重新生成 $BuildDir\build.ninja 失败" }
    $SuiteList = @($Suites.Split(',', [System.StringSplitOptions]::RemoveEmptyEntries) | ForEach-Object { $_.Trim() })
    $Intro = Join-Path $BuildDir 'meson-info'
    $TargetFiles = @{}
    foreach ($t in (Get-Content -LiteralPath (Join-Path $Intro 'intro-targets.json') -Raw | ConvertFrom-Json)) {
      $TargetFiles[$t.id] = @($t.filename | ForEach-Object { [System.IO.Path]::GetRelativePath($BuildDir, $_).Replace('\', '/') })
    }
    $Picked = @()
    $Needed = [System.Collections.Generic.SortedSet[string]]::new([System.StringComparer]::Ordinal)
    foreach ($t in (Get-Content -LiteralPath (Join-Path $Intro 'intro-tests.json') -Raw | ConvertFrom-Json)) {
      # 套件写法同 meson test --suite：'名' 匹配项目名或套件名，':套件' 只匹配套件名，'项目:套件' 两者都要相同。
      $hit = $false
      foreach ($want in $SuiteList) {
        $wp, $ws = if ($want.Contains(':')) { $want.Split(':', 2) } else { $want, '' }
        foreach ($have in $t.suite) {
          $hp, $hs = if ($have.Contains(':')) { $have.Split(':', 2) } else { $have, '' }
          if (($ws -eq '' -and ($wp -ceq $hp -or $wp -ceq $hs)) -or
              ($wp -eq '' -and $ws -ceq $hs) -or
              ($wp -ne '' -and $ws -ne '' -and $wp -ceq $hp -and $ws -ceq $hs)) { $hit = $true }
        }
      }
      if (-not $hit) { continue }
      $Picked += $t.name
      # depends 里的 id 在 intro-targets.json 里查不到时停止：静默跳过会少编这个目标，测试随后以 --no-rebuild
      # 运行旧的或不存在的程序。meson test 自身遇到这种 id 同样中止（rebuild_deps 按 id 直接取下标）。
      foreach ($d in $t.depends) {
        if (-not $TargetFiles.ContainsKey($d)) { Fail "测试 $($t.name) 的 depends 里有 intro-targets.json 查不到的目标 id：$d（$Intro）" }
        foreach ($f in $TargetFiles[$d]) { [void]$Needed.Add($f) }
      }
    }
    if ($Picked.Count -eq 0) { Fail "-Suites $Suites 没有选中任何测试（套件名见各目录 meson.build 中 test() 的 suite 一项）" }
    Write-Host "== ninja ($Arch)：$($Picked.Count) 个测试依赖的 $($Needed.Count) 个目标"
    if ($Needed.Count -gt 0) {
      & ninja -C $BuildDir @ninjaJobs @($Needed)
      if ($LASTEXITCODE -ne 0) { Fail 'ninja 编译选中测试的依赖失败' }
    }
  } else {
    Write-Host "== meson compile ($Arch)$(if ($ninjaJobs.Count) { " (-j $($ninjaJobs[1]))" })"
    $CompileArgs = @('compile', '-C', $BuildDir) + $ninjaJobs
    if ($Target -ne '') { $CompileArgs += $Target.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) }
    & meson @CompileArgs
    if ($LASTEXITCODE -ne 0) { Fail 'meson compile 失败' }
  }
} finally {
  Exit-BuildQueue $queue
}

if ($SuitesOnly) {
  # 只编了选中测试的依赖，驱动产物没有更新：不核对产物，不写 mesa\out 与 source.txt。
} elseif ($Gl) {
  # GL 档产物：targets/wgl 的 libgallium_wgl.dll（主体，gallium-wgl-dll-name 缺省名）+ targets/libgl-gdi 的薄壳
  # opengl32.dll（链 libgallium_wgl，导出 WGL/GL 1.1 口）；打包进 mesa 包见 package.ps1 -WithGl
  $GlWgl = Join-Path $BuildDir 'src\gallium\targets\wgl\libgallium_wgl.dll'
  $GlGl  = Join-Path $BuildDir 'src\gallium\targets\libgl-gdi\opengl32.dll'
  if ($Target -eq '' -and -not (Test-Path $GlWgl)) { Fail "没有产出 $GlWgl" }
  if ($Target -eq '' -and -not (Test-Path $GlGl)) { Fail "没有产出 $GlGl" }
  if (Test-Path $GlWgl) { Write-Host "产物：$GlWgl" }
  if (Test-Path $GlGl) { Write-Host "产物：$GlGl" }
} elseif ($D3d10umd) {
  # d3d10umd 档产物：targets/d3d10umd 的 libgallium_d3d10.dll（原名）+ 另拷一份改名 rk3588gpu_umd.dll
  # （wddm 变体 INF 占位的注册名），两份都进 mesa\out\<ts>-d3d10umd\<arch>\。不进 mesa\package.ps1 的包（用
  # tools\x1-umd.ps1 直接注册盘上路径，不进 DriverStore）。
  $Dll = Join-Path $BuildDir 'src\gallium\targets\d3d10umd\libgallium_d3d10.dll'
  if ($Target -eq '' -and -not (Test-Path $Dll)) { Fail "没有产出 $Dll" }
  if (Test-Path $Dll) {
    $OutDir = Join-Path $MesaRoot ("out\{0}-d3d10umd\{1}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $Arch)
    New-Item -ItemType Directory -Force $OutDir | Out-Null
    Copy-Item -LiteralPath $Dll -Destination (Join-Path $OutDir 'libgallium_d3d10.dll') -Force
    Copy-Item -LiteralPath $Dll -Destination (Join-Path $OutDir 'rk3588gpu_umd.dll') -Force
    $size = (Get-Item -LiteralPath $Dll).Length
    Write-Host "产物：$Dll（$size 字节）"
    Write-Host "产物：$OutDir\rk3588gpu_umd.dll + libgallium_d3d10.dll（同一文件两份名，$size 字节）"
  }
} elseif ($Hmft) {
  # hmft 档产物：上游 mediafoundation 每种编码一个 DLL（targets\mediafoundation\meson.build 的
  # 'ms' + codec + 'hmft'）。两份 DLL（有 .pdb 时一并）进 mesa\out\<ts>-hmft\<arch>\；source.txt 的五行
  # 与 -D3d12 档相同（tools\build.ps1 -WithHmft 按 head 行核对两个架构的产物是否出自同一提交）。
  $MfDir    = Join-Path $BuildDir 'src\gallium\targets\mediafoundation'
  $MfH264   = Join-Path $MfDir 'msh264enchmft.dll'
  $MfH265   = Join-Path $MfDir 'msh265enchmft.dll'
  if ($Target -eq '' -and -not (Test-Path $MfH264)) { Fail "没有产出 $MfH264" }
  if ($Target -eq '' -and -not (Test-Path $MfH265)) { Fail "没有产出 $MfH265" }
  if ((Test-Path $MfH264) -and (Test-Path $MfH265)) {
    $MfOut = Join-Path $MesaRoot ("out\{0}-hmft\{1}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $Arch)
    New-Item -ItemType Directory -Force $MfOut | Out-Null
    foreach ($name in @('msh264enchmft', 'msh265enchmft')) {
      $from = Join-Path $MfDir "$name.dll"
      Copy-Item -LiteralPath $from -Destination (Join-Path $MfOut "$name.dll") -Force
      $pdb = Join-Path $MfDir "$name.pdb"
      if (Test-Path $pdb) { Copy-Item -LiteralPath $pdb -Destination $MfOut -Force }
      Write-Host "产物：$MfOut\$name.dll（$((Get-Item -LiteralPath $from).Length) 字节）"
    }
    $head = (& git -C $Src rev-parse HEAD 2>$null | Select-Object -First 1)
    $dirty = @(& git -C $Src status --porcelain --untracked-files=no 2>$null).Count
    $srcInfo = @(
      "src      $([IO.Path]::GetFullPath($Src))"
      "head     $(if ($head) { $head.Trim() } else { 'unknown' })"
      "dirty    $dirty tracked file(s) modified"
      "arch     $Arch"
      "builddir $([IO.Path]::GetFullPath($BuildDir))"
    )
    [System.IO.File]::WriteAllLines((Join-Path $MfOut 'source.txt'), [string[]]$srcInfo, (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "产物：$MfOut；source.txt：$($srcInfo[1])，$($srcInfo[2])"
  }
} else {
  $Dll = Join-Path $BuildDir 'src\panfrost\vulkan\vulkan_panfrost.dll'
  if ($Target -eq '' -and -not (Test-Path $Dll)) { Fail "没有产出 $Dll" }
  if (Test-Path $Dll) { Write-Host "产物：$Dll" }
  # -D3d12 档产物（D12-LOAD-BUILD）：src/panfrost/d3d12 的 rk3588gpu_umd12.dll（ARM64 版与 x64 版都进
  # 驱动包，x64 版另供电脑上的单测）与离线编译插件 rk3588gpu_d3d12plugin.dll（不进驱动包，交编译运行时
  # 与命令行工具使用），各有 .pdb 时一并拷。source.txt 的格式与 x4-panfrost.ps1 写的相同
  # （tools\build.ps1 按 head / dirty 行核对两份实体是否同一提交）。
  if ($D3d12) {
    $D3d12Dll = Join-Path $BuildDir 'src\panfrost\d3d12\rk3588gpu_umd12.dll'
    if (($Target -eq '' -or $UmdOnly) -and -not (Test-Path $D3d12Dll)) { Fail "没有产出 $D3d12Dll" }
    $D3d12PluginDll = Join-Path $BuildDir 'src\panfrost\d3d12\rk3588gpu_d3d12plugin.dll'
    $d3d12WantNames = if ($UmdOnly) { @('rk3588gpu_umd12') } else { @('rk3588gpu_umd12', 'rk3588gpu_d3d12plugin') }
    # 两份产物放同一个目录。-Target / -UmdOnly 只编单个目标时另一份不拷，避免混入旧产物。
    if ((Test-Path $D3d12Dll) -or (-not $UmdOnly -and (Test-Path $D3d12PluginDll))) {
      $D3d12Out = Join-Path $MesaRoot ("out\{0}-d3d12\{1}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $Arch)
      New-Item -ItemType Directory -Force $D3d12Out | Out-Null
      foreach ($D3d12Name in $d3d12WantNames) {
        $D3d12From = Join-Path $BuildDir "src\panfrost\d3d12\$D3d12Name.dll"
        if (-not (Test-Path $D3d12From)) { continue }
        Copy-Item -LiteralPath $D3d12From -Destination (Join-Path $D3d12Out "$D3d12Name.dll") -Force
        $D3d12Pdb = Join-Path $BuildDir "src\panfrost\d3d12\$D3d12Name.pdb"
        if (Test-Path $D3d12Pdb) { Copy-Item -LiteralPath $D3d12Pdb -Destination $D3d12Out -Force }
        Write-Host "产物：$D3d12Out\$D3d12Name.dll（$((Get-Item -LiteralPath $D3d12From).Length) 字节）"
      }
      $head = (& git -C $Src rev-parse HEAD 2>$null | Select-Object -First 1)
      $dirty = @(& git -C $Src status --porcelain --untracked-files=no 2>$null).Count
      $srcInfo = @(
        "src      $([IO.Path]::GetFullPath($Src))"
        "head     $(if ($head) { $head.Trim() } else { 'unknown' })"
        "dirty    $dirty tracked file(s) modified"
        "arch     $Arch"
        "builddir $([IO.Path]::GetFullPath($BuildDir))"
      )
      [System.IO.File]::WriteAllLines((Join-Path $D3d12Out 'source.txt'), [string[]]$srcInfo, (New-Object System.Text.UTF8Encoding($false)))
      Write-Host "产物：$D3d12Out；source.txt：$($srcInfo[1])，$($srcInfo[2])"
    }
  }
}

# ---- 5. meson test ------------------------------------------------------------------------------------------------
# 第 4 步已编好要运行的测试（整编、-Target 或选中测试的依赖），这里一律 --no-rebuild，测试运行期间不占构建名额。
# 超时倍数 3：测试在名额之外运行，同机的其它构建占满处理器时，同一批测试比空闲时慢约 15～40 倍（小测试由
# 0.3 s 变为 4 s 以上，输出约 0.9 MB 的 nir_tests 由 1.8 s 变为超过上游给的 60 s）。meson 的缺省超时 30 s、
# 上游与本项目在 meson.build 里给的超时按空闲的电脑定，倍数 3 使它们在这种负载下仍有余量；测试卡死时最多多等
# 两倍的超时。
if ($Test) {
  # meson test 集中到大核 HighQoS，并按大核逻辑线程数（12700K=16，可用 GPUWIN_MESON_TEST_JOBS 覆盖）并行，避免小核拖尾与固定 8 核欠载。
  $testJobs = 8
  if (Get-Command Get-GpuWinCpuTopology -ErrorAction SilentlyContinue) {
    $testJobs = [Math]::Max(4, [Math]::Min(16, [int](Get-GpuWinCpuTopology).PLogical))
    $null = Set-GpuWinCpuPolicy 'pcore'
  }
  if ($env:GPUWIN_MESON_TEST_JOBS -match '^\d+$' -and [int]$env:GPUWIN_MESON_TEST_JOBS -ge 1) {
    $testJobs = [int]$env:GPUWIN_MESON_TEST_JOBS
  }
  Write-Host "== meson test ($Arch, -j $testJobs)"
  $TestArgs = @('test', '-C', $BuildDir, '--no-rebuild', '--print-errorlogs', '--num-processes', "$testJobs", '--timeout-multiplier', '3')
  if ($Suites -ne '') {
    foreach ($s in $Suites.Split(',', [System.StringSplitOptions]::RemoveEmptyEntries)) { $TestArgs += @('--suite', $s.Trim()) }
  }
  # 单测读的共享契约头（driver\video_wtab.h 等）取自构建目录存的 rk3588gpu-driver-dir，不随运行本脚本的工作树变。
  # 打印头的目录与提交；与本脚本所在工作树的 driver\ 内容不同时另写一行 WARN（两棵树是同一仓库的工作树，用
  # git diff 比较对方的工作区与本树 HEAD 的 driver\），读报告时据此判断失败是否来自另一份驱动头。
  $drvNow = $DriverDir
  if ($drvNow -eq '' -and $Stored.ContainsKey('rk3588gpu-driver-dir')) { $drvNow = [string]$Stored['rk3588gpu-driver-dir'] }
  if ($drvNow -ne '' -and (Test-Path $drvNow)) {
    $drvHead = (& git -C $drvNow log -1 --format='%h %D' 2>$null) -join ' '
    Write-Host "== driver headers: $drvNow (git: $(if ($drvHead) { $drvHead } else { 'not a git tree' }))"
    $selfHead = (& git -C $PSScriptRoot rev-parse --short HEAD 2>$null)
    if ($drvHead -and $selfHead) {
      & git -C $drvNow diff --quiet $selfHead -- . 2>$null
      if ($LASTEXITCODE -eq 1) {
        Write-Host "== WARN: driver headers in $drvNow differ from driver\ at $selfHead (this script's tree); results may not match this tree"
      }
    }
  } else {
    Write-Host "== driver headers: meson default (rk3588gpu-driver-dir stored as $(Format-Stored 'rk3588gpu-driver-dir'))"
  }
  & meson @TestArgs
  $rc = $LASTEXITCODE
  Write-Host "meson test 退出码 $rc（明细：$BuildDir\meson-logs\testlog.txt）"
  # 超时的测试单独重跑一次：整组 8 进程并行、同机又有构建时，个别测试比空闲时慢几十倍（例如 x86 的 nir_tests
  # 空闲时约 2 s，整组里实测到 199 s 超时），超时反映的是那一刻的机器负载，不是测试本身。重跑按 1 个进程、同样
  # 的超时倍数运行，只跑超时的那几项；一直不结束的测试再次运行时同样超时。第一次有 FAIL（不只是超时）时不重跑，
  # 退出码照旧；只有超时时，以重跑的退出码为准，并打印每项第一次与重跑的结果。
  $Json = Join-Path $BuildDir 'meson-logs\testlog.json'
  if ($rc -ne 0 -and (Test-Path -LiteralPath $Json)) {
    $Rows = @(Get-Content -LiteralPath $Json | Where-Object { $_.Trim() } | ForEach-Object { $_ | ConvertFrom-Json })
    $Bad = @($Rows | Where-Object { $_.result -notin 'OK', 'SKIP', 'EXPECTEDFAIL' })
    $TimedOut = @($Bad | Where-Object { $_.result -eq 'TIMEOUT' })
    if ($TimedOut.Count -gt 0 -and $TimedOut.Count -eq $Bad.Count) {
      # testlog.json 的 name 是 '<套件> - <项目>:<测试名>'，meson test 的位置参数收 '<项目>:<测试名>'
      $Names = @($TimedOut | ForEach-Object { $_.name -replace '^\S+ - ', '' })
      foreach ($t in $TimedOut) { Write-Host ("== 超时重跑：{0} 在整组并行运行中 {1:N1} s 超时" -f $t.name, $t.duration) }
      $RerunArgs = @('test', '-C', $BuildDir, '--no-rebuild', '--print-errorlogs', '--num-processes', '1', '--timeout-multiplier', '3', '--logbase', 'testlog-timeout-rerun') + $Names
      & meson @RerunArgs
      $rc = $LASTEXITCODE
      Write-Host "meson test 超时项单独重跑退出码 $rc（明细：$BuildDir\meson-logs\testlog-timeout-rerun.txt）"
    }
  }
  exit $rc
}
exit 0
