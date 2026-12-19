# Precision T5810 A34 | Offline Phase 4 Static Notes (S3 Boot Script & Cold-Boot OC Lock)

Read-only static analysis of stock A34 modules extracted in Phase 0 (`S3Save`, `S3Resume`, `S3Resume2Pei`, `BootScriptHideDxe`, `BootScriptHideSmm`, `BootScriptHidePei`, `AcpiS3SaveDxe`, `PpmInitialize`, `PlatformCpuPolicy`, `OcInit`, and `UncoreInitPeim`). All temporary disassemblies were kept outside the repository; zero OEM binaries or ROM images were modified.

---

## 1. A34 S3 Boot Script Support (`S3Save` + `S3Resume` + `BootScriptHide*`)

### Protocol & Lifecycle Chain
1. **`S3Save` (`26A2481E-4424-46A2-9943-CC4039EAD8F8`, X64 DXE):** Publishes standard PI `EFI_S3_SAVE_STATE_PROTOCOL` (`E857CAF6-C046-45DC-BE3F-EE0765FBA887`) and `EFI_S3_SMM_SAVE_STATE_PROTOCOL` (`D2B2B828-0826-48A7-B3DF-983C006024F0`), storing the script table referenced by `AcpiGlobalVariable` (`AF9FFD67-EC10-488A-9DFC-6CBF5EE22C2E`).
2. **`BootScriptHideDxe` (`A570F393-...`) / `BootScriptHideSmm` (`70B8BACB-...`):** On `ReadyToBoot`, `BootScriptHideDxe` triggers SW SMI `0xD6` so `BootScriptHideSmm` copies and hides the S3 boot script inside SMRAM.
3. **`BootScriptHidePei` (`9B8A0C3A-...`) -> `S3Resume` (`EFD652CC-...`, IA32 PEI):** On S3 resume (`BOOT_ON_S3_RESUME`), `BootScriptHidePei` hooks `EFI_PEI_S3_RESUME2_PPI` (`6D582DBC-DB85-4514-8FCC-5ADF6227B147`), triggers SW SMI `0xD7` to unhide the boot script from SMRAM, and chains into `S3Resume`.

### Supported `EFI_S3_SAVE_STATE_PROTOCOL.Write()` Opcodes
Both `S3Save.efi` (handler table at RVA `0x2C00`, 20 entries) and `S3Resume.efi` (jump table at `0xFFE19256` + `0x80..0x82` branch at `0xFFE19173`) implement:

| Opcode | Name | `S3Save` RVA | `S3Resume` VA | Safe on A34 S3 Resume? |
| --- | --- | --- | --- | --- |
| `0x00` / `0x01` | `IO_WRITE` / `IO_READ_WRITE` | `0x0B24` / `0x0BF8` | `0xFFE18A49` / `0xFFE18AAB` | **YES** (native IA32 PEI `CpuIo`) |
| `0x02` / `0x03` | `MEM_WRITE` / `MEM_READ_WRITE` | `0x0CEC` / `0x0DC4` | `0xFFE18B67` / `0xFFE18BC8` | **YES** (used by `PpmInitialize` for PCU MMCFG) |
| `0x04` / `0x05` | `PCI_CONFIG_WRITE` / `PCI_CONFIG_READ_WRITE` | `0x0EB4` / `0x0FB8` | `0xFFE18CC8` / `0xFFE18E48` | **YES** (native PEI `PciCfg2`) |
| `0x06` / `0x07` | `SMBUS_EXECUTE` / `STALL` | `0x10C4` / `0x1154` | `0xFFE19028` / `0xFFE19063` | **YES** |
| `0x08` | `DISPATCH` | `0x147C` | `0xFFE1908B` | **IA32 ONLY** (see critical warning below) |
| `0x09` | `DISPATCH_2` | `0x14D0` | `0xFFE190AC` | **BROKEN / IA32 ONLY** (ignores `Context`!) |
| `0x0A` | `INFORMATION` | `0x152C` | `0xFFE190C1` | **YES** (metadata/marker no-op) |
| `0x0B` / `0x0C` | `PCI_CONFIG2_WRITE` / `READ_WRITE` | `0x1588` / `0x1690` | `0xFFE18C8C` / `0xFFE18E09` | **YES** (supports non-zero PCI segment) |
| `0x0D`..`0x10` | `IO`/`MEM`/`PCI`/`PCI2` `_POLL` | `0x17B0`..`0x1AA4` | `0xFFE18B2A`..`0xFFE18EE3` | **YES** |
| `0x80`..`0x82` | Legacy `IO`/`MEM`/`PCI` `_POLL` | `0x11A8`..`0x138C` | `0xFFE190C8`..`0xFFE19194` | **YES** |

