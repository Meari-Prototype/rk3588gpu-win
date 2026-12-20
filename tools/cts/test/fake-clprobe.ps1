# fake-clprobe.ps1：冒充 clprobe -loader，给 run-opencl-cts.ps1 的自测喂平台表。
# 输出照 clprobe 的 -loader 格式写：平台一节每行 "platform[<序号>] name=<名字>"，
# 设备一节每行 "device[<平台>.<设备>] name=<名字>"，driver version 缩进两格放在设备下面。
# 两节分开放这一点是照真程序抄的：真程序就是先列完所有平台，再逐个平台列设备。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：CMP-CTS
param(
  # one：只有一个平台的 driver version 含自测的提交号（序号是 1，用来核对按序号选平台）；
  # none：一个都不含；same：两个都含且 driver version 完全相同（取第一个）；
  # two：两个都含但版本不同（脚本要停下）；fail：clprobe 自己失败，列不出平台
  [ValidateSet('one', 'none', 'same', 'two', 'fail')][string]$Mode = 'one'
)
$ErrorActionPreference = 'Stop'

function Out([string]$Text) { [Console]::WriteLine($Text) }

# clprobe 自己失败时的输出，照真程序载入失败的样子写（见 docs/compute/opencl-testing/clprobe/testing.md）
if ($Mode -ceq 'fail') {
  Out 'clprobe 1.0 (fake)'
  Out 'mode=loader dll=C:\cts\20261029-041929\OpenCL.dll'
  Out '== load'
  Out '   FAIL step=LoadLibraryW object=C:\cts\20261029-041929\OpenCL.dll param=-loader werr=126 (Win32 error)'
  Out 'TEST load FAIL'
  Out 'TEST platforms FAIL'
  Out '   not run: load failed'
  Out 'TEST devices FAIL'
  Out '   not run: load failed'
  Out 'RESULT pass=0 fail=6 exit=1'
  exit 1
}

function Write-Platform([int]$Index, [string]$Name, [string]$Vendor) {
  Out ("platform[{0}] name={1}" -f $Index, $Name)
  Out ("   vendor     {0}" -f $Vendor)
  Out '   version    OpenCL 3.0 '
  Out '   profile    FULL_PROFILE'
  Out '   icd suffix '
}

function Write-Device([int]$Index, [string]$Vendor, [string]$Driver) {
  Out ("   platform[{0}]: 1 device(s)" -f $Index)
  Out ("device[{0}.0] name=fake device" -f $Index)
  Out ("   vendor               {0}" -f $Vendor)
  Out '   type                 GPU (0x00000004)'
  Out '   version              OpenCL 3.0 '
  Out ("   driver version       {0}" -f $Driver)
  Out '   opencl c version     OpenCL C 1.2 '
}

Out 'clprobe 1.0 (fake)'
Out 'mode=loader dll=OpenCL.dll'
Out '== load'
Out '   module C:\WINDOWS\SYSTEM32\OpenCL.dll'
Out 'TEST load PASS'
Out '== platforms'
switch ($Mode) {
  'one' { Out '   2 platform(s)' }
  'none' { Out '   1 platform(s)' }
  'same' { Out '   2 platform(s)' }
  'two' { Out '   2 platform(s)' }
}
if ($Mode -eq 'one') {
  Write-Platform 0 'Some Other OpenCL' 'Vendor A'
  Write-Platform 1 'rusticl' 'Mesa/X.org'
} elseif ($Mode -eq 'none') {
  Write-Platform 0 'rusticl' 'Mesa/X.org'
} else {
  Write-Platform 0 'rusticl' 'Mesa/X.org'
  Write-Platform 1 'rusticl' 'Mesa/X.org'
}
Out 'TEST platforms PASS'
Out '== devices'
if ($Mode -eq 'one') {
  Write-Device 0 'Vendor A' '3.0.7'
  Write-Device 1 'Mesa/X.org' '26.0.8 (git-0e128d7e5b)'
} elseif ($Mode -eq 'none') {
  Write-Device 0 'Mesa/X.org' '26.0.8 (git-1111111111)'
} elseif ($Mode -eq 'same') {
  Write-Device 0 'Mesa/X.org' '26.0.8 (git-0e128d7e5b)'
  Write-Device 1 'Mesa/X.org' '26.0.8 (git-0e128d7e5b)'
} else {
  Write-Device 0 'Mesa/X.org' '26.0.8 (git-0e128d7e5b)'
  Write-Device 1 'Mesa/X.org' '26.0.9 (git-0e128d7e5b)'
}
Out 'TEST devices PASS'
Out 'RESULT pass=6 fail=0 exit=0'
exit 0
