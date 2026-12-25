/** Standalone, read-only firmware diagnostics. Only the launching USB volume gets a file. */
#include "Probe.h"
#include <Library/DevicePathLib.h>
#include <Library/UefiLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/Smbios.h>

STATIC EFI_FILE_PROTOCOL *mLog;
STATIC CHAR16 mName[24];
STATIC EFI_FILE_PROTOCOL *mDirectory;
STATIC CHAR8 mBuffer[8192];
STATIC UINTN mUsed;
STATIC EFI_STATUS mResult;
STATIC PROBE mProbe;

STATIC VOID Drain (VOID)
{
  UINTN Written = mUsed;
  if (mUsed != 0 && !EFI_ERROR (mResult)) {
    mResult = mLog->Write (mLog, &Written, mBuffer);
    if (!EFI_ERROR (mResult) && Written != mUsed) {
      mResult = EFI_DEVICE_ERROR;
    }
  }
  mUsed = 0;
}

VOID Checkpoint (VOID)
{
  Drain ();
  if (!EFI_ERROR (mResult)) {
    mResult = mLog->Flush (mLog);
  }
}

VOID Line (CONST CHAR8 *Format, ...)
{
  CHAR8 Buffer[512];
  VA_LIST Args;
  UINTN Length;

  VA_START (Args, Format);
  Length = AsciiVSPrint (Buffer, sizeof (Buffer), Format, Args);
  VA_END (Args);
  if (Length >= sizeof (Buffer) - 1) {
    mResult = EFI_BAD_BUFFER_SIZE;
    return;
  }
  if (Length + 2 > sizeof (mBuffer) - mUsed) {
    Drain ();
  }
  if (EFI_ERROR (mResult)) {
    return;
  }
  CopyMem (mBuffer + mUsed, Buffer, Length);
  mUsed += Length;
  mBuffer[mUsed++] = '\r';
  mBuffer[mUsed++] = '\n';
}

