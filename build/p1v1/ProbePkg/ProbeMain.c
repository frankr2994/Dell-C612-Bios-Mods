#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/PrintLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/Smbios.h>
#include <Protocol/PciIo.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Protocol/SmbusHc.h>
#include "Config.h"

STATIC EFI_GUID StoreGuid={0xec87d643,0xeba4,0x4bb5,{0xa1,0xe5,0x3f,0x3e,0x36,0xb2,0x0d,0xa9}};
STATIC EFI_FILE_PROTOCOL *Root,*Log;
STATIC BOOLEAN Failed,Board,Virtual;
STATIC UINT32 Sig;
STATIC CHAR8 *ProfileName="physical / unmodified";
typedef struct {
  UINT32 Signature;
  UINT64 Flex;
  UINT8 Ecc,ReBar;
} MOCK_CAPS;

STATIC VOID Line(CONST CHAR8 *Fmt,...) {
  CHAR8 Buffer[512];
  VA_LIST Args;
  UINTN Count,Length;
  VA_START(Args,Fmt);
  Length=AsciiVSPrint(Buffer,sizeof(Buffer),Fmt,Args);
  VA_END(Args);
  Count=Length;
  if (EFI_ERROR(Log->Write(Log,&Count,Buffer)) || Count!=Length) Failed=TRUE;
}

// Refuse to overwrite existing evidence. A repeat run gets a new directory.
STATIC EFI_STATUS OpenRun(EFI_HANDLE Image) {
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL *Volume,*Dir,*Test;
  EFI_STATUS S;
  UINTN I,J;
  CHAR16 Name[32];
  CHAR16 *Files[]={L"T5810Probe.log",L"IntelSetup.bin",L"Setup.bin"};
  S=gBS->HandleProtocol(Image,&gEfiLoadedImageProtocolGuid,(VOID**)&Loaded);
  if(EFI_ERROR(S))return S;
  S=gBS->HandleProtocol(Loaded->DeviceHandle,&gEfiSimpleFileSystemProtocolGuid,(VOID**)&Fs);
  if(EFI_ERROR(S))return S;
  S=Fs->OpenVolume(Fs,&Volume);
  if(EFI_ERROR(S))return S;
  Dir=Volume;
  for(I=0;I<1000;I++){
    if(I){
      UnicodeSPrint(Name,sizeof(Name),L"Probe%03u",(UINT32)I);
      S=Volume->Open(Volume,&Test,Name,EFI_FILE_MODE_READ,0);
      if(!EFI_ERROR(S)){Test->Close(Test);continue;}
      if(S!=EFI_NOT_FOUND)break;
      S=Volume->Open(Volume,&Dir,Name,EFI_FILE_MODE_CREATE|EFI_FILE_MODE_READ|EFI_FILE_MODE_WRITE,EFI_FILE_DIRECTORY);
      if(EFI_ERROR(S))break;
    }
    for(J=0;J<3;J++){
      S=Dir->Open(Dir,&Test,Files[J],EFI_FILE_MODE_READ,0);
      if(!EFI_ERROR(S)){Test->Close(Test);break;}
      if(S!=EFI_NOT_FOUND)break;
    }
    if(J==3){
      Root=Dir;
      if(I){Print(L"Results in \\%s\r\n",Name);Volume->Close(Volume);}
      return Root->Open(Root,&Log,Files[0],EFI_FILE_MODE_READ|EFI_FILE_MODE_WRITE|EFI_FILE_MODE_CREATE,0);
    }
    if(I)Dir->Close(Dir);
  }
  Volume->Close(Volume);
  return EFI_ACCESS_DENIED;
}

typedef struct {UINT16 Offset;UINT8 Width;CHAR8 *Label;} FIELD;
#include "Fields.h"

