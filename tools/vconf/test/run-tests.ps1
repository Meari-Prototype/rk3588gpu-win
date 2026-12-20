# run-tests.ps1：tools\vconf\ 下脚本的自测入口。本文件从 new-vconf-suite.ps1 与来源表起头，
# 后续脚本的用例接在同一个 Check 计数里（每组一节，节名即前缀）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-TEST-CONF
#
# 输入分两类。一类是自测脚本在临时目录里现建的：一份小的上游目录（几个套件定义）与一棵小的码流目录，
# 用几个几字节的文件覆盖 flat、tree、path、iso 与 list 五种布局、obu 与 ref 两列的写与缺省、逐帧清单的有无、
# 错误套件的空 result、-Suite 的逗号列表、来源表字段的校验、missing 与 ambiguous、
# 同一套件内段名重复、名单文件里的名字不在套件里、打包到空目录与非空目录、
# iso 布局按段名打包并拷参照（两条的 input_file 同名、段名不同）。
# 另一类是真实输入：本机 ext-src 的上游套件定义与全组码流，核对全组清单的计数与行数、三条抽查，
# 以及 AV1 各条的整段 MD5（逐条等于上游的 result，其中两段另与开发板实测值对照）；
# Argon profile 0 的四个套件另核一遍，包括同名段在 CORE 与 NON-ANNEX-B 各有自己的整段 MD5 与 obu；
# 旧格式与 JPEG 的六个套件另核一遍（182 条、61 份逐帧清单、ref 列的三条抽查）。
#
# run-vconf.ps1 的用例用假程序 fake-vdecprobe.ps1 冒充 vdecprobe：现建一份 suite.tsv 与对应的码流文件，
# 假程序按文件名里的记号给出各种行为，核对的项有扫描与解码两种命令的拼法、-obu、-yuvref 与两项参照的有无、
# 十列、九列与八列三种清单、四个旧格式与 JPEG 的格式组、路径含空格、原因含空格逗号与等号、missing、
# timeout、crash、noline、多行、段名不符、续跑、中断后续跑、-Retry、末行的计数、清单读不进、
# -Exe 不存在与 -DryRun。
#
# compare-vconf.ps1 的用例读 test\ 下的三份样本：results-sample.tsv 的十一段、results-previous.tsv 的两行、
# expect-sample.txt 的七行。核对的项是七类的归类个数与逐段的行形（含 [expected <结论>] 与原因一段）、
# known 只在 -ShowKnown 时逐段列、不给 -Previous 时 S/e 改归 unique、全部符合预期时退出码 0、
# stale 不影响退出码、清单的三种行形错、结果文件的两种错、清单不在、注释与 CRLF 与制表符或空格都读、-Report。
#
# 用法：pwsh -NoProfile -File tools\vconf\test\run-tests.ps1 [-Keep]
# 末两行打印 checks: <n> 与 ALL PASSED；有失败时打印 FAILED <k> of <n>: 与各项名，退出码 1。
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 保留临时目录，便于查看生成的 suite.tsv 与套件包
  [switch]$Keep
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
$here = $PSScriptRoot
$vconf = Split-Path -Path $here -Parent
$scriptPath = Join-Path $vconf 'new-vconf-suite.ps1'
$sourcesDefault = Join-Path $vconf 'vconf-sources.psd1'
$pwsh = Join-Path $PSHOME 'pwsh.exe'
# 真实输入：本机的上游套件定义与四种格式的全组码流。不在时最后一段用例失败并写出这个路径。
# ext-src 取环境变量 RK3588GPU_EXT_SRC，没设时是仓库旁边的 ext-src（docs/external/ext-src.md）。
$realExtSrc = if ($env:RK3588GPU_EXT_SRC) { $env:RK3588GPU_EXT_SRC } else {
  Join-Path (Split-Path ([IO.Path]::GetFullPath((Join-Path $vconf '..\..'))) -Parent) 'ext-src'
}

$script:pass = 0
$script:fail = 0
$script:failures = [Collections.Generic.List[string]]::new()
function Check([string]$Name, [bool]$Ok, [string]$Detail = '') {
  if ($Ok) {
    $script:pass++
    [Console]::WriteLine(("PASS {0} {1}" -f $script:pass, $Name))
  } else {
    $script:fail++
    $msg = if ($Detail) { "$Name ($Detail)" } else { $Name }
    $script:failures.Add($msg)
    [Console]::WriteLine(("FAIL {0} {1}" -f $script:fail, $msg))
  }
}

$tmp = Join-Path ([IO.Path]::GetTempPath()) ('vconf-test-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
# 上一轮被中途打断时会留下同名目录，里面的 suite.tsv 会让"打包到非空目录"一例换个结果。
if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
New-Item -ItemType Directory -Force $tmp | Out-Null

function New-File([string]$Path, [string]$Text) {
  $dir = Split-Path -Path $Path -Parent
  if (-not (Test-Path -LiteralPath $dir -PathType Container)) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
  }
  [IO.File]::WriteAllText($Path, $Text, $utf8)
}

# 跑一次被测脚本：收全部输出，取最后一条非空行（末行就是结论）。
function Invoke-Vconf([string[]]$Arguments) {
  $out = & $pwsh -NoProfile -File $scriptPath @Arguments 2>&1
  $code = $LASTEXITCODE
  $lines = @($out | ForEach-Object { "$_" })
  $last = ''
  foreach ($line in $lines) { if ($line.Trim() -ne '') { $last = $line } }
  return [pscustomobject]@{ Code = $code; Lines = $lines; Text = ($lines -join "`n"); Last = $last }
}

# 读 suite.tsv：首行列名，其余每行按制表符切开（八列或九列，末列 obu 在九列清单里）。
# 名字不取 Read-SuiteTable：run-vconf.ps1 有同名的读表函数，第 24 节点源它时会盖掉本文件这一个。
function Get-SuiteRows([string]$Path) {
  $rows = [Collections.Generic.List[object]]::new()
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $rows.ToArray() }
  $text = [IO.File]::ReadAllText($Path, $utf8)
  foreach ($line in $text.TrimEnd("`n").Split("`n")) { $rows.Add(@($line.Split("`t"))) }
  # 前面加逗号，让空表也作为一张表返回：否则调用方拿到 $null，.Count 与下标都要另判。
  return , $rows.ToArray()
}

# 按 name 列取一行，取不到时返回 $null；用例里再判。
function Find-SuiteRow([object[]]$Rows, [string]$Name) {
  for ($i = 1; $i -lt $Rows.Count; $i++) {
    if ($Rows[$i][1] -eq $Name) { return $Rows[$i] }
  }
  return $null
}

function Get-Header([object[]]$Rows) {
  if ($Rows.Count -eq 0) { return '' }
  return ($Rows[0] -join "`t")
}

# 样本套件定义：字段与上游一致，只留本脚本要读的几项。
function New-SuiteDefinition([string]$Path, [string]$Suite, [object[]]$Vectors) {
  $doc = [ordered]@{
    name = $Suite
    codec = 'sample'
    description = 'sample suite for the vconf self test'
    test_vectors = @($Vectors | ForEach-Object {
        [ordered]@{
          name = $_.Name
          source = $_.Source
          source_checksum = '00000000000000000000000000000000'
          input_file = $_.InputFile
          output_format = $_.Format
          result = $_.Result
        }
      })
  }
  New-File $Path ($doc | ConvertTo-Json -Depth 6)
}

function New-Vector([string]$Name, [string]$InputFile, [string]$Format = 'yuv420p',
  [string]$Result = 'e96fe5054de0329a8868d06003375cdb',
  [string]$Source = 'https://example.invalid/sample.zip') {
  return [pscustomobject]@{ Name = $Name; InputFile = $InputFile; Format = $Format; Result = $Result; Source = $Source }
}

# 样本来源表：与 vconf-sources.psd1 同形，只改取值。Obu 可以缺省，缺省时不写这一项（旧来源表的样子）；
# list 布局没有 Root，SrcPrefix、Ext、YuvRef 只在给了取值时写。Root 可以是数组。
function New-SourcesFile([string]$Path, [object[]]$Suites) {
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add('@{')
  $lines.Add('  Suites = @(')
  foreach ($s in $Suites) {
    $frame = if ($s.FrameMd5) { '$true' } else { '$false' }
    $whole = if ($s.WholeMd5) { '$true' } else { '$false' }
    $entry = "    @{ Suite = '$($s.Suite)'; Json = '$($s.Json)'; Group = '$($s.Group)'"
    if (-not $s.NoRoot) {
      if ($s.Root -is [array]) {
        $entry += '; Root = @(' + (($s.Root | ForEach-Object { "'$_'" }) -join ', ') + ')'
      } else {
        $entry += "; Root = '$($s.Root)'"
      }
    }
    $entry += "; Layout = '$($s.Layout)'"
    if (-not $s.OmitObu) { $entry += "; Obu = '$($s.Obu)'" }
    if ($s.SrcPrefix) { $entry += "; SrcPrefix = '$($s.SrcPrefix)'" }
    if ($s.Ext) { $entry += "; Ext = '$($s.Ext)'" }
    if ($s.YuvRef) { $entry += "; YuvRef = '$($s.YuvRef)'" }
    $entry += "; FrameMd5 = $frame; WholeMd5 = $whole }"
    $lines.Add($entry)
  }
  $lines.Add('  )')
  $lines.Add('}')
  New-File $Path (($lines -join "`n") + "`n")
}

function New-Source([string]$Suite, [string]$Json, [string]$Group, $Root, [string]$Layout,
  [bool]$FrameMd5, [bool]$WholeMd5, [string]$Obu = '', [switch]$OmitObu, [string]$SrcPrefix = '',
  [string]$Ext = '', [string]$YuvRef = '', [switch]$NoRoot) {
  return [pscustomobject]@{
    Suite = $Suite; Json = $Json; Group = $Group; Root = $Root; Layout = $Layout
    FrameMd5 = $FrameMd5; WholeMd5 = $WholeMd5; Obu = $Obu; OmitObu = [bool]$OmitObu
    SrcPrefix = $SrcPrefix; Ext = $Ext; YuvRef = $YuvRef; NoRoot = [bool]$NoRoot
  }
}

# ---- 0. 自测的输入：一份小的上游目录与一棵小的码流目录 ----
$ext = Join-Path $tmp 'ext'
# 上游套件定义目录。名字不取 $suiteDir：第 24 节点源 run-vconf.ps1 时它的参数 -SuiteDir 会盖掉同名变量
# （PowerShell 的变量名不分大小写），之后新建的套件定义会落在一个空路径上。
$defs = Join-Path $ext 'fluster\test_suites'
# flat：三条，前两条有逐帧清单，第三条没有。
New-File (Join-Path $ext 'flat\a.ivf') 'IVF-flat-a'
New-File (Join-Path $ext 'flat\a.ivf.md5') 'a-frame-1' + "`n"
New-File (Join-Path $ext 'flat\b.webm') 'WEBM-flat-b'
New-File (Join-Path $ext 'flat\b.webm.md5') 'b-frame-1' + "`n"
New-File (Join-Path $ext 'flat\c.ivf') 'IVF-flat-c'
New-SuiteDefinition (Join-Path $defs 's-flat.json') 'S-FLAT' @(
  (New-Vector 'a.ivf' 'a.ivf' 'yuv420p' '11111111111111111111111111111111'),
  (New-Vector 'b.webm' 'b.webm' 'yuv420p10le' '22222222222222222222222222222222'),
  (New-Vector 'c.ivf' 'c.ivf' 'yuv420p' '33333333333333333333333333333333')
)
# tree：包目录名等于 name，码流在包内第 1、2、4 层；第三段的文件名在定义里是小写、磁盘上是大写。
New-File (Join-Path $ext 'tree\P1\x.264') 'H264-tree-P1'
New-File (Join-Path $ext 'tree\P2\P2\P2.264') 'H264-tree-P2'
New-File (Join-Path $ext 'tree\P3\Deep\Dir\P3.H264') 'H264-tree-P3'
$treeVectors = @(
  (New-Vector 'P1' 'x.264'),
  (New-Vector 'P2' 'P2/P2.264'),
  (New-Vector 'P3' 'p3.h264')
)
New-SuiteDefinition (Join-Path $defs 's-tree.json') 'S-TREE' $treeVectors
# 同一个套件再加两条：P4 的包目录不在，P5 里有两个同名文件。
New-File (Join-Path $ext 'tree\P5\y.264') 'H264-tree-P5-1'
New-File (Join-Path $ext 'tree\P5\sub\y.264') 'H264-tree-P5-2'
New-SuiteDefinition (Join-Path $defs 's-tree5.json') 'S-TREE' ($treeVectors + @(
    (New-Vector 'P4' 'P4.264'),
    (New-Vector 'P5' 'y.264')
  ))
# 同一套件里两条的文件名相同。
New-File (Join-Path $ext 'dup\same.264') 'H264-dup'
New-SuiteDefinition (Join-Path $defs 's-dup.json') 'S-DUP' @(
  (New-Vector 'd1' 'same.264'),
  (New-Vector 'd2' 'sub/same.264')
)
$srcFlat = Join-Path $tmp 'src-flat.psd1'
New-SourcesFile $srcFlat @((New-Source 'S-FLAT' 's-flat.json' '-vp9' 'flat' 'flat' $true $true))
$srcFlatNoAll = Join-Path $tmp 'src-flat-noall.psd1'
New-SourcesFile $srcFlatNoAll @((New-Source 'S-FLAT' 's-flat.json' '-vp9' 'flat' 'flat' $true $false))
$srcTree = Join-Path $tmp 'src-tree.psd1'
New-SourcesFile $srcTree @((New-Source 'S-TREE' 's-tree.json' '-h264' 'tree' 'tree' $false $true))
$srcTree5 = Join-Path $tmp 'src-tree5.psd1'
New-SourcesFile $srcTree5 @((New-Source 'S-TREE' 's-tree5.json' '-h264' 'tree' 'tree' $false $true))
$srcDup = Join-Path $tmp 'src-dup.psd1'
New-SourcesFile $srcDup @((New-Source 'S-DUP' 's-dup.json' '-h264' 'dup' 'flat' $false $true))
$srcBoth = Join-Path $tmp 'src-both.psd1'
New-SourcesFile $srcBoth @(
  (New-Source 'S-FLAT' 's-flat.json' '-vp9' 'flat' 'flat' $true $true),
  (New-Source 'S-TREE' 's-tree.json' '-h264' 'tree' 'tree' $false $true)
)

