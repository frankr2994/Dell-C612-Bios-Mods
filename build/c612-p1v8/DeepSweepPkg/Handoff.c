/** Safe HOB list walker: decodes V4PeiProbe GUID HOB and F23c stock clock/OC HOB. */
#include "Probe.h"
#include <PiDxe.h>
#include <Guid/HobList.h>

STATIC CONST EFI_GUID mV4PeiProbeHobGuid = V4_PEI_PROBE_HOB_GUID;
STATIC CONST EFI_GUID mF23cClockHobGuid  = {0x9EBF6CC1,0xB7CD,0x4D6D,{0xAA,0xC9,0x66,0x57,0x55,0x18,0x3A,0x18}};

STATIC UINT32 Dword (CONST UINT8 *Data, UINTN Off)
{
  return ReadUnaligned32 ((CONST UINT32 *)(Data + Off));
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

STATIC BOOLEAN FindPeiMsr (CONST V4_PEI_SNAPSHOT *Snap, UINT32 Msr, UINT64 *Val)
{
  UINTN I;
  for (I = 0; I < V4_PEI_MSR_COUNT; ++I) {
    if (Snap->Msrs[I].Msr == Msr && Snap->Msrs[I].Valid) {
      *Val = Snap->Msrs[I].Value;
      return TRUE;
    }
  }
  *Val = 0;
  return FALSE;
}

VOID DecodeV4PeiHob (CONST V4_PEI_PROBE_HOB *Hob, CONST SWEEP_CTX *Ctx)
{
  UINT32 CalcSum = V4PeiHobComputeChecksum (Hob);
  UINTN S, I;

  Line ("PEI_HOB found=1 magic=%08x ver=%u size=%u expected=%u cksum=%08x calc=%08x valid=%u",
        Hob->Magic, Hob->Version, Hob->StructSize, (UINT32)sizeof (*Hob),
        Hob->Checksum, CalcSum,
        (Hob->Magic == V4_PEI_HOB_MAGIC && Hob->Version == V4_PEI_HOB_VERSION &&
         Hob->StructSize == sizeof (*Hob) && Hob->Checksum == CalcSum) ? 1 : 0);

  if (Hob->Magic != V4_PEI_HOB_MAGIC || Hob->Version != V4_PEI_HOB_VERSION ||
      Hob->StructSize != sizeof (*Hob) || Hob->Checksum != CalcSum) {
    return;
  }

  for (S = 0; S < 2; ++S) {
    CONST V4_PEI_SNAPSHOT *Snap = &Hob->Snapshots[S];
    CONST CHAR8 *Tag = (S == 0) ? "PEI_PRE_DRAM" : "PEI_POST_DRAM";
    Line ("%a valid=%u stage=%u guard=%u gp_selftest=%u cpuid=%08x uncore_bus=%02x src=%u boot_mode=%08x tsc=%lu",
          Tag, Snap->Valid, Snap->Stage, Snap->GuardOk, Snap->GpSelfTestRecovered,
          Snap->Cpuid1Eax, Snap->UncoreBus, Snap->UncoreBusSource, Snap->BootMode, Snap->Tsc);
    if (!Snap->Valid) {
      continue;
    }
    for (I = 0; I < V4_PEI_MSR_COUNT; ++I) {
      if (Snap->Msrs[I].Msr == 0) {
        continue;
      }
      if (Snap->Msrs[I].Valid) {
        Line ("  %a_MSR %03x valid=1 value=%016lx", Tag, Snap->Msrs[I].Msr, Snap->Msrs[I].Value);
      } else {
        Line ("  %a_MSR %03x valid=0 fault=GP", Tag, Snap->Msrs[I].Msr);
      }
    }
    Line ("  %a_1E0 id=%08x 84=%08x 8C=%08x C8=%08x D4=%08x E4=%08x E8=%08x EC=%08x",
          Tag, Snap->Pcu1E0VidDid, Snap->Pcu1E0_84, Snap->Pcu1E0_8C, Snap->Pcu1E0_C8,
          Snap->Pcu1E0_D4, Snap->Pcu1E0_E4, Snap->Pcu1E0_E8, Snap->Pcu1E0_EC);
    Line ("  %a_1E1 id=%08x 8C=%08x 90=%08x 94_RST_CPL=%08x (cpl1=%u cpl2=%u cpl3=%u cpl4=%u) 98=%08x A4=%08x B0=%08x E0=%08x",
          Tag, Snap->Pcu1E1VidDid, Snap->Pcu1E1_8C, Snap->Pcu1E1_90, Snap->Pcu1E1_94,
          (Snap->Pcu1E1_94 & BIT1) != 0, (Snap->Pcu1E1_94 & BIT2) != 0,
          (Snap->Pcu1E1_94 & BIT3) != 0, (Snap->Pcu1E1_94 & BIT4) != 0,
          Snap->Pcu1E1_98, Snap->Pcu1E1_A4, Snap->Pcu1E1_B0, Snap->Pcu1E1_E0);
    Line ("  %a_1E2 id=%08x 64=%08x 70=%08x 7C=%08x 88=%08x 90=%08x EC=%08x",
          Tag, Snap->Pcu1E2VidDid, Snap->Pcu1E2_64, Snap->Pcu1E2_70, Snap->Pcu1E2_7C,
          Snap->Pcu1E2_88, Snap->Pcu1E2_90, Snap->Pcu1E2_EC);
    Line ("  %a_CAPID id=%08x 0=%08x 1=%08x 2=%08x 3=%08x 4=%08x (b8=%u b28=%u) 5=%08x 6=%08x A0=%08x B0=%08x B4=%08x",
          Tag, Snap->Pcu1E3VidDid, Snap->Capid[0], Snap->Capid[1], Snap->Capid[2], Snap->Capid[3],
          Snap->Capid[4], (Snap->Capid[4] & BIT8) != 0, (Snap->Capid[4] & BIT28) != 0,
          Snap->Capid[5], Snap->Capid[6], Snap->Pcu1E3_A0, Snap->Pcu1E3_B0, Snap->Pcu1E3_B4);
    Line ("  %a_1E4 id=%08x 70=%08x 84=%08x | VCU_1F0 id=%08x 40=%08x 44=%08x 48=%08x 4C=%08x",
          Tag, Snap->Pcu1E4VidDid, Snap->Pcu1E4_70, Snap->Pcu1E4_84,
          Snap->Vcu1F0VidDid, Snap->Vcu1F0_40, Snap->Vcu1F0_44, Snap->Vcu1F0_48, Snap->Vcu1F0_4C);
    Line ("  %a_UBOX id=%08x 40=%08x 5C=%08x 68_SEC61E=%08x (bits3_2=%u) 7C=%08x",
          Tag, Snap->Ubox107VidDid, Snap->UboxScratch[0], Snap->UboxScratch[7],
          Snap->UboxScratch[10], (Snap->UboxScratch[10] >> 2) & 3, Snap->UboxScratch[15]);
    Line ("  %a_PCH MEI=%08x HFS=%08x GMES=%08x H_GS=%08x SHDW1=%08x SHDW2=%08x | LPC=%08x PMCON1=%08x PMCON3=%08x",
          Tag, Snap->Mei00160VidDid, Snap->MeiHfs, Snap->MeiGmes, Snap->MeiHgs,
          Snap->MeiShdw1, Snap->MeiShdw2, Snap->Lpc001F0VidDid, Snap->LpcGenPmcon1, Snap->LpcGenPmcon3);
    Line ("  %a_MAILBOX ran=%u b2p05_ok=%u status=%02x data=%08x | b2p87_ok=%u status=%02x data=%08x",
          Tag, Snap->MailboxRan,
          Snap->B2pReadMisc.Valid, Snap->B2pReadMisc.Status, Snap->B2pReadMisc.Data,
          Snap->B2pRead87.Valid, Snap->B2pRead87.Status, Snap->B2pRead87.Data);
    if (Snap->MailboxRan) {
      for (I = 0; I < V4_PEI_OCMB_COUNT; ++I) {
        CONST V4_PEI_OCMB_ENTRY *E = &Snap->Ocmb[I];
        if (E->Cmd == 0) {
          continue;
        }
        Line ("  %a_OCMB idx=%u cmd=%02x p1=%02x p2=%02x flags=%02x polls=%u status=%02x data=%08x raw=%016lx",
              Tag, (UINT32)I, E->Cmd, E->Param1, E->Param2, E->Flags, E->Polls, E->Status, E->Data, E->Raw);
      }
    }
  }

  /* Summary comparison across Pre-DRAM -> Post-DRAM -> DXE */
  if (Ctx != NULL) {
    UINT64 Pre61E = 0, Post61E = 0, Pre194 = 0, Post194 = 0;
    BOOLEAN Pre61EOk  = Hob->Snapshots[0].Valid && FindPeiMsr (&Hob->Snapshots[0], 0x61E, &Pre61E);
    BOOLEAN Post61EOk = Hob->Snapshots[1].Valid && FindPeiMsr (&Hob->Snapshots[1], 0x61E, &Post61E);
    BOOLEAN Pre194Ok  = Hob->Snapshots[0].Valid && FindPeiMsr (&Hob->Snapshots[0], 0x194, &Pre194);
    BOOLEAN Post194Ok = Hob->Snapshots[1].Valid && FindPeiMsr (&Hob->Snapshots[1], 0x194, &Post194);
    Line ("PEI_VS_DXE 61E_pre=%u(%lx) 61E_post=%u(%lx) 61E_dxe=%u(%lx) | 194_pre=%u(%lx) 194_post=%u(%lx) 194_dxe=%lx | cpl_pre=%08x cpl_post=%08x",
          Pre61EOk, Pre61E, Post61EOk, Post61E, Ctx->Dxe61EValid, Ctx->Dxe61EValue,
          Pre194Ok, Pre194, Post194Ok, Post194, Ctx->DxeFlexRatio,
          Hob->Snapshots[0].Pcu1E1_94, Hob->Snapshots[1].Pcu1E1_94);
  }
}

STATIC VOID DecodeF23cClockHob (CONST UINT8 *Record, UINT16 Length)
{
  if (Length != 0x2400) {
    Line ("F23C_HOB bad_length=%x expected=2400", Length);
    return;
  }
  /* HOB+0x1C maps to GenericComponentPei context +0x5CD8 -> +0x63EC = HOB+0x0730 */
  Line ("F23C_HOB flags=%08x clock_flags=%02x reject=%u base_cap=%u gear_cap=%u bins=%u rdimm_19D=%02x oc_caps_63EC=%08x raw_6368=%02x raw_63E4=%08x",
        Dword (Record, 0x23CC), Record[0x6C8], Record[0x6C9], Record[0x6D7], Record[0x6D8], Record[0x6D2],
        Record[0x222C + 0x19D], Dword (Record, 0x1C + 0x63EC - 0x5CD8),
        Record[0x1C + 0x6368 - 0x5CD8], Dword (Record, 0x1C + 0x63E4 - 0x5CD8));
}

VOID ProbeHandoffHobs (SWEEP_CTX *Ctx)
{
  CONST UINT8 *List = NULL;
  UINTN I, Bound, Offset = 0;
  BOOLEAN FoundPei = FALSE, FoundF23c = FALSE;

  for (I = 0; I < gST->NumberOfTableEntries; ++I) {
    if (CompareGuid (&gST->ConfigurationTable[I].VendorGuid, &gEfiHobListGuid)) {
      List = gST->ConfigurationTable[I].VendorTable;
      break;
    }
  }
  Bound = DataExtent (List);
  if (List == NULL || Bound < sizeof (EFI_HOB_HANDOFF_INFO_TABLE) ||
      ReadUnaligned16 ((CONST UINT16 *)List) != EFI_HOB_TYPE_HANDOFF ||
      ReadUnaligned16 ((CONST UINT16 *)(List + 2)) != sizeof (EFI_HOB_HANDOFF_INFO_TABLE)) {
    Line ("HOB_WALK unavailable=1 bound=%u", (UINT32)Bound);
    return;
  }

  Line ("HOB_WALK mapped_bytes=%u boot_mode=%08x", (UINT32)Bound, Dword (List, 12));
  while (Bound - Offset >= sizeof (EFI_HOB_GENERIC_HEADER)) {
    CONST UINT8 *Rec = List + Offset;
    UINT16 Type = ReadUnaligned16 ((CONST UINT16 *)Rec);
    UINT16 Length = ReadUnaligned16 ((CONST UINT16 *)(Rec + 2));
    if (Length < 8 || Length > Bound - Offset || (Length & 7) != 0) {
      Line ("HOB_WALK stop=malformed offset=%x len=%x", (UINT32)Offset, Length);
      break;
    }
    if (Type == EFI_HOB_TYPE_END_OF_HOB_LIST) {
      break;
    }
    if (Type == EFI_HOB_TYPE_GUID_EXTENSION && Length >= sizeof (EFI_HOB_GUID_TYPE)) {
      CONST EFI_GUID *G = (CONST EFI_GUID *)(Rec + 8);
      if (CompareGuid (G, &mV4PeiProbeHobGuid)) {
        FoundPei = TRUE;
        if (Length >= sizeof (EFI_HOB_GUID_TYPE) + sizeof (V4_PEI_PROBE_HOB)) {
          DecodeV4PeiHob ((CONST V4_PEI_PROBE_HOB *)(Rec + sizeof (EFI_HOB_GUID_TYPE)), Ctx);
        } else {
          Line ("PEI_HOB found=1 short_length=%u expected>=%u",
                Length, (UINT32)(sizeof (EFI_HOB_GUID_TYPE) + sizeof (V4_PEI_PROBE_HOB)));
        }
      } else if (CompareGuid (G, &mF23cClockHobGuid)) {
        FoundF23c = TRUE;
        DecodeF23cClockHob (Rec, Length);
      }
    }
    Offset += Length;
  }
  if (!FoundPei) {
    Line ("PEI_HOB found=0 (normal on stock F23c / rev-0 without V4PeiProbe)");
  }
  if (!FoundF23c) {
    Line ("F23C_HOB found=0");
  }
  Checkpoint ();
}
