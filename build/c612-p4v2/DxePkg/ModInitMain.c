/** @file
  C612ModInitDxe — Early DXE Driver for Dell Precision C612 (C612 / BIOS A34).

  Designed to reside in the Dell DXE FV (BDB6C5ED, 1.69 MiB free) and dispatch
  before both PciBus::Start() (Bds step 2) and ExitPmAuth/EndOfDxe (Bds step 21).

  Execution order:
    1. Hardware capability detection (#GP-safe MSRs, CPUID, read-only ReBAR scan)
    2. Load Setup/IntelSetup read-only + CRC32-verified C612ModConfig
    3. Compile-time + runtime hardware safety gate (C612_ALLOW_REAL_HW_APPLY==0
       in production real builds performs ZERO hardware or NVRAM writes)
    4. 2-Failure Safe Mode Watchdog (runs FIRST before any OC/ReBAR/F2 actions)
    5. Pre-lock OC / Power / Ring / FIVR engine + S3 Boot Script replay
    6. Pre-PciBus Resizable BAR (ExtCap 0x0015) gated by Setup +0x2A
    7. Zero-patch AMI_POST_MANAGER_PROTOCOL F2 hook with stock Setup fallback
    8. EVT_SIGNAL_READY_TO_BOOT callback to clear BootAttemptCount on healthy boot
**/

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <C612DxeInternal.h>

C612_DXE_CTX  gDxeCtx;

EFI_GUID  gC612AmiPostManagerProtocolGuid = C612_AMI_POST_MANAGER_PROTOCOL_GUID;
EFI_GUID  gC612GuiFfsFileGuid             = C612_GUI_FFS_FILE_GUID;
EFI_GUID  gC612DxeStatusProtocolGuid      = C612_DXE_STATUS_PROTOCOL_GUID;
EFI_GUID  gC612MockPciExtCapGuid          = C612_MOCK_PCI_EXTCAP_GUID;
EFI_GUID  gC612MockGuiProviderGuid        = C612_MOCK_GUI_PROVIDER_GUID;

STATIC EFI_HANDLE  mStatusProtocolHandle   = NULL;

STATIC
VOID
CopyStatusStr (
  OUT CHAR8        *Dst,
  IN  UINTN        DstSize,
  IN  CONST CHAR8  *Src
  )
{
  UINTN  Len;

  if (Dst == NULL || DstSize == 0U) {
    return;
  }
  if (Src == NULL) {
    Dst[0] = '\0';
    return;
  }
  Len = AsciiStrLen (Src);
  if (Len >= DstSize) {
    Len = DstSize - 1U;
  }
  CopyMem (Dst, Src, Len);
  Dst[Len] = '\0';
}

VOID
C612PublishStatus (
  IN OUT C612_DXE_CTX  *Ctx
  )
{
 #if !C612_GUI_ONLY
  EFI_STATUS        Status;
 #endif
  C612_DXE_STATUS  *Existing;

  Ctx->Status.Magic            = C612_DXE_STATUS_MAGIC;
  Ctx->Status.Version          = C612_DXE_STATUS_VERSION;
  Ctx->Status.StructSize       = (UINT16)sizeof (C612_DXE_STATUS);
  Ctx->Status.BootAttemptCount = Ctx->ModConfig.Watchdog.BootAttemptCount;
  Ctx->Status.SafeModeActive   = Ctx->ModConfig.Watchdog.SafeModeActive;

  // Publish/refresh RAM protocol interface (zero NVRAM writes in production real mode).
  if (mStatusProtocolHandle == NULL && gBS != NULL) {
    Existing = NULL;
    if (EFI_ERROR (gBS->LocateProtocol (&gC612DxeStatusProtocolGuid, NULL, (VOID **)&Existing))) {
      gBS->InstallProtocolInterface (
             &mStatusProtocolHandle,
             &gC612DxeStatusProtocolGuid,
             EFI_NATIVE_INTERFACE,
             &Ctx->Status
             );
    }
  }

 #if !C612_GUI_ONLY
  // Also mirror into volatile runtime variable ONLY when NVRAM writes are explicitly allowed
  // (keeps production real mode strictly zero-NVRAM-write).
  if (gRT != NULL && C612CanWriteNvram (&Ctx->Caps, NULL)) {
    Status = gRT->SetVariable (
                    C612_DXE_STATUS_VAR_NAME,
                    &gC612ModConfigGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof (Ctx->Status),
                    &Ctx->Status
                    );
    if (!EFI_ERROR (Status)) {
      Ctx->Status.NvramWriteCount++;
    }
  }
 #endif
}

