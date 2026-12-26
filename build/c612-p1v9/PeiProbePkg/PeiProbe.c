/** V4PeiProbe 1.0 — XIP-safe IA32 PEIM (ZERO writable globals!).
 *
 *  Stage 0 (EntryPoint, APRIORI #12): runs BEFORE GenericComponentPei, MeUma, and UncoreInitPeim
 *    (Pre-DRAM, Pre-RST_CPL1). Captures #GP-guarded MSRs (incl. 0x61E), Uncore PCU/CAPID/VCU/UBOX,
 *    PCH MEI/LPC, and read-only OC Mailbox (0x150) + B2P (0x05/0x87) into a GUID HOB.
 *  Stage 1 (gEfiPeiMemoryDiscoveredPpiGuid callback): runs Post-DRAM / Post-RST_CPL1 / Pre-DXE
 *    and appends Snapshots[1] to the migrated GUID HOB in permanent RAM.
 */
#include <PiPei.h>
#include <Ppi/MemoryDiscovered.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include "PeiProbeHob.h"

#define V4_SIG_PROD   0x000406F1U
#define V4_SIG_A0     0x000406F0U
#define V3_SIG_PROD   0x000306F2U
#define V3_SIG_A0     0x000306F1U

#define PEI_MBOX_MAX_POLLS 100U

#pragma pack(1)
typedef struct {
  UINT16 OffsetLow;
  UINT16 Selector;
  UINT8  Zero;
  UINT8  Attributes;
  UINT16 OffsetHigh;
} IDT_GATE32;
#pragma pack()

BOOLEAN EFIAPI PeiReadMsrSafe (UINT32 Msr, UINT64 *Out, UINT32 PrevGp);
BOOLEAN EFIAPI PeiOcmbReadCmdSafe (UINT32 InterfaceLow24, UINT32 PrevGp);
VOID    EFIAPI PeiTrapGp (VOID);

STATIC CONST EFI_GUID mV4PeiProbeHobGuid = V4_PEI_PROBE_HOB_GUID;

STATIC CONST UINT32 mPeiMsrs[V4_PEI_MSR_COUNT] = {
  0x08B, /* BIOS_SIGN_ID */
  0x0CE, /* PLATFORM_INFO */
  0x150, /* OC_MAILBOX_SNAP */
  0x194, /* FLEX_RATIO */
  0x198, /* PERF_STATUS */
  0x199, /* PERF_CTL */
  0x1AC, /* TURBO_RATIO_LIMIT3 */
  0x1AD, /* TURBO_RATIO_LIMIT */
  0x1AE, /* TURBO_RATIO_LIMIT1 */
  0x1AF, /* TURBO_RATIO_LIMIT2 */
  0x1FC, /* POWER_CTL */
  0x300, /* UNCORE_BUS_SOURCE */
  0x601, /* VR_CURRENT_CONFIG */
  0x603, /* VR_MISC_603 */
  0x610, /* PKG_POWER_LIMIT */
  0x615, /* PL3_CONTROL */
  0x61E, /* PCIE_PLL_RATIO — critical pre-DRAM gear test! */
  0x620, /* UNCORE_RATIO_LIMIT */
  0x636, /* VR_MISC_CONFIG */
  0x638, /* PP0_POWER_LIMIT */
  0x648, /* CONFIG_TDP_NOMINAL */
  0x649, /* CONFIG_TDP_LEVEL1 */
  0x64A, /* CONFIG_TDP_LEVEL2 */
  0x64B, /* CONFIG_TDP_CONTROL */
  0x64C, /* TURBO_ACTIVATION_RATIO */
  0x690  /* CORE_PERF_LIMIT_REASONS */
};

typedef struct {
  UINT8 Cmd;
  UINT8 P1;
  UINT8 P2;
} PEI_OCMB_SPEC;

