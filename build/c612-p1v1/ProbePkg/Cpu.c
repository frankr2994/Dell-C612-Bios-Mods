#include <PiDxe.h>
#include "Probe.h"
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/MpService.h>

typedef struct {
  UINT16 OffsetLow;
  UINT16 Selector;
  UINT8 Ist;
  UINT8 Attributes;
  UINT16 OffsetMiddle;
  UINT32 OffsetHigh;
  UINT32 Reserved;
} IDT_GATE;

typedef enum { Microcode, Sacm, Flex, Power, Ring, Mailbox, PlatformInfo, RegisterCount } CPU_REGISTER;
STATIC CONST UINT32 mRegisters[] = { 0x8B, 0x13A, 0x194, 0x610, 0x620, 0x150, 0xCE };

typedef struct {
  BOOLEAN PermitNative;
  BOOLEAN PermitVirtual;
  UINT32 Signature;
  BOOLEAN GuardReady;
  BOOLEAN VirtualGpObserved;
  BOOLEAN Valid[RegisterCount];
  UINT64 Value[RegisterCount];
} CPU_SAMPLE;

// The BSP dispatches one blocking callback at a time. Only that CPU replaces its IDTR.
UINTN gC612OriginalGp;
BOOLEAN EFIAPI C612ReadMsr (IN UINT32 Index, OUT UINT64 *Value);
VOID EFIAPI C612GpHandler (VOID);

STATIC VOID EFIAPI ReadCpu (IN VOID *Argument)
{
  CPU_SAMPLE *Sample = Argument;
  IA32_DESCRIPTOR Original;
  IA32_DESCRIPTOR Current;
  IDT_GATE PrivateIdt[256];
  IDT_GATE *Gate = &PrivateIdt[13];
  UINTN Handler = (UINTN)C612GpHandler;
  UINTN Size;
  UINTN Index;
  BOOLEAN Interrupts;
  UINT32 Features;
  UINT64 Unused;

  AsmCpuid (1, &Sample->Signature, NULL, NULL, &Features);
  if ((Features & BIT5) == 0 ||
      (!Sample->PermitVirtual &&
       (!Sample->PermitNative ||
        (Sample->Signature != C612_CPUID_HASWELL_EP_V3 &&
         Sample->Signature != C612_CPUID_BROADWELL_EP_V4)))) {
    return;
  }
  Interrupts = SaveAndDisableInterrupts ();
  AsmReadIdtr (&Original);
  Size = (UINTN)Original.Limit + 1;
  if (Original.Base == 0 || Size < 14 * sizeof (*Gate) || Size > sizeof (PrivateIdt)) {
    SetInterruptState (Interrupts);
    return;
  }
  CopyMem (PrivateIdt, (CONST VOID *)Original.Base, Size);
  if ((Gate->Attributes & 0x9E) != 0x8E || Gate->Selector != AsmReadCs ()) {
    SetInterruptState (Interrupts);
    return;
  }
  gC612OriginalGp = ((UINTN)Gate->OffsetHigh << 32) |
                     ((UINTN)Gate->OffsetMiddle << 16) | Gate->OffsetLow;
  Gate->OffsetLow = (UINT16)Handler;
  Gate->OffsetMiddle = (UINT16)(Handler >> 16);
  Gate->OffsetHigh = (UINT32)(Handler >> 32);
  CopyMem (&Current, &Original, sizeof (Current));
  Current.Base = (UINTN)PrivateIdt;
  AsmWriteIdtr (&Current);
  for (Index = 0; Index < ARRAY_SIZE (mRegisters); ++Index) {
    Sample->Valid[Index] = C612ReadMsr (mRegisters[Index], &Sample->Value[Index]);
  }
  if (Sample->PermitVirtual) {
    // The Q35 qemu64 fixture leaves x2APIC disabled. Reading its ID MSR faults.
    Sample->VirtualGpObserved = (BOOLEAN)!C612ReadMsr (0x802, &Unused);
  }
  AsmWriteIdtr (&Original);
  SetInterruptState (Interrupts);
  Sample->GuardReady = TRUE;
}

STATIC VOID RecordPackage (
  IN OUT C612_HW_CAPS *Caps,
  IN OUT C612_PCU_SAMPLE Samples[2],
  IN UINT32 PackageId,
  IN CONST CPU_SAMPLE *Sample
  )
{
  UINTN Index;
  C612_PACKAGE_CAPS *Package;
  C612_HW_CAPS Local;
  BOOLEAN Valid = (BOOLEAN)(Sample->Valid[Flex] && Sample->Valid[Power]);

  ZeroMem (&Local, sizeof (Local));
  Local.CpuSignature = Sample->Signature;
  Local.MsrFlexRatioValid = Sample->Valid[Flex];
  Local.MsrFlexRatio = Sample->Value[Flex];
  for (Index = 0; Index < Caps->PackageCount && Index < ARRAY_SIZE (Caps->Packages); ++Index) {
    if (Samples[Index].PackageId == PackageId) {
      break;
    }
  }
  if (Index == ARRAY_SIZE (Caps->Packages)) {
    Caps->PackageCount = ARRAY_SIZE (Caps->Packages) + 1;
    return;
  }
  Package = &Caps->Packages[Index];
  if (Index == Caps->PackageCount) {
    ++Caps->PackageCount;
    Samples[Index].PackageId = PackageId;
    Samples[Index].PowerLimit = Sample->Value[Power];
    Samples[Index].Valid = Sample->Valid[Power];
    Package->CpuSignature = Sample->Signature;
    Package->Archetype = C612ClassifyCpu (&Local);
    Package->LocksValid = Valid;
  } else {
    Samples[Index].Valid &= (BOOLEAN)(Sample->Valid[Power] && Samples[Index].PowerLimit == Sample->Value[Power]);
    Package->LocksValid &= (BOOLEAN)(Valid && Package->CpuSignature == Sample->Signature &&
                                      Package->Archetype == C612ClassifyCpu (&Local));
  }
  Package->OcLocked |= (BOOLEAN)(Sample->Valid[Flex] && (Sample->Value[Flex] & BIT20) != 0);
  Package->PowerLocked |= (BOOLEAN)(Sample->Valid[Power] && (Sample->Value[Power] & BIT63) != 0);
}

