#include <Uefi.h>
#include <Library/UefiLib.h>
EFI_STATUS EFIAPI UefiMain(EFI_HANDLE H, EFI_SYSTEM_TABLE *S) {
 Print(L"T5810 build smoke PASS\r\n");
 return EFI_SUCCESS;
}