STATIC CONST PEI_OCMB_SPEC mPeiOcmbList[V4_PEI_OCMB_COUNT] = {
  {0x01, 0x00, 0x00}, /* OC caps IA Core */
  {0x01, 0x01, 0x00}, /* OC caps GT */
  {0x01, 0x02, 0x00}, /* OC caps Ring */
  {0x01, 0x03, 0x00}, /* OC caps SA */
  {0x01, 0x04, 0x00}, /* OC caps Analog IO */
  {0x02, 0x00, 0x00}, /* Packed max ratios */
  {0x10, 0x00, 0x00}, /* Read V/F IA Core */
  {0x10, 0x02, 0x00}, /* Read V/F Ring */
  {0x10, 0x03, 0x00}, /* Read V/F SA */
  {0x12, 0x00, 0x00}, /* Read SVID config */
  {0x14, 0x00, 0x00}, /* Read Misc Global */
  {0x18, 0x00, 0x00}, /* Read Misc Turbo */
  {0x1A, 0x00, 0x00}, /* Read AVX2 offset */
  {0x1C, 0x00, 0x00}, /* Read Per-Core 0 */
  {0x1C, 0x01, 0x00}  /* Read Per-Core 1 */
};

/* Stack-only private 32-bit IDT guard: zero writable globals! */
STATIC BOOLEAN SetupPrivIdt (
  OUT IDT_GATE32 PrivIdt[32],
  OUT IA32_DESCRIPTOR *OrigDesc,
  OUT IA32_DESCRIPTOR *PrivDesc,
  OUT UINT32 *PrevGp
)
{
  UINTN OrigBytes = 0;
  UINTN CopyBytes;
  UINT32 Handler = (UINT32)(UINTN)PeiTrapGp;

  ZeroMem (PrivIdt, sizeof (IDT_GATE32) * 32);
  AsmReadIdtr (OrigDesc);
  *PrevGp = 0;
  if (OrigDesc->Base != 0 && OrigDesc->Limit >= 7) {
    OrigBytes = (UINTN)OrigDesc->Limit + 1;
    CopyBytes = OrigBytes < (sizeof (IDT_GATE32) * 32) ? OrigBytes : (sizeof (IDT_GATE32) * 32);
    CopyMem (PrivIdt, (CONST VOID *)(UINTN)OrigDesc->Base, CopyBytes);
    if (CopyBytes >= 14 * sizeof (IDT_GATE32) && (PrivIdt[13].Attributes & 0x9E) == 0x8E) {
      *PrevGp = ((UINT32)PrivIdt[13].OffsetHigh << 16) | PrivIdt[13].OffsetLow;
    }
  }
  PrivIdt[13].OffsetLow  = (UINT16)(Handler & 0xFFFFU);
  PrivIdt[13].Selector   = AsmReadCs ();
  PrivIdt[13].Zero       = 0;
  PrivIdt[13].Attributes = 0x8E;
  PrivIdt[13].OffsetHigh = (UINT16)(Handler >> 16);

  PrivDesc->Base  = (UINTN)PrivIdt;
  PrivDesc->Limit = (UINT16)(sizeof (IDT_GATE32) * 32 - 1);
  return TRUE;
}

STATIC BOOLEAN PeiGuardedReadMsr (UINT32 Msr, UINT64 *Out)
{
  IDT_GATE32 PrivIdt[32];
  IA32_DESCRIPTOR OrigDesc, PrivDesc;
  UINT32 PrevGp = 0;
  BOOLEAN IntState, Ok;

  *Out = 0;
  IntState = SaveAndDisableInterrupts ();
  SetupPrivIdt (PrivIdt, &OrigDesc, &PrivDesc, &PrevGp);
  AsmWriteIdtr (&PrivDesc);
  Ok = PeiReadMsrSafe (Msr, Out, PrevGp);
  AsmWriteIdtr (&OrigDesc);
  SetInterruptState (IntState);
  return Ok;
}

STATIC BOOLEAN PeiGuardedOcmbWrite (UINT32 InterfaceLow24)
{
  IDT_GATE32 PrivIdt[32];
  IA32_DESCRIPTOR OrigDesc, PrivDesc;
  UINT32 PrevGp = 0;
  BOOLEAN IntState, Ok;

  IntState = SaveAndDisableInterrupts ();
  SetupPrivIdt (PrivIdt, &OrigDesc, &PrivDesc, &PrevGp);
  AsmWriteIdtr (&PrivDesc);
  Ok = PeiOcmbReadCmdSafe (InterfaceLow24, PrevGp);
  AsmWriteIdtr (&OrigDesc);
  SetInterruptState (IntState);
  return Ok;
}

