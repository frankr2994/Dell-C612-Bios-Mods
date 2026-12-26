/** Shared packed HOB contract between V4PeiProbe (IA32 PEIM) and V4DeepSweep (X64 EFI). */
#pragma once

#define V4_PEI_PROBE_HOB_GUID \
  { 0x7A4E9C21, 0x3F8B, 0x4D62, { 0x91, 0xE4, 0x5C, 0x2B, 0x8A, 0x17, 0xD0, 0x63 } }

#define V4_PEI_HOB_MAGIC   0x31503456U  /* "V4P1" */
#define V4_PEI_HOB_VERSION 1U

#define V4_PEI_MSR_COUNT   26U
#define V4_PEI_OCMB_COUNT  15U

#pragma pack(1)

typedef struct {
  UINT32 Msr;
  UINT32 Valid;
  UINT64 Value;
} V4_PEI_MSR_ENTRY;

typedef struct {
  UINT8  Cmd;
  UINT8  Param1;
  UINT8  Param2;
  UINT8  Flags;      /* bit0=Ok, bit1=PreBusy, bit2=WriteOk, bit3=TimedOut, bit4=ReadOk */
  UINT8  Status;
  UINT8  Polls;
  UINT16 Reserved;
  UINT32 Data;
  UINT64 Raw;
} V4_PEI_OCMB_ENTRY;

typedef struct {
  UINT32 Command;
  UINT32 Valid;      /* 1 if 1E.1 present and command completed without timeout/pre-busy */
  UINT32 PreBusy;
  UINT32 Polls;
  UINT32 Status;     /* BIOS_MAILBOX_INTERFACE[7:0] after RUN_BUSY clears */
  UINT32 Data;       /* BIOS_MAILBOX_DATA after RUN_BUSY clears */
} V4_PEI_B2P_ENTRY;

typedef struct {
  UINT32 Valid;
  UINT32 Stage;                 /* 0 = Pre-DRAM / Pre-RST_CPL1 (APRIORI), 1 = Post-DRAM (MemoryDiscovered) */
  UINT32 GuardOk;
  UINT32 GpSelfTestRecovered;   /* 1 if deliberate invalid MSR 0x83F #GP recovered cleanly */
  UINT32 Cpuid1Eax;
  UINT32 Cpuid1Ecx;
  UINT32 Cpuid1Edx;
  UINT32 UncoreBus;             /* Active uncore bus probed (0xFF if none found) */
  UINT32 UncoreBusSource;       /* 0=none, 1=MSR300, 2=Bus01, 3=BusFF */
  UINT32 BootMode;
  UINT64 Tsc;

  /* Guarded MSRs */
  V4_PEI_MSR_ENTRY Msrs[V4_PEI_MSR_COUNT];

  /* Uncore PCU / VCU / UBOX / PCH PCI config snapshots */
  UINT32 Pcu1E0VidDid;
  UINT32 Pcu1E0_84;
  UINT32 Pcu1E0_8C;
  UINT32 Pcu1E0_C8;
  UINT32 Pcu1E0_D4;
  UINT32 Pcu1E0_E4;
  UINT32 Pcu1E0_E8;
  UINT32 Pcu1E0_EC;

  UINT32 Pcu1E1VidDid;
  UINT32 Pcu1E1_68;
  UINT32 Pcu1E1_74;
  UINT32 Pcu1E1_78;
  UINT32 Pcu1E1_8C;             /* BIOS_MAILBOX_DATA (pre-query) */
  UINT32 Pcu1E1_90;             /* BIOS_MAILBOX_INTERFACE (pre-query) */
  UINT32 Pcu1E1_94;             /* BIOS_RESET_CPL */
  UINT32 Pcu1E1_98;             /* MC_BIOS_REQ */
  UINT32 Pcu1E1_A4;
  UINT32 Pcu1E1_B0;
  UINT32 Pcu1E1_E0;

  UINT32 Pcu1E2VidDid;
  UINT32 Pcu1E2_64;
  UINT32 Pcu1E2_70;
  UINT32 Pcu1E2_7C;
  UINT32 Pcu1E2_88;
  UINT32 Pcu1E2_90;
  UINT32 Pcu1E2_EC;

  UINT32 Pcu1E3VidDid;
  UINT32 Capid[7];              /* 0x84, 0x88, 0x8C, 0x90, 0x94, 0x98, 0x9C */
  UINT32 Pcu1E3_A0;
  UINT32 Pcu1E3_B0;             /* SMT_CONTROL */
  UINT32 Pcu1E3_B4;             /* RESOLVED_CORES */

  UINT32 Pcu1E4VidDid;
  UINT32 Pcu1E4_70;
  UINT32 Pcu1E4_84;

  UINT32 Vcu1F0VidDid;
  UINT32 Vcu1F0_40;             /* CSR_MAILBOX_INTERFACE */
  UINT32 Vcu1F0_44;             /* CSR_MAILBOX_DATA */
  UINT32 Vcu1F0_48;
  UINT32 Vcu1F0_4C;

  UINT32 Ubox107VidDid;
  UINT32 UboxScratch[16];       /* 0x40..0x7C (BIOSSCRATCHPAD0..7 + BIOSNONSTICKYSCRATCHPAD0..7) */

  UINT32 Mei00160VidDid;
  UINT32 MeiHfs;                /* 0x40 */
  UINT32 MeiGmes;               /* 0x48 */
  UINT32 MeiHgs;                /* 0x4C */
  UINT32 MeiShdw1;              /* 0x60 */
  UINT32 MeiShdw2;              /* 0x64 */

  UINT32 Lpc001F0VidDid;
  UINT32 LpcGenPmcon1;          /* 0xA0 */
  UINT32 LpcGenPmcon3;          /* 0xA4 */

  /* Read-only mailbox queries executed in PEI (only on verified Grantley CPUID) */
  UINT32 MailboxRan;
  V4_PEI_OCMB_ENTRY Ocmb[V4_PEI_OCMB_COUNT];
  V4_PEI_B2P_ENTRY  B2pReadMisc;  /* B2P 0x05 READ_PCU_MISC_CONFIG */
  V4_PEI_B2P_ENTRY  B2pRead87;    /* B2P 0x87 read seen in UncoreInitPeim */
} V4_PEI_SNAPSHOT;

typedef struct {
  UINT32          Magic;
  UINT32          Version;
  UINT32          StructSize;
  UINT32          Checksum;       /* 32-bit additive checksum with Checksum field = 0 */
  V4_PEI_SNAPSHOT Snapshots[2];   /* [0] = Pre-DRAM/Pre-CPL1, [1] = Post-DRAM/Pre-DXE */
} V4_PEI_PROBE_HOB;

#pragma pack()

STATIC __inline UINT32 V4PeiHobComputeChecksum (CONST V4_PEI_PROBE_HOB *Hob)
{
  CONST UINT8 *Bytes = (CONST UINT8 *)Hob;
  UINT32 Sum = 0;
  UINTN I;
  for (I = 0; I < sizeof (*Hob); ++I) {
    if (I >= 12 && I < 16) {
      continue;
    }
    Sum += Bytes[I];
  }
  return Sum;
}
