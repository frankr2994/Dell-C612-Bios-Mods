# V4PeiProbe 1.0 — Pre-DRAM / Pre-`RST_CPL1` IA32 XIP PEIM & F23c Image Splicer (`build/c612-p1v9`)

Minimal, 100% XIP-flash-safe (zero writable `.data`/`.bss` sections), `#GP`-guarded IA32 PEIM that runs **inside `FV_BB` `APRIORI` slot #12 — BEFORE `GenericComponentPei`, BEFORE `MeUma`, and BEFORE `UncoreInitPeim` (`MRC` / `RST_CPL1`)** — and again via a `gEfiPeiMemoryDiscoveredPpiGuid` callback immediately after DRAM init.

Both snapshots are exported in a checksummed custom GUID HOB (`7A4E9C21-3F8B-4D62-91E4-5C2B8A17D063`) automatically decoded and diffed against DXE by [V4DeepSweep 1.0](../c612-p1v8/README.md).

## What It Settles Directly in Pre-DRAM PEI

1. **Pre-DRAM / Pre-`RST_CPL1` `#GP`-guarded `RDMSR 0x61E` (`MSR_PCIE_PLL_RATIO`):** The definitive silicon test for whether DMI/PEG `5:4` (`125 MHz`) gear ratios exist prior to `RST_CPL1` / `DRAM_INIT_DONE` or are fused off in retail `0x406F1` silicon.
2. **Pre- vs. Post-`RST_CPL1` snapshots of:**
   - 26 `#GP`-guarded MSRs (`0x08B, 0x0CE, 0x150, 0x194, 0x198, 0x199, 0x1AC..0x1AF, 0x1FC, 0x300, 0x601, 0x603, 0x610, 0x615, 0x61E, 0x620, 0x636, 0x638, 0x648..0x64C, 0x690`)
   - Uncore PCU (`1E.0..1E.4`, `CAPID0..6`, `BIOS_RESET_CPL`), VCU (`1F.0`), UBOX scratchpads (`10.7` `0x40..0x7C`), PCH `MEI` (`00:16.0`) & `LPC` (`00:1F.0`)
   - Read-only `MSR 0x150` OC Mailbox queries (`0x01` domains `0..4`, `0x02`, `0x10` domains `0/2/3`, `0x12`, `0x14`, `0x18`, `0x1A`, `0x1C` cores `0..1`) — strictly assembly-allowlisted
   - Read-only Grantley B2P Mailbox commands `0x05` (`READ_PCU_MISC_CONFIG`) and `0x87` (`1E.1` `0x8C`/`0x90`)
3. **S3-safe & non-blocking:** Exits immediately on `BOOT_ON_S3_RESUME`, skips mailbox writes on non-Grantley CPUs, uses bounded polling, and always returns `EFI_SUCCESS`.

## Spliced Output Images (in gitignored `runs/`)

| Output Image | Base Firmware | Microcode | Purpose |
|---|---|---|---|
| `runs/X99UD4P-F23c-PeiProbe.bin` | Stock `X99UD4P.23c` | `0x0B00002E` | Pre-`RST_CPL1` + Post-DRAM PEI sweep on stock microcode |
| `runs/X99UD4P-F23c-Rev0-PeiProbe.bin` | [Step 4 Rev-0](../c612-p1v7/README.md) | `0x00000000` | **Combined Phase 2 (Rev-0) + Phase 3 (Pre-`RST_CPL1` PEI) in ONE flash!** |

## Exact Surgical Binary Fence (Zero Shifted Modules)

Only two tightly fenced regions inside `FV_BB` (`0x00C00000..0x00FFFFFF`) are touched:
1. **`0x00C00078..0x00C00143` (File 01, `0xCC` bytes):** Stock 11-entry `APRIORI` turned in-place into a valid `EFI_FV_FILETYPE_FFS_PAD` (`0xF0`).
2. **`0x00D3F9F0` (inside the 2.74 MiB `0xFF` free tail of File 82 PAD):**
   - `0x00D3F9F0`: New 12-entry `APRIORI` FFS (exact 11 stock GUIDs + `V4PeiProbe` as entry #12).
   - `0x00D3FAD0`: `V4PeiProbe.ffs` (`PEI_DEPEX` + `GenFw`-rebased IA32 XIP PE32 at `0xFFD3FB04` + UI + Version).
   - Aligned tail: Shrunk `EFI_FV_FILETYPE_FFS_PAD` header terminating cleanly at `0x00FFDBB8`.

Flash Descriptor, ME, GbE, DXE FV, `FV_BB` header, File 00 (`ExtHeader`), Files 02..81, FIT, MPDT, **Startup AP data (`0x00FFD000`)**, and **Volume Top File (`0x00FFDBB8`)** remain 100% byte-identical.

## Pre-Flash Safety Checklist

1. Confirm **`B_BIOS`** holds verified stock F23c (`SHA-256 27abdc6ac0e50d6d6ca0e937c0a7ab1efe8d2c53c46532b68f0cb1a5fb955517`).
2. Flash **`M_BIOS` ONLY** (never `B_BIOS`).
3. When flashing `X99UD4P-F23c-Rev0-PeiProbe.bin`, **boot strictly to UEFI USB (`V4DeepSweep`)** — never boot Windows/Linux at microcode rev `0` (**Erratum BDX90**).
4. Inspect `PEI_PRE_DRAM`, `PEI_POST_DRAM`, and `PEI_VS_DXE` in the generated `V4D-###.TXT` log.

## Offline Build, Splice & Live Read-Only PFLASH XIP QEMU Verification

```powershell
python -B build/c612-p1v9/compile.py
python -B build/c612-p1v9/splice_f23c.py
python -B build/c612-p1v9/verify_qemu_pei.py
```

## Verified Build & Spliced Image Hashes

| Artifact | Size | SHA-256 |
|---|---:|---|
| `bin/V4PeiProbe.efi` (IA32 XIP PEIM, 0 flash writes) | `5,920 B` | `9bc8900c7ff321f551d6bf9a110814d19cff06fad6c2f9d9ab7d4e8915d7dd03` |
| `runs/X99UD4P-F23c-PeiProbe.bin` (Stock `0x0B00002E` + `V4PeiProbe`) | `16,777,216 B` | `e5fa500b561371e426f58f5784d62570174826fefc10ab68b5fedd6429762282` |
| `runs/X99UD4P-F23c-Rev0-PeiProbe.bin` (Rev-0 `0x00000000` + `V4PeiProbe`) | `16,777,216 B` | `2629181bd1d4199b05ba72b4b626d27a23c6da76828cc898e1fcd03976ea3620` |
