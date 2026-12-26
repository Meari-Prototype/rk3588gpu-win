# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  编 gpu-win 的测试程序：Vulkan 的 vkmini、vkcompute 与 vkgfx，WGL/GL 冒烟 wgltri，
  不经 zink 的 Win32 WSI 探针 vkswap，D3D11 探针 d3d11probe，
  vkperf（量算力、带宽、派发与提交开销）、vkinterop（D3D11 共享纹理与 Vulkan 导入的双向核对）、
  d3d9probe（D3D9 运行时探针）、capprobe（截屏探针：桌面复制、Windows.Graphics.Capture 与
  GDI 三种截法，按颜色判读每一帧）、gammaprobe（GDI 的 Gamma 斜坡探针）、
  opmprobe（OPM 初始化探针）、
  vkgeom（几何着色器、变换反馈与管线统计、光栅化补齐的离屏 Vulkan 验证：
  多视口、层号与视口号、裁剪与剔除距离、线框与点填充、采样位置）、
  vkray（加速结构、属性查询与光线查询的离屏 Vulkan 验证：设备特性与属性、三类几何在七个叶数上的大小、
  构建、压缩、序列化往返、原地与异地更新、四种查询，以及计算段与片元段的九遍光线；不开窗口、
  不呈现）、
  clinterop（OpenCL 与 D3D11 的互操作：设备 LUID、按 NT 句柄导入外部内存、共享栅栏当外部信号量；
  第四组是与本项目 Vulkan 驱动互操作的对端：Vulkan 导出分配交给 OpenCL 导入、两侧驱动 UUID 比对），
  ortdmlprobe（ONNX Runtime 的 DirectML 与 CPU 两个执行提供程序跑同一个 MatMul 加 Add 的图、
  与期望值逐位比对），
  fl11probe（D3D11 功能等级 11 探针的公共框架：选适配器、按 -fl 建被测设备与同等级 WARP 参照设备、
  两边同跑负载读回比对；-cs 与 -uav 的子测试在同一程序里），
  d3d11bench、d3d12bench、vkbench 与 glbench（图形性能基准的四个程序，跑同一组五个离屏场景，
  共用 gfxbench\bench_common.h 与同一组着色器），
  x64、x86 或 ARM64，输出 mesa\tests\out\<arch>\。
  x86 只编 vkmini、vkgfx、wgltri、d3d9probe、clprobe、clinterop、fl11probe、d3d12probe、vdecprobe、hmftprobe、
  hmfttest、hmftenc 与 mjpgprobe。

.DESCRIPTION
  工具链与 mesa\build.ps1 / cross\aarch64-clangcl.txt 相同：vcvarsall（x64、x64_x86 或 x64_arm64）→ VS 自带 clang-cl 19
  （--target=x86_64-pc-windows-msvc、i686-pc-windows-msvc 或 aarch64-pc-windows-msvc）编译 → lld-link 链接。
    * 编译：/W4 /WX /O2 /Zi /MT /utf-8，-I <源码树>\include（-Src 指定，缺省 mesa\src\mesa-26.0.8），VK_NO_PROTOTYPES（程序里写）。链接也用 /WX，
      另加 /PDBALTPATH:%_PDB%：exe 的调试目录只记 PDB 文件名，不嵌本机绝对路径（探针随驱动包发布）。
    * CRT：与驱动 DLL 相同的"混合 CRT"——/MT 编译（vcruntime 静态链入）+ 链接时 /NODEFAULTLIB:libucrt.lib ucrt.lib
      （UCRT 用系统的 ucrtbase.dll，经 api-ms-win-crt-*）；/OPT:REF /OPT:NOICF（理由见 cross\aarch64-clangcl.txt）。
      结果只依赖系统 DLL，板上不用装 VC++ 运行库。
    * 不链 vulkan-1.lib：程序运行时 LoadLibraryW("vulkan-1.dll")。
    * d3d9probe：链 dxgi.lib + d3d9.lib + d3d12.lib + user32.lib（dxgi.dll、d3d12.dll、user32.dll
      都在系统 DLL 白名单里；d3d9.dll 随本条 ExtraDlls 放行依赖）。D3D9 探针只走公开运行时 API
      （Direct3DCreate9Ex / Direct3DCreate9On12Ex / EnumWarpAdapter），不用 WDK 头。
    * gammaprobe：链 gdi32.lib + user32.lib（Get/SetDeviceGammaRamp 与显示器枚举，两者本就在
      $SystemDlls）；只编 arm64 与 x64，不开窗口。
    * capprobe：链 dxgi+d3d11+d3d12+user32+gdi32+ole32+runtimeobject 导入库（dxgi.dll、d3d11.dll 随本条
      ExtraDlls 放行依赖，其余四个本就在 $SystemDlls 或经 api-ms-win-* 转发）；desktop duplication 与
      GDI 两支只用公开 API，Windows.Graphics.Capture 一支按 vtable 槽位自写 C 视图（SDK 的 ABI 头在
      C 下不能直接包含）。WIC 的 PNG 编码经 COM 建，不链 windowscodecs 导入库。-method rec 另链
      mfplat+mfreadwrite+mfuuid（mfplat.dll 与 MFReadWrite.dll 随本条 ExtraDlls 放行），源文件
      cap_rec.c 用 Sink Writer 编 H.264、Source Reader 读回。只编 arm64 与 x64：
      x86 档的程序表白名单不含它。不建窗口、不绘制。
    * opmprobe：链 dxva2.lib + user32.lib + ole32.lib（OPMGetVideoOutputsFromHMONITOR 由
      dxva2.dll 导出，CoTaskMemFree 由 ole32.dll 导出，显示器枚举的 user32 本就在 $SystemDlls；dxva2.dll
      随本条 ExtraDlls 放行依赖）。不开窗口、不碰注册表；只编 arm64 与 x64。
    * d3d11probe：链 dxgi.lib + d3d11.lib（ExtraDlls 白名单放行 dxgi.dll/d3d11.dll）；崩溃取证另链
      dbghelp.lib 并放行系统 dbghelp.dll；它的 -umd 路径要用
      <d3d10umddi.h>（SDK 没有，WDK 才有），从 ..\..\if_re\packages 的 WDK 10.0.26100.6584 NuGet 包
      Include\{um,shared} 额外 -I（mesa\build.ps1 -D3d10umd 同一头来源；两个架构的包里头逐字节相同）。
    * dmlprobe（DirectML 的算子探针）：程序目录里的源文件为 <程序>.cpp 时改用它，编译另加 /std:c++17 /EHsc
      （DirectML.h 只有 C++ 接口），目录里其余的 .cpp 一并编进同一程序；没有 .cpp 的程序编译参数不变。
      DirectML.dll 运行时经 LoadLibraryW 载入，不链导入库；链 dxgi+d3d12+gdi32（三者本就在 $SystemDlls）。
      不开窗口。
    * ortdmlprobe（ONNX Runtime 的 DirectML 与 CPU 两个执行提供程序的探针）：头目录由 -OrtInclude 给出
      （NuGet 包的 build\native\include，只读），另加 -I。onnxruntime.dll 与 DirectML.dll 都在运行时经
      LoadLibraryW 载入，不链导入库；链 dxgi+d3d12+gdi32+version 导入库与 dxguid.lib（前四者本就在
      $SystemDlls；dxguid.lib 是静态的 GUID 库）。不开窗口。只编 arm64 与 x64：x86 档的程序表白名单不含它。
  编译前按 $Shaders 表核对本次选中程序的着色器：每个 *_spv.h 里记的 sha256 与同名 *.spv 一致。
  改了 .spvasm 要先在容器里重新汇编、再 tests\tools\spv2h.py 重新生成头，见各 .spvasm 文件头；汇编命令见各文件头
  （vkperf 的 .comp、vkgfx 的 .vert/.frag、vkgeom 的各阶段与 vkray 的各阶段用 Vulkan SDK 的 glslc，
  gfxbench 的 glsl\ 与 hlsl\ 由 gfxbench\gen-bench-shaders.ps1 编）。
  编完用 dumpbin 核对：machine（x64 = 8664，x86 = 14C，arm64 = AA64）；/dependents 只能是系统 DLL（与 mesa\package.ps1 同一白名单 +
  api-ms-win-*）。任何一项不对退出码 1。结果写 out\<arch>\build-info.txt。
  程序表里 Kind = 'dll' 的项（hmfttest）链接加 /DLL 与 /DEF:<模块定义文件>，产物是 <程序>.dll；dumpbin 核对与
  build-info.txt 同样按产物名处理。
  hmftenc 是硬件编码 MFT 的端到端编码探针，源文件在 hmftprobe\，另加 -I tests\vencprobe；三架构都编。
  mjpgprobe 是硬件 MJPEG 解码 MFT 的探针，源文件在 mjpgprobe\：内置图与 JPEG 头解析取 vdecprobe 的纯逻辑头
  （相对 #include，另要 WIC 的平面参照），MFT 的注册值取 mft\mjpgdec\mjpgreg.h；三架构都编。
  vkprofile 是 Vulkan 档案核对探针，源文件是 .cpp（程序表里 SourceExt = '.cpp'），用 SDK 的 vulkan_profiles.hpp
  判定三份 Roadmap 档案。它的 include 路径把 SDK 的 Include 排在 -I <Src>\include 之前（程序表的 PreIncludes：
  库头与同一 SDK 的 vulkan.h 同版本生成，源码树的 Vulkan 头版本较旧）；SDK 的 Include 不在时只跳过它并打印一行原因。
  只编 x64 与 ARM64。
  缺省增量：产物 <程序>.exe（或 .dll）比程序目录与程序表 InputDirs 所列目录里的 .c、.cpp、.h 与 .def 都新、也比
  ExtraSources 都新时不重编，打印 "== <程序> (<arch>) up to date"，仍用 dumpbin 核对。InputDirs 列出程序经 #include
  读到的、程序目录以外的 mesa\tests 目录（common\ 除外）。其余输入（common\ 的公共头、driver\ 与 mft\ 的头、-Src 的
  Vulkan 头与寄存器库的头、WDK 头、本脚本里的编译参数）改了不会触发重编，这时给 -Clean。
  -Only <程序>[,<程序>…]：只处理列出的程序（程序表里的名字，一般是 mesa\tests\ 下的目录名；d3d12probe-agility 与 d3d12probe
  同一目录、同一源文件，另加宏 D12P_AGILITY；须在本架构的程序表里，不在时报错并列出可用的名字）；
  着色器核对也只核这些程序的。build-info.txt 里其余程序只记现有 exe 的大小与 sha256。
  有程序要编时先取全机构建名额（tools\lib\build-queue.ps1）；全部是最新时不排队。
  -Validate（只对 x64 有意义；与 -Arch arm64 同给报错退出 1）：编完依次跑 vkmini/vkcompute/vkgfx/vkgeom --validate（后三个带
  -t 10000；层为 VK_LAYER_KHRONOS_validation，要 Vulkan SDK）；任一 errors>0 或退出码非 0 → 1；
  输出存 out\x64\validate-<程序>.txt。

.EXAMPLE
  pwsh -File mesa\tests\build-tests.ps1 -Arch arm64
  pwsh -File mesa\tests\build-tests.ps1 -Arch x64      # 电脑上可直接跑 out\x64\vkmini.exe、vkcompute.exe、vkgfx.exe、wgltri.exe、vkswap.exe、d3d11probe.exe、d3d9probe.exe、gammaprobe.exe、opmprobe.exe、vkgeom.exe
  pwsh -File mesa\tests\build-tests.ps1 -Arch x86      # 只编 vkmini、vkgfx、wgltri、d3d9probe、clprobe、clinterop、fl11probe、d3d12probe、d3d12probe-agility、vdecprobe、hmftprobe、hmfttest、hmftenc、mjpgprobe
  pwsh -File mesa\tests\build-tests.ps1 -Arch x64 -Validate   # 编完再跑 vkmini/vkcompute/vkgfx/vkgeom --validate（VK_LAYER_KHRONOS_validation，需 Vulkan SDK）
  pwsh -File mesa\tests\build-tests.ps1 -Arch arm64 -Only d3d9probe,fl11probe   # 只编这两个程序（已是最新的跳过）
  pwsh -File mesa\tests\build-tests.ps1 -Arch x64 -Only ortdmlprobe -OrtInclude <NuGet 包的 build\native\include>
  pwsh -File mesa\tests\build-tests.ps1 -Arch arm64 -Clean    # 不看时间，全部重编
#>
# 文档：TST-BRD-PROBE
param(
  [ValidateSet('x64', 'x86', 'arm64')] [string] $Arch = 'arm64',
  [switch] $Validate,
  [string] $Src = '',
  # 只处理这些程序；pwsh -File 把逗号分隔的列表当成一个字符串传进来，下面再按逗号拆开
  [string[]] $Only = @(),
  # 不比较时间，选中的程序全部重编
  [switch] $Clean,
  # ortdmlprobe 要的 ONNX Runtime 头目录（NuGet 包的 build\native\include，只读，
  # 不复制进仓库）；不选 ortdmlprobe 时可以不填。ONNX Runtime 的 DLL 运行时经
  # LoadLibraryW 装载，不链导入库，所以没有库路径参数。
  [string] $OrtInclude = '',
  # 并行编译/核对探针的并发上限（0=自动取大核逻辑线程数上限 16，1=串行；可用 GPUWIN_PROBE_JOBS 覆盖）
  [int] $Jobs = 0,
  # 未显式在 -Only 点名 d3d12probe-agility 时跳过它
  [switch] $NoAutoAgility
)

$ErrorActionPreference = 'Stop'
$TestsRoot = $PSScriptRoot
$MesaRoot  = Split-Path $TestsRoot -Parent
# 公共选法头（adapterpick.h，纯函数）与它的电脑单测放在 tests\common 下；
# 四个图形探针都要 include 它，所以它的目录进 $CFlags 的 include 路径。
$CommonDir = Join-Path $TestsRoot 'common'
if (-not $Src) {
  $Src = Join-Path $MesaRoot 'src\mesa-26.0.8'
  # 槽位工作树（gpu-win-wt-*）里大多没有自己的 mesa 源码树：退回主工作树的那一棵（git 的公共目录的上一级），
  # 打一行说明。改了 mesa 源码（src\rockchip\vcodec、venc 一类）要按改动编探针时，用 -Src 指到自己的 mesa 槽位。
  if (-not (Test-Path -LiteralPath (Join-Path $Src 'include'))) {
    $common = & git -C $TestsRoot rev-parse --path-format=absolute --git-common-dir 2>$null
    if ($LASTEXITCODE -eq 0 -and $common) {
      $mainSrc = Join-Path (Split-Path ($common.Trim()) -Parent) 'mesa\src\mesa-26.0.8'
      if (Test-Path -LiteralPath (Join-Path $mainSrc 'include')) {
        Write-Host "NOTE build-tests.ps1: no mesa tree at $Src; using the main work tree's $mainSrc (give -Src for a mesa slot of your own)"
        $Src = $mainSrc
      }
    }
  }
}
$VkInclude = Join-Path $Src 'include'
# vkprofile 的 Vulkan Profiles 库在 SDK 的 Include 里：vulkan_profiles.hpp 与同一 SDK 的 vulkan.h 同版本生成
# （源码树的 Vulkan 头版本较旧），所以这个目录要排在 -I <Src>\include 之前（见程序表的 PreIncludes）。
# 目录不在时只跳过 vkprofile 并打印一行原因，其它程序照常。SDK 目录优先读 VULKAN_SDK，不设时取 C:\VulkanSDK\1.4.363.0。
$VkProfileSdkInc = Join-Path $(if ($env:VULKAN_SDK) { [IO.Path]::GetFullPath($env:VULKAN_SDK) } else { 'C:\VulkanSDK\1.4.363.0' }) 'Include'
$OutDir    = Join-Path $TestsRoot "out\$Arch"
$ObjDir    = Join-Path $OutDir 'obj'
$VsRoot    = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars    = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$Llvm      = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin'
$ClangCl   = Join-Path $Llvm 'clang-cl.exe'
$LldLink   = Join-Path $Llvm 'lld-link.exe'
# 调试目录（RSDS）只记 PDB 文件名，不嵌本机绝对路径：探针随驱动包发布，WinDbg 按符号路径与 PDB 的 GUID 找符号，
# 不靠嵌入的路径。这一项计入输入哈希（Get-ProbeInputHash 的 pdbaltpath 一行），改了它旧产物各重链一次。
$PdbAltPath = '/PDBALTPATH:%_PDB%'
# 与 mesa\package.ps1 相同：Windows 11 自带的 DLL（小写）+ api-ms-win-*
# 另加 bcryptprimitives、userenv、oleaut32：Rust 标准库（std）静态链接后带这几个依赖，
# RusticlOpenCL.dll 的导入表里有它们——两档都有 bcryptprimitives，x64 档另有 userenv 与 oleaut32
# （见 docs\compute\rusticl-win\target\README.md 的"依赖的 DLL"一节），验证按规定白名单核对。
$SystemDlls = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'cfgmgr32.dll', 'ucrtbase.dll', 'ntdll.dll',
  'ws2_32.dll', 'ole32.dll', 'shell32.dll', 'bcrypt.dll', 'setupapi.dll', 'version.dll', 'dxgi.dll', 'd3d12.dll',
  'bcryptprimitives.dll', 'userenv.dll', 'oleaut32.dll')
