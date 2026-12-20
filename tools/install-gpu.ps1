# install-gpu.ps1：板上管理员运行：校验包 → 放 ACPITABL.DAT（已有就备份并停下；只有 -SsdtReplace 才备份后覆盖）→ 装前备份 → 临时信任测试证书显式切换驱动
#   （WDDM / MCDM / KMDF 留档包）→ 装后核对 → 失败回退到 KMDF 留档包 → 删证书 → 提示重启。
#   旧显示路径已退役：没有 -Variant disp（只装 <包>\disp\rk3588disp.inf 的那种装法）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-SET
<#
.SYNOPSIS
  在 ROCK 5T 的 Windows 上（管理员 pwsh，SSH 里的 meari 就是）安装 gpu-win 的测试 SSDT 和 rk3588gpu 驱动包。
  WDDM 包：包有 wddm\ 与 mcdm\ 两个变体，同 _HID 的包之间**永远显式切换**。
  旧显示路径的回退包把 disp\ 与 -Variant disp 留在它自己的脚本里；本脚本不再装 HDMI 显示驱动。

.DESCRIPTION
  在包目录里运行，或用 -PackageDir 指包目录（包 = tools\build.ps1 的输出目录，板上约定 C:\rock5t\drivers\rk3588gpu\<版本>\）：
    pwsh -NoProfile -File <包>\install-gpu.ps1 [-Variant wddm|mcdm] [-PackageDir <包>] [-DriverOnly | -SsdtOnly] [-NoAudioNodes] [-NoRestart]
  包的形态自动识别：
    * wddm/mcdm 包（<包>\wddm\rk3588gpu.inf、<包>\mcdm\rk3588gpu-mcdm.inf 存在）：按 -Variant（缺省 wddm）装对应子目录；
    * KMDF 包（<包>\rk3588gpu.inf 平铺、INF 里有 [*.Wdf] 段）：按 KMDF 的装法装（
      "KMDF 回退包仍保留原逻辑"）；-Variant 不适用（显式给了就报错）。run-stage2-t4a.ps1 的回退一步就是这样调本脚本。
  步骤：
    1. 校验包：SHA256SUMS 里每个文件的哈希；要用到的文件必须都在 SHA256SUMS 里；确认测试签名已开；核对包里固件哈希（只警告）。
    2. SSDT（-DriverOnly 时跳过）：缺省选包根 ACPITABL.DAT（含两个 HDMI 音频节点）；-NoAudioNodes 改选
       ACPITABL-no-audio.DAT。System32\ACPITABL.DAT 不存在则 reg save SYSTEM 后放入；相同不动；不同则备份，
       缺省停止（只给 install-resident.ps1 用的 -SsdtReplace 才备份后换成选中的表，并以 3010 结束）。
    3. 驱动（-SsdtOnly 时跳过）：
       a. 装前备份到 <GpuRoot>\backup\<时间>\driver\：pnputil /enum-drivers、设备属性、服务键 rk3588gpu/rk3588gpuc 与
          Control\GraphicsDrivers 的 reg export。
       b. 只在 KMDF 驱动正在跑（设备类 = System）时：GPU 被驱动上过电就先 gpudiag power off（KMDF 包的原有逻辑）；WDDM 版的
          电源归驱动自己管，不做。
          wddm 变体（Display 类）在装包之前核对全局开关
          HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\DisableAutoAcpiPostDeivce（拼写就是 Deivce）：
          Parameters\GpuDisplay 非 0（缺省，显示配置）时它要是 REG_DWORD 0，add-driver 自己那次设备启动就把本设备
          记成 POST 设备并撤销基本显示回退，升级只剩这一次设备重启；GpuDisplay = 0（render-only）时它要是 1，
          否则 StartAdapter 回 0xC01E0004（Code 43）。已是目标值只记一行；要改时 reg.exe 写并读回，写不进就以失败
          退出，什么都不装。mcdm、KMDF 包、-SsdtOnly、-VerifyOnly、uninstall-gpu.ps1 都不碰它，卸载也不删
          （删值命令见 tools/README.md）。
       c. 显式切换：测试证书临时进 LocalMachine\Root 与 TrustedPublisher → pnputil /add-driver <inf> /install →
          设备的 DriverInfPath 不是新包时 UpdateDriverForPlugAndPlayDevicesW(INSTALLFLAG_FORCE|NONINTERACTIVE) 强制绑定 →
          finally 删证书。
       d. 设备在：已是新包、状态 OK、DriverVersion == 包版本、没给 -DriverOnly、且驱动这一步没要求重启 → 跳过重启；
          否则 pnputil /restart-device，等回到 OK（最多 60 s）。-NoRestart 跳过。
       e. 装后核对（wddm/mcdm 包）：装前设备类与目标类是 Display 与 ComputeAccelerator 互换（形态互换）时，新类要重启才生效，
          现场设备常是 status Error、problem code 43。这时不按状态、问题码与类枚举判，只判设备是否已绑到本包的 INF 与版本：
          绑上 → 写一行原类、目标类与重启后生效，判 reboot pending，不回退，退出码 3010；没绑上 → 失败，按 f 回退。
          这一判定排在 -NoRestart（不核对）与"驱动这一步要求了重启"之前：install-resident.ps1 用 -NoRestart 调本脚本时同样判。
          类相同（同形态装包、覆盖升级）时照下面判：
          驱动这一步要求了重启（pnputil /add-driver 3010、强制更新 rebootRequired、restart-device 3010）
          → 判 reboot pending：不核对、不回退，退出码 3010。否则：设备 OK 且 problem code 0；设备类 = Display
          （mcdm：ComputeAccelerator）且 pnputil /enum-devices /class <类> 列出它；DriverInfPath = 新包；DriverVersion = 包版本；
          服务键 Type=1、Start=3、Group=Video；固件在服务键 ImagePath 同目录（驱动库）且与包里同哈希；
          之前的包（INF 里还有 Gpu_Firmware_CopyFiles）与 ImagePath 不是绝对路径时改判旧落点
          %SystemRoot%\System32\drivers\rk3588gpu\mali_csffw.bin；Parameters\FirmwarePath 缺席不算问题（新 INF 用 DelReg
          删掉旧值），写在注册表里却读不出内容才算；wddm 另核运行映像：包内 kmtprobe-arm64.exe enum 看到 ours=1 的适配器
          （按适配器类型只认 render=1 display=0 indirect=0 的那一个、要恰 1 个且 UMD 是本包 FileRepository
          里的——IDD 的间接显示适配器也答 ours=1，不算；Parameters\GpuDisplay = 1 时改认 display=1、源数 ≥ 1；kmtprobe 输出缺类型行时放宽成"≥ 1 个、每个的 UMD 都是本包的"，
          输出行写明用的哪种判定；kmtprobe 自己的 RESULT 只照抄不判）。以上任一不成立 = 失败。另记（只警告，不判失败）：软件键 FeatureScore = 0xD1（wddm）；UserModeDriverName
          只对 wddm 查（mcdm 不查）：期望 3 项都是新包 FileRepository 目录下的 rk3588gpu_umd.dll，
          且 DLL 与旁边的 rk_umd_deny.txt 在（拒绝名单）；三件式包另要 rk3588gpu_umd_arm64.dll / rk3588gpu_umd_x64.dll 在同目录；
          带 -WithD3d12 的包（wddm\ 有 rk3588gpu_umd12.dll）按 4 项核对：前 3 项同上，第 4 项 = %13%\rk3588gpu_umd12.dll
          （D3D12 垫片，docs\d3d12\loading\build-load\），同目录还应有 rk3588gpu_umd12_arm64.dll / rk3588gpu_umd12_x64.dll
          两份实体；不带时仍按 3 项。项数或取值不对都警告（Get-UmdRegVerdict，install-resident.ps1 第 5 步是同一规则）。
    wddm 包的 UMD 件数随包识别——wddm\ 有 rk3588gpu_umd_arm64.dll 或 rk3588gpu_umd_x64.dll 就是三件式（ARM64X 转发
    rk3588gpu_umd.dll + 两份真 UMD），第 1 步要求三件都在 SHA256SUMS 里；都没有就是旧的单件式，只要
    rk3588gpu_umd.dll。所以本脚本拿旧包覆盖升级（回退到单件式）不受影响。
    wddm\ 另有 rk3588gpu_umd_x86.dll 就是四件式，第 1 步四件都要；装后另核 UserModeDriverNameWow = 3 × 同目录的
    rk3588gpu_umd_x86.dll（之前的包核 3 × rk3588gpu_umd.dll）；wddm\ 另有 rk3588gpu_umd12_x86.dll（D3D12 的 x86 实体）时
    按 4 项核，第 4 项 = 同目录的它。只警告，同 UserModeDriverName。
    常驻配置（wddm + UMD + IDD）的安装 / 覆盖升级入口是包根的 install-resident.ps1，它按组件调本脚本
    （-Variant wddm -DriverOnly -NoRollback）。本脚本没有 disp 变体；常驻安装脚本也不再
    装 disp，也没有 -Display 参数；旧显示路径的装法与 switch-to-legacy 不再受支持。
          KMDF 包：gpudiag state 读到的运行版本 ≠ 包版本，或读不到运行版本而驱动这一步要求过重启 → 同样判 reboot pending（3010）。
       f. 失败 → 回退：-RollbackPackage（缺省值见 param 段的 -RollbackPackage，按 KMDF 留档包）强制更新回去并
          restart-device，然后以失败退出（-NoRollback 不回退；本次装的就是 KMDF 包时不回退）。c～e 任一步抛异常同样算失败：
          异常文字进日志，设备在就回退，照常做第 4、5 步。
       g. 新包确认在用后，删驱动库里**同一变体**（同 INF 名且同设备类）的旧包（不带 /uninstall、不带 /force）；其它变体
          （KMDF 留档、另一个 WDDM 变体）留在库里供显式切换。
    4. 工具：gpudiag.ps1、run-stage0.ps1、run-stage2-t4a.ps1、run-stage2-t4b.ps1、recover.sh、uninstall-gpu.ps1、
       install-gpu.ps1 拷到 <GpuRoot>\tools\；包里的 kmtprobe-arm64.exe 拷成 <GpuRoot>\tools\kmtprobe.exe（run-stage2-t4a.ps1 按这个名字找）。
       驱动日志 rk3588gpu-kernel.log > 8 MB 时改名轮转。
    4b. Vulkan ICD：包里有 vulkan\（mesa PanVK 包）且非 -SsdtOnly、非 -NoVulkan、非 -NoKhronos 时，跑
        <包>\vulkan\install-vulkan.ps1 -Pkg <包>\vulkan（它自己核包 → 拷 C:\rock5t\gpu\vulkan\ → 注册 HKLM\SOFTWARE\Khronos\Vulkan\Drivers）；
        退出码非 0 只记 WARN，不改本脚本退出码。没有 vulkan\ 记 (no vulkan\ in the package)。-VerifyOnly 在第 1 步顺带核对
        vulkan 包（"pkg" 行必须全 ok；装前 installed/registry MISSING 属预期）。
        -NoKhronos（与 -NoVulkan 的区别：-NoVulkan 只是"本次不装"，板上已有的 Khronos 注册留着；
        -NoKhronos = 不装 + 用板上现成的 install-vulkan.ps1 -Uninstall 清掉 Khronos 值与 C:\rock5t\gpu\vulkan\——
        Vulkan 从此只靠 wddm 的 rk3588gpu.inf 在 %13% 的注册）。之后 GPU 适配器的软件键没有 VulkanDriverName 时打
        WARN（这种情况等于没有 Vulkan）。
    4c. OpenCL 的 Khronos 全局键（只计算变体；-SsdtOnly 时跳过）：-Variant mcdm 时把包里 wddm\ 的四件
        （RusticlOpenCL.dll 垫片与 RusticlOpenCL_arm64/_x64/_x86 三份实体）拷到 <GpuRoot>\opencl\，再写两把键——
        HKLM\SOFTWARE\Khronos\OpenCL\Vendors（值名 <GpuRoot>\opencl\RusticlOpenCL.dll）与
        HKLM\SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors（值名 …\RusticlOpenCL_x86.dll），类型 REG_DWORD、数据 0——
        读回核对后打一行 "opencl khronos: …"。wddm 与 KMDF 包反过来删这两个值与 <GpuRoot>\opencl\：它们的 OpenCL 由
        INF 在 %13% 注册，同一个 DLL 按两个路径会被加载器算成两个平台。删完值后键里既没有别的值也没有子键时连键一起删，
        再逐级向上删同样为空的 Khronos\OpenCL 与 Khronos 两级（写值时一并建出的），不越过 Khronos 一级；
        还有别的厂商的值或子键时键留着，并写一行留着的原因。拷不全或写不进只记 WARN、不改本脚本退出码，
        第 5 步结尾汇总成一行 WARN。
    5. 打印设备状态与"是否需要重启"。脚本**不自己重启**（C:\rock5t\tools\rock5t-boot.ps1 -Target windows）。
  全程输出同时写到 <GpuRoot>\logs\install-<时间>.log。退出码：0 = 成功；3010 = reboot pending（驱动这一步要求重启，没核对、
  没回退；或形态互换、设备已绑到本包，新类重启后生效；重启后用同一个包再跑一次本脚本）；
  1 = 失败（已尝试回退时日志里有回退结果；参数/前置检查抛出的终止错误也是 1）。

  回退（人工）：uninstall-gpu.ps1 -Rollback（切回留档 KMDF 包再删wddm/mcdm 包）；Windows 开不了机：Armbian 下 recover.sh。

.PARAMETER Variant
  wddm（缺省，Display 类）或 mcdm（ComputeAccelerator 类，D3 退路）。只对wddm/mcdm 包有效。wddm 会在装包前按
  Parameters\GpuDisplay 核对全局开关 DisableAutoAcpiPostDeivce（见步骤 3b）。
.PARAMETER PackageDir
  包目录；缺省 = 本脚本所在目录。
.PARAMETER RollbackPackage
  装后核对失败时回退用的 KMDF 留档包目录（平铺 rk3588gpu.sys/.inf/.cat）；缺省值见 param 段。
.PARAMETER NoRollback
  装后核对失败时不回退（只报告）。
.PARAMETER DriverOnly
  只换驱动、不动 SSDT（换版本迭代用；之后会 pnputil /restart-device）。
.PARAMETER SsdtOnly
  只放 System32\ACPITABL.DAT、不动驱动。
.PARAMETER NoAudioNodes
  安装包根 ACPITABL-no-audio.DAT，不声明两个 HDMI 音频 I2S 节点；缺省安装含这两个节点的 ACPITABL.DAT。
  目标文件名仍是 System32\ACPITABL.DAT。比较、备份、停止与 -SsdtReplace 替换规则不变。
.PARAMETER SsdtReplace
  只给 install-resident.ps1 用，必须与 -SsdtOnly 一起给：System32\ACPITABL.DAT 与包里的不同时，先备份旧表到
  <GpuRoot>\backup\<时间>\ACPITABL.DAT 再换成包里的表，并在末尾以 3010 要求重启。缺省（不给本开关）仍是备份后停下。
.PARAMETER NoVulkan
  跳过包里 vulkan\ 的安装与核对（PanVK ICD 是可选内容，缺省有就装）。
.PARAMETER NoKhronos
  跳过 4b 并清掉板上已有的 Khronos 注册（install-vulkan.ps1 -Uninstall）。与 -NoVulkan 的区别见 4b 段。
.PARAMETER NoRestart
  装完不 pnputil /restart-device（新映像要等下次设备重启或系统重启才加载）。
.PARAMETER GpuRoot
  板上工作目录，缺省 C:\rock5t\gpu（logs\、backup\、tools\ 都在它下面）。
.PARAMETER VerifyOnly
  只做第 1 步（校验包），不要管理员、不改系统、不写日志文件；电脑上部署前也可以用。
.PARAMETER PackageVerified
  只给 install-resident.ps1 用：同一次运行里它已对同一个包目录跑过 -VerifyOnly（整包 SHA256SUMS 逐个哈希）且通过。
  第 1 步只核这次要装的文件（驱动 INF、CAT、SYS、证书、固件、UMD 各件与拒绝名单，或 -SsdtOnly 的 ACPI 表）的哈希，
  不再把整包一百多个文件哈希一遍；SHA256SUMS 里列出的文件照旧逐个核对在不在。核不过照样停。
.PARAMETER RepairLogAcl
  只给 install-resident.ps1 用：强制对 <GpuRoot>\logs 下的每个日志文件重做一遍访问控制表，
  不跳过已正确的文件。不给时只修访问控制表不符的文件。