STATIC VOID Store(CHAR16 *Name,CHAR16 *Path,UINTN Expected,FIELD *Fields,UINTN N){
  UINTN Size=0,I,Len;
  UINT32 Attr=0,V;
  EFI_STATUS S;
  EFI_FILE_PROTOCOL *F;
  UINT8 *Data;
  S=gRT->GetVariable(Name,&StoreGuid,&Attr,&Size,NULL);
  if(S!=EFI_BUFFER_TOO_SMALL || Size==0 || Size>65536){
    Line("%s %g %r bytes=%u backup skipped\r\n",Name,&StoreGuid,S,(UINT32)Size);
    if(S!=EFI_NOT_FOUND)Failed=TRUE;
    return;
  }
  Data=AllocatePool(Size);
  if(!Data){Failed=TRUE;return;}
  S=gRT->GetVariable(Name,&StoreGuid,&Attr,&Size,Data);
  Line("%s %g size=0x%x attr=0x%x read=%r writable=unknown\r\n",Name,&StoreGuid,(UINT32)Size,Attr,S);
  if(!EFI_ERROR(S)){
    S=Root->Open(Root,&F,Path,EFI_FILE_MODE_CREATE|EFI_FILE_MODE_READ|EFI_FILE_MODE_WRITE,0);
    if(!EFI_ERROR(S)){
      Len=Size;
      S=F->Write(F,&Len,Data);
      if(Len!=Size)S=EFI_DEVICE_ERROR;
      if(EFI_ERROR(F->Flush(F)))S=EFI_DEVICE_ERROR;
      F->Close(F);
    }
    Line("backup %s %r\r\n",Path,S);
    if(Size==Expected && Board){
      for(I=0;I<N;I++){
        if(Fields[I].Offset+Fields[I].Width>Size || Fields[I].Width>4){Failed=TRUE;continue;}
        V=0;
        CopyMem(&V,Data+Fields[I].Offset,Fields[I].Width);
        Line("  0x%04x [%u] 0x%x %a\r\n",Fields[I].Offset,Fields[I].Width*8,V,Fields[I].Label);
      }
    }else Line("A34 decode suppressed (identity, revision or size mismatch)\r\n");
  }
  if(EFI_ERROR(S))Failed=TRUE;
  FreePool(Data);
}

STATIC CHAR8 *Str(EFI_SMBIOS_TABLE_HEADER *H,UINT8 Id){
  CHAR8 *P=(CHAR8*)H+H->Length;
  if(!Id)return "";
  while(*P && --Id)P+=AsciiStrLen(P)+1;
  return *P?P:"";
}
STATIC VOID SystemInfo(VOID){
  EFI_SMBIOS_PROTOCOL *Sm;
  EFI_SMBIOS_TABLE_HEADER *H;
  EFI_SMBIOS_HANDLE Handle=0xfffe;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *G;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *M;
  UINTN Size;
  UINT32 I;
  UINT8 *B;
  BOOLEAN A34=FALSE,Dell=FALSE;
  if(!EFI_ERROR(gBS->LocateProtocol(&gEfiSmbiosProtocolGuid,NULL,(VOID**)&Sm))){
    while(!EFI_ERROR(Sm->GetNext(Sm,&Handle,NULL,&H,NULL))){
      B=(UINT8*)H;
      if(H->Length<8)continue;
      if(H->Type==0){
        Line("SMBIOS0 vendor=%a BIOS=%a\r\n",Str(H,B[4]),Str(H,B[5]));
        A34=AsciiStrCmp(Str(H,B[5]),"A34")==0;
      }
      if(H->Type==1 || H->Type==2){
        Line("SMBIOS%u vendor=%a product=%a revision=%a\r\n",H->Type,Str(H,B[4]),Str(H,B[5]),Str(H,B[6]));
        if(H->Type==1 && AsciiStrStr(Str(H,B[4]),"Dell") && AsciiStrStr(Str(H,B[5]),"5810"))Dell=TRUE;
      }
      if(H->Type==17 && H->Length>=21){
        Line("SMBIOS17 %a sizeRaw=%x total/data=%u/%u type=%x detail=%x speed=%u part=%a\r\n",
          Str(H,B[16]),ReadUnaligned16((UINT16*)(B+12)),ReadUnaligned16((UINT16*)(B+8)),ReadUnaligned16((UINT16*)(B+10)),
          B[18],ReadUnaligned16((UINT16*)(B+19)),H->Length>=23?ReadUnaligned16((UINT16*)(B+21)):0,H->Length>=27?Str(H,B[26]):"");
      }
      if((H->Type==26 || H->Type==28) && H->Length>=0x16)
        Line("SMBIOS%u sensor=%a status/location=%x nominalRaw=%x (not live)\r\n",
          H->Type,Str(H,B[4]),B[5],ReadUnaligned16((UINT16*)(B+20)));
      if(H->Type==27 && H->Length>=14)
        Line("SMBIOS27 cooling device=%x nominalRaw=%x (not live)\r\n",B[6],ReadUnaligned16((UINT16*)(B+12)));
    }
  }else Line("SMBIOS protocol unavailable\r\n");
  Board=Dell&&A34;
  if(!EFI_ERROR(gBS->LocateProtocol(&gEfiGraphicsOutputProtocolGuid,NULL,(VOID**)&G)) && G->Mode){
    for(I=0;I<G->Mode->MaxMode;I++){
      if(!EFI_ERROR(G->QueryMode(G,I,&Size,&M))){
        Line("GOP %u %ux%u format=%u active=%u\r\n",I,M->HorizontalResolution,M->VerticalResolution,M->PixelFormat,I==G->Mode->Mode);
        FreePool(M);
      }
    }
  }else Line("GOP unavailable\r\n");
}


