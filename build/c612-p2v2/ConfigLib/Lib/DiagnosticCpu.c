#include <PiDxe.h>
#include <C612Diagnostics.h>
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

typedef enum { Microcode, Sacm, Flex, Power, Ring, Mailbox, PlatformInfo, EarlyRegisterCount } CPU_REGISTER;
STATIC CONST UINT32 mRegisters[] = { 0x8B, 0x13A, 0x194, 0x610, 0x620, 0x150, 0xCE,
  0x3A, 0x198, 0x1A2, 0x19C, 0x1B1, 0x1AD, 0x1AE, 0x1AF, 0x606 };

typedef struct {
  BOOLEAN PermitNative;
  BOOLEAN PermitVirtual;
  UINT32 Signature;
  BOOLEAN GuardReady;
  BOOLEAN Full;
  BOOLEAN Valid[ARRAY_SIZE (mRegisters)];
  UINT64 Value[ARRAY_SIZE (mRegisters)];
} CPU_SAMPLE;

// The BSP dispatches one blocking callback at a time. Only that CPU replaces its IDTR.
UINTN gC612DiagnosticOriginalGp;
BOOLEAN EFIAPI C612DiagnosticReadMsr (IN UINT32 Index, OUT UINT64 *Value);
VOID EFIAPI C612DiagnosticGpHandler (VOID);

STATIC VOID EFIAPI ReadCpu (IN VOID *Argument)
{
  CPU_SAMPLE *Sample = Argument;
  IA32_DESCRIPTOR Original;
  IA32_DESCRIPTOR Current;
  IDT_GATE PrivateIdt[256];
  IDT_GATE *Gate = &PrivateIdt[13];
  UINTN Handler = (UINTN)C612DiagnosticGpHandler;
  UINTN Size;
  UINTN Index;
  BOOLEAN Interrupts;
  UINT32 Features;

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
  gC612DiagnosticOriginalGp = ((UINTN)Gate->OffsetHigh << 32) |
                     ((UINTN)Gate->OffsetMiddle << 16) | Gate->OffsetLow;
  Gate->OffsetLow = (UINT16)Handler;
  Gate->OffsetMiddle = (UINT16)(Handler >> 16);
  Gate->OffsetHigh = (UINT32)(Handler >> 32);
  CopyMem (&Current, &Original, sizeof (Current));
  Current.Base = (UINTN)PrivateIdt;
  AsmWriteIdtr (&Current);
  for (Index = 0; Index < (Sample->Full ? ARRAY_SIZE (mRegisters) : EarlyRegisterCount); ++Index) {
    Sample->Valid[Index] = C612DiagnosticReadMsr (mRegisters[Index], &Sample->Value[Index]);
  }
  AsmWriteIdtr (&Original);
  SetInterruptState (Interrupts);
  Sample->GuardReady = TRUE;
}

UINTN C612DiagnosticCpu (C612_DIAG_LINE Line, CONST C612_HW_CAPS *Caps,
                        BOOLEAN Full, OUT C612_DIAG_PCU Samples[2])
{
  EFI_MP_SERVICES_PROTOCOL *Mp;
  EFI_PROCESSOR_INFORMATION Info;
  CPU_SAMPLE Sample;
  UINTN Total, Enabled, Bsp, Cpu, Slot, Index;
  UINTN Count = 0;
  EFI_STATUS Status;

  ZeroMem (Samples, sizeof (*Samples) * 2);
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) ||
      EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) ||
      EFI_ERROR (Mp->WhoAmI (Mp, &Bsp)) || Total > 4096 || Bsp >= Total) {
    Line ("MP Services unavailable\r\n");
    return 0;
  }
  for (Cpu = 0; Cpu < Total; ++Cpu) {
    if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info)) ||
        !(Info.StatusFlag & PROCESSOR_ENABLED_BIT)) continue;
    for (Slot = 0; Slot < Count; ++Slot) {
      if (Samples[Slot].PackageId == Info.Location.Package) break;
    }
    if (Slot != Count) continue;
    if (Count == 2) {
      Line ("MP exceeds C612 package capacity\r\n");
      break;
    }
    ++Count;
    Samples[Slot].PackageId = Info.Location.Package;
    ZeroMem (&Sample, sizeof (Sample));
    Sample.Full = Full;
    Sample.PermitNative = Caps->IsNativeDellC612A34 && !Caps->IsVirtualized;
    Sample.PermitVirtual = Caps->IsVirtualized && Caps->IsQemuTcgTestVm;
    if (Cpu == Bsp) {
      ReadCpu (&Sample);
      Status = EFI_SUCCESS;
    } else {
      Status = Mp->StartupThisAP (Mp, ReadCpu, Cpu, NULL, 0, &Sample, NULL);
    }
    Line ("PACKAGE %u LP=%u CPUID=%08x microcode=%08x valid=%u #GP-guard=%u status=%r\r\n",
          Info.Location.Package, (UINT32)Cpu, Sample.Signature,
          (UINT32)RShiftU64 (Sample.Value[Microcode], 32),
          Sample.Valid[Microcode], Sample.GuardReady, Status);
    if (EFI_ERROR (Status)) continue;
    Line ("  OC lock 194[20]=%u valid=%u, RAPL lock 610[63]=%u valid=%u\r\n",
          (Sample.Value[Flex] & BIT20) != 0, Sample.Valid[Flex],
          (Sample.Value[Power] & BIT63) != 0, Sample.Valid[Power]);
    Samples[Slot].Valid = Sample.Valid[Power];
    Samples[Slot].PowerLimit = Sample.Value[Power];
    for (Index = 1; Index < (Full ? ARRAY_SIZE (mRegisters) : EarlyRegisterCount); ++Index) {
      Line ("  MSR %03x valid=%u value=%016lx\r\n", mRegisters[Index], Sample.Valid[Index], Sample.Value[Index]);
    }
    {
      UINT64 Address;
      if (C612ResolveRaplMirror (Caps, Info.Location.Package, &Address)) {
        Line ("  PCU RAPL low=%08lx high=%08lx ECAM address bits[27:20]=%02x\r\n",
              Address, Address + 4, (UINT32)(Address >> 20) & 0xFF);
      }
    }
  }
  Line ("MP logical=%u enabled=%u packages=%u\r\n", (UINT32)Total, (UINT32)Enabled, (UINT32)Count);
  return Count;
}
