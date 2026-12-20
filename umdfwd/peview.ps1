# peview.ps1：只读——列出 PE32 / PE32+ 的 machine 与导出表；ARM64X 另列原生 ARM64 视图和 x64·ARM64EC 视图
#   （含转发串）。用途：核 ARM64X 垫片 DLL rk3588gpu_umd.dll 的两个视图各装载同目录的哪份实体。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D3D-LOAD-FWD
<#
.SYNOPSIS
  PE 两视图导出核对（电脑 / 开发板都能运行，pwsh 7，不改任何东西）。
.DESCRIPTION
  - 普通 PE32（x86）与 PE32+（arm64 / x64 / arm64ec）：只有一个视图，打 machine 与导出（转发的写 -> 目标）。
  - ARM64X：文件头 machine = ARM64（原生视图）；x64 / ARM64EC 进程装载时，加载器按装载配置里动态值重定位表
    （DVRT，符号 6 = ARM64X）把文件头 machine、数据目录（导出表等）换成 EC 视图的值。本脚本把映像按节铺开，
    原生视图原样读；EC 视图先套上 ARM64X 重定位（VALUE / ZEROFILL；DELTA 只计数不套，转发 DLL 用不到）再读。
  - DVRT 格式：IMAGE_LOAD_CONFIG_DIRECTORY64 的 DynamicValueRelocTableOffset（+0xE0）/ Section（+0xE4，1 起）
    → IMAGE_DYNAMIC_RELOCATION_TABLE {Version=1, Size} + IMAGE_DYNAMIC_RELOCATION64 {Symbol, BaseRelocSize}
    [SDK: um\winnt.h]；ARM64X 块与基址重定位块同形（PageRVA, BlockSize, 16 位项），项 = 低 12 位页内
    偏移、12-13 位类型（0 ZEROFILL / 1 VALUE / 2 DELTA）、14-15 位尺寸（1 << n 字节），VALUE 的值紧跟项后
    （LLVM Object/COFF.h 的 Arm64XRelocRef 同解；dumpbin /loadconfig 的 "Fixup RVAs" 段可对照）。
  - 输出行（脚本模式）：
      FILE <路径> size=<字节> sha256=<小写> filever=<a.b.c.d|none>
      VIEW <native|ec> machine=<arm64|x64|...> arm64x=<0|1> chpe=<0|1> exports=<N> forwarded=<M> targets=<模块,…> imports=<DLL,…>
      EXPORT <native|ec> <名字> -> <目标模块.名字>      （转发）
      EXPORT <native|ec> <名字> @<RVA>                  （本模块实现）
    - filever 是版本资源的 FileVersion（与资源管理器和 dumpbin /headers 的 \"File Version\" 同一个值），没有版本
      资源时写 none。开发板的安装核对与生成驱动包自测按它比 INF 的 DriverVer（HLK 的 store/versioning 项按文件版本核对）。
    -Quiet 不打 EXPORT 行。多个文件用分号隔开。被别的脚本点源（不带 -Path）时只定义 Get-PeViews，不输出。
    - imports 列出该视图导入表里的 DLL 名：dumpbin /imports 只读原生视图，EC 视图的
      导入目录要靠 DVRT 换出来才能看到。
.EXAMPLE
  pwsh -NoProfile -File umdfwd\peview.ps1 -Path out\<时间>\wddm\rk3588gpu_umd.dll
  pwsh -NoProfile -File umdfwd\peview.ps1 -Quiet -Path 'out\<时间>\wddm\rk3588gpu_umd_arm64.dll;out\<时间>\wddm\rk3588gpu_umd_x64.dll'
  pwsh -NoProfile -File C:\rock5t\tmp\peview.ps1 -Quiet -Path C:\Windows\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_<hash>\rk3588gpu_umd.dll
