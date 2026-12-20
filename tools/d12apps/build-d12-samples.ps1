# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  在电脑上编 DirectX-Graphics-Samples 的 D3D12 样例，一次出一份架构（x64 或 arm64）的全部 exe，
  整理成可以拷上开发板的产物目录。

.DESCRIPTION
  产物布局：<PkgDir>\<名字>\ 里是 exe、运行时读的 .cso 与模型 .bin、按架构的 d3dcompiler_47.dll；
  <PkgDir> 根上是 SOURCE.txt（上游 URL、提交、头文件版本、构建脚本的路径与提交）与上游的 LICENSE。
  目录名与 exe 名同 tools\board\d12-apps.ps1 的程序清单（后者按 <AppsDir>\<名字>\ 取文件）。
  产物目录里不放 d3d12.dll、d3d12core.dll、dxgi.dll：同目录的那份会按 DLL 搜索次序顶替系统运行时。
  末行 "BUILD-D12-SAMPLES: OK arch=<arch> built=<n> skipped=<n> pkg=<目录>"。

  工具链与 mesa\tests\build-tests.ps1 相同：vcvarsall → VS 自带 clang-cl 编译 → lld-link 链接 →
  dumpbin 核对 PE 机器类型。编译选项取各样例 .vcxproj 的 Release 配置（/W3、/O2、NDEBUG、/MT 加
  "混合 CRT"），不开 /W4 /WX：样例是第三方源码，其自身的字段初始化顺序一类警告与本项目代码无关。

  用系统运行时，不用 Agility SDK：样例导出 D3D12SDKVersion 与 D3D12SDKPath，带这两个导出时系统的
  d3d12.dll 会去 exe 旁的 D3D12\ 装载 Agility SDK 的运行时。这里加
  /DD3D12SDKVersion=D3D12SDKVersion_inbox 与 /DD3D12SDKPath=D3D12SDKPath_inbox 把两个导出改名
  （不改样例源码），编完用 dumpbin /exports 核对这两个名字不在导出表里。

  d3dx12 头取 DirectX-Headers：样例写 #include "include/d3dx12/d3dx12.h"（NuGet 包的布局），样例树里
  没有这份文件；构建目录里生成一个同名的转发头，内容只有 #include <directx/d3dx12.h>。-I 的顺序把
  <Headers>\directx 放在最前：d3dx12.h 1.618 用到 D3D12_TIGHT_ALIGNMENT_* 等只有同一版 d3d12.h 才有的
  定义，所以样例的 <d3d12.h> 与 d3dx12.h 必须是同一份（NuGet 包的 Microsoft.Direct3D.D3D12 1.618.3
  同样把 include\directx 放进包含路径）。

  8 个样例（bundles 一组的 7 个与 fullscreen）的 stdafx.h 写 #include <pix3.h>，并调用 PIXBeginEvent
  一类函数，要 NuGet 包 WinPixEventRuntime 的头与导入库：头目录由 -PixInclude 给，导入库由 -PixLib
  给。-Src 里的样例只 #include <pix3.h>，不链库，链接库由本脚本加。两个参数都不给时，本机解压好的包
  ext-src\winpixeventruntime\repo 存在就自动取它的 Include\WinPixEventRuntime 与 bin\<arch>；
  也不存在时，需要 PIX 的样例记 "SKIP missing pix3.h" 并继续，其余样例照常编。

  pix3.h 只在 _DEBUG、DBG、PROFILE 一类构建里定义 USE_PIX；本脚本编的是 Release（NDEBUG），PIX 调用
  编成空函数，exe 不导入 WinPixEventRuntime.dll。该 DLL 仍随每个需要 PIX 的样例拷一份，与 NuGet 包
  的 targets 往输出目录拷它的做法一致。

  着色器按各 .vcxproj 的 CustomBuild 命令行编：命令原文（dxc.exe -Tvs_6_0 -E"VSMain" …）从工程里读
  出来，只展开 $(OutDir) 与 %(Filename)、%(FullPath) 等条目宏，入口与目标模型不在本脚本里另写一份。
  fxc.exe 不认 -T*_6_*，本批样例的着色器全是 SM6，缺 dxc.exe 时直接失败。

  两个光追样例（dxr-hello-world、dxr-simple-lighting）的着色器是 .vcxproj 的 FxCompile 条目，不是
  CustomBuild：dxc 把整个着色器库编成 C++ 头（-T lib_6_3 -Fh <IntDir>\CompiledShaders\<名字>.hlsl.h
  -Vn g_p<名字>），源文件 #include 这个头，库的字节码编进 exe，产物目录里没有 .cso。目标模型由
  ShaderModel 拼成，AdditionalOptions 里的 /Zpr 一类选项原样交给 dxc；其它 ShaderType 不猜，写出
  样例、条目与取值后停下。

  与上游不同之处仅一处：两个光追样例的构造函数没有初始化成员 m_descriptorsAllocated（上游只在
  设备丢失后的 ReleaseDeviceDependentResources 里置 0），第一次运行时这个成员是栈上的残留值，
  AllocateDescriptor 拿它当堆内下标，算出的 CPU 句柄落在堆外，往着色器可见的堆写第一个视图时
  访问违例。编这两个样例之前，本脚本在构建副本（-Src）的样例表 InitFile 那个源文件里，按原文
  精确匹配初始化列表的 m_raytracingOutputResourceUAVDescriptorHeapIndex(UINT_MAX) 一项，在它后面
  补 m_descriptorsAllocated(0)（与上游置 0 的写法一致）。补法是按字节插入逗号、行尾、缩进与这一项，
  读、改、写都不做编码转换，因此除插入的这一行外与上游逐字节相同，上游文件里的非 UTF-8 字节
  （例如注释里 cp1252 的 0x92）与 BOM 都不会被换掉。只改构建副本，-Src 指向上游原件时不要
  运行本脚本；每个文件恰好命中一处才改，已有这一项时不再改，其余情况写出文件、命中数与原因后
  停下。每次补或跳过写一行 "init <文件> <动作>: <原因>"，SOURCE.txt 的 local changes 一行记下补过
  的样例。

  样例表里的 Assets 是运行时经 GetAssetFullPath 读、又不是着色器条目的成果的文件（两个模型 .bin）。
  模型文件不在时这一项记 "SKIP missing asset <文件>" 并继续，不停整轮。

