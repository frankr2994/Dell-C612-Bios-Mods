
/* Board-specific evidence for the two ProcMitAttrib writers. Included by ClockProbe.c. */
typedef struct {
    uint8_t prefix[0x38];
    Status (*memory_map)(size_t *,void *,size_t *,size_t *,uint32_t *);
    Status (*allocate_pool)(unsigned,size_t,void **);
    Status (*free_pool)(void *);
    uint8_t before_handle[0x48];
    HandleProtocol handle;
    uint8_t before_stall[0x58];
    Status (*stall)(size_t);
    uint8_t before_locate_handles[0x38];
    Status (*locate_handles)(unsigned,const struct Guid *,void *,size_t *,void ***);
} EvidenceBoot;
_Static_assert(offsetof(EvidenceBoot, handle) == 0x98 &&
               offsetof(EvidenceBoot, stall) == 0xf8 &&
               offsetof(EvidenceBoot, locate_handles) == 0x138, "UEFI evidence services");

typedef struct Smbios Smbios;
struct Smbios {
    void *add, *update, *remove;
    Status (*next)(const Smbios *,uint16_t *,uint8_t *,const uint8_t **,void **);
};
typedef struct SmBus SmBus;
struct SmBus {
    Status (*execute)(const SmBus *,size_t,size_t,unsigned,uint8_t,size_t *,void *);
};
static const struct Guid smbios_guid = {0x03583ff6,0xcb36,0x4940,{0x94,0x7e,0xb9,0xb3,0x9f,0x4a,0xfa,0xf7}};
static const struct Guid smbus_guid = {0xe49d33ed,0x513d,0x4634,{0xb6,0x98,0x6f,0x55,0xaa,0x75,0x1c,0x1b}};
static const struct Guid provider_file_guid = {0x8835d63e,0x7f59,0x485a,{0x99,0xb8,0x18,0xd6,0xc7,0x0e,0x8f,0xf5}};

static int equal_bytes(const uint8_t *a, const uint8_t *b, size_t size)
{
    for (size_t i = 0; i < size; ++i) if (a[i] != b[i]) return 0;
    return 1;
}

static int provider_path(const uint8_t *path)
{
    if (!path) return 0;
    for (unsigned offset = 0; offset <= 1024 - 4;) {
        unsigned length = path[offset + 2] | ((unsigned)path[offset + 3] << 8);
        if (length < 4 || length > 1024 - offset || path[offset] == 0x7f) return 0;
        if (path[offset] == 4 && path[offset + 1] == 6 && length == 20 &&
            equal_bytes(path + offset + 4,(const uint8_t *)&provider_file_guid,16)) return 1;
        offset += length;
    }
    return 0;
}

static uint64_t little_qword(const uint8_t *data)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) value |= (uint64_t)data[i] << (8 * i);
    return value;
}

static int verify_provider_image(const LoadedImage *image)
{
    static const uint8_t init_code[] = {0x40,0x53,0x48,0x83,0xec,0x20,0x81,0xb9,0x54,0x69,0,0,0x78,0x56,0x34,0x12};
    static const uint8_t gear_code[] = {0xb9,0x94,1,0,0,0xe8,0x32,0x74,0,0,0xa9,0,0,0x0e,0,0x74,8};
    static const uint8_t base_writer[] = {0xff,0x10,0x48,0x85,0xc0,0x75,0x07,0xc6,0x83,0x2b,0x7f,0x00,0x00,0x01};
    static const uint8_t gear_writers[] = {0x45,0x88,0xac,0x24,0x2c,0x7f,0x00,0x00,0x45,0x88,0xac,0x24,0x2b,0x7f,0x00,0x00,0x41,0x38,0xac,0x24,0x1d,0x7f,0x00,0x00,0x74,0x10,0x41,0x88,0xac,0x24,0x2c,0x7f,0x00,0x00,0x41,0x88,0xac,0x24,0x2b,0x7f,0x00,0x00};
    static const uint8_t setup_dispatch[] = {0x8b,0x02,0x89,0x81,0x60,0xf2,0x00,0x00,0x48,0x8b,0x52,0x10,0xe9,0x33,0xb0,0xff,0xff};
    static const uint8_t candidates[] = {0xd2,0xd4,0xd6,0xd8,0xda,0xdc,0xde};
    const uint8_t *base = image->image_base;
    uint64_t address = (uintptr_t)base;
    return base && image->image_size >= 0x26505 &&
           equal_bytes(base + 0x11e74,init_code,sizeof(init_code)) &&
           equal_bytes(base + 0x22b24,gear_code,sizeof(gear_code)) &&
           equal_bytes(base + 0x109cb,base_writer,sizeof(base_writer)) &&
           equal_bytes(base + 0x22bd1,gear_writers,sizeof(gear_writers)) &&
           equal_bytes(base + 0x264f4,setup_dispatch,sizeof(setup_dispatch)) &&
           equal_bytes(base + 0xd9e0,candidates,sizeof(candidates)) &&
           little_qword(base + 0xd9f8) == address + 0xd500 &&
           little_qword(base + 0xd500) == address + 0x11e74;
}

