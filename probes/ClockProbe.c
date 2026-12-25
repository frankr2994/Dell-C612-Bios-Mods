
/* Reuse the board-specific register checks and x64 UEFI console definitions. */
#define efi_main bclk_probe_main
#include "BclkProbe.c"
#undef efi_main

void log_icc_navigation(void *table);

typedef struct File File;
struct File {
    uint64_t revision;
    Status (*open)(File *, File **, const wchar_t *, uint64_t, uint64_t);
    Status (*close)(File *);
    void *delete_file, *read;
    Status (*write)(File *, size_t *, const void *);
    void *get_pos, *set_pos, *get_info, *set_info;
    Status (*flush)(File *);
};
typedef struct Volume Volume;
struct Volume { uint64_t revision; Status (*open_volume)(Volume *, File **); };
typedef struct {
    uint8_t before_device[0x18];
    void *device;
    const uint8_t *file_path;
    void *reserved;
    uint32_t load_options_size;
    void *load_options;
    const uint8_t *image_base;
    uint64_t image_size;
} LoadedImage;
typedef Status (*HandleProtocol)(void *, const struct Guid *, void **);
typedef struct {
    uint8_t before_handle_protocol[0x98];
    HandleProtocol handle_protocol;
} MediaBootServices;

_Static_assert(offsetof(LoadedImage, device) == 0x18 && offsetof(LoadedImage, image_base) == 0x40 &&
               offsetof(LoadedImage, image_size) == 0x48 && offsetof(File, write) == 0x28 &&
               offsetof(File, flush) == 0x50, "x64 media protocol layout");

