/* StrapTest v2. Controlled boot staging and two isolated live ICC tests for the tested F23c board. */

#include <stddef.h>
#include <stdint.h>

typedef uint64_t Status;
#ifdef ICC_HANDOFF_PROBE
#define HANDOFF_ONLY 1
#else
#define HANDOFF_ONLY 0
#endif


struct Guid {
    uint32_t a;
    uint16_t b, c;
    uint8_t d[8];
};

struct InputKey {
    uint16_t scan_code;
    wchar_t  unicode_char;
};

struct Input {
    Status (*reset)(struct Input *, uint8_t extended);
    Status (*read_key_stroke)(struct Input *, struct InputKey *key);
    void   *wait_for_key;
};

struct Console {
    void *reset;
    Status (*output)(struct Console *, const wchar_t *);
};

struct BootServices {
    uint8_t pad0[0x38];
    Status (*get_memory_map)(size_t *,void *,size_t *,size_t *,uint32_t *);
    Status (*allocate_pool)(unsigned,size_t,void **);
    Status (*free_pool)(void *);
    uint8_t before_wait[0x10];
    Status (*wait_for_event)(size_t count, void **events, size_t *index);
    uint8_t pad1[0x30];
    Status (*handle_protocol)(void *handle, const struct Guid *guid, void **interface);
    uint8_t pad2[0x58];
    Status (*stall)(size_t microseconds);
    uint8_t pad3[0x40];
    Status (*locate_protocol)(const struct Guid *guid, void *registration, void **interface);
};

struct RuntimeServices {
    uint8_t pad0[0x48];
    Status (*get_variable)(const wchar_t *name, const struct Guid *guid,
                           uint32_t *attributes, size_t *size, void *data);
    uint8_t pad1[0x18];
    void (*reset_system)(uint32_t reset_type, Status reset_status,
                         size_t data_size, void *reset_data);
};

struct SystemTable {
    uint8_t pad0[0x20];
    uint32_t firmware_revision;
    uint32_t pad1;
    uint8_t pad2[0x08];
    struct Input *input;
    void *console_handle;
    struct Console *console;
    uint8_t pad3[0x10];
    struct RuntimeServices *runtime;
    struct BootServices *boot;
    size_t config_count;
    const void *config_table;
};

typedef struct File File;
struct File {
    uint64_t revision;
    Status (*open)(File *, File **, const wchar_t *, uint64_t, uint64_t);
    Status (*close)(File *);
    void *delete_file, *read;
    Status (*write)(File *, size_t *, const void *);
    Status (*get_pos)(File *, uint64_t *);
    Status (*set_pos)(File *, uint64_t);
    void *get_info, *set_info;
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
    const wchar_t *load_options;
    const uint8_t *image_base;
    uint64_t image_size;
};

/*
 * Intel ME 9.1 ICC_OVERCLOCKING_PROTOCOL (8E8CBC58-834C-41E3-B8CA-F00CCF5A717C)
 * Exact vtable verified from IccOverClocking_5BBA83E5.efi (0x100098f0).
 * No 'This' pointer is passed in RCX.
 */
struct IccVersion {
    uint16_t major, minor, hotfix, build;
};

struct IccClockRanges {
    uint32_t frequency_min;
    uint32_t frequency_max;
    uint8_t  ssc_change_allowed;
    uint8_t  ssc_up_allowed;
    uint8_t  ssc_center_allowed;
    uint8_t  ssc_down_allowed;
    uint8_t  ssc_percent_max;
    uint8_t  reserved0;
    uint16_t usage_mask;
    uint8_t  ssc_halt_allowed;
    uint8_t  reserved1[15];
};

struct IccClockSettings {
    uint32_t frequency;      /* +0x00: Hz (e.g., 125000000) */
    uint32_t ssc_mode;       /* +0x04: 0=None, 1=Up, 2=Center, 4=Down (Clock 1 uses 4) */
    uint8_t  ssc_percent;    /* +0x08: 0.01% units (0 = 0.00%) */
    uint8_t  reserved0[3];   /* +0x09 */
    uint32_t dmi_peg_ratio;  /* +0x0C: 0=5:5, 1=5:4, 2=5:3, 3=5:2 */
};

struct IccOverClockingProtocol {
    void (*get_info)(struct IccVersion *version, uint8_t *clock_count, uint32_t *status);
    void (*get_clock_id)(uint32_t usage_bit, uint32_t *clock_id, uint32_t *status);
    void (*get_clock_ranges)(uint8_t clock_id, struct IccClockRanges *ranges, uint32_t *status);
    void (*get_current_clock_settings)(uint8_t clock_id, struct IccClockSettings *settings, uint32_t *status);
    void (*set_current_clock_settings)(uint8_t clock_id, const struct IccClockSettings *settings, uint32_t *status);
    void (*get_boot_clock_settings)(uint8_t clock_id, struct IccClockSettings *settings, uint32_t *status);
    void (*set_boot_clock_settings)(uint8_t clock_id, const struct IccClockSettings *settings, uint32_t *status);
    void (*get_default_clock_settings)(uint8_t clock_id, struct IccClockSettings *settings, uint32_t *status);
    void (*reset_clock_to_default)(uint8_t clock_id, uint32_t *status);
    void (*set_default_boot_clock_settings)(uint32_t *status);
};

/*
 * Intel PCH Overclocking Watchdog Timer Protocol (B42B8D12-2ACB-499A-A920-DD5BE6CF09B1)
 * Exact vtable verified from WdtDxe.efi @ 0x2d0:
 *   +0x00: 0x5a4 ReloadAndStart(uint32_t timeout_seconds)
 *   +0x08: 0x658 CheckStatus(void)       -> (PMBASE+0x54 >> 23) & 1
 *   +0x10: 0x62c Disable(void)           -> clears bit 14 & bit 22 of PMBASE+0x54
 *   +0x18: 0x670 AllowKnownReset(void)
 *   +0x20: 0x6a4 IsWdtRequired(void)
 *   +0x28: 0x6c0 IsWdtEnabled(void)      -> (PMBASE+0x54 >> 14) & 1
 * No 'This' pointer is passed in RCX.
 */
