/** Read-only C612 PCI topology. The root identifies the connector.
    Type 9 reports one secondary bus and may omit populated split siblings. */
#include "GuiInternal.h"
#include "SlotMap.h"
#include <Library/BaseLib.h>
#include <Library/PrintLib.h>
#include <NvmeOwner.h>
#include <Protocol/Smbios.h>

STATIC UINT8
RootSlot (UINT8 Dev, UINT8 Fn)
{
  for (UINTN Index = 0; Index < C612_SLOT_COUNT; ++Index) {
    CONST C612_SLOT *Slot = &gC612Slots[Index];
    if (Slot->Device == Dev &&
        (Slot->RootIsPch ? Fn == Slot->Function : Fn <= (Dev == 1 ? 1 : 3))) {
      return Slot->Slot;
    }
  }
  return 0;
}

STATIC VOID
RecordType9 (SLOT_MAP *Map, CONST UINT8 *Record)
{
  if (Record[0] != 9 || Record[1] < 17 || Record[10] != 0 ||
      Record[9] < 1 || Record[9] > SLOT_COUNT) return;
  PHYSICAL_SLOT *Slot = &Map->Slots[Record[9]-1];
  if (Slot->Usage || Record[13] || Record[14] || Record[16] != (Record[9] == 6 ? 16 : 0)) {
    Slot->Conflict = TRUE;
  }
  Slot->Usage = Record[7];
  Slot->Bus = Record[15];
}

STATIC VOID
Resolve (SLOT_MAP *Map)
{
  for (UINTN I = 0; I < Map->Count; I++) {
    PCI_NODE *Root = &Map->Nodes[I];
    if (Root->Bus != 0 || !Root->Bridge || Root->Iio1) continue;
    UINT8 Id = RootSlot (Root->Dev, Root->Fn);
    if (!Id) continue;
    PHYSICAL_SLOT *Slot = &Map->Slots[Id-1];
    UINT8 F = Root->Dev == 0x1c ? 0 : Root->Fn;
    Root->Slot = Id;
    Slot->Functions |= (UINT8)(1U << F);
    Slot->Width[F] = Root->Width;
    Slot->Gen[F] = Root->Gen;
    if (!Root->LinkValid) Slot->LinkUnknown = TRUE;
    if (Root->Width) Slot->Live = TRUE;
    if (Root->Number && Root->Number != Id && Root->Number != Id * 10 + F) Slot->Conflict = TRUE;
    UINT8 Sec = Root->Secondary, Last = Root->Last;
    if (!Sec || Last < Sec) {
      Slot->LinkUnknown = TRUE;
      continue;
    }
    if (Id == 6) {
      // The bridge itself does not imply a card in the PCI connector.
      Slot->Live = FALSE;
      Slot->LinkUnknown = TRUE;
      for (UINTN J = 0; J < Map->Count; ++J) {
        PCI_NODE *B = &Map->Nodes[J];
        if (B->Bridge && B->Bus == Sec && B->Dev == 0 && B->Fn == 0 &&
            B->Secondary > Sec && B->Last >= B->Secondary && B->Last <= Last) {
          B->Slot = Id;
          Sec = B->Secondary;
          Last = B->Last;
          Slot->LinkUnknown = FALSE;
          break;
        }
      }
      if (Slot->LinkUnknown) continue;
    }
    if (F == 0 && Slot->Bus && Slot->Bus != 255 && Slot->Bus != Sec) Slot->Conflict = TRUE;
    for (UINTN J = 0; J < Map->Count; ++J) {
      PCI_NODE *N = &Map->Nodes[J];
      if (N->Bus < Sec || N->Bus > Last || N->Iio1) continue;
      if (Id == 6 && (N->Bus != Sec || N->Dev != 2)) continue;
      if (N->Depth && (N->RootDev != Root->Dev || N->RootFn != Root->Fn || N->Depth < 2)) {
        Slot->Conflict = TRUE;
        continue;
      }
      if (N->Slot && N->Slot != Id) {
        Map->Slots[N->Slot-1].Conflict = TRUE;
        Slot->Conflict = TRUE;
        N->Slot = 0;
        continue;
      }
      N->Slot = Id;
      if (N->Bridge) Slot->Bridge = TRUE;
      else Slot->Endpoints++;
    }
  }
}

CONST CHAR8 *
SlotState (CONST SLOT_MAP *Map, UINTN Id)
{
  CONST PHYSICAL_SLOT *S = &Map->Slots[Id-1];
  if (S->Conflict || !S->Functions) return "Unknown";
  if (S->Endpoints || S->Bridge) return "Populated";
  if (Map->Incomplete || S->LinkUnknown || S->Live || S->Usage != 3) return "Unknown";
  return "Empty";
}

STATIC VOID
ReadPath (EFI_HANDLE Handle, PCI_NODE *N)
{
  EFI_DEVICE_PATH_PROTOCOL *Path = DevicePathFromHandle (Handle);
  if (!Path || !IsDevicePathValid (Path, 0)) return;
  for (; !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
    if (C612_BOARD == 7810 && N->Depth == 0 && DevicePathType (Path) == ACPI_DEVICE_PATH &&
        DevicePathSubType (Path) == ACPI_DP && DevicePathNodeLength (Path) == sizeof (ACPI_HID_DEVICE_PATH)) {
      CONST ACPI_HID_DEVICE_PATH *Root = (CONST ACPI_HID_DEVICE_PATH *)Path;
      if ((Root->HID == EISA_PNP_ID (0x0A03) || Root->HID == EISA_PNP_ID (0x0A08)) && Root->UID == 0x80) {
        N->Iio1 = TRUE;
      }
    }
    if (DevicePathType (Path) != HARDWARE_DEVICE_PATH ||
        DevicePathSubType (Path) != HW_PCI_DP || DevicePathNodeLength (Path) != sizeof (PCI_DEVICE_PATH)) continue;
    if (N->Depth++ == 0) {
      N->RootDev = ((PCI_DEVICE_PATH *)Path)->Device;
      N->RootFn = ((PCI_DEVICE_PATH *)Path)->Function;
    }
  }
}