.EXAMPLE
  pwsh -NoProfile -File tools\d12apps\build-d12-samples.ps1 -Src ..\tools-dl\d3d12-samples\src -Headers ..\ext-src\ms-directx-headers\repo\include -Arch x64 -BuildDir ..\tools-dl\d3d12-samples\build-x64 -PkgDir ..\tools-dl\d3d12-samples\pkg-x64

.EXAMPLE
  pwsh -NoProfile -File tools\d12apps\build-d12-samples.ps1 -Arch arm64
  （-Src、-Headers 用缺省路径，-BuildDir 与 -PkgDir 缺省为 -Src 上一级的 build-arm64 与 pkg-arm64）

.EXAMPLE
  pwsh -NoProfile -File tools\d12apps\build-d12-samples.ps1 -Arch x64 -PixInclude ..\ext-src\winpixeventruntime\repo\Include\WinPixEventRuntime -PixLib ..\ext-src\winpixeventruntime\repo\bin\x64\WinPixEventRuntime.lib
  （-PixInclude 与 -PixLib 都给时不再看缺省位置；只给 -PixInclude 时导入库按同一布局推）
#>
param(
  # 样例源码的构建副本（事先用 robocopy 从 ext-src 复制，不含 .git）。缺省 <tools-dl>\d3d12-samples\src
  [string] $Src = '',
  # DirectX-Headers 的 include 目录（只读）。缺省 <ext-src>\ms-directx-headers\repo\include
  [string] $Headers = '',
  [ValidateSet('x64', 'arm64')] [string] $Arch = 'x64',
  # 构建目录：obj 与生成的转发头；不给时是 -Src 上一级的 build-<arch>
  [string] $BuildDir = '',
  # 产物目录：每个样例一个子目录，另放 SOURCE.txt 与 LICENSE；不给时是 -Src 上一级的 pkg-<arch>
  [string] $PkgDir = '',
  # 样例副本没有 .git，上游提交号写不进 SOURCE.txt 时用这个值；换用别的副本时改它
  [string] $SrcCommit = '68a2b1e97f71642924e74c7757ca21756ad221b5',
  # pix3.h 所在的目录（NuGet 包的 Include\WinPixEventRuntime）；不给时见下方取用规则
  [string] $PixInclude = '',
  # WinPixEventRuntime.lib 的路径；同目录的 WinPixEventRuntime.dll 会拷进需要 PIX 的样例目录
  [string] $PixLib = ''
)

$ErrorActionPreference = 'Stop'

# <tools-dl> 与 <ext-src> 是维护者本机放下载的工具与第三方参考资料的目录，不随仓库发布（docs/external/ext-src.md）：
# 分别取环境变量 RK3588GPU_TOOLS_DL 与 RK3588GPU_EXT_SRC，没设时是仓库旁边的 tools-dl 与 ext-src。
$WsRoot = Split-Path ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))) -Parent
$ToolsDl = if ($env:RK3588GPU_TOOLS_DL) { $env:RK3588GPU_TOOLS_DL } else { Join-Path $WsRoot 'tools-dl' }
$ExtSrc = if ($env:RK3588GPU_EXT_SRC) { $env:RK3588GPU_EXT_SRC } else { Join-Path $WsRoot 'ext-src' }
if (-not $Src) { $Src = Join-Path $ToolsDl 'd3d12-samples\src' }
if (-not $Headers) { $Headers = Join-Path $ExtSrc 'ms-directx-headers\repo\include' }

function Fail([string] $Msg) {
  Write-Host "build-d12-samples.ps1: $Msg"
  exit 1
}

# 样例表。Name 是产物目录名，也是 tools\board\d12-apps.ps1 清单里的名字；Project 是 .vcxproj（相对 -Src）；
# Assets 是运行时读的文件（各样例的 occcity.h 与 SquidRoom.h 里 DataFileName 的取值）。
# InitFile 是构建副本里要补构造函数初始化的源文件（相对样例目录），只有上游不初始化该成员的样例
# 才有这一项，补法与判法见 Add-D12DescriptorInit。
# ClCompile 的源文件、着色器的 dxc 命令行与链接库都从工程里读，这里不重复。
# HelloGenericPrograms、HelloMeshNodes、HelloPartialGraphicsPrograms、HelloTightAlignment、HelloVADecode、
# HelloVAEncode、HelloVAResourceInterop、HelloWorkGraphs 与 WorkGraphsSandbox 不编：它们要只有 Agility
# SDK 才有的接口（工作图、网格节点、视频加速），归后续阶段。
# 两个光追样例（D3D12Raytracing 一组）的着色器是 FxCompile 项，编成 C++ 头而不是 .cso，
# 见下方"FxCompile 条目"一段。
$Samples = @(
  @{ Name = 'hello-window';        Project = 'Samples\Desktop\D3D12HelloWorld\src\HelloWindow\D3D12HelloWindow.vcxproj';                     Assets = @() },
  @{ Name = 'hello-triangle';      Project = 'Samples\Desktop\D3D12HelloWorld\src\HelloTriangle\D3D12HelloTriangle.vcxproj';                 Assets = @() },
  @{ Name = 'hello-texture';       Project = 'Samples\Desktop\D3D12HelloWorld\src\HelloTexture\D3D12HelloTexture.vcxproj';                   Assets = @() },
  @{ Name = 'hello-constbuffers';  Project = 'Samples\Desktop\D3D12HelloWorld\src\HelloConstBuffers\D3D12HelloConstBuffers.vcxproj';         Assets = @() },
  @{ Name = 'hello-bundles';       Project = 'Samples\Desktop\D3D12HelloWorld\src\HelloBundles\D3D12HelloBundles.vcxproj';                   Assets = @() },
  @{ Name = 'hello-framebuffering'; Project = 'Samples\Desktop\D3D12HelloWorld\src\HelloFrameBuffering\D3D12HelloFrameBuffering.vcxproj';    Assets = @() },
  @{ Name = 'bundles';             Project = 'Samples\Desktop\D3D12Bundles\src\D3D12Bundles.vcxproj';                                        Assets = @('occcity.bin') },
  @{ Name = 'dynamic-indexing';    Project = 'Samples\Desktop\D3D12DynamicIndexing\src\D3D12DynamicIndexing.vcxproj';                        Assets = @('occcity.bin') },
  @{ Name = 'execute-indirect';    Project = 'Samples\Desktop\D3D12ExecuteIndirect\src\D3D12ExecuteIndirect.vcxproj';                        Assets = @() },
  @{ Name = 'multithreading';      Project = 'Samples\Desktop\D3D12Multithreading\src\D3D12Multithreading.vcxproj';                          Assets = @('SquidRoom.bin') },
  @{ Name = 'nbody-gravity';       Project = 'Samples\Desktop\D3D12nBodyGravity\src\D3D12nBodyGravity.vcxproj';                              Assets = @() },
  @{ Name = 'predication-queries'; Project = 'Samples\Desktop\D3D12PredicationQueries\src\D3D12PredicationQueries.vcxproj';                  Assets = @() },
  @{ Name = 'small-resources';     Project = 'Samples\Desktop\D3D12SmallResources\src\D3D12SmallResources.vcxproj';                          Assets = @() },
  @{ Name = 'fullscreen';          Project = 'Samples\Desktop\D3D12Fullscreen\src\D3D12Fullscreen.vcxproj';                                  Assets = @() },
  @{ Name = 'dxr-hello-world';     Project = 'Samples\Desktop\D3D12Raytracing\src\D3D12RaytracingHelloWorld\D3D12RaytracingHelloWorld.vcxproj';          Assets = @(); InitFile = 'D3D12RaytracingHelloWorld.cpp' },
  @{ Name = 'dxr-simple-lighting'; Project = 'Samples\Desktop\D3D12Raytracing\src\D3D12RaytracingSimpleLighting\D3D12RaytracingSimpleLighting.vcxproj';  Assets = @(); InitFile = 'D3D12RaytracingSimpleLighting.cpp' }
)