struct WdtProtocol {
    Status  (*reload_and_start)(uint32_t timeout_seconds);
    uint8_t (*check_status)(void);
    void    (*disable)(void);
    void    (*allow_known_reset)(void);
    uint8_t (*is_wdt_required)(void);
    uint8_t (*is_wdt_enabled)(void);
};

_Static_assert(sizeof(wchar_t) == 2, "UEFI 16-bit wchar_t");
_Static_assert(offsetof(struct SystemTable, input) == 0x30, "ConIn offset");
_Static_assert(offsetof(struct SystemTable, console) == 0x40, "ConOut offset");
_Static_assert(offsetof(struct SystemTable, runtime) == 0x58, "RuntimeServices offset");
_Static_assert(offsetof(struct SystemTable, boot) == 0x60, "BootServices offset");
_Static_assert(offsetof(struct BootServices, wait_for_event) == 0x60, "WaitForEvent offset");
_Static_assert(offsetof(struct BootServices, handle_protocol) == 0x98, "HandleProtocol offset");
_Static_assert(offsetof(struct BootServices, stall) == 0xf8, "Stall offset");
_Static_assert(offsetof(struct BootServices, locate_protocol) == 0x140, "LocateProtocol offset");
_Static_assert(offsetof(struct RuntimeServices, get_variable) == 0x48, "GetVariable offset");
_Static_assert(offsetof(struct RuntimeServices, reset_system) == 0x68, "ResetSystem offset");
_Static_assert(offsetof(struct File, set_pos) == 0x38, "File.SetPosition +0x38");
_Static_assert(offsetof(struct File, flush) == 0x50, "File.Flush +0x50");
_Static_assert(offsetof(struct IccOverClockingProtocol, set_current_clock_settings) == 0x20, "SetCurrentClockSettings +0x20");
_Static_assert(offsetof(struct IccOverClockingProtocol, set_boot_clock_settings) == 0x30, "SetBootClockSettings +0x30");
_Static_assert(offsetof(struct IccOverClockingProtocol, reset_clock_to_default) == 0x40, "ResetClockToDefault +0x40");
_Static_assert(offsetof(struct IccOverClockingProtocol, set_default_boot_clock_settings) == 0x48, "SetDefaultBoot +0x48");
_Static_assert(offsetof(struct WdtProtocol, reload_and_start) == 0x00, "Wdt.ReloadAndStart +0x00");
_Static_assert(offsetof(struct WdtProtocol, check_status) == 0x08, "Wdt.CheckStatus +0x08");
_Static_assert(offsetof(struct WdtProtocol, disable) == 0x10, "Wdt.Disable +0x10");
_Static_assert(offsetof(struct WdtProtocol, allow_known_reset) == 0x18, "Wdt.AllowKnownReset +0x18");

#define EFI_RESET_COLD   0u
#define EFI_NOT_FOUND    UINT64_C(0x800000000000000e)
#define EFI_DEVICE_ERROR UINT64_C(0x8000000000000007)
#define EFI_LOAD_ERROR   UINT64_C(0x8000000000000001)
#define EFI_FILE_MODE_READ_WRITE_CREATE UINT64_C(0x8000000000000003)
#define EFI_FILE_MODE_READ_WRITE        UINT64_C(0x0000000000000003)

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

