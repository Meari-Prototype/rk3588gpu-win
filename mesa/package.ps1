# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  把 ARM64 交叉构建的 PanVK 打成上板用的包：mesa\out\<时间>\。-WithX64 加入 x64 实体与 ARM64X 垫片 DLL
  （带代码，按视图装载同目录实体）；-WithX86 再收 32 位 x86 实体与 i686 ICD 清单。

.DESCRIPTION
  先 pwsh -File mesa\build.ps1 -Arch arm64，再：
    pwsh -NoProfile -File mesa\package.ps1
  步骤：
    1. dumpbin 核对 build\arm64\src\panfrost\vulkan\vulkan_panfrost.dll：
       /headers 的 machine 必须是 AA64；/exports 必须恰好是 vk_icdGetInstanceProcAddr、vk_icdGetPhysicalDeviceProcAddr、
       vk_icdNegotiateLoaderICDInterfaceVersion；/dependents 只能是系统 DLL（$SystemDlls 与 api-ms-win-*，
       没有 VCRUNTIME140 这类要另装的运行库）。任何一项不对就停下，不出包。
    2. 生成 panfrost_icd.aarch64.json：api_version、library_arch、file_format_version 照 Mesa 生成的那份，
       library_path 换成板上的绝对路径 C:\rock5t\gpu\vulkan\vulkan_panfrost.dll（构建产出的是相对安装前缀的路径）。
    3. 拷 vulkan_panfrost.dll、vulkan_panfrost.pdb（存在时）、tools\install-vulkan.ps1 进包；写 build-info.txt（源码 commit 与补丁、
       meson 选项、工具链版本、cross/native file 与 winshim/pregen 的 sha256、dumpbin 结果）；最后写 SHA256SUMS
       （"<小写哈希>  <文件名>"，与 tools\build.ps1 相同，覆盖包里除它自己以外的全部文件）。
  不改源码、不改 build\，只往 out\ 里新建一个目录。

.PARAMETER OutRoot
  包的父目录，缺省 mesa\out。
.PARAMETER Stamp
  包目录名（缺省用当前时间 yyyyMMdd-HHmmss）；给已有的名字时原地重写那个包（只覆盖，不删别的文件）。
.PARAMETER WithGl
  GL 档：mesa\build.ps1 -Gl -Arch arm64 的 build\gl-arm64 里 opengl32.dll（薄壳，
  targets\libgl-gdi）与 libgallium_wgl.dll（主体，targets\wgl；存在才拷）也拷进同一个包。每个 GL dll 过
  dumpbin：/headers machine 必须 AA64；/dependents 只能是系统 DLL、api-ms-win-*、vulkan-1.dll（zink 经系统
  loader 走 PanVK ICD）与包里的另一支 GL dll。build-info 记 [gl] 段（GL meson 选项 + 各 dll machine/大小/
  dependents）；SHA256SUMS 自然包含它们。板上与 exe 同目录放置即 app-local 生效（opengl32 不在 KnownDLLs）。
  不带 -WithGl 时不包含 OpenGL DLL。不带 -WithX64 时保留纯 ARM64 文件布局。
.PARAMETER WithX64
  核对 x64 Vulkan 驱动；与 -WithGl 同用时也核对 x64 OpenGL 库。包里的注册文件名改为 ARM64X 垫片 DLL
  （转发 DLL 带代码，第一次调用时按视图装同目录实体——系统 Vulkan 加载器与系统 opengl32 都用标志 0 装载，纯转发的
  目标解析不到），ARM64 与 x64 实体分别以 *_arm64.dll、*_x64.dll 放在同目录。ICD JSON 的 library_path 不变。
  x64 的 opengl32.dll 只核对，不进包；系统的 ARM64X opengl32 已能加载 x64 模拟进程。
.PARAMETER WithX86
  核对 x86 Vulkan 驱动与（带 -WithGl 时）x86 OpenGL 库，收进同一个包：Vulkan 实体改名
  vulkan_panfrost_x86.dll、WGL 实体改名 libgallium_wgl_x86.dll（与 *_arm64/_x64 同一命名法；32 位进程不经
  转发 DLL 直接装它们），另写 x86 ICD 清单 panfrost_icd.i686.json（library_path 指向板上路径的 x86 实体，
  文件名与 aarch64 清单不同，Vulkan 加载器按 JSON 文件名去重）。x86 的 opengl32.dll 只核对，不进包
  （32 位进程用 SysWOW64 的系统 opengl32.dll）。tools\build.ps1 出驱动包要求带它。
.PARAMETER Src
  Mesa 源码树，缺省 mesa\src\mesa-26.0.8。必须与实际构建所用源码树一致。
.PARAMETER BuildDir
  ARM64 Vulkan 构建目录，缺省 mesa\build\arm64。
.PARAMETER GlBuildDir
  ARM64 OpenGL 构建目录，缺省 mesa\build\gl-arm64。
.PARAMETER X64BuildDir
  x64 Vulkan 构建目录，缺省 mesa\build\x64。
.PARAMETER X64GlBuildDir
  x64 OpenGL 构建目录，缺省 mesa\build\gl-x64。
.PARAMETER X86BuildDir
  x86 Vulkan 构建目录，缺省 mesa\build\x86。
.PARAMETER X86GlBuildDir
  x86 OpenGL 构建目录，缺省 mesa\build\gl-x86。
