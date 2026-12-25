"""Q35/OVMF tests for the T5810 v4 capture. The fixture stays inside runs/."""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import time
from uuid import UUID
import decode

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "toolchain/python"))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

QEMU = Path(os.environ["ProgramFiles"]) / "qemu"
CODE = QEMU / "share/edk2-x86_64-code.fd"
HEADER = bytes.fromhex(
    "00" * 16 + "8d2bf1ff96768b4ca9852747075b4f50"
    "00400800000000005f465648360c0400480078ab0000000284000000001000000000000000000000"
    "782cf3aa7b949a43a1802e144ec37792b8ff03005afe000000000000"
)
FTW = bytes.fromhex("2b29589e687c7d49a0ce6500fd9f1b952caf2c64feffffffe00f000000000000")
assert 4194304 - CODE.stat().st_size == 0x84000 and len(HEADER) == 100
OLD = b'Previously collected data'
MODES = ('real', 'fixture', 'v3', 'wrong-model', 'wrong-bios', 'short-setup', 'large-intel',
         'missing-intel', 'partial-aux', 'full', 'fixed-usb')


def seed(mode):
    guid = 'EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9'
    setup = bytearray(0x3F1)
    setup[0x2A] = setup[0x179] = 1
    if mode == 'v3':
        setup[0x179] = 0
    intel = bytearray(0x165E)
    intel[0x1271] = 1
    intel[0x1578] = 31
    if mode == 'short-setup':
        setup.pop()
    if mode == 'large-intel':
        intel.append(0)
    variables = [
        ('Setup', guid, setup),
        ('IntelSetup', guid, intel),
        ('SLOTS DATA', 'E380280C-4C35-4AA3-B961-7AE489A2B926', bytes([3]*6 + [1,2,3,4,5,6])),
        ('BifurcationData', guid, bytes([1 if mode == 'partial-aux' else 2]) + bytes(0xA29)),
        ('AMITSESetup', 'C811FA38-42C8-4579-A9BB-60E94EDDFB34', b'X'*80 + b'\x01'),
        ('UsbSupport', guid, bytes(31 if mode == 'partial-aux' else 32)),
        ('T5810ModConfig', '5810C612-A340-4B2E-9158-10D311C61201', bytes(240)),
    ]
    store = bytearray(HEADER)
    for name, vendor, payload in variables:
        if name == 'IntelSetup' and mode == 'missing-intel':
            continue
        encoded = (name + '\0').encode('utf-16le')
        store.extend(struct.pack('<HBBIQ16xIII16s', 0x55AA, 0x3F, 0, 7, 0, 0,
                                 len(encoded), len(payload), UUID(vendor).bytes_le))
        store.extend(encoded + payload)
        store.extend(b'\xff' * (-len(store) % 4))
    image = (store.ljust(0x41000, b'\xff') + FTW).ljust(0x84000, b'\xff')
    return image, setup, intel


def reject_capture(folder):
    try:
        decode.verify(folder, fixture=True)
    except ValueError:
        return
    raise AssertionError('Damaged capture accepted')


