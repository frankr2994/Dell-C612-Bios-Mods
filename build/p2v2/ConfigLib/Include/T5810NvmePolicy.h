#ifndef T5810_NVME_POLICY_H_
#define T5810_NVME_POLICY_H_

#define T5810_NVME_FILE_GUID {0x5810D505,0xC612,0x4A34,{0xA5,0x01,0x20,0x26,0x12,0x20,0x00,0x01}}
#define T5810_NVME_POLICY_GUID {0x5810D505,0xC612,0x4A34,{0xA5,0x01,0x20,0x26,0x12,0x20,0x00,0x02}}
#define T5810_NVME_FAULT_GUID {0x5810D505,0xC612,0x4A34,{0xA5,0x01,0x20,0x26,0x12,0x20,0x00,0x03}}
#define T5810_NVME_MAGIC SIGNATURE_32 ('N','V','M','1')
typedef enum {
  NvmeNoPlatform, NvmeBadConfig, NvmeWatchdogError, NvmeSafeMode,
  NvmeDisabled, NvmeLegacyOrUnknown, NvmeAllowed
} T5810_NVME_REASON;

typedef struct {
  UINT32 Magic;
  UINT16 Size;
  UINT8  Revision;
  UINT8  Reason;
  UINT8  AllowEdk2Nvme;
  UINT8  SafeMode;
} T5810_NVME_POLICY_PROTOCOL;
#endif
