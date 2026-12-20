# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# display-mode.ps1：在开发板上查询显示模式，或改分辨率、旋转与光标位置。
# 文档：TST-HLP-SCRPT
# 六种形态互斥：-Query | -ListModes | -Width -Height [-Hz] [-Native [-Interlaced]] [-Target <宽>x<高>@<刷新率> [-Scaling <名字>]] [-Save]
#   | -Rotate <0|90|180|270> | -CursorTo x,y | -Desktop <宽>x<高>|off。改之前、改之后都打印模式。
# -ListModes 是只读的一种：列出该适配器能用的全部模式，多台虚拟屏时按 -Display 选屏核模式表。
#   隔行的模式在宽高之后写 i（1920x1080i@30），与同宽高、同帧频的逐行（1920x1080@30）分开列：两者是不同的时序。
# 为什么要把自己在会话 1 里再跑一遍：ChangeDisplaySettingsEx 与 SetCursorPos 只作用于调用进程所在会话的窗口站。
#   ssh（ssh 服务与 WinRM 都在会话 0）没有交互窗口站：SetCursorPos 回 0，改模式也只改到不显示的对象上，
#   桌面上看不到，上板判据就落空。板上按 tools\x8-run1.ps1 的做法建一次性交互计划任务
#   （principal = 控制台用户、LogonType Interactive、不存密码），把本脚本以 -Session1 再跑一次，
#   输出重定向到临时文件，回来后原样打印；退出码经 DISPLAYMODE_EXIT_<n> 行带回来。
# 电脑上不需要这一套：进程本来就在桌面会话里，-Query 直接读当前模式。三种情况走本地：
#   进程不在会话 0（已经有桌面窗口站）；这台机器没装 rk3588gpu（不是开发板）；带 -Session1（计划任务里的那次）。
# 保存与不保存：缺省不保存，ChangeDisplaySettingsEx 的标志传 0，只在当次生效；重启开发板后回到保存的模式。
#   旋转一律不保存：保存会让下次开机直接是竖屏，回横屏又得跑一次。
#   -Save（只与 -Width -Height 合用）：标志传 CDS_UPDATEREGISTRY，模式同时存进当前用户的显示配置。
#   为什么要它：系统重新套用显示配置时（例如打开或关闭 HDR）取保存的桌面分辨率，不取当前生效的；不保存的分辨率
#   此时退回保存的那一个。开关 HDR 之前换的分辨率因此要加 -Save。
#   - 当前模式已经是请求的值时也照常调用：只当次生效的模式要靠这一次调用才存下来。
#   - 保存没有成功不改退出码，只反映在 RESULT 行的 saved= 上：模式本身已经换好。
#   saved mode 行与 RESULT 行的 saved=：EnumDisplaySettings(ENUM_REGISTRY_SETTINGS) 读回的是保存的模式。
#   -Query 与 -Width -Height 都打印 saved mode 行；它与当前模式不同，就说明当前模式没有保存。
# 旋转只用 Windows 的 dmDisplayOrientation：0 = DMDO_DEFAULT，1 = DMDO_90，2 = DMDO_180，3 = DMDO_270。
#   文档里没有别的角度值（45° 一类没有对应常量；本驱动也只报 0/90/180/270），所以 -Rotate 只收这四个数。
#   转 90/270 时主表面是竖的：目标方向与当前方向一横一竖就对换宽高，并把宽高写进 dmFields（见 Get-RotateRequest）。
# -Native（只与 -Width -Height 合用）：把输出时序也换成与桌面相同的分辨率与刷新率。
#   为什么要它：ChangeDisplaySettingsEx 只指定源模式（桌面分辨率），目标模式（送给显示器的时序）由系统挑。驱动能缩放时
#   系统留着显示器的首选时序，例如桌面 1920x1080、输出仍是 3840x2160，桌面是放大得到的。
#   做法：先照常调 ChangeDisplaySettingsEx，再用 QueryDisplayConfig 取当前活动路径，只把所选显示器那条路径的
#   目标模式换成请求的宽高与刷新率、路径缩放写 identity，其余路径与模式原样交回 SetDisplayConfig。
#   - 路径的缩放值只是意向，不能让系统换时序；不交目标模式时系统按最佳模式挑，结果仍是首选时序。所以目标模式必须显式交。
#   - 逐行请求（不带 -Interlaced）时目标模式的 scanLineOrdering 显式写 1（逐行）：当前是隔行时，不写就沿用隔行的值。
#   - 用户态没有接口能列出一个目标的全部时序。要交的时序按 CTA-861 / VESA DMT 的标准值填（见 $StdTimings）；
#     表里没有的分辨率按当前时序的消隐比例估算。先不带 SDC_ALLOW_CHANGES 验证（系统一个字段都不改，时序对不上就拒绝），
#     不过再带 SDC_ALLOW_CHANGES 验证一次（允许系统把时序细节调整成它接受的那一条）。两次都不过就不改，写出两个返回码。
#   - APPLY 缺省不带 SDC_SAVE_TO_DATABASE，只在当次生效；加 -Save 时带上，源模式与目标模式一起存进显示配置数据库。
#     加 -Save 时即使路径已经是请求的样子也交一次：为的是把它存下来。
#   - APPLY 之后轮询读回与驱动状态（0xE03 DISP_STATE 与 0xE0E DISP_PORTS）：驱动提交结论推进、HPD 连接稳定且
#     EDID 已读、读回目标模式连续相符即完成；驱动状态不可用时降级为按 CCD 连续读回确认，不固定死等 6000 ms。
#     带 SDC_ALLOW_CHANGES 时系统可能改回首选时序，或显示器短暂拉低 HPD 后按数据库重亮，读回不符仍判失败。
#   - 预检：请求的宽高与刷新率不在 EnumDisplaySettings 列出的模式里时什么都不改（连桌面分辨率也不改）。
# -Interlaced（只与 -Native 合用）：目标模式按隔行场频换，时序表里的刷新率就是场频（1080i60 的 60 是每场 60 次），
#   并把目标模式的 scanLineOrdering 写成 DISPLAYCONFIG_SCANLINE_ORDERING_INTERLACED_UPPERFIELDFIRST（2）。
#   为什么：驱动的目标模式表按 EDID 报隔行模式（整帧的有效区与总尺寸、VSyncFreq 是场频、扫描顺序隔行上场优先），
#   1080i60 与 1080p60 同宽高同刷新率，不交扫描顺序系统就挑到逐行那条。时序表里 1080i60 与 1080i50 两行是
#   2200×1125 与 2640×1125（整帧总行数）、像素时钟 74 250 000 Hz（一场的像素时钟）；表里没有的尺寸按当前时序的
#   消隐比例估算，像素时钟按总列 × 总行 × 场频 ÷ 2 算（隔行每帧两场）。
#   请求与预检的刷新率口径不同，两处各有依据：
#   - -Hz 是场频：提交的目标模式 vSyncFreq 写场频（60/1）。驱动按场频报告隔行模式（开发板实测 1080i60 报
#     60000/1000），开发板的显示文档与判据也按场频写（1080i60）。读回核对按同一口径与 -Hz 比较。
#   - 预检查 EnumDisplaySettings 的模式键，键里的刷新率是帧频：系统把隔行模式的 dmDisplayFrequency 写成帧频
#     （开发板实测 1080i60 列成 1920x1080i@30）。场频是偶数整数时帧频为场频的一半；其余场频取最接近的整数 [推断]。
#   读回的目标模式在 "native after" 行的 scanline= 一项核对（2 = 隔行上场优先）。
#   预检查模式表里带 i 的隔行键（1920x1080i@30）：给了 -Hz 时按帧频比，表里只有同宽高、同帧频的逐行时，-Interlaced
#   什么都不改；不给 -Hz 时只看有没有同宽高、带 i 的键。
# RESULT 行：-Width -Height 的结果行带 target=<宽>x<高>@<刷新率>，是读回的目标模式（不加 -Native 时也带）；
#   还带 saved=yes|no：yes = 给了 -Save、保存的调用返回成功、读回的保存模式是请求的宽高（给了 -Hz 时刷新率也相同）。
#   读回目标模式失败时写 unreadable(rc=<返回码>)；读法抛出异常时写 unreadable(<异常类型>: <消息>)，消息压成一行，
#   据此看得出是哪一步失败、为什么。
# -Target <宽>x<高>@<刷新率>（与 -Width -Height 合用）：分别给出源模式与目标模式。-Width -Height 是源模式
#   （桌面分辨率），-Target 是送给显示器的目标模式。它与 -Native、-Desktop、-Interlaced、-Save 互斥，原因见参数检查。
#   为什么要它：-Native 的目标模式宽高取自桌面，与源模式必然相同；要把不在协同枚举里的时序显式提交到
#   Linkr 所在的口（源 1280×720、目标 1360×768，读回的刷新率 60.01516），需要两者不同。
#   - 目标时序：请求的宽高与刷新率在 $StdTimings 里时取表值（1360x768@60 是 VESA DMT：总尺寸 1792×795、
#     像素时钟 85 500 000）；没有时按当前目标模式的消隐比例估算，并写一行 NOTE。估算的时序一般只有带
#     SDC_ALLOW_CHANGES 才过验证。
#   - 刷新率口径：显式目标模式的 vSyncFreq 写像素时钟与总像素数之比，与驱动报告目标模式的写法一致
#     （1360×768 读到 85500000/1424640，即 60.01516 Hz）；路径的 refreshRate 写同一个比值。-Native 写场频/1，
#     因为驱动按场频报告隔行模式；两种写法的读回核对都按请求的刷新率与 1 Hz 的容差比较。
#   - 路径缩放由 -Scaling 给：identity、centered、stretched、aspect（缺省）。缺省 aspect 的理由：保持宽高比、
#     画面完整，源与目标尺寸不同时也合法；identity 要求两侧尺寸相等（尺寸不等时系统按尺寸不配拒绝），
#     stretched 在宽高比不同时使画面变形。读回按同一幅画面核：宽高相等时四种缩放等价，宽高比相同时 stretched 与
#     aspect 等价（系统把同比例缩放的 aspect 回填成 stretched，开发板实测 30.26.1214.1709 的 resolutions 的 scale 一步
#     请求 aspect、提交行是 scaling 3 (stretched)），其余组合仍须与请求的那一档相同。
#   - 提交与读回照 -Native：源模式与目标模式在同一次 SetDisplayConfig 里交；先不带、再带 SDC_ALLOW_CHANGES 验证，
#     两次都不过就不改并写出两个返回码；APPLY 之后按驱动提交结论、HPD 稳定与 EDID 已读轮询读回，核对源模式宽高、
#     目标有效区、刷新率与路径缩放。结果行的 after= 是读回的源模式，target= 是读回的目标模式。
#   - 预检只查源模式：目标时序可以不在 EnumDisplaySettings 的模式表里，那正是本形态的用途。
# -Desktop <宽>x<高>：只改桌面分辨率，VidPn 源模式与输出时序不变，即让这个源进入虚拟模式，由合成一侧把桌面缩放到源模式。
#   为什么要它：-Width -Height（ChangeDisplaySettingsEx）把源模式一起换掉，系统改用路径缩放，不进虚拟模式；
#   合成后缩放的上板判据要一个处在虚拟模式的源。适配器声明了 VirtualModeSupport 时，系统让源进入虚拟模式的用户态途径是
#   带 SDC_VIRTUAL_MODE_AWARE 的 SetDisplayConfig（依据见 docs\external\dxgkrnl\virtual-mode.md"进入虚拟模式的途径"）。
#   做法：QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS | QDC_VIRTUAL_MODE_AWARE) 取当前配置，只改所选显示器路径的两处：
#   源模式（桌面分辨率）写请求的宽高；桌面图像信息的 PathSourceSize 保持 VidPn 源模式，DesktopImageRegion 写保持宽高比、
#   居中的最大区域，DesktopImageClip 写 (0,0,宽,高)。目标模式与其余路径原样交回。路径没有桌面图像信息时在模式数组末尾补一项。
#   - 先 SDC_VALIDATE（不带、再带 SDC_ALLOW_CHANGES），过了才 SDC_APPLY；都带 SDC_USE_SUPPLIED_DISPLAY_CONFIG 与
#     SDC_VIRTUAL_MODE_AWARE，不带 SDC_SAVE_TO_DATABASE：只在当次生效，重启开发板或热插拔重新点亮后回到数据库里的配置。
#   - APPLY 之后按驱动状态与 CCD 读回轮询确认：桌面不是请求的大小，或 VidPn 源模式、目标模式与改之前不同，就算失败并写出读回值。
#     不声明 VirtualModeSupport 时系统可能把源模式改为桌面大小（路径缩放），读回会报 VidPn 源模式变了。
#   - 路径不带 DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE 时照样按虚拟模式的写法交，写一行 NOTE：为的是记下系统的回答。
#   - 只处理旋转 1 与 3 的路径：旋转 90°/270° 时桌面与源模式一竖一横，不在本形态的范围内，不改并报错。
#   -Desktop off：桌面改回等于 VidPn 源模式（DesktopImageRegion 写整幅）。
#   结果行带 desktop=<桌面> source=<VidPn 源模式> target=<时序>，都是读回值。-Query 也打印这几项（desktop image 段）。
# 用法（板上，管理员 pwsh 7；经 ssh 也能跑，桌面黑时用它看模式）：
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Query
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -ListModes -Display \\.\DISPLAY5
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1920 -Height 1080 -Hz 60
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1920 -Height 1080 -Hz 60 -Native
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1920 -Height 1080 -Hz 60 -Native -Interlaced
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1280 -Height 720 -Target 1360x768@60
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1280 -Height 720 -Target 1360x768@60 -Scaling stretched
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 3840 -Height 2160 -Save
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Rotate 90
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -CursorTo 960,540
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Desktop 1280x720
#   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Desktop off
#   ssh $env:RK3588GPU_BOARD_HOST "pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Query"
# -Display 指定适配器（缺省用接在桌面上的主适配器）；-WaitSec 是等计划任务跑完的上限，缺省 30 s。
# -Session1 是内部开关：计划任务用它进会话 1，人在会话 1 的控制台窗口里也能直接跑。
# 退出码：0 = 成功（DISP_CHANGE_RESTART 也算成功，RESULT 行写 reboot_required=yes；-ListModes 列出模式也算）；
#   1 = 系统拒绝改模式，或这个会话里读不到接在桌面上的适配器，或 -ListModes 一个模式也读不到，
#       或 -Native 那一步失败（预检不过、找不到路径、SetDisplayConfig 返回非 0、读回的目标模式不是请求的值），
#       或 -Target 那一步失败（源模式预检不过、找不到路径、SetDisplayConfig 返回非 0、读回的源模式、目标模式或缩放不对），
#       或 -Desktop 失败（找不到路径、路径旋转 90°/270°、SetDisplayConfig 返回非 0、读回的桌面、VidPn 源模式或时序不对）；
#   2 = 会话 1 不可用（控制台没人登录、计划任务建不起来、缺管理员），或这台机器不是开发板却要改模式；
#   3 = SetCursorPos 失败；4 = 用法错误（两种以上形态同时给、-Width 与 -Height 没成对、
#   -Rotate 不是 0/90/180/270、-Native 或 -Save 没有与 -Width -Height 合用、-Interlaced 没有与 -Native 合用、
#   -Target 没有与 -Width -Height 合用、-Target 与 -Native 或 -Desktop 或 -Interlaced 或 -Save 合用、
#   -Scaling 没有与 -Target 合用、-Target 不是 <宽>x<高>@<刷新率>、-Scaling 不是 identity/centered/stretched/aspect、
#   -Desktop 不是 <宽>x<高> 或 off）。
#   用法错误在调用任何显示函数之前退出。
# 文档：TST-HLP-SCRPT
[CmdletBinding()]
param(
    [switch]$Query,
    [switch]$ListModes,
    [int]$Width,
    [int]$Height,
    [int]$Hz,
    [switch]$Native,
    [switch]$Interlaced,
    [string]$Target = '',
    [string]$Scaling = 'aspect',
    [switch]$Save,
    [int]$Rotate = -1,
    [string]$CursorTo = '',
    [string]$Desktop = '',
    [string]$Display = '',
    [switch]$Session1,
    [int]$WaitSec = 30
)
$ErrorActionPreference = 'Stop'
$BoardKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu'
$TempDir = 'C:\rock5t\tmp'

# 走宿主输出，不进管道：本脚本的函数要返回退出码，日志行混进返回值会把判断搞乱（照 display-path.ps1 的做法）。
function Say([string]$s) { Write-Host $s }
# 用法错误也打 RESULT：其它出口都有这一行，缺了它时看日志的人分不清是"没跑起来"还是"参数给错"。
function Fail-Usage([string]$Why) {
    Say "ERROR: $Why"
    Say "RESULT: FAILED (usage error, nothing changed: $Why)"
    exit 4
}

