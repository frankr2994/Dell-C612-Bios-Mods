#ifndef C612_PROBE_H_
#define C612_PROBE_H_

#include <Library/C612ConfigLib.h>

typedef struct {
  UINT32 PackageId;
  UINT64 PowerLimit;
  BOOLEAN Valid;
} C612_PCU_SAMPLE;

VOID Line (IN CONST CHAR8 *Format, ...);
VOID ProbeCpus (IN OUT C612_HW_CAPS *Caps, OUT C612_PCU_SAMPLE Samples[2]);
VOID ProbePci (IN BOOLEAN Native, IN UINT32 CpuSignature, IN CONST C612_PCU_SAMPLE Samples[2]);
VOID ProbeEc (IN BOOLEAN Native);

#endif