#if C612_GUI_ONLY
// Dedicated Stage5B.inf excludes the hardware engines and MSR assembly.
EFI_STATUS
EFIAPI
C612ModInitDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  (VOID)SystemTable;
  ZeroMem (&gDxeCtx, sizeof (gDxeCtx));
  gDxeCtx.ImageHandle = ImageHandle;
  CopyStatusStr (gDxeCtx.Status.GateReason, sizeof (gDxeCtx.Status.GateReason),
                 "Stage 5B: F2 only, real hardware and NVRAM writes locked");
  // Zero is the enum's Verified value. Skipped operations must report Locked.
  gDxeCtx.Status.PowerLimitState = C612_STATE_LOCKED;
  gDxeCtx.Status.RingRatioState  = C612_STATE_LOCKED;
  gDxeCtx.Status.FivrState       = C612_STATE_LOCKED;
  gDxeCtx.Status.TbuV3State      = C612_STATE_LOCKED;
  gDxeCtx.Status.ReBarState      = C612_STATE_LOCKED;
  // Missing config initializes defaults in RAM. Fail closed on read/CRC errors.
  Status = C612ModConfigLoad (&gDxeCtx.ModConfig, NULL);
  if (EFI_ERROR (Status)) {
    CopyStatusStr (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason),
                   "Unreadable configuration, stock Setup preserved");
  } else if (gDxeCtx.ModConfig.Watchdog.SafeModeActive != 0U ||
             gDxeCtx.ModConfig.Watchdog.BootAttemptCount >= 2U) {
    gDxeCtx.Status.SafeModeBypassed = TRUE;
  } else {
    C612HotkeyHookInit (&gDxeCtx);
  }
  C612PublishStatus (&gDxeCtx);
  return EFI_SUCCESS;
}
#else
VOID
C612NotifyBootHealthy (
  IN OUT C612_DXE_CTX  *Ctx
  )
{
  EFI_STATUS  Status;

  if (Ctx->Status.ReadyToBootCleared) {
    return;
  }

  if (!C612CanWriteNvram (&Ctx->Caps, NULL)) {
    return;
  }

  Status = C612WatchdogMarkBootSuccess (&Ctx->ModConfig, &Ctx->Caps);
  if (!EFI_ERROR (Status)) {
    Ctx->Status.NvramWriteCount++;
    Ctx->Status.ReadyToBootCleared = TRUE;
    C612Log ("Watchdog healthy BootAttemptCount=0 SafeModeActive=%u\r\n",
             Ctx->ModConfig.Watchdog.SafeModeActive);
    C612LogCheckpoint (0);
    C612PublishStatus (Ctx);
  }
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  (VOID)Event;
  (VOID)Context;

  // Healthy boot reached ReadyToBoot: clear BootAttemptCount = 0.
  // SafeModeActive (if set) remains latched until user explicitly clears it.
  C612NotifyBootHealthy (&gDxeCtx);
}

#include <C612NvmePolicy.h>

// The only positive publication follows a successful BeginBoot. Never re-evaluate
// the persisted counter here (a healthy second attempt has already reached two).
STATIC VOID
PublishNvme (C612_NVME_REASON Reason)
{
  STATIC C612_NVME_POLICY_PROTOCOL Policy;
  STATIC EFI_GUID Guid = C612_NVME_POLICY_GUID;
  EFI_HANDLE Handle = NULL;
  VOID *Previous;
  C612Log ("NVMe policy verdict=%u SafeModeActive=%u\r\n", Reason, gDxeCtx.ModConfig.Watchdog.SafeModeActive);
  if (Policy.Magic || !EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, &Previous))) {
    return;
  }
  Policy.Magic = C612_NVME_MAGIC;
  Policy.Size = sizeof (Policy);
  Policy.Revision = 1;
  Policy.Reason = (UINT8)Reason;
  Policy.SafeMode = gDxeCtx.ModConfig.Watchdog.SafeModeActive;
  Policy.AllowEdk2Nvme = (UINT8)(Reason == NvmeAllowed && !Policy.SafeMode);
  // An installation failure leaves the candidate unavailable.
  gBS->InstallProtocolInterface (&Handle, &Guid, EFI_NATIVE_INTERFACE, &Policy);
}

