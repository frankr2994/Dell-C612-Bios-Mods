/** Serial MP sampling and guarded clock measurements. */
#include "Probe.h"
#include <Protocol/MpService.h>
#include <Library/IoLib.h>
#if V4_BOARD == 99
#include <Library/SynchronizationLib.h>
#endif

typedef struct {
  UINT16 OffsetLow;
  UINT16 Selector;
  UINT8 Ist;
  UINT8 Attributes;
  UINT16 OffsetMiddle;
  UINT32 OffsetHigh;
  UINT32 Reserved;
} IDT_GATE;

typedef struct {
  UINT32 Index;
  CONST CHAR8 *Name;
} REGISTER;

STATIC CONST REGISTER mRegisters[] = {
  {0x08B, "BIOS_SIGN_ID"}, {0x017, "PLATFORM_ID"}, {0x035, "CORE_THREAD_COUNT"},
  {0x03A, "FEATURE_CONTROL"}, {0x0CE, "PLATFORM_INFO"}, {0x0E2, "PKG_CST_CONFIG"},
  {0x0E7, "MPERF"}, {0x0E8, "APERF"}, {0x13A, "BOOT_GUARD_SACM_INFO"},
  {0x150, "OC_MAILBOX_SNAPSHOT"}, {0x194, "FLEX_RATIO"}, {0x198, "PERF_STATUS"},
  {0x199, "PERF_CTL"}, {0x19A, "CLOCK_MODULATION"}, {0x19C, "THERM_STATUS"},
  {0x1A0, "MISC_ENABLE"}, {0x1A2, "TEMPERATURE_TARGET"}, {0x1AA, "MISC_PWR_MGMT"},
  {0x1AC, "TURBO_RATIO_LIMIT3"}, {0x1AD, "TURBO_RATIO_LIMIT"},
  {0x1AE, "TURBO_RATIO_LIMIT1"}, {0x1AF, "TURBO_RATIO_LIMIT2"},
  {0x1B0, "ENERGY_PERF_BIAS"}, {0x1B1, "PACKAGE_THERM_STATUS"},
  {0x1FC, "POWER_CTL"}, {0x300, "UNCORE_BUS_SOURCE"},
  {0x3F8, "PKG_C3_RESIDENCY"}, {0x3F9, "PKG_C6_RESIDENCY"},
  {0x3FC, "CORE_C3_RESIDENCY"}, {0x3FD, "CORE_C6_RESIDENCY"},
  {0x606, "RAPL_POWER_UNIT"}, {0x610, "PKG_POWER_LIMIT"},
  {0x611, "PKG_ENERGY_STATUS"}, {0x613, "PKG_PERF_STATUS"},
  {0x614, "PKG_POWER_INFO"}, {0x618, "DRAM_POWER_LIMIT"},
  {0x619, "DRAM_ENERGY_STATUS"}, {0x61B, "DRAM_PERF_STATUS"},
  {0x61C, "DRAM_POWER_INFO"}, {0x61E, "GEAR_CANDIDATE"}, {0x620, "UNCORE_RATIO_LIMIT"},
  {0x639, "PP0_ENERGY_STATUS"}, {0x648, "CONFIG_TDP_NOMINAL"},
  {0x649, "CONFIG_TDP_LEVEL1"}, {0x64A, "CONFIG_TDP_LEVEL2"},
  {0x64B, "CONFIG_TDP_CONTROL"}, {0x64C, "TURBO_ACTIVATION_RATIO"},
  {0x690, "CORE_PERF_LIMIT_REASONS"}
};

typedef struct {
  UINT32 Index;
  UINT64 Value;
  BOOLEAN Valid;
} READING;

typedef struct {
  BOOLEAN PermitNative;
  BOOLEAN Tcg;
  BOOLEAN GuardReady;
  BOOLEAN VirtualGpObserved;
  UINT32 Signature;
  UINT32 Leaf6[4];
  UINT32 Leaf7[4];
  UINT32 Topology[2][4];
  UINT64 Tsc;
  READING Regs[ARRAY_SIZE (mRegisters)];
} CPU_SAMPLE;

// Only one CPU may run this code at a time. The handler chains unrelated faults.
UINTN gC612OriginalGp;
BOOLEAN EFIAPI C612ReadMsr (UINT32 Index, UINT64 *Value);
VOID EFIAPI C612GpHandler (VOID);

