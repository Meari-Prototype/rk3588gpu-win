# screen-grab.ps1：截开发板上一块显示器的画面，存 PNG，并按 linkr-pix.py 的 solid 算法报主色与占比。
# 用途：Linkr 只接第一个口，多台虚拟屏时判据要能按显示器名截任意一块屏。
# 只读屏幕：本脚本不开窗口、不改模式、不移动光标，不往屏幕上画任何东西，因此不涉及防闪烁规则
#   （规则见 docs/testing/display-safety.md）。
# 为什么要进会话 1：合成后的桌面只属于控制台会话。ssh 落在会话 0，那里截不到桌面内容。
#   做法照 display-mode.ps1 的 Invoke-InSession1：建一次性交互计划任务，把本脚本以 -Session1 再跑一遍，
#   输出原样带回。与它的一处不同：计划任务直接跑 pwsh，不套一层命令解释器的重定向；子进程用 -Out
#   把每行输出追加进文件，结束时补一行 SCREENGRAB_EXIT_<n>，父进程读这个文件并原样打印。
#   子进程带 -WindowStyle Hidden：计划任务若开出一个控制台窗口，截图上会多一个黑框。
# 为什么要设按显示器感知 DPI：Screen.Bounds 与 Graphics.CopyFromScreen 都按进程的 DPI 感知算。
#   不是按显示器感知时，缩放不是 100% 的屏上读到的是缩放过的坐标与尺寸，截出来的区域就错。
#   SetProcessDpiAwarenessContext(-4) 是 DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2，
#   必须在第一次碰 WinForms 之前调用；调用结果与下面 CHECK 行一起用来判这次截的边界可不可信。
# 主色算法与 tools/board/linkr-pix.py 的 solid 一致：每通道除 32 量化成 8 级（0～7）拼成一个桶号，
#   取像素最多的桶（同数时取最先出现的桶，与 Counter.most_common 的顺序一致），报该桶像素逐通道的中位数；
#   share 是该桶的像素占比，near24 是与主色每通道相差都不超过 24 的像素占比。
#   两者都是 0～1 的小数，乘 100 就是 linkr-pix 印的百分比。
# 用法（板上，管理员 pwsh 7；经 ssh 也能跑）：
#   pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -List
#   pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -Display \\.\DISPLAY9 -Name vmon-gray
#   pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -Monitor "RK3588 VMon 2" -Name vmon2
#   pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -SelfTest
# 形态互斥：-List | -Display <\\.\DISPLAYn> | -Monitor <显示器名片段> | -SelfTest。-Display 与 -Monitor
#   是同一件事的两种选法，只能给一个；-Name 只与这两种截屏形态合用。
# 存盘：C:\rock5t\tmp\grab\<Name>.png。-Name 缺省是 grab-<时分秒>，同名文件直接覆盖。
# 输出（全英文）：-List 每屏两行 SCREEN 与 CHECK；截屏先打 INFO 与 CHECK，再打一行 GRAB；三种形态的末行都是 RESULT。
# 退出码：0 = 成功；1 = 找不到或不唯一的目标屏、边界与模式对不上、截屏或存盘失败、-SelfTest 核对不符；
#   2 = 会话 1 不可用（控制台没人登录、计划任务建不起来、缺管理员）；4 = 用法错误。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-SCRPT
[CmdletBinding(PositionalBinding = $false)]
param(
    [switch]$List,
    [string]$Display = '',
    [string]$Monitor = '',
    [string]$Name = '',
    [switch]$SelfTest,
    [switch]$Session1,
    [string]$OutFile = ''
)
$ErrorActionPreference = 'Stop'
$BoardKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu'
$TempDir = 'C:\rock5t\tmp'
$GrabDir = Join-Path $TempDir 'grab'
$WaitSec = 30
$Inv = [Globalization.CultureInfo]::InvariantCulture
$Utf8 = [Text.UTF8Encoding]::new($false)
$script:LogFile = $OutFile
$script:FormsReady = $false

