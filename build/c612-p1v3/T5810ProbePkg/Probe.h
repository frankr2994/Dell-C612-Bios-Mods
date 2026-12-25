#pragma once
#if V4_BOARD != 5810 || C612_BOARD != 5810
#error This version only implements the Precision T5810 A34 profile
#endif
#include "../../c612-p1v2/V4ProbePkg/Probe.h"
#include <Protocol/SimpleFileSystem.h>

BOOLEAN CaptureCpus (PROBE *Probe);
VOID Inventory (PROBE *Probe);
EFI_STATUS SaveStores (PROBE *Probe, EFI_FILE_PROTOCOL *Directory);