$SamplesRoot = Split-Path $Src -Parent
if (-not $BuildDir) { $BuildDir = Join-Path $SamplesRoot "build-$Arch" }
if (-not $PkgDir) { $PkgDir = Join-Path $SamplesRoot "pkg-$Arch" }

# PIX 事件运行时：头、导入库与 DLL 来自 NuGet 包 WinPixEventRuntime 的解压目录。
# 两个参数分别补缺省：本机有解压好的包时取它（事先手工下载，只读），没有时留空。
$PixRepo = Join-Path $ExtSrc 'winpixeventruntime\repo'
if (-not $PixInclude -and (Test-Path -LiteralPath (Join-Path $PixRepo 'Include\WinPixEventRuntime\pix3.h'))) {
  $PixInclude = Join-Path $PixRepo 'Include\WinPixEventRuntime'
  $PixSource = "$PixRepo (Include\WinPixEventRuntime, bin\$Arch)"
}
if (-not $PixLib -and $PixInclude) {
  $candidate = Join-Path (Split-Path (Split-Path $PixInclude -Parent) -Parent) "bin\$Arch\WinPixEventRuntime.lib"
  if (Test-Path -LiteralPath $candidate) { $PixLib = $candidate }
}
if ($PixInclude -and $PixLib) {
  # DLL 与导入库同在 bin\<arch>。Release 构建不定义 USE_PIX，PIX 调用是空函数、exe 不导入它；
  # 仍随样例拷一份，与 NuGet 包往输出目录拷它的做法一致。
  $PixDll = Join-Path (Split-Path $PixLib -Parent) 'WinPixEventRuntime.dll'
  # 包的版本号在 nuspec 里（包的根是 Include\WinPixEventRuntime 的上两级），取不到时写 unknown。
  $PixVersion = 'unknown'
  $PixRoot = Split-Path (Split-Path $PixInclude -Parent) -Parent
  $PixNuspec = Join-Path $PixRoot 'WinPixEventRuntime.nuspec'
  if (Test-Path -LiteralPath $PixNuspec) {
    $PixVersion = ([xml](Get-Content -LiteralPath $PixNuspec -Raw)).package.metadata.version
  }
  if (-not $PixSource) { $PixSource = "$PixInclude, $PixLib" }
} else {
  # 缺一项就当作没有：只有头没有库时链接不过，只有库没有头时编译不过。
  $PixInclude = ''
  $PixLib = ''
  $PixDll = ''
  $PixVersion = ''
  $PixSource = ''
}

switch ($Arch) {
  'x64' { $VcVarsArg = 'x64'; $Target = 'x86_64-pc-windows-msvc'; $Machine = 'X64'; $WantMachine = '8664 machine (x64)'; $Platform = 'x64' }
  'arm64' { $VcVarsArg = 'x64_arm64'; $Target = 'aarch64-pc-windows-msvc'; $Machine = 'ARM64'; $WantMachine = 'AA64 machine (ARM64)'; $Platform = 'ARM64' }
}

$VsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$Llvm = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin'
$ClangCl = Join-Path $Llvm 'clang-cl.exe'
$LldLink = Join-Path $Llvm 'lld-link.exe'
# 着色器用 SDK 的 dxc.exe 编。样例的 NuGet 包带的是另一个 dxc 版本，但目标模型与入口一样，
# 产物由系统运行时与驱动使用，与编译器版本无关。
$Dxc = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe'
# 可再分发的 D3D 编译器运行时，按架构各一份（样例链了 d3dcompiler.lib，板上不装 SDK）
$D3dCompiler = "C:\Program Files (x86)\Windows Kits\10\Redist\D3D\$Arch\d3dcompiler_47.dll"

foreach ($f in @($VcVars, $ClangCl, $LldLink, $Dxc, $D3dCompiler, (Join-Path $Headers 'directx\d3dx12.h'), (Join-Path $Src 'LICENSE'))) {
  if (-not (Test-Path -LiteralPath $f)) { Fail "missing $f" }
}
if ($PixInclude) {
  foreach ($f in @((Join-Path $PixInclude 'pix3.h'), $PixLib, $PixDll)) {
    if (-not (Test-Path -LiteralPath $f)) { Fail "missing $f (given by -PixInclude / -PixLib)" }
  }
}

# 把 .vcxproj 的一条 CustomBuild 命令拆成参数：只处理双引号，不做宏展开（宏在调用前展开）。
function Split-Command([string] $Command) {
  $list = [Collections.Generic.List[string]]::new()
  $cur = [Text.StringBuilder]::new()
  $inQuote = $false
  $any = $false
  foreach ($ch in $Command.ToCharArray()) {
    if ($ch -eq '"') { $inQuote = -not $inQuote; $any = $true; continue }
    if (-not $inQuote -and [char]::IsWhiteSpace($ch)) {
      if ($any) { $list.Add($cur.ToString()); [void]$cur.Clear(); $any = $false }
      continue
    }
    [void]$cur.Append($ch)
    $any = $true
  }
  if ($any) { $list.Add($cur.ToString()) }
  $list.ToArray()
}

