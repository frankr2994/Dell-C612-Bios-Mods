/** @file
  Single translation-unit instantiation of the auto-generated A34 board profile
  and GUID definitions for C612ConfigLib.
**/

#define C612_BOARD_PROFILE_DEFINE_TABLES
#include <Library/C612ConfigLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

EFI_GUID  gC612SetupVarStoreGuid = C612_SETUP_VARSTORE_GUID_INIT;
EFI_GUID  gC612ModConfigGuid     = C612_MOD_CONFIG_GUID_INIT;

CONST CHAR8 * EFIAPI C612SmbiosString (
  IN CONST EFI_SMBIOS_TABLE_HEADER *Record,
  IN UINT8 Index
  )
{
  CONST CHAR8 *Value = (CONST CHAR8 *)Record + Record->Length;
  UINTN Left = 4096;
  UINTN Size;

  while (Index != 0 && Left > 0 && *Value != '\0') {
    Size = AsciiStrnLenS (Value, Left);
    if (Size == Left) {
      break;
    }
    if (--Index == 0) {
      return Value;
    }
    Value += Size + 1;
    Left -= Size + 1;
  }
  return "";
}

BOOLEAN EFIAPI C612NativeBoard (VOID)
{
  EFI_SMBIOS_PROTOCOL *Smbios;
  EFI_SMBIOS_TABLE_HEADER *Record;
  EFI_SMBIOS_HANDLE Handle = SMBIOS_HANDLE_PI_RESERVED;
  CONST CHAR8 *Vendor = NULL;
  CONST CHAR8 *Product = NULL;
  CONST CHAR8 *Bios = NULL;
  CONST UINT8 *Bytes;
  UINTN Setup = 0;
  UINTN IntelSetup = 0;
  UINT32 Features;

  AsmCpuid (1, NULL, NULL, &Features, NULL);
  if ((Features & BIT31) != 0 ||
      EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Smbios))) {
    return FALSE;
  }
  while (!EFI_ERROR (Smbios->GetNext (Smbios, &Handle, NULL, &Record, NULL))) {
    Bytes = (CONST UINT8 *)Record;
    if (Record->Type == 0 && Record->Length >= 6) {
      Bios = C612SmbiosString (Record, Bytes[5]);
    } else if (Record->Type == 1 && Record->Length >= 6) {
      if (Vendor != NULL) {
        return FALSE;
      }
      Vendor = C612SmbiosString (Record, Bytes[4]);
      Product = C612SmbiosString (Record, Bytes[5]);
    }
  }
  if (gRT->GetVariable (C612_SETUP_NAME, &gC612SetupVarStoreGuid, NULL, &Setup, NULL) != EFI_BUFFER_TOO_SMALL ||
      gRT->GetVariable (C612_INTEL_SETUP_NAME, &gC612SetupVarStoreGuid, NULL, &IntelSetup, NULL) != EFI_BUFFER_TOO_SMALL) {
    return FALSE;
  }
  return C612MatchBoard (Vendor, Product, Bios, &gC612SetupVarStoreGuid, Setup, IntelSetup);
}

BOOLEAN EFIAPI C612MatchBoard (
  IN CONST CHAR8 *Vendor,
  IN CONST CHAR8 *Product,
  IN CONST CHAR8 *Bios,
  IN CONST EFI_GUID *StoreGuid,
  IN UINTN SetupBytes,
  IN UINTN IntelSetupBytes
  )
{
  return (BOOLEAN)(
    Vendor != NULL && Product != NULL && Bios != NULL && StoreGuid != NULL &&
    AsciiStrCmp (Vendor, C612_BOARD_VENDOR) == 0 &&
    AsciiStrCmp (Product, C612_BOARD_PRODUCT) == 0 &&
    AsciiStrCmp (Bios, "A34") == 0 &&
    CompareGuid (StoreGuid, &gC612SetupVarStoreGuid) &&
    SetupBytes == C612_SETUP_SIZE && IntelSetupBytes == C612_INTEL_SETUP_SIZE
    );
}

CONST C612_FIELD_DESC *
EFIAPI
C612GetFieldDesc (
  IN C612_FIELD_ID  FieldId
  )
{
  if ((UINTN)FieldId >= (UINTN)C612_FID_COUNT) {
    return NULL;
  }
  return &gC612BoardProfile[FieldId];
}