# 走宿主输出，不进管道：本脚本的函数要返回退出码，日志行混进返回值会把判断搞乱（同 display-mode.ps1 的 Say）。
# -Session1 那次同时追加进 -Out 文件：计划任务收不到 stdout，文件是唯一的通道。
function Say([string]$s) {
    Write-Host $s
    if ($script:LogFile) { [IO.File]::AppendAllText($script:LogFile, "$s`r`n", $Utf8) }
}
# 用法错误也打 RESULT：其它出口都有这一行，缺了它时看日志的人分不清是"没跑起来"还是"参数给错"。
function Fail-Usage([string]$Why) {
    Say "ERROR: $Why"
    Say "RESULT: FAILED (usage error: $Why)"
    exit 4
}
# 占比一律四位小数、用固定的小数点：日志要与 linkr-pix 的输出对着看，不能跟着本机区域设置走。
function Num([double]$v) { $v.ToString('0.0000', $Inv) }

# ---- Win32 -----------------------------------------------------------------------------------------------------------
# 只用三个调用：枚举显示设备、读当前模式、设 DPI 感知。DEVMODEW 的字段顺序与大小同 display-mode.ps1。
if (-not ('ScreenGrabNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class ScreenGrabNative {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct DISPLAY_DEVICE {
        public int cb;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceString;
        public uint StateFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceID;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey;
    }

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

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern bool EnumDisplayDevices(string lpDevice, uint iDevNum, ref DISPLAY_DEVICE lpDisplayDevice, uint dwFlags);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern bool EnumDisplaySettings(string lpszDeviceName, int iModeNum, ref DEVMODE lpDevMode);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);

    public static DISPLAY_DEVICE NewDisplayDevice() {
        DISPLAY_DEVICE dd = new DISPLAY_DEVICE();
        dd.cb = Marshal.SizeOf(typeof(DISPLAY_DEVICE));
        return dd;
    }

    public static DEVMODE NewDevMode() {
        DEVMODE dm = new DEVMODE();
        dm.dmSize = (ushort)Marshal.SizeOf(typeof(DEVMODE));
        dm.dmDeviceName = "";
        dm.dmFormName = "";
        return dm;
    }
}
'@
}

