# cpu-affinity.ps1：PowerShell 侧混合大小核（P/E-core）拓扑探测与进程级亲和性 / HighQoS 设置。
# 用法：
#   . (Join-Path <仓库根> 'tools\lib\cpu-affinity.ps1')
#   $topo = Get-GpuWinCpuTopology
#   Set-GpuWinCpuPolicy 'all'        # 编译类：全核 + HighQoS（禁用 Windows 11 EcoQoS 节流）
#   Set-GpuWinCpuPolicy 'pcore'      # 测试/配置类：仅大核 + HighQoS（避免小核拖尾）
#   Set-GpuWinCpuPolicy 'pcore' $pid # 指定子进程 PID
# 环境变量 GPUWIN_CPU_POLICY=off|pcore|pcore-phys|all|ecore 可全局覆盖。不改注册表或电源方案。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

if (-not ('GpuWinCpuNative' -as [type])) {
  try {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

public static class GpuWinCpuNative {
    [StructLayout(LayoutKind.Sequential)]
    private struct SYSTEM_CPU_SET_INFORMATION {
        public uint Size;
        public uint Type;
        public uint Id;
        public ushort Group;
        public byte LogicalProcessorIndex;
        public byte CoreIndex;
        public byte LastLevelCacheIndex;
        public byte NumaNodeIndex;
        public byte EfficiencyClass;
        public byte AllFlags;
        public byte SchedulingClass;
        public ushort Reserved;
        public ulong AllocationTag;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PROCESS_POWER_THROTTLING_STATE {
        public uint Version;
        public uint ControlMask;
        public uint StateMask;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetSystemCpuSetInformation(IntPtr Info, uint BufferLength, out uint ReturnedLength, IntPtr Process, uint Flags);
    [DllImport("kernel32.dll")]
    private static extern IntPtr GetCurrentProcess();
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr OpenProcess(uint Access, bool Inherit, uint Pid);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CloseHandle(IntPtr Handle);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetProcessAffinityMask(IntPtr Handle, out UIntPtr ProcMask, out UIntPtr SysMask);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetProcessAffinityMask(IntPtr Handle, UIntPtr Mask);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetProcessInformation(IntPtr Handle, int InfoClass, ref PROCESS_POWER_THROTTLING_STATE State, uint Size);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetPriorityClass(IntPtr Handle, uint PriorityClass);

    public sealed class Topo {
        public int Logical;
        public int Physical;
        public bool Hybrid;
        public int PCores;
        public int PLogical;
        public int ECores;
        public int ELogical;
        public ulong PMask;
        public ulong PPhysMask;
        public ulong EMask;
        public ulong AllMask;
    }

    private static Topo _cached;

    public static Topo Detect() {
        if (_cached != null) return _cached;
        uint len = 0;
        GetSystemCpuSetInformation(IntPtr.Zero, 0, out len, IntPtr.Zero, 0);
        if (len == 0) {
            int n = Math.Max(1, Environment.ProcessorCount);
            _cached = new Topo { Logical = n, Physical = Math.Max(1, n >= 4 ? n / 2 : n), PCores = Math.Max(1, n >= 4 ? n / 2 : n), PLogical = n };
            return _cached;
        }
        IntPtr buf = Marshal.AllocHGlobal((int)len);
        try {
            if (!GetSystemCpuSetInformation(buf, len, out len, IntPtr.Zero, 0)) {
                int n = Math.Max(1, Environment.ProcessorCount);
                _cached = new Topo { Logical = n, Physical = Math.Max(1, n >= 4 ? n / 2 : n), PCores = Math.Max(1, n >= 4 ? n / 2 : n), PLogical = n };
                return _cached;
            }
            var rows = new List<Tuple<int, int, int, int>>();
            int off = 0;
            int minSz = Marshal.SizeOf<SYSTEM_CPU_SET_INFORMATION>();
            while (off + 20 <= len) {
                uint sz = (uint)Marshal.ReadInt32(buf, off);
                if (sz < 20 || off + sz > len) break;
                uint tp = (uint)Marshal.ReadInt32(buf, off + 4);
                if (tp == 0 && sz >= minSz) {
                    var st = Marshal.PtrToStructure<SYSTEM_CPU_SET_INFORMATION>(IntPtr.Add(buf, off));
                    rows.Add(Tuple.Create((int)st.Group, (int)st.LogicalProcessorIndex, (int)st.CoreIndex, (int)st.EfficiencyClass));
                }
                off += (int)sz;
            }
            if (rows.Count == 0) {
                int n = Math.Max(1, Environment.ProcessorCount);
                _cached = new Topo { Logical = n, Physical = Math.Max(1, n >= 4 ? n / 2 : n), PCores = Math.Max(1, n >= 4 ? n / 2 : n), PLogical = n };
                return _cached;
            }
            bool multi = false;
            int firstGrp = rows[0].Item1;
            int maxEff = 0;
            var effSet = new HashSet<int>();
            var allCores = new HashSet<long>();
            foreach (var r in rows) {
                if (r.Item1 != firstGrp || r.Item2 >= 64) multi = true;
                if (r.Item4 > maxEff) maxEff = r.Item4;
                effSet.Add(r.Item4);
                allCores.Add(((long)r.Item1 << 16) | (uint)r.Item3);
            }
            ulong sysMask = 0;
            if (!multi) {
                UIntPtr pm, sm;
                if (GetProcessAffinityMask(GetCurrentProcess(), out pm, out sm)) sysMask = sm.ToUInt64();
            }
            bool hybrid = effSet.Count > 1;
            ulong allM = 0, pM = 0, pPm = 0, eM = 0;
            var pPhys = new Dictionary<long, int>();
            var eCores = new HashSet<long>();
            int pLog = 0, eLog = 0;
            rows.Sort((a, b) => a.Item2.CompareTo(b.Item2));
            foreach (var r in rows) {
                long ck = ((long)r.Item1 << 16) | (uint)r.Item3;
                ulong bit = multi ? 0UL : (1UL << r.Item2);
                allM |= bit;
                if (r.Item4 == maxEff) {
                    pLog++;
                    pM |= bit;
                    if (!pPhys.ContainsKey(ck)) { pPhys[ck] = r.Item2; pPm |= bit; }
                } else {
                    eLog++;
                    eM |= bit;
                    eCores.Add(ck);
                }
            }
            if (sysMask != 0) {
                allM &= sysMask; pM &= sysMask; pPm &= sysMask; eM &= sysMask;
            }
            _cached = new Topo {
                Logical = rows.Count, Physical = allCores.Count, Hybrid = hybrid,
                PCores = pPhys.Count, PLogical = pLog, ECores = eCores.Count, ELogical = eLog,
                PMask = pM, PPhysMask = pPm, EMask = hybrid ? eM : allM, AllMask = allM
            };
            return _cached;
        } finally {
            Marshal.FreeHGlobal(buf);
        }
    }

    public static bool Apply(string policy, int pid) {
        if (string.IsNullOrEmpty(policy) || policy == "off") return false;
        var t = Detect();
        ulong mask = 0;
        if (policy == "pcore") mask = t.Hybrid ? t.PMask : t.AllMask;
        else if (policy == "pcore-phys") mask = t.PPhysMask;
        else if (policy == "ecore") mask = t.Hybrid ? t.EMask : t.AllMask;
        else if (policy == "all") mask = t.AllMask;
        else return false;

        IntPtr h = (pid <= 0) ? GetCurrentProcess() : OpenProcess(0x0200 | 0x1000, false, (uint)pid);
        if (h == IntPtr.Zero) return false;
        bool ok = false;
        try {
            if (mask != 0 && SetProcessAffinityMask(h, new UIntPtr(mask))) ok = true;
            if (policy == "ecore") {
                if (SetPriorityClass(h, 0x00004000)) ok = true;
            } else {
                var st = new PROCESS_POWER_THROTTLING_STATE { Version = 1, ControlMask = 1, StateMask = 0 };
                if (SetProcessInformation(h, 4, ref st, (uint)Marshal.SizeOf<PROCESS_POWER_THROTTLING_STATE>())) ok = true;
            }
            return ok;
        } finally {
            if (pid > 0) CloseHandle(h);
        }
    }
}
'@ -ErrorAction SilentlyContinue
  } catch {
    # 某些受限环境下编译 C# 失败时静默退化为无操作
  }
}

function Get-GpuWinCpuTopology {
  if ('GpuWinCpuNative' -as [type]) {
    try { return [GpuWinCpuNative]::Detect() } catch { }
  }
  $n = [Math]::Max(1, [Environment]::ProcessorCount)
  $p = [Math]::Max(1, $(if ($n -ge 4) { [int]($n / 2) } else { $n }))
  [pscustomobject]@{
    Logical = $n; Physical = $p; Hybrid = $false
    PCores = $p; PLogical = $n; ECores = 0; ELogical = 0
    PMask = 0UL; PPhysMask = 0UL; EMask = 0UL; AllMask = 0UL
  }
}

function Resolve-GpuWinCpuPolicy([string]$Requested = 'pcore') {
  $ov = "$($env:GPUWIN_CPU_POLICY)".Trim().ToLowerInvariant()
  if ($ov -in @('0', 'off', 'false', 'no', 'none')) { return 'off' }
  if ($ov -in @('pcore', 'pcore-phys', 'all', 'ecore')) { return $ov }
  $req = "$Requested".Trim().ToLowerInvariant()
  if ($req -in @('pcore', 'pcore-phys', 'all', 'ecore')) { return $req }
  return 'off'
}

function Set-GpuWinCpuPolicy {
  param(
    [string]$Policy = 'pcore',
    [int]$ProcessId = 0
  )
  $eff = Resolve-GpuWinCpuPolicy $Policy
  if ($eff -eq 'off' -or -not ('GpuWinCpuNative' -as [type])) { return $false }
  try { return [GpuWinCpuNative]::Apply($eff, $ProcessId) } catch { return $false }
}

function Get-GpuWinCompileJobs([int]$ActiveBuilds = 1) {
  $t = Get-GpuWinCpuTopology
  $tot = [Math]::Max(1, [int]$t.Logical)
  $k = [Math]::Max(1, $ActiveBuilds)
  if ($k -eq 1) { return $(if ($tot -ge 12) { [Math]::Max(2, $tot - 2) } else { $tot }) }
  return [Math]::Max(2, [int][Math]::Ceiling($tot / [double]$k) + 1)
}
