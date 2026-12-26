/** V4DeepSweep 1.0 — comprehensive Broadwell-EP / Grantley deep reconnaissance & mailbox suite. */
#pragma once
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include "PeiProbeHob.h"

#define V4_SIGNATURE   0x000406F1U
#define V4_A0_SIG      0x000406F0U
#define V3_SIGNATURE   0x000306F2U
#define V3_A0_SIG      0x000306F1U

#define MAILBOX_MAX_POLLS 100U
#define B2P_MAX_POLLS     100U
#define VCU_MAX_POLLS     100U

typedef enum {
  RUN_INSPECT = 0,     /* Strictly zero writes: MSR reads, PCI reads, HOB decode, SMBus reads, PM clock */
  RUN_MAILBOXES = 1,   /* Read-only mailbox queries (MSR 0x150 read opcodes, B2P 0x05/0x87, VCU open/close) */
  RUN_FULL = 2         /* RUN_MAILBOXES + UD4P-F23c-406F1 gated reversible micro-tests M1/M2/M3 */
} RUN_LEVEL;

typedef struct {
  UINT32 Index;
  CONST CHAR8 *Name;
} MSR_DEF;

typedef struct {
  UINT32 Index;
  UINT64 Value;
  BOOLEAN Valid;
} MSR_READING;

typedef struct {
  UINT8 Cmd;
  UINT8 Param1;
  UINT8 Param2;
  CONST CHAR8 *Label;
} OCMB_QUERY;

typedef struct {
  BOOLEAN PreBusy;
  BOOLEAN WriteOk;
  BOOLEAN TimedOut;
  BOOLEAN ReadOk;
  UINT32 Polls;
  UINT64 Raw;
  UINT8 Status;
  UINT32 Data;
} OCMB_RESULT;

typedef struct {
  UINT32 Signature;
  UINT32 Microcode;
  BOOLEAN IsVirtual;
  BOOLEAN IsIntel;
  BOOLEAN IsGrantley;
  BOOLEAN IsUd4pF23c;
  BOOLEAN IsUd4pV4;
  UINT8 UncoreBuses[4];
  UINT32 UncoreBusCount;
  BOOLEAN VcuPresent[4];
  UINT16 PmBase;
  UINT64 PlatformInfo;
  BOOLEAN PlatformInfoValid;
  BOOLEAN Dxe61EValid;
  UINT64 Dxe61EValue;
  UINT64 DxeFlexRatio;
  UINT64 DxeSelector;
  UINT64 DxeAd;
  UINT64 DxeAe;
  UINT64 DxeAf;
  UINT64 DxePerfCtl;
  UINT32 OcCapsDomain[8];
  BOOLEAN OcCapsValid[8];
} SWEEP_CTX;

/* Logging */
VOID Line (CONST CHAR8 *Format, ...);
VOID Checkpoint (VOID);

/* Private BSP IDT #GP guard */
BOOLEAN GuardInit (VOID);
VOID GuardEnter (VOID);
VOID GuardLeave (VOID);

/* Guarded NASM primitives */
BOOLEAN EFIAPI ReadSafe (UINT32 Msr, UINT64 *Value);
BOOLEAN EFIAPI MailboxReadCmdSafe (UINT32 InterfaceLow24);
BOOLEAN EFIAPI MicroTestWriteSafe (UINT32 Msr, UINT64 Value);
UINT64  EFIAPI Stamp (VOID);

/* Guarded C wrappers */
BOOLEAN GuardedRead (UINT32 Msr, UINT64 *Out);
BOOLEAN GuardedOcmbReadCmd (UINT32 InterfaceLow24);
BOOLEAN GuardedMicroWrite (UINT32 Msr, UINT64 Value);

/* Sweep subsystems */
VOID ProbeMsrsBaseline (SWEEP_CTX *Ctx);
VOID ProbePlatformReadOnly (SWEEP_CTX *Ctx);
VOID ProbeHandoffHobs (SWEEP_CTX *Ctx);
VOID ProbeSmbusReadOnly (SWEEP_CTX *Ctx);
VOID MeasurePmClock (SWEEP_CTX *Ctx);

VOID RunOcmbReadSweep (SWEEP_CTX *Ctx);
VOID RunB2pReadSweep (SWEEP_CTX *Ctx);
VOID RunVcuReadSweep (SWEEP_CTX *Ctx);
VOID RunReversibleMicroTests (SWEEP_CTX *Ctx);

#if FIXTURE
BOOLEAN RunSelfTests (VOID);
#endif