#>
# 文档：VK
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string] $OutRoot = (Join-Path $PSScriptRoot 'out'),
  [string] $Stamp = '',
  [switch] $WithGl,
  [switch] $WithX64,
  [switch] $WithX86,
  [string] $Src = '',
  [string] $BuildDir = '',
  [string] $GlBuildDir = '',
  [string] $X64BuildDir = '',
  [string] $X64GlBuildDir = '',
  [string] $X86BuildDir = '',
  [string] $X86GlBuildDir = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$Utf8 = [Text.UTF8Encoding]::new($false)
# git 的提交说明是 UTF-8；不设的话 pwsh 按控制台代码页（936）解码原生命令输出，中文乱码、还会吞换行
[Console]::OutputEncoding = $Utf8
$OutputEncoding = $Utf8

function Resolve-InputPath([string] $Path, [string] $Default) {
  if ($Path -eq '') { return $Default }
  # 同时接受相对路径和 Windows 绝对路径；相对路径按调用目录解析。
  return [IO.Path]::GetFullPath($Path, (Get-Location).Path)
}

$MesaRoot  = $PSScriptRoot
$RepoRoot  = Split-Path $MesaRoot -Parent
$Src       = Resolve-InputPath $Src (Join-Path $MesaRoot 'src\mesa-26.0.8')
$BuildDir  = Resolve-InputPath $BuildDir (Join-Path $MesaRoot 'build\arm64')
$GlBuildDir = Resolve-InputPath $GlBuildDir (Join-Path $MesaRoot 'build\gl-arm64')
$X64BuildDir = Resolve-InputPath $X64BuildDir (Join-Path $MesaRoot 'build\x64')
$X64GlBuildDir = Resolve-InputPath $X64GlBuildDir (Join-Path $MesaRoot 'build\gl-x64')
$X86BuildDir = Resolve-InputPath $X86BuildDir (Join-Path $MesaRoot 'build\x86')
$X86GlBuildDir = Resolve-InputPath $X86GlBuildDir (Join-Path $MesaRoot 'build\gl-x86')
$VkDir     = Join-Path $BuildDir 'src\panfrost\vulkan'
$Dll       = Join-Path $VkDir 'vulkan_panfrost.dll'
$Pdb       = Join-Path $VkDir 'vulkan_panfrost.pdb'
$BuildJson = Join-Path $VkDir 'panfrost_icd.aarch64.json'
$X64VkDir  = Join-Path $X64BuildDir 'src\panfrost\vulkan'
$X64Dll    = Join-Path $X64VkDir 'vulkan_panfrost.dll'
$X64Pdb    = Join-Path $X64VkDir 'vulkan_panfrost.pdb'
# x86 档。实体进包用 *_x86.dll 名（与 *_arm64/_x64 同一命名法；32 位进程不经转发 DLL 直接装它们）；
# ICD 清单沿用构建产物名 panfrost_icd.i686.json（与 aarch64 清单不同名，加载器按 JSON 文件名去重）。
$X86VkDir  = Join-Path $X86BuildDir 'src\panfrost\vulkan'
$X86Dll    = Join-Path $X86VkDir 'vulkan_panfrost.dll'
$X86BuildJson = Join-Path $X86VkDir 'panfrost_icd.i686.json'
$X86PkgDllName = 'vulkan_panfrost_x86.dll'
$X86JsonName   = 'panfrost_icd.i686.json'
$BoardX86Dll   = 'C:\rock5t\gpu\vulkan\vulkan_panfrost_x86.dll'
$CrossFile = Join-Path $MesaRoot 'cross\aarch64-clangcl.txt'
$NativeFile = Join-Path $MesaRoot 'cross\build-x64-clangcl.txt'
$X64NativeFile = Join-Path $MesaRoot 'cross\win-x64-clangcl.ini'
$ForwarderBuilder = Join-Path $RepoRoot 'umdfwd\build-umdfwd.ps1'
$Installer = Join-Path $RepoRoot 'tools\install-vulkan.ps1'
$BoardDll  = 'C:\rock5t\gpu\vulkan\vulkan_panfrost.dll'
$JsonName  = 'panfrost_icd.aarch64.json'
$VsRoot    = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars    = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$Llvm      = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin'
$BaseCommit = 'bb58b8a'
$WantExports = @('vk_icdGetInstanceProcAddr', 'vk_icdGetPhysicalDeviceProcAddr', 'vk_icdNegotiateLoaderICDInterfaceVersion')
# Windows 11 自带的 DLL（小写）；另加 api-ms-win-*（API 集，含 UCRT 的 api-ms-win-crt-*，转到系统的 ucrtbase.dll）
$SystemDlls = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'cfgmgr32.dll', 'ucrtbase.dll', 'ntdll.dll',
  'ws2_32.dll', 'ole32.dll', 'shell32.dll', 'bcrypt.dll', 'setupapi.dll', 'version.dll', 'dxgi.dll', 'd3d12.dll')
# GL 档产物（-WithGl）。opengl32.dll 必须有；不带 -WithX64 时 libgallium_wgl.dll 仍可选
$GlBuild = $GlBuildDir
$GlDlls = @(
  @{ Name = 'opengl32.dll';       Path = Join-Path $GlBuild 'src\gallium\targets\libgl-gdi\opengl32.dll'; Optional = $false },
  @{ Name = 'libgallium_wgl.dll'; Path = Join-Path $GlBuild 'src\gallium\targets\wgl\libgallium_wgl.dll';  Optional = $true  }
)
$X64GlDlls = @(
  @{ Name = 'opengl32.dll';       Path = Join-Path $X64GlBuildDir 'src\gallium\targets\libgl-gdi\opengl32.dll' },
  @{ Name = 'libgallium_wgl.dll'; Path = Join-Path $X64GlBuildDir 'src\gallium\targets\wgl\libgallium_wgl.dll' }
)
$X86GlDlls = @(
  @{ Name = 'opengl32.dll';       Path = Join-Path $X86GlBuildDir 'src\gallium\targets\libgl-gdi\opengl32.dll' },
  @{ Name = 'libgallium_wgl.dll'; Path = Join-Path $X86GlBuildDir 'src\gallium\targets\wgl\libgallium_wgl.dll' }
)

