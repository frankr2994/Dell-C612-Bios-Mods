/** @file
  Hardware-first capability gating and 6-state Requested-vs-Actual evaluator
  for Dell Precision C612 A34.
**/

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/C612ConfigLib.h>

VOID EFIAPI C612EvaluatePackages (
  IN CONST C612_HW_CAPS *Caps,
  OUT C612_PACKAGE_POLICY *Policy
  )
{
  UINTN Index;
  CONST C612_PACKAGE_CAPS *Package;

  ZeroMem (Policy, sizeof (*Policy));
  if (Caps == NULL || Caps->PackageCount == 0 ||
      Caps->PackageCount > C612_BOARD_MAX_PACKAGES) {
    return;
  }
  Policy->TopologyValid = TRUE;
  Policy->LocksValid = TRUE;
  for (Index = 0; Index < Caps->PackageCount; ++Index) {
    Package = &Caps->Packages[Index];
    if ((Package->CpuSignature == C612_CPUID_HASWELL_EP_V3 &&
         Package->Archetype != C612_CPU_LOCKED_V3 && Package->Archetype != C612_CPU_UNLOCKED_V3) ||
        (Package->CpuSignature == C612_CPUID_BROADWELL_EP_V4 &&
         Package->Archetype != C612_CPU_LOCKED_V4 && Package->Archetype != C612_CPU_UNLOCKED_V4) ||
        (Package->CpuSignature != C612_CPUID_HASWELL_EP_V3 &&
         Package->CpuSignature != C612_CPUID_BROADWELL_EP_V4)) {
      Policy->TopologyValid = FALSE;
    }
    Policy->MixedCpu |= (BOOLEAN)(Package->CpuSignature != Caps->Packages[0].CpuSignature ||
                                  Package->Archetype != Caps->Packages[0].Archetype);
    Policy->LocksValid &= Package->LocksValid;
    Policy->AnyOcLocked |= Package->OcLocked;
    Policy->AnyPowerLocked |= Package->PowerLocked;
  }
  Policy->WithTbuAvailable = (BOOLEAN)(C612_BOARD_WITH_TBU && Policy->TopologyValid &&
    Policy->LocksValid && !Policy->AnyOcLocked &&
    Caps->PackageCount == 1 && Caps->Packages[0].Archetype == C612_CPU_LOCKED_V3);
}

C612_CPU_ARCHETYPE
EFIAPI
C612ClassifyCpu (
  IN CONST C612_HW_CAPS  *Caps
  )
{
  UINT32  OcBins;

  if (Caps == NULL) {
    return C612_CPU_UNKNOWN;
  }

  OcBins = Caps->MsrFlexRatioValid ? (UINT32)((Caps->MsrFlexRatio >> 17) & 0x7U) : 0U;

  if (Caps->CpuSignature == C612_CPUID_BROADWELL_EP_V4) {
    return (OcBins > 0U) ? C612_CPU_UNLOCKED_V4 : C612_CPU_LOCKED_V4;
  }
  if (Caps->CpuSignature == C612_CPUID_HASWELL_EP_V3) {
    return (OcBins > 0U) ? C612_CPU_UNLOCKED_V3 : C612_CPU_LOCKED_V3;
  }
  return C612_CPU_UNKNOWN;
}

CONST CHAR8 *
EFIAPI
C612StateToString (
  IN C612_FIELD_STATE  State
  )
{
  switch (State) {
    case C612_STATE_VERIFIED:    return "Verified";
    case C612_STATE_PENDING:     return "Pending";
    case C612_STATE_LOCKED:      return "Locked";
    case C612_STATE_MISMATCH:    return "Mismatch";
    case C612_STATE_UNSUPPORTED: return "Unsupported";
    case C612_STATE_UNKNOWN:     return "Unknown";
    default:                      return "Invalid";
  }
}

CONST CHAR8 *
EFIAPI
C612ArchetypeToString (
  IN C612_CPU_ARCHETYPE  Arch
  )
{
  switch (Arch) {
    case C612_CPU_LOCKED_V4:   return "locked-v4";
    case C612_CPU_LOCKED_V3:   return "locked-v3";
    case C612_CPU_UNLOCKED_V3: return "unlocked-v3";
    case C612_CPU_UNLOCKED_V4: return "unlocked-v4";
    default:                    return "unknown";
  }
}

