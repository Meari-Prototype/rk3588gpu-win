# mesa/package-opencl.ps1：把 OpenCL 的三架构产物与三个测试探针收成一个包：mesa\out\<时间>-clpkg\。
#   垫片由 umdfwd\build-umdfwd.ps1 -Kind cl 编出（它核两个视图），本脚本只收件并复核包里的每一件。
#   包里不放 Khronos ICD 加载器：用 Windows 自带的 System32 与 SysWOW64 那两份。不碰板子、不下载、不安装。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：CMP-BLD-PROF
<#
.SYNOPSIS
  把 ARM64、x64-panfrost、x86 三份 RusticlOpenCL.dll 与三个架构的 clprobe 收成一个包。
.DESCRIPTION
  为什么：驱动包的 wddm\ 要放四件（ARM64X 垫片加三份实体），opencl\ 要放三个探针，收件清单见
  docs/compute/opencl-reg/package/README.md；四件的命名与谁装谁见 multi-arch/README.md。
  步骤：
    1. 核收件：三份实体、三个探针、垫片构建脚本都在。缺一件就停。三份实体旁的 source.txt 必须在，
       arch 一行与收件位置一致（arm64、x64、x86），gallium 一行为 panfrost，不符就停；dirty 不为 0 只警告。
    2. 编垫片：build-umdfwd.ps1 -Kind cl 把 RusticlOpenCL.dll、RusticlOpenCL_arm64.dll、
       RusticlOpenCL_x64.dll 直接写进包目录。它核两个视图的机器类型、导出名与实体逐条相同、没有转发、
       导入只有 kernel32，并在电脑上演练 x64 一侧的装载与"实体挪走"的负例。
    3. 收件：x86 实体改名 RusticlOpenCL_x86.dll；三个探针改名 clprobe-<架构>.exe。
    4. 复核包里的每一件（dumpbin /headers /exports /dependents）：机器类型对；垫片与三份实体的导出都是
       那 3 个名字、逐条相同；依赖只有系统 DLL 与 api-ms-win-*。包里不得出现 OpenCL.dll。
    5. 写 build-info.txt（三份 source.txt 原文、mesa 提交、每件大小与 SHA256、总数）与 SHA256SUMS
       （"<小写哈希>  <文件名>"，覆盖包里除它自己以外的全部文件，与 mesa\package.ps1 相同）。
    6. 全部核对通过后，把 <包名>.partial 改名成 <包名>-clpkg。
  三份实体的 source.txt 提交不同只警告：包里的三件应出自同一个 mesa 提交。
  不改源码、不改 build\。先写 .partial 的理由：tools\build.ps1 -OpenClPkg 取最新的 *-clpkg，
  核对失败留下的半成品会被当成最新的包。同名的包或 .partial 已存在时停下，删目录由调用者决定。
.PARAMETER Arm64Dll
  ARM64 实体。缺省取 mesa\out 下 <时间>-opencl\arm64\RusticlOpenCL.dll 里时间戳最新的一个。
.PARAMETER X64Dll
  x64-panfrost 实体。缺省取 <时间>-opencl\x64-panfrost\ 下最新的一个。带 llvmpipe 的 x64 档按 source.txt 的
  gallium 一行拦下，收不进来。
.PARAMETER X86Dll
  x86 实体。缺省取 <时间>-opencl\x86\ 下最新的一个。
.PARAMETER TestsDir
  三个探针的父目录，要 <arm64|x64|x86>\clprobe.exe。缺省 mesa\tests\out。
.PARAMETER OutRoot
  包的父目录，缺省 mesa\out。
.PARAMETER Stamp
  包目录名的时间部分，包目录名为 <Stamp>-clpkg。缺省用当前时间 yyyyMMdd-HHmmss。
.PARAMETER WorkDir
  编垫片的工作目录，缺省 out\umdfwd\<包名>（.gitignore 的 /out/）。
