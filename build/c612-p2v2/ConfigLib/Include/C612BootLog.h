#ifndef C612_BOOT_LOG_H_
#define C612_BOOT_LOG_H_

#include <Library/C612ConfigLib.h>

#define C612_BOOT_LOG_MAGIC SIGNATURE_32 ('C', '6', 'B', 'L')
#define C612_BOOT_LOG_VERSION 1
#define C612_BOOT_LOG_VAR_NAME L"C612BootLog"
#define C612_NEXT_BOOT_VAR_NAME L"C612NextBoot"
#define C612_LOG_ATTRIBUTES (EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS)
#define C612_NEXT_ATTRIBUTES (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS)

#define C612_LOG_ENTRY    BIT0
#define C612_LOG_REBAR    BIT1
#define C612_LOG_END_DXE  BIT2
#define C612_LOG_AMI      BIT3

typedef struct {
  UINT32 Magic;
  UINT16 Version;
  UINT16 Board;
  UINT16 Length;
  UINT8 Sockets;
  UINT8 Attempts;
  UINT8 SafeMode;
  UINT8 Milestones;
  UINT8 Truncated;
  UINT8 Reserved;
  CHAR8 Text[16384 - 16];
} C612_BOOT_LOG;

STATIC_ASSERT (sizeof (C612_BOOT_LOG) == 16384, "C612 flight log wire size");

typedef struct {
  CONST C612_BOOT_LOG *Log;
} C612_BOOT_LOG_PROTOCOL;

typedef enum {
  C612BootNormal,
  C612BootCustomGui,
  C612BootStockSetup
} C612_BOOT_TARGET;

extern EFI_GUID gC612BootLogGuid;
extern EFI_GUID gC612BootLogProtocolGuid;
extern EFI_GUID gC612NextBootGuid;

EFI_STATUS C612ReadBootLog (OUT C612_BOOT_LOG *Log);
EFI_STATUS C612ReadNextBoot (OUT C612_BOOT_TARGET *Target);
EFI_STATUS C612WriteNextBoot (IN C612_BOOT_TARGET Target, IN CONST C612_HW_CAPS *Caps);

#endif
