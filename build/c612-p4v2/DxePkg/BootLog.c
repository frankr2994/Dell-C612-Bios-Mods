#include <PiDxe.h>
#include <Guid/EventGroup.h>
#include <Protocol/DriverBinding.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/PciIo.h>
#include <Protocol/ResetNotification.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <C612Diagnostics.h>
#include <C612DxeInternal.h>

STATIC C612_BOOT_LOG mLog = { C612_BOOT_LOG_MAGIC, C612_BOOT_LOG_VERSION, C612_BOARD };
STATIC C612_BOOT_LOG_PROTOCOL mProtocol = { &mLog };
STATIC VOID *mPciRegistration, *mAmiRegistration;
STATIC C612_DIAG_PCU mPcuSamples[2];
STATIC EFI_GUID mDellEcIo = {0xA48E3FDC,0xF716,0x4F88,{0xA2,0x36,0xCE,0xF8,0x40,0x33,0x58,0xAA}};
STATIC EFI_GUID mPwsEc = {0x94FBA9BC,0x16A5,0x45CA,{0xAF,0x89,0x7F,0x32,0xFD,0x30,0xB6,0x5E}};

VOID C612Log (CONST CHAR8 *Format, ...)
{
  CHAR8 Line[320];
  VA_LIST Args;
  UINTN Prefix, Length;
  EFI_TPL Tpl;

  Prefix = AsciiSPrint (Line, sizeof (Line), "[%016lx] ", AsmReadTsc ());
  VA_START (Args, Format);
  Length = Prefix + AsciiVSPrint (Line + Prefix, sizeof (Line) - Prefix, Format, Args);
  VA_END (Args);
  Tpl = gBS->RaiseTPL (TPL_NOTIFY);
  if (Length < sizeof (mLog.Text) - mLog.Length) {
    CopyMem (mLog.Text + mLog.Length, Line, Length + 1);
    mLog.Length = (UINT16)(mLog.Length + Length);
  } else {
    mLog.Truncated = TRUE;
  }
  gBS->RestoreTPL (Tpl);
}

VOID C612LogCheckpoint (UINT8 Milestone)
{
  EFI_TPL Tpl = gBS->RaiseTPL (TPL_NOTIFY);
  mLog.Milestones |= Milestone;
  mLog.Attempts = gDxeCtx.ModConfig.Watchdog.BootAttemptCount;
  mLog.SafeMode = gDxeCtx.ModConfig.Watchdog.SafeModeActive;
  gBS->RestoreTPL (Tpl);
  if (C612CanWriteNvram (&gDxeCtx.Caps, NULL)) {
    // Boot-service variable access runs at <= TPL_CALLBACK. Keep the snapshot
    // stable against our other callback writers for the duration of the copy.
    Tpl = gBS->RaiseTPL (TPL_CALLBACK);
    (VOID)gRT->SetVariable (C612_BOOT_LOG_VAR_NAME, &gC612BootLogGuid, C612_LOG_ATTRIBUTES,
                            sizeof (mLog), &mLog);
    gBS->RestoreTPL (Tpl);
  }
}

STATIC BOOLEAN Present (EFI_GUID *Guid)
{
  VOID *Protocol;
  return !EFI_ERROR (gBS->LocateProtocol (Guid, NULL, &Protocol));
}