STATIC
BOOLEAN
ComputeLiveHardwareActual (
  IN  CONST C612_HW_CAPS  *Caps,
  IN  C612_FIELD_ID       FieldId,
  OUT UINT32               *ActualValue
  )
{
  if (Caps == NULL || ActualValue == NULL) {
    return FALSE;
  }

  switch (FieldId) {
    case C612_FID_OC_LOCK:
      if (!Caps->MsrFlexRatioValid) {
        return FALSE;
      }
      // MSR 0x194 bit 20 == 1 means LOCKED; C75 encodes LOCKED as 0, UNLOCKED as 1.
      *ActualValue = ((Caps->MsrFlexRatio & BIT20) != 0) ? 0U : 1U;
      return TRUE;

    case C612_FID_TURBO_PWR_LIMIT_LOCK:
      if (!Caps->MsrPkgPowerLimitValid) {
        return FALSE;
      }
      *ActualValue = ((Caps->MsrPkgPowerLimit & BIT63) != 0) ? 1U : 0U;
      return TRUE;

    case C612_FID_PL1_WATTS:
      if (!Caps->MsrPkgPowerLimitValid) {
        return FALSE;
      }
      // Standard Grantley RAPL power unit = 1/8 W (shift 3).
      *ActualValue = (UINT32)((Caps->MsrPkgPowerLimit & 0x7FFFU) >> 3);
      return TRUE;

    case C612_FID_PL2_WATTS:
      if (!Caps->MsrPkgPowerLimitValid) {
        return FALSE;
      }
      *ActualValue = (UINT32)(((Caps->MsrPkgPowerLimit >> 32) & 0x7FFFU) >> 3);
      return TRUE;

    case C612_FID_ECC_SUPPORT:
      *ActualValue = Caps->EccActive ? 1U : 0U;
      return TRUE;

    case C612_FID_SETUP_ABOVE_4G:
      *ActualValue = Caps->Mem64ApertureActive ? 1U : 0U;
      return TRUE;

    case C612_FID_CLR_MAX_OC_RATIO:
      if (!Caps->MsrUncoreRatioLimitValid) {
        return FALSE;
      }
      *ActualValue = (UINT32)(Caps->MsrUncoreRatioLimit & 0x7FU);
      return TRUE;

    case C612_FID_CLR_MIN_RATIO:
      if (!Caps->MsrUncoreRatioLimitValid) {
        return FALSE;
      }
      *ActualValue = (UINT32)((Caps->MsrUncoreRatioLimit >> 8) & 0x7FU);
      return TRUE;

    default:
      return FALSE;
  }
}

