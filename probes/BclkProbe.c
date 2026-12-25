/* Read ICC and M.I.T. visibility inputs and CPU ratios from an x64 UEFI shell. */
#include <stddef.h>
#include <stdint.h>

typedef uint64_t Status;
struct Console;
struct PciRoot;

struct Guid {
    uint32_t a;
    uint16_t b, c;
    uint8_t d[8];
};

struct Console {
    void *reset;
    Status (*output)(struct Console *, const wchar_t *);
};

struct Input {
    void *reset, *read_key, *wait_for_key;
};

struct BootServices {
    uint8_t before_wait[0x60];
    Status (*wait_for_event)(size_t count, void **events, size_t *index);
    uint8_t before_locate[0xd8];
    Status (*locate_protocol)(const struct Guid *guid, void *registration, void **interface);
};

struct RuntimeServices {
    uint8_t before_get_variable[0x48];
    Status (*get_variable)(const wchar_t *name, const struct Guid *guid,
                           uint32_t *attributes, size_t *size, void *data);
};

struct SystemTable {
    uint8_t before_input[0x30];
    struct Input *input;
    void *console_handle;
    struct Console *console;
    uint8_t before_runtime[0x10];
    struct RuntimeServices *runtime;
    struct BootServices *boot;
};

struct PciRoot {
    uint8_t before_read[0x38];
    Status (*pci_read)(struct PciRoot *, unsigned width, uint64_t address, size_t count, void *buffer);
};

_Static_assert(sizeof(wchar_t) == 2, "UEFI console uses 16-bit characters");
_Static_assert(offsetof(struct SystemTable, console) == 0x40, "System table console offset");
_Static_assert(offsetof(struct SystemTable, runtime) == 0x58, "System table runtime-services offset");
_Static_assert(offsetof(struct SystemTable, boot) == 0x60, "System table boot-services offset");
_Static_assert(offsetof(struct RuntimeServices, get_variable) == 0x48, "GetVariable offset");
_Static_assert(offsetof(struct BootServices, locate_protocol) == 0x140, "LocateProtocol offset");
_Static_assert(offsetof(struct PciRoot, pci_read) == 0x38, "PCI read offset");

static const struct Guid pci_root_guid = {
    0x2f707ebb, 0x4a1a, 0x11d4, {0x9a, 0x38, 0, 0x90, 0x27, 0x3f, 0xc1, 0x4d}
};
/* Keep this pointer relocatable so the firmware can load the image at any address. */
static const struct Guid *volatile pci_root_protocol = &pci_root_guid;

static const struct Guid intel_setup_guid = {
    0xec87d643, 0xeba4, 0x4bb5, {0xa1, 0xe5, 0x3f, 0x3e, 0x36, 0xb2, 0x0d, 0xa9}
};

enum {
    INTEL_SETUP_SIZE = 0x17cd,
    ICC_OVERRIDE = 0x12eb,
    DMI_PEG_RATIO = 0x1301,
    DMI_BLOCK_GATE = 0x1304,
    DMI_PEG_ROW_GATE = 0x130d,
    ICC_EDIT_GATE = 0x1311
};

static uint8_t intel_setup[INTEL_SETUP_SIZE];

static void print(struct Console *console, const wchar_t *text)
{
    console->output(console, text);
}

static void hex_line(struct Console *console, const wchar_t *label, uint64_t value, unsigned digits)
{
    wchar_t buffer[21];
    buffer[0] = L'0';
    buffer[1] = L'x';
    for (unsigned i = 0; i < digits; ++i)
        buffer[2 + i] = L"0123456789ABCDEF"[(value >> ((digits - i - 1) * 4)) & 15];
    buffer[2 + digits] = L'\r';
    buffer[3 + digits] = L'\n';
    buffer[4 + digits] = 0;
    print(console, label);
    print(console, buffer);
}

