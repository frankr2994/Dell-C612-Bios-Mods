# Precision T5810 A34 EC fan-control audit

**2026-12-20 · Read-only static analysis · Tier 3 — Coarse Offset/Policy Controls Only**

A34 offers Low and Auto. In Auto it sends a **shared minimum level from 0 to 100** separately to five EC fan indices. There is also a diagnostic path with a 16-bit per-fan argument. The host code establishes neither the units of that argument nor how long manual control lasts. No native curve loader was identified. The diagnostic path is the strongest lead for Tier 2.

| Question | Result from the A34 host firmware |
|---|---|
| All 30 PwsEc methods | 25 data reads, three status-only actions and two 16-bit setters. Only the two setters accept fan values. |
| Downloadable curves | The apparent thermal table maps faults to POST messages. The fan-to-temperature byte becomes an SMBIOS handle. No curve download was found. |
| Individual PWM | Three distinct indexed paths exist. None proves a PWM duty scale, automatic-control suspension or timeout behavior. |
| Stock control and PCIe | Mode and minimum level resolve to EC commands `A6` and `6A`. No Dell versus third-party PCIe cooling decision was established. |
| Missing fans and S3 | EC fault bits reach DXE and SMM error reporting. The final halt decision and persistence across real S3 remain unverified. |

## Evidence and scope

Sources are local to this project. The [A34 module map](../../build/phase0-A34-v01/modules.csv), [question index](../../build/phase0-A34-v01/IFR-questions.csv), extracted English IFR, PE32 sections, existing local analysis listings and DSDT were cross-checked against [the earlier telemetry notes](../../build/p2v1/ec-telemetry-notes.md). The scan covered 499 extracted PE32 images across Main DXE, Dell DXE and the PEI volume for selected identifiers and constants. Call-path review focused on the modules named below. GUID and immediate searches can miss dynamically constructed values, indirect calls and code outside those extracts.

All code addresses below are **module-relative RVAs**. Byte sequences, offsets and selectors use hexadecimal. Counts, percentages and user-facing levels use decimal unless prefixed. Brackets denote the logical input bytes after the command, in wire order. `lo hi` denotes a little-endian word. This report contains no OEM code, raw listings or board identifiers. No firmware or hardware path was executed. The analysis covers the host side of the mailbox, without a verified 8051 command decoder or measurements of fan behavior.

### Transport and ownership

| Interface | Evidence |
|---|---|
| DXE EC I/O `A48E3FDC-F716-4F88-A236-CEF8403358AA` | `DellEcIoDxeDt` table `04B0`, `+20` at `0DC0`. Selects direct I/O or the communication proxy. |
| SMM EC I/O `7310E28E-96EA-4360-946E-5ADC6BE8F531` | `DellEcIoSmmDt` publishes table `0520` at `22C6`. Methods `+00/0F64` read slot, `+08/0FA0` write slot, `+10/0FE8` internal buffer, `+18/1054` variadic command, `+20/10F4` explicit buffers, `+28/114C` block read, `+30/1194` block write, `+38/11DC` raw submit, `+40/1214` and `+48/125C` streams. |
| Protected transport | `DellEcIoSmmDt:2090` dispatches proxy operations 0–8 under `50FECAC3-D781-4C04-97F0-DBE51A138494`. Operation 3 reaches the explicit-buffer worker at `0924`. No separate curve interface was identified in `DellEcIoProtectSmm`. |

The index/data ports are `0910/0911`. Slot `s` maps to index `10+s`. **Command index 00 is separate from mailbox slot 0.** Explicit-buffer `+20` writes the request starting at slot 2 (index `12`), triggers the command at index `00`, waits for zero there and reads the response from slot 1 (index `11`). The direct workers cap transmit at 30 and receive at 31 bytes. Response interpretation is command-specific.

**Length caveat for SMM `+18`.** At `1054–10C4` the wrapper copies one low byte per argument into its internal buffer starting at offset 2. The loop counter starts at 2 and ends at `n+2`. It passes this counter to `08C0`, which writes that many bytes from offset 2 through `085C`. Thus the short `+18` requests below have **two additional trailing mailbox bytes** beyond the declared arguments. Their values come from the existing buffer and are unspecified by the caller. For example, `6A [01 i L]` has three meaningful arguments and five physical data writes. The wrapper then reads 16 mailbox bytes starting at slot 0. This caveat does not apply to `+20`.

