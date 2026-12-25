/* x64 UEFI application for the GA-X99-UD4P Chipset ICC page. */
#include <stddef.h>
#include <stdint.h>

typedef uint64_t Status;
typedef struct { uint32_t a; uint16_t b, c; uint8_t d[8]; } Guid;
typedef struct Console Console;
struct Console { void *reset; Status (*print)(Console *, const wchar_t *); };
typedef struct {
    uint8_t prefix[0x40];
    Status (*allocate)(unsigned, size_t, void **);
    Status (*release)(void *);
    uint8_t before_wait[0x10];
    Status (*wait)(size_t, void **, size_t *);
    uint8_t reserved[0xd8];
    Status (*locate)(const Guid *, void *, void **);
} Boot;
typedef struct { uint16_t scan, unicode; } Key;
typedef struct Input Input;
struct Input { void *reset; Status (*read)(Input *, Key *); void *event; };
typedef struct { uint8_t prefix[0x48]; Status (*get)(const wchar_t *, const Guid *, uint32_t *, size_t *, void *); } Runtime;
typedef struct {
    uint8_t prefix[0x30];
    Input *input;
    void *console_handle;
    Console *console;
    uint8_t reserved[0x10];
    Runtime *runtime;
    Boot *boot;
} System;
typedef struct Database Database;
struct Database {
    void *new_list, *remove, *update;
    Status (*list)(Database *, uint8_t, const Guid *, size_t *, void **);
    Status (*export_list)(Database *, void *, size_t *, void *);
};
_Static_assert(offsetof(Boot, locate) == 0x140 && offsetof(System, boot) == 0x60, "x64 UEFI ABI");
static const Guid database_id = {0xef9fc172,0xa1b2,0x4693,{0xb3,0x27,0x6d,0x32,0xfc,0x41,0x60,0x42}};
static const Guid chipset = {0xec87d643,0xeba4,0x4bb5,{0xa1,0xe5,0x3f,0x3e,0x36,0xb2,0x0d,0xa9}};
static const Guid *volatile target = &chipset;
#define EFI_ERROR_CODE(n) ((1ULL << 63) | (n))

static int matches(const uint8_t *bytes)
{
    for (unsigned i = 0; i < sizeof(Guid); ++i)
        if (bytes[i] != ((const uint8_t *)&chipset)[i]) return 0;
    return 1;
}


_Static_assert(offsetof(Boot, wait) == 0x60 && offsetof(System, runtime) == 0x58, "UEFI services");
typedef struct { unsigned parent, general, icc, question, incoming, to_general, to_icc, failed; } Report;

static uint16_t word(const uint8_t *p) { return p[0] | ((uint16_t)p[1] << 8); }

static int inspect(const uint8_t *data, size_t size, Report *r)
{
    if (size < 20) return 0;
    for (size_t p = 20; p < size;) {
        if (size - p < 4) return 0;
        size_t len = data[p] | (data[p+1] << 8) | (data[p+2] << 16);
        if (len < 4 || len > size - p) return 0;
        if (data[p+3] == 2) {
            int local = 0;
            uint16_t form = 0;
            for (size_t i = p + 4; i < p + len;) {
                const uint8_t *op = data+i;
                if (p+len-i < 2) return 0;
                unsigned n = op[1] & 127;
                if (n < 2 || n > p+len-i) return 0;
                if (op[0] == 0x0e && n >= 18) {
                    local = matches(op+2);
                    form = 0;
                } else if ((op[0] == 1 || op[0] == 0x5d) && n >= 6) {
                    form = word(op+2);
                    if (local && form == 0x11) r->parent = 1;
                    if (local && form == 0x12) r->general = 1;
                    if (local && form == 0x15) r->icc = 1;
                } else if (local && form == 0x15 && op[0] == 5 && n >= 13 &&
                           word(op+6) == 0x10b5 && word(op+8) == 1 && word(op+10) == 0x1301) {
                    r->question = 1;
                } else if (op[0] == 0x0f && n >= 15) {
                    int destination = local;
                    if (n >= 33) {
                        unsigned any = 0;
                        for (unsigned j = 17; j < 33; ++j) any |= op[j];
                        if (any) destination = matches(op+17);
                    }
                    if (destination) {
                        uint16_t id = word(op+13);
                        if (id == 0x11 && !(local && form == 0x11)) r->incoming++;
                        if (local && form == 0x11 && id == 0x12) r->to_general = 1;
                        if (local && form == 0x12 && id == 0x15) r->to_icc = 1;
                    }
                }
                i += n;
            }
        }
        p += len;
    }
    return 1;
}