# ---- Win32 -----------------------------------------------------------------------------------------------------------
# 模式与光标用 user32 的五个调用；字段顺序按 DEVMODEW（dmSize 220）。结构体在会话里一次编译，-Session1 那次也用它。
# 另有显示配置（CCD）的四个调用，读目标模式、-Native 与 -Desktop 用：路径与模式按原始字节收发（byte[] 由运行时钉住后传指针），
# 字段偏移见 $CcdPathBytes 处的注释。display-topo.ps1 有同样的四个声明：两个脚本各自单独拷到板上运行，不共用文件。
$NativeDllVer = '1.0.64802.9568'
if (-not ('DispMode' -as [type])) {
    $dllLoaded = $false
    $dllReason = 'absent'
    $dllName = 'display-mode.native.dll'
    $dllCandidates = @(if (-not [string]::IsNullOrEmpty($env:GPUWIN_BOARD_TOOLS_DIR)) {
        Join-Path $env:GPUWIN_BOARD_TOOLS_DIR $dllName
    } elseif ($PSScriptRoot) {
        Join-Path $PSScriptRoot $dllName
        Join-Path $PSScriptRoot "lib\$dllName"
    })
    foreach ($cand in $dllCandidates) {
        if (-not (Test-Path -LiteralPath $cand -PathType Leaf)) { continue }
        try {
            $gotVer = [System.Reflection.AssemblyName]::GetAssemblyName($cand).Version.ToString()
            if ($gotVer -eq $NativeDllVer) {
                $null = [System.Reflection.Assembly]::LoadFrom($cand)
                if ('DispMode' -as [type]) { $dllLoaded = $true; break }
                $dllReason = 'missing_type'
            } else {
                $dllReason = $gotVer
            }
        } catch {
            $dllReason = 'unreadable'
        }
    }
    if (-not $dllLoaded) {
        [Console]::Error.WriteLine(('ENV display-mode case=preload obj=assembly field=version want={0} got={1} ctx="dll={2},fallback=inline"' -f $NativeDllVer, $dllReason, $dllName))
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class DispMode {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct DEVMODE {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
        public ushort dmSpecVersion;
        public ushort dmDriverVersion;
        public ushort dmSize;
        public ushort dmDriverExtra;
        public uint dmFields;
        public int dmPositionX;
        public int dmPositionY;
        public uint dmDisplayOrientation;
        public uint dmDisplayFixedOutput;
        public short dmColor;
        public short dmDuplex;
        public short dmYResolution;
        public short dmTTOption;
        public short dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
        public ushort dmLogPixels;
        public uint dmBitsPerPel;
        public uint dmPelsWidth;
        public uint dmPelsHeight;
        public uint dmDisplayFlags;
        public uint dmDisplayFrequency;
        public uint dmICMMethod;
        public uint dmICMIntent;
        public uint dmMediaType;
        public uint dmDitherType;
        public uint dmReserved1;
        public uint dmReserved2;
        public uint dmPanningWidth;
        public uint dmPanningHeight;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct DISPLAY_DEVICE {
        public int cb;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceString;
        public uint StateFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceID;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct POINT { public int X; public int Y; }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern bool EnumDisplayDevices(string lpDevice, uint iDevNum, ref DISPLAY_DEVICE lpDisplayDevice, uint dwFlags);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern bool EnumDisplaySettings(string lpszDeviceName, int iModeNum, ref DEVMODE lpDevMode);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int ChangeDisplaySettingsEx(string lpszDeviceName, ref DEVMODE lpDevMode, IntPtr hwnd, uint dwflags, IntPtr lParam);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetCursorPos(int x, int y);

    [DllImport("user32.dll")]
    public static extern bool GetCursorPos(out POINT p);

    [DllImport("user32.dll")]
    public static extern int GetDisplayConfigBufferSizes(uint flags, out uint numPaths, out uint numModes);

    [DllImport("user32.dll")]
    public static extern int QueryDisplayConfig(uint flags, ref uint numPaths, [In, Out] byte[] paths, ref uint numModes, [In, Out] byte[] modes, IntPtr topologyId);

    [DllImport("user32.dll")]
    public static extern int SetDisplayConfig(uint numPaths, [In] byte[] paths, uint numModes, [In] byte[] modes, uint flags);

    [DllImport("user32.dll")]
    public static extern int DisplayConfigGetDeviceInfo([In, Out] byte[] requestPacket);

    [StructLayout(LayoutKind.Sequential)]
    public struct OPENADAPTERFROMLUID { public uint LuidLow; public int LuidHigh; public uint hAdapter; }

    [StructLayout(LayoutKind.Sequential)]
    public struct CLOSEADAPTER { public uint hAdapter; }

    [StructLayout(LayoutKind.Sequential)]
    public struct ESCAPE {
        public uint hAdapter;
        public uint hDevice;
        public int Type;
        public uint Flags;
        public IntPtr pPrivateDriverData;
        public uint PrivateDriverDataSize;
        public uint hContext;
    }

    [DllImport("gdi32.dll")]
    static extern int D3DKMTOpenAdapterFromLuid(ref OPENADAPTERFROMLUID o);

    [DllImport("gdi32.dll")]
    static extern int D3DKMTCloseAdapter(ref CLOSEADAPTER c);

    [DllImport("gdi32.dll")]
    static extern int D3DKMTEscape(ref ESCAPE e);

    public static DEVMODE NewDevMode() {
        DEVMODE dm = new DEVMODE();
        dm.dmSize = (ushort)Marshal.SizeOf(typeof(DEVMODE));
        dm.dmDeviceName = "";
        dm.dmFormName = "";
        return dm;
    }

    public static DISPLAY_DEVICE NewDisplayDevice() {
        DISPLAY_DEVICE dd = new DISPLAY_DEVICE();
        dd.cb = Marshal.SizeOf(typeof(DISPLAY_DEVICE));
        return dd;
    }

    // 公开级只读 Escape（0xE03 DISP_STATE / 0xE0E DISP_PORTS）：不建设备、不读硬件寄存器；不是 rk3588gpu 或失败回 null。
    public static byte[] QueryRkEscape(uint luidLow, int luidHigh, uint code, int outLen) {
        if (IntPtr.Size != 8 || outLen <= 0) return null;
        if (Marshal.SizeOf(typeof(OPENADAPTERFROMLUID)) != 12 || Marshal.SizeOf(typeof(ESCAPE)) != 32) return null;
        OPENADAPTERFROMLUID o = new OPENADAPTERFROMLUID();
        o.LuidLow = luidLow;
        o.LuidHigh = luidHigh;
        if (D3DKMTOpenAdapterFromLuid(ref o) != 0) return null;
        try {
            int total = (32 + outLen + 7) & ~7;
            byte[] buf = new byte[total];
            BitConverter.GetBytes(0x32474B52u).CopyTo(buf, 0);
            BitConverter.GetBytes(5u).CopyTo(buf, 4);
            BitConverter.GetBytes((uint)total).CopyTo(buf, 8);
            BitConverter.GetBytes(0u).CopyTo(buf, 12);
            BitConverter.GetBytes(0).CopyTo(buf, 16);
            BitConverter.GetBytes(code).CopyTo(buf, 20);
            BitConverter.GetBytes((ulong)code).CopyTo(buf, 24);
            GCHandle g = GCHandle.Alloc(buf, GCHandleType.Pinned);
            try {
                ESCAPE e = new ESCAPE();
                e.hAdapter = o.hAdapter;
                e.hDevice = 0;
                e.Type = 0;
                e.Flags = 0;
                e.pPrivateDriverData = g.AddrOfPinnedObject();
                e.PrivateDriverDataSize = (uint)total;
                if (D3DKMTEscape(ref e) != 0) return null;
            } finally { g.Free(); }
            if (BitConverter.ToUInt32(buf, 0) != 0x32474B52u ||
                BitConverter.ToUInt32(buf, 20) != code ||
                BitConverter.ToInt32(buf, 16) != 0) {
                return null;
            }
            int got = (int)BitConverter.ToUInt32(buf, 12);
            if (got <= 0 || got > total - 32) return null;
            byte[] pay = new byte[got];
            Array.Copy(buf, 32, pay, 0, got);
            return pay;
        } finally {
            CLOSEADAPTER c = new CLOSEADAPTER();
            c.hAdapter = o.hAdapter;
            D3DKMTCloseAdapter(ref c);
        }
    }
}
'@
    }
}

# 接在桌面上的适配器：镜像驱动（0x8）改了不改真实模式，没接桌面（0x1）的改了看不见，两种都跳过。
# 第一个参数必须是真 NULL：PowerShell 把 $null 转成空串再传给 string 参数，user32 收到 L"" 就回 FALSE
# （电脑上 i=0 就失败），要用 [NullString]::Value。
function Get-Displays {
    $list = @()
    $i = 0
    while ($true) {
        $dd = [DispMode]::NewDisplayDevice()
        if (-not [DispMode]::EnumDisplayDevices([NullString]::Value, $i, [ref]$dd, 0)) { break }
        $i++
        if (($dd.StateFlags -band 0x8) -ne 0) { continue }
        if (($dd.StateFlags -band 0x1) -eq 0) { continue }
        $list += [pscustomobject]@{ Name = $dd.DeviceName; Driver = $dd.DeviceString; Primary = (($dd.StateFlags -band 0x4) -ne 0) }
    }
    return , $list
}
function Resolve-Display {
    $all = Get-Displays
    if (-not $all.Count) { return $null }
    if ($Display) {
        foreach ($d in $all) { if ($d.Name -eq $Display -or $d.Name -eq "\\.\$Display") { return $d } }
        return $null
    }
    foreach ($d in $all) { if ($d.Primary) { return $d } }
    return $all[0]
}
# 缺省读 ENUM_CURRENT_SETTINGS（-1），即屏幕上的实际模式。ENUM_REGISTRY_SETTINGS（-2）是保存的模式，
# 两者可以不同：以标志 0 换的模式只在当次生效，没有保存。
function Get-Mode([string]$Name, [int]$Which = -1) {
    $dm = [DispMode]::NewDevMode()
    if (-not [DispMode]::EnumDisplaySettings($Name, $Which, [ref]$dm)) { return $null }
    [pscustomobject]@{
        W = [int]$dm.dmPelsWidth; H = [int]$dm.dmPelsHeight; Hz = [int]$dm.dmDisplayFrequency
        Orient = [int]$dm.dmDisplayOrientation; Bpp = [int]$dm.dmBitsPerPel
        X = $dm.dmPositionX; Y = $dm.dmPositionY
    }
}
function Get-Deg([int]$Orient) {
    switch ($Orient) { 0 { 0 } 1 { 90 } 2 { 180 } 3 { 270 } default { 'unknown' } }
}
function Get-ModeText([string]$Name, [int]$Which = -1) {
    $m = Get-Mode $Name $Which
    if (-not $m) { return 'unreadable' }
    '{0}x{1}@{2}Hz/orient{3}' -f $m.W, $m.H, $m.Hz, $m.Orient
}
# 保存的模式与当前模式并排打一行：两者不同时，系统重新套用显示配置会回到保存的那一个。
function Show-SavedMode([string]$Name) {
    $saved = Get-ModeText $Name -2
    $cur = Get-ModeText $Name
    $same = if ($saved -eq 'unreadable' -or $cur -eq 'unreadable') { 'unknown' } elseif ($saved -eq $cur) { 'yes' } else { 'no' }
    Say ("  saved mode of {0} (ENUM_REGISTRY_SETTINGS): {1}; current {2}; same={3}" -f $Name, $saved, $cur, $same)
}
function Show-Modes([string]$Tag) {
    Say "-- display $Tag --"
    foreach ($d in (Get-Displays)) {
        $m = Get-Mode $d.Name
        $kind = if ($d.Primary) { 'primary' } else { 'secondary' }
        if (-not $m) { Say ("  {0}: {1}, mode not readable" -f $d.Name, $d.Driver); continue }
        Say ("  {0}: {1} {2}, {3}x{4} @{5}Hz orient={6} ({7} deg) bpp={8} pos={9},{10}" -f
            $d.Name, $kind, $d.Driver, $m.W, $m.H, $m.Hz, $m.Orient, (Get-Deg $m.Orient), $m.Bpp, $m.X, $m.Y)
    }
}
# 全部模式：从 iModeNum 0 起逐个问，直到 EnumDisplaySettings 回 FALSE。
# 同一分辨率与刷新率在 16 位色、32 位色下各有一条：只留 32 位的（桌面用的是 32 位色）。
# 顺序按系统给的顺序，不重排：上板判据要拿它和驱动的模式表逐项对。
# DEVMODE 的 dmDisplayFlags 里表示隔行的是 DM_INTERLACED（wingdi.h 的 0x2）；隔行与逐行的宽高、刷新率可以相同
# （1080i60 与 1080p60），键里带 i 才分得开。
$DmInterlaced = 0x2
# 模式键：<宽>x<高>[i]@<刷新率>。刷新率是 EnumDisplaySettings 报的 dmDisplayFrequency；隔行模式报帧频，
# 不是场频（开发板实测 1080i60 列成 1920x1080i@30，而驱动按场频 60000/1000 报告同一个模式）。
function Get-ModeKey([int]$W, [int]$H, [int]$Hz, [bool]$Interlaced) {
    return ('{0}x{1}{2}@{3}' -f $W, $H, $(if ($Interlaced) { 'i' } else { '' }), $Hz)
}
function Get-Modes([string]$Name) {
    $seen = @{}
    $list = @()
    for ($i = 0; ; $i++) {
        $dm = [DispMode]::NewDevMode()
        if (-not [DispMode]::EnumDisplaySettings($Name, $i, [ref]$dm)) { break }
        if ($dm.dmBitsPerPel -ne 32) { continue }
        $key = Get-ModeKey $dm.dmPelsWidth $dm.dmPelsHeight $dm.dmDisplayFrequency (($dm.dmDisplayFlags -band $DmInterlaced) -ne 0)
        if ($seen.ContainsKey($key)) { continue }
        $seen[$key] = 1
        $list += $key
    }
    return , $list
}
# 隔行请求的 -Hz 是场频，而模式键里的刷新率是帧频（见 Get-ModeKey）。场频是偶数整数时帧频为场频的一半；
# 其余场频取最接近的整数（含 59、61 一类奇数）[推断]：开发板只见过 1080i60 这一种场频，其它场频的换算没有读数。
function Get-InterlacedFrameHz([int]$FieldHz) {
    if ($FieldHz -le 0) { return 0 }
    if (($FieldHz % 2) -eq 0) { return [int]($FieldHz / 2) }
    return [int][Math]::Round($FieldHz / 2.0, [MidpointRounding]::AwayFromZero)
}
# 预检：请求的键在不在 Get-Modes 列出的模式表里。$Hz 为 0 时不看刷新率，只要同宽高同扫描顺序有一档就算在。
# $Tag 不含刷新率，隔行的键带 i（1920x1080i）。
function Test-ModeListed([string[]]$List, [string]$Tag, [int]$Hz) {
    foreach ($m in $List) {
        if ($Hz -gt 0) {
            if ($m -eq "${Tag}@$Hz") { return $true }
        } elseif ($m.StartsWith("${Tag}@")) { return $true }
    }
    return $false
}
# ChangeDisplaySettingsEx 的返回码（wingdi.h 的 DISP_CHANGE_*）。
function Get-DispChangeText([int]$Rc) {
    switch ($Rc) {
        0 { 'DISP_CHANGE_SUCCESSFUL (0)' }
        1 { 'DISP_CHANGE_RESTART (1)' }
        -1 { 'DISP_CHANGE_FAILED (-1)' }
        -2 { 'DISP_CHANGE_BADMODE (-2)' }
        -3 { 'DISP_CHANGE_NOTUPDATED (-3)' }
        -4 { 'DISP_CHANGE_BADFLAGS (-4)' }
        -5 { 'DISP_CHANGE_BADPARAM (-5)' }
        -6 { 'DISP_CHANGE_BADDUALVIEW (-6)' }
        default { "unknown ($Rc)" }
    }
}
# 只把要改的字段放进 dmFields，其余取当前模式的值：系统按 dmFields 判断哪些字段是请求，
# 多放一个字段就是多要求一件事（例如没改分辨率却要求换模式）。
# EnumDisplaySettings 读不到当前模式时的返回值：不是 DISP_CHANGE_* 的码，调用方单独打 mode not readable。
$ModeUnreadable = -100
# 旋转请求的宽高。转 90/270 时主表面是竖的（系统按旋转后的方向建模式，1920x1080 变成 1080x1920），
# 所以目标方向与当前方向一横一竖时要把宽高对换，并把宽高一起写进 dmFields；只改方向不改尺寸等于要求
# "竖屏显示的 1920x1080"，系统回 DISP_CHANGE_BADMODE（微软 ChangeDisplaySettingsEx 的 90 度示例同样对换）。
# 目标方向与当前方向同属一横或同属一竖（0 与 180、90 与 270）时尺寸不动，dmFields 也不带宽高。
function Get-RotateRequest([int]$CurW, [int]$CurH, [int]$Orient) {
    $curPortrait = $CurH -gt $CurW
    $newPortrait = ($Orient -eq 90 -or $Orient -eq 270)
    if ($curPortrait -ne $newPortrait) { return [pscustomobject]@{ W = $CurH; H = $CurW; Swap = $true } }
    return [pscustomobject]@{ W = $CurW; H = $CurH; Swap = $false }
}
# $Flags 是 ChangeDisplaySettingsEx 的 dwflags：0 = 只在当次生效，CDS_UPDATEREGISTRY（1）= 同时保存到当前用户的配置。
function Set-Mode([string]$Name, [int]$W, [int]$H, [int]$Hz, [int]$Orient, [uint32]$Flags = 0) {
    $dm = [DispMode]::NewDevMode()
    if (-not [DispMode]::EnumDisplaySettings($Name, -1, [ref]$dm)) { return $ModeUnreadable }
    $fields = 0
    if ($W -gt 0) { $dm.dmPelsWidth = [uint32]$W; $dm.dmPelsHeight = [uint32]$H; $fields = $fields -bor 0x00080000 -bor 0x00100000 }
    if ($Hz -gt 0) { $dm.dmDisplayFrequency = [uint32]$Hz; $fields = $fields -bor 0x00400000 }
    if ($Orient -ge 0) {
        # dmDisplayOrientation 收的是序号不是角度：0/1/2/3 = DMDO_DEFAULT/90/180/270，所以角度除以 90。
        # 直接写角度会被判 BADMODE（本机 CDS_TEST 探针：orient=2 回 0，90/180/270 回 -2）。
        $dm.dmDisplayOrientation = [uint32]($Orient / 90)
        $fields = $fields -bor 0x00000080
        $req = Get-RotateRequest ([int]$dm.dmPelsWidth) ([int]$dm.dmPelsHeight) $Orient
        if ($req.Swap) {
            $dm.dmPelsWidth = [uint32]$req.W
            $dm.dmPelsHeight = [uint32]$req.H
            $fields = $fields -bor 0x00080000 -bor 0x00100000
        }
    } else {
        # 不请求旋转时这两个成员是从当前设置读来的旧值。微软文档要求此时它们为 0，dmFields 也不含这两项。
        # dmDisplayFixedOutput 是缩放方式，旧值会顺带要求改缩放，一并置 0。
        $dm.dmDisplayOrientation = 0
        $dm.dmDisplayFixedOutput = 0
    }
    $dm.dmFields = [uint32]$fields
    return [DispMode]::ChangeDisplaySettingsEx($Name, [ref]$dm, [IntPtr]::Zero, $Flags, [IntPtr]::Zero)
}

# ---- 显示配置（CCD）：读目标模式；-Native 换目标模式 ----------------------------------------------------------------
# 结构大小与偏移（SDK 的 wingdi.h）：
#   DISPLAYCONFIG_PATH_INFO 72 B：源 adapterId 0、id 8、modeInfoIdx 12；目标 adapterId 20、id 28、modeInfoIdx 32、
#     rotation 40、scaling 44、refreshRate 48/52、scanLineOrdering 56；flags 68。
#   DISPLAYCONFIG_MODE_INFO 64 B：infoType 0（1 = 源模式，2 = 目标模式）、id 4、adapterId 8。源模式 width 16、height 20。
#     目标模式 pixelRate 16（64 位）、hSyncFreq 24/28、vSyncFreq 32/36、activeSize 40/44、totalSize 48/52、
#     videoStandard 56、scanLineOrdering 60。
#   DISPLAYCONFIG_SOURCE_DEVICE_NAME 84 B：头 20 B（type 0、size 4、adapterId 8、id 16），GDI 设备名在 20，共 32 个字。
$CcdPathBytes = 72
$CcdModeBytes = 64
$QDC_ONLY_ACTIVE_PATHS = [uint32]0x2
$SDC_USE_SUPPLIED_DISPLAY_CONFIG = [uint32]0x20
$SDC_VALIDATE = [uint32]0x40
$SDC_APPLY = [uint32]0x80
$SDC_SAVE_TO_DATABASE = [uint32]0x200
$SDC_ALLOW_CHANGES = [uint32]0x400
$CDS_UPDATEREGISTRY = [uint32]0x1
$CcdScalingIdentity = [uint32]1
# DISPLAYCONFIG_SCALING（wingdi.h）的取值：-Scaling 的名字与数值的对应。aspect 是保持宽高比、居中、尽量大。
$CcdScalingValues = @{ identity = [uint32]1; centered = [uint32]2; stretched = [uint32]3; aspect = [uint32]4 }
# 标准时序：键 <宽>x<高>@<刷新率>，值 总列数、总行数、像素时钟（Hz）。出处是 CTA-861 的视频格式表与 VESA DMT
# （2560x1440@60 是 CVT 减少消隐）。驱动的目标模式表取自显示器的 EDID，常见分辨率的 EDID 时序就是这些标准值。
$StdTimings = @{
    '640x480@60'    = @(800, 525, 25175000)
    '800x600@60'    = @(1056, 628, 40000000)
    '1024x768@60'   = @(1344, 806, 65000000)
    '1280x720@50'   = @(1980, 750, 74250000)
    '1280x720@60'   = @(1650, 750, 74250000)
    '1280x1024@60'  = @(1688, 1066, 108000000)
    # 1360x768@60：VESA DMT（DMT ID 0x81）的时序，总尺寸 1792×795、像素时钟 85 500 000 Hz。开发板上报的刷新率是
    # 85500000/1424640（像素时钟除以总像素数，60.01516 Hz），所以目标模式的 vSyncFreq 用这一对比值，不是 60/1。
    '1360x768@60'   = @(1792, 795, 85500000)
    '1920x1080@24'  = @(2750, 1125, 74250000)
    '1920x1080@25'  = @(2640, 1125, 74250000)
    '1920x1080@30'  = @(2200, 1125, 74250000)
    '1920x1080@50'  = @(2640, 1125, 148500000)
    '1920x1080@60'  = @(2200, 1125, 148500000)
    '1920x1080@120' = @(2200, 1125, 297000000)
    # 隔行两档：键多一个 i，总行数是整帧的 1125，像素时钟是一场（第一场）的 74 250 000 Hz，刷新率是场频。
    '1920x1080i@50' = @(2640, 1125, 74250000)
    '1920x1080i@60' = @(2200, 1125, 74250000)
    '2560x1440@60'  = @(2720, 1481, 241500000)
    '3840x2160@24'  = @(5500, 2250, 297000000)
    '3840x2160@25'  = @(5280, 2250, 297000000)
    '3840x2160@30'  = @(4400, 2250, 297000000)
    '3840x2160@50'  = @(5280, 2250, 594000000)
    '3840x2160@60'  = @(4400, 2250, 594000000)
}

function Get-U32([byte[]]$B, [int]$Off) { return [BitConverter]::ToUInt32($B, $Off) }
function Set-U32([byte[]]$B, [int]$Off, [uint32]$V) { [Array]::Copy([BitConverter]::GetBytes($V), 0, $B, $Off, 4) }
function Set-U64([byte[]]$B, [int]$Off, [uint64]$V) { [Array]::Copy([BitConverter]::GetBytes($V), 0, $B, $Off, 8) }
# 刷新率写成最多三位小数，小数点固定用 "."（板上的区域设置不影响输出）。
function Format-CcdHz([uint32]$Num, [uint32]$Den) {
    if (-not $Den) { return 'n/a' }
    return ([double]$Num / [double]$Den).ToString('0.###', [Globalization.CultureInfo]::InvariantCulture)
}
# 路径缩放数值对应的名字，供日志写出 -Scaling 的含义；表外的数值写 unknown。
function Get-ScalingName([uint32]$Value) {
    foreach ($k in $CcdScalingValues.Keys) { if ($CcdScalingValues[$k] -eq $Value) { return $k } }
    return "unknown ($Value)"
}
# QueryDisplayConfig 与 SetDisplayConfig 的返回码（winerror.h）。
function Get-CcdRcText([int]$Rc) {
    switch ($Rc) {
        0 { 'ERROR_SUCCESS (0)' }
        5 { 'ERROR_ACCESS_DENIED (5): the process is not in the console session' }
        31 { 'ERROR_GEN_FAILURE (31)' }
        50 { 'ERROR_NOT_SUPPORTED (50): no WDDM display driver' }
        87 { 'ERROR_INVALID_PARAMETER (87): the flags or the path / mode arrays were rejected' }
        122 { 'ERROR_INSUFFICIENT_BUFFER (122): the configuration changed during the query' }
        1610 { 'ERROR_BAD_CONFIGURATION (1610): no workable solution without changing the supplied modes' }
        default { "Win32 error $Rc" }
    }
}
# 当前活动路径与它们的模式，原始字节。Rc 非 0 时两个数组是 $null。两次调用之间配置变了回 122，重取，最多 3 次。
# $Flags 缺省只取活动路径；-Desktop 与 -Query 另加 QDC_VIRTUAL_MODE_AWARE，取回带桌面图像信息的布局（见 Get-CcdVmPaths）。
function Get-CcdSnapshot([uint32]$Flags = $QDC_ONLY_ACTIVE_PATHS) {
    $rc = 0
    for ($try = 0; $try -lt 3; $try++) {
        $np = [uint32]0
        $nm = [uint32]0
        $rc = [DispMode]::GetDisplayConfigBufferSizes($Flags, [ref]$np, [ref]$nm)
        if ($rc -ne 0) { break }
        $pb = New-Object byte[] ([Math]::Max(1, [int]$np) * $CcdPathBytes)
        $mb = New-Object byte[] ([Math]::Max(1, [int]$nm) * $CcdModeBytes)
        $rc = [DispMode]::QueryDisplayConfig($Flags, [ref]$np, $pb, [ref]$nm, $mb, [IntPtr]::Zero)
        if ($rc -eq 122) { continue }
        if ($rc -ne 0) { break }
        return [pscustomobject]@{ Rc = 0; NumPaths = [int]$np; NumModes = [int]$nm; Paths = $pb; Modes = $mb }
    }
    return [pscustomobject]@{ Rc = $rc; NumPaths = 0; NumModes = 0; Paths = $null; Modes = $null }
}
# 路径的源对应的 GDI 设备名（\\.\DISPLAYn），与 EnumDisplayDevices 给的名字是同一个。读不到时返回带返回码的占位串。
function Get-CcdSourceName([byte[]]$Paths, [int]$PathOff) {
    $req = New-Object byte[] 84
    Set-U32 $req 0 1
    Set-U32 $req 4 84
    [Array]::Copy($Paths, $PathOff, $req, 8, 8)
    Set-U32 $req 16 (Get-U32 $Paths ($PathOff + 8))
    $rc = [DispMode]::DisplayConfigGetDeviceInfo($req)
    if ($rc -ne 0) { return "(source name rc=$rc)" }
    return [Text.Encoding]::Unicode.GetString($req, 20, 64).Split([char]0)[0]
}
# 把快照里的每条活动路径读成一个对象。模式下标越界或类型不对时 SrcOk / TgtOk 为假，对应字段是 0。
function Get-CcdPaths([object]$Snap) {
    $list = @()
    for ($i = 0; $i -lt $Snap.NumPaths; $i++) {
        $o = $i * $CcdPathBytes
        $p = [pscustomobject]@{
            Index = $i; Off = $o; Gdi = (Get-CcdSourceName $Snap.Paths $o)
            Key = ([BitConverter]::ToString($Snap.Paths, $o + 20, 8) + '/' + (Get-U32 $Snap.Paths ($o + 8)) + '/' + (Get-U32 $Snap.Paths ($o + 28)))
            LuidLow = (Get-U32 $Snap.Paths ($o + 20)); LuidHigh = (Get-I32 $Snap.Paths ($o + 24))
            SourceId = (Get-U32 $Snap.Paths ($o + 8)); TargetId = (Get-U32 $Snap.Paths ($o + 28))
            SrcIdx = (Get-U32 $Snap.Paths ($o + 12)); TgtIdx = (Get-U32 $Snap.Paths ($o + 32))
            Rotation = (Get-U32 $Snap.Paths ($o + 40)); Scaling = (Get-U32 $Snap.Paths ($o + 44))
            SrcOk = $false; SW = 0; SH = 0
            TgtOk = $false; TW = 0; TH = 0; TotalW = 0; TotalH = 0; VNum = 0; VDen = 0; HNum = 0; HDen = 0
            PixelRate = [uint64]0; VideoStd = 0; ScanLine = 0
        }
        if ($p.SrcIdx -lt $Snap.NumModes -and (Get-U32 $Snap.Modes ([int]$p.SrcIdx * $CcdModeBytes)) -eq 1) {
            $m = [int]$p.SrcIdx * $CcdModeBytes
            $p.SrcOk = $true; $p.SW = Get-U32 $Snap.Modes ($m + 16); $p.SH = Get-U32 $Snap.Modes ($m + 20)
        }
        if ($p.TgtIdx -lt $Snap.NumModes -and (Get-U32 $Snap.Modes ([int]$p.TgtIdx * $CcdModeBytes)) -eq 2) {
            $m = [int]$p.TgtIdx * $CcdModeBytes
            $p.TgtOk = $true
            $p.PixelRate = [BitConverter]::ToUInt64($Snap.Modes, $m + 16)
            $p.HNum = Get-U32 $Snap.Modes ($m + 24); $p.HDen = Get-U32 $Snap.Modes ($m + 28)
            $p.VNum = Get-U32 $Snap.Modes ($m + 32); $p.VDen = Get-U32 $Snap.Modes ($m + 36)
            $p.TW = Get-U32 $Snap.Modes ($m + 40); $p.TH = Get-U32 $Snap.Modes ($m + 44)
            $p.TotalW = Get-U32 $Snap.Modes ($m + 48); $p.TotalH = Get-U32 $Snap.Modes ($m + 52)
            $p.VideoStd = Get-U32 $Snap.Modes ($m + 56); $p.ScanLine = Get-U32 $Snap.Modes ($m + 60)
        }
        $list += $p
    }
    # 返回数组本身，不写成 , $list：调用方用管道按 GDI 名筛选（Where-Object），包成单个对象时
    # Where-Object 收到的是整份列表、成员枚举让条件成立，后面按路径取字段就拿到数组并抛异常。
    return $list
}
function Format-CcdTarget([object]$P) {
    if (-not $P.TgtOk) { return 'unreadable' }
    return ('{0}x{1}@{2}' -f $P.TW, $P.TH, (Format-CcdHz $P.VNum $P.VDen))
}
# 一条路径的全部时序字段：-Native 失败时靠这一行看系统现在用的时序与脚本交的差在哪个字段。
function Format-CcdPath([object]$P) {
    $src = if ($P.SrcOk) { '{0}x{1}' -f $P.SW, $P.SH } else { 'n/a (source mode index {0})' -f $P.SrcIdx }
    $tgt = if ($P.TgtOk) {
        '{0}x{1} total={2}x{3} vsync={4}/{5} hsync={6}/{7} pixelRate={8} videoStandard=0x{9:X} scanline={10}' -f
            $P.TW, $P.TH, $P.TotalW, $P.TotalH, $P.VNum, $P.VDen, $P.HNum, $P.HDen, $P.PixelRate, $P.VideoStd, $P.ScanLine
    } else { 'n/a (target mode index {0})' -f $P.TgtIdx }
    return ('path[{0}] gdi={1} source={2} target={3} sourceMode={4} targetMode={5} scaling={6} rotation={7}' -f
        $P.Index, $P.Gdi, $P.SourceId, $P.TargetId, $src, $tgt, $P.Scaling, $P.Rotation)
}
# RESULT 行的 target= 取值：所选显示器的目标模式，复制模式（一个源接多个目标）时逗号隔开。只读。
# 读不到不算失败：这个字段只是报告，模式是否改对按读回的目标模式与 RESULT 行判。
# 读法抛出异常时写出异常的类型与消息：只写 unreadable(exception) 时查不出是哪一步、为什么。
function Get-TargetText([string]$Name) {
    try {
        return (Format-TargetText (Get-CcdSnapshot) $Name)
    } catch {
        return (Format-Unreadable $_)
    }
}
# 从一份快照读目标模式文本。$Snap 的两个数组按 DISPLAYCONFIG 的原始字节布局；单测用它喂开发板实测的结构。
function Format-TargetText([object]$Snap, [string]$Name) {
    if ($Snap.Rc -ne 0) { return "unreadable(rc=$($Snap.Rc))" }
    $all = @(Get-CcdPaths $Snap)
    $mine = @($all | Where-Object { $_.Gdi -eq $Name })
    if (-not $mine.Count) { return 'none' }
    return (($mine | ForEach-Object { Format-CcdTarget $_ }) -join ',')
}
# 异常的类别与消息写成一行：RESULT 行的这个字段不能带换行。
function Format-Unreadable([object]$ErrorRecord) {
    $e = $ErrorRecord.Exception
    return ('unreadable({0}: {1})' -f $e.GetType().Name, (($e.Message -replace '\s+', ' ').Trim()))
}
# 请求的桌面宽高对应的目标有效区：路径旋转 90/270（rotation 2/4）时桌面是竖的，送给显示器的时序仍是横的，对换。
function Get-NativeTargetSize([object]$P, [int]$W, [int]$H) {
    if ($P.Rotation -eq 2 -or $P.Rotation -eq 4) { return [pscustomobject]@{ W = $H; H = $W } }
    return [pscustomobject]@{ W = $W; H = $H }
}
# 目标模式的扫描顺序（DISPLAYCONFIG_SCANLINE_ORDERING）：1 逐行，2 隔行上场优先，3 隔行下场优先。
$CcdScanLineProgressive = [uint32]1
$CcdScanLineIlaceUpper = [uint32]2
$CcdScanLineIlaceLower = [uint32]3
# 一条路径是不是已经是请求的样子：源模式宽高相等，目标有效区相等，刷新率相差不超过 1 Hz（59.94 与 60 是同一档）；
# 目标模式的扫描顺序也参与判定：$Ilace 非 0 时必须是 2（隔行上场优先），否则 1080p60 也算"已经是 1080i60"；
# 逐行请求时是 2 或 3（隔行）的算不符，否则 1080i60 也算"已经是 1080p60"。
# 返回不符之处的描述（空 = 相符）。
function Get-NativeDiff([object]$P, [int]$W, [int]$H, [int]$Hz, [bool]$Ilace = $false) {
    $bad = @()
    $t = Get-NativeTargetSize $P $W $H
    if (-not $P.SrcOk) { $bad += 'no source mode in the query (source mode index {0})' -f $P.SrcIdx }
    elseif ($P.SW -ne $W -or $P.SH -ne $H) { $bad += 'source mode is {0}x{1}, wanted {2}x{3}' -f $P.SW, $P.SH, $W, $H }
    if (-not $P.TgtOk) { $bad += 'no target mode in the query (target mode index {0})' -f $P.TgtIdx }
    else {
        if ($P.TW -ne $t.W -or $P.TH -ne $t.H) { $bad += 'target mode is {0}x{1}, wanted {2}x{3}' -f $P.TW, $P.TH, $t.W, $t.H }
        if (-not $P.VDen -or [Math]::Abs(([double]$P.VNum / [double]$P.VDen) - $Hz) -gt 1.0) {
            $bad += 'target refresh is {0} Hz (vsync {1}/{2}), wanted {3} Hz' -f (Format-CcdHz $P.VNum $P.VDen), $P.VNum, $P.VDen, $Hz
        }
        if ($Ilace) {
            if ($P.ScanLine -ne $CcdScanLineIlaceUpper) {
                $bad += 'target scanline ordering is {0}, wanted {1} (interlaced upper field first)' -f $P.ScanLine, $CcdScanLineIlaceUpper
            }
        } elseif ($P.ScanLine -eq $CcdScanLineIlaceUpper -or $P.ScanLine -eq $CcdScanLineIlaceLower) {
            $bad += 'target scanline ordering is {0} (interlaced), wanted {1} (progressive)' -f $P.ScanLine, $CcdScanLineProgressive
        }
    }
    return , $bad
}
# 路径缩放：系统回填的可以是同一幅画面的另一种写法，两种都算做到了请求的那一档。
# 宽高相等时四种缩放给的是同一块没有黑边的画面（Identity、Centered、Stretched、Aspect 逐像素相同）；源与目标的
# 宽高比相同（3840x2160 -> 1920x1080 这类同比例缩放）时 Stretched 与 Aspect 逐像素相同，系统会把 Aspect 回填成
# Stretched（开发板实测 30.26.1214.1709 的 resolutions 的 scale 一步：请求 aspect，驱动提交 scaling 3 (stretched)）。
# 比例不同时两种写法画面不同（Aspect 居中留边、Stretched 拉伸变形），必须是用请求的那一档，例如 1280x720 -> 1360x768。
function Test-CcdScalingSame([int]$SW, [int]$SH, [int]$TW, [int]$TH, [uint32]$Want, [uint32]$Got) {
    if ($Want -eq $Got) { return $true }
    if ($SW -eq $TW -and $SH -eq $TH) { return $true }
    $stretched = $CcdScalingValues['stretched']
    $aspect = $CcdScalingValues['aspect']
    if (($Want -eq $stretched -and $Got -eq $aspect) -or ($Want -eq $aspect -and $Got -eq $stretched)) {
        return ([long]$SW * [long]$TH -eq [long]$SH * [long]$TW)
    }
    return $false
}
# 显式目标模式的读回判定：源模式宽高、目标有效区、刷新率（相差不超过 1 Hz）、扫描顺序逐行与路径缩放逐项核对。
# 目标有效区就是 -Target 给出的宽高：旋转只影响桌面，不改变送给显示器的信号尺寸（与 -Native 的对换不同，
# 那里请求的是桌面尺寸）。返回不符之处的描述（空 = 相符）。
function Get-ExplicitDiff([object]$P, [int]$SW, [int]$SH, [int]$TW, [int]$TH, [int]$Hz, [uint32]$Scaling) {
    $bad = @()
    if (-not $P.SrcOk) { $bad += 'no source mode in the query (source mode index {0})' -f $P.SrcIdx }
    elseif ($P.SW -ne $SW -or $P.SH -ne $SH) { $bad += 'source mode is {0}x{1}, wanted {2}x{3}' -f $P.SW, $P.SH, $SW, $SH }
    if (-not $P.TgtOk) { $bad += 'no target mode in the query (target mode index {0})' -f $P.TgtIdx }
    else {
        if ($P.TW -ne $TW -or $P.TH -ne $TH) { $bad += 'target mode is {0}x{1}, wanted {2}x{3}' -f $P.TW, $P.TH, $TW, $TH }
        if (-not $P.VDen -or [Math]::Abs(([double]$P.VNum / [double]$P.VDen) - $Hz) -gt 1.0) {
            $bad += 'target refresh is {0} Hz (vsync {1}/{2}), wanted {3} Hz' -f (Format-CcdHz $P.VNum $P.VDen), $P.VNum, $P.VDen, $Hz
        }
        if ($P.ScanLine -ne $CcdScanLineProgressive) {
            $bad += 'target scanline ordering is {0}, wanted {1} (progressive)' -f $P.ScanLine, $CcdScanLineProgressive
        }
    }
    if (-not (Test-CcdScalingSame $SW $SH $TW $TH $Scaling $P.Scaling)) { $bad += 'path scaling is {0}, wanted {1}' -f $P.Scaling, $Scaling }
    return , $bad
}
# 要交的时序：标准表里有就用表值；没有就按当前目标模式的消隐比例估算（这种时序只有带 SDC_ALLOW_CHANGES 才可能过）。
# 行频 = 像素时钟 / 总列数，四舍五入；刷新率与行频的分母都填 1。这是 GPU 内核驱动报目标模式的写法。
# $Ilace：隔行的目标模式，标准表的键多一个 i（1920x1080i@60），估算的像素时钟按每帧两场减半（总行数是整帧的）。
function Get-NativeTiming([object]$P, [int]$TW, [int]$TH, [int]$Hz, [bool]$Ilace = $false) {
    $key = "${TW}x${TH}" + $(if ($Ilace) { 'i' } else { '' }) + "@$Hz"
    $std = $StdTimings[$key]
    if ($std) {
        $ht = [uint32]$std[0]; $vt = [uint32]$std[1]; $clock = [uint64]$std[2]; $from = 'CTA-861 / VESA DMT table'
    } else {
        $ht = if ($P.TW -and $P.TotalW -gt $P.TW) { [uint32][Math]::Round([double]$TW * $P.TotalW / $P.TW) } else { [uint32]($TW + 160) }
        $vt = if ($P.TH -and $P.TotalH -gt $P.TH) { [uint32][Math]::Round([double]$TH * $P.TotalH / $P.TH) } else { [uint32]($TH + 45) }
        $clock = [uint64]$ht * [uint64]$vt * [uint64]$Hz
        if ($Ilace) { $clock = [uint64]($clock / 2) }      # 隔行每帧两场：一场的像素时钟是整帧的一半
        $from = 'estimated from the blanking ratio of the current target mode: not in the standard timing table'
    }
    return [pscustomobject]@{
        TotalW = $ht; TotalH = $vt; PixelRate = $clock; From = $from
        FromTable = [bool]$std
        HSync = [uint32][Math]::Floor(([double]$clock + [double]$ht / 2) / [double]$ht)
    }
}
# 显式目标模式的时序与刷新率：时序取 Get-NativeTiming 的表值或估算；刷新率按驱动报告目标模式的口径写成
# 像素时钟 / (总列数 × 总行数)（开发板上报 1360×768 的 85500000/1424640，见 $StdTimings 的 1360x768@60）。
# 两个分量都是 UINT32：放不下时先约分；约分后还放不下时退回请求的整数刷新率（<刷新率>/1）。
function Get-ExplicitTiming([object]$P, [int]$TW, [int]$TH, [int]$Hz) {
    $t = Get-NativeTiming $P $TW $TH $Hz $false
    [uint64]$num = $t.PixelRate
    [uint64]$den = [uint64]$t.TotalW * [uint64]$t.TotalH
    if ($num -gt [uint32]::MaxValue -or $den -gt [uint32]::MaxValue) {
        [uint64]$a = $num
        [uint64]$b = $den
        while ($b -ne 0) { $r = $a % $b; $a = $b; $b = $r }
        if ($a -gt 1) { $num = [uint64]($num / $a); $den = [uint64]($den / $a) }
    }
    if ($num -gt [uint32]::MaxValue -or $den -gt [uint32]::MaxValue) { $num = [uint64]$Hz; $den = [uint64]1 }
    return [pscustomobject]@{
        TotalW = $t.TotalW; TotalH = $t.TotalH; PixelRate = $t.PixelRate; HSync = $t.HSync
        From = $t.From; FromTable = $t.FromTable
        VNum = [uint32]$num; VDen = [uint32]$den
    }
}
# 把要交的目标模式写进模式数组的一段（偏移见 $CcdPathBytes 处）：像素时钟、行频、刷新率、有效区、总尺寸、扫描顺序。
# 刷新率的分母：-Native 写 1（场频/1）；显式目标模式写总像素数，见 Get-ExplicitTiming。
function Set-CcdTargetMode([byte[]]$Modes, [int]$Off, [int]$TW, [int]$TH, [object]$Timing, [uint32]$VNum, [uint32]$VDen, [uint32]$ScanLine) {
    Set-U64 $Modes ($Off + 16) ([uint64]$Timing.PixelRate)
    Set-U32 $Modes ($Off + 24) $Timing.HSync
    Set-U32 $Modes ($Off + 28) 1
    Set-U32 $Modes ($Off + 32) $VNum
    Set-U32 $Modes ($Off + 36) $VDen
    Set-U32 $Modes ($Off + 40) $TW
    Set-U32 $Modes ($Off + 44) $TH
    Set-U32 $Modes ($Off + 48) $Timing.TotalW
    Set-U32 $Modes ($Off + 52) $Timing.TotalH
    Set-U32 $Modes ($Off + 60) $ScanLine
}
# ---- 驱动状态读回与稳定判据（0xE03 DISP_STATE + 0xE0E DISP_PORTS） ------------------------------------------------
# 驱动的内部提交序号（Src[].CommitSeq 与 Ready[].Seq）目前未直接导出；现行公开级 Escape 0xE0E（DISP_PORTS）在
# 每次 CommitVidPn 完成时由 RkgDispPortReadyNote 更新每口的结论时刻（query_ms - AgeMs）与就绪/连接/扫描/EDID 标志，
# 0xE03（DISP_STATE）给出 ConnectedMask、ConnectedSeq（每次 HPD 变化 +1）、FlipCount 与目标 2 的 DP 块。
# 轮询间隔 100 ms；驱动提交结论推进、HPD 连接稳定（ConnectedSeq 不变）且 EDID 已读、CCD 读回连续 500 ms 相符即完成，
# 不再固定等待 6000 ms；6000 ms 仅作为失败上限。驱动接口不可用或虚拟显示器时降级为 CCD 连续 1500 ms 确认。
$SettlePollMs = 100
$SettleStableMs = 500
$SettleFallbackMs = 1500
$SettleMaxMs = 6000

function Get-TargetDriverPort([uint32]$TargetId) {
    return [int]($TargetId -band 0xFFFFFF)
}

function ConvertFrom-DriverDispState([byte[]]$StateBytes, [byte[]]$PortsBytes) {
    $hasState = ($null -ne $StateBytes -and $StateBytes.Length -ge 200)
    $hasPorts = ($null -ne $PortsBytes -and $PortsBytes.Length -ge 304)
    $portMask = [uint32]0
    $connMask = [uint32]0
    $connSeq = [uint32]0
    $vsync = [uint64]0
    $flip = [uint64]0
    $dp = $null
    if ($hasState) {
        $portMask = Get-U32 $StateBytes 12
        $connMask = Get-U32 $StateBytes 16
        $connSeq = Get-U32 $StateBytes 20
        $vsync = [BitConverter]::ToUInt64($StateBytes, 104)
        $flip = [BitConverter]::ToUInt64($StateBytes, 120)
        if ($StateBytes.Length -ge 1276) {
            $dpBase = 1120
            $dpSz = Get-U32 $StateBytes $dpBase
            $dpValid = Get-U32 $StateBytes ($dpBase + 8)
            if ($dpSz -eq 156 -and $dpValid -eq 1) {
                $dp = [pscustomobject]@{
                    Valid     = $true
                    HpdHigh   = (Get-U32 $StateBytes ($dpBase + 44))
                    HpdSeq    = (Get-U32 $StateBytes ($dpBase + 48))
                    StreamOn  = ((Get-U32 $StateBytes ($dpBase + 88)) -ne 0)
                    EdidLen   = (Get-U32 $StateBytes ($dpBase + 92))
                    Connected = ((Get-U32 $StateBytes ($dpBase + 96)) -ne 0)
                    ModeW     = (Get-U32 $StateBytes ($dpBase + 100))
                    ModeH     = (Get-U32 $StateBytes ($dpBase + 104))
                }
            }
        }
    }
    $queryMs = [uint32]0
    $ports = @{}
    if ($hasPorts) {
        $queryMs = Get-U32 $PortsBytes 8
        $pCount = [Math]::Min(2, [int](Get-U32 $PortsBytes 12))
        for ($i = 0; $i -lt $pCount; $i++) {
            $o = 16 + $i * 128
            $flags = Get-U32 $PortsBytes ($o + 4)
            $age = Get-U32 $PortsBytes ($o + 12)
            $evMs = if ($age -eq [uint32]::MaxValue) { [long]-1 } else { [long]$queryMs - [long]$age }
            $ports[$i] = [pscustomobject]@{
                Port        = [int](Get-U32 $PortsBytes $o)
                Flags       = $flags
                Valid       = (($flags -band 1u) -ne 0)
                Ready       = (($flags -band 2u) -ne 0)
                ScanOk      = (($flags -band 4u) -ne 0)
                Connected   = (($flags -band 8u) -ne 0)
                HasEdid     = (($flags -band 16u) -ne 0)
                ElapsedMs   = (Get-U32 $PortsBytes ($o + 8))
                AgeMs       = $age
                EventMs     = $evMs
                CommittedW  = (Get-U32 $PortsBytes ($o + 28))
                CommittedH  = (Get-U32 $PortsBytes ($o + 32))
                CommittedHz = (Get-U32 $PortsBytes ($o + 36))
                Step        = (Get-U32 $PortsBytes ($o + 40))
            }
        }
    }
    return [pscustomobject]@{
        Available     = ($hasState -or $hasPorts)
        HasState      = $hasState
        HasPorts      = $hasPorts
        PortMask      = $portMask
        ConnectedMask = $connMask
        ConnectedSeq  = $connSeq
        VsyncCount    = $vsync
        FlipCount     = $flip
        QueryMs       = $queryMs
        Ports         = $ports
        Dp            = $dp
    }
}

function Get-DriverDispState([uint32]$LuidLow, [int]$LuidHigh) {
    try {
        $s = [DispMode]::QueryRkEscape($LuidLow, $LuidHigh, 0xE03u, 1276)
        $p = [DispMode]::QueryRkEscape($LuidLow, $LuidHigh, 0xE0Eu, 304)
        return (ConvertFrom-DriverDispState $s $p)
    } catch {
        return (ConvertFrom-DriverDispState $null $null)
    }
}

function Test-DriverTargetsReady([object]$Before, [object]$Now, [int[]]$Ports, [bool]$RequireCommit, [bool]$AllowNoEdid = $false) {
    if ($null -eq $Now -or (-not $Now.Available) -or $Ports.Count -eq 0) {
        return [pscustomobject]@{ Usable = $false; Ready = $false; CommitAdvanced = $false; HpdOk = $false; EdidOk = $false; ScanReady = $false; SeqKey = ''; Detail = 'driver display escape unavailable' }
    }
    $allHpd = $true
    $allEdid = $true
    $allScan = $true
    $allAdv = $true
    $seqParts = @()
    $reasons = @()
    if ($Now.HasState) { $seqParts += "cseq=$($Now.ConnectedSeq):cm=$($Now.ConnectedMask)" }
    foreach ($p in $Ports) {
        if ($p -eq 0 -or $p -eq 1) {
            if (-not $Now.HasPorts -or -not $Now.Ports.ContainsKey($p)) {
                return [pscustomobject]@{ Usable = $false; Ready = $false; CommitAdvanced = $false; HpdOk = $false; EdidOk = $false; ScanReady = $false; SeqKey = ''; Detail = "port $p absent from DISP_PORTS" }
            }
            $np = $Now.Ports[$p]
            $bp = if ($Before -and $Before.HasPorts -and $Before.Ports.ContainsKey($p)) { $Before.Ports[$p] } else { $null }
            $connNow = $np.Connected
            if ($Now.HasState -and (($Now.ConnectedMask -band ([uint32]1 -shl $p)) -eq 0)) { $connNow = $false }
            if (-not $connNow) { $allHpd = $false; $reasons += "port $p HPD disconnected" }
            $hadEdidBefore = ($null -ne $bp -and $bp.HasEdid)
            if (-not $np.HasEdid) {
                if ($hadEdidBefore -or (-not $AllowNoEdid)) { $allEdid = $false; $reasons += "port $p EDID not read" }
            }
            if (-not ($np.Valid -and $np.Ready -and $np.ScanOk)) {
                $allScan = $false
                $reasons += ("port {0} not ready (valid={1} ready={2} scan={3} step={4})" -f $p, [int]$np.Valid, [int]$np.Ready, [int]$np.ScanOk, $np.Step)
            }
            $adv = $false
            if (-not $RequireCommit) { $adv = $true }
            elseif ($null -eq $bp -or (-not $bp.Valid)) { $adv = $np.Valid }
            elseif ($np.EventMs -ge ($bp.EventMs + 2)) { $adv = $true }
            if (-not $adv) { $allAdv = $false; $reasons += "port $p waiting for driver commit advance" }
            $seqParts += ("p{0}:r={1}:e={2}" -f $p, [int]$np.Ready, [int]$np.HasEdid)
        } elseif ($p -eq 2) {
            if (-not $Now.HasState -or $null -eq $Now.Dp -or (-not $Now.Dp.Valid)) {
                return [pscustomobject]@{ Usable = $false; Ready = $false; CommitAdvanced = $false; HpdOk = $false; EdidOk = $false; ScanReady = $false; SeqKey = ''; Detail = 'DP status block unavailable' }
            }
            $dp = $Now.Dp
            $bdp = if ($Before -and $Before.HasState) { $Before.Dp } else { $null }
            $connNow = $dp.Connected -and (($Now.ConnectedMask -band 4u) -ne 0) -and ($dp.HpdHigh -eq 1 -or $dp.HpdHigh -eq [uint32]::MaxValue)
            if (-not $connNow) { $allHpd = $false; $reasons += 'target 2 DP HPD disconnected' }
            $hadEdidBefore = ($null -ne $bdp -and $bdp.EdidLen -gt 0)
            if ($dp.EdidLen -le 0) {
                if ($hadEdidBefore -or (-not $AllowNoEdid)) { $allEdid = $false; $reasons += 'target 2 DP EDID not read' }
            }
            if (-not $dp.StreamOn) { $allScan = $false; $reasons += 'target 2 DP stream off' }
            $adv = (-not $RequireCommit) -or ($null -eq $bdp) -or ($dp.ModeW -ne $bdp.ModeW) -or ($dp.ModeH -ne $bdp.ModeH) -or ($Before -and $Before.HasState -and $Now.FlipCount -gt $Before.FlipCount)
            if (-not $adv) { $allAdv = $false; $reasons += 'target 2 waiting for DP commit advance' }
            $seqParts += ("dp:hseq={0}:on={1}" -f $dp.HpdSeq, [int]$dp.StreamOn)
        } else {
            return [pscustomobject]@{ Usable = $false; Ready = $false; CommitAdvanced = $false; HpdOk = $false; EdidOk = $false; ScanReady = $false; SeqKey = ''; Detail = "target $p is not a hardware port" }
        }
    }
    return [pscustomobject]@{
        Usable         = $true
        Ready          = ($allHpd -and $allEdid -and $allScan -and $allAdv)
        CommitAdvanced = $allAdv
        HpdOk          = $allHpd
        EdidOk         = $allEdid
        ScanReady      = $allScan
        SeqKey         = ($seqParts -join ';')
        Detail         = ($reasons -join '; ')
    }
}

function New-ModeSettleState {
    return [pscustomobject]@{
        EverCcdOk       = $false
        StableSinceMs   = -1
        NoCommitSinceMs = -1
        LastSeqKey      = ''
    }
}

function Step-ModeSettleState([object]$State, [int]$ElapsedMs, [bool]$CcdOk, [object]$DrvVerdict, [int]$StableMs, [int]$FallbackStableMs, [int]$MaxWaitMs) {
    if (-not $CcdOk) {
        $State.StableSinceMs = -1
        $State.NoCommitSinceMs = -1
        if ($ElapsedMs -ge $MaxWaitMs) {
            return [pscustomobject]@{ Done = $true; Ok = $false; Mode = 'timeout'; StableElapsedMs = 0; Reason = 'ccd-mismatch' }
        }
        return [pscustomobject]@{ Done = $false; Ok = $false; Mode = 'polling'; StableElapsedMs = 0; Reason = 'ccd-mismatch' }
    }
    $State.EverCcdOk = $true
    if ($null -ne $DrvVerdict -and $DrvVerdict.Usable) {
        if ($DrvVerdict.Ready) {
            if ($State.StableSinceMs -lt 0 -or $State.LastSeqKey -ne $DrvVerdict.SeqKey) {
                $State.StableSinceMs = $ElapsedMs
                $State.LastSeqKey = $DrvVerdict.SeqKey
            }
            $State.NoCommitSinceMs = -1
            $held = $ElapsedMs - $State.StableSinceMs
            if ($held -ge $StableMs) {
                return [pscustomobject]@{ Done = $true; Ok = $true; Mode = 'driver'; StableElapsedMs = $held; Reason = '' }
            }
        } elseif ($DrvVerdict.HpdOk -and $DrvVerdict.EdidOk -and $DrvVerdict.ScanReady -and (-not $DrvVerdict.CommitAdvanced)) {
            $State.StableSinceMs = -1
            if ($State.NoCommitSinceMs -lt 0 -or $State.LastSeqKey -ne $DrvVerdict.SeqKey) {
                $State.NoCommitSinceMs = $ElapsedMs
                $State.LastSeqKey = $DrvVerdict.SeqKey
            }
            $held = $ElapsedMs - $State.NoCommitSinceMs
            if ($held -ge $FallbackStableMs) {
                return [pscustomobject]@{ Done = $true; Ok = $true; Mode = 'driver-no-recommit'; StableElapsedMs = $held; Reason = '' }
            }
        } else {
            $State.StableSinceMs = -1
            $State.NoCommitSinceMs = -1
        }
        if ($ElapsedMs -ge $MaxWaitMs) {
            return [pscustomobject]@{ Done = $true; Ok = $false; Mode = 'timeout'; StableElapsedMs = 0; Reason = "driver not settled: $($DrvVerdict.Detail)" }
        }
        return [pscustomobject]@{ Done = $false; Ok = $false; Mode = 'polling'; StableElapsedMs = 0; Reason = $DrvVerdict.Detail }
    }
    if ($State.StableSinceMs -lt 0) { $State.StableSinceMs = $ElapsedMs }
    $heldFb = $ElapsedMs - $State.StableSinceMs
    if ($heldFb -ge $FallbackStableMs) {
        return [pscustomobject]@{ Done = $true; Ok = $true; Mode = 'ccd-fallback'; StableElapsedMs = $heldFb; Reason = '' }
    }
    if ($ElapsedMs -ge $MaxWaitMs) {
        return [pscustomobject]@{ Done = $true; Ok = $false; Mode = 'timeout'; StableElapsedMs = 0; Reason = 'ccd-fallback-timeout' }
    }
    return [pscustomobject]@{ Done = $false; Ok = $false; Mode = 'polling'; StableElapsedMs = 0; Reason = 'ccd-fallback-wait' }
}

function Get-MineDriverBaseline([object[]]$Mine) {
    if (-not $Mine -or $Mine.Count -eq 0) { return $null }
    $lo = [uint32]$Mine[0].LuidLow
    $hi = [int]$Mine[0].LuidHigh
    foreach ($p in $Mine) {
        if ([uint32]$p.LuidLow -ne $lo -or [int]$p.LuidHigh -ne $hi) { return $null }
    }
    $st = Get-DriverDispState $lo $hi
    if (-not $st.Available) { return $null }
    return [pscustomobject]@{ LuidLow = $lo; LuidHigh = $hi; State = $st }
}

function Wait-CcdModeSettled([string]$Label, [object[]]$Mine, [uint32]$QueryFlags, [scriptblock]$CheckFn, [object]$DrvBase, [bool]$RequireCommit, [Diagnostics.Stopwatch]$Watch, [string]$OkSummary) {
    $ports = @($Mine | ForEach-Object { Get-TargetDriverPort $_.TargetId } | Select-Object -Unique)
    $state = New-ModeSettleState
    $lastNow = @()
    $lastBad = @()
    $lastDrv = $null
    $lastStep = $null
    $lastElapsed = 0
    $degradedNoted = $false

    while ($true) {
        $elapsed = [int]$Watch.ElapsedMilliseconds
        $lastElapsed = $elapsed
        $after = Get-CcdSnapshot $QueryFlags
        if ($after.Rc -ne 0) {
            if ($elapsed -ge $SettleMaxMs) {
                Say ("ERROR: {0}: read-back {1} ms after APPLY: QueryDisplayConfig failed: {2}" -f $Label, $elapsed, (Get-CcdRcText $after.Rc))
                return $false
            }
            Start-Sleep -Milliseconds $SettlePollMs
            continue
        }
        $eval = & $CheckFn $after
        $lastNow = @($eval.Now)
        $lastBad = @($eval.Bad)
        $ccdOk = ($lastBad.Count -eq 0)

        $drvVerdict = $null
        if ($null -ne $DrvBase) {
            $lastDrv = Get-DriverDispState $DrvBase.LuidLow $DrvBase.LuidHigh
            $drvVerdict = Test-DriverTargetsReady $DrvBase.State $lastDrv $ports $RequireCommit ($elapsed -ge $SettleFallbackMs)
        }
        if (-not $degradedNoted -and ($null -eq $drvVerdict -or (-not $drvVerdict.Usable))) {
            $degradedNoted = $true
            $why = if ($null -eq $DrvBase) { 'adapter is not rk3588gpu or DISP_STATE/DISP_PORTS unavailable' } else { $drvVerdict.Detail }
            Say ("  NOTE: {0}: driver commit/HPD state unavailable ({1}); falling back to CCD polling ({2} ms stable window)" -f $Label, $why, $SettleFallbackMs)
        }

        $lastStep = Step-ModeSettleState $state $elapsed $ccdOk $drvVerdict $SettleStableMs $SettleFallbackMs $SettleMaxMs
        if ($lastStep.Done) { break }
        $rem = $SettleMaxMs - [int]$Watch.ElapsedMilliseconds
        $sleepMs = [Math]::Min($SettlePollMs, [Math]::Max(10, $rem))
        Start-Sleep -Milliseconds $sleepMs
    }

    foreach ($p in $lastNow) {
        $line = if ($QueryFlags -band $QDC_VIRTUAL_MODE_AWARE) { Format-CcdVmPath $p } else { Format-CcdPath $p }
        Say ("  {0} after ({1} ms): {2}" -f $Label, $lastElapsed, $line)
    }

    if ($lastStep.Ok) {
        if ($lastStep.Mode -eq 'driver' -or $lastStep.Mode -eq 'driver-no-recommit') {
            $seqInfo = if ($lastDrv -and $lastDrv.HasState) { "HPD stable seq=$($lastDrv.ConnectedSeq)" } else { 'HPD connected' }
            $commitInfo = if ($lastStep.Mode -eq 'driver') { 'driver commit advanced' } else { 'driver ready without recommit' }
            Say ("  {0}: {1} (settled in {2} ms; {3}, {4}, EDID read, CCD matched {5} ms)" -f
                $Label, $OkSummary, $lastElapsed, $commitInfo, $seqInfo, $lastStep.StableElapsedMs)
        } else {
            Say ("  {0}: {1} (settled in {2} ms; CCD read-back matched {3} ms, driver state fallback)" -f
                $Label, $OkSummary, $lastElapsed, $lastStep.StableElapsedMs)
        }
        return $true
    }

    if ($lastBad.Count -gt 0) {
        foreach ($b in $lastBad) { Say ("ERROR: {0}: read-back {1} ms after APPLY: {2}" -f $Label, $lastElapsed, $b) }
        if ($state.EverCcdOk) {
            Say ("  NOTE: {0}: an earlier read-back matched: the system changed the configuration afterwards (a hot-plug re-light uses the database)" -f $Label)
        }
    } else {
        Say ("ERROR: {0}: read-back {1} ms after APPLY: {2}" -f $Label, $lastElapsed, $lastStep.Reason)
    }
    return $false
}

# -Native：把所选显示器每条活动路径的目标模式换成 W x H @ Hz（做法与原因见文件头）。$Ilace 非 0 时隔行：
# scanLineOrdering 写成 2（隔行上场优先），时序表按隔行的键查，刷新率是场频。
# 返回 Ok（这一步有没有成功）、Changed（有没有调过 APPLY 且返回 0）与 Saved（APPLY 带 SDC_SAVE_TO_DATABASE 且返回 0）。
# 每个失败出口都先写 ERROR 行，写出对象、字段与取值。
# $SaveDb：APPLY 带 SDC_SAVE_TO_DATABASE；此时路径已经是请求的样子也交一次，把当前配置存进数据库。
function Invoke-Native([string]$Name, [int]$W, [int]$H, [int]$Hz, [bool]$SaveDb = $false, [bool]$Ilace = $false) {
    $res = [pscustomobject]@{ Ok = $false; Changed = $false; Saved = $false }
    Say ("-- native: target mode of {0} to {1}x{2}@{3}{4} --" -f $Name, $W, $H, $Hz, $(if ($Ilace) { ' interlaced (field rate, upper field first)' } else { '' }))
    $snap = Get-CcdSnapshot
    if ($snap.Rc -ne 0) {
        Say ("ERROR: native: QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS) failed: {0}" -f (Get-CcdRcText $snap.Rc))
        return $res
    }
    $all = Get-CcdPaths $snap
    foreach ($p in $all) { Say ('  native before: ' + (Format-CcdPath $p)) }
    $mine = @($all | Where-Object { $_.Gdi -eq $Name })
    if (-not $mine.Count) {
        Say ("ERROR: native: no active path has the source {0}: {1} active path(s), sources: {2}" -f
            $Name, $all.Count, (($all | ForEach-Object { $_.Gdi }) -join ', '))
        return $res
    }
    # 已经是请求的样子就不调 SetDisplayConfig：同一份配置再交一次只会让屏幕多黑一下。
    # 要保存时例外：查询到的配置原样交回并带 SDC_SAVE_TO_DATABASE，否则当次生效的配置存不下来。
    $todo = @($mine | Where-Object { (Get-NativeDiff $_ $W $H $Hz $Ilace).Count -gt 0 })
    if (-not $todo.Count) {
        if (-not $SaveDb) {
            Say ("  native: the target mode is already {0}x{1}@{2}: nothing to set" -f $W, $H, $Hz)
            $res.Ok = $true
            return $res
        }
        Say ("  native: the target mode is already {0}x{1}@{2}: supplying the current configuration unchanged to save it to the database" -f $W, $H, $Hz)
    }
    foreach ($p in $todo) {
        if (-not $p.SrcOk -or -not $p.TgtOk) {
            Say ("ERROR: native: path[{0}] (source {1} -> target {2}) has no usable mode in the query: source mode index {3}, target mode index {4}, {5} mode(s) returned" -f
                $p.Index, $p.SourceId, $p.TargetId, $p.SrcIdx, $p.TgtIdx, $snap.NumModes)
            return $res
        }
    }
    # 在查询到的字节上就地改：源模式的宽高、目标模式的时序、路径的缩放与刷新率。别的路径与模式一个字节都不动，
    # 模式下标也不变，所以交回去的仍是一份自洽的配置。
    foreach ($p in $todo) {
        $t = Get-NativeTargetSize $p $W $H
        $tm = Get-NativeTiming $p $t.W $t.H $Hz $Ilace
        $sm = [int]$p.SrcIdx * $CcdModeBytes
        Set-U32 $snap.Modes ($sm + 16) $W
        Set-U32 $snap.Modes ($sm + 20) $H
        $m = [int]$p.TgtIdx * $CcdModeBytes
        # 目标模式：-Interlaced 交场频（$Hz/1，驱动按场频报告隔行模式，见文件头）与隔行上场优先；
        # 逐行请求显式写逐行，不沿用查询到的值，否则刚从 1080i60 换回 1080p60 时交上去的还是隔行。
        Set-CcdTargetMode $snap.Modes $m $t.W $t.H $tm ([uint32]$Hz) ([uint32]1) $(if ($Ilace) { $CcdScanLineIlaceUpper } else { $CcdScanLineProgressive })
        Set-U32 $snap.Paths ($p.Off + 44) $CcdScalingIdentity
        Set-U32 $snap.Paths ($p.Off + 48) $Hz
        Set-U32 $snap.Paths ($p.Off + 52) 1
        Say ("  native supply: path[{0}] source {1} -> target {2}: sourceMode={3}x{4} targetMode={5}x{6} total={7}x{8} vsync={9}/1 hsync={10}/1 pixelRate={11} scanline={12} scaling=1 (identity); timing: {13}" -f
            $p.Index, $p.SourceId, $p.TargetId, $W, $H, $t.W, $t.H, $tm.TotalW, $tm.TotalH, $Hz, $tm.HSync, $tm.PixelRate, $(if ($Ilace) { $CcdScanLineIlaceUpper } else { $CcdScanLineProgressive }), $tm.From)
    }
    # 先不带 SDC_ALLOW_CHANGES：系统不改交上去的任何字段，过了就说明这条时序原样可用。
    $base = $SDC_USE_SUPPLIED_DISPLAY_CONFIG
    $rcExact = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $snap.Paths, [uint32]$snap.NumModes, $snap.Modes, ($base -bor $SDC_VALIDATE))
    Say ("  native: SetDisplayConfig(SUPPLIED|VALIDATE flags=0x{0:X}): {1}" -f ($base -bor $SDC_VALIDATE), (Get-CcdRcText $rcExact))
    if ($rcExact -ne 0) {
        $base = $SDC_USE_SUPPLIED_DISPLAY_CONFIG -bor $SDC_ALLOW_CHANGES
        $rcLoose = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $snap.Paths, [uint32]$snap.NumModes, $snap.Modes, ($base -bor $SDC_VALIDATE))
        Say ("  native: SetDisplayConfig(SUPPLIED|ALLOW_CHANGES|VALIDATE flags=0x{0:X}): {1}" -f ($base -bor $SDC_VALIDATE), (Get-CcdRcText $rcLoose))
        if ($rcLoose -ne 0) {
            Say ("ERROR: native: the system refused the target mode {0}x{1}@{2} for {3}: VALIDATE returned {4} without SDC_ALLOW_CHANGES and {5} with it; the supplied timing is in the 'native supply' line(s) above; this step changed nothing" -f
                $W, $H, $Hz, $Name, $rcExact, $rcLoose)
            return $res
        }
        Say '  NOTE: native: only the SDC_ALLOW_CHANGES form validates: the system may replace the supplied target mode; the read-back below decides'
    }
    # SDC_SAVE_TO_DATABASE 只加在 APPLY 上：VALIDATE 不改任何东西，没有可存的。
    $applyFlags = $base -bor $SDC_APPLY
    if ($SaveDb) { $applyFlags = $applyFlags -bor $SDC_SAVE_TO_DATABASE }
    $drvBase = Get-MineDriverBaseline $mine
    $rcApply = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $snap.Paths, [uint32]$snap.NumModes, $snap.Modes, $applyFlags)
    $watch = [Diagnostics.Stopwatch]::StartNew()
    Say ("  native: SetDisplayConfig(APPLY{0} flags=0x{1:X}): {2}" -f $(if ($SaveDb) { '|SAVE_TO_DATABASE' } else { '' }), $applyFlags, (Get-CcdRcText $rcApply))
    if ($rcApply -ne 0) {
        Say ("ERROR: native: SetDisplayConfig APPLY failed for {0} ({1}x{2}@{3}): rc={4} after VALIDATE returned 0 with the same paths and modes" -f $Name, $W, $H, $Hz, $rcApply)
        return $res
    }
    $res.Changed = $true
    $res.Saved = $SaveDb
    $checkNative = {
        param($afterSnap)
        $now = @(Get-CcdPaths $afterSnap)
        $bad = @()
        foreach ($want in $mine) {
            $hit = @($now | Where-Object { $_.Key -eq $want.Key })
            if (-not $hit.Count) { $bad += 'path source {0} -> target {1} is no longer active' -f $want.SourceId, $want.TargetId; continue }
            foreach ($d in (Get-NativeDiff $hit[0] $W $H $Hz $Ilace)) { $bad += 'path source {0} -> target {1}: {2}' -f $want.SourceId, $want.TargetId, $d }
        }
        return [pscustomobject]@{ Now = $now; Bad = $bad }
    }
    $ok = Wait-CcdModeSettled 'native' $mine $QDC_ONLY_ACTIVE_PATHS $checkNative $drvBase ($todo.Count -gt 0) $watch ("target mode read back as {0}x{1}@{2}" -f $W, $H, $Hz)
    if (-not $ok) { return $res }
    $res.Ok = $true
    return $res
}
# -Target：把所选显示器每条活动路径的源模式换成 W x H、目标模式换成 TW x TH @ Hz（做法与原因见文件头）。
# 提交与读回照 Invoke-Native：先不带、再带 SDC_ALLOW_CHANGES 验证，APPLY 之后按驱动提交结论、HPD 稳定与 EDID 已读轮询读回。
# 返回 Ok 与 Changed（调过 APPLY 且返回 0）。每个失败出口都先写 ERROR 行，写出对象、字段与取值。
function Invoke-Explicit([string]$Name, [int]$W, [int]$H, [int]$TW, [int]$TH, [int]$Hz, [uint32]$Scaling) {
    $res = [pscustomobject]@{ Ok = $false; Changed = $false }
    Say ("-- target: source mode of {0} to {1}x{2}, target mode {3}x{4}@{5} (path scaling {6} = {7}) --" -f
        $Name, $W, $H, $TW, $TH, $Hz, $Scaling, (Get-ScalingName $Scaling))
    $snap = Get-CcdSnapshot
    if ($snap.Rc -ne 0) {
        Say ("ERROR: target: QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS) failed: {0}" -f (Get-CcdRcText $snap.Rc))
        return $res
    }
    $all = Get-CcdPaths $snap
    foreach ($p in $all) { Say ('  target before: ' + (Format-CcdPath $p)) }
    $mine = @($all | Where-Object { $_.Gdi -eq $Name })
    if (-not $mine.Count) {
        Say ("ERROR: target: no active path has the source {0}: {1} active path(s), sources: {2}" -f
            $Name, $all.Count, (($all | ForEach-Object { $_.Gdi }) -join ', '))
        return $res
    }
    $todo = @($mine | Where-Object { (Get-ExplicitDiff $_ $W $H $TW $TH $Hz $Scaling).Count -gt 0 })
    if (-not $todo.Count) {
        Say ("  target: the source mode is {0}x{1} and the target mode is {2}x{3}@{4}: nothing to set" -f $W, $H, $TW, $TH, $Hz)
        $res.Ok = $true
        return $res
    }
    foreach ($p in $todo) {
        if (-not $p.SrcOk -or -not $p.TgtOk) {
            Say ("ERROR: target: path[{0}] (source {1} -> target {2}) has no usable mode in the query: source mode index {3}, target mode index {4}, {5} mode(s) returned" -f
                $p.Index, $p.SourceId, $p.TargetId, $p.SrcIdx, $p.TgtIdx, $snap.NumModes)
            return $res
        }
    }
    $noted = $false
    # 在查询到的字节上就地改：源模式宽高、目标模式时序、路径缩放与刷新率。别的路径与模式一个字节都不动。
    foreach ($p in $todo) {
        $tm = Get-ExplicitTiming $p $TW $TH $Hz
        $sm = [int]$p.SrcIdx * $CcdModeBytes
        Set-U32 $snap.Modes ($sm + 16) $W
        Set-U32 $snap.Modes ($sm + 20) $H
        $m = [int]$p.TgtIdx * $CcdModeBytes
        Set-CcdTargetMode $snap.Modes $m $TW $TH $tm $tm.VNum $tm.VDen $CcdScanLineProgressive
        Set-U32 $snap.Paths ($p.Off + 44) $Scaling
        Set-U32 $snap.Paths ($p.Off + 48) $tm.VNum
        Set-U32 $snap.Paths ($p.Off + 52) $tm.VDen
        Say ("  target supply: path[{0}] source {1} -> target {2}: sourceMode={3}x{4} targetMode={5}x{6} total={7}x{8} vsync={9}/{10} hsync={11}/1 pixelRate={12} scanline={13} scaling={14}; timing: {15}" -f
            $p.Index, $p.SourceId, $p.TargetId, $W, $H, $TW, $TH, $tm.TotalW, $tm.TotalH, $tm.VNum, $tm.VDen, $tm.HSync, $tm.PixelRate, $CcdScanLineProgressive, $Scaling, $tm.From)
        if (-not $tm.FromTable -and -not $noted) {
            $noted = $true
            Say ("  NOTE: target: the timing {0}x{1}@{2} is not in the standard timing table: it is estimated from the blanking ratio of the current target mode and normally needs SDC_ALLOW_CHANGES" -f $TW, $TH, $Hz)
        }
    }
    $base = $SDC_USE_SUPPLIED_DISPLAY_CONFIG
    $rcExact = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $snap.Paths, [uint32]$snap.NumModes, $snap.Modes, ($base -bor $SDC_VALIDATE))
    Say ("  target: SetDisplayConfig(SUPPLIED|VALIDATE flags=0x{0:X}): {1}" -f ($base -bor $SDC_VALIDATE), (Get-CcdRcText $rcExact))
    if ($rcExact -ne 0) {
        $base = $SDC_USE_SUPPLIED_DISPLAY_CONFIG -bor $SDC_ALLOW_CHANGES
        $rcLoose = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $snap.Paths, [uint32]$snap.NumModes, $snap.Modes, ($base -bor $SDC_VALIDATE))
        Say ("  target: SetDisplayConfig(SUPPLIED|ALLOW_CHANGES|VALIDATE flags=0x{0:X}): {1}" -f ($base -bor $SDC_VALIDATE), (Get-CcdRcText $rcLoose))
        if ($rcLoose -ne 0) {
            Say ("ERROR: target: the system refused the source mode {0}x{1} with the target mode {2}x{3}@{4} for {5}: VALIDATE returned {6} without SDC_ALLOW_CHANGES and {7} with it; the supplied values are in the 'target supply' line(s) above; this step changed nothing" -f
                $W, $H, $TW, $TH, $Hz, $Name, $rcExact, $rcLoose)
            return $res
        }
        Say '  NOTE: target: only the SDC_ALLOW_CHANGES form validates: the system may replace the supplied target mode; the read-back below decides'
    }
    $applyFlags = $base -bor $SDC_APPLY
    $drvBase = Get-MineDriverBaseline $mine
    $rcApply = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $snap.Paths, [uint32]$snap.NumModes, $snap.Modes, $applyFlags)
    $watch = [Diagnostics.Stopwatch]::StartNew()
    Say ("  target: SetDisplayConfig(APPLY flags=0x{0:X}): {1}" -f $applyFlags, (Get-CcdRcText $rcApply))
    if ($rcApply -ne 0) {
        Say ("ERROR: target: SetDisplayConfig APPLY failed for {0} (source {1}x{2}, target {3}x{4}@{5}): rc={6} after VALIDATE returned 0 with the same paths and modes" -f
            $Name, $W, $H, $TW, $TH, $Hz, $rcApply)
        return $res
    }
    $res.Changed = $true
    $checkExplicit = {
        param($afterSnap)
        $now = @(Get-CcdPaths $afterSnap)
        $bad = @()
        foreach ($want in $mine) {
            $hit = @($now | Where-Object { $_.Key -eq $want.Key })
            if (-not $hit.Count) { $bad += 'path source {0} -> target {1} is no longer active' -f $want.SourceId, $want.TargetId; continue }
            foreach ($d in (Get-ExplicitDiff $hit[0] $W $H $TW $TH $Hz $Scaling)) { $bad += 'path source {0} -> target {1}: {2}' -f $want.SourceId, $want.TargetId, $d }
        }
        return [pscustomobject]@{ Now = $now; Bad = $bad }
    }
    $ok = Wait-CcdModeSettled 'target' $mine $QDC_ONLY_ACTIVE_PATHS $checkExplicit $drvBase $true $watch ("source mode read back as {0}x{1} and target mode as {2}x{3}@{4}" -f $W, $H, $TW, $TH, $Hz)
    if (-not $ok) { return $res }
    $res.Ok = $true
    return $res
}

