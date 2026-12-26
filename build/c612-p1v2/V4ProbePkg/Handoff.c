/** Stock X99-UD4P F23c retained PEI/DXE records. No firmware callbacks through the provider. */
#include "Probe.h"
#include <Guid/HobList.h>
#include <Library/DevicePathLib.h>
#include <Protocol/LoadedImage.h>

#if V4_BOARD == 99 || V4_TEST
STATIC EFI_GUID mClockHob = {0x9EBF6CC1,0xB7CD,0x4D6D,{0xAA,0xC9,0x66,0x57,0x55,0x18,0x3A,0x18}};

STATIC UINT32 Dword (CONST UINT8 *Data, UINTN Offset)
{
  return ReadUnaligned32 ((CONST UINT32 *)(Data + Offset));
}

STATIC EFI_STATUS FindClock (CONST UINT8 *List, UINTN Bound, CONST UINT8 **Clock)
{
  UINTN Offset = 0;
  UINTN Matches = 0;
  UINTN ClockLength = 0;
  CONST UINT8 *Candidate = NULL;

  *Clock = NULL;
  if (List == NULL || Bound < sizeof (EFI_HOB_HANDOFF_INFO_TABLE) ||
      ReadUnaligned16 ((CONST UINT16 *)List) != EFI_HOB_TYPE_HANDOFF ||
      ReadUnaligned16 ((CONST UINT16 *)(List + 2)) != sizeof (EFI_HOB_HANDOFF_INFO_TABLE)) {
    return EFI_COMPROMISED_DATA;
  }
  // F23c can retain a stale PHIT end pointer. Walk only within the memory map bound.
  while (Bound - Offset >= sizeof (EFI_HOB_GENERIC_HEADER)) {
    CONST UINT8 *Record = List + Offset;
    UINT16 Type = ReadUnaligned16 ((CONST UINT16 *)Record);
    UINT16 Length = ReadUnaligned16 ((CONST UINT16 *)(Record+2));
    if (Length < 8 || Length > Bound - Offset || (Length & 7) != 0) {
      return EFI_COMPROMISED_DATA;
    }
    if (Type == EFI_HOB_TYPE_END_OF_HOB_LIST) {
      if (Length != 8 || Matches > 1) {
        return EFI_COMPROMISED_DATA;
      }
      if (!Matches) {
        return EFI_NOT_FOUND;
      }
      if (ClockLength != 0x2400) {
        return EFI_BAD_BUFFER_SIZE;
      }
      *Clock = Candidate;
      return EFI_SUCCESS;
    }
    if (Type == EFI_HOB_TYPE_GUID_EXTENSION) {
      if (Length < sizeof (EFI_HOB_GUID_TYPE)) {
        return EFI_COMPROMISED_DATA;
      }
      if (CompareGuid ((CONST EFI_GUID *)(Record + 8), &mClockHob)) {
        Candidate = Record;
        ClockLength = Length;
        ++Matches;
      }
    }
    Offset += Length;
  }
  return EFI_COMPROMISED_DATA;
}

#if V4_BOARD == 99
// Record 0 and the separate nine clock words can both be refreshed by DXE.
// No provider callbacks, mailbox commands or inferred completion status.
STATIC VOID ReportPath (CONST UINT8 *Data, UINTN Size, BOOLEAN Dxe)
{
  CONST CHAR8 *Name = Dxe ? "PROVIDER" : "HOB";
  UINTN Cap = Dxe ? 0x7870 : 0x1C;
  UINTN Clk = Dxe ? 0x697C : 0x23D0;
  CONST UINT8 *P;
  CONST UINT8 *C;

  if (Size < Cap + 0x7F4 || Size < Clk + 36) {
    Line ("PATH_%a unavailable=short_mapping", Name);
    return;
  }
  P = Data + Cap;
  C = Data + Clk;
  Line ("OC_%a ce28_copy=%u bin_increment=%u flag_6368=%u flag_636A=%u voltage_mask=%08x "
        "last_64B4=%08x cmd02_slots=%08x,%08x,%08x,%08x",
        Name, P[0x6B6], P[0x691], P[0x690], P[0x692], Dword (P, 0x714),
        Dword (P, 0x7DC), Dword (P, 0x724), Dword (P, 0x73C),
        Dword (P, 0x754), Dword (P, 0x76C));
  Line ("GEAR_%a cap=%u gear=%u gear_ref=%u gear_scale=%u host=%u host_ref=%u host_scale=%u total=%u aux=%u,%u",
        Name, P[0x6BC], Dword (C, 0), Dword (C, 4), Dword (C, 8),
        Dword (C, 12), Dword (C, 20), Dword (C, 16), Dword (C, 24),
        Dword (C, 28), Dword (C, 32));
  if (Dxe) {
    Line ("CLOCK_INPUT_PROVIDER raw_696C=%u raw_6970=%u raw_6974=%u raw_6978=%u",
          Dword (Data, 0x696C), Dword (Data, 0x6970), Dword (Data, 0x6974), Dword (Data, 0x6978));
  }
}
#endif