STATIC VOID
ReadLink (EFI_PCI_IO_PROTOCOL *Pci, PCI_NODE *N, UINT32 Pos)
{
  for (UINTN I = 0; I < 48 && Pos >= 0x40 && Pos <= 0xFC; ++I) {
    UINT32 Cap, Slot;
    UINT16 Link;
    if (EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, Pos, 1, &Cap))) return;
    if ((Cap & 255) == 0x10) {
      if (Pos <= 0xEC && !EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint16, Pos+0x12, 1, &Link)) &&
          Link != MAX_UINT16) {
        N->LinkValid = TRUE;
        N->Gen = (UINT8)(Link & 15);
        N->Width = (UINT8)((Link >> 4) & 63);
      }
      if (N->Bridge && (Cap & BIT24) && Pos <= 0xE8 &&
          !EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, Pos+0x14, 1, &Slot))) {
        N->Number = (UINT16)(Slot >> 19);
      }
      return;
    }
    Pos = (Cap >> 8) & 0xFC;
  }
}

#if C612_OVMF_MOCK_BUILD
#include "SlotFixtures.h"
#endif

VOID
ScanSlots (SLOT_MAP *Map, CONST C612_HW_CAPS *Caps)
{
  EFI_HANDLE *Handles = NULL;
  UINTN Count;
  EFI_SMBIOS_PROTOCOL *Smb;
  ZeroMem (Map, sizeof (*Map));
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Smb))) {
    EFI_SMBIOS_HANDLE Cursor = SMBIOS_HANDLE_PI_RESERVED;
    EFI_SMBIOS_TABLE_HEADER *Record;
    EFI_SMBIOS_TYPE Type = 9;
    while (!EFI_ERROR (Smb->GetNext (Smb, &Cursor, &Type, &Record, NULL))) {
      RecordType9 (Map, (UINT8 *)Record);
    }
  }
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &Count, &Handles))) return;
  for (UINTN I = 0; I < Count; I++) {
    EFI_PCI_IO_PROTOCOL *Pci;
    UINTN Seg, Bus, Dev, Fn;
    UINT32 H[16];
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiPciIoProtocolGuid, (VOID **)&Pci)) ||
        EFI_ERROR (Pci->GetLocation (Pci, &Seg, &Bus, &Dev, &Fn)) ||
        EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 0, 16, H)) ||
        (UINT16)H[0] == MAX_UINT16) {
      Map->Incomplete = TRUE;
      continue;
    }
    if (Seg || (!Bus && (H[2] >> 16) != 0x0604 && (H[2] >> 8) != 0x010802)) continue;
    if (Map->Count == MAX_INVENTORY) { Map->Incomplete = TRUE; break; }
    PCI_NODE *N = &Map->Nodes[Map->Count++];
    N->Vendor = (UINT16)H[0];
    N->Device = (UINT16)(H[0] >> 16);
    N->Bus = (UINT8)Bus;
    N->Dev = (UINT8)Dev;
    N->Fn = (UINT8)Fn;
    N->Bridge = (BOOLEAN)((H[2] >> 16) == 0x0604);
    N->Secondary = (UINT8)(H[6] >> 8);
    N->Last = (UINT8)(H[6] >> 16);
    N->Nvme = (BOOLEAN)((H[2] >> 8) == 0x010802);
    if (N->Nvme) {
      EFI_HANDLE Agent;
      EFI_GUID File;
      N->Owner = NvmeOwner (Handles[I], &Agent, &File);
    }
    ReadPath (Handles[I], N);
    if (H[1] & BIT20) ReadLink (Pci, N, H[13] & 0xfc);
  }
  FreePool (Handles);
  if (Caps->IsNativeDellC612A34) Resolve (Map);
#if C612_OVMF_MOCK_BUILD
  if (Caps->IsQemuTcgTestVm) {
    BOOLEAN Walk = FALSE;
    CHAR8 Proof[128];
    AsciiStrCpyS (Proof, sizeof (Proof), "NVMe absent");
    Resolve (Map);
    for (UINTN I = 0; I < Map->Count; I++) {
      PCI_NODE *N = &Map->Nodes[I];
      if (N->Nvme) {
        AsciiSPrint (Proof, sizeof (Proof), "nvme=%02x:%02x.%u slot=%u depth=%u root=%u.%u valid=%u width=%u owner=%a",
                     N->Bus, N->Dev, N->Fn, N->Slot, N->Depth, N->RootDev, N->RootFn, N->LinkValid, N->Width, N->Owner);
      }
      if (N->Nvme && N->Slot == 4 && N->Depth >= 2 && N->RootDev == 3 &&
          N->LinkValid && N->Width && !AsciiStrCmp (N->Owner, "EDK2")) Walk = TRUE;
    }
    if (C612_TEST_PROFILE != 1) RunSlotFixtures (Map, (BOOLEAN)(C612_BOARD == 7810 && Caps->PackageCount == 2));
    AsciiStrCpyS (Map->Evidence, sizeof (Map->Evidence), Proof);
    Map->Q35Walk = Walk;
  }
#endif
}