VOID ProbeCpus (IN OUT C612_HW_CAPS *Caps, OUT C612_PCU_SAMPLE Samples[2])
{
  EFI_MP_SERVICES_PROTOCOL *Mp;
  EFI_PROCESSOR_INFORMATION Info;
  UINTN Total;
  UINTN Enabled;
  UINTN Bsp;
  UINTN Cpu;
  UINTN Index;
  UINTN Sampled = 0;
  EFI_STATUS Status;
  CPU_SAMPLE Sample;
  C612_PACKAGE_POLICY Policy;

  ZeroMem (Samples, 2 * sizeof (*Samples));
  AsmCpuid (1, &Caps->CpuSignature, NULL, NULL, NULL);
  Status = gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp);
  if (EFI_ERROR (Status) || EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) ||
      Total == 0 || Total > 4096 || Enabled > Total ||
      EFI_ERROR (Mp->WhoAmI (Mp, &Bsp)) || Bsp >= Total) {
    Line ("MP Services unavailable or inconsistent; package evidence incomplete\r\n");
    return;
  }
  for (Cpu = 0; Cpu < Total; ++Cpu) {
    Status = Mp->GetProcessorInfo (Mp, Cpu, &Info);
    if (EFI_ERROR (Status)) {
      Line ("CPU %u topology unavailable %r\r\n", (UINT32)Cpu, Status);
      continue;
    }
    Line ("CPU %u package=%u core=%u thread=%u apic=%lx flags=%x\r\n", (UINT32)Cpu,
          Info.Location.Package, Info.Location.Core, Info.Location.Thread, Info.ProcessorId, Info.StatusFlag);
    if ((Info.StatusFlag & PROCESSOR_ENABLED_BIT) == 0) {
      continue;
    }
    ZeroMem (&Sample, sizeof (Sample));
    Sample.PermitNative = Caps->IsNativeDellC612A34;
    Sample.PermitVirtual = Caps->IsQemuTcgTestVm;
    if (Cpu == Bsp) {
      ReadCpu (&Sample);
      Status = EFI_SUCCESS;
    } else {
      Status = Mp->StartupThisAP (Mp, ReadCpu, Cpu, NULL, 0, &Sample, NULL);
    }
    if (EFI_ERROR (Status)) {
      Line ("  CPU sample unavailable %r\r\n", Status);
      continue;
    }
    ++Sampled;
    RecordPackage (Caps, Samples, Info.Location.Package, &Sample);
    Line ("  CPUID=%08x guard=%u microcode_valid=%u microcode=%08x oc_lock_valid=%u oc_lock=%u "
          "power_lock_valid=%u power_lock=%u\r\n", Sample.Signature, Sample.GuardReady,
          Sample.Valid[Microcode], (UINT32)(Sample.Value[Microcode] >> 32), Sample.Valid[Flex],
          (Sample.Value[Flex] & BIT20) != 0, Sample.Valid[Power], (Sample.Value[Power] & BIT63) != 0);
    if (Sample.GuardReady) {
      if (Sample.PermitVirtual) {
        Line ("  QEMU guarded fault recovered=%u\r\n", Sample.VirtualGpObserved);
      }
      for (Index = 0; Index < ARRAY_SIZE (mRegisters); ++Index) {
        Line ("  MSR %03x valid=%u value=%016lx\r\n", mRegisters[Index], Sample.Valid[Index],
              Sample.Value[Index]);
      }
    }
  }
  for (Index = 0; Index < Caps->PackageCount && Index < ARRAY_SIZE (Caps->Packages); ++Index) {
    Caps->Packages[Index].LocksValid &= (BOOLEAN)(Sampled == Enabled);
    Samples[Index].Valid &= (BOOLEAN)(Sampled == Enabled && Caps->PackageCount <= ARRAY_SIZE (Caps->Packages));
    Line ("PACKAGE %u signature=%08x archetype=%a locks_valid=%u oc_lock=%u power_lock=%u\r\n",
          Samples[Index].PackageId, Caps->Packages[Index].CpuSignature,
          C612ArchetypeToString (Caps->Packages[Index].Archetype), Caps->Packages[Index].LocksValid,
          Caps->Packages[Index].OcLocked, Caps->Packages[Index].PowerLocked);
  }
  C612EvaluatePackages (Caps, &Policy);
  Line ("MP total=%u enabled=%u sampled=%u packages=%u topology_valid=%u mixed=%u WithTBU=%u\r\n",
        (UINT32)Total, (UINT32)Enabled, (UINT32)Sampled, (UINT32)Caps->PackageCount,
        Policy.TopologyValid, Policy.MixedCpu, Policy.WithTbuAvailable);
}