STATIC VOID ReportClock (PROBE *Probe, CONST UINT8 *Hob)
{
  UINT32 Index;
  UINT32 Flags = Dword (Hob, 0x23CC);
  UINT32 Rows = Dword (Hob, 0x1C + 0x6244 - 0x5CD8);
  UINT32 Compared = 0;
  UINT32 Differences = 0;

  Line ("HOB F23c bytes=2400 retained=1 rows=%u flags=%08x ramp_bit11=%u stage=%08x ancillary=%08x",
        Rows, Flags, (Flags >> 11) & 1, Dword (Hob, 0x23F4), Dword (Hob, 0x23F8));
  Line ("HOB clock_flags=%02x reject=%u base_cap=%u gear_cap=%u ce28_copy=%u raw_64B4=%08x reset_field=%02x",
        Hob[0x6C8], Hob[0x6C9], Hob[0x6D7], Hob[0x6D8], Hob[0x6D2],
        Dword (Hob, 0x1C + 0x64B4 - 0x5CD8), Hob[0xDBC]);
  Line ("HOB CPU ratio min=%u max=%u source=%u working=%u",
        Dword (Hob, 0x20), Dword (Hob, 0x24), Dword (Hob, 0x30), Dword (Hob, 0xDD4));
#if V4_BOARD == 99
  ReportPath (Hob, 0x2400, FALSE);
  // F23c PEI and DXE copy record 0xA to/from HOB + 0x222C.
  Line ("IDLE_HOB record_A_19D=%02x", Hob[0x222C + 0x19D]);
  Line ("RATIO_HOB raw_6368=%02x raw_6386=%02x raw_63E4=%08x raw_64C4=%08x",
        Hob[0x1C + 0x6368 - 0x5CD8], Hob[0x1C + 0x6386 - 0x5CD8],
        Dword (Hob, 0x1C + 0x63E4 - 0x5CD8), Dword (Hob, 0x1C + 0x64C4 - 0x5CD8));
#endif
  for (Index = 0; Index < RATIO_ROWS; ++Index) {
    UINT32 Displacement = 0x60 + 0x18 * Index;
    CONST UINT8 *Cap = Hob + 0x1C + Displacement;
    CONST UINT8 *Working = Hob + 0xDC0 + Displacement;
    UINT32 Source = Dword (Cap, 0x14);
    UINT8 Actual = 0;
    BOOLEAN Valid = (BOOLEAN)(Probe->PackageCount == 1 && Probe->Packages[0].Disagreements == 0 &&
                     RatioForCount (&Probe->Packages[0], Index + 1, &Actual));
    if (Valid && Index < Rows && Rows <= RATIO_ROWS) {
      ++Compared;
      Differences += Source != Actual;
    }
    Line ("HOB_ROW count=%u cap_offset=%04x flags=%08x min=%u max=%u fieldC=%08x step=%u source=%u "
          "work_offset=%04x work_flags=%08x working=%u msr_valid=%u msr_ratio=%u",
          Index + 1, 0x1C + Displacement, Dword (Cap, 0), Dword (Cap, 4), Dword (Cap, 8),
          Dword (Cap, 12), Dword (Cap, 16), Source, 0xDC0 + Displacement + 20,
          Dword (Working, 0), Dword (Working, 20), Valid, Actual);
  }
  Line ("HOB_COMPARE rows=%u differences=%u scope=source_vs_msr", Compared, Differences);
}
#endif