STATIC C612_NVME_REASON
NvmeBootDecision (EFI_STATUS WatchdogStatus, BOOLEAN Apply, BOOLEAN Recovered)
{
  CONST UINT8 *Setup = gDxeCtx.StoreSession.SetupOriginal;
  if (Recovered) return NvmeBadConfig;
  if (EFI_ERROR (WatchdogStatus)) return NvmeWatchdogError;
  if (!Apply || gDxeCtx.ModConfig.Watchdog.SafeModeActive) return NvmeSafeMode;
#if C612_OVMF_MOCK_BUILD
  if (!gDxeCtx.Caps.IsQemuTcgTestVm) return NvmeNoPlatform;
#else
  if (!gDxeCtx.Caps.IsNativeDellC612A34 || !gDxeCtx.Caps.LiveHardwareValidated ||
      gDxeCtx.Caps.IsVirtualized) return NvmeNoPlatform;
#endif
  if (gDxeCtx.ModConfig.Edk2NvmeEnable != 1) return NvmeDisabled;
  // SetupPrep QIDs 215, 2743 and 25E. Unknown or mixed boot modes fail closed.
  if (!gDxeCtx.SetupStoreLoaded || Setup[0xDB] != 1 || Setup[0x54] || Setup[0x25C]) {
    return NvmeLegacyOrUnknown;
  }
  return NvmeAllowed;
}

EFI_STATUS
EFIAPI
C612ModInitDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS   Status;
  CONST CHAR8  *GateReason;
  BOOLEAN      RecoveredDefault;
  BOOLEAN      ApplyCustomActions;
  EFI_EVENT    ReadyToBootEvent;

  (VOID)SystemTable;

  ZeroMem (&gDxeCtx, sizeof (gDxeCtx));
  gDxeCtx.ImageHandle = ImageHandle;
 #if C612_ALLOW_REAL_HW_APPLY != 0
  gDxeCtx.Status.RealHwApplyAllowed = TRUE;
 #else
  gDxeCtx.Status.RealHwApplyAllowed = FALSE;
 #endif

  gDxeCtx.Status.PowerLimitState = C612_STATE_UNKNOWN;
  gDxeCtx.Status.RingRatioState  = C612_STATE_UNKNOWN;
  gDxeCtx.Status.FivrState       = C612_STATE_UNKNOWN;
  gDxeCtx.Status.TbuV3State      = C612_STATE_UNKNOWN;
  gDxeCtx.Status.ReBarState      = C612_STATE_UNKNOWN;

  C612LogInit ();

  // 1. Hardware capability detection (read-only, #GP-guarded).
  C612HwInitAndDetect (&gDxeCtx.Caps, &gDxeCtx.Status.MicrocodeRev);
  gDxeCtx.Status.CpuSignature = gDxeCtx.Caps.CpuSignature;
  gDxeCtx.Status.CpuArchetype = C612ClassifyCpu (&gDxeCtx.Caps);
  C612LogCpu (C612_BOARD_WITH_TBU ? "before TBU decision" : "stock NoTBU", TRUE);

  // 2. Read-only load of IntelSetup/Setup (for Setup +0x2A Above 4G check) & CRC32-verified C612ModConfig.
  Status = C612StoreLoad (&gDxeCtx.StoreSession);
  gDxeCtx.SetupStoreLoaded = (BOOLEAN)(!EFI_ERROR (Status));

  RecoveredDefault = FALSE;
  Status = C612ModConfigLoad (&gDxeCtx.ModConfig, &RecoveredDefault);
  // 3. Hard compile-time + runtime hardware safety gate.
  GateReason                      = NULL;
  gDxeCtx.Status.CanApplyHardware = C612DxeCanApplyHardware (&gDxeCtx.Caps, &GateReason);
  CopyStatusStr (gDxeCtx.Status.GateReason, sizeof (gDxeCtx.Status.GateReason), GateReason);

  if (!gDxeCtx.Status.CanApplyHardware) {
    C612Log ("Write-locked watchdog count=%u safe=%u; gate=%a\r\n",
             gDxeCtx.ModConfig.Watchdog.BootAttemptCount, gDxeCtx.ModConfig.Watchdog.SafeModeActive, GateReason);
    PublishNvme (NvmeNoPlatform);
    // Production real build with C612_ALLOW_REAL_HW_APPLY == 0:
    // perform ZERO hardware writes and ZERO NVRAM writes, publish RAM status, exit cleanly.
    gDxeCtx.Status.ApplyCustomActions = FALSE;
    C612ReleaseGpHandler ();
    C612HotkeyHookInit (&gDxeCtx);
    C612LogOutcome ();
    C612PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }

