#define C612_BOARD_PROFILE_DEFINE_TABLES
#include "Probe.h"
#include <IndustryStandard/Acpi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Protocol/PciRootBridgeIo.h>
#include <NvmeOwner.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SmbusHc.h>

typedef struct {
  UINT32 PackageId;
  UINT64 PowerLimit;
  BOOLEAN Valid;
} C612_PCU_SAMPLE;

STATIC BOOLEAN Read32 (IN EFI_PCI_IO_PROTOCOL *Pci, IN UINT32 Offset, OUT UINT32 *Value)
{
  return (BOOLEAN)!EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, Offset, 1, Value));
}

STATIC VOID PcieCapabilities (IN EFI_PCI_IO_PROTOCOL *Pci, IN CONST UINT32 *Header)
{
  UINT32 Position = Header[13] & 0xFC;
  UINT32 Cap;
  UINT32 Link;
  UINT32 Next;
  UINT32 Type;
  UINTN Count;
  BOOLEAN Pcie = FALSE;

  if ((Header[1] & BIT20) == 0 || ((Header[3] >> 16) & 0x7F) > 1) {
    return;
  }
  for (Count = 0; Count < 48 && Position >= 0x40 && Position <= 0xFC; ++Count) {
    if (!Read32 (Pci, Position, &Cap) || Cap == MAX_UINT32) {
      break;
    }
    if ((Cap & 0xFF) == 0x10) {
      Pcie = TRUE;
      if (Position <= 0xEC && Read32 (Pci, Position + 0x10, &Link)) {
        Line ("  PCIe port_type=%u negotiated Gen%u x%u",
              (Cap >> 20) & 15, (Link >> 16) & 15, (Link >> 20) & 63);
      }
      break;
    }
    Next = (Cap >> 8) & 0xFC;
    if (Next == Position) {
      break;
    }
    Position = Next;
  }
  if (!Pcie) {
    return;
  }
  Position = 0x100;
  for (Count = 0; Count < 960 && Position >= 0x100 && Position <= 0xFFC; ++Count) {
    if (!Read32 (Pci, Position, &Cap) || Cap == 0 || Cap == MAX_UINT32) {
      break;
    }
    Type = Cap & 0xFFFF;
    if (Type == 0x15 || Type == 0x10) {
      Line ("  %a extcap=%04x offset=%03x", Type == 0x15 ? "ReBAR" : "SR-IOV", Type, Position);
    }
    if (Type == 0x15 && Position <= 0xFF4) {
      UINT32 Capability, Control, Entries = 1;
      for (UINT32 N = 0; N < Entries && Position + 8 * N <= 0xFF4; ++N) {
        if (!Read32 (Pci, Position + 4 + N * 8, &Capability) ||
            !Read32 (Pci, Position + 8 + N * 8, &Control) ||
            Capability == MAX_UINT32 || Control == MAX_UINT32) break;
        if (!N) Entries = MIN ((Control >> 5) & 7, 6U);
        Line ("  ReBAR bar=%u cap=%08x control=%08x current_code=%u",
              Control & 7, Capability, Control, (Control >> 8) & 0x3F);
      }
    }
    Next = (Cap >> 20) & 0xFFC;
    if (Next <= Position) {
      break;
    }
    Position = Next;
  }
}

STATIC EFI_STATUS RootRead32 (IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root, IN UINT32 Bus,
                              IN UINT32 Device, IN UINT32 Function, IN UINT32 Offset, OUT UINT32 *Value)
{
  return Root->Pci.Read (Root, EfiPciWidthUint32, EFI_PCI_ADDRESS (Bus, Device, Function, Offset), 1, Value);
}

STATIC BOOLEAN ValidAcpiTable (IN CONST EFI_ACPI_DESCRIPTION_HEADER *Table)
{
  return (BOOLEAN)(Table != NULL && Table->Length >= sizeof (*Table) &&
    Table->Length <= SIZE_1MB && CalculateSum8 ((CONST UINT8 *)Table, Table->Length) == 0);
}

