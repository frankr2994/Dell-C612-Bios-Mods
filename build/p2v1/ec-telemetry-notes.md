# Dell Precision T5810 A34 — `DellEcIo` & `PwsEc` Read-Only Telemetry Spec

Read-only static analysis from existing local A34 extracts (`DellEcIoDxeDt`, `DellEcIoSmmDt`, `PwsEcDxe`, `PwsEcSmm`, `DxeHwm`, `DellThermInfoConfigDxe`, `DellAdvSysMgmtDxeDxe`, and `DellAdvSysMgmtConfigDxe`). No OEM binaries are modified or published. All live sensor queries remain **read-only** and require live hardware confirmation on a physical T5810 before Phase 3 Dashboard display is marked calibrated.

---

## 1. Layered EC Telemetry Architecture on A34

A34 exposes SCH5545/ECE5048 EC telemetry through four clean DXE layers (no legacy SIO HWM ADC exists):

1. **Transport (`DellEcIoDxeDt` / `DellEcIoSmmDt`)** — Publishes `DELL_EC_IO_PROTOCOL` under GUID `A48E3FDC-F716-4F88-A236-CEF8403358AA` (protocol struct at RVA `0x4B0`).
   - Drives LPC I/O ports `0x910` (index) / `0x911` (data) directly before SMM lock, and automatically proxies through `EFI_SMM_COMMUNICATION_PROTOCOL` (comm GUID `50FECAC3-D781-4C04-97F0-DBE51A138494`) once `DAT_00001290 != 0` (`DellEcIoProtectSmm` / post-lock state).
2. **Workstation Sensor Driver (`PwsEcDxe`)** — Locates `DellEcIo` (`A48E3FDC-...`) and publishes `DELL_PWS_EC_PROTOCOL` under GUID `94FBA9BC-16A5-45CA-AF89-7F32FD30B65E` (30 methods at RVA `0x530`). Every sensor query issues EC command **`0xC9`** via `DellEcIo->SendCommand` (method `+0x20`).
3. **Board Sensor Inventory (`DellAdvSysMgmtConfigDxe`)** — Publishes the static Precision T5810 sensor table under GUID `B773A3E7-8A1E-41FE-976F-8A998FB080BB` (9 temperature probes + 5 fan tachometers; PSU/voltage/current probe counts are `0` on the T5810 single-PSU workstation SKU).
4. **SMBIOS / Typed Sensor Protocols (`DellAdvSysMgmtDxeDxe`)** — Consumes `B773A3E7-...` + `PwsEc` (`94FBA9BC-...`) to publish five typed sensor protocols and populate SMBIOS Types 26/27/28/29/39.

> **Phase 3 Dashboard Design Rule:** Prefer calling `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-...`) or `DELL_EC_IO_PROTOCOL` (`A48E3FDC-...`) rather than raw `0x910`/`0x911` port I/O so telemetry remains safe both before and after `DellEcIoProtectSmm` protection activates.

---

## 2. `DELL_EC_IO_PROTOCOL` (`A48E3FDC-F716-4F88-A236-CEF8403358AA`)

Verified from `DellEcIoDxeDt.efi` RVA `0x4B0` (10 function pointers + buffer pointer at `+0x60`):

