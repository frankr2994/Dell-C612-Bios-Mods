/** Read-only PCU, ME, link and integrated clock observations. */
#include "Probe.h"
#include <Library/IoLib.h>
#include <Protocol/PciIo.h>
#include <Protocol/SmbusHc.h>

STATIC EFI_STATUS RootRead32 (IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root, IN UINT32 Bus,
                              IN UINT32 Device, IN UINT32 Function, IN UINT32 Offset, OUT UINT32 *Value)
{
  return Root->Pci.Read (Root, EfiPciWidthUint32, EFI_PCI_ADDRESS (Bus, Device, Function, Offset), 1, Value);
}

STATIC BOOLEAN IsGrantleyFunction (IN UINT32 Id)
{
  return (BOOLEAN)((Id & 0xFFFF) == 0x8086 && (Id >> 24 == 0x2F || Id >> 24 == 0x6F));
}

STATIC VOID Pcu (EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root, UINT32 Bus, UINT32 Id, PROBE *Probe)
{
  UINT32 Index, Value, Low, High;
  EFI_STATUS Status;

  Line ("PCU segment=%u bus=%02x 1E.3=%08x", Root->SegmentNumber, Bus, Id);
  for (Index = 0; Index < 7; ++Index) {
    Status = RootRead32 (Root, Bus, 30, 3, 0x84 + Index * 4, &Value);
    if (EFI_ERROR (Status) || Value == MAX_UINT32) {
      Line ("  CAPID%u unavailable status=%r", Index, Status);
      continue;
    }
    Line ("  CAPID%u=%08x", Index, Value);
    if (Index == 4) {
      Line ("  CAPID4 bit8=%u bit28=%u physical_field=%u", (Value & BIT8) != 0,
            (Value & BIT28) != 0, (Value >> 6) & 7);
    }
  }
  if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 3, 0xA0, &Value))) {
    Line ("  PCU 1E.3+A0 raw=%08x", Value);
  }
#if V4_BOARD == 99
  if (Id == 0x6FC08086 && Probe->Signature == V4_SIGNATURE) {
    if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 1, 0, &Value)) && IsGrantleyFunction (Value) &&
        !EFI_ERROR (RootRead32 (Root, Bus, 30, 1, 0x94, &Value)) && Value != MAX_UINT32) {
      Line ("  PCU 1E.1+94 reset_cpl=%08x", Value);
    }
    if (!EFI_ERROR (RootRead32 (Root, Bus, 16, 7, 0, &Value)) && IsGrantleyFunction (Value) &&
        !EFI_ERROR (RootRead32 (Root, Bus, 16, 7, 0x68, &Value)) && Value != MAX_UINT32) {
      Line ("  PCU 10.7+68 scratch=%08x bits_3_2=%u", Value, (Value >> 2) & 3);
    }
  }
#endif
  if (EFI_ERROR (RootRead32 (Root, Bus, 30, 0, 0, &Value)) || !IsGrantleyFunction (Value) ||
      EFI_ERROR (RootRead32 (Root, Bus, 30, 0, 0xE8, &Low)) ||
      EFI_ERROR (RootRead32 (Root, Bus, 30, 0, 0xEC, &High)) ||
      (Low == MAX_UINT32 && High == MAX_UINT32)) {
    Line ("  PCU RAPL mirror unavailable");
    return;
  }
  Line ("  PCU RAPL mirror=%08x%08x", High, Low);
  for (Index = 0; Index < Probe->PackageCount; ++Index) {
    PACKAGE *Pkg = &Probe->Packages[Index];
    Line ("  CORRELATION candidate_pkg=%u msr300_bus_match=%u power_match=%u",
          Pkg->Id, Pkg->BusValid && Pkg->Bus == Bus,
          Pkg->PowerValid && Pkg->Power == (((UINT64)High << 32) | Low));
  }
}