STATIC VOID Cpu(VOID){
  UINT32 A,B,C,D,Max,I,Model,Family,Core=0,Logical=0;
  CHAR8 Brand[49]={0};
  UINT32 Msr[]={0x13a,0xce,0x194,0x1ad,0x1ae,0x150,0x610,0x620,0x3a};
  UINT64 Value;
  BOOLEAN Intel;
  AsmCpuid(0,&Max,&B,&C,&D);
  Intel=B==0x756e6547 && D==0x49656e69 && C==0x6c65746e;
  AsmCpuid(1,&Sig,&B,&C,&D);
  Virtual=(C&BIT31)!=0;
  Family=(Sig>>8)&15;
  Model=((Sig>>12)&0xf0)|((Sig>>4)&15);
  AsmCpuid(0x80000000,&A,NULL,NULL,NULL);
  if(A>=0x80000004){
    for(I=0;I<3;I++){
      UINT32 Words[4];
      AsmCpuid(0x80000002+I,&Words[0],&Words[1],&Words[2],&Words[3]);
      CopyMem(Brand+I*16,Words,16);
    }
  }
  if(Max>=11){
    AsmCpuidEx(11,0,NULL,&Core,NULL,NULL);
    AsmCpuidEx(11,1,NULL,&Logical,NULL,NULL);
  }
  Line("CPU %a signature=%x family=%u model=%x stepping=%u cores/package=%u (0 unknown) hypervisor=%u\r\n",
       Brand,Sig,Family,Model,Sig&15,Core?Logical/Core:0,Virtual);
  Print(L"CPU %a  CPUID %x\r\n",Brand,Sig);
  if(!Board || Virtual || !Intel || Family!=6 || !(D&BIT5) || (Sig!=0x306f2 && Sig!=0x406f1)){
    Line("MSRs skipped: require native Dell 5810 A34 and production EP signature\r\n");return;
  }
  for(I=0;I<ARRAY_SIZE(Msr);I++){
    Value=AsmReadMsr64(Msr[I]);
    Line("MSR 0x%x = 0x%016lx\r\n",Msr[I],Value);
    if(Msr[I]==0x194)Line("OC lock=%u fused bins=%u\r\n",(UINT32)(Value>>20)&1,(UINT32)(Value>>17)&7);
    if(Msr[I]==0x150)Line("Mailbox snapshot only, no commands sent. Offsets unknown.\r\n");
  }
}