def boot(mode):
    fixture = mode not in ('real', 'fixed-usb')
    valid = mode in ('fixture', 'v3', 'full', 'partial-aux')
    cpus = 32 if mode == 'full' else 2
    prod = HERE / 'bin/t5810'
    app = prod / 'EFI/BOOT/BOOTX64.EFI'
    assert app.read_bytes() == (prod / 'T5810Probe.efi').read_bytes()
    if fixture:
        app = HERE / 'runs/t5810/CaptureFixture.efi'
    out = HERE / 'runs/t5810' / mode
    out.mkdir(parents=True, exist_ok=True)
    disk = out / 'probe.img'
    store, setup, intel = seed(mode)
    (out / 'vars.fd').write_bytes(store)
    (out / 'type9.bin').write_bytes(bytes.fromhex("09111f0901b10b030401000c0100000100") + b"Fixture Slot\0\0")
    with (out / 'nvme.img').open('wb') as f:
        f.truncate(16 << 20)
    with disk.open('wb') as f:
        f.truncate(64 << 20)
    fat = PyFat()
    fat.mkfs(str(disk), 32, label='T5810', volume_id=612)
    fat.close()
    with PyFatFS(str(disk)) as fs:
        fs.makedirs('EFI/BOOT')
        fs.writebytes('EFI/BOOT/BOOTX64.EFI', app.read_bytes())
        fs.makedirs('T5810-000')
        fs.writebytes('T5810-000/Setup.bin', OLD)
        fs.writebytes('T5810-001', OLD)
    marker = 'END T5810 status=' + ('TEST' if valid else 'INCOMPLETE')
    model = 'Precision Tower 7810' if mode == 'wrong-model' else 'Precision Tower 5810'
    if mode == 'full':
        model = 'Dell Precision Tower 5810'
    bios = 'A33' if mode == 'wrong-bios' else 'A34'
    removable = 'off' if mode == 'fixed-usb' else 'on'
    cmd = [
        str(QEMU / 'qemu-system-x86_64.exe'), '-machine', 'q35,accel=tcg', '-cpu', 'qemu64',
        '-smp', f'{cpus},sockets=1,cores={cpus//2},threads=2',
        '-m', '512', '-net', 'none', '-display', 'none', '-monitor', 'stdio',
        '-debugcon', 'file:debug.txt', '-global', 'isa-debugcon.iobase=0x402',
        '-serial', 'file:serial.txt', '-smbios', 'file=type9.bin',
        '-smbios', f'type=0,version={bios}',
        '-smbios', f'type=1,manufacturer=Dell Inc.,product={model}',
        '-drive', f'if=pflash,format=raw,unit=0,readonly=on,file={CODE}',
        '-drive', 'if=pflash,format=raw,unit=1,file=vars.fd',
        '-drive', 'if=none,id=boot,format=raw,file=probe.img',
        '-device', 'qemu-xhci,id=xhci',
        '-device', f'usb-storage,drive=boot,bus=xhci.0,removable={removable},bootindex=2',
        '-device', 'pcie-root-port,id=rp0,slot=4',
        '-drive', 'if=none,id=nvm,format=raw,file=nvme.img',
        '-device', 'nvme,drive=nvm,bus=rp0,serial=C612-OVMF,bootindex=1',
    ]
    with (out / 'qemu.txt').open('wb') as stream:
        proc = subprocess.Popen(cmd, cwd=out, stdin=subprocess.PIPE, stdout=stream, stderr=stream)
        try:
            for _ in range(180 if mode == 'full' else 80):
                time.sleep(.5)
                if proc.poll() is not None:
                    raise RuntimeError(f'QEMU exited. See {out}')
                if mode == 'fixed-usb' and b'Cannot open capture' in (out/'serial.txt').read_bytes():
                    break
                with disk.open('rb') as image:
                    if re.search(rb'\r\nEND T5810 status=(?:TEST|OK|INCOMPLETE)\r\n', image.read(8 << 20)):
                        time.sleep(.6)
                        break
            proc.stdin.write(b'quit\n')
            proc.stdin.flush()
            proc.wait(timeout=10)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    assert b'ASSERT' not in (out/'debug.txt').read_bytes()
    folder = out/'T5810-002'
    folder.mkdir(exist_ok=True)
    with PyFatFS(str(disk), read_only=True) as fs:
        assert fs.readbytes('T5810-000/Setup.bin') == OLD
        assert fs.readbytes('T5810-001') == OLD
        if mode == 'fixed-usb':
            assert b'Cannot open capture' in (out/'serial.txt').read_bytes()
            assert not fs.exists('T5810-002')
            print('PASS fixed-usb: rejected before output creation', flush=True)
            return
        names = set(fs.listdir('T5810-002'))
        expected = {'T5810Probe.log'}
        if valid:
            expected.update(decode.REQUIRED)
            expected.add('ModConfig.bin')
            if mode != 'partial-aux':
                expected.add('BifurcationData.bin')
        assert names == expected, names
        for name in names:
            (folder/name).write_bytes(fs.readbytes('T5810-002/'+name))
    log = (folder/'T5810Probe.log').read_text('ascii')
    assert log.strip().endswith(marker), log[-300:]
    assert 'virtual=1 tcg=1' in log and 'GATE native=1' not in log
    if mode in ('wrong-model', 'wrong-bios'):
        assert ('model=0' if mode == 'wrong-model' else 'bios=0') in log
        assert 'BACKUP ' not in log and 'FIELD ' not in log and 'MSR ' not in log
        print(f'PASS {mode}: rejected before any setup or MSR reads', flush=True)
        return
    assert 'GATE native=0' in log and 'GOP mode=' in log
    assert 'ACPI MCFG base=' in log and 'ACPI FACP rev=' in log
    assert 'Platform-specific IO skipped' in log and 'EC skipped' in log
    assert 'SPI/uncore skipped' in log and 'Type9 raw segment=' in log
    assert 'BRIDGE primary=' in log and 'NVMe BY_DRIVER owner=EDK2' in log
    assert f'enabled={cpus} sampled={cpus} guarded={cpus}' in log
    assert log.count('  IDT orig_base=') == cpus
    assert log.count('TCG guarded_fault_recovered=1 empty_gate_recovered=1') == cpus
    assert len(re.findall(r'^  MSR ', log, re.M)) == 48*cpus
    if valid:
        raw, files = decode.verify(folder, fixture=True)
        assert files['Setup.bin'] == setup and files['IntelSetup.bin'] == intel
        assert files['ModConfig.bin'] == bytes(240)
        assert ('BifurcationData.bin' in files) == (mode != 'partial-aux')
        assert 'SLOTS DATA slot=6 usage=3 downstream=06' in log
        assert 'Above4G=1 SetupPrep_UI=0' in log and 'lock_disabled=1' in log
        assert 'TRUST dbx ' in log
        assert 'table=override' in log and 'BIN count=16 ratio=31' in log
        assert ('selector_msr=1AF' if mode == 'v3' else 'selector_msr=1AC') in log
        assert 'FIELD AMITSESetup offset=80 byte=01' in log and log.count('FIELD AMITSESetup') == 1
        assert ('FIELD UsbSupport' in log) == (mode != 'partial-aux')
        assert '  BOOT_GUARD raw=' in log
        rows = list(decode.decode(raw, files))
        assert len(rows) == 5379 and sum(r[0] in ('Setup','IntelSetup') and r[-1]!='unavailable' for r in rows)==5227
        assert any(r[0]=='AMITSESetup' and r[-1]=='0x01' for r in rows)
        try:
            (folder/'IntelSetup.bin').write_bytes(bytes(len(intel)))
            reject_capture(folder)
        finally:
            (folder/'IntelSetup.bin').write_bytes(intel)
    else:
        assert 'RATIO count=' not in log and 'BACKUP ' not in log
        reject_capture(folder)
    print(f'PASS {mode}: {cpus} CPUs, {len(names)} files, prior data intact, no ASSERTs', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--board', required=True, choices=['t5810'])
    parser.add_argument('--case', choices=MODES)
    args = parser.parse_args()
    for mode in ([args.case] if args.case else MODES):
        boot(mode)
