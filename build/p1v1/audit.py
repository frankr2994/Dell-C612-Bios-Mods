"""Read-only comparison. Do not emit the machine identifiers or license payload."""
from pathlib import Path as P
import hashlib,os,re,struct,zlib,csv
os.chdir(P(__file__).resolve().parent)
sha=lambda b:hashlib.sha256(b).hexdigest()
r=P('freshbios.bin').read_bytes()
assert r==P('../../Dell/freshbios.bin').read_bytes() and len(r)==1<<24
assert sha(r)=='f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539'
a=next(P('../phase0-A34-v01').glob('*.bin')).read_bytes()
pfs=zlib.decompress(next(P('../../Dell').rglob('T5810A34.exe')).read_bytes()[0x7a410:])
assert a==pfs[88:88+len(a)]
update=pfs[0x851fa4:][:9248768]
assert r[16:20]==bytes.fromhex('5aa5f00f')
with open('spi-evidence.txt','w') as f:
 def log(*x):print(*x,file=f)
 log('SHA256 original and copy',sha(r))
 log('A34',sha(a))
 for i,name in enumerate(['Descriptor','BIOS','ME','GbE','Platform']):
  x,y=struct.unpack_from('<HH',r,r[0x16]*16+i*4)
  start=x<<12;end=(y+1)<<12
  assert 0<=start<end<=len(r)
  log(name,hex(start),hex(end-1),hex(end-start),sha(r[start:end]))
  if name=='ME':me=r[start:end]
  if name=='BIOS':bios=r[start:end]
 for i in range(3):
  fm=struct.unpack_from('<I',r,r[24]*16+i*4)[0]
  log('Master',i+1,hex(fm),'read/write low five',hex((fm>>16)&31),hex((fm>>24)&31))
 assert bios[0xb0000:]==a[0xb0000:]
 log('Identical A34 from BIOS+0xb0000 through end',sha(bios[0xb0000:]))
 log('Differing 64 KiB block starts',[hex(i) for i in range(0,len(a),65536) if a[i:i+65536]!=bios[i:i+65536]])
 log('ME update',len(update),sha(update))
 for m in re.finditer(rb'\$MN2',me):
  i=m.start()
  log('ME +',hex(i),'version',struct.unpack_from('<4H',me,i+8),'first 640 bytes match update',me[i:i+640]==update[i:i+640])
 log('GbE first 64 word sum',hex(sum(struct.unpack_from('<64H',r,0x11000))&65535))
 log('MSDM-style 29-byte key data locations (values omitted)',[hex(m.start()) for m in re.finditer(rb'[A-Z0-9]{5}(?:-[A-Z0-9]{5}){4}',r)])
 for i,name in [(0x80902b,'Setup'),(0x80979b,'IntelSetup'),(0x847db7,'IntelSetup'),(0x84a6a2,'Setup')]:
  j=i
  for k in range(256):
   assert r[j:j+4]==b'NVAR'
   delta=int.from_bytes(r[j+6:j+9],'little')
   if delta==0xffffff:break
   j+=delta
  else:raise ValueError('unterminated chain')
  size=int.from_bytes(r[j+4:j+6],'little')-10
  log(name,hex(i),hex(r[i+9]),'terminal',hex(j),hex(r[j+9]),'length',hex(size),'records',k+1)
  assert size=={'Setup':0x3f1,'IntelSetup':0x165e}[name]
with open('nvar-index.csv','w',newline='',encoding='utf-8-sig') as f:
 w=csv.writer(f);w.writerow(['SPI','RecordBytes','RecordType','Flags','GUID','Name'])
 for line in P('freshbios.bin.report.txt').read_text().splitlines():
  fields=[s.strip() for s in line.split('|')]
  if fields[0]!='NVAR entry' or len(fields)!=7 or not fields[2].startswith('008') or fields[5].startswith('-----'):continue
  i=int(fields[2],16)
  if r[i:i+4]==b'NVAR':w.writerow([hex(i),fields[3],fields[1],hex(r[i+9]),fields[5].split()[-1],fields[6]])
