# A34 pre-implementation audit

Offline only. Inputs are the factory image SHA-256
`4e02357c886f2b9d7541d071f99af2eef4ef096d96fe146dec280f884089a814`,
its local A76 extracts and local Ghidra listings. Addresses below are BIOS
relative unless specified. The wrapper is a raw FFS in the physical parent.

| FIT slot | Offset | Signature | Platform mask | Revision | BCD date | Total |
|---|---|---|---|---|---|---|
|1|150090|306F2|6F|43|2019-03-01|8800|
|2|158890|306F1|EF|14|2014-01-10|8800|
|3|161090|306F0|EF|FFFF0017|2013-07-30|6C00|
|4|167C90|406F1|EF|0B000038|2019-06-18|7800|
|5|16F490|406F0|EF|14|2015-07-02|7C00|

All numeric fields except date and index are hex. Each total equals data
length + 30h. No extended signatures. One exact 306F2 header in the physical
image and none in 499 extracted PE32 sections. Its SHA-256 is
`aa6edbc04fd826073796e7430ccf460203f07652c003068ea381f97b7df4eece`.

## Load paths and preservation

* The reset vector FIT pointer at FFFFFFC0 points to FFDAE100. Intel
  [update guidance](https://www.intel.com/content/www/us/en/developer/articles/technical/software-security-guidance/best-practices/microcode-update-guidance.html)
  describes why early and late loading have different effects.
* A34 Volume Top File PE32 +1E79 scans FF950000 by FFS GUID, subtracts
  the trailer length, matches CPUID and platform mask and advances by
  aligned total size. +ED0 calls it. +F19 writes MSR 79 with header +30h,
  then checks 8B and retries on mismatch. This is a pre-PEI load path.
* Main #11 CpuMpDxe +40EC scans the same FV. +4298 handles per-CPU
  first and subsequent loads with WRMSR 79, checking the current revision.
  It can precede this driver, especially when waiting for MP services.
  Main #238 MicrocodeUpdate (SMM) contains update writes at +9F4/+A4F.
  Its presence does not establish an automatic early update.
  The PEI TPM references to FF950000 alone do not establish update loads.
  A scan of PE32 immediate 79h and nearby WRMSR candidates did not
  identify another PEIM loader. Indirect calls, dynamically selected
  registers, OS updates and actual boot order remain outside that proof.
* Both scanners stop on a non-v1 header. Compact remaining records in
  order, retaining all bytes, erase the gap and retain the MPDT trailer at
  179090. Check each new FIT pointer against the corresponding record.
  The shared 306F2 signature means **even unlocked v3 parts lose early
  patch coverage**. They are excluded from this experiment. A DXE gate
  cannot make the static removal conditional on OC bins or Safe Mode.

## FIT

[Intel FIT specification sections 4 and 5](https://www.intel.com/content/dam/develop/external/us/en/documents/firmware-interface-table-bios-specification-r1p2p1.pdf)
defines 16-byte entries. Header size is a 24-bit count including itself
(26). Type 1 entries have aligned LE64 physical address, size/reserved
zero, version 0100h, type 01h and zero checksum. Slots 6..20 are FF,
21 points to the ACM at FFDE0000. Leave 6..25 intact, retire slot 5
as FF and enable header C_V (byte 14 bit 7). Set byte 15 to the
additive inverse of the other bytes across 416 bytes modulo 256.
Stock C_V is clear and its sum is 17h, valid under the optional rule.

## OC mailbox and evidence boundary

OcInit FFE2B561 encodes commands in bits 39:32, domain in 47:40
(core 0, CLR 2, SA 3), data in 31:0. FFE2B8E8/BAA9 issue requests,
FFE2BC75 polls bit 63 up to 1000 times. Require zero completion in
39:32. Command 01 reads capabilities, 02 queries ratios. 10/11 read/write
V/F, ratio 7:0, target 19:8 in 1/1024 V, override 20, signed delta
31:21 in 1/1024 V. 12/13 are separate SVID controls. FFE2B201/B274
use 14/15 for FIVR controls. Input policy +25/+26 is inverted into
disable bits 0/1 (faults and efficiency, IFR D45/D46 at 1525/1526).
Leave protection and efficiency policy intact. C91/C92 are IntelSetup
6A/6B. Require both reports disabled as a conservative precondition.
Static code cannot prove that this stabilizes the processor.

No Intel-documented rev-zero mailbox unlock was found. The independent
[v3 reference](https://github.com/gasseluk/v3turbo/blob/master/v3.c)
uses capability reads and package ratio registers, separate from voltage
commands. [Intel SDM vol. 4](https://www.intel.com/content/dam/develop/external/us/en/documents-tps/335592-sdm-vol-41.pdf#page=249)
describes 1AD/1AE/1AF (1..8, 9..16, 17..18 cores, semaphore bit 63)
and specifies read-only limits when CE[28] is clear. Any rev-zero
exception is experimental. Require bounded single-core ratio, guarded
access and readback. No power-cut or permanent lock. An accepted register
write cannot prove sustained frequency or persistence after an OS update.

## S3

A34 S3Resume runs a BSP-only IA32 DISPATCH. No measured cold or wake
revision exists. Treat it as unknown on each CPU, including after an OS
update. ON requires rechecking CPUID, revision zero and OC lock before
replaying verified ratios and profile writes, with bounded mailbox waits.
OFF and Safe Mode need stock revision on every core before relying on
normal settings. DXE MP services cannot be called from the IA32 script.
A BSP reload alone would leave APs unverified. Require a proven platform
AP restore path and cold/S3 per-core traces before hardware use.
