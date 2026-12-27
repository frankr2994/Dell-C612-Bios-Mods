## Short Windows cross-check. Does not read/write MSRs or change system power settings.
[CmdletBinding()]
param([ValidateSet('unknown','30','31','32')][string]$Profile = 'unknown',
      [ValidateRange(1,16)][int[]]$CoreCounts = @(16),
      [ValidateRange(1,3)][int]$Runs = 2,
      [ValidateRange(1,16)][int]$ExpectedCores = 16)
$ErrorActionPreference = 'Stop'
if (!$CoreCounts.Count -or @($CoreCounts | Sort-Object -Unique).Count -ne $CoreCounts.Count -or
    ($CoreCounts | Where-Object { $_ -gt $ExpectedCores })) {
  throw 'Choose distinct worker counts between 1 and ExpectedCores'
}
$logicalCount = 2 * $ExpectedCores
$cpu = @(Get-CimInstance Win32_Processor)
$board = Get-CimInstance Win32_BaseBoard
$bios = Get-CimInstance Win32_BIOS
if (![Environment]::Is64BitProcess -or $cpu.Count -ne 1 -or $cpu[0].Name -notmatch 'E5-2697A v4' -or
    $cpu[0].NumberOfCores -ne $ExpectedCores -or $cpu[0].NumberOfLogicalProcessors -ne $logicalCount -or
    $board.Product -ne 'X99-UD4P-CF' -or $bios.SMBIOSBIOSVersion -notin @('F23c','F23f')) {throw 'Wrong host for UD4P measurement'}