static const struct Guid loaded_image_guid = {0x5b1b31a1,0x9562,0x11d2,{0x8e,0x3f,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct Guid file_system_guid = {0x964e5b22,0x6459,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct Guid icc_data_guid = {0x64192dca,0xd034,0x49d2,{0xa6,0xde,0x65,0xa8,0x29,0xeb,0x4c,0x74}};
static const struct Guid *volatile loaded_image_protocol = &loaded_image_guid;

typedef struct { const wchar_t *name; struct Guid guid; size_t size; } CatalogStore;
typedef struct {
    const wchar_t *form_set, *form, *prompt;
    unsigned id;
    int store;
    unsigned offset, width;
    uint64_t prior;
    unsigned has_prior;
    unsigned first_rule, rule_count;
} CatalogQuestion;

enum ExprOp { EXPR_UNKNOWN, EXPR_VALUE, EXPR_QUESTION, EXPR_NOT, EXPR_AND, EXPR_OR,
              EXPR_EQ, EXPR_NE, EXPR_GT, EXPR_GE, EXPR_LT, EXPR_LE };
typedef struct { enum ExprOp op; uint64_t value; } ExprToken;
typedef struct { unsigned id; int index; } RuleReference;
typedef struct {
    const wchar_t *text;
    const ExprToken *tokens;
    unsigned token_count;
    const RuleReference *refs;
    unsigned ref_count;
} CatalogRule;
#include "ClockCatalog.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define EFI_NOT_FOUND UINT64_C(0x800000000000000e)
#define EFI_DEVICE_ERROR UINT64_C(0x8000000000000007)
#define EFI_LOAD_ERROR UINT64_C(0x8000000000000001)

static File *log_file;
static Status log_status;
static size_t pending;
static char output_buffer[4096];
static wchar_t filename[] = L"CLOCK-000.TXT";
static uint8_t snapshots[COUNT(catalog_stores)][0x17cd];
static unsigned readable[COUNT(catalog_stores)];

static void flush_buffer(void)
{
    if (pending && !log_status) {
        size_t written = pending;
        log_status = log_file->write(log_file, &written, output_buffer);
        if (!log_status && written != pending) log_status = EFI_DEVICE_ERROR;
    }
    pending = 0;
}

static Status log_text(struct Console *console, const wchar_t *text)
{
    (void)console;
    for (; *text && !log_status; ++text) {
        output_buffer[pending++] = *text < 128 ? (char)*text : '?';
        if (pending == sizeof(output_buffer)) flush_buffer();
    }
    return log_status;
}

static Status open_log(void *image, struct SystemTable *table)
{
    HandleProtocol handle = ((MediaBootServices *)table->boot)->handle_protocol;
    void *interface = NULL;
    Status status = handle(image, loaded_image_protocol, &interface);
    if (status || !interface) return status ? status : EFI_LOAD_ERROR;
    void *device = ((LoadedImage *)interface)->device;
    status = handle(device, &file_system_guid, &interface);
    if (status || !interface) return status ? status : EFI_LOAD_ERROR;
    Volume *volume = interface;
    File *root = NULL;
    status = volume->open_volume(volume, &root);
    if (status) return status;

    for (unsigned i = 0; i < 1000; ++i) {
        filename[6] = L'0' + i / 100;
        filename[7] = L'0' + i / 10 % 10;
        filename[8] = L'0' + i % 10;
        File *existing = NULL;
        status = root->open(root, &existing, filename, 1, 0);
        if (status == EFI_NOT_FOUND) {
            status = root->open(root, &log_file, filename, UINT64_C(0x8000000000000003), 0);
            break;
        }
        if (status) break;
        existing->close(existing);
        status = EFI_LOAD_ERROR;
    }
    root->close(root);
    return status;
}

static void hex_value(struct Console *out, uint64_t value, unsigned digits)
{
    wchar_t buffer[17];
    for (unsigned i = 0; i < digits; ++i)
        buffer[i] = L"0123456789ABCDEF"[(value >> ((digits - i - 1) * 4)) & 15];
    buffer[digits] = 0;
    print(out, buffer);
}

static void dump_bytes(struct Console *out, const uint8_t *data, unsigned start, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        if (i % 16 == 0) {
            hex_value(out, start + i, 4);
            print(out, L"  ");
        }
        hex_value(out, data[start + i], 2);
        print(out, (i % 16 == 15 || i + 1 == count) ? L"\r\n" : L" ");
    }
}

#include "ClockEvidence.h"

static void read_stores(struct SystemTable *t)
{
    struct Console *out = t->console;
    for (unsigned i = 0; i < COUNT(catalog_stores); ++i) {
        const CatalogStore *store = &catalog_stores[i];
        size_t size = sizeof(snapshots[i]);
        uint32_t attrs = 0;
        Status status = t->runtime->get_variable(store->name, &store->guid, &attrs, &size, snapshots[i]);
        print(out, store->name);
        hex_line(out, L" size: ", size, 4);
        hex_line(out, L"  status: ", status, 16);
        if (status || size != store->size) continue;
        readable[i] = 1;
        hex_line(out, L"  attributes: ", attrs, 8);
        if (size <= 0x40) dump_bytes(out, snapshots[i], 0, (unsigned)size);
        if (size == 0x17cd) {
            print(out,L"  IntelSetup ICC window\r\n");
            dump_bytes(out, snapshots[i], 0x12e0, 0x40);
            const uint8_t *bytes = snapshots[i];
            hex_line(out,L"  ICC outer hide input Q0CDE / IntelSetup[1313]: ",bytes[0x1313],2);
            print(out,bytes[0x1313] == 2 ? L"  Outer ICC suppression condition is false.\r\n" :
                                          L"  Outer ICC suppression condition is true.\r\n");
            if (!bytes[0x12eb]) print(out,L"  ICC override checkbox is off; outer GrayOutIf applies.\r\n");
        }
    }
    uint8_t cached[0x1e];
    size_t size = sizeof(cached);
    Status status = t->runtime->get_variable(L"IccData", &icc_data_guid, NULL, &size, cached);
    hex_line(out,L"IccData status: ",status,16);
    hex_line(out,L"IccData size: ",size,4);
    if (!status && size == sizeof(cached)) {
        dump_bytes(out, cached, 0, sizeof(cached));
        hex_line(out,L"IccData[09] cached divider code: ",cached[9],2);
    }
}


static int live_value(const CatalogQuestion *q, uint64_t *value)
{
    if (q->store < 0 || !readable[q->store]) return 0;
    *value = 0;
    for (unsigned i = 0; i < q->width; ++i)
        *value |= (uint64_t)snapshots[q->store][q->offset + i] << (8 * i);
    return 1;
}

static int evaluate(const CatalogRule *rule)
{
    uint64_t stack[32];
    unsigned count = 0;
    for (unsigned i = 0; i < rule->token_count; ++i) {
        const ExprToken *token = &rule->tokens[i];
        if (token->op == EXPR_UNKNOWN) return -1;
        if (token->op == EXPR_VALUE || token->op == EXPR_QUESTION) {
            if (count == COUNT(stack)) return -1;
            uint64_t value = token->value;
            if (token->op == EXPR_QUESTION &&
                (value >= COUNT(catalog_questions) ||
                 !live_value(&catalog_questions[value], &value))) return -1;
            stack[count++] = value;
        } else if (token->op == EXPR_NOT) {
            if (!count) return -1;
            stack[count - 1] = !stack[count - 1];
        } else {
            if (count < 2) return -1;
            uint64_t rhs = stack[--count], lhs = stack[count - 1];
            switch (token->op) {
            case EXPR_AND: stack[count - 1] = lhs && rhs; break;
            case EXPR_OR:  stack[count - 1] = lhs || rhs; break;
            case EXPR_EQ:  stack[count - 1] = lhs == rhs; break;
            case EXPR_NE:  stack[count - 1] = lhs != rhs; break;
            case EXPR_GT:  stack[count - 1] = lhs > rhs; break;
            case EXPR_GE:  stack[count - 1] = lhs >= rhs; break;
            case EXPR_LT:  stack[count - 1] = lhs < rhs; break;
            case EXPR_LE:  stack[count - 1] = lhs <= rhs; break;
            default: return -1;
            }
        }
    }
    return count == 1 ? stack[0] != 0 : -1;
}

static void indent(struct Console *out, unsigned depth)
{
    for (unsigned i = 0; i < depth; ++i) print(out,L"  ");
}

static void trace_question(struct Console *out, unsigned index, unsigned depth, uint8_t *visited)
{
    const CatalogQuestion *q = &catalog_questions[index];
    indent(out,depth);
    print(out,L"Q"); hex_value(out,q->id,4);
    print(out,L" "); print(out,q->prompt);
    if (q->store >= 0) {
        print(out,L" / "); print(out,catalog_stores[q->store].name);
        print(out,L"["); hex_value(out,q->offset,4); print(out,L"]");
        uint64_t value;
        if (live_value(q,&value)) {
            print(out,L" LIVE=0x"); hex_value(out,value,q->width * 2);
        } else print(out,L" LIVE=unavailable");
    } else print(out,L" (no mapped NVRAM byte)");
    if (visited[index]) {
        print(out,visited[index] == 1 ? L" [cycle]\r\n" : L" [already traced]\r\n");
        return;
    }
    print(out,q->rule_count ? L"\r\n" : L" [end of static IFR chain]\r\n");
    visited[index] = 1;
    for (unsigned i = 0; i < q->rule_count; ++i) {
        const CatalogRule *rule = &catalog_rules[q->first_rule + i];
        int result = evaluate(rule);
        indent(out,depth + 1);
        print(out,result < 0 ? L"[UNKNOWN] " : result ? L"[TRUE] " : L"[FALSE] ");
        print(out,rule->text); print(out,L"\r\n");
        for (unsigned j = 0; j < rule->ref_count; ++j) {
            const RuleReference *ref = &rule->refs[j];
            if (ref->index >= 0) {
                trace_question(out,(unsigned)ref->index,depth + 2,visited);
            } else {
                indent(out,depth + 2);
                print(out,L"Unresolved IFR input Q"); hex_value(out,ref->id,4);
                print(out,L"\r\n");
            }
        }
    }
    visited[index] = 2;
}

static void log_questions(struct Console *out)
{
    print(out,L"\r\nF23c IFR catalog. IDs are scoped to the listed form set.\r\n"
              L"IFR expressions are postfix. Compare referenced question values below.\r\n"
              L"EXPORTED refers to the earlier IntelSetup or ProcMitAttrib snapshot.\r\n");
    for (unsigned i = 0; i < COUNT(catalog_questions); ++i) {
        const CatalogQuestion *q = &catalog_questions[i];
        print(out,q->form_set); print(out,L" / "); print(out,q->form);
        print(out,L" / Q"); hex_value(out,q->id,4);
        print(out,L" "); print(out,q->prompt);
        if (q->store >= 0) {
            print(out,L" / "); print(out,catalog_stores[q->store].name);
            print(out,L"["); hex_value(out,q->offset,4); print(out,L"]");
            if (readable[q->store]) {
                uint64_t value = 0;
                for (unsigned j = 0; j < q->width; ++j)
                    value |= (uint64_t)snapshots[q->store][q->offset + j] << (j * 8);
                print(out,L" LIVE=0x"); hex_value(out,value,q->width * 2);
                if (q->has_prior && value != q->prior) print(out,L" CHANGED");
            } else print(out,L" LIVE=unavailable");
            if (q->has_prior) {
                print(out,L" EXPORTED=0x"); hex_value(out,q->prior,q->width * 2);
            }
        }
        print(out,L"\r\n");
        for (unsigned j = 0; j < q->rule_count; ++j) {
            print(out,L"  "); print(out,catalog_rules[q->first_rule + j].text); print(out,L"\r\n");
        }
    }
}


static void extended_cpu(struct Console *out)
{
    uint32_t a,b,c,d;
    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(0),"c"(0));
    if (!a || b != 0x756e6547 || c != 0x6c65746e || d != 0x49656e69) return;
    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(1),"c"(0));
    if (a != 0x406f1 || !(d & (1u << 5))) return;

    /* Keep this a read-only observation of the signature reported after CPUID. */
    uint64_t signature = read_msr(0x8b);
    hex_line(out,L"IA32_BIOS_SIGN_ID[63:32] after CPUID.1 (latch not cleared): ",signature >> 32,8);
    hex_line(out,L"IA32_PLATFORM_ID[52:50]: ",(read_msr(0x17) >> 50) & 7,1);
    hex_line(out,L"MSR 0x1AE additional turbo ratio limits: ",read_msr(0x1ae),16);

    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(0x80000000u),"c"(0));
    if (a < 0x80000004u) return;
    wchar_t brand[49];
    unsigned index = 0;
    for (uint32_t leaf = 0x80000002u; leaf <= 0x80000004u; ++leaf) {
        __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(leaf),"c"(0));
        const uint32_t words[] = {a,b,c,d};
        for (unsigned i = 0; i < COUNT(words); ++i) {
            for (unsigned j = 0; j < 4; ++j) {
                const unsigned ch = (words[i] >> (j * 8)) & 0xff;
                brand[index++] = ch == 0 || (ch >= 0x20 && ch <= 0x7e) ? (wchar_t)ch : L'?';
            }
        }
    }
    brand[index] = 0;
    print(out,L"CPUID brand: ");
    print(out,brand);
    print(out,L"\r\n");
}


