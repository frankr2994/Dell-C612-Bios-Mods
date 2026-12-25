
/* Reuse the HII and console interfaces exercised by the ICC viewer. */
#define efi_main icc_viewer_entry
#include "IccForm.c"
#undef efi_main

typedef struct {
    Runtime reader;
    void *get_next_name;
    Status (*set)(const wchar_t *,const Guid *,uint32_t,size_t,const void *);
} VariableServices;
_Static_assert(offsetof(VariableServices,set) == 0x58,"SetVariable ABI");

enum { INTEL_SETUP_SIZE = 0x17cd, SLOT_OFFSET = 0x539 };
static uint8_t original[INTEL_SETUP_SIZE], current[INTEL_SETUP_SIZE];

typedef struct Smbios Smbios;
struct Smbios {
    void *add, *update, *remove;
    Status (*next)(const Smbios *,uint16_t *,uint8_t *,const uint8_t **,void **);
};
static const Guid smbios_id = {0x03583ff6,0xcb36,0x4940,{0x94,0x7e,0xb9,0xb3,0x9f,0x4a,0xfa,0xf7}};

static int same_bytes(const void *a,const void *b,size_t size)
{
    const uint8_t *one = a, *two = b;
    for (size_t i=0;i<size;++i) if (one[i]!=two[i]) return 0;
    return 1;
}

static const char *smbios_field(const Smbios *smbios,uint8_t type,unsigned field)
{
    uint16_t handle = 0xfffe;
    const uint8_t *record = NULL;
    if (smbios->next(smbios,&handle,&type,&record,NULL) ||
        !record || record[1] <= field || !record[field]) return NULL;
    const char *strings = (const char *)record + record[1];
    size_t pos = 0;
    for (unsigned index=1;pos<256 && strings[pos];++index) {
        size_t start=pos;
        while (pos<256 && strings[pos]) ++pos;
        if (pos==256) return NULL;
        if (index==record[field]) return strings+start;
        ++pos;
    }
    return NULL;
}

static int equals(const char *actual,const char *expected)
{
    if (!actual) return 0;
    while (*expected && *actual==*expected) {++actual;++expected;}
    return *actual==*expected;
}

static int supported_board(System *system)
{
    void *interface = NULL;
    if (system->boot->locate(&smbios_id,NULL,&interface) || !interface) return 0;
    const Smbios *smbios = interface;
    const char *model = smbios_field(smbios,2,5);
    const char *version = smbios_field(smbios,0,5);
    return (equals(model,"X99-UD4P-CF") || equals(model,"X99-UD4P") ||
            equals(model,"GA-X99-UD4P")) && (equals(version,"F22") || equals(version,"F23c"));
}

/* Count exact slot questions that offer all three verified, one-byte encodings. */
static int inspect_forms(const uint8_t *data,size_t size)
{
    unsigned depth=0, question_depth=0, options=0, found=0;
    int local=0, store=0, slot_question=0;
    unsigned form=0;
    for (size_t i=0;i<size;) {
        if (size-i < 2) return -1;
        const uint8_t *op=data+i;
        unsigned length=op[1]&0x7f;
        if (length<2 || length>size-i) return -1;
        if (op[0]==0x0e && length>=18) {
            local=matches(op+2);
            store=0;
            form=0;
        } else if (local && op[0]==0x24 && length>=33 && matches(op+2) &&
                   word(op+18)==1 && word(op+20)==INTEL_SETUP_SIZE &&
                   same_bytes(op+22,"IntelSetup",11)) {
            store=1;
        } else if ((op[0]==1 || op[0]==0x5d) && length>=6) {
            form=word(op+2);
        } else if (local && store && form==0x76 && op[0]==5 && length>=14 &&
                   word(op+6)==0x219 && word(op+8)==1 && word(op+10)==SLOT_OFFSET &&
                   (op[13]&3)==0 && (op[1]&0x80)) {
            slot_question=1;
            question_depth=depth;
            options=0;
        } else if (slot_question && depth==question_depth+1 && op[0]==9 && length>=7 && op[5]==0) {
            if (op[6]==0) options|=1;
            if (op[6]==1) options|=2;
            if (op[6]==0xff) options|=4;
        }
        if (op[0]==0x29) {
            if (!depth) return -1;
            --depth;
            if (slot_question && depth==question_depth) {
                if (options==7) ++found;
                slot_question=0;
            }
        } else if (op[1]&0x80) ++depth;
        i+=length;
    }
    return (int)found;
}

static int inspect_packages(const uint8_t *data,size_t size)
{
    if(size<20) return -1;
    int found=0;
    for(size_t p=20;p<size;) {
        if(size-p<4) return -1;
        size_t length=data[p] | (data[p+1]<<8) | (data[p+2]<<16);
        if(length<4||length>size-p) return -1;
        if(data[p+3]==2) {
            int count=inspect_forms(data+p+4,length-4);
            if(count<0) return -1;
            found+=count;
        }
        p+=length;
    }
    return found;
}