STATIC VOID Chipset (EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root, PROBE *Probe)
{
  STATIC CONST UINT8 Offsets[] = {0x40, 0x48, 0x4C, 0x60, 0x64};
  STATIC CONST CHAR8 *Names[] = {"HFS", "GMES", "H_GS", "GS_SHDW1", "GS_SHDW2"};
  UINT32 Lpc, Me, Pm, Acpi, Value;
  UINTN Index;

  if (EFI_ERROR (RootRead32 (Root, 0, 31, 0, 0, &Lpc)) ||
      (Lpc != 0x8D478086 && Lpc != 0x8D448086 && Lpc != 0x8D488086)) {
    Line ("PCH missing or unsupported");
    return;
  }
  Line ("LPC id=%08x", Lpc);
  if (!EFI_ERROR (RootRead32 (Root, 0, 31, 0, 0x40, &Pm)) &&
      !EFI_ERROR (RootRead32 (Root, 0, 31, 0, 0x44, &Acpi))) {
    Line ("LPC PMBASE_raw=%08x ACPI_CNTL_raw=%08x", Pm, Acpi);
    if ((Acpi & BIT7) && Acpi != MAX_UINT32 && (Pm & 0xFF81) == 0x401) {
      Probe->PmBase = 0x400;
      Line ("LPC PMBASE=%04x watchdog=%08x", Probe->PmBase, IoRead32 (Probe->PmBase + 0x54));
    }
  }
  if (EFI_ERROR (RootRead32 (Root, 0, 22, 0, 0, &Me)) || Me != 0x8D3A8086) {
    Line ("MEI 00:16.0 absent, hidden or unsupported");
    return;
  }
  Probe->IccAllowed = (BOOLEAN)(Lpc == 0x8D478086 && Probe->PmBase == 0x400 &&
                               Probe->Signature == V4_SIGNATURE);
  Line ("MEI id=%08x", Me);
  for (Index = 0; Index < ARRAY_SIZE (Offsets); ++Index) {
    if (EFI_ERROR (RootRead32 (Root, 0, 22, 0, Offsets[Index], &Value)) || Value == MAX_UINT32) {
      Line ("ME %a unavailable", Names[Index]);
      continue;
    }
    Line ("ME %a=%08x offset=%02x", Names[Index], Value, Offsets[Index]);
    if (Offsets[Index] == 0x60) {
      Line ("ME shadow_ratio_code=%u", Value & 7);
    }
  }
}

STATIC VOID Links (VOID)
{
  EFI_HANDLE *Handles;
  UINTN Count, Index, Segment, Bus, Device, Function;
  EFI_PCI_IO_PROTOCOL *Pci;
  UINT32 Header[16];
  UINT32 Cap, Link, Max, Position, Step;
  EFI_STATUS Status;

  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    Line ("PCI devices unavailable %r", Status);
    return;
  }
  for (Index = 0; Index < Count; ++Index) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPciIoProtocolGuid, (VOID **)&Pci)) ||
        EFI_ERROR (Pci->GetLocation (Pci, &Segment, &Bus, &Device, &Function)) ||
        EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 0, 16, Header)) ||
        (Header[1] & BIT20) == 0 || ((Header[3] >> 16) & 0x7F) > 1) {
      continue;
    }
    Position = Header[13] & 0xFC;
    for (Step = 0; Step < 48 && Position >= 0x40 && Position <= 0xFC; ++Step) {
      if (EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, Position, 1, &Cap)) || Cap == MAX_UINT32) {
        break;
      }
      if ((Cap & 0xFF) == 0x10) {
        if (Position <= 0xEC &&
            !EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, Position + 12, 1, &Max)) &&
            !EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, Position + 16, 1, &Link))) {
          Line ("PCIE %04x:%02x:%02x.%u id=%08x class=%06x type=%u max=Gen%u/x%u link=Gen%u/x%u",
                (UINT32)Segment, (UINT32)Bus, (UINT32)Device, (UINT32)Function, Header[0], Header[2] >> 8,
                (Cap >> 20) & 15, Max & 15, (Max >> 4) & 63, (Link >> 16) & 15, (Link >> 20) & 63);
        }
        break;
      }
      Position = (Cap >> 8) & 0xFC;
    }
  }
  FreePool (Handles);
}

VOID ProbePlatform (PROBE *Probe)
{
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root;
  EFI_HANDLE *Handles;
  UINTN Count, Index;
  UINT32 Bus, Id, Found = 0;
  BOOLEAN Seen[256];
  BOOLEAN PchSeen = FALSE;
  EFI_STATUS Status;

  ZeroMem (Seen, sizeof (Seen));
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiPciRootBridgeIoProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) {
    Line ("PCI root unavailable %r", Status);
  } else {
    for (Index = 0; Index < Count; ++Index) {
      if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&Root)) ||
          Root->SegmentNumber != 0) {
        continue;
      }
      if (!PchSeen && !EFI_ERROR (RootRead32 (Root, 0, 31, 0, 0, &Id)) && (Id & 0xFFFF) == 0x8086) {
        Chipset (Root, Probe);
        PchSeen = TRUE;
      }
      for (Bus = 0; Bus <= 255; ++Bus) {
        if (!Seen[Bus] && !EFI_ERROR (RootRead32 (Root, Bus, 30, 3, 0, &Id)) && IsGrantleyFunction (Id)) {
          Seen[Bus] = TRUE;
          ++Found;
          Pcu (Root, Bus, Id, Probe);
        }
      }
    }
    FreePool (Handles);
  }
  Line ("PCI PCH_seen=%u PCU_candidates=%u", PchSeen, Found);
  Links ();
}

