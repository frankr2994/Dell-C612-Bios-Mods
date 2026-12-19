# T5810 DXE v2 | Stage 5B offline

From the repository root with the toolchain described in [AGENTS.md](../../AGENTS.md)

```powershell
python build/p4v2/compile.py real v4 v3 unlocked stage5b-real
python build/p4v2/run.py
python build/p4v2/run.py stage5b-real
```

The last command repeats just the two read-only tests. Stop on any nonzero
exit. The unlocked mock target supplies the harness and error fixture.
Only the production Stage 5B EFI is a candidate for the [offline assembler](../p5v2/assemble.py).

| Build | Mock profile | Real F2 gate | Behavior |
|---|---:|---:|---|
| real | 0 | 0 | 5A behavior, stock F2 |
| stage5b-real | 0 | 1 | Read-only RAM status and F2 |
| v4, v3, unlocked | 1, 2, 3 | 0 | OVMF fixtures only |

Both real write gates are compile-time locked across all targets. The DSC
separates the profile and F2 build directories. [Stage5B.inf](DxePkg/Stage5B.inf)
includes only the entry point and hotkey sources plus their libraries.
The build checks the link map for the hook and rejects hardware engines,
watchdog and config-save symbols and the WRMSR byte sequence.
See the [original static notes](../p4v1/phase4-static-notes.md) for stock policy.

Production `T5810ModInitDxe-Stage5B.efi` is 21,504 bytes, 2,835 bytes
with EDK2 LZMA. SHA-256 `b05436198ec2e5b9bf06be79dc9cf9a80e9d36d81c4ff8295ce46744b6e675f3`.

Missing config uses RAM defaults. Invalid or unreadable config, a disabled
hook, latched Safe Mode or at least two pending attempts leaves stock F2
in control. No persistent watchdog runs in 5B. The keyboard wrapper is
suspended while the child runs and restored on return.

## OVMF verification

| Suite | Boots | Checks passed |
|---|---:|---:|
| Original real, v4, v3, unlocked, ReBAR, F2 and persistent Safe Mode | 15 | 131 |
| stage5b-real | 1 | 25 |
| stage5b-safe | 1 | 18 |
| Total | 17 | 174 |

Zero ASSERTs. The harness dispatches the hash-pinned production driver
before installing the simulated AMI protocol. It serves the unchanged
production GUI through FV2 ReadSection for the exact file GUID, PE32 and
instance zero. OVMF loads and starts it. Escape is consumed by the child.
The simulated AMITSE receives Shift+F2, F1 and plain F2 on missing section,
invalid PE and aborted child. Only the last error uses an aborting stub.
The Safe Mode fixture seeds a CRC-valid config with one pending attempt
before observation. Stock F2 runs without any FV lookup.

The harness counts and blocks SetVariable and Q35 root-bridge PCI writes
during dispatch and key handling. It also checks the S3 recorder, apply
counters, disabled ReadyToBoot callback and unchanged variable state.
MSR coverage comes from code exclusion, opcode inspection and status
counters. These tests cover custom apply and persistence writes. Display,
input, harness logging and unrelated firmware operations are outside that
scope. OVMF cannot establish Dell protocol timing or physical bootability.