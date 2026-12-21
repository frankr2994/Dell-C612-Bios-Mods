// Included only in the private copy of the pinned EDK2 bus driver.
#include <C612NvmePolicy.h>
#include <C612DxeGuids.h>

STATIC BOOLEAN
NvmePermitted (VOID)
{
  STATIC EFI_GUID Guid = C612_NVME_POLICY_GUID;
  STATIC BOOLEAN Denied;
  C612_NVME_POLICY_PROTOCOL *Policy = NULL;
  if (Denied || EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, (VOID **)&Policy)) ||
      Policy == NULL || Policy->Magic != C612_NVME_MAGIC ||
      Policy->Size != sizeof (*Policy) || Policy->Revision != 1 ||
      Policy->Reason != NvmeAllowed || Policy->AllowEdk2Nvme != 1 || Policy->SafeMode != 0) {
    Denied = TRUE;
    return FALSE;
  }
  return TRUE;
}

EFI_STATUS NvmeDisableController (IN NVME_CONTROLLER_PRIVATE_DATA *Private);
EFI_STATUS UnregisterNvmeNamespace (EFI_DRIVER_BINDING_PROTOCOL *This, EFI_HANDLE Controller, EFI_HANDLE Handle);

STATIC EFI_STATUS
UnwindNvmeBus (EFI_DRIVER_BINDING_PROTOCOL *This, EFI_HANDLE Controller)
{
  EFI_OPEN_PROTOCOL_INFORMATION_ENTRY *Info = NULL;
  UINTN Count = 0;
  EFI_STATUS Status = gBS->OpenProtocolInformation (Controller, &gEfiNvmExpressPassThruProtocolGuid, &Info, &Count);
  if (EFI_ERROR (Status)) return Status;
  for (UINTN I = 0; I < Count; ++I) {
    if (Info[I].AgentHandle == This->DriverBindingHandle &&
        (Info[I].Attributes & EFI_OPEN_PROTOCOL_BY_CHILD_CONTROLLER)) {
      Status = UnregisterNvmeNamespace (This, Controller, Info[I].ControllerHandle);
      if (EFI_ERROR (Status)) break;
    }
  }
  if (Info) FreePool (Info);
  if (EFI_ERROR (Status)) return Status;
  return NvmExpressDriverBindingStop (This, Controller, 0, NULL);
}
#if C612_NVME_TEST
#define NVME_BINDING_VERSION 0x11
STATIC BOOLEAN InjectNvmeFailure (VOID)
{
  EFI_GUID Guid = C612_NVME_FAULT_GUID;
  UINT32 *Counter;
  if (EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, (VOID **)&Counter))) return FALSE;
  ++*Counter;
  return TRUE;
}
#else
#define NVME_BINDING_VERSION 0x10
#endif
