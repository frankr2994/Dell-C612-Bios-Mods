/** Serial MP sampling and guarded clock measurements with private temporary IDT. */
#include "Probe.h"
#include <Protocol/MpService.h>
#include <Library/IoLib.h>

typedef struct {
  UINT16 OffsetLow;
  UINT16 Selector;
  UINT8 Ist;
  UINT8 Attributes;
  UINT16 OffsetMiddle;
  UINT32 OffsetHigh;
  UINT32 Reserved;
} IDT_GATE;

STATIC_ASSERT (sizeof (IDT_GATE) == 16, "X64 IDT gate must be 16 bytes");
STATIC_ASSERT (sizeof (IA32_DESCRIPTOR) == 10 &&
               OFFSET_OF (IA32_DESCRIPTOR, Limit) == 0 &&
               OFFSET_OF (IA32_DESCRIPTOR, Base) == 2,
               "IA32_DESCRIPTOR must match 10-byte LIDT operand");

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
  UINT64 OrigBase;
  UINT16 OrigLimit;
  UINT16 CurrentCs;
  UINT16 GateSelector;
  UINT8 GateIst;
  UINT8 GateAttr;
  UINT32 GateReserved;
  UINT64 GateOffset;
  BOOLEAN CanChain;
  BOOLEAN Observed;
} IDT_INFO;

typedef struct {
  BOOLEAN PermitNative;
  BOOLEAN Tcg;
  BOOLEAN GuardReady;
  BOOLEAN VirtualGpObserved;
  BOOLEAN EmptyGateGpObserved;
  UINT32 Signature;
  UINT32 Leaf6[4];
  UINT32 Leaf7[4];
  UINT32 Topology[2][4];
  UINT64 Tsc;
  IDT_INFO Idt;
  READING Regs[ARRAY_SIZE (mRegisters)];
} CPU_SAMPLE;

// Only one CPU may run GuardedReads at a time (strictly serialized BSP/AP calls).
// Keeping PrivateIdt static avoids 4 KiB stack pressure on firmware AP stacks.
STATIC IDT_GATE mPrivateIdt[256];
UINTN gC612OriginalGp;
IA32_DESCRIPTOR gC612OriginalIdtr;
BOOLEAN EFIAPI C612ReadMsr (UINT32 Index, UINT64 *Value);
VOID EFIAPI C612GpHandler (VOID);

STATIC VOID InstallGpGate (IDT_GATE *Gate, UINT16 Selector, UINTN Handler)
{
  Gate->OffsetLow = (UINT16)Handler;
  Gate->Selector = Selector;
  Gate->Ist = 0;
  Gate->Attributes = 0x8E;
  Gate->OffsetMiddle = (UINT16)(Handler >> 16);
  Gate->OffsetHigh = (UINT32)(Handler >> 32);
  Gate->Reserved = 0;
}

STATIC BOOLEAN GuardedReads (
  READING *Regs,
  UINTN Count,
  BOOLEAN Tcg,
  BOOLEAN *TestFault,
  BOOLEAN *EmptyGateFault,
  IDT_INFO *Info
  )
{
  IA32_DESCRIPTOR Original;
  IA32_DESCRIPTOR Current, Restored;
  IDT_GATE *Gate = &mPrivateIdt[13];
  UINTN Handler = (UINTN)C612GpHandler;
  UINTN CopySize = 0;
  UINTN Index;
  UINT16 CurrentCs;
  UINT64 OrigOffset = 0;
  BOOLEAN CanChain = FALSE;
  BOOLEAN Interrupts;
  UINT64 Unused;

  Interrupts = SaveAndDisableInterrupts ();
  AsmReadIdtr (&Original);
  CurrentCs = AsmReadCs ();
  ZeroMem (mPrivateIdt, sizeof (mPrivateIdt));
  if (Original.Base != 0) {
    UINTN OrigSize = (UINTN)Original.Limit + 1;
    CopySize = MIN (OrigSize, sizeof (mPrivateIdt));
    CopyMem (mPrivateIdt, (CONST VOID *)Original.Base, CopySize);
  }
  if (CopySize >= 14 * sizeof (*Gate)) {
    OrigOffset = ((UINT64)Gate->OffsetHigh << 32) |
                 ((UINT64)Gate->OffsetMiddle << 16) | Gate->OffsetLow;
    CanChain = (BOOLEAN)((Gate->Attributes & 0x9E) == 0x8E &&
                         Gate->Selector == CurrentCs &&
                         OrigOffset != 0 &&
                         Gate->Reserved == 0 &&
                         (Gate->Ist & 0xF8) == 0);
  }
  if (Info != NULL) {
    Info->OrigBase = Original.Base;
    Info->OrigLimit = Original.Limit;
    Info->CurrentCs = CurrentCs;
    Info->GateSelector = CopySize >= 14 * sizeof (*Gate) ? Gate->Selector : 0;
    Info->GateIst = CopySize >= 14 * sizeof (*Gate) ? Gate->Ist : 0;
    Info->GateAttr = CopySize >= 14 * sizeof (*Gate) ? Gate->Attributes : 0;
    Info->GateReserved = CopySize >= 14 * sizeof (*Gate) ? Gate->Reserved : 0;
    Info->GateOffset = OrigOffset;
    Info->CanChain = CanChain;
    Info->Observed = TRUE;
  }

  gC612OriginalGp = CanChain ? (UINTN)OrigOffset : 0;
  gC612OriginalIdtr = Original;
  InstallGpGate (Gate, CurrentCs, Handler);
  Current.Base = (UINTN)mPrivateIdt;
  Current.Limit = (UINT16)(MAX (CopySize, 14 * sizeof (*Gate)) - 1);
  AsmWriteIdtr (&Current);

  if (Tcg && TestFault != NULL) {
    // Q35/qemu64 has x2APIC disabled. This deliberate fault is virtual-only.
    *TestFault = (BOOLEAN)!C612ReadMsr (0x802, &Unused);
  }
  for (Index = 0; Index < Count; ++Index) {
    Regs[Index].Valid = C612ReadMsr (Regs[Index].Index, &Regs[Index].Value);
  }
  if (Tcg && EmptyGateFault != NULL) {
    // Virtual-only self-test: prove #GP recovery works with a completely blank firmware IDT.
    ZeroMem (mPrivateIdt, sizeof (mPrivateIdt));
    gC612OriginalGp = 0;
    InstallGpGate (Gate, CurrentCs, Handler);
    Current.Limit = (UINT16)(14 * sizeof (*Gate) - 1);
    AsmWriteIdtr (&Current);
    *EmptyGateFault = (BOOLEAN)!C612ReadMsr (0x802, &Unused);
  }

  AsmWriteIdtr (&Original);
  AsmReadIdtr (&Restored);
  gC612OriginalGp = 0;
  SetInterruptState (Interrupts);
  return (BOOLEAN)(Restored.Base == Original.Base && Restored.Limit == Original.Limit &&
                   GetInterruptState () == Interrupts);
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
                                     Sample->Tcg, &Sample->VirtualGpObserved,
                                     &Sample->EmptyGateGpObserved, &Sample->Idt);
}

