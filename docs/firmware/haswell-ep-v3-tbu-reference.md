# Haswell-EP v3 (`0x306F2`) Turbo Boost Unlock (TBU) — Board-Agnostic Reference

Board-independent technical reference for **Intel Xeon E5-2600 v3 (Haswell-EP, CPUID `0x306F2`)** all-core Turbo Boost Unlock (TBU) across LGA2011-3 platforms (Intel X99 and C612).

> **Evidence boundary:** Intel does not document a revision-zero OC mailbox or turbo ratio unlock. Every register definition below is cross-referenced against [Intel SDM Vol. 4](../datasheets/intel-sdm-vol4-msrs-335592.pdf) (`335592-085US`) and [Xeon E5 v3 Datasheet Vol. 2: Registers](../datasheets/intel-xeon-e5-v3-datasheet-vol2-registers-330784.pdf) (`330784-003`). Revision-zero behavior is experimental and must be verified per CPU/board with guarded MSR access and readback.

---

## 1. Applicable Silicon & Scope

| CPUID | Architecture / Stepping | TBU Applicability | Notes |
|---|---|---|---|
| `0x306F2` | Haswell-EP retail (C1 / M1 / R2), **locked** (`MSR 0x194[19:17] == 0`) | **Primary target** | Early `0x306F2` microcode must be omitted so cores reach DXE at revision `0`. |
| `0x306F2` | Haswell-EP retail, **unlocked** (`MSR 0x194[19:17] != 0`, e.g., E5-16xx v3 / i7-59xx) | **Exclude from TBU** | Shares CPUID `0x306F2`; removing early microcode removes early errata fixes unnecessarily. Use native OC ratio controls with stock microcode. |
| `0x306F0` / `0x306F1` | Haswell-EP ES / pre-production | **Out of scope** | Retain early microcode records untouched. |
| `0x406F1` | Broadwell-EP retail (Xeon E5 v4) | **Not supported by v3 TBU** | Different turbo selector (`MSR 0x1AC[63]` vs. `0x1AF[63]`) and no verified locked-v4 all-core unlock. See [xeon-v4-turbo-and-cpu-strap-evidence.md](xeon-v4-turbo-and-cpu-strap-evidence.md). |

---

## 2. Why Microcode Revision `0` Is Required (Firmware Image Prerequisites)

On stock X99 and C612 BIOS images, `0x306F2` microcode can be loaded at up to three points before BDS:

1. **Hardware FIT (Firmware Interface Table) at Reset Vector:**
   - The reset vector FIT pointer at physical `0xFFFFFFC0` points to the FIT header (Type `0x00`, `_FIT_   `).
   - Type `0x01` entries point to aligned microcode update headers in flash. On reset, the processor loads the matching `0x306F2` update automatically before PEI executes.
2. **Pre-PEI / PEI Microcode Scanner:**
   - Many AMI Aptio V images scan the microcode Firmware Volume (FV) by FFS GUID and issue `WRMSR 0x79` with `Header + 0x30`.
3. **DXE `CpuMpDxe` / SMM `MicrocodeUpdate`:**
   - `CpuMpDxe` scans the same microcode FV and loads updates per logical CPU via `WRMSR 0x79`.

### Board-Agnostic Firmware Image Rules
To leave `0x306F2` at microcode revision `0` until a controlled DXE driver runs:

1. **Locate and remove only the `0x306F2` record** from the early microcode FV. Preserve all other microcodes (especially Broadwell-EP `0x406F1`, `0x406F0`, and `0x306F0`/`0x306F1`).
2. **Compact remaining microcode records contiguously** in order, erase trailing freed space to `0xFF`, and preserve any trailing `MPDT` metadata table (early scanners stop on a non-v1 header).
3. **Update the FIT table** (Intel FIT Specification r1.2.1):
   - Update surviving Type `0x01` 64-bit physical addresses to match the compacted offsets.
   - Retire the vacated Type `0x01` slot to `0xFF` bytes (do **not** disturb Startup ACM or later slots).
   - If `C_V` (header byte 14, bit 7) is enabled, recompute header byte 15 so the byte-sum across all `Size * 16` FIT bytes equals `0 (mod 256)`.
4. **Optional safe fallback:** Relocate the stock `0x306F2` microcode blob into a separate DXE FV FFS (raw section) so the DXE driver can late-load stock microcode via `MSR 0x79` on all logical CPUs when TBU is disabled, in Safe Mode, or if preconditions fail.