.PARAMETER LogAclDone
  只给 install-resident.ps1 用：同一次运行里它的第 1b 步已给 <GpuRoot>\logs 装好访问控制表并读回通过。本脚本不再装一遍
  （几千个日志文件逐个换表，开发板实测约 25 秒），写一行说明。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [ValidateSet('wddm', 'mcdm')][string]$Variant = 'wddm',
  [string]$PackageDir = '',
  [string]$RollbackPackage = 'C:\rock5t\drivers\rk3588gpu\0.0.1008.1840',
  [switch]$NoRollback,
  [switch]$DriverOnly,
  [switch]$SsdtOnly,
  [switch]$NoAudioNodes,
  [switch]$SsdtReplace,
  [switch]$NoVulkan,
  [switch]$NoKhronos,
  [switch]$NoRestart,
  [switch]$VerifyOnly,
  [switch]$PackageVerified,
  [switch]$LogAclDone,
  [switch]$RepairLogAcl,
  [string]$GpuRoot = 'C:\rock5t\gpu'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 驱动库中按 INF 文件名模式查找已导入的驱动包（缺省匹配两个 GPU 变体的 INF）。
function Get-GpuPackages([string]$InfLike = '*\rk3588gpu*.inf') {
  @(Get-WindowsDriver -Online | Where-Object { $_.PSObject.Properties['OriginalFileName'] -and $_.OriginalFileName -like $InfLike })
}
# 运行原生命令并将全部输出逐行写入控制台与日志（与 Invoke-Native 格式一致），同时返回退出码与输出行。
function Invoke-NativeCapture([string]$exe, [string[]]$a) {
  Say ("> $exe " + ($a -join ' '))
  $o = @(& $exe @a 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  foreach ($l in $o) { Say ("  " + $l.TrimEnd()) }
  Say "  (exit $code)"
  return [pscustomobject]@{ Code = $code; Lines = $o }
}
# 从 pnputil /add-driver 的输出文本中解析本次导入或复用的驱动库发布名（形如 oem67.inf）。
# 优先匹配英文标签 Published Name，未命中时再匹配任意冒号后单独出现的 oemNN.inf（兼容本地化系统输出）。
function Resolve-PnpUtilPublishedName {
  param([AllowNull()][string[]]$Lines)
  foreach ($l in @($Lines)) {
    if ("$l" -match '(?i)^\s*Published\s+Name\s*:\s*(oem\d+\.inf)\s*$') {
      return $Matches[1].ToLowerInvariant()
    }
  }
  foreach ($l in @($Lines)) {
    if ("$l" -match '(?i)^\s*[^:\r\n]+:\s*(oem\d+\.inf)\s*$') {
      return $Matches[1].ToLowerInvariant()
    }
  }
  return $null
}
# 从驱动库枚举结果中定位刚导入的驱动包：
# 1. 优先按 pnputil 输出中的发布名（oemNN.inf）精确命中，避免同 INF 哈希多包冲突及历史残缺路径干扰；
# 2. 发布名缺失或未命中时回落到安全 INF 哈希匹配，先校验路径存在且可读，跳过残缺的历史包；
# 3. 同版本或同日重编导致多份同 INF 哈希包并存时，先比对同目录 .cat 与 .sys 哈希，仍有多项时按 oem 编号与写入时间取最新。
function Select-StoreDriverPackage {
  param(
    [AllowNull()][object[]]$Packages,
    [string]$SourceInfPath,
    [AllowNull()][string[]]$PnpUtilLines = $null
  )
  $pkgs = @($Packages | Where-Object { $null -ne $_ })
  if ($pkgs.Count -eq 0) { return $null }

  $published = Resolve-PnpUtilPublishedName -Lines $PnpUtilLines
  if ($published) {
    $byPub = @($pkgs | Where-Object { $_.PSObject.Properties['Driver'] -and "$($_.Driver)" -ieq $published }) | Select-Object -First 1
    if ($byPub) { return $byPub }
  }

  if (-not $SourceInfPath -or -not (Test-Path -LiteralPath $SourceInfPath -PathType Leaf)) { return $null }
  $infHash = (Get-FileHash -LiteralPath $SourceInfPath -Algorithm SHA256).Hash

  $matched = [Collections.Generic.List[object]]::new()
  foreach ($p in $pkgs) {
    if (-not $p.PSObject.Properties['OriginalFileName']) { continue }
    $orig = "$($p.OriginalFileName)"
    if (-not $orig -or -not (Test-Path -LiteralPath $orig -PathType Leaf)) { continue }
    try {
      if ((Get-FileHash -LiteralPath $orig -Algorithm SHA256).Hash -eq $infHash) {
        $matched.Add($p)
      }
    } catch { continue }
  }
  if ($matched.Count -eq 0) { return $null }
  if ($matched.Count -eq 1) { return $matched[0] }

  $srcDir = Split-Path -Parent $SourceInfPath
  $companions = @(if ($srcDir -and (Test-Path -LiteralPath $srcDir -PathType Container)) {
    Get-ChildItem -LiteralPath $srcDir -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in '.cat', '.sys' }
  })
  $candidates = @($matched)
  if ($companions.Count -gt 0) {
    $srcCompHashes = @{}
    foreach ($cf in $companions) {
      try { $srcCompHashes[$cf.Name] = (Get-FileHash -LiteralPath $cf.FullName -Algorithm SHA256).Hash } catch { }
    }
    if ($srcCompHashes.Count -gt 0) {
      $exact = @(foreach ($p in $candidates) {
        $pDir = Split-Path -Parent "$($p.OriginalFileName)"
        $allSame = $true
        foreach ($name in $srcCompHashes.Keys) {
          $pf = Join-Path $pDir $name
          if (-not (Test-Path -LiteralPath $pf -PathType Leaf)) { $allSame = $false; break }
          try {
            if ((Get-FileHash -LiteralPath $pf -Algorithm SHA256).Hash -ne $srcCompHashes[$name]) { $allSame = $false; break }
          } catch { $allSame = $false; break }
        }
        if ($allSame) { $p }
      })
      if ($exact.Count -eq 1) { return $exact[0] }
      if ($exact.Count -gt 1) { $candidates = $exact }
    }
  }

  $ordered = @($candidates | Sort-Object -Descending -Property @(
    { if ($_.PSObject.Properties['Driver'] -and "$($_.Driver)" -match '(?i)^oem(\d+)\.inf$') { [int]$Matches[1] } else { -1 } },
    { try { (Get-Item -LiteralPath "$($_.OriginalFileName)" -ErrorAction Stop).LastWriteTimeUtc } catch { [datetime]::MinValue } }
  ))
  return $ordered[0]
}
# 显式安装并绑定驱动包：临时信任测试证书 → pnputil /add-driver /install → 在场设备仍用其他包或版本不符时强制绑定 → finally 移除证书。
# $InfLike：驱动库中按此模式查找新导入的包（缺省 *\rk3588gpu*.inf）。
# $TargetInstanceId / $TargetHardwareId：目标设备实例匹配式与强制绑定所用的硬件 ID（缺省取本脚本的 GPU 设备常量）。
# $PreserveExistingCert：安装前已在存储中的证书不移除，缺少证书文件时仅输出提示而不抛异常（供常驻安装脚本点源复用）。
# $RankedOnly：由 PnP 选择排名最高的驱动，调用方核对目标设备的安装结果。
# 返回 @{ Pkg = 驱动库中的新包对象; Reboot = 是否要求重启 }
function Install-DriverPackage(
  [string]$inf,
  [string]$cerPath,
  [string]$InfLike = '*\rk3588gpu*.inf',
  [string]$TargetInstanceId = '',
  [string]$TargetHardwareId = '',
  [switch]$PreserveExistingCert,
  [switch]$RankedOnly
) {
  if (-not $TargetInstanceId) { $TargetInstanceId = $InstanceId }
  if (-not $TargetHardwareId) { $TargetHardwareId = $HardwareId }
  if (-not (Test-Path -LiteralPath $inf -PathType Leaf)) { throw "INF file not found: $inf" }
  foreach ($p in Get-GpuPackages $InfLike) { Say ("  in store before: {0} {1} {2} {3}" -f $p.Driver, $p.Version, $p.ClassName, $p.OriginalFileName) }
  $stores = 'Root', 'TrustedPublisher'
  $res = @{ Pkg = $null; Reboot = $false }
  $cert = $null
  $certAdded = @()
  if ($PreserveExistingCert) {
    if (Test-Path -LiteralPath $cerPath) {
      $cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new($cerPath)
      Say "  test certificate $($cert.Subject) $($cert.Thumbprint): trusted only while installing"
      try {
        foreach ($s in $stores) {
          $x = [Security.Cryptography.X509Certificates.X509Store]::new($s, 'LocalMachine')
          $x.Open('ReadWrite')
          try {
            if (@($x.Certificates | Where-Object { $_.Thumbprint -eq $cert.Thumbprint }).Count -eq 0) {
              $x.Add($cert); $certAdded += $s
            }
          } finally { $x.Close() }
        }
      } catch {
        foreach ($s in $certAdded) {
          $x = [Security.Cryptography.X509Certificates.X509Store]::new($s, 'LocalMachine')
          $x.Open('ReadWrite')
          try { $x.Remove($cert) } finally { $x.Close() }
        }
        throw
      }
    } else {
      Say '  no rock5t-driver-test.cer in the package: pnputil may refuse the package signature'
    }
  } else {
    $cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new($cerPath)
    Say "  test certificate $($cert.Subject) $($cert.Thumbprint): trusted only while installing"
    foreach ($s in $stores) { $x = [Security.Cryptography.X509Certificates.X509Store]::new($s, 'LocalMachine'); $x.Open('ReadWrite'); $x.Add($cert); $x.Close() }
  }
  try {
    $pnp = Invoke-NativeCapture 'pnputil.exe' @('/add-driver', $inf, '/install')
    $code = $pnp.Code
    # 0 = 成功；3010 = 要求重启；259 = 无匹配设备，或目标设备已在用同级及更高排名的驱动（包仍已进入驱动库）
    if ($code -notin 0, 3010, 259) { throw "pnputil /add-driver failed ($code)" }
    if ($code -eq 3010) { $res.Reboot = $true }
    $storePkgs = @(Get-GpuPackages $InfLike)
    $res.Pkg = Select-StoreDriverPackage -Packages $storePkgs -SourceInfPath $inf -PnpUtilLines $pnp.Lines
    if (-not $res.Pkg) {
      $pub = Resolve-PnpUtilPublishedName -Lines $pnp.Lines
      throw "the package $inf is not in the driver store after pnputil (published name: $(if ($pub) { $pub } else { '(not parsed)' }), store candidates matching '$InfLike': $($storePkgs.Count))"
    }
    Say "  package in store: $($res.Pkg.Driver) $($res.Pkg.Version) ($($res.Pkg.ClassName))"
    if ($RankedOnly) { return $res }
    # 直接按实例匹配式筛选在场设备（支持精确实例与通配实例），避免枚举系统中全部无关设备。
    $presentDevs = @(Get-PnpDevice -InstanceId $TargetInstanceId -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.Present })
    if ($presentDevs.Count) {
      $needForce = $false
      foreach ($pd in $presentDevs) {
        $ip = Get-PnpDeviceProperty -InstanceId $pd.InstanceId -KeyName 'DEVPKEY_Device_DriverInfPath' -ErrorAction SilentlyContinue
        $cur = if ($ip -and $ip.PSObject.Properties['Data']) { $ip.Data } else { $null }
        $vp = Get-PnpDeviceProperty -InstanceId $pd.InstanceId -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction SilentlyContinue
        $curVer = if ($vp -and $vp.PSObject.Properties['Data']) { $vp.Data } else { $null }
        if ($cur -ne $res.Pkg.Driver -or ($PreserveExistingCert -and "$curVer" -ne "$($res.Pkg.Version)")) {
          if (-not $PreserveExistingCert -and $presentDevs.Count -eq 1) {
            Say "  the device still uses $cur; updating it to $($res.Pkg.Driver) by force"
          } else {
            Say "  device $($pd.InstanceId) still uses INF $(if ($cur) { $cur } else { '(none)' }) version $(if ($curVer) { $curVer } else { '(none)' }); updating $TargetHardwareId to $($res.Pkg.Driver) ($($res.Pkg.Version)) by force"
          }
          $needForce = $true
        }
      }
      if ($needForce) {
        if (-not ('Rk3588Gpu.NewDev' -as [type])) {
          Add-Type -Namespace Rk3588Gpu -Name NewDev -MemberDefinition @'
[DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwndParent, string hardwareId, string fullInfPath, uint installFlags, out bool rebootRequired);
'@
        }
        $rb = $false
        # 传入 INSTALLFLAG_FORCE (1) 与 INSTALLFLAG_NONINTERACTIVE (4)，强制将该硬件 ID 的在场设备绑定到本 INF [SDK: um\newdev.h]
        if (-not [Rk3588Gpu.NewDev]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, $TargetHardwareId, $inf, 0x5, [ref]$rb)) {
          throw "UpdateDriverForPlugAndPlayDevicesW failed: win32 $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
        }
        Say "  updated by force (reboot asked: $rb)"
        if ($rb) { $res.Reboot = $true }
      }
    }
  } finally {
    if ($PreserveExistingCert) {
      foreach ($s in $certAdded) {
        $x = [Security.Cryptography.X509Certificates.X509Store]::new($s, 'LocalMachine')
        $x.Open('ReadWrite')
        try { $x.Remove($cert) } finally { $x.Close() }
      }
      if ($certAdded.Count) { Say ('  test certificate removed again from ' + ($certAdded -join ', ')) }
    } else {
      foreach ($s in $stores) { $x = [Security.Cryptography.X509Certificates.X509Store]::new($s, 'LocalMachine'); $x.Open('ReadWrite'); $x.Remove($cert); $x.Close() }
      Say ('  test certificate removed again: ' + (($stores | ForEach-Object { "$_=" + (-not (Get-ChildItem "Cert:\LocalMachine\$_\$($cert.Thumbprint)" -ErrorAction SilentlyContinue)) }) -join ' '))
    }
    if ($cert) { $cert.Dispose() }
  }
  return $res
}
# ---- 日志目录的访问控制表与内核日志的开关（两个安装脚本共用；install-resident.ps1 点源本文件取用） ----
# 目录 <GpuRoot>\logs 由本脚本与 install-resident.ps1 建出，驱动只往里写文件（按 FILE_OPEN_IF 建文件，不建目录），
# 所以表只在这一处收紧。内核日志里有内核地址（0xE1x 的拒绝行写 process %p），读它的都是管理员会话（ssh 进会话 0、
# 控制台步骤由 RunLevel Highest 的计划任务运行），因此只给 SYSTEM 与 Administrators：断开继承（不保留继承来的项）、
# 属主 Administrators（S-1-5-32-544）、两条完全控制的 Allow，目录上的两条带 (OI)(CI) 好让之后建出的日志文件继承。
# 下面几个函数只返回结论与说明文字，打印由调用方做（tools\test\test-log-acl.ps1 从语法树取出它们直接运行）。
function New-GpuLogDirAcl([switch]$File) {
  $sidSystem = [Security.Principal.SecurityIdentifier]::new('S-1-5-18')
  $sidAdmin = [Security.Principal.SecurityIdentifier]::new('S-1-5-32-544')
  # 目录上的两条带 (OI)(CI)：驱动之后建出的日志文件继承同一份表。已有文件上的两条不带继承位，只作用在文件本身。
  $inherit = if ($File) { 'None' } else { 'ContainerInherit, ObjectInherit' }
  $acl = if ($File) { [Security.AccessControl.FileSecurity]::new() } else { [Security.AccessControl.DirectorySecurity]::new() }
  $acl.SetAccessRuleProtection($true, $false)
  foreach ($sid in @($sidSystem, $sidAdmin)) {
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($sid, [Security.AccessControl.FileSystemRights]::FullControl,
      $inherit, 'None', 'Allow'))
  }
  $acl.SetOwner($sidAdmin)
  return $acl
}
# 单个日志文件设不上或读不出访问控制时，判定能否跳过（纯函数）。只有"文件已损坏、读不出"一类可以跳过：这样的
# 文件谁都打不开，不会经它泄露日志内容，只能靠修盘处理，不应挡住与它无关的驱动安装。其余错误（拒绝访问、属主无效等）
# 照旧按失败处理。Message 与 HResult 取自 Set-Acl、Get-Acl 抛出的异常，错误码从两处取：
#   - HResult 的设施是 FACILITY_WIN32（0x8007xxxx）时取低 16 位：.NET 有专门异常类型的错误码走这条，例如拒绝访问
#     （UnauthorizedAccessException，0x80070005）；
#   - 否则从消息 "Method failed with unexpected error code <n>." 取：.NET 读写安全描述符遇到没有专门异常类型的错误码时，
#     只把码写进这句消息（System.Security.AccessControl 的资源串 AccessControl_UnexpectedError），
#     开发板实测原文 "Method failed with unexpected error code 1392."。
# 返回 @{ Skip; Code; Name; Text }：Code 取不到时为 $null；Name 是可跳过的码在 winerror.h 中的名字，不可跳过时为空串；
# Text 是 "<路径>: win32 <码> <名字> (<原文>)"，供调用方写警告行。
function Get-GpuLogFileAclVerdict([string]$Path, [string]$Message, [int]$HResult = 0) {
  # winerror.h 中这两个码的说明都是 "... is corrupted and unreadable."（ERROR_FILE_CORRUPT、ERROR_DISK_CORRUPT）
  $unreadable = @{ 1392 = 'ERROR_FILE_CORRUPT'; 1393 = 'ERROR_DISK_CORRUPT' }
  $code = $null
  $parsed = 0
  if (($HResult -band 0xFFFF0000) -eq 0x80070000) { $code = $HResult -band 0xFFFF }
  elseif ("$Message" -match 'unexpected error code (\d+)' -and [int]::TryParse($Matches[1], [ref]$parsed)) { $code = $parsed }
  $skip = ($null -ne $code) -and $unreadable.ContainsKey($code)
  $name = if ($skip) { $unreadable[$code] } else { '' }
  $head = if ($null -eq $code) { $Path } elseif ($skip) { "${Path}: win32 $code $name" } else { "${Path}: win32 $code" }
  return [pscustomobject]@{ Skip = $skip; Code = $code; Name = $name; Text = "$head ($Message)" }
}
# 把上面那份表装到日志目录与目录里已有的日志文件上，再读回核对。先在目标目录的每一级上核对不是重解析点：
# 目录联接或符号链接会把日志写到别处，收紧的表也就管不住那份文件。返回 @{ Ok; Text; Applied; Skipped }，Ok 为 $false 时
# 调用方按安装失败处理（开发板的测试要读这个文件）。改属主需要 WRITE_OWNER 或 SeRestorePrivilege：以管理员运行。
# 已有文件里读不出访问控制的（Get-GpuLogFileAclVerdict 判可跳过）保留原表、接着处理下一个，每个在 Skipped 里占一行
# 说明（文件全路径、错误码与原文），由调用方写成警告行；其余文件错误与目录本身设不上照旧立即返回失败。
function Set-GpuLogDirAcl([string]$LogDir, [switch]$SkipExistingIfOk) {
  $full = [IO.Path]::GetFullPath($LogDir)
  # 逐级核对：盘符根、C:\rock5t、gpu、logs 以及更上面的级（还不存在的级由下面的 New-Item 建出来，不算重解析点）
  $levels = [Collections.Generic.List[string]]::new()
  $cur = $full
  while ($cur) {
    $levels.Insert(0, $cur)
    $parent = [IO.Path]::GetDirectoryName($cur)
    if (-not $parent -or $parent -eq $cur) { break }
    $cur = $parent
  }
  foreach ($level in $levels) {
    $item = Get-Item -LiteralPath $level -Force -ErrorAction SilentlyContinue
    if (-not $item) { continue }
    if ([bool]($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
      return [pscustomobject]@{
        Ok      = $false
        Applied = $false
        Skipped = @()
        Text    = "refused: $level is a reparse point ($($item.LinkType) to $($item.Target)); the log directory must be a real directory under C:\rock5t\gpu, otherwise the files land elsewhere and the ACL does not cover them"
      }
    }
  }
  $existed = Test-Path -LiteralPath $full -PathType Container
  try { New-Item -ItemType Directory -Force -Path $full -ErrorAction Stop | Out-Null } catch {
    return [pscustomobject]@{ Ok = $false; Applied = $false; Skipped = @(); Text = "could not create $full ($($_.Exception.Message))" }
  }
  # 目录已存在且自身 ACL 满足 (OI)(CI) 两条完全控制 Allow、断开继承、属主 Administrators 时，新建日志文件均自动继承，
  # 调用方传 -SkipExistingIfOk 时跳过对数千个历史日志文件的全量 Set-Acl（-RepairLogAcl 可强制全量修复）。
  if ($SkipExistingIfOk -and $existed) {
    $pre = try { Get-GpuLogDirAclReadBack (Get-Acl -LiteralPath $full -ErrorAction Stop) } catch { $null }
    if ($pre -and $pre.Ok) {
      return [pscustomobject]@{
        Ok      = $true
        Applied = $false
        Skipped = @()
        Text    = "$($pre.Text), 0 existing file(s) re-acled (already tight), 0 unreadable file(s) skipped ($full)"
      }
    }
  }
  try { Set-Acl -LiteralPath $full -AclObject (New-GpuLogDirAcl) -ErrorAction Stop } catch {
    return [pscustomobject]@{
      Ok      = $false
      Applied = $false
      Skipped = @()
      Text    = "could not set the ACL of $full ($($_.Exception.Message)); set the owner to Administrators needs WRITE_OWNER or SeRestorePrivilege, so run as administrator"
    }
  }
  $files = 0
  $skipped = [Collections.Generic.List[string]]::new()
  # 仅构造一次文件 ACL 对象，避免对数千个历史日志文件重复分配 FileSecurity
  $fileAcl = New-GpuLogDirAcl -File
  foreach ($f in @(Get-ChildItem -LiteralPath $full -File -Force -ErrorAction SilentlyContinue)) {
    try { Set-Acl -LiteralPath $f.FullName -AclObject $fileAcl -ErrorAction Stop; $files++ } catch {
      $err = $_.Exception
      $v = Get-GpuLogFileAclVerdict $f.FullName $err.Message $err.HResult
      if (-not $v.Skip) {
        return [pscustomobject]@{ Ok = $false; Applied = $true; Skipped = @($skipped); Text = "could not set the ACL of the log file $($f.FullName) ($($err.Message))" }
      }
      $skipped.Add("skipped the unreadable log file $($v.Text); it keeps its old ACL")
    }
  }
  $back = Get-GpuLogDirAclReadBack (Get-Acl -LiteralPath $full)
  $text = "$($back.Text), $files existing file(s) re-acled, $($skipped.Count) unreadable file(s) skipped ($full)"
  return [pscustomobject]@{ Ok = $back.Ok; Applied = $true; Skipped = @($skipped); Text = $(if ($back.Ok) { $text } else { "read back: $text" }) }
}
# 日志目录读回的判据（纯函数）：继承已断开、只有 S-1-5-18 与 S-1-5-32-544 两条带 (OI)(CI) 的完全控制 Allow、
# 属主 S-1-5-32-544。Acl 取自 Get-Acl，或 New-GpuLogDirAcl 造出的同类对象。返回 @{ Ok; Text }：Text 写属主、
# 是否断开继承与各条规则的 SID，有不是 (OI)(CI) 完全控制 Allow 的规则时另写出它的类型、权限与继承位。
function Get-GpuLogDirAclReadBack($Acl) {
  $owner = try { $Acl.GetOwner([Security.Principal.SecurityIdentifier]).Value } catch { 'unresolved' }
  $rules = @($Acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier]))
  $sids = @($rules | ForEach-Object { "$($_.IdentityReference)" } | Sort-Object)
  $inherit = [Security.AccessControl.InheritanceFlags]'ContainerInherit, ObjectInherit'
  $notFull = @($rules | Where-Object {
      $_.AccessControlType -ne 'Allow' -or $_.FileSystemRights -ne [Security.AccessControl.FileSystemRights]::FullControl -or
      $_.InheritanceFlags -ne $inherit
    })
  $ok = $Acl.AreAccessRulesProtected -and $rules.Count -eq 2 -and $owner -eq 'S-1-5-32-544' -and
        (($sids -join ',') -eq 'S-1-5-18,S-1-5-32-544') -and $notFull.Count -eq 0
  $text = "owner $owner, protected $($Acl.AreAccessRulesProtected), $($rules.Count) rule(s) [$($sids -join ', ')]"
  if ($notFull.Count) {
    $text += ' (not a (OI)(CI) FullControl Allow: ' + (@($notFull | ForEach-Object { "$($_.IdentityReference) $($_.AccessControlType) $($_.FileSystemRights) inherit $($_.InheritanceFlags)" }) -join '; ') + ')'
  }
  return [pscustomobject]@{ Ok = [bool]$ok; Text = $text }
}
# 干跑用（只读）：列出日志目录里读不出访问控制、真装时会被 Set-GpuLogDirAcl 跳过的文件。逐个 Get-Acl，失败时按
# Get-GpuLogFileAclVerdict 分类。返回 @{ Skip; Other }，两项都是说明行：Skip 是真装时会跳过的文件；Other 是因别的
# 原因读不出的文件（例如非管理员会话读不到已收紧的表），真装时以管理员运行，设不上就失败。目录不存在时两项都为空。
function Get-GpuLogDirUnreadable([string]$LogDir) {
  $skip = [Collections.Generic.List[string]]::new()
  $other = [Collections.Generic.List[string]]::new()
  foreach ($f in @(Get-ChildItem -LiteralPath $LogDir -File -Force -ErrorAction SilentlyContinue)) {
    try { Get-Acl -LiteralPath $f.FullName -ErrorAction Stop | Out-Null } catch {
      $err = $_.Exception
      $v = Get-GpuLogFileAclVerdict $f.FullName $err.Message $err.HResult
      if ($v.Skip) { $skip.Add($v.Text) } else { $other.Add($v.Text) }
    }
  }
  return [pscustomobject]@{ Skip = @($skip); Other = @($other) }
}
# 读回判据（纯函数）：服务键下这个值要读成 REG_DWORD 1。类型不对（例如有人手写成 REG_SZ "1"）时驱动按缺省 0
# 处理，日志文件就不写——按没写成功返回。Value 与 Kind 取自 GetValue / GetValueKind。
function Get-GpuLiveLogVerdict($Value, $Kind) {
  return [bool](("$Kind" -eq 'DWord') -and ("$Value" -eq '1'))
}
# 服务键 Parameters 下按值名写一个 REG_DWORD 并读回核对。写之前记下原值（没有这个值时是 unset）。
# 返回 Ok、Changed 与 Text：写不进去时 Ok = $false，Text 写出值名、要写的值、原值与系统给的原因，调用方按安装失败处理。
# Why 接在说明的后面，写明这个值没写成的后果。内核日志与物理地址读写两个开关共用这一份实现。
function Set-GpuParamDword([string]$Service, [string]$Name, [int]$Value, [string]$Why) {
  $sub = "SYSTEM\CurrentControlSet\Services\$Service\Parameters"
  $lm = [Microsoft.Win32.Registry]::LocalMachine
  $before = 'unset'
  $key = $lm.OpenSubKey($sub, $false)
  if ($key) {
    if (@($key.GetValueNames()) -contains $Name) { $before = "$($key.GetValue($Name))" }
    $key.Close()
  }
  try {
    $key = $lm.CreateSubKey($sub, $true)
    if (-not $key) { throw 'CreateSubKey returned nothing' }
    $key.SetValue($Name, $Value, [Microsoft.Win32.RegistryValueKind]::DWord)
    $key.Flush()
    $key.Close()
  } catch {
    return [pscustomobject]@{
      Ok = $false
      Changed = $false
      Text = "could not write HKLM\$sub\$Name = $Value ($($_.Exception.Message)); it stays $before and $Why"
    }
  }
  $val = $null
  $kind = $null
  $key = $lm.OpenSubKey($sub, $false)
  if ($key) {
    if (@($key.GetValueNames()) -contains $Name) { $val = $key.GetValue($Name); $kind = "$($key.GetValueKind($Name))" }
    $key.Close()
  }
  if (("$kind" -eq 'DWord') -and ("$val" -eq "$Value")) {
    return [pscustomobject]@{
      Ok = $true
      Changed = ($before -ne "$Value")
      Text = "HKLM\$sub\$Name = $Value (REG_DWORD, was $before)"
    }
  }
  return [pscustomobject]@{ Ok = $false; Changed = $false; Text = "HKLM\$sub\$Name reads back '$val' ($kind), want $Value (REG_DWORD)" }
}
# 内核日志的落盘开关 Parameters\LiveLog（服务键下，驱动在 DriverEntry 读）。发行缺省 0：两份 INF 写 0、驱动缺值或
# 类型不对时也按 0，于是装出来的机器不在 C:\ 下的固定路径写文件（每个风险点之前同步写穿文件，一次温重启的路径上
# 约 150 ms）。开发板要读这个文件（tools\board\ 与 tools\ci\board-run.ps1 都读），安装脚本在设备启动之前显式写 1。
# 写不进去时返回 Ok = $false，调用方按安装失败处理：带着 0 装下去，开发板的测试就没有内核日志文件。
function Set-GpuLiveLogOn([string]$Service = 'rk3588gpu') {
  $r = Set-GpuParamDword $Service 'LiveLog' 1 'the board tests would find no kernel log file'
  if (-not $r.Ok) { return $r }
  return [pscustomobject]@{ Ok = $true; Changed = $r.Changed; Text = "$($r.Text): the KMD writes the ring to <GpuRoot>\logs\ again" }
}
# 物理地址读写开关 Parameters\DiagPhysAccess（服务键下，驱动在 StartDevice 读一次）：Escape 0x811 READ_PHYS 与 0x812
# WRITE_PHYS 只在读到 REG_DWORD 1 时受理，其余状态（没有这个值、类型不对、取值不是 1）都回 STATUS_ACCESS_DENIED。
# 发行缺省 0：两份 INF 都不写这个值，驱动按关处理。开发板上依赖 0x811 的工具（tools\gpudiag.ps1 的 pmu、rphys、peek、
# vop2 与 tools\board\startfail.ps1）要读寄存器，所以在设备启动之前显式写 1，与 LiveLog 同一处、同一写法。
function Set-GpuDiagPhysAccessOn([string]$Service = 'rk3588gpu') {
  $r = Set-GpuParamDword $Service 'DiagPhysAccess' 1 "gpudiag's pmu, rphys, peek and vop2 commands and tools\board\startfail.ps1 would be refused with STATUS_ACCESS_DENIED"
  if (-not $r.Ok) { return $r }
  return [pscustomobject]@{ Ok = $true; Changed = $r.Changed; Text = "$($r.Text): escapes 0x811 and 0x812 are accepted" }
}
# 全局开关 Control\GraphicsDrivers\DisableAutoAcpiPostDeivce 的目标值（纯函数，AST 单测直接喂值）。系统在
# DpiAddDevice 时读它一次，决定 ACPI 总线上的本适配器算不算 POST 设备 [参考: docs/external/dxgkrnl/adapter-startup.md]。
#   * Parameters\GpuDisplay 非 0（缺省 1，驱动建显示内核对象）：值要 0。add-driver /install 自己那次设备启动里
#     本设备被记成 POST 设备，dxgkrnl 在同一次启动里撤销基本显示回退，升级之后不留下基本显示适配器，
#     也就不需要为它再重启一次设备。这个配置下本脚本不写 1。
#   * GpuDisplay = 0（render-only）：值要 1。被选成 POST 设备时 StartAdapter 回 0xC01E0004（Code 43），
#     没有显示内核对象就没法当 POST 设备。
# 回 Write = 'keep' / 'set0' / 'set1'、Want、GpuDisplay、Text 与 Why；Why 只在要写值且写的是 1 时写原因。
function Get-PostDeviceSwitchPlan([int]$GpuDisplay, [string]$CurrentKind, $CurrentValue) {
  $display = ($GpuDisplay -ne 0)
  $cur = if ("$CurrentKind" -eq 'DWord') { "$CurrentValue" } elseif ("$CurrentKind" -eq '') { 'absent' } else { "$CurrentKind $CurrentValue" }
  $Want = if ($display) { 0 } else { 1 }
  $Write = if ($cur -eq "$Want") { 'keep' } elseif ($display) { 'set0' } else { 'set1' }
  $Text = if ($display) {
    if ($Write -eq 'keep') {
      "left at 0 (REG_DWORD, GpuDisplay $GpuDisplay): the adapter is recorded as the POST device, so the device restart in pnputil /add-driver /install also withdraws the basic display fallback"
    } else {
      "is ${cur}: writing REG_DWORD 0 before installing (GpuDisplay $GpuDisplay): the adapter is recorded as the POST device, so the device restart in pnputil /add-driver /install also withdraws the basic display fallback"
    }
  } else {
    if ($Write -eq 'keep') {
      'left at 1 (REG_DWORD, Parameters\GpuDisplay 0 = render-only): the adapter has no display kernel object and must not be selected as the POST device (StartAdapter would fail with 0xC01E0004)'
    } else {
      "is ${cur}: writing REG_DWORD 1 before installing (Parameters\GpuDisplay 0 = render-only): the adapter has no display kernel object and must not be selected as the POST device (StartAdapter would fail with 0xC01E0004)"
    }
  }
  $Why = if (-not $display) { 'the render-only adapter would fail StartAdapter with 0xC01E0004 (Code 43)' } else { '' }
  return [pscustomobject]@{ Write = $Write; Want = $Want; GpuDisplay = $GpuDisplay; Text = $Text; Why = $Why }
}
# 被其他脚本点源调用时仅导出上面的驱动安装辅助函数，不执行本脚本的主流程。
if ($MyInvocation.InvocationName -eq '.') { return }
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$dir = if ($PackageDir) { [IO.Path]::GetFullPath($PackageDir) } else { $PSScriptRoot }
$ssdtName = if ($NoAudioNodes) { 'ACPITABL-no-audio.DAT' } else { 'ACPITABL.DAT' }
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'
$InstanceId = 'ACPI\RKCP3005\0'
$HardwareId = 'ACPI\RKCP3005'
$FirmwareSha256 = 'a27847ea11f8efb3136340c3ba8aab413ae25145eeb4a7f64ff5edd829a2405b'
$StageFirmware = 'C:\rock5t\firmware\mali_csffw.bin'                      # gpudiag 的 fw load 用（KMDF 包）
$SysFirmware = Join-Path $env:windir 'System32\drivers\rk3588gpu\mali_csffw.bin'   # 旧包落点；新包装进驱动库，这里只在取不到服务键 ImagePath 时用
if ($DriverOnly -and $SsdtOnly) { throw '-DriverOnly and -SsdtOnly exclude each other' }
# 换表只在 -SsdtOnly 下允许，且只由 install-resident.ps1 在这一步之后调用（驱动必须先在旧表上核对通过）。
if ($SsdtReplace -and -not $SsdtOnly) { throw '-SsdtReplace needs -SsdtOnly (install-resident.ps1 uses it after the GPU driver is verified)' }