STATIC BOOLEAN GuardedReads (READING *Regs, UINTN Count, BOOLEAN Tcg, BOOLEAN *TestFault)
{
  IA32_DESCRIPTOR Original;
  IA32_DESCRIPTOR Current;
  IDT_GATE PrivateIdt[256];
  IDT_GATE *Gate = &PrivateIdt[13];
  UINTN Handler = (UINTN)C612GpHandler;
  UINTN Size, Index;
  BOOLEAN Interrupts;
  UINT64 Unused;

  Interrupts = SaveAndDisableInterrupts ();
  AsmReadIdtr (&Original);
  Size = (UINTN)Original.Limit + 1;
  if (Original.Base == 0 || Size < 14 * sizeof (*Gate) || Size > sizeof (PrivateIdt)) {
    SetInterruptState (Interrupts);
    return FALSE;
  }
  CopyMem (PrivateIdt, (CONST VOID *)Original.Base, Size);
  if ((Gate->Attributes & 0x9E) != 0x8E || Gate->Selector != AsmReadCs ()) {
    SetInterruptState (Interrupts);
    return FALSE;
  }
  gC612OriginalGp = ((UINTN)Gate->OffsetHigh << 32) |
                     ((UINTN)Gate->OffsetMiddle << 16) | Gate->OffsetLow;
  Gate->OffsetLow = (UINT16)Handler;
  Gate->OffsetMiddle = (UINT16)(Handler >> 16);
  Gate->OffsetHigh = (UINT32)(Handler >> 32);
  CopyMem (&Current, &Original, sizeof (Current));
  Current.Base = (UINTN)PrivateIdt;
  AsmWriteIdtr (&Current);
  if (Tcg && TestFault != NULL) {
    // Q35/qemu64 has x2APIC disabled. This deliberate fault is virtual-only.
    *TestFault = (BOOLEAN)!C612ReadMsr (0x802, &Unused);
  }
  for (Index = 0; Index < Count; ++Index) {
    Regs[Index].Valid = C612ReadMsr (Regs[Index].Index, &Regs[Index].Value);
  }
  AsmWriteIdtr (&Original);
  SetInterruptState (Interrupts);
  return TRUE;
}

STATIC VOID Leaf (UINT32 Number, UINT32 Sub, UINT32 Data[4])
{
  AsmCpuidEx (Number, Sub, &Data[0], &Data[1], &Data[2], &Data[3]);
}

STATIC VOID EFIAPI ReadCpu (VOID *Argument)
{
  CPU_SAMPLE *Sample = Argument;
  UINT32 Max, B, C, D;
  UINTN Index;

  AsmCpuid (0, &Max, &B, &C, &D);
  if (Max >= 6) {
    Leaf (6, 0, Sample->Leaf6);
  }
  if (Max >= 7) {
    Leaf (7, 0, Sample->Leaf7);
  }
  if (Max >= 0xB) {
    Leaf (0xB, 0, Sample->Topology[0]);
    Leaf (0xB, 1, Sample->Topology[1]);
  }
  for (Index = 0; Index < ARRAY_SIZE (mRegisters); ++Index) {
    Sample->Regs[Index].Index = mRegisters[Index].Index;
  }
  // Read the reported signature latch immediately following CPUID.1. Never clear it.
  AsmCpuid (1, &Sample->Signature, NULL, NULL, &D);
  Sample->Tsc = AsmReadTsc ();
  if ((D & BIT5) == 0 || (!Sample->Tcg && (!Sample->PermitNative ||
      (Sample->Signature != V4_SIGNATURE && Sample->Signature != V3_SIGNATURE)))) {
    return;
  }
  Sample->GuardReady = GuardedReads (Sample->Regs, ARRAY_SIZE (mRegisters),
                                     Sample->Tcg, &Sample->VirtualGpObserved);
}

#if V4_TEST
STATIC VOID Fixture (CPU_SAMPLE *Sample)
{
  UINTN Index;
  Sample->Signature = V4_SIGNATURE;
  for (Index = 0; Index < ARRAY_SIZE (mRegisters); ++Index) {
    READING *Reg = &Sample->Regs[Index];
    Reg->Valid = TRUE;
    switch (Reg->Index) {
      case 0x035: Reg->Value = 0x00100020; break;
      case 0x08B: Reg->Value = 0x0B00002E00000000ULL; break;
      case 0x0CE: Reg->Value = 0x20080C3BF2811A00ULL; break;
      case 0x1AC: Reg->Value = BIT63; break;
      case 0x1AD: Reg->Value = 0x1F1F1F2021222424ULL; break;
      case 0x1AE: Reg->Value = 0x1F1F1F1F1F1F1F1FULL; break;
      case 0x61E: Reg->Valid = FALSE; break;
      case 0x690: Reg->Value = BIT10 | BIT26; break;
      default: Reg->Value = 0; break;
    }
  }
}
#endif

STATIC BOOLEAN Get (CONST CPU_SAMPLE *Sample, UINT32 Msr, UINT64 *Value)
{
  UINTN Index;
  for (Index = 0; Index < ARRAY_SIZE (mRegisters); ++Index) {
    if (Sample->Regs[Index].Index == Msr && Sample->Regs[Index].Valid) {
      *Value = Sample->Regs[Index].Value;
      return TRUE;
    }
  }
  *Value = 0;
  return FALSE;
}

BOOLEAN RatioForCount (CONST PACKAGE *Package, UINTN Count, UINT8 *Ratio)
{
  UINTN Slot;
  if (Count == 0 || Count > RATIO_ROWS || (Package->Cores && Count > Package->Cores) ||
      (Package->Signature == V3_SIGNATURE && Count > 18)) {
    return FALSE;
  }
  Slot = (Count - 1) / 8;
  if (!Package->TableValid[Slot]) {
    return FALSE;
  }
  *Ratio = (UINT8)(Package->Table[Slot] >> (8 * ((Count - 1) % 8)));
  return TRUE;
}

