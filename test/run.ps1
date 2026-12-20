# run.ps1：编译并运行主机自测 hosttest.exe（MSVC x64），把固件解析结果与 tools\fwparse.py 逐行、逐字段核对；全部通过退出码 0。
# 文档：TST-HOST-KMD
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（pwsh 7，电脑上，不碰开发板）：
#   pwsh -NoProfile -File test\run.ps1
# 产物（test\out\）：
#   build\hosttest.exe、build\cl.log      编译产物与编译输出（/W4 /WX /utf-8，0 警告才算过）
#   fwparse-py.txt                        python tools\fwparse.py firmware/mali_csffw.bin 的输出
#   hosttest-fwparse.txt                  hosttest 用驱动同一份 csffw.c 解析、按 fwparse.py 格式打印的输出
#   hosttest-pt.txt                       模拟物理地址上建的 AS0 四级页表的每个非零描述符
#   hosttest.txt                          hosttest 的全部标准输出（段表、页表逐页自检、接口常量自检）
#   compare.txt                           两份解析输出的逐行比对 + 每个 IFACE 段逐字段比对，最后一行是差异数
#   build\hosttest1.exe、build\cl1.log    uapi 组自测（H1 uapi 布局、H2 ureq.c）：uapi 布局与 Mesa 26.0.8
#                                         panthor_drm.h 逐项对照、驱动同一份 ureq.c 的信封/数组解析
#   hosttest1.txt                         hosttest1 的全部标准输出，最后一行 RESULT: PASS / FAIL (n)
#   core\                                 纯逻辑库自测（H3～H6）：直接调 test\run-core.ps1，
#                                         产物见该脚本（core\hosttest_core.txt）；控制台加一行 stage 1 core: ...
#   disp\                                 显示纯函数的主机自测：直接调 test\run-disp.ps1，
#                                         它编 driver\dispout_*.c，是新显示路径的检查；控制台加一行 stage 1 display: ...
# 按组运行：-Only 取 fw（hosttest 与 fwparse.py 的核对）、uapi（hosttest1）、core（run-core.ps1）、disp（run-disp.ps1），
# 逗号分隔可选几组，例如 -Only core,disp。不给时四组全跑，输出与只有全量模式时相同；给了时末尾的小计行只写选中的组，
# 判定只看选中的组。按改动的文件自动选组见 test\run-changed.ps1。
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Firmware = 'firmware/mali_csffw.bin',     # 相对 gpu-win 根目录；两边用同一个字符串，file= 行才一致
  [string]$Python = 'python',
  [string[]]$Only
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run.ps1'