static void read_icc_visibility(struct SystemTable *table)
{
    struct Console *console = table->console;
    print(console, L"\r\nICC DMI/PEG Ratio (Override ICC Clock Enables)\r\n");
    if (!table->runtime || !table->runtime->get_variable) {
        print(console, L"UEFI GetVariable is unavailable.\r\n");
        return;
    }

    size_t size = sizeof(intel_setup);
    Status status = table->runtime->get_variable(L"IntelSetup", &intel_setup_guid, NULL,
                                                 &size, intel_setup);
    if (status)
        hex_line(console, L"IntelSetup GetVariable status: ", status, 16);
    hex_line(console, L"IntelSetup size: ", size, 16);
    if (status || size != sizeof(intel_setup)) {
        print(console, L"Cannot evaluate the F23c ICC rules without the expected IntelSetup data.\r\n");
        return;
    }

    unsigned block = intel_setup[DMI_BLOCK_GATE];
    unsigned row = intel_setup[DMI_PEG_ROW_GATE];
    unsigned edit = intel_setup[ICC_EDIT_GATE];
    hex_line(console, L"ICC override checkbox     [0x12EB]: ", intel_setup[ICC_OVERRIDE], 2);
    hex_line(console, L"DMI/PEG saved ratio       [0x1301]: ", intel_setup[DMI_PEG_RATIO], 2);
    hex_line(console, L"DMI block gate    Q1378   [0x1304]: ", block, 2);
    hex_line(console, L"DMI/PEG row gate  Q1375   [0x130D]: ", row, 2);
    hex_line(console, L"ICC edit gate     Q1374   [0x1311]: ", edit, 2);
    if (!block)
        print(console, L"SuppressIf: Q1378 hides the whole DMI clock block.\r\n");
    if (!row)
        print(console, L"SuppressIf: Q1375 hides the DMI/PEG Ratio row.\r\n");
    if (!edit)
        print(console, L"GrayOutIf: Q1374 disables editing when the row is visible.\r\n");
    if (block && row && edit)
        print(console, L"All three DMI/PEG row checks pass. Menu access is a separate check.\r\n");
}

static uint64_t read_msr(uint32_t register_id)
{
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(register_id));
    return ((uint64_t)high << 32) | low;
}

static void ratio_line(struct Console *console, const wchar_t *label, unsigned ratio)
{
    wchar_t buffer[8];
    unsigned length = 0;
    if (ratio >= 100)
        buffer[length++] = L'0' + ratio / 100;
    if (ratio >= 10)
        buffer[length++] = L'0' + ratio / 10 % 10;
    buffer[length++] = L'0' + ratio % 10;
    buffer[length++] = L'x';
    buffer[length++] = L'\r';
    buffer[length++] = L'\n';
    buffer[length] = 0;
    print(console, label);
    print(console, buffer);
}

static void read_core_ratios(struct Console *console)
{
    uint64_t platform_info = read_msr(0xCE);
    uint64_t turbo_limits = read_msr(0x1AD);
    unsigned programmable = (unsigned)((platform_info >> 28) & 1u);

    print(console, L"\r\nCPU core multiplier\r\n");
    hex_line(console, L"MSR_PLATFORM_INFO (0xCE): ", platform_info, 16);
    hex_line(console, L"Programmable turbo ratio (bit 28): ", programmable, 1);
    print(console, programmable
        ? L"CPU reports programmable turbo limits. Allowed ratios may still be capped.\r\n"
        : L"CPU reports read-only turbo ratio limits.\r\n");
    ratio_line(console, L"Maximum non-turbo core ratio: ", (unsigned)((platform_info >> 8) & 0xFFu));
    hex_line(console, L"MSR_TURBO_RATIO_LIMIT (0x1AD): ", turbo_limits, 16);
    ratio_line(console, L"Turbo ratio limit with one active core: ", (unsigned)(turbo_limits & 0xFFu));
}

static unsigned uncore_bus(uint64_t value)
{
    return (value & UINT64_C(0x80000000)) ? (unsigned)((value >> 8) & 0xff) : 1;
}


enum GearCheck { GEAR_UNAVAILABLE, GEAR_CAPID4_REJECT, GEAR_FLEX_REJECT, GEAR_INPUTS_PASS };

static enum GearCheck gear_check(uint32_t capid4, uint64_t flex_ratio)
{
    if (capid4 & (1u << 8)) return GEAR_CAPID4_REJECT;
    if (!(flex_ratio & UINT64_C(0x000e0000))) return GEAR_FLEX_REJECT;
    return GEAR_INPUTS_PASS;
}

