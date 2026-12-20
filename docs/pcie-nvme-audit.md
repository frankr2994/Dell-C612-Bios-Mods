# Precision T5810 A34 PCIe slots and NVMe driver audit

2026-12-20 · Local static analysis · Review before implementation

## Decision

- **Use physical slot labels.** CPU ports 1, 2 and 3 feed **Slots 1, 2 and 4**. Slot 3 is on the PCH. Join live devices to upstream bridges, including sibling functions after a split.
- **Keep requested and effective bifurcation separate.** Dell's default DXE path substitutes its own `BifurcationData` for all three CPU slot choices. Its discovery lists include Slot 1 x4+x4 and four-way x4 on Slots 2 and 4. They omit the intermediate x16 splits. A saved `IntelSetup` value alone cannot guarantee a split.
- **A gated EDK2 driver is a viable UEFI-only experiment.** The stock AMI binding is version `0x01`. EDK2 already supplies `0x10`. Keep stock as the default and fallback. Dell Setup has a private dependency, and the AMI legacy/SMM handoff would be lost on controllers owned by EDK2. No transparent full-stack replacement is established.

### Scope and notation

Read the [FFS inventory](../build/phase0-A34-v01/modules.csv), [question index](../build/phase0-A34-v01/IFR-questions.csv), extracted IFR, DSDT, PE images, Type 9 templates, local EDK2 source and the QEMU firmware used by the project. All addresses below are hexadecimal unless stated. Code and data references are RVAs within the named PE, FV offsets include the FV header, IFR locations are FFS-body offsets, and DSDT references are decimal source lines. B:D.F is segment 0. Slot colors and physical descriptions follow the requested chassis labels. This report contains no images, decompilations or machine data. No build, firmware execution, OVMF run or hardware observation was performed.

## 1. Physical slots

| Slot | Upstream root B:D.F | Root / group | SMBIOS board read RVA | IIO 0 `IntelSetup` byte / QID |
|---|---|---|---|---|
| 1 · x8 | `00:01.0` and split `.1` | 1A/B · IOU2 | `5E2` | `+534 / 253` |
| 2 · blue x16 | `00:02.0` through `.3` | 2A–D · IOU0 | `5CF` | `+52C / 254` |
| 3 · x1 | `00:1C.2` | PCH RP03 | `5BC` | none |
| 4 · x16 | `00:03.0` through `.3` | 3A–D · IOU1 | `5A9` | `+530 / 255` |
| 5 · x4 | `00:1C.4` | PCH RP05 | `596` | none |
| 6 · PCI | `00:1C.1` → secondary `bb:00.0` bridge → `cc:02.0` | PCH RP02 → PCI bridge | `579, 586, 61B` | none |

The first function is the primary bridge. The ranges describe possible root functions. Active functions depend on configuration. `bb` and `cc` are assigned at enumeration and can change.

### Independent evidence