STATIC VOID Decode (CONST CPU_SAMPLE *Sample)
{
  UINT64 Value, Units;

  if (Get (Sample, 0x8B, &Value)) {
    Line ("  REPORTED_MC=%08x latch_uncleared=1", (UINT32)(Value >> 32));
  }
  if (Get (Sample, 0x17, &Value)) {
    Line ("  PLATFORM id=%u", (UINT32)(Value >> 50) & 7);
  }
  if (Get (Sample, 0xCE, &Value)) {
    Line ("  PLATFORM_INFO base=%u programmable=%u min=%u", (UINT8)(Value >> 8),
          (Value & BIT28) != 0, (UINT8)(Value >> 40));
  }
  if (Get (Sample, 0x194, &Value)) {
    Line ("  FLEX ratio=%u enable=%u bins=%u lock=%u", (UINT8)(Value >> 8),
          (Value & BIT16) != 0, (UINT32)(Value >> 17) & 7, (Value & BIT20) != 0);
  }
  if (Get (Sample, 0x1A0, &Value)) {
    Line ("  MISC EIST=%u turbo_disabled=%u", (Value & BIT16) != 0, (Value & BIT38) != 0);
  }
  if (Get (Sample, 0x199, &Value)) {
    Line ("  PERF request_field=%u", (UINT8)(Value >> 8));
  }
  if (Get (Sample, 0x198, &Value)) {
    Line ("  PERF status_field=%u", (UINT8)(Value >> 8));
  }
  if (Get (Sample, 0x690, &Value) && Sample->Signature == V4_SIGNATURE) {
    Line ("  LIMIT prochot=%u thermal=%u power=%u pcs=%u utilization=%u vr=%u electrical=%u "
          "multicore=%u below_ncore=%u limited=%u multicore_log=%u",
          (Value & BIT0) != 0, (Value & BIT1) != 0, (Value & BIT2) != 0, (Value & BIT3) != 0,
          (Value & BIT5) != 0, (Value & BIT6) != 0, (Value & BIT8) != 0, (Value & BIT10) != 0,
          (Value & BIT14) != 0, (Value & BIT15) != 0, (Value & BIT26) != 0);
  }
  if (Get (Sample, 0x606, &Units) && Get (Sample, 0x610, &Value)) {
    Line ("  RAPL PL1_mW=%u enable1=%u PL2_mW=%u enable2=%u lock=%u",
          ((UINT32)Value & 0x7FFF) * 1000 >> (Units & 15), (Value & BIT15) != 0,
          ((UINT32)(Value >> 32) & 0x7FFF) * 1000 >> (Units & 15), (Value & BIT47) != 0, (Value & BIT63) != 0);
  }
}

STATIC VOID RecordPackage (PROBE *Probe, UINT32 Id, CONST CPU_SAMPLE *Sample)
{
  UINTN Index, Slot;
  UINT64 Value;
  BOOLEAN Valid;
  BOOLEAN Different = FALSE;
  PACKAGE *Pkg;
  UINT32 Selector = Sample->Signature == V4_SIGNATURE ? 0x1AC : 0x1AF;

  for (Index = 0; Index < Probe->PackageCount; ++Index) {
    if (Probe->Packages[Index].Id == Id) {
      break;
    }
  }
  if (Index == MAX_SOCKETS) {
    Line ("  package limit exceeded for id=%u", Id);
    return;
  }
  Pkg = &Probe->Packages[Index];
  if (Index == Probe->PackageCount) {
    ++Probe->PackageCount;
    Pkg->Id = Id;
    Pkg->Signature = Sample->Signature;
    if (Get (Sample, 0x35, &Value)) {
      Pkg->Cores = (UINT8)(Value >> 16);
    }
    Pkg->MicrocodeValid = Get (Sample, 0x8B, &Value);
    Pkg->Microcode = (UINT32)(Value >> 32);
    Pkg->BusValid = Get (Sample, 0x300, &Value);
    Pkg->Bus = (UINT8)(Value >> 8);
    Pkg->PlatformValid = Get (Sample, 0xCE, &Pkg->PlatformInfo);
    Pkg->PowerValid = Get (Sample, 0x610, &Pkg->Power);
    Pkg->SelectorValid = Get (Sample, Selector, &Pkg->Selector);
    for (Slot = 0; Slot < 3; ++Slot) {
      Pkg->TableValid[Slot] = Get (Sample, (UINT32)(0x1AD + Slot), &Pkg->Table[Slot]);
    }
  } else {
    Different = (BOOLEAN)(Sample->Signature != Pkg->Signature);
    Valid = Get (Sample, 0x8B, &Value);
    Different |= (BOOLEAN)(Valid != Pkg->MicrocodeValid || (Valid && (UINT32)(Value >> 32) != Pkg->Microcode));
    Valid = Get (Sample, Selector, &Value);
    Different |= (BOOLEAN)(Valid != Pkg->SelectorValid || (Valid && Value != Pkg->Selector));
    for (Slot = 0; Slot < 3; ++Slot) {
      Valid = Get (Sample, (UINT32)(0x1AD + Slot), &Value);
      Different |= (BOOLEAN)(Valid != Pkg->TableValid[Slot] || (Valid && Value != Pkg->Table[Slot]));
    }
  }
  if (Different) {
    Line ("  PACKAGE_MISMATCH id=%u compare=signature,microcode,selector,table", Id);
    ++Pkg->Disagreements;
  }
  ++Pkg->Processors;
}

