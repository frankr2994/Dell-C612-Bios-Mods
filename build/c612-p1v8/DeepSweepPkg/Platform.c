/** Read-only PCU/CAPID/VCU/UBOX/PCH PCI, SMBus clock/VRM, B2P/VCU mailboxes, and PM-timer clock. */
#include "Probe.h"
#include <Library/IoLib.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Protocol/SmbusHc.h>

STATIC EFI_STATUS RootRead32 (
  IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root,
  IN UINT32 Bus, IN UINT32 Dev, IN UINT32 Func, IN UINT32 Off,
  OUT UINT32 *Value
)
{
  *Value = MAX_UINT32;
  return Root->Pci.Read (Root, EfiPciWidthUint32, EFI_PCI_ADDRESS (Bus, Dev, Func, Off), 1, Value);
}

STATIC EFI_STATUS RootWrite32 (
  IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root,
  IN UINT32 Bus, IN UINT32 Dev, IN UINT32 Func, IN UINT32 Off,
  IN UINT32 Value
)
{
  return Root->Pci.Write (Root, EfiPciWidthUint32, EFI_PCI_ADDRESS (Bus, Dev, Func, Off), 1, &Value);
}

STATIC BOOLEAN IsGrantleyId (IN UINT32 Id)
{
  return (BOOLEAN)((Id & 0xFFFFU) == 0x8086U && ((Id >> 24) == 0x6FU || (Id >> 24) == 0x2FU));
}

STATIC EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *FindSeg0Root (VOID)
{
  EFI_HANDLE *Handles = NULL;
  UINTN Count = 0, I;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root = NULL;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Found = NULL;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciRootBridgeIoProtocolGuid, NULL, &Count, &Handles))) {
    return NULL;
  }
  for (I = 0; I < Count; ++I) {
    if (!EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&Root)) &&
        Root->SegmentNumber == 0) {
      Found = Root;
      break;
    }
  }
  FreePool (Handles);
  return Found;
}