# ---- 显示配置（CCD）的虚拟模式布局：-Desktop 与 -Query 用 ----------------------------------------------------------
# 带 QDC_VIRTUAL_MODE_AWARE 查询时，路径 flags 带 DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE（0x8）的，模式下标拆成两半
# （wingdi.h）：源一侧低 16 位 cloneGroupId、高 16 位 sourceModeInfoIdx；目标一侧低 16 位 desktopModeInfoIdx、
# 高 16 位 targetModeInfoIdx。三种模式的含义：
#   源模式（infoType 1）= 桌面分辨率，即应用与 GDI 看到的大小；
#   桌面图像信息（infoType 3，DISPLAYCONFIG_DESKTOP_IMAGE_INFO，联合体在 16 起）：PathSourceSize 16/20 是 VidPn 源模式
#     （驱动收到的源模式），DesktopImageRegion 24..36 是桌面画在 VidPn 源里的区域，DesktopImageClip 40..52 是桌面里显示的部分；
#   目标模式（infoType 2）= 送给显示器的时序。
# 桌面分辨率与 PathSourceSize 不同即虚拟模式：源模式与时序不变，由合成一侧把桌面缩放到 VidPn 源。
$QDC_VIRTUAL_MODE_AWARE = [uint32]0x10
$SDC_VIRTUAL_MODE_AWARE = [uint32]0x8000
$CcdPathSupportVirtualMode = [uint32]0x8
function Get-I32([byte[]]$B, [int]$Off) { return [BitConverter]::ToInt32($B, $Off) }
function Set-I32([byte[]]$B, [int]$Off, [int]$V) { [Array]::Copy([BitConverter]::GetBytes($V), 0, $B, $Off, 4) }
# 拆开的布局不只出现在带 0x8 的路径上。开发板实测：两条扩展路径的 flags 都是 0x1；带
# QDC_VIRTUAL_MODE_AWARE 查询时，源一侧返回 0x0001FFFF、0x0003FFFF，目标一侧返回 0x0000FFFF、0x0002FFFF，低 16 位是
# 无效值 0xFFFF、高 16 位是落在模式表里的下标。不拆的布局里下标只能小于模式个数或等于 0xFFFFFFFF
# （DISPLAYCONFIG_PATH_MODE_IDX_INVALID），两侧有一个是别的值就按拆开的布局读。
function Test-CcdSplitIdx([uint32]$SrcRaw, [uint32]$TgtRaw, [uint32]$NumModes) {
    foreach ($raw in $SrcRaw, $TgtRaw) {
        if ($raw -ge $NumModes -and $raw -ne [uint32]::MaxValue) { return $true }
    }
    return $false
}
# 按虚拟模式布局读每条活动路径。路径带 0x8、或下标按上面的规则是拆开的布局时拆成两半；不拆时 DeskOk 为假。
# Vm 只记路径是否带 0x8（-Desktop 只改带 0x8 的路径），与下标怎么读无关。
function Get-CcdVmPaths([object]$Snap) {
    $list = @()
    for ($i = 0; $i -lt $Snap.NumPaths; $i++) {
        $o = $i * $CcdPathBytes
        $flags = Get-U32 $Snap.Paths ($o + 68)
        $srcRaw = Get-U32 $Snap.Paths ($o + 12)
        $tgtRaw = Get-U32 $Snap.Paths ($o + 32)
        $vm = ($flags -band $CcdPathSupportVirtualMode) -ne 0
        $split = $vm -or (Test-CcdSplitIdx $srcRaw $tgtRaw $Snap.NumModes)
        $p = [pscustomobject]@{
            Index = $i; Off = $o; Gdi = (Get-CcdSourceName $Snap.Paths $o); Flags = $flags; Vm = $vm
            Key = ([BitConverter]::ToString($Snap.Paths, $o + 20, 8) + '/' + (Get-U32 $Snap.Paths ($o + 8)) + '/' + (Get-U32 $Snap.Paths ($o + 28)))
            LuidLow = (Get-U32 $Snap.Paths ($o + 20)); LuidHigh = (Get-I32 $Snap.Paths ($o + 24))
            SourceId = (Get-U32 $Snap.Paths ($o + 8)); TargetId = (Get-U32 $Snap.Paths ($o + 28)); Rotation = (Get-U32 $Snap.Paths ($o + 40))
            CloneGroup = $(if ($split) { [uint32]($srcRaw -band 0xFFFF) } else { [uint32]0xFFFF })
            SrcIdx = $(if ($split) { [uint32]($srcRaw -shr 16) } else { $srcRaw })
            DeskIdx = $(if ($split) { [uint32]($tgtRaw -band 0xFFFF) } else { [uint32]0xFFFF })
            TgtIdx = $(if ($split) { [uint32]($tgtRaw -shr 16) } else { $tgtRaw })
            SrcOk = $false; SW = 0; SH = 0; TgtOk = $false; TW = 0; TH = 0; VNum = 0; VDen = 0
            DeskOk = $false; PSW = 0; PSH = 0; Rgn = @(0, 0, 0, 0); Clip = @(0, 0, 0, 0)
        }
        if ($p.SrcIdx -lt $Snap.NumModes -and (Get-U32 $Snap.Modes ([int]$p.SrcIdx * $CcdModeBytes)) -eq 1) {
            $m = [int]$p.SrcIdx * $CcdModeBytes
            $p.SrcOk = $true; $p.SW = Get-U32 $Snap.Modes ($m + 16); $p.SH = Get-U32 $Snap.Modes ($m + 20)
        }
        if ($p.TgtIdx -lt $Snap.NumModes -and (Get-U32 $Snap.Modes ([int]$p.TgtIdx * $CcdModeBytes)) -eq 2) {
            $m = [int]$p.TgtIdx * $CcdModeBytes
            $p.TgtOk = $true; $p.TW = Get-U32 $Snap.Modes ($m + 40); $p.TH = Get-U32 $Snap.Modes ($m + 44)
            $p.VNum = Get-U32 $Snap.Modes ($m + 32); $p.VDen = Get-U32 $Snap.Modes ($m + 36)
        }
        if ($split -and $p.DeskIdx -lt $Snap.NumModes -and (Get-U32 $Snap.Modes ([int]$p.DeskIdx * $CcdModeBytes)) -eq 3) {
            $m = [int]$p.DeskIdx * $CcdModeBytes
            $p.DeskOk = $true; $p.PSW = Get-I32 $Snap.Modes ($m + 16); $p.PSH = Get-I32 $Snap.Modes ($m + 20)
            $p.Rgn = @(0..3 | ForEach-Object { Get-I32 $Snap.Modes ($m + 24 + 4 * $_) })
            $p.Clip = @(0..3 | ForEach-Object { Get-I32 $Snap.Modes ($m + 40 + 4 * $_) })
        }
        $list += $p
    }
    # 同 Get-CcdPaths：返回数组本身，管道筛选按路径逐个进行。
    return $list
}
function Format-CcdVmPath([object]$P) {
    $src = if ($P.SrcOk) { '{0}x{1}' -f $P.SW, $P.SH } else { 'n/a (index {0})' -f $P.SrcIdx }
    $tgt = if ($P.TgtOk) { '{0}x{1}@{2}' -f $P.TW, $P.TH, (Format-CcdHz $P.VNum $P.VDen) } else { 'n/a (index {0})' -f $P.TgtIdx }
    $desk = if ($P.DeskOk) {
        'pathSourceSize={0}x{1} desktopImageRegion={2} desktopImageClip={3}' -f $P.PSW, $P.PSH, ($P.Rgn -join ','), ($P.Clip -join ',')
    } elseif ($P.Vm) { 'n/a (desktop image index 0x{0:X})' -f $P.DeskIdx } else { 'n/a (the path does not support virtual modes)' }
    return ('path[{0}] gdi={1} source={2} target={3} flags=0x{4:X} supportVirtualMode={5} cloneGroup=0x{6:X} rotation={7} sourceMode(desktop)={8} targetMode={9} desktopImage: {10}' -f
        $P.Index, $P.Gdi, $P.SourceId, $P.TargetId, $P.Flags, $(if ($P.Vm) { 'yes' } else { 'no' }), $P.CloneGroup, $P.Rotation, $src, $tgt, $desk)
}
function Show-CcdDesktop([string]$Tag) {
    $snap = Get-CcdSnapshot ($QDC_ONLY_ACTIVE_PATHS -bor $QDC_VIRTUAL_MODE_AWARE)
    Say "-- desktop image $Tag (QueryDisplayConfig QDC_ONLY_ACTIVE_PATHS|QDC_VIRTUAL_MODE_AWARE) --"
    if ($snap.Rc -ne 0) { Say ('  query failed: ' + (Get-CcdRcText $snap.Rc)); return }
    foreach ($p in (Get-CcdVmPaths $snap)) { Say ('  ' + (Format-CcdVmPath $p)) }
}
# RESULT 行的 desktop= source= target=：所选显示器读回的桌面分辨率、VidPn 源模式（PathSourceSize；没有桌面图像信息时
# 源模式就是桌面分辨率）与时序。只读，读不到不算失败。
function Get-DesktopField([string]$Name) {
    try {
        $snap = Get-CcdSnapshot ($QDC_ONLY_ACTIVE_PATHS -bor $QDC_VIRTUAL_MODE_AWARE)
        if ($snap.Rc -ne 0) { return "desktop=unreadable(rc=$($snap.Rc))" }
        $mine = @(Get-CcdVmPaths $snap | Where-Object { $_.Gdi -eq $Name })
        if (-not $mine.Count) { return 'desktop=none' }
        $d = ($mine | ForEach-Object { if ($_.SrcOk) { '{0}x{1}' -f $_.SW, $_.SH } else { 'n/a' } }) -join ','
        $s = ($mine | ForEach-Object { if ($_.DeskOk) { '{0}x{1}' -f $_.PSW, $_.PSH } elseif ($_.SrcOk) { '{0}x{1}' -f $_.SW, $_.SH } else { 'n/a' } }) -join ','
        $t = ($mine | ForEach-Object { if ($_.TgtOk) { '{0}x{1}@{2}' -f $_.TW, $_.TH, (Format-CcdHz $_.VNum $_.VDen) } else { 'n/a' } }) -join ','
        return "desktop=$d source=$s target=$t"
    } catch {
        return ('desktop=' + (Format-Unreadable $_))
    }
}
# 桌面画在 VidPn 源里的区域：保持桌面宽高比、居中、尽量大（与系统对虚拟模式适配器的缺省缩放 ASPECTRATIOCENTEREDMAX 同一口径）。
function Get-DesktopRegion([int]$W, [int]$H, [int]$PW, [int]$PH) {
    if ([long]$W * $PH -ge [long]$H * $PW) { $rw = $PW; $rh = [int][Math]::Round([double]$PW * $H / $W) }
    else { $rh = $PH; $rw = [int][Math]::Round([double]$PH * $W / $H) }
    $x = [int][Math]::Floor(($PW - $rw) / 2); $y = [int][Math]::Floor(($PH - $rh) / 2)
    return @($x, $y, ($x + $rw), ($y + $rh))
}
# -Desktop：所选显示器的桌面分辨率改为 W x H，VidPn 源模式（PathSourceSize）与目标模式原样交回；W 为 0 时（-Desktop off）
# 桌面改回等于 PathSourceSize。做法与原因见文件头。返回 Ok 与 Changed（调过 APPLY 且返回 0）。失败出口都先写 ERROR 行。
function Invoke-Desktop([string]$Name, [int]$W, [int]$H) {
    $res = [pscustomobject]@{ Ok = $false; Changed = $false }
    $qf = $QDC_ONLY_ACTIVE_PATHS -bor $QDC_VIRTUAL_MODE_AWARE
    $snap = Get-CcdSnapshot $qf
    if ($snap.Rc -ne 0) { Say ("ERROR: desktop: QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS|QDC_VIRTUAL_MODE_AWARE flags=0x{0:X}) failed: {1}" -f $qf, (Get-CcdRcText $snap.Rc)); return $res }
    $mine = @(Get-CcdVmPaths $snap | Where-Object { $_.Gdi -eq $Name })
    if (-not $mine.Count) { Say ("ERROR: desktop: no active path has the source {0}" -f $Name); return $res }
    $pb = [byte[]]$snap.Paths.Clone()
    $nm = $snap.NumModes
    $mb = New-Object byte[] (($nm + $mine.Count) * $CcdModeBytes)
    [Array]::Copy($snap.Modes, $mb, $nm * $CcdModeBytes)
    $todo = 0
    foreach ($p in $mine) {
        if (-not $p.SrcOk -or -not $p.TgtOk) {
            Say ("ERROR: desktop: path[{0}] has no usable mode in the query: source mode index {1}, target mode index {2}, {3} mode(s) returned" -f $p.Index, $p.SrcIdx, $p.TgtIdx, $nm)
            return $res
        }
        if ($p.Rotation -eq 2 -or $p.Rotation -eq 4) {
            Say ("ERROR: desktop: path[{0}] is rotated (DISPLAYCONFIG_ROTATION {1}): -Desktop handles rotation 1 and 3 only; nothing was changed" -f $p.Index, $p.Rotation)
            return $res
        }
        # VidPn 源模式：有桌面图像信息时取 PathSourceSize；没有时（路径不支持虚拟模式）源模式就是 VidPn 源模式。
        $pw = if ($p.DeskOk) { $p.PSW } else { $p.SW }
        $ph = if ($p.DeskOk) { $p.PSH } else { $p.SH }
        $dw = if ($W -gt 0) { $W } else { $pw }
        $dh = if ($W -gt 0) { $H } else { $ph }
        $rgn = if ($W -gt 0) { Get-DesktopRegion $dw $dh $pw $ph } else { @(0, 0, $pw, $ph) }
        if ($p.SW -eq $dw -and $p.SH -eq $dh -and (-not $p.DeskOk -or (($p.Rgn -join ',') -eq ($rgn -join ',')))) { continue }
        if (-not $p.Vm) {
            if ($W -le 0) { continue }
            Say ("  NOTE: desktop: path[{0}] does not report DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE (flags 0x{1:X}): supplying the virtual mode layout anyway to record the system's answer" -f $p.Index, $p.Flags)
        }
        $todo++
        # 下标：没有桌面图像信息时在模式数组末尾补一项；路径改为拆开的写法并带上 0x8。
        if ($p.DeskOk) { $di = [int]$p.DeskIdx } else { $di = $nm; $nm++ }
        $m = $di * $CcdModeBytes
        Set-U32 $mb $m 3
        Set-U32 $mb ($m + 4) $p.TargetId
        [Array]::Copy($pb, $p.Off + 20, $mb, $m + 8, 8)
        Set-I32 $mb ($m + 16) $pw; Set-I32 $mb ($m + 20) $ph
        for ($k = 0; $k -lt 4; $k++) { Set-I32 $mb ($m + 24 + 4 * $k) $rgn[$k] }
        Set-I32 $mb ($m + 40) 0; Set-I32 $mb ($m + 44) 0; Set-I32 $mb ($m + 48) $dw; Set-I32 $mb ($m + 52) $dh
        $sm = [int]$p.SrcIdx * $CcdModeBytes
        Set-U32 $mb ($sm + 16) $dw; Set-U32 $mb ($sm + 20) $dh
        Set-U32 $pb ($p.Off + 12) ([uint32]([uint64]$p.SrcIdx * 65536 + $p.CloneGroup))
        Set-U32 $pb ($p.Off + 32) ([uint32]([uint64]$p.TgtIdx * 65536 + $di))
        Set-U32 $pb ($p.Off + 68) ($p.Flags -bor $CcdPathSupportVirtualMode)
        Say ("  desktop supply: path[{0}] source {1} -> target {2}: flags=0x{3:X} sourceModeInfoIdx={4} cloneGroupId=0x{5:X} desktopModeInfoIdx={6} targetModeInfoIdx={7}; sourceMode(desktop)={8}x{9}; desktopImage pathSourceSize={10}x{11} desktopImageRegion={12} desktopImageClip=0,0,{8},{9}; targetMode {13}x{14} unchanged" -f
            $p.Index, $p.SourceId, $p.TargetId, ($p.Flags -bor $CcdPathSupportVirtualMode), $p.SrcIdx, $p.CloneGroup, $di, $p.TgtIdx, $dw, $dh, $pw, $ph, ($rgn -join ','), $p.TW, $p.TH)
    }
    if (-not $todo) { Say '  desktop: the desktop already has the requested size: nothing to set'; $res.Ok = $true; return $res }
    # 与 -Native 相同：先不带 SDC_ALLOW_CHANGES 验证，不过再带它验证；两次都不过就什么都不改。
    $base = $SDC_USE_SUPPLIED_DISPLAY_CONFIG -bor $SDC_VIRTUAL_MODE_AWARE
    $rcExact = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $pb, [uint32]$nm, $mb, ($base -bor $SDC_VALIDATE))
    Say ("  desktop: SetDisplayConfig(SUPPLIED|VIRTUAL_MODE_AWARE|VALIDATE flags=0x{0:X}, {1} path(s), {2} mode(s)): {3}" -f ($base -bor $SDC_VALIDATE), $snap.NumPaths, $nm, (Get-CcdRcText $rcExact))
    if ($rcExact -ne 0) {
        $base = $base -bor $SDC_ALLOW_CHANGES
        $rcLoose = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $pb, [uint32]$nm, $mb, ($base -bor $SDC_VALIDATE))
        Say ("  desktop: SetDisplayConfig(SUPPLIED|VIRTUAL_MODE_AWARE|ALLOW_CHANGES|VALIDATE flags=0x{0:X}): {1}" -f ($base -bor $SDC_VALIDATE), (Get-CcdRcText $rcLoose))
        if ($rcLoose -ne 0) {
            Say ("ERROR: desktop: the system refused the desktop size for {0}: VALIDATE returned {1} without SDC_ALLOW_CHANGES and {2} with it; the supplied values are in the 'desktop supply' line(s) above; nothing was changed" -f $Name, $rcExact, $rcLoose)
            return $res
        }
        Say '  NOTE: desktop: only the SDC_ALLOW_CHANGES form validates: the system may change the supplied modes; the read-back below decides'
    }
    $applyFlags = $base -bor $SDC_APPLY
    $drvBase = Get-MineDriverBaseline $mine
    $rcApply = [DispMode]::SetDisplayConfig([uint32]$snap.NumPaths, $pb, [uint32]$nm, $mb, $applyFlags)
    $watch = [Diagnostics.Stopwatch]::StartNew()
    Say ("  desktop: SetDisplayConfig(APPLY flags=0x{0:X}): {1}" -f $applyFlags, (Get-CcdRcText $rcApply))
    if ($rcApply -ne 0) { Say ("ERROR: desktop: SetDisplayConfig APPLY failed for {0}: rc={1} after VALIDATE returned 0 with the same paths and modes" -f $Name, $rcApply); return $res }
    $res.Changed = $true
    # 轮询确认：桌面是请求的大小，VidPn 源模式与目标模式与改之前相同；驱动 HPD 稳定加 EDID 已读后即收尾。
    $checkDesktop = {
        param($afterSnap)
        $now = @(Get-CcdVmPaths $afterSnap)
        $bad = @()
        foreach ($p in $mine) {
            $hit = @($now | Where-Object { $_.Key -eq $p.Key })
            if (-not $hit.Count) { $bad += 'path source {0} -> target {1} is no longer active' -f $p.SourceId, $p.TargetId; continue }
            $q = $hit[0]
            $pw = if ($p.DeskOk) { $p.PSW } else { $p.SW }
            $ph = if ($p.DeskOk) { $p.PSH } else { $p.SH }
            $dw = if ($W -gt 0) { $W } else { $pw }
            $dh = if ($W -gt 0) { $H } else { $ph }
            $qpw = if ($q.DeskOk) { $q.PSW } else { $q.SW }
            $qph = if ($q.DeskOk) { $q.PSH } else { $q.SH }
            if ($q.SW -ne $dw -or $q.SH -ne $dh) { $bad += 'path source {0}: the desktop is {1}x{2}, wanted {3}x{4}' -f $p.SourceId, $q.SW, $q.SH, $dw, $dh }
            if ($qpw -ne $pw -or $qph -ne $ph) { $bad += 'path source {0}: the VidPn source mode is {1}x{2}, it was {3}x{4}' -f $p.SourceId, $qpw, $qph, $pw, $ph }
            if ($q.TW -ne $p.TW -or $q.TH -ne $p.TH -or (Format-CcdHz $q.VNum $q.VDen) -ne (Format-CcdHz $p.VNum $p.VDen)) {
                $bad += 'path source {0}: the target mode is {1}x{2}@{3}, it was {4}x{5}@{6}' -f $p.SourceId, $q.TW, $q.TH, (Format-CcdHz $q.VNum $q.VDen), $p.TW, $p.TH, (Format-CcdHz $p.VNum $p.VDen)
            }
        }
        return [pscustomobject]@{ Now = $now; Bad = $bad }
    }
    $ok = Wait-CcdModeSettled 'desktop' $mine $qf $checkDesktop $drvBase $false $watch 'read back as requested; the VidPn source mode and the target mode did not change'
    if (-not $ok) { return $res }
    $res.Ok = $true
    return $res
}

