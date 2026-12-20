# build-glcts.ps1：在电脑上用 MSVC 交叉编出 ARM64 版 glcts.exe（KHR-GL 一致性测试），并把可拷到开发板的产物收进一个目录。
# 编出的程序在电脑上跑不了（架构不同）；拷到开发板运行，见 docs/testing/conformance/cts/README.md。
# 不下载、不改 CTS 源码、不碰开发板。构建目录与产物都在 tools-dl\vk-gl-cts\ 下，不进版本管理。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-CONF-GLCTS
<#
.SYNOPSIS
  pwsh -NoProfile -File <仓库根>\tools\cts\build-glcts.ps1

.DESCRIPTION
  1. 合并重名环境变量后导入 VS 2022 BuildTools 的 vcvarsall x64_arm64（x64 主机 → ARM64 目标）。
  2. CMake + Ninja 配置 Release，只选 glcts 一个目标，CPU 与字节序标识显式给（原因见脚本里的注释）。
  3. 编 glcts。第二次运行走 Ninja 增量；换配置用 -Reconfigure，重来用 -Clean。
  4. 核对产物的 PE 机器类型是 ARM64（0xAA64），列出导入的 DLL。
  5. 收产物到 pkg-arm64-gl\<时间>\：glcts.exe、gl_cts\ 与 gles2\、gles3\、gles31\（运行时要读的数据）、
     mustpass\（KHR-GL 的必过清单与 mustpass.xml）、LICENSE、ARM64 VC 运行库、build-info.txt、SHA256SUMS。
  退出码 0 = 成功。产物目录路径写在倒数第二行的 pkg: 里，末行为 BUILD-GLCTS: OK。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # CTS 源码根（含 CMakeLists.txt）。缺省 tools-dl\vk-gl-cts\src
  [string]$CtsRoot,
  # 构建目录。缺省 tools-dl\vk-gl-cts\build-arm64-gl
  [string]$BuildDir,
  # 产物根目录，下面按时间建子目录。缺省 tools-dl\vk-gl-cts\pkg-arm64-gl
  [string]$PkgRoot,
  # 产物子目录名。缺省当前时间 yyyyMMdd-HHmmss
  [string]$PkgName,
  # 并行编译作业数。0 = 逻辑核数的一半；全核并行会让 cl.exe 因内存不足被终止
  [int]$Jobs = 0,
  # 先删掉构建目录，从头配置和编译
  [switch]$Clean,
  # 强制重新运行 CMake 配置（保留已编的目标文件）
  [switch]$Reconfigure,
  # 只编不打包
  [switch]$NoPackage
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
# 拷 150 MB 的运行数据时，Copy-Item 的进度条会刷满日志
$ProgressPreference = 'SilentlyContinue'
$utf8 = [Text.UTF8Encoding]::new($false)

function Write-Step([string]$Msg) { [Console]::WriteLine($Msg) }
function Stop-Build([string]$Msg) { [Console]::WriteLine("BUILD-GLCTS: FAIL ($Msg)"); exit 1 }

# ---- 0. 路径 ------------------------------------------------------------------------------------------------------------
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
# tools-dl 是维护者本机放下载的工具与源码的目录，不随仓库发布：取环境变量 RK3588GPU_TOOLS_DL，
# 没设时是仓库旁边的 tools-dl（<仓库根>\..\tools-dl）。
$toolsDl = if ($env:RK3588GPU_TOOLS_DL) { $env:RK3588GPU_TOOLS_DL } else { Join-Path (Split-Path $repo -Parent) 'tools-dl' }
$dlRoot = Join-Path $toolsDl 'vk-gl-cts'
if (-not $CtsRoot) { $CtsRoot = Join-Path $dlRoot 'src' }
if (-not $BuildDir) { $BuildDir = Join-Path $dlRoot 'build-arm64-gl' }
if (-not $PkgRoot) { $PkgRoot = Join-Path $dlRoot 'pkg-arm64-gl' }
if (-not $PkgName) { $PkgName = Get-Date -Format 'yyyyMMdd-HHmmss' }
$CtsRoot = [IO.Path]::GetFullPath($CtsRoot)
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$pkgDir = Join-Path ([IO.Path]::GetFullPath($PkgRoot)) $PkgName

