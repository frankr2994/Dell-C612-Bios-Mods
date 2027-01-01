# Precision T5810 A34 · E5-1650 v3 short benchmark

The goal is the highest repeatable score for a fixed, short workload. Keep separate results for single-thread and multi-thread runs. A multiplier entered in Setup, a register that reads back and a completed benchmark are three distinct observations.

## Result to beat

On March 24, 2022 the owner ran UserBenchmark on this T5810 after making NVRAM changes with SCEWIN and tuning in Intel XTU. Page 1 of the saved report shows **4.8 GHz average turbo**, a **92.9% CPU benchmark** and the 100th percentile among 7,962 E5-1650 v3 entries. The aggregate PC percentile was 69. The BIOS date `20201019` matches the later A34 SMBIOS capture. The report identifies Windows 10 and 2% background CPU load. Page 2 lists 4 × 4 GB Hynix DDR4 at 2133 MHz.

| UserBenchmark CPU test label | 1-Core | 2-Core | 4-Core | 8-Core | 64-Core |
|---|---:|---:|---:|---:|---:|
| March 2022 points | 137 | 268 | 527 | 842 | 1,069 |

The owner confirmed **4.8 GHz all-core at a 1.45 V core setting** for that short run. The VM models this as six 48× limits at a nominal 100 MHz BCLK. The exact BCLK, voltage mode, voltage under load and sustained per-core clocks remain unmeasured in the available records. The 123 seconds cover the entire system benchmark.

The [voltage editor](../build/p3v5/README.md#voltage-entry) now accepts the owner's 1,450 mV request. The old project caps on core, ring and offsets have been removed. The VM can pair the voltage with all six ratios for one preview session. This leaves all defaults on Auto and does not change the physical machine. A value fitting a firmware field says nothing about electrical safety. [Intel warns](https://www.intel.com/content/www/us/en/support/articles/000097808/processors/intel-core-processors.html) that increasing voltage and frequency can reduce stability and component life.

Compare scores using the same benchmark version where possible. Preserve XTU control during reproduction and avoid having DXE and XTU compete for ownership of the ratios. Prioritize a repeatable improvement with measured effective clocks before considering a higher ratio.

## Later saved settings

The December 24 stock A34 capture identified a Xeon E5-1650 v3, signature `000306F2`, with 12 logical CPUs. The 5,726-byte IntelSetup backup matched the collector's CRC32. Probe v3 recovered **zero guarded CPU samples**. The following fields describe saved intent only.

| IntelSetup field | Saved value | Interpretation |
|---|---|---|
| OC Lock, `+0x1271` | 1 | A34 requests the lock remain off |
| PEI OC Feature, `+0x14B3` | 0 | Early OC initialization disabled |
| Turbo Mode, `+0xB1` | 1 | Turbo requested |
| Flex override, `+0xA1` | 0 | The non-turbo flex value is inactive |
| Core Max OC, `+0x14D5` | 0 | Auto |
| 1–6 active-core limits, `+0x155A..0x1565` | Six 16-bit zeros | Auto |
| PL1 override, watts, window | 1, 185 W, 56 s | Saved long-duration request |
| PL2 enable, watts | 1, 205 W | Saved short-duration request |
| Turbo power lock, `+0x1256` | 0 | Lock disabled in Setup |
| Current controls CB0, CB1, CB2 | 1, 1, `0x0800` | Effective Xeon limit unknown |

These fields come from December 2026. They cannot reconstruct the 2022 XTU profile. The [A34 audit](../build/phase0-A34-v01/Phase0.md) only documents the special meaning of CB2 for HEDT. Keep Xeon current safeguards intact. Record saved limits, preboot register values and Windows readings after XTU separately.

Use the stock early microcode path, **NoTBU**. The locked-v3 WithTBU image removes early Haswell microcode and its late-load path skips unlocked v3. Keep that experiment separate. The existing p4v5 power, ring and FIVR handling still lacks an independent unlocked core-ratio writer. The [six-core preview](../build/p3v5/README.md) exercises requests and one-session recovery in OVMF. It never programs CPU ratios.

[Intel lists](https://www.intel.com/content/www/us/en/products/sku/82765/intel-xeon-processor-e51650-v3-15m-cache-3-50-ghz/specifications.html) 3.50 GHz base, 3.80 GHz maximum turbo and a 140 W TDP. [Intel's MSR reference](https://cdrdv2-public.intel.com/774500/335592-sdm-vol-4.pdf#page=263) describes the active-core ratio fields. The first six bytes of `0x1AD` correspond to one through six active cores. Preserve the upper two bytes. The reported turbo maximum alone does not establish an all-core frequency or a ceiling for this sample.

## Next physical evidence

Use the existing [read-only T5810Probe v4](../build/c612-p1v4/README.md) on the original A34 installation. The archive `T5810-Probe-v4.zip` in the main workspace contains a single `EFI/BOOT/BOOTX64.EFI` matching the collector manifest. Extract the EFI directory to the root of a dedicated writable FAT32 USB drive. Keep the original capture and use the Dell one-time UEFI boot menu. Keep the new capture folder private. Never boot a simulation binary on the tower or flash an offline region.

From the main BiosMods directory, substitute the actual capture folder for `T5810-001`.

```powershell
py -3.13 -B .worktrees/t5810-setup/build/a34-components/bench.py T5810-001
py -3.13 -B .worktrees/t5810-setup/build/a34-components/bench.py T5810-001 --preview-ratios 39
```

The optional second command only calculates a layout. Review `0xCE[28]`, `0x194[20:17]`, `0x1A0[38]`, `0x1AD`, `0x1AF[63]` and power limits from `0x606/0x610`. The probe reports the existing microcode latch without clearing it. Unexpected readings call for independent confirmation. Hold the physical write path pending review of boot policy, recovery, backups, cold boot and resume. A preboot sample cannot establish the package or VRM behavior under a benchmark load.

## How to score a run

The described build uses a Supermicro 4U cooler with a 92 mm server fan, three 92 mm system fans, a custom VRM heatsink and a 92 mm exhaust. Keep airflow consistent between runs. Verify heat removal with measurements, including an independent VRM measurement if the board lacks a trustworthy sensor. Dell [lists the 825 W supply](https://i.dell.com/sites/doccontent/shared-content/data-sheets/en/Documents/Dell-Precision-Tower-5000-Series-5810-Spec-Sheet.pdf#page=2). Use a matching Dell power distribution board and unmodified harness. Do not externally bridge separate outputs. Wattage alone does not verify current sharing or connector protection.

1. Record three stock runs using the same benchmark version, test mode, threads, duration, starting temperature and fan policy. Record the median and the spread.
2. For the first future hardware trial, after independent ratio control and recovery have been validated, compare the loaded stock ratio with a one-step increase. A 39× single-core request at 100 MHz is the first test above Intel's 38× maximum turbo. For a multi-thread workload, start one step above the measured six-core baseline. Keep BCLK, memory, ring, voltage and power limits unchanged for the comparison.
3. Compare effective clocks, score, peak package power, minimum distance to thermal throttling, VRM temperature, limit reasons and new WHEA errors. Stop on errors, instability, abnormal temperatures, throttling or an unexplained power cutoff. Reject a higher request if the loaded clock or score fails to improve beyond normal variation. Leave thermal and current protections active.
4. Record the best clean result and the median of three repeats. Label it with the exact workload. A short pass cannot establish daily stability.

| Workload and threads | 1C–6C request | Effective MHz | Best / median | Peak W | Thermal margin / VRM | Limit flags / errors |
|---|---|---|---|---|---|---|
| Stock | Auto | | | | | |
| Trial | | | | | | |