/* Protocol & NVRAM GUIDs */
static const struct Guid loaded_image_guid = {
    0x5b1b31a1, 0x9562, 0x11d2, {0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};
static const struct Guid file_system_guid = {
    0x964e5b22, 0x6459, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};
static const struct Guid icc_overclocking_guid = {
    0x8e8cbc58, 0x834c, 0x41e3, {0xb8, 0xca, 0xf0, 0x0c, 0xcf, 0x5a, 0x71, 0x7c}
};
static const struct Guid wdt_protocol_guid = {
    0xb42b8d12, 0x2acb, 0x499a, {0xa9, 0x20, 0xdd, 0x5b, 0xe6, 0xcf, 0x09, 0xb1}
};
static const struct Guid icc_data_guid = {
    0x64192dca, 0xd034, 0x49d2, {0xa6, 0xde, 0x65, 0xa8, 0x29, 0xeb, 0x4c, 0x74}
};
static const struct Guid setup_guid = {
    0xec87d643, 0xeba4, 0x4bb5, {0xa1, 0xe5, 0x3f, 0x3e, 0x36, 0xb2, 0x0d, 0xa9}
};
static const struct Guid me_var_shadow_guid = {
    0x6b9cfdf4, 0xfcd2, 0x4ea2, {0xd7, 0x96, 0x7f, 0xd0, 0x6c, 0x91, 0xf4, 0x91}
};
static const struct Guid me_variable_guid = {
    0x4b681db5, 0xde3a, 0x46ea, {0x8e, 0x0c, 0xa2, 0xf7, 0xea, 0xe1, 0xc4, 0xb8}
};
static const struct Guid preboot_clock_guid = {
    0x35c6ccb8, 0xe380, 0x41ef, {0x5b, 0xa7, 0x92, 0x85, 0x0d, 0x9a, 0x5a, 0x0a}
};

static const struct Guid *volatile p_loaded_image_guid     = &loaded_image_guid;
static const struct Guid *volatile p_file_system_guid      = &file_system_guid;
static const struct Guid *volatile p_icc_overclocking_guid = &icc_overclocking_guid;
static const struct Guid *volatile p_wdt_protocol_guid     = &wdt_protocol_guid;

/* Low-level I/O, PCI CF8/CFC, RDTSC, and architectural MSR helpers */
static uint32_t io_read32(uint16_t port)
{
    uint32_t v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static uint32_t pci_cf8_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg)
{
    uint32_t addr = 0x80000000u | ((uint32_t)bus << 16) |
                    ((uint32_t)(dev & 0x1Fu) << 11) |
                    ((uint32_t)(fn & 0x07u) << 8) |
                    ((uint32_t)reg & 0xFCu);
    uint32_t val;
    __asm__ volatile(
        "movw $0xcf8, %%dx\n\t"
        "outl %1, %%dx\n\t"
        "movw $0xcfc, %%dx\n\t"
        "inl %%dx, %0"
        : "=a"(val)
        : "a"(addr)
        : "edx"
    );
    return val;
}

static uint64_t read_tsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static uint64_t read_arch_msr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

/* Console + STRAP-000.TXT logger */
static struct Console *screen_con = NULL;
static struct Volume *log_volume = NULL;
static File *log_file = NULL;
static Status log_status = 0;
static size_t log_pending = 0;
static char log_buf[4096];
#ifdef ICC_HANDOFF_PROBE
static wchar_t log_filename[] = L"HANDOFF-000.TXT";
enum { LOG_FIRST_DIGIT = 8 };
#else
static wchar_t log_filename[] = L"STRAP-000.TXT";
enum { LOG_FIRST_DIGIT = 6 };
#endif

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

static void close_log_file(void)
{
    flush_log_buf();
    if (log_file) {
        if (!log_status) log_status = log_file->flush(log_file);
        Status cst = log_file->close(log_file);
        if (!log_status) log_status = cst;
        log_file = NULL;
    }
}

/*
 * Close and commit FAT32 directory metadata before a potentially hanging clock
 * write; reopen_log_append() resumes appending after the guarded operation.
 */
static int checkpoint_close_log(void)
{
    if (!log_file || log_status) return 0;
    close_log_file();
    return log_status == 0;
}

static void reopen_log_append(void)
{
    if (log_file || !log_volume || log_status)
        return;
    File *root = NULL;
    Status st = log_volume->open_volume(log_volume, &root);
    if (st || !root) {
        log_status = st ? st : EFI_DEVICE_ERROR;
        return;
    }
    st = root->open(root, &log_file, log_filename, EFI_FILE_MODE_READ_WRITE, 0);
    root->close(root);
    if (st || !log_file) {
        log_file = NULL;
        log_status = st ? st : EFI_DEVICE_ERROR;
        return;
    }
    log_status = log_file->set_pos ? log_file->set_pos(log_file, UINT64_MAX) : EFI_DEVICE_ERROR;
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

static void tee(const wchar_t *s)      { out_str(s, 1); }
static void log_only(const wchar_t *s) { out_str(s, 0); }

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

static void fmt_mhz_from_hz(wchar_t *buf, uint64_t hz)
{
    uint64_t rounded = hz + 5000u;
    uint64_t whole = rounded / 1000000u;
    uint64_t centi = (rounded % 1000000u) / 10000u;
    wchar_t w[20];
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

static void hex_line(const wchar_t *label, uint64_t val, unsigned digits, int screen)
{
    wchar_t b[24];
    fmt_hex(b, val, digits, 1);
    out_str(label, screen);
    out_str(b, screen);
    out_str(L"\r\n", screen);
}

static void dec_line(const wchar_t *label, uint64_t val, const wchar_t *suffix, int screen)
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

static Status open_strap_log(void *image, struct SystemTable *table, const wchar_t **cmd_out, uint32_t *cmd_bytes)
{
    *cmd_out = NULL;
    *cmd_bytes = 0;
    void *iface = NULL;
    Status st = table->boot->handle_protocol(image, p_loaded_image_guid, &iface);
    if (st || !iface) return st ? st : EFI_LOAD_ERROR;

    struct LoadedImage *li = (struct LoadedImage *)iface;
    *cmd_out = li->load_options;
    *cmd_bytes = li->load_options_size;

    void *dev = li->device;
    iface = NULL;
    st = table->boot->handle_protocol(dev, p_file_system_guid, &iface);
    if (st || !iface) return st ? st : EFI_LOAD_ERROR;

    log_volume = (struct Volume *)iface;
    File *root = NULL;
    st = log_volume->open_volume(log_volume, &root);
    if (st || !root) return st ? st : EFI_LOAD_ERROR;

    for (unsigned i = 0; i < 1000; ++i) {
        log_filename[LOG_FIRST_DIGIT + 0] = (wchar_t)(L'0' + (i / 100u));
        log_filename[LOG_FIRST_DIGIT + 1] = (wchar_t)(L'0' + (i / 10u) % 10u);
        log_filename[LOG_FIRST_DIGIT + 2] = (wchar_t)(L'0' + (i % 10u));

        File *existing = NULL;
        st = root->open(root, &existing, log_filename, 1, 0);
        if (st == EFI_NOT_FOUND) {
            st = root->open(root, &log_file, log_filename, EFI_FILE_MODE_READ_WRITE_CREATE, 0);
            break;
        }
        if (st) break;
        existing->close(existing);
        st = EFI_LOAD_ERROR;
    }
    root->close(root);
    return st;
}

static int cmd_has_word(const wchar_t *cmd, uint32_t bytes, const wchar_t *word)
{
    if (!cmd || bytes < 2) return 0;
    size_t max_chars = bytes / sizeof(wchar_t);
    size_t wlen = 0;
    while (word[wlen]) ++wlen;
    if (!wlen) return 0;

    for (size_t i = 0; i < max_chars && cmd[i]; ++i) {
        if (i > 0 && cmd[i - 1] != L' ' && cmd[i - 1] != L'\t')
            continue;
        size_t j = 0;
        while (j < wlen && (i + j) < max_chars) {
            wchar_t c = cmd[i + j];
            if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
            if (c != word[j]) break;
            ++j;
        }
        if (j == wlen) {
            wchar_t next = ((i + j) < max_chars) ? cmd[i + j] : 0;
            if (next == 0 || next == L' ' || next == L'\t' || next == L'\r' || next == L'\n')
                return 1;
        }
    }
    return 0;
}

static wchar_t wait_key(struct SystemTable *table)
{
    if (!table->input || !table->input->read_key_stroke)
        return L'q';
    struct InputKey k = {0, 0};
    while (table->input->read_key_stroke(table->input, &k) == 0) {
        /* Drain stale buffered keystrokes */
    }
    for (;;) {
        if (table->boot && table->boot->wait_for_event && table->input->wait_for_key) {
            void *ev = table->input->wait_for_key;
            size_t idx = 0;
            table->boot->wait_for_event(1, &ev, &idx);
        }
        if (table->input->read_key_stroke(table->input, &k) == 0) {
            if (k.scan_code == 0x17u) /* ESC */
                return L'q';
            wchar_t c = k.unicode_char;
            if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
            if (c) return c;
        }
    }
}

static void print_icc_settings(const wchar_t *label, uint32_t st, const struct IccClockSettings *s)
{
    tee(label);
    if (st != 0) {
        hex_line(L"icc_status=", st, 8, 1);
        return;
    }
    wchar_t mhz[24], ssc[16];
    fmt_mhz_from_hz(mhz, s->frequency);
    fmt_dec(ssc, s->ssc_percent);
    tee(mhz);
    tee(L", DmiPegRatio=");
    tee(ratio_desc(s->dmi_peg_ratio));
    tee(L", SSC=");
    tee(ssc);
    hex_line(L" (0.01%), Mode=", s->ssc_mode, 1, 1);
}


enum { PM_TICKS_PER_MS = 3580, OC_WDT_TIMEOUT = 8 };
#define BASELINE_HZ UINT32_C(100000000)
#define TARGET_HZ UINT32_C(125000000)
#define WATCHDOG_ENABLED (UINT32_C(1) << 14)
#define WATCHDOG_MODE_BIT22 (UINT32_C(1) << 22)
#define WATCHDOG_FAILURE (UINT32_C(1) << 23)
#define WATCHDOG_TIMEOUT_MASK UINT32_C(0x3ff)

struct RootBridge {
    uint8_t before_pci[0x38];
    Status (*read)(struct RootBridge *,unsigned,uint64_t,size_t,void *);
    Status (*write)(struct RootBridge *,unsigned,uint64_t,size_t,void *);
};
static const struct Guid root_bridge_guid = {0x2f707ebb,0x4a1a,0x11d4,{0x9a,0x38,0,0x90,0x27,0x3f,0xc1,0x4d}};
static const uint64_t heci_address = UINT64_C(0x00160000);
_Static_assert(offsetof(struct RootBridge,write) == 0x40, "PCI root bridge write slot");

struct Smbios {
    void *add, *update, *remove;
    Status (*next)(const struct Smbios *,uint16_t *,uint8_t *,const uint8_t **,void **);
};
static const struct Guid smbios_guid = {0x03583ff6,0xcb36,0x4940,{0x94,0x7e,0xb9,0xb3,0x9f,0x4a,0xfa,0xf7}};

static int smbios_equals(const struct Smbios *s,uint8_t type,unsigned field,const char *expected)
{
    uint16_t handle = 0xfffe;
    const uint8_t *record = NULL;
    if (s->next(s,&handle,&type,&record,NULL) || !record || record[1] <= field || !record[field])
        return 0;
    const char *strings = (const char *)record + record[1];
    size_t pos = 0;
    for (unsigned index = 1; pos < 256 && strings[pos]; ++index) {
        size_t start = pos;
        while (pos < 256 && strings[pos]) ++pos;
        if (pos == 256) return 0;
        if (index == record[field]) {
            size_t i = 0;
            while (i < pos-start && expected[i] && strings[start+i] == expected[i]) ++i;
            return i == pos-start && !expected[i];
        }
        ++pos;
    }
    return 0;
}

static int supported_board(struct SystemTable *table)
{
    void *interface = NULL;
    if (table->boot->locate_protocol(&smbios_guid,NULL,&interface) || !interface) return 0;
    const struct Smbios *s = interface;
    return smbios_equals(s,0,5,"F23c") && smbios_equals(s,2,5,"X99-UD4P-CF");
}

static int supported_cpu(void)
{
    uint32_t a,b,c,d;
    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(0),"c"(0));
    if (a < 6 || b != 0x756e6547 || c != 0x6c65746e || d != 0x49656e69) return 0;
    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(1),"c"(0));
    return a == 0x406f1 && (d & (1u << 5));
}

static int can_sample_aperf(void)
{
    uint32_t a,b,c,d;
    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(6),"c"(0));
    return (c & 1u) != 0;
}

