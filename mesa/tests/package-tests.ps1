# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  出第 1 段的板上测试包 mesa\out\<时间>-tests\：26 个 ARM64 单元测试 exe + vkmini/vkcompute/vkgfx/vkgeom/vkray（ARM64）+ 清单 + 板上脚本。
  -WithX64X86 另把 vkmini/vkgfx/wgltri 的 x64 与 x86 版放进 probe-x64\ 与 probe-x86\。

.DESCRIPTION
  前提：pwsh -File mesa\build.ps1 -Arch arm64（单元测试 exe 在 build\arm64）；pwsh -File mesa\tests\build-tests.ps1 -Arch arm64。
  -WithX64X86 还要求先运行 build-tests.ps1 的 x64 与 x86 两档。
  1. 重新生成 mesa\tests\mesa-unit-tests.json（tests\tools\gen-unit-tests.py，读 build\arm64\meson-info\intro-tests.json），
     必须恰好 26 个 exe。
  2. dumpbin 核对每个要进包的 exe：ARM64 必须 AA64，x64 必须 8664，x86 必须 14C；/dependents 只能是系统 DLL
     （与 mesa\package.ps1 同一白名单 + api-ms-win-*）。任何一个不对就不出包。
  3. 出包：unit\<与 build\arm64 相同的相对路径>（只拷 exe，不拷 PDB：26 个 PDB 共约 212 MB，留在 build\arm64 供符号化）、
     vkmini.exe/.pdb、vkcompute.exe/.pdb、vkgfx.exe/.pdb、vkgeom.exe/.pdb、vkray.exe/.pdb、mesa-unit-tests.json、run-mesa-tests.ps1、
     README.txt（取自 tests\README-board.txt）、build-info.txt；-WithX64X86 另含 probe-x64\ 与 probe-x86\ 下
     vkmini/vkgfx/wgltri 的 exe 和 PDB，ARM64 程序仍放原位置；（run-vulkan-board.ps1 已退役，不再随包，
     板上 Vulkan 验收 = run-stage2-t4b.ps1 的 Vulkan 轮）
     最后 SHA256SUMS（"<小写哈希>  <相对路径，正斜杠>"，不含它自己）。
  -Stamp <目录名>：用指定目录名（缺省 <yyyyMMdd-HHmmss>-tests）；目录已存在就停下（不覆盖、不删）。
  -WithX64X86：加入 x64 与 x86 的三个图形测试程序；缺省保持纯 ARM64 包布局。

.EXAMPLE
  pwsh -File mesa\tests\package-tests.ps1 -WithX64X86
#>
# 文档：TST-BRD-PROBE
param(
  [string] $Stamp = '',
  [switch] $WithX64X86
)

$ErrorActionPreference = 'Stop'
$TestsRoot = $PSScriptRoot
$MesaRoot  = Split-Path $TestsRoot -Parent
$RepoRoot  = Split-Path $MesaRoot -Parent
$BuildDir  = Join-Path $MesaRoot 'build\arm64'
$ProgDir   = Join-Path $TestsRoot 'out\arm64'
$ListPath  = Join-Path $TestsRoot 'mesa-unit-tests.json'
$VsRoot    = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars    = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$SystemDlls = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'cfgmgr32.dll', 'ucrtbase.dll', 'ntdll.dll',
  'ws2_32.dll', 'ole32.dll', 'shell32.dll', 'bcrypt.dll', 'setupapi.dll', 'version.dll', 'dxgi.dll', 'd3d12.dll', 'opengl32.dll')
$BoardScripts = @((Join-Path $RepoRoot 'tools\run-mesa-tests.ps1'))   # run-vulkan-board.ps1 已退役，只剩 run-mesa-tests.ps1
$Readme = Join-Path $TestsRoot 'README-board.txt'

function Fail([string] $Msg) { Write-Host "package-tests.ps1: $Msg" -ForegroundColor Red; exit 1 }
function Sha([string] $Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLower() }

$Required = @($VcVars, (Join-Path $BuildDir 'meson-info\intro-tests.json'), (Join-Path $ProgDir 'vkmini.exe'),
  (Join-Path $ProgDir 'vkcompute.exe'), (Join-Path $ProgDir 'vkgfx.exe'), (Join-Path $ProgDir 'vkgeom.exe'),
  (Join-Path $ProgDir 'vkray.exe'), $Readme)
$EmuNames = @('vkmini', 'vkgfx', 'wgltri')
if ($WithX64X86) {
  foreach ($arch in @('x64', 'x86')) {
    $archDir = Join-Path $TestsRoot "out\$arch"
    $Required += (Join-Path $archDir 'build-info.txt')
    foreach ($n in $EmuNames) {
      $Required += (Join-Path $archDir "$n.exe")
      $Required += (Join-Path $archDir "$n.pdb")
    }
  }
}
foreach ($f in $Required + $BoardScripts) {
  if (-not (Test-Path -LiteralPath $f)) { Fail "缺 $f" }
}

