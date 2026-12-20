#ifndef T5810_NVME_OWNER_H_
#define T5810_NVME_OWNER_H_
#include <Protocol/LoadedImage.h>
#include <Protocol/DriverBinding.h>
#include <Protocol/PciIo.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <T5810NvmePolicy.h>

STATIC CONST CHAR8 *
NvmeOwner (EFI_HANDLE Controller, EFI_HANDLE *Agent, EFI_GUID *File)
{
  EFI_GUID Project = T5810_NVME_FILE_GUID;
  EFI_GUID Ami = {0x634E8DB5,0xC432,0x43BE,{0xA6,0x53,0x9C,0xA2,0x92,0x2C,0xC4,0x58}};
  EFI_GUID Edk = {0x5BE3BDF4,0x53CF,0x46A3,{0xA6,0xA9,0x73,0xC3,0x4A,0x6E,0x5E,0xE3}};
  EFI_OPEN_PROTOCOL_INFORMATION_ENTRY *Info = NULL;
  EFI_DRIVER_BINDING_PROTOCOL *Binding;
  EFI_LOADED_IMAGE_PROTOCOL *Image;
  EFI_DEVICE_PATH_PROTOCOL *Path;
  UINTN Count, Owners = 0;
  VOID *Marker = NULL;
  *Agent = NULL;
  ZeroMem (File, sizeof (*File));
  if (EFI_ERROR (gBS->OpenProtocolInformation (Controller, &gEfiPciIoProtocolGuid, &Info, &Count)))
    return "Unknown";
  for (UINTN I = 0; I < Count; ++I) {
    if (Info[I].Attributes & EFI_OPEN_PROTOCOL_BY_DRIVER) {
      *Agent = Info[I].AgentHandle;
      Owners++;
    }
  }
  if (Info) FreePool (Info);
  if (Owners != 1) return Owners ? "Conflict" : "Unbound";
  if (EFI_ERROR (gBS->HandleProtocol (*Agent, &gEfiDriverBindingProtocolGuid, (VOID **)&Binding)))
    return "Unknown";
  if (!EFI_ERROR (gBS->HandleProtocol (Binding->ImageHandle, &Project, &Marker)) && Marker == Binding) {
    CopyGuid (File, &Project);
  } else {
    if (EFI_ERROR (gBS->HandleProtocol (Binding->ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Image)))
      return "Unknown";
    Path = Image->FilePath;
    if (!Path || !IsDevicePathValid (Path, 0)) return "Unknown";
    for (; !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
      if (DevicePathType (Path) == MEDIA_DEVICE_PATH &&
          DevicePathSubType (Path) == MEDIA_PIWG_FW_FILE_DP &&
          DevicePathNodeLength (Path) == sizeof (MEDIA_FW_VOL_FILEPATH_DEVICE_PATH)) {
        CopyMem (File, (UINT8 *)Path + sizeof (*Path), sizeof (*File));
      }
    }
  }
  if (CompareGuid (File, &Project)) return "EDK2 T5810";
  if (CompareGuid (File, &Ami)) return "Stock AMI";
  if (CompareGuid (File, &Edk)) return "EDK2";
  return "Unknown";
}
#endif
