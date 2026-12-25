/** A34 setup snapshots. No firmware setters or variable enumeration. */
#include "Probe.h"
#include <Guid/ImageAuthentication.h>
#include <Guid/GlobalVariable.h>
#include <C612ModConfig.h>

typedef struct {
  CHAR16 *Name;
  EFI_GUID Guid;
  UINTN Size;
  UINTN First;
  UINTN End;
} AUX_STORE;

#include "Stores.h"

STATIC EFI_GUID mSetupGuid = {0xEC87D643,0xEBA4,0x4BB5,{0xA1,0xE5,0x3F,0x3E,0x36,0xB2,0x0D,0xA9}};
STATIC EFI_GUID mSlotGuid = {0xE380280C,0x4C35,0x4AA3,{0xB9,0x61,0x7A,0xE4,0x89,0xA2,0xB9,0x26}};
STATIC EFI_GUID mModGuid = C612_MOD_CONFIG_GUID_INIT;

STATIC EFI_STATUS Backup (EFI_FILE_PROTOCOL *Dir, CHAR16 *Name, CONST UINT8 *Bytes, UINTN Size)
{
  EFI_FILE_PROTOCOL *File;
  EFI_STATUS Status, Close;
  UINTN Count = Size;
  UINT32 Crc;
  UINT8 *Check;

  Status = Dir->Open (Dir, &File, Name, EFI_FILE_MODE_READ, 0);
  if (!EFI_ERROR (Status)) {
    File->Close (File);
    return EFI_ACCESS_DENIED;
  }
  if (Status != EFI_NOT_FOUND) return Status;
  Status = Dir->Open (Dir, &File, Name, EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
  if (EFI_ERROR (Status)) return Status;
  Status = File->Write (File, &Count, (VOID *)Bytes);
  if (!EFI_ERROR (Status) && Count != Size) Status = EFI_DEVICE_ERROR;
  if (!EFI_ERROR (Status)) Status = File->Flush (File);
  Close = File->Close (File);
  if (EFI_ERROR (Status)) return Status;
  if (EFI_ERROR (Close)) return Close;

  Check = AllocatePool (Size + 1);
  if (!Check) return EFI_OUT_OF_RESOURCES;
  Status = Dir->Open (Dir, &File, Name, EFI_FILE_MODE_READ, 0);
  if (!EFI_ERROR (Status)) {
    Count = Size + 1;
    Status = File->Read (File, &Count, Check);
    Close = File->Close (File);
    if (!EFI_ERROR (Status) && (Count != Size || CompareMem (Bytes, Check, Size) != 0))
      Status = EFI_CRC_ERROR;
    if (!EFI_ERROR (Status)) Status = Close;
  }
  ZeroMem (Check, Size + 1);
  FreePool (Check);
  if (!EFI_ERROR (Status)) {
    Status = gBS->CalculateCrc32 ((VOID *)Bytes, Size, &Crc);
    if (!EFI_ERROR (Status))
      Line ("BACKUP %s bytes=%u crc32=%08x verified=1", Name, (UINT32)Size, Crc);
  }
  return Status;
}

// Exact sizes only. For AMITSESetup expose just Quiet Boot, never the rest of the store.
STATIC BOOLEAN Aux (CHAR16 *Name, EFI_GUID *Guid, UINT8 *Data, UINTN Expected)
{
  UINTN Length = Expected;
  UINT32 Attributes = 0;
  EFI_STATUS Status = gRT->GetVariable (Name, Guid, &Attributes, &Length, Data);
  BOOLEAN Valid = (BOOLEAN)(Status == EFI_SUCCESS && Length == Expected);
  Line ("AUX %s status=%r size=%u expected=%u attributes=%08x valid=%u", Name, Status,
        (UINT32)Length, (UINT32)Expected, Attributes, Valid);
  return Valid;
}

STATIC BOOLEAN ContainsLabel (CONST UINT8 *Data, UINTN Size, CONST CHAR8 *Label)
{
  UINTN Length = AsciiStrLen (Label);
  for (UINTN I = 0; I + Length <= Size; ++I)
    if (Data[I] == (UINT8)Label[0] && CompareMem (Data + I, Label, Length) == 0) return TRUE;
  return FALSE;
}

// Report presence indicators only. Never copy the enrolled keys to the USB.
STATIC VOID TrustSummary (CHAR16 *Name, EFI_GUID *Guid)
{
  UINTN Size = 0, N, Offset = 0, Hashes = 0;
  UINT8 *Data;
  EFI_STATUS Status = gRT->GetVariable (Name, Guid, NULL, &Size, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL || Size == 0 || Size > SIZE_256KB) {
    Line ("TRUST %s unavailable status=%r size=%u", Name, Status, (UINT32)Size);
    return;
  }
  Data = AllocatePool (Size);
  if (Data == NULL) {
    Line ("TRUST %s allocation failed", Name);
    return;
  }
  N = Size;
  Status = gRT->GetVariable (Name, Guid, NULL, &N, Data);
  if (!EFI_ERROR (Status) && N == Size) {
    while (Size - Offset >= sizeof (EFI_SIGNATURE_LIST)) {
      EFI_SIGNATURE_LIST List;
      UINTN Payload;
      CopyMem (&List, Data + Offset, sizeof (List));
      if (List.SignatureListSize > Size - Offset || List.SignatureListSize < sizeof (List) ||
          List.SignatureHeaderSize > List.SignatureListSize - sizeof (List) ||
          List.SignatureSize <= sizeof (EFI_GUID)) break;
      Payload = List.SignatureListSize - sizeof (List) - List.SignatureHeaderSize;
      if (Payload % List.SignatureSize != 0) break;
      if (CompareGuid (&List.SignatureType, &gEfiCertSha256Guid) && List.SignatureSize == 48)
        Hashes += Payload / 48;
      Offset += List.SignatureListSize;
    }
    Line ("TRUST %s bytes=%u lists_valid=%u sha256_entries=%u label_2011=%u label_2023=%u ami_test_label=%u",
          Name, (UINT32)Size, Offset == Size, (UINT32)Hashes,
          ContainsLabel (Data, Size, "CA 2011") || ContainsLabel (Data, Size, "PCA 2011"),
          ContainsLabel (Data, Size, "CA 2023"), ContainsLabel (Data, Size, "AMI Test PK"));
  } else {
    Line ("TRUST %s read failed status=%r", Name, Status);
  }
  ZeroMem (Data, Size);
  FreePool (Data);
}

EFI_STATUS SaveStores (PROBE *Probe, EFI_FILE_PROTOCOL *Dir)
{
  UINT8 Buf[0xA2A];
  UINTN I, J;
  EFI_STATUS Status;
  if (!Probe->Layout || (!Probe->Native && !(V4_TEST && Probe->Tcg))) return EFI_UNSUPPORTED;
  Status = Backup (Dir, L"Setup.bin", Probe->Setup, sizeof (Probe->Setup));
  if (EFI_ERROR (Status)) return Status;
  Status = Backup (Dir, L"IntelSetup.bin", Probe->Intel, sizeof (Probe->Intel));
  if (EFI_ERROR (Status)) return Status;
  Line ("A34 Above4G=%u SetupPrep_UI=%u UEFI=%u CSM_policy=%u legacy_rom=%u",
        Probe->Setup[0x2A], Probe->Setup[0x70], Probe->Setup[0xDB],
        Probe->Setup[0x54], Probe->Setup[0x25C]);
  Line ("A34 IntelSetup 1271=%u lock_disabled=%u OC_14B3=%u splits_534_52C_530=%u,%u,%u",
        Probe->Intel[0x1271], Probe->Intel[0x1271] == 1, Probe->Intel[0x14B3],
        Probe->Intel[0x534], Probe->Intel[0x52C], Probe->Intel[0x530]);
  if (Aux (L"BifurcationData", &mSetupGuid, Buf, sizeof (Buf))) {
    Line ("BifurcationData version=%u", Buf[0]);
    if (Buf[0] == 2) {
      Status = Backup (Dir, L"BifurcationData.bin", Buf, sizeof (Buf));
      if (EFI_ERROR (Status)) return Status;
    }
  }
  if (Aux (L"SLOTS DATA", &mSlotGuid, Buf, 12)) {
    for (I = 0; I < 6; ++I)
      Line ("SLOTS DATA slot=%u usage=%u downstream=%02x", (UINT32)I + 1, Buf[I], Buf[6+I]);
  }
  STATIC_ASSERT (sizeof (C612_MOD_CONFIG) == 240, "Check host decoder wire size");
  if (Aux (C612_MOD_CONFIG_NAME, &mModGuid, Buf, sizeof (C612_MOD_CONFIG))) {
    Status = Backup (Dir, L"ModConfig.bin", Buf, sizeof (C612_MOD_CONFIG));
    if (EFI_ERROR (Status)) return Status;
  }
  for (I = 0; I < ARRAY_SIZE (mAux); ++I) {
    AUX_STORE *S = &mAux[I];
    if (S->Size > sizeof (Buf) || S->End > S->Size) return EFI_BAD_BUFFER_SIZE;
    if (Aux (S->Name, &S->Guid, Buf, S->Size)) {
      for (J = S->First; J < S->End; ++J)
        Line ("FIELD %s offset=%u byte=%02x", S->Name, (UINT32)J, Buf[J]);
    }
  }
  ZeroMem (Buf, sizeof (Buf));
  TrustSummary (L"PK", &gEfiGlobalVariableGuid);
  TrustSummary (L"KEK", &gEfiGlobalVariableGuid);
  TrustSummary (L"db", &gEfiImageSecurityDatabaseGuid);
  TrustSummary (L"dbx", &gEfiImageSecurityDatabaseGuid);
  return EFI_SUCCESS;
}