#if V4_BOARD == 99
// F23c uses two adjacent 24-entry arrays. A slot is neither an APIC ID
// nor an active-core count. Only read the indexed dwords, never the mailbox.
#define SLOT_COUNT 24
#define SLOT_STRIDE 0x18
typedef struct {
  BOOLEAN Valid;
  UINT8 Flags;
  UINT8 Branch;
  UINT8 Marker;
  UINT32 Response[SLOT_COUNT];
  UINT32 Working[SLOT_COUNT];
} SLOT_SNAPSHOT;

STATIC VOID CaptureSlots (SLOT_SNAPSHOT *Out, CONST UINT8 *Data, UINTN Extent, BOOLEAN Dxe)
{
  CONST CHAR8 *Name = Dxe ? "PROVIDER" : "HOB";
  UINTN Policy = Dxe ? 0x7F1C : 0x06C8;
  UINTN Response = Dxe ? 0x7B24 : 0x02D0;
  UINTN Working = Dxe ? 0xC96C : 0x1074;
  UINT32 Index, Nonzero = 0;

  Out->Valid = FALSE;
  // The last working dword is the highest address used by this decoder.
  if (Data == NULL || Extent < Working + (SLOT_COUNT - 1) * SLOT_STRIDE + sizeof (UINT32)) {
    Line ("SLOTS_%a unavailable=short_mapping", Name);
    return;
  }
  Out->Flags = Data[Policy];
  Out->Branch = Data[Policy + 2];
  Out->Marker = Data[Dxe ? 0x8061 : 0x080D];
  for (Index = 0; Index < SLOT_COUNT; ++Index) {
    Out->Response[Index] = Dword (Data, Response + SLOT_STRIDE * Index);
    Out->Working[Index] = Dword (Data, Working + SLOT_STRIDE * Index);
    Nonzero += Out->Working[Index] != 0;
  }
  Out->Valid = TRUE;
  Line ("SLOTS_%a flags=%02x branch=%02x marker=%02x slots=%u nonzero_working=%u",
        Name, Out->Flags, Out->Branch, Out->Marker, SLOT_COUNT, Nonzero);
  for (Index = 0; Index < SLOT_COUNT; ++Index) {
    Line ("SLOT_%a index=%u response_raw=%08x working_raw=%08x working_low=%u",
          Name, Index, Out->Response[Index], Out->Working[Index], Out->Working[Index] & 0xFF);
  }
}

STATIC VOID CompareSlots (CONST SLOT_SNAPSHOT *Hob, CONST SLOT_SNAPSHOT *Dxe)
{
  UINT32 Index, Responses = 0, Working = 0;

  if (!Hob->Valid || !Dxe->Valid) {
    Line ("SLOTS_COMPARE unavailable=missing_copy hob_valid=%u provider_valid=%u", Hob->Valid, Dxe->Valid);
    return;
  }
  for (Index = 0; Index < SLOT_COUNT; ++Index) {
    Responses += Hob->Response[Index] != Dxe->Response[Index];
    Working += Hob->Working[Index] != Dxe->Working[Index];
  }
  Line ("SLOTS_COMPARE flags_diff=%u branch_diff=%u marker_diff=%u response_diffs=%u working_diffs=%u",
        Hob->Flags != Dxe->Flags, Hob->Branch != Dxe->Branch, Hob->Marker != Dxe->Marker, Responses, Working);
}

