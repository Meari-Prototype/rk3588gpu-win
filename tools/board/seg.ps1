# IDD 取证用：按行号截内核日志段（驱动还开着文件，要共享读）
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param([string]$Src, [int]$Skip, [string]$Dst)
$fs = [System.IO.FileStream]::new($Src, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
$sr = [System.IO.StreamReader]::new($fs)
$sw = [System.IO.StreamWriter]::new($Dst)
$n = 0
$kept = 0
while ($null -ne ($line = $sr.ReadLine())) {
    $n++
    if ($n -gt $Skip) { $sw.WriteLine($line); $kept++ }
}
$sw.Close()
$sr.Close()
"$Src total=$n kept=$kept"