STATIC CONST EFI_ACPI_DESCRIPTION_HEADER *FindXsdt (VOID)
{
  CONST EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER *Rsdp = NULL;
  CONST EFI_ACPI_DESCRIPTION_HEADER *Xsdt;
  UINTN Index;

  for (Index = 0; Index < gST->NumberOfTableEntries; ++Index) {
    if (CompareGuid (&gST->ConfigurationTable[Index].VendorGuid, &gEfiAcpi20TableGuid)) {
      Rsdp = gST->ConfigurationTable[Index].VendorTable;
      break;
    }
  }
  if (Rsdp == NULL || Rsdp->Signature != EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER_SIGNATURE ||
      Rsdp->Revision < 2 || Rsdp->Length != sizeof (*Rsdp) ||
      CalculateSum8 ((CONST UINT8 *)Rsdp, sizeof (*Rsdp)) != 0) {
    return NULL;
  }
  Xsdt = (CONST EFI_ACPI_DESCRIPTION_HEADER *)(UINTN)Rsdp->XsdtAddress;
  if (!ValidAcpiTable (Xsdt) || Xsdt->Signature != SIGNATURE_32 ('X', 'S', 'D', 'T')) {
    return NULL;
  }
  return Xsdt;
}

STATIC VOID ReportAcpiTables (VOID)
{
  CONST EFI_ACPI_DESCRIPTION_HEADER *Xsdt = FindXsdt ();
  CONST EFI_ACPI_DESCRIPTION_HEADER *Table;
  CONST UINT8 *Entry;
  UINTN Index, Offset;

  if (Xsdt == NULL) {
    Line ("ACPI XSDT unavailable");
    return;
  }
  for (Index = sizeof (*Xsdt); Index + sizeof (UINT64) <= Xsdt->Length; Index += sizeof (UINT64)) {
    Table = (CONST EFI_ACPI_DESCRIPTION_HEADER *)(UINTN)
      ReadUnaligned64 ((CONST UINT64 *)((CONST UINT8 *)Xsdt + Index));
    if (Table == NULL || !ValidAcpiTable (Table)) {
      continue;
    }
    if (Table->Signature == SIGNATURE_32 ('M', 'C', 'F', 'G')) {
      for (Offset = sizeof (*Table) + 8; Offset + 16 <= Table->Length; Offset += 16) {
        Entry = (CONST UINT8 *)Table + Offset;
        Line ("ACPI MCFG base=%016lx seg=%04x bus=%02x..%02x",
              ReadUnaligned64 ((CONST UINT64 *)Entry),
              ReadUnaligned16 ((CONST UINT16 *)(Entry + 8)),
              Entry[10], Entry[11]);
      }
    } else if (Table->Signature == SIGNATURE_32 ('F', 'A', 'C', 'P') && Table->Length >= 116) {
      CONST UINT8 *Raw = (CONST UINT8 *)Table;
      Line ("ACPI FACP rev=%u pm_tmr_blk=%08x flags=%08x",
            Table->Revision,
            ReadUnaligned32 ((CONST UINT32 *)(Raw + 76)),
            ReadUnaligned32 ((CONST UINT32 *)(Raw + 112)));
    }
  }
}

STATIC UINT64 EcamBusAddress (IN UINT32 Segment, IN UINT32 Bus)
{
  CONST EFI_ACPI_DESCRIPTION_HEADER *Xsdt = FindXsdt ();
  CONST EFI_ACPI_DESCRIPTION_HEADER *Table;
  CONST UINT8 *Entry;
  UINTN Index;
  UINTN Offset;
  UINT64 Base;

  if (Xsdt == NULL) {
    return 0;
  }
  for (Index = sizeof (*Xsdt); Index + sizeof (UINT64) <= Xsdt->Length; Index += sizeof (UINT64)) {
    Table = (CONST EFI_ACPI_DESCRIPTION_HEADER *)(UINTN)
      ReadUnaligned64 ((CONST UINT64 *)((CONST UINT8 *)Xsdt + Index));
    if (Table == NULL || Table->Signature != SIGNATURE_32 ('M', 'C', 'F', 'G') ||
        !ValidAcpiTable (Table)) {
      continue;
    }
    // MCFG allocation records start after the ACPI header and eight reserved bytes.
    for (Offset = sizeof (*Table) + 8; Offset + 16 <= Table->Length; Offset += 16) {
      Entry = (CONST UINT8 *)Table + Offset;
      if (ReadUnaligned16 ((CONST UINT16 *)(Entry + 8)) == Segment &&
          Bus >= Entry[10] && Bus <= Entry[11]) {
        Base = ReadUnaligned64 ((CONST UINT64 *)Entry);
        if (Base != 0 && (Base & (SIZE_1MB - 1)) == 0 && Base <= MAX_UINT64 - SIZE_256MB) {
          return Base + LShiftU64 (Bus, 20);
        }
      }
    }
  }
  return 0;
}

