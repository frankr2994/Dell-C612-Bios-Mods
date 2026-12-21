#include "Probe.h"
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/Smbios.h>

STATIC EFI_FILE_PROTOCOL *mLog;
STATIC BOOLEAN mLogFailed;

VOID Line (IN CONST CHAR8 *Format, ...)
{
  CHAR8 Buffer[512];
  VA_LIST Args;
  UINTN Length;
  UINTN Count;

  VA_START (Args, Format);
  Length = AsciiVSPrint (Buffer, sizeof (Buffer), Format, Args);
  VA_END (Args);
  Print (L"%a", Buffer);
  if (mLog != NULL) {
    Count = Length;
    if (EFI_ERROR (mLog->Write (mLog, &Count, Buffer)) || Count != Length) {
      mLogFailed = TRUE;
    }
  }
}

STATIC BOOLEAN IsFat32 (IN EFI_BLOCK_IO_PROTOCOL *Block)
{
  UINT8 *Sector;
  UINTN Pages;
  UINTN Alignment;
  UINTN Bytes = Block->Media->BlockSize;
  BOOLEAN Fat32;

  if (Bytes < 512 || Bytes > 4096) {
    return FALSE;
  }
  Pages = EFI_SIZE_TO_PAGES (Bytes);
  Alignment = Block->Media->IoAlign;
  Sector = AllocateAlignedPages (Pages, Alignment > EFI_PAGE_SIZE ? Alignment : EFI_PAGE_SIZE);
  if (Sector == NULL) {
    return FALSE;
  }
  Fat32 = (BOOLEAN)(!EFI_ERROR (Block->ReadBlocks (Block, Block->Media->MediaId, 0, Bytes, Sector)) &&
                   ReadUnaligned16 ((CONST UINT16 *)(Sector + 11)) == Bytes &&
                   ReadUnaligned16 ((CONST UINT16 *)(Sector + 17)) == 0 &&
                   ReadUnaligned16 ((CONST UINT16 *)(Sector + 22)) == 0 &&
                   ReadUnaligned32 ((CONST UINT32 *)(Sector + 36)) != 0 &&
                   Sector[510] == 0x55 && Sector[511] == 0xAA);
  FreeAlignedPages (Sector, Pages);
  return Fat32;
}

STATIC EFI_STATUS OpenUsbLog (IN EFI_HANDLE Image)
{
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_DEVICE_PATH_PROTOCOL *Path;
  EFI_BLOCK_IO_PROTOCOL *Block;
  EFI_FILE_PROTOCOL *Root;
  EFI_FILE_PROTOCOL *Existing;
  EFI_STATUS Status;
  BOOLEAN Usb = FALSE;

  Status = gBS->HandleProtocol (Image, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR (Status) || Loaded->DeviceHandle == NULL) {
    return EFI_UNSUPPORTED;
  }
  if (!EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiDevicePathProtocolGuid, (VOID **)&Path)) &&
      IsDevicePathValid (Path, 0)) {
    for (; !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
      if (DevicePathType (Path) == MESSAGING_DEVICE_PATH && DevicePathSubType (Path) == MSG_USB_DP) {
        Usb = TRUE;
      }
    }
  }
  if (!Usb || EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiBlockIoProtocolGuid, (VOID **)&Block)) ||
      !Block->Media->MediaPresent || !Block->Media->RemovableMedia || Block->Media->ReadOnly ||
      !IsFat32 (Block) ||
      EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
    return EFI_UNSUPPORTED;
  }
  Status = Fs->OpenVolume (Fs, &Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = Root->Open (Root, &Existing, L"C612Probe.log", EFI_FILE_MODE_READ, 0);
  if (!EFI_ERROR (Status)) {
    Existing->Close (Existing);
    Status = EFI_ALREADY_STARTED;
  } else if (Status == EFI_NOT_FOUND) {
    Status = Root->Open (Root, &mLog, L"C612Probe.log",
                        EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
  }
  Root->Close (Root);
  return Status;
}

STATIC UINTN Variable (IN CHAR16 *Name, IN EFI_GUID *Guid)
{
  UINTN Size = 0;
  UINTN ReadSize;
  UINT32 Attributes = 0;
  EFI_STATUS Status;
  UINT8 *Buffer;

  Status = gRT->GetVariable (Name, Guid, &Attributes, &Size, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL || Size == 0 || Size > 65536) {
    Line ("VAR %s guid=%g size=0x%x status=%r\r\n", Name, Guid, (UINT32)Size, Status);
    return 0;
  }
  Buffer = AllocatePool (Size);
  if (Buffer == NULL) {
    Line ("VAR %s allocation failed\r\n", Name);
    return 0;
  }
  ReadSize = Size;
  Status = gRT->GetVariable (Name, Guid, &Attributes, &ReadSize, Buffer);
  if (EFI_ERROR (Status) || ReadSize != Size) {
    Line ("VAR %s guid=%g read incomplete status=%r\r\n", Name, Guid, Status);
    Size = 0;
  } else {
    Line ("VAR %s guid=%g size=0x%x attributes=0x%08x\r\n", Name, Guid, (UINT32)Size, Attributes);
    if (Size == 12 && StrCmp (Name, L"SLOTS DATA") == 0) {
      for (UINTN Index = 0; Index < 6; ++Index) {
        Line ("  SLOTS DATA slot=%u usage=%u downstream=%02x\r\n",
              (UINT32)Index + 1, Buffer[Index], Buffer[6 + Index]);
      }
    }
  }
  FreePool (Buffer);
  return Size;
}

STATIC BOOLEAN BoardIdentity (IN UINTN SetupSize, IN UINTN IntelSetupSize)
{
  EFI_SMBIOS_PROTOCOL *Sm;
  EFI_SMBIOS_HANDLE Handle = SMBIOS_HANDLE_PI_RESERVED;
  EFI_SMBIOS_TABLE_HEADER *Record;
  CONST UINT8 *Bytes;
  CONST CHAR8 *Vendor = "";
  CONST CHAR8 *Model = "";
  CONST CHAR8 *Bios = "";
  UINTN Systems = 0;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Sm))) {
    Line ("SMBIOS protocol unavailable\r\n");
    return FALSE;
  }
  while (!EFI_ERROR (Sm->GetNext (Sm, &Handle, NULL, &Record, NULL))) {
    Bytes = (CONST UINT8 *)Record;
    if (Record->Type == 0 && Record->Length >= 6) {
      Bios = C612SmbiosString (Record, Bytes[5]);
      Line ("SMBIOS0 BIOS=%a\r\n", Bios);
    } else if ((Record->Type == 1 || Record->Type == 2) && Record->Length >= 7) {
      Line ("SMBIOS%u handle=%04x manufacturer=%a product=%a version=%a\r\n",
            Record->Type, Handle, C612SmbiosString (Record, Bytes[4]),
            C612SmbiosString (Record, Bytes[5]), C612SmbiosString (Record, Bytes[6]));
      if (Record->Type == 1) {
        Vendor = C612SmbiosString (Record, Bytes[4]);
        Model = C612SmbiosString (Record, Bytes[5]);
        ++Systems;
      }
    } else if (Record->Type == 9 && Record->Length >= 12) {
      Line ("SMBIOS9 handle=%04x label=%a id=%u type=%02x width=%02x usage=%02x length=%02x\r\n",
            Handle, C612SmbiosString (Record, Bytes[4]), ReadUnaligned16 ((CONST UINT16 *)(Bytes + 9)),
            Bytes[5], Bytes[6], Bytes[7], Record->Length);
      if (Record->Length >= 17) {
        Line ("  Type9 raw segment=%04x downstream=%02x devfn=%02x\r\n",
              ReadUnaligned16 ((CONST UINT16 *)(Bytes + 13)), Bytes[15], Bytes[16]);
      }
    }
  }
  return (BOOLEAN)(Systems == 1 &&
    C612MatchBoard (Vendor, Model, Bios, &gC612SetupVarStoreGuid, SetupSize, IntelSetupSize));
}

