#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Guid/FileSystemInfo.h>
#include <Protocol/BlockIo.h>
#include <Protocol/Smbios.h>
#include <IndustryStandard/SmBios.h>
#include <C612Diagnostics.h>
#include "UsbExport.h"

#define OPEN_WRITE (EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE)
#define OPEN_CREATE (EFI_FILE_MODE_CREATE | OPEN_WRITE)

STATIC EFI_FILE_PROTOCOL *mTextFile;
STATIC EFI_STATUS mWriteStatus;
STATIC EFI_GUID mSlotsGuid = {0xE380280C,0x4C35,0x4AA3,{0xB9,0x61,0x7A,0xE4,0x89,0xA2,0xB9,0x26}};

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

UINTN C612FindUsbVolumes (OUT C612_USB_VOLUME *Volumes, UINTN Capacity)
{
  EFI_HANDLE *Handles;
  EFI_FILE_PROTOCOL *Root;
  UINTN Count, Used = 0, Size;
  UINT64 Buffer[64];
  EFI_FILE_SYSTEM_INFO *Info = (EFI_FILE_SYSTEM_INFO *)Buffer;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles))) return 0;
  for (UINTN Index = 0; Index < Count && Used < Capacity; ++Index) {
    if (EFI_ERROR (UsbRoot (Handles[Index], &Root, &Volumes[Used].MediaId))) continue;
    Size = sizeof (Buffer);
    ZeroMem (Buffer, Size);
    if (!EFI_ERROR (Root->GetInfo (Root, &gEfiFileSystemInfoGuid, &Size, Info)) &&
        Size >= SIZE_OF_EFI_FILE_SYSTEM_INFO + sizeof (CHAR16)) {
      Root->Close (Root);
      if (Info->ReadOnly) continue;
      Buffer[ARRAY_SIZE (Buffer) - 1] = 0;
      AsciiSPrint (Volumes[Used].Label, sizeof (Volumes[Used].Label), "%s (%Lu MiB)",
                   Info->VolumeLabel, RShiftU64 (Info->VolumeSize, 20));
    } else {
      Root->Close (Root);
      AsciiStrCpyS (Volumes[Used].Label, sizeof (Volumes[Used].Label), "Removable USB");
    }
    Volumes[Used++].Handle = Handles[Index];
  }
  FreePool (Handles);
  return Used;
}

STATIC EFI_STATUS Write (EFI_FILE_PROTOCOL *File, CONST VOID *Data, UINTN Size)
{
  UINTN Length = Size;
  EFI_STATUS Status = File->Write (File, &Length, (VOID *)Data);
  if (EFI_ERROR (Status)) return Status;
  return Length == Size ? EFI_SUCCESS : EFI_VOLUME_FULL;
}

STATIC EFI_STATUS CloseWritten (EFI_FILE_PROTOCOL *File, EFI_STATUS Status)
{
  EFI_STATUS Closed;
  if (!EFI_ERROR (Status)) Status = File->Flush (File);
  Closed = File->Close (File);
  return EFI_ERROR (Status) ? Status : Closed;
}

STATIC EFI_STATUS NewFile (EFI_FILE_PROTOCOL *Dir, CHAR16 *Name, CONST VOID *Data, UINTN Size)
{
  EFI_FILE_PROTOCOL *File;
  EFI_STATUS Status = Dir->Open (Dir, &File, Name, OPEN_CREATE, 0);
  if (EFI_ERROR (Status)) return Status;
  return CloseWritten (File, Write (File, Data, Size));
}

STATIC VOID ExportLine (CONST CHAR8 *Format, ...)
{
  CHAR8 Line[384];
  VA_LIST Args;
  UINTN Length;
  if (EFI_ERROR (mWriteStatus)) return;
  VA_START (Args, Format);
  Length = AsciiVSPrint (Line, sizeof (Line), Format, Args);
  VA_END (Args);
  mWriteStatus = Write (mTextFile, Line, Length);
}

STATIC CONST CHAR8 *SmbiosString (CONST EFI_SMBIOS_TABLE_HEADER *Record, UINT8 Index)
{
  CONST CHAR8 *String = (CONST CHAR8 *)Record + Record->Length;
  for (UINTN Offset = 0; Index > 0 && Offset < 256 && String[Offset]; ++Offset) {
    if (Index == 1) {
      UINTN Length = AsciiStrnLenS (String + Offset, 256 - Offset);
      return Length < 256 - Offset ? String + Offset : "?";
    }
    while (Offset < 256 && String[Offset]) ++Offset;
    --Index;
  }
  return "?";
}