STATIC BOOLEAN IsGrantleyFunction (IN UINT32 Id)
{
  return (BOOLEAN)((Id & 0xFFFF) == 0x8086 && (Id >> 24 == 0x2F || Id >> 24 == 0x6F));
}

// Read only identified Grantley functions on a discovered PCU bus.
STATIC VOID MemoryController (EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root, UINT32 Bus, UINT32 Family)
{
  UINT32 Id, V, D, F, Off;
  if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 1, 0, &Id)) && IsGrantleyFunction (Id)) {
    for (Off = 0x98; Off <= 0x9C; Off += 4)
      if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 1, Off, &V)))
        Line ("PCU MC_BIOS_%a=%08x", Off == 0x98 ? "REQ" : "DATA", V);
  }
  for (D = 19; D <= 24; ++D) {
    BOOLEAN Controller = (BOOLEAN)(D == 19 || D == 22);
    for (F = 0; F <= (Controller ? 5U : 1U); ++F) {
      if (EFI_ERROR (RootRead32 (Root, Bus, D, F, 0, &Id)) ||
          !IsGrantleyFunction (Id) || Id >> 24 != Family) continue;
      Line ("IMC candidate %02x:%02x.%u id=%08x", Bus, D, F, Id);
      for (Off = Controller ? 0x7C : 0x200; Off <= (Controller ? 0x88U : 0x23CU); Off += 4) {
        if (EFI_ERROR (RootRead32 (Root, Bus, D, F, Off, &V)) || V == MAX_UINT32) continue;
        Line ("  IMC offset=%03x raw=%08x", Off, V);
        if (Controller && F == 0 && Off == 0x7C) Line ("  MCMTR ECC=%u", (V >> 2) & 1);
      }
    }
  }
}

STATIC VOID Uncore (
  IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root,
  IN OUT BOOLEAN *Seen,
  IN CONST C612_PCU_SAMPLE Samples[2]
  )
{
  UINT32 Bus;
  UINT32 Pcu;
  UINT32 Iio;
  UINT32 Low;
  UINT32 High;
  UINT32 Id;
  UINT64 Address;
  EFI_STATUS LowStatus;
  EFI_STATUS HighStatus;

  for (Bus = 0; Bus <= MAX_UINT8; ++Bus) {
    if (Seen[Bus] || EFI_ERROR (RootRead32 (Root, Bus, 30, 3, 0, &Pcu)) || !IsGrantleyFunction (Pcu)) {
      continue;
    }
    Seen[Bus] = TRUE;
    MemoryController (Root, Bus, Pcu >> 24);
    Iio = MAX_UINT32;
    RootRead32 (Root, Bus, 5, 0, 0, &Iio);
    Line ("UNCORE candidate segment=%u bus=%02x PCU30.3=%08x function05.0=%08x",
          Root->SegmentNumber, Bus, Pcu, Iio);
    if (EFI_ERROR (RootRead32 (Root, Bus, 30, 0, 0, &Id)) || !IsGrantleyFunction (Id)) {
      continue;
    }
    Address = EcamBusAddress (Root->SegmentNumber, Bus);
    if (Address != 0) {
      Address += (30U << 15) + 0xE8;
      Line ("  PCU RAPL candidate MMIO low=%016lx high=%016lx", Address, Address + 4);
    } else {
      Line ("  PCU RAPL candidate MMIO unavailable in MCFG");
    }
    Low = High = 0;
    LowStatus = RootRead32 (Root, Bus, 30, 0, 0xE8, &Low);
    HighStatus = RootRead32 (Root, Bus, 30, 0, 0xEC, &High);
    Line ("  PCU RAPL config value=%08x:%08x low=%r high=%r", High, Low, LowStatus, HighStatus);
    if (!EFI_ERROR (LowStatus) && !EFI_ERROR (HighStatus)) {
      for (UINTN Index = 0; Index < 2; ++Index) {
        if (Samples[Index].Valid && Samples[Index].PowerLimit == (LShiftU64 (High, 32) | Low)) {
          Line ("  RAPL value matches package=%u sample; address correlation candidate",
                Samples[Index].PackageId);
        }
      }
    }
  }
}