STATIC BOOLEAN Read32(EFI_PCI_IO_PROTOCOL *P,UINT32 O,UINT32 *V){
  return !EFI_ERROR(P->Pci.Read(P,EfiPciIoWidthUint32,O,1,V));
}
// A root bridge may expose uncore functions that PciBus did not bind.
STATIC VOID Uncore(VOID){
  EFI_HANDLE *Handles;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *R;
  UINTN N,I;
  UINT32 Bus,Dev,Fn,Off,V,Id,Count=0;
  UINT64 Addr;
  if(!Board || Virtual || (Sig!=0x306f2 && Sig!=0x406f1))return;
  if(EFI_ERROR(gBS->LocateHandleBuffer(ByProtocol,&gEfiPciRootBridgeIoProtocolGuid,NULL,&N,&Handles)))return;
  for(I=0;I<N;I++){
    if(EFI_ERROR(gBS->HandleProtocol(Handles[I],&gEfiPciRootBridgeIoProtocolGuid,(VOID**)&R)))continue;
    for(Bus=0;Bus<256;Bus++){
      Addr=EFI_PCI_ADDRESS(Bus,30,3,0);
      if(EFI_ERROR(R->Pci.Read(R,EfiPciWidthUint32,Addr,1,&Id)) || (Id&65535)!=0x8086 ||
         (Id>>24)!=(Sig==0x306f2?0x2fU:0x6fU))continue;
      Count++;
      Line("Root IO segment=%u PCU candidate bus=%02x id=%08x\r\n",R->SegmentNumber,Bus,Id);
      for(Off=0x84;Off<=0x94;Off+=4){
        if(!EFI_ERROR(R->Pci.Read(R,EfiPciWidthUint32,Addr+Off,1,&V)) && V!=MAX_UINT32)
          Line(" CAPID%u=%08x\r\n",(Off-0x84)/4,V);
      }
      for(Dev=19;Dev<=24;Dev++)for(Fn=0;Fn<8;Fn++){
        Addr=EFI_PCI_ADDRESS(Bus,Dev,Fn,0);
        if(EFI_ERROR(R->Pci.Read(R,EfiPciWidthUint32,Addr,1,&Id)) || (Id&65535)!=0x8086 ||
           (Id>>24)!=(Sig==0x306f2?0x2fU:0x6fU))continue;
        Line(" IMC region %02x:%02x.%u id=%08x raw dwords\r\n",Bus,Dev,Fn,Id);
        for(Off=0x40;Off<0x100;Off+=4){
          if(EFI_ERROR(R->Pci.Read(R,EfiPciWidthUint32,Addr+Off,1,&V)))continue;
          Line(" %03x=%08x\r\n",Off,V);
          if((Dev==19 || Dev==22) && !Fn && Off==0x7c && V!=MAX_UINT32)
            Line(" MCMTR candidate ECC_EN=%u\r\n",(V>>2)&1);
        }
      }
    }
  }
  Line("Uncore root bridge candidates=%u\r\n",Count);
  FreePool(Handles);
}

