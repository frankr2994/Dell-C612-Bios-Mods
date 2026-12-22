#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <C612BootLog.h>

EFI_GUID gC612BootLogGuid = C612_BOOT_LOG_GUID;
EFI_GUID gC612BootLogProtocolGuid = C612_BOOT_LOG_PROTOCOL_GUID;
EFI_GUID gC612NextBootGuid = C612_NEXT_BOOT_GUID;

typedef struct {
  UINT32 Magic;
  UINT16 Board;
  UINT8 Version;
  UINT8 Target;
  UINT32 Crc32;
} NEXT_BOOT;

#define NEXT_MAGIC SIGNATURE_32 ('C', '6', 'N', 'B')

STATIC BOOLEAN ValidLog (CONST C612_BOOT_LOG *Log)
{
  return Log != NULL && Log->Magic == C612_BOOT_LOG_MAGIC &&
    Log->Version == C612_BOOT_LOG_VERSION && Log->Board == C612_BOARD &&
    Log->Length < sizeof (Log->Text) &&
    Log->Text[Log->Length] == '\0' && ScanMem8 (Log->Text, Log->Length, 0) == NULL;
}

EFI_STATUS C612ReadBootLog (OUT C612_BOOT_LOG *Log)
{
  C612_BOOT_LOG_PROTOCOL *Protocol;
  UINTN Size = sizeof (*Log);
  UINT32 Attributes;
  EFI_STATUS Status;
  EFI_TPL Tpl;

  Status = gBS->LocateProtocol (&gC612BootLogProtocolGuid, NULL, (VOID **)&Protocol);
  if (!EFI_ERROR (Status)) {
    if (Protocol->Log == NULL) return EFI_COMPROMISED_DATA;
    Tpl = gBS->RaiseTPL (TPL_NOTIFY);
    CopyMem (Log, Protocol->Log, Size);
    gBS->RestoreTPL (Tpl);
  } else {
    Status = gRT->GetVariable (C612_BOOT_LOG_VAR_NAME, &gC612BootLogGuid, &Attributes, &Size, Log);
    if (EFI_ERROR (Status)) return Status;
    if (Size != sizeof (*Log) || Attributes != C612_LOG_ATTRIBUTES) return EFI_COMPROMISED_DATA;
  }
  return ValidLog (Log) ? EFI_SUCCESS : EFI_COMPROMISED_DATA;
}

EFI_STATUS C612ReadNextBoot (OUT C612_BOOT_TARGET *Target)
{
  NEXT_BOOT Request;
  UINTN Size = sizeof (Request);
  UINT32 Attributes;
  EFI_STATUS Status;

  *Target = C612BootNormal;
  Status = gRT->GetVariable (C612_NEXT_BOOT_VAR_NAME, &gC612NextBootGuid, &Attributes, &Size, &Request);
  if (Status == EFI_NOT_FOUND) return EFI_SUCCESS;
  if (EFI_ERROR (Status)) return Status;
  if (Size != sizeof (Request) || Attributes != C612_NEXT_ATTRIBUTES ||
      Request.Magic != NEXT_MAGIC || Request.Version != 1 || Request.Board != C612_BOARD ||
      Request.Target > C612BootStockSetup ||
      Request.Crc32 != CalculateCrc32 (&Request, OFFSET_OF (NEXT_BOOT, Crc32))) {
    return EFI_COMPROMISED_DATA;
  }
  *Target = (C612_BOOT_TARGET)Request.Target;
  return EFI_SUCCESS;
}

EFI_STATUS C612WriteNextBoot (IN C612_BOOT_TARGET Target, IN CONST C612_HW_CAPS *Caps)
{
  NEXT_BOOT Request = { NEXT_MAGIC, C612_BOARD, 1, 0, 0 };
  C612_BOOT_TARGET Actual;
  EFI_STATUS Status;

  if ((UINTN)Target > C612BootStockSetup) return EFI_INVALID_PARAMETER;
  if (!C612CanWriteNvram (Caps, NULL)) return EFI_WRITE_PROTECTED;
  Request.Target = (UINT8)Target;
  Request.Crc32 = CalculateCrc32 (&Request, OFFSET_OF (NEXT_BOOT, Crc32));
  Status = gRT->SetVariable (C612_NEXT_BOOT_VAR_NAME, &gC612NextBootGuid, C612_NEXT_ATTRIBUTES,
                            sizeof (Request), &Request);
  if (EFI_ERROR (Status)) return Status;
  Status = C612ReadNextBoot (&Actual);
  if (EFI_ERROR (Status)) return Status;
  return Actual == Target ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}