#if !C612_WITH_TBU
  if (EFI_ERROR (Status)) {
    PublishNvme (NvmeBadConfig);
    C612ReleaseGpHandler ();
    C612HotkeyHookInit (&gDxeCtx);
    C612LogOutcome ();
    C612PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
  // Ignore any legacy request, even from a valid pre-existing profile.
  gDxeCtx.ModConfig.ActiveSettings.TbuV3Enabled = 0;
#endif
#if C612_WITH_TBU
  if (EFI_ERROR (Status)) {
    PublishNvme (NvmeBadConfig);
    // Bad configuration must never suppress stock recovery.
    TbuPrepare (&gDxeCtx, FALSE);
    C612ReleaseGpHandler ();
    C612HotkeyHookInit (&gDxeCtx);
    C612LogOutcome ();
    C612PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
#endif
  // 4. 2-Failure Safe Mode Watchdog (MUST run BEFORE any OC, FIVR, ReBAR, or F2 hook).
  ApplyCustomActions = FALSE;
  C612Log ("Watchdog before BootAttemptCount=%u SafeModeActive=%u\r\n",
           gDxeCtx.ModConfig.Watchdog.BootAttemptCount, gDxeCtx.ModConfig.Watchdog.SafeModeActive);
  Status             = C612WatchdogBeginBoot (&gDxeCtx.ModConfig, &gDxeCtx.Caps, &ApplyCustomActions);
  C612Log ("Watchdog after BootAttemptCount=%u SafeModeActive=%u status=%r\r\n",
           gDxeCtx.ModConfig.Watchdog.BootAttemptCount, gDxeCtx.ModConfig.Watchdog.SafeModeActive, Status);
  PublishNvme (NvmeBootDecision (Status, ApplyCustomActions, RecoveredDefault));
  if (!EFI_ERROR (Status)) {
    gDxeCtx.Status.NvramWriteCount++;
  }
  if (EFI_ERROR (Status)) {
#if C612_WITH_TBU
    TbuPrepare (&gDxeCtx, FALSE);
#endif
    // BeginBoot can set ApplyCustomActions before persisting the increment.
    C612ReleaseGpHandler ();
    C612HotkeyHookInit (&gDxeCtx);
    C612LogOutcome ();
    C612PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
  gDxeCtx.Status.ApplyCustomActions = ApplyCustomActions;
  gDxeCtx.AllowNextBoot = !RecoveredDefault;
  C612LogCheckpoint (0);

  if (!ApplyCustomActions || gDxeCtx.ModConfig.Watchdog.SafeModeActive != 0U) {
#if C612_WITH_TBU
    TbuPrepare (&gDxeCtx, FALSE);
#endif
    // Safe Mode triggered or already latched: skip ALL OC/FIVR/ReBAR/F2 hooks -> 100% stock boot!
    gDxeCtx.Status.SafeModeBypassed = TRUE;
    gDxeCtx.Status.PowerLimitState  = C612_STATE_LOCKED;
    gDxeCtx.Status.RingRatioState   = C612_STATE_LOCKED;
    gDxeCtx.Status.FivrState        = C612_STATE_LOCKED;
    gDxeCtx.Status.TbuV3State       = C612_STATE_LOCKED;
    gDxeCtx.Status.ReBarState       = C612_STATE_LOCKED;
    CopyStatusStr (gDxeCtx.Status.ReBarReason, sizeof (gDxeCtx.Status.ReBarReason), "Bypassed: SafeModeActive == 1");
    CopyStatusStr (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason), "Bypassed: SafeModeActive == 1 (stock AMITSE F2 preserved)");
    C612ReleaseGpHandler ();
    C612HotkeyHookInit (&gDxeCtx);
    C612LogOutcome ();
    C612PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }

  // 5. Register EVT_SIGNAL_READY_TO_BOOT to reset BootAttemptCount = 0 on healthy boot.
  ReadyToBootEvent = NULL;
  Status           = gBS->CreateEventEx (
                            EVT_NOTIFY_SIGNAL,
                            TPL_CALLBACK,
                            OnReadyToBoot,
                            NULL,
                            &gEfiEventReadyToBootGuid,
                            &ReadyToBootEvent
                            );
  if (!EFI_ERROR (Status) && ReadyToBootEvent != NULL) {
    gDxeCtx.Status.ReadyToBootRegistered = TRUE;
  } else {
    gDxeCtx.Status.ApplyCustomActions = FALSE;
#if C612_WITH_TBU
    TbuPrepare (&gDxeCtx, FALSE);
#endif
    C612ReleaseGpHandler ();
    C612HotkeyHookInit (&gDxeCtx);
    C612LogOutcome ();
    C612PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }

  // 6. Initialize S3 Boot Script replay recorder (gracefully no-ops if absent).
  C612S3Init (&gDxeCtx);

  if (!C612OcPreflight (&gDxeCtx)) {
    C612Log ("OC preflight failed: %a\r\n", gDxeCtx.Status.ProfileRejectReason);
    gDxeCtx.Status.ApplyCustomActions = FALSE;
    C612ReleaseGpHandler ();
    C612HotkeyHookInit (&gDxeCtx);
    C612LogOutcome ();
    C612PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
#if C612_WITH_TBU
  if (!TbuPrepare (&gDxeCtx, TRUE)) {
    gDxeCtx.Status.ApplyCustomActions = FALSE;
    gDxeCtx.Status.PowerLimitState = C612_STATE_LOCKED;
    gDxeCtx.Status.RingRatioState = C612_STATE_LOCKED;
    gDxeCtx.Status.FivrState = C612_STATE_LOCKED;
    gDxeCtx.Status.ReBarState = C612_STATE_LOCKED;
    C612ReleaseGpHandler ();
    C612HotkeyHookInit (&gDxeCtx);
    C612LogOutcome ();
    C612PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
#endif
#if C612_WITH_TBU
  C612LogCpu ("after TBU decision", FALSE);
#endif
  // 7. Apply pre-lock OC, Power (0x610), Ring (0x620), FIVR (0x150).
  //    (Never modifies PRE_DXE_MRC_RISK memory-training NVRAM overrides.)
  C612OcEngineApply (&gDxeCtx);

  C612Log ("OC preflight passed packages=%u\r\n", (UINT32)gDxeCtx.Status.PackageCount);

  // 8. Pre-PciBus Resizable BAR (ExtCap 0x0015), gated by Setup +0x2A.
  if (gDxeCtx.Status.ProfileValid) {
    C612ReBarApplyPrePciBus (&gDxeCtx);
  }

  C612Log ("ReBAR pre-PciBus pass complete\r\n");
  C612LogCheckpoint (C612_LOG_REBAR);

  // 9. Finalize IA32 < 4 GiB NVS MSR replay thunk into S3 Boot Script (if any MSRs queued).
  C612S3FinalizeMsrThunk (&gDxeCtx);

  C612ReleaseGpHandler ();
  // 10. Install zero-patch AMI_POST_MANAGER_PROTOCOL F2 hook with stock Setup fallback.
  C612HotkeyHookInit (&gDxeCtx);
  C612LogOutcome ();

  C612PublishStatus (&gDxeCtx);
  return EFI_SUCCESS;
}
#endif
