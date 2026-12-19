/** @file
  Hardware-first capability gating and 6-state Requested-vs-Actual evaluator
  for Dell Precision T5810 A34.
**/

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/T5810ConfigLib.h>

T5810_CPU_ARCHETYPE
EFIAPI
T5810ClassifyCpu (
  IN CONST T5810_HW_CAPS  *Caps
  )
{
  UINT32  OcBins;

  if (Caps == NULL) {
    return T5810_CPU_UNKNOWN;
  }

  OcBins = Caps->MsrFlexRatioValid ? (UINT32)((Caps->MsrFlexRatio >> 17) & 0x7U) : 0U;

  if (Caps->CpuSignature == T5810_CPUID_BROADWELL_EP_V4) {
    return (OcBins > 0U) ? T5810_CPU_UNLOCKED_V4 : T5810_CPU_LOCKED_V4;
  }
  if (Caps->CpuSignature == T5810_CPUID_HASWELL_EP_V3) {
    return (OcBins > 0U) ? T5810_CPU_UNLOCKED_V3 : T5810_CPU_LOCKED_V3;
  }
  return T5810_CPU_UNKNOWN;
}

CONST CHAR8 *
EFIAPI
T5810StateToString (
  IN T5810_FIELD_STATE  State
  )
{
  switch (State) {
    case T5810_STATE_VERIFIED:    return "Verified";
    case T5810_STATE_PENDING:     return "Pending";
    case T5810_STATE_LOCKED:      return "Locked";
    case T5810_STATE_MISMATCH:    return "Mismatch";
    case T5810_STATE_UNSUPPORTED: return "Unsupported";
    case T5810_STATE_UNKNOWN:     return "Unknown";
    default:                      return "Invalid";
  }
}

CONST CHAR8 *
EFIAPI
T5810ArchetypeToString (
  IN T5810_CPU_ARCHETYPE  Arch
  )
{
  switch (Arch) {
    case T5810_CPU_LOCKED_V4:   return "locked-v4";
    case T5810_CPU_LOCKED_V3:   return "locked-v3";
    case T5810_CPU_UNLOCKED_V3: return "unlocked-v3";
    case T5810_CPU_UNLOCKED_V4: return "unlocked-v4";
    default:                    return "unknown";
  }
}