STATIC VOID Smbios (VOID)
{
  EFI_SMBIOS_PROTOCOL *Protocol;
  EFI_SMBIOS_TABLE_HEADER *Record;
  EFI_SMBIOS_HANDLE Handle = SMBIOS_HANDLE_PI_RESERVED;
  CONST UINT8 *Data;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Protocol))) {
    ExportLine ("SMBIOS unavailable\r\n");
    return;
  }
  for (UINTN Index = 0; Index < 4096 &&
       !EFI_ERROR (Protocol->GetNext (Protocol, &Handle, NULL, &Record, NULL)); ++Index) {
    Data = (CONST UINT8 *)Record;
    if ((Record->Type == 1 || Record->Type == 2) && Record->Length >= 7) {
      // Exclude serials, asset tags, UUIDs and other machine identifiers.
      ExportLine ("SMBIOS Type %u vendor=%a product=%a version=%a\r\n", Record->Type,
                  SmbiosString (Record, Data[4]), SmbiosString (Record, Data[5]), SmbiosString (Record, Data[6]));
    } else if (Record->Type == 9 && Record->Length >= 0x0D) {
      ExportLine ("SMBIOS Type 9 %a id=%u type=%02x width=%02x use=%02x length=%02x\r\n",
                  SmbiosString (Record, Data[4]), ReadUnaligned16 ((CONST UINT16 *)(Data + 9)),
                  Data[5], Data[6], Data[7], Data[8]);
      if (Record->Length >= 0x11) {
        ExportLine ("  raw segment=%04x downstream_bus=%02x devfn=%02x\r\n",
                    ReadUnaligned16 ((CONST UINT16 *)(Data + 0x0D)), Data[0x0F], Data[0x10]);
      }
    }
  }
}

STATIC EFI_STATUS Variable (EFI_FILE_PROTOCOL *Nvram, CHAR16 *Name, EFI_GUID *Guid, CHAR16 *FileName)
{
  UINT32 Attributes = 0;
  UINTN Size = 0, Expected;
  EFI_STATUS Status = gRT->GetVariable (Name, Guid, &Attributes, &Size, NULL);
  VOID *Buffer;

  if (Status != EFI_BUFFER_TOO_SMALL || Size == 0 || Size > SIZE_64KB) {
    ExportLine ("VAR %s guid=%g size=0x%x attributes=0x%08x status=%r\r\n", Name, Guid, (UINT32)Size, Attributes, Status);
    return Status == EFI_NOT_FOUND ? EFI_SUCCESS : EFI_ERROR (Status) ? Status : EFI_BAD_BUFFER_SIZE;
  }
  Expected = Size;
  Buffer = AllocatePool (Size);
  if (Buffer == NULL) return EFI_OUT_OF_RESOURCES;
  Status = gRT->GetVariable (Name, Guid, &Attributes, &Size, Buffer);
  ExportLine ("VAR %s guid=%g size=0x%x attributes=0x%08x status=%r\r\n", Name, Guid, (UINT32)Size, Attributes, Status);
  if (!EFI_ERROR (Status) && Size != Expected) Status = EFI_BAD_BUFFER_SIZE;
  if (!EFI_ERROR (Status) && FileName != NULL) Status = NewFile (Nvram, FileName, Buffer, Size);
  if (!EFI_ERROR (Status) && Guid == &mSlotsGuid && Size == 12) {
    CONST UINT8 *Bytes = Buffer;
    for (UINTN Index = 0; Index < 6; ++Index)
      ExportLine ("  SLOTS DATA slot=%u usage=%u downstream=%02x\r\n",
                  (UINT32)Index + 1, Bytes[Index], Bytes[6 + Index]);
  }
  FreePool (Buffer);
  return Status;
}

STATIC VOID EcMode (CONST C612_HW_CAPS *Caps)
{
  // DellEcIoDxeDt +0x20 is the explicit-buffer transport. A6 [00] asks
  // for one reply byte; the mode-setting form A6 [01 mode] is never used.
  typedef EFI_STATUS (EFIAPI *EC_REQUEST)(
    VOID *This, UINT8 Command, CONST UINT8 *Request, UINT8 RequestSize,
    UINT8 *Response, UINT8 ResponseSize);
  STATIC EFI_GUID Guid = {0xA48E3FDC,0xF716,0x4F88,{0xA2,0x36,0xCE,0xF8,0x40,0x33,0x58,0xAA}};
  VOID **Protocol;
  UINT8 Query = 0;
  UINT8 Mode = 0xFF;
  EFI_STATUS Status;

  if (!Caps->IsNativeDellC612A34 || Caps->IsVirtualized ||
      EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, (VOID **)&Protocol)) ||
      Protocol == NULL || Protocol[0x20 / sizeof (VOID *)] == NULL) {
    ExportLine ("EC A6 mode unavailable (native EC protocol required)\r\n");
    return;
  }
  Status = ((EC_REQUEST)Protocol[0x20 / sizeof (VOID *)]) (Protocol, 0xA6, &Query, 1, &Mode, 1);
  ExportLine ("EC A6 mode=%02x valid=%u status=%r\r\n", Mode, !EFI_ERROR (Status) && Mode != 0xFF, Status);
}

