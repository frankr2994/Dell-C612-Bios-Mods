/** @file
  Zero-patch F2 Setup launcher & Stock Setup fallback key hook for
  T5810ModInitDxe.

  Implements the Phase 1 verified hook chain (build/p1v2/phase1-static-addendum.md):
    - Registers protocol notify on AMI_POST_MANAGER_PROTOCOL (8A91B1E1-...)
    - Wraps vtable[0] (MainSetupLoop) and SimpleTextInputEx->ReadKeyStrokeEx
    - Plain F2 (SCAN_F2 = 0x0C, no Shift/Ctrl/Alt) -> locates T5810Gui.efi by
      dedicated FFS File GUID via FV2::ReadSection -> LoadImage -> StartImage
    - Fallback key (configured Shift+F2 / F10 / F8, plus universal F1) ->
      strips modifiers and injects plain SCAN_F2 (0x0C) directly to AMITSE
    - Fail-safe guarantee: SafeModeActive == 1 OR any FV/LoadImage/StartImage
      error automatically falls through to stock AMITSE Setup.
**/

#include <Uefi.h>
#include <Pi/PiFirmwareVolume.h>
#include <Pi/PiFirmwareFile.h>
#include <Protocol/FirmwareVolume2.h>
#include <Protocol/SimpleTextInEx.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <T5810DxeInternal.h>

#define SHIFT_MOD_MASK  (EFI_LEFT_SHIFT_PRESSED | EFI_RIGHT_SHIFT_PRESSED)
#define CTRL_MOD_MASK   (EFI_LEFT_CONTROL_PRESSED | EFI_RIGHT_CONTROL_PRESSED)
#define ALT_MOD_MASK    (EFI_LEFT_ALT_PRESSED | EFI_RIGHT_ALT_PRESSED)
#define ANY_MOD_MASK    (SHIFT_MOD_MASK | CTRL_MOD_MASK | ALT_MOD_MASK)

STATIC VOID                             *mAmiPostNotifyReg     = NULL;
STATIC VOID                             *mConInExNotifyReg     = NULL;
STATIC T5810_AMI_POST_MANAGER_PROTOCOL  *mHookedPostMgr        = NULL;
STATIC T5810_AMI_POST_MAIN_LOOP         mOrigMainSetupLoop     = NULL;
STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *mHookedConInEx       = NULL;
STATIC EFI_INPUT_READ_KEY_EX            mOrigReadKeyStrokeEx   = NULL;