function Fail([string] $Msg) { Write-Host "package.ps1: $Msg" -ForegroundColor Red; exit 1 }
function Sha([string] $Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLower() }
function First([string[]] $Lines) { if ($Lines) { ($Lines | Where-Object { $_.Trim() } | Select-Object -First 1).Trim() } else { '?' } }

# --buildtype=release 不产出 .pdb（debug=false），.pdb 仅在存在时一并进包（与 mesa\build.ps1 的 -D3d12/-Hmft 同口径）。
$required = @($Dll, $BuildJson, $CrossFile, $NativeFile, $Installer, $ForwarderBuilder)
if ($WithX64) { $required += @($X64Dll, $X64NativeFile) }
if ($WithX86) { $required += @($X86Dll, $X86BuildJson) }   # GL 实体在 1e 段核对（带 -WithGl 才要求）
foreach ($f in $required) { if (-not (Test-Path -LiteralPath $f)) { Fail "缺 $f" } }

# ---- 环境：vcvarsall x64_arm64（dumpbin、版本号），Python 用户 Scripts（meson/ninja） --------------------------------
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
Merge-DuplicateEnvironment
$envLines = & cmd.exe /d /c "`"$VcVars`" x64_arm64 >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Fail 'vcvarsall x64_arm64 失败' }
foreach ($line in $envLines) { if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] } }
$PyScripts = (& python -c "import sysconfig; print(sysconfig.get_path('scripts', 'nt_user'))").Trim()
$env:PATH = "$PyScripts;$env:PATH"

# ---- 1. dumpbin 核对 ---------------------------------------------------------------------------------------------
Write-Host '== 1. dumpbin'
$hdr = & dumpbin /nologo /headers $Dll
if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /headers 失败' }
$machineLine = First ($hdr | Select-String -Pattern '^\s+\w+ machine \(' | ForEach-Object Line)
if ($machineLine -notmatch '^AA64 machine \(ARM64\)$') { Fail "machine 不是 AA64：$machineLine" }
Write-Host "  machine: $machineLine"

$exp = & dumpbin /nologo /exports $Dll
if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /exports 失败' }
$exports = @($exp | ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)') { $Matches[1] } } | Sort-Object)
if ((Compare-Object $exports ($WantExports | Sort-Object)) ) { Fail "导出不对：$($exports -join ', ')" }
Write-Host "  exports: $($exports -join ', ')"

$dep = & dumpbin /nologo /dependents $Dll
if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /dependents 失败' }
$deps = @($dep | ForEach-Object { if ($_ -match '^\s{4}(\S+\.dll)\s*$') { $Matches[1] } })
if (-not $deps) { Fail '没读到依赖' }
$bad = @($deps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $SystemDlls -notcontains $_.ToLower() })
if ($bad) { Fail "有非系统依赖：$($bad -join ', ')" }
Write-Host "  dependents: $($deps -join ', ')"

# ---- 1a. x64 Vulkan 驱动核对（-WithX64） ------------------------------------------------------------------------------
$X64Info = [Collections.Generic.List[string]]::new()
$X64BuildOpts = ''
if ($WithX64) {
  Write-Host '== 1a. dumpbin (x64 Vulkan)'
  $x64hdr = & dumpbin /nologo /headers $X64Dll
  if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /headers failed (x64 Vulkan)' }
  $x64machine = First ($x64hdr | Select-String -Pattern '^\s+\w+ machine \(' | ForEach-Object Line)
  if ($x64machine -notmatch '^8664 machine \(x64\)$') { Fail "x64 Vulkan machine is not 8664: $x64machine" }

  $x64exp = & dumpbin /nologo /exports $X64Dll
  if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /exports failed (x64 Vulkan)' }
  $x64exports = @($x64exp | ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)') { $Matches[1] } } | Sort-Object)
  if (Compare-Object $x64exports ($WantExports | Sort-Object)) { Fail "x64 Vulkan exports are invalid: $($x64exports -join ', ')" }

  $x64dep = & dumpbin /nologo /dependents $X64Dll
  if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /dependents failed (x64 Vulkan)' }
  $x64deps = @($x64dep | ForEach-Object { if ($_ -match '^\s{4}(\S+\.dll)\s*$') { $Matches[1] } })
  if (-not $x64deps) { Fail 'no x64 Vulkan dependencies found' }
  $x64bad = @($x64deps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $SystemDlls -notcontains $_.ToLower() })
  if ($x64bad) { Fail "x64 Vulkan has non-system dependencies: $($x64bad -join ', ')" }
  Write-Host "  machine: $x64machine; exports: $($x64exports.Count); dependents: $($x64deps -join ', ')"
  $X64Info.Add("machine         $x64machine")
  $X64Info.Add("exports         $($x64exports -join ', ')")
  $X64Info.Add("dependents      $($x64deps -join ', ')")
  $X64Info.Add("size            $((Get-Item -LiteralPath $X64Dll).Length) 字节")
  $x64MesonLog = Join-Path $X64BuildDir 'meson-logs\meson-log.txt'
  if (Test-Path -LiteralPath $x64MesonLog) {
    $X64BuildOpts = (Select-String -LiteralPath $x64MesonLog -Pattern '^Build Options: (.*)$' | Select-Object -First 1).Matches[0].Groups[1].Value
  }
}

# ---- 1b. GL dll dumpbin 核对（-WithGl） --------------------------------------------------------------------
$GlCopy = @()
$GlInfo = [Collections.Generic.List[string]]::new()
$GlOpts = ''
$X64GlOpts = ''
if ($WithGl) {
  Write-Host '== 1b. dumpbin（GL）'
  # GL dll 的依赖白名单：系统 DLL + api-ms-win-* + vulkan-1.dll（zink 导入系统 Vulkan loader）+ 包里的 GL dll
  # 互链（opengl32.dll 薄壳链 libgallium_wgl.dll）
  $GlAllow = @($SystemDlls) + @('vulkan-1.dll') + @($GlDlls | ForEach-Object Name)
  foreach ($gd in $GlDlls) {
    if (-not (Test-Path -LiteralPath $gd.Path)) {
      if (-not $gd.Optional -or $WithX64) { Fail "missing $($gd.Path) (build the ARM64 OpenGL library first)" }
      Write-Host "  $($gd.Name)：不存在（build\gl-arm64 未产出），跳过"
      $GlInfo.Add("[$($gd.Name)]")
      $GlInfo.Add('  不存在（build\gl-arm64 未产出），跳过')
      continue
    }
    $hdr = & dumpbin /nologo /headers $gd.Path
    if ($LASTEXITCODE -ne 0) { Fail "dumpbin /headers 失败（$($gd.Name)）" }
    $gmachine = First ($hdr | Select-String -Pattern '^\s+\w+ machine \(' | ForEach-Object Line)
    if ($gmachine -notmatch '^AA64 machine \(ARM64\)$') { Fail "$($gd.Name) machine 不是 AA64：$gmachine" }
    $gdep = & dumpbin /nologo /dependents $gd.Path
    if ($LASTEXITCODE -ne 0) { Fail "dumpbin /dependents 失败（$($gd.Name)）" }
    $gdeps = @($gdep | ForEach-Object { if ($_ -match '^\s{4}(\S+\.dll)\s*$') { $Matches[1] } })
    $gbad = @($gdeps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $GlAllow -notcontains $_.ToLower() })
    if ($gbad) { Fail "$($gd.Name) 有白名单外依赖：$($gbad -join ', ')" }
    Write-Host "  $($gd.Name): $gmachine；dependents: $($gdeps -join ', ')"
    $GlInfo.Add("[$($gd.Name)]")
    $GlInfo.Add("machine         $gmachine")
    $GlInfo.Add("size            $((Get-Item -LiteralPath $gd.Path).Length) 字节")
    $GlInfo.Add("dependents      $($gdeps -join ', ')")
    $GlCopy += $gd.Path
  }
  if ($WithX64) {
    Write-Host '== 1c. dumpbin (x64 GL)'
    foreach ($gd in $X64GlDlls) {
      if (-not (Test-Path -LiteralPath $gd.Path)) { Fail "missing $($gd.Path) (build the x64 OpenGL library first)" }
      $x64ghdr = & dumpbin /nologo /headers $gd.Path
      if ($LASTEXITCODE -ne 0) { Fail "dumpbin /headers failed (x64 $($gd.Name))" }
      $x64gmachine = First ($x64ghdr | Select-String -Pattern '^\s+\w+ machine \(' | ForEach-Object Line)
      if ($x64gmachine -notmatch '^8664 machine \(x64\)$') { Fail "x64 $($gd.Name) machine is not 8664: $x64gmachine" }
      $x64gdep = & dumpbin /nologo /dependents $gd.Path
      if ($LASTEXITCODE -ne 0) { Fail "dumpbin /dependents failed (x64 $($gd.Name))" }
      $x64gdeps = @($x64gdep | ForEach-Object { if ($_ -match '^\s{4}(\S+\.dll)\s*$') { $Matches[1] } })
      $x64gbad = @($x64gdeps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $GlAllow -notcontains $_.ToLower() })
      if ($x64gbad) { Fail "x64 $($gd.Name) has dependencies outside the allowlist: $($x64gbad -join ', ')" }
      Write-Host "  x64 $($gd.Name): $x64gmachine; dependents: $($x64gdeps -join ', ')"
      $GlInfo.Add("[x64 $($gd.Name)]")
      $GlInfo.Add("machine         $x64gmachine")
      $GlInfo.Add("size            $((Get-Item -LiteralPath $gd.Path).Length) 字节")
      $GlInfo.Add("dependents      $($x64gdeps -join ', ')")
    }
  }
  $glLog = Join-Path $GlBuild 'meson-logs\meson-log.txt'
  if (Test-Path -LiteralPath $glLog) {
    $GlOpts = (Select-String -LiteralPath $glLog -Pattern '^Build Options: (.*)$' | Select-Object -First 1).Matches[0].Groups[1].Value
  }
  $x64GlLog = Join-Path $X64GlBuildDir 'meson-logs\meson-log.txt'
  if ($WithX64 -and (Test-Path -LiteralPath $x64GlLog)) {
    $X64GlOpts = (Select-String -LiteralPath $x64GlLog -Pattern '^Build Options: (.*)$' | Select-Object -First 1).Matches[0].Groups[1].Value
  }
}

# ---- 1d. x86 Vulkan 驱动核对（-WithX86） --------------------------------------------------------------------
$X86Info = [Collections.Generic.List[string]]::new()
$X86BuildOpts = ''
$X86GlOpts = ''
if ($WithX86) {
  Write-Host '== 1d. dumpbin (x86 Vulkan)'
  $x86hdr = & dumpbin /nologo /headers $X86Dll
  if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /headers failed (x86 Vulkan)' }
  $x86machine = First ($x86hdr | Select-String -Pattern '^\s+\w+ machine \(' | ForEach-Object Line)
  if ($x86machine -notmatch '^14C machine \(x86\)$') { Fail "x86 Vulkan machine is not 14C: $x86machine" }

  $x86exp = & dumpbin /nologo /exports $X86Dll
  if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /exports failed (x86 Vulkan)' }
  $x86exports = @($x86exp | ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)') { $Matches[1] } } | Sort-Object)
  if (Compare-Object $x86exports ($WantExports | Sort-Object)) { Fail "x86 Vulkan exports are invalid: $($x86exports -join ', ')" }

  $x86dep = & dumpbin /nologo /dependents $X86Dll
  if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /dependents failed (x86 Vulkan)' }
  $x86deps = @($x86dep | ForEach-Object { if ($_ -match '^\s{4}(\S+\.dll)\s*$') { $Matches[1] } })
  if (-not $x86deps) { Fail 'no x86 Vulkan dependencies found' }
  $x86bad = @($x86deps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $SystemDlls -notcontains $_.ToLower() })
  if ($x86bad) { Fail "x86 Vulkan has non-system dependencies: $($x86bad -join ', ')" }
  Write-Host "  machine: $x86machine; exports: $($x86exports.Count); dependents: $($x86deps -join ', ')"
  $X86Info.Add("machine         $x86machine")
  $X86Info.Add("exports         $($x86exports -join ', ')")
  $X86Info.Add("dependents      $($x86deps -join ', ')")
  $X86Info.Add("size            $((Get-Item -LiteralPath $X86Dll).Length) 字节")
  $x86MesonLog = Join-Path $X86BuildDir 'meson-logs\meson-log.txt'
  if (Test-Path -LiteralPath $x86MesonLog) {
    $X86BuildOpts = (Select-String -LiteralPath $x86MesonLog -Pattern '^Build Options: (.*)$' | Select-Object -First 1).Matches[0].Groups[1].Value
  }
  if ($WithGl) {
    Write-Host '== 1e. dumpbin (x86 GL)'
    # 与 1c 同一白名单：系统 DLL + api-ms-win-* + vulkan-1.dll + 包内 GL dll
    foreach ($gd in $X86GlDlls) {
      if (-not (Test-Path -LiteralPath $gd.Path)) { Fail "missing $($gd.Path) (build the x86 OpenGL library first)" }
      $x86ghdr = & dumpbin /nologo /headers $gd.Path
      if ($LASTEXITCODE -ne 0) { Fail "dumpbin /headers failed (x86 $($gd.Name))" }
      $x86gmachine = First ($x86ghdr | Select-String -Pattern '^\s+\w+ machine \(' | ForEach-Object Line)
      if ($x86gmachine -notmatch '^14C machine \(x86\)$') { Fail "x86 $($gd.Name) machine is not 14C: $x86gmachine" }
      $x86gdep = & dumpbin /nologo /dependents $gd.Path
      if ($LASTEXITCODE -ne 0) { Fail "dumpbin /dependents failed (x86 $($gd.Name))" }
      $x86gdeps = @($x86gdep | ForEach-Object { if ($_ -match '^\s{4}(\S+\.dll)\s*$') { $Matches[1] } })
      $x86gbad = @($x86gdeps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $GlAllow -notcontains $_.ToLower() })
      if ($x86gbad) { Fail "x86 $($gd.Name) has dependencies outside the allowlist: $($x86gbad -join ', ')" }
      Write-Host "  x86 $($gd.Name): $x86gmachine; dependents: $($x86gdeps -join ', ')"
      $GlInfo.Add("[x86 $($gd.Name)]")
      $GlInfo.Add("machine         $x86gmachine")
      $GlInfo.Add("size            $((Get-Item -LiteralPath $gd.Path).Length) 字节")
      $GlInfo.Add("dependents      $($x86gdeps -join ', ')")
    }
    $x86GlLog = Join-Path $X86GlBuildDir 'meson-logs\meson-log.txt'
    if (Test-Path -LiteralPath $x86GlLog) {
      $X86GlOpts = (Select-String -LiteralPath $x86GlLog -Pattern '^Build Options: (.*)$' | Select-Object -First 1).Matches[0].Groups[1].Value
    }
  }
}

# ---- 2. ICD JSON ---------------------------------------------------------------------------------------------------
$j = Get-Content -LiteralPath $BuildJson -Raw | ConvertFrom-Json
$api = [string]$j.ICD.api_version
$arch = [string]$j.ICD.library_arch
$ffv = [string]$j.file_format_version
if (-not $api -or -not $ffv) { Fail "$BuildJson 缺字段" }
$esc = $BoardDll.Replace('\', '\\')
$jsonText = @"
{
    "ICD": {
        "api_version": "$api",
        "library_arch": "$arch",
        "library_path": "$esc"
    },
    "file_format_version": "$ffv"
}
"@ -replace "`r`n", "`n"
$chk = $jsonText | ConvertFrom-Json
if ($chk.ICD.library_path -ne $BoardDll) { Fail 'JSON 生成有误' }