STATIC UINT32 PciCf8Read32 (UINT32 Bus, UINT32 Dev, UINT32 Func, UINT32 Off)
{
  UINT32 Addr = 0x80000000U | ((Bus & 0xFFU) << 16) | ((Dev & 0x1FU) << 11) |
                ((Func & 0x7U) << 8) | (Off & 0xFCU);
  IoWrite32 (0xCF8, Addr);
  return IoRead32 (0xCFC);
}

STATIC VOID PciCf8Write32 (UINT32 Bus, UINT32 Dev, UINT32 Func, UINT32 Off, UINT32 Val)
{
  UINT32 Addr = 0x80000000U | ((Bus & 0xFFU) << 16) | ((Dev & 0x1FU) << 11) |
                ((Func & 0x7U) << 8) | (Off & 0xFCU);
  IoWrite32 (0xCF8, Addr);
  IoWrite32 (0xCFC, Val);
}

STATIC BOOLEAN IsGrantleyPciId (UINT32 Id)
{
  return (BOOLEAN)((Id & 0xFFFFU) == 0x8086U && ((Id >> 24) == 0x6FU || (Id >> 24) == 0x2FU));
}

STATIC VOID ShortDelay (VOID)
{
  UINTN K;
  for (K = 0; K < 200; ++K) {
    CpuPause ();
  }
}

STATIC VOID QueryPeiOcmb (UINT8 Cmd, UINT8 P1, UINT8 P2, V4_PEI_OCMB_ENTRY *Out)
{
  UINT64 Val = 0;
  UINT32 Iface = (UINT32)Cmd | ((UINT32)P1 << 8) | ((UINT32)P2 << 16);
  UINT32 Poll;

  ZeroMem (Out, sizeof (*Out));
  Out->Cmd = Cmd;
  Out->Param1 = P1;
  Out->Param2 = P2;
  if (!PeiGuardedReadMsr (0x150, &Val)) {
    return;
  }
  for (Poll = 0; Poll < PEI_MBOX_MAX_POLLS && (Val & BIT63) != 0; ++Poll) {
    ShortDelay ();
    if (!PeiGuardedReadMsr (0x150, &Val)) {
      return;
    }
  }
  if ((Val & BIT63) != 0) {
    Out->Flags |= BIT1; /* PreBusy */
    Out->Raw = Val;
    return;
  }
  if (!PeiGuardedOcmbWrite (Iface)) {
    return;
  }
  Out->Flags |= BIT2; /* WriteOk */
  for (Poll = 1; Poll <= PEI_MBOX_MAX_POLLS; ++Poll) {
    ShortDelay ();
    if (!PeiGuardedReadMsr (0x150, &Val)) {
      Out->Polls = (UINT8)Poll;
      return;
    }
    if ((Val & BIT63) == 0) {
      Out->Polls  = (UINT8)Poll;
      Out->Flags |= BIT0 | BIT4; /* Ok + ReadOk */
      Out->Raw    = Val;
      Out->Status = (UINT8)((Val >> 32) & 0xFFU);
      Out->Data   = (UINT32)(Val & 0xFFFFFFFFULL);
      return;
    }
  }
  Out->Polls  = (UINT8)PEI_MBOX_MAX_POLLS;
  Out->Flags |= BIT3; /* TimedOut */
  Out->Raw    = Val;
}

