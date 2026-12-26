/** V4MailboxProbe 1.0 — guarded read-opcode MSR 0x150 probe for UD4P F23c (406F1). */
#pragma once
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#define MAILBOX_MAX_POLLS 20

typedef struct {
  UINT8 Cmd;
  UINT8 Param1;
  UINT8 Param2;
  CONST CHAR8 *Label;
} MAILBOX_QUERY;

typedef struct {
  BOOLEAN PreBusy;
  BOOLEAN WriteOk;
  BOOLEAN TimedOut;
  BOOLEAN ReadOk;
  UINT32 Polls;
  UINT64 Raw;
  UINT8 Status;
  UINT32 Data;
} MAILBOX_RESULT;

typedef struct {
  UINT64 Microcode;
  UINT64 PlatformInfo;
  UINT64 FlexRatio;
  UINT64 MailboxSnap;
  UINT64 PerfStatus;
  UINT64 PerfCtl;
  UINT64 Selector;
  UINT64 Ad;
  UINT64 Ae;
  UINT64 Af;
  UINT32 ValidMask;
} CPU_STATE;

VOID Line (CONST CHAR8 *Format, ...);
VOID Checkpoint (VOID);

BOOLEAN GuardInit (VOID);
VOID GuardEnter (VOID);
VOID GuardLeave (VOID);

BOOLEAN EFIAPI ReadSafe (UINT32 Msr, UINT64 *Value);
BOOLEAN EFIAPI MailboxWriteReadCmdSafe (UINT32 InterfaceLow24);

VOID CaptureCpuState (CPU_STATE *State);
VOID LogCpuState (CONST CHAR8 *Tag, CONST CPU_STATE *State);
BOOLEAN QueryMailbox (UINT8 Cmd, UINT8 Param1, UINT8 Param2, MAILBOX_RESULT *Out);
VOID RunMailboxQueries (VOID);

#if FIXTURE
BOOLEAN SelfTests (VOID);
#endif