## 1. Complete workstation EC protocol

`PwsEcDxe:07C4` locates EC I/O and installs `94FBA9BC-16A5-45CA-AF89-7F32FD30B65E` at `0530`. The corresponding SMM table in `PwsEcSmm` is at `0C30`, published under `DFB6B3AB-A3F5-4EAA-A00C-B0A36E385208` at `160A`. The tables have **no This argument**. The underlying EC I/O methods do take This.

Every row uses **EC opcode `C9`** via EC I/O `+20`. For a three-byte request the layout is `[domain i selector]`. For a setter it is `[domain i selector lo hi]`. Domain `00` is PSU, `01/02/03` are voltage/current/temperature and `04` is fan. The caller passes category 0/1/2/3 for the latter four. PSU calls take the index directly. Here `i` is the EC index. A dash means the wrapper does not accept that domain.

| Offset | DXE RVA | PSU selector | V/I/T selector | Fan selector | Result or action |
|---|---|---|---|---|---|
| `+00` | `0BAC` | `00` | — | — | PSU string |
| `+08` | `0BB8` | `01` | — | — | PSU string |
| `+10` | `0BC4` | `06` | — | — | PSU string |
| `+18` | `0BD0` | `02` | — | — | PSU string |
| `+20` | `0BDC` | `03` | — | — | PSU string |
| `+28` | `0BE8` | `04` | — | — | PSU word |
| `+30` | `0BF8` | `07` | — | — | PSU byte |
| `+38` | `0C08` | `05` | — | — | PSU word |
| `+40` | `0C18` | `08` | — | — | PSU byte |
| `+48` | `0C28` | `09` | — | — | PSU byte |
| `+50` | `0C38` | `0A` | — | — | PSU byte |
| `+58` | `0C48` | `0B` | — | — | PSU byte |
| `+60` | `0C58` | `0C` | — | — | Status-only PSU action |
| `+68` | `0C64` | — | `01` | — | Word, upper range |
| `+70` | `0CA4` | — | `02` | — | Word, lower range |
| `+78` | `0CE0` | — | `03` | — | Word, resolution |
| `+80` | `0D1C` | — | `0A` | — | Word, tolerance |
| `+88` | `0D50` | — | `04` | — | Word, accuracy |
| `+90` | `0D84` | — | `0B` | — | Word, secondary field |
| `+98` | `0DB8` | — | `10` | `10` | Byte, health |
| `+A0` | `0E10` | — | `0C` | `01` | Word, fan nominal speed |
| `+A8` | `0E54` | — | `05` | `02` | Word, reading candidate |
| `+B0` | `0E98` | — | `06` | `03` | Word, threshold field |
| `+B8` | `0EDC` | — | `07` | `04` | Word, threshold field |
| `+C0` | `0F20` | — | `0D` | `0D` | **Write word**, all four probe domains |
| `+C8` | `0F5C` | — | `0E` | `0E` | **Write word**, all four probe domains |
| `+D0` | `0F98` | — | `08` | `05` | Word, comparison value for `+C0` |
| `+D8` | `0FDC` | — | `09` | `06` | Word, additional field |
| `+E0` | `1020` | — | `0F` | — | Status-only indexed action |
| `+E8` | `0DF4` | — | `11` (T only) | — | Status-only action, fixed `[03 00 11]` |

The five common DXE helpers establish the byte counts.

| Helper | Inputs at protocol boundary | Response |
|---|---|---|
| `0854` | PSU index, output pointer, capacity byte | Requests 32 bytes for status and NUL-terminated text. The direct transport caps this at 31 total. |
| `0954` | Index and output pointer, preceded by category for non-PSU calls | `[status value]` |
| `09EC` | Same argument order | `[status lo hi]` |
| `0A98` | PSU index at `+60`, category and index at `+E0`, category 2 at `+E8` | `[status]` |
| `0B1C` | Category, index, unsigned 16-bit value | `[status]` |

For `C9`, zero status is success. The wrappers test masks `03`, `04`, `08` in that order for unsupported, device error and invalid parameter. Status-only actions are potentially mutating. Their exact effects are unresolved. The selectors and widths are stronger evidence than names inferred from SMBIOS or the previous notes. No wrapper takes an array of breakpoints. In particular, `+D8` does not establish programmable hysteresis and `+A8` versus `+D0` still requires tachometer correlation.

## 2. Tables, mapping and uploads

