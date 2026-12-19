"""Boot a standalone v2 app in a private Q35/TCG VM. No physical disks or network."""
from pathlib import Path
import subprocess, sys, os, time, hashlib

here = Path(__file__).resolve().parent
os.chdir(here)
sys.path.insert(0, str(here.parents[1] / 'toolchain/python'))
from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

q = Path(os.environ['ProgramFiles']) / 'qemu'
code = q / 'share/edk2-x86_64-code.fd'
mode = sys.argv[1]
assert mode in ['real', 'v4', 'v3', 'unlocked', 'gp']
out = Path('runs') / mode
out.mkdir(exist_ok=True, parents=True)
exe = Path('bin') / mode / 'EFI/BOOT/BOOTX64.EFI'
disk = out / 'test.img'
nv = out / 'vars.fd'

# Empty 4 MiB OVMF layout from OvmfPkg/Include/Fdf/VarStore.fdf.inc.
header = bytes.fromhex(
    '00' * 16 + '8d2bf1ff96768b4ca9852747075b4f50'
    '00400800000000005f465648360c0400480078ab0000000284000000001000000000000000000000'
    '782cf3aa7b949a43a1802e144ec37792b8ff03005afe000000000000'
)
assert 4194304 - code.stat().st_size == 0x84000 and len(header) == 100
ftw = bytes.fromhex('2b29589e687c7d49a0ce6500fd9f1b952caf2c64feffffffe00f000000000000')
nv.write_bytes((header.ljust(0x41000, b'\xff') + ftw).ljust(0x84000, b'\xff'))
with disk.open('wb') as f:
    f.truncate(96 << 20)
p = PyFat()
p.mkfs(str(disk), 32, label='PROBETEST', volume_id=5810)
p.close()
with PyFatFS(str(disk)) as fs:
    fs.makedirs('EFI/BOOT')
    fs.writebytes('EFI/BOOT/BOOTX64.EFI', exe.read_bytes())

command = [
    str(q / 'qemu-system-x86_64.exe'),
    '-machine', 'q35,accel=tcg',
    '-cpu', 'qemu64',
    '-vga', 'std',
    '-debugcon', 'file:debug.txt',
    '-global', 'isa-debugcon.iobase=0x402',
    '-m', '512',
    '-net', 'none',
    '-display', 'none',
    '-monitor', 'stdio',
    '-serial', 'file:serial.txt',
    '-drive', f'if=pflash,format=raw,unit=0,readonly=on,file={code}',
    '-drive', 'if=pflash,format=raw,unit=1,file=vars.fd',
    '-drive', 'if=none,id=boot,format=raw,file=test.img',
    '-device', 'qemu-xhci',
    '-device', 'usb-storage,drive=boot,bootindex=1',
]
with open(out / 'qemu.txt', 'wb') as log:
    proc = subprocess.Popen(command, cwd=out, stdin=subprocess.PIPE, stdout=log, stderr=log)
    try:
        for tick in range(90):
            time.sleep(1)
            if proc.poll() is not None:
                raise RuntimeError((out / 'qemu.txt').read_text()[-500:])
            if tick > 5 and tick % 2 == 0 and b'END T5810' in disk.read_bytes():
                break
        proc.stdin.write(b'info registers\ninfo status\nscreendump screen.ppm\n')
        proc.stdin.flush()
        time.sleep(1)
        proc.stdin.write(b'quit\n')
        proc.stdin.flush()
        proc.wait(timeout=10)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()

assert b'ASSERT ' not in (out / 'debug.txt').read_bytes()
with PyFatFS(str(disk), read_only=True) as fs:
    contents = fs.readbytes('T5810Probe.log')
    (out / 'T5810Probe.log').write_bytes(contents)
    print(contents[-600:].decode('ascii', errors='replace'))
    assert b'T5810Probe v2' in contents
    assert b'GP handler installed=Success' in contents
    assert b'END T5810 status=OK' in contents and b'PCI ' in contents
    if mode in ('v4', 'v3', 'unlocked'):
        for name, size in [('IntelSetup', 0x165e), ('Setup', 0x3f1)]:
            buf = fs.readbytes(name + '.bin')
            assert len(buf) == size
            (out / (name + '.bin')).write_bytes(buf)
        assert b'MOCK' in contents and b'0x0070' in contents
        intel = fs.readbytes('IntelSetup.bin')
        setup = fs.readbytes('Setup.bin')
        assert intel[0x1271] == (mode == 'unlocked') and intel[0x14b3] == (mode == 'unlocked')
        assert (b'OC lock=0 bins=7' if mode == 'unlocked' else b'OC lock=1 bins=0') in contents
        assert intel in nv.read_bytes() and setup in nv.read_bytes()
        assert int.from_bytes(intel[0x1249:0x124b], 'little') == 800
        assert setup[0x70] == (mode != 'v3') and setup[0x2a] == (mode == 'v4')
        assert contents.count(b'attr=0x7 read=Success') == 2
        assert (b'signature=406F1' if mode == 'v4' else b'signature=306F2') in contents
    elif mode == 'gp':
        assert b'GP_TEST valid MSR 0xc0000080 (IA32_EFER) ok=1' in contents
        assert b'GP_TEST invalid MSR 0x802 ok=0 fault=GP_FAULT catches=1' in contents
        assert not fs.exists('IntelSetup.bin') and not fs.exists('Setup.bin')
    else:
        assert b'MOCK' not in contents and b'GP_TEST' not in contents
        assert not fs.exists('IntelSetup.bin') and not fs.exists('Setup.bin')

print(mode, 'PASS', hashlib.sha256(exe.read_bytes()).hexdigest())
