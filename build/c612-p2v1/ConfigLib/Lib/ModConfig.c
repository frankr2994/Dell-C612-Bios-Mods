/** @file
  Versioned, CRC32-checked C612ModConfig NVRAM store, 3-slot OC profile engine,
  hard voltage/power/current clamp enforcement, and 2-consecutive-failure
  Safe Mode watchdog.
**/

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/C612ConfigLib.h>

#define C612_MOD_CONFIG_ATTR  (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS)

STATIC
UINT32
ComputeCrc32Bytes (
  IN CONST UINT8  *Data,
  IN UINTN        Length
  )
{
  UINT32  Crc;
  UINTN   Idx;
  UINTN   Bit;

  Crc = 0xFFFFFFFFU;
  for (Idx = 0; Idx < Length; Idx++) {
    Crc ^= (UINT32)Data[Idx];
    for (Bit = 0; Bit < 8; Bit++) {
      if ((Crc & 1U) != 0U) {
        Crc = (Crc >> 1) ^ 0xEDB88320U;
      } else {
        Crc >>= 1;
      }
    }
  }
  return ~Crc;
}

UINT32
EFIAPI
C612ModConfigComputeCrc32 (
  IN CONST C612_MOD_CONFIG  *Cfg
  )
{
  C612_MOD_CONFIG  Copy;

  if (Cfg == NULL) {
    return 0;
  }

  CopyMem (&Copy, Cfg, sizeof (Copy));
  Copy.Crc32 = 0;
  return ComputeCrc32Bytes ((CONST UINT8 *)&Copy, sizeof (Copy));
}

STATIC
VOID
InitSafeProfile (
  OUT C612_OC_PROFILE  *Profile,
  IN  CONST CHAR8       *Name,
  IN  UINT8             Valid
  )
{
  UINTN  Len;

  ZeroMem (Profile, sizeof (*Profile));
  if (Name != NULL) {
    Len = AsciiStrLen (Name);
    if (Len >= sizeof (Profile->Name)) {
      Len = sizeof (Profile->Name) - 1;
    }
    CopyMem (Profile->Name, Name, Len);
    Profile->Name[Len] = '\0';
  }
  Profile->Valid = Valid;
}

VOID
EFIAPI
C612ModConfigInitDefaults (
  OUT C612_MOD_CONFIG  *Cfg
  )
{
  if (Cfg == NULL) {
    return;
  }

  ZeroMem (Cfg, sizeof (*Cfg));
  Cfg->Magic              = C612_MOD_CONFIG_MAGIC;
  Cfg->Version            = C612_MOD_CONFIG_VERSION;
  Cfg->StructSize         = (UINT16)sizeof (C612_MOD_CONFIG);
  Cfg->ActiveProfileIndex = 0xFFU;
  Cfg->F2HookEnabled      = 1U;
  Cfg->FallbackSetupKey   = (UINT8)C612_FALLBACK_KEY_SHIFT_F2;

  InitSafeProfile (&Cfg->ActiveSettings, "Stock Safe", 1U);
  InitSafeProfile (&Cfg->Profiles[0], "Profile 1 (Empty)", 0U);
  InitSafeProfile (&Cfg->Profiles[1], "Profile 2 (Empty)", 0U);
  InitSafeProfile (&Cfg->Profiles[2], "Profile 3 (Empty)", 0U);

  Cfg->Watchdog.LastAttemptedProfile = 0xFFU;
  Cfg->Watchdog.LastFailureReason    = (UINT8)C612_FAIL_NONE;
  Cfg->Crc32                         = C612ModConfigComputeCrc32 (Cfg);
}

