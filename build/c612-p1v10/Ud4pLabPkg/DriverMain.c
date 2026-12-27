#include "Ud4pLab.h"

#include <Guid/EventGroup.h>
#include <Protocol/SimpleTextInEx.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

UD4P_LAB_CTX  gUd4pCtx;
EFI_GUID      gUd4pLabVarGuid   = UD4P_LAB_VAR_GUID;
EFI_GUID      gUd4pUcodeFfsGuid = UD4P_UCODE_406F1_FFS_GUID;
EFI_GUID      gUd4pPeiHobGuid   = V4_PEI_PROBE_HOB_GUID;

STATIC VOID   *mKeyNotifyHandle = NULL;
STATIC BOOLEAN mWatchdogArmed   = FALSE;

STATIC
EFI_STATUS
EFIAPI
OnF9Hotkey (
  IN EFI_KEY_DATA  *KeyData
  )
{
  (VOID)KeyData;
  gUd4pCtx.HotkeyPressed = TRUE;
  return EFI_SUCCESS;
}

STATIC
VOID
DecodePeiHob (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  EFI_HOB_GUID_TYPE       *GuidHob;
  CONST V4_PEI_PROBE_HOB  *Raw;
  UINT32                  Calc;

  GuidHob = GetFirstGuidHob (&gUd4pPeiHobGuid);
  if (GuidHob == NULL) {
    return;
  }
  Ctx->PeiHobFound = TRUE;
  if (GET_GUID_HOB_DATA_SIZE (GuidHob) < sizeof (V4_PEI_PROBE_HOB)) {
    return;
  }
  Raw = (CONST V4_PEI_PROBE_HOB *)GET_GUID_HOB_DATA (GuidHob);
  CopyMem (&Ctx->PeiHob, Raw, sizeof (V4_PEI_PROBE_HOB));
  Calc = V4PeiHobComputeChecksum (&Ctx->PeiHob);
  if (Ctx->PeiHob.Magic == V4_PEI_HOB_MAGIC &&
      Ctx->PeiHob.Version == V4_PEI_HOB_VERSION &&
      Ctx->PeiHob.StructSize == sizeof (V4_PEI_PROBE_HOB) &&
      Ctx->PeiHob.Checksum == Calc) {
    Ctx->PeiHobValid = TRUE;
  }
}