STATIC
VOID
CopyHotkeyMsg (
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

STATIC
BOOLEAN
IsConfiguredFallbackKey (
  IN CONST EFI_KEY_DATA  *KeyData,
  IN UINT8               FallbackSetting
  )
{
  UINT32   ShiftState;
  BOOLEAN  ShiftValid;
  BOOLEAN  HasShift;

  ShiftState = KeyData->KeyState.KeyShiftState;
  ShiftValid = (BOOLEAN)((ShiftState & EFI_SHIFT_STATE_VALID) != 0U);
  HasShift   = (BOOLEAN)(ShiftValid && ((ShiftState & SHIFT_MOD_MASK) != 0U));

  // Universal stock Setup fallback: F1 (0x0B)
  if (KeyData->Key.ScanCode == SCAN_F1 && KeyData->Key.UnicodeChar == 0) {
    return TRUE;
  }

  if (HasShift && KeyData->Key.ScanCode == SCAN_F2 && KeyData->Key.UnicodeChar == 0) {
    return TRUE;
  }

  switch (FallbackSetting) {
    case T5810_FALLBACK_KEY_F10:
      return (BOOLEAN)(KeyData->Key.ScanCode == SCAN_F10 && KeyData->Key.UnicodeChar == 0);
    case T5810_FALLBACK_KEY_F8:
      return (BOOLEAN)(KeyData->Key.ScanCode == SCAN_F8 && KeyData->Key.UnicodeChar == 0);
    case T5810_FALLBACK_KEY_SHIFT_F2:
    default:
      return (BOOLEAN)(KeyData->Key.ScanCode == SCAN_F2 && KeyData->Key.UnicodeChar == 0 && HasShift);
  }
}

STATIC
BOOLEAN
IsPlainF2Key (
  IN CONST EFI_KEY_DATA  *KeyData
  )
{
  UINT32  ShiftState;

  if (KeyData->Key.ScanCode != SCAN_F2 || KeyData->Key.UnicodeChar != 0) {
    return FALSE;
  }

  ShiftState = KeyData->KeyState.KeyShiftState;
  if ((ShiftState & EFI_SHIFT_STATE_VALID) != 0U && (ShiftState & ANY_MOD_MASK) != 0U) {
    return FALSE;
  }

  return TRUE;
}

STATIC
EFI_STATUS
LocateGuiPeImage (
  OUT VOID     **PeBuffer,
  OUT UINTN    *PeSize,
  OUT BOOLEAN  *NeedFreePool
  )
{
  EFI_STATUS                     Status;
  UINTN                          HandleCount;
  EFI_HANDLE                     *Handles;
  UINTN                          Idx;
  EFI_FIRMWARE_VOLUME2_PROTOCOL  *Fv2;
  UINT32                         AuthStatus;

  *PeBuffer     = NULL;
  *PeSize       = 0;
  *NeedFreePool = FALSE;

 #if T5810_OVMF_MOCK_BUILD != 0
  {
    T5810_MOCK_GUI_PROVIDER_PROTOCOL  *MockProv;

    MockProv = NULL;
    Status   = gBS->LocateProtocol (&gT5810MockGuiProviderGuid, NULL, (VOID **)&MockProv);
    if (!EFI_ERROR (Status) && MockProv != NULL) {
      MockProv->LookupCount++;
      if (MockProv->SimulateMissing || MockProv->PeBuffer == NULL || MockProv->PeSize == 0U) {
        return EFI_NOT_FOUND;
      }
      *PeBuffer     = MockProv->PeBuffer;
      *PeSize       = MockProv->PeSize;
      *NeedFreePool = FALSE;
      return EFI_SUCCESS;
    }
  }
 #endif

  // Real FV lookup: enumerate all EFI_FIRMWARE_VOLUME2_PROTOCOL handles (equivalent to GetSectionFromAnyFv).
  HandleCount = 0;
  Handles     = NULL;
  Status      = gBS->LocateHandleBuffer (
                       ByProtocol,
                       &gEfiFirmwareVolume2ProtocolGuid,
                       NULL,
                       &HandleCount,
                       &Handles
                       );
  if (EFI_ERROR (Status) || Handles == NULL) {
    return EFI_NOT_FOUND;
  }

  for (Idx = 0; Idx < HandleCount; Idx++) {
    VOID   *SectionBuf;
    UINTN  SectionSize;

    Fv2    = NULL;
    Status = gBS->HandleProtocol (Handles[Idx], &gEfiFirmwareVolume2ProtocolGuid, (VOID **)&Fv2);
    if (EFI_ERROR (Status) || Fv2 == NULL) {
      continue;
    }
    if (Fv2->ReadSection == NULL) {
      continue;
    }

    SectionBuf  = NULL;
    SectionSize = 0;
    AuthStatus  = 0;
    Status      = Fv2->ReadSection (
                         Fv2,
                         &gT5810GuiFfsFileGuid,
                         EFI_SECTION_PE32,
                         0,
                         &SectionBuf,
                         &SectionSize,
                         &AuthStatus
                         );
    if (!EFI_ERROR (Status) && SectionBuf != NULL && SectionSize > 0U) {
      *PeBuffer     = SectionBuf;
      *PeSize       = SectionSize;
      *NeedFreePool = TRUE;
      gBS->FreePool (Handles);
      return EFI_SUCCESS;
    }
  }

  gBS->FreePool (Handles);
  return EFI_NOT_FOUND;
}

STATIC EFI_STATUS EFIAPI T5810ReadKeyStrokeExHook (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, OUT EFI_KEY_DATA *KeyData
  );

STATIC
EFI_STATUS
LaunchEmbeddedGui (
  VOID
  )
{
  EFI_STATUS  Status;
  VOID        *PeBuffer;
  UINTN       PeSize;
  BOOLEAN     NeedFreePool;
  EFI_HANDLE  GuiImageHandle;

  PeBuffer       = NULL;
  PeSize         = 0;
  NeedFreePool   = FALSE;
  GuiImageHandle = NULL;

  Status = LocateGuiPeImage (&PeBuffer, &PeSize, &NeedFreePool);
  if (EFI_ERROR (Status) || PeBuffer == NULL || PeSize == 0U) {
    CopyHotkeyMsg (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason), "Fail-safe: T5810Gui.efi not found in FV -> stock AMITSE");
    return EFI_NOT_FOUND;
  }

  Status = gBS->LoadImage (
                  FALSE,
                  gDxeCtx.ImageHandle,
                  NULL,
                  PeBuffer,
                  PeSize,
                  &GuiImageHandle
                  );
  if (NeedFreePool) {
    gBS->FreePool (PeBuffer);
  }
  if (EFI_ERROR (Status) || GuiImageHandle == NULL) {
    CopyHotkeyMsg (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason), "Fail-safe: LoadImage failed -> stock AMITSE");
    return EFI_ERROR (Status) ? Status : EFI_LOAD_ERROR;
  }

 #if !T5810_GUI_ONLY
  T5810NotifyBootHealthy (&gDxeCtx);
 #endif

  // The child GUI reads this console too. Never intercept the child's F2.
  if (mHookedConInEx != NULL) {
    mHookedConInEx->ReadKeyStrokeEx = mOrigReadKeyStrokeEx;
  }
  Status = gBS->StartImage (GuiImageHandle, NULL, NULL);
  if (mHookedConInEx != NULL) {
    mHookedConInEx->ReadKeyStrokeEx = T5810ReadKeyStrokeExHook;
  }
  if (EFI_ERROR (Status)) {
    CopyHotkeyMsg (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason), "Fail-safe: StartImage error -> stock AMITSE");
    return Status;
  }

  gDxeCtx.Status.CustomGuiLaunchCount++;
  CopyHotkeyMsg (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason), "Plain F2 launched T5810Gui.efi cleanly");
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
T5810ReadKeyStrokeExHook (
  IN  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  OUT EFI_KEY_DATA                       *KeyData
  )
{
  EFI_STATUS  Status;

  if (mOrigReadKeyStrokeEx == NULL) {
    return EFI_NOT_READY;
  }

  Status = mOrigReadKeyStrokeEx (This, KeyData);
  if (EFI_ERROR (Status) || KeyData == NULL) {
    return Status;
  }

  // Fail-safe: if SafeModeActive is set, pass every key straight through to stock AMITSE.
  if (gDxeCtx.ModConfig.Watchdog.SafeModeActive != 0U) {
    return EFI_SUCCESS;
  }

  // 1. Stock Setup fallback key (Shift+F2 / F10 / F8 or universal F1):
  //    strip modifiers and inject plain SCAN_F2 (0x0C) so stock AMITSE Setup opens.
  if (IsConfiguredFallbackKey (KeyData, gDxeCtx.ModConfig.FallbackSetupKey)) {
    KeyData->Key.ScanCode           = SCAN_F2;
    KeyData->Key.UnicodeChar        = 0;
    KeyData->KeyState.KeyShiftState = EFI_SHIFT_STATE_VALID;
    gDxeCtx.Status.FallbackStockCount++;
    CopyHotkeyMsg (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason), "Fallback key routed directly to stock AMITSE Setup");
    T5810PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }

  // 2. Plain F2 (0x0C, no modifiers): launch T5810Gui.efi via FV -> LoadImage -> StartImage.
  if (IsPlainF2Key (KeyData)) {
    gDxeCtx.Status.F2InterceptCount++;
    if (!EFI_ERROR (LaunchEmbeddedGui ())) {
      T5810PublishStatus (&gDxeCtx);
      // Consume F2 so AMITSE does not also enter stock Setup after T5810Gui exits.
      return EFI_NOT_READY;
    }

    // Fail-safe guarantee: any GUI load/start error passes plain F2 through to stock AMITSE!
    gDxeCtx.Status.FailSafeFallbackCount++;
    T5810PublishStatus (&gDxeCtx);
    return EFI_SUCCESS;
  }

  return EFI_SUCCESS;
}

