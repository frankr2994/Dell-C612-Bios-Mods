#ifndef C612_NVME_POLICY_H_
#define C612_NVME_POLICY_H_

#include <C612BoardProfile.h>
#define C612_NVME_MAGIC SIGNATURE_32 ('N','V','M','1')
typedef enum {
  NvmeNoPlatform, NvmeBadConfig, NvmeWatchdogError, NvmeSafeMode,
  NvmeDisabled, NvmeLegacyOrUnknown, NvmeAllowed
} C612_NVME_REASON;

typedef struct {
  UINT32 Magic;
  UINT16 Size;
  UINT8  Revision;
  UINT8  Reason;
  UINT8  AllowEdk2Nvme;
  UINT8  SafeMode;
} C612_NVME_POLICY_PROTOCOL;
#endif