# ---- 1. flat 布局带逐帧清单：file、md5、md5all、format 四列与末行 ----
$out = Join-Path $tmp 'out-flat'
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcFlat, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
Check 'suite: flat writes one row per test vector' ($rows.Count -eq 4) "got $($rows.Count) row(s)"
Check 'suite: column names' ((Get-Header $rows) -eq "suite`tname`tgroup`tfile`tmd5`tmd5all`tformat`tnote`tobu`tref") `
  "got '$(Get-Header $rows)'"
$want = @('flat\a.ivf', 'flat\b.webm', 'flat\c.ivf')
$got = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[3] })
Check 'suite: flat file column' (($got -join '|') -eq ($want -join '|')) "got '$($got -join '|')'"
$wantMd5 = @('flat\a.ivf.md5', 'flat\b.webm.md5', '')
$gotMd5 = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[4] })
Check 'suite: flat md5 column, empty when the frame list is absent' (($gotMd5 -join '|') -eq ($wantMd5 -join '|')) `
  "got '$($gotMd5 -join '|')'"
$gotAll = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[5] })
$wantAll = @('11111111111111111111111111111111', '22222222222222222222222222222222', '33333333333333333333333333333333')
Check 'suite: md5all column takes the upstream result' (($gotAll -join '|') -eq ($wantAll -join '|')) `
  "got '$($gotAll -join '|')'"
Check 'suite: group and format columns' `
  (@($rows | Select-Object -Skip 1 | ForEach-Object { "$($_[2])/$($_[6])" }) -join '|' -eq '-vp9/yuv420p|-vp9/yuv420p10le|-vp9/yuv420p') `
  "got '$(@($rows | Select-Object -Skip 1 | ForEach-Object { "$($_[2])/$($_[6])" }) -join '|')'"
Check 'suite: flat final line and exit 0' `
  ($r.Code -eq 0 -and $r.Last -eq 'NEW-VCONF-SUITE: OK suites=1 entries=3 missing=0 ambiguous=0 nomd5=1 framemd5=2') `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 2. WholeMd5 为假时 md5all 列留空 ----
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcFlatNoAll, '-OutDir', (Join-Path $tmp 'out-flat-noall'))
$rows = Get-SuiteRows (Join-Path $tmp 'out-flat-noall\suite.tsv')
$gotAll = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[5] })
Check 'suite: md5all column is empty when WholeMd5 is false' (($gotAll -join '|') -eq '||') "got '$($gotAll -join '|')'"

# ---- 3. tree 布局的层数：包内第 1、2、4 层都找到，文件名不分大小写 ----
$out = Join-Path $tmp 'out-tree'
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcTree, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
$want = @('tree\P1\x.264', 'tree\P2\P2\P2.264', 'tree\P3\Deep\Dir\P3.H264')
$got = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[3] })
Check 'suite: tree file column follows the package layers' (($got -join '|') -eq ($want -join '|')) "got '$($got -join '|')'"
Check 'suite: tree final line and exit 0' `
  ($r.Code -eq 0 -and $r.Last -eq 'NEW-VCONF-SUITE: OK suites=1 entries=3 missing=0 ambiguous=0 nomd5=0 framemd5=0') `
  "exit=$($r.Code) last='$($r.Last)'"
$gotAll = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[5] })
$treeAll = @('e96fe5054de0329a8868d06003375cdb', 'e96fe5054de0329a8868d06003375cdb', 'e96fe5054de0329a8868d06003375cdb')
Check 'suite: tree md5all column' (($gotAll -join '|') -eq ($treeAll -join '|')) "got '$($gotAll -join '|')'"

# ---- 4. missing 与 ambiguous：仍写一行，note 写原因，末行 INCOMPLETE、退出码 2 ----
$out = Join-Path $tmp 'out-tree5'
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcTree5, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
Check 'suite: missing and ambiguous keep their rows' ($rows.Count -eq 6) "got $($rows.Count) row(s)"
$row4 = Find-SuiteRow $rows 'P4'
$row5 = Find-SuiteRow $rows 'P5'
Check 'suite: missing note and searched path' `
  ($null -ne $row4 -and $row4[7] -eq 'missing' -and $row4[3] -eq 'tree\P4\P4.264') `
  "row='$($row4 -join '|')'"
Check 'suite: ambiguous note counts the candidates' `
  ($null -ne $row5 -and $row5[7] -eq 'ambiguous: 2') "row='$($row5 -join '|')'"
Check 'suite: INCOMPLETE final line and exit 2' `
  ($r.Code -eq 2 -and $r.Last -eq 'NEW-VCONF-SUITE: INCOMPLETE suites=1 entries=5 missing=1 ambiguous=1 nomd5=0 framemd5=0') `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 5. 取子集：-Suite 与 -Names 各取一次，两者同时给出时取交集 ----
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcBoth, '-Suite', 'S-TREE', '-OutDir', (Join-Path $tmp 'out-sub-suite'))
$rows = Get-SuiteRows (Join-Path $tmp 'out-sub-suite\suite.tsv')
Check 'suite: -Suite keeps one suite' ($r.Code -eq 0 -and $rows.Count -eq 4 -and $r.Last -match 'suites=1 entries=3 ') `
  "exit=$($r.Code) rows=$($rows.Count) last='$($r.Last)'"
$namesFile = Join-Path $tmp 'names-two.txt'
New-File $namesFile ("# two names, one comment line`nS-FLAT/a.ivf`nS-FLAT/c.ivf`n")
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcBoth, '-Names', $namesFile, '-OutDir', (Join-Path $tmp 'out-sub-names'))
$rows = Get-SuiteRows (Join-Path $tmp 'out-sub-names\suite.tsv')
$got = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[1] })
Check 'suite: -Names keeps the listed names and skips comments' `
  ($r.Code -eq 0 -and $rows.Count -eq 3 -and ($got -join '|') -eq 'a.ivf|c.ivf' -and $r.Last -match 'entries=2 ') `
  "exit=$($r.Code) names='$($got -join '|')' last='$($r.Last)'"
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcBoth, '-Suite', 'S-FLAT', '-Names', $namesFile,
  '-OutDir', (Join-Path $tmp 'out-sub-both'))
$rows = Get-SuiteRows (Join-Path $tmp 'out-sub-both\suite.tsv')
Check 'suite: -Suite and -Names together intersect' ($r.Code -eq 0 -and $rows.Count -eq 3) `
  "exit=$($r.Code) rows=$($rows.Count)"

# ---- 6. 名单文件里的名字不在套件里：写出文件、行号与原文，退出码 1 ----
$badNames = Join-Path $tmp 'names-bad.txt'
New-File $badNames ("# one good name, one unknown`nS-FLAT/a.ivf`nS-FLAT/zzz`n")
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcBoth, '-Names', $badNames, '-OutDir', (Join-Path $tmp 'out-bad-names'))
Check 'suite: unknown name in the names file fails with its file and line' `
  ($r.Code -eq 1 -and $r.Last -match '^NEW-VCONF-SUITE: FAIL \(' -and $r.Text -match 'names file' -and
    $r.Text -match 'names-bad\.txt' -and $r.Text -match 'line 3' -and $r.Text -match 'S-FLAT/zzz') `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 7. 打包：码流与清单拷进 streams\<Suite>\，字节数与源相同，file 列相对套件包目录 ----
$pack = Join-Path $tmp 'pack-flat'
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcFlat, '-PackTo', $pack)
$rows = Get-SuiteRows (Join-Path $pack 'suite.tsv')
$packedA = Join-Path $pack 'streams\S-FLAT\a.ivf'
$packedMd5 = Join-Path $pack 'streams\S-FLAT\a.ivf.md5'
$sameBytes = (Test-Path -LiteralPath $packedA -PathType Leaf) -and (Test-Path -LiteralPath $packedMd5 -PathType Leaf) -and
  ((Get-FileHash -LiteralPath $packedA -Algorithm SHA256).Hash -eq (Get-FileHash -LiteralPath (Join-Path $ext 'flat\a.ivf') -Algorithm SHA256).Hash) -and
  ((Get-FileHash -LiteralPath $packedMd5 -Algorithm SHA256).Hash -eq (Get-FileHash -LiteralPath (Join-Path $ext 'flat\a.ivf.md5') -Algorithm SHA256).Hash)
Check 'suite: pack copies the streams and the frame lists byte for byte' $sameBytes "pack='$pack'"
$packRow = if ($rows.Count -gt 1) { $rows[1] } else { @('', '', '', '', '', '', '', '') }
Check 'suite: pack file and md5 columns are relative to the package' `
  ($rows.Count -eq 4 -and $packRow[3] -eq 'streams\S-FLAT\a.ivf' -and $packRow[4] -eq 'streams\S-FLAT\a.ivf.md5') `
  "row='$($packRow -join '|')'"
Check 'suite: pack reports the copied files then the final line' `
  ($r.Code -eq 0 -and $r.Text -match '(?m)^NEW-VCONF-SUITE: copied 5 file\(s\), [0-9]+ byte\(s\) to ' -and
    $r.Last -eq 'NEW-VCONF-SUITE: OK suites=1 entries=3 missing=0 ambiguous=0 nomd5=1 framemd5=2') `
  "exit=$($r.Code) text='$($r.Text)'"

# ---- 8. 打包到非空目录：拒绝，原有文件还在 ----
$packBusy = Join-Path $tmp 'pack-busy'
New-File (Join-Path $packBusy 'keep.txt') 'do not touch'
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcFlat, '-PackTo', $packBusy)
Check 'suite: non-empty pack target is refused and left alone' `
  ($r.Code -eq 1 -and $r.Last -match 'not empty' -and (Test-Path -LiteralPath (Join-Path $packBusy 'keep.txt') -PathType Leaf)) `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 9. 同一套件里文件名重复：退出码 1，原因写出两条的 name ----
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcDup, '-OutDir', (Join-Path $tmp 'out-dup'))
Check 'suite: duplicate file name fails with both names' `
  ($r.Code -eq 1 -and $r.Text -match 'same\.264' -and $r.Text -match "'d1'" -and $r.Text -match "'d2'") `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 10. 参数错误：两个输出目录都给、来源表不在 ----
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcFlat, '-OutDir', (Join-Path $tmp 'out-both'),
  '-PackTo', (Join-Path $tmp 'pack-both'))
Check 'suite: -OutDir with -PackTo is refused' ($r.Code -eq 1 -and $r.Last -match 'mutually exclusive') `
  "exit=$($r.Code) last='$($r.Last)'"
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', (Join-Path $tmp 'no-such.psd1'), '-OutDir', (Join-Path $tmp 'out-nosrc'))
Check 'suite: missing sources file fails and leaves no output directory' `
  ($r.Code -eq 1 -and $r.Last -match 'sources file' -and $r.Text -match 'no-such\.psd1' -and
    -not (Test-Path -LiteralPath (Join-Path $tmp 'out-nosrc'))) `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 11. 真实输入：本机全组。核对末行的计数与行数，另核两条路径、一条摘要与 AV1 各条的整段 MD5 ----
if (Test-Path -LiteralPath $realExtSrc -PathType Container) {
  $out = Join-Path $tmp 'out-full'
  $r = Invoke-Vconf @('-ExtSrc', $realExtSrc, '-OutDir', $out)
  Check 'suite: full set final line and exit 0' `
    ($r.Code -eq 0 -and $r.Last -eq 'NEW-VCONF-SUITE: OK suites=16 entries=2173 missing=0 ambiguous=0 nomd5=0 framemd5=614') `
    "exit=$($r.Code) last='$($r.Last)'"
  $rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
  Check 'suite: full set has 2174 lines' ($rows.Count -eq 2174) "got $($rows.Count)"
  # AV1 各条的 md5all 与上游定义逐条对照：每条都要取到 result，且非空。
  # 定义不在时对照表为空，这一项按全部不符失败，不中断其余用例。
  $av1Json = Join-Path $realExtSrc 'fluster\test_suites\av1\AV1-TEST-VECTORS.json'
  $av1Result = @{}
  if (Test-Path -LiteralPath $av1Json -PathType Leaf) {
    foreach ($v in (Get-Content -LiteralPath $av1Json -Raw -Encoding utf8 | ConvertFrom-Json).test_vectors) {
      $av1Result[[string]$v.name] = [string]$v.result
    }
  }
  $mmco = $null
  $sp2 = $null
  $wpp = $null
  $av1Size = $null
  $av1Intra = $null
  $av1Rows = 0
  $av1Bad = [Collections.Generic.List[string]]::new()
  for ($i = 1; $i -lt $rows.Count; $i++) {
    $row = $rows[$i]
    if ($row[0] -eq 'JVT-FR-EXT' -and $row[1] -eq 'FRExt_MMCO4_Sony_B') { $mmco = $row }
    if ($row[0] -eq 'JVT-AVC_V1' -and $row[1] -eq 'sp2_bt_b') { $sp2 = $row }
    if ($row[0] -eq 'JCT-VC-HEVC_V1' -and $row[1] -eq 'WPP_A_ericsson_MAIN_2') { $wpp = $row }
    if ($row[0] -eq 'AV1-TEST-VECTORS') {
      $av1Rows++
      if ($row[1] -eq 'av1-1-b8-01-size-226x226') { $av1Size = $row }
      if ($row[1] -eq 'av1-1-b8-02-allintra') { $av1Intra = $row }
      if ($row[5] -eq '' -or -not $av1Result.ContainsKey($row[1]) -or $row[5] -ne $av1Result[$row[1]]) {
        $av1Bad.Add("$($row[1])='$($row[5])'")
      }
    }
  }
  Check 'suite: tree path of FRExt_MMCO4_Sony_B' `
    ($null -ne $mmco -and $mmco[3] -eq 'jvt-conformance-full\extracted\FRExt_MMCO4_Sony_B\FRExt_MMCO4_Sony_B\FRExt_MMCO4_Sony_B.264') `
    "row='$($mmco -join '|')'"
  Check 'suite: tree path of sp2_bt_b' `
    ($null -ne $sp2 -and $sp2[3].EndsWith('\H26L\BitstreamExchange\sp2_bt_b.h264')) "row='$($sp2 -join '|')'"
  Check 'suite: whole md5 of WPP_A_ericsson_MAIN_2' `
    ($null -ne $wpp -and $wpp[5] -eq 'cd7e815eb47e8138fec2185d4de84304') "row='$($wpp -join '|')'"
  Check 'suite: every AV1 row has the upstream result as whole md5' `
    ($av1Rows -eq 242 -and $av1Bad.Count -eq 0) "rows=$av1Rows bad=$($av1Bad.Count) first='$(@($av1Bad | Select-Object -First 3) -join ', ')'"
  # 下面两段的整段 MD5 是开发板实测值：开发板上算得的整段 MD5 与上游的 result 相同。
  Check 'suite: whole md5 of av1-1-b8-01-size-226x226 (board-measured)' `
    ($null -ne $av1Size -and $av1Size[5] -eq '8717076838a34fced3d230c0827e1319') "row='$($av1Size -join '|')'"
  Check 'suite: whole md5 of av1-1-b8-02-allintra (board-measured)' `
    ($null -ne $av1Intra -and $av1Intra[5] -eq '4f00f5a1a173a99c1bf0406dea809182') "row='$($av1Intra -join '|')'"
} else {
  Check 'suite: ext-src present for the full set' $false $realExtSrc
}

