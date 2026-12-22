#include <PiDxe.h>
#include "GuiInternal.h"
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

typedef enum { Microcode, Flex, Power, Ring, Mailbox, RegisterCount } CPU_REGISTER;
STATIC CONST UINT32 mRegisters[] = { 0x8B, 0x194, 0x610, 0x620, 0x150 };

typedef struct {
  BOOLEAN PermitNative;
  UINT32 Signature;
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

  AsmCpuid (1, &Sample->Signature, NULL, NULL, &Features);
  if ((Features & BIT5) == 0 ||
      !Sample->PermitNative || (Sample->Signature != C612_CPUID_HASWELL_EP_V3 &&
                                Sample->Signature != C612_CPUID_BROADWELL_EP_V4)) {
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
  AsmWriteIdtr (&Original);
  SetInterruptState (Interrupts);
}


VOID
ProbePackages (C612_HW_CAPS *Caps, C612_GUI_TELEMETRY *Tel)
{
  EFI_MP_SERVICES_PROTOCOL *Mp;
  EFI_PROCESSOR_INFORMATION Info;
  UINTN Total, Enabled, Bsp;
  UINTN Index;
  CPU_SAMPLE Sample;
  ZeroMem (Tel->Packages, sizeof (Tel->Packages));
  Caps->PackageCount = 0;
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) ||
      EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) || Total > 4096 ||
      EFI_ERROR (Mp->WhoAmI (Mp, &Bsp))) return;
  for (Index = 0; Index < Total; ++Index) {
    UINT32 Package;
    if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Index, &Info)) ||
        !(Info.StatusFlag & PROCESSOR_ENABLED_BIT)) continue;
    Package = Info.Location.Package;
    if (Package >= C612_BOARD_MAX_PACKAGES || Tel->Packages[Package].Present) continue;
    Tel->Packages[Package].Present = TRUE;
    ZeroMem (&Sample, sizeof (Sample));
    Sample.PermitNative = Caps->IsNativeDellC612A34;
#if C612_OVMF_MOCK_BUILD
    if (Caps->IsQemuTcgTestVm) {
      Sample.Signature = Caps->CpuSignature;
      Sample.Valid[Microcode] = Sample.Valid[Flex] = Sample.Valid[Power] = Sample.Valid[Ring] = Sample.Valid[Mailbox] = TRUE;
      Sample.Value[Microcode] = LShiftU64 (Tel->MicrocodeRev, 32);
      Sample.Value[Flex] = Caps->MsrFlexRatio;
      Sample.Value[Power] = Caps->MsrPkgPowerLimit;
      Sample.Value[Ring] = Caps->MsrUncoreRatioLimit;
    } else
#endif
    if (Index == Bsp) {
      ReadCpu (&Sample);
    } else if (EFI_ERROR (Mp->StartupThisAP (Mp, ReadCpu, Index, NULL, 0, &Sample, NULL))) {
      continue;
    }
    Tel->Packages[Package].Signature = Sample.Signature;
    Tel->Packages[Package].Revision = (UINT32)RShiftU64 (Sample.Value[Microcode], 32);
    Tel->Packages[Package].Flex = Sample.Value[Flex];
    Tel->Packages[Package].Power = Sample.Value[Power];
    Tel->Packages[Package].Ring = Sample.Value[Ring];
    Tel->Packages[Package].Mailbox = Sample.Value[Mailbox];
    Tel->Packages[Package].RevisionValid = Sample.Valid[Microcode];
    Tel->Packages[Package].FlexValid = Sample.Valid[Flex];
    Tel->Packages[Package].PowerValid = Sample.Valid[Power];
    Tel->Packages[Package].RingValid = Sample.Valid[Ring];
    Tel->Packages[Package].MailboxValid = Sample.Valid[Mailbox];
    {
      C612_PACKAGE_CAPS *P = &Caps->Packages[Caps->PackageCount];
      C612_HW_CAPS Local;
      ZeroMem (&Local, sizeof (Local));
      Local.CpuSignature = Sample.Signature;
      Local.MsrFlexRatio = Sample.Value[Flex];
      Local.MsrFlexRatioValid = Sample.Valid[Flex];
      P->CpuSignature = Sample.Signature;
      P->Archetype = C612ClassifyCpu (&Local);
      P->LocksValid = (BOOLEAN)(Sample.Valid[Flex] && Sample.Valid[Power]);
      P->OcLocked = (BOOLEAN)((Sample.Value[Flex] & BIT20) != 0);
      P->PowerLocked = (BOOLEAN)((Sample.Value[Power] & BIT63) != 0);
    }
    ++Caps->PackageCount;
  }
  if (C612_BOARD == 7810 && !Tel->Packages[1].Present) {
    Tel->Temps[1].Valid = FALSE;
    Tel->Temps[1].HealthStatus = 6;
    Tel->Fans[1].Valid = FALSE;
    Tel->Fans[1].HealthStatus = 6;
  }
}