static void number(System *s, const wchar_t *label, size_t value)
{
    wchar_t buf[23] = {0};
    size_t pos = 20;
    buf[pos] = L'\r'; buf[pos+1] = L'\n';
    do { buf[--pos] = L"0123456789ABCDEF"[value & 15]; value >>= 4; } while (value);
    s->console->print(s->console,label);
    s->console->print(s->console,buf+pos);
}

static Status scan(System *s, Report *r)
{
    void *iface = NULL, *storage = NULL;
    Status rc = s->boot->locate(&database_id,NULL,&iface);
    if (rc) return rc;
    Database *db = iface;
    size_t bytes = 0;
    rc = db->list(db,2,NULL,&bytes,NULL);
    if (rc != EFI_ERROR_CODE(5)) return rc ? rc : EFI_ERROR_CODE(14);
    rc = s->boot->allocate(4,bytes,&storage);
    if (rc) return rc;
    rc = db->list(db,2,NULL,&bytes,storage);
    if (!rc) {
        void **handles = storage;
        for (size_t i = 0; i < bytes/sizeof(*handles); ++i) {
            size_t size = 0;
            void *data = NULL;
            if (db->export_list(db,handles[i],&size,NULL) != EFI_ERROR_CODE(5) ||
                s->boot->allocate(4,size,&data)) { ++r->failed; continue; }
            if (db->export_list(db,handles[i],&size,data) || !inspect(data,size,r)) ++r->failed;
            s->boot->release(data);
        }
    }
    s->boot->release(storage);
    return rc;
}

static void navigation(System *s, const Report *r)
{
    s->console->print(s->console,L"Live HII forms and direct links (1 = found, 0 = absent in scan)\r\n");
    number(s,L"Server ME Debug form: ",r->parent);
    number(s,L"Server ME General form: ",r->general);
    number(s,L"Override ICC Clock Enables form: ",r->icc);
    number(s,L"DMI/PEG Ratio question: ",r->question);
    number(s,L"Direct incoming links to Server ME Debug (hex count): ",r->incoming);
    number(s,L"Debug -> General link: ",r->to_general);
    number(s,L"General -> Override ICC link: ",r->to_icc);
    number(s,L"Package lists skipped or incomplete (hex count): ",r->failed);
}

static void divider(System *s)
{
    static uint8_t setup[0x17cd];
    size_t size = sizeof(setup);
    Status rc = s->runtime->get(L"IntelSetup",target,NULL,&size,setup);
    if (rc || size != sizeof(setup)) {
        number(s,L"IntelSetup status (hex): ",rc);
        number(s,L"IntelSetup size (expected 17CD hex): ",size);
        return;
    }
    static const wchar_t *const ratios[] = {L"5:5\r\n",L"5:4\r\n",L"5:3\r\n",L"5:2\r\n"};
    s->console->print(s->console,L"Saved DMI/PEG divider: ");
    unsigned v = setup[0x1301];
    if (v < 4) s->console->print(s->console,ratios[v]);
    else number(s,L"unknown encoding 0x",v);
    number(s,L"ICC override checkbox: ",setup[0x12eb]);
    number(s,L"DMI block visibility gate: ",setup[0x1304]);
    number(s,L"DMI/PEG row visibility gate: ",setup[0x130d]);
    number(s,L"ICC edit gate: ",setup[0x1311]);
}

void log_icc_navigation(void *table)
{
    System *system = table;
    Report report = {0};
    Status status = scan(system, &report);
    if (status)
        number(system, L"HII scan status: 0x", status);
    else
        navigation(system, &report);
}

Status efi_main(void *image, System *s)
{
    (void)image;
    Report report = {0};
    s->console->print(s->console,L"GA-X99-UD4P ICC viewer (read-only)\r\n");
    Status scan_status = scan(s,&report);
    Status rc = scan_status;
    if (rc) number(s,L"HII scan status: 0x",rc);
    else navigation(s,&report);
    for (;;) {
        s->console->print(s->console,L"\r\n1 Navigation   2 Divider and gates   Q Exit\r\n");
        Key key;
        size_t index;
        rc = s->boot->wait(1,&s->input->event,&index);
        if (rc) return rc;
        rc = s->input->read(s->input,&key);
        if (rc == EFI_ERROR_CODE(6)) continue;
        if (rc) return rc;
        if (key.unicode == L'q' || key.unicode == L'Q' || key.scan == 0x17) return 0;
        if (key.unicode == L'1') {
            if (scan_status) number(s,L"HII scan status: 0x",scan_status);
            else navigation(s,&report);
        }
        if (key.unicode == L'2') divider(s);
    }
}
