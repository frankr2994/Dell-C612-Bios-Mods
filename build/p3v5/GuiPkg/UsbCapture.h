// Private to GuiApp.c. Reuse the removable FAT32 checks from c612-p3v2.
#include <Library/DevicePathLib.h>
#include <Protocol/BlockIo.h>

STATIC BOOLEAN Fat32 (EFI_BLOCK_IO_PROTOCOL *Block)
{
  UINTN Bytes = Block->Media->BlockSize;
  UINTN Alignment = MAX ((UINTN)Block->Media->IoAlign, EFI_PAGE_SIZE);
  UINTN Pages = EFI_SIZE_TO_PAGES (Bytes);
  UINT8 *Sector;
  UINT32 Total, Fat, SectorsPerCluster;
  UINT64 Overhead;
  BOOLEAN Valid = FALSE;

  if (Bytes < 512 || Bytes > 4096 || (Alignment & (Alignment - 1)) != 0) return FALSE;
  Sector = AllocateAlignedPages (Pages, Alignment);
  if (Sector == NULL) return FALSE;
  if (!EFI_ERROR (Block->ReadBlocks (Block, Block->Media->MediaId, 0, Bytes, Sector))) {
    SectorsPerCluster = Sector[13];
    Total = ReadUnaligned32 ((UINT32 *)(Sector + 32));
    Fat = ReadUnaligned32 ((UINT32 *)(Sector + 36));
    Overhead = ReadUnaligned16 ((UINT16 *)(Sector + 14)) + MultU64x32 (Fat, Sector[16]);
    Valid = Sector[510] == 0x55 && Sector[511] == 0xAA &&
      ReadUnaligned16 ((UINT16 *)(Sector + 11)) == Bytes &&
      SectorsPerCluster != 0 && (SectorsPerCluster & (SectorsPerCluster - 1)) == 0 &&
      ReadUnaligned16 ((UINT16 *)(Sector + 17)) == 0 &&
      ReadUnaligned16 ((UINT16 *)(Sector + 22)) == 0 &&
      Fat != 0 && Sector[16] >= 1 && Sector[16] <= 2 &&
      Total > Overhead && Total - 1 <= Block->Media->LastBlock &&
      DivU64x32 (Total - Overhead, SectorsPerCluster) >= 65525 &&
      ReadUnaligned32 ((UINT32 *)(Sector + 44)) >= 2;
  }
  FreeAlignedPages (Sector, Pages);
  return Valid;
}

STATIC EFI_STATUS UsbRoot (EFI_HANDLE Handle, EFI_FILE_PROTOCOL **Root, UINT32 *MediaId)
{
  EFI_DEVICE_PATH_PROTOCOL *Path;
  EFI_BLOCK_IO_PROTOCOL *Block;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  BOOLEAN Usb = FALSE;

  if (EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiDevicePathProtocolGuid, (VOID **)&Path)) ||
      !IsDevicePathValid (Path, 0)) return EFI_UNSUPPORTED;
  for (; !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
    if (DevicePathType (Path) == MESSAGING_DEVICE_PATH && DevicePathSubType (Path) == MSG_USB_DP) Usb = TRUE;
  }
  if (!Usb ||
      EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiBlockIoProtocolGuid, (VOID **)&Block)) ||
      Block->Media == NULL || !Block->Media->MediaPresent || !Block->Media->RemovableMedia ||
      Block->Media->ReadOnly || !Fat32 (Block) ||
      EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
    return EFI_UNSUPPORTED;
  }
  *MediaId = Block->Media->MediaId;
  return Fs->OpenVolume (Fs, Root);
}

STATIC EFI_STATUS
CaptureRoot (EFI_FILE_PROTOCOL **Root)
{
  EFI_HANDLE *Handles;
  UINTN Count, I;
  EFI_STATUS Status;
  *Root = NULL;
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) return Status;
  for (I = 0; I < Count; I++) {
    EFI_FILE_PROTOCOL *Next;
    UINT32 MediaId;
    if (EFI_ERROR (UsbRoot (Handles[I], &Next, &MediaId))) continue;
    if (*Root != NULL) {
      Next->Close (Next);
      (*Root)->Close (*Root);
      *Root = NULL;
      break;
    }
    *Root = Next;
  }
  FreePool (Handles);
  return *Root == NULL ? EFI_NOT_FOUND : EFI_SUCCESS;
}

STATIC EFI_STATUS
WriteCapture (EFI_FILE_PROTOCOL *File, VOID *Buffer, UINTN Bytes)
{
  UINTN Written = Bytes;
  EFI_STATUS Status = File->Write (File, &Written, Buffer);
  if (EFI_ERROR (Status)) return Status;
  return Written == Bytes ? EFI_SUCCESS : EFI_VOLUME_FULL;
}

STATIC EFI_STATUS
WriteScreen (EFI_FILE_PROTOCOL *File)
{
  // Uncompressed 32-bit top-down BMP uses the same BGRx layout as GOP BLT.
  UINT8 Header[54] = { 'B', 'M' };
  UINT32 Size;
  EFI_STATUS Status;
  if (!gFb.BackBuf || !gFb.Width || !gFb.Height ||
      (UINT64)gFb.Width * gFb.Height > (MAX_UINT32 - sizeof (Header)) / 4) return EFI_BAD_BUFFER_SIZE;
  Size = gFb.Width * gFb.Height * 4;
  WriteUnaligned32 ((UINT32 *)(Header + 2), Size + 54U);
  Header[10] = 54;
  Header[14] = 40;
  WriteUnaligned32 ((UINT32 *)(Header + 18), gFb.Width);
  WriteUnaligned32 ((UINT32 *)(Header + 22), 0U - gFb.Height);
  Header[26] = 1;
  Header[28] = 32;
  WriteUnaligned32 ((UINT32 *)(Header + 34), Size);
  Status = WriteCapture (File, Header, sizeof (Header));
  if (EFI_ERROR (Status)) return Status;
  return WriteCapture (File, gFb.BackBuf, Size);
}