# $SystemDlls 是全局白名单：链接段用它加每个程序自己的 ExtraDlls 组成 $allow，放宽后其它测试程序的
# 依赖校验也一起变松。这三个 DLL 只有 RusticlOpenCL.dll 用到，扩这条白名单要留意这一点。
# WDK 头（d3d11probe 的 -umd 路径要 <d3d10umddi.h>；SDK 没有）：NuGet 包根下的 WDK 10.0.26100.6584 NuGet 包
# （mesa\build.ps1 -D3d10umd 的同一来源；x64 与 ARM64 包里的头逐字节相同，x64 包两架构共用）。NuGet 包根优先读环境变量
# RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages。必须在 $Programs 前定义
# （d3d11probe 条目的 ExtraIncludes 直接引用）。
$NugetRoot = if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath((Join-Path (Split-Path (Split-Path $MesaRoot -Parent) -Parent) 'if_re\packages')) }
$WdkInc = Join-Path $NugetRoot 'Microsoft.Windows.WDK.x64.10.0.26100.6584\c\Include\10.0.26100.0'
# 寄存器库在 -Src 树的 src\rockchip\vcodec\，纯 C、MIT；vdecprobe 把其中除 *_test.c 之外的 .c
# 编进同一个程序。缺省 -Src（mesa-26.0.8）没有这个目录，必须用 -Src 指到带库的源码树；选中
# vdecprobe 而缺目录时退出并写出应有的路径。共享头 rk3588gpu_wddm.h 从槽位的 driver\ 取
# （mesa 单测从主仓库同名文件取，内容相同）。
$VcodecDir = Join-Path $Src 'src\rockchip\vcodec'
$VcodecSources = @()
if (Test-Path -LiteralPath $VcodecDir) {
  $VcodecSources = @(Get-ChildItem -LiteralPath $VcodecDir -File -Filter '*.c' |
    Where-Object { $_.Name -notlike '*_test.c' } | Sort-Object Name | ForEach-Object { $_.FullName })
}
# 编码寄存器库在 -Src 树的 src\rockchip\venc\，纯 C、MIT；vencprobe 把其中除 *_test.c 之外的 .c
# 编进同一个程序（取法与上面 vcodec 相同）。共享头同为槽位 driver\ 的那一份。
$VencDir = Join-Path $Src 'src\rockchip\venc'
$VencSources = @()
if (Test-Path -LiteralPath $VencDir) {
  $VencSources = @(Get-ChildItem -LiteralPath $VencDir -File -Filter '*.c' |
    Where-Object { $_.Name -notlike '*_test.c' } | Sort-Object Name | ForEach-Object { $_.FullName })
}
$DriverDir = Join-Path (Split-Path $MesaRoot -Parent) 'driver'
# 拆成多个编译单元的探针：<目录>\<前缀>_*.c 按名排序的全路径，目录不在时是空表（程序表的 ExtraSources 用）。
function Get-ProbeParts([string]$Dir, [string]$Prefix) {
  if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { return @() }
  @(Get-ChildItem -LiteralPath $Dir -File -Filter '*.c' | Where-Object { $_.Name -like "${Prefix}_*.c" } |
    Sort-Object Name | ForEach-Object { $_.FullName })
}
# 程序表。InputDirs 列出程序经 #include（含传递包含）读到的、程序目录以外的 mesa\tests 目录，common\ 除外；
# ExtraIncludes 里已有的 mesa\tests 目录也写上。它只用于判断是否重编（Test-UpToDate），以及让
# tools\pkg\build-batch.py 由这些目录的改动推出本程序，不进编译命令行：这些头按相对路径包含，不需要 -I，
# 加 -I 还可能改变同名头文件的查找结果。漏写一个目录时，改那里的头不会重编本程序，驱动包会带上旧的产物。
# build-batch.py 按文本读本表，目录须写成 Join-Path $TestsRoot '<目录>'。
$Programs = @(
  @{ Name = 'vkmini';    Dir = Join-Path $TestsRoot 'vkmini';    ExtraLibs = @(); ExtraDlls = @() },
  # vkcompute 的 -cond 绘制与清附件项（cond.11～26）按相对路径读 vkgfx 的两份着色器头（vert_vbo、frag_push）：
  # vkgfx 目录因此写在 InputDirs 里，改那里的头会重编 vkcompute。
  @{ Name = 'vkcompute'; Dir = Join-Path $TestsRoot 'vkcompute'; ExtraLibs = @(); ExtraDlls = @()
     InputDirs = @((Join-Path $TestsRoot 'vkgfx')); ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'vkcompute') 'vkcompute') },
  @{ Name = 'vkgfx';     Dir = Join-Path $TestsRoot 'vkgfx';     ExtraLibs = @(); ExtraDlls = @() },
  # wgltri 直接链系统 opengl32 导入库（运行时被同目录的 Mesa opengl32.dll 替身接管，app-local），
  # 所以导入表里有 opengl32.dll——dumpbin 白名单对它额外放行（gdi32/user32 本就在 $SystemDlls）。
  # -Validate 不跑它（没有 Vulkan 层/离屏 Vulkan 路径，validation 自测不适用）。
  @{ Name = 'wgltri';    Dir = Join-Path $TestsRoot 'wgltri';    ExtraLibs = @('opengl32.lib', 'gdi32.lib', 'user32.lib'); ExtraDlls = @('opengl32.dll') },
  # OpenGL 4.x 探针 glprobe：只建隐藏窗口、不画任何东西（不 ShowWindow、不 SwapBuffers）；
  # 子命令 -caps 按生成的版本要求表核对 OpenGL 4.0～4.6 的扩展与常量。链 opengl32 导入库的
  # 原因与 wgltri 相同（运行时由同目录的 Mesa opengl32.dll 替身接管），gdi32/user32 本就在
  # $SystemDlls。x86 档的程序表白名单不含它，只编 ARM64 与 x64。
  @{ Name = 'glprobe';   Dir = Join-Path $TestsRoot 'glprobe';   ExtraLibs = @('opengl32.lib', 'gdi32.lib', 'user32.lib'); ExtraDlls = @('opengl32.dll') },
  # vkswap：隐藏窗口 + GDI StretchBlt 自检 + VK_KHR_win32_surface/VK_KHR_swapchain，链 user32/gdi32 导入库
  # （两者本就在 $SystemDlls，这里显式再列一遍）；-Validate 不跑它（同 wgltri）。
  @{ Name = 'vkswap';    Dir = Join-Path $TestsRoot 'vkswap';    ExtraLibs = @('user32.lib', 'gdi32.lib'); ExtraDlls = @('user32.dll', 'gdi32.dll') }
  # d3d11probe——DXGI EnumAdapters1 选适配器（缺省 Description 含 RK3588）→ D3D11CreateDevice 逐 FL 试 11_1→10_0 →
  # clear+staging 读回比对；-umd <dll> 可进程内握手 d3d10umd DLL（PC 冒烟）。链 dxgi+d3d11+user32 导入库（user32 是
  # 会话号/窗口站打印用，本就在 $SystemDlls）；-umd 路径要 WDK 的 d3d10umddi.h（ExtraIncludes，见 .DESCRIPTION
  # d3d11probe 段）；-Validate 不跑它（无 Vulkan 层路径）。另链 gdi32（-window 的 GDI 中心像素读回用
  # GetPixel；窗口/交换链本身只经 user32/dxgi，缺省套与其它模式不受影响，gdi32 本就在 $SystemDlls）。
  # 另链 winmm（-presentcaps 计时段 timeBeginPeriod(1) 收紧定时器分辨率，WARP 的 EVENT 查询
  # 要等下个节拍才完成）；$SystemDlls 没有 winmm.dll，随本条 ExtraDlls 放行依赖。
  # 另链 dbghelp（崩溃时 MiniDumpWriteDump 写小转储），同样随 ExtraDlls 放行系统 dbghelp.dll。
  @{ Name = 'd3d11probe'; Dir = Join-Path $TestsRoot 'd3d11probe'; ExtraLibs = @('dxgi.lib', 'd3d11.lib', 'user32.lib', 'gdi32.lib', 'winmm.lib', 'dbghelp.lib'); ExtraDlls = @('dxgi.dll', 'd3d11.dll', 'winmm.dll', 'dbghelp.dll');
     ExtraIncludes = @((Join-Path $WdkInc 'um'), (Join-Path $WdkInc 'shared')); ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'd3d11probe') 'd3d11probe') }
  # fmtprobe——DXGI 格式能力探针（-luid 选适配器照 d3d11probe；缺省列表模式打全格式的
  # CheckFormatSupport 位名 + MSAA 档 1/2/4/8，-smoke 对 9 个关键格式做 RT 清屏 / 采样读回烟测）。
  # 只链 dxgi+d3d11（无 user32/gdi32：不打会话信息）；d3dcompiler_47.dll 运行时动态取（不链导入库）。
  # 不需要 WDK 头（纯 D3D11 API，无 -umd 路径）。-Validate 不跑它（无 Vulkan 层路径）。
  # 另链 gdi32（缺省选适配器要查 D3DKMT_ADAPTERTYPE，D3DKMT* 在 gdi32 里；
  # gdi32.dll 本就在 $SystemDlls）。
  @{ Name = 'fmtprobe'; Dir = Join-Path $TestsRoot 'fmtprobe'; ExtraLibs = @('dxgi.lib', 'd3d11.lib', 'gdi32.lib'); ExtraDlls = @('dxgi.dll', 'd3d11.dll') },
  # capprobe——截屏探针：用桌面复制、Windows.Graphics.Capture 与 GDI 三种方法截一块显示器，
  # 逐帧按颜色判读（底色与 48x48 方块、黑帧、陈旧、其它），打印逐帧行与汇总行；-selftest 在电脑上用
  # 合成缓冲核判读函数。链 dxgi+d3d11 建桌面复制的设备，user32 枚举显示器与 DPI 感知，gdi32 的
  # BitBlt 一支，ole32 建 WIC 编码器、runtimeobject 取 WinRT 激活工厂（三者本就在 $SystemDlls 或经
  # api-ms-win-* 转发，只有 dxgi.dll、d3d11.dll 随本条 ExtraDlls 放行）。-method rec 是录屏：
  # cap_rec.c 用 Media Foundation 的 Sink Writer 编 H.264、Source Reader 读回（链 mfplat、mfreadwrite、
  # mfuuid 导入库，mfplat.dll 与 MFReadWrite.dll 随本条 ExtraDlls 放行），hw 组合另建 D3D12 设备管理器
  # （D3D12CreateDevice 在 d3d12.lib，d3d12.dll 本就在 $SystemDlls）。-method wb 是画面回读：
  # cap_wb.c 经管理级 Escape 0xE10 取 VOP2 写回通道的一帧，入出参结构取自 driver\rk3588gpu_wddm.h
  # （ExtraIncludes 加 driver\，与 vdecprobe 取共享头的方式相同）；D3DKMT* 在 gdi32 里，已在 ExtraLibs。
  # 不建窗口、不绘制；-Validate 不跑它（无 Vulkan 层路径）。只编 arm64 与 x64：x86 档的程序表白名单不含它。
  @{ Name = 'capprobe'; Dir = Join-Path $TestsRoot 'capprobe'; ExtraLibs = @('dxgi.lib', 'd3d11.lib', 'd3d12.lib', 'user32.lib', 'gdi32.lib', 'ole32.lib', 'runtimeobject.lib', 'mfplat.lib', 'mfreadwrite.lib', 'mfuuid.lib'); ExtraDlls = @('dxgi.dll', 'd3d11.dll', 'mfplat.dll', 'MFReadWrite.dll');
     ExtraSources = @((Join-Path (Join-Path $TestsRoot 'capprobe') 'cap_rec.c'), (Join-Path (Join-Path $TestsRoot 'capprobe') 'cap_wb.c'));
     ExtraIncludes = @($DriverDir) },
  # vkperf——算力（fma32/fma16/dot8 × 工作组数）、每种内存类型的读写拷贝带宽、空派发与空提交开销，
  # 每个测量值一行 RESULT。与 vkcompute 一样运行时加载 vulkan-1.dll，不链别的库；-Validate 不跑它（测性能，不测正确性）。
  @{ Name = 'vkperf'; Dir = Join-Path $TestsRoot 'vkperf'; ExtraLibs = @(); ExtraDlls = @() },
  # vkinterop——D3D11 共享 NT 纹理与 Vulkan 导入的双向核对。链 dxgi+d3d11 导入库
  # （两者都在 $SystemDlls）；Vulkan 侧运行时加载 vulkan-1.dll，不链导入库。不需要 WDK 头（只用 D3D11 API，
  # 没有 -umd 路径）；-Validate 不跑它（无 Vulkan 层路径、且它跑的是 D3D11/Vulkan 互操作）。
  @{ Name = 'vkinterop'; Dir = Join-Path $TestsRoot 'vkinterop'; ExtraLibs = @('dxgi.lib', 'd3d11.lib'); ExtraDlls = @('dxgi.dll', 'd3d11.dll') },
  # d3d9probe——D3D9 运行时探针（缺省 Direct3DCreate9Ex 打适配器、能力与 CreateDeviceEx(HAL) 返回码，
  # 列 rk3588gpu_umd*/d3d10warp/d3d9on12 模块；-9on12 走 Direct3DCreate9On12Ex；-warp 把 D3D12 设备建在
  # Microsoft Basic Render Driver 上，电脑上不依赖 GPU 厂商驱动）。链 dxgi+d3d9+d3d12+user32（dxgi/d3d12/user32
  # 都在 $SystemDlls，d3d9.dll 随 ExtraDlls 放行）；只用公开运行时 API，不需要 WDK 头；-Validate 不跑它（无
  # Vulkan 层路径）。三架构都编：D3D9 的主要场景是 32 位老游戏。
  # 另链 gdi32（-clear 的可见窗口类背景刷用 CreateSolidBrush 画红底，本就在 $SystemDlls）。
  @{ Name = 'd3d9probe'; Dir = Join-Path $TestsRoot 'd3d9probe'; ExtraLibs = @('dxgi.lib', 'd3d9.lib', 'd3d12.lib', 'user32.lib', 'gdi32.lib'); ExtraDlls = @('d3d9.dll');
     ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'd3d9probe') 'd3d9probe') }
  # gammaprobe——GDI 的 Get/SetDeviceGammaRamp 探针（-list、-ramp、-reset、-dry-run），
  # 不开窗口；链 gdi32+user32 导入库（两者本就在 $SystemDlls，这里显式再列一遍）；-Validate 不跑它
  # （无 Vulkan 层路径）。只编 arm64 与 x64：x86 档的程序表白名单不含它。
  @{ Name = 'gammaprobe'; Dir = Join-Path $TestsRoot 'gammaprobe'; ExtraLibs = @('gdi32.lib', 'user32.lib'); ExtraDlls = @('gdi32.dll', 'user32.dll') },
  # opmprobe——OPM 初始化探针（枚举显示器，对 OPM 与 COPP 两种语义各调一次
  # OPMGetVideoOutputsFromHMONITOR，对每个输出只调 StartInitialization 取证书长度，不调
  # FinishInitialization）。不开窗口、不碰注册表；链 dxva2+user32+ole32 导入库（dxva2.dll 随
  # ExtraDlls 放行依赖，user32/ole32 本就在 $SystemDlls）；-Validate 不跑它（无 Vulkan 层路径）。
  # 只编 arm64 与 x64：x86 档的程序表白名单不含它（与 gammaprobe 相同）。
  # 另链 dxgi+gdi32（缺省选适配器要枚举 DXGI 适配器并查 D3DKMT_ADAPTERTYPE，
  # 显示器对应的适配器 LUID 用 D3DKMTOpenAdapterFromGdiDisplayName 取；两者本就在 $SystemDlls）。
  @{ Name = 'opmprobe';   Dir = Join-Path $TestsRoot 'opmprobe';   ExtraLibs = @('dxva2.lib', 'user32.lib', 'ole32.lib', 'dxgi.lib', 'gdi32.lib'); ExtraDlls = @('dxva2.dll', 'user32.dll') },
  # clprobe——OpenCL 探针。-icd <DLL 路径> 用 LoadLibraryW 直接载入 ICD，经
  # clGetExtensionFunctionAddress 与平台分派表取入口；-loader 走 OpenCL.dll。列平台与设备，编一个
  # 向量加内核（源码嵌在程序里），100 万元素与 CPU 参考结果逐个比对，打 TEST 与 RESULT 行。
  # 不链 OpenCL.lib（入口全部运行时解析，ExtraLibs 为空，dumpbin 里没有 OpenCL.dll）；只踩
  # kernel32 与 ucrt；不开窗口。CL 头在 -I <Src>\include（$VkInclude 就是它）。三架构都编：
  # x86 版要上来判 32 位进程经 ARM64X 垫片的 x86 实体这条路（32 位调用约定不对时第一次经
  # 分派表调用就会破坏栈）。
  @{ Name = 'clprobe';   Dir = Join-Path $TestsRoot 'clprobe';   ExtraLibs = @(); ExtraDlls = @(); ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'clprobe') 'clprobe') }
  # vkgeom——几何着色器的离屏 Vulkan 验证（64×64、R8G8B8A8_UNORM、逐像素比对）。-gs 跑几何组：
  # 静态与动态形状、实例化、带索引与图元重启、四种邻接、间接与带计数的间接、写层号、写点大小。
  # 另有 -xfb 变换反馈组（固定与可变数量、续写、截断、多缓冲、两条流与 4 条流、按字节数绘制、
  # provoking vertex）与 -stats 管线统计组（9 个计数位逐位与全部打开）。
  # 另有 -raster 光栅化补齐组（视口个数 1、2、4、16 的视口号与裁剪框、越界视口号 15 与 16、
  # 写层号的直接与间接绘制、8 个裁剪距离与剔除距离、LINE 与 POINT 加四种剔除与两种正面方向、
  # 每个采样数的自定义采样位置）。
  # 另有 -sidefx 有副作用的顶点着色器组（顶点段与几何段的存储缓冲写与原子计数，
  # 结果从存储缓冲读回）。
  # 不链导入库（运行时载入 vulkan-1.dll）；不开窗口。只编 arm64 与 x64：x86 档的程序表白名单不含它
  # （与 gammaprobe 相同）。
  @{ Name = 'vkgeom';    Dir = Join-Path $TestsRoot 'vkgeom';    ExtraLibs = @(); ExtraDlls = @(); ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'vkgeom') 'vkgeom') },
  # vkray——加速结构与属性查询的离屏 Vulkan 验证（第一段）：设备与特性、三类几何在七个叶数上的
  # accelerationStructureSize、构建、压缩、序列化往返、原地与异地更新、四种属性查询。不链导入库
  # （运行时载入 vulkan-1.dll）；不开窗口、不绘制任何东西。只编 arm64 与 x64：x86 档的程序表白名单
  # 不含它（与 gammaprobe 相同）。
  @{ Name = 'vkray';     Dir = Join-Path $TestsRoot 'vkray';     ExtraLibs = @(); ExtraDlls = @(); ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'vkray') 'vkray') },
  # clinterop——OpenCL 与 D3D11 的互操作（luid、extmem、extsema 三项）。
  # 与 clprobe 一样 -icd <DLL 路径> / -loader 两种载入、入口全部运行时解析，不链 OpenCL.lib
  # （dumpbin 里没有 OpenCL.dll）；D3D11、D3D12 与 DXGI 链导入库（dxgi.dll 与 d3d12.dll
  # 本就在 $SystemDlls，d3d11.dll 随本条 ExtraDlls 放行，d3d12.dll 不必再列）。用 d3d11_4.h 的
  # 5 代设备与 4 代上下文（共享栅栏）与 d3d12.h 的 D3D12CreateDevice、ID3D12Fence
  # （extsema12 导入 D3D12 栅栏、导出 CL 信号量）；不需要 WDK 头；不开窗口。三架构都编：
  # 包里有 x86 的 RusticlOpenCL 与 rk3588gpu_umd12 实体，32 位进程经 ARM64X 垫片装载它们，
  # 共享栅栏的判据（docs\umd-common\kmod-win\sync\board-checks.psd1 的 share-interop）按
  # 三个架构展开，缺 x86 这一份时那一步判 INVALID。
  # D3D10、D3D9Ex 与 OpenGL 三组各编一个源文件：clinterop_d3d10.c、clinterop_dx9.c 与
  # clinterop_gl.c 各编一个 obj（ExtraSources），链 d3d10_1.lib、d3d9.lib 与 opengl32.lib
  # （d3d10.dll、d3d10_1.dll、d3d9.dll 与 opengl32.dll 随 ExtraDlls 放行；gdi32.dll 本就在
  # $SystemDlls，像素格式用；dxva2.dll 由 dx9dev 运行时取 DXVAHD_CreateDevice，不链导入库）。
  # D3D9 的设备建在 1x1 的隐藏窗口上，从不显示、不 Present，窗口用 user32.lib（user32.dll
  # 本就在 $SystemDlls）；D3D10 不建窗口。OpenGL 的 WGL 上下文建在另一个 1x1 的隐藏窗口上，
  # 从不显示、不 SwapBuffers。
  # 第四组是与本项目 Vulkan 驱动互操作的对端（vkexport、vkuuid），编在 clinterop_vk.c（ExtraSources）：
  # 不链 vulkan-1.lib（三架构都没有导入库，与 vkinterop 条目相同），入口全部经 LoadLibraryW("vulkan-1.dll")
  # 与 vkGetInstanceProcAddr 运行时取，取不到时那两项记 SKIP 并写原因；vulkan-1.dll 不进 ExtraDlls
  # （用系统目录装的那一份，与 vkinterop 相同）。它与 extmem 一样按 CL 设备的 LUID 选设备。
  @{ Name = 'clinterop'; Dir = Join-Path $TestsRoot 'clinterop'; ExtraLibs = @('d3d11.lib', 'd3d12.lib', 'dxgi.lib', 'd3d10_1.lib', 'd3d9.lib', 'user32.lib', 'opengl32.lib', 'gdi32.lib'); ExtraDlls = @('d3d11.dll', 'd3d10.dll', 'd3d10_1.dll', 'd3d9.dll', 'opengl32.dll');
     ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'clinterop') 'clinterop') }
  # fl11probe——D3D11 功能等级 11 探针的公共框架：选适配器（缺省 Description 含 RK3588；
  # -warp / -luid / -swdll <dll> 软件屏）→ 按 -fl 11_0|11_1 建被测设备、同等级 WARP 参照设备 →
  # 两边同跑负载、STAGING 读回、逐字节/按容差/按集合比对。链 dxgi+d3d11 导入库（d3d11.dll 随
  # ExtraDlls 放行，dxgi.dll 本就在 $SystemDlls）；d3dcompiler_47.dll 运行时动态取（不链导入库，
  # 同 fmtprobe）；不需要 WDK 头（纯 D3D11 API，无 -umd 路径）。-Validate 不跑它（无 Vulkan 层路径）。
  # 三架构都编（x86 白名单加它）：x86 的调用约定与结构体对齐由 dumpbin 的 machine 核对兜底。
  # 另链 gdi32（缺省选适配器要查 D3DKMT_ADAPTERTYPE，D3DKMT* 在 gdi32 里；
  # gdi32.dll 本就在 $SystemDlls）。
  @{ Name = 'fl11probe'; Dir = Join-Path $TestsRoot 'fl11probe'; ExtraLibs = @('dxgi.lib', 'd3d11.lib', 'gdi32.lib'); ExtraDlls = @('d3d11.dll') }
  # d3d12probe——D3D12 探针（-caps 列 DXGI 与 DXCore 适配器、四个接口的 KMT 用户态驱动名、
  # 四个功能等级的 D3D12CreateDevice 返回码与期间装载/卸载的 DLL、建出设备时的能力；-warp 只测 WARP
  # 适配器，电脑自测）。链 dxgi+d3d12+dxcore+gdi32+user32+dwmapi+ole32 导入库（dxgi/d3d12/gdi32/user32
  # 本就在 $SystemDlls，dxcore.dll 与 dwmapi.dll 随本条 ExtraDlls 放行依赖；ole32 供 -vdecjpeg 用 WIC 参照时的
  # CoCreateInstance）；只用 SDK 的头（D3DKMT* 在
  # SDK 的 shared\d3dkmthk.h；DXCore 的 SDK 头在 C 模式不展开，接口定义由 d3d12probe.c 自带）。
  # 只有 -present 与 -dflip 两组开窗口（user32 建窗口，dwmapi 等合成器出帧），画面见 d3d12probe.c 的 -h；
  # 其余各组不开窗口；都不碰注册表；
  # 三架构都编：32 位进程直接装载 x86 实体（UserModeDriverNameWow 的第 4 项），调用约定与结构布局
  # 由 dumpbin 的 machine 核对与开发板上的每组末行兜底。
  # Exports = @()：编完用 dumpbin /exports 核对没有任何导出（不带 D3D12SDKVersion，系统运行时）。
  # 视频各组的码流、解析、源图样与期望值按相对 #include 取 vdecprobe 与 vencprobe 的纯逻辑头（InputDirs）。
  @{ Name = 'd3d12probe'; Dir = Join-Path $TestsRoot 'd3d12probe'; ExtraLibs = @('dxgi.lib', 'd3d12.lib', 'dxcore.lib', 'gdi32.lib', 'user32.lib', 'dwmapi.lib', 'ole32.lib'); ExtraDlls = @('dxcore.dll', 'user32.dll', 'dwmapi.dll'); Exports = @();
     InputDirs = @((Join-Path $TestsRoot 'vdecprobe'), (Join-Path $TestsRoot 'vencprobe')); ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'd3d12probe') 'd3d12probe') },
  # d3d12probe-agility——同一份 d3d12probe.c，定义 D12P_AGILITY=<SDK 版本> 后导出 D3D12SDKVersion 与 D3D12SDKPath，
  # 系统的 d3d12.dll 从 exe 目录的 D3D12\ 装载 Agility SDK 运行时 D3D12Core.dll（版本 620 取自运行时包
  # microsoft.direct3d.d3d12.1.620.2 的 d3d12.h：D3D12_SDK_VERSION）。exe 带导出时链接器会写导入库，
  # 导入库放进 obj 目录（Exports 非空时链接加 /IMPLIB）。编完核对恰好这两个导出。读到的目录与 d3d12probe 相同。
  @{ Name = 'd3d12probe-agility'; Dir = Join-Path $TestsRoot 'd3d12probe'; Source = 'd3d12probe.c'; Defines = @('D12P_AGILITY=620'); ExtraLibs = @('dxgi.lib', 'd3d12.lib', 'dxcore.lib', 'gdi32.lib', 'user32.lib', 'dwmapi.lib', 'ole32.lib'); ExtraDlls = @('dxcore.dll', 'user32.dll', 'dwmapi.dll'); Exports = @('D3D12SDKPath', 'D3D12SDKVersion');
     InputDirs = @((Join-Path $TestsRoot 'vdecprobe'), (Join-Path $TestsRoot 'vencprobe')); ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'd3d12probe') 'd3d12probe') },
  # dmlprobe——DirectML 的算子探针：逐元素加（fp32 与 fp16）、GEMM、卷积，结果与 CPU 参照逐位比对；
  # 按适配器类型选本 GPU（有渲染能力、不是虚拟显示器），-warp 只测 WARP，电脑自检。DirectML.h
  # 只有 C++ 接口，源文件是 .cpp（编译时另加 /std:c++17 /EHsc）；DMLCreateDevice1 运行时经
  # LoadLibraryW 取，不链 DirectML.lib。链 dxgi+d3d12+gdi32 的导入库（选适配器、建 D3D12 设备、
  # 查 D3DKMT 的适配器类型，三者本就在 $SystemDlls）。不开窗口、不绘制；只编 arm64 与 x64：
  # x86 档的程序表白名单不含它。
  @{ Name = 'dmlprobe'; Dir = Join-Path $TestsRoot 'dmlprobe'; ExtraLibs = @('dxgi.lib', 'd3d12.lib', 'gdi32.lib'); ExtraDlls = @() },
  # ortdmlprobe——ONNX Runtime 的 DirectML 与 CPU 两个执行提供程序的探针：在内存里建
  # Y = MatMul(X(4x8), W(8x4)) + B(4) 的图，两个执行提供程序各跑一次，与期望值逐位比对。
  # ONNX Runtime 的入口全部运行时经 LoadLibraryW 取，不链导入库；链 dxgi+d3d12+gdi32+version
  # 的导入库（选适配器、查 D3DKMT 的适配器类型、读 DLL 的文件版本，四者本就在 $SystemDlls），
  # IID_* 与 GUID 由 dxguid.lib 提供（静态库，不带 DLL 依赖）。
  # 头目录由 -OrtInclude 给出（NuGet 包的 build\native\include），不复制进仓库；
  # dumpbin 的依赖表里只有系统 DLL。不开窗口、不绘制；只编 arm64 与 x64：
  # x86 档的程序表白名单不含它。
  @{ Name = 'ortdmlprobe'; Dir = Join-Path $TestsRoot 'ortdmlprobe'; ExtraLibs = @('dxgi.lib', 'd3d12.lib', 'gdi32.lib', 'version.lib', 'dxguid.lib'); ExtraDlls = @();
     ExtraIncludes = @($OrtInclude | Where-Object { $_ }) },
  # vdecprobe——视频解码探针的骨架。按 LUID 找本驱动适配器（缺省自动选回答 QKGR 标识块的那个），
  # 建设备，在节点 1（DXGK_ENGINE_TYPE_VIDEO_DECODE）建视频上下文，提交寄存器写表；两组测试：-reject（每条拒绝
  # 规则一张写表，期望提交被拒）与 -empty（空写表，期望作业按序完成）。判据只看提交的返回码与驱动日志
  # （Escape 0x801 GET_LOG，管理级码 → 要以管理员运行）；本程序一笔视频寄存器都不读不写、不建分配与栅栏、
  # 不开窗口、屏幕上不绘制任何内容。D3DKMT* 在 gdi32 里（本就在 $SystemDlls），这里另链 gdi32.lib；共享头
   # driver\rk3588gpu_wddm.h 由源文件的相对 #include 取；寄存器库的源文件按名字包含它，所以另加 -I driver\。
    # -d3d11caps 另链 d3d11+dxgi+mfplat+mfuuid 导入库（选适配器与建带视频标志的设备用 dxgi+d3d11，DXVA2 的
    # profile 与 crypto 的 GUID 由 mfuuid 提供，MF 的入口由 mfplat 提供；dxgi.dll/gdi32.dll 本就在 $SystemDlls，
    # d3d11.dll、mfplat.dll 随本条 ExtraDlls 放行依赖）。三架构都编、都链这几套系统导入库。
    # -d3d11mf 另链 mf+ole32（MFStartup/MFCreateDXGIDeviceManager 由 mfplat.dll 导出、CoInitializeEx/
    # CoCreateInstance 由 ole32.dll 导出，两者依赖已在 ExtraDlls 与本 $SystemDlls 覆盖），三架构都链。
    # -d3d9caps 与 -d3d9dec 另链 d3d9+dxva2+user32 导入库（Direct3DCreate9Ex 与 IDirect3DDevice9Ex 由 d3d9.dll
    # 导出，DXVA2CreateVideoService 与 IDirectXVideoDecoderService 由 dxva2.dll 导出，CreateDeviceEx 要一个不显示的
    # 焦点窗口，窗口类与窗口由 user32.dll 导出；d3d9.dll 与 dxva2.dll 不在 $SystemDlls，随本条 ExtraDlls 放行依赖），
    # 三架构都链。
    @{ Name = 'vdecprobe'; Dir = Join-Path $TestsRoot 'vdecprobe'; ExtraLibs = @('gdi32.lib', 'd3d11.lib', 'dxgi.lib', 'mfplat.lib', 'mfuuid.lib', 'mf.lib', 'ole32.lib', 'd3d9.lib', 'dxva2.lib', 'user32.lib'); ExtraDlls = @('d3d11.dll', 'mfplat.dll', 'd3d9.dll', 'dxva2.dll');
      ExtraSources = $VcodecSources; ExtraIncludes = @($VcodecDir, $DriverDir) },

  # vkvdec——Vulkan 视频解码探针（-caps、-sync、-h264；其余格式与错误码流的组也在同一程序里）。
  # 只经 Vulkan 加载器装载 vulkan-1.dll（不链导入库），离屏、不开窗口、
  # 屏幕上不绘制任何内容；码流与逐帧摘要取自 vdecprobe 的向量头（只包含头文件，不编
  # vdecprobe 的源文件），所以包含路径加 vdecprobe 目录。只编 x64 与 ARM64（x86 档的
  # 程序表白名单不含它）。
  @{ Name = 'vkvdec'; Dir = Join-Path $TestsRoot 'vkvdec'; ExtraLibs = @(); ExtraDlls = @();
     ExtraIncludes = @((Join-Path $TestsRoot 'vdecprobe')); InputDirs = @((Join-Path $TestsRoot 'vdecprobe')) },

  # vkvenc——Vulkan 视频编码探针（-caps、-params、-h264；H.265、码率、错误与同步的
  # 组由后续小单加进同一程序）。只经 Vulkan 加载器装载 vulkan-1.dll（不链导入库），
  # 离屏、不开窗口、屏幕上不绘制任何内容；源画面在 CPU 上生成，写入编码输入图像与
  # -out 目录的 .nv12，每帧的反馈与片从码流缓冲读回、与取回的参数集拼成 .h264。
  # 只编 x64 与 ARM64（x86 档的程序表白名单不含它）。
  @{ Name = 'vkvenc'; Dir = Join-Path $TestsRoot 'vkvenc'; ExtraLibs = @(); ExtraDlls = @() },

  # vencprobe——视频编码探针（编码寄存器库的写表经 D3DKMT 交到编码节点，再按系统 MF 的 H.264
  # 解码器解出的帧与码流的语法核对判定）。组：-selftest、-reject、-h264e、-fault、-verify、-dump（各组的
  # 内容见 vencprobe\vencprobe.c 的文件头）；x64 档编完另跑一次 -dump -c 核对入库的数据头（见 3.5 节）。
  # 链的导入库与 vdecprobe 同一条（dxgi+d3d11 选适配器
  # 与建带视频标志的设备，mfplat 给 MF 的入口，mfuuid 给 GUID，ole32 给 COM，gdi32 给 D3DKMT；
  # d3d11.dll、mfplat.dll 随本条 ExtraDlls 放行依赖），另加 wmcodecdspuuid（CLSID_CMSH264DecoderMFT
  # 的 GUID 在那份库里，它是纯静态的 GUID 库、不带 DLL 依赖）。寄存器库的源文件取
  # src\rockchip\venc\ 下除 *_test.c 之外的 .c，包含路径含该目录与槽位 driver\。不开窗口、
  # 屏幕上不绘制任何内容。H.264 与 HEVC 的向量、语法与码流生成按相对 #include 取 vdecprobe 的纯逻辑头（InputDirs）。
  @{ Name = 'vencprobe'; Dir = Join-Path $TestsRoot 'vencprobe'; ExtraLibs = @('gdi32.lib', 'd3d11.lib', 'dxgi.lib', 'mfplat.lib', 'mfuuid.lib', 'mf.lib', 'ole32.lib', 'wmcodecdspuuid.lib'); ExtraDlls = @('d3d11.dll', 'mfplat.dll');
     ExtraSources = $VencSources; ExtraIncludes = @($VencDir, $DriverDir); InputDirs = @((Join-Path $TestsRoot 'vdecprobe')) },

  # vdecprobe_test——探针纯逻辑部分（码流生成、解析、DXVA 填写）的电脑单测，见同目录的
  # vdecprobe_test.c。只吃普通数据、不调系统接口，所以不链任何导入库（只踩 kernel32 与 ucrt）。
  # 只编 x64 档，且编完立刻跑一遍：失败即构建失败。
  @{ Name = 'vdecprobe_test'; Dir = Join-Path $TestsRoot 'vdecprobe'; ExtraLibs = @(); ExtraDlls = @();
     ExtraSources = @(Get-ProbeParts (Join-Path $TestsRoot 'vdecprobe') 'vdecprobe_test') },
  # vencprobe_test——编码探针纯逻辑部分（vencprobe\vencprobe_core.h：源图样、PSNR、MD5、语法核对与期望值、
  # 段表与切拍、.md5 行、按片段取驱动日志的行、护栏页，以及 HEVC 的段表、几何与语法核对）的电脑单测，见
  # vencprobe\vencprobe_test.c。只吃普通数据、不调系统接口，所以不链任何导入库（只踩 kernel32 与 ucrt）；只读包含 vdecprobe 的纯逻辑头与同目录的数据头
  # vencprobe_dump_data.h。HEVC 的参数集用例要编码库写出的 VPS、SPS 与 PPS，因此与 vencprobe 一样编进
  # src\rockchip\venc\ 下除 *_test.c 之外的 .c（取法见上），包含路径含该目录与槽位 driver\。
  # 只编 x64 档，且编完立刻跑一遍：失败即构建失败。vdecprobe 的纯逻辑头按相对 #include 读（InputDirs）。
  @{ Name = 'vencprobe_test'; Dir = Join-Path $TestsRoot 'vencprobe'; ExtraLibs = @(); ExtraDlls = @();
     ExtraSources = @($VencSources) + @(Get-ProbeParts (Join-Path $TestsRoot 'vencprobe') 'vencprobe_test'); ExtraIncludes = @($VencDir, $DriverDir); InputDirs = @((Join-Path $TestsRoot 'vdecprobe')) },
  # vdecvecgen——用系统 Media Foundation 的 H.264 编码器生成向量头，-mp4 用 MF 的 Sink Writer
  # 写短片。链 mf/mfplat/mfuuid/ole32 的导入库（MFStartup、MFT 与 COM 的入口），-mp4 的
  # MFCreateSinkWriterFromURL 由 mfreadwrite.lib 提供，运行依赖 MFReadWrite.dll；mf.dll、
  # mfplat.dll、MFReadWrite.dll 随本条 ExtraDlls 放行依赖。
  # 系统编码器与解码器只在电脑上存在，因此只编 x64 档；不开窗口、不碰注册表。
  @{ Name = 'vdecvecgen'; Dir = Join-Path $TestsRoot 'vdecprobe'; ExtraLibs = @('mf.lib', 'mfplat.lib', 'mfreadwrite.lib', 'mfuuid.lib', 'ole32.lib'); ExtraDlls = @('mf.dll', 'mfplat.dll', 'MFReadWrite.dll') },

  # hmftprobe——硬件编码 MFT 的枚举探针（list、register、unregister、selftest，见 hmftprobe\hmftprobe.c 的
  # 文件头）。MFTEnumEx、MFTEnum2、MFTRegister、MFGetMFTMerit 与属性仓由 mfplat 提供，CoInitializeEx 与
  # StringFromGUID2 由 ole32 提供，适配器表由 dxgi 提供，注册表由 advapi32 提供（ole32、dxgi、advapi32 本就在
  # $SystemDlls，mfplat.dll 随本条 ExtraDlls 放行依赖）。不开窗口、不绘制；list 与 selftest 不写注册表。
  # hmfttest——最小测试 MFT（DLL，Kind = 'dll'）：链接加 /DLL 与 /DEF:hmfttest.def，产物为 hmfttest.dll，
  # 导入库放 obj 目录。两项同在 hmftprobe 目录，三架构都编：x86 版供 32 位进程判注册与激活
  # （注册值在 WOW6432Node 里的位置见 docs\video\encode\mft-x86\design.md）。
  @{ Name = 'hmftprobe'; Dir = Join-Path $TestsRoot 'hmftprobe'; ExtraLibs = @('mfplat.lib', 'mfuuid.lib', 'ole32.lib', 'dxgi.lib', 'advapi32.lib'); ExtraDlls = @('mfplat.dll') },
  @{ Name = 'hmfttest'; Dir = Join-Path $TestsRoot 'hmftprobe'; Kind = 'dll'; Def = 'hmfttest.def'; ExtraLibs = @('mfplat.lib', 'mfuuid.lib', 'ole32.lib'); ExtraDlls = @('mfplat.dll') },

  # hmftenc——硬件编码 MFT 的端到端编码探针（用法见 hmftprobe\hmftenc.c 的文件头）。Sink Writer 与 Source Reader
  # 用 mfreadwrite；ICodecAPI 的接口号用 strmiids；系统 H.264 解码器的 CLSID 用 wmcodecdspuuid；D3DKMT 查适配器类型
  # 用 gdi32。源图样、PSNR 下限与语法核对取 vencprobe 的纯逻辑头，因此 -I tests\vencprobe。三架构都编。
  # vencprobe 的纯逻辑头又按相对 #include 读 vdecprobe 的头，两个目录都在 InputDirs 里。
  @{ Name = 'hmftenc'; Dir = Join-Path $TestsRoot 'hmftprobe'; ExtraLibs = @('mfplat.lib', 'mfuuid.lib', 'mfreadwrite.lib', 'ole32.lib', 'strmiids.lib', 'dxgi.lib', 'd3d12.lib', 'd3d11.lib', 'gdi32.lib', 'wmcodecdspuuid.lib'); ExtraDlls = @('mfplat.dll', 'd3d12.dll', 'd3d11.dll', 'MFReadWrite.dll');
     ExtraIncludes = @((Join-Path $TestsRoot 'vencprobe')); InputDirs = @((Join-Path $TestsRoot 'vencprobe'), (Join-Path $TestsRoot 'vdecprobe')) },

  # mjpgprobe——硬件 MJPEG 解码 MFT 的探针（list、-dll 与 -enum 两种激活、异步事件循环、内置图解码与 WIC
  # 比对，见 mjpgprobe\mjpgprobe.c 的文件头）。MFT 的枚举与激活用 mfplat 的 MFTEnumEx/MFTEnum2，设备与
  # 设备管理器用 d3d11，适配器表用 dxgi，COM 与 CoTaskMemFree 用 ole32，适配器类型位用 gdi32（D3DKMT*，
  # gdi32.dll 本就在 $SystemDlls，dxgi.dll 与 d3d11.dll 也在，mfplat.dll 随本条 ExtraDlls 放行依赖）。
  # WIC 的平面参照经 COM 建（CLSID 在源文件里本地固化），不链 windowscodecs 导入库。
  # 内置图、JPEG 头解析与 PSNR 的算术取 tests\vdecprobe\vdecprobe_jpeg.h（相对 #include），MFT 的注册值取
  # mft\mjpgdec\mjpgreg.h，适配器选择取 tests\common\adapterpick.h。不开窗口、不绘制任何内容、不写注册表。
  # 三架构都编：x86 版判 32 位进程经 WOW6432Node 的注册与激活。vdecprobe 目录在 InputDirs 里。
  @{ Name = 'mjpgprobe'; Dir = Join-Path $TestsRoot 'mjpgprobe'; ExtraLibs = @('mfplat.lib', 'mfuuid.lib', 'ole32.lib', 'dxgi.lib', 'd3d11.lib', 'gdi32.lib'); ExtraDlls = @('mfplat.dll', 'd3d11.dll');
     InputDirs = @((Join-Path $TestsRoot 'vdecprobe')) },

  # castsim——投屏旁路探针（用法见 castsim\castsim.c 的文件头）：不经 Wi-Fi 与接收端，按投屏宿主录到的次序重放
  # 取帧、转换、映射与编码。设备与视频处理用 d3d11，适配器表用 dxgi，编码器的 D3D12 设备管理器用 d3d12，MFT 枚举与
  # 样本用 mfplat 与 mfuuid，ICodecAPI 的接口号用 strmiids，系统 H.264 解码器的 CLSID 用 wmcodecdspuuid，
  # D3DKMT 查适配器类型用 gdi32。着色器预编译在 castsim_dxbc.h（hlsl\castsim.hlsl，由 gen-castsim-shaders.ps1 生成）。
  # 解码核对取 vencprobe 的纯逻辑头，vencprobe 又按相对 #include 读 vdecprobe 的头，两个目录都在 InputDirs 里。
  # 只编 arm64 与 x64（x86 档的程序表白名单不含它）；不开窗口，屏幕上不绘制任何内容。
  @{ Name = 'castsim'; Dir = Join-Path $TestsRoot 'castsim'; ExtraLibs = @('d3d11.lib', 'dxgi.lib', 'd3d12.lib', 'mfplat.lib', 'mfuuid.lib', 'ole32.lib', 'strmiids.lib', 'wmcodecdspuuid.lib', 'gdi32.lib'); ExtraDlls = @('d3d11.dll', 'd3d12.dll', 'mfplat.dll');
     ExtraIncludes = @((Join-Path $TestsRoot 'vencprobe')); InputDirs = @((Join-Path $TestsRoot 'vencprobe'), (Join-Path $TestsRoot 'vdecprobe')) },
  # castsim_test——计数标记（castsim\castmark.h）与旁路探针纯逻辑（castsim\castsim_core.h）的电脑单测。
  # 只吃普通数据、不调系统接口，所以不链任何导入库（只踩 kernel32 与 ucrt）。只编 x64 档，且编完立刻跑一遍：失败即构建失败。
  @{ Name = 'castsim_test'; Dir = Join-Path $TestsRoot 'castsim'; ExtraLibs = @(); ExtraDlls = @() },

  # adapterpick_test——公共选法（tests\common\adapterpick.h）的电脑单测。
  # 只吃普通数据、不调系统接口，所以不链任何导入库（只踩 kernel32 与 ucrt）。
  # 只编 x64 档，且编完立刻跑一遍：失败即构建失败。
  @{ Name = 'adapterpick_test'; Dir = Join-Path $TestsRoot 'common'; ExtraLibs = @(); ExtraDlls = @() }
  # glprobe_test——探针纯函数部分（glprobe\glprobe_core.h 与生成的版本要求表）的电脑单测，
  # 见同目录的 glprobe_test.c。只吃普通数据、不调系统接口，所以不链任何导入库（只踩 kernel32 与 ucrt）。
  # 只编 x64 档，且编完立刻跑一遍：失败即构建失败。
  @{ Name = 'glprobe_test'; Dir = Join-Path $TestsRoot 'glprobe'; ExtraLibs = @(); ExtraDlls = @() }

  # vkprofile——Vulkan 档案核对探针（源文件是 vkprofile.cpp）。用 SDK 的 vulkan_profiles.hpp 对选中的物理设备
  # 逐份判定 VP_KHR_roadmap_2022/2024/2026，输出 PROFILE、MISSING、BLOCK 与 RESULT 行；不开窗口、不绘制。
  # 只经加载器装载 vulkan-1.dll（不链导入库）。SourceExt 让编译取 .cpp；PreIncludes 把 SDK 的 Include 排在
  # $CFlags 的 -I <Src>\include 之前（库头与 SDK 的 vulkan.h 同版本生成）。只编 x64 与 ARM64：x86 档的程序表
  # 白名单不含它。
  @{ Name = 'vkprofile'; Dir = Join-Path $TestsRoot 'vkprofile'; ExtraLibs = @(); ExtraDlls = @();
     SourceExt = '.cpp'; PreIncludes = @($VkProfileSdkInc) }

  # d3d11bench、d3d12bench、vkbench、glbench——图形性能基准的四个程序：五个离屏场景（填充、
  # 纹理、着色器算力、几何吞吐、绘制调用开销），场景常量、校准、读回核对与输出行都在
  # gfxbench\bench_common.h，着色器在 gfxbench\（hlsl\bench.hlsl 编成 bench_dxbc.h 与
  # bench_dxil.h，glsl\ 编成 *.spv 与 *_spv.h）。d3d11bench 链 dxgi 与 d3d11，d3d12bench 链
  # dxgi 与 d3d12，glbench 链 opengl32、gdi32 与 user32（建一个从不显示的窗口拿 WGL 上下文），
  # vkbench 只经加载器装载 vulkan-1.dll、不链导入库。四个程序都不建可见窗口、屏幕上不绘制
  # 任何内容；-Validate 只对 vkbench 有意义（另外三个见 4 节的跳过表）。
  @{ Name = 'd3d11bench'; Dir = Join-Path $TestsRoot 'gfxbench'; ExtraLibs = @('dxgi.lib', 'd3d11.lib'); ExtraDlls = @('dxgi.dll', 'd3d11.dll') },
  @{ Name = 'd3d12bench'; Dir = Join-Path $TestsRoot 'gfxbench'; ExtraLibs = @('dxgi.lib', 'd3d12.lib'); ExtraDlls = @('dxgi.dll', 'd3d12.dll') },
  @{ Name = 'vkbench'; Dir = Join-Path $TestsRoot 'gfxbench'; ExtraLibs = @(); ExtraDlls = @() },
  @{ Name = 'glbench'; Dir = Join-Path $TestsRoot 'gfxbench'; ExtraLibs = @('opengl32.lib', 'gdi32.lib', 'user32.lib'); ExtraDlls = @('opengl32.dll', 'gdi32.dll', 'user32.dll') },
  # x-iss-umc-kmod-t564-synth——一次性探针（定因后删）：五类合成 D3D12 负载
  # （-mt 多线程多分配器、-reset 提交后立即 Reset、-upload 上传缓冲增长与大块重建、-xq 拷贝与图形
  # 队列交叉、-present 高频 Present + 每帧提交/复位）。链 dxgi+d3d12+user32+gdi32 导入库（四者都在
  # $SystemDlls，ExtraDlls 为空）；只用 SDK 头，不要 WDK 头；只有 -present 开 64x64 静态灰窗（控制台
  # 会话），其余类离屏。只编 arm64 与 x64：x86 档的程序表白名单（第 513 行）不含它。
  @{ Name = 'x-iss-umc-kmod-t564-synth'; Dir = Join-Path $TestsRoot 'x-iss-umc-kmod-t564-synth';
     ExtraLibs = @('dxgi.lib', 'd3d12.lib', 'user32.lib', 'gdi32.lib'); ExtraDlls = @() }
)
# x86 只交付多架构验收使用的程序（vkmini、vkgfx、wgltri、d3d9probe、clprobe、clinterop、fl11probe、d3d12probe、d3d12probe-agility、vdecprobe、hmftprobe、hmfttest、hmftenc 与 mjpgprobe），不借此声明其它测试程序支持 32 位。
$BuildPrograms = @($Programs | Where-Object { $Arch -ne 'x86' -or @('vkmini', 'vkgfx', 'wgltri', 'd3d9probe', 'clprobe', 'clinterop', 'fl11probe', 'd3d12probe', 'd3d12probe-agility', 'vdecprobe', 'hmftprobe', 'hmfttest', 'hmftenc', 'mjpgprobe') -contains $_.Name } |
  Where-Object { $_.Name -notin @('adapterpick_test', 'glprobe_test', 'vdecprobe_test', 'vencprobe_test', 'castsim_test', 'vdecvecgen') -or $Arch -eq 'x64' })

