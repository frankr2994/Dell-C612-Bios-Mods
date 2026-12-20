# Dell Precision Tower 7810 A34 static audit

Baseline `f13756c` on `origin/main`. The inputs were the local 16 MiB programmer dump and the 8 MiB System BIOS payload extracted from Dell's T7810 A34 PFS. Offsets in the SPI tables are physical flash offsets. Driver locations are PE RVAs unless marked as virtual addresses.

## Flash, stores and firmware volumes

The local factory file equals the PFS `1_System_BIOS_A.34.data` byte for byte. The dump matches that payload over SPI `0x8B0000–0xFFFFFF`, including the executable volumes, FIT and ACM. The embedded SetupPrep date is October 19, 2020. Nine 64 KiB blocks differ in the lower BIOS region, beginning at BIOS-relative `0x000000, 0x010000, 0x030000, 0x040000, 0x050000, 0x060000, 0x070000, 0x090000, 0x0A0000`. There are 385,225 differing bytes across the complete 8 MiB BIOS comparison. The lower region contains live board data and variable banks. [Dell T7810 A34 update](https://www.dell.com/support/home/en-vg/drivers/driversdetails?driverid=8h1nw)

| Descriptor region | Inclusive SPI range | Bytes |
|---|---|---:|
| Descriptor | `0x000000–0x000FFF` | 4,096 |
| Platform Data | `0x001000–0x010FFF` | 65,536 |
| GbE | `0x011000–0x014FFF` | 16,384 |
| Intel ME | `0x015000–0x7FFFFF` | 8,302,592 |
| BIOS | `0x800000–0xFFFFFF` | 8,388,608 |

The descriptor declares one 16 MiB component. Region and master tables start at `0x40` and `0x60`. Unlike the permissive historical T5810 dump, the T7810 descriptor has selective masks. Region mask bits 0 through 4 denote Descriptor, BIOS, ME, GbE and PDR in that order. Actual chipset runtime write protections require live evidence.

| Master | Raw DWORD | Read mask and regions | Write mask and regions |
|---|---|---|---|
| Host | `0x1A1B0000` | `0x1B` Descriptor, BIOS, GbE, PDR | `0x1A` BIOS, GbE, PDR |
| ME | `0x0C0D0000` | `0x0D` Descriptor, ME, GbE | `0x0C` ME, GbE |
| GbE | `0x08080118` | `0x08` GbE | `0x08` GbE |

Five on-flash ME manifests report `9.1.45.3000`; each 640-byte manifest prefix equals its counterpart in the PFS update. The PFS ME payload is 9,248,768 bytes. Preserve the existing ME and GbE regions. PFS calls the GbE update `0.D.4`; the live GbE image has a different container context, and its exact OEM revision was not established.

NVAR bank extents are `0x800000–0x83FFFF` and `0x840000–0x87FFFF`. Their NVAR raw FFS starts at bank `+0x48`. Dell DVAR spans `0x890000–0x89DFFF`. Live NVAR links terminate in data-only records for both Setup stores in both banks. Setup terminals are at `0x814AC0` and `0x87CD47`; IntelSetup terminals are at `0x813458` and `0x87D142`. The payload lengths agree with IFR. Bank selection and runtime variable attributes require a live read.

UEFIExtract A76 enumerated 12 volumes in the dump and 13 in the factory payload, including the two nested DXE FVs. The extra factory FV begins at BIOS `+0x90000`, where the live image contains board data. The full inventory and file map are in [firmware-volumes.csv](firmware-volumes.csv) and [modules.csv](modules.csv).

| Volume | GUID | Stock aligned tail |
|---|---|---|
| Physical parent at SPI `0x950000` | `4F1C52D3-D824-4D2A-A2F0-EC40C23C5916` | 1,360,560 contiguous erased bytes at `0xC61D50–0xDADFFF`, 72 bytes less than T5810 |
| Decompressed Dell DXE | `BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2` | 1,775,000 bytes, same as T5810 |
| Decompressed Main DXE | `5C60F367-A505-419A-859E-2A4FF6CA6FE5` | 984 bytes, same as T5810 |

The Dell container is `D099460A-8CC9-4B05-A5C3-24BCF51BBBCA` at BIOS `+0x1790A0`; the Main container is `9E21FD93-9C72-4C15-8C4B-E77F1DB2D792` at `+0x2445F0`. The eight stock pads are identical between the T7810 inputs. Their starts and sizes are Main DXE-relative `0x8A3D08 / 0xC2E0`, then SPI `0xDBE048 / 0xFA0`, `0xF10B38 / 0x30`, `0xF116C8 / 0x20`, `0xF12888 / 0x60`, `0xF12F60 / 0x88`, `0xF137E0 / 0x88`, and `0xF22148 / 0xDBD70` (startup AP data padding).

The FIT pointer references `0xFFDAE100` (SPI `0xDAE100`, BIOS `+0x5AE100`). The 26-entry table has header `C_V=0`, checksum byte `0x00`, and raw modulo-256 sum `0x17`. The header does not advertise a checksum. Startup ACM is the Type 2 entry at `0xFFDE0000` (SPI `0xDE0000`, 32,768 bytes, SVN 0, February 6, 2017). FIT, ACM and all five early microcode payloads are byte-identical to T5810 A34.

| CPUID | Revision | Bytes | SPI |
|---|---|---:|---|
| `0x306F2` | `0x43` | 34,816 | `0x950090` |
| `0x306F1` | `0x14` | 34,816 | `0x958890` |
| `0x306F0` | `0xFFFF0017` | 27,648 | `0x961090` |
| `0x406F1` | `0x0B000038` | 30,720 | `0x967C90` |
| `0x406F0` | `0x14` | 31,744 | `0x96F490` |

## Setup and dual-socket execution

Both models use `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. `Platform` exposes IntelSetup store `0x1`, length `0x165E`; `SetupPrep` exposes Setup store `0x2`, length `0x03F1`. The [IFR map](IFR-questions.csv) has 5,379 questions. Every curated field in [gen_profile.py](../p2v2/gen_profile.py) matches the T7810 metadata. The [control delta](control-delta.csv) lists all 150 curated controls plus 557 supplemental rows, including Socket 1 port forms. No compared field changed offset. The wider normalized IFR comparison also has zero added or removed rows. Runtime application and option side effects can differ by board.

| Setting | Matching T7810 location |
|---|---|
| Overclocking Lock | IntelSetup `+0x1271 / 0xC75`. Disable is 1, Enable is 0. |
| PEI OC feature | IntelSetup `+0x14B3 / 0xD24`. |
| Package C-state, C3, C6 | IntelSetup `+0x0069 / 0xC90`, `+0x006A / 0xC91`, `+0x006B / 0xC92`. |
| Above 4G, SR-IOV | Setup `+0x2A / 0x29C`, `+0x2B / 0x40 and 0x121`. Setup `+0x70 / 0x2AD` is the UI gate. |
| ACS | IntelSetup `+0x161F / 0x2AB`. |
| Boot List, CSM, Legacy Option ROMs | Setup `+0xDB / 0x215`, `+0x54 / 0x2743`, `+0x25C / 0x25E`. UEFI-only uses 1/0/0. |
| IIO 0 IOU2, IOU0, IOU1 | IntelSetup `+0x534 / 0x253`, `+0x52C / 0x254`, `+0x530 / 0x255`. |
| IIO 1 IOU2, IOU0, IOU1 | IntelSetup `+0x535 / 0x268`, `+0x52D / 0x269`, `+0x531 / 0x26A`. Present in both stock schemas and outside the T5810 curated controls. |

**Identity.** T7810 `PlatformInfo` has the same executable and data sections as T5810. The board HOB byte `+0x5E` is initialized to **7** at RVA `0x72C`. The successful probe also returns **7** at `0x531`. Code 7 is shared by these builds and the 7/8 branch is a common policy path. The stock SMBIOS template in `DAF4BF89-CE71-4917-B522-C89D32FBC59F`, RAW section `AB56DC60-0057-11DA-A8DB-000102EEE626`, starts Type 1 at `+0x34` and Type 2 at `+0xD3`. Both template records use manufacturer `Dell Inc.` and product `Dell Precision Tower 7810` after trimming padding. Live Type 2 fields can be populated from board data. Gate on exact live Type 1 vendor/model plus the matching board profile, variable GUIDs and lengths. Treat Type 2 as corroboration and CPU topology as a capability check.

**Cold boot.** `PlatformCpuPolicy`, `PpmInitialize` and `OcInit` have byte-identical executable sections for the pertinent paths. `PlatformCpuPolicy:0xAE1` reads `+0x1271`. `PpmInitialize:0x504` uses MP Services to execute `0x4CC` on APs and calls it locally on the BSP. `0x4CC` keys the register table by `WhoAmI` and calls `0x180C`, which tests policy byte `+5` on the applicable Haswell/Broadwell paths before setting `MSR 0x194[20]`. Thus a single policy byte reaches logical processors on both populated sockets. The matching PEI `OcInit` gate supports leaving `+0x14B3` at zero. The matched paths need zero PEI patches. `UncoreInitPeim` is a different build and has not been exhaustively ruled out as an alternate writer. Confirm `0x194[20]` across both sockets before and after ExitPmAuth before enabling native tuning.

**S3.** `S3Resume` is IA32 (PE machine `0x014C`) and matches T5810 in `.text`, `ACPI_S3_` and `.data`. At virtual address `0xFFE18A42`, the interpreter dispatch table sends opcode `0x08` to `0xFFE1908B` and `0x09` to `0xFFE190AC`. The latter consumes its longer record and jumps to the common call at `0xFFE1909C`, which passes zero and the firmware-supplied argument to a 32-bit entry pointer. The record Context is ignored. T5810's IA32 `DISPATCH` ABI carries over.

Stock package replay uses two mechanisms. `PpmInitialize:0x4CC` captures per-logical-CPU records, including `0x610`, `0x1FC`, `0x601` and conditional `0x194`, via `0x1438 → 0x1314` into 24-byte records under the processor index. Separately, `0xBB8` walks the populated-socket bitmap and calls `0x28B8` with each socket index, including 1 when present. The CPU CSR interface resolves per-socket `0x0A0040E8/0x0A0040EC` to the package RAPL mirror addresses and `0x2BF4` emits 32-bit MEM_WRITE records. The frozen T5810 driver's fixed bus `0xFF` address is insufficient for that second socket. The stock table producer establishes intended coverage. CPU/AP replay ordering, the resolved Socket 1 MMIO address on this machine, microcode revision after S3 and a safe AP execution context for custom FIVR/TBU replay remain physical gates.

## PCIe, EC and handoff

**Slots.** [The six-slot map](pcie-slots.csv) is based on `SmbiosBoard` and the identical 179,489-byte DSDT, cross-checked against Dell's connector descriptions. `SmbiosBoard:0x528–0x557` reads two IIO bus entries, spaced `0x54` apart from policy offset `+0xF54`, with `0xFF` for absent IIOs. Each of the six external connector paths then uses the **first** entry. Slots 1, 2 and 4 are IIO 0, and Slots 3, 5 and 6 are on the PCH. None of the six are assigned to IIO 1 by stock enumeration. PCI1 and Socket 1 IFR controls exist for the second IIO; do not assign them chassis slot labels. The Type 9 template records at RAW `+0x41B` match T5810 and publish downstream buses after patching. Slot 6 follows a second bridge to PCI device 2. Treat the observed primary bus and all split sibling functions as runtime topology. [Dell T7810 Owner's Manual, p. 33](https://downloads.dell.com/topicspdf/precision-t7810-workstation_owners-manual_en-us.pdf#page=33)

**Bifurcation.** `IioInit` differs in three code bytes, each changing an immediate from `0x617` to `0x618` at `0xC48F, 0xCBD5, 0x11445`. Its discovery tables at `0x1C4F0–0x1C6xx` and 7/8 policy path are unchanged. `BifurcationData` is version 2 and `0xA2A` bytes. The board path consumes the three current split values at `+0x57/+0xCD/+0x1B9` for Slots 1/2/4. The supported lists are `[0,1]`, `[0,4]`, `[0,4]` with `0xFE` terminators and failsafes 1/4/4. Display saved requests independently from detected topology. The Slot 1 list means x4+x4 or x8, and the x16 lists mean four-way x4 or x16. Intermediate x16 splits appear in IFR. The stock discovery lists omit them.

**EC.** `PwsEcDxe` is byte-identical, so the no-`This` ABI and temperature/fan categories carry over. `DellAdvSysMgmtConfigDxe:0x35C/0x371` publishes counts **10** and **6**. Its temperature table at `0x8F0` uses stride `0x22`; the fan table at `0xA50` uses stride `0x25`. T7810 adds CPU 2 PECI at index 1, shifts the existing ambient-through-graphics indices by one, and adds CPU Fan 2 at EC index 1. The six fan tachometer indices are `0,1,2,3,4,6`. Memory, HDD and PCIe labels and fan associations are in [ec-telemetry.csv](ec-telemetry.csv). Sensor association bytes are inventory metadata. Poll the selected channel with the matching read-only ABI and handle an absent CPU or sensor. No SKU voltage-probe inventory was established.

**NVMe and F2.** Stock `Nvme`, `NvmeInt13` and `NvmeSmm` executable and data sections match T5810. AMI binding version is `0x01` at `Nvme:0x44F8`; `SetupPrep:0xDA2E–0xDA3E` checks the same private controller GUID `AFA4CF3F-AF71-4C30-A4FB-2910E771F9B0`, now at `0x158B0`. The legacy and SMM dependency remains. Retain stock modules and default to AMI. `AMITSE`, `DellHotKeyHandlerDxe` and `Bds` retain matching executable and data sections. `AMI_POST_MANAGER_PROTOCOL` `8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF` occurs at `AMITSE:0x48AD0`. The T5810 F2 hook ABI is a static match. Verify dispatch order, stock Setup fallback, AMI Setup inventory with EDK2 ownership, and ePSA on hardware.

## Port recommendation

Use a shared C612 stack in new directories with a required `--board t5810|t7810` build selection and a board profile. The common profile schema can describe the verified stock offsets. Generate per-board slot, EC, FV and model data. Give the T7810 config/watchdog and GUI/driver policy identities distinct GUIDs so a T5810 payload cannot arm T7810 hardware policy. ConfigLib validates the selected identity and store schemas before writes; ModInitDxe owns the watchdog and publishes a boot-latched policy; the GUI validates identity before offering edits; NvmExpressDxe checks a matching policy and declines before its first protocol open if the result is absent, invalid, late, legacy or in Safe Mode. Keep Shift+F2/F1 and stock fallback, with the same two-prior-failures watchdog threshold.

| File | Required port work |
|---|---|
| `OcEngine.c` | Build package/core topology from MP Services, validate each populated package's capabilities and locks, program one representative for verified package-scoped controls and each required CPU for core-scoped controls. Resolve per-socket PCU addresses, bounds and results independently. Preflight all targets and handle partial failure. |
| `Tbu.c` | Validate CPUID, archetype, revision and C-state preconditions across all participating CPUs. Track per-CPU results; cover APs on both sockets for stock microcode fallback and treat partial results as a failed activation. Keep early stock microcode in the first port. Defer WithTBU until mixed/partial topology, cold recovery and S3 are verified. |
| `S3Replay.c` | Use native MEM_WRITE for each resolved PCU mirror and preserve IA32 `DISPATCH` for code executing in its verified context. A single boot-script thunk runs on the executing CPU. Establish a topology-aware AP restore path before emitting per-package FIVR/TBU replay. Keep it disabled until reset and resume ordering are verified. |
| `SlotMap.c` | Retain the six connector labels and map their live IIO 0/PCH roots, bridge ancestry, Type 9 downstream bus and split siblings. Provide a distinct internal IIO 1 view. Drive ReBAR through actual enumerated root/endpoint paths and verify both bus windows and pre-PCI dispatch. |
| `Telemetry.c` | Use the ten/six T7810 descriptor profile and per-package CPU readings. Keep a separate mapping of rows to sparse EC channels. Handle a one-CPU T7810 and missing sensor results. |

Phase 0 stops at this audit. The [verification notes](Verification.md) record remaining evidence and the review gate.