STATIC EFI_STATUS
WriteReport (EFI_FILE_PROTOCOL *File)
{
  CHAR8 Line[320];
  UINTN I;
  EFI_STATUS Status;
  AsciiSPrint (Line, sizeof (Line),
    "Blasted Bios  T5810 A34  mock=%u  A34 stores=%u\r\nCPU=%06X microcode=%08X valid=%u\r\n"
    "Requested ReBAR=%u limit=%a TBU=%u NVMe=%u\r\n",
    (UINT32)T5810_OVMF_MOCK_BUILD, (UINT32)gStoresLiveLoaded, gCaps.CpuSignature,
    gTel.MicrocodeRev, (UINT32)gTel.MicrocodeRevValid,
    (UINT32)gModCfg.ActiveSettings.ReBarEnabled, ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode),
    (UINT32)gModCfg.ActiveSettings.TbuV3Enabled, (UINT32)gModCfg.Edk2NvmeEnable);
  Status = WriteCapture (File, Line, AsciiStrLen (Line));
  if (EFI_ERROR (Status)) return Status;
  if (gStoresLiveLoaded) {
    for (I = 0; I < T5810_FID_COUNT; I++) {
      CONST T5810_FIELD_DESC *Desc = &gT5810BoardProfile[I];
      UINT32 Saved, Staged;
      if ((Desc->Category != T5810_CAT_PCIE_MMIO_REBAR &&
           !(IsUnlockedCpu () && Desc->Id >= T5810_FID_XE_RATIO_LIMIT_01 &&
             (UINTN)(Desc->Id - T5810_FID_XE_RATIO_LIMIT_01) < BenchCoreCount ())) ||
          EFI_ERROR (T5810StoreGetOriginalField (&gSession, Desc->Id, &Saved)) ||
          EFI_ERROR (T5810StoreGetField (&gSession, Desc->Id, &Staged))) continue;
      AsciiSPrint (Line, sizeof (Line), "%a  saved=%u staged=%u\r\n", FieldLabel (Desc), Saved, Staged);
      Status = WriteCapture (File, Line, AsciiStrLen (Line));
      if (EFI_ERROR (Status)) return Status;
    }
  }
  for (I = 0; I < gTel.PciCount; I++) {
    T5810_PCI_DEV_INFO *D = &gTel.PciDevs[I];
    AsciiSPrint (Line, sizeof (Line),
      "PCI %04X:%02X:%02X.%u %04X:%04X class=%06X Gen%u x%u ReBAR=%u caps=%08X control=%08X\r\n",
      (UINT32)D->Segment, (UINT32)D->Bus, (UINT32)D->Dev, (UINT32)D->Fn, (UINT32)D->VendorId,
      (UINT32)D->DeviceId, D->ClassCode, (UINT32)D->LinkSpeed, (UINT32)D->LinkWidth,
      (UINT32)D->HasReBar, D->ReBarCaps, D->ReBarCtrl);
    Status = WriteCapture (File, Line, AsciiStrLen (Line));
    if (EFI_ERROR (Status)) return Status;
  }
  return EFI_SUCCESS;
}

STATIC VOID
SaveCapture (BOOLEAN Screen)
{
  EFI_FILE_PROTOCOL *Root, *File;
  EFI_STATUS Status;
  CHAR16 Name[20];
  UINT32 I;
  Status = CaptureRoot (&Root);
  if (EFI_ERROR (Status)) {
    SetToast (COL_WARN_TX, "Connect exactly one writable removable FAT32 USB drive.");
    LogEvent ("USB capture unavailable\r\n");
    return;
  }
  for (I = 0; I < 1000; I++) {
    UnicodeSPrint (Name, sizeof (Name), L"T5810%03u.%s", I, Screen ? L"BMP" : L"TXT");
    Status = Root->Open (Root, &File, Name, EFI_FILE_MODE_READ, 0);
    if (Status == EFI_NOT_FOUND) break;
    if (EFI_ERROR (Status)) break;
    File->Close (File);
  }
  if (I == 1000) Status = EFI_OUT_OF_RESOURCES;
  if (Status == EFI_NOT_FOUND) {
    Status = Root->Open (Root, &File, Name, EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
    if (!EFI_ERROR (Status)) {
      Status = Screen ? WriteScreen (File) : WriteReport (File);
      if (!EFI_ERROR (Status)) Status = File->Flush (File);
      if (EFI_ERROR (Status)) File->Delete (File);
      else Status = File->Close (File);
    }
  }
  Root->Close (Root);
  if (EFI_ERROR (Status)) SetToast (COL_WARN_TX, "USB capture failed (%r)", Status);
  else SetToast (COL_VERIFIED_TX, "Saved %s to removable USB", Name);
  LogEvent ("USB capture screen=%u status=%r\r\n", (UINT32)Screen, Status);
}
