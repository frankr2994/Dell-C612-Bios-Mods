/** @file
  Automated OVMF verification harness for C612ConfigLib (Phase 2 v1).
  Tests:
    - Real-mode hard write safety gate (EFI_WRITE_PROTECTED)
    - IntelSetup (0x165E) & Setup (0x03F1) backup, staging, diff, commit, readback, rollback
    - C75 (IntelSetup +0x1271) inverted polarity handling
    - Setup +0x2A / +0x70 UI dependency & read-only gate protection
    - CPU-archetype gating (locked v4, locked v3, unlocked v3) & 6-state evaluator
    - Pre-DXE MRC recovery lock enforcement
    - C612ModConfig CRC32 validation/recovery, OC profiles, hard voltage clamps
    - 2-consecutive-failure Safe Mode watchdog cycle & explicit clear
**/

#include <Uefi.h>
#include <C612BootLog.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Library/C612ConfigLib.h>

STATIC EFI_FILE_PROTOCOL  *gLogFile = NULL;
STATIC UINT32             gChecksPassed = 0;
STATIC UINT32             gChecksFailed = 0;

STATIC
VOID
LogLine (
  IN CONST CHAR8  *Fmt,
  ...
  )
{
  CHAR8    Buf[512];
  VA_LIST  Args;
  UINTN    Len;
  UINTN    Written;

  VA_START (Args, Fmt);
  Len = AsciiVSPrint (Buf, sizeof (Buf), Fmt, Args);
  VA_END (Args);

  if (gLogFile != NULL && Len > 0) {
    Written = Len;
    (VOID)gLogFile->Write (gLogFile, &Written, Buf);
  }
}

STATIC
VOID
Check (
  IN BOOLEAN      Cond,
  IN CONST CHAR8  *Tag
  )
{
  if (Cond) {
    gChecksPassed++;
    LogLine ("PASS %a\r\n", Tag);
  } else {
    gChecksFailed++;
    LogLine ("FAIL %a\r\n", Tag);
  }
}