# ---- 主色统计 -------------------------------------------------------------------------------------------------------
# 逐像素在 PowerShell 里跑 200 万个像素太慢（分钟级），放进编译过的代码里跑一次，几十毫秒。
# 输入是 Format32bppRgb 位图的 LockBits 缓冲（BGRA 顺序，第四个字节不用，每行 Stride 字节），不依赖 System.Drawing。
if (-not ('ScreenGrabStats' -as [type])) {
    Add-Type -TypeDefinition @'
using System;

public static class ScreenGrabStats {
    // 返回 { 主色 R, G, B, 主色桶像素数, 每通道差 <= 24 的像素数, 总像素数 }。算法同 linkr-pix.py 的 solid。
    public static long[] Analyze(byte[] Px, int Width, int Height, int Stride) {
        long[] cnt = new long[512];
        long[] first = new long[512];
        // 每个桶存三张 256 格直方图，用来取该桶逐通道的中位数（numpy.median 也是逐通道算的）
        int[] hist = new int[512 * 3 * 256];
        long seq = 0;
        for (int y = 0; y < Height; y++) {
            int row = y * Stride;
            for (int x = 0; x < Width; x++) {
                int i = row + x * 4;
                int b = Px[i], g = Px[i + 1], r = Px[i + 2];
                int key = (r >> 5) * 64 + (g >> 5) * 8 + (b >> 5);
                if (cnt[key] == 0) first[key] = seq;
                cnt[key]++;
                hist[key * 768 + r]++;
                hist[key * 768 + 256 + g]++;
                hist[key * 768 + 512 + b]++;
                seq++;
            }
        }
        // 同数时取最先出现的桶：Counter.most_common 对同数的项按插入顺序（即首次出现的顺序）返回
        int best = 0;
        long bestCount = 0;
        long bestFirst = long.MaxValue;
        for (int k = 0; k < 512; k++) {
            if (cnt[k] == 0) continue;
            if (cnt[k] > bestCount || (cnt[k] == bestCount && first[k] < bestFirst)) {
                best = k;
                bestCount = cnt[k];
                bestFirst = first[k];
            }
        }
        long dr = Median(hist, best * 768, bestCount);
        long dg = Median(hist, best * 768 + 256, bestCount);
        long db = Median(hist, best * 768 + 512, bestCount);
        long near = 0;
        for (int y = 0; y < Height; y++) {
            int row = y * Stride;
            for (int x = 0; x < Width; x++) {
                int i = row + x * 4;
                long db2 = Math.Abs((long)Px[i] - db);
                long dg2 = Math.Abs((long)Px[i + 1] - dg);
                long dr2 = Math.Abs((long)Px[i + 2] - dr);
                long m = dr2 > dg2 ? dr2 : dg2;
                if (db2 > m) m = db2;
                if (m <= 24) near++;
            }
        }
        return new long[] { dr, dg, db, bestCount, near, (long)Width * Height };
    }

    // 中位数按 numpy.median 的取法：奇数个取正中；偶数个取中间两个的平均值，再截断成整数。
    private static long Median(int[] Hist, int Offset, long Count) {
        if (Count <= 0) return 0;
        if (Count % 2 == 1) return Kth(Hist, Offset, Count / 2 + 1);
        long a = Kth(Hist, Offset, Count / 2);
        long b = Kth(Hist, Offset, Count / 2 + 1);
        return (a + b) / 2;
    }

    // 第 Rank 个（从 1 数）的值：走累加，停在累计数覆盖到这个名次的那一格。
    private static long Kth(int[] Hist, int Offset, long Rank) {
        long acc = 0;
        for (int v = 0; v < 256; v++) {
            acc += Hist[Offset + v];
            if (acc >= Rank) return v;
        }
        return 255;
    }
}
'@
}

# 已经设过（宿主设过或清单设过）时返回 FALSE、错误 5（拒绝访问）：那就保持原状，记下来供 CHECK 判读。
$script:DpiOk = $false
$script:DpiErr = 0
try {
    $script:DpiOk = [ScreenGrabNative]::SetProcessDpiAwarenessContext([IntPtr](-4))
    if (-not $script:DpiOk) { $script:DpiErr = [Runtime.InteropServices.Marshal]::GetLastWin32Error() }
} catch { $script:DpiErr = -1 }

function Initialize-Forms {
    if ($script:FormsReady) { return }
    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Drawing
    $script:FormsReady = $true
}

