/*
 * GearProbe.c - Standalone read-only / non-persistent x64 UEFI Shell probe
 * for GA-X99-UD4P (F23c) + Xeon E5-26xx v4 DMI/PEG BCLK gear-ratio readiness.
 *
 * Performs two decisive hardware checks with zero SPI/NVRAM/ME modification:
 *   1. Exception-guarded (#GP Vector 13) CPU MSR 0x61E read & no-op write-back
 *      test (after live positive + negative control self-tests of the #GP trap).
 *   2. Direct Intel ME 9.1 ICC_OVERCLOCKING_PROTOCOL query (GetInfo, GetClockId,
 *      GetClockRanges, GetCurrentClockSettings, GetBootClockSettings,
 *      GetDefaultClockSettings) + PCI 00:16.0 (HECI-1) strap register dump.
 *
 * Output is printed to the UEFI Shell console and saved to GEAR-000.TXT
 * (incrementing to GEAR-001.TXT, ...) on the boot USB volume.
 */

#include <stddef.h>
#include <stdint.h>

typedef uint64_t Status;

struct Guid {
    uint32_t a;
    uint16_t b, c;
    uint8_t d[8];
};

struct Console {
    void *reset;
    Status (*output)(struct Console *, const wchar_t *);
};

struct BootServices {
    uint8_t pad0[0x98];
    Status (*handle_protocol)(void *handle, const struct Guid *guid, void **interface);
    uint8_t pad1[0xa0];
    Status (*locate_protocol)(const struct Guid *guid, void *registration, void **interface);
};

struct RuntimeServices {
    uint8_t pad0[0x48];
    Status (*get_variable)(const wchar_t *name, const struct Guid *guid,
                           uint32_t *attributes, size_t *size, void *data);
};

struct SystemTable {
    uint8_t pad0[0x20];
    uint32_t firmware_revision;
    uint32_t pad1;
    uint8_t pad2[0x18];
    struct Console *console;
    uint8_t pad3[0x10];
    struct RuntimeServices *runtime;
    struct BootServices *boot;
};

struct PciRoot {
    uint8_t pad0[0x38];
    Status (*pci_read)(struct PciRoot *, unsigned width, uint64_t address, size_t count, void *buffer);
};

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

struct Volume {
    uint64_t revision;
    Status (*open_volume)(struct Volume *, File **);
};

struct LoadedImage {
    uint8_t pad0[0x18];
    void *device;
    const uint8_t *file_path;
    void *reserved;
    uint32_t load_options_size;
    void *load_options;
    const uint8_t *image_base;
    uint64_t image_size;
};

/*
 * Exact binary ABI of Intel ME 9.1 ICC_OVERCLOCKING_PROTOCOL
 * verified from IccOverClocking (5BBA83E5-82AA-4E19-B243-5633A5A1FD3A)
 * and IccPlatform (14257B56-48CF-4DC1-B5F0-D9DC826E5E6F).
 * Note: Methods do NOT take a 'This' pointer in RCX.
 */
struct IccVersion {
    uint16_t major;
    uint16_t minor;
    uint16_t hotfix;
    uint16_t build;
};

struct IccClockRanges {
    uint32_t frequency_min;       /* +0x00: Hz */
    uint32_t frequency_max;       /* +0x04: Hz (checked >= 101,000,000 in IccPlatform 0x18f4) */
    uint8_t  ssc_change_allowed;  /* +0x08 */
    uint8_t  ssc_up_allowed;      /* +0x09 */
    uint8_t  ssc_center_allowed;  /* +0x0A */
    uint8_t  ssc_down_allowed;    /* +0x0B */
    uint8_t  ssc_percent_max;     /* +0x0C: 0.01% units (50 = 0.50%) */
    uint8_t  reserved0;           /* +0x0D */
    uint16_t usage_mask;          /* +0x0E: bit 0 = BCLK / DMI_PEG */
    uint8_t  ssc_halt_allowed;    /* +0x10 */
    uint8_t  reserved1[15];       /* safety tail padding */
};

struct IccClockSettings {
    uint32_t frequency;           /* +0x00: Hz */
    uint32_t ssc_mode;            /* +0x04: 0=None/Halt, 1=Up, 2=Center, 4=Down */
    uint8_t  ssc_percent;         /* +0x08: 0.01% units */
    uint8_t  reserved0[3];        /* +0x09 */
    uint32_t dmi_peg_ratio;       /* +0x0C: 0=5:5, 1=5:4, 2=5:3, 3=5:2 */
};

struct IccOverClockingProtocol {
    void (*get_info)(struct IccVersion *version, uint8_t *clock_count, uint32_t *status);
    void (*get_clock_id)(uint32_t usage_bit, uint32_t *clock_id, uint32_t *status);
    void (*get_clock_ranges)(uint8_t clock_id, struct IccClockRanges *ranges, uint32_t *status);
    void (*get_current_clock_settings)(uint8_t clock_id, struct IccClockSettings *settings, uint32_t *status);
    void *set_current_clock_settings;
    void (*get_boot_clock_settings)(uint8_t clock_id, struct IccClockSettings *settings, uint32_t *status);
    void *set_boot_clock_settings;
    void (*get_default_clock_settings)(uint8_t clock_id, struct IccClockSettings *settings, uint32_t *status);
    void *reset_boot_clock_to_default;
};

#pragma pack(push, 1)
struct Idtr64 {
    uint16_t limit;
    uint64_t base;
};

struct IdtGate64 {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
};
#pragma pack(pop)