STATIC VOID Monitor(VOID){
  // Distinct GUIDs from DxeSioEmi RVA 0x2a0 and DxeHwm RVA 0x1be8.
  EFI_GUID Emi={0x3b63bcf5,0x4b92,0x4cf6,{0x8e,0x52,0x9c,0x2b,0x16,0x88,0x20,0x26}};
  EFI_GUID Hwm={0xa48e3fdc,0xf716,0x4f88,{0xa2,0x36,0xce,0xf8,0x40,0x33,0x58,0xaa}};
  VOID *Protocol;
  EFI_STATUS E,H;
  E=gBS->LocateProtocol(&Emi,NULL,&Protocol);
  H=gBS->LocateProtocol(&Hwm,NULL,&Protocol);
  Line("A34 SCH5545 DxeSioEmi=%r DxeHwm transport=%r; live channels unknown\r\n",E,H);
}
STATIC VOID Pci(VOID){
  EFI_HANDLE *Handles;
  UINTN Count,I,Seg,Bus,Dev,Fn;
  EFI_PCI_IO_PROTOCOL *P;
  UINT32 H[16],V,Cap,Link,Pos,J,Id,Class,Hdr,Slot;
  BOOLEAN Pcie;
  if(EFI_ERROR(gBS->LocateHandleBuffer(ByProtocol,&gEfiPciIoProtocolGuid,NULL,&Count,&Handles))){
    Line("PCI IO unavailable\r\n");return;
  }
  Line("PCI functions %u\r\n",(UINT32)Count);
  for(I=0;I<Count;I++){
    if(EFI_ERROR(gBS->HandleProtocol(Handles[I],&gEfiPciIoProtocolGuid,(VOID**)&P)) ||
       EFI_ERROR(P->GetLocation(P,&Seg,&Bus,&Dev,&Fn)) ||
       EFI_ERROR(P->Pci.Read(P,EfiPciIoWidthUint32,0,16,H)))continue;
    Id=H[0]>>16;Class=H[2]>>8;Hdr=(H[3]>>16)&127;
    Line("PCI %04x:%02x:%02x.%u vendor/device=%04x:%04x class=%06x\r\n",
      (UINT32)Seg,(UINT32)Bus,(UINT32)Dev,(UINT32)Fn,H[0]&65535,Id,Class);
    if(Hdr==1)Line(" bridge buses %u..%u\r\n",(H[6]>>8)&255,(H[6]>>16)&255);
    for(J=0;J<(Hdr==0?6U:Hdr==1?2U:0U);J++){
      if(H[J+4])Line(" BAR%u raw=%08x\r\n",J,H[J+4]);
    }
    if((H[0]&65535)==0x8086 && (Id>>8==0x2f || Id>>8==0x6f)){
      if(Dev==30 && Fn==3){
        Line(" uncore PCU candidate bus=%02x\r\n",(UINT32)Bus);
        for(J=0;J<5;J++){
          if(Read32(P,0x84+J*4,&V) && V!=MAX_UINT32)Line(" CAPID%u=%08x\r\n",J,V);
        }
      }
      if((Dev==19 || Dev==22) && Fn==0 && Read32(P,0x7c,&V) && V!=MAX_UINT32){
        Line(" IMC candidate MCMTR=%08x ECC_EN=%u\r\n",V,(V>>2)&1);
      }
      if(Dev>=19 && Dev<=24){
        Line(" raw IMC neighborhood (timing decode pending)\r\n");
        for(J=0x40;J<0x100;J+=4)if(Read32(P,J,&V))Line(" %03x=%08x\r\n",J,V);
      }
    }
    if(!(H[1]&BIT20) || Hdr>1)continue;
    Pos=H[13]&0xfc;Pcie=FALSE;
    for(J=0;J<48 && Pos>=0x40 && Pos<=0xfc;J++){
      if(!Read32(P,Pos,&Cap) || Cap==MAX_UINT32)break;
      if((Cap&255)==0x10){
        Pcie=TRUE;
        if(Pos<=0xec && Read32(P,Pos+0x10,&Link)){
          Line(" PCIe type=%u negotiated x%u speed code=%u\r\n",(Cap>>20)&15,(Link>>20)&63,(Link>>16)&15);
          if((Cap&BIT24) && Pos<=0xe4 && Read32(P,Pos+0x18,&Slot) && Read32(P,Pos+0x14,&V))
            Line(" slot=%u presence=%u\r\n",V>>19,(Slot>>22)&1);
        }
        break;
      }
      Pos=(Cap>>8)&0xfc;
    }
    if(!Pcie)continue;
    Pos=0x100;
    for(J=0;J<960 && Pos>=0x100 && Pos<=0xffc;J++){
      if(!Read32(P,Pos,&Cap) || Cap==MAX_UINT32){Line(" extended config unavailable\r\n");break;}
      if(!Cap)break;
      Id=Cap&65535;
      if(Id==0x15 || Id==0x10)Line(" %a extcap=%04x at %03x\r\n",Id==0x15?"ReBAR":"SR-IOV",Id,Pos);
      if(Id==0x15 && Pos<=0xff4 && Read32(P,Pos+4,&V) && Read32(P,Pos+8,&Link))
        Line(" first ReBAR capability=%08x control=%08x\r\n",V,Link);
      Pos=(Cap>>20)&0xffc;
    }
  }
  FreePool(Handles);
}

STATIC VOID Spd(VOID){
  EFI_SMBUS_HC_PROTOCOL *Sm;
  EFI_SMBUS_DEVICE_ADDRESS Address;
  UINTN I,N,J;
  UINT8 Data[128];
  if(!Board || Virtual || EFI_ERROR(gBS->LocateProtocol(&gEfiSmbusHcProtocolGuid,NULL,(VOID**)&Sm))){
    Line("SPD unavailable or outside native A34 scope\r\n");return;
  }
  for(I=0x50;I<0x58;I++){
    Address.SmbusDeviceAddress=(UINT8)I;
    for(J=0;J<sizeof(Data);J++){
      N=1;
      if(EFI_ERROR(Sm->Execute(Sm,Address,J,EfiSmbusReadByte,FALSE,&N,&Data[J])) || N!=1)break;
      if(J==2 && Data[2]!=0x0c)break;
    }
    if(J==128){
      Line("SPD %02x DDR4 candidate module=%x bus=%x, no page switching, XMP unknown\r\n",(UINT32)I,Data[3],Data[13]);
      for(J=0;J<128;J++)Line("%02x%a",Data[J],(J%16==15)?"\r\n":" ");
    }
  }
}

