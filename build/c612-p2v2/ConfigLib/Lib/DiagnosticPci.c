#include <C612Diagnostics.h>
#include <Library/UefiBootServicesTableLib.h>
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

STATIC VOID PcieCapabilities (C612_DIAG_LINE Line, IN EFI_PCI_IO_PROTOCOL *Pci, IN CONST UINT32 *Header)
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

STATIC VOID Uncore (C612_DIAG_LINE Line,
  IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root,
  IN OUT BOOLEAN *Seen,
  IN CONST C612_DIAG_PCU Samples[2]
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
    if (!EFI_ERROR (RootRead32 (Root, Bus, 19, 0, 0, &Id)) && IsGrantleyFunction (Id) &&
        !EFI_ERROR (RootRead32 (Root, Bus, 19, 0, 0x7C, &Low)) && Low != MAX_UINT32) {
      Line ("  IMC 19.0 MCMTR=%08x ECC=%u\r\n", Low, (Low & BIT2) != 0);
    }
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

STATIC VOID SpiProtection (C612_DIAG_LINE Line, IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root)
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

STATIC VOID RootWindows (C612_DIAG_LINE Line, IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root)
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

VOID C612DiagnosticPci (C612_DIAG_LINE Line, IN BOOLEAN Native, IN UINT32 CpuSignature,
                        IN CONST C612_DIAG_PCU Samples[2], IN BOOLEAN Inventory)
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
      if (Inventory) RootWindows (Line, Root);
      if (IsC612 && Root->SegmentNumber == 0) {
        Uncore (Line, Root, Seen, Samples);
        SpiProtection (Line, Root);
      }
    }
    FreePool (Handles);
  }
  if (!Inventory) return;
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
    PcieCapabilities (Line, Pci, Header);
    if ((Header[2] >> 8) == 0x010802) {
      Owner = NvmeOwner (Handles[Index], &Agent, &File);
      Line ("  NVMe BY_DRIVER owner=%a ffs=%g\r\n", Owner, &File);
    }
  }
  FreePool (Handles);
}

BOOLEAN C612ResolveRaplMirror (CONST C612_HW_CAPS *Caps, UINT32 Socket, OUT UINT64 *Address)
{
#if C612_OVMF_MOCK_BUILD
  if (!Caps->IsVirtualized || !Caps->IsQemuTcgTestVm || Socket >= 2) return FALSE;
  // Synthetic PCU buses intentionally reverse numeric order relative to socket IDs.
  *Address = 0x80000000ULL + LShiftU64 (Socket == 0 ? 0xFFU : 0x7FU, 20) +
                         LShiftU64 (30, 15) + 0xE8;
  return TRUE;
#else
  // CpuCsrAccess entry 0 (no This), as called by A34 PpmInitialize:0x28B8.
  typedef UINT64 (EFIAPI *GET_CSR_ADDRESS)(UINT8 Socket, UINT8 Channel, UINT32 Register, UINT8 *Width);
  EFI_GUID Guid = {0x0067835F,0x9A50,0x433A,{0x8C,0xBB,0x85,0x20,0x78,0x19,0x78,0x14}};
  GET_CSR_ADDRESS *Csr;
  UINT64 Low, High;
  UINT8 Width = 4;
  if (!Caps->IsNativeDellC612A34 || Caps->IsVirtualized || Socket >= C612_BOARD_MAX_PACKAGES ||
      EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, (VOID **)&Csr)) || Csr == NULL || *Csr == NULL) return FALSE;
  Low = (*Csr)((UINT8)Socket, 0, 0x0A0040E8, &Width);
  if (Width != 4 || (Low & 0xFFF) != 0xE8 || Low >= MAX_UINT32 || Low < SIZE_256MB) return FALSE;
  High = (*Csr)((UINT8)Socket, 0, 0x0A0040EC, &Width);
  if (Width != 4 || High != Low + 4) return FALSE;
  *Address = Low;
  return TRUE;
#endif
}


VOID C612DiagnosticNvmeOwners (C612_DIAG_LINE Line)
{
  EFI_HANDLE *Handles, Agent;
  EFI_PCI_IO_PROTOCOL *Pci;
  EFI_GUID File;
  UINTN Count, Segment, Bus, Device, Function;
  UINT32 Class;
  CONST CHAR8 *Owner;
  BOOLEAN Found = FALSE;

  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &Count, &Handles))) {
    for (UINTN Index = 0; Index < Count; ++Index) {
      if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPciIoProtocolGuid, (VOID **)&Pci)) ||
          !Read32 (Pci, 0x08, &Class) || (Class >> 8) != 0x010802 ||
          EFI_ERROR (Pci->GetLocation (Pci, &Segment, &Bus, &Device, &Function))) continue;
      Found = TRUE;
      Owner = NvmeOwner (Handles[Index], &Agent, &File);
      Line ("NVMe BY_DRIVER %04x:%02x:%02x.%u owner=%a ffs=%g\r\n",
            (UINT32)Segment, (UINT32)Bus, (UINT32)Device, (UINT32)Function, Owner, &File);
    }
    FreePool (Handles);
  }
  if (!Found) Line ("NVMe BY_DRIVER no enumerated controller at this milestone\r\n");
}
