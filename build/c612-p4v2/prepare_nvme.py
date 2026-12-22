"""Materialize only the pinned bus-driver package in private build scratch."""
import argparse
import runpy
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EDK = ROOT / "toolchain/edk2"
PKG = "MdeModulePkg/Bus/Pci/NvmExpressDxe"
OUT = Path(__file__).resolve().parent / "NvmeUpstream"
PROJECT_GUIDS = runpy.run_path(str(ROOT / "build/c612-p2v2/gen_profile.py"))["PROJECT_GUIDS"]


def board_guid(board, name):
    return board + PROJECT_GUIDS[name][4:]


def prepare(board):
    out = OUT / board
    out.mkdir(parents=True, exist_ok=True)
    for src in (EDK / PKG).iterdir():
        if src.suffix not in (".c", ".h", ".uni", ".inf"):
            continue
        data = subprocess.check_output(["git", "-C", str(EDK), "show",
                                        f"edk2-stable202611:{PKG}/{src.name}"])
        text = data.decode("utf-8").replace("\r\n", "\n")
        if src.suffix == ".inf":
            text = text.replace("= NvmExpressDxe\n", "= C612NvmExpressDxe\n")
            text = text.replace("5BE3BDF4-53CF-46a3-A6A9-73C34A6E5EE3", board_guid(board, "NVME_FILE_GUID"))
            text = text.replace("= UEFI_DRIVER", "= DXE_DRIVER")
            text = text.replace("[Packages]", "[Packages]\n  ConfigLib/ConfigLib.dec\n  DxePkg/DxePkg.dec")
            text += f"\n[Depex]\n  gC612NvmePolicy{board}ProtocolGuid\n"
        if src.name == "NvmExpress.c":
            text = adapt(text)
        dest = out / src.name
        result = text.encode("utf-8")
        if not dest.exists() or dest.read_bytes() != result:
            dest.write_bytes(result)


def adapt(text):
    # Keep upstream line numbers explicit. Changes here apply only to the pinned tag.
    lines = text.splitlines(keepends=True)

    def replace(first, last, code):
        lines[first-1] = code + "\n"
        for i in range(first, last):
            lines[i] = ""

    replace(12, 12, '#include <NvmeGate.h>')
    replace(20, 20, '  NVME_BINDING_VERSION,')
    replace(803, 803, '  if (!NvmePermitted ()) return EFI_UNSUPPORTED;')
    replace(960, 960, """  BOOLEAN AttributesSaved = FALSE;
  BOOLEAN InitAttempted = FALSE;
  BOOLEAN NewController = FALSE;
  BOOLEAN OpenedPath;

  if (!NvmePermitted ()) return EFI_UNSUPPORTED;""")
    replace(978, 978, '  OpenedPath = (BOOLEAN)(Status == EFI_SUCCESS);')
    replace(991, 991, '    if (OpenedPath) gBS->CloseProtocol (')
    replace(1004, 1004, """    NewController = TRUE;
    Private = AllocateZeroPool (sizeof (NVME_CONTROLLER_PRIVATE_DATA));""")
    replace(1026, 1026, "    AttributesSaved = TRUE;")
    replace(1074, 1074, """      if (!EFI_ERROR (Status)) Status = EFI_DEVICE_ERROR;
      goto Exit;""")
    replace(1094, 1094, """    InitAttempted = TRUE;
    Status = NvmeControllerInit (Private);""")
    # Do not dismantle an existing bus on a repeated Start.
    replace(1143, 1143, '      return Status;')
    replace(1148, 1148, '  Status = EFI_SUCCESS;')
    replace(1173, 1175, """  if (!NewController) return Status == EFI_ALREADY_STARTED ? EFI_SUCCESS : Status;
#if C612_NVME_TEST
  if (InjectNvmeFailure ()) Status = EFI_DEVICE_ERROR;
#endif
  if (EFI_ERROR (Status)) {
    EFI_STATUS Cleanup = UnwindNvmeBus (This, Controller);
    return EFI_ERROR (Cleanup) ? Cleanup : Status;
  }
  return EFI_SUCCESS;""")
    replace(1178, 1178, """  if (Private != NULL && Private->TimerEvent != NULL) {
    gBS->CloseEvent (Private->TimerEvent);
  }
  if (InitAttempted) {
    NvmeDisableController (Private);
  }
  if (AttributesSaved) {
    PciIo->Attributes (PciIo, EfiPciIoAttributeOperationSet, Private->PciAttributes, NULL);
  }
  if ((Private != NULL) && (Private->Mapping != NULL)) {""")
    replace(1191, 1194, '')
    replace(1205, 1205, '  if (OpenedPath) gBS->CloseProtocol (')
    replace(1289, 1289, '      Status = gBS->UninstallMultipleProtocolInterfaces (')
    replace(1295, 1295, '      if (EFI_ERROR (Status)) return Status;')
    replace(1299, 1299, """      NvmeDisableController (Private);
      Private->PciIo->Attributes (Private->PciIo, EfiPciIoAttributeOperationSet, Private->PciAttributes, NULL);""")
    # NN is an upper bound. A zero-capacity Identify result is a namespace hole.
    replace(108, 108, '    Status = EFI_NO_MEDIA;')
    replace(303, 303, '    Status = gBS->OpenProtocol (')
    replace(311, 311, """    if (EFI_ERROR (Status)) {
      EFI_STATUS Cleanup = UnregisterNvmeNamespace (&gNvmExpressDriverBinding,
                                                   Private->ControllerHandle, Device->DeviceHandle);
      Device = NULL;
      if (EFI_ERROR (Cleanup)) Status = Cleanup;
      goto Exit;
    }""")
    replace(396, 396, '      return Status == EFI_NOT_FOUND ? EFI_SUCCESS : Status;')
    replace(404, 406, """    if (EFI_ERROR (Status) && Status != EFI_ALREADY_STARTED && Status != EFI_NO_MEDIA) return Status;""")
    replace(1412, 1412, """                  &gEfiCallerIdGuid,
                  &gNvmExpressDriverBinding,
                  NULL""")
    # Publish an image identity even when loaded from a buffer by the harness.
    replace(1505, 1505, """                 &gEfiCallerIdGuid,
                 &gNvmExpressDriverBinding,
                 NULL""")
    return "".join(lines)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--board", choices=("t5810", "t7810"), required=True)
    prepare(parser.parse_args().board[1:])