STATIC VOID DumpPcuSocket (EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root, UINT32 Bus, UINT32 Id1E3, SWEEP_CTX *Ctx)
{
  UINT32 Val, V0, V1, V2, V3, I;
  UINT32 Slot = Ctx->UncoreBusCount;

  if (Slot < ARRAY_SIZE (Ctx->UncoreBuses)) {
    Ctx->UncoreBuses[Slot] = (UINT8)Bus;
    Ctx->VcuPresent[Slot] = FALSE;
    ++Ctx->UncoreBusCount;
  }

  Line ("PCU bus=%02x 1E.3_id=%08x", Bus, Id1E3);

  /* 1E.3 CAPID0..CAPID6 + A0, B0, B4 */
  for (I = 0; I < 7; ++I) {
    if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 3, 0x84 + I * 4, &Val)) && Val != MAX_UINT32) {
      Line ("  CAPID%u=%08x", I, Val);
      if (I == 1) {
        Line ("  CAPID1_DECODE bit20_b2p_a4_gate=%u", (Val & BIT20) != 0);
      } else if (I == 4) {
        Line ("  CAPID4_DECODE bit8_gear=%u bit28_sec61e_1ac=%u phys_chop=%u",
              (Val & BIT8) != 0, (Val & BIT28) != 0, (Val >> 6) & 7);
      } else if (I == 5) {
        Line ("  CAPID5_DECODE bit25_hwp=%u bit26_acstate=%u", (Val & BIT25) != 0, (Val & BIT26) != 0);
      }
    }
  }
  RootRead32 (Root, Bus, 30, 3, 0xA0, &V0);
  RootRead32 (Root, Bus, 30, 3, 0xB0, &V1);
  RootRead32 (Root, Bus, 30, 3, 0xB4, &V2);
  Line ("  1E.3 A0=%08x B0_SMT=%08x B4_RESOLVED_CORES=%08x", V0, V1, V2);

  /* 1E.0 */
  if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 0, 0, &Val)) && Val != MAX_UINT32) {
    UINT32 R84, R8C, RC8, RD4, RE4, RE8, REC;
    RootRead32 (Root, Bus, 30, 0, 0x84, &R84);
    RootRead32 (Root, Bus, 30, 0, 0x8C, &R8C);
    RootRead32 (Root, Bus, 30, 0, 0xC8, &RC8);
    RootRead32 (Root, Bus, 30, 0, 0xD4, &RD4);
    RootRead32 (Root, Bus, 30, 0, 0xE4, &RE4);
    RootRead32 (Root, Bus, 30, 0, 0xE8, &RE8);
    RootRead32 (Root, Bus, 30, 0, 0xEC, &REC);
    Line ("  1E.0 id=%08x 84=%08x 8C=%08x C8=%08x D4=%08x E4=%08x E8=%08x EC=%08x",
          Val, R84, R8C, RC8, RD4, RE4, RE8, REC);
  }

  /* 1E.1 (B2P mailbox + BIOS_RESET_CPL) */
  if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 1, 0, &Val)) && Val != MAX_UINT32) {
    UINT32 R68, R74, R78, R8C, R90, R94, R98, RA4, RB0, RE0;
    RootRead32 (Root, Bus, 30, 1, 0x68, &R68);
    RootRead32 (Root, Bus, 30, 1, 0x74, &R74);
    RootRead32 (Root, Bus, 30, 1, 0x78, &R78);
    RootRead32 (Root, Bus, 30, 1, 0x8C, &R8C);
    RootRead32 (Root, Bus, 30, 1, 0x90, &R90);
    RootRead32 (Root, Bus, 30, 1, 0x94, &R94);
    RootRead32 (Root, Bus, 30, 1, 0x98, &R98);
    RootRead32 (Root, Bus, 30, 1, 0xA4, &RA4);
    RootRead32 (Root, Bus, 30, 1, 0xB0, &RB0);
    RootRead32 (Root, Bus, 30, 1, 0xE0, &RE0);
    Line ("  1E.1 id=%08x 68=%08x 74=%08x 78=%08x 8C_B2P_DATA=%08x 90_B2P_IF=%08x",
          Val, R68, R74, R78, R8C, R90);
    Line ("  1E.1 94_RST_CPL=%08x (cpl0=%u cpl1=%u cpl2=%u cpl3=%u cpl4=%u pcode_done=%x) 98=%08x A4=%08x B0=%08x E0=%08x",
          R94, (R94 & BIT0) != 0, (R94 & BIT1) != 0, (R94 & BIT2) != 0, (R94 & BIT3) != 0, (R94 & BIT4) != 0,
          (R94 >> 8) & 0x1F, R98, RA4, RB0, RE0);
  }

  /* 1E.2 */
  if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 2, 0, &Val)) && Val != MAX_UINT32) {
    UINT32 R64, R70, R7C, R88, R90, REC;
    RootRead32 (Root, Bus, 30, 2, 0x64, &R64);
    RootRead32 (Root, Bus, 30, 2, 0x70, &R70);
    RootRead32 (Root, Bus, 30, 2, 0x7C, &R7C);
    RootRead32 (Root, Bus, 30, 2, 0x88, &R88);
    RootRead32 (Root, Bus, 30, 2, 0x90, &R90);
    RootRead32 (Root, Bus, 30, 2, 0xEC, &REC);
    Line ("  1E.2 id=%08x 64=%08x 70=%08x 7C=%08x 88=%08x 90=%08x EC=%08x",
          Val, R64, R70, R7C, R88, R90, REC);
  }

  /* 1E.4 */
  if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 4, 0, &Val)) && Val != MAX_UINT32) {
    UINT32 R70, R84;
    RootRead32 (Root, Bus, 30, 4, 0x70, &R70);
    RootRead32 (Root, Bus, 30, 4, 0x84, &R84);
    Line ("  1E.4 id=%08x 70=%08x 84=%08x", Val, R70, R84);
  }

  /* 1F.0 VCU */
  if (!EFI_ERROR (RootRead32 (Root, Bus, 31, 0, 0, &Val)) && Val != MAX_UINT32) {
    if (Slot < ARRAY_SIZE (Ctx->VcuPresent) && (Val & 0xFFFFU) == 0x8086U) {
      Ctx->VcuPresent[Slot] = TRUE;
    }
    Line ("  VCU_1F.0 present=1 id=%08x", Val);
    for (I = 0; I < 0x80; I += 16) {
      RootRead32 (Root, Bus, 31, 0, I,      &V0);
      RootRead32 (Root, Bus, 31, 0, I + 4,  &V1);
      RootRead32 (Root, Bus, 31, 0, I + 8,  &V2);
      RootRead32 (Root, Bus, 31, 0, I + 12, &V3);
      Line ("    VCU+%02x: %08x %08x %08x %08x", I, V0, V1, V2, V3);
    }
  } else {
    Line ("  VCU_1F.0 present=0 id=%08x", Val);
  }

  /* 10.7 UBOX Scratchpads (0x40..0x7C, incl. 0x68 where SEC stored 0x61E << 2) */
  if (!EFI_ERROR (RootRead32 (Root, Bus, 16, 7, 0, &Val)) && Val != MAX_UINT32) {
    Line ("  UBOX_10.7 id=%08x", Val);
    for (I = 0x40; I < 0x80; I += 16) {
      RootRead32 (Root, Bus, 16, 7, I,      &V0);
      RootRead32 (Root, Bus, 16, 7, I + 4,  &V1);
      RootRead32 (Root, Bus, 16, 7, I + 8,  &V2);
      RootRead32 (Root, Bus, 16, 7, I + 12, &V3);
      Line ("    UBOX+%02x: %08x %08x %08x %08x", I, V0, V1, V2, V3);
      if (I == 0x60) {
        Line ("    UBOX_68_SEC_61E_BITS raw=%08x bits3_2=%u", V2, (V2 >> 2) & 3);
      }
    }
  }
}