static uint32_t pmtmr_wait_ticks(uint16_t port, uint32_t target)
{
    uint32_t start = io_read32(port) & 0x00ffffff;
    uint32_t ticks = 0;
    for (unsigned i = 0; i < 1000000; ++i) {
        ticks = (io_read32(port) - start) & 0x00ffffff;
        if (ticks >= target) return ticks;
    }
    return 0;
}

struct ClockSample {
    uint64_t tsc_hz, aperf_hz, mperf_hz;
};
static struct ClockSample sample_clocks(uint16_t pmbase,int has_aperf)
{
    struct ClockSample sample = {0};
    uint64_t tsc = read_tsc(), aperf = 0, mperf = 0;
    if (has_aperf) {
        aperf = read_arch_msr(0xe8);
        mperf = read_arch_msr(0xe7);
    }
    uint32_t ticks = pmtmr_wait_ticks((uint16_t)(pmbase + 8),357955);
    if (!ticks) return sample;
    sample.tsc_hz = (read_tsc() - tsc) * UINT64_C(3579545) / ticks;
    if (has_aperf) {
        sample.aperf_hz = (read_arch_msr(0xe8) - aperf) * UINT64_C(3579545) / ticks;
        sample.mperf_hz = (read_arch_msr(0xe7) - mperf) * UINT64_C(3579545) / ticks;
    }
    return sample;
}

