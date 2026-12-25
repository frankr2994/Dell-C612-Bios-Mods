/** @file
  Board-agnostic Haswell-EP v3 (CPUID 0x306F2) Turbo Boost Unlock (TBU),
  FIVR OC Mailbox undervolt, and BSP+AP late microcode loader reference.

  Zero board-specific NVRAM, FV, or OEM dependencies.
  Compile-time write-locked by default (TBU_V3_ALLOW_HW_WRITE == 0).
**/

#include "TbuV3.h"

#include <Protocol/MpService.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>

STATIC
UINT32
ReadCurrentMicrocodeRev (
  VOID
  )
{
  UINT64  Sign;

  AsmWriteMsr64 (TBU_MSR_IA32_BIOS_SIGN_ID, 0);
  AsmCpuid (1, NULL, NULL, NULL, NULL);
  Sign = AsmReadMsr64 (TBU_MSR_IA32_BIOS_SIGN_ID);
  return (UINT32)RShiftU64 (Sign, 32);
}

STATIC
UINT32
EncodeSignedOffset1024 (
  IN INT16  OffsetMv
  )
{
  //
  // Signed 11-bit offset in 1/1024 V units, placed in bits [31:21] of MSR 0x150.
  // Round to nearest integer unit: round(OffsetMv * 1024 / 1000).
  //
  INT32  Units;

  if (OffsetMv >= 0) {
    Units = (OffsetMv * 1024 + 500) / 1000;
  } else {
    Units = -(((-OffsetMv) * 1024 + 500) / 1000);
  }

  return ((UINT32)(Units & 0x7FF)) << 21;
}

#if TBU_V3_ALLOW_HW_WRITE
STATIC
BOOLEAN
OcMailboxTransact (
  IN  UINT8   Command,
  IN  UINT8   Domain,
  IN  UINT32  WriteData,
  OUT UINT32  *ReadData  OPTIONAL,
  OUT UINT8   *Status    OPTIONAL
  )
{
  UINT64  Value;
  UINTN   Poll;

  Value = BIT63 |
          LShiftU64 ((UINT64)Domain, 40) |
          LShiftU64 ((UINT64)Command, 32) |
          (UINT64)WriteData;

  AsmWriteMsr64 (TBU_MSR_OC_MAILBOX, Value);

  for (Poll = 0; Poll < TBU_OC_MAILBOX_POLL_MAX; Poll++) {
    Value = AsmReadMsr64 (TBU_MSR_OC_MAILBOX);
    if ((Value & BIT63) == 0) {
      if (ReadData != NULL) {
        *ReadData = (UINT32)(Value & 0xFFFFFFFFULL);
      }
      if (Status != NULL) {
        *Status = (UINT8)(RShiftU64 (Value, 32) & 0xFFU);
      }
      return TRUE;
    }
    CpuPause ();
  }

  return FALSE;
}
#endif

typedef struct {
  UINT32  CpuSignature;
  UINT8   PlatformId;
  UINT32  MicrocodeRev;
  UINT64  FlexRatioMsr;
  UINT64  PlatformInfoMsr;
  UINT64  TurboLimit[3];
} CPU_INSPECT_JOB;

STATIC
VOID
EFIAPI
InspectCpuWorker (
  IN OUT VOID  *Buffer
  )
{
  CPU_INSPECT_JOB  *Job = (CPU_INSPECT_JOB *)Buffer;
  UINT32           Sig  = 0;

  AsmCpuid (1, &Sig, NULL, NULL, NULL);
  Job->CpuSignature    = Sig;
  Job->PlatformId      = (UINT8)(RShiftU64 (AsmReadMsr64 (TBU_MSR_IA32_PLATFORM_ID), 50) & 0x7U);
  Job->MicrocodeRev    = ReadCurrentMicrocodeRev ();
  Job->FlexRatioMsr    = AsmReadMsr64 (TBU_MSR_FLEX_RATIO);
  Job->PlatformInfoMsr = AsmReadMsr64 (TBU_MSR_PLATFORM_INFO);
  Job->TurboLimit[0]   = AsmReadMsr64 (TBU_MSR_TURBO_RATIO_LIMIT);
  Job->TurboLimit[1]   = AsmReadMsr64 (TBU_MSR_TURBO_RATIO_LIMIT1);
  Job->TurboLimit[2]   = AsmReadMsr64 (TBU_MSR_TURBO_RATIO_LIMIT2);
}