# ---- 屏幕枚举 -------------------------------------------------------------------------------------------------------
# ENUM_CURRENT_SETTINGS：注册表里的模式（ENUM_REGISTRY_SETTINGS）不是屏幕上正在用的。
function Get-Mode([string]$Name) {
    $dm = [ScreenGrabNative]::NewDevMode()
    if (-not [ScreenGrabNative]::EnumDisplaySettings($Name, -1, [ref]$dm)) { return $null }
    [pscustomobject]@{
        W = [int]$dm.dmPelsWidth; H = [int]$dm.dmPelsHeight; Hz = [int]$dm.dmDisplayFrequency
        Orient = [int]$dm.dmDisplayOrientation; X = $dm.dmPositionX; Y = $dm.dmPositionY
    }
}
# 接在桌面上的适配器：镜像驱动（0x8）不是真屏，没接桌面（0x1）的截不到，两种都跳过（同 display-mode.ps1 的枚举显示设备）。
# 每块屏带三样东西：适配器设备名、显示器名（EnumDisplayDevices 的第二层）、屏幕边界（WinForms 的 Screen）。
# 第一个参数必须是真 NULL：PowerShell 把 $null 转成空串再传给 string 参数，user32 收到 L"" 就回 FALSE。
function Get-Screens {
    Initialize-Forms
    $bounds = @{}
    foreach ($s in [System.Windows.Forms.Screen]::AllScreens) { $bounds[$s.DeviceName] = $s }
    $list = @()
    $i = 0
    while ($true) {
        $dd = [ScreenGrabNative]::NewDisplayDevice()
        if (-not [ScreenGrabNative]::EnumDisplayDevices([NullString]::Value, $i, [ref]$dd, 0)) { break }
        $i++
        if (($dd.StateFlags -band 0x8) -ne 0) { continue }
        if (($dd.StateFlags -band 0x1) -eq 0) { continue }
        $mon = [ScreenGrabNative]::NewDisplayDevice()
        $monitor = ''
        if ([ScreenGrabNative]::EnumDisplayDevices($dd.DeviceName, 0, [ref]$mon, 0)) { $monitor = $mon.DeviceString }
        $mode = Get-Mode $dd.DeviceName
        $scr = $null
        if ($bounds.ContainsKey($dd.DeviceName)) { $scr = $bounds[$dd.DeviceName] }
        # WinForms 没列出这块屏时按当前模式的位置与宽高当边界，并在 CHECK 里单独说明来源。
        $rect = if ($scr) { $scr.Bounds } elseif ($mode) { [System.Drawing.Rectangle]::new($mode.X, $mode.Y, $mode.W, $mode.H) } else { $null }
        $list += [pscustomobject]@{
            Name = $dd.DeviceName
            Monitor = $monitor
            Mode = $mode
            Primary = if ($scr) { [bool]$scr.Primary } else { (($dd.StateFlags -band 0x4) -ne 0) }
            Bounds = $rect
            FromScreen = [bool]$scr
        }
    }
    return , $list
}
# 边界与当前模式应当是同一个矩形。旋转 90/270 时桌面宽高是模式宽高对换，按对换比。
# 对不上说明这次读到的坐标不是物理像素（DPI 感知没生效）或系统正在改拓扑，两种都不该拿来当判据。
function Test-BoundsMatch($Screen) {
    if (-not $Screen.Bounds -or -not $Screen.Mode) { return $false }
    $mw = $Screen.Mode.W
    $mh = $Screen.Mode.H
    if ($Screen.Mode.Orient -eq 1 -or $Screen.Mode.Orient -eq 3) { $t = $mw; $mw = $mh; $mh = $t }
    $b = $Screen.Bounds
    return ($b.Width -eq $mw -and $b.Height -eq $mh -and $b.X -eq $Screen.Mode.X -and $b.Y -eq $Screen.Mode.Y)
}
function Format-Check($Screen) {
    $b = $Screen.Bounds
    $m = $Screen.Mode
    $modeText = if ($m) { "{0}x{1}@{2} orient={3}" -f $m.W, $m.H, $m.Hz, $m.Orient } else { 'unreadable' }
    $boundsText = if ($b) { "({0},{1}) {2}x{3}" -f $b.X, $b.Y, $b.Width, $b.Height } else { 'unreadable' }
    $src = if ($Screen.FromScreen) { 'screen' } else { 'mode' }
    "CHECK {0} bounds={1} (from {2}) mode={3} match={4}" -f $Screen.Name, $boundsText, $src, $modeText, $(if (Test-BoundsMatch $Screen) { 'yes' } else { 'no' })
}
function Show-Screens {
    $all = Get-Screens
    if (-not $all.Count) {
        Say 'ERROR: no display is attached to the desktop in this session'
        Say 'RESULT: FAILED (no attached display in this session)'
        return $false
    }
    foreach ($s in $all) {
        $b = $s.Bounds
        if (-not $b) {
            Say ("SCREEN {0} primary={1} bounds=unreadable monitor='{2}'" -f $s.Name, [int]$s.Primary, $s.Monitor)
            Say (Format-Check $s)
            continue
        }
        Say ("SCREEN {0} primary={1} bounds=({2},{3}) {4}x{5} monitor='{6}'" -f $s.Name, [int]$s.Primary, $b.X, $b.Y, $b.Width, $b.Height, $s.Monitor)
        Say (Format-Check $s)
    }
    Say 'RESULT: OK'; return $true
}

