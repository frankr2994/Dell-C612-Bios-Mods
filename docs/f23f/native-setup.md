# GA-X99-UD4P F23f native BIOS menu plan

**Use Del → Peripherals → UD4P Advanced Settings.** The owner confirmed that the current **PCIe Slot Bifurcation & Status** entry appears under Peripherals on physical FullLab. Extend that entry with normal Setup submenus, drop-downs, help text, F10 Save & Exit and Discard Changes. Keep unavailable settings visible with a reason.

This is the design for the next mod. The [U2r2 build](../../build/c612-p1v10/README.md) corrects boot defaults only. It does **not** add the pages below. The [firmware findings](resource-trace.md) and [78-question field map](setup-map.csv) show which controls already exist and which need code.

## What the owner should see

The values here show the December 26 boot and proposed default choices. A dash means the firmware has yet to measure the value. Proposed names and page numbers are local to the UD4P formset.

```text
Peripherals
  UD4P Advanced Settings
    PCIe Slots & Storage       >  PCIE_3 x4x4    Storage UEFI Only
    Resizable BAR              >  RTX 2080 Ti    BAR1 256 MiB in Windows
    PCI Memory Windows         >  High base 56T  High size 1024G requested
    Xeon v3 Turbo Unlock       >  Unavailable    Installed CPU is v4
    Xeon v4 & Power            >  E5-2697A v4    Revision 0B000041 in Windows
    Diagnostics & Recovery     >  Last attempt   Restore UD4P defaults
```

Show the **pending choice**, **last saved value** and **observed result** separately. A requested 16 GiB BAR with a 256 MiB allocation must display both values and a failure reason. Never turn a saved flag into a green success indicator.

### PCIe Slots & Storage

Keep the current live device, link and slot display. Preserve the three existing question IDs and their backing fields. The [working storage configuration](dual-u2-boot.md) is the recovery baseline.

| Control | Choices or behavior |
|---|---|
| PCIE_1 / PCIE_4 and PCIE_2 | Keep the existing Auto, x16, x8x8, x8x4x4, x4x4x8 and x4x4x4x4 lists. Both are Auto on the test machine. |
| PCIE_3 | x4x4 by default for the two P4510s. Also offer x8 and Auto. Warn before losing one of two detected endpoints. |
| Storage Boot Option Control | Retain UEFI Only. Warn on Legacy Only with the dual U.2 profile. |
| Other PCI Device ROM Priority | Retain UEFI Only. Display CSM, video ROM policy and actual GOP availability alongside it. |
| Above 4G Decoding | Reuse Gigabyte's Peripherals setting. Show a summary or navigation link on the ReBAR page. Keep one authoritative editor. |

An unrelated edit must never change the boot disk order, slot split, storage policy or display initialization. When CSM is off, mark legacy ROM controls inactive and retain the stored UEFI selections for a later return to CSM.

### Resizable BAR

| Row | Proposed choices | Behavior |
|---|---|---|
| GPU and PCI location | Detected devices, slot, vendor/device ID, selected BAR | Show the parent bridge and current allocation. Distinguish the GPU's control BAR0 from the frame-buffer aperture BAR1. |
| ReBAR mode | **Off**, Native PCIe, NVIDIA Turing | Exactly one firmware component may own resizing. Show why a mode is blocked. Default Off. |
| Native BAR limit | Auto (largest supported), 256 MiB, 512 MiB, 1, 2, 4, 8, 16, 32 GiB | Show supported choices for the selected resizable BAR. The bundled native driver enforces a system-wide ceiling. Enable per-device editing only after a targeted driver exists. |
| Turing BAR1 | Auto by GPU ID or a validated power-of-two size | Show 16 GiB as the upstream candidate for this 11 GiB card. Keep it unavailable until the GPU, topology, aperture and driver checks pass. No 11 GiB selector exists. |
| PCI-side limit | Match GPU, or an explicit validated cap for the active driver | Reject mismatched GPU and host requests. Do not expose internal mode codes as GiB values. |
| Prerequisites | Above 4G, CSM, UEFI display, storage, bridge space, device match | Provide a reason for each blocker. Support a separate prerequisite-only save and reboot. |
| Effective state | BAR index, supported sizes, allocated length, above/below 4G, last driver status | Report missing capability, stale topology, allocation failure or unknown separately. |