function Fail([string] $Msg) {
  Write-Host "build-tests.ps1: $Msg" -ForegroundColor Red
  exit 1
}
if ($Validate -and $Arch -ne 'x64') { Fail '-Validate requires -Arch x64; Vulkan SDK validation runs on the PC' }
function Sha([string] $Path) {
  $fs = [IO.File]::OpenRead($Path)
  try {
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($fs)).ToLowerInvariant()
  } finally {
    $fs.Dispose()
  }
}

# -Only：选中的程序。名字是 mesa\tests\ 下的目录名，必须在本架构的程序表里（x86 只有少数几个）。
$Selected = $BuildPrograms
$explicitWant = @()
if ($Only.Count) {
  $want = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
  $explicitWant = $want
  $known = @($BuildPrograms | ForEach-Object { $_.Name })
  $unknown = @($want | Where-Object { $known -notcontains $_ })
  if ($unknown.Count -or -not $want.Count) {
    Fail "-Only: no program named '$($unknown -join ', ')' for -Arch $Arch; available: $($known -join ', ')"
  }
  $Selected = @($BuildPrograms | Where-Object { $want -contains $_.Name })
}
if ($NoAutoAgility -and ($explicitWant -notcontains 'd3d12probe-agility')) {
  $Selected = @($Selected | Where-Object { $_.Name -ne 'd3d12probe-agility' })
}
if ($Selected.Name -contains 'd3d11probe') {
  foreach ($d in @((Join-Path $WdkInc 'um'), (Join-Path $WdkInc 'shared'))) {
    if (-not (Test-Path -LiteralPath $d)) { throw "缺 WDK 头目录 $d（d3d11probe 编译要）" }
  }
}
if ($Selected.Name -contains 'vdecprobe' -and -not (Test-Path -LiteralPath $VcodecDir)) {
  Fail "缺目录 $VcodecDir（vdecprobe 要编寄存器库 src\rockchip\vcodec\ 下的 .c；用 -Src 指向含该目录的 mesa 源码树）"
}
if ($Selected.Name -contains 'ortdmlprobe') {
  if (-not $OrtInclude) { Fail 'ortdmlprobe 要 ONNX Runtime 的头目录，用 -OrtInclude 指向 NuGet 包的 build\native\include（只读，不复制进仓库）' }
  if (-not (Test-Path -LiteralPath (Join-Path $OrtInclude 'onnxruntime_c_api.h'))) {
    Fail "缺 $OrtInclude\onnxruntime_c_api.h（ortdmlprobe 要 ONNX Runtime 的 C 头与 dml_provider_factory.h）"
  }
}
if ($Selected.Name -contains 'vencprobe' -and -not (Test-Path -LiteralPath $VencDir)) {
  Fail "缺目录 $VencDir（vencprobe 要编寄存器库 src\rockchip\venc\ 下的 .c；用 -Src 指向含该目录的 mesa 源码树）"
}
# vkprofile 要 SDK 的 Include（vulkan_profiles.hpp）。目录不在时只跳过这一个程序并打印一行原因，
# 其余程序照常编、照常核对；-Only 只点名 vkprofile 时得 programs=0。
if ($Selected.Name -contains 'vkprofile' -and -not (Test-Path -LiteralPath $VkProfileSdkInc)) {
  Write-Host "build-tests.ps1: skipping vkprofile: missing $VkProfileSdkInc (SDK headers for vulkan_profiles.hpp)"
  $Selected = @($Selected | Where-Object { $_.Name -ne 'vkprofile' })
}
# 一次性探针（mesa/tests/x-*，定因后删）不随公开仓库发布（tools/release/manifest.txt 排除）：目录不在时只跳过
# 这一个程序并打印一行原因，其余程序照常编。
foreach ($xp in @($Selected | Where-Object { $_.Name -like 'x-*' -and -not (Test-Path -LiteralPath $_.Dir -PathType Container) })) {
  Write-Host "build-tests.ps1: skipping $($xp.Name): missing $($xp.Dir) (one-off probe, not in this tree)"
  $Selected = @($Selected | Where-Object { $_.Name -ne $xp.Name })
}