STATIC BOOLEAN PciBusBinding (VOID)
{
  STATIC EFI_GUID File = {0x3C1DE39F,0xD207,0x408A,{0xAA,0xCC,0x73,0x1C,0xFB,0x7F,0x1D,0xD7}};
  EFI_HANDLE *Handles;
  EFI_LOADED_IMAGE_PROTOCOL *Image;
  EFI_DRIVER_BINDING_PROTOCOL *Binding;
  EFI_DEVICE_PATH_PROTOCOL *Path;
  UINTN Count, Index;
  BOOLEAN Found = FALSE;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiDriverBindingProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }
  for (Index = 0; Index < Count && !Found; ++Index) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiDriverBindingProtocolGuid, (VOID **)&Binding)) ||
        EFI_ERROR (gBS->HandleProtocol (Binding->ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Image))) continue;
    Path = Image->FilePath;
    if (Path == NULL || !IsDevicePathValid (Path, 0)) continue;
    for (; !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
      if (DevicePathType (Path) == MEDIA_DEVICE_PATH &&
          DevicePathSubType (Path) == MEDIA_PIWG_FW_FILE_DP &&
          DevicePathNodeLength (Path) == sizeof (MEDIA_FW_VOL_FILEPATH_DEVICE_PATH) &&
          CompareMem ((UINT8 *)Path + sizeof (*Path), &File, sizeof (File)) == 0) {
        Found = TRUE;
        break;
      }
    }
  }
  FreePool (Handles);
  return Found;
}

STATIC VOID ProtocolSnapshot (VOID)
{
  C612Log ("Protocols PciBusBinding=%u PciIo=%u EndOfDxeObserved=%u MP=%u S3SaveState=%u "
           "DellEcIo=%u DellPwsEc=%u AmiPostManager=%u ResetNotification=%u\r\n",
           PciBusBinding (), Present (&gEfiPciIoProtocolGuid), (mLog.Milestones & C612_LOG_END_DXE) != 0,
           Present (&gEfiMpServiceProtocolGuid), Present (&gEfiS3SaveStateProtocolGuid),
           Present (&mDellEcIo), Present (&mPwsEc), Present (&gC612AmiPostManagerProtocolGuid),
           Present (&gEfiResetNotificationProtocolGuid));
}

STATIC VOID EFIAPI EndDxe (EFI_EVENT Event, VOID *Context)
{
  (VOID)Context;
  gBS->CloseEvent (Event);
  C612Log ("EndOfDxe event signaled\r\n");
  C612LogCheckpoint (C612_LOG_END_DXE);
  ProtocolSnapshot ();
  C612DiagnosticPci (C612Log, gDxeCtx.Caps.IsNativeDellC612A34 && !gDxeCtx.Caps.IsVirtualized,
                     gDxeCtx.Caps.CpuSignature, mPcuSamples, FALSE);
  C612LogCheckpoint (0);
}

STATIC VOID EFIAPI LogReadyToBoot (EFI_EVENT Event, VOID *Context)
{
  (VOID)Context;
  gBS->CloseEvent (Event);
  C612Log ("ReadyToBoot event signaled\r\n");
  C612DiagnosticNvmeOwners (C612Log);
  C612LogCheckpoint (0);
}

STATIC VOID EFIAPI OnProtocol (EFI_EVENT Event, VOID *Context)
{
  EFI_GUID *Guid = Context;
  if (!Present (Guid)) return;
  gBS->CloseEvent (Event);
  if (Guid == &gC612AmiPostManagerProtocolGuid) {
    C612Log ("AMI_POST_MANAGER_PROTOCOL available (installation observation)\r\n");
    C612LogCheckpoint (C612_LOG_AMI);
  } else {
    C612Log ("PciBus enumeration evidence: first observed PCI I/O interface\r\n");
    C612LogCheckpoint (0);
  }
}

STATIC VOID WatchProtocol (EFI_GUID *Guid, VOID **Registration)
{
  EFI_EVENT Event;
  if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnProtocol, Guid, &Event))) {
    if (EFI_ERROR (gBS->RegisterProtocolNotify (Guid, Event, Registration))) gBS->CloseEvent (Event);
    else gBS->SignalEvent (Event);
  }
}