static const wchar_t *gate_result(uint32_t capid4, uint64_t flex_ratio)
{
    if (gear_check(capid4, flex_ratio) == GEAR_CAPID4_REJECT)
        return L"Result: CAPID4 bit 8 blocks the firmware's gear-ratio capability path.\r\n";
    if (gear_check(capid4, flex_ratio) == GEAR_FLEX_REJECT)
        return L"Result: MSR 0x194 bits 19:17 are zero. The CPU-register check blocks the path.\r\n";
    return L"Result: Both register checks pass. The saved visibility flag needs further tracing.\r\n";
}

static enum GearCheck read_checks(struct SystemTable *table)
{
    struct Console *console = table->console;
    uint32_t max_leaf, ebx, ecx, features;
    __asm__ volatile("cpuid" : "=a"(max_leaf), "=b"(ebx), "=c"(ecx), "=d"(features) : "a"(0), "c"(0));
    if (max_leaf < 1 || ebx != 0x756e6547u || features != 0x49656e69u || ecx != 0x6c65746eu) {
        print(console, L"This probe reads registers on supported Intel processors.\r\n");
        return GEAR_UNAVAILABLE;
    }
    uint32_t signature;
    __asm__ volatile("cpuid" : "=a"(signature), "=b"(ebx), "=c"(ecx), "=d"(features) : "a"(1), "c"(0));
    hex_line(console, L"CPUID signature: ", signature, 8);
    uint32_t cpu_model = signature & 0x0fff0ff0u;
    if ((cpu_model != 0x000306f0u && cpu_model != 0x000406f0u) || !(features & (1u << 5))) {
        print(console, L"Core-ratio reads target Haswell-E/EP and Broadwell-E/EP with MSR support.\r\n");
        return GEAR_UNAVAILABLE;
    }
    read_core_ratios(console);

    print(console, L"\r\nF23c M.I.T. BCLK gear-ratio visibility\r\n");
    if (cpu_model != 0x000406f0u) {
        print(console, L"The board-specific PCI and gear checks target Broadwell-E/EP.\r\n");
        return GEAR_UNAVAILABLE;
    }

    void *interface = NULL;
    Status status = table->boot->locate_protocol(pci_root_protocol, NULL, &interface);
    if (status || !interface) {
        hex_line(console, L"Could not open the PCI root bridge protocol: ", status, 16);
        return GEAR_UNAVAILABLE;
    }
    uint64_t bus_msr = read_msr(0x300);
    unsigned bus = uncore_bus(bus_msr);
    uint64_t pci_address = ((uint64_t)bus << 24) | (0x1e << 16) | (3 << 8);
    struct PciRoot *root = interface;
    uint32_t pci_id = 0, capid4 = 0;
    hex_line(console, L"MSR 0x300: ", bus_msr, 16);
    hex_line(console, L"Uncore PCI bus: ", bus, 2);
    status = root->pci_read(root, 2, pci_address, 1, &pci_id);
    hex_line(console, L"PCI 1e.3 vendor/device dword: ", pci_id, 8);
    if (status || (pci_id & 0xffffu) != 0x8086u) {
        print(console, L"The expected Intel PCI device is unavailable on that bus.\r\n");
        return GEAR_UNAVAILABLE;
    }
    status = root->pci_read(root, 2, pci_address | 0x94u, 1, &capid4);
    if (status || capid4 == UINT32_MAX) {
        hex_line(console, L"Could not read CAPID4: ", status, 16);
        return GEAR_UNAVAILABLE;
    }
    uint64_t flex_ratio = read_msr(0x194);
    hex_line(console, L"CAPID4 (PCI 1e.3 offset 0x94): ", capid4, 8);
    hex_line(console, L"CAPID4 bit 8: ", (capid4 >> 8) & 1u, 1);
    hex_line(console, L"MSR 0x194: ", flex_ratio, 16);
    hex_line(console, L"MSR 0x194 bits 19:17: ", (flex_ratio >> 17) & 7u, 1);
    print(console, gate_result(capid4, flex_ratio));
    return gear_check(capid4, flex_ratio);
}

Status efi_main(void *image, struct SystemTable *table)
{
    (void)image;
    print(table->console, L"\r\nGA-X99-UD4P clock visibility probe (read-only, F23c rules)\r\n");
    read_icc_visibility(table);
    read_checks(table);
    if (table->input && table->input->wait_for_key) {
        size_t index;
        void *event = table->input->wait_for_key;
        print(table->console, L"\r\nPhotograph the output, then press a key to return.\r\n");
        table->boot->wait_for_event(1, &event, &index);
    }
    return 0;
}