**For this machine**, the active GPU is an RTX 2080 Ti (`10DE:1E04`). NVIDIA reported 11,264 MiB VRAM and 256 MiB BAR1. Above 4G was off and CSM was on. The two ReBAR drivers are present in the image. Their current variable contents are unknown. The [Turing release](https://github.com/terminatorul/NvStrapsReBar/releases/tag/v0.4) documents an EFI configuration read issue and invalidation after Setup changes.

1. Leave both resize paths off. Verify UEFI GOP output, Setup access and the existing UEFI boot path. Test Above 4G and CSM-off compatibility separately, with both U.2 drives attached. Isolate any display or storage regression before continuing.
2. After a stable boot, inventory the GPU, its BAR0 resource, bridges and supported sizes. Show **Ready for review**. Do not reuse an address saved before a slot, GPU, CSM or MMIO change.
3. Save the requested profile through normal Setup. Apply it at the correct phase of the next boot. If a dependency changed in the same F10 operation, save the request as pending, keep resizing off, then require a fresh inventory and confirmation.
4. Verify the actual PCI assignment in firmware and again in Windows. A larger aperture alone does not prove an application is using ReBAR.

### PCI Memory Windows

| Setting | Options to show | Initial treatment |
|---|---|---|
| High MMIO base | 1, 2, 4, 12, 16, 24, 40, 56 TiB | Use the existing 32-bit selector. Show current request 56T. |
| High MMIO size | 128, 256, 512, 1024 GiB | Use the existing 32-bit selector. Preserve 1024G on this build. 1 TiB base caps the size at 256 GiB in PEI. Disable larger choices for that base. |
| Low MMIO base and size | Actual start, end and length from root bridge resources | Read-only until a verified low-window policy exists. The two apparent Setup selectors have invalid option labels and no confirmed consumer. |
| Socket 0 MMIO32 request | Length and alignment | Expert page. Show 64 MiB requested and the alignment exponent. Validate rounding, usable space and boot behavior before enabling edits. |
| Other PCI allocation policy | 64-bit allocation, auto-adjust, low-resource ratio, hot-plug padding, SR-IOV | Keep distinct from GPU BAR size. Show the existing values and enable only validated controls. |

Display decoded root bridge apertures, downstream bridge windows and occupied ranges. Reject overflow, address-width violations, overlaps with reserved memory or DRAM, and allocations that cannot fit the selected aligned BAR plus other devices. A 1024G request does not establish that a usable high window was allocated.

### Xeon v3 Turbo Unlock

Keep this page visible on v4. On this E5-2697A v4 the first line should read **Unavailable — requires a supported Haswell-EP v3 CPU and compatible firmware**.

| Control | Proposed behavior |
|---|---|
| TBU mode | **Off**, Inspect, Apply on next boot. Keep Apply disabled until the dedicated v3 path is validated. |
| Profile | Factory, all-core up to factory single-core turbo, or capped all-core. Show factory limit and target. Never treat an arbitrary ratio as achievable. |
| Ratio cap | Auto or a validated ceiling bounded by the installed CPU. Show the existing active-core table separately. |
| Voltage offsets | Optional expert-only core, ring and system-agent offsets, initialized to zero. Require separate validation. Keep them out of the first turbo test. |
| Microcode and resume | Show image capability, early revision, final revision per processor, resume policy and fallback reason. Keep normal updates enabled for ordinary boots. |
| Result | CPU signature, eligibility, ratio readback, measured loaded ratio and rollback status. |

The **Intel Turbo Boost Max Technology 3.0** setting is unrelated to the requested Xeon v3 unlock. This image keeps the v3 update in the early boot path. Its existing late loader handles v4 only. A visible switch cannot supply the missing v3 execution path. See the [v3 design constraints](resource-trace.md#xeon-v3-and-v4).

### Xeon v4 & Power

Move the persistent F9 preferences into normal Setup. Retain F9 as an optional diagnostic shortcut. Both interfaces should share one validated configuration.

- Show late microcode loading, selector test, uncore target, autonomous C-state override, package limit, banner time and USB report export. Keep normal microcode loading on, experiments off and CPU policy at Keep by default.
- Group the existing M.I.T. ratio, turbo power/current limits, C3, C6/C7, uncore, host clock, gear ratio and spread spectrum controls with their current readouts. Preserve OEM callbacks, visibility dependencies and Auto encodings.
- Show the Intel Monitor/Mwait, C6 report, package limit, HWPM and energy-efficient turbo values. Grey a conflicting override with a reason. When RDIMM policy overrides a choice, show requested and effective state.
- Keep one-shot tests and report export as explicit actions. Merely opening a page, changing a highlight, or loading defaults in the browser must never execute a hardware test.

### Diagnostics & Recovery

Show last successful configuration, last rejected choice and why, last attempted device, actual BAR and MMIO allocations, CPU revision, and slot count. Offer **Restore UD4P defaults** and **Discard pending changes**. A boot failure before the user can enter Setup needs automatic recovery. The existing lab watchdog ends at ReadyToBoot and cannot cover early PCI or PEI failure by itself.

## Implementation order

| Stage | Change | Acceptance check |
|---|---|---|
| 1 | Expand the known Peripherals formset and add read-only pages. | Del opens the pages without F9. Verify Classic and HD views separately. Opening and discarding produce zero writes. |
| 2 | Integrate validated Setup saves and the MMIO high selectors. | Partial and full F10 saves preserve unrelated bytes. Verify defaults, warm reset, cold boot, UEFI display, both P4510s and Windows Boot Manager. |
| 3 | Add single-owner ReBAR and independent status readback. | Exercise Off, failed prerequisites, unsupported size, hardware change and fallback in fixtures. Test native capability hardware separately from the 2080 Ti. |
| 4 | Add Turing inventory and apply logic after the configuration issue is resolved. | A normal Setup save can select a size without a Windows setup utility. Verify the assigned BAR before and after a reboot. A stale topology must inhibit activation. |
| 5 | Expose v4 preferences and v3 inspection, then validate a separate v3 implementation. | Swapping CPUs leaves the other generation's controls inert. Verify normal and failed boots and resume on physical v3 hardware before enabling Apply. |

The [integration notes](resource-trace.md#setup-integration) identify the files, variable formats, save behavior and specific tests for each stage.