STATIC UINTN DataExtent (CONST VOID *Address)
{
  UINTN Size = 0, Key, Stride = 0, Offset, Extent = 0;
  UINT32 Version;
  EFI_MEMORY_DESCRIPTOR *Map;
  EFI_STATUS Status;
  UINTN Start = (UINTN)Address;

  if (Address == NULL ||
      gBS->GetMemoryMap (&Size, NULL, &Key, &Stride, &Version) != EFI_BUFFER_TOO_SMALL ||
      Size > SIZE_1MB || Stride < sizeof (*Map) || Stride > 4096) {
    return 0;
  }
  Size += 8 * Stride;
  Map = AllocatePool (Size);
  if (Map == NULL) {
    return 0;
  }
  Status = gBS->GetMemoryMap (&Size, Map, &Key, &Stride, &Version);
  if (!EFI_ERROR (Status) && Stride >= sizeof (*Map)) {
    for (Offset = 0; Offset + Stride <= Size; Offset += Stride) {
      EFI_MEMORY_DESCRIPTOR *Entry = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Offset);
      UINT64 Distance, Bytes;
      if (Entry->Type != EfiBootServicesData && Entry->Type != EfiRuntimeServicesData &&
          Entry->Type != EfiLoaderData && Entry->Type != EfiACPIReclaimMemory &&
          Entry->Type != EfiACPIMemoryNVS) {
        continue;
      }
      if (Start < Entry->PhysicalStart || Entry->NumberOfPages > MAX_UINT64 / EFI_PAGE_SIZE ||
          (Entry->Attribute & EFI_MEMORY_RP) != 0) {
        continue;
      }
      Distance = Start - Entry->PhysicalStart;
      Bytes = Entry->NumberOfPages * EFI_PAGE_SIZE;
      if (Distance < Bytes) {
        Extent = (UINTN)MIN (Bytes - Distance, SIZE_16MB);
        break;
      }
    }
  }
  FreePool (Map);
  return Extent;
}

// The callback and writer fingerprints are the verified F23c ClockProbe anchors.
STATIC BOOLEAN ProviderImage (EFI_LOADED_IMAGE_PROTOCOL *Image)
{
  STATIC CONST UINT8 RecordA[] = {0x48,0x81,0xC2,0xAC,0xF0,0,0,0x41,0xB8,0xA0,1,0,0,0xEB,0x1C};
  STATIC CONST EFI_GUID File = {0x8835D63E,0x7F59,0x485A,{0x99,0xB8,0x18,0xD6,0xC7,0x0E,0x8F,0xF5}};
  STATIC CONST UINT8 Gear[] = {0xB9,0x94,1,0,0,0xE8,0x32,0x74,0,0,0xA9,0,0,0x0E,0,0x74,8};
  STATIC CONST UINT8 Dispatch[] = {0x8B,2,0x89,0x81,0x60,0xF2,0,0,0x48,0x8B,0x52,0x10,0xE9,0x33,0xB0,0xFF,0xFF};
  EFI_DEVICE_PATH_PROTOCOL *Path = Image->FilePath;
  CONST UINT8 *Base = Image->ImageBase;
  if (!Base || Image->ImageSize < 0x26505 || !Path || !IsDevicePathValid (Path, 1024)) {
    return FALSE;
  }
  for (; !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
    if (DevicePathType (Path) == MEDIA_DEVICE_PATH && DevicePathSubType (Path) == MEDIA_PIWG_FW_FILE_DP &&
        DevicePathNodeLength (Path) == 20 && CompareGuid ((EFI_GUID *)((UINT8 *)Path + 4), &File)) {
      return (BOOLEAN)(CompareMem (Base + 0x22B24, Gear, sizeof (Gear)) == 0 &&
        CompareMem (Base + 0x216CF, RecordA, sizeof (RecordA)) == 0 &&
        CompareMem (Base + 0x264F4, Dispatch, sizeof (Dispatch)) == 0 &&
        ReadUnaligned64 ((CONST UINT64 *)(Base + 0xD9F8)) == (UINTN)Base + 0xD500 &&
        ReadUnaligned64 ((CONST UINT64 *)(Base + 0xD500)) == (UINTN)Base + 0x11E74);
    }
  }
  return FALSE;
}

STATIC VOID ReportIdleProvider (CONST UINT8 *Context, UINTN Extent)
{
  // Require the complete 0x1A0-byte record. Never call the vendor interface.
  if (Extent < 0xF0AC + 0x1A0) {
    Line ("IDLE_PROVIDER unavailable=short_mapping");
    return;
  }
  Line ("IDLE_PROVIDER record_A_19D=%02x", Context[0xF0AC + 0x19D]);
}