STATIC
BOOLEAN
HasActiveExperiments (
  IN CONST UD4P_LAB_CONFIG  *Cfg
  )
{
  return (BOOLEAN)(
    Cfg->MicrocodeMode == 0U ||
    Cfg->Rev0SelectorTest != 0U ||
    Cfg->Rev0UncoreTarget != 0U ||
    Cfg->E2AutoCstate != UD4P_E2_AUTO_KEEP ||
    Cfg->E2PkgLimit != UD4P_E2_PKG_KEEP
  );
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_INPUT_KEY  Key;
  UINTN          WaitTicks, T;
  BOOLEAN        EnterMenu;

  (VOID)Event;
  (VOID)Context;

  if (gUd4pCtx.ReadyToBootHandled) {
    return;
  }
  gUd4pCtx.ReadyToBootHandled = TRUE;

  /* Disarm 2-failure watchdog on healthy ReadyToBoot */
  if (mWatchdogArmed && gUd4pCtx.Config.BootAttemptCount != 0U) {
    gUd4pCtx.Config.BootAttemptCount = 0U;
    Ud4pConfigSave (&gUd4pCtx.Config);
    mWatchdogArmed = FALSE;
  }

  /* Refresh live PCIe slot & NVMe detections + Strap/ICC/CMOS telemetry once BDS ConnectAll has run */
  Ud4pBifurcRefreshStrings ();
  Ud4pStrapRefresh (&gUd4pCtx);

  if (gUd4pCtx.Config.AutoExportUsb != 0U) {
    Ud4pExportUsbReport (&gUd4pCtx);
  }

  EnterMenu = gUd4pCtx.HotkeyPressed;

  if (!EnterMenu && gUd4pCtx.Config.BannerSeconds > 0U &&
      gST != NULL && gST->ConOut != NULL && gST->ConIn != NULL) {
    CONST V4_PEI_MSR_ENTRY *P61E = gUd4pCtx.PeiHobValid
      ? Ud4pFindPeiMsr (&gUd4pCtx.PeiHob.Snapshots[0], 0x61E) : NULL;

    gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTCYAN, EFI_BLACK));
    Print (L"\r\n[UD4P F23f FullLab] %a | PEI 0x61E=%a | Press F9 for Lab Menu (%us)...\r\n",
           gUd4pCtx.Ucode.StatusText,
           (P61E != NULL) ? (P61E->Valid ? "VALID" : "#GP") : "N/A",
           gUd4pCtx.Config.BannerSeconds);
    if (gUd4pCtx.Strap.CmosStatus != 0U) {
      Print (L"[UD4P Strap Result] st=%02X(%a) St0=%u.%u St1=%u.%u Live=%u.%u MHz postHFS=%08X shdw=%02X\r\n",
             gUd4pCtx.Strap.CmosStatus, Ud4pStrapStatusName (gUd4pCtx.Strap.CmosStatus),
             gUd4pCtx.Strap.CmosStage0BclkX10 / 10U, gUd4pCtx.Strap.CmosStage0BclkX10 % 10U,
             gUd4pCtx.Strap.CmosStage1BclkX10 / 10U, gUd4pCtx.Strap.CmosStage1BclkX10 % 10U,
             gUd4pCtx.Strap.LiveBclkX10 / 10U, gUd4pCtx.Strap.LiveBclkX10 % 10U,
             gUd4pCtx.Strap.CmosPostHfs, gUd4pCtx.Strap.CmosShdw1);
    }
    gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));

    WaitTicks = (UINTN)gUd4pCtx.Config.BannerSeconds * 20U; /* 50 ms ticks */
    for (T = 0; T < WaitTicks; T++) {
      if (gUd4pCtx.HotkeyPressed) {
        EnterMenu = TRUE;
        break;
      }
      if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
        if (Key.ScanCode == SCAN_F9) {
          EnterMenu = TRUE;
          break;
        }
        /* Any other key skips remaining banner wait */
        break;
      }
      gBS->Stall (50000);
    }
  }

  if (EnterMenu) {
    Ud4pRunInteractiveMenu (&gUd4pCtx);
  } else {
    /* Even without entering menu, enforce rev-0 safety gate before OS boot */
    while (!Ud4pPromptRev0SafetyGate (&gUd4pCtx)) {
      Ud4pRunInteractiveMenu (&gUd4pCtx);
    }
  }
}

EFI_STATUS
EFIAPI
Ud4pModDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *ConInEx = NULL;
  EFI_KEY_DATA                       F9Key;
  EFI_EVENT                          ReadyEvent = NULL;
  UINT32                             Sig;

  (VOID)ImageHandle;
  (VOID)SystemTable;

  ZeroMem (&gUd4pCtx, sizeof (gUd4pCtx));
  gUd4pCtx.GuardSelfTestOk = Ud4pHwInitGuardSelfTest ();
  if (!gUd4pCtx.GuardSelfTestOk) {
    AsciiSPrint (gUd4pCtx.Ucode.StatusText, sizeof (gUd4pCtx.Ucode.StatusText), "Guard #GP self-test failed");
    return EFI_SUCCESS;
  }

  Ud4pConfigLoad (&gUd4pCtx.Config, &gUd4pCtx.ConfigFromNvram);
  DecodePeiHob (&gUd4pCtx);
  Ud4pStrapRefresh (&gUd4pCtx);

  /* Identify host CPU */
#if UD4P_FIXTURE
  Sig = UD4P_UCODE_CPUID;
#else
  Sig = 0;
  AsmCpuid (1, &Sig, NULL, NULL, NULL);
