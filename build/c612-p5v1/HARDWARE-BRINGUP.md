# T7810 physical bring-up checklist

**Current gate is owner review of offline Stage 5A.** Obtain explicit authorization for bench work. Use stock A34 as the reference and keep backups and identifiers local. [Dell T7810 A34 release](https://www.dell.com/support/home/en-ca/drivers/driversdetails?driverid=8h1nw)

## 1. Recovery and capture

1. Record the board model and package population in the private bench notes. Identify the flash component and validate the programmer, adapter and target voltage using the component and programmer documentation before connecting.
2. Take two independent external programmer reads of the entire 16 MiB chip. Compare byte length and SHA-256 and retain both privately. Preserve the original board data and check the descriptor region layout against [Phase 0](../t7810-phase0/Phase0-T7810.md).
3. Verify that the recovery setup can restore a known-good stock image, obtain a matching post-recovery readback and reach stock POST. Complete any recovery write test only under the bench authorization. Preserve the original stock reads and resume from verified stock firmware.

## 2. Stock cold boot and S3 baseline

4. Boot the T7810 build of the read-only C612 probe on stock A34. Use `build/c612-p1v1/bin/t7810/EFI/BOOT/BOOTX64.EFI` from FAT32 USB. Collect the one-package and two-package configurations available for testing. Keep separate cold-boot evidence for each. [Probe instructions](../c612-p1v1/README.md)
5. Capture and correlate the following with the [Phase 0 evidence list](../t7810-phase0/Verification.md).

| Area | Required evidence |
|---|---|
| Identity and Setup | Live SMBIOS Type 1 manufacturer and model, Type 2 corroboration, exact Setup/IntelSetup sizes, and native attributes for Setup, IntelSetup, BifurcationData and SLOTS DATA. Archive private Setup and IntelSetup backups through a separately authorized read-only capture path. |
| CPUs and uncore | Package-to-logical-CPU topology, per-logical-CPU CPUID and microcode, guarded `MSR 0x13A`, and `0x194[20]`, `0x610[63]`, `0x620`, `0x150` and `0xCE`. Correlate Socket 0 and Socket 1 with PCU PCI B:D.F and the two per-package RAPL MMIO DWORDs. |
| Flash access | Runtime `BIOS_CNTL`, SPIBAR `HSFS` and `PR0` through `PR4`. Verify authorization and the effective BIOS-region write path at the intended bench boot state. An IFD host mask alone cannot establish runtime permission. |
| PCIe and storage | The six chassis connector routes, Type 9 raw downstream buses, bridge ancestry and active splits. Correlate BifurcationData with requested IFR bytes and detected links. Check the IIO 1 window, ReBAR and Above 4G allocation and stock NVMe controller ownership. |
| EC and stock fallback | Raw temperature and fan values from the 10/6 channel inventory, including the CPU 2 absent case. Verify scaling, nominal versus live fan readings and stock Setup/ePSA behavior. |

   Use Intel's register descriptions to interpret flash-access status and protected ranges. Stop the bench write plan if the requested access is blocked or unresolved. [Intel C610 PCH BIOS_CNTL](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/x99-chipset-pch-datasheet.pdf#page=383) · [Intel C610 SPIBAR registers](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/x99-chipset-pch-datasheet.pdf#page=769)

6. Capture true S3 entry and wake on stock A34 using an authorized read-only collector appropriate to the running system. Record the stock script, AP restore order, and per-socket lock, microcode and PCU results before sleep and after wake. The preboot USB probe provides a cold baseline. A reboot that returns to the USB probe does not establish S3 restoration.

## 3. Stage progression

7. **Stage 5A, write-locked dry run.** Generate a candidate from the verified capture for this machine and rerun the offline audit. Match the intended image format and local manifest to the authorized bench method. Reserve the full image for the authorized external programmer route. Reserve the BIOS-only slice for a separately authorized BIOS-region FPT 9.1 route after runtime access is verified. Check stock POST, Setup hotkeys, ePSA, UEFI storage boot, and S3. Collect a post-test readback for comparison. The native NVRAM, apply and F2 gates remain at zero.
8. **Stage 5B, GUI and F2.** Require a fresh reviewed offline build and explicit phase authorization. Verify native dispatch timing and board identity, F2 launching the board-matched GUI, Shift+F2 and F1 stock fallbacks, and stock fallback on missing GUI or image-load failure. Keep OC, ReBAR and native config writes disabled for this phase.
9. **Stage 5C, active features.** Require successful Stage 5B, verified cold and S3 captures, recovery and new authorization. Validate the two-failure watchdog and native policy, then introduce OC and ReBAR with per-package readback and test UEFI-only NVMe opt-in and fallback. Keep T7810 early microcodes stock and keep dual-socket WithTBU and the dual-socket IA32 MSR thunk gated off until separately reviewed evidence establishes AP restore order and a safe replay context. Require validated pre-DXE recovery before considering memory-training overrides.