EFI_STATUS
EFIAPI
C612EvaluateField (
  IN  CONST C612_STORE_SESSION  *Session,
  IN  CONST C612_HW_CAPS        *Caps,
  IN  C612_FIELD_ID             FieldId,
  OUT C612_FIELD_EVAL           *Eval
  )
{
  CONST C612_FIELD_DESC  *Desc;
  C612_CPU_ARCHETYPE     Arch;
  UINT32                  StagedVal;
  UINT32                  CommittedVal;
  UINT32                  DepVal;
  BOOLEAN                 MsrOcLocked;
  BOOLEAN                 IsDirtyField;
  C612_PACKAGE_POLICY     Packages;

  Desc = C612GetFieldDesc (FieldId);
  if (Session == NULL || Caps == NULL || Desc == NULL || Eval == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  ZeroMem (Eval, sizeof (*Eval));
  Eval->Editable = TRUE;
  Eval->Hidden   = FALSE;
  Eval->State    = C612_STATE_UNKNOWN;
  Eval->Reason   = "Awaiting live hardware readback";

  if (!Session->Stores[Desc->Store].Loaded) {
    Eval->Editable = FALSE;
    Eval->Reason   = "VarStore not loaded";
    return EFI_NOT_READY;
  }

  if (EFI_ERROR (C612StoreGetField (Session, FieldId, &StagedVal)) ||
      EFI_ERROR (C612StoreGetOriginalField (Session, FieldId, &CommittedVal)))
  {
    return EFI_DEVICE_ERROR;
  }

  Eval->StagedValue    = StagedVal;
  Eval->CommittedValue = CommittedVal;
  IsDirtyField         = (BOOLEAN)(StagedVal != CommittedVal);

  Arch        = C612ClassifyCpu (Caps);
  MsrOcLocked = (BOOLEAN)(Caps->MsrFlexRatioValid && ((Caps->MsrFlexRatio & BIT20) != 0));

  // Evaluate UI dependency metadata (e.g., Setup +0x2A grayed when Setup +0x70 == 0).
  if (Desc->DepType == C612_DEP_UI_GRAYED_WHEN_EQ && Desc->DepFieldId != C612_FID_NONE) {
    DepVal = 0;
    if (!EFI_ERROR (C612StoreGetField (Session, Desc->DepFieldId, &DepVal)) &&
        DepVal == Desc->DepValue)
    {
      Eval->UiGrayed = TRUE;
    }
  }

  // Compute live hardware actual value if available.
  Eval->ActualValid = ComputeLiveHardwareActual (Caps, FieldId, &Eval->ActualValue);

  // 1. Read-only firmware UI gate (Setup +0x70).
  if ((Desc->Flags & C612_FFLAG_READONLY_UI_GATE) != 0) {
    Eval->Editable = FALSE;
    Eval->State    = C612_STATE_LOCKED;
    Eval->Reason   = "Read-only firmware reference";
    return EFI_SUCCESS;
  }

  if ((Caps->PackageCount != 0 || Caps->IsNativeDellC612A34) &&
      (Desc->Category == C612_CAT_CPU_OC || Desc->Category == C612_CAT_FIVR_VOLTAGE ||
       Desc->Category == C612_CAT_POWER_CURRENT)) {
    C612EvaluatePackages (Caps, &Packages);
    if (!Packages.TopologyValid || Packages.MixedCpu || !Packages.LocksValid ||
        (Desc->Category == C612_CAT_POWER_CURRENT ? Packages.AnyPowerLocked : Packages.AnyOcLocked)) {
      Eval->Editable = FALSE;
      Eval->State = C612_STATE_LOCKED;
      Eval->Reason = "Package capabilities or locks prevent adjustment";
      return EFI_SUCCESS;
    }
  }

  // 2. Capability-unsupported checks (ECC, XMP, CPU archetype).
  if ((Desc->Flags & C612_FFLAG_ECC_CAP_GATED) != 0 && !Caps->EccCapable) {
    Eval->Editable = FALSE;
    Eval->Hidden   = TRUE;
    Eval->State    = C612_STATE_UNSUPPORTED;
    Eval->Reason   = "ECC unsupported by detected CPU/DIMMs";
    return EFI_SUCCESS;
  }

  if ((Desc->Flags & C612_FFLAG_XMP_CAP_GATED) != 0 && !Caps->Xmp20Detected) {
    Eval->Editable = FALSE;
    Eval->Hidden   = TRUE;
    Eval->State    = C612_STATE_UNSUPPORTED;
    Eval->Reason   = "No DDR4 SPD XMP 2.0 profile detected";
    return EFI_SUCCESS;
  }

  // Locked Broadwell-EP v4: hide/lock multiplier & v3-TBU controls.
  if (Arch == C612_CPU_LOCKED_V4) {
    if ((Desc->Flags & C612_FFLAG_REQUIRES_UNLOCKED_CPU) != 0) {
      Eval->Editable = FALSE;
      Eval->Hidden   = TRUE;
      Eval->State    = C612_STATE_LOCKED;
      Eval->Reason   = "Multiplier/OC control locked on Broadwell-EP v4";
      return EFI_SUCCESS;
    }
    if ((Desc->Flags & C612_FFLAG_V3_TBU_CONDITIONAL) != 0) {
      Eval->Editable = FALSE;
      Eval->Hidden   = TRUE;
      Eval->State    = C612_STATE_UNSUPPORTED;
      Eval->Reason   = "v3 TBU/OC control unsupported on locked Broadwell-EP v4";
      return EFI_SUCCESS;
    }
  }

  // Locked Haswell-EP v3: hide unlocked-only multipliers, expose conditional v3 TBU controls.
  if (Arch == C612_CPU_LOCKED_V3) {
    if ((Desc->Flags & C612_FFLAG_REQUIRES_UNLOCKED_CPU) != 0) {
      Eval->Editable = FALSE;
      Eval->Hidden   = TRUE;
      Eval->State    = C612_STATE_LOCKED;
      Eval->Reason   = "Unlocked-SKU control locked on locked Haswell-EP v3";
      return EFI_SUCCESS;
    }
    if ((Desc->Flags & C612_FFLAG_V3_TBU_CONDITIONAL) != 0) {
      Eval->Hidden = FALSE;
      if (IsDirtyField) {
        Eval->State  = C612_STATE_PENDING;
        Eval->Reason = "Staged conditional Haswell-EP v3 TBU edit awaiting commit/reboot";
        return EFI_SUCCESS;
      }
      if (FieldId == C612_FID_OC_LOCK && Eval->ActualValid) {
        if (CommittedVal == Eval->ActualValue) {
          Eval->State  = C612_STATE_VERIFIED;
          Eval->Reason = (CommittedVal == 0U)
                           ? "C75=0 (Lock Enabled) matches MSR 0x194[20]=1"
                           : "C75=1 (Lock Disabled) matches MSR 0x194[20]=0";
        } else {
          Eval->State  = C612_STATE_MISMATCH;
          Eval->Reason = "C75 NVRAM polarity disagrees with live MSR 0x194[20]";
        }
        return EFI_SUCCESS;
      }
      if (MsrOcLocked) {
        Eval->State  = C612_STATE_LOCKED;
        Eval->Reason = "Conditional v3 TBU control currently locked by MSR 0x194[20]=1";
        return EFI_SUCCESS;
      }
    }
  }

  // Pre-DXE memory training gate: non-editable until pre-DXE recovery is verified.
  if ((Desc->Flags & C612_FFLAG_PRE_DXE_MRC_RISK) != 0 && !Caps->PreDxeRecoveryVerified) {
    Eval->Editable = FALSE;
    if (FieldId == C612_FID_ECC_SUPPORT && Eval->ActualValid) {
      BOOLEAN  ReqEccOn = (CommittedVal == 1U || CommittedVal == 2U);
      if ((ReqEccOn && Eval->ActualValue == 1U) || (CommittedVal == 0U && Eval->ActualValue == 0U)) {
        Eval->State  = C612_STATE_VERIFIED;
        Eval->Reason = "ECC matches live IMC MCMTR[2] (edits locked by pre-DXE gate)";
      } else {
        Eval->State  = C612_STATE_MISMATCH;
        Eval->Reason = "ECC setting disagrees with live IMC MCMTR[2]";
      }
      return EFI_SUCCESS;
    }
    Eval->State  = C612_STATE_LOCKED;
    Eval->Reason = "Locked behind pre-DXE recovery gate (DXE watchdog cannot recover MRC hang)";
    return EFI_SUCCESS;
  }

  // 3. Staged (Pending) check.
  if (IsDirtyField) {
    Eval->State  = C612_STATE_PENDING;
    Eval->Reason = "Staged value differs from committed NVRAM (pending commit/reboot)";
    return EFI_SUCCESS;
  }

  // 4. Live hardware Requested-vs-Actual comparison.
  if (Eval->ActualValid) {
    if (FieldId == C612_FID_ECC_SUPPORT) {
      BOOLEAN  Matches = (CommittedVal == 0U) ? (Eval->ActualValue == 0U) : (Eval->ActualValue == 1U);
      Eval->State  = Matches ? C612_STATE_VERIFIED : C612_STATE_MISMATCH;
      Eval->Reason = Matches ? "ECC setting matches live IMC MCMTR[2]"
                             : "ECC setting disagrees with live IMC MCMTR[2]";
      return EFI_SUCCESS;
    }
    if (FieldId == C612_FID_OC_LOCK) {
      if (CommittedVal == Eval->ActualValue) {
        Eval->State  = C612_STATE_VERIFIED;
        Eval->Reason = (CommittedVal == 0U)
                         ? "C75=0 (Lock Enabled) verified against MSR 0x194[20]=1"
                         : "C75=1 (Lock Disabled) verified against MSR 0x194[20]=0";
      } else {
        Eval->State  = C612_STATE_MISMATCH;
        Eval->Reason = "C75 NVRAM disagrees with live MSR 0x194[20]";
      }
      return EFI_SUCCESS;
    }
    if (FieldId == C612_FID_SETUP_ABOVE_4G) {
      if (CommittedVal == Eval->ActualValue) {
        Eval->State  = C612_STATE_VERIFIED;
        Eval->Reason = Eval->UiGrayed
                         ? "Above 4G matches live 64-bit aperture (stock UI grayed by Setup +0x70=0)"
                         : "Above 4G matches live 64-bit aperture";
      } else {
        Eval->State  = C612_STATE_MISMATCH;
        Eval->Reason = Eval->UiGrayed
                         ? "Above 4G NVRAM disagrees with live 64-bit aperture (Setup +0x70=0)"
                         : "Above 4G NVRAM disagrees with live 64-bit aperture";
      }
      return EFI_SUCCESS;
    }

    if (CommittedVal == Eval->ActualValue) {
      Eval->State  = C612_STATE_VERIFIED;
      Eval->Reason = "Committed NVRAM matches live hardware register";
    } else {
      Eval->State  = C612_STATE_MISMATCH;
      Eval->Reason = "Committed NVRAM disagrees with live hardware register";
    }
    return EFI_SUCCESS;
  }

  // 5. Fallback when no direct live hardware register exists (or encoding unverified).
  if ((Desc->Flags & C612_FFLAG_UNVERIFIED_ENCODING) != 0) {
    Eval->State  = C612_STATE_UNKNOWN;
    Eval->Reason = "Encoding/range requires live C612 hardware/PEI confirmation";
  } else {
    Eval->State  = C612_STATE_UNKNOWN;
    Eval->Reason = "No direct live hardware readback register mapped";
  }
  return EFI_SUCCESS;
}