# ---- 实际动作（在会话 1 里跑的那份） --------------------------------------------------------------------------------
function Invoke-Work {
    $psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
    Say ("display-mode {0} on {1}, process session {2}" -f $Action, $env:COMPUTERNAME, $psid)
    $dev = Resolve-Display
    if (-not $dev) {
        $why = if ($Display) { "display $Display is not attached to the desktop" } else { 'no display is attached to the desktop in this session' }
        Say "ERROR: $why"
        Say 'RESULT: FAILED (no attached display in this session)'
        return 1
    }
    $cursor = [DispMode+POINT]::new()
    [void][DispMode]::GetCursorPos([ref]$cursor)
    Say ("  target display: {0} ({1})" -f $dev.Name, $dev.Driver)

    # -ListModes：只读，不看也不改当前模式，所以不打 before/after 两段。
    if ($Action -eq 'listmodes') {
        $modes = Get-Modes $dev.Name
        if (-not $modes.Count) {
            Say ("ERROR: no modes: EnumDisplaySettings listed nothing for {0}" -f $dev.Name)
            Say ("RESULT action=listmodes session={0} display={1} modes=0 changed=no reboot_required=no failed=yes" -f $psid, $dev.Name)
            return 1
        }
        foreach ($m in $modes) { Say "MODE $m" }
        Say ("MODES count={0} display={1}" -f $modes.Count, $dev.Name)
        Say ("RESULT action=listmodes session={0} display={1} modes={2} changed=no reboot_required=no failed=no" -f $psid, $dev.Name, $modes.Count)
        return 0
    }

    Show-Modes $(if ($Action -eq 'query') { 'now' } else { 'before' })
    if ($Action -eq 'query' -or $Action -eq 'size') { Show-SavedMode $dev.Name }
    if ($Action -eq 'query' -or $Action -eq 'desktop') { Show-CcdDesktop $(if ($Action -eq 'query') { 'now' } else { 'before' }) }
    Say ("  cursor at {0},{1}" -f $cursor.X, $cursor.Y)

    $before = Get-ModeText $dev.Name
    $changed = 'no'
    $reboot = 'no'
    $nativeOn = ($Action -eq 'size' -and $Native)
    $explicitOn = ($Action -eq 'size' -and -not $Native -and $TargetW -gt 0)
    $saveOn = ($Action -eq 'size' -and $Save)
    # 保存的调用有没有返回成功：ChangeDisplaySettingsEx 带 CDS_UPDATEREGISTRY 回 0 或 1，或 APPLY 带 SDC_SAVE_TO_DATABASE 回 0。
    $saveCallOk = $false
    # RESULT 行里的 target= 与 saved= 字段只有改分辨率（-Width -Height）带；旋转与移动光标的结果行不带。
    # saved=yes 的条件：给了 -Save，保存的调用返回成功，读回的保存模式是请求的宽高（给了 -Hz 时刷新率也相同）。
    # 读回对不上时写一行 WARNING 并报 saved=no；不改退出码，模式本身已经换好。
    function Get-SavedState([string]$Name) {
        if (-not $saveOn -or -not $saveCallOk) { return 'no' }
        $s = Get-Mode $Name -2
        if ($s -and $s.W -eq $Width -and $s.H -eq $Height -and ($Hz -le 0 -or $s.Hz -eq $Hz)) { return 'yes' }
        Say ("WARNING: save: the saving call succeeded but the saved mode of {0} reads back as {1}, wanted {2}x{3}{4}" -f
            $Name, (Get-ModeText $Name -2), $Width, $Height, $(if ($Hz -gt 0) { "@${Hz}Hz" } else { '' }))
        return 'no'
    }
    # -Desktop 的结果行带 desktop= source= target=（见 Get-DesktopField）。
    function Get-TargetField([string]$Name) {
        if ($Action -eq 'desktop') { return ' ' + (Get-DesktopField $Name) }
        if ($Action -ne 'size') { return '' }
        return ' target=' + (Get-TargetText $Name) + ' saved=' + (Get-SavedState $Name)
    }

    if ($Action -eq 'cursor') {
        $p = $CursorTo -split ','
        if (-not [DispMode]::SetCursorPos([int]$p[0], [int]$p[1])) {
            Say ("ERROR: SetCursorPos {0},{1} failed (Win32 error {2})" -f [int]$p[0], [int]$p[1], [Runtime.InteropServices.Marshal]::GetLastWin32Error())
            Say ("RESULT action=cursor session={0} display={1} before={2} after={2} changed=no failed=yes" -f $psid, $dev.Name, $before)
            return 3
        }
        $changed = 'yes'
    } elseif ($Action -eq 'size' -or $Action -eq 'rotate') {
        $w = if ($Action -eq 'size') { $Width } else { 0 }
        $h = if ($Action -eq 'size') { $Height } else { 0 }
        $hz = if ($Action -eq 'size') { $Hz } else { 0 }
        $rot = if ($Action -eq 'rotate') { $Rotate } else { -1 }
        $want = if ($Action -eq 'size') {
            "${w}x${h}" + $(if ($hz -gt 0) { "@$hz Hz" } else { '' })
        } else {
            # 请求里写出宽高：转 90/270 时桌面（用户看到的分辨率）是竖的 1080x1920，主表面仍是目标的 1920x1080。
            # 不写出来就分不清这次请求的是哪个尺寸，也看不出脚本有没有对换。
            $cur = Get-Mode $dev.Name
            $req = if ($cur) { Get-RotateRequest $cur.W $cur.H $rot } else { $null }
            $size = if ($req) { " $($req.W)x$($req.H)" } else { '' }
            "rotation $rot deg (dmDisplayOrientation $([int]$rot / 90))$size"
        }
        Say ("  request: {0}{1}{2}{3}{4}" -f $want, $(if ($nativeOn) { ', native (the target mode follows the desktop)' } else { '' }),
            $(if ($explicitOn) { ', target ' + $Target + ' (the source mode comes from -Width -Height, path scaling ' + $Scaling + ')' } else { '' }),
            $(if ($Interlaced) { ', interlaced (field rate, scanLineOrdering 2)' } else { '' }),
            $(if ($saveOn) { ', save (CDS_UPDATEREGISTRY' + $(if ($nativeOn) { ' and SDC_SAVE_TO_DATABASE' } else { '' }) + ')' } else { '' }))
        # 预检（-Native 与 -Target 都有）：请求的源模式宽高与刷新率不在这块屏的模式表里时什么都不改。用户态能列的
        # 只有这张表（EnumDisplaySettings）；表里有不等于显示器有这条时序，那一层由 SetDisplayConfig 的 VALIDATE 判。
        # 桌面旋转 90/270 时表里的宽高与请求的相反，两种写法都算在表里。
        # -Target 的目标时序可以不在表里，那正是它的用途，所以只查源模式。
        if ($nativeOn -or $explicitOn) {
            $list = Get-Modes $dev.Name
            # 隔行请求查带 i 的键，逐行请求查不带 i 的键：1080i60 与 1080p60 在表里是两条。
            $tag = "${w}x${h}" + $(if ($Interlaced) { 'i' } else { '' })
            $tagSwap = "${h}x${w}" + $(if ($Interlaced) { 'i' } else { '' })
            # 隔行请求的 -Hz 是场频，模式键里的刷新率是帧频（开发板实测 1080i60 列成 1920x1080i@30，见文件头）。
            # 其余请求两种口径相同。
            $keyHz = if ($Interlaced) { Get-InterlacedFrameHz $hz } else { $hz }
            if (-not ((Test-ModeListed $list $tag $keyHz) -or (Test-ModeListed $list $tagSwap $keyHz))) {
                $label = if ($explicitOn) { 'target' } else { 'native' }
                $mode = if ($explicitOn) { "the source mode $want" } else { $want }
                if ($Interlaced -and $hz -gt 0) { $mode = "$mode (field rate; the GDI key is @$keyHz)" }
                $same = @($list | Where-Object { $_.StartsWith("$tag@") })
                Say ("ERROR: {0}: {1} is not in the mode list of {2} ({3} mode(s) from EnumDisplaySettings; modes with this size: {4}): nothing was changed" -f
                    $label, $mode, $dev.Name, $list.Count, $(if ($same.Count) { $same -join ' ' } else { 'none' }))
                Say ("RESULT action=size session={0} display={1} before={2} after={2} target={3} saved=no changed=no failed=yes" -f $psid, $dev.Name, $before, (Get-TargetText $dev.Name))
                return 1
            }
        }
        $cdsFlags = if ($saveOn) { $CDS_UPDATEREGISTRY } else { [uint32]0 }
        $rc = Set-Mode $dev.Name $w $h $hz $rot $cdsFlags
        # 读不到当前模式不是"系统拒绝了这个模式"：单独说，免得把 -2 读成 BADMODE。
        if ($rc -eq $ModeUnreadable) {
            Say ("ERROR: mode not readable: EnumDisplaySettings failed for {0}, nothing was changed" -f $dev.Name)
            Say ("RESULT action={0} session={1} display={2} before={3} after={4}{5} changed=no failed=yes" -f $Action, $psid, $dev.Name, $before, (Get-ModeText $dev.Name), (Get-TargetField $dev.Name))
            return 1
        }
        Say ("  ChangeDisplaySettingsEx {0} (flags=0x{1:X}{2}): {3}" -f $dev.Name, $cdsFlags, $(if ($saveOn) { ' CDS_UPDATEREGISTRY' } else { '' }), (Get-DispChangeText $rc))
        if ($saveOn -and ($rc -eq 0 -or $rc -eq 1)) { $saveCallOk = $true }
        # 1 = 这次只写进注册表、要重启才生效：算改动生效的一半，退出码仍 0，但要让调用者知道。
        if ($rc -eq 0) { $changed = 'yes' }
        elseif ($rc -eq 1) { $changed = 'yes'; $reboot = 'yes'; Say '  NOTE: the system keeps this mode for the next boot (a restart may be needed)' }
        elseif ($nativeOn -or $explicitOn) {
            # 系统拒绝只换桌面分辨率时仍做下一步：它把源模式与目标模式放在同一次 SetDisplayConfig 里交，
            # 例如输出时序是 1920x1080 时要回到 3840x2160，只换桌面要求驱动把大桌面缩小输出。
            Say ('  NOTE: ' + $(if ($explicitOn) { 'target' } else { 'native' }) + ': ChangeDisplaySettingsEx refused the desktop size alone; trying the source mode and the target mode in one SetDisplayConfig')
        } else {
            Show-Modes 'after'
            # 旋转被拒多半是显示路径没有报这个角度：系统按路径的旋转支持位生成旋转后的模式。
            if ($Action -eq 'rotate') { Say '  NOTE: the system builds rotated modes from the display path: check that it reports identity and 90/180/270 (kernel log prefix disp.vidpn:)' }
            Say ("RESULT action={0} session={1} display={2} before={3} after={4}{5} changed=no failed=yes" -f $Action, $psid, $dev.Name, $before, (Get-ModeText $dev.Name), (Get-TargetField $dev.Name))
            return 1
        }
        if ($explicitOn) {
            $exp = Invoke-Explicit $dev.Name $w $h $TargetW $TargetH $TargetHz $ScaleValue
            if ($exp.Changed) { $changed = 'yes' }
            if (-not $exp.Ok) {
                Show-Modes 'after'
                Show-SavedMode $dev.Name
                Say ("RESULT action=size session={0} display={1} before={2} after={3}{4} changed={5} failed=yes" -f
                    $psid, $dev.Name, $before, (Get-ModeText $dev.Name), (Get-TargetField $dev.Name), $changed)
                return 1
            }
        } elseif ($nativeOn) {
            # 没给 -Hz 时目标的刷新率取系统刚为这个桌面分辨率选的那一档。0 与 1 是"硬件缺省"，不是频率。
            $nhz = $hz
            if ($nhz -le 0) { $cur = Get-Mode $dev.Name; if ($cur) { $nhz = $cur.Hz } }
            if ($nhz -le 1) {
                Say ("ERROR: native: no refresh rate to request for {0}: -Hz was not given and the current mode reports dmDisplayFrequency {1} (0 and 1 mean the hardware default); give -Hz" -f $dev.Name, $nhz)
                $nat = [pscustomobject]@{ Ok = $false; Changed = $false; Saved = $false }
            } else {
                $nat = Invoke-Native $dev.Name $w $h $nhz $saveOn $Interlaced.IsPresent
            }
            if ($nat.Changed) { $changed = 'yes' }
            if ($nat.Saved) { $saveCallOk = $true }
            if (-not $nat.Ok) {
                Show-Modes 'after'
                Show-SavedMode $dev.Name
                Say ("RESULT action=size session={0} display={1} before={2} after={3}{4} changed={5} failed=yes" -f
                    $psid, $dev.Name, $before, (Get-ModeText $dev.Name), (Get-TargetField $dev.Name), $changed)
                return 1
            }
        }
        Show-Modes 'after'
        if ($Action -eq 'size') { Show-SavedMode $dev.Name }
    } elseif ($Action -eq 'desktop') {
        Say ("  request: desktop {0} (the VidPn source mode and the target mode stay; SetDisplayConfig with SDC_VIRTUAL_MODE_AWARE)" -f
            $(if ($DeskW -gt 0) { "${DeskW}x${DeskH}" } else { 'off (back to the VidPn source mode size)' }))
        $dr = Invoke-Desktop $dev.Name $DeskW $DeskH
        if ($dr.Changed) { $changed = 'yes' }
        Show-Modes 'after'
        Show-CcdDesktop 'after'
        if (-not $dr.Ok) {
            Say ("RESULT action=desktop session={0} display={1} before={2} after={3}{4} changed={5} failed=yes" -f
                $psid, $dev.Name, $before, (Get-ModeText $dev.Name), (Get-TargetField $dev.Name), $changed)
            return 1
        }
    } else {
        # -Query：只读，不打 after。
        Say ("RESULT action=query session={0} display={1} mode={2} cursor={3},{4} changed=no reboot_required=no failed=no" -f
            $psid, $dev.Name, $before, $cursor.X, $cursor.Y)
        return 0
    }

    $c2 = [DispMode+POINT]::new()
    [void][DispMode]::GetCursorPos([ref]$c2)
    Say ("  cursor at {0},{1}" -f $c2.X, $c2.Y)
    Say ("RESULT action={0} session={1} display={2} before={3} after={4}{5} cursor={6},{7} changed={8} reboot_required={9} failed=no" -f
        $Action, $psid, $dev.Name, $before, (Get-ModeText $dev.Name), (Get-TargetField $dev.Name), $c2.X, $c2.Y, $changed, $reboot)
    return 0
}