static uintptr_t inspect_loaded_provider(struct SystemTable *table)
{
    struct Console *out = table->console;
    EvidenceBoot *boot = (EvidenceBoot *)table->boot;
    size_t count = 0;
    void **handles = NULL;
    Status rc = boot->locate_handles(2,loaded_image_protocol,NULL,&count,&handles);
    if (rc) {
        hex_line(out,L"Loaded-image enumeration status: ",rc,16);
        return 0;
    }
    unsigned found = 0, verified = 0;
    uintptr_t base = 0;
    for (size_t i = 0; i < count; ++i) {
        void *raw = NULL;
        if (boot->handle(handles[i],loaded_image_protocol,&raw) || !raw) continue;
        const LoadedImage *image = raw;
        if (!provider_path(image->file_path)) continue;
        ++found;
        if (verify_provider_image(image)) {
            ++verified;
            base = (uintptr_t)image->image_base;
        }
    }
    boot->free_pool(handles);
    hex_line(out,L"Live capability-provider images identified: ",found,4);
    hex_line(out,L"Live images matching code anchors and relocated callback: ",verified,4);
    return found == 1 && verified == 1 ? base : 0;
}


static const struct Guid capability_protocol_guid = {0xf2bb8606,0x47e2,0x4b26,{0x86,0xf7,0x3e,0xee,0xd2,0x5a,0x7f,0x47}};
typedef struct {
    uint32_t type;
    uint32_t padding;
    uint64_t phys, virt, pages, attrs;
} MemoryDescriptor;
#define EFI_BUFFER_TOO_SMALL UINT64_C(0x8000000000000005)

static int mapped_data(const void *map,size_t size,size_t stride,uintptr_t address,size_t wanted)
{
    if (stride < sizeof(MemoryDescriptor) || !address || !wanted) return 0;
    const uint8_t *bytes = map;
    for (size_t i = 0; size - i >= stride; i += stride) {
        const MemoryDescriptor *entry = (const void *)(bytes + i);
        /* Only look in ordinary firmware data allocations. */
        if (entry->type != 2 && entry->type != 4 && entry->type != 6 && entry->type != 10)
            continue;
        if (address < entry->phys || entry->pages > UINT64_MAX / 4096) continue;
        uint64_t length = entry->pages * 4096;
        uint64_t offset = address - entry->phys;
        if (offset <= length && wanted <= length - offset) return 1;
    }
    return 0;
}

static int context_mapped(EvidenceBoot *boot,uintptr_t address)
{
    size_t size = 0, key = 0, stride = 0;
    uint32_t version = 0;
    Status rc = boot->memory_map(&size,NULL,&key,&stride,&version);
    if (rc != EFI_BUFFER_TOO_SMALL || !size || size > 1024 * 1024) return 0;
    size += 4096;
    void *map = NULL;
    if (boot->allocate_pool(4,size,&map) || !map) return 0;
    rc = boot->memory_map(&size,map,&key,&stride,&version);
    int result = !rc && mapped_data(map,size,stride,address,0x7f2d);
    boot->free_pool(map);
    return result;
}

typedef struct { uint8_t base_clock, gear; } ProviderFlags;

