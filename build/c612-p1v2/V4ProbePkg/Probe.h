#ifndef V4_TURBO_PROBE_H
#define V4_TURBO_PROBE_H

#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/PciRootBridgeIo.h>

#if V4_BOARD == 99
#define BUILD_NAME "ud4p"
#define BOARD_PRODUCT "X99-UD4P-CF"
#define BIOS_VERSION "F23c"
#define SETUP_BYTES 0x4EC
#define INTEL_BYTES 0x17CD
#elif V4_BOARD == 5810 || V4_BOARD == 7810
#define BOARD_VENDOR "Dell Inc."
#if V4_BOARD == 5810
#define BUILD_NAME "t5810"
#define BOARD_PRODUCT "Dell Precision Tower 5810"
#else
#define BUILD_NAME "t7810"
#define BOARD_PRODUCT "Dell Precision Tower 7810"
#endif
#define BIOS_VERSION "A34"
#define SETUP_BYTES 0x3F1
#define INTEL_BYTES 0x165E
#else
#error Select a supported board
#endif

#define V3_SIGNATURE 0x306F2U
#define V4_SIGNATURE 0x406F1U
#define RATIO_ROWS 24
#define MAX_SOCKETS 2

typedef struct {
  UINT32 Id;
  UINT32 Signature;
  UINT32 Processors;
  UINT32 Cores;
  UINT32 Disagreements;
  UINT64 Table[3];
  BOOLEAN TableValid[3];
  UINT64 Selector;
  BOOLEAN SelectorValid;
  UINT64 PlatformInfo;
  BOOLEAN PlatformValid;
  UINT64 Power;
  BOOLEAN PowerValid;
  UINT32 Microcode;
  BOOLEAN MicrocodeValid;
  UINT8 Bus;
  BOOLEAN BusValid;
} PACKAGE;

typedef struct {
  BOOLEAN Virtual;
  BOOLEAN Tcg;
  BOOLEAN ModelMatch;
  BOOLEAN BiosMatch;
  BOOLEAN CpuSupported;
  BOOLEAN Layout;
  BOOLEAN Native;
  UINT32 Signature;
  UINT32 PackageCount;
  PACKAGE Packages[MAX_SOCKETS];
  UINT16 PmBase;
  BOOLEAN IccAllowed;
  UINT8 Setup[SETUP_BYTES];
  UINT8 Intel[INTEL_BYTES];
} PROBE;

VOID Line (CONST CHAR8 *Format, ...);
VOID Checkpoint (VOID);
VOID ReadPolicy (PROBE *Probe);
VOID ProbeCpus (PROBE *Probe);
VOID ProbePlatform (PROBE *Probe);
VOID MeasureClocks (PROBE *Probe);
#if V4_BOARD == 99
VOID MeasurePcu (PROBE *Probe);
#endif
VOID ProbeHandoff (PROBE *Probe);
VOID ProbeIcc (PROBE *Probe);
BOOLEAN RatioForCount (CONST PACKAGE *Package, UINTN Count, UINT8 *Ratio);

#if V4_TEST
VOID TestHandoff (PROBE *Probe);
VOID TestClocks (VOID);
#if V4_BOARD == 99
VOID TestIcc (VOID);
#endif
#endif

#endif