# ---- 12. run-vconf.ps1 的输入：现建的套件目录、码流文件与假程序 ----
$runVconf = Join-Path $vconf 'run-vconf.ps1'
$fakeProbe = Join-Path $here 'fake-vdecprobe.ps1'
$runTmp = Join-Path $tmp 'run'
New-Item -ItemType Directory -Force $runTmp | Out-Null

# 一份套件目录：写 suite.tsv，按行建码流文件与逐帧清单。码流文件名与清单的 name 列相同，段名即文件名。
function New-RunRow([string]$Suite, [string]$Name, [string]$Group = '-hevc', [string]$Md5 = '',
  [string]$Md5All = '', [bool]$CreateStream = $true, [string]$File = '', [string]$Obu = '',
  [string]$Ref = '', [bool]$CreateRef = $false) {
  $rel = if ($File) { $File } else { "streams\$Suite\$Name.bit" }
  return [pscustomobject]@{
    Suite = $Suite; Name = $Name; Group = $Group; Md5 = $Md5; Md5All = $Md5All
    Format = 'yuv420p'; Note = ''; File = $rel; CreateStream = $CreateStream; Obu = $Obu
    Ref = $Ref; CreateRef = $CreateRef
  }
}

# 运行清单：不给 -ObuColumn 时写旧表头（八列），给了时末列加 obu（九列），
# 给 -RefColumn 时末两列是 obu 与 ref（十列，ref 画面在 obu 之后）。
function New-RunSuite([string]$Dir, [object[]]$Rows, [switch]$ObuColumn, [switch]$RefColumn) {
  $lines = [Collections.Generic.List[string]]::new()
  if ($RefColumn) {
    $lines.Add("suite`tname`tgroup`tfile`tmd5`tmd5all`tformat`tnote`tobu`tref")
  } elseif ($ObuColumn) {
    $lines.Add("suite`tname`tgroup`tfile`tmd5`tmd5all`tformat`tnote`tobu")
  } else {
    $lines.Add("suite`tname`tgroup`tfile`tmd5`tmd5all`tformat`tnote")
  }
  foreach ($r in $Rows) {
    $fields = @($r.Suite, $r.Name, $r.Group, $r.File, $r.Md5, $r.Md5All, $r.Format, $r.Note)
    if ($ObuColumn -or $RefColumn) { $fields += $r.Obu }
    if ($RefColumn) { $fields += $r.Ref }
    $lines.Add(($fields -join "`t"))
    if ($r.CreateStream) { New-File (Join-Path $Dir $r.File) ("stream bytes of $($r.Name)") }
    if ($r.Md5) { New-File (Join-Path $Dir $r.Md5) ("00000000000000000000000000000000`n") }
    if ($r.Ref -and $r.CreateRef) { New-File (Join-Path $Dir $r.Ref) 'reference bytes' }
  }
  New-File (Join-Path $Dir 'suite.tsv') (($lines -join "`n") + "`n")
}

# 跑一次 run-vconf.ps1：收全部输出，取最后一条非空行（末行就是结论）。
function Invoke-RunVconf([string[]]$Arguments) {
  $out = & $pwsh -NoProfile -File $runVconf @Arguments 2>&1
  $code = $LASTEXITCODE
  $lines = @($out | ForEach-Object { "$_" })
  $last = ''
  foreach ($line in $lines) { if ($line.Trim() -ne '') { $last = $line } }
  return [pscustomobject]@{ Code = $code; Lines = $lines; Text = ($lines -join "`n"); Last = $last }
}

# 读 results.tsv：连列名行一起按制表符切（列名行也要核对）。
function Read-ResultTable([string]$Path) {
  $rows = [Collections.Generic.List[object]]::new()
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return , $rows.ToArray() }
  foreach ($line in [IO.File]::ReadAllLines($Path, $utf8)) { $rows.Add(@($line.Split("`t"))) }
  return , $rows.ToArray()
}

function Find-ResultRow([object[]]$Rows, [string]$Name) {
  for ($i = 1; $i -lt $Rows.Count; $i++) {
    if ($Rows[$i][1] -eq $Name) { return $Rows[$i] }
  }
  return $null
}

# 一行结果的某一列；行不存在或列数不够时给空串，用例里再判。
function Get-Cell([object]$Row, [int]$Index) {
  if ($null -eq $Row -or $Row.Count -le $Index) { return '' }
  return [string]$Row[$Index]
}

# 一段的日志：第一行是假程序写的 ARGS: …，据此核对参数怎么拼。
function Get-LogFirstLine([string]$Work, [string]$Suite, [string]$Name) {
  $path = Join-Path $Work "logs\$Suite\$Name.txt"
  if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return '' }
  $text = [IO.File]::ReadAllText($path, $utf8)
  foreach ($line in ($text -split "`r?`n")) { if ($line.Trim() -ne '') { return $line.Trim() } }
  return ''
}

# ---- 13. 扫描方式：命令的拼法、日志、results.tsv 的列与末行 ----
$scanDir = Join-Path $runTmp 'scan'
New-RunSuite $scanDir @((New-RunRow 'S1' 't-ok'))
$scanWork = Join-Path $runTmp 'scan-work'
$r = Invoke-RunVconf @('-Mode', 'scan', '-Exe', $fakeProbe, '-SuiteDir', $scanDir, '-WorkDir', $scanWork)
Check 'run: scan final line and exit 0' `
  ($r.Code -eq 0 -and $r.Last -eq 'RUN-VCONF: DONE mode=scan ran=1 skipped=0 total=1 pass=1 fail=0 unsupported=0 parser=0 other=0') `
  "exit=$($r.Code) last='$($r.Last)'"
Check 'run: progress line' ($r.Text -match '(?m)^\[1/1\] S1/t-ok ok [0-9]+\.[0-9]{3}s$') "text='$($r.Text)'"
$rows = Read-ResultTable (Join-Path $scanWork 'results.tsv')
$wantHeader = "suite`tname`tmode`tresult`tframes`tfirst_bad`tmd5`tseconds`texit`treason"
Check 'run: results.tsv column names' `
  ($rows.Count -eq 2 -and (@($rows[0]) -join "`t") -eq $wantHeader) "got '$(if ($rows.Count) { @($rows[0]) -join '|' } else { '' })'"
$row = Find-ResultRow $rows 't-ok'
Check 'run: scan row fields' `
  ((Get-Cell $row 2) -eq 'scan' -and (Get-Cell $row 3) -eq 'ok' -and (Get-Cell $row 4) -eq '48/48' -and `
    (Get-Cell $row 5) -eq '-' -and (Get-Cell $row 6) -eq '-' -and (Get-Cell $row 8) -eq '0' -and (Get-Cell $row 9) -eq '-') `
  "row='$($row -join '|')'"
$wantArgs = 'ARGS: -scan -hevc -file ' + (Join-Path $scanDir 'streams\S1\t-ok.bit')
Check 'run: scan command line' ((Get-LogFirstLine $scanWork 'S1' 't-ok') -eq $wantArgs) `
  "got '$(Get-LogFirstLine $scanWork 'S1' 't-ok')' want '$wantArgs'"
$bytes = [IO.File]::ReadAllBytes((Join-Path $scanWork 'results.tsv'))
Check 'run: results.tsv is utf-8 without a bom' `
  (-not ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF)) `
  "first bytes 0x$('{0:x2}' -f $bytes[0]) 0x$('{0:x2}' -f $bytes[1])"

# ---- 14. 解码方式：两项参照都给、只给一项、一项都不给 ----
$whole = 'cd7e815eb47e8138fec2185d4de84304'
$decDir = Join-Path $runTmp 'decode'
New-RunSuite $decDir @((New-RunRow 'S1' 't-ok' '-hevc' 'streams\S1\t-ok.bit.md5' $whole))
$decWork = Join-Path $runTmp 'decode-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $decDir, '-WorkDir', $decWork)
Check 'run: decode final line and exit 0' `
  ($r.Code -eq 0 -and $r.Last -eq 'RUN-VCONF: DONE mode=decode ran=1 skipped=0 total=1 pass=1 fail=0 unsupported=0 parser=0 other=0') `
  "exit=$($r.Code) last='$($r.Last)'"
$wantArgs = 'ARGS: -hevc -file ' + (Join-Path $decDir 'streams\S1\t-ok.bit') + ' -md5 ' + `
  (Join-Path $decDir 'streams\S1\t-ok.bit.md5') + ' -md5all ' + $whole
Check 'run: decode command line with both references' ((Get-LogFirstLine $decWork 'S1' 't-ok') -eq $wantArgs) `
  "got '$(Get-LogFirstLine $decWork 'S1' 't-ok')' want '$wantArgs'"
$row = Find-ResultRow (Read-ResultTable (Join-Path $decWork 'results.tsv')) 't-ok'
Check 'run: decode row result, frames and md5' `
  ((Get-Cell $row 2) -eq 'decode' -and (Get-Cell $row 3) -eq 'pass' -and (Get-Cell $row 4) -eq '48/48' -and `
    (Get-Cell $row 6) -eq "$whole/$whole") "row='$($row -join '|')'"

$optDir = Join-Path $runTmp 'decode-opt'
New-RunSuite $optDir @(
  (New-RunRow 'S1' 't-ok-a' '-hevc' '' $whole),
  (New-RunRow 'S1' 't-ok-b' '-hevc' 'streams\S1\t-ok-b.bit.md5' ''),
  (New-RunRow 'S1' 't-ok-c' '-hevc' '' '')
)
$optWork = Join-Path $runTmp 'decode-opt-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $optDir, '-WorkDir', $optWork)
$fileA = Join-Path $optDir 'streams\S1\t-ok-a.bit'
$fileB = Join-Path $optDir 'streams\S1\t-ok-b.bit'
$fileC = Join-Path $optDir 'streams\S1\t-ok-c.bit'
Check 'run: decode without the frame list' `
  ((Get-LogFirstLine $optWork 'S1' 't-ok-a') -eq "ARGS: -hevc -file $fileA -md5all $whole") `
  "got '$(Get-LogFirstLine $optWork 'S1' 't-ok-a')'"
Check 'run: decode without the whole digest' `
  ((Get-LogFirstLine $optWork 'S1' 't-ok-b') -eq "ARGS: -hevc -file $fileB -md5 $fileB.md5") `
  "got '$(Get-LogFirstLine $optWork 'S1' 't-ok-b')'"
Check 'run: decode without either reference' `
  ((Get-LogFirstLine $optWork 'S1' 't-ok-c') -eq "ARGS: -hevc -file $fileC") `
  "got '$(Get-LogFirstLine $optWork 'S1' 't-ok-c')'"

# ---- 15. 路径含空格：套件目录与码流目录都带空格，-file 仍是一个完整的参数 ----
$spaceDir = Join-Path $runTmp 'suite with space'
New-RunSuite $spaceDir @((New-RunRow 'S1' 't-ok' '-hevc' '' '' $true 'streams\S 1\t-ok.bit'))
$spaceWork = Join-Path $runTmp 'work space'
$r = Invoke-RunVconf @('-Mode', 'scan', '-Exe', $fakeProbe, '-SuiteDir', $spaceDir, '-WorkDir', $spaceWork)
$spaceFile = Join-Path $spaceDir 'streams\S 1\t-ok.bit'
Check 'run: path with spaces arrives as one argument' `
  ((Get-LogFirstLine $spaceWork 'S1' 't-ok') -eq ('ARGS: -scan -hevc -file "' + $spaceFile + '"')) `
  "got '$(Get-LogFirstLine $spaceWork 'S1' 't-ok')'"
$row = Find-ResultRow (Read-ResultTable (Join-Path $spaceWork 'results.tsv')) 't-ok'
Check 'run: path with spaces keeps the result' ((Get-Cell $row 3) -eq 'ok') "row='$($row -join '|')'"