#if V4_BOARD == 99
// F23c ME 9.1 ICC protocol. No This argument. Only getter slots have callable types.
typedef struct {
  UINT32 Hertz;
  UINT32 SscMode;
  UINT8 SscPercent;
  UINT8 Padding[3];
  UINT32 Divider;
} CLOCK_SETTING;

typedef struct {
  UINT32 Minimum;
  UINT32 Maximum;
  UINT8 Change, Up, Center, Down, MaxSsc, Reserved;
  UINT16 Usage;
  UINT8 Halt;
  UINT8 Tail[15];
} CLOCK_RANGE;

typedef VOID (EFIAPI *GET_SETTING)(UINT8, CLOCK_SETTING *, UINT32 *);
typedef struct {
  VOID (EFIAPI *Info)(UINT16 *, UINT8 *, UINT32 *);
  VOID (EFIAPI *Id)(UINT32, UINT32 *, UINT32 *);
  VOID (EFIAPI *Range)(UINT8, CLOCK_RANGE *, UINT32 *);
  GET_SETTING Current;
  VOID *Reserved1;
  GET_SETTING Boot;
  VOID *Reserved2;
  GET_SETTING Default;
} ICC_PROTOCOL;

STATIC_ASSERT (sizeof (CLOCK_SETTING) == 16 && sizeof (CLOCK_RANGE) == 32, "ICC record ABI");
STATIC_ASSERT (OFFSET_OF (ICC_PROTOCOL, Boot) == 0x28 && OFFSET_OF (ICC_PROTOCOL, Default) == 0x38, "ICC getters");

STATIC VOID Setting (GET_SETTING Read, UINT8 Id, CONST CHAR8 *Kind)
{
  STATIC CONST CHAR8 *Ratio[] = {"5:5", "5:4", "5:3", "5:2"};
  CLOCK_SETTING Data = {0};
  UINT32 Code = MAX_UINT32;
  Read (Id, &Data, &Code);
  if (Code != 0) {
    Line ("ICC clock=%u %a status=%08x", Id, Kind, Code);
    return;
  }
  Line ("ICC clock=%u %a Hz=%u divider=%u ratio=%a ssc_mode=%u ssc_hundredths=%u",
        Id, Kind, Data.Hertz, Data.Divider, Data.Divider < 4 ? Ratio[Data.Divider] : "unknown",
        Data.SscMode, Data.SscPercent);
}