# ---- 1. 清单 ----
Write-Host '== 1. mesa-unit-tests.json'
& python (Join-Path $TestsRoot 'tools\gen-unit-tests.py') $BuildDir $ListPath
if ($LASTEXITCODE -ne 0) { Fail 'gen-unit-tests.py 失败' }
$list = Get-Content -LiteralPath $ListPath -Raw | ConvertFrom-Json
$unitRel = @($list.tests | ForEach-Object { $_.exe } | Sort-Object -Unique)
if ($unitRel.Count -ne 26) { Fail "清单里有 $($unitRel.Count) 个不同的 exe，应为 26" }

# ---- 2. dumpbin ----
Write-Host '== 2. dumpbin（machine、dependents）'
. (Join-Path $PSScriptRoot '..\..\tools\env-dedup.ps1')
Merge-DuplicateEnvironment
$envLines = & cmd.exe /d /c "`"$VcVars`" x64_arm64 >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Fail 'vcvarsall x64_arm64 失败' }
foreach ($line in $envLines) { if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] } }
$items = [System.Collections.Generic.List[object]]::new()
foreach ($rel in $unitRel) {
  $items.Add(@{ Src = Join-Path $BuildDir ($rel -replace '/', '\'); Dst = "unit/$rel"; Arch = 'arm64'; Want = 'AA64 machine (ARM64)' })
}
foreach ($n in @('vkmini', 'vkcompute', 'vkgfx', 'vkgeom', 'vkray')) {
  $items.Add(@{ Src = Join-Path $ProgDir "$n.exe"; Dst = "$n.exe"; Arch = 'arm64'; Want = 'AA64 machine (ARM64)' })
}
if ($WithX64X86) {
  foreach ($arch in @('x64', 'x86')) {
    $archDir = Join-Path $TestsRoot "out\$arch"
    $want = if ($arch -eq 'x64') { '8664 machine (x64)' } else { '14C machine (x86)' }
    foreach ($n in $EmuNames) {
      $items.Add(@{ Src = Join-Path $archDir "$n.exe"; Dst = "probe-$arch/$n.exe"; Arch = $arch; Want = $want })
    }
  }
}
$depSummary = [System.Collections.Generic.List[string]]::new()
foreach ($it in $items) {
  $hdr = & dumpbin /nologo /headers $it.Src
  if ($LASTEXITCODE -ne 0) { Fail "dumpbin /headers $($it.Src) 失败" }
  $mline = ($hdr | Where-Object { $_ -match 'machine \(' } | Select-Object -First 1).Trim()
  if ($mline -ne $it.Want) { Fail "$($it.Src): machine '$mline'; expected '$($it.Want)'" }
  $dep = & dumpbin /nologo /dependents $it.Src
  if ($LASTEXITCODE -ne 0) { Fail "dumpbin /dependents $($it.Src) 失败" }
  $deps = @($dep | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '\.dll$' })
  $bad = @($deps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $SystemDlls -notcontains $_.ToLower() })
  if ($bad) { Fail "$($it.Src) 依赖非系统 DLL：$($bad -join ', ')" }
  $machine = ($mline -split ' ')[0]
  $depSummary.Add(("{0,-58} {1,-5} {2}" -f $it.Dst, $machine, ($deps -join ' ')))
}
$archSummary = @($items | Group-Object Arch | ForEach-Object { "$($_.Name):$($_.Count)" })
Write-Host "DUMPBIN PASS executables=$($items.Count) architectures=$($archSummary -join ',') dependencies=system-only"

# ---- 3. 出包 ----
if (-not $Stamp) { $Stamp = (Get-Date -Format 'yyyyMMdd-HHmmss') + '-tests' }
$Out = Join-Path $MesaRoot "out\$Stamp"
if (Test-Path -LiteralPath $Out) { Fail "$Out 已存在（不覆盖）" }
Write-Host "== 3. 出包 $Out"
New-Item -ItemType Directory -Force $Out | Out-Null
foreach ($it in $items) {
  $dst = Join-Path $Out ($it.Dst -replace '/', '\')
  New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
  Copy-Item -LiteralPath $it.Src $dst
}
foreach ($n in @('vkmini', 'vkcompute', 'vkgfx', 'vkgeom', 'vkray')) { Copy-Item -LiteralPath (Join-Path $ProgDir "$n.pdb") (Join-Path $Out "$n.pdb") }
if ($WithX64X86) {
  foreach ($arch in @('x64', 'x86')) {
    $archDir = Join-Path $TestsRoot "out\$arch"
    foreach ($n in $EmuNames) {
      Copy-Item -LiteralPath (Join-Path $archDir "$n.pdb") (Join-Path $Out "probe-$arch\$n.pdb")
    }
  }
}
Copy-Item -LiteralPath $ListPath (Join-Path $Out 'mesa-unit-tests.json')
foreach ($s in $BoardScripts) { Copy-Item -LiteralPath $s (Join-Path $Out (Split-Path $s -Leaf)) }
if ($WithX64X86) {
  $readmeLines = [System.Collections.Generic.List[string]]::new()
  foreach ($l in (Get-Content -LiteralPath $Readme)) { $readmeLines.Add($l) }
  $readmeLines.Add('')
  $readmeLines.Add('补充：probe-x64\ 与 probe-x86\ 各含 vkmini、vkgfx、wgltri 的 x64 与 x86 版。')
  $readmeLines.Add('上文“包里的 exe 都是 ARM64”只指 unit\ 与根目录的原有内容；新增目录只依赖系统 DLL。')
  [IO.File]::WriteAllLines((Join-Path $Out 'README.txt'), $readmeLines, [Text.UTF8Encoding]::new($false))
} else {
  Copy-Item -LiteralPath $Readme (Join-Path $Out 'README.txt')
}

$info = [System.Collections.Generic.List[string]]::new()
$info.Add("gpu-win 第 1 段测试包 $Stamp（mesa\tests\package-tests.ps1，$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')）")
$info.Add('')
$info.Add('[来源]')
$info.Add("unit/            mesa\build\arm64（Mesa 26.0.8 + gpu-win 补丁，build.ps1 -Arch arm64；$(Split-Path (Get-Item (Join-Path $BuildDir 'build.ninja')).FullName -Parent)）")
$info.Add("vkmini/vkcompute/vkgfx/vkgeom/vkray mesa\tests\out\arm64（build-tests.ps1 -Arch arm64），build-info 如下")
foreach ($l in (Get-Content -LiteralPath (Join-Path $ProgDir 'build-info.txt'))) { $info.Add("  $l") }
if ($WithX64X86) {
  $info.Add("probe-x64/       mesa\tests\out\x64（build-tests.ps1 -Arch x64；vkmini/vkgfx/wgltri）")
  $info.Add("probe-x86/       mesa\tests\out\x86（build-tests.ps1 -Arch x86；vkmini/vkgfx/wgltri）")
}
# skipped 是可选键：mesa-unit-tests.json 没有这一项时按 0 条算（tools\env-dedup.ps1 打开 StrictMode 3.0 后，
# dot-source 它的本脚本也按 3.0 跑，直接取缺键会抛"在此对象上找不到属性"）
$skipped = if ($list.PSObject.Properties['skipped']) { @($list.skipped) } else { @() }
$info.Add("mesa-unit-tests.json  由 tests\tools\gen-unit-tests.py 从 build\arm64\meson-info\intro-tests.json 生成：$(@($list.tests).Count) 条测试、26 个 exe、跳过 $($skipped.Count) 条主机脚本（$(($skipped | ForEach-Object { $_.name }) -join '、')）")
foreach ($s in $BoardScripts) { $info.Add("$(Split-Path $s -Leaf)  tools\$(Split-Path $s -Leaf)  sha256 $(Sha $s)") }
try {
  $head = (& git -C (Join-Path $MesaRoot 'src\mesa-26.0.8') rev-parse --short HEAD 2>$null)
  $branch = (& git -C (Join-Path $MesaRoot 'src\mesa-26.0.8') rev-parse --abbrev-ref HEAD 2>$null)
  $info.Add("mesa 源码        src\mesa-26.0.8 $branch $head")
} catch { }
$info.Add('')
$info.Add('[dumpbin：machine 与 dependents]')
foreach ($l in $depSummary) { $info.Add($l) }
[IO.File]::WriteAllLines((Join-Path $Out 'build-info.txt'), $info, [Text.UTF8Encoding]::new($false))

# SHA256SUMS：除它自己之外的全部文件，相对路径用正斜杠，按路径排序
# 包进 @()：$Out 里只剩 SHA256SUMS 自己时管道返回 $null，StrictMode 3.0 下 $null.Count 会抛
$files = @(Get-ChildItem -LiteralPath $Out -Recurse -File | ForEach-Object {
  [pscustomobject]@{ Rel = [IO.Path]::GetRelativePath($Out, $_.FullName).Replace('\', '/'); Full = $_.FullName }
} | Where-Object Rel -ne 'SHA256SUMS' | Sort-Object Rel)
$sums = @($files | ForEach-Object { "$(Sha $_.Full)  $($_.Rel)" })
[IO.File]::WriteAllText((Join-Path $Out 'SHA256SUMS'), (($sums -join "`n") + "`n"), [Text.UTF8Encoding]::new($false))
$bytes = ($files | ForEach-Object { (Get-Item -LiteralPath $_.Full).Length } | Measure-Object -Sum).Sum
Write-Host "Package: $Out"
Write-Host "PACKAGE-TESTS PASS files=$($files.Count) bytes=$bytes sha256sums=written x64_x86=$($WithX64X86.IsPresent)"
exit 0
