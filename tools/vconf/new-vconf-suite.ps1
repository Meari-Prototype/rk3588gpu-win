# new-vconf-suite.ps1：读上游套件定义与本机的码流目录，生成一致性码流的运行清单 suite.tsv；
# 给 -PackTo 时另把码流与清单拷成一个自带清单的套件包，供开发板上运行。
# 本脚本只在电脑上运行：上游套件定义与 ext-src 的目录结构都不上开发板。
# 上游套件定义在 <ExtSrc>\fluster\test_suites\ 下，字段为顶层的 name 与 test_vectors[]，
# 每条测试项的 input_file 是上游压缩包内的路径（正斜杠分隔，可以带目录），只取最后一段作文件名。
# 名单型套件（来源表的 Layout 为 list）没有上游定义，一行一个文件，见下面的 Read-ListFile。
# 码流的完整性由各码流目录的 MANIFEST.tsv 负责，本脚本不校验上游的 source_checksum。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ..\ext-src -OutDir D:\vconf\full

.DESCRIPTION
  1. 读来源表（缺省是本脚本同目录的 vconf-sources.psd1），按 -Suite 与 -Names 取子集。
  2. 逐个套件读上游定义，为每条测试项找本机码流：flat 布局取 <Root>\<文件名>；
     tree 布局在 <Root>\<name>\ 下递归找同名文件（不分大小写），必须恰好一个；
     path 布局直接取 <Root>\<input_file>；iso 布局按上游 source 的 URL 找（去掉来源表的 SrcPrefix 之后
     就是解出目录里的相对路径：.gz 是那一个文件，.zip 与 .tgz 是包目录下 input_file 末段的唯一文件），
     Root 是数组时按次序找；list 布局读名单文件，一行一个文件，段名取文件名去掉扩展名。
     找不到记 missing，多于一个记 ambiguous；两种都写进运行清单，原因写进 note 列。
  3. 逐帧清单（来源表的 FrameMd5 为真）取 <码流路径>.md5，不在时 md5 列留空并计入末行的 nomd5。
     md5all 列在 WholeMd5 为真时取上游的 result，为假时留空。obu 列照抄来源表的 Obu，空表示不给探针 -obu。
     ref 列在有 YuvRef 的套件里是 <YuvRef>\<段名>.yuv，其余套件留空；iso 布局的段名取上游的 name。
  4. 写 -OutDir\suite.tsv，或写 -PackTo 下的套件包：码流与逐帧清单拷到 <PackTo>\streams\<Suite>\，
     参照拷到 <PackTo>\refs\<Suite>\，suite.tsv 写在 <PackTo>\ 下，file、md5 与 ref 三列相对 <PackTo>；
     iso 布局的码流按 <段名><Ext> 命名（套件里码流文件名重复，段名不重）。拷完逐个核对字节数。
  末行 NEW-VCONF-SUITE: OK …；有 missing 或 ambiguous 时为 INCOMPLETE，退出码 2；参数或输入错误写 FAIL，退出码 1。
  本脚本只写 suite.tsv 与套件包，不改上游定义与码流目录。
#>
# 文档：VID-TEST-CONF
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # ext-src 的根目录，下面有 fluster\test_suites\ 与各码流目录
  [Parameter(Mandatory = $true)][string]$ExtSrc,
  # 来源表。缺省是本脚本同目录的 vconf-sources.psd1
  [string]$Sources,
  # 只写运行清单时给：suite.tsv 写到这个目录，目录不存在时建
  [string]$OutDir,
  # 生成套件包时给：码流与清单拷到这个目录，目录必须不存在或为空
  [string]$PackTo,
  # 只取这些套件，逗号分隔。不给时取来源表的全部套件
  [string[]]$Suite = @(),
  # 名单文件，每行 <Suite>/<name>，# 起是注释；与 -Suite 同时给出时取交集
  [string]$Names
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
$script:PackMode = $false
$script:BaseDir = ''
$script:ExtRoot = ''
# 运行清单的列；obu 与 ref 依次加在最后，旧表头正好是新表头的前缀，运行脚本三种都认。
$script:Columns = @('suite', 'name', 'group', 'file', 'md5', 'md5all', 'format', 'note', 'obu', 'ref')

# 拒绝与失败统一走这里：写一行英文原因（对象、字段、取值），退出码 1。
function Stop-WithReason([string]$Reason) {
  throw [Exception]::new($Reason)
}

