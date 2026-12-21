# C612 GUI v1

Shared write-locked A34 setup application for Tower 5810 and Tower 7810. The required board argument selects the frozen C612 ConfigLib profile, config namespace, exact native SMBIOS identity and matching GUI File GUID. The compiler generates a local INF from the selected frozen profile. Both production applications have the native save and apply gates locked at zero.

```powershell
python build/c612-p3v1/compile.py --board t5810
python build/c612-p3v1/compile.py --board t7810
python build/c612-p3v1/run.py --board t5810
python build/c612-p3v1/run.py --board t7810
```

The hardware tab polls the generated EC table with its explicit sparse EC indices. It shows one CPU entry per populated package, with guarded readback for CPUID, the existing microcode revision latch, OC/power locks, ring limits and the FIVR mailbox status. The T7810 view marks CPU 2 and its unavailable EC channels as absent on a single-package system. Live FIVR voltage targets would require a mailbox command and are left unavailable in the read-only GUI.

The six external connectors follow the generated IIO 0/PCH map. The PCIe tab presents saved IFR values independently of negotiated links, and retains the Speed, ASPM and HotPlug references as read-only. T7810 has an IIO 1 view for PCI1 and its children. It includes the three Socket 1 IOU fields and uses PCI1 root-path evidence before classifying a live node as IIO 1. The node inventory shows the current NVMe PCI I/O `BY_DRIVER` owner. ACS is visible in the shared PCIe settings. The EDK2 NVMe request is a separate default-off UEFI-only option. The T7810 OC inspector shows NoTBU and explains that stock early microcode stays in place pending physical AP resume evidence.

The OVMF runner passed **53 T5810 checks across six boots** and **103 T7810 checks across five boots**, including an extra single-socket unlocked T7810 boot. All passed with zero OVMF ASSERTs. The 43 screenshots and the test logs remain under ignored `runs/<board>/`. Real targets run read-only in OVMF. Synthetic targets exercise mock setup writes only in QEMU TCG. Use `--sockets 1` or `--sockets 2` to select a T7810 fixture topology. EFI outputs are under ignored `bin/<board>/`. [Manifest](SHA256SUMS.txt)