# ---- 会话 1（计划任务） ----------------------------------------------------------------------------------------------
function Get-ConsoleUser {
    try { return (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { return '' }
}
function Test-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    return ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}
# 计划任务的动作是 cmd.exe：/v:on + !ERRORLEVEL! 延迟展开，否则退出码恒记 0（照 tools\x8-run1.ps1 的写法）。
# 整串外面再包一层引号：cmd 对 /c 后的串只去掉首尾各一个引号，内层的 "exe" 与 "out" 原样保留。
function Get-TaskCmdArgs([string]$Exe, [string]$ExeArgs, [string]$OutFile) {
    return "/d /v:on /c `"`"$Exe`" $ExeArgs > `"$OutFile`" 2>&1 & echo DISPLAYMODE_EXIT_!ERRORLEVEL! >> `"$OutFile`"`""
}
# 会话 1 里要用的 pwsh 路径：计划任务没有交互式的 PATH 展开，尽量用绝对路径。
function Get-PwshExe {
    try { $p = [Environment]::ProcessPath; if ($p -and (Test-Path -LiteralPath $p)) { return $p } } catch { }
    foreach ($n in @('pwsh.exe', 'powershell.exe')) { $c = Join-Path $PSHOME $n; if (Test-Path -LiteralPath $c) { return $c } }
    return 'pwsh.exe'
}
# >>> session1-principal
# 会话 1 一次性计划任务的 principal：交互登录的控制台用户，缺省以最高权限运行（RunLevel Highest）。
# 不写 RunLevel 时任务以最低权限的用户账户（LUA）运行 [网页: https://learn.microsoft.com/powershell/module/scheduledtasks/new-scheduledtaskprincipal?view=windowsserver2025-ps]：
# 子进程不带 Administrators 组，读写不了只许 SYSTEM 与 Administrators 访问的位置，例如内核日志目录 C:\rock5t\gpu\logs
# （开发板实测：capture-check.ps1 的子进程读日志时 Access ... is denied）与 gpudiag 的管理员级 Escape（返回 0xC0000022）。
# 缺省与会话 1 常驻代理（tools\board\lc\lc-agent-run.ps1 的 ensure）同为 Highest：同一份脚本经代理或经计划任务进会话 1，
# 权限相同。给 -Limited 时必须给 -Reason，写明为何要受限令牌，例如第三方应用要按控制台用户平常的样子不提升运行。
function New-Session1Principal {
    param([Parameter(Mandatory)][string]$UserId, [switch]$Limited, [string]$Reason = '')
    if ($Limited -and -not $Reason.Trim()) {
        throw 'New-Session1Principal -Limited needs -Reason: say why the session 1 child must not get the admin token'
    }
    $level = if ($Limited) { 'Limited' } else { 'Highest' }
    return New-ScheduledTaskPrincipal -UserId $UserId -LogonType Interactive -RunLevel $level
}
# <<< session1-principal
# 建一次性交互计划任务，把本脚本以 -Session1 再跑一次，收它的输出与退出码。
function Invoke-InSession1 {
    $user = Get-ConsoleUser
    if (-not $user) {
        Say 'ERROR: no console user: session 1 needs a user logged on at the board console (Linkr/RDP counts only as a console session)'
        Say '       log in at the board console, then re-run'
        Say 'RESULT: FAILED (no console user: log in at the board console, then re-run)'
        return 2
    }
    $script = $PSCommandPath
    if (-not $script) { $script = $MyInvocation.MyCommand.Path }
    $exe = Get-PwshExe
    $inner = @('-NoProfile', '-File', "`"$script`"", '-Session1')
    if ($Query) { $inner += '-Query' }
    if ($ListModes) { $inner += '-ListModes' }
    if ($Action -eq 'size') { $inner += @('-Width', $Width, '-Height', $Height); if ($Hz -gt 0) { $inner += @('-Hz', $Hz) }; if ($Native) { $inner += '-Native' }; if ($Interlaced) { $inner += '-Interlaced' }; if ($TargetW -gt 0) { $inner += @('-Target', "${TargetW}x${TargetH}@${TargetHz}", '-Scaling', $Scaling) }; if ($Save) { $inner += '-Save' } }
    if ($Action -eq 'rotate') { $inner += @('-Rotate', $Rotate) }
    if ($Action -eq 'cursor') { $inner += @('-CursorTo', $CursorTo) }
    if ($Action -eq 'desktop') { $inner += @('-Desktop', $(if ($DeskW -gt 0) { "${DeskW}x${DeskH}" } else { 'off' })) }
    if ($Display) { $inner += @('-Display', $Display) }
    $innerText = ($inner -join ' ')

    if (-not (Test-Path -LiteralPath $TempDir)) { New-Item -ItemType Directory -Force $TempDir | Out-Null }
    $stamp = Get-Date -Format 'HHmmss'
    $out = Join-Path $TempDir "display-mode-$stamp.txt"
    $taskName = "rock5t-displaymode-$stamp"
    Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
    Say ("  console user {0}: task {1} runs the script once in session 1" -f $user, $taskName)
    Say ("  command: {0} {1}" -f $exe, $innerText)

    $code = '?'
    $err = ''
    $registered = $false
    try {
        $action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument (Get-TaskCmdArgs $exe $innerText $out)
        $principal = New-Session1Principal -UserId $user
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($WaitSec + 30))
        Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
        $registered = $true
        Start-ScheduledTask -TaskName $taskName
        # 先等它进 Running（不然刚注册时读到 Ready 就直接判成功），再等它跑完。
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) {
            Start-Sleep -Milliseconds 200
            $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        }
        while ($st -eq 'Running' -and $sw.Elapsed.TotalSeconds -lt $WaitSec) {
            Start-Sleep -Milliseconds 300
            $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        }
        if ($st -eq 'Running') {
            Say ("ERROR: the session 1 task is still running after {0} s: stopped it, no result" -f $WaitSec)
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
            $err = 'still running'
        }
        # 退出码行是 cmd 的最后一句：见到它才算跑完。刚注册的那次任务可能尚未启动，多等一会儿文件。
        $waitFile = [Diagnostics.Stopwatch]::StartNew()
        while ($waitFile.Elapsed.TotalSeconds -lt 10) {
            if (Test-Path -LiteralPath $out) {
                if ((Get-Content -LiteralPath $out -Raw -ErrorAction SilentlyContinue) -match 'DISPLAYMODE_EXIT_') { break }
            }
            Start-Sleep -Milliseconds 250
        }
    } catch {
        $err = $_.Exception.Message
        Say ("ERROR: the session 1 task could not run: {0}" -f $err)
        Say '       run this from an elevated pwsh 7 as the board console user'
    } finally {
        if ($registered) {
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
            try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { Say "WARNING: could not delete the task $taskName" }
        }
    }

    $lines = @()
    if (Test-Path -LiteralPath $out) { $lines = @(Get-Content -LiteralPath $out) }
    Say '-- session 1 output --'
    foreach ($l in $lines) { if ("$l".Trim()) { Say "  $(("$l").TrimEnd())" } }
    foreach ($l in $lines) { if ($l -match '^DISPLAYMODE_EXIT_') { $code = ($l -replace '^DISPLAYMODE_EXIT_', '').Trim() } }
    Say ("  session 1 exit {0}" -f $code)
    if ($code -eq '?') {
        Say 'RESULT: FAILED (the session 1 task wrote no exit code; see the ERROR line above)'
        return 2
    }
    # 输出文件留着：上板判据要把它当证据，与内核日志一起取回电脑。
    Say ("  output kept: {0}" -f $out)
    return [int]$code
}