static int read_provider_flags(struct SystemTable *table,uintptr_t image_base,ProviderFlags *flags)
{
    struct Console *out = table->console;
    print(out,L"\r\nProcMitAttrib source record (before Setup's copy)\r\n");
    if (!image_base) {
        print(out,L"Source record skipped. Loaded provider was not verified.\r\n");
        return 0;
    }
    void *interface = NULL;
    Status rc = table->boot->locate_protocol(&capability_protocol_guid,NULL,&interface);
    hex_line(out,L"Setup capability protocol lookup: ",rc,16);
    if (rc || !interface) return 0;
    EvidenceBoot *boot = (EvidenceBoot *)table->boot;
    if (!context_mapped(boot,(uintptr_t)interface)) {
        print(out,L"Source record skipped. Context is outside a verified firmware data allocation.\r\n");
        return 0;
    }
    const uint8_t *ctx = interface;
    if (little_qword(ctx) != image_base + 0xeb04 ||
        !equal_bytes(ctx + 8,(const uint8_t *)&capability_protocol_guid,16) ||
        little_qword(ctx + 0x280) != image_base + 0x264f4) {
        print(out,L"Source record skipped. Context dispatch pointers did not match the traced build.\r\n");
        return 0;
    }
    flags->base_clock = ctx[0x7f2b];
    flags->gear = ctx[0x7f2c];
    hex_line(out,L"Provider[7F2B] -> ProcMitAttrib[07]: ",flags->base_clock,2);
    hex_line(out,L"Provider[7F2C] -> ProcMitAttrib[08]: ",flags->gear,2);
    hex_line(out,L"Provider[7F1D] gear-rejection flag: ",ctx[0x7f1d],2);
    print(out,L"  Raw provider bytes at offsets 6954 through 6963 (two clock records)\r\n");
    dump_bytes(out,ctx,0x6954,0x10);
    print(out,L"  Raw provider bytes at offsets 7F1C through 7F2C (clock capability and adjacent flags)\r\n");
    dump_bytes(out,ctx,0x7f1c,0x11);
    for (unsigned slot = 0; slot < 2; ++slot) {
        unsigned offset = 0x6954 + 8 * slot;
        uint32_t marker = (uint32_t)little_qword(ctx + offset);
        print(out,L"  Clock record "); hex_value(out,slot,1);
        hex_line(out,L" detection marker: ",marker,8);
        if (marker != 0x12345678) continue;
        unsigned address = ctx[offset + 4];
        hex_line(out,L"    stored 8-bit SMBus address: ",address,2);
        hex_line(out,L"    7-bit SMBus address: ",address >> 1,2);
    }
    return 1;
}

static const char *smbios_string(const uint8_t *record, unsigned field)
{
    if (!record || record[1] <= field || !record[field]) return NULL;
    const char *strings = (const char *)record + record[1];
    size_t offset = 0;
    for (unsigned index = 1; offset < 256 && strings[offset]; ++index) {
        size_t start = offset;
        while (offset < 256 && strings[offset]) ++offset;
        if (offset == 256) return NULL;
        if (index == record[field]) return strings + start;
        ++offset;
    }
    return NULL;
}

static void log_smbios_string(struct Console *out,const wchar_t *label,const char *value)
{
    wchar_t line[65];
    unsigned i = 0;
    print(out,label);
    if (value) for (; i < 64 && value[i]; ++i)
        line[i] = value[i] >= ' ' && value[i] <= '~' ? (wchar_t)value[i] : L'?';
    line[i] = 0;
    print(out,value ? line : L"unavailable");
    print(out,L"\r\n");
}

static int board_identity(struct SystemTable *table)
{
    void *interface = NULL;
    Status rc = table->boot->locate_protocol(&smbios_guid,NULL,&interface);
    if (rc || !interface) {
        hex_line(table->console,L"SMBIOS protocol lookup status: ",rc,16);
        return 0;
    }
    const Smbios *smbios = interface;
    uint16_t handle = 0xfffe;
    uint8_t type = 0;
    const uint8_t *record = NULL;
    if (!smbios->next(smbios,&handle,&type,&record,NULL)) {
        log_smbios_string(table->console,L"BIOS version: ",smbios_string(record,5));
        log_smbios_string(table->console,L"BIOS date: ",smbios_string(record,8));
    }
    handle = 0xfffe;
    type = 2;
    if (smbios->next(smbios,&handle,&type,&record,NULL)) return 0;
    const char *model = smbios_string(record,5);
    log_smbios_string(table->console,L"Baseboard product: ",model);
    log_smbios_string(table->console,L"Baseboard version: ",smbios_string(record,6));
    if (!model) return 0;
    if (model[0] == 'G' && model[1] == 'A' && model[2] == '-') model += 3;
    const char *expected = "X99-UD4P";
    while (*expected && *model == *expected) { ++model; ++expected; }
    return !*expected && (!*model || *model == '-' || *model == ' ');
}

static int clock_signature(const uint8_t *data, size_t size)
{
    return size >= 8 && (data[0] & 0xbc) == 0x80 &&
           (data[3] & 0xfc) == 0xe0 && (data[7] & 0x0f) == 0x01;
}


enum { HOST_STATUS = 0, HOST_CONTROL = 2, HOST_COMMAND = 3, HOST_ADDRESS = 4,
       HOST_DATA = 5, BLOCK_DATA = 7, AUX_CONTROL = 13 };
enum { HOST_BUSY = 0x01, HOST_INTERRUPT = 0x02, HOST_ERRORS = 0x1c,
       HOST_IN_USE = 0x40, HOST_BYTE_DONE = 0x80 };