| Offset | RVA | Function / Behavior | Direct I/O (`0x910`/`0x911`) | SMM Proxy Op |
|---|---|---|---|---|
| `+0x00` | `0x0C40` | `ReadReg(This, UINT8 Slot, UINT8 *Val)` | `out 0x910, Map[Slot]; *Val = in 0x911` | `0` |
| `+0x08` | `0x0C90` | `WriteReg(This, UINT8 Slot, UINT8 Val)` | `out 0x910, Slot ? Map[Slot] : 0; out 0x911, Val` | `1` |
| `+0x10` | `0x0CF0` | `ExecInternalBuf(This, UINT8 Cmd, UINT8 TxLen)` | Writes `This+0x60` `[2..2+TxLen-1]`, sends `Cmd` to idx `0x00`, polls busy `== 0`, reads 16 B (`0x10..0x1F`) back into `This+0x60` | `2` |
| `+0x18` | `0x0D50` | `ExecVarArgs(This, UINT8 Cmd, UINT8 TxLen, ...)` | Copies vararg bytes into internal buffer then tail-calls `+0x10` | `2` |
| **`+0x20`** | **`0x0DC0`** | **`SendCommand(This, UINT8 Cmd, UINT8 *TxBuf, UINT8 TxLen, UINT8 *RxBuf, UINT8 RxLen)`** | **Primary read/write mailbox API** (used by `DxeHwm` and `PwsEcDxe`) | **`3`** |
| `+0x28` | `0x0E70` | `ReadMailbox(This, UINT8 StartSlot, UINT8 *Buf, UINT8 Len)` | Reads `Len` bytes (`StartSlot + Len <= 32`) from `Map[StartSlot..]` | `4` |
| `+0x30` | `0x0EC0` | `WriteMailbox(This, UINT8 StartSlot, UINT8 *Buf, UINT8 Len)` | Writes `Len` bytes (`StartSlot + Len <= 32`) to `Map[StartSlot..]` | `5` |
| `+0x38` | `0x0F0C` | `SubmitRaw(This, UINT8 *Buf, UINT8 TxLen)` | Writes `Buf[2..]` to slots `2..`, triggers `Buf[0]` at idx `0x00`, polls busy | `6` |
| `+0x40` | `0x0F54` | `StreamWrite(This, UINT8 Len, UINT8 *Buf)` | Chunked 8-byte streaming write using cmd `0x17`, handshake idx `0x12`/`0x13` | `7` |
| `+0x48` | `0x0F98` | `StreamRead(This, UINT8 Len, UINT8 *Buf)` | Chunked 8-byte streaming read using cmd `0x17`, handshake idx `0x12`/`0x13` | `8` |

### `0x910`/`0x911` Mailbox Wire Protocol (Verified in `0x0828`, `0x0884`, `0x0DC0`)
- **Mailbox Index Map (`RVA 0x480`, 32 bytes):** `Map[i] = 0x10 + i` for `i = 0..31` (EC registers `0x10..0x2F`).
- **Command / Busy Register:** Index `0x00` (`out 0x910, 0x00; out 0x911, Cmd`). Poll `out 0x910, 0x00; in 0x911` until `0x00` (EC idle/complete).
- **`SendCommand` (`+0x20`) Transaction Layout:**
  1. Clamps `TxLen <= 0x1E` (30 B), `RxLen <= 0x1F` (31 B).
  2. Writes `TxBuf[0..TxLen-1]` to mailbox slots `2 .. 2+TxLen-1` (EC index `0x12 .. 0x12+TxLen-1`).
  3. Writes `Cmd` to index `0x00` (`out 0x910, 0x00; out 0x911, Cmd`).
  4. Polls index `0x00` until `in 0x911 == 0x00`.
  5. Reads `RxLen` bytes starting at mailbox slot `1` (EC index `0x11 .. 0x11+RxLen-1`) into `RxBuf`.
     - By convention in `PwsEcDxe`, `RxBuf[0]` (EC index `0x11`) is the **EC status byte**: `0x00` = OK, bits `0..1` = `EFI_UNSUPPORTED`, bit `2` = `EFI_DEVICE_ERROR`, bit `3` = `EFI_INVALID_PARAMETER`.
     - Payload follows at `RxBuf[1..]` (EC index `0x12..`): 8-bit value in `RxBuf[1]`, 16-bit little-endian value in `RxBuf[1] | (RxBuf[2] << 8)`.

### Other Observed `DellEcIo` Commands (`DxeHwm`)
- **`Cmd 0x10`** (`DxeHwm` `0x0D84`): `TxLen=4` (`0,0,0,0`), `RxLen=5` — reads 32-bit EC POST health/fault bitmask (`Rx[1..4]`) for chassis/fan/thermal POST alerts (read-only).
- **`Cmd 0x16`** (`DxeHwm` `0x06F4`): `Tx={0x03, idx, 0}`, `TxLen=3`, `RxLen=4` — queries intrusion/chassis sensor flag (`Rx[3]`) for `Setup` sync (read-only).
- **`Cmd 0x57`** (`DxeHwm` `0x04B4`): `TxLen=6`, `RxLen=0` — pushes DIMM population/thermal bitmaps to EC (write — **never issue from telemetry code**).

---

## 3. `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-16A5-45CA-AF89-7F32FD30B65E`) & EC Command `0xC9`

All workstation sensor telemetry flows through EC command **`0xC9`** with a 3-byte read request:
```
Tx = { EcCategory, SensorIndex, SubCmd }   (TxLen = 3)
Rx = { StatusByte, ValueLo, [ValueHi] }    (RxLen = 2 for U8, 3 for U16, 32 for ASCII string)
```

### Category Mapping (`PwsEc` `cl` argument -> Wire `EcCategory` byte)