STATIC VOID ReportCpu (PROBE *Probe, UINTN Cpu, EFI_PROCESSOR_INFORMATION *Info, BOOLEAN Bsp,
                       CONST CPU_SAMPLE *Sample)
{
  UINTN Index;
  CONST UINT32 *Data;
  Line ("CPU index=%u bsp=%u package=%u core=%u thread=%u apic=%lx flags=%x signature=%08x guard=%u tsc=%lu",
        (UINT32)Cpu, Bsp, Info->Location.Package, Info->Location.Core, Info->Location.Thread,
        Info->ProcessorId, Info->StatusFlag, Sample->Signature, Sample->GuardReady, Sample->Tsc);
  for (Index = 0; Index < 4; ++Index) {
    Data = Index == 0 ? Sample->Leaf6 : (Index == 1 ? Sample->Leaf7 : Sample->Topology[Index - 2]);
    Line ("  CPUID leaf=%02x sub=%u eax=%08x ebx=%08x ecx=%08x edx=%08x",
          Index < 2 ? (UINT32)Index + 6 : 0xB, Index == 3, Data[0], Data[1], Data[2], Data[3]);
  }
  if (!Sample->GuardReady) {
    Line ("  MSR skipped (target gate or IDT validation)");
    return;
  }
  if (Sample->Tcg) {
    Line ("  TCG guarded_fault_recovered=%u", Sample->VirtualGpObserved);
  }
  for (Index = 0; Index < ARRAY_SIZE (mRegisters); ++Index) {
    CONST READING *Reg = &Sample->Regs[Index];
    if (Reg->Valid) {
      Line ("  MSR %03x %a valid=1 value=%016lx", Reg->Index, mRegisters[Index].Name, Reg->Value);
    } else {
      Line ("  MSR %03x %a valid=0 fault=GP", Reg->Index, mRegisters[Index].Name);
    }
  }
  if (Probe->Native || V4_TEST) {
    Decode (Sample);
    RecordPackage (Probe, Info->Location.Package, Sample);
  }
}

VOID ProbeCpus (PROBE *Probe)
{
  EFI_MP_SERVICES_PROTOCOL *Mp;
  EFI_PROCESSOR_INFORMATION Info;
  UINTN Total = 0, Enabled = 0, Bsp = 0, Order, Cpu, Index, Count;
  UINTN Sampled = 0, Guarded = 0;
  EFI_STATUS Status;
  CPU_SAMPLE Sample;
  BOOLEAN Topology;
  UINT32 Max;
  UINT32 Brand[13] = {0};

  AsmCpuid (0x80000000, &Max, NULL, NULL, NULL);
  if (Max >= 0x80000004) {
    for (Index = 0; Index < 3; ++Index) {
      Leaf ((UINT32)(0x80000002 + Index), 0, &Brand[Index * 4]);
    }
    Line ("CPU brand=%a", (CHAR8 *)Brand);
  }
  Topology = (BOOLEAN)(!EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) &&
    !EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) &&
    Total > 0 && Total <= 512 && Enabled > 0 && Enabled <= Total &&
    !EFI_ERROR (Mp->WhoAmI (Mp, &Bsp)) && Bsp < Total);
  if (!Topology) {
    Line ("MP unavailable/inconsistent. BSP only, topology unknown");
    Total = Enabled = 1;
    Bsp = 0;
  }
  for (Order = 0; Order < Total; ++Order) {
    Cpu = Order == 0 ? Bsp : (Order <= Bsp ? Order - 1 : Order);
    ZeroMem (&Info, sizeof (Info));
    if (!Topology || EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info))) {
      Line ("CPU index=%u topology unavailable", (UINT32)Cpu);
      if (Cpu != Bsp) {
        continue;
      }
      SetMem (&Info.Location, sizeof (Info.Location), 0xFF);
      Info.StatusFlag = PROCESSOR_ENABLED_BIT;
    }
    if (!(Info.StatusFlag & PROCESSOR_ENABLED_BIT)) {
      Line ("CPU index=%u package=%u core=%u thread=%u disabled", (UINT32)Cpu,
            Info.Location.Package, Info.Location.Core, Info.Location.Thread);
      continue;
    }
    ZeroMem (&Sample, sizeof (Sample));
    Sample.PermitNative = Probe->Native;
    Sample.Tcg = Probe->Tcg;
    if (Cpu == Bsp) {
      ReadCpu (&Sample);
    } else {
      Status = Mp->StartupThisAP (Mp, ReadCpu, Cpu, NULL, 1000000, &Sample, NULL);
      if (EFI_ERROR (Status)) {
        Line ("CPU index=%u MP sample failed status=%r", (UINT32)Cpu, Status);
        continue;
      }
    }
