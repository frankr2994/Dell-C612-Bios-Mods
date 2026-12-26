# UD4P F23c turbo and idle-state investigation

**The E5-2697A v4 sustained about 3.10 GHz on all 16 physical cores.** The next useful control is to establish whether the board can reach a stock higher turbo ratio when fewer cores are busy. The five-worker measurement cannot answer that question yet. Windows reported only one available ACPI idle state per logical processor.

This review covers the stock X99-UD4P-CF F23c image, the [UEFI trials](broadwell-v4-tbu-ud4p-findings.md) and the subsequent Windows boots. The explicit C6/C7 test changed a Setup option. The firmware image was unchanged.

## Workload evidence

The Windows session started at 20:33:54 local time on December 25, 2026, following the 20:33:02 UEFI capture. The board and CPU identities matched. The 32× label comes from that boot sequence and the last requested settings. Windows did not independently read back the turbo table. The selector test verified restoration before Windows ran.

| Pinned physical cores | Worker observations | Mean actual MHz | Mean estimated MHz | Minimum busy | Highest limit flags |
|---|---:|---:|---:|---:|---:|
| 5 | 50 | 3,101.19 | 3,100.00 | 100% | 0 |
| 6 | 60 | 3,101.19 | 3,100.00 | 100% | 0 |
| 16 | 160 | 3,101.06 | 3,099.86 | 100% | 0 |