# ---- 包形态（wddm\/mcdm\ 子目录，或 KMDF 平铺包） ----
$VariantInfo = @{
  wddm = @{ Inf = 'rk3588gpu.inf';      Cat = 'rk3588gpu.cat';      Service = 'rk3588gpu';  Class = 'Display';            ClassGuid = '{4d36e968-e325-11ce-bfc1-08002be10318}' }
  mcdm = @{ Inf = 'rk3588gpu-mcdm.inf'; Cat = 'rk3588gpu-mcdm.cat'; Service = 'rk3588gpuc'; Class = 'ComputeAccelerator'; ClassGuid = '{f01a9d53-3ff6-48d2-9f97-c8a7004be10c}' }
  kmdf = @{ Inf = 'rk3588gpu.inf';      Cat = 'rk3588gpu.cat';      Service = 'rk3588gpu';  Class = 'System';             ClassGuid = '{4d36e97d-e325-11ce-bfc1-08002be10318}' }
}
function Test-KmdfInf([string]$inf) { (Test-Path -LiteralPath $inf) -and [bool](Select-String -LiteralPath $inf -Pattern '^\s*\[[^\]]*\.Wdf\]' -Quiet) }
if (Test-Path -LiteralPath (Join-Path $dir "$Variant\$($VariantInfo[$Variant].Inf)")) {
  $Kind = $Variant
  $Rel = "$Variant\"
} elseif (Test-KmdfInf (Join-Path $dir 'rk3588gpu.inf')) {
  if ($PSBoundParameters.ContainsKey('Variant')) { throw "$dir is a KMDF (stage 0/1) package: -Variant does not apply" }
  $Kind = 'kmdf'
  $Rel = ''
} else {
  throw "no driver package in $dir (want $Variant\$($VariantInfo[$Variant].Inf) or a KMDF rk3588gpu.inf)"
}
$V = $VariantInfo[$Kind]
$drvDir = if ($Rel) { Join-Path $dir $Rel.TrimEnd('\') } else { $dir }
# wddm 包的 UMD 件数随包而定——三件式（ARM64X 转发 rk3588gpu_umd.dll + rk3588gpu_umd_arm64.dll + rk3588gpu_umd_x64.dll）
# 或旧的单件式（只有 rk3588gpu_umd.dll）。wddm\ 里有任一伴随件就按三件式要求三件齐；都没有按单件式——本脚本
# 拿旧包覆盖升级（回退）照样能装。
$UmdFiles = @('rk3588gpu_umd.dll')
if ($Kind -eq 'wddm' -and ((Test-Path -LiteralPath (Join-Path $drvDir 'rk3588gpu_umd_arm64.dll')) -or (Test-Path -LiteralPath (Join-Path $drvDir 'rk3588gpu_umd_x64.dll')) -or
    (Test-Path -LiteralPath (Join-Path $drvDir 'rk3588gpu_umd_x86.dll')))) {
  $UmdFiles = @('rk3588gpu_umd.dll', 'rk3588gpu_umd_arm64.dll', 'rk3588gpu_umd_x64.dll')
}
# wddm\ 有 rk3588gpu_umd_x86.dll = 四件式（三件式 + 32 位 x86 UMD），INF 把 UserModeDriverNameWow 指向它；
# 没有它的包（旧包，含回退用的旧包）Wow 仍是转发 DLL rk3588gpu_umd.dll，32 位程序用不上我们的卡（WARP）。
if ($Kind -eq 'wddm' -and (Test-Path -LiteralPath (Join-Path $drvDir 'rk3588gpu_umd_x86.dll'))) { $UmdFiles += 'rk3588gpu_umd_x86.dll' }
$UmdWowName = if ($UmdFiles -contains 'rk3588gpu_umd_x86.dll') { 'rk3588gpu_umd_x86.dll' } else { 'rk3588gpu_umd.dll' }
$UmdKindText = switch ($UmdFiles.Count) {
  4 { 'four-piece: ARM64X forwarder + arm64 + x64, + x86 for UserModeDriverNameWow' }
  3 { 'three-piece: ARM64X forwarder + arm64 + x64' }
  default { 'single-piece package (old layout)' }
}

# 先查管理员，再建目录（非管理员运行时不留任何东西）
$logPath = $null
if (-not $VerifyOnly) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin) { throw 'run as administrator' }
  foreach ($d in 'logs', 'backup', 'tools') { New-Item -ItemType Directory -Force (Join-Path $GpuRoot $d) | Out-Null }
  $logPath = Join-Path $GpuRoot "logs\install-$ts.log"
}
function Say([string]$s = '') { [Console]::Out.WriteLine($s); [Console]::Out.Flush(); if ($logPath) { [IO.File]::AppendAllText($logPath, $s + "`n", $Utf8) } }
# 日志目录的访问控制表：目录刚建好、install-*.log 还没写，这时装表最省事（之后建出的日志文件继承同一份表）。
# 装不上就停：带着谁都能读的内核日志继续装没有意义（文件里有内核地址），而开发板的测试要读这个文件。
# 例外：读不出访问控制的已损坏文件逐个写一行警告后跳过（Set-GpuLogDirAcl 的 Skipped），安装照常进行。
if ($LogAclDone -and -not $VerifyOnly) {
  Say "  log directory ACL: set and read back by the caller this run (-LogAclDone), not set again ($(Join-Path $GpuRoot 'logs'))"
} elseif (-not $VerifyOnly) {
  $logsAcl = Set-GpuLogDirAcl (Join-Path $GpuRoot 'logs') -SkipExistingIfOk:(-not $RepairLogAcl)
  foreach ($s in $logsAcl.Skipped) { Say "  WARN: log directory ACL: $s" }
  Say "  log directory ACL: $($logsAcl.Text)"
  if (-not $logsAcl.Ok) { throw "log directory ACL: $($logsAcl.Text)" }
}
# 4c 的问题不判整次安装失败。同一个原因只写第一次、之后只计数，
# 第 5 步结尾把汇总写成一行 WARN。去重键是原因文本：不同原因各写一条（带各自的对象），相同的原因才累加
$script:clWarn = [ordered]@{}
function Add-ClWarn([string]$obj, [string]$reason) {
  if ($script:clWarn.Contains($reason)) { $script:clWarn[$reason] = @($script:clWarn[$reason][0], ([int]$script:clWarn[$reason][1] + 1)) }
  else { $script:clWarn[$reason] = @("${obj}: $reason", 1); Say "  WARN: ${obj}: $reason" }
}
# 汇总文字：总数 + 每个原因的第一条说明（多出来的只计数）
function Get-ClWarnText {
  $n = 0; $parts = @()
  foreach ($r in $script:clWarn.Keys) {
    $c = [int]$script:clWarn[$r][1]; $n += $c
    $parts += $(if ($c -gt 1) { "$($script:clWarn[$r][0]) (+$($c - 1) more of the same reason)" } else { "$($script:clWarn[$r][0])" })
  }
  return ("$n problem(s): " + ($parts -join '; '))
}
# 原生命令：输出逐行进日志，返回退出码
function Invoke-Native([string]$exe, [string[]]$a) {
  Say ("> $exe " + ($a -join ' '))
  $o = & $exe @a 2>&1
  $code = $LASTEXITCODE
  foreach ($l in $o) { Say ("  " + "$l".TrimEnd()) }
  Say "  (exit $code)"
  return $code
}
# 原生命令输出存文件（装前备份用），返回退出码
function Save-Native([string]$exe, [string[]]$a, [string]$path) {
  $o = & $exe @a 2>&1
  $code = $LASTEXITCODE
  [IO.File]::WriteAllLines($path, [string[]]@($o | ForEach-Object { "$_" }), $Utf8)
  return $code
}
# ACPI 表头：签名、长度、校验和、OEM ID、OEM Table ID
function Get-AcpiHeader([string]$path) {
  $b = [IO.File]::ReadAllBytes($path)
  if ($b.Length -lt 36) { return [pscustomobject]@{ Signature = '?'; Length = $b.Length; ChecksumOk = $false; OemId = ''; TableId = ''; Ours = $false } }
  $sum = 0; foreach ($x in $b) { $sum = ($sum + $x) -band 0xFF }
  $h = [pscustomobject]@{
    Signature = [Text.Encoding]::ASCII.GetString($b, 0, 4); Length = [BitConverter]::ToUInt32($b, 4); ChecksumOk = ($sum -eq 0)
    OemId = [Text.Encoding]::ASCII.GetString($b, 10, 6); TableId = [Text.Encoding]::ASCII.GetString($b, 16, 8); Ours = $false
  }
  $h.Ours = ($h.Signature -eq 'SSDT' -and $h.OemId -eq 'RKCP  ' -and $h.TableId -eq 'RKGPU   ')
  return $h
}
function Get-GpuDevice { Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object InstanceId -eq $InstanceId }
# 注意 StrictMode 3 下对 $null 取属性会抛异常，外部 cmdlet 的返回值都先判空
# 属性不存在时（如卸了 disp 后设备回到无驱动态）Get-PnpDeviceProperty 返回 Type=Empty 的对象，没有 Data 成员，
# StrictMode 3 下直接 .Data 抛"找不到属性 Data"——板上 20:2x 卸后立即装 disp 在 pnputil 之前就退 1。先判成员在不在
function Get-DevProp([string]$key) { $p = Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName $key -ErrorAction SilentlyContinue; if ($p -and $p.PSObject.Properties['Data']) { $p.Data } else { $null } }
# 等设备回到 OK（按状态轮询，最多 $ms）
function Wait-GpuDeviceOk([int]$ms = 60000) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  do { $d = Get-GpuDevice; if ($d -and $d.Status -eq 'OK') { return $d }; Start-Sleep -Milliseconds 500 } until ($sw.ElapsedMilliseconds -ge $ms)
  return (Get-GpuDevice)
}
# gpudiag state（KMDF 的 IOCTL 版；只对 KMDF 驱动有意义）；拿不到返回 $null
function Get-GpuState([string]$gd) {
  if (-not (Test-Path -LiteralPath $gd)) { return $null }
  try { $r = @(& $gd state -PassThru -LogDir (Join-Path $GpuRoot 'logs')) | Where-Object { $_ -and $_.PSObject.Properties['Pre'] } | Select-Object -Last 1 } catch { return $null }
  if ($r -and $r.Pre) { return $r.Pre }
  return $null
}
# 包目录的 SHA256SUMS 核对；返回列出的文件名集合（小写、相对路径）。列出的文件都要在；哈希缺省逐个核，
# 给 -Only 时只核其中列出的那几个（-PackageVerified：同一次运行里整包已核过一遍），其余只核在不在。
function Test-PackageSums([string]$pkg, [AllowNull()][string[]]$Only = $null) {
  $sumsPath = Join-Path $pkg 'SHA256SUMS'
  if (-not (Test-Path -LiteralPath $sumsPath)) { throw "SHA256SUMS not found in $pkg" }
  $pick = $null
  if ($null -ne $Only) { $pick = @{}; foreach ($o in $Only) { $pick["$o".ToLower()] = $true } }
  $set = @{}
  $present = 0
  foreach ($line in Get-Content -LiteralPath $sumsPath) {
    if (-not $line.Trim()) { continue }
    $want, $name = $line.Trim() -split '\s+', 2
    $name = $name.TrimStart('*')
    $f = Join-Path $pkg $name
    if (-not (Test-Path -LiteralPath $f)) { throw "$name listed in SHA256SUMS but missing ($pkg)" }
    $set[$name.ToLower()] = $true
    if ($pick -and -not $pick.ContainsKey($name.ToLower())) { $present++; continue }
    if ((Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLower() -ne $want.ToLower()) { throw "$name hash mismatch ($pkg)" }
    Say "  ok  $name"
  }
  if ($pick) { Say "  $present other listed file(s) present; their hashes were checked by the -VerifyOnly run before (-PackageVerified)" }
  return $set
}
# 只计算变体的 OpenCL 注册。四件与两把 Khronos 全局键都由纯函数算出（不读注册表，单测直接喂它）。
# 值名是 DLL 的绝对路径；两把键对应 64 位与 32 位加载器——加载器用 RegOpenKeyExA 打开全局键、不带 KEY_WOW64_32KEY，
# 32 位进程被 WOW64 重定向到 WOW6432Node [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows.c:194；docs/compute/opencl-reg/icd/design.md]。
function Get-OpenClKhronosPlan([string]$Dir) {
  return [pscustomobject]@{
    Dir   = $Dir
    Files = @('RusticlOpenCL.dll', 'RusticlOpenCL_arm64.dll', 'RusticlOpenCL_x64.dll', 'RusticlOpenCL_x86.dll')
    Keys  = @(
      [pscustomobject]@{ Sub = 'SOFTWARE\Khronos\OpenCL\Vendors'; File = 'RusticlOpenCL.dll'; Value = (Join-Path $Dir 'RusticlOpenCL.dll') }
      [pscustomobject]@{ Sub = 'SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors'; File = 'RusticlOpenCL_x86.dll'; Value = (Join-Path $Dir 'RusticlOpenCL_x86.dll') }
    )
  }
}
# 判一把已注册的全局键：加载器只认 REG_DWORD 0，类型不对或数据不为 0 都跳过该项
# [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows.c:264-273]。$Kind 为 $null 表示值不在；返回空串表示对，否则返回原因（当取值写进日志）
function Get-OpenClKhronosProblem($Kind, $Data) {
  if ($null -eq $Kind) { return 'the value is absent' }
  if ("$Kind" -ne 'DWord') { return "the value type is $Kind, not REG_DWORD" }
  if ($Data -ne 0) { return "the value data is $Data, not 0" }
  return ''
}
# 删掉本项目写的那个值之后，判这把 Khronos 键要不要一起删（纯函数，不读注册表，单测直接输入剩下的清单）。
# Removed = 自己的值确实删掉了；Values/Subkeys = 删完之后这把键里剩下的值名与子键名。
# 剩下空键（没别的值也没子键）就删键并写一行；还有别的厂商的值或子键就只删自己的、键留着并写出留着的原因；删值没成功就不动键。
# 与 uninstall-gpu.ps1 的同名函数逐字相同（两个脚本分别拷到板上）。开发板实测：装只计算变体之前两把键都不在；切回普通变体、删完本项目的值后两把键各剩 0 个值。
function Get-KhronosKeyCleanup {
  param([bool]$Removed, [AllowNull()][string[]]$Values, [AllowNull()][string[]]$Subkeys)
  if (-not $Removed) { return [pscustomobject]@{ Delete = $false; Note = 'the value was not removed: the key is left untouched' } }
  # $null 按空清单算：@($null) 是一个元素的数组，会把空键误判成"还有别的值"。空串照算一项（键的默认值）
  $v = @(if ($null -ne $Values) { $Values })
  $s = @(if ($null -ne $Subkeys) { $Subkeys })
  if ($v.Count -eq 0 -and $s.Count -eq 0) { return [pscustomobject]@{ Delete = $true; Note = 'no other value or subkey left' } }
  $left = @()
  if ($v.Count) { $left += "value(s): $($v -join '; ')" }
  if ($s.Count) { $left += "subkey(s): $($s -join '; ')" }
  return [pscustomobject]@{ Delete = $false; Note = "kept for other entries ($($left -join ', '))" }
}
# 删掉 Vendors 键之后要逐级判空的上级键，由近及远：从 Vendors 的父键起，到 Khronos 一级为止（含）。
# 写值时 CreateSubKey 会把缺少的 Khronos、Khronos\OpenCL 一并建出，撤销时这两级为空就一起删。
# 不越过 Khronos 一级：SOFTWARE 与 WOW6432Node 是系统的键。键名里没有 Khronos 一级时返回空清单。
# 纯函数，不读注册表；与 uninstall-gpu.ps1 的同名函数逐字相同。
function Get-KhronosParentKeys([string]$Sub) {
  $parts = @($Sub -split '\\')
  $top = -1
  for ($i = 0; $i -lt $parts.Count; $i++) { if ($parts[$i] -ieq 'Khronos') { $top = $i; break } }
  if ($top -lt 0) { return @() }
  $keys = @()
  for ($i = $parts.Count - 2; $i -ge $top; $i--) { $keys += ($parts[0..$i] -join '\') }
  return $keys
}
# Vendors 键已删之后，按 Get-KhronosParentKeys 的顺序逐级删空的上级键；判空用 Get-KhronosKeyCleanup，
# 只删既没有值也没有子键的键，遇到不空的一级就停（例如 Khronos 下还有 Vulkan），并写出留着的原因。
# 与 uninstall-gpu.ps1 的同名函数逐字相同。
function Remove-EmptyKhronosParents([string]$Sub) {
  foreach ($up in (Get-KhronosParentKeys $Sub)) {
    $uk = Open-KhronosKey $up 'read'
    if (-not $uk) { return }
    try { $udec = Get-KhronosKeyCleanup $true @($uk.GetValueNames()) @($uk.GetSubKeyNames()) } finally { $uk.Dispose() }
    if (-not $udec.Delete) { Say "  HKLM\$up kept: $($udec.Note)"; return }
    $pk = Open-KhronosKey (Split-Path -Path $up -Parent) 'write'
    if (-not $pk) { return }
    try { $pk.DeleteSubKey((Split-Path -Path $up -Leaf), $false); Say "  removed empty HKLM\$up ($($udec.Note))" } finally { $pk.Dispose() }
  }
}
# 打开 Khronos 的一个子键，固定 64 位视图（WOW6432Node 在键名里明写，不靠 Registry32 视图的重定向）。
# $Mode：read 只读 / write 可删（不建空键）/ create 写值（建键）。键不在时 read 与 write 返回 $null
function Open-KhronosKey([string]$Sub, [string]$Mode) {
  $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry64)
  try {
    if ($Mode -eq 'create') { return $base.CreateSubKey($Sub, $true) }
    return $base.OpenSubKey($Sub, ($Mode -eq 'write'))
  } finally { $base.Dispose() }
}
# restart-device 并等 OK；返回设备对象（可能为空）与是否要重启
function Restart-GpuDevice {
  $code = Invoke-Native 'pnputil.exe' @('/restart-device', $InstanceId)
  # drvReboot = 驱动这一步自己的重启标志（不与第 2 步 SSDT 放表置的 needReboot 混用）
  if ($code -eq 3010) { $script:needReboot = $true; $script:drvReboot = $true }
  return (Wait-GpuDeviceOk)
}
# kmtprobe enum 的"运行映像"判定（纯函数，不碰系统，离线可测）。kmtprobe 每个适配器打两行（tools\kmtprobe.c PrintAdapter）：
#   "<项> INFO adapter=N luid=L sources=… type=… render=R display=D soft=S … indirect=I …"（QAI ADAPTERTYPE）
#   "      ver_nt=… umd="<UMD 全路径>" priv_nt=… ours=O ours_display=X how=H"
# 常驻配置里 IDD 设了渲染适配器后 dxgkrnl 多一个间接显示适配器：描述同名、UMDRIVERPRIVATE 也答 QKGR（ours=1），但
# render=0 display=1 indirect=1（开发板上 IDD 日志 ADAPTER_ENUM 同形态），kmtprobe 对它记 ours_mismatch → RESULT FAIL / exit 1。
# 判定：每个 ours=1 都带类型行 → 按类型只认 render=1 display=<GpuDisplay> indirect=0 的那一个（= 我们的 KMD），要恰 1 个且 UMD 是本包的；
# GpuDisplay = 1 时另要源数 ≥ 1（开关为 1 时报 1 个源、display=1；开关值由 Test-WddmInstall 从服务键读出传入）。
# 有 ours=1 缺类型行 → 放宽成"≥ 1 个 ours=1"，UMD 则每个都要是本包的（分不出哪个是 KMD）。$UmdWant 空 = 不核 UMD（输出里写明）。
# 返回 @{ Pass; Mode; Lines（逐适配器说明）; Why（失败原因或通过摘要） }
function Test-KmtprobeEnum([string[]]$Lines, [string]$UmdWant, [int]$GpuDisplay = 0) {
  $ads = [Collections.Generic.List[object]]::new()
  $cur = $null
  $mism = @{}
  foreach ($l in @($Lines)) {
    $s = "$l"
    if ($s -match '\badapter=(\d+) luid=(\S+) sources=(\d+) type=\S+ render=(\d+) display=(\d+) soft=\d+\b.*\bindirect=(\d+)\b') {
      $cur = [pscustomobject]@{ Index = $Matches[1]; Luid = $Matches[2]; Typed = $true; Sources = [int]$Matches[3]; Render = [int]$Matches[4]; Display = [int]$Matches[5]; Indirect = [int]$Matches[6]; Ours = $null; Umd = ''; How = ''; Role = '' }
      $ads.Add($cur)
    } elseif ($s -match '\bpriv_nt=\S+\s+ours=(\d+)\b') {
      $o = [int]$Matches[1]
      $u = if ($s -match '\bumd="([^"]*)"') { $Matches[1] } else { '' }
      $h = if ($s -match '\bhow=(\S*)') { $Matches[1] } else { '' }
      if (-not $cur -or $null -ne $cur.Ours) {   # 前面没有配对的类型行：只知道 ours / umd
        $cur = [pscustomobject]@{ Index = '?'; Luid = '?'; Typed = $false; Sources = -1; Render = -1; Display = -1; Indirect = -1; Ours = $null; Umd = ''; How = ''; Role = '' }
        $ads.Add($cur)
      }
      $cur.Ours = $o; $cur.Umd = $u; $cur.How = $h
    } elseif ($s -match '\badapter=(\d+) ours_mismatch\b') { $mism[$Matches[1]] = $true }
  }
  $ours = @($ads | Where-Object { $_.Ours -eq 1 })
  $out = [Collections.Generic.List[string]]::new()
  $mine = { param($a) (-not $UmdWant) -or ($a.Umd -ieq $UmdWant) }
  foreach ($a in $ours) {
    $a.Role = if (-not $a.Typed) { 'type line missing' } elseif ($a.Render -eq 1 -and $a.Display -eq $GpuDisplay -and $a.Indirect -eq 0 -and ($GpuDisplay -eq 0 -or $a.Sources -ge 1)) { 'KMD (judged)' } elseif ($a.Indirect -eq 1) { 'IDD indirect display adapter (not judged)' } else { 'other (not judged)' }
    $t = if ($a.Typed) { "render=$($a.Render) display=$($a.Display) sources=$($a.Sources) indirect=$($a.Indirect)" } else { 'no type line' }
    $um = if (-not $UmdWant) { 'not checked' } elseif (& $mine $a) { 'this package' } else { 'NOT this package' }
    $mm = if ($a.Typed -and $mism.ContainsKey($a.Index)) { ', kmtprobe ours_mismatch' } else { '' }
    $out.Add("adapter $($a.Index) luid $($a.Luid): $t, how=$($a.How)$mm -> $($a.Role); UMD $um ('$($a.Umd)')")
  }
  if (-not $ours.Count) {
    return [pscustomobject]@{ Pass = $false; Mode = 'no adapter with ours=1'; Lines = $out.ToArray(); Why = 'kmtprobe enum sees no adapter with ours=1: the WDDM image is not running (old image still loaded?)' }
  }
  $umdNote = if ($UmdWant) { "UMD = $UmdWant" } else { 'UMD path not checked (store package unknown)' }
  if (-not @($ours | Where-Object { -not $_.Typed }).Count) {
    $mode = if ($GpuDisplay) { 'by adapter type (only ours=1 render=1 display=1 sources>=1 indirect=0 counts)' } else { 'by adapter type (only ours=1 render=1 display=0 indirect=0 counts)' }
    $kmd = @($ours | Where-Object { $_.Role -like 'KMD*' })
    if ($kmd.Count -ne 1) { return [pscustomobject]@{ Pass = $false; Mode = $mode; Lines = $out.ToArray(); Why = "kmtprobe enum: $($kmd.Count) KMD-shaped adapters with ours=1 (want exactly 1; $($ours.Count) with ours=1 in all; gpu_display=$GpuDisplay)" } }
    if (-not (& $mine $kmd[0])) { return [pscustomobject]@{ Pass = $false; Mode = $mode; Lines = $out.ToArray(); Why = "kmtprobe enum: our KMD adapter (luid $($kmd[0].Luid)) uses UMD '$($kmd[0].Umd)', not this package's $UmdWant (old image still running?)" } }
    $idd = @($ours | Where-Object { $_.Role -like 'IDD*' }).Count
    return [pscustomobject]@{ Pass = $true; Mode = $mode; Lines = $out.ToArray(); Why = "1 KMD adapter (luid $($kmd[0].Luid)), $umdNote; $idd IDD adapter(s) not judged" }
  }
  # 分不出哪个是 KMD：每个 ours=1 的 UMD 都要是本包的（IDD 适配器转给渲染适配器，板上两行 UMD 本就同值；有一个不是 = 还有别的映像在答 QKGR）
  $mode = 'fallback: type lines missing, so >= 1 adapter with ours=1 and every such UMD from this package'
  $bad = @($ours | Where-Object { -not (& $mine $_) })
  if ($bad.Count) { return [pscustomobject]@{ Pass = $false; Mode = $mode; Lines = $out.ToArray(); Why = "kmtprobe enum: $($bad.Count) of the $($ours.Count) adapters with ours=1 use a UMD other than this package's $UmdWant ('$($bad[0].Umd)'; old image still running?)" } }
  return [pscustomobject]@{ Pass = $true; Mode = $mode; Lines = $out.ToArray(); Why = "$($ours.Count) adapter(s) with ours=1, $umdNote" }
}
# UMD 注册值的期望值与判定（纯函数，单测直接喂板上读到的值）。两个注册值用同一规则：3 项都是本包在 FileRepository
# 目录的同一个文件；包的 wddm\ 另带这项的第 4 个文件时是 4 项，前 3 项不变、第 4 项是同目录的那个文件；不带时仍 3 项。
# 调用方给第 4 项的期望文件：UserModeDriverName 是 D3D12 垫片 rk3588gpu_umd12.dll，UserModeDriverNameWow 是
# D3D12 的 x86 实体 rk3588gpu_umd12_x86.dll（docs\d3d12\loading\build-load\）。项数或任一项的取值不对都判不正确，
# Why 写出实际值与期望值（开发板实测：带 D3D12 的包按 3 项核对时，正确的 4 项注册值被当成 WRONG，第 4 项其实正是
# %13%\rk3588gpu_umd12.dll）。路径比较不分大小写（注册值与 Join-Path 拼出的串仅大小写不同也算对）。
# install-resident.ps1 的第 5 步里有同一个函数，两处要一起改。
function Get-UmdRegVerdict([bool]$WithItem4, $Values, [string]$Want, [string]$WantItem4) {
  $v = @($Values)
  $wantText = if ($WithItem4) { "3 x $Want + $WantItem4" } else { "3 x $Want" }
  $ok = if ($WithItem4) {
    ($v.Count -eq 4) -and (-not @($v | Select-Object -First 3 | Where-Object { "$_" -ine $Want }).Count) -and ("$($v[3])" -ieq $WantItem4)
  } else {
    ($v.Count -eq 3) -and (-not @($v | Where-Object { "$_" -ine $Want }).Count)
  }
  $why = if ($ok) { $wantText } else { "'$($v -join ' | ')', want $wantText" }
  return [pscustomobject]@{ Ok = $ok; WantText = $wantText; Why = $why }
}
# WDDM 包的装后核对（与 run-stage2-t4a.ps1 装包一步的判据相同）。返回失败项列表（空 = 通过）
function Test-WddmInstall([string]$newInf, [string]$pkgFirmware) {
  $fail = [Collections.Generic.List[string]]::new()
  $umdWant = $null   # 下面 UMD 注册核对算出来，kmtprobe 运行映像核对也用
  $gpuDisplay = 1    # 驱动缺省 1（注册表没有这个值）；下面从服务键读出原值覆盖
  $dev = Get-GpuDevice
  if (-not $dev) { $fail.Add('device not present'); return $fail }
  $pc = Get-DevProp 'DEVPKEY_Device_ProblemCode'
  Say ("  device: status {0}, problem code {1}, class {2}" -f $dev.Status, $pc, $dev.Class)
  if ($dev.Status -ne 'OK' -or ($pc -and [int]$pc -ne 0)) { $fail.Add("device status $($dev.Status), problem code $pc") }
  if ($dev.Class -ne $V.Class) { $fail.Add("device class $($dev.Class), want $($V.Class)") }
  $enum = @(& pnputil.exe /enum-devices /class $V.Class 2>&1 | ForEach-Object { "$_" })
  if (-not (($enum -join "`n") -match 'RKCP3005')) { $fail.Add("pnputil /enum-devices /class $($V.Class) does not list RKCP3005") } else { Say "  pnputil /enum-devices /class $($V.Class): lists RKCP3005" }
  $infNow = Get-DevProp 'DEVPKEY_Device_DriverInfPath'
  $verNow = Get-DevProp 'DEVPKEY_Device_DriverVersion'
  Say "  driver: INF $infNow (want $newInf), version $verNow (want $pkgVersion)"
  if ($infNow -ne $newInf) { $fail.Add("DriverInfPath $infNow, want $newInf") }
  if ($verNow -ne $pkgVersion) { $fail.Add("DriverVersion $verNow, want $pkgVersion") }
  $svcKey = "HKLM:\SYSTEM\CurrentControlSet\Services\$($V.Service)"
  $svc = Get-ItemProperty -LiteralPath $svcKey -ErrorAction SilentlyContinue
  if (-not $svc) { $fail.Add("service key $($V.Service) missing") }
  else {
    $grp = if ($svc.PSObject.Properties['Group']) { $svc.Group } else { '' }
    Say ("  service {0}: Type {1}, Start {2}, Group '{3}'" -f $V.Service, $svc.Type, $svc.Start, $grp)
    if ([int]$svc.Type -ne 1 -or [int]$svc.Start -ne 3 -or $grp -ne 'Video') { $fail.Add("service shape Type $($svc.Type) Start $($svc.Start) Group '$grp', want 1/3/Video") }
    $par = Get-ItemProperty -LiteralPath "$svcKey\Parameters" -ErrorAction SilentlyContinue
    # 新 INF 用 DelReg 删掉 Parameters\FirmwarePath（固件改放驱动库），值缺席是正常情况，不判失败；
    # 只有值写在注册表里却读不出内容（空串）才算问题。
    $fwpHas = [bool]($par -and $par.PSObject.Properties['FirmwarePath'])
    $fwp = if ($fwpHas) { $par.FirmwarePath } else { $null }
    Say "  Parameters\FirmwarePath: $(if ($fwpHas) { "'$fwp'" } else { 'absent (the INF deletes the old default)' })"
    if ($fwpHas -and -not $fwp) { $fail.Add('Parameters\FirmwarePath is written but reads back empty') }
    # GpuDisplay = 1 时我们的适配器报 display=1、源数 ≥ 1；kmtprobe 与下面的判定取同一个值。
    # 驱动在值缺席时按 1 走，所以只在值写在注册表里时覆盖上面的缺省 1。
    if ($par -and $par.PSObject.Properties['GpuDisplay']) { $gpuDisplay = if ([int]$par.GpuDisplay -ne 0) { 1 } else { 0 } }
    Say "  Parameters\GpuDisplay: $gpuDisplay (kmtprobe enum/open expectations follow it)"
  }
  # 固件落点随包而定。新包的 INF 把固件装进驱动库（与 .sys 同目录），判据取服务键 ImagePath 的目录；
  # 旧包仍写 Gpu_Firmware_CopyFiles = 12, rk3588gpu，固件在 %SystemRoot%\System32\drivers\rk3588gpu，
  # 拿这种包覆盖升级时继续按旧落点判。ImagePath 不是绝对路径（旧 KMDF 包写的是相对路径）时也退回旧落点。
  $infPkg = Join-Path $drvDir $V.Inf
  $fwOld = (Test-Path -LiteralPath $infPkg) -and [bool](Select-String -LiteralPath $infPkg -Pattern '^\s*Gpu_Firmware_CopyFiles\s*=' -Quiet)
  $imgPath = if ($svc -and $svc.PSObject.Properties['ImagePath']) { "$($svc.ImagePath)".Trim('"') } else { '' }
  $fwAt = $null
  if (-not $fwOld -and $imgPath) {
    $winImg = ($imgPath -replace '^\\\?\?\\', '') -replace '^\\SystemRoot(?=\\)', $env:windir
    if ($winImg -match '^([A-Za-z]:\\|\\\\)') { $fwAt = Join-Path (Split-Path -Parent $winImg) 'mali_csffw.bin' }
  }
  if ($fwAt) { Say "  firmware location from the service ImagePath: $fwAt" }
  elseif ($fwOld) { $fwAt = $SysFirmware; Say "  firmware location: $fwAt (this package is older: its INF still installs it there)" }
  else { $fwAt = $SysFirmware; Say "  firmware location from the service ImagePath: not usable ('$imgPath'): using $fwAt" }
  if (-not (Test-Path -LiteralPath $fwAt)) { $fail.Add("firmware not installed at $fwAt") }
  elseif ((Get-FileHash -LiteralPath $fwAt).Hash -ne (Get-FileHash -LiteralPath $pkgFirmware).Hash) { $fail.Add("$fwAt differs from the package firmware") }
  else { Say "  firmware installed: $fwAt (same as the package)" }
  # 只警告：软件键（Class\{guid}\000N）的 FeatureScore 与 UserModeDriverName（由 run-stage2-t4a.ps1 判）
  $drvKey = Get-DevProp 'DEVPKEY_Device_Driver'
  if ($drvKey) {
    $sw = Get-ItemProperty -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$drvKey" -ErrorAction SilentlyContinue
    $fs = if ($sw -and $sw.PSObject.Properties['FeatureScore']) { $sw.FeatureScore } else { $null }
    # 15 §2.7（k3 板上复现）：`$x = if (…) { … } else { @() }` 的空数组经管道展开后 $x 是 $null，StrictMode 3.0 下 $x.Count 抛
    # "找不到属性 Count"——MCDM 的软件键没有 UserModeDriverName 值时必踩，装后核对全过却回退到 KMDF（开发板实测）。外面套 @()。
    $umdVal = @(if ($sw -and $sw.PSObject.Properties['UserModeDriverName']) { @($sw.UserModeDriverName) } else { @() })
    Say ("  software key {0}: FeatureScore {1}, UserModeDriverName {2}" -f $drvKey, $fs, $(if ($umdVal.Count) { "'" + ($umdVal -join "', '") + "'" } else { 'absent' }))
    if ($Kind -eq 'wddm' -and "$fs" -ne '209') { Say '  WARNING: FeatureScore is not 0xD1 (209)' }
    # 只对 Display 类（wddm）检查（没有这个值 dxgkrnl 在 AddAdapter 回 0xC0000034）；MCDM 的 INF 不写这个值，不检查。
    # INF 写的是 %13%\rk3588gpu_umd.dll = 新包 FileRepository 目录下的全路径（3 项同值），且 DLL 与放行文件在那里。
    # 只警告（判失败会回退到 KMDF 留档包）；tools\install-resident.ps1 自己再判一次。
    if ($Kind -eq 'wddm') {
      $sp = @(Get-GpuPackages | Where-Object Driver -eq $newInf) | Select-Object -First 1
      $umdWant = if ($sp) { Join-Path (Split-Path -Parent $sp.OriginalFileName) 'rk3588gpu_umd.dll' } else { $null }
      # 带 -WithD3d12 的包：UserModeDriverName 增加第 4 项 %13%\rk3588gpu_umd12.dll（D3D12 垫片，
      # docs\d3d12\loading\build-load\）。带与不带按包的 wddm\ 有没有 rk3588gpu_umd12.dll 判（Get-UmdRegVerdict，
      # install-resident.ps1 第 5 步是同一规则），项数或取值不对都警告。仍只警告、不判失败（判失败会回退到 KMDF 留档包）。
      $umd12InPkg = Test-Path -LiteralPath (Join-Path $drvDir 'rk3588gpu_umd12.dll')
      $umd12Want = if ($umdWant) { Join-Path (Split-Path -Parent $umdWant) 'rk3588gpu_umd12.dll' } else { '' }
      $umd12Files = @('rk3588gpu_umd12.dll', 'rk3588gpu_umd12_arm64.dll', 'rk3588gpu_umd12_x64.dll')
      if (-not $umdWant) { Say "  WARNING: store package $newInf not found: UMD registration not checked" }
      elseif (-not (Get-UmdRegVerdict $umd12InPkg $umdVal $umdWant $umd12Want).Ok) { Say "  WARNING: UserModeDriverName is not 3 x $umdWant$(if ($umd12InPkg) { " + $umd12Want" }) (the INF writes %13%\rk3588gpu_umd.dll$(if ($umd12InPkg) { '; item 4 is the D3D12 shim' }))" }
      elseif (-not (Test-Path -LiteralPath $umdWant) -or -not (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $umdWant) 'rk_umd_deny.txt'))) { Say "  WARNING: $umdWant or the rk_umd_deny.txt beside it is missing" }
      elseif (@($UmdFiles | Where-Object { -not (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $umdWant) $_)) }).Count) { Say "  WARNING: three-piece UMD incomplete in $(Split-Path -Parent $umdWant) (want $($UmdFiles -join ', '))" }
      elseif ($umd12InPkg -and (@($umd12Files | Where-Object { -not (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $umdWant) $_)) })).Count) { Say "  WARNING: D3D12 set incomplete in $(Split-Path -Parent $umdWant) (want $($umd12Files -join ', '))" }
      else { Say "  UMD registered from the DriverStore: $umdWant (+ $((@($UmdFiles | Select-Object -Skip 1) + 'rk_umd_deny.txt') -join ', '))$(if ($umd12InPkg) { "; UserModeDriverName item 4 = $umd12Want (D3D12 shim, loads the arm64/x64 entity by view)" })" }
      # UserModeDriverNameWow（32 位 x86 进程读它）= 3 × 同目录的 $UmdWowName（四件式是 x86 UMD，之前的包是转发
      # DLL）；包的 wddm\ 另有 rk3588gpu_umd12_x86.dll（D3D12 的 x86 实体）时按 4 项核，第 4 项是同目录的它。判法与
      # install-resident.ps1 第 5 步是同一函数，不进 $fail（判失败会回退到 KMDF 留档包）。
      $wowVal = @(if ($sw -and $sw.PSObject.Properties['UserModeDriverNameWow']) { @($sw.UserModeDriverNameWow) } else { @() })
      if ($umdWant) {
        $wowDir = Split-Path -Parent $umdWant
        $wowWant = Join-Path $wowDir $UmdWowName
        $wowUmd12InPkg = Test-Path -LiteralPath (Join-Path $drvDir 'rk3588gpu_umd12_x86.dll')
        $wowWantUmd12 = Join-Path $wowDir 'rk3588gpu_umd12_x86.dll'
        $wowV = Get-UmdRegVerdict $wowUmd12InPkg $wowVal $wowWant $wowWantUmd12
        if (-not $wowV.Ok) { Say "  WARNING: UserModeDriverNameWow: $($wowV.Why)" }
        else { Say "  UserModeDriverNameWow: $($wowV.WantText)$(if ($UmdWowName -eq 'rk3588gpu_umd.dll') { ' (older package: 32-bit processes cannot load it, they get WARP)' })" }
      }
    }
  }
  # 运行映像核对（切换核对的后半句"kmtprobe enum 见到适配器"）：用包内 kmtprobe-arm64.exe enum，要有 ours=1
  # 的适配器——上面各项都是装包时写进注册表/PnP 的属性，旧映像（KMDF 留档包，同服务名 rk3588gpu）还在跑时也全过；旧 KMDF
  # 映像在跑时 dxgkrnl 里没有我们的 WDDM 适配器。只对 wddm：MCDM 是 compute-only，缺省 EnumAdapters2 本来就不列它（接口探针回归的 MCDM 一步正靠
  # 这一点）。不用 Win32_SystemDriver.PathName：那是 SCM 的 ImagePath 配置，新 INF 的 AddService 一装就改。
  # WDDM → WDDM 迭代时 enum 分不出新旧版本（kmtprobe open 的 driver_version 能分，留待需要时再加）。kmtprobe 不在包里或跑不起来
  # 只警告（不因工具问题回退驱动）。
  if ($Kind -eq 'wddm') {
    $kp = Join-Path $dir 'kmtprobe-arm64.exe'
    if (-not (Test-Path -LiteralPath $kp)) { Say "  WARNING: $kp not in the package: running-image check skipped" }
    else {
      $ko = $null; $kc = $null
      try { $ko = @(& $kp enum 2>&1 | ForEach-Object { "$_" }); $kc = $LASTEXITCODE } catch { Say "  WARNING: kmtprobe enum could not run ($($_.Exception.Message)): running-image check skipped" }
      if ($null -ne $ko) {
        # 判定见 Test-KmtprobeEnum。kmtprobe 自己的 RESULT / 退出码只照抄：装了 IDD 时它对 IDD 适配器记 ours_mismatch 而 FAIL，
        # 不拿来判；本脚本的判定看下面 "running image ... PASS|FAIL" 那一行
        $res = @($ko | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
        $kj = Test-KmtprobeEnum $ko $umdWant $gpuDisplay
        foreach ($l in $kj.Lines) { Say "  kmtprobe enum: $l" }
        Say ("  running image (kmtprobe enum): {0} [{1}]: {2}   (kmtprobe itself: exit {3}, {4})" -f $(if ($kj.Pass) { 'PASS' } else { 'FAIL' }), $kj.Mode, $kj.Why, $kc, $(if ($res.Count) { $res[0] } else { 'no RESULT line' }))
        if (-not $kj.Pass) { $fail.Add($kj.Why) }
      }
    }
  }
  return $fail
}
# 形态互换（Display 与 ComputeAccelerator 互转）时的装后判定纯函数。新类要重启才生效，现场设备常是 status Error / problem 43，
# 不能按状态、问题码与 pnputil 类枚举判失败（开发板实测：两个方向装后 INF、版本都是本包，设备都是 status Error、问题码 43）。
# 入参：装前类、目标类、装后状态、问题码、INF、版本，以及要比对本包的 INF、版本。
# 输出 Kind：same = 不是形态互换（类相同、装前类未知、或涉及 System 等别的类），交回原有核对；
# reboot = 互换且设备已绑到本包的 INF 与版本，重启后生效（不回退）；fail = 互换但没绑上，照原有回退。
function Get-ClassSwitchDecision {
  param([AllowNull()][string]$PrevClass, [AllowNull()][string]$TargetClass,
        [AllowNull()][string]$Status, [AllowNull()][object]$ProblemCode,
        [AllowNull()][string]$Inf, [AllowNull()][string]$Version,
        [AllowNull()][string]$PkgInf, [AllowNull()][string]$PkgVersion)
  if ($PrevClass -notin @('Display', 'ComputeAccelerator') -or $TargetClass -notin @('Display', 'ComputeAccelerator') -or $PrevClass -eq $TargetClass) {
    return [pscustomobject]@{ Kind = 'same'; Why = '' }
  }
  if ($Inf -eq $PkgInf -and "$Version" -eq "$PkgVersion") {
    return [pscustomobject]@{ Kind = 'reboot'; Why = "device class $PrevClass -> $TargetClass (status $Status, problem code $(if ($null -ne $ProblemCode) { $ProblemCode } else { 'unreadable' })) takes effect after a reboot" }
  }
  return [pscustomobject]@{ Kind = 'fail'; Why = "device class $PrevClass -> $TargetClass not bound to this package: INF $Inf (want $PkgInf), version $Version (want $PkgVersion), status $Status" }
}
# 回退到 KMDF 留档包（首选的回退）：返回是否回退成功
function Invoke-Rollback([string]$why) {
  Say "=== rollback: $why"
  if ($NoRollback) { Say '  -NoRollback: not rolling back'; return $false }
  if ($Kind -eq 'kmdf') { Say '  this install was the KMDF package itself: nothing to roll back to'; return $false }
  $rbInf = Join-Path $RollbackPackage 'rk3588gpu.inf'
  if (-not (Test-KmdfInf $rbInf)) { Say "  ROLLBACK IMPOSSIBLE: no KMDF rk3588gpu.inf in $RollbackPackage"; return $false }
  try {
    if (Test-Path -LiteralPath (Join-Path $RollbackPackage 'SHA256SUMS')) { [void](Test-PackageSums $RollbackPackage) }
    $rbCer = Join-Path $RollbackPackage 'rock5t-driver-test.cer'
    if (-not (Test-Path -LiteralPath $rbCer)) { $rbCer = Join-Path $dir 'rock5t-driver-test.cer' }
    $r = Install-DriverPackage $rbInf $rbCer
    if ($r.Reboot) { $script:needReboot = $true }
    $dev = Restart-GpuDevice
    $okNow = $dev -and $dev.Status -eq 'OK' -and (Get-DevProp 'DEVPKEY_Device_DriverInfPath') -eq $r.Pkg.Driver
    Say ("  rollback result: device {0}, INF {1}, class {2}" -f $(if ($dev) { $dev.Status } else { 'absent' }), (Get-DevProp 'DEVPKEY_Device_DriverInfPath'), $(if ($dev) { $dev.Class } else { '-' }))
    return [bool]$okNow
  } catch {
    Say "  ROLLBACK FAILED: $_"
    return $false
  }
}