STATIC
BOOLEAN
ComputeLiveHardwareActual (
  IN  CONST T5810_HW_CAPS  *Caps,
  IN  T5810_FIELD_ID       FieldId,
  OUT UINT32               *ActualValue
  )
{
  if (Caps == NULL || ActualValue == NULL) {
    return FALSE;
  }

  switch (FieldId) {
    case T5810_FID_OC_LOCK:
      if (!Caps->MsrFlexRatioValid) {
        return FALSE;
      }
      // MSR 0x194 bit 20 == 1 means LOCKED; C75 encodes LOCKED as 0, UNLOCKED as 1.
      *ActualValue = ((Caps->MsrFlexRatio & BIT20) != 0) ? 0U : 1U;
      return TRUE;

    case T5810_FID_TURBO_PWR_LIMIT_LOCK:
      if (!Caps->MsrPkgPowerLimitValid) {
        return FALSE;
      }
      *ActualValue = ((Caps->MsrPkgPowerLimit & BIT63) != 0) ? 1U : 0U;
      return TRUE;

    case T5810_FID_PL1_WATTS:
      if (!Caps->MsrPkgPowerLimitValid) {
        return FALSE;
      }
      // Standard Grantley RAPL power unit = 1/8 W (shift 3).
      *ActualValue = (UINT32)((Caps->MsrPkgPowerLimit & 0x7FFFU) >> 3);
      return TRUE;

    case T5810_FID_PL2_WATTS:
      if (!Caps->MsrPkgPowerLimitValid) {
        return FALSE;
      }
      *ActualValue = (UINT32)(((Caps->MsrPkgPowerLimit >> 32) & 0x7FFFU) >> 3);
      return TRUE;

    case T5810_FID_ECC_SUPPORT:
      *ActualValue = Caps->EccActive ? 1U : 0U;
      return TRUE;

    case T5810_FID_SETUP_ABOVE_4G:
      *ActualValue = Caps->Mem64ApertureActive ? 1U : 0U;
      return TRUE;

    case T5810_FID_CLR_MAX_OC_RATIO:
      if (!Caps->MsrUncoreRatioLimitValid) {
        return FALSE;
      }
      *ActualValue = (UINT32)(Caps->MsrUncoreRatioLimit & 0x7FU);
      return TRUE;

    case T5810_FID_CLR_MIN_RATIO:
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
T5810EvaluateField (
  IN  CONST T5810_STORE_SESSION  *Session,
  IN  CONST T5810_HW_CAPS        *Caps,
  IN  T5810_FIELD_ID             FieldId,
  OUT T5810_FIELD_EVAL           *Eval
  )
{
  CONST T5810_FIELD_DESC  *Desc;
  T5810_CPU_ARCHETYPE     Arch;
  UINT32                  StagedVal;
  UINT32                  CommittedVal;
  UINT32                  DepVal;
  BOOLEAN                 MsrOcLocked;
  BOOLEAN                 IsDirtyField;

  Desc = T5810GetFieldDesc (FieldId);
  if (Session == NULL || Caps == NULL || Desc == NULL || Eval == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  ZeroMem (Eval, sizeof (*Eval));
  Eval->Editable = TRUE;
  Eval->Hidden   = FALSE;
  Eval->State    = T5810_STATE_UNKNOWN;
  Eval->Reason   = "Awaiting live hardware readback";

  if (!Session->Stores[Desc->Store].Loaded) {
    Eval->Editable = FALSE;
    Eval->Reason   = "VarStore not loaded";
    return EFI_NOT_READY;
  }

  if (EFI_ERROR (T5810StoreGetField (Session, FieldId, &StagedVal)) ||
      EFI_ERROR (T5810StoreGetOriginalField (Session, FieldId, &CommittedVal)))
  {
    return EFI_DEVICE_ERROR;
  }

  Eval->StagedValue    = StagedVal;
  Eval->CommittedValue = CommittedVal;
  IsDirtyField         = (BOOLEAN)(StagedVal != CommittedVal);

  Arch        = T5810ClassifyCpu (Caps);
  MsrOcLocked = (BOOLEAN)(Caps->MsrFlexRatioValid && ((Caps->MsrFlexRatio & BIT20) != 0));

  // Evaluate UI dependency metadata (e.g., Setup +0x2A grayed when Setup +0x70 == 0).
  if (Desc->DepType == T5810_DEP_UI_GRAYED_WHEN_EQ && Desc->DepFieldId != T5810_FID_NONE) {
    DepVal = 0;
    if (!EFI_ERROR (T5810StoreGetField (Session, Desc->DepFieldId, &DepVal)) &&
        DepVal == Desc->DepValue)
    {
      Eval->UiGrayed = TRUE;
    }
  }

  // Compute live hardware actual value if available.
  Eval->ActualValid = ComputeLiveHardwareActual (Caps, FieldId, &Eval->ActualValue);

  // 1. Read-only firmware UI gate (Setup +0x70).
  if ((Desc->Flags & T5810_FFLAG_READONLY_UI_GATE) != 0) {
    Eval->Editable = FALSE;
    Eval->State    = T5810_STATE_LOCKED;
    Eval->Reason   = "Firmware-populated UI gate (SetupPrep); read-only";
    return EFI_SUCCESS;
  }

  // 2. Capability-unsupported checks (ECC, XMP, CPU archetype).
  if ((Desc->Flags & T5810_FFLAG_ECC_CAP_GATED) != 0 && !Caps->EccCapable) {
    Eval->Editable = FALSE;
    Eval->Hidden   = TRUE;
    Eval->State    = T5810_STATE_UNSUPPORTED;
    Eval->Reason   = "ECC unsupported by detected CPU/DIMMs";
    return EFI_SUCCESS;
  }

  if ((Desc->Flags & T5810_FFLAG_XMP_CAP_GATED) != 0 && !Caps->Xmp20Detected) {
    Eval->Editable = FALSE;
    Eval->Hidden   = TRUE;
    Eval->State    = T5810_STATE_UNSUPPORTED;
    Eval->Reason   = "No DDR4 SPD XMP 2.0 profile detected";
    return EFI_SUCCESS;
  }

  // Locked Broadwell-EP v4: hide/lock multiplier & v3-TBU controls.
  if (Arch == T5810_CPU_LOCKED_V4) {
    if ((Desc->Flags & T5810_FFLAG_REQUIRES_UNLOCKED_CPU) != 0) {
      Eval->Editable = FALSE;
      Eval->Hidden   = TRUE;
      Eval->State    = T5810_STATE_LOCKED;
      Eval->Reason   = "Multiplier/OC control locked on Broadwell-EP v4";
      return EFI_SUCCESS;
    }
    if ((Desc->Flags & T5810_FFLAG_V3_TBU_CONDITIONAL) != 0) {
      Eval->Editable = FALSE;
      Eval->Hidden   = TRUE;
      Eval->State    = T5810_STATE_UNSUPPORTED;
      Eval->Reason   = "v3 TBU/OC control unsupported on locked Broadwell-EP v4";
      return EFI_SUCCESS;
    }
  }

  // Locked Haswell-EP v3: hide unlocked-only multipliers, expose conditional v3 TBU controls.
  if (Arch == T5810_CPU_LOCKED_V3) {
    if ((Desc->Flags & T5810_FFLAG_REQUIRES_UNLOCKED_CPU) != 0) {
      Eval->Editable = FALSE;
      Eval->Hidden   = TRUE;
      Eval->State    = T5810_STATE_LOCKED;
      Eval->Reason   = "Unlocked-SKU control locked on locked Haswell-EP v3";
      return EFI_SUCCESS;
    }
    if ((Desc->Flags & T5810_FFLAG_V3_TBU_CONDITIONAL) != 0) {
      Eval->Hidden = FALSE;
      if (IsDirtyField) {
        Eval->State  = T5810_STATE_PENDING;
        Eval->Reason = "Staged conditional Haswell-EP v3 TBU edit awaiting commit/reboot";
        return EFI_SUCCESS;
      }
      if (FieldId == T5810_FID_OC_LOCK && Eval->ActualValid) {
        if (CommittedVal == Eval->ActualValue) {
          Eval->State  = T5810_STATE_VERIFIED;
          Eval->Reason = (CommittedVal == 0U)
                           ? "C75=0 (Lock Enabled) matches MSR 0x194[20]=1"
                           : "C75=1 (Lock Disabled) matches MSR 0x194[20]=0";
        } else {
          Eval->State  = T5810_STATE_MISMATCH;
          Eval->Reason = "C75 NVRAM polarity disagrees with live MSR 0x194[20]";
        }
        return EFI_SUCCESS;
      }
      if (MsrOcLocked) {
        Eval->State  = T5810_STATE_LOCKED;
        Eval->Reason = "Conditional v3 TBU control currently locked by MSR 0x194[20]=1";
        return EFI_SUCCESS;
      }
    }
  }

  // Pre-DXE memory training gate: non-editable until pre-DXE recovery is verified.
  if ((Desc->Flags & T5810_FFLAG_PRE_DXE_MRC_RISK) != 0 && !Caps->PreDxeRecoveryVerified) {
    Eval->Editable = FALSE;
    if (FieldId == T5810_FID_ECC_SUPPORT && Eval->ActualValid) {
      BOOLEAN  ReqEccOn = (CommittedVal == 1U || CommittedVal == 2U);
      if ((ReqEccOn && Eval->ActualValue == 1U) || (CommittedVal == 0U && Eval->ActualValue == 0U)) {
        Eval->State  = T5810_STATE_VERIFIED;
        Eval->Reason = "ECC matches live IMC MCMTR[2] (edits locked by pre-DXE gate)";
      } else {
        Eval->State  = T5810_STATE_MISMATCH;
        Eval->Reason = "ECC setting disagrees with live IMC MCMTR[2]";
      }
      return EFI_SUCCESS;
    }
    Eval->State  = T5810_STATE_LOCKED;
    Eval->Reason = "Locked behind pre-DXE recovery gate (DXE watchdog cannot recover MRC hang)";
    return EFI_SUCCESS;
  }

  // 3. Staged (Pending) check.
  if (IsDirtyField) {
    Eval->State  = T5810_STATE_PENDING;
    Eval->Reason = "Staged value differs from committed NVRAM (pending commit/reboot)";
    return EFI_SUCCESS;
  }

  // 4. Live hardware Requested-vs-Actual comparison.
  if (Eval->ActualValid) {
    if (FieldId == T5810_FID_ECC_SUPPORT) {
      BOOLEAN  Matches = (CommittedVal == 0U) ? (Eval->ActualValue == 0U) : (Eval->ActualValue == 1U);
      Eval->State  = Matches ? T5810_STATE_VERIFIED : T5810_STATE_MISMATCH;
      Eval->Reason = Matches ? "ECC setting matches live IMC MCMTR[2]"
                             : "ECC setting disagrees with live IMC MCMTR[2]";
      return EFI_SUCCESS;
    }
    if (FieldId == T5810_FID_OC_LOCK) {
      if (CommittedVal == Eval->ActualValue) {
        Eval->State  = T5810_STATE_VERIFIED;
        Eval->Reason = (CommittedVal == 0U)
                         ? "C75=0 (Lock Enabled) verified against MSR 0x194[20]=1"
                         : "C75=1 (Lock Disabled) verified against MSR 0x194[20]=0";
      } else {
        Eval->State  = T5810_STATE_MISMATCH;
        Eval->Reason = "C75 NVRAM disagrees with live MSR 0x194[20]";
      }
      return EFI_SUCCESS;
    }
    if (FieldId == T5810_FID_SETUP_ABOVE_4G) {
      if (CommittedVal == Eval->ActualValue) {
        Eval->State  = T5810_STATE_VERIFIED;
        Eval->Reason = Eval->UiGrayed
                         ? "Above 4G matches live 64-bit aperture (stock UI grayed by Setup +0x70=0)"
                         : "Above 4G matches live 64-bit aperture";
      } else {
        Eval->State  = T5810_STATE_MISMATCH;
        Eval->Reason = Eval->UiGrayed
                         ? "Above 4G NVRAM disagrees with live 64-bit aperture (Setup +0x70=0)"
                         : "Above 4G NVRAM disagrees with live 64-bit aperture";
      }
      return EFI_SUCCESS;
    }

    if (CommittedVal == Eval->ActualValue) {
      Eval->State  = T5810_STATE_VERIFIED;
      Eval->Reason = "Committed NVRAM matches live hardware register";
    } else {
      Eval->State  = T5810_STATE_MISMATCH;
      Eval->Reason = "Committed NVRAM disagrees with live hardware register";
    }
    return EFI_SUCCESS;
  }

  // 5. Fallback when no direct live hardware register exists (or encoding unverified).
  if ((Desc->Flags & T5810_FFLAG_UNVERIFIED_ENCODING) != 0) {
    Eval->State  = T5810_STATE_UNKNOWN;
    Eval->Reason = "Encoding/range requires live T5810 hardware/PEI confirmation";
  } else {
    Eval->State  = T5810_STATE_UNKNOWN;
    Eval->Reason = "No direct live hardware readback register mapped";
  }
  return EFI_SUCCESS;
}