.EXAMPLE
  pwsh -NoProfile -File mesa\package-opencl.ps1
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string] $Arm64Dll = '',
  [string] $X64Dll = '',
  [string] $X86Dll = '',
  [string] $TestsDir = '',
  [string] $OutRoot = '',
  [string] $Stamp = '',
  [string] $WorkDir = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$Utf8 = [Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = $Utf8
$OutputEncoding = $Utf8

$MesaRoot = $PSScriptRoot
$RepoRoot = Split-Path $MesaRoot -Parent

function Fail([string] $Msg) { Write-Host "package-opencl.ps1: $Msg" -ForegroundColor Red; exit 1 }
function Sha([string] $Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLower() }
function First([string[]] $Lines) { if ($Lines) { ($Lines | Where-Object { $_.Trim() } | Select-Object -First 1).Trim() } else { '?' } }
function Resolve-InputPath([string] $Path, [string] $Default) {
  if ($Path -eq '') { return $Default }
  # 同时接受相对路径和 Windows 绝对路径；相对路径按调用目录解析。
  return [IO.Path]::GetFullPath($Path, (Get-Location).Path)
}

$OutRoot = Resolve-InputPath $OutRoot (Join-Path $MesaRoot 'out')
$TestsDir = Resolve-InputPath $TestsDir (Join-Path $MesaRoot 'tests\out')

# 缺省取 mesa\out 下时间戳最新的一档，目录名以 -opencl 结尾；档名里带时间，按全路径排序即按时间排序。
# 找产物只看 mesa\out，与 -OutRoot（包放哪）无关。
$BuildOut = Join-Path $MesaRoot 'out'
function Get-LatestEntity([string] $Path, [string] $Arch) {
  if ($Path -ne '') { return [IO.Path]::GetFullPath($Path, (Get-Location).Path) }
  $hit = @(Get-ChildItem -Path (Join-Path $BuildOut "*-opencl\$Arch\RusticlOpenCL.dll") -File -ErrorAction SilentlyContinue |
    Sort-Object FullName)
  if (-not $hit.Count) { Fail "no $Arch entity under $BuildOut (build it with mesa\build-opencl.ps1 first)" }
  return $hit[-1].FullName
}
$Arm64Dll = Get-LatestEntity $Arm64Dll 'arm64'
$X64Dll = Get-LatestEntity $X64Dll 'x64-panfrost'
$X86Dll = Get-LatestEntity $X86Dll 'x86'
$ForwarderBuilder = Join-Path $RepoRoot 'umdfwd\build-umdfwd.ps1'

# 收件清单：包内文件名 -> 源文件。垫片与 *_arm64、*_x64 两份实体由 build-umdfwd.ps1 直接写进包目录。
$Sources = [ordered]@{
  'RusticlOpenCL_arm64.dll' = $Arm64Dll
  'RusticlOpenCL_x64.dll'   = $X64Dll
  'RusticlOpenCL_x86.dll'   = $X86Dll
  'clprobe-arm64.exe'       = (Join-Path $TestsDir 'arm64\clprobe.exe')
  'clprobe-x64.exe'         = (Join-Path $TestsDir 'x64\clprobe.exe')
  'clprobe-x86.exe'         = (Join-Path $TestsDir 'x86\clprobe.exe')
}
$required = @($ForwarderBuilder) + @($Sources.Values)
foreach ($f in $required) { if (-not (Test-Path -LiteralPath $f)) { Fail "missing $f" } }

# 三份实体旁的 source.txt（mesa\build-opencl.ps1 写）记源码提交、未提交改动数、架构与 gallium 驱动。
# 架构与 gallium 两行不符就停：x64 实体必须出自 panfrost 档（-Gallium panfrost）。带 llvmpipe 的 x64 档
# 机器类型同为 8664，下面第 4 步按机器类型拦不住；它没有 WDDM 后端，在开发板上一台设备也报不出来。
# 导出个数不能代替这一核对：llvmpipe 档多出的两个 LLVM JIT 导出随 LLVM 版本而定。
# 没有 source.txt 或缺这两行时同样停下，因为无法确认实体出自哪一档。
# dirty 不为 0 只警告：实体含未提交的改动，source.txt 的 head 不能完全说明它的源码。
# 三份应出自同一个 mesa 提交，不同只警告。
$EntityArch = @('arm64', 'x64', 'x86')
$EntityPath = @{ arm64 = $Arm64Dll; x64 = $X64Dll; x86 = $X86Dll }
$SourceText = [ordered]@{}
$SourceHead = [ordered]@{}
function Get-SourceField([string] $Text, [string] $Key) {
  $v = @($Text -split "`n" | Where-Object { $_ -match "^$Key\s+" } | ForEach-Object { ($_ -replace "^$Key\s+", '').Trim() })
  if ($v.Count) { return $v[0] } else { return $null }
}
foreach ($arch in $EntityArch) {
  $st = Join-Path (Split-Path -Parent $EntityPath[$arch]) 'source.txt'
  if (-not (Test-Path -LiteralPath $st)) { Fail "no source.txt beside the $arch entity: $st (build it with mesa\build-opencl.ps1)" }
  $txt = (Get-Content -LiteralPath $st -Raw) -replace "`r`n", "`n"
  $SourceText[$arch] = $txt.TrimEnd("`n")
  $srcArch = Get-SourceField $SourceText[$arch] 'arch'
  if ($srcArch -ne $arch) { Fail "$st`: arch line is '$srcArch', expected '$arch' (entity $($EntityPath[$arch]))" }
  $srcGallium = Get-SourceField $SourceText[$arch] 'gallium'
  if ($srcGallium -ne 'panfrost') {
    Fail "$st`: gallium line is '$srcGallium', expected 'panfrost' (entity $($EntityPath[$arch]); the x64 entity must come from mesa\build-opencl.ps1 -Arch x64 -Gallium panfrost)"
  }
  # dirty 一行的写法是 "dirty    <n> tracked file(s) modified"，取开头的数。
  $srcDirty = Get-SourceField $SourceText[$arch] 'dirty'
  if ($srcDirty -notmatch '^0\b') { Write-Host "WARNING: the $arch entity was built with uncommitted changes (dirty '$srcDirty'): $st" }
  $head = Get-SourceField $SourceText[$arch] 'head'
  $SourceHead[$arch] = if ($head) { $head } else { 'unknown (no head line)' }
}
$knownHeads = @($SourceHead.Values | Where-Object { $_ -notlike 'unknown*' } | Sort-Object -Unique)
$MesaCommit = if ($knownHeads.Count) { $knownHeads -join ' / ' } else { 'unknown' }
if ($knownHeads.Count -gt 1) {
  $detail = @($EntityArch | ForEach-Object { "$_ $($SourceHead[$_])" }) -join '; '
  Write-Host "WARNING: the three entities come from different mesa commits: $detail"
}

# ---- 环境：vcvarsall x64_arm64（dumpbin 读三个架构的映像） ----------------------------------------------------------
. (Join-Path $RepoRoot 'tools\env-dedup.ps1')
Merge-DuplicateEnvironment
$VcVars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path -LiteralPath $VcVars)) { Fail "tool not found: $VcVars" }
$envLines = & cmd.exe /d /c "`"$VcVars`" x64_arm64 >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Fail "vcvarsall x64_arm64 failed (exit $LASTEXITCODE): $VcVars" }
foreach ($line in $envLines) { if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] } }

# ---- 1. 建包目录：先写 <包名>.partial ----------------------------------------------------------------------------------
# 核对在写包的中间进行，垫片构建或机器类型核对失败时半成品不能留在 OutRoot 下：tools\build.ps1 -OpenClPkg
# 取最新的 *-clpkg，会把失败运行当成最新的包。全部核对通过后再改名成 <包名>-clpkg。
$now = Get-Date
$PackageName = '{0}-clpkg' -f $(if ($Stamp) { $Stamp } else { $now.ToString('yyyyMMdd-HHmmss') })
$PackageDir = Join-Path $OutRoot $PackageName
if (Test-Path -LiteralPath $PackageDir) { Fail "package already exists: $PackageDir (give another -Stamp or -OutRoot, or remove it first)" }
# 上一次半路停下留下的 <包名>.partial 不重用：里面的旧件会混进这一次的包。
if (Test-Path -LiteralPath "$PackageDir.partial") { Fail "half-finished package already exists: $PackageDir.partial (remove it, or give another -Stamp or -OutRoot)" }
$out = "$PackageDir.partial"
New-Item -ItemType Directory -Force $out | Out-Null
Write-Host "== package $out (partial; renamed to $PackageDir after all checks pass)"

# ---- 2. 垫片（build-umdfwd.ps1 -Kind cl 写三件进包目录） -------------------------------------------------------------
$WorkDir = Resolve-InputPath $WorkDir (Join-Path $RepoRoot ("out\umdfwd\{0}" -f $PackageName))
$fwdArgs = @('-Arm64Dll', $Arm64Dll, '-X64Dll', $X64Dll, '-OutputName', 'RusticlOpenCL.dll',
  '-Arm64Target', 'RusticlOpenCL_arm64.dll', '-X64Target', 'RusticlOpenCL_x64.dll',
  '-ShimSource', 'clshim.c', '-Kind', 'cl', '-OutDir', $out, '-WorkDir', $WorkDir)
Write-Host '== shim RusticlOpenCL.dll (clshim.c, kind cl)'
$lines = @(& pwsh -NoProfile -File $ForwarderBuilder @fwdArgs 2>&1 | ForEach-Object { "$_" })
$code = $LASTEXITCODE
$lines | Where-Object { $_ -match '^UMDFWD |WARNING|dumpbin /|peview |FileVersion|^SHIMCHECK-|^  RESULT' } |
  ForEach-Object { Write-Host "  $_" }
if ($code -ne 0) { Fail "failed to build the shim RusticlOpenCL.dll (exit $code); see $WorkDir\build-umdfwd.txt" }
$ForwarderLines = @($lines | Where-Object { $_ -match '^UMDFWD ' })

# ---- 3. 收件：x86 实体与三个探针 -----------------------------------------------------------------------------------
Copy-Item -LiteralPath $X86Dll -Destination (Join-Path $out 'RusticlOpenCL_x86.dll') -Force
foreach ($name in @('clprobe-arm64.exe', 'clprobe-x64.exe', 'clprobe-x86.exe')) {
  Copy-Item -LiteralPath $Sources[$name] -Destination (Join-Path $out $name) -Force
}

# ---- 4. 复核包里的每一件 -------------------------------------------------------------------------------------------
$WantExports = @('clGetExtensionFunctionAddress', 'clGetPlatformInfo', 'clIcdGetPlatformIDsKHR')
# 系统 DLL 白名单与 mesa\tests\build-tests.ps1 相同：Rust 的 std 静态链接后另带 bcryptprimitives、userenv、oleaut32。
$SystemDlls = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'cfgmgr32.dll', 'ucrtbase.dll', 'ntdll.dll',
  'ws2_32.dll', 'ole32.dll', 'oleaut32.dll', 'shell32.dll', 'bcrypt.dll', 'bcryptprimitives.dll', 'userenv.dll',
  'setupapi.dll', 'version.dll', 'dxgi.dll', 'd3d12.dll')
# 包内文件名 -> dumpbin /headers 的第一条 machine 行要匹配的式样。
$WantMachine = [ordered]@{
  'RusticlOpenCL.dll'       = '\(ARM64X\)'
  'RusticlOpenCL_arm64.dll' = '^AA64 machine \(ARM64\)$'
  'RusticlOpenCL_x64.dll'   = '^8664 machine \(x64\)$'
  'RusticlOpenCL_x86.dll'   = '^14C machine \(x86\)$'
  'clprobe-arm64.exe'       = '^AA64 machine \(ARM64\)$'
  'clprobe-x64.exe'         = '^8664 machine \(x64\)$'
  'clprobe-x86.exe'         = '^14C machine \(x86\)$'
}
$MachineOf = @{}
$DepsOf = @{}
$ExportsOf = [ordered]@{}
Write-Host '== dumpbin (machine / exports / dependents)'
foreach ($name in $WantMachine.Keys) {
  $path = Join-Path $out $name
  if (-not (Test-Path -LiteralPath $path)) { Fail "missing $path in the package" }
  # dumpbin 的报错写在 stderr 上，连它一起收，失败时才有第一行可报。
  $hdr = @(& dumpbin /nologo /headers $path 2>&1 | ForEach-Object { "$_" })
  if ($LASTEXITCODE -ne 0) { Fail "dumpbin /headers failed: $name (exit $LASTEXITCODE): $(First $hdr)" }
  $mline = First @($hdr | Where-Object { $_ -match '^\s+\w+ machine \(' })
  if ($mline -notmatch $WantMachine[$name]) { Fail "$name machine line '$mline' does not match $($WantMachine[$name])" }
  $MachineOf[$name] = $mline
  $dep = @(& dumpbin /nologo /dependents $path 2>&1 | ForEach-Object { "$_" })
  if ($LASTEXITCODE -ne 0) { Fail "dumpbin /dependents failed: $name (exit $LASTEXITCODE): $(First $dep)" }
  # 同名依赖在文件里出现两次（导入目录与延迟导入各一遍），去重后判。
  $deps = @($dep | ForEach-Object { if ($_ -match '^\s{4}(\S+\.dll)\s*$') { $Matches[1] } } | Sort-Object -Unique)
  if (-not $deps) {
    $sample = @($dep | Where-Object { $_.Trim() } | Select-Object -First 3 | ForEach-Object { $_.Trim() }) -join ' | '
    Fail "no dependencies read from $name; dumpbin lines: $sample"
  }
  $bad = @($deps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $SystemDlls -notcontains $_.ToLower() })
  if ($bad) { Fail "$name depends on non-system DLLs: $($bad -join ', ')" }
  $DepsOf[$name] = $deps -join ', '
  if ($name -like '*.dll') {
    $exp = @(& dumpbin /nologo /exports $path 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Fail "dumpbin /exports failed: $name (exit $LASTEXITCODE): $(First $exp)" }
    # dumpbin 先写不带修饰的名字，再写 "= _clGetPlatformInfo" 这类内部符号名；取前一个。
    $names = @($exp | ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)') { $Matches[1] } })
    if (-not $names.Count) { Fail "no exports read from $name" }
    if (Compare-Object @($names | Sort-Object) @($WantExports | Sort-Object)) { Fail "$name exports are invalid: $($names -join ', ')" }
    $ExportsOf[$name] = $names -join ', '
  }
  Write-Host "  $name`: $mline; dependents $($deps.Count); exports $(if ($ExportsOf.Contains($name)) { $ExportsOf[$name] } else { 'n/a' })"
}
# 三份实体与垫片的导出逐条相同（名字与顺序都同），垫片才装得上对应视图的实体。
$refExports = $ExportsOf['RusticlOpenCL_arm64.dll']
foreach ($name in $ExportsOf.Keys) {
  if ($ExportsOf[$name] -ne $refExports) { Fail "$name exports differ from RusticlOpenCL_arm64.dll: $($ExportsOf[$name]) vs $refExports" }
}
# 加载器不随包：包里出现 OpenCL.dll 就是要覆盖系统组件。
if (Test-Path -LiteralPath (Join-Path $out 'OpenCL.dll')) { Fail "the package must not carry a loader: $(Join-Path $out 'OpenCL.dll')" }