Say "install-gpu $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz') on $([Environment]::MachineName), package $dir ($Kind)"
Say ("mode: " + $(if ($DriverOnly) { 'driver only' } elseif ($SsdtOnly) { 'SSDT only' } else { 'SSDT + driver' }) + $(if ($VerifyOnly) { ' (verify only)' } else { '' }))

# ---- 1. 校验包 ----
Say '=== 1. verify the package'
$need = @()
if (-not $SsdtOnly) {
  $need += "$Rel$($V.Inf)", "$Rel$($V.Cat)", "${Rel}rk3588gpu.sys", 'rock5t-driver-test.cer'
  if ($Kind -eq 'kmdf') { $need += 'gpudiag.ps1' } else { $need += "${Rel}mali_csffw.bin" }
  if ($Kind -eq 'wddm') {   # UMD 随 KMD 包进 DriverStore；三件式包三件都要在；四件式另要 x86 那份
    $need += @($UmdFiles | ForEach-Object { "${Rel}$_" }) + "${Rel}rk_umd_deny.txt"
    Say ("  UMD files: {0} ({1})" -f ($UmdFiles -join ', '), $UmdKindText)
  }
}
if (-not $DriverOnly) { $need += $ssdtName }
# -PackageVerified：调用方在同一次运行里已整包核过，这里只核这次要装的文件（-VerifyOnly 不认它，总是整包核）
$listed = Test-PackageSums $dir -Only $(if ($PackageVerified -and -not $VerifyOnly) { [string[]]$need } else { $null })
foreach ($n in $need) { if (-not $listed.ContainsKey($n.ToLower())) { throw "$n is needed but not listed in SHA256SUMS" } }
$ctl = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control' -Name SystemStartOptions -ErrorAction SilentlyContinue
$sso = if ($ctl) { $ctl.SystemStartOptions } else { '' }
Say "  SystemStartOptions: $sso"
if ("$sso" -notmatch 'TESTSIGNING') {
  if ($VerifyOnly) { Say '  NOTE: test signing is off on this machine (only matters on the board)' }
  else { throw 'test signing is off (bcdedit /set testsigning on + reboot): neither ACPITABL.DAT nor the test-signed driver would load' }
}
$pkgFirmware = Join-Path $drvDir 'mali_csffw.bin'
if ($Kind -eq 'kmdf') {
  if (-not (Test-Path -LiteralPath $StageFirmware)) { Say "  WARNING: $StageFirmware not found (gpudiag fw load needs it)" }
  elseif ((Get-FileHash -LiteralPath $StageFirmware -Algorithm SHA256).Hash.ToLower() -ne $FirmwareSha256) { Say "  WARNING: $StageFirmware sha256 is not $FirmwareSha256" }
  else { Say "  firmware $StageFirmware ok" }
} elseif (-not $SsdtOnly) {
  if ((Get-FileHash -LiteralPath $pkgFirmware -Algorithm SHA256).Hash.ToLower() -ne $FirmwareSha256) { Say "  WARNING: package firmware sha256 is not $FirmwareSha256" }
  else { Say "  package firmware ${Rel}mali_csffw.bin ok (the INF installs it into the driver store next to rk3588gpu.sys)" }
}
$pkgVersion = $null
if (-not $SsdtOnly) {
  $m = Select-String -LiteralPath (Join-Path $drvDir $V.Inf) -Pattern '^\s*DriverVer\s*=\s*[^,]+,\s*([0-9.]+)' | Select-Object -First 1
  if (-not $m) { throw "no DriverVer in $Rel$($V.Inf)" }
  $pkgVersion = $m.Matches[0].Groups[1].Value
  Say "  package driver version $pkgVersion ($Kind, class $($V.Class), service $($V.Service))"
}
if (-not $DriverOnly) {
  $src = Join-Path $dir $ssdtName
  Say "  package SSDT source: $ssdtName ($(if ($NoAudioNodes) { 'without HDMI audio nodes' } else { 'with HDMI audio nodes' }))"
  $h = Get-AcpiHeader $src
  Say ("  package table: {0} {1} bytes, OEM '{2}' table '{3}', checksum {4}" -f $h.Signature, $h.Length, $h.OemId, $h.TableId, $(if ($h.ChecksumOk) { 'ok' } else { 'BAD' }))
  if (-not $h.Ours -or -not $h.ChecksumOk -or $h.Length -ne (Get-Item -LiteralPath $src).Length) { throw "the package $ssdtName is not a valid RKCP/RKGPU SSDT" }
}
# 包里带 vulkan\（PanVK ICD，build.ps1 6b 打进去）时顺带核对（只看包）："pkg" 行必须全 ok；装前
# "installed/registry MISSING" 属预期（install-vulkan.ps1 也这么区分），所以只按 run-vulkan-board.ps1 的 pkg 判据抓包问题。
if ($VerifyOnly -and -not $NoVulkan -and (Test-Path -LiteralPath (Join-Path $dir 'vulkan\install-vulkan.ps1'))) {
  $vkPkg = Join-Path $dir 'vulkan'
  Say '=== 1b. verify the vulkan ICD package (vulkan\; "installed/registry MISSING" before install is expected)'
  $vkOut = @(& pwsh -NoProfile -File (Join-Path $vkPkg 'install-vulkan.ps1') -VerifyOnly -Pkg $vkPkg 2>&1 | ForEach-Object { "$_" })
  $vkExit = $LASTEXITCODE
  foreach ($l in $vkOut) { Say "  $l" }
  Say "  (exit $vkExit)"
  $vkBad = @($vkOut | Where-Object { $_ -match '^\s*(MISSING|MISMATCH)\s+pkg\b|not listed in SHA256SUMS|package: \d+ problem|PE machine is|library_path is' })
  if ($vkBad.Count) { throw "vulkan package check failed: $($vkBad[0].Trim())" }
  Say "  vulkan package $(if ($vkExit) { "verify exit $vkExit (installed/registry state only, see above)" } else { 'ok' })"
}
if ($VerifyOnly) { Say 'VerifyOnly: package OK; nothing installed'; exit 0 }

