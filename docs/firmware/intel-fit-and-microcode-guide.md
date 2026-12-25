# Board-Agnostic Intel FIT & Microcode Patching Guide (X99 / C612)

General reference for inspecting, compacting, and verifying the **Intel Firmware Interface Table (FIT)** and early CPU microcode Firmware Volume (FV) on LGA2011-3 (Intel X99 and C612) AMI Aptio V BIOS images.

> **Safety Rule:** Always preserve a verified external SPI dump (or board-native recovery path such as Gigabyte DualBIOS / external programmer) before modifying any FIT or microcode region. Never modify Startup ACM (`Type 0x02`), Boot Guard Key Manifest (`Type 0x0B`), or Boot Policy (`Type 0x0C`) entries.

---

## 1. Intel FIT Layout (FIT Specification r1.2.1)

1. **Reset Vector Pointer:** Physical address `0xFFFFFFC0` (64 bytes below top of 4 GiB / end of BIOS region) stores a 32-bit little-endian physical pointer to the FIT header.
2. **Entry Format (16 bytes each):**

| Offset | Size | Field | Notes |
|---:|---:|---|---|
| `+0x00` | 8 | `Address` | Little-endian 64-bit physical address (or ASCII `"_FIT_   "` in Type `0x00` header). |
| `+0x08` | 3 | `Size` | In Type `0x00` header: 24-bit count of 16-byte entries **including** the header itself. In Type `0x01` microcode entries: `0`. |
| `+0x0B` | 1 | `Reserved` | `0x00`. |
| `+0x0C` | 2 | `Version` | `0x0100` for Type `0x00` and Type `0x01`. |
| `+0x0E` | 1 | `Type` + `C_V` | Bits `[6:0]` = Entry Type (`0x00` Header, `0x01` Microcode, `0x02` Startup ACM, `0x7F` Unused). Bit `7` = `C_V` (Checksum Valid flag on header). |
| `+0x0F` | 1 | `Checksum` | When `C_V == 1`, byte-sum across all `Header.Size * 16` FIT bytes must equal **`0x00 (mod 256)`**. |

### Recomputing the FIT Header Checksum
When modifying any Type `0x01` microcode pointer or retiring a slot:
1. Set `Header[0x0E] |= 0x80` (`C_V = 1`).
2. Set `Header[0x0F] = 0x00`.
3. Compute `S = sum(FIT_bytes[0 .. Header.Size*16 - 1]) & 0xFF`.
4. Set `Header[0x0F] = (256 - S) & 0xFF`.
5. Verify `(sum(FIT_bytes) & 0xFF) == 0`.

---

## 2. Intel CPU Microcode Header Format (48 Bytes)

Every Haswell-EP (`0x306F2`) and Broadwell-EP (`0x406F1`) microcode record starts with a 48-byte (`0x30`) header:

| Offset | Size | Field | Validation Rule |
|---:|---:|---|---|
| `+0x00` | 4 | `HeaderVersion` | Must equal `0x00000001`. |
| `+0x04` | 4 | `UpdateRevision` | Revision ID (e.g., `0x43` for v3, `0x0B000038` for v4). |
| `+0x08` | 4 | `Date` | BCD `MMDDYYYY` (little-endian `YYYY` in low 16 bits, `DD` in `[23:16]`, `MM` in `[31:24]`). |
| `+0x0C` | 4 | `ProcessorSignature` | CPUID `EAX` (`0x000306F2` Haswell-EP, `0x000406F1` Broadwell-EP). |
| `+0x10` | 4 | `Checksum` | 32-bit little-endian DWORD sum across all `TotalSize` bytes must equal `0x00000000`. |
| `+0x14` | 4 | `LoaderRevision` | Must equal `0x00000001`. |
| `+0x18` | 4 | `ProcessorFlags` | Platform ID bitmask (`1 << ((MSR 0x17 >> 50) & 7)`). |
| `+0x1C` | 4 | `DataSize` | Encrypted payload size (`TotalSize - 0x30`; if `0`, legacy 2000 bytes). |
| `+0x20` | 4 | `TotalSize` | Total record size in bytes (aligned, typically multiple of `0x400`/`0x800`). |
| `+0x24` | 12 | `Reserved` | Zeroes. |

---

## 3. Safe Early Microcode Removal & Compaction Rules (for v3 TBU)

When removing `0x306F2` from an early microcode FV while preserving Broadwell-EP (`0x406F1`) and all other steppings:

1. **Audit ALL microcode load paths first:**
   - Hardware FIT (`Type 0x01` entries).
   - Pre-PEI Volume Top File (VTF) / PEI microcode FV scanner.
   - DXE `CpuMpDxe` and SMM `MicrocodeUpdate` scanners.
   - Confirm no duplicate `0x306F2` header exists inside another FV or PE32 section.
2. **Compact remaining records contiguously:**
   - Many PEI and `CpuMpDxe` scanners walk the microcode FV linearly and **stop immediately on the first non-v1 header** (e.g., `0xFFFFFFFF`).
   - Never zero or `0xFF`-fill a record in the middle of the list without shifting subsequent records down; otherwise `0x406F1` and later records become invisible to firmware scanners!
3. **Erase trailing gap & preserve `MPDT`:**
   - Fill freed space after the last compacted microcode record with `0xFF`.
   - Preserve any trailing AMI `MPDT` (Microcode Patch Directory Table) metadata trailer untouched.
4. **Update FIT slots cleanly:**
   - Update surviving Type `0x01` addresses to the new physical addresses (`0x100000000 - BiosRegionSize + BiosOffset`).
   - Retire vacated Type `0x01` slot(s) to `16 x 0xFF` bytes.
   - Leave Startup ACM (`Type 0x02`) and all later FIT entries byte-identical.
   - Recompute FIT header checksum with `C_V = 1`.
5. **Independent verification:**
   - Parse the output image with `UEFIExtract NE` (or `UEFITool NE`) and confirm zero new FV/FIT warnings, all surviving microcodes parse with valid checksums, and every FIT Type `0x01` pointer lands on the exact expected `HeaderVersion == 1` signature.