STATIC
BOOLEAN
TryHookConInEx (
  VOID
  )
{
  EFI_STATUS                         Status;
  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *ConInEx;

  if (mHookedConInEx != NULL) {
    return TRUE;
  }
  if (gST == NULL || gST->ConsoleInHandle == NULL || gBS == NULL) {
    return FALSE;
  }
  if (gDxeCtx.ModConfig.Watchdog.SafeModeActive != 0U ||
      (!T5810_GUI_ONLY && !gDxeCtx.Status.ApplyCustomActions))
  {
    return FALSE;
  }

  ConInEx = NULL;
  Status  = gBS->HandleProtocol (
                   gST->ConsoleInHandle,
                   &gEfiSimpleTextInputExProtocolGuid,
                   (VOID **)&ConInEx
                   );
  if (!EFI_ERROR (Status) && ConInEx != NULL && ConInEx->ReadKeyStrokeEx != NULL &&
      ConInEx->ReadKeyStrokeEx != T5810ReadKeyStrokeExHook)
  {
    mHookedConInEx           = ConInEx;
    mOrigReadKeyStrokeEx     = ConInEx->ReadKeyStrokeEx;
    ConInEx->ReadKeyStrokeEx = T5810ReadKeyStrokeExHook;
    return TRUE;
  }
  return FALSE;
}

VOID
T5810HotkeyUnhookConIn (
  VOID
  )
{
  if (mHookedConInEx != NULL && mOrigReadKeyStrokeEx != NULL) {
    mHookedConInEx->ReadKeyStrokeEx = mOrigReadKeyStrokeEx;
    mHookedConInEx                  = NULL;
    mOrigReadKeyStrokeEx            = NULL;
  }
}

STATIC
VOID
EFIAPI
OnConInExInstalled (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  (VOID)Event;
  (VOID)Context;
  if (mHookedPostMgr != NULL) {
    (VOID)TryHookConInEx ();
  }
}