STATIC VOID Inventory (CONST C612_HW_CAPS *Caps, CONST C612_GUI_TELEMETRY *Tel, CONST SLOT_MAP *Slots)
{
  C612_DIAG_PCU Samples[2];
  ExportLine ("C612 hardware snapshot board=%a native=%u virtual=%u\r\n",
              C612_BOARD_NAME, Caps->IsNativeDellC612A34, Caps->IsVirtualized);
  Smbios ();
  C612DiagnosticCpu (ExportLine, Caps, TRUE, Samples);
  C612DiagnosticPci (ExportLine, Caps->IsNativeDellC612A34 && !Caps->IsVirtualized,
                     Caps->CpuSignature, Samples, TRUE);
  ExportLine ("External IIO 0/PCH slots (%a)\r\n", Slots->Evidence);
  for (UINTN I = 0; I < SLOT_COUNT; ++I) {
    ExportLine ("  Slot %u %a downstream=%02x\r\n", (UINT32)I + 1,
                SlotState (Slots, I + 1), Slots->Slots[I].Bus);
  }
  if (C612_BOARD == 7810) {
    ExportLine ("IIO 1 (Socket 1) Internal Topology\r\n");
    for (UINTN I = 0; I < Slots->Count; ++I) {
      CONST PCI_NODE *Node = &Slots->Nodes[I];
      if (!Node->Iio1) continue;
      ExportLine ("  %02x:%02x.%u bridge=%u sec=%02x sub=%02x link_valid=%u Gen%u x%u ReBAR=%u SR-IOV=%u\r\n",
                  Node->Bus, Node->Dev, Node->Fn, Node->Bridge, Node->Secondary, Node->Last,
                  Node->LinkValid, Node->Gen, Node->Width, Node->Rebar, Node->Sriov);
    }
  }
  ExportLine ("IMC/SPD firmware inventory (SMBIOS Type 17) total=%u MiB dimms=%u\r\n",
              Tel->TotalMemMiB, (UINT32)Tel->DimmCount);
  for (UINTN I = 0; I < Tel->DimmCount; ++I) {
    CONST C612_DIMM_INFO *Dimm = &Tel->Dimms[I];
    ExportLine ("  %a size=%u MiB configured_speed=%u total_width=%u data_width=%u\r\n",
                Dimm->Locator, Dimm->SizeMiB, Dimm->SpeedMHz, Dimm->TotalWidth, Dimm->DataWidth);
  }
  EcMode (Caps);
  ExportLine ("EC temperatures=%u fans=%u synthetic=%u\r\n", C612_EC_TEMP_COUNT, C612_EC_FAN_COUNT, Tel->TelemetryIsMock);
  for (UINTN I = 0; I < C612_EC_TEMP_COUNT; ++I) {
    CONST C612_EC_TEMP_SENSOR *Temp = &Tel->Temps[I];
    ExportLine ("  TEMP row=%u index=%u %a valid=%u health=%u raw=%04x deciC=%d\r\n",
                (UINT32)I, Temp->EcIndex, Temp->Name, Temp->Valid, Temp->HealthStatus, Temp->RawReading, Temp->TempDeciC);
  }
  for (UINTN I = 0; I < C612_EC_FAN_COUNT; ++I) {
    CONST C612_EC_FAN_SENSOR *Fan = &Tel->Fans[I];
    ExportLine ("  FAN row=%u index=%u %a valid=%u health=%u rpm=%u nominal=%u\r\n",
                (UINT32)I, Fan->EcIndex, Fan->Name, Fan->Valid, Fan->HealthStatus, Fan->LiveRpm, Fan->NominalRpm);
  }
}

