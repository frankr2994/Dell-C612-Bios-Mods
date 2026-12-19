/** @file
  Single translation-unit instantiation of the auto-generated A34 board profile
  and GUID definitions for T5810ConfigLib.
**/

#define T5810_BOARD_PROFILE_DEFINE_TABLES
#include <Library/T5810ConfigLib.h>

EFI_GUID  gT5810SetupVarStoreGuid = T5810_SETUP_VARSTORE_GUID_INIT;
EFI_GUID  gT5810ModConfigGuid     = T5810_MOD_CONFIG_GUID_INIT;

CONST T5810_FIELD_DESC *
EFIAPI
T5810GetFieldDesc (
  IN T5810_FIELD_ID  FieldId
  )
{
  if ((UINTN)FieldId >= (UINTN)T5810_FID_COUNT) {
    return NULL;
  }
  return &gT5810BoardProfile[FieldId];
}