STATIC VOID Provider (SLOT_SNAPSHOT *Slots)
{
  EFI_GUID Guid = {0xF2BB8606,0x47E2,0x4B26,{0x86,0xF7,0x3E,0xEE,0xD2,0x5A,0x7F,0x47}};
  EFI_HANDLE *Handles;
  EFI_LOADED_IMAGE_PROTOCOL *Image;
  UINT8 *Context;
  UINTN Count, Index, Extent, Base = 0, Matches = 0;
  EFI_STATUS Status;

  Status = gBS->LocateProtocol (&Guid, NULL, (VOID **)&Context);
  Extent = EFI_ERROR (Status) ? 0 : DataExtent (Context);
  if (Extent < 0x7F2D) {
    Line ("PROVIDER skipped status=%r or unmapped context", Status);
    return;
  }
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiLoadedImageProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    Line ("PROVIDER images unavailable %r", Status);
    return;
  }
  for (Index = 0; Index < Count; ++Index) {
    if (!EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiLoadedImageProtocolGuid, (VOID **)&Image)) &&
        ProviderImage (Image)) {
      Base = (UINTN)Image->ImageBase;
      ++Matches;
    }
  }
  FreePool (Handles);
  if (Matches != 1 || ReadUnaligned64 ((CONST UINT64 *)Context) != Base + 0xEB04 ||
      !CompareGuid ((EFI_GUID *)(Context + 8), &Guid) ||
      ReadUnaligned64 ((CONST UINT64 *)(Context + 0x280)) != Base + 0x264F4) {
    Line ("PROVIDER unverified matches=%u", (UINT32)Matches);
    return;
  }
  Line ("PROVIDER reject=%u base_cap=%u gear_cap=%u marker0=%08x address0=%02x marker1=%08x address1=%02x",
        Context[0x7F1D], Context[0x7F2B], Context[0x7F2C], Dword (Context, 0x6954), Context[0x6958],
        Dword (Context, 0x695C), Context[0x6960]);
  ReportIdleProvider (Context, Extent);
  ReportPath (Context, Extent, TRUE);
  CaptureSlots (Slots, Context, Extent, TRUE);
}
#endif

VOID ProbeHandoff (PROBE *Probe)
{
#if V4_BOARD == 99
  CONST UINT8 *List = NULL;
  CONST UINT8 *Clock;
  SLOT_SNAPSHOT Hob, Dxe;
  UINTN Index, Bound;
  EFI_STATUS Status;

  Hob.Valid = FALSE;
  Dxe.Valid = FALSE;
  for (Index = 0; Index < gST->NumberOfTableEntries; ++Index) {
    if (CompareGuid (&gST->ConfigurationTable[Index].VendorGuid, &gEfiHobListGuid)) {
      List = gST->ConfigurationTable[Index].VendorTable;
      break;
    }
  }
  Bound = DataExtent (List);
  Status = FindClock (List, Bound, &Clock);
  Line ("HOB scan=%r mapped_bytes=%u", Status, (UINT32)Bound);
  if (!EFI_ERROR (Status)) {
    Line ("HOB boot_mode=%08x", Dword (List, 12));
    ReportClock (Probe, Clock);
    CaptureSlots (&Hob, Clock, 0x2400, FALSE);
  }
  Provider (&Dxe);
  CompareSlots (&Hob, &Dxe);
#else
  Line ("HOB F23c decoding skipped for Dell A34");
#endif
}