# ---- 16. 原因含空格、逗号与等号：reason 列逐字等于结果行 reason= 之后的原文 ----
$reasonDir = Join-Path $runTmp 'reason'
New-RunSuite $reasonDir @(
  (New-RunRow 'S1' 't-bad' '-h264'),
  (New-RunRow 'S1' 't-parser' '-h264')
)
$reasonWork = Join-Path $runTmp 'reason-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $reasonDir, '-WorkDir', $reasonWork)
$rows = Read-ResultTable (Join-Path $reasonWork 'results.tsv')
$md5Got = 'a6b7c8d9e0f1a2b3c4d5e6f7a8b9c0d1'
$md5Want = 'b7c8d9e0f1a2b3c4d5e6f7a8b9c0d1e2'
$rowBad = Find-ResultRow $rows 't-bad'
Check 'run: reason with spaces and commas verbatim' `
  ((Get-Cell $rowBad 3) -eq 'fail' -and (Get-Cell $rowBad 5) -eq '3' -and `
    (Get-Cell $rowBad 9) -eq "frame 3: md5 mismatch, got $md5Got want $md5Want" -and `
    (Get-Cell $rowBad 8) -eq '1') "row='$($rowBad -join '|')'"
$rowParser = Find-ResultRow $rows 't-parser'
Check 'run: reason with an equals sign verbatim' `
  ((Get-Cell $rowParser 3) -eq 'parser' -and `
    (Get-Cell $rowParser 9) -eq 'slice_header=4338 at decode index 0 (parser code 5)') `
  "row='$($rowParser -join '|')'"

# ---- 17. missing 与 timeout：missing 不起进程、没有日志；hang 被杀，seconds 在超时与 30 s 之间 ----
$missDir = Join-Path $runTmp 'missing-timeout'
New-RunSuite $missDir @(
  (New-RunRow 'S1' 't-missing' '-hevc' '' '' $false),
  (New-RunRow 'S1' 't-hang' '-hevc')
)
$missWork = Join-Path $runTmp 'missing-timeout-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $missDir, '-WorkDir', $missWork, '-TimeoutSec', '2')
$rows = Read-ResultTable (Join-Path $missWork 'results.tsv')
$rowMiss = Find-ResultRow $rows 't-missing'
Check 'run: missing stream gets its row and no process' `
  ((Get-Cell $rowMiss 3) -eq 'missing' -and `
    -not (Test-Path -LiteralPath (Join-Path $missWork 'logs\S1\t-missing.txt')) -and `
    (Get-Cell $rowMiss 9) -match 't-missing\.bit') "row='$($rowMiss -join '|')'"
$rowHang = Find-ResultRow $rows 't-hang'
$hangSeconds = 0.0
[void][double]::TryParse((Get-Cell $rowHang 7), [Globalization.NumberStyles]::Float,
  [Globalization.CultureInfo]::InvariantCulture, [ref]$hangSeconds)
Check 'run: timeout result and seconds' `
  ((Get-Cell $rowHang 3) -eq 'timeout' -and $hangSeconds -ge 2 -and $hangSeconds -lt 30) `
  "row='$($rowHang -join '|')'"
Check 'run: timeout leaves the exit column empty' ((Get-Cell $rowHang 8) -eq '-') "row='$($rowHang -join '|')'"
$left = @()
for ($k = 0; $k -lt 6; $k++) {
  $left = @(Get-CimInstance Win32_Process -Filter "Name = 'pwsh.exe'" |
      Where-Object { $_.CommandLine -and $_.CommandLine -match 'fake-vdecprobe' })
  if ($left.Count -eq 0) { break }
  Start-Sleep -Milliseconds 500
}
Check 'run: timeout leaves no fake process' ($left.Count -eq 0) "got $($left.Count) process(es)"
Check 'run: missing and timeout counted as other' `
  ($r.Last -eq 'RUN-VCONF: DONE mode=decode ran=2 skipped=0 total=2 pass=0 fail=0 unsupported=0 parser=0 other=2') `
  "last='$($r.Last)'"

# ---- 18. crash、noline、多行与段名不符 ----
$verdictDir = Join-Path $runTmp 'verdicts'
New-RunSuite $verdictDir @(
  (New-RunRow 'S1' 't-crash' '-hevc'),
  (New-RunRow 'S1' 't-noline' '-hevc'),
  (New-RunRow 'S1' 't-twice' '-hevc'),
  (New-RunRow 'S1' 't-othername' '-hevc')
)
$verdictWork = Join-Path $runTmp 'verdicts-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $verdictDir, '-WorkDir', $verdictWork)
$rows = Read-ResultTable (Join-Path $verdictWork 'results.tsv')
$rowCrash = Find-ResultRow $rows 't-crash'
Check 'run: crash takes the exit code in hex and the last line' `
  ((Get-Cell $rowCrash 3) -eq 'crash' -and (Get-Cell $rowCrash 9).StartsWith('exit 0xc0000005') -and `
    (Get-Cell $rowCrash 9) -match 'TEST t-crash-init OK' -and (Get-Cell $rowCrash 8) -eq '-1073741819') `
  "row='$($rowCrash -join '|')'"
$rowNoLine = Find-ResultRow $rows 't-noline'
Check 'run: noline keeps exit 64 and the result line' `
  ((Get-Cell $rowNoLine 3) -eq 'noline' -and (Get-Cell $rowNoLine 8) -eq '64' -and `
    (Get-Cell $rowNoLine 9) -match 'RESULT pass=0 fail=0 exit=64') "row='$($rowNoLine -join '|')'"
$rowTwice = Find-ResultRow $rows 't-twice'
Check 'run: multiple lines take the last one' `
  ((Get-Cell $rowTwice 3) -eq 'pass' -and (Get-Cell $rowTwice 9).StartsWith('multiple lines;') -and `
    (Get-Cell $rowTwice 9) -match 'second line') "row='$($rowTwice -join '|')'"
$rowOther = Find-ResultRow $rows 't-othername'
Check 'run: a line for another segment is not taken' `
  ((Get-Cell $rowOther 3) -eq 'noline' -and (Get-Cell $rowOther 8) -eq '0' -and `
    (Get-Cell $rowOther 9) -match 'other-segment') "row='$($rowOther -join '|')'"

# ---- 19. 续跑：原样再运行一次，一段都不跑，结果文件逐字节不变 ----
$resumeDir = Join-Path $runTmp 'resume'
New-RunSuite $resumeDir @(
  (New-RunRow 'S1' 't-ok-1'), (New-RunRow 'S1' 't-ok-2'), (New-RunRow 'S1' 't-ok-3'),
  (New-RunRow 'S1' 't-ok-4'), (New-RunRow 'S1' 't-ok-5')
)
$resumeWork = Join-Path $runTmp 'resume-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $resumeDir, '-WorkDir', $resumeWork)
Check 'run: first pass runs all five' ($r.Last -eq 'RUN-VCONF: DONE mode=decode ran=5 skipped=0 total=5 pass=5 fail=0 unsupported=0 parser=0 other=0') `
  "last='$($r.Last)'"
$hashBefore = (Get-FileHash -LiteralPath (Join-Path $resumeWork 'results.tsv') -Algorithm SHA256).Hash
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $resumeDir, '-WorkDir', $resumeWork)
$hashAfter = (Get-FileHash -LiteralPath (Join-Path $resumeWork 'results.tsv') -Algorithm SHA256).Hash
Check 'run: resume skips the five and keeps the file byte for byte' `
  ($r.Last -eq 'RUN-VCONF: DONE mode=decode ran=0 skipped=5 total=5 pass=0 fail=0 unsupported=0 parser=0 other=0' -and `
    $hashBefore -eq $hashAfter) "last='$($r.Last)' same=$($hashBefore -eq $hashAfter)"

# ---- 20. 中断后续跑：先用 -Filter 跑两段，再跑整份清单，结果里没有重复的段 ----
$resume2Work = Join-Path $runTmp 'resume2-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $resumeDir, '-WorkDir', $resume2Work, '-Filter', 't-ok-[12]')
Check 'run: -Filter selects two of five' ($r.Last -eq 'RUN-VCONF: DONE mode=decode ran=2 skipped=0 total=2 pass=2 fail=0 unsupported=0 parser=0 other=0') `
  "last='$($r.Last)'"
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $resumeDir, '-WorkDir', $resume2Work)
$rows = Read-ResultTable (Join-Path $resume2Work 'results.tsv')
$names = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[1] })
$distinct = @($names | Sort-Object -Unique)
Check 'run: resume after an interruption runs the remaining three' `
  ($r.Last -eq 'RUN-VCONF: DONE mode=decode ran=3 skipped=2 total=5 pass=3 fail=0 unsupported=0 parser=0 other=0' -and `
    $rows.Count -eq 6 -and $distinct.Count -eq 5) "last='$($r.Last)' rows=$($rows.Count) distinct=$($distinct.Count)"

# ---- 21. -Retry：只重跑点名的结论，被移走的行写进 results.tsv.bak-<时间> ----
# 超时取 10 秒：一段的用时里含 pwsh 启动的约 1 秒，取 2 秒时电脑一忙就会把正常的段判成超时，
# 这一组里只让 t-hang 一段命中超时。
$retryTimeout = @('-TimeoutSec', '10')
$retryDir = Join-Path $runTmp 'retry'
New-RunSuite $retryDir @(
  (New-RunRow 'S1' 't-ok'), (New-RunRow 'S1' 't-bad'), (New-RunRow 'S1' 't-crash'), (New-RunRow 'S1' 't-hang')
)
$retryWork = Join-Path $runTmp 'retry-work'
$r = Invoke-RunVconf (@('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $retryDir, '-WorkDir', $retryWork) + $retryTimeout)
Check 'run: first pass of the retry set' `
  ($r.Last -eq 'RUN-VCONF: DONE mode=decode ran=4 skipped=0 total=4 pass=1 fail=1 unsupported=0 parser=0 other=2') `
  "last='$($r.Last)'"
$r = Invoke-RunVconf (@('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $retryDir, '-WorkDir', $retryWork,
  '-Retry', 'crash,timeout') + $retryTimeout)
$backups = @(Get-ChildItem -LiteralPath $retryWork -Filter 'results.tsv.bak-*' -File)
$bakNames = @()
if ($backups.Count -eq 1) {
  $bakNames = @([IO.File]::ReadAllLines($backups[0].FullName, $utf8) | Select-Object -Skip 1 |
    ForEach-Object { ($_ -split "`t")[1] })
}
Check 'run: -Retry reruns only the named results and keeps a backup' `
  ($r.Last -eq 'RUN-VCONF: DONE mode=decode ran=2 skipped=2 total=4 pass=0 fail=0 unsupported=0 parser=0 other=2' -and `
    $backups.Count -eq 1 -and (@($bakNames | Sort-Object) -join '|') -eq 't-crash|t-hang') `
  "last='$($r.Last)' backups=$($backups.Count) names='$(@($bakNames) -join '|')'"
$rows = Read-ResultTable (Join-Path $retryWork 'results.tsv')
Check 'run: -Retry leaves one row per segment' `
  ($rows.Count -eq 5 -and @($rows | Select-Object -Skip 1 | ForEach-Object { $_[1] } | Sort-Object -Unique).Count -eq 4) `
  "rows=$($rows.Count)"

# ---- 22. 末行的计数：ok、bad、parser、unsup、crash 各一段 ----
$countDir = Join-Path $runTmp 'counts'
New-RunSuite $countDir @(
  (New-RunRow 'S1' 't-ok'), (New-RunRow 'S1' 't-bad' '-h264'), (New-RunRow 'S1' 't-parser' '-h264'),
  (New-RunRow 'S1' 't-unsup'), (New-RunRow 'S1' 't-crash')
)
$countWork = Join-Path $runTmp 'counts-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $countDir, '-WorkDir', $countWork)
Check 'run: final line counts every verdict' `
  ($r.Code -eq 0 -and $r.Last -eq 'RUN-VCONF: DONE mode=decode ran=5 skipped=0 total=5 pass=1 fail=1 unsupported=1 parser=1 other=1') `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 23. 清单读不进、-Exe 不存在与 -DryRun ----
$badDir = Join-Path $runTmp 'bad-manifest'
New-File (Join-Path $badDir 'suite.tsv') ("suite`tname`tgroup`tfile`tmd5`tmd5all`tformat`tnote`n" +
  "S1`tt-ok`t-hevc`tstreams\S1\t-ok.bit`t`t`tyuv420p`n")
$badWork = Join-Path $runTmp 'bad-manifest-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $badDir, '-WorkDir', $badWork)
Check 'run: a short manifest line fails with the file and the line' `
  ($r.Code -eq 1 -and $r.Last -match '^RUN-VCONF: FAIL \(' -and $r.Text -match 'bad-manifest\\suite\.tsv' -and `
    $r.Text -match 'line 2' -and $r.Text -match '7 field') "exit=$($r.Code) last='$($r.Last)'"
$noExe = Join-Path $runTmp 'no-such-vdecprobe.exe'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $noExe, '-SuiteDir', $scanDir, '-WorkDir', (Join-Path $runTmp 'no-exe-work'))
Check 'run: a missing exe fails with its path' `
  ($r.Code -eq 1 -and $r.Text -match 'no-such-vdecprobe\.exe' -and $r.Last -match '^RUN-VCONF: FAIL \(') `
  "exit=$($r.Code) last='$($r.Last)'"
$dryDir = Join-Path $runTmp 'dry'
New-RunSuite $dryDir @((New-RunRow 'S1' 't-ok-1'), (New-RunRow 'S1' 't-ok-2'), (New-RunRow 'S1' 't-ok-3'))
$dryWork = Join-Path $runTmp 'dry-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $dryDir, '-WorkDir', $dryWork, '-DryRun')
$printed = @($r.Lines | Where-Object { $_ -match '^\[[0-9]+/[0-9]+\] S1/t-ok-[0-9]: ' })
Check 'run: -DryRun prints one command per segment' `
  ($r.Code -eq 0 -and $printed.Count -eq 3 -and $printed[0] -match ' -file ' -and `
    $r.Last -eq 'RUN-VCONF: DRYRUN mode=decode total=3 skipped=0 (no process started, no results written)') `
  "exit=$($r.Code) printed=$($printed.Count) last='$($r.Last)'"
$refusedRoot = [IO.Path]::Combine('F:', 'refused-root')
$r = Invoke-RunVconf @('-Mode', 'scan', '-Exe', $fakeProbe, '-SuiteDir', $scanDir, '-Root', $refusedRoot, `
  '-WorkDir', (Join-Path $runTmp 'conflict-work'))
$wantConflict = "-SuiteDir '$scanDir' cannot be combined with -Root '$refusedRoot'"
Check 'run: -SuiteDir with -Root is refused with both values' `
  ($r.Code -eq 1 -and $r.Text.Contains('RUN-VCONF: FAIL (-SuiteDir') -and $r.Text.Contains($wantConflict)) `
  "exit=$($r.Code) last='$($r.Last)'"
Check 'run: -DryRun writes no results and starts nothing' `
  (-not (Test-Path -LiteralPath (Join-Path $dryWork 'results.tsv')) -and `
    -not (Test-Path -LiteralPath (Join-Path $dryWork 'logs'))) `
  "work='$dryWork'"

# ---- 23b. d3d11 方式：命令的拼法与 -ExtraArgs ----
# 一段 group=-h264、两项参照都有、obu 为空：参数依次 -h264 -file <路径> -via d3d11 -md5 <路径> -md5all <摘要>，
# 没有 -obu；同一份清单带 -ExtraArgs 时三项原样附在末尾（经 pwsh -File 传入的数组写法 '-anyadapter','-Luid','<LUID>'
# 到达时是一个带引号与逗号的字符串，脚本拆开）；不带时与上面逐字相同。
$d11Dir = Join-Path $runTmp 'd3d11'
New-RunSuite $d11Dir @((New-RunRow 'S1' 't-ok' '-h264' 'streams\S1\t-ok.bit.md5' $whole))
$d11Work = Join-Path $runTmp 'd3d11-work'
$r = Invoke-RunVconf @('-Mode', 'd3d11', '-Exe', $fakeProbe, '-SuiteDir', $d11Dir, '-WorkDir', $d11Work)
Check 'run: d3d11 final line and exit 0' `
  ($r.Code -eq 0 -and $r.Last -eq 'RUN-VCONF: DONE mode=d3d11 ran=1 skipped=0 total=1 pass=1 fail=0 unsupported=0 parser=0 other=0') `
  "exit=$($r.Code) last='$($r.Last)'"
$d11File = Join-Path $d11Dir 'streams\S1\t-ok.bit'
$wantArgs = "ARGS: -h264 -file $d11File -via d3d11 -md5 $d11File.md5 -md5all $whole"
Check 'run: d3d11 command line with both references and no -obu' ((Get-LogFirstLine $d11Work 'S1' 't-ok') -eq $wantArgs) `
  "got '$(Get-LogFirstLine $d11Work 'S1' 't-ok')' want '$wantArgs'"
$row = Find-ResultRow (Read-ResultTable (Join-Path $d11Work 'results.tsv')) 't-ok'
Check 'run: d3d11 row mode, result, frames and md5' `
  ((Get-Cell $row 2) -eq 'd3d11' -and (Get-Cell $row 3) -eq 'pass' -and (Get-Cell $row 4) -eq '48/48' -and `
    (Get-Cell $row 6) -eq "$whole/$whole") "row='$($row -join '|')'"
