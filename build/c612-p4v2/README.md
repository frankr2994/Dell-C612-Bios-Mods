# C612 DXE flight recorder and one-shot Setup

ModInit records TSC-stamped entry protocol presence, per-package CPUID/MSRs, PCU discovery, C612 PCH SPI protection, watchdog and OC outcomes, ReBAR device results, S3 script counts and NVMe policy. The log records AMI protocol installation and, when the hook is active, the actual setup-loop handoff. EndOfDxe is an observed event, so a driver loaded after the event cannot recover its earlier timestamp. ReadyToBoot and the hooked AMI handoff report current NVMe controller owners.

The recorder always provides the board-scoped RAM protocol. Write-enabled OVMF guests also update the volatile `C612BootLog` mirror. Write-locked production has the RAM protocol only and leaves the native NVRAM, hardware apply and F2 gates at zero.

The OVMF AMI stub exercises the one-shot flow on a USB-booted machine without an OS disk. A valid request is cleared before custom Setup starts. Clean custom entry clears the watchdog attempt counter. Safe Mode consumes and bypasses a custom request. Stock Setup receives a plain F2 through the existing input interface. T7810 retains stock microcode and the dual-socket IA32 thunk restriction.

The gated NVMe source remains based on the pinned `edk2-stable202611` intake. Arbitration continues to use production binding version `0x10` and the test-only `0x11` challenger.

```powershell
foreach ($board in 't5810','t7810') {
    python build/c612-p4v2/compile.py --board $board
    python build/c612-p4v2/run.py --board $board --jobs 3
    python -B build/c612-p4v2/measure.py --board $board
}
```

`next` selects the one-package diskless chain, and `next2` selects the two-package T7810 chain. The measurement estimates firmware-volume use from the production EFI files without creating any firmware image. Physical Dell dispatch timing, EC readback and cold/S3 behavior remain for bench verification.

## Production footprint

| Board | Module | Raw PE32 | EDK2 LZMA | DEPEX |
| --- | --- | ---: | ---: | ---: |
| T5810 | C612Gui | 198,144 B | 54,058 B | 0 B |
| T5810 | C612ModInitDxe | 67,072 B | 18,276 B | 90 B |
| T5810 | C612NvmExpressDxe | 34,304 B | 15,498 B | 18 B |
| T7810 | C612Gui | 197,632 B | 53,799 B | 0 B |
| T7810 | C612ModInitDxe | 67,072 B | 18,312 B | 90 B |
| T7810 | C612NvmExpressDxe | 34,304 B | 15,498 B | 18 B |

| Payload set | Projected aligned FFS | Free in Dell DXE FV | Individual LZMA sum | Free in physical parent FV (proxy) |
| --- | ---: | ---: | ---: | ---: |
| T5810 | 299,824 B | 1,475,176 B | 87,832 B | 1,272,728 B |
| T7810 | 299,312 B | 1,475,688 B | 87,609 B | 1,272,951 B |

Both projections use T7810’s measured 1,775,000 B Dell DXE free space and 1,360,560 B physical parent tail. The T7810 set uses 16.863% and 6.439% of those budgets, respectively. The parent figure uses individual compressed PE32 sizes. The actual packed result depends on whole-volume compression and alignment.

## OVMF verification

| Board | Boots | Checks passed | ASSERTs |
| --- | ---: | ---: | ---: |
| T5810 | 50 | 607 | 0 |
| T7810 | 52 | 652 | 0 |

The suite includes cold and warm persistent-pflash resets, consumption before the custom GUI child starts, watchdog reset on clean custom entry, one-shot stock F2 and Safe Mode override. The test checks board-scoped RAM and volatile log copies, both-socket RAPL and ReBAR S3 records, IA32 suppression, the original F2 fallbacks and the full NVMe policy/arbitration matrix.