#if V4_TEST
    Fixture (&Sample);
#endif
    ++Sampled;
    Guarded += Sample.GuardReady;
    ReportCpu (Probe, Cpu, &Info, (BOOLEAN)(Cpu == Bsp), &Sample);
  }
  Line ("MP topology=%u total=%u enabled=%u sampled=%u guarded=%u packages=%u",
        Topology, (UINT32)Total, (UINT32)Enabled, (UINT32)Sampled, (UINT32)Guarded, Probe->PackageCount);
  for (Index = 0; Index < Probe->PackageCount; ++Index) {
    PACKAGE *Pkg = &Probe->Packages[Index];
    Line ("PACKAGE id=%u sampled=%u cores_hint=%u disagreement=%u bus_valid=%u bus_hint=%02x selector_msr=%03x table=%a",
          Pkg->Id, Pkg->Processors, Pkg->Cores, Pkg->Disagreements, Pkg->BusValid, Pkg->Bus,
          Pkg->Signature == V4_SIGNATURE ? 0x1AC : 0x1AF,
          !Pkg->SelectorValid ? "unknown" : ((Pkg->Selector & BIT63) ? "override" : "factory"));
    for (Count = 1; Count <= RATIO_ROWS; ++Count) {
      UINT8 Ratio;
      if (RatioForCount (Pkg, Count, &Ratio)) {
        Line ("  BIN count=%u ratio=%u", (UINT32)Count, Ratio);
      }
    }
  }
}

#define PM_HZ 3579545U

STATIC UINT64 Rate (UINT64 Delta, UINT32 Ticks)
{
  if (Ticks == 0 || Delta > MAX_UINT64 / PM_HZ) {
    return 0;
  }
  return Delta * PM_HZ / Ticks;
}

enum { Aperf, Mperf, PerfStatus, Request, Reason, Energy, Thermal,
#if V4_BOARD == 99
       Selector, LowRows, HighRows, PkgPerf,
#endif
       WindowSize };
STATIC CONST UINT32 mWindowIds[WindowSize] = {0xE8, 0xE7, 0x198, 0x199, 0x690, 0x611, 0x19C,
#if V4_BOARD == 99
  0x1AC, 0x1AD, 0x1AE, 0x613,
#endif
};

typedef struct {
  READING Registers[WindowSize];
  UINT64 Tsc;
  UINT32 Timer;
} WINDOW;

STATIC BOOLEAN Snapshot (UINT16 Port, WINDOW *Window)
{
  UINTN Index;
  ZeroMem (Window, sizeof (*Window));
  for (Index = 0; Index < WindowSize; ++Index) {
    Window->Registers[Index].Index = mWindowIds[Index];
  }
  Window->Timer = IoRead32 (Port) & 0xFFFFFF;
  Window->Tsc = AsmReadTsc ();
  return GuardedReads (Window->Registers, WindowSize, FALSE, NULL);
}

STATIC VOID ReportWindow (CONST WINDOW *Start, CONST WINDOW *End, UINT8 Base, UINT8 Fixed)
{
  UINT32 Ticks = (End->Timer - Start->Timer) & 0xFFFFFF;
  UINT64 Tsc, Actual, Reference, AperfDelta, MperfDelta;
  UINTN Index;

  for (Index = 0; Index < WindowSize; ++Index) {
    CONST READING *A = &Start->Registers[Index];
    CONST READING *B = &End->Registers[Index];
    Line ("  SAMPLE msr=%03x valid_start=%u start=%016lx valid_end=%u end=%016lx",
          A->Index, A->Valid, A->Value, B->Valid, B->Value);
  }
  // A delayed or stalled timer is not a usable reference.
  if (Ticks < PM_HZ / 100 || Ticks > PM_HZ / 2) {
    Line ("  CLOCK invalid_pm_ticks=%u", Ticks);
    return;
  }
  Tsc = Rate (End->Tsc - Start->Tsc, Ticks);
  Line ("  CLOCK pm_ticks=%u tsc_delta=%lu tsc_Hz=%lu", Ticks, End->Tsc - Start->Tsc, Tsc);
  if (Base && Tsc) {
    Line ("  ESTIMATE tsc_over_base_Hz=%lu base=%u", Tsc / Base, Base);
  }
  if (!Start->Registers[Aperf].Valid || !End->Registers[Aperf].Valid ||
      !Start->Registers[Mperf].Valid || !End->Registers[Mperf].Valid) {
    Line ("  APERF/MPERF unavailable");
    return;
  }
  AperfDelta = End->Registers[Aperf].Value - Start->Registers[Aperf].Value;
  MperfDelta = End->Registers[Mperf].Value - Start->Registers[Mperf].Value;
  Actual = Rate (AperfDelta, Ticks);
  Reference = Rate (MperfDelta, Ticks);
  if (!Reference || !Actual) {
    Line ("  APERF/MPERF invalid deltas");
    return;
  }
  Line ("  COUNTERS aperf_Hz=%lu mperf_Hz=%lu", Actual, Reference);
  if (Base) {
    // Cancel the common timer interval before rounding the multiplier.
    Line ("  ESTIMATE busy_ratio_x1000=%lu", (AperfDelta * Base * 1000 + MperfDelta / 2) / MperfDelta);
  }
  if (Fixed && Tsc && Reference >= Tsc * 99 / 100 && Reference <= Tsc * 101 / 100 &&
      Start->Registers[PerfStatus].Valid && End->Registers[PerfStatus].Valid &&
      (UINT8)(Start->Registers[PerfStatus].Value >> 8) == Fixed &&
      (UINT8)(End->Registers[PerfStatus].Value >> 8) == Fixed) {
    Line ("  ESTIMATE aperf_over_fixed_Hz=%lu fixed=%u", Actual / Fixed, Fixed);
  }
}