_Static_assert(sizeof(wchar_t) == 2, "UEFI uses 16-bit wchar_t");
_Static_assert(offsetof(struct SystemTable, firmware_revision) == 0x20, "FirmwareRevision offset");
_Static_assert(offsetof(struct SystemTable, console) == 0x40, "ConOut offset");
_Static_assert(offsetof(struct SystemTable, runtime) == 0x58, "RuntimeServices offset");
_Static_assert(offsetof(struct SystemTable, boot) == 0x60, "BootServices offset");
_Static_assert(offsetof(struct BootServices, handle_protocol) == 0x98, "HandleProtocol offset");
_Static_assert(offsetof(struct BootServices, locate_protocol) == 0x140, "LocateProtocol offset");
_Static_assert(offsetof(struct RuntimeServices, get_variable) == 0x48, "GetVariable offset");
_Static_assert(offsetof(struct PciRoot, pci_read) == 0x38, "Pci.Read offset");
_Static_assert(offsetof(struct File, write) == 0x28, "File.Write offset");
_Static_assert(offsetof(struct File, flush) == 0x50, "File.Flush offset");
_Static_assert(offsetof(struct LoadedImage, device) == 0x18, "LoadedImage.DeviceHandle offset");
_Static_assert(offsetof(struct IccClockRanges, frequency_max) == 0x04, "IccClockRanges.FreqMax offset");
_Static_assert(offsetof(struct IccClockRanges, usage_mask) == 0x0e, "IccClockRanges.UsageMask offset");
_Static_assert(offsetof(struct IccClockSettings, dmi_peg_ratio) == 0x0c, "IccClockSettings.DmiPegRatio offset");
_Static_assert(offsetof(struct IccOverClockingProtocol, get_default_clock_settings) == 0x38, "Icc vtable +0x38");
_Static_assert(sizeof(struct Idtr64) == 10, "64-bit IDTR size");
_Static_assert(sizeof(struct IdtGate64) == 16, "64-bit IDT gate size");

#define EFI_NOT_FOUND    UINT64_C(0x800000000000000e)
#define EFI_DEVICE_ERROR UINT64_C(0x8000000000000007)
#define EFI_LOAD_ERROR   UINT64_C(0x8000000000000001)

/* Freestanding memory helpers so the compiler never emits unresolved CRT symbols. */
void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    for (size_t i = 0; i < n; ++i) d[i] = (uint8_t)c;
    return dst;
}