STATIC VOID ProbeCpuCsrAccess (IN BOOLEAN Native)
{
  typedef UINT64 (EFIAPI *GET_CSR_ADDRESS)(UINT8 Socket, UINT8 Channel, UINT32 Register, UINT8 *Width);
  EFI_GUID Guid = {0x0067835F,0x9A50,0x433A,{0x8C,0xBB,0x85,0x20,0x78,0x19,0x78,0x14}};
  GET_CSR_ADDRESS *Csr = NULL;
  EFI_STATUS Status;
  UINT8 WidthLo = 4;
  UINT8 WidthHi = 4;
  UINT64 Low, High;

  if (!Native) {
    return;
  }
  Status = gBS->LocateProtocol (&Guid, NULL, (VOID **)&Csr);
  if (EFI_ERROR (Status) || Csr == NULL || *Csr == NULL) {
    Line ("CPUCSR protocol=%r", Status);
    return;
  }
  Low = (*Csr)(0, 0, 0x0A0040E8, &WidthLo);
  High = (*Csr)(0, 0, 0x0A0040EC, &WidthHi);
  Line ("CPUCSR protocol=Success low=%016lx width_lo=%u high=%016lx width_hi=%u",
        Low, WidthLo, High, WidthHi);
}

STATIC VOID SpiProtection (IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root)
{
  UINT32 Id, Control, Rcba, Range;
  UINT16 Hsfs = 0;
  UINT64 SpiBar;
  UINTN Index;
  EFI_STATUS Status;

  if (EFI_ERROR (RootRead32 (Root, 0, 31, 0, 0, &Id)) ||
      ((Id != 0x8D448086) && (Id != 0x8D478086) && (Id != 0x8D488086))) {
    return;
  }
  for (Index = 0x80; Index <= 0x90; Index += 4) {
    if (!EFI_ERROR (RootRead32 (Root, 0, 31, 0, (UINT32)Index, &Range)))
      Line ("LPC decode offset=%02x raw=%08x", (UINT32)Index, Range);
  }
  Status = RootRead32 (Root, 0, 31, 0, 0xDC, &Control);
  if (!EFI_ERROR (Status)) {
    Line ("SPI BIOS_CNTL=%02x BIOSWE=%u BLE=%u SMM_BWP=%u",
          Control & 0xFF, Control & 1, (Control >> 1) & 1, (Control >> 5) & 1);
  } else {
    Line ("SPI BIOS_CNTL unavailable %r", Status);
  }
  if (EFI_ERROR (RootRead32 (Root, 0, 31, 0, 0xF0, &Rcba)) || Rcba == MAX_UINT32 || (Rcba & BIT0) == 0 ||
      (Rcba & 0xFFFFC000U) < 0xF0000000U) {
    Line ("SPI RCBA unavailable or disabled");
    return;
  }
  SpiBar = (Rcba & 0xFFFFC000U) + 0x3800U;
  Status = Root->Mem.Read (Root, EfiPciWidthUint16, SpiBar + 4, 1, &Hsfs);
  Line ("SPIBAR=%08lx HSFS=%04x status=%r FDV=%u FLOCKDN=%u",
        SpiBar, Hsfs, Status, (Hsfs >> 14) & 1, (Hsfs >> 15) & 1);
  for (Index = 0; Index < 5; ++Index) {
    Range = 0;
    Status = Root->Mem.Read (Root, EfiPciWidthUint32, SpiBar + 0x74 + 4 * Index, 1, &Range);
    Line ("  PR%u=%08x status=%r read_protect=%u write_protect=%u base4k=%04x limit4k=%04x",
          (UINT32)Index, Range, Status, (Range >> 15) & 1, (Range >> 31) & 1,
          Range & 0x7FFF, (Range >> 16) & 0x7FFF);
  }
}

STATIC VOID RootWindows (IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root)
{
  UINT8 *Descriptor;
  CONST EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *Window;
  UINTN Index;

  if (EFI_ERROR (Root->Configuration (Root, (VOID **)&Descriptor)) || Descriptor == NULL) {
    Line ("ROOT segment=%u windows unavailable", Root->SegmentNumber);
    return;
  }
  for (Index = 0; Index < 64 && *Descriptor == ACPI_ADDRESS_SPACE_DESCRIPTOR; ++Index) {
    Window = (CONST EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *)Descriptor;
    if (Window->Len != sizeof (*Window) - 3) {
      break;
    }
    Line ("ROOT segment=%u window type=%u min=%lx max=%lx len=%lx",
          Root->SegmentNumber, Window->ResType, Window->AddrRangeMin, Window->AddrRangeMax,
          Window->AddrLen);
    Descriptor += sizeof (*Window);
  }
}