$d11ExtraWork = Join-Path $runTmp 'd3d11-extra-work'
$r = Invoke-RunVconf @('-Mode', 'd3d11', '-Exe', $fakeProbe, '-SuiteDir', $d11Dir, '-WorkDir', $d11ExtraWork,
  '-ExtraArgs', "'-anyadapter','-Luid','0x0:0x1'")
Check 'run: -ExtraArgs items are appended as they are' `
  ((Get-LogFirstLine $d11ExtraWork 'S1' 't-ok') -eq "$wantArgs -anyadapter -Luid 0x0:0x1") `
  "got '$(Get-LogFirstLine $d11ExtraWork 'S1' 't-ok')'"
# ---- 23c. d3d12 方式：命令的拼法（d3d12probe -via d3d12） ----
# 一段 group=-hevc、md5 为空、md5all 有、obu 为空：参数依次 -hevc -file <路径> -via d3d12 -md5all <摘要>；
# 带 -ExtraArgs '-Luid','<LUID>' 时原样附在末尾（电脑上用别的显卡）。
$d12Dir = Join-Path $runTmp 'd3d12'
New-RunSuite $d12Dir @((New-RunRow 'S1' 't-ok' '-hevc' '' $whole))
$d12Work = Join-Path $runTmp 'd3d12-work'
$r = Invoke-RunVconf @('-Mode', 'd3d12', '-Exe', $fakeProbe, '-SuiteDir', $d12Dir, '-WorkDir', $d12Work)
Check 'run: d3d12 final line and exit 0' `
  ($r.Code -eq 0 -and $r.Last -eq 'RUN-VCONF: DONE mode=d3d12 ran=1 skipped=0 total=1 pass=1 fail=0 unsupported=0 parser=0 other=0') `
  "exit=$($r.Code) last='$($r.Last)'"
$d12File = Join-Path $d12Dir 'streams\S1\t-ok.bit'
$wantD12 = "ARGS: -hevc -file $d12File -via d3d12 -md5all $whole"
Check 'run: d3d12 command line with -md5all only and no -obu' ((Get-LogFirstLine $d12Work 'S1' 't-ok') -eq $wantD12) `
  "got '$(Get-LogFirstLine $d12Work 'S1' 't-ok')' want '$wantD12'"
$row = Find-ResultRow (Read-ResultTable (Join-Path $d12Work 'results.tsv')) 't-ok'
Check 'run: d3d12 row mode and result' ((Get-Cell $row 2) -eq 'd3d12' -and (Get-Cell $row 3) -eq 'pass') `
  "row='$($row -join '|')'"
$d12ExtraWork = Join-Path $runTmp 'd3d12-extra-work'
$r = Invoke-RunVconf @('-Mode', 'd3d12', '-Exe', $fakeProbe, '-SuiteDir', $d12Dir, '-WorkDir', $d12ExtraWork,
  '-ExtraArgs', "'-Luid','0:1400c'")
Check 'run: d3d12 -ExtraArgs -Luid is appended as it is' `
  ((Get-LogFirstLine $d12ExtraWork 'S1' 't-ok') -eq "$wantD12 -Luid 0:1400c") `
  "got '$(Get-LogFirstLine $d12ExtraWork 'S1' 't-ok')'"
$decExtraWork = Join-Path $runTmp 'decode-extra-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $decDir, '-WorkDir', $decExtraWork)
Check 'run: without -ExtraArgs the decode arguments are unchanged' `
  ((Get-LogFirstLine $decExtraWork 'S1' 't-ok') -eq (Get-LogFirstLine $decWork 'S1' 't-ok')) `
  "got '$(Get-LogFirstLine $decExtraWork 'S1' 't-ok')'"

# ---- 24. 运行方式与命令模板的表：脚本里唯一写方式名的地方 ----
# 点源只加载表与函数（脚本末尾对点源有守卫），断言直接读表；每一行都要在下面有一项期望，
# 以后加了一行而没有加期望时这一项失败，说明那一种方式还没被自测覆盖。
. $runVconf -Mode 'decode' -Exe $fakeProbe -WorkDir $runTmp
$modeRows = @($script:ModeTable)
$modeNames = (@($modeRows | ForEach-Object { $_.Name }) -join '|')
Check 'run: the mode table holds the four modes' ($modeNames -eq 'scan|decode|d3d11|d3d12') "got '$modeNames'"
$tableFile = [IO.Path]::Combine('F:', 'suite with space', 'streams', 'S1', 't-ok.bit')
$tableMd5 = "$tableFile.md5"
$tableRef = [IO.Path]::Combine('F:', 'suite with space', 'refs', 'S1', 't-ok.yuv')
$tableWhole = 'cd7e815eb47e8138fec2185d4de84304'
$tableValues = @{ group = '-hevc'; file = $tableFile; obu = 'annexb'; ref = $tableRef; md5 = $tableMd5; md5all = $tableWhole }
$tableBare = @{ group = '-hevc'; file = $tableFile; obu = ''; ref = ''; md5 = ''; md5all = '' }
$modeExpect = @{
  scan = [pscustomobject]@{
    Prefix = 'CONF-SCAN'
    Frames = 'decode/output'
    FirstBad = ''
    Md5 = ''
    ArgsAll = @('-scan', '-hevc', '-file', $tableFile, '-obu', 'annexb')
    ArgsNone = @('-scan', '-hevc', '-file', $tableFile)
  }
  decode = [pscustomobject]@{
    Prefix = 'CONF'
    Frames = 'frames'
    FirstBad = 'first_bad'
    Md5 = 'md5'
    ArgsAll = @('-hevc', '-file', $tableFile, '-obu', 'annexb', '-yuvref', $tableRef, '-md5', $tableMd5, '-md5all', $tableWhole)
    ArgsNone = @('-hevc', '-file', $tableFile)
  }
  d3d11 = [pscustomobject]@{
    Prefix = 'CONF'
    Frames = 'frames'
    FirstBad = 'first_bad'
    Md5 = 'md5'
    ArgsAll = @('-hevc', '-file', $tableFile, '-obu', 'annexb', '-via', 'd3d11', '-md5', $tableMd5, '-md5all', $tableWhole)
    ArgsNone = @('-hevc', '-file', $tableFile, '-via', 'd3d11')
  }
  d3d12 = [pscustomobject]@{
    Prefix = 'CONF'
    Frames = 'frames'
    FirstBad = 'first_bad'
    Md5 = 'md5'
    ArgsAll = @('-hevc', '-file', $tableFile, '-obu', 'annexb', '-via', 'd3d12', '-md5', $tableMd5, '-md5all', $tableWhole)
    ArgsNone = @('-hevc', '-file', $tableFile, '-via', 'd3d12')
  }
}
foreach ($row in $modeRows) {
  $want = $modeExpect[$row.Name]
  Check "run: mode table row '$($row.Name)' is covered by this self test" ($null -ne $want) "row '$($row.Name)' has no expectation here"
  if ($null -eq $want) { continue }
  Check "run: mode table row '$($row.Name)' prefix and result columns" `
    ($row.Prefix -eq $want.Prefix -and ($row.Frames -join '/') -eq $want.Frames -and `
      ($row.FirstBad -join '/') -eq $want.FirstBad -and ($row.Md5 -join '/') -eq $want.Md5) `
    "prefix='$($row.Prefix)' frames='$($row.Frames -join '/')' first_bad='$($row.FirstBad -join '/')' md5='$($row.Md5 -join '/')'"
  $all = @(Get-ModeArgs $row $tableValues)
  Check "run: mode table row '$($row.Name)' args with every optional value" `
    (($all -join '|') -eq ($want.ArgsAll -join '|')) "got '$($all -join ' ')' want '$($want.ArgsAll -join ' ')'"
  $bare = @(Get-ModeArgs $row $tableBare)
  Check "run: mode table row '$($row.Name)' args without optional values" `
    (($bare -join '|') -eq ($want.ArgsNone -join '|')) "got '$($bare -join ' ')' want '$($want.ArgsNone -join ' ')'"
}
# 表里的每一行都要在前面各节的实跑里出现过（模式写在结果文件的 mode 列）。
$seenModes = @{}
# Read-ResultTable 返回的是一张表（调用方按行下标取），整个交给管道会把整张表当成一项跳过：
# 按行取第 3 列（mode）。
foreach ($tablePath in @((Join-Path $scanWork 'results.tsv'), (Join-Path $decWork 'results.tsv'),
    (Join-Path $d11Work 'results.tsv'), (Join-Path $d12Work 'results.tsv'))) {
  $table = Read-ResultTable $tablePath
  for ($i = 1; $i -lt $table.Count; $i++) { $seenModes[[string]$table[$i][2]] = $true }
}
foreach ($row in $modeRows) {
  Check "run: mode '$($row.Name)' was run end to end" ($seenModes.ContainsKey($row.Name)) `
    "results.tsv holds '$(@($seenModes.Keys) -join ',')'"
}

# ---- 25. -Mode 的取值不在表里：拒绝并列出表里有的方式名 ----
$r = Invoke-RunVconf @('-Mode', 'nosuch', '-Exe', $fakeProbe, '-SuiteDir', $scanDir, `
  '-WorkDir', (Join-Path $runTmp 'bad-mode-work'))
Check 'run: an unknown mode is refused with the modes in the table' `
  ($r.Code -eq 1 -and $r.Last -eq "RUN-VCONF: FAIL (-Mode has 'nosuch', expected one of scan, decode, d3d11, d3d12)") `
  "exit=$($r.Code) last='$($r.Last)'"
$r = Invoke-RunVconf @('-Mode', 'd3d13', '-Exe', $fakeProbe, '-SuiteDir', $scanDir, `
  '-WorkDir', (Join-Path $runTmp 'bad-mode-d3d13-work'))
Check 'run: mode d3d13 is refused with scan, decode, d3d11, d3d12 listed' `
  ($r.Code -eq 1 -and $r.Last -eq "RUN-VCONF: FAIL (-Mode has 'd3d13', expected one of scan, decode, d3d11, d3d12)") `
  "exit=$($r.Code) last='$($r.Last)'"
# d3d11 一行带 obu：-obu 在参数里的位置与 decode 一行相同（紧跟 -file 与路径）
$obuValues = @{ group = '-av1'; file = $tableFile; obu = 'annexb'; ref = ''; md5 = ''; md5all = '' }
$decRow = @($modeRows | Where-Object { $_.Name -eq 'decode' })[0]
$d11Row = @($modeRows | Where-Object { $_.Name -eq 'd3d11' })[0]
$decObu = @(Get-ModeArgs $decRow $obuValues)
$d11Obu = @(Get-ModeArgs $d11Row $obuValues)
Check 'run: d3d11 puts -obu annexb where decode puts it' `
  ([Array]::IndexOf($d11Obu, '-obu') -eq [Array]::IndexOf($decObu, '-obu') -and [Array]::IndexOf($d11Obu, '-obu') -eq 3 -and `
    $d11Obu[4] -eq 'annexb') "decode '$($decObu -join ' ')' d3d11 '$($d11Obu -join ' ')'"
# d3d12 一行带 obu=section5：-obu 的位置与 decode、d3d11 两行相同
$s5Values = @{ group = '-av1'; file = $tableFile; obu = 'section5'; ref = ''; md5 = ''; md5all = '' }
$d12Row = @($modeRows | Where-Object { $_.Name -eq 'd3d12' })[0]
$decS5 = @(Get-ModeArgs $decRow $s5Values)
$d11S5 = @(Get-ModeArgs $d11Row $s5Values)
$d12S5 = @(Get-ModeArgs $d12Row $s5Values)
Check 'run: d3d12 puts -obu section5 where decode and d3d11 put it' `
  ([Array]::IndexOf($d12S5, '-obu') -eq [Array]::IndexOf($decS5, '-obu') -and `
    [Array]::IndexOf($d12S5, '-obu') -eq [Array]::IndexOf($d11S5, '-obu') -and $d12S5[4] -eq 'section5') `
  "decode '$($decS5 -join ' ')' d3d11 '$($d11S5 -join ' ')' d3d12 '$($d12S5 -join ' ')'"

# ---- 26. compare-vconf.ps1 的输入：三份样本与几个读报告的小工具 ----
$compareScript = Join-Path $vconf 'compare-vconf.ps1'
$expectSample = Join-Path $here 'expect-sample.txt'
$resultsSample = Join-Path $here 'results-sample.tsv'
$previousSample = Join-Path $here 'results-previous.tsv'
$cmpTmp = Join-Path $tmp 'compare'

# 跑一次比对脚本：收全部输出，取最后一条非空行（末行就是结论）。
function Invoke-CmpVconf([string[]]$Arguments) {
  $out = & $pwsh -NoProfile -File $compareScript @Arguments 2>&1
  $code = $LASTEXITCODE
  $lines = @($out | ForEach-Object { "$_" })
  $last = ''
  foreach ($line in $lines) { if ($line.Trim() -ne '') { $last = $line } }
  return [pscustomobject]@{ Code = $code; Lines = $lines; Text = ($lines -join "`n"); Last = $last }
}

# 报告里「<类名>: <个数>」那一行的个数。类名不在报告里时返回 -1。
function Get-ClassCount($Result, [string]$Class) {
  foreach ($line in $Result.Lines) {
    if ($line -match ('^' + [regex]::Escape($Class) + ': ([0-9]+)$')) { return [int]$Matches[1] }
  }
  return -1
}

# 某一类下面逐段列出的行：从「<类名>: <个数>」之后起，到下一个类名行为止，只取以两个空格开头的行。
function Get-ClassRows($Result, [string]$Class) {
  $rows = [Collections.Generic.List[string]]::new()
  $inside = $false
  foreach ($line in $Result.Lines) {
    if ($line -match '^[a-z]+: [0-9]+$') { $inside = $line.StartsWith(($Class + ': ')); continue }
    if ($inside -and $line.StartsWith('  ')) { $rows.Add($line) }
  }
  return , $rows.ToArray()
}

# 报告里倒数第二行「summary: …」某一项的个数。
function Get-SummaryValue($Result, [string]$Key) {
  foreach ($line in $Result.Lines) {
    if (-not $line.StartsWith('summary: ')) { continue }
    if ($line -match ('(?:^| )' + [regex]::Escape($Key) + '=([0-9]+)')) { return [int]$Matches[1] }
  }
  return -1
}

# 从样本结果文件里取几段写成一个小结果文件（首行照抄）：用例要的是样本里真实的那几行，不另造数据。
function Select-ResultRows([string]$OutPath, [string[]]$Names) {
  $lines = [IO.File]::ReadAllLines($resultsSample, $utf8)
  $keep = [Collections.Generic.List[string]]::new()
  $keep.Add($lines[0].TrimEnd("`r"))
  for ($i = 1; $i -lt $lines.Count; $i++) {
    $text = $lines[$i].TrimEnd("`r")
    if ($text.Trim() -eq '') { continue }
    if ($Names -ccontains $text.Split("`t")[1]) { $keep.Add($text) }
  }
  New-File $OutPath (($keep -join "`n") + "`n")
}