/* MP Services dependencies are restricted to the supported Broadwell-EP model. */
typedef struct MpServices MpServices;
struct MpServices {
    Status (*processor_count)(MpServices *,size_t *,size_t *);
    void *processor_info;
    Status (*start_all)(MpServices *,void (*)(void *),uint8_t,void *,size_t,void *,size_t **);
    void *start_one, *switch_bsp, *enable_disable;
    Status (*whoami)(MpServices *,size_t *);
};
_Static_assert(offsetof(MpServices,start_all) == 0x10 &&
               offsetof(MpServices,whoami) == 0x30, "MP Services ABI");
static const struct Guid mp_services_guid = {0x3fdda605,0xa76e,0x4f46,{0xad,0x29,0x12,0xf4,0x53,0x1b,0x3d,0x08}};
typedef struct {
    uint64_t flex_ratio, platform_info, platform_id, signature;
    uint32_t cpuid, apic;
    uint8_t present;
} CpuSample;
static CpuSample cpu_samples[256];

typedef struct {
    MpServices *mp;
    size_t count;
} SampleRequest;

static void cpu_sample(void *arg)
{
    const SampleRequest *request = arg;
    size_t index = 0;
    if (request->mp && request->mp->whoami(request->mp,&index)) return;
    if (index >= request->count) return;
    uint32_t a,b,c,d;
    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(0),"c"(0));
    if (!a || b != 0x756e6547 || c != 0x6c65746eu || d != 0x49656e69u) return;
    uint32_t max_leaf = a;
    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(1),"c"(0));
    if (a != 0x406f1 || !(d & (1u << 5))) return;
    CpuSample *sample = &cpu_samples[index];
    sample->signature = read_msr(0x8b) >> 32;
    sample->cpuid = a;
    sample->apic = b >> 24;
    if (max_leaf >= 0x0b) {
        __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(0x0b),"c"(0));
        if (b & 0xffff) sample->apic = d;
    }
    sample->flex_ratio = read_msr(0x194);
    sample->platform_info = read_msr(0xce);
    sample->platform_id = read_msr(0x17);
    __asm__ volatile("" ::: "memory");
    sample->present = 1;
}