---

## 3. Architectural Register Protocol

All MSR accesses should be wrapped in a `#GP`-safe handler (`RDMSR`/`WRMSR` with known faulting RIP recovery) and verified with readback.

### 3.1 Identification & Precondition Registers

| MSR | Name | Bits / Usage | Expected Precondition |
|---|---|---|---|
| `CPUID(1)` | `EAX` Processor Signature | `[31:0]` | Must equal `0x000306F2`. |
| `0x00000017` | `IA32_PLATFORM_ID` | `[52:50]` Platform ID (`0..7`) | Mask bit `(1U << PlatformId)` must match the update header's `ProcessorFlags` before any `MSR 0x79` load. |
| `0x0000008B` | `IA32_BIOS_SIGN_ID` | `[63:32]` Microcode Revision | Write `0` to `0x8B`, execute `CPUID(1)`, then read `0x8B >> 32`. Must equal **`0`** on every enabled logical CPU before TBU programming. |
| `0x00000194` | `MSR_FLEX_RATIO` | `[20]` `OC_LOCK`, `[19:17]` `OC_BINS` | `OC_LOCK` must be `0` and `OC_BINS` must be `0` (locked SKU). |
| `0x000000CE` | `MSR_PLATFORM_INFO` | `[15:8]` Max Non-Turbo Ratio, `[28]` Prog. Turbo Ratio Limit | Informational; on locked v3 parts `[28]` is typically `0`, which is why rev-0 experimental unlock is required. |

### 3.2 OC Mailbox (`MSR 0x150`)

Haswell-EP exposes an uncore OC Mailbox at `MSR 0x150`:

```text
Bits [63]     RUN_BUSY (write 1 to issue; poll until 0, bounded to <= 1000 reads)
Bits [47:40]  Domain ID: 0x00 = Core (IA), 0x02 = Cache/Ring (CLR), 0x03 = System Agent (SA)
Bits [39:32]  Command (on write) / Completion Status (on read; 0x00 = success)
Bits [31:0]   Data payload
```

Key commands used by TBU and FIVR tuning:

