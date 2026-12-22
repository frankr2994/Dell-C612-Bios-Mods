# C612 ConfigLib v2

This version extends the frozen [C612 ConfigLib v1](../c612-p2v1/README.md). The board profiles still own the SMBIOS and IFR selection, and ModConfig stays on schema `0x0202`.

| Interface | Layout and scope |
| --- | --- |
| `C612_BOOT_LOG_PROTOCOL` | Board-specific protocol exposes a 16,384-byte boot-services RAM snapshot. The header carries the selected board, package count, watchdog state, observed milestones, length and truncation flag. The remaining bytes hold timestamped ASCII text. |
| `C612BootLog` | Same layout under a separate, board-specific variable GUID. The optional mirror uses volatile boot-service and runtime access (`0x6`). DXE only mirrors when the shared write gate permits it. |
| `C612NextBoot` | A 12-byte, versioned, board-tagged CRC32 record under its own GUID with nonvolatile boot-service attributes (`0x3`). Targets are `0` (normal), `1` (custom GUI), and `2` (stock Setup). A missing record means normal boot. Invalid data fails closed. |

`gen_profile.py` generates both board namespaces. The log reader prefers the live protocol and checks the board, version, length and termination. The NextBoot writer uses the shared write gate and verifies its readback. The `real` target rejects all NextBoot writes. The OVMF mock targets exercise writing and consumption on disposable guest pflash.

```powershell
python build/c612-p2v2/gen_profile.py --board t5810
python build/c612-p2v2/gen_profile.py --board t7810
foreach ($board in 't5810','t7810') {
    python build/c612-p2v2/compile.py --board $board
    python build/c612-p2v2/run.py --board $board
}
```

Generated headers are reviewed source. Local EFI builds and test output are ignored. The two downstream packages link this version via `PACKAGES_PATH`.

The full OVMF matrix passed 471 T5810 checks and 496 T7810 checks over eight boots with zero ASSERTs. The harness tests peer GUIDs, foreign payloads, invalid CRCs and the production write gate.