VOID MeasureClocks (PROBE *Probe)
{
  WINDOW Start, End;
  UINT32 Index;
  UINT8 Base = 0;
  UINT8 Fixed = 0;
  UINT16 Port = Probe->PmBase + 8;

  if (!Probe->PmBase || !Probe->PackageCount) {
    Line ("CLOCK skipped, missing verified PM timer or CPU");
    return;
  }
  if (Probe->Packages[0].PlatformValid) {
    Base = (UINT8)(Probe->Packages[0].PlatformInfo >> 8);
  }
#if V4_BOARD == 99
  if (Probe->Setup[0x54] == 1 && ReadUnaligned16 ((UINT16 *)&Probe->Setup[0x34]) <= 80) {
    Fixed = Probe->Setup[0x34];
  }
#endif
  for (Index = 0; Index < 3; ++Index) {
    Line ("WINDOW index=%u scope=BSP reference=PCH_PM", Index);
    if (!Snapshot (Port, &Start) || EFI_ERROR (gBS->Stall (75000)) || !Snapshot (Port, &End)) {
      Line ("  CLOCK sample unavailable");
      break;
    }
    ReportWindow (&Start, &End, Base, Fixed);
  }
}

#if V4_BOARD == 99
// One application processor per physical core. The BSP remains in the blocking
// MP service, so its sibling represents that core. No AP touches the log.
#define PCU_POINTS 4
#define PCU_STEP 130000000ULL  // ~50 ms at the 2697A v4 nominal TSC
typedef struct {
  BOOLEAN Selected;
  UINT32 Core;
  UINT32 Blocks[PCU_POINTS];
  UINT64 Result;
  WINDOW Points[PCU_POINTS];
  BOOLEAN Done;
} PCU_WORKER;

STATIC struct {
  EFI_MP_SERVICES_PROTOCOL *Mp;
  volatile UINT32 Guard;
  UINT16 Port;
  UINT64 Epoch;
  UINT32 Origin;
  PCU_WORKER Worker[32];
} mLoad;

STATIC BOOLEAN PcuPoint (WINDOW *Point, UINT32 N)
{
  UINT64 Start = AsmReadTsc ();
  BOOLEAN Ok;
  // GuardedReads has one shared chain pointer. Serialize through IDT restoration.
  while (InterlockedCompareExchange32 (&mLoad.Guard, 0, 1) != 0) {
    if (AsmReadTsc () - Start > PCU_STEP) {
      return FALSE;
    }
    CpuPause ();
  }
#if V4_TEST
  {
    BOOLEAN Fault = FALSE;
    UINTN I;
    Ok = (BOOLEAN)(GuardedReads (NULL, 0, TRUE, &Fault) && Fault);
    for (I = 0; I < WindowSize; ++I) {
      Point->Registers[I].Valid = TRUE;
    }
    Point->Timer = (mLoad.Origin + (N+1) * 178977U) & 0xFFFFFF;
    Point->Tsc = (N+1) * PCU_STEP;
    Point->Registers[Aperf].Value = N * 155000000ULL;
    Point->Registers[Mperf].Value = N * PCU_STEP;
    Point->Registers[Request].Value = 0x2400;
    Point->Registers[PerfStatus].Value = 0x1F00;
    Point->Registers[Reason].Value = BIT15 | BIT10;
    Point->Registers[LowRows].Value = 0x2020202021222424ULL;
    Point->Registers[HighRows].Value = 0x2020202020202020ULL;
  }
#else
  (VOID)N;
  Ok = Snapshot (mLoad.Port, Point);
#endif
  InterlockedCompareExchange32 (&mLoad.Guard, 1, 0);
  return Ok;
}