**The thermal descriptor is a fault map.** `DellThermInfoConfigDxe:02C0` publishes GUID `4093DA92-61D2-47EC-A0CA-0640433CEDB0`. The apparent `000B9009` header in the earlier notes is the beginning of a packed **nine-byte descriptor**. The relocation at `0BB9` establishes the pointer boundary.

| Field | DXE | SMM counterpart | Interpretation |
|---|---|---|---|
| `+00` | `0BB8` | `1118` | One byte, count 9 |
| `+01..08` | points to `0B90` | points to `10F0` | Relocated 64-bit pointer |
| Referent | `0B90..0BB3` | `10F0..1113` | Nine little-endian 32-bit event codes indexed by EC fault bit. Zero is an unpopulated position in the DXE lookup and Auto loop. |

`PwsEcSmm:14A7–1500` locates the DXE descriptor, saves the count and pointer and performs a fixed `190`-hex-byte **host memory copy** into a local buffer. The copy size is larger than the nine meaningful words. `1638–16F3` scans fault bits using the count and local codes. `137D–13D3` instead walks the pointed-to words to select populated indices for Auto Level. Neither operation transmits a table to the EC.

**The second table is inventory.** `DellAdvSysMgmtConfigDxe:032C–03F4` publishes `B773A3E7-8A1E-41FE-976F-8A998FB080BB` at `0B10`. Temperature count/pointer are at `+12/+13`, fan count/pointer at `+24/+26`. The intervening fan byte at `+25` contains flags.

- Temperature records start at `08F0`, stride `22`. Byte 0 is location, bytes `01..20` are the name and byte `21` is flags (`65`). In order, indices 0–8 represent CPU 1 PECI, ambient, memory 1/2, hard drives 1/2/3, PCIe 2 graphics and PCIe 4 graphics.
- Fan records start at `0A30`, stride `25`. Byte 0 is type, `01..20` name, `21` EC index, `22` associated temperature handle suffix, `23` cooling group and `24` flags. Group is 0 and flags are `65` for all five.

| Inventory row | Fan | Type | EC index | Association byte | SMBIOS handle |
|---|---|---|---|---|---|
| 0 | CPU 1 | 05 | 00 | 00 | 1C00 |
| 1 | Memory right | 06 | 02 | 03 | 1C03 |
| 2 | Memory left | 06 | 03 | 04 | 1C04 |
| 3 | PCI | 06 | 04 | 08 | 1C08 |
| 4 | Hard drive | 06 | 06 | 05 | 1C05 |

`DellAdvSysMgmtDxeDxe:3C40` ORs the association byte with `1C00`. The Type 27 builder independently reads the same field at `2060–2081` and constructs that handle, using `FFFF` for an absent association (`FF`). It gets the fan name at `1EA7` and nominal speed at `1F2E`. Treat these as SMBIOS associations only. There is no demonstrated EC feedback routing for arbitrary indices 0–8.

**Other traffic.** `DxeHwm:04B4` constructs two six-byte `+20` writes, `57 [02 count m0 m1 m2 m3]` at `06AD` and `57 [03 count q0 q1 q2 q3]` at `06DF`, both with zero reply bytes. These are per-socket memory-channel bitmaps. The first records populated channels, the second applies an additional DIMM flag mask test (`flags & 18h == 0`). They contain no fan index, temperature breakpoint or speed. The presence of generic streaming methods and EC event labels such as CPU and video temperature does not establish a table format. No DXE or S3 upload of curves, pairing rules, breakpoints or hysteresis was traced.

## 3. Per-fan control and the diagnostic paths

### Typed fan setter

The DXE cooling protocol `B1345B63-E27D-45D4-874A-46462F438E86` is installed at `DellAdvSysMgmtDxeDxe:113F`, base `0B40`. Its SMM counterpart `612E082A-D2B3-4858-A47C-7A8FD8429EA1` is at `DellAdvSysMgmtSmm:08B0`. Both have a count byte followed by the first function pointer at `+08`.