#ifdef PROFILE
STATIC EFI_STATUS Synthetic(VOID){
  STATIC CONST MOCK_CAPS Profiles[]={{0x406f1,0x100000,1,1},{0x306f2,0x100000,1,0},{0x306f2,0xe0000,1,1}};
  CONST MOCK_CAPS *Caps=&Profiles[PROFILE-1];
  UINT32 B,C,D;
  STATIC UINT8 I[0x165e]={0},S[0x3f1]={0};
  UINTN N=0;
  EFI_STATUS Status;
  AsmCpuid(0x40000000,NULL,&B,&C,&D);
  if(!Virtual || B!=0x54474354 || C!=0x43544743 || D!=0x47435447)return EFI_UNSUPPORTED;
  // Only a fresh TCG test VM may be seeded. Never overwrite a pre-existing store.
  if(gRT->GetVariable(L"IntelSetup",&StoreGuid,NULL,&N,NULL)!=EFI_NOT_FOUND ||
     gRT->GetVariable(L"Setup",&StoreGuid,NULL,&N,NULL)!=EFI_NOT_FOUND)return EFI_ALREADY_STARTED;
  ProfileName=PROFILE==1?"locked E5-2696 v4":PROFILE==2?"locked E5-26xx v3":"unlocked E5-16xx v3";
  Board=TRUE;
  // A34 C75 uses 0 for Enable lock, 1 for Disable lock.
  I[0x1271]=(UINT8)((Caps->Flex&BIT20)==0);I[0x14b3]=PROFILE==3;I[0x14a1]=1;
  WriteUnaligned16((UINT16*)(I+0x1249),800);
  WriteUnaligned16((UINT16*)(I+0x124c),120);
  WriteUnaligned16((UINT16*)(I+0x1253),145);
  I[0x109a]=Caps->Ecc;I[0x54]=PROFILE!=2;
  S[0x70]=PROFILE!=2;S[0x2a]=PROFILE==1;
  Line("MOCK %a signature=%x MSR 0x194=%x OC lock=%u bins=%u ECC_EN=%u ReBAR=%u\r\n",
    ProfileName,Caps->Signature,(UINT32)Caps->Flex,(UINT32)(Caps->Flex>>20)&1,(UINT32)(Caps->Flex>>17)&7,Caps->Ecc,Caps->ReBar);
  Status=gRT->SetVariable(L"IntelSetup",&StoreGuid,7,sizeof(I),I);
  if(EFI_ERROR(Status))return Status;
  return gRT->SetVariable(L"Setup",&StoreGuid,7,sizeof(S),S);
}
#endif
EFI_STATUS EFIAPI UefiMain(EFI_HANDLE Image,EFI_SYSTEM_TABLE *System){
  EFI_STATUS Status;
  Status=OpenRun(Image);
  if(EFI_ERROR(Status)){Print(L"T5810Probe volume error %r\r\n",Status);return Status;}
  Line("T5810Probe v1 | host observations\r\n");
  SystemInfo();
  Cpu();
  Pci();
  Uncore();
  Spd();
  Monitor();
#ifdef PROFILE
  Status=Synthetic();
  if(EFI_ERROR(Status)){Line("MOCK seeding failed %r\r\n",Status);Failed=TRUE;}
#endif
  Print(L"T5810Probe %a\r\n",ProfileName);
  if(!Failed){
    Store(L"IntelSetup",L"IntelSetup.bin",0x165e,IntelFields,ARRAY_SIZE(IntelFields));
    Store(L"Setup",L"Setup.bin",0x3f1,SetupFields,ARRAY_SIZE(SetupFields));
  }
  Line("END T5810 status=%a\r\n",Failed?"ERROR":"OK");
  if(EFI_ERROR(Log->Flush(Log)))Failed=TRUE;
  Log->Close(Log);
  Root->Close(Root);
  Print(L"T5810Probe.log %s\r\n",Failed?L"ERROR":L"complete");
  gBS->Stall(5000000);
  return Failed?EFI_DEVICE_ERROR:EFI_SUCCESS;
}