STATIC
EFI_STATUS
OpenLogFile (
  IN EFI_HANDLE  ImageHandle
  )
{
  EFI_LOADED_IMAGE_PROTOCOL        *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_STATUS                       Status;

  Status = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = Fs->OpenVolume (Fs, &Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = Root->Open (
                   Root,
                   &gLogFile,
                   L"C612ConfigTest.log",
                   EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
                   0
                   );
  Root->Close (Root);
  return Status;
}

STATIC
BOOLEAN
DetectQemuTcg (
  OUT BOOLEAN  *IsVirt
  )
{
  UINT32  RegB = 0;
  UINT32  RegC = 0;
  UINT32  RegD = 0;

  AsmCpuid (1, NULL, NULL, &RegC, NULL);
  *IsVirt = (BOOLEAN)((RegC & BIT31) != 0);
  if (!(*IsVirt)) {
    return FALSE;
  }
  AsmCpuid (0x40000000, NULL, &RegB, &RegC, &RegD);
  return (BOOLEAN)(RegB == 0x54474354U && RegC == 0x43544743U && RegD == 0x47435447U);
}

STATIC
VOID
RunCommonOfflineChecks (
  IN CONST C612_HW_CAPS  *Caps
  )
{
  C612_MOD_CONFIG  Cfg;
  C612_OC_PROFILE  BadProf;
  CONST CHAR8       *Reason = NULL;
  EFI_STATUS        Status;

  // Verify generated board profile key invariants.
  Check (C612_FID_COUNT == (C612_BOARD == 7810 ? 153 : 150), "board_profile_count");
  Check (
    C612GetFieldDesc (C612_FID_OC_LOCK)->Offset == 0x1271U &&
    (C612GetFieldDesc (C612_FID_OC_LOCK)->Flags & C612_FFLAG_INVERTED_POLARITY) != 0,
    "c75_offset_1271_inverted_flag"
    );
  Check (
    C612GetFieldDesc (C612_FID_SETUP_ABOVE_4G)->Store == C612_STORE_SETUP &&
    C612GetFieldDesc (C612_FID_SETUP_ABOVE_4G)->Offset == 0x002AU &&
    C612GetFieldDesc (C612_FID_SETUP_ABOVE_4G)->DepFieldId == C612_FID_SETUP_ABOVE_4G_GATE,
    "setup_2a_70_dependency_metadata"
    );
  Check (
    C612GetFieldDesc (C612_FID_XE_RATIO_LIMIT_01)->Offset == 0x155AU &&
    C612GetFieldDesc (C612_FID_XE_RATIO_LIMIT_24)->Offset == 0x1588U &&
    C612GetFieldDesc (C612_FID_XE_RATIO_LIMIT_24)->ByteWidth == 2U,
    "xe_ratio_24_fields_155a_1588"
    );

  // CRC32 self-check and tamper detection.
  C612ModConfigInitDefaults (&Cfg);
  Check (C612ModConfigValidate (&Cfg), "modconfig_default_crc_valid");
  Check (Cfg.Edk2NvmeEnable == 0, "nvme_off_default");
  Cfg.Edk2NvmeEnable = 2;
  Cfg.Crc32 = C612ModConfigComputeCrc32 (&Cfg);
  Check (!C612ModConfigValidate (&Cfg), "reject_non_boolean_nvme");
  Cfg.Edk2NvmeEnable = 1;
  Cfg.Version = 0x0201;
  Cfg.Crc32 = C612ModConfigComputeCrc32 (&Cfg);
  Check (!C612ModConfigValidate (&Cfg), "reject_old_schema");
  C612ModConfigInitDefaults (&Cfg);
  Cfg.ActiveSettings.CoreOffsetMv = 10;
  Check (!C612ModConfigValidate (&Cfg), "modconfig_tamper_detected_by_crc");

  // Hard voltage & Xeon current clamp rejection tests.
  ZeroMem (&BadProf, sizeof (BadProf));
  BadProf.CoreOffsetMv = 151;
  Status = C612ModConfigValidateProfile (&BadProf, Caps, &Reason);
  Check (Status == EFI_INVALID_PARAMETER, "clamp_reject_core_offset_plus_151mv");

  ZeroMem (&BadProf, sizeof (BadProf));
  BadProf.CoreOffsetMv = -151;
  Status = C612ModConfigValidateProfile (&BadProf, Caps, &Reason);
  Check (Status == EFI_INVALID_PARAMETER, "clamp_reject_core_offset_minus_151mv");

  ZeroMem (&BadProf, sizeof (BadProf));
  BadProf.CoreVoltOverrideMv = 1351;
  Status = C612ModConfigValidateProfile (&BadProf, Caps, &Reason);
  Check (Status == EFI_INVALID_PARAMETER, "clamp_reject_core_override_1351mv");

  ZeroMem (&BadProf, sizeof (BadProf));
  BadProf.Pl1Watts = 251;
  Status = C612ModConfigValidateProfile (&BadProf, Caps, &Reason);
  Check (Status == EFI_INVALID_PARAMETER, "clamp_reject_pl1_251w");

  ZeroMem (&BadProf, sizeof (BadProf));
  BadProf.CurrentLimitRaw = 0x0800U;
  Status = C612ModConfigValidateProfile (&BadProf, Caps, &Reason);
  Check (Status == EFI_UNSUPPORTED, "clamp_reject_cb2_0x800_hedt_on_xeon");
}

#if C612_OVMF_MOCK_BUILD == 0

STATIC
VOID
RunRealModeSafetyTests (
  VOID
  )
{
  C612_HW_CAPS               Caps;
  STATIC C612_STORE_SESSION  Session;
  C612_MOD_CONFIG            Cfg;
  CONST CHAR8          *Reason = NULL;
  EFI_STATUS           Status;
  UINTN                Size;

  ZeroMem (&Caps, sizeof (Caps));
  Caps.IsNativeDellC612A34   = TRUE;
  Caps.IsVirtualized          = FALSE;
  Caps.IsQemuTcgTestVm        = FALSE;
  Caps.LiveHardwareValidated  = FALSE;
  Caps.PreDxeRecoveryVerified = FALSE;
  Caps.CpuSignature           = C612_CPUID_BROADWELL_EP_V4;
  Caps.IsXeonSku              = TRUE;

  LogLine ("MODE real (production write-blocked safety check)\r\n");
  RunCommonOfflineChecks (&Caps);

  // 1. Safety gate MUST block real writes.
  Check (!C612CanWriteNvram (&Caps, &Reason), "real_can_write_false");
  LogLine ("real_block_reason=%a\r\n", Reason ? Reason : "(none)");

  // Even if someone flips LiveHardwareValidated at runtime, compile-time gate still blocks!
  Caps.LiveHardwareValidated = TRUE;
  Check (!C612CanWriteNvram (&Caps, &Reason), "real_compile_time_gate_still_blocks");

  // 2. Synthetic in-memory session commit MUST return EFI_WRITE_PROTECTED.
  ZeroMem (&Session, sizeof (Session));
  Session.Stores[C612_STORE_INTEL_SETUP].Original     = Session.IntelOriginal;
  Session.Stores[C612_STORE_INTEL_SETUP].Staged       = Session.IntelStaged;
  Session.Stores[C612_STORE_INTEL_SETUP].ExpectedSize = C612_INTEL_SETUP_SIZE;
  Session.Stores[C612_STORE_INTEL_SETUP].Loaded       = TRUE;
  Session.Stores[C612_STORE_INTEL_SETUP].Dirty        = TRUE;
  Session.Stores[C612_STORE_INTEL_SETUP].Attributes   = 7;

  Status = C612StoreCommit (&Session, &Caps, &Reason);
  Check (Status == EFI_WRITE_PROTECTED, "real_store_commit_write_protected");

  // 3. C612ModConfigSave MUST return EFI_WRITE_PROTECTED.
  C612ModConfigInitDefaults (&Cfg);
  Status = C612ModConfigSave (&Cfg, &Caps, &Reason);
  Check (Status == EFI_WRITE_PROTECTED, "real_modconfig_save_write_protected");

  // 4. Confirm zero NVRAM variables were created in clean OVMF guest.
  Size   = 0;
  Status = gRT->GetVariable (C612_INTEL_SETUP_NAME, &gC612SetupVarStoreGuid, NULL, &Size, NULL);
  Check (Status == EFI_NOT_FOUND, "real_no_intelsetup_created");
  Size   = 0;
  Status = gRT->GetVariable (C612_SETUP_NAME, &gC612SetupVarStoreGuid, NULL, &Size, NULL);
  Check (Status == EFI_NOT_FOUND, "real_no_setup_created");
  Size   = 0;
  Status = gRT->GetVariable (C612_MOD_CONFIG_NAME, &gC612ModConfigGuid, NULL, &Size, NULL);
  Check (Status == EFI_NOT_FOUND, "real_no_modconfig_created");
}

#else

STATIC
EFI_STATUS
SeedMockStores (
  IN  UINT32         ProfileId,
  OUT C612_HW_CAPS  *Caps
  )
{
  STATIC UINT8  IntelBuf[C612_INTEL_SETUP_SIZE];
  STATIC UINT8  SetupBuf[C612_SETUP_SIZE];
  BOOLEAN       IsVirt = FALSE;
  BOOLEAN       IsTcg  = FALSE;
  UINTN         Size   = 0;
  EFI_STATUS    Status;

  IsTcg = DetectQemuTcg (&IsVirt);
  if (!IsVirt || !IsTcg) {
    return EFI_UNSUPPORTED;
  }

  // Never overwrite pre-existing stores.
  if (gRT->GetVariable (C612_INTEL_SETUP_NAME, &gC612SetupVarStoreGuid, NULL, &Size, NULL) != EFI_NOT_FOUND) {
    return EFI_ALREADY_STARTED;
  }

  ZeroMem (Caps, sizeof (*Caps));
  ZeroMem (IntelBuf, sizeof (IntelBuf));
  ZeroMem (SetupBuf, sizeof (SetupBuf));

  Caps->IsNativeDellC612A34    = FALSE;
  Caps->IsVirtualized           = TRUE;
  Caps->IsQemuTcgTestVm         = TRUE;
  Caps->LiveHardwareValidated   = FALSE;
  Caps->PreDxeRecoveryVerified  = FALSE;
  Caps->IsXeonSku               = TRUE;
  Caps->MsrFlexRatioValid       = TRUE;
  Caps->MsrPkgPowerLimitValid   = TRUE;
  Caps->MsrUncoreRatioLimitValid = TRUE;
  // PL1 = 120W (120*8 = 960), PL2 = 145W (145*8 = 1160), unlocked (bit 63 = 0)
  Caps->MsrPkgPowerLimit        = (UINT64)(120U * 8U) | ((UINT64)(145U * 8U) << 32);
  Caps->MsrUncoreRatioLimit     = (UINT64)28U | ((UINT64)12U << 8);
  Caps->EccCapable              = TRUE;
  Caps->EccActive               = TRUE;
  Caps->ImcMcmtr                = BIT2;

  if (ProfileId == 1) {
    // Locked Broadwell-EP v4 (e.g. E5-2696 v4)
    Caps->CpuSignature        = C612_CPUID_BROADWELL_EP_V4;
    Caps->PackageCores        = 22;
    Caps->MsrFlexRatio        = BIT20; // OC_LOCK=1, OC_BINS=0
    Caps->Xmp20Detected       = FALSE;
    Caps->ReBarDeviceDetected = TRUE;
    Caps->ReBarCapBits        = 0x00003FF0U;
    Caps->Mem64ApertureActive = TRUE;

    IntelBuf[0x1271] = 0; // C75=0 -> Lock Enabled (matches MSR 0x194[20]=1)
    IntelBuf[0x14B3] = 0;
    IntelBuf[0x109A] = 1; // ECC Enabled
    IntelBuf[0x0054] = 1;
    SetupBuf[0x0070] = 1; // Above 4G UI ungrayed
    SetupBuf[0x002A] = 1; // Above 4G Enabled (matches Mem64ApertureActive=1)
  } else if (ProfileId == 2) {
    // Locked Haswell-EP v3 (e.g. E5-26xx v3 — conditional v3 TBU)
    Caps->CpuSignature        = C612_CPUID_HASWELL_EP_V3;
    Caps->PackageCores        = 12;
    Caps->MsrFlexRatio        = BIT20; // OC_LOCK=1, OC_BINS=0
    Caps->Xmp20Detected       = FALSE;
    Caps->ReBarDeviceDetected = FALSE;
    Caps->Mem64ApertureActive = FALSE;

    IntelBuf[0x1271] = 0; // C75=0 -> Lock Enabled
    IntelBuf[0x14B3] = 0;
    IntelBuf[0x109A] = 1;
    IntelBuf[0x0054] = 0;
    SetupBuf[0x0070] = 0; // Above 4G UI grayed out by SetupPrep!
    SetupBuf[0x002A] = 0; // Above 4G Disabled (matches Mem64ApertureActive=0)
  } else {
    // Unlocked Haswell-EP v3 (e.g. E5-16xx v3)
    Caps->CpuSignature        = C612_CPUID_HASWELL_EP_V3;
    Caps->PackageCores        = 8;
    Caps->MsrFlexRatio        = 0x0E0000ULL; // OC_LOCK=0, OC_BINS=7
    Caps->Xmp20Detected       = TRUE;
    Caps->ReBarDeviceDetected = TRUE;
    Caps->ReBarCapBits        = 0x00003FF0U;
    Caps->Mem64ApertureActive = FALSE;

    IntelBuf[0x1271] = 1; // C75=1 -> Lock Disabled (matches MSR 0x194[20]=0)
    IntelBuf[0x14B3] = 1; // OC Feature Enabled
    IntelBuf[0x109A] = 1;
    IntelBuf[0x0054] = 1;
    SetupBuf[0x0070] = 1;
    SetupBuf[0x002A] = 0;
  }

  // Common power/current seed values matching p1v2 mock fixtures.
  IntelBuf[0x124E] = 1; // PL1 Override enabled
  WriteUnaligned16 ((UINT16 *)(IntelBuf + 0x124C), 120U);
  IntelBuf[0x1252] = 1; // PL2 Enable
  WriteUnaligned16 ((UINT16 *)(IntelBuf + 0x1253), 145U);
  IntelBuf[0x14A1] = 1; // CB1 enabled
  WriteUnaligned16 ((UINT16 *)(IntelBuf + 0x1249), 800U); // CB2 = 100A

  Status = gRT->SetVariable (C612_INTEL_SETUP_NAME, &gC612SetupVarStoreGuid, 7, sizeof (IntelBuf), IntelBuf);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  return gRT->SetVariable (C612_SETUP_NAME, &gC612SetupVarStoreGuid, 7, sizeof (SetupBuf), SetupBuf);
}

STATIC
VOID
RunMockSuite (
  IN UINT32  ProfileId
  )
{
  C612_HW_CAPS               Caps;
  STATIC C612_STORE_SESSION  Session;
  C612_FIELD_DIFF            Diffs[16];
  C612_FIELD_EVAL     Eval;
  C612_MOD_CONFIG     Cfg;
  C612_MOD_CONFIG     Reloaded;
  C612_OC_PROFILE     Prof;
  CONST CHAR8          *Reason = NULL;
  EFI_STATUS           Status;
  UINTN                DiffCount;
  UINT32               Val = 0;
  BOOLEAN              LockEn = FALSE;
  BOOLEAN              ApplyCustom = FALSE;
  BOOLEAN              Recovered = FALSE;
  UINT32               OrigAbove4G = 0;
  UINT32               OrigPl1 = 0;

  Status = SeedMockStores (ProfileId, &Caps);
  Check (!EFI_ERROR (Status), "mock_seed_stores");
  if (EFI_ERROR (Status)) {
    return;
  }

  LogLine ("MODE %a (profile=%u, sig=0x%x)\r\n", C612ArchetypeToString (C612ClassifyCpu (&Caps)), ProfileId, Caps.CpuSignature);
  RunCommonOfflineChecks (&Caps);
  Check (C612CanWriteNvram (&Caps, &Reason), "mock_can_write_true_in_qemu_tcg");

  // -------------------------------------------------------------------------
  // 1. Load & validate store sizes + snapshot backups
  // -------------------------------------------------------------------------
  Status = C612StoreLoad (&Session);
  Check (!EFI_ERROR (Status), "store_load_exact_sizes");
  Check (Session.Stores[C612_STORE_INTEL_SETUP].ExpectedSize == 0x165EU, "intelsetup_size_165e");
  Check (Session.Stores[C612_STORE_SETUP].ExpectedSize == 0x03F1U, "setup_size_3f1");

  // -------------------------------------------------------------------------
  // 2. Inverted polarity C75 (IntelSetup +0x1271) & Setup +0x2A/+0x70 tests
  // -------------------------------------------------------------------------
  Status = C612StoreGetOcLockEnabled (&Session, &LockEn);
  Check (!EFI_ERROR (Status) && (LockEn == (ProfileId != 3)), "c75_initial_inverted_polarity");

  Status = C612EvaluateField (&Session, &Caps, C612_FID_OC_LOCK, &Eval);
  Check (!EFI_ERROR (Status), "eval_c75_ok");
  if (ProfileId == 1) {
    Check (Eval.State == C612_STATE_UNSUPPORTED && Eval.Hidden, "v4_c75_hidden_unsupported");
  } else {
    Check (Eval.State == C612_STATE_VERIFIED && !Eval.Hidden, "v3_or_unlocked_c75_verified_inverted");
  }

  // Attempting to mutate Setup +0x70 (UI gate) MUST be denied.
  Status = C612StoreStageField (&Session, &Caps, C612_FID_SETUP_ABOVE_4G_GATE, 1U, &Reason);
  Check (Status == EFI_ACCESS_DENIED, "setup_70_readonly_gate_denied");

  // The reference catalog must be locked even if a caller bypasses the GUI.
  for (UINTN I = C612_FID_ACS + 1; I < C612_FID_COUNT; ++I) {
    C612_FIELD_ID Id = (C612_FIELD_ID)I;
    Status = C612EvaluateField (&Session, &Caps, Id, &Eval);
    Check (!EFI_ERROR (Status) && !Eval.Editable &&
           C612StoreStageField (&Session, &Caps, Id, 1, &Reason) == EFI_ACCESS_DENIED,
           "port_reference_locked");
  }
  {
    STATIC CONST C612_FIELD_ID Fields[] = {
      C612_FID_IIO_PORT1_BIFURC, C612_FID_IIO_PORT2_BIFURC,
      C612_FID_IIO_PORT3_BIFURC, C612_FID_ACS
    };
    STATIC CONST UINT16 Offset[] = {0x534,0x52C,0x530,0x161F};
    for (UINTN I = 0; I < ARRAY_SIZE (Fields); ++I) {
      UINT8 Original = Session.IntelOriginal[Offset[I]];
      UINT8 Request = (UINT8)(I == 2 ? 2 : 1);
      Check (!EFI_ERROR (C612StoreStageField (&Session, &Caps, Fields[I], Request, &Reason)) &&
             Session.IntelStaged[Offset[I]] == Request &&
             !EFI_ERROR (C612StoreStageField (&Session, &Caps, Fields[I], Original, &Reason)) &&
             !CompareMem (Session.IntelOriginal, Session.IntelStaged, C612_INTEL_SETUP_SIZE),
             "slot_acs_exact_byte_roundtrip");
    }
  }

  // Verify Setup +0x2A UI graying tracks Setup +0x70 == 0.
  Status = C612EvaluateField (&Session, &Caps, C612_FID_SETUP_ABOVE_4G, &Eval);
  Check (!EFI_ERROR (Status) && Eval.State == C612_STATE_VERIFIED, "setup_2a_initial_verified");
  Check (Eval.UiGrayed == (ProfileId == 2), "setup_2a_ui_grayed_matches_70");

  // Pre-DXE MRC lock MUST deny memory timing / ECC edits when PreDxeRecoveryVerified == FALSE.
  Status = C612StoreStageField (&Session, &Caps, C612_FID_MEM_TCL, 15U, &Reason);
  Check (Status == EFI_ACCESS_DENIED, "pre_dxe_mrc_lock_blocks_memory_override");

  // -------------------------------------------------------------------------
  // 3. CPU-archetype gating & 6-state transitions (Verified/Pending/Locked/Mismatch/Unsupported/Unknown)
  // -------------------------------------------------------------------------
  if (ProfileId == 1) {
    // locked v4: multiplier hidden/locked, v3 TBU hidden/unsupported, XMP unsupported, ECC verified
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_CORE_MAX_OC_RATIO, &Eval)) &&
           Eval.State == C612_STATE_LOCKED && Eval.Hidden && !Eval.Editable, "v4_core_oc_locked_hidden");
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_XE_RATIO_LIMIT_01, &Eval)) &&
           Eval.State == C612_STATE_UNSUPPORTED && Eval.Hidden, "v4_xe_ratio_unsupported_hidden");
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_DIMM_PROFILE, &Eval)) &&
           Eval.State == C612_STATE_UNSUPPORTED && Eval.Hidden, "v4_xmp_unsupported_hidden");
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_ECC_SUPPORT, &Eval)) &&
           Eval.State == C612_STATE_VERIFIED && !Eval.Editable, "v4_ecc_verified_predxe_locked");
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_MMIOH_SIZE, &Eval)) &&
           Eval.State == C612_STATE_UNKNOWN, "v4_mmioh_size_unknown_no_live_reg");
  } else if (ProfileId == 2) {
    // locked v3: unlocked-only Core Max hidden/locked, conditional v3 TBU XE Ratio exposed & Locked by MSR 194[20]
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_CORE_MAX_OC_RATIO, &Eval)) &&
           Eval.State == C612_STATE_LOCKED && Eval.Hidden, "v3_core_oc_locked_hidden");
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_XE_RATIO_LIMIT_01, &Eval)) &&
           Eval.State == C612_STATE_LOCKED && !Eval.Hidden, "v3_xe_ratio_exposed_conditional_tbu");
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_DIMM_PROFILE, &Eval)) &&
           Eval.State == C612_STATE_UNSUPPORTED, "v3_xmp_unsupported");
  } else {
    // unlocked v3: Core Max exposed/editable, XMP exposed (locked by pre-DXE), C75 verified
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_CORE_MAX_OC_RATIO, &Eval)) &&
           !Eval.Hidden && Eval.Editable && Eval.State == C612_STATE_UNKNOWN, "unlocked_core_oc_editable_unknown");
    Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_DIMM_PROFILE, &Eval)) &&
           !Eval.Hidden && Eval.State == C612_STATE_LOCKED, "unlocked_xmp_exposed_predxe_locked");
  }

  // Test PL1 Verified -> Pending -> Commit -> Mismatch -> Rollback -> Verified!
  Check (!EFI_ERROR (C612StoreGetField (&Session, C612_FID_PL1_WATTS, &OrigPl1)) && OrigPl1 == 120U, "pl1_orig_120");
  Check (!EFI_ERROR (C612StoreGetField (&Session, C612_FID_SETUP_ABOVE_4G, &OrigAbove4G)), "above4g_orig_read");
  Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_PL1_WATTS, &Eval)) &&
         Eval.State == C612_STATE_VERIFIED, "pl1_state_verified");

  // Stage edits across BOTH IntelSetup and Setup!
  Check (!EFI_ERROR (C612StoreStageField (&Session, &Caps, C612_FID_PL1_WATTS, 150U, &Reason)), "stage_pl1_150");
  Check (!EFI_ERROR (C612StoreStageField (&Session, &Caps, C612_FID_SETUP_ABOVE_4G, OrigAbove4G ? 0U : 1U, &Reason)), "stage_above4g_toggle");
  if (ProfileId == 2 || ProfileId == 3) {
    // Flip C75 using explicit inverted helper and verify raw byte!
    BOOLEAN  TargetLock = (ProfileId == 3) ? TRUE : FALSE;
    Check (!EFI_ERROR (C612StoreStageOcLockEnabled (&Session, &Caps, TargetLock, &Reason)), "stage_c75_inverted_toggle");
    Check (!EFI_ERROR (C612StoreGetField (&Session, C612_FID_OC_LOCK, &Val)) &&
           Val == (TargetLock ? 0U : 1U), "c75_raw_byte_matches_inverted_polarity");
  }

  // Verify Pending state before commit.
  Check (!EFI_ERROR (C612EvaluateField (&Session, &Caps, C612_FID_PL1_WATTS, &Eval)) &&
         Eval.State == C612_STATE_PENDING && Eval.StagedValue == 150U && Eval.CommittedValue == 120U,
         "pl1_state_pending_before_commit");

  // Verify diff tracking reports all modified fields cleanly.
  DiffCount = C612StoreComputeDiff (&Session, Diffs, ARRAY_SIZE (Diffs));
  Check (DiffCount == ((ProfileId == 1) ? 2U : 3U), "diff_count_exact");

  // Commit to OVMF pflash + immediate readback verify.
  Check (!EFI_ERROR (C612StoreCommit (&Session, &Caps, &Reason)), "store_commit_and_readback_ok");

  // Reload fresh session from NVRAM to confirm persistence & Mismatch against live MSR (still 120W until reboot!).
  {
    STATIC C612_STORE_SESSION  Fresh;
    Check (!EFI_ERROR (C612StoreLoad (&Fresh)), "store_reload_after_commit");
    Check (!EFI_ERROR (C612StoreGetField (&Fresh, C612_FID_PL1_WATTS, &Val)) && Val == 150U, "nvram_persisted_pl1_150");
    Check (!EFI_ERROR (C612EvaluateField (&Fresh, &Caps, C612_FID_PL1_WATTS, &Eval)) &&
           Eval.State == C612_STATE_MISMATCH && Eval.CommittedValue == 150U && Eval.ActualValue == 120U,
           "pl1_state_mismatch_against_live_msr");
    if (ProfileId == 2 || ProfileId == 3) {
      Check (!EFI_ERROR (C612EvaluateField (&Fresh, &Caps, C612_FID_OC_LOCK, &Eval)) &&
             Eval.State == C612_STATE_MISMATCH, "c75_state_mismatch_against_live_msr194");
    }
  }

  // Rollback NVRAM to pre-change backup snapshot and verify exact restoration!
  Check (!EFI_ERROR (C612StoreRollback (&Session, &Caps, TRUE)), "store_rollback_nvram_ok");
  {
    STATIC C612_STORE_SESSION  Restored;
    Check (!EFI_ERROR (C612StoreLoad (&Restored)), "store_reload_after_rollback");
    Check (!EFI_ERROR (C612StoreGetField (&Restored, C612_FID_PL1_WATTS, &Val)) && Val == 120U, "rollback_restored_pl1_120");
    Check (!EFI_ERROR (C612StoreGetField (&Restored, C612_FID_SETUP_ABOVE_4G, &Val)) && Val == OrigAbove4G, "rollback_restored_above4g");
    Check (C612StoreComputeDiff (&Session, Diffs, ARRAY_SIZE (Diffs)) == 0U, "rollback_zero_diff");
  }

  // -------------------------------------------------------------------------
  // 4. C612ModConfig CRC, OC Profiles & 2-Failure Safe Mode Watchdog Cycle
  // -------------------------------------------------------------------------
  Check (!EFI_ERROR (C612ModConfigLoad (&Cfg, &Recovered)) && Recovered, "modconfig_initial_default_load");
  Check (!EFI_ERROR (C612ModConfigSave (&Cfg, &Caps, &Reason)), "modconfig_save_ok");

  // Save & load valid archetype-appropriate profile in slot 0.
  ZeroMem (&Prof, sizeof (Prof));
  AsciiStrCpyS (Prof.Name, sizeof (Prof.Name), "Workstation Tune");
  Prof.Pl1Watts        = 160U;
  Prof.Pl2Watts        = 190U;
  Prof.CurrentLimitRaw = 1600U; // 200A
  Prof.ReBarEnabled    = Caps.ReBarDeviceDetected ? 1U : 0U;
  if (ProfileId == 2) {
    Prof.TbuV3Enabled = C612_BOARD_WITH_TBU;
    Prof.CoreOffsetMv = -50;
  } else if (ProfileId == 3) {
    Prof.CoreMaxOcRatio = 40U;
    Prof.ClrMaxOcRatio  = 35U;
    Prof.CoreOffsetMv   = -40;
  }
  Check (!EFI_ERROR (C612ModConfigSaveProfile (&Cfg, 0, &Prof, &Caps, &Reason)), "profile_save_slot0_ok");
  Check (!EFI_ERROR (C612ModConfigLoadProfile (&Cfg, 0, &Caps, &Reason)) && Cfg.ActiveProfileIndex == 0U, "profile_load_slot0_ok");
  Check (!EFI_ERROR (C612ModConfigSave (&Cfg, &Caps, &Reason)), "modconfig_save_with_profile");

  // Archetype-specific negative profile checks.
  if (ProfileId == 1) {
    C612_OC_PROFILE  V3Prof;
    ZeroMem (&V3Prof, sizeof (V3Prof));
    V3Prof.TbuV3Enabled = 1U;
    Check (C612ModConfigValidateProfile (&V3Prof, &Caps, &Reason) == EFI_UNSUPPORTED, "v4_rejects_v3_tbu_profile");
  } else if (ProfileId == 2) {
    C612_OC_PROFILE  RebarProf;
    ZeroMem (&RebarProf, sizeof (RebarProf));
    RebarProf.ReBarEnabled = 1U;
    Check (C612ModConfigValidateProfile (&RebarProf, &Caps, &Reason) == EFI_UNSUPPORTED, "v3_no_rebar_dev_rejects_rebar_profile");
  }

  // Test ResetToSafe.
  C612ModConfigResetToSafe (&Cfg);
  Check (Cfg.ActiveProfileIndex == 0xFFU && Cfg.ActiveSettings.CoreOffsetMv == 0 && Cfg.ActiveSettings.Pl1Watts == 0U, "profile_reset_to_safe");
  // Reload profile 0 before watchdog test so LastAttemptedProfile == 0 is persisted.
  Check (!EFI_ERROR (C612ModConfigLoadProfile (&Cfg, 0, &Caps, &Reason)), "profile_reload_slot0_for_watchdog");
  Check (!EFI_ERROR (C612ModConfigSave (&Cfg, &Caps, &Reason)), "modconfig_save_pre_watchdog");

  // 2-Failure Safe Mode Watchdog Cycle (persisted across NVRAM reloads!):
  // Boot 1: fails before ReadyToBoot
  Check (!EFI_ERROR (C612ModConfigLoad (&Reloaded, &Recovered)) && !Recovered, "wd_reload_pre_boot1");
  Check (!EFI_ERROR (C612WatchdogBeginBoot (&Reloaded, &Caps, &ApplyCustom)) &&
         ApplyCustom && Reloaded.Watchdog.BootAttemptCount == 1U && Reloaded.Watchdog.SafeModeActive == 0U,
         "wd_boot1_apply_count1");

  // Boot 2: fails before ReadyToBoot
  Check (!EFI_ERROR (C612ModConfigLoad (&Reloaded, &Recovered)) && !Recovered, "wd_reload_pre_boot2");
  Check (!EFI_ERROR (C612WatchdogBeginBoot (&Reloaded, &Caps, &ApplyCustom)) &&
         ApplyCustom && Reloaded.Watchdog.BootAttemptCount == 2U && Reloaded.Watchdog.SafeModeActive == 0U,
         "wd_boot2_apply_count2");

  // Boot 3: MUST trigger SafeModeActive = 1 and skip OC/hook (ApplyCustom = FALSE)!
  Check (!EFI_ERROR (C612ModConfigLoad (&Reloaded, &Recovered)) && !Recovered, "wd_reload_pre_boot3");
  Check (!EFI_ERROR (C612WatchdogBeginBoot (&Reloaded, &Caps, &ApplyCustom)) &&
         !ApplyCustom && Reloaded.Watchdog.SafeModeActive == 1U &&
         Reloaded.Watchdog.LastFailureReason == C612_FAIL_BOOT_TIMEOUT_OR_HANG &&
         Reloaded.Watchdog.TotalSafeModeTriggers == 1U,
         "wd_boot3_triggers_safemode_skips_oc");

  // MarkBootSuccess clears BootAttemptCount, keeps SafeModeActive = 1 until explicit user clear!
  Check (!EFI_ERROR (C612WatchdogMarkBootSuccess (&Reloaded, &Caps)), "wd_mark_boot3_success");
  Check (!EFI_ERROR (C612ModConfigLoad (&Reloaded, &Recovered)) &&
         Reloaded.Watchdog.BootAttemptCount == 0U && Reloaded.Watchdog.SafeModeActive == 1U,
         "wd_safemode_persists_until_explicit_clear");

  // Explicit reset clears Safe Mode -> Boot 4 applies normally and clears counter on ReadyToBoot!
  Check (!EFI_ERROR (C612WatchdogClearSafeMode (&Reloaded, &Caps)), "wd_explicit_clear_safemode");
  Check (!EFI_ERROR (C612ModConfigLoad (&Reloaded, &Recovered)) &&
         Reloaded.Watchdog.SafeModeActive == 0U && Reloaded.Watchdog.BootAttemptCount == 0U,
         "wd_safemode_cleared_persisted");
  Check (!EFI_ERROR (C612WatchdogBeginBoot (&Reloaded, &Caps, &ApplyCustom)) &&
         ApplyCustom && Reloaded.Watchdog.BootAttemptCount == 1U, "wd_boot4_normal_apply");
  Check (!EFI_ERROR (C612WatchdogMarkBootSuccess (&Reloaded, &Caps)) &&
         Reloaded.Watchdog.BootAttemptCount == 0U, "wd_boot4_success_clears_counter");

  // Corrupt stored NVRAM C612ModConfig byte and verify CRC recovery!
  Reloaded.ActiveSettings.Pl1Watts ^= 0x00FFU;
  Status = gRT->SetVariable (
                  C612_MOD_CONFIG_NAME,
                  &gC612ModConfigGuid,
                  EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                  sizeof (Reloaded),
                  &Reloaded
                  );
  Check (!EFI_ERROR (Status), "wd_inject_corrupt_crc_in_nvram");
  Status = C612ModConfigLoad (&Cfg, &Recovered);
  Check (Status == EFI_COMPROMISED_DATA && Recovered &&
         Cfg.Watchdog.LastFailureReason == C612_FAIL_CRC_RECOVERY &&
         C612ModConfigValidate (&Cfg),
         "modconfig_corrupt_nvram_recovers_safe_defaults");
}