# ---- 27. 全表：七类的个数、逐段的行形、末行与退出码 ----
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $expectSample, '-Previous', $previousSample)
$classText = @($r.Lines | Where-Object { $_ -match '^[a-z]+: [0-9]+$' }) -join '|'
Check 'compare: the seven classes come in the report order' `
  ($classText -eq 'regress: 1|unique: 2|changed: 1|known: 3|stale: 1|noref: 1|notrun: 1') "got '$classText'"
Check 'compare: the header names both files and the row counts' `
  ($r.Text.Contains('compare: results=') -and $r.Text.Contains('compare: expect=') -and
    $r.Text.Contains('compare: previous=') -and $r.Text.Contains('compare: rows=11 expect=7 previous=2')) `
  "report='$($r.Lines[0..3] -join ' / ')'"
$summary = @($r.Lines | Where-Object { $_ -match '^summary: ' }) -join ''
Check 'compare: the summary counts every class' `
  ($summary -eq 'summary: pass=2 known=3 stale=1 noref=1 notrun=1 regress=1 unique=2 changed=1') "got '$summary'"
Check 'compare: final line and exit 2' `
  ($r.Code -eq 2 -and $r.Last -eq 'COMPARE-VCONF: FAIL (4 unexpected: regress=1 unique=2 changed=1)') `
  "exit=$($r.Code) last='$($r.Last)'"
$rowsRegress = Get-ClassRows $r 'regress'
Check 'compare: regress lists S/e with the reason of the row' `
  (($rowsRegress -join '|') -eq '  S/e decode fail frame 0: md5 mismatch, got 00000000000000000000000000000000, want 11111111111111111111111111111111') `
  "got '$($rowsRegress -join '|')'"
$rowsUnique = Get-ClassRows $r 'unique'
Check 'compare: unique lists S/f and S/g' `
  (($rowsUnique -join '|') -eq ('  S/f decode fail frame 1: md5 mismatch, got 22222222222222222222222222222222, want 33333333333333333333333333333333|' +
    '  S/g decode timeout no result line within 300 s; process tree killed')) "got '$($rowsUnique -join '|')'"
$rowsChanged = Get-ClassRows $r 'changed'
Check 'compare: changed carries the expected word and the reason' `
  (($rowsChanged -join '|') -eq ('  S/d decode fail [expected parser] frame 3: md5 mismatch, got 5ad4d8c9b3b0f0f0a1a2a3a4a5a6a7a8, ' +
    'want 1b1b1b1b1b1b1b1b1b1b1b1b1b1b1b1')) "got '$($rowsChanged -join '|')'"
$rowsStale = Get-ClassRows $r 'stale'
Check 'compare: stale lists S/b, which passed, with the expected word' `
  (($rowsStale -join '|') -eq '  S/b decode pass [expected parser]') "got '$($rowsStale -join '|')'"
$rowsNoref = Get-ClassRows $r 'noref'
Check 'compare: noref lists S/h, which decoded without a reference' `
  (($rowsNoref -join '|') -eq '  S/h decode decoded no reference given') "got '$($rowsNoref -join '|')'"
$rowsNotrun = Get-ClassRows $r 'notrun'
Check 'compare: notrun lists S/z, which has no result row' `
  (($rowsNotrun -join '|') -eq '  S/z - notrun [expected unsupported] no result row') "got '$($rowsNotrun -join '|')'"
Check 'compare: known is counted but not listed without -ShowKnown' `
  ((Get-ClassCount $r 'known') -eq 3 -and (Get-ClassRows $r 'known').Count -eq 0) `
  "known=$(Get-ClassCount $r 'known') rows=$((Get-ClassRows $r 'known').Count)"
$scanPass = @($r.Lines | Where-Object { $_.Contains('S/i ') })
Check 'compare: a scan row that passes against an expect fail is no stale' `
  ($scanPass.Count -eq 0 -and (Get-SummaryValue $r 'pass') -eq 2) "rows='$($scanPass -join '|')' pass=$(Get-SummaryValue $r 'pass')"

# ---- 28. -ShowKnown：known 逐段列出，其余各类与末行不变 ----
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $expectSample, '-Previous', $previousSample, '-ShowKnown')
$rowsKnown = Get-ClassRows $r 'known'
Check 'compare: -ShowKnown lists the three known segments' `
  (($rowsKnown -join '|') -eq ('  S/c decode parser [expected parser] slice_header=4338 at decode index 0 (parser code 5)|' +
    '  S/j scan unsupported [expected unsupported] layout refused height=8440 (SIZE_MAX)|' +
    '  S/k decode fail [expected fail] frame 5: md5 mismatch, got 44444444444444444444444444444444, want 55555555555555555555555555555555')) `
  "got '$($rowsKnown -join '|')'"
Check 'compare: -ShowKnown leaves the counts and the final line alone' `
  ($r.Code -eq 2 -and (Get-ClassCount $r 'known') -eq 3 -and
    $r.Last -eq 'COMPARE-VCONF: FAIL (4 unexpected: regress=1 unique=2 changed=1)') `
  "exit=$($r.Code) known=$(Get-ClassCount $r 'known') last='$($r.Last)'"

# ---- 29. 不给 -Previous：没有一段是 regress，S/e 改归 unique ----
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $expectSample)
Check 'compare: without -Previous nothing counts as regress' `
  ($r.Code -eq 2 -and (Get-ClassCount $r 'regress') -eq 0 -and (Get-SummaryValue $r 'unique') -eq 3 -and
    $r.Last -eq 'COMPARE-VCONF: FAIL (4 unexpected: regress=0 unique=3 changed=1)') `
  "exit=$($r.Code) regress=$(Get-ClassCount $r 'regress') last='$($r.Last)'"
$uniqueRows = Get-ClassRows $r 'unique'
$uniqueE = @($uniqueRows | Where-Object { $_.StartsWith('  S/e ') })
Check 'compare: without -Previous S/e is unique' ($uniqueE.Count -eq 1) "rows='$($uniqueE -join '|')'"

# ---- 30. 全部符合预期：只剩 known，末行 OK、退出码 0，没跑的登记项列在 notrun ----
$expectedOnly = Join-Path $cmpTmp 'results-expected.tsv'
Select-ResultRows $expectedOnly @('a', 'c', 'j', 'k')
$r = Invoke-CmpVconf @('-Results', $expectedOnly, '-Expect', $expectSample)
Check 'compare: results that match the expect file pass with exit 0' `
  ($r.Code -eq 0 -and $r.Last -eq 'COMPARE-VCONF: OK (no unexpected results)' -and
    (Get-SummaryValue $r 'known') -eq 3) "exit=$($r.Code) last='$($r.Last)'"
$notrunRows = Get-ClassRows $r 'notrun'
$notrunNames = @($notrunRows | ForEach-Object { $_.Trim().Split(' ')[0] })
Check 'compare: the expect lines without a result row are notrun' `
  ((Get-ClassCount $r 'notrun') -eq 4 -and ($notrunNames -join ',') -eq 'S/b,S/d,S/i,S/z') `
  "notrun=$(Get-ClassCount $r 'notrun') names='$($notrunNames -join ',')'"

# ---- 31. stale 不影响退出码：只取 S/a 与 S/b，末行 OK、退出码 0 ----
$staleOnly = Join-Path $cmpTmp 'results-stale.tsv'
Select-ResultRows $staleOnly @('a', 'b')
$r = Invoke-CmpVconf @('-Results', $staleOnly, '-Expect', $expectSample)
Check 'compare: stale does not affect the exit code' `
  ($r.Code -eq 0 -and (Get-ClassCount $r 'stale') -eq 1 -and
    $r.Last -eq 'COMPARE-VCONF: OK (no unexpected results)') `
  "exit=$($r.Code) stale=$(Get-ClassCount $r 'stale') last='$($r.Last)'"

# ---- 32. 清单的三种行形错：结论词不在六种内、同一段两行、一行只有段名 ----
$badWordExpect = Join-Path $cmpTmp 'expect-pass-word.txt'
New-File $badWordExpect ("# 结论词写成了 pass`nS/a`tparser`nS/b`tpass`n")
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $badWordExpect)
Check 'compare: an expect word outside the six fails with the file and the line' `
  ($r.Code -eq 1 -and $r.Last -match '^COMPARE-VCONF: FAIL \(' -and
    $r.Text.Contains('expect-pass-word.txt line 3') -and $r.Text.Contains("has result 'pass'")) `
  "exit=$($r.Code) last='$($r.Last)'"
$dupExpect = Join-Path $cmpTmp 'expect-dup.txt'
New-File $dupExpect ("S/a`tparser`nS/b`tparser`nS/a`tfail`n")
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $dupExpect)
Check 'compare: one segment on two expect lines fails with both lines' `
  ($r.Code -eq 1 -and $r.Text.Contains('expect-dup.txt line 3') -and
    $r.Text.Contains("repeats segment 'S/a'") -and $r.Text.Contains('already at line 1')) `
  "exit=$($r.Code) last='$($r.Last)'"
$shortExpect = Join-Path $cmpTmp 'expect-short.txt'
New-File $shortExpect ("S/a`tparser`nS/b`n")
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $shortExpect)
Check 'compare: an expect line with only a segment fails with the line' `
  ($r.Code -eq 1 -and $r.Text.Contains('expect-short.txt line 2') -and
    $r.Text.Contains("is not '<suite>/<name> <result>'")) "exit=$($r.Code) last='$($r.Last)'"

# ---- 33. 结果文件的两种行形错：缺 result 列、某行的列数不对 ----
$noResultColumn = Join-Path $cmpTmp 'results-noresult.tsv'
New-File $noResultColumn ("suite`tname`tmode`tframes`tfirst_bad`tmd5`tseconds`texit`treason`n" +
  "S`ta`tdecode`t48/48`t-`t-`t0.100`t0`t-`n")
$r = Invoke-CmpVconf @('-Results', $noResultColumn, '-Expect', $expectSample)
Check 'compare: a results file without the result column fails at line 1' `
  ($r.Code -eq 1 -and $r.Text.Contains('results-noresult.tsv line 1') -and
    $r.Text.Contains("no 'result' column")) "exit=$($r.Code) last='$($r.Last)'"
$shortRow = Join-Path $cmpTmp 'results-shortrow.tsv'
New-File $shortRow ("suite`tname`tmode`tresult`tframes`tfirst_bad`tmd5`tseconds`texit`treason`n" +
  "S`ta`tdecode`tpass`t48/48`n")
$r = Invoke-CmpVconf @('-Results', $shortRow, '-Expect', $expectSample)
Check 'compare: a results row with the wrong field count fails with the line' `
  ($r.Code -eq 1 -and $r.Text.Contains('results-shortrow.tsv line 2') -and
    $r.Text.Contains('has 5 field(s), expected 10')) "exit=$($r.Code) last='$($r.Last)'"

# ---- 34. 预期清单不在：报错并写出路径，不当成空清单 ----
$noExpect = Join-Path $cmpTmp 'no-such-expect.txt'
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $noExpect)
Check 'compare: a missing expect file fails with its path' `
  ($r.Code -eq 1 -and $r.Text.Contains('no-such-expect.txt') -and $r.Text.Contains('not found')) `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 35. 注释与行尾：清单带 # 行、行尾注释、CRLF，段名与结论之间有空格也有制表符 ----
$crlfExpect = Join-Path $cmpTmp 'expect-crlf.txt'
New-File $crlfExpect ("# 头部注释：清单可以带注释`r`n`r`nS/b`tparser`t# 行尾注释`r`nS/c parser`r`nS/d  parser  `r`n" +
  "S/i`tfail`r`nS/j`tunsupported`r`nS/k`tfail`r`nS/z`tunsupported`r`n")
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $crlfExpect, '-Previous', $previousSample)
Check 'compare: comments, CRLF and space separators change nothing' `
  ((Get-SummaryValue $r 'pass') -eq 2 -and (Get-SummaryValue $r 'stale') -eq 1 -and
    (Get-SummaryValue $r 'notrun') -eq 1 -and (Get-SummaryValue $r 'known') -eq 3 -and
    $r.Last -eq 'COMPARE-VCONF: FAIL (4 unexpected: regress=1 unique=2 changed=1)') `
  "pass=$(Get-SummaryValue $r 'pass') stale=$(Get-SummaryValue $r 'stale') last='$($r.Last)'"

# ---- 36. -Report：另存的报告与屏幕输出逐行相同 ----
$reportPath = Join-Path $cmpTmp 'report.txt'
$r = Invoke-CmpVconf @('-Results', $resultsSample, '-Expect', $expectSample, '-Previous', $previousSample, '-Report', $reportPath)
$reportText = if (Test-Path -LiteralPath $reportPath -PathType Leaf) {
  [IO.File]::ReadAllText($reportPath, $utf8)
} else {
  ''
}
$reportLines = @($reportText -split "`r?`n" | Where-Object { $_ -ne '' })
Check 'compare: -Report writes the same report as the screen' `
  ($r.Code -eq 2 -and ($reportLines -join "`n") -eq $r.Text) `
  "exit=$($r.Code) file='$(Test-Path -LiteralPath $reportPath)' lines=$($reportLines.Count)/$($r.Lines.Count)"

# ---- 37. path 布局：file 列是 <Root>\<input_file>（反斜杠），不在的那一条记 missing ----
New-File (Join-Path $ext 'path\top\sub\a.obu') 'OBU-path-a'
New-SuiteDefinition (Join-Path $defs 's-path.json') 'S-PATH' @(
  (New-Vector 'p1' 'top/sub/a.obu'),
  (New-Vector 'p2' 'top/sub/b.obu')
)
$srcPath = Join-Path $tmp 'src-path.psd1'
New-SourcesFile $srcPath @((New-Source 'S-PATH' 's-path.json' '-av1' 'path' 'path' $false $true -Obu 'annexb'))
$out = Join-Path $tmp 'out-path'
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcPath, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
$got = @($rows | Select-Object -Skip 1 | ForEach-Object { "$($_[3])/$($_[7])" })
Check 'suite: path layout writes the input file with backslashes and notes the missing one' `
  (($got -join '|') -eq 'path\top\sub\a.obu/|path\top\sub\b.obu/missing') "got '$($got -join '|')'"
Check 'suite: path layout final line and exit 2' `
  ($r.Code -eq 2 -and $r.Last -eq 'NEW-VCONF-SUITE: INCOMPLETE suites=1 entries=2 missing=1 ambiguous=0 nomd5=0 framemd5=0') `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 38. obu 列：来源表写了 Obu 的照抄，没写的留空 ----