| Cmd | Domain | Purpose | Payload / Encoding |
|---|---|---|---|
| `0x01` | `0x00` | Read OC Capabilities | Returns max ratio in `[7:0]` (used to bound target turbo ratio). Issuing `0x01` on rev-0 also primes the mailbox interface prior to ratio programming. |
| `0x10` | `0x00`/`0x02`/`0x03` | Read Voltage/Frequency Target | Returns current target/offset word. |
| `0x11` | `0x00`/`0x02`/`0x03` | Write Voltage/Frequency Offset | `[31:21]` = signed 11-bit offset in `1/1024 V` (`offset = round(mV * 1.024)`, two's complement); `[20]` = override mode (`0` = adaptive offset); `[19:8]` = target voltage (`0` for offset-only); `[7:0]` = ratio (`0` for offset-only). |

> **FIVR Voltage Safety Clamps:** Never allow positive overvoltage on locked parts, and enforce conservative negative offset clamps (e.g., `-100 mV` Core/Cache, `-50 mV` SA max in reference code) until per-CPU silicon stability is tested.

### 3.3 Turbo Ratio Limit Table (`MSR 0x1AD`, `0x1AE`, `0x1AF`)

On Haswell-EP (`06_3F`, up to 18 cores per package; SDM Vol. 4 Table 2-32):

| MSR | Name | Active-Core Ratio Bytes (LSB -> MSB) | Control Bit |
|---|---|---|---|
| `0x000001AD` | `MSR_TURBO_RATIO_LIMIT` | 1C, 2C, 3C, 4C, 5C, 6C, 7C, 8C (`[7:0]`..`[63:56]`) | — |
| `0x000001AE` | `MSR_TURBO_RATIO_LIMIT1` | 9C, 10C, 11C, 12C, 13C, 14C, 15C, 16C (`[7:0]`..`[63:56]`) | — |
| `0x000001AF` | `MSR_TURBO_RATIO_LIMIT2` | 17C (`[7:0]`), 18C (`[15:8]`) | **`[63]` Semaphore** (`1` = activate custom table; once set, table is locked until reset) |

**Programming Sequence (per physical package):**
1. Verify `MSR 0x8B` revision == `0` across all logical CPUs, `MSR 0x194` bits `[20:17] == 0`, and `MSR 0x1AF[63] == 0`.
2. Issue OC Mailbox command `0x01` (Domain `0x00`), verify completion `== 0`, and capture `MaxCapRatio = Data[7:0]`.
3. Read existing `Old[0..2]` from `0x1AD`, `0x1AE`, `0x1AF`.
4. Compute target ratio: default to the factory 1-core turbo ratio `R = (UINT8)Old[0]` (optionally reduced by user cap), bounded by `10 <= R <= 45` and `R <= MaxCapRatio`.
5. Build `Target[0] = Target[1] = 0x0101010101010101ULL * R`, and `Target[2] = (Old[2] & ~0xFFFFULL) | (R | (R << 8)) | BIT63`.
6. Write `0x1AD`, `0x1AE`, `0x1AF` and read each back immediately. If any write faults or readback mismatches, attempt rollback to `Old[0..2]` and fail closed.

### 3.4 Multi-Package (Dual-Socket) Handling
- `MSR 0x1AD..0x1AF` and `MSR 0x150` are **package-scoped**. On dual-socket systems (e.g., Dell Precision T7810, dual-socket C612 boards), a single BSP write only programs Socket 0.
- Enumerate all enabled logical CPUs via `EFI_MP_SERVICES_PROTOCOL`:
  - Check `MSR 0x8B` on **every** logical CPU.
  - Program `MSR 0x150` and `MSR 0x1AD..0x1AF` **once per distinct `Location.Package`** (serialized via `StartupThisAP` so `#GP` guards are never accessed concurrently).

---

## 4. Late Microcode Loading (`MSR 0x79`)

After TBU ratios (and optional FIVR undervolts) are programmed, a board or OS can optionally late-load a newer `0x306F2` microcode (commonly rev `0x39` for lower power/stability or stock `0x43` for security/errata coverage, depending on platform testing):

1. Validate the 48-byte Intel microcode header (`HeaderVer == 1`, `LoaderRev == 1`, `ProcessorSig == 0x306F2`, `ProcessorFlags & (1 << PlatformId)`, `DataSize + 0x30 == TotalSize`, 32-bit additive sum `== 0`).
2. Copy the image to a 16-byte-aligned buffer (`AllocatePages` guarantees 4 KiB alignment, so `Payload = Base + 0x30` is 16-byte aligned).
3. On **each enabled logical CPU** (BSP + every AP via `StartupThisAP`), if current `MSR 0x8B >> 32 < TargetRev`, write `WRMSR(0x79, (UINT64)(UINTN)Payload)` and verify `MSR 0x8B >> 32 == TargetRev`.

---

## 5. Stability, C-States, OS Updates, and S3 Resume

- **C3 / C6 Stability:** Running `0x306F2` at microcode rev `0` (or with aggressive FIVR undervolts) can hang during deep C-state transitions (C3/C6) on some CPUs/boards. Disabling C3/C6 reporting in BIOS Setup is a conservative precondition until verified on target hardware.
- **Power Limits (`MSR 0x610`):** Sustained all-core turbo is still bounded by Package Power Limits (`PL1`/`PL2` in `MSR 0x610` and the Grantley PCU MMIO mirror) and thermal/current limits.
- **OS Microcode Drivers:** Windows (`mcupdate_GenuineIntel.dll`) and Linux (`intel-ucode` / `microcode.ko`) may load a newer microcode during OS boot. Verify whether the OS microcode load preserves or resets the programmed turbo state on your target board/CPU.
- **S3 Sleep / Resume:** S3 resume resets the processor and restores microcode via FIT (absent if removed). S3 boot scripts on many Aptio V boards execute in **32-bit IA32 protected mode on the BSP only** and cannot call DXE `EFI_MP_SERVICES_PROTOCOL`. Dual-socket S3 TBU replay requires verifying AP wake restoration before enabling S3 with TBU.

---

## 6. Reference Implementation

See [`reference/tbu-v3/`](../../reference/tbu-v3/README.md) for a standalone, board-agnostic, compile-time write-locked (`TBU_V3_ALLOW_HW_WRITE == 0`) EDK2 reference implementation of inspection, per-package TBU ratio/undervolt programming, and BSP+AP late microcode loading.
