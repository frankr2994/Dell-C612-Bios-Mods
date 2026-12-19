# T5810Gui Active

Offline build only. The active EFI can write firmware variables on a matching
machine. Keep it off physical systems. The FFS application GUID remains
`5810D303-C612-4A34-8B2E-202612190003`.

```powershell
python build/p3v2/compile.py active real v4 v3 unlocked
python build/p3v2/run.py
```

`T5810Gui-Active.efi` is 118,272 bytes (38,091 bytes EDK2 LZMA).
SHA-256 `d9d4ae088b7728f5cf68256b2df4e37b79328d1f9a37c4c80faf88a4f636de2a`.
The active target overrides the shared build flags for this DSC only.
Real NVRAM is 1, mock and test profile are 0. The `real` regression
target retains read-only defaults.

## Controls and tests

- F9 edits the DXE active profile. Tab cycles through PL1/PL2, ring minimum
  and maximum, four signed offsets and two overrides. Left/right adjust by
  one. Shift selects steps of ten for power and voltage. Zero requests stock
  behavior. Use F10 to review and commit. Saving a slot also persists the
  profile store. The ordinary Setup fields remain separate.
- The shared ConfigLib checks offsets, overrides, power, ratios and Xeon
  current. The GUI blocks enabling PEI OcInit and locked-v3 XE ratio
  staging. Legacy TBU requests are ignored. No pre-DXE recovery is assumed.
- After two failed boots Safe Mode bypasses F2. F9 W clears the latch
  only from a separately launched GUI with eligible NVRAM access.
- OVMF passed 28/28 checks in six boots with zero ASSERTs and 19 private
  screenshots. The active EFI ran on virtual Q35 and rejected F10 writes.
  TCG mock builds exercised profile editing, guest variable writes and
  readback, Safe Mode entry and clear. These tests cannot verify Dell POST.

[RuntimeChecks.h](RuntimeChecks.h) is shared with p4v3. The native gates
require matching SMBIOS, CPUID, readable MSRs and exact live Setup stores.
For these offline targets the ConfigLib field `LiveHardwareValidated`
represents a successful runtime snapshot only. It supplies no evidence of
Boot Guard status, backups, recovery or lab approval. Hardware use remains
blocked by the [project checkpoint](../../handoff.md).