enum { SMBUS_READ_BYTE = 4, SMBUS_READ_BLOCK = 8 };

static uint8_t port_read(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %w1, %0" : "=a"(value) : "d"(port));
    return value;
}

static void port_write(uint16_t port,uint8_t value)
{
    __asm__ volatile("outb %0, %w1" : : "a"(value),"d"(port));
}

static unsigned x99_smbus_base(struct SystemTable *table)
{
    struct Console *out = table->console;
    void *interface = NULL;
    Status rc = table->boot->locate_protocol(pci_root_protocol,NULL,&interface);
    if (rc || !interface) return 0;
    struct PciRoot *root = interface;
    const uint64_t pci = UINT64_C(0x001f0300);
    uint32_t id, cmd, bar, config;
    if (root->pci_read(root,2,pci,1,&id) ||
        root->pci_read(root,2,pci+4,1,&cmd) ||
        root->pci_read(root,2,pci+0x20,1,&bar) ||
        root->pci_read(root,2,pci+0x40,1,&config)) return 0;
    hex_line(out,L"X99 SMBus PCI vendor/device: ",id,8);
    hex_line(out,L"X99 SMBus PCI command: ",cmd & 0xffff,4);
    hex_line(out,L"X99 SMBus host config: ",config & 0xff,2);
    hex_line(out,L"X99 SMBus I/O BAR: ",bar,8);
    /* Require the existing host I/O decode and ordinary SMBus mode, without SMI delivery. */
    if (id != 0x8d228086 || !(cmd & 1) || (config & 7) != 1 || !(bar & 1) ||
        (bar & ~0xffffu)) return 0;
    return bar & 0xffe0;
}

static Status host_read(EvidenceBoot *boot,unsigned base,unsigned address,
                        unsigned command,unsigned operation,size_t *length,uint8_t *buffer)
{
    const Status busy = UINT64_C(0x8000000000000006), timeout = UINT64_C(0x8000000000000012);
    unsigned status = port_read((uint16_t)(base + HOST_STATUS));
    if (status & HOST_IN_USE) return busy;
    if (status & (HOST_BUSY | HOST_INTERRUPT | HOST_ERRORS | HOST_BYTE_DONE)) {
        port_write((uint16_t)(base + HOST_STATUS),HOST_IN_USE);
        return busy;
    }
    uint8_t saved_control = port_read((uint16_t)(base + HOST_CONTROL));
    uint8_t saved_aux = port_read((uint16_t)(base + AUX_CONTROL));
    uint8_t saved_cmd = port_read((uint16_t)(base + HOST_COMMAND));
    uint8_t saved_addr = port_read((uint16_t)(base + HOST_ADDRESS));
    int block = operation == SMBUS_READ_BLOCK;
    port_write((uint16_t)(base + AUX_CONTROL),(saved_aux & ~3u) | (block ? 2u : 0u));
    port_write((uint16_t)(base + HOST_ADDRESS),(uint8_t)((address << 1) | 1));
    port_write((uint16_t)(base + HOST_COMMAND),(uint8_t)command);
    port_write((uint16_t)(base + HOST_CONTROL),block ? 0x54 : 0x48);
    for (unsigned i = 0; i < 2000; ++i) {
        status = port_read((uint16_t)(base + HOST_STATUS));
        if (!(status & HOST_BUSY) && (status & (HOST_INTERRUPT | HOST_ERRORS))) break;
        boot->stall(25);
    }
    Status rc = 0;
    if (!(status & HOST_INTERRUPT) || (status & (HOST_BUSY | HOST_ERRORS)))
        rc = status & HOST_ERRORS ? EFI_DEVICE_ERROR : timeout;
    if (status & HOST_BUSY) {
        port_write((uint16_t)(base + HOST_CONTROL),2);
        boot->stall(1000);
        status = port_read((uint16_t)(base + HOST_STATUS));
        port_write((uint16_t)(base + HOST_CONTROL),saved_control & 0xbd);
        if (status & HOST_BUSY) {
            port_write((uint16_t)(base + HOST_STATUS),HOST_IN_USE);
            return timeout;
        }
    }
    if (!rc && block) {
        unsigned count = port_read((uint16_t)(base + HOST_DATA));
        if (!count || count > *length || count > 32) rc = EFI_DEVICE_ERROR;
        else {
            (void)port_read((uint16_t)(base + HOST_CONTROL));
            for (unsigned i = 0; i < count; ++i)
                buffer[i] = port_read((uint16_t)(base + BLOCK_DATA));
            *length = count;
        }
    } else if (!rc) {
        buffer[0] = port_read((uint16_t)(base + HOST_DATA));
        *length = 1;
    }
    port_write((uint16_t)(base + HOST_CONTROL),saved_control & 0xbd);
    port_write((uint16_t)(base + AUX_CONTROL),saved_aux);
    port_write((uint16_t)(base + HOST_ADDRESS),saved_addr);
    port_write((uint16_t)(base + HOST_COMMAND),saved_cmd);
    port_write((uint16_t)(base + HOST_STATUS),
               HOST_IN_USE | (status & (HOST_INTERRUPT | HOST_ERRORS | HOST_BYTE_DONE)));
    return rc;
}