STATIC VOID QueryPeiB2pRead (UINT32 Bus, UINT32 Cmd, V4_PEI_B2P_ENTRY *Out)
{
  UINT32 Iface, Poll;

  ZeroMem (Out, sizeof (*Out));
  Out->Command = Cmd;
  Iface = PciCf8Read32 (Bus, 30, 1, 0x90);
  if (Iface == MAX_UINT32) {
    return;
  }
  for (Poll = 0; Poll < PEI_MBOX_MAX_POLLS && (Iface & BIT31) != 0; ++Poll) {
    ShortDelay ();
    Iface = PciCf8Read32 (Bus, 30, 1, 0x90);
  }
  if ((Iface & BIT31) != 0) {
    Out->PreBusy = 1;
    return;
  }
  PciCf8Write32 (Bus, 30, 1, 0x8C, 0);
  PciCf8Write32 (Bus, 30, 1, 0x90, BIT31 | (Cmd & 0x7FFFFFFFU));
  for (Poll = 1; Poll <= PEI_MBOX_MAX_POLLS; ++Poll) {
    ShortDelay ();
    Iface = PciCf8Read32 (Bus, 30, 1, 0x90);
    if ((Iface & BIT31) == 0) {
      Out->Valid  = 1;
      Out->Polls  = Poll;
      Out->Status = Iface & 0xFFU;
      Out->Data   = PciCf8Read32 (Bus, 30, 1, 0x8C);
      return;
    }
  }
  Out->Polls = PEI_MBOX_MAX_POLLS;
}