# 增量：优先按输入内容哈希（$ObjDir\<程序>.inputs.sha256，含程序目录、InputDirs、common\、ExtraSources、
# Defines/ExtraLibs/Exports、架构与产物自身哈希）判是否最新：换分支刷新文件时间不触发误重编，改 common\ 或
# 宏定义即刻触发重编。没有历史哈希戳时退回文件时间比对（兼容旧 out 目录与单测）。-Clean 时全部重编。
# 产物文件名：Kind 为 'dll' 的程序产出 <程序>.dll，其余产出 <程序>.exe。.def 是 DLL 的导出表，
# 也算程序目录里的输入。
function Get-OutName($p) { if ($p.Kind -eq 'dll') { "$($p.Name).dll" } else { "$($p.Name).exe" } }
# ExtraIncludes 里位于本仓（driver\ 等）或 mesa 源码树（$Src 的 src\rockchip\vcodec 等）内的 .h 头文件，按完整路径排序去重；
# 外部 SDK/WDK 目录（如 $WdkInc）排除，不让外部头的变动触发重编。
function Get-ExtraIncludeHeaders($p) {
  $sep = [IO.Path]::DirectorySeparatorChar
  $roots = @((Split-Path $MesaRoot -Parent), $MesaRoot, $Src) | Where-Object { $_ } | ForEach-Object {
    $r = [IO.Path]::GetFullPath($_)
    if ($r.EndsWith($sep)) { $r = $r.Substring(0, $r.Length - 1) }
    $r + $sep
  }
  $found = [Collections.Generic.SortedSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($inc in @($p.ExtraIncludes)) {
    if (-not $inc -or -not (Test-Path -LiteralPath $inc -PathType Container)) { continue }
    $full = [IO.Path]::GetFullPath($inc)
    $inside = @($roots | Where-Object { $full.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) })
    if (-not $inside.Count) { continue }
    foreach ($f in @(Get-ChildItem -LiteralPath $full -File -Filter '*.h' -ErrorAction SilentlyContinue)) {
      [void]$found.Add($f.FullName)
    }
  }
  return @($found)
}
function Get-ProbeInputHash($p) {
  $exe = Join-Path $OutDir (Get-OutName $p)
  if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { return '' }
  $shaOf = {
    param([string]$fp)
    $fs = [IO.File]::OpenRead($fp)
    try { [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($fs)).ToLowerInvariant() } finally { $fs.Dispose() }
  }
  $dirs = [Collections.Generic.List[string]]::new()
  foreach ($d in (@($p.Dir) + @($p.InputDirs) + @($CommonDir))) {
    if ($d -and (Test-Path -LiteralPath $d -PathType Container) -and -not $dirs.Contains("$d")) { $dirs.Add("$d") }
  }
  $fileMap = [Collections.Generic.SortedDictionary[string, string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($d in $dirs) {
    foreach ($f in @(Get-ChildItem -LiteralPath $d -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in '.c', '.cpp', '.h', '.def' })) {
      if (-not $fileMap.ContainsKey($f.FullName)) { $fileMap[$f.FullName] = (& $shaOf $f.FullName) }
    }
  }
  foreach ($s in @($p.ExtraSources)) {
    if ($s -and (Test-Path -LiteralPath $s -PathType Leaf) -and -not $fileMap.ContainsKey("$s")) {
      $fileMap["$s"] = (& $shaOf "$s")
    }
  }
  foreach ($f in @(Get-ExtraIncludeHeaders $p)) {
    if (-not $fileMap.ContainsKey($f)) { $fileMap[$f] = (& $shaOf $f) }
  }
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add('schema=1')
  $lines.Add("arch=$Arch")
  $lines.Add("name=$($p.Name)")
  $lines.Add("kind=$($p.Kind)")
  $lines.Add("source=$($p.Source)")
  $lines.Add("source_ext=$($p.SourceExt)")
  $lines.Add("defines=$(@($p.Defines) -join ',')")
  $lines.Add("extralibs=$(@($p.ExtraLibs) -join ',')")
  $lines.Add("exports=$(@($p.Exports) -join ',')")
  $lines.Add("pdbaltpath=$PdbAltPath")
  $lines.Add("out $(& $shaOf $exe)")
  foreach ($k in $fileMap.Keys) { $lines.Add("file $k $($fileMap[$k])") }
  $raw = ($lines -join "`n") + "`n"
  return [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($raw))).ToLowerInvariant()
}
function Save-ProbeInputHash($p) {
  $h = Get-ProbeInputHash $p
  if (-not $h) { return }
  if (-not (Test-Path -LiteralPath $ObjDir -PathType Container)) { New-Item -ItemType Directory -Force $ObjDir | Out-Null }
  $stamp = Join-Path $ObjDir "$($p.Name).inputs.sha256"
  $tmp = "$stamp.tmp.$PID"
  [IO.File]::WriteAllText($tmp, "$h`n", [Text.UTF8Encoding]::new($false))
  [IO.File]::Move($tmp, $stamp, $true)
}
function Test-UpToDate($p) {
  $exe = Join-Path $OutDir (Get-OutName $p)
  if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { return $false }
  $stamp = Join-Path $ObjDir "$($p.Name).inputs.sha256"
  if (Test-Path -LiteralPath $stamp -PathType Leaf) {
    $want = ([IO.File]::ReadAllText($stamp)).Trim()
    if ($want -cmatch '^[0-9a-f]{64}$') {
      if (Get-Command Get-ProbeInputHash -CommandType Function -ErrorAction SilentlyContinue) {
        return ((Get-ProbeInputHash $p) -ceq $want)
      }
      return $false
    }
  }
  $dirs = @($p.Dir)
  if ($p.InputDirs) { $dirs += @($p.InputDirs) }
  $files = @($dirs | ForEach-Object { Get-ChildItem -LiteralPath $_ -File } |
    Where-Object { $_.Extension -in '.c', '.cpp', '.h', '.def' })
  if ($p.ExtraSources) {
    $files += @($p.ExtraSources | ForEach-Object { Get-Item -LiteralPath $_ })
  }
  $files += @(Get-ExtraIncludeHeaders $p | ForEach-Object { Get-Item -LiteralPath $_ })
  $files = @($files | Sort-Object FullName -Unique)
  $newest = @($files | Sort-Object LastWriteTimeUtc -Descending)
  if (-not $newest.Count) { return $false }
  (Get-Item -LiteralPath $exe).LastWriteTimeUtc -gt $newest[0].LastWriteTimeUtc
}
$ToBuild = @($Selected | Where-Object { $Clean -or -not (Test-UpToDate $_) } | ForEach-Object { $_.Name })

