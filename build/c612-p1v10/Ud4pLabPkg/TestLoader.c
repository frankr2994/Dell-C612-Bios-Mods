#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Protocol/DevicePath.h>
#include <Protocol/HiiConfigAccess.h>
#include <Protocol/HiiDatabase.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/PciIo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>
#include "BifurcData.h"

STATIC EFI_GUID  mBifurcFormSetGuid = UD4P_BIFURC_FORMSET_GUID;
STATIC EFI_GUID  mIntelSetupGuid    = UD4P_INTEL_SETUP_GUID;

STATIC
VOID
EFIAPI
DummyNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  (VOID)Event;
  (VOID)Context;
}

STATIC
EFI_STATUS
VerifyBifurcHiiEndToEnd (
  VOID
  )
{
  EFI_HANDLE                       *Handles = NULL;
  UINTN                            Count = 0, I;
  EFI_DEVICE_PATH_PROTOCOL         *Dp = NULL;
  EFI_HII_CONFIG_ACCESS_PROTOCOL   *Access = NULL;
  EFI_HII_CONFIG_ACCESS_PROTOCOL   *TargetAccess = NULL;
  EFI_STRING                       Progress = NULL;
  EFI_STRING                       Results = NULL;
  EFI_STRING                       NewCfg = NULL;
  UINT8                            *IntelBuf = NULL;
  UINTN                            IntelSize;
  UINT32                           Attrs = 0;
  EFI_STATUS                       Status;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiHiiConfigAccessProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    Print (L"BIFURC_TEST LocateHandleBuffer err=%r\r\n", Status);
    return Status;
  }

  for (I = 0; I < Count; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiDevicePathProtocolGuid, (VOID **)&Dp))) {
      continue;
    }
    if (DevicePathType (Dp) == HARDWARE_DEVICE_PATH &&
        DevicePathSubType (Dp) == HW_VENDOR_DP &&
        CompareGuid (&((VENDOR_DEVICE_PATH *)Dp)->Guid, &mBifurcFormSetGuid)) {
      if (!EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiHiiConfigAccessProtocolGuid, (VOID **)&Access))) {
        TargetAccess = Access;
        break;
      }
    }
  }
  FreePool (Handles);

  if (TargetAccess == NULL) {
    Print (L"BIFURC_TEST ConfigAccess handle NOT FOUND\r\n");
    return EFI_NOT_FOUND;
  }

  /* 1. ExtractConfig(NULL) -> verify live readback from IntelSetup */
  Status = TargetAccess->ExtractConfig (TargetAccess, NULL, &Progress, &Results);
  if (EFI_ERROR (Status) || Results == NULL) {
    Print (L"BIFURC_TEST ExtractConfig err=%r\r\n", Status);
    return EFI_ERROR (Status) ? Status : EFI_DEVICE_ERROR;
  }
  Print (L"BIFURC_TEST ExtractConfig OK: %s\r\n", Results);

  /* Check if IntelSetup is currently seeded with FF/FF/FF (Boot 1) -> test RouteConfig write! */
  IntelBuf = AllocatePool (UD4P_INTEL_SETUP_SIZE);
  if (IntelBuf == NULL) {
    FreePool (Results);
    return EFI_OUT_OF_RESOURCES;
  }
  IntelSize = UD4P_INTEL_SETUP_SIZE;
  Status = gRT->GetVariable (L"IntelSetup", &mIntelSetupGuid, &Attrs, &IntelSize, IntelBuf);
  if (!EFI_ERROR (Status) && IntelSize == UD4P_INTEL_SETUP_SIZE &&
      IntelBuf[UD4P_OFF_IOU2_PCIE3] == 0xFFU) {
    /* Replace "&VALUE=00ffffff" tail with Iou1=04 (x16), Iou0=03 (x8x8), Iou2=00 (x4x4), Res=00 -> LE hex 00000304 */
    CHAR16 *ValPos = StrStr (Results, L"&VALUE=");
    if (ValPos != NULL) {
      UINTN PrefixChars = (UINTN)(ValPos - Results);
      UINTN BufBytes = (PrefixChars + 32U) * sizeof (CHAR16);
      NewCfg = AllocateZeroPool (BufBytes);
      if (NewCfg != NULL) {
        CopyMem (NewCfg, Results, PrefixChars * sizeof (CHAR16));
        StrCatS (NewCfg, BufBytes / sizeof (CHAR16), L"&VALUE=00000304");
        Progress = NULL;
        Status = TargetAccess->RouteConfig (TargetAccess, NewCfg, &Progress);
        Print (L"BIFURC_TEST RouteConfig status=%r\r\n", Status);
        FreePool (NewCfg);
        if (EFI_ERROR (Status)) {
          FreePool (IntelBuf);
          FreePool (Results);
          return Status;
        }
        /* Re-read full 0x17CD-byte IntelSetup and verify exact 3-byte mutation & 0 collateral changes */
        IntelSize = UD4P_INTEL_SETUP_SIZE;
        Status = gRT->GetVariable (L"IntelSetup", &mIntelSetupGuid, &Attrs, &IntelSize, IntelBuf);
        if (EFI_ERROR (Status) || IntelSize != UD4P_INTEL_SETUP_SIZE ||
            IntelBuf[UD4P_OFF_IOU1_PCIE14] != 0x04U ||
            IntelBuf[UD4P_OFF_IOU0_PCIE2]  != 0x03U ||
            IntelBuf[UD4P_OFF_IOU2_PCIE3]  != 0x00U) {
          Print (L"BIFURC_TEST IntelSetup verify FAILED (%02x %02x %02x)\r\n",
                 IntelBuf[UD4P_OFF_IOU1_PCIE14], IntelBuf[UD4P_OFF_IOU0_PCIE2], IntelBuf[UD4P_OFF_IOU2_PCIE3]);
          FreePool (IntelBuf);
          FreePool (Results);
          return EFI_DEVICE_ERROR;
        }
        for (I = 0; I < UD4P_INTEL_SETUP_SIZE; I++) {
          if (I == UD4P_OFF_IOU1_PCIE14 || I == UD4P_OFF_IOU0_PCIE2 || I == UD4P_OFF_IOU2_PCIE3) {
            continue;
          }
          if (IntelBuf[I] != 0xA5U) {
            Print (L"BIFURC_TEST Collateral byte corruption at 0x%x!\r\n", (UINT32)I);
            FreePool (IntelBuf);
            FreePool (Results);
            return EFI_COMPROMISED_DATA;
          }
        }
        Print (L"BIFURC_TEST IntelSetup 0x17CD round-trip PASSED (IOU1=04 IOU0=03 IOU2=00, 6090 other bytes intact)\r\n");
      }
    }
  } else if (!EFI_ERROR (Status) && IntelSize == UD4P_INTEL_SETUP_SIZE) {
    Print (L"BIFURC_TEST IntelSetup persisted OK (IOU1=%02x IOU0=%02x IOU2=%02x)\r\n",
           IntelBuf[UD4P_OFF_IOU1_PCIE14], IntelBuf[UD4P_OFF_IOU0_PCIE2], IntelBuf[UD4P_OFF_IOU2_PCIE3]);
  }

  FreePool (IntelBuf);
  FreePool (Results);
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_LOADED_IMAGE_PROTOCOL  *Loaded = NULL;
  EFI_DEVICE_PATH_PROTOCOL   *DrvPath = NULL;
  EFI_HANDLE                 DrvHandle = NULL;
  EFI_EVENT                  RtbEvent = NULL;
  UINT8                      *Seed = NULL;
  UINTN                      SeedSize = UD4P_INTEL_SETUP_SIZE;
  EFI_STATUS                 Status;

  (VOID)SystemTable;
  Print (L"UD4P_LOADER start\r\n");

  /* Seed a realistic 0x17CD-byte IntelSetup NVRAM variable with 0xA5 sentinel if not yet seeded by TestLoader */
  Seed = AllocatePool (UD4P_INTEL_SETUP_SIZE);
  if (Seed != NULL) {
    EFI_STATUS GrtSt = gRT->GetVariable (L"IntelSetup", &mIntelSetupGuid, NULL, &SeedSize, Seed);
    if (EFI_ERROR (GrtSt) || SeedSize != UD4P_INTEL_SETUP_SIZE || Seed[0x10] != 0xA5U) {
      SetMem (Seed, UD4P_INTEL_SETUP_SIZE, 0xA5);
      Seed[UD4P_OFF_IOU1_PCIE14] = 0xFF;
      Seed[UD4P_OFF_IOU0_PCIE2]  = 0xFF;
      Seed[UD4P_OFF_IOU2_PCIE3]  = 0xFF;
      gRT->SetVariable (
             L"IntelSetup",
             &mIntelSetupGuid,
             EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
             UD4P_INTEL_SETUP_SIZE,
             Seed
             );
    }
    FreePool (Seed);
  }

  /* Connect all PCI devices (mirrors AMI BDS ConnectAll before entering BIOS Setup so NvmExpressDxe binds!) */
  {
    EFI_HANDLE *PciH = NULL;
    UINTN PciN = 0, K;
    if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &PciN, &PciH))) {
      for (K = 0; K < PciN; K++) {
        gBS->ConnectController (PciH[K], NULL, NULL, TRUE);
      }
      FreePool (PciH);
    }
  }

  Status = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR (Status)) {
    Print (L"UD4P_LOADER LoadedImage err=%r\r\n", Status);
    return Status;
  }

  DrvPath = FileDevicePath (Loaded->DeviceHandle, L"\\UD4PModDxe.efi");
  if (DrvPath == NULL) {
    Print (L"UD4P_LOADER FileDevicePath NULL\r\n");
    return EFI_OUT_OF_RESOURCES;
  }

  Status = gBS->LoadImage (FALSE, ImageHandle, DrvPath, NULL, 0, &DrvHandle);
  FreePool (DrvPath);
  if (EFI_ERROR (Status)) {
    Print (L"UD4P_LOADER LoadImage err=%r\r\n", Status);
    return Status;
  }

  Status = gBS->StartImage (DrvHandle, NULL, NULL);
  Print (L"UD4P_LOADER StartImage status=%r\r\n", Status);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  /* Exercise our native BIOS Setup PCIe Bifurcation HII ConfigAccess + IntelSetup write live! */
  Status = VerifyBifurcHiiEndToEnd ();
  if (EFI_ERROR (Status)) {
    Print (L"UD4P_LOADER BIFURC_TEST FAILED=%r\r\n", Status);
    return Status;
  }

  /* Trigger EVT_SIGNAL_READY_TO_BOOT so UD4PModDxe's OnReadyToBoot banner & F9 Lab Menu execute live */
  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  DummyNotify,
                  NULL,
                  &gEfiEventReadyToBootGuid,
                  &RtbEvent
                  );
  if (!EFI_ERROR (Status)) {
    gBS->SignalEvent (RtbEvent);
    gBS->CloseEvent (RtbEvent);
  }

  Print (L"UD4P_LOADER done\r\n");
  gRT->ResetSystem (EfiResetShutdown, EFI_SUCCESS, 0, NULL);
  return EFI_SUCCESS;
}