#endif

STATIC VOID RunBootStateChecks (VOID)
{
  STATIC C612_BOOT_LOG Log;
  STATIC C612_BOOT_LOG Actual;
  C612_BOOT_LOG_PROTOCOL Protocol = { &Log };
  EFI_GUID PeerProtocol = C612_PEER_BOOT_LOG_PROTOCOL_GUID;
  EFI_GUID PeerLog = C612_PEER_BOOT_LOG_GUID;
  EFI_GUID PeerBoot = C612_PEER_NEXT_BOOT_GUID;
  EFI_HANDLE Handle = NULL;
  C612_HW_CAPS Caps;
  C612_BOOT_TARGET Target;
  EFI_STATUS Status;
  UINT8 Wire[12];
  UINTN Size;

  ZeroMem (&Caps, sizeof (Caps));
  Log.Magic = C612_BOOT_LOG_MAGIC;
  Log.Version = C612_BOOT_LOG_VERSION;
  Log.Board = C612_BOARD;
  AsciiStrCpyS (Log.Text, sizeof (Log.Text), "A test boot");
  Log.Length = (UINT16)AsciiStrLen (Log.Text);
  Check (!CompareGuid (&gC612BootLogProtocolGuid, &gC612BootLogGuid) &&
         !CompareGuid (&gC612BootLogGuid, &gC612NextBootGuid) &&
         !CompareGuid (&gC612BootLogProtocolGuid, &PeerProtocol) &&
         !CompareGuid (&gC612BootLogGuid, &PeerLog) &&
         !CompareGuid (&gC612NextBootGuid, &PeerBoot), "boot_guids_distinct");
  Check (C612WriteNextBoot (C612BootCustomGui, &Caps) == EFI_WRITE_PROTECTED,
         "next_boot_native_write_locked");
  Check (!EFI_ERROR (C612ReadNextBoot (&Target)) && Target == C612BootNormal, "next_boot_missing_normal");
  Status = gBS->InstallProtocolInterface (&Handle, &PeerProtocol, EFI_NATIVE_INTERFACE, &Protocol);
  Check (!EFI_ERROR (Status) && C612ReadBootLog (&Actual) == EFI_NOT_FOUND, "peer_boot_log_protocol_ignored");
  if (!EFI_ERROR (Status)) gBS->UninstallProtocolInterface (Handle, &PeerProtocol, &Protocol);
  Handle = NULL;
  Status = gBS->InstallProtocolInterface (&Handle, &gC612BootLogProtocolGuid, EFI_NATIVE_INTERFACE, &Protocol);
  Check (!EFI_ERROR (Status) && !EFI_ERROR (C612ReadBootLog (&Actual)) &&
         CompareMem (&Actual, &Log, sizeof (Log)) == 0, "boot_log_protocol_roundtrip");
  Log.Board = C612_BOARD == 5810 ? 7810 : 5810;
  Check (C612ReadBootLog (&Actual) == EFI_COMPROMISED_DATA, "boot_log_wrong_board_payload_denied");
  Log.Board = C612_BOARD;
  if (!EFI_ERROR (Status)) gBS->UninstallProtocolInterface (Handle, &gC612BootLogProtocolGuid, &Protocol);

  Caps.IsVirtualized = TRUE;
  Caps.IsQemuTcgTestVm = TRUE;
  if (!C612CanWriteNvram (&Caps, NULL)) return;
  Status = gRT->SetVariable (C612_BOOT_LOG_VAR_NAME, &PeerLog, C612_LOG_ATTRIBUTES, sizeof (Log), &Log);
  Check (!EFI_ERROR (Status) && C612ReadBootLog (&Actual) == EFI_NOT_FOUND, "peer_boot_log_variable_ignored");
  Status = gRT->SetVariable (C612_BOOT_LOG_VAR_NAME, &gC612BootLogGuid, C612_LOG_ATTRIBUTES, sizeof (Log), &Log);
  Check (!EFI_ERROR (Status) && !EFI_ERROR (C612ReadBootLog (&Actual)) &&
         CompareMem (&Actual, &Log, sizeof (Log)) == 0, "boot_log_volatile_roundtrip");

  Status = C612WriteNextBoot (C612BootCustomGui, &Caps);
  Check (!EFI_ERROR (Status) && !EFI_ERROR (C612ReadNextBoot (&Target)) && Target == C612BootCustomGui,
         "next_boot_crc_roundtrip");
  Size = sizeof (Wire);
  Status = gRT->GetVariable (C612_NEXT_BOOT_VAR_NAME, &gC612NextBootGuid, NULL, &Size, Wire);
  Check (!EFI_ERROR (Status) && Size == sizeof (Wire), "next_boot_tiny_record");
  if (EFI_ERROR (Status)) return;
  Status = gRT->SetVariable (C612_NEXT_BOOT_VAR_NAME, &PeerBoot, C612_NEXT_ATTRIBUTES, sizeof (Wire), Wire);
  Check (!EFI_ERROR (Status) && !EFI_ERROR (C612WriteNextBoot (C612BootNormal, &Caps)) &&
         !EFI_ERROR (C612ReadNextBoot (&Target)) && Target == C612BootNormal, "peer_next_boot_variable_ignored");
  Wire[4] ^= 1;
  WriteUnaligned32 ((UINT32 *)(Wire + 8), CalculateCrc32 (Wire, 8));
  Status = gRT->SetVariable (C612_NEXT_BOOT_VAR_NAME, &gC612NextBootGuid, C612_NEXT_ATTRIBUTES, sizeof (Wire), Wire);
  Check (!EFI_ERROR (Status) && C612ReadNextBoot (&Target) == EFI_COMPROMISED_DATA &&
         Target == C612BootNormal, "next_boot_wrong_board_payload_denied");
  Wire[4] ^= 1;
  Status = gRT->SetVariable (C612_NEXT_BOOT_VAR_NAME, &gC612NextBootGuid, C612_NEXT_ATTRIBUTES, sizeof (Wire), Wire);
  Check (!EFI_ERROR (Status) && C612ReadNextBoot (&Target) == EFI_COMPROMISED_DATA,
         "next_boot_bad_crc_denied");
}