- Typed `+68` (DXE `3DF4`, SMM `3E90`) takes a **row** and a word. It checks row < count and value ≤ 100. It asks PwsEc `+D0` for `C9 [04 row 05]`, then rejects a value above the returned word. If accepted, it calls PwsEc `+C0` with `C9 [04 EC-index 0D lo hi]`. The word's high byte is zero for accepted values.
- **Index mismatch.** The comparison uses the row directly, but the write uses the mapped EC index. For the hard-drive fan, row 4 checks index 4 and writes index 6. The wrapper initializes the comparison word to zero and does not branch on the read status. This is a poor basis for treating the interface as calibrated PWM.
- Typed `+48/+50/+58/+78` route to PwsEc `+A0/+A8/+B0/+D0`. Typed `+78` translates zero to `7FFF`. Typed `+60/+70/+80/+88` point to the unsupported stub at DXE `3B44` or SMM `3F7C`. The raw `+C8` request `C9 [04 i 0E lo hi]` exists, but no typed fan caller establishes its meaning. The non-fan paths also use `+C0` with comparisons against `+D0`, including temperature at `3AB3–3AD6`. A 100 ceiling alone cannot distinguish a limit from duty.

### Legacy SMI and the stronger manual-control candidate

`DellDiagsLegacy:07A8` registers software SMI `A3` to `5190` and a separate `A2` to `5420`. The A3 handler selects by saved AH, searches 135 records at `7E30` (stride `10`) in `4E7C`, then checks a second policy table via diagnostic method `+08`. `BindingsDxe:0787` supplies GUID `8ADAB0D4-4EE5-4AC5-B481-F8AFE5A28F28` with pointer `2AF0 → 2650`. Entries are a 32-bit key `(AH << 8) | qualifier`, an enable byte and padding. `DellDiagsSmm:08F4/09A8` copies and checks them. An entry in the dispatch table alone does not prove availability.

The diagnostic interface is `31E9FB14-51E2-46E9-9F81-F2CA52FCB2B4`, table `DellDiagsSmm:6538`. The paths below describe the static default bindings. In the table, `i` is BL, `s` is BH, `lo hi` are CL and CH. The legacy code passes BL through without applying the five-row SMBIOS mapping.

| Saved AX | Legacy RVA | Diagnostic method and RVA | EC operation or result |
|---|---|---|---|
| `00A3` | `0E24` | `+18 / 1D48` | State query fallback `2E [00 i 00 00 00]` |
| `01A3`, BH 0–3 | `0EEC` | `+20 / 1DC4` | State request fallback `2E [01 i s lo hi]`. Nonzero EC result maps to error. |
| `01A3`, BH `83` | `1050` | Special branch to `DellDiagsLegacy:5AC0` | `2E [01 i 83 lo hi]`. Forwards the returned word. |
| `02A3` | `0FD0` | `+28 / 1E68` | Speed query fallback `2E [02 i 00 00 00]` |
| `03A3` | `0CC0` | `+10 / 1AD8` | Fan identification, including `2E [03 i 00 00 00]` and name lookup |
| `04A3`, BH 0–3 | `1190` | `+30 / 1EBC` | State-dependent query fallback `2E [04 i s 00 00]` |
| `05A3/06A3/07A3` | `1228/12C0/1340` | `+38/+40/+48` | Alternate provider methods `+30/+38/+40`. Default word `FFFF` without that provider. |
| `30A3/34A3` | `1DC0 → 1D70` | `+50 / 2000` | `FA [04]` followed by SbServices `+10` |
| `31A3/35A3` | `1E18 → 1DC8` | `+58 / 2058` | `FA [03]` followed by SbServices `+18` |
| `37A3` | `1CE0` | `+C8 / 27B4` | Handler contains `FA [06]` and inverts slot 1. **Disabled** in the static policy at `2818`. |

The `2E` worker at `DellDiagsSmm:3D84` uses SMM EC I/O `+18` with five arguments and reads slots 2 and 3 as a little-endian word. The special legacy path uses the same layout. An optional provider `7F6DC6E2-FFFD-4AC1-A4FE-1A3A5F3EEBE2` takes precedence for in-range indices on the ordinary diagnostic methods. Only its lookup was located in the scanned images. That branch rejects selector `83` at `1DF8`. The special legacy branch has its own implementation. The separate SMM cooling protocol above supplies names and is distinct from this optional provider.

**Why the diagnostic path matters.** `DellThermalDebugSmmDriver` conditionally publishes `BF639845-D046-43F9-ADBC-D0086AE25871` at `1F26`, base `39D0`. Its last three entries are `+D8 / 2548` (diagnostic speed read), `+E0 / 25C0` (diagnostic `+50`, then on success `+20` with selector `83` and the low 16 bits of the requested value), and `+E8 / 2620` (diagnostic `+58`). This is evidence of a paired diagnostic control and restore sequence. The separate dispatch routine at `2658` does not establish that these last entries are externally exposed.

