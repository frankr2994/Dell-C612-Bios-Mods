# Board-Agnostic Haswell-EP v3 (`0x306F2`) TBU Reference Implementation

Standalone, board-independent EDK2 C reference implementation of **Haswell-EP v3 (`0x306F2`) Turbo Boost Unlock**, FIVR OC Mailbox undervolting, and verified BSP+AP late microcode loading.

> **Safety Gate:** `TBU_V3_ALLOW_HW_WRITE` defaults to **`0`** in [`TbuV3.h`](TbuV3.h). In default builds, `TbuV3Inspect()` reads live CPU/package state read-only and `TbuV3Apply()` / `TbuV3LateLoadMicrocode()` validate all preconditions and return `EFI_ACCESS_DENIED` without executing any `WRMSR` to `0x79`, `0x150`, or `0x1AD..0x1AF`.

## Design Properties

- **Zero board-specific dependencies:** No Dell/Gigabyte NVRAM layouts, no vendor FV GUIDs, no board-specific S3 thunks.
- **Multi-package (1S & 2S) aware:** Uses `EFI_MP_SERVICES_PROTOCOL` to inspect `MSR 0x8B` on every enabled logical CPU and program package-scoped `MSR 0x150` / `MSR 0x1AD..0x1AF` once per physical socket (`Location.Package`).
- **Fail-closed with rollback:** Rejects non-`0x306F2` CPUs, unlocked parts (`MSR 0x194[19:17] != 0`), locked OC state (`MSR 0x194[20] != 0`), nonzero microcode revisions, already-latched `MSR 0x1AF[63]`, out-of-range ratios, and out-of-bounds undervolt offsets. Rolls back `0x1AD..0x1AF` on any readback mismatch.
- **Audited late-load validation:** `TbuV3ValidateMicrocode()` verifies Intel header version `1`, loader revision `1`, signature `0x306F2`, `IA32_PLATFORM_ID` mask match, `DataSize + 0x30 == TotalSize`, and 32-bit additive checksum `== 0` before any `MSR 0x79` write.

## Files

- [`TbuV3.h`](TbuV3.h) — Public MSR constants, config/status structs, safety clamps, and API declarations.
- [`TbuV3Core.c`](TbuV3Core.c) — Core implementation (`TbuV3Inspect`, `TbuV3Apply`, `TbuV3ValidateMicrocode`, `TbuV3LateLoadMicrocode`).
- [`TbuV3Dxe.inf`](TbuV3Dxe.inf) / [`TbuV3.dsc`](TbuV3.dsc) — Minimal standalone EDK2 library/build metadata.

See [`docs/firmware/haswell-ep-v3-tbu-reference.md`](../../docs/firmware/haswell-ep-v3-tbu-reference.md) for the architectural register specification and firmware FIT/microcode prerequisites.