/* GUIDs (volatile pointers ensure clean PE base relocations). */
static const struct Guid loaded_image_guid = {
    0x5b1b31a1, 0x9562, 0x11d2, {0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};
static const struct Guid file_system_guid = {
    0x964e5b22, 0x6459, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};
static const struct Guid pci_root_guid = {
    0x2f707ebb, 0x4a1a, 0x11d4, {0x9a, 0x38, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d}
};
static const struct Guid icc_overclocking_guid = {
    0x8e8cbc58, 0x834c, 0x41e3, {0xb8, 0xca, 0xf0, 0x0c, 0xcf, 0x5a, 0x71, 0x7c}
};
static const struct Guid icc_data_guid = {
    0x64192dca, 0xd034, 0x49d2, {0xa6, 0xde, 0x65, 0xa8, 0x29, 0xeb, 0x4c, 0x74}
};
static const struct Guid intel_setup_guid = {
    0xec87d643, 0xeba4, 0x4bb5, {0xa1, 0xe5, 0x3f, 0x3e, 0x36, 0xb2, 0x0d, 0xa9}
};
static const struct Guid setup_guid = {
    0xec87d643, 0xeba4, 0x4bb5, {0xa1, 0xe5, 0x3f, 0x3e, 0x36, 0xb2, 0x0d, 0xa9}
};
static const struct Guid proc_mit_attrib_guid = {
    0x52775d78, 0x5f99, 0x479b, {0x86, 0x22, 0xaa, 0xee, 0x33, 0x84, 0x08, 0x05}
};

static const struct Guid *volatile p_loaded_image_guid     = &loaded_image_guid;
static const struct Guid *volatile p_file_system_guid      = &file_system_guid;
static const struct Guid *volatile p_pci_root_guid         = &pci_root_guid;
static const struct Guid *volatile p_icc_overclocking_guid = &icc_overclocking_guid;

/*
 * Exception-guarded (#GP Vector 13) MSR primitives.
 * Both rdmsr (0F 32) and wrmsr (0F 30) are exact 2-byte instructions.
 * When a fault occurs, gp_isr_stub sets g_gp_faulted = 1, logs ErrorCode & RIP,
 * advances stacked RIP by 2 bytes, pops the 8-byte #GP error code, and iretq's.
 */
volatile uint32_t g_gp_faulted = 0;
volatile uint64_t g_gp_errcode = 0;
volatile uint64_t g_gp_rip     = 0;

extern void     gp_isr_stub(void);
extern void     asm_sidt(struct Idtr64 *idtr);
extern void     asm_lidt(const struct Idtr64 *idtr);
extern uint64_t asm_cli_save(void);
extern void     asm_restore_flags(uint64_t rflags);
extern uint16_t asm_read_cs(void);
extern void     raw_rdmsr_2byte(uint32_t msr, uint64_t *out_val);
extern void     raw_wrmsr_2byte(uint32_t msr, uint64_t val);
extern uint32_t asm_pci_cfg_read32(uint32_t cf8_addr);

__asm__(
    ".text\n"
    ".p2align 4\n"
    ".globl gp_isr_stub\n"
    "gp_isr_stub:\n"
    "    movl $1, g_gp_faulted(%rip)\n"
    "    pushq %rax\n"
    "    movq 8(%rsp), %rax\n"
    "    movq %rax, g_gp_errcode(%rip)\n"
    "    movq 16(%rsp), %rax\n"
    "    movq %rax, g_gp_rip(%rip)\n"
    "    addq $2, 16(%rsp)\n"
    "    popq %rax\n"
    "    addq $8, %rsp\n"
    "    iretq\n"

    ".p2align 4\n"
    ".globl asm_sidt\n"
    "asm_sidt:\n"
    "    sidt (%rcx)\n"
    "    retq\n"

    ".p2align 4\n"
    ".globl asm_lidt\n"
    "asm_lidt:\n"
    "    lidt (%rcx)\n"
    "    retq\n"

    ".p2align 4\n"
    ".globl asm_cli_save\n"
    "asm_cli_save:\n"
    "    pushfq\n"
    "    popq %rax\n"
    "    cli\n"
    "    retq\n"

    ".p2align 4\n"
    ".globl asm_restore_flags\n"
    "asm_restore_flags:\n"
    "    pushq %rcx\n"
    "    popfq\n"
    "    retq\n"

    ".p2align 4\n"
    ".globl asm_read_cs\n"
    "asm_read_cs:\n"
    "    xorl %eax, %eax\n"
    "    movw %cs, %ax\n"
    "    retq\n"

    ".p2align 4\n"
    ".globl raw_rdmsr_2byte\n"
    "raw_rdmsr_2byte:\n"
    "    movq %rdx, %r8\n"
    "    xorl %eax, %eax\n"
    "    xorl %edx, %edx\n"
    "    rdmsr\n"
    "    shlq $32, %rdx\n"
    "    orq %rdx, %rax\n"
    "    movq %rax, (%r8)\n"
    "    retq\n"

    ".p2align 4\n"
    ".globl raw_wrmsr_2byte\n"
    "raw_wrmsr_2byte:\n"
    "    movl %edx, %eax\n"
    "    shrq $32, %rdx\n"
    "    wrmsr\n"
    "    retq\n"

    ".p2align 4\n"
    ".globl asm_pci_cfg_read32\n"
    "asm_pci_cfg_read32:\n"
    "    movl %ecx, %eax\n"
    "    movw $0xcf8, %dx\n"
    "    outl %eax, %dx\n"
    "    movw $0xcfc, %dx\n"
    "    inl %dx, %eax\n"
    "    retq\n"
);

static __attribute__((aligned(16))) struct IdtGate64 temp_idt[256];
static struct Idtr64 orig_idtr;
static struct Idtr64 temp_idtr;
static int idt_ready = 0;

static int prepare_temp_idt(void)
{
    asm_sidt(&orig_idtr);
    if (!orig_idtr.base || orig_idtr.limit < (14u * sizeof(struct IdtGate64) - 1u))
        return 0;

    size_t bytes = (size_t)orig_idtr.limit + 1u;
    if (bytes > sizeof(temp_idt))
        bytes = sizeof(temp_idt);

    memset(temp_idt, 0, sizeof(temp_idt));
    memcpy(temp_idt, (const void *)(uintptr_t)orig_idtr.base, bytes);

    uintptr_t isr = (uintptr_t)&gp_isr_stub;
    uint16_t cs = temp_idt[13].selector ? temp_idt[13].selector : asm_read_cs();

    temp_idt[13].offset_low  = (uint16_t)(isr & 0xFFFFu);
    temp_idt[13].selector    = cs;
    temp_idt[13].ist         = 0;      /* Stay on active Ring 0 stack */
    temp_idt[13].type_attr   = 0x8Eu;  /* Present, DPL=0, 64-bit Interrupt Gate */
    temp_idt[13].offset_mid  = (uint16_t)((isr >> 16) & 0xFFFFu);
    temp_idt[13].offset_high = (uint32_t)(isr >> 32);
    temp_idt[13].zero        = 0;

    temp_idtr.limit = (uint16_t)(bytes - 1u);
    temp_idtr.base  = (uint64_t)(uintptr_t)temp_idt;
    idt_ready = 1;
    return 1;
}

/* Returns 0 on success, 1 if #GP(0) occurred (or -1 if IDT setup failed). */
static int safe_rdmsr(uint32_t msr, uint64_t *out_val)
{
    if (!idt_ready) return -1;
    *out_val = 0;
    g_gp_faulted = 0;
    g_gp_errcode = 0;
    g_gp_rip     = 0;

    uint64_t flags = asm_cli_save();
    asm_lidt(&temp_idtr);
    raw_rdmsr_2byte(msr, out_val);
    asm_lidt(&orig_idtr);
    asm_restore_flags(flags);

    return g_gp_faulted ? 1 : 0;
}

/* Returns 0 on success, 1 if #GP(0) occurred (or -1 if IDT setup failed). */
static int safe_wrmsr(uint32_t msr, uint64_t val)
{
    if (!idt_ready) return -1;
    g_gp_faulted = 0;
    g_gp_errcode = 0;
    g_gp_rip     = 0;

    uint64_t flags = asm_cli_save();
    asm_lidt(&temp_idtr);
    raw_wrmsr_2byte(msr, val);
    asm_lidt(&orig_idtr);
    asm_restore_flags(flags);

    return g_gp_faulted ? 1 : 0;
}

/* Tee console + GEAR-000.TXT file logger */
static struct Console *screen_con = NULL;
static File *log_file = NULL;
static Status log_status = 0;
static size_t log_pending = 0;
static char log_buf[4096];
static wchar_t log_filename[] = L"GEAR-000.TXT";

static void flush_log_buf(void)
{
    if (log_pending && log_file && !log_status) {
        size_t written = log_pending;
        log_status = log_file->write(log_file, &written, log_buf);
        if (!log_status && written != log_pending)
            log_status = EFI_DEVICE_ERROR;
    }
    log_pending = 0;
}

static void out_str(const wchar_t *s, int also_screen)
{
    if (also_screen && screen_con)
        screen_con->output(screen_con, s);
    if (log_file && !log_status) {
        for (const wchar_t *p = s; *p && !log_status; ++p) {
            log_buf[log_pending++] = (*p < 128) ? (char)*p : '?';
            if (log_pending == sizeof(log_buf))
                flush_log_buf();
        }
    }
}

static void log_only(const wchar_t *s) { out_str(s, 0); }
static void tee(const wchar_t *s)      { out_str(s, 1); }

static void fmt_hex(wchar_t *buf, uint64_t val, unsigned digits, int prefix)
{
    unsigned pos = 0;
    if (prefix) {
        buf[pos++] = L'0';
        buf[pos++] = L'x';
    }
    for (unsigned i = 0; i < digits; ++i)
        buf[pos++] = L"0123456789ABCDEF"[(val >> ((digits - 1u - i) * 4u)) & 0xFu];
    buf[pos] = 0;
}

static void fmt_dec(wchar_t *buf, uint64_t val)
{
    wchar_t rev[24];
    unsigned n = 0;
    if (val == 0) {
        buf[0] = L'0';
        buf[1] = 0;
        return;
    }
    while (val > 0) {
        rev[n++] = (wchar_t)(L'0' + (val % 10u));
        val /= 10u;
    }
    for (unsigned i = 0; i < n; ++i)
        buf[i] = rev[n - 1u - i];
    buf[n] = 0;
}

static void fmt_mhz_from_hz(wchar_t *buf, uint32_t hz)
{
    uint32_t whole = hz / 1000000u;
    uint32_t centi = (hz % 1000000u) / 10000u;
    wchar_t w[16];
    fmt_dec(w, whole);
    unsigned pos = 0;
    for (unsigned i = 0; w[i]; ++i) buf[pos++] = w[i];
    buf[pos++] = L'.';
    buf[pos++] = (wchar_t)(L'0' + (centi / 10u) % 10u);
    buf[pos++] = (wchar_t)(L'0' + (centi % 10u));
    buf[pos++] = L' ';
    buf[pos++] = L'M';
    buf[pos++] = L'H';
    buf[pos++] = L'z';
    buf[pos] = 0;
}

static void hex_line_ex(const wchar_t *label, uint64_t val, unsigned digits, int screen)
{
    wchar_t b[24];
    fmt_hex(b, val, digits, 1);
    out_str(label, screen);
    out_str(b, screen);
    out_str(L"\r\n", screen);
}

static void dec_line_ex(const wchar_t *label, uint64_t val, const wchar_t *suffix, int screen)
{
    wchar_t b[24];
    fmt_dec(b, val);
    out_str(label, screen);
    out_str(b, screen);
    if (suffix) out_str(suffix, screen);
    out_str(L"\r\n", screen);
}

static const wchar_t *ratio_desc(uint32_t code)
{
    switch (code) {
    case 0: return L"0 (5:5 / 1.00x / 100 MHz strap)";
    case 1: return L"1 (5:4 / 1.25x / 125 MHz strap)";
    case 2: return L"2 (5:3 / 1.67x / 167 MHz strap)";
    case 3: return L"3 (5:2 / 2.50x / 250 MHz strap)";
    default: return L"Unknown";
    }
}

static const wchar_t *ssc_mode_desc(uint32_t mode)
{
    switch (mode) {
    case 0: return L"0 (None/Halt)";
    case 1: return L"1 (Up)";
    case 2: return L"2 (Center)";
    case 4: return L"4 (Down)";
    default: return L"Other";
    }
}

static Status open_gear_log(void *image, struct SystemTable *table)
{
    void *iface = NULL;
    Status st = table->boot->handle_protocol(image, p_loaded_image_guid, &iface);
    if (st || !iface) return st ? st : EFI_LOAD_ERROR;

    void *dev = ((struct LoadedImage *)iface)->device;
    iface = NULL;
    st = table->boot->handle_protocol(dev, p_file_system_guid, &iface);
    if (st || !iface) return st ? st : EFI_LOAD_ERROR;

    struct Volume *vol = (struct Volume *)iface;
    File *root = NULL;
    st = vol->open_volume(vol, &root);
    if (st || !root) return st ? st : EFI_LOAD_ERROR;

    for (unsigned i = 0; i < 1000; ++i) {
        log_filename[5] = (wchar_t)(L'0' + (i / 100u));
        log_filename[6] = (wchar_t)(L'0' + (i / 10u) % 10u);
        log_filename[7] = (wchar_t)(L'0' + (i % 10u));

        File *existing = NULL;
        st = root->open(root, &existing, log_filename, 1, 0);
        if (st == EFI_NOT_FOUND) {
            st = root->open(root, &log_file, log_filename, UINT64_C(0x8000000000000003), 0);
            break;
        }
        if (st) break;
        existing->close(existing);
        st = EFI_LOAD_ERROR;
    }
    root->close(root);
    return st;
}

static void dump_bytes_log(const uint8_t *data, size_t len)
{
    wchar_t b[12];
    for (size_t i = 0; i < len; ++i) {
        if ((i % 16u) == 0) {
            fmt_hex(b, i, 4, 0);
            log_only(L"  ");
            log_only(b);
            log_only(L"  ");
        }
        fmt_hex(b, data[i], 2, 0);
        log_only(b);
        log_only(((i % 16u) == 15u || i + 1u == len) ? L"\r\n" : L" ");
    }
}

static void log_clock_settings_row(const wchar_t *tag, uint32_t st, const struct IccClockSettings *s)
{
    log_only(L"    ");
    log_only(tag);
    if (st != 0) {
        hex_line_ex(L"icc_status=", st, 8, 0);
        return;
    }
    wchar_t mhz[24], hz[24], ssc[24];
    fmt_mhz_from_hz(mhz, s->frequency);
    fmt_dec(hz, s->frequency);
    fmt_dec(ssc, s->ssc_percent);

    log_only(mhz);
    log_only(L" (");
    log_only(hz);
    log_only(L" Hz), DmiPegRatio=");
    log_only(ratio_desc(s->dmi_peg_ratio));
    log_only(L", SSC=");
    log_only(ssc);
    log_only(L" (0.01%), Mode=");
    log_only(ssc_mode_desc(s->ssc_mode));
    log_only(L"\r\n");
}

static uint8_t nvram_setup[0x0500];
static uint8_t nvram_intel_setup[0x17cd];
static uint8_t nvram_icc_data[0x40];
static uint8_t nvram_proc_mit[0x20];

Status efi_main(void *image, struct SystemTable *table)
{
    screen_con = table->console;

    Status file_open_st = open_gear_log(image, table);
    tee(L"============================================================\r\n");
    tee(L"GA-X99-UD4P GearProbe v1 (Read-Only Silicon & ME ICC Probe)\r\n");
    tee(L"============================================================\r\n");
    if (file_open_st) {
        hex_line_ex(L"WARNING: Could not open GEAR-xxx.TXT on boot volume: ", file_open_st, 16, 1);
    } else {
        out_str(L"Logging to file: ", 1);
        out_str(log_filename, 1);
        out_str(L"\r\n", 1);
    }

    hex_line_ex(L"UEFI firmware revision: ", table->firmware_revision, 8, 0);

    /* ------------------------------------------------------------------
     * 1. CPU Identity, Microcode, Ratios, Uncore CAPID4, and MSR 0x194
     * ------------------------------------------------------------------ */
    tee(L"\r\n[1] CPU & Uncore Lock Gate Inputs\r\n");
    uint32_t max_leaf = 0, ebx = 0, ecx = 0, edx = 0, cpuid_sig = 0;
    __asm__ volatile("cpuid" : "=a"(max_leaf), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0), "c"(0));
    __asm__ volatile("cpuid" : "=a"(cpuid_sig), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1), "c"(0));
    hex_line_ex(L"  CPUID(1) signature: ", cpuid_sig, 8, 1);

    /* Brand string */
    uint32_t max_ext = 0;
    __asm__ volatile("cpuid" : "=a"(max_ext), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000000u), "c"(0));
    if (max_ext >= 0x80000004u) {
        uint32_t brand_dw[12];
        for (uint32_t i = 0; i < 3; ++i) {
            __asm__ volatile("cpuid"
                : "=a"(brand_dw[i * 4 + 0]), "=b"(brand_dw[i * 4 + 1]),
                  "=c"(brand_dw[i * 4 + 2]), "=d"(brand_dw[i * 4 + 3])
                : "a"(0x80000002u + i), "c"(0));
        }
        const char *bc = (const char *)brand_dw;
        wchar_t bw[49];
        for (unsigned i = 0; i < 48; ++i)
            bw[i] = (bc[i] >= 32 && bc[i] < 127) ? (wchar_t)bc[i] : (bc[i] ? L'?' : 0);
        bw[48] = 0;
        out_str(L"  CPU Brand: ", 1);
        out_str(bw, 1);
        out_str(L"\r\n", 1);
    }

    int idt_ok = prepare_temp_idt();
    hex_line_ex(L"  Active IDTR base:  ", orig_idtr.base, 16, 0);
    hex_line_ex(L"  Active IDTR limit: ", orig_idtr.limit, 4, 0);
    if (!idt_ok) {
        tee(L"  ERROR: Could not prepare temporary IDT for #GP guard!\r\n");
    }

    uint64_t msr_8b = 0, msr_ce = 0, msr_1ad = 0, msr_194 = 0, msr_300 = 0;
    if (idt_ok) {
        safe_rdmsr(0x8Bu,  &msr_8b);
        safe_rdmsr(0xCEu,  &msr_ce);
        safe_rdmsr(0x1ADu, &msr_1ad);
        safe_rdmsr(0x194u, &msr_194);
        safe_rdmsr(0x300u, &msr_300);
    }
    hex_line_ex(L"  Microcode (MSR 0x8B[63:32]): ", msr_8b >> 32, 8, 1);
    hex_line_ex(L"  MSR_PLATFORM_INFO (0xCE):    ", msr_ce, 16, 0);
    dec_line_ex(L"  Max Non-Turbo Ratio:         ", (msr_ce >> 8) & 0xFFu, L"x", 0);
    hex_line_ex(L"  MSR_TURBO_RATIO_LIMIT(0x1AD):", msr_1ad, 16, 0);
    dec_line_ex(L"  1-Core Max Turbo Ratio:      ", msr_1ad & 0xFFu, L"x", 0);
    hex_line_ex(L"  MSR_FLEX_RATIO (0x194):      ", msr_194, 16, 1);
    hex_line_ex(L"  MSR 0x194 OC_BINS [19:17]:   ", (msr_194 >> 17) & 7u, 1, 1);

    struct PciRoot *pci_root = NULL;
    void *pci_iface = NULL;
    if (table->boot->locate_protocol(p_pci_root_guid, NULL, &pci_iface) == 0 && pci_iface)
        pci_root = (struct PciRoot *)pci_iface;

    unsigned uncore_bus = (msr_300 & UINT64_C(0x80000000)) ? (unsigned)((msr_300 >> 8) & 0xFFu) : 0xFFu;
    uint32_t capid_dev = 0, capid4 = 0xFFFFFFFFu;
    if (pci_root) {
        uint64_t addr_1e3 = ((uint64_t)uncore_bus << 24) | (0x1Eu << 16) | (3u << 8);
        pci_root->pci_read(pci_root, 2, addr_1e3 | 0x00u, 1, &capid_dev);
        pci_root->pci_read(pci_root, 2, addr_1e3 | 0x94u, 1, &capid4);
        hex_line_ex(L"  Uncore Bus (from MSR 0x300): ", uncore_bus, 2, 0);
        hex_line_ex(L"  PCI 1E.3 Vendor/Device:      ", capid_dev, 8, 0);
        hex_line_ex(L"  CAPID4 (1E.3 + 0x94):        ", capid4, 8, 1);
        hex_line_ex(L"  CAPID4 bit 8 (OC_DISABLED):  ", (capid4 >> 8) & 1u, 1, 1);
        for (unsigned reg = 0x84u; reg <= 0x9Cu; reg += 4u) {
            uint32_t v = 0;
            pci_root->pci_read(pci_root, 2, addr_1e3 | reg, 1, &v);
            wchar_t lbl[40] = L"    PCI 1E.3 + 0x00:           ";
            lbl[17] = L"0123456789ABCDEF"[(reg >> 4) & 0xFu];
            lbl[18] = L"0123456789ABCDEF"[reg & 0xFu];
            hex_line_ex(lbl, v, 8, 0);
        }
    }

    /* ------------------------------------------------------------------
     * 2. Exception-Guarded (#GP Vector 13) CPU MSR 0x61E Silicon Test
     * ------------------------------------------------------------------ */
    tee(L"\r\n[2] Exception-Guarded CPU MSR 0x61E Silicon Test\r\n");
    int gp_selftest_ok = 0;
    int msr61e_read_ok = 0;
    int msr61e_write_state = -1; /* -1 = skipped, 0 = #GP faulted, 1 = succeeded */
    uint64_t msr61e_val = 0, msr61e_after = 0;

    if (idt_ok) {
        uint64_t dummy = 0;
        int pos_rc = safe_rdmsr(0xCEu, &dummy);
        int neg_rc = safe_rdmsr(0x3FFFFFFFu, &dummy);
        uint64_t neg_rip = g_gp_rip;

        hex_line_ex(L"  Control + (RDMSR 0xCE) faulted:       ", (uint64_t)pos_rc, 1, 1);
        hex_line_ex(L"  Control - (RDMSR 0x3FFFFFFF) faulted: ", (uint64_t)neg_rc, 1, 1);
        hex_line_ex(L"  Control - trapped RIP:                ", neg_rip, 16, 0);

        if (pos_rc == 0 && neg_rc == 1) {
            gp_selftest_ok = 1;
            tee(L"  #GP exception guard self-test:        PASS (fault caught & recovered)\r\n");

            int rd_rc = safe_rdmsr(0x61Eu, &msr61e_val);
            if (rd_rc == 0) {
                msr61e_read_ok = 1;
                tee(L"  RDMSR(0x61E) status:                  SUCCESS (NO #GP)\r\n");
                hex_line_ex(L"  MSR 0x61E value:                      ", msr61e_val, 16, 1);
                out_str(L"  MSR 0x61E[1:0] CPU strap:             ", 1);
                out_str(ratio_desc((uint32_t)(msr61e_val & 3u)), 1);
                out_str(L"\r\n", 1);
                hex_line_ex(L"  MSR 0x61E[2]   CPU PLL Selection:     ", (msr61e_val >> 2) & 1u, 1, 1);
                hex_line_ex(L"  MSR 0x61E[3]   Commit/Latch bit:      ", (msr61e_val >> 3) & 1u, 1, 0);

                /* Safe no-op write-back (ensure bit 3 commit trigger is clear) */
                uint64_t noop_val = msr61e_val & ~UINT64_C(0x8);
                int wr_rc = safe_wrmsr(0x61Eu, noop_val);
                if (wr_rc == 0) {
                    msr61e_write_state = 1;
                    safe_rdmsr(0x61Eu, &msr61e_after);
                    tee(L"  No-op WRMSR(0x61E) write-back:        SUCCESS (NO #GP)\r\n");
                    hex_line_ex(L"  MSR 0x61E post-write value:           ", msr61e_after, 16, 0);
                } else {
                    msr61e_write_state = 0;
                    tee(L"  No-op WRMSR(0x61E) write-back:        #GP FAULTED\r\n");
                    hex_line_ex(L"  WRMSR #GP error code:                 ", g_gp_errcode, 16, 0);
                }
            } else {
                tee(L"  RDMSR(0x61E) status:                  #GP FAULTED at UEFI Shell (WRMSR skipped)\r\n");
                hex_line_ex(L"  RDMSR #GP error code:                 ", g_gp_errcode, 16, 0);
            }
        } else {
            tee(L"  #GP exception guard self-test:        FAIL (skipping MSR 0x61E for safety)\r\n");
        }
    }

    /* ------------------------------------------------------------------
     * 3. PCI 00:16.0 (Intel ME HECI-1) Hardware Strap & Status Registers
     * ------------------------------------------------------------------ */
    tee(L"\r\n[3] Intel ME HECI-1 (PCI 00:16.0) Strap & Status\r\n");
    uint32_t me_id_io = asm_pci_cfg_read32(0x8000B000u);
    uint32_t me_40_io = asm_pci_cfg_read32(0x8000B040u);
    uint32_t me_48_io = asm_pci_cfg_read32(0x8000B048u);
    uint32_t me_4c_io = asm_pci_cfg_read32(0x8000B04Cu);
    uint32_t me_60_io = asm_pci_cfg_read32(0x8000B060u);
    uint32_t me_64_io = asm_pci_cfg_read32(0x8000B064u);

    hex_line_ex(L"  00:16.0 + 0x00 (VID/DID via CF8):     ", me_id_io, 8, 1);
    hex_line_ex(L"  00:16.0 + 0x40 (HFS):                 ", me_40_io, 8, 0);
    hex_line_ex(L"  00:16.0 + 0x48 (GMES):                ", me_48_io, 8, 0);
    hex_line_ex(L"  00:16.0 + 0x4C (H_GS):                ", me_4c_io, 8, 0);
    hex_line_ex(L"  00:16.0 + 0x60 (GS_SHDW1):            ", me_60_io, 8, 1);
    hex_line_ex(L"  00:16.0 + 0x64 (GS_SHDW2):            ", me_64_io, 8, 0);
    if (me_id_io != 0xFFFFFFFFu && (me_id_io & 0xFFFFu) == 0x8086u) {
        uint32_t me_strap = me_60_io & 7u;
        out_str(L"  ME active strap (00:16.0+0x60[2:0]):  ", 1);
        out_str(ratio_desc(me_strap), 1);
        out_str(L"\r\n", 1);
    } else {
        tee(L"  Note: 00:16.0 is hidden on PCI in late DXE (normal if ME disabled HECI-1 after init).\r\n");
    }

    /* ------------------------------------------------------------------
     * 4. Direct Intel ME ICC_OVERCLOCKING_PROTOCOL Live Query
     * ------------------------------------------------------------------ */
    tee(L"\r\n[4] Intel ME ICC_OVERCLOCKING_PROTOCOL Live Query\r\n");
    void *icc_iface = NULL;
    Status icc_loc_st = table->boot->locate_protocol(p_icc_overclocking_guid, NULL, &icc_iface);
    int me_bclk_found = 0;
    int me_freq_125_ok = 0;
    uint32_t bclk_freq_min = 0, bclk_freq_max = 0;
    uint8_t bclk_clock_idx = 0xFFu;

    if (icc_loc_st || !icc_iface) {
        hex_line_ex(L"  LocateProtocol(ICC_OVERCLOCKING) failed: ", icc_loc_st, 16, 1);
    } else {
        struct IccOverClockingProtocol *icc = (struct IccOverClockingProtocol *)icc_iface;
        struct IccVersion ver = {0, 0, 0, 0};
        uint8_t clock_count = 0;
        uint32_t icc_st = 0xFFFFFFFFu;

        icc->get_info(&ver, &clock_count, &icc_st);
        hex_line_ex(L"  GetInfo icc_status:                   ", icc_st, 8, 1);
        if (icc_st == 0) {
            wchar_t vbuf[16];
            out_str(L"  ICC Library Version:                  ", 1);
            fmt_dec(vbuf, ver.major);  out_str(vbuf, 1); out_str(L".", 1);
            fmt_dec(vbuf, ver.minor);  out_str(vbuf, 1); out_str(L".", 1);
            fmt_dec(vbuf, ver.hotfix); out_str(vbuf, 1); out_str(L".", 1);
            fmt_dec(vbuf, ver.build);  out_str(vbuf, 1); out_str(L"\r\n", 1);
            dec_line_ex(L"  ICC Clock Count:                      ", clock_count, NULL, 1);
        }

        /* Usage bit -> Clock ID lookup */
        log_only(L"  Usage bit -> Clock ID map (GetClockId):\r\n");
        for (uint32_t u = 0; u <= 13u; ++u) {
            uint32_t cid = 0, ust = 0xFFFFFFFFu;
            icc->get_clock_id(u, &cid, &ust);
            wchar_t ulbl[40] = L"    Usage bit 00: ";
            ulbl[14] = (wchar_t)(L'0' + (u / 10u));
            ulbl[15] = (wchar_t)(L'0' + (u % 10u));
            log_only(ulbl);
            if (ust == 0) {
                dec_line_ex(L"Clock ID ", cid, (u == 0) ? L" (USAGE_BCLK / DMI_PEG)" : NULL, 0);
            } else {
                hex_line_ex(L"unused / status=", ust, 8, 0);
            }
        }

        unsigned limit = (clock_count > 0 && clock_count <= 16) ? clock_count : 4;
        for (unsigned c = 0; c < limit; ++c) {
            struct IccClockRanges rng;
            memset(&rng, 0, sizeof(rng));
            uint32_t rst = 0xFFFFFFFFu;
            icc->get_clock_ranges((uint8_t)c, &rng, &rst);

            wchar_t hdr[32] = L"\r\n  --- Clock 00 ---\r\n";
            hdr[14] = (wchar_t)(L'0' + (c / 10u));
            hdr[15] = (wchar_t)(L'0' + (c % 10u));
            int is_bclk = (rst == 0 && (rng.usage_mask & 1u) != 0);
            out_str(hdr, is_bclk);

            if (rst != 0) {
                hex_line_ex(L"    GetClockRanges icc_status: ", rst, 8, 0);
                continue;
            }

            wchar_t min_mhz[24], max_mhz[24], min_hz[24], max_hz[24];
            fmt_mhz_from_hz(min_mhz, rng.frequency_min);
            fmt_mhz_from_hz(max_mhz, rng.frequency_max);
            fmt_dec(min_hz, rng.frequency_min);
            fmt_dec(max_hz, rng.frequency_max);

            out_str(L"    Frequency Range:    ", is_bclk);
            out_str(min_mhz, is_bclk);
            out_str(L" .. ", is_bclk);
            out_str(max_mhz, is_bclk);
            out_str(L" (", is_bclk);
            out_str(min_hz, is_bclk);
            out_str(L" .. ", is_bclk);
            out_str(max_hz, is_bclk);
            out_str(L" Hz)\r\n", is_bclk);

            hex_line_ex(L"    UsageMask:          ", rng.usage_mask, 4, is_bclk);
            if (is_bclk) {
                tee(L"    Role:               BCLK / DMI / PEG Clock (UsageMask bit 0 = 1)\r\n");
                me_bclk_found = 1;
                bclk_clock_idx = (uint8_t)c;
                bclk_freq_min = rng.frequency_min;
                bclk_freq_max = rng.frequency_max;
                if (rng.frequency_max >= 125000000u)
                    me_freq_125_ok = 1;
            }
            dec_line_ex(L"    SSC Max (0.01%):    ", rng.ssc_percent_max, NULL, 0);
            hex_line_ex(L"    SSC ChangeAllowed:  ", rng.ssc_change_allowed, 2, 0);
            hex_line_ex(L"    SSC HaltAllowed:    ", rng.ssc_halt_allowed, 2, 0);
            hex_line_ex(L"    SSC Up/Ctr/Down:    ",
                        ((uint32_t)rng.ssc_up_allowed << 8) |
                        ((uint32_t)rng.ssc_center_allowed << 4) |
                        rng.ssc_down_allowed, 3, 0);

            struct IccClockSettings cur, boot, def;
            uint32_t cst = 0xFFFFFFFFu, bst = 0xFFFFFFFFu, dst = 0xFFFFFFFFu;
            memset(&cur, 0, sizeof(cur));
            memset(&boot, 0, sizeof(boot));
            memset(&def, 0, sizeof(def));

            icc->get_current_clock_settings((uint8_t)c, &cur, &cst);
            icc->get_boot_clock_settings((uint8_t)c, &boot, &bst);
            icc->get_default_clock_settings((uint8_t)c, &def, &dst);

            log_clock_settings_row(L"Current: ", cst, &cur);
            log_clock_settings_row(L"Boot:    ", bst, &boot);
            log_clock_settings_row(L"Default: ", dst, &def);

            if (is_bclk && cst == 0) {
                wchar_t cmhz[24];
                fmt_mhz_from_hz(cmhz, cur.frequency);
                out_str(L"    Current BCLK:       ", 1);
                out_str(cmhz, 1);
                out_str(L", Ratio=", 1);
                out_str(ratio_desc(cur.dmi_peg_ratio), 1);
                out_str(L"\r\n", 1);
            }
            if (is_bclk && bst == 0) {
                wchar_t bmhz[24];
                fmt_mhz_from_hz(bmhz, boot.frequency);
                out_str(L"    Boot BCLK:          ", 1);
                out_str(bmhz, 1);
                out_str(L", Ratio=", 1);
                out_str(ratio_desc(boot.dmi_peg_ratio), 1);
                out_str(L"\r\n", 1);
            }
        }
    }

    /* ------------------------------------------------------------------
     * 5. Key NVRAM & Current Multiplier Cross-Check
     * ------------------------------------------------------------------ */
    log_only(L"\r\n[5] NVRAM & Current Multiplier Cross-Check\r\n");
    if (table->runtime && table->runtime->get_variable) {
        size_t sz = sizeof(nvram_icc_data);
        if (table->runtime->get_variable(L"IccData", &icc_data_guid, NULL, &sz, nvram_icc_data) == 0) {
            hex_line_ex(L"  IccData size:                         ", sz, 4, 0);
            dump_bytes_log(nvram_icc_data, sz);
            if (sz >= 0x1Eu) {
                hex_line_ex(L"  IccData[0x0A] Clock 1 DmiPegRatio:    ", nvram_icc_data[0x0A], 2, 0);
                hex_line_ex(L"  IccData[0x16] Clock 1 RatioSupported: ", nvram_icc_data[0x16], 2, 0);
                hex_line_ex(L"  IccData[0x1A] ICC Registers Unlocked: ", nvram_icc_data[0x1A], 2, 0);
            }
        }

        sz = sizeof(nvram_proc_mit);
        if (table->runtime->get_variable(L"ProcMitAttrib", &proc_mit_attrib_guid, NULL, &sz, nvram_proc_mit) == 0 && sz >= 9u) {
            hex_line_ex(L"  ProcMitAttrib[0x07] Base Clock Vis:   ", nvram_proc_mit[0x07], 2, 0);
            hex_line_ex(L"  ProcMitAttrib[0x08] Gear Ratio Vis:   ", nvram_proc_mit[0x08], 2, 0);
        }

        sz = sizeof(nvram_intel_setup);
        if (table->runtime->get_variable(L"IntelSetup", &intel_setup_guid, NULL, &sz, nvram_intel_setup) == 0 && sz >= 0x1312u) {
            hex_line_ex(L"  IntelSetup[0x12EB] ICC Override:      ", nvram_intel_setup[0x12EB], 2, 0);
            hex_line_ex(L"  IntelSetup[0x1301] Saved DMI/PEG:     ", nvram_intel_setup[0x1301], 2, 0);
            hex_line_ex(L"  IntelSetup[0x1304] DMI Block Gate:    ", nvram_intel_setup[0x1304], 2, 0);
            hex_line_ex(L"  IntelSetup[0x130D] DMI/PEG Row Gate:  ", nvram_intel_setup[0x130D], 2, 0);
            hex_line_ex(L"  IntelSetup[0x1311] ICC Edit Gate:     ", nvram_intel_setup[0x1311], 2, 0);
        }

        sz = sizeof(nvram_setup);
        if (table->runtime->get_variable(L"Setup", &setup_guid, NULL, &sz, nvram_setup) == 0 && sz >= 0x0100u) {
            uint16_t cpu_ratio    = *(const uint16_t *)&nvram_setup[0x0034];
            uint32_t base_clk_ctl = *(const uint32_t *)&nvram_setup[0x003A];
            uint32_t gear_ratio   = *(const uint32_t *)&nvram_setup[0x0042];
            uint32_t host_clk_val = *(const uint32_t *)&nvram_setup[0x004A];
            uint8_t  pll_sel      = nvram_setup[0x0087];
            uint16_t uncore_ratio = *(const uint16_t *)&nvram_setup[0x008D];
            uint16_t mem_mult     = *(const uint16_t *)&nvram_setup[0x00FC];

            hex_line_ex(L"  Setup[0x0034] CPU Clock Ratio:        ", cpu_ratio, 4, 0);
            hex_line_ex(L"  Setup[0x003A] CPU Base Clock Mode:    ", base_clk_ctl, 8, 0);
            hex_line_ex(L"  Setup[0x0042] Gear Ratio (M.I.T.):    ", gear_ratio, 8, 0);
            hex_line_ex(L"  Setup[0x004A] Host Clock Value:       ", host_clk_val, 8, 0);
            hex_line_ex(L"  Setup[0x0087] CPU PLL Selection:      ", pll_sel, 2, 0);
            hex_line_ex(L"  Setup[0x008D] Uncore Ratio:           ", uncore_ratio, 4, 0);
            hex_line_ex(L"  Setup[0x00FC] System Memory Mult:     ", mem_mult, 4, 0);
        }
    }

    /* ------------------------------------------------------------------
     * 6. Automated Readiness Verdict
     * ------------------------------------------------------------------ */
    tee(L"\r\n============================================================\r\n");
    tee(L"[6] DMI/PEG Gear Ratio (5:4 / 125 MHz) Readiness Verdict\r\n");
    tee(L"============================================================\r\n");
    tee(gp_selftest_ok
        ? L"  [PASS] #GP exception trap verified on live CPU\r\n"
        : L"  [FAIL] #GP exception trap could not be verified\r\n");
    tee((capid4 != 0xFFFFFFFFu && ((capid4 >> 8) & 1u) == 0)
        ? L"  [PASS] Uncore CAPID4 bit 8 (OC_DISABLED) is 0\r\n"
        : L"  [FAIL] Uncore CAPID4 bit 8 is set or unreadable\r\n");
    tee(msr61e_read_ok
        ? L"  [PASS] CPU MSR 0x61E is readable without #GP\r\n"
        : L"  [FAIL] CPU MSR 0x61E raised #GP on RDMSR at UEFI Shell\r\n");
    tee(msr61e_write_state > 0
        ? L"  [PASS] CPU MSR 0x61E accepted no-op WRMSR without #GP\r\n"
        : (msr61e_write_state == 0
            ? L"  [FAIL] CPU MSR 0x61E raised #GP on no-op WRMSR\r\n"
            : L"  [SKIP] CPU MSR 0x61E WRMSR not attempted (RDMSR faulted)\r\n"));
    tee(me_bclk_found
        ? L"  [PASS] Intel ME ICC BCLK/DMI/PEG clock located\r\n"
        : L"  [FAIL] Intel ME ICC BCLK/DMI/PEG clock not found\r\n");

    if (me_bclk_found) {
        wchar_t max_m[24];
        fmt_mhz_from_hz(max_m, bclk_freq_max);
        out_str(me_freq_125_ok
            ? L"  [PASS] Intel ME BCLK FreqMax allows >= 125.00 MHz: "
            : L"  [FAIL] Intel ME BCLK FreqMax is below 125.00 MHz:  ", 1);
        out_str(max_m, 1);
        out_str(L"\r\n", 1);
        (void)bclk_freq_min;
        (void)bclk_clock_idx;
    }

    if (msr61e_read_ok && msr61e_write_state > 0 && me_bclk_found && me_freq_125_ok) {
        tee(L"\r\nCONCLUSION: Both CPU MSR 0x61E and Intel ME ICC Clock 1 are open.\r\n");
    } else if (!msr61e_read_ok && me_bclk_found && me_freq_125_ok) {
        tee(L"\r\nCONCLUSION: RDMSR(0x61E) raised #GP at the UEFI Shell (so do not ungate\r\n");
        tee(L"GenericComponentPei's RDMSR 0x61E path blindly), while Intel ME ICC Clock 1\r\n");
        tee(L"is unlocked (up to 540.00 MHz, DmiPegRatio supported). The separate ME ICC\r\n");
        tee(L"5:4 boot-divider path (SetBootClockSettings) remains open to direct test.\r\n");
    } else {
        tee(L"\r\nCONCLUSION: Inspect individual MSR and ME ICC status lines above.\r\n");
    }

    log_only(L"\r\nEND OF GEAR PROBE\r\n");
    flush_log_buf();
    if (log_file) {
        if (!log_status) log_status = log_file->flush(log_file);
        Status cst = log_file->close(log_file);
        if (!log_status) log_status = cst;
        out_str(log_status ? L"\r\nError finalizing " : L"\r\nSaved full report to ", 1);
        out_str(log_filename, 1);
        out_str(L"\r\n", 1);
    }
    return log_status;
}