static void report_cpu_samples(struct Console *out,size_t count,size_t bsp)
{
    unsigned sampled = 0, nonzero = 0;
    int different = 0;
    const CpuSample *bootstrap = bsp < count && cpu_samples[bsp].present ? &cpu_samples[bsp] : NULL;
    for (size_t i = 0; i < count; ++i) {
        const CpuSample *sample = &cpu_samples[i];
        if (!sample->present) continue;
        ++sampled;
        unsigned bins = (unsigned)(sample->flex_ratio >> 17) & 7;
        if (bins) ++nonzero;
        if (bootstrap && (sample->flex_ratio != bootstrap->flex_ratio ||
                          sample->signature != bootstrap->signature))
            different = 1;
        print(out,L"  CPU "); hex_value(out,i,2);
        if (i == bsp) print(out,L" (BSP)");
        print(out,L" APIC="); hex_value(out,sample->apic,8);
        print(out,L" CPUID="); hex_value(out,sample->cpuid,8);
        print(out,L" MCU="); hex_value(out,sample->signature,8);
        print(out,L" PLATFORM_ID="); hex_value(out,(sample->platform_id >> 50) & 7,1);
        print(out,L" PLATFORM_INFO="); hex_value(out,sample->platform_info,16);
        print(out,L" FLEX_RATIO="); hex_value(out,sample->flex_ratio,16);
        print(out,L" [19:17]="); hex_value(out,bins,1);
        print(out,L" [20]="); hex_value(out,(sample->flex_ratio >> 20) & 1,1);
        print(out,L" [16]="); hex_value(out,(sample->flex_ratio >> 16) & 1,1);
        print(out,L" [15:8]="); hex_value(out,(sample->flex_ratio >> 8) & 0xff,2);
        print(out,L"\r\n");
    }
    hex_line(out,L"  Logical CPUs sampled (hex): ",sampled,4);
    hex_line(out,L"  Samples with nonzero FLEX_RATIO[19:17] (hex): ",nonzero,4);
    if (bootstrap)
        print(out,different ? L"  At least one sampled CPU differs from the BSP in FLEX_RATIO or microcode signature.\r\n" :
                            L"  All collected FLEX_RATIO and microcode signature readings agree with the BSP.\r\n");
}