VOID C612LogInit (VOID)
{
  EFI_HANDLE Handle = NULL;
  EFI_EVENT Event;
  C612Log ("ModInitMain entry board=%a native-write=%u hw-apply=%u F2=%u\r\n", C612_BOARD_NAME,
           C612_ALLOW_REAL_NVRAM_WRITE, C612_ALLOW_REAL_HW_APPLY, C612_ALLOW_REAL_F2_HOOK);
  ProtocolSnapshot ();
  mLog.Milestones = C612_LOG_ENTRY;
  (VOID)gBS->InstallProtocolInterface (&Handle, &gC612BootLogProtocolGuid, EFI_NATIVE_INTERFACE, &mProtocol);
  (VOID)gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, EndDxe, NULL, &gEfiEndOfDxeEventGroupGuid, &Event);
  (VOID)gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, LogReadyToBoot, NULL, &gEfiEventReadyToBootGuid, &Event);
  WatchProtocol (&gEfiPciIoProtocolGuid, &mPciRegistration);
  WatchProtocol (&gC612AmiPostManagerProtocolGuid, &mAmiRegistration);
}

VOID C612LogCpu (CONST CHAR8 *Phase, BOOLEAN IncludePci)
{
  C612Log ("CPU phase=%a policy_BSP_microcode=%08x\r\n", Phase, gDxeCtx.Status.MicrocodeRev);
  mLog.Sockets = (UINT8)C612DiagnosticCpu (C612Log, &gDxeCtx.Caps, FALSE, mPcuSamples);
  if (IncludePci) {
    C612DiagnosticPci (C612Log, gDxeCtx.Caps.IsNativeDellC612A34 && !gDxeCtx.Caps.IsVirtualized,
                       gDxeCtx.Caps.CpuSignature, mPcuSamples, FALSE);
  }
  C612LogCheckpoint (0);
}

VOID C612LogOutcome (VOID)
{
  CONST C612_DXE_STATUS *S = &gDxeCtx.Status;
  C612Log ("OC profile=%u power=%u ring=%u FIVR=%u rollback=%u reason=%a\r\n",
           S->ProfileValid, S->PowerLimitState, S->RingRatioState, S->FivrState,
           S->PackageRollbackVerified, S->ProfileRejectReason);
  for (UINTN Slot = 0; Slot < ARRAY_SIZE (gDxeCtx.Packages); ++Slot) {
    CONST C612_OC_PACKAGE *P = &gDxeCtx.Packages[Slot];
    if (!P->Present) continue;
    C612Log ("OC package=%u RAPL=%08lx power_before=%016lx power_after=%016lx changed=%u ring_changed=%u\r\n",
             P->Id, P->RaplAddress, P->PowerBefore, P->PowerAfter, P->PowerChanged, P->RingChanged);
  }
  C612Log ("TBU build=%u board-capable=%u state=%u reason=%a\r\n",
           C612_WITH_TBU, C612_BOARD_WITH_TBU, S->TbuV3State, S->TbuReason);
  C612Log ("ReBAR Above4G=%u found=%u resized=%u state=%u reason=%a\r\n",
           S->Above4GEnabled, S->ReBarDevicesFound, S->ReBarDevicesResized, S->ReBarState, S->ReBarReason);
  for (UINTN Index = 0; Index < MIN (S->ReBarDevicesFound, ARRAY_SIZE (S->ReBarDevs)); ++Index) {
    CONST C612_REBAR_DEV_RESULT *Device = &S->ReBarDevs[Index];
    C612Log ("  ReBAR endpoint %02x:%02x.%u BAR=%u size=%u->%u verified=%u\r\n",
             Device->Bus, Device->Dev, Device->Fun, Device->BarIndex,
             Device->OldSizeCode, Device->NewSizeCode, Device->Verified);
  }
  C612Log ("S3 protocol=%u MEM_WRITE=%u PCI_CONFIG_WRITE=%u IA32=%u DISPATCH_2=%u IA32_2S_suppressed=%u\r\n",
           S->S3.ProtocolFound, S->S3.MemWriteEntries, S->S3.PciWriteEntries, S->S3.Ia32DispatchEntries,
           S->S3.Dispatch2Entries, S->S3.Ia32SuppressedMultiPackage);
  C612Log ("F2 installed=%u registered=%u reason=%a\r\n",
           S->HotkeyHookInstalled, S->HotkeyHookRegistered, S->HotkeyReason);
  C612LogCheckpoint (0);
}
