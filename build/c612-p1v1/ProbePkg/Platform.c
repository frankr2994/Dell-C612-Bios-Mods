#include "Probe.h"
#include <IndustryStandard/Acpi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Protocol/PciRootBridgeIo.h>
#include <NvmeOwner.h>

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
        Line ("  PCIe port_type=%u negotiated Gen%u x%u\r\n",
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
      Line ("  %a extcap=%04x offset=%03x\r\n", Type == 0x15 ? "ReBAR" : "SR-IOV", Type, Position);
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

STATIC UINT64 EcamBusAddress (IN UINT32 Segment, IN UINT32 Bus)
{
  CONST EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER *Rsdp = NULL;
  CONST EFI_ACPI_DESCRIPTION_HEADER *Xsdt;
  CONST EFI_ACPI_DESCRIPTION_HEADER *Table;
  CONST UINT8 *Entry;
  UINTN Index;
  UINTN Offset;
  UINT64 Base;

  for (Index = 0; Index < gST->NumberOfTableEntries; ++Index) {
    if (CompareGuid (&gST->ConfigurationTable[Index].VendorGuid, &gEfiAcpi20TableGuid)) {
      Rsdp = gST->ConfigurationTable[Index].VendorTable;
      break;
    }
  }
  if (Rsdp == NULL || Rsdp->Signature != EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER_SIGNATURE ||
      Rsdp->Revision < 2 || Rsdp->Length != sizeof (*Rsdp) ||
      CalculateSum8 ((CONST UINT8 *)Rsdp, sizeof (*Rsdp)) != 0) {
    return 0;
  }
  Xsdt = (CONST EFI_ACPI_DESCRIPTION_HEADER *)(UINTN)Rsdp->XsdtAddress;
  if (!ValidAcpiTable (Xsdt) || Xsdt->Signature != SIGNATURE_32 ('X', 'S', 'D', 'T')) {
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
    Iio = MAX_UINT32;
    RootRead32 (Root, Bus, 5, 0, 0, &Iio);
    Line ("UNCORE candidate segment=%u bus=%02x PCU30.3=%08x function05.0=%08x\r\n",
          Root->SegmentNumber, Bus, Pcu, Iio);
    if (EFI_ERROR (RootRead32 (Root, Bus, 30, 0, 0, &Id)) || !IsGrantleyFunction (Id)) {
      continue;
    }
    Address = EcamBusAddress (Root->SegmentNumber, Bus);
    if (Address != 0) {
      Address += (30U << 15) + 0xE8;
      Line ("  PCU RAPL candidate MMIO low=%016lx high=%016lx\r\n", Address, Address + 4);
    } else {
      Line ("  PCU RAPL candidate MMIO unavailable in MCFG\r\n");
    }
    Low = High = 0;
    LowStatus = RootRead32 (Root, Bus, 30, 0, 0xE8, &Low);
    HighStatus = RootRead32 (Root, Bus, 30, 0, 0xEC, &High);
    Line ("  PCU RAPL config value=%08x:%08x low=%r high=%r\r\n", High, Low, LowStatus, HighStatus);
    if (!EFI_ERROR (LowStatus) && !EFI_ERROR (HighStatus)) {
      for (UINTN Index = 0; Index < 2; ++Index) {
        if (Samples[Index].Valid && Samples[Index].PowerLimit == (LShiftU64 (High, 32) | Low)) {
          Line ("  RAPL value matches package=%u sample; address correlation candidate\r\n",
                Samples[Index].PackageId);
        }
      }
    }
  }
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
  Status = RootRead32 (Root, 0, 31, 0, 0xDC, &Control);
  if (!EFI_ERROR (Status)) {
    Line ("SPI BIOS_CNTL=%02x BIOSWE=%u BLE=%u SMM_BWP=%u\r\n",
          Control & 0xFF, Control & 1, (Control >> 1) & 1, (Control >> 5) & 1);
  } else {
    Line ("SPI BIOS_CNTL unavailable %r\r\n", Status);
  }
  if (EFI_ERROR (RootRead32 (Root, 0, 31, 0, 0xF0, &Rcba)) || (Rcba & BIT0) == 0 ||
      (Rcba & 0xFFFFC000U) < 0xF0000000U) {
    Line ("SPI RCBA unavailable or disabled\r\n");
    return;
  }
  SpiBar = (Rcba & 0xFFFFC000U) + 0x3800U;
  Status = Root->Mem.Read (Root, EfiPciWidthUint16, SpiBar + 4, 1, &Hsfs);
  Line ("SPIBAR=%08lx HSFS=%04x status=%r FDV=%u FLOCKDN=%u\r\n",
        SpiBar, Hsfs, Status, (Hsfs >> 14) & 1, (Hsfs >> 15) & 1);
  for (Index = 0; Index < 5; ++Index) {
    Range = 0;
    Status = Root->Mem.Read (Root, EfiPciWidthUint32, SpiBar + 0x74 + 4 * Index, 1, &Range);
    Line ("  PR%u=%08x status=%r read_protect=%u write_protect=%u base4k=%04x limit4k=%04x\r\n",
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
    Line ("ROOT segment=%u windows unavailable\r\n", Root->SegmentNumber);
    return;
  }
  for (Index = 0; Index < 64 && *Descriptor == ACPI_ADDRESS_SPACE_DESCRIPTOR; ++Index) {
    Window = (CONST EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *)Descriptor;
    if (Window->Len != sizeof (*Window) - 3) {
      break;
    }
    Line ("ROOT segment=%u window type=%u min=%lx max=%lx len=%lx\r\n",
          Root->SegmentNumber, Window->ResType, Window->AddrRangeMin, Window->AddrRangeMax,
          Window->AddrLen);
    Descriptor += sizeof (*Window);
  }
}

VOID ProbePci (IN BOOLEAN Native, IN UINT32 CpuSignature, IN CONST C612_PCU_SAMPLE Samples[2])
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
    (CpuSignature == C612_CPUID_HASWELL_EP_V3 || CpuSignature == C612_CPUID_BROADWELL_EP_V4));

  ZeroMem (Seen, sizeof (Seen));
  if (!IsC612) {
    Line ("SPI/uncore skipped: native C612 gate\r\n");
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
    Line ("PCI I/O unavailable\r\n");
    return;
  }
  for (Index = 0; Index < Count; ++Index) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPciIoProtocolGuid, (VOID **)&Pci)) ||
        EFI_ERROR (Pci->GetLocation (Pci, &Segment, &Bus, &Device, &Function)) ||
        EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 0, ARRAY_SIZE (Header), Header))) {
      continue;
    }
    Line ("PCI %04x:%02x:%02x.%u id=%08x class=%06x\r\n", (UINT32)Segment, (UINT32)Bus,
          (UINT32)Device, (UINT32)Function, Header[0], Header[2] >> 8);
    if (((Header[3] >> 16) & 0x7F) == 1) {
      Line ("  BRIDGE primary=%02x secondary=%02x subordinate=%02x\r\n",
            Header[6] & 0xFF, (Header[6] >> 8) & 0xFF, (Header[6] >> 16) & 0xFF);
    }
    PcieCapabilities (Pci, Header);
    if ((Header[2] >> 8) == 0x010802) {
      Owner = NvmeOwner (Handles[Index], &Agent, &File);
      Line ("  NVMe BY_DRIVER owner=%a ffs=%g\r\n", Owner, &File);
    }
  }
  FreePool (Handles);
}