STATIC VOID ProbePci (IN BOOLEAN Native, IN UINT32 CpuSignature, IN CONST C612_PCU_SAMPLE Samples[2])
{
  EFI_HANDLE *Handles;
  EFI_HANDLE Agent;
  EFI_GUID File;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root;
  EFI_PCI_IO_PROTOCOL *Pci;
  UINTN Count, Index, Segment, Bus, Device, Function;
  UINT32 Header[16];
  CONST CHAR8 *Owner;
  BOOLEAN Seen[256];
  BOOLEAN IsC612 = (BOOLEAN)(Native &&
    (CpuSignature == V3_SIGNATURE || CpuSignature == V4_SIGNATURE));

  ZeroMem (Seen, sizeof (Seen));
  if (!IsC612) {
    Line ("SPI/uncore skipped: native C612 gate");
  }
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciRootBridgeIoProtocolGuid, NULL, &Count, &Handles))) {
    for (Index = 0; Index < Count; ++Index) {
      if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&Root))) {
        continue;
      }
      RootWindows (Root);
      if (IsC612 && Root->SegmentNumber == 0) {
        Uncore (Root, Seen, Samples);
        SpiProtection (Root);
      }
    }
    FreePool (Handles);
  }
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &Count, &Handles))) {
    Line ("PCI I/O unavailable");
    return;
  }
  for (Index = 0; Index < Count; ++Index) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPciIoProtocolGuid, (VOID **)&Pci)) ||
        EFI_ERROR (Pci->GetLocation (Pci, &Segment, &Bus, &Device, &Function)) ||
        EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 0, ARRAY_SIZE (Header), Header))) {
      continue;
    }
    Line ("PCI %04x:%02x:%02x.%u id=%08x class=%06x", (UINT32)Segment, (UINT32)Bus,
          (UINT32)Device, (UINT32)Function, Header[0], Header[2] >> 8);
    if (((Header[3] >> 16) & 0x7F) == 1) {
      Line ("  BRIDGE primary=%02x secondary=%02x subordinate=%02x",
            Header[6] & 0xFF, (Header[6] >> 8) & 0xFF, (Header[6] >> 16) & 0xFF);
    }
    for (UINT8 Bar = 0; Bar < 6 && ((Header[3] >> 16) & 0x7F) == 0; ++Bar) {
      EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *Resource = NULL;
      if (!Header[4 + Bar]) continue;
      Line ("  BAR%u raw=%08x", Bar, Header[4 + Bar]);
      if (Pci->GetBarAttributes != NULL &&
          !EFI_ERROR (Pci->GetBarAttributes (Pci, Bar, NULL, (VOID **)&Resource)) && Resource) {
        if (Resource->Desc == ACPI_ADDRESS_SPACE_DESCRIPTOR && Resource->Len == sizeof (*Resource)-3) {
          Line ("  BAR%u resource type=%u base=%lx length=%lx",
                Bar, Resource->ResType, Resource->AddrRangeMin, Resource->AddrLen);
        }
        FreePool (Resource);
      }
      if ((Header[4+Bar] & 7) == 4 && Bar < 5) {
        Line ("  BAR%u upper=%08x", Bar, Header[5+Bar]);
        ++Bar;
      }
    }
    PcieCapabilities (Pci, Header);
    if ((Header[2] >> 8) == 0x010802) {
      Owner = NvmeOwner (Handles[Index], &Agent, &File);
      Line ("  NVMe BY_DRIVER owner=%a ffs=%g", Owner, &File);
    }
  }
  FreePool (Handles);
}

typedef EFI_STATUS (EFIAPI *EC_HEALTH)(IN UINT8 Category, IN UINT8 Index, OUT UINT8 *Health);
typedef EFI_STATUS (EFIAPI *EC_VALUE)(IN UINT8 Category, IN UINT8 Index, OUT UINT16 *Value);
typedef EFI_STATUS (EFIAPI *ECIO_SEND_CMD)(
  IN VOID *This, IN UINT8 Cmd, IN UINT8 *TxBuf, IN UINT8 TxLen, OUT UINT8 *RxBuf, IN UINT8 RxLen
  );