#if V4_TEST
STATIC VOID Fixture (CPU_SAMPLE *Sample, BOOLEAN Haswell)
{
  UINTN Index;
  Sample->Signature = Haswell ? V3_SIGNATURE : V4_SIGNATURE;
  for (Index = 0; Index < ARRAY_SIZE (mRegisters); ++Index) {
    READING *Reg = &Sample->Regs[Index];
    Reg->Valid = TRUE;
    switch (Reg->Index) {
      case 0x035: Reg->Value = 0x00100020; break;
      case 0x08B: Reg->Value = 0x0B00002E00000000ULL; break;
      case 0x0CE: Reg->Value = 0x20080C3BF2811A00ULL; break;
      case 0x1AC: Reg->Value = Haswell ? 0 : BIT63; break;
      case 0x1AF: Reg->Value = Haswell ? BIT63 : 0; break;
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
  if (Get (Sample, 0x13A, &Value)) {
    Line ("  BOOT_GUARD raw=%016lx nem=%u verified=%u measured=%u facb=%u",
          Value, (Value & BIT0) != 0, (Value & BIT4) != 0,
          (Value & BIT5) != 0, (Value & BIT6) != 0);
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
  if (Sample->Idt.Observed) {
    Line ("  IDT orig_base=%016lx orig_limit=%04x cs=%04x g13_sel=%04x g13_ist=%02x g13_attr=%02x g13_rsv=%08x g13_off=%016lx chain=%u",
          Sample->Idt.OrigBase, Sample->Idt.OrigLimit, Sample->Idt.CurrentCs,
          Sample->Idt.GateSelector, Sample->Idt.GateIst, Sample->Idt.GateAttr,
          Sample->Idt.GateReserved, Sample->Idt.GateOffset, Sample->Idt.CanChain);
  }
  if (!Sample->GuardReady) {
    Line ("  MSR skipped (target gate or IDT restore failed)");
    return;
  }
  if (Sample->Tcg) {
    Line ("  TCG guarded_fault_recovered=%u empty_gate_recovered=%u",
          Sample->VirtualGpObserved, Sample->EmptyGateGpObserved);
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

BOOLEAN CaptureCpus (PROBE *Probe)
{
  EFI_MP_SERVICES_PROTOCOL *Mp;
  EFI_PROCESSOR_INFORMATION Info;
  UINTN Total = 0, Enabled = 0, Bsp = 0, Order, Cpu, Index, Count;
  UINTN Sampled = 0, Guarded = 0;
  EFI_STATUS Status;
  CPU_SAMPLE Sample;
  BOOLEAN Topology, Complete = TRUE;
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
      Complete = FALSE;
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
    Fixture (&Sample, (BOOLEAN)(Probe->Layout && Probe->Setup[0x179] == 0));
#endif
    if (Probe->Native && Sample.Signature != Probe->Signature) {
      Complete = FALSE;
    }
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
  return (BOOLEAN)(Complete && Topology && Sampled == Enabled && Guarded == Enabled);
}

#define PM_HZ 3579545U

STATIC UINT64 Rate (UINT64 Delta, UINT32 Ticks)
{
  if (Ticks == 0 || Delta > MAX_UINT64 / PM_HZ) {
    return 0;
  }
  return Delta * PM_HZ / Ticks;
}

enum { Aperf, Mperf, PerfStatus, Request, Reason, Energy, Thermal, WindowSize };
STATIC CONST UINT32 mWindowIds[WindowSize] = {0xE8, 0xE7, 0x198, 0x199, 0x690, 0x611, 0x19C};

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
  return GuardedReads (Window->Registers, WindowSize, FALSE, NULL, NULL, NULL);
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
}
#endif