static void inspect_external_clock(struct SystemTable *table,int board_matches)
{
    struct Console *out = table->console;
    if (!board_matches) {
        print(out,L"Clock-device reads skipped because the baseboard identity could not be confirmed.\r\n");
        return;
    }
    void *interface = NULL;
    Status status = table->boot->locate_protocol(&smbus_guid,NULL,&interface);
    hex_line(out,L"SMBus host-controller protocol status: ",status,16);
    const SmBus *smbus = status ? NULL : interface;
    EvidenceBoot *boot = (EvidenceBoot *)table->boot;
    unsigned base = x99_smbus_base(table);
    if (!smbus && !base) {
        print(out,L"Clock readback unavailable through firmware SMBus or the active X99 host.\r\n");
        return;
    }
    print(out,smbus ? L"Reading through firmware SMBus protocol.\r\n" :
                      L"Reading through the X99 SMBus host using read transactions.\r\n");
    unsigned responded = 0, block_matches = 0, byte_matches = 0;
    for (unsigned address = 0x69; address <= 0x6f; ++address) {
        uint8_t block[32] = {0};
        size_t length = sizeof(block);
        status = smbus ? smbus->execute(smbus,address,0,SMBUS_READ_BLOCK,0,&length,block) :
                         host_read(boot,base,address,0,SMBUS_READ_BLOCK,&length,block);
        hex_value(out,address,2);
        hex_line(out,L" SMBus ReadBlock command 00 status: ",status,16);
        if (!smbus && (status == UINT64_C(0x8000000000000006) ||
                       status == UINT64_C(0x8000000000000012))) break;
        if (status) continue;
        hex_line(out,L"  Block length (hex): ",length,4);
        if (!length || length > sizeof(block)) continue;
        ++responded;
        dump_bytes(out,block,0,(unsigned)length);
        int block_match = clock_signature(block,length);
        if (block_match) ++block_matches;
        print(out,block_match ? L"  Block matches the firmware signature.\r\n" :
                                L"  Block does not match the firmware signature.\r\n");

        static const uint8_t commands[] = {0,3,7,8};
        uint8_t direct[9] = {0};
        unsigned completed = 0;
        for (unsigned i = 0; i < sizeof(commands); ++i) {
            unsigned command = commands[i];
            length = 1;
            status = smbus ? smbus->execute(smbus,address,command,SMBUS_READ_BYTE,0,&length,&direct[command]) :
                             host_read(boot,base,address,command,SMBUS_READ_BYTE,&length,&direct[command]);
            print(out,L"  ReadByte command "); hex_value(out,command,2);
            hex_line(out,L" status: ",status,16);
            if (!status && length == 1) {
                completed |= 1u << i;
                hex_line(out,L"    value: ",direct[command],2);
            }
            if (!smbus && (status == UINT64_C(0x8000000000000006) ||
                           status == UINT64_C(0x8000000000000012))) break;
        }
        int byte_match = (completed & 7) == 7 && clock_signature(direct,sizeof(direct));
        if (byte_match) ++byte_matches;
        print(out,(completed & 7) != 7 ? L"  Byte signature incomplete.\r\n" :
                  byte_match ? L"  Individual byte reads match the signature.\r\n" :
                               L"  Individual byte reads do not match the signature.\r\n");
        if ((block_match || byte_match) && (completed & 8))
            print(out,(direct[8] & 0x1f) == 0x1f ? L"  Callback's five-bit pattern is present.\r\n" :
                                                   L"  Callback's five-bit pattern is absent.\r\n");
        if (!smbus && (status == UINT64_C(0x8000000000000006) ||
                       status == UINT64_C(0x8000000000000012))) break;
    }
    hex_line(out,L"Clock candidate addresses with responses: ",responded,2);
    hex_line(out,L"Clock signatures matched by block read: ",block_matches,2);
    hex_line(out,L"Clock signatures matched by individual byte reads: ",byte_matches,2);
}