EFI_STATUS EFIAPI UefiMain (IN EFI_HANDLE Image, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_GUID Slots = {0xE380280C, 0x4C35, 0x4AA3, {0xB9, 0x61, 0x7A, 0xE4, 0x89, 0xA2, 0xB9, 0x26}};
  C612_HW_CAPS Caps;
  C612_PCU_SAMPLE Samples[2];
  EFI_STATUS Status;
  UINTN SetupSize;
  UINTN IntelSetupSize;
  UINT32 Features, B, C, D;

  (VOID)SystemTable;
  ZeroMem (&Caps, sizeof (Caps));
  Status = OpenUsbLog (Image);
  Line ("C612PROBE board=%a USB log=%r\r\n", C612_BOARD_NAME, Status);
  SetupSize = Variable (C612_SETUP_NAME, &gC612SetupVarStoreGuid);
  IntelSetupSize = Variable (C612_INTEL_SETUP_NAME, &gC612SetupVarStoreGuid);
  Variable (L"BifurcationData", &gC612SetupVarStoreGuid);
  Variable (L"SLOTS DATA", &Slots);
  AsmCpuid (1, NULL, NULL, &Features, NULL);
  Caps.IsVirtualized = (BOOLEAN)((Features & BIT31) != 0);
  if (Caps.IsVirtualized) {
    AsmCpuid (0x40000000, NULL, &B, &C, &D);
    Caps.IsQemuTcgTestVm = (BOOLEAN)(B == 0x54474354U && C == 0x43544743U && D == 0x47435447U);
  }
  Caps.IsNativeDellC612A34 = BoardIdentity (SetupSize, IntelSetupSize) && !Caps.IsVirtualized;
  Line ("identity native=%u virtual=%u tcg=%u\r\n", Caps.IsNativeDellC612A34,
        Caps.IsVirtualized, Caps.IsQemuTcgTestVm);
  ProbeCpus (&Caps, Samples);
  ProbePci (Caps.IsNativeDellC612A34, Caps.CpuSignature, Samples);
  ProbeEc (Caps.IsNativeDellC612A34);
  Line ("END C612PROBE board=%a log_failed=%u\r\n", C612_BOARD_NAME, mLogFailed);
  if (mLog != NULL) {
    if (EFI_ERROR (mLog->Flush (mLog))) {
      mLogFailed = TRUE;
    }
    mLog->Close (mLog);
  }
  return mLogFailed ? EFI_DEVICE_ERROR : EFI_SUCCESS;
}