# ---- 2. SSDT ----
$needReboot = $false
$drvReboot = $false       # 驱动这一步要求重启（add-driver 3010 / 强制更新 rebootRequired / restart-device 3010）
$rebootPending = $false   # 判了"reboot pending"（不核对、不回退）→ 退出码 3010
if (-not $DriverOnly) {
  Say '=== 2. SSDT (System32\ACPITABL.DAT)'
  $src = Join-Path $dir $ssdtName
  $dst = Join-Path $env:windir 'System32\ACPITABL.DAT'
  if (Test-Path -LiteralPath $dst) {
    $eh = Get-AcpiHeader $dst
    if ((Get-FileHash -LiteralPath $dst).Hash -eq (Get-FileHash -LiteralPath $src).Hash) {
      Say '  System32\ACPITABL.DAT already is this table (identical): unchanged'
    } elseif ($SsdtReplace) {
      # install-resident.ps1 换表。旧表先备份；拷完按哈希核对。表在开机时生效，所以要求重启。
      $bk = Join-Path $GpuRoot "backup\$ts"
      New-Item -ItemType Directory -Force $bk | Out-Null
      Copy-Item -LiteralPath $dst (Join-Path $bk 'ACPITABL.DAT')
      Say ("  System32\ACPITABL.DAT differs: {0}, OEM '{1}' table '{2}', {3} bytes" -f $eh.Signature, $eh.OemId, $eh.TableId, $eh.Length)
      Say "  backed up to $bk\ACPITABL.DAT"
      Copy-Item -LiteralPath $src $dst
      if ((Get-FileHash -LiteralPath $dst).Hash -ne (Get-FileHash -LiteralPath $src).Hash) { throw 'copy of ACPITABL.DAT to System32 does not match' }
      Say "  replaced System32\ACPITABL.DAT with the package table (-SsdtReplace); the old table is in $bk\ACPITABL.DAT"
      $needReboot = $true; $rebootPending = $true   # 换表在开机时生效，真以 3010 结束
    } else {
      $bk = Join-Path $GpuRoot "backup\$ts"
      New-Item -ItemType Directory -Force $bk | Out-Null
      Copy-Item -LiteralPath $dst (Join-Path $bk 'ACPITABL.DAT')
      Say ("  System32\ACPITABL.DAT exists and differs: {0}, OEM '{1}' table '{2}', {3} bytes" -f $eh.Signature, $eh.OemId, $eh.TableId, $eh.Length)
      Say "  backed up to $bk\ACPITABL.DAT; NOT overwritten (only one ACPITABL.DAT can exist)"
      if ($eh.Ours) { Say '  it is an older gpu-win table: run uninstall-gpu.ps1 -SsdtOnly (moves it to backup\), then this script again' }
      else { Say '  it is NOT a gpu-win table (another test table?): decide by hand; never put two tables in place' }
      throw 'System32\ACPITABL.DAT exists (backed up, not overwritten)'
    }
  } else {
    $bk = Join-Path $GpuRoot "backup\$ts"
    New-Item -ItemType Directory -Force $bk | Out-Null
    $code = Invoke-Native 'reg.exe' @('save', 'HKLM\SYSTEM', (Join-Path $bk 'SYSTEM.hiv'), '/y')
    if ($code) { throw "reg save failed ($code)" }
    Copy-Item -LiteralPath $src $dst
    if ((Get-FileHash -LiteralPath $dst).Hash -ne (Get-FileHash -LiteralPath $src).Hash) { throw 'copy of ACPITABL.DAT to System32 does not match' }
    Say "  copied to $dst (SYSTEM hive saved to $bk\SYSTEM.hiv)"
    $needReboot = $true
  }
}