### Critical Finding on `DISPATCH` (`0x08`) and `DISPATCH_2` (`0x09`)
Disassembly of `S3Resume.efi` (`0xFFE18A22`..`0xFFE190C0`) proves two decisive constraints:
1. **`S3Resume.efi` executes the entire boot script in 32-bit IA32 protected mode.** Long mode (`CR4.PAE`, `EFER.LME`, `CR0.PG`) is only entered at `0xFFE1A0E0` after boot script completion to transfer control to a 64-bit OS FACS waking vector.
2. **At `0xFFE190AC` (`DISPATCH_2`), `S3Resume` copies 24 bytes and immediately `jmp`s to `0xFFE1909C` (`DISPATCH`):**
   - It pushes `(0, PeiServices)` onto the 32-bit stack and executes a **32-bit `call dword ptr [esp+68h]`** on the low 32 bits of `EntryPoint`.
   - It **ignores `DISPATCH_2`'s `Context` pointer completely**, and **never switches to X64 mode**.
3. **Consequence for `T5810ModInitDxe`:**
   - **Never pass an X64 DXE function pointer to `DISPATCH` or `DISPATCH_2`** on A34 — doing so would execute X64 instructions in IA32 mode and fault immediately on S3 resume.
   - **Preferred S3 replay strategy:**
     - Use native **`MEM_WRITE` (`0x02`)** and **`PCI_CONFIG_WRITE` (`0x04`)** opcodes wherever hardware exposes PCI/MMIO mirrors (e.g., Grantley PCU `PACKAGE_RAPL_LIMIT` mirror at Bus `U`, Dev `30`, Fun `0`, Regs `0xE8`/`0xEC` — the exact mechanism `PpmInitialize` uses at `FUN_00002bf4` — and PCIe ExtCap `0x0015` ReBAR control register restoration).
     - Record an **`INFORMATION` (`0x0A`)** breadcrumb so S3 script registration is auditable.
     - For CPU MSR replay (`0x610`, `0x620`, `0x150`) that cannot be expressed as PCI/MMIO writes, `PpmInitialize` appends entries to Intel's `ACPI_CPU_DATA->RegisterTable` (`FUN_00001314`). Any future boot-script MSR dispatch via `DISPATCH` (`0x08`) on A34 must use a self-contained **32-bit IA32 machine-code thunk** allocated in `< 4 GiB` `EfiACPIMemoryNVS` with parameters embedded directly in the NVS page (not via `DISPATCH_2` `Context`), and must remain gated behind `T5810_ALLOW_REAL_HW_APPLY` until verified on physical hardware with cold + S3 captures.

---

## 2. Cold-Boot OC Lock & `OcInit` Handoff

### End-to-End Trace of `MSR 0x194` Bit 20 (`OC_LOCK`)
1. **`PlatformCpuPolicy` (`76A7B4FC-...`, Main DXE FV `#47`, `FUN_00000348`):**
   - Reads `IntelSetup` (5,726 B) and copies byte `+0x1271` (`local_827`, IFR QID `0xC75` `Overclocking Lock`) verbatim into CPU Power Policy byte `+5` (`pbVar16[5] = local_827`), published via PCD index `0x29`.
   - Merges only 5 unrelated fields from `Setup` (`+0x6E`, `+0xB1`, `+0x60`, `+0x7F`, `+0x80`) into `IntelSetup`; it never overwrites `+0x1271` or `+0x14B3`.
