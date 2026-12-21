#include <Uefi.h>

#if C612_BOARD == 5810
#include <t5810/BoardProfile.h>
#include <t5810/BoardIdentity.h>
#elif C612_BOARD == 7810
#include <t7810/BoardProfile.h>
#include <t7810/BoardIdentity.h>
#else
#error "Select --board t5810 or --board t7810"
#endif
