
/* Read clock-related fields from the F23c GUID extension HOB. DXE can refresh this data. */
struct ConfigurationEntry {
    struct Guid guid;
    const void *data;
};
static const struct Guid hob_list_guid =
    {0x7739f24c,0x93d7,0x11d4,{0x9a,0x3a,0x00,0x90,0x27,0x3f,0xc1,0x4d}};
static const struct Guid clock_hob_guid =
    {0x9ebf6cc1,0xb7cd,0x4d6d,{0xaa,0xc9,0x66,0x57,0x55,0x18,0x3a,0x18}};

static uint64_t handoff_word(const uint8_t *p,unsigned width)
{
    uint64_t value = 0;
    for (unsigned i=0;i<width;++i) value |= (uint64_t)p[i] << (i*8);
    return value;
}

static int handoff_guid_matches(const uint8_t *bytes,const struct Guid *guid)
{
    const uint8_t *expected = (const uint8_t *)guid;
    for (unsigned i=0;i<16;++i) if (bytes[i] != expected[i]) return 0;
    return 1;
}

static const uint8_t *handoff_list(const struct SystemTable *table)
{
    if (table->config_count > 1024 || !table->config_table) return NULL;
    const struct ConfigurationEntry *entries = table->config_table;
    for (size_t i=0;i<table->config_count;++i)
        if (handoff_guid_matches((const uint8_t *)&entries[i].guid,&hob_list_guid))
            return entries[i].data;
    return NULL;
}

typedef struct {
    const uint8_t *clock;
    unsigned length;
    uint32_t boot_mode;
    unsigned matches;
} HandoffResult;


enum HandoffScan { HANDOFF_VALID, HANDOFF_BAD_HEADER, HANDOFF_BAD_RECORD, HANDOFF_NO_END };

static enum HandoffScan scan_handoffs(const uint8_t *list,size_t size,HandoffResult *result,size_t *stop)
{
    *stop = 0;
    if (!list || size < 0x38 || handoff_word(list,2) != 1 ||
        handoff_word(list+2,2) < 0x38) return HANDOFF_BAD_HEADER;
    result->boot_mode = (uint32_t)handoff_word(list+0xc,4);
    size_t offset = 0;
    for (; size - offset >= 8;) {
        *stop = offset;
        const uint8_t *record = list+offset;
        unsigned type = (unsigned)handoff_word(record,2);
        unsigned length = (unsigned)handoff_word(record+2,2);
        if (length < 8 || length > size-offset || (length & 7))
            return HANDOFF_BAD_RECORD;
        if (type == 0xffff)
            return length == 8 ? HANDOFF_VALID : HANDOFF_BAD_RECORD;
        if (type == 4 && length >= 24 && handoff_guid_matches(record+8,&clock_hob_guid)) {
            result->clock = record;
            result->length = length;
            ++result->matches;
        }
        offset += length;
    }
    *stop = offset;
    return HANDOFF_NO_END;
}

#define HANDOFF_EFI_BUFFER_TOO_SMALL UINT64_C(0x8000000000000005)

static size_t handoff_scan_bound(struct BootServices *boot,const void *list)
{
    size_t bytes = 0, stride = 0, key = 0;
    uint32_t version = 0;
    Status st = boot->get_memory_map(&bytes,NULL,&key,&stride,&version);
    if (st != HANDOFF_EFI_BUFFER_TOO_SMALL || !bytes || bytes > 1024*1024 ||
        stride < 40 || stride > 4096) {
        hex_line(L"Memory map sizing status: ",st,16,1);
        return 0;
    }
    bytes += 8*stride;
    void *memory_map = NULL;
    st = boot->allocate_pool(4,bytes,&memory_map);
    if (st || !memory_map) {
        hex_line(L"Memory map allocation status: ",st,16,1);
        return 0;
    }
    st = boot->get_memory_map(&bytes,memory_map,&key,&stride,&version);
    size_t bound = 0;
    uintptr_t address = (uintptr_t)list;
    if (!st && stride >= 40) {
        const uint8_t *descriptors = memory_map;
        for (size_t offset=0;bytes-offset >= stride;offset += stride) {
            const uint8_t *descriptor=descriptors+offset;
            unsigned type=(unsigned)handoff_word(descriptor,4);
            if (type != 2 && type != 4 && type != 6 && type != 9 && type != 10) continue;
            uint64_t physical = handoff_word(descriptor+8,8);
            uint64_t pages = handoff_word(descriptor+24,8);
            if (address < physical || pages > UINT64_MAX/4096) continue;
            uint64_t length=pages*4096, displacement=address-physical;
            if (displacement >= length) continue;
            bound=(size_t)(length-displacement);
            hex_line(L"Handoff mapping type: ",type,2,0);
            break;
        }
    } else hex_line(L"Memory map read status: ",st,16,1);
    boot->free_pool(memory_map);
    const size_t limit=16*1024*1024;
    return bound > limit ? limit : bound;
}

static void log_handoff(const struct SystemTable *table)
{
    tee(L"\r\n[Firmware handoff]\r\n");
    const uint8_t *list = handoff_list(table);
    if (!list) {
        tee(L"HOB list entry unavailable in the UEFI configuration table.\r\n");
        return;
    }
    size_t extent = handoff_scan_bound(table->boot,list);
    if (extent < 0x38) {
        tee(L"HOB list address is outside a verified firmware data range.\r\n");
        return;
    }
    uintptr_t recorded_end = (uintptr_t)handoff_word(list+0x30,8);
    uintptr_t start = (uintptr_t)list;
    tee(recorded_end >= start && recorded_end - start < extent ?
        L"PHIT end pointer falls within the mapped scan range.\r\n" :
        L"PHIT end pointer is outside the mapped scan range. Walking record lengths to the end marker.\r\n");
    HandoffResult report = {0};
    size_t stop = 0;
    enum HandoffScan status = scan_handoffs(list,extent,&report,&stop);
    if (status != HANDOFF_VALID) {
        hex_line(L"HOB scan stop offset: ",stop,8,1);
        tee(status == HANDOFF_BAD_HEADER ? L"Missing or invalid PHIT header.\r\n" :
            status == HANDOFF_BAD_RECORD ? L"Malformed or out-of-range HOB record.\r\n" :
                                           L"HOB end marker not found within the mapped range.\r\n");
        return;
    }
    hex_line(L"PHIT boot mode: ",report.boot_mode,8,1);
    hex_line(L"Matching clock handoff records: ",report.matches,4,1);
    if (report.matches != 1) return;
    hex_line(L"Clock HOB length: ",report.length,4,1);
    if (report.length < 0x23fc || report.length > 0x2400) {
        tee(L"Handoff layout does not match the traced F23c record.\r\n");
        return;
    }
    const uint8_t *p = report.clock;
    hex_line(L"HOB[06C9] gear rejection byte: ",p[0x6c9],2,1);
    hex_line(L"HOB[06D7] base-clock capability: ",p[0x6d7],2,1);
    hex_line(L"HOB[06D8] gear capability: ",p[0x6d8],2,1);
    uint32_t flags = (uint32_t)handoff_word(p+0x23cc,4);
    hex_line(L"HOB[23CC] clock-path flags: ",flags,8,1);
    hex_line(L"  bit 11 (set on entry toward H_GS write): ",(flags>>11)&1,1,1);
    hex_line(L"HOB[23F4] stage record: ",handoff_word(p+0x23f4,4),8,0);
    hex_line(L"HOB[23F8] ancillary record bytes: ",handoff_word(p+0x23f8,4),8,0);
    tee(L"These are retained handoff bytes. DXE can rewrite the same fields.\r\n");
}