STATIC BOOLEAN IsFat32 (IN EFI_BLOCK_IO_PROTOCOL *Block)
{
  UINT8 *Sector;
  UINTN Pages;
  UINTN Alignment;
  UINTN Bytes = Block->Media->BlockSize;
  BOOLEAN Fat32;

  if (Bytes < 512 || Bytes > 4096 || (Bytes & (Bytes - 1)) != 0) {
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
  UINTN Index;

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
      Block->Media == NULL || !Block->Media->MediaPresent || !Block->Media->RemovableMedia || Block->Media->ReadOnly ||
      !IsFat32 (Block) ||
      EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
    return EFI_UNSUPPORTED;
  }
  Status = Fs->OpenVolume (Fs, &Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = EFI_VOLUME_FULL;
  for (Index = 0; Index < 1000; ++Index) {
    UnicodeSPrint (mName, sizeof (mName), L"T5810-%03u", (UINT32)Index);
    Status = Root->Open (Root, &Existing, mName, EFI_FILE_MODE_READ, 0);
    if (Status == EFI_NOT_FOUND) {
      Status = Root->Open (Root, &mDirectory, mName,
                           EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, EFI_FILE_DIRECTORY);
      if (!EFI_ERROR (Status)) {
        Status = mDirectory->Open (mDirectory, &mLog, L"T5810Probe.log",
                                   EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
        if (EFI_ERROR (Status)) {
          mDirectory->Close (mDirectory);
        }
      }
      break;
    }
    if (EFI_ERROR (Status)) {
      break;
    }
    Existing->Close (Existing);
    Status = EFI_VOLUME_FULL;
  }
  Root->Close (Root);
  return Status;
}

STATIC CONST CHAR8 *SmbiosString (CONST EFI_SMBIOS_TABLE_HEADER *Record, UINT8 Index)
{
  CONST CHAR8 *Value = (CONST CHAR8 *)Record + Record->Length;
  UINTN Left = 4096;
  UINTN Size;

  while (Index != 0 && Left > 0 && *Value != '\0') {
    Size = AsciiStrnLenS (Value, Left);
    if (Size == Left) {
      break;
    }
    if (--Index == 0) {
      return Size <= 96 ? Value : "";
    }
    Value += Size + 1;
    Left -= Size + 1;
  }
  return "";
}

STATIC VOID Identify (PROBE *Probe)
{
  EFI_SMBIOS_PROTOCOL *Sm;
  EFI_SMBIOS_HANDLE Handle = SMBIOS_HANDLE_PI_RESERVED;
  EFI_SMBIOS_TABLE_HEADER *Record;
  CONST UINT8 *Bytes;
  CONST CHAR8 *Product;
  CONST CHAR8 *Bios;
  UINTN Systems = 0;
  UINTN Versions = 0;
  UINTN Count;
  UINT32 B, C, D;

  AsmCpuid (0, NULL, &B, &C, &D);
  Probe->CpuSupported = (BOOLEAN)(B == 0x756E6547 && D == 0x49656E69 && C == 0x6C65746E);
  AsmCpuid (1, &Probe->Signature, NULL, &C, &D);
  Probe->CpuSupported &= (BOOLEAN)((D & BIT5) && (Probe->Signature == V4_SIGNATURE ||
                                                  Probe->Signature == V3_SIGNATURE));
  Probe->Virtual = (BOOLEAN)((C & BIT31) != 0);
  if (Probe->Virtual) {
    AsmCpuid (0x40000000, NULL, &B, &C, &D);
    Probe->Tcg = (BOOLEAN)(B == 0x54474354U && C == 0x43544743U && D == 0x47435447U);
  }
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Sm))) {
    Line ("SMBIOS unavailable");
    return;
  }
  for (Count = 0; Count < 4096 && !EFI_ERROR (Sm->GetNext (Sm, &Handle, NULL, &Record, NULL)); ++Count) {
    Bytes = (CONST UINT8 *)Record;
    if (Record->Type == 0 && Record->Length >= 9) {
      ++Versions;
      Bios = SmbiosString (Record, Bytes[5]);
      Line ("SMBIOS bios=%a date=%a", Bios, SmbiosString (Record, Bytes[8]));
      Probe->BiosMatch = (BOOLEAN)(AsciiStrCmp (Bios, BIOS_VERSION) == 0);
    } else if (Record->Type == 1 && Record->Length >= 6) {
      ++Systems;
      Product = SmbiosString (Record, Bytes[5]);
      Line ("SMBIOS vendor=%a system=%a", SmbiosString (Record, Bytes[4]), Product);
      // DellPolicyPei uses "Precision Tower 5810" with Dell Inc. in the vendor field.
      Probe->ModelMatch = (BOOLEAN)(AsciiStrCmp (SmbiosString (Record, Bytes[4]), C612_BOARD_VENDOR) == 0 &&
                                     (AsciiStrCmp (Product, BOARD_PRODUCT) == 0 ||
                                      AsciiStrCmp (Product, "Precision Tower 5810") == 0));
    } else if (Record->Type == 2 && Record->Length >= 7) {
      Product = SmbiosString (Record, Bytes[5]);
      Line ("SMBIOS board=%a version=%a", Product, SmbiosString (Record, Bytes[6]));
    } else if (Record->Type == 4 && Record->Length >= 26) {
      Line ("CPUINFO external_MHz=%u max_MHz=%u current_MHz=%u source=SMBIOS",
            ReadUnaligned16 ((CONST UINT16 *)(Bytes+18)), ReadUnaligned16 ((CONST UINT16 *)(Bytes+20)),
            ReadUnaligned16 ((CONST UINT16 *)(Bytes+22)));
    } else if (Record->Type == 9 && Record->Length >= 12) {
      Line ("SMBIOS9 handle=%04x label=%a id=%u type=%02x width=%02x usage=%02x length=%02x",
            Handle, SmbiosString (Record, Bytes[4]), ReadUnaligned16 ((CONST UINT16 *)(Bytes + 9)),
            Bytes[5], Bytes[6], Bytes[7], Record->Length);
      if (Record->Length >= 17) {
        Line ("  Type9 raw segment=%04x downstream=%02x devfn=%02x",
              ReadUnaligned16 ((CONST UINT16 *)(Bytes + 13)), Bytes[15], Bytes[16]);
      }
    } else if (Record->Type == 27 && Record->Length >= 14) {
      Line ("SMBIOS27 cooling type=%02x nominal_raw=%04x", Bytes[6],
            ReadUnaligned16 ((CONST UINT16 *)(Bytes+12)));
    } else if (Record->Type == 28 && Record->Length >= 22) {
      Line ("SMBIOS28 sensor=%a nominal_raw=%04x", SmbiosString (Record, Bytes[4]),
            ReadUnaligned16 ((CONST UINT16 *)(Bytes+20)));
    } else if (Record->Type == 17 && Record->Length >= 34 && ReadUnaligned16 ((CONST UINT16 *)(Bytes+12)) != 0) {
      Line ("DIMM locator=%a size_raw=%04x extended_size=%08x total_width=%u data_width=%u rank=%u",
            SmbiosString (Record, Bytes[16]), ReadUnaligned16 ((CONST UINT16 *)(Bytes+12)),
            ReadUnaligned32 ((CONST UINT32 *)(Bytes+28)), ReadUnaligned16 ((CONST UINT16 *)(Bytes+8)),
            ReadUnaligned16 ((CONST UINT16 *)(Bytes+10)), Bytes[27] & 15);
      Line ("DIMM type=%02x speed=%u configured=%u source=SMBIOS", Bytes[18],
            ReadUnaligned16 ((CONST UINT16 *)(Bytes+21)), ReadUnaligned16 ((CONST UINT16 *)(Bytes+32)));
    }
  }
  Probe->ModelMatch &= (BOOLEAN)(Systems == 1);
  Probe->BiosMatch &= (BOOLEAN)(Versions == 1);
}

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *SystemTable)
{
  PROBE *Probe = &mProbe;
  EFI_TIME Time;
  EFI_STATUS Status, CloseStatus;
  BOOLEAN Complete = FALSE;

  Print (L"T5810Probe v4   |   Dell Precision Tower 5810 A34   |   read-only\r\n");
  Status = OpenUsbLog (Image);
  if (EFI_ERROR (Status)) {
    Print (L"Cannot open capture (%r). Launch from a writable removable FAT32 USB.\r\n", Status);
    return Status;
  }
  Print (L"Saving private snapshot in \\%s ...\r\n", mName);
  Line ("T5810PROBE version=4 board=%a fixture=%u", BUILD_NAME, V4_TEST);
  Line ("UEFI revision=%08x firmware=%08x", SystemTable->Hdr.Revision, SystemTable->FirmwareRevision);
  if (!EFI_ERROR (gRT->GetTime (&Time, NULL))) {
    Line ("RTC %04u-%02u-%02uT%02u:%02u:%02u", Time.Year, Time.Month, Time.Day, Time.Hour, Time.Minute, Time.Second);
  }
  Identify (Probe);
  Line ("IDENTITY model=%u bios=%u supported_cpu=%u signature=%08x virtual=%u tcg=%u",
        Probe->ModelMatch, Probe->BiosMatch, Probe->CpuSupported, Probe->Signature, Probe->Virtual, Probe->Tcg);
#if V4_TEST
  // The separately named synthetic application may never sample native hardware.
  if (!Probe->Tcg || !Probe->ModelMatch || !Probe->BiosMatch) {
    Line ("Fixture requires QEMU TCG and the test SMBIOS identity");
    goto Finish;
  }
#else
  if (!Probe->Virtual && (!Probe->ModelMatch || !Probe->BiosMatch || !Probe->CpuSupported)) {
    Line ("REFUSED expected Dell Inc. / Dell Precision Tower 5810 / A34 / 306F2 or 406F1");
    goto Finish;
  }
#endif
  ReadPolicy (Probe);
  Probe->Native = (BOOLEAN)(!V4_TEST && !Probe->Virtual && Probe->CpuSupported && Probe->Layout);
  Line ("GATE native=%u layout=%u", Probe->Native, Probe->Layout);
  Checkpoint ();
  if (EFI_ERROR (mResult) || (!Probe->Layout && !Probe->Tcg)) {
    goto Finish;
  }
  if (Probe->Layout) {
    Print (L"Saving and checking the settings backups ...\r\n");
    Status = SaveStores (Probe, mDirectory);
    Line ("BACKUPS status=%r", Status);
    Checkpoint ();
    if (EFI_ERROR (Status) || EFI_ERROR (mResult)) goto Finish;
  }
  Print (L"Sampling each enabled logical CPU ...\r\n");
  Complete = CaptureCpus (Probe);
  Checkpoint ();
  if (EFI_ERROR (mResult)) goto Finish;
  if (Probe->Native) {
    ProbePlatform (Probe);
    ProbeIcc (Probe);
    MeasureClocks (Probe);
    Checkpoint ();
  } else {
    Line ("Platform-specific IO skipped");
  }
  Print (L"Collecting PCI, storage, memory and sensor information ...\r\n");
  Inventory (Probe);
  Complete = (BOOLEAN)(Complete && Probe->Layout && Probe->PackageCount == 1);
Finish:
  Line ("END T5810 status=%a", !Complete || EFI_ERROR (mResult) ? "INCOMPLETE" :
        (V4_TEST ? "TEST" : "OK"));
  Checkpoint ();
  CloseStatus = mLog->Close (mLog);
  Status = mDirectory->Close (mDirectory);
  if (!Complete || EFI_ERROR (mResult) || EFI_ERROR (CloseStatus) || EFI_ERROR (Status)) {
    Print (L"INCOMPLETE. Preserve \\%s for review. File status %r / %r / %r.\r\n",
           mName, mResult, CloseStatus, Status);
    return EFI_DEVICE_ERROR;
  }
  Print (L"Capture saved. Keep the whole \\%s folder private.\r\n", mName);
  return EFI_SUCCESS;
}