static void inspect_cpu_scope(struct SystemTable *table)
{
    struct Console *out = table->console;
    print(out,L"\r\nGear input across logical CPUs (live after firmware initialization)\r\n"
              L"  MCU is the signature reported after CPUID.1, with the latch left untouched.\r\n");
    void *interface = NULL;
    Status rc = table->boot->locate_protocol(&mp_services_guid,NULL,&interface);
    hex_line(out,L"  MP Services lookup: ",rc,16);
    SampleRequest request = {NULL,1};
    size_t bsp = 0, count = 0, enabled = 0;
    if (!rc && interface) {
        MpServices *mp = interface;
        rc = mp->processor_count(mp,&count,&enabled);
        hex_line(out,L"  MP processor inventory status: ",rc,16);
        if (!rc) {
            hex_line(out,L"  MP processor count (hex): ",count,4);
            hex_line(out,L"  MP enabled count (hex): ",enabled,4);
        }
        if (!rc && count && count <= COUNT(cpu_samples) && enabled && enabled <= count &&
            !mp->whoami(mp,&bsp) && bsp < count) {
            request.mp = mp;
            request.count = count;
            cpu_sample(&request);
            if (enabled > 1 && cpu_samples[bsp].present) {
                /* Blocking, bounded and serial. APs only execute the register reads above. */
                rc = mp->start_all(mp,cpu_sample,1,NULL,1000000,&request,NULL);
                hex_line(out,L"  AP sampling status: ",rc,16);
            }
            report_cpu_samples(out,count,bsp);
            return;
        }
        print(out,L"  MP inventory could not be used. Falling back to the current CPU.\r\n");
    }
    cpu_sample(&request);
    report_cpu_samples(out,1,0);
}

static int procmit_value(unsigned offset, uint64_t *value)
{
    for (unsigned i = 0; i < COUNT(catalog_questions); ++i) {
        const CatalogQuestion *q = &catalog_questions[i];
        if (q->form_set[0] == L's' && q->id == (offset == 7 ? 0x350u : 0x351u))
            return live_value(q,value);
    }
    return 0;
}

