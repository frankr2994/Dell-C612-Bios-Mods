# Precision T5810 A34 | Offline Phase 1 Static Analysis Addendum

Read-only static analysis closing the four open Offline Phase 1 items from `handoff.md`. All evidence is derived solely from the extracted stock A34 PFS System BIOS modules, Ghidra decompilation (`build/p1v1/decomp/`), and disassembled stock DSDT (`build/p1v1/DSDT.dsl`). No firmware image was modified and no live hardware execution occurred.

---

## 1. Total DXE Dispatch Order (Dell DXE FV vs Main DXE FV, `PciBus`, `EndOfDxe`)

### Volume Hierarchy
Outer physical FV `4F1C52D3-D824-4D2A-A2F0-EC40C23C5916` (at BIOS `+0x150000`) holds two LZMA-compressed nested FVs:
1. **Dell DXE FV** (`BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2`, container `D099460A-8CC9-4B05-A5C3-24BCF51BBBCA`): 105 FFS modules, no APRIORI file, **1,775,000 aligned free bytes (1.69 MiB)**.
2. **Main DXE FV** (`5C60F367-A505-419A-859E-2A4FF6CA6FE5`, container `9E21FD93-9C72-4C15-8C4B-E77F1DB2D792`): 343 FFS modules, contains `DxeCore` (`D6A2CB7F-6A18-4E2F-B43B-9920A733700A`), a 9-entry DXE APRIORI list (`PcdDxe`, `FlashDriver`, `StatusCodeDxe`, `StatusCodeSmm`, `NVRAMDxe`, `S3NvramSave`, `CmosDxe`, `PrecisionDxeDriver`, `PrecisionSmmDriver`), and **984 aligned free bytes**.

### Proven Execution Sequence
1. **DXE Core & APRIORI:** `DxeCore` discovers all FVs exposed via HOBs/FirmwareVolume2 (both `BDB6C5ED` and `5C60F367`). `PcdDxe` (APRIORI entry 0) installs `gPcdProtocolGuid` (`13A3F0F6-264A-3EF0-F2E0-DEC512342F34`), which is the common DEPEX gate shared by both Dell DXE FV and Main DXE FV drivers.
2. **DXE Dispatch (`CoreDispatcher`):** `DxeCore` iterates all dispatchable DXE drivers across **both** `BDB6C5ED` and `5C60F367` until no further drivers can be dispatched.
   - `PciBus` (`3C1DE39F-D207-408A-AACC-731CFB7F1DD7`, Main DXE FV `#187`) has **no DEPEX** and implements `EFI_DRIVER_BINDING_PROTOCOL` (`18A031AB-B443-4D1A-A5C0-0C09261E9F71`). Its `EntryPoint()` only installs its Driver Binding interface during DXE dispatch; it does **not** enumerate PCI or size/allocate BARs yet.