STATIC VOID CaptureSnapshot (
  IN UINT32 Stage,
  IN EFI_BOOT_MODE BootMode,
  OUT V4_PEI_SNAPSHOT *Snap
)
{
  UINT32 Max = 0, Eax = 0, Ebx = 0, Ecx = 0, Edx = 0;
  UINT64 Dummy = 0, Msr300 = 0;
  BOOLEAN IsIntel, IsVirtual, IsGrantley, Msr300Ok = FALSE;
  UINT32 Bus = 0xFFU, BusSrc = 0;
  UINTN I;

  ZeroMem (Snap, sizeof (*Snap));
  Snap->Valid    = 1;
  Snap->Stage    = Stage;
  Snap->BootMode = (UINT32)BootMode;
  Snap->Tsc      = AsmReadTsc ();

  AsmCpuid (0, &Max, &Ebx, &Ecx, &Edx);
  IsIntel = (BOOLEAN)(Max >= 1 && Ebx == 0x756E6547U && Edx == 0x49656E69U && Ecx == 0x6C65746EU);
  AsmCpuid (1, &Eax, &Ebx, &Ecx, &Edx);
  Snap->Cpuid1Eax = Eax;
  Snap->Cpuid1Ecx = Ecx;
  Snap->Cpuid1Edx = Edx;
  IsVirtual  = (BOOLEAN)((Ecx & BIT31) != 0);
  IsGrantley = (BOOLEAN)(IsIntel && !IsVirtual && (Edx & BIT5) != 0 &&
                         (Eax == V4_SIG_PROD || Eax == V4_SIG_A0 || Eax == V3_SIG_PROD || Eax == V3_SIG_A0));

  /* Self-test #GP recovery on invalid MSR 0x83F before probing any architectural MSRs */
  if ((Edx & BIT5) != 0) {
    Snap->GuardOk = 1;
    Snap->GpSelfTestRecovered = (UINT32)(!PeiGuardedReadMsr (0x83F, &Dummy));
    if (Snap->GpSelfTestRecovered) {
      AsmCpuid (1, NULL, NULL, NULL, NULL);
      for (I = 0; I < V4_PEI_MSR_COUNT; ++I) {
        Snap->Msrs[I].Msr   = mPeiMsrs[I];
        Snap->Msrs[I].Valid = (UINT32)PeiGuardedReadMsr (mPeiMsrs[I], &Snap->Msrs[I].Value);
        if (mPeiMsrs[I] == 0x300 && Snap->Msrs[I].Valid) {
          Msr300Ok = TRUE;
          Msr300 = Snap->Msrs[I].Value;
        }
      }
    }
  }

  /* PCH MEI (00:16.0) & LPC (00:1F.0) */
  Snap->Mei00160VidDid = PciCf8Read32 (0, 22, 0, 0x00);
  if (Snap->Mei00160VidDid != MAX_UINT32) {
    Snap->MeiHfs   = PciCf8Read32 (0, 22, 0, 0x40);
    Snap->MeiGmes  = PciCf8Read32 (0, 22, 0, 0x48);
    Snap->MeiHgs   = PciCf8Read32 (0, 22, 0, 0x4C);
    Snap->MeiShdw1 = PciCf8Read32 (0, 22, 0, 0x60);
    Snap->MeiShdw2 = PciCf8Read32 (0, 22, 0, 0x64);
  }
  Snap->Lpc001F0VidDid = PciCf8Read32 (0, 31, 0, 0x00);
  if (Snap->Lpc001F0VidDid != MAX_UINT32) {
    Snap->LpcGenPmcon1 = PciCf8Read32 (0, 31, 0, 0xA0);
    Snap->LpcGenPmcon3 = PciCf8Read32 (0, 31, 0, 0xA4);
  }

  /* Discover active Grantley Uncore Bus (pre-MRC is typically Bus 0x01; post-MRC is Bus 0xFF) */
  if (Msr300Ok) {
    UINT32 Cand = (Msr300 & BIT31) ? (UINT32)((Msr300 >> 8) & 0xFFU) : 1U;
    if (IsGrantleyPciId (PciCf8Read32 (Cand, 30, 3, 0x00))) {
      Bus = Cand;
      BusSrc = 1;
    }
  }
  if (BusSrc == 0 && IsGrantleyPciId (PciCf8Read32 (0x01, 30, 3, 0x00))) {
    Bus = 0x01;
    BusSrc = 2;
  }
  if (BusSrc == 0 && IsGrantleyPciId (PciCf8Read32 (0xFF, 30, 3, 0x00))) {
    Bus = 0xFF;
    BusSrc = 3;
  }
  Snap->UncoreBus = Bus;
  Snap->UncoreBusSource = BusSrc;

  if (BusSrc != 0) {
    Snap->Pcu1E0VidDid = PciCf8Read32 (Bus, 30, 0, 0x00);
    Snap->Pcu1E0_84    = PciCf8Read32 (Bus, 30, 0, 0x84);
    Snap->Pcu1E0_8C    = PciCf8Read32 (Bus, 30, 0, 0x8C);
    Snap->Pcu1E0_C8    = PciCf8Read32 (Bus, 30, 0, 0xC8);
    Snap->Pcu1E0_D4    = PciCf8Read32 (Bus, 30, 0, 0xD4);
    Snap->Pcu1E0_E4    = PciCf8Read32 (Bus, 30, 0, 0xE4);
    Snap->Pcu1E0_E8    = PciCf8Read32 (Bus, 30, 0, 0xE8);
    Snap->Pcu1E0_EC    = PciCf8Read32 (Bus, 30, 0, 0xEC);

    Snap->Pcu1E1VidDid = PciCf8Read32 (Bus, 30, 1, 0x00);
    Snap->Pcu1E1_68    = PciCf8Read32 (Bus, 30, 1, 0x68);
    Snap->Pcu1E1_74    = PciCf8Read32 (Bus, 30, 1, 0x74);
    Snap->Pcu1E1_78    = PciCf8Read32 (Bus, 30, 1, 0x78);
    Snap->Pcu1E1_8C    = PciCf8Read32 (Bus, 30, 1, 0x8C);
    Snap->Pcu1E1_90    = PciCf8Read32 (Bus, 30, 1, 0x90);
    Snap->Pcu1E1_94    = PciCf8Read32 (Bus, 30, 1, 0x94); /* BIOS_RESET_CPL */
    Snap->Pcu1E1_98    = PciCf8Read32 (Bus, 30, 1, 0x98);
    Snap->Pcu1E1_A4    = PciCf8Read32 (Bus, 30, 1, 0xA4);
    Snap->Pcu1E1_B0    = PciCf8Read32 (Bus, 30, 1, 0xB0);
    Snap->Pcu1E1_E0    = PciCf8Read32 (Bus, 30, 1, 0xE0);

    Snap->Pcu1E2VidDid = PciCf8Read32 (Bus, 30, 2, 0x00);
    Snap->Pcu1E2_64    = PciCf8Read32 (Bus, 30, 2, 0x64);
    Snap->Pcu1E2_70    = PciCf8Read32 (Bus, 30, 2, 0x70);
    Snap->Pcu1E2_7C    = PciCf8Read32 (Bus, 30, 2, 0x7C);
    Snap->Pcu1E2_88    = PciCf8Read32 (Bus, 30, 2, 0x88);
    Snap->Pcu1E2_90    = PciCf8Read32 (Bus, 30, 2, 0x90);
    Snap->Pcu1E2_EC    = PciCf8Read32 (Bus, 30, 2, 0xEC);

    Snap->Pcu1E3VidDid = PciCf8Read32 (Bus, 30, 3, 0x00);
    for (I = 0; I < 7; ++I) {
      Snap->Capid[I]   = PciCf8Read32 (Bus, 30, 3, (UINT32)(0x84 + I * 4));
    }
    Snap->Pcu1E3_A0    = PciCf8Read32 (Bus, 30, 3, 0xA0);
    Snap->Pcu1E3_B0    = PciCf8Read32 (Bus, 30, 3, 0xB0);
    Snap->Pcu1E3_B4    = PciCf8Read32 (Bus, 30, 3, 0xB4);

    Snap->Pcu1E4VidDid = PciCf8Read32 (Bus, 30, 4, 0x00);
    Snap->Pcu1E4_70    = PciCf8Read32 (Bus, 30, 4, 0x70);
    Snap->Pcu1E4_84    = PciCf8Read32 (Bus, 30, 4, 0x84);

    Snap->Vcu1F0VidDid = PciCf8Read32 (Bus, 31, 0, 0x00);
    if (Snap->Vcu1F0VidDid != MAX_UINT32) {
      Snap->Vcu1F0_40  = PciCf8Read32 (Bus, 31, 0, 0x40);
      Snap->Vcu1F0_44  = PciCf8Read32 (Bus, 31, 0, 0x44);
      Snap->Vcu1F0_48  = PciCf8Read32 (Bus, 31, 0, 0x48);
      Snap->Vcu1F0_4C  = PciCf8Read32 (Bus, 31, 0, 0x4C);
    }

    Snap->Ubox107VidDid = PciCf8Read32 (Bus, 16, 7, 0x00);
    if (Snap->Ubox107VidDid != MAX_UINT32) {
      for (I = 0; I < 16; ++I) {
        Snap->UboxScratch[I] = PciCf8Read32 (Bus, 16, 7, (UINT32)(0x40 + I * 4));
      }
    }
  }

  /* Read-only OC Mailbox (0x150) & B2P (0x05/0x87) queries ONLY on real Grantley silicon */
  if (IsGrantley && Snap->GpSelfTestRecovered) {
    Snap->MailboxRan = 1;
    for (I = 0; I < V4_PEI_OCMB_COUNT; ++I) {
      QueryPeiOcmb (mPeiOcmbList[I].Cmd, mPeiOcmbList[I].P1, mPeiOcmbList[I].P2, &Snap->Ocmb[I]);
    }
    if (BusSrc != 0 && IsGrantleyPciId (Snap->Pcu1E1VidDid)) {
      QueryPeiB2pRead (Bus, 0x05, &Snap->B2pReadMisc);
      QueryPeiB2pRead (Bus, 0x87, &Snap->B2pRead87);
    }
  }
}