# ---- 主流程 ----------------------------------------------------------------------------------------------------------
$hasSize = $PSBoundParameters.ContainsKey('Width') -or $PSBoundParameters.ContainsKey('Height')
$hasRot = $PSBoundParameters.ContainsKey('Rotate')
$hasCur = $PSBoundParameters.ContainsKey('CursorTo')
$hasDesk = $PSBoundParameters.ContainsKey('Desktop')
# -Target 的互斥先判：它只与 -Width -Height 合用，其余组合写出原因，在调用任何显示函数之前退出。
$hasTarget = $PSBoundParameters.ContainsKey('Target')
if ($hasTarget) {
    if (-not $hasSize) { Fail-Usage '-Target needs -Width -Height: -Width -Height give the source mode and -Target gives the target mode' }
    if ($hasDesk) { Fail-Usage '-Target cannot be combined with -Desktop: -Desktop changes the desktop only and keeps the target mode' }
    if ($Native) { Fail-Usage '-Target cannot be combined with -Native: -Native takes the target mode from the desktop size, -Target gives it explicitly' }
    if ($Interlaced) { Fail-Usage '-Target cannot be combined with -Interlaced: the explicit form submits a progressive target mode; use -Native -Interlaced for an interlaced target' }
    if ($Save) { Fail-Usage '-Target cannot be combined with -Save: the explicit target timing is validated for this session only; saving it to the display configuration database is not done here' }
}
$forms = @($Query.IsPresent, $ListModes.IsPresent, $hasSize, $hasRot, $hasCur, $hasDesk) | Where-Object { $_ }
if (@($forms).Count -ne 1) {
    Fail-Usage 'pick exactly one of -Query, -ListModes, -Width -Height [-Hz] [-Native [-Interlaced]] [-Target <width>x<height>@<refresh rate> [-Scaling <name>]] [-Save], -Rotate, -CursorTo, -Desktop <width>x<height>|off'
}
# -Desktop 的取值：<宽>x<高>，或 off（桌面改回等于 VidPn 源模式）。$DeskW 为 0 表示 off。
$DeskW = 0
$DeskH = 0
if ($hasDesk) {
    if ($Desktop -match '^\s*(\d{1,5})\s*[xX]\s*(\d{1,5})\s*$') {
        $DeskW = [int]$Matches[1]
        $DeskH = [int]$Matches[2]
        if ($DeskW -lt 16 -or $DeskW -gt 16384 -or $DeskH -lt 16 -or $DeskH -gt 16384) {
            Fail-Usage ("-Desktop {0}x{1} is out of range (16..16384)" -f $DeskW, $DeskH)
        }
    } elseif ($Desktop -notmatch '^\s*off\s*$') {
        Fail-Usage ("-Desktop '{0}' is not <width>x<height> or off" -f $Desktop)
    }
}
# -Target 的取值：<宽>x<高>@<刷新率>。刷新率是整数，与 -Hz 同一口径；目标时序按 $StdTimings 查表或估算。
$TargetW = 0
$TargetH = 0
$TargetHz = 0
$ScaleValue = [uint32]0
if ($hasTarget) {
    if ($Target -match '^\s*(\d{1,5})\s*[xX]\s*(\d{1,5})\s*@\s*(\d{1,3})\s*$') {
        $TargetW = [int]$Matches[1]
        $TargetH = [int]$Matches[2]
        $TargetHz = [int]$Matches[3]
        if ($TargetW -lt 16 -or $TargetW -gt 16384 -or $TargetH -lt 16 -or $TargetH -gt 16384) {
            Fail-Usage ("-Target {0}x{1} is out of range (16..16384)" -f $TargetW, $TargetH)
        }
        if ($TargetHz -lt 1 -or $TargetHz -gt 240) { Fail-Usage ("-Target refresh {0} is out of range (1..240)" -f $TargetHz) }
    } else {
        Fail-Usage ("-Target '{0}' is not <width>x<height>@<refresh rate>" -f $Target)
    }
    if ($CcdScalingValues.ContainsKey($Scaling)) { $ScaleValue = $CcdScalingValues[$Scaling] }
    else { Fail-Usage ("-Scaling '{0}' is not one of identity, centered, stretched, aspect" -f $Scaling) }
} elseif ($PSBoundParameters.ContainsKey('Scaling')) {
    Fail-Usage '-Scaling only applies with -Target (it is the path scaling of the explicit target mode)'
}
if ($hasSize -and -not ($PSBoundParameters.ContainsKey('Width') -and $PSBoundParameters.ContainsKey('Height'))) {
    Fail-Usage '-Width and -Height go together'
}
if ($hasSize -and ($Width -lt 16 -or $Width -gt 16384 -or $Height -lt 16 -or $Height -gt 16384)) {
    Fail-Usage ("{0}x{1} is out of range (16..16384)" -f $Width, $Height)
}
if ($Hz -lt 0 -or $Hz -gt 240) { Fail-Usage ("-Hz {0} is out of range (0..240; 0 = let the system pick the rate)" -f $Hz) }
if ($Hz -gt 0 -and -not $hasSize) { Fail-Usage '-Hz only applies with -Width -Height' }
if ($Native -and -not $hasSize) { Fail-Usage '-Native only applies with -Width -Height' }
if ($Interlaced -and -not $Native) { Fail-Usage '-Interlaced only applies with -Native (the scan line ordering is a target mode field)' }
if ($Save -and -not $hasSize) { Fail-Usage '-Save only applies with -Width -Height (a rotation is never saved)' }
if ($hasRot -and @(0, 90, 180, 270) -notcontains $Rotate) {
    Fail-Usage ("-Rotate {0}: Windows DEVMODE has 0/90/180/270 only (dmDisplayOrientation 0..3); this driver supports the same four" -f $Rotate)
}
if ($hasCur -and $CursorTo -notmatch '^\s*-?\d+\s*,\s*-?\d+\s*$') {
    Fail-Usage ("-CursorTo '{0}' is not x,y" -f $CursorTo)
}
if ($hasCur) { $CursorTo = (($CursorTo -split ',') | ForEach-Object { "$_".Trim() }) -join ',' }