1. **Type 9 record order.** `Smbios:3AE5–3B13` requests a RAW section from Main FV file #329 `DAF4BF89-CE71-4917-B522-C89D32FBC59F` at `+8BAB78`. Its inner section `AB56DC60-0057-11DA-A8DB-000102EEE626` body `+41B` (FV `+8BAFC8`) starts a set of six records. The records at stride `18` have length `11`, handles `001F..0024`, designations Slot1 through Slot6, slot IDs 1–6, and width codes `0B,0D,08,0D,0A,05`. The last record has DevFn `10` for device 2 function 0. The first five have DevFn zero.
2. **Type 9 runtime patch.** `SmbiosBoard` (`CEF68C66-06AB-4FB3-A3ED-5FFA885B5725`) obtains the active bus at `51D–52F` and loops six times at `549–64C`. ECAM displacements `08019,10019,E2019,18019,E4019,E1019` decode as `(device << 15) + (function << 12) + 19`. The last path follows a second secondary-bus byte at `+19`. The presence check reads Vendor ID at device 0, or device 2 for PCI. It records usage 2 for unknown, 3 for available or 4 for in use. `652–679` publishes six usage bytes followed by six bus bytes in `SLOTS DATA` under `E380280C-4C35-4AA3-B961-7AE489A2B926`. `Smbios` (`B13EDD38-684C-41ED-A305-D7B7E32497DF`) reads at `19A2–19B5`, finds successive Type 9s at `19F6–19F9` and patches `+07` and `+0F` at `1A14,1A21`. **The recorded bus is downstream.** A single Type 9 can miss devices behind split siblings or a switch.
3. **ACPI.** `DSDT.dsl` lines 5630–5646 give `PCI0._BBN=0` and the root `_PRT`. `BR1A/B, BR2A–D, BR3A–D` have `_ADR` at 8671, 9310, 9949, 10588, 11227, 11866, 12505, 13144, 13783, 14422 respectively. High word is device, low word is function. Their `_PRT` methods select `AG1C/PG1C` through `AG25/PG25` (9292–15050). The child `_SUN` calls `SNUM` which reads `PSNM`, PCI configuration `+A4[31:19]` (8720–8729, 9153–9165). This is a live field. IRQ routing does not supply a slot number. RP02 and child `BR6F` are at 7666–7742 (`AG0F/PG0F`), RP03 at 7746–7822 (`AG10/PG10`). RP05 appears later at 15099–15175 with `_ADR=001C0004` and `AG70/PG70`.
4. **Board data.** `PlatformInfo` (`34CC6167-7AE7-403E-8AB2-23837F398A30`) selects board code 7 at `724–745` with the successful probe also returning 7 at `531`. HOB `1E2ACC41-E26A-483D-AFC7-A056C34E087B` byte `+5E` reaches policy `+D13` in `UncoreInitPeim` at `5E2D–5E42` and `IioInit` at `144E9–1450C`. The PEI 7/8 branch (`6193–61A6,6608–66CA`) assigns slot IDs 1, 2, 4 at `+38,+3C,+44`. For split code zero it also assigns decimal 11, 21–23, 41–43 to sibling functions. DXE mirrors this at `13690–13796`. Treat sibling IDs as parts of the same connector.

### Bifurcation bytes and phase selection

