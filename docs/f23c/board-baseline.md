# Gigabyte GA-X99-UD4P (rev. 1.0) — Hardware & Firmware Baseline

Board-level reference for the **Gigabyte GA-X99-UD4P (rev. 1.0)** (SMBIOS product `X99-UD4P-CF`), Intel X99 (Wellsburg) PCH, LGA2011-3 Haswell-E/EP (`0x306F2`) and Broadwell-E/EP (`0x406F1`).

For the later FullLab build and dual-drive POST issue, see [F23f recovery and working storage settings](../f23f/dual-u2-boot.md).

---

## 1. Platform & Firmware Identity

| Item | Stock F23c Baseline | Local Community `F23f` Mod (`X99UD4PMod.F23f`) |
|---|---|---|
| **Image Size** | 16 MiB SPI flash | 16 MiB SPI flash |
| **FFS Count** | 358 files | 359 files (326 unchanged, 31 changed, 2 added, 1 pad removed vs. F23c) |
| **PCH / MEI PCI IDs** | LPC `8086:8D47`, MEI `8086:8D3A` | Same |
| **Intel ME** | `9.1.37.1002` (F23f base) | `9.1.40.1000` |
| **SATA RAID EFI / Legacy** | RST `14.8.0.2377` / `13.1.0.2126` | RST `14.8.2.2397` (`8086:2822`, both legacy slots identical) |
| **Intel LAN EFI / PXE** | PRO/1000 `6.0.24` / Boot Agent GE `1.5.43` | PRO/1000 `6.6.04` / Boot Agent GE `1.5.62` (`8086:153A`) |
| **Microcode (`306F2` / `406F1`)** | `0x43` / `0x0B000036` (F23f base) | `0x49` / `0x0B000041` |
| **AMI NVMe Drivers** | Stock AMI NVMe (DXE/Int13/SMM) | Identical SHA-256 to F23c |
| **Provenance Note** | Gigabyte official public support page stops at **F23c** | Treat `F23f` base (`a47877d2...`) and `F23f` mod as community-hosted builds without OEM authentication. |

*(Full per-file component diff lives on `research/x99-c612-firmware-components` in `docs/firmware/x99-c612-update-review.md`.)*

---

## 2. Key NVRAM Variable Stores (F23c)

| Variable | GUID | Verified Length | Key Offsets / Notes |
|---|---|---:|---|
| `Setup` | `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9` | `0x04EC` (`1,260 B`) | `+0x34` CPU Ratio; `+0x54` Turbo Boost; `+0x55..0x83` active-core turbo rows (2-byte stride, e.g. `+0x59` = 3-core Q`0x25`); `+0xCB` per-core controls; `+0xFC` M.I.T. System Memory Multiplier (absent from PLDM export). |
| `ProcMitAttrib` | Vendor M.I.T. store | Live HII / NVRAM | `+0x07` CPU Base Clock capability (`01` after DXE `IccPlatform`); `+0x08` Processor Base Clock Gear Ratio capability (`00` on locked E5-2697A v4). |

---

## 3. Verified Clock & Ratio Behavior (E5-2697A v4 on Stock F23c)

- **Broadwell-EP Ratio Writer Present in Stock F23c:** `GenericComponentPeiEntry` (FFS `6463B373-4B69-43A5-9F49-F19F79071B40`, PE32 SHA-256 `5333262c...`) reads `Setup` (`0x4EC` B), tests `MSR 0xCE[28]`, writes `0x1AE`/`0x1AF`/`0x1AD`, and selects `MSR 0x1AC[63]` for `0x406F1` (vs. `0x1AF[63]` for Haswell-EP).
- **125 MHz / 5:4 DMI-PEG Strap Staging:** Three live trials accepted `125.04 MHz` / `01` (5:4) at staging (`GS_SHDW1` changed to `0x00000201`), but PEI exited `GenericComponentPei` (`+0x6393 == 0`) before `RDMSR 0x61E`, and DXE `IccPlatform` called `ResetClockToDefault(1)`, returning `Clock 1 Boot` to `100 MHz / 5:5`. See [`F23c-Firmware-Research.md`](F23c-Firmware-Research.md).
- **Live F23c ratio tests:** On this E5-2697A v4 at 100 MHz, requests for 30×, 31× and 32× measured 30×, 31× and 31× in UEFI. `MSR 0x1AC[63]` was clear in the passive captures. The 32× table read back correctly without raising the measured ratio. See the [UD4P v4 measurements](https://github.com/frankr2994/Dell-C612-Bios-Mods/blob/08e002d505a5634ff3ba9db6afc199b1c4e17fbd/docs/firmware/broadwell-v4-tbu-ud4p-findings.md).
- **Open validation:** Distinguish the F23c clock HOB working value from the upper bound at `0xABC4`. The F23f boot result does not establish a turbo unlock.

---

## 4. Recovery & Flashing Safety (DualBIOS)

- **Gigabyte DualBIOS (`M_BIOS` / `B_BIOS`):** The GA-X99-UD4P carries dual physical 16 MiB SPI chips (`M_BIOS` primary, `B_BIOS` backup) with onboard BIOS switch (`BIOS_SW`) and Single/Dual BIOS mode switch (`SB`).
- **Before testing any modified BIOS:**
  1. Keep `B_BIOS` on known-good stock **F23c** and verify boot from `B_BIOS` before flashing `M_BIOS`.
  2. Always back up full 16 MiB SPI dumps locally (never commit dumps, MAC, or serials to Git).
  3. Keep `V4P-*.TXT`, `CLOCK-*.TXT`, `STRAP-*.TXT`, and `HANDOFF-*.TXT` raw captures private unless audited free of board identifiers.
