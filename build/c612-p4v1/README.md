# C612 ModInit DXE and gated NVMe v1

Write-locked early DXE and EDK2 NVMe modules for Tower 5810 and Tower 7810 A34. The mandatory board build argument selects the frozen shared ConfigLib profile and the board-specific ModInit, GUI, NvmExpress and NVMe policy identities. Native NVRAM write, hardware apply and F2 hook gates are hard-disabled. T7810 has no WithTBU target. The T5810 TBU regression targets are OVMF fixtures using the existing stock patch fixture and are outside the production build.

```powershell
python build/c612-p4v1/compile.py --board t5810
python build/c612-p4v1/compile.py --board t7810
python build/c612-p4v1/run.py --board t5810
python build/c612-p4v1/run.py --board t7810
python build/c612-p4v1/measure.py --board t5810
python build/c612-p4v1/measure.py --board t7810
```

The T5810 TBU fixtures require the locally extracted A34 System BIOS at the same ignored path as the frozen p4v5 suite. The runner accepts `--jobs` for independent scenarios and `--run-label` to isolate logs. Boots that share persistent pflash always run in sequence.

## Policy and replay

- MP Services preflight reads every enabled CPU, checks package compatibility and locks, verifies requested limits, and resolves unique PCU RAPL addresses before package targets are touched. The stock address interface follows A34 PpmInitialize's socket-indexed `0x0A0040E8/0x0A0040EC` query. Package application uses one representative logical CPU per package. AP callbacks run serially and the BSP emits native script records only after both packages have passed readback. On a partial apply failure the engine attempts to restore the captured targets and records whether readback verified recovery.
- RAPL uses two 32-bit MEM_WRITE records per resolved socket. ReBAR uses PCI_CONFIG_WRITE for successful resizes in the root bridge bus windows. Dual-package requests suppress the IA32 MSR thunk and report the suppression. Single-package replay keeps IA32 DISPATCH. Physical scheduling and any future AP resume hook remain separate bench work.
- The preserved watchdog enters Safe Mode after two prior failed attempts. In OVMF the F2 harness checks board-specific GUI handoff and stock fallback when the GUI is missing or the fallback key is held. Native F2 remains locked in production.
- The NVMe driver is built from the local pinned `edk2-stable202611` source into ignored `NvmeUpstream/`. Both Supported and Start check the board-local policy before OpenProtocol. The production binding version is `0x10`. Test arbitration uses `0x11`. Missing, malformed, foreign, legacy/CSM or Safe Mode policy declines the candidate. The guest test verifies fallback to the stock OVMF NVMe binding after denial or a clean rollback.

## OVMF verification

T5810 passed **525 checks in 45 boots**. T7810 passed **490 checks in 42 boots**. Both had zero OVMF ASSERTs. The T7810 two-socket cases cover a healthy apply and exact replay addresses, an OC lock on Socket 1, mixed CPU signatures, restoration of the first package after an injected second-package failure, and TBU configuration rejection. Each board also passed the persistent-pflash watchdog, F2 and stock fallback fixtures, and the NVMe arbitration cases including the peer board's permissive policy.

The native hardware and real S3 paths still require physical verification. The package engine covers RAPL, ring and FIVR, and the inherited T5810 TBU fixtures exercise per-logical-CPU dispatch. Independent core-ratio programming remains open.

## Production footprint

| Board | Module | Raw PE bytes | EDK2 LZMA bytes | DEPEX bytes |
|---|---|---:|---:|---:|
| T5810 | GUI | 144,896 | 45,456 | 0 |
| T5810 | ModInitDxe | 34,816 | 9,773 | 90 |
| T5810 | NvmExpressDxe | 34,304 | 15,498 | 18 |
| T7810 | GUI | 144,384 | 45,197 | 0 |
| T7810 | ModInitDxe | 34,816 | 9,812 | 90 |
| T7810 | NvmExpressDxe | 34,304 | 15,498 | 18 |

The T7810 estimate is **213,808 B** of FFS space in the 1,775,000 B Dell DXE free tail (**12.046%**). Individual LZMA payloads total **70,507 B** (**5.182%** of the 1,360,560 B physical parent tail). Using the same denominators for T5810 gives 214,320 B (**12.074%**) and 70,727 B (**5.198%**). The parent figures are proxies. Whole-FV compression and placement still require measurement during a later authorized assembly phase. The [manifest](SHA256SUMS.txt) pins the source and local production and verification artifacts.