| `PwsEc` `cl` | Wire `EcCategory` | Sensor Domain | SMBIOS Type | Typed Sub-Protocol GUID (`DellAdvSysMgmtDxeDxe`) | T5810 Count |
|---|---|---|---|---|---|
| *(PSU methods)* | `0x00` | Power Supply Unit | Type 39 | `E8AC1FA5-F1B4-47A5-9BC8-6F0589E5676B` | `0` (single non-PMBus PSU) |
| `0` | `0x01` | Voltage Probe | Type 26 | `D5858833-77E7-4A88-86CD-84BD003AFB3D` | `0` (not populated on T5810) |
| `1` | `0x02` | Electrical Current Probe | Type 29 | `FDC6FA69-F54F-4A71-AC45-4BDE164989B7` | `0` (not populated on T5810) |
| **`2`** | **`0x03`** | **Temperature Probe** | **Type 28** | **`C2770B4E-7101-4A13-89F8-C1241364C686`** | **`9` active channels** |
| **`3`** | **`0x04`** | **Cooling Device / Fan** | **Type 27** | **`B1345B63-E27D-45D4-874A-46462F438E86`** | **`5` active channels** |

### Read-Only `PwsEc` Methods (`0xC9` Subcommands)

| `PwsEc` Offset | RVA | Wire `SubCmd` (Temp/Volt/Curr) | Wire `SubCmd` (Fan `cl=3`) | Return Width | Purpose (Read-Only) |
|---|---|---|---|---|---|
| `+0x68` | `0x0C64` | `0x01` | *(unsupported)* | `UINT16` | Maximum value / upper range |
| `+0x70` | `0x0CA4` | `0x02` | *(unsupported)* | `UINT16` | Minimum value / lower range |
| `+0x78` | `0x0CE0` | `0x03` | *(unsupported)* | `UINT16` | Resolution |
| `+0x80` | `0x0D1C` | `0x0A` | *(unsupported)* | `UINT16` | Tolerance |
| `+0x88` | `0x0D50` | `0x04` | *(unsupported)* | `UINT16` | Accuracy |
| `+0x90` | `0x0D84` | `0x0B` | *(unsupported)* | `UINT16` | Nominal / secondary threshold |
| **`+0x98`** | **`0x0DB8`** | **`0x10`** | **`0x10`** | **`UINT8`** | **Live sensor health status** (`1..6`, SMBIOS status enum; `6`=Non-recoverable / absent) |
| **`+0xA0`** | **`0x0E10`** | `0x0C` | **`0x01`** | **`UINT16`** | **Fan: Nominal Speed (RPM)**; Temp/Volt/Curr: Lower threshold |
| **`+0xA8`** | **`0x0E54`** | **`0x05`** | **`0x02`** | **`UINT16`** | **Live sensor reading** (Temp: raw 16-bit, verify 0.1 °C vs °C on live hardware; Volt/Curr: PMBus LINEAR11; Fan: live RPM/speed) |
| `+0xB0` | `0x0E98` | `0x06` | `0x03` | `UINT16` | Upper/lower non-critical threshold (Fan: warning RPM) |
| `+0xB8` | `0x0EDC` | `0x07` | `0x04` | `UINT16` | Upper/lower critical threshold |
| **`+0xD0`** | **`0x0F98`** | **`0x08`** | **`0x05`** | **`UINT16`** | **Live/target threshold or current reading** (`DellAdvSysMgmtDxeDxe` maps `0 -> 0x7FFF` unknown) |
| `+0xD8` | `0x0FDC` | `0x09` | `0x06` | `UINT16` | Additional threshold / hysteresis |

> **Write methods to NEVER call from telemetry:** `+0x60` (`SubCmd 0x0C`), `+0xC0` (`SubCmd 0x0D`, 5-byte write), `+0xC8` (`SubCmd 0x0E`, 5-byte write), `+0xE0` (`SubCmd 0x0F`), `+0xE8` (`SubCmd 0x11`).