VOID ProbePlatformReadOnly (SWEEP_CTX *Ctx)
{
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root;
  UINT32 Bus, Id, Pm, Acpi, Pmcon1, Pmcon3;
  UINT32 Hfs, Gmes, Hgs, Sh1, Sh2;

  Root = FindSeg0Root ();
  if (Root == NULL) {
    Line ("PCI root_bridge_seg0=unavailable");
    return;
  }

  /* PCH LPC 00:1F.0 */
  if (!EFI_ERROR (RootRead32 (Root, 0, 31, 0, 0, &Id)) && Id != MAX_UINT32) {
    RootRead32 (Root, 0, 31, 0, 0x40, &Pm);
    RootRead32 (Root, 0, 31, 0, 0x44, &Acpi);
    RootRead32 (Root, 0, 31, 0, 0xA0, &Pmcon1);
    RootRead32 (Root, 0, 31, 0, 0xA4, &Pmcon3);
    Line ("PCH_LPC id=%08x pmbase=%08x acpi_cntl=%08x pmcon1=%08x pmcon3=%08x",
          Id, Pm, Acpi, Pmcon1, Pmcon3);
    if ((Id == 0x8D478086U || Id == 0x8D448086U || Id == 0x8D488086U) &&
        (Acpi & BIT7) != 0 && Acpi != MAX_UINT32 && (Pm & 0xFF81U) == 0x401U) {
      Ctx->PmBase = 0x400;
      Line ("PCH_PMBASE verified=1 base=%04x watchdog=%08x", Ctx->PmBase, IoRead32 (Ctx->PmBase + 0x54));
    }
  }

  /* MEI 00:16.0 */
  if (!EFI_ERROR (RootRead32 (Root, 0, 22, 0, 0, &Id)) && Id != MAX_UINT32) {
    RootRead32 (Root, 0, 22, 0, 0x40, &Hfs);
    RootRead32 (Root, 0, 22, 0, 0x48, &Gmes);
    RootRead32 (Root, 0, 22, 0, 0x4C, &Hgs);
    RootRead32 (Root, 0, 22, 0, 0x60, &Sh1);
    RootRead32 (Root, 0, 22, 0, 0x64, &Sh2);
    Line ("MEI id=%08x HFS=%08x GMES=%08x H_GS=%08x SHDW1=%08x SHDW2=%08x shdw_gear=%u",
          Id, Hfs, Gmes, Hgs, Sh1, Sh2, Sh1 & 7);
  } else {
    Line ("MEI present=0 id=%08x", Id);
  }

  /* Scan all buses for Grantley PCU 1E.3 */
  for (Bus = 0; Bus <= 255; ++Bus) {
    if (!EFI_ERROR (RootRead32 (Root, Bus, 30, 3, 0, &Id)) && IsGrantleyId (Id)) {
      DumpPcuSocket (Root, Bus, Id, Ctx);
    }
  }
  Line ("PCU_SUMMARY sockets=%u", Ctx->UncoreBusCount);
  Checkpoint ();
}