STATIC V4_PEI_PROBE_HOB *FindExistingHob (IN CONST EFI_PEI_SERVICES **PeiServices)
{
  VOID *HobStart = NULL;
  EFI_PEI_HOB_POINTERS Hob;

  if (EFI_ERROR ((*PeiServices)->GetHobList (PeiServices, &HobStart)) || HobStart == NULL) {
    return NULL;
  }
  Hob.Raw = (UINT8 *)HobStart;
  while (Hob.Header->HobType != EFI_HOB_TYPE_END_OF_HOB_LIST) {
    if (Hob.Header->HobType == EFI_HOB_TYPE_GUID_EXTENSION &&
        Hob.Header->HobLength >= sizeof (EFI_HOB_GUID_TYPE) + sizeof (V4_PEI_PROBE_HOB) &&
        CompareGuid (&Hob.Guid->Name, &mV4PeiProbeHobGuid)) {
      return (V4_PEI_PROBE_HOB *)(Hob.Raw + sizeof (EFI_HOB_GUID_TYPE));
    }
    if (Hob.Header->HobLength < sizeof (EFI_HOB_GENERIC_HEADER)) {
      break;
    }
    Hob.Raw += Hob.Header->HobLength;
  }
  return NULL;
}

STATIC EFI_STATUS EFIAPI OnMemoryDiscovered (
  IN EFI_PEI_SERVICES          **PeiServices,
  IN EFI_PEI_NOTIFY_DESCRIPTOR *NotifyDescriptor,
  IN VOID                      *Ppi
)
{
  V4_PEI_PROBE_HOB *Hob;
  EFI_BOOT_MODE BootMode = BOOT_WITH_FULL_CONFIGURATION;

  (VOID)NotifyDescriptor;
  (VOID)Ppi;

  (*PeiServices)->GetBootMode ((CONST EFI_PEI_SERVICES **)PeiServices, &BootMode);
  if (BootMode == BOOT_ON_S3_RESUME) {
    return EFI_SUCCESS;
  }
  Hob = FindExistingHob ((CONST EFI_PEI_SERVICES **)PeiServices);
  if (Hob != NULL && Hob->Magic == V4_PEI_HOB_MAGIC && Hob->StructSize == sizeof (*Hob)) {
    CaptureSnapshot (1, BootMode, &Hob->Snapshots[1]);
    Hob->Checksum = V4PeiHobComputeChecksum (Hob);
  }
  return EFI_SUCCESS;
}