STATIC VOID EcSensors (IN VOID **Protocol, IN UINT8 Category,
                       IN CONST C612_EC_SENSOR *Sensors, IN UINTN Count)
{
  EC_HEALTH Health = (EC_HEALTH)Protocol[0x98 / sizeof (VOID *)];
  EC_VALUE Nominal = (EC_VALUE)Protocol[0xA0 / sizeof (VOID *)];
  EC_VALUE Value = (EC_VALUE)Protocol[0xA8 / sizeof (VOID *)];
  EC_VALUE Alt = (EC_VALUE)Protocol[0xD0 / sizeof (VOID *)];
  UINTN Row;
  UINT8 State;
  UINT16 Reading, NomVal, AltVal;
  EFI_STATUS Status, NomSt, AltSt;

  if (Health == NULL || Value == NULL) {
    Line ("EC category %u methods unavailable", Category);
    return;
  }
  for (Row = 0; Row < Count; ++Row) {
    State = 0xFF;
    Status = Health (Category, Sensors[Row].EcIndex, &State);
    if (EFI_ERROR (Status) || State == 6) {
      Line ("EC cat=%u row=%u index=%u %a unavailable health=%u status=%r",
            Category, (UINT32)Row, Sensors[Row].EcIndex, Sensors[Row].Label, State, Status);
      continue;
    }
    Reading = 0xFFFF;
    Status = Value (Category, Sensors[Row].EcIndex, &Reading);
    if (State != 0 && Nominal != NULL && Alt != NULL) {
      NomVal = 0xFFFF;
      AltVal = 0xFFFF;
      NomSt = Nominal (Category, Sensors[Row].EcIndex, &NomVal);
      AltSt = Alt (Category, Sensors[Row].EcIndex, &AltVal);
      Line ("EC cat=%u row=%u index=%u %a health=%u raw=%04x status=%r a0=%04x(%r) d0=%04x(%r)",
            Category, (UINT32)Row, Sensors[Row].EcIndex, Sensors[Row].Label, State, Reading, Status,
            NomVal, NomSt, AltVal, AltSt);
    } else {
      Line ("EC cat=%u row=%u index=%u %a health=%u raw=%04x status=%r",
            Category, (UINT32)Row, Sensors[Row].EcIndex, Sensors[Row].Label, State, Reading, Status);
    }
  }
}

STATIC VOID ProbeEc (IN BOOLEAN Native)
{
  EFI_GUID PwsGuid = {0x94FBA9BC, 0x16A5, 0x45CA, {0xAF, 0x89, 0x7F, 0x32, 0xFD, 0x30, 0xB6, 0x5E}};
  EFI_GUID EcIoGuid = {0xA48E3FDC, 0xF716, 0x4F88, {0xA2, 0x36, 0xCE, 0xF8, 0x40, 0x33, 0x58, 0xAA}};
  VOID **Protocol;
  VOID **EcIo;

  Line ("EC profile temperature=%u fan=%u", C612_TEMPERATURE_COUNT, C612_FAN_COUNT);
  if (!Native) {
    Line ("EC skipped: native board or PwsEc protocol unavailable");
    return;
  }
  // One read-only C9 health probe directly through DellEcIo->SendCommand (+0x20) to log real EFI_STATUS.
  if (!EFI_ERROR (gBS->LocateProtocol (&EcIoGuid, NULL, (VOID **)&EcIo)) &&
      EcIo != NULL && EcIo[0x20 / sizeof (VOID *)] != NULL) {
    ECIO_SEND_CMD SendCmd = (ECIO_SEND_CMD)EcIo[0x20 / sizeof (VOID *)];
    UINT8 Tx[3] = {0x03, 0x00, 0x10};
    UINT8 Rx[2] = {0xAA, 0x55};
    EFI_STATUS St = SendCmd (EcIo, 0xC9, Tx, 3, Rx, 2);
    Line ("ECIO diag cmd=C9 tx=030010 status=%r rx=%02x,%02x", St, Rx[0], Rx[1]);
  }
  if (EFI_ERROR (gBS->LocateProtocol (&PwsGuid, NULL, (VOID **)&Protocol)) || Protocol == NULL) {
    Line ("EC skipped: native board or PwsEc protocol unavailable");
    return;
  }
  EcSensors (Protocol, 2, gC612Temperature, C612_TEMPERATURE_COUNT);
  EcSensors (Protocol, 3, gC612Fan, C612_FAN_COUNT);
}