typedef EFI_STATUS (EFIAPI *EC_HEALTH)(IN UINT8 Category, IN UINT8 Index, OUT UINT8 *Health);
typedef EFI_STATUS (EFIAPI *EC_VALUE)(IN UINT8 Category, IN UINT8 Index, OUT UINT16 *Value);

STATIC VOID EcSensors (IN VOID **Protocol, IN UINT8 Category,
                       IN CONST C612_EC_SENSOR *Sensors, IN UINTN Count)
{
  EC_HEALTH Health = (EC_HEALTH)Protocol[0x98 / sizeof (VOID *)];
  EC_VALUE Value = (EC_VALUE)Protocol[0xA8 / sizeof (VOID *)];
  UINTN Row;
  UINT8 State;
  UINT16 Reading;
  EFI_STATUS Status;

  if (Health == NULL || Value == NULL) {
    Line ("EC category %u methods unavailable\r\n", Category);
    return;
  }
  for (Row = 0; Row < Count; ++Row) {
    State = 0;
    Status = Health (Category, Sensors[Row].EcIndex, &State);
    if (EFI_ERROR (Status) || State == 6) {
      Line ("EC cat=%u row=%u index=%u %a unavailable health=%u status=%r\r\n",
            Category, (UINT32)Row, Sensors[Row].EcIndex, Sensors[Row].Label, State, Status);
      continue;
    }
    Reading = 0;
    Status = Value (Category, Sensors[Row].EcIndex, &Reading);
    Line ("EC cat=%u row=%u index=%u %a health=%u raw=%04x status=%r\r\n",
          Category, (UINT32)Row, Sensors[Row].EcIndex, Sensors[Row].Label, State, Reading, Status);
  }
}

VOID ProbeEc (IN BOOLEAN Native)
{
  EFI_GUID Guid = {0x94FBA9BC, 0x16A5, 0x45CA, {0xAF, 0x89, 0x7F, 0x32, 0xFD, 0x30, 0xB6, 0x5E}};
  VOID **Protocol;

  Line ("EC profile temperature=%u fan=%u\r\n", C612_TEMPERATURE_COUNT, C612_FAN_COUNT);
  if (!Native || EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, (VOID **)&Protocol)) || Protocol == NULL) {
    Line ("EC skipped: native board or PwsEc protocol unavailable\r\n");
    return;
  }
  EcSensors (Protocol, 2, gC612Temperature, C612_TEMPERATURE_COUNT);
  EcSensors (Protocol, 3, gC612Fan, C612_FAN_COUNT);
}