STATIC VOID EFIAPI PcuWorker (VOID *Argument)
{
  UINTN Cpu;
  UINT32 N, I;
  UINT64 X;
  PCU_WORKER *W;
  (VOID)Argument;
  if (EFI_ERROR (mLoad.Mp->WhoAmI (mLoad.Mp, &Cpu)) || Cpu >= ARRAY_SIZE (mLoad.Worker)) {
    return;
  }
  W = &mLoad.Worker[Cpu];
  if (!W->Selected) {
    return;
  }
  X = Cpu + 1;
  for (N = 0; N < PCU_POINTS; ++N) {
    do {
      for (I = 0; I < 2048; ++I) {
        X = X * 6364136223846793005ULL + 1442695040888963407ULL;
        X ^= X >> 27;
      }
      if (++W->Blocks[N] > 200000) {
        return;
      }
    } while (AsmReadTsc () - mLoad.Epoch < (N+1) * PCU_STEP);
    if (!PcuPoint (&W->Points[N], N)) {
      return;
    }
  }
  W->Result = X;
  W->Done = TRUE;
}

STATIC UINT32 PcuMask (CONST WINDOW *Point)
{
  UINT32 Mask = 0, I;
  for (I = 0; I < WindowSize; ++I) {
    if (Point->Registers[I].Valid) {
      Mask |= 1U << I;
    }
  }
  return Mask;
}

STATIC UINT32 PcuRatio (CONST WINDOW *A, CONST WINDOW *B)
{
  UINT64 Ap = B->Registers[Aperf].Value - A->Registers[Aperf].Value;
  UINT64 Mp = B->Registers[Mperf].Value - A->Registers[Mperf].Value;
  UINT64 Tsc = B->Tsc - A->Tsc;
  if ((PcuMask (A) & PcuMask (B)) != (1U << WindowSize) - 1 ||
      Tsc < PCU_STEP * 9 / 10 || Tsc > PCU_STEP * 11 / 10 ||
      Mp < Tsc * 98 / 100 || Mp > Tsc * 102 / 100 || !Ap || Ap > Mp * 4) {
    return 0;
  }
  return (UINT32)((Ap * 26000 + Mp / 2) / Mp);
}

STATIC VOID ReportPcu (UINTN Count, UINT32 Cores)
{
  UINT32 N, Seen, Latest, Earliest, Min, Max, Ratio;
  UINTN Cpu;
  for (Cpu = 0; Cpu < Count; ++Cpu) {
    CONST PCU_WORKER *W = &mLoad.Worker[Cpu];
    if (!W->Selected) {
      continue;
    }
    Line ("PCU_WORKER cpu=%u core=%u done=%u result=%016lx", (UINT32)Cpu, W->Core, W->Done, W->Result);
    if (!W->Done) {
      continue;
    }
    for (N = 0; N < PCU_POINTS; ++N) {
      CONST WINDOW *P = &W->Points[N];
      CONST READING *R = P->Registers;
      Line ("PCU_POINT core=%u n=%u valid_mask=%03x t=%u tsc=%lu blocks=%u ap=%lu mp=%lu "
            "status=%016lx req=%016lx limit=%016lx therm=%016lx energy=%016lx sel=%016lx ad=%016lx ae=%016lx pkgperf=%016lx",
            W->Core, N, PcuMask (P), (P->Timer - mLoad.Origin) & 0xFFFFFF, P->Tsc, W->Blocks[N],
            R[Aperf].Value, R[Mperf].Value, R[PerfStatus].Value, R[Request].Value, R[Reason].Value,
            R[Thermal].Value, R[Energy].Value, R[Selector].Value, R[LowRows].Value, R[HighRows].Value,
            R[PkgPerf].Value);
    }
  }
  for (N = 1; N < PCU_POINTS; ++N) {
    Seen = Latest = Max = 0;
    Earliest = Min = MAX_UINT32;
    for (Cpu = 0; Cpu < Count; ++Cpu) {
      CONST PCU_WORKER *W = &mLoad.Worker[Cpu];
      CONST WINDOW *A = &W->Points[N-1], *B = &W->Points[N];
      UINT32 First, Last;
      if (!W->Selected || !W->Done) {
        continue;
      }
      First = (A->Timer - mLoad.Origin) & 0xFFFFFF;
      Last = (B->Timer - mLoad.Origin) & 0xFFFFFF;
      Ratio = PcuRatio (A, B);
      if (!Ratio || Last <= First || Last - First < PM_HZ / 25 || Last - First > PM_HZ / 16 ||
          Last > PM_HZ || W->Blocks[N] < 2) {
        continue;
      }
      ++Seen;
      Latest = MAX (Latest, First);
      Earliest = MIN (Earliest, Last);
      Min = MIN (Min, Ratio);
      Max = MAX (Max, Ratio);
      Line ("PCU_CORE n=%u core=%u busy_ratio_x1000=%u aperf_Hz=%lu",
            N, W->Core, Ratio, Rate (B->Registers[Aperf].Value - A->Registers[Aperf].Value, Last - First));
    }
    if (Seen == Cores && Earliest > Latest + PM_HZ / 25) {
      Line ("PCU_WINDOW n=%u valid=1 cores=%u overlap_ticks=%u min_x1000=%u max_x1000=%u",
            N, Cores, Earliest - Latest, Min, Max);
    } else {
      Line ("PCU_WINDOW n=%u valid=0 usable=%u expected=%u", N, Seen, Cores);
    }
  }
}