$cpukey = Get-Item -LiteralPath 'HKLM:\HARDWARE\DESCRIPTION\System\CentralProcessor\0'
$nominal = [int]$cpukey.GetValue('~MHz')
if ([Math]::Abs($nominal-2600) -gt 10) {throw 'Unexpected nominal clock'}
$revision = '{0:X8}' -f [BitConverter]::ToUInt32($cpukey.GetValue('Update Revision'),0)
# One host snapshot. CPUID.1:ECX[3] reports MONITOR/MWAIT availability, not residency.
$monitorAdvertised = $null
if (('System.Runtime.Intrinsics.X86.X86Base' -as [type]) -and [System.Runtime.Intrinsics.X86.X86Base]::IsSupported) {
  $monitorAdvertised = ([System.Runtime.Intrinsics.X86.X86Base]::CpuId(1,0).Item3 -band 8) -ne 0
}
if (!('Ud4pWork' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;

public sealed class Ud4pWork : IDisposable {
  [DllImport("kernel32.dll", SetLastError=true)]
  static extern bool GetLogicalProcessorInformationEx(int relationship, IntPtr buffer, ref uint size);
  [DllImport("kernel32.dll")] static extern IntPtr GetCurrentThread();
  [DllImport("kernel32.dll")] static extern UIntPtr SetThreadAffinityMask(IntPtr th, UIntPtr mask);
  [DllImport("kernel32.dll")] static extern uint GetCurrentProcessorNumber();
  public static int[] Cores(int expected) {
    uint size = 0;
    GetLogicalProcessorInformationEx(0, IntPtr.Zero, ref size);
    if (size < 48 || size > 65536) throw new Exception("Invalid processor list");
    IntPtr data = Marshal.AllocHGlobal((int)size);
    try {
      if (!GetLogicalProcessorInformationEx(0, data, ref size)) throw new Exception("Topology query failed");
      var ids = new List<int>();
      ulong seen=0;
      for (int pos=0; pos<size;) {
        IntPtr core = IntPtr.Add(data,pos);
        int length = Marshal.ReadInt32(core,4);
        // x64 SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX header and one GROUP_AFFINITY.
        if (length < 48 || pos+length>size || Marshal.ReadInt32(core)!=0 ||
            Marshal.ReadInt16(core,30)!=1 || Marshal.ReadInt16(core,40)!=0)
          throw new Exception("Unexpected processor group");
        ulong mask = (ulong)Marshal.ReadInt64(core,32);
        ulong other = mask & (mask-1);
        if (other==0 || (other & (other-1))!=0 || (seen & mask)!=0) throw new Exception("Expected SMT pairs");
        seen |= mask;
        int id=0;
        while ((mask & (1UL<<id))==0) id++;
        ids.Add(id);
        pos+=length;
      }
      if (ids.Count!=expected || seen!=(1UL<<(2*expected))-1) throw new Exception("Unexpected core map");
      return ids.ToArray();
    } finally { Marshal.FreeHGlobal(data); }
  }
  readonly Thread[] threads;
  readonly CountdownEvent ready;
  readonly ManualResetEventSlim start = new ManualResetEventSlim(false);
  readonly ulong[] checks;
  public readonly long[] Blocks;
  public Ud4pWork(int count) {
    threads=new Thread[count];
    ready=new CountdownEvent(count);
    checks=new ulong[count];
    Blocks=new long[count];
  }
  volatile bool stop;
  public volatile bool Failed;
  long limit;
  public void Begin(int[] ids) {
    for (int i=0;i<threads.Length;i++) {
      int k=i;
      threads[i]=new Thread(()=>Worker(k,ids[k])) { IsBackground=true };
      threads[i].Start();
    }
    if (!ready.Wait(3000) || Failed) throw new Exception("Worker startup failed");
    limit=Stopwatch.GetTimestamp()+20*Stopwatch.Frequency;
    start.Set();
  }
  void Worker(int k,int id) {
    var thread=GetCurrentThread();
    var old=SetThreadAffinityMask(thread,new UIntPtr(1UL<<id));
    if (old==UIntPtr.Zero) Failed=true;
    ready.Signal();
    try {
      if (!start.Wait(5000) || Failed) return;
      ulong x=(ulong)id+1;
      long n=0;
      while (!stop && Stopwatch.GetTimestamp()<limit) {
        if (GetCurrentProcessorNumber()!=id) { Failed=true; break; }
        // Scalar integer loop with a dependency between iterations.
        for (int j=0;j<65536;j++) {
          x=unchecked(x*6364136223846793005UL+1442695040888963407UL);
          x^=x>>27;
        }
        n++;
      }
      checks[k]=x;
      Blocks[k]=n;
    } finally { if (old!=UIntPtr.Zero) SetThreadAffinityMask(thread,old); }
  }
  public void Dispose() {
    stop=true;
    start.Set();
    foreach (var t in threads) if (t!=null && t.IsAlive) t.Join();
    ready.Dispose();
    start.Dispose();
  }
}
'@
}
$ids = [Ud4pWork]::Cores($ExpectedCores)
$dir = Join-Path $PSScriptRoot ('runs/windows-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $dir | Out-Null
$queries = @('\Processor Information(*)\% Processor Performance','\Processor Information(*)\% Processor Time',
             '\Processor Information(*)\% Performance Limit','\Processor Information(*)\Actual Frequency',
             '\Processor Information(*)\Performance Limit Flags','\Processor Information(*)\% C3 Time',
             '\Processor Information(*)\% C1 Time','\Processor Information(*)\% C2 Time')
$null = Get-Counter -Counter $queries
foreach ($num in $CoreCounts) {
$active = $ids[0..($num-1)]
Write-Output "Workers on logical processors $active. Windows revision $revision. Profile label $Profile."
for ($r=1; $r -le $Runs; $r++) {
  if ($r -gt 1) { Start-Sleep -Seconds 4 }
  $work = [Ud4pWork]::new($num)
  $clock = [Diagnostics.Stopwatch]::StartNew()
  try {
    $work.Begin($ids)
    Start-Sleep -Seconds 2
    $samples = @(Get-Counter -Counter $queries -SampleInterval 1 -MaxSamples 10)
  } finally {
    $work.Dispose()
    $clock.Stop()
  }
  if ($work.Failed -or $clock.Elapsed.TotalSeconds -ge 20 -or $work.Blocks -contains 0 -or $samples.Count -ne 10) {throw 'Incomplete load'}
  $rows = foreach ($s in $samples) {
    $values = @{}
    foreach ($c in $s.CounterSamples) {
      if ($c.InstanceName -notmatch '^0,(\d+)$') {continue}
      if ($c.Status -gt 1) {throw 'Invalid counter'}
      $values[$c.InstanceName + '/' + $c.Path.Split('\')[-1]] = [double]$c.CookedValue
    }
    foreach ($id in 0..($logicalCount-1)) {
      $p = $values["0,$id/% processor performance"]
      $busy = $values["0,$id/% processor time"]
      $max = $values["0,$id/% performance limit"]
      if ($null -eq $p -or $null -eq $busy -or $null -eq $max) {throw "Missing counter for LP $id"}
      [pscustomobject]@{Run=$r;Time=$s.Timestamp.ToString('o');Logical=$id;Worker=($active -contains $id);BusyPct=[math]::Round($busy,2)
        ActualFrequency=$values["0,$id/actual frequency"];LimitFlags=$values["0,$id/performance limit flags"]
        C1Pct=$values["0,$id/% c1 time"];C2Pct=$values["0,$id/% c2 time"];C3Pct=$values["0,$id/% c3 time"]
        PhysicalCores=$ids.Count;MonitorAdvertised=$monitorAdvertised
        PerformancePct=[math]::Round($p,4);EstimatedMHz=[math]::Round($p*26,2);LimitPct=[math]::Round($max,2)
        ProfileLabel=$Profile;OsRevision=$revision}
    }
  }
  $rows | Export-Csv -LiteralPath (Join-Path $dir "cores-$num-run-$r.csv")
  $rows | Where-Object Worker | Group-Object Time | ForEach-Object {
    $mhz = $_.Group | Measure-Object EstimatedMHz -Average -Minimum -Maximum
    $busy = $_.Group | Measure-Object BusyPct -Minimum
    $max = $_.Group | Measure-Object LimitPct -Minimum
    'run {0} min busy {1,6:N1}%   MHz min/avg/max {2:N1} / {3:N1} / {4:N1}   min limit {5:N1}%' -f $r,$busy.Minimum,$mhz.Minimum,$mhz.Average,$mhz.Maximum,$max.Minimum
  }
}
}
Write-Output $dir