static void log_frequency(const wchar_t *label,uint64_t hz)
{
    wchar_t text[24];
    tee(label);
    if (hz) {
        fmt_mhz_from_hz(text,hz);
        tee(text);
    } else tee(L"unavailable");
    tee(L"\r\n");
}

static void report_clocks(struct ClockSample sample,unsigned base_ratio,unsigned configured_ratio)
{
    log_frequency(L"  TSC vs PCH PM timer: ",sample.tsc_hz);
    log_frequency(L"  APERF vs PCH PM timer: ",sample.aperf_hz);
    log_frequency(L"  MPERF vs PCH PM timer: ",sample.mperf_hz);
    if (base_ratio)
        log_frequency(L"  TSC / nominal ratio estimate: ", sample.tsc_hz / base_ratio);
    if (configured_ratio)
        log_frequency(L"  APERF / configured fixed ratio estimate: ",sample.aperf_hz / configured_ratio);
}

#include "IccHandoff.h"

static int near_hz(uint64_t actual,uint32_t target)
{
    return actual >= target - 500000u && actual <= target + 500000u;
}

static int clock_matches(uint32_t status,const struct IccClockSettings *settings,
                         uint32_t target,unsigned ratio)
{
    return status == 0 && settings->dmi_peg_ratio == ratio && near_hz(settings->frequency,target);
}

static uint32_t wdt_control(uint16_t pmbase)
{
    return io_read32((uint16_t)(pmbase+0x54));
}

static void log_me_state(const wchar_t *title)
{
    tee(title);
    hex_line(L"  HFS raw:      ",pci_cf8_read32(0,0x16,0,0x40),8,1);
    hex_line(L"  H_GS raw:     ",pci_cf8_read32(0,0x16,0,0x4c),8,1);
    hex_line(L"  GS_SHDW1 raw: ",pci_cf8_read32(0,0x16,0,0x60),8,1);
}

static int arm_watchdog(struct WdtProtocol *wdt,uint16_t pmbase,uint32_t *armed_state)
{
    if (!wdt || wdt->is_wdt_enabled() || (wdt_control(pmbase) & WATCHDOG_ENABLED)) {
        reopen_log_append();
        tee(L"Live request cancelled. An idle OC watchdog is required.\r\n");
        return 0;
    }
    Status status = wdt->reload_and_start(OC_WDT_TIMEOUT);
    *armed_state = wdt_control(pmbase);
    const uint32_t required = WATCHDOG_ENABLED | WATCHDOG_MODE_BIT22;
    if (!status && wdt->is_wdt_enabled() && (*armed_state & required) == required &&
        (*armed_state & WATCHDOG_TIMEOUT_MASK) == OC_WDT_TIMEOUT - 1 &&
        !(*armed_state & WATCHDOG_FAILURE)) return 1;
    wdt->disable();
    reopen_log_append();
    hex_line(L"  Watchdog arm status: ",status,16,1);
    hex_line(L"  Watchdog arm register: ",*armed_state,8,1);
    tee(L"Live request cancelled. Watchdog arming could not be verified.\r\n");
    return 0;
}

static void run_live_trial(struct WdtProtocol *wdt,struct IccOverClockingProtocol *icc,
                           struct RootBridge *root,uint16_t pmbase,unsigned base_ratio,
                           unsigned fixed_ratio,struct ClockSample before,int hgs_trial)
{
    uint32_t hfs_before = pci_cf8_read32(0,0x16,0,0x40);
    log_me_state(L"Pre-trial ME registers\r\n");
    report_clocks(before,base_ratio,fixed_ratio);
    hex_line(L"  Pre-trial watchdog register: ",wdt_control(pmbase),8,1);
    tee(hgs_trial ? L"CHECKPOINT: preparing isolated H_GS request.\r\n" :
                    L"CHECKPOINT: preparing a single ICC SetCurrent request.\r\n");
    if (!checkpoint_close_log()) {
        tee(L"Live request cancelled. The USB checkpoint did not close cleanly.\r\n");
        return;
    }

    uint32_t armed_state = 0;
    if (!arm_watchdog(wdt,pmbase,&armed_state)) {
        reopen_log_append();
        return;
    }

    uint32_t value = 0x60000001, icc_status = 0xffffffff;
    Status pci_status = 0;
    if (hgs_trial) {
        pci_status = root->write(root,2,heci_address+0x4c,1,&value);
    } else {
        struct IccClockSettings req = {.frequency=TARGET_HZ,.ssc_mode=4,.dmi_peg_ratio=1};
        icc->set_current_clock_settings(1,&req,&icc_status);
    }

    uint32_t samples[50];
    unsigned taken = 0;
    for (; taken < sizeof(samples)/sizeof(samples[0]); ++taken) {
        if (!pmtmr_wait_ticks((uint16_t)(pmbase+8),PM_TICKS_PER_MS)) break;
        samples[taken] = pci_cf8_read32(0,0x16,0,0x40);
    }
    uint32_t final_hgs = pci_cf8_read32(0,0x16,0,0x4c);
    uint32_t final_shadow = pci_cf8_read32(0,0x16,0,0x60);
    struct ClockSample after = sample_clocks(pmbase,1);
    struct IccClockSettings current = {0}, boot = {0};
    uint32_t cur_status = 0xffffffff, boot_status = 0xffffffff;
    icc->get_current_clock_settings(1,&current,&cur_status);
    icc->get_boot_clock_settings(1,&boot,&boot_status);
    wdt->disable();
    uint32_t disarmed_state = wdt_control(pmbase);

    reopen_log_append();
    tee(L"POST-TRIAL: The request returned and post-trial reads completed.\r\n");
    hex_line(L"  Verified armed watchdog register: ",armed_state,8,0);
    hex_line(L"  Post-disable watchdog register:   ",disarmed_state,8,1);
    if (disarmed_state & WATCHDOG_ENABLED) tee(L"Watchdog still reports enabled.\r\n");
    if (hgs_trial) hex_line(L"  PCI write status: ",pci_status,16,1);
    else hex_line(L"  ICC SetCurrent status: ",icc_status,8,1);
    hex_line(L"  Pre-trial HFS: ",hfs_before,8,0);
    for (unsigned i = 0; i < taken; ++i) {
        dec_line(L"  Sample ",i+1,L" (approximate ms after request returned)",0);
        hex_line(L"    HFS raw: ",samples[i],8,0);
    }
    if (taken < sizeof(samples)/sizeof(samples[0]))
        tee(L"The PM timer did not complete the full HFS sampling window.\r\n");
    hex_line(L"  Post-trial H_GS:     ",final_hgs,8,1);
    hex_line(L"  Post-trial GS_SHDW1: ",final_shadow,8,1);
    print_icc_settings(L"  Post-trial Clock 1 Current: ",cur_status,&current);
    print_icc_settings(L"  Post-trial Clock 1 Boot:    ",boot_status,&boot);
    report_clocks(after,base_ratio,fixed_ratio);
    tee(L"Compare the ICC readback with the two clock estimates. Reset before booting Windows.\r\n");
}