VOID MeasurePcu (PROBE *Probe)
{
  EFI_MP_SERVICES_PROTOCOL *Mp;
  EFI_PROCESSOR_INFORMATION Info;
  PACKAGE *Pkg = &Probe->Packages[0];
  UINTN Total, Enabled, Bsp, Cpu;
  UINT32 Cores, Id;
  UINT8 Threads[16] = {0};
  EFI_STATUS Status;
  ZeroMem (&mLoad, sizeof (mLoad));
  if (!Probe->Layout || Probe->PackageCount != 1 || Pkg->Signature != V4_SIGNATURE ||
      !Pkg->PlatformValid || ((Pkg->PlatformInfo >> 8) & 255) != 26 ||
      Pkg->Disagreements || !Pkg->MicrocodeValid || !Pkg->Microcode ||
      !Pkg->SelectorValid || !Pkg->TableValid[0] || !Pkg->TableValid[1] ||
      (!V4_TEST && (!Probe->Native || Probe->PmBase != 0x400)) ||
      EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) ||
      EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) ||
      EFI_ERROR (Mp->WhoAmI (Mp, &Bsp)) || Bsp >= Total ||
      Enabled != Total || Total != Pkg->Processors || Total != 2 * Pkg->Cores ||
      Total > ARRAY_SIZE (mLoad.Worker) || !Total) {
    Line ("PCU_LOAD skipped=platform_or_topology");
    return;
  }
  Cores = Pkg->Cores;
  for (Cpu = 0; Cpu < Total; ++Cpu) {
    if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info)) ||
        Info.Location.Package != Pkg->Id || Info.Location.Core >= Cores ||
        Info.Location.Thread > 1 || (Cpu == Bsp && Info.Location.Thread != 0)) {
      Line ("PCU_LOAD skipped=unexpected_topology");
      return;
    }
    Id = Info.Location.Core;
    Threads[Id] |= (UINT8)(1U << Info.Location.Thread);
    mLoad.Worker[Cpu].Core = Id;
    mLoad.Worker[Cpu].Selected = (BOOLEAN)(Info.Location.Thread == 1);
  }
  for (Id = 0; Id < Cores; ++Id) {
    if (Threads[Id] != 3) {
      Line ("PCU_LOAD skipped=incomplete_smt_pairs");
      return;
    }
  }
  Line ("PCU_LOAD cores=%u fixture=%u step_tsc=%lu", Cores, V4_TEST, PCU_STEP);
  Checkpoint ();
  mLoad.Mp = Mp;
  mLoad.Port = Probe->PmBase + 8;
  mLoad.Origin = V4_TEST ? 0xFFF000U : (IoRead32 (mLoad.Port) & 0xFFFFFF);
  mLoad.Epoch = AsmReadTsc ();
  Status = Mp->StartupAllAPs (Mp, PcuWorker, FALSE, NULL, 2000000, NULL, NULL);
  if (EFI_ERROR (Status)) {
    Line ("PCU_LOAD failed=%r", Status);
    return;
  }
  ReportPcu (Total, Cores);
}
#endif

#if V4_TEST
VOID TestClocks (VOID)
{
  WINDOW Start, End;
  UINTN Index;
  ZeroMem (&Start, sizeof (Start));
  ZeroMem (&End, sizeof (End));
  for (Index = 0; Index < WindowSize; ++Index) {
    Start.Registers[Index].Index = End.Registers[Index].Index = mWindowIds[Index];
  }
  Start.Timer = 0xFFF000;
  End.Timer = (Start.Timer + 357955) & 0xFFFFFF;
  End.Tsc = 260000000;
  Start.Registers[Aperf].Valid = End.Registers[Aperf].Valid = TRUE;
  Start.Registers[Mperf].Valid = End.Registers[Mperf].Valid = TRUE;
  Start.Registers[PerfStatus].Valid = End.Registers[PerfStatus].Valid = TRUE;
  Start.Registers[PerfStatus].Value = End.Registers[PerfStatus].Value = 20 << 8;
  End.Registers[Aperf].Value = 200000000;
  End.Registers[Mperf].Value = 260000000;
  ReportWindow (&Start, &End, 26, 20);
  End.Timer = Start.Timer;
  ReportWindow (&Start, &End, 26, 20);
#if V4_BOARD == 99
  for (Index = 0; Index < WindowSize; ++Index) {
    Start.Registers[Index].Valid = End.Registers[Index].Valid = TRUE;
  }
  End.Tsc = End.Registers[Mperf].Value = PCU_STEP;
  End.Registers[Aperf].Value = 160000000;
  Line ("FIXTURE PCU valid_ratio=%u", PcuRatio (&Start, &End));
  End.Registers[Reason].Valid = FALSE;
  Line ("FIXTURE PCU reject_missing_limit=%u", PcuRatio (&Start, &End) == 0);
  End.Registers[Reason].Valid = TRUE;
  End.Registers[Mperf].Value /= 2;
  Line ("FIXTURE PCU reject_partial_load=%u", PcuRatio (&Start, &End) == 0);
#endif
}
#endif