The `FA` pair also calls reference-counted platform services in `SbServicesSmm:0700/0780`. It cannot be assigned fan-only semantics. The legacy pair returns AX zero without propagating the diagnostic status. The code supplies no proven units for `83`, accepted range, per-header coverage, EC reclaim interval, fail-safe timeout or sustained manual state. The four discrete selectors and the separate word-valued request establish more than a two- or three-state interface. Neither establishes continuous 0–100% or 0–255 duty.

The `PsaDxe` diagnostic image contains fan PWM and zone labels. The zone requests at `451F2–45339` use a different management message format with network function/command `30/30` and zone selectors. No bridge from those messages to this board's EC mailbox was found.

## 4. Stock Setup, policy and PCIe cooling

The stock English IFR distinguishes a navigation string **Fan Control Override** from **Fan Speed Control**. `SetupPrep:20254` is a Ref (QID `1C8`) to Form `2773`, with no VarStore binding. The extracted forms go from `2772` to `2774`. The override help text alone cannot establish a working full-speed checkbox. Form `2774` contains the following byte fields. Both stores use `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. The relevant lengths are `03F1` for Setup and `165E` for IntelSetup.

| Store offset | QIDs | Field and trace |
|---|---|---|
| `Setup +018C` | `AB / 255` | Auto = 0 (default), Low = 2. Dell token `0427`. |
| `Setup +03EE` | `AC / 256` | Auto Level 0–100, default 0, step 1. Token `0E21`. Gray when mode is nonzero or QID `2AD` is zero. |
| `Setup +0290/+0292/+0294` | `29F/2A0/2A1` | HDD fan enable tokens `040C/040D/040E`. The later two forms are conditional. |
| `Setup +03EC/+03ED` | `2A2/2A3` | Liquid cooler presence/enable, tokens `0536/0537`. |
| `IntelSetup +0057` | `11` | Platform IFR `15199`, Fan PWM Offset 0–100, default 0. No connection from this reference field to the workstation EC commands was established. |

The IFR extensions at `22FD5` and `23042` encode the mode and level tokens in namespace `417ACEE0-6FA9-4A82-99D7-F9B1DD271E48`. `DxeHwm:08FC–0933` explicitly mirrors the mode byte through the Dell token setter. `EcStorageAgentDxe:1B28/1B80` independently shows `A6 [00]` returning one mode byte and `A6 [01 mode]` with no requested reply via `+20`. Its SMM counterpart has the same command at `1C4F/1C96`. The storage handlers for HDD tokens at `1F44` and following use `16 [01 bay enable]` and `16 [00 bay x]`, with bay 1–3. The getter consumes a single reply byte. The final request byte is not established as a value by that getter.

### What actually gets sent

`PwsEcSmm:1154` is called at initialization (`15E9`) and via callback `13F0` registered for both tokens at `17D4/1819`. It reads one byte each from `0427, 0E21, 0536, 0537` and stops on a failed read. All requests in this table use the variadic `+18` convention described above.

| Condition | Command and declared data | Evidence |
|---|---|---|
| Query current mode | `A6 [00]`, then read slot 1 | `1252/126F` |
| Low | If current mode differs from 2, `A6 [01 02]`. Return without a level loop. | `1308–1330` |
| Auto, neither cooler token equals 1 | `A6 [01 00]` | `1344–1372` |
| Auto, either cooler token equals 1 | `A6 [01 01]` | `13E3 → 135D` |
| Auto, mode call succeeds | `6A [01 i L]` for each nonzero entry in the fault map, in order `00, 02, 03, 04, 06`. `L = min(Auto Level, 100)`. | `1335–1341`, `137D–13D3` |

The selector `01` and the level are constant throughout the loop. There is no per-fan NVRAM level array. The stock UI describes a **minimum** in Auto. An indexed level does not establish a fixed output speed. The values 1, 3, 4 and 5 in the mode token are compatibility cases. `127F–12EB` converts them to Auto with decimal levels 50, 100, 20 and 70 respectively and updates both tokens. Other unrecognized modes return invalid parameter.

**PCIe ramp.** No branch in this policy routine tests PCI vendor, subsystem vendor or card class. The inventory has graphics sensors 7 and 8, and the PCI fan has EC index 4. Its Auto request is `6A [01 04 L]`, identical in form and level to the other four. The reviewed EC consumers and IFR did not yield a separate non-Dell override offset, vendor-to-level table or a payload tied to a third-party card. The DSDT's `TBFP` method uses the same ports with `B3 [29 boolean]` in a Thunderbolt-related path. No link to fan speed was found. The data do not locate the ramp decision inside the EC either. An indirect firmware path, the EC's internal policy and actual sensor behavior remain unresolved.

## 5. Missing fans, POST and S3

### Fault reporting

`DxeHwm:0D84` issues `10 [00 00 00 00]` via `+20` at `10BB`. It requests five reply bytes and assembles bytes 1–4 as a little-endian fault mask. It filters previously seen bits with the module-local dword at `22B8`, reports status `80000002 / 01101000` through `13C8` for new faults and scans bits 0–8. For a nonzero mapped code it calls `03EC(code, 3, 5)` at `1137`. The fault is reported by the EC. This path does not compare measured RPM against a host curve.

| Bit | Physical fan inferred from inventory | Error code | DellErrorLogConfig message ID |
|---|---|---|---|
| 0 | CPU 1 | `03808136` | `15` |
| 2 | Memory right | `03808166` | `1A` |
| 3 | Memory left | `03808167` | `1B` |
| 4 | PCI / chassis | `03808168` | `1C` |
| 6 | Hard drive | `0380815E` | `22` |

Bits 1, 5, 7 and 8 have zero DXE map entries. The event-code mapping is direct. Physical labels come from joining the positions with the board inventory. `DellErrorLogConfig:2248/26D8/26E0/26E8/2728` maps the codes to the message IDs. `DxeHwm:03EC` submits class 2 and the code to `2C817C36-BCD7-4457-9ABA-7CDBF60FEA09`, method `+00`, installed by `DellErrorHandlerDxe` with entry `1024`. A separate conditional notification uses method `+B8` with arguments 3 and 5. The trace establishes the alert source and reporting path. It does not establish that every missing fan forces a blocking F1 prompt or identify a fan-specific halt toggle.

**Cooler detection correction.** `DxeHwm:06F4` sends `16 [03 00 x]` and `16 [03 01 x]` at `07B3/07FF`. Only the first two bytes of each three-byte request are explicitly initialized in this routine. It consumes byte 3 of the four-byte reply. The results feed the liquid-cooler fields and tokens, with mismatch codes `03808384/03808385` (message IDs `25/26`). The second comparison is gated by `Setup +017E`. The earlier telemetry note's intrusion label and assumed zero third byte are unsupported here.

**SMM.** `PwsEcSmm:1638` issues `10` with zero declared arguments through `+18` and reads four bytes from slot 2 via `+28`. It scans the descriptor count and sends the corresponding codes to SMM protocol `50DE3789-BD33-4AEF-B182-7FE9183E88DA`, method `+00`. Callback `1448` enters the fault reader. The event path at `25E4` also invokes it at `261F` for event byte 6. Neither call establishes a policy reload.

### S3 persistence

The policy writer has an initialization call and token-change callbacks. The examined paths do not show `A6`, `6A`, `C9` setters or the diagnostic sequence recorded through `EFI_S3_SAVE_STATE_PROTOCOL`. No resume-specific call into the writer was identified. The [A34 S3 constraints](../../build/p4v1/phase4-static-notes.md) still apply. The boot script executes in IA32 and cannot be assumed to call X64 DXE protocol methods. No X64 `DISPATCH_2` is appropriate.

**Retention and replay necessity are both unknown.** Persistence of Setup bytes does not establish volatile EC mode, individual level or diagnostic ownership after sleep. Neither absence of an observed script entry nor an SMM fault callback proves a reset. The missing evidence is a matched cold and genuine S3 comparison of mode, fan behavior and automatic recovery on the same board. No replay change is justified by this audit.

## Feasibility verdict

**Tier 3 — Coarse Offset/Policy Controls Only.** Stock Auto/Low and a shared minimum are established at the host interface. Tier 1 lacks a verified EC curve format and sensor-routing operation. Tier 2 has a concrete lead in the diagnostic control pair and `2E` selector `83`, but the host paths cannot demonstrate duty versus RPM, persistence against automatic reclaim, reliable restoration or thermal protection during loss of the controlling process. No write path is approved for deployment by this report.
