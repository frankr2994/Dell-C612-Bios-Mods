/** @file
  T5810ModInitDxe — Early DXE Driver for Dell Precision T5810 (C612 / BIOS A34).

  Designed to reside in the Dell DXE FV (BDB6C5ED, 1.69 MiB free) and dispatch
  before both PciBus::Start() (Bds step 2) and ExitPmAuth/EndOfDxe (Bds step 21).

  Execution order:
    1. Hardware capability detection (#GP-safe MSRs, CPUID, read-only ReBAR scan)
    2. Load Setup/IntelSetup read-only + CRC32-verified T5810ModConfig
    3. Compile-time + runtime hardware safety gate (T5810_ALLOW_REAL_HW_APPLY==0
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
#include <T5810DxeInternal.h>
#if T5810_ALLOW_REAL_HW_APPLY
#include "../../p3v5/RuntimeChecks.h"
#endif

T5810_DXE_CTX  gDxeCtx;

EFI_GUID  gT5810AmiPostManagerProtocolGuid = T5810_AMI_POST_MANAGER_PROTOCOL_GUID;
EFI_GUID  gT5810GuiFfsFileGuid             = T5810_GUI_FFS_FILE_GUID;
EFI_GUID  gT5810DxeStatusProtocolGuid      = T5810_DXE_STATUS_PROTOCOL_GUID;
EFI_GUID  gT5810MockPciExtCapGuid          = T5810_MOCK_PCI_EXTCAP_GUID;
EFI_GUID  gT5810MockGuiProviderGuid        = T5810_MOCK_GUI_PROVIDER_GUID;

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
T5810PublishStatus (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
 #if !T5810_GUI_ONLY
  EFI_STATUS        Status;
 #endif
  T5810_DXE_STATUS  *Existing;

  Ctx->Status.Magic            = T5810_DXE_STATUS_MAGIC;
  Ctx->Status.Version          = T5810_DXE_STATUS_VERSION;
  Ctx->Status.StructSize       = (UINT16)sizeof (T5810_DXE_STATUS);
  Ctx->Status.BootAttemptCount = Ctx->ModConfig.Watchdog.BootAttemptCount;
  Ctx->Status.SafeModeActive   = Ctx->ModConfig.Watchdog.SafeModeActive;

  // Publish/refresh RAM protocol interface (zero NVRAM writes in production real mode).
  if (mStatusProtocolHandle == NULL && gBS != NULL) {
    Existing = NULL;
    if (EFI_ERROR (gBS->LocateProtocol (&gT5810DxeStatusProtocolGuid, NULL, (VOID **)&Existing))) {
      gBS->InstallProtocolInterface (
             &mStatusProtocolHandle,
             &gT5810DxeStatusProtocolGuid,
             EFI_NATIVE_INTERFACE,
             &Ctx->Status
             );
    }
  }

 #if !T5810_GUI_ONLY
  // Also mirror into volatile runtime variable ONLY when NVRAM writes are explicitly allowed
  // (keeps production real mode strictly zero-NVRAM-write).
  if (gRT != NULL && T5810CanWriteNvram (&Ctx->Caps, NULL)) {
    Status = gRT->SetVariable (
                    T5810_DXE_STATUS_VAR_NAME,
                    &gT5810ModConfigGuid,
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

#if T5810_GUI_ONLY
// Dedicated Stage5B.inf excludes the hardware engines and MSR assembly.
EFI_STATUS
EFIAPI
T5810ModInitDxeEntry (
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
  gDxeCtx.Status.CoreRatioState    = T5810_STATE_LOCKED;
  gDxeCtx.Status.PowerLimitState   = T5810_STATE_LOCKED;
  gDxeCtx.Status.CurrentLimitState = T5810_STATE_LOCKED;
  gDxeCtx.Status.RingRatioState    = T5810_STATE_LOCKED;
  gDxeCtx.Status.FivrState         = T5810_STATE_LOCKED;
  gDxeCtx.Status.SvidVccinState    = T5810_STATE_LOCKED;
  gDxeCtx.Status.TbuV3State        = T5810_STATE_LOCKED;
  gDxeCtx.Status.ReBarState        = T5810_STATE_LOCKED;
  // Missing config initializes defaults in RAM. Fail closed on read/CRC errors.
  Status = T5810ModConfigLoad (&gDxeCtx.ModConfig, NULL);
  if (EFI_ERROR (Status)) {
    CopyStatusStr (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason),
                   "Unreadable configuration, stock Setup preserved");
  } else if (gDxeCtx.ModConfig.Watchdog.SafeModeActive != 0U ||
             gDxeCtx.ModConfig.Watchdog.BootAttemptCount >= 2U) {
    gDxeCtx.Status.SafeModeBypassed = TRUE;
  } else {
    T5810HotkeyHookInit (&gDxeCtx);
  }
  T5810PublishStatus (&gDxeCtx);
  return EFI_SUCCESS;
}
#else
VOID
T5810NotifyBootHealthy (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  EFI_STATUS  Status;

  if (Ctx->Status.ReadyToBootCleared) {
    return;
  }

  if (!T5810CanWriteNvram (&Ctx->Caps, NULL)) {
    return;
  }

  Status = T5810WatchdogMarkBootSuccess (&Ctx->ModConfig, &Ctx->Caps);
  if (!EFI_ERROR (Status)) {
    Ctx->Status.NvramWriteCount++;
    Ctx->Status.ReadyToBootCleared = TRUE;
    T5810PublishStatus (Ctx);
  }
}

STATIC
VOID
EFIAPI
OnEndOfDxe (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  (VOID)Event;
  (VOID)Context;

  if (!gDxeCtx.Status.ApplyCustomActions || !gDxeCtx.Status.CanApplyHardware ||
      gDxeCtx.ModConfig.Watchdog.SafeModeActive != 0U)
  {
    return;
  }

  // Re-apply pre-lock OC MSRs after PpmInitialize has dispatched (before ExitPmAuth locks them),
  // finalize any deferred pre-PciBus ReBAR S3 bus numbers, and refresh the IA32 NVS S3 thunk.
  gDxeCtx.EndOfDxePass = TRUE;
  T5810OcEngineApply (&gDxeCtx);
  T5810ReBarFinalizeS3AtEndOfDxe (&gDxeCtx);
  T5810S3FinalizeMsrThunk (&gDxeCtx);
  gDxeCtx.EndOfDxePass            = FALSE;
  gDxeCtx.Status.EndOfDxeReapplied = TRUE;
  T5810PublishStatus (&gDxeCtx);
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

  // Unhook ConInEx before OS bootloaders execute.
  T5810HotkeyUnhookConIn ();

  // Healthy boot reached ReadyToBoot: clear BootAttemptCount = 0.
  // SafeModeActive (if set) remains latched until user explicitly clears it.
  T5810NotifyBootHealthy (&gDxeCtx);
}

#include <T5810NvmePolicy.h>

// The only positive publication follows a successful BeginBoot. Never re-evaluate
// the persisted counter here (a healthy second attempt has already reached two).
STATIC VOID
PublishNvme (T5810_NVME_REASON Reason)
{
  STATIC T5810_NVME_POLICY_PROTOCOL Policy;
  STATIC EFI_GUID Guid = T5810_NVME_POLICY_GUID;
  EFI_HANDLE Handle = NULL;
  VOID *Previous;
  if (Policy.Magic || !EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, &Previous))) {
    return;
  }
  Policy.Magic = T5810_NVME_MAGIC;
  Policy.Size = sizeof (Policy);
  Policy.Revision = 1;
  Policy.Reason = (UINT8)Reason;
  Policy.SafeMode = gDxeCtx.ModConfig.Watchdog.SafeModeActive;
  Policy.AllowEdk2Nvme = (UINT8)(Reason == NvmeAllowed && !Policy.SafeMode);
  // An installation failure leaves the candidate unavailable.
  gBS->InstallProtocolInterface (&Handle, &Guid, EFI_NATIVE_INTERFACE, &Policy);
}

STATIC T5810_NVME_REASON
NvmeBootDecision (EFI_STATUS WatchdogStatus, BOOLEAN Apply, BOOLEAN Recovered)
{
  CONST UINT8 *Setup = gDxeCtx.StoreSession.SetupOriginal;
  if (Recovered) return NvmeBadConfig;
  if (EFI_ERROR (WatchdogStatus)) return NvmeWatchdogError;
  if (!Apply || gDxeCtx.ModConfig.Watchdog.SafeModeActive) return NvmeSafeMode;
#if T5810_OVMF_MOCK_BUILD
  if (!gDxeCtx.Caps.IsQemuTcgTestVm) return NvmeNoPlatform;
#else
  if (!gDxeCtx.Caps.IsNativeDellT5810A34 || !gDxeCtx.Caps.LiveHardwareValidated ||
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
T5810ModInitDxeEntry (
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
 #if T5810_ALLOW_REAL_HW_APPLY != 0
  gDxeCtx.Status.RealHwApplyAllowed = TRUE;
 #else
  gDxeCtx.Status.RealHwApplyAllowed = FALSE;
 #endif

  gDxeCtx.Status.CoreRatioState    = T5810_STATE_UNKNOWN;
  gDxeCtx.Status.PowerLimitState   = T5810_STATE_UNKNOWN;
  gDxeCtx.Status.CurrentLimitState = T5810_STATE_UNKNOWN;
  gDxeCtx.Status.RingRatioState    = T5810_STATE_UNKNOWN;
  gDxeCtx.Status.FivrState         = T5810_STATE_UNKNOWN;
  gDxeCtx.Status.SvidVccinState    = T5810_STATE_UNKNOWN;
  gDxeCtx.Status.TbuV3State        = T5810_STATE_UNKNOWN;
  gDxeCtx.Status.ReBarState        = T5810_STATE_UNKNOWN;

  // 1. Hardware capability detection (read-only, #GP-guarded).
  T5810HwInitAndDetect (&gDxeCtx.Caps, &gDxeCtx.Status.MicrocodeRev);
  gDxeCtx.Status.CpuSignature = gDxeCtx.Caps.CpuSignature;
  gDxeCtx.Status.CpuArchetype = T5810ClassifyCpu (&gDxeCtx.Caps);

  // 2. Read-only load of IntelSetup/Setup (for Setup +0x2A Above 4G check) & CRC32-verified T5810ModConfig.
  Status = T5810StoreLoad (&gDxeCtx.StoreSession);
  gDxeCtx.SetupStoreLoaded = (BOOLEAN)(!EFI_ERROR (Status));

  RecoveredDefault = FALSE;
  Status = T5810ModConfigLoad (&gDxeCtx.ModConfig, &RecoveredDefault);
#if !T5810_WITH_TBU
  if (EFI_ERROR (Status)) {
    PublishNvme (NvmeBadConfig);
    T5810ReleaseGpHandler ();
    T5810PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
  // Ignore any legacy request, even from a valid pre-existing profile.
  gDxeCtx.ModConfig.ActiveSettings.TbuV3Enabled = 0;
#endif
 #if T5810_ALLOW_REAL_HW_APPLY
  gDxeCtx.Caps.LiveHardwareValidated = (BOOLEAN)(gDxeCtx.SetupStoreLoaded &&
    NativeSnapshotValid (&gDxeCtx.Caps, &gDxeCtx.StoreSession));
 #endif

  // 3. Hard compile-time + runtime hardware safety gate.
  GateReason                      = NULL;
  gDxeCtx.Status.CanApplyHardware = T5810DxeCanApplyHardware (&gDxeCtx.Caps, &GateReason);
  CopyStatusStr (gDxeCtx.Status.GateReason, sizeof (gDxeCtx.Status.GateReason), GateReason);

  if (!gDxeCtx.Status.CanApplyHardware) {
    PublishNvme (NvmeNoPlatform);
    // Production real build with T5810_ALLOW_REAL_HW_APPLY == 0:
    // perform ZERO hardware writes and ZERO NVRAM writes, publish RAM status, exit cleanly.
    gDxeCtx.Status.ApplyCustomActions = FALSE;
    T5810ReleaseGpHandler ();
    T5810PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }

#if T5810_WITH_TBU
  if (EFI_ERROR (Status)) {
    PublishNvme (NvmeBadConfig);
    // Bad configuration must never suppress stock recovery.
    TbuPrepare (&gDxeCtx, FALSE);
    T5810ReleaseGpHandler ();
    T5810PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
#endif
  // 4. 2-Failure Safe Mode Watchdog (MUST run BEFORE any OC, FIVR, ReBAR, or F2 hook).
  ApplyCustomActions = FALSE;
  Status             = T5810WatchdogBeginBoot (&gDxeCtx.ModConfig, &gDxeCtx.Caps, &ApplyCustomActions);
  PublishNvme (NvmeBootDecision (Status, ApplyCustomActions, RecoveredDefault));
  if (!EFI_ERROR (Status)) {
    gDxeCtx.Status.NvramWriteCount++;
  }
  if (EFI_ERROR (Status)) {
#if T5810_WITH_TBU
    TbuPrepare (&gDxeCtx, FALSE);
#endif
    // BeginBoot can set ApplyCustomActions before persisting the increment.
    T5810ReleaseGpHandler ();
    T5810PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
  gDxeCtx.Status.ApplyCustomActions = ApplyCustomActions;

  if (!ApplyCustomActions || gDxeCtx.ModConfig.Watchdog.SafeModeActive != 0U) {
#if T5810_WITH_TBU
    TbuPrepare (&gDxeCtx, FALSE);
#endif
    // Safe Mode triggered or already latched: skip ALL OC/FIVR/ReBAR/F2 hooks -> 100% stock boot!
    gDxeCtx.Status.SafeModeBypassed  = TRUE;
    gDxeCtx.Status.CoreRatioState    = T5810_STATE_LOCKED;
    gDxeCtx.Status.PowerLimitState   = T5810_STATE_LOCKED;
    gDxeCtx.Status.CurrentLimitState = T5810_STATE_LOCKED;
    gDxeCtx.Status.RingRatioState    = T5810_STATE_LOCKED;
    gDxeCtx.Status.FivrState         = T5810_STATE_LOCKED;
    gDxeCtx.Status.SvidVccinState    = T5810_STATE_LOCKED;
    gDxeCtx.Status.TbuV3State        = T5810_STATE_LOCKED;
    gDxeCtx.Status.ReBarState        = T5810_STATE_LOCKED;
    CopyStatusStr (gDxeCtx.Status.ReBarReason, sizeof (gDxeCtx.Status.ReBarReason), "Bypassed: SafeModeActive == 1");
    CopyStatusStr (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason), "Bypassed: SafeModeActive == 1 (stock AMITSE F2 preserved)");
    T5810ReleaseGpHandler ();
    T5810PublishStatus (&gDxeCtx);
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
#if T5810_WITH_TBU
    TbuPrepare (&gDxeCtx, FALSE);
#endif
    T5810ReleaseGpHandler ();
    T5810PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }

  // 6. Initialize S3 Boot Script replay recorder (gracefully no-ops if absent).
  T5810S3Init (&gDxeCtx);

#if T5810_WITH_TBU
  if (!TbuPrepare (&gDxeCtx, TRUE)) {
    gDxeCtx.Status.ApplyCustomActions = FALSE;
    gDxeCtx.Status.PowerLimitState = T5810_STATE_LOCKED;
    gDxeCtx.Status.RingRatioState = T5810_STATE_LOCKED;
    gDxeCtx.Status.FivrState = T5810_STATE_LOCKED;
    gDxeCtx.Status.ReBarState = T5810_STATE_LOCKED;
    T5810ReleaseGpHandler ();
    T5810PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }
#endif
  // 7. Apply pre-lock OC, Power (0x610), Ring (0x620), FIVR (0x150).
  //    (Never modifies PRE_DXE_MRC_RISK memory-training NVRAM overrides.)
  T5810OcEngineApply (&gDxeCtx);

  // 8. Pre-PciBus Resizable BAR (ExtCap 0x0015), gated by Setup +0x2A.
  if (gDxeCtx.Status.ProfileValid) {
    T5810ReBarApplyPrePciBus (&gDxeCtx);
  }

  // 9. Finalize IA32 < 4 GiB NVS MSR replay thunk into S3 Boot Script (if any MSRs queued).
  T5810S3FinalizeMsrThunk (&gDxeCtx);

  // 9b. Register EndOfDxe callback (runs after PpmInitialize & PciBus, before ExitPmAuth lock)
  //     to re-apply any clobbered OC MSRs and finalize deferred ReBAR S3 records.
  {
    STATIC CONST EFI_GUID  EndOfDxeGuid = {
      0x02CE967A, 0xDD7E, 0x4FFC, { 0x9E, 0xE7, 0x81, 0x0C, 0xF0, 0x47, 0x08, 0x80 }
    };
    EFI_EVENT  EndOfDxeEvent = NULL;
    if (!EFI_ERROR (gBS->CreateEventEx (
                           EVT_NOTIFY_SIGNAL,
                           TPL_CALLBACK,
                           OnEndOfDxe,
                           NULL,
                           &EndOfDxeGuid,
                           &EndOfDxeEvent
                           )) && EndOfDxeEvent != NULL)
    {
      gDxeCtx.Status.EndOfDxeRegistered = TRUE;
    }
  }

  T5810ReleaseGpHandler ();
  // 10. Install zero-patch AMI_POST_MANAGER_PROTOCOL F2 hook with stock Setup fallback.
  T5810HotkeyHookInit (&gDxeCtx);

  T5810PublishStatus (&gDxeCtx);
  return EFI_SUCCESS;
}
#endif