Both `IntelSetup` (length `165E`, store 1) and `Setup` (length `3F1`, store 2) use `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Validate lengths and use the explicit one-byte options. `Platform` (`ABBCE13D-E25A-4D9F-A1F9-2F7710786892`), form `76`, identifies socket 0.

| Slot | IFR | Byte | Options from IFR | Policy byte | Port index |
|---|---|---|---|---|---|
| 1 | `1AC7C` | `534` | `00` x4+x4, `01` x8, `FF` Auto | `250` | 1–2 |
| 2 | `1ACA4` | `52C` | `00` x4+x4+x4+x4, `01` x4+x4+x8, `02` x8+x4+x4, `03` x8+x8, `04` x16, `FF` Auto | `248` | 3–6 |
| 4 | `1ACE1` | `530` | same as Slot 2 | `24C` | 7–10 decimal |

All three default to Auto in IFR. The next three bytes of each array belong to other sockets. **Asymmetric split caveat** — PEI width lookup at `8C2E8/8C2EC` (used at `465–4F8`) and DXE `1877C/1C470` (used by `3AA8`) describe code 1 as function widths `8,0,4,4` and code 2 as `4,4,8,0`. The IFR lists the groups in the opposite order. The width tables give `8,0,8,0` for code 3. Preserve the IFR encoding, and avoid promising a particular adapter connector order without lane validation.

#### What PEI actually does

`UncoreInitPeim` (`D71C8BA4-4AF2-4D0D-B1BA-F2409F0C20D3`, IA32 image base `FFE67188`) contains the early path. `IioInit` (`63809859-F029-41C3-9F34-EEEB9EA787A5`) is **DXE**.

- **Phase matters.** `IntelSetup+1605` (QID `21D`, IFR `1A501`) selects post-chipset init by default (0) or before memory init (1). `6E84E–6E876` and `705CD–705E8` set state `+21CC3` only for a nonzero request and nonzero CPU selector `+21F34`. The CPU classifier at `77B2–77F1` maps `306F` to 0 and `406F` to 2. Thus the early route is excluded by this test for Haswell-EP and conditional on Broadwell-EP. `7E1D–7E26,12A13–12A64` also test boot state, this flag (IIO base `+20F23`, field `+DA0`), and socket presence. Do not change the phase as a workaround.
- **Early route.** `128E7` calls board setup, port map, Setup copy and board policy (`1290E,129FE,12A08`). `5E85–5E9C` copies eleven 8-byte entries from `87BB8` to `+DA3`. Device and function occupy the first two bytes. Index 0 is DMI. `IioInit` copies the same map from `17590` at `43D–473`.
- **Value flow.** `5FA5 → 70D6–7111` reads `IntelSetup`. On success `607B–60A0` copies `E5E` bytes from `+2E3`, then `C7D` bytes starting one byte into that copy. Hence policy offset = store offset minus `2E4`. The 7/8 branch sets slot metadata and calls the function-mask helper `6D7D` via `64FB–653D`. Code zero enables 1B metadata, code one masks it. No forced substitution of these three explicit bytes or SMBus selector was found in this branch. GPIO logic at `6878–68BC` belongs to a different board branch.
- **Programming.** `12A64 → 11BE → 11E2 → 4FF` loads the three policy bytes at `5B2,5C7,5E3`. The word writes to the primary root ports at config `+190` use `(old & FFF8) OR (value OR 08)` at `6BD,73A,7B2` via `59B1`. The port 2 write skips CPU signature `5066` at `6C2`. This traces explicit values, including zero for Slot 1, only when this early path runs.

#### Why a manual setting can disappear

`IioInit` reads the phase flag from the `7FF396A1-EE7D-431E-BA53-8FCA127C44C0` HOB at `+1566` (`145EF–145F6`), and initializes its auto flag at `3BD` to 1. It reads `IntelSetup` (`4FD → 12DCC → 14844`, copy `12ECD–12F06`), then calls `13084` at `508`.

1. `130F5–1312D` gets or initializes `BifurcationData` under the same stock variable GUID. The reader `38FC` checks length `A2A` and version 2 at byte zero. The default builder `34E0` writes attributes 3 at `38B2–38C7`. Socket 0 uses `3B`-byte records with B/D/F at `1 + index × 3B`, failsafe at record base `+18`, current `+1C`, calculated `+20`, supported values `+24` (DWORDs, `FE` terminator). Mode is at `+A26`. Treat this as firmware-owned state.
2. The board check `13180–1319C` routes 7/8 to `13629`. Success copies current values from variable offsets `57, CD, 1B9` to `+250,+248,+24C` at `1364B,13660,13682` **without testing for Auto**. The failure branch forces the two x16 groups to 4 at `13668,1368A` and leaves the x8 byte alone. The index table at `1C4F0` gives IOU0/1/2 first indices 3/7/1. Pointers `1C5B0` select lists `1C520,1C530,1C540` containing respectively `[0,4], [0,4], [0,1]`. Defaults choose the minimum for discovery (`3759–37F8`). Failsafes at `1C610` are 4, 4, 1.
3. For phase flag zero, `6CB–6D7 → 3F04 → 3F97 → 3C64` programs `+190` from the substituted values at `3DF1,3E6C,3EDD` via `96FD`. The write helper also attempts an S3 script record (`9716 → 148CC`, S3 Save State `E857CAF6-C046-45DC-BE3F-EE0765FBA887`). The phase-one path skips that DXE programming call, though DXE policy bookkeeping and reset checks still run.
4. Presence and training feed discovery. `1C640` holds 11-byte rows. GPIO selectors at row `+9` are `11,01,07` for Slots 1, 2, 4 respectively. `4004–406C` samples those bits at I/O `50C` into `+A`. `40EB–4119` reads link status `+A2[9:4]`. `1768` evaluates devices and widths. `1941` obtains endpoint information. At `1A73–1AD7` a trained group without an identified endpoint takes full width. For exactly one device, `F94–FE0` in helper `D4C` selects splitting for maximum x4 class 01 subclass 06 or 08 (SATA or NVMe). Multiple detected devices also qualify. The decision then reads `+190[2:0]` at `1B72–1B82`, calculates splits and checks the supported list at `1CDF–1D46`. An unsupported change selects failsafe. No SMBus-based selection was established here.
5. `6DC → 2E5C` checks for changes. Modes 1/2/3/4 are discovery/reboot/failsafe/final. `2FEF,300D,3052` call discovery, final inventory and change detection. `2A4C–2A72` checks for device changes and `2BA4–2BFA` tests presence with zero trained width. `30B7` saves the variable and `319E` can request warm reset, subject to a first-boot check at `315F–3174`. `13FF8` updates other fields in a fresh `IntelSetup` copy (`14029–140BD`). The three stored requests can therefore differ from active topology.

**Verdict for all three slots** — PEI can consume explicit settings under the early gate. Stock post-chipset training can supersede all three. Slot 1 x4+x4 is a recognized discovery result. Forcing it persistently, or forcing x8+x8 on a long slot, is unproven. Preserve stock discovery until cold boot, reset, card change and S3 captures agree.

### Related controls and live labels

All fields below are bytes. Socket 0 form titles explicitly name D:F and port. DMI occupies index 0 (`+808` for speed). Each pair is `offset/QID` in `IntelSetup`.

| Slot / port | Form | Link speed | Hot Plug Capable | ASPM | HotPlug ACPI |
|---|---|---|---|---|---|
| 1 / 1A | 54 | 809/320 | 3F7/31E | 575/327 | A9D/336 |
| 1 / 1B | 55 | 80A/34E | 3F8/34C | 576/355 | A9E/364 |
| 2 / 2A | 56 | 80B/37C | 3F9/37A | 577/383 | A9F/392 |
| 2 / 2B | 57 | 80C/3AA | 3FA/3A8 | 578/3B1 | AA0/3C0 |
| 2 / 2C | 58 | 80D/3D8 | 3FB/3D6 | 579/3DF | AA1/3EE |
| 2 / 2D | 59 | 80E/406 | 3FC/404 | 57A/40D | AA2/41C |
| 4 / 3A | 5A | 80F/434 | 3FD/432 | 57B/43B | AA3/44A |
| 4 / 3B | 5B | 810/46F | 3FE/46D | 57C/476 | AA4/485 |
| 4 / 3C | 5C | 811/49D | 3FF/49B | 57D/4A4 | AA5/4B3 |
| 4 / 3D | 5D | 812/4CB | 400/4C9 | 57E/4D2 | AA6/4E1 |

- CPU IFR speed 0/1/2/3 means Auto/Gen1/Gen2/Gen3. ASPM 7/0/2 means Auto/disabled/L1. Hot plug and ACPI mode use 0/1 for off/on. Global ASPM `544/250` offers 0 or 2. Global hot plug `F47/21F` offers disabled/enabled/auto/manual (0–3), ACPI `F48/220` disabled/enabled/per-port (0–2).
- **Global override.** After a successful `Setup` read at `IioInit:5A7`, loops `5AF–5F6` copy `Setup+5E` to policy `+290+i` and `Setup+5F` to `+524+i` for indices 1 through 43 decimal. Consumers include `1023C,10288,1031E,103CB,1043C,107E4`. `SetupPrep` IFR `1B802/1B851` (QIDs `8C/8D`, repeated at `206/207`) uses ASPM Auto **4**, disabled 0, L1 2 and speed Auto **3**, Gen1 1, Gen2 2, Gen3 **0**. The two stores have different labels for the same raw values. No translation occurs in these loops. Treat per-port values as requested policy only.
- PCH RP03 / RP05 / RP02 have speed `22E/12B, 230/157, 22D/115` (Auto/Gen1/Gen2), ASPM `1C6/11F, 1C8/14B, 1C5/109` (0 disabled, 3 L0s+L1), hot plug `226/12A, 228/156, 225/114`. Global PCH ASPM is `285/E1`. The RP02 settings concern the PCI bridge uplink. `ACS Control` at `161F/2AB` (IFR `1B941`, VT-d form `51`) is global and defaults enabled. No per-slot ACS switch was found. A hot-plug question alone cannot establish connector power control or safe removal.
- **Recommended display.** Show configured split separately from detected root functions, negotiated speed/width and endpoint B:D.F. Enumerate PCI I/O handles, correlate their device paths with the first upstream root on the validated board, and follow secondary/subordinate bus ranges through bridges. Read PCIe capability `+12` Link Status (speed bits 3–0 and width 9–4) and check Slot Implemented before using `+14` Slot Capabilities. Use Type 9 as corroboration. Unknown topology, missing data and a confirmed empty slot should remain distinct. Keep per-port overrides read-only pending validation.

## 2. A34 NVMe stack

### Inventory and binding

All three named NVMe FFS files reside in Main DXE `5C60F367-A505-419A-859E-2A4FF6CA6FE5`. Dell DXE `BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2` contains the PSA consumer. No standalone EDK2 `NvmExpressDxe` file or matching EDK2 file GUID was found in either FV.

| File | FFS GUID | FV offset | Size (bytes) | Entry RVA | DriverBinding.Version |
|---|---|---|---:|---|---|
| #203 Nvme | `634E8DB5-C432-43BE-A653-9CA2922CC458` | `4B6E50` | 18,811 | `2C0` | `00000001` |
| #84 NvmeInt13 | `C9A6DE36-FDFF-4FAF-8343-85D9E3470F43` | `2B7DE0` | 2,151 | `2A0` | N/A, legacy service |
| #239 NvmeSmm | `E5E2C9D9-5BF5-497E-8860-94F81A09ADE0` | `569B28` | 8,979 | `2C0` | N/A, SMM handlers |

`Nvme:352–36E` publishes Driver Binding (`18A031AB-B443-4D1A-A5C0-0C09261E9F71`) at `44E0`. Supported/Start/Stop are `37C/408/89C`, version DWORD `44F8`. The FFS version string is a separate field. `3DE–3F1` matches PCI class/subclass/interface `01/08/02`. Start opens PCI I/O by driver at `446–45D`. The entry itself checks platform config `+F8044` and can initialize `+F8040/+F8044` at `2F6–324` before arbitration. Keeping AMI installed retains those entry effects.

DEPEX for `Nvme` requires `13A3F0F6-264A-3EF0-F2E0-DEC512342F34`. `NvmeInt13` additionally requires `DB9A1E3D-45CB-4ABB-853B-E5387FDB2E2D` and `8E008510-9BB1-457D-9F70-897ABA865DB9`. `NvmeSmm` requires the common GUID plus `F4CCBFB7-F6E0-47FD-9DD4-10A8F150C191`, `18A3C6DC-5EEA-48C8-A1C1-B53389F98999` and `C2702B74-800C-4131-8746-8FB5B89CE4AC`.

### Dependencies and visible effects

Compared GUID literals across 499 PE bodies in the two DXE volumes and PEI `61C0F511-A691-4F54-974F-B9A42172CE53`, checked volume-level occurrences and followed call sites. A negative scan cannot exclude constructed GUIDs, callbacks or implicit assumptions.

| Consumer | Evidence in A34 | Consequence if EDK2 owns a controller |
|---|---|---|
| Dell Setup | `Nvme:488 → EEC`, `1668–167A` install private controller interface `AFA4CF3F-AF71-4C30-A4FB-2910E771F9B0` (literal `4420`). `SetupPrep` (`899407D7-99FE-43D8-9A21-79EC328CAC21`, literal `15870`) enumerates PCI I/O at `D9B2–D9C9`, checks that GUID at `DA2E–DA35` and skips to `DC2E` on error. Success leads to component name and location queries at `DAFC,DB9A`. | Expect the stock NVMe inventory path to skip that device. Do not fabricate the private interface. Its role is proven, its vendor symbol name is inferred. |
| AMITSE and Bds | `AMITSE` is #320 `B1DA0ADF-4F77-4070-A88E-BFFE1C60529A`. Neither it nor `Bds` (`8F4B8F82-9B91-4028-86E6-F4DB7D4C1DFF`) has the private GUID. `Bds` references Block I/O at `3164,3633,3BF9,3CD9,3D01` and Disk Info at `44FC`. | Standard UEFI storage discovery is plausible. AMITSE can still display fewer entries through SetupPrep. Test existing Boot#### paths and new entries. |
| PSA | `PsaDxe` (`BC664EF6-4C70-4FE4-B336-83E2FC47B697`) references standard Pass Thru at `B2898`, enumerates at `6A1C5–6A1D1` and checks Mode and GetNextNamespace at `6A209,6A212`. No private controller GUID found. | EDK2 provides that surface. Test namespace iteration, Identify and diagnostic behavior separately. |
| Legacy and SMM | `NvmeInt13:381–3AC` publishes `D4E79DAE-AAFC-4382-9540-3E3FA42D4255` with callback `3B8`. `Nvme:1E61 → 1FAC` checks 512-byte media at `1FC9`, locates it at `1FE8–1FF1` and calls it at `2205`. `1F0F–1F8B` uses SMM Communication `C68ED8E2-9DC6-4CBD-9D94-DB65ACC5C332` with message GUID `EC2BD1FD-E3B0-429B-ADDF-9657935A3684`. `NvmeSmm:BC6–BD9,C18–C26` registers SW SMI `42` and the matching handler `860`. | EDK2 has neither AMI handoff. Preserve stock ownership for legacy/CSM and unclassified boot modes. Retaining the service files alone cannot provide INT 13h for EDK2-owned namespaces. |

Both stacks provide the following standard interfaces.

- Controller Pass Thru `52C78312-8EDC-4233-98F2-1A1AA5E388A5`. AMI checks at `711–721`, sets methods `29AC,2DE0,2E58,2F68` and installs at `836`. The additional AMI GUID `4B215191-9A25-43FD-86B5-74E7AF723315` (`68E–6F0`) appeared only in `Nvme`.
- Namespace Device Path `09576E91-6D3F-11D2-8E39-00A0C969723B`, Block I/O `964E5B21-6459-11D2-8E39-00A0C969723B` and Disk Info `D432A67F-14DC-484B-B3BB-3F0291849327` at `1D8C–1DAF`. AMI builds a 16-byte messaging node type `03`, subtype `17`, NSID at `+4`, eight-byte identifier at `+8` (`1AC2,1CFD–1D25`). EDK2 `NvmExpressPassthru.c:1174–1202` uses NSID and EUI-64. Compare full paths across reboots, including drives with zero EUI-64.
- In local `edk2-stable202611`, `MdeModulePkg/Bus/Pci/NvmExpressDxe/NvmExpress.c:250–265,1124–1136` covers child protocols including Block I/O 2 and parent Pass Thru. `NvmExpressHci.c:1117–1122` warns if Reset Notification (`9DA34AE0-EAF9-4BBF-8EC3-FD60226C44BE`) is absent. No matching literal was found in the three volumes. Verify shutdown/reset behavior on A34.

### Coexistence without deletion

**Conditional yes for UEFI boot.** Local `NvmExpressDxe.inf` uses file GUID `5BE3BDF4-53CF-46A3-A6A9-73C34A6E5EE3`. `NvmExpress.c:16–23,1486–1508` supplies version `10` and registers the binding. The separate supported EFI version `00020028` is unrelated to precedence.

- Stock `DxeCore` (`D6A2CB7F-6A18-4E2F-B43B-9920A733700A`) collects explicit and override choices first (`A05A`, platform `A075`, family `A0E7`, bus-specific `A150`). Only the remaining candidates are sorted by descending unsigned `Version` at `A24C–A2A8` (field `+18`). `A2D4` calls Supported, skips errors at `A2DA`, then calls Start at `A2ED`. Local EDK2 `MdeModulePkg/Core/Dxe/Hand/DriverSupport.c:472–618` agrees. An option ROM, explicit choice or earlier binding may win. Version never evicts a current owner.
- Put one uniquely identified candidate in Dell DXE only. Both bindings and the boot decision must be available before the first relevant ConnectController. Verify timing against `PciBus` (`3C1DE39F-D207-408A-AACC-731CFB7F1DD7`) and Bds. FV order alone gives no guarantee. Keep Main contents and all AMI files unchanged.
- Default off. Check a single boot-latched decision **before** the first protocol open in `Supported()` (`NvmExpress.c:792–866`). Require validated T5810 identity, explicit UEFI-only enable in a versioned CRC-valid `T5810ModConfig` (`5810C612-A340-4B2E-9158-10D311C61201`), and an affirmative watchdog result. Return `EFI_UNSUPPORTED` on disabled, invalid, missing, late, recovered-default or Safe Mode state. Preserve class and remaining-device-path checks. Use the watchdog's decision for this boot, including two prior failures, so a pre-increment and post-increment count cannot be confused. See [ModInitMain.c](../build/p4v4/DxePkg/ModInitMain.c) lines 221–299. Never change ownership halfway through boot.
- A clean decline allows AMI to be tried automatically. A partial Start failure requires rollback of opens, children, allocations and controller state. A hang needs recovery on a later boot. Keep the stock fallback independent of the added driver. Validate OS handoff and resumed operation before any recommendation.

**Space.** [p5v5 checkpoint](../handoff.md) leaves 1,574,048 B Dell and 1,278,848 B parent free. The project QEMU x86-64 OVMF code image contains an existing same-GUID FFS at decompressed stream `+2DA878`. Its PE is 53,248 B and the FFS 53,322 B. In-memory LZMA-alone compression gave 18,796 B and 18,830 B respectively. Use roughly **19 KiB** as a proxy and reserve **32 KiB** compressed for planning (2.08% of Dell free space). Allow for raw FFS growth inside the FV, parent compression, alignment, gate code and library differences. The proxy is a different build. Measure both volumes after any future authorized pack.

## 3. Proposed offline verification

This is a test plan only. Use fresh fixtures and scratch flash variables outside frozen iterations.

1. **Topology fixtures.** Feed the GUI mock six synthetic Type 9 records and matching PCI handles. Cover empty and absent roots, bridge bus renumbering, x8 and x4+x4, four x4 endpoints, x8+x8 on A/C, both asymmetric layouts, a downstream switch, a populated sibling with empty A, conflicting slot numbers and Slot 6 device 2. Assert labels, B:D.F, speed, width, requested versus detected state and the three exact byte/QID round trips. A Q35 `pcie-root-port` with explicit slot/function and child `nvme` exercises real bridge walking. Use mock records for the full C612 map. Q35 cannot validate Dell wiring, GPIO or training.
2. **Ownership race.** The local `edk2-x86_64-code.fd` already has a version `10` binding (`B1E0`, referenced at `443A`). Use a distinct test file GUID and a test binding higher than both, e.g. `11`, or a controlled pair of version `01` and `10` in an isolated OVMF test image. Register both before connection. For a late-loaded harness use a separate disposable controller, verify it is unclaimed or disconnect its existing driver and children, then reconnect without specifying a preferred driver. Never disconnect the harness boot medium. A forced-driver connection does not test sorting.
3. **Boot evidence.** Attach a disposable GPT/FAT ESP with a known EFI payload via `-drive if=none,id=n0,format=raw,file=fixture.img -device nvme,drive=n0,serial=TEST0001`. Inspect PCI I/O `OpenProtocolInformation` for the unique `BY_DRIVER` agent, resolve its binding/image handle and file GUID, and record namespace children, path, Pass Thru Identify, Block I/O readback, ESP discovery and payload execution. Require one owner and one child per namespace, no duplicated paths and zero ASSERTs. Exercise Stop/reconnect and an existing boot option across owner changes. A successful boot by itself cannot identify the winner.
4. **Fallback matrix.** With identical topology, compare candidate enabled and healthy (candidate owns), disabled, invalid config, missing decision, wrong board, prior count ≥2, Safe Mode and legacy policy (fallback owns). Use a mock identity for the positive case and prove native Q35 denial separately. Reuse test pflash across two simulated failed boots and the recovery boot. Verify clean rejection before opens, rollback after a simulated Start error and no owner change until reboot. Include multiple controllers and a non-NVMe negative case.
5. **Limits.** OVMF can prove arbitration and fallback to its own driver or a test double. Actual AMI ownership, Dell Setup enumeration, PSA, CSM/SMM, S3 and physical split behavior need separate authorized T5810 verification. No implementation or ROM iteration is authorized by this audit.
