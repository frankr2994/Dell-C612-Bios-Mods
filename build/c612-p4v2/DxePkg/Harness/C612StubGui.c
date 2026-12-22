/** @file
  Minimal OVMF-only stub GUI EFI application loaded via LoadImage/StartImage
  by HotkeyHook.c to verify end-to-end F2 launch and clean return.
**/

#include <Uefi.h>
#include <C612BootLog.h>
#include <Library/UefiBootServicesTableLib.h>

// RAM marker protocol installed by C612StubGui when StartImage executes.
STATIC EFI_GUID  mStubGuiRanGuid = {
  0x5810C612, 0xA340, 0x4B2E, { 0x91, 0x58, 0x10, 0xD3, 0x11, 0xC6, 0x12, 0x12 }
};

STATIC UINT32  mStubGuiMarker = 0x54475549U; // 'TGUI'

EFI_STATUS
EFIAPI
C612StubGuiEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_HANDLE  Handle;
  VOID        *Existing;

  (VOID)ImageHandle;
  (VOID)SystemTable;

  C612_BOOT_TARGET Target;
  if (EFI_ERROR (C612ReadNextBoot (&Target)) || Target != C612BootNormal) mStubGuiMarker = 0xBADU;
  Existing = NULL;
  if (EFI_ERROR (gBS->LocateProtocol (&mStubGuiRanGuid, NULL, &Existing))) {
    Handle = NULL;
    gBS->InstallProtocolInterface (
           &Handle,
           &mStubGuiRanGuid,
           EFI_NATIVE_INTERFACE,
           (VOID *)(UINTN)mStubGuiMarker
           );
  }

  // A second launch is the Stage 5B StartImage failure fixture.
  return Existing != NULL ? EFI_ABORTED : EFI_SUCCESS;
}
