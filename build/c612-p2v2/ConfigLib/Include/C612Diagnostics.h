#ifndef C612_DIAGNOSTICS_H_
#define C612_DIAGNOSTICS_H_

#include <Library/C612ConfigLib.h>

typedef VOID (*C612_DIAG_LINE)(CONST CHAR8 *Format, ...);

typedef struct {
  UINT32 PackageId;
  UINT64 PowerLimit;
  BOOLEAN Valid;
} C612_DIAG_PCU;

UINTN C612DiagnosticCpu (C612_DIAG_LINE Line, CONST C612_HW_CAPS *Caps,
                        BOOLEAN Full, OUT C612_DIAG_PCU Samples[2]);
VOID C612DiagnosticPci (C612_DIAG_LINE Line, BOOLEAN Native, UINT32 CpuSignature,
                        CONST C612_DIAG_PCU Samples[2], BOOLEAN Inventory);
VOID C612DiagnosticNvmeOwners (C612_DIAG_LINE Line);
BOOLEAN C612ResolveRaplMirror (CONST C612_HW_CAPS *Caps, UINT32 Socket, OUT UINT64 *Address);

#endif