# ---- 截屏 -----------------------------------------------------------------------------------------------------------
# 按适配器下的显示器名找屏：名字是片段、不分大小写。命中 0 块或多块都算失败，不猜。
function Find-Screen($All) {
    if ($Display) {
        foreach ($s in $All) { if ($s.Name -eq $Display) { return @{ Screen = $s; Error = ''; Hint = '' } } }
        return @{ Screen = $null; Error = "$Display is not attached to the desktop in this session"; Hint = '' }
    }
    $hits = @($All | Where-Object { $_.Monitor -and $_.Monitor.IndexOf($Monitor, [StringComparison]::OrdinalIgnoreCase) -ge 0 })
    if ($hits.Count -eq 1) { return @{ Screen = $hits[0]; Error = ''; Hint = '' } }
    if ($hits.Count -eq 0) {
        return @{ Screen = $null; Error = "monitor '$Monitor' is not attached to the desktop in this session"; Hint = '' }
    }
    $names = ($hits | ForEach-Object { $_.Name }) -join ', '
    return @{
        Screen = $null
        Error = ("monitor '{0}' matches {1} displays: {2}" -f $Monitor, $hits.Count, $names)
        Hint = '-Monitor takes a fragment: give a longer one so exactly one display matches'
    }
}
# 主色与占比：LockBits 取缓冲，交给编译过的代码统计。返回主色三元组与两个占比。
function Get-PixelStats($Bmp) {
    $rect = [System.Drawing.Rectangle]::new(0, 0, $Bmp.Width, $Bmp.Height)
    $data = $Bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppRgb)
    try {
        $stride = $data.Stride
        if ($stride -le 0) { throw "unexpected bitmap stride $stride" }
        $len = $stride * $Bmp.Height
        $buf = [byte[]]::new($len)
        [Runtime.InteropServices.Marshal]::Copy($data.Scan0, $buf, 0, $len)
    } finally {
        $Bmp.UnlockBits($data)
    }
    $r = [ScreenGrabStats]::Analyze($buf, $Bmp.Width, $Bmp.Height, $stride)
    [pscustomobject]@{
        R = $r[0]; G = $r[1]; B = $r[2]
        Share = [double]$r[3] / [double]$r[5]
        Near = [double]$r[4] / [double]$r[5]
    }
}
function Invoke-Grab {
    $psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
    Say ("INFO session={0} dpi={1}" -f $psid, $(if ($script:DpiOk) { 'per-monitor-v2' } else { "unchanged (error $script:DpiErr)" }))
    $all = Get-Screens
    if (-not $all.Count) {
        Say 'ERROR: no display is attached to the desktop in this session'
        Say 'RESULT: FAILED (no attached display in this session)'
        return 1
    }
    $found = Find-Screen $all
    $scr = $found.Screen
    if (-not $scr) {
        Say ("ERROR: {0}" -f $found.Error)
        if ($found.Hint) { Say ("       {0}" -f $found.Hint) }
        Say '       -List shows the attached displays and their monitor names'
        Say 'RESULT: FAILED (display not found or not unique)'
        return 1
    }
    Say (Format-Check $scr)
    $b = $scr.Bounds
    if (-not $b -or $b.Width -le 0 -or $b.Height -le 0) {
        Say ("ERROR: screen bounds of {0} are unreadable" -f $scr.Name)
        Say 'RESULT: FAILED (screen bounds unreadable)'
        return 1
    }
    # 边界与模式对不上时不截：多半是 DPI 感知没生效，截出来的是缩放过的区域，报出来的主色会把人引错。
    if (-not (Test-BoundsMatch $scr)) {
        Say ("ERROR: bounds and mode disagree for {0}: the capture would not be the whole screen" -f $scr.Name)
        Say '       check that nothing changed the display topology, then re-run'
        Say 'RESULT: FAILED (screen bounds do not match the display mode)'
        return 1
    }
    $bmp = $null
    try {
        # 用 32bppRgb 而不是 32bppArgb：截屏不写 alpha，Argb 位图存成 PNG 会整幅透明。
        $bmp = [System.Drawing.Bitmap]::new($b.Width, $b.Height, [System.Drawing.Imaging.PixelFormat]::Format32bppRgb)
    } catch {
        Say ("ERROR: cannot allocate a {0}x{1} bitmap: {2}" -f $b.Width, $b.Height, $_.Exception.Message)
        Say 'RESULT: FAILED (bitmap allocation)'
        return 1
    }
    try {
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        try {
            $g.CopyFromScreen($b.X, $b.Y, 0, 0, [System.Drawing.Size]::new($b.Width, $b.Height), [System.Drawing.CopyPixelOperation]::SourceCopy)
        } finally {
            $g.Dispose()
        }
        $stats = Get-PixelStats $bmp
        if (-not (Test-Path -LiteralPath $GrabDir)) { New-Item -ItemType Directory -Force $GrabDir | Out-Null }
        $file = Join-Path $GrabDir "$Name.png"
        $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    } catch {
        Say ("ERROR: capture or save failed for {0}: {1}" -f $scr.Name, $_.Exception.Message)
        Say 'RESULT: FAILED (capture or save)'
        return 1
    } finally {
        if ($bmp) { $bmp.Dispose() }
    }
    Say ("GRAB {0} {1}x{2} file={3} top=({4},{5},{6}) share={7} near24={8}" -f
        $scr.Name, $b.Width, $b.Height, $file, $stats.R, $stats.G, $stats.B, (Num $stats.Share), (Num $stats.Near))
    Say 'RESULT: OK'
    return 0
}