#>
[CmdletBinding(PositionalBinding = $false)]
param(
  [string[]]$Path = @(),
  [switch]$Quiet
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

function Get-PeViews([string]$File) {
  $b = [IO.File]::ReadAllBytes($File)
  if ($b.Length -lt 0x40 -or $b[0] -ne 0x4D -or $b[1] -ne 0x5A) { throw "$File is not a PE (no MZ)" }
  $pe = [BitConverter]::ToInt32($b, 0x3C)
  if ([BitConverter]::ToUInt32($b, $pe) -ne 0x00004550) { throw "$File is not a PE (no PE signature)" }
  $nsec = [BitConverter]::ToUInt16($b, $pe + 6)
  $optsz = [BitConverter]::ToUInt16($b, $pe + 20)
  $opt = $pe + 24
  $magic = [BitConverter]::ToUInt16($b, $opt)
  # PE32 与 PE32+ 的数据目录起点不同；节表、导出目录和 RVA 寻址规则相同。
  if ($magic -eq 0x20B) { $ndirOff = 108; $ddirOff = 112 }
  elseif ($magic -eq 0x10B) { $ndirOff = 92; $ddirOff = 96 }
  else { throw "$File has unsupported optional-header magic 0x$('{0:X}' -f $magic)" }
  $sizeOfImage = [BitConverter]::ToUInt32($b, $opt + 56)
  $sizeOfHeaders = [BitConverter]::ToUInt32($b, $opt + 60)
  $ndir = [BitConverter]::ToUInt32($b, $opt + $ndirOff)
  $ddir = $opt + $ddirOff
  # 按节铺开成映像（RVA 直接寻址；原生视图读它，EC 视图读它的副本 + ARM64X 重定位）
  $img = [byte[]]::new($sizeOfImage)
  [Array]::Copy($b, 0, $img, 0, [Math]::Min([int64]$sizeOfHeaders, [int64]$b.Length))
  $secs = @()
  for ($i = 0; $i -lt $nsec; $i++) {
    $s = $opt + $optsz + 40 * $i
    $vsz = [BitConverter]::ToUInt32($b, $s + 8); $va = [BitConverter]::ToUInt32($b, $s + 12)
    $rsz = [BitConverter]::ToUInt32($b, $s + 16); $rp = [BitConverter]::ToUInt32($b, $s + 20)
    $secs += [pscustomobject]@{ Va = $va; Raw = $rp }
    $n = [Math]::Min([Math]::Min([int64]$rsz, [int64]$vsz), [int64]($b.Length - $rp))
    if ($n -gt 0 -and $va + $n -le $sizeOfImage) { [Array]::Copy($b, $rp, $img, $va, $n) }
  }
  $dirRva = { param([byte[]]$m, [int]$k) if ($k -lt $ndir) { [BitConverter]::ToUInt32($m, $ddir + 8 * $k) } else { 0 } }
  $dirSize = { param([byte[]]$m, [int]$k) if ($k -lt $ndir) { [BitConverter]::ToUInt32($m, $ddir + 8 * $k + 4) } else { 0 } }
  $cstr = { param([byte[]]$m, [uint32]$rva) $e = $rva; while ($e -lt $m.Length -and $m[$e] -ne 0) { $e++ }; [Text.Encoding]::ASCII.GetString($m, $rva, $e - $rva) }

  # 装载配置：CHPE 元数据指针（+0xC8）与 DVRT 位置（+0xE0 / +0xE4）[SDK: um\winnt.h]
  $chpe = $false; $relocs = [Collections.Generic.List[object]]::new(); $deltas = 0
  $lc = if ($magic -eq 0x20B) { & $dirRva $img 10 } else { 0 }
  if ($lc -ne 0 -and $lc + 4 -le $sizeOfImage) {
    $lcSize = [BitConverter]::ToUInt32($img, $lc)
    if ($lcSize -ge 0xD0) { $chpe = [BitConverter]::ToUInt64($img, $lc + 0xC8) -ne 0 }
    if ($lcSize -ge 0xE8) {
      $dvOff = [BitConverter]::ToUInt32($img, $lc + 0xE0)
      $dvSec = [BitConverter]::ToUInt16($img, $lc + 0xE4)
      if ($dvSec -ge 1 -and $dvSec -le $secs.Count) {
        $t = $secs[$dvSec - 1].Raw + $dvOff
        $ver = [BitConverter]::ToUInt32($b, $t); $tsize = [BitConverter]::ToUInt32($b, $t + 4)
        if ($ver -ne 1) { throw "$File : DVRT version $ver (only version 1 is handled)" }
        $p = $t + 8; $tend = $p + $tsize
        while ($p + 12 -le $tend) {
          $sym = [BitConverter]::ToUInt64($b, $p); $bsz = [BitConverter]::ToUInt32($b, $p + 8)
          $q = $p + 12; $qend = $q + $bsz
          if ($sym -eq 6) {
            while ($q + 8 -le $qend) {
              $page = [BitConverter]::ToUInt32($b, $q); $blk = [BitConverter]::ToUInt32($b, $q + 4)
              if ($blk -lt 8) { break }
              $r = $q + 8; $rend = $q + $blk
              while ($r + 2 -le $rend) {
                $h = [BitConverter]::ToUInt16($b, $r); $r += 2
                if ($h -eq 0) { break }   # 块尾补齐
                $type = ($h -shr 12) -band 3; $sz = 1 -shl (($h -shr 14) -band 3); $rva = $page + ($h -band 0xFFF)
                if ($type -eq 1) { $v = [uint64]0; for ($k = 0; $k -lt $sz; $k++) { $v = $v -bor ([uint64]$b[$r + $k] -shl (8 * $k)) }; $relocs.Add([pscustomobject]@{ Rva = $rva; Size = $sz; Value = $v }); $r += $sz }
                elseif ($type -eq 0) { $relocs.Add([pscustomobject]@{ Rva = $rva; Size = $sz; Value = [uint64]0 }) }
                elseif ($type -eq 2) { $deltas++; $r += 2 }
                else { throw "$File : ARM64X fixup type $type at RVA 0x$('{0:X}' -f $rva) is not handled" }
              }
              $q += $blk
            }
          }
          $p = $qend
        }
      }
    }
  }
  $machine0 = [BitConverter]::ToUInt16($img, $pe + 4)
  $arm64x = ($machine0 -eq 0xAA64 -and $chpe -and $relocs.Count -gt 0)
  $mname = { param([int]$m) switch ($m) { 0xAA64 { 'arm64' } 0x8664 { 'x64' } 0xA641 { 'arm64ec' } 0x14C { 'x86' } default { '0x{0:X}' -f $m } } }

  $readExports = {
    param([byte[]]$m)
    $er = & $dirRva $m 0; $es = & $dirSize $m 0
    $list = [Collections.Generic.List[object]]::new()
    if ($er -eq 0) { return , $list }
    $nnames = [BitConverter]::ToUInt32($m, $er + 0x18)
    $aFun = [BitConverter]::ToUInt32($m, $er + 0x1C); $aNam = [BitConverter]::ToUInt32($m, $er + 0x20); $aOrd = [BitConverter]::ToUInt32($m, $er + 0x24)
    for ($i = 0; $i -lt $nnames; $i++) {
      $name = & $cstr $m ([BitConverter]::ToUInt32($m, $aNam + 4 * $i))
      $ord = [BitConverter]::ToUInt16($m, $aOrd + 2 * $i)
      $f = [BitConverter]::ToUInt32($m, $aFun + 4 * $ord)
      $fwd = if ($f -ge $er -and $f -lt $er + $es) { & $cstr $m $f } else { $null }
      $list.Add([pscustomobject]@{ Name = $name; Rva = $f; Forward = $fwd })
    }
    return , $list
  }
  $readImports = {
    # 导入表（数据目录 1）：只取 DLL 名。ARM64X 的 EC 视图有自己的导入目录（dumpbin /imports
    # 只读原生视图），垫片核对要看两个视图各自的导入。
    param([byte[]]$m)
    $ir = & $dirRva $m 1
    $list = [Collections.Generic.List[string]]::new()
    if ($ir -eq 0) { return , $list }
    for ($d = $ir; $d + 20 -le $m.Length; $d += 20) {
      if ([BitConverter]::ToUInt32($m, $d + 16) -eq 0 -and [BitConverter]::ToUInt32($m, $d + 12) -eq 0) { break }  # 全零尾描述符
      $nameRva = [BitConverter]::ToUInt32($m, $d + 12)
      if ($nameRva -eq 0) { break }
      $list.Add((& $cstr $m $nameRva))
    }
    return , $list
  }
  $views = @()
  $chpeFlag = [int]$chpe
  $views += [pscustomobject]@{ View = 'native'; Machine = (& $mname $machine0); Arm64X = [int]$arm64x; Chpe = $chpeFlag; Exports = (& $readExports $img); Imports = (& $readImports $img) }
  if ($arm64x) {
    $ec = [byte[]]$img.Clone()
    foreach ($x in $relocs) { for ($k = 0; $k -lt $x.Size; $k++) { $ec[$x.Rva + $k] = [byte](($x.Value -shr (8 * $k)) -band 0xFF) } }
    $views += [pscustomobject]@{ View = 'ec'; Machine = (& $mname ([BitConverter]::ToUInt16($ec, $pe + 4))); Arm64X = 1; Chpe = $chpeFlag; Exports = (& $readExports $ec); Imports = (& $readImports $ec) }
  }
  return [pscustomobject]@{ File = $File; Size = $b.Length; Arm64X = [int]$arm64x; Relocs = $relocs.Count; Deltas = $deltas; Views = $views }
}

# pwsh -File 下数组参数不按逗号拆：多个文件用分号隔开（同 appsel-procs.ps1 -Exe 的写法）
foreach ($f in @($Path | ForEach-Object { $_ -split ';' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })) {
  $full = [IO.Path]::GetFullPath($f)
  $r = Get-PeViews $full
  $fver = [Diagnostics.FileVersionInfo]::GetVersionInfo($full).FileVersion
  if (-not $fver) { $fver = 'none' }
  'FILE {0} size={1} sha256={2} filever={3}' -f $full, $r.Size, (Get-FileHash -LiteralPath $full -Algorithm SHA256).Hash.ToLower(), $fver
  foreach ($v in $r.Views) {
    $fw = @($v.Exports | Where-Object { $_.Forward })
    $targets = @($fw | ForEach-Object { $_.Forward.Substring(0, $_.Forward.LastIndexOf('.')) } | Sort-Object -Unique)
    'VIEW {0} machine={1} arm64x={2} chpe={3} exports={4} forwarded={5} targets={6} imports={7}' -f $v.View, $v.Machine, $v.Arm64X, $v.Chpe, $v.Exports.Count, $fw.Count, $(if ($targets.Count) { $targets -join ',' } else { '-' }), $(if ($v.Imports.Count) { $v.Imports -join ',' } else { '-' })
    if (-not $Quiet) {
      foreach ($e in $v.Exports) { if ($e.Forward) { 'EXPORT {0} {1} -> {2}' -f $v.View, $e.Name, $e.Forward } else { 'EXPORT {0} {1} @0x{2:X}' -f $v.View, $e.Name, $e.Rva } }
    }
  }
}