# 必过清单的源目录：KHR-GL 的 caselist 与 mustpass.xml 都在这里
$mustpassSrc = Join-Path $CtsRoot 'external\openglcts\data\gl_cts\data\mustpass\gl\khronos_mustpass\main'
foreach ($f in @('CMakeLists.txt', 'external\openglcts\data\gl_cts\data\mustpass\gl\khronos_mustpass\main\mustpass.xml', 'LICENSE')) {
  if (-not (Test-Path -LiteralPath (Join-Path $CtsRoot $f))) {
    Stop-Build "CTS source incomplete: $CtsRoot\$f missing (run external\fetch_sources.py first)"
  }
}
# 构建目录只能建在源码树旁边，免得把目标文件写进别人的目录
if ($BuildDir -like "$CtsRoot*") { Stop-Build "build dir must be outside the source tree: $BuildDir" }
if ($Clean -and (Test-Path -LiteralPath $BuildDir)) { Remove-Item -LiteralPath $BuildDir -Recurse -Force }
New-Item -ItemType Directory -Force $BuildDir | Out-Null

# ---- 1. 工具链环境 -------------------------------------------------------------------------------------------------------
# 本机子进程里有多份大小写不同的 Path，vcvars 只改其中一份；先合并，否则 cl.exe 会丢。
. (Join-Path $PSScriptRoot '..\env-dedup.ps1')
Merge-DuplicateEnvironment
$env:VSLANG = '1033'
$vsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path -LiteralPath $vcvars)) { Stop-Build "vcvarsall.bat not found: $vcvars" }
$envLines = & cmd.exe /d /c "`"$vcvars`" x64_arm64 >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Stop-Build 'vcvarsall x64_arm64 failed' }
foreach ($line in $envLines) {
  if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
}
# CMake 与 Ninja 由 VS 的"CMake 工具"组件提供，不在 PATH；vcvars 装了该组件时才会自己加进去
$cmakeExt = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake'
foreach ($d in @((Join-Path $cmakeExt 'CMake\bin'), (Join-Path $cmakeExt 'Ninja'))) {
  if ((Test-Path -LiteralPath $d) -and ($env:PATH -notlike "*$d*")) { $env:PATH = "$d;$env:PATH" }
}
$tools = @{}
foreach ($t in @('cmake.exe', 'ninja.exe', 'cl.exe', 'dumpbin.exe', 'link.exe')) {
  $c = Get-Command $t -ErrorAction SilentlyContinue
  if (-not $c) { Stop-Build "$t not found after vcvarsall x64_arm64" }
  $tools[$t] = $c.Source
}
# qphelper 用 Python 生成 qpReleaseInfo.inl（取源码的版本与提交），要一个 3.x
$python = (Get-Command python.exe -ErrorAction SilentlyContinue).Source
if (-not $python) { Stop-Build 'python.exe not found on PATH (needed to generate qpReleaseInfo.inl)' }
$pyVer = (& $python -c "import sys; print('%d.%d.%d' % sys.version_info[:3])").Trim()

# ---- 2. 配置 -------------------------------------------------------------------------------------------------------------
$cmakeVer = (& $tools['cmake.exe'] --version | Select-Object -First 1).Trim()
$ninjaVer = (& $tools['ninja.exe'] --version).Trim()
$cacheFile = Join-Path $BuildDir 'CMakeCache.txt'
$needConfigure = $Reconfigure -or -not (Test-Path -LiteralPath $cacheFile)
if ($needConfigure) {
  # DE_CPU 显式给 X86_64，理由与 tools/cts/build-deqp-vk.ps1 相同（原因见
  # docs/testing/conformance/cts/README.md"为什么 CPU 标识写 X86_64"）：framework/opengl/wrapper/glwTypes.inl
  # 只在 WIN32+X86_64 上把 GLintptr、GLsizeiptr 定成 64 位，报 ARM_64 时它们退回 32 位 long，
  # glwDefs.cpp 的静态断言编不过。DE_ENDIANNESS 一并显式给，把取值来源留在命令行里。
  # SELECTED_BUILD_TARGETS 只留 glcts：deqp-egl、deqp-gles*、deqp-vk 这些不建。
  $cmakeArgs = @(
    '-S', $CtsRoot, '-B', $BuildDir, '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release',
    '-DDE_CPU=DE_CPU_X86_64',
    '-DSELECTED_BUILD_TARGETS=glcts',
    "-DPYTHON_EXECUTABLE=$python",
    '-DCMAKE_C_FLAGS=-DDE_ENDIANNESS=DE_LITTLE_ENDIAN',
    '-DCMAKE_CXX_FLAGS=-DDE_ENDIANNESS=DE_LITTLE_ENDIAN'
  )
  Write-Step ("configure: {0} {1}" -f $tools['cmake.exe'], ($cmakeArgs -join ' '))
  $cfgOut = & $tools['cmake.exe'] @cmakeArgs 2>&1
  $cfgExit = $LASTEXITCODE
  [IO.File]::WriteAllText((Join-Path $BuildDir '_configure.log'), ((@("cmake $($cmakeArgs -join ' ')", "exit $cfgExit") + $cfgOut) -join "`n") + "`n", $utf8)
  if ($cfgExit -ne 0) {
    $cfgOut | Select-Object -Last 20 | ForEach-Object { [Console]::WriteLine($_) }
    Stop-Build "cmake configure failed (exit $cfgExit, log $BuildDir\_configure.log)"
  }
  # 配置结果留一份：以后查"当时开了什么"
  $cfgOut | Where-Object { $_ -match '^(--|DE_|CMAKE_BUILD_TYPE|CMAKE_CXX_COMPILER)' } | Set-Content -LiteralPath (Join-Path $BuildDir '_configure-summary.txt') -Encoding utf8NoBOM
  Write-Step 'configure: ok'
} else {
  Write-Step 'configure: reused existing CMakeCache.txt (use -Reconfigure to redo)'
}

# ---- 3. 编译 -------------------------------------------------------------------------------------------------------------
# 缺省用一半核数：CTS 的单个翻译单元峰值内存可达数 GB，按核数全开会耗尽内存，
# 编译进程被系统终止且不打印任何诊断，ninja 只报 FAILED。单独重编同一个文件能过。
$jobs = if ($Jobs -gt 0) { $Jobs } else { [Math]::Max(1, [Environment]::ProcessorCount / 2) }
$buildStart = Get-Date
$buildArgs = @('--build', $BuildDir, '--target', 'glcts', '--parallel', "$jobs")
$logFile = Join-Path $BuildDir ("_build-{0}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))
Write-Step ("build: glcts with {0} jobs (log {1})" -f $jobs, $logFile)
& $tools['cmake.exe'] @buildArgs 2>&1 | Tee-Object -FilePath $logFile
$buildExit = $LASTEXITCODE
if ($buildExit -ne 0) { Stop-Build "cmake --build failed (exit $buildExit, log $logFile)" }
$buildSec = [int]((Get-Date) - $buildStart).TotalSeconds

# ---- 4. 核对产物 ---------------------------------------------------------------------------------------------------------
$binDir = Join-Path $BuildDir 'external\openglcts\modules'
$exe = Join-Path $binDir 'glcts.exe'
if (-not (Test-Path -LiteralPath $exe)) { Stop-Build "glcts.exe not built: $exe" }
# GL 与 GLES 的运行时数据（着色器源码、参照图）由 CMake 的 -data 目标拷在 exe 旁边
$dataDirs = @('gl_cts', 'gles2', 'gles3', 'gles31')
foreach ($d in $dataDirs) {
  $p = Join-Path $binDir $d
  if (-not (Test-Path -LiteralPath $p)) { Stop-Build "runtime directory missing next to exe: $p" }
}
$bytes = [IO.File]::ReadAllBytes($exe)
$peOff = [BitConverter]::ToInt32($bytes, 0x3C)
$machine = [BitConverter]::ToUInt16($bytes, $peOff + 4)
if ([BitConverter]::ToUInt32($bytes, $peOff) -ne 0x00004550 -or $machine -ne 0xAA64) {
  Stop-Build ('PE machine 0x{0:X4}, want 0xAA64 (ARM64)' -f $machine)
}

# 导入表：只许系统 DLL 与 opengl32.dll；出现别的说明把编译机上的东西链进来了，拷到板上会起不来。
$depsOut = & $tools['dumpbin.exe'] /nologo /dependents $exe 2>&1
if ($LASTEXITCODE -ne 0) { Stop-Build "dumpbin /dependents failed" }
$deps = @($depsOut | ForEach-Object { "$_".Trim() } | Where-Object { $_ -match '(?i)\.dll$' } | Sort-Object -Unique)
$allowed = @(
  'kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'shell32.dll', 'shlwapi.dll', 'comctl32.dll',
  'comdlg32.dll', 'ole32.dll', 'oleaut32.dll', 'ws2_32.dll', 'setupapi.dll', 'version.dll', 'winmm.dll',
  'bcrypt.dll', 'crypt32.dll', 'rpcrt4.dll', 'secur32.dll', 'dwmapi.dll', 'powrprof.dll', 'dxgi.dll',
  'dbghelp.dll', 'opengl32.dll',
  'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'concrt140.dll'
)
$bad = @($deps | Where-Object {
    $n = $_.ToLowerInvariant()
    ($allowed -notcontains $n) -and ($n -notmatch '^(api-ms-win-|ext-ms-)')
  })
if ($bad.Count -gt 0) { Stop-Build ("unexpected imports: " + ($bad -join ', ')) }
Write-Step ('pe: ARM64 (0xAA64), {0} bytes' -f $bytes.Length)
Write-Step 'cpu define: DE_CPU_X86_64 (workaround for glwTypes.inl on Windows ARM64, see build-info.txt)'
Write-Step ("imports: " + ($deps -join ', '))

# ---- 5. 打包 -------------------------------------------------------------------------------------------------------------
$pkgFiles = @()
$listCounts = @()
if (-not $NoPackage) {
  if (Test-Path -LiteralPath $pkgDir) { Stop-Build "package dir already exists: $pkgDir" }
  New-Item -ItemType Directory -Force $pkgDir | Out-Null
  Copy-Item -LiteralPath $exe -Destination $pkgDir
  # 运行时数据整目录搬进包
  foreach ($d in $dataDirs) { Copy-Item -LiteralPath (Join-Path $binDir $d) -Destination $pkgDir -Recurse }

  # 必过清单：KHR-GL 的各版本 caselist 与索引文件 mustpass.xml。
  # 不拷 *-gtf-main.txt：GTF 用例在 kc-cts（Khronos 会员仓库），本工作区没有那份源码，清单里的名字跑不出来。
  $mpDst = Join-Path $pkgDir 'mustpass'
  New-Item -ItemType Directory -Force $mpDst | Out-Null
  $listNames = @()
  foreach ($pat in @('gl3[0-3]-main.txt', 'gl4[0-6]-main.txt', 'gl42-compat-main.txt')) {
    $hit = @(Get-ChildItem -Path (Join-Path $mustpassSrc $pat) -File -ErrorAction SilentlyContinue)
    if ($hit.Count -eq 0) { Stop-Build "mustpass list not found: $mustpassSrc\$pat" }
    foreach ($f in $hit) { if ($listNames -notcontains $f.Name) { $listNames += $f.Name } }
  }
  foreach ($n in $listNames) {
    Copy-Item -LiteralPath (Join-Path $mustpassSrc $n) -Destination $mpDst
    $cases = @([IO.File]::ReadAllLines((Join-Path $mpDst $n)) |
      Where-Object { $_.Trim().Length -gt 0 -and -not $_.StartsWith('#') })
    $listCounts += [pscustomobject]@{ Name = $n; Cases = $cases.Count }
  }
  Copy-Item -LiteralPath (Join-Path $mustpassSrc 'mustpass.xml') -Destination $mpDst
  # 自检：包里不许出现 GTF 的清单（没有源码，跑不出来，留着只会让人以为覆盖了 GTF）
  $gtf = @(Get-ChildItem -LiteralPath $mpDst -File -Filter '*-gtf-main.txt')
  if ($gtf.Count -gt 0) { Stop-Build ("gtf lists must not be packaged: " + (($gtf | ForEach-Object { $_.Name }) -join ', ')) }

  # 许可证：CTS 源码根只有一份 Apache-2.0 文本，随产物一起拷
  Copy-Item -LiteralPath (Join-Path $CtsRoot 'LICENSE') -Destination $pkgDir

  # exe 用动态 CRT（/MD），板上没装 VC 运行库时就起不来，把 ARM64 运行库放在 exe 旁边（应用本地部署）
  $redistRoot = Join-Path $vsRoot 'VC\Redist\MSVC'
  $crtDir = @(Get-ChildItem -LiteralPath $redistRoot -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path (Join-Path $_.FullName 'arm64\Microsoft.VC143.CRT') } |
    Sort-Object Name -Descending | Select-Object -First 1)
  $crtCount = 0
  if ($crtDir.Count -gt 0) {
    $crtSrc = Join-Path $crtDir[0].FullName 'arm64\Microsoft.VC143.CRT'
    # 只放 exe 真正用到的两个：导入表里只有 MSVCP140 与 VCRUNTIME140，msvcp140 自己只依赖 vcruntime140。
    # 源目录里的 vcruntime140_1.dll 是 x64 映像（PE 0x8664），没有程序导入它，拷进包会让人以为板上缺 ARM64 的运行库。
    foreach ($n in @('msvcp140.dll', 'vcruntime140.dll')) {
      $src = Join-Path $crtSrc $n
      if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src -Destination $pkgDir; $crtCount++ }
    }
  }
  if ($crtCount -eq 0) { Write-Step 'warn: ARM64 VC runtime not found under VC\Redist\MSVC, package lacks it' }

  # 版本与配置：以后查"这个包是用哪份源码、哪些开关编的"
  $tag = 'unknown'; $commit = 'unknown'
  $git = Get-Command git.exe -ErrorAction SilentlyContinue
  if ($git) {
    $tag = (& git.exe -C $CtsRoot describe --tags 2>$null | Select-Object -First 1)
    $commit = (& git.exe -C $CtsRoot rev-parse HEAD 2>$null | Select-Object -First 1)
  }
  # cl 不带参数时先打用法、后打版本行，取带版本号的那一行
  $clVer = @(& $tools['cl.exe'] 2>&1 | ForEach-Object { "$_".Trim() } |
    Where-Object { $_ -match '\d+\.\d+\.\d+' } | Select-Object -First 1)
  $clVer = if ($clVer.Count -gt 0) { $clVer[0] } else { 'unknown' }
  $listTotal = ($listCounts | Measure-Object -Property Cases -Sum).Sum
  $info = @(
    "包名      ：$PkgName",
    "构建时间  ：$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')",
    "源码目录  ：$CtsRoot",
    "源码标签  ：$tag",
    "提交      ：$commit",
    "目标      ：glcts.exe（KHR-GL 一致性测试），Windows ARM64（PE 0xAA64），Release",
    "编译器    ：$clVer",
    "主机      ：x64 → ARM64（vcvarsall x64_arm64）",
    "CMake     ：$cmakeVer",
    "Ninja     ：$ninjaVer",
    "Python    ：$pyVer（电脑上的版本，用来生成 qpReleaseInfo.inl）",
    "构建目录  ：$BuildDir",
    "编译用时  ：$buildSec 秒，$jobs 个并行作业",
    "",
    "构建选项：",
    "  CMAKE_BUILD_TYPE=Release",
    "  DE_CPU=DE_CPU_X86_64（故意的，见下）",
    "  DE_ENDIANNESS=DE_LITTLE_ENDIAN",
    "  SELECTED_BUILD_TARGETS=glcts",
    "",
    "为什么 exe 是 ARM64 而 DE_CPU 写 DE_CPU_X86_64：",
    "  framework/opengl/wrapper/glwTypes.inl 只在 WIN32+X86_64 上把 GLintptr、GLsizeiptr 定成 64 位。",
    "  报 ARM_64 时它们退回 32 位 long，glwDefs.cpp 的静态断言编不过。",
    "  完整的影响表见 docs/testing/conformance/cts/README.md""为什么 CPU 标识写 X86_64""。",
    "  板上 dEQP-VK.info.build 会把 CPU 打印成 DE_CPU: DE_CPU_X86_64，与实际不符。",
    "",
    "没编的部分：",
    "  deqp-vk、deqp-egl、deqp-gles2/deqp-gles3/deqp-gles31、deqp-vksc（不在本包的测试范围）",
    "  GTF（kc-cts）用例：源码在 Khronos 会员仓库，本工作区没有",
    "",
    "导入的 DLL：",
    ("  " + ($deps -join ', ')),
    "",
    "用例清单（mustpass\，每份一行一个用例）："
  )
  $info += @($listCounts | ForEach-Object { '  {0}  {1} 条' -f $_.Name, $_.Cases })
  $info += @(
    ("  合计 {0} 份，{1} 条" -f $listCounts.Count, $listTotal),
    "  mustpass.xml：各清单的配置与命令行（运行器从这里取 -Config 对应的 commandLine）",
    "  没有 *-gtf-main.txt：GTF 用例没有源码",
    "",
    "拷在 exe 旁边的运行库：$crtCount 个（ARM64 的 msvcp140.dll 与 vcruntime140.dll，应用本地部署，板上不必装 VC 运行库）"
  )
  [IO.File]::WriteAllText((Join-Path $pkgDir 'build-info.txt'), ($info -join "`r`n") + "`r`n", $utf8)
  $pkgFiles = @(Get-ChildItem -LiteralPath $pkgDir -File | Sort-Object Name)
  $sums = @($pkgFiles | Where-Object { $_.Name -ne 'SHA256SUMS' } | ForEach-Object {
      '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $_.Name
    })
  [IO.File]::WriteAllText((Join-Path $pkgDir 'SHA256SUMS'), ($sums -join "`n") + "`n", $utf8)
  $pkgFiles = @(Get-ChildItem -LiteralPath $pkgDir -File | Sort-Object Name)
}

# ---- 6. 结论 -------------------------------------------------------------------------------------------------------------
Write-Step ("build: ok in {0} s" -f $buildSec)
if (-not $NoPackage) {
  $pkgSize = (Get-ChildItem -LiteralPath $pkgDir -Recurse -File | Measure-Object -Property Length -Sum).Sum
  $listTotal = ($listCounts | Measure-Object -Property Cases -Sum).Sum
  Write-Step ("mustpass: {0} lists, {1} cases" -f $listCounts.Count, $listTotal)
  Write-Step ("pkg: files {0}, {1:N1} MB" -f $pkgFiles.Count, ($pkgSize / 1MB))
  Write-Step ("pkg: $pkgDir")
}
Write-Step 'BUILD-GLCTS: OK'
exit 0