STATIC VOID B2pExecReadOnly (
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root,
  UINT32 Bus,
  UINT32 Cmd,
  CONST CHAR8 *Label
)
{
  UINT32 Iface = 0, Data = 0, Poll;

  if (EFI_ERROR (RootRead32 (Root, Bus, 30, 1, 0x90, &Iface)) || Iface == MAX_UINT32) {
    Line ("B2P bus=%02x label=%a cmd=%02x ok=0 err=pci_read", Bus, Label, Cmd);
    return;
  }
  for (Poll = 0; Poll < B2P_MAX_POLLS && (Iface & BIT31) != 0; ++Poll) {
    gBS->Stall (10);
    RootRead32 (Root, Bus, 30, 1, 0x90, &Iface);
  }
  if ((Iface & BIT31) != 0) {
    Line ("B2P bus=%02x label=%a cmd=%02x ok=0 pre_busy=1 iface=%08x", Bus, Label, Cmd, Iface);
    return;
  }
  RootWrite32 (Root, Bus, 30, 1, 0x8C, 0);
  RootWrite32 (Root, Bus, 30, 1, 0x90, BIT31 | (Cmd & 0x7FFFFFFFU));
  for (Poll = 1; Poll <= B2P_MAX_POLLS; ++Poll) {
    gBS->Stall (10);
    RootRead32 (Root, Bus, 30, 1, 0x90, &Iface);
    if ((Iface & BIT31) == 0) {
      RootRead32 (Root, Bus, 30, 1, 0x8C, &Data);
      Line ("B2P bus=%02x label=%a cmd=%02x ok=1 polls=%u status=%02x iface=%08x data=%08x",
            Bus, Label, Cmd, Poll, Iface & 0xFFU, Iface, Data);
      return;
    }
  }
  Line ("B2P bus=%02x label=%a cmd=%02x ok=0 timeout=1 polls=%u iface=%08x",
        Bus, Label, Cmd, B2P_MAX_POLLS, Iface);
}

VOID RunB2pReadSweep (SWEEP_CTX *Ctx)
{
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root = FindSeg0Root ();
  UINT32 I;
  if (Root == NULL || Ctx->UncoreBusCount == 0) {
    Line ("B2P skipped=1 reason=no_pcu");
    return;
  }
  for (I = 0; I < Ctx->UncoreBusCount; ++I) {
    UINT32 Bus = Ctx->UncoreBuses[I];
    B2pExecReadOnly (Root, Bus, 0x05, "read_pcu_misc_config");
    B2pExecReadOnly (Root, Bus, 0x87, "read_vr_caps_87");
    Checkpoint ();
  }
}