# x86 ICD 清单（字段照构建产物，library_path 指向 x86 实体的板上路径；驱动包里由 tools\build.ps1
# 再改写成 DriverStore 相对形式 .\vulkan_panfrost_x86.dll）
$X86JsonText = ''
if ($WithX86) {
  $j86 = Get-Content -LiteralPath $X86BuildJson -Raw | ConvertFrom-Json
  $api86 = [string]$j86.ICD.api_version
  $arch86 = [string]$j86.ICD.library_arch
  $ffv86 = [string]$j86.file_format_version
  if (-not $api86 -or -not $ffv86) { Fail "$X86BuildJson 缺字段" }
  $esc86 = $BoardX86Dll.Replace('\', '\\')
  $X86JsonText = @"
{
    "ICD": {
        "api_version": "$api86",
        "library_arch": "$arch86",
        "library_path": "$esc86"
    },
    "file_format_version": "$ffv86"
}
"@ -replace "`r`n", "`n"
  $chk86 = $X86JsonText | ConvertFrom-Json
  if ($chk86.ICD.library_path -ne $BoardX86Dll) { Fail 'x86 JSON 生成有误' }
}

$ForwarderInfo = [Collections.Generic.List[string]]::new()
function Add-Forwarder {
  param(
    [string] $Arm64Dll,
    [string] $X64Dll,
    [string] $OutputName,
    [string] $Arm64Target,
    [string] $X64Target,
    [string] $ShimSource,
    [string] $Kind,
    [string] $OutDir,
    [string] $Tag
  )
  $work = Join-Path $RepoRoot ("out\umdfwd\{0}-{1}" -f (Split-Path $OutDir -Leaf), $Tag)
  $fwdArgs = @('-Arm64Dll', $Arm64Dll, '-X64Dll', $X64Dll, '-OutputName', $OutputName,
    '-Arm64Target', $Arm64Target, '-X64Target', $X64Target, '-ShimSource', $ShimSource, '-Kind', $Kind,
    '-OutDir', $OutDir, '-WorkDir', $work)
  Write-Host "== shim $OutputName ($ShimSource, kind $Kind)"
  $lines = @(& pwsh -NoProfile -File $ForwarderBuilder @fwdArgs 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  $lines | Where-Object { $_ -match '^UMDFWD |WARNING|dumpbin /|peview |FileVersion|SHIMCHECK-(LOAD|CALL|ENTITY|DBG)|^  RESULT' } |
    ForEach-Object { Write-Host "  $_" }
  if ($code -ne 0) { Fail "failed to build the shim $OutputName (exit $code); see $work\build-umdfwd.txt" }
  foreach ($line in @($lines | Where-Object { $_ -match '^UMDFWD (shim|arm64|x64) ' })) { $ForwarderInfo.Add($line) }
}

# ---- 3. 出包 -------------------------------------------------------------------------------------------------------
$now = Get-Date
$out = Join-Path $OutRoot $(if ($Stamp) { $Stamp } else { $now.ToString('yyyyMMdd-HHmmss') })
New-Item -ItemType Directory -Force $out | Out-Null
$plainCopy = @($Installer)
if (Test-Path -LiteralPath $Pdb) { $plainCopy += $Pdb }
if (-not $WithX64) { $plainCopy += $Dll }
Copy-Item -LiteralPath $plainCopy -Destination $out
foreach ($p in $GlCopy) {
  # x64 档的 WGL 主体与 ARM64 主体由通用转发构建脚本一起复制。
  if ($WithX64 -and (Split-Path $p -Leaf) -eq 'libgallium_wgl.dll') { continue }
  Copy-Item -LiteralPath $p -Destination $out
}
if ($WithX64) {
  if (Test-Path -LiteralPath $X64Pdb) {
    Copy-Item -LiteralPath $X64Pdb -Destination (Join-Path $out 'vulkan_panfrost_x64.pdb')
  }
  Add-Forwarder -Arm64Dll $Dll -X64Dll $X64Dll -OutputName 'vulkan_panfrost.dll' `
    -Arm64Target 'vulkan_panfrost_arm64.dll' -X64Target 'vulkan_panfrost_x64.dll' -ShimSource 'vkshim.c' -Kind 'vk' -OutDir $out -Tag 'vulkan'
  if ($WithGl) {
    $arm64Wgl = ($GlDlls | Where-Object Name -eq 'libgallium_wgl.dll').Path
    $x64Wgl = ($X64GlDlls | Where-Object Name -eq 'libgallium_wgl.dll').Path
    Add-Forwarder -Arm64Dll $arm64Wgl -X64Dll $x64Wgl -OutputName 'libgallium_wgl.dll' `
      -Arm64Target 'libgallium_wgl_arm64.dll' -X64Target 'libgallium_wgl_x64.dll' -ShimSource 'wglshim.c' -Kind 'wgl' -OutDir $out -Tag 'wgl'
  }
}
# x86 实体与 i686 清单进包（不经过转发 DLL：32 位进程装不进 ARM64X 映像）
if ($WithX86) {
  Copy-Item -LiteralPath $X86Dll -Destination (Join-Path $out $X86PkgDllName)
  if ($WithGl) {
    $x86Wgl = ($X86GlDlls | Where-Object Name -eq 'libgallium_wgl.dll').Path
    Copy-Item -LiteralPath $x86Wgl -Destination (Join-Path $out 'libgallium_wgl_x86.dll')
  }
  [IO.File]::WriteAllText((Join-Path $out $X86JsonName), $X86JsonText + "`n", $Utf8)
}
[IO.File]::WriteAllText((Join-Path $out $JsonName), $jsonText + "`n", $Utf8)

Push-Location $Src
try {
  $head = (& git rev-parse HEAD).Trim()
  $branch = (& git rev-parse --abbrev-ref HEAD).Trim()
  $dirty = @(& git status --porcelain --untracked-files=no)
  # 公开仓库的源码树（mesa\fetch-mesa.ps1 浅取的公开提交）里没有基线 $BaseCommit：不列提交，git 的报错不进输出
  $commits = @(& git log --reverse --format='%h %s' "$BaseCommit..HEAD" 2>$null)
} finally { Pop-Location }
# mesa\patches\ 与 mesa\dl\ 不随公开仓库导出：没有时补丁不列、源码包哈希不写，其余照旧
$patchDir = Join-Path $MesaRoot 'patches'
$patches = @(if (Test-Path -LiteralPath $patchDir) { Get-ChildItem -LiteralPath $patchDir -Filter '*.patch' | Sort-Object Name })
$tarShaFile = Join-Path $MesaRoot 'dl\mesa-26.0.8.tar.xz.sha256'
$buildOpts = (Select-String -LiteralPath (Join-Path $BuildDir 'meson-logs\meson-log.txt') -Pattern '^Build Options: (.*)$' |
  Select-Object -First 1).Matches[0].Groups[1].Value
# mesa\w1（w1.c + include 替身头）已退役，只剩头替身 mesa\winshim（8 个头，无实现，不进链接）
$shimFiles = @(Get-ChildItem -LiteralPath (Join-Path $MesaRoot 'winshim') -Recurse -File | Sort-Object FullName)
$x64Log = Join-Path $X64BuildDir 'meson-logs\testlog.txt'
$x64Test = if (Test-Path -LiteralPath $x64Log) {
  $ok = (Select-String -LiteralPath $x64Log -Pattern '^Ok:\s+(\d+)' | Select-Object -Last 1)
  $fl = (Select-String -LiteralPath $x64Log -Pattern '^Fail:\s+(\d+)' | Select-Object -Last 1)
  "x64 原生构建 meson test：Ok $(if ($ok) { $ok.Matches[0].Groups[1].Value } else { '?' }), Fail $(if ($fl) { $fl.Matches[0].Groups[1].Value } else { '?' })（$((Get-Item -LiteralPath $x64Log).LastWriteTime.ToString('yyyy-MM-dd HH:mm'))，$x64Log）"
} else { 'x64 原生构建没有 testlog' }

$info = [Collections.Generic.List[string]]::new()
$info.Add('gpu-win Mesa PanVK（Vulkan ICD）ARM64 包' + $(if ($WithX64) { ' + x64 实体 + ARM64X 垫片 DLL' }) + $(if ($WithX86) { ' + x86 实体与 i686 ICD 清单' }) + $(if ($WithGl) { ' + zink GL（opengl32.dll / libgallium_wgl.dll）' }))
$info.Add("built (local)   $($now.ToString('yyyy-MM-dd HH:mm:ss zzz'))")
$info.Add("built (utc)     $($now.ToUniversalTime().ToString('yyyy-MM-dd HH:mm:ss'))")
$info.Add("board path      $BoardDll；ICD JSON 注册在 HKLM\SOFTWARE\Khronos\Vulkan\Drivers（tools\install-vulkan.ps1）")
$info.Add('')
$info.Add('[source]')
$info.Add("mesa            26.0.8，$(if (Test-Path -LiteralPath $tarShaFile) { "tarball sha256 $((Get-Content -LiteralPath $tarShaFile -Raw).Split(' ')[0])" } else { '没有 mesa\dl 的源码包哈希（源码树取自 git，见下一行）' })")
$info.Add("git             $Src 本地仓库，分支 $branch，HEAD $head，基线 $BaseCommit$(if ($dirty) { "；工作区有未提交改动：$($dirty -join '; ')" } else { '；工作区干净' })")
$info.Add("commits         $($commits.Count) 个（$BaseCommit..HEAD，= mesa\patches\ 的 $($patches.Count) 个补丁）：")
foreach ($c in $commits) { $info.Add("  $c") }
$info.Add('patches         （sha256  文件名）')
foreach ($p in $patches) { $info.Add("  $(Sha $p.FullName)  $($p.Name)") }
$info.Add("winshim         （sha256，mesa\winshim 头替身 8 个头）")
foreach ($w in $shimFiles) { $info.Add("  $(Sha $w.FullName)  $($w.FullName.Substring($MesaRoot.Length + 1))") }
$info.Add("pregen          pregen\SHA256SUMS sha256 $(Sha (Join-Path $MesaRoot 'pregen\SHA256SUMS'))")
$info.Add('')
$info.Add('[build]')
$info.Add("meson options   $buildOpts")
$info.Add("build dir       $BuildDir")
if ($WithX64) {
  $info.Add("x64 options     $(if ($X64BuildOpts) { $X64BuildOpts } else { '?' })")
  $info.Add("x64 build dir   $X64BuildDir")
  $info.Add("x64 native file $(Sha $X64NativeFile)  cross\win-x64-clangcl.ini")
}
if ($WithX86) {
  $info.Add("x86 options     $(if ($X86BuildOpts) { $X86BuildOpts } else { '?' })")
  $info.Add("x86 build dir   $X86BuildDir")
  $info.Add("x86 cross file  $(Sha (Join-Path $MesaRoot 'cross\i686-clangcl.txt'))  cross\i686-clangcl.txt")
}
$info.Add("cross file      $(Sha $CrossFile)  cross\aarch64-clangcl.txt")
$info.Add("native file     $(Sha $NativeFile)  cross\build-x64-clangcl.txt（build 机，只为过探测）")
$info.Add("clang-cl        $(First (& (Join-Path $Llvm 'clang-cl.exe') --version))（--target=aarch64-pc-windows-msvc）")
$info.Add("lld-link        $(First (& (Join-Path $Llvm 'lld-link.exe') --version))")
$info.Add("llvm-lib        $(Join-Path $Llvm 'llvm-lib.exe')")
$info.Add("msvc            $env:VCToolsVersion（vcvarsall x64_arm64；ARM64 CRT/SDK 库，dumpbin）")
$info.Add("windows sdk     $($env:WindowsSDKVersion.TrimEnd('\'))")
$info.Add("crt             /MT 编译 + /NODEFAULTLIB:libucrt.lib ucrt.lib（vcruntime 静态，UCRT 用系统的 ucrtbase.dll）")
$info.Add("meson           $(First (& meson --version))")
$info.Add("ninja           $(First (& ninja --version))")
$info.Add("python          $(First (& python --version))")
$info.Add("unit tests      n/a（ARM64 交叉，needs_exe_wrapper）；$x64Test")
$info.Add('')
$info.Add('[dumpbin ARM64 vulkan_panfrost.dll]')
$info.Add("machine         $machineLine")
$info.Add("exports         $($exports -join ', ')")
$info.Add("dependents      $($deps -join ', ')")
$info.Add("size            $((Get-Item -LiteralPath $Dll).Length) 字节")
if ($WithX64) {
  $info.Add('')
  $info.Add('[dumpbin x64 vulkan_panfrost.dll]')
  foreach ($l in $X64Info) { $info.Add($l) }
}
if ($WithX86) {
  $info.Add('')
  $info.Add("[dumpbin x86 vulkan_panfrost.dll]（进包名 $X86PkgDllName，32 位进程直接装，不经转发 DLL）")
  foreach ($l in $X86Info) { $info.Add($l) }
}
$info.Add('')
$info.Add('[icd json]')
$info.Add("$JsonName：api_version $api、library_arch $arch、file_format_version $ffv、library_path $BoardDll")
if ($WithX86) {
  $info.Add("$X86JsonName：api_version $api86、library_arch $arch86、file_format_version $ffv86、library_path $BoardX86Dll（驱动包里由 tools\build.ps1 改写为 .\\vulkan_panfrost_x86.dll）")
}
if ($WithGl) {
  $info.Add('')
  $info.Add('[gl（ARM64 与可选 x64 / x86 构建）]')
  $info.Add("ARM64 build dir $GlBuildDir")
  if ($WithX64) { $info.Add("x64 build dir   $X64GlBuildDir") }
  if ($WithX86) {
    $info.Add("x86 build dir   $X86GlBuildDir")
    $info.Add("x86 options     $(if ($X86GlOpts) { $X86GlOpts } else { '?' })")
    $info.Add('x86             libgallium_wgl_x86.dll 进包（32 位进程用 SysWOW64 的系统 opengl32.dll，x86 薄壳只核对不进包）')
  }
  $info.Add("meson options   $(if ($GlOpts) { $GlOpts } else { '?' })")
  if ($WithX64) { $info.Add("x64 options     $(if ($X64GlOpts) { $X64GlOpts } else { '?' })") }
  foreach ($l in $GlInfo) { $info.Add($l) }
  if ($WithX64) {
    $info.Add('app-local        ARM64：opengl32.dll、垫片 libgallium_wgl.dll 与实体 libgallium_wgl_arm64.dll（x64 模拟进程再加 _x64）必须同目录')
  } else {
    $info.Add('app-local        opengl32.dll / libgallium_wgl.dll 与 exe 同目录即生效（opengl32 不在 KnownDLLs）')
  }
  $info.Add('                 zink 经系统 vulkan-1.dll → PanVK ICD（Khronos 键注册的 panfrost_icd.aarch64.json）')
}
if ($ForwarderInfo.Count) {
  $info.Add('')
  $info.Add('[ARM64X 转发 DLL]')
  $registeredNames = @('vulkan_panfrost.dll') + $(if ($WithGl) { @('libgallium_wgl.dll') } else { @() })
  $info.Add("registered names $($registeredNames -join ' / ') remain unchanged; code shims load the same-dir entity on first call: native view -> *_arm64.dll, ARM64EC view -> *_x64.dll")
  foreach ($l in $ForwarderInfo) { $info.Add($l) }
}
[IO.File]::WriteAllLines((Join-Path $out 'build-info.txt'), [string[]]$info, $Utf8)

$sums = Get-ChildItem -LiteralPath $out -File | Where-Object Name -ne 'SHA256SUMS' | Sort-Object Name |
  ForEach-Object { '{0}  {1}' -f (Sha $_.FullName), $_.Name }
[IO.File]::WriteAllLines((Join-Path $out 'SHA256SUMS'), [string[]]$sums, $Utf8)

Write-Host '== package'
$sums | ForEach-Object { Write-Host "  $_" }
Write-Host "output: $out"
exit 0
