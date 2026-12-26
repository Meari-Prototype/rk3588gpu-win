# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
  gen-sm5corpus.ps1 -- 把 mesa/tests/sm5corpus/ 下的 HLSL 编成 ShaderSM5_corpus.h。

  每个 HLSL 语料第一行写 // fxc: /T <模型> /E <入口>，本脚本按它调 fxc，带
  /Qstrip_reflect /Qstrip_debug，取 SHDR / SHEX 段的 32 位字写进头文件。
  .dxbc 语料是直接收录的字节码（例如驱动在开发板上落盘的着色器），不经 fxc：
  以 "DXBC" 开头的按容器取 SHDR / SHEX 段；否则按驱动落盘的格式当作裸 token 流
  （第一个字是版本，第二个字是总字数，文件长度须恰为总字数乘 4）。模型按版本字
  写成 ps_5_0 一类，入口写 "-"。
  输出与机器、时间无关：按文件名排序、固定缩进与数字格式，连跑两次逐字节相同。

  用法：
    pwsh -NoProfile -File mesa\tests\tools\gen-sm5corpus.ps1 -Src mesa\src\mesa-26.0.8
    pwsh -NoProfile -File mesa\tests\tools\gen-sm5corpus.ps1 -Src mesa\src\mesa-26.0.8 -Check

  -Check 只比不写：头文件与语料编出的结果不同、或有语料编不过时退出码 1。
#>
# 文档：TST-BRD-PROBE
param(
  [Parameter(Mandatory = $true)] [string] $Src,
  [switch] $Check
)

$ErrorActionPreference = 'Stop'
$Fxc = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\fxc.exe'
$CorpusDir = Join-Path (Split-Path $PSScriptRoot -Parent) 'sm5corpus'
$Dest = Join-Path $Src 'src\gallium\frontends\d3d10umd\d3d11\ShaderSM5_corpus.h'

# 失败一律写一行英文 error 再退出：脚本可能被别的脚本调用，输出要能直接判读。
function Fail([string] $Message) {
  [Console]::Error.WriteLine("error: $Message")
  exit 1
}

if (-not (Test-Path -LiteralPath $CorpusDir -PathType Container)) {
  Fail "corpus directory not found: $CorpusDir"
}
if (-not (Test-Path -LiteralPath $Fxc -PathType Leaf)) {
  Fail "fxc not found: $Fxc"
}
if (-not (Test-Path -LiteralPath $Src -PathType Container)) {
  Fail "mesa source tree not found: $Src"
}

$Tmp = Join-Path ([IO.Path]::GetTempPath()) ("gen-sm5corpus-" + $PID)
New-Item -ItemType Directory -Force -Path $Tmp | Out-Null

# 字节数组按小端取 32 位字。
function Get-Words([byte[]] $Bytes, [int] $Offset, [int] $Count) {
  $words = New-Object 'System.UInt32[]' $Count
  for ($i = 0; $i -lt $Count; $i++) {
    $words[$i] = [BitConverter]::ToUInt32($Bytes, $Offset + 4 * $i)
  }
  return , $words
}

# DXBC 容器：偏移 28 是段数，随后是每段的偏移；段头 4 字节名字、4 字节字节数。
# 返回 SHDR 或 SHEX 段的字。
function Get-DxbcCodeWords([byte[]] $Bytes, [string] $FileName) {
  if ($Bytes.Length -lt 32 -or [Text.Encoding]::ASCII.GetString($Bytes, 0, 4) -ne 'DXBC') {
    Fail ("not a DXBC file: {0}" -f $FileName)
  }
  $nchunks = [BitConverter]::ToUInt32($Bytes, 28)
  $codeOff = -1
  $codeSize = 0
  for ($i = 0; $i -lt $nchunks; $i++) {
    $off = [BitConverter]::ToUInt32($Bytes, 32 + 4 * $i)
    if ($off + 8 -gt $Bytes.Length) {
      Fail ("truncated DXBC chunk table in {0}" -f $FileName)
    }
    $fourcc = [Text.Encoding]::ASCII.GetString($Bytes, $off, 4)
    if ($fourcc -eq 'SHDR' -or $fourcc -eq 'SHEX') {
      $codeOff = $off + 8
      $codeSize = [BitConverter]::ToUInt32($Bytes, $off + 4)
      break
    }
  }
  if ($codeOff -lt 0) {
    Fail ("no SHDR or SHEX chunk in {0}" -f $FileName)
  }
  if ($codeOff + $codeSize -gt $Bytes.Length -or ($codeSize % 4) -ne 0) {
    Fail ("bad SHDR or SHEX chunk in {0}" -f $FileName)
  }
  return , (Get-Words $Bytes $codeOff ($codeSize / 4))
}