# ---- 自测 -----------------------------------------------------------------------------------------------------------
# 在内存里造 64x64 的位图核对主色与两个占比，不截屏、不碰窗口站，所以在任何机器上都能跑。
# 三个用例分别查：纯色的整屏占比、两色的桶选择与占比、同桶内取中位数（两值各一半时取平均并截断）。
function Test-Case([string]$Tag, $Bmp, [int]$R, [int]$G, [int]$B, [double]$Share, [double]$Near) {
    $st = Get-PixelStats $Bmp
    $ok = ($st.R -eq $R -and $st.G -eq $G -and $st.B -eq $B -and [Math]::Abs($st.Share - $Share) -lt 0.0001 -and [Math]::Abs($st.Near - $Near) -lt 0.0001)
    Say ("SELFTEST {0}: top=({1},{2},{3}) share={4} near24={5} expect-top=({6},{7},{8}) expect-share={9} expect-near24={10} pass={11}" -f
        $Tag, $st.R, $st.G, $st.B, (Num $st.Share), (Num $st.Near), $R, $G, $B, (Num $Share), (Num $Near), $(if ($ok) { 'yes' } else { 'no' }))
    return $ok
}
function New-TestBitmap([int]$Side, [System.Drawing.Color]$Top, [int]$TopRows, [System.Drawing.Color]$Bottom) {
    $bmp = [System.Drawing.Bitmap]::new($Side, $Side, [System.Drawing.Imaging.PixelFormat]::Format32bppRgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    try {
        $g.FillRectangle(([System.Drawing.SolidBrush]::new($Top)), 0, 0, $Side, $TopRows)
        if ($TopRows -lt $Side) {
            $g.FillRectangle(([System.Drawing.SolidBrush]::new($Bottom)), 0, $TopRows, $Side, $Side - $TopRows)
        }
    } finally {
        $g.Dispose()
    }
    return $bmp
}
function Invoke-SelfTest {
    Initialize-Forms
    $ok = $true
    $side = 64
    # 1. 纯色 128,128,128：主色就是它，share 与 near24 都是 1
    $bmp = New-TestBitmap $side ([System.Drawing.Color]::FromArgb(128, 128, 128)) $side ([System.Drawing.Color]::Black)
    try { $ok = (Test-Case 'solid' $bmp 128 128 128 1.0 1.0) -and $ok } finally { $bmp.Dispose() }
    # 2. 3/4 是 200,30,40、1/4 是 20,40,200：主色取像素多的桶，两个占比都是 0.75
    $bmp = New-TestBitmap $side ([System.Drawing.Color]::FromArgb(200, 30, 40)) 48 ([System.Drawing.Color]::FromArgb(20, 40, 200))
    try { $ok = (Test-Case 'two-color' $bmp 200 30 40 0.75 0.75) -and $ok } finally { $bmp.Dispose() }
    # 3. 一半 100、一半 118：两值落在同一个桶（都是 3），中位数取中间两个的平均，主色是 109
    $bmp = New-TestBitmap $side ([System.Drawing.Color]::FromArgb(100, 100, 100)) 32 ([System.Drawing.Color]::FromArgb(118, 118, 118))
    try { $ok = (Test-Case 'bucket-median' $bmp 109 109 109 1.0 1.0) -and $ok } finally { $bmp.Dispose() }
    if (-not $ok) {
        Say 'RESULT: FAILED (self test mismatch)'
        return 1
    }
    Say 'RESULT: OK'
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
# 计划任务没有交互式的 PATH 展开，尽量用绝对路径（同 display-mode.ps1 的取 pwsh 绝对路径）。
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
# 建一次性交互计划任务，把本脚本以 -Session1 再跑一次，读它写的输出文件并原样打印。
function Invoke-InSession1 {
    $user = Get-ConsoleUser
    if (-not $user) {
        Say 'ERROR: no console user: session 1 needs a user logged on at the board console (Linkr/RDP counts only as a console session)'
        Say '       log in at the board console, then re-run'
        Say 'RESULT: FAILED (no console user: log in at the board console, then re-run)'
        return 2
    }
    $scriptPath = $PSCommandPath
    if (-not $scriptPath) { $scriptPath = $MyInvocation.MyCommand.Path }
    $exe = Get-PwshExe
    if (-not (Test-Path -LiteralPath $TempDir)) { New-Item -ItemType Directory -Force $TempDir | Out-Null }
    $stamp = Get-Date -Format 'HHmmss'
    $out = Join-Path $TempDir "screen-grab-$stamp.txt"
    $taskName = "rock5t-screengrab-$stamp"
    $inner = @('-NoProfile', '-WindowStyle', 'Hidden', '-File', "`"$scriptPath`"", '-Session1', '-Out', "`"$out`"")
    if ($List) { $inner += '-List' }
    if ($Display) { $inner += @('-Display', "`"$Display`"") }
    if ($Monitor) { $inner += @('-Monitor', "`"$Monitor`"") }
    if ($Name) { $inner += @('-Name', "`"$Name`"") }
    $innerText = ($inner -join ' ')
    Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
    Say ("  console user {0}: task {1} runs the script once in session 1" -f $user, $taskName)
    Say ("  command: {0} {1}" -f $exe, $innerText)

    $code = '?'
    $registered = $false
    try {
        $action = New-ScheduledTaskAction -Execute $exe -Argument $innerText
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
        }
        # 退出码行是子进程的最后一句：见到它才算跑完。刚注册那次可能还没起来，多等一会儿文件。
        $waitFile = [Diagnostics.Stopwatch]::StartNew()
        while ($waitFile.Elapsed.TotalSeconds -lt 10) {
            if (Test-Path -LiteralPath $out) {
                if ((Get-Content -LiteralPath $out -Raw -ErrorAction SilentlyContinue) -match 'SCREENGRAB_EXIT_') { break }
            }
            Start-Sleep -Milliseconds 250
        }
    } catch {
        Say ("ERROR: the session 1 task could not run: {0}" -f $_.Exception.Message)
        Say '       run this from an elevated pwsh 7 as the board console user'
    } finally {
        if ($registered) {
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
            try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { Say "WARNING: could not delete the task $taskName" }
        }
    }

    $lines = @()
    if (Test-Path -LiteralPath $out) { $lines = @(Get-Content -LiteralPath $out) }
    foreach ($l in $lines) { if ($l -match '^SCREENGRAB_EXIT_') { $code = ($l -replace '^SCREENGRAB_EXIT_', '').Trim() } }
    # 收尾两行排在子进程输出之前：末行留给子进程打的 RESULT，判据按末行读。
    Say ("  session 1 exit {0}" -f $code)
    # 输出文件留着：上板判据要把它当证据，和内核日志一起取回电脑。
    if (Test-Path -LiteralPath $out) { Say ("  output kept: {0}" -f $out) }
    Say '-- session 1 output --'
    foreach ($l in $lines) {
        if (-not "$l".Trim()) { continue }
        if ("$l" -match '^SCREENGRAB_EXIT_') { continue }
        Say "  $(("$l").TrimEnd())"
    }
    if ($code -eq '?') {
        Say 'RESULT: FAILED (the session 1 task wrote no exit code; see the ERROR line above)'
        return 2
    }
    return [int]$code
}

# ---- 主流程 ---------------------------------------------------------------------------------------------------------
$hasGrab = [bool]($Display -or $Monitor)
$forms = @($List.IsPresent, $hasGrab, $SelfTest.IsPresent) | Where-Object { $_ }
if (@($forms).Count -ne 1) { Fail-Usage 'pick exactly one of -List, -Display, -Monitor, -SelfTest' }
if ($Display -and $Monitor) { Fail-Usage '-Display and -Monitor pick the same screen two ways: give one' }
if ($Name -and -not $hasGrab) { Fail-Usage '-Name only applies when grabbing (-Display or -Monitor)' }
if ($Display) {
    if ($Display -notlike '\\.\*') { $Display = '\\.\' + $Display }
    if ($Display -notmatch '^\\\\\.\\DISPLAY\d+$') { Fail-Usage ("-Display '{0}' is not \\.\DISPLAYn" -f $Display) }
}
if ($Monitor) { $Monitor = $Monitor.Trim() }
if ($Monitor -eq '' -and $hasGrab -and -not $Display) { Fail-Usage '-Monitor needs a display name fragment' }
if ($hasGrab -and -not $Name) { $Name = 'grab-' + (Get-Date -Format 'HHmmss') }
if ($Name -and $Name -notmatch '^[A-Za-z0-9._-]{1,64}$') {
    Fail-Usage ("-Name '{0}' is not a plain file name (letters, digits, dot, dash, underscore; no directories)" -f $Name)
}

# -SelfTest 只在内存里造图，与窗口站和会话无关，任何机器上都直接在本地跑。
if ($SelfTest) { exit (Invoke-SelfTest) }

if ($Session1) {
    $rc = if ($List) { if (Show-Screens) { 0 } else { 1 } } else { Invoke-Grab }
    if ($script:LogFile) { [IO.File]::AppendAllText($script:LogFile, "SCREENGRAB_EXIT_$rc`r`n", $Utf8) }
    exit $rc
}

# 电脑上（没有 rk3588gpu 服务）读的就是当前桌面的屏幕，不要再绕计划任务。
$psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
$board = Test-Path -LiteralPath $BoardKey
if (-not $board) {
    Say ("NOTE: {0} is not the board (no rk3588gpu service): the local desktop is the only one to read" -f $env:COMPUTERNAME)
} elseif ($psid -ne 0) {
    # 已经在桌面会话里（控制台窗口、或计划任务里那次）：不用再绕计划任务。
    Say ("NOTE: already in session {0}: no scheduled task needed" -f $psid)
} else {
    if (-not (Test-Admin)) {
        Say 'ERROR: run screen-grab.ps1 from an elevated pwsh 7 on the board (the session 1 task needs it)'
        Say 'RESULT: FAILED (not elevated)'
        exit 2
    }
    Say 'screen-grab: mapping the call into session 1 (this shell is in session 0)'
    exit (Invoke-InSession1)
}

if ($List) { exit $(if (Show-Screens) { 0 } else { 1 }) }
exit (Invoke-Grab)