The [Windows collector](../../build/c612-p1v5/Measure-Ud4p.ps1) used [Windows core topology](https://learn.microsoft.com/en-us/windows/desktop/api/sysinfoapi/nf-sysinfoapi-getlogicalprocessorinformationex) to choose one logical processor per physical core and checked affinity inside each scalar integer worker. Each run had a two-second warm-up and ten one-second counter samples. The table summarizes worker processors only. Two earlier 16-worker runs averaged 3,099.86 and 3,099.87 MHz by the percentage method. Raw data stays in the ignored `runs/windows-20261225-204134` and `runs/windows-20261225-204555` directories.

Windows defines `Actual Frequency` in MHz. The estimate multiplies `% Processor Performance` by the nominal 2,600 MHz divided by 100. The OS reported a nominal 2,601 MHz in event 55, consistent with the small scaling difference. Both counters are OS observations. No sustained 3,200 MHz result appeared. Zero reported limit flags cannot exclude an internal CPU limit or short events between samples.

### Why the five-worker result needs a control

- All 32 Kernel-Processor-Power events (ID 55) from that boot reported one ACPI idle state. Windows idle was enabled under High performance. Two idle samples reported 97.95–99.13% C1 time and zero C2/C3 time. The loaded runs also reported zero C3 time. The five-worker run had background activity averaging 1.91% across the other 27 logical processors.
- The earlier UD4P probe found `Setup[AB]=0` and `Setup[AC]=0` (both Auto), with `IntelSetup[6D]=0` and `[6E]=0` (both reports disabled). The package idle limit was 3. A package limit alone does not enumerate the OS idle states.
- Intel's [general turbo explanation](https://www.intel.de/content/dam/doc/white-paper/intel-microarchitecture-white-paper.pdf#page=4) describes cores in C1 counting as active for turbo. The exact internal active count was not measured. These observations make five busy workers an unreliable proxy for the five-active-core bin. Deeper idle states may help light loads. They would not by themselves raise the limit for 16 busy cores.

## Static trace

UEFIExtract NE A76 decoded a local copy of `X99UD4P.23c` with SHA-256 `27abdc6ac0e50d6d6ca0e937c0a7ab1efe8d2c53c46532b68f0cb1a5fb955517`. Addresses below are RVAs in each PE body. The image contains separate implementations with similar names. The references below describe possible control flow. A particular boot need not execute each path.

### Ratio writers

| Module | Entry or dispatch | Broadwell selector write |
|---|---|---|
| GenericComponentPeiEntry, 6463B373-4B69-43A5-9F49-F19F79071B40 | Active-count handler at `19BA2` via `1BBD9 → 1ABEB → 1AC14` | `1A008` |
| Same PEIM | Separate CPU ratio command at `1BC2E → 1BC73 → 1ADBE` | `1AEA7` |
| GenericComponentDxeEntry, 8835D63E-7F59-485A-99B8-18D6C70E8FF5 | Table path `23F79` and CPU ratio path `2503A` | Calls at `23FD6` and `25082` to helper `29F70` |
| GenericComponentSmmEntry, 9CAA3071-3459-4C5B-BBF0-EE68FE4DD46D | Table path `21FB1` and CPU ratio path `23026` | Calls at `2200E` and `2306E` to helper `2A160` |

1. PEI registers two different callbacks at `16EDB` and `16EEF`. The first handles Setup identifiers including the active-count rows. The second checks command type zero and identifier `34` before calling a routine that handles the global CPU ratio. That second path writes `1AD`, selects the table, and proceeds to a performance request. It cannot explain a direct rewrite of the sixteenth row in `1AE`.
2. The capability routine at `18794` reads `CE`, `1AD`, `1AE`, `1AF` and `194`. The source field is stored at `18A4A`, starting at context `5D4C` with stride `18`. The explicit-row path at `19EF0` takes the working value at `AB94 + 18 × i`. After inserting the requested byte it compares the request with the source at `19F26`. When above source and byte `6368` is nonzero it sets flag 3 in `64C4`. This branch contains no instruction to reduce the requested byte. The helper at `197DF` tracks a maximum. The 32× register readback corroborates this distinction.
3. At `19FAC`, the code checks `CE[28]` and writes `1AE`, `1AF`, then `1AD`. CPUID test `1853C` recognizes `406F1` via mask `0FFF0FF0`. It sets bit 63 of `1AC`. Later code writes `1A0` and `199` and can enter additional mailbox handling when byte `6386` is nonzero. A selector-only test does not replay that whole sequence.
4. DXE and SMM both derive `1AC` from `1AF - 3` in the table path. Each of the four x64 sequences above uses a bit-set operation on the upper half. None of the six identified selector paths explains a clear. This is a targeted review and cannot exclude indirect writes, other processors or unexamined paths. In particular, `UncoreInitPeim+6630E` pushes `1AC` as a buffer length for the fill routine at `2E5E3`.

### OC mailbox after the selector

**December 26, 2026.** The stock active-count handler has two conditional mailbox exchanges after it selects the Broadwell table. The first uses the one-core ratio. The second considers the largest working entry and a separate indexed override. Neither directly sends the 16-core row as the all-core limit. This is a static trace. No mailbox transaction was issued during this review.

The RVAs below refer to `GenericComponentPeiEntry`. Its extracted PE32 body has SHA-256 `5333262c8a3e2b2a9fddd7d1433da367fc0cf764e47a4f7601517216fae855ac`. A fresh disassembly of the relevant PEI, DXE and SMM ranges matched the saved listings. The [coreboot OC mailbox definitions](https://android.googlesource.com/platform/external/coreboot/%2B/432c778bfa54f4f20a813b886e80951a94fdbe69/src/drivers/intel/oc_mailbox/oc_mailbox.c) independently identify commands `10/11` as voltage/frequency read and write with an eight-bit ratio field. For `1C/1D` the interpretation below comes from F23c data flow. CPU support for these commands on this Xeon remains unverified.

| PEI RVAs (hex) | Operation on the explicit-table path |
|---|---|
| `19C51–19C5B`, `19EF0–19F22`, `19FDE–1A008` | The local copy of MSR `1AD` starts at `[ebp-28h]`. Explicit row 1 replaces its low byte. F23c writes the table and sets `1AC[63]`. |
| `1A02D–1A07F`, `1A125–1A167` | F23c saves that low byte, updates `1A0` twice and puts the saved byte into `199[15:8]`. All five explicit captures have 36 in row 1. |
| `1A169–1A1B4` | On matching CPUID and nonzero `6386`, call `18313` with command `10` and zero parameters. On success preserve bits 31–8 of the result, insert row 1 into bits 7–0 and call `183E2` with command `11`. |
| `1A1B4–1A1C7`, `19A16–19AA3` | The Broadwell path calls `19A16` with row 1 if `6386` is set, otherwise zero. It sets `64C9=1` before requesting `1C`. An odd initial APIC ID or status `80000002` exits before `1D`. |
| `19AA3–19AE5` | Save response bits 15–8 at `5F8C + 18h × i`. The index advances and wraps using CPUID topology. Scan 24 working rows at `AB94` with stride `18h`. For the captured byte-sized values the scan computes a maximum of 36. |
| `19AE7–19B96` | Select a candidate from the argument, indexed data or factory first row, depending on the response and Setup `A6`. When `6386` is set, raise it to at least the working maximum. A nonzero indexed value at `ADD4 + 18h × i` then takes precedence. If `6384` bit 1 is clear, apply the global working ratio at `AB34` as a lower bound. Pass the resulting byte as the entire data word to `1D` if the path reaches the write. |

**What the captures predict.** Only V4P-008 and V4P-009 recorded `6386=01`. For V4P-005 through V4P-007 the following comparison assumes the same branch. The Setup per-core entries were all `FFFF`, but the working indexed slots were never captured. Assuming a zero slot, the captured global working ratio of 26 and Setup `A6=0`, the modeled `1D` byte was 36 for all 256 possible response bytes and both values of `6384` bit 1 in each capture. A synthetic nonzero slot of 30 or 32 changed that result to 30 or 32 respectively. Those two cases only test the model.

| V4P capture | Working row 16 | Predicted `11` low byte / conditional `1D` data with zero slot | Observed `199` request, BSP / 31 other threads | Observed `198` ratio on all 32 threads |
|---|---:|---|---|---:|
| 005 | 31 | 36 / 36 | 26 / 36 | 31 |
| 006 | 30 | 36 / 36 | 26 / 36 | 30 |
| 007, 008, 009 | 32 | 36 / 36 | 26 / 36 | 31 |

The thread reads were sequential snapshots. All 201 recorded BSP `199` fields in V4T-000 through V4T-006 were `1A00` (26×). The [standalone test](../../build/c612-p1v5/TurboTestPkg/Guard.nasm) writes only the selector. It leaves the BSP request alone. The other threads already showed `2400` (36×) at probe time, which weakens a simple explanation based on low requests across the package. These captures do not measure a sustained workload on all threads or establish who last changed the BSP request.

**Why the snapshots cannot prove command success.** The helpers at `18313` and `183E2` both write MSR `150`, poll bit 63 and check the completion byte. A mailbox query itself requires a write. The passive value `000002000000021C` was identical across all 160 thread reads in V4P-005 through V4P-009. It provides no command history. In particular, `1930F–19317` saves the parameter-zero command 1 result at `64B4`, then `193B1–193CE` reuses that slot for command 1 with parameter 2. The final `64B4=021C` cannot establish the original core response.

**Do not replay this sequence blindly.** At `1A192` the caller ignores the status of `10`. On failure the read helper can leave the old low dword of `1AE` in the reused buffer. Merging row 1 would then yield `1F1F1F24` for 005/006 or `20202024` for 007–009. Those upper bits share the voltage/frequency payload. This is a possible error path, with no evidence it ran. The `1C` caller also checks one specific error and can continue after a timeout. Neither helper's write result establishes acceptance in these logs.

**Other paths.** DXE repeats the pairs at `24179/241B9` and `238BF/239EB`. SMM repeats them at `221B1/221F1` and `218F7/21A23`. The separate PEI global-ratio callback calls `185F5` at `1AEED`. That helper writes a request one bin below its target at `18648`, then the target at `18679`. It does not issue either pair. No reviewed path identifies the selector-clearing agent.

**Next passive observations.** The copies at `16BDC–16BEC` and `16C7D–16C91` map the following context fields into the retained HOB. The corresponding DXE offsets come from the parallel code. Compare both copies before considering any active experiment.

| Field | PEI | HOB | DXE |
|---|---|---|---|
| Global ratio policy flags | `6384` | `06C8` | `7F1C` |
| Mailbox branch input | `6386` | `06CA` | `7F1E` |
| Marker set before the `1C` call | `64C9` | `080D` | `8061` |
| Indexed response byte stored as dword | `5F8C` | `02D0` | `7B24` |
| Indexed working override dword | `ADD4` | `1074` | `C96C` |

The indexed fields use stride `18h`. Keep the index distinct from the APIC ID and the active-core count. A set marker would support entry into the helper. It cannot prove that either command completed or that the retained copy reflects the final state.

### V4P-010

On December 26, 2026 at 07:31:24 local time, V4TurboProbe 1.2 captured all five mapped fields from both the retained HOB and live DXE provider on stock F23c with the 32× profile (`c6_AC=2` unchanged from `V4P-009`).

| Field | HOB (`V4P-010` L2151–L2175) | DXE provider (`V4P-010` L2178–L2202) | Comparison (`L2203`) |
|---|---|---|---|
| Policy flags (`6384` / `06C8` / `7F1C`) | `1A` (bit 1 set) | `1A` | `flags_diff=0` |
| Mailbox branch input (`6386` / `06CA` / `7F1E`) | `01` | `01` | `branch_diff=0` |
| Pre-`1C` marker (`64C9` / `080D` / `8061`) | `01` | `01` | `marker_diff=0` |
| Working overrides (`ADD4` / `1074` / `C96C`, slots `0–23`) | All `00000000` (`nonzero_working=0`) | All `00000000` (`nonzero_working=0`) | `working_diffs=0` |
| Response slots (`5F8C` / `02D0` / `7B24`, slots `0–15` / `16–23`) | `00000024` (36×) / `00000000` | `00000024` (36×) / `00000000` | `response_diffs=0` |

**Interpretation.**
- **No hidden 31× indexed override:** Zero nonzero working overrides across all 24 slots, together with `branch=01`, `flags=1A` (bit 1 set, bypassing the `AB34=26` lower bound at `19B66`) and `Setup[A6]=0`, confirm the modeled `1D` operand is `36` rather than `31`.
- **Why `response_raw=00000024` does not prove `1C` succeeded:** In `GenericComponentPeiEntry` (`189C3–189D7`), capability discovery loops over the 16 physical cores (`i = 0–15`) with `edi = ebx + 0x5F7C` and writes `[ebx + 0x5CE0]` (the 1-core factory max turbo ratio `0x24`, 36×) to `[edi + 0x10]`, i.e., `5F8C + 18h × i`, leaving slots `16–23` zero. Because `19A6E` sets `marker=1` before calling `18313` (`1C`), an early exit on mailbox error `0x80000002` at `19AA1` leaves the exact same `00000024` / `00000000` array in `5F8C` as a successful `1C` response returning `0x24`.
- **Unchanged baseline:** `MSR 0x1AD`/`0x1AE` retained the 32× request (`11` source differences), `MSR 0x1AC=0`, `MSR 0x199` was 26× on BSP and 36× on the 31 other threads, `MSR 0x198` was 31× on all 32 threads, all three BSP windows measured 31× (`busy_ratio_x1000=31000`), and `record_A_19D=08` with `C3_report=0`/`C6_report=0`. Establishing actual `0x150` completion codes requires an active read-opcode mailbox query (`0x01`/`0x10`/`0x1C`).

### Microcode and `BIOS_RESET_CPL` ordering

The FIT lists the `406F1` update at physical address `FFD321E0`, revision `0B00002E`, size `7000`. The PEIM clears the revision latch at `18CE0`, executes CPUID and copies the reported revision to context `63E4` at `18D20`. The distinct CpuMpDxe module has conditional update-trigger writes at `5622` and `56C4`. Its `5E58` turbo-table reference reads the low byte. The UEFI logs report `0B00002E` through a passive latch, while the Windows registry reported `0B000038`. Those observations do not isolate revision as the cause of a frequency limit.

**`BIOS_RESET_CPL` (`0x0A014094`, PCU `1E.1 + 0x94`) ordering trace (December 26, 2026).** Scanning all extracted F23c PE32 images shows only two modules write `0x0A014094`: `UncoreInitPeim` (`D71C8BA4-...`, bits 1 and 2) and DXE `PpmInitialize` (`3FFCAE95-...`, bits 3 and 4). Tracing FV `0xC00000` DEPEX order establishes that F23c invokes the `19BA2` ratio writer **before any `BIOS_RESET_CPL` bit is set**:

1. **PEI Pass 1:** `PcdPeim` (`00C61D88`) installs `01F34D25-...`. `UncoreInitPeim` (`00C65AC8`) is skipped on Pass 1 because its 7-GUID DEPEX still awaits `PlatformEarlyInit` (`00C3C908`). `PchResetPeim` (`00D0D7C8`, DEPEX = `PcdPeim` only) runs on Pass 1 and installs `433E0F9F-05AE-410A-A0C3-BF298ECB25AC` (`gPchResetPpiGuid`) at RVA `0x2A8`.
2. **PEI Pass 2:** `GenericComponentPeiEntry` (`00C0E920`) installs its OC component PPI `8D5339E3-05C5-4B2A-B930-184853DE6057` (`comp6 = ctx + 0x138` at `0x92EE`, placing `0x1BBA3 → 0x1ABEB → 0x1AC14 → 0x19BA2` at `comp6 + 0x30` = `ctx + 0x168`). `PlatformInfo` (`00C3C020`) and `PlatformEarlyInit` (`00C3C908`) satisfy the remaining `UncoreInitPeim` DEPEX PPIs (`1E2ACC41-...`, `B6EC423C-...`, `9A7EF41E-...`).
3. **`UncoreInitPeim` (`00C65AC8`, entry `0x1A850 → 0x2DCB0 → 0x2DD10`):**
   - At `0x2DD1B`, `call 0x1B752` registers `Notify0` (`0xFFC7707C`) on `433E0F9F` (`gPchResetPpiGuid`). Because `PchResetPeim` already installed that PPI on Pass 1, `PeiServices->NotifyPpi` at `0x1B764` fires `0x1B735` synchronously: `0x1B735 → 0x1B197 → 0x1AFD9 → 0x1B0EB` (`comp6 + 0x30`, `id = 0x34`) → `GenericComponentPeiEntry 0x19BA2`. At that point, **`RST_CPL1`, `RST_CPL2`, `RST_CPL3`, and `RST_CPL4` are all still clear.**
   - Only afterward does `0x2DD2B` (`call 0x2DCD0 → 0x2E371`) run uncore and memory initialization: `0x2E438 → 0x38431 → 0x38340` sets **`RST_CPL1` (bit 1, `0x3835B`)** and polls bit 9 (`PCODE_INIT_DONE1`, `0x38390`), and `0x2E47F → 0x38FB4 → 0x6C79C` (MRC) `→ 0x3C18C → 0x3C91B` sets **`RST_CPL2` (bit 2, `0x3C92A`)** before installing `gEfiPeiMemoryDiscoveredPpiGuid`.
4. **Post-memory PEI and DXE:** `CpuMpPei` (`00C31838`) installs `EE16160A-...` (`gEfiPeiMpServicesPpiGuid`), triggering `UncoreInitPeim` `Notify2` (`0xFFC770B4 → 0x1B8E7 → 0x1B857 → 0x1B8DE`, `comp6 + 0x30`, `id = 0x34`) to run `19BA2` a second time after `RST_CPL2` and before DXE. DXE `PpmInitialize` does not write `0x1AD`–`0x1AF` or `0x1AC`; at `0x1F2B` it sets **`RST_CPL3` (bit 3, `0x1F42`)** and **`RST_CPL4` (bit 4, `0x1F7C`)**.

This static trace rules out late `BIOS_RESET_CPL` ordering as the reason stock F23c's 32× request stays at 31×: F23c already runs `19BA2` pre-`RST_CPL1` on every boot. Removing microcode (Step 4) remains the key live test isolating microcode from PCU ROM / fused limits.

## Why the BIOS Auto setting can hide idle states

In `PlatformCpuPolicy` (76A7B4FC-C8D5-462D-A4D2-6E88338A772A) the call at `FD6` passes the Gigabyte Setup buffer to `748`. The code reads the 0x17CD-byte IntelSetup variable and has two distinct ways to change the working copy of Setup.

| Condition | Behavior in F23c |
|---|---|
| Setup `FB` (XMP) is nonzero, `7A5–7C7` | Convert only Auto values of `AB` (C3) and `AC` (C6/C7) to Disabled. Explicit Enabled survives this branch. |
| Subcomponent 6, record A, byte `19D` is nonzero, `843–8A2` | On this path both local choices become Disabled, including explicit Enabled. The code consumes the buffer after the callback without checking the callback's return value. |
| Conversion at `93F–9A1` | A working value of 1 gives a zero report byte. Auto or Enabled here gives 1. Results feed IntelSetup `6D/6E` and the in-memory policy. A variable write is present at `A5B`. |

The second path uses the F23c provider GUID `F2BB8606-47E2-4B26-86F7-3EEED25A7F47`. Its lookup at `EB04` returns context + `260` for component 6. The method at +`20` resolves to `264F4` via the slot at context + `280`. The dispatcher at `21538` copies record A from +`F0AC`, length `1A0`. The caller tests stack offset `1FD` relative to the output at `60`, yielding `19D`. The equivalent bytes are:

| Location | Calculation | Offset |
|---|---|---|
| PEI context, copy at `16D92` | `D514 + 19D` | `D6B1` |
| Retained clock HOB | `222C + 19D` | `23C9` |
| DXE context, copies at `201D6` and `20436` | `F0AC + 19D` | `F249` |

The first three profile captures omitted the live XMP selector and this record byte. The [read-only UD4P probe](../../build/c612-p1v2/bin/ud4p/EFI/BOOT/BOOTX64.EFI) now observes both copies after initialization. Either copy could have changed since the policy ran.

## V4P-008 and the registered DIMM count

On December 26, 2026, the 06:52:15 local capture identified **eight modules matching F23c's registered-memory check**. This is the best explanation for disabled idle-state reporting on this boot. The record is a count. Its value of 8 does not mean the firmware requires all eight sockets to be populated.

| Evidence | Observed value |
|---|---|
| V4P-008 lines 19 and 46 | XMP off, C3 and C6/C7 both Auto, package limit 3, both IntelSetup reports off |
| Lines 2124 and 2152 | HOB `23C9` and provider `F249` independently read `08` from the two copies of record A |
| Line 2125 | Raw fields `6368=00`, `6386=01`, `63E4=0B00002E`, `64C4=00000000` |
| Lines 2131–2141 and 2150 | All eleven rows for 6–16 cores had source 31, working 32 and register 32 |
| Lines 2164, 2176 and 2188 | All three busy-ratio measurements returned 31× at a 100 MHz reference |
| Windows boot at 06:52:21 | All 32 processor events reported one ACPI idle state. A subsequent aggregate sample showed 95.69% C1 and zero C2/C3 time. |

The Windows inventory identified eight SK hynix `HMA41GR7AFR8N-TF` modules, 8 GiB each at DDR4-2133. The [SK hynix module data sheet, page 3](https://gzhls.at/blob/ldb/4/3/7/f/60f0bf5e41d678988473cd82e746d9a27454.pdf#page=3) identifies this part as a dual-rank RDIMM. The inventory and the decoded count agree. No live SPD read was needed.

### Source of the byte

In F23c `UncoreInitPeim` (D71C8BA4-4AF2-4D0D-B1BA-F2409F0C20D3), the PE32 body SHA-256 is `0b192337ac22b57580feb612a2bf3a8d33ac6f8b2d53fd0f71ea5ea274d9adcd`. All locations below are RVAs within that body.

1. The loop at `1EA18–1EB91` visits up to four channels with two slots each. The per-slot structure at context `471AC` has a presence byte followed by SPD data at +1. The code fills bytes using `1EA85–1EA98`, advances by `203` per slot and increments the general populated-slot count at `1EAEC` (context `471AA`).
2. At `1EB53–1EB64`, the code reads slot +4, masks the low nibble and increments the **separate** byte at context `471AB` only for codes `01`, `0B` or `04`. This is [DDR4 SPD byte 3, the module type](https://avadocuments2026.com/preview/jedec-spd4-1-2-l-1-2013.pdf#page=8). Code 1 denotes RDIMM, 4 LRDIMM and 2 ordinary UDIMM. The branch also accepts 0B regardless of its label.
3. The record builder at `266E0` separately counts populated slots near record +`19C`. At `267D1–267D8` it copies context `471AB` to record +`19D`. The paths at `2373B–2375D` and `26941–26963` fetch record A, call that builder, and publish the result through component 6.
4. The `PlatformCpuPolicy` check at `891` tests the whole byte against zero. If it runs with the captured value, it overwrites both working C-state choices before converting them to the IntelSetup reporting flags. The XMP condition is false on this capture. This explains why an explicit Enabled choice may also be overridden. The probe does not observe the callback at the instant it runs.

The ratio fields have a different significance. A zero `6368` is consistent with the above-source flag remaining clear at `19F26–19F38`. The captured `6386=1` makes the subsequent mailbox path worth tracing, but does not establish which commands completed. Neither field proves that the DIMM check causes the 16-core ceiling.

## V4P-009

The December 26 control matched the [prediction](broadwell-v4-tbu-research-journal.md#v4p-009). The only change in the captured Setup bytes was `AC`. Both runs used V4TurboProbe 1.1 on stock F23c with XMP off, C3 on Auto and package limit 3.

| Observation | V4P-008 | V4P-009 |
|---|---|---|
| UEFI start / Windows boot, local | 06:52:15 / 06:52:21 | 07:08:06 / 07:08:13 |
| Saved C6/C7 setting, lines 19 and 28 | Auto (0) | Enabled (2) |
| IntelSetup C3 / C6 reporting, line 46 | 0 / 0 | 0 / 0 |
| Record A +`19D` in HOB / provider, lines 2124 and 2152 | `08` / `08` | `08` / `08` |
| Preboot core and package C3/C6 counters, MSRs `3FC/3FD` and `3F8/3F9` | All zero | All zero |
| Stored rows 6–16 / three BSP measurements | 32× / 31× each | 32× / 31× each |
| Windows event 55 | 32 processors, one state each | 32 processors, one state each |

At 07:09:57–07:10:01 the Windows aggregate C1 readings were 90.98%, 90.65%, 85.72%, 84.08% and 88.61%. C2 and C3 stayed at 0.00% in all five samples. These Windows counters do not directly measure hardware C6 residency. The zero MSR snapshots predate Windows.

The saved choice rules out a failed save. The unchanged reporting flags and Windows enumeration support the F23c override. Both captures had the same module count, so the pair alone cannot establish that the memory check caused the override.

Reducing the number of registered modules while leaving even one matching module still satisfies the nonzero test. There is no reason to remove modules for this control. A stock 32× result with only five cores active would validate light-load turbo. A sustained 32× result with all 16 physical cores busy would be evidence for an unlock.