STATIC
INTN
FindOrAddPackage (
  IN OUT TBU_V3_SYSTEM_STATE  *State,
  IN     UINT32               PackageId
  )
{
  UINTN  I;

  for (I = 0; I < State->PackageCount; I++) {
    if (State->Packages[I].PackageId == PackageId) {
      return (INTN)I;
    }
  }

  if (State->PackageCount >= TBU_V3_MAX_PACKAGES) {
    return -1;
  }

  I = State->PackageCount++;
  ZeroMem (&State->Packages[I], sizeof (State->Packages[I]));
  State->Packages[I].PackageId         = PackageId;
  State->Packages[I].AllThreadsRevZero = TRUE;
  return (INTN)I;
}

EFI_STATUS
EFIAPI
TbuV3Inspect (
  OUT TBU_V3_SYSTEM_STATE  *State
  )
{
  EFI_MP_SERVICES_PROTOCOL   *Mp;
  EFI_PROCESSOR_INFORMATION  Info;
  EFI_STATUS                 Status;
  UINTN                      Total, Enabled, Bsp, I, Cpu;
  CPU_INSPECT_JOB            Job;
  INTN                       PkgIdx;

  if (State == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  ZeroMem (State, sizeof (*State));

  Status = gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = Mp->GetNumberOfProcessors (Mp, &Total, &Enabled);
  if (EFI_ERROR (Status) || Total == 0) {
    return EFI_DEVICE_ERROR;
  }

  Status = Mp->WhoAmI (Mp, &Bsp);
  if (EFI_ERROR (Status) || Bsp >= Total) {
    return EFI_DEVICE_ERROR;
  }

  State->LogicalCpuCount = Enabled;

  for (I = 0; I < Total; I++) {
    Cpu = (I == 0) ? Bsp : ((I <= Bsp) ? (I - 1) : I);
    if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info)) ||
        ((Info.StatusFlag & PROCESSOR_ENABLED_BIT) == 0)) {
      continue;
    }

    ZeroMem (&Job, sizeof (Job));
    if (Cpu == Bsp) {
      InspectCpuWorker (&Job);
    } else {
      Status = Mp->StartupThisAP (Mp, InspectCpuWorker, Cpu, NULL, 1000000, &Job, NULL);
      if (EFI_ERROR (Status)) {
        return Status;
      }
    }

    PkgIdx = FindOrAddPackage (State, Info.Location.Package);
    if (PkgIdx < 0) {
      return EFI_BUFFER_TOO_SMALL;
    }

    if (!State->Packages[PkgIdx].Valid) {
      State->Packages[PkgIdx].Valid               = TRUE;
      State->Packages[PkgIdx].CpuSignature        = Job.CpuSignature;
      State->Packages[PkgIdx].PlatformId          = Job.PlatformId;
      State->Packages[PkgIdx].MicrocodeRev        = Job.MicrocodeRev;
      State->Packages[PkgIdx].FlexRatioMsr        = Job.FlexRatioMsr;
      State->Packages[PkgIdx].PlatformInfoMsr     = Job.PlatformInfoMsr;
      CopyMem (State->Packages[PkgIdx].TurboLimit, Job.TurboLimit, sizeof (Job.TurboLimit));
      State->Packages[PkgIdx].FactoryOneCoreRatio = (UINT8)(Job.TurboLimit[0] & 0xFFU);
      State->Packages[PkgIdx].SemaphoreSet        = (BOOLEAN)((Job.TurboLimit[2] & BIT63) != 0);
    }

    if (Job.MicrocodeRev != 0) {
      State->Packages[PkgIdx].AllThreadsRevZero = FALSE;
    }
  }

  return EFI_SUCCESS;
}

#if TBU_V3_ALLOW_HW_WRITE
typedef struct {
  CONST TBU_V3_CONFIG  *Config;
  BOOLEAN              Succeeded;
  UINT8                ProgrammedRatio;
  UINT64               FinalTurboLimit[3];
} PKG_APPLY_JOB;