STATIC BOOLEAN VcuSend (
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root,
  UINT32 Bus,
  UINT32 Cmd,
  UINT32 InData,
  UINT32 *OutIface,
  UINT32 *OutData,
  UINT32 *OutPolls
)
{
  UINT32 Iface = 0, Poll;
  *OutIface = MAX_UINT32;
  *OutData = MAX_UINT32;
  *OutPolls = 0;

  if (EFI_ERROR (RootRead32 (Root, Bus, 31, 0, 0x40, &Iface)) || Iface == MAX_UINT32) {
    return FALSE;
  }
  for (Poll = 0; Poll < VCU_MAX_POLLS && (Iface & BIT31) != 0; ++Poll) {
    gBS->Stall (10);
    RootRead32 (Root, Bus, 31, 0, 0x40, &Iface);
  }
  if ((Iface & BIT31) != 0) {
    *OutIface = Iface;
    return FALSE;
  }
  RootWrite32 (Root, Bus, 31, 0, 0x44, InData);
  RootWrite32 (Root, Bus, 31, 0, 0x40, BIT31 | (Cmd & 0x7FFFFFFFU));
  for (Poll = 1; Poll <= VCU_MAX_POLLS; ++Poll) {
    gBS->Stall (10);
    RootRead32 (Root, Bus, 31, 0, 0x40, &Iface);
    if ((Iface & BIT31) == 0) {
      RootRead32 (Root, Bus, 31, 0, 0x44, OutData);
      *OutIface = Iface;
      *OutPolls = Poll;
      return TRUE;
    }
  }
  *OutIface = Iface;
  *OutPolls = VCU_MAX_POLLS;
  return FALSE;
}

VOID RunVcuReadSweep (SWEEP_CTX *Ctx)
{
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root = FindSeg0Root ();
  UINT32 I;

  if (Root == NULL || Ctx->UncoreBusCount == 0) {
    Line ("VCU skipped=1 reason=no_pcu");
    return;
  }
  for (I = 0; I < Ctx->UncoreBusCount; ++I) {
    UINT32 Bus = Ctx->UncoreBuses[I];
    UINT32 Iface, Data, Polls;
    BOOLEAN Ok;
    if (!Ctx->VcuPresent[I]) {
      Line ("VCU bus=%02x skipped=1 reason=not_present", Bus);
      continue;
    }
    /* Read-only OpenSeq(0x50001) immediately followed by CloseSeq(0x03) — no PLL trim writes */
    Ok = VcuSend (Root, Bus, 0x01, 0x00050001U, &Iface, &Data, &Polls);
    Line ("VCU bus=%02x op=open_seq_50001 ok=%u polls=%u status=%04x iface=%08x data=%08x",
          Bus, Ok, Polls, Iface & 0xFFFFU, Iface, Data);
    if (Ok) {
      Ok = VcuSend (Root, Bus, 0x03, 0x00000000U, &Iface, &Data, &Polls);
      Line ("VCU bus=%02x op=close_seq_03 ok=%u polls=%u status=%04x iface=%08x data=%08x",
            Bus, Ok, Polls, Iface & 0xFFFFU, Iface, Data);
    }
    Checkpoint ();
  }
}

STATIC VOID DumpSmbusByteRange (EFI_SMBUS_HC_PROTOCOL *Bus, UINT8 Addr7)
{
  EFI_SMBUS_DEVICE_ADDRESS Dev = {0};
  UINT8 Bytes[32];
  BOOLEAN Ok[32];
  CHAR8 Row[96];
  UINTN Reg, Good = 0, Len;
  EFI_STATUS Status;

  Dev.SmbusDeviceAddress = Addr7;
  for (Reg = 0; Reg < 32; ++Reg) {
    Len = 1;
    Bytes[Reg] = 0;
    Status = Bus->Execute (Bus, Dev, Reg, EfiSmbusReadByte, FALSE, &Len, &Bytes[Reg]);
    Ok[Reg] = (BOOLEAN)(!EFI_ERROR (Status) && Len == 1);
    if (Ok[Reg]) {
      ++Good;
    }
  }
  Line ("SMBUS_BYTES addr=%02x ok_count=%u/32", Addr7, (UINT32)Good);
  if (Good == 0) {
    return;
  }
  for (Reg = 0; Reg < 32; Reg += 16) {
    UINTN J, Pos = 0;
    for (J = 0; J < 16; ++J) {
      if (Ok[Reg + J]) {
        Pos += AsciiSPrint (Row + Pos, sizeof (Row) - Pos, "%02x ", Bytes[Reg + J]);
      } else {
        Pos += AsciiSPrint (Row + Pos, sizeof (Row) - Pos, "-- ");
      }
    }
    Line ("  SMBUS_%02x+%02x: %a", Addr7, (UINT32)Reg, Row);
  }
}

