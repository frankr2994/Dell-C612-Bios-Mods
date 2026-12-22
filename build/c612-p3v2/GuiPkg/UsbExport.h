#ifndef C612_USB_EXPORT_H_
#define C612_USB_EXPORT_H_

#include <Protocol/SimpleFileSystem.h>
#include <C612BootLog.h>
#include "GuiInternal.h"
#include "SlotMap.h"

typedef struct {
  EFI_HANDLE Handle;
  UINT32 MediaId;
  CHAR8 Label[40];
} C612_USB_VOLUME;

UINTN C612FindUsbVolumes (OUT C612_USB_VOLUME *Volumes, UINTN Capacity);
EFI_STATUS C612ExportUsb (
  CONST C612_USB_VOLUME *Volume, CONST C612_HW_CAPS *Caps,
  CONST C612_GUI_TELEMETRY *Telemetry, CONST SLOT_MAP *Slots,
  C612_STORE_SESSION *Session, CONST C612_MOD_CONFIG *Saved,
  CONST C612_MOD_CONFIG *Staged, OUT UINTN *CaptureNumber
  );

#endif