STATIC
VOID
EFIAPI
ApplyPackageWorker (
  IN OUT VOID  *Buffer
  )
{
  PKG_APPLY_JOB  *Job = (PKG_APPLY_JOB *)Buffer;
  UINT64         Old[3], Target[3], Verify;
  UINT32         Caps = 0;
  UINT8          Code = 0xFF;
  UINT8          Ratio;
  UINTN          I;

  Job->Succeeded = FALSE;

  //
  // Re-verify locked 0x306F2 preconditions on this package.
  //
  if ((AsmReadMsr64 (TBU_MSR_FLEX_RATIO) & (BIT20 | BIT19 | BIT18 | BIT17)) != 0) {
    return;
  }

  if (!OcMailboxTransact (TBU_OC_CMD_GET_CAPS, TBU_OC_DOMAIN_CORE, 0, &Caps, &Code) ||
      Code != 0) {
    return;
  }

  for (I = 0; I < 3; I++) {
    Old[I] = AsmReadMsr64 ((UINT32)(TBU_MSR_TURBO_RATIO_LIMIT + I));
  }

  if ((Old[2] & BIT63) != 0) {
    return;
  }

  Ratio = (UINT8)(Old[0] & 0xFFU);
  if (Job->Config->MaxRatioCap != 0 && Job->Config->MaxRatioCap < Ratio) {
    Ratio = Job->Config->MaxRatioCap;
  }

  if (Ratio < TBU_V3_MIN_RATIO || Ratio > TBU_V3_MAX_RATIO || Ratio > (UINT8)(Caps & 0xFFU)) {
    return;
  }

  //
  // Apply optional negative FIVR voltage offsets before ratio activation.
  //
  if (Job->Config->CoreOffsetMv < 0) {
    if (!OcMailboxTransact (TBU_OC_CMD_WRITE_VF, TBU_OC_DOMAIN_CORE,
                            EncodeSignedOffset1024 (Job->Config->CoreOffsetMv), NULL, &Code) ||
        Code != 0) {
      return;
    }
  }
  if (Job->Config->RingOffsetMv < 0) {
    if (!OcMailboxTransact (TBU_OC_CMD_WRITE_VF, TBU_OC_DOMAIN_RING,
                            EncodeSignedOffset1024 (Job->Config->RingOffsetMv), NULL, &Code) ||
        Code != 0) {
      return;
    }
  }
  if (Job->Config->SaOffsetMv < 0) {
    if (!OcMailboxTransact (TBU_OC_CMD_WRITE_VF, TBU_OC_DOMAIN_SA,
                            EncodeSignedOffset1024 (Job->Config->SaOffsetMv), NULL, &Code) ||
        Code != 0) {
      return;
    }
  }

  Target[0] = 0x0101010101010101ULL * (UINT64)Ratio;
  Target[1] = Target[0];
  Target[2] = (Old[2] & ~0xFFFFULL) | (Target[0] & 0xFFFFULL) | BIT63;

  for (I = 0; I < 3; I++) {
    AsmWriteMsr64 ((UINT32)(TBU_MSR_TURBO_RATIO_LIMIT + I), Target[I]);
    Verify = AsmReadMsr64 ((UINT32)(TBU_MSR_TURBO_RATIO_LIMIT + I));
    if (Verify != Target[I]) {
      //
      // Best-effort rollback of prior turbo ratio table.
      //
      for (I = 0; I < 3; I++) {
        AsmWriteMsr64 ((UINT32)(TBU_MSR_TURBO_RATIO_LIMIT + I), Old[I]);
      }
      return;
    }
  }

  Job->ProgrammedRatio = Ratio;
  CopyMem (Job->FinalTurboLimit, Target, sizeof (Target));
  Job->Succeeded = TRUE;
}
#endif