# ---- 3. 驱动 ----
$failed = $false
if (-not $SsdtOnly) {
  Say "=== 3. driver package ($Kind)"
  # a. 装前备份
  $bkd = Join-Path $GpuRoot "backup\$ts\driver"
  New-Item -ItemType Directory -Force $bkd | Out-Null
  [void](Save-Native 'pnputil.exe' @('/enum-drivers') (Join-Path $bkd 'pnputil-enum-drivers.txt'))
  [void](Save-Native 'pnputil.exe' @('/enum-devices', '/instanceid', $InstanceId, '/drivers') (Join-Path $bkd 'pnputil-device.txt'))
  foreach ($k in @(@('rk3588gpu', 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu'), @('rk3588gpuc', 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpuc'),
                   @('GraphicsDrivers', 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'))) {
    if (Test-Path -LiteralPath ("Registry::" + $k[1])) { [void](Save-Native 'reg.exe' @('export', $k[1], (Join-Path $bkd "$($k[0]).reg"), '/y') (Join-Path $bkd "$($k[0]).reg.log")) }
  }
  $dev = Get-GpuDevice
  if ($dev) {
    $prev = [pscustomobject]@{ Status = $dev.Status; Class = $dev.Class; Inf = (Get-DevProp 'DEVPKEY_Device_DriverInfPath'); Version = (Get-DevProp 'DEVPKEY_Device_DriverVersion') }
    [IO.File]::WriteAllText((Join-Path $bkd 'device-before.txt'), ($prev | Format-List | Out-String), $Utf8)
    Say ("  device {0}: status {1}, class {2}, INF {3}, version {4}" -f $InstanceId, $prev.Status, $prev.Class, $prev.Inf, $prev.Version)
  } else {
    $prev = $null
    Say "  device $InstanceId not present (the SSDT is not loaded yet): the package only goes into the driver store"
  }
  Say "  backup of the driver state: $bkd"

  # b. KMDF 驱动正在跑时：KMDF 的做法（gpudiag power off）；WDDM 驱动的电源归它自己
  $gdPkg = Join-Path $dir 'gpudiag.ps1'
  if ($dev -and $dev.Status -eq 'OK' -and $dev.Class -eq 'System') {
    $st = Get-GpuState $gdPkg
    if ($st -and [int]$st.HwState -ne 0) {
      Say "  the GPU is powered by the running KMDF driver (HwState $($st.HwState)): gpudiag power off first"
      & $gdPkg power off -LogDir (Join-Path $GpuRoot 'logs')
      if ($LASTEXITCODE) { Say "  WARNING: power off returned $LASTEXITCODE; the old instance tears down in D0Exit (see rk3588gpu-kernel.log)" }
    }
  }

  # Display 类（wddm 变体）的全局开关 HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\DisableAutoAcpiPostDeivce
  # （值名拼写照 dxgkrnl 二进制，就是 "Deivce"）：系统在 add-driver 那次设备启动的 DpiAddDevice 里读它一次。
  # 目标值按 Parameters\GpuDisplay 判（Get-PostDeviceSwitchPlan）：显示配置要 0，让本设备被记成 POST 设备，
  # dxgkrnl 在同一次设备启动里撤销基本显示回退，升级只伴随 add-driver 自己那一次设备重启；
  # render-only 要 1，否则 StartAdapter 回 0xC01E0004（Code 43）。已是目标值只记一行；要改时用 reg.exe 写并读回，
  # 读不回目标值就抛终止错误（什么都还没装）。mcdm 变体、KMDF 包、-SsdtOnly、-VerifyOnly、uninstall-gpu.ps1 都不碰它；
  # 卸载不删（删值命令见 tools/README.md）。3a 的 GraphicsDrivers 键备份在写之前做。
  if ($Kind -eq 'wddm') {
    $postName = 'DisableAutoAcpiPostDeivce'
    $gdKeyPs = 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
    $gdKeyReg = 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
    $gdItem = Get-Item -LiteralPath $gdKeyPs -ErrorAction SilentlyContinue
    $postKind = $null
    $postVal = $null
    if ($gdItem -and ($gdItem.GetValueNames() -contains $postName)) { $postKind = $gdItem.GetValueKind($postName); $postVal = $gdItem.GetValue($postName) }
    # Parameters\GpuDisplay：值缺席时驱动的缺省是 1（显示）；
    # 只有显式写成 0 才是 render-only，按那个配置判 POST 开关。
    $gpuDisplay = 1
    $postPar = Get-ItemProperty -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Services\$($V.Service)\Parameters" -ErrorAction SilentlyContinue
    if ($postPar -and $postPar.PSObject.Properties['GpuDisplay'] -and [int]$postPar.GpuDisplay -eq 0) { $gpuDisplay = 0 }
    $postPlan = Get-PostDeviceSwitchPlan $gpuDisplay "$postKind" $postVal
    Say "  POST device switch: $postName $($postPlan.Text)"
    if ($postPlan.Write -ne 'keep') {
      $code = Invoke-Native 'reg.exe' @('add', $gdKeyReg, '/v', $postName, '/t', 'REG_DWORD', '/d', "$($postPlan.Want)", '/f')
      $gdItem = Get-Item -LiteralPath $gdKeyPs -ErrorAction SilentlyContinue
      $back = if ($gdItem -and ($gdItem.GetValueNames() -contains $postName)) { $gdItem.GetValue($postName) } else { $null }
      if ($code -ne 0 -or "$back" -ne "$($postPlan.Want)") { throw "POST device switch: could not set $postName = $($postPlan.Want) (reg.exe exit $code, read back '$back'); $($postPlan.Why)" }
      Say "  POST device switch: $postName = $($postPlan.Want) written and read back (to remove: reg delete $gdKeyReg /v $postName /f; key backup: $bkd\GraphicsDrivers.reg)"
    }
  }

  # 内核日志的落盘开关 Parameters\LiveLog：发行缺省 0（INF 与驱动的缺省都是 0），开发板要读这个文件，所以在装包
  # 之前显式写 1。add-driver /install 自己就会把设备起一次，写晚了这一次启动就没有内核日志文件。写不进就停：
  # 后面每一步的核对都靠内核日志，带 0 装下去要再上板一轮。服务键还不存在时（首次安装）连同它一起建出来，
  # INF 的 AddReg 带 NOCLOBBER，装包时保留这次写的 1。
  $liveLog = Set-GpuLiveLogOn $V.Service
  Say "  kernel log switch: $($liveLog.Text)"
  if (-not $liveLog.Ok) { throw "kernel log switch: $($liveLog.Text)" }
  # 物理地址读写开关 Parameters\DiagPhysAccess：发行缺省 0，开发板的 gpudiag 与 startfail 都经 0x811 读寄存器，
  # 所以在装包之前显式写 1。开关在 StartDevice 读一次，写晚了这一轮要再重启一次设备。
  $physAccess = Set-GpuDiagPhysAccessOn $V.Service
  Say "  diag phys access switch: $($physAccess.Text)"
  if (-not $physAccess.Ok) { throw "diag phys access switch: $($physAccess.Text)" }

  # 3c～3e 包进 try/catch。Install-DriverPackage 有三处 throw（pnputil /add-driver 非 0/3010/259、装后驱动库里找不到包、
  # UpdateDriverForPlugAndPlayDevicesW 失败），restart/核对里的 cmdlet 在 EAP Stop 下也会抛；若一抛脚本就终止、不回退、
  # install-*.log 里也没有异常文字。现在：记异常、置失败、设备在就回退，然后照常走第 4、5 步（RESULT: FAILED、exit 1）；
  # 3g 删旧包整体跳过（抛在 3c 时 $r/$newPkg 为空，StrictMode 3 下取属性会再抛）。
  $stepThrew = $false
  try {
    # c. 显式切换
    $inf = Join-Path $drvDir $V.Inf
    $r = Install-DriverPackage $inf (Join-Path $dir 'rock5t-driver-test.cer')
    $newPkg = $r.Pkg
    if ($r.Reboot) { $needReboot = $true; $drvReboot = $true }

    # d. 重启设备（已经是新包且版本一致、状态 OK、没给 -DriverOnly、驱动这一步也没要求重启就跳过）
    $dev = Get-GpuDevice
    $loaded = $null
    if ($dev) {
      $sameNow = ($dev.Status -eq 'OK') -and ((Get-DevProp 'DEVPKEY_Device_DriverInfPath') -eq $newPkg.Driver) -and ((Get-DevProp 'DEVPKEY_Device_DriverVersion') -eq $pkgVersion)
      if ($Kind -eq 'kmdf') {
        $st = if ($dev.Status -eq 'OK') { Get-GpuState $gdPkg } else { $null }
        $loaded = if ($st) { $st.DriverVersion } else { $null }
        $sameNow = $sameNow -and ($loaded -eq $pkgVersion)
      }
      if ($NoRestart) { Say '  -NoRestart: device not restarted' }
      # 强制更新回了 rebootRequired 时属性已是新包但映像可能是旧的，不走"已在跑、不重启"的捷径
      elseif ($sameNow -and -not $DriverOnly -and -not $drvReboot) { Say "  device already runs $($newPkg.Driver) $pkgVersion and is OK: no restart" }
      else {
        $dev = Restart-GpuDevice
        Say "  after the restart: status $(if ($dev) { $dev.Status } else { 'absent' })"
      }
    }

    # e./f. 装后核对与失败回退
    if ($dev) {
      # 形态互换的判定排在 -NoRestart 捷径之前：install-resident 用 -DriverOnly -NoRestart 调本脚本，类切换这一支不能被 -NoRestart 挡掉。
      # $prev 是 3a 记下的装前设备（设备不在时为 $null）；只有 Display 与 ComputeAccelerator 互换时接管，其余交回原有分支（类相同行为一字不变）。
      $clsSw = if ($Kind -ne 'kmdf') { Get-ClassSwitchDecision $(if ($prev) { $prev.Class } else { $null }) $V.Class $dev.Status (Get-DevProp 'DEVPKEY_Device_ProblemCode') (Get-DevProp 'DEVPKEY_Device_DriverInfPath') (Get-DevProp 'DEVPKEY_Device_DriverVersion') $newPkg.Driver $pkgVersion } else { $null }
      if ($clsSw -and $clsSw.Kind -eq 'reboot') {
        Say '=== 3e. post-install checks: REBOOT PENDING (device class switch)'
        Say "  $($clsSw.Why)"
        Say "  bound to this package: INF $($newPkg.Driver), version $pkgVersion; the device status and the new class are checked after the reboot"
        $needReboot = $true; $rebootPending = $true
      } elseif ($clsSw -and $clsSw.Kind -eq 'fail') {
        Say '=== 3e. post-install checks'
        Say "  FAIL: $($clsSw.Why)"
        $failed = $true
        $rbOk = Invoke-Rollback ("device class switch did not bind this package: " + $clsSw.Why)
        Say "  rollback $(if ($rbOk) { 'succeeded: the KMDF archive driver is running again' } else { 'NOT done or failed (see above)' })"
      } elseif ($Kind -eq 'kmdf') {
        $st = if ($dev.Status -eq 'OK') { Get-GpuState $gdPkg } else { $null }
        $loaded = if ($st) { $st.DriverVersion } else { $null }
        Say "  KMDF driver running: $loaded (package $pkgVersion)"
        # KMDF 分支本来就核实际加载的版本；版本不符同样判 reboot pending（退出码 3010），与wddm/mcdm 包同一语义。
        # 读不到运行版本时（例如 WDDM → KMDF 切换、restart-device 3010、WDDM 映像还在跑，旧 gpudiag 打不开 \\.\rk3588gpu），
        # 驱动这一步要求过重启就同样判 pending，不当作"成功"放过去
        if ($loaded -and $loaded -ne $pkgVersion) { Say "  WARNING: rk3588gpu $loaded still runs; a reboot is needed to load $pkgVersion"; $needReboot = $true; $rebootPending = $true }
        elseif (-not $loaded -and $drvReboot) { Say '  could not read the running driver version and the driver step asked for a reboot: REBOOT PENDING (the previous image may still run)'; $rebootPending = $true }
        elseif (-not $loaded) { Say '  WARNING: could not read the running driver version (device not OK?); see rk3588gpu-kernel.log and setupapi.dev.log'; $failed = ($dev.Status -ne 'OK') }
      } elseif ($NoRestart) {
        Say '  post-install checks skipped (-NoRestart: the new image is not loaded yet)'
      } elseif ($drvReboot) {
        # 驱动这一步要求重启（pnputil /add-driver 3010、强制更新 rebootRequired、restart-device 3010）：旧映像可能还在跑而
        # 属性已是新包（核对会误过），或设备挂着"需重启"的问题码（核对会误判失败并回退，把"只需重启"掩盖掉）。判 reboot pending：
        # 不核对、不回退，退出码 3010；重启后再跑一次本脚本（同包同参数）做装后核对。
        Say '=== 3e. post-install checks: REBOOT PENDING'
        Say '  the driver step asked for a reboot (pnputil 3010 / forced update rebootRequired / restart-device 3010):'
        Say '  the old image may still be loaded, so the checks and the rollback are deferred until after the reboot'
        $rebootPending = $true
      } else {
        Say '=== 3e. post-install checks'
        $fails = @(Test-WddmInstall $newPkg.Driver $pkgFirmware)
        if ($fails.Count) {
          foreach ($f in $fails) { Say "  FAIL: $f" }
          $failed = $true
          $rbOk = Invoke-Rollback ("post-install checks failed: " + ($fails -join '; '))
          Say "  rollback $(if ($rbOk) { 'succeeded: the KMDF archive driver is running again' } else { 'NOT done or failed (see above)' })"
        } else {
          Say "  post-install checks: all passed ($($V.Class) class, $($newPkg.Driver), $pkgVersion, running image confirmed where applicable)"
        }
      }
    }
  } catch {
    # 异常文字进 install-*.log；设备在就回退（-NoRollback / 装的就是 KMDF 包时 Invoke-Rollback 自己会不回退）
    $stepErr = $_.Exception.Message
    $stepThrew = $true
    $failed = $true
    Say "  INSTALL STEP FAILED: $stepErr"
    if (Get-GpuDevice) {
      $rbOk = Invoke-Rollback ("install step failed: " + $stepErr)
      Say "  rollback $(if ($rbOk) { 'succeeded: the KMDF archive driver is running again' } else { 'NOT done or failed (see above)' })"
    } else {
      Say "  device $InstanceId not present: nothing to roll back"
    }
  }

  # g. 删同一变体的旧包（新包确认在用或设备不在时）；其它变体留在库里供显式切换
  if ($stepThrew) {
    Say '  older packages kept (the install step failed)'
  } elseif ($rebootPending) {
    Say '  older packages kept (reboot pending: the new one is not confirmed running yet)'
  } else {
    $confirmed = (-not $dev) -or ((-not $failed) -and ((Get-DevProp 'DEVPKEY_Device_DriverInfPath') -eq $newPkg.Driver))
    if ($confirmed) {
      foreach ($p in Get-GpuPackages | Where-Object { $_.Driver -ne $newPkg.Driver -and $_.ClassName -eq $newPkg.ClassName -and (Split-Path -Leaf $_.OriginalFileName) -eq $V.Inf }) {
        $code = Invoke-Native 'pnputil.exe' @('/delete-driver', $p.Driver)
        if ($code) { Say "  kept $($p.Driver) (pnputil $code)" }
      }
    } else { Say '  older packages kept (the new one is not confirmed running)' }
  }
}

# ---- 4. 工具与日志轮转 ----
Say '=== 4. tools and logs'
$toolsDir = Join-Path $GpuRoot 'tools'
foreach ($n in 'gpudiag.ps1', 'run-stage0.ps1', 'run-stage2-t4a.ps1', 'run-stage2-t4b.ps1', 'recover.sh', 'uninstall-gpu.ps1', 'install-gpu.ps1',
             'install-resident.ps1', 'resident-recover.ps1') {   # 恢复脚本在固定位置 <GpuRoot>\tools\（桌面黑了也能 ssh 直接跑）
  $f = Join-Path $dir $n
  if (Test-Path -LiteralPath $f) { Copy-Item -LiteralPath $f $toolsDir -Force; Say "  $n -> $toolsDir" } else { Say "  ($n not in the package)" }
}
$kp = Join-Path $dir 'kmtprobe-arm64.exe'
if (Test-Path -LiteralPath $kp) { Copy-Item -LiteralPath $kp (Join-Path $toolsDir 'kmtprobe.exe') -Force; Say "  kmtprobe-arm64.exe -> $toolsDir\kmtprobe.exe" }
$kl = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log'
if ((Test-Path -LiteralPath $kl) -and (Get-Item -LiteralPath $kl).Length -gt 8MB) {
  try { Rename-Item -LiteralPath $kl "rk3588gpu-kernel.$ts.log"; Say "  rotated rk3588gpu-kernel.log -> rk3588gpu-kernel.$ts.log" }
  catch { Say "  rk3588gpu-kernel.log > 8 MB but in use (driver running): not rotated" }
}

# ---- 4b. Vulkan ICD（包里可选的 vulkan\；install-vulkan.ps1 自己核包、拷 C:\rock5t\gpu\vulkan\ 并注册 HKLM\SOFTWARE\Khronos\Vulkan\Drivers） ----
Say '=== 4b. vulkan ICD (PanVK)'
$vkPkg = Join-Path $dir 'vulkan'
$vkInst = Join-Path $vkPkg 'install-vulkan.ps1'
if ($SsdtOnly) { Say '  skipped (-SsdtOnly)' }
elseif ($NoVulkan) { Say "  skipped (-NoVulkan$(if ($NoKhronos) { '; -NoKhronos ignored: -NoVulkan wins, the Khronos registration on the board is left as is' }))" }
elseif ($NoKhronos) {
  Say '  skipped (-NoKhronos: the wddm rk3588gpu.inf %13% registration owns the ICD)'
  $vkUn = Join-Path $GpuRoot 'vulkan\install-vulkan.ps1'
  if (Test-Path -LiteralPath $vkUn) {
    $code = Invoke-Native 'pwsh' @('-NoProfile', '-File', $vkUn, '-Uninstall')
    if ($code) { Say "  WARN: install-vulkan -Uninstall failed (exit $code); the Khronos value / C:\rock5t\gpu\vulkan\ may remain" }
  } else { Say "  (no $vkUn on the board: no Khronos registration to clean)" }
  # Khronos 清掉后，Vulkan 只靠 GPU 适配器软件键（rk3588gpu.inf 在 %13% 注册）：键缺 = 没有 Vulkan
  if ($Kind -in 'wddm', 'mcdm') {
    $gpuVals = @()
    # 设备无驱动时属性对象没有 Data 成员（同 Get-DevProp 的坑），先判成员在不在
    $gk = Get-DevProp 'DEVPKEY_Device_Driver'
    if ($gk) {
      $swv = Get-ItemProperty -LiteralPath ("HKLM:\SYSTEM\CurrentControlSet\Control\Class\" + $gk) -ErrorAction SilentlyContinue
      if ($swv -and $swv.PSObject.Properties['VulkanDriverName']) { $gpuVals = @($swv.VulkanDriverName | Where-Object { $_ }) }
    }
    if ($gpuVals.Count) { Say "  GPU software key VulkanDriverName: $($gpuVals -join ', ')" }
    else { Say '  WARNING: the GPU adapter software key has no VulkanDriverName: this system has NO Vulkan (the Khronos path was removed)' }
  }
}
elseif (Test-Path -LiteralPath $vkInst) {
  $code = Invoke-Native 'pwsh' @('-NoProfile', '-File', $vkInst, '-Pkg', $vkPkg)
  # 只记 WARN 不改退出码：驱动安装的成败不受 ICD 影响；装失败时 run-stage2-t4b.ps1 的 Vulkan 轮会把它暴露出来
  if ($code) { Say "  WARN: vulkan ICD install failed (exit $code)" }
} else {
  Say '  (no vulkan\ in the package)'
}

# ---- 4c. OpenCL 的 Khronos 全局键（只计算变体）：包里 wddm\ 的四件拷到 <GpuRoot>\opencl\，写两把全局键 ----
Say '=== 4c. opencl khronos registration (compute-only variant)'
$cl = Get-OpenClKhronosPlan (Join-Path $GpuRoot 'opencl')
$clDel = 0
function Remove-OpenClKhronos {
  foreach ($t in $cl.Keys) {
    try {
      $k = Open-KhronosKey $t.Sub 'write'
      if (-not $k) { Say "  HKLM\$($t.Sub) not present"; continue }
      $dec = $null
      try {
        if ($null -eq $k.GetValue($t.Value, $null)) { Say "  HKLM\$($t.Sub) '$($t.Value)' not present" }
        else {
          $k.DeleteValue($t.Value); $script:clDel++; Say "  deleted HKLM\$($t.Sub) '$($t.Value)'"
          $dec = Get-KhronosKeyCleanup $true @($k.GetValueNames()) @($k.GetSubKeyNames())
        }
      } finally { $k.Dispose(); $k = $null }
      if ($dec -and $dec.Delete) {
        # 键里删完自己的值后既无别的值也无子键：连键一起删，再逐级删空的 OpenCL、Khronos 两级（写值时一并建出的），
        # 装前这几级都不在时恢复装前的原样（开发板实测：装只计算变体之前两把键都不在）
        $pk = Open-KhronosKey (Split-Path -Path $t.Sub -Parent) 'write'
        if ($pk) { try { $pk.DeleteSubKey((Split-Path -Path $t.Sub -Leaf), $false); Say "  removed empty HKLM\$($t.Sub) ($($dec.Note))" } finally { $pk.Dispose() } }
        Remove-EmptyKhronosParents $t.Sub
      } elseif ($dec) { Say "  HKLM\$($t.Sub) kept: $($dec.Note)" }
    } catch { Add-ClWarn "Khronos value: HKLM\$($t.Sub) '$($t.Value)'" "delete failed: $($_.Exception.Message)" }
  }
  if (-not (Test-Path -LiteralPath $cl.Dir)) { Say "  $($cl.Dir) not present"; return }
  $left = @()
  foreach ($f in $cl.Files) {
    $p = Join-Path $cl.Dir $f
    if (-not (Test-Path -LiteralPath $p)) { continue }
    try { Remove-Item -LiteralPath $p -Force; $script:clDel++; Say "  deleted $p" }
    catch { $left += $f; Add-ClWarn "OpenCL file: '$p'" "delete failed: $($_.Exception.Message) (close the OpenCL program and run again)" }
  }
  if ($left.Count) { Say "  kept $($cl.Dir) ($($left -join ', ') still there)" }
  elseif (Get-ChildItem -LiteralPath $cl.Dir -Force) { Say "  kept $($cl.Dir) (other files still there)" }
  else { Remove-Item -LiteralPath $cl.Dir; Say "  removed empty $($cl.Dir)" }
}
if ($SsdtOnly) {
  Say '  skipped (-SsdtOnly)'
} elseif ($Kind -eq 'mcdm') {
  # 只计算变体不在显示类，加载器按适配器找不到它，只能读全局键。四件从包的 wddm\ 取：mcdm\ 不带 OpenCL
  $clSrc = Join-Path $dir 'wddm'
  $clCopy = 0
  Say "  copy $($cl.Files.Count) file(s) from $clSrc to $($cl.Dir)"
  New-Item -ItemType Directory -Force $cl.Dir | Out-Null
  foreach ($f in $cl.Files) {
    $src = Join-Path $clSrc $f
    $dst = Join-Path $cl.Dir $f
    if (-not (Test-Path -LiteralPath $src)) { Add-ClWarn "OpenCL file '$f'" "source '$src' is absent (the package carries no OpenCL set in wddm\)"; continue }
    if (-not $listed.ContainsKey("wddm\$f".ToLower())) { Add-ClWarn "OpenCL file '$f'" "'wddm\$f' is not listed in SHA256SUMS, the package copy is not checked" }
    try { Copy-Item -LiteralPath $src $dst -Force }
    catch { Add-ClWarn "OpenCL file '$f'" "copy to '$dst' failed: $($_.Exception.Message)"; continue }
    try { $got = (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash.ToLower(); $want = (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLower() }
    catch { Add-ClWarn "OpenCL file '$f'" "cannot hash '$dst': $($_.Exception.Message)"; continue }
    if ($got -ne $want) { Add-ClWarn "OpenCL file '$f'" "'$dst' has SHA256 $got, '$src' has $want"; continue }
    $clCopy++
    Say "  copied   $f"
  }
  $clOk = 0
  foreach ($t in $cl.Keys) {
    try {
      $k = Open-KhronosKey $t.Sub 'create'
      if (-not $k) { throw 'cannot open the key for writing' }
      try { $k.SetValue($t.Value, 0, [Microsoft.Win32.RegistryValueKind]::DWord) } finally { $k.Dispose() }
    } catch { Add-ClWarn "Khronos value: HKLM\$($t.Sub) '$($t.Value)'" "write failed: $($_.Exception.Message)"; continue }
    $kind = $null; $data = $null
    try {
      $k = Open-KhronosKey $t.Sub 'read'
      if ($k) { try { if ($null -ne $k.GetValue($t.Value, $null)) { $kind = $k.GetValueKind($t.Value); $data = $k.GetValue($t.Value) } } finally { $k.Dispose() } }
    } catch { Add-ClWarn "Khronos value: HKLM\$($t.Sub) '$($t.Value)'" "read back failed: $($_.Exception.Message)"; continue }
    $problem = Get-OpenClKhronosProblem $kind $data
    if ($problem) { Add-ClWarn "Khronos value: HKLM\$($t.Sub) '$($t.Value)'" $problem; continue }
    $clOk++
    Say "  ok       HKLM\$($t.Sub) '$($t.Value)' = 0 (REG_DWORD)"
  }
  Say ("opencl khronos: {0}/{1} file(s) in {2}, {3}/{4} value(s) ok{5}" -f $clCopy, $cl.Files.Count, $cl.Dir, $clOk, $cl.Keys.Count,
    $(if ($script:clWarn.Count) { ", $($script:clWarn.Count) reason(s) with problems, see the WARN lines above" } else { '' }))
} else {
  # wddm 与 KMDF 包的 OpenCL 由 INF 在 %13% 注册，全局键与目录都要撤：同名 DLL 按两个路径会被加载器算成两个平台
  Say "  skipped ($Kind package: the INF registers OpenCL in %13%); removing what a compute-only install left"
  Remove-OpenClKhronos
  Say ("opencl khronos: $Kind package: {0} value(s) and file(s) removed from the 64-bit and 32-bit keys and $($cl.Dir){1}" -f $clDel,
    $(if ($script:clWarn.Count) { ", $($script:clWarn.Count) reason(s) with problems, see the WARN lines above" } else { '' }))
}

# ---- 5. 结果 ----
Say '=== 5. result'
$dev = Get-GpuDevice
if ($dev) {
  Say ("  {0}: {1}, problem code {2}, class {3}, INF {4}, version {5}" -f $InstanceId, $dev.Status, (Get-DevProp 'DEVPKEY_Device_ProblemCode'), $dev.Class,
    (Get-DevProp 'DEVPKEY_Device_DriverInfPath'), (Get-DevProp 'DEVPKEY_Device_DriverVersion'))
  if ($dev.Status -eq 'OK' -and $dev.Class -eq 'System') { & (Join-Path $toolsDir 'gpudiag.ps1') state -LogDir (Join-Path $GpuRoot 'logs') }
} else { Say "  $InstanceId not present yet" }
if ($needReboot) {
  Say ''
  Say 'REBOOT REQUIRED (需要重启): C:\rock5t\tools\rock5t-boot.ps1 -Target windows   (a plain restart boots Armbian)'
} else {
  Say ''
  Say 'no reboot needed (不需要重启)'
}
Say "log: $logPath"
# 4c 的问题汇总（不判失败，只提示：OpenCL 的注册不影响驱动安装的成败）
if ($script:clWarn.Count) { Say ("  WARN: opencl khronos: " + (Get-ClWarnText)) }
if ($failed) { Say 'RESULT: FAILED'; exit 1 }
# 驱动这一步要求重启、没核对也没回退：单独的退出码 3010（run-stage2-t4a.ps1 遇到即停；deploy-gpu.ps1 当作"要重启"）
if ($rebootPending) { Say 'RESULT: REBOOT PENDING (exit 3010): reboot, then run this script again with the same package to check'; exit 3010 }
Say 'RESULT: OK'
exit 0