STATIC VOID Graphics (VOID)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
  UINTN Bytes;
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop)) ||
      Gop->Mode == NULL) {
    Line ("GOP unavailable");
    return;
  }
  for (UINT32 I = 0; I < Gop->Mode->MaxMode && I < 256; ++I) {
    Info = NULL;
    if (!EFI_ERROR (Gop->QueryMode (Gop, I, &Bytes, &Info)) && Info != NULL) {
      if (Bytes >= sizeof (*Info))
        Line ("GOP mode=%u width=%u height=%u format=%u active=%u", I, Info->HorizontalResolution,
              Info->VerticalResolution, Info->PixelFormat, I == Gop->Mode->Mode);
      FreePool (Info);
    }
  }
}

STATIC VOID ControllerProtocols (VOID)
{
  EFI_GUID Emi = {0x3b63bcf5,0x4b92,0x4cf6,{0x8e,0x52,0x9c,0x2b,0x16,0x88,0x20,0x26}};
  EFI_GUID Ec = {0xa48e3fdc,0xf716,0x4f88,{0xa2,0x36,0xce,0xf8,0x40,0x33,0x58,0xaa}};
  EFI_GUID Therm = {0x4093da92,0x61d2,0x47ec,{0xa0,0xca,0x06,0x40,0x43,0x3c,0xed,0xb0}};
  VOID *Interface;
  Line ("DxeSioEmi=%r", gBS->LocateProtocol (&Emi, NULL, &Interface));
  Line ("DellEcIo=%r", gBS->LocateProtocol (&Ec, NULL, &Interface));
  Line ("DellThermInfo=%r", gBS->LocateProtocol (&Therm, NULL, &Interface));
}

// Read the base timing block only if accessible on the current page.
// No SMBus writes, page selection or direct Super I/O configuration cycles.
STATIC VOID Spd (VOID)
{
  EFI_SMBUS_HC_PROTOCOL *Sm;
  EFI_SMBUS_DEVICE_ADDRESS Address = {0};
  UINT8 B[128];
  UINTN N, J;
  UINT16 Crc;
  EFI_STATUS Status = gBS->LocateProtocol (&gEfiSmbusHcProtocolGuid, NULL, (VOID **)&Sm);
  if (EFI_ERROR (Status) || Sm == NULL) {
    Line ("SPD controller unavailable %r", Status);
    return;
  }
  for (UINT32 I = 0x50; I <= 0x57; ++I) {
    Address.SmbusDeviceAddress = I;
    Crc = 0;
    for (J = 0; J < sizeof (B); ++J) {
      N = 1;
      Status = Sm->Execute (Sm, Address, J, EfiSmbusReadByte, FALSE, &N, B + J);
      if (EFI_ERROR (Status) || N != 1 || (J == 2 && B[2] != 0x0C)) break;
      if (J < 126) {
        Crc ^= (UINT16)(B[J] << 8);
        for (UINTN Bit = 0; Bit < 8; ++Bit)
          Crc = (UINT16)((Crc << 1) ^ ((Crc & BIT15) ? 0x1021 : 0));
      }
    }
    if (J != sizeof (B) || Crc != ReadUnaligned16 ((CONST UINT16 *)(B + 126))) {
      Line ("SPD address=%02x no validated DDR4 base block offset=%u status=%r", I, (UINT32)J, Status);
      continue;
    }
    Line ("SPD address=%02x DDR4 crc_ok=1 module=%02x density=%02x bus=%02x tCK=%u tAA=%u tRCD=%u tRP=%u tRAS=%u units=MTB",
          I, B[3], B[4], B[13], B[18], B[24], B[25], B[26], ((B[27] & 15) << 8) | B[28]);
  }
}

VOID Inventory (PROBE *Probe)
{
  C612_PCU_SAMPLE Samples[2] = {0};
  for (UINTN I = 0; I < Probe->PackageCount && I < ARRAY_SIZE (Samples); ++I) {
    Samples[I].PackageId = Probe->Packages[I].Id;
    Samples[I].PowerLimit = Probe->Packages[I].Power;
    Samples[I].Valid = Probe->Packages[I].PowerValid;
  }
  Graphics ();
  ReportAcpiTables ();
  ProbeCpuCsrAccess (Probe->Native);
  ProbePci (Probe->Native, Probe->Signature, Samples);
  Checkpoint ();
  if (Probe->Native) {
    ControllerProtocols ();
    Spd ();
    Checkpoint ();
  }
  ProbeEc (Probe->Native);
}