# 上游 input_file 用正斜杠分隔，最后一段是文件名；同时容忍反斜杠。
function Get-LastSegment([string]$Path) {
  $p = $Path -replace '\\', '/'
  $i = $p.LastIndexOf('/')
  if ($i -ge 0) { return $p.Substring($i + 1) }
  return $p
}

# 相对路径统一用反斜杠，与 suite.tsv 的约定一致。
function Get-RelPath([string]$BaseDir, [string]$FullPath) {
  return ([IO.Path]::GetRelativePath($BaseDir, $FullPath) -replace '/', '\')
}

# 在包目录下递归找同名文件，不分大小写：包内码流的层数不定，而 Windows 的文件系统本来就
# 不分大小写，脚本自己按不分大小写比较，不依赖文件系统。
function Find-PackageFile([string]$PackageDir, [string]$FileName) {
  $hits = [Collections.Generic.List[string]]::new()
  if (-not (Test-Path -LiteralPath $PackageDir -PathType Container)) { return $hits.ToArray() }
  $stack = [Collections.Generic.Stack[string]]::new()
  $stack.Push($PackageDir)
  while ($stack.Count -gt 0) {
    $dir = $stack.Pop()
    foreach ($f in [IO.Directory]::GetFiles($dir)) {
      if ([string]::Equals([IO.Path]::GetFileName($f), $FileName, [StringComparison]::OrdinalIgnoreCase)) {
        $hits.Add($f)
      }
    }
    foreach ($d in [IO.Directory]::GetDirectories($dir)) { $stack.Push($d) }
  }
  return $hits.ToArray()
}

# 来源表的一项：必给的字段都要有（list 布局没有 Root），Obu、SrcPrefix、Ext、YuvRef 可缺省，
# 取值都要在允许的集合里。出错时写出表路径、项序号与字段名。
function Assert-Source([object]$Source, [string]$SourcesPath, [int]$Index) {
  $where = "sources file $SourcesPath item $($Index + 1)"
  $required = @('Suite', 'Json', 'Group', 'Layout', 'FrameMd5', 'WholeMd5')
  # 名单型套件不按目录找码流，名单里的路径相对 ext-src，因此没有 Root。
  if (-not ($Source.ContainsKey('Layout') -and [string]$Source.Layout -eq 'list')) { $required += 'Root' }
  foreach ($field in $required) {
    if (-not $Source.ContainsKey($field)) { Stop-WithReason "$where has no '$field' field" }
  }
  if ($Source.Layout -ne 'tree' -and $Source.Layout -ne 'flat' -and $Source.Layout -ne 'path' -and
    $Source.Layout -ne 'iso' -and $Source.Layout -ne 'list') {
    Stop-WithReason "$where field 'Layout' has '$($Source.Layout)', expected tree, flat, path, iso or list"
  }
  # Obu 可缺省：旧来源表里没有这一项，缺省表示不给探针 -obu（IVF 与 Matroska 按文件头认）。
  if ($Source.ContainsKey('Obu')) {
    $obu = [string]$Source.Obu
    if ($obu -ne '' -and $obu -ne 'annexb' -and $obu -ne 'section5') {
      Stop-WithReason "$where field 'Obu' has '$obu', expected empty, annexb or section5"
    }
  }
  if (@('-h264', '-hevc', '-vp9', '-av1', '-mpeg2', '-mpeg4', '-vp8', '-jpeg') -notcontains $Source.Group) {
    Stop-WithReason "$where field 'Group' has '$($Source.Group)', expected -h264, -hevc, -vp9, -av1, -mpeg2, -mpeg4, -vp8 or -jpeg"
  }
  # Root 可以是数组（iso 布局按次序找）：每一项都要是非空的字符串。
  if ($Source.ContainsKey('Root')) {
    $roots = @($Source.Root)
    if ($roots.Count -eq 0) { Stop-WithReason "$where field 'Root' is empty" }
    foreach ($r in $roots) {
      if ([string]::IsNullOrWhiteSpace([string]$r)) { Stop-WithReason "$where field 'Root' has an empty item" }
    }
  }
  # iso 布局按上游 source 的 URL 找解出的件：前缀与打包用的扩展名都要有。
  if ($Source.Layout -eq 'iso') {
    foreach ($field in 'SrcPrefix', 'Ext') {
      if (-not $Source.ContainsKey($field) -or [string]::IsNullOrWhiteSpace([string]$Source[$field])) {
        Stop-WithReason "$where field 'Layout' is 'iso', needs a '$field' field"
      }
    }
    if (-not ([string]$Source.Ext).StartsWith('.')) {
      Stop-WithReason "$where field 'Ext' has '$($Source.Ext)', expected a dotted extension such as .m2v"
    }
  }
  if ($Source.ContainsKey('YuvRef') -and [string]$Source.YuvRef -ne '' -and ([string]$Source.YuvRef).Contains(':')) {
    Stop-WithReason "$where field 'YuvRef' has '$($Source.YuvRef)', expected a path relative to ext-src"
  }
  if ($Source.Suite -eq '') { Stop-WithReason "$where field 'Suite' is empty" }
}

# 名单文件：每行 <Suite>/<name>，# 起是注释。读回每一行的行号与原文，核对时用得上。
function Read-NamesFile([string]$Path) {
  $wanted = [Collections.Generic.List[object]]::new()
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
    Stop-WithReason "names file $Path not found"
  }
  $lines = [IO.File]::ReadAllLines($Path, $utf8)
  for ($i = 0; $i -lt $lines.Count; $i++) {
    $text = $lines[$i].Trim().TrimStart([char]0xFEFF).Trim()
    if ($text -eq '' -or $text.StartsWith('#')) { continue }
    $slash = $text.IndexOf('/')
    if ($slash -le 0 -or $slash -eq $text.Length - 1) {
      Stop-WithReason "names file $Path line $($i + 1) has '$text', expected <Suite>/<name>"
    }
    $wanted.Add([pscustomobject]@{
        Line = $i + 1
        Text = $text
        Suite = $text.Substring(0, $slash)
        Name = $text.Substring($slash + 1)
      })
  }
  return $wanted.ToArray()
}