STATIC VOID RunBoardChecks (VOID)
{
  STATIC CONST EFI_GUID Own[] = { C612_MOD_CONFIG_GUID_INIT, C612_NVME_POLICY_GUID,
    C612_GUI_FILE_GUID, C612_MOD_INIT_FILE_GUID, C612_NVME_FILE_GUID };
  STATIC CONST EFI_GUID Peer[] = { C612_PEER_MOD_CONFIG_GUID_INIT, C612_PEER_NVME_POLICY_GUID,
    C612_PEER_GUI_FILE_GUID, C612_PEER_MOD_INIT_FILE_GUID, C612_PEER_NVME_FILE_GUID };
  CONST CHAR8 *PeerModel = C612_BOARD == 7810 ?
    "Dell Precision Tower 5810" : "Dell Precision Tower 7810";
  C612_HW_CAPS Caps;
  C612_PACKAGE_POLICY Policy;
  C612_MOD_CONFIG Cfg;
  UINTN Index;
  UINTN PeerIndex;
  BOOLEAN Isolated = TRUE;

  ZeroMem (&Caps, sizeof (Caps));
  LogLine ("BOARD %a\r\n", C612_BOARD_NAME);
  Check (C612MatchBoard (C612_BOARD_VENDOR, C612_BOARD_PRODUCT, "A34", &gC612SetupVarStoreGuid,
                         C612_SETUP_SIZE, C612_INTEL_SETUP_SIZE), "selected_board_accepted");
  Check (!C612MatchBoard (C612_BOARD_VENDOR, PeerModel, "A34", &gC612SetupVarStoreGuid,
                          C612_SETUP_SIZE, C612_INTEL_SETUP_SIZE), "cross_board_smbios_denied");
  Check (!C612MatchBoard (C612_BOARD_VENDOR, C612_BOARD_PRODUCT, "A34", &gC612SetupVarStoreGuid,
                          C612_SETUP_SIZE - 1, C612_INTEL_SETUP_SIZE), "invalid_store_size_denied");
  for (Index = 0; Index < ARRAY_SIZE (Own); ++Index) {
    for (PeerIndex = 0; PeerIndex < ARRAY_SIZE (Peer); ++PeerIndex) {
      Isolated &= (BOOLEAN)!CompareGuid (&Own[Index], &Peer[PeerIndex]);
    }
  }
  Check (Isolated && !C612MatchBoard (C612_BOARD_VENDOR, C612_BOARD_PRODUCT, "A34", &Peer[0],
                                    C612_SETUP_SIZE, C612_INTEL_SETUP_SIZE), "cross_board_guid_denied");
  C612ModConfigInitDefaults (&Cfg);
  Check (Cfg.Edk2NvmeEnable == 0 && C612ModConfigValidate (&Cfg), "default_off_crc_valid");
  Cfg.Magic = C612_BOARD == 7810 ? 0x30313835U : 0x30313837U;
  Cfg.Edk2NvmeEnable = 1;
  Cfg.Crc32 = C612ModConfigComputeCrc32 (&Cfg);
  Check (!C612ModConfigValidate (&Cfg), "cross_board_crc_payload_denied");
#if C612_OVMF_MOCK_BUILD
  Caps.IsVirtualized = TRUE;
  Caps.IsQemuTcgTestVm = TRUE;
  if (C612CanWriteNvram (&Caps, NULL)) {
    EFI_GUID PeerGuid = C612_PEER_MOD_CONFIG_GUID_INIT;
    C612_MOD_CONFIG Reloaded;
    BOOLEAN Recovered;
    EFI_STATUS Status;
    Status = gRT->SetVariable (C612_MOD_CONFIG_NAME, &PeerGuid,
                              EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                              sizeof (Cfg), &Cfg);
    Check (!EFI_ERROR (Status) && !EFI_ERROR (C612ModConfigLoad (&Reloaded, &Recovered)) &&
           Recovered && Reloaded.Edk2NvmeEnable == 0, "peer_nvram_namespace_ignored");
  }
#else
  Check (!C612CanReadConfig (), "ovmf_native_read_identity_denied");
#endif

  Caps.PackageCount = 1;
  Caps.Packages[0].CpuSignature = C612_CPUID_HASWELL_EP_V3;
  Caps.Packages[0].Archetype = C612_CPU_LOCKED_V3;
  Caps.Packages[0].LocksValid = TRUE;
  C612EvaluatePackages (&Caps, &Policy);
  Check (Policy.TopologyValid && Policy.LocksValid &&
         Policy.WithTbuAvailable == C612_BOARD_WITH_TBU, "package_one");
  Caps.PackageCount = 2;
  Caps.Packages[1] = Caps.Packages[0];
  C612EvaluatePackages (&Caps, &Policy);
  Check (Policy.TopologyValid == (C612_BOARD == 7810) && !Policy.WithTbuAvailable, "package_two");
  if (C612_BOARD == 7810) {
    C612_OC_PROFILE Profile;
    ZeroMem (&Profile, sizeof (Profile));
    Profile.Pl1Watts = 120;
    Caps.CpuSignature = Caps.Packages[0].CpuSignature;
    Check (!EFI_ERROR (C612ModConfigValidateProfile (&Profile, &Caps, NULL)), "two_package_power_allowed_by_policy");
    Caps.Packages[1].OcLocked = TRUE;
    Caps.Packages[1].PowerLocked = TRUE;
    Check (C612ModConfigValidateProfile (&Profile, &Caps, NULL) == EFI_UNSUPPORTED,
           "socket_one_power_lock_denied");
    Caps.Packages[1].CpuSignature = C612_CPUID_BROADWELL_EP_V4;
    Caps.Packages[1].Archetype = C612_CPU_LOCKED_V4;
    C612EvaluatePackages (&Caps, &Policy);
    Check (Policy.MixedCpu && Policy.AnyOcLocked && Policy.AnyPowerLocked, "socket_one_lock_and_mixed_cpu");
    C612ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.TbuV3Enabled = 1;
    Cfg.Crc32 = C612ModConfigComputeCrc32 (&Cfg);
    Check (!C612ModConfigValidate (&Cfg) &&
           C612ModConfigValidateProfile (&Cfg.ActiveSettings, NULL, NULL) == EFI_UNSUPPORTED,
           "t7810_no_tbu");
  }
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;

  (VOID)SystemTable;
  Status = OpenLogFile (ImageHandle);
  if (EFI_ERROR (Status)) {
    Print (L"C612ConfigTest: failed to open log: %r\r\n", Status);
    return Status;
  }

  LogLine ("C612ConfigTest p2v2 start (allowReal=%u mock=%u profile=%u)\r\n",
           (UINT32)C612_ALLOW_REAL_NVRAM_WRITE,
           (UINT32)C612_OVMF_MOCK_BUILD,
           (UINT32)C612_TEST_PROFILE);

  RunBoardChecks ();
  RunBootStateChecks ();
#if C612_OVMF_MOCK_BUILD == 0
  RunRealModeSafetyTests ();
#else
  RunMockSuite ((UINT32)C612_TEST_PROFILE);
#endif

  LogLine ("SUMMARY passed=%u failed=%u\r\n", gChecksPassed, gChecksFailed);
  LogLine ("END C612CONFIG status=%a\r\n", (gChecksFailed == 0U) ? "OK" : "FAIL");
  gLogFile->Flush (gLogFile);
  gLogFile->Close (gLogFile);

  Print (L"C612ConfigTest: passed=%u failed=%u\r\n", gChecksPassed, gChecksFailed);
  return (gChecksFailed == 0U) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}