STATIC VOID Profile (CONST CHAR8 *Label, CONST C612_OC_PROFILE *P)
{
  ExportLine ("%a name=%a valid=%u ReBAR=%u size=%u TBU=%u PL1=%u PL2=%u current_1_8A=%u core=%u ring=%u..%u\r\n",
              Label, P->Name, P->Valid, P->ReBarEnabled, P->ReBarTargetSizeCode, P->TbuV3Enabled,
              P->Pl1Watts, P->Pl2Watts, P->CurrentLimitRaw, P->CoreMaxOcRatio, P->ClrMinRatio, P->ClrMaxOcRatio);
  ExportLine ("  offsets_mV core=%d ring=%d uncore=%d IO=%d override_mV core=%u ring=%u\r\n",
              P->CoreOffsetMv, P->ClrOffsetMv, P->UncoreOffsetMv, P->VccuOffsetMv,
              P->CoreVoltOverrideMv, P->ClrVoltOverrideMv);
}

STATIC VOID Config (CONST CHAR8 *Label, CONST C612_MOD_CONFIG *Cfg)
{
  CHAR8 Slot[24];
  ExportLine ("%a schema=%04x size=%u CRC32=%08x profile=%u F2=%u fallback=%u Edk2NvmeEnable=%u\r\n",
              Label, Cfg->Version, Cfg->StructSize, Cfg->Crc32,
              Cfg->ActiveProfileIndex, Cfg->F2HookEnabled, Cfg->FallbackSetupKey, Cfg->Edk2NvmeEnable);
  ExportLine ("  BootAttemptCount=%u SafeModeActive=%u boots=%u triggers=%u last_profile=%u last_failure=%u\r\n",
              Cfg->Watchdog.BootAttemptCount, Cfg->Watchdog.SafeModeActive, Cfg->Watchdog.TotalBoots,
              Cfg->Watchdog.TotalSafeModeTriggers, Cfg->Watchdog.LastAttemptedProfile, Cfg->Watchdog.LastFailureReason);
  Profile ("  Active", &Cfg->ActiveSettings);
  for (UINTN I = 0; I < C612_OC_PROFILE_COUNT; ++I) {
    AsciiSPrint (Slot, sizeof (Slot), "  Slot %u", (UINT32)I + 1);
    Profile (Slot, &Cfg->Profiles[I]);
  }
}

STATIC EFI_STATUS CaptureFiles (
  EFI_FILE_PROTOCOL *Capture, EFI_FILE_PROTOCOL *Nvram, CONST C612_HW_CAPS *Caps,
  CONST C612_GUI_TELEMETRY *Tel, CONST SLOT_MAP *Slots, C612_STORE_SESSION *Session,
  CONST C612_MOD_CONFIG *Saved, CONST C612_MOD_CONFIG *Staged)
{
  STATIC C612_BOOT_LOG Log;
  STATIC C612_FIELD_DIFF Diff[C612_FID_COUNT];
  STATIC CONST CHAR8 Missing[] = "C612BootLog unavailable (no matching recorder published).\r\n";
  STATIC CONST CHAR8 Private[] =
    "PRIVATE - DO NOT UPLOAD. Raw firmware variables can contain machine or owner information.\r\n"
    "Keep this capture local. Review and sanitize any text you choose to share.\r\n";
  CONST CHAR8 *LogText = Missing;
  UINTN Length = sizeof (Missing) - 1;
  UINTN Count;
  EFI_STATUS Status;

  Status = NewFile (Capture, L"PRIVATE-DO-NOT-UPLOAD.txt", Private, sizeof (Private) - 1);
  if (EFI_ERROR (Status)) return Status;
  if (!EFI_ERROR (C612ReadBootLog (&Log)) && Log.Length != 0) {
    LogText = Log.Text;
    Length = Log.Length;
  }
  Status = NewFile (Capture, L"01-flight-log.txt", LogText, Length);
  if (EFI_ERROR (Status)) return Status;
  Status = Capture->Open (Capture, &mTextFile, L"02-hardware-probe.txt", OPEN_CREATE, 0);
  if (EFI_ERROR (Status)) return Status;
  mWriteStatus = EFI_SUCCESS;
  Inventory (Caps, Tel, Slots);
  Status = Variable (Nvram, L"Setup", &gC612SetupVarStoreGuid, L"Setup.bin");
  if (!EFI_ERROR (Status)) Status = Variable (Nvram, L"IntelSetup", &gC612SetupVarStoreGuid, L"IntelSetup.bin");
  if (!EFI_ERROR (Status)) Status = Variable (Nvram, L"BifurcationData", &gC612SetupVarStoreGuid, L"BifurcationData.bin");
  if (!EFI_ERROR (Status)) Status = Variable (Nvram, L"SLOTS DATA", &mSlotsGuid, NULL);
  if (!EFI_ERROR (Status)) Status = Variable (Nvram, C612_MOD_CONFIG_NAME, &gC612ModConfigGuid, L"ModConfig.bin");
  Status = CloseWritten (mTextFile, EFI_ERROR (Status) ? Status : mWriteStatus);
  if (EFI_ERROR (Status)) return Status;

  Status = Capture->Open (Capture, &mTextFile, L"03-config-state.txt", OPEN_CREATE, 0);
  if (EFI_ERROR (Status)) return Status;
  mWriteStatus = EFI_SUCCESS;
  ExportLine ("Board %a\r\n", C612_BOARD_NAME);
  Config ("Loaded ModConfig", Saved);
  Config ("Staged ModConfig", Staged);
  Count = C612StoreComputeDiff (Session, Diff, ARRAY_SIZE (Diff));
  ExportLine ("Staged Setup/IntelSetup changes=%u\r\n", (UINT32)Count);
  for (UINTN I = 0; I < Count; ++I) {
    CONST C612_FIELD_DESC *Field = C612GetFieldDesc (Diff[I].FieldId);
    ExportLine ("  %a (%a +0x%04x) 0x%x -> 0x%x\r\n", Field->Prompt,
                Field->Store == C612_STORE_SETUP ? "Setup" : "IntelSetup",
                Field->Offset, Diff[I].OldValue, Diff[I].NewValue);
  }
  if (CompareMem (Saved, Staged, sizeof (*Saved)) != 0) {
    CONST UINT8 *Old = (CONST UINT8 *)Saved;
    CONST UINT8 *New = (CONST UINT8 *)Staged;
    for (UINTN I = 0; I < sizeof (*Saved); ++I) {
      if (Old[I] != New[I]) ExportLine ("  ModConfig +0x%03x 0x%02x -> 0x%02x\r\n", (UINT32)I, Old[I], New[I]);
    }
  }
  return CloseWritten (mTextFile, mWriteStatus);
}