3. **BDS Handoff (`EFI_BDS_ARCH_PROTOCOL.Entry`, `Bds` RVA `0x1F10`):** Invoked by `DxeCore` **only after** `CoreDispatcher()` finishes dispatching all DXE drivers from both FVs. `Bds` executes its 55-entry `BdsControlFlow` table (`PTR_FUN_0000D270`, names at `0xD430`):
   - **Step 2 (`0x1340` -> `0x12C4`):** `ConnectRootBridgeHandlesBeforeEndOfDxe` — locates `EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL` (`2F707EBB-4A1A-11D4-9A38-0090273FC14D`) handles and calls `gBS->ConnectController()`, which triggers **`PciBus::Start()`** (PCI enumeration and BAR allocation).
   - **Step 5 (`0x12C4`):** `ConnectRootBridgeHandles`.
   - **Step 18 (`0xA494`):** `DellConnectEverything`.
   - **Step 21 (`0x87B8`):** `SignalExitPmAuthProtocolEvent` — installs `D088A413-0A70-4217-BA55-9A3CB65C41B3` (which triggers `PpmInitialize`'s MSR `0x194` bit 20 OC-lock callback); `Bds` also references `EndOfDxe` (`02CE967A-DD7E-4FFC-9EE7-810CF0470880`).
   - **Step 51 (`0x1E74`):** `CallTheDispatcher`.
   - **Step 53 (`0x1ED8`):** `HandoffToTse`.
   - **Step 54 (`0x1FF4`):** `ReadBootOptionAndBoot`.

### Conclusion
A DXE driver placed in the **Dell DXE FV (`BDB6C5ED`, 1.69 MiB free)** with a standard DEPEX (e.g., `gPcdProtocolGuid` or `TRUE`, or registering a protocol-notify on `EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL`) **is guaranteed to execute before both `PciBus::Start()` (`ConnectRootBridgeHandlesBeforeEndOfDxe`) and `EndOfDxe` / `ExitPmAuth` (`SignalExitPmAuthProtocolEvent`)**. No Main DXE FV deletions are required to host future Phase 3/4 DXE drivers (such as a ReBAR pre-enumeration driver or custom setup hook).

---

## 2. Exact `F2` POST Routing (`DellHotKeyHandlerDxe`, `Bds`, `AMITSE`)

### Non-Participants Clarified
- `DellHotKeyHandlerDxe` (`BCBB3912-29FA-4B25-B619-3C0D739FEF51`) does **not** route POST `F2`. It copies an 8-byte Dell EC/SMM hotkey record from `973A0673-3AAA-479C-9746-DBD7DEAAA0B4` (used by `DellPolicyDxe`, `DellHotKeyHandlerSmm`, `DellMfgModeSmm`) and publishes `0C3593A4-A450-4311-857F-D2D34B03FB2B`.
- `DellBootLayerDxe` (`77F4F511-F391-44F9-9F60-C9DAB7A14020`) only publishes `55F488F0-4615-4311-A686-8BEC5924E7E6`, consumed solely by `BBSManagerDxe`.

### Proven `F2` / `F12` Call Chain
1. During DXE dispatch, **`AMITSE`** (`B1DA0ADF-4F77-4070-A88E-BFFE1C60529A`, RVA `0x130C`) installs:
   - `AMI_POST_MANAGER_PROTOCOL` (`8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF`, vtable `0x4B7E0`, `vtable[0]` = `0x02C50`).
   - `B9D4C360-BCFB-4F9B-9298-53C136982258` (vtable `0x4B1F8`).
2. At `BdsControlFlow` step 53 (`HandoffToTse`, `Bds` RVA `0x1ED8`), `Bds` locates `8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF` and calls `vtable[0]` (`AMITSE` `0x02C50`, `MainSetupLoop`).
3. `0x02C50` polls POST hotkeys via `FUN_0002CAAC`, which opens `EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL` (`DD9E7534-7762-4698-8C14-F58517A625AA`) on `gST->ConsoleInHandle` and calls `ReadKeyStrokeEx` (`vtable +0x08`):
   - **Plain `F2` (`ScanCode == 0x0C`, `UnicodeChar == 0`, no shift modifiers per `FUN_0002C108`):** sets **`DAT_0004E3E8 = 1` (`gEnterSetup`)**, which causes `0x02C50` to invoke `FUN_0002BBBC()` (stock Dell/AMITSE Setup).
   - **Plain `F12` (`ScanCode == 0x16`, no shift modifiers):** sets **`DAT_0004E418 = 0x1001`**, dispatched by `FUN_0002D34C` (`BootFlowManage`) through `BootFlow` table `0x49DA0` entry `[7]` (condition `4097`, callback `0x01B1C` = One-Time Boot Menu).
   - Programmatic overrides also work via the volatile UEFI variable `BootFlow` (`EF152FB4-7B2F-427D-BDB4-7E0A05826E64`).

### Cleanest Hook Point Preserving Stock Setup Fallback
No binary patch to `Bds` or `AMITSE` is required. A standalone DXE driver in the Dell DXE FV can register a protocol notification on `8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF` (and/or hook `SimpleTextInputEx->ReadKeyStrokeEx` on `gST->ConsoleInHandle` once `ConIn` is started):
- **Recommended mapping (zero stock breakage):** Intercept `AMI_POST_MANAGER_PROTOCOL.vtable[0]` / `ReadKeyStrokeEx` so plain `F2` enters the custom UI (or leave plain `F2` as stock Dell Setup and use a dedicated key like `F10`/`Del`), while a separate fallback key (e.g., `Shift+F2` or `F10`) clears shift modifiers and injects `SCAN_F2` (`0x0C`) into AMITSE so stock Dell Setup always remains reachable.
- Under two-failure safe mode, the driver skips hooking entirely, leaving stock `F2` -> AMITSE and `F12` -> Boot Menu 100% untouched.

---

## 3. `SCH5545` Super I/O & EC Sensor Architecture

### Chip & Bus Decode
- PEI module `ECE5048PeiInit` (FV 10 `#7`) programs PCH LPC (`00:1F.0` regs `0x80`/`0x82`/`0x84..0x90`) to decode SIO config ports `0x2E`/`0x2F` (enter `0x55`, exit `0xAA`) and LPC generic decode range `0x0A00` (length `0x40`).
- **Critical architectural finding:** The T5810's SMSC/Microchip `SCH5545`/`ECE5048` does **not** expose traditional legacy Super I/O bank-switched HWM ADC registers. Thermal sensors, fan tachometers, PWM curves, and voltage supervision are owned by the **SCH5545's internal 8051 Embedded Controller firmware** (the 229,376-byte `Embedded Controller` PFS payload).

### Two Distinct Host-to-SCH5545 Paths in A34
1. **LDN `0x0C` EMI (DASH/MCTP Management — NOT HWM):**
   - `DxeSioEmi` (RVA `0x4AC`) enters `0x2E`/`0x2F` config (`0x55`), selects LDN `0x0C`, reads **EMI Base** from `CR 0x67` (high) / `CR 0x66` (low), exits (`0xAA`), and publishes `3B63BCF5-4B92-4CF6-8E52-9C2B16882026`. EMI uses `emi_base+0` (Host-to-EC), `+1` (EC-to-Host), `+2` (16-bit indirect addr), `+4` (32-bit indirect data), and `+8` (status).
   - `SmscSch5545` (`SioDashSmsc5545Smm`, RVA `0x918`) reads LDN `0x0C` `CR 0x67:0x66` (EMI Base) and `CR 0x73:0x72` (host/DASH interrupt I/O base) for DASH/MCTP traffic.
2. **Desktop EC Command Mailbox `0x910`/`0x911` (`DellEcIo` — Used by `DxeHwm` & Thermal Drivers):**
   - `DellEcIoPeiDt`, `DellEcIoDxeDt`, `DellEcIoSmmDt`, and DSDT `OperationRegion (ECRT, SystemIO, 0x0910, 0x02)` talk to the EC over I/O index `0x910` / data `0x911`. Index `0x00` is the command/busy register (`0` = idle); indices `0x10..0x2F` are the 32-byte parameter/response buffer (`DellEcIoDxeDt` RVA `0x480`).
   - `DellEcIoDxeDt` installs **`A48E3FDC-F716-4F88-A236-CEF8403358AA`** (`DellEcIoProtocol`, method `+0x20` = `ExecuteCommand`) and switches to SMM dispatch once `DellEcIoProtectSmm` activates.
   - `DxeHwm` calls `DellEcIoProtocol +0x20` with command `0x10` (fan/thermal fault bitmask), `0x16` (fan/chassis presence queries), and `0x57` (DIMM population/ECC map to EC). `DellThermInfoConfigDxe` publishes `4093DA92-61D2-47EC-A0CA-0640433CEDB0` (consumed by `PwsEcSmm` for `CPU_TEMPERATURE`, `VIDEO_TEMPERATURE`, `CPU_THROTTLE`, `EC_FORCE_PSTATE`).

### Probe & Telemetry Strategy
- **CPU/Package thermals (directly verified):** Read architectural Haswell-EP/Broadwell-EP MSRs `0x1A2` (`MSR_TEMPERATURE_TARGET` TjMax), `0x19C` (`IA32_THERM_STATUS` core temp), and `0x1B1` (`IA32_PACKAGE_THERM_STATUS` package temp) under `#GP` protection.
- **SCH5545/EC read-only discovery in `T5810Probe.efi` v2:** Safely read PCH LPC `00:1F.0` decode registers (`0x80..0x93`), probe SIO `0x2E`/`0x2F` (`0x55` -> read `CR 0x20`/`0x21` chip ID/rev and LDN `0x00..0x0F` activate/BARs including LDN `0x0C` `CR 0x67:0x66` EMI base and `CR 0x73:0x72` secondary base -> `0xAA`), read passive EMI status (`emi_base+8`) and passive `0x910` index `0x00` status (no EC commands issued), and check `DxeSioEmi`, `DellEcIo`, and `DellThermInfoConfig` protocol presence. Live fan RPM / board thermistor EC command opcodes remain gated until first live hardware observation.

---

## 4. Large BAR / 64-bit MMIO Allocation & ReBAR Readiness

### End-to-End 64-bit MMIO Pipeline in A34
1. **PEI (`UncoreInitPeim`, lines 82654–82701):**
   - `IntelSetup +0xF75` (`MMIO High Size`, QID `0x1AD`, `StdDefaults = 0`): maps to **`256 GiB`** (`0x100`), with options `1 = 128 GiB`, `2 = 512 GiB`, `3 = 1024 GiB`.
   - `IntelSetup +0xF71` (`MMIOHBase`, QID `0x1AC`, `StdDefaults = 0`): encodes base in **4 GiB units** (`7 -> 0x100` [1 TiB, caps MMIOH size to 256 GiB], `6 -> 0x200` [2 TiB], `5 -> 0x400` [4 TiB], `4 -> 0xC00` [12 TiB], `3 -> 0x1000` [16 TiB], `2 -> 0x1800` [24 TiB], `1 -> 0x2800` [40 TiB / IFR label 48T], default `0 -> 0x300` [3 TiB = `0x0000_0300_0000_0000`]). All options sit well within Haswell-EP/Broadwell-EP's 46-bit (64 TiB) physical address space.
   - `IntelSetup +0x54` (`PCI 64-Bit Resource Allocation`, QID `0x10`) is **Enabled (`1`) by default** in `StdDefaults`.
2. **DXE Root Bridge (`PciRootBridge`, `FUN_00002AFC` & `FUN_00001118`):**
   - Reads **`Setup +0x2A`** (`Memory Map IO above 4GB`, QID `0x29C`, `StdDefaults = 0` **Disabled**) into `DAT_00006853`.
   - At lines 157–159: when `Setup +0x2A == 0`, `PciRootBridge` explicitly strips bit 1 (**`EFI_PCI_HOST_BRIDGE_MEM64_DECODE`**) from Host Bridge `AllocationAttributes`, forcing all BARs below 4 GiB.
   - When `Setup +0x2A == 1`, `PciRootBridge` preserves `EFI_PCI_HOST_BRIDGE_MEM64_DECODE`, sets root-bridge attribute `0x8000` (lines 201–203), and in `FUN_00001118` (lines 617–650) allocates 64-bit MMIO top-down from `0xFFFFFFFFFFFFFFFF` via `gDS->AllocateMemorySpace` with **no artificial 36-bit or 40-bit cap**.
   - Note: `Setup +0x70` (QID `0x2AD`, populated dynamically by `SetupPrep`) only controls Setup UI gray-out; `PciRootBridge` checks `Setup +0x2A` directly.
3. **ACPI (`AcpiPlatform`, lines 1101–1105 & 1346–1354):**
   - Copies the 64-bit `mmiohBase` (`+0xF72`) and `mmiohLimit` (`+0xF7A`) from the IIO UDS HOB (`*DAT_00014A30`) whenever `mmiohEnabled` (`+0xF51`) is nonzero, and patches the `PCI0._CRS` (`P0RS`) `FIX8` (`0x38584946`) QWordMemory descriptor (`0x8A`, len `0x2B`) with the full 64-bit `Min`, `Max`, and `Len = Max - Min + 1`.
4. **PCI Bus Driver (`PciBus`, Main DXE FV `#187`):**
   - Scans PCIe Extended Capabilities from `0x100` and recognizes `0x0010` (**SR-IOV**), but has **zero code paths for Extended Capability `0x0015` (Resizable BAR)**.

### Conclusion on ReBAR Patches
- **No `PciRootBridge` or ACPI DSDT patch is expected:** Stock A34 already provides a 256 GiB (up to 1 TiB) 64-bit MMIOH window in PEI, uncapped 64-bit GCD allocation in `PciRootBridge` when `Setup +0x2A = 1`, and automatic 64-bit `FIX8` QWordMemory patching in `AcpiPlatform` (still verify live `PCI0._CRS` and GCD map on physical T5810 hardware).
- **What IS required for ReBAR:** (1) Enable `Setup +0x2A = 1` (`Memory Map IO above 4GB`, keeping `IntelSetup +0x54 = 1`), and (2) add a standalone pre-`PciBus` DXE driver (e.g., `ReBarDxe`) in the **Dell DXE FV (`BDB6C5ED`)** — proven in Section 1 to dispatch before `Bds::ConnectRootBridgeHandlesBeforeEndOfDxe` invokes `PciBus::Start()` — to program PCIe ExtCap `0x0015` before `PciBus` probes BAR sizes.