VOID ProbeSmbusReadOnly (SWEEP_CTX *Ctx)
{
  EFI_SMBUS_HC_PROTOCOL *Bus = NULL;
  EFI_SMBUS_DEVICE_ADDRESS Dev = {0};
  EFI_STATUS Status;
  UINT8 Block[32];
  CHAR8 Hex[100];
  UINTN Addr, Len, I, Found = 0;

  (VOID)Ctx;
  Status = gBS->LocateProtocol (&gEfiSmbusHcProtocolGuid, NULL, (VOID **)&Bus);
  if (EFI_ERROR (Status) || Bus == NULL) {
    Line ("SMBUS protocol=unavailable status=%r", Status);
    return;
  }

  /* 1. Clock candidate BlockReads 0x69..0x6F */
  for (Addr = 0x69; Addr <= 0x6F; ++Addr) {
    Dev.SmbusDeviceAddress = Addr;
    Len = sizeof (Block);
    ZeroMem (Block, sizeof (Block));
    Status = Bus->Execute (Bus, Dev, 0, EfiSmbusReadBlock, FALSE, &Len, Block);
    if (EFI_ERROR (Status) || Len == 0 || Len > sizeof (Block)) {
      Line ("SMBUS_BLK addr=%02x status=%r len=%u", (UINT32)Addr, Status, (UINT32)Len);
      continue;
    }
    for (I = 0; I < Len; ++I) {
      AsciiSPrint (Hex + I * 3, 4, "%02x ", Block[I]);
    }
    Line ("SMBUS_BLK addr=%02x len=%u data=%a", (UINT32)Addr, (UINT32)Len, Hex);
  }

  /* 2. Full 0x00..0x1F byte dump of UD4P clock ICs 0x6A (9DB633) and 0x6D (IDT 6V49322 candidate) */
  DumpSmbusByteRange (Bus, 0x6A);
  DumpSmbusByteRange (Bus, 0x6D);

  /* 3. Read-only bus scan (skipping SPD EEPROMs 0x50..0x57 and ARP 0x61) for VRM PMBus / sensors */
  for (Addr = 0x08; Addr <= 0x77; ++Addr) {
    UINT8 Val = 0;
    if ((Addr >= 0x50 && Addr <= 0x57) || Addr == 0x61) {
      continue;
    }
    Dev.SmbusDeviceAddress = Addr;
    Len = 1;
    Status = Bus->Execute (Bus, Dev, 0, EfiSmbusReadByte, FALSE, &Len, &Val);
    if (!EFI_ERROR (Status) && Len == 1) {
      ++Found;
      Line ("SMBUS_SCAN addr=%02x byte0=%02x", (UINT32)Addr, Val);
      if (Addr != 0x6A && Addr != 0x6D) {
        /* Read-only PMBus MFR_ID (0x99) and MFR_MODEL (0x9A) check */
        STATIC CONST UINT8 PmbusCmds[2] = {0x99, 0x9A};
        UINTN K;
        for (K = 0; K < 2; ++K) {
          Len = sizeof (Block);
          ZeroMem (Block, sizeof (Block));
          if (!EFI_ERROR (Bus->Execute (Bus, Dev, PmbusCmds[K], EfiSmbusReadBlock, FALSE, &Len, Block)) &&
              Len > 0 && Len <= sizeof (Block)) {
            for (I = 0; I < Len; ++I) {
              AsciiSPrint (Hex + I * 3, 4, "%02x ", Block[I]);
            }
            Line ("  SMBUS_PMBUS addr=%02x cmd=%02x len=%u data=%a",
                  (UINT32)Addr, PmbusCmds[K], (UINT32)Len, Hex);
          }
        }
      }
    }
  }
  Line ("SMBUS_SCAN_SUMMARY responders=%u", (UINT32)Found);
  Checkpoint ();
}