STATIC VOID QueryIcc (ICC_PROTOCOL *Icc)
{
  UINT32 Code = MAX_UINT32, Usage, Mask;
  UINT16 Version[4] = {0};
  UINT8 Count = 0, Id;
  CLOCK_RANGE Range;

  if (!Icc || !Icc->Info || !Icc->Id || !Icc->Range || !Icc->Current || !Icc->Boot || !Icc->Default) {
    Line ("ICC incomplete getter table");
    return;
  }
  Icc->Info (Version, &Count, &Code);
  Line ("ICC info=%08x version=%u.%u.%u.%u clocks=%u", Code, Version[0], Version[1], Version[2], Version[3], Count);
  if (Code || Version[0] != 9 || !Count || Count > 16) {
    return;
  }
  for (Usage = 0; Usage <= 13; ++Usage) {
    Code = MAX_UINT32;
    Mask = 0;
    Icc->Id (Usage, &Mask, &Code);
    Line ("ICC usage=%u mask=%08x status=%08x", Usage, Mask, Code);
  }
  for (Id = 0; Id < Count; ++Id) {
    Code = MAX_UINT32;
    ZeroMem (&Range, sizeof (Range));
    Icc->Range (Id, &Range, &Code);
    if (Code) {
      Line ("ICC clock=%u range_status=%08x", Id, Code);
      continue;
    }
    Line ("ICC clock=%u usage=%04x bclk=%u min_Hz=%u max_Hz=%u ssc_max=%u change=%u up=%u center=%u down=%u halt=%u",
          Id, Range.Usage, Range.Usage & 1, Range.Minimum, Range.Maximum, Range.MaxSsc,
          Range.Change, Range.Up, Range.Center, Range.Down, Range.Halt);
    Setting (Icc->Current, Id, "current");
    Setting (Icc->Boot, Id, "boot");
    Setting (Icc->Default, Id, "default");
  }
}
STATIC VOID ClockDevices (VOID)
{
  EFI_SMBUS_HC_PROTOCOL *Bus;
  EFI_SMBUS_DEVICE_ADDRESS Address = {0};
  UINTN Device, Size, Index;
  UINT8 Block[32];
  CHAR8 Text[97];
  EFI_STATUS Status = gBS->LocateProtocol (&gEfiSmbusHcProtocolGuid, NULL, (VOID **)&Bus);
  if (EFI_ERROR (Status)) {
    Line ("SMBus protocol unavailable %r", Status);
    return;
  }
  // Only command-zero block reads at the F23c clock provider's candidate addresses.
  for (Device = 0x69; Device <= 0x6F; ++Device) {
    Address.SmbusDeviceAddress = Device;
    Size = sizeof (Block);
    Status = Bus->Execute (Bus, Address, 0, EfiSmbusReadBlock, FALSE, &Size, Block);
    if (EFI_ERROR (Status) || !Size || Size > sizeof (Block)) {
      Line ("SMBus address=%02x status=%r bytes=%u", (UINT32)Device, Status, (UINT32)Size);
      continue;
    }
    for (Index = 0; Index < Size; ++Index) {
      AsciiSPrint (Text + 3*Index, 4, "%02x ", Block[Index]);
    }
    Line ("SMBus address=%02x clock_signature=%u block=%a", (UINT32)Device,
          Size >= 8 && (Block[0] & 0xBC) == 0x80 && (Block[3] & 0xFC) == 0xE0 && (Block[7] & 15) == 1, Text);
  }
}
#endif

VOID ProbeIcc (PROBE *Probe)
{
  EFI_GUID Guid = {0x8E8CBC58,0x834C,0x41E3,{0xB8,0xCA,0xF0,0x0C,0xCF,0x5A,0x71,0x7C}};
  VOID *Interface;
  EFI_STATUS Status = gBS->LocateProtocol (&Guid, NULL, &Interface);
  Line ("ICC protocol=%r F23c_getters=%u", Status, V4_BOARD == 99 && Probe->IccAllowed);
#if V4_BOARD == 99
  if (Probe->IccAllowed) {
    if (!EFI_ERROR (Status)) {
      QueryIcc (Interface);
    }
    Checkpoint ();
    ClockDevices ();
  }
#endif
}

#if V4_TEST && V4_BOARD == 99
STATIC VOID EFIAPI FixtureInfo (UINT16 *Version, UINT8 *Count, UINT32 *Code)
{
  Version[0] = 9;
  *Count = 2;
  *Code = 0;
}

STATIC VOID EFIAPI FixtureId (UINT32 Usage, UINT32 *Mask, UINT32 *Code)
{
  *Code = Usage == 0 ? 0 : 3;
  *Mask = Usage == 0 ? 2 : 0;
}

STATIC VOID EFIAPI FixtureRange (UINT8 Id, CLOCK_RANGE *Range, UINT32 *Code)
{
  *Code = Id == 1 ? 0 : 0x1D;
  Range->Minimum = 42857000;
  Range->Maximum = 540000000;
  Range->Usage = 7;
}

STATIC VOID EFIAPI FixtureCurrent (UINT8 Id, CLOCK_SETTING *Data, UINT32 *Code)
{
  Data->Hertz = 100000000;
  Data->Divider = 0;
  *Code = 0;
}

STATIC VOID EFIAPI FixtureBoot (UINT8 Id, CLOCK_SETTING *Data, UINT32 *Code)
{
  Data->Hertz = 125040000;
  Data->Divider = 1;
  *Code = 0;
}

VOID TestIcc (VOID)
{
  ICC_PROTOCOL Icc = {FixtureInfo, FixtureId, FixtureRange, FixtureCurrent,
                      NULL, FixtureBoot, NULL, FixtureCurrent};
  QueryIcc (&Icc);
}
#endif