# 展开 CustomBuild 与 FxCompile 条目里的宏：$(OutDir) 指产物目录，$(IntDir) 指本脚本的 obj 目录
# （工程的 $(IntDir) 是 obj\<Platform>\<Configuration>\，本脚本不按配置分目录），%(...) 指条目自己的
# 文件名与全路径。
function Expand-ItemMacros([string] $Text, $Item) {
  $out = $Text.Replace('$(OutDir)', $Item.OutDir + '\')
  $out = $out.Replace('$(IntDir)', $Item.IntDir + '\')
  $out = $out.Replace('%(FullPath)', $Item.FullPath)
  $out = $out.Replace('%(Filename)', $Item.Filename)
  $out = $out.Replace('%(Extension)', $Item.Extension)
  $out = $out.Replace('%(Identity)', $Item.Identity)
  $out
}

# 样例是否需要 PIX 事件运行时：它目录下的源文件或头文件写 #include <pix3.h>。
function Test-NeedsPix([string] $Dir) {
  foreach ($f in (Get-ChildItem -LiteralPath $Dir -File)) {
    if ($f.Extension -notin @('.h', '.cpp', '.hpp', '.c')) { continue }
    if (Select-String -LiteralPath $f.FullName -Pattern '#\s*include\s*<pix3\.h>' -Quiet) { return $true }
  }
  return $false
}

# 给构建副本里的光追样例补构造函数初始化（见文件头“与上游不同之处”）。输入与输出都是字节：
# 只在锚点之后插入所补内容的那几段字节（逗号、行尾、缩进与那一项），其余字节原样写回，因此上游文件
# 里的非 UTF-8 字节（例如注释里 cp1252 的 0x92）与 UTF-8 BOM 都不会因读写被改动。
# 返回 Bytes（改后的字节）、Action（patched | unchanged | error）、Hits（锚点命中数）与 Reason。
# 只看锚点这一项在初始化列表里出现几次；插入之后锚点仍在，所以“补过”按插入项本身认，不按锚点数认。
function Add-D12DescriptorInit([byte[]] $Bytes) {
  $anchorText = 'm_raytracingOutputResourceUAVDescriptorHeapIndex(UINT_MAX)'
  $itemText = 'm_descriptorsAllocated(0)'
  $doneText = 'm_descriptorsAllocated('
  $anchor = [Text.Encoding]::ASCII.GetBytes($anchorText)
  $item = [Text.Encoding]::ASCII.GetBytes($itemText)
  $done = [Text.Encoding]::ASCII.GetBytes($doneText)
  # 从 $At 起是否整段等于 $Needle。三个模式都是 ASCII，与非 UTF-8 字节不会混同。
  $equalAt = {
    param([byte[]] $Needle, [int] $At)
    if ($At + $Needle.Length -gt $Bytes.Length) { return $false }
    for ($k = 0; $k -lt $Needle.Length; $k++) {
      if ($Bytes[$At + $k] -ne $Needle[$k]) { return $false }
    }
    return $true
  }
  $r = [pscustomobject]@{ Bytes = $Bytes; Action = 'error'; Hits = 0; Reason = '' }
  $anchorAt = -1
  $doneAt = -1
  # 锚点与插入项的每一处命中都在这一趟里找出来，先比首字节，再逐字节比其余部分。
  for ($i = 0; $i -lt $Bytes.Length; $i++) {
    if ($doneAt -lt 0 -and $Bytes[$i] -eq $done[0] -and (& $equalAt $done $i)) { $doneAt = $i }
    if ($Bytes[$i] -eq $anchor[0] -and (& $equalAt $anchor $i)) { $r.Hits++; $anchorAt = $i }
  }
  if ($doneAt -ge 0) {
    $r.Action = 'unchanged'
    $r.Reason = 'the constructor already initialises m_descriptorsAllocated'
    return $r
  }
  if ($r.Hits -eq 0) {
    $r.Reason = "no '$anchorText' in the constructor initialiser list (hits 0)"
    return $r
  }
  if ($r.Hits -gt 1) {
    $r.Reason = "'$anchorText' occurs $($r.Hits) times, want exactly one"
    return $r
  }
  # 行尾照整个文件的写法取：文件里有一处 CRLF 就用 CRLF，否则用 LF。直接赋 [byte[]]，
  # 写成 if 语句的取值会摊成 Object[]，AddRange 收不了。
  $crlf = $false
  for ($i = 0; $i + 1 -lt $Bytes.Length; $i++) {
    if ($Bytes[$i] -eq 0x0D -and $Bytes[$i + 1] -eq 0x0A) { $crlf = $true; break }
  }
  $nl = [byte[]]@(0x0A)
  if ($crlf) { $nl = [byte[]]@(0x0D, 0x0A) }
  # 锚点所在行的第一个字节：从锚点往前找到最近的 LF，它后面一个字节就是行首；锚点在第一行时是 0。
  $lineStart = 0
  for ($i = $anchorAt - 1; $i -ge 0; $i--) {
    if ($Bytes[$i] -eq 0x0A) { $lineStart = $i + 1; break }
  }
  # 行首的空格或制表符，用作插入项的缩进；行首就是锚点时没有缩进。
  $indentEnd = $lineStart
  while ($indentEnd -lt $anchorAt -and ($Bytes[$indentEnd] -eq 0x20 -or $Bytes[$indentEnd] -eq 0x09)) {
    $indentEnd++
  }
  $insert = [Collections.Generic.List[byte]]::new()
  $insert.Add(0x2C)                       # ','
  $insert.AddRange($nl)
  if ($indentEnd -gt $lineStart) { $insert.AddRange([byte[]]$Bytes[$lineStart..($indentEnd - 1)]) }
  $insert.AddRange($item)
  $tail = $anchorAt + $anchor.Length
  $out = [byte[]]::new($Bytes.Length + $insert.Count)
  [Array]::Copy($Bytes, 0, $out, 0, $tail)
  [Array]::Copy($insert.ToArray(), 0, $out, $tail, $insert.Count)
  [Array]::Copy($Bytes, $tail, $out, $tail + $insert.Count, $Bytes.Length - $tail)
  $r.Bytes = $out
  $r.Action = 'patched'
  $r.Reason = "added $itemText after '$anchorText'"
  return $r
}

function Get-GitValue([string] $Repo, [string[]] $GitArgs) {
  try {
    $v = & git -C $Repo @GitArgs 2>$null
    if ($LASTEXITCODE -ne 0) { return '' }
    return (($v | ForEach-Object { "$_".Trim() }) -join ' ')
  } catch { return '' }
}

$RepoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$ScriptRel = 'tools/d12apps/build-d12-samples.ps1'

# 全机构建名额：与 mesa\tests\build-tests.ps1 共用同一组，避免与其它会话的构建互相挤占。
. (Join-Path $RepoRoot 'tools\lib\build-queue.ps1')
$queue = Enter-BuildQueue ('tools/d12apps/build-d12-samples.ps1 -Arch ' + $Arch)
try {
  . (Join-Path $RepoRoot 'tools\env-dedup.ps1')
  # env-dedup.ps1 打开了 Set-StrictMode 3.0，dot-source 之后留在本脚本的作用域里（本脚本自己没有打开）。样例表只有
  # 两个光追样例写 InitFile，StrictMode 下取缺键会抛"在此对象上找不到属性"，第一个样例就编不下去。这里关掉，恢复
  # 本脚本原来的语义（同 mesa\tests\build-tests.ps1）。
  Set-StrictMode -Off
  Merge-DuplicateEnvironment
  $envLines = & cmd.exe /d /c "`"$VcVars`" $VcVarsArg >nul 2>&1 && set"
  if ($LASTEXITCODE -ne 0) { Fail "vcvarsall $VcVarsArg failed" }
  foreach ($line in $envLines) {
    if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
  }

  # 样例写 #include "include/d3dx12/d3dx12.h"（NuGet 包的布局），构建目录里补一个同名的转发头。
  $FwdDir = Join-Path $BuildDir 'include\d3dx12'
  New-Item -ItemType Directory -Force $FwdDir | Out-Null
  Set-Content -LiteralPath (Join-Path $FwdDir 'd3dx12.h') -Value '#include <directx/d3dx12.h>' -Encoding utf8NoBOM

  $CFlags = @("--target=$Target", '/nologo', '/c', '/W3', '/O2', '/Zi', '/MT', '/utf-8', '/EHsc', '/std:c++14',
    '/D_CRT_SECURE_NO_WARNINGS', '/DWIN32', '/DNDEBUG', '/D_WINDOWS', '/DUNICODE', '/D_UNICODE',
    '/DD3D12SDKVersion=D3D12SDKVersion_inbox', '/DD3D12SDKPath=D3D12SDKPath_inbox',
    # 样例写 &CD3DX12_RESOURCE_BARRIER::Transition(...)，d3dx12 的这个函数按值返回；
    # 取临时对象的地址是 MSVC 接受的扩展，clang 缺省当错误。样例源码不改，这一条关掉。
    '-Wno-address-of-temporary',
    # 样例的构造函数按成员声明顺序写初始化表，clang 的 -Wreorder-ctor 会逐条报；MSVC 对应的 C5038
    # 不在 /W3 里，样例源码不改，这一条也关掉，免得构建日志被第三方源码的噪声占满。
    '-Wno-reorder-ctor')
  # 链接用"混合 CRT"，与 build-tests.ps1 相同：vcruntime 静态链入，UCRT 用系统的 ucrtbase.dll。
  # /PDBALTPATH:%_PDB%：exe 的调试目录只记 PDB 文件名，不嵌本机构建目录（两个光追样例随驱动包发布）。
  $LFlags = @('/nologo', '/DEBUG', '/PDBALTPATH:%_PDB%', '/SUBSYSTEM:WINDOWS', "/MACHINE:$Machine", '/OPT:REF', '/OPT:NOICF',
    '/NODEFAULTLIB:libucrt.lib', 'ucrt.lib', 'kernel32.lib')
  # VS 链接工程的缺省库集合；.vcxproj 的 AdditionalDependencies 在它之外另加。
  $DefaultLibs = @('kernel32.lib', 'user32.lib', 'gdi32.lib', 'winspool.lib', 'comdlg32.lib', 'advapi32.lib',
    'shell32.lib', 'ole32.lib', 'oleaut32.lib', 'uuid.lib')
  # <Headers>\directx 必须在最前：样例的 <d3d12.h> 要与 d3dx12.h 同一版（见文件头）。
  # pix3.h 的目录放在最前一级；它只依赖 Windows SDK 与自身的 PIXEvents*.h，与 d3dx12 无冲突。
  $IncArgs = @()
  if ($PixInclude) { $IncArgs += @('/I', $PixInclude) }
  $IncArgs += @('/I', (Join-Path $Headers 'directx'), '/I', $Headers, '/I', $BuildDir)

  Write-Host "build-d12-samples.ps1 -Arch $Arch  $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
  Write-Host "  samples src     $Src"
  Write-Host "  headers         $Headers"
  Write-Host "  build dir       $BuildDir"
  Write-Host "  package dir     $PkgDir"
  if ($PixInclude) {
    Write-Host "  pix runtime     WinPixEventRuntime $PixVersion from $PixSource"
    Write-Host "                  pix3.h $PixInclude"
    Write-Host "                  $PixLib  $PixDll"
  } else {
    Write-Host "  pix runtime     none (-PixInclude/-PixLib not given and $PixRepo not found);"
    Write-Host "                  samples that include pix3.h will be skipped"
  }
  Write-Host "  clang-cl        $((& $ClangCl --version | Select-Object -First 1).Trim())  --target=$Target"
  Write-Host "  lld-link        $((& $LldLink --version | Select-Object -First 1).Trim())"
  Write-Host "  dxc             $((& $Dxc --version | Select-Object -First 1).Trim())"
  Write-Host "  cflags          $($CFlags -join ' ')"
  Write-Host "  ldflags         $($LFlags -join ' ')"

  # PIX 的 DLL 按架构各一份；拷进产物目录之前核对 PE 机器类型，取错目录时立即停下。
  if ($PixDll) {
    $pixMachineLine = @(& dumpbin /nologo /headers $PixDll | Where-Object { $_ -match 'machine \(' })[0].Trim()
    if ($LASTEXITCODE -ne 0) { Fail "dumpbin /headers $PixDll failed" }
    if ($pixMachineLine -ne $WantMachine) { Fail "$PixDll machine is '$pixMachineLine', expected '$WantMachine'" }
  }

  $Built = [Collections.Generic.List[string]]::new()
  $Skipped = [Collections.Generic.List[string]]::new()
  # 补过构造函数初始化的样例（含上次已补过的），写进 SOURCE.txt 的 local changes 一行。
  $InitDone = [Collections.Generic.List[string]]::new()

  foreach ($s in $Samples) {
    $projPath = Join-Path $Src $s.Project
    if (-not (Test-Path -LiteralPath $projPath)) { Fail "missing project $projPath" }
    $projDir = Split-Path $projPath -Parent

    # 模型文件不在时跳过这一项，不停整轮：其余样例照常编、照常打包。
    $missingAssets = @($s.Assets | Where-Object { -not (Test-Path -LiteralPath (Join-Path $projDir $_)) })
    if ($missingAssets.Count) {
      Write-Host "SKIP $($s.Name): missing asset $($missingAssets -join ', ')"
      $Skipped.Add($s.Name)
      continue
    }

    # 需要 PIX 而本机没有它的头与库时跳过这一项：编译不出错也不停整轮，原因写在日志里。
    $needsPix = Test-NeedsPix $projDir
    if ($needsPix -and -not $PixInclude) {
      Write-Host "SKIP $($s.Name): missing pix3.h (no -PixInclude, WinPixEventRuntime package not found at $PixRepo)"
      $Skipped.Add($s.Name)
      continue
    }

    [xml] $proj = Get-Content -LiteralPath $projPath -Raw
    $ns = New-Object System.Xml.XmlNamespaceManager($proj.NameTable)
    $ns.AddNamespace('m', 'http://schemas.microsoft.com/developer/msbuild/2003')
    $projectName = $proj.SelectSingleNode('//m:ProjectName', $ns).InnerText
    if (-not $projectName) { Fail "$projPath has no ProjectName" }

    $outDir = Join-Path $PkgDir $s.Name
    $objDir = Join-Path $BuildDir "obj\$($s.Name)"
    New-Item -ItemType Directory -Force $outDir, $objDir | Out-Null
    $exe = Join-Path $outDir "$projectName.exe"
    Write-Host "== $($s.Name) ($Arch)"

    $shaderCmds = 0

    # ---- FxCompile 条目（光追样例的着色器库）：dxc 把库编成 C++ 头，头里是库的字节码数组
    # （VariableName 是变量名）。源文件按 #include "CompiledShaders\<名字>.hlsl.h" 取它，因此这一步
    # 要在编译源文件之前跑。目标模型由 ShaderModel 拼成 lib_<点换成下划线>（6.3 → lib_6_3）；
    # 头的路径取自 HeaderFileOutput，$(IntDir) 是本脚本的 obj 目录；AdditionalOptions 里除
    # %(AdditionalOptions) 占位以外原样交给 dxc（SimpleLighting 的 /Zpr），带 Debug 条件的元数据
    # 不带。其它 ShaderType 不猜：写出样例、条目与取值后停下。
    foreach ($fx in $proj.SelectNodes('//m:FxCompile[@Include]', $ns)) {
      $meta = [Collections.Generic.Dictionary[string, string]]::new()
      foreach ($m in $fx.SelectNodes('m:*', $ns)) {
        $cond = $m.GetAttribute('Condition')
        if ($cond -and $cond -notmatch 'Release') { continue }
        $meta[$m.LocalName] = $m.InnerText.Trim()
      }
      $shaderType = $meta['ShaderType']
      $model = $meta['ShaderModel']
      if ($shaderType -ne 'Library' -or -not $model) {
        Fail "$($s.Name): FxCompile item $($fx.Include) has ShaderType '$shaderType', ShaderModel '$model'; only a Library with a ShaderModel is implemented"
      }
      $item = [pscustomobject]@{
        OutDir = $outDir
        IntDir = $objDir
        FullPath = Join-Path $projDir $fx.Include
        Filename = [IO.Path]::GetFileNameWithoutExtension($fx.Include)
        Identity = $fx.Include
        Extension = [IO.Path]::GetExtension($fx.Include)
      }
      $header = Expand-ItemMacros $meta['HeaderFileOutput'] $item
      if (-not $header) { Fail "$($s.Name): FxCompile item $($fx.Include) has no HeaderFileOutput" }
      # AdditionalOptions 按空白拆开，去掉 %(AdditionalOptions) 占位（工程里继承来的属性本脚本不展开）。
      $fxOpts = @(($meta['AdditionalOptions'] -split '\s+') | Where-Object { $_ -and $_ -notmatch '^%' })
      New-Item -ItemType Directory -Force (Split-Path $header -Parent) | Out-Null
      $fxArgs = @('-T', ('lib_' + ($model -replace '\.', '_')), '-Fh', $header,
        '-Vn', (Expand-ItemMacros $meta['VariableName'] $item)) + $fxOpts + @($item.FullPath)
      Write-Host "   dxc $($fxArgs -join ' ')"
      & $Dxc @fxArgs
      if ($LASTEXITCODE -ne 0) { Fail "$($s.Name): dxc failed for FxCompile item $($fx.Include)" }
      if (-not (Test-Path -LiteralPath $header)) { Fail "$($s.Name): FxCompile wrote no header: $header" }
      $shaderCmds++
    }

    # ---- 构建副本里补构造函数初始化（见文件头“与上游不同之处”）：只改样例表 InitFile 那一个源文件，
    # 补法与判法见 Add-D12DescriptorInit；补不进去时停下，不编出缺少这一项的可执行文件。
    if ($s.InitFile) {
      $initPath = Join-Path $projDir $s.InitFile
      if (-not (Test-Path -LiteralPath $initPath)) { Fail "missing source $initPath" }
      # 读、改、写全程按字节，不做编码转换：文件其余部分与上游逐字节相同。
      $init = Add-D12DescriptorInit ([IO.File]::ReadAllBytes($initPath))
      if ($init.Action -eq 'error') { Fail "$($s.Name): $($s.InitFile) $($init.Reason)" }
      if ($init.Action -eq 'patched') { [IO.File]::WriteAllBytes($initPath, $init.Bytes) }
      Write-Host "   init $($s.InitFile) $($init.Action): $($init.Reason)"
      $InitDone.Add($s.Name)
    }

    # ---- 编译 .vcxproj 的 ClCompile 条目。预编译头不复制：每份源文件自己 #include "stdafx.h"，
    # 直接逐文件编译即可，省一次 PCH 生成。
    $sources = @($proj.SelectNodes('//m:ClCompile[@Include]', $ns) | ForEach-Object { $_.Include })
    if (-not $sources.Count) { Fail "$projPath has no ClCompile item" }
    $objs = [Collections.Generic.List[string]]::new()
    # obj 目录也进 -I：光追样例按 #include "CompiledShaders\<名字>.hlsl.h" 取 FxCompile 生成的头，
    # 工程的 $(IntDir) 就是这个目录，不是它下面的 CompiledShaders 一级。
    $sampleInc = $IncArgs + @('/I', $projDir, '/I', $objDir)
    $n = 0
    foreach ($rel in $sources) {
      $n++
      $cs = Join-Path $projDir $rel
      if (-not (Test-Path -LiteralPath $cs)) { Fail "missing source $cs" }
      $obj = Join-Path $objDir ('{0:D2}-{1}.obj' -f $n, [IO.Path]::GetFileNameWithoutExtension($rel))
      & $ClangCl @CFlags @sampleInc "/Fo$obj" $cs
      if ($LASTEXITCODE -ne 0) { Fail "compile $cs failed" }
      $objs.Add($obj)
    }

    # ---- 链接：AdditionalDependencies 去掉 %(AdditionalDependencies) 占位，再加 VS 的缺省库。
    # exe 有导出（改名后的 D3D12SDKVersion_inbox 等），链接器缺省把导入库写在 /OUT 旁；指到 obj 目录，
    # 产物目录只放运行要的文件。PDB 同理。
    $deps = @($proj.SelectNodes('//m:Link/m:AdditionalDependencies', $ns) |
      ForEach-Object { $_.InnerText -split ';' } |
      ForEach-Object { $_.Trim() } |
      Where-Object { $_ -and $_ -notmatch '^%' } |
      Sort-Object -Unique)
    # 样例的 .vcxproj 经 NuGet 的 targets 才把 WinPixEventRuntime.lib 加进链接库，这里由脚本补上。
    $pixLibs = @()
    if ($needsPix) { $pixLibs = @($PixLib) }
    & $LldLink @LFlags "/OUT:$exe" "/IMPLIB:$(Join-Path $objDir "$projectName.lib")" "/PDB:$(Join-Path $objDir "$projectName.pdb")" @($objs.ToArray()) @deps @pixLibs @DefaultLibs
    if ($LASTEXITCODE -ne 0) { Fail "link $exe failed" }

    # ---- 着色器：逐条跑 .vcxproj 的 CustomBuild 命令（Release|<arch> 那一条，缺时取第一条）。
    # 没有 Command 的 CustomBuild 条目是资源文件（模型 .bin），由下面的 Assets 拷贝。
    $expected = [Collections.Generic.List[string]]::new()
    foreach ($cb in $proj.SelectNodes('//m:CustomBuild[@Include]', $ns)) {
      $cmds = @($cb.SelectNodes('m:Command', $ns) | Where-Object { $_.InnerText.Trim() })
      if (-not $cmds.Count) { continue }
      $pick = @($cmds | Where-Object { $_.GetAttribute('Condition') -match "Release\|$Platform" })
      $pick = if ($pick.Count) { $pick[0] } else { $cmds[0] }
      $item = [pscustomobject]@{
        OutDir = $outDir
        IntDir = $objDir
        FullPath = Join-Path $projDir $cb.Include
        Filename = [IO.Path]::GetFileNameWithoutExtension($cb.Include)
        Identity = $cb.Include
        Extension = [IO.Path]::GetExtension($cb.Include)
      }
      foreach ($line in ($pick.InnerText -split "`r?`n")) {
        $expanded = (Expand-ItemMacros $line $item).Trim()
        if (-not $expanded) { continue }
        $tokens = Split-Command $expanded
        if ($tokens[0] -notmatch '(?i)dxc(\.exe)?$') {
          Fail "$($s.Name): shader command does not start with dxc.exe: $expanded"
        }
        $rest = @($tokens | Select-Object -Skip 1)
        Write-Host "   dxc $($rest -join ' ')"
        & $Dxc @rest
        if ($LASTEXITCODE -ne 0) { Fail "dxc failed for $($cb.Include): $expanded" }
        $shaderCmds++
      }
      foreach ($o in $cb.SelectNodes('m:Outputs', $ns)) {
        foreach ($p in ($o.InnerText -split ';')) {
          if ($p.Trim()) { $expected.Add((Expand-ItemMacros $p.Trim() $item)) }
        }
      }
    }
    foreach ($f in @($expected | Select-Object -Unique)) {
      if (-not (Test-Path -LiteralPath $f)) { Fail "$($s.Name): shader output was not written: $f" }
    }

    # ---- 运行时读的资源与在运行时才编的着色器。
    foreach ($a in $s.Assets) {
      Copy-Item -LiteralPath (Join-Path $projDir $a) -Destination $outDir -Force
    }
    # 运行时编译的着色器（GetAssetFullPath(L"...hlsl")）要放在 exe 旁。本批样例的 .hlsl 都预编好了
    # （CustomBuild 编成 .cso，FxCompile 编成头），这一步通常不拷任何文件；将来编运行时调
    # D3DCompileFromFile 的样例（HelloGenericPrograms 一类）时用。
    $hlsl = @(Get-ChildItem -LiteralPath $projDir -Filter *.cpp | ForEach-Object {
        Select-String -LiteralPath $_.FullName -Pattern 'GetAssetFullPath\(\s*L"([^"]+\.hlsl)"' -AllMatches |
          ForEach-Object { $_.Matches } | ForEach-Object { $_.Groups[1].Value }
      } | Sort-Object -Unique)
    foreach ($h in $hlsl) {
      $srcHlsl = Join-Path $projDir $h
      if (-not (Test-Path -LiteralPath $srcHlsl)) { Fail "$($s.Name): source references $h but $srcHlsl is missing" }
      Copy-Item -LiteralPath $srcHlsl -Destination $outDir -Force
    }

    Copy-Item -LiteralPath $D3dCompiler -Destination $outDir -Force
    # PIX 事件的 DLL：Release 构建不导入它，仍按 NuGet 包的做法放在 exe 旁。
    if ($needsPix) { Copy-Item -LiteralPath $PixDll -Destination $outDir -Force }

    # ---- 核对：PE 机器类型；导出表里没有 D3D12SDKVersion 与 D3D12SDKPath（改名生效的证据）；
    # 目录里没有顶替系统运行时的 DLL。
    $headersOut = & dumpbin /nologo /headers $exe
    if ($LASTEXITCODE -ne 0) { Fail "dumpbin /headers $exe failed" }
    $machineLine = @($headersOut | Where-Object { $_ -match 'machine \(' })[0].Trim()
    if ($machineLine -ne $WantMachine) { Fail "$exe machine is '$machineLine', expected '$WantMachine'" }

    # 导出表里不得有 D3D12SDKVersion 或 D3D12SDKPath 这两个原名（系统运行时见到它们就去装载
    # Agility SDK 的运行时）。改名生效时导出名带 _inbox 后缀，不算。
    $exportsOut = (& dumpbin /nologo /exports $exe) -join "`n"
    if ($LASTEXITCODE -ne 0) { Fail "dumpbin /exports $exe failed" }
    $exportNames = @([regex]::Matches($exportsOut, '(?m)^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(\S+)') |
      ForEach-Object { $_.Groups[1].Value })
    $sdkExports = @($exportNames | Where-Object { $_ -in @('D3D12SDKVersion', 'D3D12SDKPath') })
    if ($sdkExports.Count) {
      Fail "$exe exports $($sdkExports -join ', '); the /D rename did not take effect"
    }

    foreach ($bad in @('d3d12.dll', 'd3d12core.dll', 'dxgi.dll')) {
      if (Test-Path -LiteralPath (Join-Path $outDir $bad)) {
        Fail "$outDir contains $bad, which would shadow the system runtime"
      }
    }

    $size = (Get-Item -LiteralPath $exe).Length
    Write-Host "   $exe $size bytes, $shaderCmds dxc command(s), $machineLine"
    $Built.Add($s.Name)
  }

  # ---- 产物目录的来源说明与许可证。SOURCE.txt 里的提交号：样例副本没有 .git，用 -SrcCommit；
  # 头文件与构建脚本的提交从各自所在的仓库取，取不到时写 unknown。SOURCE.txt 随驱动包发布，只写上游仓库、
  # 包名、版本与提交，不写本机目录（仓库根、ext-src 与 tools-dl 的位置只在终端输出里）。
  $headersRoot = Split-Path $Headers -Parent
  $headersTag = Get-GitValue $headersRoot @('describe', '--tags', '--always')
  $headersCommit = Get-GitValue $headersRoot @('rev-parse', 'HEAD')
  if (-not $headersTag) { $headersTag = 'unknown' }
  if (-not $headersCommit) { $headersCommit = 'unknown' }
  $scriptCommit = Get-GitValue $RepoRoot @('rev-parse', 'HEAD')
  if (-not $scriptCommit) { $scriptCommit = 'unknown' }
  $scriptDirty = if (Get-GitValue $RepoRoot @('status', '--porcelain', '--', $ScriptRel)) { 'yes' } else { 'no' }
  $d3dCompilerSha = (Get-FileHash -LiteralPath $D3dCompiler -Algorithm SHA256).Hash.ToLower()
  # 拼好的整行先放进变量：@(...) 里逗号的优先级高于 +，直接写 'a' + $x + 'b' 会被拆成几个元素。
  $headersLine = 'd3dx12 headers  DirectX-Headers ' + $headersTag + ' (' + $headersCommit + ')'

  Set-Content -LiteralPath (Join-Path $PkgDir 'SOURCE.txt') -Encoding utf8NoBOM -Value @(
    'D3D12 samples built for the RK3588 D3D12 test workflow.',
    '',
    'upstream        https://github.com/microsoft/DirectX-Graphics-Samples',
    "commit          $SrcCommit",
    'license         MIT; the LICENSE next to this file is the upstream copy',
    "arch            $Arch",
    "built           $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')",
    "samples         $($Built -join ', ')",
    "skipped         $(if ($Skipped.Count) { $Skipped -join ', ' } else { 'none' })",
    $(if ($InitDone.Count) {
        "local changes   m_descriptorsAllocated(0) added to the constructor of $($InitDone -join ', ') in the build copy"
        '                (the upstream source leaves this member uninitialised)'
        '                (the patch only inserts bytes, so no other byte of those files differs from upstream)'
      } else { 'local changes   none' }),
    '',
    $headersLine,
    '                https://github.com/microsoft/DirectX-Headers',
    "build script    $ScriptRel at $scriptCommit (uncommitted changes: $scriptDirty)",
    "shader compiler $((& $Dxc --version | Select-Object -First 1).Trim())",
    "toolchain       $((& $ClangCl --version | Select-Object -First 1).Trim())",
    "                $((& $LldLink --version | Select-Object -First 1).Trim())",
    "d3dcompiler_47  $D3dCompiler",
    "                sha256 $d3dCompilerSha",
    $(if ($PixInclude) {
        "pix runtime     WinPixEventRuntime $PixVersion (NuGet package WinPixEventRuntime, Include\WinPixEventRuntime and bin\$Arch);"
        "                WinPixEventRuntime.dll in bin\$Arch copied to the samples that include pix3.h;"
        "                license next to this file is the upstream copy"
      } else { 'pix runtime     not used; samples that include pix3.h were skipped' }),
    '',
    'Each sample directory holds the exe, the .cso files and model .bin it reads at run time, the',
    'arch-specific d3dcompiler_47.dll, and WinPixEventRuntime.dll where the sample includes pix3.h.',
    'D3D12SDKVersion and D3D12SDKPath are renamed at compile time, so the samples use the D3D12 runtime',
    'that comes with Windows instead of an Agility SDK copy.'
  )
  Copy-Item -LiteralPath (Join-Path $Src 'LICENSE') -Destination (Join-Path $PkgDir 'LICENSE') -Force
  # PIX 运行时随包再分发，其许可证一并附上（包的根与 nuspec 同在）。
  if ($PixInclude) {
    $pixLicense = Join-Path $PixRoot 'license.txt'
    if (Test-Path -LiteralPath $pixLicense) {
      Copy-Item -LiteralPath $pixLicense -Destination (Join-Path $PkgDir 'LICENSE-WinPixEventRuntime.txt') -Force
    }
  }

  Write-Host "BUILD-D12-SAMPLES: OK arch=$Arch built=$($Built.Count) skipped=$($Skipped.Count) pkg=$PkgDir"
} finally {
  Exit-BuildQueue $queue
}