EFI_STATUS
EFIAPI
TbuV3Apply (
  IN  CONST TBU_V3_CONFIG  *Config,
  OUT TBU_V3_SYSTEM_STATE  *State
  )
{
  EFI_STATUS  Status;
  UINTN       I;

  if (Config == NULL || State == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  //
  // Reject positive voltage offsets or offsets beyond conservative clamps.
  //
  if (Config->CoreOffsetMv > 0 || Config->CoreOffsetMv < -TBU_V3_MAX_CORE_UNDERVOLT_MV ||
      Config->RingOffsetMv > 0 || Config->RingOffsetMv < -TBU_V3_MAX_RING_UNDERVOLT_MV ||
      Config->SaOffsetMv   > 0 || Config->SaOffsetMv   < -TBU_V3_MAX_SA_UNDERVOLT_MV) {
    return EFI_INVALID_PARAMETER;
  }

  Status = TbuV3Inspect (State);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (State->PackageCount == 0) {
    return EFI_NOT_FOUND;
  }

  //
  // Verify every package is a locked 0x306F2 at microcode rev 0 with unlocked
  // OC state and unset semaphore before writing anything.
  //
  for (I = 0; I < State->PackageCount; I++) {
    TBU_V3_PACKAGE_STATE  *Pkg = &State->Packages[I];
    if (!Pkg->Valid ||
        Pkg->CpuSignature != TBU_V3_CPUID_HASWELL_EP ||
        !Pkg->AllThreadsRevZero ||
        (Pkg->FlexRatioMsr & (BIT20 | BIT19 | BIT18 | BIT17)) != 0 ||
        Pkg->SemaphoreSet) {
      return EFI_UNSUPPORTED;
    }
  }

#if !TBU_V3_ALLOW_HW_WRITE
  return EFI_ACCESS_DENIED;
#else
  {
    EFI_MP_SERVICES_PROTOCOL   *Mp;
    EFI_PROCESSOR_INFORMATION  Info;
    UINTN                      Total, Enabled, Bsp, Cpu, P;
    BOOLEAN                    PkgDone[TBU_V3_MAX_PACKAGES];
    PKG_APPLY_JOB              Job;

    ZeroMem (PkgDone, sizeof (PkgDone));
    Status = gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp);
    if (EFI_ERROR (Status)) {
      return Status;
    }
    Status = Mp->GetNumberOfProcessors (Mp, &Total, &Enabled);
    if (EFI_ERROR (Status)) {
      return Status;
    }
    Status = Mp->WhoAmI (Mp, &Bsp);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    for (I = 0; I < Total; I++) {
      Cpu = (I == 0) ? Bsp : ((I <= Bsp) ? (I - 1) : I);
      if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info)) ||
          ((Info.StatusFlag & PROCESSOR_ENABLED_BIT) == 0)) {
        continue;
      }

      for (P = 0; P < State->PackageCount; P++) {
        if (State->Packages[P].PackageId == Info.Location.Package) {
          break;
        }
      }
      if (P >= State->PackageCount || PkgDone[P]) {
        continue;
      }

      ZeroMem (&Job, sizeof (Job));
      Job.Config = Config;
      if (Cpu == Bsp) {
        ApplyPackageWorker (&Job);
      } else {
        Status = Mp->StartupThisAP (Mp, ApplyPackageWorker, Cpu, NULL, 1000000, &Job, NULL);
        if (EFI_ERROR (Status)) {
          return Status;
        }
      }

      if (!Job.Succeeded) {
        return EFI_DEVICE_ERROR;
      }

      PkgDone[P]                        = TRUE;
      State->Packages[P].Applied        = TRUE;
      State->Packages[P].ProgrammedRatio = Job.ProgrammedRatio;
      State->Packages[P].SemaphoreSet   = TRUE;
      CopyMem (State->Packages[P].TurboLimit, Job.FinalTurboLimit, sizeof (Job.FinalTurboLimit));
    }

    return EFI_SUCCESS;
  }
#endif
}

EFI_STATUS
EFIAPI
TbuV3ValidateMicrocode (
  IN  CONST VOID  *Image,
  IN  UINTN       ImageSize,
  IN  UINT8       PlatformId,
  OUT UINT32      *UpdateRevision  OPTIONAL
  )
{
  CONST INTEL_MICROCODE_HEADER  *Hdr;

  if (Image == NULL || ImageSize < sizeof (INTEL_MICROCODE_HEADER) || (ImageSize & 3) != 0) {
    return EFI_INVALID_PARAMETER;
  }

  Hdr = (CONST INTEL_MICROCODE_HEADER *)Image;
  if (Hdr->HeaderVersion != 1U ||
      Hdr->LoaderRevision != 1U ||
      Hdr->ProcessorSignature != TBU_V3_CPUID_HASWELL_EP ||
      Hdr->TotalSize != ImageSize ||
      Hdr->DataSize != (ImageSize - sizeof (INTEL_MICROCODE_HEADER)) ||
      (Hdr->ProcessorFlags & (1U << (PlatformId & 7U))) == 0 ||
      CalculateSum32 ((CONST UINT32 *)Image, ImageSize) != 0) {
    return EFI_SECURITY_VIOLATION;
  }

  if (UpdateRevision != NULL) {
    *UpdateRevision = Hdr->UpdateRevision;
  }

  return EFI_SUCCESS;
}