STATIC
EFI_STATUS
EFIAPI
T5810AmiPostManagerEntryHook (
  VOID
  )
{
  EFI_STATUS  Status;

  if (mOrigMainSetupLoop == NULL) {
    return EFI_NOT_READY;
  }

  // Never intercept under Safe Mode.
  if (gDxeCtx.ModConfig.Watchdog.SafeModeActive != 0U || (!T5810_GUI_ONLY && !gDxeCtx.Status.ApplyCustomActions)) {
    T5810HotkeyUnhookConIn ();
    return mOrigMainSetupLoop ();
  }

  (VOID)TryHookConInEx ();
  Status = mOrigMainSetupLoop ();
  T5810HotkeyUnhookConIn ();
  return Status;
}

STATIC
VOID
TryHookAmiPostManager (
  VOID
  )
{
  EFI_STATUS                       Status;
  T5810_AMI_POST_MANAGER_PROTOCOL  *PostMgr;

  if (mHookedPostMgr != NULL || gBS == NULL) {
    return;
  }

  PostMgr = NULL;
  Status  = gBS->LocateProtocol (&gT5810AmiPostManagerProtocolGuid, NULL, (VOID **)&PostMgr);
  if (EFI_ERROR (Status) || PostMgr == NULL || PostMgr->MainSetupLoop == NULL) {
    return;
  }

  if (PostMgr->MainSetupLoop == T5810AmiPostManagerEntryHook) {
    return;
  }

  mHookedPostMgr                      = PostMgr;
  mOrigMainSetupLoop                  = PostMgr->MainSetupLoop;
  PostMgr->MainSetupLoop              = T5810AmiPostManagerEntryHook;
  gDxeCtx.Status.HotkeyHookInstalled  = TRUE;

  // Hook ConsoleInHandle SimpleTextInputEx immediately (not only inside MainSetupLoop)
  // so A34 AMITSE early-POST timer polling before Bds step 53 also intercepts F2.
  if (!TryHookConInEx () && mConInExNotifyReg == NULL) {
    EFI_EVENT  ConEvt = NULL;
    if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnConInExInstalled, NULL, &ConEvt)) &&
        ConEvt != NULL)
    {
      gBS->RegisterProtocolNotify (&gEfiSimpleTextInputExProtocolGuid, ConEvt, &mConInExNotifyReg);
    }
  }

  CopyHotkeyMsg (gDxeCtx.Status.HotkeyReason, sizeof (gDxeCtx.Status.HotkeyReason), "AMI_POST_MANAGER_PROTOCOL + early ConInEx hooked");
  T5810PublishStatus (&gDxeCtx);
}

STATIC
VOID
EFIAPI
OnAmiPostManagerInstalled (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  (VOID)Event;
  (VOID)Context;
  TryHookAmiPostManager ();
}

VOID
T5810HotkeyHookInit (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Evt;

  if (Ctx->ModConfig.F2HookEnabled == 0U) {
    CopyHotkeyMsg (Ctx->Status.HotkeyReason, sizeof (Ctx->Status.HotkeyReason), "Disabled by T5810ModConfig.F2HookEnabled");
    return;
  }

  if (Ctx->ModConfig.Watchdog.SafeModeActive != 0U || (!T5810_GUI_ONLY && !Ctx->Status.ApplyCustomActions)) {
    CopyHotkeyMsg (Ctx->Status.HotkeyReason, sizeof (Ctx->Status.HotkeyReason), "Bypassed: SafeModeActive == 1");
    return;
  }

  // Check if AMI_POST_MANAGER_PROTOCOL is already installed (e.g. OVMF test harness),
  // otherwise register protocol notify for AMITSE installation later in DXE dispatch.
  TryHookAmiPostManager ();
  if (!Ctx->Status.HotkeyHookInstalled && gBS != NULL) {
    Evt    = NULL;
    Status = gBS->CreateEvent (
                    EVT_NOTIFY_SIGNAL,
                    TPL_CALLBACK,
                    OnAmiPostManagerInstalled,
                    NULL,
                    &Evt
                    );
    if (!EFI_ERROR (Status) && Evt != NULL) {
      Status = gBS->RegisterProtocolNotify (
                      &gT5810AmiPostManagerProtocolGuid,
                      Evt,
                      &mAmiPostNotifyReg
                      );
      if (!EFI_ERROR (Status)) {
        Ctx->Status.HotkeyHookRegistered = TRUE;
        CopyHotkeyMsg (Ctx->Status.HotkeyReason, sizeof (Ctx->Status.HotkeyReason), "ProtocolNotify registered on AMI_POST_MANAGER_PROTOCOL");
      }
    }
  } else if (Ctx->Status.HotkeyHookInstalled) {
    Ctx->Status.HotkeyHookRegistered = TRUE;
  }
}