# pwsh -File 把 -Only core,disp 当成一个字符串交给 [string[]]，这里按逗号拆开；组名写错时停下并列出可选的组。
$groups = @('fw', 'uapi', 'core', 'disp')
$sel = @(if ($Only) { $Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ } })
foreach ($g in $sel) { if ($groups -notcontains $g) { throw "unknown group '$g' for -Only; expected one or more of: $($groups -join ', ')" } }
if (-not $sel.Count) { $sel = $groups }
function Test-Group([string]$Name) { $sel -contains $Name }

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out'
$bin = Join-Path $out 'build'
New-Item -ItemType Directory -Force $out, $bin | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
function Save-Lines([string]$Path, [string[]]$Lines) { [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n"), $utf8) }

# ---- 1. 编译：先导入 vcvars64.bat 的环境，再直接调 cl.exe ---------------------------------------------------
$env:VSLANG = '1033'                                  # 编译器输出用英文，日志好检索
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
. (Join-Path $PSScriptRoot 'hostcl.ps1')   # Invoke-HostCl：按源文件缓存目标文件，只重编有改动的源文件
Merge-DuplicateEnvironment
# vcvars64.bat 的环境：父脚本已导入时沿用，否则先查 test\out\vcvars\ 下的缓存（tools\env-dedup.ps1 的 Import-VcVars64）。
$null = Import-VcVars64 -CacheDir (Join-Path $PSScriptRoot 'out\vcvars')
if (Test-Group 'fw') {
  $clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
    "/I$root\driver", "/Fe$bin\hosttest.exe", "/Fo$bin\", "/Fd$bin\hosttest.pdb",
    "$root\test\hosttest.c", "$root\driver\csffw.c", "$root\driver\mcupt.c")
  $clOut = Invoke-HostCl $clArgs
  $clExit = $LASTEXITCODE
  Save-Lines (Join-Path $bin 'cl.log') (@("cl.exe $($clArgs -join ' ')", "exit $clExit") + $clOut)
  $warn = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
  if ($clExit -ne 0 -or $warn.Count -ne 0) {
    $clOut | ForEach-Object { [Console]::WriteLine($_) }
    throw "hosttest compile failed (exit $clExit, $($warn.Count) warnings/errors)"
  }
  [Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest.exe")

  # ---- 2. 两边都从 gpu-win 根目录、用同一个相对路径跑 ----------------------------------------------------------
  Push-Location $root
  try {
    $py = & $Python tools/fwparse.py $Firmware 2>&1 | ForEach-Object { "$_" }
    $pyExit = $LASTEXITCODE
    $ht = & "$bin\hosttest.exe" $Firmware $out 2>&1 | ForEach-Object { "$_" }
    $htExit = $LASTEXITCODE
  } finally {
    Pop-Location
  }
  Save-Lines (Join-Path $out 'fwparse-py.txt') $py
  Save-Lines (Join-Path $out 'hosttest.txt') $ht
  $ht | ForEach-Object { [Console]::WriteLine($_) }
  if ($pyExit -ne 0) { throw "fwparse.py exited $pyExit" }

  # ---- 3. 比对：逐行 + 每个 IFACE 段逐字段 ------------------------------------------------------------------------
  $a = [IO.File]::ReadAllLines((Join-Path $out 'fwparse-py.txt'))
  $b = [IO.File]::ReadAllLines((Join-Path $out 'hosttest-fwparse.txt'))
  $cmp = [Collections.Generic.List[string]]::new()
  $diff = 0
  $cmp.Add("# line-by-line: fwparse-py.txt ($($a.Count) lines) vs hosttest-fwparse.txt ($($b.Count) lines)")
  $n = [Math]::Max($a.Count, $b.Count)
  for ($i = 0; $i -lt $n; $i++) {
    $l = if ($i -lt $a.Count) { $a[$i] } else { '<missing>' }
    $r = if ($i -lt $b.Count) { $b[$i] } else { '<missing>' }
    if ($l -cne $r) { $diff++; $cmp.Add("DIFF line $($i + 1)"); $cmp.Add("  py: $l"); $cmp.Add("  c : $r") }
  }
  $cmp.Add("line differences: $diff")

  function Get-Sections([string[]]$Lines) {
    $list = [Collections.Generic.List[object]]::new()
    $cur = $null
    foreach ($l in $Lines) {
      if ($l -match '^@0x([0-9a-f]+) ehdr=0x([0-9a-f]+) type=(\S+) size=(\d+)(.*)$') {
        $cur = $null
        if ($Matches[3] -eq 'IFACE') {
          $cur = [ordered]@{ entry = $Matches[1]; ehdr = $Matches[2]; esize = $Matches[4]; eflags = $Matches[5].Trim() }
          $list.Add($cur)
        }
      } elseif ($null -ne $cur -and $l -match "^\s+flags=0x([0-9a-f]+) (\S+) cache=(\S+) (.*) name='(.*)'$") {
        $cur.flags = $Matches[1]; $cur.perm = $Matches[2]; $cur.cache = $Matches[3]; $cur.extra = $Matches[4].Trim(); $cur.name = $Matches[5]
      } elseif ($null -ne $cur -and $l -match '^\s+va=\[0x([0-9a-f]+),0x([0-9a-f]+)\) size=0x([0-9a-f]+)\s+data=\[0x([0-9a-f]+),0x([0-9a-f]+)\) len=0x([0-9a-f]+)\s+gpu_map=(.*?)( -> .*)?$') {
        $cur.va_start = $Matches[1]; $cur.va_end = $Matches[2]; $cur.size = $Matches[3]
        $cur.data_start = $Matches[4]; $cur.data_end = $Matches[5]; $cur.data_len = $Matches[6]
        $cur.gpu_map = $Matches[7]; $cur.skip = $(if ($Matches.Contains(8)) { $Matches[8].Trim() } else { '' })
      }
    }
    return , $list
  }
  $sa = Get-Sections $a
  $sb = Get-Sections $b
  $fields = 'entry', 'ehdr', 'esize', 'eflags', 'flags', 'perm', 'cache', 'extra', 'name', 'va_start', 'va_end', 'size',
    'data_start', 'data_end', 'data_len', 'gpu_map', 'skip'
  $fdiff = 0
  $cmp.Add('')
  $cmp.Add("# field-by-field: IFACE sections py=$($sa.Count) c=$($sb.Count)")
  if ($sa.Count -ne $sb.Count -or $sa.Count -eq 0) { $fdiff++; $cmp.Add('DIFF section count') }
  for ($i = 0; $i -lt [Math]::Min($sa.Count, $sb.Count); $i++) {
    foreach ($f in $fields) {
      $l = if ($sa[$i].Contains($f)) { $sa[$i][$f] } else { '<none>' }
      $r = if ($sb[$i].Contains($f)) { $sb[$i][$f] } else { '<none>' }
      $ok = ($l -ceq $r)
      if (-not $ok) { $fdiff++ }
      $cmp.Add(('sec{0} {1,-10} py={2,-24} c={3,-24} {4}' -f $i, $f, $l, $r, $(if ($ok) { 'ok' } else { 'DIFF' })))
    }
  }
  $cmp.Add("field differences: $fdiff")
  $total = $diff + $fdiff
  $cmp.Add("TOTAL differences: $total")
  Save-Lines (Join-Path $out 'compare.txt') $cmp
}

# ---- 4. hosttest1（H1 uapi 布局对照、H2 ureq.c；与 hosttest.c 分开编）-----------------------------------
#   test\compat\drm.h 是最小 drm.h 替身（Mesa 的 drm.h MSVC 编不过），test\compat\panthor_drm.h 是 Mesa 26.0.8 include\drm-uapi\panthor_drm.h 的原样副本
if (Test-Group 'uapi') {
  $cl1Args = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
    "/I$root\test\compat", "/I$root\driver",
    "/Fe$bin\hosttest1.exe", "/Fo$bin\", "/Fd$bin\hosttest1.pdb", "$root\test\hosttest1.c", "$root\driver\ureq.c")
  $cl1Out = Invoke-HostCl $cl1Args
  $cl1Exit = $LASTEXITCODE
  Save-Lines (Join-Path $bin 'cl1.log') (@("cl.exe $($cl1Args -join ' ')", "exit $cl1Exit") + $cl1Out)
  $warn1 = @($cl1Out | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
  if ($cl1Exit -ne 0 -or $warn1.Count -ne 0) {
    $cl1Out | ForEach-Object { [Console]::WriteLine($_) }
    throw "hosttest1 compile failed (exit $cl1Exit, $($warn1.Count) warnings/errors)"
  }
  [Console]::WriteLine('')
  [Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest1.exe")
  $h1 = & "$bin\hosttest1.exe" 2>&1 | ForEach-Object { "$_" }
  $h1Exit = $LASTEXITCODE
  Save-Lines (Join-Path $out 'hosttest1.txt') $h1
  $h1 | ForEach-Object { [Console]::WriteLine($_) }
  $h1Sum = @($h1 | Where-Object { $_ -match '^hosttest1: \d+ checks' }) -join ''
}
# ---- 5. 纯逻辑库 hosttest_core（pgtable/vamap/syncobj/jobseq，H3～H6）----------------------------------
#   run-core.ps1 沿用本脚本已导入的 vcvars64 环境，自己编译、运行，退出码 0 = 全过；这里仅取它的小计行并入判定
if (Test-Group 'core') {
  $core = & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'run-core.ps1') 2>&1 | ForEach-Object { "$_" }
  $coreExit = $LASTEXITCODE
  [Console]::WriteLine('')
  $core | ForEach-Object { [Console]::WriteLine($_) }
  $coreSum = @($core | Where-Object { $_ -match '^hosttest_core: ' }) -join ''
}
# ---- 6. 显示纯函数 hosttest_disp（编 driver\dispout_*.c，新显示路径的检查）------------------------------------
#   run-disp.ps1 沿用本脚本已导入的 vcvars64 环境，自己编译、运行，退出码 0 = 全过；这里仅取它的小计行并入判定
if (Test-Group 'disp') {
  $disp = & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'run-disp.ps1') 2>&1 | ForEach-Object { "$_" }
  $dispExit = $LASTEXITCODE
  [Console]::WriteLine('')
  $disp | ForEach-Object { [Console]::WriteLine($_) }
  $dispSum = @($disp | Where-Object { $_ -match '^hosttest_disp: ' }) -join ''
}
[Console]::WriteLine('')
# 没有选中的组不写小计行，也不参与判定。
$bad = $false
if (Test-Group 'fw') {
  [Console]::WriteLine("fwparse.py vs hosttest: $diff line differences, $fdiff field differences over $($sa.Count) sections x $($fields.Count) fields")
  [Console]::WriteLine("hosttest exit $htExit")
  if ($total -ne 0 -or $htExit -ne 0) { $bad = $true }
}
if (Test-Group 'uapi') {
  [Console]::WriteLine("stage 1 $h1Sum, exit $h1Exit")
  if ($h1Exit -ne 0) { $bad = $true }
}
if (Test-Group 'core') {
  [Console]::WriteLine("stage 1 core: $coreSum, run-core exit $coreExit")
  if ($coreExit -ne 0) { $bad = $true }
}
if (Test-Group 'disp') {
  [Console]::WriteLine("stage 1 display: $dispSum, run-disp exit $dispExit")
  if ($dispExit -ne 0) { $bad = $true }
}

if ($bad) {
  [Console]::WriteLine('SELFTEST: FAIL')
  exit 1
}
[Console]::WriteLine('SELFTEST: PASS')
exit 0
