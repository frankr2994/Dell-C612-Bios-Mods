# Haswell-EP (`06_3F`) vs. Broadwell-EP (`06_4F`) MSR & Register Cheat Sheet

Quick-reference comparison for **Intel Xeon E5 v3 (Haswell-EP, CPUID `0x306F2`)** and **Xeon E5 v4 (Broadwell-EP, CPUID `0x406F1`)** on LGA2011-3 (X99 / C612). Cross-referenced against [Intel SDM Vol. 4](../datasheets/intel-sdm-vol4-msrs-335592.pdf) (`335592-085US`), [Xeon E5 v3 Vol. 2](../datasheets/intel-xeon-e5-v3-datasheet-vol2-registers-330784.pdf) (`330784-003`), and [Xeon E5 v4 Vol. 2](../datasheets/intel-xeon-e5-v4-datasheet-vol2-registers-333810.pdf) (`333810-002US`).

---

## 1. Identity, Microcode & Boot Guard

| Register | Name | Scope | Haswell-EP (`06_3F`) | Broadwell-EP (`06_4F`) | Notes |
|---|---|---|---|---|---|
| `CPUID(1).EAX` | Processor Signature | Thread | `0x306F2` (retail), `0x306F0`/`1` (ES) | `0x406F1` (retail), `0x406F0` (ES) | Mask `0x0FFF0FF0` distinguishes `0x306F0` vs. `0x406F0`. |
| `MSR 0x17` | `IA32_PLATFORM_ID` | Package | Bits `[52:50]` = Platform ID (`0..7`) | Same | Match `(1 << PlatformId)` against microcode `ProcessorFlags`. |
| `MSR 0x79` | `IA32_BIOS_UPDT_TRIG` | Core/Thread | Write 16B-aligned microcode payload (`Hdr + 0x30`) | Same | Must run on every enabled logical CPU via MP services. |
| `MSR 0x8B` | `IA32_BIOS_SIGN_ID` | Thread | `[63:32]` = loaded microcode rev (write `0`, `CPUID(1)`, read) | Same | Retail v3 TBU requires rev `0` prior to programming. |
| `MSR 0x13A` | `BOOT_GUARD_SACM_INFO` | Package | Bit `0` = NEM enabled, `[6:4]` = Verified/Measured/FACB | Same | `#GP`-guard reads; nonzero bits indicate active Boot Guard. |

---

## 2. Clock, OC Lock & Turbo Ratio Limits

| Register | Name | Scope | Haswell-EP (`06_3F`) | Broadwell-EP (`06_4F`) | Key Difference / Caveat |
|---|---|---|---|---|---|
| `MSR 0xCE` | `MSR_PLATFORM_INFO` | Package | `[15:8]` Max Non-Turbo Ratio; `[28]` Prog. Turbo Ratio Limit; `[29]` Prog. TDP Limit | Same | `[28] == 1` alone does **not** prove upward turbo unlock on locked v4. |
| `MSR 0x194` | `MSR_FLEX_RATIO` | Package | `[15:8]` Flex Ratio; `[16]` Flex En; `[19:17]` OC Bins; `[20]` **OC Lock** | Same | `OC Bins == 0` = locked SKU; `OC Lock == 1` freezes OC until reset. |
| `MSR 0x1AD` | `MSR_TURBO_RATIO_LIMIT` | Package | 1C..8C ratio bytes (`[7:0]`..`[63:56]`) | Same | LSB = 1 active core, MSB = 8 active cores. |
| `MSR 0x1AE` | `MSR_TURBO_RATIO_LIMIT1` | Package | 9C..16C ratio bytes (`[7:0]`..`[63:56]`) | Same | Covers up to 16 active cores. |
| `MSR 0x1AF` | `MSR_TURBO_RATIO_LIMIT2` | Package | 17C..18C bytes (`[15:0]`), **`[63]` Semaphore** | Additional core ratio bytes (**NOT** selector!) | **Critical:** v3 uses `0x1AF[63]` as semaphore; v4 uses `0x1AC[63]`. |
| `MSR 0x1AC` | `MSR_TURBO_RATIO_LIMIT_CORES` / Selector | Package | Not used as v3 TBU selector | **`[63]` Package Override Selector** (`0`=factory, `1`=override) | Bits `[62:0]` reserved. On locked `0x406F1` (E5-2697A v4), bit `63` self-clears within ~1–50 ms at **both** Rev `0` and `0x0B000041` while clamping upward requests to factory bins. |
| `MSR 0x61E` | `CR_PCIE_PLL_RATIO` (BCLK Strap) | Package | Checked in PEI/ICC clock flows | `#GP(0)` on locked `0x406F1` even pre-`RST_CPL1` & Rev `0` | Empirically proven hardware-fused off on E5-2697A v4 (`UD4PLAB-002`); always `#GP`-guard reads and never write unguarded. |