#if V4_TEST
VOID TestHandoff (PROBE *Probe)
{
  STATIC UINT8 Data[56 + 2*0x2400 + 8];
  UINT8 *Record = Data + 56;
  CONST UINT8 *Found;
  UINT32 Index;
  UINTN Size = 56 + 0x2400 + 8;
  EFI_STATUS Status;

  Data[0] = EFI_HOB_TYPE_HANDOFF;
  Data[2] = 56;
  Record[0] = EFI_HOB_TYPE_GUID_EXTENSION;
  Record[3] = 0x24;
  CopyMem (Record+8, &mClockHob, sizeof (mClockHob));
  Record[0x6C9] = Record[0x6D7] = 1;
  Record[0x23CD] = 8;
#if V4_BOARD == 99
  Record[0x23C9] = 1;
  Record[0x6AC] = 2;
  Record[0x6CA] = 3;
  Record[0x728] = 4;
  Record[0x808] = 5;
  Record[0x6D2] = 1;
  Record[0x730] = 0x11;
  Record[0x740] = 36;
  Record[0x758] = 28;
  Record[0x770] = 25;
  Record[0x788] = 19;
  WriteUnaligned32 ((UINT32 *)(Record + 0x23D0), 10000);
  WriteUnaligned32 ((UINT32 *)(Record + 0x23D4), 10000);
  WriteUnaligned32 ((UINT32 *)(Record + 0x23DC), 12500);
  WriteUnaligned32 ((UINT32 *)(Record + 0x23E4), 10000);
  WriteUnaligned32 ((UINT32 *)(Record + 0x23E8), 12500);
  {
    STATIC UINT8 MockContext[0xF24C];
    MockContext[0x7F2C] = 1;
    MockContext[0x7F01] = 3;
    WriteUnaligned32 ((UINT32 *)(MockContext + 0x697C), 12500);
    WriteUnaligned32 ((UINT32 *)(MockContext + 0x6988), 10000);
    ReportPath (MockContext, 0x8063, TRUE);
    ReportPath (MockContext, sizeof (MockContext), TRUE);
    MockContext[0xF249] = 6;
    ReportIdleProvider (MockContext, sizeof (MockContext) - 1);
    ReportIdleProvider (MockContext, sizeof (MockContext));
  }
#endif
  Record[0x1C + 0x6244 - 0x5CD8] = 16;
  for (Index = 0; Index < 16; ++Index) {
    UINT32 Disp = 0x60 + Index * 24;
    UINT8 Value = 0;
    if (Probe->PackageCount) {
      RatioForCount (&Probe->Packages[0], Index + 1, &Value);
    }
    Record[0x1C + Disp + 8] = 36;
    Record[0x1C + Disp + 20] = Value;
    Record[0xDC0 + Disp + 20] = Index == 2 ? 35 : Value;
  }
  Record[0x2400] = Record[0x2401] = 0xFF;
  Record[0x2402] = 8;
  Status = FindClock (Data, Size, &Found);
  if (!EFI_ERROR (Status)) {
    ReportClock (Probe, Found);
#if V4_BOARD == 99
    {
      STATIC UINT8 Context[0xCB98];
      SLOT_SNAPSHOT Hob, Dxe;
      Record[0x6C8] = 0x1A;
      Record[0x80D] = 1;
      Context[0x7F1C] = 0x1A;
      Context[0x7F1E] = 3;
      Record[0x2D0] = Context[0x7B24] = 36;
      Record[0x1074 + 15*0x18] = 31;
      Context[0xC96C + 15*0x18] = 32;
      Record[0x2D0 + 23*0x18] = 30;
      WriteUnaligned32 ((UINT32 *)(Context + 0xCB94), 0x1234001F);
      CaptureSlots (&Hob, Found, 0x2400, FALSE);
      CaptureSlots (&Dxe, Context, sizeof (Context) - 1, TRUE);
      CompareSlots (&Hob, &Dxe);
      CaptureSlots (&Dxe, Context, sizeof (Context), TRUE);
      CompareSlots (&Hob, &Dxe);
    }
#endif
  }
  Line ("FIXTURE HOB truncated_rejected=%u", EFI_ERROR (FindClock (Data, Size - 1, &Found)));
  CopyMem (Record + 0x2400, Record, 0x2408);
  Line ("FIXTURE HOB duplicate_rejected=%u", EFI_ERROR (FindClock (Data, sizeof (Data), &Found)));
  Record[3] = 0;
  Line ("FIXTURE HOB zero_length_rejected=%u", EFI_ERROR (FindClock (Data, Size, &Found)));
}
#endif