#define PM_HZ 3579545ULL

STATIC UINT64 ScaleRate (UINT64 Delta, UINT32 Ticks)
{
  if (Ticks == 0 || Delta > MAX_UINT64 / PM_HZ) {
    return 0;
  }
  return (Delta * PM_HZ) / Ticks;
}

VOID MeasurePmClock (SWEEP_CTX *Ctx)
{
  UINT16 Port;
  UINT8 Base = 0;
  UINT32 W;

  if (Ctx->PmBase == 0) {
    Line ("CLOCK skipped=1 reason=no_verified_pmbase");
    return;
  }
  Port = Ctx->PmBase + 8;
  if (Ctx->PlatformInfoValid) {
    Base = (UINT8)((Ctx->PlatformInfo >> 8) & 0xFFU);
  }
  for (W = 0; W < 3; ++W) {
    UINT32 T0, T1, Ticks;
    UINT64 Tsc0, Tsc1, Ap0, Ap1, Mp0, Mp1, Ps0, Ps1, Pc0, Pc1, Lim0, Lim1;
    BOOLEAN ApOk, MpOk;

    T0 = IoRead32 (Port) & 0xFFFFFFU;
    Tsc0 = Stamp ();
    ApOk = GuardedRead (0xE8, &Ap0);
    MpOk = GuardedRead (0xE7, &Mp0);
    GuardedRead (0x198, &Ps0);
    GuardedRead (0x199, &Pc0);
    GuardedRead (0x690, &Lim0);

    if (EFI_ERROR (gBS->Stall (75000))) {
      break;
    }

    T1 = IoRead32 (Port) & 0xFFFFFFU;
    Tsc1 = Stamp ();
    ApOk &= GuardedRead (0xE8, &Ap1);
    MpOk &= GuardedRead (0xE7, &Mp1);
    GuardedRead (0x198, &Ps1);
    GuardedRead (0x199, &Pc1);
    GuardedRead (0x690, &Lim1);

    Ticks = (T1 - T0) & 0xFFFFFFU;
    if (Ticks < PM_HZ / 100 || Ticks > PM_HZ / 2) {
      Line ("CLOCK_WIN idx=%u invalid_pm_ticks=%u", W, Ticks);
      continue;
    }
    {
      UINT64 TscHz = ScaleRate (Tsc1 - Tsc0, Ticks);
      UINT64 BclkHz = Base ? (TscHz / Base) : 0;
      UINT64 ApHz = ApOk ? ScaleRate (Ap1 - Ap0, Ticks) : 0;
      UINT64 MpHz = MpOk ? ScaleRate (Mp1 - Mp0, Ticks) : 0;
      UINT64 RatioX1000 = (ApOk && MpOk && Base && (Mp1 - Mp0) != 0)
        ? (((Ap1 - Ap0) * Base * 1000ULL + (Mp1 - Mp0) / 2ULL) / (Mp1 - Mp0))
        : 0;
      Line ("CLOCK_WIN idx=%u pm_ticks=%u tsc_Hz=%lu bclk_est_Hz=%lu aperf_Hz=%lu mperf_Hz=%lu busy_ratio_x1000=%lu 198=%04x->%04x 199=%04x->%04x 690=%08x->%08x",
            W, Ticks, TscHz, BclkHz, ApHz, MpHz, RatioX1000,
            (UINT32)(Ps0 & 0xFFFF), (UINT32)(Ps1 & 0xFFFF),
            (UINT32)(Pc0 & 0xFFFF), (UINT32)(Pc1 & 0xFFFF),
            (UINT32)Lim0, (UINT32)Lim1);
    }
  }
  Checkpoint ();
}