---

## 3. Power, Uncore, C-States & OC Mailbox (FIVR)

| Register | Name | Scope | Layout / Fields | Notes |
|---|---|---|---|---|
| `MSR 0xE2` | `PKG_CST_CONFIG_CONTROL` | Thread / Pkg | `[2:0]` Pkg C-Limit (`0`=C0/C1, `1`=C2, `3`=C6); `[15]` Lock; `[16]` **AutoCstate** | On RDIMM Broadwell-EP, setting `[2:0]=0` (`C0/C1`, avoids `BDF8` pkg-C6 risk) + `[16]=1` with Core C3/C6 enabled unlocks `>93%` hardware C2/C6 residency and full `36×` light-load turbo. |
| `MSR 0x150` | `MSR_OC_MAILBOX` | Package | `[63]` `RUN_BUSY`; `[47:40]` Domain (`0`=Core, `2`=Ring/CLR, `3`=SA); `[39:32]` Cmd/Status; `[31:0]` Data | Open (`st=00`) in PEI & DXE on `0x406F1` at Rev `0` and `0x0B000041`: `cmd=01` Core=`0x224` (`36×`, `Ratio OC=0`, `Voltage Override=1`), Ring=`0x21C` (`28×`, `Voltage Override=1`), `cmd=02`=`0x21222424`, `cmd=18/1A/1C` `st=0x1F`. |
| `MSR 0x606` | `MSR_RAPL_POWER_UNIT` | Package | `[3:0]` Power unit (`1 / 2^val` W); `[12:8]` Energy unit; `[19:16]` Time unit | Read before scaling `MSR 0x610` PL1/PL2 watts. |
| `MSR 0x610` | `MSR_PKG_POWER_LIMIT` | Package | `[14:0]` PL1; `[15]` PL1 En; `[16]` Clamp1; `[23:17]` Time1; `[46:32]` PL2; `[47]` PL2 En; **`[63]` Lock** | Once bit `63` is set, locked until reset. Grantley PCU also mirrors PL1/PL2 in MMIO/PCI CSR (`B:D:F` `Bus U : 30 : 0` + `0xE8`/`0xEC`). |
| `MSR 0x620` | `MSR_UNCORE_RATIO_LIMIT` | Package | `[6:0]` Max Uncore (Ring) Ratio; `[14:8]` Min Uncore Ratio | Package-scoped; program per socket on 2S boards. Accepts higher writes in `0x620` on `0x406F1`, but PCU clamps live Ring to the fused ceiling (`28×` on E5-2697A v4). |
| `MSR 0x690` | `CORE_PERF_LIMIT_REASONS` | Package | `[10/26]` Multi-core Turbo; `[13/29]` Core P1; `[14/30]` Max N-Core Turbo; `[15/31]` Core Freq Limit | On locked Broadwell-EP under OS `36×` P0 requests, `0x80008000` / `0xA000A000` (bits 13–15 / 29–31) assert routinely during normal stock turbo operation (causes unlabeled yellow/red bars in ThrottleStop). |
| `MSR 0x199` / `0x198` | `IA32_PERF_CTL` / `IA32_PERF_STATUS` | Core / Pkg | `[15:8]` Requested / Current P-state ratio | Useful for live frequency telemetry. |

---

## 4. Platform / Uncore PCIe & Clock Discovery (Grantley / Wellsburg)

| Mechanism | Purpose | Notes |
|---|---|---|
| `CPUBUSNO` (`B0:D5:F0` + `0x108` / `0x10C`) | Discovers live IIO bus (`Bus 0` / Socket 1 IIO) and Uncore bus (`Bus U`, typically `0x7F`/`0xFF`) | Never hardcode `Bus 0xFF` across boards/sockets without checking `CPUBUSNO` or `CpuCsrAccess`. |
| `PCIe ExtCap 0x0015` | Resizable BAR Extended Capability | Pre-`PciBus` DXE hook; requires Above 4G Decode (`MMIOH` window >= 64-bit BAR size). |
| PCH `LPC` (`00:1F.0`) & `MEI` (`00:16.0`) | C612 / X99 (`8086:8D47`/`8D44`, `8086:8D3A`) | `GS_SHDW1` / `H_GS` / `HFS` reflect ME ICC clock/strap state on X99/C612. |