switch ($Arch) {
  'x64'   { $VcVarsArg = 'x64';      $Target = 'x86_64-pc-windows-msvc'; $Machine = 'X64';   $WantMachine = '8664 machine (x64)' }
  'x86'   { $VcVarsArg = 'x64_x86';  $Target = 'i686-pc-windows-msvc';   $Machine = 'X86';   $WantMachine = '14C machine (x86)' }
  'arm64' { $VcVarsArg = 'x64_arm64'; $Target = 'aarch64-pc-windows-msvc'; $Machine = 'ARM64'; $WantMachine = 'AA64 machine (ARM64)' }
}
foreach ($f in @($VcVars, $ClangCl, $LldLink, (Join-Path $VkInclude 'vulkan\vulkan_core.h'))) {
  if (-not (Test-Path -LiteralPath $f)) { Fail "缺 $f" }
}

# ---- 1. *_spv.h 与 *.spv 一致 ---------------------------------------------------------------------------------------
# 每项：vkcompute 的 shader_spv.h ↔ shader.spv，vkgfx 的 9 份（数组名不同，但头里都是 <大写>_SPV_SHA256 "<64 位十六进制>"）
$Shaders = @(
  # vkcompute 的 -cond 绘制与清附件项复用 vkgfx 的 vert_vbo.spv 与 frag_push.spv（按相对路径包含，不另存副本）：
  # 这两份在编 vkgfx 时核对，编 vkcompute 时只核它自己目录里的表项。
  @{ Dir = 'vkcompute'; Spv = 'shader.spv';      Hdr = 'shader_spv.h' },
  # vkcompute 的 -split 与 -long 两项的着色器（编译命令见各 .comp 文件头）
  @{ Dir = 'vkcompute'; Spv = 'split.spv';       Hdr = 'split_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'long.spv';        Hdr = 'long_spv.h' },
  # vkcompute 的 -longvec 三项（五、八与 1024 分量的长向量，汇编与校验命令见各 .spvasm 文件头）
  @{ Dir = 'vkcompute'; Spv = 'longvec5_u32.spv';    Hdr = 'longvec5_u32_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'longvec8_f32.spv';    Hdr = 'longvec8_f32_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'longvec1024_f32.spv'; Hdr = 'longvec1024_f32_spv.h' },
  # vkcompute 的 -wgexp 五项（四项 GLSL 与一项为去掉 Aliased 而手写的汇编，汇编与校验命令见各文件头）
  @{ Dir = 'vkcompute'; Spv = 'wgexp_alias32.spv';   Hdr = 'wgexp_alias32_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'wgexp_alias8.spv';    Hdr = 'wgexp_alias8_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'wgexp_alias16.spv';   Hdr = 'wgexp_alias16_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'wgexp_scalar.spv';    Hdr = 'wgexp_scalar_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'wgexp_size.spv';      Hdr = 'wgexp_size_spv.h' },
  # vkcompute 的 -untyped 四项（手写 SPIR-V 汇编，命令见各 .spvasm 文件头）
  @{ Dir = 'vkcompute'; Spv = 'untyped_pun.spv';         Hdr = 'untyped_pun_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'untyped_ptr_chain.spv';   Hdr = 'untyped_ptr_chain_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'untyped_u8vec4.spv';      Hdr = 'untyped_u8vec4_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'untyped_wgvar.spv';       Hdr = 'untyped_wgvar_spv.h' },
  # vkcompute 的 -cmat 四项（编译命令见各 .comp 与 .spvasm 文件头）
  @{ Dir = 'vkcompute'; Spv = 'cmat_f32.spv';            Hdr = 'cmat_f32_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'cmat_f16.spv';            Hdr = 'cmat_f16_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'cmat_s8.spv';             Hdr = 'cmat_s8_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'cmat_u8.spv';             Hdr = 'cmat_u8_spv.h' },
  @{ Dir = 'vkcompute'; Spv = 'cmat_f16acc.spv';         Hdr = 'cmat_f16acc_spv.h' },
  # vkcompute 的 -copyind 一项（编译命令写在 copyind_cmd.comp 文件头）
  @{ Dir = 'vkcompute'; Spv = 'copyind_cmd.spv';         Hdr = 'copyind_cmd_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'vert_tri.spv';    Hdr = 'vert_tri_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'vert_vbo.spv';    Hdr = 'vert_vbo_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'frag_const.spv';  Hdr = 'frag_const_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'frag_push.spv';   Hdr = 'frag_push_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'frag_tex.spv';    Hdr = 'frag_tex_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'vert_f16.spv';    Hdr = 'vert_f16_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'frag_f16.spv';    Hdr = 'frag_f16_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'vert_f16_store.spv'; Hdr = 'vert_f16_store_spv.h' },
  @{ Dir = 'vkgfx';     Spv = 'frag_texoff.spv'; Hdr = 'frag_texoff_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'fma32.spv';       Hdr = 'fma32_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'fma16.spv';       Hdr = 'fma16_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'dot8.spv';        Hdr = 'dot8_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'read.spv';        Hdr = 'read_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'read32.spv';      Hdr = 'read32_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'read16.spv';      Hdr = 'read16_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'subgroup.spv';    Hdr = 'subgroup_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'write.spv';       Hdr = 'write_spv.h' },
  @{ Dir = 'vkperf';    Spv = 'empty.spv';       Hdr = 'empty_spv.h' },
  # vkgeom 的 10 份几何着色器（编译命令见各 .vert/.frag/.geom 文件头）
  @{ Dir = 'vkgeom';    Spv = 'geom_vs.spv';     Hdr = 'geom_vs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'geom_fs.spv';     Hdr = 'geom_fs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_tri3.spv';     Hdr = 'gs_tri3_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_quad4.spv';    Hdr = 'gs_quad4_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_line2.spv';    Hdr = 'gs_line2_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_dynamic.spv';  Hdr = 'gs_dynamic_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_points.spv';   Hdr = 'gs_points_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_layer.spv';    Hdr = 'gs_layer_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_adj_line.spv'; Hdr = 'gs_adj_line_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_adj_tri.spv';  Hdr = 'gs_adj_tri_spv.h' },
  # 变换反馈与管线统计的 7 份（编译命令见各 .vert/.geom/.comp 文件头）
  @{ Dir = 'vkgeom';    Spv = 'xfb_vs.spv';      Hdr = 'xfb_vs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'xfb_vs2.spv';     Hdr = 'xfb_vs2_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'xfb_vs_nopos.spv'; Hdr = 'xfb_vs_nopos_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'xfb_gs.spv';      Hdr = 'xfb_gs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'xfb_gs4.spv';     Hdr = 'xfb_gs4_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'stats_cs.spv';    Hdr = 'stats_cs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'provoke.spv';     Hdr = 'provoke_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'provoke_fs.spv';  Hdr = 'provoke_fs_spv.h' },
  # 光栅化补齐的 8 份（编译命令见各 .vert/.geom 文件头）
  @{ Dir = 'vkgeom';    Spv = 'rast_vp_vs.spv';  Hdr = 'rast_vp_vs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'rast_vp_gs.spv';  Hdr = 'rast_vp_gs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'rast_vp_oor.spv'; Hdr = 'rast_vp_oor_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'rast_layer.spv';  Hdr = 'rast_layer_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'rast_clip.spv';   Hdr = 'rast_clip_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'rast_cull.spv';   Hdr = 'rast_cull_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'rast_fill.spv';   Hdr = 'rast_fill_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'rast_vp_depth.spv'; Hdr = 'rast_vp_depth_spv.h' },
  # 有副作用的顶点着色器组的 2 份（编译命令见 .vert 与 .geom 文件头）
  @{ Dir = 'vkgeom';    Spv = 'sidefx_vs.spv';   Hdr = 'sidefx_vs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'sidefx_gs.spv';   Hdr = 'sidefx_gs_spv.h' },
  # 实例化点列表的 2 份（编译命令见 .vert 与 .geom 文件头）
  @{ Dir = 'vkgeom';    Spv = 'inst_vs.spv';     Hdr = 'inst_vs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'gs_inst_pt.spv';  Hdr = 'gs_inst_pt_spv.h' },
  # 逐实例属性诊断项 gs-inst-diag 的 2 份（编译命令见 .vert 与 .geom 文件头）
  @{ Dir = 'vkgeom';    Spv = 'inst_diag_vs.spv'; Hdr = 'inst_diag_vs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'inst_diag_gs.spv'; Hdr = 'inst_diag_gs_spv.h' },
  # 细分组的 20 份（编译命令见各 .vert/.tesc/.tese/.geom 文件头；
  # tess_quad.tese 一份源码编三种间隔，后两份是它的间隔变体；tess_quad_cw.tese 是
  # 同一份域着色器声明 cw 的变体；tess_quad_clip.tese 是另写 0 号裁剪距离的四边形域着色器）
  @{ Dir = 'vkgeom';    Spv = 'tess_vs.spv';          Hdr = 'tess_vs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_tesc.spv';        Hdr = 'tess_tesc_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_tesc4.spv';       Hdr = 'tess_tesc4_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_tesc1.spv';       Hdr = 'tess_tesc1_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_tesc32.spv';      Hdr = 'tess_tesc32_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_tesc_patch.spv';  Hdr = 'tess_tesc_patch_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_tri.spv';         Hdr = 'tess_tri_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_quad.spv';        Hdr = 'tess_quad_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_quad_even.spv';   Hdr = 'tess_quad_even_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_quad_odd.spv';    Hdr = 'tess_quad_odd_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_quad_cw.spv';     Hdr = 'tess_quad_cw_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_quad_clip.spv';   Hdr = 'tess_quad_clip_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_iso.spv';         Hdr = 'tess_iso_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_iso_xfb.spv';     Hdr = 'tess_iso_xfb_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_patch.spv';       Hdr = 'tess_patch_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_fixed.spv';       Hdr = 'tess_fixed_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_big_vs.spv';      Hdr = 'tess_big_vs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_big_tesc.spv';    Hdr = 'tess_big_tesc_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_gs.spv';          Hdr = 'tess_gs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'tess_gs_lines.spv';    Hdr = 'tess_gs_lines_spv.h' },
  # 域着色器写视口号的 1 份（编译命令见 .tese 文件头）
  @{ Dir = 'vkgeom';    Spv = 'rast_vp_tes.spv';      Hdr = 'rast_vp_tes_spv.h' },
  # 非多视图渲染里读视图号的 2 份（编译命令见 .geom 与 .frag 文件头）
  @{ Dir = 'vkgeom';    Spv = 'rast_layer_vi.spv';    Hdr = 'rast_layer_vi_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'rast_vi_fs.spv';       Hdr = 'rast_vi_fs_spv.h' },
  # 两路并发细分里按实例分格摆放的顶点着色器（编译命令见 .vert 文件头）
  @{ Dir = 'vkgeom';    Spv = 'tess_mq_vs.spv';       Hdr = 'tess_mq_vs_spv.h' },
  # 图形性能基准的八个（hlsl\bench.hlsl 的八个入口与 glsl\ 的八个文件逐行对应；生成命令见
  # gen-bench-shaders.ps1 与各文件头）。四个基准程序的源文件都在 gfxbench\，所以只编其中任一
  # 程序时这八项一起核对（见下面 $ShaderDirs 的取法）
  @{ Dir = 'gfxbench';  Spv = 'full_vert.spv';        Hdr = 'full_vert_spv.h' },
  @{ Dir = 'gfxbench';  Spv = 'geom_vert.spv';        Hdr = 'geom_vert_spv.h' },
  @{ Dir = 'gfxbench';  Spv = 'quad_vert.spv';        Hdr = 'quad_vert_spv.h' },
  @{ Dir = 'gfxbench';  Spv = 'const_frag.spv';       Hdr = 'const_frag_spv.h' },
  @{ Dir = 'gfxbench';  Spv = 'tex_frag.spv';         Hdr = 'tex_frag_spv.h' },
  @{ Dir = 'gfxbench';  Spv = 'alu_frag.spv';         Hdr = 'alu_frag_spv.h' },
  @{ Dir = 'gfxbench';  Spv = 'green_frag.spv';       Hdr = 'green_frag_spv.h' },
  @{ Dir = 'gfxbench';  Spv = 'color_frag.spv';       Hdr = 'color_frag_spv.h' },
  # -mesh 组的 10 份（编译命令见各 .mesh/.frag 文件头）：八项各一个网格段，两个片元段
  @{ Dir = 'vkgeom';    Spv = 'mesh_tri.spv';         Hdr = 'mesh_tri_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_grid.spv';        Hdr = 'mesh_grid_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_perprim.spv';     Hdr = 'mesh_perprim_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_cull.spv';        Hdr = 'mesh_cull_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_count.spv';       Hdr = 'mesh_count_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_zero.spv';        Hdr = 'mesh_zero_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_lines.spv';       Hdr = 'mesh_lines_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_points.spv';      Hdr = 'mesh_points_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_col.spv';         Hdr = 'mesh_col_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_ppcol.spv';       Hdr = 'mesh_ppcol_spv.h' },
  # 后 8 项（编译命令见各 .mesh/.frag 文件头）：八个网格段与一个读图元号的片元段
  @{ Dir = 'vkgeom';    Spv = 'mesh_layer.spv';       Hdr = 'mesh_layer_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_viewport.spv';    Hdr = 'mesh_viewport_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_primid.spv';      Hdr = 'mesh_primid_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_primid_fs.spv';   Hdr = 'mesh_primid_fs_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_clip.spv';        Hdr = 'mesh_clip_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_wg128.spv';       Hdr = 'mesh_wg128_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_ssbo.spv';        Hdr = 'mesh_ssbo_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_batch.spv';       Hdr = 'mesh_batch_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh_order.spv';       Hdr = 'mesh_order_spv.h' },
  # -mesh2 组的 16 份（编译命令见各 .task/.mesh 文件头）：八项各一段任务段与一段网格段，片元段与 -mesh 组共用
  @{ Dir = 'vkgeom';    Spv = 'mesh2_one_task.spv';   Hdr = 'mesh2_one_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_one_mesh.spv';   Hdr = 'mesh2_one_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_grid_task.spv';  Hdr = 'mesh2_grid_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_grid_mesh.spv';  Hdr = 'mesh2_grid_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_zero_task.spv';  Hdr = 'mesh2_zero_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_zero_mesh.spv';  Hdr = 'mesh2_zero_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_3d_task.spv';    Hdr = 'mesh2_3d_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_3d_mesh.spv';    Hdr = 'mesh2_3d_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_payload_task.spv'; Hdr = 'mesh2_payload_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_payload_mesh.spv'; Hdr = 'mesh2_payload_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_atomic_task.spv'; Hdr = 'mesh2_atomic_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_atomic_mesh.spv'; Hdr = 'mesh2_atomic_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_order_task.spv'; Hdr = 'mesh2_order_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_order_mesh.spv'; Hdr = 'mesh2_order_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_many_task.spv';  Hdr = 'mesh2_many_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_many_mesh.spv';  Hdr = 'mesh2_many_mesh_spv.h' },
  # 后 9 项新增的 4 份：间接绘制按 gl_DrawID 画格的网格段、多视图的任务段与网格段、条件渲染按推送常量
  # 画格的网格段
  @{ Dir = 'vkgeom';    Spv = 'mesh2_drawid_mesh.spv'; Hdr = 'mesh2_drawid_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_view_task.spv';  Hdr = 'mesh2_view_task_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_view_mesh.spv';  Hdr = 'mesh2_view_mesh_spv.h' },
  @{ Dir = 'vkgeom';    Spv = 'mesh2_cond_mesh.spv';  Hdr = 'mesh2_cond_mesh_spv.h' },
  # vkray 光线查询组的四份（编译命令见各 .comp/.frag/.vert 文件头）：计算段从描述符取加速结构、
  # 计算段从推常量里的设备地址取、片元段与盖满离屏渲染目标的顶点段
  @{ Dir = 'vkray';     Spv = 'rq.spv';               Hdr = 'rq_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rq_addr.spv';          Hdr = 'rq_addr_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rq.frag.spv';          Hdr = 'rq_frag_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rq_quad.vert.spv';     Hdr = 'rq_quad_vert_spv.h' },
  # vkray 光追管线组的十份（编译命令见各 .rgen/.rchit/.rahit/.rint/.rmiss/.rcall 文件头）：射线生成、
  # HG0 与它的单体变体、HG1 的任意命中与最近命中、HG2 的相交与最近命中、两个未命中、可调用
  @{ Dir = 'vkray';     Spv = 'rtp.rgen.spv';              Hdr = 'rtp_rgen_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_hg0.rchit.spv';         Hdr = 'rtp_hg0_rchit_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_hg0_flat.rchit.spv';    Hdr = 'rtp_hg0_flat_rchit_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_hg1.rahit.spv';         Hdr = 'rtp_hg1_rahit_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_hg1.rchit.spv';         Hdr = 'rtp_hg1_rchit_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_hg2.rint.spv';          Hdr = 'rtp_hg2_rint_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_hg2.rchit.spv';         Hdr = 'rtp_hg2_rchit_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_miss0.rmiss.spv';       Hdr = 'rtp_miss0_rmiss_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_miss1.rmiss.spv';       Hdr = 'rtp_miss1_rmiss_spv.h' },
  @{ Dir = 'vkray';     Spv = 'rtp_call.rcall.spv';        Hdr = 'rtp_call_rcall_spv.h' },
  # vkray -omm 与 -ser 两组（编译命令见各 .rgen/.rchit/.rahit/.rmiss/.comp 文件头）
  @{ Dir = 'vkray';     Spv = 'omm.rgen.spv';              Hdr = 'omm_rgen_spv.h' },
  @{ Dir = 'vkray';     Spv = 'omm.rchit.spv';             Hdr = 'omm_rchit_spv.h' },
  @{ Dir = 'vkray';     Spv = 'omm.rahit.spv';             Hdr = 'omm_rahit_spv.h' },
  @{ Dir = 'vkray';     Spv = 'omm.rmiss.spv';             Hdr = 'omm_rmiss_spv.h' },
  @{ Dir = 'vkray';     Spv = 'omm_rq.comp.spv';           Hdr = 'omm_rq_comp_spv.h' },
  @{ Dir = 'vkray';     Spv = 'ser.rgen.spv';              Hdr = 'ser_rgen_spv.h' },
  @{ Dir = 'vkray';     Spv = 'ser_chit.rchit.spv';        Hdr = 'ser_chit_rchit_spv.h' },
  # vkray -perf 遍历用例的四份（编译命令见各 .rgen/.rchit/.rmiss/.comp 文件头）：光线生成、最近命中、
  # 未命中（T(8, M256) 的 1280×720 条光线）与光线查询的计算段（8×8 工作组）
  @{ Dir = 'vkray';     Spv = 'perf.rgen.spv';             Hdr = 'perf_rgen_spv.h' },
  @{ Dir = 'vkray';     Spv = 'perf.rchit.spv';            Hdr = 'perf_rchit_spv.h' },
  @{ Dir = 'vkray';     Spv = 'perf.rmiss.spv';            Hdr = 'perf_rmiss_spv.h' },
  @{ Dir = 'vkray';     Spv = 'perf_rq.comp.spv';          Hdr = 'perf_rq_comp_spv.h' }
)
# 着色器按目录核对：一般一项的程序名与目录同名；四个基准程序的目录是 gfxbench\，
# 编其中任一个都要核这一组
$ShaderDirs = @($Selected | ForEach-Object { $_.Name })
if (@('d3d11bench', 'd3d12bench', 'vkbench', 'glbench') | Where-Object { $ShaderDirs -contains $_ }) {
  $ShaderDirs += 'gfxbench'
}
$ShaderShas = [System.Collections.Generic.List[string]]::new()
$ShadersChecked = @($Shaders | Where-Object { $ShaderDirs -contains $_.Dir })
Write-Host "== shaders: $($Shaders.Count) in table, $($ShadersChecked.Count) checked"
foreach ($sh in $ShadersChecked) {
  $Spv = Join-Path $TestsRoot (Join-Path $sh.Dir $sh.Spv)
  $SpvH = Join-Path $TestsRoot (Join-Path $sh.Dir $sh.Hdr)
  foreach ($f in @($Spv, $SpvH)) { if (-not (Test-Path -LiteralPath $f)) { Fail "缺 $f（先汇编 $($sh.Dir)\$($sh.Spv -replace '\.spv$', '.spvasm')，见其文件头）" } }
  $hdrSha = ([regex]::Match((Get-Content -LiteralPath $SpvH -Raw), 'SPV_SHA256 "([0-9a-f]{64})"')).Groups[1].Value
  if ($hdrSha -ne (Sha $Spv)) { Fail "$($sh.Hdr) 记的 sha256（$hdrSha）与 $($sh.Spv)（$(Sha $Spv)）不一致：重新跑 tests\tools\spv2h.py" }
  Write-Host "== $($sh.Dir)\$($sh.Spv) sha256 $hdrSha (matches $($sh.Hdr))"
  $ShaderShas.Add("$($sh.Dir)\$($sh.Spv)  sha256 $hdrSha")
}
# ---- 1b. 协作矩阵的配方头：探针与 mesa 树里的副本必须逐字节相同（换行按 LF 比） ---------------------------------
# 正本是 mesa\tests\vkcompute\cmat_recipe.h，mesa 源码树的 src\panfrost\vulkan\tests\cmat_recipe.h 是副本：
# 探针 -cmat 与单测 panvk_cmat_lower 的填充与期望出自同一处（两边各写一套时探针那套的 fp16 编码
# 只覆盖 9 个值，板上四行 FAIL 而主机单测通过）。源码树里还没有这个文件（别的槽位的树还没合这一笔）时跳过。
if ($ShaderDirs -contains 'vkcompute') {
  $Recipe = Join-Path $TestsRoot 'vkcompute\cmat_recipe.h'
  if (-not (Test-Path -LiteralPath $Recipe)) { Fail "缺 $Recipe（探针 -cmat 与单测共用的输入配方）" }
  $RecipeCopy = Join-Path $Src 'src\panfrost\vulkan\tests\cmat_recipe.h'
  if (-not (Test-Path -LiteralPath $RecipeCopy)) {
    Write-Host "== cmat_recipe.h: no copy under $Src, skipping the comparison (copy the master over after merging)"
  } else {
    $a = [IO.File]::ReadAllText($Recipe) -replace "`r`n", "`n"
    $b = [IO.File]::ReadAllText($RecipeCopy) -replace "`r`n", "`n"
    if ($a -cne $b) { Fail "cmat_recipe.h 的副本与正本不一致（$RecipeCopy）：把正本照抄过去，否则探针与单测的期望会分叉" }
    Write-Host "== cmat_recipe.h matches the copy in the source tree byte for byte"
  }
}
# ---- 2. 构建名额与 VS 环境 ------------------------------------------------------------------------------------------
# 有程序要编时先取全机构建名额，编完即释放；全部是最新时不排队（只跑 dumpbin 核对）。
. (Join-Path $PSScriptRoot '..\..\tools\lib\build-queue.ps1')
$queue = $null
if ($ToBuild.Count) { $queue = Enter-BuildQueue "mesa\tests\build-tests.ps1 -Arch $Arch" }
try {
  . (Join-Path $PSScriptRoot '..\..\tools\env-dedup.ps1')
  # env-dedup.ps1 打开了 Set-StrictMode 3.0，dot-source 之后它留在本脚本的作用域里（本脚本没有自己打开）。
  # 程序表 43 个条目只写用到的键（InputDirs、ExtraSources、Defines 这些多数条目没有），StrictMode 下取缺键
  # 会抛"在此对象上找不到属性"，-Only 任选一个程序就编不下去。这里关掉，恢复本脚本一直以来的语义。
  Set-StrictMode -Off
  Merge-DuplicateEnvironment
  $envLines = & cmd.exe /d /c "`"$VcVars`" $VcVarsArg >nul 2>&1 && set"
  if ($LASTEXITCODE -ne 0) { Fail "vcvarsall $VcVarsArg 失败" }
  foreach ($line in $envLines) {
    if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
  }
  New-Item -ItemType Directory -Force $ObjDir | Out-Null

  # 用 /Z7 把调试信息嵌入 .obj，供 sccache/ccache 跨工作树缓存；lld-link /DEBUG 仍照常写出独立 .pdb。
  $CFlags = @("--target=$Target", '/nologo', '/c', '/W4', '/WX', '/O2', '/Z7', '/MT', '/utf-8',
    '-D_CRT_SECURE_NO_WARNINGS', '/I', $VkInclude, '/I', $CommonDir)
  $CacheExe = $env:RK_SCCACHE
  if (-not $CacheExe -and $env:GPUWIN_CCACHE -eq '1') {
    $wsRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
    $found = Get-ChildItem -LiteralPath (Join-Path $wsRoot 'tools-ext\ccache') -Filter 'ccache.exe' -File -Recurse -Depth 3 -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($found) {
      $CacheExe = $found.FullName
      if (-not $env:CCACHE_DIR) { $env:CCACHE_DIR = Join-Path $wsRoot 'cache\ccache' }
      if (-not $env:CCACHE_MAXSIZE) { $env:CCACHE_MAXSIZE = '50G' }
    }
  }
  if (-not $CacheExe -and $env:GPUWIN_SCCACHE -ne '0') {
    $wsRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
    $found = Get-ChildItem -LiteralPath (Join-Path $wsRoot 'tools-ext\sccache\0.20.1') -Filter 'sccache.exe' -File -Recurse -Depth 2 -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($found) {
      $CacheExe = $found.FullName
      if (-not $env:SCCACHE_DIR) { $env:SCCACHE_DIR = Join-Path $wsRoot 'cache\sccache' }
      if (-not $env:SCCACHE_CACHE_SIZE) { $env:SCCACHE_CACHE_SIZE = '50G' }
    }
  }
  if ($CacheExe -and -not (Test-Path -LiteralPath $CacheExe -PathType Leaf)) { $CacheExe = $null }
  function Invoke-ProbeCc([string[]]$CcArgs) {
    if ($CacheExe) { & $CacheExe $ClangCl @CcArgs } else { & $ClangCl @CcArgs }
  }
  $LFlags = @('/nologo', '/WX', '/DEBUG', $PdbAltPath, '/SUBSYSTEM:CONSOLE', "/MACHINE:$Machine", '/OPT:REF', '/OPT:NOICF',
    '/NODEFAULTLIB:libucrt.lib', 'ucrt.lib', 'kernel32.lib')

  $info = [System.Collections.Generic.List[string]]::new()
  $info.Add("mesa\tests build-tests.ps1 -Arch $Arch -Src $Src$(if ($Only.Count) { " -Only $($Selected.Name -join ',')" })$(if ($Clean) { ' -Clean' })  $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')")
  $info.Add("clang-cl        $((& $ClangCl --version | Select-Object -First 1).Trim())  --target=$Target")
  $info.Add("lld-link        $((& $LldLink --version | Select-Object -First 1).Trim())")
  $info.Add("msvc            $env:VCToolsVersion（vcvarsall $VcVarsArg），SDK $($env:WindowsSDKVersion.TrimEnd('\'))")
  $info.Add("cflags          $($CFlags -join ' ')")
  $info.Add("ldflags         $($LFlags -join ' ')")
  $info.Add("vulkan headers  $VkInclude（VK_HEADER_VERSION $(([regex]::Match((Get-Content -LiteralPath (Join-Path $VkInclude 'vulkan\vulkan_core.h') -Raw), '#define VK_HEADER_VERSION (\d+)')).Groups[1].Value)）")
  foreach ($l in $ShaderShas) { $info.Add("shader $l") }

  # ---- 3. 编译、链接、dumpbin ----------------------------------------------------------------------------------------
  # 选中的程序：多探针并行编译、链接与 dumpbin 核对，按程序表原顺序汇总日志与 build-info；没选中的只记现有 exe 的大小与 sha256。
  $cpuHelper = Join-Path $MesaRoot '..\tools\lib\cpu-affinity.ps1'
  if (Test-Path -LiteralPath $cpuHelper -PathType Leaf) { . $cpuHelper }
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'all' }
  $effectiveJobs = $Jobs
  if ($effectiveJobs -le 0) {
    $effectiveJobs = if (Get-Command Get-GpuWinCpuTopology -ErrorAction SilentlyContinue) {
      [Math]::Max(4, [Math]::Min(16, [int](Get-GpuWinCpuTopology).PLogical))
    } else {
      [Math]::Max(4, [Math]::Min(16, [Environment]::ProcessorCount))
    }
  }
  if ($env:GPUWIN_PROBE_JOBS -match '^\d+$' -and [int]$env:GPUWIN_PROBE_JOBS -ge 1) {
    $effectiveJobs = [int]$env:GPUWIN_PROBE_JOBS
  }
  if ($effectiveJobs -lt 1) { $effectiveJobs = 1 }
  $selectedSet = @($Selected | ForEach-Object { $_.Name })
  $toBuildSet = @($ToBuild)
  $dumpbinExe = (Get-Command 'dumpbin' -ErrorAction Stop).Source
  $workItems = @()
  for ($idx = 0; $idx -lt $BuildPrograms.Count; $idx++) {
    $p = $BuildPrograms[$idx]
    $outName = Get-OutName $p
    $workItems += [pscustomobject]@{
      Idx       = $idx
      Program   = $p
      OutName   = $outName
      IsSel     = ($selectedSet -contains $p.Name)
      NeedBuild = ($toBuildSet -contains $p.Name)
    }
  }
  $selectedItems = @($workItems | Where-Object { $_.IsSel })
  $innerJobs = if (@($selectedItems | Where-Object { $_.NeedBuild }).Count -eq 1 -and $effectiveJobs -gt 1) { $effectiveJobs } else { 1 }
  $selResultsRaw = @($selectedItems | ForEach-Object -Parallel {
    $item = $_
    $p = $item.Program
    $outName = $item.OutName
    $archName = $using:Arch
    $objDir = $using:ObjDir
    $outDir = $using:OutDir
    $clangCl = $using:ClangCl
    $cacheExe = $using:CacheExe
    $lldLink = $using:LldLink
    $dumpbin = $using:dumpbinExe
    $cFlags = $using:CFlags
    $lFlags = $using:LFlags
    $wantMachine = $using:WantMachine
    $systemDlls = $using:SystemDlls
    $subJobs = $using:innerJobs

    $logs = [System.Collections.Generic.List[string]]::new()
    $infos = [System.Collections.Generic.List[string]]::new()
    $errMsg = ''
    $shaLocal = {
      param([string]$fp)
      $fs = [IO.File]::OpenRead($fp)
      try { [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($fs)).ToLowerInvariant() } finally { $fs.Dispose() }
    }
    try {
      $srcExt = if ($p.SourceExt) { $p.SourceExt } else { '.c' }
      $src = Join-Path $p.Dir $(if ($p.Source) { $p.Source } else { "$($p.Name)$srcExt" })
      $obj = Join-Path $objDir "$($p.Name).obj"
      $exe = Join-Path $outDir $outName
      $pdb = Join-Path $outDir "$($p.Name).pdb"
      $srcFlags = @()
      $extraCpp = @()
      $cpp = Join-Path $p.Dir "$($p.Name).cpp"
      if (Test-Path -LiteralPath $cpp) {
        $src = $cpp
        $srcFlags = @('/std:c++17', '/EHsc')
        $extraCpp = @(Get-ChildItem -LiteralPath $p.Dir -File -Filter '*.cpp' |
          Where-Object { $_.FullName -ne $src } | Sort-Object Name)
      }
      if ($item.NeedBuild) {
        $logs.Add("== $($p.Name) ($archName)")
        $incArgs = @()
        if ($p.ExtraIncludes) { foreach ($i in @($p.ExtraIncludes)) { $incArgs += @('/I', $i) } }
        if ($p.Defines) { foreach ($d in @($p.Defines)) { $incArgs += "/D$d" } }
        $preArgs = @()
        if ($p.PreIncludes) { foreach ($i in @($p.PreIncludes)) { $preArgs += @('/I', $i) } }
        $ccJobs = [System.Collections.Generic.List[object]]::new()
        $ccJobs.Add([pscustomobject]@{ Ord = 0; Src = $src; Obj = $obj; Args = (@($preArgs) + @($cFlags) + @($srcFlags) + @($incArgs) + @('/I', $p.Dir, "/Fo$obj", $src)) })
        $ord = 1
        if ($p.ExtraSources) {
          foreach ($s in @($p.ExtraSources)) {
            $extraObj = Join-Path $objDir ("{0}-{1}.obj" -f $p.Name, [IO.Path]::GetFileNameWithoutExtension($s))
            $ccJobs.Add([pscustomobject]@{ Ord = $ord; Src = $s; Obj = $extraObj; Args = (@($preArgs) + @($cFlags) + @($incArgs) + @('/I', $p.Dir, "/Fo$extraObj", $s)) })
            $ord++
          }
        }
        foreach ($s in $extraCpp) {
          $extraObj = Join-Path $objDir ("{0}-{1}.obj" -f $p.Name, $s.BaseName)
          $ccJobs.Add([pscustomobject]@{ Ord = $ord; Src = $s.FullName; Obj = $extraObj; Args = (@($cFlags) + @($srcFlags) + @($incArgs) + @('/I', $p.Dir, "/Fo$extraObj", $s.FullName)) })
          $ord++
        }
        if ($subJobs -gt 1 -and $ccJobs.Count -gt 1) {
          $ccRes = @($ccJobs | ForEach-Object -Parallel {
            $j = $_
            $ce = $using:cacheExe
            $cc = $using:clangCl
            $ccArgs = $j.Args
            $out = if ($ce) { @(& $ce $cc @ccArgs 2>&1 | ForEach-Object { "$_" }) } else { @(& $cc @ccArgs 2>&1 | ForEach-Object { "$_" }) }
            [pscustomobject]@{ Ord = $j.Ord; Src = $j.Src; Obj = $j.Obj; Code = $LASTEXITCODE; Lines = $out }
          } -ThrottleLimit $subJobs | Sort-Object Ord)
        } else {
          $ccRes = @(foreach ($j in $ccJobs) {
            $ccArgs = $j.Args
            $out = if ($cacheExe) { @(& $cacheExe $clangCl @ccArgs 2>&1 | ForEach-Object { "$_" }) } else { @(& $clangCl @ccArgs 2>&1 | ForEach-Object { "$_" }) }
            $rc = $LASTEXITCODE
            [pscustomobject]@{ Ord = $j.Ord; Src = $j.Src; Obj = $j.Obj; Code = $rc; Lines = $out }
            if ($rc -ne 0) { break }
          })
        }
        $objs = @()
        foreach ($r in $ccRes) {
          foreach ($ln in $r.Lines) { if ($ln -ne '') { $logs.Add($ln) } }
          if ($r.Code -ne 0) { throw "编译 $($r.Src) 失败" }
          $objs += $r.Obj
        }
        $dllArgs = @()
        if ($p.Kind -eq 'dll') {
          $dllArgs = @('/DLL', "/DEF:$(Join-Path $p.Dir $p.Def)", "/IMPLIB:$(Join-Path $objDir "$($p.Name).lib")")
        } elseif (@($p.Exports).Count) {
          $dllArgs = @("/IMPLIB:$(Join-Path $objDir "$($p.Name).lib")")
        }
        $lkOut = @(& $lldLink @lFlags @dllArgs "/OUT:$exe" "/PDB:$pdb" $objs $p.ExtraLibs 2>&1 | ForEach-Object { "$_" })
        $lkCode = $LASTEXITCODE
        foreach ($ln in $lkOut) { if ($ln -ne '') { $logs.Add($ln) } }
        if ($lkCode -ne 0) { throw "链接 $exe 失败" }
      } else {
        $logs.Add("== $($p.Name) ($archName) up to date")
      }

      $hdr = @(& $dumpbin /nologo /headers $exe 2>&1 | ForEach-Object { "$_" })
      if ($LASTEXITCODE -ne 0) { throw 'dumpbin /headers 失败' }
      $mline = ($hdr | Where-Object { $_ -match 'machine \(' } | Select-Object -First 1).Trim()
      if ($mline -ne $wantMachine) { throw "$exe 的 machine 是 '$mline'，应为 '$wantMachine'" }
      $dep = @(& $dumpbin /nologo /dependents $exe 2>&1 | ForEach-Object { "$_" })
      if ($LASTEXITCODE -ne 0) { throw 'dumpbin /dependents 失败' }
      $deps = @($dep | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '\.dll$' -and $_ -notmatch '^Dump of file ' })
      $allow = @($systemDlls) + @($p.ExtraDlls)
      $bad = @($deps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $allow -notcontains $_.ToLower() })
      if ($bad) { throw "$exe 依赖了非系统 DLL：$($bad -join ', ')" }
      if (@($deps | Where-Object { $_ -match '^vulkan-1\.dll$|^vcruntime|^msvcp' })) { throw "$exe 不该静态依赖 vulkan-1/VC 运行库" }
      $logs.Add("   $mline；依赖 $($deps.Count) 个：$($deps -join ' ')")
      if ($null -ne $p.Exports) {
        $exOut = @(& $dumpbin /nologo /exports $exe 2>&1 | ForEach-Object { "$_" })
        if ($LASTEXITCODE -ne 0) { throw 'dumpbin /exports 失败' }
        $exNames = @($exOut | ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(\S+)') { $Matches[1] } } | Sort-Object)
        $exWant = @(@($p.Exports) | Sort-Object)
        if (($exNames -join ',') -cne ($exWant -join ',')) { throw "$exe 的导出是 [$($exNames -join ',')]，应为 [$($exWant -join ',')]" }
        $logs.Add("   导出 $($exNames.Count) 个：$(if ($exNames.Count) { $exNames -join ' ' } else { '(none)' })")
      }
      $infos.Add('')
      $infos.Add("[$outName]  $((Get-Item -LiteralPath $exe).Length) 字节  sha256 $(& $shaLocal $exe)")
      $infos.Add("  source        $src  sha256 $(& $shaLocal $src)")
      foreach ($s in $extraCpp) { $infos.Add("  source        $($s.FullName)  sha256 $(& $shaLocal $s.FullName)") }
      if ($p.ExtraSources) {
        foreach ($s in @($p.ExtraSources)) { $infos.Add("  source        $s  sha256 $(& $shaLocal $s)") }
      }
      $infos.Add("  machine       $mline")
      $infos.Add("  dependents    $($deps -join ' ')")
    } catch {
      $errMsg = $_.Exception.Message
    }
    [pscustomobject]@{ Idx = $item.Idx; Logs = [string[]]$logs; Infos = [string[]]$infos; Error = $errMsg }
  } -ThrottleLimit $effectiveJobs)
  $selByIdx = @{}
  foreach ($r in $selResultsRaw) { $selByIdx[$r.Idx] = $r }
  foreach ($item in $workItems) {
    if (-not $item.IsSel) {
      $outName = $item.OutName
      $exe = Join-Path $OutDir $outName
      $info.Add('')
      if (Test-Path -LiteralPath $exe) {
        $info.Add("[$outName]  $((Get-Item -LiteralPath $exe).Length) 字节  sha256 $(Sha $exe)  (not selected by -Only; checked when it was built)")
      } else {
        $info.Add("[$outName]  not built")
      }
      continue
    }
    $r = $selByIdx[$item.Idx]
    foreach ($ln in $r.Logs) { Write-Host $ln }
    if ($r.Error) { Fail $r.Error }
    Save-ProbeInputHash $item.Program
    foreach ($il in $r.Infos) { $info.Add($il) }
  }
  # ---- 3.5 电脑单测（x64 档编完就跑，失败即构建失败） ----------------------------
  # adapterpick_test 是公共选法单测，glprobe_test、vdecprobe_test、vencprobe_test、castsim_test 是各探针纯逻辑
  # 部分的单测；它们都只在 x64 档存在。-Only 没选时不编、exe 不存在，跳过单测而不是运行不存在的文件。
  if ($Arch -eq 'x64') {
    $unitTests = @(
      @{ Name = 'adapterpick_test'; What = '公共选法单测' },
      @{ Name = 'glprobe_test'; What = '探针纯函数单测' },
      @{ Name = 'vdecprobe_test'; What = '探针单测' },
      @{ Name = 'vencprobe_test'; What = '编码探针单测' },
      @{ Name = 'castsim_test'; What = '投屏计数标记与旁路探针单测' }
    )
    foreach ($ut in $unitTests) {
      if ($Selected.Name -notcontains $ut.Name) {
        Write-Host "== $($ut.Name): skipped (not selected by -Only)"
        continue
      }
      $utExe = Join-Path $OutDir "$($ut.Name).exe"
      Write-Host "== $($ut.Name).exe（$($ut.What)）"
      $utOut = & $utExe 2>&1 | Out-String
      $utCode = $LASTEXITCODE
      Write-Host $utOut.TrimEnd()
      [IO.File]::WriteAllText((Join-Path $OutDir "$($ut.Name).txt"), $utOut, [Text.UTF8Encoding]::new($false))
      if ($utCode -ne 0) { Fail "$($ut.What)未过：退出码 $utCode（详见 out\x64\$($ut.Name).txt）" }
    }
    # 编码写表的数据头由 vencprobe -dump -c 生成，入库两份：探针目录的 vencprobe_dump_data.h（内核单测
    # test\core\test_vid_valid.c 包含）与 -Src 树的 src\rockchip\venc\venc_h264_vectors_data.h（寄存器库的向量单测
    # 包含）。这里用刚编好的 vencprobe 重新生成一份，与两份逐字节比对；库改了写表而数据头没有重新生成时构建失败。
    # 比对前把 CRLF 换成 LF：生成的文件是 LF，git 按 core.autocrlf 检出时可能改写成 CRLF，换行之外的字节逐个比。
    if ($Selected.Name -contains 'vencprobe') {
      $dumpGen = Join-Path $OutDir 'vencprobe_dump_data.h'
      $dumpOut = & (Join-Path $OutDir 'vencprobe.exe') -dump -c $dumpGen 2>&1 | Out-String
      $dumpCode = $LASTEXITCODE
      [IO.File]::WriteAllText((Join-Path $OutDir 'vencprobe-dump-c.txt'), $dumpOut, [Text.UTF8Encoding]::new($false))
      if ($dumpCode -ne 0 -or -not (Test-Path -LiteralPath $dumpGen)) {
        Fail "vencprobe -dump -c 未过：退出码 $dumpCode（详见 out\x64\vencprobe-dump-c.txt）"
      }
      $genText = [IO.File]::ReadAllText($dumpGen) -replace "`r`n", "`n"
      foreach ($copy in @((Join-Path $TestsRoot 'vencprobe\vencprobe_dump_data.h'), (Join-Path $VencDir 'venc_h264_vectors_data.h'))) {
        if (-not (Test-Path -LiteralPath $copy)) { Fail "缺数据头 $copy（用 vencprobe -dump -c 生成）" }
        if (([IO.File]::ReadAllText($copy) -replace "`r`n", "`n") -cne $genText) {
          Fail "数据头 $copy 与 vencprobe -dump -c 刚生成的 $dumpGen 不同：寄存器库或探针改了写表，用 vencprobe -dump -c 重新生成两份"
        }
      }
      Write-Host "== vencprobe -dump -c: byte-identical to the two committed data headers"
    }
  }
} finally {
  Exit-BuildQueue $queue
}
[IO.File]::WriteAllLines((Join-Path $OutDir 'build-info.txt'), $info, [Text.UTF8Encoding]::new($false))
$exeNames = @($Selected | ForEach-Object { Get-OutName $_ })
$upToDate = @($Selected | Where-Object { $ToBuild -notcontains $_.Name } | ForEach-Object { $_.Name })
Write-Host "Artifacts: $OutDir"
Write-Host "Programs: $($exeNames -join ' ')"
Write-Host "Built: $(if ($ToBuild.Count) { $ToBuild -join ' ' } else { '(none)' }); up to date: $(if ($upToDate.Count) { $upToDate -join ' ' } else { '(none)' })"
Write-Host "BUILD-TESTS PASS arch=$Arch programs=$($Selected.Count) warnings=0 machine=$Machine"

# ---- 4. -Validate：x64 四个 Vulkan 程序跑 --validate（PC 上以 VK_LAYER_KHRONOS_validation 自测）；层不在由程序自己退 3；任一 errors>0 或退出码非 0 → 1
if ($Validate) {
  $valBad = @()
  foreach ($p in $Selected) {
    if ($p.Name -eq 'wgltri') { Write-Host "== wgltri.exe: --validate does not apply (S6-3: WGL/GL smoke, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'glprobe') { Write-Host "== glprobe.exe has no --validate (OpenGL 4.x probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'vkswap') { Write-Host "== vkswap.exe has no --validate (S6-3 second-round WSI probe), skipped"; continue }
    if ($p.Name -eq 'd3d11probe') { Write-Host "== d3d11probe.exe has no --validate (S7-3: D3D11 probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'fmtprobe') { Write-Host "== fmtprobe.exe has no --validate (S8-25: D3D11 format probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'capprobe') { Write-Host "== capprobe.exe has no --validate (screen capture probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'vkperf') { Write-Host "== vkperf.exe has no --validate (S14-19: performance measurement), skipped"; continue }
    if ($p.Name -eq 'vkinterop') { Write-Host "== vkinterop.exe has no --validate (S13-9: D3D11 and Vulkan interop), skipped"; continue }
    if ($p.Name -eq 'd3d9probe') { Write-Host "== d3d9probe.exe has no --validate (S14-27: D3D9 runtime probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'gammaprobe') { Write-Host "== gammaprobe.exe has no --validate (S13-58: GDI gamma ramp probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'opmprobe') { Write-Host "== opmprobe.exe has no --validate (DSP-PROT.T2: OPM initialisation probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'clprobe') { Write-Host "== clprobe.exe has no --validate (S14-126: OpenCL probe), skipped"; continue }
    if ($p.Name -eq 'clinterop') { Write-Host "== clinterop.exe has no --validate (CMP-FEAT.T11: OpenCL interop test), skipped"; continue }
    if ($p.Name -eq 'fl11probe') { Write-Host "== fl11probe.exe has no --validate (D11.T1: D3D11 FL11 probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'd3d12probe') { Write-Host "== d3d12probe.exe has no --validate (D12-LOAD.T1: D3D12 probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'd3d12probe-agility') { Write-Host "== d3d12probe-agility.exe has no --validate (the Agility runtime build of the D3D12 probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'ortdmlprobe') { Write-Host "== ortdmlprobe.exe has no --validate (ONNX Runtime execution provider probe, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'd3d11bench') { Write-Host "== d3d11bench.exe has no --validate (D3D11 build of the graphics benchmark, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'd3d12bench') { Write-Host "== d3d12bench.exe has no --validate (D3D12 build of the graphics benchmark, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'glbench') { Write-Host "== glbench.exe has no --validate (WGL/GL build of the graphics benchmark, no Vulkan layer path), skipped"; continue }
    if ($p.Name -eq 'adapterpick_test' -or $p.Name -eq 'glprobe_test' -or $p.Name -eq 'vdecprobe_test' -or $p.Name -eq 'vencprobe_test' -or $p.Name -eq 'castsim_test') { Write-Host "== $($p.Name).exe is a host unit test (already run by the build), skipped"; continue }
    if ($p.Name -eq 'vdecvecgen') { Write-Host '== vdecvecgen.exe is a vector generator with no --validate, skipped'; continue }
    if ($p.Name -eq 'hmftprobe' -or $p.Name -eq 'hmfttest' -or $p.Name -eq 'hmftenc') { Write-Host "== $(Get-OutName $p) is a hardware MFT check and encode tool with no --validate, skipped"; continue }
    if ($p.Name -eq 'mjpgprobe') { Write-Host "== mjpgprobe.exe is the probe of the hardware MJPEG decode MFT with no --validate, skipped"; continue }
    if ($p.Name -eq 'castsim') { Write-Host '== castsim.exe is the cast bypass probe with no --validate, skipped'; continue }
    $vargs = @('--validate')
    if ($p.Name -ne 'vkmini') { $vargs += @('-t', '10000') }
    Write-Host "== $($p.Name).exe $($vargs -join ' ')"
    $valOut = & (Join-Path $OutDir "$($p.Name).exe") @vargs 2>&1 | Out-String
    $valCode = $LASTEXITCODE
    [IO.File]::WriteAllText((Join-Path $OutDir "validate-$($p.Name).txt"), $valOut, [Text.UTF8Encoding]::new($false))
    $m = [regex]::Match($valOut, 'VALIDATION errors=(\d+) warnings=(\d+)')
    Write-Host ("   exit {0}; {1}" -f $valCode, $(if ($m.Success) { $m.Groups[0].Value } else { 'VALIDATION summary line missing' }))
    if ($valCode -ne 0 -or -not $m.Success -or [int]$m.Groups[1].Value -ne 0) { $valBad += "$($p.Name): exit $valCode" }
  }
  if ($valBad) { Fail ("validation 自测未过：" + ($valBad -join '；') + "（详见 out\x64\validate-*.txt）") }
  Write-Host '== validation self-test: four programs errors=0, exit code 0 (VK_LAYER_KHRONOS_validation)'
}
exit 0
