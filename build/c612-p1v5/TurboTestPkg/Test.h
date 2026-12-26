#pragma once
#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#define STOCK_AD 0x1F1F1F2021222424ULL
#define STOCK_AE 0x1F1F1F1F1F1F1F1FULL
#define LOWER_AE 0x1E1F1F1F1F1F1F1FULL
#define UPPER_AD 0x2020202021222424ULL
#define UPPER_AE 0x2020202020202020ULL
#define STOCK_AF 0x1F1F1F1F1F1F1F1FULL
#define REVISION 0x0B00002E00000000ULL
#define REVISION_REV0 0x0000000000000000ULL
#define DURATION_US 1000000U
#define INTERVAL_US 250U
#define WINDOW_US 20000U
#define WINDOWS (DURATION_US / WINDOW_US)
// Seven sub-250 us readings including the immediate read, then every 250 us.
#define EARLY_POINTS 7U
#define POINTS (EARLY_POINTS + DURATION_US / INTERVAL_US)

typedef struct {
  UINT64 Selector, Ad, Ae, Af, Revision, Topology, Platform, Flex, Misc, Power;
  UINT64 Perf, Request, Reasons, Thermal, Aperf, Mperf, Tsc;
  UINT32 Failed;
  BOOLEAN Valid;
} SAMPLE;

typedef struct {
  UINT64 Begin, End, Selector;
  UINT32 SmiBefore, SmiAfter;
  BOOLEAN Valid, SmiValid;
} POINT;

typedef struct {
  SAMPLE Before, During[WINDOWS], Final;
  UINT64 WriteStart, WriteEnd;
  POINT Trace[POINTS];
  UINTN Count, WindowCount;
  UINT32 SmiInitial;
  BOOLEAN SmiAvailable;
  BOOLEAN Attempt, WriteOk, RestoreAttempt, RestoreOk, Verified;
  CONST CHAR8 *Outcome;
} TRIAL;

VOID Line (CONST CHAR8 *Format, ...);
BOOLEAN GuardInit (VOID);
VOID GuardEnter (VOID);
VOID GuardLeave (VOID);
BOOLEAN EFIAPI ReadSafe (UINT32 Index, UINT64 *Value);
BOOLEAN EFIAPI SelectSafe (BOOLEAN Enable);
UINT64 EFIAPI Stamp (VOID);

BOOLEAN Snapshot (SAMPLE *S);
UINT32 Profile (UINT64 Ad, UINT64 Ae);
BOOLEAN Eligible (CONST SAMPLE *S, UINT32 Expected);
BOOLEAN Baseline (SAMPLE *Start, SAMPLE *End, UINT32 Expected);
VOID LogSample (CONST CHAR8 *Phase, CONST SAMPLE *S, CONST SAMPLE *Previous);
VOID RunTrial (TRIAL *T, UINT32 Expected);
VOID LogTrace (CONST TRIAL *T);
#if FIXTURE
BOOLEAN SelfTests (VOID);
#endif
