# C612 Setup GUI v2

| Key | Behavior |
| --- | --- |
| **F7** | Takes a snapshot of the matching board’s current flight log and shows package count, watchdog and dispatch milestones. Scroll with arrows or Page Up/Page Down. |
| **F8** | Exports to a mounted, writable removable FAT32 USB volume. Select a volume when several are present. The GUI reports the chosen `C612-LOGS/T5810/CAP_0001` or `C612-LOGS/T7810/CAP_0001` path and reserves a new number on every export. |
| **F10** | Choose cold or warm reboot into Custom Setup, warm reboot into stock Setup or normal boot, or discard and exit. The write-locked build offers plain cold/warm reset. Changes and one-shot routing are write-protected there. |

F8 captures the current DXE log, repeatable hardware observations and decoded saved/staged settings. The hardware report lists identity strings and Type 9 downstream addresses, per-package guarded MSRs, variable sizes/attributes, topology and NVMe ownership, system-reported DIMM/SPD data, the IMC register snapshot when present, and EC sensor values. The native EC A6 query requests the current mode. Missing protocols, devices or variables are reported. The exporter uses the DXE log protocol in production and writes only when requested through F8.

The `nvram/` subdirectory contains the available raw Setup, IntelSetup, BifurcationData and ModConfig variables. These captures are private. An interrupted export can leave a partial capture folder, which the next export skips.

```powershell
foreach ($board in 't5810','t7810') {
    python build/c612-p3v2/compile.py --board $board
    python build/c612-p3v2/run.py --board $board
}
```

The snapshot tests load the matching [DXE and harness](../c612-p4v2/README.md) from a USB boot fixture, then verify two captures on a separate virtual USB disk. `--snapshots-only` and `--regression-only` select individual suites. Screenshots, captures and guest pflash stay under ignored `runs/`.

## OVMF verification

| Board | Legacy GUI checks | F7/F8/F10 checks | Boots | ASSERTs |
| --- | ---: | ---: | ---: | ---: |
| T5810 | 53 | 36 | 8 | 0 |
| T7810 | 103 | 72 | 9 | 0 |

Every snapshot fixture opened F7, scrolled the log and exported two complete captures through F8. The host compared the first capture byte for byte after the second export. The suite checked synthetic Type 1/2/9 records, raw downstream bus, variable attributes, NVMe owner and board-specific EC row counts. The production F10 fixture issued a cold reset without creating NextBoot. The active mock used a warm reset and verified the CustomGui record in guest pflash.

Representative PNGs are in `runs/verified/t7810/snapshot-unlocked-2s/`. The T7810 snapshot matrix includes both builds on one and two populated packages.