$Action = if ($Query) { 'query' } elseif ($ListModes) { 'listmodes' } elseif ($hasSize) { 'size' } elseif ($hasRot) { 'rotate' } elseif ($hasDesk) { 'desktop' } else { 'cursor' }

if ($Session1) { exit (Invoke-Work) }

# 为什么按规定顺序判：这台机器不是开发板时只允许 -Query 与 -ListModes（都只读）。改了模式或移动了光标，
# 改的是别人正在用的桌面，而且上板判据说的不是这台机器；公共自测只要 -Query 与 -ListModes 在电脑上打得出来。
$psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
$board = Test-Path -LiteralPath $BoardKey
if (-not $board) {
    Say ("NOTE: {0} is not the board (no rk3588gpu service): this session's desktop is the only one to read" -f $env:COMPUTERNAME)
    if ($Action -ne 'query' -and $Action -ne 'listmodes') {
        Say ("ERROR: {0} is not the board: only -Query and -ListModes run here (mode and cursor changes apply on the board)" -f $env:COMPUTERNAME)
        Say 'RESULT: FAILED (not the board)'
        exit 2
    }
    exit (Invoke-Work)
}
# 已经在桌面会话里（控制台窗口、或计划任务里那次）：不用再绕计划任务。
if ($psid -ne 0) {
    Say ("NOTE: already in session {0}: no scheduled task needed" -f $psid)
    exit (Invoke-Work)
}
if (-not (Test-Admin)) {
    Say 'ERROR: run display-mode.ps1 from an elevated pwsh 7 on the board (the session 1 task needs it)'
    Say 'RESULT: FAILED (not elevated)'
    exit 2
}
Say 'display-mode: mapping the call into session 1 (this shell is in session 0)'
exit (Invoke-InSession1)