2. **`PpmInitialize` (`3FFCAE95-...`, Main DXE FV `#14`):**
   - During DXE entry (`FUN_00000348`), writes `MSR 0x610` (`FUN_00002658`) and PCU `0xA0040E8`/`0xA0040EC` (`FUN_000028b8`), **without** setting lock bits yet.
   - Registers callback `FUN_0000082c` on `ExitPmAuth` (`D088A413-0A70-4217-BA55-9A3CB65C41B3`, signaled at `Bds` step 21).
   - Inside `FUN_0000180c` (lines 822–834), `PpmInitialize` sets `MSR 0x194` bit 20 (`0x100000`) **if and only if** `*(char*)(policy + 5) == 0` AND `(MSR_194 & 0xE0000) != 0`.
   - Therefore, setting **`IntelSetup +0x1271 = 1`** (inverted polarity: Lock Disabled) causes `policy[5] = 1`, which **completely prevents `PpmInitialize` from setting `MSR 0x194` bit 20** on cold boot and prevents it from recording a locked `0x194` in the S3 CPU register table.
3. **`UncoreInitPeim` (`FUN_ffe780a1` / `FUN_ffe78aeb`):**
   - Only writes Flex Ratio bits `15:8` and Flex Enable bit `16` (`(ratio | 0x100) << 8`) to PCU `0xA0340A0` and `MSR 0x194`; it **never sets bit 20 (`0x100000`)**.
4. **`OcInit` (`6540F933-...`, PEI `#28`, `FUN_ffe2a6e7`):**
   - Gates all PEI OC activity on `IntelSetup +0x14B3` (`local_259`, `OverClocking Feature`) and Grantley workstation platform IDs `0x13`/`0x14`/`0x15` (`HOB +0x5E`).
   - Only touches `MSR 0x150` (FIVR domains 0..6), `MSR 0x61E`, `MSR 0x620`, and VR SMBus/PCU mailbox when `+0x14B3 != 0`; it **never sets `MSR 0x194` bit 20**.

### Conclusion: No PEI Binary Patch Required
- **No PEI binary patch is required** for cold-boot OC lock avoidance or FIVR/power/Ring control.
- Setting `IntelSetup +0x1271 = 1` (and keeping `Turbo Power Limit Lock = 0` so `PpmInitialize` does not set `MSR 0x610` bit 63) keeps `MSR 0x194` and `MSR 0x610` unlocked through `ExitPmAuth`.
- **Watchdog safety architecture:** Keeping `IntelSetup +0x14B3 = 0` (leaving PEI `OcInit` idle) and performing FIVR/Ring/Power/TBU application in **Early DXE (`T5810ModInitDxe`)** ensures every custom OC/voltage tweak is strictly governed by the DXE **2-failure Safe Mode Watchdog** (whereas PEI `OcInit` executes before DXE and cannot be bypassed by a DXE watchdog).
- **Dispatch ordering note:** Because `PpmInitialize` writes `MSR 0x610` during Main DXE FV dispatch and locks on `ExitPmAuth` (`Bds` step 21), `T5810ModInitDxe` should apply custom OC/Power/Ring/FIVR targets both safely during Early DXE and/or via a pre-`ExitPmAuth` / `EndOfDxe` callback (checking lock bits before every write) so `PpmInitialize` cannot silently clobber custom PL1/PL2 values.
- **Physical verification item retained:** Confirm on live T5810 cold + S3 probe captures that `MSR 0x194[20] == 0` and `MSR 0x610[63] == 0` when `IntelSetup +0x1271 = 1` and `Turbo Power Limit Lock = 0`.