static uint8_t nvram_setup[0x0500];
static uint8_t nvram_intel_setup[0x17cd];
static uint8_t nvram_icc_data[0x40];


Status efi_main(void *image,struct SystemTable *table)
{
    screen_con = table->console;
    const wchar_t *cmdline = NULL;
    uint32_t cmd_bytes = 0;
    Status log_open_st = open_strap_log(image,table,&cmdline,&cmd_bytes);
    tee(HANDOFF_ONLY ? L"GA-X99-UD4P IccBootTrace v3 (read-only snapshot)\r\n" :
                       L"GA-X99-UD4P StrapTest v2 (guarded ICC trials)\r\n");
    if (log_open_st) hex_line(L"USB log creation status: ",log_open_st,16,1);
    else { tee(L"Log file: "); tee(log_filename); tee(L"\r\n"); }

    if (!supported_cpu()) {
        tee(L"CPU signature is outside the verified Broadwell-EP test scope.\r\n");
        close_log_file();
        return EFI_DEVICE_ERROR;
    }
    int board_ok = supported_board(table);
    tee(board_ok ? L"SMBIOS confirmed X99-UD4P-CF and F23c.\r\n" :
                   L"SMBIOS did not confirm the expected X99-UD4P-CF and F23c combination.\r\n");
    uint32_t lpc_id = pci_cf8_read32(0,0x1f,0,0);
    uint32_t me_id = pci_cf8_read32(0,0x16,0,0);
    uint16_t pmbase = (uint16_t)(pci_cf8_read32(0,0x1f,0,0x40) & 0xff80u);
    int hardware_ok = board_ok && lpc_id == 0x8d478086 && me_id == 0x8d3a8086 && pmbase == 0x0400;
    hex_line(L"LPC PCI vendor/device: ",lpc_id,8,0);
    hex_line(L"MEI PCI vendor/device: ",me_id,8,0);
    hex_line(L"PMBASE: ",pmbase,4,0);
    uint32_t base_ratio = (uint32_t)((read_arch_msr(0xce) >> 8) & 0xff);
    int has_aperf = can_sample_aperf();
    uint32_t me_shadow = pci_cf8_read32(0,0x16,0,0x60);
    log_me_state(L"Initial ME registers\r\n");
    if (HANDOFF_ONLY && board_ok) {
        hex_line(L"Live FLEX_RATIO MSR 0x194: ",read_arch_msr(0x194),16,1);
        log_handoff(table);
    }
    if (hardware_ok) hex_line(L"  Initial OC watchdog control: ",wdt_control(pmbase),8,1);

    void *iface = NULL;
    Status icc_loc = table->boot->locate_protocol(p_icc_overclocking_guid,NULL,&iface);
    struct IccOverClockingProtocol *icc = icc_loc ? NULL : iface;
    hex_line(L"ICC protocol lookup: ",icc_loc,16,0);
    iface = NULL;
    Status wdt_loc = table->boot->locate_protocol(p_wdt_protocol_guid,NULL,&iface);
    struct WdtProtocol *wdt = wdt_loc ? NULL : iface;
    hex_line(L"OC watchdog protocol lookup: ",wdt_loc,16,0);
    uint32_t use_mask = 0, use_status = 0xffffffff;
    struct IccClockSettings initial_current = {0}, initial_boot = {0}, defaults = {0};
    uint32_t cur_status = 0xffffffff, boot_status = 0xffffffff, def_status = 0xffffffff;
    if (hardware_ok && icc) {
        icc->get_clock_id(0,&use_mask,&use_status);
        hex_line(L"ICC BCLK clock mask: ",use_mask,8,0);
        hex_line(L"ICC BCLK lookup status: ",use_status,8,0);
        if (!use_status && use_mask == 2) {
            icc->get_current_clock_settings(1,&initial_current,&cur_status);
            icc->get_boot_clock_settings(1,&initial_boot,&boot_status);
            icc->get_default_clock_settings(1,&defaults,&def_status);
            print_icc_settings(L"Clock 1 Current: ",cur_status,&initial_current);
            print_icc_settings(L"Clock 1 Boot:    ",boot_status,&initial_boot);
            print_icc_settings(L"Clock 1 Default: ",def_status,&defaults);
        }
    }

    /* NVRAM Breadcrumbs (ME VAR SHADOW, ME VARIABLE, PREBOOT CLOCK DATA, IccData) */
    if (table->runtime && table->runtime->get_variable) {
        uint32_t me_shadow = 0, me_var = 0;
        size_t sz = sizeof(me_shadow);
        Status s1 = table->runtime->get_variable(L"ME VAR SHADOW", &me_var_shadow_guid, NULL, &sz, &me_shadow);
        if (s1 == 0)
            hex_line(L"  ME VAR SHADOW raw: ", me_shadow, 8, 1);
        else
            hex_line(L"  ME VAR SHADOW GetVariable status:       ", s1, 16, 0);

        sz = sizeof(me_var);
        Status s2 = table->runtime->get_variable(L"ME VARIABLE", &me_variable_guid, NULL, &sz, &me_var);
        if (s2 == 0)
            hex_line(L"  ME VARIABLE:                            ", me_var, 8, 0);

        uint32_t preboot[6] = {0, 0, 0, 0, 0, 0};
        sz = sizeof(preboot);
        if (table->runtime->get_variable(L"PREBOOT CLOCK DATA", &preboot_clock_guid, NULL, &sz, preboot) == 0) {
            dec_line(L"  PREBOOT CLOCK DATA[0] (HostClk):        ", preboot[0], NULL, 0);
            dec_line(L"  PREBOOT CLOCK DATA[4] (GearRatio):      ", preboot[4], NULL, 0);
        }

        sz = sizeof(nvram_icc_data);
        if (table->runtime->get_variable(L"IccData", &icc_data_guid, NULL, &sz, nvram_icc_data) == 0 && sz >= 0x1Bu) {
            hex_line(L"  IccData[0x09] (Saved DMI/PEG cache):    ", nvram_icc_data[0x09], 2, 0);
        }

        sz = sizeof(nvram_intel_setup);
        if (table->runtime->get_variable(L"IntelSetup", &setup_guid, NULL, &sz, nvram_intel_setup) == 0 && sz >= 0x1312u) {
            hex_line(L"  IntelSetup[0x0539] (PCIE_3 bifurcat.):  ", nvram_intel_setup[0x0539], 2, 0);
            hex_line(L"  IntelSetup[0x1301] (Saved DMI/PEG):     ", nvram_intel_setup[0x1301], 2, 0);
        }
    }


    size_t setup_size = sizeof(nvram_setup);
    uint16_t cpu_ratio = 0, uncore_ratio = 0, memory_multiplier = 0xffff;
    uint8_t turbo_mode = 0xff;
    int setup_ok = table->runtime &&
        !table->runtime->get_variable(L"Setup",&setup_guid,NULL,&setup_size,nvram_setup) &&
        setup_size == 0x4ec;
    if (setup_ok) {
        cpu_ratio = nvram_setup[0x34] | ((uint16_t)nvram_setup[0x35] << 8);
        turbo_mode = nvram_setup[0x54];
        uncore_ratio = nvram_setup[0x8d] | ((uint16_t)nvram_setup[0x8e] << 8);
        memory_multiplier = nvram_setup[0xfc] | ((uint16_t)nvram_setup[0xfd] << 8);
    }
    if (HANDOFF_ONLY && setup_ok) {
        hex_line(L"Setup[003A] CPU Base Clock: ",handoff_word(nvram_setup+0x3a,4),8,1);
        hex_line(L"Setup[003E] Host/PCIe Clock Frequency: ",handoff_word(nvram_setup+0x3e,4),8,1);
        hex_line(L"Setup[0042] Processor Base Clock Gear Ratio: ",handoff_word(nvram_setup+0x42,4),8,1);
        hex_line(L"Setup[004A] Host Clock Value: ",handoff_word(nvram_setup+0x4a,4),8,1);
    }
    dec_line(L"CPU ratio: ",cpu_ratio,NULL,1);
    hex_line(L"Turbo mode: ",turbo_mode,2,1);
    dec_line(L"Uncore ratio: ",uncore_ratio,NULL,1);
    hex_line(L"Memory multiplier code: ",memory_multiplier,4,1);
    struct ClockSample before = {0};
    if (hardware_ok) {
        before = sample_clocks(pmbase,has_aperf);
        report_clocks(before,base_ratio,cpu_ratio);
    }

    if (HANDOFF_ONLY) goto finish;
    wchar_t action = 0;
    if (cmd_has_word(cmdline,cmd_bytes,L"status")) action=L'q';
    else if (cmd_has_word(cmdline,cmd_bytes,L"apply")) action=L'1';
    else if (cmd_has_word(cmdline,cmd_bytes,L"stage")) action=L'2';
    else if (cmd_has_word(cmdline,cmd_bytes,L"ramp")) action=L'3';
    else if (cmd_has_word(cmdline,cmd_bytes,L"liveicc")) action=L'4';
    else if (cmd_has_word(cmdline,cmd_bytes,L"reset")) action=L'r';
    if (!action) {
        tee(L"\r\n[1] Stage 125 MHz / 5:4 and cold reset\r\n");
        tee(L"[2] Stage 125 MHz / 5:4 and return to shell\r\n");
        tee(L"[3] Live trial: isolated H_GS request\r\n");
        tee(L"[4] Live trial: ICC SetCurrent request\r\n");
        tee(L"[R] Restore Clock 1 boot setting to its reported baseline default\r\n");
        tee(L"[Q] Save telemetry and exit\r\n");
        action = wait_key(table);
    }
    wchar_t chosen[] = {action,0};
    tee(L"Selected action "); tee(chosen); tee(L"\r\n");

    int live = action == L'3' || action == L'4';
    int stage = action == L'1' || action == L'2';
    int restore = action == L'r';
    if (!live && !stage && !restore) goto finish;
    if (log_open_st || log_status || !log_file || !hardware_ok || !icc ||
        use_status || use_mask != 2) {
        tee(L"Request cancelled. A writable log, the verified board, and ICC clock index 1 are required.\r\n");
        goto finish;
    }
    if (restore) {
        if (!clock_matches(def_status,&defaults,BASELINE_HZ,0)) {
            tee(L"Restore cancelled. ICC did not report a 100 MHz / 5:5 default for clock 1.\r\n");
            goto finish;
        }
        uint32_t request_status = 0xffffffff, read_status = 0xffffffff;
        struct IccClockSettings readback = {0};
        icc->set_boot_clock_settings(1,&defaults,&request_status);
        hex_line(L"Clock 1 SetBootClockSettings (default) status: ",request_status,8,1);
        icc->get_boot_clock_settings(1,&readback,&read_status);
        print_icc_settings(L"Clock 1 boot restore readback: ",read_status,&readback);
        goto finish;
    }

    if (!setup_ok || cpu_ratio != 20 || uncore_ratio != 20 || turbo_mode != 1 ||
        !memory_multiplier || memory_multiplier > 0x0640) {
        tee(L"125 MHz request cancelled. Test profile requires CPU ratio 20, uncore ratio 20, Turbo Disabled, and an explicit memory multiplier at or below 16.00.\r\n");
        goto finish;
    }
    if (!clock_matches(cur_status,&initial_current,BASELINE_HZ,0)) {
        tee(L"125 MHz request cancelled. Current ICC clock 1 must read 100 MHz / 5:5.\r\n");
        goto finish;
    }

    if (stage) {
        if (!clock_matches(def_status,&defaults,BASELINE_HZ,0) ||
            (action == L'1' && (!wdt || !table->runtime->reset_system ||
                                 wdt->is_wdt_enabled() || (wdt_control(pmbase)&WATCHDOG_ENABLED)))) {
            tee(L"Staging cancelled. A verified default and an idle reset path are required for this action.\r\n");
            goto finish;
        }
        struct IccClockSettings request = {.frequency=TARGET_HZ,.ssc_mode=4,.dmi_peg_ratio=1};
        struct IccClockSettings readback = {0};
        uint32_t request_status = 0xffffffff, read_status = 0xffffffff;
        tee(L"Staging a 125 MHz / 5:4 request for clock 1.\r\n");
        icc->set_boot_clock_settings(1,&request,&request_status);
        hex_line(L"SetBootClockSettings status: ",request_status,8,1);
        icc->get_boot_clock_settings(1,&readback,&read_status);
        print_icc_settings(L"Clock 1 staged readback: ",read_status,&readback);
        if (request_status || !clock_matches(read_status,&readback,TARGET_HZ,1)) {
            tee(L"Required staging readback was absent. Review the saved boot setting before reset.\r\n");
            goto finish;
        }
        if (action == L'1') {
            tee(L"Staging verified. Saving the log before cold reset.\r\n");
            log_only(L"END OF STRAP TEST (COLD RESET)\r\n");
            if (!checkpoint_close_log()) {
                tee(L"Automatic reset cancelled because the log could not be saved.\r\n");
                return log_status ? log_status : EFI_DEVICE_ERROR;
            }
            wdt->allow_known_reset();
            table->runtime->reset_system(EFI_RESET_COLD,0,0,NULL);
            reopen_log_append();
            tee(L"ResetSystem returned unexpectedly.\r\n");
        }
        goto finish;
    }

    if ((me_shadow & 7) != 1 || !clock_matches(boot_status,&initial_boot,BASELINE_HZ,0) ||
        !wdt || wdt->is_wdt_enabled() || (wdt_control(pmbase)&WATCHDOG_ENABLED) ||
        !has_aperf || !base_ratio || !near_hz(before.tsc_hz/base_ratio,BASELINE_HZ) ||
        !near_hz(before.aperf_hz/cpu_ratio,BASELINE_HZ)) {
        tee(L"Live trial cancelled. Expected a 5:4 shadow, 100 MHz / 5:5 boot baseline, agreeing clock estimates, and an idle OC watchdog.\r\n");
        goto finish;
    }
    struct RootBridge *root = NULL;
    if (action == L'3') {
        uint32_t verified_me = 0;
        iface = NULL;
        if (!table->boot->locate_protocol(&root_bridge_guid,NULL,&iface) && iface)
            root = iface;
        if (!root || root->read(root,2,heci_address,1,&verified_me) || verified_me != me_id) {
            tee(L"H_GS trial cancelled. The UEFI PCI root bridge could not verify HECI-1.\r\n");
            goto finish;
        }
    }
    tee(L"This live request may stall the machine. Watchdog recovery is unverified on this board. Press Y to run one trial.\r\n");
    if (wait_key(table) != L'y') goto finish;
    if (pci_cf8_read32(0,0x16,0,0x60) != me_shadow) {
        tee(L"Live trial cancelled because the shadow changed after preflight.\r\n");
        goto finish;
    }
    run_live_trial(wdt,icc,root,pmbase,base_ratio,cpu_ratio,before,action==L'3');

finish:
    log_only(HANDOFF_ONLY ? L"END OF BOOT TRACE\r\n" : L"END OF STRAP TEST\r\n");
    close_log_file();
    if (log_file == NULL && !log_open_st && !log_status) {
        tee(L"Saved report to "); tee(log_filename); tee(L"\r\n");
    }
    return log_status ? log_status : log_open_st;
}