$srcObu = Join-Path $tmp 'src-obu.psd1'
New-SourcesFile $srcObu @(
  (New-Source 'S-FLAT' 's-flat.json' '-vp9' 'flat' 'flat' $true $true -Obu 'annexb'),
  (New-Source 'S-TREE' 's-tree.json' '-h264' 'tree' 'tree' $false $true -OmitObu)
)
$out = Join-Path $tmp 'out-obu'
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcObu, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
$flatObu = @($rows | Select-Object -Skip 1 | Where-Object { $_[0] -eq 'S-FLAT' } | ForEach-Object { $_[8] })
$treeObu = @($rows | Select-Object -Skip 1 | Where-Object { $_[0] -eq 'S-TREE' } | ForEach-Object { $_[8] })
Check 'suite: obu column takes the Obu of the sources item' `
  ($r.Code -eq 0 -and ($flatObu -join '|') -eq 'annexb|annexb|annexb') `
  "exit=$($r.Code) got '$($flatObu -join '|')'"
Check 'suite: obu column is empty when the sources item has no Obu' `
  (($treeObu -join '|') -eq '||') "got '$($treeObu -join '|')'"

# ---- 39. 来源表的字段校验：Layout 可以写 path，Obu 可缺省，取值不对时报出项号与取值 ----
New-File (Join-Path $ext 'path2\a\b\c.obu') 'OBU-path2-c'
New-SuiteDefinition (Join-Path $defs 's-path2.json') 'S-PATH2' @((New-Vector 'q1' 'a/b/c.obu'))
$srcFields = Join-Path $tmp 'src-fields.psd1'
New-SourcesFile $srcFields @(
  (New-Source 'S-PATH2' 's-path2.json' '-av1' 'path2' 'path' $false $true -Obu 'annexb'),
  (New-Source 'S-FLAT' 's-flat.json' '-vp9' 'flat' 'flat' $true $true -OmitObu)
)
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcFields, '-OutDir', (Join-Path $tmp 'out-fields'))
Check 'suite: Layout path and Obu annexb pass the source check' `
  ($r.Code -eq 0 -and $r.Last -eq 'NEW-VCONF-SUITE: OK suites=2 entries=4 missing=0 ambiguous=0 nomd5=1 framemd5=2') `
  "exit=$($r.Code) last='$($r.Last)'"
$srcBogus = Join-Path $tmp 'src-bogus.psd1'
New-SourcesFile $srcBogus @(
  (New-Source 'S-FLAT' 's-flat.json' '-vp9' 'flat' 'flat' $true $true -Obu 'annexb'),
  (New-Source 'S-PATH2' 's-path2.json' '-av1' 'path2' 'path' $false $true -Obu 'bogus')
)
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcBogus, '-OutDir', (Join-Path $tmp 'out-bogus'))
Check 'suite: a bad Obu value fails with the item number and the value' `
  ($r.Code -eq 1 -and $r.Last -match "^NEW-VCONF-SUITE: FAIL \(sources file .+ item 2 field 'Obu' has 'bogus', expected empty, annexb or section5\)$") `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 40. -Suite 按逗号拆：经 pwsh -File 传进来的一个字符串 ----
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcBoth, '-Suite', 'S-FLAT,S-TREE', '-OutDir', (Join-Path $tmp 'out-comma'))
$rows = Get-SuiteRows (Join-Path $tmp 'out-comma\suite.tsv')
Check 'suite: -Suite takes a comma separated list' `
  ($r.Code -eq 0 -and $rows.Count -eq 7 -and `
    $r.Last -eq 'NEW-VCONF-SUITE: OK suites=2 entries=6 missing=0 ambiguous=0 nomd5=1 framemd5=2') `
  "exit=$($r.Code) rows=$($rows.Count) last='$($r.Last)'"

# ---- 41. 错误套件：上游 result 是空串，来源表 WholeMd5 为假，不报错、md5all 列留空 ----
New-SuiteDefinition (Join-Path $defs 's-err.json') 'S-ERR' @(
  (New-Vector 'e1' 'a.ivf' 'yuv420p' ''),
  (New-Vector 'e2' 'b.webm' 'yuv420p10le' '')
)
$srcErr = Join-Path $tmp 'src-err.psd1'
New-SourcesFile $srcErr @((New-Source 'S-ERR' 's-err.json' '-av1' 'flat' 'flat' $false $false))
$out = Join-Path $tmp 'out-err'
$r = Invoke-Vconf @('-ExtSrc', $ext, '-Sources', $srcErr, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
$gotAll = @($rows | Select-Object -Skip 1 | ForEach-Object { $_[5] })
Check 'suite: an empty result with WholeMd5 false is accepted' `
  ($r.Code -eq 0 -and $r.Last -eq 'NEW-VCONF-SUITE: OK suites=1 entries=2 missing=0 ambiguous=0 nomd5=0 framemd5=0') `
  "exit=$($r.Code) last='$($r.Last)'"
Check 'suite: an empty result leaves the md5all column empty' (($gotAll -join '|') -eq '|') "got '$($gotAll -join '|')'"

# ---- 42. 命令模板的 -obu：九列清单，obu 为 annexb 与空各一段，扫描与解码两种方式 ----
$obuDir = Join-Path $runTmp 'obu'
New-RunSuite $obuDir @(
  (New-RunRow 'S1' 't-ok-annexb' -Group '-av1' -Obu 'annexb'),
  (New-RunRow 'S1' 't-ok-plain' -Group '-av1')
) -ObuColumn
$obuFile = Join-Path $obuDir 'streams\S1\t-ok-annexb.bit'
$plainFile = Join-Path $obuDir 'streams\S1\t-ok-plain.bit'
$obuWork = Join-Path $runTmp 'obu-work'
$r = Invoke-RunVconf @('-Mode', 'scan', '-Exe', $fakeProbe, '-SuiteDir', $obuDir, '-WorkDir', $obuWork)
Check 'run: -obu annexb comes after -file when scanning' `
  ($r.Code -eq 0 -and (Get-LogFirstLine $obuWork 'S1' 't-ok-annexb') -eq "ARGS: -scan -av1 -file $obuFile -obu annexb") `
  "exit=$($r.Code) got '$(Get-LogFirstLine $obuWork 'S1' 't-ok-annexb')'"
Check 'run: no -obu when the obu column is empty when scanning' `
  ((Get-LogFirstLine $obuWork 'S1' 't-ok-plain') -eq "ARGS: -scan -av1 -file $plainFile") `
  "got '$(Get-LogFirstLine $obuWork 'S1' 't-ok-plain')'"
$obuDecWork = Join-Path $runTmp 'obu-decode-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $obuDir, '-WorkDir', $obuDecWork)
Check 'run: -obu annexb comes after -file when decoding' `
  ($r.Code -eq 0 -and (Get-LogFirstLine $obuDecWork 'S1' 't-ok-annexb') -eq "ARGS: -av1 -file $obuFile -obu annexb") `
  "exit=$($r.Code) got '$(Get-LogFirstLine $obuDecWork 'S1' 't-ok-annexb')'"
Check 'run: no -obu when the obu column is empty when decoding' `
  ((Get-LogFirstLine $obuDecWork 'S1' 't-ok-plain') -eq "ARGS: -av1 -file $plainFile") `
  "got '$(Get-LogFirstLine $obuDecWork 'S1' 't-ok-plain')'"

# ---- 43. 旧清单：没有 obu 列的八列 suite.tsv 照常运行，参数里没有 -obu ----
$oldDir = Join-Path $runTmp 'old-manifest'
New-RunSuite $oldDir @((New-RunRow 'S1' 't-ok-old' -Group '-av1'))
$oldWork = Join-Path $runTmp 'old-manifest-work'
$r = Invoke-RunVconf @('-Mode', 'scan', '-Exe', $fakeProbe, '-SuiteDir', $oldDir, '-WorkDir', $oldWork)
$oldFile = Join-Path $oldDir 'streams\S1\t-ok-old.bit'
Check 'run: the old eight column manifest runs without -obu' `
  ($r.Code -eq 0 -and (Get-LogFirstLine $oldWork 'S1' 't-ok-old') -eq "ARGS: -scan -av1 -file $oldFile" -and
    $r.Last -eq 'RUN-VCONF: DONE mode=scan ran=1 skipped=0 total=1 pass=1 fail=0 unsupported=0 parser=0 other=0') `
  "exit=$($r.Code) args='$(Get-LogFirstLine $oldWork 'S1' 't-ok-old')' last='$($r.Last)'"

# ---- 44. 真实输入：Argon profile 0 的四个套件 ----
# 段名在套件之间重复（test27 同在 CORE 与 NON-ANNEX-B），核对的键是 <Suite>/<name>。
if (Test-Path -LiteralPath $realExtSrc -PathType Container) {
  $out = Join-Path $tmp 'out-argon'
  $argonSuites = 'AV1-ARGON-PROFILE0-CORE-ANNEX-B,AV1-ARGON-PROFILE0-NON-ANNEX-B,AV1-ARGON-PROFILE0-STRESS-ANNEX-B,AV1-ARGON-PROFILE0-ERROR-NON-ANNEX-B'
  $r = Invoke-Vconf @('-ExtSrc', $realExtSrc, '-Suite', $argonSuites, '-OutDir', $out)
  Check 'suite: Argon four suites final line and exit 0' `
    ($r.Code -eq 0 -and $r.Last -eq 'NEW-VCONF-SUITE: OK suites=4 entries=1087 missing=0 ambiguous=0 nomd5=0 framemd5=0') `
    "exit=$($r.Code) last='$($r.Last)'"
  $rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
  Check 'suite: Argon four suites write 1088 lines' ($rows.Count -eq 1088) "got $($rows.Count)"
  $core = $null
  $nonAnnex = $null
  $errorRows = 0
  $errorBad = [Collections.Generic.List[string]]::new()
  $obuBad = [Collections.Generic.List[string]]::new()
  for ($i = 1; $i -lt $rows.Count; $i++) {
    $row = $rows[$i]
    $key = "$($row[0])/$($row[1])"
    if ($key -eq 'AV1-ARGON-PROFILE0-CORE-ANNEX-B/test27') { $core = $row }
    if ($key -eq 'AV1-ARGON-PROFILE0-NON-ANNEX-B/test27') { $nonAnnex = $row }
    if ($row[0] -eq 'AV1-ARGON-PROFILE0-ERROR-NON-ANNEX-B') {
      $errorRows++
      if ($row[5] -ne '') { $errorBad.Add("$($row[1])='$($row[5])'") }
    }
    # obu 列的取值与套件的封装一致：两个附录 B 套件给 annexb，两个低开销格式套件给 section5。
    $wantObu = if ($row[0].EndsWith('NON-ANNEX-B')) { 'section5' } else { 'annexb' }
    if ($row[8] -ne $wantObu) { $obuBad.Add("$key='$($row[8])'") }
  }
  Check 'suite: Argon CORE test27 keeps its path, whole md5 and annexb flag' `
    ($null -ne $core -and $core[3].EndsWith('\profile0_core_special\streams\test27.obu') -and
      $core[5] -eq '120b734da9eb324079ef68ff9b396d6e' -and $core[8] -eq 'annexb') `
    "row='$($core -join '|')'"
  Check 'suite: Argon NON-ANNEX-B test27 has its own whole md5 and the section5 flag' `
    ($null -ne $nonAnnex -and $nonAnnex[3].EndsWith('\profile0_not_annexb_special\streams\test27.obu') -and
      $nonAnnex[5] -eq 'cfce47102c6a44ea5568a8482d2f6c4f' -and $nonAnnex[8] -eq 'section5') `
    "row='$($nonAnnex -join '|')'"
  Check 'suite: Argon error suite has 114 rows and no whole md5' `
    ($errorRows -eq 114 -and $errorBad.Count -eq 0) `
    "rows=$errorRows bad=$($errorBad.Count) first='$(@($errorBad | Select-Object -First 3) -join ', ')'"
  Check 'suite: every Argon row carries the obu of its suite' ($obuBad.Count -eq 0) `
    "bad=$($obuBad.Count) first='$(@($obuBad | Select-Object -First 3) -join ', ')'"
} else {
  Check 'suite: ext-src present for the Argon suites' $false $realExtSrc
}

# ---- 45. iso 布局：.gz 解出的件按 source 找，Root 是数组时按次序找 ----
# 一棵独立的假 ext-src：两个 Root，解出的件只在第二个下面。
$isoExt = Join-Path $tmp 'ext-iso'
$isoPrefix = 'https://example.invalid/std/'
New-File (Join-Path $isoExt 'isoA\placeholder.txt') 'A'
New-File (Join-Path $isoExt 'isoB\Video\gz\one.bits') 'M2V-iso-one'
New-SuiteDefinition (Join-Path $isoExt 'fluster\test_suites\s-iso.json') 'S-ISO' @(
  (New-Vector 'one' 'one.bits' 'yuv420p' '' "$($isoPrefix)Video/gz/one.bits.gz")
)
$srcIso = Join-Path $tmp 'src-iso.psd1'
New-SourcesFile $srcIso @((New-Source 'S-ISO' 's-iso.json' '-mpeg2' @('isoA', 'isoB') 'iso' $false $false `
      -SrcPrefix $isoPrefix -Ext '.m2v'))
$out = Join-Path $tmp 'out-iso'
$r = Invoke-Vconf @('-ExtSrc', $isoExt, '-Sources', $srcIso, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
$row = Find-SuiteRow $rows 'one'
Check 'suite: iso layout finds the unpacked .gz under the second root' `
  ($r.Code -eq 0 -and $null -ne $row -and $row[3] -eq 'isoB\Video\gz\one.bits' -and $row[7] -eq '') `
  "exit=$($r.Code) row='$($row -join '|')'"
Check 'suite: iso layout final line and exit 0' `
  ($r.Last -eq 'NEW-VCONF-SUITE: OK suites=1 entries=1 missing=0 ambiguous=0 nomd5=0 framemd5=0') `
  "last='$($r.Last)'"

# ---- 46. iso 布局：包按 input_file 的末段找，两个同名时 ambiguous ----
# 第一个包目录下只有一个 two.cmp；第二个包目录下有两个 three.cmp（两个子目录各一个）。
$isoPkg = Join-Path $tmp 'ext-iso-pkg'
New-File (Join-Path $isoPkg 'isoA\placeholder.txt') 'A'
New-File (Join-Path $isoPkg 'isoA\pkg\pkgA\pkgA\two.cmp') 'M4V-pkg-two'
New-File (Join-Path $isoPkg 'isoA\pkg\pkgB\x\three.cmp') 'M4V-pkg-three-1'
New-File (Join-Path $isoPkg 'isoA\pkg\pkgB\y\three.cmp') 'M4V-pkg-three-2'
New-SuiteDefinition (Join-Path $isoPkg 'fluster\test_suites\s-isopkg.json') 'S-ISOPKG' @(
  (New-Vector 'two' 'pkgA/two.cmp' 'yuv420p' '' "$($isoPrefix)pkg/pkgA.tgz"),
  (New-Vector 'three' 'pkgB/three.cmp' 'yuv420p' '' "$($isoPrefix)pkg/pkgB.zip")
)
$srcIsoPkg = Join-Path $tmp 'src-isopkg.psd1'
New-SourcesFile $srcIsoPkg @((New-Source 'S-ISOPKG' 's-isopkg.json' '-mpeg4' 'isoA' 'iso' $false $false `
      -SrcPrefix $isoPrefix -Ext '.m4v'))
$out = Join-Path $tmp 'out-isopkg'
$r = Invoke-Vconf @('-ExtSrc', $isoPkg, '-Sources', $srcIsoPkg, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
$rowTwo = Find-SuiteRow $rows 'two'
$rowThree = Find-SuiteRow $rows 'three'
Check 'suite: iso layout finds the unique file of a package' `
  ($null -ne $rowTwo -and $rowTwo[3] -eq 'isoA\pkg\pkgA\pkgA\two.cmp' -and $rowTwo[7] -eq '') `
  "row='$($rowTwo -join '|')'"
Check 'suite: iso layout counts the package candidates' `
  ($null -ne $rowThree -and $rowThree[7] -eq 'ambiguous: 2') "row='$($rowThree -join '|')'"
Check 'suite: iso package final line and exit 2' `
  ($r.Code -eq 2 -and $r.Last -eq 'NEW-VCONF-SUITE: INCOMPLETE suites=1 entries=2 missing=0 ambiguous=1 nomd5=0 framemd5=0') `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 47. iso 布局按段名打包：两条的 input_file 同名、段名不同，参照拷到 refs\ ----
$isoPack = Join-Path $tmp 'ext-iso-pack'
New-File (Join-Path $isoPack 'isoA\Video\dup\a\bit_stream') 'M2V-dup-a'
New-File (Join-Path $isoPack 'isoA\Video\dup\b\bit_stream') 'M2V-dup-b'
New-File (Join-Path $isoPack 'refs\one.yuv') 'YUV-one'
New-File (Join-Path $isoPack 'refs\two.yuv') 'YUV-two'
New-SuiteDefinition (Join-Path $isoPack 'fluster\test_suites\s-dupiso.json') 'S-DUPISO' @(
  (New-Vector 'one' 'bit_stream' 'yuv420p' '' "$($isoPrefix)Video/dup/a/bit_stream.gz"),
  (New-Vector 'two' 'bit_stream' 'yuv420p' '' "$($isoPrefix)Video/dup/b/bit_stream.gz")
)
$srcDupIso = Join-Path $tmp 'src-dupiso.psd1'
New-SourcesFile $srcDupIso @((New-Source 'S-DUPISO' 's-dupiso.json' '-mpeg2' 'isoA' 'iso' $false $false `
      -SrcPrefix $isoPrefix -Ext '.m2v' -YuvRef 'refs'))
$packIso = Join-Path $tmp 'pack-iso'
$r = Invoke-Vconf @('-ExtSrc', $isoPack, '-Sources', $srcDupIso, '-PackTo', $packIso)
$rows = Get-SuiteRows (Join-Path $packIso 'suite.tsv')
$rowOne = Find-SuiteRow $rows 'one'
$rowTwo = Find-SuiteRow $rows 'two'
Check 'suite: iso layout packs the streams by segment name' `
  ($r.Code -eq 0 -and $null -ne $rowOne -and $rowOne[3] -eq 'streams\S-DUPISO\one.m2v' -and
    $rowTwo[3] -eq 'streams\S-DUPISO\two.m2v') "rows='$($rowOne -join '|')' '$($rowTwo -join '|')'"
Check 'suite: packing writes the reference column against the package' `
  ($rowOne[9] -eq 'refs\S-DUPISO\one.yuv' -and $rowTwo[9] -eq 'refs\S-DUPISO\two.yuv') `
  "ref='$($rowOne[9])' '$($rowTwo[9])'"
$packedRefOne = Join-Path $packIso 'refs\S-DUPISO\one.yuv'
$packedRefTwo = Join-Path $packIso 'refs\S-DUPISO\two.yuv'
Check 'suite: packing copies the references byte for byte' `
  ((Test-Path -LiteralPath $packedRefOne -PathType Leaf) -and (Test-Path -LiteralPath $packedRefTwo -PathType Leaf) -and
    ((Get-FileHash -LiteralPath $packedRefOne -Algorithm SHA256).Hash -eq
      (Get-FileHash -LiteralPath (Join-Path $isoPack 'refs\one.yuv') -Algorithm SHA256).Hash) -and
    ((Get-FileHash -LiteralPath $packedRefTwo -Algorithm SHA256).Hash -eq
      (Get-FileHash -LiteralPath (Join-Path $isoPack 'refs\two.yuv') -Algorithm SHA256).Hash)) `
  "pack='$packIso'"
Check 'suite: packing counts the streams and the references' `
  ($r.Text -match '(?m)^NEW-VCONF-SUITE: copied 4 file\(s\), [0-9]+ byte\(s\) to ' -and
    $r.Last -eq 'NEW-VCONF-SUITE: OK suites=1 entries=2 missing=0 ambiguous=0 nomd5=0 framemd5=0') `
  "text='$($r.Text)'"

# ---- 48. list 布局：名单两行、一行注释；段名取文件名去掉扩展名 ----
$listExt = Join-Path $tmp 'ext-list'
New-File (Join-Path $listExt 'jp\a.jpg') 'JP-a'
New-File (Join-Path $listExt 'jp\sub\b.png') 'JP-b'
$listFile = Join-Path $tmp 'list-sample.txt'
New-File $listFile ("# two rows, one comment`nS-LIST`tjp\a.jpg`nS-LIST`tjp\sub\b.png`n")
$srcList = Join-Path $tmp 'src-list.psd1'
New-SourcesFile $srcList @((New-Source 'S-LIST' $listFile '-jpeg' '' 'list' $false $false -NoRoot))
$out = Join-Path $tmp 'out-list'
$r = Invoke-Vconf @('-ExtSrc', $listExt, '-Sources', $srcList, '-OutDir', $out)
$rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
$got = @($rows | Select-Object -Skip 1 | ForEach-Object { "$($_[1])/$($_[3])" })
Check 'suite: list layout takes the segment name from the file name' `
  ($r.Code -eq 0 -and $rows.Count -eq 3 -and ($got -join '|') -eq 'a/jp\a.jpg|b/jp\sub\b.png') `
  "exit=$($r.Code) got '$($got -join '|')'"
Check 'suite: list layout final line and exit 0' `
  ($r.Last -eq 'NEW-VCONF-SUITE: OK suites=1 entries=2 missing=0 ambiguous=0 nomd5=0 framemd5=0') `
  "last='$($r.Last)'"
New-File (Join-Path $listExt 'jp\x\a.png') 'JP-a-png'
$dupListFile = Join-Path $tmp 'list-dup.txt'
New-File $dupListFile ("S-LISTDUP`tjp\a.jpg`nS-LISTDUP`tjp\x\a.png`n")
$srcListDup = Join-Path $tmp 'src-listdup.psd1'
New-SourcesFile $srcListDup @((New-Source 'S-LISTDUP' $dupListFile '-jpeg' '' 'list' $false $false -NoRoot))
$r = Invoke-Vconf @('-ExtSrc', $listExt, '-Sources', $srcListDup, '-OutDir', (Join-Path $tmp 'out-listdup'))
Check 'suite: a list with two files of the same segment name fails' `
  ($r.Code -eq 1 -and $r.Text -match "segment name 'a' twice" -and $r.Text -match "'a\.jpg'" -and
    $r.Text -match "'a\.png'") "exit=$($r.Code) last='$($r.Last)'"

# ---- 49. ref 列与命令模板：有参照的一段带 -yuvref，没有的一段不带 ----
$refDir = Join-Path $runTmp 'ref-column'
New-RunSuite $refDir @(
  (New-RunRow 'S1' 't-ok-with-ref' '-mpeg2' '' '' $true '' '' 'refs\S1\t-ok-with-ref.yuv' $true),
  (New-RunRow 'S1' 't-ok-no-ref' '-mpeg2')
) -RefColumn
$refWork = Join-Path $runTmp 'ref-column-work'
$r = Invoke-RunVconf @('-Mode', 'decode', '-Exe', $fakeProbe, '-SuiteDir', $refDir, '-WorkDir', $refWork)
$refStream = Join-Path $refDir 'streams\S1\t-ok-with-ref.bit'
$refYuv = Join-Path $refDir 'refs\S1\t-ok-with-ref.yuv'
$plainStream = Join-Path $refDir 'streams\S1\t-ok-no-ref.bit'
Check 'run: -yuvref follows -file when the ref column is set' `
  ($r.Code -eq 0 -and (Get-LogFirstLine $refWork 'S1' 't-ok-with-ref') -eq "ARGS: -mpeg2 -file $refStream -yuvref $refYuv") `
  "got '$(Get-LogFirstLine $refWork 'S1' 't-ok-with-ref')'"
Check 'run: no -yuvref when the ref column is empty' `
  ((Get-LogFirstLine $refWork 'S1' 't-ok-no-ref') -eq "ARGS: -mpeg2 -file $plainStream") `
  "got '$(Get-LogFirstLine $refWork 'S1' 't-ok-no-ref')'"

# ---- 50. 格式组：四个旧格式与 JPEG 的组都收，别的组拒绝并写出白名单 ----
$groupDir = Join-Path $runTmp 'groups'
New-RunSuite $groupDir @(
  (New-RunRow 'S1' 't-ok-mpeg2' '-mpeg2'),
  (New-RunRow 'S1' 't-ok-mpeg4' '-mpeg4'),
  (New-RunRow 'S1' 't-ok-vp8' '-vp8'),
  (New-RunRow 'S1' 't-ok-jpeg' '-jpeg')
)
$groupWork = Join-Path $runTmp 'groups-work'
$r = Invoke-RunVconf @('-Mode', 'scan', '-Exe', $fakeProbe, '-SuiteDir', $groupDir, '-WorkDir', $groupWork)
Check 'run: the four legacy format groups are accepted' `
  ($r.Code -eq 0 -and $r.Last -eq 'RUN-VCONF: DONE mode=scan ran=4 skipped=0 total=4 pass=4 fail=0 unsupported=0 parser=0 other=0') `
  "exit=$($r.Code) last='$($r.Last)'"
$badGroupDir = Join-Path $runTmp 'bad-group'
New-RunSuite $badGroupDir @((New-RunRow 'S1' 't-ok-mpeg9' '-mpeg9'))
$r = Invoke-RunVconf @('-Mode', 'scan', '-Exe', $fakeProbe, '-SuiteDir', $badGroupDir, `
  '-WorkDir', (Join-Path $runTmp 'bad-group-work'))
Check 'run: an unknown format group is refused with the list' `
  ($r.Code -eq 1 -and $r.Text -match "'-mpeg9'" -and $r.Text -match '-mpeg2, -mpeg4, -vp8, -jpeg') `
  "exit=$($r.Code) last='$($r.Last)'"

# ---- 51. 真实输入：旧格式与 JPEG 的六个套件 ----
if (Test-Path -LiteralPath $realExtSrc -PathType Container) {
  $out = Join-Path $tmp 'out-legacy'
  $sixSuites = 'MPEG2_VIDEO-MAIN,MPEG4_VIDEO-SimpleProfile,MPEG4_VIDEO-AdvancedSimpleProfile,VP8-TEST-VECTORS,JPEG-T83,JPEG-LOCAL'
  $r = Invoke-Vconf @('-ExtSrc', $realExtSrc, '-Suite', $sixSuites, '-OutDir', $out)
  Check 'suite: the six legacy suites final line and exit 0' `
    ($r.Code -eq 0 -and $r.Last -eq 'NEW-VCONF-SUITE: OK suites=6 entries=182 missing=0 ambiguous=0 nomd5=0 framemd5=61') `
    "exit=$($r.Code) last='$($r.Last)'"
  $rows = Get-SuiteRows (Join-Path $out 'suite.tsv')
  Check 'suite: the six legacy suites write 183 lines' ($rows.Count -eq 183) "got $($rows.Count)"
  # 抽查一：MPEG-2 的码流按 source 的 URL 找到，参照在 ref 列。
  $gi = Find-SuiteRow $rows 'gi_9_bit_stream'
  Check 'suite: MPEG-2 stream found through the source url' `
    ($null -ne $gi -and $gi[3].EndsWith('\gi\gi_9\bit_stream')) "row='$($gi -join '|')'"
  Check 'suite: MPEG-2 row carries its reference in the ref column' `
    ($null -ne $gi -and $gi[9] -eq 'vconf-legacy-ffref\MPEG2_VIDEO-MAIN\gi_9_bit_stream.yuv') `
    "row='$($gi -join '|')'"
  # 抽查二：JPEG 的一份没有参照、没有逐帧清单与整段摘要。
  $a1 = Find-SuiteRow $rows 'A1'
  Check 'suite: JPEG row has no reference and no digests' `
    ($null -ne $a1 -and $a1[0] -eq 'JPEG-T83' -and $a1[3] -eq 'itu-t83-jpeg\extracted\A1.JPG' -and
      $a1[4] -eq '' -and $a1[5] -eq '' -and $a1[9] -eq '') "row='$($a1 -join '|')'"
  # 抽查三：VP8 的一段两项参照都给。
  $vp8 = Find-SuiteRow $rows 'vp80-00-comprehensive-001'
  Check 'suite: VP8 row has the frame list and the whole digest' `
    ($null -ne $vp8 -and $vp8[4] -eq 'vp8-test-vectors\vp80-00-comprehensive-001.ivf.md5' -and
      $vp8[5] -eq 'fad126074e1bd5363d43b9d1cadddb71' -and $vp8[9] -eq '') "row='$($vp8 -join '|')'"
} else {
  Check 'suite: ext-src present for the legacy suites' $false $realExtSrc
}

if (-not $Keep) { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue }
[Console]::WriteLine('')
if ($script:fail -gt 0) {
  [Console]::WriteLine(("FAILED {0} of {1}:" -f $script:fail, ($script:pass + $script:fail)))
  foreach ($f in $script:failures) { [Console]::WriteLine("  $f") }
  exit 1
}
[Console]::WriteLine(("checks: {0}" -f $script:pass))
[Console]::WriteLine('ALL PASSED')
exit 0