static int verify_layout(System *system)
{
    void *interface=NULL;
    if(system->boot->locate(&database_id,NULL,&interface) || !interface) return 0;
    Database *db=interface;
    size_t size=0;
    Status rc=db->list(db,2,NULL,&size,NULL);
    if(rc!=EFI_ERROR_CODE(5)||!size||size>1024*1024) return 0;
    void *buffer=NULL;
    if(system->boot->allocate(4,size,&buffer)||!buffer) return 0;
    rc=db->list(db,2,NULL,&size,buffer);
    int found=0;
    if(!rc) {
        void **handles=buffer;
        for(size_t i=0;i<size/sizeof(*handles);++i) {
            size_t bytes=0;
            rc=db->export_list(db,handles[i],&bytes,NULL);
            if(rc!=EFI_ERROR_CODE(5)||bytes<20||bytes>16*1024*1024) {found=-1;break;}
            void *data=NULL;
            rc=system->boot->allocate(4,bytes,&data);
            if(rc||!data) {found=-1;break;}
            rc=db->export_list(db,handles[i],&bytes,data);
            int count=rc ? -1 : inspect_packages(data,bytes);
            system->boot->release(data);
            if(count<0) {found=-1;break;}
            found+=count;
        }
    }
    system->boot->release(buffer);
    return found==1;
}

static Status read_setup(VariableServices *service,uint8_t *data,uint32_t *attrs)
{
    size_t size=INTEL_SETUP_SIZE;
    Status rc=service->reader.get(L"IntelSetup",target,attrs,&size,data);
    if(rc) return rc;
    /* Require a nonvolatile boot-service variable, optionally visible at runtime. */
    return size==INTEL_SETUP_SIZE && (*attrs==3 || *attrs==7) ? 0 : EFI_ERROR_CODE(2);
}

static int confirm(System *system)
{
    if(!system->input || !system->input->event) return 0;
    Key key;
    while(!system->input->read(system->input,&key)) {}
    system->console->print(system->console,L"Press Y to save x4/x4 for PCIE_3. Any other key exits.\r\n");
    for(;;) {
        size_t index;
        if(system->boot->wait(1,&system->input->event,&index)) return 0;
        Status rc=system->input->read(system->input,&key);
        if(rc==EFI_ERROR_CODE(6)) continue;
        return !rc && (key.unicode==L'y' || key.unicode==L'Y');
    }
}

static Status enable_split(System *system)
{
    Console *out=system->console;
    VariableServices *service=(VariableServices *)system->runtime;
    if(!service || !service->reader.get || !service->set) return EFI_ERROR_CODE(3);
    uint32_t attrs=0;
    Status rc=read_setup(service,original,&attrs);
    if(rc) {
        number(system,L"IntelSetup read or layout status: 0x",rc);
        return rc;
    }
    unsigned old=original[SLOT_OFFSET];
    number(system,L"PCIE_3 bifurcation byte: 0x",old);
    if(!old) {
        out->print(out,L"PCIE_3 is already saved as x4/x4.\r\n");
        return 0;
    }
    if(old!=1 && old!=0xff) {
        out->print(out,L"The current mode encoding is outside the verified options.\r\n");
        return EFI_ERROR_CODE(3);
    }
    if(!confirm(system)) {
        out->print(out,L"Change cancelled.\r\n");
        return 0;
    }
    uint32_t reread_attrs=0;
    rc=read_setup(service,current,&reread_attrs);
    if(rc || reread_attrs!=attrs || !same_bytes(original,current,sizeof(current))) {
        out->print(out,L"IntelSetup changed during the prompt. Run the tool again.\r\n");
        return rc ? rc : EFI_ERROR_CODE(6);
    }
    original[SLOT_OFFSET]=0;
    rc=service->set(L"IntelSetup",target,attrs,sizeof(original),original);
    if(rc) {
        number(system,L"Firmware SetVariable status: 0x",rc);
        return rc;
    }
    rc=read_setup(service,current,&reread_attrs);
    if(rc || reread_attrs!=attrs || !same_bytes(original,current,sizeof(current))) {
        out->print(out,L"SetVariable returned success, but complete readback did not match.\r\n");
        return rc ? rc : EFI_ERROR_CODE(7);
    }
    out->print(out,L"Verified PCIE_3 x4/x4. Reboot to apply the lane split.\r\n");
    return 0;
}

Status efi_main(void *image,System *system)
{
    (void)image;
    Console *out=system->console;
    out->print(out,L"GA-X99-UD4P PCIE_3 bifurcation utility\r\n");
    if(!supported_board(system)) {
        out->print(out,L"This build requires GA-X99-UD4P with BIOS F22 or F23c.\r\n");
        return EFI_ERROR_CODE(3);
    }
    if(!verify_layout(system)) {
        out->print(out,L"The expected live PCIE_3 setup form could not be verified.\r\n");
        return EFI_ERROR_CODE(3);
    }
    return enable_split(system);
}