#if TBU_V3_ALLOW_HW_WRITE
typedef struct {
  CONST UINT8  *Payload;
  UINT32       TargetRev;
  BOOLEAN      Passed;
} UCODE_LOAD_JOB;

STATIC
VOID
EFIAPI
LateLoadCpuWorker (
  IN OUT VOID  *Buffer
  )
{
  UCODE_LOAD_JOB  *Job = (UCODE_LOAD_JOB *)Buffer;
  UINT32          Rev;

  Job->Passed = FALSE;
  if (((UINTN)Job->Payload & 0xFU) != 0) {
    return;
  }

  Rev = ReadCurrentMicrocodeRev ();
  if (Rev < Job->TargetRev) {
    AsmWriteMsr64 (TBU_MSR_IA32_BIOS_UPDT_TRIG, (UINT64)(UINTN)Job->Payload);
    Rev = ReadCurrentMicrocodeRev ();
    if (Rev != Job->TargetRev) {
      return;
    }
  }

  Job->Passed = TRUE;
}
#endif

EFI_STATUS
EFIAPI
TbuV3LateLoadMicrocode (
  IN  CONST VOID  *Image,
  IN  UINTN       ImageSize
  )
{
  TBU_V3_SYSTEM_STATE  State;
  EFI_STATUS           Status;
  UINT32               TargetRev = 0;
  UINTN                I;

  Status = TbuV3Inspect (&State);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (I = 0; I < State.PackageCount; I++) {
    Status = TbuV3ValidateMicrocode (Image, ImageSize, State.Packages[I].PlatformId, &TargetRev);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

#if !TBU_V3_ALLOW_HW_WRITE
  return EFI_ACCESS_DENIED;
#else
  {
    EFI_MP_SERVICES_PROTOCOL   *Mp;
    EFI_PROCESSOR_INFORMATION  Info;
    UINTN                      Total, Enabled, Bsp, Cpu;
    UINT8                      *AlignedCopy;
    UCODE_LOAD_JOB             Job;

    AlignedCopy = AllocatePages (EFI_SIZE_TO_PAGES (ImageSize));
    if (AlignedCopy == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }
    CopyMem (AlignedCopy, Image, ImageSize);

    Status = gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp);
    if (!EFI_ERROR (Status)) {
      Status = Mp->GetNumberOfProcessors (Mp, &Total, &Enabled);
    }
    if (!EFI_ERROR (Status)) {
      Status = Mp->WhoAmI (Mp, &Bsp);
    }

    if (!EFI_ERROR (Status)) {
      for (I = 0; I < Total; I++) {
        Cpu = (I == 0) ? Bsp : ((I <= Bsp) ? (I - 1) : I);
        if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info)) ||
            ((Info.StatusFlag & PROCESSOR_ENABLED_BIT) == 0)) {
          continue;
        }

        ZeroMem (&Job, sizeof (Job));
        Job.Payload   = AlignedCopy + sizeof (INTEL_MICROCODE_HEADER);
        Job.TargetRev = TargetRev;
        if (Cpu == Bsp) {
          LateLoadCpuWorker (&Job);
        } else {
          Status = Mp->StartupThisAP (Mp, LateLoadCpuWorker, Cpu, NULL, 1000000, &Job, NULL);
          if (EFI_ERROR (Status)) {
            break;
          }
        }
        if (!Job.Passed) {
          Status = EFI_DEVICE_ERROR;
          break;
        }
      }
    }

    FreePages (AlignedCopy, EFI_SIZE_TO_PAGES (ImageSize));
    return Status;
  }
#endif
}