#endif
  gUd4pCtx.Is406F1    = (BOOLEAN)(Sig == UD4P_UCODE_CPUID);
  gUd4pCtx.IsGrantley = (BOOLEAN)((Sig & 0x0FFF0FF0U) == 0x000406F0U || (Sig & 0x0FFF0FF0U) == 0x000306F0U);

  /* Stage A: Always capture clean read-only DXE Rev-0 snapshot first */
  Ud4pHwCaptureSnapshot (&gUd4pCtx.SnapRev0, gUd4pCtx.IsGrantley);

  /* 2-Failure Safe Mode Watchdog */
  if (gUd4pCtx.Config.BootAttemptCount >= 2U || gUd4pCtx.Config.SafeModeLatched != 0U) {
    gUd4pCtx.SafeModeActive = TRUE;
    gUd4pCtx.Config.SafeModeLatched = 1U;
    AsciiSPrint (gUd4pCtx.LastMessage, sizeof (gUd4pCtx.LastMessage),
                 "Watchdog SafeMode active: experiments skipped, uCode forced ON");
  } else if (gUd4pCtx.IsGrantley && HasActiveExperiments (&gUd4pCtx.Config)) {
    gUd4pCtx.Config.BootAttemptCount++;
    Ud4pConfigSave (&gUd4pCtx.Config);
    mWatchdogArmed = TRUE;

    /* Run explicitly enabled Rev-0 experiments BEFORE microcode late-load */
    if (gUd4pCtx.Config.Rev0SelectorTest != 0U) {
      Ud4pHwRunSelectorTest (&gUd4pCtx.SelTest);
    }
    if (gUd4pCtx.Config.Rev0UncoreTarget != 0U) {
      Ud4pHwRunUncoreTest (gUd4pCtx.Config.Rev0UncoreTarget, FALSE, &gUd4pCtx.UncoreTest);
    }
    if (gUd4pCtx.Config.E2AutoCstate != UD4P_E2_AUTO_KEEP ||
        gUd4pCtx.Config.E2PkgLimit != UD4P_E2_PKG_KEEP) {
      Ud4pHwApplyE2Policy (gUd4pCtx.Config.E2AutoCstate, gUd4pCtx.Config.E2PkgLimit, &gUd4pCtx.E2Test);
    }
  }

  /* Stage B: Microcode Late-Load Engine (ON by default or forced by SafeMode) */
  if (gUd4pCtx.Config.MicrocodeMode != 0U || gUd4pCtx.SafeModeActive) {
    Ud4pHwLoadMicrocodeAllThreads (&gUd4pCtx);
    Ud4pHwCaptureSnapshot (&gUd4pCtx.SnapPostUcode, gUd4pCtx.IsGrantley);
  } else {
    gUd4pCtx.Ucode.FinalBspRev = gUd4pCtx.SnapRev0.UcodeRev;
    AsciiSPrint (gUd4pCtx.Ucode.StatusText, sizeof (gUd4pCtx.Ucode.StatusText),
                 "OFF (Holding Rev 0x%08X - UEFI Diag)", gUd4pCtx.SnapRev0.UcodeRev);
  }

  /* Publish native BIOS Setup -> Peripherals -> PCIe Slot Bifurcation & Status HII FormSet */
  Ud4pBifurcInitHii ();

  /* Register F9 hotkey via SimpleTextInputEx (if available early) + ReadyToBoot banner */
  if (gST != NULL && gST->ConsoleInHandle != NULL &&
      !EFI_ERROR (gBS->HandleProtocol (gST->ConsoleInHandle, &gEfiSimpleTextInputExProtocolGuid, (VOID **)&ConInEx))) {
    ZeroMem (&F9Key, sizeof (F9Key));
    F9Key.Key.ScanCode = SCAN_F9;
    ConInEx->RegisterKeyNotify (ConInEx, &F9Key, OnF9Hotkey, &mKeyNotifyHandle);
  }

  gBS->CreateEventEx (
         EVT_NOTIFY_SIGNAL,
         TPL_CALLBACK,
         OnReadyToBoot,
         NULL,
         &gEfiEventReadyToBootGuid,
         &ReadyEvent
         );

  return EFI_SUCCESS;
}