static void explain_writers(struct Console *out, enum GearCheck check)
{
    print(out,L"\r\nProcMitAttrib writer-path cross-check\r\n");
    uint64_t base, gear;
    if (!procmit_value(7,&base) || !procmit_value(8,&gear)) {
        print(out,L"Live ProcMitAttrib unavailable. Writer comparison is incomplete.\r\n");
        return;
    }
    hex_line(out,L"ProcMitAttrib[07] CPU Base Clock visibility: ",base,2);
    hex_line(out,L"ProcMitAttrib[08] BCLK gear visibility: ",gear,2);
    print(out,L"Static provider: 8835D63E-7F59-485A-99B8-18D6C70E8FF5\r\n");
    if (check == GEAR_UNAVAILABLE) {
        print(out,L"Could not replay the known gear input checks.\r\n");
        return;
    }
    if (check == GEAR_CAPID4_REJECT)
        print(out,L"Failed at provider 22AF7: CAPID4 bit 8 is set.\r\n");
    else if (check == GEAR_FLEX_REJECT)
        print(out,L"Failed at provider 22B2E: MSR 194h mask 000E0000h is zero.\r\n");
    else {
        print(out,L"Both known hardware checks pass in this snapshot.\r\n");
        if (!gear) print(out,L"Mismatch: ProcMitAttrib[08] is zero. The known checks do not explain it.\r\n");
        return;
    }
    print(out,L"Traced rejection branch clears both provider fields before Setup copies them.\r\n");
    if (gear)
        print(out,L"Mismatch: live [08] is set despite the failing hardware input.\r\n");
    else if (base == 1)
        print(out,L"Live 07=01 and 08=00 fits the rejection branch plus the separate 109D2 base-clock write.\r\n");
    else
        print(out,L"Live [08] is clear, consistent with the gear rejection branch.\r\n");
    print(out,L"The 109D2 writer requires its callback to return zero. The callback did not run in this probe.\r\n");
}

Status efi_main(void *image, struct SystemTable *table)
{
    struct Console *screen = table->console;
    Status status = open_log(image,table);
    if (status) {
        hex_line(screen,L"Could not create log on the EFI application's boot volume: ",status,16);
        return status;
    }
    print(screen,L"Collecting clock and HII data.\r\n");
    struct Console log_console = {NULL,log_text};
    struct SystemTable capture = *table;
    capture.console = &log_console;
    print(&log_console,L"GA-X99-UD4P ClockProbe v8\r\n");
    hex_line(&log_console,L"UEFI firmware revision (raw): ",*(const uint32_t *)((const uint8_t *)table + 0x20),8);
    log_icc_navigation(&capture);
    if (capture.runtime && capture.runtime->get_variable) {
        read_icc_visibility(&capture);
        read_stores(&capture);
        log_questions(&log_console);
    }
    print(&log_console,L"\r\nRecursive static IFR traces\r\n"
              L"TRUE activates a SuppressIf, GrayOutIf, or DisableIf. UNKNOWN is unresolved.\r\n"
              L"Terminal bytes may be populated by firmware outside IFR.\r\n");
    static uint8_t visited[COUNT(catalog_questions)];
    for (unsigned i = 0; i < COUNT(catalog_questions); ++i) {
        const CatalogQuestion *q = &catalog_questions[i];
        if (!q->rule_count) continue;
        for (unsigned j = 0; j < COUNT(visited); ++j) visited[j] = 0;
        print(&log_console,q->form_set); print(&log_console,L" / ");
        print(&log_console,q->form); print(&log_console,L"\r\n");
        trace_question(&log_console,i,0,visited);
    }
    flush_buffer();
    enum GearCheck check = read_checks(&capture);
    explain_writers(&log_console,check);
    extended_cpu(&log_console);
    print(&log_console,L"\r\nBase-clock writer evidence\r\n");
    int board_matches = board_identity(&capture);
    uintptr_t provider_base = inspect_loaded_provider(&capture);
    if (provider_base)
        print(&log_console,L"Loaded callback resolves to 11E74. It uses the external clock-generator signature.\r\n");
    ProviderFlags source;
    if (read_provider_flags(&capture,provider_base,&source)) {
        uint64_t base, gear;
        if (procmit_value(7,&base) && procmit_value(8,&gear))
            print(&log_console,source.base_clock == base && source.gear == gear ?
                  L"Provider source bytes match both saved ProcMitAttrib bytes.\r\n" :
                  L"Mismatch between provider source and saved ProcMitAttrib bytes.\r\n");
    }
    flush_buffer();
    if (!log_status) log_status = log_file->flush(log_file);
    inspect_cpu_scope(&capture);
    flush_buffer();
    if (!log_status) log_status = log_file->flush(log_file);
    inspect_external_clock(&capture,board_matches);
    print(&log_console,L"\r\nEND OF CLOCK PROBE\r\n");
    flush_buffer();
    if (!log_status) log_status = log_file->flush(log_file);
    status = log_file->close(log_file);
    if (!log_status) log_status = status;
    print(screen,log_status ? L"Could not finish log " : L"Saved log ");
    print(screen,filename);
    print(screen,L"\r\n");
    if (log_status) hex_line(screen,L"File status: ",log_status,16);
    return log_status;
}