BOOLEAN
EFIAPI
C612ModConfigValidate (
  IN CONST C612_MOD_CONFIG  *Cfg
  )
{
  UINTN Index;

  if (Cfg == NULL) {
    return FALSE;
  }
  if (Cfg->Edk2NvmeEnable > 1U ||
      Cfg->Magic != C612_MOD_CONFIG_MAGIC ||
      Cfg->Version != C612_MOD_CONFIG_VERSION ||
      Cfg->StructSize != (UINT16)sizeof (C612_MOD_CONFIG))
  {
    return FALSE;
  }
  if (!C612_BOARD_WITH_TBU) {
    if (Cfg->ActiveSettings.TbuV3Enabled != 0) {
      return FALSE;
    }
    for (Index = 0; Index < C612_OC_PROFILE_COUNT; ++Index) {
      if (Cfg->Profiles[Index].TbuV3Enabled != 0) {
        return FALSE;
      }
    }
  }
  return (BOOLEAN)(Cfg->Crc32 == C612ModConfigComputeCrc32 (Cfg));
}

EFI_STATUS
EFIAPI
C612ModConfigValidateProfile (
  IN  CONST C612_OC_PROFILE  *Profile,
  IN  CONST C612_HW_CAPS     *Caps,
  OUT CONST CHAR8             **RejectReason OPTIONAL
  )
{
  if (RejectReason != NULL) {
    *RejectReason = NULL;
  }

  if (Profile == NULL) {
    if (RejectReason != NULL) {
      *RejectReason = "NULL OC profile";
    }
    return EFI_INVALID_PARAMETER;
  }

  if (!C612_BOARD_WITH_TBU && Profile->TbuV3Enabled != 0) {
    if (RejectReason != NULL) {
      *RejectReason = "WithTBU unavailable on this board";
    }
    return EFI_UNSUPPORTED;
  }

  // Hard signed FIVR offset clamps: [-150 mV, +150 mV].
  if (Profile->CoreOffsetMv < C612_MIN_FIVR_OFFSET_MV || Profile->CoreOffsetMv > C612_MAX_FIVR_OFFSET_MV ||
      Profile->ClrOffsetMv < C612_MIN_FIVR_OFFSET_MV || Profile->ClrOffsetMv > C612_MAX_FIVR_OFFSET_MV ||
      Profile->UncoreOffsetMv < C612_MIN_FIVR_OFFSET_MV || Profile->UncoreOffsetMv > C612_MAX_FIVR_OFFSET_MV ||
      Profile->VccuOffsetMv < C612_MIN_FIVR_OFFSET_MV || Profile->VccuOffsetMv > C612_MAX_FIVR_OFFSET_MV)
  {
    if (RejectReason != NULL) {
      *RejectReason = "FIVR voltage offset exceeds hard safety clamp (-150..+150 mV)";
    }
    return EFI_INVALID_PARAMETER;
  }

  if (Profile->CoreVoltOverrideMv > C612_MAX_CORE_OVERRIDE_MV) {
    if (RejectReason != NULL) {
      *RejectReason = "Core voltage override exceeds hard safety clamp (1350 mV)";
    }
    return EFI_INVALID_PARAMETER;
  }

  if (Profile->ClrVoltOverrideMv > C612_MAX_CLR_OVERRIDE_MV) {
    if (RejectReason != NULL) {
      *RejectReason = "CLR/Ring voltage override exceeds hard safety clamp (1300 mV)";
    }
    return EFI_INVALID_PARAMETER;
  }

  if (Profile->Pl1Watts > C612_MAX_PL1_WATTS || Profile->Pl2Watts > C612_MAX_PL2_WATTS) {
    if (RejectReason != NULL) {
      *RejectReason = "Power limit exceeds VRM safety clamp (PL1<=250W, PL2<=300W)";
    }
    return EFI_INVALID_PARAMETER;
  }

  if (Profile->CoreMaxOcRatio > 50U || Profile->ClrMaxOcRatio > 42U) {
    if (RejectReason != NULL) {
      *RejectReason = "OC ratio exceeds safe clamp";
    }
    return EFI_INVALID_PARAMETER;
  }

  if (Profile->ClrMinRatio != 0U && (Profile->ClrMinRatio < 12U || Profile->ClrMinRatio > 30U)) {
    if (RejectReason != NULL) {
      *RejectReason = "CLR Min Ratio outside valid 12..30 range";
    }
    return EFI_INVALID_PARAMETER;
  }

  if (Profile->ReBarTargetSizeCode > 15U) {
    if (RejectReason != NULL) {
      *RejectReason = "Invalid ReBAR target size code";
    }
    return EFI_INVALID_PARAMETER;
  }

  if (Caps != NULL) {
    C612_CPU_ARCHETYPE  Arch = C612ClassifyCpu (Caps);
    C612_PACKAGE_POLICY PackagePolicy;
    BOOLEAN OcRequested = (BOOLEAN)(Profile->TbuV3Enabled || Profile->CoreMaxOcRatio ||
      Profile->ClrMaxOcRatio || Profile->ClrMinRatio || Profile->CoreVoltOverrideMv ||
      Profile->ClrVoltOverrideMv || Profile->CoreOffsetMv || Profile->ClrOffsetMv ||
      Profile->UncoreOffsetMv || Profile->VccuOffsetMv || Profile->CurrentLimitRaw);
    BOOLEAN PowerRequested = (BOOLEAN)(Profile->Pl1Watts || Profile->Pl2Watts);

    if ((Caps->PackageCount != 0 || Caps->IsNativeDellC612A34) &&
        (OcRequested || PowerRequested)) {
      C612EvaluatePackages (Caps, &PackagePolicy);
      if (!PackagePolicy.TopologyValid || PackagePolicy.MixedCpu || !PackagePolicy.LocksValid ||
          (OcRequested && PackagePolicy.AnyOcLocked) ||
          (PowerRequested && PackagePolicy.AnyPowerLocked) ||
          (Profile->TbuV3Enabled && !PackagePolicy.WithTbuAvailable)) {
        if (RejectReason != NULL) {
          *RejectReason = "Package topology, CPU compatibility, or lock validation failed";
        }
        return EFI_UNSUPPORTED;
      }
    }

    if (Caps->IsXeonSku && Profile->CurrentLimitRaw > C612_MAX_CURRENT_RAW_XEON) {
      if (RejectReason != NULL) {
        *RejectReason = "Current limit >= 0x0800 (HEDT unlimited) rejected on Xeon";
      }
      return EFI_UNSUPPORTED;
    }

    if (Arch == C612_CPU_LOCKED_V4) {
      if (Profile->TbuV3Enabled != 0U || Profile->CoreMaxOcRatio != 0U || Profile->ClrMaxOcRatio != 0U ||
          Profile->CoreVoltOverrideMv != 0U || Profile->ClrVoltOverrideMv != 0U ||
          Profile->CoreOffsetMv != 0 || Profile->ClrOffsetMv != 0)
      {
        if (RejectReason != NULL) {
          *RejectReason = "OC/TBU ratios & FIVR overrides unsupported on locked Broadwell-EP v4";
        }
        return EFI_UNSUPPORTED;
      }
    } else if (Arch == C612_CPU_LOCKED_V3) {
      if (Profile->CoreMaxOcRatio != 0U || Profile->ClrMaxOcRatio != 0U ||
          Profile->CoreVoltOverrideMv != 0U || Profile->ClrVoltOverrideMv != 0U)
      {
        if (RejectReason != NULL) {
          *RejectReason = "Unlocked-only multipliers/overrides unsupported on locked Haswell-EP v3";
        }
        return EFI_UNSUPPORTED;
      }
    }

    if (Profile->ReBarEnabled != 0U && !Caps->ReBarDeviceDetected) {
      if (RejectReason != NULL) {
        *RejectReason = "ReBAR requested but no PCIe ExtCap 0x0015 device detected";
      }
      return EFI_UNSUPPORTED;
    }
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612ModConfigLoad (
  OUT C612_MOD_CONFIG  *Cfg,
  OUT BOOLEAN           *RecoveredFromDefault OPTIONAL
  )
{
  EFI_STATUS        Status;
  C612_MOD_CONFIG  Tmp;
  UINTN             Size;
  UINT32            Attr;

  if (Cfg == NULL || gRT == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (RecoveredFromDefault != NULL) {
    *RecoveredFromDefault = FALSE;
  }
  if (!C612CanReadConfig ()) {
    C612ModConfigInitDefaults (Cfg);
    if (RecoveredFromDefault != NULL) {
      *RecoveredFromDefault = TRUE;
    }
    return EFI_UNSUPPORTED;
  }

  Size   = sizeof (Tmp);
  Attr   = 0;
  Status = gRT->GetVariable (
                  C612_MOD_CONFIG_NAME,
                  &gC612ModConfigGuid,
                  &Attr,
                  &Size,
                  &Tmp
                  );
  if (Status == EFI_NOT_FOUND) {
    C612ModConfigInitDefaults (Cfg);
    if (RecoveredFromDefault != NULL) {
      *RecoveredFromDefault = TRUE;
    }
    return EFI_SUCCESS;
  }
  if (EFI_ERROR (Status) || Size != sizeof (Tmp) || !C612ModConfigValidate (&Tmp)) {
    C612ModConfigInitDefaults (Cfg);
    Cfg->Watchdog.LastFailureReason = (UINT8)C612_FAIL_CRC_RECOVERY;
    Cfg->Crc32                      = C612ModConfigComputeCrc32 (Cfg);
    if (RecoveredFromDefault != NULL) {
      *RecoveredFromDefault = TRUE;
    }
    return EFI_COMPROMISED_DATA;
  }

  CopyMem (Cfg, &Tmp, sizeof (Tmp));
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612ModConfigSave (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     CONST C612_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **BlockReason OPTIONAL
  )
{
  EFI_STATUS        Status;
  C612_MOD_CONFIG  Verify;
  UINTN             VerifySize;
  UINT32            VerifyAttr;

  if (Cfg == NULL || gRT == NULL || Cfg->Edk2NvmeEnable > 1U) {
    return EFI_INVALID_PARAMETER;
  }
  if (!C612CanWriteNvram (Caps, BlockReason)) {
    return EFI_WRITE_PROTECTED;
  }

  Cfg->Magic      = C612_MOD_CONFIG_MAGIC;
  Cfg->Version    = C612_MOD_CONFIG_VERSION;
  Cfg->StructSize = (UINT16)sizeof (C612_MOD_CONFIG);
  Cfg->Crc32      = C612ModConfigComputeCrc32 (Cfg);

  Status = gRT->SetVariable (
                  C612_MOD_CONFIG_NAME,
                  &gC612ModConfigGuid,
                  C612_MOD_CONFIG_ATTR,
                  sizeof (*Cfg),
                  Cfg
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  VerifySize = sizeof (Verify);
  VerifyAttr = 0;
  ZeroMem (&Verify, sizeof (Verify));
  Status = gRT->GetVariable (
                  C612_MOD_CONFIG_NAME,
                  &gC612ModConfigGuid,
                  &VerifyAttr,
                  &VerifySize,
                  &Verify
                  );
  if (EFI_ERROR (Status) || VerifySize != sizeof (Verify) ||
      CompareMem (&Verify, Cfg, sizeof (Verify)) != 0 ||
      !C612ModConfigValidate (&Verify))
  {
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612ModConfigSaveProfile (
  IN OUT C612_MOD_CONFIG        *Cfg,
  IN     UINT8                   SlotIndex,
  IN     CONST C612_OC_PROFILE  *Profile,
  IN     CONST C612_HW_CAPS     *Caps,
  OUT    CONST CHAR8             **RejectReason OPTIONAL
  )
{
  EFI_STATUS  Status;

  if (Cfg == NULL || Profile == NULL || SlotIndex >= C612_OC_PROFILE_COUNT) {
    if (RejectReason != NULL) {
      *RejectReason = "Invalid config or profile slot (valid 0..2)";
    }
    return EFI_INVALID_PARAMETER;
  }

  Status = C612ModConfigValidateProfile (Profile, Caps, RejectReason);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  CopyMem (&Cfg->Profiles[SlotIndex], Profile, sizeof (*Profile));
  Cfg->Profiles[SlotIndex].Valid = 1U;
  Cfg->Profiles[SlotIndex].Name[C612_OC_PROFILE_NAME_LEN - 1] = '\0';
  Cfg->Crc32 = C612ModConfigComputeCrc32 (Cfg);
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612ModConfigLoadProfile (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     UINT8                SlotIndex,
  IN     CONST C612_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  )
{
  EFI_STATUS  Status;

  if (Cfg == NULL || SlotIndex >= C612_OC_PROFILE_COUNT) {
    if (RejectReason != NULL) {
      *RejectReason = "Invalid profile slot (valid 0..2)";
    }
    return EFI_INVALID_PARAMETER;
  }
  if (Cfg->Profiles[SlotIndex].Valid == 0U) {
    if (RejectReason != NULL) {
      *RejectReason = "Selected OC profile slot is empty";
    }
    return EFI_NOT_FOUND;
  }

  Status = C612ModConfigValidateProfile (&Cfg->Profiles[SlotIndex], Caps, RejectReason);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  CopyMem (&Cfg->ActiveSettings, &Cfg->Profiles[SlotIndex], sizeof (Cfg->ActiveSettings));
  Cfg->ActiveProfileIndex = SlotIndex;
  Cfg->Crc32              = C612ModConfigComputeCrc32 (Cfg);
  return EFI_SUCCESS;
}

VOID
EFIAPI
C612ModConfigResetToSafe (
  IN OUT C612_MOD_CONFIG  *Cfg
  )
{
  if (Cfg == NULL) {
    return;
  }

  InitSafeProfile (&Cfg->ActiveSettings, "Stock Safe", 1U);
  Cfg->ActiveProfileIndex = 0xFFU;
  Cfg->Crc32              = C612ModConfigComputeCrc32 (Cfg);
}

EFI_STATUS
EFIAPI
C612WatchdogBeginBoot (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     CONST C612_HW_CAPS  *Caps,
  OUT    BOOLEAN              *ApplyCustomActions
  )
{
  if (Cfg == NULL || ApplyCustomActions == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *ApplyCustomActions = FALSE;

  // Already in Safe Mode: keep bypassing OC writes and custom F2 hook until explicit clear.
  if (Cfg->Watchdog.SafeModeActive != 0U) {
    Cfg->Watchdog.TotalBoots++;
    return C612ModConfigSave (Cfg, Caps, NULL);
  }

  // Exact 2-consecutive-failure threshold:
  //   Boot 1 fails -> BootAttemptCount stays 1
  //   Boot 2 fails -> BootAttemptCount stays 2
  //   Boot 3 sees BootAttemptCount >= 2 -> triggers SafeModeActive = 1 and skips OC/hook!
  if (Cfg->Watchdog.BootAttemptCount >= C612_WATCHDOG_FAIL_THRESHOLD) {
    Cfg->Watchdog.SafeModeActive    = 1U;
    Cfg->Watchdog.LastFailureReason = (UINT8)C612_FAIL_BOOT_TIMEOUT_OR_HANG;
    Cfg->Watchdog.TotalBoots++;
    Cfg->Watchdog.TotalSafeModeTriggers++;
    *ApplyCustomActions             = FALSE;
    return C612ModConfigSave (Cfg, Caps, NULL);
  }

  Cfg->Watchdog.BootAttemptCount++;
  Cfg->Watchdog.LastAttemptedProfile = Cfg->ActiveProfileIndex;
  Cfg->Watchdog.TotalBoots++;
  *ApplyCustomActions                = TRUE;
  return C612ModConfigSave (Cfg, Caps, NULL);
}

EFI_STATUS
EFIAPI
C612WatchdogMarkBootSuccess (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     CONST C612_HW_CAPS  *Caps
  )
{
  if (Cfg == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  // Clear pending boot attempt counter on ReadyToBoot or Setup entry.
  // SafeModeActive remains set until explicitly cleared by user/recovery action.
  Cfg->Watchdog.BootAttemptCount = 0U;
  return C612ModConfigSave (Cfg, Caps, NULL);
}

EFI_STATUS
EFIAPI
C612WatchdogClearSafeMode (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     CONST C612_HW_CAPS  *Caps
  )
{
  if (Cfg == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Cfg->Watchdog.SafeModeActive    = 0U;
  Cfg->Watchdog.BootAttemptCount  = 0U;
  Cfg->Watchdog.LastFailureReason = (UINT8)C612_FAIL_NONE;
  return C612ModConfigSave (Cfg, Caps, NULL);
}