# 版本字的高 16 位是程序类型（D3D10_SB_TOKENIZED_PROGRAM_TYPE），位 4..7 是主版本，
# 位 0..3 是次版本。
function Get-ModelFromVersion([uint32] $Version, [string] $FileName) {
  $prefixes = @('ps', 'vs', 'gs', 'hs', 'ds', 'cs')
  $type = [int](($Version -shr 16) -band 0xffff)
  if ($type -ge $prefixes.Count) {
    Fail ("unknown program type {0} in the version token of {1}" -f $type, $FileName)
  }
  return ('{0}_{1}_{2}' -f $prefixes[$type], (($Version -shr 4) -band 0xf), ($Version -band 0xf))
}

try {
  $entries = New-Object System.Collections.Generic.List[object]
  $totalWords = 0

  foreach ($file in @(Get-ChildItem -LiteralPath $CorpusDir -File |
                      Where-Object { $_.Extension -eq '.hlsl' -or $_.Extension -eq '.dxbc' } |
                      Sort-Object Name)) {
    $name = [IO.Path]::GetFileNameWithoutExtension($file.Name)
    $ident = ($name -replace '[^A-Za-z0-9_]', '_')

    if ($file.Extension -eq '.dxbc') {
      # 直接收录的字节码：容器或驱动落盘的裸 token 流。
      $bytes = [IO.File]::ReadAllBytes($file.FullName)
      if ($bytes.Length -ge 4 -and [Text.Encoding]::ASCII.GetString($bytes, 0, 4) -eq 'DXBC') {
        $words = Get-DxbcCodeWords $bytes $file.Name
      } else {
        if ($bytes.Length -lt 8 -or ($bytes.Length % 4) -ne 0) {
          Fail ("raw token file {0} is {1} bytes, not a whole number of 32-bit words" -f $file.Name, $bytes.Length)
        }
        $words = Get-Words $bytes 0 ($bytes.Length / 4)
        if ($words[1] -ne $words.Length) {
          Fail ("raw token file {0}: length word {1} does not match the file ({2} words)" -f $file.Name, $words[1], $words.Length)
        }
      }
      $model = Get-ModelFromVersion $words[0] $file.Name
      $entry = '-'
    } else {
      $reader = [IO.File]::OpenText($file.FullName)
      try { $first = $reader.ReadLine() } finally { $reader.Dispose() }
      if ($first -notmatch '^//\s*fxc:\s*/T\s+(\S+)\s+/E\s+(\S+)\s*$') {
        Fail ("bad fxc line in {0}: {1}" -f $file.Name, $first)
      }
      $model = $Matches[1]
      $entry = $Matches[2]
      $dxbc = Join-Path $Tmp ($name + '.dxbc')

      $fxcOut = & $Fxc /nologo /T $model /E $entry /Qstrip_reflect /Qstrip_debug /Fo $dxbc $file.FullName 2>&1
      if ($LASTEXITCODE -ne 0) {
        foreach ($line in $fxcOut) { [Console]::Error.WriteLine("  " + $line) }
        Fail ("fxc failed for {0} ({1}): exit {2}" -f $file.Name, $model, $LASTEXITCODE)
      }
      if (-not (Test-Path -LiteralPath $dxbc -PathType Leaf)) {
        Fail ("fxc produced no output for {0}" -f $file.Name)
      }
      $words = Get-DxbcCodeWords ([IO.File]::ReadAllBytes($dxbc)) $file.Name
    }

    if ($words.Length -lt 2 -or $words[1] -gt $words.Length) {
      Fail ("shader length word does not fit in {0}" -f $file.Name)
    }

    $entries.Add([pscustomobject]@{
        Name  = $name
        Ident = $ident
        Model = $model
        Entry = $entry
        Words = $words
      })
    $totalWords += $words.Length
  }

  if ($entries.Count -eq 0) {
    Fail "no HLSL or DXBC files in $CorpusDir"
  }

  $lines = New-Object System.Collections.Generic.List[string]
  # 生成的头带许可头（与本项目新增源码同一写法），重新生成时不丢。
  $lines.Add('/*')
  $lines.Add(' * Copyright © 2026 Meari')
  $lines.Add(' * SPDX-License-Identifier: MIT')
  $lines.Add(' */')
  $lines.Add('')
  $lines.Add('/*')
  $lines.Add(' * ShaderSM5_corpus.h -- SM5 语料编出的字节码，由 gen-sm5corpus.ps1 生成。')
  $lines.Add(' *')
  $lines.Add(' * 生成：pwsh -NoProfile -File mesa\tests\tools\gen-sm5corpus.ps1 -Src mesa\src\mesa-26.0.8')
  $lines.Add(' * 每个 HLSL 语料第一行的 // fxc: /T <模型> /E <入口> 决定 fxc 参数；.dxbc 语料是直接')
  $lines.Add(' * 收录的字节码，模型按版本字写、入口为 "-"。词是 SHDR 或 SHEX 段（裸 token 流则为')
  $lines.Add(' * 整个文件）的 32 位字（小端）。不要手改本文件，改语料后重新生成。')
  $lines.Add(' */')
  $lines.Add('')
  $lines.Add('#ifndef SHADER_SM5_CORPUS_H')
  $lines.Add('#define SHADER_SM5_CORPUS_H')
  $lines.Add('')
  $lines.Add('struct sm5_corpus_shader {')
  $lines.Add('   const char *name;')
  $lines.Add('   const char *model;   /* fxc 的 /T 参数；直接收录的字节码按版本字写 */')
  $lines.Add('   const char *entry;   /* fxc 的 /E 参数；直接收录的字节码为 "-" */')
  $lines.Add('   const unsigned *code;')
  $lines.Add('   unsigned ndw;')
  $lines.Add('};')
  $lines.Add('')

  foreach ($e in $entries) {
    $lines.Add("static const unsigned sm5corpus_$($e.Ident)[] = {")
    for ($i = 0; $i -lt $e.Words.Length; $i += 8) {
      $row = New-Object System.Collections.Generic.List[string]
      for ($j = $i; $j -lt [Math]::Min($i + 8, $e.Words.Length); $j++) {
        $row.Add('0x{0:x8}' -f $e.Words[$j])
      }
      $lines.Add('   ' + ($row -join ', ') + ',')
    }
    $lines.Add('};')
    $lines.Add('')
  }

  $lines.Add('static const struct sm5_corpus_shader sm5_corpus[] = {')
  foreach ($e in $entries) {
    $entryLine = '   {"' + $e.Name + '", "' + $e.Model + '", "' + $e.Entry +
      '", sm5corpus_' + $e.Ident + ', ' + $e.Words.Length + '},'
    $lines.Add($entryLine)
  }
  $lines.Add('};')
  $lines.Add('')
  $lines.Add('#define SM5_CORPUS_COUNT (sizeof(sm5_corpus) / sizeof(sm5_corpus[0]))')
  $lines.Add('')
  $lines.Add('#endif /* SHADER_SM5_CORPUS_H */')

  $content = ($lines -join "`n") + "`n"
  $newBytes = [System.Text.UTF8Encoding]::new($false).GetBytes($content)

  if ($Check) {
    if (-not (Test-Path -LiteralPath $Dest -PathType Leaf)) {
      Fail "header not found: $Dest (run without -Check to generate it)"
    }
    # 工作树里的头可能是 CRLF（mesa 树按 text=auto 检出），按 LF 比较。
    $oldText = [IO.File]::ReadAllText($Dest, [System.Text.UTF8Encoding]::new($false)) -replace "`r`n", "`n"
    if ($oldText -cne $content) {
      Fail "header is out of date: $Dest (rerun without -Check)"
    }
    Write-Host ("gen-sm5corpus: header is up to date ({0} files, {1} words)" -f $entries.Count, $totalWords)
    exit 0
  }

  [IO.File]::WriteAllBytes($Dest, $newBytes)
  Write-Host ("gen-sm5corpus: wrote {0} ({1} files, {2} words)" -f $Dest, $entries.Count, $totalWords)
  exit 0
} catch {
  Fail $_.Exception.Message
} finally {
  Remove-Item -LiteralPath $Tmp -Recurse -Force -ErrorAction SilentlyContinue
}