# 名单型套件的名单文件：每行 <套件><TAB><相对 ext-src 的路径>，# 起是注释。
# 段名取文件名去掉扩展名；一行属于哪个套件由第一列给出，本脚本只取自己那些行。
function Read-ListFile([string]$Path) {
  $items = [Collections.Generic.List[object]]::new()
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
    Stop-WithReason "list file $Path not found"
  }
  $lines = [IO.File]::ReadAllLines($Path, $utf8)
  for ($i = 0; $i -lt $lines.Count; $i++) {
    $text = $lines[$i].Trim().TrimStart([char]0xFEFF).Trim()
    if ($text -eq '' -or $text.StartsWith('#')) { continue }
    $tab = $text.IndexOf("`t")
    if ($tab -le 0 -or $tab -eq $text.Length - 1) {
      Stop-WithReason "list file $Path line $($i + 1) has '$text', expected <suite><tab><path relative to ext-src>"
    }
    $suite = $text.Substring(0, $tab).Trim()
    $rel = $text.Substring($tab + 1).Trim()
    if ($suite -eq '' -or $rel -eq '') {
      Stop-WithReason "list file $Path line $($i + 1) has '$text', expected <suite><tab><path relative to ext-src>"
    }
    $items.Add([pscustomobject]@{ Line = $i + 1; Suite = $suite; Path = $rel })
  }
  return $items.ToArray()
}