EFI_STATUS C612ExportUsb (
  CONST C612_USB_VOLUME *Volume, CONST C612_HW_CAPS *Caps, CONST C612_GUI_TELEMETRY *Tel,
  CONST SLOT_MAP *Slots, C612_STORE_SESSION *Session, CONST C612_MOD_CONFIG *Saved,
  CONST C612_MOD_CONFIG *Staged, OUT UINTN *Number)
{
  EFI_FILE_PROTOCOL *Root = NULL, *Logs = NULL, *Board = NULL, *Capture = NULL, *Nvram = NULL;
  CHAR16 Name[12];
  CHAR16 BoardName[6];
  UINT32 MediaId;
  EFI_STATUS Status;

  *Number = 0;
  Status = UsbRoot (Volume->Handle, &Root, &MediaId);
  if (EFI_ERROR (Status)) return Status;
  if (MediaId != Volume->MediaId) {
    Root->Close (Root);
    return EFI_MEDIA_CHANGED;
  }

  UnicodeSPrint (BoardName, sizeof (BoardName), L"T%u", C612_BOARD);
  Status = Root->Open (Root, &Logs, L"C612-LOGS", OPEN_CREATE, EFI_FILE_DIRECTORY);
  if (!EFI_ERROR (Status)) Status = Logs->Open (Logs, &Board, BoardName, OPEN_CREATE, EFI_FILE_DIRECTORY);
  if (!EFI_ERROR (Status)) {
    Status = EFI_VOLUME_FULL;
    for (UINTN Index = 1; Index <= 9999; ++Index) {
      EFI_FILE_PROTOCOL *Existing;
      UnicodeSPrint (Name, sizeof (Name), L"CAP_%04u", (UINT32)Index);
      Status = Board->Open (Board, &Existing, Name, EFI_FILE_MODE_READ, 0);
      if (!EFI_ERROR (Status)) {
        Existing->Close (Existing);
        Status = EFI_VOLUME_FULL;
        continue;
      }
      if (Status != EFI_NOT_FOUND) break;
      Status = Board->Open (Board, &Capture, Name, OPEN_CREATE, EFI_FILE_DIRECTORY);
      if (!EFI_ERROR (Status)) *Number = Index;
      break;
    }
  }
  if (!EFI_ERROR (Status)) Status = Capture->Open (Capture, &Nvram, L"nvram", OPEN_CREATE, EFI_FILE_DIRECTORY);
  if (!EFI_ERROR (Status)) Status = CaptureFiles (Capture, Nvram, Caps, Tel, Slots, Session, Saved, Staged);
  if (Nvram != NULL) Status = CloseWritten (Nvram, Status);
  if (Capture != NULL) Status = CloseWritten (Capture, Status);
  if (Board != NULL) Status = CloseWritten (Board, Status);
  if (Logs != NULL) Status = CloseWritten (Logs, Status);
  Root->Close (Root);
  return Status;
}