### Value Decoding (`DellAdvSysMgmtDxeDxe`)
- **Voltage (`cat=1`) & Current (`cat=2`) (`0x30D3`, `0x353F`):** Raw 16-bit LE word is decoded as **PMBus LINEAR11**:
  - `mantissa = raw & 0x03FF`
  - `exp5 = (raw >> 11) & 0x1F` (5-bit two's complement)
  - `scaled_x100 = (exp5 & 0x10) ? ((mantissa * 100) >> (32 - exp5)) : ((mantissa * 100) << exp5)`
- **Temperature (`cat=3`) (`0x39FC`, `0x3884`):** Passed directly as 16-bit integer without LINEAR11 shift; SMBIOS Type 28 maximum is `0x04F6` (`1270` = `127.0 °C` in `0.1 °C` units). **Verify exact live units (`°C` vs `0.1 °C` vs Kelvin offset) on physical T5810.**
- **Fan (`cat=4`) (`0x3D48`, `0x3D74`, `0x3E84`):** Direct 16-bit LE RPM (`0x0000` mapped to `0x7FFF` unknown in `+0x78`). **Confirm whether `+0xA8` (`SubCmd 0x02`) or `+0xD0` (`SubCmd 0x05`) returns live tachometer RPM on physical T5810.**

---

## 4. Precision T5810 Board Sensor Channel Map (`DellAdvSysMgmtConfigDxe`)

Extracted verbatim from `DellAdvSysMgmtConfigDxe` (`.data` `0x08F0` and `0x0A30`):

### Temperature Probes (`EcCategory = 0x03`, 9 channels)

| Table Index | Name | SMBIOS Location Byte | EC Index (`SensorIndex`) | Flags |
|---|---|---|---|---|
| 0 | `CPU 1 - PECI` | `0x03` (Processor) | `0` | `0x65` |
| 1 | `True Ambient` | `0x08` (System Unit) | `1` | `0x65` |
| 2 | `Memory Sensor 1` | `0x08` | `2` | `0x65` |
| 3 | `Memory Sensor 2` | `0x08` | `3` | `0x65` |
| 4 | `Hard Drive 1` | `0x08` | `4` | `0x65` |
| 5 | `Hard Drive 2` | `0x08` | `5` | `0x65` |
| 6 | `Hard Drive 3` | `0x08` | `6` | `0x65` |
| 7 | `PCIe 2 Graphics` | `0x07` (Add-in Card) | `7` | `0x65` |
| 8 | `PCIe 4 Graphics` | `0x07` (Add-in Card) | `8` | `0x65` |

*(Note: `DellAdvSysMgmtDxeDxe` passes the table index `0..8` directly as `SensorIndex` to `PwsEc` for Temperature probes.)*

### Cooling Devices / Fans (`EcCategory = 0x04`, 5 channels — note non-contiguous EC indices!)

| Table Index | Name | SMBIOS Device Type | **EC Fan Index (`rec+0x21`)** | Assoc Temp Index | Flags |
|---|---|---|---|---|---|
| 0 | `CPU Fan 1` | `0x05` (Power/CPU Fan) | **`0x00`** | `0` | `0x65` |
| 1 | `Memory Fan Right` | `0x06` (Chassis Fan) | **`0x02`** | `3` | `0x65` |
| 2 | `Memory Fan Left` | `0x06` | **`0x03`** | `4` | `0x65` |
| 3 | `PCI Fan` | `0x06` | **`0x04`** | `8` | `0x65` |
| 4 | `Hard Drive Fan` | `0x06` | **`0x06`** | `5` | `0x65` |

*(Indices `0x01` and `0x05` are absent on the single-socket T5810 — likely CPU 2 / secondary bay on dual-socket T7810/T7910.)*

---

## 5. `DellThermInfoConfigDxe` & CPU Telemetry Complements

- **`DellThermInfoConfigDxe` (`4093DA92-61D2-47EC-A0CA-0640433CEDB0`)** publishes a static thermal-policy configuration pointer (`0x000B9009` header) consumed by `PwsEcSmm` (which handles SMM events `CPU_TEMPERATURE`, `VIDEO_TEMPERATURE`, `EC_FORCE_PSTATE`, `HOT_KEY`). It is **not** a live sensor readout protocol.
- **CPU / Package Thermals & Power** do not require EC queries at all — read directly via `#GP`-guarded architectural MSRs already verified in `build/p1v2/T5810Probe.efi`:
  - `MSR 0x1A2` (`TjMax`), `MSR 0x19C` (`IA32_THERM_STATUS`), `MSR 0x1B1` (`IA32_PACKAGE_THERM_STATUS`)
  - `MSR 0x606` / `0x610` / `0x611` (RAPL PL1/PL2 & package energy counter)
- **Voltage Telemetry:** Because `DellAdvSysMgmtConfigDxe` reports `0` EC Voltage Probes on the T5810 SKU, Phase 3 Dashboard should read CPU core/uncore/VR telemetry via architectural MSRs (`0x198` `IA32_PERF_STATUS` bits `47:32` core VID, `0x150` OC mailbox only after live validation) and gracefully display `N/A` if `D5858833-...` (Voltage Probe protocol) is not installed.
