"""Offline consistency checks against the A34 index and a successful OVMF fixture."""
import re
from pathlib import Path
from uuid import UUID
import decode

HERE = Path(__file__).resolve().parent
pkg = HERE / 'T5810ProbePkg'
actual = {}
for line in (pkg/'Stores.h').read_text().splitlines():
    if 'L"' not in line:
        continue
    name = line.split('"')[1]
    a,b,c,*rest = [int(h,16) for h in re.findall('0x[0-9a-f]+', line)]
    guid = UUID(hex=f'{a:08x}{b:04x}{c:04x}'+bytes(rest).hex())
    size, start, end = map(int, line.split('}}, ')[1].split(' }')[0].split(', '))
    assert name not in actual
    actual[name] = (guid, size, start, end)

expected = {}
for q in decode.questions():
    name = q['Name']
    size = int(q['StoreBytes'],0)
    guid = UUID(q['GUID'])
    if name in ('IntelSetup','Setup'):
        assert guid == UUID('EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9')
        assert decode.REQUIRED[name+'.bin'] == size
        continue
    x = int(q['Offset'], 0)
    y = x + int(q['Bits'])//8
    g,z,lo,hi = expected.get(name,(guid,size,x,y))
    assert g == guid and z == size and y <= z
    expected[name] = (g,z,min(x,lo),max(y,hi))
assert len(actual) == 30 and actual == expected
assert actual['AMITSESetup'][2:] == (80,81)
print('PASS A34 profile, all 32 store names, GUIDs, lengths and auxiliary spans')

sources = list(pkg.glob('*.c')) + [HERE.parent/'c612-p1v2/V4ProbePkg'/f for f in ('Platform.c','Policy.c')]
for source in sources:
    text = source.read_text(encoding='utf8')
    for pattern in ['RegisterInterruptHandler', 'SetVariable', 'ResetSystem', 'EfiSmbusWrite', 'IoWrite',
                    'Pci.Write', 'Mem.Write', 'Io.Write', 'SetBarAttributes', 'AsmWriteMsr']:
        assert pattern not in text, (source, pattern)
assert (pkg/'X64/MsrSafe.nasm').read_bytes() == (HERE.parent/'c612-p1v2/V4ProbePkg/X64/MsrSafe.nasm').read_bytes()
print('PASS no legacy handler registration, platform setter calls or changes to the guarded assembly')

folder = HERE / 'runs/t5810/full/T5810-002'
log, files = decode.verify(folder, fixture=True)
try:
    decode.verify(folder)
except ValueError:
    pass
else:
    raise AssertionError('Production decoder accepted synthetic data')
rows = list(decode.decode(log, files))
assert sum(r[0] == 'IntelSetup' for r in rows) == 4686
assert sum(r[0] == 'Setup' for r in rows) == 541
assert all(r[6]=='0x01' for r in rows if r[0]=='IntelSetup' and int(r[4],0)==0x1271)
assert any(r[0]=='Setup' and int(r[4],0)==0x2a and r[6]=='0x01' for r in rows)
assert len(rows) == 5379
print('PASS 5379 indexed questions, fixture discrimination and saved-field decoding')