# ---- 5. build-info.txt 与 SHA256SUMS ------------------------------------------------------------------------------
$files = @(Get-ChildItem -LiteralPath $out -File | Sort-Object Name)
$total = ($files | Measure-Object -Property Length -Sum).Sum
$info = [Collections.Generic.List[string]]::new()
$info.Add('gpu-win OpenCL package: RusticlOpenCL.dll (ARM64X shim) + 3 entities + 3 clprobe; no ICD loader (the system one is used)')
$info.Add("built (local)   $($now.ToString('yyyy-MM-dd HH:mm:ss zzz'))")
$info.Add("built (utc)     $($now.ToUniversalTime().ToString('yyyy-MM-dd HH:mm:ss'))")
$info.Add('')
$info.Add('[source]')
$info.Add("mesa commit     $MesaCommit")
foreach ($arch in $EntityArch) { $info.Add("entity $arch`t$($EntityPath[$arch])") }
$info.Add("tests dir       $TestsDir")
$info.Add('')
foreach ($arch in $EntityArch) {
  $info.Add("[source.txt $arch]")
  foreach ($l in ($SourceText[$arch] -split "`n")) { $info.Add("  $l") }
  $info.Add('')
}
$info.Add('[files] size and sha256 (same as SHA256SUMS)')
foreach ($f in $files) { $info.Add(('  {0}  {1,12}  {2}' -f (Sha $f.FullName), $f.Length, $f.Name)) }
$info.Add("total           $total bytes")
$info.Add('')
$info.Add('[dumpbin]')
foreach ($name in $WantMachine.Keys) {
  $info.Add($name)
  $info.Add("  machine     $($MachineOf[$name])")
  if ($ExportsOf.Contains($name)) { $info.Add("  exports     $($ExportsOf[$name])") }
  $info.Add("  dependents  $($DepsOf[$name])")
}
if ($ForwarderLines.Count) {
  $info.Add('')
  $info.Add('[shim (build-umdfwd.ps1 -Kind cl)]')
  foreach ($l in $ForwarderLines) { $info.Add("  $l") }
}
[IO.File]::WriteAllLines((Join-Path $out 'build-info.txt'), [string[]]$info, $Utf8)

$sums = @(Get-ChildItem -LiteralPath $out -File | Where-Object Name -ne 'SHA256SUMS' | Sort-Object Name |
  ForEach-Object { '{0}  {1}' -f (Sha $_.FullName), $_.Name })
[IO.File]::WriteAllLines((Join-Path $out 'SHA256SUMS'), [string[]]$sums, $Utf8)

Write-Host '== package'
$sums | ForEach-Object { Write-Host "  $_" }
Write-Host ("package-opencl: $($sums.Count) files, $total bytes ({0:N1} MiB)" -f ($total / 1MB))

# ---- 6. 全部核对通过，半成品改名成正式的包目录 ------------------------------------------------------------------------
Move-Item -LiteralPath $out -Destination $PackageDir
$out = $PackageDir
Write-Host "output: $out"
exit 0