# 一条测试项的码流在运行清单里的那一行。note 为 missing 或 ambiguous 时仍写一行，
# file 列写按规则找过的路径，供判读时直接看出找的是哪里。
# 打包名：iso 布局按 <段名><Ext>（套件里码流文件名重复、段名不重），其余布局就是码流的文件名。
function Get-VectorRow([object]$Source, [object]$Vector, [string[]]$RootDirs, [int]$VectorIndex) {
  $where = "suite '$($Source.Suite)' test vector $($VectorIndex + 1) '$($Vector.name)'"
  foreach ($field in 'name', 'input_file', 'output_format') {
    if (-not $Vector.PSObject.Properties[$field]) {
      Stop-WithReason "$where has no '$field' field"
    }
  }
  $fileName = Get-LastSegment ([string]$Vector.input_file)
  if ($fileName -eq '') { Stop-WithReason "$where field 'input_file' has '$($Vector.input_file)'" }
  $segment = [string]$Vector.name

  if ($Source.Layout -eq 'flat') {
    $search = Join-Path $RootDirs[0] $fileName
    $hits = @()
    if (Test-Path -LiteralPath $search -PathType Leaf) { $hits = @($search) }
  } elseif ($Source.Layout -eq 'path') {
    # 解出目录保持了压缩包里的相对路径，上游的 input_file 接在 Root 下就是本机文件，只认这一个。
    $search = Join-Path $RootDirs[0] (([string]$Vector.input_file) -replace '/', '\')
    $hits = @()
    if (Test-Path -LiteralPath $search -PathType Leaf) { $hits = @($search) }
  } elseif ($Source.Layout -eq 'iso') {
    # 按上游 source 的 URL 找：去掉 SrcPrefix 之后是解出目录里的相对路径。
    # .gz 解出一个文件，.zip 与 .tgz 解出一个包目录、码流在目录下任一层，按 input_file 末段找。
    $url = [string]$Vector.source
    $prefix = [string]$Source.SrcPrefix
    if (-not $url.StartsWith($prefix, [StringComparison]::Ordinal)) {
      Stop-WithReason "$where field 'source' has '$url', which does not start with '$prefix'"
    }
    $rel = $url.Substring($prefix.Length)
    $hits = @()
    if ($rel.EndsWith('.gz', [StringComparison]::OrdinalIgnoreCase)) {
      $relPath = $rel.Substring(0, $rel.Length - 3)
      $search = Join-Path $RootDirs[0] ($relPath -replace '/', '\')
      foreach ($root in $RootDirs) {
        $candidate = Join-Path $root ($relPath -replace '/', '\')
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { $hits += $candidate }
      }
    } elseif ($rel.EndsWith('.zip', [StringComparison]::OrdinalIgnoreCase) -or
      $rel.EndsWith('.tgz', [StringComparison]::OrdinalIgnoreCase)) {
      $dot = $rel.LastIndexOf('.')
      $packageRel = $rel.Substring(0, $dot)
      $search = Join-Path (Join-Path $RootDirs[0] ($packageRel -replace '/', '\')) $fileName
      foreach ($root in $RootDirs) {
        $packageDir = Join-Path $root ($packageRel -replace '/', '\')
        if (Test-Path -LiteralPath $packageDir -PathType Container) {
          foreach ($hit in (Find-PackageFile $packageDir $fileName)) { $hits += $hit }
        }
      }
    } else {
      Stop-WithReason "$where field 'source' has '$url', expected a .gz, .zip or .tgz file for layout iso"
    }
    # 打包时按段名命名，不沿用码流文件名。
    $fileName = "$segment$([string]$Source.Ext)"
  } else {
    $search = Join-Path (Join-Path $RootDirs[0] ([string]$Vector.name)) $fileName
    $hits = @(Find-PackageFile (Join-Path $RootDirs[0] ([string]$Vector.name)) $fileName)
  }
  $fullPath = $search
  $note = ''
  if ($hits.Count -eq 0) {
    $note = 'missing'
  } elseif ($hits.Count -gt 1) {
    $note = "ambiguous: $($hits.Count)"
  } else {
    $fullPath = $hits[0]
  }

  # 逐帧清单：<码流路径>.md5。找不到时该列留空，计入末行的 nomd5。
  $md5Path = ''
  if ($Source.FrameMd5 -and $note -eq '') {
    $candidate = "$fullPath.md5"
    if (Test-Path -LiteralPath $candidate -PathType Leaf) { $md5Path = $candidate }
  }
  # 整段 MD5：来源表说不给时留空；说给时取上游的 result，缺这一项时报错。
  $md5all = ''
  if ($Source.WholeMd5) {
    if (-not $Vector.PSObject.Properties['result']) {
      Stop-WithReason "$where has no 'result' field, needed because '$($Source.Suite)' has WholeMd5"
    }
    $md5all = [string]$Vector.result
  }
  # obu 列照抄来源表的 Obu：可缺省的字段，旧来源表里没有它，按空处理（不给探针 -obu）。
  $obu = ''
  if ($Source.ContainsKey('Obu')) { $obu = [string]$Source.Obu }
  return [pscustomobject]@{
    suite = [string]$Source.Suite
    name = $segment
    group = [string]$Source.Group
    fileName = $fileName
    fullPath = $fullPath
    md5Path = $md5Path
    md5all = $md5all
    format = [string]$Vector.output_format
    note = $note
    obu = $obu
    refPath = (Get-RefPath $Source $segment)
    frame = [bool]$Source.FrameMd5
  }
}

# 参照 YUV 的路径：来源表写了 YuvRef 时是 <ExtSrc>\<YuvRef>\<段名>.yuv，没写时为空。
# 参照在不在由打包时的拷贝核对，不在这里另记一种 note：一段的结论不因本机缺参照而变。
function Get-RefPath([object]$Source, [string]$Segment) {
  if (-not $Source.ContainsKey('YuvRef')) { return '' }
  $rel = [string]$Source.YuvRef
  if ($rel -eq '') { return '' }
  return (Join-Path (Join-Path $script:ExtRoot ($rel -replace '/', '\')) "$Segment.yuv")
}

# 名单型套件的一条：文件按名单里的相对路径接在 ext-src 下，段名取文件名去掉扩展名。
# 这类套件没有上游定义，md5、md5all、obu、format 四项为空，结论只来自探针。
function Get-ListRow([object]$Source, [object]$Item) {
  $rel = ([string]$Item.Path) -replace '/', '\'
  $fileName = Get-LastSegment $rel
  if ($fileName -eq '') { Stop-WithReason "list file line $($Item.Line) has '$($Item.Path)'" }
  $segment = [IO.Path]::GetFileNameWithoutExtension($fileName)
  if ($segment -eq '') {
    Stop-WithReason "list file line $($Item.Line) has '$($Item.Path)', which has no file name to take the segment name from"
  }
  $fullPath = Join-Path $script:ExtRoot $rel
  $note = ''
  if (-not (Test-Path -LiteralPath $fullPath -PathType Leaf)) { $note = 'missing' }
  return [pscustomobject]@{
    suite = [string]$Source.Suite
    name = $segment
    group = [string]$Source.Group
    fileName = $fileName
    fullPath = $fullPath
    md5Path = ''
    md5all = ''
    format = ''
    note = $note
    obu = ''
    refPath = (Get-RefPath $Source $segment)
    frame = [bool]$Source.FrameMd5
  }
}

# 运行清单的一行：file、md5 与 ref 三列按模式算。不打包时相对 ext-src，打包时相对套件包目录。
# ref 列在打包时写成 refs\<套件>\<段名>.yuv（拷贝时落到那里），没有参照的套件为空。
function Get-RowFields([object]$Row) {
  if ($script:PackMode) {
    $fileText = "streams\$($Row.suite)\$($Row.fileName)"
    $md5Text = if ($Row.md5Path) { "$fileText.md5" } else { '' }
    $refText = if ($Row.refPath) { "refs\$($Row.suite)\$($Row.name).yuv" } else { '' }
  } else {
    $fileText = Get-RelPath $script:BaseDir $Row.fullPath
    $md5Text = if ($Row.md5Path) { Get-RelPath $script:BaseDir $Row.md5Path } else { '' }
    $refText = if ($Row.refPath) { Get-RelPath $script:BaseDir $Row.refPath } else { '' }
  }
  return [pscustomobject]@{
    suite = $Row.suite
    name = $Row.name
    group = $Row.group
    file = $fileText
    md5 = $md5Text
    md5all = $Row.md5all
    format = $Row.format
    note = $Row.note
    obu = $Row.obu
    ref = $refText
  }
}

# 写 suite.tsv：UTF-8 无 BOM、制表符分隔、首行列名、每行一个换行。
function Write-SuiteTable([string]$Path, [object[]]$Rows) {
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add(($script:Columns -join "`t"))
  foreach ($row in $Rows) {
    $f = Get-RowFields $row
    $lines.Add((@($f.suite, $f.name, $f.group, $f.file, $f.md5, $f.md5all, $f.format, $f.note, $f.obu, $f.ref) -join "`t"))
  }
  [IO.File]::WriteAllText($Path, (($lines -join "`n") + "`n"), $utf8)
}

# 把码流、逐帧清单与参照拷进套件包，拷完核对字节数与源相同：拷一半的套件包在开发板上只会表现为
# 某几段 missing 或解码失败或参照读不进，事后查不出来。参照按 <段名>.yuv 命名，与运行清单的 ref 列一致。
function Copy-PackFiles([object[]]$Rows, [string]$PackDir) {
  $copied = 0
  $bytes = 0L
  foreach ($row in $Rows) {
    if ($row.note -ne '') { continue }
    $destDir = Join-Path (Join-Path $PackDir 'streams') $row.suite
    if (-not (Test-Path -LiteralPath $destDir -PathType Container)) {
      New-Item -ItemType Directory -Force -Path $destDir | Out-Null
    }
    $pairs = @(@{ Source = $row.fullPath; Dest = (Join-Path $destDir $row.fileName) })
    if ($row.md5Path) {
      $pairs += @{ Source = $row.md5Path; Dest = (Join-Path $destDir ($row.fileName + '.md5')) }
    }
    if ($row.refPath) {
      $refDir = Join-Path (Join-Path $PackDir 'refs') $row.suite
      if (-not (Test-Path -LiteralPath $refDir -PathType Container)) {
        New-Item -ItemType Directory -Force -Path $refDir | Out-Null
      }
      $pairs += @{ Source = $row.refPath; Dest = (Join-Path $refDir ($row.name + '.yuv')) }
    }
    foreach ($pair in $pairs) {
      if (-not (Test-Path -LiteralPath $pair.Source -PathType Leaf)) {
        Stop-WithReason "copy $($pair.Source) to $($pair.Dest): the source file is not there"
      }
      Copy-Item -LiteralPath $pair.Source -Destination $pair.Dest -Force
      $srcLen = (Get-Item -LiteralPath $pair.Source).Length
      $dstLen = (Get-Item -LiteralPath $pair.Dest).Length
      if ($srcLen -ne $dstLen) {
        Stop-WithReason "copy $($pair.Source) to $($pair.Dest) wrote $dstLen bytes, source has $srcLen"
      }
      $copied++
      $bytes += $dstLen
    }
  }
  [Console]::WriteLine("NEW-VCONF-SUITE: copied $copied file(s), $bytes byte(s) to $PackDir")
}

# 一行写进运行清单，并核对同一套件里的段名不重：打包时同名会互相覆盖，运行时也分不出是哪一段。
# 段名取打包名的文件名去掉扩展名：iso 布局的打包名是 <段名><Ext>，其余布局就是码流的文件名。
function Add-VectorRow([Collections.Generic.List[object]]$Rows, [hashtable]$Seen, [object]$Row) {
  $key = [IO.Path]::GetFileNameWithoutExtension([string]$Row.fileName).ToLowerInvariant()
  if ($Seen.ContainsKey($key)) {
    $first = $Seen[$key]
    Stop-WithReason ("suite '{0}' has segment name '{1}' twice, in '{2}' ('{3}') and '{4}' ('{5}')" -f `
        $Row.suite, $key, $first.fileName, $first.name, $Row.fileName, $Row.name)
  }
  $Seen[$key] = $Row
  $Rows.Add($Row)
}

function Invoke-Build {
  # 1. 输入：两个输出目录给且只给一个。
  # 局部变量不能叫 $outDir：PowerShell 的变量名不分大小写，那会盖掉同名的参数。
  $writeDir = ''
  $packDir = ''
  if ($OutDir -and $PackTo) { Stop-WithReason '-OutDir and -PackTo are mutually exclusive, give one of them' }
  if (-not $OutDir -and -not $PackTo) { Stop-WithReason 'give one of -OutDir (write suite.tsv only) or -PackTo (build a suite package)' }
  if ($OutDir) {
    $writeDir = [IO.Path]::GetFullPath($OutDir)
    if (Test-Path -LiteralPath $writeDir -PathType Leaf) { Stop-WithReason "output directory $writeDir is a file" }
    $script:BaseDir = ''
  }
  if ($PackTo) {
    $script:PackMode = $true
    $packDir = [IO.Path]::GetFullPath($PackTo)
    if (Test-Path -LiteralPath $packDir -PathType Leaf) { Stop-WithReason "pack target $packDir is a file" }
    if (Test-Path -LiteralPath $packDir -PathType Container) {
      $existing = @(Get-ChildItem -LiteralPath $packDir -Force)
      if ($existing.Count -gt 0) {
        Stop-WithReason "pack target $packDir is not empty ($($existing.Count) entry or entries), refusing to overwrite"
      }
    }
    $script:BaseDir = $packDir
  }

  # 2. ext-src 与来源表。
  if (-not (Test-Path -LiteralPath $ExtSrc -PathType Container)) { Stop-WithReason "ext-src directory $ExtSrc not found" }
  $extRoot = [IO.Path]::GetFullPath($ExtSrc)
  $script:ExtRoot = $extRoot
  if ($script:BaseDir -eq '') { $script:BaseDir = $extRoot }
  # 上游定义的目录只在有上游定义的套件上用到：名单型套件（list）不读它。
  $suitesRoot = Join-Path (Join-Path $extRoot 'fluster') 'test_suites'
  $sourcesPath = $Sources
  if (-not $sourcesPath) { $sourcesPath = Join-Path $PSScriptRoot 'vconf-sources.psd1' }
  $sourcesPath = [IO.Path]::GetFullPath($sourcesPath)
  if (-not (Test-Path -LiteralPath $sourcesPath -PathType Leaf)) { Stop-WithReason "sources file $sourcesPath not found" }
  $table = Import-PowerShellDataFile -LiteralPath $sourcesPath
  if (-not $table.ContainsKey('Suites')) { Stop-WithReason "sources file $sourcesPath has no 'Suites' key" }
  $allSources = @($table.Suites)
  if ($allSources.Count -eq 0) { Stop-WithReason "sources file $sourcesPath has an empty 'Suites' table" }
  $index = 0
  foreach ($source in $allSources) {
    Assert-Source $source $sourcesPath $index
    $index++
  }

  # 3. 取子集：-Suite 点名，-Names 点名，两者同时给出时取交集。
  $wantSuites = $null
  if ($Suite.Count -gt 0) {
    $wantSuites = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    $known = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($source in $allSources) { $known.Add([string]$source.Suite) | Out-Null }
    # 经 pwsh -File 传进来的 -Suite A,B 是一个字符串（逗号不当作数组分隔符），按逗号拆开，与 run-vconf.ps1 相同。
    foreach ($name in $Suite) {
      foreach ($piece in ($name -split ',')) {
        $s = $piece.Trim()
        if ($s -eq '') { continue }
        if (-not $known.Contains($s)) {
          Stop-WithReason "-Suite '$s' is not in sources file $sourcesPath"
        }
        $wantSuites.Add($s) | Out-Null
      }
    }
    if ($wantSuites.Count -eq 0) { Stop-WithReason '-Suite has no suite name' }
  }
  $wantNames = [Collections.Generic.List[object]]::new()
  $wantNameKeys = $null
  $namesPath = ''
  if ($Names) {
    $namesPath = [IO.Path]::GetFullPath($Names)
    foreach ($item in (Read-NamesFile $namesPath)) { $wantNames.Add($item) }
    $wantNameKeys = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($item in $wantNames) { $wantNameKeys.Add("$($item.Suite)/$($item.Name)") | Out-Null }
  }

  # 4. 逐个套件读定义、找码流，组成运行清单的行。
  $rows = [Collections.Generic.List[object]]::new()
  $missing = 0
  $ambiguous = 0
  $nomd5 = 0
  $framemd5 = 0
  foreach ($source in $allSources) {
    if ($wantSuites -and -not $wantSuites.Contains([string]$source.Suite)) { continue }
    $s = $source
    $seen = @{}
    # 名单型套件没有上游定义：名单文件一行一个文件，段名取文件名去掉扩展名。
    # 名单文件相对本脚本目录（可以给绝对路径），只取第一列等于本套件的行。
    if ([string]$s.Layout -eq 'list') {
      $listPath = [string]$s.Json
      if (-not [IO.Path]::IsPathRooted($listPath)) { $listPath = Join-Path $PSScriptRoot $listPath }
      $listPath = [IO.Path]::GetFullPath($listPath)
      $items = @(Read-ListFile $listPath | Where-Object { [string]$_.Suite -eq [string]$s.Suite })
      if ($items.Count -eq 0) {
        Stop-WithReason "list file $listPath has no row for suite '$($s.Suite)'"
      }
      foreach ($item in $items) { Add-VectorRow $rows $seen (Get-ListRow $s $item) }
      continue
    }
    if (-not (Test-Path -LiteralPath $suitesRoot -PathType Container)) {
      Stop-WithReason "upstream suite directory $suitesRoot not found, needed by suite '$($s.Suite)'"
    }
    $jsonPath = Join-Path $suitesRoot (([string]$s.Json) -replace '/', '\')
    if (-not (Test-Path -LiteralPath $jsonPath -PathType Leaf)) {
      Stop-WithReason "suite '$($s.Suite)' definition $jsonPath not found"
    }
    try {
      $doc = Get-Content -LiteralPath $jsonPath -Raw | ConvertFrom-Json
    } catch {
      Stop-WithReason "suite definition $jsonPath is not valid JSON: $($_.Exception.Message)"
    }
    if (-not $doc.PSObject.Properties['name'] -or [string]$doc.name -ne [string]$s.Suite) {
      Stop-WithReason "suite definition $jsonPath has name '$($doc.name)', sources file says '$($s.Suite)'"
    }
    if (-not $doc.PSObject.Properties['test_vectors']) {
      Stop-WithReason "suite definition $jsonPath has no 'test_vectors' list"
    }
    # 码流目录：Root 可以是数组，iso 布局按次序找（一个套件的码流分散在两处时用）。
    $rootDirs = @()
    foreach ($r in @($s.Root)) {
      $rootDir = Join-Path $extRoot (([string]$r) -replace '/', '\')
      if (-not (Test-Path -LiteralPath $rootDir -PathType Container)) {
        Stop-WithReason "suite '$($s.Suite)' stream directory $rootDir not found"
      }
      $rootDirs += $rootDir
    }
    $vectors = @($doc.test_vectors)
    for ($v = 0; $v -lt $vectors.Count; $v++) {
      Add-VectorRow $rows $seen (Get-VectorRow $s $vectors[$v] $rootDirs $v)
    }
  }

  # 5. 名单文件里的名字都要在选出的套件里，缺一个就报出行号与原文。
  if ($null -ne $wantNameKeys) {
    $found = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($row in $rows) { $found.Add("$($row.suite)/$($row.name)") | Out-Null }
    foreach ($item in $wantNames) {
      if (-not $found.Contains("$($item.Suite)/$($item.Name)")) {
        Stop-WithReason "names file $namesPath line $($item.Line) has '$($item.Text)', not in the selected suites"
      }
    }
    $kept = [Collections.Generic.List[object]]::new()
    foreach ($row in $rows) {
      if ($wantNameKeys.Contains("$($row.suite)/$($row.name)")) { $kept.Add($row) }
    }
    $rows = $kept
  }
  # 一条也没选出来时写出选的是哪些套件、名单是哪个文件：一份只有注释的名单会走到这里。
  if ($rows.Count -eq 0) {
    $chosen = if ($wantSuites) { @($wantSuites) -join ', ' } else { 'all suites' }
    $reason = "no test vector selected from sources file $sourcesPath (suites: $chosen)"
    if ($namesPath) { $reason += ", names file $namesPath" }
    Stop-WithReason $reason
  }

  # 6. 计数与落盘。missing 与 ambiguous 都写进清单并带 note，末行报出个数。
  foreach ($row in $rows) {
    if ($row.note -eq 'missing') { $missing++ }
    elseif ($row.note -ne '') { $ambiguous++ }
    elseif ($row.md5Path) { $framemd5++ }
    elseif ($row.frame) { $nomd5++ }
  }
  # 套件根：不打包时是 ext-src（file 与 md5 就是本机相对路径），打包时是套件包目录。
  $tsvDir = if ($script:PackMode) { $packDir } else { $writeDir }
  $tsvPath = Join-Path $tsvDir 'suite.tsv'
  # 目录留到落盘之前才建：输入有错时磁盘上不留下空目录。
  if (-not (Test-Path -LiteralPath $tsvDir -PathType Container)) {
    New-Item -ItemType Directory -Force -Path $tsvDir | Out-Null
  }
  if ($script:PackMode) { Copy-PackFiles $rows $packDir }
  Write-SuiteTable $tsvPath $rows

  $suiteCount = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($row in $rows) { $suiteCount.Add($row.suite) | Out-Null }
  $verdict = 'OK'
  $exit = 0
  if ($missing -gt 0 -or $ambiguous -gt 0) { $verdict = 'INCOMPLETE'; $exit = 2 }
  # 末行是结论；写到哪里的那行在它之前，方便拷走清单时不带多余的尾巴。
  [Console]::WriteLine("NEW-VCONF-SUITE: wrote $tsvPath")
  [Console]::WriteLine(("NEW-VCONF-SUITE: {0} suites={1} entries={2} missing={3} ambiguous={4} nomd5={5} framemd5={6}" -f `
        $verdict, $suiteCount.Count, $rows.Count, $missing, $ambiguous, $nomd5, $framemd5))
  return $exit
}

try {
  $code = Invoke-Build
} catch {
  $reason = $_.Exception.Message -replace "(`r`n|`n|`r)", ' '
  [Console]::WriteLine("NEW-VCONF-SUITE: FAIL ($reason)")
  exit 1
}
exit $code