/* Read-only flash descriptor (valid across CAR -> permanent RAM migration!) */
STATIC CONST EFI_PEI_NOTIFY_DESCRIPTOR mMemNotify = {
  EFI_PEI_PPI_DESCRIPTOR_NOTIFY_CALLBACK | EFI_PEI_PPI_DESCRIPTOR_TERMINATE_LIST,
  &gEfiPeiMemoryDiscoveredPpiGuid,
  OnMemoryDiscovered
};

EFI_STATUS EFIAPI V4PeiProbeEntry (
  IN EFI_PEI_FILE_HANDLE       FileHandle,
  IN CONST EFI_PEI_SERVICES    **PeiServices
)
{
  EFI_BOOT_MODE BootMode = BOOT_WITH_FULL_CONFIGURATION;
  EFI_HOB_GUID_TYPE *GuidHob = NULL;
  V4_PEI_PROBE_HOB *Hob;
  EFI_STATUS Status;

  (VOID)FileHandle;

  (*PeiServices)->GetBootMode (PeiServices, &BootMode);
  if (BootMode == BOOT_ON_S3_RESUME) {
    return EFI_SUCCESS;
  }

  Status = (*PeiServices)->CreateHob (
             PeiServices,
             EFI_HOB_TYPE_GUID_EXTENSION,
             (UINT16)(sizeof (EFI_HOB_GUID_TYPE) + sizeof (V4_PEI_PROBE_HOB)),
             (VOID **)&GuidHob
           );
  if (!EFI_ERROR (Status) && GuidHob != NULL) {
    CopyGuid (&GuidHob->Name, &mV4PeiProbeHobGuid);
    Hob = (V4_PEI_PROBE_HOB *)((UINT8 *)GuidHob + sizeof (EFI_HOB_GUID_TYPE));
    ZeroMem (Hob, sizeof (*Hob));
    Hob->Magic      = V4_PEI_HOB_MAGIC;
    Hob->Version    = V4_PEI_HOB_VERSION;
    Hob->StructSize = sizeof (*Hob);
    CaptureSnapshot (0, BootMode, &Hob->Snapshots[0]);
    Hob->Checksum   = V4PeiHobComputeChecksum (Hob);
    (*PeiServices)->NotifyPpi (PeiServices, &mMemNotify);
  }

  return EFI_SUCCESS;
}
